/*
 * Bobcat (BOBCAT_1.0) — Per-ISA KernelTable TU (avx512_gfni)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#define BOBCAT_VERIFY_AVX512_NS verify_avx512_gfni
#include "verify/kernels/avx512_common.hpp"

namespace bobcat {
namespace k_avx512_gfni {
namespace {

#include "verify/kernels/avx512_gfni.inl"

} // namespace
} // namespace k_avx512_gfni

extern const KernelTable kTableAvx512Gfni = {
    &k_avx512_gfni::normalize_llr_impl,
    &k_avx512_gfni::score_terms_impl,
    &k_avx512_gfni::llr_accumulate_impl,
    &k_avx512_gfni::llr_finalize_i8_impl,
};

} // namespace bobcat
