/*
 * Bobcat (BOBCAT_1.0) — Per-ISA KernelTable TU (ssse3)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#include <tmmintrin.h>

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
