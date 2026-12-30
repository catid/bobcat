
#if defined(__x86_64__) || defined(_M_X64)
#define BOBCAT_VARA_USE_GFNI 1
#define BOBCAT_VARA_TABLE_SYM kVaraTableAvx512Gfni
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — AVX-512 / AVX-512+GFNI Kernel Tier for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vara_hf/kernels_common.hpp"
#include <immintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl,gfni"))), apply_to=function)
#endif
namespace bobcat::vara_hf {

namespace {

static void qrn_scale_tones_avx512_gfni(
    const int16_t *matched_q12, size_t tones, int32_t winsor_a,
    uint32_t variance_q24, int16_t *out_llrs_q8) noexcept {
    size_t i = 0u;
    if (variance_q24 == 0u) {
        const __m512i z = _mm512_setzero_si512();
        for (; i + 32u <= tones; i += 32u) {
            _mm512_storeu_si512(out_llrs_q8 + i, z);
        }
        for (; i < tones; ++i) {
            out_llrs_q8[i] = 0;
        }
        return;
    }
    if (variance_q24 <= 738u) {
        const __m512i c4096 = _mm512_set1_epi16(4096);
        const __m512i z = _mm512_setzero_si512();
        for (; i + 32u <= tones; i += 32u) {
            const __m512i y = _mm512_loadu_si512(matched_q12 + i);
            const __mmask32 pos = _mm512_cmpgt_epi16_mask(y, z);
            const __mmask32 neg = _mm512_cmplt_epi16_mask(y, z);
            __m512i r = _mm512_maskz_mov_epi16(pos, c4096);
            r = _mm512_mask_sub_epi16(r, neg, z, c4096);
            _mm512_storeu_si512(out_llrs_q8 + i, r);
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
    const __m256i va_pos = _mm256_set1_epi16(a_clamp);
    const __m256i va_neg = _mm256_set1_epi16(static_cast<int16_t>(-a_clamp));
    const __m512i vrecip = _mm512_set1_epi32(static_cast<int32_t>(recip));
    const __m256i v4096 = _mm256_set1_epi16(4096);
    const __m512i vmask_f = _mm512_set1_epi64(static_cast<long long>(mask_f));
    const __m512i vguard_lo = _mm512_set1_epi64(static_cast<long long>(guard_lo));
    const __m512i v32768 = _mm512_set1_epi64(32768LL);
    const __m512i vhalf = _mm512_set1_epi64(static_cast<long long>(half));
    const __m512i vone = _mm512_set1_epi64(1LL);
    const __m128i vsh_cnt = _mm_cvtsi32_si128(static_cast<int32_t>(sh));

    #pragma GCC unroll 1
    for (; i + 16u <= tones; i += 16u) {
        const __m256i raw = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(matched_q12 + i));
        __m256i y16 = raw;
        __m256i mag16;
        if (clamp_i16) {
            y16 = _mm256_max_epi16(va_neg, _mm256_min_epi16(va_pos, raw));
            mag16 = _mm256_abs_epi16(y16);
        } else {
            mag16 = _mm256_abs_epi16(raw);
        }
        const __m512i mag32 = _mm512_cvtepu16_epi32(mag16);
        const __m512i p_even = _mm512_mul_epu32(mag32, vrecip);
        const __m512i p_odd = _mm512_mul_epu32(_mm512_srli_epi64(mag32, 32), vrecip);

        const __m512i fe = _mm512_and_si512(p_even, vmask_f);
        const __m512i fo = _mm512_and_si512(p_odd, vmask_f);
        const __mmask8 ne_m = _mm512_cmple_epu64_mask(_mm512_sub_epi64(fe, vguard_lo), v32768);
        const __mmask8 no_m = _mm512_cmple_epu64_mask(_mm512_sub_epi64(fo, vguard_lo), v32768);
        if (static_cast<uint32_t>(ne_m | no_m) != 0u) {
            for (size_t k = 0u; k < 16u; ++k) {
                out_llrs_q8[i + k] = qrn_scale_one_scalar(matched_q12[i + k], winsor_a, variance_q24);
            }
            continue;
        }
        const __m512i qe0 = _mm512_srl_epi64(p_even, vsh_cnt);
        const __m512i qe = _mm512_mask_add_epi64(qe0, _mm512_cmpgt_epu64_mask(fe, vhalf), qe0, vone);
        const __m512i qo0 = _mm512_srl_epi64(p_odd, vsh_cnt);
        const __m512i qo = _mm512_mask_add_epi64(qo0, _mm512_cmpgt_epu64_mask(fo, vhalf), qo0, vone);
        const __m512i q32 = _mm512_min_epi32(_mm512_or_si512(qe, _mm512_slli_epi64(qo, 32)), _mm512_set1_epi32(4096));
        const __m256i qv = _mm256_min_epi16(_mm512_cvtepi32_epi16(q32), v4096);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_llrs_q8 + i), _mm256_sign_epi16(qv, y16));
    }
    for (; i < tones; ++i) {
        out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
    }
}

static void wava_k9_pass_64_avx512_gfni(
    int32_t *m_buf0, int32_t *m_buf1, uint8_t *o_buf0, uint8_t *o_buf1,
    const int32_t (*bm4_64)[4], uint8_t (*pred_64)[256]) noexcept {
    alignas(64) static constexpr uint8_t kStepBytes64[64] = {
         0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
        16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
        32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
        48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63
    };
#if BOBCAT_VARA_USE_GFNI
    alignas(64) uint8_t br_tbl[128];
    {
        const __m512i k9_mat = _mm512_set1_epi64(static_cast<long long>(0x0E57000000000000ULL));
        const __m512i m3 = _mm512_set1_epi8(3);
        const __m512i idx0 = _mm512_load_si512(kStepBytes64);
        const __m512i idx1 = _mm512_add_epi8(idx0, _mm512_set1_epi8(64));
        _mm512_store_si512(br_tbl, _mm512_and_si512(_mm512_gf2p8affine_epi64_epi8(idx0, k9_mat, 0), m3));
        _mm512_store_si512(br_tbl + 64u, _mm512_and_si512(_mm512_gf2p8affine_epi64_epi8(idx1, k9_mat, 0), m3));
    }
    const uint8_t *br_src = br_tbl;
#else
    const uint8_t *br_src = kWavaK9Br0;
#endif

    const __m512i perm_lo = _mm512_setr_epi32(
        0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
    const __m512i perm_hi = _mm512_setr_epi32(
        8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31);
    const __m128i step_b = _mm_load_si128(reinterpret_cast<const __m128i *>(kStepBytes64));
    const __m128i c128_b = _mm_set1_epi8(static_cast<char>(0x80));

    int32_t *cm = m_buf0;
    int32_t *nm = m_buf1;
    uint8_t *co = o_buf0;
    uint8_t *no = o_buf1;

    for (uint32_t t = 0u; t < 64u; ++t) {
        const __m128i bm128 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bm4_64[t]));
        const __m512i bm_vec = _mm512_broadcast_i32x4(bm128);
        const __m512i bm_comp_lut = _mm512_shuffle_epi32(bm_vec, static_cast<_MM_PERM_ENUM>(0x1B));
        uint8_t *pred_out = pred_64[t];

        #pragma GCC unroll 2
        for (uint32_t h = 0u; h < 128u; h += 16u) {
            const __m128i br_b = _mm_loadu_si128(reinterpret_cast<const __m128i *>(br_src + h));
            const __m512i br32 = _mm512_cvtepu8_epi32(br_b);
            const __m512i c_even = _mm512_permutexvar_epi32(br32, bm_vec);
            const __m512i c_comp = _mm512_permutexvar_epi32(br32, bm_comp_lut);

            const __m512i m0 = _mm512_loadu_si512(cm + h);
            const __m512i m1 = _mm512_loadu_si512(cm + h + 128u);

            const __m512i e0 = _mm512_add_epi32(m0, c_even);
            const __m512i e1 = _mm512_add_epi32(m1, c_comp);
            const __mmask16 pick1_e = _mm512_cmplt_epi32_mask(e1, e0);
            const __m512i best_e = _mm512_mask_blend_epi32(pick1_e, e0, e1);

            const __m512i d0 = _mm512_add_epi32(m0, c_comp);
            const __m512i d1 = _mm512_add_epi32(m1, c_even);
            const __mmask16 pick1_o = _mm512_cmplt_epi32_mask(d1, d0);
            const __m512i best_o = _mm512_mask_blend_epi32(pick1_o, d0, d1);

            _mm512_storeu_si512(nm + 2u * h, _mm512_permutex2var_epi32(best_e, perm_lo, best_o));
            _mm512_storeu_si512(nm + 2u * h + 16u, _mm512_permutex2var_epi32(best_e, perm_hi, best_o));

            const __m128i o0_8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(co + h));
            const __m128i o1_8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(co + h + 128u));
            const __m128i orig_e8 = _mm_mask_blend_epi8(pick1_e, o0_8, o1_8);
            const __m128i orig_o8 = _mm_mask_blend_epi8(pick1_o, o0_8, o1_8);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(no + 2u * h), _mm_unpacklo_epi8(orig_e8, orig_o8));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(no + 2u * h + 16u), _mm_unpackhi_epi8(orig_e8, orig_o8));

            const __m128i p0_8 = _mm_add_epi8(_mm_set1_epi8(static_cast<char>(h)), step_b);
            const __m128i p1_8 = _mm_or_si128(p0_8, c128_b);
            const __m128i pred_e8 = _mm_mask_blend_epi8(pick1_e, p0_8, p1_8);
            const __m128i pred_o8 = _mm_mask_blend_epi8(pick1_o, p0_8, p1_8);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(pred_out + 2u * h), _mm_unpacklo_epi8(pred_e8, pred_o8));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(pred_out + 2u * h + 16u), _mm_unpackhi_epi8(pred_e8, pred_o8));
        }

        int32_t *tm = cm; cm = nm; nm = tm;
        uint8_t *to = co; co = no; no = to;
    }
}

