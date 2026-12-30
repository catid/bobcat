/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Verify-Then-Commit implementation
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/commit.hpp"

#include <string.h>

namespace bobcat {

static constexpr uint32_t kMandatoryAcceptFlags =
    BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
    BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND;

bool VerifiedTicket::issue(
    VerifiedTicket *out_ticket,
    const void *staged_bytes,
    size_t exact_bytes,
    uint32_t profile_tag,
    uint32_t generation,
    const bobcat_verify_result_t &vr) noexcept {
    if (out_ticket == nullptr) {
        return false;
    }
    *out_ticket = VerifiedTicket{};
    if (vr.accepted != 1u ||
        vr.winner == BOBCAT_NO_INDEX ||
        vr.winner >= vr.candidate_count ||
        (vr.flags & BOBCAT_V_TIE) != 0u ||
        (vr.flags & kMandatoryAcceptFlags) != kMandatoryAcceptFlags ||
        vr.log_post_ratio == BOBCAT_LOG_ZERO ||
        (exact_bytes > 0u && staged_bytes == nullptr)) {
        return false;
    }
    out_ticket->staged_ptr_ = staged_bytes;
    out_ticket->staged_bytes_ = exact_bytes;
    out_ticket->winner_ = vr.winner;
    out_ticket->profile_tag_ = profile_tag;
    out_ticket->generation_ = generation;
    out_ticket->issued_ = true;
    out_ticket->consumed_ = false;
    return true;
}

bobcat_status_t VerifiedTicket::validate_soft(
    bobcat_rw_t dst_payload,
    const void *expected_staged_bytes,
    size_t exact_bytes,
    uint32_t expected_profile_tag,
    uint32_t expected_generation,
    const bobcat_soft_result_t &staged_report,
    const bobcat_soft_result_t *dst_report) const noexcept {
    if (!issued_ || consumed_ ||
        dst_report == nullptr ||
        (exact_bytes > 0u && (dst_payload.data == nullptr || dst_payload.bytes < exact_bytes)) ||
        staged_ptr_ != expected_staged_bytes ||
        staged_bytes_ != exact_bytes ||
        profile_tag_ != expected_profile_tag ||
        generation_ != expected_generation ||
        staged_report.verify.accepted != 1u ||
        staged_report.verify.winner != winner_ ||
        (staged_report.verify.flags & BOBCAT_V_TIE) != 0u ||
        (staged_report.verify.flags & kMandatoryAcceptFlags) != kMandatoryAcceptFlags) {
        return BOBCAT_ERR_INTERNAL;
    }
    return BOBCAT_OK;
}

bobcat_status_t VerifiedTicket::commit_soft(
    bobcat_rw_t dst_payload,
    const void *expected_staged_bytes,
    size_t exact_bytes,
    uint32_t expected_profile_tag,
    uint32_t expected_generation,
    const bobcat_soft_result_t &staged_report,
    bobcat_soft_result_t *dst_report) noexcept {
    const bobcat_status_t vst = validate_soft(
        dst_payload, expected_staged_bytes, exact_bytes,
        expected_profile_tag, expected_generation, staged_report, dst_report);
    if (vst != BOBCAT_OK) {
        return vst;
    }
    consumed_ = true;
    if (exact_bytes > 0u) {
        memcpy(dst_payload.data, staged_ptr_, exact_bytes);
    }
    *dst_report = staged_report;
    return BOBCAT_OK;
}

void commit_bytes_exact(bobcat_rw_t dst, const void *staged_src, size_t exact_bytes) noexcept {
    if (exact_bytes > 0u) {
        memcpy(dst.data, staged_src, exact_bytes);
    }
}

} // namespace bobcat
