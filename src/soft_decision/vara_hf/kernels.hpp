/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA Kernel Table for BHF1 / bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VARA_HF_KERNELS_HPP
#define BOBCAT_VARA_HF_KERNELS_HPP

#include <stddef.h>
#include <stdint.h>
#include "../core/simd_defaults.hpp"

namespace bobcat::vara_hf {

struct VaraKernelTable {
    void (*qrn_scale_tones)(
        const int16_t *matched_q12,
        size_t tones,
        int32_t winsor_a,
        uint32_t variance_q24,
        int16_t *out_llrs_q8) noexcept;

    void (*wava_k9_pass_64)(
        int32_t *m_buf0,
        int32_t *m_buf1,
        uint8_t *o_buf0,
        uint8_t *o_buf1,
        const int32_t (*bm4_64)[4],
        uint8_t (*pred_64)[256]) noexcept;

    void (*qc_ldpc_row_minsum)(
        int16_t * const *var_ptrs,
        int8_t * const *msg_ptrs,
        uint32_t deg,
        uint32_t Z) noexcept;

    int64_t (*dot_codeword_llr_q8)(
        const uint8_t *codeword_msb,
        const int32_t *llr_sums_q8,
        size_t bit_count) noexcept;
};

extern const VaraKernelTable kVaraTableScalar;
#if defined(BOBCAT_HAS_VARA_SSSE3)
extern const VaraKernelTable kVaraTableSsse3;
#endif
#if defined(BOBCAT_HAS_VARA_AVX2)
extern const VaraKernelTable kVaraTableAvx2;
#endif
#if defined(BOBCAT_HAS_VARA_AVX2_GFNI)
extern const VaraKernelTable kVaraTableAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_VARA_AVX512)
extern const VaraKernelTable kVaraTableAvx512;
#endif
#if defined(BOBCAT_HAS_VARA_AVX512_GFNI)
extern const VaraKernelTable kVaraTableAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_VARA_NEON_V80)
extern const VaraKernelTable kVaraTableNeonV80;
#endif
#if defined(BOBCAT_HAS_VARA_NEON_DOTPROD)
extern const VaraKernelTable kVaraTableNeonDotprod;
#endif
#if defined(BOBCAT_HAS_VARA_NEON_SHA3)
extern const VaraKernelTable kVaraTableNeonSha3;
#endif
#if defined(BOBCAT_HAS_VARA_WASM_SIMD128)
extern const VaraKernelTable kVaraTableWasmSimd128;
#endif

const VaraKernelTable *resolve_vara_kernels(uint32_t active_isa) noexcept;

} // namespace bobcat::vara_hf

#endif // BOBCAT_VARA_HF_KERNELS_HPP
