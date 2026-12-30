/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable TU (ssse3) for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "tpc/x86_common.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif

namespace bobcat::tpc {
namespace {

struct BackendSsse3 {
    static inline void fill_i16(int16_t *dst, uint32_t n, int16_t val) noexcept {
        const __m128i v = _mm_set1_epi16(val);
        for (uint32_t i = 0u; i < n; i += 8u) {
            _mm_store_si128(reinterpret_cast<__m128i *>(dst + i), v);
        }
    }

    static BOBCAT_TPC_NOINLINE void as_solve16(bool is_256, const uint8_t in_c[16], uint8_t out_zt[16]) noexcept {
        const __m128i vc = _mm_load_si128(reinterpret_cast<const __m128i *>(in_c));
        const __m128i m0f = _mm_set1_epi8(0x0F);
        const __m128i lo_idx = _mm_and_si128(vc, m0f);
        const __m128i hi_idx = _mm_and_si128(_mm_srli_epi16(vc, 4), m0f);
        const __m128i lut_lo = _mm_load_si128(reinterpret_cast<const __m128i *>(is_256 ? kAsLo256 : kAsLo128));
        const __m128i lut_hi = _mm_load_si128(reinterpret_cast<const __m128i *>(is_256 ? kAsHi256 : kAsHi128));
        const __m128i res = _mm_xor_si128(_mm_shuffle_epi8(lut_lo, lo_idx), _mm_shuffle_epi8(lut_hi, hi_idx));
        _mm_store_si128(reinterpret_cast<__m128i *>(out_zt), res);
    }

    static BOBCAT_TPC_NOINLINE void prep_row_pass1(
        uint32_t n_dim,
        const int16_t *w_ch,
        const int16_t *w_ext_in,
        TpcRowScratch *sc,
        int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
        const __m128i vmax = _mm_set1_epi16(1022);
        const __m128i vmin = _mm_set1_epi16(-1022);
        const __m128i vcap = _mm_set1_epi16(126);
        const __m128i step8 = _mm_set1_epi16(8);
        __m128i idx_v = _mm_set_epi16(7, 6, 5, 4, 3, 2, 1, 0);
        __m128i m0 = _mm_set1_epi16(32767);
        __m128i m1 = m0, m2 = m0, m3 = m0;

        for (uint32_t j = 0u; j < n_dim; j += 8u) {
            const __m128i ch = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w_ch + j));
            const __m128i ex = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w_ext_in + j));
            const __m128i lin = _mm_max_epi16(vmin, _mm_min_epi16(vmax, _mm_add_epi16(ch, ex)));
            const __m128i ab = _mm_abs_epi16(lin);
            _mm_store_si128(reinterpret_cast<__m128i *>(sc->l_in + j), lin);
            _mm_store_si128(reinterpret_cast<__m128i *>(sc->abs_l + j), ab);
            sc->hard_row[j >> 3u] = x86_detail::pack_sign_msb8_m128i(lin);

