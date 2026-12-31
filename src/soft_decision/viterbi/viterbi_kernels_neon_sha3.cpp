namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Viterbi/WAVA/MLSE KernelTable TU (ARMv8.0-A NEON, 0 spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <string.h>
#include <arm_neon.h>
#include "viterbi/kernels_common.hpp"

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes,dotprod,sha3"))), apply_to=function)
#endif
#include "viterbi/ccsds_chien_simd.hpp"

namespace bobcat::viterbi {
namespace k_neon_sha3 {
namespace {

static void conv_encode_bytes_impl(
    const uint8_t *in_bytes,
    size_t byte_count,
    uint8_t init_prev_byte,
    const ConvBytePlan *plan,
    uint8_t *out_coded_bytes) noexcept {
    const uint8x16_t mask_lo = vdupq_n_u8(0x0Fu);
    const uint8x16_t v_inv = vdupq_n_u8(plan->inv_byte);
    const uint8x16_t tp_hi_lo = vld1q_u8(plan->nib_prev_hi_lo);
    const uint8x16_t tp_hi_hi = vld1q_u8(plan->nib_prev_hi_hi);
    const uint8x16_t tc_hi_lo = vld1q_u8(plan->nib_cur_hi_lo);
    const uint8x16_t tc_hi_hi = vld1q_u8(plan->nib_cur_hi_hi);
    const uint8x16_t tp_lo_lo = vld1q_u8(plan->nib_prev_lo_lo);
    const uint8x16_t tp_lo_hi = vld1q_u8(plan->nib_prev_lo_hi);
    const uint8x16_t tc_lo_lo = vld1q_u8(plan->nib_cur_lo_lo);
    const uint8x16_t tc_lo_hi = vld1q_u8(plan->nib_cur_lo_hi);

    size_t j = 0u;
    for (; j + 16u <= byte_count; j += 16u) {
        const uint8x16_t cur = vld1q_u8(in_bytes + j);
        const uint8x16_t prev = (j == 0u)
            ? vextq_u8(vdupq_n_u8(init_prev_byte), cur, 15)
            : vld1q_u8(in_bytes + j - 1u);

        const uint8x16_t p_lo = vandq_u8(prev, mask_lo);
        const uint8x16_t p_hi = vshrq_n_u8(prev, 4);
        const uint8x16_t c_lo = vandq_u8(cur, mask_lo);
        const uint8x16_t c_hi = vshrq_n_u8(cur, 4);

        const uint8x16_t hi = veor3q_u8(
            veor3q_u8(vqtbl1q_u8(tp_hi_lo, p_lo), vqtbl1q_u8(tp_hi_hi, p_hi), v_inv),
            vqtbl1q_u8(tc_hi_lo, c_lo),
            vqtbl1q_u8(tc_hi_hi, c_hi));
        const uint8x16_t lo = veor3q_u8(
            veor3q_u8(vqtbl1q_u8(tp_lo_lo, p_lo), vqtbl1q_u8(tp_lo_hi, p_hi), v_inv),
            vqtbl1q_u8(tc_lo_lo, c_lo),
            vqtbl1q_u8(tc_lo_hi, c_hi));

        vst1q_u8(out_coded_bytes + 2u * j, vzip1q_u8(hi, lo));
        vst1q_u8(out_coded_bytes + 2u * j + 16u, vzip2q_u8(hi, lo));
    }
    kern::scalar_conv_encode_range(in_bytes, j, byte_count, init_prev_byte, plan, out_coded_bytes);
}

static int64_t conv_acs_forward_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t data_steps,
    uint32_t num_states,
    uint32_t start_state,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    const uint32_t half = num_states >> 1u;
    int32_t *cur = metric_a;
    int32_t *nxt = metric_b;

    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t s = 0u; s < num_states; ++s) {
        cur[s] = (s == start_state) ? 0 : kInfMetric;
    }

    static constexpr uint32_t kOddArr[4] = { 0u, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu };
    const uint32x4_t v_odd_mask = vld1q_u32(kOddArr);
    const int32x4_t v_inf = vdupq_n_s32(kInfMetric);
    const uint8x8_t v_one8 = vdup_n_u8(1u);
    int64_t total_norm = 0;

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const uint8x16_t v_bm_u8 = vreinterpretq_u8_s32(
            vld1q_s32(step_bm4 + static_cast<size_t>(t) * 4u));
        uint8_t *w_row = win_out + static_cast<size_t>(t) * num_states;
        uint32_t *d_row = (delta_out != nullptr) ? (delta_out + static_cast<size_t>(t) * num_states) : nullptr;
        const bool is_tail = (t >= data_steps);
        int32x4_t v_min_acc = v_inf;

        for (uint32_t s = 0u; s < num_states; s += 8u) {
            const uint32_t u = s >> 1u;
            const int32x4_t p0 = vld1q_s32(cur + u);
            const int32x4_t p1 = vld1q_s32(cur + u + half);

            const int32x4_t b0_a = vreinterpretq_s32_u8(vqtbl1q_u8(v_bm_u8, vld1q_u8(plan->shuf16_p0 + 4u * s)));
            const int32x4_t b1_a = vreinterpretq_s32_u8(vqtbl1q_u8(v_bm_u8, vld1q_u8(plan->shuf16_p1 + 4u * s)));
            const int32x4_t b0_b = vreinterpretq_s32_u8(vqtbl1q_u8(v_bm_u8, vld1q_u8(plan->shuf16_p0 + 4u * (s + 4u))));
            const int32x4_t b1_b = vreinterpretq_s32_u8(vqtbl1q_u8(v_bm_u8, vld1q_u8(plan->shuf16_p1 + 4u * (s + 4u))));

            const int32x4_t c0_a = vminq_s32(v_inf, vaddq_s32(vzip1q_s32(p0, p0), b0_a));
            const int32x4_t c1_a = vminq_s32(v_inf, vaddq_s32(vzip1q_s32(p1, p1), b1_a));
            const int32x4_t c0_b = vminq_s32(v_inf, vaddq_s32(vzip2q_s32(p0, p0), b0_b));
            const int32x4_t c1_b = vminq_s32(v_inf, vaddq_s32(vzip2q_s32(p1, p1), b1_b));

            uint32x4_t lt_a = vcltq_s32(c1_a, c0_a);
            uint32x4_t lt_b = vcltq_s32(c1_b, c0_b);
            int32x4_t best_a = vminq_s32(c0_a, c1_a);
            int32x4_t best_b = vminq_s32(c0_b, c1_b);

            if (is_tail) {
                lt_a = vbicq_u32(lt_a, v_odd_mask);
                lt_b = vbicq_u32(lt_b, v_odd_mask);
                best_a = vbslq_s32(v_odd_mask, v_inf, best_a);
                best_b = vbslq_s32(v_odd_mask, v_inf, best_b);
            }

            vst1q_s32(nxt + s, best_a);
            vst1q_s32(nxt + s + 4u, best_b);
            v_min_acc = vminq_s32(v_min_acc, vminq_s32(best_a, best_b));

            uint32x4_t eq_a = vandq_u32(vceqq_s32(c0_a, c1_a), vcltq_s32(c0_a, v_inf));
            uint32x4_t eq_b = vandq_u32(vceqq_s32(c0_b, c1_b), vcltq_s32(c0_b, v_inf));
            if (is_tail) {
                eq_a = vbicq_u32(eq_a, v_odd_mask);
                eq_b = vbicq_u32(eq_b, v_odd_mask);
            }
            const uint16x8_t m16 = vcombine_u16(vmovn_u32(lt_a), vmovn_u32(lt_b));
            const uint16x8_t e16 = vcombine_u16(vmovn_u32(eq_a), vmovn_u32(eq_b));
            vst1_u8(w_row + s, vorr_u8(vand_u8(vmovn_u16(m16), v_one8), vand_u8(vmovn_u16(e16), vdup_n_u8(2u))));

            if (d_row != nullptr) {
                const uint32x4_t diff_a = vreinterpretq_u32_s32(vsubq_s32(vmaxq_s32(c0_a, c1_a), best_a));
                const uint32x4_t diff_b = vreinterpretq_u32_s32(vsubq_s32(vmaxq_s32(c0_b, c1_b), best_b));
                uint32x4_t inv_a = vorrq_u32(vceqq_s32(c0_a, v_inf), vceqq_s32(c1_a, v_inf));
                uint32x4_t inv_b = vorrq_u32(vceqq_s32(c0_b, v_inf), vceqq_s32(c1_b, v_inf));
                if (is_tail) {
                    inv_a = vorrq_u32(inv_a, v_odd_mask);
                    inv_b = vorrq_u32(inv_b, v_odd_mask);
                }
                vst1q_u32(d_row + s, vorrq_u32(diff_a, inv_a));
                vst1q_u32(d_row + s + 4u, vorrq_u32(diff_b, inv_b));
            }
        }

        const int32_t step_min = vminvq_s32(v_min_acc);
        if (step_min > 0 && step_min < kInfMetric) {
            total_norm += static_cast<int64_t>(step_min);
            const int32x4_t v_smin = vdupq_n_s32(step_min);
            for (uint32_t s = 0u; s < num_states; s += 4u) {
                const int32x4_t v = vld1q_s32(nxt + s);
                const uint32x4_t reach = vcltq_s32(v, v_inf);
                vst1q_s32(nxt + s, vsubq_s32(v, vreinterpretq_s32_u32(vandq_u32(reach, vreinterpretq_u32_s32(v_smin)))));
            }
        }
        int32_t *tmp = cur;
        cur = nxt;
        nxt = tmp;
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 4u) {
            vst1q_s32(metric_a + s, vld1q_s32(cur + s));
        }
    }
    return total_norm;
}

