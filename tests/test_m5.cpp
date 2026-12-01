#include "atpg.hpp"
#include "fault.hpp"
#include "fault_sim.hpp"
#include "parser.hpp"
#include "rng.hpp"

#include <cassert>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <vector>

using namespace fatag;

namespace {

int tests_passed = 0;

void test_synthetic_redundancy() {
    // Classic redundant reconvergent fanout: y = OR(AND(a, b), AND(a, NOT(b))) == a!
    // Every fault on b (stem/branches) and nb is redundant; faults on a and y are detectable.
    const std::string bench = R"(
INPUT(a)
INPUT(b)
OUTPUT(y)
nb = NOT(b)
p1 = AND(a, b)
p2 = AND(a, nb)
y = OR(p1, p2)
)";
    std::istringstream iss(bench);
    auto parsed = parse_bench_stream(iss, "redundant.bench");
    assert(parsed.ok);
    auto fs = build_fault_set(parsed.circuit, CollapseMode::EQUIV);

    CliOptions opts;
    opts.seed = 1;
    opts.backtrack_limit = 1000;
    opts.time_limit = 60.0;
    auto res = run_atpg(parsed.circuit, fs, opts);

    // Exhaustively check all 4 input vectors against our ATPG classification!
    std::vector<std::vector<uint8_t>> all4 = {{0, 0}, {0, 1}, {1, 0}, {1, 1}};
    FaultSimulator fsim(parsed.circuit, fs);
    auto oracle = fsim.simulate_all(all4, false);

    assert(res.num_aborted == 0);
    assert(res.num_detected == oracle.num_detected);
    assert(res.num_undetectable == fs.evaluated_ids.size() - oracle.num_detected);
    assert(res.num_undetectable > 0);
    for (size_t i = 0; i < fs.evaluated_ids.size(); ++i) {
        if (oracle.detected[i]) {
            assert(res.status[i] == FaultStatus::DETECTED);
        } else {
            assert(res.status[i] == FaultStatus::REDUNDANT);
        }
    }
    ++tests_passed;
}

void test_c17_and_determinism() {
    auto parsed = parse_bench_file("benchmarks/iscas85/c17.bench");
    assert(parsed.ok);
    auto fs = build_fault_set(parsed.circuit, CollapseMode::EQUIV);

    CliOptions opts;
    opts.seed = 1;
    auto r1 = run_atpg(parsed.circuit, fs, opts);
    auto r2 = run_atpg(parsed.circuit, fs, opts);

    assert(r1.num_detected == 22);
    assert(r1.num_undetectable == 0);
    assert(r1.num_aborted == 0);
    assert(r1.vectors == r2.vectors);
    assert(r1.detecting_vectors == r2.detecting_vectors);
    assert(r1.patterns_after_compaction <= r1.patterns_before_compaction);
    ++tests_passed;
}

void test_graded_iscas85() {
    struct Target {
        const char* path;
        double min_tc;
        double min_ae;
    };
    const std::vector<Target> targets = {
        {"benchmarks/iscas85/c17.bench",   100.0, 100.0},
        {"benchmarks/iscas85/c432.bench",   99.0,  99.0},
        {"benchmarks/iscas85/c499.bench",   99.0,  99.0},
        {"benchmarks/iscas85/c880.bench",   99.0,  99.0},
        {"benchmarks/iscas85/c1355.bench",  99.0,  99.0},
        {"benchmarks/iscas85/c1908.bench",  98.0,  98.0},
        {"benchmarks/iscas85/c2670.bench",  90.0,  90.0},
    };

    std::cout << std::fixed << std::setprecision(2);
    for (const auto& t : targets) {
        auto parsed = parse_bench_file(t.path);
        assert(parsed.ok);
        auto fs = build_fault_set(parsed.circuit, CollapseMode::EQUIV);

        CliOptions opts;
        opts.seed = 1;
        opts.backtrack_limit = 1000;
        opts.time_limit = 60.0;
        auto res = run_atpg(parsed.circuit, fs, opts);

        const double T = static_cast<double>(fs.evaluated_ids.size());
        const double D = static_cast<double>(res.num_detected);
        const double U = static_cast<double>(res.num_undetectable);
        const double fc = (D / T) * 100.0;
        const double tc = (D / (T - U)) * 100.0;
        const double ae = ((D + U) / T) * 100.0;

        std::cout << "  " << std::setw(12) << parsed.circuit.name
                  << " | T=" << std::setw(4) << fs.evaluated_ids.size()
                  << " D=" << std::setw(4) << res.num_detected
                  << " U=" << std::setw(3) << res.num_undetectable
                  << " A=" << std::setw(3) << res.num_aborted
                  << " | FC=" << std::setw(6) << fc << "%"
                  << " TC=" << std::setw(6) << tc << "%"
                  << " AE=" << std::setw(6) << ae << "%"
                  << " | Pats=" << res.patterns_before_compaction << "->" << res.patterns_after_compaction
                  << " | CPU=" << res.cpu_time_sec << "s\n";

        assert(res.num_detected + res.num_undetectable + res.num_aborted == fs.evaluated_ids.size());

        // Cross-check soundness of redundancy proofs: 2048 random vectors must NEVER detect
        // any fault classified as REDUNDANT!
        if (res.num_undetectable > 0) {
            DeterministicRng rng(9999);
            std::vector<int> red_indices;
            for (size_t i = 0; i < fs.evaluated_ids.size(); ++i) {
                if (res.status[i] == FaultStatus::REDUNDANT) {
                    red_indices.push_back(static_cast<int>(i));
                }
            }
            FaultSimulator fsim(parsed.circuit, fs);
            std::vector<std::vector<uint8_t>> batch(64, std::vector<uint8_t>(parsed.circuit.pi_nets.size()));
            for (int b = 0; b < 32; ++b) {
                for (auto& v : batch) {
                    for (auto& bit : v) bit = rng.next_bit();
                }
                auto masks = fsim.simulate_batch_subset(batch, red_indices);
                for (uint64_t m : masks) {
                    assert(m == 0ULL); // A redundant fault must NEVER be detected!
                }
            }
        }

        assert(tc >= t.min_tc);
        assert(ae >= t.min_ae);
        ++tests_passed;
    }
}

} // namespace

int main() {
    test_synthetic_redundancy();
    test_c17_and_determinism();
    test_graded_iscas85();
    std::cout << "Milestone 5 tests passed (" << tests_passed << " checks)!\n";
    return 0;
}
