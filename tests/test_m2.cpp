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

void test_c17_exhaustive() {
    auto res = parse_bench_file("benchmarks/iscas85/c17.bench");
    assert(res.ok);
    const Circuit& c = res.circuit;

    // Pack all 32 input patterns into a single 64-bit word simulation too.
    std::vector<uint64_t> pi_words(5, 0ULL);
    for (int pat = 0; pat < 32; ++pat) {
        for (int b = 0; b < 5; ++b) {
            if ((pat >> b) & 1) {
                pi_words[b] |= (1ULL << pat);
            }
        }
    }
    std::vector<uint64_t> net_words;
    simulate_64(c, pi_words, net_words);

    for (int pat = 0; pat < 32; ++pat) {
        uint8_t g1 = (pat >> 0) & 1;
        uint8_t g2 = (pat >> 1) & 1;
        uint8_t g3 = (pat >> 2) & 1;
        uint8_t g6 = (pat >> 3) & 1;
        uint8_t g7 = (pat >> 4) & 1;

        // Golden c17 Boolean equations:
        uint8_t g10 = !(g1 && g3);
        uint8_t g11 = !(g3 && g6);
        uint8_t g16 = !(g2 && g11);
        uint8_t g19 = !(g11 && g7);
        uint8_t g22 = !(g10 && g16);
        uint8_t g23 = !(g16 && g19);

        std::vector<uint8_t> pi2 = {g1, g2, g3, g6, g7};
        auto out2 = simulate_2val(c, pi2);
        assert(out2[c.po_nets[0]] == g22);
        assert(out2[c.po_nets[1]] == g23);

        std::vector<Logic3> pi3;
        for (uint8_t bit : pi2) pi3.push_back(bit ? Logic3::ONE : Logic3::ZERO);
        auto out3 = simulate_3val(c, pi3);
        assert(out3[c.po_nets[0]] == (g22 ? Logic3::ONE : Logic3::ZERO));
        assert(out3[c.po_nets[1]] == (g23 ? Logic3::ONE : Logic3::ZERO));

        uint8_t w22 = static_cast<uint8_t>((net_words[c.po_nets[0]] >> pat) & 1ULL);
        uint8_t w23 = static_cast<uint8_t>((net_words[c.po_nets[1]] >> pat) & 1ULL);
        assert(w22 == g22 && w23 == g23);
    }
    ++tests_passed;
}

void test_c17_three_valued_soundness() {
    auto res = parse_bench_file("benchmarks/iscas85/c17.bench");
    assert(res.ok);
    const Circuit& c = res.circuit;

    // Test all 3^5 = 243 three-valued patterns on c17:
    // Whenever simulate_3val outputs 0 or 1 on a PO, every concrete 0/1 completion of X bits
    // MUST produce that exact bit! And check known controlling cases directly.
    std::vector<Logic3> pi3(5, Logic3::X);
    for (int mask = 0; mask < 243; ++mask) {
        int tmp = mask;
        std::vector<int> x_pos;
        for (int i = 0; i < 5; ++i) {
            int d = tmp % 3;
            tmp /= 3;
            pi3[i] = (d == 0) ? Logic3::ZERO : (d == 1 ? Logic3::ONE : Logic3::X);
            if (d == 2) x_pos.push_back(i);
        }
        auto out3 = simulate_3val(c, pi3);

        // Check against all concrete completions
        int n_comp = 1 << x_pos.size();
        for (int comp = 0; comp < n_comp; ++comp) {
            std::vector<uint8_t> pi2(5, 0);
            for (int i = 0; i < 5; ++i) {
                pi2[i] = (pi3[i] == Logic3::ONE) ? 1 : 0;
            }
            for (size_t k = 0; k < x_pos.size(); ++k) {
                pi2[x_pos[k]] = static_cast<uint8_t>((comp >> k) & 1);
            }
            auto out2 = simulate_2val(c, pi2);
            for (int po : c.po_nets) {
                if (out3[po] != Logic3::X) {
                    assert(out3[po] == (out2[po] ? Logic3::ONE : Logic3::ZERO));
                }
            }
        }
    }

    // Specific controlling check: G1=0, G2=0, G3=X, G6=X, G7=X -> G10=1, G16=1 -> G22=0!
    auto out_ctrl = simulate_3val(c, {Logic3::ZERO, Logic3::ZERO, Logic3::X, Logic3::X, Logic3::X});
    assert(out_ctrl[c.po_nets[0]] == Logic3::ZERO);
    assert(out_ctrl[c.po_nets[1]] == Logic3::X);
    ++tests_passed;
}