            __m128i v = _mm_or_si128(_mm_slli_epi16(_mm_min_epi16(ab, vcap), 8), idx_v);
            __m128i t = _mm_min_epi16(v, m0); v = _mm_max_epi16(v, m0); m0 = t;
            t = _mm_min_epi16(v, m1); v = _mm_max_epi16(v, m1); m1 = t;
            t = _mm_min_epi16(v, m2); v = _mm_max_epi16(v, m2); m2 = t;
            m3 = _mm_min_epi16(v, m3);
            idx_v = _mm_add_epi16(idx_v, step8);
        }
        x86_detail::finish_sorted_min4_m128i(m0, m1, m2, m3, k0, k1, k2, k3);
    }

    static BOBCAT_TPC_NOINLINE void finish_row_pass3(
        uint32_t n_dim,
        int16_t m_win,
        int16_t fallback_delta,
        int16_t alpha_q3,
        const uint8_t *hard_row,
        const TpcRowScratch *sc,
        int16_t *w_ext_out) noexcept {
        const __m128i vinf = _mm_set1_epi16(32767);
        const __m128i vmwin = _mm_set1_epi16(m_win);
        const __m128i vfb = _mm_set1_epi16(fallback_delta);
        const __m128i vdmax = _mm_set1_epi16(1022);
        const __m128i valpha = _mm_set1_epi16(alpha_q3);
        const __m128i vfour = _mm_set1_epi16(4);
        const __m128i vemax = _mm_set1_epi16(511);
        const __m128i vemin = _mm_set1_epi16(-511);

        for (uint32_t j = 0u; j < n_dim; j += 8u) {
            const __m128i opp = _mm_load_si128(reinterpret_cast<const __m128i *>(sc->best_in_f + j));
            const __m128i is_inf = _mm_cmpeq_epi16(opp, vinf);
            const __m128i d_cand = _mm_min_epi16(_mm_sub_epi16(opp, vmwin), vdmax);
            const __m128i delta = _mm_or_si128(_mm_and_si128(is_inf, vfb), _mm_andnot_si128(is_inf, d_cand));
            const __m128i sm = x86_detail::unpack_sign_msb8_m128i(hard_row[j >> 3u]);
            const __m128i soft = _mm_sub_epi16(_mm_xor_si128(delta, sm), sm);
            const __m128i lin = _mm_andnot_si128(is_inf, _mm_load_si128(reinterpret_cast<const __m128i *>(sc->l_in + j)));
            const __m128i prod = _mm_mullo_epi16(_mm_sub_epi16(soft, lin), valpha);
            const __m128i scaled = _mm_srai_epi16(_mm_add_epi16(prod, vfour), 3);
            _mm_storeu_si128(
                reinterpret_cast<__m128i *>(w_ext_out + j),
                _mm_max_epi16(vemin, _mm_min_epi16(vemax, scaled)));
        }
    }
};

static void encode_rows_ssse3(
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

static void transpose_bits_ssse3(uint32_t n_dim, const uint8_t *src, uint8_t *dst) noexcept {
    const size_t stride = n_dim >> 3u;
    for (uint32_t rb = 0u; rb < stride; ++rb) {
        for (uint32_t cb = 0u; cb < stride; ++cb) {
            x86_detail::sse2_transpose_8x8_msb(
                src + (rb * 8u) * stride + cb, stride,
                dst + (cb * 8u) * stride + rb, stride);
        }
    }
}

static void transpose_i16_ssse3(uint32_t n_dim, const int16_t *src, int16_t *dst) noexcept {
    for (uint32_t r0 = 0u; r0 < n_dim; r0 += 8u) {
        for (uint32_t c0 = 0u; c0 < n_dim; c0 += 8u) {
            x86_detail::sse2_transpose_8x8_i16(
                src + r0 * n_dim + c0, n_dim,
                dst + c0 * n_dim + r0, n_dim);
        }
    }
}

static void chase_pyndiah_half_iter_ssse3(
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
        run_row_chase_pyndiah<BackendSsse3>(
            n_dim, chase_bits, alpha_q3, beta_q5,
            w_ch + static_cast<size_t>(r) * n_dim,
            w_ext_in + static_cast<size_t>(r) * n_dim,
            w_ext_out + static_cast<size_t>(r) * n_dim,
            out_hard_bits + static_cast<size_t>(r) * row_bytes,
            sc);
    }
}

