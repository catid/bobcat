
#if defined(__x86_64__) || defined(_M_X64)
#define BOBCAT_VARA_USE_GFNI 1
#define BOBCAT_VARA_TABLE_SYM kVaraTableAvx2Gfni
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — AVX2 / AVX2+GFNI Kernel Tier for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vara_hf/kernels_common.hpp"
#include <immintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx2,gfni"))), apply_to=function)
#endif
namespace bobcat::vara_hf {

namespace {

static void qrn_scale_tones_avx2_gfni(
    const int16_t *matched_q12, size_t tones, int32_t winsor_a,
    uint32_t variance_q24, int16_t *out_llrs_q8) noexcept {
    size_t i = 0u;
    if (variance_q24 == 0u) {
        const __m256i z = _mm256_setzero_si256();
        for (; i + 16u <= tones; i += 16u) {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_llrs_q8 + i), z);
        }
        for (; i < tones; ++i) {
            out_llrs_q8[i] = 0;
        }
        return;
    }
    if (variance_q24 <= 738u) {
        const __m256i c4096 = _mm256_set1_epi16(4096);
        for (; i + 16u <= tones; i += 16u) {
            const __m256i y = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(matched_q12 + i));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_llrs_q8 + i), _mm256_sign_epi16(c4096, y));
        }
        for (; i < tones; ++i) {
            out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
        }
        return;
    }

    const uint64_t den = static_cast<uint64_t>(variance_q24) << 9u;
    uint32_t sh = 20u;
    if ((uint64_t{1549082005} >> 1u) < den) {
        sh = 31u;
    } else {
        while (sh < 31u && (uint64_t{1549082005} >> (32u - (sh + 1u))) < den) {
            ++sh;
        }
    }
    const uint32_t recip = static_cast<uint32_t>((uint64_t{1549082005} << sh) / den);
    const uint64_t half = uint64_t{1} << (sh - 1u);
    const uint64_t guard_lo = half - 32768u;
    const uint64_t mask_f = (uint64_t{1} << sh) - 1u;

    const int16_t a_clamp = (winsor_a >= 32767) ? static_cast<int16_t>(32767) : static_cast<int16_t>(winsor_a);
    const bool clamp_i16 = (winsor_a <= 32767);
    const __m128i va_pos = _mm_set1_epi16(a_clamp);
    const __m128i va_neg = _mm_set1_epi16(static_cast<int16_t>(-a_clamp));
    const __m256i vrecip = _mm256_set1_epi32(static_cast<int32_t>(recip));
    const __m128i v4096 = _mm_set1_epi16(4096);

    #pragma GCC unroll 1
    for (; i + 8u <= tones; i += 8u) {
        const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i *>(matched_q12 + i));
        __m128i y16 = raw;
        __m128i mag16;
        if (clamp_i16) {
            y16 = _mm_max_epi16(va_neg, _mm_min_epi16(va_pos, raw));
            mag16 = _mm_abs_epi16(y16);
        } else {
            mag16 = _mm_abs_epi16(raw);
        }
        const __m256i mag32 = _mm256_cvtepu16_epi32(mag16);
        const __m256i p_even = _mm256_mul_epu32(mag32, vrecip);
        const __m256i p_odd = _mm256_mul_epu32(_mm256_srli_epi64(mag32, 32), vrecip);

        const __m256i vmask_f = _mm256_set1_epi64x(static_cast<long long>(mask_f));
        const __m256i vbias = _mm256_set1_epi64x(static_cast<long long>(0x8000000000000000ULL));
        const __m256i vguard_lo = _mm256_set1_epi64x(static_cast<long long>(guard_lo));
        const __m256i vguard_lim_b = _mm256_xor_si256(_mm256_set1_epi64x(32769LL), vbias);
        const __m256i vhalf_b = _mm256_xor_si256(_mm256_set1_epi64x(static_cast<long long>(half)), vbias);
        const __m128i vsh_cnt = _mm_cvtsi32_si128(static_cast<int32_t>(sh));

        const __m256i fe = _mm256_and_si256(p_even, vmask_f);
        const __m256i fo = _mm256_and_si256(p_odd, vmask_f);
        const __m256i ne_m = _mm256_cmpgt_epi64(vguard_lim_b, _mm256_xor_si256(_mm256_sub_epi64(fe, vguard_lo), vbias));
        const __m256i no_m = _mm256_cmpgt_epi64(vguard_lim_b, _mm256_xor_si256(_mm256_sub_epi64(fo, vguard_lo), vbias));
        if (_mm256_movemask_epi8(_mm256_or_si256(ne_m, no_m)) != 0) {
            for (size_t k = 0u; k < 8u; ++k) {
                out_llrs_q8[i + k] = qrn_scale_one_scalar(matched_q12[i + k], winsor_a, variance_q24);
            }
            continue;
        }
        const __m256i qe = _mm256_sub_epi64(_mm256_srl_epi64(p_even, vsh_cnt), _mm256_cmpgt_epi64(_mm256_xor_si256(fe, vbias), vhalf_b));
        const __m256i qo = _mm256_sub_epi64(_mm256_srl_epi64(p_odd, vsh_cnt), _mm256_cmpgt_epi64(_mm256_xor_si256(fo, vbias), vhalf_b));
        const __m256i q32 = _mm256_min_epi32(_mm256_or_si256(qe, _mm256_slli_epi64(qo, 32)), _mm256_set1_epi32(4096));
        const __m128i q16 = _mm_min_epi16(_mm_packs_epi32(_mm256_castsi256_si128(q32), _mm256_extracti128_si256(q32, 1)), v4096);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out_llrs_q8 + i), _mm_sign_epi16(q16, y16));
    }
    for (; i < tones; ++i) {
        out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
    }
}

