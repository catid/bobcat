/*
 * Bobcat (BOBCAT_1.0) — Public C99 functions 16–17 (bobcat_qr_header_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "rs1b/internal.hpp"

extern "C" {

bobcat_status_t bobcat_qr_header_workspace_bytes(
    const bobcat_qr_header_params_t *p, size_t *bytes) {
    return bobcat::rs1b::qr_header_workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_qr_header_encode(
    const bobcat_context_t *ctx, const bobcat_qr_header_params_t *p,
    uint8_t value, bobcat_rw_t workspace, bobcat_rw_t codeword) {
    return bobcat::rs1b::qr_header_encode_entry(ctx, p, value, workspace, codeword);
}

bobcat_status_t bobcat_qr_header_decode_soft(
    const bobcat_context_t *ctx, const bobcat_qr_header_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, uint8_t *value,
    bobcat_result_t *report) {
    return bobcat::rs1b::qr_header_decode_soft_entry(ctx, p, rx, workspace, value, report);
}

} // extern "C"