static uint32_t circular_acs_wava4_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t num_states,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    const uint32_t half = num_states >> 1u;
    int32_t *cur = metric_a;
    int32_t *nxt = metric_b;

    const int32x4_t v_zero = vdupq_n_s32(0);
    const int32x4_t v_inf = vdupq_n_s32(kInfMetric);
    const uint8x8_t v_one8 = vdup_n_u8(1u);
    for (uint32_t s = 0u; s < num_states; s += 4u) {
        vst1q_s32(cur + s, v_zero);
    }

    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * num_states;
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const uint8x16_t v_bm_u8 = vreinterpretq_u8_s32(
                vld1q_s32(step_bm4 + static_cast<size_t>(t) * 4u));
            uint8_t *w_row = pass_w + static_cast<size_t>(t) * num_states;
            const bool do_norm = (((t + 1u) & 15u) == 0u) || ((t + 1u) == total_steps);
            int32x4_t v_min_acc = v_inf;

            for (uint32_t s = 0u; s < num_states; s += 8u) {
                const uint32_t u = s >> 1u;
                const int32x4_t p0 = vld1q_s32(cur + u);
                const int32x4_t p1 = vld1q_s32(cur + u + half);

                const int32x4_t b0_a = vreinterpretq_s32_u8(vqtbl1q_u8(v_bm_u8, vld1q_u8(plan->shuf16_p0 + 4u * s)));
                const int32x4_t b1_a = vreinterpretq_s32_u8(vqtbl1q_u8(v_bm_u8, vld1q_u8(plan->shuf16_p1 + 4u * s)));
                const int32x4_t b0_b = vreinterpretq_s32_u8(vqtbl1q_u8(v_bm_u8, vld1q_u8(plan->shuf16_p0 + 4u * (s + 4u))));
                const int32x4_t b1_b = vreinterpretq_s32_u8(vqtbl1q_u8(v_bm_u8, vld1q_u8(plan->shuf16_p1 + 4u * (s + 4u))));

                const int32x4_t c0_a = vaddq_s32(vzip1q_s32(p0, p0), b0_a);
                const int32x4_t c1_a = vaddq_s32(vzip1q_s32(p1, p1), b1_a);
                const int32x4_t c0_b = vaddq_s32(vzip2q_s32(p0, p0), b0_b);
                const int32x4_t c1_b = vaddq_s32(vzip2q_s32(p1, p1), b1_b);

                const uint32x4_t lt_a = vcltq_s32(c1_a, c0_a);
                const uint32x4_t lt_b = vcltq_s32(c1_b, c0_b);
                const int32x4_t best_a = vminq_s32(c0_a, c1_a);
                const int32x4_t best_b = vminq_s32(c0_b, c1_b);

                vst1q_s32(nxt + s, best_a);
                vst1q_s32(nxt + s + 4u, best_b);
                if (do_norm) {
                    v_min_acc = vminq_s32(v_min_acc, vminq_s32(best_a, best_b));
                }
                const uint16x8_t m16 = vcombine_u16(vmovn_u32(lt_a), vmovn_u32(lt_b));
                vst1_u8(w_row + s, vand_u8(vmovn_u16(m16), v_one8));
            }

            if (do_norm) {
                const int32_t step_min = vminvq_s32(v_min_acc);
                if (step_min > 0) {
                    const int32x4_t v_smin = vdupq_n_s32(step_min);
                    for (uint32_t s = 0u; s < num_states; s += 4u) {
                        vst1q_s32(nxt + s, vsubq_s32(vld1q_s32(nxt + s), v_smin));
                    }
                }
            }
            int32_t *tmp = cur;
            cur = nxt;
            nxt = tmp;
        }

        if (pass == 0u) {
            for (uint32_t s = 0u; s < num_states; s += 4u) {
                vst1q_s32(pass1_end_metrics + s, vld1q_s32(cur + s));
            }
        }
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 4u) {
            vst1q_s32(metric_a + s, vld1q_s32(cur + s));
        }
    }
    return 0u;
}

