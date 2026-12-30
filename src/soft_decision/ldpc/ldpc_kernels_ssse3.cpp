/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — SSSE3 128-bit SIMD Kernel TU for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "ldpc/kernels_common.hpp"
#include <tmmintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif
namespace bobcat::ldpc {

namespace k_ssse3 {
namespace {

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

static inline uint16_t hmin_s16_ssse3(__m128i v) noexcept {
    __m128i t = _mm_min_epi16(v, _mm_shuffle_epi32(v, 0x4E));
    t = _mm_min_epi16(t, _mm_shuffle_epi32(t, 0xB1));
    t = _mm_min_epi16(t, _mm_shufflelo_epi16(t, 0xB1));
    return static_cast<uint16_t>(_mm_cvtsi128_si32(t) & 0xFFFF);
}

static inline void init_segment_ssse3(
    const int16_t *llrs_q8,
    uint32_t w_start,
    uint32_t count,
    uint32_t v_offset,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    const __m128i v_min_clamp = _mm_set1_epi16(-32767);
    const __m128i v_4096      = _mm_set1_epi16(4096);
    const __m128i v_15        = _mm_set1_epi16(15);
    const __m128i v_1         = _mm_set1_epi16(1);
    const __m128i v_127       = _mm_set1_epi16(127);

    uint32_t i = 0u;
    for (; i + 16u <= count; i += 16u) {
        const uint32_t w = w_start + i;
        const uint32_t v = w + v_offset;
        const __m128i x0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(llrs_q8 + w));
        const __m128i x1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(llrs_q8 + w + 8u));

        const __m128i xs0 = _mm_max_epi16(x0, v_min_clamp);
        const __m128i xs1 = _mm_max_epi16(x1, v_min_clamp);
        const __m128i u0  = _mm_abs_epi16(xs0);
        const __m128i u1  = _mm_abs_epi16(xs1);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(chan_abs_q8 + v), u0);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(chan_abs_q8 + v + 8u), u1);

        const __m128i neg0 = _mm_srai_epi16(x0, 15);
        const __m128i neg1 = _mm_srai_epi16(x1, 15);

        const __m128i uc0 = _mm_min_epi16(u0, v_4096);
        const __m128i uc1 = _mm_min_epi16(u1, v_4096);
        const __m128i q0  = _mm_and_si128(_mm_srli_epi16(uc0, 5), v_1);
        const __m128i q1  = _mm_and_si128(_mm_srli_epi16(uc1, 5), v_1);
        __m128i m0 = _mm_min_epi16(_mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(uc0, v_15), q0), 5), v_127);
        __m128i m1 = _mm_min_epi16(_mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(uc1, v_15), q1), 5), v_127);
        m0 = _mm_sub_epi16(_mm_xor_si128(m0, neg0), neg0);
        m1 = _mm_sub_epi16(_mm_xor_si128(m1, neg1), neg1);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(var_tot + v), m0);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(var_tot + v + 8u), m1);

        const uint64_t mask16 = static_cast<uint64_t>(
            static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(neg0, neg1))));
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
    init_segment_ssse3(llrs_q8, 0u, s_sent, 0u, var_tot, chan_hard_words, chan_abs_q8);
    for (uint32_t v = s_sent; v < k_parent; ++v) {
        var_tot[v] = -16384;
        chan_abs_q8[v] = 0u;
        chan_hard_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
    }
    init_segment_ssse3(
        llrs_q8, s_sent, n_wire - s_sent, k_parent - s_sent, var_tot, chan_hard_words, chan_abs_q8);
}

