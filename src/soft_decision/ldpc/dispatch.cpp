/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA Kernel Table Dispatcher for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "ldpc/kernels.hpp"

namespace bobcat::ldpc {

const LdpcKernelTable *resolve_ldpc_kernel_table(uint32_t active_isa) noexcept {
#if defined(BOBCAT_HAS_LDPC_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_LDPC_NEON_SHA3)
        if (sub >= Arm64Subtier::kNeonSha3) {
            return &kLdpcTableNeonSha3;
        }
#endif
#if defined(BOBCAT_HAS_LDPC_NEON_DOTPROD)
        if (sub >= Arm64Subtier::kNeonDotprod) {
            return &kLdpcTableNeonDotprod;
        }
#endif
#if defined(BOBCAT_HAS_LDPC_NEON_PMULL)
        if (sub >= Arm64Subtier::kNeonPmull) {
            return &kLdpcTableNeonPmull;
        }
#endif
        (void)sub;
    }
#endif
    switch (active_isa) {
        case BOBCAT_ISA_SCALAR:
            return &kLdpcTableScalar;
#if defined(BOBCAT_HAS_LDPC_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return &kLdpcTableSsse3;
#endif
#if defined(BOBCAT_HAS_LDPC_AVX2)
        case BOBCAT_ISA_AVX2:
            return &kLdpcTableAvx2;
#endif
#if defined(BOBCAT_HAS_LDPC_AVX2_GFNI)
        case BOBCAT_ISA_AVX2_GFNI:
            return &kLdpcTableAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_LDPC_AVX512)
        case BOBCAT_ISA_AVX512:
            return &kLdpcTableAvx512;
#endif
#if defined(BOBCAT_HAS_LDPC_AVX512_GFNI)
        case BOBCAT_ISA_AVX512_GFNI:
            return &kLdpcTableAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_LDPC_NEON_V80)
        case BOBCAT_ISA_NEON:
            return &kLdpcTableNeonV80;
#endif
#if defined(BOBCAT_HAS_LDPC_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return &kLdpcTableWasmSimd128;
#endif
        default:
            return &kLdpcTableScalar;
    }
}

} // namespace bobcat::ldpc
