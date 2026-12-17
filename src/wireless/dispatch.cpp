/*
 * Bobcat (BOBCAT_1.0) — Runtime ISA Kernel Resolver for Gated Wireless Adapters
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "wireless/kernels.hpp"

namespace bobcat::wireless {

const WirelessKernelTable *resolve_wireless_kernels(uint32_t active_isa) noexcept {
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
        default:
            return &kWirelessTableScalar;
    }
}

} // namespace bobcat::wireless
