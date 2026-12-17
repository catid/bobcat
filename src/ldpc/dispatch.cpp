/*
 * Bobcat (BOBCAT_1.0) — Per-ISA Kernel Table Dispatcher for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "ldpc/kernels.hpp"
#include "bobcat/bobcat.h"
namespace bobcat::ldpc {

const LdpcKernelTable *resolve_ldpc_kernel_table(uint32_t active_isa) noexcept {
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
        default:
            return &kLdpcTableScalar;
    }
}

} // namespace bobcat::ldpc
