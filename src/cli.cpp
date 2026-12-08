#include "cli.hpp"

#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>

namespace fatag {

namespace {

std::string strip_bench_ext(const std::string& path) {
    const std::string ext = ".bench";
    if (path.size() >= ext.size() &&
        path.compare(path.size() - ext.size(), ext.size(), ext) == 0) {
        return path.substr(0, path.size() - ext.size());
    }
    return path;
}

bool parse_uint64_strict(const std::string& s, uint64_t& out) {
    if (s.empty() || s[0] == '-') return false;
    try {
        size_t idx = 0;
        unsigned long long val = std::stoull(s, &idx, 10);
        if (idx != s.size()) return false;
        out = static_cast<uint64_t>(val);
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_int_strict(const std::string& s, int& out) {
    if (s.empty()) return false;
    try {
        size_t idx = 0;
        long long val = std::stoll(s, &idx, 10);
        if (idx != s.size()) return false;
        if (val < std::numeric_limits<int>::min() || val > std::numeric_limits<int>::max()) {
            return false;
        }
        out = static_cast<int>(val);
        return true;
    } catch (...) {
        return false;
    }
}

bool parse_double_strict(const std::string& s, double& out) {
    if (s.empty()) return false;
    try {
        size_t idx = 0;
        double val = std::stod(s, &idx);
        if (idx != s.size()) return false;
        out = val;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

std::string basename_of(const std::string& path) {
    size_t pos = path.find_last_of("/\\");
    if (pos == std::string::npos) return path;
    return path.substr(pos + 1);
}

CliParseResult parse_cli(int argc, char** argv) {
    CliParseResult res;
    CliOptions& opt = res.options;

    if (argc < 2) {
        res.error_message = "Missing netlist path. Usage: fata-g <netlist.bench> [options]";
        return res;
    }

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto require_value = [&](const std::string& flag) -> const char* {
            if (i + 1 >= argc) {
                res.error_message = "Missing value for option " + flag;
                return nullptr;
            }
            return argv[++i];
        };

        if (arg == "--mode") {
            const char* v = require_value(arg);
            if (!v) return res;
            std::string sv(v);
            if (sv == "atpg") {
                opt.mode = RunMode::ATPG;
            } else if (sv == "faultsim") {
                opt.mode = RunMode::FAULTSIM;
            } else {
                res.error_message = "Invalid --mode value: " + sv + " (expected atpg or faultsim)";
                return res;
            }
        } else if (arg == "--vectors") {
            const char* v = require_value(arg);
            if (!v) return res;
            opt.vectors_path = v;
        } else if (arg == "--out") {
            const char* v = require_value(arg);
            if (!v) return res;
            opt.out_path = v;
        } else if (arg == "--json") {
            const char* v = require_value(arg);
            if (!v) return res;
            opt.json_path = v;
        } else if (arg == "--collapse") {
            const char* v = require_value(arg);
            if (!v) return res;
            std::string sv(v);
            if (sv == "equiv") {
                opt.collapse = CollapseMode::EQUIV;
            } else if (sv == "none") {
                opt.collapse = CollapseMode::NONE;
            } else {
                res.error_message = "Invalid --collapse value: " + sv + " (expected equiv or none)";
                return res;
            }
        } else if (arg == "--fill") {
            const char* v = require_value(arg);
            if (!v) return res;
            std::string sv(v);
            if (sv == "random") {
                opt.fill = FillMode::RANDOM;
            } else if (sv == "zero") {
                opt.fill = FillMode::ZERO;
            } else {
                res.error_message = "Invalid --fill value: " + sv + " (expected random or zero)";
                return res;
            }
        } else if (arg == "--seed") {
            const char* v = require_value(arg);
            if (!v) return res;
            if (!parse_uint64_strict(v, opt.seed)) {
                res.error_message = std::string("Invalid --seed value: ") + v;
                return res;
            }
        } else if (arg == "--backtrack-limit") {
            const char* v = require_value(arg);
            if (!v) return res;
            if (!parse_int_strict(v, opt.backtrack_limit) || opt.backtrack_limit < 0) {
                res.error_message = std::string("Invalid --backtrack-limit value: ") + v;
                return res;
            }
        } else if (arg == "--time-limit") {
            const char* v = require_value(arg);
            if (!v) return res;
            if (!parse_double_strict(v, opt.time_limit) || opt.time_limit <= 0.0) {
                res.error_message = std::string("Invalid --time-limit value: ") + v;
                return res;
            }
        } else if (arg == "--no-drop") {
            opt.no_drop = true;
        } else if (arg == "--graph-json") {
            const char* v = require_value(arg);
            if (!v) return res;
            opt.graph_json_path = v;
        } else if (arg == "--parse-only") {
            opt.parse_only = true;
        } else if (!arg.empty() && arg[0] == '-') {
            res.error_message = "Unknown option: " + arg;
            return res;
        } else {
            if (!opt.netlist_path.empty()) {
                res.error_message = "Unexpected extra positional argument: " + arg;
                return res;
            }
            opt.netlist_path = arg;
        }
    }

    if (opt.netlist_path.empty()) {
        res.error_message = "Missing netlist path";
        return res;
    }

    if (opt.mode == RunMode::FAULTSIM && opt.vectors_path.empty()) {
        res.error_message = "--mode faultsim requires --vectors <file>";
        return res;
    }

    std::string base = strip_bench_ext(opt.netlist_path);
    if (opt.out_path.empty()) {
        opt.out_path = base + ".report.txt";
    }
    if (opt.json_path.empty()) {
        opt.json_path = base + ".report.json";
    }

    res.ok = true;
    return res;
}

} // namespace fatag
