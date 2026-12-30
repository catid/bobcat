/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Runtime ISA Kernel Resolver for Gated Wireless Adapters
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "wireless/kernels.hpp"

namespace bobcat::wireless {

const WirelessKernelTable *resolve_wireless_kernels(uint32_t active_isa) noexcept {
#if defined(BOBCAT_HAS_WIRELESS_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_WIRELESS_NEON_DOTPROD)
        if (sub >= Arm64Subtier::kNeonDotprod) {
            return &kWirelessTableNeonDotprod;
        }
#endif
        (void)sub;
    }
#endif
    switch (active_isa) {
        case BOBCAT_ISA_SCALAR:
            return &kWirelessTableScalar;
#if defined(BOBCAT_HAS_WIRELESS_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return &kWirelessTableSsse3;
#endif
#if defined(BOBCAT_HAS_WIRELESS_AVX2)
        case BOBCAT_ISA_AVX2:
            return &kWirelessTableAvx2;
#endif
#if defined(BOBCAT_HAS_WIRELESS_AVX2_GFNI)
        case BOBCAT_ISA_AVX2_GFNI:
            return &kWirelessTableAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_WIRELESS_AVX512)
        case BOBCAT_ISA_AVX512:
            return &kWirelessTableAvx512;
#endif
#if defined(BOBCAT_HAS_WIRELESS_AVX512_GFNI)
        case BOBCAT_ISA_AVX512_GFNI:
            return &kWirelessTableAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_WIRELESS_NEON_V80)
        case BOBCAT_ISA_NEON:
            return &kWirelessTableNeonV80;
#endif
#if defined(BOBCAT_HAS_WIRELESS_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return &kWirelessTableWasmSimd128;
#endif
        default:
            return &kWirelessTableScalar;
    }
}

} // namespace bobcat::wireless
