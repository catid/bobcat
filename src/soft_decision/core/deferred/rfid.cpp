/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (bobcat_rfid_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "wireless/internal.hpp"

extern "C" {

bobcat_status_t bobcat_rfid_workspace_bytes(
    const bobcat_rfid_params_t *p, size_t *bytes) {
    return bobcat::wireless::rfid_workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_rfid_encode(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t encoded) {
    return bobcat::wireless::rfid_encode_entry(ctx, p, data, workspace, encoded);
}

bobcat_status_t bobcat_rfid_decode(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report) {
    return bobcat::wireless::rfid_decode_entry(ctx, p, rx, workspace, data, report);
}

} // extern "C"
