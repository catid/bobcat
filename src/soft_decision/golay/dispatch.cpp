/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA Golay & short-code kernel selector bound to ctx->active_isa
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/dispatch.hpp"
#include "golay/kernels.hpp"

namespace bobcat::golay {

const GolayKernelTable *select_golay_kernels(uint32_t active_isa) noexcept {
#if defined(BOBCAT_HAS_GOLAY_KERNEL_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_GOLAY_KERNEL_NEON_SHA3)
        if (sub >= Arm64Subtier::kNeonSha3) {
            return &kGolayKernelsNeonSha3;
        }
#endif
#if defined(BOBCAT_HAS_GOLAY_KERNEL_NEON_PMULL)
        if (sub >= Arm64Subtier::kNeonPmull) {
            return &kGolayKernelsNeonPmull;
        }
#endif
    }
#endif
    switch (active_isa) {
#if defined(BOBCAT_HAS_GOLAY_KERNEL_AVX512_GFNI)
        case BOBCAT_ISA_AVX512_GFNI:
            return &kGolayKernelsAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_GOLAY_KERNEL_AVX512)
        case BOBCAT_ISA_AVX512:
            return &kGolayKernelsAvx512;
#endif
#if defined(BOBCAT_HAS_GOLAY_KERNEL_AVX2_GFNI)
        case BOBCAT_ISA_AVX2_GFNI:
            return &kGolayKernelsAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_GOLAY_KERNEL_AVX2)
        case BOBCAT_ISA_AVX2:
            return &kGolayKernelsAvx2;
#endif
#if defined(BOBCAT_HAS_GOLAY_KERNEL_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return &kGolayKernelsSsse3;
#endif
#if defined(BOBCAT_HAS_GOLAY_KERNEL_NEON_V80)
        case BOBCAT_ISA_NEON:
            return &kGolayKernelsNeonV80;
#endif
#if defined(BOBCAT_HAS_GOLAY_KERNEL_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return &kGolayKernelsWasmSimd128;
#endif
        case BOBCAT_ISA_SCALAR:
            return &kGolayKernelsScalar;
        default:
            return nullptr;
    }
}

} // namespace bobcat::golay
