/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Internal verification, calibration & scoring oracle
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VERIFY_INTERNAL_HPP
#define BOBCAT_VERIFY_INTERNAL_HPP

#include "bobcat/soft_decision.h"
#include "kernels/table.hpp"
#include "verify/cell_registry.hpp"

namespace bobcat::verify {

struct CalibratedCellInfo {
    uint32_t calibration_id;
    DecoderCellSpec spec;
    uint32_t model;
    uint32_t fa_bits;
    uint32_t odds_bits;
    uint32_t looks;
    uint32_t min_cands;
    uint32_t min_np_excess_q16;
    uint64_t l_lo_q48;
    uint64_t u_hi_q48;
    int32_t  es_n0_cdb;
    uint32_t min_es_n0_q20;
    uint32_t cal_ref_bits;
    uint32_t min_ref_bits;
    uint32_t min_llr_scale_q16;
    uint32_t max_llr_scale_q16;
};

bool lookup_calibrated_cell(
    uint32_t calibration_id,
    const DecoderCellSpec &decoder_spec,
    const bobcat_verify_policy_t &policy,
    CalibratedCellInfo *out_cell) noexcept;

bool compute_cell_posterior_q16(
    const CalibratedCellInfo &cell,
    const bobcat_verify_policy_t &policy,
    int64_t *out_q_cell_q16,
    bool *out_forney_pass = nullptr) noexcept;

// First bin from which every directed upper correction is one Q16 unit.
// The definition of the table verifies this suffix at compile time.
inline constexpr uint32_t kLogAddUnitBin = 4232u;

const uint32_t *logadd_floor_table() noexcept;
const uint32_t *logadd_ceil_table() noexcept;

int64_t logadd_hi_q16(int64_t a, int64_t b) noexcept;
int64_t logadd_lo_q16(int64_t a, int64_t b) noexcept;
int64_t ceil_log2_u64_q16(uint64_t n) noexcept;

bobcat_status_t ingest_llr_span_q8(
    const KernelTable &tbl,
    bobcat_llr_t span,
    uint32_t llr_scale_q16,
    int16_t *dst_q8,
    uint32_t *inout_clamped) noexcept;

bobcat_status_t stream_score_reference_q8(
    const KernelTable &tbl,
    bobcat_llr_t ref_span,
    uint32_t llr_scale_q16,
    uint32_t *inout_clamped,
    int64_t *out_ref_lo_q16,
    bool *out_has_nonzero_ref,
    int16_t *opt_first32_q8 = nullptr,
    uint32_t *opt_nonzero_ref_sat32 = nullptr) noexcept;

void score_template_q8(
    const KernelTable &tbl,
    const int16_t *llrs_q8,
    const uint8_t *template_bits_msb,
    size_t bit_count,
    uint32_t log2_codebook_bits,
    int64_t *out_log_mass_lo_q16,
    int64_t *out_log_mass_hi_q16,
    int64_t *out_disagreement_q8) noexcept;

void score_disagreement_q8(
    const KernelTable &tbl,
    const int16_t *llrs_q8,
    const uint8_t *template_bits_msb,
    size_t bit_count,
    int64_t *out_disagreement_q8) noexcept;

bobcat_status_t evaluate_candidates(
    const KernelTable &tbl,
    const bobcat_verify_policy_t &policy,
    const bobcat_evidence_t &evidence,
    const bobcat_candidate_t *list,
    size_t count,
    bobcat_rw_t workspace,
    bobcat_verify_result_t *out_staged,
    const DecoderCellSpec &decoder_spec,
    uint32_t observed_ref_bits,
    int64_t extra_null_log_q16 = 0) noexcept;

} // namespace bobcat::verify

#endif // BOBCAT_VERIFY_INTERNAL_HPP
