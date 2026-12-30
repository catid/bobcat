/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — WebAssembly SIMD128 Kernel TU for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/checked.hpp"
#include <string.h>
#include "ldpc/kernels_common.hpp"
#include <wasm_simd128.h>

namespace bobcat::ldpc {

namespace k_wasm_simd128 {
namespace {

static inline v128_t wasm_swizzle_nib(v128_t lut, v128_t idx) noexcept {
#if defined(BOBCAT_HAS_WASM_RELAXED_SIMD)
    return __builtin_wasm_relaxed_swizzle_i8x16(lut, idx);
#else
    return wasm_i8x16_swizzle(lut, idx);
#endif
}

alignas(16) static constexpr uint16_t kLaneIdx0_7[8] = {
    0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u
};
alignas(16) static constexpr uint16_t kLaneIdx8_15[8] = {
    8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u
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
alignas(16) static constexpr uint8_t kNibRevLo[16] = {
    0x00u, 0x80u, 0x40u, 0xC0u, 0x20u, 0xA0u, 0x60u, 0xE0u,
    0x10u, 0x90u, 0x50u, 0xD0u, 0x30u, 0xB0u, 0x70u, 0xF0u
};
alignas(16) static constexpr uint8_t kNibRevHi[16] = {
    0x00u, 0x08u, 0x04u, 0x0Cu, 0x02u, 0x0Au, 0x06u, 0x0Eu,
    0x01u, 0x09u, 0x05u, 0x0Du, 0x03u, 0x0Bu, 0x07u, 0x0Fu
};

static inline uint16_t hmin_u16_wasm(v128_t v) noexcept {
    v128_t t = wasm_u16x8_min(v, wasm_i32x4_shuffle(v, v, 2, 3, 0, 1));
    t = wasm_u16x8_min(t, wasm_i32x4_shuffle(t, t, 1, 0, 3, 2));
    const uint32_t w = wasm_u32x4_extract_lane(t, 0);
    const uint16_t a = static_cast<uint16_t>(w & 0xFFFFu);
    const uint16_t b = static_cast<uint16_t>(w >> 16u);
    return (a < b) ? a : b;
}

static inline void init_segment_wasm(
    const int16_t *llrs_q8,
    uint32_t w_start,
    uint32_t count,
    uint32_t v_offset,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    const v128_t v_min_clamp = wasm_i16x8_const_splat(-32767);
    const v128_t v_4096      = wasm_i16x8_const_splat(4096);
    const v128_t v_15        = wasm_i16x8_const_splat(15);
    const v128_t v_1         = wasm_i16x8_const_splat(1);
    const v128_t v_127       = wasm_i16x8_const_splat(127);

    uint32_t i = 0u;
    for (; i + 16u <= count; i += 16u) {
        const uint32_t w = w_start + i;
        const uint32_t v = w + v_offset;
        const v128_t x0 = wasm_v128_load(llrs_q8 + w);
        const v128_t x1 = wasm_v128_load(llrs_q8 + w + 8u);

        const v128_t u0 = wasm_i16x8_abs(wasm_i16x8_max(x0, v_min_clamp));
        const v128_t u1 = wasm_i16x8_abs(wasm_i16x8_max(x1, v_min_clamp));
        wasm_v128_store(chan_abs_q8 + v, u0);
        wasm_v128_store(chan_abs_q8 + v + 8u, u1);

        const v128_t neg0 = wasm_i16x8_shr(x0, 15);
        const v128_t neg1 = wasm_i16x8_shr(x1, 15);

        const v128_t uc0 = wasm_i16x8_min(u0, v_4096);
        const v128_t uc1 = wasm_i16x8_min(u1, v_4096);
        const v128_t q0  = wasm_v128_and(wasm_u16x8_shr(uc0, 5), v_1);
        const v128_t q1  = wasm_v128_and(wasm_u16x8_shr(uc1, 5), v_1);
        v128_t m0 = wasm_i16x8_min(wasm_u16x8_shr(wasm_i16x8_add(wasm_i16x8_add(uc0, v_15), q0), 5), v_127);
        v128_t m1 = wasm_i16x8_min(wasm_u16x8_shr(wasm_i16x8_add(wasm_i16x8_add(uc1, v_15), q1), 5), v_127);
        m0 = wasm_i16x8_sub(wasm_v128_xor(m0, neg0), neg0);
        m1 = wasm_i16x8_sub(wasm_v128_xor(m1, neg1), neg1);
        wasm_v128_store(var_tot + v, m0);
        wasm_v128_store(var_tot + v + 8u, m1);

        const uint64_t mask16 = static_cast<uint64_t>(
            static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_i8x16_narrow_i16x8(neg0, neg1))));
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
    init_segment_wasm(llrs_q8, 0u, s_sent, 0u, var_tot, chan_hard_words, chan_abs_q8);
    for (uint32_t v = s_sent; v < k_parent; ++v) {
        var_tot[v] = -16384;
        chan_abs_q8[v] = 0u;
        chan_hard_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
    }
    init_segment_wasm(
        llrs_q8, s_sent, n_wire - s_sent, k_parent - s_sent, var_tot, chan_hard_words, chan_abs_q8);
}

template<unsigned Degree>
static inline void short_check(const uint16_t *__restrict__ cols, int16_t *__restrict__ totals,
                               int8_t *__restrict__ messages, uint32_t scale) noexcept {
    alignas(16) int16_t vals_arr[8] = {};
    for (unsigned i = 0u; i < Degree; ++i) {
        vals_arr[i] = totals[cols[i]];
    }
    const v128_t values = wasm_v128_load(vals_arr);

    v128_t prev16;
    if constexpr (Degree == 8u) {
        prev16 = wasm_i16x8_load8x8(messages);
    } else {
        alignas(8) int8_t prev_arr[8] = {};
        for (unsigned i = 0u; i < Degree; ++i) {
            prev_arr[i] = messages[i];
        }
        prev16 = wasm_i16x8_load8x8(prev_arr);
    }

    const v128_t diff = wasm_i16x8_sub(values, prev16);
    const v128_t signs = wasm_i16x8_shr(diff, 15);
    uint32_t sm = static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_i8x16_narrow_i16x8(signs, wasm_i16x8_const_splat(0))));
    sm ^= (sm >> 4u);
    sm ^= (sm >> 2u);
    const v128_t parity = wasm_i16x8_splat(static_cast<int16_t>(-static_cast<int32_t>((sm ^ (sm >> 1u)) & 1u)));
    const v128_t other_sign = wasm_v128_xor(signs, parity);

