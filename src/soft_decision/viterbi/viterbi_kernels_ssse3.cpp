/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Viterbi/WAVA/MLSE KernelTable TU (ssse3)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <string.h>
#include <tmmintrin.h>
#include "viterbi/kernels_common.hpp"

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif
#include "viterbi/ccsds_chien_simd.hpp"
namespace bobcat::viterbi {
namespace k_ssse3 {
namespace {

static inline __m128i sse2_min_epi32(__m128i a, __m128i b) noexcept {
    const __m128i gt = _mm_cmpgt_epi32(a, b);
    return _mm_or_si128(_mm_and_si128(gt, b), _mm_andnot_si128(gt, a));
}

static inline int32_t sse2_hmin_epi32(__m128i v) noexcept {
    const __m128i s1 = sse2_min_epi32(v, _mm_shuffle_epi32(v, _MM_SHUFFLE(1, 0, 3, 2)));
    const __m128i s2 = sse2_min_epi32(s1, _mm_shuffle_epi32(s1, _MM_SHUFFLE(2, 3, 0, 1)));
    return _mm_cvtsi128_si32(s2);
}

static void conv_encode_bytes_impl(
    const uint8_t *in_bytes,
    size_t byte_count,
    uint8_t init_prev_byte,
    const ConvBytePlan *plan,
    uint8_t *out_coded_bytes) noexcept {
    const __m128i mask_lo = _mm_set1_epi8(0x0F);
    const __m128i v_inv = _mm_set1_epi8(static_cast<char>(plan->inv_byte));
    const __m128i tp_hi_lo = _mm_load_si128(reinterpret_cast<const __m128i *>(plan->nib_prev_hi_lo));
    const __m128i tp_hi_hi = _mm_load_si128(reinterpret_cast<const __m128i *>(plan->nib_prev_hi_hi));
    const __m128i tc_hi_lo = _mm_load_si128(reinterpret_cast<const __m128i *>(plan->nib_cur_hi_lo));
    const __m128i tc_hi_hi = _mm_load_si128(reinterpret_cast<const __m128i *>(plan->nib_cur_hi_hi));
    const __m128i tp_lo_lo = _mm_load_si128(reinterpret_cast<const __m128i *>(plan->nib_prev_lo_lo));
    const __m128i tp_lo_hi = _mm_load_si128(reinterpret_cast<const __m128i *>(plan->nib_prev_lo_hi));
    const __m128i tc_lo_lo = _mm_load_si128(reinterpret_cast<const __m128i *>(plan->nib_cur_lo_lo));
    const __m128i tc_lo_hi = _mm_load_si128(reinterpret_cast<const __m128i *>(plan->nib_cur_lo_hi));

    size_t j = 0u;
    for (; j + 16u <= byte_count; j += 16u) {
        const __m128i cur = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in_bytes + j));
        const __m128i prev = (j == 0u)
            ? _mm_alignr_epi8(cur, _mm_set1_epi8(static_cast<char>(init_prev_byte)), 15)
            : _mm_loadu_si128(reinterpret_cast<const __m128i *>(in_bytes + j - 1u));

        const __m128i p_lo = _mm_and_si128(prev, mask_lo);
        const __m128i p_hi = _mm_and_si128(_mm_srli_epi16(prev, 4), mask_lo);
        const __m128i c_lo = _mm_and_si128(cur, mask_lo);
        const __m128i c_hi = _mm_and_si128(_mm_srli_epi16(cur, 4), mask_lo);

        const __m128i hi = _mm_xor_si128(
            _mm_xor_si128(_mm_shuffle_epi8(tp_hi_lo, p_lo), _mm_shuffle_epi8(tp_hi_hi, p_hi)),
            _mm_xor_si128(
                _mm_xor_si128(_mm_shuffle_epi8(tc_hi_lo, c_lo), _mm_shuffle_epi8(tc_hi_hi, c_hi)),
                v_inv));
        const __m128i lo = _mm_xor_si128(
            _mm_xor_si128(_mm_shuffle_epi8(tp_lo_lo, p_lo), _mm_shuffle_epi8(tp_lo_hi, p_hi)),
            _mm_xor_si128(
                _mm_xor_si128(_mm_shuffle_epi8(tc_lo_lo, c_lo), _mm_shuffle_epi8(tc_lo_hi, c_hi)),
                v_inv));

        _mm_storeu_si128(reinterpret_cast<__m128i *>(out_coded_bytes + 2u * j), _mm_unpacklo_epi8(hi, lo));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out_coded_bytes + 2u * j + 16u), _mm_unpackhi_epi8(hi, lo));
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

