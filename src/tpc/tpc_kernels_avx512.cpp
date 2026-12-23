/*
 * Bobcat (BOBCAT_2.0) — Per-ISA KernelTable TU (avx512) for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "tpc/x86_common.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl"))), apply_to=function)
#endif

namespace bobcat::tpc {
namespace {

struct BackendAvx512 {
    static inline void fill_i16(int16_t *dst, uint32_t n, int16_t val) noexcept {
        const __m512i v = _mm512_set1_epi16(val);
        for (uint32_t i = 0u; i < n; i += 32u) {
            _mm512_store_si512(reinterpret_cast<__m512i *>(dst + i), v);
        }
    }

    static BOBCAT_TPC_NOINLINE void as_solve16(bool is_256, const uint8_t in_c[16], uint8_t out_zt[16]) noexcept {
        const __m512i vc = _mm512_broadcast_i32x4(_mm_load_si128(reinterpret_cast<const __m128i *>(in_c)));
        const __m512i m0f = _mm512_set1_epi8(0x0F);
        const __m512i lo_idx = _mm512_and_si512(vc, m0f);
        const __m512i hi_idx = _mm512_and_si512(_mm512_srli_epi16(vc, 4), m0f);
        const __m512i lut_lo = _mm512_broadcast_i32x4(_mm_load_si128(reinterpret_cast<const __m128i *>(is_256 ? kAsLo256 : kAsLo128)));
        const __m512i lut_hi = _mm512_broadcast_i32x4(_mm_load_si128(reinterpret_cast<const __m128i *>(is_256 ? kAsHi256 : kAsHi128)));
        const __m512i res = _mm512_xor_si512(_mm512_shuffle_epi8(lut_lo, lo_idx), _mm512_shuffle_epi8(lut_hi, hi_idx));
        _mm_store_si128(reinterpret_cast<__m128i *>(out_zt), _mm512_castsi512_si128(res));
    }

    static BOBCAT_TPC_NOINLINE void prep_row_pass1(
        uint32_t n_dim,
        const int16_t *w_ch,
        const int16_t *w_ext_in,
        TpcRowScratch *sc,
        int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
        const __m512i vmax = _mm512_set1_epi16(1022);
        const __m512i vmin = _mm512_set1_epi16(-1022);
        const __m512i vcap = _mm512_set1_epi16(126);
        const __m512i step32 = _mm512_set1_epi16(32);
        __m512i idx_v = _mm512_set_epi16(
            31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16,
            15, 14, 13, 12, 11, 10,  9,  8,  7,  6,  5,  4,  3,  2,  1,  0);
        __m512i m0 = _mm512_set1_epi16(32767);
        __m512i m1 = m0, m2 = m0, m3 = m0;

        for (uint32_t j = 0u; j < n_dim; j += 32u) {
            const __m512i ch = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(w_ch + j));
            const __m512i ex = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(w_ext_in + j));
            const __m512i lin = _mm512_max_epi16(vmin, _mm512_min_epi16(vmax, _mm512_add_epi16(ch, ex)));
            const __m512i ab = _mm512_abs_epi16(lin);
            _mm512_store_si512(reinterpret_cast<__m512i *>(sc->l_in + j), lin);
            _mm512_store_si512(reinterpret_cast<__m512i *>(sc->abs_l + j), ab);

            // Extract 32 sign bits via 32-bit AVX512BW mask (zero kmovb!)
            const uint32_t neg_mask = static_cast<uint32_t>(_mm512_cmplt_epi16_mask(lin, _mm512_setzero_si512()));
            for (uint32_t B = 0u; B < 4u; ++B) {
                const uint8_t m = static_cast<uint8_t>((neg_mask >> (B * 8u)) & 0xFFu);
                // Reverse 8 bits so lane 0 -> MSB (bit 7)
                const uint8_t rev = static_cast<uint8_t>(((m * 0x0802ULL & 0x22110ULL) | (m * 0x8020ULL & 0x88440ULL)) * 0x10101ULL >> 16u);
                sc->hard_row[(j >> 3u) + B] = rev;
            }

            __m512i v = _mm512_or_si512(_mm512_slli_epi16(_mm512_min_epi16(ab, vcap), 8), idx_v);
            __m512i t = _mm512_min_epi16(v, m0); v = _mm512_max_epi16(v, m0); m0 = t;
            t = _mm512_min_epi16(v, m1); v = _mm512_max_epi16(v, m1); m1 = t;
            t = _mm512_min_epi16(v, m2); v = _mm512_max_epi16(v, m2); m2 = t;
            m3 = _mm512_min_epi16(v, m3);
            idx_v = _mm512_add_epi16(idx_v, step32);
        }
        _mm512_store_si512(reinterpret_cast<__m512i *>(sc->min4_stage + 0u), m0);
        _mm512_store_si512(reinterpret_cast<__m512i *>(sc->min4_stage + 32u), m1);
        _mm512_store_si512(reinterpret_cast<__m512i *>(sc->min4_stage + 64u), m2);
        _mm512_store_si512(reinterpret_cast<__m512i *>(sc->min4_stage + 96u), m3);
        for (uint32_t i = 0u; i < 128u; ++i) {
            min4_insert_key16(sc->min4_stage[i], k0, k1, k2, k3);
        }
    }

    static BOBCAT_TPC_NOINLINE void finish_row_pass3(
        uint32_t n_dim,
        int16_t m_win,
        int16_t fallback_delta,
        int16_t alpha_q3,
        const uint8_t *hard_row,
        const TpcRowScratch *sc,
        int16_t *w_ext_out) noexcept {
        const __m512i vinf = _mm512_set1_epi16(32767);
        const __m512i vmwin = _mm512_set1_epi16(m_win);
        const __m512i vfb = _mm512_set1_epi16(fallback_delta);
        const __m512i vdmax = _mm512_set1_epi16(1022);
        const __m512i valpha = _mm512_set1_epi16(alpha_q3);
        const __m512i vfour = _mm512_set1_epi16(4);
        const __m512i vemax = _mm512_set1_epi16(511);
        const __m512i vemin = _mm512_set1_epi16(-511);

        for (uint32_t j = 0u; j < n_dim; j += 32u) {
            const __m512i opp = _mm512_load_si512(reinterpret_cast<const __m512i *>(sc->best_in_f + j));
            const __mmask32 inf_m = _mm512_cmpeq_epi16_mask(opp, vinf);
            const __m512i d_cand = _mm512_min_epi16(_mm512_sub_epi16(opp, vmwin), vdmax);
            const __m512i delta = _mm512_mask_blend_epi16(inf_m, d_cand, vfb);

            uint32_t h32 = 0u;
            for (uint32_t B = 0u; B < 4u; ++B) {
                const uint8_t m = hard_row[(j >> 3u) + B];
                const uint8_t rev = static_cast<uint8_t>(((m * 0x0802ULL & 0x22110ULL) | (m * 0x8020ULL & 0x88440ULL)) * 0x10101ULL >> 16u);
                h32 |= (static_cast<uint32_t>(rev) << (B * 8u));
            }
            const __m512i sm = _mm512_movm_epi16(static_cast<__mmask32>(h32));
            const __m512i soft = _mm512_sub_epi16(_mm512_xor_si512(delta, sm), sm);
            const __m512i lin = _mm512_load_si512(reinterpret_cast<const __m512i *>(sc->l_in + j));
            const __m512i prod = _mm512_mullo_epi16(_mm512_sub_epi16(soft, lin), valpha);
            const __m512i scaled = _mm512_srai_epi16(_mm512_add_epi16(prod, vfour), 3);
            _mm512_storeu_si512(
                reinterpret_cast<__m512i *>(w_ext_out + j),
                _mm512_max_epi16(vemin, _mm512_min_epi16(vemax, scaled)));
        }
    }
};

static void encode_rows_avx512(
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
            const __m128i v1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 16u));
            const __m128i v = _mm_xor_si128(v0, v1);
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

static void transpose_bits_avx512(uint32_t n_dim, const uint8_t *src, uint8_t *dst) noexcept {
    const size_t stride = n_dim >> 3u;
    for (uint32_t rb = 0u; rb < stride; ++rb) {
        for (uint32_t cb = 0u; cb < stride; ++cb) {
            x86_detail::sse2_transpose_8x8_msb(
                src + (rb * 8u) * stride + cb, stride,
                dst + (cb * 8u) * stride + rb, stride);
        }
    }
}

static void transpose_i16_avx512(uint32_t n_dim, const int16_t *src, int16_t *dst) noexcept {
    for (uint32_t r0 = 0u; r0 < n_dim; r0 += 8u) {
        for (uint32_t c0 = 0u; c0 < n_dim; c0 += 8u) {
            x86_detail::sse2_transpose_8x8_i16(
                src + r0 * n_dim + c0, n_dim,
                dst + c0 * n_dim + r0, n_dim);
        }
    }
}

static void chase_pyndiah_half_iter_avx512(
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
        run_row_chase_pyndiah<BackendAvx512>(
            n_dim, chase_bits, alpha_q3, beta_q5,
            w_ch + static_cast<size_t>(r) * n_dim,
            w_ext_in + static_cast<size_t>(r) * n_dim,
            w_ext_out + static_cast<size_t>(r) * n_dim,
            out_hard_bits + static_cast<size_t>(r) * row_bytes,
            sc);
    }
}

} // namespace

extern const TpcKernelTable kTpcTableAvx512 = {
    &encode_rows_avx512,
    &transpose_bits_avx512,
    &transpose_i16_avx512,
    &chase_pyndiah_half_iter_avx512,
};

} // namespace bobcat::tpc

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_tpc_kernels_avx512 = int; }
