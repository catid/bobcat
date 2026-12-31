/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared zero-spill 256-bit AVX2 ACS/WAVA/MLSE cores
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VITERBI_AVX2_COMMON_HPP
#define BOBCAT_VITERBI_AVX2_COMMON_HPP

#include <string.h>
#include <immintrin.h>
#include "viterbi/kernels_common.hpp"

namespace bobcat::viterbi::avx2_core {

static inline int32_t avx2_hmin_epi32(__m256i v) noexcept {
    const __m128i lo = _mm256_castsi256_si128(v);
    const __m128i hi = _mm256_extracti128_si256(v, 1);
    const __m128i m0 = _mm_min_epi32(lo, hi);
    const __m128i m1 = _mm_min_epi32(m0, _mm_shuffle_epi32(m0, _MM_SHUFFLE(1, 0, 3, 2)));
    const __m128i m2 = _mm_min_epi32(m1, _mm_shuffle_epi32(m1, _MM_SHUFFLE(2, 3, 0, 1)));
    return _mm_cvtsi128_si32(m2);
}

static inline void avx2_pack8_win(__m256i gt, uint8_t *dst8) noexcept {
    const __m128i lo = _mm256_castsi256_si128(gt);
    const __m128i hi = _mm256_extracti128_si256(gt, 1);
    const __m128i p16 = _mm_packs_epi32(lo, hi);
    const __m128i p8 = _mm_and_si128(_mm_packs_epi16(p16, p16), _mm_set1_epi8(1));
    _mm_storel_epi64(reinterpret_cast<__m128i *>(dst8), p8);
}

static inline void avx2_pack16_win(__m256i gt_a, __m256i gt_b, uint8_t *dst16) noexcept {
    const __m128i a16 = _mm_packs_epi32(_mm256_castsi256_si128(gt_a), _mm256_extracti128_si256(gt_a, 1));
    const __m128i b16 = _mm_packs_epi32(_mm256_castsi256_si128(gt_b), _mm256_extracti128_si256(gt_b, 1));
    const __m128i p8 = _mm_and_si128(_mm_packs_epi16(a16, b16), _mm_set1_epi8(1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst16), p8);
}

static inline int64_t conv_acs_avx2(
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
    const __m256i v_inf = _mm256_set1_epi32(kInfMetric);
    const __m256i v_odd_mask = _mm256_setr_epi32(0, -1, 0, -1, 0, -1, 0, -1);
    const __m256i v_exp_lo = _mm256_setr_epi32(0, 0, 1, 1, 2, 2, 3, 3);
    const __m256i v_exp_hi = _mm256_setr_epi32(4, 4, 5, 5, 6, 6, 7, 7);

    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t s = 0u; s < num_states; ++s) {
        metric_a[s] = (s == start_state) ? 0 : kInfMetric;
    }

