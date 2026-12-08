#include "atpg.hpp"
#include "rng.hpp"
#include "simulator.hpp"

#include <algorithm>
#include <cassert>
#include <limits>
#ifdef __EMSCRIPTEN__
#include <chrono>
#else
#include <sys/resource.h>
#endif
#include <utility>

namespace fatag {

namespace {

constexpr int kInfScoap = 1000000;

int sat_add(int a, int b) {
    long long s = static_cast<long long>(a) + static_cast<long long>(b);
    return (s >= kInfScoap) ? kInfScoap : static_cast<int>(s);
}

enum class PodemOutcome {
    DETECTED,
    REDUNDANT,
    ABORTED
};

class PodemSolver {
public:
    PodemSolver(const Circuit& ckt, const FaultSet& fs, const ScoapMetrics& scoap,
                int backtrack_limit, double cpu_deadline)
        : ckt_(ckt),
          fs_(fs),
          scoap_(scoap),
          backtrack_limit_(backtrack_limit),
          cpu_deadline_(cpu_deadline),
          vals_(ckt.nets.size(), kL9_X),
          level_buckets_(static_cast<size_t>(ckt.max_level) + 1),
          queued_stamp_(ckt.gates.size(), 0u),
          xpath_stamp_(ckt.nets.size(), 0u),
          dfront_stamp_(ckt.gates.size(), 0u),
          fcone_stamp_(ckt.nets.size(), 0u),
          po_reach_stamp_(ckt.nets.size(), 0u),
          dom_bfs_stamp_(ckt.nets.size(), 0u),
          req_(ckt.nets.size(), Logic3::X) {
        trail_.reserve(ckt.nets.size() * 2);
        decisions_.reserve(ckt.pi_nets.size() + 1);
    }

    PodemOutcome solve(int uncollapsed_fault_id, std::vector<Logic3>& out_cube) {
        cur_fault_ = fs_.uncollapsed[uncollapsed_fault_id];
        cur_line_ = fs_.lines[cur_fault_.line_id];
        sa_val_ = cur_fault_.stuck_val ? Logic3::ONE : Logic3::ZERO;
        act_val_ = not3(sa_val_);

        // Reset circuit to all-X.
        std::fill(vals_.begin(), vals_.end(), kL9_X);
        trail_.clear();
        decisions_.clear();
        mandatory_nets_.clear();
        backtracks_ = 0;

        // Compute structural post-dominators and mandatory good-machine assignments.
        // If mandatory assignments alone produce a contradiction, the fault is proven redundant!
        if (!compute_mandatory_assignments()) {
            return PodemOutcome::REDUNDANT;
        }

        // Inject initial faulty-machine constant at the fault site.
        if (!cur_line_.is_po_tap) {
            if (!cur_line_.is_branch) {
                int u = cur_line_.net_id;
                vals_[u] = Logic9{Logic3::X, sa_val_};
                propagate_from_net(u, /*record_trail=*/false);
            } else {
                const Gate& sg = ckt_.gates[cur_line_.sink_gate];
                Logic9 new_v = eval_gate_podem(sg);
                if (new_v != vals_[sg.output_net]) {
                    vals_[sg.output_net] = new_v;
                    propagate_from_net(sg.output_net, /*record_trail=*/false);
                }
            }
        }

        // Apply all PIs uniquely forced by mandatory assignments before branching.
        for (int pi : ckt_.pi_nets) {
            if (req_[pi] != Logic3::X) {
                assign_pi_and_imply(pi, req_[pi], /*record_trail=*/false);
            }
        }

        if (is_detected()) {
            extract_cube(out_cube);
            return PodemOutcome::DETECTED;
        }
        if (is_conflict_or_dead()) {
            return PodemOutcome::REDUNDANT;
        }

        // Iterative PODEM search loop (stack-safe on arbitrarily deep circuits).
        while (true) {
            if (is_detected()) {
                extract_cube(out_cube);
                return PodemOutcome::DETECTED;
            }

            bool need_backtrack = is_conflict_or_dead();
            if (!need_backtrack) {
                int obj_net = -1;
                Logic3 obj_val = Logic3::X;
                if (!select_objective(obj_net, obj_val)) {
                    need_backtrack = true;
                } else {
                    int pi_net = -1;
                    Logic3 pi_val = Logic3::X;
                    if (!backtrace(obj_net, obj_val, pi_net, pi_val)) {
                        need_backtrack = true;
                    } else {
                        DecisionFrame frame;
                        frame.pi_net = pi_net;
                        frame.first_val = pi_val;
                        frame.tried_second = false;
                        frame.trail_mark = trail_.size();
                        decisions_.push_back(frame);
                        assign_pi_and_imply(pi_net, pi_val, /*record_trail=*/true);
                        continue;
                    }
                }
            }

            // Backtrack
            bool resumed = false;
            while (!decisions_.empty()) {
                DecisionFrame& top = decisions_.back();
                unwind_trail(top.trail_mark);

                if (!top.tried_second) {
                    ++backtracks_;
                    if (backtracks_ > backtrack_limit_) {
                        return PodemOutcome::ABORTED;
                    }
                    if ((backtracks_ & 63) == 0 && get_process_cpu_seconds() >= cpu_deadline_) {
                        return PodemOutcome::ABORTED;
                    }
                    top.tried_second = true;
                    assign_pi_and_imply(top.pi_net, not3(top.first_val), /*record_trail=*/true);
                    resumed = true;
                    break;
                } else {
                    decisions_.pop_back();
                }
            }

            if (!resumed) {
                return PodemOutcome::REDUNDANT;
            }
        }
    }

private:
    struct DecisionFrame {
        int pi_net = -1;
        Logic3 first_val = Logic3::X;
        bool tried_second = false;
        size_t trail_mark = 0;
    };

    void bump_stamp(uint32_t& stamp, std::vector<uint32_t>& arr) {
        if (stamp == std::numeric_limits<uint32_t>::max()) {
            std::fill(arr.begin(), arr.end(), 0u);
            stamp = 0;
        }
        ++stamp;
    }

