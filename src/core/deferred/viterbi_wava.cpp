/*
 * Bobcat (BOBCAT_1.0) — Public C99 functions 22–25 (bobcat_viterbi_wava_*)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "viterbi/internal.hpp"

extern "C" {

bobcat_status_t bobcat_viterbi_wava_workspace_bytes(
    const bobcat_viterbi_wava_params_t *p, size_t *bytes) {
    return bobcat::viterbi::viterbi_wava_workspace_bytes_entry(p, bytes);
}

bobcat_status_t bobcat_viterbi_wava_encode(
    const bobcat_context_t *ctx, const bobcat_viterbi_wava_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t coded) {
    return bobcat::viterbi::viterbi_wava_encode_entry(ctx, p, data, workspace, coded);
}

bobcat_status_t bobcat_viterbi_wava_decode(
    const bobcat_context_t *ctx, const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report) {
    return bobcat::viterbi::viterbi_wava_decode_entry(ctx, p, rx, workspace, data, report);
}

bobcat_status_t bobcat_viterbi_wava_decode_ccsds(
    const bobcat_context_t *ctx, const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report) {
    return bobcat::viterbi::viterbi_wava_decode_ccsds_entry(ctx, p, rx, workspace, data, report);
}

} // extern "C"
