/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared zero-spill 512-bit AVX-512 (F+BW+VL, no DQ) ACS/WAVA/MLSE cores
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VITERBI_AVX512_COMMON_HPP
#define BOBCAT_VITERBI_AVX512_COMMON_HPP

#include <string.h>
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

#if defined(__GFNI__) || defined(BOBCAT_HAS_TU_GFNI)
#define BOBCAT_VIT_AVX512_TIER_NS avx512_gfni_detail
#else
#define BOBCAT_VIT_AVX512_TIER_NS avx512_detail
#endif
namespace BOBCAT_VIT_AVX512_TIER_NS {
[[gnu::noinline]] static int64_t conv_acs_k7_u16_avx512(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t data_steps,
    uint32_t start_state,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    uint8_t *win_out) noexcept {
    static constexpr uint16_t kInf16 = 0xFFFFu;
    const __m512i v_inf = _mm512_set1_epi32(kInfMetric);
    const __m512i v_qperm = _mm512_setr_epi64(0, 4, 1, 5, 2, 6, 3, 7);
    const __m512i v_inf16 = _mm512_set1_epi16(static_cast<int16_t>(kInf16));
    const __m512i v_ones8 = _mm512_set1_epi8(1);
    const __m512i v_twos8 = _mm512_set1_epi8(2);
    const __m512i sh0_a = _mm512_load_si512(plan->shuf16x16_p0);
    const __m512i sh1_a = _mm512_load_si512(plan->shuf16x16_p1);
    const __m512i sh0_b = _mm512_load_si512(plan->shuf16x16_p0 + 64u);
    const __m512i sh1_b = _mm512_load_si512(plan->shuf16x16_p1 + 64u);

    const uint32_t blk = start_state >> 5u;
    const __mmask32 keep_inf = static_cast<__mmask32>(~(uint32_t{1} << (start_state & 31u)));
    __m512i st0 = (blk == 0u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;
    __m512i st1 = (blk == 1u) ? _mm512_maskz_mov_epi16(keep_inf, v_inf16) : v_inf16;

    int64_t total_norm = 0;
#if defined(__clang__)
#pragma clang loop unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
    for (uint32_t t = 0u; t < total_steps; ++t) {
        const __m128i bm32 = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
        const __m128i bm16 = _mm_packus_epi32(bm32, bm32);
        const __m512i v_bm16 = _mm512_broadcast_i32x4(bm16);
        const bool is_tail = (t >= data_steps);

        const __m512i plo = _mm512_permutexvar_epi64(v_qperm, st0);
        const __m512i phi = _mm512_permutexvar_epi64(v_qperm, st1);

        const __m512i c0a = _mm512_adds_epu16(_mm512_unpacklo_epi16(plo, plo), _mm512_shuffle_epi8(v_bm16, sh0_a));
        const __m512i c1a = _mm512_adds_epu16(_mm512_unpacklo_epi16(phi, phi), _mm512_shuffle_epi8(v_bm16, sh1_a));
        __mmask32 kwa = _mm512_cmplt_epu16_mask(c1a, c0a);
        __mmask32 kea = static_cast<__mmask32>(_mm512_cmpeq_epu16_mask(c0a, c1a) & _mm512_cmplt_epu16_mask(c0a, v_inf16));
        __m512i a0 = _mm512_min_epu16(c0a, c1a);

        const __m512i c0b = _mm512_adds_epu16(_mm512_unpackhi_epi16(plo, plo), _mm512_shuffle_epi8(v_bm16, sh0_b));
        const __m512i c1b = _mm512_adds_epu16(_mm512_unpackhi_epi16(phi, phi), _mm512_shuffle_epi8(v_bm16, sh1_b));
        __mmask32 kwb = _mm512_cmplt_epu16_mask(c1b, c0b);
        __mmask32 keb = static_cast<__mmask32>(_mm512_cmpeq_epu16_mask(c0b, c1b) & _mm512_cmplt_epu16_mask(c0b, v_inf16));
        __m512i a1 = _mm512_min_epu16(c0b, c1b);

        if (is_tail) {
            kwa &= 0x55555555u;
            kea &= 0x55555555u;
            kwb &= 0x55555555u;
            keb &= 0x55555555u;
            a0 = _mm512_mask_mov_epi16(a0, 0xAAAAAAAAu, v_inf16);
            a1 = _mm512_mask_mov_epi16(a1, 0xAAAAAAAAu, v_inf16);
        }

        const __mmask64 kw64 = static_cast<uint64_t>(kwa) | (static_cast<uint64_t>(kwb) << 32u);
        const __mmask64 ke64 = static_cast<uint64_t>(kea) | (static_cast<uint64_t>(keb) << 32u);
        _mm512_storeu_si512(
            win_out + static_cast<size_t>(t) * 64u,
            _mm512_mask_mov_epi8(_mm512_maskz_mov_epi8(kw64, v_ones8), ke64, v_twos8));

        if ((((t + 1u) & 3u) == 0u) || ((t + 1u) == total_steps)) {
            const __m512i m512 = _mm512_min_epu16(a0, a1);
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
            }
        }
        st0 = a0;
        st1 = a1;
    }

    const __m512i v_k16_32 = _mm512_set1_epi32(static_cast<int32_t>(kInf16));
    auto store32_inf = [&](int32_t *dst, __m512i v16) noexcept {
        const __m512i lo32 = _mm512_cvtepu16_epi32(_mm512_castsi512_si256(v16));
        const __m512i hi32 = _mm512_cvtepu16_epi32(_mm512_extracti64x4_epi64(v16, 1));
        _mm512_storeu_si512(dst,       _mm512_mask_mov_epi32(lo32, _mm512_cmpeq_epi32_mask(lo32, v_k16_32), v_inf));
        _mm512_storeu_si512(dst + 16u, _mm512_mask_mov_epi32(hi32, _mm512_cmpeq_epi32_mask(hi32, v_k16_32), v_inf));
    };
    store32_inf(metric_a, st0);
    store32_inf(metric_a + 32u, st1);
    return total_norm;
}

[[gnu::noinline]] static int64_t conv_acs_k7_list1_avx512(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t data_steps,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    uint8_t *win_out) noexcept {
    const __m512i v_inf = _mm512_set1_epi32(kInfMetric);
    const __m512i v_exp_lo = _mm512_setr_epi32(0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7);
    const __m512i v_exp_hi = _mm512_setr_epi32(8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15);
    const __m512i v_ones8 = _mm512_set1_epi8(1);
    const __m512i v_twos8 = _mm512_set1_epi8(2);
    static constexpr __mmask16 kEven16 = static_cast<__mmask16>(0x5555u);
    static constexpr __mmask16 kOdd16 = static_cast<__mmask16>(0xAAAAu);

    __m512i st0 = _mm512_loadu_si512(metric_a);
    __m512i st1 = _mm512_loadu_si512(metric_a + 16u);
    __m512i st2 = _mm512_loadu_si512(metric_a + 32u);
    __m512i st3 = _mm512_loadu_si512(metric_a + 48u);

    int64_t total_norm = 0;

    uint32_t t = 0u;
#if defined(__clang__)
#pragma clang loop unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
    for (; t < data_steps; ++t) {
        const int32_t *sp0 = plan->sel32_p0;
        const int32_t *sp1 = plan->sel32_p1;
        __asm__ volatile("" : "+r"(sp0), "+r"(sp1));
        const __m128i bm128 = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
        const __m512i v_bm = _mm512_broadcast_i32x4(bm128);

        __mmask16 kw0, ke0, kw1, ke1, kw2, ke2, kw3, ke3;
        __m512i nx0, nx1, nx2, nx3;
        {
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st0), _mm512_permutexvar_epi32(_mm512_load_si512(sp0), v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st2), _mm512_permutexvar_epi32(_mm512_load_si512(sp1), v_bm)));
            kw0 = _mm512_cmplt_epi32_mask(c1, c0);
            ke0 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf));
            nx0 = _mm512_min_epi32(c0, c1);
        }
        {
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st0), _mm512_permutexvar_epi32(_mm512_load_si512(sp0 + 16u), v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st2), _mm512_permutexvar_epi32(_mm512_load_si512(sp1 + 16u), v_bm)));
            kw1 = _mm512_cmplt_epi32_mask(c1, c0);
            ke1 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf));
            nx1 = _mm512_min_epi32(c0, c1);
        }
        {
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st1), _mm512_permutexvar_epi32(_mm512_load_si512(sp0 + 32u), v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st3), _mm512_permutexvar_epi32(_mm512_load_si512(sp1 + 32u), v_bm)));
            kw2 = _mm512_cmplt_epi32_mask(c1, c0);
            ke2 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf));
            nx2 = _mm512_min_epi32(c0, c1);
        }
        {
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st1), _mm512_permutexvar_epi32(_mm512_load_si512(sp0 + 48u), v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st3), _mm512_permutexvar_epi32(_mm512_load_si512(sp1 + 48u), v_bm)));
            kw3 = _mm512_cmplt_epi32_mask(c1, c0);
            ke3 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf));
            nx3 = _mm512_min_epi32(c0, c1);
        }

        const __mmask64 kw64 =
            static_cast<uint64_t>(kw0) |
            (static_cast<uint64_t>(kw1) << 16u) |
            (static_cast<uint64_t>(kw2) << 32u) |
            (static_cast<uint64_t>(kw3) << 48u);
        const __mmask64 ke64 =
            static_cast<uint64_t>(ke0) |
            (static_cast<uint64_t>(ke1) << 16u) |
            (static_cast<uint64_t>(ke2) << 32u) |
            (static_cast<uint64_t>(ke3) << 48u);
        _mm512_storeu_si512(
            win_out + static_cast<size_t>(t) * 64u,
            _mm512_mask_mov_epi8(_mm512_maskz_mov_epi8(kw64, v_ones8), ke64, v_twos8));

        if ((((t + 1u) & 63u) == 0u) || ((t + 1u) == total_steps)) {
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

#if defined(__clang__)
#pragma clang loop unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
    for (; t < total_steps; ++t) {
        const int32_t *sp0 = plan->sel32_p0;
        const int32_t *sp1 = plan->sel32_p1;
        __asm__ volatile("" : "+r"(sp0), "+r"(sp1));
        const __m128i bm128 = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
        const __m512i v_bm = _mm512_broadcast_i32x4(bm128);

        __mmask16 kw0, ke0, kw1, ke1, kw2, ke2, kw3, ke3;
        __m512i nx0, nx1, nx2, nx3;
        {
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st0), _mm512_permutexvar_epi32(_mm512_load_si512(sp0), v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st2), _mm512_permutexvar_epi32(_mm512_load_si512(sp1), v_bm)));
            kw0 = static_cast<__mmask16>(_mm512_cmplt_epi32_mask(c1, c0) & kEven16);
            ke0 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf) & kEven16);
            nx0 = _mm512_mask_mov_epi32(_mm512_min_epi32(c0, c1), kOdd16, v_inf);
        }
        {
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st0), _mm512_permutexvar_epi32(_mm512_load_si512(sp0 + 16u), v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st2), _mm512_permutexvar_epi32(_mm512_load_si512(sp1 + 16u), v_bm)));
            kw1 = static_cast<__mmask16>(_mm512_cmplt_epi32_mask(c1, c0) & kEven16);
            ke1 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf) & kEven16);
            nx1 = _mm512_mask_mov_epi32(_mm512_min_epi32(c0, c1), kOdd16, v_inf);
        }
        {
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st1), _mm512_permutexvar_epi32(_mm512_load_si512(sp0 + 32u), v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_lo, st3), _mm512_permutexvar_epi32(_mm512_load_si512(sp1 + 32u), v_bm)));
            kw2 = static_cast<__mmask16>(_mm512_cmplt_epi32_mask(c1, c0) & kEven16);
            ke2 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf) & kEven16);
            nx2 = _mm512_mask_mov_epi32(_mm512_min_epi32(c0, c1), kOdd16, v_inf);
        }
        {
            const __m512i c0 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st1), _mm512_permutexvar_epi32(_mm512_load_si512(sp0 + 48u), v_bm)));
            const __m512i c1 = _mm512_min_epi32(v_inf, _mm512_add_epi32(
                _mm512_permutexvar_epi32(v_exp_hi, st3), _mm512_permutexvar_epi32(_mm512_load_si512(sp1 + 48u), v_bm)));
            kw3 = static_cast<__mmask16>(_mm512_cmplt_epi32_mask(c1, c0) & kEven16);
            ke3 = static_cast<__mmask16>(_mm512_cmpeq_epi32_mask(c0, c1) & _mm512_cmplt_epi32_mask(c0, v_inf) & kEven16);
            nx3 = _mm512_mask_mov_epi32(_mm512_min_epi32(c0, c1), kOdd16, v_inf);
        }

        const __mmask64 kw64 =
            static_cast<uint64_t>(kw0) |
            (static_cast<uint64_t>(kw1) << 16u) |
            (static_cast<uint64_t>(kw2) << 32u) |
            (static_cast<uint64_t>(kw3) << 48u);
        const __mmask64 ke64 =
            static_cast<uint64_t>(ke0) |
            (static_cast<uint64_t>(ke1) << 16u) |
            (static_cast<uint64_t>(ke2) << 32u) |
            (static_cast<uint64_t>(ke3) << 48u);
        _mm512_storeu_si512(
            win_out + static_cast<size_t>(t) * 64u,
            _mm512_mask_mov_epi8(_mm512_maskz_mov_epi8(kw64, v_ones8), ke64, v_twos8));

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