    if (num_states == 8u) {
        // K=4: all 8 int32 states reside 100% in 1 YMM register
        __m256i v_cur = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(metric_a));
        const __m256i s0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p0));
        const __m256i s1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p1));
        int64_t total_norm = 0;

        for (uint32_t t = 0u; t < total_steps; ++t) {
            const __m128i bm128 = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m256i v_bm = _mm256_broadcastsi128_si256(bm128);
            const __m256i u0 = _mm256_permutevar8x32_epi32(v_cur, v_exp_lo);
            const __m256i u1 = _mm256_permutevar8x32_epi32(v_cur, v_exp_hi);
            const __m256i c0 = _mm256_min_epi32(v_inf, _mm256_add_epi32(u0, _mm256_permutevar8x32_epi32(v_bm, s0)));
            const __m256i c1 = _mm256_min_epi32(v_inf, _mm256_add_epi32(u1, _mm256_permutevar8x32_epi32(v_bm, s1)));

            __m256i gt = _mm256_cmpgt_epi32(c0, c1);
            __m256i best = _mm256_min_epi32(c0, c1);
            const bool is_tail = (t >= data_steps);
            __m256i eq = _mm256_andnot_si256(_mm256_cmpeq_epi32(c0, v_inf), _mm256_cmpeq_epi32(c0, c1));
            if (is_tail) {
                gt = _mm256_andnot_si256(v_odd_mask, gt);
                eq = _mm256_andnot_si256(v_odd_mask, eq);
                best = _mm256_blendv_epi8(best, v_inf, v_odd_mask);
            }
            {
                const __m128i p16 = _mm_packs_epi32(_mm256_castsi256_si128(gt), _mm256_extracti128_si256(gt, 1));
                const __m128i e16 = _mm_packs_epi32(_mm256_castsi256_si128(eq), _mm256_extracti128_si256(eq, 1));
                const __m128i p8 = _mm_or_si128(
                    _mm_and_si128(_mm_packs_epi16(p16, p16), _mm_set1_epi8(1)),
                    _mm_and_si128(_mm_packs_epi16(e16, e16), _mm_set1_epi8(2)));
                _mm_storel_epi64(reinterpret_cast<__m128i *>(win_out + static_cast<size_t>(t) * 8u), p8);
            }

            if (delta_out != nullptr) {
                const __m256i diff = _mm256_sub_epi32(_mm256_max_epi32(c0, c1), best);
                __m256i inv = _mm256_or_si256(_mm256_cmpeq_epi32(c0, v_inf), _mm256_cmpeq_epi32(c1, v_inf));
                if (is_tail) {
                    inv = _mm256_or_si256(inv, v_odd_mask);
                }
                _mm256_storeu_si256(
                    reinterpret_cast<__m256i *>(delta_out + static_cast<size_t>(t) * 8u),
                    _mm256_or_si256(diff, inv));
            }

            if ((((t + 1u) & 7u) == 0u) || is_tail || ((t + 1u) == total_steps)) {
                const int32_t smin = avx2_hmin_epi32(best);
                if (smin > 0 && smin < kInfMetric) {
                    total_norm += static_cast<int64_t>(smin);
                    const __m256i reach = _mm256_cmpgt_epi32(v_inf, best);
                    best = _mm256_sub_epi32(best, _mm256_and_si256(reach, _mm256_set1_epi32(smin)));
                }
            }
            v_cur = best;
        }
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(metric_a), v_cur);
        return total_norm;
    }

    const uint32_t half = num_states >> 1u;
    int32_t *cur = metric_a;
    int32_t *nxt = metric_b;
    int64_t total_norm = 0;

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const __m128i bm128 = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
        const __m256i v_bm = _mm256_broadcastsi128_si256(bm128);
        uint8_t *w_row = win_out + static_cast<size_t>(t) * num_states;
        uint32_t *d_row = (delta_out != nullptr) ? (delta_out + static_cast<size_t>(t) * num_states) : nullptr;
        const bool is_tail = (t >= data_steps);
        __m256i v_min_acc = v_inf;

        for (uint32_t s = 0u; s < num_states; s += 16u) {
            const uint32_t u = s >> 1u;
            const __m256i p0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur + u));
            const __m256i p1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur + u + half));

            const __m256i c0_a = _mm256_min_epi32(v_inf, _mm256_add_epi32(
                _mm256_permutevar8x32_epi32(p0, v_exp_lo),
                _mm256_permutevar8x32_epi32(v_bm, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p0 + s)))));
            const __m256i c1_a = _mm256_min_epi32(v_inf, _mm256_add_epi32(
                _mm256_permutevar8x32_epi32(p1, v_exp_lo),
                _mm256_permutevar8x32_epi32(v_bm, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p1 + s)))));

            const __m256i c0_b = _mm256_min_epi32(v_inf, _mm256_add_epi32(
                _mm256_permutevar8x32_epi32(p0, v_exp_hi),
                _mm256_permutevar8x32_epi32(v_bm, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p0 + s + 8u)))));
            const __m256i c1_b = _mm256_min_epi32(v_inf, _mm256_add_epi32(
                _mm256_permutevar8x32_epi32(p1, v_exp_hi),
                _mm256_permutevar8x32_epi32(v_bm, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p1 + s + 8u)))));

            __m256i gt_a = _mm256_cmpgt_epi32(c0_a, c1_a);
            __m256i gt_b = _mm256_cmpgt_epi32(c0_b, c1_b);
            __m256i best_a = _mm256_min_epi32(c0_a, c1_a);
            __m256i best_b = _mm256_min_epi32(c0_b, c1_b);

            __m256i eq_a = _mm256_andnot_si256(_mm256_cmpeq_epi32(c0_a, v_inf), _mm256_cmpeq_epi32(c0_a, c1_a));
            __m256i eq_b = _mm256_andnot_si256(_mm256_cmpeq_epi32(c0_b, v_inf), _mm256_cmpeq_epi32(c0_b, c1_b));
            if (is_tail) {
                gt_a = _mm256_andnot_si256(v_odd_mask, gt_a);
                gt_b = _mm256_andnot_si256(v_odd_mask, gt_b);
                eq_a = _mm256_andnot_si256(v_odd_mask, eq_a);
                eq_b = _mm256_andnot_si256(v_odd_mask, eq_b);
                best_a = _mm256_blendv_epi8(best_a, v_inf, v_odd_mask);
                best_b = _mm256_blendv_epi8(best_b, v_inf, v_odd_mask);
            }

            _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt + s), best_a);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt + s + 8u), best_b);
            v_min_acc = _mm256_min_epi32(v_min_acc, _mm256_min_epi32(best_a, best_b));
            {
                const __m128i a16 = _mm_packs_epi32(_mm256_castsi256_si128(gt_a), _mm256_extracti128_si256(gt_a, 1));
                const __m128i b16 = _mm_packs_epi32(_mm256_castsi256_si128(gt_b), _mm256_extracti128_si256(gt_b, 1));
                const __m128i ea16 = _mm_packs_epi32(_mm256_castsi256_si128(eq_a), _mm256_extracti128_si256(eq_a, 1));
                const __m128i eb16 = _mm_packs_epi32(_mm256_castsi256_si128(eq_b), _mm256_extracti128_si256(eq_b, 1));
                const __m128i p8 = _mm_or_si128(
                    _mm_and_si128(_mm_packs_epi16(a16, b16), _mm_set1_epi8(1)),
                    _mm_and_si128(_mm_packs_epi16(ea16, eb16), _mm_set1_epi8(2)));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(w_row + s), p8);
            }

            if (d_row != nullptr) {
                const __m256i diff_a = _mm256_sub_epi32(_mm256_max_epi32(c0_a, c1_a), best_a);
                const __m256i diff_b = _mm256_sub_epi32(_mm256_max_epi32(c0_b, c1_b), best_b);
                __m256i inv_a = _mm256_or_si256(_mm256_cmpeq_epi32(c0_a, v_inf), _mm256_cmpeq_epi32(c1_a, v_inf));
                __m256i inv_b = _mm256_or_si256(_mm256_cmpeq_epi32(c0_b, v_inf), _mm256_cmpeq_epi32(c1_b, v_inf));
                if (is_tail) {
                    inv_a = _mm256_or_si256(inv_a, v_odd_mask);
                    inv_b = _mm256_or_si256(inv_b, v_odd_mask);
                }
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(d_row + s), _mm256_or_si256(diff_a, inv_a));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(d_row + s + 8u), _mm256_or_si256(diff_b, inv_b));
            }
        }

        const int32_t step_min = avx2_hmin_epi32(v_min_acc);
        if (step_min > 0 && step_min < kInfMetric) {
            total_norm += static_cast<int64_t>(step_min);
            const __m256i v_smin = _mm256_set1_epi32(step_min);
            for (uint32_t s = 0u; s < num_states; s += 8u) {
                const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(nxt + s));
                const __m256i reach = _mm256_cmpgt_epi32(v_inf, v);
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt + s),
                                    _mm256_sub_epi32(v, _mm256_and_si256(reach, v_smin)));
            }
        }
        int32_t *tmp = cur;
        cur = nxt;
        nxt = tmp;
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 8u) {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(metric_a + s),
                                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur + s)));
        }
    }
    return total_norm;
}

