// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <bobcat/bobcat.h>

// Public sizes for each wire and effort, independent of the solver's
// compile-time layout. Any change must account for the candidate log.
namespace fec_test {
constexpr size_t scratch(uint32_t n, uint32_t k, bobcat_effort_t, uint32_t flags) {
    if (k == 1 || k + 1 >= n || (flags & BOBCAT_FLAG_GREEDY_ONLY))
        return 8192;
    if (n <= 96 || (flags & BOBCAT_FLAG_LOW_RAM_32K))
        return 32768;
    return 524288;
}
} // namespace fec_test
