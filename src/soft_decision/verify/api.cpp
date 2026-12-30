/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions (Policy, Quantize, LLR Stack, Verify)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/checked.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

#include <string.h>

extern "C" {

bobcat_status_t bobcat_verify_policy_init(bobcat_verify_policy_t *out) {
    if (out == nullptr || !bobcat::is_aligned_ptr(out, alignof(bobcat_verify_policy_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(out, sizeof(*out))) {
        return BOBCAT_ERR_OVERFLOW;
    }

    bobcat_verify_policy_t staged{};
    staged.model = BOBCAT_MODEL_SIGN;
    staged.tail_mode = BOBCAT_TAIL_ANALYTIC;
    staged.llr_scale_q16 = 65536u;
    staged.es_n0_q20 = 0u;
    staged.fa_bits = 20u;
    staged.odds_bits = 0u;
    staged.looks = 1u;
    staged.required_checks = BOBCAT_CHECK_REENCODE;
    staged.calibration_id = 0u;
    staged.log_h0_h1_q16 = 0;

    memcpy(out, &staged, sizeof(bobcat_verify_policy_t));
    return BOBCAT_OK;
}

bobcat_status_t bobcat_quantize(
    const bobcat_context_t *ctx,
    const bobcat_channel_model_t *channel,
    bobcat_ro_t samples_q12,
    uint32_t width,
    bobcat_rw_t llrs) {
    const bobcat::KernelTable *tbl = nullptr;
    bobcat_status_t st = bobcat::validate_context(ctx, &tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = bobcat::validate_channel_model(channel);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (width != 8u && width != 16u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (samples_q12.data == nullptr || samples_q12.bytes == 0u ||
        (samples_q12.bytes & 1u) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t count = samples_q12.bytes >> 1u;
    if (count > BOBCAT_MAX_OBSERVATIONS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (llrs.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t elem_bytes = (width == 8u) ? 1u : 2u;
    const size_t req_out_bytes = count * elem_bytes;
    const bobcat::SpanRef spans[4] = {
        { ctx, sizeof(*ctx), false },
        { channel, sizeof(*channel), false },
        { samples_q12.data, samples_q12.bytes, false },
        { llrs.data, llrs.bytes, true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 4u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (llrs.bytes < req_out_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    const uint32_t op_mode = (width == 8u) ? 2u : 3u;
    uint32_t unused_clamped = 0u;
    const bool in_aligned = bobcat::is_aligned_ptr(samples_q12.data, alignof(int16_t));
    const bool out_aligned = (width == 8u) || bobcat::is_aligned_ptr(llrs.data, alignof(int16_t));
    if (BOBCAT_LIKELY(in_aligned && out_aligned)) {
        tbl->normalize_llr(
            samples_q12.data, count, op_mode, channel->sigma2_q20, llrs.data, &unused_clamped);
    } else {
        alignas(64) int16_t in_strip[256];
        alignas(64) int16_t out_strip[256];
        const uint8_t *src = static_cast<const uint8_t *>(samples_q12.data);
        uint8_t *dst = static_cast<uint8_t *>(llrs.data);
        for (size_t off = 0u; off < count; off += 256u) {
            const size_t cur = ((count - off) < 256u) ? (count - off) : 256u;
            memcpy(in_strip, src + off * 2u, cur * 2u);
            tbl->normalize_llr(
                in_strip, cur, op_mode, channel->sigma2_q20, out_strip, &unused_clamped);
            memcpy(dst + off * elem_bytes, out_strip, cur * elem_bytes);
        }
    }
    return BOBCAT_OK;
}

bobcat_status_t bobcat_verify_workspace_bytes(size_t count, size_t *bytes) {
    if (bytes == nullptr || !bobcat::is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (count < 1u || count > BOBCAT_MAX_CANDIDATES) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    size_t prod = 0u;
    size_t raw = 0u;
    size_t aligned = 0u;
    if (!bobcat::checked_mul_size(count, static_cast<size_t>(64u), &prod) ||
        !bobcat::checked_add_size(static_cast<size_t>(256u), prod, &raw) ||
        !bobcat::round_up_64(raw, &aligned)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    *bytes = aligned;
    return BOBCAT_OK;
}

bobcat_status_t bobcat_verify(
    const bobcat_context_t *ctx,
    const bobcat_verify_policy_t *policy,
    const bobcat_evidence_t *evidence,
    const bobcat_candidate_t *list,
    size_t count,
    bobcat_rw_t workspace,
    bobcat_verify_result_t *out) {
    if (evidence == nullptr || list == nullptr || out == nullptr ||
        !bobcat::is_aligned_ptr(evidence, alignof(bobcat_evidence_t)) ||
        !bobcat::is_aligned_ptr(list, alignof(bobcat_candidate_t)) ||
        !bobcat::is_aligned_ptr(out, alignof(bobcat_verify_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const bobcat::KernelTable *tbl = nullptr;
    bobcat_status_t st = bobcat::validate_context(ctx, &tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = bobcat::validate_policy(policy);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (count < 1u || count > BOBCAT_MAX_CANDIDATES) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    size_t list_bytes = 0u;
    if (!bobcat::checked_mul_size(count, sizeof(bobcat_candidate_t), &list_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    size_t req_ws = 0u;
    st = bobcat_verify_workspace_bytes(count, &req_ws);
    if (st != BOBCAT_OK) {
        return st;
    }

    const bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false },
        { policy, sizeof(*policy), false },
        { evidence, sizeof(*evidence), false },
        { list, list_bytes, false },
        { workspace.data, workspace.bytes, true },
        { out, sizeof(*out), true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = bobcat::validate_workspace_span(workspace, req_ws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat::clear_workspace_diag(workspace);

    if (policy->tail_mode == BOBCAT_TAIL_CELL) {
        return BOBCAT_ERR_CALIBRATION;
    }

    bobcat_verify_result_t staged{};
    st = bobcat::verify::evaluate_candidates(
        *tbl, *policy, *evidence, list, count, workspace, &staged,
        bobcat::verify::kVerifyStandaloneCellTag, 0u);
    if (st != BOBCAT_OK) {
        return st;
    }

    *out = staged;
    return BOBCAT_OK;
}

bobcat_status_t bobcat_llr_accumulate(
    const bobcat_context_t *ctx,
    int16_t *accum,
    const int8_t *frame_llr,
    const uint8_t *glare_erasure_mask,
    size_t len,
    uint16_t confidence_weight) {
    const bobcat::KernelTable *tbl = nullptr;
    bobcat_status_t st = bobcat::validate_context(ctx, &tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (accum == nullptr || frame_llr == nullptr || len == 0u ||
        len > BOBCAT_MAX_OBSERVATIONS ||
        !bobcat::is_aligned_ptr(accum, alignof(int16_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    size_t accum_bytes = 0u;
    if (!bobcat::checked_mul_size(len, sizeof(int16_t), &accum_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const bobcat::SpanRef spans[4] = {
        { ctx, sizeof(*ctx), false },
        { accum, accum_bytes, true },
        { frame_llr, len, false },
        { glare_erasure_mask, (glare_erasure_mask != nullptr) ? len : 0u, false },
    };
    st = bobcat::check_no_writable_overlaps(spans, 4u);
    if (st != BOBCAT_OK) {
        return st;
    }
    tbl->llr_accumulate(accum, frame_llr, glare_erasure_mask, len, confidence_weight);
    return BOBCAT_OK;
}

bobcat_status_t bobcat_llr_finalize_i8(
    const bobcat_context_t *ctx,
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) {
    const bobcat::KernelTable *tbl = nullptr;
    bobcat_status_t st = bobcat::validate_context(ctx, &tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (accum == nullptr || out_llr == nullptr || len == 0u ||
        len > BOBCAT_MAX_OBSERVATIONS ||
        !bobcat::is_aligned_ptr(accum, alignof(int16_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    size_t accum_bytes = 0u;
    if (!bobcat::checked_mul_size(len, sizeof(int16_t), &accum_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const bobcat::SpanRef spans[3] = {
        { ctx, sizeof(*ctx), false },
        { accum, accum_bytes, false },
        { out_llr, len, true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 3u);
    if (st != BOBCAT_OK) {
        return st;
    }
    tbl->llr_finalize_i8(accum, out_llr, len);
    return BOBCAT_OK;
}

} // extern "C"
