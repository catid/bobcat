/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Internal entry points for Rectangular Extended-BCH TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_TPC_INTERNAL_HPP
#define BOBCAT_TPC_INTERNAL_HPP

#include "bobcat/soft_decision.h"

namespace bobcat::tpc {

struct TpcProfileGeometry {
    uint32_t n_dim;
    uint32_t k_dim;
    bool has_crc32c;
    size_t k2_bits;
    size_t data_bits;
    size_t data_bytes;
    size_t wire_bits;
    size_t wire_bytes;
    size_t workspace_bytes;
    uint32_t eff_half_iters;
    uint32_t eff_chase_bits;
    uint32_t mandatory_checks;
};

bobcat_status_t validate_tpc_params(
    const bobcat_tpc_params_t *p,
    TpcProfileGeometry *out_geom) noexcept;

bobcat_status_t tpc_workspace_bytes_entry(
    const bobcat_tpc_params_t *p,
    size_t *bytes) noexcept;

bobcat_status_t tpc_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_tpc_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept;

bobcat_status_t tpc_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_tpc_params_t *p,
    bobcat_ro_t received,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_hard_result_t *report) noexcept;

bobcat_status_t tpc_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_tpc_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept;

} // namespace bobcat::tpc

#endif // BOBCAT_TPC_INTERNAL_HPP
