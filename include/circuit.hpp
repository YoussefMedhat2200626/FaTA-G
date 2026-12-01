#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace fatag {

enum class GateType : int {
    AND = 0,
    OR = 1,
    NOT = 2,
    NAND = 3,
    NOR = 4,
    XOR = 5,
    XNOR = 6,
    BUFF = 7
};

constexpr size_t kNumGateTypes = 8;

const char* gate_type_name(GateType t);

struct FanoutPin {
    int gate_id = -1;    // -1 represents a primary output (PO) tap
    int input_idx = -1;  // input pin index on gate_id (-1 for PO tap)

    bool is_po_tap() const { return gate_id < 0; }
};

struct Net {
    int id = -1;
    std::string name;
    bool is_pi = false;
    bool is_po = false;
    int driver_gate = -1; // -1 if PI
    int level = 0;
    int source_line = 0;  // declaration/definition line number
    std::vector<FanoutPin> fanouts;

    size_t fanout_count() const { return fanouts.size(); }
    bool has_branches() const { return fanouts.size() > 1; }
};

struct Gate {
    int id = -1;
    GateType type = GateType::AND;
    int output_net = -1;
    std::vector<int> input_nets;
    int level = 0;
    int source_line = 0;
};

struct Circuit {
    std::string name;
    std::vector<Net> nets;
    std::vector<Gate> gates;
    std::vector<int> pi_nets;
    std::vector<int> po_nets;
    std::vector<int> topo_gates;
    std::unordered_map<std::string, int> net_by_name;

    std::array<size_t, kNumGateTypes> gate_type_counts{};
    int max_level = 0;
    size_t num_branches = 0;
    size_t num_lines = 0;

    int find_net(const std::string& net_name) const;

    // Populates fanouts, branch/line counts, gate_type_counts, topo_gates, and levels.
    // Returns -1 on success, or the source line number of a gate involved in a combinational loop (E07).
    int finalize_and_levelize();
};

} // namespace fatag
