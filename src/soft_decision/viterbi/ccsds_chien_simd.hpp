/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Gated GF(2^8)/0x187 Closed-Form deg <= 4 & SIMD Chien Helpers
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Included strictly inside isolated SIMD kernel TUs (never in scalar baseline TUs, 0 B scalar bloat).
 */

#ifndef BOBCAT_VITERBI_CCSDS_CHIEN_SIMD_HPP
#define BOBCAT_VITERBI_CCSDS_CHIEN_SIMD_HPP

#include <stdint.h>
#include "core/checked.hpp"

namespace bobcat::viterbi::ccsds_simd {

static consteval uint8_t ce_gf187_mul(uint8_t a, uint8_t b) noexcept {
    uint8_t p = 0u;
    for (uint32_t i = 0u; i < 8u; ++i) {
        if ((b & 1u) != 0u) {
            p = static_cast<uint8_t>(p ^ a);
        }
        const bool hi = (a & 0x80u) != 0u;
        a = static_cast<uint8_t>(a << 1u);
        if (hi) {
            a = static_cast<uint8_t>(a ^ 0x87u);
        }
        b >>= 1u;
    }
    return p;
}

struct alignas(64) CcsdsSmall187 {
    uint8_t exp_tbl[512];
    uint8_t log_tbl[256];
    uint8_t inv_tbl[256];
    uint8_t loc_to_pos[256];
    uint8_t quad_root[256];
    uint8_t cbrt1_root[256];
};

static consteval CcsdsSmall187 build_small_187() noexcept {
    CcsdsSmall187 t{};
    uint8_t cur = 1u;
    for (uint32_t i = 0u; i < 512u; ++i) {
        t.exp_tbl[i] = cur;
        cur = ce_gf187_mul(cur, 0x02u);
    }
    t.log_tbl[0] = 0u;
    for (uint32_t i = 0u; i < 255u; ++i) {
        t.log_tbl[t.exp_tbl[i]] = static_cast<uint8_t>(i);
    }
    t.inv_tbl[0] = 0u;
    t.inv_tbl[1] = 1u;
    for (uint32_t x = 2u; x < 256u; ++x) {
        t.inv_tbl[x] = t.exp_tbl[255u - static_cast<uint32_t>(t.log_tbl[x])];
    }
    for (uint32_t v = 0u; v < 256u; ++v) {
        t.loc_to_pos[v] = 0xFFu;
        t.quad_root[v] = 0xFFu;
        t.cbrt1_root[v] = 0xFFu;
    }
    for (uint32_t j = 0u; j < 255u; ++j) {
        const uint32_t x_log = (11u * (254u - j)) % 255u;
        t.loc_to_pos[t.exp_tbl[x_log]] = static_cast<uint8_t>(j);
    }
    uint8_t cbrt_cnt[256]{};
    uint8_t cbrt_first[256]{};
    for (uint32_t y = 0u; y < 256u; ++y) {
        const uint8_t yb = static_cast<uint8_t>(y);
        const uint8_t sq = ce_gf187_mul(yb, yb);
        if ((y & 1u) == 0u) {
            t.quad_root[sq ^ yb] = yb;
        }
        const uint8_t rhs = ce_gf187_mul(static_cast<uint8_t>(sq ^ 1u), yb);
        if (cbrt_cnt[rhs] == 0u) {
            cbrt_first[rhs] = yb;
        }
        ++cbrt_cnt[rhs];
    }
    for (uint32_t rhs = 1u; rhs < 256u; ++rhs) {
        if (cbrt_cnt[rhs] == 3u) {
            t.cbrt1_root[rhs] = cbrt_first[rhs];
        }
    }
    return t;
}

[[maybe_unused]] static constexpr CcsdsSmall187 kSmall187 = build_small_187();

static inline __attribute__((always_inline)) constexpr uint8_t gf187_mul_small(uint8_t a, uint8_t b) noexcept {
    if (a == 0u || b == 0u) {
        return 0u;
    }
    return kSmall187.exp_tbl[static_cast<uint32_t>(kSmall187.log_tbl[a]) +
                             static_cast<uint32_t>(kSmall187.log_tbl[b])];
}

static inline __attribute__((always_inline)) constexpr uint8_t gf187_sqrt_small(uint8_t p) noexcept {
    if (p == 0u) {
        return 0u;
    }
    const uint32_t lp = kSmall187.log_tbl[p];
    return kSmall187.exp_tbl[((lp & 1u) != 0u) ? ((lp + 255u) >> 1u) : (lp >> 1u)];
}

static inline __attribute__((always_inline)) constexpr bool solve_quad_187(uint8_t b, uint8_t c, uint8_t *out) noexcept {
    if (b == 0u || c == 0u) {
        return false;
    }
    const uint8_t bi = kSmall187.inv_tbl[b];
    const uint8_t u = kSmall187.quad_root[gf187_mul_small(c, gf187_mul_small(bi, bi))];
    if (u == 0xFFu) {
        return false;
    }
    out[0] = gf187_mul_small(b, u);
    out[1] = static_cast<uint8_t>(out[0] ^ b);
    return out[0] != 0u && out[1] != 0u && out[0] != out[1];
}

static inline __attribute__((always_inline)) constexpr bool solve_cubic_187(uint8_t a, uint8_t b, uint8_t c, uint8_t *out) noexcept {
    if (c == 0u) {
        return false;
    }
    const uint8_t p = static_cast<uint8_t>(b ^ gf187_mul_small(a, a));
    const uint8_t q = static_cast<uint8_t>(c ^ gf187_mul_small(a, b));
    if (q == 0u) {
        return false;
    }
    if (p == 0u) {
        const uint32_t lq = kSmall187.log_tbl[q];
        if ((lq % 3u) != 0u) {
            return false;
        }
        const uint32_t e = lq / 3u;
        out[0] = static_cast<uint8_t>(a ^ kSmall187.exp_tbl[e]);
        out[1] = static_cast<uint8_t>(a ^ kSmall187.exp_tbl[e + 85u]);
        out[2] = static_cast<uint8_t>(a ^ kSmall187.exp_tbl[e + 170u]);
    } else {
        const uint8_t v = gf187_sqrt_small(p);
        const uint8_t rhs = gf187_mul_small(q, kSmall187.inv_tbl[gf187_mul_small(p, v)]);
        const uint8_t u0 = kSmall187.cbrt1_root[rhs];
        if (u0 == 0xFFu) {
            return false;
        }
        const uint8_t iu = kSmall187.inv_tbl[u0];
        const uint8_t w = kSmall187.quad_root[static_cast<uint8_t>(1u ^ gf187_mul_small(iu, iu))];
        if (w == 0xFFu) {
            return false;
        }
        const uint8_t u1 = gf187_mul_small(u0, w);
        const uint8_t u2 = static_cast<uint8_t>(u1 ^ u0);
        out[0] = static_cast<uint8_t>(a ^ gf187_mul_small(v, u0));
        out[1] = static_cast<uint8_t>(a ^ gf187_mul_small(v, u1));
        out[2] = static_cast<uint8_t>(a ^ gf187_mul_small(v, u2));
    }
    return out[0] != 0u && out[1] != 0u && out[2] != 0u &&
           out[0] != out[1] && out[0] != out[2] && out[1] != out[2];
}

static inline __attribute__((always_inline)) constexpr bool solve_quartic_187(
    uint8_t a, uint8_t b, uint8_t c, uint8_t e, uint8_t *out) noexcept {
    if (e == 0u) {
        return false;
    }
    const uint8_t rc1 = gf187_mul_small(a, c);
    const uint8_t rc0 = static_cast<uint8_t>(gf187_mul_small(gf187_mul_small(a, a), e) ^ gf187_mul_small(c, c));
    uint8_t gam = 0u;
    if (rc0 == 0u) {
        if (b == 0u) {
            return false;
        }
        if (rc1 == 0u) {
            gam = b;
        } else {
            uint8_t g2[2];
            if (!solve_quad_187(b, rc1, g2)) {
                return false;
            }
            gam = g2[0];
        }
    } else {
        uint8_t g3[3];
        if (!solve_cubic_187(b, rc1, rc0, g3)) {
            return false;
        }
        gam = g3[0];
    }
    if (gam == 0u) {
        return false;
    }
    uint8_t u12[2];
    if (!solve_quad_187(gam, e, u12)) {
        return false;
    }
    const uint8_t s1 = gf187_mul_small(
        static_cast<uint8_t>(c ^ gf187_mul_small(a, u12[0])), kSmall187.inv_tbl[gam]);
    const uint8_t s2 = static_cast<uint8_t>(s1 ^ a);
    if (s1 == 0u || s2 == 0u || gf187_mul_small(s1, s2) != static_cast<uint8_t>(b ^ gam)) {
        return false;
    }
    if (!solve_quad_187(s1, u12[0], out) || !solve_quad_187(s2, u12[1], out + 2)) {
        return false;
    }
    return out[0] != out[2] && out[0] != out[3] && out[1] != out[2] && out[1] != out[3];
}

static consteval bool verify_small_187() noexcept {
    for (uint32_t rhs = 1u; rhs < 256u; ++rhs) {
        const uint8_t u0 = kSmall187.cbrt1_root[rhs];
        if (u0 == 0xFFu) {
            continue;
        }
        uint8_t r[3]{};
        if (!solve_cubic_187(0u, 1u, static_cast<uint8_t>(rhs), r)) {
            return false;
        }
        for (uint32_t k = 0u; k < 3u; ++k) {
            const uint8_t v = r[k];
            if ((ce_gf187_mul(ce_gf187_mul(v, v), v) ^ v) != rhs) {
                return false;
            }
        }
    }
    return true;
}
static_assert(verify_small_187(), "GF(2^8)/0x187 closed-form cubic table must recover all 3 roots");

[[maybe_unused]] static inline __attribute__((always_inline)) void ccsds_solve_deg234(
    const uint8_t *lambda,
    uint32_t tot_deg,
    const uint8_t *is_erased_255,
    uint8_t *root_pos,
    uint32_t &root_cnt,
    uint32_t &eras_found) noexcept {
    root_cnt = 0u;
    eras_found = 0u;
    uint8_t x_roots[4]{};
    bool ok = false;
    if (tot_deg == 2u) {
        ok = solve_quad_187(lambda[1], lambda[2], x_roots);
    } else if (tot_deg == 3u) {
        ok = solve_cubic_187(lambda[1], lambda[2], lambda[3], x_roots);
    } else if (tot_deg == 4u) {
        ok = solve_quartic_187(lambda[1], lambda[2], lambda[3], lambda[4], x_roots);
    }
    if (!ok) {
        return;
    }
    uint8_t pos[4];
    for (uint32_t i = 0u; i < tot_deg; ++i) {
        const uint8_t p = kSmall187.loc_to_pos[x_roots[i]];
        if (p >= 255u) {
            return;
        }
        pos[i] = p;
    }
    // Sort ascending so err0_pos matches wire-index Chien order identically.
    for (uint32_t i = 1u; i < tot_deg; ++i) {
        const uint8_t cur = pos[i];
        uint32_t j = i;
        while (j > 0u && pos[j - 1u] > cur) {
            pos[j] = pos[j - 1u];
            --j;
        }
        pos[j] = cur;
    }
    uint32_t ef = 0u;
    for (uint32_t i = 0u; i < tot_deg; ++i) {
        root_pos[i] = pos[i];
        ef += static_cast<uint32_t>(is_erased_255[pos[i]] != 0u);
    }
    root_cnt = tot_deg;
    eras_found = ef;
}

// Compact 8 KiB evaluation basis (0 B static lo/hi tables; lo/hi expanded on stack for active tot_deg).
struct alignas(64) CcsdsPow187 {
    uint8_t pow[32][256];
};

static consteval CcsdsPow187 build_pow_187() noexcept {
    CcsdsPow187 t{};
    uint8_t exp_tbl[512]{};
    uint8_t cur = 1u;
    for (uint32_t i = 0u; i < 512u; ++i) {
        exp_tbl[i] = cur;
        cur = ce_gf187_mul(cur, 0x02u);
    }
    for (uint32_t j = 0u; j < 255u; ++j) {
        const uint32_t x_log = (11u * (254u - j)) % 255u;
        const uint8_t x_inv = exp_tbl[(255u - x_log) % 255u];
        uint8_t v = 1u;
        for (uint32_t i = 0u; i < 32u; ++i) {
            v = ce_gf187_mul(v, x_inv);
            t.pow[i][j] = v;
        }
    }
    return t;
}

[[maybe_unused]] static constexpr CcsdsPow187 kPow187 = build_pow_187();

[[maybe_unused]] static inline __attribute__((always_inline)) void build_nibble_lut_0x187(
    uint8_t c, uint8_t lo[16], uint8_t hi[16]) noexcept {
#if defined(__GNUC__) && !defined(__clang__)
    __asm__("" : "+r"(c));
#endif
    auto xtime = [](uint8_t v) noexcept -> uint8_t {
        return static_cast<uint8_t>((v << 1u) ^ (((v & 0x80u) != 0u) ? 0x87u : 0u));
    };
    const uint8_t c1 = c;
    const uint8_t c2 = xtime(c1);
    const uint8_t c4 = xtime(c2);
    const uint8_t c8 = xtime(c4);
    lo[0] = 0u;
    lo[1] = c1;
    lo[2] = c2;
    lo[3] = static_cast<uint8_t>(c1 ^ c2);
    lo[4] = c4;
    lo[5] = static_cast<uint8_t>(c4 ^ c1);
    lo[6] = static_cast<uint8_t>(c4 ^ c2);
    lo[7] = static_cast<uint8_t>(c4 ^ c2 ^ c1);
    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t i = 0u; i < 8u; ++i) {
        lo[8u + i] = static_cast<uint8_t>(lo[i] ^ c8);
    }

    const uint8_t h1 = xtime(c8);
    const uint8_t h2 = xtime(h1);
    const uint8_t h4 = xtime(h2);
    const uint8_t h8 = xtime(h4);
    hi[0] = 0u;
    hi[1] = h1;
    hi[2] = h2;
    hi[3] = static_cast<uint8_t>(h1 ^ h2);
    hi[4] = h4;
    hi[5] = static_cast<uint8_t>(h4 ^ h1);
    hi[6] = static_cast<uint8_t>(h4 ^ h2);
    hi[7] = static_cast<uint8_t>(h4 ^ h2 ^ h1);
    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t i = 0u; i < 8u; ++i) {
        hi[8u + i] = static_cast<uint8_t>(hi[i] ^ h8);
    }
}

} // namespace bobcat::viterbi::ccsds_simd

#endif // BOBCAT_VITERBI_CCSDS_CHIEN_SIMD_HPP
