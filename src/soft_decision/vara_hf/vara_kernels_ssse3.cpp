/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — SSSE3 Kernel Tier for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "vara_hf/kernels_common.hpp"
#include <tmmintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif
namespace bobcat::vara_hf {

namespace {

static inline __m128i blend_sse2(__m128i a, __m128i b, __m128i mask) noexcept {
    return _mm_or_si128(_mm_and_si128(mask, b), _mm_andnot_si128(mask, a));
}

[[maybe_unused]] static inline __m128i min_epi32_sse2(__m128i a, __m128i b) noexcept {
    const __m128i gt = _mm_cmpgt_epi32(a, b);
    return blend_sse2(a, b, gt);
}

static void qrn_scale_tones_ssse3(
    const int16_t *matched_q12, size_t tones, int32_t winsor_a,
    uint32_t variance_q24, int16_t *out_llrs_q8) noexcept {
    size_t i = 0u;
    if (variance_q24 == 0u) {
        const __m128i z = _mm_setzero_si128();
        for (; i + 8u <= tones; i += 8u) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_llrs_q8 + i), z);
        }
        for (; i < tones; ++i) {
            out_llrs_q8[i] = 0;
        }
        return;
    }
    if (variance_q24 <= 738u) {
        const __m128i c4096 = _mm_set1_epi16(4096);
        for (; i + 8u <= tones; i += 8u) {
            const __m128i y = _mm_loadu_si128(reinterpret_cast<const __m128i *>(matched_q12 + i));
            const __m128i r = _mm_sign_epi16(c4096, y);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_llrs_q8 + i), r);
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
    const int16_t a_clamp = (winsor_a >= 32767) ? static_cast<int16_t>(32767) : static_cast<int16_t>(winsor_a);
    const bool clamp_i16 = (winsor_a <= 32767);
    const __m128i va_pos = _mm_set1_epi16(a_clamp);
    const __m128i va_neg = _mm_set1_epi16(static_cast<int16_t>(-a_clamp));
    const __m128i vrecip = _mm_set1_epi32(static_cast<int32_t>(recip));
    const __m128i v4096 = _mm_set1_epi16(4096);

    #pragma GCC unroll 1
    for (; i + 4u <= tones; i += 4u) {
        const __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(matched_q12 + i));
        __m128i y16 = raw;
        __m128i mag16;
        if (clamp_i16) {
            y16 = _mm_max_epi16(va_neg, _mm_min_epi16(va_pos, raw));
            mag16 = _mm_abs_epi16(y16);
        } else {
            // abs(-32768) in unsigned 16-bit is 0x8000 == 32768u in _mm_abs_epi16!
            mag16 = _mm_abs_epi16(raw);
        }
        const __m128i mag32 = _mm_unpacklo_epi16(mag16, _mm_setzero_si128());
        const __m128i p02 = _mm_mul_epu32(mag32, vrecip);
        const __m128i p13 = _mm_mul_epu32(_mm_srli_epi64(mag32, 32), vrecip);

        const uint64_t mask_f = (uint64_t{1} << sh) - 1u;
        const uint64_t u0 = static_cast<uint64_t>(static_cast<uint32_t>(_mm_cvtsi128_si32(p02))) |
                            (static_cast<uint64_t>(static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_srli_epi64(p02, 32)))) << 32u);
        const __m128i p02_hi = _mm_unpackhi_epi64(p02, p02);
        const uint64_t u2 = static_cast<uint64_t>(static_cast<uint32_t>(_mm_cvtsi128_si32(p02_hi))) |
                            (static_cast<uint64_t>(static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_srli_epi64(p02_hi, 32)))) << 32u);
        const uint64_t u1 = static_cast<uint64_t>(static_cast<uint32_t>(_mm_cvtsi128_si32(p13))) |
                            (static_cast<uint64_t>(static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_srli_epi64(p13, 32)))) << 32u);
        const __m128i p13_hi = _mm_unpackhi_epi64(p13, p13);
        const uint64_t u3 = static_cast<uint64_t>(static_cast<uint32_t>(_mm_cvtsi128_si32(p13_hi))) |
                            (static_cast<uint64_t>(static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_srli_epi64(p13_hi, 32)))) << 32u);

        const uint64_t f0 = u0 & mask_f;
        const uint64_t f1 = u1 & mask_f;
        const uint64_t f2 = u2 & mask_f;
        const uint64_t f3 = u3 & mask_f;

        if (((f0 - guard_lo) <= 32768u) || ((f1 - guard_lo) <= 32768u) ||
            ((f2 - guard_lo) <= 32768u) || ((f3 - guard_lo) <= 32768u)) {
            for (size_t k = 0u; k < 4u; ++k) {
                out_llrs_q8[i + k] = qrn_scale_one_scalar(matched_q12[i + k], winsor_a, variance_q24);
            }
            continue;
        }

        const int32_t q0 = static_cast<int32_t>((u0 >> sh) + (f0 > half ? 1u : 0u));
        const int32_t q1 = static_cast<int32_t>((u1 >> sh) + (f1 > half ? 1u : 0u));
        const int32_t q2 = static_cast<int32_t>((u2 >> sh) + (f2 > half ? 1u : 0u));
        const int32_t q3 = static_cast<int32_t>((u3 >> sh) + (f3 > half ? 1u : 0u));
        const __m128i q32 = _mm_setr_epi32(q0, q1, q2, q3);
        const __m128i q16 = _mm_min_epi16(_mm_packs_epi32(q32, q32), v4096);
        const __m128i res = _mm_sign_epi16(q16, y16);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(out_llrs_q8 + i), res);
    }
    for (; i < tones; ++i) {
        out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
    }
}