void bp_layered_sweep(
    uint32_t m_rows,
    const uint32_t *row_offsets,
    const uint16_t *check_cols,
    uint32_t scale_num,
    int16_t *var_tot,
    int8_t *edge_msg,
    int16_t *row_scratch) noexcept {
    const __m128i zero    = _mm_setzero_si128();
    const __m128i v_p127  = _mm_set1_epi16(127);
    const __m128i v_n127  = _mm_set1_epi16(-127);
    const __m128i v_2000  = _mm_set1_epi16(2000);
    const __m128i v_idx0  = _mm_load_si128(reinterpret_cast<const __m128i *>(kLaneIdx0_7));
    const __m128i v_idx1  = _mm_load_si128(reinterpret_cast<const __m128i *>(kLaneIdx8_15));

    _mm_storeu_si128(reinterpret_cast<__m128i *>(row_scratch), zero);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(row_scratch + 8), zero);

    int8_t *msg_out = reinterpret_cast<int8_t *>(row_scratch + 32);

    for (uint32_t r = 0u; r < m_rows; ++r) {
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        const uint32_t deg = e1 - e0;

        for (uint32_t i = 0u; i < deg; ++i) {
            const uint32_t col = check_cols[e0 + i];
            row_scratch[i] = static_cast<int16_t>(
                static_cast<int32_t>(var_tot[col]) - static_cast<int32_t>(edge_msg[e0 + i]));
        }

        if (deg <= 8u) {
            const __m128i v_diff = _mm_loadu_si128(reinterpret_cast<const __m128i *>(row_scratch));
            const __m128i v_act  = _mm_load_si128(reinterpret_cast<const __m128i *>(kActiveMask16[deg]));
            const __m128i v_dm   = _mm_and_si128(v_diff, v_act);
            const __m128i v_x    = _mm_max_epi16(_mm_min_epi16(v_dm, v_p127), v_n127);
            const __m128i v_neg  = _mm_srai_epi16(v_x, 15);
            const __m128i v_abs  = _mm_or_si128(_mm_abs_epi16(v_x), _mm_andnot_si128(v_act, v_2000));

            uint32_t sm = static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(v_neg, zero)));
            sm ^= (sm >> 4u);
            sm ^= (sm >> 2u);
            const int16_t tot_mask = static_cast<int16_t>(-static_cast<int32_t>((sm ^ (sm >> 1u)) & 1u));

            const uint16_t m1t  = hmin_s16_ssse3(_mm_or_si128(_mm_slli_epi16(v_abs, 4), v_idx0));
            const uint32_t min1 = static_cast<uint32_t>(m1t) >> 4u;
            const uint32_t idx1 = static_cast<uint32_t>(m1t) & 15u;
            const __m128i v_eq  = _mm_cmpeq_epi16(v_idx0, _mm_set1_epi16(static_cast<int16_t>(idx1)));
            const uint32_t min2 = hmin_s16_ssse3(_mm_or_si128(v_abs, _mm_and_si128(v_eq, v_2000)));

            const __m128i vs1 = _mm_set1_epi16(static_cast<int16_t>((scale_num * min1) >> 3u));
            const __m128i vs2 = _mm_set1_epi16(static_cast<int16_t>((scale_num * min2) >> 3u));
            const __m128i v_mag = _mm_or_si128(_mm_and_si128(v_eq, vs2), _mm_andnot_si128(v_eq, vs1));
            const __m128i v_oneg = _mm_xor_si128(v_neg, _mm_set1_epi16(tot_mask));
            const __m128i v_new  = _mm_sub_epi16(_mm_xor_si128(v_mag, v_oneg), v_oneg);
            const __m128i v_tot  = _mm_add_epi16(v_diff, v_new);

            _mm_storeu_si128(reinterpret_cast<__m128i *>(row_scratch + 16), v_tot);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(msg_out), _mm_packs_epi16(v_new, v_new));
        } else {
            const __m128i vd0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(row_scratch));
            const __m128i vd1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(row_scratch + 8));
            const __m128i va0 = _mm_load_si128(reinterpret_cast<const __m128i *>(kActiveMask16[deg]));
            const __m128i va1 = _mm_load_si128(reinterpret_cast<const __m128i *>(kActiveMask16[deg] + 8));

            const __m128i vx0 = _mm_max_epi16(_mm_min_epi16(_mm_and_si128(vd0, va0), v_p127), v_n127);
            const __m128i vx1 = _mm_max_epi16(_mm_min_epi16(_mm_and_si128(vd1, va1), v_p127), v_n127);
            const __m128i vn0 = _mm_srai_epi16(vx0, 15);
            const __m128i vn1 = _mm_srai_epi16(vx1, 15);
            const __m128i vb0 = _mm_or_si128(_mm_abs_epi16(vx0), _mm_andnot_si128(va0, v_2000));
            const __m128i vb1 = _mm_or_si128(_mm_abs_epi16(vx1), _mm_andnot_si128(va1, v_2000));

            uint32_t sm = static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(vn0, vn1)));
            sm ^= (sm >> 8u);
            sm ^= (sm >> 4u);
            sm ^= (sm >> 2u);
            const int16_t tot_mask = static_cast<int16_t>(-static_cast<int32_t>((sm ^ (sm >> 1u)) & 1u));

            const __m128i vt0 = _mm_or_si128(_mm_slli_epi16(vb0, 4), v_idx0);
            const __m128i vt1 = _mm_or_si128(_mm_slli_epi16(vb1, 4), v_idx1);
            const uint16_t m1t  = hmin_s16_ssse3(_mm_min_epi16(vt0, vt1));
            const uint32_t min1 = static_cast<uint32_t>(m1t) >> 4u;
            const uint32_t idx1 = static_cast<uint32_t>(m1t) & 15u;

            const __m128i v_id = _mm_set1_epi16(static_cast<int16_t>(idx1));
            const __m128i veq0 = _mm_cmpeq_epi16(v_idx0, v_id);
            const __m128i veq1 = _mm_cmpeq_epi16(v_idx1, v_id);
            const uint32_t min2 = hmin_s16_ssse3(_mm_min_epi16(
                _mm_or_si128(vb0, _mm_and_si128(veq0, v_2000)),
                _mm_or_si128(vb1, _mm_and_si128(veq1, v_2000))));

            const __m128i vs1 = _mm_set1_epi16(static_cast<int16_t>((scale_num * min1) >> 3u));
            const __m128i vs2 = _mm_set1_epi16(static_cast<int16_t>((scale_num * min2) >> 3u));
            const __m128i vtm = _mm_set1_epi16(tot_mask);

            const __m128i vm0 = _mm_or_si128(_mm_and_si128(veq0, vs2), _mm_andnot_si128(veq0, vs1));
            const __m128i vm1 = _mm_or_si128(_mm_and_si128(veq1, vs2), _mm_andnot_si128(veq1, vs1));
            const __m128i vo0 = _mm_xor_si128(vn0, vtm);
            const __m128i vo1 = _mm_xor_si128(vn1, vtm);
            const __m128i vnew0 = _mm_sub_epi16(_mm_xor_si128(vm0, vo0), vo0);
            const __m128i vnew1 = _mm_sub_epi16(_mm_xor_si128(vm1, vo1), vo1);

            _mm_storeu_si128(reinterpret_cast<__m128i *>(row_scratch + 16), _mm_add_epi16(vd0, vnew0));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(row_scratch + 24), _mm_add_epi16(vd1, vnew1));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(msg_out), _mm_packs_epi16(vnew0, vnew1));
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
    const __m128i v_one8 = _mm_set1_epi8(1);
    uint32_t v = 0u;
    for (; v + 16u <= n_parent; v += 16u) {
        const __m128i t0 = _mm_srai_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(var_tot + v)), 15);
        const __m128i t1 = _mm_srai_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(var_tot + v + 8u)), 15);
        const __m128i pk = _mm_packs_epi16(t0, t1);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(hard_bits + v), _mm_and_si128(pk, v_one8));
        const uint64_t m16 = static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(pk)));
        cw_words[v >> 6u] |= (m16 << (v & 63u));
    }
    for (; v < n_parent; ++v) {
        const uint8_t bit = static_cast<uint8_t>(var_tot[v] < 0 ? 1u : 0u);
        hard_bits[v] = bit;
        if (bit != 0u) {
            cw_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
        }
    }
    uint32_t shortened_changed = 0u;
    for (uint32_t sv = s_sent; sv < k_parent; ++sv) {
        shortened_changed |= static_cast<uint32_t>(hard_bits[sv] ^ 1u);
        hard_bits[sv] = 1u;
        cw_words[sv >> 6u] |= (uint64_t{1} << (sv & 63u));
    }
    // Pre-check above already verified all m_rows parity equations on var_tot sign bits;
    // when no shortened bit changed value, a second syndrome pass is 100% redundant.
    if (BOBCAT_LIKELY(shortened_changed == 0u)) {
        return 1u;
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
            __m128i a0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows_4w + 4u * piv));
            __m128i a1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows_4w + 4u * piv + 2u));
            __m128i b0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows_4w + 4u * p_row));
            __m128i b1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows_4w + 4u * p_row + 2u));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(rows_4w + 4u * piv), b0);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(rows_4w + 4u * piv + 2u), b1);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(rows_4w + 4u * p_row), a0);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(rows_4w + 4u * p_row + 2u), a1);
        }
        const __m128i vp0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows_4w + 4u * piv));
        const __m128i vp1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows_4w + 4u * piv + 2u));
        for (uint32_t r = 0u; r < k_rows; ++r) {
            if (r == piv) {
                continue;
            }
            if (((rows_4w[4u * r + w] >> b) & 1ULL) != 0ULL) {
                __m128i vr0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows_4w + 4u * r));
                __m128i vr1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(rows_4w + 4u * r + 2u));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(rows_4w + 4u * r), _mm_xor_si128(vr0, vp0));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(rows_4w + 4u * r + 2u), _mm_xor_si128(vr1, vp1));
            }
        }
        piv_cols_out[piv++] = col;
    }
    return piv;
}