    const v128_t mag = wasm_u16x8_min(wasm_i16x8_abs(diff), wasm_u16x8_const_splat(127u));
    const v128_t x = wasm_v128_or(mag, wasm_v128_not(wasm_v128_load(kActiveMask16[Degree])));
    const v128_t sibling = wasm_i16x8_shuffle(x, x, 1, 0, 3, 2, 5, 4, 7, 6);
    const v128_t pair = wasm_u16x8_min(x, sibling);
    const v128_t other_pair = wasm_i16x8_shuffle(pair, pair, 2, 3, 0, 1, 6, 7, 4, 5);
    const v128_t half = wasm_u16x8_min(pair, other_pair);
    const v128_t other = wasm_u16x8_min(wasm_u16x8_min(sibling, other_pair), wasm_i32x4_shuffle(half, half, 2, 3, 0, 1));

    const v128_t scaled = wasm_u16x8_shr(wasm_i16x8_mul(other, wasm_u16x8_splat(static_cast<uint16_t>(scale))), 3);
    const v128_t update = wasm_i16x8_sub(wasm_v128_xor(scaled, other_sign), other_sign);
    const v128_t result = wasm_i16x8_add(diff, update);
    const v128_t packed = wasm_i8x16_narrow_i16x8(update, update);

    if constexpr (Degree == 8u) {
        wasm_v128_store64_lane(messages, packed, 0);
    } else {
        wasm_v128_store32_lane(messages, packed, 0);
        if constexpr (Degree >= 6u) {
            wasm_v128_store16_lane(messages + 4u, packed, 2);
        }
        if constexpr (Degree % 2u != 0u) {
            wasm_v128_store8_lane(messages + Degree - 1u, packed, Degree - 1u);
        }
    }

