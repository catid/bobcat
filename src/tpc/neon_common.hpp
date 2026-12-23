/*
 * Bobcat (BOBCAT_2.0) — Shared ARM64 NEON primitives for Rectangular TPC (0 Q-spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_TPC_NEON_COMMON_HPP
#define BOBCAT_TPC_NEON_COMMON_HPP

#include "tpc/kernels_common.hpp"
#include <arm_neon.h>

namespace bobcat::tpc::neon_detail {

static BOBCAT_TPC_FORCEINLINE void neon_transpose_8x8_i16(
    const int16_t *src, size_t src_stride,
    int16_t *dst, size_t dst_stride) noexcept {
    const int16x8_t r0 = vld1q_s16(src + 0u * src_stride);
    const int16x8_t r1 = vld1q_s16(src + 1u * src_stride);
    const int16x8_t r2 = vld1q_s16(src + 2u * src_stride);
    const int16x8_t r3 = vld1q_s16(src + 3u * src_stride);
    const int16x8_t r4 = vld1q_s16(src + 4u * src_stride);
    const int16x8_t r5 = vld1q_s16(src + 5u * src_stride);
    const int16x8_t r6 = vld1q_s16(src + 6u * src_stride);
    const int16x8_t r7 = vld1q_s16(src + 7u * src_stride);

    const int32x4_t a0 = vreinterpretq_s32_s16(vtrn1q_s16(r0, r1));
    const int32x4_t a1 = vreinterpretq_s32_s16(vtrn2q_s16(r0, r1));
    const int32x4_t a2 = vreinterpretq_s32_s16(vtrn1q_s16(r2, r3));
    const int32x4_t a3 = vreinterpretq_s32_s16(vtrn2q_s16(r2, r3));
    const int32x4_t a4 = vreinterpretq_s32_s16(vtrn1q_s16(r4, r5));
    const int32x4_t a5 = vreinterpretq_s32_s16(vtrn2q_s16(r4, r5));
    const int32x4_t a6 = vreinterpretq_s32_s16(vtrn1q_s16(r6, r7));
    const int32x4_t a7 = vreinterpretq_s32_s16(vtrn2q_s16(r6, r7));

    const int64x2_t b0 = vreinterpretq_s64_s32(vtrn1q_s32(a0, a2));
    const int64x2_t b1 = vreinterpretq_s64_s32(vtrn1q_s32(a1, a3));
    const int64x2_t b2 = vreinterpretq_s64_s32(vtrn2q_s32(a0, a2));
    const int64x2_t b3 = vreinterpretq_s64_s32(vtrn2q_s32(a1, a3));
    const int64x2_t b4 = vreinterpretq_s64_s32(vtrn1q_s32(a4, a6));
    const int64x2_t b5 = vreinterpretq_s64_s32(vtrn1q_s32(a5, a7));
    const int64x2_t b6 = vreinterpretq_s64_s32(vtrn2q_s32(a4, a6));
    const int64x2_t b7 = vreinterpretq_s64_s32(vtrn2q_s32(a5, a7));

    vst1q_s16(dst + 0u * dst_stride, vreinterpretq_s16_s64(vtrn1q_s64(b0, b4)));
    vst1q_s16(dst + 1u * dst_stride, vreinterpretq_s16_s64(vtrn1q_s64(b1, b5)));
    vst1q_s16(dst + 2u * dst_stride, vreinterpretq_s16_s64(vtrn1q_s64(b2, b6)));
    vst1q_s16(dst + 3u * dst_stride, vreinterpretq_s16_s64(vtrn1q_s64(b3, b7)));
    vst1q_s16(dst + 4u * dst_stride, vreinterpretq_s16_s64(vtrn2q_s64(b0, b4)));
    vst1q_s16(dst + 5u * dst_stride, vreinterpretq_s16_s64(vtrn2q_s64(b1, b5)));
    vst1q_s16(dst + 6u * dst_stride, vreinterpretq_s16_s64(vtrn2q_s64(b2, b6)));
    vst1q_s16(dst + 7u * dst_stride, vreinterpretq_s16_s64(vtrn2q_s64(b3, b7)));
}

static BOBCAT_TPC_FORCEINLINE void reduce_min4_neon(int16x8_t keys, int16_t *buf, int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
    vst1q_s16(buf, keys);
    for (uint32_t i = 0u; i < 8u; ++i) {
        min4_insert_key16(buf[i], k0, k1, k2, k3);
    }
}

static BOBCAT_TPC_FORCEINLINE uint8_t pack_sign_msb8_neon(int16x8_t lin8) noexcept {
    static constexpr uint16_t kWeights[8] = { 0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u };
    const uint16x8_t neg = vcltq_s16(lin8, vdupq_n_s16(0));
    const uint16x8_t w = vld1q_u16(kWeights);
    return static_cast<uint8_t>(vaddvq_u16(vandq_u16(neg, w)));
}

static BOBCAT_TPC_FORCEINLINE int16x8_t unpack_sign_msb8_neon(uint8_t hb) noexcept {
    static constexpr uint16_t kWeights[8] = { 0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u };
    const uint16x8_t w = vld1q_u16(kWeights);
    const uint16x8_t b = vdupq_n_u16(hb);
    return vreinterpretq_s16_u16(vceqq_u16(vandq_u16(b, w), w));
}

} // namespace bobcat::tpc::neon_detail

#endif // BOBCAT_TPC_NEON_COMMON_HPP
