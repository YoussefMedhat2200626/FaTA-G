#include "circuit.hpp"
#include "cli.hpp"
#include "parser.hpp"

#include <cassert>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace fatag;

namespace {

int tests_passed = 0;

void check_err(const std::string& name, const std::string& bench,
               const std::string& expected_code, int expected_exit, int expected_line) {
    std::istringstream iss(bench);
    auto res = parse_bench_stream(iss, name);
    if (res.ok) {
        std::cerr << "FAIL [" << name << "]: expected error " << expected_code << " but parsed OK\n";
        std::exit(1);
    }
    if (res.error.code != expected_code || res.error.exit_code != expected_exit ||
        (expected_line >= 0 && res.error.line != expected_line)) {
        std::cerr << "FAIL [" << name << "]: got (" << res.error.code << ", exit="
                  << res.error.exit_code << ", line=" << res.error.line << ") msg='"
                  << res.error.message << "', expected (" << expected_code << ", exit="
                  << expected_exit << ", line=" << expected_line << ")\n";
        std::exit(1);
    }
    ++tests_passed;
}

void test_c17_spec() {
    const std::string c17 = R"(
# c17.bench
INPUT(G1gat)
INPUT(G2gat)
INPUT(G3gat)
INPUT(G6gat)
INPUT(G7gat)
OUTPUT(G22gat)
OUTPUT(G23gat)
G10gat = NAND(G1gat, G3gat)
G11gat = NAND(G3gat, G6gat)
G16gat = NAND(G2gat, G11gat)
G19gat = NAND(G11gat, G7gat)
G22gat = NAND(G10gat, G16gat)
G23gat = NAND(G16gat, G19gat)
)";
    std::istringstream iss(c17);
    auto res = parse_bench_stream(iss, "c17.bench");
    assert(res.ok);
    const auto& c = res.circuit;
    assert(c.pi_nets.size() == 5);
    assert(c.po_nets.size() == 2);
    assert(c.gates.size() == 6);
    assert(c.nets.size() == 11);
    assert(c.num_branches == 6);
    assert(c.num_lines == 17);
    assert(c.max_level == 3);
    assert(c.gate_type_counts[static_cast<size_t>(GateType::NAND)] == 6);
    ++tests_passed;
}

void test_syntax_features() {
    // Forward references, case-insensitive keywords/gates, case-sensitive nets,
    // special chars _ . [ ] $, PI as PO, PO tap branch counting, BUF alias, repeated input pins.
    const std::string bench = R"(
output(out[0]$1)
output(a)
out[0]$1 = xor(mid.1, A, a)
mid.1 = buf(n_2)
n_2 = and(a, a)
input(a)
input(A)
)";
    std::istringstream iss(bench);
    auto res = parse_bench_stream(iss, "features.bench");
    assert(res.ok);
    const auto& c = res.circuit;
    assert(c.pi_nets.size() == 2);
    assert(c.po_nets.size() == 2);
    assert(c.gates.size() == 3);
    assert(c.nets.size() == 5);
    // Net 'a' drives: n_2 pin 0, n_2 pin 1, out[0]$1 pin 2, and PO tap => fanout 4 (4 branches)
    int a_id = c.find_net("a");
    int A_id = c.find_net("A");
    assert(a_id >= 0 && A_id >= 0 && a_id != A_id);
    assert(c.nets[a_id].fanout_count() == 4);
    assert(c.num_branches == 4);
    assert(c.num_lines == 9);
    assert(c.max_level == 3);
    assert(c.gate_type_counts[static_cast<size_t>(GateType::BUFF)] == 1);
    assert(c.gate_type_counts[static_cast<size_t>(GateType::AND)] == 1);
    assert(c.gate_type_counts[static_cast<size_t>(GateType::XOR)] == 1);
    ++tests_passed;
}

