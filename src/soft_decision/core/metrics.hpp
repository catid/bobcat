/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Exact outward-rounded Q16/Q8 integer arithmetic
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_METRICS_HPP
#define BOBCAT_CORE_METRICS_HPP

#include <stddef.h>
#include <stdint.h>

namespace bobcat {

static constexpr int64_t kMaxFiniteLogQ16 = (int64_t{1} << 45); // +-2^29 bits in Q16

[[maybe_unused]] static inline uint64_t rne_shr16_u64(uint64_t prod) noexcept {
    return (prod + 0x7FFFu + ((prod >> 16u) & 1u)) >> 16u;
}

[[maybe_unused]] static inline uint64_t rne_div_u64(uint64_t num, uint64_t den) noexcept {
    const uint64_t quot = num / den;
    const uint64_t rem = num % den;
    const uint64_t diff = den - rem;
    if (rem > diff || (rem == diff && (quot & 1u) != 0u)) {
        return quot + 1u;
    }
    return quot;
}

[[maybe_unused]] static inline int16_t normalize_one_llr_q8(
    int32_t raw_val, uint32_t width, uint32_t scale_q16, uint32_t *clamped) noexcept {
    int32_t v = raw_val;
    if (width == 8u) {
        if (v <= -128) {
            v = -127;
            *clamped = 1u;
        }
        v *= 32;
    } else {
        if (v <= -32768) {
            v = -32767;
            *clamped = 1u;
        }
    }
    if (v == 0) {
        return 0;
    }
    const bool neg = (v < 0);
    const uint64_t mag = static_cast<uint64_t>(neg ? -v : v);
    const uint64_t prod = mag * static_cast<uint64_t>(scale_q16);
    uint64_t scaled = rne_shr16_u64(prod);
    if (scaled > 32767u) {
        scaled = 32767u;
        *clamped = 1u;
    }
    const int32_t signed_out = neg ? -static_cast<int32_t>(scaled) : static_cast<int32_t>(scaled);
    return static_cast<int16_t>(signed_out);
}

} // namespace bobcat

#endif // BOBCAT_CORE_METRICS_HPP
