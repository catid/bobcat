// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <bobcat/bobcat.h>

// Public sizes for each wire and effort, independent of the solver's
// compile-time layout. Any change must account for the candidate log.
namespace fec_test {
struct Size {
    uint32_t n, k;
    size_t bytes[4];
};
inline constexpr Size native[] = {
    {16384, 8192, {89344, 90368, 91392, 176640}},
    {32768, 16384, {178688, 180736, 182784, 353280}},
    {65536, 32768, {357376, 361472, 365568, 482688}},
};

constexpr size_t scratch(uint32_t n, uint32_t k, bobcat_effort_t effort, uint32_t flags) {
    if (k == 1 || k + 1 >= n || (flags & BOBCAT_FLAG_GREEDY_ONLY))
        return 8192;
    if (n <= 96 || (flags & BOBCAT_FLAG_LOW_RAM_32K))
        return 32768;
    for (auto &p : native)
        if (n == p.n && k == p.k)
            return p.bytes[effort];
    return 524288;
}
} // namespace fec_test