static inline uint32_t circular_wava4_avx2(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t num_states,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    const __m256i v_zero = _mm256_setzero_si256();
    const __m256i v_inf = _mm256_set1_epi32(kInfMetric);
    const __m256i v_exp_lo = _mm256_setr_epi32(0, 0, 1, 1, 2, 2, 3, 3);
    const __m256i v_exp_hi = _mm256_setr_epi32(4, 4, 5, 5, 6, 6, 7, 7);

    if (num_states == 8u) {
        __m256i v_cur = v_zero;
        const __m256i s0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p0));
        const __m256i s1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p1));
        for (uint32_t pass = 0u; pass < 4u; ++pass) {
            uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * 8u;
            for (uint32_t t = 0u; t < total_steps; ++t) {
                const __m128i bm128 = _mm_loadu_si128(
                    reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
                const __m256i v_bm = _mm256_broadcastsi128_si256(bm128);
                const __m256i c0 = _mm256_add_epi32(
                    _mm256_permutevar8x32_epi32(v_cur, v_exp_lo),
                    _mm256_permutevar8x32_epi32(v_bm, s0));
                const __m256i c1 = _mm256_add_epi32(
                    _mm256_permutevar8x32_epi32(v_cur, v_exp_hi),
                    _mm256_permutevar8x32_epi32(v_bm, s1));
                const __m256i gt = _mm256_cmpgt_epi32(c0, c1);
                __m256i best = _mm256_min_epi32(c0, c1);
                avx2_pack8_win(gt, pass_w + static_cast<size_t>(t) * 8u);
                if ((((t + 1u) & 15u) == 0u) || ((t + 1u) == total_steps)) {
                    const int32_t smin = avx2_hmin_epi32(best);
                    if (smin > 0) {
                        best = _mm256_sub_epi32(best, _mm256_set1_epi32(smin));
                    }
                }
                v_cur = best;
            }
            if (pass == 0u) {
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(pass1_end_metrics), v_cur);
            }
        }
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(metric_a), v_cur);
        return 0u;
    }

    if (num_states == 256u) {
        int32_t max_bm = 0;
        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t i = 0u; i < 4u * total_steps; ++i) {
            if (step_bm4[i] > max_bm) {
                max_bm = step_bm4[i];
            }
        }
        // Proven spread bound: <= (8 + 4) * max_bm = 12 * max_bm <= 32400 <= INT16_MAX
        if (max_bm <= 2700) {
            const __m256i v_zero16 = _mm256_setzero_si256();
            const __m256i v_max16 = _mm256_set1_epi16(0x7FFF);
            const __m256i v_one8 = _mm256_set1_epi8(1);
            int16_t *cur16 = reinterpret_cast<int16_t *>(metric_a);
            int16_t *nxt16 = reinterpret_cast<int16_t *>(metric_b);

            for (uint32_t s = 0u; s < 256u; s += 16u) {
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(cur16 + s), v_zero16);
            }

            for (uint32_t pass = 0u; pass < 4u; ++pass) {
                uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * 256u;
                for (uint32_t t = 0u; t < total_steps; ++t) {
                    const __m128i bm32 = _mm_loadu_si128(
                        reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
                    const __m128i bm16 = _mm_packs_epi32(bm32, bm32);
                    const __m256i v_bm_lut = _mm256_broadcastsi128_si256(bm16);
                    uint8_t *w_row = pass_w + static_cast<size_t>(t) * 256u;
                    const bool do_norm = (((t + 1u) & 3u) == 0u) || ((t + 1u) == total_steps);
                    __m256i v_min16 = v_max16;

                    for (uint32_t s = 0u; s < 256u; s += 32u) {
                        const uint32_t u = s >> 1u;
                        const __m256i p0 = _mm256_permute4x64_epi64(
                            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur16 + u)), 0xD8);
                        const __m256i p1 = _mm256_permute4x64_epi64(
                            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur16 + u + 128u)), 0xD8);

                        const __m256i c0_a = _mm256_add_epi16(
                            _mm256_unpacklo_epi16(p0, p0),
                            _mm256_shuffle_epi8(v_bm_lut, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->shuf16x16_p0 + 2u * s))));
                        const __m256i c1_a = _mm256_add_epi16(
                            _mm256_unpacklo_epi16(p1, p1),
                            _mm256_shuffle_epi8(v_bm_lut, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->shuf16x16_p1 + 2u * s))));

                        const __m256i c0_b = _mm256_add_epi16(
                            _mm256_unpackhi_epi16(p0, p0),
                            _mm256_shuffle_epi8(v_bm_lut, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->shuf16x16_p0 + 2u * (s + 16u)))));
                        const __m256i c1_b = _mm256_add_epi16(
                            _mm256_unpackhi_epi16(p1, p1),
                            _mm256_shuffle_epi8(v_bm_lut, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->shuf16x16_p1 + 2u * (s + 16u)))));

                        const __m256i gt_a = _mm256_cmpgt_epi16(c0_a, c1_a);
                        const __m256i gt_b = _mm256_cmpgt_epi16(c0_b, c1_b);
                        const __m256i best_a = _mm256_min_epi16(c0_a, c1_a);
                        const __m256i best_b = _mm256_min_epi16(c0_b, c1_b);

                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt16 + s), best_a);
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt16 + s + 16u), best_b);
                        if (do_norm) {
                            v_min16 = _mm256_min_epi16(v_min16, _mm256_min_epi16(best_a, best_b));
                        }
                        const __m256i pk = _mm256_permute4x64_epi64(_mm256_packs_epi16(gt_a, gt_b), 0xD8);
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(w_row + s), _mm256_and_si256(pk, v_one8));
                    }

                    if (do_norm) {
                        const __m128i m128 = _mm_min_epi16(
                            _mm256_castsi256_si128(v_min16), _mm256_extracti128_si256(v_min16, 1));
                        const uint16_t smin = static_cast<uint16_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(m128)) & 0xFFFF);
                        if (smin != 0u) {
                            const __m256i vs = _mm256_set1_epi16(static_cast<int16_t>(smin));
                            for (uint32_t s = 0u; s < 256u; s += 16u) {
                                const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(nxt16 + s));
                                _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt16 + s), _mm256_sub_epi16(v, vs));
                            }
                        }
                    }

                    int16_t *tmp16 = cur16;
                    cur16 = nxt16;
                    nxt16 = tmp16;
                }

                if (pass == 0u) {
                    for (uint32_t s = 0u; s < 256u; s += 8u) {
                        const __m128i v8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur16 + s));
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(pass1_end_metrics + s), _mm256_cvtepu16_epi32(v8));
                    }
                }
            }

            // Widen backwards so in-place cur16 == reinterpret_cast<int16_t *>(metric_a) never clobbers unread lanes
            for (int s = 248; s >= 0; s -= 8) {
                const __m128i v8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(cur16 + s));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(metric_a + s), _mm256_cvtepu16_epi32(v8));
            }
            return 0u;
        }
    }

    const uint32_t half = num_states >> 1u;
    int32_t *cur = metric_a;
    int32_t *nxt = metric_b;
    for (uint32_t s = 0u; s < num_states; s += 8u) {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(cur + s), v_zero);
    }

    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * num_states;
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const __m128i bm128 = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m256i v_bm = _mm256_broadcastsi128_si256(bm128);
            uint8_t *w_row = pass_w + static_cast<size_t>(t) * num_states;
            const bool do_norm = (((t + 1u) & 15u) == 0u) || ((t + 1u) == total_steps);
            __m256i v_min_acc = v_inf;

            for (uint32_t s = 0u; s < num_states; s += 16u) {
                const uint32_t u = s >> 1u;
                const __m256i p0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur + u));
                const __m256i p1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur + u + half));

                const __m256i c0_a = _mm256_add_epi32(
                    _mm256_permutevar8x32_epi32(p0, v_exp_lo),
                    _mm256_permutevar8x32_epi32(v_bm, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p0 + s))));
                const __m256i c1_a = _mm256_add_epi32(
                    _mm256_permutevar8x32_epi32(p1, v_exp_lo),
                    _mm256_permutevar8x32_epi32(v_bm, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p1 + s))));

                const __m256i c0_b = _mm256_add_epi32(
                    _mm256_permutevar8x32_epi32(p0, v_exp_hi),
                    _mm256_permutevar8x32_epi32(v_bm, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p0 + s + 8u))));
                const __m256i c1_b = _mm256_add_epi32(
                    _mm256_permutevar8x32_epi32(p1, v_exp_hi),
                    _mm256_permutevar8x32_epi32(v_bm, _mm256_load_si256(reinterpret_cast<const __m256i *>(plan->sel32_p1 + s + 8u))));

                const __m256i gt_a = _mm256_cmpgt_epi32(c0_a, c1_a);
                const __m256i gt_b = _mm256_cmpgt_epi32(c0_b, c1_b);
                const __m256i best_a = _mm256_min_epi32(c0_a, c1_a);
                const __m256i best_b = _mm256_min_epi32(c0_b, c1_b);

                _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt + s), best_a);
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt + s + 8u), best_b);
                if (do_norm) {
                    v_min_acc = _mm256_min_epi32(v_min_acc, _mm256_min_epi32(best_a, best_b));
                }
                avx2_pack16_win(gt_a, gt_b, w_row + s);
            }

            if (do_norm) {
                const int32_t step_min = avx2_hmin_epi32(v_min_acc);
                if (step_min > 0) {
                    const __m256i v_smin = _mm256_set1_epi32(step_min);
                    for (uint32_t s = 0u; s < num_states; s += 8u) {
                        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(nxt + s));
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt + s), _mm256_sub_epi32(v, v_smin));
                    }
                }
            }
            int32_t *tmp = cur;
            cur = nxt;
            nxt = tmp;
        }

        if (pass == 0u) {
            for (uint32_t s = 0u; s < num_states; s += 8u) {
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(pass1_end_metrics + s),
                                    _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur + s)));
            }
        }
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 8u) {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(metric_a + s),
                                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur + s)));
        }
    }
    return 0u;
}

