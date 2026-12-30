/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable TU (scalar)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"

namespace bobcat {
namespace k_scalar {
namespace {

#include "verify/kernels/scalar.inl"

} // namespace
} // namespace k_scalar

extern const KernelTable kTableScalar = {
    &k_scalar::normalize_llr_impl,
    &k_scalar::score_terms_impl,
    &k_scalar::llr_accumulate_impl,
    &k_scalar::llr_finalize_i8_impl,
};

} // namespace bobcat