    alignas(16) int16_t res_arr[8];
    wasm_v128_store(res_arr, result);
    for (unsigned i = 0u; i < Degree; ++i) {
        totals[cols[i]] = res_arr[i];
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
    const v128_t zero   = wasm_i16x8_const_splat(0);
    const v128_t v_p127 = wasm_i16x8_const_splat(127);
    const v128_t v_n127 = wasm_i16x8_const_splat(-127);
    const v128_t v_2000 = wasm_u16x8_const_splat(2000u);
    const v128_t v_idx0 = wasm_v128_load(kLaneIdx0_7);
    const v128_t v_idx1 = wasm_v128_load(kLaneIdx8_15);

    wasm_v128_store(row_scratch, zero);
    wasm_v128_store(row_scratch + 8, zero);

    int8_t *msg_out = reinterpret_cast<int8_t *>(row_scratch + 32);

    for (uint32_t r = 0u; r < m_rows; ++r) {
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        const uint32_t deg = e1 - e0;
        switch (deg) {
            case 6u: short_check<6u>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
            case 7u: short_check<7u>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
            case 8u: short_check<8u>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
            case 4u: short_check<4u>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
            case 5u: short_check<5u>(check_cols + e0, var_tot, edge_msg + e0, scale_num); continue;
        }

        for (uint32_t i = 0u; i < deg; ++i) {
            const uint32_t col = check_cols[e0 + i];
            row_scratch[i] = static_cast<int16_t>(
                static_cast<int32_t>(var_tot[col]) - static_cast<int32_t>(edge_msg[e0 + i]));
        }

        if (deg <= 8u) {
            const v128_t v_diff = wasm_v128_load(row_scratch);
            const v128_t v_act  = wasm_v128_load(kActiveMask16[deg]);
            const v128_t v_dm   = wasm_v128_and(v_diff, v_act);
            const v128_t v_x    = wasm_i16x8_max(wasm_i16x8_min(v_dm, v_p127), v_n127);
            const v128_t v_neg  = wasm_i16x8_shr(v_x, 15);
            const v128_t v_abs  = wasm_v128_or(wasm_i16x8_abs(v_x), wasm_v128_andnot(v_2000, v_act));

            uint32_t sm = static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_i8x16_narrow_i16x8(v_neg, zero)));
            sm ^= (sm >> 4u);
            sm ^= (sm >> 2u);
            const int16_t tot_mask = static_cast<int16_t>(-static_cast<int32_t>((sm ^ (sm >> 1u)) & 1u));

            const uint16_t m1t  = hmin_u16_wasm(wasm_v128_or(wasm_i16x8_shl(v_abs, 4), v_idx0));
            const uint32_t min1 = static_cast<uint32_t>(m1t) >> 4u;
            const uint32_t idx1 = static_cast<uint32_t>(m1t) & 15u;
            const v128_t v_eq   = wasm_i16x8_eq(v_idx0, wasm_u16x8_splat(static_cast<uint16_t>(idx1)));
            const uint32_t min2 = hmin_u16_wasm(wasm_v128_or(v_abs, wasm_v128_and(v_eq, v_2000)));

            const v128_t vs1   = wasm_i16x8_splat(static_cast<int16_t>((scale_num * min1) >> 3u));
            const v128_t vs2   = wasm_i16x8_splat(static_cast<int16_t>((scale_num * min2) >> 3u));
            const v128_t v_mag = wasm_v128_bitselect(vs2, vs1, v_eq);
            const v128_t v_oneg = wasm_v128_xor(v_neg, wasm_i16x8_splat(tot_mask));
            const v128_t v_new  = wasm_i16x8_sub(wasm_v128_xor(v_mag, v_oneg), v_oneg);

            wasm_v128_store(row_scratch + 16, wasm_i16x8_add(v_diff, v_new));
            wasm_v128_store(msg_out, wasm_i8x16_narrow_i16x8(v_new, v_new));
        } else {
            const v128_t vd0 = wasm_v128_load(row_scratch);
            const v128_t vd1 = wasm_v128_load(row_scratch + 8);
            const v128_t va0 = wasm_v128_load(kActiveMask16[deg]);
            const v128_t va1 = wasm_v128_load(kActiveMask16[deg] + 8);

            const v128_t vx0 = wasm_i16x8_max(wasm_i16x8_min(wasm_v128_and(vd0, va0), v_p127), v_n127);
            const v128_t vx1 = wasm_i16x8_max(wasm_i16x8_min(wasm_v128_and(vd1, va1), v_p127), v_n127);
            const v128_t vn0 = wasm_i16x8_shr(vx0, 15);
            const v128_t vn1 = wasm_i16x8_shr(vx1, 15);
            const v128_t vb0 = wasm_v128_or(wasm_i16x8_abs(vx0), wasm_v128_andnot(v_2000, va0));
            const v128_t vb1 = wasm_v128_or(wasm_i16x8_abs(vx1), wasm_v128_andnot(v_2000, va1));

            uint32_t sm = static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_i8x16_narrow_i16x8(vn0, vn1)));
            sm ^= (sm >> 8u);
            sm ^= (sm >> 4u);
            sm ^= (sm >> 2u);
            const int16_t tot_mask = static_cast<int16_t>(-static_cast<int32_t>((sm ^ (sm >> 1u)) & 1u));

