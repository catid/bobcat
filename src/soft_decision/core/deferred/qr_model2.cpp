/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (bobcat_qr_model2_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "qr_model2/internal.hpp"

extern "C" {

bobcat_status_t bobcat_qr_model2_geometry(
    const bobcat_qr_model2_params_t *p, bobcat_qr_model2_geometry_t *out) {
    return bobcat::qr_model2::qr_model2_geometry_entry(p, out);
}

bobcat_status_t bobcat_qr_model2_encode(
    const bobcat_context_t *ctx, const bobcat_qr_model2_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t output) {
    return bobcat::qr_model2::qr_model2_encode_entry(ctx, p, data, workspace, output);
}

bobcat_status_t bobcat_qr_model2_decode_soft(
    const bobcat_context_t *ctx, const bobcat_qr_model2_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *aggregate_report) {
    return bobcat::qr_model2::qr_model2_decode_soft_entry(ctx, p, rx, workspace, data, aggregate_report);
}

} // extern "C"
