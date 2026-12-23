#pragma once

#include "circuit.hpp"

#include <istream>
#include <string>
#include <vector>

namespace fatag {

struct ParseError {
    int exit_code = 0;    // 0=ok, 1=I/O, 2=syntax, 3=semantic
    std::string code;     // "E01".."E10", or "IO"
    int line = 0;
    std::string message;

    std::string format() const {
        return "ERROR " + code + " line " + std::to_string(line) + ": " + message;
    }
};

struct ParseResult {
    bool ok = false;
    Circuit circuit;
    ParseError error;               // First error (authoritative for CLI exit code)
    std::vector<ParseError> errors; // All syntax & semantic errors found across the file
};

ParseResult parse_bench_file(const std::string& path);
ParseResult parse_bench_stream(std::istream& in, const std::string& circuit_name);

} // namespace fatag
