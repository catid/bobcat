/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — ARM64 DotProd Kernel Tier for Gated Wireless
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)

#include "wireless/kernels_common.hpp"
#include <arm_neon.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes,dotprod"))), apply_to=function)
#endif

namespace bobcat::wireless {

namespace {

static uint32_t adsb_count_valid_sums_dotprod(
    const int16_t *sums_q12, uint32_t burst_start, uint32_t burst_bits) noexcept {
    const int16x8_t lo = vdupq_n_s16(2048);
    const int16x8_t hi = vdupq_n_s16(6144);
    const uint8x16_t one8 = vdupq_n_u8(1u);
    uint32x4_t acc32 = vdupq_n_u32(0u);
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t i = 0u; i < 112u; i += 16u) {
        const int16x8_t v0 = vld1q_s16(sums_q12 + i);
        const int16x8_t lane_word_1 = vld1q_s16(sums_q12 + i + 8u);
        const uint16x8_t m0 = vandq_u16(vcgeq_s16(v0, lo), vcleq_s16(v0, hi));
        const uint16x8_t m1 = vandq_u16(vcgeq_s16(lane_word_1, lo), vcleq_s16(lane_word_1, hi));
        const uint8x16_t pk = vuzp1q_u8(vreinterpretq_u8_u16(m0), vreinterpretq_u8_u16(m1));
        acc32 = vdotq_u32(acc32, vandq_u8(pk, one8), one8);
    }
    uint32_t good = vaddvq_u32(acc32);
    for (uint32_t i = 0u; i < burst_bits; ++i) {
        const int16_t v = sums_q12[burst_start + i];
        if (v >= 2048 && v <= 6144) {
            --good;
        }
    }
    return good;
}

static void ble_demap_p4_q8_dotprod(
    const int16_t *chip_llrs_q8, size_t coded_count, int32_t *out_coded_q8) noexcept {
    static constexpr int8_t kW16[16] = {
        1, 1, -1, -1,  1, 1, -1, -1,  1, 1, -1, -1,  1, 1, -1, -1
    };
    const int8x16_t w = vld1q_s8(kW16);
    const int8x16_t bias80 = vdupq_n_s8(static_cast<int8_t>(-128));
    const int32x4_t z32 = vdupq_n_s32(0);
    size_t i = 0u;
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; i + 4u <= coded_count; i += 4u) {
        // Deinterleave 16 int16_t chips into unsigned low bytes and signed high bytes.
        // Because weights sum to zero (+1+1-1-1 = 0), XORing low bytes by 0x80 (-128 bias)
        // cancels out identically across all 65,536^4 int16_t 4-tuples.
        const int8x16x2_t d = vld2q_s8(reinterpret_cast<const int8_t *>(chip_llrs_q8 + (i << 2u)));
        const int32x4_t hi_dot = vdotq_s32(z32, d.val[1], w);
        const int32x4_t lo_dot = vdotq_s32(z32, veorq_s8(d.val[0], bias80), w);
        vst1q_s32(out_coded_q8 + i, vaddq_s32(vshlq_n_s32(hi_dot, 8), lo_dot));
    }
    for (; i < coded_count; ++i) {
        const int16_t *p = chip_llrs_q8 + (i << 2u);
        out_coded_q8[i] = static_cast<int32_t>(p[0]) + p[1] - p[2] - p[3];
    }
}

