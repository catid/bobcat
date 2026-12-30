/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — C++20 ABI struct size, alignment & exhaustive offsetof verifier
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

int main() {
    constexpr size_t kA64 = alignof(uint64_t);
    constexpr size_t kPtr = sizeof(void *);
    static_assert(kA64 == 4u || kA64 == 8u);
    static_assert(kPtr == 4u || kPtr == 8u);

    CHECK(sizeof(bobcat_status_t) == 4u);
    CHECK(sizeof(bobcat_isa_t) == 4u);
    CHECK(sizeof(bobcat_codec_t) == 4u);

    CHECK(sizeof(bobcat_adsb_params_t) == 20u);
    CHECK(alignof(bobcat_adsb_params_t) == 4u);
    CHECK(offsetof(bobcat_adsb_params_t, flags) == 0u);
    CHECK(offsetof(bobcat_adsb_params_t, known_address) == 4u);
    CHECK(offsetof(bobcat_adsb_params_t, track_confirmed) == 8u);
    CHECK(offsetof(bobcat_adsb_params_t, burst_start) == 12u);
    CHECK(offsetof(bobcat_adsb_params_t, burst_bits) == 16u);

    CHECK(sizeof(bobcat_ble_params_t) == 24u);
    CHECK(alignof(bobcat_ble_params_t) == 4u);
    CHECK(offsetof(bobcat_ble_params_t, spreading) == 0u);
    CHECK(offsetof(bobcat_ble_params_t, pdu_bits) == 4u);
    CHECK(offsetof(bobcat_ble_params_t, access_address) == 8u);
    CHECK(offsetof(bobcat_ble_params_t, crc_init) == 12u);
    CHECK(offsetof(bobcat_ble_params_t, channel) == 16u);
    CHECK(offsetof(bobcat_ble_params_t, list) == 20u);

    CHECK(sizeof(bobcat_candidate_t) == 32u);
    CHECK(alignof(bobcat_candidate_t) == kA64);
    CHECK(offsetof(bobcat_candidate_t, log_mass_lo) == 0u);
    CHECK(offsetof(bobcat_candidate_t, log_mass_hi) == 8u);
    CHECK(offsetof(bobcat_candidate_t, index) == 16u);
    CHECK(offsetof(bobcat_candidate_t, checked) == 20u);
    CHECK(offsetof(bobcat_candidate_t, failed) == 24u);
    CHECK(offsetof(bobcat_candidate_t, residual_rank) == 28u);

    CHECK(sizeof(bobcat_channel_model_t) == 4u);
    CHECK(alignof(bobcat_channel_model_t) == 4u);
    CHECK(offsetof(bobcat_channel_model_t, sigma2_q20) == 0u);

    CHECK(sizeof(bobcat_context_t) == 16u);
    CHECK(alignof(bobcat_context_t) == 4u);
    CHECK(offsetof(bobcat_context_t, abi_cookie) == 0u);
    CHECK(offsetof(bobcat_context_t, requested_isa) == 4u);
    CHECK(offsetof(bobcat_context_t, active_isa) == 8u);
    CHECK(offsetof(bobcat_context_t, flags) == 12u);

    CHECK(sizeof(bobcat_evidence_t) == (kA64 == 8u ? 24u : 20u));
    CHECK(alignof(bobcat_evidence_t) == kA64);
    CHECK(offsetof(bobcat_evidence_t, flags) == 0u);
    CHECK(offsetof(bobcat_evidence_t, omitted_hi) == (kA64 == 8u ? 8u : 4u));
    CHECK(offsetof(bobcat_evidence_t, reference_lo) == (kA64 == 8u ? 16u : 12u));

    CHECK(sizeof(bobcat_geometry_t) == (kPtr == 8u ? 64u : 40u));
    CHECK(alignof(bobcat_geometry_t) == kPtr);
    CHECK(offsetof(bobcat_geometry_t, codec) == 0u);
    CHECK(offsetof(bobcat_geometry_t, min_looks) == 4u);
    CHECK(offsetof(bobcat_geometry_t, mandatory_checks) == 8u);
    CHECK(offsetof(bobcat_geometry_t, max_batch) == 12u);
    CHECK(offsetof(bobcat_geometry_t, data_bits) == 16u);
    CHECK(offsetof(bobcat_geometry_t, wire_bits) == 16u + kPtr);
    CHECK(offsetof(bobcat_geometry_t, data_bytes) == 16u + 2u * kPtr);
    CHECK(offsetof(bobcat_geometry_t, wire_bytes) == 16u + 3u * kPtr);
    CHECK(offsetof(bobcat_geometry_t, workspace_bytes) == 16u + 4u * kPtr);
    CHECK(offsetof(bobcat_geometry_t, plan_bytes) == 16u + 5u * kPtr);

    CHECK(sizeof(bobcat_golay_short_params_t) == (kA64 == 8u ? 32u : 28u));
    CHECK(alignof(bobcat_golay_short_params_t) == kA64);
    CHECK(offsetof(bobcat_golay_short_params_t, profile) == 0u);
    CHECK(offsetof(bobcat_golay_short_params_t, algorithm) == 4u);
    CHECK(offsetof(bobcat_golay_short_params_t, uap) == 8u);
    CHECK(offsetof(bobcat_golay_short_params_t, flags) == 12u);
    CHECK(offsetof(bobcat_golay_short_params_t, copies) == 16u);
    CHECK(offsetof(bobcat_golay_short_params_t, coset_mask) == (kA64 == 8u ? 24u : 20u));

    CHECK(sizeof(bobcat_hard_result_t) == 20u);
    CHECK(alignof(bobcat_hard_result_t) == 4u);
    CHECK(offsetof(bobcat_hard_result_t, status) == 0u);
    CHECK(offsetof(bobcat_hard_result_t, kind) == 4u);
    CHECK(offsetof(bobcat_hard_result_t, corrected) == 8u);
    CHECK(offsetof(bobcat_hard_result_t, erased_used) == 12u);
    CHECK(offsetof(bobcat_hard_result_t, failing_word_index) == 16u);

    CHECK(sizeof(bobcat_ldpc_hf_params_t) == 16u);
    CHECK(alignof(bobcat_ldpc_hf_params_t) == 4u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, graph) == 0u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, iterations) == 4u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, order) == 8u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, fold_crc) == 12u);

    CHECK(sizeof(bobcat_mlse_params_t) == 24u);
    CHECK(alignof(bobcat_mlse_params_t) == 4u);
    CHECK(offsetof(bobcat_mlse_params_t, line_code) == 0u);
    CHECK(offsetof(bobcat_mlse_params_t, data_bits) == 4u);
    CHECK(offsetof(bobcat_mlse_params_t, m) == 8u);
    CHECK(offsetof(bobcat_mlse_params_t, list) == 12u);
    CHECK(offsetof(bobcat_mlse_params_t, last_level) == 16u);
    CHECK(offsetof(bobcat_mlse_params_t, last_bit) == 20u);

    CHECK(sizeof(bobcat_qrn_params_t) == 20u);
    CHECK(alignof(bobcat_qrn_params_t) == 4u);
    CHECK(offsetof(bobcat_qrn_params_t, symbols) == 0u);
    CHECK(offsetof(bobcat_qrn_params_t, tones) == 4u);
    CHECK(offsetof(bobcat_qrn_params_t, pilots) == 8u);
    CHECK(offsetof(bobcat_qrn_params_t, floor_q24) == 12u);
    CHECK(offsetof(bobcat_qrn_params_t, nominal_q24) == 16u);

    CHECK(sizeof(bobcat_rfid_params_t) == 28u);
    CHECK(alignof(bobcat_rfid_params_t) == 4u);
    CHECK(offsetof(bobcat_rfid_params_t, profile) == 0u);
    CHECK(offsetof(bobcat_rfid_params_t, line) == 4u);

    CHECK(sizeof(bobcat_round_t) == 28u);
    CHECK(alignof(bobcat_round_t) == 4u);
    CHECK(offsetof(bobcat_round_t, kind) == 0u);
    CHECK(offsetof(bobcat_round_t, rv) == 4u);
    CHECK(offsetof(bobcat_round_t, repeat) == 8u);
    CHECK(offsetof(bobcat_round_t, session) == 12u);
    CHECK(offsetof(bobcat_round_t, sequence) == 16u);
    CHECK(offsetof(bobcat_round_t, k) == 20u);
    CHECK(offsetof(bobcat_round_t, rate) == 24u);

    CHECK(sizeof(bobcat_rs1b_params_t) == 28u);
    CHECK(alignof(bobcat_rs1b_params_t) == 4u);
    CHECK(offsetof(bobcat_rs1b_params_t, n) == 0u);
    CHECK(offsetof(bobcat_rs1b_params_t, k) == 4u);
    CHECK(offsetof(bobcat_rs1b_params_t, polynomial) == 8u);
    CHECK(offsetof(bobcat_rs1b_params_t, fcr) == 12u);
    CHECK(offsetof(bobcat_rs1b_params_t, prim) == 16u);
    CHECK(offsetof(bobcat_rs1b_params_t, basis) == 20u);
    CHECK(offsetof(bobcat_rs1b_params_t, soft_mode) == 24u);

    CHECK(sizeof(bobcat_short_batch_result_t) == (kA64 == 8u ? 80u : 76u));
    CHECK(alignof(bobcat_short_batch_result_t) == kA64);
    CHECK(offsetof(bobcat_short_batch_result_t, verify) == 0u);
    CHECK(offsetof(bobcat_short_batch_result_t, best_metric) == 32u);
    CHECK(offsetof(bobcat_short_batch_result_t, second_metric) == 40u);
    CHECK(offsetof(bobcat_short_batch_result_t, llr_margin) == 48u);
    CHECK(offsetof(bobcat_short_batch_result_t, hypothesis_index) == 56u);
    CHECK(offsetof(bobcat_short_batch_result_t, kind) == 60u);
    CHECK(offsetof(bobcat_short_batch_result_t, corrected) == 64u);
    CHECK(offsetof(bobcat_short_batch_result_t, effective_looks) == 68u);
    CHECK(offsetof(bobcat_short_batch_result_t, polarity_flipped) == 72u);

    CHECK(sizeof(bobcat_short_look_t) == 24u);
    CHECK(alignof(bobcat_short_look_t) == kA64);
    CHECK(offsetof(bobcat_short_look_t, best_metric) == 0u);
    CHECK(offsetof(bobcat_short_look_t, second_metric) == 8u);
    CHECK(offsetof(bobcat_short_look_t, corrected) == 16u);
    CHECK(offsetof(bobcat_short_look_t, polarity_flipped) == 20u);

    CHECK(sizeof(bobcat_soft_result_t) == 64u);
    CHECK(alignof(bobcat_soft_result_t) == kA64);
    CHECK(offsetof(bobcat_soft_result_t, verify) == 0u);
    CHECK(offsetof(bobcat_soft_result_t, best_metric) == 32u);
    CHECK(offsetof(bobcat_soft_result_t, second_metric) == 40u);
    CHECK(offsetof(bobcat_soft_result_t, kind) == 48u);
    CHECK(offsetof(bobcat_soft_result_t, corrected) == 52u);
    CHECK(offsetof(bobcat_soft_result_t, iterations) == 56u);
    CHECK(offsetof(bobcat_soft_result_t, trials) == 60u);

    CHECK(sizeof(bobcat_vara_hf_params_t) == 20u);
    CHECK(alignof(bobcat_vara_hf_params_t) == 4u);
    CHECK(offsetof(bobcat_vara_hf_params_t, k) == 0u);
    CHECK(offsetof(bobcat_vara_hf_params_t, rate) == 4u);
    CHECK(offsetof(bobcat_vara_hf_params_t, control) == 8u);
    CHECK(offsetof(bobcat_vara_hf_params_t, session) == 12u);
    CHECK(offsetof(bobcat_vara_hf_params_t, sequence) == 16u);

    CHECK(sizeof(bobcat_verify_policy_t) == 40u);
    CHECK(alignof(bobcat_verify_policy_t) == 4u);
    CHECK(offsetof(bobcat_verify_policy_t, model) == 0u);
    CHECK(offsetof(bobcat_verify_policy_t, tail_mode) == 4u);
    CHECK(offsetof(bobcat_verify_policy_t, llr_scale_q16) == 8u);
    CHECK(offsetof(bobcat_verify_policy_t, es_n0_q20) == 12u);
    CHECK(offsetof(bobcat_verify_policy_t, fa_bits) == 16u);
    CHECK(offsetof(bobcat_verify_policy_t, odds_bits) == 20u);
    CHECK(offsetof(bobcat_verify_policy_t, looks) == 24u);
    CHECK(offsetof(bobcat_verify_policy_t, required_checks) == 28u);
    CHECK(offsetof(bobcat_verify_policy_t, calibration_id) == 32u);
    CHECK(offsetof(bobcat_verify_policy_t, log_h0_h1_q16) == 36u);

    CHECK(sizeof(bobcat_verify_result_t) == 32u);
    CHECK(alignof(bobcat_verify_result_t) == kA64);
    CHECK(offsetof(bobcat_verify_result_t, log_post_ratio) == 0u);
    CHECK(offsetof(bobcat_verify_result_t, accepted) == 8u);
    CHECK(offsetof(bobcat_verify_result_t, candidate_count) == 12u);
    CHECK(offsetof(bobcat_verify_result_t, pfa_bound_log2) == 16u);
    CHECK(offsetof(bobcat_verify_result_t, flags) == 20u);
    CHECK(offsetof(bobcat_verify_result_t, winner) == 24u);
    CHECK(offsetof(bobcat_verify_result_t, residual_rank) == 28u);

    CHECK(sizeof(bobcat_viterbi_wava_params_t) == (kA64 == 8u ? 56u : 52u));
    CHECK(alignof(bobcat_viterbi_wava_params_t) == kA64);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, constraint) == 0u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, data_bits) == 4u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, g0) == 8u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, g1) == 12u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, invert) == 16u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, termination) == 20u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, puncture) == 24u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, period) == 32u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, list) == 36u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, profile) == 40u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, interleave) == 44u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, start_state) == 48u);

    if constexpr (kPtr == 8u) {
        CHECK(sizeof(bobcat_plan_spec_t) == 24u);
        CHECK(alignof(bobcat_plan_spec_t) == 8u);
        CHECK(offsetof(bobcat_plan_spec_t, codec) == 0u);
        CHECK(offsetof(bobcat_plan_spec_t, flags) == 4u);
        CHECK(offsetof(bobcat_plan_spec_t, batch) == 8u);
        CHECK(offsetof(bobcat_plan_spec_t, params) == 16u);
        CHECK(sizeof(bobcat_llr_t) == 24u);
        CHECK(alignof(bobcat_llr_t) == 8u);
        CHECK(offsetof(bobcat_llr_t, data) == 0u);
        CHECK(offsetof(bobcat_llr_t, count) == 8u);
        CHECK(offsetof(bobcat_llr_t, width) == 16u);
        CHECK(sizeof(bobcat_osd_params_t) == 40u);
        CHECK(alignof(bobcat_osd_params_t) == 8u);
        CHECK(offsetof(bobcat_osd_params_t, profile) == 0u);
        CHECK(offsetof(bobcat_osd_params_t, order) == 4u);
        CHECK(offsetof(bobcat_osd_params_t, n) == 8u);
        CHECK(offsetof(bobcat_osd_params_t, k) == 12u);
        CHECK(offsetof(bobcat_osd_params_t, flags) == 16u);
        CHECK(offsetof(bobcat_osd_params_t, generator) == 24u);
        CHECK(sizeof(bobcat_ro_t) == 16u);
        CHECK(alignof(bobcat_ro_t) == 8u);
        CHECK(offsetof(bobcat_ro_t, data) == 0u);
        CHECK(offsetof(bobcat_ro_t, bytes) == 8u);
        CHECK(sizeof(bobcat_rw_t) == 16u);
        CHECK(alignof(bobcat_rw_t) == 8u);
        CHECK(offsetof(bobcat_rw_t, data) == 0u);
        CHECK(offsetof(bobcat_rw_t, bytes) == 8u);
        CHECK(sizeof(bobcat_rx_t) == 56u);
        CHECK(alignof(bobcat_rx_t) == 8u);
        CHECK(offsetof(bobcat_rx_t, policy) == 0u);
        CHECK(offsetof(bobcat_rx_t, data) == 8u);
        CHECK(offsetof(bobcat_rx_t, reference) == 32u);
    } else {
        CHECK(sizeof(bobcat_plan_spec_t) == 16u);
        CHECK(alignof(bobcat_plan_spec_t) == 4u);
        CHECK(offsetof(bobcat_plan_spec_t, codec) == 0u);
        CHECK(offsetof(bobcat_plan_spec_t, flags) == 4u);
        CHECK(offsetof(bobcat_plan_spec_t, batch) == 8u);
        CHECK(offsetof(bobcat_plan_spec_t, params) == 12u);
        CHECK(sizeof(bobcat_llr_t) == 12u);
        CHECK(alignof(bobcat_llr_t) == 4u);
        CHECK(offsetof(bobcat_llr_t, data) == 0u);
        CHECK(offsetof(bobcat_llr_t, count) == 4u);
        CHECK(offsetof(bobcat_llr_t, width) == 8u);
        CHECK(sizeof(bobcat_osd_params_t) == 28u);
        CHECK(alignof(bobcat_osd_params_t) == 4u);
        CHECK(offsetof(bobcat_osd_params_t, profile) == 0u);
        CHECK(offsetof(bobcat_osd_params_t, order) == 4u);
        CHECK(offsetof(bobcat_osd_params_t, n) == 8u);
        CHECK(offsetof(bobcat_osd_params_t, k) == 12u);
        CHECK(offsetof(bobcat_osd_params_t, flags) == 16u);
        CHECK(offsetof(bobcat_osd_params_t, generator) == 20u);
        CHECK(sizeof(bobcat_ro_t) == 8u);
        CHECK(alignof(bobcat_ro_t) == 4u);
        CHECK(offsetof(bobcat_ro_t, data) == 0u);
        CHECK(offsetof(bobcat_ro_t, bytes) == 4u);
        CHECK(sizeof(bobcat_rw_t) == 8u);
        CHECK(alignof(bobcat_rw_t) == 4u);
        CHECK(offsetof(bobcat_rw_t, data) == 0u);
        CHECK(offsetof(bobcat_rw_t, bytes) == 4u);
        CHECK(sizeof(bobcat_rx_t) == 28u);
        CHECK(alignof(bobcat_rx_t) == 4u);
        CHECK(offsetof(bobcat_rx_t, policy) == 0u);
        CHECK(offsetof(bobcat_rx_t, data) == 4u);
        CHECK(offsetof(bobcat_rx_t, reference) == 16u);
    }

    printf("PASS: test_layout (all 28 struct sizes, alignments & field offsets verified; ptr=%zu align64=%zu)\n", kPtr, kA64);

    CHECK(sizeof(bobcat_tpc_params_t) == 16u);
    CHECK(alignof(bobcat_tpc_params_t) == 4u);
    CHECK(offsetof(bobcat_tpc_params_t, profile) == 0u);
    CHECK(offsetof(bobcat_tpc_params_t, half_iterations) == 4u);
    CHECK(offsetof(bobcat_tpc_params_t, chase_bits) == 8u);
    CHECK(offsetof(bobcat_tpc_params_t, flags) == 12u);

    CHECK(sizeof(bobcat_qr_model2_params_t) == 24u);
    CHECK(alignof(bobcat_qr_model2_params_t) == 4u);
    CHECK(offsetof(bobcat_qr_model2_params_t, version) == 0u);
    CHECK(offsetof(bobcat_qr_model2_params_t, ec_level) == 4u);
    CHECK(offsetof(bobcat_qr_model2_params_t, mask_pattern) == 8u);
    CHECK(offsetof(bobcat_qr_model2_params_t, input_kind) == 12u);
    CHECK(offsetof(bobcat_qr_model2_params_t, soft_mode) == 16u);
    CHECK(offsetof(bobcat_qr_model2_params_t, flags) == 20u);

    CHECK(sizeof(bobcat_qr_model2_geometry_t) == 40u + 4u * kPtr);
    CHECK(alignof(bobcat_qr_model2_geometry_t) == kPtr);
    CHECK(offsetof(bobcat_qr_model2_geometry_t, dimension) == 0u);
    CHECK(offsetof(bobcat_qr_model2_geometry_t, remainder_bits) == 36u);
    CHECK(offsetof(bobcat_qr_model2_geometry_t, total_codewords) == 40u);
    CHECK(offsetof(bobcat_qr_model2_geometry_t, workspace_bytes) == 40u + 3u * kPtr);

    return 0;
}
