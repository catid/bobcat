
#if defined(__x86_64__) || defined(_M_X64)
#define BOBCAT_WL_USE_GFNI 1
#define BOBCAT_WL_TABLE_SYM kWirelessTableAvx2Gfni
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — AVX2 / AVX2+GFNI Kernel Tier for Gated Wireless Adapters
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "wireless/kernels_common.hpp"
#include <immintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx2,gfni"))), apply_to=function)
#endif
namespace bobcat::wireless {

namespace {

static uint32_t adsb_count_valid_sums_avx2_gfni(
    const int16_t *sums_q12, uint32_t burst_start, uint32_t burst_bits) noexcept {
    const __m256i lo_m1 = _mm256_set1_epi16(2047);
    const __m256i hi_p1 = _mm256_set1_epi16(6145);
    const __m256i one = _mm256_set1_epi16(1);
    __m256i acc = _mm256_setzero_si256();
    for (uint32_t i = 0u; i < 112u; i += 16u) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(sums_q12 + i));
        const __m256i m = _mm256_and_si256(_mm256_cmpgt_epi16(v, lo_m1), _mm256_cmpgt_epi16(hi_p1, v));
        acc = _mm256_add_epi16(acc, _mm256_and_si256(m, one));
    }
    __m128i s = _mm_add_epi16(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
    s = _mm_hadd_epi16(s, s);
    s = _mm_hadd_epi16(s, s);
    s = _mm_hadd_epi16(s, s);
    uint32_t good = static_cast<uint32_t>(_mm_cvtsi128_si32(s) & 0xFFFF);
    for (uint32_t i = 0u; i < burst_bits; ++i) {
        const int16_t v = sums_q12[burst_start + i];
        if (v >= 2048 && v <= 6144) {
            --good;
        }
    }
    return good;
}

static void ble_demap_p4_q8_avx2_gfni(
    const int16_t *chip_llrs_q8, size_t coded_count, int32_t *out_coded_q8) noexcept {
    const __m256i w = _mm256_setr_epi16(
        1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1, 1, 1, -1, -1);
    size_t i = 0u;
    #pragma GCC unroll 1
    for (; i + 8u <= coded_count; i += 8u) {
        const __m256i v0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(chip_llrs_q8 + (i << 2u)));
        const __m256i lane_word_1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(chip_llrs_q8 + (i << 2u) + 16u));
        const __m256i h = _mm256_permute4x64_epi64(
            _mm256_hadd_epi32(_mm256_madd_epi16(v0, w), _mm256_madd_epi16(lane_word_1, w)), 0xD8);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_coded_q8 + i), h);
    }
    for (; i < coded_count; ++i) {
        const int16_t *p = chip_llrs_q8 + (i << 2u);
        out_coded_q8[i] = static_cast<int32_t>(p[0]) + p[1] - p[2] - p[3];
    }
}