static inline int64_t line_acs_avx2(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t line_code,
    uint32_t start_state,
    int32_t *end_metrics,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    if (delta_out == nullptr && line_code == 1u && total_steps >= 2u) {
        // 2-step Radix-4 tropical XMM FM0 fastpath (4 cycles / 2 steps = 2.0 cycles/step!).
        const uint32_t st0 = start_state & 1u;
        const int32_t init0 = (st0 == 0u) ? step_bm4[2] : step_bm4[0];
        const int32_t init1 = (st0 == 0u) ? step_bm4[3] : step_bm4[1];
        win_out[0] = static_cast<uint8_t>(st0);
        win_out[1] = static_cast<uint8_t>(st0);
        __m128i cur = _mm_setr_epi32(init0, init1, init0, init1);
        const __m128i v_two32 = _mm_set1_epi32(2);
        const __m128i v_pack4 = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);
        int64_t total_norm = 0;

        for (uint32_t t0 = 1u; t0 < total_steps; t0 += 128u) {
            const uint32_t t_end = (total_steps - t0 > 128u) ? (t0 + 128u) : total_steps;
            uint32_t t = t0;
            for (; t + 1u < t_end; t += 2u) {
                const __m128i v0 = _mm_loadu_si128(
                    reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
                const __m128i lane_word_1 = _mm_loadu_si128(
                    reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t + 1u) * 4u));

                // Precompute 2-step tropical matrix E2 = {e00, e01, e10, e11} independent of cur!
                const __m128i via0 = _mm_add_epi32(
                    _mm_shuffle_epi32(v0, _MM_SHUFFLE(0, 0, 2, 2)),
                    _mm_shuffle_epi32(lane_word_1, _MM_SHUFFLE(3, 2, 3, 2)));
                const __m128i via1 = _mm_add_epi32(
                    _mm_shuffle_epi32(v0, _MM_SHUFFLE(1, 1, 3, 3)),
                    _mm_shuffle_epi32(lane_word_1, _MM_SHUFFLE(1, 0, 1, 0)));
                const __m128i e2 = _mm_min_epi32(via0, via1);

                // Off-critical-path win_out for t and t+1 from previous cur
                const __m128i cur_pair = _mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 1, 0, 0));
                const __m128i ct0 = _mm_add_epi32(cur_pair, _mm_shuffle_epi32(v0, _MM_SHUFFLE(1, 0, 3, 2)));
                const __m128i ct0_hi = _mm_shuffle_epi32(ct0, _MM_SHUFFLE(3, 2, 3, 2));
                const __m128i mid = _mm_min_epi32(ct0, ct0_hi);
                const __m128i w32_0 = _mm_sub_epi32(_mm_and_si128(_mm_cmpeq_epi32(ct0, ct0_hi), v_two32),
                                                    _mm_cmpgt_epi32(ct0, ct0_hi));

                const __m128i ct1 = _mm_add_epi32(
                    _mm_shuffle_epi32(mid, _MM_SHUFFLE(1, 1, 0, 0)),
                    _mm_shuffle_epi32(lane_word_1, _MM_SHUFFLE(1, 0, 3, 2)));
                const __m128i ct1_hi = _mm_shuffle_epi32(ct1, _MM_SHUFFLE(3, 2, 3, 2));
                const __m128i w32_1 = _mm_sub_epi32(_mm_and_si128(_mm_cmpeq_epi32(ct1, ct1_hi), v_two32),
                                                    _mm_cmpgt_epi32(ct1, ct1_hi));

                const __m128i w8 = _mm_shuffle_epi8(_mm_unpacklo_epi64(w32_0, w32_1), v_pack4);
                const int32_t w4 = _mm_cvtsi128_si32(w8);
                memcpy(win_out + static_cast<size_t>(t) * 2u, &w4, 4u);

                // Critical path: advance cur by 2 steps in 4 cycles
                const __m128i cand2 = _mm_add_epi32(cur_pair, e2);
                cur = _mm_min_epi32(cand2, _mm_shuffle_epi32(cand2, _MM_SHUFFLE(3, 2, 3, 2)));
            }
            for (; t < t_end; ++t) {
                const __m128i v0 = _mm_loadu_si128(
                    reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
                const __m128i ct0 = _mm_add_epi32(
                    _mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 1, 0, 0)),
                    _mm_shuffle_epi32(v0, _MM_SHUFFLE(1, 0, 3, 2)));
                const __m128i ct0_hi = _mm_shuffle_epi32(ct0, _MM_SHUFFLE(3, 2, 3, 2));
                const __m128i w32_0 = _mm_sub_epi32(_mm_and_si128(_mm_cmpeq_epi32(ct0, ct0_hi), v_two32),
                                                    _mm_cmpgt_epi32(ct0, ct0_hi));
                cur = _mm_min_epi32(ct0, ct0_hi);
                const __m128i w8 = _mm_shuffle_epi8(w32_0, v_pack4);
                const uint16_t w2 = static_cast<uint16_t>(_mm_cvtsi128_si32(w8));
                memcpy(win_out + static_cast<size_t>(t) * 2u, &w2, 2u);
            }
            const __m128i m1 = _mm_min_epi32(cur, _mm_shuffle_epi32(cur, _MM_SHUFFLE(0, 1, 0, 1)));
            const int32_t smin = _mm_cvtsi128_si32(m1);
            if (smin > 0) {
                total_norm += static_cast<int64_t>(smin);
                cur = _mm_sub_epi32(cur, _mm_set1_epi32(smin));
            }
        }
        _mm_storel_epi64(reinterpret_cast<__m128i *>(end_metrics), cur);
        return total_norm;
    }

    if (delta_out == nullptr && line_code == 2u && total_steps >= 4u) {
        // 2-step Radix-4 tropical XMM 4-state Miller fastpath (4 cycles / 2 steps = 2.0 cycles/step!):
        // next[s] = min(cur_A + M_A, cur_B + M_B, cur_C + M_C) where M_A, M_B, M_C depend ONLY on bm0, bm1!
        const __m128i v_inf   = _mm_set1_epi32(kInfMetric);
        const __m128i v_two32 = _mm_set1_epi32(2);
        const __m128i v_two8  = _mm_set1_epi8(2);
        const __m128i v_pack4 = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);
        const __m128i v_st    = _mm_set1_epi32(static_cast<int32_t>(start_state & 3u));
        const __m128i v_idx   = _mm_setr_epi32(0, 1, 2, 3);
        __m128i cur = _mm_andnot_si128(_mm_cmpeq_epi32(v_st, v_idx), v_inf);

        for (uint32_t t = 0u; t < 3u; ++t) {
            const __m128i v_bm = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m128i bm_s = _mm_shuffle_epi32(v_bm, _MM_SHUFFLE(1, 3, 2, 0));
            const __m128i mp0  = _mm_shuffle_epi32(cur, _MM_SHUFFLE(0, 0, 2, 1));
            const __m128i mp1  = _mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 3, 3, 2));
            const __m128i gt   = _mm_cmpgt_epi32(mp0, mp1);
            const __m128i eq   = _mm_andnot_si128(_mm_cmpeq_epi32(mp0, v_inf), _mm_cmpeq_epi32(mp0, mp1));
            cur = _mm_min_epi32(_mm_add_epi32(_mm_min_epi32(mp0, mp1), bm_s), v_inf);

            const __m128i w8 = _mm_shuffle_epi8(_mm_sub_epi8(_mm_and_si128(eq, v_two8), gt), v_pack4);
            const int32_t w4 = _mm_cvtsi128_si32(w8);
            memcpy(win_out + static_cast<size_t>(t) * 4u, &w4, 4u);
        }

        (void)v_two32;
        const __m128i v_neg1_8 = _mm_set1_epi8(-1);
        const __m128i v_pos1_8 = _mm_set1_epi8(1);
        const __m128i v_lut021 = _mm_setr_epi8(0, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);

        int64_t total_norm = 0;
        for (uint32_t t0 = 3u; t0 < total_steps; t0 += 128u) {
            const uint32_t t_end = (total_steps - t0 > 128u) ? (t0 + 128u) : total_steps;
            uint32_t t = t0;
            for (; t + 3u < t_end; t += 4u) {
                const int32_t *bmp = step_bm4 + static_cast<size_t>(t) * 4u;
                const __m128i raw0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bmp));
                const __m128i raw1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bmp + 4u));
                const __m128i raw2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bmp + 8u));
                const __m128i raw3 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bmp + 12u));

                const __m128i bm0 = _mm_shuffle_epi32(raw0, _MM_SHUFFLE(1, 3, 2, 0));
                const __m128i bm1 = _mm_shuffle_epi32(raw1, _MM_SHUFFLE(1, 3, 2, 0));
                const __m128i eA0 = _mm_shuffle_epi32(raw0, _MM_SHUFFLE(0, 0, 3, 2));
                const __m128i eB0 = _mm_shuffle_epi32(raw0, _MM_SHUFFLE(2, 1, 1, 3));
                const __m128i mA0 = _mm_add_epi32(eA0, bm1);
                const __m128i mB0 = _mm_add_epi32(eB0, bm1);
                const __m128i mC0 = _mm_add_epi32(_mm_min_epi32(eA0, eB0), bm1);

                const __m128i bm2 = _mm_shuffle_epi32(raw2, _MM_SHUFFLE(1, 3, 2, 0));
                const __m128i bm3 = _mm_shuffle_epi32(raw3, _MM_SHUFFLE(1, 3, 2, 0));
                const __m128i eA2 = _mm_shuffle_epi32(raw2, _MM_SHUFFLE(0, 0, 3, 2));
                const __m128i eB2 = _mm_shuffle_epi32(raw2, _MM_SHUFFLE(2, 1, 1, 3));
                const __m128i mA2 = _mm_add_epi32(eA2, bm3);
                const __m128i mB2 = _mm_add_epi32(eB2, bm3);
                const __m128i mC2 = _mm_add_epi32(_mm_min_epi32(eA2, eB2), bm3);

                const __m128i p00  = _mm_shuffle_epi32(cur, _MM_SHUFFLE(0, 0, 2, 1));
                const __m128i p10  = _mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 3, 3, 2));
                const __m128i d0   = _mm_sub_epi32(p00, p10);
                const __m128i mid0 = _mm_add_epi32(_mm_min_epi32(p00, p10), bm0);
                const __m128i p01  = _mm_shuffle_epi32(mid0, _MM_SHUFFLE(0, 0, 2, 1));
                const __m128i p11  = _mm_shuffle_epi32(mid0, _MM_SHUFFLE(1, 3, 3, 2));
                const __m128i d1   = _mm_sub_epi32(p01, p11);

                const __m128i tA0 = _mm_add_epi32(_mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 2, 3, 2)), mA0);
                const __m128i tB0 = _mm_add_epi32(_mm_shuffle_epi32(cur, _MM_SHUFFLE(3, 0, 1, 0)), mB0);
                const __m128i tC0 = _mm_add_epi32(_mm_shuffle_epi32(cur, _MM_SHUFFLE(2, 1, 0, 3)), mC0);
                cur = _mm_min_epi32(_mm_min_epi32(tA0, tB0), tC0);

                const __m128i p02  = _mm_shuffle_epi32(cur, _MM_SHUFFLE(0, 0, 2, 1));
                const __m128i p12  = _mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 3, 3, 2));
                const __m128i d2   = _mm_sub_epi32(p02, p12);
                const __m128i mid2 = _mm_add_epi32(_mm_min_epi32(p02, p12), bm2);
                const __m128i p03  = _mm_shuffle_epi32(mid2, _MM_SHUFFLE(0, 0, 2, 1));
                const __m128i p13  = _mm_shuffle_epi32(mid2, _MM_SHUFFLE(1, 3, 3, 2));
                const __m128i d3   = _mm_sub_epi32(p03, p13);

                const __m128i tA2 = _mm_add_epi32(_mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 2, 3, 2)), mA2);
                const __m128i tB2 = _mm_add_epi32(_mm_shuffle_epi32(cur, _MM_SHUFFLE(3, 0, 1, 0)), mB2);
                const __m128i tC2 = _mm_add_epi32(_mm_shuffle_epi32(cur, _MM_SHUFFLE(2, 1, 0, 3)), mC2);
                cur = _mm_min_epi32(_mm_min_epi32(tA2, tB2), tC2);

                const __m128i d8  = _mm_packs_epi16(_mm_packs_epi32(d0, d1), _mm_packs_epi32(d2, d3));
                const __m128i cl8 = _mm_min_epi8(_mm_max_epi8(d8, v_neg1_8), v_pos1_8);
                const __m128i w16 = _mm_shuffle_epi8(v_lut021, _mm_add_epi8(cl8, v_pos1_8));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(win_out + static_cast<size_t>(t) * 4u), w16);
            }
            for (; t < t_end; ++t) {
                const __m128i v_bm = _mm_loadu_si128(
                    reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
                const __m128i bm_s = _mm_shuffle_epi32(v_bm, _MM_SHUFFLE(1, 3, 2, 0));
                const __m128i mp0  = _mm_shuffle_epi32(cur, _MM_SHUFFLE(0, 0, 2, 1));
                const __m128i mp1  = _mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 3, 3, 2));
                const __m128i d0   = _mm_sub_epi32(mp0, mp1);
                cur = _mm_add_epi32(_mm_min_epi32(mp0, mp1), bm_s);

                const __m128i d16 = _mm_packs_epi32(d0, d0);
                const __m128i d8  = _mm_packs_epi16(d16, d16);
                const __m128i cl8 = _mm_min_epi8(_mm_max_epi8(d8, v_neg1_8), v_pos1_8);
                const int32_t w4  = _mm_cvtsi128_si32(_mm_shuffle_epi8(v_lut021, _mm_add_epi8(cl8, v_pos1_8)));
                memcpy(win_out + static_cast<size_t>(t) * 4u, &w4, 4u);
            }
            const __m128i m1 = _mm_min_epi32(cur, _mm_shuffle_epi32(cur, _MM_SHUFFLE(1, 0, 3, 2)));
            const __m128i m2 = _mm_min_epi32(m1, _mm_shuffle_epi32(m1, _MM_SHUFFLE(2, 3, 0, 1)));
            const int32_t smin = _mm_cvtsi128_si32(m2);
            if (smin > 0) {
                total_norm += static_cast<int64_t>(smin);
                cur = _mm_sub_epi32(cur, _mm_set1_epi32(smin));
            }
        }
        _mm_storeu_si128(reinterpret_cast<__m128i *>(end_metrics), cur);
        return total_norm;
    }
    return scalar_line_acs_entry(
        step_bm4, total_steps, line_code, start_state, end_metrics, win_out, delta_out);
}

