/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable TU (avx2) for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "tpc/x86_common.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx2"))), apply_to=function)
#endif

namespace bobcat::tpc {
namespace {

struct BackendAvx2 {
    static inline void fill_i16(int16_t *dst, uint32_t n, int16_t val) noexcept {
        const __m256i v = _mm256_set1_epi16(val);
        for (uint32_t i = 0u; i < n; i += 16u) {
            _mm256_store_si256(reinterpret_cast<__m256i *>(dst + i), v);
        }
    }

    static BOBCAT_TPC_NOINLINE void as_solve16(bool is_256, const uint8_t in_c[16], uint8_t out_zt[16]) noexcept {
        const __m256i vc = _mm256_broadcastsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i *>(in_c)));
        const __m256i m0f = _mm256_set1_epi8(0x0F);
        const __m256i lo_idx = _mm256_and_si256(vc, m0f);
        const __m256i hi_idx = _mm256_and_si256(_mm256_srli_epi16(vc, 4), m0f);
        const __m256i lut_lo = _mm256_broadcastsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i *>(is_256 ? kAsLo256 : kAsLo128)));
        const __m256i lut_hi = _mm256_broadcastsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i *>(is_256 ? kAsHi256 : kAsHi128)));
        const __m256i res = _mm256_xor_si256(_mm256_shuffle_epi8(lut_lo, lo_idx), _mm256_shuffle_epi8(lut_hi, hi_idx));
        _mm_store_si128(reinterpret_cast<__m128i *>(out_zt), _mm256_castsi256_si128(res));
    }

    static BOBCAT_TPC_NOINLINE void rescan_min4_u32(
        uint32_t n_dim, const int16_t *abs_l,
        uint32_t &sel0, uint32_t &sel1, uint32_t &sel2, uint32_t &sel3) noexcept {
        const __m256i inf = _mm256_set1_epi32(-1);
        __m256i m0 = inf, m1 = inf, m2 = inf, m3 = inf;
        __m256i idx_v = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
        const __m256i step8 = _mm256_set1_epi32(8);
        for (uint32_t j = 0u; j < n_dim; j += 8u) {
            const __m128i a16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(abs_l + j));
            __m256i v = _mm256_or_si256(_mm256_slli_epi32(_mm256_cvtepu16_epi32(a16), 8), idx_v);
            __m256i t = _mm256_min_epu32(v, m0); v = _mm256_max_epu32(v, m0); m0 = t;
            t = _mm256_min_epu32(v, m1); v = _mm256_max_epu32(v, m1); m1 = t;
            t = _mm256_min_epu32(v, m2); v = _mm256_max_epu32(v, m2); m2 = t;
            m3 = _mm256_min_epu32(v, m3);
            idx_v = _mm256_add_epi32(idx_v, step8);
        }
        alignas(32) uint32_t buf0[8], buf1[8], buf2[8], buf3[8];
        _mm256_store_si256(reinterpret_cast<__m256i *>(buf0), m0);
        _mm256_store_si256(reinterpret_cast<__m256i *>(buf1), m1);
        _mm256_store_si256(reinterpret_cast<__m256i *>(buf2), m2);
        _mm256_store_si256(reinterpret_cast<__m256i *>(buf3), m3);
        uint32_t s0 = 0xFFFFFFFFu, s1 = 0xFFFFFFFFu, s2 = 0xFFFFFFFFu, s3 = 0xFFFFFFFFu;
        auto ins = [&](uint32_t v) noexcept {
            if (v < s3) {
                const uint32_t l2 = (v < s2) ? v : s2; s3 = (v < s2) ? s2 : v;
                const uint32_t l1 = (l2 < s1) ? l2 : s1; s2 = (l2 < s1) ? s1 : l2;
                const uint32_t l0 = (l1 < s0) ? l1 : s0; s1 = (l1 < s0) ? s0 : l1;
                s0 = l0;
            }
        };
        for (int i = 0; i < 8; ++i) { ins(buf0[i]); ins(buf1[i]); ins(buf2[i]); ins(buf3[i]); }
        sel0 = s0; sel1 = s1; sel2 = s2; sel3 = s3;
    }

    static BOBCAT_TPC_NOINLINE void prep_row_pass1(
        uint32_t n_dim,
        const int16_t *w_ch,
        const int16_t *w_ext_in,
        TpcRowScratch *sc,
        int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
        const __m256i vmax = _mm256_set1_epi16(1022);
        const __m256i vmin = _mm256_set1_epi16(-1022);
        const __m256i vcap = _mm256_set1_epi16(126);
        const __m256i step16 = _mm256_set1_epi16(16);
        __m256i idx_v = _mm256_set_epi16(15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0);
        __m256i m0 = _mm256_set1_epi16(32767);
        __m256i m1 = m0, m2 = m0, m3 = m0;

        for (uint32_t j = 0u; j < n_dim; j += 16u) {
            const __m256i ch = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(w_ch + j));
            const __m256i ex = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(w_ext_in + j));
            const __m256i lin = _mm256_max_epi16(vmin, _mm256_min_epi16(vmax, _mm256_add_epi16(ch, ex)));
            const __m256i ab = _mm256_abs_epi16(lin);
            _mm256_store_si256(reinterpret_cast<__m256i *>(sc->l_in + j), lin);
            _mm256_store_si256(reinterpret_cast<__m256i *>(sc->abs_l + j), ab);
            sc->hard_row[(j >> 3u) + 0u] = x86_detail::pack_sign_msb8_m128i(_mm256_castsi256_si128(lin));
            sc->hard_row[(j >> 3u) + 1u] = x86_detail::pack_sign_msb8_m128i(_mm256_extracti128_si256(lin, 1));

            __m256i v = _mm256_or_si256(_mm256_slli_epi16(_mm256_min_epi16(ab, vcap), 8), idx_v);
            __m256i t = _mm256_min_epi16(v, m0); v = _mm256_max_epi16(v, m0); m0 = t;
            t = _mm256_min_epi16(v, m1); v = _mm256_max_epi16(v, m1); m1 = t;
            t = _mm256_min_epi16(v, m2); v = _mm256_max_epi16(v, m2); m2 = t;
            m3 = _mm256_min_epi16(v, m3);
            idx_v = _mm256_add_epi16(idx_v, step16);
        }
        __m128i a0 = _mm256_castsi256_si128(m0);
        __m128i a1 = _mm256_castsi256_si128(m1);
        __m128i a2 = _mm256_castsi256_si128(m2);
        __m128i a3 = _mm256_castsi256_si128(m3);
        x86_detail::merge_sorted_min4_m128i(
            a0, a1, a2, a3,
            _mm256_extracti128_si256(m0, 1),
            _mm256_extracti128_si256(m1, 1),
            _mm256_extracti128_si256(m2, 1),
            _mm256_extracti128_si256(m3, 1));
        x86_detail::finish_sorted_min4_m128i(a0, a1, a2, a3, k0, k1, k2, k3);
    }

    static BOBCAT_TPC_NOINLINE void finish_row_pass3(
        uint32_t n_dim,
        int16_t m_win,
        int16_t fallback_delta,
        int16_t alpha_q3,
        const uint8_t *hard_row,
        const TpcRowScratch *sc,
        int16_t *w_ext_out) noexcept {
        const __m256i vinf = _mm256_set1_epi16(32767);
        const __m256i vmwin = _mm256_set1_epi16(m_win);
        const __m256i vfb = _mm256_set1_epi16(fallback_delta);
        const __m256i vdmax = _mm256_set1_epi16(1022);
        const __m256i valpha = _mm256_set1_epi16(alpha_q3);
        const __m256i vfour = _mm256_set1_epi16(4);
        const __m256i vemax = _mm256_set1_epi16(511);
        const __m256i vemin = _mm256_set1_epi16(-511);

        for (uint32_t j = 0u; j < n_dim; j += 16u) {
            const __m256i opp = _mm256_load_si256(reinterpret_cast<const __m256i *>(sc->best_in_f + j));
            const __m256i is_inf = _mm256_cmpeq_epi16(opp, vinf);
            const __m256i d_cand = _mm256_min_epi16(_mm256_sub_epi16(opp, vmwin), vdmax);
            const __m256i delta = _mm256_blendv_epi8(d_cand, vfb, is_inf);
            const __m128i sm0 = x86_detail::unpack_sign_msb8_m128i(hard_row[(j >> 3u) + 0u]);
            const __m128i sm1 = x86_detail::unpack_sign_msb8_m128i(hard_row[(j >> 3u) + 1u]);
            const __m256i sm = _mm256_inserti128_si256(_mm256_castsi128_si256(sm0), sm1, 1);
            const __m256i soft = _mm256_sub_epi16(_mm256_xor_si256(delta, sm), sm);
            const __m256i lin = _mm256_andnot_si256(is_inf, _mm256_load_si256(reinterpret_cast<const __m256i *>(sc->l_in + j)));
            const __m256i prod = _mm256_mullo_epi16(_mm256_sub_epi16(soft, lin), valpha);
            const __m256i scaled = _mm256_srai_epi16(_mm256_add_epi16(prod, vfour), 3);
            _mm256_storeu_si256(
                reinterpret_cast<__m256i *>(w_ext_out + j),
                _mm256_max_epi16(vemin, _mm256_min_epi16(vemax, scaled)));
        }
    }
};

