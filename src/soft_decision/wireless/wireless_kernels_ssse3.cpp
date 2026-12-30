/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — SSSE3 Kernel Tier for Gated Wireless Adapters
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "wireless/kernels_common.hpp"
#include <tmmintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif
namespace bobcat::wireless {

namespace {

static inline __m128i blend_sse2(__m128i a, __m128i b, __m128i mask) noexcept {
    return _mm_or_si128(_mm_and_si128(mask, b), _mm_andnot_si128(mask, a));
}

static inline __m128i min_epi32_sse2(__m128i a, __m128i b) noexcept {
    return blend_sse2(a, b, _mm_cmpgt_epi32(a, b));
}

static uint32_t adsb_count_valid_sums_ssse3(
    const int16_t *sums_q12, uint32_t burst_start, uint32_t burst_bits) noexcept {
    const __m128i lo_m1 = _mm_set1_epi16(2047);
    const __m128i hi_p1 = _mm_set1_epi16(6145);
    const __m128i one = _mm_set1_epi16(1);
    __m128i acc = _mm_setzero_si128();
    for (uint32_t i = 0u; i < 112u; i += 8u) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(sums_q12 + i));
        const __m128i m = _mm_and_si128(_mm_cmpgt_epi16(v, lo_m1), _mm_cmpgt_epi16(hi_p1, v));
        acc = _mm_add_epi16(acc, _mm_and_si128(m, one));
    }
    acc = _mm_hadd_epi16(acc, acc);
    acc = _mm_hadd_epi16(acc, acc);
    acc = _mm_hadd_epi16(acc, acc);
    uint32_t good = static_cast<uint32_t>(_mm_cvtsi128_si32(acc) & 0xFFFF);
    for (uint32_t i = 0u; i < burst_bits; ++i) {
        const int16_t v = sums_q12[burst_start + i];
        if (v >= 2048 && v <= 6144) {
            --good;
        }
    }
    return good;
}

static void ble_demap_p4_q8_ssse3(
    const int16_t *chip_llrs_q8, size_t coded_count, int32_t *out_coded_q8) noexcept {
    const __m128i w = _mm_setr_epi16(1, 1, -1, -1, 1, 1, -1, -1);
    size_t i = 0u;
    #pragma GCC unroll 1
    for (; i + 4u <= coded_count; i += 4u) {
        const __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(chip_llrs_q8 + (i << 2u)));
        const __m128i lane_word_1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(chip_llrs_q8 + (i << 2u) + 8u));
        const __m128i h = _mm_hadd_epi32(_mm_madd_epi16(v0, w), _mm_madd_epi16(lane_word_1, w));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out_coded_q8 + i), h);
    }
    for (; i < coded_count; ++i) {
        const int16_t *p = chip_llrs_q8 + (i << 2u);
        out_coded_q8[i] = static_cast<int32_t>(p[0]) + p[1] - p[2] - p[3];
    }
}