static inline void wava_closed_origins_avx2(
    const uint8_t *pass_win_out,
    uint32_t total_steps,
    uint32_t num_states,
    uint8_t *orig_scratch,
    uint8_t *closed_out) noexcept {
    if (num_states == 256u) {
        alignas(32) static constexpr uint8_t kId256[256] = {
              0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
             16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
             32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
             48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63,
             64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79,
             80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95,
             96, 97, 98, 99,100,101,102,103,104,105,106,107,108,109,110,111,
            112,113,114,115,116,117,118,119,120,121,122,123,124,125,126,127,
            128,129,130,131,132,133,134,135,136,137,138,139,140,141,142,143,
            144,145,146,147,148,149,150,151,152,153,154,155,156,157,158,159,
            160,161,162,163,164,165,166,167,168,169,170,171,172,173,174,175,
            176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,
            192,193,194,195,196,197,198,199,200,201,202,203,204,205,206,207,
            208,209,210,211,212,213,214,215,216,217,218,219,220,221,222,223,
            224,225,226,227,228,229,230,231,232,233,234,235,236,237,238,239,
            240,241,242,243,244,245,246,247,248,249,250,251,252,253,254,255
        };
        const __m256i v_zero = _mm256_setzero_si256();
        const __m256i v_one  = _mm256_set1_epi8(1);
        const size_t pass_bytes = static_cast<size_t>(total_steps) * 256u;
        const uint32_t n_passes = (pass_bytes > 0u && pass_win_out[2u * pass_bytes] == 0xFFu) ? 2u : 4u;

        for (uint32_t pass = 0u; pass < n_passes; ++pass) {
            const uint8_t *pw = pass_win_out + static_cast<size_t>(pass) * pass_bytes;
            __m256i oy0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + 0u));
            __m256i oy1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + 32u));
            __m256i oy2 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + 64u));
            __m256i oy3 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + 96u));
            __m256i oy4 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + 128u));
            __m256i oy5 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + 160u));
            __m256i oy6 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + 192u));
            __m256i oy7 = _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + 224u));

            for (uint32_t t = 0u; t < total_steps; ++t) {
                const uint8_t *w_row = pw + static_cast<size_t>(t) * 256u;

                #define BOBCAT_ORIG_PAIR_AVX2(O_LO, O_HI, NO_A, NO_B, BASE)                      \
                    __m256i NO_A, NO_B;                                                          \
                    do {                                                                         \
                        const __m256i plo = _mm256_permute4x64_epi64(O_LO, 0xD8);                \
                        const __m256i phi = _mm256_permute4x64_epi64(O_HI, 0xD8);                \
                        const __m256i eq_a = _mm256_cmpeq_epi8(                                  \
                            _mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(w_row + (BASE))), v_one), v_zero); \
                        const __m256i eq_b = _mm256_cmpeq_epi8(                                  \
                            _mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(w_row + (BASE) + 32u)), v_one), v_zero); \
                        NO_A = _mm256_blendv_epi8(_mm256_unpacklo_epi8(phi, phi), _mm256_unpacklo_epi8(plo, plo), eq_a); \
                        NO_B = _mm256_blendv_epi8(_mm256_unpackhi_epi8(phi, phi), _mm256_unpackhi_epi8(plo, plo), eq_b); \
                    } while (0)

                BOBCAT_ORIG_PAIR_AVX2(oy0, oy4, n0, n1, 0u);
                BOBCAT_ORIG_PAIR_AVX2(oy1, oy5, n2, n3, 64u);
                BOBCAT_ORIG_PAIR_AVX2(oy2, oy6, n4, n5, 128u);
                BOBCAT_ORIG_PAIR_AVX2(oy3, oy7, n6, n7, 192u);
                #undef BOBCAT_ORIG_PAIR_AVX2

                oy0 = n0; oy1 = n1; oy2 = n2; oy3 = n3;
                oy4 = n4; oy5 = n5; oy6 = n6; oy7 = n7;
            }

            uint8_t *c_dst = closed_out + static_cast<size_t>(pass) * 256u;
            #define BOBCAT_STORE_CLOSED_AVX2(OY, BASE)                                           \
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(c_dst + (BASE)),                 \
                    _mm256_and_si256(_mm256_cmpeq_epi8(OY, _mm256_load_si256(reinterpret_cast<const __m256i *>(kId256 + (BASE)))), v_one))
            BOBCAT_STORE_CLOSED_AVX2(oy0, 0u);
            BOBCAT_STORE_CLOSED_AVX2(oy1, 32u);
            BOBCAT_STORE_CLOSED_AVX2(oy2, 64u);
            BOBCAT_STORE_CLOSED_AVX2(oy3, 96u);
            BOBCAT_STORE_CLOSED_AVX2(oy4, 128u);
            BOBCAT_STORE_CLOSED_AVX2(oy5, 160u);
            BOBCAT_STORE_CLOSED_AVX2(oy6, 192u);
            BOBCAT_STORE_CLOSED_AVX2(oy7, 224u);
            #undef BOBCAT_STORE_CLOSED_AVX2
            if (n_passes == 2u && pass == 1u) {
                for (uint32_t dp = 2u; dp < 4u; ++dp) {
                    uint8_t *dup = closed_out + static_cast<size_t>(dp) * 256u;
                    for (uint32_t off = 0u; off < 256u; off += 32u) {
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dup + off),
                            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(c_dst + off)));
                    }
                }
            }
        }
        return;
    }
    kern::scalar_wava_closed_origins(pass_win_out, total_steps, num_states, orig_scratch, closed_out);
}

