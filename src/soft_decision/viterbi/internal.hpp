/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Internal declarations for Viterbi, WAVA, CCSDS & MLSE
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VITERBI_INTERNAL_HPP
#define BOBCAT_VITERBI_INTERNAL_HPP

#include "bobcat/soft_decision.h"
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

// Per-lane Path-0 syndrome, unique-decoding ball, and incremental GMD (Gamma_e, Xi_e) cache
// allocated in caller workspace arena (+0 B workspace delta, +0 B stack delta).
struct CcsdsLaneGmdState {
    uint8_t rx0_dual[255];
    uint8_t y0_conv[255];
    uint8_t corr0_dual[255];
    uint8_t corr_scratch[255];
    uint8_t is_erased[255];
    uint8_t syn0[32];
    uint8_t xi[32];
    uint8_t gamma[33];
    uint8_t err0_pos[16];
    uint8_t err0_cnt;
    uint8_t rank0;
    uint8_t cur_e;
    uint8_t inited;
    uint8_t ok0;
    uint8_t gmd_invalid;
};

void ccsds_rs_init_path0_lane(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *rx0_dual_255,
    CcsdsLaneGmdState *st) noexcept;

bool ccsds_rs_decode_list_lane(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *rxk_dual_255,
    CcsdsLaneGmdState *st,
    const uint8_t **out_cw_dual_ptr,
    uint32_t *out_residual_byte_rank) noexcept;

bool ccsds_rs_decode_path0_gmd_step(
    const ViterbiKernelTable &vtbl,
    CcsdsLaneGmdState *st,
    const uint8_t *eras_positions_16,
    uint32_t target_e,
    const uint8_t **out_cw_dual_ptr,
    uint32_t *out_residual_byte_rank) noexcept;

struct ViterbiGeometry {
    uint32_t K;
    uint32_t S;
    uint32_t T;
    uint32_t data_steps;
    uint32_t user_data_bits;
    size_t user_data_bytes;
    uint32_t u_prior_bits;
    uint32_t coded_bits;
    size_t coded_bytes;
    size_t req_ws_bytes;
};

struct MlseGeometry {
    uint32_t S;
    uint32_t T;
    uint32_t start_state;
    uint32_t coded_obs;
    size_t data_bytes;
    size_t req_ws_bytes;
};

bobcat_status_t validate_viterbi_params_geom(
    const bobcat_viterbi_wava_params_t *p,
    ViterbiGeometry *out) noexcept;

bobcat_status_t validate_mlse_params_geom(
    const bobcat_mlse_params_t *p,
    MlseGeometry *out) noexcept;

// Public C11 entry points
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
    bobcat_soft_result_t *report) noexcept;

bobcat_status_t mlse_workspace_bytes_entry(
    const bobcat_mlse_params_t *p,
    size_t *bytes) noexcept;

bobcat_status_t mlse_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_mlse_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept;

} // namespace bobcat::viterbi

#endif // BOBCAT_VITERBI_INTERNAL_HPP