static void wava_k9_step_256_avx2_gfni(
    const int32_t *prev_metric, const uint8_t *prev_origin, const int32_t *bm4,
    int32_t *next_metric, uint8_t *next_origin, uint8_t *pred_state_out) noexcept {
    const __m128i bm128 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bm4));
    const __m256i bm_vec = _mm256_broadcastsi128_si256(bm128);
    const __m256i bm_rev = _mm256_shuffle_epi32(bm_vec, 0x1B);
    const __m256i c128 = _mm256_set1_epi32(128);
#if BOBCAT_VARA_USE_GFNI
    const __m256i k9_mat = _mm256_set1_epi64x(static_cast<long long>(0x0E57000000000000ULL));
    const __m256i step_h = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
#endif

    #pragma GCC unroll 1
    for (uint32_t h = 0u; h < 128u; h += 8u) {
#if BOBCAT_VARA_USE_GFNI
        const __m256i h_vec = _mm256_add_epi32(_mm256_set1_epi32(static_cast<int32_t>(h)), step_h);
        const __m256i br32 = _mm256_and_si256(
            _mm256_gf2p8affine_epi64_epi8(h_vec, k9_mat, 0), _mm256_set1_epi32(3));
#else
        uint64_t br_u64 = 0u;
        memcpy(&br_u64, kWavaK9Br0 + h, sizeof(br_u64));
        const __m256i br32 = _mm256_cvtepu8_epi32(_mm_cvtsi64_si128(static_cast<long long>(br_u64)));
#endif
        const __m256i c_even = _mm256_permutevar8x32_epi32(bm_vec, br32);
        const __m256i c_comp = _mm256_permutevar8x32_epi32(bm_rev, br32);

        const __m256i m0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(prev_metric + h));
        const __m256i m1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(prev_metric + h + 128u));

        uint64_t o0_raw = 0u, o1_raw = 0u;
        memcpy(&o0_raw, prev_origin + h, 8u);
        memcpy(&o1_raw, prev_origin + h + 128u, 8u);
        const __m256i o0 = _mm256_cvtepu8_epi32(_mm_cvtsi64_si128(static_cast<long long>(o0_raw)));
        const __m256i o1 = _mm256_cvtepu8_epi32(_mm_cvtsi64_si128(static_cast<long long>(o1_raw)));

        const __m256i p0 = _mm256_setr_epi32(
            static_cast<int32_t>(h), static_cast<int32_t>(h + 1u),
            static_cast<int32_t>(h + 2u), static_cast<int32_t>(h + 3u),
            static_cast<int32_t>(h + 4u), static_cast<int32_t>(h + 5u),
            static_cast<int32_t>(h + 6u), static_cast<int32_t>(h + 7u));
        const __m256i p1 = _mm256_add_epi32(p0, c128);

        const __m256i e0 = _mm256_add_epi32(m0, c_even);
        const __m256i e1 = _mm256_add_epi32(m1, c_comp);
        const __m256i pick1_e = _mm256_cmpgt_epi32(e0, e1);
        const __m256i best_e = _mm256_blendv_epi8(e0, e1, pick1_e);
        const __m256i orig_e = _mm256_blendv_epi8(o0, o1, pick1_e);
        const __m256i pred_e = _mm256_blendv_epi8(p0, p1, pick1_e);

        const __m256i d0 = _mm256_add_epi32(m0, c_comp);
        const __m256i d1 = _mm256_add_epi32(m1, c_even);
        const __m256i pick1_o = _mm256_cmpgt_epi32(d0, d1);
        const __m256i best_o = _mm256_blendv_epi8(d0, d1, pick1_o);
        const __m256i orig_o = _mm256_blendv_epi8(o0, o1, pick1_o);
        const __m256i pred_o = _mm256_blendv_epi8(p0, p1, pick1_o);

        const __m256i ilo = _mm256_unpacklo_epi32(best_e, best_o);
        const __m256i ihi = _mm256_unpackhi_epi32(best_e, best_o);
        const __m256i m_out0 = _mm256_permute2x128_si256(ilo, ihi, 0x20);
        const __m256i m_out1 = _mm256_permute2x128_si256(ilo, ihi, 0x31);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(next_metric + 2u * h), m_out0);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(next_metric + 2u * h + 8u), m_out1);

        const __m256i o_ilo = _mm256_unpacklo_epi32(orig_e, orig_o);
        const __m256i o_ihi = _mm256_unpackhi_epi32(orig_e, orig_o);
        const __m256i o_out0 = _mm256_permute2x128_si256(o_ilo, o_ihi, 0x20);
        const __m256i o_out1 = _mm256_permute2x128_si256(o_ilo, o_ihi, 0x31);
        const __m256i o_16 = _mm256_permute4x64_epi64(_mm256_packs_epi32(o_out0, o_out1), 0xD8);
        const __m256i o_8 = _mm256_permute4x64_epi64(_mm256_packus_epi16(o_16, o_16), 0xD8);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(next_origin + 2u * h), _mm256_castsi256_si128(o_8));

        const __m256i p_ilo = _mm256_unpacklo_epi32(pred_e, pred_o);
        const __m256i p_ihi = _mm256_unpackhi_epi32(pred_e, pred_o);
        const __m256i p_out0 = _mm256_permute2x128_si256(p_ilo, p_ihi, 0x20);
        const __m256i p_out1 = _mm256_permute2x128_si256(p_ilo, p_ihi, 0x31);
        const __m256i p_16 = _mm256_permute4x64_epi64(_mm256_packs_epi32(p_out0, p_out1), 0xD8);
        const __m256i p_8 = _mm256_permute4x64_epi64(_mm256_packus_epi16(p_16, p_16), 0xD8);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(pred_state_out + 2u * h), _mm256_castsi256_si128(p_8));
    }


}

