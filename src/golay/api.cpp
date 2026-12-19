/*
 * Bobcat (BOBCAT_1.0) — Public C99 functions 18–21 (bobcat_golay_short)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "core/arena.hpp"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/private.hpp"
#include "golay/internal.hpp"
#include "verify/internal.hpp"

namespace bobcat::golay {
namespace {

static bobcat_status_t validate_params_header_and_profile(
    const bobcat_golay_short_params_t *p,
    ProfileGeometry *out_geom) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_golay_short_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(p, sizeof(*p))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (p->struct_bytes != sizeof(*p)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if (p->reserved[0] != 0u || p->reserved[1] != 0u || p->reserved[2] != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    if (!get_profile_geometry(p->profile, out_geom)) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    const bool allow_chase =
        (p->profile == BOBCAT_SHORT_POCSAG31) || (p->profile == BOBCAT_SHORT_POCSAG32);
    if (p->algorithm != BOBCAT_SHORT_ML &&
        !(allow_chase && p->algorithm == BOBCAT_SHORT_CHASE)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->profile == BOBCAT_SHORT_BT_HEC) {
        if (p->uap > 0xFFu) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else if (p->profile == BOBCAT_SHORT_TC63) {
        if (p->uap > BOBCAT_TC63_IGNORE_FILLER) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (p->uap != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }
    return BOBCAT_OK;
}

} // namespace
} // namespace bobcat::golay

namespace bobcat::golay {

bobcat_status_t golay_short_workspace_bytes_entry(
    const bobcat_golay_short_params_t *p, size_t *bytes) noexcept {
    if (bytes == nullptr || !bobcat::is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(bytes, sizeof(*bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    bobcat::golay::ProfileGeometry geom{};
    bobcat_status_t st = bobcat::golay::validate_params_header_and_profile(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat::SpanRef spans[2] = {
        { p, sizeof(*p), false },
        { bytes, sizeof(*bytes), true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = bobcat::golay::kGolayShortWorkspaceBytes;
    return BOBCAT_OK;
}

bobcat_status_t golay_short_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.data == nullptr || codeword.data == nullptr || workspace.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat::golay::ProfileGeometry geom{};
    st = bobcat::golay::validate_params_header_and_profile(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat::SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { codeword.data, codeword.bytes, true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.bytes != geom.data_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (codeword.bytes < geom.obs_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = bobcat::validate_workspace_span(workspace, bobcat::golay::kGolayShortWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    const uint8_t *in_ptr = static_cast<const uint8_t *>(data.data);
    if (bobcat::has_dirty_low_pad(in_ptr, geom.data_bits)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    bobcat::ArenaCursor arena{};
    if (!bobcat::ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *staged_cw = arena.alloc_array<uint8_t>(8u);
    if (staged_cw == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    __builtin_memset(staged_cw, 0, 8u);

    st = bobcat::golay::short_encode_profile(*p, in_ptr, staged_cw);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat::commit_bytes_exact(codeword, staged_cw, geom.obs_bytes);
    return BOBCAT_OK;
}

bobcat_status_t golay_short_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    bobcat_ro_t received,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_result_t *report) noexcept {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (received.data == nullptr || workspace.data == nullptr || data.data == nullptr ||
        report == nullptr || !bobcat::is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat::golay::ProfileGeometry geom{};
    st = bobcat::golay::validate_params_header_and_profile(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { received.data, received.bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (received.bytes != geom.obs_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (data.bytes < geom.data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = bobcat::validate_workspace_span(workspace, bobcat::golay::kGolayShortWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    const uint8_t *rx_ptr = static_cast<const uint8_t *>(received.data);
    if (bobcat::has_dirty_low_pad(rx_ptr, geom.obs_bits)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    bobcat::ArenaCursor arena{};
    if (!bobcat::ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *staged_data = arena.alloc_array<uint8_t>(8u);
    if (staged_data == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    __builtin_memset(staged_data, 0, 8u);

    uint32_t corrected = 0u;
    st = bobcat::golay::short_decode_hard_profile(*p, rx_ptr, arena, staged_data, &corrected);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat_result_t staged_rep{};
    staged_rep.verify.log_post_ratio = BOBCAT_LOG_ZERO;
    staged_rep.verify.accepted = 0u;
    staged_rep.verify.candidate_count = 0u;
    staged_rep.verify.pfa_bound_log2 = 0;
    staged_rep.verify.flags = 0u;
    staged_rep.verify.winner = BOBCAT_NO_INDEX;
    staged_rep.verify.residual_rank = 0u;
    staged_rep.best_metric = static_cast<int64_t>(corrected) * int64_t{256};
    staged_rep.second_metric = INT64_MAX;
    staged_rep.kind = (corrected == 0u) ? BOBCAT_ORIGINAL_VALID : BOBCAT_ALGEBRAIC_CORRECTED;
    staged_rep.corrected = corrected;
    staged_rep.iterations = 0u;
    staged_rep.trials = 1u;

    bobcat::commit_bytes_exact(data, staged_data, geom.data_bytes);
    *report = staged_rep;
    return BOBCAT_OK;
}

bobcat_status_t golay_short_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_result_t *report) noexcept {
    const bobcat::KernelTable *tbl = nullptr;
    bobcat_status_t st = bobcat::validate_context(ctx, &tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat::golay::GolayKernelTable *gk = bobcat::golay::select_golay_kernels(ctx->active_isa);
    if (gk == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }
    if (rx == nullptr || !bobcat::is_aligned_ptr(rx, alignof(bobcat_rx_t)) ||
        workspace.data == nullptr || data.data == nullptr ||
        report == nullptr || !bobcat::is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(rx, sizeof(*rx))) {
        return BOBCAT_ERR_OVERFLOW;
    }

    bobcat::golay::ProfileGeometry geom{};
    st = bobcat::golay::validate_params_header_and_profile(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }

    st = bobcat::validate_policy(rx->policy, /*require_positive_channel=*/false);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx->data.reserved != 0u || rx->reference.reserved != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }

    if (rx->data.data == nullptr || rx->data.count != geom.obs_bits ||
        (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->data.width == 16u && !bobcat::is_aligned_ptr(rx->data.data, alignof(int16_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if (rx->reference.count > 256u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (rx->reference.data == nullptr ||
            (rx->reference.width != 8u && rx->reference.width != 16u)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (rx->reference.width == 16u &&
            !bobcat::is_aligned_ptr(rx->reference.data, alignof(int16_t))) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    const size_t rx_data_bytes = rx->data.count * ((rx->data.width == 8u) ? 1u : 2u);
    const size_t rx_ref_bytes = rx->reference.count * ((rx->reference.width == 8u) ? 1u : 2u);

    const bobcat::SpanRef spans[9] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 9u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.bytes < geom.data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = bobcat::validate_workspace_span(workspace, bobcat::golay::kGolayShortWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat::ArenaCursor arena{};
    if (!bobcat::ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }

    int16_t *llr_data_q8 = arena.alloc_array<int16_t>(64u);
    int16_t *llr_ref_q8 = arena.alloc_array<int16_t>(256u);
    uint8_t *staged_payload = arena.alloc_array<uint8_t>(8u);
    bobcat_candidate_t *cand_list = arena.alloc_array<bobcat_candidate_t>(64u);
    bobcat::golay::SoftProposalOutput *prop =
        arena.alloc_array<bobcat::golay::SoftProposalOutput>(1u);
    uint8_t *verify_ws = arena.alloc_array<uint8_t>(4352u);
    if (llr_data_q8 == nullptr || llr_ref_q8 == nullptr || staged_payload == nullptr ||
        cand_list == nullptr || prop == nullptr || verify_ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    st = bobcat::verify::ingest_llr_span_q8(
        *tbl, rx->data, rx->policy->llr_scale_q16, llr_data_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    if (rx->reference.count > 0u) {
        st = bobcat::verify::ingest_llr_span_q8(
            *tbl, rx->reference, rx->policy->llr_scale_q16, llr_ref_q8, &clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
        uint8_t zero_ref[32]{};
        int64_t ref_hi = 0;
        int64_t ref_dis = 0;
        bobcat::verify::score_template_q8(
            *tbl, llr_ref_q8, zero_ref, rx->reference.count, 0u, &ref_lo, &ref_hi, &ref_dis);
    }

    const bool ignore_tc63_filler =
        (p->profile == BOBCAT_SHORT_TC63) && (p->uap == BOBCAT_TC63_IGNORE_FILLER);
    const uint32_t eff_obs_bits = ignore_tc63_filler ? 63u : geom.obs_bits;
    if (ignore_tc63_filler) {
        llr_data_q8[63] = 0;
    }

    bool saw_erasure = false;
    for (uint32_t i = 0u; i < eff_obs_bits; ++i) {
        if (llr_data_q8[i] == 0) {
            saw_erasure = true;
            break;
        }
    }

    int64_t z_lo = 0;
    int64_t z_hi = 0;
    int64_t z_dis = 0;
    bobcat::verify::score_template_q8(
        *tbl, llr_data_q8, nullptr, eff_obs_bits, 0u, &z_lo, &z_hi, &z_dis);
    const int64_t common_lo = z_lo + z_dis * int64_t{256};
    const int64_t common_hi = z_hi + z_dis * int64_t{256};

    uint32_t cand_checked = geom.mandatory_checks;
    uint32_t cand_failed = 0u;
    if (p->profile == BOBCAT_SHORT_POCSAG31 || p->profile == BOBCAT_SHORT_POCSAG32) {
        if (rx->reference.count < 32u) {
            cand_failed |= BOBCAT_CHECK_SYNC;
        } else {
            uint32_t neg_sync = 0u;
            for (uint32_t i = 0u; i < 32u; ++i) {
                if (llr_ref_q8[i] < 0) {
                    ++neg_sync;
                }
            }
            if (neg_sync > 2u) {
                cand_failed |= BOBCAT_CHECK_SYNC;
            }
        }
    } else if (rx->reference.count > 0u && ref_lo >= 0) {
        cand_checked |= BOBCAT_CHECK_SYNC;
    }

    __builtin_memset(prop, 0, sizeof(*prop));
    st = bobcat::golay::short_propose_soft_profile(
        *gk, *p, *rx->policy, geom, llr_data_q8, common_lo, common_hi,
        cand_checked, cand_failed, arena, cand_list, prop);
    if (st != BOBCAT_OK) {
        return st;
    }

    __builtin_memcpy(staged_payload, prop->best_data_msb, geom.data_bytes);

    // Immutable re-encode check of exact staged_payload bytes before VTC issue
    uint8_t re_wire[8]{};
    if (bobcat::golay::short_encode_profile(*p, staged_payload, re_wire) != BOBCAT_OK ||
        __builtin_memcmp(re_wire, prop->best_wire_msb, geom.obs_bytes) != 0) {
        return BOBCAT_ERR_INTERNAL;
    }

    bobcat_verify_policy_t pol_eff = *rx->policy;
    pol_eff.required_checks |= geom.mandatory_checks;

    bobcat_evidence_t ev{};
    ev.struct_bytes = static_cast<uint32_t>(sizeof(ev));
    ev.abi_version = BOBCAT_ABI_VERSION;
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (saw_erasure ? static_cast<uint32_t>(BOBCAT_V_ERASURE) : 0u);
    ev.reserved = 0u;
    ev.omitted_hi = prop->omitted_hi_q16;
    ev.reference_lo = ref_lo;

    bobcat_verify_result_t vr{};
    st = bobcat::verify::evaluate_candidates(
        *tbl, pol_eff, ev, cand_list, prop->cand_count, { verify_ws, 4352u }, &vr,
        bobcat::verify::with_rx_widths(bobcat::verify::make_golay_short_cell_tag(*p), *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    if (vr.winner != 0u) {
        return BOBCAT_ERR_INTERNAL;
    }

    bobcat::VerifiedTicket ticket{};
    if (!bobcat::VerifiedTicket::issue(
            &ticket, staged_payload, geom.data_bytes, p->profile, 1u, vr)) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    bobcat_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = prop->best_disagree_q8;
    staged_rep.second_metric = prop->second_disagree_q8;
    staged_rep.kind = (p->algorithm == BOBCAT_SHORT_ML)
        ? BOBCAT_SOFT_ML_CONFIRMED
        : BOBCAT_SOFT_LIST_CONFIRMED;
    staged_rep.corrected = prop->corrected_bits;
    staged_rep.iterations = prop->iterations;
    staged_rep.trials = prop->trials;

    return ticket.commit_soft(
        data, staged_payload, geom.data_bytes, p->profile, 1u, staged_rep, report);
}

} // namespace bobcat::golay
