/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Chronological MSB-first packed bit helpers
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_BITSPAN_HPP
#define BOBCAT_CORE_BITSPAN_HPP

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

namespace bobcat {

[[maybe_unused]] static inline size_t packed_bit_bytes(size_t bits) noexcept {
    return (bits >> 3u) + ((bits & 7u) != 0u ? 1u : 0u);
}

[[maybe_unused]] static inline uint32_t bit_get_msb(const uint8_t *buf, size_t bit_idx) noexcept {
    return (static_cast<uint32_t>(buf[bit_idx >> 3u]) >> (7u - static_cast<uint32_t>(bit_idx & 7u))) & 1u;
}

[[maybe_unused]] static inline bool has_dirty_low_pad(const uint8_t *buf, size_t bits) noexcept {
    const size_t rem = bits & 7u;
    if (rem == 0u || bits == 0u) {
        return false;
    }
    const uint8_t mask = static_cast<uint8_t>((1u << (8u - rem)) - 1u);
    return (buf[bits >> 3u] & mask) != 0u;
}

} // namespace bobcat

#endif // BOBCAT_CORE_BITSPAN_HPP