static void wava_k9_pass_64_avx2_gfni(
    int32_t *m_buf0, int32_t *m_buf1, uint8_t *o_buf0, uint8_t *o_buf1,
    const int32_t (*bm4_64)[4], uint8_t (*pred_64)[256]) noexcept {
    int32_t *cm = m_buf0;
    int32_t *nm = m_buf1;
    uint8_t *co = o_buf0;
    uint8_t *no = o_buf1;
    for (uint32_t t = 0u; t < 64u; ++t) {
        wava_k9_step_256_avx2_gfni(cm, co, bm4_64[t], nm, no, pred_64[t]);
        int32_t *tm = cm; cm = nm; nm = tm;
        uint8_t *to = co; co = no; no = to;
    }
}

static void qc_ldpc_row_minsum_avx2_gfni(
    int16_t * const *var_ptrs, int8_t * const *msg_ptrs, uint32_t deg, uint32_t Z) noexcept {
    const __m256i c127 = _mm256_set1_epi16(127);
    const __m256i c7 = _mm256_set1_epi16(7);

    int16_t *v0 = var_ptrs[0];
    int16_t *lane_word_1 = var_ptrs[1];
    int16_t *lane_word_2 = var_ptrs[2];
    int16_t *v3 = var_ptrs[3];
    int16_t *v4 = (deg == 5u) ? var_ptrs[4] : nullptr;
    int8_t *m0 = msg_ptrs[0];
    int8_t *m1 = msg_ptrs[1];
    int8_t *m2 = msg_ptrs[2];
    int8_t *m3 = msg_ptrs[3];
    int8_t *m4 = (deg == 5u) ? msg_ptrs[4] : nullptr;

    uint32_t t = 0u;
    #pragma GCC unroll 1
    for (; t + 16u <= Z; t += 16u) {
        const __m256i u0 = _mm256_sub_epi16(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(v0 + t)),
            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m0 + t))));
        const __m256i u1 = _mm256_sub_epi16(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lane_word_1 + t)),
            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m1 + t))));
        const __m256i u2 = _mm256_sub_epi16(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lane_word_2 + t)),
            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m2 + t))));
        const __m256i u3 = _mm256_sub_epi16(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(v3 + t)),
            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m3 + t))));

        const __m256i a0 = _mm256_min_epi16(_mm256_abs_epi16(u0), c127);
        const __m256i a1 = _mm256_min_epi16(_mm256_abs_epi16(u1), c127);
        const __m256i a2 = _mm256_min_epi16(_mm256_abs_epi16(u2), c127);
        const __m256i a3 = _mm256_min_epi16(_mm256_abs_epi16(u3), c127);

        __m256i min1 = _mm256_min_epi16(a0, a1);
        __m256i min2 = _mm256_max_epi16(a0, a1);
        min2 = _mm256_min_epi16(min2, _mm256_max_epi16(min1, a2));
        min1 = _mm256_min_epi16(min1, a2);
        min2 = _mm256_min_epi16(min2, _mm256_max_epi16(min1, a3));
        min1 = _mm256_min_epi16(min1, a3);

        __m256i sx = _mm256_xor_si256(
            _mm256_xor_si256(_mm256_srai_epi16(u0, 15), _mm256_srai_epi16(u1, 15)),
            _mm256_xor_si256(_mm256_srai_epi16(u2, 15), _mm256_srai_epi16(u3, 15)));

        __m256i u4 = _mm256_setzero_si256();
        __m256i a4 = c127;
        if (deg == 5u) {
            u4 = _mm256_sub_epi16(
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(v4 + t)),
                _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m4 + t))));
            a4 = _mm256_min_epi16(_mm256_abs_epi16(u4), c127);
            min2 = _mm256_min_epi16(min2, _mm256_max_epi16(min1, a4));
            min1 = _mm256_min_epi16(min1, a4);
            sx = _mm256_xor_si256(sx, _mm256_srai_epi16(u4, 15));
        }

        auto emit_edge = [&](int16_t *vp, int8_t *mp, __m256i ue, __m256i ae) noexcept {
            const __m256i mo = _mm256_blendv_epi8(min1, min2, _mm256_cmpeq_epi16(ae, min1));
            const __m256i sc = _mm256_srli_epi16(_mm256_mullo_epi16(mo, c7), 3);
            const __m256i neg_mask = _mm256_xor_si256(sx, _mm256_srai_epi16(ue, 15));
            const __m256i nm = _mm256_sub_epi16(_mm256_xor_si256(sc, neg_mask), neg_mask);
            const __m256i pk = _mm256_permute4x64_epi64(_mm256_packs_epi16(nm, nm), 0xD8);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(mp), _mm256_castsi256_si128(pk));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(vp), _mm256_add_epi16(ue, nm));
        };

        emit_edge(v0 + t, m0 + t, u0, a0);
        emit_edge(lane_word_1 + t, m1 + t, u1, a1);
        emit_edge(lane_word_2 + t, m2 + t, u2, a2);
        emit_edge(v3 + t, m3 + t, u3, a3);
        if (deg == 5u) {
            emit_edge(v4 + t, m4 + t, u4, a4);
        }
    }
    if (t < Z) {
        int16_t *tv[5] = { v0 + t, lane_word_1 + t, lane_word_2 + t, v3 + t, (deg == 5u) ? (v4 + t) : nullptr };
        int8_t *tm[5]  = { m0 + t, m1 + t, m2 + t, m3 + t, (deg == 5u) ? (m4 + t) : nullptr };
        qc_ldpc_row_minsum_scalar_impl(tv, tm, deg, Z - t);
    }
}

