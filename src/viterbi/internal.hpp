/*
 * Bobcat (BOBCAT_1.0) — Internal declarations for Viterbi, WAVA, CCSDS & MLSE
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VITERBI_INTERNAL_HPP
#define BOBCAT_VITERBI_INTERNAL_HPP

#include "bobcat/bobcat.h"
#include "viterbi/kernels.hpp"

namespace bobcat::viterbi {

// Dual-basis CCSDS RS(255, 223) over GF(2^8)/0x187, fcr=112, prim=11
void ccsds_rs255_223_encode_dual(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *msg_dual_223,
    uint8_t *cw_dual_255) noexcept;

// Decodes one 255-byte dual-basis codeword with eras_count <= 32 erasures.
// Returns true iff within radius (2 * changed_outside_E + eras_count <= 32) and all 32 syndromes == 0.
// Outputs surviving field check rank = 32 - (2 * locator_err_deg + eras_count).
bool ccsds_rs255_223_decode_dual(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *rx_dual_255,
    const uint8_t *eras_positions,
    uint32_t eras_count,
    uint8_t *out_cw_dual_255,
    uint32_t *out_residual_byte_rank) noexcept;

// Public C99 entry points (functions 22–27)
bobcat_status_t viterbi_wava_workspace_bytes_entry(
    const bobcat_viterbi_wava_params_t *p,
    size_t *bytes) noexcept;

bobcat_status_t viterbi_wava_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_viterbi_wava_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t coded) noexcept;

bobcat_status_t viterbi_wava_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_result_t *report) noexcept;

bobcat_status_t viterbi_wava_decode_ccsds_entry(
    const bobcat_context_t *ctx,
    const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_result_t *report) noexcept;

bobcat_status_t mlse_workspace_bytes_entry(
    const bobcat_mlse_params_t *p,
    size_t *bytes) noexcept;

bobcat_status_t mlse_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_mlse_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_result_t *report) noexcept;

} // namespace bobcat::viterbi

#endif // BOBCAT_VITERBI_INTERNAL_HPP
