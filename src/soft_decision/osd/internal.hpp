/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Internal OSD module & reusable sub-engine entry points
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_OSD_INTERNAL_HPP
#define BOBCAT_OSD_INTERNAL_HPP

#include "bobcat/soft_decision.h"
#include "kernels/table.hpp"
#include "osd/kernels.hpp"
#include "osd/presets.hpp"
#include "verify/cell_registry.hpp"

namespace bobcat::osd {

using OsdSubcodeFilterFn = bool (*)(const uint8_t *msg_msb, const uint8_t *cw_msb, void *user) noexcept;

bobcat_status_t osd_workspace_bytes_entry(
    const bobcat_osd_params_t *p,
    size_t *bytes) noexcept;

bobcat_status_t osd_encode_planned(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p,
    const uint64_t (*cached_g)[kOsdMaxLimbs],
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept;

bobcat_status_t osd_decode_planned(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p,
    const uint64_t (*cached_g)[kOsdMaxLimbs],
    const verify::DecoderCellSpec *cached_cell_tag,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept;

bobcat_status_t osd_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept;

bobcat_status_t osd_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept;

} // namespace bobcat::osd

#endif // BOBCAT_OSD_INTERNAL_HPP
