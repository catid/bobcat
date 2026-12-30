/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (bobcat_golay_short_* & bobcat_short_decode_batch)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "golay/internal.hpp"

extern "C" {

bobcat_status_t bobcat_golay_short_workspace_bytes(
    const bobcat_golay_short_params_t *p, size_t *bytes) {
    return bobcat::golay::golay_short_workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_golay_short_encode(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) {
    return bobcat::golay::golay_short_encode_entry(ctx, p, data, workspace, codeword);
}

bobcat_status_t bobcat_golay_short_decode(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    bobcat_ro_t received,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_hard_result_t *report) {
    return bobcat::golay::golay_short_decode_entry(ctx, p, received, workspace, data, report);
}

bobcat_status_t bobcat_golay_short_decode_soft(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) {
    return bobcat::golay::golay_short_decode_soft_entry(ctx, p, rx, workspace, data, report);
}

bobcat_status_t bobcat_short_decode_batch(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx,
    size_t looks,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_short_batch_result_t *report,
    bobcat_short_look_t *look_reports,
    size_t look_report_count) {
    return bobcat::golay::short_decode_batch_entry(
        ctx, p, rx, looks, workspace, data, report, look_reports, look_report_count);
}

} // extern "C"