static void wava_k9_step_256_ssse3(
    const int32_t *prev_metric, const uint8_t *prev_origin, const int32_t *bm4,
    int32_t *next_metric, uint8_t *next_origin, uint8_t *pred_state_out) noexcept {
    const __m128i bm_vec = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bm4));
    const __m128i bm_rev = _mm_shuffle_epi32(bm_vec, 0x1B); // [bm3, bm2, bm1, bm0]
    const __m128i byte_expand = _mm_setr_epi8(
        0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3);
    const __m128i byte_ofs = _mm_setr_epi8(
        0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3);
    const __m128i c128 = _mm_set1_epi32(128);

    #pragma GCC unroll 1
    for (uint32_t h = 0u; h < 128u; h += 4u) {
        uint32_t br_u32 = 0u;
        memcpy(&br_u32, kWavaK9Br0 + h, sizeof(br_u32));
        const __m128i br_b = _mm_cvtsi32_si128(static_cast<int32_t>(br_u32));
        const __m128i shuf_idx = _mm_add_epi8(_mm_slli_epi16(_mm_shuffle_epi8(br_b, byte_expand), 2), byte_ofs);
        const __m128i c_even = _mm_shuffle_epi8(bm_vec, shuf_idx);
        const __m128i c_comp = _mm_shuffle_epi8(bm_rev, shuf_idx);

        const __m128i m0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(prev_metric + h));
        const __m128i m1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(prev_metric + h + 128u));

        uint32_t o0_raw = 0u, o1_raw = 0u;
        memcpy(&o0_raw, prev_origin + h, 4u);
        memcpy(&o1_raw, prev_origin + h + 128u, 4u);
        const __m128i z = _mm_setzero_si128();
        const __m128i o0_16 = _mm_unpacklo_epi8(_mm_cvtsi32_si128(static_cast<int32_t>(o0_raw)), z);
        const __m128i o1_16 = _mm_unpacklo_epi8(_mm_cvtsi32_si128(static_cast<int32_t>(o1_raw)), z);
        const __m128i o0 = _mm_unpacklo_epi16(o0_16, z);
        const __m128i o1 = _mm_unpacklo_epi16(o1_16, z);
        const __m128i p0 = _mm_setr_epi32(
            static_cast<int32_t>(h), static_cast<int32_t>(h + 1u),
            static_cast<int32_t>(h + 2u), static_cast<int32_t>(h + 3u));
        const __m128i p1 = _mm_add_epi32(p0, c128);

        const __m128i e0 = _mm_add_epi32(m0, c_even);
        const __m128i e1 = _mm_add_epi32(m1, c_comp);
        const __m128i pick1_e = _mm_cmpgt_epi32(e0, e1);
        const __m128i best_e = blend_sse2(e0, e1, pick1_e);
        const __m128i orig_e = blend_sse2(o0, o1, pick1_e);
        const __m128i pred_e = blend_sse2(p0, p1, pick1_e);

        const __m128i d0 = _mm_add_epi32(m0, c_comp);
        const __m128i d1 = _mm_add_epi32(m1, c_even);
        const __m128i pick1_o = _mm_cmpgt_epi32(d0, d1);
        const __m128i best_o = blend_sse2(d0, d1, pick1_o);
        const __m128i orig_o = blend_sse2(o0, o1, pick1_o);
        const __m128i pred_o = blend_sse2(p0, p1, pick1_o);

        const __m128i m_lo = _mm_unpacklo_epi32(best_e, best_o);
        const __m128i m_hi = _mm_unpackhi_epi32(best_e, best_o);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(next_metric + 2u * h), m_lo);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(next_metric + 2u * h + 4u), m_hi);

        const __m128i o_lo = _mm_unpacklo_epi32(orig_e, orig_o);
        const __m128i o_hi = _mm_unpackhi_epi32(orig_e, orig_o);
        const __m128i o_16 = _mm_packs_epi32(o_lo, o_hi);
        const __m128i o_8 = _mm_packus_epi16(o_16, o_16);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(next_origin + 2u * h), o_8);

        const __m128i p_lo = _mm_unpacklo_epi32(pred_e, pred_o);
        const __m128i p_hi = _mm_unpackhi_epi32(pred_e, pred_o);
        const __m128i p_16 = _mm_packs_epi32(p_lo, p_hi);
        const __m128i p_8 = _mm_packus_epi16(p_16, p_16);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(pred_state_out + 2u * h), p_8);
    }


}

