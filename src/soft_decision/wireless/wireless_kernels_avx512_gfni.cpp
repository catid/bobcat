
#if defined(__x86_64__) || defined(_M_X64)
#define BOBCAT_WL_USE_GFNI 1
#define BOBCAT_WL_TABLE_SYM kWirelessTableAvx512Gfni
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — AVX-512 / AVX-512+GFNI Kernel Tier for Gated Wireless Adapters
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/checked.hpp"
#include "wireless/kernels_common.hpp"
#include <immintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl,gfni"))), apply_to=function)
#endif
namespace bobcat::wireless {

namespace {

static uint32_t adsb_count_valid_sums_avx512_gfni(
    const int16_t *sums_q12, uint32_t burst_start, uint32_t burst_bits) noexcept {
    const __m512i lo = _mm512_set1_epi16(2048);
    const __m512i hi = _mm512_set1_epi16(6144);
    uint32_t good = 0u;
    for (uint32_t i = 0u; i < 96u; i += 32u) {
        const __m512i v = _mm512_loadu_si512(sums_q12 + i);
        const __mmask32 m = _mm512_cmpge_epi16_mask(v, lo) & _mm512_cmple_epi16_mask(v, hi);
        good += static_cast<uint32_t>(popcount32(static_cast<uint32_t>(m)));
    }
    {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(sums_q12 + 96u));
        const __mmask16 m = _mm256_cmpge_epi16_mask(v, _mm256_set1_epi16(2048)) &
                            _mm256_cmple_epi16_mask(v, _mm256_set1_epi16(6144));
        good += static_cast<uint32_t>(popcount32(static_cast<uint32_t>(m)));
    }
    for (uint32_t i = 0u; i < burst_bits; ++i) {
        const int16_t v = sums_q12[burst_start + i];
        if (v >= 2048 && v <= 6144) {
            --good;
        }
    }
    return good;
}

static void ble_demap_p4_q8_avx512_gfni(
    const int16_t *chip_llrs_q8, size_t coded_count, int32_t *out_coded_q8) noexcept {
    const __m512i w = _mm512_set4_epi32(-0x00010001, 0x00010001, -0x00010001, 0x00010001);
    // Explicit 32-lane int16 weight [1, 1, -1, -1, ...]
    (void)w;
    const __m512i weights = _mm512_broadcast_i32x4(_mm_setr_epi16(1, 1, -1, -1, 1, 1, -1, -1));
    const __m512i idx_e = _mm512_setr_epi32(
        0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30);
    const __m512i idx_o = _mm512_setr_epi32(
        1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31);

    size_t i = 0u;
    #pragma GCC unroll 1
    for (; i + 16u <= coded_count; i += 16u) {
        const __m512i v0 = _mm512_loadu_si512(chip_llrs_q8 + (i << 2u));
        const __m512i lane_word_1 = _mm512_loadu_si512(chip_llrs_q8 + (i << 2u) + 32u);
        const __m512i p0 = _mm512_madd_epi16(v0, weights);
        const __m512i p1 = _mm512_madd_epi16(lane_word_1, weights);
        const __m512i res = _mm512_add_epi32(
            _mm512_permutex2var_epi32(p0, idx_e, p1),
            _mm512_permutex2var_epi32(p0, idx_o, p1));
        _mm512_storeu_si512(out_coded_q8 + i, res);
    }
    for (; i < coded_count; ++i) {
        const int16_t *p = chip_llrs_q8 + (i << 2u);
        out_coded_q8[i] = static_cast<int32_t>(p[0]) + p[1] - p[2] - p[3];
    }
}

static void ble_k4_forward_acs_8_avx512_gfni(
    const int32_t *coded_llrs, uint32_t data_steps, uint32_t total_steps,
    int32_t *end_metrics_out, uint8_t *pred_states_out, int32_t *runner_up_delta) noexcept {
    const __m128i vinf = _mm_set1_epi32(kK4InfMetric);
    const __m128i vmax32 = _mm_set1_epi32(INT32_MAX);
    const __m128i p0 = _mm_setr_epi32(0, 1, 2, 3);
    const __m128i p1 = _mm_setr_epi32(4, 5, 6, 7);

    __m128i m_lo = _mm_setr_epi32(0, kK4InfMetric, kK4InfMetric, kK4InfMetric);
    __m128i m_hi = vinf;

    #pragma GCC unroll 1
    for (uint32_t t = 0u; t < total_steps; ++t) {
        const int32_t l0 = coded_llrs[2u * t];
        const int32_t l1 = coded_llrs[2u * t + 1u];
        const int32_t d00 = (l0 < 0) ? -l0 : 0;
        const int32_t d01 = (l0 > 0) ?  l0 : 0;
        const int32_t d10 = (l1 < 0) ? -l1 : 0;
        const int32_t d11 = (l1 > 0) ?  l1 : 0;
        const int32_t bm0 = d00 + d10, bm1 = d00 + d11, bm2 = d01 + d10, bm3 = d01 + d11;

        const __m128i ce = _mm_setr_epi32(bm0, bm2, bm3, bm1);
        const __m128i cc = _mm_setr_epi32(bm3, bm1, bm0, bm2);

        const __mmask8 lo_unr = _mm_cmpge_epi32_mask(m_lo, vinf);
        const __mmask8 hi_unr = _mm_cmpge_epi32_mask(m_hi, vinf);

        const __m128i e0 = _mm_mask_blend_epi32(lo_unr, _mm_add_epi32(m_lo, ce), vinf);
        const __m128i e1 = _mm_mask_blend_epi32(hi_unr, _mm_add_epi32(m_hi, cc), vinf);
        const __mmask8 p1_e = _mm_cmplt_epi32_mask(e1, e0);
        const __m128i best_e = _mm_mask_blend_epi32(p1_e, e0, e1);
        const __m128i lose_e = _mm_mask_blend_epi32(p1_e, e1, e0);
        const __m128i pred_e = _mm_mask_blend_epi32(p1_e, p0, p1);
        const __m128i del_e = _mm_mask_blend_epi32(_mm_cmpge_epi32_mask(lose_e, vinf), _mm_sub_epi32(lose_e, best_e), vmax32);

        __m128i best_o = vinf;
        __m128i pred_o = p0;
        __m128i del_o = vmax32;
        if (t < data_steps) {
            const __m128i o0 = _mm_mask_blend_epi32(lo_unr, _mm_add_epi32(m_lo, cc), vinf);
            const __m128i o1 = _mm_mask_blend_epi32(hi_unr, _mm_add_epi32(m_hi, ce), vinf);
            const __mmask8 p1_o = _mm_cmplt_epi32_mask(o1, o0);
            best_o = _mm_mask_blend_epi32(p1_o, o0, o1);
            const __m128i lose_o = _mm_mask_blend_epi32(p1_o, o1, o0);
            pred_o = _mm_mask_blend_epi32(p1_o, p0, p1);
            del_o = _mm_mask_blend_epi32(_mm_cmpge_epi32_mask(lose_o, vinf), _mm_sub_epi32(lose_o, best_o), vmax32);
        }

        const __m128i nxt_lo = _mm_unpacklo_epi32(best_e, best_o);
        const __m128i nxt_hi = _mm_unpackhi_epi32(best_e, best_o);

        __m128i vmin = _mm_min_epi32(nxt_lo, nxt_hi);
        vmin = _mm_min_epi32(vmin, _mm_shuffle_epi32(vmin, 0x4E));
        vmin = _mm_min_epi32(vmin, _mm_shuffle_epi32(vmin, 0xB1));

        m_lo = _mm_mask_blend_epi32(_mm_cmpge_epi32_mask(nxt_lo, vinf), _mm_sub_epi32(nxt_lo, vmin), vinf);
        m_hi = _mm_mask_blend_epi32(_mm_cmpge_epi32_mask(nxt_hi, vinf), _mm_sub_epi32(nxt_hi, vmin), vinf);

        const __m128i pr_16 = _mm_packs_epi32(_mm_unpacklo_epi32(pred_e, pred_o), _mm_unpackhi_epi32(pred_e, pred_o));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(pred_states_out + static_cast<size_t>(t) * 8u),
                         _mm_packus_epi16(pr_16, pr_16));

        _mm256_storeu_si256(reinterpret_cast<__m256i *>(runner_up_delta + static_cast<size_t>(t) * 8u),
                            _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_unpacklo_epi32(del_e, del_o)),
                                                    _mm_unpackhi_epi32(del_e, del_o), 1));
    }

    _mm256_storeu_si256(reinterpret_cast<__m256i *>(end_metrics_out),
                        _mm256_inserti128_si256(_mm256_castsi128_si256(m_lo), m_hi, 1));
}

