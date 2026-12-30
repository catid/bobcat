/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Viterbi/WAVA/MLSE KernelTable TU (scalar)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "viterbi/kernels_common.hpp"

namespace bobcat::viterbi {
namespace k_scalar {
namespace {

static void conv_encode_bytes_impl(
    const uint8_t *in_bytes,
    size_t byte_count,
    uint8_t init_prev_byte,
    const ConvBytePlan *plan,
    uint8_t *out_coded_bytes) noexcept {
    kern::scalar_conv_encode_range(in_bytes, 0u, byte_count, init_prev_byte, plan, out_coded_bytes);
}

static int64_t conv_acs_forward_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t data_steps,
    uint32_t num_states,
    uint32_t start_state,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    return kern::scalar_conv_acs_forward(
        step_bm4, total_steps, data_steps, num_states, start_state,
        plan, metric_a, metric_b, win_out, delta_out);
}

static uint32_t circular_acs_wava4_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t num_states,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    return kern::scalar_circular_acs_wava4(
        step_bm4, total_steps, num_states, plan,
        metric_a, metric_b, pass_win_out, pass1_end_metrics);
}

static int64_t line_acs_forward_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t line_code,
    uint32_t start_state,
    int32_t *end_metrics,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    return kern::scalar_line_acs_forward(
        step_bm4, total_steps, line_code, start_state, end_metrics, win_out, delta_out);
}

static void ccsds_dual_xform_impl(
    const uint8_t *src,
    size_t count,
    uint32_t to_dual,
    uint8_t *dst) noexcept {
    kern::scalar_ccsds_dual_range(src, 0u, count, to_dual, dst);
}

static void wava_closed_origins_impl(
    const uint8_t *pass_win_out, uint32_t total_steps, uint32_t num_states,
    uint8_t *orig_scratch, uint8_t *closed_out) noexcept {
    kern::scalar_wava_closed_origins(pass_win_out, total_steps, num_states, orig_scratch, closed_out);
}

static void build_step_bm4_unp_impl(
    const int16_t *llrs_q8, uint32_t total_steps, int32_t *step_bm4) noexcept {
    kern::scalar_build_step_bm4_unp_range(llrs_q8, 0u, total_steps, step_bm4);
}

} // namespace
} // namespace k_scalar

int64_t scalar_line_acs_entry(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t line_code,
    uint32_t start_state,
    int32_t *end_metrics,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    return kern::scalar_line_acs_forward(
        step_bm4, total_steps, line_code, start_state, end_metrics, win_out, delta_out);
}

extern const ViterbiKernelTable kViterbiScalar = {
    &k_scalar::conv_encode_bytes_impl,
    &k_scalar::conv_acs_forward_impl,
    &k_scalar::circular_acs_wava4_impl,
    &k_scalar::line_acs_forward_impl,
    &k_scalar::ccsds_dual_xform_impl,
    &k_scalar::wava_closed_origins_impl,
    &k_scalar::build_step_bm4_unp_impl,
};

} // namespace bobcat::viterbi
