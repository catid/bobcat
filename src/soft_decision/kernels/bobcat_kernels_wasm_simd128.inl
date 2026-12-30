/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable TU (wasm_simd128)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#include <wasm_simd128.h>

namespace bobcat {
namespace k_wasm_simd128 {
namespace {

#include "verify/kernels/wasm_simd128.inl"

} // namespace
} // namespace k_wasm_simd128

extern const KernelTable kTableWasmSimd128 = {
    &k_wasm_simd128::normalize_llr_impl,
    &k_wasm_simd128::score_terms_impl,
    &k_wasm_simd128::llr_accumulate_impl,
    &k_wasm_simd128::llr_finalize_i8_impl,
};

} // namespace bobcat