[[gnu::noinline]] static int64_t conv_acs_k9_u8_avx512(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t data_steps,
    uint32_t start_state,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    uint8_t *win_out) noexcept {
    static constexpr uint8_t kInf8 = 0xFFu;
    const __m512i v_inf = _mm512_set1_epi32(kInfMetric);
    const __m512i v_qperm = _mm512_setr_epi64(0, 4, 1, 5, 2, 6, 3, 7);
    const __m512i v_inf8 = _mm512_set1_epi8(static_cast<char>(kInf8));
    const __m512i v_ones512 = _mm512_set1_epi8(1);
    const __m512i v_twos512 = _mm512_set1_epi8(2);

    const uint32_t blk = start_state >> 6u;
    const __mmask64 keep_inf = ~(uint64_t{1} << (start_state & 63u));
    __m512i st0 = (blk == 0u) ? _mm512_maskz_mov_epi8(keep_inf, v_inf8) : v_inf8;
    __m512i st1 = (blk == 1u) ? _mm512_maskz_mov_epi8(keep_inf, v_inf8) : v_inf8;
    __m512i st2 = (blk == 2u) ? _mm512_maskz_mov_epi8(keep_inf, v_inf8) : v_inf8;
    __m512i st3 = (blk == 3u) ? _mm512_maskz_mov_epi8(keep_inf, v_inf8) : v_inf8;

    int64_t total_norm = 0;
    for (uint32_t t = 0u; t < total_steps; ++t) {
        const uint8_t *br0 = plan->br_p0;
        const uint8_t *br1 = plan->br_p1;
        __asm__ volatile("" : "+r"(br0), "+r"(br1));
        const __m128i bm32 = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
        const __m128i bm16 = _mm_packus_epi32(bm32, bm32);
        const __m128i bm8 = _mm_packus_epi16(bm16, bm16);
        const __m512i v_bm8 = _mm512_broadcast_i32x4(bm8);
        uint8_t *w_row = win_out + static_cast<size_t>(t) * 256u;
        const bool is_tail = (t >= data_steps);

        #define BOBCAT_CONV_K9_U8_PAIR(ST_LO, ST_HI, OUT_A, OUT_B, BASE)                       \
            __m512i OUT_A, OUT_B;                                                              \
            do {                                                                               \
                const __m512i plo = _mm512_permutexvar_epi64(v_qperm, ST_LO);                  \
                const __m512i phi = _mm512_permutexvar_epi64(v_qperm, ST_HI);                  \
                const __m512i c0a = _mm512_adds_epu8(                                          \
                    _mm512_unpacklo_epi8(plo, plo),                                            \
                    _mm512_shuffle_epi8(v_bm8, _mm512_load_si512(br0 + (BASE))));              \
                const __m512i c1a = _mm512_adds_epu8(                                          \
                    _mm512_unpacklo_epi8(phi, phi),                                            \
                    _mm512_shuffle_epi8(v_bm8, _mm512_load_si512(br1 + (BASE))));              \
                __mmask64 kwa = _mm512_cmplt_epu8_mask(c1a, c0a);                              \
                __mmask64 kea = _mm512_cmpeq_epu8_mask(c0a, c1a) & _mm512_cmplt_epu8_mask(c0a, v_inf8); \
                OUT_A = _mm512_min_epu8(c0a, c1a);                                             \
                if (is_tail) {                                                                 \
                    kwa &= 0x5555555555555555ULL;                                              \
                    kea &= 0x5555555555555555ULL;                                              \
                    OUT_A = _mm512_mask_mov_epi8(OUT_A, 0xAAAAAAAAAAAAAAAAULL, v_inf8);        \
                }                                                                              \
                _mm512_storeu_si512(w_row + (BASE),                                            \
                    _mm512_mask_mov_epi8(_mm512_maskz_mov_epi8(kwa, v_ones512), kea, v_twos512)); \
                const __m512i c0b = _mm512_adds_epu8(                                          \
                    _mm512_unpackhi_epi8(plo, plo),                                            \
                    _mm512_shuffle_epi8(v_bm8, _mm512_load_si512(br0 + (BASE) + 64u)));        \
                const __m512i c1b = _mm512_adds_epu8(                                          \
                    _mm512_unpackhi_epi8(phi, phi),                                            \
                    _mm512_shuffle_epi8(v_bm8, _mm512_load_si512(br1 + (BASE) + 64u)));        \
                __mmask64 kwb = _mm512_cmplt_epu8_mask(c1b, c0b);                              \
                __mmask64 keb = _mm512_cmpeq_epu8_mask(c0b, c1b) & _mm512_cmplt_epu8_mask(c0b, v_inf8); \
                OUT_B = _mm512_min_epu8(c0b, c1b);                                             \
                if (is_tail) {                                                                 \
                    kwb &= 0x5555555555555555ULL;                                              \
                    keb &= 0x5555555555555555ULL;                                              \
                    OUT_B = _mm512_mask_mov_epi8(OUT_B, 0xAAAAAAAAAAAAAAAAULL, v_inf8);        \
                }                                                                              \
                _mm512_storeu_si512(w_row + (BASE) + 64u,                                      \
                    _mm512_mask_mov_epi8(_mm512_maskz_mov_epi8(kwb, v_ones512), keb, v_twos512)); \
                __asm__ volatile("" : "+v"(OUT_A), "+v"(OUT_B));                               \
            } while (0)

        BOBCAT_CONV_K9_U8_PAIR(st0, st2, a0, a1, 0u);
        BOBCAT_CONV_K9_U8_PAIR(st1, st3, a2, a3, 128u);
        #undef BOBCAT_CONV_K9_U8_PAIR

        if ((((t + 1u) & 3u) == 0u) || ((t + 1u) == total_steps)) {
            const __m512i m512 = _mm512_min_epu8(_mm512_min_epu8(a0, a1), _mm512_min_epu8(a2, a3));
            const __m256i m256 = _mm256_min_epu8(_mm512_castsi512_si256(m512), _mm512_extracti64x4_epi64(m512, 1));
            const __m128i m128 = _mm_min_epu8(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
            const __m128i m64 = _mm_min_epu8(m128, _mm_srli_si128(m128, 8));
            const uint8_t smin = static_cast<uint8_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(_mm_cvtepu8_epi16(m64))) & 0xFF);
            if (smin != 0u && smin < kInf8) {
                total_norm += static_cast<int64_t>(smin);
                const __m512i vs = _mm512_set1_epi8(static_cast<char>(smin));
                a0 = _mm512_mask_sub_epi8(a0, _mm512_cmplt_epu8_mask(a0, v_inf8), a0, vs);
                a1 = _mm512_mask_sub_epi8(a1, _mm512_cmplt_epu8_mask(a1, v_inf8), a1, vs);
                a2 = _mm512_mask_sub_epi8(a2, _mm512_cmplt_epu8_mask(a2, v_inf8), a2, vs);
                a3 = _mm512_mask_sub_epi8(a3, _mm512_cmplt_epu8_mask(a3, v_inf8), a3, vs);
            }
        }
        st0 = a0; st1 = a1; st2 = a2; st3 = a3;
    }

    const __m512i v_k8_32 = _mm512_set1_epi32(static_cast<int32_t>(kInf8));
    auto store64_u8_inf = [&](int32_t *dst, __m512i v8) noexcept {
        const __m256i lo256 = _mm512_castsi512_si256(v8);
        const __m256i hi256 = _mm512_extracti64x4_epi64(v8, 1);
        const __m512i p0 = _mm512_cvtepu8_epi32(_mm256_castsi256_si128(lo256));
        const __m512i p1 = _mm512_cvtepu8_epi32(_mm256_extracti128_si256(lo256, 1));
        const __m512i p2 = _mm512_cvtepu8_epi32(_mm256_castsi256_si128(hi256));
        const __m512i p3 = _mm512_cvtepu8_epi32(_mm256_extracti128_si256(hi256, 1));
        _mm512_storeu_si512(dst + 0u,  _mm512_mask_mov_epi32(p0, _mm512_cmpeq_epi32_mask(p0, v_k8_32), v_inf));
        _mm512_storeu_si512(dst + 16u, _mm512_mask_mov_epi32(p1, _mm512_cmpeq_epi32_mask(p1, v_k8_32), v_inf));
        _mm512_storeu_si512(dst + 32u, _mm512_mask_mov_epi32(p2, _mm512_cmpeq_epi32_mask(p2, v_k8_32), v_inf));
        _mm512_storeu_si512(dst + 48u, _mm512_mask_mov_epi32(p3, _mm512_cmpeq_epi32_mask(p3, v_k8_32), v_inf));
    };
    store64_u8_inf(metric_a + 0u,   st0);
    store64_u8_inf(metric_a + 64u,  st1);
    store64_u8_inf(metric_a + 128u, st2);
    store64_u8_inf(metric_a + 192u, st3);
    return total_norm;
}

