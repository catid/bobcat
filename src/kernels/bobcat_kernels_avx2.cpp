/*
 * Bobcat (BOBCAT_1.0) — Per-ISA KernelTable TU (avx2)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#define BOBCAT_VERIFY_AVX2_NS verify_avx2
#include "verify/kernels/avx2_common.hpp"

namespace bobcat {
namespace k_avx2 {
namespace {

#include "verify/kernels/avx2.inl"

} // namespace
} // namespace k_avx2

extern const KernelTable kTableAvx2 = {
    &k_avx2::normalize_llr_impl,
    &k_avx2::score_terms_impl,
    &k_avx2::llr_accumulate_impl,
    &k_avx2::llr_finalize_i8_impl,
};

} // namespace bobcat
