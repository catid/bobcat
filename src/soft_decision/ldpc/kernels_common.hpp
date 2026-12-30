/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Portable zero-builtin scalar reference kernels for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_LDPC_KERNELS_COMMON_HPP
#define BOBCAT_LDPC_KERNELS_COMMON_HPP

#include "core/checked.hpp"
#include <string.h>
#include "ldpc/kernels.hpp"
#if defined(__clang__)
#define BOBCAT_NO_AUTOVEC _Pragma("clang loop vectorize(disable) unroll(disable)")
#elif defined(__GNUC__)
#define BOBCAT_NO_AUTOVEC _Pragma("GCC unroll 1")
#else
#define BOBCAT_NO_AUTOVEC
#endif

namespace bobcat::ldpc {
namespace {

static constexpr uint8_t bitrev8_portable(uint8_t b) noexcept {
    b = static_cast<uint8_t>(((b & 0xF0u) >> 4u) | ((b & 0x0Fu) << 4u));
    b = static_cast<uint8_t>(((b & 0xCCu) >> 2u) | ((b & 0x33u) << 2u));
    b = static_cast<uint8_t>(((b & 0xAAu) >> 1u) | ((b & 0x55u) << 1u));
    return b;
}

static BOBCAT_FORCEINLINE void scalar_init_var_totals_one(
    int16_t llr_q8,
    uint32_t v,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    const int32_t x = static_cast<int32_t>(llr_q8);
    const uint32_t u = static_cast<uint32_t>(x < 0 ? -x : x);
    chan_abs_q8[v] = static_cast<uint16_t>(u);
    if (x < 0) {
        chan_hard_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
    }
    uint32_t mag = (u + 15u + ((u >> 5u) & 1u)) >> 5u;
    if (mag > 127u) {
        mag = 127u;
    }
    var_tot[v] = static_cast<int16_t>(x < 0 ? -static_cast<int32_t>(mag) : static_cast<int32_t>(mag));
}

static BOBCAT_FORCEINLINE void scalar_init_var_totals_q8(
    const int16_t *llrs_q8,
    uint32_t n_wire,
    uint32_t s_sent,
    uint32_t k_parent,
    uint32_t n_parent,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    const uint32_t num_words = (n_parent + 63u) >> 6u;
    BOBCAT_NO_AUTOVEC
    for (uint32_t w = 0u; w < num_words; ++w) {
        chan_hard_words[w] = 0ULL;
    }
    BOBCAT_NO_AUTOVEC
    for (uint32_t w = 0u; w < s_sent; ++w) {
        scalar_init_var_totals_one(llrs_q8[w], w, var_tot, chan_hard_words, chan_abs_q8);
    }
    BOBCAT_NO_AUTOVEC
    for (uint32_t v = s_sent; v < k_parent; ++v) {
        var_tot[v] = -16384;
        chan_abs_q8[v] = 0u;
        chan_hard_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
    }
    const uint32_t fixed_ones = k_parent - s_sent;
    BOBCAT_NO_AUTOVEC
    for (uint32_t w = s_sent; w < n_wire; ++w) {
        scalar_init_var_totals_one(llrs_q8[w], w + fixed_ones, var_tot, chan_hard_words, chan_abs_q8);
    }
}

static BOBCAT_FORCEINLINE void scalar_bp_layered_sweep(
    uint32_t m_rows,
    const uint32_t *row_offsets,
    const uint16_t *check_cols,
    uint32_t scale_num,
    int16_t *var_tot,
    int8_t *edge_msg,
    int16_t *row_scratch) noexcept {
    BOBCAT_NO_AUTOVEC
    for (uint32_t r = 0u; r < m_rows; ++r) {
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        const uint32_t deg = e1 - e0;

        uint32_t min1 = 2000u;
        uint32_t min2 = 2000u;
        uint32_t idx1 = 0u;
        uint32_t total_neg = 0u;

        BOBCAT_NO_AUTOVEC
        for (uint32_t i = 0u; i < deg; ++i) {
            const uint32_t col = check_cols[e0 + i];
            const int32_t diff =
                static_cast<int32_t>(var_tot[col]) - static_cast<int32_t>(edge_msg[e0 + i]);
            row_scratch[i] = static_cast<int16_t>(diff);

            const int32_t x = (diff < -127) ? -127 : ((diff > 127) ? 127 : diff);
            const uint32_t sgn = (x < 0) ? 1u : 0u;
            row_scratch[16u + i] = static_cast<int16_t>(sgn);
            total_neg ^= sgn;

            const uint32_t ax = static_cast<uint32_t>(x < 0 ? -x : x);
            if (ax < min1) {
                min2 = min1;
                min1 = ax;
                idx1 = i;
            } else if (ax < min2) {
                min2 = ax;
            }
        }

        const int32_t s1 = static_cast<int32_t>((scale_num * min1) >> 3u);
        const int32_t s2 = static_cast<int32_t>((scale_num * min2) >> 3u);

        BOBCAT_NO_AUTOVEC
        for (uint32_t i = 0u; i < deg; ++i) {
            const uint32_t out_neg = total_neg ^ static_cast<uint32_t>(row_scratch[16u + i]);
            const int32_t mag_out = (i == idx1) ? s2 : s1;
            const int32_t new_m = (out_neg != 0u) ? -mag_out : mag_out;
            edge_msg[e0 + i] = static_cast<int8_t>(new_m);
            const uint32_t col = check_cols[e0 + i];
            var_tot[col] = static_cast<int16_t>(static_cast<int32_t>(row_scratch[i]) + new_m);
        }
    }
}

static BOBCAT_FORCEINLINE uint32_t scalar_slice_and_check_syndrome(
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
    BOBCAT_NO_AUTOVEC
    for (uint32_t w = 0u; w < num_words; ++w) {
        cw_words[w] = 0ULL;
    }
    uint32_t shortened_changed = 0u;
    BOBCAT_NO_AUTOVEC
    for (uint32_t v = 0u; v < n_parent; ++v) {
        const uint8_t raw_bit = static_cast<uint8_t>(var_tot[v] < 0 ? 1u : 0u);
        const uint8_t bit = (v >= s_sent && v < k_parent) ? uint8_t{1} : raw_bit;
        shortened_changed |= static_cast<uint32_t>(bit ^ raw_bit);
        hard_bits[v] = bit;
        if (bit != 0u) {
            cw_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
        }
    }
    if (BOBCAT_LIKELY(shortened_changed == 0u)) {
        return 1u;
    }
    BOBCAT_NO_AUTOVEC
    for (uint32_t r = 0u; r < m_rows; ++r) {
        uint8_t acc = 0u;
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        BOBCAT_NO_AUTOVEC
        for (uint32_t e = e0; e < e1; ++e) {
            acc ^= hard_bits[check_cols[e]];
        }
        if (acc != 0u) {
            return 0u;
        }
    }
    return 1u;
}

static BOBCAT_FORCEINLINE uint32_t scalar_gauss_jordan_rref_256(
    uint32_t k_rows,
    uint32_t n_cols,
    const uint16_t *col_order,
    uint64_t *rows_4w,
    uint16_t *piv_cols_out,
    uint16_t *nonpiv_cols_out) noexcept {
    uint32_t piv = 0u;
    uint32_t nonpiv = 0u;
    BOBCAT_NO_AUTOVEC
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
        BOBCAT_NO_AUTOVEC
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
            BOBCAT_NO_AUTOVEC
            for (uint32_t l = 0u; l < 4u; ++l) {
                const uint64_t tmp = rows_4w[4u * piv + l];
                rows_4w[4u * piv + l] = rows_4w[4u * p_row + l];
                rows_4w[4u * p_row + l] = tmp;
            }
        }
        const uint64_t p0 = rows_4w[4u * piv + 0u];
        const uint64_t p1 = rows_4w[4u * piv + 1u];
        const uint64_t p2 = rows_4w[4u * piv + 2u];
        const uint64_t p3 = rows_4w[4u * piv + 3u];
        BOBCAT_NO_AUTOVEC
        for (uint32_t r = 0u; r < k_rows; ++r) {
            if (r == piv) {
                continue;
            }
            const uint64_t m = uint64_t{0} - ((rows_4w[4u * r + w] >> b) & 1ULL);
            rows_4w[4u * r + 0u] ^= (p0 & m);
            rows_4w[4u * r + 1u] ^= (p1 & m);
            rows_4w[4u * r + 2u] ^= (p2 & m);
            rows_4w[4u * r + 3u] ^= (p3 & m);
        }
        piv_cols_out[piv++] = col;
    }
    return piv;
}

