#include "fault_sim.hpp"
#include "logic.hpp"
#include "simulator.hpp"

#include <algorithm>
#include <limits>

namespace fatag {

FaultSimulator::FaultSimulator(const Circuit& ckt, const FaultSet& fs)
    : ckt_(ckt),
      fs_(fs),
      pi_words_(ckt.pi_nets.size(), 0ULL),
      good_words_(ckt.nets.size(), 0ULL),
      fault_words_(ckt.nets.size(), 0ULL),
      net_stamp_(ckt.nets.size(), 0u),
      gate_queued_stamp_(ckt.gates.size(), 0u),
      level_buckets_(static_cast<size_t>(ckt.max_level) + 1) {}

void FaultSimulator::next_stamp() {
    if (cur_stamp_ == std::numeric_limits<uint32_t>::max()) {
        std::fill(net_stamp_.begin(), net_stamp_.end(), 0u);
        std::fill(gate_queued_stamp_.begin(), gate_queued_stamp_.end(), 0u);
        cur_stamp_ = 0;
    }
    ++cur_stamp_;
}

uint64_t FaultSimulator::eval_gate_current(const Gate& g) const {
    switch (g.type) {
        case GateType::AND: {
            uint64_t acc = ~0ULL;
            for (int n : g.input_nets) acc &= get_net_word(n);
            return acc;
        }
        case GateType::NAND: {
            uint64_t acc = ~0ULL;
            for (int n : g.input_nets) acc &= get_net_word(n);
            return ~acc;
        }
        case GateType::OR: {
            uint64_t acc = 0ULL;
            for (int n : g.input_nets) acc |= get_net_word(n);
            return acc;
        }
        case GateType::NOR: {
            uint64_t acc = 0ULL;
            for (int n : g.input_nets) acc |= get_net_word(n);
            return ~acc;
        }
        case GateType::NOT:
            return ~get_net_word(g.input_nets[0]);
        case GateType::BUFF:
            return get_net_word(g.input_nets[0]);
        case GateType::XOR: {
            uint64_t acc = 0ULL;
            for (int n : g.input_nets) acc ^= get_net_word(n);
            return acc;
        }
        case GateType::XNOR: {
            uint64_t acc = 0ULL;
            for (int n : g.input_nets) acc ^= get_net_word(n);
            return ~acc;
        }
    }
    return 0ULL;
}

uint64_t FaultSimulator::eval_gate_override_pin(const Gate& g, int override_idx,
                                                uint64_t override_val) const {
    auto pin_val = [&](int idx) -> uint64_t {
        return (idx == override_idx) ? override_val : good_words_[g.input_nets[idx]];
    };
    const int n_in = static_cast<int>(g.input_nets.size());
    switch (g.type) {
        case GateType::AND: {
            uint64_t acc = ~0ULL;
            for (int i = 0; i < n_in; ++i) acc &= pin_val(i);
            return acc;
        }
        case GateType::NAND: {
            uint64_t acc = ~0ULL;
            for (int i = 0; i < n_in; ++i) acc &= pin_val(i);
            return ~acc;
        }
        case GateType::OR: {
            uint64_t acc = 0ULL;
            for (int i = 0; i < n_in; ++i) acc |= pin_val(i);
            return acc;
        }
        case GateType::NOR: {
            uint64_t acc = 0ULL;
            for (int i = 0; i < n_in; ++i) acc |= pin_val(i);
            return ~acc;
        }
        case GateType::NOT:
            return ~pin_val(0);
        case GateType::BUFF:
            return pin_val(0);
        case GateType::XOR: {
            uint64_t acc = 0ULL;
            for (int i = 0; i < n_in; ++i) acc ^= pin_val(i);
            return acc;
        }
        case GateType::XNOR: {
            uint64_t acc = 0ULL;
            for (int i = 0; i < n_in; ++i) acc ^= pin_val(i);
            return ~acc;
        }
    }
    return 0ULL;
}

void FaultSimulator::load_good_batch(const std::vector<std::vector<uint8_t>>& batch,
                                     size_t start, size_t count) {
    std::fill(pi_words_.begin(), pi_words_.end(), 0ULL);
    const size_t n_pis = ckt_.pi_nets.size();
    for (size_t lane = 0; lane < count; ++lane) {
        const auto& vec = batch[start + lane];
        const uint64_t bit = 1ULL << lane;
        for (size_t i = 0; i < n_pis; ++i) {
            if (vec[i]) pi_words_[i] |= bit;
        }
    }
    simulate_64(ckt_, pi_words_, good_words_);
}

uint64_t FaultSimulator::propagate_fault(int uncollapsed_fault_id, uint64_t valid_mask) {
    const Fault& f = fs_.uncollapsed[uncollapsed_fault_id];
    const FaultLine& line = fs_.lines[f.line_id];
    const int u = line.net_id;
    const uint64_t forced = f.stuck_val ? ~0ULL : 0ULL;

    const uint64_t act_mask = (good_words_[u] ^ forced) & valid_mask;
    if (act_mask == 0ULL) return 0ULL;

    // Case 1: PO-tap branch fault affects only the PO tap.
    if (line.is_po_tap) {
        return act_mask;
    }

    uint64_t detected_mask = 0ULL;
    int start_level = 0;

    if (line.is_branch) {
        // Case 2: Single gate-pin branch fault.
        const Gate& sg = ckt_.gates[line.sink_gate];
        const uint64_t new_out = eval_gate_override_pin(sg, line.sink_input_idx, forced);
        const uint64_t out_diff = (new_out ^ good_words_[sg.output_net]) & valid_mask;
        if (out_diff == 0ULL) return 0ULL;

        next_stamp();
        fault_words_[sg.output_net] = new_out;
        net_stamp_[sg.output_net] = cur_stamp_;

        if (ckt_.nets[sg.output_net].is_po) {
            detected_mask |= out_diff;
        }
        start_level = sg.level + 1;
        for (const auto& fo : ckt_.nets[sg.output_net].fanouts) {
            if (!fo.is_po_tap() && gate_queued_stamp_[fo.gate_id] != cur_stamp_) {
                gate_queued_stamp_[fo.gate_id] = cur_stamp_;
                level_buckets_[ckt_.gates[fo.gate_id].level].push_back(fo.gate_id);
            }
        }
    } else {
        // Case 3: Stem fault affects all fanouts (and PO if net is PO).
        next_stamp();
        fault_words_[u] = forced;
        net_stamp_[u] = cur_stamp_;

        if (ckt_.nets[u].is_po) {
            detected_mask |= act_mask;
        }
        start_level = ckt_.nets[u].level + 1;
        for (const auto& fo : ckt_.nets[u].fanouts) {
            if (!fo.is_po_tap() && gate_queued_stamp_[fo.gate_id] != cur_stamp_) {
                gate_queued_stamp_[fo.gate_id] = cur_stamp_;
                level_buckets_[ckt_.gates[fo.gate_id].level].push_back(fo.gate_id);
            }
        }
    }

    // Event-driven levelized propagation.
    for (int lvl = start_level; lvl <= ckt_.max_level; ++lvl) {
        auto& bucket = level_buckets_[lvl];
        if (bucket.empty()) continue;

        for (int gid : bucket) {
            const Gate& g = ckt_.gates[gid];
            const uint64_t new_val = eval_gate_current(g);
            const int out = g.output_net;
            const uint64_t diff = (new_val ^ good_words_[out]) & valid_mask;
            if (diff != 0ULL) {
                fault_words_[out] = new_val;
                net_stamp_[out] = cur_stamp_;
                if (ckt_.nets[out].is_po) {
                    detected_mask |= diff;
                }
                for (const auto& fo : ckt_.nets[out].fanouts) {
                    if (!fo.is_po_tap() && gate_queued_stamp_[fo.gate_id] != cur_stamp_) {
                        gate_queued_stamp_[fo.gate_id] = cur_stamp_;
                        level_buckets_[ckt_.gates[fo.gate_id].level].push_back(fo.gate_id);
                    }
                }
            }
        }
        bucket.clear();
    }

    return detected_mask;
}

FaultSimResult FaultSimulator::simulate_all(const std::vector<std::vector<uint8_t>>& vectors,
                                            bool drop_faults) {
    const size_t n_eval = fs_.evaluated_ids.size();
    FaultSimResult res;
    res.detected.assign(n_eval, false);
    res.detecting_vectors.resize(n_eval);

    std::vector<int> active;
    active.reserve(n_eval);
    for (size_t i = 0; i < n_eval; ++i) {
        active.push_back(static_cast<int>(i));
    }

    const size_t total_vecs = vectors.size();
    for (size_t start = 0; start < total_vecs; start += 64) {
        if (active.empty()) break;
        const size_t count = std::min<size_t>(64, total_vecs - start);
        const uint64_t valid_mask = (count == 64) ? ~0ULL : ((1ULL << count) - 1ULL);
        load_good_batch(vectors, start, count);

        size_t write_idx = 0;
        for (size_t idx = 0; idx < active.size(); ++idx) {
            const int eval_idx = active[idx];
            const int ufid = fs_.evaluated_ids[eval_idx];
            uint64_t det = propagate_fault(ufid, valid_mask);

            if (det != 0ULL) {
                if (!res.detected[eval_idx]) {
                    res.detected[eval_idx] = true;
                    res.num_detected++;
                }
                if (drop_faults) {
                    int first_bit = __builtin_ctzll(det);
                    res.detecting_vectors[eval_idx].push_back(static_cast<int>(start) + first_bit);
                    continue; // dropped from active list
                } else {
                    uint64_t m = det;
                    while (m != 0ULL) {
                        int b = __builtin_ctzll(m);
                        res.detecting_vectors[eval_idx].push_back(static_cast<int>(start) + b);
                        m &= (m - 1ULL);
                    }
                }
            }
            active[write_idx++] = eval_idx;
        }
        active.resize(write_idx);
    }

    return res;
}

std::vector<uint64_t> FaultSimulator::simulate_batch_subset(
    const std::vector<std::vector<uint8_t>>& batch, const std::vector<int>& eval_indices) {
    std::vector<uint64_t> masks(eval_indices.size(), 0ULL);
    if (batch.empty() || eval_indices.empty()) return masks;

    const size_t count = std::min<size_t>(64, batch.size());
    const uint64_t valid_mask = (count == 64) ? ~0ULL : ((1ULL << count) - 1ULL);
    load_good_batch(batch, 0, count);

    for (size_t i = 0; i < eval_indices.size(); ++i) {
        int ufid = fs_.evaluated_ids[eval_indices[i]];
        masks[i] = propagate_fault(ufid, valid_mask);
    }
    return masks;
}

} // namespace fatag
