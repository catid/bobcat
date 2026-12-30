/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — ARM64 PMULL kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)

#define BOBCAT_GOLAY_KERN_NS golay_kern_neon_pmull
#include <arm_neon.h>
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes"))), apply_to=function)
#endif

namespace bobcat::golay {
namespace {
namespace isa_neon_pmull {
#include "golay/kernels/neon_v80.inl"

// Expand 8 bits of an 8-bit mask into 8 bytes (bit k -> bit 7 of byte k) via FEAT_PMULL carryless multiply!
static inline uint16x8_t pmull_expand_mask8_to_u16(uint8_t byte_mask) noexcept {
    // Carryless product of byte_mask (bits 0..7) by 0x8040201008040201 places bit k at bit 8*k + 7?
    // Check: bit k * 2^(7*k) = bit 8*k (LSB of byte k)! Factor = sum_{j=0}^7 2^(7*j) = 0x02040810204081ULL:
    // For k == j: k + 7*k = 8*k (LSB of byte k), masked by 0x0101010101010101ULL -> 0x00 or 0x01 per byte!
    static constexpr poly64_t kSpread = static_cast<poly64_t>(0x0002040810204081ULL);
    const uint64_t prod = static_cast<uint64_t>(vmull_p64(static_cast<poly64_t>(byte_mask), kSpread));
    const uint8x8_t b01 = vand_u8(vreinterpret_u8_u64(vcreate_u64(prod)), vdup_n_u8(1u));
    return vceqq_u16(vmovl_u8(b01), vdupq_n_u16(1u));
}

__attribute__((noinline)) static void neon_prep_look24(
    const int16_t *src24,
    uint32_t coset_mask24,
    bool sign_model,
    const uint32_t *logadd_ceil_q16,
    int16_t *dst_adj32,
    int64_t *out_sum_abs_q8,
    int64_t *out_common_lo) noexcept {
    const uint16x8_t m0 = pmull_expand_mask8_to_u16(static_cast<uint8_t>(coset_mask24 & 0xFFu));
    const uint16x8_t m1 = pmull_expand_mask8_to_u16(static_cast<uint8_t>((coset_mask24 >> 8u) & 0xFFu));
    const uint16x8_t m2 = pmull_expand_mask8_to_u16(static_cast<uint8_t>((coset_mask24 >> 16u) & 0xFFu));

    const int16x8_t r0 = vld1q_s16(src24 + 0);
    const int16x8_t r1 = vld1q_s16(src24 + 8);
    const int16x8_t r2 = vld1q_s16(src24 + 16);
    const int16x8_t a0 = vbslq_s16(m0, vnegq_s16(r0), r0);
    const int16x8_t a1 = vbslq_s16(m1, vnegq_s16(r1), r1);
    const int16x8_t a2 = vbslq_s16(m2, vnegq_s16(r2), r2);
    vst1q_s16(dst_adj32 + 0, a0);
    vst1q_s16(dst_adj32 + 8, a1);
    vst1q_s16(dst_adj32 + 16, a2);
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
} // namespace isa_neon_pmull
} // namespace

const GolayKernelTable kGolayKernelsNeonPmull = {
    isa_neon_pmull::turyn_ml_impl,
    isa_neon_pmull::turyn_runner_up_impl,
    isa_neon_pmull::syndrome_acs_impl,
    isa_neon_pmull::turyn_batch_scan_impl,
    isa_neon_pmull::p25_nid_propose_impl,
};

} // namespace bobcat::golay

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif

#endif // __aarch64__ || _M_ARM64
namespace bobcat { using bobcat_tu_anchor_golay_kernels_neon_pmull = int; }
