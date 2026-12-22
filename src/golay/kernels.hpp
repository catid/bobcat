/*
 * Bobcat (BOBCAT_1.0) — Per-ISA kernel dispatch table for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_GOLAY_KERNELS_HPP
#define BOBCAT_GOLAY_KERNELS_HPP

#include "bobcat/bobcat.h"
#include "../core/simd_defaults.hpp"

namespace bobcat::golay {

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
        size_t *out_best_idx) noexcept;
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