            const v128_t vt0 = wasm_v128_or(wasm_i16x8_shl(vb0, 4), v_idx0);
            const v128_t vt1 = wasm_v128_or(wasm_i16x8_shl(vb1, 4), v_idx1);
            const uint16_t m1t  = hmin_u16_wasm(wasm_u16x8_min(vt0, vt1));
            const uint32_t min1 = static_cast<uint32_t>(m1t) >> 4u;
            const uint32_t idx1 = static_cast<uint32_t>(m1t) & 15u;

            const v128_t v_id = wasm_u16x8_splat(static_cast<uint16_t>(idx1));
            const v128_t veq0 = wasm_i16x8_eq(v_idx0, v_id);
            const v128_t veq1 = wasm_i16x8_eq(v_idx1, v_id);
            const uint32_t min2 = hmin_u16_wasm(wasm_u16x8_min(
                wasm_v128_or(vb0, wasm_v128_and(veq0, v_2000)),
                wasm_v128_or(vb1, wasm_v128_and(veq1, v_2000))));

            const v128_t vs1 = wasm_i16x8_splat(static_cast<int16_t>((scale_num * min1) >> 3u));
            const v128_t vs2 = wasm_i16x8_splat(static_cast<int16_t>((scale_num * min2) >> 3u));
            const v128_t vtm = wasm_i16x8_splat(tot_mask);

            const v128_t vm0 = wasm_v128_bitselect(vs2, vs1, veq0);
            const v128_t vm1 = wasm_v128_bitselect(vs2, vs1, veq1);
            const v128_t vo0 = wasm_v128_xor(vn0, vtm);
            const v128_t vo1 = wasm_v128_xor(vn1, vtm);
            const v128_t vnew0 = wasm_i16x8_sub(wasm_v128_xor(vm0, vo0), vo0);
            const v128_t vnew1 = wasm_i16x8_sub(wasm_v128_xor(vm1, vo1), vo1);

