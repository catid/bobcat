/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Internal entry points for ISO/IEC 18004 QR Model 2 Helper
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_QR_MODEL2_INTERNAL_HPP
#define BOBCAT_QR_MODEL2_INTERNAL_HPP

#include "bobcat/soft_decision.h"

namespace bobcat::qr_model2 {

bobcat_status_t qr_model2_geometry_entry(
    const bobcat_qr_model2_params_t *p,
    bobcat_qr_model2_geometry_t *out) noexcept;

bobcat_status_t qr_model2_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_qr_model2_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t output) noexcept;

bobcat_status_t qr_model2_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_qr_model2_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *aggregate_report) noexcept;

} // namespace bobcat::qr_model2

#endif // BOBCAT_QR_MODEL2_INTERNAL_HPP
