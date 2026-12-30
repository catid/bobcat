/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — ARMv8.0-A NEON kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__aarch64__) || defined(_M_ARM64)
#define BOBCAT_GOLAY_KERN_NS golay_kern_neon_v80
#include <arm_neon.h>
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"

namespace bobcat::golay {
namespace {
namespace isa_neon_v80 {
#include "golay/kernels/neon_v80.inl"

__attribute__((noinline)) static void neon_prep_look24(
    const int16_t *src24,
    uint32_t coset_mask24,
    bool sign_model,
    const uint32_t *logadd_ceil_q16,
    int16_t *dst_adj32,
    int64_t *out_sum_abs_q8,
    int64_t *out_common_lo) noexcept {
    static constexpr uint16_t kBitPos8[8] = { 1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u };
    const uint16x8_t bpos = vld1q_u16(kBitPos8);
    const uint16x8_t m0 = vtstq_u16(vdupq_n_u16(static_cast<uint16_t>(coset_mask24 & 0xFFu)), bpos);
    const uint16x8_t m1 = vtstq_u16(vdupq_n_u16(static_cast<uint16_t>((coset_mask24 >> 8u) & 0xFFu)), bpos);
    const uint16x8_t m2 = vtstq_u16(vdupq_n_u16(static_cast<uint16_t>((coset_mask24 >> 16u) & 0xFFu)), bpos);

    const int16x8_t r0 = vld1q_s16(src24 + 0);
    const int16x8_t r1 = vld1q_s16(src24 + 8);
    const int16x8_t r2 = vld1q_s16(src24 + 16);
    vst1q_s16(dst_adj32 + 0, vbslq_s16(m0, vnegq_s16(r0), r0));
    vst1q_s16(dst_adj32 + 8, vbslq_s16(m1, vnegq_s16(r1), r1));
    vst1q_s16(dst_adj32 + 16, vbslq_s16(m2, vnegq_s16(r2), r2));
    vst1q_s16(dst_adj32 + 24, vdupq_n_s16(0));

    int64_t sum_abs = 0;
    int64_t common_lo = 0;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = 0u; i < 24u; ++i) {
        const int32_t v = static_cast<int32_t>(dst_adj32[i]);
        const uint32_t m = static_cast<uint32_t>(v < 0 ? -v : v);
        sum_abs += static_cast<int64_t>(m);
        if (sign_model && m != 0u) {
            const int64_t fc = (m <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m]) : int64_t{1};
            common_lo += (int64_t{65536} - fc);
        }
    }
    *out_sum_abs_q8 = sum_abs;
    *out_common_lo = common_lo;
}

static void turyn_batch_scan_impl(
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
    M17BatchPartAccum *opt_part_acc) noexcept {
    golay_kern::run_turyn_batch_scan_generic(
        looks_q8, looks, coset_mask24, flags, model, logadd_ceil_q16,
        scratch_adj32, scratch_w3x64, out_looks, out_best_idx, opt_part_acc,
        turyn_ml_impl, turyn_runner_up_impl, neon_prep_look24, neon_turyn_part512);
}
} // namespace isa_neon_v80
} // namespace

const GolayKernelTable kGolayKernelsNeonV80 = {
    isa_neon_v80::turyn_ml_impl,
    isa_neon_v80::turyn_runner_up_impl,
    isa_neon_v80::syndrome_acs_impl,
    isa_neon_v80::turyn_batch_scan_impl,
    isa_neon_v80::p25_nid_propose_impl,
};

} // namespace bobcat::golay
#endif
namespace bobcat { using bobcat_tu_anchor_golay_kernels_neon_v80 = int; }
