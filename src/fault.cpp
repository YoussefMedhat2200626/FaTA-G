#include "fault.hpp"

#include <numeric>
#include <unordered_map>

namespace fatag {

const char* driver_category_name(DriverCategory cat) {
    switch (cat) {
        case DriverCategory::INPUT: return "INPUT";
        case DriverCategory::AND:   return "AND";
        case DriverCategory::OR:    return "OR";
        case DriverCategory::NOT:   return "NOT";
        case DriverCategory::NAND:  return "NAND";
        case DriverCategory::NOR:   return "NOR";
        case DriverCategory::XOR:   return "XOR";
        case DriverCategory::XNOR:  return "XNOR";
        case DriverCategory::BUFF:  return "BUFF";
    }
    return "UNKNOWN";
}

DriverCategory gate_type_to_category(GateType t) {
    switch (t) {
        case GateType::AND:  return DriverCategory::AND;
        case GateType::OR:   return DriverCategory::OR;
        case GateType::NOT:  return DriverCategory::NOT;
        case GateType::NAND: return DriverCategory::NAND;
        case GateType::NOR:  return DriverCategory::NOR;
        case GateType::XOR:  return DriverCategory::XOR;
        case GateType::XNOR: return DriverCategory::XNOR;
        case GateType::BUFF: return DriverCategory::BUFF;
    }
    return DriverCategory::INPUT;
}

namespace {

DriverCategory net_driver_category(const Circuit& ckt, int net_id) {
    int drv = ckt.nets[net_id].driver_gate;
    if (drv < 0) return DriverCategory::INPUT;
    return gate_type_to_category(ckt.gates[drv].type);
}

struct UnionFind {
    std::vector<int> parent;

    explicit UnionFind(size_t n) : parent(n) {
        std::iota(parent.begin(), parent.end(), 0);
    }

    int find(int x) {
        int r = x;
        while (parent[r] != r) r = parent[r];
        while (parent[x] != r) {
            int nxt = parent[x];
            parent[x] = r;
            x = nxt;
        }
        return r;
    }