static void encode_rows_avx2(
    uint32_t n_dim, const uint8_t *in_rows, uint32_t num_rows, uint8_t *out_rows) noexcept {
    const size_t stride = n_dim >> 3u;
    const __m128i m0f = _mm_set1_epi8(0x0F);
    const __m128i par_lut = _mm_load_si128(reinterpret_cast<const __m128i *>(kNibbleParity));
    if (n_dim == 128u) {
        for (uint32_t r = 0u; r < num_rows; ++r) {
            uint8_t *dst = out_rows + r * stride;
            encode_one_row_128(in_rows + r * stride, dst);
            const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst));
            const __m128i p = _mm_xor_si128(
                _mm_shuffle_epi8(par_lut, _mm_and_si128(v, m0f)),
                _mm_shuffle_epi8(par_lut, _mm_and_si128(_mm_srli_epi16(v, 4), m0f)));
            const __m128i p2 = _mm_xor_si128(p, _mm_srli_si128(p, 8));
            const __m128i p3 = _mm_xor_si128(p2, _mm_srli_si128(p2, 4));
            const __m128i p4 = _mm_xor_si128(p3, _mm_srli_si128(p3, 2));
            const __m128i p5 = _mm_xor_si128(p4, _mm_srli_si128(p4, 1));
            dst[15] |= static_cast<uint8_t>(_mm_cvtsi128_si32(p5) & 1);
        }
    } else {
        for (uint32_t r = 0u; r < num_rows; ++r) {
            uint8_t *dst = out_rows + r * stride;
            encode_one_row_256(in_rows + r * stride, dst);
            const __m128i v0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst));
            const __m128i lane_word_1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 16u));
            const __m128i v = _mm_xor_si128(v0, lane_word_1);
            const __m128i p = _mm_xor_si128(
                _mm_shuffle_epi8(par_lut, _mm_and_si128(v, m0f)),
                _mm_shuffle_epi8(par_lut, _mm_and_si128(_mm_srli_epi16(v, 4), m0f)));
            const __m128i p2 = _mm_xor_si128(p, _mm_srli_si128(p, 8));
            const __m128i p3 = _mm_xor_si128(p2, _mm_srli_si128(p2, 4));
            const __m128i p4 = _mm_xor_si128(p3, _mm_srli_si128(p3, 2));
            const __m128i p5 = _mm_xor_si128(p4, _mm_srli_si128(p4, 1));
            dst[31] |= static_cast<uint8_t>(_mm_cvtsi128_si32(p5) & 1);
        }
    }
}

