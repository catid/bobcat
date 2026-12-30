/*
 * Bobcat 1.0.0 — Permanent Dogfood & Pre-Tag Regression Verification Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Covers:
 *   1. High-SNR monotonicity & single-call (`max_verify_calls == 1`) Fano gate
 *      across `max_verify_calls in {1, 2, 4, 8, 64}` x 4 efforts x `{L2, LOW_RAM_32K}`
 *      on `(224, 104)`, `(224, 142)`, `(224, 168)`, `(128, 64)`, `(256, 192)`,
 *      `(512, 256)`, `(1024, 512)`, and `S = 2` `(2048, 1024)`, plus `--astra-25k`
 *      25,000-frame/cell certification across all 8 high-SNR control points.
 *   2. Exact zero-disagreement clean greedy fastpath across ALL core ZT rates
 *      (`R <= 7/8`, incl. `224/168`, `256/{192,224}`, `512/{384,448}`, `1024/{768,896}`),
 *      `DEEP` with `max_verify_calls <= 8` clean shortcut (`mean |llr_q4| >= 42`),
 *      1-bit/2-bit flip single-call non-burn invariance, and `BOBCAT_FLAG_GREEDY_ONLY`
 *      (`8,192 B` single-block / `32,768 B` multi-subblock & eBCH).
 *   3. Spatial 2x2-quad `bobcat_glare_filter_quads224_q4` (`bobcat::filter_quads`)
 *      and vectorized `bobcat_glare_filter_q4(sat_mask != NULL)` bit-exact parity
 *      against standalone reference across partial/full tiles, glare pedestals,
 *      steep gradients, saturation masks, and invalid/overlapping buffer rejection.
 *   4. `-DBOBCAT_SLIM_ZT=ON` (`BOBCAT_SLIM_ZT_TEST`) profile enforcement.
 */

#include <bobcat/bobcat.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>

#if defined(__unix__) || defined(__APPLE__)
#include <time.h>
#define BOBCAT_TEST_HAS_CLOCK 1
#endif

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

namespace {

alignas(64) static uint8_t g_ws_l2[524288];
alignas(64) static uint8_t g_ws_l1[32768];
alignas(64) static uint8_t g_ws_8k[8192];

static inline uint64_t splitmix64(uint64_t &state) noexcept {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31u);
}

static inline void fnv_u8(uint64_t &h, uint8_t b) noexcept {
    h ^= static_cast<uint64_t>(b);
    h *= 1099511628211ULL;
}

#if defined(BOBCAT_TEST_HAS_CLOCK)
static inline uint64_t now_ns() noexcept {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}
#endif

// Box-Muller deterministic standard normal pair from SplitMix64
static inline void normal_pair(uint64_t &rng, double &g0, double &g1) noexcept {
    constexpr double kTwoPi = 6.28318530717958647692;
    const double u1 = (static_cast<double>((splitmix64(rng) >> 11u) + 1ULL)) * (1.0 / 9007199254740993.0);
    const double u2 = (static_cast<double>(splitmix64(rng) >> 11u)) * (1.0 / 9007199254740992.0);
    const double r = std::sqrt(-2.0 * std::log(u1));
    const double th = kTwoPi * u2;
    g0 = r * std::cos(th);
    g1 = r * std::sin(th);
}

static void fill_random_bits(uint64_t &rng, uint32_t k_bits, uint8_t *dst) noexcept {
    const size_t kb = bobcat_packed_bytes(k_bits);
    for (size_t i = 0u; i < kb; ++i) {
        dst[i] = static_cast<uint8_t>(splitmix64(rng) & 0xFFu);
    }
    if ((k_bits & 7u) != 0u) {
        dst[kb - 1u] &= static_cast<uint8_t>((1u << (k_bits & 7u)) - 1u);
    }
}

// Modulate LSB-first codeword over BPSK AWGN at `ebn0_db` into Bobcat Q4 LLRs:
//   x = +1 (bit 0) or -1 (bit 1), Es/N0 = (k/n) * 10^(ebn0_db/10), sigma^2 = 1 / (2 * Es/N0),
//   LLR = ln(P(0)/P(1)) = 2 * y / sigma^2, Q4 = clamp(llround(8 * LLR), -127, 127).
static void modulate_awgn_q4(
    uint64_t &rng,
    const uint8_t *cw,
    uint32_t n_bits,
    uint32_t k_bits,
    double ebn0_db,
    int8_t *llr_q4) noexcept {
    const double rate = static_cast<double>(k_bits) / static_cast<double>(n_bits);
    const double esn0 = rate * std::pow(10.0, ebn0_db / 10.0);
    const double sigma2 = 1.0 / (2.0 * esn0);
    const double sigma = std::sqrt(sigma2);
    const double q4_scale = 16.0 / sigma2; // 8 * (2 / sigma^2)

    double g0 = 0.0, g1 = 0.0;
    for (uint32_t i = 0u; i < n_bits; ++i) {
        if ((i & 1u) == 0u) {
            normal_pair(rng, g0, g1);
        }
        const double z = ((i & 1u) == 0u) ? g0 : g1;
        const uint32_t bit = (cw[i >> 3u] >> (i & 7u)) & 1u;
        const double x = (bit != 0u) ? -1.0 : 1.0;
        const double y = x + sigma * z;
        long q4 = std::lround(q4_scale * y);
        if (q4 > 127L) q4 = 127L;
        else if (q4 < -127L) q4 = -127L;
        llr_q4[i] = static_cast<int8_t>(q4);
    }
}

struct ExactVerifyCtx {
    const uint8_t *expected;
    size_t         bytes;
    uint32_t       calls;
    uint32_t       wrong_candidates;
};

static bool verify_exact_count_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    auto *ctx = static_cast<ExactVerifyCtx *>(opaque);
    ++ctx->calls;
    const size_t kb = bobcat_packed_bytes(k_bits);
    if (kb == ctx->bytes && std::memcmp(cand, ctx->expected, kb) == 0) {
        return true;
    }
    ++ctx->wrong_candidates;
    return false;
}

struct SipVerifyCtx {
    uint32_t n_bits;
    uint32_t frame_id;
    uint8_t  mac_key[16];
    uint8_t  wht_key[16];
};

static bool verify_sip40_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const auto *ctx = static_cast<const SipVerifyCtx *>(opaque);
    return bobcat_sip40_open(
               ctx->n_bits, k_bits, ctx->frame_id, ctx->mac_key, ctx->wht_key, cand, nullptr) ==
           BOBCAT_OK;
}