            wasm_v128_store(row_scratch + 16, wasm_i16x8_add(vd0, vnew0));
            wasm_v128_store(row_scratch + 24, wasm_i16x8_add(vd1, vnew1));
            wasm_v128_store(msg_out, wasm_i8x16_narrow_i16x8(vnew0, vnew1));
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
    const v128_t v_one8 = wasm_u8x16_const_splat(1u);
    uint32_t v = 0u;
    for (; v + 16u <= n_parent; v += 16u) {
        const v128_t t0 = wasm_i16x8_shr(wasm_v128_load(var_tot + v), 15);
        const v128_t t1 = wasm_i16x8_shr(wasm_v128_load(var_tot + v + 8u), 15);
        const v128_t pk = wasm_i8x16_narrow_i16x8(t0, t1);
        wasm_v128_store(hard_bits + v, wasm_v128_and(pk, v_one8));
        const uint64_t m16 = static_cast<uint64_t>(static_cast<uint32_t>(wasm_i8x16_bitmask(pk)));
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
            const v128_t a0 = wasm_v128_load(rows_4w + 4u * piv);
            const v128_t a1 = wasm_v128_load(rows_4w + 4u * piv + 2u);
            const v128_t b0 = wasm_v128_load(rows_4w + 4u * p_row);
            const v128_t b1 = wasm_v128_load(rows_4w + 4u * p_row + 2u);
            wasm_v128_store(rows_4w + 4u * piv, b0);
            wasm_v128_store(rows_4w + 4u * piv + 2u, b1);
            wasm_v128_store(rows_4w + 4u * p_row, a0);
            wasm_v128_store(rows_4w + 4u * p_row + 2u, a1);
        }
        const v128_t vp0 = wasm_v128_load(rows_4w + 4u * piv);
        const v128_t vp1 = wasm_v128_load(rows_4w + 4u * piv + 2u);
        for (uint32_t r = 0u; r < k_rows; ++r) {
            if (r == piv) {
                continue;
            }
            if (((rows_4w[4u * r + w] >> b) & 1ULL) != 0ULL) {
                wasm_v128_store(rows_4w + 4u * r, wasm_v128_xor(wasm_v128_load(rows_4w + 4u * r), vp0));
                wasm_v128_store(rows_4w + 4u * r + 2u, wasm_v128_xor(wasm_v128_load(rows_4w + 4u * r + 2u), vp1));
            }
        }
        piv_cols_out[piv++] = col;
    }
    return piv;
}

static inline void transpose_16x64_to_bytes_wasm(
    const uint64_t *w16,
    uint8_t *dst128) noexcept {
    const v128_t r0 = wasm_v128_load(w16 + 0);
    const v128_t r1 = wasm_v128_load(w16 + 2);
    const v128_t p0 = wasm_i8x16_shuffle(r0, r0, 0,8, 1,9, 2,10, 3,11, 4,12, 5,13, 6,14, 7,15);
    const v128_t p1 = wasm_i8x16_shuffle(r1, r1, 0,8, 1,9, 2,10, 3,11, 4,12, 5,13, 6,14, 7,15);
    const v128_t q0_lo = wasm_i16x8_shuffle(p0, p1, 0,8, 1,9, 2,10, 3,11);
    const v128_t q0_hi = wasm_i16x8_shuffle(p0, p1, 4,12, 5,13, 6,14, 7,15);

    const v128_t r2 = wasm_v128_load(w16 + 4);
    const v128_t r3 = wasm_v128_load(w16 + 6);
    const v128_t p2 = wasm_i8x16_shuffle(r2, r2, 0,8, 1,9, 2,10, 3,11, 4,12, 5,13, 6,14, 7,15);
    const v128_t p3 = wasm_i8x16_shuffle(r3, r3, 0,8, 1,9, 2,10, 3,11, 4,12, 5,13, 6,14, 7,15);
    const v128_t q1_lo = wasm_i16x8_shuffle(p2, p3, 0,8, 1,9, 2,10, 3,11);
    const v128_t q1_hi = wasm_i16x8_shuffle(p2, p3, 4,12, 5,13, 6,14, 7,15);

    const v128_t r4 = wasm_v128_load(w16 + 8);
    const v128_t r5 = wasm_v128_load(w16 + 10);
    const v128_t p4 = wasm_i8x16_shuffle(r4, r4, 0,8, 1,9, 2,10, 3,11, 4,12, 5,13, 6,14, 7,15);
    const v128_t p5 = wasm_i8x16_shuffle(r5, r5, 0,8, 1,9, 2,10, 3,11, 4,12, 5,13, 6,14, 7,15);
    const v128_t q2_lo = wasm_i16x8_shuffle(p4, p5, 0,8, 1,9, 2,10, 3,11);
    const v128_t q2_hi = wasm_i16x8_shuffle(p4, p5, 4,12, 5,13, 6,14, 7,15);

    const v128_t r6 = wasm_v128_load(w16 + 12);
    const v128_t r7 = wasm_v128_load(w16 + 14);
    const v128_t p6 = wasm_i8x16_shuffle(r6, r6, 0,8, 1,9, 2,10, 3,11, 4,12, 5,13, 6,14, 7,15);
    const v128_t p7 = wasm_i8x16_shuffle(r7, r7, 0,8, 1,9, 2,10, 3,11, 4,12, 5,13, 6,14, 7,15);
    const v128_t q3_lo = wasm_i16x8_shuffle(p6, p7, 0,8, 1,9, 2,10, 3,11);
    const v128_t q3_hi = wasm_i16x8_shuffle(p6, p7, 4,12, 5,13, 6,14, 7,15);

    const v128_t s0_01 = wasm_i32x4_shuffle(q0_lo, q1_lo, 0,4, 1,5);
    const v128_t s0_23 = wasm_i32x4_shuffle(q0_lo, q1_lo, 2,6, 3,7);
    const v128_t s1_01 = wasm_i32x4_shuffle(q2_lo, q3_lo, 0,4, 1,5);
    const v128_t s1_23 = wasm_i32x4_shuffle(q2_lo, q3_lo, 2,6, 3,7);

    wasm_v128_store(dst128 +   0, wasm_i64x2_shuffle(s0_01, s1_01, 0, 2));
    wasm_v128_store(dst128 +  16, wasm_i64x2_shuffle(s0_01, s1_01, 1, 3));
    wasm_v128_store(dst128 +  32, wasm_i64x2_shuffle(s0_23, s1_23, 0, 2));
    wasm_v128_store(dst128 +  48, wasm_i64x2_shuffle(s0_23, s1_23, 1, 3));

    const v128_t s0_45 = wasm_i32x4_shuffle(q0_hi, q1_hi, 0,4, 1,5);
    const v128_t s0_67 = wasm_i32x4_shuffle(q0_hi, q1_hi, 2,6, 3,7);
    const v128_t s1_45 = wasm_i32x4_shuffle(q2_hi, q3_hi, 0,4, 1,5);
    const v128_t s1_67 = wasm_i32x4_shuffle(q2_hi, q3_hi, 2,6, 3,7);

    wasm_v128_store(dst128 +  64, wasm_i64x2_shuffle(s0_45, s1_45, 0, 2));
    wasm_v128_store(dst128 +  80, wasm_i64x2_shuffle(s0_45, s1_45, 1, 3));
    wasm_v128_store(dst128 +  96, wasm_i64x2_shuffle(s0_67, s1_67, 0, 2));
    wasm_v128_store(dst128 + 112, wasm_i64x2_shuffle(s0_67, s1_67, 1, 3));
}