[[gnu::noinline]] static int64_t conv_acs_k9_u16_avx512(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t data_steps,
    uint32_t start_state,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    uint8_t *win_out) noexcept {
    static constexpr uint16_t kInf16 = 0xFFFFu;
    const __m512i v_inf = _mm512_set1_epi32(kInfMetric);
    const __m512i v_qperm = _mm512_setr_epi64(0, 4, 1, 5, 2, 6, 3, 7);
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
        const uint8_t *sh0 = plan->shuf16x16_p0;
        const uint8_t *sh1 = plan->shuf16x16_p1;
        __asm__ volatile("" : "+r"(sh0), "+r"(sh1));
        const __m128i bm32 = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
        const __m128i bm16 = _mm_packus_epi32(bm32, bm32);
        const __m512i v_bm16 = _mm512_broadcast_i32x4(bm16);
        uint8_t *w_row = win_out + static_cast<size_t>(t) * 256u;
        const bool is_tail = (t >= data_steps);

        #define BOBCAT_CONV_K9_PAIR(ST_LO, ST_HI, OUT_A, OUT_B, BASE)                          \
            __m512i OUT_A, OUT_B;                                                              \
            do {                                                                               \
                const __m512i plo = _mm512_permutexvar_epi64(v_qperm, ST_LO);                  \
                const __m512i phi = _mm512_permutexvar_epi64(v_qperm, ST_HI);                  \
                const __m512i c0a = _mm512_adds_epu16(                                         \
                    _mm512_unpacklo_epi16(plo, plo),                                           \
                    _mm512_shuffle_epi8(v_bm16, _mm512_load_si512(sh0 + 2u * (BASE))));        \
                const __m512i c1a = _mm512_adds_epu16(                                         \
                    _mm512_unpacklo_epi16(phi, phi),                                           \
                    _mm512_shuffle_epi8(v_bm16, _mm512_load_si512(sh1 + 2u * (BASE))));        \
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
                const __m512i c0b = _mm512_adds_epu16(                                         \
                    _mm512_unpackhi_epi16(plo, plo),                                           \
                    _mm512_shuffle_epi8(v_bm16, _mm512_load_si512(sh0 + 2u * ((BASE) + 32u))));\
                const __m512i c1b = _mm512_adds_epu16(                                         \
                    _mm512_unpackhi_epi16(phi, phi),                                           \
                    _mm512_shuffle_epi8(v_bm16, _mm512_load_si512(sh1 + 2u * ((BASE) + 32u))));\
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
                __asm__ volatile("" : "+v"(OUT_A), "+v"(OUT_B));                               \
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

} // namespace BOBCAT_VIT_AVX512_TIER_NS

struct DefaultConvAcsObserver {
    static inline void on_k7_u16() noexcept {}
    static inline void on_k7_list1() noexcept {}
};

template <typename Observer = DefaultConvAcsObserver>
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
        if (delta_out == nullptr) {
            __m512i vmax32 = _mm512_setzero_si512();
            const size_t n32 = static_cast<size_t>(total_steps) * 4u;
            size_t bi = 0u;
            for (; bi + 16u <= n32; bi += 16u) {
                vmax32 = _mm512_max_epi32(vmax32, _mm512_loadu_si512(step_bm4 + bi));
            }
            const __m256i m256 = _mm256_max_epi32(
                _mm512_castsi512_si256(vmax32), _mm512_extracti64x4_epi64(vmax32, 1));
            const __m128i m128 = _mm_max_epi32(
                _mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
            const __m128i m64 = _mm_max_epi32(m128, _mm_shuffle_epi32(m128, 0x4E));
            int32_t max_bm = _mm_cvtsi128_si32(_mm_max_epi32(m64, _mm_shuffle_epi32(m64, 0xB1)));
            for (; bi < n32; ++bi) {
                if (step_bm4[bi] > max_bm) max_bm = step_bm4[bi];
            }
            if (max_bm >= 0 && max_bm <= 6550) {
                Observer::on_k7_u16();
                return BOBCAT_VIT_AVX512_TIER_NS::conv_acs_k7_u16_avx512(
                    step_bm4, total_steps, data_steps, start_state, plan, metric_a, win_out);
            }
            Observer::on_k7_list1();
            return BOBCAT_VIT_AVX512_TIER_NS::conv_acs_k7_list1_avx512(
                step_bm4, total_steps, data_steps, plan, metric_a, win_out);
        }
        __m512i st0 = _mm512_loadu_si512(metric_a);
        __m512i st1 = _mm512_loadu_si512(metric_a + 16u);
        __m512i st2 = _mm512_loadu_si512(metric_a + 32u);
        __m512i st3 = _mm512_loadu_si512(metric_a + 48u);
        const __m512i v_ones8 = _mm512_set1_epi8(1);
        const __m512i v_twos8 = _mm512_set1_epi8(2);
        int64_t total_norm = 0;

        for (uint32_t t = 0u; t < total_steps; ++t) {
            const __m128i bm128 = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m512i v_bm = _mm512_broadcast_i32x4(bm128);
            uint8_t *w_row = win_out + static_cast<size_t>(t) * 64u;
            const bool is_tail = (t >= data_steps);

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

            const __mmask64 kw64 =
                static_cast<uint64_t>(kw0) |
                (static_cast<uint64_t>(kw1) << 16u) |
                (static_cast<uint64_t>(kw2) << 32u) |
                (static_cast<uint64_t>(kw3) << 48u);
            const __mmask64 ke64 =
                static_cast<uint64_t>(ke0) |
                (static_cast<uint64_t>(ke1) << 16u) |
                (static_cast<uint64_t>(ke2) << 32u) |
                (static_cast<uint64_t>(ke3) << 48u);
            _mm512_storeu_si512(
                w_row,
                _mm512_mask_mov_epi8(_mm512_maskz_mov_epi8(kw64, v_ones8), ke64, v_twos8));

            {
                uint32_t *d_row = delta_out + static_cast<size_t>(t) * 64u;
                const __mmask16 tail_m = is_tail ? kOdd16 : static_cast<__mmask16>(0u);
                #define BOBCAT_K7_STORE_DELTA(C0, C1, BEST, OFF)                                                            do {                                                                                                        const __m512i df = _mm512_sub_epi32(_mm512_max_epi32(C0, C1), BEST);                                    const __mmask16 ki = static_cast<__mmask16>(                                                                _mm512_cmpeq_epi32_mask(C0, v_inf) | _mm512_cmpeq_epi32_mask(C1, v_inf) | tail_m);                         _mm512_storeu_si512(d_row + (OFF), _mm512_mask_mov_epi32(df, ki, v_neg1));                          } while (0)
                BOBCAT_K7_STORE_DELTA(c0_0, c1_0, nx0, 0u);
                BOBCAT_K7_STORE_DELTA(c0_1, c1_1, nx1, 16u);
                BOBCAT_K7_STORE_DELTA(c0_2, c1_2, nx2, 32u);
                BOBCAT_K7_STORE_DELTA(c0_3, c1_3, nx3, 48u);
                #undef BOBCAT_K7_STORE_DELTA
            }

            if ((((t + 1u) & 31u) == 0u) || is_tail || ((t + 1u) == total_steps)) {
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
        if (max_bm <= 16) {
            return BOBCAT_VIT_AVX512_TIER_NS::conv_acs_k9_u8_avx512(step_bm4, total_steps, data_steps, start_state, plan, metric_a, win_out);
        }
        if (max_bm <= 5000) {
            return BOBCAT_VIT_AVX512_TIER_NS::conv_acs_k9_u16_avx512(step_bm4, total_steps, data_steps, start_state, plan, metric_a, win_out);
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

namespace BOBCAT_VIT_AVX512_TIER_NS {
[[gnu::noinline]] static uint32_t circular_wava4_k9_u8_avx512(
    const int32_t *step_bm4,
    uint32_t total_steps,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    const __m512i v_zero = _mm512_setzero_si512();
    const __m512i v_qperm = _mm512_setr_epi64(0, 4, 1, 5, 2, 6, 3, 7);
    const __m512i v_ones512 = _mm512_set1_epi8(1);
    const __m512i v_twos512 = _mm512_set1_epi8(2);
    __m512i st0 = v_zero, st1 = v_zero, st2 = v_zero, st3 = v_zero;
    __m512i *saved_p0 = reinterpret_cast<__m512i *>(metric_b);
    const size_t pass_bytes = static_cast<size_t>(total_steps) * 256u;
    bool converged_p1 = false;

    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * pass_bytes;
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const uint8_t *br0 = plan->br_p0;
            const uint8_t *br1 = plan->br_p1;
            __asm__ volatile("" : "+r"(br0), "+r"(br1));
            const __m128i bm32 = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m128i bm16 = _mm_packus_epi32(bm32, bm32);
            const __m128i bm8 = _mm_packus_epi16(bm16, bm16);
            const __m512i v_bm8 = _mm512_broadcast_i32x4(bm8);
            uint8_t *w_row = pass_w + static_cast<size_t>(t) * 256u;

            #define BOBCAT_WAVA_K9_U8_PAIR(ST_LO, ST_HI, OUT_A, OUT_B, BASE)                   \
                __m512i OUT_A, OUT_B;                                                          \
                do {                                                                           \
                    const __m512i plo = _mm512_permutexvar_epi64(v_qperm, ST_LO);              \
                    const __m512i phi = _mm512_permutexvar_epi64(v_qperm, ST_HI);              \
                    const __m512i c0a = _mm512_add_epi8(                                       \
                        _mm512_unpacklo_epi8(plo, plo),                                        \
                        _mm512_shuffle_epi8(v_bm8, _mm512_load_si512(br0 + (BASE))));          \
                    const __m512i c1a = _mm512_add_epi8(                                       \
                        _mm512_unpacklo_epi8(phi, phi),                                        \
                        _mm512_shuffle_epi8(v_bm8, _mm512_load_si512(br1 + (BASE))));          \
                    const __mmask64 kwa = _mm512_cmplt_epu8_mask(c1a, c0a);                    \
                    const __mmask64 kea = _mm512_cmpeq_epi8_mask(c0a, c1a);                    \
                    OUT_A = _mm512_min_epu8(c0a, c1a);                                         \
                    _mm512_storeu_si512(w_row + (BASE),                                        \
                        _mm512_mask_mov_epi8(_mm512_maskz_mov_epi8(kwa, v_ones512), kea, v_twos512)); \
                    const __m512i c0b = _mm512_add_epi8(                                       \
                        _mm512_unpackhi_epi8(plo, plo),                                        \
                        _mm512_shuffle_epi8(v_bm8, _mm512_load_si512(br0 + (BASE) + 64u)));    \
                    const __m512i c1b = _mm512_add_epi8(                                       \
                        _mm512_unpackhi_epi8(phi, phi),                                        \
                        _mm512_shuffle_epi8(v_bm8, _mm512_load_si512(br1 + (BASE) + 64u)));    \
                    const __mmask64 kwb = _mm512_cmplt_epu8_mask(c1b, c0b);                    \
                    const __mmask64 keb = _mm512_cmpeq_epi8_mask(c0b, c1b);                    \
                    OUT_B = _mm512_min_epu8(c0b, c1b);                                         \
                    _mm512_storeu_si512(w_row + (BASE) + 64u,                                  \
                        _mm512_mask_mov_epi8(_mm512_maskz_mov_epi8(kwb, v_ones512), keb, v_twos512)); \
                    __asm__ volatile("" : "+v"(OUT_A), "+v"(OUT_B));                           \
                } while (0)

            BOBCAT_WAVA_K9_U8_PAIR(st0, st2, a0, a1, 0u);
            BOBCAT_WAVA_K9_U8_PAIR(st1, st3, a2, a3, 128u);
            #undef BOBCAT_WAVA_K9_U8_PAIR

            if ((((t + 1u) & 3u) == 0u) || ((t + 1u) == total_steps)) {
                const __m512i m512 = _mm512_min_epu8(_mm512_min_epu8(a0, a1), _mm512_min_epu8(a2, a3));
                const __m256i m256 = _mm256_min_epu8(_mm512_castsi512_si256(m512), _mm512_extracti64x4_epi64(m512, 1));
                const __m128i m128 = _mm_min_epu8(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
                const __m128i m64 = _mm_min_epu8(m128, _mm_srli_si128(m128, 8));
                const uint8_t smin = static_cast<uint8_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(_mm_cvtepu8_epi16(m64))) & 0xFF);
                if (smin != 0u) {
                    const __m512i vs = _mm512_set1_epi8(static_cast<char>(smin));
                    a0 = _mm512_sub_epi8(a0, vs);
                    a1 = _mm512_sub_epi8(a1, vs);
                    a2 = _mm512_sub_epi8(a2, vs);
                    a3 = _mm512_sub_epi8(a3, vs);
                }
            }
            st0 = a0; st1 = a1; st2 = a2; st3 = a3;
        }

        if (pass == 0u) {
            auto store64_u8 = [](int32_t *dst, __m512i v8) noexcept {
                const __m256i lo256 = _mm512_castsi512_si256(v8);
                const __m256i hi256 = _mm512_extracti64x4_epi64(v8, 1);
                _mm512_storeu_si512(dst + 0u,  _mm512_cvtepu8_epi32(_mm256_castsi256_si128(lo256)));
                _mm512_storeu_si512(dst + 16u, _mm512_cvtepu8_epi32(_mm256_extracti128_si256(lo256, 1)));
                _mm512_storeu_si512(dst + 32u, _mm512_cvtepu8_epi32(_mm256_castsi256_si128(hi256)));
                _mm512_storeu_si512(dst + 48u, _mm512_cvtepu8_epi32(_mm256_extracti128_si256(hi256, 1)));
            };
            store64_u8(pass1_end_metrics + 0u,   st0);
            store64_u8(pass1_end_metrics + 64u,  st1);
            store64_u8(pass1_end_metrics + 128u, st2);
            store64_u8(pass1_end_metrics + 192u, st3);
            _mm512_storeu_si512(saved_p0 + 0u, st0);
            _mm512_storeu_si512(saved_p0 + 1u, st1);
            _mm512_storeu_si512(saved_p0 + 2u, st2);
            _mm512_storeu_si512(saved_p0 + 3u, st3);
        } else if (pass == 1u) {
            const __m512i d01 = _mm512_or_si512(
                _mm512_xor_si512(st0, _mm512_loadu_si512(saved_p0 + 0u)),
                _mm512_xor_si512(st1, _mm512_loadu_si512(saved_p0 + 1u)));
            const __m512i d23 = _mm512_or_si512(
                _mm512_xor_si512(st2, _mm512_loadu_si512(saved_p0 + 2u)),
                _mm512_xor_si512(st3, _mm512_loadu_si512(saved_p0 + 3u)));
            const __m512i d512 = _mm512_or_si512(d01, d23);
            __m256i d256 = _mm256_or_si256(_mm512_castsi512_si256(d512), _mm512_extracti64x4_epi64(d512, 1));
            __asm__ volatile("" : "+x"(d256));
            if (_mm256_testz_si256(d256, d256) != 0) {
                pass_win_out[2u * pass_bytes] = 0xFFu;
                converged_p1 = true;
                break;
            }
        }
    }
    auto store64_u8 = [](int32_t *dst, __m512i v8) noexcept {
        const __m256i lo256 = _mm512_castsi512_si256(v8);
        const __m256i hi256 = _mm512_extracti64x4_epi64(v8, 1);
        _mm512_storeu_si512(dst + 0u,  _mm512_cvtepu8_epi32(_mm256_castsi256_si128(lo256)));
        _mm512_storeu_si512(dst + 16u, _mm512_cvtepu8_epi32(_mm256_extracti128_si256(lo256, 1)));
        _mm512_storeu_si512(dst + 32u, _mm512_cvtepu8_epi32(_mm256_castsi256_si128(hi256)));
        _mm512_storeu_si512(dst + 48u, _mm512_cvtepu8_epi32(_mm256_extracti128_si256(hi256, 1)));
    };
    store64_u8(metric_a + 0u,   st0);
    store64_u8(metric_a + 64u,  st1);
    store64_u8(metric_a + 128u, st2);
    store64_u8(metric_a + 192u, st3);
    return kWavaFlagHasTieBits | (converged_p1 ? kWavaFlagConvergedP1 : 0u);
}

[[gnu::noinline]] static uint32_t circular_wava4_k9_u16_avx512(
    const int32_t *step_bm4,
    uint32_t total_steps,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    const __m512i v_zero = _mm512_setzero_si512();
    const __m512i v_qperm = _mm512_setr_epi64(0, 4, 1, 5, 2, 6, 3, 7);
    const __m256i v_ones256 = _mm256_set1_epi8(1);
    const __m256i v_twos256 = _mm256_set1_epi8(2);

    __m512i st0 = v_zero, st1 = v_zero, st2 = v_zero, st3 = v_zero;
    __m512i st4 = v_zero, st5 = v_zero, st6 = v_zero, st7 = v_zero;
    __m512i *saved_p0 = reinterpret_cast<__m512i *>(metric_b);
    const size_t pass_bytes = static_cast<size_t>(total_steps) * 256u;
    bool converged_p1 = false;

    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        uint8_t *pass_w = pass_win_out + static_cast<size_t>(pass) * pass_bytes;
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const uint8_t *sh0 = plan->shuf16x16_p0;
            const uint8_t *sh1 = plan->shuf16x16_p1;
            __asm__ volatile("" : "+r"(sh0), "+r"(sh1));
            const __m128i bm32 = _mm_loadu_si128(
                reinterpret_cast<const __m128i *>(step_bm4 + static_cast<size_t>(t) * 4u));
            const __m128i bm16 = _mm_packus_epi32(bm32, bm32);
            const __m512i v_bm16 = _mm512_broadcast_i32x4(bm16);
            uint8_t *w_row = pass_w + static_cast<size_t>(t) * 256u;

            #define BOBCAT_WAVA_K9_PAIR(ST_LO, ST_HI, OUT_A, OUT_B, BASE)                      \
                __m512i OUT_A, OUT_B;                                                          \
                do {                                                                           \
                    const __m512i plo = _mm512_permutexvar_epi64(v_qperm, ST_LO);              \
                    const __m512i phi = _mm512_permutexvar_epi64(v_qperm, ST_HI);              \
                    const __m512i c0a = _mm512_add_epi16(                                      \
                        _mm512_unpacklo_epi16(plo, plo),                                       \
                        _mm512_shuffle_epi8(v_bm16, _mm512_load_si512(sh0 + 2u * (BASE))));    \
                    const __m512i c1a = _mm512_add_epi16(                                      \
                        _mm512_unpacklo_epi16(phi, phi),                                       \
                        _mm512_shuffle_epi8(v_bm16, _mm512_load_si512(sh1 + 2u * (BASE))));    \
                    const __mmask32 kwa = _mm512_cmplt_epu16_mask(c1a, c0a);                   \
                    const __mmask32 kea = _mm512_cmpeq_epi16_mask(c0a, c1a);                   \
                    OUT_A = _mm512_min_epu16(c0a, c1a);                                        \
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(w_row + (BASE)),           \
                        _mm256_mask_mov_epi8(_mm256_maskz_mov_epi8(kwa, v_ones256), kea, v_twos256)); \
                    const __m512i c0b = _mm512_add_epi16(                                      \
                        _mm512_unpackhi_epi16(plo, plo),                                       \
                        _mm512_shuffle_epi8(v_bm16, _mm512_load_si512(sh0 + 2u * ((BASE) + 32u)))); \
                    const __m512i c1b = _mm512_add_epi16(                                      \
                        _mm512_unpackhi_epi16(phi, phi),                                       \
                        _mm512_shuffle_epi8(v_bm16, _mm512_load_si512(sh1 + 2u * ((BASE) + 32u)))); \
                    const __mmask32 kwb = _mm512_cmplt_epu16_mask(c1b, c0b);                   \
                    const __mmask32 keb = _mm512_cmpeq_epi16_mask(c0b, c1b);                   \
                    OUT_B = _mm512_min_epu16(c0b, c1b);                                        \
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(w_row + (BASE) + 32u),     \
                        _mm256_mask_mov_epi8(_mm256_maskz_mov_epi8(kwb, v_ones256), keb, v_twos256)); \
                    __asm__ volatile("" : "+v"(OUT_A), "+v"(OUT_B));                           \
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
            _mm512_storeu_si512(saved_p0 + 0u, st0);
            _mm512_storeu_si512(saved_p0 + 1u, st1);
            _mm512_storeu_si512(saved_p0 + 2u, st2);
            _mm512_storeu_si512(saved_p0 + 3u, st3);
            _mm512_storeu_si512(saved_p0 + 4u, st4);
            _mm512_storeu_si512(saved_p0 + 5u, st5);
            _mm512_storeu_si512(saved_p0 + 6u, st6);
            _mm512_storeu_si512(saved_p0 + 7u, st7);
        } else if (pass == 1u) {
            const __m512i d03 = _mm512_or_si512(
                _mm512_or_si512(
                    _mm512_xor_si512(st0, _mm512_loadu_si512(saved_p0 + 0u)),
                    _mm512_xor_si512(st1, _mm512_loadu_si512(saved_p0 + 1u))),
                _mm512_or_si512(
                    _mm512_xor_si512(st2, _mm512_loadu_si512(saved_p0 + 2u)),
                    _mm512_xor_si512(st3, _mm512_loadu_si512(saved_p0 + 3u))));
            const __m512i d47 = _mm512_or_si512(
                _mm512_or_si512(
                    _mm512_xor_si512(st4, _mm512_loadu_si512(saved_p0 + 4u)),
                    _mm512_xor_si512(st5, _mm512_loadu_si512(saved_p0 + 5u))),
                _mm512_or_si512(
                    _mm512_xor_si512(st6, _mm512_loadu_si512(saved_p0 + 6u)),
                    _mm512_xor_si512(st7, _mm512_loadu_si512(saved_p0 + 7u))));
            const __m512i d512 = _mm512_or_si512(d03, d47);
            __m256i d256 = _mm256_or_si256(_mm512_castsi512_si256(d512), _mm512_extracti64x4_epi64(d512, 1));
            __asm__ volatile("" : "+x"(d256));
            if (_mm256_testz_si256(d256, d256) != 0) {
                pass_win_out[2u * pass_bytes] = 0xFFu;
                converged_p1 = true;
                break;
            }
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
    return kWavaFlagHasTieBits | (converged_p1 ? kWavaFlagConvergedP1 : 0u);
}

} // namespace BOBCAT_VIT_AVX512_TIER_NS

static inline uint32_t circular_wava4_avx512(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t num_states,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    if (num_states == 8u) {
        return avx2_core::circular_wava4_avx2(
            step_bm4, total_steps, num_states, plan,
            metric_a, metric_b, pass_win_out, pass1_end_metrics);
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
        if (max_bm <= 20) {
            return BOBCAT_VIT_AVX512_TIER_NS::circular_wava4_k9_u8_avx512(step_bm4, total_steps, plan, metric_a, metric_b, pass_win_out, pass1_end_metrics);
        }
        if (max_bm <= 5400) {
            return BOBCAT_VIT_AVX512_TIER_NS::circular_wava4_k9_u16_avx512(step_bm4, total_steps, plan, metric_a, metric_b, pass_win_out, pass1_end_metrics);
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
    return 0u;
}


static inline void wava_closed_origins_avx512(
    const uint8_t *pass_win_out,
    uint32_t total_steps,
    uint32_t num_states,
    uint8_t *orig_scratch,
    uint8_t *closed_out) noexcept {
    if (num_states == 256u) {
        alignas(64) static constexpr uint8_t kId256[256] = {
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
        const __m512i v_qperm = _mm512_setr_epi64(0, 4, 1, 5, 2, 6, 3, 7);
        const __m512i v_ones = _mm512_set1_epi8(1);
        const __m512i id0 = _mm512_load_si512(kId256 + 0u);
        const __m512i id1 = _mm512_load_si512(kId256 + 64u);
        const __m512i id2 = _mm512_load_si512(kId256 + 128u);
        const __m512i id3 = _mm512_load_si512(kId256 + 192u);

        const size_t pass_bytes = static_cast<size_t>(total_steps) * 256u;
        const uint32_t n_passes = (pass_win_out[2u * pass_bytes] == 0xFFu) ? 2u : 4u;
        for (uint32_t pass = 0u; pass < n_passes; ++pass) {
            const uint8_t *pw = pass_win_out + static_cast<size_t>(pass) * pass_bytes;
            __m512i oz0 = id0, oz1 = id1, oz2 = id2, oz3 = id3;

            for (uint32_t t = 0u; t < total_steps; ++t) {
                const uint8_t *w_row = pw + static_cast<size_t>(t) * 256u;
                const __m512i p0 = _mm512_permutexvar_epi64(v_qperm, oz0);
                const __m512i p2 = _mm512_permutexvar_epi64(v_qperm, oz2);
                const __mmask64 m0 = _mm512_test_epi8_mask(_mm512_loadu_si512(w_row + 0u), v_ones);
                const __mmask64 m1 = _mm512_test_epi8_mask(_mm512_loadu_si512(w_row + 64u), v_ones);
                const __m512i nz0 = _mm512_mask_blend_epi8(m0, _mm512_unpacklo_epi8(p0, p0), _mm512_unpacklo_epi8(p2, p2));
                const __m512i nz1 = _mm512_mask_blend_epi8(m1, _mm512_unpackhi_epi8(p0, p0), _mm512_unpackhi_epi8(p2, p2));

                const __m512i p1 = _mm512_permutexvar_epi64(v_qperm, oz1);
                const __m512i p3 = _mm512_permutexvar_epi64(v_qperm, oz3);
                const __mmask64 m2 = _mm512_test_epi8_mask(_mm512_loadu_si512(w_row + 128u), v_ones);
                const __mmask64 m3 = _mm512_test_epi8_mask(_mm512_loadu_si512(w_row + 192u), v_ones);
                const __m512i nz2 = _mm512_mask_blend_epi8(m2, _mm512_unpacklo_epi8(p1, p1), _mm512_unpacklo_epi8(p3, p3));
                const __m512i nz3 = _mm512_mask_blend_epi8(m3, _mm512_unpackhi_epi8(p1, p1), _mm512_unpackhi_epi8(p3, p3));

                oz0 = nz0; oz1 = nz1; oz2 = nz2; oz3 = nz3;
            }
            uint8_t *c_dst = closed_out + static_cast<size_t>(pass) * 256u;
            const __m512i c0 = _mm512_maskz_mov_epi8(_mm512_cmpeq_epi8_mask(oz0, id0), v_ones);
            const __m512i c1 = _mm512_maskz_mov_epi8(_mm512_cmpeq_epi8_mask(oz1, id1), v_ones);
            const __m512i c2 = _mm512_maskz_mov_epi8(_mm512_cmpeq_epi8_mask(oz2, id2), v_ones);
            const __m512i c3 = _mm512_maskz_mov_epi8(_mm512_cmpeq_epi8_mask(oz3, id3), v_ones);
            _mm512_storeu_si512(c_dst + 0u,   c0);
            _mm512_storeu_si512(c_dst + 64u,  c1);
            _mm512_storeu_si512(c_dst + 128u, c2);
            _mm512_storeu_si512(c_dst + 192u, c3);
            if (n_passes == 2u && pass == 1u) {
                for (uint32_t dp = 2u; dp < 4u; ++dp) {
                    uint8_t *dup = closed_out + static_cast<size_t>(dp) * 256u;
                    _mm512_storeu_si512(dup + 0u,   c0);
                    _mm512_storeu_si512(dup + 64u,  c1);
                    _mm512_storeu_si512(dup + 128u, c2);
                    _mm512_storeu_si512(dup + 192u, c3);
                }
            }
        }
        return;
    }
    avx2_core::wava_closed_origins_avx2(pass_win_out, total_steps, num_states, orig_scratch, closed_out);
}

} // namespace bobcat::viterbi::avx512_core

#endif // BOBCAT_VITERBI_AVX512_COMMON_HPP
