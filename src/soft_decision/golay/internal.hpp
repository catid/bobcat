/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Internal freestanding interface for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_GOLAY_INTERNAL_HPP
#define BOBCAT_GOLAY_INTERNAL_HPP

#include "bobcat/soft_decision.h"
#include "core/arena.hpp"
#include "golay/kernels.hpp"

namespace bobcat::golay {

static constexpr size_t kGolayShortWorkspaceBytes = 524288u;

struct ProfileGeometry {
    uint32_t data_bits;
    uint32_t obs_bits;
    uint32_t data_bytes;
    uint32_t obs_bytes;
    uint32_t mandatory_checks;
    int64_t prior_lo_q16;
    int64_t prior_hi_q16;
};

struct SoftProposalOutput {
    uint32_t cand_count;
    uint32_t trials;
    uint32_t iterations;
    uint32_t corrected_bits;
    int64_t best_disagree_q8;
    int64_t second_disagree_q8;
    int64_t omitted_hi_q16;
    uint8_t best_data_msb[8];
    uint8_t best_wire_msb[8];
    bool is_complete;
};

bool get_profile_geometry(uint32_t profile, ProfileGeometry *out, uint32_t copies = 1u) noexcept;
bool is_antipodal_short_profile(uint32_t profile) noexcept;
bobcat_status_t validate_golay_short_params(
    const bobcat_golay_short_params_t *p,
    ProfileGeometry *out_geom) noexcept;

[[maybe_unused]] static inline uint32_t swar_popcnt32(uint32_t x) noexcept {
    x = x - ((x >> 1u) & 0x55555555u);
    x = (x & 0x33333333u) + ((x >> 2u) & 0x33333333u);
    x = (x + (x >> 4u)) & 0x0F0F0F0Fu;
    return (x * 0x01010101u) >> 24u;
}

[[maybe_unused]] static inline uint32_t swar_popcnt64(uint64_t x) noexcept {
    return swar_popcnt32(static_cast<uint32_t>(x)) +
           swar_popcnt32(static_cast<uint32_t>(x >> 32u));
}

// Public C99 forwarding entry points (api.cpp)
bobcat_status_t golay_short_workspace_bytes_entry(
    const bobcat_golay_short_params_t *p, size_t *bytes) noexcept;

bobcat_status_t golay_short_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept;

bobcat_status_t golay_short_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    bobcat_ro_t received,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_hard_result_t *report) noexcept;

bobcat_status_t golay_short_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept;

bobcat_status_t short_decode_batch_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx,
    size_t looks,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_short_batch_result_t *report,
    bobcat_short_look_t *look_reports,
    size_t look_report_count) noexcept;

// M17 Extended Golay (24,12) operations (turyn.cpp)
uint32_t m17_encode_u12(uint32_t m12) noexcept;
uint16_t m17_syndrome_u24(uint32_t w24) noexcept;

void m17_encode_bytes(const uint8_t *data_msb2, uint8_t *out_cw_msb3) noexcept;

bobcat_status_t m17_decode_hard(
    const uint8_t *rx_msb3,
    uint8_t *out_data_msb2,
    uint32_t *out_corrected) noexcept;

bobcat_status_t m17_propose_soft_turyn(
    const GolayKernelTable &gk,
    const bobcat_verify_policy_t &policy,
    const int16_t *llr_q8_24,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    uint32_t cand_checked_mask,
    ArenaCursor &arena,
    bobcat_candidate_t *out_cands,
    SoftProposalOutput *out_prop) noexcept;

bobcat_status_t m17_propose_soft_halfspace(
    const bobcat_verify_policy_t &policy,
    const int16_t *llr_q8_24,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    uint32_t cand_checked_mask,
    ArenaCursor &arena,
    bobcat_candidate_t *out_cands,
    SoftProposalOutput *out_prop) noexcept;

void m17_look_competing_bounds(
    const GolayKernelTable &gk,
    const bobcat_verify_policy_t &policy,
    const int16_t *adj_llr_q8_32,
    int64_t sum_abs_q8,
    int64_t common_hi_q16,
    int32_t *w3x64_scratch,
    int32_t *l_blk_scratch,
    int64_t *out_best_cand_hi_q16,
    int64_t *out_total_mass_hi_q16) noexcept;

// Remaining 9 short block profiles & reduced syndrome trellises (syndrome.cpp)
bobcat_status_t short_encode_profile(
    const bobcat_golay_short_params_t &p,
    const uint8_t *data_msb,
    uint8_t *out_cw_msb) noexcept;

bobcat_status_t short_decode_hard_profile(
    const bobcat_golay_short_params_t &p,
    const uint8_t *rx_msb,
    ArenaCursor &arena,
    uint8_t *out_data_msb,
    uint32_t *out_corrected) noexcept;

bobcat_status_t short_propose_soft_profile(
    const GolayKernelTable &gk,
    const bobcat_golay_short_params_t &p,
    const bobcat_verify_policy_t &policy,
    const ProfileGeometry &geom,
    const int16_t *llr_q8,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    uint32_t cand_checked_mask,
    uint32_t cand_failed_mask,
    ArenaCursor &arena,
    bobcat_candidate_t *out_cands,
    SoftProposalOutput *out_prop,
    int64_t precomputed_zero_dis_q8 = -1) noexcept;

} // namespace bobcat::golay

#endif // BOBCAT_GOLAY_INTERNAL_HPP
