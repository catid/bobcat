/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Baseline ARMv8.0-A NEON Kernel Tier for Gated Wireless
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__aarch64__) || defined(_M_ARM64)
#include "wireless/kernels_common.hpp"
#include <arm_neon.h>

namespace bobcat::wireless {

namespace {

static uint32_t adsb_count_valid_sums_neon(
    const int16_t *sums_q12, uint32_t burst_start, uint32_t burst_bits) noexcept {
    const uint16x8_t lo = vdupq_n_u16(2048);
    const uint16x8_t width = vdupq_n_u16(6144 - 2048);
    uint16x8_t acc = vdupq_n_u16(0);
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t i = 0u; i < 112u; i += 8u) {
        // Subtract modulo 2^16 so values below the interval wrap above width.
        const uint16x8_t v = vreinterpretq_u16_s16(vld1q_s16(sums_q12 + i));
        const uint16x8_t m = vcleq_u16(vsubq_u16(v, lo), width);
        acc = vsubq_u16(acc, m); // m is 0xFFFF (-1) when true -> subtracting -1 adds +1!
    }
    uint32_t good = static_cast<uint32_t>(vaddvq_u16(acc));
    for (uint32_t i = 0u; i < burst_bits; ++i) {
        const int16_t v = sums_q12[burst_start + i];
        if (v >= 2048 && v <= 6144) {
            --good;
        }
    }
    return good;
}

static void ble_demap_p4_q8_neon(
    const int16_t *chip_llrs_q8, size_t coded_count, int32_t *out_coded_q8) noexcept {
    size_t i = 0u;
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; i + 4u <= coded_count; i += 4u) {
        // Widen the pairs before subtracting so INT16_MIN is exact too.
        const int16_t *p = chip_llrs_q8 + (i << 2u);
        const int32x4_t a = vpaddlq_s16(vld1q_s16(p));
        const int32x4_t b = vpaddlq_s16(vld1q_s16(p + 8u));
        vst1q_s32(out_coded_q8 + i, vsubq_s32(vuzp1q_s32(a, b), vuzp2q_s32(a, b)));
    }
    for (; i < coded_count; ++i) {
        const int16_t *p = chip_llrs_q8 + (i << 2u);
        out_coded_q8[i] = static_cast<int32_t>(p[0]) + p[1] - p[2] - p[3];
    }
}

static void ble_k4_forward_acs_8_neon(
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

        const int32x4_t cc = vextq_s32(ce, ce, 2);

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

static void reverse_bytes_lsb_msb_neon(
    const uint8_t *src, uint8_t *dst, size_t byte_count) noexcept {
    // ARMv8.0-A baseline NEON has hardware 1-cycle per-byte bit-reversal instruction: vrbitq_u8!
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

extern const WirelessKernelTable kWirelessTableNeonV80 = {
    &adsb_count_valid_sums_neon,
    &ble_demap_p4_q8_neon,
    &ble_k4_forward_acs_8_neon,
    &reverse_bytes_lsb_msb_neon,
};

} // namespace bobcat::wireless
#endif
namespace bobcat { using bobcat_tu_anchor_wireless_kernels_neon_v80 = int; }