void test_all_gates_and_logic9() {
    // 3-input parity XOR/XNOR and 9-valued dual-rail checks
    Logic9 inputs_xor[3] = {kL9_1, kL9_D, kL9_0}; // good: 1^1^0=0, faulty: 1^0^0=1 => DBAR
    Logic9 r_xor = eval_gate9_from_vals(GateType::XOR, inputs_xor, 3);
    assert(r_xor == kL9_DBAR);

    Logic9 r_xnor = eval_gate9_from_vals(GateType::XNOR, inputs_xor, 3);
    assert(r_xnor == kL9_D);

    // AND(D, 1) = D; AND(D, 0) = 0; NAND(D, 1) = DBAR; OR(D, 0) = D; NOR(D, 0) = DBAR
    Logic9 d1[2] = {kL9_D, kL9_1};
    Logic9 d0[2] = {kL9_D, kL9_0};
    assert(eval_gate9_from_vals(GateType::AND, d1, 2) == kL9_D);
    assert(eval_gate9_from_vals(GateType::AND, d0, 2) == kL9_0);
    assert(eval_gate9_from_vals(GateType::NAND, d1, 2) == kL9_DBAR);
    assert(eval_gate9_from_vals(GateType::OR, d0, 2) == kL9_D);
    assert(eval_gate9_from_vals(GateType::NOR, d0, 2) == kL9_DBAR);
    assert(eval_gate9_from_vals(GateType::NOT, d1, 1) == kL9_DBAR);
    assert(eval_gate9_from_vals(GateType::BUFF, d1, 1) == kL9_D);

    // 9-valued precision: OR(D, X) -> good=1, faulty=X
    Logic9 dx[2] = {kL9_D, kL9_X};
    Logic9 or_dx = eval_gate9_from_vals(GateType::OR, dx, 2);
    assert(or_dx.good == Logic3::ONE && or_dx.faulty == Logic3::X);
    ++tests_passed;
}

void test_iscas85_parallel_matches_serial() {
    const std::vector<const char*> circuits = {
        "benchmarks/iscas85/c432.bench",
        "benchmarks/iscas85/c499.bench",
        "benchmarks/iscas85/c880.bench",
        "benchmarks/iscas85/c1908.bench",
        "benchmarks/iscas85/c3540.bench"
    };
    DeterministicRng rng(42);
    for (const char* path : circuits) {
        auto res = parse_bench_file(path);
        assert(res.ok);
        const Circuit& c = res.circuit;

        std::vector<uint64_t> pi_words(c.pi_nets.size(), 0ULL);
        for (size_t i = 0; i < c.pi_nets.size(); ++i) {
            pi_words[i] = rng.next_u64();
        }
        std::vector<uint64_t> net_words;
        simulate_64(c, pi_words, net_words);

        // Spot-check 8 lanes against simulate_2val
        for (int lane = 0; lane < 8; ++lane) {
            std::vector<uint8_t> pi2(c.pi_nets.size(), 0);
            for (size_t i = 0; i < c.pi_nets.size(); ++i) {
                pi2[i] = static_cast<uint8_t>((pi_words[i] >> lane) & 1ULL);
            }
            auto out2 = simulate_2val(c, pi2);
            for (int po : c.po_nets) {
                uint8_t wbit = static_cast<uint8_t>((net_words[po] >> lane) & 1ULL);
                assert(wbit == out2[po]);
            }
        }
        ++tests_passed;
    }
}

void test_vector_parser() {
    const std::string vfile = R"(
# sample vectors
10 1 x 0
01011 # inline comment

XXXXX
)";
    std::istringstream iss(vfile);
    auto vres = parse_vector_stream(iss, 5);
    assert(vres.ok);
    assert(vres.vectors.size() == 3);
    assert(vres.vectors[0][3] == Logic3::X);

    DeterministicRng rng1(7), rng2(7);
    auto f1 = fill_vector(vres.vectors[2], FillMode::RANDOM, rng1);
    auto f2 = fill_vector(vres.vectors[2], FillMode::RANDOM, rng2);
    assert(f1 == f2);

    auto fz = fill_vector(vres.vectors[2], FillMode::ZERO, rng1);
    assert(vector_to_string(fz) == "00000");
    ++tests_passed;
}

} // namespace

int main() {
    test_c17_exhaustive();
    test_c17_three_valued_soundness();
    test_all_gates_and_logic9();
    test_iscas85_parallel_matches_serial();
    test_vector_parser();
    std::cout << "Milestone 2 tests passed (" << tests_passed << " checks)!\n";
    return 0;
}
