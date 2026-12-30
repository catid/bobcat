/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Opt-in BOBCAT_OSD_EBCH128_D22_OPTIN regression & conservatism suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            abort(); \
        } \
    } while (0)

namespace {

static constexpr uint64_t kFloorsQ64[256] = {
#include "generated/ebch_d22_powers.inc"
};

static inline uint64_t factor_q64(uint32_t cost) noexcept {
    const uint32_t k_int = cost >> 8u;
    const uint32_t j_rem = cost & 255u;
    if (k_int >= 64u) {
        return 1ULL;
    }
    if (j_rem == 0u) {
        return (k_int == 0u) ? 0ULL : (uint64_t{1} << (64u - k_int));
    }
    return (kFloorsQ64[j_rem] >> k_int) + 1ULL;
}

struct RefU128 {
    uint64_t lo;
    uint64_t hi;
};

static inline RefU128 ref_mul64(uint64_t a, uint64_t b) noexcept {
#if defined(__SIZEOF_INT128__)
    const __uint128_t p = static_cast<__uint128_t>(a) * static_cast<__uint128_t>(b);
    return { static_cast<uint64_t>(p), static_cast<uint64_t>(p >> 64u) };
#else
    const uint64_t a_lo = a & 0xFFFFFFFFULL;
    const uint64_t a_hi = a >> 32u;
    const uint64_t b_lo = b & 0xFFFFFFFFULL;
    const uint64_t b_hi = b >> 32u;
    const uint64_t p0 = a_lo * b_lo;
    const uint64_t p1 = a_lo * b_hi;
    const uint64_t p2 = a_hi * b_lo;
    const uint64_t p3 = a_hi * b_hi;
    const uint64_t mid = (p0 >> 32u) + (p1 & 0xFFFFFFFFULL) + (p2 & 0xFFFFFFFFULL);
    const uint64_t lo = (p0 & 0xFFFFFFFFULL) | (mid << 32u);
    const uint64_t hi = p3 + (p1 >> 32u) + (p2 >> 32u) + (mid >> 32u);
    return { lo, hi };
#endif
}

static inline void ref_u128_add_u64(RefU128 *acc, uint64_t v) noexcept {
    const uint64_t old = acc->lo;
    acc->lo += v;
    if (acc->lo < old) {
        acc->hi += 1ULL;
    }
}

static inline uint64_t ref_u128_shr_to_u64(RefU128 x, uint32_t shr) noexcept {
    if (shr == 0u) return x.lo;
    if (shr < 64u) return (x.lo >> shr) | (x.hi << (64u - shr));
    if (shr == 64u) return x.hi;
    return x.hi >> (shr - 64u);
}

static inline bool ref_u128_low_bits_nonzero(RefU128 x, uint32_t bits) noexcept {
    if (bits == 0u) return false;
    if (bits < 64u) return (x.lo & ((uint64_t{1} << bits) - 1ULL)) != 0ULL;
    if (bits == 64u) return x.lo != 0ULL;
    return x.lo != 0ULL || (x.hi & ((uint64_t{1} << (bits - 64u)) - 1ULL)) != 0ULL;
}

static inline uint64_t upmul_q64(uint64_t x, uint64_t factor) noexcept {
    if (factor == 0ULL) {
        return x;
    }
    const RefU128 y = ref_mul64(x, factor);
    return y.hi + (y.lo != 0ULL ? 1ULL : 0ULL);
}

static int64_t ceil_log2_u128_q16_ref(RefU128 x) noexcept {
    if (x.hi == 0ULL && x.lo <= 1ULL) {
        return 0;
    }
    uint32_t msb = 0u;
    if (x.hi != 0ULL) {
        msb = 64u;
        uint64_t t = x.hi >> 1u;
        while (t != 0ULL) {
            t >>= 1u;
            ++msb;
        }
    } else {
        uint64_t t = x.lo >> 1u;
        while (t != 0ULL) {
            t >>= 1u;
            ++msb;
        }
    }
    const bool is_pow2 = (msb < 64u)
        ? (x.hi == 0ULL && x.lo == (uint64_t{1} << msb))
        : (x.lo == 0ULL && x.hi == (uint64_t{1} << (msb - 64u)));
    if (is_pow2) {
        return static_cast<int64_t>(msb) * int64_t{65536};
    }
    uint64_t m_q60 = 0ULL;
    if (msb > 60u) {
        const uint32_t shr = msb - 60u;
        m_q60 = ref_u128_shr_to_u64(x, shr) + (ref_u128_low_bits_nonzero(x, shr) ? 1ULL : 0ULL);
        if (m_q60 >= (uint64_t{1} << 61u)) {
            return static_cast<int64_t>(msb + 1u) * int64_t{65536};
        }
    } else {
        m_q60 = x.lo << (60u - msb);
    }
    uint32_t frac_q16 = 0u;
    uint64_t cur = m_q60;
    bool exact_one = (cur == (uint64_t{1} << 60u));
    for (uint32_t bit = 0u; bit < 16u; ++bit) {
        frac_q16 <<= 1u;
        const RefU128 sq = ref_mul64(cur, cur);
        uint64_t sq_ceil = ref_u128_shr_to_u64(sq, 60u) + (ref_u128_low_bits_nonzero(sq, 60u) ? 1ULL : 0ULL);
        if (sq_ceil >= (uint64_t{1} << 61u)) {
            frac_q16 |= 1u;
            cur = (sq_ceil + 1ULL) >> 1u;
        } else {
            cur = sq_ceil;
        }
        if (cur != (uint64_t{1} << 60u)) {
            exact_one = false;
        }
    }
    int64_t out = static_cast<int64_t>(msb) * int64_t{65536} + static_cast<int64_t>(frac_q16);
    if (!exact_one) {
        out += 1;
    }
    return out;
}

static uint64_t splitmix64(uint64_t *state) noexcept {
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31u);
}

static double rand_uniform01(uint64_t *state) noexcept {
    const uint64_t u = (splitmix64(state) >> 11u) | 1ULL;
    return static_cast<double>(u) * (1.0 / 9007199254740992.0);
}

static double rand_normal(uint64_t *state) noexcept {
    const double u1 = rand_uniform01(state);
    const double u2 = rand_uniform01(state);
    return sqrt(-2.0 * log(u1)) * cos(6.28318530717958647692 * u2);
}

static void sort_u16(uint16_t *arr, uint32_t count) noexcept {
    for (uint32_t i = 1u; i < count; ++i) {
        const uint16_t v = arr[i];
        uint32_t j = i;
        while (j > 0u && arr[j - 1u] > v) {
            arr[j] = arr[j - 1u];
            --j;
        }
        arr[j] = v;
    }
}