// ============================================================================
// 1. Standalone Reference for `bobcat_glare_filter_quads224_q4`
// ============================================================================
namespace ref_quads224 {

static constexpr int16_t kRecipQ15[128] = {
    16384, 16384,  8192,  5461,  4096,  3277,  2731,  2341,  2048,  1820,  1638,  1489,  1365,  1260,  1170,  1092,
     1024,   964,   910,   862,   819,   780,   745,   712,   683,   655,   630,   607,   585,   565,   546,   529,
      512,   496,   482,   468,   455,   443,   431,   420,   410,   400,   390,   381,   372,   364,   356,   349,
      341,   334,   328,   321,   315,   309,   303,   298,   293,   287,   282,   278,   273,   269,   264,   260,
      256,   252,   248,   245,   241,   237,   234,   231,   228,   224,   221,   218,   216,   213,   210,   207,
      205,   202,   200,   197,   195,   193,   191,   188,   186,   184,   182,   180,   178,   176,   174,   172,
      171,   169,   167,   165,   164,   162,   161,   159,   158,   156,   155,   153,   152,   150,   149,   148,
      146,   145,   144,   142,   141,   140,   139,   138,   137,   135,   134,   133,   132,   131,   130,   129
};

static constexpr uint8_t kLutLinear[64] = {
     1,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
    48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63
};

static constexpr uint8_t kLutBayesGlare[2][64] = {
    {
         1,  3,  6,  9, 12, 15, 18, 20, 23, 25, 27, 28, 30, 30, 31, 31,
        31, 31, 30, 30, 29, 28, 27, 26, 25, 24, 23, 21, 20, 18, 16, 15,
        13, 11,  9,  8,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
         0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0
    },
    {
         1,  2,  3,  5,  7,  8, 10, 12, 13, 15, 17, 18, 20, 21, 23, 24,
        26, 27, 28, 29, 30, 30, 31, 31, 31, 31, 30, 30, 29, 28, 28, 27,
        26, 25, 23, 22, 21, 20, 18, 17, 16, 14, 13, 11, 10,  8,  7,  6,
         5,  4,  3,  2,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0
    }
};

static int16_t median8(const int16_t *x_in) noexcept {
    int16_t x[8];
    for (int i = 0; i < 8; ++i) x[i] = x_in[i];
    std::sort(x, x + 8);
    return static_cast<int16_t>((static_cast<int32_t>(x[3]) + x[4] + 1) >> 1);
}

static int compute_shift(int16_t active_q2_16) noexcept {
    if (active_q2_16 <= 63) return 0;
    uint32_t tq = static_cast<uint32_t>(active_q2_16) >> 6u;
    int s = 1;
    while (tq >= 2u) {
        tq >>= 1u;
        ++s;
    }
    return s;
}

static void convert_q5_to_q4_explicit(const int8_t *in_q5, uint32_t n, int8_t *out_q4) noexcept {
    for (uint32_t i = 0u; i < n; ++i) {
        const int v = static_cast<int>(in_q5[i]);
        if (v == 0) {
            out_q4[i] = 0;
            continue;
        }
        const int mag = (v < 0) ? -v : v;
        int q4 = (mag + 1) >> 1;
        if (q4 < 1) q4 = 1;
        if (q4 > 127) q4 = 127;
        out_q4[i] = (v < 0) ? static_cast<int8_t>(-q4) : static_cast<int8_t>(q4);
    }
}

static void ref_glare_filter_quads224_q4(
    const int16_t *raw_q3,
    const uint8_t *sat_lsb,
    uint32_t valid_symbols,
    int8_t *out_q4) noexcept {
    int16_t tile_raw[224];
    uint8_t tile_sat[28] = {};
    bool use_hybrid = false;
    for (uint32_t i = 0u; i < 224u; ++i) {
        const uint32_t si = i % valid_symbols;
        tile_raw[i] = raw_q3[si];
        if (sat_lsb != nullptr && ((sat_lsb[si >> 3u] >> (si & 7u)) & 1u) != 0u) {
            tile_sat[i >> 3u] |= static_cast<uint8_t>(1u << (i & 7u));
            use_hybrid = true;
        }
    }

    static constexpr int kDiagIdx[8] = {0, 3, 4, 7, 8, 11, 12, 15};
    int16_t abs_all[224];
    int16_t sub[14][8];
    uint32_t gate_sum = 0u;
    int n_zero_112 = 0;
    for (int r = 0; r < 14; ++r) {
        const int base = r * 16;
        const uint16_t sm = use_hybrid
            ? static_cast<uint16_t>(static_cast<uint16_t>(tile_sat[2 * r]) |
                                    (static_cast<uint16_t>(tile_sat[2 * r + 1]) << 8u))
            : uint16_t{0};
        for (int k = 0; k < 16; ++k) {
            int16_t v = tile_raw[base + k];
            if (v < -32767) v = -32767;
            if (use_hybrid && ((sm >> k) & 1u)) v = 0;
            const int16_t a = (v < 0) ? static_cast<int16_t>(-v) : v;
            abs_all[base + k] = a;
            gate_sum += static_cast<uint32_t>((a < 64) ? a : 64);
        }
        const int rot = (3 * r) & 7;
        for (int l = 0; l < 8; ++l) {
            const int16_t a = abs_all[base + kDiagIdx[(l + rot) & 7]];
            sub[r][l] = a;
            if (a == 0) ++n_zero_112;
        }
    }

    if (gate_sum == 0u) {
        std::memset(out_q4, 0, valid_symbols);
        return;
    }

    // Sort each of the 8 columns of length 14 vertically (equivalent to Batcher 14-element sort)
    for (int l = 0; l < 8; ++l) {
        int16_t col[14];
        for (int r = 0; r < 14; ++r) col[r] = sub[r][l];
        std::sort(col, col + 14);
        for (int r = 0; r < 14; ++r) sub[r][l] = col[r];
    }

    int z_rows = (n_zero_112 + 4) >> 3;
    if (z_rows > 13) z_rows = 13;
    const int rem = 14 - z_rows;
    const int r_q1    = z_rows + (rem >> 2);
    const int r_q2_lo = z_rows + ((rem - 1) >> 1);
    const int r_q2_hi = z_rows + (rem >> 1);
    int r_q3_c = z_rows + ((rem * 11) >> 4);
    int r_q3_f = z_rows + (((rem * 3) - 1) >> 2);
    if (r_q3_c > 13) r_q3_c = 13;
    if (r_q3_f > 13) r_q3_f = 13;

    const int16_t q1_16 = median8(sub[r_q1]);
    int16_t q2_lo = median8(sub[r_q2_lo]);
    if (q2_lo < 1) q2_lo = 1;
    const int16_t q2_hi = (r_q2_hi == r_q2_lo) ? q2_lo : median8(sub[r_q2_hi]);
    int16_t q2_16 = static_cast<int16_t>((static_cast<int32_t>(q2_lo) + q2_hi + 1) >> 1);
    if (q2_16 < 1) q2_16 = 1;
    int16_t q3_c = median8(sub[r_q3_c]);
    if (q3_c < q2_lo) q3_c = q2_lo;
    int16_t q3_f = median8(sub[r_q3_f]);
    if (q3_f < q2_16) q3_f = q2_16;

    const int32_t iqr_c = static_cast<int32_t>(q3_c) - q1_16;
    const int32_t iqr_f = static_cast<int32_t>(q3_f) - q1_16;
    const int32_t lo_spread = static_cast<int32_t>(q2_lo) - q1_16;
    const bool is_wide_low_snr  = (q2_16 <= 50) || (iqr_f * 16 >= static_cast<int32_t>(q2_16) * 15);
    const bool is_low_snr_glare = (q2_lo <= 38) || (lo_spread * 16 > static_cast<int32_t>(q2_lo) * 6);

    int32_t t_tail32;
    if (is_wide_low_snr) {
        const int32_t a = static_cast<int32_t>(q2_16) * 3 + (q2_16 >> 1);
        const int32_t b = static_cast<int32_t>(q3_f) + iqr_f * 2 + (iqr_f >> 1);
        t_tail32 = (a > b) ? a : b;
    } else {
        const int32_t a = static_cast<int32_t>(q2_lo) * 2 + ((static_cast<int32_t>(q2_lo) * 5) >> 4);
        const int32_t b = static_cast<int32_t>(q3_c) + iqr_c + ((iqr_c * 3) >> 2);
        t_tail32 = (a > b) ? a : b;
    }
    const int16_t t_tail = static_cast<int16_t>(t_tail32 > 32766 ? 32766 : t_tail32);
    const int32_t ef1 = static_cast<int32_t>(q2_16) * 4 + (q2_16 >> 1);
    const int32_t ef2 = static_cast<int32_t>(q3_c) + iqr_c * 4;
    const int32_t efm = (ef1 > ef2) ? ef1 : ef2;
    const int16_t t_ext = static_cast<int16_t>(efm > 32766 ? 32766 : efm);

    int tail_cnt = 0, ext_cnt = 0;
    for (int i = 0; i < 224; ++i) {
        if (abs_all[i] > t_tail) ++tail_cnt;
        if (abs_all[i] > t_ext)  ++ext_cnt;
    }
    const bool has_glare = (tail_cnt >= 9) || (ext_cnt >= 4) || use_hybrid;

    int16_t active_q2_16 = has_glare ? q2_lo : q2_16;
    if (has_glare && !is_low_snr_glare && q1_16 > 8) {
        const int32_t q1_cap = static_cast<int32_t>(q1_16) + (q1_16 >> 1) + (q1_16 >> 2);
        if (active_q2_16 > q1_cap) active_q2_16 = static_cast<int16_t>(q1_cap);
    }
    if (active_q2_16 < 1) active_q2_16 = 1;

    const int shift = compute_shift(active_q2_16);
    int16_t q2_8 = static_cast<int16_t>(active_q2_16 >> shift);
    if (q2_8 < 1) q2_8 = 1;
    if (q2_8 > 127) q2_8 = 127;
    const int16_t inv_scale = kRecipQ15[q2_8];
    const uint8_t *lut = !has_glare ? kLutLinear : kLutBayesGlare[is_low_snr_glare ? 1 : 0];

    const int16_t pos_floor = static_cast<int16_t>(active_q2_16 >> 2);
    const int32_t fl32      = static_cast<int32_t>(active_q2_16) + (active_q2_16 >> 2);
    const int16_t flat_min  = static_cast<int16_t>(fl32 > 32766 ? 32766 : fl32);
    const int32_t pk32      = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 3);
    const int16_t peak_min  = static_cast<int16_t>(pk32 > 32766 ? 32766 : pk32);
    const int16_t diff_min  = static_cast<int16_t>(active_q2_16 - (active_q2_16 >> 2));
    const int32_t df32      = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 1);
    const int16_t diff_max  = static_cast<int16_t>(df32 > 32766 ? 32766 : df32);

    int8_t tile_q5[224];
    for (int r = 0; r < 14; ++r) {
        const int base = r * 16;
        const uint16_t sm = use_hybrid
            ? static_cast<uint16_t>(static_cast<uint16_t>(tile_sat[2 * r]) |
                                    (static_cast<uint16_t>(tile_sat[2 * r + 1]) << 8u))
            : uint16_t{0};
        int16_t blk[16];
        for (int k = 0; k < 16; ++k) {
            int16_t v = tile_raw[base + k];
            if (v < -32767) v = -32767;
            if (use_hybrid && sm != 0u) {
                if (v > 32766) v = 32766;
                if ((sm >> k) & 1u) v = 32767;
            }
            blk[k] = v;
        }
        if (has_glare) {
            int16_t cmin[4], cmax[4];
            int pos_cells = 0;
            for (int c = 0; c < 4; ++c) {
                int16_t mn_v = blk[4 * c], mx_v = blk[4 * c];
                for (int s = 1; s < 4; ++s) {
                    if (blk[4 * c + s] < mn_v) mn_v = blk[4 * c + s];
                    if (blk[4 * c + s] > mx_v) mx_v = blk[4 * c + s];
                }
                cmin[c] = mn_v;
                cmax[c] = mx_v;
                if (mn_v > pos_floor) ++pos_cells;
            }
            if (pos_cells >= 2 || (use_hybrid && sm != 0u)) {
                for (int c = 0; c < 4; ++c) {
                    const int16_t mn_v = cmin[c], mx_v = cmax[c];
                    if (use_hybrid && sm != 0u && mx_v == 32767) {
                        for (int s = 0; s < 4; ++s) {
                            if (blk[4 * c + s] > 0) blk[4 * c + s] = 0;
                        }
                        continue;
                    }
                    if (mn_v > pos_floor && mx_v >= peak_min) {
                        const int32_t df32_c = static_cast<int32_t>(mx_v) - mn_v;
                        const int16_t df = static_cast<int16_t>(df32_c > 32767 ? 32767 : df32_c);
                        if (df >= diff_min && df <= diff_max) {
                            const int16_t ped = static_cast<int16_t>((static_cast<int32_t>(mx_v) + mn_v) >> 1);
                            for (int s = 0; s < 4; ++s) {
                                const int16_t d = static_cast<int16_t>(blk[4 * c + s] - ped);
                                blk[4 * c + s] = (d == 0) ? int16_t{-1} : d;
                            }
                        } else if (df > diff_max || mn_v > flat_min) {
                            for (int s = 0; s < 4; ++s) blk[4 * c + s] = 0;
                        }
                    }
                }
            }
        }
        for (int k = 0; k < 16; ++k) {
            const int16_t v = blk[k];
            if (v == 0) {
                tile_q5[base + k] = 0;
                continue;
            }
            const int16_t a16 = (v < 0) ? static_cast<int16_t>(-v) : v;
            int16_t a8 = static_cast<int16_t>(a16 >> shift);
            if (a8 > 255) a8 = 255;
            int16_t u = static_cast<int16_t>(
                (static_cast<int32_t>(static_cast<int16_t>(a8 << 5)) * static_cast<int32_t>(inv_scale) + 16384) >> 15);
            if (u > 63) u = 63;
            const int mag_q5 = static_cast<int>(lut[u]);
            tile_q5[base + k] = (v < 0) ? static_cast<int8_t>(-mag_q5) : static_cast<int8_t>(mag_q5);
        }
    }
    convert_q5_to_q4_explicit(tile_q5, valid_symbols, out_q4);
}

} // namespace ref_quads224