static BOBCAT_FORCEINLINE void scalar_tep_score_batch16(
    const uint64_t *batch_words,
    uint32_t num_words,
    const uint8_t *lut_lo,
    const uint8_t *lut_mid,
    const uint8_t *lut_top,
    const uint32_t *batch_piv_dis,
    uint8_t *xpose_scratch,
    uint32_t *out_dis_q8) noexcept {
    (void)xpose_scratch;
    BOBCAT_NO_AUTOVEC
    for (uint32_t c = 0u; c < 16u; ++c) {
        uint32_t lo = 0u;
        uint32_t mid = 0u;
        uint32_t top = 0u;
        BOBCAT_NO_AUTOVEC
        for (uint32_t w = 0u; w < num_words; ++w) {
            uint64_t val = batch_words[w * 16u + c];
            const uint32_t base_g = w * 16u;
            BOBCAT_NO_AUTOVEC
            for (uint32_t g = 0u; g < 16u; ++g) {
                const uint32_t nib = static_cast<uint32_t>(val & 0xFULL);
                val >>= 4u;
                const uint32_t off = (base_g + g) * 16u + nib;
                lo  += lut_lo[off];
                mid += lut_mid[off];
                top += lut_top[off];
            }
        }
        out_dis_q8[c] = batch_piv_dis[c] + lo + (mid << 8u) + (top << 16u);
    }
}

