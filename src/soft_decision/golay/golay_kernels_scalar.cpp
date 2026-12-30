/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Scalar baseline kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define BOBCAT_GOLAY_KERN_NS golay_kern_scalar
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"

namespace bobcat::golay {
namespace {
namespace isa_scalar {

static void turyn_ml_scalar(
    const int16_t *llr_q8_24,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    golay_kern::scalar_turyn_core(llr_q8_24, out_w3x64, out_summary_u32, out_metrics_s32);
}

static void turyn_runner_up_scalar(
    int32_t *w3x64,
    uint32_t summary_flag16,
    uint32_t cw0_in,
    uint32_t tr_win,
    int32_t corr0,
    uint32_t *out_cw0,
    uint32_t *out_cw1,
    int32_t *out_corr1) noexcept {
    golay_kern::turyn_runner_up_base(
        w3x64, summary_flag16, cw0_in, tr_win, corr0, out_cw0, out_cw1, out_corr1);
}

static void syndrome_acs_scalar(
    uint32_t n_steps,
    const uint8_t *order,
    const uint8_t *step_ops,
    const uint16_t *step_cur_sz,
    const uint16_t *step_nxt_sz,
    const uint16_t *step_delta,
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const uint32_t *cut_offsets,
    const int16_t *llr_q8,
    int32_t *fwd_layers,
    uint8_t *survivors,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8,
    uint8_t *out_second_bits_wire,
    int64_t *out_second_disagree_q8) noexcept {
    fwd_layers[0] = 0;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t t = 0u; t < n_steps; ++t) {
        const int32_t ell = static_cast<int32_t>(llr_q8[order[t]]);
        const int32_t c0 = (ell < 0) ? -ell : 0;
        const int32_t c1 = (ell > 0) ? ell : 0;
        const int32_t *cur = fwd_layers + cut_offsets[t];
        int32_t *nxt = fwd_layers + cut_offsets[t + 1u];
        uint8_t *surv = survivors + cut_offsets[t + 1u];
        const uint8_t op = step_ops[t];
        const uint32_t cur_sz = step_cur_sz[t];
        const uint32_t nxt_sz = step_nxt_sz[t];
        if (op == 0u) {
            golay_kern::scalar_acs_expand_range(cur, nxt, surv, 0u, cur_sz, c0, c1);
        } else if (op == 1u) {
            golay_kern::scalar_acs_stay_range(cur, nxt, surv, 0u, nxt_sz, step_delta[t], c0, c1);
        } else if (op == 2u) {
            golay_kern::scalar_acs_contract_range(cur, nxt, surv, 0u, nxt_sz, c0, c1);
        } else {
            golay_kern::scalar_acs_bridge(cur, nxt, surv, nxt_sz, bridge_src0, bridge_src1, c0, c1);
        }
    }
    golay_kern::traceback_syndrome_acs(
        n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
        bridge_src0, bridge_src1, cut_offsets, fwd_layers, survivors,
        out_bits_wire, out_best_disagree_q8);
    if (out_second_bits_wire != nullptr && out_second_disagree_q8 != nullptr) {
        golay_kern::find_trellis_runner_up_s32(
            n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
            bridge_src0, bridge_src1, cut_offsets, llr_q8, fwd_layers, survivors,
            out_bits_wire, *out_best_disagree_q8, out_second_bits_wire, out_second_disagree_q8);
    }
}


static void turyn_batch_scan_scalar(
    const int16_t *looks_q8,
    size_t looks,
    uint32_t coset_mask24,
    uint32_t flags,
    uint32_t model,
    const uint32_t *logadd_ceil_q16,
    int16_t *scratch_adj32,
    int32_t *scratch_w3x64,
    bobcat_short_look_t *out_looks,
    size_t *out_best_idx,
    M17BatchPartAccum *opt_part_acc) noexcept {
    golay_kern::run_turyn_batch_scan_generic(
        looks_q8, looks, coset_mask24, flags, model, logadd_ceil_q16,
        scratch_adj32, scratch_w3x64, out_looks, out_best_idx, opt_part_acc,
        turyn_ml_scalar, turyn_runner_up_scalar, golay_kern::scalar_prep_look24, golay_kern::scalar_turyn_part512);
}


static int32_t p25_nid_propose_scalar(
    const int16_t *llr_q8_64,
    int32_t *scratch_tbin384,
    int32_t *out_nested_scores,
    int32_t *out_bmax_256) noexcept {
    return golay_kern::scalar_p25_nid_propose_core(
        llr_q8_64, scratch_tbin384, out_nested_scores, out_bmax_256);
}

} // namespace isa_scalar
} // namespace

const GolayKernelTable kGolayKernelsScalar = {
    isa_scalar::turyn_ml_scalar,
    isa_scalar::turyn_runner_up_scalar,
    isa_scalar::syndrome_acs_scalar,
    isa_scalar::turyn_batch_scan_scalar,
    isa_scalar::p25_nid_propose_scalar,
};

} // namespace bobcat::golay
