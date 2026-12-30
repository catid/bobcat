/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Scalar Kernel Tier for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vara_hf/kernels_common.hpp"

namespace bobcat::vara_hf {

namespace {

static void qrn_scale_tones_scalar(
    const int16_t *matched_q12, size_t tones, int32_t winsor_a,
    uint32_t variance_q24, int16_t *out_llrs_q8) noexcept {
    qrn_scale_tones_scalar_impl(matched_q12, tones, winsor_a, variance_q24, out_llrs_q8);
}

static void wava_k9_pass_64_scalar(
    int32_t *m_buf0, int32_t *m_buf1, uint8_t *o_buf0, uint8_t *o_buf1,
    const int32_t (*bm4_64)[4], uint8_t (*pred_64)[256]) noexcept {
    wava_k9_pass_64_scalar_impl(m_buf0, m_buf1, o_buf0, o_buf1, bm4_64, pred_64);
}

static void qc_ldpc_row_minsum_scalar(
    int16_t * const *var_ptrs, int8_t * const *msg_ptrs, uint32_t deg, uint32_t Z) noexcept {
    qc_ldpc_row_minsum_scalar_impl(var_ptrs, msg_ptrs, deg, Z);
}

static int64_t dot_codeword_llr_q8_scalar(
    const uint8_t *codeword_msb, const int32_t *llr_sums_q8, size_t bit_count) noexcept {
    return dot_codeword_llr_q8_scalar_impl(codeword_msb, llr_sums_q8, bit_count);
}

} // namespace

extern const VaraKernelTable kVaraTableScalar = {
    &qrn_scale_tones_scalar,
    &wava_k9_pass_64_scalar,
    &qc_ldpc_row_minsum_scalar,
    &dot_codeword_llr_q8_scalar,
};

} // namespace bobcat::vara_hf