static void reverse_bytes_lsb_msb_avx512_gfni(
    const uint8_t *src, uint8_t *dst, size_t byte_count) noexcept {
    size_t i = 0u;
#if BOBCAT_WL_USE_GFNI
    const __m512i rev_mat512 = _mm512_set1_epi64(static_cast<long long>(0x8040201008040201ULL));
    const __m128i rev_mat128 = _mm_set1_epi64x(static_cast<long long>(0x8040201008040201ULL));
    for (; i + 64u <= byte_count; i += 64u) {
        const __m512i v = _mm512_loadu_si512(src + i);
        _mm512_storeu_si512(dst + i, _mm512_gf2p8affine_epi64_epi8(v, rev_mat512, 0));
    }
    for (; i + 16u <= byte_count; i += 16u) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + i), _mm_gf2p8affine_epi64_epi8(v, rev_mat128, 0));
    }
#else
    const __m512i lut = _mm512_broadcast_i32x4(
        _mm_setr_epi8(0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15));
    const __m512i m0f = _mm512_set1_epi8(0x0F);
    for (; i + 64u <= byte_count; i += 64u) {
        const __m512i v = _mm512_loadu_si512(src + i);
        const __m512i lo = _mm512_shuffle_epi8(lut, _mm512_and_si512(v, m0f));
        const __m512i hi = _mm512_shuffle_epi8(lut, _mm512_and_si512(_mm512_srli_epi16(v, 4), m0f));
        _mm512_storeu_si512(dst + i, _mm512_or_si512(_mm512_slli_epi16(lo, 4), hi));
    }
#endif
    for (; i < byte_count; ++i) {
        dst[i] = bitrev8_scalar(src[i]);
    }
}

} // namespace

extern const WirelessKernelTable BOBCAT_WL_TABLE_SYM = {
    &adsb_count_valid_sums_avx512_gfni,
    &ble_demap_p4_q8_avx512_gfni,
    &ble_k4_forward_acs_8_avx512_gfni,
    &reverse_bytes_lsb_msb_avx512_gfni,
};

} // namespace bobcat::wireless
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_wireless_kernels_avx512_gfni = int; }