static void qc_ldpc_row_minsum_avx512_gfni(
    int16_t * const *var_ptrs, int8_t * const *msg_ptrs, uint32_t deg, uint32_t Z) noexcept {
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

    if (Z == 16u) {
        // Exact 256-bit VL vector for Z=16 (k=128)
        const __m256i c127 = _mm256_set1_epi16(127);
        const __m256i c7 = _mm256_set1_epi16(7);
        const __m256i u0 = _mm256_sub_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(v0)),
                                            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m0))));
        const __m256i u1 = _mm256_sub_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(lane_word_1)),
                                            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m1))));
        const __m256i u2 = _mm256_sub_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(lane_word_2)),
                                            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m2))));
        const __m256i u3 = _mm256_sub_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(v3)),
                                            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m3))));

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
            u4 = _mm256_sub_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(v4)),
                                  _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m4))));
            a4 = _mm256_min_epi16(_mm256_abs_epi16(u4), c127);
            min2 = _mm256_min_epi16(min2, _mm256_max_epi16(min1, a4));
            min1 = _mm256_min_epi16(min1, a4);
            sx = _mm256_xor_si256(sx, _mm256_srai_epi16(u4, 15));
        }

        auto emit16 = [&](int16_t *vp, int8_t *mp, __m256i ue, __m256i ae) noexcept {
            const __m256i mo = _mm256_blendv_epi8(min1, min2, _mm256_cmpeq_epi16(ae, min1));
            const __m256i sc = _mm256_srli_epi16(_mm256_mullo_epi16(mo, c7), 3);
            const __m256i neg_mask = _mm256_xor_si256(sx, _mm256_srai_epi16(ue, 15));
            const __m256i nm = _mm256_sub_epi16(_mm256_xor_si256(sc, neg_mask), neg_mask);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(mp), _mm256_cvtepi16_epi8(nm));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(vp), _mm256_add_epi16(ue, nm));
        };
        emit16(v0, m0, u0, a0);
        emit16(lane_word_1, m1, u1, a1);
        emit16(lane_word_2, m2, u2, a2);
        emit16(v3, m3, u3, a3);
        if (deg == 5u) emit16(v4, m4, u4, a4);
        return;
    }

    const __m512i c127 = _mm512_set1_epi16(127);
    const __m512i c7 = _mm512_set1_epi16(7);

    uint32_t t = 0u;
    #pragma GCC unroll 1
    for (; t + 32u <= Z; t += 32u) {
        const __m512i u0 = _mm512_sub_epi16(
            _mm512_loadu_si512(v0 + t),
            _mm512_cvtepi8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(m0 + t))));
        const __m512i u1 = _mm512_sub_epi16(
            _mm512_loadu_si512(lane_word_1 + t),
            _mm512_cvtepi8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(m1 + t))));
        __m512i min1 = _mm512_min_epi16(_mm512_min_epi16(_mm512_abs_epi16(u0), c127),
                                        _mm512_min_epi16(_mm512_abs_epi16(u1), c127));
        __m512i min2 = _mm512_max_epi16(_mm512_min_epi16(_mm512_abs_epi16(u0), c127),
                                        _mm512_min_epi16(_mm512_abs_epi16(u1), c127));

        const __m512i u2 = _mm512_sub_epi16(
            _mm512_loadu_si512(lane_word_2 + t),
            _mm512_cvtepi8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(m2 + t))));
        {
            const __m512i a2 = _mm512_min_epi16(_mm512_abs_epi16(u2), c127);
            min2 = _mm512_min_epi16(min2, _mm512_max_epi16(min1, a2));
            min1 = _mm512_min_epi16(min1, a2);
        }

        const __m512i u3 = _mm512_sub_epi16(
            _mm512_loadu_si512(v3 + t),
            _mm512_cvtepi8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(m3 + t))));
        {
            const __m512i a3 = _mm512_min_epi16(_mm512_abs_epi16(u3), c127);
            min2 = _mm512_min_epi16(min2, _mm512_max_epi16(min1, a3));
            min1 = _mm512_min_epi16(min1, a3);
        }

        __m512i sx = _mm512_xor_si512(
            _mm512_xor_si512(_mm512_srai_epi16(u0, 15), _mm512_srai_epi16(u1, 15)),
            _mm512_xor_si512(_mm512_srai_epi16(u2, 15), _mm512_srai_epi16(u3, 15)));

        auto emit32 = [&](int16_t *vp, int8_t *mp, __m512i ue) noexcept {
            const __m512i ae = _mm512_min_epi16(_mm512_abs_epi16(ue), c127);
            const __mmask32 eq = _mm512_cmpeq_epi16_mask(ae, min1);
            const __m512i mo = _mm512_mask_blend_epi16(eq, min1, min2);
            const __m512i sc = _mm512_srli_epi16(_mm512_mullo_epi16(mo, c7), 3);
            const __m512i neg_mask = _mm512_xor_si512(sx, _mm512_srai_epi16(ue, 15));
            const __m512i nm = _mm512_sub_epi16(_mm512_xor_si512(sc, neg_mask), neg_mask);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(mp), _mm512_cvtepi16_epi8(nm));
            _mm512_storeu_si512(vp, _mm512_add_epi16(ue, nm));
        };

        if (deg == 5u) {
            const __m512i u4 = _mm512_sub_epi16(
                _mm512_loadu_si512(v4 + t),
                _mm512_cvtepi8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(m4 + t))));
            const __m512i a4 = _mm512_min_epi16(_mm512_abs_epi16(u4), c127);
            min2 = _mm512_min_epi16(min2, _mm512_max_epi16(min1, a4));
            min1 = _mm512_min_epi16(min1, a4);
            sx = _mm512_xor_si512(sx, _mm512_srai_epi16(u4, 15));
            emit32(v4 + t, m4 + t, u4);
        }
        emit32(v0 + t, m0 + t, u0);
        emit32(lane_word_1 + t, m1 + t, u1);
        emit32(lane_word_2 + t, m2 + t, u2);
        emit32(v3 + t, m3 + t, u3);
    }
    if (t < Z) {
        qc_ldpc_row_minsum_scalar_impl(var_ptrs, msg_ptrs, deg, Z, t);
    }
}

