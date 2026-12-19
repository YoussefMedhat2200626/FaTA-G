#pragma once

#include "atpg.hpp"
#include "circuit.hpp"
#include "cli.hpp"
#include "fault.hpp"

#include <string>
#include <vector>

namespace fatag {

struct CategoryCoverage {
    std::string label;
    size_t total = 0;
    size_t detected = 0;
};

struct CoverageSummary {
    size_t total = 0;
    size_t detected = 0;
    size_t undetectable = 0;
    size_t aborted = 0;

    size_t sa0_total = 0;
    size_t sa0_detected = 0;
    size_t sa1_total = 0;
    size_t sa1_detected = 0;

    std::vector<CategoryCoverage> by_driver_type;
    std::vector<CategoryCoverage> by_level;
};

// Formats (num / den) * 100% with exact half-up rounding to 2 decimal places ("N/A" if den == 0).
std::string format_percent_half_up(size_t num, size_t den);

// Formats (num / den) * 100 with exact half-up rounding as a numeric JSON string ("null" if den == 0).
std::string format_percent_json_number(size_t num, size_t den);

CoverageSummary compute_coverage_summary(const Circuit& ckt, const FaultSet& fs,
                                         const AtpgResult& atpg);

// Verifies all §8.3 consistency invariants. Returns empty string if valid, or error description.
std::string verify_consistency(const Circuit& ckt, const FaultSet& fs,
                               const AtpgResult& atpg, const CoverageSummary& cov);

std::string current_iso_timestamp();

std::string render_text_report(const Circuit& ckt, const FaultSet& fs,
                               const CliOptions& opts, const AtpgResult& atpg,
                               const CoverageSummary& cov, const std::string& timestamp);

std::string render_json_report(const Circuit& ckt, const FaultSet& fs,
                               const CliOptions& opts, const AtpgResult& atpg,
                               const CoverageSummary& cov, const std::string& timestamp);

bool write_text_report(const std::string& path, const Circuit& ckt, const FaultSet& fs,
                       const CliOptions& opts, const AtpgResult& atpg,
                       const CoverageSummary& cov, const std::string& timestamp,
                       std::string& err_msg);

bool write_json_report(const std::string& path, const Circuit& ckt, const FaultSet& fs,
                       const CliOptions& opts, const AtpgResult& atpg,
                       const CoverageSummary& cov, const std::string& timestamp,
                       std::string& err_msg);

bool write_graph_json(const std::string& path, const Circuit& ckt, const FaultSet& fs,
                      std::string& err_msg);

} // namespace fatag
