/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable TU (ssse3)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#include <tmmintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif
namespace bobcat {
namespace k_ssse3 {
namespace {

#include "verify/kernels/ssse3.inl"

} // namespace
} // namespace k_ssse3

extern const KernelTable kTableSsse3 = {
    &k_ssse3::normalize_llr_impl,
    &k_ssse3::score_terms_impl,
    &k_ssse3::llr_accumulate_impl,
    &k_ssse3::llr_finalize_i8_impl,
};

} // namespace bobcat
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_bobcat_kernels_ssse3 = int; }
