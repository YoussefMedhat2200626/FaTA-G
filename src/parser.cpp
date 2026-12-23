#include "parser.hpp"
#include "cli.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fatag {

namespace {

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string to_upper(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

bool is_valid_net_name(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc)) continue;
        if (c == '_' || c == '.' || c == '[' || c == ']' || c == '$') continue;
        return false;
    }
    return true;
}

bool is_valid_identifier_token(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (!std::isalnum(uc) && c != '_') return false;
    }
    return true;
}

ParseResult make_error(int exit_code, const std::string& code, int line, const std::string& msg) {
    ParseResult res;
    res.ok = false;
    res.error = ParseError{exit_code, code, line, msg};
    res.errors.push_back(res.error);
    return res;
}

struct PendingOutput {
    std::string net_name;
    int line = 0;
};

struct PendingGate {
    GateType type;
    std::string out_name;
    std::vector<std::string> in_names;
    int line = 0;
};

} // namespace

ParseResult parse_bench_stream(std::istream& in, const std::string& circuit_name) {
    std::vector<std::pair<std::string, int>> pi_decls;
    std::unordered_set<std::string> pi_seen;
    std::vector<PendingOutput> po_decls;
    std::unordered_set<std::string> po_seen;
    std::vector<PendingGate> gate_decls;
    std::unordered_map<std::string, int> driver_line; // net_name -> line where driven (PI or gate)
    std::unordered_set<std::string> failed_lhs_nets;  // avoids cascading E05/E06 when LHS gate failed Pass 1
    std::vector<ParseError> errors;

    auto add_error = [&](int exit_code, const std::string& code, int line, const std::string& msg) {
        errors.push_back(ParseError{exit_code, code, line, msg});
    };

    std::string raw_line;
    int line_no = 0;

    while (std::getline(in, raw_line)) {
        ++line_no;

        // Strip comment starting with '#'
        size_t hash_pos = raw_line.find('#');
        if (hash_pos != std::string::npos) {
            raw_line.erase(hash_pos);
        }

        std::string line = trim(raw_line);
        if (line.empty()) continue;

        size_t eq_pos = line.find('=');
        if (eq_pos == std::string::npos) {
            // Must be INPUT(<net>) or OUTPUT(<net>)
            size_t lp = line.find('(');
            size_t rp = line.rfind(')');
            if (lp == std::string::npos || rp == std::string::npos || rp != line.size() - 1 || rp <= lp) {
                add_error(2, "E02", line_no, "Malformed statement: " + line);
                continue;
            }
            // Reject nested or extra parens inside INPUT/OUTPUT
            std::string inner_raw = line.substr(lp + 1, rp - lp - 1);
            if (inner_raw.find('(') != std::string::npos || inner_raw.find(')') != std::string::npos) {
                add_error(2, "E02", line_no, "Malformed parentheses in declaration");
                continue;
            }

            std::string kw = to_upper(trim(line.substr(0, lp)));
            std::string arg = trim(inner_raw);

            if (kw == "INPUT") {
                if (arg.empty() || !is_valid_net_name(arg)) {
                    add_error(2, "E02", line_no, "Invalid or empty INPUT net name");
                    continue;
                }
                if (pi_seen.count(arg)) {
                    add_error(3, "E08", line_no, "Duplicate INPUT declaration for net '" + arg + "'");
                    continue;
                }
                if (driver_line.count(arg)) {
                    add_error(3, "E04", line_no, "Duplicate driver for net '" + arg + "' (already driven by gate)");
                    continue;
                }
                pi_seen.insert(arg);
                driver_line[arg] = line_no;
                pi_decls.emplace_back(arg, line_no);
            } else if (kw == "OUTPUT") {
                if (arg.empty() || !is_valid_net_name(arg)) {
                    add_error(2, "E02", line_no, "Invalid or empty OUTPUT net name");
                    continue;
                }
                if (po_seen.count(arg)) {
                    add_error(3, "E08", line_no, "Duplicate OUTPUT declaration for net '" + arg + "'");
                    continue;
                }
                po_seen.insert(arg);
                po_decls.push_back(PendingOutput{arg, line_no});
            } else {
                add_error(2, "E02", line_no, "Expected INPUT, OUTPUT, or gate assignment");
                continue;
            }
        } else {
            // Gate assignment: <out> = <GATE>(<in1>, ...)
            if (line.find('=', eq_pos + 1) != std::string::npos) {
                add_error(2, "E02", line_no, "Multiple '=' characters in gate assignment");
                continue;
            }

            std::string lhs = trim(line.substr(0, eq_pos));
            std::string rhs = trim(line.substr(eq_pos + 1));

            if (!is_valid_net_name(lhs)) {
                add_error(2, "E02", line_no, "Invalid output net name '" + lhs + "'");
                continue;
            }

            size_t lp = rhs.find('(');
            size_t rp = rhs.rfind(')');
            if (lp == std::string::npos || rp == std::string::npos || rp != rhs.size() - 1 || rp <= lp) {
                add_error(2, "E02", line_no, "Malformed gate expression on RHS");
                failed_lhs_nets.insert(lhs);
                continue;
            }

            std::string inner_raw = rhs.substr(lp + 1, rp - lp - 1);
            if (inner_raw.find('(') != std::string::npos || inner_raw.find(')') != std::string::npos) {
                add_error(2, "E02", line_no, "Malformed parentheses in gate argument list");
                failed_lhs_nets.insert(lhs);
                continue;
            }

            std::string gate_tok = trim(rhs.substr(0, lp));
            if (!is_valid_identifier_token(gate_tok)) {
                add_error(2, "E02", line_no, "Malformed gate name '" + gate_tok + "'");
                failed_lhs_nets.insert(lhs);
                continue;
            }

            std::string gate_upper = to_upper(gate_tok);
            if (gate_upper == "DFF") {
                add_error(2, "E10", line_no, "Unsupported construct: DFF (sequential element)");
                failed_lhs_nets.insert(lhs);
                continue;
            }

            GateType gtype;
            bool is_unary = false;
            if (gate_upper == "AND")       { gtype = GateType::AND; }
            else if (gate_upper == "OR")   { gtype = GateType::OR; }
            else if (gate_upper == "NAND") { gtype = GateType::NAND; }
            else if (gate_upper == "NOR")  { gtype = GateType::NOR; }
            else if (gate_upper == "XOR")  { gtype = GateType::XOR; }
            else if (gate_upper == "XNOR") { gtype = GateType::XNOR; }
            else if (gate_upper == "NOT")  { gtype = GateType::NOT; is_unary = true; }
            else if (gate_upper == "BUFF" || gate_upper == "BUF") {
                gtype = GateType::BUFF;
                is_unary = true;
            } else {
                add_error(2, "E01", line_no, "Unknown gate type '" + gate_tok + "'");
                failed_lhs_nets.insert(lhs);
                continue;
            }

            // Parse argument list
            std::vector<std::string> args;
            std::string inner_trimmed = trim(inner_raw);
            bool arg_err = false;
            if (!inner_trimmed.empty()) {
                size_t pos = 0;
                while (true) {
                    size_t comma = inner_raw.find(',', pos);
                    std::string part = (comma == std::string::npos)
                                           ? inner_raw.substr(pos)
                                           : inner_raw.substr(pos, comma - pos);
                    std::string tok = trim(part);
                    if (tok.empty()) {
                        add_error(2, "E02", line_no, "Empty argument in gate input list");
                        arg_err = true;
                        break;
                    }
                    if (!is_valid_net_name(tok)) {
                        add_error(2, "E02", line_no, "Invalid input net name '" + tok + "'");
                        arg_err = true;
                        break;
                    }
                    args.push_back(tok);
                    if (comma == std::string::npos) break;
                    pos = comma + 1;
                }
            }
            if (arg_err) {
                failed_lhs_nets.insert(lhs);
                continue;
            }

            // Check gate input arity (E03)
            if (is_unary) {
                if (args.size() != 1) {
                    add_error(2, "E03", line_no,
                              "Gate " + gate_upper + " requires exactly 1 input, got " + std::to_string(args.size()));
                    failed_lhs_nets.insert(lhs);
                    continue;
                }
            } else {
                if (args.size() < 2) {
                    add_error(2, "E03", line_no,
                              "Gate " + gate_upper + " requires at least 2 inputs, got " + std::to_string(args.size()));
                    failed_lhs_nets.insert(lhs);
                    continue;
                }
            }

            // Check duplicate driver (E04)
            if (driver_line.count(lhs)) {
                add_error(3, "E04", line_no, "Duplicate driver for net '" + lhs + "'");
                continue;
            }
            driver_line[lhs] = line_no;
            gate_decls.push_back(PendingGate{gtype, lhs, std::move(args), line_no});
        }
    }

    // E09: No INPUT or no OUTPUT declared (checked before E05/E06 so deleted INPUTs trigger E09).
    if (pi_decls.empty()) {
        add_error(3, "E09", line_no, "No INPUT declared in netlist");
    }
    if (po_decls.empty()) {
        add_error(3, "E09", line_no, "No OUTPUT declared in netlist");
    }

    // Build Circuit nets: PIs first in declaration order, then gate outputs in netlist order.
    ParseResult res;
    Circuit& ckt = res.circuit;
    ckt.name = circuit_name;
    ckt.nets.reserve(pi_decls.size() + gate_decls.size());
    ckt.gates.reserve(gate_decls.size());

    for (const auto& [pi_name, decl_line] : pi_decls) {
        int id = static_cast<int>(ckt.nets.size());
        Net net;
        net.id = id;
        net.name = pi_name;
        net.is_pi = true;
        net.driver_gate = -1;
        net.source_line = decl_line;
        ckt.nets.push_back(std::move(net));
        ckt.net_by_name[pi_name] = id;
        ckt.pi_nets.push_back(id);
    }

    for (const auto& gd : gate_decls) {
        int net_id = static_cast<int>(ckt.nets.size());
        int gate_id = static_cast<int>(ckt.gates.size());

        Net net;
        net.id = net_id;
        net.name = gd.out_name;
        net.is_pi = false;
        net.driver_gate = gate_id;
        net.source_line = gd.line;
        ckt.nets.push_back(std::move(net));
        ckt.net_by_name[gd.out_name] = net_id;

        Gate g;
        g.id = gate_id;
        g.type = gd.type;
        g.output_net = net_id;
        g.source_line = gd.line;
        ckt.gates.push_back(std::move(g));
    }

    // E06: Validate OUTPUT declarations refer to existing nets.
    for (const auto& po : po_decls) {
        int nid = ckt.find_net(po.net_name);
        if (nid < 0) {
            if (!failed_lhs_nets.count(po.net_name)) {
                add_error(3, "E06", po.line, "OUTPUT declared for undefined net '" + po.net_name + "'");
            }
            continue;
        }
        ckt.nets[nid].is_po = true;
        ckt.po_nets.push_back(nid);
    }

    // E05: Resolve gate inputs and check for undriven nets.
    for (size_t i = 0; i < gate_decls.size(); ++i) {
        const auto& gd = gate_decls[i];
        Gate& g = ckt.gates[i];
        g.input_nets.reserve(gd.in_names.size());
        for (const auto& in_name : gd.in_names) {
            int nid = ckt.find_net(in_name);
            if (nid < 0) {
                if (!failed_lhs_nets.count(in_name)) {
                    add_error(3, "E05", gd.line, "Undriven net '" + in_name + "' used as gate input");
                }
                continue;
            }
            g.input_nets.push_back(nid);
        }
    }

    // E07: Finalize fanouts, lines, topological order, and detect combinational loops.
    int cycle_line = ckt.finalize_and_levelize();
    if (cycle_line >= 0) {
        add_error(3, "E07", cycle_line, "Combinational loop detected");
    }

    if (!errors.empty()) {
        res.ok = false;
        res.error = errors.front();
        res.errors = std::move(errors);
        return res;
    }

    res.ok = true;
    return res;
}

ParseResult parse_bench_file(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        return make_error(1, "IO", 0, "Cannot open netlist file '" + path + "'");
    }
    return parse_bench_stream(ifs, basename_of(path));
}

} // namespace fatag
