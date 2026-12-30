/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable TU (neon_sha3: FEAT_SHA3 + FEAT_DotProd + FEAT_PMULL/AES)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)

#include "kernels/table.hpp"
#include "verify/kernels/common.hpp"
#include <arm_neon.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes,dotprod,sha3"))), apply_to=function)
#endif

namespace bobcat {
namespace k_neon_sha3 {
namespace {

#define score_terms_impl score_terms_v80_unused
#include "verify/kernels/neon_v80.inl"
#undef score_terms_impl

static void score_terms_impl(
    const int16_t *llrs_q8,
    const uint8_t *template_bits_msb,
    size_t count,
    const uint32_t *logadd_floor_q16,
    const uint32_t *logadd_ceil_q16,
    const int64_t *cand_hi_q16,
    size_t skip_idx,
    int64_t tie_floor_q16,
    int64_t *out_lo_q16,
    int64_t *out_hi_q16,
    int64_t *out_aux_q8) noexcept {
    (void)&score_terms_v80_unused;
    if (llrs_q8 == nullptr) {
        *out_lo_q16 = 0;
        bobcat::verify_kern::scalar_scan_rivals(
            cand_hi_q16, count, skip_idx, tie_floor_q16, out_hi_q16, out_aux_q8);
        return;
    }

    static constexpr uint16_t kBitPosArr[8] = { 0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u };
    const uint16x8_t bit_pos_mask = vld1q_u16(kBitPosArr);
    const int16x8_t zero_s16 = vdupq_n_s16(0);
    const uint16x8_t zero_u16 = vdupq_n_u16(0);
    const uint8x16_t ones_u8 = vdupq_n_u8(1u);
    uint32x4_t dis_lo32 = vdupq_n_u32(0u);
    uint32x4_t dis_hi32 = vdupq_n_u32(0u);
    int64_t lo = 0;
    int64_t hi = 0;
    size_t i = 0u;

    const bool need_common = (skip_idx != ~size_t{0});
    for (; i + 16u <= count; i += 16u) {
        const int16x8_t ell0 = vld1q_s16(llrs_q8 + i);
        const int16x8_t ell1 = vld1q_s16(llrs_q8 + i + 8u);
        const uint16x8_t neg0 = vcltq_s16(ell0, zero_s16);
        const uint16x8_t neg1 = vcltq_s16(ell1, zero_s16);
        const uint16x8_t pos0 = vcgtq_s16(ell0, zero_s16);
        const uint16x8_t pos1 = vcgtq_s16(ell1, zero_s16);
        const uint16x8_t vu0 = vreinterpretq_u16_s16(ell0);
        const uint16x8_t vu1 = vreinterpretq_u16_s16(ell1);
        const uint16x8_t mag0 = vbslq_u16(neg0, vsubq_u16(zero_u16, vu0), vu0);
        const uint16x8_t mag1 = vbslq_u16(neg1, vsubq_u16(zero_u16, vu1), vu1);

        uint16x8_t b1_0 = zero_u16;
        uint16x8_t b1_1 = zero_u16;
        if (template_bits_msb != nullptr) {
            b1_0 = vtstq_u16(vdupq_n_u16(static_cast<uint16_t>(template_bits_msb[i >> 3u])), bit_pos_mask);
            b1_1 = vtstq_u16(vdupq_n_u16(static_cast<uint16_t>(template_bits_msb[(i >> 3u) + 1u])), bit_pos_mask);
        }

        // FEAT_SHA3 BCAX: (b1 & pos) ^ (neg & ~b1)
        const uint16x8_t dm0 = vbcaxq_u16(vandq_u16(b1_0, pos0), neg0, b1_0);
        const uint16x8_t dm1 = vbcaxq_u16(vandq_u16(b1_1, pos1), neg1, b1_1);
        const uint8x16_t d0_u8 = vreinterpretq_u8_u16(vandq_u16(mag0, dm0));
        const uint8x16_t d1_u8 = vreinterpretq_u8_u16(vandq_u16(mag1, dm1));
        dis_lo32 = vdotq_u32(dis_lo32, vuzp1q_u8(d0_u8, d1_u8), ones_u8);
        dis_hi32 = vdotq_u32(dis_hi32, vuzp2q_u8(d0_u8, d1_u8), ones_u8);

        if (need_common) {
        const uint64x2_t m64_0 = vreinterpretq_u64_u16(mag0);
        const uint64x2_t m64_1 = vreinterpretq_u64_u16(mag1);
        uint64_t w0 = vgetq_lane_u64(m64_0, 0);
        uint64_t w1 = vgetq_lane_u64(m64_0, 1);
        uint64_t w2 = vgetq_lane_u64(m64_1, 0);
        uint64_t w3 = vgetq_lane_u64(m64_1, 1);
        for (uint32_t k = 0u; k < 4u; ++k) {
            const uint32_t a0 = static_cast<uint32_t>(w0 & 0xFFFFu); w0 >>= 16u;
            if (a0 != 0u) {
                lo += (int64_t{65536} - ((a0 <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[a0]) : int64_t{1}));
                hi += (int64_t{65536} - ((a0 <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[a0]) : int64_t{0}));
            }
            const uint32_t a1 = static_cast<uint32_t>(w1 & 0xFFFFu); w1 >>= 16u;
            if (a1 != 0u) {
                lo += (int64_t{65536} - ((a1 <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[a1]) : int64_t{1}));
                hi += (int64_t{65536} - ((a1 <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[a1]) : int64_t{0}));
            }
            const uint32_t a2 = static_cast<uint32_t>(w2 & 0xFFFFu); w2 >>= 16u;
            if (a2 != 0u) {
                lo += (int64_t{65536} - ((a2 <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[a2]) : int64_t{1}));
                hi += (int64_t{65536} - ((a2 <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[a2]) : int64_t{0}));
            }
            const uint32_t a3 = static_cast<uint32_t>(w3 & 0xFFFFu); w3 >>= 16u;
            if (a3 != 0u) {
                lo += (int64_t{65536} - ((a3 <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[a3]) : int64_t{1}));
                hi += (int64_t{65536} - ((a3 <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[a3]) : int64_t{0}));
            }
        }
        }
    }

    int64_t dis = static_cast<int64_t>(vaddlvq_u32(dis_lo32)) +
                  (static_cast<int64_t>(vaddlvq_u32(dis_hi32)) << 8u);
    bobcat::verify_kern::scalar_score_obs_range(
        llrs_q8, template_bits_msb, i, count, logadd_floor_q16, logadd_ceil_q16, &lo, &hi, &dis, need_common);
    *out_lo_q16 = lo;
    *out_hi_q16 = hi;
    *out_aux_q8 = dis;
}

} // namespace
} // namespace k_neon_sha3

extern const KernelTable kTableNeonSha3 = {
    &k_neon_sha3::normalize_llr_impl,
    &k_neon_sha3::score_terms_impl,
    &k_neon_sha3::llr_accumulate_impl,
    &k_neon_sha3::llr_finalize_i8_impl,
};

} // namespace bobcat

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif

#endif // __aarch64__ || _M_ARM64
namespace bobcat { using bobcat_tu_anchor_bobcat_kernels_neon_sha3 = int; }
