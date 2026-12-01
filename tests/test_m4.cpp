#include "fault.hpp"
#include "fault_sim.hpp"
#include "logic.hpp"
#include "parser.hpp"
#include "rng.hpp"
#include "simulator.hpp"

#include <cassert>
#include <iostream>
#include <sstream>
#include <vector>

using namespace fatag;

namespace {

int tests_passed = 0;

// Independent brute-force serial single-fault oracle (1 pattern, 1 fault at a time).
bool oracle_detects(const Circuit& ckt, const FaultSet& fs,
                    const std::vector<uint8_t>& vec, int uncollapsed_fault_id) {
    auto good = simulate_2val(ckt, vec);
    const Fault& f = fs.uncollapsed[uncollapsed_fault_id];
    const FaultLine& line = fs.lines[f.line_id];

    // Special case: PO-tap branch fault only alters that PO observation.
    if (line.is_po_tap) {
        return good[line.net_id] != f.stuck_val;
    }

    std::vector<uint8_t> vals(ckt.nets.size(), 0);
    for (size_t i = 0; i < ckt.pi_nets.size(); ++i) {
        vals[ckt.pi_nets[i]] = vec[i];
    }
    if (!line.is_branch && ckt.nets[line.net_id].is_pi) {
        vals[line.net_id] = f.stuck_val;
    }

    for (int gid : ckt.topo_gates) {
        const Gate& g = ckt.gates[gid];
        std::vector<uint8_t> in_vals(g.input_nets.size(), 0);
        for (size_t k = 0; k < g.input_nets.size(); ++k) {
            if (line.is_branch && line.sink_gate == gid &&
                line.sink_input_idx == static_cast<int>(k)) {
                in_vals[k] = f.stuck_val;
            } else {
                in_vals[k] = vals[g.input_nets[k]];
            }
        }
        // Evaluate gate with local inputs
        uint8_t out_v = 0;
        switch (g.type) {
            case GateType::AND:
                out_v = 1;
                for (auto v : in_vals) out_v &= v;
                break;
            case GateType::NAND:
                out_v = 1;
                for (auto v : in_vals) out_v &= v;
                out_v ^= 1;
                break;
            case GateType::OR:
                out_v = 0;
                for (auto v : in_vals) out_v |= v;
                break;
            case GateType::NOR:
                out_v = 0;
                for (auto v : in_vals) out_v |= v;
                out_v ^= 1;
                break;
            case GateType::NOT:
                out_v = in_vals[0] ^ 1;
                break;
            case GateType::BUFF:
                out_v = in_vals[0];
                break;
            case GateType::XOR:
                out_v = 0;
                for (auto v : in_vals) out_v ^= v;
                break;
            case GateType::XNOR:
                out_v = 0;
                for (auto v : in_vals) out_v ^= v;
                out_v ^= 1;
                break;
        }
        if (!line.is_branch && g.output_net == line.net_id) {
            out_v = f.stuck_val;
        }
        vals[g.output_net] = out_v;
    }

    for (int po : ckt.po_nets) {
        if (vals[po] != good[po]) return true;
    }
    return false;
}

void verify_against_oracle(const Circuit& ckt, CollapseMode cmode,
                           const std::vector<std::vector<uint8_t>>& vecs) {
    auto fs = build_fault_set(ckt, cmode);
    FaultSimulator fsim(ckt, fs);

    auto res_nodrop = fsim.simulate_all(vecs, /*drop_faults=*/false);
    auto res_drop = fsim.simulate_all(vecs, /*drop_faults=*/true);
    assert(res_nodrop.num_detected == res_drop.num_detected);

    for (size_t fi = 0; fi < fs.evaluated_ids.size(); ++fi) {
        int ufid = fs.evaluated_ids[fi];
        std::vector<int> expected_vecs;
        for (size_t vi = 0; vi < vecs.size(); ++vi) {
            if (oracle_detects(ckt, fs, vecs[vi], ufid)) {
                expected_vecs.push_back(static_cast<int>(vi));
            }
        }
        assert(res_nodrop.detecting_vectors[fi] == expected_vecs);
        assert(res_nodrop.detected[fi] == !expected_vecs.empty());
        assert(res_drop.detected[fi] == !expected_vecs.empty());
        if (!expected_vecs.empty()) {
            assert(res_drop.detecting_vectors[fi].size() == 1);
            assert(res_drop.detecting_vectors[fi][0] == expected_vecs[0]);
        } else {
            assert(res_drop.detecting_vectors[fi].empty());
        }
    }
    ++tests_passed;
}

void test_c17_full_detection_table() {
    auto parsed = parse_bench_file("benchmarks/iscas85/c17.bench");
    assert(parsed.ok);
    std::vector<std::vector<uint8_t>> all32;
    for (int pat = 0; pat < 32; ++pat) {
        all32.push_back({
            static_cast<uint8_t>((pat >> 0) & 1),
            static_cast<uint8_t>((pat >> 1) & 1),
            static_cast<uint8_t>((pat >> 2) & 1),
            static_cast<uint8_t>((pat >> 3) & 1),
            static_cast<uint8_t>((pat >> 4) & 1),
        });
    }
    verify_against_oracle(parsed.circuit, CollapseMode::NONE, all32);
    verify_against_oracle(parsed.circuit, CollapseMode::EQUIV, all32);
}

void test_corner_case_circuit() {
    // Tests PO-tap branch, repeated gate inputs AND(a, a), XOR, XNOR, NOT, BUFF, PI-as-PO.
    const std::string bench = R"(
INPUT(a)
INPUT(b)
INPUT(c)
OUTPUT(a)
OUTPUT(y1)
OUTPUT(y2)
n1 = AND(a, a)
n2 = XOR(n1, b, c)
n3 = NOT(n2)
y1 = XNOR(n3, a, b)
y2 = BUFF(n2)
)";
    std::istringstream iss(bench);
    auto parsed = parse_bench_stream(iss, "corner.bench");
    assert(parsed.ok);
    std::vector<std::vector<uint8_t>> all8;
    for (int pat = 0; pat < 8; ++pat) {
        all8.push_back({
            static_cast<uint8_t>((pat >> 0) & 1),
            static_cast<uint8_t>((pat >> 1) & 1),
            static_cast<uint8_t>((pat >> 2) & 1),
        });
    }
    verify_against_oracle(parsed.circuit, CollapseMode::NONE, all8);
    verify_against_oracle(parsed.circuit, CollapseMode::EQUIV, all8);
}

void test_iscas85_oracle_cross_check() {
    DeterministicRng rng(12345);
    for (const char* path : {"benchmarks/iscas85/c432.bench", "benchmarks/iscas85/c499.bench"}) {
        auto parsed = parse_bench_file(path);
        assert(parsed.ok);
        std::vector<std::vector<uint8_t>> vecs(100, std::vector<uint8_t>(parsed.circuit.pi_nets.size()));
        for (auto& v : vecs) {
            for (auto& b : v) b = rng.next_bit();
        }
        verify_against_oracle(parsed.circuit, CollapseMode::EQUIV, vecs);
    }
}

} // namespace

int main() {
    test_c17_full_detection_table();
    test_corner_case_circuit();
    test_iscas85_oracle_cross_check();
    std::cout << "Milestone 4 tests passed (" << tests_passed << " checks)!\n";
    return 0;
}