    const __m128i v_inf = _mm_set1_epi32(kInfMetric);
    const __m128i v_one8 = _mm_set1_epi8(1);
    const __m128i v_odd_mask = _mm_setr_epi32(0, -1, 0, -1);
    int64_t total_norm = 0;

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const __m128i v_bm = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
        uint8_t *w_row = win_out + static_cast<size_t>(t) * num_states;
        uint32_t *d_row = (delta_out != nullptr) ? (delta_out + static_cast<size_t>(t) * num_states) : nullptr;
        const bool is_tail = (t >= data_steps);
        __m128i v_min_acc = v_inf;

        for (uint32_t s = 0u; s < num_states; s += 8u) {
            const uint32_t u = s >> 1u;
            const __m128i p0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + u));
            const __m128i p1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + u + half));

            const __m128i u0_a = _mm_unpacklo_epi32(p0, p0);
            const __m128i u0_b = _mm_unpackhi_epi32(p0, p0);
            const __m128i u1_a = _mm_unpacklo_epi32(p1, p1);
            const __m128i u1_b = _mm_unpackhi_epi32(p1, p1);

            const __m128i b0_a = _mm_shuffle_epi8(v_bm, _mm_load_si128(reinterpret_cast<const __m128i *>(plan->shuf16_p0 + 4u * s)));
            const __m128i b1_a = _mm_shuffle_epi8(v_bm, _mm_load_si128(reinterpret_cast<const __m128i *>(plan->shuf16_p1 + 4u * s)));
            const __m128i b0_b = _mm_shuffle_epi8(v_bm, _mm_load_si128(reinterpret_cast<const __m128i *>(plan->shuf16_p0 + 4u * (s + 4u))));
            const __m128i b1_b = _mm_shuffle_epi8(v_bm, _mm_load_si128(reinterpret_cast<const __m128i *>(plan->shuf16_p1 + 4u * (s + 4u))));

            const __m128i c0_a = sse2_min_epi32(v_inf, _mm_add_epi32(u0_a, b0_a));
            const __m128i c1_a = sse2_min_epi32(v_inf, _mm_add_epi32(u1_a, b1_a));
            const __m128i c0_b = sse2_min_epi32(v_inf, _mm_add_epi32(u0_b, b0_b));
            const __m128i c1_b = sse2_min_epi32(v_inf, _mm_add_epi32(u1_b, b1_b));

            __m128i gt_a = _mm_cmpgt_epi32(c0_a, c1_a);
            __m128i gt_b = _mm_cmpgt_epi32(c0_b, c1_b);
            __m128i best_a = _mm_or_si128(_mm_and_si128(gt_a, c1_a), _mm_andnot_si128(gt_a, c0_a));
            __m128i best_b = _mm_or_si128(_mm_and_si128(gt_b, c1_b), _mm_andnot_si128(gt_b, c0_b));

            if (is_tail) {
                gt_a = _mm_andnot_si128(v_odd_mask, gt_a);
                gt_b = _mm_andnot_si128(v_odd_mask, gt_b);
                best_a = _mm_or_si128(_mm_and_si128(v_odd_mask, v_inf), _mm_andnot_si128(v_odd_mask, best_a));
                best_b = _mm_or_si128(_mm_and_si128(v_odd_mask, v_inf), _mm_andnot_si128(v_odd_mask, best_b));
            }

            _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + s), best_a);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + s + 4u), best_b);
            v_min_acc = sse2_min_epi32(v_min_acc, sse2_min_epi32(best_a, best_b));

            __m128i eq_a = _mm_andnot_si128(_mm_cmpeq_epi32(c0_a, v_inf), _mm_cmpeq_epi32(c0_a, c1_a));
            __m128i eq_b = _mm_andnot_si128(_mm_cmpeq_epi32(c0_b, v_inf), _mm_cmpeq_epi32(c0_b, c1_b));
            if (is_tail) {
                eq_a = _mm_andnot_si128(v_odd_mask, eq_a);
                eq_b = _mm_andnot_si128(v_odd_mask, eq_b);
            }
            const __m128i pk16 = _mm_packs_epi32(gt_a, gt_b);
            const __m128i eq16 = _mm_packs_epi32(eq_a, eq_b);
            const __m128i pk8 = _mm_or_si128(
                _mm_and_si128(_mm_packs_epi16(pk16, pk16), v_one8),
                _mm_and_si128(_mm_packs_epi16(eq16, eq16), _mm_set1_epi8(2)));
            _mm_storel_epi64(reinterpret_cast<__m128i *>(w_row + s), pk8);

            if (d_row != nullptr) {
                const __m128i diff_a = _mm_or_si128(
                    _mm_and_si128(gt_a, _mm_sub_epi32(c0_a, c1_a)),
                    _mm_andnot_si128(gt_a, _mm_sub_epi32(c1_a, c0_a)));
                const __m128i diff_b = _mm_or_si128(
                    _mm_and_si128(gt_b, _mm_sub_epi32(c0_b, c1_b)),
                    _mm_andnot_si128(gt_b, _mm_sub_epi32(c1_b, c0_b)));
                __m128i inv_a = _mm_or_si128(_mm_cmpeq_epi32(c0_a, v_inf), _mm_cmpeq_epi32(c1_a, v_inf));
                __m128i inv_b = _mm_or_si128(_mm_cmpeq_epi32(c0_b, v_inf), _mm_cmpeq_epi32(c1_b, v_inf));
                if (is_tail) {
                    inv_a = _mm_or_si128(inv_a, v_odd_mask);
                    inv_b = _mm_or_si128(inv_b, v_odd_mask);
                }
                _mm_storeu_si128(reinterpret_cast<__m128i *>(d_row + s), _mm_or_si128(diff_a, inv_a));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(d_row + s + 4u), _mm_or_si128(diff_b, inv_b));
            }
        }

        const int32_t step_min = sse2_hmin_epi32(v_min_acc);
        if (step_min > 0 && step_min < kInfMetric) {
            total_norm += static_cast<int64_t>(step_min);
            const __m128i v_smin = _mm_set1_epi32(step_min);
            for (uint32_t s = 0u; s < num_states; s += 4u) {
                const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(nxt + s));
                const __m128i reach = _mm_cmpgt_epi32(v_inf, v);
                _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + s),
                                 _mm_sub_epi32(v, _mm_and_si128(reach, v_smin)));
            }
        }
        int32_t *tmp = cur;
        cur = nxt;
        nxt = tmp;
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 4u) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(metric_a + s),
                             _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + s)));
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

    const __m128i v_zero = _mm_setzero_si128();
    const __m128i v_inf = _mm_set1_epi32(kInfMetric);
    const __m128i v_one8 = _mm_set1_epi8(1);
    for (uint32_t s = 0u; s < num_states; s += 4u) {
        _mm_storeu_si128(reinterpret_cast<__m128i *>(cur + s), v_zero);
    }

    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * num_states;
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const __m128i v_bm = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            uint8_t *w_row = pass_w + static_cast<size_t>(t) * num_states;
            const bool do_norm = (((t + 1u) & 15u) == 0u) || ((t + 1u) == total_steps);
            __m128i v_min_acc = v_inf;

            for (uint32_t s = 0u; s < num_states; s += 8u) {
                const uint32_t u = s >> 1u;
                const __m128i p0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + u));
                const __m128i p1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + u + half));

                const __m128i u0_a = _mm_unpacklo_epi32(p0, p0);
                const __m128i u0_b = _mm_unpackhi_epi32(p0, p0);
                const __m128i u1_a = _mm_unpacklo_epi32(p1, p1);
                const __m128i u1_b = _mm_unpackhi_epi32(p1, p1);

                const __m128i b0_a = _mm_shuffle_epi8(v_bm, _mm_load_si128(reinterpret_cast<const __m128i *>(plan->shuf16_p0 + 4u * s)));
                const __m128i b1_a = _mm_shuffle_epi8(v_bm, _mm_load_si128(reinterpret_cast<const __m128i *>(plan->shuf16_p1 + 4u * s)));
                const __m128i b0_b = _mm_shuffle_epi8(v_bm, _mm_load_si128(reinterpret_cast<const __m128i *>(plan->shuf16_p0 + 4u * (s + 4u))));
                const __m128i b1_b = _mm_shuffle_epi8(v_bm, _mm_load_si128(reinterpret_cast<const __m128i *>(plan->shuf16_p1 + 4u * (s + 4u))));

                const __m128i c0_a = _mm_add_epi32(u0_a, b0_a);
                const __m128i c1_a = _mm_add_epi32(u1_a, b1_a);
                const __m128i c0_b = _mm_add_epi32(u0_b, b0_b);
                const __m128i c1_b = _mm_add_epi32(u1_b, b1_b);

                const __m128i gt_a = _mm_cmpgt_epi32(c0_a, c1_a);
                const __m128i gt_b = _mm_cmpgt_epi32(c0_b, c1_b);
                const __m128i best_a = _mm_or_si128(_mm_and_si128(gt_a, c1_a), _mm_andnot_si128(gt_a, c0_a));
                const __m128i best_b = _mm_or_si128(_mm_and_si128(gt_b, c1_b), _mm_andnot_si128(gt_b, c0_b));

                _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + s), best_a);
                _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + s + 4u), best_b);
                if (do_norm) {
                    v_min_acc = sse2_min_epi32(v_min_acc, sse2_min_epi32(best_a, best_b));
                }

                const __m128i pk16 = _mm_packs_epi32(gt_a, gt_b);
                const __m128i pk8 = _mm_and_si128(_mm_packs_epi16(pk16, pk16), v_one8);
                _mm_storel_epi64(reinterpret_cast<__m128i *>(w_row + s), pk8);
            }

            if (do_norm) {
                const int32_t step_min = sse2_hmin_epi32(v_min_acc);
                if (step_min > 0) {
                    const __m128i v_smin = _mm_set1_epi32(step_min);
                    for (uint32_t s = 0u; s < num_states; s += 4u) {
                        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(nxt + s));
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + s), _mm_sub_epi32(v, v_smin));
                    }
                }
            }
            int32_t *tmp = cur;
            cur = nxt;
            nxt = tmp;
        }

        if (pass == 0u) {
            for (uint32_t s = 0u; s < num_states; s += 4u) {
                _mm_storeu_si128(reinterpret_cast<__m128i *>(pass1_end_metrics + s),
                                 _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + s)));
            }
        }
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 4u) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(metric_a + s),
                             _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + s)));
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
        // Vectorized 4-state Miller list-1 fast path in 1 XMM register
        int32_t init_arr[4] = { kInfMetric, kInfMetric, kInfMetric, kInfMetric };
        init_arr[start_state & 3u] = 0;
        __m128i cur = _mm_loadu_si128(reinterpret_cast<const __m128i *>(init_arr));
        const __m128i v_inf = _mm_set1_epi32(kInfMetric);
        const __m128i v_one8 = _mm_set1_epi8(1);
        int64_t total_norm = 0;

        for (uint32_t t = 0u; t < total_steps; ++t) {
            const __m128i v_bm = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m128i bm_s = _mm_shuffle_epi32(v_bm, _MM_SHUFFLE(1, 3, 2, 0));
            const __m128i mp0 = _mm_shuffle_epi32(cur, _MM_SHUFFLE(0, 0, 2, 1));
            const __m128i mp1 = _mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 3, 3, 2));
            const __m128i c0 = sse2_min_epi32(v_inf, _mm_add_epi32(mp0, bm_s));
            const __m128i c1 = sse2_min_epi32(v_inf, _mm_add_epi32(mp1, bm_s));
            const __m128i gt = _mm_cmpgt_epi32(c0, c1);
            __m128i best = _mm_or_si128(_mm_and_si128(gt, c1), _mm_andnot_si128(gt, c0));

            const __m128i eq = _mm_andnot_si128(_mm_cmpeq_epi32(c0, v_inf), _mm_cmpeq_epi32(c0, c1));
            const __m128i pk16 = _mm_packs_epi32(gt, gt);
            const __m128i eq16 = _mm_packs_epi32(eq, eq);
            const __m128i pk8 = _mm_or_si128(
                _mm_and_si128(_mm_packs_epi16(pk16, pk16), v_one8),
                _mm_and_si128(_mm_packs_epi16(eq16, eq16), _mm_set1_epi8(2)));
            const int32_t w4 = _mm_cvtsi128_si32(pk8);
            memcpy(win_out + static_cast<size_t>(t) * 4u, &w4, 4u);

            const int32_t smin = sse2_hmin_epi32(best);
            if (smin > 0 && smin < kInfMetric) {
                total_norm += static_cast<int64_t>(smin);
                const __m128i reach = _mm_cmpgt_epi32(v_inf, best);
                best = _mm_sub_epi32(best, _mm_and_si128(reach, _mm_set1_epi32(smin)));
            }
            cur = best;
        }
        _mm_storeu_si128(reinterpret_cast<__m128i *>(end_metrics), cur);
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
    const __m128i mask_lo = _mm_set1_epi8(0x0F);
    const __m128i t_lo = _mm_load_si128(reinterpret_cast<const __m128i *>(
        (to_dual != 0u) ? kern::kDualLuts.nib_to_dual_lo : kern::kDualLuts.nib_to_conv_lo));
    const __m128i t_hi = _mm_load_si128(reinterpret_cast<const __m128i *>(
        (to_dual != 0u) ? kern::kDualLuts.nib_to_dual_hi : kern::kDualLuts.nib_to_conv_hi));

    size_t i = 0u;
    for (; i + 16u <= count; i += 16u) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        const __m128i lo = _mm_and_si128(v, mask_lo);
        const __m128i hi = _mm_and_si128(_mm_srli_epi16(v, 4), mask_lo);
        const __m128i out = _mm_xor_si128(_mm_shuffle_epi8(t_lo, lo), _mm_shuffle_epi8(t_hi, hi));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + i), out);
    }
    kern::scalar_ccsds_dual_range(src, i, count, to_dual, dst);
}