static void wava_k9_pass_64_ssse3(
    int32_t *m_buf0, int32_t *m_buf1, uint8_t *o_buf0, uint8_t *o_buf1,
    const int32_t (*bm4_64)[4], uint8_t (*pred_64)[256]) noexcept {
    int32_t *cm = m_buf0;
    int32_t *nm = m_buf1;
    uint8_t *co = o_buf0;
    uint8_t *no = o_buf1;
    for (uint32_t t = 0u; t < 64u; ++t) {
        wava_k9_step_256_ssse3(cm, co, bm4_64[t], nm, no, pred_64[t]);
        int32_t *tm = cm; cm = nm; nm = tm;
        uint8_t *to = co; co = no; no = to;
    }
}

static void qc_ldpc_row_minsum_ssse3(
    int16_t * const *var_ptrs, int8_t * const *msg_ptrs, uint32_t deg, uint32_t Z) noexcept {
    const __m128i c127 = _mm_set1_epi16(127);
    const __m128i c7 = _mm_set1_epi16(7);
    const __m128i z = _mm_setzero_si128();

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
    for (; t + 8u <= Z; t += 8u) {
        const __m128i old0 = _mm_srai_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(m0 + t)), z), 8);
        const __m128i old1 = _mm_srai_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(m1 + t)), z), 8);
        const __m128i old2 = _mm_srai_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(m2 + t)), z), 8);
        const __m128i old3 = _mm_srai_epi16(_mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(m3 + t)), z), 8);

        // Wait: _mm_unpacklo_epi8(x, z) puts x in low byte and 0 in high byte -> shift left 8 first!
        // Use _mm_unpacklo_epi8(x, x) then _mm_srai_epi16(..., 8) so sign bit is at bit 15!
        (void)old0; (void)old1; (void)old2; (void)old3;
        const __m128i b0 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m0 + t));
        const __m128i b1 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m1 + t));
        const __m128i b2 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m2 + t));
        const __m128i b3 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m3 + t));

        const __m128i u0 = _mm_sub_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(v0 + t)),
                                         _mm_srai_epi16(_mm_unpacklo_epi8(b0, b0), 8));
        const __m128i u1 = _mm_sub_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(lane_word_1 + t)),
                                         _mm_srai_epi16(_mm_unpacklo_epi8(b1, b1), 8));
        const __m128i u2 = _mm_sub_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(lane_word_2 + t)),
                                         _mm_srai_epi16(_mm_unpacklo_epi8(b2, b2), 8));
        const __m128i u3 = _mm_sub_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(v3 + t)),
                                         _mm_srai_epi16(_mm_unpacklo_epi8(b3, b3), 8));

        const __m128i a0 = _mm_min_epi16(_mm_abs_epi16(u0), c127);
        const __m128i a1 = _mm_min_epi16(_mm_abs_epi16(u1), c127);
        const __m128i a2 = _mm_min_epi16(_mm_abs_epi16(u2), c127);
        const __m128i a3 = _mm_min_epi16(_mm_abs_epi16(u3), c127);

        __m128i min1 = _mm_min_epi16(a0, a1);
        __m128i min2 = _mm_max_epi16(a0, a1);
        min2 = _mm_min_epi16(min2, _mm_max_epi16(min1, a2));
        min1 = _mm_min_epi16(min1, a2);
        min2 = _mm_min_epi16(min2, _mm_max_epi16(min1, a3));
        min1 = _mm_min_epi16(min1, a3);

        __m128i sx = _mm_xor_si128(_mm_xor_si128(_mm_srai_epi16(u0, 15), _mm_srai_epi16(u1, 15)),
                                   _mm_xor_si128(_mm_srai_epi16(u2, 15), _mm_srai_epi16(u3, 15)));

        __m128i u4 = z;
        __m128i a4 = c127;
        if (deg == 5u) {
            const __m128i b4 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m4 + t));
            u4 = _mm_sub_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(v4 + t)),
                               _mm_srai_epi16(_mm_unpacklo_epi8(b4, b4), 8));
            a4 = _mm_min_epi16(_mm_abs_epi16(u4), c127);
            min2 = _mm_min_epi16(min2, _mm_max_epi16(min1, a4));
            min1 = _mm_min_epi16(min1, a4);
            sx = _mm_xor_si128(sx, _mm_srai_epi16(u4, 15));
        }

        auto emit_edge = [&](int16_t *vp, int8_t *mp, __m128i ue, __m128i ae) noexcept {
            const __m128i mo = blend_sse2(min1, min2, _mm_cmpeq_epi16(ae, min1));
            const __m128i sc = _mm_srli_epi16(_mm_mullo_epi16(mo, c7), 3);
            const __m128i neg_mask = _mm_xor_si128(sx, _mm_srai_epi16(ue, 15));
            const __m128i nm = _mm_sub_epi16(_mm_xor_si128(sc, neg_mask), neg_mask);
            _mm_storel_epi64(reinterpret_cast<__m128i *>(mp), _mm_packs_epi16(nm, nm));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(vp), _mm_add_epi16(ue, nm));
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