void tep_score_batch16(
    const uint64_t *batch_words,
    uint32_t num_words,
    const uint8_t *lut_lo,
    const uint8_t *lut_mid,
    const uint8_t *lut_top,
    const uint32_t *batch_piv_dis,
    uint8_t *xpose_scratch,
    uint32_t *out_dis_q8) noexcept {
    const v128_t mask0f = wasm_u8x16_const_splat(0x0Fu);
    const v128_t zero   = wasm_i16x8_const_splat(0);

    v128_t acc_lo_0  = zero;
    v128_t acc_lo_1  = zero;
    v128_t acc_mid_0 = zero;
    v128_t acc_mid_1 = zero;
    v128_t acc_top   = zero;

    for (uint32_t w = 0u; w < num_words; ++w) {
        transpose_16x64_to_bytes_wasm(batch_words + w * 16u, xpose_scratch);
        const uint32_t base_g = w * 16u;
        for (uint32_t B = 0u; B < 8u; ++B) {
            const v128_t bv   = wasm_v128_load(xpose_scratch + 16u * B);
            const v128_t nib0 = wasm_v128_and(bv, mask0f);
            const v128_t nib1 = wasm_v128_and(wasm_u16x8_shr(bv, 4), mask0f);

            const uint32_t off0 = (base_g + 2u * B) * 16u;
            const uint32_t off1 = off0 + 16u;

            const v128_t lo0 = wasm_swizzle_nib(wasm_v128_load(lut_lo + off0), nib0);
            const v128_t lo1 = wasm_swizzle_nib(wasm_v128_load(lut_lo + off1), nib1);
            acc_lo_0 = wasm_i16x8_add(acc_lo_0, wasm_i16x8_add(wasm_u16x8_extend_low_u8x16(lo0), wasm_u16x8_extend_low_u8x16(lo1)));
            acc_lo_1 = wasm_i16x8_add(acc_lo_1, wasm_i16x8_add(wasm_u16x8_extend_high_u8x16(lo0), wasm_u16x8_extend_high_u8x16(lo1)));

            const v128_t md0 = wasm_swizzle_nib(wasm_v128_load(lut_mid + off0), nib0);
            const v128_t md1 = wasm_swizzle_nib(wasm_v128_load(lut_mid + off1), nib1);
            acc_mid_0 = wasm_i16x8_add(acc_mid_0, wasm_i16x8_add(wasm_u16x8_extend_low_u8x16(md0), wasm_u16x8_extend_low_u8x16(md1)));
            acc_mid_1 = wasm_i16x8_add(acc_mid_1, wasm_i16x8_add(wasm_u16x8_extend_high_u8x16(md0), wasm_u16x8_extend_high_u8x16(md1)));

            const v128_t tp0 = wasm_swizzle_nib(wasm_v128_load(lut_top + off0), nib0);
            const v128_t tp1 = wasm_swizzle_nib(wasm_v128_load(lut_top + off1), nib1);
            acc_top = wasm_i8x16_add(acc_top, wasm_i8x16_add(tp0, tp1));
        }
    }

    const v128_t top_0_7  = wasm_u16x8_extend_low_u8x16(acc_top);
    const v128_t top_8_15 = wasm_u16x8_extend_high_u8x16(acc_top);

    const v128_t weights = wasm_i16x8_const(1, 256, 1, 256, 1, 256, 1, 256);
    const v128_t lm0 = wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(acc_lo_0, acc_mid_0, 0,8, 1,9, 2,10, 3,11), weights);
    const v128_t lm1 = wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(acc_lo_0, acc_mid_0, 4,12, 5,13, 6,14, 7,15), weights);
    const v128_t lm2 = wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(acc_lo_1, acc_mid_1, 0,8, 1,9, 2,10, 3,11), weights);
    const v128_t lm3 = wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(acc_lo_1, acc_mid_1, 4,12, 5,13, 6,14, 7,15), weights);
    const v128_t d0 = wasm_i32x4_add(wasm_i32x4_add(wasm_v128_load(batch_piv_dis +  0), lm0), wasm_i32x4_shl(wasm_u32x4_extend_low_u16x8(top_0_7), 16));
    const v128_t d1 = wasm_i32x4_add(wasm_i32x4_add(wasm_v128_load(batch_piv_dis +  4), lm1), wasm_i32x4_shl(wasm_u32x4_extend_high_u16x8(top_0_7), 16));
    const v128_t d2 = wasm_i32x4_add(wasm_i32x4_add(wasm_v128_load(batch_piv_dis +  8), lm2), wasm_i32x4_shl(wasm_u32x4_extend_low_u16x8(top_8_15), 16));
    const v128_t d3 = wasm_i32x4_add(wasm_i32x4_add(wasm_v128_load(batch_piv_dis + 12), lm3), wasm_i32x4_shl(wasm_u32x4_extend_high_u16x8(top_8_15), 16));

    wasm_v128_store(out_dis_q8 +  0, d0);
    wasm_v128_store(out_dis_q8 +  4, d1);
    wasm_v128_store(out_dis_q8 +  8, d2);
    wasm_v128_store(out_dis_q8 + 12, d3);
}

