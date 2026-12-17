/*
 * Bobcat (BOBCAT_1.0) — Public C99 ABI entry points for bobcat_osd (exports 28-30)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "osd/internal.hpp"

extern "C" {

bobcat_status_t bobcat_osd_workspace_bytes(
    const bobcat_osd_params_t *p, size_t *bytes) {
    return bobcat::osd::osd_workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_osd_encode(
    const bobcat_context_t *ctx, const bobcat_osd_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword) {
    return bobcat::osd::osd_encode_entry(ctx, p, data, workspace, codeword);
}

bobcat_status_t bobcat_osd_decode(
    const bobcat_context_t *ctx, const bobcat_osd_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report) {
    return bobcat::osd::osd_decode_entry(ctx, p, rx, workspace, data, report);
}

} // extern "C"