static void ble_k4_forward_acs_8_dotprod(
    const int32_t *coded_llrs, uint32_t data_steps, uint32_t total_steps,
    int32_t *end_metrics_out, uint8_t *pred_states_out, int32_t *runner_up_delta) noexcept {
    const int32x4_t vinf = vdupq_n_s32(kK4InfMetric);
    const int32x4_t vmax32 = vdupq_n_s32(INT32_MAX);
    static const uint32_t kP0[4] = { 0u, 1u, 2u, 3u };
    static const uint32_t kP1[4] = { 4u, 5u, 6u, 7u };
    const uint32x4_t p0 = vld1q_u32(kP0);
    const uint32x4_t p1 = vld1q_u32(kP1);

    int32x4_t m_lo = vsetq_lane_s32(0, vinf, 0);
    int32x4_t m_hi = vinf;

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t t = 0u; t < total_steps; ++t) {
        const int32_t l0 = coded_llrs[2u * t];
        const int32_t l1 = coded_llrs[2u * t + 1u];
        const int32_t d00 = (l0 < 0) ? -l0 : 0;
        const int32_t d01 = (l0 > 0) ?  l0 : 0;
        const int32_t d10 = (l1 < 0) ? -l1 : 0;
        const int32_t d11 = (l1 > 0) ?  l1 : 0;
        const int32_t bm0 = d00 + d10, bm1 = d00 + d11, bm2 = d01 + d10, bm3 = d01 + d11;

        int32x4_t ce = vdupq_n_s32(bm0);
        ce = vsetq_lane_s32(bm2, ce, 1);
        ce = vsetq_lane_s32(bm3, ce, 2);
        ce = vsetq_lane_s32(bm1, ce, 3);

        int32x4_t cc = vdupq_n_s32(bm3);
        cc = vsetq_lane_s32(bm1, cc, 1);
        cc = vsetq_lane_s32(bm0, cc, 2);
        cc = vsetq_lane_s32(bm2, cc, 3);

        const uint32x4_t lo_unr = vcgeq_s32(m_lo, vinf);
        const uint32x4_t hi_unr = vcgeq_s32(m_hi, vinf);

        const int32x4_t e0 = vbslq_s32(lo_unr, vinf, vaddq_s32(m_lo, ce));
        const int32x4_t e1 = vbslq_s32(hi_unr, vinf, vaddq_s32(m_hi, cc));
        const uint32x4_t p1_e = vcltq_s32(e1, e0);
        const int32x4_t best_e = vbslq_s32(p1_e, e1, e0);
        const int32x4_t lose_e = vbslq_s32(p1_e, e0, e1);
        const uint32x4_t pred_e = vbslq_u32(p1_e, p1, p0);
        const int32x4_t del_e = vbslq_s32(vcgeq_s32(lose_e, vinf), vmax32, vsubq_s32(lose_e, best_e));

        int32x4_t best_o = vinf;
        uint32x4_t pred_o = p0;
        int32x4_t del_o = vmax32;
        if (t < data_steps) {
            const int32x4_t o0 = vbslq_s32(lo_unr, vinf, vaddq_s32(m_lo, cc));
            const int32x4_t o1 = vbslq_s32(hi_unr, vinf, vaddq_s32(m_hi, ce));
            const uint32x4_t p1_o = vcltq_s32(o1, o0);
            best_o = vbslq_s32(p1_o, o1, o0);
            const int32x4_t lose_o = vbslq_s32(p1_o, o0, o1);
            pred_o = vbslq_u32(p1_o, p1, p0);
            del_o = vbslq_s32(vcgeq_s32(lose_o, vinf), vmax32, vsubq_s32(lose_o, best_o));
        }

        const int32x4_t nxt_lo = vzip1q_s32(best_e, best_o);
        const int32x4_t nxt_hi = vzip2q_s32(best_e, best_o);
        const int32x4_t vsub = vdupq_n_s32(vminvq_s32(vminq_s32(nxt_lo, nxt_hi)));

        m_lo = vbslq_s32(vcgeq_s32(nxt_lo, vinf), vinf, vsubq_s32(nxt_lo, vsub));
        m_hi = vbslq_s32(vcgeq_s32(nxt_hi, vinf), vinf, vsubq_s32(nxt_hi, vsub));

        const uint16x8_t pr16 = vcombine_u16(
            vmovn_u32(vzip1q_u32(pred_e, pred_o)),
            vmovn_u32(vzip2q_u32(pred_e, pred_o)));
        vst1_u8(pred_states_out + static_cast<size_t>(t) * 8u, vmovn_u16(pr16));

        vst1q_s32(runner_up_delta + static_cast<size_t>(t) * 8u, vzip1q_s32(del_e, del_o));
        vst1q_s32(runner_up_delta + static_cast<size_t>(t) * 8u + 4u, vzip2q_s32(del_e, del_o));
    }

    vst1q_s32(end_metrics_out, m_lo);
    vst1q_s32(end_metrics_out + 4u, m_hi);
}

static void reverse_bytes_lsb_msb_dotprod(
    const uint8_t *src, uint8_t *dst, size_t byte_count) noexcept {
    size_t i = 0u;
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; i + 16u <= byte_count; i += 16u) {
        vst1q_u8(dst + i, vrbitq_u8(vld1q_u8(src + i)));
    }
    for (; i < byte_count; ++i) {
        dst[i] = bitrev8_scalar(src[i]);
    }
}

} // namespace

extern const WirelessKernelTable kWirelessTableNeonDotprod = {
    &adsb_count_valid_sums_dotprod,
    &ble_demap_p4_q8_dotprod,
    &ble_k4_forward_acs_8_dotprod,
    &reverse_bytes_lsb_msb_dotprod,
};

} // namespace bobcat::wireless

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif

#endif // __aarch64__ || _M_ARM64
namespace bobcat { using bobcat_tu_anchor_wireless_kernels_neon_dotprod = int; }