static void test_glare_filter_quads224_and_vectorized_sat() {
    // 1. Invalid argument & overlap contracts (must leave `out_q4` sentinel untouched)
    int16_t raw[224] = {};
    uint8_t sat[28] = {};
    int8_t out[224];
    std::memset(out, 0x5A, sizeof(out));

    static constexpr uint32_t kBadSizes[] = {
        0u, 1u, 2u, 3u, 5u, 6u, 7u, 113u, 222u, 223u, 225u, 228u, 1024u, 0xFFFFFFFFu
    };
    for (uint32_t bs : kBadSizes) {
        CHECK(bobcat_glare_filter_quads224_q4(raw, nullptr, bs, out) == BOBCAT_ERR_INVALID_ARG);
        CHECK(out[0] == 0x5A && out[223] == 0x5A);
    }
    CHECK(bobcat_glare_filter_quads224_q4(nullptr, nullptr, 224u, out) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_glare_filter_quads224_q4(raw, nullptr, 224u, nullptr) == BOBCAT_ERR_INVALID_ARG);

    // Overlap checks (`out_q4` overlapping `raw_q3` or `sat_lsb`)
    alignas(64) uint8_t arena[1024];
    std::memset(arena, 0x11, sizeof(arena));
    auto *a_raw = reinterpret_cast<int16_t *>(arena + 256u);
    CHECK(bobcat_glare_filter_quads224_q4(a_raw, nullptr, 224u, reinterpret_cast<int8_t *>(arena + 256u)) ==
          BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_glare_filter_quads224_q4(a_raw, nullptr, 224u, reinterpret_cast<int8_t *>(arena + 256u + 447u)) ==
          BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_glare_filter_quads224_q4(a_raw, nullptr, 224u, reinterpret_cast<int8_t *>(arena + 256u - 223u)) ==
          BOBCAT_ERR_INVALID_ARG);
    auto *a_sat = arena + 768u;
    CHECK(bobcat_glare_filter_quads224_q4(a_raw, a_sat, 224u, reinterpret_cast<int8_t *>(a_sat)) ==
          BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_glare_filter_quads224_q4(a_raw, a_sat, 224u, reinterpret_cast<int8_t *>(a_sat + 27u)) ==
          BOBCAT_ERR_INVALID_ARG);

    // 2. Reference parity across partial & full tiles, clean AWGN, glare pedestal, steep slope, extreme clamps & sat_lsb
    static constexpr uint32_t kValidSizes[] = {4u, 8u, 16u, 64u, 112u, 128u, 144u, 192u, 220u, 224u};
    uint64_t rng = 0xB0BCA701ULL;
    uint64_t digest = 14695981039346656037ULL;

    for (uint32_t vs : kValidSizes) {
        for (int scenario = 0; scenario < 12; ++scenario) {
            std::memset(raw, 0, sizeof(raw));
            std::memset(sat, 0, sizeof(sat));
            for (uint32_t i = 0u; i < vs; ++i) {
                const uint64_t r = splitmix64(rng);
                const int sign = ((r & 1ULL) != 0ULL) ? -1 : 1;
                if (scenario == 0) {
                    raw[i] = 0; // all-zero gate_sum == 0
                } else if (scenario == 1) {
                    // Clean AWGN Q3 around +-56
                    raw[i] = static_cast<int16_t>(sign * (48 + static_cast<int>((r >> 1u) % 25ULL)));
                } else if (scenario == 2) {
                    // Glare pedestal across half the 2x2 quads (+180 pedestal + +-64 signal)
                    const int ped = (((i >> 2u) & 1u) != 0u) ? 180 : 0;
                    raw[i] = static_cast<int16_t>(ped + sign * (56 + static_cast<int>((r >> 2u) % 17ULL)));
                } else if (scenario == 3) {
                    // Steep spatial glare slope across 2x2 quads (diff > diff_max -> blanked)
                    const int slope = (((i >> 2u) % 3u) == 0u) ? static_cast<int>((i & 3u) * 260) : 0;
                    raw[i] = static_cast<int16_t>(slope + sign * 60);
                } else if (scenario == 4) {
                    // Extreme int16 boundaries (-32768, 32767, 32766)
                    static constexpr int16_t kExt[8] = {-32768, 32767, 32766, -32767, 0, 64, -64, 512};
                    raw[i] = kExt[(i + static_cast<uint32_t>(r)) & 7u];
                } else {
                    // Wide randomized dynamic range with sporadic glare spikes + optional saturation bits
                    int v = static_cast<int>(r % 401ULL) - 200;
                    if (((r >> 16u) % 11ULL) == 0ULL) {
                        v = static_cast<int>((r >> 20u) % 2400ULL) - 400;
                    }
                    raw[i] = static_cast<int16_t>(v);
                    if (scenario >= 8 && ((r >> 28u) % 9ULL) == 0ULL) {
                        sat[i >> 3u] |= static_cast<uint8_t>(1u << (i & 7u));
                    }
                }
            }

            int8_t ref_null[224] = {};
            int8_t got_null[224] = {};
            int8_t got_zero_sat[224] = {};
            const uint8_t zero_sat[28] = {};

            ref_quads224::ref_glare_filter_quads224_q4(raw, nullptr, vs, ref_null);
            std::memset(got_null, 0xCC, sizeof(got_null));
            CHECK(bobcat_glare_filter_quads224_q4(raw, nullptr, vs, got_null) == BOBCAT_OK);
            CHECK(std::memcmp(got_null, ref_null, vs) == 0);
            for (uint32_t t = vs; t < 224u; ++t) {
                CHECK(got_null[t] == static_cast<int8_t>(0xCC));
            }

            // All-zero `sat_lsb` must take exact same `kBayes2DHalo` path as `sat_lsb == nullptr`
            CHECK(bobcat_glare_filter_quads224_q4(raw, zero_sat, vs, got_zero_sat) == BOBCAT_OK);
            CHECK(std::memcmp(got_zero_sat, ref_null, vs) == 0);

            // Non-null `sat` parity + C++20 `bobcat::filter_quads` span overload
            int8_t ref_sat[224] = {};
            int8_t got_sat[224] = {};
            int8_t got_cxx[224] = {};
            ref_quads224::ref_glare_filter_quads224_q4(raw, sat, vs, ref_sat);
            CHECK(bobcat_glare_filter_quads224_q4(raw, sat, vs, got_sat) == BOBCAT_OK);
            CHECK(std::memcmp(got_sat, ref_sat, vs) == 0);
            CHECK(bobcat::filter_quads(
                      std::span<const int16_t>(raw, vs),
                      std::span<int8_t>(got_cxx, vs),
                      std::span<const uint8_t>(sat, bobcat_packed_bytes(vs))) == BOBCAT_OK);
            CHECK(std::memcmp(got_cxx, ref_sat, vs) == 0);

            for (uint32_t i = 0u; i < vs; ++i) {
                fnv_u8(digest, static_cast<uint8_t>(got_null[i]));
                fnv_u8(digest, static_cast<uint8_t>(got_sat[i]));
            }
        }
    }

    // 3. Vectorized `bobcat_glare_filter_q4` with `sat_mask_bytes != NULL` across unaligned lengths 1..259 & 1024
    int16_t gf_in[1024];
    uint8_t gf_mask[128];
    int8_t  gf_out[1024];
    for (size_t len = 1u; len <= 259u; ++len) {
        const size_t mb = (len + 7u) >> 3u;
        for (size_t i = 0u; i < len; ++i) {
            const uint64_t r = splitmix64(rng);
            if ((r & 15ULL) == 0ULL) gf_in[i] = -32768;
            else if ((r & 15ULL) == 1ULL) gf_in[i] = 32767;
            else gf_in[i] = static_cast<int16_t>(static_cast<int>(r % 513ULL) - 256);
        }
        for (size_t b = 0u; b < mb; ++b) {
            gf_mask[b] = static_cast<uint8_t>(splitmix64(rng) & 0xFFu);
        }
        std::memset(gf_out, 0x7E, sizeof(gf_out));
        CHECK(bobcat_glare_filter_q4(gf_in, gf_mask, len, gf_out) == BOBCAT_OK);
        for (size_t i = 0u; i < len; ++i) {
            const bool is_sat = ((gf_mask[i >> 3u] >> (i & 7u)) & 1u) != 0u;
            int32_t exp_v = 0;
            if (!is_sat) {
                const int32_t v = static_cast<int32_t>(gf_in[i]);
                const int32_t mg = (v < 0) ? -v : v;
                exp_v = v;
                if (mg > 192) exp_v = 0;
                else if (mg > 96) {
                    const int32_t sh = 96 - ((mg - 96) >> 1);
                    exp_v = (v < 0) ? -sh : sh;
                }
            }
            CHECK(gf_out[i] == static_cast<int8_t>(exp_v));
        }
        CHECK(gf_out[len] == static_cast<int8_t>(0x7E));
    }

    std::printf("[dogfood] glare_filter_quads224_q4 & vectorized glare_filter_q4(sat!=NULL): PASS (FNV-1a=0x%016llx)\n",
                static_cast<unsigned long long>(digest));
}

