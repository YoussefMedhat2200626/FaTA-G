#pragma once

#include "circuit.hpp"

#include <cstdint>
#include <vector>

namespace fatag {

enum class Logic3 : uint8_t {
    ZERO = 0,
    ONE = 1,
    X = 2
};

inline constexpr Logic3 not3(Logic3 v) {
    if (v == Logic3::ZERO) return Logic3::ONE;
    if (v == Logic3::ONE)  return Logic3::ZERO;
    return Logic3::X;
}

inline constexpr char logic3_char(Logic3 v) {
    if (v == Logic3::ZERO) return '0';
    if (v == Logic3::ONE)  return '1';
    return 'X';
}

inline constexpr Logic3 controlling_value(GateType t) {
    switch (t) {
        case GateType::AND:
        case GateType::NAND:
            return Logic3::ZERO;
        case GateType::OR:
        case GateType::NOR:
            return Logic3::ONE;
        default:
            return Logic3::X;
    }
}

inline constexpr Logic3 non_controlling_value(GateType t) {
    switch (t) {
        case GateType::AND:
        case GateType::NAND:
            return Logic3::ONE;
        case GateType::OR:
        case GateType::NOR:
            return Logic3::ZERO;
        default:
            return Logic3::X;
    }
}

inline constexpr bool is_inverting_gate(GateType t) {
    switch (t) {
        case GateType::NAND:
        case GateType::NOR:
        case GateType::NOT:
        case GateType::XNOR:
            return true;
        default:
            return false;
    }
}

// 9-valued dual-rail algebra (exact superset of Roth's 5-valued 0/1/X/D/D_BAR algebra).
// Good-machine and faulty-machine channels are each exact 3-valued signals.
struct Logic9 {
    Logic3 good = Logic3::X;
    Logic3 faulty = Logic3::X;

    constexpr bool operator==(const Logic9& o) const {
        return good == o.good && faulty == o.faulty;
    }
    constexpr bool operator!=(const Logic9& o) const { return !(*this == o); }