static BOBCAT_FORCEINLINE void scalar_pack_le64_to_msb_range(
    const uint64_t *src_le64,
    uint32_t start_byte,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const uint32_t total_bytes = (bit_count + 7u) >> 3u;
    BOBCAT_NO_AUTOVEC
    for (uint32_t B = start_byte; B < total_bytes; ++B) {
        const uint8_t raw = static_cast<uint8_t>(
            (src_le64[B >> 3u] >> ((B & 7u) * 8u)) & 0xFFULL);
        dst_msb[B] = bitrev8_portable(raw);
    }
    const uint32_t rem = bit_count & 7u;
    if (rem != 0u && total_bytes > 0u) {
        dst_msb[total_bytes - 1u] = static_cast<uint8_t>(
            dst_msb[total_bytes - 1u] & static_cast<uint8_t>(0xFFu << (8u - rem)));
    }
}

static BOBCAT_FORCEINLINE void scalar_pack_le64_to_msb(
    const uint64_t *src_le64,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    scalar_pack_le64_to_msb_range(src_le64, 0u, bit_count, dst_msb);
}



static BOBCAT_FORCEINLINE void build_osd_cost_luts(
    const uint16_t *nonpiv_cols, uint32_t m_np, const uint16_t *chan_abs_q8,
    uint8_t *lut_lo, uint8_t *lut_mid, uint8_t *lut_top) noexcept {
    memset(lut_lo,  0, 48u * 16u);
    memset(lut_mid, 0, 48u * 16u);
    memset(lut_top, 0, 48u * 16u);
    const uint32_t active_nibs = (m_np + 3u) >> 2u;
    BOBCAT_NO_AUTOVEC
    for (uint32_t g = 0u; g < active_nibs; ++g) {
        const uint32_t b = 4u * g;
        const uint32_t w0 = (b < m_np) ? chan_abs_q8[nonpiv_cols[b]] : 0u;
        const uint32_t w1 = b + 1u < m_np ? chan_abs_q8[nonpiv_cols[b + 1u]] : 0u;
        const uint32_t w2 = b + 2u < m_np ? chan_abs_q8[nonpiv_cols[b + 2u]] : 0u;
        const uint32_t w3 = b + 3u < m_np ? chan_abs_q8[nonpiv_cols[b + 3u]] : 0u;
        uint8_t * __restrict__ llo  = lut_lo  + 16u * g;
        uint8_t * __restrict__ lmid = lut_mid + 16u * g;
        uint8_t * __restrict__ ltop = lut_top + 16u * g;
        BOBCAT_NO_AUTOVEC
        for (uint32_t m = 1u; m < 16u; ++m) {
            uint32_t s = 0u;
            if ((m & 1u) != 0u) s += w0;
            if ((m & 2u) != 0u) s += w1;
            if ((m & 4u) != 0u) s += w2;
            if ((m & 8u) != 0u) s += w3;
            llo[m]  = static_cast<uint8_t>(s & 0xFFu);
            lmid[m] = static_cast<uint8_t>((s >> 8u) & 0xFFu);
            ltop[m] = static_cast<uint8_t>((s >> 16u) & 0xFFu);
        }
    }
}

