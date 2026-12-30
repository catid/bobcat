/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (bobcat_vara_hf_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vara_hf/internal.hpp"

extern "C" {

bobcat_status_t bobcat_vara_hf_workspace_bytes(
    const bobcat_vara_hf_params_t *p, size_t *bytes) {
    return bobcat::vara_hf::workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_vara_hf_state_bytes(
    const bobcat_vara_hf_params_t *p, size_t *bytes) {
    return bobcat::vara_hf::state_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_vara_hf_init(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_verify_policy_t *policy, bobcat_rw_t state_storage,
    bobcat_vara_state_t **out) {
    return bobcat::vara_hf::init_entry(ctx, p, policy, state_storage, out);
}

bobcat_status_t bobcat_vara_hf_qrn(
    const bobcat_context_t *ctx, const bobcat_qrn_params_t *p,
    bobcat_ro_t residuals_q12, bobcat_ro_t matched_q12,
    bobcat_rw_t variance_q24, bobcat_rw_t llrs_q8) {
    return bobcat::vara_hf::qrn_entry(ctx, p, residuals_q12, matched_q12, variance_q24, llrs_q8);
}

bobcat_status_t bobcat_vara_hf_control_encode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_rw_t workspace, bobcat_rw_t coded) {
    return bobcat::vara_hf::control_encode_entry(ctx, p, round, workspace, coded);
}

bobcat_status_t bobcat_vara_hf_control_decode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_round_t *round,
    bobcat_soft_result_t *report) {
    return bobcat::vara_hf::control_decode_entry(ctx, p, rx, workspace, round, report);
}

bobcat_status_t bobcat_vara_hf_encode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_ro_t data, bobcat_rw_t workspace,
    bobcat_rw_t transmitted) {
    return bobcat::vara_hf::encode_entry(ctx, p, round, data, workspace, transmitted);
}

bobcat_status_t bobcat_vara_hf_combine(
    const bobcat_context_t *ctx, bobcat_vara_state_t *state,
    const bobcat_round_t *round, const bobcat_rx_t *rx, bobcat_rw_t workspace) {
    return bobcat::vara_hf::combine_entry(ctx, state, round, rx, workspace);
}

bobcat_status_t bobcat_vara_hf_decode(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_rw_t workspace, bobcat_rw_t data, bobcat_soft_result_t *report) {
    return bobcat::vara_hf::decode_entry(ctx, state, workspace, data, report);
}

bobcat_status_t bobcat_vara_hf_ack(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_ro_t trusted_payload, bobcat_rw_t workspace, bobcat_rw_t coded) {
    return bobcat::vara_hf::ack_entry(ctx, state, trusted_payload, workspace, coded);
}

} // extern "C"