static void wava_closed_origins_impl(
    const uint8_t *pass_win_out, uint32_t total_steps, uint32_t num_states,
    uint8_t *orig_scratch, uint8_t *closed_out) noexcept {
    if (num_states >= 16u) {
        const uint32_t half = num_states >> 1u;
        const __m128i v_zero = _mm_setzero_si128();
        const __m128i v_one = _mm_set1_epi8(1);
        const size_t pass_bytes = static_cast<size_t>(total_steps) * num_states;
        const uint32_t n_passes = (pass_bytes > 0u && pass_win_out[2u * pass_bytes] == 0xFFu) ? 2u : 4u;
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
                    const __m128i o0 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(cur + u));
                    const __m128i o1 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(cur + u + half));
                    const __m128i p0_dup = _mm_unpacklo_epi8(o0, o0);
                    const __m128i p1_dup = _mm_unpacklo_epi8(o1, o1);
                    const __m128i eq0 = _mm_cmpeq_epi8(
                        _mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(w_row + s)), v_one),
                        v_zero);
                    const __m128i sel = _mm_or_si128(_mm_and_si128(eq0, p0_dup), _mm_andnot_si128(eq0, p1_dup));
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + s), sel);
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
    kern::scalar_build_step_bm4_unp_range(llrs_q8, 0u, total_steps, step_bm4);
}

} // namespace
} // namespace k_ssse3