static int64_t line_acs_forward_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t line_code,
    uint32_t start_state,
    int32_t *end_metrics,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    if (line_code == 2u && delta_out == nullptr) {
        static constexpr uint8_t kShufBm[16] = {
            0, 1, 2, 3,   8, 9, 10, 11,   12, 13, 14, 15,   4, 5, 6, 7
        };
        static constexpr uint8_t kShufP0[16] = {
            4, 5, 6, 7,   8, 9, 10, 11,   0, 1, 2, 3,       0, 1, 2, 3
        };
        static constexpr uint8_t kShufP1[16] = {
            8, 9, 10, 11, 12, 13, 14, 15, 12, 13, 14, 15,   4, 5, 6, 7
        };
        const uint8x16_t s_bm = vld1q_u8(kShufBm);
        const uint8x16_t s_p0 = vld1q_u8(kShufP0);
        const uint8x16_t s_p1 = vld1q_u8(kShufP1);

        static constexpr uint32_t kIdx4[4] = { 0u, 1u, 2u, 3u };
        const int32x4_t v_inf = vdupq_n_s32(kInfMetric);
        const uint32x4_t v_eq_st = vceqq_u32(vld1q_u32(kIdx4), vdupq_n_u32(start_state & 3u));
        int32x4_t cur = vreinterpretq_s32_u32(vbicq_u32(vreinterpretq_u32_s32(v_inf), v_eq_st));
        const uint8x8_t v_one8 = vdup_n_u8(1u);
        int64_t total_norm = 0;

        for (uint32_t t = 0u; t < total_steps; ++t) {
            const uint8x16_t bm_u8 = vreinterpretq_u8_s32(
                vld1q_s32(step_bm4 + static_cast<size_t>(t) * 4u));
            const int32x4_t bm_s = vreinterpretq_s32_u8(vqtbl1q_u8(bm_u8, s_bm));
            const uint8x16_t cur_u8 = vreinterpretq_u8_s32(cur);
            const int32x4_t mp0 = vreinterpretq_s32_u8(vqtbl1q_u8(cur_u8, s_p0));
            const int32x4_t mp1 = vreinterpretq_s32_u8(vqtbl1q_u8(cur_u8, s_p1));

            const int32x4_t c0 = vminq_s32(v_inf, vaddq_s32(mp0, bm_s));
            const int32x4_t c1 = vminq_s32(v_inf, vaddq_s32(mp1, bm_s));
            const uint32x4_t lt = vcltq_s32(c1, c0);
            int32x4_t best = vminq_s32(c0, c1);

            const uint32x4_t eq = vandq_u32(vceqq_s32(c0, c1), vcltq_s32(c0, v_inf));
            const uint16x4_t m16 = vmovn_u32(lt);
            const uint16x4_t e16 = vmovn_u32(eq);
            const uint8x8_t m8 = vorr_u8(
                vand_u8(vmovn_u16(vcombine_u16(m16, m16)), v_one8),
                vand_u8(vmovn_u16(vcombine_u16(e16, e16)), vdup_n_u8(2u)));
            const uint32_t w4 = vget_lane_u32(vreinterpret_u32_u8(m8), 0);
            memcpy(win_out + static_cast<size_t>(t) * 4u, &w4, 4u);

            const int32_t smin = vminvq_s32(best);
            if (smin > 0 && smin < kInfMetric) {
                total_norm += static_cast<int64_t>(smin);
                const uint32x4_t reach = vcltq_s32(best, v_inf);
                const int32x4_t v_smin = vdupq_n_s32(smin);
                best = vsubq_s32(best, vreinterpretq_s32_u32(vandq_u32(reach, vreinterpretq_u32_s32(v_smin))));
            }
            cur = best;
        }
        vst1q_s32(end_metrics, cur);
        return total_norm;
    }
    return scalar_line_acs_entry(
        step_bm4, total_steps, line_code, start_state, end_metrics, win_out, delta_out);
}

