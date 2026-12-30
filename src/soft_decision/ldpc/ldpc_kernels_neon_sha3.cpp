namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Baseline ARMv8.0-A NEON Kernel TU for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/checked.hpp"
#include <string.h>
#include "ldpc/kernels_common.hpp"
#include <arm_neon.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes,dotprod,sha3"))), apply_to=function)
#endif

namespace bobcat::ldpc {

namespace k_neon_sha3 {
namespace {

alignas(16) static constexpr uint16_t kLaneIdx0_7[8] = {
    0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u
};
alignas(16) static constexpr uint16_t kLaneIdx8_15[8] = {
    8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u
};
alignas(16) static constexpr uint8_t kBitWeights16[16] = {
    1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u,
    1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u
};
alignas(16) static constexpr uint16_t kActiveMask16[17][16] = {
    {0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0,0,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF},
};

// FEAT_PMULL 16-byte {0x00, 0xFF} mask -> 16-bit integer bitmask in 2 carryless multiplies!
static inline uint64_t pmull_pack_mask16(uint8x16_t mask_ff) noexcept {
    static constexpr poly64_t kPack8 = static_cast<poly64_t>(0x0102040810204080ULL);
    const poly64x2_t b01 = vreinterpretq_p64_u8(vshrq_n_u8(mask_ff, 7));
    const uint64_t lo = static_cast<uint64_t>(vmull_p64(vgetq_lane_p64(b01, 0), kPack8)) >> 56u;
    const uint64_t hi = static_cast<uint64_t>(vmull_p64(vgetq_lane_p64(b01, 1), kPack8)) >> 56u;
    return lo | (hi << 8u);
}

static inline void init_segment_neon(
    const int16_t *llrs_q8,
    uint32_t w_start,
    uint32_t count,
    uint32_t v_offset,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    const int16x8_t v_min_clamp = vdupq_n_s16(-32767);
    const int16x8_t v_4096      = vdupq_n_s16(4096);
    const int16x8_t v_15        = vdupq_n_s16(15);
    const int16x8_t v_1         = vdupq_n_s16(1);
    const int16x8_t v_127       = vdupq_n_s16(127);
    const uint8x16_t v_weights  = vld1q_u8(kBitWeights16);

    uint32_t i = 0u;
    for (; i + 16u <= count; i += 16u) {
        const uint32_t w = w_start + i;
        const uint32_t v = w + v_offset;
        const int16x8_t x0 = vld1q_s16(llrs_q8 + w);
        const int16x8_t x1 = vld1q_s16(llrs_q8 + w + 8u);

        const int16x8_t u0 = vabsq_s16(vmaxq_s16(x0, v_min_clamp));
        const int16x8_t u1 = vabsq_s16(vmaxq_s16(x1, v_min_clamp));
        vst1q_u16(chan_abs_q8 + v, vreinterpretq_u16_s16(u0));
        vst1q_u16(chan_abs_q8 + v + 8u, vreinterpretq_u16_s16(u1));

        const int16x8_t neg0 = vshrq_n_s16(x0, 15);
        const int16x8_t neg1 = vshrq_n_s16(x1, 15);

        const int16x8_t uc0 = vminq_s16(u0, v_4096);
        const int16x8_t uc1 = vminq_s16(u1, v_4096);
        const int16x8_t q0  = vandq_s16(vshrq_n_s16(uc0, 5), v_1);
        const int16x8_t q1  = vandq_s16(vshrq_n_s16(uc1, 5), v_1);
        int16x8_t m0 = vminq_s16(vshrq_n_s16(vaddq_s16(vaddq_s16(uc0, v_15), q0), 5), v_127);
        int16x8_t m1 = vminq_s16(vshrq_n_s16(vaddq_s16(vaddq_s16(uc1, v_15), q1), 5), v_127);
        m0 = vsubq_s16(veorq_s16(m0, neg0), neg0);
        m1 = vsubq_s16(veorq_s16(m1, neg1), neg1);
        vst1q_s16(var_tot + v, m0);
        vst1q_s16(var_tot + v + 8u, m1);

        const uint8x16_t pk = vcombine_u8(
            vmovn_u16(vreinterpretq_u16_s16(neg0)),
            vmovn_u16(vreinterpretq_u16_s16(neg1)));
        (void)v_weights;
        const uint64_t mask16 = pmull_pack_mask16(pk);
        const uint32_t word_idx = v >> 6u;
        const uint32_t bit_off  = v & 63u;
        chan_hard_words[word_idx] |= (mask16 << bit_off);
        if (bit_off > 48u) {
            chan_hard_words[word_idx + 1u] |= (mask16 >> (64u - bit_off));
        }
    }
    for (; i < count; ++i) {
        const uint32_t w = w_start + i;
        scalar_init_var_totals_one(llrs_q8[w], w + v_offset, var_tot, chan_hard_words, chan_abs_q8);
    }
}

void init_var_totals_q8(
    const int16_t *llrs_q8,
    uint32_t n_wire,
    uint32_t s_sent,
    uint32_t k_parent,
    uint32_t n_parent,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    const uint32_t num_words = (n_parent + 63u) >> 6u;
    for (uint32_t w = 0u; w < num_words; ++w) {
        chan_hard_words[w] = 0ULL;
    }
    init_segment_neon(llrs_q8, 0u, s_sent, 0u, var_tot, chan_hard_words, chan_abs_q8);
    for (uint32_t v = s_sent; v < k_parent; ++v) {
        var_tot[v] = -16384;
        chan_abs_q8[v] = 0u;
        chan_hard_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
    }
    init_segment_neon(
        llrs_q8, s_sent, n_wire - s_sent, k_parent - s_sent, var_tot, chan_hard_words, chan_abs_q8);
}

// The short checks need the minimum over all lanes except their own.
// Combine the sibling, opposite pair and opposite half independently.
// This also handles ties without tracking a distinguished minimum index.
template<unsigned Degree>
static inline void short_check(const uint16_t *__restrict__ cols, int16_t *__restrict__ totals,
                               int8_t *__restrict__ messages, uint32_t scale) noexcept {
    // Gather the two halves independently to shorten the lane-load chain.
    int16x4_t first = vdup_n_s16(0), last = vdup_n_s16(0);
    #if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC unroll 4
    #endif
    for (unsigned i = 0; i < 4; ++i) {
        first[i] = totals[cols[i]];
        if (i + 4 < Degree) last[i] = totals[cols[i + 4]];
    }
    const int16x8_t values = vcombine_s16(first, last);
    // Read only the active edges, including the last row of the graph.
    int8x8_t previous;
    if constexpr (Degree == 8) {
        previous = vld1_s8(messages);
    } else {
        uint32_t low;
        memcpy(&low, messages, 4);
        previous = vreinterpret_s8_u32(vset_lane_u32(low, vdup_n_u32(0), 0));
        if constexpr (Degree >= 6) {
            uint16_t high;
            memcpy(&high, messages + 4, 2);
            previous = vreinterpret_s8_u16(vset_lane_u16(high, vreinterpret_u16_s8(previous), 2));
        }
        if constexpr (Degree % 2) previous = vld1_lane_s8(messages + Degree - 1, previous, Degree - 1);
    }
    const int16x8_t diff = vsubw_s8(values, previous);
    const int16x8_t signs = vshrq_n_s16(diff, 15);
    const int16x8_t parity = vdupq_n_s16(-(vaddvq_s16(signs) & 1));
    const int16x8_t other_sign = veorq_s16(signs, parity);
    const uint16x8_t mag = vminq_u16(vreinterpretq_u16_s16(vabsq_s16(diff)), vdupq_n_u16(127));
    const uint16x8_t x = vornq_u16(mag, vld1q_u16(kActiveMask16[Degree]));
    const uint16x8_t sibling = vrev32q_u16(x);
    const uint16x8_t pair = vminq_u16(x, sibling);
    const uint16x8_t other_pair = vrev64q_u16(pair);
    const uint16x8_t half = vminq_u16(pair, other_pair);
    const uint16x8_t other = vminq_u16(vminq_u16(sibling, other_pair), vextq_u16(half, half, 4));
    const int16x8_t scaled = vreinterpretq_s16_u16(vshrq_n_u16(
        vmulq_n_u16(other, static_cast<uint16_t>(scale)), 3));
    const int16x8_t update = vsubq_s16(veorq_s16(scaled, other_sign), other_sign);
    const int16x8_t result = vaddq_s16(diff, update);
    const int8x8_t packed = vmovn_s16(update);
    if constexpr (Degree == 8) {
        vst1_s8(messages, packed);
    } else {
        const uint32_t low = vget_lane_u32(vreinterpret_u32_s8(packed), 0);
        memcpy(messages, &low, 4);
        if constexpr (Degree >= 6) {
            const uint16_t high = vget_lane_u16(vreinterpret_u16_s8(packed), 2);
            memcpy(messages + 4, &high, 2);
        }
        if constexpr (Degree % 2) vst1_lane_s8(messages + Degree - 1, packed, Degree - 1);
    }
    #if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC unroll 8
    #endif
    for (unsigned i = 0; i < Degree; ++i) {
        totals[cols[i]] = result[i];
    }
}

void bp_layered_sweep(
    uint32_t m_rows,
    const uint32_t *row_offsets,
    const uint16_t *check_cols,
    uint32_t scale_num,
    int16_t *var_tot,
    int8_t *edge_msg,
    int16_t *row_scratch) noexcept {
    const int16x8_t v_p127   = vdupq_n_s16(127);
    const int16x8_t v_n127   = vdupq_n_s16(-127);
    const uint16x8_t v_2000  = vdupq_n_u16(2000u);
    const uint16x8_t v_one16 = vdupq_n_u16(1u);
    const uint16x8_t v_idx0  = vld1q_u16(kLaneIdx0_7);
    const uint16x8_t v_idx1  = vld1q_u16(kLaneIdx8_15);

    vst1q_s16(row_scratch, vdupq_n_s16(0));
    vst1q_s16(row_scratch + 8, vdupq_n_s16(0));

    int8_t *msg_out = reinterpret_cast<int8_t *>(row_scratch + 32);

    for (uint32_t r = 0u; r < m_rows; ++r) {
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        const uint32_t deg = e1 - e0;
        switch (deg) {
            case 6: short_check<6>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
            case 7: short_check<7>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
            case 8: short_check<8>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
            case 4: short_check<4>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
            case 5: short_check<5>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
        }

        for (uint32_t i = 0u; i < deg; ++i) {
            const uint32_t col = check_cols[e0 + i];
            row_scratch[i] = static_cast<int16_t>(
                static_cast<int32_t>(var_tot[col]) - static_cast<int32_t>(edge_msg[e0 + i]));
        }

        if (deg <= 8u) {
            const int16x8_t v_diff = vld1q_s16(row_scratch);
            const uint16x8_t v_act = vld1q_u16(kActiveMask16[deg]);
            const int16x8_t v_dm   = vreinterpretq_s16_u16(vandq_u16(vreinterpretq_u16_s16(v_diff), v_act));
            const int16x8_t v_x    = vmaxq_s16(vminq_s16(v_dm, v_p127), v_n127);
            const int16x8_t v_neg  = vshrq_n_s16(v_x, 15);
            const uint16x8_t v_abs = vorrq_u16(
                vreinterpretq_u16_s16(vabsq_s16(v_x)), vbicq_u16(v_2000, v_act));

            const uint32_t tot_neg = static_cast<uint32_t>(
                vaddvq_u16(vandq_u16(vreinterpretq_u16_s16(v_neg), v_one16))) & 1u;
            const int16x8_t v_tmask = vdupq_n_s16(static_cast<int16_t>(-static_cast<int32_t>(tot_neg)));

            const uint16_t m1t  = vminvq_u16(vorrq_u16(vshlq_n_u16(v_abs, 4), v_idx0));
            const uint32_t min1 = static_cast<uint32_t>(m1t) >> 4u;
            const uint32_t idx1 = static_cast<uint32_t>(m1t) & 15u;
            const uint16x8_t v_eq = vceqq_u16(v_idx0, vdupq_n_u16(static_cast<uint16_t>(idx1)));
            const uint32_t min2 = vminvq_u16(vorrq_u16(v_abs, vandq_u16(v_eq, v_2000)));

            const int16x8_t vs1   = vdupq_n_s16(static_cast<int16_t>((scale_num * min1) >> 3u));
            const int16x8_t vs2   = vdupq_n_s16(static_cast<int16_t>((scale_num * min2) >> 3u));
            const int16x8_t v_mag = vbslq_s16(v_eq, vs2, vs1);
            const int16x8_t v_oneg = veorq_s16(v_neg, v_tmask);
            const int16x8_t v_new  = vsubq_s16(veorq_s16(v_mag, v_oneg), v_oneg);

            vst1q_s16(row_scratch + 16, vaddq_s16(v_diff, v_new));
            vst1_s8(msg_out, vmovn_s16(v_new));
        } else {
            const int16x8_t vd0  = vld1q_s16(row_scratch);
            const int16x8_t vd1  = vld1q_s16(row_scratch + 8);
            const uint16x8_t va0 = vld1q_u16(kActiveMask16[deg]);
            const uint16x8_t va1 = vld1q_u16(kActiveMask16[deg] + 8);

            const int16x8_t vx0 = vmaxq_s16(vminq_s16(
                vreinterpretq_s16_u16(vandq_u16(vreinterpretq_u16_s16(vd0), va0)), v_p127), v_n127);
            const int16x8_t vx1 = vmaxq_s16(vminq_s16(
                vreinterpretq_s16_u16(vandq_u16(vreinterpretq_u16_s16(vd1), va1)), v_p127), v_n127);
            const int16x8_t vn0 = vshrq_n_s16(vx0, 15);
            const int16x8_t vn1 = vshrq_n_s16(vx1, 15);
            const uint16x8_t vb0 = vorrq_u16(vreinterpretq_u16_s16(vabsq_s16(vx0)), vbicq_u16(v_2000, va0));
            const uint16x8_t vb1 = vorrq_u16(vreinterpretq_u16_s16(vabsq_s16(vx1)), vbicq_u16(v_2000, va1));

            const uint16x8_t vones_sum = vaddq_u16(
                vandq_u16(vreinterpretq_u16_s16(vn0), v_one16),
                vandq_u16(vreinterpretq_u16_s16(vn1), v_one16));
            const uint32_t tot_neg = static_cast<uint32_t>(vaddvq_u16(vones_sum)) & 1u;
            const int16x8_t v_tmask = vdupq_n_s16(static_cast<int16_t>(-static_cast<int32_t>(tot_neg)));

            const uint16x8_t vt0 = vorrq_u16(vshlq_n_u16(vb0, 4), v_idx0);
            const uint16x8_t vt1 = vorrq_u16(vshlq_n_u16(vb1, 4), v_idx1);
            const uint16_t m1t   = vminvq_u16(vminq_u16(vt0, vt1));
            const uint32_t min1  = static_cast<uint32_t>(m1t) >> 4u;
            const uint32_t idx1  = static_cast<uint32_t>(m1t) & 15u;

            const uint16x8_t v_id = vdupq_n_u16(static_cast<uint16_t>(idx1));
            const uint16x8_t veq0 = vceqq_u16(v_idx0, v_id);
            const uint16x8_t veq1 = vceqq_u16(v_idx1, v_id);
            const uint32_t min2   = vminvq_u16(vminq_u16(
                vorrq_u16(vb0, vandq_u16(veq0, v_2000)),
                vorrq_u16(vb1, vandq_u16(veq1, v_2000))));

            const int16x8_t vs1 = vdupq_n_s16(static_cast<int16_t>((scale_num * min1) >> 3u));
            const int16x8_t vs2 = vdupq_n_s16(static_cast<int16_t>((scale_num * min2) >> 3u));
            const int16x8_t vm0 = vbslq_s16(veq0, vs2, vs1);
            const int16x8_t vm1 = vbslq_s16(veq1, vs2, vs1);
            const int16x8_t vo0 = veorq_s16(vn0, v_tmask);
            const int16x8_t vo1 = veorq_s16(vn1, v_tmask);
            const int16x8_t vnew0 = vsubq_s16(veorq_s16(vm0, vo0), vo0);
            const int16x8_t vnew1 = vsubq_s16(veorq_s16(vm1, vo1), vo1);

            vst1q_s16(row_scratch + 16, vaddq_s16(vd0, vnew0));
            vst1q_s16(row_scratch + 24, vaddq_s16(vd1, vnew1));
            vst1q_s8(msg_out, vcombine_s8(vmovn_s16(vnew0), vmovn_s16(vnew1)));
        }

        for (uint32_t i = 0u; i < deg; ++i) {
            edge_msg[e0 + i] = msg_out[i];
            var_tot[check_cols[e0 + i]] = row_scratch[16u + i];
        }
    }
}

uint32_t slice_and_check_syndrome(
    uint32_t n_parent,
    uint32_t s_sent,
    uint32_t k_parent,
    uint32_t m_rows,
    const uint32_t *row_offsets,
    const uint16_t *check_cols,
    const int16_t *var_tot,
    uint8_t *hard_bits,
    uint64_t *cw_words) noexcept {
    for (uint32_t r = 0u; r < m_rows; ++r) {
        int16_t acc = 0;
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            acc = static_cast<int16_t>(acc ^ var_tot[check_cols[e]]);
        }
        if (acc < 0) {
            return 0u;
        }
    }
    const uint32_t num_words = (n_parent + 63u) >> 6u;
    for (uint32_t w = 0u; w < num_words; ++w) {
        cw_words[w] = 0ULL;
    }
    const uint8x16_t v_one8    = vdupq_n_u8(1u);
    const uint8x16_t v_weights = vld1q_u8(kBitWeights16);
    uint32_t v = 0u;
    for (; v + 16u <= n_parent; v += 16u) {
        const uint16x8_t t0 = vreinterpretq_u16_s16(vshrq_n_s16(vld1q_s16(var_tot + v), 15));
        const uint16x8_t t1 = vreinterpretq_u16_s16(vshrq_n_s16(vld1q_s16(var_tot + v + 8u), 15));
        const uint8x16_t pk = vcombine_u8(vmovn_u16(t0), vmovn_u16(t1));
        vst1q_u8(hard_bits + v, vandq_u8(pk, v_one8));
        (void)v_weights;
        const uint64_t m16 = pmull_pack_mask16(pk);
        cw_words[v >> 6u] |= (m16 << (v & 63u));
    }
    for (; v < n_parent; ++v) {
        const uint8_t bit = static_cast<uint8_t>(var_tot[v] < 0 ? 1u : 0u);
        hard_bits[v] = bit;
        if (bit != 0u) {
            cw_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
        }
    }
    for (uint32_t sv = s_sent; sv < k_parent; ++sv) {
        hard_bits[sv] = 1u;
        cw_words[sv >> 6u] |= (uint64_t{1} << (sv & 63u));
    }
    for (uint32_t r = 0u; r < m_rows; ++r) {
        uint8_t acc = 0u;
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            acc ^= hard_bits[check_cols[e]];
        }
        if (acc != 0u) {
            return 0u;
        }
    }
    return 1u;
}

uint32_t gauss_jordan_rref_256(
    uint32_t k_rows,
    uint32_t n_cols,
    const uint16_t *col_order,
    uint64_t *rows_4w,
    uint16_t *piv_cols_out,
    uint16_t *nonpiv_cols_out) noexcept {
    uint32_t piv = 0u;
    uint32_t nonpiv = 0u;
    for (uint32_t c_idx = 0u; c_idx < n_cols; ++c_idx) {
        const uint16_t col = col_order[c_idx];
        if (piv >= k_rows) {
            nonpiv_cols_out[nonpiv++] = col;
            continue;
        }
        const uint32_t w = static_cast<uint32_t>(col) >> 6u;
        const uint32_t b = static_cast<uint32_t>(col) & 63u;
        const uint64_t bit_mask = uint64_t{1} << b;

        uint32_t p_row = k_rows;
        for (uint32_t r = piv; r < k_rows; ++r) {
            if ((rows_4w[4u * r + w] & bit_mask) != 0ULL) {
                p_row = r;
                break;
            }
        }
        if (p_row == k_rows) {
            nonpiv_cols_out[nonpiv++] = col;
            continue;
        }
        if (p_row != piv) {
            const uint64x2_t a0 = vld1q_u64(rows_4w + 4u * piv);
            const uint64x2_t a1 = vld1q_u64(rows_4w + 4u * piv + 2u);
            const uint64x2_t b0 = vld1q_u64(rows_4w + 4u * p_row);
            const uint64x2_t b1 = vld1q_u64(rows_4w + 4u * p_row + 2u);
            vst1q_u64(rows_4w + 4u * piv, b0);
            vst1q_u64(rows_4w + 4u * piv + 2u, b1);
            vst1q_u64(rows_4w + 4u * p_row, a0);
            vst1q_u64(rows_4w + 4u * p_row + 2u, a1);
        }
        const uint64x2_t vp0 = vld1q_u64(rows_4w + 4u * piv);
        const uint64x2_t vp1 = vld1q_u64(rows_4w + 4u * piv + 2u);
        for (uint32_t r = 0u; r < k_rows; ++r) {
            if (r == piv) {
                continue;
            }
            // FEAT_SHA3 BCAX: row ^ (vp & ~vm_inv) in 1 single-cycle instruction per 128b half
            const uint64_t m_inv = ((rows_4w[4u * r + w] >> b) & 1ULL) - uint64_t{1};
            const uint64x2_t vm_inv = vdupq_n_u64(m_inv);
            vst1q_u64(rows_4w + 4u * r, vbcaxq_u64(vld1q_u64(rows_4w + 4u * r), vp0, vm_inv));
            vst1q_u64(rows_4w + 4u * r + 2u, vbcaxq_u64(vld1q_u64(rows_4w + 4u * r + 2u), vp1, vm_inv));
        }
        piv_cols_out[piv++] = col;
    }
    return piv;
}

__attribute__((noinline)) static void transpose_16x64_to_bytes_neon(
    const uint64_t *w16,
    uint8_t *dst128) noexcept {
    const uint8_t *src = reinterpret_cast<const uint8_t *>(w16);
    const uint8x16_t r0 = vld1q_u8(src +   0);
    const uint8x16_t r1 = vld1q_u8(src +  16);
    const uint16x8_t p0 = vreinterpretq_u16_u8(vzip1q_u8(r0, vextq_u8(r0, r0, 8)));
    const uint16x8_t p1 = vreinterpretq_u16_u8(vzip1q_u8(r1, vextq_u8(r1, r1, 8)));
    const uint32x4_t q0_lo = vreinterpretq_u32_u16(vzip1q_u16(p0, p1));
    const uint32x4_t q0_hi = vreinterpretq_u32_u16(vzip2q_u16(p0, p1));

    const uint8x16_t r2 = vld1q_u8(src +  32);
    const uint8x16_t r3 = vld1q_u8(src +  48);
    const uint16x8_t p2 = vreinterpretq_u16_u8(vzip1q_u8(r2, vextq_u8(r2, r2, 8)));
    const uint16x8_t p3 = vreinterpretq_u16_u8(vzip1q_u8(r3, vextq_u8(r3, r3, 8)));
    const uint32x4_t q1_lo = vreinterpretq_u32_u16(vzip1q_u16(p2, p3));
    const uint32x4_t q1_hi = vreinterpretq_u32_u16(vzip2q_u16(p2, p3));

    const uint8x16_t r4 = vld1q_u8(src +  64);
    const uint8x16_t r5 = vld1q_u8(src +  80);
    const uint16x8_t p4 = vreinterpretq_u16_u8(vzip1q_u8(r4, vextq_u8(r4, r4, 8)));
    const uint16x8_t p5 = vreinterpretq_u16_u8(vzip1q_u8(r5, vextq_u8(r5, r5, 8)));
    const uint32x4_t q2_lo = vreinterpretq_u32_u16(vzip1q_u16(p4, p5));
    const uint32x4_t q2_hi = vreinterpretq_u32_u16(vzip2q_u16(p4, p5));

    const uint8x16_t r6 = vld1q_u8(src +  96);
    const uint8x16_t r7 = vld1q_u8(src + 112);
    const uint16x8_t p6 = vreinterpretq_u16_u8(vzip1q_u8(r6, vextq_u8(r6, r6, 8)));
    const uint16x8_t p7 = vreinterpretq_u16_u8(vzip1q_u8(r7, vextq_u8(r7, r7, 8)));
    const uint32x4_t q3_lo = vreinterpretq_u32_u16(vzip1q_u16(p6, p7));
    const uint32x4_t q3_hi = vreinterpretq_u32_u16(vzip2q_u16(p6, p7));

    const uint64x2_t s0_01 = vreinterpretq_u64_u32(vzip1q_u32(q0_lo, q1_lo));
    const uint64x2_t s0_23 = vreinterpretq_u64_u32(vzip2q_u32(q0_lo, q1_lo));
    const uint64x2_t s1_01 = vreinterpretq_u64_u32(vzip1q_u32(q2_lo, q3_lo));
    const uint64x2_t s1_23 = vreinterpretq_u64_u32(vzip2q_u32(q2_lo, q3_lo));

    vst1q_u8(dst128 +  0, vreinterpretq_u8_u64(vzip1q_u64(s0_01, s1_01)));
    vst1q_u8(dst128 + 16, vreinterpretq_u8_u64(vzip2q_u64(s0_01, s1_01)));
    vst1q_u8(dst128 + 32, vreinterpretq_u8_u64(vzip1q_u64(s0_23, s1_23)));
    vst1q_u8(dst128 + 48, vreinterpretq_u8_u64(vzip2q_u64(s0_23, s1_23)));

    const uint64x2_t s0_45 = vreinterpretq_u64_u32(vzip1q_u32(q0_hi, q1_hi));
    const uint64x2_t s0_67 = vreinterpretq_u64_u32(vzip2q_u32(q0_hi, q1_hi));
    const uint64x2_t s1_45 = vreinterpretq_u64_u32(vzip1q_u32(q2_hi, q3_hi));
    const uint64x2_t s1_67 = vreinterpretq_u64_u32(vzip2q_u32(q2_hi, q3_hi));

    vst1q_u8(dst128 +  64, vreinterpretq_u8_u64(vzip1q_u64(s0_45, s1_45)));
    vst1q_u8(dst128 +  80, vreinterpretq_u8_u64(vzip2q_u64(s0_45, s1_45)));
    vst1q_u8(dst128 +  96, vreinterpretq_u8_u64(vzip1q_u64(s0_67, s1_67)));
    vst1q_u8(dst128 + 112, vreinterpretq_u8_u64(vzip2q_u64(s0_67, s1_67)));
}

static inline void ldpc_udot_add4(
    uint32x4_t &a0, uint32x4_t &a1, uint32x4_t &a2, uint32x4_t &a3,
    uint8x16_t c0, uint8x16_t c1, uint8x16_t c2, uint8x16_t c3, uint8x16_t ones) noexcept {
    const uint16x8_t z01_lo = vreinterpretq_u16_u8(vzip1q_u8(c0, c1));
    const uint16x8_t z23_lo = vreinterpretq_u16_u8(vzip1q_u8(c2, c3));
    const uint16x8_t z01_hi = vreinterpretq_u16_u8(vzip2q_u8(c0, c1));
    const uint16x8_t z23_hi = vreinterpretq_u16_u8(vzip2q_u8(c2, c3));
    a0 = vdotq_u32(a0, vreinterpretq_u8_u16(vzip1q_u16(z01_lo, z23_lo)), ones);
    a1 = vdotq_u32(a1, vreinterpretq_u8_u16(vzip2q_u16(z01_lo, z23_lo)), ones);
    a2 = vdotq_u32(a2, vreinterpretq_u8_u16(vzip1q_u16(z01_hi, z23_hi)), ones);
    a3 = vdotq_u32(a3, vreinterpretq_u8_u16(vzip2q_u16(z01_hi, z23_hi)), ones);
}

__attribute__((noinline)) static void ldpc_udot_plane8(
    const uint8_t *xpose_scratch,
    const uint8_t *lut_base,
    uint32_t shift_bits,
    uint32_t *dst16) noexcept {
    const uint8x16_t mask0f = vdupq_n_u8(0x0Fu);
    const uint8x16_t ones = vdupq_n_u8(1u);
    uint32x4_t a0 = vdupq_n_u32(0u);
    uint32x4_t a1 = vdupq_n_u32(0u);
    uint32x4_t a2 = vdupq_n_u32(0u);
    uint32x4_t a3 = vdupq_n_u32(0u);
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t B = 0u; B < 8u; B += 2u) {
        const uint8x16_t b0 = vld1q_u8(xpose_scratch + 16u * B);
        const uint8x16_t b1 = vld1q_u8(xpose_scratch + 16u * (B + 1u));
        const uint32_t off = (2u * B) * 16u;
        const uint8x16_t c0 = vqtbl1q_u8(vld1q_u8(lut_base + off +  0u), vandq_u8(b0, mask0f));
        const uint8x16_t c1 = vqtbl1q_u8(vld1q_u8(lut_base + off + 16u), vshrq_n_u8(b0, 4));
        const uint8x16_t c2 = vqtbl1q_u8(vld1q_u8(lut_base + off + 32u), vandq_u8(b1, mask0f));
        const uint8x16_t c3 = vqtbl1q_u8(vld1q_u8(lut_base + off + 48u), vshrq_n_u8(b1, 4));
        ldpc_udot_add4(a0, a1, a2, a3, c0, c1, c2, c3, ones);
    }
    if (shift_bits == 8u) {
        a0 = vshlq_n_u32(a0, 8);
        a1 = vshlq_n_u32(a1, 8);
        a2 = vshlq_n_u32(a2, 8);
        a3 = vshlq_n_u32(a3, 8);
    } else if (shift_bits == 16u) {
        a0 = vshlq_n_u32(a0, 16);
        a1 = vshlq_n_u32(a1, 16);
        a2 = vshlq_n_u32(a2, 16);
        a3 = vshlq_n_u32(a3, 16);
    }
    vst1q_u32(dst16 +  0u, vaddq_u32(vld1q_u32(dst16 +  0u), a0));
    vst1q_u32(dst16 +  4u, vaddq_u32(vld1q_u32(dst16 +  4u), a1));
    vst1q_u32(dst16 +  8u, vaddq_u32(vld1q_u32(dst16 +  8u), a2));
    vst1q_u32(dst16 + 12u, vaddq_u32(vld1q_u32(dst16 + 12u), a3));
}

