/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (bobcat_tpc_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "tpc/internal.hpp"

extern "C" {

bobcat_status_t bobcat_tpc_workspace_bytes(
    const bobcat_tpc_params_t *p, size_t *bytes) {
    return bobcat::tpc::tpc_workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_tpc_encode(
    const bobcat_context_t *ctx, const bobcat_tpc_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword) {
    return bobcat::tpc::tpc_encode_entry(ctx, p, data, workspace, codeword);
}

bobcat_status_t bobcat_tpc_decode(
    const bobcat_context_t *ctx, const bobcat_tpc_params_t *p,
    bobcat_ro_t received, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_hard_result_t *report) {
    return bobcat::tpc::tpc_decode_entry(ctx, p, received, workspace, data, report);
}

bobcat_status_t bobcat_tpc_decode_soft(
    const bobcat_context_t *ctx, const bobcat_tpc_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report) {
    return bobcat::tpc::tpc_decode_soft_entry(ctx, p, rx, workspace, data, report);
}

} // extern "C"