static int64_t dot_codeword_llr_q8_ssse3(
    const uint8_t *codeword_msb, const int32_t *llr_sums_q8, size_t bit_count) noexcept {
    const size_t full_bytes = bit_count >> 3u;
    const __m128i m_hi4 = _mm_setr_epi32(0x80, 0x40, 0x20, 0x10);
    const __m128i m_lo4 = _mm_setr_epi32(0x08, 0x04, 0x02, 0x01);
    __m128i acc64 = _mm_setzero_si128();

    size_t bi = 0u;
    #pragma GCC unroll 1
    for (; bi < full_bytes; ++bi) {
        const __m128i bv = _mm_set1_epi32(static_cast<int32_t>(codeword_msb[bi]));
        const __m128i l0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(llr_sums_q8 + (bi << 3u)));
        const __m128i l1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(llr_sums_q8 + (bi << 3u) + 4u));

        const __m128i s0 = _mm_cmpgt_epi32(_mm_and_si128(bv, m_hi4), _mm_setzero_si128());
        const __m128i s1 = _mm_cmpgt_epi32(_mm_and_si128(bv, m_lo4), _mm_setzero_si128());
        const __m128i n0 = _mm_sub_epi32(_mm_xor_si128(l0, s0), s0);
        const __m128i n1 = _mm_sub_epi32(_mm_xor_si128(l1, s1), s1);
        const __m128i sum32 = _mm_add_epi32(n0, n1);
        const __m128i sgn = _mm_srai_epi32(sum32, 31);
        acc64 = _mm_add_epi64(acc64, _mm_unpacklo_epi32(sum32, sgn));
        acc64 = _mm_add_epi64(acc64, _mm_unpackhi_epi32(sum32, sgn));
    }

    const __m128i sum1 = _mm_add_epi64(acc64, _mm_unpackhi_epi64(acc64, acc64));
    int64_t total = static_cast<int64_t>(_mm_cvtsi128_si64(sum1));
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        const uint32_t bit = (static_cast<uint32_t>(codeword_msb[i >> 3u]) >> (7u - static_cast<uint32_t>(i & 7u))) & 1u;
        const int32_t v = llr_sums_q8[i];
        total += (bit != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
    }
    return total;
}

} // namespace

extern const VaraKernelTable kVaraTableSsse3 = {
    &qrn_scale_tones_ssse3,
    &wava_k9_pass_64_ssse3,
    &qc_ldpc_row_minsum_ssse3,
    &dot_codeword_llr_q8_ssse3,
};

} // namespace bobcat::vara_hf
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_vara_kernels_ssse3 = int; }