static BOBCAT_TPC_NOINLINE void ssse3_rank_excess3_pass(
    size_t total_bytes,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    uint16_t sub0,
    uint16_t sub1,
    uint16_t sub2,
    int64_t *o0,
    int64_t *o1,
    int64_t *o2) noexcept {
    const __m128i zero = _mm_setzero_si128();
    const __m128i vmin = _mm_set1_epi16(-32767);
    const __m128i bias = _mm_set1_epi16(static_cast<int16_t>(0x8000u));
    const __m128i mask16 = _mm_set1_epi32(0x0000FFFF);
    const __m128i bsel = _mm_set_epi16(0x0001, 0x0002, 0x0004, 0x0008, 0x0010, 0x0020, 0x0040, 0x0080);
    const __m128i th0 = _mm_set1_epi16(static_cast<int16_t>(sub0));
    const __m128i th1 = _mm_set1_epi16(static_cast<int16_t>(sub1));
    const __m128i th2 = _mm_set1_epi16(static_cast<int16_t>(sub2));
    __m128i acc0 = zero;
    __m128i acc1 = zero;
    __m128i acc2 = zero;
    for (size_t bi = 0u; bi < total_bytes; ++bi) {
        const __m128i vb = _mm_set1_epi16(static_cast<int16_t>(lead_cw_msb[bi]));
        const __m128i mneg = _mm_cmpeq_epi16(_mm_and_si128(vb, bsel), zero);
        const __m128i raw = _mm_max_epi16(
            _mm_loadu_si128(reinterpret_cast<const __m128i *>(llr_q8 + (bi << 3u))), vmin);
        const __m128i d = _mm_sub_epi16(_mm_xor_si128(raw, mneg), mneg);
        const __m128i u = _mm_xor_si128(d, bias);

        const __m128i e0 = _mm_subs_epu16(u, th0);
        acc0 = _mm_add_epi32(acc0, _mm_add_epi32(_mm_and_si128(e0, mask16), _mm_srli_epi32(e0, 16)));
        const __m128i e1 = _mm_subs_epu16(u, th1);
        acc1 = _mm_add_epi32(acc1, _mm_add_epi32(_mm_and_si128(e1, mask16), _mm_srli_epi32(e1, 16)));
        const __m128i e2 = _mm_subs_epu16(u, th2);
        acc2 = _mm_add_epi32(acc2, _mm_add_epi32(_mm_and_si128(e2, mask16), _mm_srli_epi32(e2, 16)));
    }
    uint32_t r0[4], r1[4], r2[4];
    _mm_storeu_si128(reinterpret_cast<__m128i *>(r0), acc0);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(r1), acc1);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(r2), acc2);
    *o0 = static_cast<int64_t>(r0[0]) + r0[1] + r0[2] + r0[3];
    *o1 = static_cast<int64_t>(r1[0]) + r1[1] + r1[2] + r1[3];
    *o2 = static_cast<int64_t>(r2[0]) + r2[1] + r2[2] + r2[3];
}

} // namespace

void tpc_rank_excess6_ssse3(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept {
    const size_t total_bytes = (static_cast<size_t>(n_dim) * n_dim) >> 3u;
    ssse3_rank_excess3_pass(
        total_bytes, llr_q8, lead_cw_msb,
        static_cast<uint16_t>(32768 - thresh_q8[0]),
        static_cast<uint16_t>(32768 - thresh_q8[1]),
        static_cast<uint16_t>(32768 - thresh_q8[2]),
        &out_sm_q8[0], &out_sm_q8[1], &out_sm_q8[2]);
    ssse3_rank_excess3_pass(
        total_bytes, llr_q8, lead_cw_msb,
        static_cast<uint16_t>(32768 - thresh_q8[3]),
        static_cast<uint16_t>(32768 - thresh_q8[4]),
        static_cast<uint16_t>(32768 - thresh_q8[5]),
        &out_sm_q8[3], &out_sm_q8[4], &out_sm_q8[5]);
}

extern const TpcKernelTable kTpcTableSsse3 = {
    &encode_rows_ssse3,
    &transpose_bits_ssse3,
    &transpose_i16_ssse3,
    &chase_pyndiah_half_iter_ssse3,
};

} // namespace bobcat::tpc

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_tpc_kernels_ssse3 = int; }
