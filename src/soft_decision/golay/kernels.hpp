/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA kernel dispatch table for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_GOLAY_KERNELS_HPP
#define BOBCAT_GOLAY_KERNELS_HPP

#include "bobcat/soft_decision.h"
#include "../core/simd_defaults.hpp"

namespace bobcat::golay {

struct alignas(64) P25NestedTables {
    uint16_t nac_soa8k[4096];       // [a * 256 + b] -> (canonical_nac12 << 4) (8 KiB)
    uint8_t v_mask_u8[16][256];     // [bin g][coset b] in 0..15 (4 KiB, 64B-aligned rows)
    uint8_t duid_mask[7][16];       // [di][bin g] in 0..15
    uint8_t duid_zero_sign[7][8];   // [di][z] sign bit on zero-NAC columns
    uint8_t bin_cols[16][4];        // wire bit indices per U-quotient bin g (1..15)
    uint8_t bin_sz[16];             // 0 for g=0, 3 for g=11, 4 for remaining g in 1..15
    uint8_t zero_cols[8];           // [12, 13, 14, 15, 63, 0, 0, 0]
    uint32_t zero_cnt;              // 5 punctured zero-NAC columns
};

extern const P25NestedTables kP25Nested;

// BC-ALG-R4-03: 416-byte (52 x uint64_t base-2^32) exact multi-look partition accumulator (Eq. 23)
struct M17BatchPartAccum {
    uint64_t limbs[52];
    const uint32_t *logadd_floor_q16;
    int32_t *scratch_lblk192;
    size_t base_s;
    int64_t top0_hi;
    size_t top0_idx;
    int64_t top1_hi;
    size_t top1_idx;
    uint64_t chunk_best_J;
    int32_t chunk_best_k;
    bool track_partition;
};

struct GolayKernelTable {
    void (*turyn_ml)(
        const int16_t *llr_q8_24,
        int32_t *out_w3x64,
        uint32_t *out_summary_u32,
        int32_t *out_metrics_s32) noexcept;

    void (*turyn_runner_up)(
        int32_t *w3x64,
        uint32_t summary_flag16,
        uint32_t cw0_in,
        uint32_t tr_win,
        int32_t corr0,
        uint32_t *out_cw0,
        uint32_t *out_cw1,
        int32_t *out_corr1) noexcept;

    void (*syndrome_acs)(
        uint32_t n_steps,
        const uint8_t *order,
        const uint8_t *step_ops,
        const uint16_t *step_cur_sz,
        const uint16_t *step_nxt_sz,
        const uint16_t *step_delta,
        const uint16_t *bridge_src0,
        const uint16_t *bridge_src1,
        const uint32_t *cut_offsets,
        const int16_t *llr_q8,
        int32_t *fwd_layers,
        uint8_t *survivors,
        uint8_t *out_bits_wire,
        int32_t *out_best_disagree_q8,
        uint8_t *out_second_bits_wire,
        int64_t *out_second_disagree_q8) noexcept;

    void (*turyn_batch_scan)(
        const int16_t *looks_q8,
        size_t looks,
        uint32_t coset_mask24,
        uint32_t flags,
        uint32_t model,
        const uint32_t *logadd_ceil_q16,
        int16_t *scratch_adj32,
        int32_t *scratch_w3x64,
        bobcat_short_look_t *out_looks,
        size_t *out_best_idx,
        M17BatchPartAccum *opt_part_acc) noexcept;

    int32_t (*p25_nid_propose)(
        const int16_t *llr_q8_64,
        int32_t *scratch_tbin384,
        int32_t *out_nested_scores,
        int32_t *out_bmax_256) noexcept;
};

extern const GolayKernelTable kGolayKernelsScalar;
extern const GolayKernelTable kGolayKernelsSsse3;
extern const GolayKernelTable kGolayKernelsAvx2;
extern const GolayKernelTable kGolayKernelsAvx2Gfni;
extern const GolayKernelTable kGolayKernelsAvx512;
extern const GolayKernelTable kGolayKernelsAvx512Gfni;
extern const GolayKernelTable kGolayKernelsNeonV80;
extern const GolayKernelTable kGolayKernelsNeonPmull;
extern const GolayKernelTable kGolayKernelsNeonSha3;
extern const GolayKernelTable kGolayKernelsWasmSimd128;

const GolayKernelTable *select_golay_kernels(uint32_t active_isa) noexcept;

} // namespace bobcat::golay

#endif // BOBCAT_GOLAY_KERNELS_HPP