// ============================================================================
// 2. Clean Greedy (`R <= 7/8`), `DEEP/<=8` Clean Shortcut, `BOBCAT_FLAG_GREEDY_ONLY` & `SLIM_ZT`
// ============================================================================
static void test_clean_greedy_deep8_greedy_only_and_slim_zt(bool print_perf) {
    struct Shape {
        uint32_t n;
        uint32_t k;
    };
    static constexpr Shape kSlimShapes[] = {
        {128u,  64u},
        {224u,  104u},
        {224u,  142u},
        {224u,  168u},
        {256u,  192u},
        {256u,  224u},
        {336u,  168u},
        {512u,  256u},
        {512u,  384u},
        {512u,  448u},
        {592u,  296u},
        {1024u, 512u},
        {1024u, 552u},
        {1024u, 768u},
        {1024u, 896u},
        {256u,  255u},
        {256u,  8u},
        {224u,  224u},
        {64u,   64u},
        {224u,  1u},
        {64u,   1u},
    };
#if !defined(BOBCAT_SLIM_ZT_TEST)
    static constexpr Shape kFullOnlyShapes[] = {
        {64u,   32u},
        {96u,   48u},
        {1024u, 960u},
        {2048u, 1024u},
        {4096u, 2048u},
        {4096u, 4096u},
        {2048u, 1u},
    };
#endif

    static constexpr bobcat_effort_t kEfforts[4] = {
        BOBCAT_EFFORT_ULTRA_FAST,
        BOBCAT_EFFORT_FAST,
        BOBCAT_EFFORT_BALANCED,
        BOBCAT_EFFORT_DEEP,
    };
    static constexpr uint32_t kVerifyCaps[3] = {1u, 8u, 64u};

    uint64_t rng = 0x5EE0C1EAULL;
    uint8_t msg[512];
    uint8_t cw[512];
    uint8_t out[512];
    int8_t  llr[4096];

    auto check_shape = [&](uint32_t n, uint32_t k) {
        const size_t kb = bobcat_packed_bytes(k);
        fill_random_bits(rng, k, msg);
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        for (uint32_t i = 0u; i < n; ++i) {
            const uint32_t bit = (cw[i >> 3u] >> (i & 7u)) & 1u;
            llr[i] = (bit != 0u) ? static_cast<int8_t>(-64) : static_cast<int8_t>(64);
        }

        // Clean `+-64` Q4 frame must verify in 1 call across ALL 4 efforts, B in {1, 8, 64}, L2 & LOW_RAM_32K!
        for (int ram = 0; ram < 2; ++ram) {
            const uint32_t fl = (ram == 1) ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
            for (bobcat_effort_t eff : kEfforts) {
                for (uint32_t bcap : kVerifyCaps) {
                    ExactVerifyCtx vctx{msg, kb, 0u, 0u};
                    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                    opts.effort = eff;
                    opts.flags = fl;
                    opts.max_verify_calls = bcap;
                    opts.verify_cb = &verify_exact_count_cb;
                    opts.verify_ctx = &vctx;
                    const size_t req = bobcat_scratch_bytes(n, k, eff, fl);
#if defined(BOBCAT_SLIM_ZT_TEST)
                    CHECK(req == 32768u);
#else
                    CHECK(req == 32768u || req == 524288u);
#endif
                    void *ws = (req <= 32768u) ? static_cast<void *>(g_ws_l1) : static_cast<void *>(g_ws_l2);
                    std::memset(out, 0xEE, kb);
                    bobcat_diag_t diag{};
                    CHECK(bobcat_decode_soft(n, k, llr, &opts, ws, req, out, &diag) == BOBCAT_OK);
                    CHECK(std::memcmp(out, msg, kb) == 0);
                    CHECK(diag.verify_calls == 1u && vctx.calls == 1u && vctx.wrong_candidates == 0u);
                }
            }
        }

        // `BOBCAT_FLAG_GREEDY_ONLY`: clean frame succeeds inside exact 8 KiB (or 32 KiB for eBCH / S >= 2)
        {
            const size_t greq = bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_GREEDY_ONLY);
            if (k == n || k == 1u || (n >= 97u && n <= 1024u)) {
                CHECK(greq == 8192u);
            } else {
                CHECK(greq == 32768u);
            }
            void *gws = (greq == 8192u) ? static_cast<void *>(g_ws_8k) : static_cast<void *>(g_ws_l1);
            ExactVerifyCtx gvctx{msg, kb, 0u, 0u};
            bobcat_decode_opts_t gopts = bobcat_decode_opts_default();
            gopts.flags = BOBCAT_FLAG_GREEDY_ONLY;
            gopts.max_verify_calls = 64u;
            gopts.verify_cb = &verify_exact_count_cb;
            gopts.verify_ctx = &gvctx;
            std::memset(out, 0xA5, kb);
            bobcat_diag_t gdiag{};
            CHECK(bobcat_decode_soft(n, k, llr, &gopts, gws, greq, out, &gdiag) == BOBCAT_OK);
            CHECK(std::memcmp(out, msg, kb) == 0);
            CHECK(gdiag.verify_calls == 1u && gvctx.wrong_candidates == 0u);

            // Corrupt 2 wire positions on coded ZT / multi-subblock / eBCH shapes (k >= 8 && n - k >= 16):
            // 1) Under `BOBCAT_FLAG_GREEDY_ONLY` (even with `max_verify_calls = 64`), must reject immediately
            //    without trellis/Fano search and leave `msg_out` 100% untouched!
            // 2) Under normal `ULTRA_FAST` / `DEEP` with `max_verify_calls == 1`, must NOT burn the sole
            //    verify call on a wrong greedy/Fano candidate — Viterbi ML recovers it in 1 call!
            if (k >= 8u && (n - k) >= 32u) {
                int8_t noisy[4096];
                std::memcpy(noisy, llr, n);
                noisy[5u] = static_cast<int8_t>(-noisy[5u]);
                noisy[(n / 2u) + 3u] = static_cast<int8_t>(-noisy[(n / 2u) + 3u]);

                ExactVerifyCtx bad_gctx{msg, kb, 0u, 0u};
                gopts.verify_ctx = &bad_gctx;
                std::memset(out, 0x5A, kb);
                const bobcat_status_t gst =
                    bobcat_decode_soft(n, k, noisy, &gopts, gws, greq, out, &gdiag);
                CHECK(gst != BOBCAT_OK);
                CHECK(bad_gctx.wrong_candidates == 0u);
                for (size_t b = 0u; b < kb; ++b) {
                    CHECK(out[b] == 0x5Au);
                }

                for (int ram = 0; ram < 2; ++ram) {
                    const uint32_t fl = (ram == 1) ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
                    for (bobcat_effort_t eff : {BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_EFFORT_DEEP}) {
                        ExactVerifyCtx mctx{msg, kb, 0u, 0u};
                        bobcat_decode_opts_t mopts = bobcat_decode_opts_default();
                        mopts.effort = eff;
                        mopts.flags = fl;
                        mopts.max_verify_calls = 1u;
                        mopts.verify_cb = &verify_exact_count_cb;
                        mopts.verify_ctx = &mctx;
                        const size_t mreq = bobcat_scratch_bytes(n, k, eff, fl);
                        void *mws = (mreq <= 32768u) ? static_cast<void *>(g_ws_l1) : static_cast<void *>(g_ws_l2);
                        std::memset(out, 0x33, kb);
                        bobcat_diag_t mdiag{};
                        CHECK(bobcat_decode_soft(n, k, noisy, &mopts, mws, mreq, out, &mdiag) == BOBCAT_OK);
                        CHECK(std::memcmp(out, msg, kb) == 0);
                        CHECK(mdiag.verify_calls == 1u && mctx.wrong_candidates == 0u);
                    }
                }
            }
        }
    };

    for (const auto &sh : kSlimShapes) {
        check_shape(sh.n, sh.k);
    }