static inline void build_step_bm4_unp_avx2(
    const int16_t *llrs_q8,
    uint32_t total_steps,
    int32_t *step_bm4) noexcept {
    const __m256i v_zero = _mm256_setzero_si256();
    uint32_t t = 0u;
    for (; t + 4u <= total_steps; t += 4u) {
        // Load 8 int16 LLRs = 4 steps: [e0_0, e1_0, e0_1, e1_1, e0_2, e1_2, e0_3, e1_3]
        const __m128i raw16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(llrs_q8 + 2u * t));
        const __m256i e32 = _mm256_cvtepi16_epi32(raw16);
        const __m256i pos = _mm256_max_epi32(e32, v_zero); // c_1
        const __m256i neg = _mm256_max_epi32(_mm256_sub_epi32(v_zero, e32), v_zero); // c_0
        // Within each 128-bit lane (2 steps = 4 dwords: [t0_e0, t0_e1, t1_e0, t1_e1]):
        // step a (lanes 0,1): c0_0=neg[0], c0_1=pos[0], c1_0=neg[1], c1_1=pos[1]
        const __m256i e0_01 = _mm256_unpacklo_epi32(neg, pos); // [t0: c0_0, c0_1, c1_0, c1_1 | t2: ...]
        const __m256i e1_01 = _mm256_unpackhi_epi32(neg, pos); // [t1: c0_0, c0_1, c1_0, c1_1 | t3: ...]
        const __m256i a_c0 = _mm256_shuffle_epi32(e0_01, _MM_SHUFFLE(1, 1, 0, 0));
        const __m256i a_c1 = _mm256_shuffle_epi32(e0_01, _MM_SHUFFLE(3, 2, 3, 2));
        const __m256i bm_0_2 = _mm256_add_epi32(a_c0, a_c1); // [bm4(t0) | bm4(t2)]

        const __m256i b_c0 = _mm256_shuffle_epi32(e1_01, _MM_SHUFFLE(1, 1, 0, 0));
        const __m256i b_c1 = _mm256_shuffle_epi32(e1_01, _MM_SHUFFLE(3, 2, 3, 2));
        const __m256i bm_1_3 = _mm256_add_epi32(b_c0, b_c1); // [bm4(t1) | bm4(t3)]

        _mm256_storeu_si256(reinterpret_cast<__m256i *>(step_bm4 + 4u * t),
                            _mm256_permute2x128_si256(bm_0_2, bm_1_3, 0x20));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(step_bm4 + 4u * t + 8u),
                            _mm256_permute2x128_si256(bm_0_2, bm_1_3, 0x31));
    }
    kern::scalar_build_step_bm4_unp_range(llrs_q8, t, total_steps, step_bm4);
}

} // namespace bobcat::viterbi::avx2_core

#endif // BOBCAT_VITERBI_AVX2_COMMON_HPP
