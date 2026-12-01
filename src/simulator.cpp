#include "simulator.hpp"

#include <cctype>
#include <fstream>

namespace fatag {

std::vector<uint8_t> simulate_2val(const Circuit& ckt, const std::vector<uint8_t>& pi_vals) {
    std::vector<uint8_t> vals(ckt.nets.size(), 0);
    for (size_t i = 0; i < ckt.pi_nets.size(); ++i) {
        vals[ckt.pi_nets[i]] = static_cast<uint8_t>(pi_vals[i] & 1u);
    }
    for (int gid : ckt.topo_gates) {
        const Gate& g = ckt.gates[gid];
        vals[g.output_net] = eval_gate2(g.type, g.input_nets, vals);
    }
    return vals;
}

std::vector<Logic3> simulate_3val(const Circuit& ckt, const std::vector<Logic3>& pi_vals) {
    std::vector<Logic3> vals(ckt.nets.size(), Logic3::X);
    for (size_t i = 0; i < ckt.pi_nets.size(); ++i) {
        vals[ckt.pi_nets[i]] = pi_vals[i];
    }
    for (int gid : ckt.topo_gates) {
        const Gate& g = ckt.gates[gid];
        vals[g.output_net] = eval_gate3(g.type, g.input_nets, vals);
    }
    return vals;
}

void simulate_64(const Circuit& ckt, const std::vector<uint64_t>& pi_words,
                 std::vector<uint64_t>& net_words) {
    net_words.assign(ckt.nets.size(), 0ULL);
    for (size_t i = 0; i < ckt.pi_nets.size(); ++i) {
        net_words[ckt.pi_nets[i]] = pi_words[i];
    }
    for (int gid : ckt.topo_gates) {
        const Gate& g = ckt.gates[gid];
        net_words[g.output_net] = eval_gate_word(g.type, g.input_nets, net_words);
    }
}

VectorParseResult parse_vector_stream(std::istream& in, size_t num_pis) {
    VectorParseResult res;
    std::string raw_line;
    int line_no = 0;

    while (std::getline(in, raw_line)) {
        ++line_no;
        size_t hash_pos = raw_line.find('#');
        if (hash_pos != std::string::npos) {
            raw_line.erase(hash_pos);
        }

        std::vector<Logic3> bits;
        bits.reserve(num_pis);
        for (char c : raw_line) {
            if (std::isspace(static_cast<unsigned char>(c))) continue;
            if (c == '0') {
                bits.push_back(Logic3::ZERO);
            } else if (c == '1') {
                bits.push_back(Logic3::ONE);
            } else if (c == 'x' || c == 'X') {
                bits.push_back(Logic3::X);
            } else {
                res.ok = false;
                res.error_line = line_no;
                res.error_message = std::string("Invalid character '") + c + "' in vector file";
                return res;
            }
        }

        if (bits.empty()) continue;

        if (bits.size() != num_pis) {
            res.ok = false;
            res.error_line = line_no;
            res.error_message = "Vector length mismatch: got " + std::to_string(bits.size()) +
                                ", expected " + std::to_string(num_pis);
            return res;
        }
        res.vectors.push_back(std::move(bits));
    }

    res.ok = true;
    return res;
}

VectorParseResult parse_vector_file(const std::string& path, size_t num_pis) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        VectorParseResult res;
        res.ok = false;
        res.error_line = 0;
        res.error_message = "Cannot open vector file '" + path + "'";
        return res;
    }
    return parse_vector_stream(ifs, num_pis);
}

std::vector<uint8_t> fill_vector(const std::vector<Logic3>& vec, FillMode mode, DeterministicRng& rng) {
    std::vector<uint8_t> out(vec.size(), 0);
    for (size_t i = 0; i < vec.size(); ++i) {
        if (vec[i] == Logic3::ZERO) {
            out[i] = 0;
        } else if (vec[i] == Logic3::ONE) {
            out[i] = 1;
        } else {
            out[i] = (mode == FillMode::ZERO) ? 0 : rng.next_bit();
        }
    }
    return out;
}

std::string vector_to_string(const std::vector<uint8_t>& vec) {
    std::string s;
    s.reserve(vec.size());
    for (uint8_t b : vec) {
        s.push_back(b ? '1' : '0');
    }
    return s;
}

} // namespace fatag