static int64_t dot_codeword_llr_q8_avx512_gfni(
    const uint8_t *codeword_msb, const int32_t *llr_sums_q8, size_t bit_count) noexcept {
    const size_t full_bytes = bit_count >> 3u;
    __m512i acc64 = _mm512_setzero_si512();
    size_t bi = 0u;

#if BOBCAT_VARA_USE_GFNI
    const __m256i bit_sel256 = _mm256_set1_epi64x(static_cast<long long>(0x0102040810204080ULL));
    const __m256i all_ones256 = _mm256_set1_epi64x(-1LL);
    const __m256i shuf_bcast = _mm256_setr_epi8(
        0,0,0,0,0,0,0,0, 1,1,1,1,1,1,1,1,
        2,2,2,2,2,2,2,2, 3,3,3,3,3,3,3,3);
    #pragma GCC unroll 1
    for (; bi + 4u <= full_bytes; bi += 4u) {
        uint32_t b4 = 0u;
        memcpy(&b4, codeword_msb + bi, 4u);
        const __m256i bcast = _mm256_shuffle_epi8(_mm256_set1_epi32(static_cast<int32_t>(b4)), shuf_bcast);
        const __m256i sgn8 = _mm256_gf2p8affine_epi64_epi8(_mm256_and_si256(bcast, bit_sel256), all_ones256, 0);
        const __m512i s0 = _mm512_cvtepi8_epi32(_mm256_castsi256_si128(sgn8));
        const __m512i s1 = _mm512_cvtepi8_epi32(_mm256_extracti128_si256(sgn8, 1));
        const int32_t *base = llr_sums_q8 + (bi << 3u);
        const __m512i l0 = _mm512_loadu_si512(base);
        const __m512i l1 = _mm512_loadu_si512(base + 16);
        const __m512i sum32 = _mm512_add_epi32(
            _mm512_sub_epi32(_mm512_xor_si512(l0, s0), s0),
            _mm512_sub_epi32(_mm512_xor_si512(l1, s1), s1));
        acc64 = _mm512_add_epi64(acc64, _mm512_cvtepi32_epi64(_mm512_castsi512_si256(sum32)));
        acc64 = _mm512_add_epi64(acc64, _mm512_cvtepi32_epi64(_mm512_extracti64x4_epi64(sum32, 1)));
    }
#else
    alignas(64) static constexpr int32_t kBitMasks16[16] = {
        0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01,
        0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100
    };
    const __m512i bit_masks = _mm512_load_si512(kBitMasks16);
    #pragma GCC unroll 1
    for (; bi + 2u <= full_bytes; bi += 2u) {
        const uint32_t b2 = static_cast<uint32_t>(codeword_msb[bi]) |
                            (static_cast<uint32_t>(codeword_msb[bi + 1u]) << 8u);
        const __m512i lv = _mm512_loadu_si512(llr_sums_q8 + (bi << 3u));
        const __mmask16 neg = _mm512_test_epi32_mask(_mm512_set1_epi32(static_cast<int32_t>(b2)), bit_masks);
        const __m512i nv = _mm512_mask_sub_epi32(lv, neg, _mm512_setzero_si512(), lv);
        acc64 = _mm512_add_epi64(acc64, _mm512_cvtepi32_epi64(_mm512_castsi512_si256(nv)));
        acc64 = _mm512_add_epi64(acc64, _mm512_cvtepi32_epi64(_mm512_extracti64x4_epi64(nv, 1)));
    }
#endif

    const __m256i s256 = _mm256_add_epi64(_mm512_castsi512_si256(acc64), _mm512_extracti64x4_epi64(acc64, 1));
    const __m128i s128 = _mm_add_epi64(_mm256_castsi256_si128(s256), _mm256_extracti128_si256(s256, 1));
    const __m128i s64 = _mm_add_epi64(s128, _mm_unpackhi_epi64(s128, s128));
    int64_t total = static_cast<int64_t>(_mm_cvtsi128_si64(s64));
    #pragma GCC unroll 1
    for (; bi < full_bytes; ++bi) {
        __asm__ volatile("" : "+r"(total));
        const uint8_t byte = codeword_msb[bi];
        const int32_t *p = llr_sums_q8 + (bi << 3u);
        for (uint32_t b = 0u; b < 8u; ++b) {
            const int32_t v = p[b];
            total += (((byte >> (7u - b)) & 1u) != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
        }
    }
    #pragma GCC unroll 1
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        __asm__ volatile("" : "+r"(total));
        const uint32_t bit = (static_cast<uint32_t>(codeword_msb[i >> 3u]) >> (7u - static_cast<uint32_t>(i & 7u))) & 1u;
        const int32_t v = llr_sums_q8[i];
        total += (bit != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
    }
    return total;
}

} // namespace

extern const VaraKernelTable BOBCAT_VARA_TABLE_SYM = {
    &qrn_scale_tones_avx512_gfni,
    &wava_k9_pass_64_avx512_gfni,
    &qc_ldpc_row_minsum_avx512_gfni,
    &dot_codeword_llr_q8_avx512_gfni,
};

} // namespace bobcat::vara_hf
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_vara_kernels_avx512_gfni = int; }
