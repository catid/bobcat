/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (bobcat_adsb_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "wireless/internal.hpp"

extern "C" {

bobcat_status_t bobcat_adsb_workspace_bytes(
    const bobcat_adsb_params_t *p, size_t *bytes) {
    return bobcat::wireless::adsb_workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_adsb_encode(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    bobcat_ro_t payload, bobcat_rw_t workspace, bobcat_rw_t frame) {
    return bobcat::wireless::adsb_encode_entry(ctx, p, payload, workspace, frame);
}

bobcat_status_t bobcat_adsb_decode(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    const bobcat_rx_t *rx, bobcat_ro_t sums_q12, bobcat_rw_t workspace,
    bobcat_rw_t frame, bobcat_soft_result_t *report) {
    return bobcat::wireless::adsb_decode_entry(ctx, p, rx, sums_q12, workspace, frame, report);
}

} // extern "C"
