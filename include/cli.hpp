#pragma once

#include <cstdint>
#include <string>

namespace fatag {

enum class RunMode {
    ATPG,
    FAULTSIM
};

enum class CollapseMode {
    EQUIV,
    NONE
};

enum class FillMode {
    RANDOM,
    ZERO
};

struct CliOptions {
    std::string netlist_path;
    RunMode mode = RunMode::ATPG;
    std::string vectors_path;
    std::string out_path;
    std::string json_path;
    CollapseMode collapse = CollapseMode::EQUIV;
    FillMode fill = FillMode::RANDOM;
    uint64_t seed = 1;
    int backtrack_limit = 1000;
    double time_limit = 60.0;
    bool no_drop = false;
    std::string graph_json_path;
    bool parse_only = false;
};

struct CliParseResult {
    bool ok = false;
    CliOptions options;
    std::string error_message;
};

CliParseResult parse_cli(int argc, char** argv);

std::string basename_of(const std::string& path);

} // namespace fatag
