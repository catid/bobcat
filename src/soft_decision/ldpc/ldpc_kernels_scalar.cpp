/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Scalar Kernel TU for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "ldpc/kernels_common.hpp"
namespace bobcat::ldpc {

namespace k_scalar {
namespace {

void init_var_totals_q8(
    const int16_t *llrs_q8,
    uint32_t n_wire,
    uint32_t s_sent,
    uint32_t k_parent,
    uint32_t n_parent,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    scalar_init_var_totals_q8(
        llrs_q8, n_wire, s_sent, k_parent, n_parent, var_tot, chan_hard_words, chan_abs_q8);
}

void bp_layered_sweep(
    uint32_t m_rows,
    const uint32_t *row_offsets,
    const uint16_t *check_cols,
    uint32_t scale_num,
    int16_t *var_tot,
    int8_t *edge_msg,
    int16_t *row_scratch) noexcept {
    scalar_bp_layered_sweep(
        m_rows, row_offsets, check_cols, scale_num, var_tot, edge_msg, row_scratch);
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
    return scalar_slice_and_check_syndrome(
        n_parent, s_sent, k_parent, m_rows, row_offsets, check_cols, var_tot, hard_bits, cw_words);
}

uint32_t gauss_jordan_rref_256(
    uint32_t k_rows,
    uint32_t n_cols,
    const uint16_t *col_order,
    uint64_t *rows_4w,
    uint16_t *piv_cols_out,
    uint16_t *nonpiv_cols_out) noexcept {
    return scalar_gauss_jordan_rref_256(
        k_rows, n_cols, col_order, rows_4w, piv_cols_out, nonpiv_cols_out);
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
    scalar_tep_score_batch16(
        batch_words, num_words, lut_lo, lut_mid, lut_top, batch_piv_dis, xpose_scratch, out_dis_q8);
}

void pack_le64_to_msb(
    const uint64_t *src_le64,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    scalar_pack_le64_to_msb(src_le64, bit_count, dst_msb);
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
} // namespace k_scalar

extern const LdpcKernelTable kLdpcTableScalar = {
    k_scalar::init_var_totals_q8,
    k_scalar::bp_layered_sweep,
    k_scalar::slice_and_check_syndrome,
    k_scalar::gauss_jordan_rref_256,
    k_scalar::tep_score_batch16,
    k_scalar::osd_prep_gnp_luts,
    k_scalar::osd_feed_prefix,
    k_scalar::pack_le64_to_msb,
};

} // namespace bobcat::ldpc
