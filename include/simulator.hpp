#pragma once

#include "circuit.hpp"
#include "cli.hpp"
#include "logic.hpp"
#include "rng.hpp"

#include <cstdint>
#include <istream>
#include <string>
#include <vector>

namespace fatag {

// Levelized 2-valued logic simulation: pi_vals has size ckt.pi_nets.size() (each 0 or 1).
// Returns vector of size ckt.nets.size() with evaluated 0/1 net values.
std::vector<uint8_t> simulate_2val(const Circuit& ckt, const std::vector<uint8_t>& pi_vals);

// Levelized 3-valued logic simulation: pi_vals has size ckt.pi_nets.size().
// Returns vector of size ckt.nets.size() with evaluated 0/1/X net values.
std::vector<Logic3> simulate_3val(const Circuit& ckt, const std::vector<Logic3>& pi_vals);

// 64-bit word-parallel 2-valued simulation.
// pi_words has size ckt.pi_nets.size(); net_words is resized to ckt.nets.size() and filled.
void simulate_64(const Circuit& ckt, const std::vector<uint64_t>& pi_words,
                 std::vector<uint64_t>& net_words);

struct VectorParseResult {
    bool ok = false;
    std::vector<std::vector<Logic3>> vectors;
    int error_line = 0;
    std::string error_message;
};

VectorParseResult parse_vector_stream(std::istream& in, size_t num_pis);
VectorParseResult parse_vector_file(const std::string& path, size_t num_pis);

// Fills any X bits in a 3-valued vector using FillMode and deterministic RNG, returning 0/1 bits.
std::vector<uint8_t> fill_vector(const std::vector<Logic3>& vec, FillMode mode, DeterministicRng& rng);

std::string vector_to_string(const std::vector<uint8_t>& vec);

} // namespace fatag
