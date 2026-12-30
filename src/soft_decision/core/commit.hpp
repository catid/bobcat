/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Single-use Verify-Then-Commit (VTC) barrier
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_COMMIT_HPP
#define BOBCAT_CORE_COMMIT_HPP

#include "bobcat/soft_decision.h"

namespace bobcat {

class VerifiedTicket {
public:
    static bool issue(
        VerifiedTicket *out_ticket,
        const void *staged_bytes,
        size_t exact_bytes,
        uint32_t profile_tag,
        uint32_t generation,
        const bobcat_verify_result_t &vr) noexcept;

    bobcat_status_t validate_soft(
        bobcat_rw_t dst_payload,
        const void *expected_staged_bytes,
        size_t exact_bytes,
        uint32_t expected_profile_tag,
        uint32_t expected_generation,
        const bobcat_soft_result_t &staged_report,
        const bobcat_soft_result_t *dst_report) const noexcept;

    bobcat_status_t commit_soft(
        bobcat_rw_t dst_payload,
        const void *expected_staged_bytes,
        size_t exact_bytes,
        uint32_t expected_profile_tag,
        uint32_t expected_generation,
        const bobcat_soft_result_t &staged_report,
        bobcat_soft_result_t *dst_report) noexcept;

private:
    const void *staged_ptr_ = nullptr;
    size_t staged_bytes_ = 0u;
    uint32_t winner_ = BOBCAT_NO_INDEX;
    uint32_t profile_tag_ = 0u;
    uint32_t generation_ = 0u;
    bool issued_ = false;
    bool consumed_ = false;
};

void commit_bytes_exact(bobcat_rw_t dst, const void *staged_src, size_t exact_bytes) noexcept;

} // namespace bobcat

#endif // BOBCAT_CORE_COMMIT_HPP