void test_all_error_codes() {
    // E01: Unknown gate type
    check_err("E01_unknown_gate",
              "INPUT(a)\nINPUT(b)\nOUTPUT(y)\ny = MUX(a, b)\n",
              "E01", 2, 4);

    // E02: Malformed lines (missing paren, missing =, empty arg, bad char)
    check_err("E02_missing_paren",
              "INPUT(a)\nOUTPUT(y)\ny = NOT(a\n",
              "E02", 2, 3);
    check_err("E02_no_equals",
              "INPUT(a)\nOUTPUT(y)\ny NOT(a)\n",
              "E02", 2, 3);
    check_err("E02_empty_arg",
              "INPUT(a)\nINPUT(b)\nOUTPUT(y)\ny = AND(a, )\n",
              "E02", 2, 4);
    check_err("E02_bad_net_char",
              "INPUT(a@b)\nOUTPUT(a@b)\n",
              "E02", 2, 1);

    // E03: Wrong input count
    check_err("E03_not_two_inputs",
              "INPUT(a)\nINPUT(b)\nOUTPUT(y)\ny = NOT(a, b)\n",
              "E03", 2, 4);
    check_err("E03_and_zero_inputs",
              "INPUT(a)\nOUTPUT(y)\ny = AND()\n",
              "E03", 2, 3);
    check_err("E03_and_one_input",
              "INPUT(a)\nOUTPUT(y)\ny = AND(a)\n",
              "E03", 2, 3);
    check_err("E03_buff_two_inputs",
              "INPUT(a)\nINPUT(b)\nOUTPUT(y)\ny = BUFF(a, b)\n",
              "E03", 2, 4);

    // E04: Duplicate driver (two gates, and gate + INPUT)
    check_err("E04_two_gates",
              "INPUT(a)\nOUTPUT(y)\ny = NOT(a)\ny = BUFF(a)\n",
              "E04", 3, 4);
    check_err("E04_gate_and_input",
              "INPUT(a)\nOUTPUT(a)\na = NOT(a)\n",
              "E04", 3, 3);
    check_err("E04_input_after_gate",
              "OUTPUT(a)\na = NOT(b)\nINPUT(b)\nINPUT(a)\n",
              "E04", 3, 4);

    // E05: Undriven net
    check_err("E05_undriven",
              "INPUT(a)\nOUTPUT(y)\ny = AND(a, ghost)\n",
              "E05", 3, 3);

    // E06: OUTPUT for non-existent net
    check_err("E06_missing_output_net",
              "INPUT(a)\nOUTPUT(missing)\ny = NOT(a)\n",
              "E06", 3, 2);

    // E07: Combinational loop
    check_err("E07_self_loop",
              "INPUT(a)\nOUTPUT(y)\ny = AND(a, y)\n",
              "E07", 3, 3);
    check_err("E07_two_gate_loop",
              "INPUT(a)\nOUTPUT(z)\nx = NAND(a, y)\ny = NOT(x)\nz = BUFF(y)\n",
              "E07", 3, -1); // either line 3 or 4 is on the cycle

    // E08: Duplicate INPUT or OUTPUT
    check_err("E08_dup_input",
              "INPUT(a)\nINPUT(a)\nOUTPUT(a)\n",
              "E08", 3, 2);
    check_err("E08_dup_output",
              "INPUT(a)\nOUTPUT(a)\nOUTPUT(a)\n",
              "E08", 3, 3);

    // E09: No INPUT or no OUTPUT
    check_err("E09_no_input",
              "OUTPUT(y)\ny = NOT(a)\n",
              "E09", 3, 2);
    check_err("E09_no_output",
              "INPUT(a)\ny = NOT(a)\n",
              "E09", 3, 2);

    // E10: Unsupported construct (DFF)
    check_err("E10_dff",
              "INPUT(d)\nOUTPUT(q)\nq = DFF(d)\n",
              "E10", 2, 3);

    // Multi-error collection: parser must continue and collect all errors in order
    {
        const std::string multi =
            "INPUT(1)\n"
            "INPUT(2)\n"
            "OUTPUT(22)\n"
            "OUTPUT(missing_po)\n"
            "10 = and((1, 2)\n"
            "11 = BOGUS(1, 2)\n"
            "16 = NOT(1, 2)\n"
            "22 = NAND(1, ghost)\n"
            "22 = NAND(1, 2)\n";
        std::istringstream iss(multi);
        auto res = parse_bench_stream(iss, "multi_err.bench");
        assert(!res.ok);
        assert(res.error.code == "E02" && res.error.line == 5);
        assert(res.errors.size() == 6);
        assert(res.errors[0].code == "E02" && res.errors[0].line == 5);
        assert(res.errors[1].code == "E01" && res.errors[1].line == 6);
        assert(res.errors[2].code == "E03" && res.errors[2].line == 7);
        assert(res.errors[3].code == "E04" && res.errors[3].line == 9);
        assert(res.errors[4].code == "E06" && res.errors[4].line == 4);
        assert(res.errors[5].code == "E05" && res.errors[5].line == 8);
        ++tests_passed;
    }
}

