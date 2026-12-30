/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Runtime ISA dispatch for OSD per-TU SIMD kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/dispatch.hpp"
#include "osd/kernels.hpp"

namespace bobcat::osd {

const OsdKernelSet *resolve_osd_kernels(uint32_t active_isa) noexcept {
#if defined(BOBCAT_HAS_OSD_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_OSD_NEON_SHA3)
        if (sub >= Arm64Subtier::kNeonSha3) {
            return &osd_kernels_neon_sha3();
        }
#endif
#if defined(BOBCAT_HAS_OSD_NEON_DOTPROD)
        if (sub >= Arm64Subtier::kNeonDotprod) {
            return &osd_kernels_neon_dotprod();
        }
#endif
#if defined(BOBCAT_HAS_OSD_NEON_PMULL)
        if (sub >= Arm64Subtier::kNeonPmull) {
            return &osd_kernels_neon_pmull();
        }
#endif
        (void)sub;
    }
#endif
    switch (active_isa) {
        case BOBCAT_ISA_SCALAR:
            return &osd_kernels_scalar();
#if defined(BOBCAT_HAS_OSD_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return &osd_kernels_ssse3();
#endif
#if defined(BOBCAT_HAS_OSD_AVX2)
        case BOBCAT_ISA_AVX2:
            return &osd_kernels_avx2();
#endif
#if defined(BOBCAT_HAS_OSD_AVX2_GFNI)
        case BOBCAT_ISA_AVX2_GFNI:
            return &osd_kernels_avx2_gfni();
#endif
#if defined(BOBCAT_HAS_OSD_AVX512)
        case BOBCAT_ISA_AVX512:
            return &osd_kernels_avx512();
#endif
#if defined(BOBCAT_HAS_OSD_AVX512_GFNI)
        case BOBCAT_ISA_AVX512_GFNI:
            return &osd_kernels_avx512_gfni();
#endif
#if defined(BOBCAT_HAS_OSD_NEON_V80)
        case BOBCAT_ISA_NEON:
            return &osd_kernels_neon_v80();
#endif
#if defined(BOBCAT_HAS_OSD_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return &osd_kernels_wasm_simd128();
#endif
        default:
            return nullptr;
    }
}

} // namespace bobcat::osd