    constexpr bool is_d() const { return good == Logic3::ONE && faulty == Logic3::ZERO; }
    constexpr bool is_dbar() const { return good == Logic3::ZERO && faulty == Logic3::ONE; }
    constexpr bool is_d_or_dbar() const { return is_d() || is_dbar(); }
    constexpr bool is_x() const { return good == Logic3::X && faulty == Logic3::X; }
    constexpr bool has_x() const { return good == Logic3::X || faulty == Logic3::X; }
    constexpr bool may_propagate() const {
        return is_d_or_dbar() || has_x();
    }
};

inline constexpr Logic9 kL9_0{Logic3::ZERO, Logic3::ZERO};
inline constexpr Logic9 kL9_1{Logic3::ONE, Logic3::ONE};
inline constexpr Logic9 kL9_X{Logic3::X, Logic3::X};
inline constexpr Logic9 kL9_D{Logic3::ONE, Logic3::ZERO};
inline constexpr Logic9 kL9_DBAR{Logic3::ZERO, Logic3::ONE};

inline constexpr Logic9 from_logic3(Logic3 v) { return Logic9{v, v}; }

inline uint8_t eval_gate2(GateType type, const std::vector<int>& in_nets,
                          const std::vector<uint8_t>& net_vals) {
    switch (type) {
        case GateType::AND: {
            for (int n : in_nets) if (net_vals[n] == 0) return 0;
            return 1;
        }
        case GateType::NAND: {
            for (int n : in_nets) if (net_vals[n] == 0) return 1;
            return 0;
        }
        case GateType::OR: {
            for (int n : in_nets) if (net_vals[n] != 0) return 1;
            return 0;
        }
        case GateType::NOR: {
            for (int n : in_nets) if (net_vals[n] != 0) return 0;
            return 1;
        }
        case GateType::NOT:
            return static_cast<uint8_t>(net_vals[in_nets[0]] ^ 1u);
        case GateType::BUFF:
            return static_cast<uint8_t>(net_vals[in_nets[0]] & 1u);
        case GateType::XOR: {
            uint8_t acc = 0;
            for (int n : in_nets) acc ^= (net_vals[n] & 1u);
            return acc;
        }
        case GateType::XNOR: {
            uint8_t acc = 0;
            for (int n : in_nets) acc ^= (net_vals[n] & 1u);
            return static_cast<uint8_t>(acc ^ 1u);
        }
    }
    return 0;
}

inline uint64_t eval_gate_word(GateType type, const std::vector<int>& in_nets,
                               const std::vector<uint64_t>& net_words) {
    switch (type) {
        case GateType::AND: {
            uint64_t acc = ~0ULL;
            for (int n : in_nets) acc &= net_words[n];
            return acc;
        }
        case GateType::NAND: {
            uint64_t acc = ~0ULL;
            for (int n : in_nets) acc &= net_words[n];
            return ~acc;
        }
        case GateType::OR: {
            uint64_t acc = 0ULL;
            for (int n : in_nets) acc |= net_words[n];
            return acc;
        }
        case GateType::NOR: {
            uint64_t acc = 0ULL;
            for (int n : in_nets) acc |= net_words[n];
            return ~acc;
        }
        case GateType::NOT:
            return ~net_words[in_nets[0]];
        case GateType::BUFF:
            return net_words[in_nets[0]];
        case GateType::XOR: {
            uint64_t acc = 0ULL;
            for (int n : in_nets) acc ^= net_words[n];
            return acc;
        }
        case GateType::XNOR: {
            uint64_t acc = 0ULL;
            for (int n : in_nets) acc ^= net_words[n];
            return ~acc;
        }
    }
    return 0ULL;
}

inline Logic3 eval_gate3_from_vals(GateType type, const Logic3* vals, size_t n) {
    switch (type) {
        case GateType::AND:
        case GateType::NAND: {
            bool has_x = false;
            for (size_t i = 0; i < n; ++i) {
                if (vals[i] == Logic3::ZERO) {
                    return (type == GateType::AND) ? Logic3::ZERO : Logic3::ONE;
                }
                if (vals[i] == Logic3::X) has_x = true;
            }
            if (has_x) return Logic3::X;
            return (type == GateType::AND) ? Logic3::ONE : Logic3::ZERO;
        }
        case GateType::OR:
        case GateType::NOR: {
            bool has_x = false;
            for (size_t i = 0; i < n; ++i) {
                if (vals[i] == Logic3::ONE) {
                    return (type == GateType::OR) ? Logic3::ONE : Logic3::ZERO;
                }
                if (vals[i] == Logic3::X) has_x = true;
            }
            if (has_x) return Logic3::X;
            return (type == GateType::OR) ? Logic3::ZERO : Logic3::ONE;
        }
        case GateType::NOT:
            return not3(vals[0]);
        case GateType::BUFF:
            return vals[0];
        case GateType::XOR:
        case GateType::XNOR: {
            uint8_t parity = 0;
            for (size_t i = 0; i < n; ++i) {
                if (vals[i] == Logic3::X) return Logic3::X;
                if (vals[i] == Logic3::ONE) parity ^= 1u;
            }
            if (type == GateType::XNOR) parity ^= 1u;
            return parity ? Logic3::ONE : Logic3::ZERO;
        }
    }
    return Logic3::X;
}

inline Logic3 eval_gate3(GateType type, const std::vector<int>& in_nets,
                         const std::vector<Logic3>& net_vals) {
    switch (type) {
        case GateType::AND:
        case GateType::NAND: {
            bool has_x = false;
            for (int nid : in_nets) {
                Logic3 v = net_vals[nid];
                if (v == Logic3::ZERO) {
                    return (type == GateType::AND) ? Logic3::ZERO : Logic3::ONE;
                }
                if (v == Logic3::X) has_x = true;
            }
            if (has_x) return Logic3::X;
            return (type == GateType::AND) ? Logic3::ONE : Logic3::ZERO;
        }
        case GateType::OR:
        case GateType::NOR: {
            bool has_x = false;
            for (int nid : in_nets) {
                Logic3 v = net_vals[nid];
                if (v == Logic3::ONE) {
                    return (type == GateType::OR) ? Logic3::ONE : Logic3::ZERO;
                }
                if (v == Logic3::X) has_x = true;
            }
            if (has_x) return Logic3::X;
            return (type == GateType::OR) ? Logic3::ZERO : Logic3::ONE;
        }
        case GateType::NOT:
            return not3(net_vals[in_nets[0]]);
        case GateType::BUFF:
            return net_vals[in_nets[0]];
        case GateType::XOR:
        case GateType::XNOR: {
            uint8_t parity = 0;
            for (int nid : in_nets) {
                Logic3 v = net_vals[nid];
                if (v == Logic3::X) return Logic3::X;
                if (v == Logic3::ONE) parity ^= 1u;
            }
            if (type == GateType::XNOR) parity ^= 1u;
            return parity ? Logic3::ONE : Logic3::ZERO;
        }
    }
    return Logic3::X;
}

inline Logic9 eval_gate9_from_vals(GateType type, const Logic9* vals, size_t n) {
    // Evaluate good and faulty channels independently with exact 3-valued gate semantics.
    auto eval_channel = [&](bool use_faulty) -> Logic3 {
        auto get = [&](size_t i) { return use_faulty ? vals[i].faulty : vals[i].good; };
        switch (type) {
            case GateType::AND:
            case GateType::NAND: {
                bool has_x = false;
                for (size_t i = 0; i < n; ++i) {
                    Logic3 v = get(i);
                    if (v == Logic3::ZERO) {
                        return (type == GateType::AND) ? Logic3::ZERO : Logic3::ONE;
                    }
                    if (v == Logic3::X) has_x = true;
                }
                if (has_x) return Logic3::X;
                return (type == GateType::AND) ? Logic3::ONE : Logic3::ZERO;
            }
            case GateType::OR:
            case GateType::NOR: {
                bool has_x = false;
                for (size_t i = 0; i < n; ++i) {
                    Logic3 v = get(i);
                    if (v == Logic3::ONE) {
                        return (type == GateType::OR) ? Logic3::ONE : Logic3::ZERO;
                    }
                    if (v == Logic3::X) has_x = true;
                }
                if (has_x) return Logic3::X;
                return (type == GateType::OR) ? Logic3::ZERO : Logic3::ONE;
            }
            case GateType::NOT:
                return not3(get(0));
            case GateType::BUFF:
                return get(0);
            case GateType::XOR:
            case GateType::XNOR: {
                uint8_t parity = 0;
                for (size_t i = 0; i < n; ++i) {
                    Logic3 v = get(i);
                    if (v == Logic3::X) return Logic3::X;
                    if (v == Logic3::ONE) parity ^= 1u;
                }
                if (type == GateType::XNOR) parity ^= 1u;
                return parity ? Logic3::ONE : Logic3::ZERO;
            }
        }
        return Logic3::X;
    };

    return Logic9{eval_channel(false), eval_channel(true)};
}

} // namespace fatag
