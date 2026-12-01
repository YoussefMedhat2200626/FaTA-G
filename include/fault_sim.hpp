#pragma once

#include "circuit.hpp"
#include "fault.hpp"

#include <cstdint>
#include <vector>

namespace fatag {

struct FaultSimResult {
    std::vector<bool> detected;                      // size = fs.evaluated_ids.size()
    std::vector<std::vector<int>> detecting_vectors; // 0-based vector indices per evaluated fault
    size_t num_detected = 0;
};

// 64-bit Parallel-Pattern Single-Fault Propagation (PPSFP) fault simulator.
class FaultSimulator {
public:
    FaultSimulator(const Circuit& ckt, const FaultSet& fs);

    // Simulates a batch of 1..64 concrete 0/1 patterns for the good circuit.
    void load_good_batch(const std::vector<std::vector<uint8_t>>& batch, size_t start, size_t count);

    // Simulates a single fault (index into fs.uncollapsed) against the currently loaded good batch.
    // Returns a bitmask of patterns in [0, count) that detect the fault.
    uint64_t propagate_fault(int uncollapsed_fault_id, uint64_t valid_mask);

    // Runs full fault simulation across all vectors on fs.evaluated_ids.
    // When drop_faults is true, records only the first detecting vector and drops the fault.
    // When drop_faults is false (--no-drop), records every detecting vector.
    FaultSimResult simulate_all(const std::vector<std::vector<uint8_t>>& vectors, bool drop_faults);

    // Simulates a batch of up to 64 vectors against a subset of evaluated fault indices.
    // Returns a vector of bitmasks aligned with eval_indices.
    std::vector<uint64_t> simulate_batch_subset(const std::vector<std::vector<uint8_t>>& batch,
                                                const std::vector<int>& eval_indices);

private:
    void next_stamp();
    uint64_t get_net_word(int net_id) const {
        return (net_stamp_[net_id] == cur_stamp_) ? fault_words_[net_id] : good_words_[net_id];
    }
    uint64_t eval_gate_current(const Gate& g) const;
    uint64_t eval_gate_override_pin(const Gate& g, int override_idx, uint64_t override_val) const;

    const Circuit& ckt_;
    const FaultSet& fs_;

    std::vector<uint64_t> pi_words_;
    std::vector<uint64_t> good_words_;
    std::vector<uint64_t> fault_words_;
    std::vector<uint32_t> net_stamp_;
    std::vector<uint32_t> gate_queued_stamp_;
    std::vector<std::vector<int>> level_buckets_;
    uint32_t cur_stamp_ = 0;
};

} // namespace fatag
