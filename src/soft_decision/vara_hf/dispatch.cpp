/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Runtime ISA Kernel Resolver for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "vara_hf/kernels.hpp"

namespace bobcat::vara_hf {

const VaraKernelTable *resolve_vara_kernels(uint32_t active_isa) noexcept {
#if defined(BOBCAT_HAS_VARA_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_VARA_NEON_SHA3)
        if (sub >= Arm64Subtier::kNeonSha3) {
            return &kVaraTableNeonSha3;
        }
#endif
#if defined(BOBCAT_HAS_VARA_NEON_DOTPROD)
        if (sub >= Arm64Subtier::kNeonDotprod) {
            return &kVaraTableNeonDotprod;
        }
#endif
        (void)sub;
    }
#endif
    switch (active_isa) {
        case BOBCAT_ISA_SCALAR:
            return &kVaraTableScalar;
#if defined(BOBCAT_HAS_VARA_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return &kVaraTableSsse3;
#endif
#if defined(BOBCAT_HAS_VARA_AVX2)
        case BOBCAT_ISA_AVX2:
            return &kVaraTableAvx2;
#endif
#if defined(BOBCAT_HAS_VARA_AVX2_GFNI)
        case BOBCAT_ISA_AVX2_GFNI:
            return &kVaraTableAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_VARA_AVX512)
        case BOBCAT_ISA_AVX512:
            return &kVaraTableAvx512;
#endif
#if defined(BOBCAT_HAS_VARA_AVX512_GFNI)
        case BOBCAT_ISA_AVX512_GFNI:
            return &kVaraTableAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_VARA_NEON_V80)
        case BOBCAT_ISA_NEON:
            return &kVaraTableNeonV80;
#endif
#if defined(BOBCAT_HAS_VARA_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return &kVaraTableWasmSimd128;
#endif
        default:
            return &kVaraTableScalar;
    }
}

} // namespace bobcat::vara_hf
