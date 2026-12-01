#include "circuit.hpp"

#include <algorithm>
#include <cstdint>
#include <queue>

namespace fatag {

const char* gate_type_name(GateType t) {
    switch (t) {
        case GateType::AND:  return "AND";
        case GateType::OR:   return "OR";
        case GateType::NOT:  return "NOT";
        case GateType::NAND: return "NAND";
        case GateType::NOR:  return "NOR";
        case GateType::XOR:  return "XOR";
        case GateType::XNOR: return "XNOR";
        case GateType::BUFF: return "BUFF";
    }
    return "UNKNOWN";
}

int Circuit::find_net(const std::string& net_name) const {
    auto it = net_by_name.find(net_name);
    if (it == net_by_name.end()) return -1;
    return it->second;
}

int Circuit::finalize_and_levelize() {
    gate_type_counts.fill(0);
    for (auto& net : nets) {
        net.fanouts.clear();
        net.level = 0;
    }
    topo_gates.clear();
    max_level = 0;

    // 1. Build fanout lists in deterministic netlist order and tally gate types.
    for (const auto& gate : gates) {
        gate_type_counts[static_cast<size_t>(gate.type)]++;
        for (int idx = 0; idx < static_cast<int>(gate.input_nets.size()); ++idx) {
            int in_net = gate.input_nets[idx];
            nets[in_net].fanouts.push_back(FanoutPin{gate.id, idx});
        }
    }
    for (int po_net : po_nets) {
        nets[po_net].fanouts.push_back(FanoutPin{-1, -1});
    }

    // 2. Count branches and lines (§4.1-4.2).
    num_branches = 0;
    for (const auto& net : nets) {
        if (net.fanouts.size() > 1) {
            num_branches += net.fanouts.size();
        }
    }
    num_lines = nets.size() + num_branches;

    // 3. Levelize and check for combinational loops (E07) using Kahn's algorithm.
    const size_t n_gates = gates.size();
    std::vector<int> in_degree(n_gates, 0);
    std::vector<bool> visited(n_gates, false);

    for (size_t g = 0; g < n_gates; ++g) {
        for (int in_net : gates[g].input_nets) {
            if (nets[in_net].driver_gate >= 0) {
                in_degree[g]++;
            }
        }
    }

    std::queue<int> ready;
    for (size_t g = 0; g < n_gates; ++g) {
        if (in_degree[g] == 0) {
            ready.push(static_cast<int>(g));
        }
    }

    topo_gates.reserve(n_gates);
    while (!ready.empty()) {
        int g = ready.front();
        ready.pop();
        visited[g] = true;
        topo_gates.push_back(g);

        int max_in_lvl = 0;
        for (int in_net : gates[g].input_nets) {
            if (nets[in_net].level > max_in_lvl) {
                max_in_lvl = nets[in_net].level;
            }
        }
        int lvl = max_in_lvl + 1;
        gates[g].level = lvl;
        nets[gates[g].output_net].level = lvl;
        if (lvl > max_level) {
            max_level = lvl;
        }

        for (const auto& fo : nets[gates[g].output_net].fanouts) {
            if (!fo.is_po_tap()) {
                int dst = fo.gate_id;
                in_degree[dst]--;
                if (in_degree[dst] == 0) {
                    ready.push(dst);
                }
            }
        }
    }

    if (topo_gates.size() != n_gates) {
        // Find a gate actually on a cycle using 3-color DFS on the unvisited subgraph.
        // 0 = unvisited, 1 = visiting (on stack), 2 = done
        std::vector<uint8_t> color(n_gates, 0);
        int cycle_line = -1;

        for (size_t start = 0; start < n_gates && cycle_line < 0; ++start) {
            if (visited[start] || color[start] != 0) continue;

            // Iterative DFS to avoid stack overflow on deep circuits (FR8).
            struct Frame {
                int g;
                size_t next_idx;
            };
            std::vector<Frame> stk;
            stk.push_back({static_cast<int>(start), 0});
            color[start] = 1;

            while (!stk.empty() && cycle_line < 0) {
                Frame& top = stk.back();
                const auto& ins = gates[top.g].input_nets;
                bool pushed = false;
                while (top.next_idx < ins.size()) {
                    int drv = nets[ins[top.next_idx]].driver_gate;
                    top.next_idx++;
                    if (drv < 0 || visited[drv]) continue;
                    if (color[drv] == 1) {
                        cycle_line = gates[drv].source_line;
                        break;
                    }
                    if (color[drv] == 0) {
                        color[drv] = 1;
                        stk.push_back({drv, 0});
                        pushed = true;
                        break;
                    }
                }
                if (!pushed && cycle_line < 0) {
                    color[top.g] = 2;
                    stk.pop_back();
                }
            }
        }

        if (cycle_line < 0) {
            for (size_t g = 0; g < n_gates; ++g) {
                if (!visited[g]) {
                    cycle_line = gates[g].source_line;
                    break;
                }
            }
        }
        return cycle_line;
    }

    // Sort topo_gates by (level, gate_id) for strictly deterministic levelized traversal.
    std::sort(topo_gates.begin(), topo_gates.end(), [&](int a, int b) {
        if (gates[a].level != gates[b].level) {
            return gates[a].level < gates[b].level;
        }
        return a < b;
    });

    return -1;
}

} // namespace fatag