static inline void transpose_16x64_to_bytes_ssse3(
    const uint64_t *w16,
    uint8_t *dst128) noexcept {
    const __m128i r0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 0));
    const __m128i r1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 2));
    const __m128i p0 = _mm_unpacklo_epi8(r0, _mm_unpackhi_epi64(r0, r0));
    const __m128i p1 = _mm_unpacklo_epi8(r1, _mm_unpackhi_epi64(r1, r1));
    const __m128i q0_lo = _mm_unpacklo_epi16(p0, p1);
    const __m128i q0_hi = _mm_unpackhi_epi16(p0, p1);

    const __m128i r2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 4));
    const __m128i r3 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 6));
    const __m128i p2 = _mm_unpacklo_epi8(r2, _mm_unpackhi_epi64(r2, r2));
    const __m128i p3 = _mm_unpacklo_epi8(r3, _mm_unpackhi_epi64(r3, r3));
    const __m128i q1_lo = _mm_unpacklo_epi16(p2, p3);
    const __m128i q1_hi = _mm_unpackhi_epi16(p2, p3);

    const __m128i r4 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 8));
    const __m128i r5 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 10));
    const __m128i p4 = _mm_unpacklo_epi8(r4, _mm_unpackhi_epi64(r4, r4));
    const __m128i p5 = _mm_unpacklo_epi8(r5, _mm_unpackhi_epi64(r5, r5));
    const __m128i q2_lo = _mm_unpacklo_epi16(p4, p5);
    const __m128i q2_hi = _mm_unpackhi_epi16(p4, p5);

    const __m128i r6 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 12));
    const __m128i r7 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 14));
    const __m128i p6 = _mm_unpacklo_epi8(r6, _mm_unpackhi_epi64(r6, r6));
    const __m128i p7 = _mm_unpacklo_epi8(r7, _mm_unpackhi_epi64(r7, r7));
    const __m128i q3_lo = _mm_unpacklo_epi16(p6, p7);
    const __m128i q3_hi = _mm_unpackhi_epi16(p6, p7);

    const __m128i s0_01 = _mm_unpacklo_epi32(q0_lo, q1_lo);
    const __m128i s0_23 = _mm_unpackhi_epi32(q0_lo, q1_lo);
    const __m128i s1_01 = _mm_unpacklo_epi32(q2_lo, q3_lo);
    const __m128i s1_23 = _mm_unpackhi_epi32(q2_lo, q3_lo);

    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst128 +  0), _mm_unpacklo_epi64(s0_01, s1_01));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst128 + 16), _mm_unpackhi_epi64(s0_01, s1_01));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst128 + 32), _mm_unpacklo_epi64(s0_23, s1_23));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst128 + 48), _mm_unpackhi_epi64(s0_23, s1_23));

    const __m128i s0_45 = _mm_unpacklo_epi32(q0_hi, q1_hi);
    const __m128i s0_67 = _mm_unpackhi_epi32(q0_hi, q1_hi);
    const __m128i s1_45 = _mm_unpacklo_epi32(q2_hi, q3_hi);
    const __m128i s1_67 = _mm_unpackhi_epi32(q2_hi, q3_hi);

    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst128 + 64), _mm_unpacklo_epi64(s0_45, s1_45));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst128 + 80), _mm_unpackhi_epi64(s0_45, s1_45));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst128 + 96), _mm_unpacklo_epi64(s0_67, s1_67));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst128 + 112), _mm_unpackhi_epi64(s0_67, s1_67));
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
    const __m128i mask0f = _mm_set1_epi8(0x0F);
    const __m128i ones   = _mm_set1_epi8(1);
    const __m128i zero   = _mm_setzero_si128();

    __m128i acc_lo_0  = zero;
    __m128i acc_lo_1  = zero;
    __m128i acc_mid_0 = zero;
    __m128i acc_mid_1 = zero;
    __m128i acc_top   = zero;

    for (uint32_t w = 0u; w < num_words; ++w) {
        transpose_16x64_to_bytes_ssse3(batch_words + w * 16u, xpose_scratch);
        const uint32_t base_g = w * 16u;
        for (uint32_t B = 0u; B < 8u; ++B) {
            const __m128i bv   = _mm_loadu_si128(reinterpret_cast<const __m128i *>(xpose_scratch + 16u * B));
            const __m128i nib0 = _mm_and_si128(bv, mask0f);
            const __m128i nib1 = _mm_and_si128(_mm_srli_epi16(bv, 4), mask0f);

            const uint32_t off0 = (base_g + 2u * B) * 16u;
            const uint32_t off1 = off0 + 16u;

            const __m128i lo0 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(lut_lo + off0)), nib0);
            const __m128i lo1 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(lut_lo + off1)), nib1);
            acc_lo_0 = _mm_add_epi16(acc_lo_0, _mm_maddubs_epi16(_mm_unpacklo_epi8(lo0, lo1), ones));
            acc_lo_1 = _mm_add_epi16(acc_lo_1, _mm_maddubs_epi16(_mm_unpackhi_epi8(lo0, lo1), ones));

            const __m128i md0 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(lut_mid + off0)), nib0);
            const __m128i md1 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(lut_mid + off1)), nib1);
            acc_mid_0 = _mm_add_epi16(acc_mid_0, _mm_maddubs_epi16(_mm_unpacklo_epi8(md0, md1), ones));
            acc_mid_1 = _mm_add_epi16(acc_mid_1, _mm_maddubs_epi16(_mm_unpackhi_epi8(md0, md1), ones));

            const __m128i tp0 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(lut_top + off0)), nib0);
            const __m128i tp1 = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(lut_top + off1)), nib1);
            acc_top = _mm_add_epi8(acc_top, _mm_add_epi8(tp0, tp1));
        }
    }

    const __m128i top_0_7  = _mm_unpacklo_epi8(acc_top, zero);
    const __m128i top_8_15 = _mm_unpackhi_epi8(acc_top, zero);

    const __m128i d0 = _mm_add_epi32(
        _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(batch_piv_dis + 0)),
                      _mm_unpacklo_epi16(acc_lo_0, zero)),
        _mm_add_epi32(_mm_slli_epi32(_mm_unpacklo_epi16(acc_mid_0, zero), 8),
                      _mm_slli_epi32(_mm_unpacklo_epi16(top_0_7, zero), 16)));
    const __m128i d1 = _mm_add_epi32(
        _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(batch_piv_dis + 4)),
                      _mm_unpackhi_epi16(acc_lo_0, zero)),
        _mm_add_epi32(_mm_slli_epi32(_mm_unpackhi_epi16(acc_mid_0, zero), 8),
                      _mm_slli_epi32(_mm_unpackhi_epi16(top_0_7, zero), 16)));
    const __m128i d2 = _mm_add_epi32(
        _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(batch_piv_dis + 8)),
                      _mm_unpacklo_epi16(acc_lo_1, zero)),
        _mm_add_epi32(_mm_slli_epi32(_mm_unpacklo_epi16(acc_mid_1, zero), 8),
                      _mm_slli_epi32(_mm_unpacklo_epi16(top_8_15, zero), 16)));
    const __m128i d3 = _mm_add_epi32(
        _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(batch_piv_dis + 12)),
                      _mm_unpackhi_epi16(acc_lo_1, zero)),
        _mm_add_epi32(_mm_slli_epi32(_mm_unpackhi_epi16(acc_mid_1, zero), 8),
                      _mm_slli_epi32(_mm_unpackhi_epi16(top_8_15, zero), 16)));

    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_dis_q8 +  0), d0);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_dis_q8 +  4), d1);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_dis_q8 +  8), d2);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_dis_q8 + 12), d3);
}