__attribute__((noinline)) void tep_score_batch16(
    const uint64_t *batch_words,
    uint32_t num_words,
    const uint8_t *lut_lo,
    const uint8_t *lut_mid,
    const uint8_t *lut_top,
    const uint32_t *batch_piv_dis,
    uint8_t *xpose_scratch,
    uint32_t *out_dis_q8) noexcept {
    vst1q_u32(out_dis_q8 +  0u, vld1q_u32(batch_piv_dis +  0u));
    vst1q_u32(out_dis_q8 +  4u, vld1q_u32(batch_piv_dis +  4u));
    vst1q_u32(out_dis_q8 +  8u, vld1q_u32(batch_piv_dis +  8u));
    vst1q_u32(out_dis_q8 + 12u, vld1q_u32(batch_piv_dis + 12u));
    for (uint32_t w = 0u; w < num_words; ++w) {
        transpose_16x64_to_bytes_neon(batch_words + w * 16u, xpose_scratch);
        const uint32_t off_w = w * 256u;
        ldpc_udot_plane8(xpose_scratch, lut_lo  + off_w,  0u, out_dis_q8);
        ldpc_udot_plane8(xpose_scratch, lut_mid + off_w,  8u, out_dis_q8);
        ldpc_udot_plane8(xpose_scratch, lut_top + off_w, 16u, out_dis_q8);
    }
}