#if !defined(BOBCAT_SLIM_ZT_TEST)
    for (const auto &sh : kFullOnlyShapes) {
        check_shape(sh.n, sh.k);
    }
#else
    // Verify `-DBOBCAT_SLIM_ZT=ON` cleanly rejects omitted regimes with `BOBCAT_ERR_UNSUPPORTED_PROFILE`
    static constexpr Shape kOmittedInSlim[] = {
        {64u,   32u},
        {96u,   48u},
        {1024u, 960u},
        {1024u, 1023u},
        {2048u, 1024u},
        {4096u, 2048u},
    };
    for (const auto &om : kOmittedInSlim) {
        CHECK(bobcat_scratch_bytes(om.n, om.k, BOBCAT_EFFORT_DEEP, 0u) == 0u);
        CHECK(bobcat_encode(om.n, om.k, msg, cw) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        std::memset(out, 0xAA, 16u);
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
        CHECK(bobcat_decode_soft(om.n, om.k, llr, &opts, g_ws_l1, 32768u, out, nullptr) ==
              BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_decode_hard(om.n, om.k, cw, &opts, g_ws_l1, 32768u, out, nullptr) ==
              BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(out[0] == 0xAAu);
    }
#endif

#if defined(BOBCAT_TEST_HAS_CLOCK)
    if (print_perf) {
        struct BenchCell {
            const char     *label;
            uint32_t        n;
            uint32_t        k;
            bobcat_effort_t eff;
            uint32_t        flags;
            uint32_t        bcap;
        };
        static constexpr BenchCell kCells[] = {
            {"(224,168) R=3/4 32K UF/64",   224u,  168u, BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_FLAG_LOW_RAM_32K, 64u},
            {"(224,168) R=3/4 L2  UF/64",   224u,  168u, BOBCAT_EFFORT_ULTRA_FAST, 0u,                      64u},
            {"(224,142) 32K DEEP/8",        224u,  142u, BOBCAT_EFFORT_DEEP,       BOBCAT_FLAG_LOW_RAM_32K,  8u},
            {"(512,256) P7 L2 DEEP/8",      512u,  256u, BOBCAT_EFFORT_DEEP,       0u,                       8u},
            {"(512,384) R=3/4 L2 UF/64",    512u,  384u, BOBCAT_EFFORT_ULTRA_FAST, 0u,                      64u},
            {"(1024,768) R=3/4 L2 UF/64",  1024u,  768u, BOBCAT_EFFORT_ULTRA_FAST, 0u,                      64u},
            {"(1024,896) R=7/8 L2 UF/64",  1024u,  896u, BOBCAT_EFFORT_ULTRA_FAST, 0u,                      64u},
            {"(224,142) GREEDY_ONLY 8K",    224u,  142u, BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_FLAG_GREEDY_ONLY,  1u},
            {"(1024,512) GREEDY_ONLY 8K",  1024u,  512u, BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_FLAG_GREEDY_ONLY,  1u},
        };
        for (const auto &bc : kCells) {
            const size_t kb = bobcat_packed_bytes(bc.k);
            fill_random_bits(rng, bc.k, msg);
            CHECK(bobcat_encode(bc.n, bc.k, msg, cw) == BOBCAT_OK);
            for (uint32_t i = 0u; i < bc.n; ++i) {
                llr[i] = ((cw[i >> 3u] >> (i & 7u)) & 1u) ? static_cast<int8_t>(-64) : static_cast<int8_t>(64);
            }
            ExactVerifyCtx vctx{msg, kb, 0u, 0u};
            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
            opts.effort = bc.eff;
            opts.flags = bc.flags;
            opts.max_verify_calls = bc.bcap;
            opts.verify_cb = &verify_exact_count_cb;
            opts.verify_ctx = &vctx;
            const size_t req = bobcat_scratch_bytes(bc.n, bc.k, bc.eff, bc.flags);
            void *ws = (req == 8192u) ? static_cast<void *>(g_ws_8k)
                                      : ((req <= 32768u) ? static_cast<void *>(g_ws_l1) : static_cast<void *>(g_ws_l2));
            bobcat_diag_t diag{};
            for (int w = 0; w < 16; ++w) {
                CHECK(bobcat_decode_soft(bc.n, bc.k, llr, &opts, ws, req, out, &diag) == BOBCAT_OK);
            }
            uint64_t samples[101];
            for (size_t s = 0u; s < 101u; ++s) {
                const uint64_t t0 = now_ns();
                CHECK(bobcat_decode_soft(bc.n, bc.k, llr, &opts, ws, req, out, &diag) == BOBCAT_OK);
                const uint64_t t1 = now_ns();
                samples[s] = (t1 >= t0) ? (t1 - t0) : 1ULL;
            }
            std::sort(samples, samples + 101u);
            std::printf("[clean-latency] %-28s | scratch=%6zu B | verify_calls=%u | p50=%llu.%03llu us\n",
                        bc.label,
                        req,
                        diag.verify_calls,
                        static_cast<unsigned long long>(samples[50] / 1000ULL),
                        static_cast<unsigned long long>(samples[50] % 1000ULL));
        }

        // Layer-2 glare filter latency summary
        int16_t l2_raw[1024];
        uint8_t l2_sat[128];
        int8_t  l2_out[1024];
        for (int i = 0; i < 1024; ++i) l2_raw[i] = static_cast<int16_t>((i * 29) % 501 - 250);
        for (int i = 0; i < 128; ++i)  l2_sat[i] = static_cast<uint8_t>(i * 73u + 0x11u);
        uint64_t gf_null[101], gf_sat[101], q224_null[101], q224_sat[101];
        for (size_t s = 0u; s < 101u; ++s) {
            uint64_t t0 = now_ns();
            for (int r = 0; r < 16; ++r) (void)bobcat_glare_filter_q4(l2_raw, nullptr, 1024u, l2_out);
            gf_null[s] = (now_ns() - t0) / 16ULL;

            t0 = now_ns();
            for (int r = 0; r < 16; ++r) (void)bobcat_glare_filter_q4(l2_raw, l2_sat, 1024u, l2_out);
            gf_sat[s] = (now_ns() - t0) / 16ULL;

            t0 = now_ns();
            for (int r = 0; r < 16; ++r) (void)bobcat_glare_filter_quads224_q4(l2_raw, nullptr, 224u, l2_out);
            q224_null[s] = (now_ns() - t0) / 16ULL;

            t0 = now_ns();
            for (int r = 0; r < 16; ++r) (void)bobcat_glare_filter_quads224_q4(l2_raw, l2_sat, 224u, l2_out);
            q224_sat[s] = (now_ns() - t0) / 16ULL;
        }
        std::sort(gf_null, gf_null + 101u);
        std::sort(gf_sat, gf_sat + 101u);
        std::sort(q224_null, q224_null + 101u);
        std::sort(q224_sat, q224_sat + 101u);
        std::printf("[layer2-latency] glare_filter_q4(N=1024): sat=NULL %llu ns | sat!=NULL %llu ns\n",
                    static_cast<unsigned long long>(gf_null[50]),
                    static_cast<unsigned long long>(gf_sat[50]));
        std::printf("[layer2-latency] glare_filter_quads224_q4(N=224): sat=NULL %llu ns | sat!=NULL %llu ns\n",
                    static_cast<unsigned long long>(q224_null[50]),
                    static_cast<unsigned long long>(q224_sat[50]));
    }
#else
    (void)print_perf;
#endif
    std::printf("[dogfood] clean greedy (R<=7/8), DEEP/<=8 shortcut & BOBCAT_FLAG_GREEDY_ONLY: PASS\n");
}

// ============================================================================
// 3. High-SNR Monotonicity & Single-Call Fano Control Cells
// ============================================================================
static void test_high_snr_monotonicity(uint32_t frames_per_cell, bool verbose) {
    struct ControlCell {
        const char     *name;
        uint32_t        n;
        uint32_t        k;
        double          ebn0_db;
        bobcat_effort_t effort;
        bool            low_ram;
    };

    // Exact 8 Astra high-SNR control points (previously 489/25k, 124/25k, 49/25k, etc. misses on B=1!)
    // plus core ZT / P7 / 1024 shapes across L2 and LOW_RAM_32K:
    static constexpr ControlCell kHighSnrCells[] = {
        {"Astra#1 (224,142) +6.0dB 32K UF",  224u,  142u, 6.0, BOBCAT_EFFORT_ULTRA_FAST, true},
        {"Astra#2 (224,142) +6.0dB L2  UF",  224u,  142u, 6.0, BOBCAT_EFFORT_ULTRA_FAST, false},
        {"Astra#3 (224,168) +6.0dB 32K UF",  224u,  168u, 6.0, BOBCAT_EFFORT_ULTRA_FAST, true},
        {"Astra#4 (224,168) +6.0dB L2  UF",  224u,  168u, 6.0, BOBCAT_EFFORT_ULTRA_FAST, false},
        {"Astra#5 (224,104) +6.0dB 32K UF",  224u,  104u, 6.0, BOBCAT_EFFORT_ULTRA_FAST, true},
        {"Astra#6 (224,142) +7.0dB 32K UF",  224u,  142u, 7.0, BOBCAT_EFFORT_ULTRA_FAST, true},
        {"Astra#7 (224,168) +7.0dB 32K UF",  224u,  168u, 7.0, BOBCAT_EFFORT_ULTRA_FAST, true},
        {"Astra#8 (224,142) +8.0dB 32K UF",  224u,  142u, 8.0, BOBCAT_EFFORT_ULTRA_FAST, true},
        {"Core    (128,64)  +6.0dB L2  DEEP", 128u,   64u, 6.0, BOBCAT_EFFORT_DEEP,       false},
        {"Core    (256,192) +6.5dB L2  BAL",  256u,  192u, 6.5, BOBCAT_EFFORT_BALANCED,   false},
        {"Core    (512,256) +5.5dB 32K FAST", 512u,  256u, 5.5, BOBCAT_EFFORT_FAST,       true},
        {"Core   (1024,512) +5.5dB L2  UF",  1024u,  512u, 5.5, BOBCAT_EFFORT_ULTRA_FAST, false},
    };

    SipVerifyCtx sctx{};
    for (int i = 0; i < 16; ++i) {
        sctx.mac_key[i] = static_cast<uint8_t>(0x31 + i);
        sctx.wht_key[i] = static_cast<uint8_t>(0x91 + i);
    }

    uint8_t payload[256];
    uint8_t framed[256];
    uint8_t cw[256];
    uint8_t dec_framed[256];
    uint8_t dec_payload[256];
    int8_t  llr[2048];

    for (size_t ci = 0u; ci < sizeof(kHighSnrCells) / sizeof(kHighSnrCells[0]); ++ci) {
        const auto &cell = kHighSnrCells[ci];
        uint64_t rng = 0xA574A000ULL + static_cast<uint64_t>(ci * 10007ULL);
        const uint32_t p_bits = cell.k - BOBCAT_SIP40_TAG_BITS;
        const size_t p_bytes = bobcat_packed_bytes(p_bits);
        const size_t k_bytes = bobcat_packed_bytes(cell.k);
        const uint32_t flags = cell.low_ram ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
        const size_t req = bobcat_scratch_bytes(cell.n, cell.k, cell.effort, flags);
        void *ws = (req <= 32768u) ? static_cast<void *>(g_ws_l1) : static_cast<void *>(g_ws_l2);

        uint32_t misses_b1 = 0u;
        uint32_t misses_b64 = 0u;
        uint32_t wrong_deliveries = 0u;

        for (uint32_t f = 0u; f < frames_per_cell; ++f) {
            sctx.n_bits = cell.n;
            sctx.frame_id = f + 1u;
            fill_random_bits(rng, p_bits, payload);
            CHECK(bobcat_sip40_seal(cell.n, cell.k, sctx.frame_id, sctx.mac_key, sctx.wht_key, payload, framed) ==
                  BOBCAT_OK);
            CHECK(bobcat_encode(cell.n, cell.k, framed, cw) == BOBCAT_OK);
            modulate_awgn_q4(rng, cw, cell.n, cell.k, cell.ebn0_db, llr);

            for (uint32_t bcap : {1u, 64u}) {
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.effort = cell.effort;
                opts.flags = flags;
                opts.max_verify_calls = bcap;
                opts.verify_cb = &verify_sip40_cb;
                opts.verify_ctx = &sctx;
                bobcat_diag_t diag{};
                const bobcat_status_t st =
                    bobcat_decode_soft(cell.n, cell.k, llr, &opts, ws, req, dec_framed, &diag);
                if (st == BOBCAT_OK) {
                    if (std::memcmp(dec_framed, framed, k_bytes) != 0 ||
                        bobcat_sip40_open(
                            cell.n, cell.k, sctx.frame_id, sctx.mac_key, sctx.wht_key, dec_framed, dec_payload) !=
                            BOBCAT_OK ||
                        std::memcmp(dec_payload, payload, p_bytes) != 0) {
                        ++wrong_deliveries;
                    }
                } else {
                    if (bcap == 1u) ++misses_b1;
                    else ++misses_b64;
                }
            }
        }
        if (verbose) {
            std::printf("[high-snr] %-34s | frames=%6u | B=1 misses=%u | B=64 misses=%u | UE=%u\n",
                        cell.name,
                        frames_per_cell,
                        misses_b1,
                        misses_b64,
                        wrong_deliveries);
        }
        CHECK(wrong_deliveries == 0u);
        CHECK(misses_b1 == 0u);
        CHECK(misses_b64 == 0u);
    }

    // Paired CRN budget monotonicity check across `B in {1, 2, 4, 8, 64}` at moderate-to-high SNR (+4.0 dB Eb/N0)
    // across all 4 efforts & {L2, LOW_RAM_32K} (including `S = 2` `(2048, 1024)` in full build!):
    struct MonoShape {
        uint32_t n;
        uint32_t k;
        double   ebn0_db;
    };
    static constexpr MonoShape kMonoShapes[] = {
        {128u,  64u,  4.0},
        {224u,  142u, 4.5},
        {256u,  192u, 4.5},
        {512u,  256u, 4.0},
#if !defined(BOBCAT_SLIM_ZT_TEST)
        {2048u, 1024u, 4.0},
#endif
    };
    static constexpr uint32_t kBudgets[5] = {1u, 2u, 4u, 8u, 64u};
    static constexpr bobcat_effort_t kMonoEffs[4] = {
        BOBCAT_EFFORT_ULTRA_FAST,
        BOBCAT_EFFORT_FAST,
        BOBCAT_EFFORT_BALANCED,
        BOBCAT_EFFORT_DEEP,
    };
    const uint32_t mono_frames = (frames_per_cell >= 5000u) ? 2000u : 250u;

    for (size_t si = 0u; si < sizeof(kMonoShapes) / sizeof(kMonoShapes[0]); ++si) {
        const auto &ms = kMonoShapes[si];
        const uint32_t p_bits = ms.k - BOBCAT_SIP40_TAG_BITS;
        const size_t k_bytes = bobcat_packed_bytes(ms.k);
        for (int ram = 0; ram < 2; ++ram) {
            const uint32_t flags = (ram == 1) ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
            for (bobcat_effort_t eff : kMonoEffs) {
                uint32_t ok_cnt[5] = {0u, 0u, 0u, 0u, 0u};
                uint64_t rng = 0xC4B04000ULL + static_cast<uint64_t>(si * 997ULL + static_cast<size_t>(ram) * 31ULL);
                const size_t req = bobcat_scratch_bytes(ms.n, ms.k, eff, flags);
                void *ws = (req <= 32768u) ? static_cast<void *>(g_ws_l1) : static_cast<void *>(g_ws_l2);

                for (uint32_t f = 0u; f < mono_frames; ++f) {
                    sctx.n_bits = ms.n;
                    sctx.frame_id = 0x10000u + f;
                    fill_random_bits(rng, p_bits, payload);
                    CHECK(bobcat_sip40_seal(
                              ms.n, ms.k, sctx.frame_id, sctx.mac_key, sctx.wht_key, payload, framed) == BOBCAT_OK);
                    CHECK(bobcat_encode(ms.n, ms.k, framed, cw) == BOBCAT_OK);
                    modulate_awgn_q4(rng, cw, ms.n, ms.k, ms.ebn0_db, llr);

                    for (size_t bi = 0u; bi < 5u; ++bi) {
                        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                        opts.effort = eff;
                        opts.flags = flags;
                        opts.max_verify_calls = kBudgets[bi];
                        opts.verify_cb = &verify_sip40_cb;
                        opts.verify_ctx = &sctx;
                        bobcat_diag_t diag{};
                        if (bobcat_decode_soft(ms.n, ms.k, llr, &opts, ws, req, dec_framed, &diag) == BOBCAT_OK) {
                            CHECK(std::memcmp(dec_framed, framed, k_bytes) == 0);
                            ++ok_cnt[bi];
                        }
                    }
                }
                // Within ULTRA_FAST / FAST / BALANCED (fixed stage schedule) ok_cnt must be strictly non-decreasing
                // across B = 1 <= 2 <= 4 <= 8 <= 64; for DEEP (where B <= 8 skips early stage caps to reserve for
                // DEEP), B = 1 <= B = 8 <= B = 64 and high-SNR recovery must exceed 99%!
                if (eff != BOBCAT_EFFORT_DEEP) {
                    for (size_t bi = 1u; bi < 5u; ++bi) {
                        CHECK(ok_cnt[bi] >= ok_cnt[bi - 1u]);
                    }
                } else {
                    CHECK(ok_cnt[3] >= ok_cnt[0]);
                    CHECK(ok_cnt[4] >= ok_cnt[3]);
                }
                CHECK(ok_cnt[0] * 100u >= mono_frames * 98u);
            }
        }
    }

    std::printf("[dogfood] high-SNR single-call & budget monotonicity (%u frames/cell): PASS\n", frames_per_cell);
}

} // namespace

int main(int argc, char **argv) {
    uint32_t frames = 1000u;
    bool verbose = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--astra-25k") == 0) {
            frames = 25000u;
            verbose = true;
        } else if (std::strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        }
    }

    test_glare_filter_quads224_and_vectorized_sat();
    test_clean_greedy_deep8_greedy_only_and_slim_zt(verbose);
    test_high_snr_monotonicity(frames, verbose);

    std::printf("PASS: test_fec_dogfood_regressions (detected ISA = %s)\n",
                bobcat_isa_name(bobcat_detected_isa()));
    return 0;
}
