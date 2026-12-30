/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable TU (neon_v80)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__aarch64__) || defined(_M_ARM64)
#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#include <arm_neon.h>

namespace bobcat {
namespace k_neon_v80 {
namespace {

#include "verify/kernels/neon_v80.inl"

} // namespace
} // namespace k_neon_v80

extern const KernelTable kTableNeonV80 = {
    &k_neon_v80::normalize_llr_impl,
    &k_neon_v80::score_terms_impl,
    &k_neon_v80::llr_accumulate_impl,
    &k_neon_v80::llr_finalize_i8_impl,
};

} // namespace bobcat
#endif
namespace bobcat { using bobcat_tu_anchor_bobcat_kernels_neon_v80 = int; }