static void transpose_bits_avx2(uint32_t n_dim, const uint8_t *src, uint8_t *dst) noexcept {
    const size_t stride = n_dim >> 3u;
    for (uint32_t rb = 0u; rb < stride; ++rb) {
        for (uint32_t cb = 0u; cb < stride; ++cb) {
            x86_detail::sse2_transpose_8x8_msb(
                src + (rb * 8u) * stride + cb, stride,
                dst + (cb * 8u) * stride + rb, stride);
        }
    }
}

static BOBCAT_TPC_FORCEINLINE void avx2_transpose_8x16_to_16x8_i16(
    const int16_t *src, size_t src_stride,
    int16_t *dst, size_t dst_stride) noexcept {
    const __m256i r0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 0u * src_stride));
    const __m256i r1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 1u * src_stride));
    const __m256i r2 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 2u * src_stride));
    const __m256i r3 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 3u * src_stride));
    const __m256i r4 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 4u * src_stride));
    const __m256i r5 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 5u * src_stride));
    const __m256i r6 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 6u * src_stride));
    const __m256i r7 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 7u * src_stride));

    const __m256i a0 = _mm256_unpacklo_epi16(r0, r1);
    const __m256i a1 = _mm256_unpackhi_epi16(r0, r1);
    const __m256i a2 = _mm256_unpacklo_epi16(r2, r3);
    const __m256i a3 = _mm256_unpackhi_epi16(r2, r3);
    const __m256i a4 = _mm256_unpacklo_epi16(r4, r5);
    const __m256i a5 = _mm256_unpackhi_epi16(r4, r5);
    const __m256i a6 = _mm256_unpacklo_epi16(r6, r7);
    const __m256i a7 = _mm256_unpackhi_epi16(r6, r7);

    const __m256i b0 = _mm256_unpacklo_epi32(a0, a2);
    const __m256i b1 = _mm256_unpackhi_epi32(a0, a2);
    const __m256i b2 = _mm256_unpacklo_epi32(a1, a3);
    const __m256i b3 = _mm256_unpackhi_epi32(a1, a3);
    const __m256i b4 = _mm256_unpacklo_epi32(a4, a6);
    const __m256i b5 = _mm256_unpackhi_epi32(a4, a6);
    const __m256i b6 = _mm256_unpacklo_epi32(a5, a7);
    const __m256i b7 = _mm256_unpackhi_epi32(a5, a7);

    const __m256i c0 = _mm256_unpacklo_epi64(b0, b4);
    const __m256i c1 = _mm256_unpackhi_epi64(b0, b4);
    const __m256i c2 = _mm256_unpacklo_epi64(b1, b5);
    const __m256i c3 = _mm256_unpackhi_epi64(b1, b5);
    const __m256i c4 = _mm256_unpacklo_epi64(b2, b6);
    const __m256i c5 = _mm256_unpackhi_epi64(b2, b6);
    const __m256i c6 = _mm256_unpacklo_epi64(b3, b7);
    const __m256i c7 = _mm256_unpackhi_epi64(b3, b7);

    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  0u * dst_stride), _mm256_castsi256_si128(c0));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  1u * dst_stride), _mm256_castsi256_si128(c1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  2u * dst_stride), _mm256_castsi256_si128(c2));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  3u * dst_stride), _mm256_castsi256_si128(c3));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  4u * dst_stride), _mm256_castsi256_si128(c4));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  5u * dst_stride), _mm256_castsi256_si128(c5));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  6u * dst_stride), _mm256_castsi256_si128(c6));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  7u * dst_stride), _mm256_castsi256_si128(c7));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  8u * dst_stride), _mm256_extracti128_si256(c0, 1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst +  9u * dst_stride), _mm256_extracti128_si256(c1, 1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 10u * dst_stride), _mm256_extracti128_si256(c2, 1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 11u * dst_stride), _mm256_extracti128_si256(c3, 1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 12u * dst_stride), _mm256_extracti128_si256(c4, 1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 13u * dst_stride), _mm256_extracti128_si256(c5, 1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 14u * dst_stride), _mm256_extracti128_si256(c6, 1));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 15u * dst_stride), _mm256_extracti128_si256(c7, 1));
}