void pack_le64_to_msb(
    const uint64_t *src_le64,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const uint32_t total_bytes = (bit_count + 7u) >> 3u;
    const uint8_t *src8 = reinterpret_cast<const uint8_t *>(src_le64);
    const __m128i mask0f = _mm_set1_epi8(0x0F);
    const __m128i lut_lo = _mm_load_si128(reinterpret_cast<const __m128i *>(kNibRevLo));
    const __m128i lut_hi = _mm_load_si128(reinterpret_cast<const __m128i *>(kNibRevHi));

    uint32_t B = 0u;
    for (; B + 16u <= total_bytes; B += 16u) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src8 + B));
        const __m128i lo = _mm_and_si128(v, mask0f);
        const __m128i hi = _mm_and_si128(_mm_srli_epi16(v, 4), mask0f);
        const __m128i rev = _mm_or_si128(_mm_shuffle_epi8(lut_lo, lo), _mm_shuffle_epi8(lut_hi, hi));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst_msb + B), rev);
    }
    scalar_pack_le64_to_msb_range(src_le64, B, bit_count, dst_msb);
}

void osd_prep_gnp_luts(
    const uint64_t *rows_4w, uint32_t k_eff, const uint16_t *nonpiv_cols, uint32_t m_np,
    const uint16_t *chan_abs_q8, uint64_t *g_np_wm, uint8_t *lut_lo, uint8_t *lut_mid, uint8_t *lut_top) noexcept {
    scalar_osd_prep_gnp_luts(rows_4w, k_eff, nonpiv_cols, m_np, chan_abs_q8, g_np_wm, lut_lo, lut_mid, lut_top);
}

uint32_t osd_feed_prefix(const OsdFeedArgs *args, uint32_t *io_i, uint32_t *io_slot) noexcept {
    return generic_osd_feed_prefix<tep_score_batch16>(args, io_i, io_slot);
}

} // namespace
} // namespace k_ssse3

extern const LdpcKernelTable kLdpcTableSsse3 = {
    k_ssse3::init_var_totals_q8,
    k_ssse3::bp_layered_sweep,
    k_ssse3::slice_and_check_syndrome,
    k_ssse3::gauss_jordan_rref_256,
    k_ssse3::tep_score_batch16,
    k_ssse3::osd_prep_gnp_luts,
    k_ssse3::osd_feed_prefix,
    k_ssse3::pack_le64_to_msb,
};

} // namespace bobcat::ldpc
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_ldpc_kernels_ssse3 = int; }
