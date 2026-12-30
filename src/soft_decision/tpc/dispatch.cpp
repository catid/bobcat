/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Runtime ISA Kernel Resolver for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "tpc/kernels.hpp"

namespace bobcat::tpc {

const TpcKernelTable *resolve_tpc_kernels(uint32_t active_isa) noexcept {
#if defined(BOBCAT_HAS_TPC_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_TPC_NEON_SHA3)
        if (sub >= Arm64Subtier::kNeonSha3) {
            return &kTpcTableNeonSha3;
        }
#endif
#if defined(BOBCAT_HAS_TPC_NEON_PMULL)
        if (sub >= Arm64Subtier::kNeonPmull) {
            return &kTpcTableNeonPmull;
        }
#endif
        (void)sub;
    }
#endif
    switch (active_isa) {
        case BOBCAT_ISA_SCALAR:
            return &kTpcTableScalar;
#if defined(BOBCAT_HAS_TPC_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return &kTpcTableSsse3;
#endif
#if defined(BOBCAT_HAS_TPC_AVX2)
        case BOBCAT_ISA_AVX2:
            return &kTpcTableAvx2;
#endif
#if defined(BOBCAT_HAS_TPC_AVX2_GFNI)
        case BOBCAT_ISA_AVX2_GFNI:
            return &kTpcTableAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_TPC_AVX512)
        case BOBCAT_ISA_AVX512:
            return &kTpcTableAvx512;
#endif
#if defined(BOBCAT_HAS_TPC_AVX512_GFNI)
        case BOBCAT_ISA_AVX512_GFNI:
            return &kTpcTableAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_TPC_NEON_V80)
        case BOBCAT_ISA_NEON:
            return &kTpcTableNeonV80;
#endif
#if defined(BOBCAT_HAS_TPC_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return &kTpcTableWasmSimd128;
#endif
        default:
            return &kTpcTableScalar;
    }
}

void dispatch_tpc_rank_excess6(
    uint32_t active_isa,
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept {
    switch (active_isa) {
        case BOBCAT_ISA_SCALAR:
            tpc_rank_excess6_scalar(n_dim, llr_q8, lead_cw_msb, thresh_q8, out_sm_q8);
            return;
#if defined(BOBCAT_HAS_TPC_SSSE3)
        case BOBCAT_ISA_SSSE3:
            tpc_rank_excess6_ssse3(n_dim, llr_q8, lead_cw_msb, thresh_q8, out_sm_q8);
            return;
#endif
#if defined(BOBCAT_HAS_TPC_AVX2)
        case BOBCAT_ISA_AVX2:
        case BOBCAT_ISA_AVX2_GFNI:
            tpc_rank_excess6_avx2(n_dim, llr_q8, lead_cw_msb, thresh_q8, out_sm_q8);
            return;
#endif
#if defined(BOBCAT_HAS_TPC_AVX512)
        case BOBCAT_ISA_AVX512:
        case BOBCAT_ISA_AVX512_GFNI:
            tpc_rank_excess6_avx512(n_dim, llr_q8, lead_cw_msb, thresh_q8, out_sm_q8);
            return;
#endif
#if defined(BOBCAT_HAS_TPC_NEON_V80)
        case BOBCAT_ISA_NEON:
            tpc_rank_excess6_neon_v80(n_dim, llr_q8, lead_cw_msb, thresh_q8, out_sm_q8);
            return;
#endif
#if defined(BOBCAT_HAS_TPC_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            tpc_rank_excess6_wasm(n_dim, llr_q8, lead_cw_msb, thresh_q8, out_sm_q8);
            return;
#endif
        default:
            tpc_rank_excess6_scalar(n_dim, llr_q8, lead_cw_msb, thresh_q8, out_sm_q8);
            return;
    }
}

} // namespace bobcat::tpc
