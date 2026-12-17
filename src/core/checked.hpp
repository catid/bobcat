/*
 * Bobcat (BOBCAT_1.0) — Checked integer & span bounds helpers
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_CHECKED_HPP
#define BOBCAT_CORE_CHECKED_HPP

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

namespace bobcat {

[[maybe_unused]] static inline bool checked_add_size(size_t a, size_t b, size_t *out) noexcept {
    return !__builtin_add_overflow(a, b, out);
}

[[maybe_unused]] static inline bool checked_mul_size(size_t a, size_t b, size_t *out) noexcept {
    return !__builtin_mul_overflow(a, b, out);
}

[[maybe_unused]] static inline bool round_up_64(size_t x, size_t *out) noexcept {
    size_t tmp = 0;
    if (__builtin_add_overflow(x, static_cast<size_t>(63u), &tmp)) {
        return false;
    }
    *out = tmp & ~static_cast<size_t>(63u);
    return true;
}

[[maybe_unused]] static inline bool is_aligned_ptr(const void *p, size_t align) noexcept {
    return (reinterpret_cast<uintptr_t>(p) & static_cast<uintptr_t>(align - 1u)) == 0u;
}

[[maybe_unused]] static inline bool span_address_valid(const void *p, size_t bytes) noexcept {
    if (bytes == 0u) {
        return true;
    }
    if (p == nullptr) {
        return false;
    }
    uintptr_t end_addr = 0;
    return !__builtin_add_overflow(reinterpret_cast<uintptr_t>(p), static_cast<uintptr_t>(bytes), &end_addr);
}

[[maybe_unused]] static inline bool ranges_overlap(
    const void *p1, size_t len1, const void *p2, size_t len2) noexcept {
    if (p1 == nullptr || p2 == nullptr || len1 == 0u || len2 == 0u) {
        return false;
    }
    const uintptr_t a0 = reinterpret_cast<uintptr_t>(p1);
    const uintptr_t b0 = reinterpret_cast<uintptr_t>(p2);
    uintptr_t a1 = 0;
    uintptr_t b1 = 0;
    if (__builtin_add_overflow(a0, static_cast<uintptr_t>(len1), &a1) ||
        __builtin_add_overflow(b0, static_cast<uintptr_t>(len2), &b1)) {
        return true;
    }
    return (a0 < b1) && (b0 < a1);
}

[[maybe_unused]] static inline uint32_t ceil_log2_u32(uint32_t v) noexcept {
    if (v <= 1u) {
        return 0u;
    }
    uint32_t x = v - 1u;
    uint32_t r = 0u;
    while (x != 0u) {
        x >>= 1u;
        ++r;
    }
    return r;
}

} // namespace bobcat

#endif // BOBCAT_CORE_CHECKED_HPP