void ccsds_chien_ssse3(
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
    const __m128i mask = _mm_set1_epi8(0x0F);
    const __m128i zero = _mm_setzero_si128();
    for (uint32_t base = 0u; base < 256u; base += 64u) {
        __m128i v0 = _mm_set1_epi8(1);
        __m128i v1 = v0;
        __m128i v2 = v0;
        __m128i v3 = v0;
        for (uint32_t i = 0u; i < tot_deg; ++i) {
            const __m128i lo = _mm_load_si128(reinterpret_cast<const __m128i *>(lo_s[i]));
            const __m128i hi = _mm_load_si128(reinterpret_cast<const __m128i *>(hi_s[i]));
            const uint8_t *p = ccsds_simd::kPow187.pow[i] + base;
            auto step = [&](__m128i &acc, uint32_t off) noexcept {
                const __m128i x = _mm_load_si128(reinterpret_cast<const __m128i *>(p + off));
                acc = _mm_xor_si128(
                    acc,
                    _mm_xor_si128(
                        _mm_shuffle_epi8(lo, _mm_and_si128(mask, x)),
                        _mm_shuffle_epi8(hi, _mm_and_si128(mask, _mm_srli_epi16(x, 4)))));
            };
            step(v0, 0u);
            step(v1, 16u);
            step(v2, 32u);
            step(v3, 48u);
        }
        auto collect = [&](__m128i val, uint32_t off) noexcept {
            uint64_t m = static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(val, zero))) & 0xFFFFu;
            while (m != 0ULL) {
                const uint32_t j = base + off + ctz64(m);
                if (j < 255u && root_cnt < tot_deg) {
                    root_pos[root_cnt++] = static_cast<uint8_t>(j);
                    eras_found += static_cast<uint32_t>(is_erased_255[j] != 0u);
                }
                m &= (m - 1ULL);
            }
        };
        collect(v0, 0u);
        collect(v1, 16u);
        collect(v2, 32u);
        collect(v3, 48u);
    }
}

extern const ViterbiKernelTable kViterbiSsse3 = {
    &k_ssse3::conv_encode_bytes_impl,
    &k_ssse3::conv_acs_forward_impl,
    &k_ssse3::circular_acs_wava4_impl,
    &k_ssse3::line_acs_forward_impl,
    &k_ssse3::ccsds_dual_xform_impl,
    &k_ssse3::wava_closed_origins_impl,
    &k_ssse3::build_step_bm4_unp_impl,
};

} // namespace bobcat::viterbi
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_viterbi_kernels_ssse3 = int; }
