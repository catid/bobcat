/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable for Viterbi, WAVA & MLSE
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VITERBI_KERNELS_HPP
#define BOBCAT_VITERBI_KERNELS_HPP

#include <stddef.h>
#include <stdint.h>
#include "../core/simd_defaults.hpp"

namespace bobcat::viterbi {

static constexpr int32_t kInfMetric = 0x30000000;
static constexpr uint32_t kNoAltDelta = 0xFFFFFFFFu;
static constexpr uint32_t kWavaFlagHasTieBits = 1u;
static constexpr uint32_t kWavaFlagConvergedP1 = 2u;

struct alignas(64) ConvBytePlan {
    // 64-bit VGF2P8AFFINEQB matrices for 1-byte -> 2-byte interleaved convolutional encoding
    uint64_t mat_prev_hi;
    uint64_t mat_cur_hi;
    uint64_t mat_prev_lo;
    uint64_t mat_cur_lo;
    uint8_t inv_byte;
    uint8_t pad0[7];
    // Split 4-bit nibble lookup tables for pshufb / vtbl / scalar
    alignas(16) uint8_t nib_prev_hi_lo[16];
    alignas(16) uint8_t nib_prev_hi_hi[16];
    alignas(16) uint8_t nib_cur_hi_lo[16];
    alignas(16) uint8_t nib_cur_hi_hi[16];
    alignas(16) uint8_t nib_prev_lo_lo[16];
    alignas(16) uint8_t nib_prev_lo_hi[16];
    alignas(16) uint8_t nib_cur_lo_lo[16];
    alignas(16) uint8_t nib_cur_lo_hi[16];
};

struct alignas(64) ConvAcsPlan {
    // Branch index in 0..3 for predecessor p0 = s >> 1 and p1 = (s >> 1) + S/2
    alignas(64) int32_t sel32_p0[256];
    alignas(64) int32_t sel32_p1[256];
    alignas(64) uint8_t shuf16x16_p0[512];
    alignas(64) uint8_t shuf16x16_p1[512];
    // 16-byte shuffle indices (4 bytes per int32 lane) for SSSE3 pshufb & NEON tbl
    alignas(64) uint8_t shuf16_p0[1024];
    alignas(64) uint8_t shuf16_p1[1024];
    alignas(64) uint8_t br_p0[256];
    alignas(64) uint8_t br_p1[256];
};

struct ViterbiKernelTable {
    void (*conv_encode_bytes)(
        const uint8_t *in_bytes,
        size_t byte_count,
        uint8_t init_prev_byte,
        const ConvBytePlan *plan,
        uint8_t *out_coded_bytes) noexcept;

    int64_t (*conv_acs_forward)(
        const int32_t *step_bm4,
        uint32_t total_steps,
        uint32_t data_steps,
        uint32_t num_states,
        uint32_t start_state,
        const ConvAcsPlan *plan,
        int32_t *metric_a,
        int32_t *metric_b,
        uint8_t *win_out,
        uint32_t *delta_out) noexcept;

    uint32_t (*circular_acs_wava4)(
        const int32_t *step_bm4,
        uint32_t total_steps,
        uint32_t num_states,
        const ConvAcsPlan *plan,
        int32_t *metric_a,
        int32_t *metric_b,
        uint8_t *pass_win_out,
        int32_t *pass1_end_metrics) noexcept;

    int64_t (*line_acs_forward)(
        const int32_t *step_bm4,
        uint32_t total_steps,
        uint32_t line_code,
        uint32_t start_state,
        int32_t *end_metrics,
        uint8_t *win_out,
        uint32_t *delta_out) noexcept;

    void (*ccsds_dual_xform)(
        const uint8_t *src,
        size_t count,
        uint32_t to_dual,
        uint8_t *dst) noexcept;

    void (*wava_closed_origins)(
        const uint8_t *pass_win_out,
        uint32_t total_steps,
        uint32_t num_states,
        uint8_t *orig_scratch,
        uint8_t *closed_out) noexcept;

    void (*build_step_bm4_unp)(
        const int16_t *llrs_q8,
        uint32_t total_steps,
        int32_t *step_bm4) noexcept;
};

extern const ViterbiKernelTable kViterbiScalar;
#if defined(BOBCAT_HAS_VITERBI_KERNEL_SSSE3)
extern const ViterbiKernelTable kViterbiSsse3;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX2)
extern const ViterbiKernelTable kViterbiAvx2;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX2_GFNI)
extern const ViterbiKernelTable kViterbiAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX512)
extern const ViterbiKernelTable kViterbiAvx512;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX512_GFNI)
extern const ViterbiKernelTable kViterbiAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_V80)
extern const ViterbiKernelTable kViterbiNeonV80;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_SHA3)
extern const ViterbiKernelTable kViterbiNeonSha3;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_WASM_SIMD128)
extern const ViterbiKernelTable kViterbiWasmSimd128;
#endif

int64_t scalar_line_acs_entry(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t line_code,
    uint32_t start_state,
    int32_t *end_metrics,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept;

#if defined(BOBCAT_HAS_VITERBI_KERNEL_SSSE3)
void ccsds_chien_ssse3(
    const uint8_t *lambda, uint32_t tot_deg, const uint8_t *is_erased_255,
    uint8_t *root_pos, uint32_t &root_cnt, uint32_t &eras_found) noexcept;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX2)
void ccsds_chien_avx2(
    const uint8_t *lambda, uint32_t tot_deg, const uint8_t *is_erased_255,
    uint8_t *root_pos, uint32_t &root_cnt, uint32_t &eras_found) noexcept;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX2_GFNI)
void ccsds_chien_avx2_gfni(
    const uint8_t *lambda, uint32_t tot_deg, const uint8_t *is_erased_255,
    uint8_t *root_pos, uint32_t &root_cnt, uint32_t &eras_found) noexcept;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX512)
void ccsds_chien_avx512(
    const uint8_t *lambda, uint32_t tot_deg, const uint8_t *is_erased_255,
    uint8_t *root_pos, uint32_t &root_cnt, uint32_t &eras_found) noexcept;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX512_GFNI)
void ccsds_chien_avx512_gfni(
    const uint8_t *lambda, uint32_t tot_deg, const uint8_t *is_erased_255,
    uint8_t *root_pos, uint32_t &root_cnt, uint32_t &eras_found) noexcept;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_V80)
void ccsds_chien_neon_v80(
    const uint8_t *lambda, uint32_t tot_deg, const uint8_t *is_erased_255,
    uint8_t *root_pos, uint32_t &root_cnt, uint32_t &eras_found) noexcept;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_SHA3)
void ccsds_chien_neon_sha3(
    const uint8_t *lambda, uint32_t tot_deg, const uint8_t *is_erased_255,
    uint8_t *root_pos, uint32_t &root_cnt, uint32_t &eras_found) noexcept;
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_WASM_SIMD128)
void ccsds_chien_wasm_simd128(
    const uint8_t *lambda, uint32_t tot_deg, const uint8_t *is_erased_255,
    uint8_t *root_pos, uint32_t &root_cnt, uint32_t &eras_found) noexcept;
#endif

const ViterbiKernelTable *resolve_viterbi_kernels(uint32_t active_isa) noexcept;

} // namespace bobcat::viterbi

#endif // BOBCAT_VITERBI_KERNELS_HPP