static int64_t dot_codeword_llr_q8_avx2_gfni(
    const uint8_t *codeword_msb, const int32_t *llr_sums_q8, size_t bit_count) noexcept {
    const size_t full_bytes = bit_count >> 3u;
    __m256i acc64 = _mm256_setzero_si256();
    size_t bi = 0u;

#if BOBCAT_VARA_USE_GFNI
    const __m256i bit_sel = _mm256_set1_epi64x(static_cast<long long>(0x0102040810204080ULL));
    const __m256i all_ones = _mm256_set1_epi64x(-1LL);
    const __m256i shuf_bcast = _mm256_setr_epi8(
        0,0,0,0,0,0,0,0, 1,1,1,1,1,1,1,1,
        2,2,2,2,2,2,2,2, 3,3,3,3,3,3,3,3);
    #pragma GCC unroll 1
    for (; bi + 4u <= full_bytes; bi += 4u) {
        uint32_t b4 = 0u;
        memcpy(&b4, codeword_msb + bi, 4u);
        const __m256i bcast = _mm256_shuffle_epi8(_mm256_set1_epi32(static_cast<int32_t>(b4)), shuf_bcast);
        const __m256i sgn8 = _mm256_gf2p8affine_epi64_epi8(_mm256_and_si256(bcast, bit_sel), all_ones, 0);
        const __m128i lo16 = _mm256_castsi256_si128(sgn8);
        const __m128i hi16 = _mm256_extracti128_si256(sgn8, 1);

        const __m256i s0 = _mm256_cvtepi8_epi32(lo16);
        const __m256i s1 = _mm256_cvtepi8_epi32(_mm_srli_si128(lo16, 8));
        const __m256i s2 = _mm256_cvtepi8_epi32(hi16);
        const __m256i s3 = _mm256_cvtepi8_epi32(_mm_srli_si128(hi16, 8));

        const int32_t *base = llr_sums_q8 + (bi << 3u);
        const __m256i l0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(base));
        const __m256i l1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(base + 8));
        const __m256i l2 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(base + 16));
        const __m256i l3 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(base + 24));

        const __m256i n01 = _mm256_add_epi32(
            _mm256_sub_epi32(_mm256_xor_si256(l0, s0), s0),
            _mm256_sub_epi32(_mm256_xor_si256(l1, s1), s1));
        const __m256i n23 = _mm256_add_epi32(
            _mm256_sub_epi32(_mm256_xor_si256(l2, s2), s2),
            _mm256_sub_epi32(_mm256_xor_si256(l3, s3), s3));
        const __m256i sum32 = _mm256_add_epi32(n01, n23);
        acc64 = _mm256_add_epi64(acc64, _mm256_cvtepi32_epi64(_mm256_castsi256_si128(sum32)));
        acc64 = _mm256_add_epi64(acc64, _mm256_cvtepi32_epi64(_mm256_extracti128_si256(sum32, 1)));
    }
