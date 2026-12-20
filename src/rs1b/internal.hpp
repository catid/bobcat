/*
 * Bobcat (BOBCAT_1.0) — Internal RS1B & QR-Header module entry points
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_RS1B_INTERNAL_HPP
#define BOBCAT_RS1B_INTERNAL_HPP

#include "bobcat/bobcat.h"

namespace bobcat::rs1b {

static constexpr uint32_t kProfileTagRs1bSoft = 0x52533142u; // 'RS1B'
static constexpr uint32_t kProfileTagQrHeader = 0x51524844u; // 'QRHD'

bobcat_status_t rs1b_workspace_bytes_entry(
    const bobcat_rs1b_params_t *p,
    size_t words,
    size_t *bytes) noexcept;

bobcat_status_t rs1b_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    size_t words,
    bobcat_ro_t messages,
    bobcat_rw_t workspace,
    bobcat_rw_t codewords) noexcept;

bobcat_status_t rs1b_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    size_t words,
    bobcat_ro_t received,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_result_t *reports,
    size_t report_count) noexcept;

bobcat_status_t rs1b_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const bobcat_rx_t *rx,
    size_t words,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_result_t *reports,
    size_t report_count) noexcept;

bobcat_status_t qr_header_workspace_bytes_entry(
    const bobcat_qr_header_params_t *p,
    size_t *bytes) noexcept;

bobcat_status_t qr_header_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_qr_header_params_t *p,
    uint8_t value,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept;

bobcat_status_t qr_header_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_qr_header_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    uint8_t *value,
    bobcat_result_t *report) noexcept;

} // namespace bobcat::rs1b

#endif // BOBCAT_RS1B_INTERNAL_HPP
