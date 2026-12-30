namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Baseline ARMv8.0-A NEON Kernel Tier for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vara_hf/kernels_common.hpp"
#include <arm_neon.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes,dotprod"))), apply_to=function)
#endif

namespace bobcat::vara_hf {

namespace k_neon_dotprod {
namespace {

static void qrn_scale_tones_neon(
    const int16_t *matched_q12, size_t tones, int32_t winsor_a,
    uint32_t variance_q24, int16_t *out_llrs_q8) noexcept {
    size_t i = 0u;
    if (variance_q24 == 0u) {
        const int16x8_t z = vdupq_n_s16(0);
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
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
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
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
    // m * 512 >= v suffices even after clipping under the guard below.
    // Keep four vectors live until the minimum proves the whole block
    // saturates. On the first miss, scale the remaining suffix exactly.
    if ((tones & 7u) == 0u && variance_q24 <= 4096u * 512u && winsor_a >= 4096) {
        const auto magnitude = [](int16x8_t x) {
            return vreinterpretq_u16_s16(vabsq_s16(x));
        };
        const auto saturated = [](int16x8_t x) {
            return vbslq_s16(vcltzq_s16(x), vdupq_n_s16(-4096), vdupq_n_s16(4096));
        };
        for (; i + 32 <= tones; i += 32) {
            const int16x8x4_t y = vld1q_s16_x4(matched_q12 + i);
            const uint16x8_t a = vminq_u16(magnitude(y.val[0]), magnitude(y.val[1]));
            const uint16x8_t b = vminq_u16(magnitude(y.val[2]), magnitude(y.val[3]));
            if (vminvq_u16(vminq_u16(a, b)) * 512u < variance_q24) break;
            for (unsigned k = 0; k < 4; ++k) {
                vst1q_s16(out_llrs_q8 + i + 8 * k, saturated(y.val[k]));
            }
        }
        if (i == tones) return;
        // A short remainder has one to three complete vectors.
        if (i + 32 > tones) {
            uint16x8_t least = vdupq_n_u16(32768);
            for (size_t j = i; j < tones; j += 8) {
                least = vminq_u16(least, magnitude(vld1q_s16(matched_q12 + j)));
            }
            if (vminvq_u16(least) * 512u >= variance_q24) {
                for (; i < tones; i += 8) {
                    vst1q_s16(out_llrs_q8 + i, saturated(vld1q_s16(matched_q12 + i)));
                }
                return;
            }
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

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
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

// Each group of Width indices selects a complete branch metric.
template<unsigned Width>
struct WavaIndices {
    uint8_t bytes[128 * Width]{};
    constexpr WavaIndices() {
        for (unsigned i = 0; i < 128 * Width; ++i) {
            bytes[i] = static_cast<uint8_t>(Width * kWavaK9Br0[i / Width] + i % Width);
        }
    }
};

// The second four butterflies exchange the two branch costs. Build the
// byte selectors once and keep both origin and predecessor data in bytes.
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
    alignas(16) static constexpr WavaIndices<4> indices;
    const uint8x16_t bm = vreinterpretq_u8_s32(vld1q_s32(bm4));
    const uint8x16_t base = {0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7};
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t h = 0; h < 128; h += 8) {
        const int32x4_t cost = vreinterpretq_s32_u8(
            vqtbl1q_u8(bm, vld1q_u8(indices.bytes + 4 * h)));
        const int32x4_t comp = vextq_s32(cost, cost, 2);
        const uint16x8_t lo = wava_four(prev_metric + h, next_metric + 2 * h, cost, comp);
        const uint16x8_t hi = wava_four(prev_metric + h + 4, next_metric + 2 * h + 8, comp, cost);
        const uint8x16_t masks = vuzp1q_u8(vreinterpretq_u8_u16(lo), vreinterpretq_u8_u16(hi));
        const uint8x16_t order = {0,4,1,5,2,6,3,7,8,12,9,13,10,14,11,15};
        const uint8x16_t pick = vqtbl1q_u8(masks, order);
        const uint8x16_t origins = vcombine_u8(vld1_u8(prev_origin + h),
                                              vld1_u8(prev_origin + h + 128));
        const uint8x16_t pred = vorrq_u8(vaddq_u8(base, vdupq_n_u8(static_cast<uint8_t>(h))),
                                        vandq_u8(pick, vdupq_n_u8(128)));
        vst1q_u8(next_origin + 2 * h, vbslq_u8(pick, vzip2q_u8(origins, origins),
                                                   vzip1q_u8(origins, origins)));
        vst1q_u8(pred_state_out + 2 * h, pred);
    }
}

// Small integer alphabets allow 16 butterflies per vector. With a
// spread of at most eight branch costs, subtract the minimum every
// sixteen steps to keep each candidate below 24 * max_branch + 1.
static void wava_byte_pass(
    int32_t *m0, int32_t *m1, uint8_t *o0, uint8_t *o1,
    const int32_t (*bm)[4], uint8_t (*pred)[256]) noexcept {
    uint32_t offset = 0;
    uint8_t *cur = reinterpret_cast<uint8_t *>(m0);
    uint8_t *next = reinterpret_cast<uint8_t *>(m1);
    #if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC unroll 1
    #endif
    for (unsigned s = 0; s < 256; s += 16) {
        const int16x8_t a = vmovn_high_s32(vmovn_s32(vld1q_s32(m0 + s)), vld1q_s32(m0 + s + 4));
        const int16x8_t b = vmovn_high_s32(vmovn_s32(vld1q_s32(m0 + s + 8)), vld1q_s32(m0 + s + 12));
        vst1q_u8(cur + s, vreinterpretq_u8_s8(vmovn_high_s16(vmovn_s16(a), b)));
    }
    static constexpr uint8_t base[16] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    for (unsigned t = 0; t < 64; ++t) {
        const uint8x16_t table = vreinterpretq_u8_s32(vld1q_s32(bm[t]));
        const bool normalize = (t % 16 == 15 && t != 63);
        uint8x16_t floor = vdupq_n_u8(255);
        // The K=9 polynomials give just two distinct 16-label groups.
        const uint8x16_t idx = vshlq_n_u8(vld1q_u8(kWavaK9Br0), 2);
        const uint8x16_t a0 = vqtbl1q_u8(table, idx);
        const uint8x16_t b0 = vqtbl1q_u8(table, veorq_u8(idx, vdupq_n_u8(12)));
        const uint8x16_t a1 = vrev16q_u8(a0);
        const uint8x16_t b1 = vrev16q_u8(b0);
        auto group = [&](unsigned h, uint8x16_t a, uint8x16_t b) {
            const uint8x16_t states = vaddq_u8(vld1q_u8(base), vdupq_n_u8(static_cast<uint8_t>(h)));
            const uint8x16_t x = vld1q_u8(cur + h), y = vld1q_u8(cur + h + 128);
            const uint8x16_t e0 = vaddq_u8(x, a), e1 = vaddq_u8(y, b);
            const uint8x16_t d0 = vaddq_u8(x, b), d1 = vaddq_u8(y, a);
            const uint8x16_t em = vcltq_u8(e1, e0), om = vcltq_u8(d1, d0);
            const uint8x16_t u = vld1q_u8(o0 + h), v = vld1q_u8(o0 + h + 128);
            const uint8x16_t upper = vorrq_u8(states, vdupq_n_u8(128));
            const uint8x16_t even = vminq_u8(e0, e1), odd = vminq_u8(d0, d1);
            if (normalize) floor = vminq_u8(floor, vminq_u8(even, odd));
            auto interleave = [](uint8_t *dst, uint8x16_t e, uint8x16_t d) {
                vst1q_u8(dst, vzip1q_u8(e, d));
                vst1q_u8(dst + 16, vzip2q_u8(e, d));
            };
            interleave(next + 2 * h, even, odd);
            interleave(o1 + 2 * h, vbslq_u8(em, v, u), vbslq_u8(om, v, u));
            interleave(pred[t] + 2 * h, vbslq_u8(em, upper, states), vbslq_u8(om, upper, states));
        };
        #if defined(__GNUC__) && !defined(__clang__)
        #pragma GCC unroll 1
        #endif
        for (unsigned h = 0; h < 64; h += 32) {
            group(h, a0, b0);
            group(h + 16, a1, b1);
            group(h + 64, a1, b1);
            group(h + 80, a0, b0);
        }
        if (normalize) {
            const uint8_t shift = vminvq_u8(floor);
            offset += shift;
            for (unsigned i = 0; i < 256; i += 16) {
                vst1q_u8(next + i, vsubq_u8(vld1q_u8(next + i), vdupq_n_u8(shift)));
            }
        }
        uint8_t *tmp = cur; cur = next; next = tmp;
        tmp = o0; o0 = o1; o1 = tmp;
    }
    for (unsigned r = 0; r < 2; ++r) {
        int32_t *m = r ? m1 : m0;
        for (int i = 248; i >= 0; i -= 8) {
            const uint16x8_t v = vmovl_u8(vld1_u8(reinterpret_cast<uint8_t *>(m) + i));
            const uint32x4_t bias = vdupq_n_u32(offset);
            vst1q_s32(m + i, vreinterpretq_s32_u32(vaddw_u16(bias, vget_low_u16(v))));
            vst1q_s32(m + i + 4, vreinterpretq_s32_u32(vaddw_high_u16(bias, v)));
        }
    }
}

// After eight steps every state is reachable from any starting state.
// Thus the metric spread is at most 8 * max_branch. Subtracting the
// minimum every four steps bounds all candidate sums by 12 * max_branch.
// Reject wider inputs before packing either buffer. All branch costs are
// nonnegative, and the full-width pass remains available for any scale.
static bool wava_narrow(
    int32_t *m0, int32_t *m1, uint8_t *o0, uint8_t *o1,
    const int32_t (*bm)[4], uint8_t (*pred)[256]) noexcept {
    uint32x4_t max_cost = vdupq_n_u32(0);
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (unsigned t = 0; t < 64; ++t) {
        const uint32x4_t costs = vreinterpretq_u32_s32(vld1q_s32(bm[t]));
        max_cost = vmaxq_u32(max_cost, costs);
    }
    const uint32_t bound = vmaxvq_u32(max_cost);
    if (bound > 65535u / 12u) return false;
    int32x4_t lo = vld1q_s32(m0), hi = lo;
    for (unsigned i = 4; i < 256; i += 4) {
        const int32x4_t x = vld1q_s32(m0 + i);
        lo = vminq_s32(lo, x);
        hi = vmaxq_s32(hi, x);
    }
    int32_t offset = vminvq_s32(lo);
    const int32_t peak = vmaxvq_s32(hi);
    if (offset < 0) return false;
    if (peak - offset > static_cast<int32_t>(8u * bound)) return false;
    if (bound <= 255u / 24u && peak <= 255 - static_cast<int32_t>(16u * bound)) {
        wava_byte_pass(m0, m1, o0, o1, bm, pred);
        return true;
    }
    // Until step eight the incoming spread can grow by another eight
    // branch costs, even with the intermediate subtraction at step four.
    if (static_cast<uint32_t>(peak - offset) + 8u * bound > 65535u) return false;
    // Pack two 16-bit costs per scratch word, without type-punning.
    for (unsigned i = 0; i < 256; i += 8) {
        const int32x4_t a = vsubq_s32(vld1q_s32(m0 + i), vdupq_n_s32(offset));
        const int32x4_t b = vsubq_s32(vld1q_s32(m0 + i + 4), vdupq_n_s32(offset));
        vst1q_s32(m0 + i / 2, vreinterpretq_s32_s16(vmovn_high_s32(vmovn_s32(a), b)));
    }
    alignas(16) static constexpr WavaIndices<2> indices;
    static constexpr uint8_t base[8] = {0,1,2,3,4,5,6,7};
    int32_t *cur = m0, *next = m1;
    for (unsigned t = 0; t < 64; ++t) {
        const uint16x4_t costs = vmovn_u32(vreinterpretq_u32_s32(vld1q_s32(bm[t])));
        const uint8x16_t tbl = vreinterpretq_u8_u16(vcombine_u16(costs, vrev64_u16(costs)));
        uint8x8_t states = vld1_u8(base);
        const bool normalize = (t % 4 == 3 && t != 63);
        uint16x8_t floor = vdupq_n_u16(65535);
        for (unsigned h = 0; h < 128; h += 8) {
            const uint8x16_t idx = vld1q_u8(indices.bytes + 2 * h);
            const uint16x8_t a = vreinterpretq_u16_u8(vqtbl1q_u8(tbl, idx));
            const uint16x8_t b = vreinterpretq_u16_u8(vqtbl1q_u8(tbl, vaddq_u8(idx, vdupq_n_u8(8))));
            const uint16x8_t x = vreinterpretq_u16_s32(vld1q_s32(cur + h / 2));
            const uint16x8_t y = vreinterpretq_u16_s32(vld1q_s32(cur + h / 2 + 64));
            const uint16x8_t e0 = vaddq_u16(x, a), e1 = vaddq_u16(y, b);
            const uint16x8_t d0 = vaddq_u16(x, b), d1 = vaddq_u16(y, a);
            const uint16x8_t even = vminq_u16(e0, e1), odd = vminq_u16(d0, d1);
            if (normalize) floor = vminq_u16(floor, vminq_u16(even, odd));
            vst1q_s32(next + h, vreinterpretq_s32_u16(vzip1q_u16(even, odd)));
            vst1q_s32(next + h + 4, vreinterpretq_s32_u16(vzip2q_u16(even, odd)));
            const uint8x8_t em = vmovn_u16(vcltq_u16(e1, e0));
            const uint8x8_t om = vmovn_u16(vcltq_u16(d1, d0));
            const uint8x8_t u = vld1_u8(o0 + h), v = vld1_u8(o0 + h + 128);
            vst2_u8(o1 + 2 * h, (uint8x8x2_t{{vbsl_u8(em, v, u), vbsl_u8(om, v, u)}}));
            const uint8x8_t upper = vorr_u8(states, vdup_n_u8(128));
            vst2_u8(pred[t] + 2 * h, (uint8x8x2_t{{vbsl_u8(em, upper, states), vbsl_u8(om, upper, states)}}));
            states = vadd_u8(states, vdup_n_u8(8));
        }
        if (normalize) {
            const uint16_t shift = vminvq_u16(floor);
            offset += shift;
            if (shift) {
                for (unsigned i = 0; i < 128; i += 4) {
                    const uint16x8_t v = vreinterpretq_u16_s32(vld1q_s32(next + i));
                    vst1q_s32(next + i, vreinterpretq_s32_u16(vsubq_u16(v, vdupq_n_u16(shift))));
                }
            }
        }
        int32_t *tmp = cur; cur = next; next = tmp;
        uint8_t *orig = o0; o0 = o1; o1 = orig;
    }
    // Both final rows have the same offset (last normalization at step 60).
    for (unsigned r = 0; r < 2; ++r) {
        int32_t *m = r ? m1 : m0;
        for (int i = 248; i >= 0; i -= 8) {
            const uint16x8_t v = vreinterpretq_u16_s32(vld1q_s32(m + i / 2));
            const uint32x4_t bias = vdupq_n_u32(static_cast<uint32_t>(offset));
            vst1q_s32(m + i, vreinterpretq_s32_u32(vaddw_u16(bias, vget_low_u16(v))));
            vst1q_s32(m + i + 4, vreinterpretq_s32_u32(vaddw_high_u16(bias, v)));
        }
    }
    return true;
}

[[maybe_unused]] BOBCAT_NOINLINE
static void wava_k9_pass_64_neon(
    int32_t *m_buf0, int32_t *m_buf1, uint8_t *o_buf0, uint8_t *o_buf1,
    const int32_t (*bm4_64)[4], uint8_t (*pred_64)[256]) noexcept {
    if (wava_narrow(m_buf0, m_buf1, o_buf0, o_buf1, bm4_64, pred_64)) return;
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
    int16_t *v0, int16_t *lane_word_1, int16_t *lane_word_2, int16_t *v3,
    int8_t *m0, int8_t *m1, int8_t *m2, int8_t *m3, uint32_t Z) noexcept {
    const int16x8_t c127 = vdupq_n_s16(127);
    const int16x8_t c7 = vdupq_n_s16(7);
    const int16x8_t z = vdupq_n_s16(0);

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t t = 0u; t < Z; t += 8u) {
        const int16x8_t u0 = vsubq_s16(vld1q_s16(v0 + t), vmovl_s8(vld1_s8(m0 + t)));
        const int16x8_t u1 = vsubq_s16(vld1q_s16(lane_word_1 + t), vmovl_s8(vld1_s8(m1 + t)));
        const int16x8_t u2 = vsubq_s16(vld1q_s16(lane_word_2 + t), vmovl_s8(vld1_s8(m2 + t)));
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
        emit(lane_word_1 + t, m1 + t, u1, a1);
        emit(lane_word_2 + t, m2 + t, u2, a2);
        emit(v3 + t, m3 + t, u3, a3);
    }
}

[[maybe_unused]] BOBCAT_NOINLINE
static void qc_ldpc_row_deg5_neon(
    int16_t *v0, int16_t *lane_word_1, int16_t *lane_word_2, int16_t *v3, int16_t *v4,
    int8_t *m0, int8_t *m1, int8_t *m2, int8_t *m3, int8_t *m4, uint32_t Z) noexcept {
    const int16x8_t c127 = vdupq_n_s16(127);
    const int16x8_t c7 = vdupq_n_s16(7);
    const int16x8_t z = vdupq_n_s16(0);

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t t = 0u; t < Z; t += 8u) {
        const int16x8_t u0 = vsubq_s16(vld1q_s16(v0 + t), vmovl_s8(vld1_s8(m0 + t)));
        const int16x8_t u1 = vsubq_s16(vld1q_s16(lane_word_1 + t), vmovl_s8(vld1_s8(m1 + t)));
        const int16x8_t u2 = vsubq_s16(vld1q_s16(lane_word_2 + t), vmovl_s8(vld1_s8(m2 + t)));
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
        emit(lane_word_1 + t, m1 + t, u1);
        emit(lane_word_2 + t, m2 + t, u2);
        emit(v3 + t, m3 + t, u3);
        emit(v4 + t, m4 + t, u4);
    }
}

static void qc_ldpc_row_minsum_neon(
    int16_t * const *var_ptrs, int8_t * const *msg_ptrs, uint32_t deg, uint32_t Z) noexcept {
    const uint32_t z_vec = Z & ~uint32_t{7u};
    if (z_vec > 0u) {
        if (deg == 5u) {
            qc_ldpc_row_deg5_neon(
                var_ptrs[0], var_ptrs[1], var_ptrs[2], var_ptrs[3], var_ptrs[4],
                msg_ptrs[0], msg_ptrs[1], msg_ptrs[2], msg_ptrs[3], msg_ptrs[4], z_vec);
        } else {
            qc_ldpc_row_deg4_neon(
                var_ptrs[0], var_ptrs[1], var_ptrs[2], var_ptrs[3],
                msg_ptrs[0], msg_ptrs[1], msg_ptrs[2], msg_ptrs[3], z_vec);
        }
    }
    if (z_vec < Z) {
        qc_ldpc_row_minsum_scalar_impl(var_ptrs, msg_ptrs, deg, Z, z_vec);
    }
}

static int64_t dot_codeword_llr_q8_neon(
    const uint8_t *codeword_msb, const int32_t *llr_sums_q8, size_t bit_count) noexcept {
    static constexpr uint8_t kBitPosMsb8[16] = {
        0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u,
        0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u
    };
    const uint8x16_t bmask = vld1q_u8(kBitPosMsb8);
    const int8x16_t pos1 = vdupq_n_s8(1);
    const int8x16_t neg1 = vdupq_n_s8(-1);
    const int8x16_t bias80 = vdupq_n_s8(static_cast<int8_t>(-128));
    const uint32x4_t bias32k = vdupq_n_u32(32768u);
    const uint32x4_t lim64k = vdupq_n_u32(65535u);
    const int32x4_t z32 = vdupq_n_s32(0);

    int64_t total = 0;
    size_t i = 0u;
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; i + 16u <= bit_count; i += 16u) {
        const int32x4_t q0 = vld1q_s32(llr_sums_q8 + i);
        const int32x4_t q1 = vld1q_s32(llr_sums_q8 + i + 4u);
        const int32x4_t q2 = vld1q_s32(llr_sums_q8 + i + 8u);
        const int32x4_t q3 = vld1q_s32(llr_sums_q8 + i + 12u);

        const uint32x4_t ov0 = vorrq_u32(
            vcgtq_u32(vaddq_u32(vreinterpretq_u32_s32(q0), bias32k), lim64k),
            vcgtq_u32(vaddq_u32(vreinterpretq_u32_s32(q1), bias32k), lim64k));
        const uint32x4_t ov1 = vorrq_u32(
            vcgtq_u32(vaddq_u32(vreinterpretq_u32_s32(q2), bias32k), lim64k),
            vcgtq_u32(vaddq_u32(vreinterpretq_u32_s32(q3), bias32k), lim64k));
        if (vmaxvq_u32(vorrq_u32(ov0, ov1)) != 0u) {
            for (size_t k = 0u; k < 16u; ++k) {
                const size_t bi = i + k;
                const uint32_t bit = (static_cast<uint32_t>(codeword_msb[bi >> 3u]) >> (7u - static_cast<uint32_t>(bi & 7u))) & 1u;
                const int32_t v = llr_sums_q8[bi];
                total += (bit != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
            }
            continue;
        }

        // Pack 16 int32_t LLRs in [-32768, 32767] to int16_t and score in 3 FEAT_DotProd SDOTs:
        // sum(x_k * s_k) = 256 * SDOT(hi_s8, s) + SDOT(lo_u8 ^ 0x80, s) + 128 * SDOT(1, s)
        const int16x8_t h0 = vcombine_s16(vmovn_s32(q0), vmovn_s32(q1));
        const int16x8_t h1 = vcombine_s16(vmovn_s32(q2), vmovn_s32(q3));
        const int8x16_t lo_b = veorq_s8(vuzp1q_s8(vreinterpretq_s8_s16(h0), vreinterpretq_s8_s16(h1)), bias80);
        const int8x16_t hi_s = vuzp2q_s8(vreinterpretq_s8_s16(h0), vreinterpretq_s8_s16(h1));

        const uint8x16_t cbytes = vcombine_u8(
            vdup_n_u8(codeword_msb[i >> 3u]),
            vdup_n_u8(codeword_msb[(i >> 3u) + 1u]));
        const int8x16_t s_vec = vbslq_s8(vtstq_u8(cbytes, bmask), neg1, pos1);

        const int32x4_t d_hi = vdotq_s32(z32, hi_s, s_vec);
        const int32x4_t d_lo = vdotq_s32(z32, lo_b, s_vec);
        const int32x4_t d_bi = vdotq_s32(z32, pos1, s_vec);
        const int32x4_t d_tot = vaddq_s32(vaddq_s32(vshlq_n_s32(d_hi, 8), d_lo), vshlq_n_s32(d_bi, 7));
        total += vaddlvq_s32(d_tot);
    }
    for (; i < bit_count; ++i) {
        const uint32_t bit = (static_cast<uint32_t>(codeword_msb[i >> 3u]) >> (7u - static_cast<uint32_t>(i & 7u))) & 1u;
        const int32_t v = llr_sums_q8[i];
        total += (bit != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
    }
    return total;
}

} // namespace
} // namespace k_neon_dotprod

extern const VaraKernelTable kVaraTableNeonDotprod = {
    &k_neon_dotprod::qrn_scale_tones_neon,
    &k_neon_dotprod::wava_k9_pass_64_neon,
    &k_neon_dotprod::qc_ldpc_row_minsum_neon,
    &k_neon_dotprod::dot_codeword_llr_q8_neon,
};

} // namespace bobcat::vara_hf

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_vara_kernels_neon_dotprod = int; }
