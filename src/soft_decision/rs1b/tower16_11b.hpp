/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Consteval GF(16)^2 composite-field tower inversion & Karatsuba SIMD arithmetic
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_RS1B_TOWER16_11B_HPP
#define BOBCAT_RS1B_TOWER16_11B_HPP

#include <stdint.h>

namespace bobcat::rs1b {

// Composite tower over K = F_2[t]/(t^4 + t + 1), F = K[u]/(u^2 + u + t^3) (beta = t^3 = 8),
// isomorphic to AES GF(2^8) = F_2[x]/(x^8 + x^4 + x^3 + x + 1) (0x11B).
struct alignas(64) Tower16Tables11B {
    alignas(16) uint8_t to_lo16[16];
    alignas(16) uint8_t to_hi16[16];
    alignas(16) uint8_t log16[16];
    alignas(16) uint8_t exp16[16];
    alignas(16) uint8_t beta_sq16[16];
    alignas(16) uint8_t log_inv16[16];
    alignas(16) uint8_t tinv_exp_lo[16];
    alignas(16) uint8_t tinv_exp_hi[16];
    alignas(16) uint8_t tinv_mul_p0[16];
    alignas(16) uint8_t tinv_mul_p1[16];
    alignas(16) uint8_t tinv_mul_p01[16];
};

consteval uint8_t ce_gf16_mul_13(uint8_t a, uint8_t b) noexcept {
    uint32_t x = a & 0xFu;
    uint32_t y = b & 0xFu;
    uint32_t r = 0u;
    for (uint32_t i = 0u; i < 4u; ++i) {
        if ((y & 1u) != 0u) {
            r ^= x;
        }
        y >>= 1u;
        x <<= 1u;
        if ((x & 0x10u) != 0u) {
            x ^= 0x13u;
        }
    }
    return static_cast<uint8_t>(r & 0xFu);
}

consteval uint8_t ce_lin_map8(const uint8_t cols[8], uint8_t x) noexcept {
    uint8_t y = 0u;
    for (uint32_t b = 0u; b < 8u; ++b) {
        if (((x >> b) & 1u) != 0u) {
            y ^= cols[b];
        }
    }
    return y;
}

consteval Tower16Tables11B build_tower16_11b() noexcept {
    Tower16Tables11B t{};
    constexpr uint8_t kToCols[8]   = {0x01u, 0x20u, 0x46u, 0x4Cu, 0x3Cu, 0xD5u, 0x34u, 0xE5u};
    constexpr uint8_t kFromCols[8] = {0x01u, 0x5Cu, 0xE0u, 0x50u, 0xA2u, 0x02u, 0xB8u, 0xDBu};

    uint8_t from_lo16[16] = {};
    uint8_t from_hi16[16] = {};
    for (uint32_t i = 0u; i < 16u; ++i) {
        t.to_lo16[i] = ce_lin_map8(kToCols, static_cast<uint8_t>(i));
        t.to_hi16[i] = ce_lin_map8(kToCols, static_cast<uint8_t>(i << 4u));
        from_lo16[i] = ce_lin_map8(kFromCols, static_cast<uint8_t>(i));
        from_hi16[i] = ce_lin_map8(kFromCols, static_cast<uint8_t>(i << 4u));
        t.log16[i] = 0xFFu;
        t.log_inv16[i] = 0xFFu;
    }

    uint8_t cur = 1u;
    for (uint32_t k = 0u; k < 15u; ++k) {
        t.exp16[k] = cur;
        t.log16[cur] = static_cast<uint8_t>(k);
        cur = ce_gf16_mul_13(cur, 2u);
    }
    t.exp16[15] = 1u;

    constexpr uint8_t kBeta = 8u; // t^3
    for (uint32_t a = 0u; a < 16u; ++a) {
        t.beta_sq16[a] = ce_gf16_mul_13(kBeta, ce_gf16_mul_13(static_cast<uint8_t>(a), static_cast<uint8_t>(a)));
        if (a > 0u) {
            t.log_inv16[a] = static_cast<uint8_t>((15u - static_cast<uint32_t>(t.log16[a])) % 15u);
        }
    }

    for (uint32_t k = 0u; k < 15u; ++k) {
        const uint8_t e = t.exp16[k];
        const uint8_t be = ce_gf16_mul_13(kBeta, e);
        t.tinv_exp_lo[k]  = from_lo16[e];
        t.tinv_exp_hi[k]  = from_hi16[e];
        t.tinv_mul_p0[k]  = static_cast<uint8_t>(from_lo16[e] ^ from_hi16[e]);
        t.tinv_mul_p1[k]  = from_lo16[be];
        t.tinv_mul_p01[k] = from_hi16[e];
    }
    t.tinv_exp_lo[15]  = 0u;
    t.tinv_exp_hi[15]  = 0u;
    t.tinv_mul_p0[15]  = 0u;
    t.tinv_mul_p1[15]  = 0u;
    t.tinv_mul_p01[15] = 0u;
    return t;
}

alignas(64) inline constexpr Tower16Tables11B kTower16_11B = build_tower16_11b();

template <typename Backend>
struct TowerMulPrep {
    typename Backend::Vec l0;
    typename Backend::Vec l1;
    typename Backend::Vec l01;
};

template <typename Backend>
__attribute__((always_inline)) static inline typename Backend::Vec tower_mod15_idx(
    typename Backend::Vec s, typename Backend::Vec c15) noexcept {
    return Backend::min_u8(s, Backend::sub_u8(s, c15));
}

template <typename Backend>
__attribute__((always_inline)) static inline typename Backend::Vec tower_inv_aes(
    typename Backend::Vec x) noexcept {
    using Vec = typename Backend::Vec;
    const Vec m0f = Backend::set1(0x0Fu);
    const Vec c15 = Backend::set1(15u);

    const Vec lo = Backend::bit_and(x, m0f);
    const Vec hi = Backend::srli4_nib(x, m0f);
    const Vec z = Backend::bit_xor(
        Backend::shuf16(kTower16_11B.to_lo16, lo),
        Backend::shuf16(kTower16_11B.to_hi16, hi));

    const Vec x0 = Backend::bit_and(z, m0f);
    const Vec x1 = Backend::srli4_nib(z, m0f);
    const Vec x01 = Backend::bit_xor(x0, x1);

    const Vec lx0  = Backend::shuf16(kTower16_11B.log16, x0);
    const Vec lx1  = Backend::shuf16(kTower16_11B.log16, x1);
    const Vec lx01 = Backend::shuf16(kTower16_11B.log16, x01);

    const Vec r_p0 = tower_mod15_idx<Backend>(Backend::adds_u8(lx0, lx01), c15);
    const Vec p0 = Backend::shuf16(kTower16_11B.exp16, r_p0);
    const Vec delta = Backend::bit_xor(p0, Backend::shuf16(kTower16_11B.beta_sq16, x1));
    const Vec linvd = Backend::shuf16(kTower16_11B.log_inv16, delta);

    const Vec r0 = tower_mod15_idx<Backend>(Backend::adds_u8(lx01, linvd), c15);
    const Vec r1 = tower_mod15_idx<Backend>(Backend::adds_u8(lx1, linvd), c15);
    return Backend::bit_xor(
        Backend::shuf16(kTower16_11B.tinv_exp_lo, r0),
        Backend::shuf16(kTower16_11B.tinv_exp_hi, r1));
}

template <typename Backend>
__attribute__((always_inline)) static inline TowerMulPrep<Backend> tower_prep_mul(
    typename Backend::Vec b) noexcept {
    using Vec = typename Backend::Vec;
    const Vec m0f = Backend::set1(0x0Fu);
    const Vec blo = Backend::bit_and(b, m0f);
    const Vec bhi = Backend::srli4_nib(b, m0f);
    const Vec zb = Backend::bit_xor(
        Backend::shuf16(kTower16_11B.to_lo16, blo),
        Backend::shuf16(kTower16_11B.to_hi16, bhi));
    const Vec b0 = Backend::bit_and(zb, m0f);
    const Vec b1 = Backend::srli4_nib(zb, m0f);
    const Vec b01 = Backend::bit_xor(b0, b1);
    return TowerMulPrep<Backend>{
        Backend::shuf16(kTower16_11B.log16, b0),
        Backend::shuf16(kTower16_11B.log16, b1),
        Backend::shuf16(kTower16_11B.log16, b01)
    };
}

template <typename Backend>
__attribute__((always_inline)) static inline typename Backend::Vec tower_mul_prepped(
    typename Backend::Vec a,
    const TowerMulPrep<Backend> &pb) noexcept {
    using Vec = typename Backend::Vec;
    const Vec m0f = Backend::set1(0x0Fu);
    const Vec c15 = Backend::set1(15u);
    const Vec alo = Backend::bit_and(a, m0f);
    const Vec ahi = Backend::srli4_nib(a, m0f);
    const Vec za = Backend::bit_xor(
        Backend::shuf16(kTower16_11B.to_lo16, alo),
        Backend::shuf16(kTower16_11B.to_hi16, ahi));
    const Vec a0 = Backend::bit_and(za, m0f);
    const Vec a1 = Backend::srli4_nib(za, m0f);
    const Vec a01 = Backend::bit_xor(a0, a1);

    const Vec la0  = Backend::shuf16(kTower16_11B.log16, a0);
    const Vec la1  = Backend::shuf16(kTower16_11B.log16, a1);
    const Vec la01 = Backend::shuf16(kTower16_11B.log16, a01);

    const Vec r0  = tower_mod15_idx<Backend>(Backend::adds_u8(la0, pb.l0), c15);
    const Vec r1  = tower_mod15_idx<Backend>(Backend::adds_u8(la1, pb.l1), c15);
    const Vec r01 = tower_mod15_idx<Backend>(Backend::adds_u8(la01, pb.l01), c15);

    return Backend::bit_xor(
        Backend::shuf16(kTower16_11B.tinv_mul_p0, r0),
        Backend::bit_xor(
            Backend::shuf16(kTower16_11B.tinv_mul_p1, r1),
            Backend::shuf16(kTower16_11B.tinv_mul_p01, r01)));
}

template <typename Backend>
__attribute__((always_inline)) static inline typename Backend::Vec tower_mul_var(
    typename Backend::Vec a,
    typename Backend::Vec b) noexcept {
    return tower_mul_prepped<Backend>(a, tower_prep_mul<Backend>(b));
}

} // namespace bobcat::rs1b

#endif // BOBCAT_RS1B_TOWER16_11B_HPP
