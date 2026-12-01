#include "reporter.hpp"

#include <cassert>
#include <iostream>

using namespace fatag;

int main() {
    // Half-up rounding & N/A denominator checks (§4.4)
    assert(format_percent_half_up(0, 0) == "N/A");
    assert(format_percent_json_number(0, 0) == "null");
    assert(format_percent_half_up(22, 22) == "100.00%");
    assert(format_percent_half_up(1, 8) == "12.50%");
    assert(format_percent_half_up(1, 4000) == "0.03%");   // 0.025% rounds half-up -> 0.03%
    assert(format_percent_half_up(3, 4000) == "0.08%");   // 0.075% rounds half-up -> 0.08%
    assert(format_percent_half_up(1, 3) == "33.33%");
    assert(format_percent_half_up(2, 3) == "66.67%");
    std::cout << "Milestone 6 unit tests passed (8 checks)!\n";
    return 0;
}