static void ble_k4_forward_acs_8_ssse3(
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

        // br_even = [0, 2, 3, 1], br_comp = [3, 1, 0, 2]
        const __m128i ce = _mm_setr_epi32(bm0, bm2, bm3, bm1);
        const __m128i cc = _mm_setr_epi32(bm3, bm1, bm0, bm2);

        const __m128i lo_unr = _mm_cmpgt_epi32(m_lo, vinf_m1);
        const __m128i hi_unr = _mm_cmpgt_epi32(m_hi, vinf_m1);

        const __m128i e0 = blend_sse2(_mm_add_epi32(m_lo, ce), vinf, lo_unr);
        const __m128i e1 = blend_sse2(_mm_add_epi32(m_hi, cc), vinf, hi_unr);
        const __m128i p1_e = _mm_cmpgt_epi32(e0, e1);
        const __m128i best_e = blend_sse2(e0, e1, p1_e);
        const __m128i lose_e = blend_sse2(e1, e0, p1_e);
        const __m128i pred_e = blend_sse2(p0, p1, p1_e);
        const __m128i del_e = blend_sse2(_mm_sub_epi32(lose_e, best_e), vmax32, _mm_cmpgt_epi32(lose_e, vinf_m1));

        __m128i best_o = vinf;
        __m128i pred_o = p0;
        __m128i del_o = vmax32;
        if (t < data_steps) {
            const __m128i o0 = blend_sse2(_mm_add_epi32(m_lo, cc), vinf, lo_unr);
            const __m128i o1 = blend_sse2(_mm_add_epi32(m_hi, ce), vinf, hi_unr);
            const __m128i p1_o = _mm_cmpgt_epi32(o0, o1);
            best_o = blend_sse2(o0, o1, p1_o);
            const __m128i lose_o = blend_sse2(o1, o0, p1_o);
            pred_o = blend_sse2(p0, p1, p1_o);
            del_o = blend_sse2(_mm_sub_epi32(lose_o, best_o), vmax32, _mm_cmpgt_epi32(lose_o, vinf_m1));
        }

        __m128i nxt_lo = _mm_unpacklo_epi32(best_e, best_o);
        __m128i nxt_hi = _mm_unpackhi_epi32(best_e, best_o);

        __m128i vmin = min_epi32_sse2(nxt_lo, nxt_hi);
        vmin = min_epi32_sse2(vmin, _mm_shuffle_epi32(vmin, 0x4E));
        vmin = min_epi32_sse2(vmin, _mm_shuffle_epi32(vmin, 0xB1));

        m_lo = blend_sse2(_mm_sub_epi32(nxt_lo, vmin), vinf, _mm_cmpgt_epi32(nxt_lo, vinf_m1));
        m_hi = blend_sse2(_mm_sub_epi32(nxt_hi, vmin), vinf, _mm_cmpgt_epi32(nxt_hi, vinf_m1));

        const __m128i pr_lo = _mm_unpacklo_epi32(pred_e, pred_o);
        const __m128i pr_hi = _mm_unpackhi_epi32(pred_e, pred_o);
        const __m128i pr_16 = _mm_packs_epi32(pr_lo, pr_hi);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(pred_states_out + static_cast<size_t>(t) * 8u),
                         _mm_packus_epi16(pr_16, pr_16));

        _mm_storeu_si128(reinterpret_cast<__m128i *>(runner_up_delta + static_cast<size_t>(t) * 8u),
                         _mm_unpacklo_epi32(del_e, del_o));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(runner_up_delta + static_cast<size_t>(t) * 8u + 4u),
                         _mm_unpackhi_epi32(del_e, del_o));
    }

    _mm_storeu_si128(reinterpret_cast<__m128i *>(end_metrics_out), m_lo);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(end_metrics_out + 4), m_hi);
}

static void reverse_bytes_lsb_msb_ssse3(
    const uint8_t *src, uint8_t *dst, size_t byte_count) noexcept {
    const __m128i lut = _mm_setr_epi8(0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15);
    const __m128i m0f = _mm_set1_epi8(0x0F);
    size_t i = 0u;
    for (; i + 16u <= byte_count; i += 16u) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + i));
        const __m128i lo = _mm_shuffle_epi8(lut, _mm_and_si128(v, m0f));
        const __m128i hi = _mm_shuffle_epi8(lut, _mm_and_si128(_mm_srli_epi16(v, 4), m0f));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + i), _mm_or_si128(_mm_slli_epi16(lo, 4), hi));
    }
    for (; i < byte_count; ++i) {
        dst[i] = bitrev8_scalar(src[i]);
    }
}

} // namespace

extern const WirelessKernelTable kWirelessTableSsse3 = {
    &adsb_count_valid_sums_ssse3,
    &ble_demap_p4_q8_ssse3,
    &ble_k4_forward_acs_8_ssse3,
    &reverse_bytes_lsb_msb_ssse3,
};

} // namespace bobcat::wireless
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_wireless_kernels_ssse3 = int; }
