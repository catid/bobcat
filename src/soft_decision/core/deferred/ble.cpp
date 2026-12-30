/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (bobcat_ble_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "wireless/internal.hpp"

extern "C" {

bobcat_status_t bobcat_ble_workspace_bytes(
    const bobcat_ble_params_t *p, size_t *bytes) {
    return bobcat::wireless::ble_workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_ble_encode(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    bobcat_ro_t pdu, bobcat_rw_t workspace, bobcat_rw_t chips) {
    return bobcat::wireless::ble_encode_entry(ctx, p, pdu, workspace, chips);
}

bobcat_status_t bobcat_ble_decode(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t pdu,
    bobcat_soft_result_t *report) {
    return bobcat::wireless::ble_decode_entry(ctx, p, rx, workspace, pdu, report);
}

} // extern "C"
