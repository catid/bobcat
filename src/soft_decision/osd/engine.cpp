/*
 * Bobcat (BOBCAT_2.0) — Binary Ordered Statistics Decoding (1995 Fossorier-Lin OSD-0..3) & VTC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "osd/internal.hpp"
#include "osd/omitted.hpp"
#include "core/arena.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/deferred/common_deferred.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

#include <assert.h>
#include <limits.h>
#include <string.h>

#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "Bobcat OSD requires little-endian byte order");
#elif !defined(_WIN32)
#error "Bobcat OSD requires a known little-endian target"
#endif

namespace bobcat::osd {

namespace {

static constexpr uint32_t kOsdVtcGeneration = 0x4F534431u; // "OSD1"

struct LightCandidate {
    int64_t disagree_q8;
    uint32_t producer_ord;
    uint32_t meta; // bits 0..7=weight, 8..15=f0, 16..23=f1, 24..31=f2
};

struct ShortlistEntry {
    int64_t disagree_q8;
    uint32_t producer_ord;
    uint32_t checked;
    uint32_t failed;
    uint8_t cw_msb[64];  // up to 512 bits
    uint8_t msg_msb[16]; // up to 128 bits
};

struct alignas(64) OsdDecodeWorkspace {
    OsdNibbleWorkspace nib;
    alignas(64) uint64_t g_orig[kOsdMaxK][kOsdMaxLimbs];
    alignas(64) uint64_t gu_rows[kOsdMaxK][10]; // [0..7] = G', [8..9] = U
    alignas(64) uint64_t u_mat[kOsdMaxK][kOsdMaxLimbs];
    alignas(64) uint64_t p_rows[kOsdMaxK][kOsdMaxLimbs];
    alignas(64) uint64_t delta0[kOsdMaxLimbs];
    alignas(64) uint64_t hard_limbs[kOsdMaxLimbs];
    alignas(64) uint64_t cw0_limbs[kOsdMaxLimbs];
    alignas(64) uint64_t h_piv_limbs[2];

    int16_t llrs_q8[kOsdMaxN];
    uint16_t mag_q8[kOsdMaxN];
    uint64_t p0_rows[kOsdMaxK];
    uint16_t sorted_cols[kOsdMaxN];
    uint16_t piv_cols[kOsdMaxK];
    uint16_t nonpiv_cols[kOsdMaxN];
    uint8_t is_piv[kOsdMaxN];
    uint16_t piv_mag[kOsdMaxK];
    uint64_t col_blocks[2][kOsdMaxN];
    uint64_t np_blocks[2][kOsdMaxN];
    uint32_t tile_meta[64];

    LightCandidate light_list[BOBCAT_MAX_CANDIDATES];
    ShortlistEntry shortlist[BOBCAT_MAX_CANDIDATES];
    bobcat_candidate_t cands[BOBCAT_MAX_CANDIDATES];
    alignas(64) uint8_t verify_ws[4352];
};
static_assert(sizeof(OsdDecodeWorkspace) <= kOsdNormativeWorkspaceBytes, "OsdDecodeWorkspace exceeds 131072 B");

static inline uint8_t bitrev8(uint8_t b) noexcept {
    b = static_cast<uint8_t>(((b & 0xF0u) >> 4u) | ((b & 0x0Fu) << 4u));
    b = static_cast<uint8_t>(((b & 0xCCu) >> 2u) | ((b & 0x33u) << 2u));
    b = static_cast<uint8_t>(((b & 0xAAu) >> 1u) | ((b & 0x55u) << 1u));
    return b;
}

static inline void fast_pack_limbs_to_msb_bytes(
    const uint64_t *src_limbs,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const size_t out_bytes = packed_bit_bytes(bit_count);
    for (size_t B = 0u; B < out_bytes; ++B) {
        const uint8_t raw = static_cast<uint8_t>((src_limbs[B >> 3u] >> ((B & 7u) * 8u)) & 0xFFu);
        dst_msb[B] = bitrev8(raw);
    }
    const uint32_t rem = bit_count & 7u;
    if (rem != 0u && out_bytes > 0u) {
        dst_msb[out_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - rem));
    }
}

static inline void transpose64x64_bits(const uint64_t in[64], uint64_t out[64]) noexcept {
    uint64_t x[64];
    for (uint32_t i = 0u; i < 64u; ++i) {
        x[i] = in[i];
    }
    static constexpr uint64_t kMasks[6] = {
        0x5555555555555555ULL,
        0x3333333333333333ULL,
        0x0F0F0F0F0F0F0F0FULL,
        0x00FF00FF00FF00FFULL,
        0x0000FFFF0000FFFFULL,
        0x00000000FFFFFFFFULL,
    };
    for (uint32_t stage = 0u; stage < 6u; ++stage) {
        const uint32_t step = (1u << stage);
        const uint64_t mask = kMasks[stage];
        for (uint32_t base = 0u; base < 64u; base += (step << 1u)) {
            for (uint32_t j = 0u; j < step; ++j) {
                const uint64_t a = x[base + j];
                const uint64_t b = x[base + step + j];
                const uint64_t t = ((a >> step) ^ b) & mask;
                x[base + j] = a ^ (t << step);
                x[base + step + j] = b ^ t;
            }
        }
    }
    for (uint32_t i = 0u; i < 64u; ++i) {
        out[i] = x[i];
    }
}


// Two stable descending radix passes reproduce the (magnitude, column)
// ordering, including ties. The non-pivot buffer is free until after MRIP.
static void sort_columns(OsdDecodeWorkspace *ws, uint32_t n) noexcept {
    uint16_t lo[256] = {};
    uint16_t hi[256] = {};
    for (uint32_t j = 0u; j < n; ++j) {
        ++lo[ws->mag_q8[j] & 255u];
        ++hi[ws->mag_q8[j] >> 8u];
    }
    uint16_t low_pos = 0u;
    uint16_t high_pos = 0u;
    for (int b = 255; b >= 0; --b) {
        const uint16_t low_count = lo[b];
        const uint16_t high_count = hi[b];
        lo[b] = low_pos;
        hi[b] = high_pos;
        low_pos += low_count;
        high_pos += high_count;
    }
    for (uint32_t j = 0u; j < n; ++j) {
        ws->nonpiv_cols[lo[ws->mag_q8[j] & 255u]++] = static_cast<uint16_t>(j);
    }
    for (uint32_t j = 0u; j < n; ++j) {
        const uint16_t col = ws->nonpiv_cols[j];
        ws->sorted_cols[hi[ws->mag_q8[col] >> 8u]++] = col;
    }
}

static int64_t ceil_log2_u128_q16(U128 x) noexcept {
    const uint32_t bl = u128_bit_length(x);
    if (bl <= 1u) {
        return 0;
    }
    const uint32_t msb = bl - 1u;
    if (u128_eq(x, u128_shl(u128_from_u64(1ULL), msb))) {
        return static_cast<int64_t>(msb) * int64_t{65536};
    }
    uint64_t m_q60 = 0ULL;
    if (msb > 60u) {
        const uint32_t shr = msb - 60u;
        m_q60 = u128_shr_to_u64(x, shr) + (u128_low_bits_nonzero(x, shr) ? 1ULL : 0ULL);
        if (m_q60 >= (uint64_t{1} << 61u)) {
            return static_cast<int64_t>(msb + 1u) * int64_t{65536};
        }
    } else {
        m_q60 = u128_shl(x, 60u - msb).lo;
    }
    uint32_t frac_q16 = 0u;
    uint64_t cur = m_q60;
    bool exact_one = (cur == (uint64_t{1} << 60u));
    for (uint32_t bit = 0u; bit < 16u; ++bit) {
        frac_q16 <<= 1u;
        const U128 sq = u128_mul64(cur, cur);
        const uint64_t sq_ceil = u128_shr_to_u64(sq, 60u) + (u128_low_bits_nonzero(sq, 60u) ? 1ULL : 0ULL);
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

static inline int64_t obs_term_hi_q16(uint16_t mag_q8, const uint32_t *floor_tbl) noexcept {
    if (mag_q8 == 0u) {
        return 0;
    }
    const int64_t f_floor = (mag_q8 <= 8192u) ? static_cast<int64_t>(floor_tbl[mag_q8]) : int64_t{0};
    return int64_t{65536} - f_floor;
}

static constexpr uint64_t kEbchD22FloorsQ64[256] = {
#include "generated/ebch_d22_powers.inc"
};

static inline uint64_t dmin_tail_factor_q64(uint32_t cost) noexcept {
    const uint32_t k_int = cost >> 8u;
    const uint32_t j_rem = cost & 255u;
    if (k_int >= 64u) {
        return 1ULL;
    }
    if (j_rem == 0u) {
        return (k_int == 0u) ? 0ULL : (uint64_t{1} << (64u - k_int));
    }
    return (kEbchD22FloorsQ64[j_rem] >> k_int) + 1ULL;
}

static inline uint64_t dmin_tail_upmul_q64(uint64_t x, uint64_t factor) noexcept {
    if (factor == 0ULL) {
        return x;
    }
    const U128 y = u128_mul64(x, factor);
    return y.hi + (y.lo != 0ULL ? 1ULL : 0ULL);
}

static inline uint32_t preset_known_dmin(uint32_t profile) noexcept {
    if (profile == BOBCAT_OSD_EBCH128) { return 22u; }
    if (profile == BOBCAT_OSD_QR1H)    { return 18u; }
    if (profile == BOBCAT_OSD_QR2H)    { return 29u; }
    return 0u;
}

/*
 * Unvisited-Shell Upper Bound: Binary Bit-Distance (EBCH128) & Cheap Byte Bound U (QR1H / QR2H)
 * =============================================================================================
 * For BOBCAT_OSD_QR1H (26 GF(256) bytes, d_byte = 18) and BOBCAT_OSD_QR2H (44 GF(256) bytes,
 * d_byte = 29), each physical Reed-Solomon symbol occupies 8 contiguous wire bits B_j = [8j..8j+7]
 * (byte_idx = col >> 3). MRIP Gaussian elimination partitions the n bit columns arbitrarily across
 * the physical wire bytes into pivot bits P (ws->piv_cols[0..k-1]) and non-pivot bits P^c:
 *
 *   Wire byte B_0 [col 0..7]     Wire byte B_1 [col 8..15]    Wire byte B_2 [col 16..23]
 *   +--+--+--+--+--+--+--+--+    +--+--+--+--+--+--+--+--+    +--+--+--+--+--+--+--+--+
 *   |P |P |NP|P |NP|NP|P |NP|    |P |P |P |P |P |P |P |P |    |NP|NP|P |NP|NP|NP|NP|NP|
 *   +--+--+--+--+--+--+--+--+    +--+--+--+--+--+--+--+--+    +--+--+--+--+--+--+--+--+
 *    min_{i in B_0 \ P} |ell_i|   B_1 \ P = empty (+inf!)     min_{i in B_2 \ P} |ell_i|
 *
 * Let H_byte be the h_byte wire bytes where c* (win_limbs) disagrees with hard_limbs on >= 1 bit,
 * and A_byte be the remaining N_bytes - h_byte wire bytes where c* == hard on all 8 bits. Any
 * competing RS codeword c != c* in unvisited pivot shell w >= q + 1 differs from c* on >= d_byte
 * wire bytes, so at least (d_byte - h_byte) differing bytes lie in A_byte. At most w of those
 * bytes can contain a pivot flip of c; the remaining req(w) = d_byte - h_byte - w distinct bytes
 * must each incur >= 1 non-pivot bit flip of cost >= m_j = min_{i in B_j \ P} mag_q8[i].
 *
 *   - Pure-pivot bytes (B_j \ P == empty) cannot flip without flipping a pivot bit, so they carry
 *     effective non-pivot cost +inf and are omitted from the non-pivot prefix. If req(w) > n_avail
 *     for an exact shell w < cap, pigeonhole proves zero codewords exist in shell w (continue).
 *   - Dominance over retired bit-distance bound: h_byte <= w_p + h_np_bit implies req_byte(w) >=
 *     req_bit(w), and the req smallest disjoint byte minima lower-bound any req distinct bit flips.
 *   - Erasure-proof fallback: when >= 4 zero-LLR pivot erasures overflow Q60 uint64_t, an exact
 *     subtraction-free Q16 verify::logadd_hi_q16 DP computes the certified upper bound with 0
 *     overflows across up to all 352 zero-LLR bits.
 */
