/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Native AES(0x11B) Cantor Subspace Tower & LCH-256 Tables
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Clean-room Cantor (1989) / Gao-Mateer (2010) / Lin-Chung-Han (2014) native-field
 * subspace polynomials over GF(2)[z]/(z^8 + z^4 + z^3 + z + 1) (0x11B).
 * Zero payload basis conversions, zero .init_array constructors, zero heap allocations.
 */

#ifndef BOBCAT_RS1B_CANTOR11B_HPP
#define BOBCAT_RS1B_CANTOR11B_HPP

#include <stddef.h>
#include <stdint.h>

namespace bobcat::rs1b {

struct alignas(64) Cantor11BTables {
    uint8_t omega[256];
    uint8_t inv_omega[256];
    uint8_t omega_pow8[256];
    uint8_t omega_pow16[256];
    uint8_t omega_pow32[256];

    uint8_t tw7[1];
    uint8_t tw6[2];
    uint8_t tw5[4];
    uint8_t tw4[8];
    uint8_t tw3[16];
    uint8_t tw2[32];
    uint8_t tw1[64];
    uint8_t tw0[128];
};

consteval uint8_t cantor11b_mul_ce(uint8_t a, uint8_t b) noexcept {
    uint8_t p = 0u;
    for (uint32_t i = 0u; i < 8u; ++i) {
        if ((b & 1u) != 0u) {
            p ^= a;
        }
        const uint8_t hi = static_cast<uint8_t>(a & 0x80u);
        a = static_cast<uint8_t>(a << 1u);
        if (hi != 0u) {
            a ^= 0x1Bu;
        }
        b = static_cast<uint8_t>(b >> 1u);
    }
    return p;
}

consteval uint8_t cantor11b_eval_s_ce(uint32_t k, uint8_t x) noexcept {
    uint8_t v = x;
    for (uint32_t i = 0u; i < k; ++i) {
        v = static_cast<uint8_t>(cantor11b_mul_ce(v, v) ^ v);
    }
    return v;
}

consteval Cantor11BTables build_cantor11b_tables() noexcept {
    constexpr uint8_t kV[8] = {
        0x01u, 0xBCu, 0x5Cu, 0x0Cu, 0xAEu, 0x5Au, 0x0Eu, 0x84u
    };
    Cantor11BTables t{};
    for (uint32_t u = 0u; u < 256u; ++u) {
        uint8_t x = 0u;
        for (uint32_t i = 0u; i < 8u; ++i) {
            if (((u >> i) & 1u) != 0u) {
                x ^= kV[i];
            }
        }
        t.omega[u] = x;
        t.inv_omega[x] = static_cast<uint8_t>(u);

        const uint8_t x2 = cantor11b_mul_ce(x, x);
        const uint8_t x4 = cantor11b_mul_ce(x2, x2);
        const uint8_t x8 = cantor11b_mul_ce(x4, x4);
        const uint8_t x16 = cantor11b_mul_ce(x8, x8);
        const uint8_t x32 = cantor11b_mul_ce(x16, x16);
        t.omega_pow8[u] = x8;
        t.omega_pow16[u] = x16;
        t.omega_pow32[u] = x32;
    }

    t.tw7[0] = cantor11b_eval_s_ce(7u, t.omega[0]);
    for (uint32_t b = 0u; b < 2u; ++b) {
        t.tw6[b] = cantor11b_eval_s_ce(6u, t.omega[b << 7u]);
    }
    for (uint32_t b = 0u; b < 4u; ++b) {
        t.tw5[b] = cantor11b_eval_s_ce(5u, t.omega[b << 6u]);
    }
    for (uint32_t b = 0u; b < 8u; ++b) {
        t.tw4[b] = cantor11b_eval_s_ce(4u, t.omega[b << 5u]);
    }
    for (uint32_t b = 0u; b < 16u; ++b) {
        t.tw3[b] = cantor11b_eval_s_ce(3u, t.omega[b << 4u]);
    }
    for (uint32_t b = 0u; b < 32u; ++b) {
        t.tw2[b] = cantor11b_eval_s_ce(2u, t.omega[b << 3u]);
    }
    for (uint32_t b = 0u; b < 64u; ++b) {
        t.tw1[b] = cantor11b_eval_s_ce(1u, t.omega[b << 2u]);
    }
    for (uint32_t b = 0u; b < 128u; ++b) {
        t.tw0[b] = cantor11b_eval_s_ce(0u, t.omega[b << 1u]);
    }
    return t;
}

alignas(64) [[maybe_unused]] static constexpr Cantor11BTables kCantor11B = build_cantor11b_tables();

static_assert(kCantor11B.omega[0] == 0x00u && kCantor11B.omega[1] == 0x01u);
static_assert(kCantor11B.inv_omega[kCantor11B.omega[217]] == 217u);
static_assert((cantor11b_mul_ce(0x84u, 0x84u) ^ 0x84u) == 0x0Eu);

} // namespace bobcat::rs1b

#endif // BOBCAT_RS1B_CANTOR11B_HPP