static void transpose_i16_avx2(uint32_t n_dim, const int16_t *src, int16_t *dst) noexcept {
    for (uint32_t r0 = 0u; r0 < n_dim; r0 += 8u) {
        for (uint32_t c0 = 0u; c0 < n_dim; c0 += 16u) {
            avx2_transpose_8x16_to_16x8_i16(
                src + r0 * n_dim + c0, n_dim,
                dst + c0 * n_dim + r0, n_dim);
        }
    }
}

static void chase_pyndiah_half_iter_avx2(
    uint32_t n_dim,
    uint32_t chase_bits,
    int16_t alpha_q3,
    int16_t beta_q5,
    const int16_t *w_ch,
    const int16_t *w_ext_in,
    int16_t *w_ext_out,
    uint8_t *out_hard_bits,
    TpcRowScratch *sc) noexcept {
    const size_t row_bytes = n_dim >> 3u;
    for (uint32_t r = 0u; r < n_dim; ++r) {
        run_row_chase_pyndiah<BackendAvx2>(
            n_dim, chase_bits, alpha_q3, beta_q5,
            w_ch + static_cast<size_t>(r) * n_dim,
            w_ext_in + static_cast<size_t>(r) * n_dim,
            w_ext_out + static_cast<size_t>(r) * n_dim,
            out_hard_bits + static_cast<size_t>(r) * row_bytes,
            sc);
    }
}