void pack_le64_to_msb(
    const uint64_t *src_le64,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const uint32_t total_bytes = (bit_count + 7u) >> 3u;
    const uint8_t *src8 = reinterpret_cast<const uint8_t *>(src_le64);
    uint32_t B = 0u;
    for (; B + 16u <= total_bytes; B += 16u) {
        vst1q_u8(dst_msb + B, vrbitq_u8(vld1q_u8(src8 + B)));
    }
    scalar_pack_le64_to_msb_range(src_le64, B, bit_count, dst_msb);
}

void osd_prep_gnp_luts(
    const uint64_t *rows_4w, uint32_t k_eff, const uint16_t *nonpiv_cols, uint32_t m_np,
    const uint16_t *chan_abs_q8, uint64_t *g_np_wm, uint8_t *lut_lo, uint8_t *lut_mid, uint8_t *lut_top) noexcept {
    // Gather 16 nonpivot bits from a 256-bit generator row. The bit weights
    // are disjoint in each half, so pairwise addition packs them exactly.
    const uint8x16_t weights = vld1q_u8(kBitWeights16);
    for (uint32_t i = 0; i < k_eff; ++i) {
        const uint64_t *row = rows_4w + 4u * i;
        const uint8x16x2_t bytes = vld1q_u8_x2(reinterpret_cast<const uint8_t *>(row));
        for (uint32_t w = 0; w < 3u; ++w) {
            uint64_t packed = 0;
            const uint32_t start = w * 64u;
            const uint32_t end = m_np < start + 64u ? m_np : start + 64u;
            uint32_t b = start;
            for (; b + 16u <= end; b += 16u) {
                const uint8x16_t col = vmovn_high_u16(vmovn_u16(vld1q_u16(nonpiv_cols + b)),
                                                       vld1q_u16(nonpiv_cols + b + 8));
                const uint8x16_t data = vqtbl2q_u8(bytes, vshrq_n_u8(col, 3));
                const uint8x16_t bit = vshlq_u8(vdupq_n_u8(1),
                    vreinterpretq_s8_u8(vandq_u8(col, vdupq_n_u8(7))));
                const uint8x16_t bits = vandq_u8(vtstq_u8(data, bit), weights);
                const uint8x8_t pairs = vpadd_u8(vget_low_u8(bits), vget_high_u8(bits));
                const uint8x8_t quads = vpadd_u8(pairs, pairs);
                const uint16_t pair = vget_lane_u16(vreinterpret_u16_u8(vpadd_u8(quads, quads)), 0);
                packed |= static_cast<uint64_t>(pair) << (b - start);
            }
            for (; b < end; ++b) {
                const uint32_t col = nonpiv_cols[b];
                packed |= ((row[col >> 6u] >> (col & 63u)) & 1u) << (b - start);
            }
            g_np_wm[w * 256u + i] = packed;
        }
    }
    build_osd_cost_luts(nonpiv_cols, m_np, chan_abs_q8, lut_lo, lut_mid, lut_top);
}

