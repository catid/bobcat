/*
 * Bobcat (BOBCAT_1.0) — Baseline ARMv8.0-A NEON Kernel Tier for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vara_hf/kernels_common.hpp"
#include <arm_neon.h>

namespace bobcat::vara_hf {

namespace {

static void qrn_scale_tones_neon(
    const int16_t *matched_q12, size_t tones, int32_t winsor_a,
    uint32_t variance_q24, int16_t *out_llrs_q8) noexcept {
    size_t i = 0u;
    if (variance_q24 == 0u) {
        const int16x8_t z = vdupq_n_s16(0);
        #pragma clang loop unroll(disable)
        for (; i + 8u <= tones; i += 8u) {
            vst1q_s16(out_llrs_q8 + i, z);
        }
        for (; i < tones; ++i) {
            out_llrs_q8[i] = 0;
        }
        return;
    }
    if (variance_q24 <= 738u) {
        const int16x8_t cpos = vdupq_n_s16(4096);
        const int16x8_t cneg = vdupq_n_s16(-4096);
        const int16x8_t z = vdupq_n_s16(0);
        #pragma clang loop unroll(disable)
        for (; i + 8u <= tones; i += 8u) {
            const int16x8_t y = vld1q_s16(matched_q12 + i);
            int16x8_t r = vbslq_s16(vcgtq_s16(y, z), cpos, z);
            r = vbslq_s16(vcltq_s16(y, z), cneg, r);
            vst1q_s16(out_llrs_q8 + i, r);
        }
        for (; i < tones; ++i) {
            out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
        }
        return;
    }

    // A tone with magnitude m saturates if m * 1549082005 >= v * 2^21.
    // m * 512 >= v is a conservative sufficient condition. Only skip the
    // exact scaling loop if the entire block, including clipping, qualifies.
    if ((tones & 7u) == 0u && variance_q24 <= 4096u * 512u && winsor_a >= 4096) {
        uint16x8_t least = vdupq_n_u16(32768);
        for (size_t j = 0; j < tones; j += 8) {
            const int16x8_t y = vld1q_s16(matched_q12 + j);
            least = vminq_u16(least, vreinterpretq_u16_s16(vabsq_s16(y)));
        }
        if (static_cast<uint32_t>(vminvq_u16(least)) * 512u >= variance_q24) {
            for (size_t j = 0; j < tones; j += 8) {
                const int16x8_t y = vld1q_s16(matched_q12 + j);
                vst1q_s16(out_llrs_q8 + j, vbslq_s16(vcltzq_s16(y), vdupq_n_s16(-4096),
                                                      vdupq_n_s16(4096)));
            }
            return;
        }
    }

    const uint64_t den = static_cast<uint64_t>(variance_q24) << 9u;
    uint32_t sh = 20u;
    while (sh < 31u && ((uint64_t{1549082005} << (sh + 1u)) / den) < (uint64_t{1} << 32u)) {
        ++sh;
    }
    const uint32_t recip = static_cast<uint32_t>((uint64_t{1549082005} << sh) / den);
    const uint64_t half = uint64_t{1} << (sh - 1u);
    const uint64_t guard_lo = half - 32768u;
    const uint64_t mask_f = (uint64_t{1} << sh) - 1u;
    const int32x4_t va_pos = vdupq_n_s32(winsor_a);
    const int32x4_t va_neg = vdupq_n_s32(-winsor_a);
    const uint32x2_t vrecip = vdup_n_u32(recip);

    #pragma clang loop unroll(disable)
    for (; i + 4u <= tones; i += 4u) {
        const int32x4_t yw = vminq_s32(va_pos, vmaxq_s32(va_neg, vmovl_s16(vld1_s16(matched_q12 + i))));
        const uint32x4_t mag = vreinterpretq_u32_s32(vabsq_s32(yw));
        const uint64x2_t p_lo = vmull_u32(vget_low_u32(mag), vrecip);
        const uint64x2_t p_hi = vmull_u32(vget_high_u32(mag), vrecip);

        const uint64_t u0 = vgetq_lane_u64(p_lo, 0);
        const uint64_t u1 = vgetq_lane_u64(p_lo, 1);
        const uint64_t u2 = vgetq_lane_u64(p_hi, 0);
        const uint64_t u3 = vgetq_lane_u64(p_hi, 1);
        const uint64_t f0 = u0 & mask_f;
        const uint64_t f1 = u1 & mask_f;
        const uint64_t f2 = u2 & mask_f;
        const uint64_t f3 = u3 & mask_f;

        if (((f0 - guard_lo) <= 32768u) || ((f1 - guard_lo) <= 32768u) ||
            ((f2 - guard_lo) <= 32768u) || ((f3 - guard_lo) <= 32768u)) {
            for (size_t k = 0u; k < 4u; ++k) {
                out_llrs_q8[i + k] = qrn_scale_one_scalar(matched_q12[i + k], winsor_a, variance_q24);
            }
            continue;
        }

        uint32x4_t qv = vdupq_n_u32(0);
        qv = vsetq_lane_u32(static_cast<uint32_t>((u0 >> sh) + (f0 > half ? 1u : 0u)), qv, 0);
        qv = vsetq_lane_u32(static_cast<uint32_t>((u1 >> sh) + (f1 > half ? 1u : 0u)), qv, 1);
        qv = vsetq_lane_u32(static_cast<uint32_t>((u2 >> sh) + (f2 > half ? 1u : 0u)), qv, 2);
        qv = vsetq_lane_u32(static_cast<uint32_t>((u3 >> sh) + (f3 > half ? 1u : 0u)), qv, 3);
        const int32x4_t qc = vminq_s32(vreinterpretq_s32_u32(qv), vdupq_n_s32(4096));
        const uint32x4_t is_neg = vcltq_s32(yw, vdupq_n_s32(0));
        const uint32x4_t is_zero = vceqq_s32(yw, vdupq_n_s32(0));
        int32x4_t signed_q = vbslq_s32(is_neg, vnegq_s32(qc), qc);
        signed_q = vbslq_s32(is_zero, vdupq_n_s32(0), signed_q);
        vst1_s16(out_llrs_q8 + i, vmovn_s32(signed_q));
    }
    for (; i < tones; ++i) {
        out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
    }
}

// The second four butterflies exchange the two branch costs. Build the
// byte selectors once and keep both origin and predecessor data in bytes.
struct WavaShuffles {
    uint8_t bytes[16][16]{};
    constexpr WavaShuffles() {
        for (unsigned h = 0; h < 128; h += 8) {
            for (unsigned i = 0; i < 16; ++i) {
                bytes[h / 8][i] = 4 * kWavaK9Br0[h + i / 4] + i % 4;
            }
        }
    }
};
alignas(64) static constexpr WavaShuffles kWavaShuffles{};
static_assert([] {
    for (unsigned h = 0; h < 128; ++h) {
        if (kWavaK9Br0[h ^ 4] != (kWavaK9Br0[h] ^ 3) ||
            kWavaK9Br0[h ^ 2] != (kWavaK9Br0[h] ^ 3)) return false;
    }
    return true;
}());

static inline uint16x8_t wava_four(
    const int32_t *prev, int32_t *next, int32x4_t cost, int32x4_t comp) noexcept {
    const int32x4_t a = vld1q_s32(prev);
    const int32x4_t b = vld1q_s32(prev + 128);
    const int32x4_t e0 = vaddq_s32(a, cost), e1 = vaddq_s32(b, comp);
    const int32x4_t o0 = vaddq_s32(a, comp), o1 = vaddq_s32(b, cost);
    const int32x4_t even = vminq_s32(e0, e1), odd = vminq_s32(o0, o1);
    vst1q_s32(next, vzip1q_s32(even, odd));
    vst1q_s32(next + 4, vzip2q_s32(even, odd));
    // Strict comparisons keep the lower predecessor on a tie.
    return vcombine_u16(vmovn_u32(vcltq_s32(e1, e0)), vmovn_u32(vcltq_s32(o1, o0)));
}

static void wava_k9_step_256_neon(
    const int32_t *prev_metric, const uint8_t *prev_origin, const int32_t *bm4,
    int32_t *next_metric, uint8_t *next_origin, uint8_t *pred_state_out) noexcept {
    const uint8x16_t bm = vreinterpretq_u8_s32(vld1q_s32(bm4));
    const uint8x16_t base = {0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7};
    #pragma clang loop unroll(disable)
    for (uint32_t h = 0; h < 128; h += 8) {
        const int32x4_t cost = vreinterpretq_s32_u8(
            vqtbl1q_u8(bm, vld1q_u8(kWavaShuffles.bytes[h / 8])));
        const int32x4_t comp = vextq_s32(cost, cost, 2);
        const uint16x8_t lo = wava_four(prev_metric + h, next_metric + 2*h, cost, comp);
        const uint16x8_t hi = wava_four(prev_metric + h + 4, next_metric + 2*h + 8, comp, cost);
        const uint8x16_t masks = vuzp1q_u8(vreinterpretq_u8_u16(lo), vreinterpretq_u8_u16(hi));
        const uint8x16_t order = {0,4,1,5,2,6,3,7,8,12,9,13,10,14,11,15};
        const uint8x16_t pick = vqtbl1q_u8(masks, order);
        const uint8x16_t origins = vcombine_u8(vld1_u8(prev_origin + h),
                                              vld1_u8(prev_origin + h + 128));
        const uint8x16_t pred = vorrq_u8(vaddq_u8(base, vdupq_n_u8(h)),
                                        vandq_u8(pick, vdupq_n_u8(128)));
        vst1q_u8(next_origin + 2*h, vbslq_u8(pick, vzip2q_u8(origins, origins),
                                                   vzip1q_u8(origins, origins)));
        vst1q_u8(pred_state_out + 2*h, pred);
    }
}

[[maybe_unused]] __attribute__((noinline))
static void wava_k9_pass_64_neon(
    int32_t *m_buf0, int32_t *m_buf1, uint8_t *o_buf0, uint8_t *o_buf1,
    const int32_t (*bm4_64)[4], uint8_t (*pred_64)[256]) noexcept {
    int32_t *cm = m_buf0;
    int32_t *nm = m_buf1;
    uint8_t *co = o_buf0;
    uint8_t *no = o_buf1;
    for (uint32_t t = 0u; t < 64u; ++t) {
        wava_k9_step_256_neon(cm, co, bm4_64[t], nm, no, pred_64[t]);
        int32_t *tm = cm; cm = nm; nm = tm;
        uint8_t *to = co; co = no; no = to;
    }
}

static void qc_ldpc_row_deg4_neon(
    int16_t *v0, int16_t *v1, int16_t *v2, int16_t *v3,
    int8_t *m0, int8_t *m1, int8_t *m2, int8_t *m3, uint32_t Z) noexcept {
    const int16x8_t c127 = vdupq_n_s16(127);
    const int16x8_t c7 = vdupq_n_s16(7);
    const int16x8_t z = vdupq_n_s16(0);

    #pragma clang loop unroll(disable)
    for (uint32_t t = 0u; t < Z; t += 8u) {
        const int16x8_t u0 = vsubq_s16(vld1q_s16(v0 + t), vmovl_s8(vld1_s8(m0 + t)));
        const int16x8_t u1 = vsubq_s16(vld1q_s16(v1 + t), vmovl_s8(vld1_s8(m1 + t)));
        const int16x8_t u2 = vsubq_s16(vld1q_s16(v2 + t), vmovl_s8(vld1_s8(m2 + t)));
        const int16x8_t u3 = vsubq_s16(vld1q_s16(v3 + t), vmovl_s8(vld1_s8(m3 + t)));

        const int16x8_t a0 = vminq_s16(vabsq_s16(u0), c127);
        const int16x8_t a1 = vminq_s16(vabsq_s16(u1), c127);
        const int16x8_t a2 = vminq_s16(vabsq_s16(u2), c127);
        const int16x8_t a3 = vminq_s16(vabsq_s16(u3), c127);

        int16x8_t min1 = vminq_s16(a0, a1);
        int16x8_t min2 = vmaxq_s16(a0, a1);
        min2 = vminq_s16(min2, vmaxq_s16(min1, a2));
        min1 = vminq_s16(min1, a2);
        min2 = vminq_s16(min2, vmaxq_s16(min1, a3));
        min1 = vminq_s16(min1, a3);

        const uint16x8_t sx = veorq_u16(
            veorq_u16(vcltq_s16(u0, z), vcltq_s16(u1, z)),
            veorq_u16(vcltq_s16(u2, z), vcltq_s16(u3, z)));

        auto emit = [&](int16_t *vp, int8_t *mp, int16x8_t ue, int16x8_t ae) noexcept {
            const int16x8_t mo = vbslq_s16(vceqq_s16(ae, min1), min2, min1);
            const int16x8_t sc = vshrq_n_s16(vmulq_s16(mo, c7), 3);
            const uint16x8_t out_neg = veorq_u16(sx, vcltq_s16(ue, z));
            const int16x8_t nm = vbslq_s16(out_neg, vnegq_s16(sc), sc);
            vst1_s8(mp, vmovn_s16(nm));
            vst1q_s16(vp, vaddq_s16(ue, nm));
        };
        emit(v0 + t, m0 + t, u0, a0);
        emit(v1 + t, m1 + t, u1, a1);
        emit(v2 + t, m2 + t, u2, a2);
        emit(v3 + t, m3 + t, u3, a3);
    }
}

[[maybe_unused]] __attribute__((noinline))
static void qc_ldpc_row_deg5_neon(
    int16_t *v0, int16_t *v1, int16_t *v2, int16_t *v3, int16_t *v4,
    int8_t *m0, int8_t *m1, int8_t *m2, int8_t *m3, int8_t *m4, uint32_t Z) noexcept {
    const int16x8_t c127 = vdupq_n_s16(127);
    const int16x8_t c7 = vdupq_n_s16(7);
    const int16x8_t z = vdupq_n_s16(0);

    #pragma clang loop unroll(disable)
    for (uint32_t t = 0u; t < Z; t += 8u) {
        const int16x8_t u0 = vsubq_s16(vld1q_s16(v0 + t), vmovl_s8(vld1_s8(m0 + t)));
        const int16x8_t u1 = vsubq_s16(vld1q_s16(v1 + t), vmovl_s8(vld1_s8(m1 + t)));
        const int16x8_t u2 = vsubq_s16(vld1q_s16(v2 + t), vmovl_s8(vld1_s8(m2 + t)));
        const int16x8_t u3 = vsubq_s16(vld1q_s16(v3 + t), vmovl_s8(vld1_s8(m3 + t)));
        const int16x8_t u4 = vsubq_s16(vld1q_s16(v4 + t), vmovl_s8(vld1_s8(m4 + t)));

        int16x8_t min1 = vminq_s16(vminq_s16(vabsq_s16(u0), c127), vminq_s16(vabsq_s16(u1), c127));
        int16x8_t min2 = vmaxq_s16(vminq_s16(vabsq_s16(u0), c127), vminq_s16(vabsq_s16(u1), c127));
        {
            const int16x8_t a2 = vminq_s16(vabsq_s16(u2), c127);
            min2 = vminq_s16(min2, vmaxq_s16(min1, a2));
            min1 = vminq_s16(min1, a2);
        }
        {
            const int16x8_t a3 = vminq_s16(vabsq_s16(u3), c127);
            min2 = vminq_s16(min2, vmaxq_s16(min1, a3));
            min1 = vminq_s16(min1, a3);
        }
        {
            const int16x8_t a4 = vminq_s16(vabsq_s16(u4), c127);
            min2 = vminq_s16(min2, vmaxq_s16(min1, a4));
            min1 = vminq_s16(min1, a4);
        }

        const uint16x8_t sx = veorq_u16(
            veorq_u16(veorq_u16(vcltq_s16(u0, z), vcltq_s16(u1, z)),
                      veorq_u16(vcltq_s16(u2, z), vcltq_s16(u3, z))),
            vcltq_s16(u4, z));

        auto emit = [&](int16_t *vp, int8_t *mp, int16x8_t ue) noexcept {
            const int16x8_t ae = vminq_s16(vabsq_s16(ue), c127);
            const int16x8_t mo = vbslq_s16(vceqq_s16(ae, min1), min2, min1);
            const int16x8_t sc = vshrq_n_s16(vmulq_s16(mo, c7), 3);
            const uint16x8_t out_neg = veorq_u16(sx, vcltq_s16(ue, z));
            const int16x8_t nm = vbslq_s16(out_neg, vnegq_s16(sc), sc);
            vst1_s8(mp, vmovn_s16(nm));
            vst1q_s16(vp, vaddq_s16(ue, nm));
        };
        emit(v0 + t, m0 + t, u0);
        emit(v1 + t, m1 + t, u1);
        emit(v2 + t, m2 + t, u2);
        emit(v3 + t, m3 + t, u3);
        emit(v4 + t, m4 + t, u4);
    }
}

static void qc_ldpc_row_minsum_neon(
    int16_t * const *var_ptrs, int8_t * const *msg_ptrs, uint32_t deg, uint32_t Z) noexcept {
    if (deg == 5u) {
        qc_ldpc_row_deg5_neon(
            var_ptrs[0], var_ptrs[1], var_ptrs[2], var_ptrs[3], var_ptrs[4],
            msg_ptrs[0], msg_ptrs[1], msg_ptrs[2], msg_ptrs[3], msg_ptrs[4], Z);
    } else {
        qc_ldpc_row_deg4_neon(
            var_ptrs[0], var_ptrs[1], var_ptrs[2], var_ptrs[3],
            msg_ptrs[0], msg_ptrs[1], msg_ptrs[2], msg_ptrs[3], Z);
    }
}

static int64_t dot_codeword_llr_q8_neon(
    const uint8_t *codeword_msb, const int32_t *llr_sums_q8, size_t bit_count) noexcept {
    static const uint32_t kMaskHi4[4] = { 0x80u, 0x40u, 0x20u, 0x10u };
    static const uint32_t kMaskLo4[4] = { 0x08u, 0x04u, 0x02u, 0x01u };
    const uint32x4_t m_hi = vld1q_u32(kMaskHi4);
    const uint32x4_t m_lo = vld1q_u32(kMaskLo4);
    int64x2_t acc = vdupq_n_s64(0);
    const size_t full_bytes = bit_count >> 3u;

    #pragma clang loop unroll(disable)
    for (size_t bi = 0u; bi < full_bytes; ++bi) {
        const uint32x4_t bv = vdupq_n_u32(static_cast<uint32_t>(codeword_msb[bi]));
        const int32x4_t l0 = vld1q_s32(llr_sums_q8 + (bi << 3u));
        const int32x4_t l1 = vld1q_s32(llr_sums_q8 + (bi << 3u) + 4u);
        const int32x4_t n0 = vbslq_s32(vtstq_u32(bv, m_hi), vnegq_s32(l0), l0);
        const int32x4_t n1 = vbslq_s32(vtstq_u32(bv, m_lo), vnegq_s32(l1), l1);
        acc = vpadalq_s32(acc, vaddq_s32(n0, n1));
    }

    int64_t total = vgetq_lane_s64(acc, 0) + vgetq_lane_s64(acc, 1);
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        const uint32_t bit = (static_cast<uint32_t>(codeword_msb[i >> 3u]) >> (7u - static_cast<uint32_t>(i & 7u))) & 1u;
        const int32_t v = llr_sums_q8[i];
        total += (bit != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
    }
    return total;
}

} // namespace

extern const VaraKernelTable kVaraTableNeonV80 = {
    &qrn_scale_tones_neon,
    &wava_k9_pass_64_neon,
    &qc_ldpc_row_minsum_neon,
    &dot_codeword_llr_q8_neon,
};

} // namespace bobcat::vara_hf
