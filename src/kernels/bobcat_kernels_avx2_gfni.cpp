/*
 * Bobcat (BOBCAT_1.0) — Per-ISA KernelTable TU (avx2_gfni)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#define BOBCAT_VERIFY_AVX2_NS verify_avx2_gfni
#include "verify/kernels/avx2_common.hpp"

namespace bobcat {
namespace k_avx2_gfni {
namespace {

#include "verify/kernels/avx2_gfni.inl"

} // namespace
} // namespace k_avx2_gfni

extern const KernelTable kTableAvx2Gfni = {
    &k_avx2_gfni::normalize_llr_impl,
    &k_avx2_gfni::score_terms_impl,
    &k_avx2_gfni::llr_accumulate_impl,
    &k_avx2_gfni::llr_finalize_i8_impl,
};

} // namespace bobcat
