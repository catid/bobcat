/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Internal RS1B module entry points
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_RS1B_INTERNAL_HPP
#define BOBCAT_RS1B_INTERNAL_HPP

#include "bobcat/soft_decision.h"

namespace bobcat::rs1b {

struct Rs1bPlan;

struct PreScoredReference {
    int64_t ref_lo_q16;
    uint32_t clamped;
    bool has_nonzero_ref;
};

static constexpr uint32_t kProfileTagRs1bSoft = 0x52533142u; // 'RS1B'

bobcat_status_t rs1b_workspace_bytes_entry(
    const bobcat_rs1b_params_t *p,
    size_t words,
    size_t *bytes) noexcept;

bobcat_status_t rs1b_encode_planned(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const Rs1bPlan *cached_plan,
    size_t words,
    bobcat_ro_t messages,
    bobcat_rw_t workspace,
    bobcat_rw_t codewords) noexcept;

bobcat_status_t rs1b_decode_planned(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const Rs1bPlan *cached_plan,
    size_t words,
    bobcat_ro_t received,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_hard_result_t *reports,
    size_t report_count) noexcept;

bobcat_status_t rs1b_decode_soft_planned(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const Rs1bPlan *cached_plan,
    const bobcat_rx_t *rx,
    size_t words,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_soft_result_t *reports,
    size_t report_count,
    const PreScoredReference *opt_prescored_ref = nullptr) noexcept;

bobcat_status_t rs1b_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    size_t words,
    bobcat_ro_t messages,
    bobcat_rw_t workspace,
    bobcat_rw_t codewords) noexcept;

bobcat_status_t rs1b_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    size_t words,
    bobcat_ro_t received,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_hard_result_t *reports,
    size_t report_count) noexcept;

bobcat_status_t rs1b_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const bobcat_rx_t *rx,
    size_t words,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_soft_result_t *reports,
    size_t report_count) noexcept;

} // namespace bobcat::rs1b

#endif // BOBCAT_RS1B_INTERNAL_HPP
