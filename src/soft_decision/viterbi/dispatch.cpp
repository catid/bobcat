/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA dispatch resolver for Viterbi, WAVA & MLSE
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "viterbi/kernels.hpp"

namespace bobcat::viterbi {

const ViterbiKernelTable *resolve_viterbi_kernels(uint32_t active_isa) noexcept {
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_SHA3)
        if (sub >= Arm64Subtier::kNeonSha3) {
            return &kViterbiNeonSha3;
        }
#endif
        (void)sub;
    }
#endif
    switch (active_isa) {
        case static_cast<uint32_t>(BOBCAT_ISA_SCALAR):
            return &kViterbiScalar;
#if defined(BOBCAT_HAS_VITERBI_KERNEL_SSSE3)
        case static_cast<uint32_t>(BOBCAT_ISA_SSSE3):
            return &kViterbiSsse3;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX2)
        case static_cast<uint32_t>(BOBCAT_ISA_AVX2):
            return &kViterbiAvx2;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX2_GFNI)
        case static_cast<uint32_t>(BOBCAT_ISA_AVX2_GFNI):
            return &kViterbiAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX512)
        case static_cast<uint32_t>(BOBCAT_ISA_AVX512):
            return &kViterbiAvx512;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX512_GFNI)
        case static_cast<uint32_t>(BOBCAT_ISA_AVX512_GFNI):
            return &kViterbiAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_V80)
        case static_cast<uint32_t>(BOBCAT_ISA_NEON):
            return &kViterbiNeonV80;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_WASM_SIMD128)
        case static_cast<uint32_t>(BOBCAT_ISA_WASM_SIMD128):
            return &kViterbiWasmSimd128;
#endif
        default:
            return nullptr;
    }
}

} // namespace bobcat::viterbi
