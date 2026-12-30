/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA OSD SIMD kernel table (MRIP Gauss-Jordan & 4-bit nibble Gray scorer)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_OSD_KERNELS_HPP
#define BOBCAT_OSD_KERNELS_HPP

#include "bobcat/soft_decision.h"
#include "../core/simd_defaults.hpp"
#include "osd/presets.hpp"

namespace bobcat::osd {

struct alignas(64) OsdNibbleWorkspace {
    // 128 4-bit nibble groups (covering up to m <= 512 non-pivot parity bits)
    alignas(64) uint8_t b0[128][16];
    alignas(64) uint8_t b1[128][16];
    alignas(64) uint8_t b2[128][16];
    // Transposed byte matrix: byte_T[b][p] = parity byte b of proposal p (b < 64, p < 64)
    alignas(64) uint8_t byte_T[64][64];
    // Contiguous row-major tile buffer: tile_bytes[p * p_stride + b] for p = 0..63
    alignas(64) uint8_t tile_bytes[64 * 64];
    alignas(64) uint32_t piv_costs[64];
    alignas(64) uint32_t out_costs[64];
    uint32_t has_b2;
};

struct OsdKernelSet {
    uint32_t isa_id;

    // Full-rank greedy MRIP Gauss-Jordan reduction over 80-byte (G | U) rows:
    // gu_rows[r][0..7] = G_work[r], gu_rows[r][8..9] = U_work[r].
    bool (*mrip_reduce)(
        uint64_t (*gu_rows)[10],
        uint32_t n,
        uint32_t k,
        const uint16_t *sorted_cols,
        uint16_t *out_piv_cols,
        uint8_t *out_is_piv) noexcept;

    // Matrix-vector product over GF(2): out_vec[0..out_limbs-1] = bits * mat
    void (*encode_uG)(
        const uint64_t *bits,
        uint32_t num_rows,
        const uint64_t (*mat)[kOsdMaxLimbs],
        uint32_t out_limbs,
        uint64_t *out_vec) noexcept;

    // Scores up to 64 reflected-Gray proposals in lockstep via 4-bit nibble pshufb/tbl tables
    // and returns the minimum total Q8 disagreement cost among out_costs[0..count-1].
    uint32_t (*tep_score_batch64)(
        OsdNibbleWorkspace *nw,
        uint32_t count,
        uint32_t p_bytes,
        uint32_t p_stride) noexcept;
};

const OsdKernelSet &osd_kernels_scalar() noexcept;
#if defined(BOBCAT_HAS_OSD_SSSE3)
const OsdKernelSet &osd_kernels_ssse3() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_AVX2)
const OsdKernelSet &osd_kernels_avx2() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_AVX2_GFNI)
const OsdKernelSet &osd_kernels_avx2_gfni() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_AVX512)
const OsdKernelSet &osd_kernels_avx512() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_AVX512_GFNI)
const OsdKernelSet &osd_kernels_avx512_gfni() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_NEON_V80)
const OsdKernelSet &osd_kernels_neon_v80() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_NEON_PMULL)
const OsdKernelSet &osd_kernels_neon_pmull() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_NEON_DOTPROD)
const OsdKernelSet &osd_kernels_neon_dotprod() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_NEON_SHA3)
const OsdKernelSet &osd_kernels_neon_sha3() noexcept;
#endif
#if defined(BOBCAT_HAS_OSD_WASM_SIMD128)
const OsdKernelSet &osd_kernels_wasm_simd128() noexcept;
#endif

const OsdKernelSet *resolve_osd_kernels(uint32_t active_isa) noexcept;

} // namespace bobcat::osd

#endif // BOBCAT_OSD_KERNELS_HPP
