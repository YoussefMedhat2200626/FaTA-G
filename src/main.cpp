#include "atpg.hpp"
#include "cli.hpp"
#include "fault.hpp"
#include "parser.hpp"
#include "reporter.hpp"
#include "simulator.hpp"

#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    auto cli = fatag::parse_cli(argc, argv);
    if (!cli.ok) {
        std::cerr << "ERROR CLI line 0: " << cli.error_message << "\n";
        return 1;
    }
    const auto& opts = cli.options;

    auto parsed = fatag::parse_bench_file(opts.netlist_path);
    if (!parsed.ok) {
        std::cerr << parsed.error.format() << "\n";
        return parsed.error.exit_code;
    }
    const auto& ckt = parsed.circuit;

    std::vector<std::vector<fatag::Logic3>> input_vectors;
    if (!opts.vectors_path.empty()) {
        auto vres = fatag::parse_vector_file(opts.vectors_path, ckt.pi_nets.size());
        if (!vres.ok) {
            std::cerr << "ERROR VEC line " << vres.error_line << ": " << vres.error_message << "\n";
            return 1;
        }
        input_vectors = std::move(vres.vectors);
    }

    auto fs = fatag::build_fault_set(ckt, opts.collapse);

    if (!opts.graph_json_path.empty()) {
        std::string graph_err;
        if (!fatag::write_graph_json(opts.graph_json_path, ckt, fs, graph_err)) {
            std::cerr << "ERROR IO line 0: " << graph_err << "\n";
            return 1;
        }
    }

    if (opts.parse_only) {
        return 0;
    }

    fatag::AtpgResult result = (opts.mode == fatag::RunMode::FAULTSIM)
                                   ? fatag::run_faultsim_mode(ckt, fs, opts, input_vectors)
                                   : fatag::run_atpg(ckt, fs, opts, input_vectors);

    auto cov = fatag::compute_coverage_summary(ckt, fs, result);
    std::string consistency_err = fatag::verify_consistency(ckt, fs, result, cov);
    if (!consistency_err.empty()) {
        std::cerr << "ERROR INTERNAL line 0: Consistency check failed: " << consistency_err << "\n";
        return 1;
    }

    std::string timestamp = fatag::current_iso_timestamp();
    std::string io_err;
    if (!fatag::write_text_report(opts.out_path, ckt, fs, opts, result, cov, timestamp, io_err)) {
        std::cerr << "ERROR IO line 0: " << io_err << "\n";
        return 1;
    }
    if (!fatag::write_json_report(opts.json_path, ckt, fs, opts, result, cov, timestamp, io_err)) {
        std::cerr << "ERROR IO line 0: " << io_err << "\n";
        return 1;
    }

    return 0;
}