    // Merge 'other' into 'preferred' while keeping find(preferred) as the root representative.
    void unite_keep_first(int preferred, int other) {
        int rp = find(preferred);
        int ro = find(other);
        if (rp != ro) {
            parent[ro] = rp;
        }
    }
};

inline int fid(int line_id, uint8_t sa) {
    return line_id * 2 + static_cast<int>(sa);
}

} // namespace

FaultSet build_fault_set(const Circuit& ckt, CollapseMode collapse_mode) {
    FaultSet fs;
    fs.lines.reserve(ckt.num_lines);
    fs.net_stem_line.assign(ckt.nets.size(), -1);
    fs.gate_in_lines.resize(ckt.gates.size());
    for (size_t g = 0; g < ckt.gates.size(); ++g) {
        fs.gate_in_lines[g].assign(ckt.gates[g].input_nets.size(), -1);
    }

    // 1. Enumerate all stem lines and fanout branch lines (§4.1-4.2).
    for (const auto& net : ckt.nets) {
        DriverCategory drv_cat = net_driver_category(ckt, net.id);

        // Stem line
        FaultLine stem;
        stem.id = static_cast<int>(fs.lines.size());
        stem.net_id = net.id;
        stem.is_branch = false;
        stem.level = net.level;
        stem.category = drv_cat;
        stem.name = net.name;
        fs.net_stem_line[net.id] = stem.id;
        fs.lines.push_back(std::move(stem));

        if (!net.has_branches()) {
            // Single fanout: gate pin uses stem line directly.
            if (net.fanouts.size() == 1 && !net.fanouts[0].is_po_tap()) {
                const auto& fo = net.fanouts[0];
                fs.gate_in_lines[fo.gate_id][fo.input_idx] = fs.net_stem_line[net.id];
            }
        } else {
            // Count how many times this net feeds the same sink gate so branch names stay unique.
            std::unordered_map<int, int> sink_multiplicity;
            for (const auto& fo : net.fanouts) {
                if (!fo.is_po_tap()) {
                    sink_multiplicity[fo.gate_id]++;
                }
            }

            for (const auto& fo : net.fanouts) {
                FaultLine br;
                br.id = static_cast<int>(fs.lines.size());
                br.net_id = net.id;
                br.is_branch = true;
                br.level = net.level;

                if (fo.is_po_tap()) {
                    br.is_po_tap = true;
                    br.category = drv_cat; // §8.2: PO tap attributed to driver type
                    br.name = net.name + "->PO";
                } else {
                    br.sink_gate = fo.gate_id;
                    br.sink_input_idx = fo.input_idx;
                    br.category = gate_type_to_category(ckt.gates[fo.gate_id].type);
                    const std::string& dst_name = ckt.nets[ckt.gates[fo.gate_id].output_net].name;
                    if (sink_multiplicity[fo.gate_id] > 1) {
                        br.name = net.name + "->" + dst_name + "[" + std::to_string(fo.input_idx) + "]";
                    } else {
                        br.name = net.name + "->" + dst_name;
                    }
                    fs.gate_in_lines[fo.gate_id][fo.input_idx] = br.id;
                }
                fs.lines.push_back(std::move(br));
            }
        }
    }

    // 2. Build uncollapsed fault list (2 faults per line: SA0, SA1).
    const size_t n_faults = fs.lines.size() * 2;
    fs.uncollapsed.reserve(n_faults);
    for (const auto& line : fs.lines) {
        Fault f0;
        f0.id = fid(line.id, 0);
        f0.line_id = line.id;
        f0.stuck_val = 0;
        f0.rep_id = f0.id;
        fs.uncollapsed.push_back(f0);

        Fault f1;
        f1.id = fid(line.id, 1);
        f1.line_id = line.id;
        f1.stuck_val = 1;
        f1.rep_id = f1.id;
        fs.uncollapsed.push_back(f1);
    }
    fs.uncollapsed_sa0 = fs.lines.size();
    fs.uncollapsed_sa1 = fs.lines.size();

    // 3. Structural equivalence collapsing (§4.3) in topological order.
    UnionFind uf(n_faults);
    for (int gid : ckt.topo_gates) {
        const Gate& g = ckt.gates[gid];
        const auto& in_lines = fs.gate_in_lines[gid];
        int out_line = fs.net_stem_line[g.output_net];

        switch (g.type) {
            case GateType::AND: {
                int rep = fid(in_lines[0], 0);
                for (size_t k = 1; k < in_lines.size(); ++k) {
                    uf.unite_keep_first(rep, fid(in_lines[k], 0));
                }
                uf.unite_keep_first(rep, fid(out_line, 0));
                break;
            }
            case GateType::NAND: {
                int rep = fid(in_lines[0], 0);
                for (size_t k = 1; k < in_lines.size(); ++k) {
                    uf.unite_keep_first(rep, fid(in_lines[k], 0));
                }
                uf.unite_keep_first(rep, fid(out_line, 1));
                break;
            }
            case GateType::OR: {
                int rep = fid(in_lines[0], 1);
                for (size_t k = 1; k < in_lines.size(); ++k) {
                    uf.unite_keep_first(rep, fid(in_lines[k], 1));
                }
                uf.unite_keep_first(rep, fid(out_line, 1));
                break;
            }
            case GateType::NOR: {
                int rep = fid(in_lines[0], 1);
                for (size_t k = 1; k < in_lines.size(); ++k) {
                    uf.unite_keep_first(rep, fid(in_lines[k], 1));
                }
                uf.unite_keep_first(rep, fid(out_line, 0));
                break;
            }
            case GateType::NOT: {
                uf.unite_keep_first(fid(in_lines[0], 0), fid(out_line, 1));
                uf.unite_keep_first(fid(in_lines[0], 1), fid(out_line, 0));
                break;
            }
            case GateType::BUFF: {
                uf.unite_keep_first(fid(in_lines[0], 0), fid(out_line, 0));
                uf.unite_keep_first(fid(in_lines[0], 1), fid(out_line, 1));
                break;
            }
            case GateType::XOR:
            case GateType::XNOR:
                // No structural equivalences (§4.3).
                break;
        }
    }

    fs.collapsed_ids.reserve(n_faults);
    for (size_t i = 0; i < n_faults; ++i) {
        int r = uf.find(static_cast<int>(i));
        fs.uncollapsed[i].rep_id = r;
        if (r == static_cast<int>(i)) {
            fs.collapsed_ids.push_back(static_cast<int>(i));
            if (fs.uncollapsed[i].stuck_val == 0) {
                fs.collapsed_sa0++;
            } else {
                fs.collapsed_sa1++;
            }
        }
    }

    if (collapse_mode == CollapseMode::EQUIV) {
        fs.evaluated_ids = fs.collapsed_ids;
    } else {
        fs.evaluated_ids.resize(n_faults);
        std::iota(fs.evaluated_ids.begin(), fs.evaluated_ids.end(), 0);
    }

    return fs;
}

} // namespace fatag