// Exhaustive 2^7 = 128-codeword conservatism test on eBCH[16, 7, 6] (d_min = 6)

// Wave-6 QR_CheapByte_PurePivot_And_Erasures:
// 1. Exhaustive 2^16 = 65,536-codeword RS(6, 2) over GF(2^8) (0x11D, n = 48 bits, k = 16 bits, d_byte = 5 bytes)
//    with 2 complete pure-pivot wire bytes (all 16 pivot bits occupying bytes B_0 and B_3 so B_j \ P == empty)
//    plus >= 8 zero-LLR erasures (forcing both Q60 and Q16 erasure-overflow DP paths): verifies 0 under-bounds
//    against exact brute-force sum_{c in C \ Visited} 2^{-k} * 2^{-dis(c)/256}.
// 2. Live E2E BOBCAT_OSD_QR1H (d_byte = 18) and BOBCAT_OSD_QR2H (d_byte = 29) tests with forced pure-pivot
//    wire bytes + 8..14 zero-LLR erasures across AUTO and SCALAR ISAs (0 false accepts, 0 overflows, bit-exact).
static void test_qr_cheap_byte_pure_pivot_and_erasures() {
    uint8_t exp_t[512]{}, log_t[256]{};
    uint32_t x = 1u;
    for (uint32_t i = 0u; i < 255u; ++i) {
        exp_t[i] = static_cast<uint8_t>(x);
        log_t[x] = static_cast<uint8_t>(i);
        x <<= 1u;
        if ((x & 0x100u) != 0u) x ^= 0x11Du;
    }
    for (uint32_t i = 255u; i < 512u; ++i) exp_t[i] = exp_t[i - 255u];
    auto gf_mul = [&](uint8_t a, uint8_t b) -> uint8_t {
        return (a == 0u || b == 0u) ? 0u : exp_t[static_cast<uint32_t>(log_t[a]) + static_cast<uint32_t>(log_t[b])];
    };

    uint8_t poly[5] = { 1u, 0u, 0u, 0u, 0u };
    for (uint32_t i = 0u; i < 4u; ++i) {
        const uint8_t r = exp_t[i];
        for (uint32_t d = i + 1u; d >= 1u; --d) poly[d] = static_cast<uint8_t>(poly[d - 1u] ^ gf_mul(poly[d], r));
        poly[0] = gf_mul(poly[0], r);
    }
    uint8_t gen_desc[4] = { poly[3], poly[2], poly[1], poly[0] };

    uint64_t g_rows[16]{};
    for (uint32_t bit = 0u; bit < 16u; ++bit) {
        uint8_t cw[6]{};
        cw[bit >> 3u] = static_cast<uint8_t>(1u << (7u - (bit & 7u)));
        uint8_t rem[4]{};
        for (uint32_t s = 0u; s < 2u; ++s) {
            const uint8_t fb = static_cast<uint8_t>(cw[s] ^ rem[0]);
            rem[0] = static_cast<uint8_t>(rem[1] ^ gf_mul(gen_desc[0], fb));
            rem[1] = static_cast<uint8_t>(rem[2] ^ gf_mul(gen_desc[1], fb));
            rem[2] = static_cast<uint8_t>(rem[3] ^ gf_mul(gen_desc[2], fb));
            rem[3] = gf_mul(gen_desc[3], fb);
        }
        for (uint32_t j = 0u; j < 4u; ++j) cw[2u + j] = rem[j];
        uint64_t w48 = 0ULL;
        for (uint32_t j = 0u; j < 48u; ++j) {
            const uint64_t b = static_cast<uint64_t>((cw[j >> 3u]) >> (7u - (j & 7u))) & 1ULL;
            w48 |= (b << j);
        }
        g_rows[bit] = w48;
    }

    static uint64_t all_rs_cws[65536];
    uint32_t min_byte_wt = 99u;
    for (uint32_t u = 0u; u < 65536u; ++u) {
        uint64_t cw = 0ULL;
        for (uint32_t r = 0u; r < 16u; ++r) {
            if (((u >> r) & 1u) != 0u) cw ^= g_rows[r];
        }
        all_rs_cws[u] = cw;
        if (u != 0u) {
            uint32_t bw = 0u;
            for (uint32_t b = 0u; b < 6u; ++b) {
                if (((cw >> (b * 8u)) & 0xFFULL) != 0ULL) ++bw;
            }
            if (bw < min_byte_wt) min_byte_wt = bw;
        }
    }
    CHECK(min_byte_wt == 5u);

    const uint32_t piv_cols[16] = {
        0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u,
        24u, 25u, 26u, 27u, 28u, 29u, 30u, 31u
    };
    const uint64_t piv_mask = 0x00000000FF0000FFULL;
    uint32_t nonpiv_cols[32]{};
    uint32_t np_cnt = 0u;
    for (uint32_t c = 0u; c < 48u; ++c) {
        if (((piv_mask >> c) & 1ULL) == 0ULL) nonpiv_cols[np_cnt++] = c;
    }
    CHECK(np_cnt == 32u);

    auto q16_logadd_hi = [](int64_t a, int64_t b) -> int64_t {
        if (a == BOBCAT_LOG_ZERO) return b;
        if (b == BOBCAT_LOG_ZERO) return a;
        const int64_t hi = (a >= b) ? a : b;
        const int64_t lo = (a >= b) ? b : a;
        const uint64_t diff = static_cast<uint64_t>(hi - lo);
        if (diff == 0ULL) return hi + 65536;
        const long double exact_add = log2l(1.0L + exp2l(-static_cast<long double>(diff) / 65536.0L)) * 65536.0L;
        return hi + static_cast<int64_t>(ceill(exact_add));
    };

    uint64_t rng = 0x20261223CAFEB0B0ULL;
    for (uint32_t trial = 0u; trial < 100u; ++trial) {
        const uint64_t tx_cw = all_rs_cws[splitmix64(&rng) & 0xFFFFULL];
        uint16_t mag[48]{};
        uint64_t hard_mask = 0ULL;
        for (uint32_t j = 0u; j < 48u; ++j) {
            const uint64_t cb = (tx_cw >> j) & 1ULL;
            const double rx_v = (cb != 0ULL ? -1.0 : 1.0) + 0.68 * rand_normal(&rng);
            if (rx_v < 0.0) hard_mask |= (1ULL << j);
            int32_t m_q8 = static_cast<int32_t>(lrint(fabs(rx_v) * 650.0));
            if (m_q8 > 4096) m_q8 = 4096;
            mag[j] = static_cast<uint16_t>(m_q8);
        }
        const uint32_t n_piv_eras = ((trial & 1u) != 0u) ? 6u : 2u;
        for (uint32_t e = 0u; e < n_piv_eras; ++e) {
            mag[piv_cols[(trial * 3u + e * 5u) & 15u]] = 0u;
        }
        for (uint32_t e = 0u; e < 8u; ++e) {
            mag[nonpiv_cols[(trial * 7u + e * 3u) & 31u]] = 0u;
        }

        for (uint32_t q = 0u; q <= 2u; ++q) {
            uint64_t win_cw = 0ULL;
            uint32_t best_dis = 0xFFFFFFFFu;
            long double unvis_sum = 0.0L;
            for (uint32_t u = 0u; u < 65536u; ++u) {
                const uint64_t cw = all_rs_cws[u];
                const uint64_t diff = cw ^ hard_mask;
                const uint32_t wp_u = static_cast<uint32_t>(__builtin_popcountll(diff & piv_mask));
                uint32_t dis = 0u;
                for (uint32_t j = 0u; j < 48u; ++j) {
                    if (((diff >> j) & 1ULL) != 0ULL) dis += mag[j];
                }
                if (wp_u <= q) {
                    if (dis < best_dis) {
                        best_dis = dis;
                        win_cw = cw;
                    }
                } else {
                    unvis_sum += exp2l(-static_cast<long double>(dis) / 256.0L);
                }
            }
            const long double exact_log2_q16 = (log2l(unvis_sum) - 16.0L) * 65536.0L;

            const uint64_t win_diff = win_cw ^ hard_mask;
            const uint32_t wp = static_cast<uint32_t>(__builtin_popcountll(win_diff & piv_mask));
            CHECK(wp <= q);

            uint16_t byte_min_np[6] = { 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu };
            for (uint32_t s = 0u; s < 32u; ++s) {
                const uint32_t col = nonpiv_cols[s];
                if (mag[col] < byte_min_np[col >> 3u]) byte_min_np[col >> 3u] = mag[col];
            }
            CHECK(byte_min_np[0] == 0xFFFFu && byte_min_np[3] == 0xFFFFu);

            int d_rem_byte = 5;
            uint16_t agree_byte[6]{};
            uint32_t n_avail_byte = 0u;
            for (uint32_t b = 0u; b < 6u; ++b) {
                if (((win_diff >> (b * 8u)) & 0xFFULL) != 0ULL) {
                    --d_rem_byte;
                } else if (byte_min_np[b] != 0xFFFFu) {
                    agree_byte[n_avail_byte++] = byte_min_np[b];
                }
            }
            sort_u16(agree_byte, n_avail_byte);
            uint32_t need_byte[8]{};
            for (uint32_t t = 0u; t < n_avail_byte; ++t) need_byte[t + 1u] = need_byte[t] + agree_byte[t];

            const uint32_t cap = (d_rem_byte > static_cast<int>(q + 1u)) ? static_cast<uint32_t>(d_rem_byte) : (q + 1u);
            uint64_t dp[8]{};
            dp[0] = (uint64_t{1} << 60u);
            bool overflow = false;
            for (uint32_t i = 0u; i < 16u; ++i) {
                const uint64_t f = factor_q64(mag[piv_cols[i]]);
                auto upmul = [&](uint64_t xv, uint64_t fv) -> uint64_t {
                    if (fv == 0ULL) return xv;
                    const RefU128 p = ref_mul64(xv, fv);
                    return p.hi + (p.lo != 0ULL ? 1ULL : 0ULL);
                };
                if (i >= cap) {
                    const uint64_t prev = dp[cap];
                    dp[cap] = prev + upmul(dp[cap], f);
                    overflow |= (dp[cap] < prev);
                }
                const uint32_t hi_w = ((i + 1u) < cap) ? (i + 1u) : cap;
                for (uint32_t w = hi_w; w > 0u; --w) {
                    const uint64_t prev = dp[w];
                    dp[w] = prev + upmul(dp[w - 1u], f);
                    overflow |= (dp[w] < prev);
                }
            }

            int64_t cheap_byte_rel_q16 = 0;
            if (overflow) {
                int64_t ldp[8];
                ldp[0] = 0;
                for (uint32_t w = 1u; w <= cap; ++w) ldp[w] = BOBCAT_LOG_ZERO;
                for (uint32_t i = 0u; i < 16u; ++i) {
                    const int64_t st = -static_cast<int64_t>(mag[piv_cols[i]]) * 256;
                    if (i >= cap && ldp[cap] != BOBCAT_LOG_ZERO) ldp[cap] = q16_logadd_hi(ldp[cap], ldp[cap] + st);
                    const uint32_t hi_w = ((i + 1u) < cap) ? (i + 1u) : cap;
                    for (uint32_t w = hi_w; w > 0u; --w) {
                        if (ldp[w - 1u] != BOBCAT_LOG_ZERO) ldp[w] = q16_logadd_hi(ldp[w], ldp[w - 1u] + st);
                    }
                }
                int64_t ltot = BOBCAT_LOG_ZERO;
                for (uint32_t w = q + 1u; w <= cap; ++w) {
                    const int req = d_rem_byte - static_cast<int>(w);
                    if (w < cap && req > static_cast<int>(n_avail_byte)) continue;
                    const int64_t ex = (req > 0) ? (-static_cast<int64_t>(need_byte[req]) * 256) : 0;
                    ltot = q16_logadd_hi(ltot, ldp[w] + ex);
                }
                cheap_byte_rel_q16 = -16 * 65536 + ltot;
            } else {
                RefU128 tot{ 0ULL, 0ULL };
                for (uint32_t w = q + 1u; w <= cap; ++w) {
                    const int req = d_rem_byte - static_cast<int>(w);
                    if (w < cap && req > static_cast<int>(n_avail_byte)) continue;
                    const uint32_t ex = (req > 0) ? need_byte[req] : 0u;
                    const uint64_t f = factor_q64(ex);
                    const uint64_t term = (f == 0ULL) ? dp[w] : (ref_mul64(dp[w], f).hi + (ref_mul64(dp[w], f).lo != 0ULL ? 1ULL : 0ULL));
                    const uint64_t nlo = tot.lo + term;
                    tot.hi += (nlo < tot.lo ? 1ULL : 0ULL);
                    tot.lo = nlo;
                }
                const long double tot_ld = ldexpl(static_cast<long double>(tot.hi), 64) + static_cast<long double>(tot.lo);
                cheap_byte_rel_q16 = -76 * 65536 + static_cast<int64_t>(ceill(log2l(tot_ld) * 65536.0L));
            }
            CHECK(static_cast<long double>(cheap_byte_rel_q16) + 0.5L >= exact_log2_q16);
        }
    }

    // 2. Live E2E BOBCAT_OSD_QR1H and BOBCAT_OSD_QR2H with forced pure-pivot wire bytes + >= 8 zero-LLR erasures
    bobcat_context_t ctx_auto{}, ctx_sc{};
    CHECK(bobcat_context_init(&ctx_auto, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_context_init(&ctx_sc, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
    alignas(64) static uint8_t qr_ws[1048576];
    const uint32_t kQrProfs[2] = {
        static_cast<uint32_t>(BOBCAT_OSD_QR1H),
        static_cast<uint32_t>(BOBCAT_OSD_QR2H),
    };

    for (uint32_t pi = 0u; pi < 2u; ++pi) {
        const uint32_t prof = kQrProfs[pi];
        const uint32_t n = (prof == BOBCAT_OSD_QR1H) ? 208u : 352u;
        const uint32_t k = (prof == BOBCAT_OSD_QR1H) ? 72u : 128u;
        const uint32_t k_bytes = k >> 3u;
        const uint32_t n_bytes = n >> 3u;
        bobcat_osd_params_t p_stock{};
        p_stock.profile = prof;
        p_stock.order = 2u;
        p_stock.n = n;
        p_stock.k = k;
        p_stock.flags = 0u;
        bobcat_osd_params_t p_cheap = p_stock;
        p_cheap.flags = BOBCAT_OSD_FLAG_DMIN_TAIL;

        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.fa_bits = 20u;
        pol.odds_bits = 12u;
        pol.looks = 1u;
        pol.required_checks |= BOBCAT_CHECK_SYNC;

        alignas(64) int16_t ref32[32];
        for (uint32_t i = 0u; i < 32u; ++i) ref32[i] = 2400;

        uint32_t cheap_ok = 0u, stock_ok = 0u;
        for (uint32_t f = 0u; f < 48u; ++f) {
            uint8_t msg[16]{};
            for (uint32_t i = 0u; i < k_bytes; ++i) msg[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFULL);
            uint8_t cw[44]{};
            CHECK(bobcat_osd_encode(&ctx_auto, &p_cheap, { msg, k_bytes }, { qr_ws, sizeof(qr_ws) }, { cw, n_bytes }) == BOBCAT_OK);

            alignas(64) int16_t llrs[352]{};
            for (uint32_t j = 0u; j < n; ++j) {
                const uint32_t cb = (static_cast<uint32_t>(cw[j >> 3u]) >> (7u - (j & 7u))) & 1u;
                const uint32_t b_idx = j >> 3u;
                const double base_mag = (b_idx + 1u < k_bytes) ? 3800.0 : 950.0;
                const double noisy = (cb != 0u ? -base_mag : base_mag) + 320.0 * rand_normal(&rng);
                int32_t v = static_cast<int32_t>(lrint(noisy));
                if (v > 4096) v = 4096;
                if (v < -4096) v = -4096;
                llrs[j] = static_cast<int16_t>(v);
            }
            // Force pure-pivot bytes on 1..k_bytes-2 (mag=3800), plus 6 zero-LLR erasures in byte 0
            // (binom(6,3)=20 >= 16 -> deterministic Q60 overflow into Q16 logadd_hi_q16 DP fallback)
            // and 2..4 non-pivot zero-LLR erasures (>= 8 total zero-LLR erasures).
            for (uint32_t e = 0u; e < 6u; ++e) {
                llrs[e] = 0;
            }
            const uint32_t extra_np_eras = ((f & 1u) != 0u) ? 4u : 2u;
            for (uint32_t e = 0u; e < extra_np_eras; ++e) {
                llrs[k + ((f * 13u + e * 23u) % (n - k))] = 0;
            }

            bobcat_rx_t rx{}; rx.policy = &pol; rx.data = bobcat_llr_i16(llrs, n); rx.reference = bobcat_llr_i16(ref32, 32u);
            uint8_t out_s[16], out_a[16], out_c[16];
            memset(out_s, 0x5A, sizeof(out_s));
            memset(out_a, 0x5A, sizeof(out_a));
            memset(out_c, 0x5A, sizeof(out_c));
            bobcat_soft_result_t rep_s{}, rep_a{}, rep_c{};

            const bobcat_status_t st_s = bobcat_osd_decode(&ctx_auto, &p_stock, &rx, { qr_ws, sizeof(qr_ws) }, { out_s, k_bytes }, &rep_s);
            const bobcat_status_t st_a = bobcat_osd_decode(&ctx_auto, &p_cheap, &rx, { qr_ws, sizeof(qr_ws) }, { out_a, k_bytes }, &rep_a);
            const bobcat_status_t st_c = bobcat_osd_decode(&ctx_sc, &p_cheap, &rx, { qr_ws, sizeof(qr_ws) }, { out_c, k_bytes }, &rep_c);

            CHECK(st_a == st_c);
            CHECK(memcmp(out_a, out_c, k_bytes) == 0);
            CHECK(rep_a.verify.log_post_ratio == rep_c.verify.log_post_ratio);

            if (st_s == BOBCAT_OK) {
                CHECK(memcmp(out_s, msg, k_bytes) == 0);
                ++stock_ok;
                CHECK(st_a == BOBCAT_OK);
            }
            if (st_a == BOBCAT_OK) {
                CHECK(memcmp(out_a, msg, k_bytes) == 0);
                ++cheap_ok;
            }
        }
        printf("QR_CheapByte_PurePivot_And_Erasures (%s): stock=%u/48, cheap_byte=%u/48 (0 wrong, cross-ISA exact)\n",
               prof == BOBCAT_OSD_QR1H ? "QR1H" : "QR2H", stock_ok, cheap_ok);
        CHECK(cheap_ok >= stock_ok && cheap_ok > 0u);
    }

    // 3. Live E2E Q60 -> Q16 logadd_hi_q16 overflow fallback stress (144 zero-LLR erasures on QR1H -> >= 8 zero-LLR pivots)
    {
        bobcat_osd_params_t p_cheap{};
        p_cheap.profile = BOBCAT_OSD_QR1H;
        p_cheap.order = 2u;
        p_cheap.n = 208u;
        p_cheap.k = 72u;
        p_cheap.flags = BOBCAT_OSD_FLAG_DMIN_TAIL;
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.fa_bits = 20u;
        pol.odds_bits = 12u;
        pol.looks = 1u;
        pol.required_checks |= BOBCAT_CHECK_SYNC;
        alignas(64) int16_t ref32[32];
        for (uint32_t i = 0u; i < 32u; ++i) ref32[i] = 2400;
        const uint8_t msg[9] = { 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0, 0x55 };
        uint8_t cw[26]{};
        CHECK(bobcat_osd_encode(&ctx_auto, &p_cheap, { msg, 9u }, { qr_ws, sizeof(qr_ws) }, { cw, 26u }) == BOBCAT_OK);
        alignas(64) int16_t llrs[208]{};
        for (uint32_t j = 0u; j < 208u; ++j) {
            const uint32_t cb = (static_cast<uint32_t>(cw[j >> 3u]) >> (7u - (j & 7u))) & 1u;
            llrs[j] = (j < 64u) ? static_cast<int16_t>(cb ? -3800 : 3800) : 0; // 144 erasures -> 8 zero-LLR pivots!
        }
        bobcat_rx_t rx{}; rx.policy = &pol; rx.data = bobcat_llr_i16(llrs, 208u); rx.reference = bobcat_llr_i16(ref32, 32u);
        uint8_t out_a[9]{}, out_c[9]{};
        bobcat_soft_result_t rep_a{}, rep_c{};
        const bobcat_status_t st_a = bobcat_osd_decode(&ctx_auto, &p_cheap, &rx, { qr_ws, sizeof(qr_ws) }, { out_a, 9u }, &rep_a);
        const bobcat_status_t st_c = bobcat_osd_decode(&ctx_sc, &p_cheap, &rx, { qr_ws, sizeof(qr_ws) }, { out_c, 9u }, &rep_c);
        CHECK(st_a == st_c);
        CHECK(rep_a.verify.log_post_ratio == rep_c.verify.log_post_ratio);
    }
}

static void test_exhaustive_small_ebch_16_7_6() {
    uint32_t g_rows[7];
    const uint32_t g_poly = 0x1D1u; // cyclic BCH(15, 7, 5) extended by even parity bit 15
    for (uint32_t r = 0u; r < 7u; ++r) {
        const uint32_t poly = g_poly << r;
        const uint32_t par = static_cast<uint32_t>(__builtin_popcount(poly) & 1);
        g_rows[r] = poly | (par << 15u);
    }
    uint32_t all_cws[128];
    uint32_t min_wt = 99u;
    for (uint32_t u = 0u; u < 128u; ++u) {
        uint32_t cw = 0u;
        for (uint32_t r = 0u; r < 7u; ++r) {
            if (((u >> r) & 1u) != 0u) {
                cw ^= g_rows[r];
            }
        }
        all_cws[u] = cw;
        if (u != 0u) {
            const uint32_t wt = static_cast<uint32_t>(__builtin_popcount(cw));
            if (wt < min_wt) {
                min_wt = wt;
            }
        }
    }
    CHECK(min_wt == 6u);

    // Check all 16,640 Q64 factors against long double 2^(-cost/256)
    for (uint32_t cost = 0u; cost <= 64u * 256u + 255u; ++cost) {
        const uint64_t f = factor_q64(cost);
        const long double got = (f == 0ULL) ? 1.0L : ldexpl(static_cast<long double>(f), -64);
        const long double exact = exp2l(-static_cast<long double>(cost) / 256.0L);
        CHECK(got >= exact);
    }

    uint64_t rng = 0x20261219EB001607ULL;
    for (uint32_t trial = 0u; trial < 250u; ++trial) {
        const uint32_t tx_cw = all_cws[splitmix64(&rng) & 127ULL];
        uint16_t mag[16];
        uint32_t hard_mask = 0u;
        const double sig = (trial % 4u == 1u) ? 0.35 : 0.78;
        for (uint32_t j = 0u; j < 16u; ++j) {
            const double s = ((tx_cw >> j) & 1u) ? -1.0 : 1.0;
            int32_t v = static_cast<int32_t>(lrint((s + sig * rand_normal(&rng)) * 512.0 / (log(2.0) * sig * sig)));
            if (v < -4096) v = -4096;
            if (v > 4096) v = 4096;
            if (trial % 4u == 2u) v = (v / 512) * 512;
            if (trial % 4u == 3u && (splitmix64(&rng) & 3ULL) == 0ULL) v = 0;
            mag[j] = static_cast<uint16_t>(v < 0 ? -v : v);
            if (v < 0) hard_mask |= (1u << j);
        }

        uint32_t cols[16];
        for (uint32_t j = 0u; j < 16u; ++j) cols[j] = j;
        for (uint32_t i = 1u; i < 16u; ++i) {
            const uint32_t c = cols[i];
            uint32_t j = i;
            while (j > 0u && mag[cols[j - 1u]] < mag[c]) {
                cols[j] = cols[j - 1u];
                --j;
            }
            cols[j] = c;
        }

        uint32_t mat[7];
        for (uint32_t r = 0u; r < 7u; ++r) mat[r] = g_rows[r];
        uint32_t piv_cols[7] = {};
        bool is_piv[16] = {};
        uint32_t p_cnt = 0u;
        for (uint32_t s = 0u; s < 16u && p_cnt < 7u; ++s) {
            const uint32_t col = cols[s];
            int found = -1;
            for (uint32_t r = p_cnt; r < 7u; ++r) {
                if (((mat[r] >> col) & 1u) != 0u) {
                    found = static_cast<int>(r);
                    break;
                }
            }
            if (found < 0) continue;
            const uint32_t tmp = mat[p_cnt];
            mat[p_cnt] = mat[found];
            mat[found] = tmp;
            for (uint32_t r = 0u; r < 7u; ++r) {
                if (r != p_cnt && ((mat[r] >> col) & 1u) != 0u) {
                    mat[r] ^= mat[p_cnt];
                }
            }
            piv_cols[p_cnt++] = col;
            is_piv[col] = true;
        }
        CHECK(p_cnt == 7u);
        uint32_t nonpiv_cols[9] = {};
        uint32_t np_cnt = 0u;
        for (uint32_t s = 0u; s < 16u; ++s) {
            if (!is_piv[cols[s]]) nonpiv_cols[np_cnt++] = cols[s];
        }
        CHECK(np_cnt == 9u);

        for (uint32_t q = 0u; q <= 2u; ++q) {
            uint32_t win_cw = 0u;
            uint32_t best_dis = 0xFFFFFFFFu;
            long double unseen_sum = 0.0L;
            uint32_t unseen_cnt = 0u;
            for (uint32_t u = 0u; u < 128u; ++u) {
                const uint32_t cw = all_cws[u];
                const uint32_t diff = cw ^ hard_mask;
                uint32_t p_wt = 0u;
                for (uint32_t i = 0u; i < 7u; ++i) p_wt += ((diff >> piv_cols[i]) & 1u);
                uint32_t dis = 0u;
                for (uint32_t j = 0u; j < 16u; ++j) {
                    if (((diff >> j) & 1u) != 0u) dis += mag[j];
                }
                if (p_wt <= q) {
                    if (dis < best_dis) {
                        best_dis = dis;
                        win_cw = cw;
                    }
                } else {
                    ++unseen_cnt;
                    unseen_sum += exp2l(-static_cast<long double>(dis) / 256.0L);
                }
            }
            CHECK(unseen_cnt > 0u);

            // Evaluate integer d_min=6 DP upper bound
            uint32_t wp = 0u;
            int d_rem = 6;
            uint16_t agree_mags[9];
            uint32_t n_av = 0u;
            const uint32_t wdiff = win_cw ^ hard_mask;
            for (uint32_t i = 0u; i < 7u; ++i) wp += ((wdiff >> piv_cols[i]) & 1u);
            for (uint32_t i = 0u; i < 9u; ++i) {
                if (((wdiff >> nonpiv_cols[i]) & 1u) != 0u) --d_rem;
                else agree_mags[n_av++] = mag[nonpiv_cols[i]];
            }
            CHECK(wp <= q);
            d_rem -= static_cast<int>(wp);
            sort_u16(agree_mags, n_av);
            uint32_t need[7] = {};
            const uint32_t mx = (n_av < 6u) ? n_av : 6u;
            for (uint32_t t = 0u; t < mx; ++t) need[t + 1u] = need[t] + agree_mags[t];

            const uint32_t cap = (d_rem > static_cast<int>(q + 1u)) ? static_cast<uint32_t>(d_rem) : (q + 1u);
            uint64_t dp[8] = {};
            dp[0] = (uint64_t{1} << 60u);
            bool ov = false;
            for (uint32_t i = 0u; i < 7u; ++i) {
                const uint64_t a = factor_q64(mag[piv_cols[i]]);
                if (i >= cap) {
                    const uint64_t t0 = upmul_q64(dp[cap], a);
                    const uint64_t prev = dp[cap];
                    dp[cap] = prev + t0;
                    ov |= (dp[cap] < prev);
                }
                const uint32_t hi_w = ((i + 1u) < cap) ? (i + 1u) : cap;
                for (uint32_t w = hi_w; w > 0u; --w) {
                    const uint64_t prev = dp[w];
                    dp[w] = prev + upmul_q64(dp[w - 1u], a);
                    ov |= (dp[w] < prev);
                }
            }
            if (!ov) {
                RefU128 total{ 0ULL, 0ULL };
                bool fallback = false;
                for (uint32_t w = q + 1u; w <= cap; ++w) {
                    const int req = d_rem - static_cast<int>(w);
                    if (req > static_cast<int>(mx)) {
                        fallback = true;
                        break;
                    }
                    ref_u128_add_u64(&total, upmul_q64(dp[w], factor_q64(req > 0 ? need[req] : 0u)));
                }
                if (!fallback && (total.hi != 0ULL || total.lo != 0ULL)) {
                    const int64_t upper_q16 =
                        -static_cast<int64_t>(7u + 60u) * int64_t{65536} + ceil_log2_u128_q16_ref(total);
                    const long double true_bits = -7.0L + log2l(unseen_sum);
                    const long double bound_bits = static_cast<long double>(upper_q16) / 65536.0L;
                    CHECK(bound_bits + 1e-12L >= true_bits);
                }
            }
        }
    }
}

static constexpr uint32_t kSync32 = 0x359AC65Au;
static inline int sync32_bit(uint32_t m) noexcept {
    return static_cast<int>((kSync32 >> (31u - m)) & 1u);
}

} // namespace


// BOB-14: Independent pure-ISO-C++ 16,448-bit verification that kFloorsQ64[j] == floor(2^(64 - j/256))
static void verify_kfloors_q64_exact_integer_256th_power() noexcept {
    struct BigU16448 {
        uint32_t w[514];
        uint32_t len;
    };
    auto pow256_u96 = [](uint64_t base_lo, uint32_t base_hi) noexcept -> BigU16448 {
        BigU16448 cur{};
        cur.w[0] = static_cast<uint32_t>(base_lo);
        cur.w[1] = static_cast<uint32_t>(base_lo >> 32u);
        cur.w[2] = base_hi;
        cur.len = (base_hi != 0u) ? 3u : 2u;
        for (int sq = 0; sq < 8; ++sq) {
            BigU16448 nxt{};
            const uint32_t n = cur.len;
            for (uint32_t i = 0u; i < n; ++i) {
                uint64_t carry = 0ULL;
                const uint64_t ai = cur.w[i];
                for (uint32_t j = 0u; j < n; ++j) {
                    const uint64_t prod = ai * cur.w[j] + nxt.w[i + j] + carry;
                    nxt.w[i + j] = static_cast<uint32_t>(prod);
                    carry = prod >> 32u;
                }
                nxt.w[i + n] += static_cast<uint32_t>(carry);
            }
            uint32_t nl = 2u * n;
            while (nl > 1u && nxt.w[nl - 1u] == 0u) {
                --nl;
            }
            nxt.len = nl;
            cur = nxt;
        }
        return cur;
    };
    auto cmp_pow2 = [](const BigU16448 &x, uint32_t bit_pos) noexcept -> int {
        const uint32_t target_w = bit_pos >> 5u;
        const uint32_t target_v = uint32_t{1} << (bit_pos & 31u);
        const uint32_t top = (x.len > target_w + 1u) ? x.len : (target_w + 1u);
        for (uint32_t k = top; k > 0u; --k) {
            const uint32_t idx = k - 1u;
            const uint32_t xv = (idx < x.len) ? x.w[idx] : 0u;
            const uint32_t tv = (idx == target_w) ? target_v : 0u;
            if (xv < tv) return -1;
            if (xv > tv) return 1;
        }
        return 0;
    };

    CHECK(kFloorsQ64[0] == 0ULL);
    for (uint32_t j = 1u; j < 256u; ++j) {
        const uint64_t x = kFloorsQ64[j];
        const uint32_t target_exp = 16384u - j;
        const BigU16448 lo256 = pow256_u96(x, 0u);
        CHECK(cmp_pow2(lo256, target_exp) <= 0);
        const uint64_t xp1_lo = x + 1ULL;
        const uint32_t xp1_hi = (xp1_lo == 0ULL) ? 1u : 0u;
        const BigU16448 hi256 = pow256_u96(xp1_lo, xp1_hi);
        CHECK(cmp_pow2(hi256, target_exp) > 0);
    }
}

int main() {
    verify_kfloors_q64_exact_integer_256th_power();
    test_exhaustive_small_ebch_16_7_6();
    test_qr_cheap_byte_pure_pivot_and_erasures();

    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    alignas(64) static uint8_t ws[131072];
    bobcat_osd_params_t p_stock{};
    p_stock.profile = BOBCAT_OSD_EBCH128;
    p_stock.order = 2u;
    p_stock.n = 128u;
    p_stock.k = 64u;

    bobcat_osd_params_t p_optin = p_stock;
    p_optin.profile = BOBCAT_OSD_EBCH128;
    p_optin.flags = BOBCAT_OSD_FLAG_DMIN_TAIL;

    size_t ws_stock = 0u, ws_optin = 0u;
    CHECK(bobcat_osd_workspace_bytes(&p_stock, &ws_stock) == BOBCAT_OK);
    CHECK(bobcat_osd_workspace_bytes(&p_optin, &ws_optin) == BOBCAT_OK);
    CHECK(ws_stock == 131072u && ws_optin == 131072u);

    // Parameter & reserved-field validation guards
    {
        bobcat_osd_params_t bad = p_optin;
        bad.n = 208u;
        bad.k = 72u;
        CHECK(bobcat_osd_workspace_bytes(&bad, &ws_optin) == BOBCAT_ERR_INVALID_ARG);

        bad = p_optin;
        bad.flags = 0x8000u;
        CHECK(bobcat_osd_workspace_bytes(&bad, &ws_optin) == BOBCAT_ERR_INVALID_ARG);

        bad = p_optin;
        bad.profile = 0x8001u; // Opt-in bit combined with QR1H must fail closed!
        CHECK(bobcat_osd_workspace_bytes(&bad, &ws_optin) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
    }

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 6u;
    pol.looks = 1u;

    // Frame-presence guard: missing rx.reference, coherent single-sign blanks, and block8..64 blanks MUST reject!
    {
        uint64_t rng = 0x5A17FBAD12345678ULL;
        uint8_t dec[8];
        uint8_t canary[8];
        memset(canary, 0x5A, sizeof(canary));
        bobcat_soft_result_t rep{};

        for (uint32_t t = 0u; t < 200u; ++t) {
            alignas(64) int16_t raw_burst[160];
            const uint32_t kind = t % 5u;
            const uint32_t bsz = (kind == 0u) ? 160u : ((kind == 1u) ? 64u : ((kind == 2u) ? 32u : ((kind == 3u) ? 16u : 8u)));
            for (uint32_t i = 0u; i < 160u; i += bsz) {
                const int sgn = (splitmix64(&rng) & 1ULL) ? -1 : 1;
                for (uint32_t j = i; j < i + bsz && j < 160u; ++j) {
                    const int16_t mag = static_cast<int16_t>(1400 + (splitmix64(&rng) & 1023ULL));
                    raw_burst[j] = static_cast<int16_t>(sgn * mag);
                }
            }
            alignas(64) int16_t ref_llr[32];
            for (uint32_t m = 0u; m < 32u; ++m) {
                ref_llr[m] = sync32_bit(m) ? static_cast<int16_t>(-raw_burst[m]) : raw_burst[m];
            }

            // 1. Missing or <32-sample trivial reference -> MUST reject with untouched canary
            memset(dec, 0x5A, sizeof(dec));
            bobcat_rx_t rx_noref = { &pol, { raw_burst + 32, 128u, 16u }, { nullptr, 0u, 0u } };
            CHECK(bobcat_osd_decode(&ctx, &p_optin, &rx_noref, { ws, sizeof(ws) }, { dec, 8u }, &rep) ==
                  BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(memcmp(dec, canary, 8u) == 0);

            if (t == 0u) {
                const int16_t one_pos = 2048;
                bobcat_rx_t rx_ref1 = { &pol, { raw_burst + 32, 128u, 16u }, { &one_pos, 1u, 16u } };
                CHECK(bobcat_osd_decode(&ctx, &p_optin, &rx_ref1, { ws, sizeof(ws) }, { dec, 8u }, &rep) ==
                      BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(memcmp(dec, canary, 8u) == 0);

                bobcat_rx_t rx_ref31 = { &pol, { raw_burst + 32, 128u, 16u }, { ref_llr, 31u, 16u } };
                CHECK(bobcat_osd_decode(&ctx, &p_optin, &rx_ref31, { ws, sizeof(ws) }, { dec, 8u }, &rep) ==
                      BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(memcmp(dec, canary, 8u) == 0);

                bobcat_verify_policy_t pol_cell = pol;
                pol_cell.tail_mode = BOBCAT_TAIL_CELL;
                pol_cell.calibration_id = 1u;
                bobcat_rx_t rx_cell = { &pol_cell, { raw_burst + 32, 128u, 16u }, { ref_llr, 32u, 16u } };
                CHECK(bobcat_osd_decode(&ctx, &p_optin, &rx_cell, { ws, sizeof(ws) }, { dec, 8u }, &rep) ==
                      BOBCAT_ERR_INVALID_ARG);
                CHECK(memcmp(dec, canary, 8u) == 0);

                bobcat_verify_policy_t pol_none = pol;
                pol_none.tail_mode = 99u;
                bobcat_rx_t rx_none = { &pol_none, { raw_burst + 32, 128u, 16u }, { ref_llr, 32u, 16u } };
                CHECK(bobcat_osd_decode(&ctx, &p_optin, &rx_none, { ws, sizeof(ws) }, { dec, 8u }, &rep) ==
                      BOBCAT_ERR_INVALID_ARG);
                CHECK(memcmp(dec, canary, 8u) == 0);

                bobcat_verify_policy_t pol_refm = pol;
                pol_refm.model = BOBCAT_MODEL_REFERENCE;
                bobcat_rx_t rx_refm = { &pol_refm, { raw_burst + 32, 128u, 16u }, { ref_llr, 32u, 16u } };
                CHECK(bobcat_osd_decode(&ctx, &p_optin, &rx_refm, { ws, sizeof(ws) }, { dec, 8u }, &rep) ==
                      BOBCAT_ERR_CALIBRATION);
                CHECK(memcmp(dec, canary, 8u) == 0);

                bobcat_verify_policy_t pol_refm_cell = pol;
                pol_refm_cell.model = BOBCAT_MODEL_REFERENCE;
                pol_refm_cell.tail_mode = BOBCAT_TAIL_CELL;
                pol_refm_cell.calibration_id = 1u;
                bobcat_rx_t rx_refm_cell = { &pol_refm_cell, { raw_burst + 32, 128u, 16u }, { ref_llr, 32u, 16u } };
                CHECK(bobcat_osd_decode(&ctx, &p_optin, &rx_refm_cell, { ws, sizeof(ws) }, { dec, 8u }, &rep) ==
                      BOBCAT_ERR_INVALID_ARG);
                CHECK(memcmp(dec, canary, 8u) == 0);
            }

            // 2. Coherent / block-correlated burst with balanced 32-bit sync reference -> MUST reject with untouched canary
            memset(dec, 0x5A, sizeof(dec));
            bobcat_rx_t rx_blank = { &pol, { raw_burst + 32, 128u, 16u }, { ref_llr, 32u, 16u } };
            CHECK(bobcat_osd_decode(&ctx, &p_optin, &rx_blank, { ws, sizeof(ws) }, { dec, 8u }, &rep) ==
                  BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(memcmp(dec, canary, 8u) == 0);
        }
    }

    // Paired 4.00 dB AWGN sensitivity + cross-ISA equivalence check
    {
        uint64_t rng = 0x4DB0BCA7EB128064ULL;
        const double sig = pow(10.0, -4.0 / 20.0);
        const double scale_q8 = 512.0 / (log(2.0) * sig * sig);
        uint32_t stock_ok = 0u, optin_ok = 0u;

        bobcat_context_t ctx_scalar{};
        CHECK(bobcat_context_init(&ctx_scalar, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

        bobcat_verify_policy_t pol_sync = pol;
        pol_sync.required_checks |= BOBCAT_CHECK_SYNC;

        for (uint32_t f = 0u; f < 300u; ++f) {
            uint8_t msg[8];
            if (f == 0u) {
                memset(msg, 0x00, 8u); // Valid all-zero low-entropy message
            } else if (f == 1u) {
                memset(msg, 0xFF, 8u); // Valid all-ones low-entropy message
            } else {
                const uint64_t w = splitmix64(&rng);
                memcpy(msg, &w, 8u);
            }
            uint8_t cw[16] = {};
            uint8_t cw_opt[16] = {};
            CHECK(bobcat_osd_encode(&ctx, &p_stock, { msg, 8u }, { ws, sizeof(ws) }, { cw, 16u }) == BOBCAT_OK);
            CHECK(bobcat_osd_encode(&ctx, &p_optin, { msg, 8u }, { ws, sizeof(ws) }, { cw_opt, 16u }) == BOBCAT_OK);
            CHECK(memcmp(cw, cw_opt, 16u) == 0);

            alignas(64) int16_t ref_llr[32];
            for (uint32_t m = 0u; m < 32u; ++m) {
                const double tx = sync32_bit(m) ? -1.0 : 1.0;
                int32_t v = static_cast<int32_t>(lrint((tx + sig * rand_normal(&rng)) * scale_q8));
                if (v < -4096) v = -4096;
                if (v > 4096) v = 4096;
                ref_llr[m] = sync32_bit(m) ? static_cast<int16_t>(-v) : static_cast<int16_t>(v);
            }
            alignas(64) int16_t data_llr[128];
            for (uint32_t j = 0u; j < 128u; ++j) {
                const uint32_t cb = (cw[j >> 3u] >> (7u - (j & 7u))) & 1u;
                const double tx = cb ? -1.0 : 1.0;
                int32_t v = static_cast<int32_t>(lrint((tx + sig * rand_normal(&rng)) * scale_q8));
                if (v < -4096) v = -4096;
                if (v > 4096) v = 4096;
                data_llr[j] = static_cast<int16_t>(v);
            }

            bobcat_rx_t rx = { &pol_sync, { data_llr, 128u, 16u }, { ref_llr, 32u, 16u } };
            uint8_t dec_s[8], dec_o[8], dec_sc[8];
            memset(dec_s, 0x5A, 8u);
            memset(dec_o, 0x5A, 8u);
            memset(dec_sc, 0x5A, 8u);
            bobcat_soft_result_t rep_s{}, rep_o{}, rep_sc{};

            const bobcat_status_t st_s = bobcat_osd_decode(&ctx, &p_stock, &rx, { ws, sizeof(ws) }, { dec_s, 8u }, &rep_s);
            const bobcat_status_t st_o = bobcat_osd_decode(&ctx, &p_optin, &rx, { ws, sizeof(ws) }, { dec_o, 8u }, &rep_o);
            const bobcat_status_t st_sc = bobcat_osd_decode(&ctx_scalar, &p_optin, &rx, { ws, sizeof(ws) }, { dec_sc, 8u }, &rep_sc);

            // Exact cross-ISA bit-for-bit decision equivalence between AUTO (AVX512_GFNI) and SCALAR!
            CHECK(st_o == st_sc);
            CHECK(memcmp(dec_o, dec_sc, 8u) == 0);
            CHECK(rep_o.verify.log_post_ratio == rep_sc.verify.log_post_ratio);

            if (st_s == BOBCAT_OK) {
                CHECK(memcmp(dec_s, msg, 8u) == 0);
                CHECK((rep_s.verify.flags & BOBCAT_V_EXPERIMENTAL) == 0u);
                ++stock_ok;
                // Monotonicity: opt-in d22 must never lose an existing stock acceptance!
                CHECK(st_o == BOBCAT_OK);
            }
            if (st_o == BOBCAT_OK) {
                CHECK(memcmp(dec_o, msg, 8u) == 0);
                CHECK((rep_o.verify.flags & BOBCAT_V_EXPERIMENTAL) != 0u);
                ++optin_ok;
            } else {
                CHECK(st_o == BOBCAT_ERR_REJECTED_UNVERIFIED);
                for (uint32_t b = 0u; b < 8u; ++b) CHECK(dec_o[b] == 0x5Au);
            }
        }
        printf("test_osd_ebch_d22_optin: 4.00 dB 300 frames -> stock=%u, optin_d22=%u (0 wrong, cross-ISA exact)\n",
               stock_ok, optin_ok);
        CHECK(optin_ok >= 3u * stock_ok && optin_ok >= 180u);
    }

    return 0;
}