#endif

    const __m256i m8 = _mm256_setr_epi32(0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01);
    #pragma GCC unroll 1
    for (; bi < full_bytes; ++bi) {
        const __m256i bv = _mm256_set1_epi32(static_cast<int32_t>(codeword_msb[bi]));
        const __m256i lv = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(llr_sums_q8 + (bi << 3u)));
        const __m256i sv = _mm256_cmpgt_epi32(_mm256_and_si256(bv, m8), _mm256_setzero_si256());
        const __m256i nv = _mm256_sub_epi32(_mm256_xor_si256(lv, sv), sv);
        acc64 = _mm256_add_epi64(acc64, _mm256_cvtepi32_epi64(_mm256_castsi256_si128(nv)));
        acc64 = _mm256_add_epi64(acc64, _mm256_cvtepi32_epi64(_mm256_extracti128_si256(nv, 1)));
    }

    const __m128i s128 = _mm_add_epi64(_mm256_castsi256_si128(acc64), _mm256_extracti128_si256(acc64, 1));
    const __m128i s64 = _mm_add_epi64(s128, _mm_unpackhi_epi64(s128, s128));
    int64_t total = static_cast<int64_t>(_mm_cvtsi128_si64(s64));
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        const uint32_t bit = (static_cast<uint32_t>(codeword_msb[i >> 3u]) >> (7u - static_cast<uint32_t>(i & 7u))) & 1u;
        const int32_t v = llr_sums_q8[i];
        total += (bit != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
    }
    return total;
}

} // namespace

extern const VaraKernelTable BOBCAT_VARA_TABLE_SYM = {
    &qrn_scale_tones_avx2_gfni,
    &wava_k9_pass_64_avx2_gfni,
    &qc_ldpc_row_minsum_avx2_gfni,
    &dot_codeword_llr_q8_avx2_gfni,
};

} // namespace bobcat::vara_hf
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_vara_kernels_avx2_gfni = int; }