static void ccsds_dual_xform_impl(
    const uint8_t *src,
    size_t count,
    uint32_t to_dual,
    uint8_t *dst) noexcept {
    const uint8x16_t mask_lo = vdupq_n_u8(0x0Fu);
    const uint8x16_t t_lo = vld1q_u8(
        (to_dual != 0u) ? kern::kDualLuts.nib_to_dual_lo : kern::kDualLuts.nib_to_conv_lo);
    const uint8x16_t t_hi = vld1q_u8(
        (to_dual != 0u) ? kern::kDualLuts.nib_to_dual_hi : kern::kDualLuts.nib_to_conv_hi);

    size_t i = 0u;
    for (; i + 16u <= count; i += 16u) {
        const uint8x16_t v = vld1q_u8(src + i);
        const uint8x16_t lo = vandq_u8(v, mask_lo);
        const uint8x16_t hi = vshrq_n_u8(v, 4);
        vst1q_u8(dst + i, veorq_u8(vqtbl1q_u8(t_lo, lo), vqtbl1q_u8(t_hi, hi)));
    }
    kern::scalar_ccsds_dual_range(src, i, count, to_dual, dst);
}

static void wava_closed_origins_impl(
    const uint8_t *pass_win_out, uint32_t total_steps, uint32_t num_states,
    uint8_t *orig_scratch, uint8_t *closed_out) noexcept {
    if (num_states >= 16u) {
        const uint32_t half = num_states >> 1u;
        const size_t pass_bytes = static_cast<size_t>(total_steps) * num_states;
        const uint32_t n_passes = (pass_bytes > 0u && pass_win_out[2u * pass_bytes] == 0xFFu) ? 2u : 4u;
        const uint8x16_t v_zero = vdupq_n_u8(0u);
        const uint8x16_t v_one = vdupq_n_u8(1u);
        uint8_t *cur = orig_scratch;
        uint8_t *nxt = orig_scratch + num_states;
        for (uint32_t pass = 0u; pass < n_passes; ++pass) {
            const uint8_t *pw = pass_win_out + static_cast<size_t>(pass) * pass_bytes;
            BOBCAT_VIT_NO_AUTOVEC
            for (uint32_t s = 0u; s < num_states; ++s) {
                cur[s] = static_cast<uint8_t>(s);
            }
            for (uint32_t t = 0u; t < total_steps; ++t) {
                const uint8_t *w_row = pw + static_cast<size_t>(t) * num_states;
                for (uint32_t s = 0u; s < num_states; s += 16u) {
                    const uint32_t u = s >> 1u;
                    const uint8x8_t o0 = vld1_u8(cur + u);
                    const uint8x8_t o1 = vld1_u8(cur + u + half);
                    const uint8x16_t p0_dup = vcombine_u8(vzip1_u8(o0, o0), vzip2_u8(o0, o0));
                    const uint8x16_t p1_dup = vcombine_u8(vzip1_u8(o1, o1), vzip2_u8(o1, o1));
                    const uint8x16_t eq0 = vceqq_u8(vandq_u8(vld1q_u8(w_row + s), v_one), v_zero);
                    vst1q_u8(nxt + s, vbslq_u8(eq0, p0_dup, p1_dup));
                }
                uint8_t *tmp = cur; cur = nxt; nxt = tmp;
            }
            uint8_t *c_dst = closed_out + static_cast<size_t>(pass) * num_states;
            BOBCAT_VIT_NO_AUTOVEC
            for (uint32_t s = 0u; s < num_states; ++s) {
                c_dst[s] = (cur[s] == static_cast<uint8_t>(s)) ? 1u : 0u;
            }
            if (n_passes == 2u && pass == 1u) {
                for (uint32_t dp = 2u; dp < 4u; ++dp) {
                    uint8_t *dup = closed_out + static_cast<size_t>(dp) * num_states;
                    BOBCAT_VIT_NO_AUTOVEC
                    for (uint32_t s = 0u; s < num_states; ++s) {
                        dup[s] = c_dst[s];
                    }
                }
            }
        }
        return;
    }
    kern::scalar_wava_closed_origins(pass_win_out, total_steps, num_states, orig_scratch, closed_out);
}