static void ble_k4_forward_acs_8_avx2_gfni(
    const int32_t *coded_llrs, uint32_t data_steps, uint32_t total_steps,
    int32_t *end_metrics_out, uint8_t *pred_states_out, int32_t *runner_up_delta) noexcept {
    const __m128i vinf = _mm_set1_epi32(kK4InfMetric);
    const __m128i vinf_m1 = _mm_set1_epi32(kK4InfMetric - 1);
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

        const __m128i lo_unr = _mm_cmpgt_epi32(m_lo, vinf_m1);
        const __m128i hi_unr = _mm_cmpgt_epi32(m_hi, vinf_m1);

        const __m128i e0 = _mm_blendv_epi8(_mm_add_epi32(m_lo, ce), vinf, lo_unr);
        const __m128i e1 = _mm_blendv_epi8(_mm_add_epi32(m_hi, cc), vinf, hi_unr);
        const __m128i p1_e = _mm_cmpgt_epi32(e0, e1);
        const __m128i best_e = _mm_blendv_epi8(e0, e1, p1_e);
        const __m128i lose_e = _mm_blendv_epi8(e1, e0, p1_e);
        const __m128i pred_e = _mm_blendv_epi8(p0, p1, p1_e);
        const __m128i del_e = _mm_blendv_epi8(_mm_sub_epi32(lose_e, best_e), vmax32, _mm_cmpgt_epi32(lose_e, vinf_m1));

        __m128i best_o = vinf;
        __m128i pred_o = p0;
        __m128i del_o = vmax32;
        if (t < data_steps) {
            const __m128i o0 = _mm_blendv_epi8(_mm_add_epi32(m_lo, cc), vinf, lo_unr);
            const __m128i o1 = _mm_blendv_epi8(_mm_add_epi32(m_hi, ce), vinf, hi_unr);
            const __m128i p1_o = _mm_cmpgt_epi32(o0, o1);
            best_o = _mm_blendv_epi8(o0, o1, p1_o);
            const __m128i lose_o = _mm_blendv_epi8(o1, o0, p1_o);
            pred_o = _mm_blendv_epi8(p0, p1, p1_o);
            del_o = _mm_blendv_epi8(_mm_sub_epi32(lose_o, best_o), vmax32, _mm_cmpgt_epi32(lose_o, vinf_m1));
        }

        const __m128i nxt_lo = _mm_unpacklo_epi32(best_e, best_o);
        const __m128i nxt_hi = _mm_unpackhi_epi32(best_e, best_o);

        __m128i vmin = _mm_min_epi32(nxt_lo, nxt_hi);
        vmin = _mm_min_epi32(vmin, _mm_shuffle_epi32(vmin, 0x4E));
        vmin = _mm_min_epi32(vmin, _mm_shuffle_epi32(vmin, 0xB1));

        m_lo = _mm_blendv_epi8(_mm_sub_epi32(nxt_lo, vmin), vinf, _mm_cmpgt_epi32(nxt_lo, vinf_m1));
        m_hi = _mm_blendv_epi8(_mm_sub_epi32(nxt_hi, vmin), vinf, _mm_cmpgt_epi32(nxt_hi, vinf_m1));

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

static void reverse_bytes_lsb_msb_avx2_gfni(
    const uint8_t *src, uint8_t *dst, size_t byte_count) noexcept {
    size_t i = 0u;
#if BOBCAT_WL_USE_GFNI
    const __m256i rev_mat = _mm256_set1_epi64x(static_cast<long long>(0x8040201008040201ULL));
    const __m128i rev_mat128 = _mm_set1_epi64x(static_cast<long long>(0x8040201008040201ULL));
    for (; i + 32u <= byte_count; i += 32u) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + i));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), _mm256_gf2p8affine_epi64_epi8(v, rev_mat, 0));
    }
    for (; i + 16u <= byte_count; i += 16u) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + i), _mm_gf2p8affine_epi64_epi8(v, rev_mat128, 0));
    }
#else
    const __m256i lut = _mm256_setr_epi8(
        0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15,
        0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15);
    const __m256i m0f = _mm256_set1_epi8(0x0F);
    for (; i + 32u <= byte_count; i += 32u) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + i));
        const __m256i lo = _mm256_shuffle_epi8(lut, _mm256_and_si256(v, m0f));
        const __m256i hi = _mm256_shuffle_epi8(lut, _mm256_and_si256(_mm256_srli_epi16(v, 4), m0f));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), _mm256_or_si256(_mm256_slli_epi16(lo, 4), hi));
    }
#endif
    for (; i < byte_count; ++i) {
        dst[i] = bitrev8_scalar(src[i]);
    }
}

} // namespace

extern const WirelessKernelTable BOBCAT_WL_TABLE_SYM = {
    &adsb_count_valid_sums_avx2_gfni,
    &ble_demap_p4_q8_avx2_gfni,
    &ble_k4_forward_acs_8_avx2_gfni,
    &reverse_bytes_lsb_msb_avx2_gfni,
};

} // namespace bobcat::wireless
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_wireless_kernels_avx2_gfni = int; }
