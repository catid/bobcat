/*
 * Bobcat (BOBCAT_1.0) — Shared zero-spill 512-bit AVX-512 (F+BW+VL, no DQ) ACS/WAVA/MLSE cores
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VITERBI_AVX512_COMMON_HPP
#define BOBCAT_VITERBI_AVX512_COMMON_HPP

#include <immintrin.h>
#include "viterbi/avx2_common.hpp"

namespace bobcat::viterbi::avx512_core {

static inline int32_t avx512_hmin_epi32(__m512i v) noexcept {
    const __m256i lo = _mm512_castsi512_si256(v);
    const __m256i hi = _mm512_extracti64x4_epi64(v, 1);
    return avx2_core::avx2_hmin_epi32(_mm256_min_epi32(lo, hi));
}

static inline void avx512_store_win16(__mmask16 k_win, __m512i v_ones32, uint8_t *dst16) noexcept {
    const __m128i b16 = _mm512_cvtepi32_epi8(_mm512_maskz_mov_epi32(k_win, v_ones32));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst16), b16);
}

static inline void avx512_store_win_eq16(
    __mmask16 k_win, __mmask16 k_eq, __m512i v_ones32, uint8_t *dst16) noexcept {
    const __m512i v_twos32 = _mm512_add_epi32(v_ones32, v_ones32);
    const __m512i w32 = _mm512_mask_mov_epi32(_mm512_maskz_mov_epi32(k_win, v_ones32), k_eq, v_twos32);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst16), _mm512_cvtepi32_epi8(w32));
}

static inline int64_t conv_acs_avx512(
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
    if (num_states == 8u) {
        return avx2_core::conv_acs_avx2(
            step_bm4, total_steps, data_steps, num_states, start_state,
            plan, metric_a, metric_b, win_out, delta_out);
    }

    BOBCAT_VIT_NO_AUTOVEC
    for (uint32_t s = 0u; s < num_states; ++s) {
        metric_a[s] = (s == start_state) ? 0 : kInfMetric;
    }

    const __m512i v_inf = _mm512_set1_epi32(kInfMetric);
    const __m512i v_ones32 = _mm512_set1_epi32(1);
    const __m512i v_neg1 = _mm512_set1_epi32(-1);
    const __m512i v_exp_lo = _mm512_setr_epi32(0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7);
    const __m512i v_exp_hi = _mm512_setr_epi32(8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15);
    static constexpr __mmask16 kEven16 = static_cast<__mmask16>(0x5555u);
    static constexpr __mmask16 kOdd16 = static_cast<__mmask16>(0xAAAAu);

    if (num_states == 16u) {
        // K=5 (incl. M17 LSF): all 16 int32 states reside 100% in 1 ZMM register
        __m512i v_cur = _mm512_loadu_si512(metric_a);
        const __m512i s0 = _mm512_load_si512(plan->sel32_p0);
        const __m512i s1 = _mm512_load_si512(plan->sel32_p1);
        int64_t total_norm = 0;

        for (uint32_t t = 0u; t < total_steps; ++t) {
            const __m128i bm128 = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m512i v_bm = _mm512_broadcast_i32x4(bm128);
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, v_cur),
                _mm512_permutexvar_epi32(s0, v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, v_cur),
                _mm512_permutexvar_epi32(s1, v_bm)));

            __mmask16 k_win = _mm512_cmplt_epi32_mask(c1, c0);
            __mmask16 k_eq = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf));
            __m512i best = _mm512_min_epi32(c0, c1);
            const bool is_tail = (t >= data_steps);
            if (is_tail) {
                k_win = static_cast<__mmask16>(k_win & kEven16);
                k_eq = static_cast<__mmask16>(k_eq & kEven16);
                best = _mm512_mask_mov_epi32(best, kOdd16, v_inf);
            }
            avx512_store_win_eq16(k_win, k_eq, v_ones32, win_out + static_cast<size_t>(t) * 16u);

            if (delta_out != nullptr) {
                const __m512i diff = _mm512_sub_epi32(_mm512_max_epi32(c0, c1), best);
                __mmask16 k_inv = static_cast<__mmask16>(
                    _mm512_cmpeq_epi32_mask(c0, v_inf) | _mm512_cmpeq_epi32_mask(c1, v_inf));
                if (is_tail) {
                    k_inv = static_cast<__mmask16>(k_inv | kOdd16);
                }
                _mm512_storeu_si512(delta_out + static_cast<size_t>(t) * 16u,
                                    _mm512_mask_mov_epi32(diff, k_inv, v_neg1));
            }

            if ((((t + 1u) & 7u) == 0u) || is_tail || ((t + 1u) == total_steps)) {
                const int32_t smin = avx512_hmin_epi32(best);
                if (smin > 0 && smin < kInfMetric) {
                    total_norm += static_cast<int64_t>(smin);
                    const __mmask16 k_reach = _mm512_cmplt_epi32_mask(best, v_inf);
                    best = _mm512_mask_sub_epi32(best, k_reach, best, _mm512_set1_epi32(smin));
                }
            }
            v_cur = best;
        }
        _mm512_storeu_si512(metric_a, v_cur);
        return total_norm;
    }

    if (num_states == 64u) {
        // K=7 list-1 fast path: all 64 int32 states reside 100% in 4 ZMM registers
        __m512i st0 = _mm512_loadu_si512(metric_a);
        __m512i st1 = _mm512_loadu_si512(metric_a + 16u);
        __m512i st2 = _mm512_loadu_si512(metric_a + 32u);
        __m512i st3 = _mm512_loadu_si512(metric_a + 48u);
        int64_t total_norm = 0;

        for (uint32_t t = 0u; t < total_steps; ++t) {
            const __m128i bm128 = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m512i v_bm = _mm512_broadcast_i32x4(bm128);
            uint8_t *w_row = win_out + static_cast<size_t>(t) * 64u;
            const bool is_tail = (t >= data_steps);

            // Block 0 (s = 0..31 from st0, st2)
            __m512i c0_0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st0),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p0), v_bm)));
            __m512i c1_0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st2),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p1), v_bm)));
            __mmask16 kw0 = _mm512_cmplt_epi32_mask(c1_0, c0_0);
            __m512i nx0 = _mm512_min_epi32(c0_0, c1_0);

            __m512i c0_1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st0),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p0 + 16u), v_bm)));
            __m512i c1_1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st2),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p1 + 16u), v_bm)));
            __mmask16 kw1 = _mm512_cmplt_epi32_mask(c1_1, c0_1);
            __m512i nx1 = _mm512_min_epi32(c0_1, c1_1);

            // Block 1 (s = 32..63 from st1, st3)
            __m512i c0_2 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st1),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p0 + 32u), v_bm)));
            __m512i c1_2 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st3),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p1 + 32u), v_bm)));
            __mmask16 kw2 = _mm512_cmplt_epi32_mask(c1_2, c0_2);
            __m512i nx2 = _mm512_min_epi32(c0_2, c1_2);

            __m512i c0_3 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st1),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p0 + 48u), v_bm)));
            __m512i c1_3 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st3),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p1 + 48u), v_bm)));
            __mmask16 kw3 = _mm512_cmplt_epi32_mask(c1_3, c0_3);
            __m512i nx3 = _mm512_min_epi32(c0_3, c1_3);

            __mmask16 ke0 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0_0, c1_0) & _mm512_cmplt_epi32_mask(c0_0, v_inf));
            __mmask16 ke1 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0_1, c1_1) & _mm512_cmplt_epi32_mask(c0_1, v_inf));
            __mmask16 ke2 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0_2, c1_2) & _mm512_cmplt_epi32_mask(c0_2, v_inf));
            __mmask16 ke3 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0_3, c1_3) & _mm512_cmplt_epi32_mask(c0_3, v_inf));
            if (is_tail) {
                kw0 = static_cast<__mmask16>(kw0 & kEven16);
                kw1 = static_cast<__mmask16>(kw1 & kEven16);
                kw2 = static_cast<__mmask16>(kw2 & kEven16);
                kw3 = static_cast<__mmask16>(kw3 & kEven16);
                ke0 = static_cast<__mmask16>(ke0 & kEven16);
                ke1 = static_cast<__mmask16>(ke1 & kEven16);
                ke2 = static_cast<__mmask16>(ke2 & kEven16);
                ke3 = static_cast<__mmask16>(ke3 & kEven16);
                nx0 = _mm512_mask_mov_epi32(nx0, kOdd16, v_inf);
                nx1 = _mm512_mask_mov_epi32(nx1, kOdd16, v_inf);
                nx2 = _mm512_mask_mov_epi32(nx2, kOdd16, v_inf);
                nx3 = _mm512_mask_mov_epi32(nx3, kOdd16, v_inf);
            }

            avx512_store_win_eq16(kw0, ke0, v_ones32, w_row);
            avx512_store_win_eq16(kw1, ke1, v_ones32, w_row + 16u);
            avx512_store_win_eq16(kw2, ke2, v_ones32, w_row + 32u);
            avx512_store_win_eq16(kw3, ke3, v_ones32, w_row + 48u);

            if (delta_out != nullptr) {
                uint32_t *d_row = delta_out + static_cast<size_t>(t) * 64u;
                const __mmask16 tail_m = is_tail ? kOdd16 : static_cast<__mmask16>(0u);
                #define BOBCAT_K7_STORE_DELTA(C0, C1, BEST, OFF)                                        \
                    do {                                                                                \
                        const __m512i df = _mm512_sub_epi32(_mm512_max_epi32(C0, C1), BEST);            \
                        const __mmask16 ki = static_cast<__mmask16>(                                    \
                            _mm512_cmpeq_epi32_mask(C0, v_inf) | _mm512_cmpeq_epi32_mask(C1, v_inf) | tail_m); \
                        _mm512_storeu_si512(d_row + (OFF), _mm512_mask_mov_epi32(df, ki, v_neg1));      \
                    } while (0)
                BOBCAT_K7_STORE_DELTA(c0_0, c1_0, nx0, 0u);
                BOBCAT_K7_STORE_DELTA(c0_1, c1_1, nx1, 16u);
                BOBCAT_K7_STORE_DELTA(c0_2, c1_2, nx2, 32u);
                BOBCAT_K7_STORE_DELTA(c0_3, c1_3, nx3, 48u);
                #undef BOBCAT_K7_STORE_DELTA
            }

            if ((((t + 1u) & 7u) == 0u) || is_tail || ((t + 1u) == total_steps)) {
                const __m512i m01 = _mm512_min_epi32(nx0, nx1);
                const __m512i m23 = _mm512_min_epi32(nx2, nx3);
                const int32_t smin = avx512_hmin_epi32(_mm512_min_epi32(m01, m23));
                if (smin > 0 && smin < kInfMetric) {
                    total_norm += static_cast<int64_t>(smin);
                    const __m512i v_sm = _mm512_set1_epi32(smin);
                    nx0 = _mm512_mask_sub_epi32(nx0, _mm512_cmplt_epi32_mask(nx0, v_inf), nx0, v_sm);
                    nx1 = _mm512_mask_sub_epi32(nx1, _mm512_cmplt_epi32_mask(nx1, v_inf), nx1, v_sm);
                    nx2 = _mm512_mask_sub_epi32(nx2, _mm512_cmplt_epi32_mask(nx2, v_inf), nx2, v_sm);
                    nx3 = _mm512_mask_sub_epi32(nx3, _mm512_cmplt_epi32_mask(nx3, v_inf), nx3, v_sm);
                }
            }
            st0 = nx0;
            st1 = nx1;
            st2 = nx2;
            st3 = nx3;
        }
        _mm512_storeu_si512(metric_a, st0);
        _mm512_storeu_si512(metric_a + 16u, st1);
        _mm512_storeu_si512(metric_a + 32u, st2);
        _mm512_storeu_si512(metric_a + 48u, st3);
        return total_norm;
    }

    if (num_states == 256u && delta_out == nullptr) {
        int32_t max_bm = 0;
        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t i = 0u; i < 4u * total_steps; ++i) {
            if (step_bm4[i] > max_bm) {
                max_bm = step_bm4[i];
            }
        }
        // Proven spread bound: <= 8 * max_bm after norm + 4 * max_bm over 4 steps = 12 * max_bm <= 60000 < kInf16
        if (max_bm <= 5000) {
            static constexpr uint16_t kInf16 = 0xFFF0u;
            alignas(64) static constexpr uint16_t kDupLo16[32] = {
                0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7,
                8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15
            };
            alignas(64) static constexpr uint16_t kDupHi16[32] = {
                16, 16, 17, 17, 18, 18, 19, 19, 20, 20, 21, 21, 22, 22, 23, 23,
                24, 24, 25, 25, 26, 26, 27, 27, 28, 28, 29, 29, 30, 30, 31, 31
            };
            const __m512i v_dup_lo16 = _mm512_load_si512(kDupLo16);
            const __m512i v_dup_hi16 = _mm512_load_si512(kDupHi16);
            const __m512i v_inf16 = _mm512_set1_epi16(static_cast<int16_t>(kInf16));
            const __m256i v_ones256 = _mm256_set1_epi8(1);
            const __m256i v_twos256 = _mm256_set1_epi8(2);

            const uint32_t blk = start_state >> 5u;
            const __mmask32 keep_inf = static_cast<__mmask32>(~(uint32_t{1} << (start_state & 31u)));
            __m512i st0 = (blk == 0u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;
            __m512i st1 = (blk == 1u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;
            __m512i st2 = (blk == 2u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;
            __m512i st3 = (blk == 3u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;
            __m512i st4 = (blk == 4u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;
            __m512i st5 = (blk == 5u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;
            __m512i st6 = (blk == 6u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;
            __m512i st7 = (blk == 7u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;

            int64_t total_norm = 0;
            for (uint32_t t = 0u; t < total_steps; ++t) {
                const __m128i bm32 = _mm_loadu_si128(
                    reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
                const __m128i bm16 = _mm_packus_epi32(bm32, bm32);
                const __m512i v_bm16 = _mm512_broadcast_i32x4(bm16);
                uint8_t *w_row = win_out + static_cast<size_t>(t) * 256u;
                const bool is_tail = (t >= data_steps);

                #define BOBCAT_CONV_K9_PAIR(ST_LO, ST_HI, OUT_A, OUT_B, BASE)                          \
                    __m512i OUT_A, OUT_B;                                                              \
                    do {                                                                               \
                        const __m512i c0a = _mm512_min_epu16(v_inf16, _mm512_adds_epu16(               \
                            _mm512_permutexvar_epi16(v_dup_lo16, ST_LO),                               \
                            _mm512_permutexvar_epi16(_mm512_load_si512(plan->sel16_p0 + (BASE)), v_bm16))); \
                        const __m512i c1a = _mm512_min_epu16(v_inf16, _mm512_adds_epu16(               \
                            _mm512_permutexvar_epi16(v_dup_lo16, ST_HI),                               \
                            _mm512_permutexvar_epi16(_mm512_load_si512(plan->sel16_p1 + (BASE)), v_bm16))); \
                        __mmask32 kwa = _mm512_cmplt_epu16_mask(c1a, c0a);                             \
                        __mmask32 kea = static_cast<__mmask32>(                                        \
                            _mm512_cmpeq_epu16_mask(c0a, c1a) & _mm512_cmplt_epu16_mask(c0a, v_inf16));\
                        OUT_A = _mm512_min_epu16(c0a, c1a);                                            \
                        if (is_tail) {                                                                 \
                            kwa &= 0x55555555u;                                                        \
                            kea &= 0x55555555u;                                                        \
                            OUT_A = _mm512_mask_mov_epi16(OUT_A, 0xAAAAAAAAu, v_inf16);                \
                        }                                                                              \
                        _mm256_storeu_si256(                                                           \
                            reinterpret_cast<__m256i *>(w_row + (BASE)),                               \
                            _mm256_mask_mov_epi8(_mm256_maskz_mov_epi8(kwa, v_ones256), kea, v_twos256)); \
                        const __m512i c0b = _mm512_min_epu16(v_inf16, _mm512_adds_epu16(               \
                            _mm512_permutexvar_epi16(v_dup_hi16, ST_LO),                               \
                            _mm512_permutexvar_epi16(_mm512_load_si512(plan->sel16_p0 + (BASE) + 32u), v_bm16))); \
                        const __m512i c1b = _mm512_min_epu16(v_inf16, _mm512_adds_epu16(               \
                            _mm512_permutexvar_epi16(v_dup_hi16, ST_HI),                               \
                            _mm512_permutexvar_epi16(_mm512_load_si512(plan->sel16_p1 + (BASE) + 32u), v_bm16))); \
                        __mmask32 kwb = _mm512_cmplt_epu16_mask(c1b, c0b);                             \
                        __mmask32 keb = static_cast<__mmask32>(                                        \
                            _mm512_cmpeq_epu16_mask(c0b, c1b) & _mm512_cmplt_epu16_mask(c0b, v_inf16));\
                        OUT_B = _mm512_min_epu16(c0b, c1b);                                            \
                        if (is_tail) {                                                                 \
                            kwb &= 0x55555555u;                                                        \
                            keb &= 0x55555555u;                                                        \
                            OUT_B = _mm512_mask_mov_epi16(OUT_B, 0xAAAAAAAAu, v_inf16);                \
                        }                                                                              \
                        _mm256_storeu_si256(                                                           \
                            reinterpret_cast<__m256i *>(w_row + (BASE) + 32u),                         \
                            _mm256_mask_mov_epi8(_mm256_maskz_mov_epi8(kwb, v_ones256), keb, v_twos256)); \
                    } while (0)

                BOBCAT_CONV_K9_PAIR(st0, st4, a0, a1, 0u);
                BOBCAT_CONV_K9_PAIR(st1, st5, a2, a3, 64u);
                BOBCAT_CONV_K9_PAIR(st2, st6, a4, a5, 128u);
                BOBCAT_CONV_K9_PAIR(st3, st7, a6, a7, 192u);
                #undef BOBCAT_CONV_K9_PAIR

                if ((((t + 1u) & 3u) == 0u) || ((t + 1u) == total_steps)) {
                    const __m512i m0123 = _mm512_min_epu16(_mm512_min_epu16(a0, a1), _mm512_min_epu16(a2, a3));
                    const __m512i m4567 = _mm512_min_epu16(_mm512_min_epu16(a4, a5), _mm512_min_epu16(a6, a7));
                    const __m512i m512 = _mm512_min_epu16(m0123, m4567);
                    const __m256i m256 = _mm256_min_epu16(
                        _mm512_castsi512_si256(m512), _mm512_extracti64x4_epi64(m512, 1));
                    const __m128i m128 = _mm_min_epu16(
                        _mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
                    const uint16_t smin = static_cast<uint16_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(m128)) & 0xFFFF);
                    if (smin != 0u && smin < kInf16) {
                        total_norm += static_cast<int64_t>(smin);
                        const __m512i vs = _mm512_set1_epi16(static_cast<int16_t>(smin));
                        a0 = _mm512_mask_sub_epi16(a0, _mm512_cmplt_epu16_mask(a0, v_inf16), a0, vs);
                        a1 = _mm512_mask_sub_epi16(a1, _mm512_cmplt_epu16_mask(a1, v_inf16), a1, vs);
                        a2 = _mm512_mask_sub_epi16(a2, _mm512_cmplt_epu16_mask(a2, v_inf16), a2, vs);
                        a3 = _mm512_mask_sub_epi16(a3, _mm512_cmplt_epu16_mask(a3, v_inf16), a3, vs);
                        a4 = _mm512_mask_sub_epi16(a4, _mm512_cmplt_epu16_mask(a4, v_inf16), a4, vs);
                        a5 = _mm512_mask_sub_epi16(a5, _mm512_cmplt_epu16_mask(a5, v_inf16), a5, vs);
                        a6 = _mm512_mask_sub_epi16(a6, _mm512_cmplt_epu16_mask(a6, v_inf16), a6, vs);
                        a7 = _mm512_mask_sub_epi16(a7, _mm512_cmplt_epu16_mask(a7, v_inf16), a7, vs);
                    }
                }

                st0 = a0; st1 = a1; st2 = a2; st3 = a3;
                st4 = a4; st5 = a5; st6 = a6; st7 = a7;
            }

            const __m512i v_k16_32 = _mm512_set1_epi32(static_cast<int32_t>(kInf16));
            auto store32_inf = [&](int32_t *dst, __m512i v16) noexcept {
                const __m512i lo32 = _mm512_cvtepu16_epi32(_mm512_castsi512_si256(v16));
                const __m512i hi32 = _mm512_cvtepu16_epi32(_mm512_extracti64x4_epi64(v16, 1));
                _mm512_storeu_si512(dst,       _mm512_mask_mov_epi32(lo32, _mm512_cmpeq_epi32_mask(lo32, v_k16_32), v_inf));
                _mm512_storeu_si512(dst + 16u, _mm512_mask_mov_epi32(hi32, _mm512_cmpeq_epi32_mask(hi32, v_k16_32), v_inf));
            };
            store32_inf(metric_a + 0u,   st0);
            store32_inf(metric_a + 32u,  st1);
            store32_inf(metric_a + 64u,  st2);
            store32_inf(metric_a + 96u,  st3);
            store32_inf(metric_a + 128u, st4);
            store32_inf(metric_a + 160u, st5);
            store32_inf(metric_a + 192u, st6);
            store32_inf(metric_a + 224u, st7);
            return total_norm;
        }
    }

    // General S = 64 (list > 1) or S = 256: zero-spill 32-state L1D tile (<= 11/32 ZMMs)
    const uint32_t half = num_states >> 1u;
    int32_t *cur = metric_a;
    int32_t *nxt = metric_b;
    int64_t total_norm = 0;

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const __m128i bm128 = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
        const __m512i v_bm = _mm512_broadcast_i32x4(bm128);
        uint8_t *w_row = win_out + static_cast<size_t>(t) * num_states;
        uint32_t *d_row = (delta_out != nullptr) ? (delta_out + static_cast<size_t>(t) * num_states) : nullptr;
        const bool is_tail = (t >= data_steps);
        __m512i v_min_acc = v_inf;

        for (uint32_t s = 0u; s < num_states; s += 32u) {
            const uint32_t u = s >> 1u;
            const __m512i p0 = _mm512_loadu_si512(cur + u);
            const __m512i p1 = _mm512_loadu_si512(cur + u + half);

            const __m512i c0_a = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, p0),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p0 + s), v_bm)));
            const __m512i c1_a = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, p1),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p1 + s), v_bm)));

            const __m512i c0_b = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, p0),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p0 + s + 16u), v_bm)));
            const __m512i c1_b = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, p1),
                _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p1 + s + 16u), v_bm)));

            __mmask16 kw_a = _mm512_cmplt_epi32_mask(c1_a, c0_a);
            __mmask16 kw_b = _mm512_cmplt_epi32_mask(c1_b, c0_b);
            __m512i best_a = _mm512_min_epi32(c0_a, c1_a);
            __m512i best_b = _mm512_min_epi32(c0_b, c1_b);

            __mmask16 ke_a = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0_a, c1_a) & _mm512_cmplt_epi32_mask(c0_a, v_inf));
            __mmask16 ke_b = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0_b, c1_b) & _mm512_cmplt_epi32_mask(c0_b, v_inf));
            if (is_tail) {
                kw_a = static_cast<__mmask16>(kw_a & kEven16);
                kw_b = static_cast<__mmask16>(kw_b & kEven16);
                ke_a = static_cast<__mmask16>(ke_a & kEven16);
                ke_b = static_cast<__mmask16>(ke_b & kEven16);
                best_a = _mm512_mask_mov_epi32(best_a, kOdd16, v_inf);
                best_b = _mm512_mask_mov_epi32(best_b, kOdd16, v_inf);
            }

            _mm512_storeu_si512(nxt + s, best_a);
            _mm512_storeu_si512(nxt + s + 16u, best_b);
            v_min_acc = _mm512_min_epi32(v_min_acc, _mm512_min_epi32(best_a, best_b));
            avx512_store_win_eq16(kw_a, ke_a, v_ones32, w_row + s);
            avx512_store_win_eq16(kw_b, ke_b, v_ones32, w_row + s + 16u);

            if (d_row != nullptr) {
                const __m512i diff_a = _mm512_sub_epi32(_mm512_max_epi32(c0_a, c1_a), best_a);
                const __m512i diff_b = _mm512_sub_epi32(_mm512_max_epi32(c0_b, c1_b), best_b);
                __mmask16 inv_a = static_cast<__mmask16>(
                    _mm512_cmpeq_epi32_mask(c0_a, v_inf) | _mm512_cmpeq_epi32_mask(c1_a, v_inf));
                __mmask16 inv_b = static_cast<__mmask16>(
                    _mm512_cmpeq_epi32_mask(c0_b, v_inf) | _mm512_cmpeq_epi32_mask(c1_b, v_inf));
                if (is_tail) {
                    inv_a = static_cast<__mmask16>(inv_a | kOdd16);
                    inv_b = static_cast<__mmask16>(inv_b | kOdd16);
                }
                _mm512_storeu_si512(d_row + s, _mm512_mask_mov_epi32(diff_a, inv_a, v_neg1));
                _mm512_storeu_si512(d_row + s + 16u, _mm512_mask_mov_epi32(diff_b, inv_b, v_neg1));
            }
        }

        const int32_t step_min = avx512_hmin_epi32(v_min_acc);
        if (step_min > 0 && step_min < kInfMetric) {
            total_norm += static_cast<int64_t>(step_min);
            const __m512i v_smin = _mm512_set1_epi32(step_min);
            for (uint32_t s = 0u; s < num_states; s += 16u) {
                const __m512i v = _mm512_loadu_si512(nxt + s);
                const __mmask16 kr = _mm512_cmplt_epi32_mask(v, v_inf);
                _mm512_storeu_si512(nxt + s, _mm512_mask_sub_epi32(v, kr, v, v_smin));
            }
        }
        int32_t *tmp = cur;
        cur = nxt;
        nxt = tmp;
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 16u) {
            _mm512_storeu_si512(metric_a + s, _mm512_loadu_si512(cur + s));
        }
    }
    return total_norm;
}

static inline void circular_wava4_avx512(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t num_states,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    if (num_states == 8u) {
        avx2_core::circular_wava4_avx2(
            step_bm4, total_steps, num_states, plan,
            metric_a, metric_b, pass_win_out, pass1_end_metrics);
        return;
    }

    const __m512i v_zero = _mm512_setzero_si512();
    const __m512i v_inf = _mm512_set1_epi32(kInfMetric);
    const __m512i v_ones32 = _mm512_set1_epi32(1);
    const __m512i v_exp_lo = _mm512_setr_epi32(0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7);
    const __m512i v_exp_hi = _mm512_setr_epi32(8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15);

    if (num_states == 16u) {
        __m512i v_cur = v_zero;
        const __m512i s0 = _mm512_load_si512(plan->sel32_p0);
        const __m512i s1 = _mm512_load_si512(plan->sel32_p1);
        for (uint32_t pass = 0u; pass < 4u; ++pass) {
            uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * 16u;
            for (uint32_t t = 0u; t < total_steps; ++t) {
                const __m128i bm128 = _mm_loadu_si128(
                    reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
                const __m512i v_bm = _mm512_broadcast_i32x4(bm128);
                const __m512i c0 = _mm512_add_epi32(
                    _mm512_permutexvar_epi32(v_exp_lo, v_cur),
                    _mm512_permutexvar_epi32(s0, v_bm));
                const __m512i c1 = _mm512_add_epi32(
                    _mm512_permutexvar_epi32(v_exp_hi, v_cur),
                    _mm512_permutexvar_epi32(s1, v_bm));
                const __mmask16 kw = _mm512_cmplt_epi32_mask(c1, c0);
                __m512i best = _mm512_min_epi32(c0, c1);
                avx512_store_win16(kw, v_ones32, pass_w + static_cast<size_t>(t) * 16u);
                if ((((t + 1u) & 15u) == 0u) || ((t + 1u) == total_steps)) {
                    const int32_t smin = avx512_hmin_epi32(best);
                    if (smin > 0) {
                        best = _mm512_sub_epi32(best, _mm512_set1_epi32(smin));
                    }
                }
                v_cur = best;
            }
            if (pass == 0u) {
                _mm512_storeu_si512(pass1_end_metrics, v_cur);
            }
        }
        _mm512_storeu_si512(metric_a, v_cur);
        return;
    }

    if (num_states == 256u) {
        int32_t max_bm = 0;
        BOBCAT_VIT_NO_AUTOVEC
        for (uint32_t i = 0u; i < 4u * total_steps; ++i) {
            if (step_bm4[i] > max_bm) {
                max_bm = step_bm4[i];
            }
        }
        // Proven spread bound: <= 8 * max_bm after norm + 4 * max_bm over 4 steps = 12 * max_bm <= 65535
        if (max_bm <= 5400) {
            alignas(64) static constexpr uint16_t kDupLo16[32] = {
                0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7,
                8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15
            };
            alignas(64) static constexpr uint16_t kDupHi16[32] = {
                16, 16, 17, 17, 18, 18, 19, 19, 20, 20, 21, 21, 22, 22, 23, 23,
                24, 24, 25, 25, 26, 26, 27, 27, 28, 28, 29, 29, 30, 30, 31, 31
            };
            const __m512i v_dup_lo16 = _mm512_load_si512(kDupLo16);
            const __m512i v_dup_hi16 = _mm512_load_si512(kDupHi16);
            const __m256i v_ones256 = _mm256_set1_epi8(1);

            __m512i st0 = v_zero, st1 = v_zero, st2 = v_zero, st3 = v_zero;
            __m512i st4 = v_zero, st5 = v_zero, st6 = v_zero, st7 = v_zero;

            for (uint32_t pass = 0u; pass < 4u; ++pass) {
                uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * 256u;
                for (uint32_t t = 0u; t < total_steps; ++t) {
                    const __m128i bm32 = _mm_loadu_si128(
                        reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
                    const __m128i bm16 = _mm_packus_epi32(bm32, bm32);
                    const __m512i v_bm16 = _mm512_broadcast_i32x4(bm16);
                    uint8_t *w_row = pass_w + static_cast<size_t>(t) * 256u;

                    #define BOBCAT_WAVA_K9_PAIR(ST_LO, ST_HI, OUT_A, OUT_B, BASE)                      \
                        __m512i OUT_A, OUT_B;                                                          \
                        do {                                                                           \
                            const __m512i c0a = _mm512_add_epi16(                                      \
                                _mm512_permutexvar_epi16(v_dup_lo16, ST_LO),                           \
                                _mm512_permutexvar_epi16(_mm512_load_si512(plan->sel16_p0 + (BASE)), v_bm16)); \
                            const __m512i c1a = _mm512_add_epi16(                                      \
                                _mm512_permutexvar_epi16(v_dup_lo16, ST_HI),                           \
                                _mm512_permutexvar_epi16(_mm512_load_si512(plan->sel16_p1 + (BASE)), v_bm16)); \
                            const __mmask32 kwa = _mm512_cmplt_epu16_mask(c1a, c0a);                   \
                            OUT_A = _mm512_min_epu16(c0a, c1a);                                        \
                            _mm256_storeu_si256(reinterpret_cast<__m256i *>(w_row + (BASE)),           \
                                                _mm256_maskz_mov_epi8(kwa, v_ones256));                \
                            const __m512i c0b = _mm512_add_epi16(                                      \
                                _mm512_permutexvar_epi16(v_dup_hi16, ST_LO),                           \
                                _mm512_permutexvar_epi16(_mm512_load_si512(plan->sel16_p0 + (BASE) + 32u), v_bm16)); \
                            const __m512i c1b = _mm512_add_epi16(                                      \
                                _mm512_permutexvar_epi16(v_dup_hi16, ST_HI),                           \
                                _mm512_permutexvar_epi16(_mm512_load_si512(plan->sel16_p1 + (BASE) + 32u), v_bm16)); \
                            const __mmask32 kwb = _mm512_cmplt_epu16_mask(c1b, c0b);                   \
                            OUT_B = _mm512_min_epu16(c0b, c1b);                                        \
                            _mm256_storeu_si256(reinterpret_cast<__m256i *>(w_row + (BASE) + 32u),     \
                                                _mm256_maskz_mov_epi8(kwb, v_ones256));                \
                        } while (0)

                    BOBCAT_WAVA_K9_PAIR(st0, st4, a0, a1, 0u);
                    BOBCAT_WAVA_K9_PAIR(st1, st5, a2, a3, 64u);
                    BOBCAT_WAVA_K9_PAIR(st2, st6, a4, a5, 128u);
                    BOBCAT_WAVA_K9_PAIR(st3, st7, a6, a7, 192u);
                    #undef BOBCAT_WAVA_K9_PAIR

                    if ((((t + 1u) & 3u) == 0u) || ((t + 1u) == total_steps)) {
                        const __m512i m0123 = _mm512_min_epu16(_mm512_min_epu16(a0, a1), _mm512_min_epu16(a2, a3));
                        const __m512i m4567 = _mm512_min_epu16(_mm512_min_epu16(a4, a5), _mm512_min_epu16(a6, a7));
                        const __m512i m512 = _mm512_min_epu16(m0123, m4567);
                        const __m256i m256 = _mm256_min_epu16(
                            _mm512_castsi512_si256(m512), _mm512_extracti64x4_epi64(m512, 1));
                        const __m128i m128 = _mm_min_epu16(
                            _mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
                        const uint16_t smin = static_cast<uint16_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(m128)) & 0xFFFF);
                        if (smin != 0u) {
                            const __m512i vs = _mm512_set1_epi16(static_cast<int16_t>(smin));
                            a0 = _mm512_sub_epi16(a0, vs);
                            a1 = _mm512_sub_epi16(a1, vs);
                            a2 = _mm512_sub_epi16(a2, vs);
                            a3 = _mm512_sub_epi16(a3, vs);
                            a4 = _mm512_sub_epi16(a4, vs);
                            a5 = _mm512_sub_epi16(a5, vs);
                            a6 = _mm512_sub_epi16(a6, vs);
                            a7 = _mm512_sub_epi16(a7, vs);
                        }
                    }

                    st0 = a0; st1 = a1; st2 = a2; st3 = a3;
                    st4 = a4; st5 = a5; st6 = a6; st7 = a7;
                }

                if (pass == 0u) {
                    auto store32 = [](int32_t *dst, __m512i v) noexcept {
                        _mm512_storeu_si512(dst,       _mm512_cvtepu16_epi32(_mm512_castsi512_si256(v)));
                        _mm512_storeu_si512(dst + 16u, _mm512_cvtepu16_epi32(_mm512_extracti64x4_epi64(v, 1)));
                    };
                    store32(pass1_end_metrics + 0u,   st0);
                    store32(pass1_end_metrics + 32u,  st1);
                    store32(pass1_end_metrics + 64u,  st2);
                    store32(pass1_end_metrics + 96u,  st3);
                    store32(pass1_end_metrics + 128u, st4);
                    store32(pass1_end_metrics + 160u, st5);
                    store32(pass1_end_metrics + 192u, st6);
                    store32(pass1_end_metrics + 224u, st7);
                }
            }

            auto store32 = [](int32_t *dst, __m512i v) noexcept {
                _mm512_storeu_si512(dst,       _mm512_cvtepu16_epi32(_mm512_castsi512_si256(v)));
                _mm512_storeu_si512(dst + 16u, _mm512_cvtepu16_epi32(_mm512_extracti64x4_epi64(v, 1)));
            };
            store32(metric_a + 0u,   st0);
            store32(metric_a + 32u,  st1);
            store32(metric_a + 64u,  st2);
            store32(metric_a + 96u,  st3);
            store32(metric_a + 128u, st4);
            store32(metric_a + 160u, st5);
            store32(metric_a + 192u, st6);
            store32(metric_a + 224u, st7);
            return;
        }
    }

    // K=7 (64 states) & K=9 (256 states): zero-spill 32-state L1D ping-pong (<= 10/32 ZMMs)
    const uint32_t half = num_states >> 1u;
    int32_t *cur = metric_a;
    int32_t *nxt = metric_b;
    for (uint32_t s = 0u; s < num_states; s += 16u) {
        _mm512_storeu_si512(cur + s, v_zero);
    }

    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * total_steps * num_states;
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const __m128i bm128 = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m512i v_bm = _mm512_broadcast_i32x4(bm128);
            uint8_t *w_row = pass_w + static_cast<size_t>(t) * num_states;
            const bool do_norm = (((t + 1u) & 15u) == 0u) || ((t + 1u) == total_steps);
            __m512i v_min_acc = v_inf;

            for (uint32_t s = 0u; s < num_states; s += 32u) {
                const uint32_t u = s >> 1u;
                const __m512i p0 = _mm512_loadu_si512(cur + u);
                const __m512i p1 = _mm512_loadu_si512(cur + u + half);

                const __m512i c0_a = _mm512_add_epi32(
                    _mm512_permutexvar_epi32(v_exp_lo, p0),
                    _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p0 + s), v_bm));
                const __m512i c1_a = _mm512_add_epi32(
                    _mm512_permutexvar_epi32(v_exp_lo, p1),
                    _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p1 + s), v_bm));

                const __m512i c0_b = _mm512_add_epi32(
                    _mm512_permutexvar_epi32(v_exp_hi, p0),
                    _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p0 + s + 16u), v_bm));
                const __m512i c1_b = _mm512_add_epi32(
                    _mm512_permutexvar_epi32(v_exp_hi, p1),
                    _mm512_permutexvar_epi32(_mm512_load_si512(plan->sel32_p1 + s + 16u), v_bm));

                const __mmask16 kw_a = _mm512_cmplt_epi32_mask(c1_a, c0_a);
                const __mmask16 kw_b = _mm512_cmplt_epi32_mask(c1_b, c0_b);
                const __m512i best_a = _mm512_min_epi32(c0_a, c1_a);
                const __m512i best_b = _mm512_min_epi32(c0_b, c1_b);

                _mm512_storeu_si512(nxt + s, best_a);
                _mm512_storeu_si512(nxt + s + 16u, best_b);
                if (do_norm) {
                    v_min_acc = _mm512_min_epi32(v_min_acc, _mm512_min_epi32(best_a, best_b));
                }
                avx512_store_win16(kw_a, v_ones32, w_row + s);
                avx512_store_win16(kw_b, v_ones32, w_row + s + 16u);
            }

            if (do_norm) {
                const int32_t step_min = avx512_hmin_epi32(v_min_acc);
                if (step_min > 0) {
                    const __m512i v_smin = _mm512_set1_epi32(step_min);
                    for (uint32_t s = 0u; s < num_states; s += 16u) {
                        const __m512i v = _mm512_loadu_si512(nxt + s);
                        _mm512_storeu_si512(nxt + s, _mm512_sub_epi32(v, v_smin));
                    }
                }
            }
            int32_t *tmp = cur;
            cur = nxt;
            nxt = tmp;
        }

        if (pass == 0u) {
            for (uint32_t s = 0u; s < num_states; s += 16u) {
                _mm512_storeu_si512(pass1_end_metrics + s, _mm512_loadu_si512(cur + s));
            }
        }
    }

    if (cur != metric_a) {
        for (uint32_t s = 0u; s < num_states; s += 16u) {
            _mm512_storeu_si512(metric_a + s, _mm512_loadu_si512(cur + s));
        }
    }
}

} // namespace bobcat::viterbi::avx512_core

#endif // BOBCAT_VITERBI_AVX512_COMMON_HPP
