/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Portable C++20 checked integer, U128 & bit helpers
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_CHECKED_HPP
#define BOBCAT_CORE_CHECKED_HPP

#include <bit>
#include <type_traits>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


#if defined(__GNUC__) || defined(__clang__)
#  define BOBCAT_LIKELY(x)   __builtin_expect(!!(x), 1)
#  define BOBCAT_UNLIKELY(x) __builtin_expect(!!(x), 0)
#  define BOBCAT_FORCEINLINE __attribute__((always_inline)) inline
#  define BOBCAT_NOINLINE    __attribute__((noinline))
#elif defined(_WIN32)
#  define BOBCAT_LIKELY(x)   (x)
#  define BOBCAT_UNLIKELY(x) (x)
#  define BOBCAT_FORCEINLINE __forceinline
#  define BOBCAT_NOINLINE    __declspec(noinline)
#else
#  define BOBCAT_LIKELY(x)   (x)
#  define BOBCAT_UNLIKELY(x) (x)
#  define BOBCAT_FORCEINLINE inline
#  define BOBCAT_NOINLINE
#endif

namespace bobcat {

[[maybe_unused]] static inline constexpr bool checked_add_size(
    size_t a, size_t b, size_t *out) noexcept {
    if (a > (SIZE_MAX - b)) {
        return false;
    }
    *out = a + b;
    return true;
}

[[maybe_unused]] static inline constexpr bool checked_mul_size(
    size_t a, size_t b, size_t *out) noexcept {
    if (a != 0u && b > (SIZE_MAX / a)) {
        return false;
    }
    *out = a * b;
    return true;
}

[[maybe_unused]] static inline constexpr bool round_up_64(size_t x, size_t *out) noexcept {
    size_t tmp = 0u;
    if (!checked_add_size(x, static_cast<size_t>(63u), &tmp)) {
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
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return static_cast<uintptr_t>(bytes) <= (UINTPTR_MAX - addr);
}

[[maybe_unused]] static inline bool ranges_overlap(
    const void *p1, size_t len1, const void *p2, size_t len2) noexcept {
    if (p1 == nullptr || p2 == nullptr || len1 == 0u || len2 == 0u) {
        return false;
    }
    const uintptr_t a0 = reinterpret_cast<uintptr_t>(p1);
    const uintptr_t b0 = reinterpret_cast<uintptr_t>(p2);
    if (static_cast<uintptr_t>(len1) > (UINTPTR_MAX - a0) ||
        static_cast<uintptr_t>(len2) > (UINTPTR_MAX - b0)) {
        return true;
    }
    const uintptr_t a1 = a0 + static_cast<uintptr_t>(len1);
    const uintptr_t b1 = b0 + static_cast<uintptr_t>(len2);
    return (a0 < b1) && (b0 < a1);
}

[[maybe_unused]] static inline constexpr uint32_t ceil_log2_u32(uint32_t v) noexcept {
    if (v <= 1u) {
        return 0u;
    }
    return 32u - static_cast<uint32_t>(std::countl_zero(v - 1u));
}

[[maybe_unused]] static inline constexpr uint32_t popcount64(uint64_t x) noexcept {
    return static_cast<uint32_t>(std::popcount(x));
}

[[maybe_unused]] static inline constexpr uint32_t popcount32(uint32_t x) noexcept {
    return static_cast<uint32_t>(std::popcount(x));
}

static constexpr uint8_t kDeBruijnCtz64[64] = {
     0u,  1u, 48u,  2u, 57u, 49u, 28u,  3u,
    61u, 58u, 50u, 42u, 38u, 29u, 17u,  4u,
    62u, 55u, 59u, 36u, 53u, 51u, 43u, 22u,
    45u, 39u, 33u, 30u, 24u, 18u, 12u,  5u,
    63u, 47u, 56u, 27u, 60u, 41u, 37u, 16u,
    54u, 35u, 52u, 21u, 44u, 32u, 23u, 11u,
    46u, 26u, 40u, 15u, 34u, 20u, 31u, 10u,
    25u, 14u, 19u,  9u, 13u,  8u,  7u,  6u
};

[[maybe_unused]] static inline constexpr uint32_t ctz64(uint64_t x) noexcept {
    if (x == 0ULL) {
        return 64u;
    }
    const uint64_t lsb = x & (uint64_t{0} - x);
    uint64_t idx = (lsb * 0x03F79D71B4CB0A89ULL) >> 58u;
#if defined(__GNUC__) || defined(__clang__)
    if (!std::is_constant_evaluated()) {
        asm("" : "+r"(idx));
    }
#endif
    return static_cast<uint32_t>(kDeBruijnCtz64[idx]);
}

[[maybe_unused]] static inline constexpr uint32_t clz64(uint64_t x) noexcept {
    return static_cast<uint32_t>(std::countl_zero(x));
}

[[maybe_unused]] static inline constexpr uint64_t bswap64(uint64_t x) noexcept {
    return ((x & 0x00000000000000FFULL) << 56u) |
           ((x & 0x000000000000FF00ULL) << 40u) |
           ((x & 0x0000000000FF0000ULL) << 24u) |
           ((x & 0x00000000FF000000ULL) <<  8u) |
           ((x & 0x000000FF00000000ULL) >>  8u) |
           ((x & 0x0000FF0000000000ULL) >> 24u) |
           ((x & 0x00FF000000000000ULL) >> 40u) |
           ((x & 0xFF00000000000000ULL) >> 56u);
}

/* Portable 128-bit unsigned integer (MSVC / 32-bit / LP64 clean). */
struct U128 {
    uint64_t lo;
    uint64_t hi;
};

[[maybe_unused]] static inline constexpr U128 u128_from_u64(uint64_t v) noexcept {
    return U128{ v, 0ULL };
}

[[maybe_unused]] static inline constexpr U128 u128_add(U128 a, U128 b) noexcept {
    const uint64_t lo = a.lo + b.lo;
    const uint64_t carry = (lo < a.lo) ? 1ULL : 0ULL;
    return U128{ lo, a.hi + b.hi + carry };
}

[[maybe_unused]] static inline constexpr U128 u128_add_u64(U128 a, uint64_t b) noexcept {
    const uint64_t lo = a.lo + b;
    const uint64_t carry = (lo < a.lo) ? 1ULL : 0ULL;
    return U128{ lo, a.hi + carry };
}

[[maybe_unused]] static inline constexpr U128 u128_mul64(uint64_t a, uint64_t b) noexcept {
    const uint64_t a0 = a & 0xFFFFFFFFULL;
    const uint64_t a1 = a >> 32u;
    const uint64_t b0 = b & 0xFFFFFFFFULL;
    const uint64_t b1 = b >> 32u;
    const uint64_t p00 = a0 * b0;
    const uint64_t p01 = a0 * b1;
    const uint64_t p10 = a1 * b0;
    const uint64_t p11 = a1 * b1;
    const uint64_t mid = (p00 >> 32u) + (p01 & 0xFFFFFFFFULL) + (p10 & 0xFFFFFFFFULL);
    const uint64_t hi = p11 + (p01 >> 32u) + (p10 >> 32u) + (mid >> 32u);
    const uint64_t lo = (p00 & 0xFFFFFFFFULL) | (mid << 32u);
    return U128{ lo, hi };
}

[[maybe_unused]] static inline constexpr uint64_t u128_shr_to_u64(U128 a, uint32_t shift) noexcept {
    if (shift == 0u) {
        return a.lo;
    }
    if (shift < 64u) {
        return (a.lo >> shift) | (a.hi << (64u - shift));
    }
    if (shift < 128u) {
        return a.hi >> (shift - 64u);
    }
    return 0ULL;
}

[[maybe_unused]] static inline constexpr U128 u128_shr(U128 a, uint32_t shift) noexcept {
    if (shift == 0u) {
        return a;
    }
    if (shift < 64u) {
        return U128{ (a.lo >> shift) | (a.hi << (64u - shift)), a.hi >> shift };
    }
    if (shift < 128u) {
        return U128{ a.hi >> (shift - 64u), 0ULL };
    }
    return U128{ 0ULL, 0ULL };
}

[[maybe_unused]] static inline constexpr U128 u128_shl(U128 a, uint32_t shift) noexcept {
    if (shift == 0u) {
        return a;
    }
    if (shift < 64u) {
        return U128{ a.lo << shift, (a.hi << shift) | (a.lo >> (64u - shift)) };
    }
    if (shift < 128u) {
        return U128{ 0ULL, a.lo << (shift - 64u) };
    }
    return U128{ 0ULL, 0ULL };
}

[[maybe_unused]] static inline constexpr bool u128_ge(U128 a, U128 b) noexcept {
    return (a.hi > b.hi) || (a.hi == b.hi && a.lo >= b.lo);
}

[[maybe_unused]] static inline constexpr bool u128_gt(U128 a, U128 b) noexcept {
    return (a.hi > b.hi) || (a.hi == b.hi && a.lo > b.lo);
}


[[maybe_unused]] static inline constexpr U128 u128_sub(U128 a, U128 b) noexcept {
    const uint64_t borrow = (a.lo < b.lo) ? 1ULL : 0ULL;
    return U128{ a.lo - b.lo, a.hi - b.hi - borrow };
}

[[maybe_unused]] static inline constexpr bool u128_is_zero(U128 a) noexcept {
    return a.lo == 0ULL && a.hi == 0ULL;
}

[[maybe_unused]] static inline constexpr bool u128_eq(U128 a, U128 b) noexcept {
    return a.lo == b.lo && a.hi == b.hi;
}

[[maybe_unused]] static inline constexpr uint32_t u128_bit_length(U128 a) noexcept {
    if (a.hi != 0ULL) {
        return 128u - clz64(a.hi);
    }
    if (a.lo != 0ULL) {
        return 64u - clz64(a.lo);
    }
    return 0u;
}

[[maybe_unused]] static inline constexpr bool u128_low_bits_nonzero(U128 a, uint32_t bits) noexcept {
    if (bits == 0u) {
        return false;
    }
    if (bits < 64u) {
        return (a.lo & ((uint64_t{1} << bits) - 1ULL)) != 0ULL;
    }
    if (bits == 64u) {
        return a.lo != 0ULL;
    }
    if (bits < 128u) {
        return (a.lo != 0ULL) || ((a.hi & ((uint64_t{1} << (bits - 64u)) - 1ULL)) != 0ULL);
    }
    return !u128_is_zero(a);
}

/* Exact floor(num / den) for 128-bit unsigned integers (den != 0). */
[[maybe_unused]] static inline constexpr U128 u128_div(U128 num, U128 den) noexcept {
    if (u128_is_zero(den) || u128_gt(den, num)) {
        return U128{ 0ULL, 0ULL };
    }
    const uint32_t bn = u128_bit_length(num);
    const uint32_t bd = u128_bit_length(den);
    uint32_t shift = bn - bd;
    U128 d_sh = u128_shl(den, shift);
    U128 rem = num;
    U128 quot{ 0ULL, 0ULL };
    for (;;) {
        if (u128_ge(rem, d_sh)) {
            rem = u128_sub(rem, d_sh);
            if (shift < 64u) {
                quot.lo |= (uint64_t{1} << shift);
            } else {
                quot.hi |= (uint64_t{1} << (shift - 64u));
            }
        }
        if (shift == 0u) {
            break;
        }
        --shift;
        d_sh = u128_shr(d_sh, 1u);
    }
    return quot;
}

} // namespace bobcat

#endif // BOBCAT_CORE_CHECKED_HPP