static void build_step_bm4_unp_impl(
    const int16_t *llrs_q8, uint32_t total_steps, int32_t *step_bm4) noexcept {
    uint32_t t = 0;
    for (; t + 4u <= total_steps; t += 4u) {
        const int16x4x2_t input = vld2_s16(llrs_q8 + 2u * t);
        const int32x4_t a = vmovl_s16(input.val[0]);
        const int32x4_t b = vmovl_s16(input.val[1]);
        const int32x4_t zero = vdupq_n_s32(0);
        const int32x4_t base = vaddq_s32(vmaxq_s32(vnegq_s32(a), zero),
                                          vmaxq_s32(vnegq_s32(b), zero));
        // Selecting bit one adds the signed LLR to the zero-bit cost.
        const int32x4x4_t costs = {{base, vaddq_s32(base, b), vaddq_s32(base, a),
                                    vaddq_s32(base, vaddq_s32(a, b))}};
        vst4q_s32(step_bm4 + 4u * t, costs);
    }
    kern::scalar_build_step_bm4_unp_range(llrs_q8, t, total_steps, step_bm4);
}

} // namespace
} // namespace k_neon_sha3

void ccsds_chien_neon_sha3(
    const uint8_t *lambda,
    uint32_t tot_deg,
    const uint8_t *is_erased_255,
    uint8_t *root_pos,
    uint32_t &root_cnt,
    uint32_t &eras_found) noexcept {
    if (tot_deg <= 4u) {
        ccsds_simd::ccsds_solve_deg234(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return;
    }
    root_cnt = 0u;
    eras_found = 0u;
    alignas(16) uint8_t lo_s[32][16];
    alignas(16) uint8_t hi_s[32][16];
    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t i = 0u; i < tot_deg; ++i) {
        ccsds_simd::build_nibble_lut_0x187(lambda[i + 1u], lo_s[i], hi_s[i]);
    }
    const uint8x16_t mask = vdupq_n_u8(0x0Fu);
    for (uint32_t base = 0u; base < 256u; base += 64u) {
        uint8x16_t a = vdupq_n_u8(1u);
        uint8x16_t b = a;
        uint8x16_t c = a;
        uint8x16_t d = a;
        for (uint32_t i = 0u; i < tot_deg; ++i) {
            const uint8x16_t lo = vld1q_u8(lo_s[i]);
            const uint8x16_t hi = vld1q_u8(hi_s[i]);
            const uint8_t *p = ccsds_simd::kPow187.pow[i] + base;
            auto step = [&](uint8x16_t acc, const uint8_t *ptr) noexcept -> uint8x16_t {
                const uint8x16_t x = vld1q_u8(ptr);
                return veor3q_u8(acc, vqtbl1q_u8(lo, vandq_u8(x, mask)), vqtbl1q_u8(hi, vshrq_n_u8(x, 4)));
            };
            a = step(a, p + 0);
            b = step(b, p + 16);
            c = step(c, p + 32);
            d = step(d, p + 48);
        }
        auto collect = [&](uint8x16_t val, uint32_t off) noexcept {
            const uint8x8_t bits = vshrn_n_u16(vreinterpretq_u16_u8(vceqzq_u8(val)), 4);
            uint64_t m = vget_lane_u64(vreinterpret_u64_u8(bits), 0) & 0x1111111111111111ULL;
            while (m != 0ULL) {
                const uint32_t j = base + off + (ctz64(m) >> 2u);
                if (j < 255u && root_cnt < tot_deg) {
                    root_pos[root_cnt++] = static_cast<uint8_t>(j);
                    eras_found += static_cast<uint32_t>(is_erased_255[j] != 0u);
                }
                m &= (m - 1ULL);
            }
        };
        collect(a, 0u);
        collect(b, 16u);
        collect(c, 32u);
        collect(d, 48u);
    }
}

extern const ViterbiKernelTable kViterbiNeonSha3 = {
    &k_neon_sha3::conv_encode_bytes_impl,
    &k_neon_sha3::conv_acs_forward_impl,
    &k_neon_sha3::circular_acs_wava4_impl,
    &k_neon_sha3::line_acs_forward_impl,
    &k_neon_sha3::ccsds_dual_xform_impl,
    &k_neon_sha3::wava_closed_origins_impl,
    &k_neon_sha3::build_step_bm4_unp_impl,
};

} // namespace bobcat::viterbi

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_viterbi_kernels_neon_sha3 = int; }
