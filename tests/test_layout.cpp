/*
 * Bobcat (BOBCAT_1.0) — C++20 ABI struct size, alignment & offsetof verifier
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

int main() {
    CHECK(sizeof(bobcat_status_t) == 4u);
    CHECK(sizeof(bobcat_isa_t) == 4u);
    CHECK(sizeof(bobcat_context_t) == 32u);
    CHECK(sizeof(bobcat_verify_policy_t) == 64u);
    CHECK(sizeof(bobcat_candidate_t) == 32u);
    CHECK(sizeof(bobcat_evidence_t) == 32u);
    CHECK(sizeof(bobcat_verify_result_t) == 32u);
    CHECK(sizeof(bobcat_result_t) == 64u);
    CHECK(sizeof(bobcat_rs1b_params_t) == 48u);
    CHECK(sizeof(bobcat_qr_header_params_t) == 16u);
    CHECK(sizeof(bobcat_golay_short_params_t) == 32u);
    CHECK(sizeof(bobcat_short_look_t) == 24u);
    CHECK(sizeof(bobcat_short_batch_result_t) == 80u);
    CHECK(sizeof(bobcat_viterbi_wava_params_t) == 64u);
    CHECK(sizeof(bobcat_mlse_params_t) == 32u);
    CHECK(sizeof(bobcat_ldpc_hf_params_t) == 32u);
    CHECK(sizeof(bobcat_vara_hf_params_t) == 32u);
    CHECK(sizeof(bobcat_round_t) == 32u);
    CHECK(sizeof(bobcat_qrn_params_t) == 32u);
    CHECK(sizeof(bobcat_adsb_params_t) == 32u);
    CHECK(sizeof(bobcat_ble_params_t) == 32u);
    CHECK(sizeof(bobcat_rfid_params_t) == 48u);

    if constexpr (sizeof(void *) == 8u) {
        CHECK(sizeof(bobcat_ro_t) == 16u);
        CHECK(sizeof(bobcat_rw_t) == 16u);
        CHECK(sizeof(bobcat_llr_t) == 24u);
        CHECK(sizeof(bobcat_rx_t) == 56u);
        CHECK(sizeof(bobcat_osd_params_t) == 48u);
    }

    CHECK(offsetof(bobcat_verify_result_t, log_post_ratio) == 0u);
    CHECK(offsetof(bobcat_verify_result_t, accepted) == 8u);
    CHECK(offsetof(bobcat_verify_result_t, candidate_count) == 12u);
    CHECK(offsetof(bobcat_verify_result_t, pfa_bound_log2) == 16u);
    CHECK(offsetof(bobcat_verify_result_t, flags) == 20u);
    CHECK(offsetof(bobcat_verify_result_t, winner) == 24u);
    CHECK(offsetof(bobcat_verify_result_t, residual_rank) == 28u);

    CHECK(offsetof(bobcat_result_t, verify) == 0u);
    CHECK(offsetof(bobcat_result_t, best_metric) == 32u);
    CHECK(offsetof(bobcat_result_t, second_metric) == 40u);
    CHECK(offsetof(bobcat_result_t, kind) == 48u);

    CHECK(offsetof(bobcat_golay_short_params_t, flags) == 20u);
    CHECK(offsetof(bobcat_golay_short_params_t, coset_mask) == 24u);

    CHECK(offsetof(bobcat_short_look_t, best_metric) == 0u);
    CHECK(offsetof(bobcat_short_look_t, second_metric) == 8u);
    CHECK(offsetof(bobcat_short_look_t, corrected) == 16u);
    CHECK(offsetof(bobcat_short_look_t, polarity_flipped) == 20u);

    CHECK(offsetof(bobcat_short_batch_result_t, verify) == 0u);
    CHECK(offsetof(bobcat_short_batch_result_t, best_metric) == 32u);
    CHECK(offsetof(bobcat_short_batch_result_t, second_metric) == 40u);
    CHECK(offsetof(bobcat_short_batch_result_t, llr_margin) == 48u);
    CHECK(offsetof(bobcat_short_batch_result_t, hypothesis_index) == 56u);
    CHECK(offsetof(bobcat_short_batch_result_t, kind) == 60u);
    CHECK(offsetof(bobcat_short_batch_result_t, corrected) == 64u);
    CHECK(offsetof(bobcat_short_batch_result_t, effective_looks) == 68u);
    CHECK(offsetof(bobcat_short_batch_result_t, polarity_flipped) == 72u);

    printf("PASS: test_layout (all 25 struct sizes & field offsets verified)\n");
    return 0;
}
