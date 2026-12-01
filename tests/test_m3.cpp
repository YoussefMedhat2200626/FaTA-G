#include "fault.hpp"
#include "parser.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <sstream>
#include <vector>

using namespace fatag;

namespace {

int tests_passed = 0;

void test_c17_golden_faults() {
    auto res = parse_bench_file("benchmarks/iscas85/c17.bench");
    assert(res.ok);
    auto fs = build_fault_set(res.circuit, CollapseMode::EQUIV);
    assert(fs.lines.size() == 17);
    assert(fs.uncollapsed.size() == 34);
    assert(fs.uncollapsed_sa0 == 17);
    assert(fs.uncollapsed_sa1 == 17);
    assert(fs.collapsed_ids.size() == 22);
    assert(fs.collapsed_sa0 == 11);
    assert(fs.collapsed_sa1 == 11);
    assert(fs.evaluated_ids.size() == 22);

    auto fs_none = build_fault_set(res.circuit, CollapseMode::NONE);
    assert(fs_none.evaluated_ids.size() == 34);
    assert(fs_none.collapsed_ids.size() == 22);
    ++tests_passed;
}

void test_collapsing_rules_all_gates() {
    // Chain: a -> NOT -> n1 -> BUFF -> n2 -> AND(n2, b) -> y
    // Nets: a, b, n1, n2, y (5 nets, 0 branches -> 5 lines -> 10 uncollapsed)
    // Equivalences:
    // NOT: a/0 == n1/1, a/1 == n1/0
    // BUFF: n1/0 == n2/0 (=> a/1), n1/1 == n2/1 (=> a/0)
    // AND(n2, b): n2/0 == b/0 == y/0 (=> a/1)
    // Remaining classes:
    //   1) {a/0, n1/1, n2/1} -> rep a/0 (SA0)
    //   2) {a/1, n1/0, n2/0, b/0, y/0} -> rep a/1 (SA1)
    //   3) {b/1} -> rep b/1 (SA1)
    //   4) {y/1} -> rep y/1 (SA1)
    // Total collapsed = 4 (1 SA0, 3 SA1)!
    const std::string bench = R"(
INPUT(a)
INPUT(b)
OUTPUT(y)
n1 = NOT(a)
n2 = BUFF(n1)
y = AND(n2, b)
)";
    std::istringstream iss(bench);
    auto res = parse_bench_stream(iss, "chain.bench");
    assert(res.ok);
    auto fs = build_fault_set(res.circuit, CollapseMode::EQUIV);
    assert(fs.uncollapsed.size() == 10);
    assert(fs.collapsed_ids.size() == 4);
    assert(fs.collapsed_sa0 == 1);
    assert(fs.collapsed_sa1 == 3);

    // XOR has no equivalences: 2 PIs + 1 XOR = 3 lines = 6 uncollapsed = 6 collapsed
    const std::string xor_bench = "INPUT(a)\nINPUT(b)\nOUTPUT(y)\ny = XOR(a, b)\n";
    std::istringstream iss2(xor_bench);
    auto res2 = parse_bench_stream(iss2, "xor.bench");
    assert(res2.ok);
    auto fs2 = build_fault_set(res2.circuit, CollapseMode::EQUIV);
    assert(fs2.collapsed_ids.size() == 6);
    assert(fs2.collapsed_sa0 == 3);
    assert(fs2.collapsed_sa1 == 3);
    ++tests_passed;
}

void test_iscas85_published_references() {
    // §4.3 published reference counts (must be within 2%; c17 exact)
    struct Ref {
        const char* file;
        size_t published_collapsed;
    };
    const std::vector<Ref> refs = {
        {"benchmarks/iscas85/c17.bench",   22},
        {"benchmarks/iscas85/c432.bench",  524},
        {"benchmarks/iscas85/c499.bench",  758},
        {"benchmarks/iscas85/c880.bench",  942},
        {"benchmarks/iscas85/c1908.bench", 1879},
        {"benchmarks/iscas85/c6288.bench", 7744},
    };

    for (const auto& r : refs) {
        auto parsed = parse_bench_file(r.file);
        assert(parsed.ok);
        auto fs = build_fault_set(parsed.circuit, CollapseMode::EQUIV);
        double diff_pct = std::abs(static_cast<double>(fs.collapsed_ids.size()) -
                                   static_cast<double>(r.published_collapsed)) /
                          static_cast<double>(r.published_collapsed) * 100.0;
        std::cout << "  " << parsed.circuit.name
                  << ": lines=" << fs.lines.size()
                  << " uncollapsed=" << fs.uncollapsed.size()
                  << " collapsed=" << fs.collapsed_ids.size()
                  << " (SA0=" << fs.collapsed_sa0 << ", SA1=" << fs.collapsed_sa1 << ")"
                  << " ref=" << r.published_collapsed
                  << " diff=" << diff_pct << "%\n";
        if (r.published_collapsed == 22) {
            assert(fs.collapsed_ids.size() == 22);
        } else {
            assert(diff_pct <= 2.0);
        }
        assert(fs.collapsed_sa0 + fs.collapsed_sa1 == fs.collapsed_ids.size());
        assert(fs.uncollapsed_sa0 + fs.uncollapsed_sa1 == fs.uncollapsed.size());
        ++tests_passed;
    }
}

} // namespace

int main() {
    test_c17_golden_faults();
    test_collapsing_rules_all_gates();
    test_iscas85_published_references();
    std::cout << "Milestone 3 tests passed (" << tests_passed << " checks)!\n";
    return 0;
}