uint32_t osd_feed_prefix(const OsdFeedArgs *a, uint32_t *io_i, uint32_t *io_slot) noexcept {
    if (*io_slot != 0u) {
        return generic_osd_feed_prefix<tep_score_batch16>(a, io_i, io_slot);
    }
    uint32_t i = *io_i;
    const uint32_t j_len = a->j_len;
    const uint32_t nw = a->num_np_words;
    const uint64_t np0 = a->np_base[0];
    const uint64_t np1 = a->np_base[1];
    const uint64_t np2 = a->np_base[2];
    const int32_t cbase = a->cost_base;
    const uint64_t * __restrict__ g0 = a->g_np_wm;
    const uint64_t * __restrict__ g1 = a->g_np_wm + 256u;
    const uint64_t * __restrict__ g2 = a->g_np_wm + 512u;
    const int32_t  * __restrict__ pd = a->piv_delta;
    uint64_t * __restrict__ bw = a->batch_words;
    uint32_t * __restrict__ bp = a->batch_piv_dis;
    uint32_t * __restrict__ bm = a->batch_meta;
    uint32_t * __restrict__ od = a->batch_out_dis;
    const uint32_t mbase = a->meta_base;
    const uint32_t worst = a->worst_u32;

    while (i + 16u <= j_len) {
        uint64_t np0_v = np0, np1_v = np1, np2_v = np2;
        int32_t cbase_v = cbase;
        asm volatile("" : "+r"(np0_v), "+r"(np1_v), "+r"(np2_v), "+r"(cbase_v));
        { const uint64x2_t vnp0 = vdupq_n_u64(np0_v);
          for (uint32_t t = 0u; t < 16u; t += 2u) { vst1q_u64(bw + t, veorq_u64(vnp0, vld1q_u64(g0 + i + t))); } }
        if (nw >= 2u) {
            { const uint64x2_t vnp1 = vdupq_n_u64(np1_v);
              for (uint32_t t = 0u; t < 16u; t += 2u) { vst1q_u64(bw + 16u + t, veorq_u64(vnp1, vld1q_u64(g1 + i + t))); } }
            if (nw >= 3u) {
                { const uint64x2_t vnp2 = vdupq_n_u64(np2_v);
                  for (uint32_t t = 0u; t < 16u; t += 2u) { vst1q_u64(bw + 32u + t, veorq_u64(vnp2, vld1q_u64(g2 + i + t))); } }
            }
        }
        { const int32x4_t vcbase = vdupq_n_s32(cbase_v);
          for (uint32_t t = 0u; t < 16u; t += 4u) { vst1q_u32(bp + t, vreinterpretq_u32_s32(vaddq_s32(vcbase, vld1q_s32(pd + i + t)))); } }
        tep_score_batch16(bw, nw, a->lut_lo, a->lut_mid, a->lut_top, bp, a->xpose_scratch, od);
        const uint32_t base_i = i;
        i += 16u;
        const uint32x4_t m01 = vminq_u32(vld1q_u32(od + 0u), vld1q_u32(od + 4u));
        const uint32x4_t m23 = vminq_u32(vld1q_u32(od + 8u), vld1q_u32(od + 12u));
        if (vminvq_u32(vminq_u32(m01, m23)) <= worst) {
            for (uint32_t t = 0u; t < 16u; ++t) {
                bm[t] = mbase | ((base_i + t) << 8u);
            }
            *io_i = i;
            *io_slot = 0u;
            return 1u;
        }
    }
    *io_i = i;
    return generic_osd_feed_prefix<tep_score_batch16>(a, io_i, io_slot);
}

} // namespace
} // namespace k_neon_sha3

extern const LdpcKernelTable kLdpcTableNeonSha3 = {
    k_neon_sha3::init_var_totals_q8,
    k_neon_sha3::bp_layered_sweep,
    k_neon_sha3::slice_and_check_syndrome,
    k_neon_sha3::gauss_jordan_rref_256,
    k_neon_sha3::tep_score_batch16,
    k_neon_sha3::osd_prep_gnp_luts,
    k_neon_sha3::osd_feed_prefix,
    k_neon_sha3::pack_le64_to_msb,
};

} // namespace bobcat::ldpc

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_ldpc_kernels_neon_sha3 = int; }