struct DistanceFloor {
    int remaining;
    uint32_t count;
    uint32_t need_q8[32];
};

// Walk the reliability permutation backwards. The first eligible bit in an
// agreeing byte gives its non-pivot minimum, already in prefix-sum order.
static DistanceFloor distance_floor(
    const OsdDecodeWorkspace *ws, uint32_t profile, uint32_t n,
    const uint64_t *word, uint32_t min_weight) noexcept {
    DistanceFloor floor{};
    floor.remaining = static_cast<int>(preset_known_dmin(profile));
    if (floor.remaining == 0 || floor.remaining > 30) {
        floor.remaining = 0;
        return floor;
    }
    const bool bytes = profile == BOBCAT_OSD_QR1H || profile == BOBCAT_OSD_QR2H;
    uint64_t excluded[kOsdMaxLimbs];
    for (uint32_t l = 0u; l < (n + 63u) / 64u; ++l) {
        uint64_t diff = word[l] ^ ws->hard_limbs[l];
        if (bytes) {
            // Collapse each differing byte to its low bit.
            diff |= diff >> 4u;
            diff |= diff >> 2u;
            diff |= diff >> 1u;
            diff &= 0x0101010101010101ULL;
        }
        excluded[l] = diff;
        floor.remaining -= static_cast<int>(popcount64(diff));
    }
    const int required = floor.remaining - static_cast<int>(min_weight);
    for (uint32_t j = n; j > 0u && static_cast<int>(floor.count) < required; --j) {
        const uint32_t col = ws->sorted_cols[j - 1u];
        if (ws->is_piv[col] != 0u) {
            continue;
        }
        const uint64_t mask = uint64_t{1} << (col & (bytes ? 56u : 63u));
        uint64_t &used = excluded[col >> 6u];
        if ((used & mask) == 0u) {
            used |= mask;
            floor.need_q8[floor.count + 1u] = floor.need_q8[floor.count] + ws->mag_q8[col];
            ++floor.count;
        }
    }
    return floor;
}

static int64_t compute_dmin_unvisited_hi_q16(
    const OsdDecodeWorkspace *ws,
    uint32_t profile,
    uint32_t n,
    uint32_t k,
    const uint64_t *win_limbs,
    uint32_t q,
    int64_t orig_common_hi_q16,
    int64_t stock_hi_q16) noexcept {
    if (q > 3u || preset_known_dmin(profile) == 0u || k >= n || n > kOsdMaxN) {
        return stock_hi_q16;
    }
    constexpr uint32_t kUnitBit = 60u;
    uint32_t wp = 0u;
    for (uint32_t i = 0u; i < k; ++i) {
        const uint32_t col = ws->piv_cols[i];
        wp += static_cast<uint32_t>(((win_limbs[col >> 6u] ^ ws->hard_limbs[col >> 6u]) >> (col & 63u)) & 1ULL);
    }
    if (wp > q) {
        return stock_hi_q16;
    }

    const DistanceFloor floor = distance_floor(ws, profile, n, win_limbs, q + 1u);
    const int d_rem = floor.remaining;
    const uint32_t n_avail = floor.count;
    const uint32_t *need_q8 = floor.need_q8;
    const uint32_t cap = (d_rem > static_cast<int>(q + 1u)) ? static_cast<uint32_t>(d_rem) : (q + 1u);
    uint64_t dp[32] = {};
    dp[0] = (uint64_t{1} << kUnitBit);
    bool overflow = false;
    for (uint32_t i = 0u; i < k; ++i) {
        const uint64_t a = dmin_tail_factor_q64(ws->piv_mag[i]);
        if (i >= cap) {
            const uint64_t t0 = dmin_tail_upmul_q64(dp[cap], a);
            const uint64_t prev = dp[cap];
            dp[cap] = prev + t0;
            overflow |= (dp[cap] < prev);
        }
        const uint32_t hi_w = ((i + 1u) < cap) ? (i + 1u) : cap;
        for (uint32_t w = hi_w; w > 0u; --w) {
            const uint64_t prev = dp[w];
            dp[w] = prev + dmin_tail_upmul_q64(dp[w - 1u], a);
            overflow |= (dp[w] < prev);
        }
    }

    if (overflow) {
        // Subtraction-free upward-rounded Q16 log2 DP fallback for heavy zero-LLR erasure frames.
        int64_t log_dp[32];
        log_dp[0] = 0;
        for (uint32_t w = 1u; w <= cap; ++w) {
            log_dp[w] = BOBCAT_LOG_ZERO;
        }
        for (uint32_t i = 0u; i < k; ++i) {
            const int64_t step_q16 = -static_cast<int64_t>(ws->piv_mag[i]) * int64_t{256};
            if (i >= cap && log_dp[cap] != BOBCAT_LOG_ZERO) {
                log_dp[cap] = verify::logadd_hi_q16(log_dp[cap], log_dp[cap] + step_q16);
            }
            const uint32_t hi_w = ((i + 1u) < cap) ? (i + 1u) : cap;
            for (uint32_t w = hi_w; w > 0u; --w) {
                if (log_dp[w - 1u] != BOBCAT_LOG_ZERO) {
                    log_dp[w] = verify::logadd_hi_q16(log_dp[w], log_dp[w - 1u] + step_q16);
                }
            }
        }
        int64_t log_total = BOBCAT_LOG_ZERO;
        for (uint32_t w = q + 1u; w <= cap; ++w) {
            const int req = d_rem - static_cast<int>(w);
            if (w < cap && req > static_cast<int>(n_avail)) {
                continue;
            }
            if (req > static_cast<int>(n_avail)) {
                return stock_hi_q16;
            }
            if (log_dp[w] == BOBCAT_LOG_ZERO) {
                continue;
            }
            const int64_t extra_q16 =
                (req > 0) ? (-static_cast<int64_t>(need_q8[req]) * int64_t{256}) : int64_t{0};
            log_total = verify::logadd_hi_q16(log_total, log_dp[w] + extra_q16);
        }
        if (log_total == BOBCAT_LOG_ZERO) {
            return stock_hi_q16;
        }
        const int64_t upper_q16 =
            orig_common_hi_q16 - static_cast<int64_t>(k) * int64_t{65536} + log_total;
        return (upper_q16 < stock_hi_q16) ? upper_q16 : stock_hi_q16;
    }

    U128 total{ 0ULL, 0ULL };
    for (uint32_t w = q + 1u; w <= cap; ++w) {
        const int req = d_rem - static_cast<int>(w);
        if (w < cap && req > static_cast<int>(n_avail)) {
            continue;
        }
        if (req > static_cast<int>(n_avail)) {
            return stock_hi_q16;
        }
        const uint32_t extra_cost = (req > 0) ? need_q8[req] : 0u;
        total = u128_add_u64(total, dmin_tail_upmul_q64(dp[w], dmin_tail_factor_q64(extra_cost)));
    }
    if (u128_is_zero(total)) {
        return stock_hi_q16;
    }
    const int64_t upper_q16 =
        orig_common_hi_q16 - static_cast<int64_t>(k + kUnitBit) * int64_t{65536} + ceil_log2_u128_q16(total);
    return (upper_q16 < stock_hi_q16) ? upper_q16 : stock_hi_q16;
}