static BOBCAT_FORCEINLINE void scalar_osd_prep_gnp_luts(
    const uint64_t * __restrict__ rows_4w,
    uint32_t k_eff,
    const uint16_t * __restrict__ nonpiv_cols,
    uint32_t m_np,
    const uint16_t * __restrict__ chan_abs_q8,
    uint64_t * __restrict__ g_np_wm,
    uint8_t * __restrict__ lut_lo,
    uint8_t * __restrict__ lut_mid,
    uint8_t * __restrict__ lut_top) noexcept {
    const uint32_t b_end0 = (m_np < 64u)  ? m_np : 64u;
    const uint32_t b_end1 = (m_np < 128u) ? m_np : 128u;
    BOBCAT_NO_AUTOVEC
    for (uint32_t i = 0u; i < k_eff; ++i) {
        const uint64_t * __restrict__ gr = rows_4w + 4u * i;
        uint64_t w0 = 0ULL;
        BOBCAT_NO_AUTOVEC
        for (uint32_t b = 0u; b < b_end0; ++b) {
            const uint32_t np_col = nonpiv_cols[b];
            w0 |= (((gr[np_col >> 6u] >> (np_col & 63u)) & 1ULL) << b);
        }
        uint64_t w1 = 0ULL;
        BOBCAT_NO_AUTOVEC
        for (uint32_t b = 64u; b < b_end1; ++b) {
            const uint32_t np_col = nonpiv_cols[b];
            w1 |= (((gr[np_col >> 6u] >> (np_col & 63u)) & 1ULL) << (b - 64u));
        }
        uint64_t w2 = 0ULL;
        BOBCAT_NO_AUTOVEC
        for (uint32_t b = 128u; b < m_np; ++b) {
            const uint32_t np_col = nonpiv_cols[b];
            w2 |= (((gr[np_col >> 6u] >> (np_col & 63u)) & 1ULL) << (b - 128u));
        }
        g_np_wm[0u * 256u + i] = w0;
        g_np_wm[1u * 256u + i] = w1;
        g_np_wm[2u * 256u + i] = w2;
    }

    build_osd_cost_luts(nonpiv_cols, m_np, chan_abs_q8, lut_lo, lut_mid, lut_top);
}

using TepBatchFn = void (*)(
    const uint64_t *, uint32_t, const uint8_t *, const uint8_t *, const uint8_t *,
    const uint32_t *, uint8_t *, uint32_t *) noexcept;

