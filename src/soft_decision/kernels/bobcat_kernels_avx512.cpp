/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable TU (avx512)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#define BOBCAT_VERIFY_AVX512_NS verify_avx512
#include <immintrin.h>
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl"))), apply_to=function)
#endif
#include "verify/kernels/avx512_common.hpp"

namespace bobcat {
namespace k_avx512 {
namespace {

#include "verify/kernels/avx512.inl"

} // namespace
} // namespace k_avx512

extern const KernelTable kTableAvx512 = {
    &k_avx512::normalize_llr_impl,
    &k_avx512::score_terms_impl,
    &k_avx512::llr_accumulate_impl,
    &k_avx512::llr_finalize_i8_impl,
};

} // namespace bobcat
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_bobcat_kernels_avx512 = int; }
