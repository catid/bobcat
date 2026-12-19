/*
 * Bobcat (BOBCAT_1.0) — Shared API validation & overlap checks
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_PRIVATE_HPP
#define BOBCAT_CORE_PRIVATE_HPP

#include "bobcat/bobcat.h"
#include "core/checked.hpp"
#include "core/dispatch.hpp"

namespace bobcat {

static constexpr uint32_t kAllCheckBitsMask =
    BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_CRC | BOBCAT_CHECK_PARITY |
    BOBCAT_CHECK_SYNC | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_TRACK |
    BOBCAT_CHECK_SESSION | BOBCAT_CHECK_REENCODE;

struct SpanRef {
    const void *ptr;
    size_t bytes;
    bool writable;
};

[[maybe_unused]] static inline bobcat_status_t check_no_writable_overlaps(
    const SpanRef *spans, size_t count) noexcept {
    for (size_t i = 0u; i < count; ++i) {
        if (!span_address_valid(spans[i].ptr, spans[i].bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
    }
    for (size_t i = 0u; i < count; ++i) {
        if (!spans[i].writable || spans[i].ptr == nullptr || spans[i].bytes == 0u) {
            continue;
        }
        for (size_t j = 0u; j < count; ++j) {
            if (i == j || spans[j].ptr == nullptr || spans[j].bytes == 0u) {
                continue;
            }
            if (ranges_overlap(spans[i].ptr, spans[i].bytes, spans[j].ptr, spans[j].bytes)) {
                return BOBCAT_ERR_OVERLAP;
            }
        }
    }
    return BOBCAT_OK;
}

[[maybe_unused]] static inline bobcat_status_t validate_context(
    const bobcat_context_t *ctx, const KernelTable **out_table = nullptr) noexcept {
    if (ctx == nullptr || !is_aligned_ptr(ctx, alignof(bobcat_context_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (ctx->struct_bytes != sizeof(bobcat_context_t)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (ctx->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if (ctx->reserved[0] != 0u || ctx->reserved[1] != 0u || ctx->reserved[2] != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    if ((ctx->flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (ctx->requested_isa > static_cast<uint32_t>(BOBCAT_ISA_NEON) ||
        ctx->active_isa < static_cast<uint32_t>(BOBCAT_ISA_SCALAR) ||
        ctx->active_isa > static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (ctx->requested_isa != static_cast<uint32_t>(BOBCAT_ISA_AUTO) &&
        ctx->active_isa != ctx->requested_isa) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const KernelTable *tbl = resolve_kernel_table(ctx->active_isa);
    if (tbl == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }
    if (out_table != nullptr) {
        *out_table = tbl;
    }
    return BOBCAT_OK;
}

[[maybe_unused]] static inline bobcat_status_t validate_policy(
    const bobcat_verify_policy_t *p, bool require_positive_channel) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_verify_policy_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->struct_bytes != sizeof(bobcat_verify_policy_t)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if (p->reserved[0] != 0u || p->reserved[1] != 0u || p->reserved[2] != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    if (p->model != BOBCAT_MODEL_SIGN && p->model != BOBCAT_MODEL_REFERENCE) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->tail_mode != BOBCAT_TAIL_ANALYTIC && p->tail_mode != BOBCAT_TAIL_CELL) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->llr_scale_q16 < 1u || p->llr_scale_q16 > 262144u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->fa_bits < 20u || p->fa_bits > 60u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->odds_bits > 30u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->looks < 1u || p->looks > 1048576u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->log_h0_h1_q16 < 0 || p->log_h0_h1_q16 > (32 * 65536)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((p->required_checks & ~kAllCheckBitsMask) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->model == BOBCAT_MODEL_REFERENCE && p->tail_mode != BOBCAT_TAIL_CELL) {
        return BOBCAT_ERR_CALIBRATION;
    }
    if (p->tail_mode == BOBCAT_TAIL_ANALYTIC && p->calibration_id != 0u) {
        return BOBCAT_ERR_CALIBRATION;
    }
    if (p->tail_mode == BOBCAT_TAIL_CELL && p->calibration_id == 0u) {
        return BOBCAT_ERR_CALIBRATION;
    }
    if (p->sigma2_q20 == 0u && p->es_n0_q20 == 0u) {
        if (require_positive_channel || p->tail_mode == BOBCAT_TAIL_CELL) {
            return BOBCAT_ERR_CALIBRATION;
        }
    } else if (p->sigma2_q20 == 0u || p->es_n0_q20 == 0u) {
        return BOBCAT_ERR_CALIBRATION;
    } else {
        const __uint128_t lhs =
            static_cast<__uint128_t>(2u) *
            static_cast<__uint128_t>(p->sigma2_q20) *
            static_cast<__uint128_t>(p->es_n0_q20);
        static constexpr __uint128_t kTwoPow40 = (static_cast<__uint128_t>(1u) << 40u);
        const __uint128_t diff = (lhs >= kTwoPow40) ? (lhs - kTwoPow40) : (kTwoPow40 - lhs);
        const __uint128_t tol =
            static_cast<__uint128_t>(p->sigma2_q20) +
            static_cast<__uint128_t>(p->es_n0_q20) +
            static_cast<__uint128_t>(1u);
        if (diff > tol) {
            return BOBCAT_ERR_CALIBRATION;
        }
    }
    return BOBCAT_OK;
}

[[maybe_unused]] static inline bobcat_status_t validate_workspace_span(
    bobcat_rw_t ws, size_t min_bytes) noexcept {
    if (ws.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(ws.data, ws.bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (!is_aligned_ptr(ws.data, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    if (ws.bytes < min_bytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    return BOBCAT_OK;
}

} // namespace bobcat

#endif // BOBCAT_CORE_PRIVATE_HPP
