/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (bobcat_rs1b_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "rs1b/internal.hpp"

extern "C" {

bobcat_status_t bobcat_rs1b_workspace_bytes(
    const bobcat_rs1b_params_t *p, size_t words, size_t *bytes) {
    return bobcat::rs1b::rs1b_workspace_bytes_entry(p, words, bytes);
}

bobcat_status_t bobcat_rs1b_encode(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p, size_t words,
    bobcat_ro_t messages, bobcat_rw_t workspace, bobcat_rw_t codewords) {
    return bobcat::rs1b::rs1b_encode_entry(ctx, p, words, messages, workspace, codewords);
}

bobcat_status_t bobcat_rs1b_decode(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p, size_t words,
    bobcat_ro_t received, bobcat_ro_t erased, bobcat_rw_t workspace,
    bobcat_rw_t corrected_words, bobcat_hard_result_t *reports, size_t report_count) {
    return bobcat::rs1b::rs1b_decode_entry(
        ctx, p, words, received, erased, workspace, corrected_words, reports, report_count);
}

bobcat_status_t bobcat_rs1b_decode_soft(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p,
    const bobcat_rx_t *rx, size_t words, bobcat_ro_t erased,
    bobcat_rw_t workspace, bobcat_rw_t corrected_words,
    bobcat_soft_result_t *reports, size_t report_count) {
    return bobcat::rs1b::rs1b_decode_soft_entry(
        ctx, p, rx, words, erased, workspace, corrected_words, reports, report_count);
}

} // extern "C"
