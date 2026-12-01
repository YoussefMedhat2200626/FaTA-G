#pragma once

#include "circuit.hpp"
#include "cli.hpp"
#include "fault.hpp"
#include "fault_sim.hpp"
#include "logic.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fatag {

enum class FaultStatus : uint8_t {
    UNDETECTED = 0, // used in faultsim mode for undetected faults
    DETECTED = 1,
    REDUNDANT = 2,  // proven undetectable by complete ATPG
    ABORTED = 3     // backtrack limit or CPU time limit reached
};

struct ScoapMetrics {
    std::vector<int> cc0; // 0-controllability per net
    std::vector<int> cc1; // 1-controllability per net
    std::vector<int> co;  // observability per net
};

ScoapMetrics compute_scoap(const Circuit& ckt);

struct AtpgResult {
    std::string algorithm = "PODEM";
    std::vector<FaultStatus> status;                 // size = fs.evaluated_ids.size()
    std::vector<std::vector<int>> detecting_vectors; // 0-based indices into final vectors
    std::vector<std::vector<uint8_t>> vectors;       // final (compacted) test vectors

    size_t patterns_before_compaction = 0;
    size_t patterns_after_compaction = 0;
    size_t num_detected = 0;
    size_t num_undetectable = 0;
    size_t num_aborted = 0;
    double cpu_time_sec = 0.0;
};

// Returns process user+system CPU time in seconds (via getrusage).
double get_process_cpu_seconds();

// Runs full ATPG: optional seed vectors -> random+PPSFP -> deterministic PODEM -> X-fill -> compaction.
AtpgResult run_atpg(const Circuit& ckt, const FaultSet& fs, const CliOptions& opts,
                    const std::vector<std::vector<Logic3>>& seed_vectors = {});

// Runs pure fault simulation mode (--mode faultsim).
AtpgResult run_faultsim_mode(const Circuit& ckt, const FaultSet& fs, const CliOptions& opts,
                             const std::vector<std::vector<Logic3>>& input_vectors);

} // namespace fatag