static int64_t compute_unvisited_tail_hi_q16(
    const OsdDecodeWorkspace *ws,
    uint32_t n,
    uint32_t k,
    uint32_t q,
    uint64_t visited_count,
    int64_t orig_common_hi_q16) noexcept {
    static constexpr uint32_t kOsdMaxOrder = 3u;
    if (q >= k) {
        return BOBCAT_LOG_ZERO;
    }
    if (q > kOsdMaxOrder) {
        // Fail closed to trivial full-codebook upper bound if an unsupported order ever reaches this helper.
        return orig_common_hi_q16;
    }
    const U128 all_ones{ ~uint64_t{0}, ~uint64_t{0} };
    const U128 total_words = (k < 128u) ? u128_shl(u128_from_u64(1ULL), k) : all_ones;
    const U128 unseen = (k < 128u)
        ? u128_sub(total_words, u128_from_u64(visited_count))
        : u128_sub(all_ones, u128_from_u64(visited_count - 1ULL));
    if (u128_is_zero(unseen)) {
        return BOBCAT_LOG_ZERO;
    }

    int64_t bq_q8 = 0;
    for (uint32_t t = 0u; t <= q; ++t) {
        bq_q8 += static_cast<int64_t>(ws->piv_mag[t]);
    }
    const int64_t prior_q16 = static_cast<int64_t>(k) * int64_t{65536};
    const int64_t log_unseen_q16 = ceil_log2_u128_q16(unseen);
    const int64_t bq_bound_q16 = orig_common_hi_q16 - bq_q8 * int64_t{256} + log_unseen_q16 - prior_q16;

    const uint32_t *floor_tbl = verify::logadd_floor_table();
    int64_t dp[kOsdMaxOrder + 1u] = { 0, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO };
    int64_t dp_tail = BOBCAT_LOG_ZERO;
    for (uint32_t r = 0u; r < k; ++r) {
        const uint16_t a_q8 = ws->piv_mag[r];
        const int64_t th = obs_term_hi_q16(a_q8, floor_tbl);
        const int64_t th_flip = th - static_cast<int64_t>(a_q8) * int64_t{256};

        int64_t nxt_tail = BOBCAT_LOG_ZERO;
        if (dp_tail != BOBCAT_LOG_ZERO) {
            nxt_tail = verify::logadd_hi_q16(dp_tail + th, dp_tail + th_flip);
        }
        if (dp[q] != BOBCAT_LOG_ZERO) {
            nxt_tail = verify::logadd_hi_q16(nxt_tail, dp[q] + th_flip);
        }
        for (uint32_t w = q; w >= 1u; --w) {
            const int64_t stay = (dp[w] == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (dp[w] + th);
            const int64_t inc  = (dp[w - 1u] == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (dp[w - 1u] + th_flip);
            dp[w] = verify::logadd_hi_q16(stay, inc);
        }
        dp[0] += th;
        dp_tail = nxt_tail;
    }

    int64_t common_hi_J = 0;
    const uint32_t m = n - k;
    for (uint32_t s = 0u; s < m; ++s) {
        common_hi_J += obs_term_hi_q16(ws->mag_q8[ws->nonpiv_cols[s]], floor_tbl);
    }
    const int64_t dp_bound_q16 = (dp_tail == BOBCAT_LOG_ZERO)
        ? BOBCAT_LOG_ZERO
        : (dp_tail + common_hi_J - prior_q16);

    if (dp_bound_q16 == BOBCAT_LOG_ZERO) {
        return BOBCAT_LOG_ZERO;
    }
    return (dp_bound_q16 < bq_bound_q16) ? dp_bound_q16 : bq_bound_q16;
}

static inline uint32_t pack_meta(uint32_t wt, uint32_t f0, uint32_t f1, uint32_t f2) noexcept {
    return wt | (f0 << 8u) | (f1 << 16u) | (f2 << 24u);
}

static inline bool light_precedes(
    const OsdDecodeWorkspace *ws,
    const OsdKernelSet &,
    uint32_t n,
    uint32_t,
    int64_t cost_a,
    uint32_t meta_a,
    const LightCandidate &b) noexcept {
    if (cost_a != b.disagree_q8) {
        return cost_a < b.disagree_q8;
    }
    if (meta_a == b.meta) {
        return false;
    }
    const uint32_t n_limbs = (n + 63u) >> 6u;
    const uint32_t wt_a = meta_a & 0xFFu;
    const uint32_t wt_b = b.meta & 0xFFu;
    for (uint32_t l = 0u; l < n_limbs; ++l) {
        uint64_t diff_a = 0ULL;
        for (uint32_t f = 0u; f < wt_a; ++f) {
            diff_a ^= ws->gu_rows[(meta_a >> (8u * (f + 1u))) & 0xFFu][l];
        }
        uint64_t diff_b = 0ULL;
        for (uint32_t f = 0u; f < wt_b; ++f) {
            diff_b ^= ws->gu_rows[(b.meta >> (8u * (f + 1u))) & 0xFFu][l];
        }
        if (diff_a != diff_b) {
            const uint64_t wa = ws->cw0_limbs[l] ^ diff_a;
            // The first differing wire bit is the least significant set bit.
            const uint64_t diff = diff_a ^ diff_b;
            return (wa & (diff & (0ULL - diff))) == 0ULL;
        }
    }
    return false;
}

struct SearchTracker {
    int64_t best_dis_q8;
    int64_t second_dis_q8;
    uint32_t best_meta;
    int64_t omitted_visited_hi;
    uint32_t list_len;
    uint32_t producer_ord;
    uint32_t sync_check_flag;
    int64_t orig_common_hi_q16;
    int64_t prior_q16;
    bool tail_analytic;
};

// Max-heap comparator: returns true iff `a` is WORSE than `b` (larger cost, or equal cost & larger cw_msb)
static inline bool heap_is_worse(
    const OsdDecodeWorkspace *ws,
    const OsdKernelSet &osd_k,
    uint32_t n,
    uint32_t k,
    const LightCandidate &a,
    const LightCandidate &b) noexcept {
    if (a.disagree_q8 != b.disagree_q8) {
        return a.disagree_q8 > b.disagree_q8;
    }
    return light_precedes(ws, osd_k, n, k, b.disagree_q8, b.meta, a);
}

static void insert_light_shortlist(
    OsdDecodeWorkspace *ws,
    const OsdKernelSet &osd_k,
    const bobcat_osd_params_t &p,
    int64_t cost_q8,
    uint32_t producer_ord,
    uint32_t meta,
    SearchTracker *tr) noexcept {
    const LightCandidate cand = { cost_q8, producer_ord, meta };
    const uint32_t cur_len = tr->list_len;
    if (cur_len < BOBCAT_MAX_CANDIDATES) {
        uint32_t idx = cur_len;
        tr->list_len = cur_len + 1u;
        while (idx > 0u) {
            const uint32_t parent = (idx - 1u) >> 1u;
            if (!heap_is_worse(ws, osd_k, p.n, p.k, cand, ws->light_list[parent])) {
                break;
            }
            ws->light_list[idx] = ws->light_list[parent];
            idx = parent;
        }
        ws->light_list[idx] = cand;
        return;
    }

    // The root is the worst retained candidate.
    const LightCandidate &worst = ws->light_list[0];
    if (cost_q8 > worst.disagree_q8 ||
        (cost_q8 == worst.disagree_q8 && !light_precedes(ws, osd_k, p.n, p.k, cost_q8, meta, worst))) {
        if (tr->tail_analytic) {
            const int64_t hi = tr->orig_common_hi_q16 - cost_q8 * int64_t{256} - tr->prior_q16;
            tr->omitted_visited_hi = verify::logadd_hi_q16(tr->omitted_visited_hi, hi);
        }
        return;
    }

    if (tr->tail_analytic) {
        const int64_t worst_hi = tr->orig_common_hi_q16 - worst.disagree_q8 * int64_t{256} - tr->prior_q16;
        tr->omitted_visited_hi = verify::logadd_hi_q16(tr->omitted_visited_hi, worst_hi);
    }

    // Move only the displaced child at each level, then fill the vacancy.
    uint32_t idx = 0u;
    while (2u * idx + 1u < BOBCAT_MAX_CANDIDATES) {
        uint32_t child = 2u * idx + 1u;
        if (child + 1u < BOBCAT_MAX_CANDIDATES &&
            heap_is_worse(ws, osd_k, p.n, p.k, ws->light_list[child + 1u], ws->light_list[child])) {
            ++child;
        }
        if (!heap_is_worse(ws, osd_k, p.n, p.k, ws->light_list[child], cand)) {
            break;
        }
        ws->light_list[idx] = ws->light_list[child];
        idx = child;
    }
    ws->light_list[idx] = cand;
}

static void sort_final_light_shortlist(
    OsdDecodeWorkspace *ws,
    const OsdKernelSet &osd_k,
    uint32_t n,
    uint32_t k,
    uint32_t len) noexcept {
    for (uint32_t i = 1u; i < len; ++i) {
        const LightCandidate cur = ws->light_list[i];
        uint32_t j = i;
        while (j > 0u && light_precedes(ws, osd_k, n, k, cur.disagree_q8, cur.meta, ws->light_list[j - 1u])) {
            ws->light_list[j] = ws->light_list[j - 1u];
            --j;
        }
        ws->light_list[j] = cur;
    }
}

// Reconstruct & re-encode entry idx from untouched G_orig (called for winner, or all entries if needed)
static void materialize_one_shortlist_entry(
    OsdDecodeWorkspace *ws,
    const OsdKernelSet &osd_k,
    const bobcat_osd_params_t &p,
    uint32_t sync_check_flag,
    uint32_t idx,
    uint64_t out_cw_limbs[kOsdMaxLimbs]) noexcept {
    const uint32_t n = p.n;
    const uint32_t k = p.k;
    const uint32_t n_limbs = (n + 63u) >> 6u;
    const uint32_t k_limbs = (k + 63u) >> 6u;

    const LightCandidate &lc = ws->light_list[idx];
    uint64_t v_limbs[2] = { ws->h_piv_limbs[0], ws->h_piv_limbs[1] };
    const uint32_t wt = lc.meta & 0xFFu;
    for (uint32_t f = 0u; f < wt; ++f) {
        const uint32_t piv_i = (lc.meta >> (8u * (f + 1u))) & 0xFFu;
        v_limbs[piv_i >> 6u] ^= (uint64_t{1} << (piv_i & 63u));
    }

    uint64_t u_limbs[kOsdMaxLimbs] = {};
    osd_k.encode_uG(v_limbs, k, ws->u_mat, k_limbs, u_limbs);

    uint64_t cw_reenc_limbs[kOsdMaxLimbs] = {};
    osd_k.encode_uG(u_limbs, k, ws->g_orig, n_limbs, cw_reenc_limbs);

    // Compute cw_mrip = v * G' via encode_uG on gu_rows's G' view to verify (v * U) * G_orig == v * G'!
    uint64_t cw_mrip_limbs[kOsdMaxLimbs] = {};
    for (uint32_t r = 0u; r < k; ++r) {
        if (((v_limbs[r >> 6u] >> (r & 63u)) & 1ULL) != 0ULL) {
            for (uint32_t l = 0u; l < n_limbs; ++l) {
                cw_mrip_limbs[l] ^= ws->gu_rows[r][l];
            }
        }
    }

    bool syn_ok = true;
    for (uint32_t l = 0u; l < n_limbs; ++l) {
        if (cw_mrip_limbs[l] != cw_reenc_limbs[l]) {
            syn_ok = false;
            break;
        }
    }

    uint32_t checked = BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_SYNDROME | sync_check_flag;
    uint32_t failed = syn_ok ? 0u : (BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_SYNDROME);
    if (p.profile == BOBCAT_OSD_EBCH128) {
        checked |= BOBCAT_CHECK_PARITY;
        const uint32_t cwt = static_cast<uint32_t>(
            popcount64(cw_reenc_limbs[0]) + popcount64(cw_reenc_limbs[1]));
        if ((cwt & 1u) != 0u) {
            failed |= BOBCAT_CHECK_PARITY;
        }
    }

    ShortlistEntry &dst = ws->shortlist[idx];
    dst.disagree_q8 = lc.disagree_q8;
    dst.producer_ord = lc.producer_ord;
    dst.checked = checked;
    dst.failed = failed;
    fast_pack_limbs_to_msb_bytes(cw_reenc_limbs, n, dst.cw_msb);
    fast_pack_limbs_to_msb_bytes(u_limbs, k, dst.msg_msb);
    for (uint32_t l = 0u; l < n_limbs; ++l) {
        out_cw_limbs[l] = cw_reenc_limbs[l];
    }
}

static void flush_tile(
    OsdDecodeWorkspace *ws,
    const OsdKernelSet &osd_k,
    const bobcat_osd_params_t &p,
    uint32_t tile_cnt,
    uint32_t p_bytes,
    uint32_t p_stride,
    SearchTracker *tr) noexcept {
    if (tile_cnt == 0u) {
        return;
    }
    if (tile_cnt < 64u) {
        const uint32_t pad_end = (tile_cnt + 7u) & ~7u;
        for (uint32_t z = tile_cnt; z < pad_end && z < 64u; ++z) {
            memset(ws->nib.tile_bytes + static_cast<size_t>(z) * p_stride, 0, p_stride);
            ws->nib.piv_costs[z] = 0u;
        }
    }

    const uint32_t batch_min = osd_k.tep_score_batch64(&ws->nib, tile_cnt, p_bytes, p_stride);

    if (tr->list_len == BOBCAT_MAX_CANDIDATES &&
        static_cast<int64_t>(batch_min) > ws->light_list[0].disagree_q8 &&
        static_cast<int64_t>(batch_min) > tr->second_dis_q8) {
        if (tr->tail_analytic) {
            const uint32_t *ceil_tbl = verify::logadd_ceil_table();
            const int64_t base_hi = tr->orig_common_hi_q16 - tr->prior_q16;
            tr->omitted_visited_hi = accumulate_omitted_tile(
                tr->omitted_visited_hi, base_hi, batch_min, ws->nib.out_costs, tile_cnt, ceil_tbl);
        }
        tr->producer_ord += tile_cnt;
        return;
    }

    for (uint32_t i = 0u; i < tile_cnt; ++i) {
        const int64_t c = static_cast<int64_t>(ws->nib.out_costs[i]);
        if (c < tr->best_dis_q8) {
            tr->second_dis_q8 = tr->best_dis_q8;
            tr->best_dis_q8 = c;
            tr->best_meta = ws->tile_meta[i];
        } else if (c < tr->second_dis_q8) {
            tr->second_dis_q8 = c;
        }

        const uint32_t ord = tr->producer_ord++;
        if (tr->list_len == BOBCAT_MAX_CANDIDATES &&
            c > ws->light_list[0].disagree_q8) {
            if (tr->tail_analytic) {
                const int64_t hi = tr->orig_common_hi_q16 - c * int64_t{256} - tr->prior_q16;
                tr->omitted_visited_hi = verify::logadd_hi_q16(tr->omitted_visited_hi, hi);
            }
            continue;
        }

        insert_light_shortlist(ws, osd_k, p, c, ord, ws->tile_meta[i], tr);
    }
}

// Every proposal here differs from the incumbent of a completed lighter
// shell. At most w required differences can be paid for by the pivot bits.
static uint32_t shell_floor_q8(
    const OsdDecodeWorkspace *ws, const bobcat_osd_params_t &p,
    const SearchTracker &tr, uint32_t w) noexcept {
    if (tr.tail_analytic || preset_known_dmin(p.profile) == 0u) {
        return 0u;
    }
    uint64_t word[kOsdMaxLimbs];
    const uint32_t wt = tr.best_meta & 255u;
    for (uint32_t l = 0u; l < (p.n + 63u) / 64u; ++l) {
        word[l] = ws->cw0_limbs[l];
        for (uint32_t f = 0u; f < wt; ++f) {
            word[l] ^= ws->gu_rows[(tr.best_meta >> (8u * (f + 1u))) & 255u][l];
        }
    }
    const DistanceFloor floor = distance_floor(ws, p.profile, p.n, word, w);
    const int req = floor.remaining - static_cast<int>(w);
    return (req > 0 && req <= static_cast<int>(floor.count)) ? floor.need_q8[req] : 0u;
}

// Share the fixed XOR prefix across a run. Each last row is independent,
// so skipping a run cannot invalidate the next parity vector.
template<uint32_t Words>
static void search_shell(
    OsdDecodeWorkspace *ws, const OsdKernelSet &kernels, const bobcat_osd_params_t &p,
    SearchTracker &tr, uint32_t w, uint32_t p_bytes, uint32_t p_words) noexcept {
    const uint32_t words = Words != 0u ? Words : p_words;
    const uint32_t stride = words * 8u;
    const uint32_t extra = shell_floor_q8(ws, p, tr, w);
    const uint16_t *mag = ws->piv_mag;
    const uint32_t min_rest = extra + mag[0] + (w == 3u ? mag[1] : 0u);
    uint32_t count = 0u;
    auto flush = [&]() {
        flush_tile(ws, kernels, p, count, p_bytes, stride, &tr);
        count = 0u;
    };
    auto emit = [&]<bool Triple>(const uint64_t *prefix, uint32_t cost, uint32_t meta, uint32_t length) {
        uint32_t t = 0u;
        while (t < length) {
            const uint32_t space = 64u - count;
            const uint32_t end = (length - t < space) ? length : t + space;
            // Keep the exact accumulation order of the analytic omitted mass.
            for (; t < end; ++t, ++count) {
                const uint32_t r = Triple ? t : length - 1u - t;
                auto *dst = reinterpret_cast<uint64_t *>(ws->nib.tile_bytes) + count * words;
                for (uint32_t l = 0u; l < words; ++l) {
                    dst[l] = prefix[l] ^ (Words == 1u ? ws->p0_rows[r] : ws->p_rows[r][l]);
                }
                ws->nib.piv_costs[count] = cost + mag[r];
                ws->tile_meta[count] = meta | (r << (Triple ? 24u : 16u));
            }
            if (count == 64u) {
                flush();
            }
        }
    };

    const uint32_t begin = tr.producer_ord;
    for (uint32_t i = w - 1u; i < p.k; ++i) {
        // Only flushed tiles contribute to this cutoff. Pending proposals
        // can only decrease it. Strict comparison keeps all tied identities.
        int64_t cutoff = INT64_MAX;
        if (!tr.tail_analytic && tr.list_len == BOBCAT_MAX_CANDIDATES) {
            cutoff = BOBCAT_MAX_CANDIDATES <= 2u ? tr.second_dis_q8 : ws->light_list[0].disagree_q8;
        }
        if (mag[i] + min_rest > cutoff) {
            break;
        }
        uint64_t di[kOsdMaxLimbs];
        for (uint32_t l = 0u; l < words; ++l) {
            di[l] = ws->delta0[l] ^ ws->p_rows[i][l];
        }
        const uint32_t meta_i = w | (i << 8u);
        // The second index runs downwards. Discard only its expensive
        // leading range and preserve the ordinal of the first survivor.
        uint32_t limit = i;
        const uint32_t base = extra + mag[i] + (w == 3u ? mag[0] : 0u);
        if (base + mag[limit - 1u] > cutoff) {
            flush();
            do {
                --limit;
                tr.producer_ord += (w == 2u ? 1u : limit);
            } while (limit > 0u && base + mag[limit - 1u] > cutoff);
        }
        if (w == 2u) {
            emit.template operator()<false>(di, mag[i], meta_i, limit);
        } else {
            for (uint32_t jp = limit; jp > 1u; --jp) {
                const uint32_t j = jp - 1u;
                uint64_t dij[kOsdMaxLimbs];
                for (uint32_t l = 0u; l < words; ++l) {
                    dij[l] = di[l] ^ ws->p_rows[j][l];
                }
                const uint32_t cost = mag[i] + mag[j];
                uint32_t end = j;
                while (end > 0u && cost + extra + mag[end - 1u] > cutoff) {
                    --end;
                }
                emit.template operator()<true>(dij, cost, meta_i | (j << 16u), end);
                if (end < j) {
                    flush();
                    tr.producer_ord += j - end;
                }
            }
        }
    }
    flush();
    // Trials and producer ordinals count the entire logical shell.
    const uint32_t pairs = p.k * (p.k - 1u) / 2u;
    tr.producer_ord = begin + (w == 2u ? pairs : pairs * (p.k - 2u) / 3u);
}

static bool analytic_early_stop_ready(
    const OsdDecodeWorkspace *ws,
    const bobcat_verify_policy_t &pol,
    int64_t ref_lo,
    int64_t orig_common_lo_q16,
    int64_t orig_common_hi_q16,
    int64_t prior_q16,
    const SearchTracker &tr,
    int64_t unvisited_hi_q16) noexcept {
    if (tr.list_len == 0u) {
        return false;
    }
    const uint32_t req_checks = pol.required_checks | BOBCAT_CHECK_REENCODE;
    const uint32_t avail_checks = BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_SYNDROME |
                                  BOBCAT_CHECK_PARITY | tr.sync_check_flag;
    if ((avail_checks & req_checks) != req_checks) {
        return false;
    }
    if ((req_checks & BOBCAT_CHECK_SYNC) != 0u && ref_lo < 0) {
        return false;
    }

    const int64_t win_lo = orig_common_lo_q16 - tr.best_dis_q8 * int64_t{256} - prior_q16;
    const uint32_t j_looks = ceil_log2_u32(pol.looks);
    const int64_t np_thresh = static_cast<int64_t>(pol.fa_bits + j_looks) * int64_t{65536};
    const int64_t e_np = (pol.model == BOBCAT_MODEL_SIGN) ? (ref_lo + win_lo) : ref_lo;
    if (e_np < np_thresh) {
        return false;
    }

    int64_t sorted_dis[BOBCAT_MAX_CANDIDATES];
    for (uint32_t i = 0u; i < tr.list_len; ++i) {
        const int64_t d = ws->light_list[i].disagree_q8;
        uint32_t j = i;
        while (j > 0u && d < sorted_dis[j - 1u]) {
            sorted_dis[j] = sorted_dis[j - 1u];
            --j;
        }
        sorted_dis[j] = d;
    }
    int64_t acc = static_cast<int64_t>(pol.log_h0_h1_q16) - ref_lo;
    bool skipped_best = false;
    for (uint32_t j = 0u; j < tr.list_len; ++j) {
        if (!skipped_best && sorted_dis[j] == tr.best_dis_q8) {
            skipped_best = true;
            continue;
        }
        const int64_t r_hi = orig_common_hi_q16 - sorted_dis[j] * int64_t{256} - prior_q16;
        acc = verify::logadd_hi_q16(acc, r_hi);
    }
    const int64_t om_hi = verify::logadd_hi_q16(tr.omitted_visited_hi, unvisited_hi_q16);
    if (om_hi != BOBCAT_LOG_ZERO) {
        acc = verify::logadd_hi_q16(acc, om_hi);
    }
    const int64_t odds_thresh = static_cast<int64_t>(pol.odds_bits) * int64_t{65536};
    return (win_lo - acc) >= odds_thresh;
}

} // namespace

bobcat_status_t osd_workspace_bytes_entry(
    const bobcat_osd_params_t *p,
    size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = validate_osd_params(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    SpanRef spans[3] = {
        { p, sizeof(*p), false },
        { bytes, sizeof(*bytes), true },
        { nullptr, 0u, false },
    };
    size_t scnt = 2u;
    if (p->profile == BOBCAT_OSD_CUSTOM) {
        spans[scnt++] = { p->generator.data, p->generator.bytes, false };
    }
    st = check_no_writable_overlaps(spans, scnt);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = kOsdNormativeWorkspaceBytes;
    return BOBCAT_OK;
}

bobcat_status_t osd_encode_planned(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p_in,
    const uint64_t (*cached_g)[kOsdMaxLimbs],
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    const OsdKernelSet *osd_k = resolve_osd_kernels(ctx->active_isa);
    if (osd_k == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }
    bobcat_osd_params_t np{};
    if (cached_g != nullptr) {
        np = *p_in;
    } else {
        st = validate_osd_params(p_in, &np);
        if (st != BOBCAT_OK) {
            return st;
        }
    }

    if (data.data == nullptr || codeword.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(data.data, data.bytes) ||
        !span_address_valid(codeword.data, codeword.bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const size_t req_data_bytes = packed_bit_bytes(np.k);
    const size_t req_cw_bytes = packed_bit_bytes(np.n);
    if (data.bytes < req_data_bytes || codeword.bytes < req_cw_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    if (data.bytes != req_data_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (has_dirty_low_pad(static_cast<const uint8_t *>(data.data), np.k)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    st = validate_workspace_span(workspace, kOsdNormativeWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false },
        { p_in, sizeof(*p_in), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { codeword.data, codeword.bytes, true },
        { nullptr, 0u, false },
    };
    size_t scnt = 5u;
    if (cached_g == nullptr && np.profile == BOBCAT_OSD_CUSTOM) {
        spans[scnt++] = { np.generator.data, np.generator.bytes, false };
    }
    st = check_no_writable_overlaps(spans, scnt);
    if (st != BOBCAT_OK) {
        return st;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *staged_cw = arena.alloc_array<uint8_t>(64u);
    if (staged_cw == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const uint64_t (*use_g)[kOsdMaxLimbs] = cached_g;
    if (use_g == nullptr) {
        auto *g_mat = reinterpret_cast<uint64_t (*)[kOsdMaxLimbs]>(
            arena.alloc_array<uint64_t>(static_cast<size_t>(kOsdMaxK) * kOsdMaxLimbs));
        if (g_mat == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        load_validated_osd_generator(&np, g_mat);
        use_g = g_mat;
    }

    uint64_t u_limbs[2] = { 0ULL, 0ULL };
    unpack_msb_bytes_to_limbs(static_cast<const uint8_t *>(data.data), np.k, u_limbs, 2u);

    uint64_t cw_limbs[kOsdMaxLimbs] = {};
    const uint32_t n_limbs = (np.n + 63u) >> 6u;
    osd_k->encode_uG(u_limbs, np.k, use_g, n_limbs, cw_limbs);
    fast_pack_limbs_to_msb_bytes(cw_limbs, np.n, staged_cw);

    commit_bytes_exact(codeword, staged_cw, req_cw_bytes);
    clear_workspace_diag(workspace);
    return BOBCAT_OK;
}

bobcat_status_t osd_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept {
    return osd_encode_planned(ctx, p, nullptr, data, workspace, codeword);
}

bobcat_status_t osd_decode_planned(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p_in,
    const uint64_t (*cached_g)[kOsdMaxLimbs],
    const verify::DecoderCellSpec *cached_cell_tag,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const OsdKernelSet *osd_k = resolve_osd_kernels(ctx->active_isa);
    if (osd_k == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }
    bobcat_osd_params_t np{};
    if (cached_g != nullptr) {
        np = *p_in;
    } else {
        st = validate_osd_params(p_in, &np);
        if (st != BOBCAT_OK) {
            return st;
        }
    }
    const bobcat_osd_params_t *p = &np;

    if (((p->flags & BOBCAT_OSD_FLAG_DMIN_TAIL) != 0u) &&
        rx != nullptr && is_aligned_ptr(rx, alignof(bobcat_rx_t)) &&
        span_address_valid(rx, sizeof(*rx)) &&
        rx->policy != nullptr && is_aligned_ptr(rx->policy, alignof(bobcat_verify_policy_t)) &&
        span_address_valid(rx->policy, sizeof(*rx->policy))) {
        if (rx->policy->tail_mode != BOBCAT_TAIL_ANALYTIC) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (rx->policy->model != BOBCAT_MODEL_SIGN) {
            return BOBCAT_ERR_CALIBRATION;
        }
    }

    st = deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx->data.count != p->n) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if (data.data == nullptr || report == nullptr || !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t rx_elem = (rx->data.width == 8u) ? 1u : 2u;
    const size_t ref_elem = (rx->reference.width == 8u) ? 1u : 2u;
    size_t rx_bytes = 0u;
    size_t ref_bytes = 0u;
    if (!checked_mul_size(rx->data.count, rx_elem, &rx_bytes) ||
        !checked_mul_size(rx->reference.count, ref_elem, &ref_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (!span_address_valid(rx->data.data, rx_bytes) ||
        (rx->reference.count > 0u && !span_address_valid(rx->reference.data, ref_bytes)) ||
        !span_address_valid(data.data, data.bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }

    const size_t req_data_bytes = packed_bit_bytes(p->k);
    if (data.bytes < req_data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    st = validate_workspace_span(workspace, kOsdNormativeWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    SpanRef spans[10] = {
        { ctx, sizeof(*ctx), false },
        { p_in, sizeof(*p_in), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true },
        { nullptr, 0u, false },
        { nullptr, 0u, false },
    };
    size_t scnt = 8u;
    if (cached_g == nullptr && p->profile == BOBCAT_OSD_CUSTOM) {
        spans[scnt++] = { p->generator.data, p->generator.bytes, false };
    }
    if (rx->reference.count > 0u) {
        spans[scnt++] = { rx->reference.data, ref_bytes, false };
    }
    st = check_no_writable_overlaps(spans, scnt);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    clear_workspace_diag(workspace);

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    OsdDecodeWorkspace *ws = arena.alloc_array<OsdDecodeWorkspace>(1u);
    if (ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const uint32_t n = p->n;
    const uint32_t k = p->k;
    const uint32_t m = n - k;
    const bool optin_dmin =
        (p->flags & BOBCAT_OSD_FLAG_DMIN_TAIL) != 0u && preset_known_dmin(p->profile) != 0u;
    bobcat_verify_policy_t pol_eff = *rx->policy;
    if (optin_dmin) {
        if (pol_eff.tail_mode != BOBCAT_TAIL_ANALYTIC) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (pol_eff.model != BOBCAT_MODEL_SIGN) {
            return BOBCAT_ERR_CALIBRATION;
        }
        pol_eff.required_checks |= BOBCAT_CHECK_SYNC;
    }
    const bobcat_verify_policy_t &pol = pol_eff;

    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, pol.llr_scale_q16, ws->llrs_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    uint32_t nonzero_ref_sat32 = 0u;
    st = verify::stream_score_reference_q8(
        *core_tbl, rx->reference, pol.llr_scale_q16, &clamped, &ref_lo, &has_nonzero_ref,
        nullptr, &nonzero_ref_sat32);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (optin_dmin && (rx->reference.count < 32u || nonzero_ref_sat32 < 32u || ref_lo < 0)) {
        bobcat_soft_result_t fail_diag{};
        fail_diag.verify.log_post_ratio = BOBCAT_LOG_ZERO;
        fail_diag.verify.winner = BOBCAT_NO_INDEX;
        fail_diag.best_metric = INT64_MAX;
        fail_diag.second_metric = INT64_MAX;
        fail_diag.kind = 0u;
        stage_workspace_soft_diag(workspace, fail_diag);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    int64_t orig_common_lo = 0;
    int64_t orig_common_hi = 0;
    if (pol.model == BOBCAT_MODEL_SIGN) {
        int64_t c_lo = 0;
        int64_t c_hi = 0;
        int64_t z_dis = 0;
        verify::score_template_q8(*core_tbl, ws->llrs_q8, nullptr, n, 0u, &c_lo, &c_hi, &z_dis);
        orig_common_lo = c_lo + z_dis * int64_t{256};
        orig_common_hi = c_hi + z_dis * int64_t{256};
    }

    for (uint32_t l = 0u; l < kOsdMaxLimbs; ++l) {
        ws->hard_limbs[l] = 0ULL;
    }
    for (uint32_t j = 0u; j < n; ++j) {
        const int32_t ell = static_cast<int32_t>(ws->llrs_q8[j]);
        const uint16_t mag = static_cast<uint16_t>(ell < 0 ? -ell : ell);
        ws->mag_q8[j] = mag;
        if (ell < 0) {
            ws->hard_limbs[j >> 6u] |= (uint64_t{1} << (j & 63u));
        }
    }
    sort_columns(ws, n);

    const uint32_t u_off = (n <= 128u) ? 2u : ((n <= 384u) ? 6u : 8u);
    const OsdPresetTables &pt = osd_preset_tables();
    if (p->profile == BOBCAT_OSD_QR1H) {
        for (uint32_t r = 0u; r < 72u; ++r) {
            ws->gu_rows[r][0] = pt.qr1h_g[r][0];
            ws->gu_rows[r][1] = pt.qr1h_g[r][1];
            ws->gu_rows[r][2] = pt.qr1h_g[r][2];
            ws->gu_rows[r][3] = pt.qr1h_g[r][3];
            ws->gu_rows[r][4] = 0ULL;
            ws->gu_rows[r][5] = 0ULL;
            ws->gu_rows[r][6] = (r < 64u) ? (uint64_t{1} << r) : 0ULL;
            ws->gu_rows[r][7] = (r >= 64u) ? (uint64_t{1} << (r - 64u)) : 0ULL;
        }
    } else if (p->profile == BOBCAT_OSD_QR2H) {
        for (uint32_t r = 0u; r < 128u; ++r) {
            for (uint32_t l = 0u; l < 6u; ++l) { ws->gu_rows[r][l] = pt.qr2h_g[r][l]; }
            ws->gu_rows[r][6] = (r < 64u) ? (uint64_t{1} << r) : 0ULL;
            ws->gu_rows[r][7] = (r >= 64u) ? (uint64_t{1} << (r - 64u)) : 0ULL;
        }
    } else if (p->profile == BOBCAT_OSD_EBCH128) {
        for (uint32_t r = 0u; r < 64u; ++r) {
            ws->gu_rows[r][0] = pt.ebch128_g[r][0];
            ws->gu_rows[r][1] = pt.ebch128_g[r][1];
            ws->gu_rows[r][2] = (uint64_t{1} << r);
            ws->gu_rows[r][3] = 0ULL;
        }
    } else if (p->profile == BOBCAT_OSD_IL2P15) {
        for (uint32_t r = 0u; r < 104u; ++r) {
            ws->gu_rows[r][0] = pt.il2p15_g[r][0];
            ws->gu_rows[r][1] = pt.il2p15_g[r][1];
            ws->gu_rows[r][2] = (r < 64u) ? (uint64_t{1} << r) : 0ULL;
            ws->gu_rows[r][3] = (r >= 64u) ? (uint64_t{1} << (r - 64u)) : 0ULL;
        }
    } else {
        if (cached_g != nullptr) {
            memcpy(ws->g_orig, cached_g, sizeof(ws->g_orig));
        } else {
            load_validated_osd_generator(p, ws->g_orig);
        }
        for (uint32_t r = 0u; r < k; ++r) {
            for (uint32_t l = 0u; l < u_off; ++l) {
                ws->gu_rows[r][l] = ws->g_orig[r][l];
            }
            ws->gu_rows[r][u_off + 0u] = 0ULL;
            ws->gu_rows[r][u_off + 1u] = 0ULL;
            ws->gu_rows[r][u_off + (r >> 6u)] = (uint64_t{1} << (r & 63u));
        }
    }
    const uint32_t gu_active_limbs = u_off + 2u;
    if (gu_active_limbs < 10u) {
        for (uint32_t r = 0u; r < k; ++r) {
            for (uint32_t l = gu_active_limbs; l < 10u; ++l) {
                ws->gu_rows[r][l] = 0ULL;
            }
        }
    }

    if (!osd_k->mrip_reduce(ws->gu_rows, n, k, ws->sorted_cols, ws->piv_cols, ws->is_piv)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    for (uint32_t lo = 0u, hi = k - 1u; lo < hi; ++lo, --hi) {
        const uint16_t tc = ws->piv_cols[lo];
        ws->piv_cols[lo] = ws->piv_cols[hi];
        ws->piv_cols[hi] = tc;
        for (uint32_t l = 0u; l < gu_active_limbs; ++l) {
            const uint64_t trw = ws->gu_rows[lo][l];
            ws->gu_rows[lo][l] = ws->gu_rows[hi][l];
            ws->gu_rows[hi][l] = trw;
        }
    }

    for (uint32_t r = 0u; r < k; ++r) {
        ws->u_mat[r][0] = ws->gu_rows[r][u_off + 0u];
        ws->u_mat[r][1] = ws->gu_rows[r][u_off + 1u];
        for (uint32_t l = 2u; l < kOsdMaxLimbs; ++l) {
            ws->u_mat[r][l] = 0ULL;
        }
        if (u_off < 8u) {
            ws->gu_rows[r][u_off + 0u] = 0ULL;
            ws->gu_rows[r][u_off + 1u] = 0ULL;
        }
    }

    uint32_t np_idx = 0u;
    for (uint32_t j = 0u; j < n; ++j) {
        if (ws->is_piv[j] == 0u) {
            ws->nonpiv_cols[np_idx++] = static_cast<uint16_t>(j);
        }
    }

    const uint32_t p_bytes = (m + 7u) >> 3u;
    const uint32_t p_words = (m + 63u) >> 6u;
    const uint32_t p_stride = p_words * 8u;

    for (uint32_t l = 0u; l < p_words; ++l) {
        ws->delta0[l] = 0ULL;
    }
    for (uint32_t s = 0u; s < m; ++s) {
        const uint32_t col = ws->nonpiv_cols[s];
        const uint64_t hb = (ws->hard_limbs[col >> 6u] >> (col & 63u)) & 1ULL;
        ws->delta0[s >> 6u] |= (hb << (s & 63u));
    }

    const uint32_t n_limbs = (n + 63u) >> 6u;
    const uint32_t k_blocks = (k + 63u) >> 6u;
    for (uint32_t kb = 0u; kb < k_blocks; ++kb) {
        const uint32_t r_base = kb << 6u;
        const uint32_t rem_rows = k - r_base;
        if (rem_rows <= 12u) {
            for (uint32_t r = r_base; r < k; ++r) {
                for (uint32_t pw = 0u; pw < p_words; ++pw) {
                    ws->p_rows[r][pw] = 0ULL;
                }
                for (uint32_t s = 0u; s < m; ++s) {
                    const uint32_t col = ws->nonpiv_cols[s];
                    const uint64_t gb = (ws->gu_rows[r][col >> 6u] >> (col & 63u)) & 1ULL;
                    ws->p_rows[r][s >> 6u] |= (gb << (s & 63u));
                }
            }
            continue;
        }
        for (uint32_t cw = 0u; cw < n_limbs; ++cw) {
            uint64_t blk_in[64];
            for (uint32_t ri = 0u; ri < 64u; ++ri) {
                blk_in[ri] = ((r_base + ri) < k) ? ws->gu_rows[r_base + ri][cw] : 0ULL;
            }
            transpose64x64_bits(blk_in, &ws->col_blocks[kb][cw << 6u]);
        }
        for (uint32_t s = 0u; s < m; ++s) {
            ws->np_blocks[kb][s] = ws->col_blocks[kb][ws->nonpiv_cols[s]];
        }
        for (uint32_t s = m; s < (p_words << 6u); ++s) {
            ws->np_blocks[kb][s] = 0ULL;
        }
        for (uint32_t pw = 0u; pw < p_words; ++pw) {
            uint64_t blk_out[64];
            transpose64x64_bits(&ws->np_blocks[kb][pw << 6u], blk_out);
            for (uint32_t ri = 0u; ri < 64u && (r_base + ri) < k; ++ri) {
                ws->p_rows[r_base + ri][pw] = blk_out[ri];
            }
        }
    }

    ws->h_piv_limbs[0] = 0ULL;
    ws->h_piv_limbs[1] = 0ULL;
    for (uint32_t l = 0u; l < n_limbs; ++l) {
        ws->cw0_limbs[l] = 0ULL;
    }
    for (uint32_t r = 0u; r < k; ++r) {
        const uint32_t pcol = ws->piv_cols[r];
        ws->piv_mag[r] = ws->mag_q8[pcol];
        ws->p0_rows[r] = ws->p_rows[r][0];
        // MRIP takes a subsequence of columns sorted by decreasing magnitude.
        // Reversing the pivot rows and columns above makes that sequence non-decreasing.
        assert(r == 0u || ws->piv_mag[r - 1u] <= ws->piv_mag[r]);

        const uint64_t h_piv_b = (ws->hard_limbs[pcol >> 6u] >> (pcol & 63u)) & 1ULL;
        if (h_piv_b != 0ULL) {
            ws->h_piv_limbs[r >> 6u] |= (uint64_t{1} << (r & 63u));
            for (uint32_t l = 0u; l < p_words; ++l) {
                ws->delta0[l] ^= ws->p_rows[r][l];
            }
            for (uint32_t l = 0u; l < n_limbs; ++l) {
                ws->cw0_limbs[l] ^= ws->gu_rows[r][l];
            }
        }
    }

    ws->nib.has_b2 = 0u;
    const uint32_t num_groups_padded = 2u * p_bytes;
    for (uint32_t g = 0u; g < num_groups_padded; ++g) {
        uint32_t tbl32[16];
        tbl32[0] = 0u;
        for (uint32_t c = 0u; c < 4u; ++c) {
            const uint32_t s = 4u * g + c;
            const uint32_t w_c = (s < m) ? static_cast<uint32_t>(ws->mag_q8[ws->nonpiv_cols[s]]) : 0u;
            const uint32_t step = (1u << c);
            for (uint32_t mask = 0u; mask < step; ++mask) {
                tbl32[step | mask] = tbl32[mask] + w_c;
            }
        }
        const bool g_has_b2 = ((tbl32[15] >> 16u) != 0u);
        if (g_has_b2) {
            if (ws->nib.has_b2 == 0u) {
                memset(ws->nib.b2, 0, num_groups_padded * 16u);
                ws->nib.has_b2 = 1u;
            }
            for (uint32_t nu = 0u; nu < 16u; ++nu) {
                ws->nib.b2[g][nu] = static_cast<uint8_t>((tbl32[nu] >> 16u) & 0xFFu);
            }
        }
        for (uint32_t nu = 0u; nu < 16u; ++nu) {
            ws->nib.b0[g][nu] = static_cast<uint8_t>(tbl32[nu] & 0xFFu);
            ws->nib.b1[g][nu] = static_cast<uint8_t>((tbl32[nu] >> 8u) & 0xFFu);
        }
    }

    const int64_t prior_q16 = static_cast<int64_t>(k) * int64_t{65536};
    const uint32_t max_w = (p->order < k) ? p->order : k;
    SearchTracker tr{};
    tr.best_dis_q8 = INT64_MAX;
    tr.second_dis_q8 = INT64_MAX;
    tr.omitted_visited_hi = BOBCAT_LOG_ZERO;
    tr.list_len = 0u;
    tr.producer_ord = 0u;
    tr.sync_check_flag = (has_nonzero_ref && ref_lo >= 0) ? static_cast<uint32_t>(BOBCAT_CHECK_SYNC) : 0u;
    tr.orig_common_hi_q16 = orig_common_hi;
    tr.prior_q16 = prior_q16;
    tr.tail_analytic = (pol.tail_mode == BOBCAT_TAIL_ANALYTIC);

    uint32_t completed_shell = 0u;
    bool is_certified_ml = false;

    for (uint32_t w = 0u; w <= max_w; ++w) {
        if (w == 0u) {
            memcpy(ws->nib.tile_bytes, ws->delta0, p_stride);
            ws->nib.piv_costs[0] = 0u;
            ws->tile_meta[0] = 0u;
            flush_tile(ws, *osd_k, *p, 1u, p_bytes, p_stride, &tr);
        } else if (w == 1u) {
            uint32_t count = 0u;
            for (uint32_t i = 0u; i < k; ++i) {
                auto *dst = reinterpret_cast<uint64_t *>(ws->nib.tile_bytes) + count * p_words;
                for (uint32_t l = 0u; l < p_words; ++l) {
                    dst[l] = ws->delta0[l] ^ ws->p_rows[i][l];
                }
                ws->nib.piv_costs[count] = ws->piv_mag[i];
                ws->tile_meta[count] = pack_meta(1u, i, 0u, 0u);
                if (++count == 64u) {
                    flush_tile(ws, *osd_k, *p, count, p_bytes, p_stride, &tr);
                    count = 0u;
                }
            }
            flush_tile(ws, *osd_k, *p, count, p_bytes, p_stride, &tr);
        } else {
            switch (p_words) {
                case 1u: search_shell<1>(ws, *osd_k, *p, tr, w, p_bytes, p_words); break;
                case 3u: search_shell<3>(ws, *osd_k, *p, tr, w, p_bytes, p_words); break;
                case 4u: search_shell<4>(ws, *osd_k, *p, tr, w, p_bytes, p_words); break;
                default: search_shell<0>(ws, *osd_k, *p, tr, w, p_bytes, p_words); break;
            }
        }
        completed_shell = w;

        const bool unique_best = (tr.second_dis_q8 > tr.best_dis_q8);
        if (w >= k) {
            if (unique_best) {
                is_certified_ml = true;
            }
            break;
        }
        int64_t bw_q8 = 0;
        for (uint32_t t = 0u; t <= w; ++t) {
            bw_q8 += static_cast<int64_t>(ws->piv_mag[t]);
        }
        if (unique_best && tr.best_dis_q8 < bw_q8) {
            is_certified_ml = true;
            if (!optin_dmin && w < max_w && pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
                const int64_t unvis_hi = compute_unvisited_tail_hi_q16(
                    ws, n, k, w, tr.producer_ord, orig_common_hi);
                if (analytic_early_stop_ready(
                        ws, pol, ref_lo, orig_common_lo, orig_common_hi, prior_q16, tr, unvis_hi)) {
                    break;
                }
            }
        }
        if (optin_dmin && unique_best && w < max_w &&
            pol.tail_mode == BOBCAT_TAIL_ANALYTIC && pol.model == BOBCAT_MODEL_SIGN &&
            pol.odds_bits < 30u &&
            (ref_lo + orig_common_lo - tr.best_dis_q8 * int64_t{256} - prior_q16) >=
                static_cast<int64_t>(pol.fa_bits + ceil_log2_u32(pol.looks)) * int64_t{65536}) {
            uint32_t loc = 0u;
            while (loc < tr.list_len && ws->light_list[loc].disagree_q8 != tr.best_dis_q8) {
                ++loc;
            }
            if (loc < tr.list_len) {
                uint64_t cw_prov[kOsdMaxLimbs] = {};
                for (uint32_t l = 0u; l < n_limbs; ++l) {
                    cw_prov[l] = ws->cw0_limbs[l];
                }
                const uint32_t meta = ws->light_list[loc].meta;
                const uint32_t wt = meta & 255u;
                for (uint32_t fi = 0u; fi < wt; ++fi) {
                    const uint32_t r_idx = (meta >> (8u + fi * 8u)) & 255u;
                    for (uint32_t l = 0u; l < n_limbs; ++l) {
                        cw_prov[l] ^= ws->gu_rows[r_idx][l];
                    }
                }
                const int64_t stock_hi = compute_unvisited_tail_hi_q16(
                    ws, n, k, w, tr.producer_ord, orig_common_hi);
                const int64_t dm_hi = compute_dmin_unvisited_hi_q16(
                    ws, p->profile, n, k, cw_prov, w, orig_common_hi, stock_hi);
                bobcat_verify_policy_t stricter = pol;
                stricter.odds_bits += 1u;
                if (analytic_early_stop_ready(
                        ws, stricter, ref_lo, orig_common_lo, orig_common_hi, prior_q16, tr, dm_hi)) {
                    break;
                }
            }
        }
    }

    if (tr.list_len == 0u) {
        bobcat_soft_result_t fail_diag{};
        fail_diag.verify.log_post_ratio = BOBCAT_LOG_ZERO;
        fail_diag.verify.winner = BOBCAT_NO_INDEX;
        fail_diag.best_metric = INT64_MAX;
        fail_diag.second_metric = INT64_MAX;
        fail_diag.kind = 0u;
        stage_workspace_soft_diag(workspace, fail_diag);
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    if (p->profile != BOBCAT_OSD_CUSTOM) {
        load_validated_osd_generator(p, ws->g_orig);
    }
    sort_final_light_shortlist(ws, *osd_k, n, k, tr.list_len);
    uint64_t win_cw_limbs[kOsdMaxLimbs] = {};
    materialize_one_shortlist_entry(ws, *osd_k, *p, tr.sync_check_flag, 0u, win_cw_limbs);
    const uint32_t base_checked = ws->shortlist[0].checked;
    const uint32_t base_failed = ws->shortlist[0].failed;

    for (uint32_t i = 0u; i < tr.list_len; ++i) {
        const LightCandidate &lc = ws->light_list[i];
        bobcat_candidate_t &c = ws->cands[i];
        c.log_mass_lo = orig_common_lo - lc.disagree_q8 * int64_t{256} - prior_q16;
        c.log_mass_hi = orig_common_hi - lc.disagree_q8 * int64_t{256} - prior_q16;
        c.index = i;
        c.checked = base_checked;
        c.failed = (i == 0u) ? base_failed : 0u;
        c.residual_rank = 0u;
    }

    const bool equal_best_tie = (tr.second_dis_q8 == tr.best_dis_q8);
    bobcat_evidence_t ev{};
    ev.reference_lo = ref_lo;
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (equal_best_tie ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u) |
               (optin_dmin ? static_cast<uint32_t>(BOBCAT_V_EXPERIMENTAL) : 0u);

    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        int64_t unvisited_hi = compute_unvisited_tail_hi_q16(
            ws, n, k, completed_shell, tr.producer_ord, orig_common_hi);
        if (optin_dmin && pol.model == BOBCAT_MODEL_SIGN && completed_shell <= 3u &&
            (ref_lo + orig_common_lo - tr.best_dis_q8 * int64_t{256} - prior_q16) >=
                static_cast<int64_t>(pol.fa_bits + ceil_log2_u32(pol.looks)) * int64_t{65536}) {
            unvisited_hi = compute_dmin_unvisited_hi_q16(
                ws, p->profile, n, k, win_cw_limbs, completed_shell, orig_common_hi, unvisited_hi);
        }
        ev.omitted_hi = verify::logadd_hi_q16(tr.omitted_visited_hi, unvisited_hi);
        if (completed_shell >= k && tr.omitted_visited_hi == BOBCAT_LOG_ZERO && ev.omitted_hi == BOBCAT_LOG_ZERO) {
            ev.flags |= BOBCAT_V_COMPLETE;
        }
    } else {
        ev.omitted_hi = BOBCAT_LOG_ZERO;
    }

    const verify::DecoderCellSpec base_cell_tag =
        (cached_cell_tag != nullptr) ? *cached_cell_tag : verify::make_osd_cell_tag(*p);
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        *core_tbl, pol, ev, ws->cands, tr.list_len, { ws->verify_ws, sizeof(ws->verify_ws) }, &vr,
        verify::with_rx_widths(base_cell_tag, *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }

    if (vr.accepted != 1u || vr.winner >= tr.list_len) {
        bobcat_soft_result_t fail_diag{};
        fail_diag.verify = vr;
        fail_diag.best_metric = tr.best_dis_q8;
        fail_diag.second_metric = tr.second_dis_q8;
        fail_diag.kind = 0u;
        fail_diag.trials = tr.producer_ord;
        stage_workspace_soft_diag(workspace, fail_diag);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    if (vr.winner != 0u) {
        materialize_one_shortlist_entry(ws, *osd_k, *p, tr.sync_check_flag, vr.winner, win_cw_limbs);
        if (ws->shortlist[vr.winner].failed != 0u) {
            bobcat_soft_result_t fail_diag{};
            fail_diag.verify = vr;
            fail_diag.best_metric = tr.best_dis_q8;
            fail_diag.second_metric = tr.second_dis_q8;
            fail_diag.kind = 0u;
            fail_diag.trials = tr.producer_ord;
            stage_workspace_soft_diag(workspace, fail_diag);
            return BOBCAT_ERR_REJECTED_UNVERIFIED;
        }
    }
    const ShortlistEntry &win_entry = ws->shortlist[vr.winner];
    uint32_t changed_bits = 0u;
    for (uint32_t l = 0u; l < n_limbs; ++l) {
        changed_bits += popcount64(win_cw_limbs[l] ^ ws->hard_limbs[l]);
    }

    bobcat_soft_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = tr.best_dis_q8;
    staged_rep.second_metric = tr.second_dis_q8;
    staged_rep.kind = (is_certified_ml && vr.winner == 0u)
        ? static_cast<uint32_t>(BOBCAT_SOFT_ML_CONFIRMED)
        : static_cast<uint32_t>(BOBCAT_SOFT_LIST_CONFIRMED);
    staged_rep.corrected = changed_bits;
    staged_rep.iterations = 0u;
    staged_rep.trials = tr.producer_ord;

    const uint32_t prof_id8 = (optin_dmin ? 0x80u : 0u) | (p->profile & 0x7Fu);
    const uint32_t profile_tag = 0x05D00000u ^ (prof_id8 << 8u) ^ (p->order & 0xFFu);
    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(
            &ticket, win_entry.msg_msb, req_data_bytes, profile_tag, kOsdVtcGeneration, vr)) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    st = ticket.commit_soft(
        data, win_entry.msg_msb, req_data_bytes, profile_tag, kOsdVtcGeneration, staged_rep, report);
    if (st == BOBCAT_OK) {
        clear_workspace_diag(workspace);
    }
    return st;
}

bobcat_status_t osd_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept {
    return osd_decode_planned(ctx, p, nullptr, nullptr, rx, workspace, data, report);
}

} // namespace bobcat::osd