template <TepBatchFn ScoreFn>
static BOBCAT_FORCEINLINE uint32_t generic_osd_feed_prefix(
    const OsdFeedArgs * __restrict__ a,
    uint32_t * __restrict__ io_i,
    uint32_t * __restrict__ io_slot) noexcept {
    uint32_t i    = *io_i;
    uint32_t slot = *io_slot;
    const uint32_t j_len = a->j_len;
    const uint32_t nw    = a->num_np_words;
    const uint64_t np0   = a->np_base[0];
    const uint64_t np1   = a->np_base[1];
    const uint64_t np2   = a->np_base[2];
    const uint64_t * __restrict__ g0 = a->g_np_wm;
    const uint64_t * __restrict__ g1 = a->g_np_wm + 256u;
    const uint64_t * __restrict__ g2 = a->g_np_wm + 512u;
    const int32_t  * __restrict__ pd = a->piv_delta;
    uint64_t * __restrict__ bw = a->batch_words;
    uint32_t * __restrict__ bp = a->batch_piv_dis;
    uint32_t * __restrict__ bm = a->batch_meta;
    uint32_t * __restrict__ od = a->batch_out_dis;
    const int32_t  cbase = a->cost_base;
    const uint32_t mbase = a->meta_base;
    const uint32_t worst = a->worst_u32;

    if (slot != 0u) {
        const uint32_t avail = 16u - slot;
        const uint32_t rem   = j_len - i;
        const uint32_t take  = (rem < avail) ? rem : avail;
        BOBCAT_NO_AUTOVEC
        for (uint32_t t = 0u; t < take; ++t) {
            const uint32_t ii = i + t;
            bw[slot + t] = np0 ^ g0[ii];
            if (nw >= 2u) bw[16u + slot + t] = np1 ^ g1[ii];
            if (nw >= 3u) bw[32u + slot + t] = np2 ^ g2[ii];
            bp[slot + t] = static_cast<uint32_t>(cbase + pd[ii]);
            bm[slot + t] = mbase | (ii << 8u);
        }
        slot += take;
        i += take;
        if (slot < 16u) {
            *io_i    = i;
            *io_slot = slot;
            return 0u;
        }
        ScoreFn(bw, nw, a->lut_lo, a->lut_mid, a->lut_top, bp, a->xpose_scratch, od);
        slot = 0u;
        uint32_t min_d = od[0];
        BOBCAT_NO_AUTOVEC
        for (uint32_t c = 1u; c < 16u; ++c) {
            if (od[c] < min_d) min_d = od[c];
        }
        if (min_d <= worst) {
            *io_i    = i;
            *io_slot = 0u;
            return 1u;
        }
    }

    BOBCAT_NO_AUTOVEC
    while (i + 16u <= j_len) {
        BOBCAT_NO_AUTOVEC
        for (uint32_t t = 0u; t < 16u; ++t) {
            const uint32_t ii = i + t;
            bw[t] = np0 ^ g0[ii];
        }
        if (nw >= 2u) {
            BOBCAT_NO_AUTOVEC
            for (uint32_t t = 0u; t < 16u; ++t) {
                bw[16u + t] = np1 ^ g1[i + t];
            }
            if (nw >= 3u) {
                BOBCAT_NO_AUTOVEC
                for (uint32_t t = 0u; t < 16u; ++t) {
                    bw[32u + t] = np2 ^ g2[i + t];
                }
            }
        }
        BOBCAT_NO_AUTOVEC
        for (uint32_t t = 0u; t < 16u; ++t) {
            bp[t] = static_cast<uint32_t>(cbase + pd[i + t]);
        }
        ScoreFn(bw, nw, a->lut_lo, a->lut_mid, a->lut_top, bp, a->xpose_scratch, od);
        const uint32_t base_i = i;
        i += 16u;
        uint32_t min_d = od[0];
        BOBCAT_NO_AUTOVEC
        for (uint32_t c = 1u; c < 16u; ++c) {
            if (od[c] < min_d) min_d = od[c];
        }
        if (min_d <= worst) {
            BOBCAT_NO_AUTOVEC
            for (uint32_t t = 0u; t < 16u; ++t) {
                bm[t] = mbase | ((base_i + t) << 8u);
            }
            *io_i    = i;
            *io_slot = 0u;
            return 1u;
        }
    }

    const uint32_t rem = j_len - i;
    BOBCAT_NO_AUTOVEC
    for (uint32_t t = 0u; t < rem; ++t) {
        const uint32_t ii = i + t;
        bw[t] = np0 ^ g0[ii];
        if (nw >= 2u) bw[16u + t] = np1 ^ g1[ii];
        if (nw >= 3u) bw[32u + t] = np2 ^ g2[ii];
        bp[t] = static_cast<uint32_t>(cbase + pd[ii]);
        bm[t] = mbase | (ii << 8u);
    }
    *io_i    = j_len;
    *io_slot = rem;
    return 0u;
}

} // namespace
} // namespace bobcat::ldpc

#endif // BOBCAT_LDPC_KERNELS_COMMON_HPP