static BOBCAT_TPC_NOINLINE void avx2_rank_excess3_pass(
    size_t total_bytes,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    uint16_t sub0,
    uint16_t sub1,
    uint16_t sub2,
    int64_t *o0,
    int64_t *o1,
    int64_t *o2) noexcept {
    const __m256i zero = _mm256_setzero_si256();
    const __m256i vmin = _mm256_set1_epi16(-32767);
    const __m256i bias = _mm256_set1_epi16(static_cast<int16_t>(0x8000u));
    const __m256i mask16 = _mm256_set1_epi32(0x0000FFFF);
    const __m256i bsel = _mm256_set_epi16(
        0x0100, 0x0200, 0x0400, 0x0800, 0x1000, 0x2000, 0x4000, static_cast<int16_t>(0x8000u),
        0x0001, 0x0002, 0x0004, 0x0008, 0x0010, 0x0020, 0x0040, 0x0080);
    const __m256i th0 = _mm256_set1_epi16(static_cast<int16_t>(sub0));
    const __m256i th1 = _mm256_set1_epi16(static_cast<int16_t>(sub1));
    const __m256i th2 = _mm256_set1_epi16(static_cast<int16_t>(sub2));
    __m256i acc0 = zero;
    __m256i acc1 = zero;
    __m256i acc2 = zero;
    for (size_t bi = 0u; bi < total_bytes; bi += 2u) {
        const uint16_t w16 = static_cast<uint16_t>(lead_cw_msb[bi]) |
                             static_cast<uint16_t>(static_cast<uint16_t>(lead_cw_msb[bi + 1u]) << 8u);
        const __m256i vb = _mm256_set1_epi16(static_cast<int16_t>(w16));
        const __m256i mneg = _mm256_cmpeq_epi16(_mm256_and_si256(vb, bsel), zero);
        const __m256i raw = _mm256_max_epi16(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(llr_q8 + (bi << 3u))), vmin);
        const __m256i d = _mm256_sub_epi16(_mm256_xor_si256(raw, mneg), mneg);
        const __m256i u = _mm256_xor_si256(d, bias);

        const __m256i e0 = _mm256_subs_epu16(u, th0);
        acc0 = _mm256_add_epi32(acc0, _mm256_add_epi32(_mm256_and_si256(e0, mask16), _mm256_srli_epi32(e0, 16)));
        const __m256i e1 = _mm256_subs_epu16(u, th1);
        acc1 = _mm256_add_epi32(acc1, _mm256_add_epi32(_mm256_and_si256(e1, mask16), _mm256_srli_epi32(e1, 16)));
        const __m256i e2 = _mm256_subs_epu16(u, th2);
        acc2 = _mm256_add_epi32(acc2, _mm256_add_epi32(_mm256_and_si256(e2, mask16), _mm256_srli_epi32(e2, 16)));
    }
    uint32_t r0[8], r1[8], r2[8];
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(r0), acc0);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(r1), acc1);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(r2), acc2);
    int64_t s0 = 0, s1 = 0, s2 = 0;
    for (uint32_t k = 0u; k < 8u; ++k) {
        s0 += r0[k];
        s1 += r1[k];
        s2 += r2[k];
    }
    *o0 = s0;
    *o1 = s1;
    *o2 = s2;
}

} // namespace

void tpc_rank_excess6_avx2(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept {
    const size_t total_bytes = (static_cast<size_t>(n_dim) * n_dim) >> 3u;
    avx2_rank_excess3_pass(
        total_bytes, llr_q8, lead_cw_msb,
        static_cast<uint16_t>(32768 - thresh_q8[0]),
        static_cast<uint16_t>(32768 - thresh_q8[1]),
        static_cast<uint16_t>(32768 - thresh_q8[2]),
        &out_sm_q8[0], &out_sm_q8[1], &out_sm_q8[2]);
    avx2_rank_excess3_pass(
        total_bytes, llr_q8, lead_cw_msb,
        static_cast<uint16_t>(32768 - thresh_q8[3]),
        static_cast<uint16_t>(32768 - thresh_q8[4]),
        static_cast<uint16_t>(32768 - thresh_q8[5]),
        &out_sm_q8[3], &out_sm_q8[4], &out_sm_q8[5]);
}

extern const TpcKernelTable kTpcTableAvx2 = {
    &encode_rows_avx2,
    &transpose_bits_avx2,
    &transpose_i16_avx2,
    &chase_pyndiah_half_iter_avx2,
};

} // namespace bobcat::tpc

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_tpc_kernels_avx2 = int; }
