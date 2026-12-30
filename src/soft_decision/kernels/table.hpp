/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Immutable per-ISA KernelTable
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_KERNELS_TABLE_HPP
#define BOBCAT_KERNELS_TABLE_HPP

#include <stddef.h>
#include <stdint.h>
#include "../core/simd_defaults.hpp"

namespace bobcat {

struct KernelTable {
#include "verify/slots.inc"
};

extern const KernelTable kTableScalar;
#if defined(BOBCAT_HAS_KERNEL_SSSE3)
extern const KernelTable kTableSsse3;
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX2)
extern const KernelTable kTableAvx2;
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX2_GFNI)
extern const KernelTable kTableAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX512)
extern const KernelTable kTableAvx512;
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX512_GFNI)
extern const KernelTable kTableAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_KERNEL_NEON_V80)
extern const KernelTable kTableNeonV80;
#endif
#if defined(BOBCAT_HAS_KERNEL_NEON_DOTPROD)
extern const KernelTable kTableNeonDotprod;
#endif
#if defined(BOBCAT_HAS_KERNEL_NEON_SHA3)
extern const KernelTable kTableNeonSha3;
#endif
#if defined(BOBCAT_HAS_KERNEL_WASM_SIMD128)
extern const KernelTable kTableWasmSimd128;
#endif

} // namespace bobcat

#endif // BOBCAT_KERNELS_TABLE_HPP
