/*
 * Bobcat (BOBCAT_1.0) — C++20 ABI struct size, alignment & exhaustive offsetof verifier
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

struct LegacyGolayShortEmbed {
    uint32_t tag;
    bobcat_golay_short_params_t params;
};

int main() {
    CHECK(sizeof(bobcat_status_t) == 4u);
    CHECK(sizeof(bobcat_isa_t) == 4u);
    CHECK(alignof(bobcat_golay_short_params_t) == 4u);
    CHECK(sizeof(LegacyGolayShortEmbed) == 36u);
    CHECK(offsetof(LegacyGolayShortEmbed, params) == 4u);

    CHECK(sizeof(bobcat_adsb_params_t) == 32u);
    CHECK(alignof(bobcat_adsb_params_t) == 4u);
    CHECK(offsetof(bobcat_adsb_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_adsb_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_adsb_params_t, flags) == 8u);
    CHECK(offsetof(bobcat_adsb_params_t, known_address) == 12u);
    CHECK(offsetof(bobcat_adsb_params_t, track_confirmed) == 16u);
    CHECK(offsetof(bobcat_adsb_params_t, burst_start) == 20u);
    CHECK(offsetof(bobcat_adsb_params_t, burst_bits) == 24u);
    CHECK(offsetof(bobcat_adsb_params_t, reserved) == 28u);
    CHECK(sizeof(bobcat_ble_params_t) == 32u);
    CHECK(alignof(bobcat_ble_params_t) == 4u);
    CHECK(offsetof(bobcat_ble_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_ble_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_ble_params_t, spreading) == 8u);
    CHECK(offsetof(bobcat_ble_params_t, pdu_bits) == 12u);
    CHECK(offsetof(bobcat_ble_params_t, access_address) == 16u);
    CHECK(offsetof(bobcat_ble_params_t, crc_init) == 20u);
    CHECK(offsetof(bobcat_ble_params_t, channel) == 24u);
    CHECK(offsetof(bobcat_ble_params_t, list) == 28u);
    CHECK(sizeof(bobcat_candidate_t) == 32u);
    CHECK(alignof(bobcat_candidate_t) == 8u);
    CHECK(offsetof(bobcat_candidate_t, log_mass_lo) == 0u);
    CHECK(offsetof(bobcat_candidate_t, log_mass_hi) == 8u);
    CHECK(offsetof(bobcat_candidate_t, index) == 16u);
    CHECK(offsetof(bobcat_candidate_t, checked) == 20u);
    CHECK(offsetof(bobcat_candidate_t, failed) == 24u);
    CHECK(offsetof(bobcat_candidate_t, residual_rank) == 28u);
    CHECK(sizeof(bobcat_context_t) == 32u);
    CHECK(alignof(bobcat_context_t) == 4u);
    CHECK(offsetof(bobcat_context_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_context_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_context_t, requested_isa) == 8u);
    CHECK(offsetof(bobcat_context_t, active_isa) == 12u);
    CHECK(offsetof(bobcat_context_t, flags) == 16u);
    CHECK(offsetof(bobcat_context_t, reserved) == 20u);
    CHECK(sizeof(bobcat_evidence_t) == 32u);
    CHECK(alignof(bobcat_evidence_t) == 8u);
    CHECK(offsetof(bobcat_evidence_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_evidence_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_evidence_t, flags) == 8u);
    CHECK(offsetof(bobcat_evidence_t, reserved) == 12u);
    CHECK(offsetof(bobcat_evidence_t, omitted_hi) == 16u);
    CHECK(offsetof(bobcat_evidence_t, reference_lo) == 24u);
    CHECK(sizeof(bobcat_golay_short_params_t) == 32u);
    CHECK(alignof(bobcat_golay_short_params_t) == 4u);
    CHECK(offsetof(bobcat_golay_short_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_golay_short_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_golay_short_params_t, profile) == 8u);
    CHECK(offsetof(bobcat_golay_short_params_t, algorithm) == 12u);
    CHECK(offsetof(bobcat_golay_short_params_t, uap) == 16u);
    CHECK(offsetof(bobcat_golay_short_params_t, flags) == 20u);
    CHECK(offsetof(bobcat_golay_short_params_t, coset_mask_lo) == 24u);
    CHECK(offsetof(bobcat_golay_short_params_t, coset_mask_hi) == 28u);
    CHECK(sizeof(bobcat_ldpc_hf_params_t) == 32u);
    CHECK(alignof(bobcat_ldpc_hf_params_t) == 4u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, graph) == 8u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, iterations) == 12u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, order) == 16u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, fold_crc) == 20u);
    CHECK(offsetof(bobcat_ldpc_hf_params_t, reserved) == 24u);
    CHECK(sizeof(bobcat_mlse_params_t) == 32u);
    CHECK(alignof(bobcat_mlse_params_t) == 4u);
    CHECK(offsetof(bobcat_mlse_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_mlse_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_mlse_params_t, line_code) == 8u);
    CHECK(offsetof(bobcat_mlse_params_t, data_bits) == 12u);
    CHECK(offsetof(bobcat_mlse_params_t, m) == 16u);
    CHECK(offsetof(bobcat_mlse_params_t, list) == 20u);
    CHECK(offsetof(bobcat_mlse_params_t, last_level) == 24u);
    CHECK(offsetof(bobcat_mlse_params_t, last_bit) == 28u);
    CHECK(sizeof(bobcat_qr_header_params_t) == 16u);
    CHECK(alignof(bobcat_qr_header_params_t) == 4u);
    CHECK(offsetof(bobcat_qr_header_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_qr_header_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_qr_header_params_t, profile) == 8u);
    CHECK(offsetof(bobcat_qr_header_params_t, copies) == 12u);
    CHECK(sizeof(bobcat_qrn_params_t) == 32u);
    CHECK(alignof(bobcat_qrn_params_t) == 4u);
    CHECK(offsetof(bobcat_qrn_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_qrn_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_qrn_params_t, symbols) == 8u);
    CHECK(offsetof(bobcat_qrn_params_t, tones) == 12u);
    CHECK(offsetof(bobcat_qrn_params_t, pilots) == 16u);
    CHECK(offsetof(bobcat_qrn_params_t, floor_q24) == 20u);
    CHECK(offsetof(bobcat_qrn_params_t, nominal_q24) == 24u);
    CHECK(offsetof(bobcat_qrn_params_t, reserved) == 28u);
    CHECK(sizeof(bobcat_result_t) == 64u);
    CHECK(alignof(bobcat_result_t) == 8u);
    CHECK(offsetof(bobcat_result_t, verify) == 0u);
    CHECK(offsetof(bobcat_result_t, best_metric) == 32u);
    CHECK(offsetof(bobcat_result_t, second_metric) == 40u);
    CHECK(offsetof(bobcat_result_t, kind) == 48u);
    CHECK(offsetof(bobcat_result_t, corrected) == 52u);
    CHECK(offsetof(bobcat_result_t, iterations) == 56u);
    CHECK(offsetof(bobcat_result_t, trials) == 60u);
    CHECK(sizeof(bobcat_rfid_params_t) == 48u);
    CHECK(alignof(bobcat_rfid_params_t) == 4u);
    CHECK(offsetof(bobcat_rfid_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_rfid_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_rfid_params_t, profile) == 8u);
    CHECK(offsetof(bobcat_rfid_params_t, reserved) == 12u);
    CHECK(offsetof(bobcat_rfid_params_t, line) == 16u);
    CHECK(sizeof(bobcat_round_t) == 32u);
    CHECK(alignof(bobcat_round_t) == 4u);
    CHECK(offsetof(bobcat_round_t, kind) == 0u);
    CHECK(offsetof(bobcat_round_t, rv) == 4u);
    CHECK(offsetof(bobcat_round_t, repeat) == 8u);
    CHECK(offsetof(bobcat_round_t, reserved) == 12u);
    CHECK(offsetof(bobcat_round_t, session) == 16u);
    CHECK(offsetof(bobcat_round_t, sequence) == 20u);
    CHECK(offsetof(bobcat_round_t, k) == 24u);
    CHECK(offsetof(bobcat_round_t, rate) == 28u);
    CHECK(sizeof(bobcat_rs1b_params_t) == 48u);
    CHECK(alignof(bobcat_rs1b_params_t) == 4u);
    CHECK(offsetof(bobcat_rs1b_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_rs1b_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_rs1b_params_t, n) == 8u);
    CHECK(offsetof(bobcat_rs1b_params_t, k) == 12u);
    CHECK(offsetof(bobcat_rs1b_params_t, polynomial) == 16u);
    CHECK(offsetof(bobcat_rs1b_params_t, fcr) == 20u);
    CHECK(offsetof(bobcat_rs1b_params_t, prim) == 24u);
    CHECK(offsetof(bobcat_rs1b_params_t, basis) == 28u);
    CHECK(offsetof(bobcat_rs1b_params_t, soft_mode) == 32u);
    CHECK(offsetof(bobcat_rs1b_params_t, reserved) == 36u);
    CHECK(sizeof(bobcat_short_batch_result_t) == 80u);
    CHECK(alignof(bobcat_short_batch_result_t) == 8u);
    CHECK(offsetof(bobcat_short_batch_result_t, verify) == 0u);
    CHECK(offsetof(bobcat_short_batch_result_t, best_metric) == 32u);
    CHECK(offsetof(bobcat_short_batch_result_t, second_metric) == 40u);
    CHECK(offsetof(bobcat_short_batch_result_t, llr_margin) == 48u);
    CHECK(offsetof(bobcat_short_batch_result_t, hypothesis_index) == 56u);
    CHECK(offsetof(bobcat_short_batch_result_t, kind) == 60u);
    CHECK(offsetof(bobcat_short_batch_result_t, corrected) == 64u);
    CHECK(offsetof(bobcat_short_batch_result_t, effective_looks) == 68u);
    CHECK(offsetof(bobcat_short_batch_result_t, polarity_flipped) == 72u);
    CHECK(offsetof(bobcat_short_batch_result_t, reserved) == 73u);
    CHECK(sizeof(bobcat_short_look_t) == 24u);
    CHECK(alignof(bobcat_short_look_t) == 8u);
    CHECK(offsetof(bobcat_short_look_t, best_metric) == 0u);
    CHECK(offsetof(bobcat_short_look_t, second_metric) == 8u);
    CHECK(offsetof(bobcat_short_look_t, corrected) == 16u);
    CHECK(offsetof(bobcat_short_look_t, polarity_flipped) == 20u);
    CHECK(offsetof(bobcat_short_look_t, reserved) == 21u);
    CHECK(sizeof(bobcat_vara_hf_params_t) == 32u);
    CHECK(alignof(bobcat_vara_hf_params_t) == 4u);
    CHECK(offsetof(bobcat_vara_hf_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_vara_hf_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_vara_hf_params_t, k) == 8u);
    CHECK(offsetof(bobcat_vara_hf_params_t, rate) == 12u);
    CHECK(offsetof(bobcat_vara_hf_params_t, control) == 16u);
    CHECK(offsetof(bobcat_vara_hf_params_t, session) == 20u);
    CHECK(offsetof(bobcat_vara_hf_params_t, sequence) == 24u);
    CHECK(offsetof(bobcat_vara_hf_params_t, reserved) == 28u);
    CHECK(sizeof(bobcat_verify_policy_t) == 64u);
    CHECK(alignof(bobcat_verify_policy_t) == 4u);
    CHECK(offsetof(bobcat_verify_policy_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_verify_policy_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_verify_policy_t, model) == 8u);
    CHECK(offsetof(bobcat_verify_policy_t, tail_mode) == 12u);
    CHECK(offsetof(bobcat_verify_policy_t, llr_scale_q16) == 16u);
    CHECK(offsetof(bobcat_verify_policy_t, sigma2_q20) == 20u);
    CHECK(offsetof(bobcat_verify_policy_t, es_n0_q20) == 24u);
    CHECK(offsetof(bobcat_verify_policy_t, fa_bits) == 28u);
    CHECK(offsetof(bobcat_verify_policy_t, odds_bits) == 32u);
    CHECK(offsetof(bobcat_verify_policy_t, looks) == 36u);
    CHECK(offsetof(bobcat_verify_policy_t, required_checks) == 40u);
    CHECK(offsetof(bobcat_verify_policy_t, calibration_id) == 44u);
    CHECK(offsetof(bobcat_verify_policy_t, log_h0_h1_q16) == 48u);
    CHECK(offsetof(bobcat_verify_policy_t, reserved) == 52u);
    CHECK(sizeof(bobcat_verify_result_t) == 32u);
    CHECK(alignof(bobcat_verify_result_t) == 8u);
    CHECK(offsetof(bobcat_verify_result_t, log_post_ratio) == 0u);
    CHECK(offsetof(bobcat_verify_result_t, accepted) == 8u);
    CHECK(offsetof(bobcat_verify_result_t, candidate_count) == 12u);
    CHECK(offsetof(bobcat_verify_result_t, pfa_bound_log2) == 16u);
    CHECK(offsetof(bobcat_verify_result_t, flags) == 20u);
    CHECK(offsetof(bobcat_verify_result_t, winner) == 24u);
    CHECK(offsetof(bobcat_verify_result_t, residual_rank) == 28u);
    CHECK(sizeof(bobcat_viterbi_wava_params_t) == 64u);
    CHECK(alignof(bobcat_viterbi_wava_params_t) == 8u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, struct_bytes) == 0u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, abi_version) == 4u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, constraint) == 8u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, data_bits) == 12u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, g0) == 16u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, g1) == 20u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, invert) == 24u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, termination) == 28u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, puncture) == 32u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, period) == 40u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, list) == 44u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, profile) == 48u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, interleave) == 52u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, start_state) == 56u);
    CHECK(offsetof(bobcat_viterbi_wava_params_t, reserved) == 60u);

    if constexpr (sizeof(void *) == 8u) {
        CHECK(sizeof(bobcat_llr_t) == 24u);
        CHECK(alignof(bobcat_llr_t) == 8u);
        CHECK(offsetof(bobcat_llr_t, data) == 0u);
        CHECK(offsetof(bobcat_llr_t, count) == 8u);
        CHECK(offsetof(bobcat_llr_t, width) == 16u);
        CHECK(offsetof(bobcat_llr_t, reserved) == 20u);
        CHECK(sizeof(bobcat_osd_params_t) == 48u);
        CHECK(alignof(bobcat_osd_params_t) == 8u);
        CHECK(offsetof(bobcat_osd_params_t, struct_bytes) == 0u);
        CHECK(offsetof(bobcat_osd_params_t, abi_version) == 4u);
        CHECK(offsetof(bobcat_osd_params_t, profile) == 8u);
        CHECK(offsetof(bobcat_osd_params_t, order) == 12u);
        CHECK(offsetof(bobcat_osd_params_t, n) == 16u);
        CHECK(offsetof(bobcat_osd_params_t, k) == 20u);
        CHECK(offsetof(bobcat_osd_params_t, reserved) == 24u);
        CHECK(offsetof(bobcat_osd_params_t, generator) == 32u);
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
    }

    printf("PASS: test_layout (all 25 struct sizes, alignments & field offsets verified)\n");
    return 0;
}