    // Computes structural fault cone, post-dominators, and propagates necessary good-machine
    // implications (mandatory assignments). Returns false if a contradiction proves redundancy.
    bool compute_mandatory_assignments() {
        std::fill(req_.begin(), req_.end(), Logic3::X);
        req_queue_.clear();

        auto force_req = [&](int nid, Logic3 v) -> bool {
            if (req_[nid] == v) return true;
            if (req_[nid] != Logic3::X) return false;
            req_[nid] = v;
            req_queue_.push_back(nid);
            return true;
        };

        // 1. Mandatory fault activation: good(u) == act_val_.
        if (!force_req(cur_line_.net_id, act_val_)) return false;

        // 2. Structural fault cone & post-dominator side-input sensitization.
        if (!cur_line_.is_po_tap) {
            const int start_net = cur_line_.is_branch
                                      ? ckt_.gates[cur_line_.sink_gate].output_net
                                      : cur_line_.net_id;

            // Forward BFS from start_net -> fcone_stamp_
            bump_stamp(cur_fc_stamp_, fcone_stamp_);
            bfs_q_.clear();
            fcone_stamp_[start_net] = cur_fc_stamp_;
            bfs_q_.push_back(start_net);

            // Also track parent pointers to extract one path to a PO.
            std::vector<int> parent_net(ckt_.nets.size(), -1);
            int reached_po = ckt_.nets[start_net].is_po ? start_net : -1;

            for (size_t head = 0; head < bfs_q_.size(); ++head) {
                int u = bfs_q_[head];
                for (const auto& fo : ckt_.nets[u].fanouts) {
                    if (fo.is_po_tap()) continue;
                    int out = ckt_.gates[fo.gate_id].output_net;
                    if (fcone_stamp_[out] != cur_fc_stamp_) {
                        fcone_stamp_[out] = cur_fc_stamp_;
                        parent_net[out] = u;
                        bfs_q_.push_back(out);
                        if (reached_po < 0 && ckt_.nets[out].is_po) {
                            reached_po = out;
                        }
                    }
                }
            }

            // No structural path from fault site to any PO => immediately redundant!
            if (reached_po < 0) return false;

            // For a gate-pin branch fault, sink_gate itself is a mandatory dominator.
            auto constrain_dominator_gate = [&](const Gate& g) -> bool {
                Logic3 nc = non_controlling_value(g.type);
                if (nc == Logic3::X) return true;
                for (size_t k = 0; k < g.input_nets.size(); ++k) {
                    if (cur_line_.is_branch && g.id == cur_line_.sink_gate &&
                        static_cast<int>(k) == cur_line_.sink_input_idx) {
                        continue;
                    }
                    int in_net = g.input_nets[k];
                    if (fcone_stamp_[in_net] != cur_fc_stamp_) {
                        if (!force_req(in_net, nc)) return false;
                    }
                }
                return true;
            };

            if (cur_line_.is_branch) {
                if (!constrain_dominator_gate(ckt_.gates[cur_line_.sink_gate])) {
                    return false;
                }
            }

            // Reconstruct the witness path from start_net to reached_po.
            // Every strict post-dominator of start_net must lie on this path.
            if (reached_po != start_net) {
                std::vector<int> path_nets;
                for (int cur = reached_po; cur != start_net && cur >= 0; cur = parent_net[cur]) {
                    path_nets.push_back(cur);
                }

                // Test each candidate net on the witness path by blocking it in a BFS from start_net.
                for (int cand : path_nets) {
                    bump_stamp(cur_dom_stamp_, dom_bfs_stamp_);
                    dom_q_.clear();
                    dom_bfs_stamp_[start_net] = cur_dom_stamp_;
                    dom_q_.push_back(start_net);
                    bool can_bypass = ckt_.nets[start_net].is_po;

                    for (size_t h = 0; h < dom_q_.size() && !can_bypass; ++h) {
                        int u = dom_q_[h];
                        for (const auto& fo : ckt_.nets[u].fanouts) {
                            if (fo.is_po_tap()) {
                                can_bypass = true;
                                break;
                            }
                            int out = ckt_.gates[fo.gate_id].output_net;
                            if (out == cand) continue;
                            if (fcone_stamp_[out] != cur_fc_stamp_) continue;
                            if (dom_bfs_stamp_[out] == cur_dom_stamp_) continue;
                            if (ckt_.nets[out].is_po) {
                                can_bypass = true;
                                break;
                            }
                            dom_bfs_stamp_[out] = cur_dom_stamp_;
                            dom_q_.push_back(out);
                        }
                    }

                    if (!can_bypass) {
                        // cand is an exact post-dominator of start_net!
                        int drv = ckt_.nets[cand].driver_gate;
                        if (drv >= 0) {
                            if (!constrain_dominator_gate(ckt_.gates[drv])) {
                                return false;
                            }
                        }
                    }
                }
            }
        }

        // 3. Helper to propagate forced forward & backward good-machine implications to fixpoint.
        auto check_gate_implications = [&](const Gate& g) -> bool {
            Logic3 fwd = eval_gate3(g.type, g.input_nets, req_);
            if (fwd != Logic3::X) {
                if (!force_req(g.output_net, fwd)) return false;
            }

            Logic3 out_v = req_[g.output_net];
            if (out_v == Logic3::X) return true;

            switch (g.type) {
                case GateType::NOT:
                    return force_req(g.input_nets[0], not3(out_v));
                case GateType::BUFF:
                    return force_req(g.input_nets[0], out_v);
                case GateType::AND:
                case GateType::NAND: {
                    Logic3 eff = (g.type == GateType::NAND) ? not3(out_v) : out_v;
                    if (eff == Logic3::ONE) {
                        for (int in : g.input_nets) {
                            if (!force_req(in, Logic3::ONE)) return false;
                        }
                    } else {
                        int x_cnt = 0;
                        int last_x = -1;
                        bool has_zero = false;
                        for (int in : g.input_nets) {
                            if (req_[in] == Logic3::ZERO) { has_zero = true; break; }
                            if (req_[in] == Logic3::X) { ++x_cnt; last_x = in; }
                        }
                        if (!has_zero) {
                            if (x_cnt == 0) return false;
                            if (x_cnt == 1 && !force_req(last_x, Logic3::ZERO)) return false;
                        }
                    }
                    return true;
                }
                case GateType::OR:
                case GateType::NOR: {
                    Logic3 eff = (g.type == GateType::NOR) ? not3(out_v) : out_v;
                    if (eff == Logic3::ZERO) {
                        for (int in : g.input_nets) {
                            if (!force_req(in, Logic3::ZERO)) return false;
                        }
                    } else {
                        int x_cnt = 0;
                        int last_x = -1;
                        bool has_one = false;
                        for (int in : g.input_nets) {
                            if (req_[in] == Logic3::ONE) { has_one = true; break; }
                            if (req_[in] == Logic3::X) { ++x_cnt; last_x = in; }
                        }
                        if (!has_one) {
                            if (x_cnt == 0) return false;
                            if (x_cnt == 1 && !force_req(last_x, Logic3::ONE)) return false;
                        }
                    }
                    return true;
                }
                case GateType::XOR:
                case GateType::XNOR: {
                    int x_cnt = 0;
                    int last_x = -1;
                    uint8_t parity = (g.type == GateType::XNOR) ? 1u : 0u;
                    for (int in : g.input_nets) {
                        if (req_[in] == Logic3::X) {
                            ++x_cnt;
                            last_x = in;
                        } else if (req_[in] == Logic3::ONE) {
                            parity ^= 1u;
                        }
                    }
                    uint8_t want = (out_v == Logic3::ONE) ? 1u : 0u;
                    if (x_cnt == 0) {
                        if (parity != want) return false;
                    } else if (x_cnt == 1) {
                        Logic3 need = ((parity ^ want) != 0u) ? Logic3::ONE : Logic3::ZERO;
                        if (!force_req(last_x, need)) return false;
                    }
                    return true;
                }
            }
            return true;
        };

        size_t req_head = 0;
        auto propagate_reqs = [&]() -> bool {
            while (req_head < req_queue_.size()) {
                int nid = req_queue_[req_head++];
                int drv = ckt_.nets[nid].driver_gate;
                if (drv >= 0) {
                    if (!check_gate_implications(ckt_.gates[drv])) return false;
                }
                for (const auto& fo : ckt_.nets[nid].fanouts) {
                    if (!fo.is_po_tap()) {
                        if (!check_gate_implications(ckt_.gates[fo.gate_id])) return false;
                    }
                }
            }
            return true;
        };

        if (!propagate_reqs()) return false;

        // 4. Iterative blocked-cone unique sensitization (SOCRATES-style mandatory check):
        // Simulate mandatory good/off-cone assignments in 9-valued logic over the fault cone.
        // If all propagation paths to POs are blocked -> proven redundant in 0 backtracks!
        // If new post-dominators emerge in the surviving cone -> add their side inputs and repeat.
        if (!cur_line_.is_po_tap) {
            const int start_net = cur_line_.is_branch
                                      ? ckt_.gates[cur_line_.sink_gate].output_net
                                      : cur_line_.net_id;

            // Collect fault-cone gates in topological order once.
            std::vector<int> fcone_gates;
            for (int gid : ckt_.topo_gates) {
                int out = ckt_.gates[gid].output_net;
                if (fcone_stamp_[out] == cur_fc_stamp_) {
                    fcone_gates.push_back(gid);
                }
            }

            std::vector<Logic9> cvals(ckt_.nets.size(), kL9_X);
            std::vector<int> parent_net(ckt_.nets.size(), -1);

            for (int iter = 0; iter < 8; ++iter) {
                const size_t prev_req_count = req_queue_.size();

                // Initialize cvals with all mandatory good-machine values and off-cone faulty values.
                std::fill(cvals.begin(), cvals.end(), kL9_X);
                for (int nid : req_queue_) {
                    Logic3 rv = req_[nid];
                    if (fcone_stamp_[nid] != cur_fc_stamp_) {
                        cvals[nid] = Logic9{rv, rv};
                    } else {
                        cvals[nid].good = rv;
                    }
                }
                if (!cur_line_.is_branch) {
                    cvals[cur_line_.net_id].faulty = sa_val_;
                }

                // Evaluate fault-cone gates in topological order.
                for (int gid : fcone_gates) {
                    const Gate& g = ckt_.gates[gid];
                    const size_t n = g.input_nets.size();
                    Logic9 small_buf[16];
                    std::vector<Logic9> large_buf;
                    Logic9* buf = small_buf;
                    if (n > 16) {
                        large_buf.resize(n);
                        buf = large_buf.data();
                    }
                    for (size_t k = 0; k < n; ++k) {
                        int in_n = g.input_nets[k];
                        if (cur_line_.is_branch && cur_line_.sink_gate == gid &&
                            cur_line_.sink_input_idx == static_cast<int>(k)) {
                            buf[k] = Logic9{cvals[in_n].good, sa_val_};
                        } else {
                            buf[k] = cvals[in_n];
                        }
                    }
                    Logic9 ev = eval_gate9_from_vals(g.type, buf, n);
                    int out = g.output_net;
                    if (req_[out] != Logic3::X) {
                        if (ev.good != Logic3::X && ev.good != req_[out]) return false;
                        ev.good = req_[out];
                    }
                    if (!cur_line_.is_branch && out == cur_line_.net_id) {
                        ev.faulty = sa_val_;
                    }
                    cvals[out] = ev;
                }

                // Verify at least one surviving propagation path from start_net to a PO.
                if (!cvals[start_net].may_propagate()) return false;

                bump_stamp(cur_dom_stamp_, dom_bfs_stamp_);
                dom_q_.clear();
                std::fill(parent_net.begin(), parent_net.end(), -1);
                dom_bfs_stamp_[start_net] = cur_dom_stamp_;
                dom_q_.push_back(start_net);
                int reached_po = ckt_.nets[start_net].is_po ? start_net : -1;

                for (size_t h = 0; h < dom_q_.size(); ++h) {
                    int u = dom_q_[h];
                    for (const auto& fo : ckt_.nets[u].fanouts) {
                        if (fo.is_po_tap()) continue;
                        int out = ckt_.gates[fo.gate_id].output_net;
                        if (fcone_stamp_[out] != cur_fc_stamp_) continue;
                        if (dom_bfs_stamp_[out] == cur_dom_stamp_) continue;
                        if (!cvals[out].may_propagate()) continue;
                        dom_bfs_stamp_[out] = cur_dom_stamp_;
                        parent_net[out] = u;
                        dom_q_.push_back(out);
                        if (reached_po < 0 && ckt_.nets[out].is_po) {
                            reached_po = out;
                        }
                    }
                }

                if (reached_po < 0) return false; // All PO paths blocked by mandatory assignments!

                // Find any new dynamic post-dominators in the surviving propagation subgraph.
                if (reached_po != start_net) {
                    std::vector<int> path_nets;
                    for (int cur = reached_po; cur != start_net && cur >= 0; cur = parent_net[cur]) {
                        path_nets.push_back(cur);
                    }
                    for (int cand : path_nets) {
                        bump_stamp(cur_dom_stamp_, dom_bfs_stamp_);
                        dom_q_.clear();
                        dom_bfs_stamp_[start_net] = cur_dom_stamp_;
                        dom_q_.push_back(start_net);
                        bool can_bypass = ckt_.nets[start_net].is_po;

                        for (size_t h = 0; h < dom_q_.size() && !can_bypass; ++h) {
                            int u = dom_q_[h];
                            for (const auto& fo : ckt_.nets[u].fanouts) {
                                if (fo.is_po_tap()) {
                                    can_bypass = true;
                                    break;
                                }
                                int out = ckt_.gates[fo.gate_id].output_net;
                                if (out == cand) continue;
                                if (fcone_stamp_[out] != cur_fc_stamp_) continue;
                                if (dom_bfs_stamp_[out] == cur_dom_stamp_) continue;
                                if (!cvals[out].may_propagate()) continue;
                                if (ckt_.nets[out].is_po) {
                                    can_bypass = true;
                                    break;
                                }
                                dom_bfs_stamp_[out] = cur_dom_stamp_;
                                dom_q_.push_back(out);
                            }
                        }

                        if (!can_bypass) {
                            int drv = ckt_.nets[cand].driver_gate;
                            if (drv >= 0) {
                                const Gate& dg = ckt_.gates[drv];
                                Logic3 nc = non_controlling_value(dg.type);
                                if (nc != Logic3::X) {
                                    for (size_t k = 0; k < dg.input_nets.size(); ++k) {
                                        if (cur_line_.is_branch && dg.id == cur_line_.sink_gate &&
                                            static_cast<int>(k) == cur_line_.sink_input_idx) {
                                            continue;
                                        }
                                        int in_net = dg.input_nets[k];
                                        if (fcone_stamp_[in_net] != cur_fc_stamp_) {
                                            if (!force_req(in_net, nc)) return false;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                if (req_queue_.size() == prev_req_count) break;
                if (!propagate_reqs()) return false;
            }
        }

        // Save non-PI mandatory nets for rapid conflict checking and justification during PODEM.
        mandatory_nets_.reserve(req_queue_.size());
        for (int nid : req_queue_) {
            if (!ckt_.nets[nid].is_pi) {
                mandatory_nets_.emplace_back(nid, req_[nid]);
            }
        }
        return true;
    }

    Logic9 effective_pin_val(const Gate& g, int input_idx) const {
        int nid = g.input_nets[input_idx];
        if (cur_line_.is_branch && !cur_line_.is_po_tap &&
            cur_line_.sink_gate == g.id && cur_line_.sink_input_idx == input_idx) {
            return Logic9{vals_[nid].good, sa_val_};
        }
        return vals_[nid];
    }

    Logic9 eval_gate_podem(const Gate& g) const {
        const size_t n = g.input_nets.size();
        Logic9 small_buf[16];
        std::vector<Logic9> large_buf;
        Logic9* buf = small_buf;
        if (n > 16) {
            large_buf.resize(n);
            buf = large_buf.data();
        }
        for (size_t i = 0; i < n; ++i) {
            buf[i] = effective_pin_val(g, static_cast<int>(i));
        }
        Logic9 out = eval_gate9_from_vals(g.type, buf, n);
        if (!cur_line_.is_branch && cur_line_.net_id == g.output_net) {
            out.faulty = sa_val_;
        }
        return out;
    }

    void set_net_val(int nid, Logic9 new_v, bool record_trail) {
        if (vals_[nid] == new_v) return;
        if (record_trail) {
            trail_.emplace_back(nid, vals_[nid]);
        }
        vals_[nid] = new_v;
    }

    void unwind_trail(size_t mark) {
        while (trail_.size() > mark) {
            const auto& [nid, old_v] = trail_.back();
            vals_[nid] = old_v;
            trail_.pop_back();
        }
    }

    void assign_pi_and_imply(int pi_net, Logic3 v, bool record_trail) {
        Logic9 nv{v, v};
        if (!cur_line_.is_branch && !cur_line_.is_po_tap && cur_line_.net_id == pi_net) {
            nv.faulty = sa_val_;
        }
        if (vals_[pi_net] == nv) return;
        set_net_val(pi_net, nv, record_trail);
        propagate_from_net(pi_net, record_trail);
    }

    void propagate_from_net(int start_net, bool record_trail) {
        bump_stamp(cur_q_stamp_, queued_stamp_);
        int min_lvl = ckt_.max_level + 1;
        for (const auto& fo : ckt_.nets[start_net].fanouts) {
            if (!fo.is_po_tap() && queued_stamp_[fo.gate_id] != cur_q_stamp_) {
                queued_stamp_[fo.gate_id] = cur_q_stamp_;
                int lvl = ckt_.gates[fo.gate_id].level;
                level_buckets_[lvl].push_back(fo.gate_id);
                if (lvl < min_lvl) min_lvl = lvl;
            }
        }
        if (min_lvl > ckt_.max_level) return;

        for (int lvl = min_lvl; lvl <= ckt_.max_level; ++lvl) {
            auto& bucket = level_buckets_[lvl];
            if (bucket.empty()) continue;
            for (int gid : bucket) {
                const Gate& g = ckt_.gates[gid];
                Logic9 nv = eval_gate_podem(g);
                if (nv != vals_[g.output_net]) {
                    set_net_val(g.output_net, nv, record_trail);
                    for (const auto& fo : ckt_.nets[g.output_net].fanouts) {
                        if (!fo.is_po_tap() && queued_stamp_[fo.gate_id] != cur_q_stamp_) {
                            queued_stamp_[fo.gate_id] = cur_q_stamp_;
                            level_buckets_[ckt_.gates[fo.gate_id].level].push_back(fo.gate_id);
                        }
                    }
                }
            }
            bucket.clear();
        }
    }

    bool is_detected() const {
        if (cur_line_.is_po_tap) {
            return vals_[cur_line_.net_id].good == act_val_;
        }
        for (int po : ckt_.po_nets) {
            if (vals_[po].is_d_or_dbar()) return true;
        }
        return false;
    }

    bool has_xpath_from_net(int start_net) {
        if (!vals_[start_net].may_propagate()) return false;
        if (ckt_.nets[start_net].is_po) return true;

        bump_stamp(cur_x_stamp_, xpath_stamp_);
        xpath_stack_.clear();
        xpath_stamp_[start_net] = cur_x_stamp_;
        xpath_stack_.push_back(start_net);

        while (!xpath_stack_.empty()) {
            int u = xpath_stack_.back();
            xpath_stack_.pop_back();
            for (const auto& fo : ckt_.nets[u].fanouts) {
                if (fo.is_po_tap()) return true;
                int out = ckt_.gates[fo.gate_id].output_net;
                if (xpath_stamp_[out] == cur_x_stamp_) continue;
                if (!vals_[out].may_propagate()) continue;
                if (ckt_.nets[out].is_po) return true;
                xpath_stamp_[out] = cur_x_stamp_;
                xpath_stack_.push_back(out);
            }
        }
        return false;
    }

    void collect_d_frontier() {
        d_frontier_.clear();
        if (cur_line_.is_po_tap) return;

        bump_stamp(cur_d_stamp_, dfront_stamp_);
        dfs_nets_.clear();

        if (cur_line_.is_branch) {
            const Gate& sg = ckt_.gates[cur_line_.sink_gate];
            Logic9 out_v = vals_[sg.output_net];
            if (out_v.has_x()) {
                if (has_xpath_from_net(sg.output_net)) {
                    d_frontier_.push_back(sg.id);
                }
                return;
            }
            if (out_v.is_d_or_dbar()) {
                dfs_nets_.push_back(sg.output_net);
            }
        } else {
            int u = cur_line_.net_id;
            if (vals_[u].is_d_or_dbar()) {
                dfs_nets_.push_back(u);
            }
        }

        std::vector<int> raw_candidates;
        size_t head = 0;
        while (head < dfs_nets_.size()) {
            int u = dfs_nets_[head++];
            for (const auto& fo : ckt_.nets[u].fanouts) {
                if (fo.is_po_tap()) continue;
                int gid = fo.gate_id;
                if (dfront_stamp_[gid] == cur_d_stamp_) continue;
                dfront_stamp_[gid] = cur_d_stamp_;
                int out = ckt_.gates[gid].output_net;
                if (vals_[out].is_d_or_dbar()) {
                    dfs_nets_.push_back(out);
                } else if (vals_[out].has_x()) {
                    raw_candidates.push_back(gid);
                }
            }
        }

        for (int gid : raw_candidates) {
            if (has_xpath_from_net(ckt_.gates[gid].output_net)) {
                d_frontier_.push_back(gid);
            }
        }
    }

    bool is_conflict_or_dead() {
        // 1. Check all mandatory good-machine net requirements (includes fault activation!).
        for (const auto& [nid, req_v] : mandatory_nets_) {
            Logic3 gv = vals_[nid].good;
            if (gv != Logic3::X && gv != req_v) {
                return true;
            }
        }

        int u = cur_line_.net_id;
        if (vals_[u].good == sa_val_) return true;
        if (cur_line_.is_po_tap) return false;

        // 2. If not yet activated, verify X-path from fault site to a PO.
        if (vals_[u].good == Logic3::X) {
            if (cur_line_.is_branch) {
                return !has_xpath_from_net(ckt_.gates[cur_line_.sink_gate].output_net);
            } else {
                return !has_xpath_from_net(u);
            }
        }

        // 3. Activated: verify non-empty X-path-filtered D-frontier.
        collect_d_frontier();
        return d_frontier_.empty();
    }

    bool select_objective(int& out_net, Logic3& out_val) {
        // 1. Fail-first on unsatisfied mandatory constraints (hardest CC first).
        int best_m_net = -1;
        Logic3 best_m_val = Logic3::X;
        int best_m_cost = -1;
        for (const auto& [nid, req_v] : mandatory_nets_) {
            if (vals_[nid].good != Logic3::X) continue;
            int cost = (req_v == Logic3::ZERO) ? scoap_.cc0[nid] : scoap_.cc1[nid];
            if (cost > best_m_cost) {
                best_m_cost = cost;
                best_m_net = nid;
                best_m_val = req_v;
            }
        }
        if (best_m_net >= 0) {
            out_net = best_m_net;
            out_val = best_m_val;
            return true;
        }

        // 2. Fault site activation (if PI fault not yet assigned).
        int u = cur_line_.net_id;
        if (vals_[u].good == Logic3::X) {
            out_net = u;
            out_val = act_val_;
            return true;
        }

        if (d_frontier_.empty()) return false;

        // 3. D-frontier gate with minimum SCOAP observability CO.
        int best_gate = d_frontier_[0];
        int best_co = scoap_.co[ckt_.gates[best_gate].output_net];
        for (size_t i = 1; i < d_frontier_.size(); ++i) {
            int gid = d_frontier_[i];
            int co = scoap_.co[ckt_.gates[gid].output_net];
            if (co < best_co) {
                best_co = co;
                best_gate = gid;
            }
        }

        const Gate& g = ckt_.gates[best_gate];
        Logic3 nc = non_controlling_value(g.type);
        // For AND/NAND/OR/NOR, ALL side inputs must be set to nc => fail-first (pick hardest CC!).
        bool fail_first = (nc != Logic3::X);

        int best_in = -1;
        int best_cost = fail_first ? -1 : (kInfScoap + 1);
        bool best_good_x = false;

        for (size_t i = 0; i < g.input_nets.size(); ++i) {
            if (cur_line_.is_branch && !cur_line_.is_po_tap &&
                cur_line_.sink_gate == g.id && cur_line_.sink_input_idx == static_cast<int>(i)) {
                continue;
            }
            int nid = g.input_nets[i];
            if (!vals_[nid].has_x()) continue;

            bool gx = (vals_[nid].good == Logic3::X);
            int cost = (nc == Logic3::ONE) ? scoap_.cc1[nid]
                       : (nc == Logic3::ZERO ? scoap_.cc0[nid]
                                             : std::min(scoap_.cc0[nid], scoap_.cc1[nid]));
            bool better = false;
            if (best_in < 0) {
                better = true;
            } else if (gx != best_good_x) {
                better = gx;
            } else {
                better = fail_first ? (cost > best_cost) : (cost < best_cost);
            }
            if (better) {
                best_in = nid;
                best_cost = cost;
                best_good_x = gx;
            }
        }

        if (best_in < 0) return false;
        out_net = best_in;
        if (nc != Logic3::X) {
            out_val = nc;
        } else {
            out_val = (scoap_.cc0[best_in] <= scoap_.cc1[best_in]) ? Logic3::ZERO : Logic3::ONE;
        }
        return true;
    }

    bool backtrace(int target_net, Logic3 target_val, int& out_pi, Logic3& out_val) const {
        int cur = target_net;
        Logic3 v = target_val;

        while (!ckt_.nets[cur].is_pi) {
            int drv = ckt_.nets[cur].driver_gate;
            if (drv < 0) return false;
            const Gate& g = ckt_.gates[drv];

            bool inv = is_inverting_gate(g.type);
            if (inv) v = not3(v);

            Logic3 ctrl = controlling_value(g.type);
            bool need_hardest = (ctrl != Logic3::X && v != ctrl);

            if (g.type == GateType::XOR || g.type == GateType::XNOR) {
                uint8_t known_parity = 0;
                for (int nid : g.input_nets) {
                    if (vals_[nid].good == Logic3::ONE) known_parity ^= 1u;
                }
                if (known_parity) v = not3(v);
            }

            int chosen = -1;
            int chosen_cost = need_hardest ? -1 : (kInfScoap + 1);
            bool chosen_good_x = false;

            for (int nid : g.input_nets) {
                if (!vals_[nid].has_x()) continue;
                bool gx = (vals_[nid].good == Logic3::X);
                int cost = (v == Logic3::ZERO) ? scoap_.cc0[nid] : scoap_.cc1[nid];

                bool better = false;
                if (chosen < 0) {
                    better = true;
                } else if (gx != chosen_good_x) {
                    better = gx;
                } else {
                    better = need_hardest ? (cost > chosen_cost) : (cost < chosen_cost);
                }
                if (better) {
                    chosen = nid;
                    chosen_cost = cost;
                    chosen_good_x = gx;
                }
            }

            if (chosen < 0) return false;
            cur = chosen;
        }

        if (vals_[cur].good != Logic3::X) return false;
        out_pi = cur;
        out_val = v;
        return true;
    }

    void extract_cube(std::vector<Logic3>& out_cube) const {
        out_cube.resize(ckt_.pi_nets.size());
        for (size_t i = 0; i < ckt_.pi_nets.size(); ++i) {
            out_cube[i] = vals_[ckt_.pi_nets[i]].good;
        }
    }

    const Circuit& ckt_;
    const FaultSet& fs_;
    const ScoapMetrics& scoap_;
    int backtrack_limit_;
    double cpu_deadline_;

    Fault cur_fault_;
    FaultLine cur_line_;
    Logic3 sa_val_ = Logic3::ZERO;
    Logic3 act_val_ = Logic3::ONE;

    std::vector<Logic9> vals_;
    std::vector<std::pair<int, Logic9>> trail_;
    std::vector<DecisionFrame> decisions_;
    int backtracks_ = 0;

    std::vector<std::vector<int>> level_buckets_;
    std::vector<uint32_t> queued_stamp_;
    uint32_t cur_q_stamp_ = 0;

    std::vector<uint32_t> xpath_stamp_;
    std::vector<int> xpath_stack_;
    uint32_t cur_x_stamp_ = 0;

    std::vector<uint32_t> dfront_stamp_;
    std::vector<int> dfs_nets_;
    std::vector<int> d_frontier_;
    uint32_t cur_d_stamp_ = 0;

    std::vector<uint32_t> fcone_stamp_;
    std::vector<uint32_t> po_reach_stamp_;
    std::vector<uint32_t> dom_bfs_stamp_;
    std::vector<int> bfs_q_;
    std::vector<int> dom_q_;
    uint32_t cur_fc_stamp_ = 0;
    uint32_t cur_dom_stamp_ = 0;

    std::vector<Logic3> req_;
    std::vector<int> req_queue_;
    std::vector<std::pair<int, Logic3>> mandatory_nets_;
};

} // namespace

double get_process_cpu_seconds() {
#ifdef __EMSCRIPTEN__
    using clock = std::chrono::steady_clock;
    static const auto kOrigin = clock::now();
    return std::chrono::duration<double>(clock::now() - kOrigin).count();
#else
    struct rusage ru{};
    if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
    double user = static_cast<double>(ru.ru_utime.tv_sec) +
                  static_cast<double>(ru.ru_utime.tv_usec) * 1e-6;
    double sys = static_cast<double>(ru.ru_stime.tv_sec) +
                 static_cast<double>(ru.ru_stime.tv_usec) * 1e-6;
    return user + sys;
#endif
}

ScoapMetrics compute_scoap(const Circuit& ckt) {
    const size_t n_nets = ckt.nets.size();
    ScoapMetrics m;
    m.cc0.assign(n_nets, kInfScoap);
    m.cc1.assign(n_nets, kInfScoap);
    m.co.assign(n_nets, kInfScoap);

    for (int pi : ckt.pi_nets) {
        m.cc0[pi] = 1;
        m.cc1[pi] = 1;
    }

    for (int gid : ckt.topo_gates) {
        const Gate& g = ckt.gates[gid];
        int out = g.output_net;
        switch (g.type) {
            case GateType::AND:
            case GateType::NAND: {
                int min0 = kInfScoap;
                int sum1 = 0;
                for (int n : g.input_nets) {
                    min0 = std::min(min0, m.cc0[n]);
                    sum1 = sat_add(sum1, m.cc1[n]);
                }
                int c0 = sat_add(min0, 1);
                int c1 = sat_add(sum1, 1);
                m.cc0[out] = (g.type == GateType::AND) ? c0 : c1;
                m.cc1[out] = (g.type == GateType::AND) ? c1 : c0;
                break;
            }
            case GateType::OR:
            case GateType::NOR: {
                int sum0 = 0;
                int min1 = kInfScoap;
                for (int n : g.input_nets) {
                    sum0 = sat_add(sum0, m.cc0[n]);
                    min1 = std::min(min1, m.cc1[n]);
                }
                int c0 = sat_add(sum0, 1);
                int c1 = sat_add(min1, 1);
                m.cc0[out] = (g.type == GateType::OR) ? c0 : c1;
                m.cc1[out] = (g.type == GateType::OR) ? c1 : c0;
                break;
            }
            case GateType::NOT:
                m.cc0[out] = sat_add(m.cc1[g.input_nets[0]], 1);
                m.cc1[out] = sat_add(m.cc0[g.input_nets[0]], 1);
                break;
            case GateType::BUFF:
                m.cc0[out] = sat_add(m.cc0[g.input_nets[0]], 1);
                m.cc1[out] = sat_add(m.cc1[g.input_nets[0]], 1);
                break;
            case GateType::XOR:
            case GateType::XNOR: {
                int cur0 = m.cc0[g.input_nets[0]];
                int cur1 = m.cc1[g.input_nets[0]];
                for (size_t i = 1; i < g.input_nets.size(); ++i) {
                    int b0 = m.cc0[g.input_nets[i]];
                    int b1 = m.cc1[g.input_nets[i]];
                    int nxt0 = std::min(sat_add(cur0, b0), sat_add(cur1, b1));
                    int nxt1 = std::min(sat_add(cur0, b1), sat_add(cur1, b0));
                    cur0 = nxt0;
                    cur1 = nxt1;
                }
                int c0 = sat_add(cur0, 1);
                int c1 = sat_add(cur1, 1);
                m.cc0[out] = (g.type == GateType::XOR) ? c0 : c1;
                m.cc1[out] = (g.type == GateType::XOR) ? c1 : c0;
                break;
            }
        }
    }

    for (int po : ckt.po_nets) {
        m.co[po] = 0;
    }

    for (auto it = ckt.topo_gates.rbegin(); it != ckt.topo_gates.rend(); ++it) {
        const Gate& g = ckt.gates[*it];
        int out_co = m.co[g.output_net];
        if (out_co >= kInfScoap) continue;

        const size_t n = g.input_nets.size();
        switch (g.type) {
            case GateType::AND:
            case GateType::NAND: {
                int total1 = 0;
                for (int nid : g.input_nets) total1 = sat_add(total1, m.cc1[nid]);
                for (size_t i = 0; i < n; ++i) {
                    int nid = g.input_nets[i];
                    int other = (total1 >= kInfScoap) ? kInfScoap : std::max(0, total1 - m.cc1[nid]);
                    int cand = sat_add(sat_add(out_co, other), 1);
                    if (cand < m.co[nid]) m.co[nid] = cand;
                }
                break;
            }
            case GateType::OR:
            case GateType::NOR: {
                int total0 = 0;
                for (int nid : g.input_nets) total0 = sat_add(total0, m.cc0[nid]);
                for (size_t i = 0; i < n; ++i) {
                    int nid = g.input_nets[i];
                    int other = (total0 >= kInfScoap) ? kInfScoap : std::max(0, total0 - m.cc0[nid]);
                    int cand = sat_add(sat_add(out_co, other), 1);
                    if (cand < m.co[nid]) m.co[nid] = cand;
                }
                break;
            }
            case GateType::NOT:
            case GateType::BUFF: {
                int nid = g.input_nets[0];
                int cand = sat_add(out_co, 1);
                if (cand < m.co[nid]) m.co[nid] = cand;
                break;
            }
            case GateType::XOR:
            case GateType::XNOR: {
                int total_min = 0;
                for (int nid : g.input_nets) {
                    total_min = sat_add(total_min, std::min(m.cc0[nid], m.cc1[nid]));
                }
                for (size_t i = 0; i < n; ++i) {
                    int nid = g.input_nets[i];
                    int self_min = std::min(m.cc0[nid], m.cc1[nid]);
                    int other = (total_min >= kInfScoap) ? kInfScoap : std::max(0, total_min - self_min);
                    int cand = sat_add(sat_add(out_co, other), 1);
                    if (cand < m.co[nid]) m.co[nid] = cand;
                }
                break;
            }
        }
    }

    return m;
}

AtpgResult run_faultsim_mode(const Circuit& ckt, const FaultSet& fs, const CliOptions& opts,
                             const std::vector<std::vector<Logic3>>& input_vectors) {
    const double t0 = get_process_cpu_seconds();
    DeterministicRng rng(opts.seed);

    AtpgResult res;
    res.algorithm = "FAULTSIM";
    res.vectors.reserve(input_vectors.size());
    for (const auto& v3 : input_vectors) {
        res.vectors.push_back(fill_vector(v3, opts.fill, rng));
    }

    FaultSimulator fsim(ckt, fs);
    auto sim_res = fsim.simulate_all(res.vectors, !opts.no_drop);

    const size_t n_eval = fs.evaluated_ids.size();
    res.status.assign(n_eval, FaultStatus::UNDETECTED);
    for (size_t i = 0; i < n_eval; ++i) {
        if (sim_res.detected[i]) {
            res.status[i] = FaultStatus::DETECTED;
        }
    }
    res.detecting_vectors = std::move(sim_res.detecting_vectors);
    res.patterns_before_compaction = res.vectors.size();
    res.patterns_after_compaction = res.vectors.size();
    res.num_detected = sim_res.num_detected;
    res.num_undetectable = 0;
    res.num_aborted = n_eval - res.num_detected;
    res.cpu_time_sec = std::max(0.0, get_process_cpu_seconds() - t0);
    return res;
}

AtpgResult run_atpg(const Circuit& ckt, const FaultSet& fs, const CliOptions& opts,
                    const std::vector<std::vector<Logic3>>& seed_vectors) {
    const double t_start = get_process_cpu_seconds();
    const double cpu_deadline = t_start + opts.time_limit;

    DeterministicRng rng(opts.seed);
    FaultSimulator fsim(ckt, fs);

    const size_t n_eval = fs.evaluated_ids.size();
    const size_t n_pis = ckt.pi_nets.size();

    AtpgResult res;
    res.algorithm = "PODEM";
    res.status.assign(n_eval, FaultStatus::UNDETECTED);

    std::vector<int> remaining;
    remaining.reserve(n_eval);
    for (size_t i = 0; i < n_eval; ++i) {
        remaining.push_back(static_cast<int>(i));
    }

    std::vector<std::vector<uint8_t>> raw_patterns;

    auto accept_useful_batch = [&](const std::vector<std::vector<uint8_t>>& batch) -> size_t {
        if (batch.empty() || remaining.empty()) return 0;
        auto masks = fsim.simulate_batch_subset(batch, remaining);

        uint64_t useful_lanes = 0ULL;
        size_t newly_detected = 0;
        size_t write_idx = 0;

        for (size_t i = 0; i < remaining.size(); ++i) {
            int eval_idx = remaining[i];
            if (masks[i] != 0ULL) {
                int first_lane = __builtin_ctzll(masks[i]);
                useful_lanes |= (1ULL << first_lane);
                res.status[eval_idx] = FaultStatus::DETECTED;
                ++newly_detected;
            } else {
                remaining[write_idx++] = eval_idx;
            }
        }
        remaining.resize(write_idx);

        for (size_t lane = 0; lane < batch.size(); ++lane) {
            if ((useful_lanes >> lane) & 1ULL) {
                raw_patterns.push_back(batch[lane]);
            }
        }
        return newly_detected;
    };

    // Phase 1: Seed vectors (if provided via --vectors in atpg mode).
    if (!seed_vectors.empty()) {
        std::vector<std::vector<uint8_t>> filled_seeds;
        filled_seeds.reserve(seed_vectors.size());
        for (const auto& v3 : seed_vectors) {
            filled_seeds.push_back(fill_vector(v3, opts.fill, rng));
        }
        for (size_t start = 0; start < filled_seeds.size() && !remaining.empty(); start += 64) {
            size_t count = std::min<size_t>(64, filled_seeds.size() - start);
            std::vector<std::vector<uint8_t>> chunk(
                filled_seeds.begin() + static_cast<std::ptrdiff_t>(start),
                filled_seeds.begin() + static_cast<std::ptrdiff_t>(start + count));
            accept_useful_batch(chunk);
        }
    }

    // Phase 2: Random + PPSFP fault-simulation-guided phase.
    {
        constexpr int kMaxRandomBatches = 32;
        constexpr int kEmptyStopThreshold = 4;
        int empty_streak = 0;

        std::vector<std::vector<uint8_t>> batch(64, std::vector<uint8_t>(n_pis, 0));
        for (int b = 0; b < kMaxRandomBatches && !remaining.empty(); ++b) {
            if (get_process_cpu_seconds() >= cpu_deadline) break;
            for (size_t lane = 0; lane < 64; ++lane) {
                for (size_t p = 0; p < n_pis; ++p) {
                    batch[lane][p] = rng.next_bit();
                }
            }
            size_t det = accept_useful_batch(batch);
            if (det == 0) {
                if (++empty_streak >= kEmptyStopThreshold) break;
            } else {
                empty_streak = 0;
            }
        }
    }

    // Phase 3: Deterministic PODEM with SCOAP, post-dominators & mandatory assignments.
    if (!remaining.empty()) {
        ScoapMetrics scoap = compute_scoap(ckt);
        PodemSolver solver(ckt, fs, scoap, opts.backtrack_limit, cpu_deadline);

        std::vector<Logic3> cube;
        std::vector<std::vector<uint8_t>> single_batch(1);

        for (size_t idx = 0; idx < remaining.size(); ++idx) {
            int eval_idx = remaining[idx];
            if (res.status[eval_idx] != FaultStatus::UNDETECTED) continue;

            if (get_process_cpu_seconds() >= cpu_deadline) {
                res.status[eval_idx] = FaultStatus::ABORTED;
                continue;
            }

            int ufid = fs.evaluated_ids[eval_idx];
            PodemOutcome outcome = solver.solve(ufid, cube);

            if (outcome == PodemOutcome::DETECTED) {
                auto full_vec = fill_vector(cube, opts.fill, rng);
                raw_patterns.push_back(full_vec);
                single_batch[0] = std::move(full_vec);

                std::vector<int> active_tail;
                active_tail.reserve(remaining.size() - idx);
                for (size_t j = idx; j < remaining.size(); ++j) {
                    if (res.status[remaining[j]] == FaultStatus::UNDETECTED) {
                        active_tail.push_back(remaining[j]);
                    }
                }
                auto masks = fsim.simulate_batch_subset(single_batch, active_tail);
                for (size_t j = 0; j < active_tail.size(); ++j) {
                    if (masks[j] != 0ULL) {
                        res.status[active_tail[j]] = FaultStatus::DETECTED;
                    }
                }
                assert(res.status[eval_idx] == FaultStatus::DETECTED);
            } else if (outcome == PodemOutcome::REDUNDANT) {
                res.status[eval_idx] = FaultStatus::REDUNDANT;
            } else {
                res.status[eval_idx] = FaultStatus::ABORTED;
            }
        }
    }

    // Phase 4: Reverse-order fault simulation compaction.
    res.patterns_before_compaction = raw_patterns.size();

    if (!raw_patterns.empty()) {
        std::vector<std::vector<uint8_t>> rev_patterns(raw_patterns.rbegin(), raw_patterns.rend());
        auto rev_sim = fsim.simulate_all(rev_patterns, /*drop_faults=*/true);

        std::vector<bool> keep_rev(rev_patterns.size(), false);
        for (size_t fi = 0; fi < n_eval; ++fi) {
            if (!rev_sim.detecting_vectors[fi].empty()) {
                keep_rev[rev_sim.detecting_vectors[fi][0]] = true;
            }
        }

        res.vectors.reserve(raw_patterns.size());
        for (size_t i = 0; i < raw_patterns.size(); ++i) {
            size_t rev_i = raw_patterns.size() - 1 - i;
            if (keep_rev[rev_i]) {
                res.vectors.push_back(std::move(raw_patterns[i]));
            }
        }
    }
    res.patterns_after_compaction = res.vectors.size();

    // Phase 5: Final authoritative PPSFP pass on compacted vectors.
    auto final_sim = fsim.simulate_all(res.vectors, !opts.no_drop);
    res.detecting_vectors = std::move(final_sim.detecting_vectors);

    res.num_detected = 0;
    res.num_undetectable = 0;
    res.num_aborted = 0;
    for (size_t i = 0; i < n_eval; ++i) {
        if (final_sim.detected[i]) {
            res.status[i] = FaultStatus::DETECTED;
            ++res.num_detected;
        } else if (res.status[i] == FaultStatus::REDUNDANT) {
            ++res.num_undetectable;
        } else {
            res.status[i] = FaultStatus::ABORTED;
            ++res.num_aborted;
        }
    }

    res.cpu_time_sec = std::max(0.0, get_process_cpu_seconds() - t_start);
    return res;
}

} // namespace fatag
