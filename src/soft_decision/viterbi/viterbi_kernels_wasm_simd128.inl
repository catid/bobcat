/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Viterbi/WAVA/MLSE KernelTable TU (wasm_simd128)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <string.h>
#include <wasm_simd128.h>
#include "viterbi/kernels_common.hpp"
#include "viterbi/ccsds_chien_simd.hpp"

namespace bobcat::viterbi {
namespace k_wasm_simd128 {
namespace {

static inline v128_t wasm_swizzle_nib(v128_t lut, v128_t idx) noexcept {
#if defined(BOBCAT_HAS_WASM_RELAXED_SIMD)
    return __builtin_wasm_relaxed_swizzle_i8x16(lut, idx);
#else
    return wasm_i8x16_swizzle(lut, idx);
#endif
}

static inline int32_t wasm_hmin_i32(v128_t v) noexcept {
    v128_t s = wasm_i32x4_min(v, wasm_i32x4_shuffle(v, v, 2, 3, 0, 1));
    s = wasm_i32x4_min(s, wasm_i32x4_shuffle(s, s, 1, 0, 3, 2));
    return wasm_i32x4_extract_lane(s, 0);
}

static void conv_encode_bytes_impl(
    const uint8_t *in_bytes,
    size_t byte_count,
    uint8_t init_prev_byte,
    const ConvBytePlan *plan,
    uint8_t *out_coded_bytes) noexcept {
    const v128_t mask_lo = wasm_u8x16_const_splat(0x0Fu);
    const v128_t v_inv = wasm_u8x16_splat(plan->inv_byte);
    const v128_t tp_hi_lo = wasm_v128_load(plan->nib_prev_hi_lo);
    const v128_t tp_hi_hi = wasm_v128_load(plan->nib_prev_hi_hi);
    const v128_t tc_hi_lo = wasm_v128_load(plan->nib_cur_hi_lo);
    const v128_t tc_hi_hi = wasm_v128_load(plan->nib_cur_hi_hi);
    const v128_t tp_lo_lo = wasm_v128_load(plan->nib_prev_lo_lo);
    const v128_t tp_lo_hi = wasm_v128_load(plan->nib_prev_lo_hi);
    const v128_t tc_lo_lo = wasm_v128_load(plan->nib_cur_lo_lo);
    const v128_t tc_lo_hi = wasm_v128_load(plan->nib_cur_lo_hi);

    size_t j = 0u;
    for (; j + 16u <= byte_count; j += 16u) {
        const v128_t cur = wasm_v128_load(in_bytes + j);
        const v128_t prev = (j == 0u)
            ? wasm_i8x16_shuffle(wasm_u8x16_splat(init_prev_byte), cur,
                                 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30)
            : wasm_v128_load(in_bytes + j - 1u);

        const v128_t p_lo = wasm_v128_and(prev, mask_lo);
        const v128_t p_hi = wasm_v128_and(wasm_u16x8_shr(prev, 4), mask_lo);
        const v128_t c_lo = wasm_v128_and(cur, mask_lo);
        const v128_t c_hi = wasm_v128_and(wasm_u16x8_shr(cur, 4), mask_lo);

        const v128_t hi = wasm_v128_xor(
            wasm_v128_xor(wasm_swizzle_nib(tp_hi_lo, p_lo), wasm_swizzle_nib(tp_hi_hi, p_hi)),
            wasm_v128_xor(
                wasm_v128_xor(wasm_swizzle_nib(tc_hi_lo, c_lo), wasm_swizzle_nib(tc_hi_hi, c_hi)),
                v_inv));
        const v128_t lo = wasm_v128_xor(
            wasm_v128_xor(wasm_swizzle_nib(tp_lo_lo, p_lo), wasm_swizzle_nib(tp_lo_hi, p_hi)),
            wasm_v128_xor(
                wasm_v128_xor(wasm_swizzle_nib(tc_lo_lo, c_lo), wasm_swizzle_nib(tc_lo_hi, c_hi)),
                v_inv));

        wasm_v128_store(out_coded_bytes + 2u * j,
            wasm_i8x16_shuffle(hi, lo, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23));
        wasm_v128_store(out_coded_bytes + 2u * j + 16u,
            wasm_i8x16_shuffle(hi, lo, 8,24, 9,25, 10,26, 11,27, 12,28, 13,29, 14,30, 15,31));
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

    const v128_t v_inf = wasm_i32x4_splat(kInfMetric);
    const v128_t v_one8 = wasm_u8x16_const_splat(1u);
    const v128_t v_two8 = wasm_u8x16_const_splat(2u);
    const v128_t v_odd_mask = wasm_i32x4_const(0, -1, 0, -1);
    int64_t total_norm = 0;

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const v128_t v_bm = wasm_v128_load(step_bm4 + static_cast<size_t>(t) * 4u);
        uint8_t *w_row = win_out + static_cast<size_t>(t) * num_states;
        uint32_t *d_row = (delta_out != nullptr) ? (delta_out + static_cast<size_t>(t) * num_states) : nullptr;
        const bool is_tail = (t >= data_steps);
        v128_t v_min_acc = v_inf;

        for (uint32_t s = 0u; s < num_states; s += 8u) {
            const uint32_t u = s >> 1u;
            const v128_t p0 = wasm_v128_load(cur + u);
            const v128_t p1 = wasm_v128_load(cur + u + half);

            const v128_t u0_a = wasm_i32x4_shuffle(p0, p0, 0, 0, 1, 1);
            const v128_t u0_b = wasm_i32x4_shuffle(p0, p0, 2, 2, 3, 3);
            const v128_t u1_a = wasm_i32x4_shuffle(p1, p1, 0, 0, 1, 1);
            const v128_t u1_b = wasm_i32x4_shuffle(p1, p1, 2, 2, 3, 3);

            const v128_t b0_a = wasm_i8x16_swizzle(v_bm, wasm_v128_load(plan->shuf16_p0 + 4u * s));
            const v128_t b1_a = wasm_i8x16_swizzle(v_bm, wasm_v128_load(plan->shuf16_p1 + 4u * s));
            const v128_t b0_b = wasm_i8x16_swizzle(v_bm, wasm_v128_load(plan->shuf16_p0 + 4u * (s + 4u)));
            const v128_t b1_b = wasm_i8x16_swizzle(v_bm, wasm_v128_load(plan->shuf16_p1 + 4u * (s + 4u)));

            const v128_t c0_a = wasm_i32x4_min(v_inf, wasm_i32x4_add(u0_a, b0_a));
            const v128_t c1_a = wasm_i32x4_min(v_inf, wasm_i32x4_add(u1_a, b1_a));
            const v128_t c0_b = wasm_i32x4_min(v_inf, wasm_i32x4_add(u0_b, b0_b));
            const v128_t c1_b = wasm_i32x4_min(v_inf, wasm_i32x4_add(u1_b, b1_b));

            v128_t gt_a = wasm_i32x4_gt(c0_a, c1_a);
            v128_t gt_b = wasm_i32x4_gt(c0_b, c1_b);
            v128_t best_a = wasm_i32x4_min(c0_a, c1_a);
            v128_t best_b = wasm_i32x4_min(c0_b, c1_b);

            if (is_tail) {
                gt_a = wasm_v128_andnot(gt_a, v_odd_mask);
                gt_b = wasm_v128_andnot(gt_b, v_odd_mask);
                best_a = wasm_v128_bitselect(v_inf, best_a, v_odd_mask);
                best_b = wasm_v128_bitselect(v_inf, best_b, v_odd_mask);
            }

            wasm_v128_store(nxt + s, best_a);
            wasm_v128_store(nxt + s + 4u, best_b);
            v_min_acc = wasm_i32x4_min(v_min_acc, wasm_i32x4_min(best_a, best_b));

            v128_t eq_a = wasm_v128_and(wasm_i32x4_eq(c0_a, c1_a), wasm_i32x4_lt(c0_a, v_inf));
            v128_t eq_b = wasm_v128_and(wasm_i32x4_eq(c0_b, c1_b), wasm_i32x4_lt(c0_b, v_inf));
            if (is_tail) {
                eq_a = wasm_v128_andnot(eq_a, v_odd_mask);
                eq_b = wasm_v128_andnot(eq_b, v_odd_mask);
            }
            const v128_t pk16 = wasm_i16x8_narrow_i32x4(gt_a, gt_b);
            const v128_t eq16 = wasm_i16x8_narrow_i32x4(eq_a, eq_b);
            const v128_t pk8 = wasm_v128_or(
                wasm_v128_and(wasm_i8x16_narrow_i16x8(pk16, pk16), v_one8),
                wasm_v128_and(wasm_i8x16_narrow_i16x8(eq16, eq16), v_two8));
            wasm_v128_store64_lane(w_row + s, pk8, 0);

            if (d_row != nullptr) {
                const v128_t diff_a = wasm_i32x4_sub(wasm_i32x4_max(c0_a, c1_a), best_a);
                const v128_t diff_b = wasm_i32x4_sub(wasm_i32x4_max(c0_b, c1_b), best_b);
                v128_t inv_a = wasm_v128_or(wasm_i32x4_eq(c0_a, v_inf), wasm_i32x4_eq(c1_a, v_inf));
                v128_t inv_b = wasm_v128_or(wasm_i32x4_eq(c0_b, v_inf), wasm_i32x4_eq(c1_b, v_inf));
                if (is_tail) {
                    inv_a = wasm_v128_or(inv_a, v_odd_mask);
                    inv_b = wasm_v128_or(inv_b, v_odd_mask);
                }
                wasm_v128_store(d_row + s, wasm_v128_or(diff_a, inv_a));
                wasm_v128_store(d_row + s + 4u, wasm_v128_or(diff_b, inv_b));
            }
        }

        const int32_t step_min = wasm_hmin_i32(v_min_acc);
        if (step_min > 0 && step_min < kInfMetric) {
            total_norm += static_cast<int64_t>(step_min);
            const v128_t v_smin = wasm_i32x4_splat(step_min);
            for (uint32_t s = 0u; s < num_states; s += 4u) {
                const v128_t v = wasm_v128_load(nxt + s);
                const v128_t reach = wasm_i32x4_lt(v, v_inf);
                wasm_v128_store(nxt + s, wasm_i32x4_sub(v, wasm_v128_and(reach, v_smin)));
            }
        }
        int32_t *tmp = cur;
        cur = nxt;
        nxt = tmp;
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 4u) {
            wasm_v128_store(metric_a + s, wasm_v128_load(cur + s));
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

    const v128_t v_zero = wasm_i32x4_const_splat(0);
    const v128_t v_inf = wasm_i32x4_splat(kInfMetric);
    const v128_t v_one8 = wasm_u8x16_const_splat(1u);
    for (uint32_t s = 0u; s < num_states; s += 4u) {
        wasm_v128_store(cur + s, v_zero);
    }

    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * num_states;
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const v128_t v_bm = wasm_v128_load(step_bm4 + static_cast<size_t>(t) * 4u);
            uint8_t *w_row = pass_w + static_cast<size_t>(t) * num_states;
            const bool do_norm = (((t + 1u) & 15u) == 0u) || ((t + 1u) == total_steps);
            v128_t v_min_acc = v_inf;

            for (uint32_t s = 0u; s < num_states; s += 8u) {
                const uint32_t u = s >> 1u;
                const v128_t p0 = wasm_v128_load(cur + u);
                const v128_t p1 = wasm_v128_load(cur + u + half);

                const v128_t u0_a = wasm_i32x4_shuffle(p0, p0, 0, 0, 1, 1);
                const v128_t u0_b = wasm_i32x4_shuffle(p0, p0, 2, 2, 3, 3);
                const v128_t u1_a = wasm_i32x4_shuffle(p1, p1, 0, 0, 1, 1);
                const v128_t u1_b = wasm_i32x4_shuffle(p1, p1, 2, 2, 3, 3);

                const v128_t b0_a = wasm_i8x16_swizzle(v_bm, wasm_v128_load(plan->shuf16_p0 + 4u * s));
                const v128_t b1_a = wasm_i8x16_swizzle(v_bm, wasm_v128_load(plan->shuf16_p1 + 4u * s));
                const v128_t b0_b = wasm_i8x16_swizzle(v_bm, wasm_v128_load(plan->shuf16_p0 + 4u * (s + 4u)));
                const v128_t b1_b = wasm_i8x16_swizzle(v_bm, wasm_v128_load(plan->shuf16_p1 + 4u * (s + 4u)));

                const v128_t c0_a = wasm_i32x4_add(u0_a, b0_a);
                const v128_t c1_a = wasm_i32x4_add(u1_a, b1_a);
                const v128_t c0_b = wasm_i32x4_add(u0_b, b0_b);
                const v128_t c1_b = wasm_i32x4_add(u1_b, b1_b);

                const v128_t gt_a = wasm_i32x4_gt(c0_a, c1_a);
                const v128_t gt_b = wasm_i32x4_gt(c0_b, c1_b);
                const v128_t best_a = wasm_i32x4_min(c0_a, c1_a);
                const v128_t best_b = wasm_i32x4_min(c0_b, c1_b);

                wasm_v128_store(nxt + s, best_a);
                wasm_v128_store(nxt + s + 4u, best_b);
                if (do_norm) {
                    v_min_acc = wasm_i32x4_min(v_min_acc, wasm_i32x4_min(best_a, best_b));
                }

                const v128_t pk16 = wasm_i16x8_narrow_i32x4(gt_a, gt_b);
                const v128_t pk8 = wasm_v128_and(wasm_i8x16_narrow_i16x8(pk16, pk16), v_one8);
                wasm_v128_store64_lane(w_row + s, pk8, 0);
            }

            if (do_norm) {
                const int32_t step_min = wasm_hmin_i32(v_min_acc);
                if (step_min > 0) {
                    const v128_t v_smin = wasm_i32x4_splat(step_min);
                    for (uint32_t s = 0u; s < num_states; s += 4u) {
                        wasm_v128_store(nxt + s, wasm_i32x4_sub(wasm_v128_load(nxt + s), v_smin));
                    }
                }
            }
            int32_t *tmp = cur;
            cur = nxt;
            nxt = tmp;
        }

        if (pass == 0u) {
            for (uint32_t s = 0u; s < num_states; s += 4u) {
                wasm_v128_store(pass1_end_metrics + s, wasm_v128_load(cur + s));
            }
        }
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 4u) {
            wasm_v128_store(metric_a + s, wasm_v128_load(cur + s));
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
        int32_t init_arr[4] = { kInfMetric, kInfMetric, kInfMetric, kInfMetric };
        init_arr[start_state & 3u] = 0;
        v128_t cur = wasm_v128_load(init_arr);
        const v128_t v_inf = wasm_i32x4_splat(kInfMetric);
        const v128_t v_one8 = wasm_u8x16_const_splat(1u);
        const v128_t v_two8 = wasm_u8x16_const_splat(2u);
        int64_t total_norm = 0;

        for (uint32_t t = 0u; t < total_steps; ++t) {
            const v128_t v_bm = wasm_v128_load(step_bm4 + static_cast<size_t>(t) * 4u);
            const v128_t bm_s = wasm_i32x4_shuffle(v_bm, v_bm, 0, 2, 3, 1);
            const v128_t mp0 = wasm_i32x4_shuffle(cur, cur, 1, 2, 0, 0);
            const v128_t mp1 = wasm_i32x4_shuffle(cur, cur, 2, 3, 3, 1);
            const v128_t c0 = wasm_i32x4_min(v_inf, wasm_i32x4_add(mp0, bm_s));
            const v128_t c1 = wasm_i32x4_min(v_inf, wasm_i32x4_add(mp1, bm_s));
            const v128_t gt = wasm_i32x4_gt(c0, c1);
            v128_t best = wasm_i32x4_min(c0, c1);

            const v128_t eq = wasm_v128_and(wasm_i32x4_eq(c0, c1), wasm_i32x4_lt(c0, v_inf));
            const v128_t pk16 = wasm_i16x8_narrow_i32x4(gt, gt);
            const v128_t eq16 = wasm_i16x8_narrow_i32x4(eq, eq);
            const v128_t pk8 = wasm_v128_or(
                wasm_v128_and(wasm_i8x16_narrow_i16x8(pk16, pk16), v_one8),
                wasm_v128_and(wasm_i8x16_narrow_i16x8(eq16, eq16), v_two8));
            wasm_v128_store32_lane(win_out + static_cast<size_t>(t) * 4u, pk8, 0);

            const int32_t smin = wasm_hmin_i32(best);
            if (smin > 0 && smin < kInfMetric) {
                total_norm += static_cast<int64_t>(smin);
                const v128_t reach = wasm_i32x4_lt(best, v_inf);
                best = wasm_i32x4_sub(best, wasm_v128_and(reach, wasm_i32x4_splat(smin)));
            }
            cur = best;
        }
        wasm_v128_store(end_metrics, cur);
        return total_norm;
    }
    return kern::scalar_line_acs_forward(
        step_bm4, total_steps, line_code, start_state, end_metrics, win_out, delta_out);
}

static void ccsds_dual_xform_impl(
    const uint8_t *src,
    size_t count,
    uint32_t to_dual,
    uint8_t *dst) noexcept {
    const v128_t mask_lo = wasm_u8x16_const_splat(0x0Fu);
    const v128_t t_lo = wasm_v128_load(
        (to_dual != 0u) ? kern::kDualLuts.nib_to_dual_lo : kern::kDualLuts.nib_to_conv_lo);
    const v128_t t_hi = wasm_v128_load(
        (to_dual != 0u) ? kern::kDualLuts.nib_to_dual_hi : kern::kDualLuts.nib_to_conv_hi);

    size_t i = 0u;
    for (; i + 16u <= count; i += 16u) {
        const v128_t v = wasm_v128_load(src + i);
        const v128_t lo = wasm_v128_and(v, mask_lo);
        const v128_t hi = wasm_v128_and(wasm_u16x8_shr(v, 4), mask_lo);
        wasm_v128_store(dst + i, wasm_v128_xor(wasm_swizzle_nib(t_lo, lo), wasm_swizzle_nib(t_hi, hi)));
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
        const v128_t v_zero = wasm_u8x16_const_splat(0u);
        const v128_t v_one = wasm_u8x16_const_splat(1u);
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
                    const v128_t o0 = wasm_v128_load64_zero(cur + u);
                    const v128_t o1 = wasm_v128_load64_zero(cur + u + half);
                    const v128_t p0_dup = wasm_i8x16_shuffle(o0, o0, 0,0, 1,1, 2,2, 3,3, 4,4, 5,5, 6,6, 7,7);
                    const v128_t p1_dup = wasm_i8x16_shuffle(o1, o1, 0,0, 1,1, 2,2, 3,3, 4,4, 5,5, 6,6, 7,7);
                    const v128_t eq0 = wasm_i8x16_eq(wasm_v128_and(wasm_v128_load(w_row + s), v_one), v_zero);
                    wasm_v128_store(nxt + s, wasm_v128_bitselect(p0_dup, p1_dup, eq0));
                }
                uint8_t *tmp = cur; cur = nxt; nxt = tmp;
            }
            uint8_t *c_dst = closed_out + static_cast<size_t>(pass) * num_states;
            v128_t s_idx = wasm_u8x16_const(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
            const v128_t c16 = wasm_u8x16_const_splat(16u);
            for (uint32_t s = 0u; s < num_states; s += 16u) {
                wasm_v128_store(c_dst + s, wasm_v128_and(wasm_i8x16_eq(wasm_v128_load(cur + s), s_idx), v_one));
                s_idx = wasm_i8x16_add(s_idx, c16);
            }
            if (n_passes == 2u && pass == 1u) {
                for (uint32_t dp = 2u; dp < 4u; ++dp) {
                    uint8_t *dup = closed_out + static_cast<size_t>(dp) * num_states;
                    for (uint32_t s = 0u; s < num_states; s += 16u) {
                        wasm_v128_store(dup + s, wasm_v128_load(c_dst + s));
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
    const v128_t zero = wasm_i32x4_const_splat(0);
    uint32_t t = 0u;
    for (; t + 4u <= total_steps; t += 4u) {
        const v128_t raw = wasm_v128_load(llrs_q8 + 2u * t);
        const v128_t deint = wasm_i16x8_shuffle(raw, raw, 0, 2, 4, 6, 1, 3, 5, 7);
        const v128_t a = wasm_i32x4_extend_low_i16x8(deint);
        const v128_t b = wasm_i32x4_extend_high_i16x8(deint);
        const v128_t base = wasm_i32x4_add(
            wasm_i32x4_max(wasm_i32x4_neg(a), zero),
            wasm_i32x4_max(wasm_i32x4_neg(b), zero));
        const v128_t c0 = base;
        const v128_t c1 = wasm_i32x4_add(base, b);
        const v128_t c2 = wasm_i32x4_add(base, a);
        const v128_t c3 = wasm_i32x4_add(c1, a);

        const v128_t t01_lo = wasm_i32x4_shuffle(c0, c1, 0, 4, 1, 5);
        const v128_t t01_hi = wasm_i32x4_shuffle(c0, c1, 2, 6, 3, 7);
        const v128_t t23_lo = wasm_i32x4_shuffle(c2, c3, 0, 4, 1, 5);
        const v128_t t23_hi = wasm_i32x4_shuffle(c2, c3, 2, 6, 3, 7);

        wasm_v128_store(step_bm4 + 4u * t +  0u, wasm_i32x4_shuffle(t01_lo, t23_lo, 0, 1, 4, 5));
        wasm_v128_store(step_bm4 + 4u * t +  4u, wasm_i32x4_shuffle(t01_lo, t23_lo, 2, 3, 6, 7));
        wasm_v128_store(step_bm4 + 4u * t +  8u, wasm_i32x4_shuffle(t01_hi, t23_hi, 0, 1, 4, 5));
        wasm_v128_store(step_bm4 + 4u * t + 12u, wasm_i32x4_shuffle(t01_hi, t23_hi, 2, 3, 6, 7));
    }
    kern::scalar_build_step_bm4_unp_range(llrs_q8, t, total_steps, step_bm4);
}

} // namespace
} // namespace k_wasm_simd128

void ccsds_chien_wasm_simd128(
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
    const v128_t mask = wasm_u8x16_const_splat(0x0Fu);
    const v128_t zero = wasm_u8x16_const_splat(0u);
    for (uint32_t base = 0u; base < 256u; base += 64u) {
        v128_t a = wasm_u8x16_const_splat(1u);
        v128_t b = a;
        v128_t c = a;
        v128_t d = a;
        for (uint32_t i = 0u; i < tot_deg; ++i) {
            const v128_t lo = wasm_v128_load(lo_s[i]);
            const v128_t hi = wasm_v128_load(hi_s[i]);
            const uint8_t *p = ccsds_simd::kPow187.pow[i] + base;
            auto mul = [&](const uint8_t *ptr) noexcept -> v128_t {
                const v128_t x = wasm_v128_load(ptr);
                return wasm_v128_xor(
                    wasm_i8x16_swizzle(lo, wasm_v128_and(x, mask)),
                    wasm_i8x16_swizzle(hi, wasm_u8x16_shr(x, 4)));
            };
            a = wasm_v128_xor(a, mul(p + 0));
            b = wasm_v128_xor(b, mul(p + 16));
            c = wasm_v128_xor(c, mul(p + 32));
            d = wasm_v128_xor(d, mul(p + 48));
        }
        auto collect = [&](v128_t val, uint32_t off) noexcept {
            uint64_t m = static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_i8x16_eq(val, zero)));
            while (m != 0ULL) {
                const uint32_t j = base + off + ctz64(m);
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

extern const ViterbiKernelTable kViterbiWasmSimd128 = {
    &k_wasm_simd128::conv_encode_bytes_impl,
    &k_wasm_simd128::conv_acs_forward_impl,
    &k_wasm_simd128::circular_acs_wava4_impl,
    &k_wasm_simd128::line_acs_forward_impl,
    &k_wasm_simd128::ccsds_dual_xform_impl,
    &k_wasm_simd128::wava_closed_origins_impl,
    &k_wasm_simd128::build_step_bm4_unp_impl,
};

} // namespace bobcat::viterbi
