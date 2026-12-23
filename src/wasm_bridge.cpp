#ifdef __EMSCRIPTEN__

#include "atpg.hpp"
#include "cli.hpp"
#include "fault.hpp"
#include "parser.hpp"
#include "reporter.hpp"
#include "simulator.hpp"

#include <emscripten/bind.h>
#include <fstream>
#include <sstream>
#include <string>

namespace {

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

std::string read_file_str(const std::string& path) {
    std::ifstream ifs(path);
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

std::string make_error_json(int exit_code, const std::string& code, int line, const std::string& msg) {
    std::ostringstream oss;
    oss << "{\"ok\":false,\"exit_code\":" << exit_code
        << ",\"error_code\":\"" << json_escape(code)
        << "\",\"error_line\":" << line
        << ",\"error_message\":\"" << json_escape(msg)
        << "\",\"errors\":[{\"exit_code\":" << exit_code
        << ",\"code\":\"" << json_escape(code)
        << "\",\"line\":" << line
        << ",\"message\":\"" << json_escape(msg) << "\"}]}";
    return oss.str();
}

std::string make_errors_json(const fatag::ParseResult& parsed) {
    if (parsed.errors.empty()) {
        return make_error_json(parsed.error.exit_code, parsed.error.code,
                               parsed.error.line, parsed.error.message);
    }
    const auto& first = parsed.errors.front();
    std::ostringstream oss;
    oss << "{\"ok\":false,\"exit_code\":" << first.exit_code
        << ",\"error_code\":\"" << json_escape(first.code)
        << "\",\"error_line\":" << first.line
        << ",\"error_message\":\"" << json_escape(first.message)
        << "\",\"errors\":[";
    for (size_t i = 0; i < parsed.errors.size(); ++i) {
        if (i > 0) oss << ",";
        const auto& e = parsed.errors[i];
        oss << "{\"exit_code\":" << e.exit_code
            << ",\"code\":\"" << json_escape(e.code)
            << "\",\"line\":" << e.line
            << ",\"message\":\"" << json_escape(e.message) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

std::string wasm_parse_bench(const std::string& name, const std::string& bench_text,
                             const std::string& collapse_str) {
    std::istringstream iss(bench_text);
    auto parsed = fatag::parse_bench_stream(iss, fatag::basename_of(name.empty() ? "circuit.bench" : name));
    if (!parsed.ok) {
        return make_errors_json(parsed);
    }

    auto cmode = (collapse_str == "none") ? fatag::CollapseMode::NONE : fatag::CollapseMode::EQUIV;
    auto fs = fatag::build_fault_set(parsed.circuit, cmode);

    std::string err;
    if (!fatag::write_graph_json("/tmp/graph.json", parsed.circuit, fs, err)) {
        return make_error_json(1, "IO", 0, err);
    }
    std::string graph_json = read_file_str("/tmp/graph.json");
    return std::string("{\"ok\":true,\"graph\":") + graph_json + "}";
}

std::string wasm_run_engine(const std::string& name, const std::string& bench_text,
                            const std::string& mode_str, const std::string& vectors_text,
                            const std::string& collapse_str, const std::string& fill_str,
                            int seed, int backtrack_limit, double time_limit, bool no_drop) {
    std::istringstream iss(bench_text);
    auto parsed = fatag::parse_bench_stream(iss, fatag::basename_of(name.empty() ? "circuit.bench" : name));
    if (!parsed.ok) {
        return make_errors_json(parsed);
    }
    const auto& ckt = parsed.circuit;

    fatag::CliOptions opts;
    opts.netlist_path = name;
    opts.mode = (mode_str == "faultsim") ? fatag::RunMode::FAULTSIM : fatag::RunMode::ATPG;
    opts.collapse = (collapse_str == "none") ? fatag::CollapseMode::NONE : fatag::CollapseMode::EQUIV;
    opts.fill = (fill_str == "zero") ? fatag::FillMode::ZERO : fatag::FillMode::RANDOM;
    opts.seed = seed < 0 ? 1ULL : static_cast<uint64_t>(seed);
    opts.backtrack_limit = backtrack_limit < 0 ? 1000 : backtrack_limit;
    opts.time_limit = time_limit <= 0.0 ? 60.0 : time_limit;
    opts.no_drop = no_drop;

    std::vector<std::vector<fatag::Logic3>> input_vectors;
    bool has_vecs = false;
    for (char c : vectors_text) {
        if (!std::isspace(static_cast<unsigned char>(c))) { has_vecs = true; break; }
    }
    if (opts.mode == fatag::RunMode::FAULTSIM && !has_vecs) {
        return make_error_json(1, "CLI", 0, "--mode faultsim requires at least one vector");
    }
    if (has_vecs) {
        std::istringstream viss(vectors_text);
        auto vres = fatag::parse_vector_stream(viss, ckt.pi_nets.size());
        if (!vres.ok) {
            return make_error_json(1, "VEC", vres.error_line, vres.error_message);
        }
        input_vectors = std::move(vres.vectors);
    }

    auto fs = fatag::build_fault_set(ckt, opts.collapse);
    auto result = (opts.mode == fatag::RunMode::FAULTSIM)
                      ? fatag::run_faultsim_mode(ckt, fs, opts, input_vectors)
                      : fatag::run_atpg(ckt, fs, opts, input_vectors);

    auto cov = fatag::compute_coverage_summary(ckt, fs, result);
    std::string cerr = fatag::verify_consistency(ckt, fs, result, cov);
    if (!cerr.empty()) {
        return make_error_json(1, "INTERNAL", 0, "Consistency check failed: " + cerr);
    }

    std::string ts = fatag::current_iso_timestamp();
    std::string io_err;
    if (!fatag::write_graph_json("/tmp/graph.json", ckt, fs, io_err) ||
        !fatag::write_text_report("/tmp/report.txt", ckt, fs, opts, result, cov, ts, io_err) ||
        !fatag::write_json_report("/tmp/report.json", ckt, fs, opts, result, cov, ts, io_err)) {
        return make_error_json(1, "IO", 0, io_err);
    }

    std::string graph_json = read_file_str("/tmp/graph.json");
    std::string report_json = read_file_str("/tmp/report.json");
    std::string report_text = read_file_str("/tmp/report.txt");

    std::ostringstream out;
    out << "{\"ok\":true,\"graph\":" << graph_json
        << ",\"report_json\":" << report_json
        << ",\"report_text\":\"" << json_escape(report_text) << "\"}";
    return out.str();
}

} // namespace

EMSCRIPTEN_BINDINGS(fatag_wasm) {
    emscripten::function("parseBench", &wasm_parse_bench);
    emscripten::function("runEngine", &wasm_run_engine);
}

#endif
