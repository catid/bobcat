/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared API validation, overlap checks & scratch diagnostics
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_PRIVATE_HPP
#define BOBCAT_CORE_PRIVATE_HPP

#include "bobcat/soft_decision.h"
#include "core/checked.hpp"
#include "core/dispatch.hpp"

#include <string.h>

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

[[maybe_unused]] static inline bool checked_llr_span_bytes(
    bobcat_llr_t span, size_t *out_bytes) noexcept {
    const size_t elem = (span.width == 16u) ? 2u : 1u;
    if (!checked_mul_size(span.count, elem, out_bytes)) {
        return false;
    }
    return span.data == nullptr || span_address_valid(span.data, *out_bytes);
}

[[maybe_unused]] static inline bobcat_status_t check_rx_data_ref_disjoint(
    const bobcat_rx_t &rx) noexcept {
    if (rx.data.data == nullptr || rx.data.count == 0u ||
        rx.reference.data == nullptr || rx.reference.count == 0u) {
        return BOBCAT_OK;
    }
    size_t data_bytes = 0u;
    size_t ref_bytes = 0u;
    if (!checked_llr_span_bytes(rx.data, &data_bytes) ||
        !checked_llr_span_bytes(rx.reference, &ref_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (ranges_overlap(rx.data.data, data_bytes, rx.reference.data, ref_bytes)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    return BOBCAT_OK;
}

[[maybe_unused]] static inline bobcat_status_t validate_context(
    const bobcat_context_t *ctx, const KernelTable **out_table = nullptr) noexcept {
    if (ctx == nullptr || !is_aligned_ptr(ctx, alignof(bobcat_context_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (ctx->abi_cookie != BOBCAT_SD_ABI_VERSION) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((ctx->flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (ctx->requested_isa > static_cast<uint32_t>(BOBCAT_ISA_WASM_SIMD128) ||
        ctx->active_isa < static_cast<uint32_t>(BOBCAT_ISA_SCALAR) ||
        ctx->active_isa > static_cast<uint32_t>(BOBCAT_ISA_WASM_SIMD128)) {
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

[[maybe_unused]] static inline bobcat_status_t validate_channel_model(
    const bobcat_channel_model_t *ch) noexcept {
    if (ch == nullptr || !is_aligned_ptr(ch, alignof(bobcat_channel_model_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(ch, sizeof(*ch))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (ch->sigma2_q20 == 0u) {
        return BOBCAT_ERR_CALIBRATION;
    }
    return BOBCAT_OK;
}

[[maybe_unused]] static inline bobcat_status_t validate_policy(
    const bobcat_verify_policy_t *p) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_verify_policy_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(p, sizeof(*p))) {
        return BOBCAT_ERR_OVERFLOW;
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
    if (p->tail_mode == BOBCAT_TAIL_CELL &&
        (p->calibration_id == 0u || p->es_n0_q20 == 0u)) {
        return BOBCAT_ERR_CALIBRATION;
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

/* Disposable workspace diagnostic staging (written immediately before error/reject
 * return so live scratch is finished and caller buffers remain 100% untouched). */
static constexpr uint64_t kWsSoftDiagMagic = 0x4243534F46544447ULL; // "BCSOFTDG"
static constexpr uint64_t kWsHardDiagMagic = 0x4243484152444447ULL; // "BCHARDDG"

struct WsSoftDiagBlock {
    uint64_t magic;
    bobcat_soft_result_t result;
};

struct WsHardDiagHeader {
    uint64_t magic;
    uint64_t count;
};

[[maybe_unused]] static inline void clear_workspace_diag(bobcat_rw_t ws) noexcept {
    if (ws.data != nullptr && ws.bytes >= sizeof(uint64_t)) {
        const uint64_t z = 0ULL;
        memcpy(ws.data, &z, sizeof(z));
    }
}

[[maybe_unused]] static inline void stage_workspace_soft_diag(
    bobcat_rw_t ws, const bobcat_soft_result_t &diag) noexcept {
    if (ws.data != nullptr && ws.bytes >= sizeof(WsSoftDiagBlock)) {
        WsSoftDiagBlock blk{};
        blk.magic = kWsSoftDiagMagic;
        blk.result = diag;
        memcpy(ws.data, &blk, sizeof(blk));
    }
}

[[maybe_unused]] static inline void stage_workspace_hard_diag(
    bobcat_rw_t ws, const bobcat_hard_result_t *records, size_t count) noexcept {
    if (ws.data == nullptr || records == nullptr || count == 0u) {
        return;
    }
    size_t rec_bytes = 0u;
    size_t total = 0u;
    if (!checked_mul_size(count, sizeof(bobcat_hard_result_t), &rec_bytes) ||
        !checked_add_size(sizeof(WsHardDiagHeader), rec_bytes, &total) ||
        ws.bytes < total) {
        return;
    }
    WsHardDiagHeader hdr{ kWsHardDiagMagic, static_cast<uint64_t>(count) };
    uint8_t *dst = static_cast<uint8_t *>(ws.data);
    if (ranges_overlap(dst, total, records, rec_bytes)) {
        memmove(dst + sizeof(hdr), records, rec_bytes);
    } else {
        memcpy(dst + sizeof(hdr), records, rec_bytes);
    }
    memcpy(dst, &hdr, sizeof(hdr));
}

} // namespace bobcat

#endif // BOBCAT_CORE_PRIVATE_HPP