void test_iscas85_benchmarks() {
    struct Expected {
        const char* file;
        size_t pis;
        size_t pos;
        size_t gates;
    };
    const std::vector<Expected> suite = {
        {"benchmarks/iscas85/c17.bench",   5,   2,    6},
        {"benchmarks/iscas85/c432.bench",  36,  7,  160},
        {"benchmarks/iscas85/c499.bench",  41,  32, 202},
        {"benchmarks/iscas85/c880.bench",  60,  26, 383},
        {"benchmarks/iscas85/c1355.bench", 41,  32, 546},
        {"benchmarks/iscas85/c1908.bench", 33,  25, 880},
        {"benchmarks/iscas85/c2670.bench", 233, 140, 1193},
        {"benchmarks/iscas85/c3540.bench", 50,  22, 1669},
        {"benchmarks/iscas85/c5315.bench", 178, 123, 2307},
        {"benchmarks/iscas85/c6288.bench", 32,  32, 2416},
        {"benchmarks/iscas85/c7552.bench", 207, 108, 3512},
    };

    for (const auto& exp : suite) {
        auto res = parse_bench_file(exp.file);
        if (!res.ok) {
            std::cerr << "FAIL [" << exp.file << "]: " << res.error.format() << "\n";
            std::exit(1);
        }
        const auto& c = res.circuit;
        if (c.pi_nets.size() != exp.pis || c.po_nets.size() != exp.pos || c.gates.size() != exp.gates) {
            std::cerr << "FAIL [" << exp.file << "]: got PIs=" << c.pi_nets.size()
                      << " POs=" << c.po_nets.size() << " Gates=" << c.gates.size()
                      << " expected " << exp.pis << "/" << exp.pos << "/" << exp.gates << "\n";
            std::exit(1);
        }
        assert(c.nets.size() == c.pi_nets.size() + c.gates.size());
        assert(c.topo_gates.size() == c.gates.size());
        size_t gsum = 0;
        for (size_t cnt : c.gate_type_counts) gsum += cnt;
        assert(gsum == c.gates.size());
        ++tests_passed;
    }
}

void test_deep_chain() {
    // Stress test iterative cycle checker & levelizer on a 5000-gate deep chain (FR8).
    std::ostringstream oss;
    oss << "INPUT(n0)\n";
    for (int i = 1; i <= 5000; ++i) {
        oss << "n" << i << " = NOT(n" << (i - 1) << ")\n";
    }
    oss << "OUTPUT(n5000)\n";
    std::istringstream iss(oss.str());
    auto res = parse_bench_stream(iss, "deep5000.bench");
    assert(res.ok);
    assert(res.circuit.max_level == 5000);
    ++tests_passed;
}

} // namespace

int main() {
    test_c17_spec();
    test_syntax_features();
    test_all_error_codes();
    test_iscas85_benchmarks();
    test_deep_chain();
    std::cout << "Milestone 1 tests passed (" << tests_passed << " checks)!\n";
    return 0;
}