void pack_le64_to_msb(
    const uint64_t *src_le64,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const uint32_t total_bytes = (bit_count + 7u) >> 3u;
    const uint8_t *src8 = reinterpret_cast<const uint8_t *>(src_le64);
    const v128_t mask0f = wasm_u8x16_const_splat(0x0Fu);
    const v128_t lut_lo = wasm_v128_load(kNibRevLo);
    const v128_t lut_hi = wasm_v128_load(kNibRevHi);

    uint32_t B = 0u;
    for (; B + 16u <= total_bytes; B += 16u) {
        const v128_t v = wasm_v128_load(src8 + B);
        const v128_t lo = wasm_v128_and(v, mask0f);
        const v128_t hi = wasm_v128_and(wasm_u16x8_shr(v, 4), mask0f);
        const v128_t rev = wasm_v128_or(wasm_swizzle_nib(lut_lo, lo), wasm_swizzle_nib(lut_hi, hi));
        wasm_v128_store(dst_msb + B, rev);
    }
    scalar_pack_le64_to_msb_range(src_le64, B, bit_count, dst_msb);
}

void osd_prep_gnp_luts(
    const uint64_t *rows_4w, uint32_t k_eff, const uint16_t *nonpiv_cols, uint32_t m_np,
    const uint16_t *chan_abs_q8, uint64_t *g_np_wm, uint8_t *lut_lo, uint8_t *lut_mid, uint8_t *lut_top) noexcept {
    const v128_t bit_lut = wasm_u8x16_const(1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    const v128_t c16 = wasm_u8x16_const_splat(16u);
    const v128_t c7 = wasm_u8x16_const_splat(7u);
    const v128_t c1f = wasm_u8x16_const_splat(0x1Fu);
    for (uint32_t i = 0u; i < k_eff; ++i) {
        const uint64_t *row = rows_4w + 4u * i;
        const uint8_t *row8 = reinterpret_cast<const uint8_t *>(row);
        const v128_t row_lo = wasm_v128_load(row8);
        const v128_t row_hi = wasm_v128_load(row8 + 16u);
        for (uint32_t w = 0u; w < 3u; ++w) {
            uint64_t packed = 0ULL;
            const uint32_t start = w * 64u;
            const uint32_t end = (m_np < start + 64u) ? m_np : (start + 64u);
            uint32_t b = start;
            for (; b + 16u <= end; b += 16u) {
                const v128_t c0 = wasm_v128_load(nonpiv_cols + b);
                const v128_t c1 = wasm_v128_load(nonpiv_cols + b + 8u);
                const v128_t col = wasm_i8x16_shuffle(c0, c1, 0,2,4,6,8,10,12,14, 16,18,20,22,24,26,28,30);
                const v128_t bidx = wasm_v128_and(wasm_u16x8_shr(col, 3), c1f);
                const v128_t data = wasm_v128_or(
                    wasm_i8x16_swizzle(row_lo, bidx),
                    wasm_i8x16_swizzle(row_hi, wasm_i8x16_sub(bidx, c16)));
                const v128_t bmask = wasm_i8x16_swizzle(bit_lut, wasm_v128_and(col, c7));
                const v128_t eq = wasm_i8x16_eq(wasm_v128_and(data, bmask), bmask);
                const uint32_t pair16 = static_cast<uint32_t>(wasm_i8x16_bitmask(eq));
                packed |= static_cast<uint64_t>(pair16) << (b - start);
            }
            for (; b < end; ++b) {
                const uint32_t col = nonpiv_cols[b];
                packed |= ((row[col >> 6u] >> (col & 63u)) & 1ULL) << (b - start);
            }
            g_np_wm[w * 256u + i] = packed;
        }
    }
    build_osd_cost_luts(nonpiv_cols, m_np, chan_abs_q8, lut_lo, lut_mid, lut_top);
}

uint32_t osd_feed_prefix(const OsdFeedArgs *args, uint32_t *io_i, uint32_t *io_slot) noexcept {
    return generic_osd_feed_prefix<tep_score_batch16>(args, io_i, io_slot);
}

} // namespace
} // namespace k_wasm_simd128

extern const LdpcKernelTable kLdpcTableWasmSimd128 = {
    k_wasm_simd128::init_var_totals_q8,
    k_wasm_simd128::bp_layered_sweep,
    k_wasm_simd128::slice_and_check_syndrome,
    k_wasm_simd128::gauss_jordan_rref_256,
    k_wasm_simd128::tep_score_batch16,
    k_wasm_simd128::osd_prep_gnp_luts,
    k_wasm_simd128::osd_feed_prefix,
    k_wasm_simd128::pack_le64_to_msb,
};

} // namespace bobcat::ldpc
