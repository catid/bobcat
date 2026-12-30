/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — RS1B per-ISA kernel selector bound to ctx->active_isa
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/dispatch.hpp"
#include "rs1b/kernels.hpp"

namespace bobcat::rs1b {

const Rs1bKernelTable *select_rs1b_kernels(uint32_t active_isa) noexcept {
#if defined(BOBCAT_HAS_RS1B_KERNEL_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_RS1B_KERNEL_NEON_SHA3)
        if (sub >= Arm64Subtier::kNeonSha3) {
            return &kRs1bKernelsNeonSha3;
        }
#endif
#if defined(BOBCAT_HAS_RS1B_KERNEL_NEON_PMULL)
        if (sub >= Arm64Subtier::kNeonPmull) {
            return &kRs1bKernelsNeonPmull;
        }
#endif
    }
#endif
    switch (active_isa) {
#if defined(BOBCAT_HAS_RS1B_KERNEL_AVX512_GFNI)
        case BOBCAT_ISA_AVX512_GFNI:
            return &kRs1bKernelsAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_RS1B_KERNEL_AVX512)
        case BOBCAT_ISA_AVX512:
            return &kRs1bKernelsAvx512;
#endif
#if defined(BOBCAT_HAS_RS1B_KERNEL_AVX2_GFNI)
        case BOBCAT_ISA_AVX2_GFNI:
            return &kRs1bKernelsAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_RS1B_KERNEL_AVX2)
        case BOBCAT_ISA_AVX2:
            return &kRs1bKernelsAvx2;
#endif
#if defined(BOBCAT_HAS_RS1B_KERNEL_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return &kRs1bKernelsSsse3;
#endif
#if defined(BOBCAT_HAS_RS1B_KERNEL_NEON_V80)
        case BOBCAT_ISA_NEON:
            return &kRs1bKernelsNeonV80;
#endif
#if defined(BOBCAT_HAS_RS1B_KERNEL_WASM_SIMD128) || defined(BOBCAT_HAS_KERNEL_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return &kRs1bKernelsWasmSimd128;
#endif
        case BOBCAT_ISA_SCALAR:
            return &kRs1bKernelsScalar;
        default:
            return nullptr;
    }
}

} // namespace bobcat::rs1b
