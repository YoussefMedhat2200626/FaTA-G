#pragma once

#include "circuit.hpp"
#include "cli.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fatag {

enum class DriverCategory : int {
    INPUT = 0,
    AND = 1,
    OR = 2,
    NOT = 3,
    NAND = 4,
    NOR = 5,
    XOR = 6,
    XNOR = 7,
    BUFF = 8
};

constexpr size_t kNumDriverCategories = 9;
const char* driver_category_name(DriverCategory cat);
DriverCategory gate_type_to_category(GateType t);

struct FaultLine {
    int id = -1;
    int net_id = -1;
    bool is_branch = false;
    int sink_gate = -1;       // >= 0 for gate-pin branch; -1 for stem or PO tap
    int sink_input_idx = -1;  // pin index on sink_gate; -1 for stem or PO tap
    bool is_po_tap = false;   // true iff branch specifically to a PO tap
    int level = 0;            // level of stem net (§8.2)
    DriverCategory category = DriverCategory::INPUT;
    std::string name;         // display name for detection table
};

struct Fault {
    int id = -1;              // index in uncollapsed list (0 .. 2*lines - 1)
    int line_id = -1;
    uint8_t stuck_val = 0;    // 0 = SA0, 1 = SA1
    int rep_id = -1;          // representative fault id after equivalence collapsing
};

struct FaultSet {
    std::vector<FaultLine> lines;
    std::vector<int> net_stem_line;               // net_id -> stem line id
    std::vector<std::vector<int>> gate_in_lines;  // gate_id -> [input_idx -> line id]

    std::vector<Fault> uncollapsed;
    std::vector<int> collapsed_ids;               // indices into uncollapsed
    std::vector<int> evaluated_ids;               // collapsed_ids or all uncollapsed ids

    size_t uncollapsed_sa0 = 0;
    size_t uncollapsed_sa1 = 0;
    size_t collapsed_sa0 = 0;
    size_t collapsed_sa1 = 0;
};

FaultSet build_fault_set(const Circuit& ckt, CollapseMode collapse_mode);

} // namespace fatag
