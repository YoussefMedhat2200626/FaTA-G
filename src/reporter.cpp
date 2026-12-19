#include "reporter.hpp"
#include "simulator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace fatag {

namespace {

std::string format_id(char prefix, size_t one_based_idx, size_t width) {
    std::ostringstream oss;
    oss << prefix << std::setw(static_cast<int>(width)) << std::setfill('0') << one_based_idx;
    return oss.str();
}

size_t id_width(size_t count) {
    size_t w = 3;
    size_t v = count;
    size_t d = 0;
    while (v > 0) {
        v /= 10;
        ++d;
    }
    return std::max(w, d);
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

std::string format_time_limit(double sec) {
    double r = std::round(sec);
    if (std::abs(sec - r) < 1e-9) {
        return std::to_string(static_cast<long long>(r));
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << sec;
    return oss.str();
}

std::string format_cpu_seconds(double sec) {
    // Round half-up to 2 decimal places
    double scaled = std::floor(sec * 100.0 + 0.5);
    long long hundredths = static_cast<long long>(scaled);
    if (hundredths < 0) hundredths = 0;
    std::ostringstream oss;
    oss << (hundredths / 100) << "." << std::setw(2) << std::setfill('0') << (hundredths % 100);
    return oss.str();
}

const char* fault_status_name(FaultStatus st) {
    switch (st) {
        case FaultStatus::DETECTED:   return "DETECTED";
        case FaultStatus::REDUNDANT:  return "UNDETECTABLE";
        case FaultStatus::ABORTED:    return "ABORTED";
        case FaultStatus::UNDETECTED: return "UNDETECTED";
    }
    return "UNKNOWN";
}

} // namespace

std::string format_percent_half_up(size_t num, size_t den) {
    if (den == 0) return "N/A";
    // Exact integer half-up rounding of (num * 10000 / den) hundredths of a percent.
    uint64_t scaled = static_cast<uint64_t>(num) * 10000ULL;
    uint64_t d = static_cast<uint64_t>(den);
    uint64_t val = (scaled * 2ULL + d) / (d * 2ULL);
    std::ostringstream oss;
    oss << (val / 100) << "." << std::setw(2) << std::setfill('0') << (val % 100) << "%";
    return oss.str();
}

std::string format_percent_json_number(size_t num, size_t den) {
    if (den == 0) return "null";
    uint64_t scaled = static_cast<uint64_t>(num) * 10000ULL;
    uint64_t d = static_cast<uint64_t>(den);
    uint64_t val = (scaled * 2ULL + d) / (d * 2ULL);
    std::ostringstream oss;
    oss << (val / 100) << "." << std::setw(2) << std::setfill('0') << (val % 100);
    return oss.str();
}

std::string current_iso_timestamp() {
    std::time_t now = std::time(nullptr);
    std::tm tm_buf{};
    localtime_r(&now, &tm_buf);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm_buf);
    return std::string(buf);
}

CoverageSummary compute_coverage_summary(const Circuit& ckt, const FaultSet& fs,
                                         const AtpgResult& atpg) {
    CoverageSummary cov;
    cov.total = fs.evaluated_ids.size();
    cov.detected = atpg.num_detected;
    cov.undetectable = atpg.num_undetectable;
    cov.aborted = atpg.num_aborted;

    std::array<size_t, kNumDriverCategories> cat_tot{};
    std::array<size_t, kNumDriverCategories> cat_det{};
    std::vector<size_t> lvl_tot(static_cast<size_t>(ckt.max_level) + 1, 0);
    std::vector<size_t> lvl_det(static_cast<size_t>(ckt.max_level) + 1, 0);

    for (size_t i = 0; i < fs.evaluated_ids.size(); ++i) {
        const Fault& f = fs.uncollapsed[fs.evaluated_ids[i]];
        const FaultLine& line = fs.lines[f.line_id];
        bool is_det = (atpg.status[i] == FaultStatus::DETECTED);

        if (f.stuck_val == 0) {
            cov.sa0_total++;
            if (is_det) cov.sa0_detected++;
        } else {
            cov.sa1_total++;
            if (is_det) cov.sa1_detected++;
        }

        size_t cidx = static_cast<size_t>(line.category);
        cat_tot[cidx]++;
        if (is_det) cat_det[cidx]++;

        size_t lidx = static_cast<size_t>(line.level);
        lvl_tot[lidx]++;
        if (is_det) lvl_det[lidx]++;
    }

    for (size_t c = 0; c < kNumDriverCategories; ++c) {
        if (cat_tot[c] > 0) {
            cov.by_driver_type.push_back(CategoryCoverage{
                driver_category_name(static_cast<DriverCategory>(c)),
                cat_tot[c],
                cat_det[c]
            });
        }
    }

    for (size_t l = 0; l < lvl_tot.size(); ++l) {
        if (lvl_tot[l] > 0) {
            cov.by_level.push_back(CategoryCoverage{
                "L" + std::to_string(l),
                lvl_tot[l],
                lvl_det[l]
            });
        }
    }

    return cov;
}

std::string verify_consistency(const Circuit& ckt, const FaultSet& fs,
                               const AtpgResult& atpg, const CoverageSummary& cov) {
    if (cov.detected + cov.undetectable + cov.aborted != fs.evaluated_ids.size()) {
        return "D + U + A != evaluated fault list size";
    }
    if (fs.uncollapsed_sa0 + fs.uncollapsed_sa1 != fs.uncollapsed.size()) {
        return "Uncollapsed SA0 + SA1 != uncollapsed total";
    }
    if (fs.collapsed_sa0 + fs.collapsed_sa1 != fs.collapsed_ids.size()) {
        return "Collapsed SA0 + SA1 != collapsed total";
    }
    if (fs.uncollapsed.size() != 2 * ckt.num_lines) {
        return "Uncollapsed faults != 2 * Lines";
    }
    if (ckt.num_lines != ckt.nets.size() + ckt.num_branches) {
        return "Lines != Nets + total branches";
    }
    size_t gsum = 0;
    for (size_t cnt : ckt.gate_type_counts) gsum += cnt;
    if (gsum != ckt.gates.size()) {
        return "Gate type counts do not sum to Gates";
    }
    if (ckt.nets.size() != ckt.pi_nets.size() + ckt.gates.size()) {
        return "Nets != PIs + Gates";
    }
    if (cov.sa0_total + cov.sa1_total != cov.total ||
        cov.sa0_detected + cov.sa1_detected != cov.detected) {
        return "SA0/SA1 category counts do not sum to evaluated totals";
    }
    size_t drv_tot = 0, drv_det = 0;
    for (const auto& c : cov.by_driver_type) {
        drv_tot += c.total;
        drv_det += c.detected;
    }
    if (drv_tot != cov.total || drv_det != cov.detected) {
        return "Driver-type category counts do not reproduce overall coverage";
    }
    size_t lvl_tot = 0, lvl_det = 0;
    for (const auto& c : cov.by_level) {
        lvl_tot += c.total;
        lvl_det += c.detected;
    }
    if (lvl_tot != cov.total || lvl_det != cov.detected) {
        return "Level category counts do not reproduce overall coverage";
    }
    if (atpg.vectors.size() != atpg.patterns_after_compaction) {
        return "Vector list size != Patterns (after compaction)";
    }
    for (const auto& v : atpg.vectors) {
        if (v.size() != ckt.pi_nets.size()) {
            return "Vector width != Primary inputs";
        }
    }
    for (size_t i = 0; i < fs.evaluated_ids.size(); ++i) {
        if (atpg.status[i] == FaultStatus::DETECTED) {
            if (atpg.detecting_vectors[i].empty()) {
                return "Detected fault missing detecting vector entry";
            }
            for (int vid : atpg.detecting_vectors[i]) {
                if (vid < 0 || static_cast<size_t>(vid) >= atpg.vectors.size()) {
                    return "Detection table references out-of-range vector";
                }
            }
        } else {
            if (!atpg.detecting_vectors[i].empty()) {
                return "Non-detected fault has detecting vector entry";
            }
        }
    }
    return "";
}

std::string render_text_report(const Circuit& ckt, const FaultSet& fs,
                               const CliOptions& opts, const AtpgResult& atpg,
                               const CoverageSummary& cov, const std::string& timestamp) {
    std::ostringstream ofs;

    const size_t fw = id_width(fs.evaluated_ids.size());
    const size_t vw = id_width(atpg.vectors.size());

    ofs << "=====================================================\n";
    ofs << "FaTA-G Fault Analysis Report\n";
    ofs << "Netlist : " << ckt.name << "\n";
    ofs << "Date    : " << timestamp << "\n";
    ofs << "=====================================================\n";

    ofs << "1. CIRCUIT STATISTICS\n";
    ofs << "Primary inputs     : " << ckt.pi_nets.size() << "\n";
    ofs << "Primary outputs    : " << ckt.po_nets.size() << "\n";
    ofs << "Gates              : " << ckt.gates.size() << "\n";
    ofs << "Gate types         :";
    for (size_t t = 0; t < kNumGateTypes; ++t) {
        ofs << " " << gate_type_name(static_cast<GateType>(t)) << ":" << ckt.gate_type_counts[t];
    }
    ofs << "\n";
    ofs << "Nets               : " << ckt.nets.size() << "\n";
    ofs << "Lines              : " << ckt.num_lines << "\n";
    ofs << "Levels (max depth) : " << ckt.max_level << "\n";

    ofs << "2. FAULT LIST\n";
    ofs << "Uncollapsed faults           : " << fs.uncollapsed.size() << "\n";
    ofs << "Uncollapsed SA0              : " << fs.uncollapsed_sa0 << "\n";
    ofs << "Uncollapsed SA1              : " << fs.uncollapsed_sa1 << "\n";
    ofs << "Collapsing method            : "
        << (opts.collapse == CollapseMode::EQUIV ? "equivalence" : "none") << "\n";
    ofs << "Collapsed faults             : " << fs.collapsed_ids.size() << "\n";
    ofs << "Collapsed SA0                : " << fs.collapsed_sa0 << "\n";
    ofs << "Collapsed SA1                : " << fs.collapsed_sa1 << "\n";
    ofs << "Evaluated list               : "
        << (opts.collapse == CollapseMode::EQUIV ? "collapsed" : "uncollapsed") << "\n";

    ofs << "3. TEST PATTERN GENERATION\n";
    ofs << "Algorithm            : " << atpg.algorithm << "\n";
    ofs << "Seed                 : " << opts.seed << "\n";
    ofs << "Backtrack limit      : " << opts.backtrack_limit << "\n";
    ofs << "Time limit (s)       : " << format_time_limit(opts.time_limit) << "\n";
    ofs << "Patterns (before compaction) : " << atpg.patterns_before_compaction << "\n";
    ofs << "Patterns (after compaction)  : " << atpg.patterns_after_compaction << "\n";
    ofs << "Faults detected      : " << cov.detected << "\n";
    ofs << "Undetectable         : " << cov.undetectable << "\n";
    ofs << "Aborted              : " << cov.aborted << "\n";
    ofs << "CPU time (s)         : " << format_cpu_seconds(atpg.cpu_time_sec) << "\n";

    ofs << "4. FAULT COVERAGE ANALYSIS\n";
    ofs << "Fault coverage (FC)         : " << format_percent_half_up(cov.detected, cov.total) << "\n";
    ofs << "Test coverage (TC)          : "
        << format_percent_half_up(cov.detected, cov.total - cov.undetectable) << "\n";
    ofs << "ATPG effectiveness (AE)     : "
        << format_percent_half_up(cov.detected + cov.undetectable, cov.total) << "\n";
    ofs << "SA0 fault coverage          : "
        << format_percent_half_up(cov.sa0_detected, cov.sa0_total) << "\n";
    ofs << "SA1 fault coverage          : "
        << format_percent_half_up(cov.sa1_detected, cov.sa1_total) << "\n";

    ofs << "Coverage by driver type     :";
    for (const auto& c : cov.by_driver_type) {
        ofs << " " << c.label << ":" << format_percent_half_up(c.detected, c.total);
    }
    ofs << "\n";

    ofs << "Coverage by level           :";
    for (const auto& c : cov.by_level) {
        ofs << " " << c.label << ":" << format_percent_half_up(c.detected, c.total);
    }
    ofs << "\n";

    ofs << "5. DETECTION TABLE ("
        << (opts.no_drop ? "all detecting vectors" : "first detecting vector") << ")\n";

    size_t max_line_w = 16;
    for (int ufid : fs.evaluated_ids) {
        max_line_w = std::max(max_line_w, fs.lines[fs.uncollapsed[ufid].line_id].name.size());
    }
    const size_t fid_col_w = std::max<size_t>(8, fw + 1);

    ofs << std::left << std::setw(static_cast<int>(fid_col_w)) << "Fault id"
        << " | " << std::setw(static_cast<int>(max_line_w)) << "Line"
        << " | Type | Detecting vector(s)\n";

    for (size_t i = 0; i < fs.evaluated_ids.size(); ++i) {
        const Fault& f = fs.uncollapsed[fs.evaluated_ids[i]];
        const FaultLine& line = fs.lines[f.line_id];
        std::string fid_str = format_id('F', i + 1, fw);
        std::string type_str = f.stuck_val ? "SA1" : "SA0";

        std::string vec_str;
        if (atpg.status[i] == FaultStatus::DETECTED) {
            for (size_t k = 0; k < atpg.detecting_vectors[i].size(); ++k) {
                if (k > 0) vec_str += ",";
                vec_str += format_id('v', static_cast<size_t>(atpg.detecting_vectors[i][k]) + 1, vw);
            }
        } else {
            vec_str = fault_status_name(atpg.status[i]);
        }

        ofs << std::left << std::setw(static_cast<int>(fid_col_w)) << fid_str
            << " | " << std::setw(static_cast<int>(max_line_w)) << line.name
            << " | " << std::setw(4) << type_str
            << " | " << vec_str << "\n";
    }

    ofs << "APPENDIX A: TEST VECTORS\n";
    for (size_t i = 0; i < atpg.vectors.size(); ++i) {
        ofs << format_id('v', i + 1, vw) << " " << vector_to_string(atpg.vectors[i]) << "\n";
    }

    return ofs.str();
}

bool write_text_report(const std::string& path, const Circuit& ckt, const FaultSet& fs,
                       const CliOptions& opts, const AtpgResult& atpg,
                       const CoverageSummary& cov, const std::string& timestamp,
                       std::string& err_msg) {
    std::ofstream ofs(path);
    if (!ofs.is_open()) {
        err_msg = "Cannot open text report file for writing: '" + path + "'";
        return false;
    }
    ofs << render_text_report(ckt, fs, opts, atpg, cov, timestamp);
    if (!ofs.good()) {
        err_msg = "I/O error while writing text report: '" + path + "'";
        return false;
    }
    return true;
}

std::string render_json_report(const Circuit& ckt, const FaultSet& fs,
                               const CliOptions& opts, const AtpgResult& atpg,
                               const CoverageSummary& cov, const std::string& timestamp) {
    std::ostringstream ofs;

    const size_t fw = id_width(fs.evaluated_ids.size());
    const size_t vw = id_width(atpg.vectors.size());

    ofs << "{\n";
    ofs << "  \"netlist\": \"" << json_escape(ckt.name) << "\",\n";
    ofs << "  \"date\": \"" << json_escape(timestamp) << "\",\n";

    // circuit
    ofs << "  \"circuit\": {\n";
    ofs << "    \"primary_inputs\": " << ckt.pi_nets.size() << ",\n";
    ofs << "    \"primary_outputs\": " << ckt.po_nets.size() << ",\n";
    ofs << "    \"gates\": " << ckt.gates.size() << ",\n";
    ofs << "    \"gate_types\": {";
    for (size_t t = 0; t < kNumGateTypes; ++t) {
        if (t > 0) ofs << ", ";
        ofs << "\"" << gate_type_name(static_cast<GateType>(t)) << "\": " << ckt.gate_type_counts[t];
    }
    ofs << "},\n";
    ofs << "    \"nets\": " << ckt.nets.size() << ",\n";
    ofs << "    \"lines\": " << ckt.num_lines << ",\n";
    ofs << "    \"levels\": " << ckt.max_level << "\n";
    ofs << "  },\n";

    // faults
    ofs << "  \"faults\": {\n";
    ofs << "    \"uncollapsed\": " << fs.uncollapsed.size() << ",\n";
    ofs << "    \"uncollapsed_sa0\": " << fs.uncollapsed_sa0 << ",\n";
    ofs << "    \"uncollapsed_sa1\": " << fs.uncollapsed_sa1 << ",\n";
    ofs << "    \"collapsing_method\": \""
        << (opts.collapse == CollapseMode::EQUIV ? "equivalence" : "none") << "\",\n";
    ofs << "    \"collapsed\": " << fs.collapsed_ids.size() << ",\n";
    ofs << "    \"collapsed_sa0\": " << fs.collapsed_sa0 << ",\n";
    ofs << "    \"collapsed_sa1\": " << fs.collapsed_sa1 << ",\n";
    ofs << "    \"evaluated_list\": \""
        << (opts.collapse == CollapseMode::EQUIV ? "collapsed" : "uncollapsed") << "\"\n";
    ofs << "  },\n";

    // atpg
    ofs << "  \"atpg\": {\n";
    ofs << "    \"algorithm\": \"" << json_escape(atpg.algorithm) << "\",\n";
    ofs << "    \"seed\": " << opts.seed << ",\n";
    ofs << "    \"backtrack_limit\": " << opts.backtrack_limit << ",\n";
    ofs << "    \"time_limit_s\": " << format_time_limit(opts.time_limit) << ",\n";
    ofs << "    \"patterns_before_compaction\": " << atpg.patterns_before_compaction << ",\n";
    ofs << "    \"patterns_after_compaction\": " << atpg.patterns_after_compaction << ",\n";
    ofs << "    \"detected\": " << cov.detected << ",\n";
    ofs << "    \"undetectable\": " << cov.undetectable << ",\n";
    ofs << "    \"aborted\": " << cov.aborted << ",\n";
    ofs << "    \"cpu_time_s\": " << format_cpu_seconds(atpg.cpu_time_sec) << "\n";
    ofs << "  },\n";

    // coverage
    ofs << "  \"coverage\": {\n";
    ofs << "    \"fault_coverage\": " << format_percent_json_number(cov.detected, cov.total) << ",\n";
    ofs << "    \"test_coverage\": "
        << format_percent_json_number(cov.detected, cov.total - cov.undetectable) << ",\n";
    ofs << "    \"atpg_effectiveness\": "
        << format_percent_json_number(cov.detected + cov.undetectable, cov.total) << ",\n";
    ofs << "    \"sa0_coverage\": " << format_percent_json_number(cov.sa0_detected, cov.sa0_total) << ",\n";
    ofs << "    \"sa1_coverage\": " << format_percent_json_number(cov.sa1_detected, cov.sa1_total) << ",\n";
    ofs << "    \"by_driver_type\": {";
    for (size_t i = 0; i < cov.by_driver_type.size(); ++i) {
        if (i > 0) ofs << ", ";
        const auto& c = cov.by_driver_type[i];
        ofs << "\"" << c.label << "\": " << format_percent_json_number(c.detected, c.total);
    }
    ofs << "},\n";
    ofs << "    \"by_level\": {";
    for (size_t i = 0; i < cov.by_level.size(); ++i) {
        if (i > 0) ofs << ", ";
        const auto& c = cov.by_level[i];
        ofs << "\"" << c.label << "\": " << format_percent_json_number(c.detected, c.total);
    }
    ofs << "}\n";
    ofs << "  },\n";

    // detection_table
    ofs << "  \"detection_table\": [\n";
    for (size_t i = 0; i < fs.evaluated_ids.size(); ++i) {
        const Fault& f = fs.uncollapsed[fs.evaluated_ids[i]];
        const FaultLine& line = fs.lines[f.line_id];
        ofs << "    {\"fault_id\": \"" << format_id('F', i + 1, fw)
            << "\", \"line\": \"" << json_escape(line.name)
            << "\", \"type\": \"" << (f.stuck_val ? "SA1" : "SA0")
            << "\", \"status\": \"" << fault_status_name(atpg.status[i])
            << "\", \"detecting_vectors\": [";
        for (size_t k = 0; k < atpg.detecting_vectors[i].size(); ++k) {
            if (k > 0) ofs << ", ";
            ofs << "\"" << format_id('v', static_cast<size_t>(atpg.detecting_vectors[i][k]) + 1, vw) << "\"";
        }
        ofs << "]}" << (i + 1 < fs.evaluated_ids.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    // vectors
    ofs << "  \"vectors\": [\n";
    for (size_t i = 0; i < atpg.vectors.size(); ++i) {
        ofs << "    {\"id\": \"" << format_id('v', i + 1, vw)
            << "\", \"pattern\": \"" << vector_to_string(atpg.vectors[i]) << "\"}"
            << (i + 1 < atpg.vectors.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";

    return ofs.str();
}

bool write_json_report(const std::string& path, const Circuit& ckt, const FaultSet& fs,
                       const CliOptions& opts, const AtpgResult& atpg,
                       const CoverageSummary& cov, const std::string& timestamp,
                       std::string& err_msg) {
    std::ofstream ofs(path);
    if (!ofs.is_open()) {
        err_msg = "Cannot open JSON report file for writing: '" + path + "'";
        return false;
    }
    ofs << render_json_report(ckt, fs, opts, atpg, cov, timestamp);
    if (!ofs.good()) {
        err_msg = "I/O error while writing JSON report: '" + path + "'";
        return false;
    }
    return true;
}

bool write_graph_json(const std::string& path, const Circuit& ckt, const FaultSet& fs,
                      std::string& err_msg) {
    std::ofstream ofs(path);
    if (!ofs.is_open()) {
        err_msg = "Cannot open graph JSON file for writing: '" + path + "'";
        return false;
    }

    auto write_int_array = [&](const std::vector<int>& arr) {
        ofs << "[";
        for (size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) ofs << ", ";
            ofs << arr[i];
        }
        ofs << "]";
    };

    ofs << "{\n";
    ofs << "  \"name\": \"" << json_escape(ckt.name) << "\",\n";
    ofs << "  \"max_level\": " << ckt.max_level << ",\n";
    ofs << "  \"num_branches\": " << ckt.num_branches << ",\n";
    ofs << "  \"num_lines\": " << ckt.num_lines << ",\n";
    ofs << "  \"gate_types\": {";
    for (size_t t = 0; t < kNumGateTypes; ++t) {
        if (t > 0) ofs << ", ";
        ofs << "\"" << gate_type_name(static_cast<GateType>(t)) << "\": " << ckt.gate_type_counts[t];
    }
    ofs << "},\n";
    ofs << "  \"fault_summary\": {\n";
    ofs << "    \"uncollapsed\": " << fs.uncollapsed.size() << ",\n";
    ofs << "    \"uncollapsed_sa0\": " << fs.uncollapsed_sa0 << ",\n";
    ofs << "    \"uncollapsed_sa1\": " << fs.uncollapsed_sa1 << ",\n";
    ofs << "    \"collapsed\": " << fs.collapsed_ids.size() << ",\n";
    ofs << "    \"collapsed_sa0\": " << fs.collapsed_sa0 << ",\n";
    ofs << "    \"collapsed_sa1\": " << fs.collapsed_sa1 << "\n";
    ofs << "  },\n";
    ofs << "  \"pi_nets\": ";
    write_int_array(ckt.pi_nets);
    ofs << ",\n";
    ofs << "  \"po_nets\": ";
    write_int_array(ckt.po_nets);
    ofs << ",\n";
    ofs << "  \"topo_gates\": ";
    write_int_array(ckt.topo_gates);
    ofs << ",\n";

    ofs << "  \"nets\": [\n";
    for (size_t i = 0; i < ckt.nets.size(); ++i) {
        const auto& n = ckt.nets[i];
        ofs << "    {\"id\": " << n.id
            << ", \"name\": \"" << json_escape(n.name) << "\""
            << ", \"is_pi\": " << (n.is_pi ? "true" : "false")
            << ", \"is_po\": " << (n.is_po ? "true" : "false")
            << ", \"driver_gate\": " << n.driver_gate
            << ", \"level\": " << n.level
            << ", \"source_line\": " << n.source_line
            << ", \"fanout_count\": " << n.fanouts.size()
            << ", \"has_branches\": " << (n.has_branches() ? "true" : "false")
            << ", \"fanouts\": [";
        for (size_t j = 0; j < n.fanouts.size(); ++j) {
            if (j > 0) ofs << ", ";
            ofs << "{\"gate_id\": " << n.fanouts[j].gate_id
                << ", \"input_idx\": " << n.fanouts[j].input_idx << "}";
        }
        ofs << "]}" << (i + 1 < ckt.nets.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"gates\": [\n";
    for (size_t i = 0; i < ckt.gates.size(); ++i) {
        const auto& g = ckt.gates[i];
        ofs << "    {\"id\": " << g.id
            << ", \"type\": \"" << gate_type_name(g.type) << "\""
            << ", \"output_net\": " << g.output_net
            << ", \"level\": " << g.level
            << ", \"source_line\": " << g.source_line
            << ", \"input_nets\": ";
        write_int_array(g.input_nets);
        ofs << "}" << (i + 1 < ckt.gates.size() ? "," : "") << "\n";
    }
    ofs << "  ],\n";

    ofs << "  \"lines\": [\n";
    for (size_t i = 0; i < fs.lines.size(); ++i) {
        const auto& l = fs.lines[i];
        ofs << "    {\"id\": " << l.id
            << ", \"net_id\": " << l.net_id
            << ", \"name\": \"" << json_escape(l.name) << "\""
            << ", \"is_branch\": " << (l.is_branch ? "true" : "false")
            << ", \"sink_gate\": " << l.sink_gate
            << ", \"sink_input_idx\": " << l.sink_input_idx
            << ", \"is_po_tap\": " << (l.is_po_tap ? "true" : "false")
            << ", \"level\": " << l.level
            << ", \"category\": \"" << driver_category_name(l.category) << "\"}"
            << (i + 1 < fs.lines.size() ? "," : "") << "\n";
    }
    ofs << "  ]\n";
    ofs << "}\n";

    if (!ofs.good()) {
        err_msg = "I/O error while writing graph JSON: '" + path + "'";
        return false;
    }
    return true;
}

} // namespace fatag
