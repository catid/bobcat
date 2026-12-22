/*
 * Bobcat (BOBCAT_1.0) — Opt-in BOBCAT_OSD_EBCH128_D22_OPTIN regression & conservatism suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"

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

int main() {
    test_exhaustive_small_ebch_16_7_6();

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
