/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — BHF1 Open HF Control, QRN & QC-LDPC IR-HARQ Internal API
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VARA_HF_INTERNAL_HPP
#define BOBCAT_VARA_HF_INTERNAL_HPP

#include "bobcat/soft_decision.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct alignas(64) bobcat_vara_state_t {
    uint64_t magic;
    uint64_t self_addr;
    uint32_t abi_cookie;
    uint32_t total_bytes;
    uint32_t k;
    uint32_t lift_index;
    uint32_t rate;
    uint32_t control;
    uint32_t session;
    uint32_t sequence;
    uint32_t generation;
    uint32_t combine_count;
    uint32_t has_policy;
    uint32_t last_rv;
    uint32_t last_repeat;
    uint32_t seen_mask;
    uint32_t max_parity_len;
    uint32_t total_obs_count;
    uint32_t clamped_any;
    uint32_t ref_nonzero_all;
    uint32_t ref_total_obs;
    uint32_t non_q8_any;
    int64_t common_lo_sum_q16;
    int64_t common_hi_sum_q16;
    int64_t abs_llr_sum_q8;
    int64_t ref_lo_sum_q16;
    bobcat_verify_policy_t pinned_policy;
    uint8_t pad_tail[512u - (16u + 20u * 4u + 4u * 8u + sizeof(bobcat_verify_policy_t))];
};

static_assert(sizeof(bobcat_vara_state_t) == 512u, "bobcat_vara_state_t header must be 512 bytes");
static_assert(alignof(bobcat_vara_state_t) == 64u, "bobcat_vara_state_t header must be 64B aligned");

namespace bobcat::vara_hf {

static constexpr uint64_t kVaraStateMagic = 0x424F424356415241ULL; // "BOBCVARA"
static constexpr size_t kVaraWorkspaceBytes = 2097152u;            // 2 MiB normative

static inline int32_t *state_llr_sums_mut(bobcat_vara_state_t *s) noexcept {
    return reinterpret_cast<int32_t *>(reinterpret_cast<uint8_t *>(s) + sizeof(bobcat_vara_state_t));
}

static inline const int32_t *state_llr_sums_ro(const bobcat_vara_state_t *s) noexcept {
    return reinterpret_cast<const int32_t *>(reinterpret_cast<const uint8_t *>(s) + sizeof(bobcat_vara_state_t));
}

static inline uint32_t *state_visit_counts_mut(bobcat_vara_state_t *s) noexcept {
    return reinterpret_cast<uint32_t *>(
        reinterpret_cast<uint8_t *>(s) + sizeof(bobcat_vara_state_t) +
        static_cast<size_t>(4u * s->k) * sizeof(int32_t));
}

static inline const uint32_t *state_visit_counts_ro(const bobcat_vara_state_t *s) noexcept {
    return reinterpret_cast<const uint32_t *>(
        reinterpret_cast<const uint8_t *>(s) + sizeof(bobcat_vara_state_t) +
        static_cast<size_t>(4u * s->k) * sizeof(int32_t));
}

bobcat_status_t workspace_bytes_entry(const bobcat_vara_hf_params_t *p, size_t *bytes) noexcept;
bobcat_status_t state_bytes_entry(const bobcat_vara_hf_params_t *p, size_t *bytes) noexcept;
bobcat_status_t validate_vara_params_geom(
    const bobcat_vara_hf_params_t *p,
    uint32_t *out_payload_bits,
    uint32_t *out_rv0_wire_bits,
    uint32_t *out_min_looks) noexcept;

bobcat_status_t single_round_decode_planned(
    const bobcat_context_t *ctx,
    const bobcat_vara_hf_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept;

bobcat_status_t init_entry(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_verify_policy_t *policy, bobcat_rw_t state_storage,
    bobcat_vara_state_t **out) noexcept;
bobcat_status_t qrn_entry(
    const bobcat_context_t *ctx, const bobcat_qrn_params_t *p,
    bobcat_ro_t residuals_q12, bobcat_ro_t matched_q12,
    bobcat_rw_t variance_q24, bobcat_rw_t llrs_q8) noexcept;
bobcat_status_t control_encode_entry(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_rw_t workspace, bobcat_rw_t coded) noexcept;
bobcat_status_t control_decode_entry(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_round_t *round,
    bobcat_soft_result_t *report) noexcept;
bobcat_status_t encode_entry(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_ro_t data, bobcat_rw_t workspace,
    bobcat_rw_t transmitted) noexcept;
bobcat_status_t combine_entry(
    const bobcat_context_t *ctx, bobcat_vara_state_t *state,
    const bobcat_round_t *round, const bobcat_rx_t *rx, bobcat_rw_t workspace) noexcept;
bobcat_status_t decode_entry(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_rw_t workspace, bobcat_rw_t data, bobcat_soft_result_t *report) noexcept;
bobcat_status_t ack_entry(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_ro_t trusted_payload, bobcat_rw_t workspace, bobcat_rw_t coded) noexcept;

} // namespace bobcat::vara_hf

#endif // BOBCAT_VARA_HF_INTERNAL_HPP
