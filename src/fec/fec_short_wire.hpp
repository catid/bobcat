// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#ifndef BOBCAT_FEC_WIRE_SHORT_HPP
#define BOBCAT_FEC_WIRE_SHORT_HPP

#include <stddef.h>
#include <stdint.h>

#ifndef BOBCAT_WIRE_TU_NS
#define BOBCAT_WIRE_TU_NS wire_default
#endif

#if defined(__GNUC__) && !defined(__clang__) && (defined(__aarch64__) || defined(__AVX512F__))
#define BOBCAT_WIRE_SCALAR_FN __attribute__((optimize("no-tree-vectorize", "no-tree-slp-vectorize")))
#else
#define BOBCAT_WIRE_SCALAR_FN
#endif

namespace bobcat::fec::BOBCAT_WIRE_TU_NS {

inline constexpr uint32_t kMaxTotalBits = 65536u;
inline constexpr int kShortEbchMaxN = 96;
inline constexpr int kMaxBlockN = 96;
[[maybe_unused]] static constexpr bool params_valid(uint32_t n_bits, uint32_t k_bits) noexcept {
    return (n_bits >= 1u) && (n_bits <= kMaxTotalBits) &&
           (k_bits >= 1u) && (k_bits <= n_bits);
}

namespace formula {

[[maybe_unused]] static constexpr int min2(int a, int b) noexcept { return (a < b) ? a : b; }

[[maybe_unused]] static constexpr uint32_t gcd_u32(uint32_t a, uint32_t b) noexcept {
    while (b != 0u) {
        const uint32_t r = a % b;
        a = b;
        b = r;
    }
    return a;
}

[[maybe_unused]] static constexpr uint32_t stride_u32(uint32_t n) noexcept {
    if (n <= 1u) return 1u;
    uint32_t s = static_cast<uint32_t>((618034ULL * uint64_t(n)) / 1000000ULL) | 1u;
    if (s >= n) s = 1u;
    while (gcd_u32(s, n) != 1u) {
        s += 2u;
        if (s >= n) s = 1u;
    }
    return s;
}

static constexpr int stride(int n) noexcept {
    return (n <= 1) ? 1 : static_cast<int>(stride_u32(static_cast<uint32_t>(n)));
}

[[maybe_unused]] static constexpr unsigned bit_u64(const uint64_t *u, int i) noexcept {
    return static_cast<unsigned>((u[i >> 6] >> (i & 63)) & 1ULL);
}

static inline unsigned bit_bytes(const uint8_t *buf, uint32_t i) noexcept {
    return static_cast<unsigned>((buf[i >> 3u] >> (i & 7u)) & 1u);
}

static inline void set_bit_bytes(uint8_t *buf, uint32_t i, unsigned b) noexcept {
    const uint8_t m = static_cast<uint8_t>(1u << (i & 7u));
    if (b & 1u) buf[i >> 3u] |= m;
    else        buf[i >> 3u] &= static_cast<uint8_t>(~m);
}

// The caller removes zero before scanning. Keep the baseline x86
// instruction encoding independent of optional bit-manipulation extensions.
static constexpr int ctz64_wire(uint64_t x) noexcept {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    if (!__builtin_is_constant_evaluated()) {
        uint64_t bit;
        __asm__("bsf{q %1, %0| %0, %1}" : "=r"(bit) : "r"(x) : "cc");
        return static_cast<int>(bit);
    }
#endif
    return __builtin_ctzll(x);
}

[[maybe_unused]] static constexpr int msb64_wire(uint64_t x) noexcept {
    return 63 - __builtin_clzll(x);
}

} // namespace formula
} // namespace bobcat::fec::BOBCAT_WIRE_TU_NS

namespace bobcat::fec {
namespace short_wire = BOBCAT_WIRE_TU_NS;
} // namespace bobcat::fec

#endif // BOBCAT_FEC_WIRE_SHORT_HPP
