#include "core/checked.hpp"
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared AVX-512 zero-spill helpers for golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_GOLAY_SHORT_KERNELS_AVX512_COMMON_HPP
#define BOBCAT_GOLAY_SHORT_KERNELS_AVX512_COMMON_HPP

#ifndef BOBCAT_GOLAY_AVX512_NS
#define BOBCAT_GOLAY_AVX512_NS golay_avx512_default
#endif
namespace BOBCAT_GOLAY_AVX512_NS {

static inline void walsh8_zmm_s16(
    __m512i raw24,
    const int16_t *perm_lo,
    const int16_t *perm_hi,
    __m512i zero,
    __m512i &out_0123,
    __m512i &out_4567) noexcept {
    __m512i r0123 = _mm512_permutexvar_epi16(_mm512_load_si512(reinterpret_cast<const __m512i *>(perm_lo)), raw24);
    __m512i r4567 = _mm512_permutexvar_epi16(_mm512_load_si512(reinterpret_cast<const __m512i *>(perm_hi)), raw24);
    r0123 = _mm512_mask_sub_epi16(r0123, 0x3CCCAA00u, zero, r0123);
    r4567 = _mm512_mask_sub_epi16(r4567, 0x665A96F0u, zero, r4567);

    const __m512i u0 = _mm512_add_epi16(r0123, r4567);
    const __m512i u1 = _mm512_sub_epi16(r0123, r4567);

    const __m512i v0 = _mm512_add_epi16(
        _mm512_mask_sub_epi16(u0, 0xFFFF0000u, zero, u0),
        _mm512_shuffle_i32x4(u0, u0, 0x4E));
    const __m512i lane_word_1 = _mm512_add_epi16(
        _mm512_mask_sub_epi16(u1, 0xFFFF0000u, zero, u1),
        _mm512_shuffle_i32x4(u1, u1, 0x4E));

    out_0123 = _mm512_add_epi16(
        _mm512_mask_sub_epi16(v0, 0xFF00FF00u, zero, v0),
        _mm512_shuffle_i32x4(v0, v0, 0xB1));
    out_4567 = _mm512_add_epi16(
        _mm512_mask_sub_epi16(lane_word_1, 0xFF00FF00u, zero, lane_word_1),
        _mm512_shuffle_i32x4(lane_word_1, lane_word_1, 0xB1));
}

[[maybe_unused]] static inline void turyn_avx512_fast16(
    __m512i raw24,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    using namespace golay_kern;
    #define BOBCAT_R8(X) X, X, X, X, X, X, X, X
    alignas(64) static constexpr int16_t kP0L[32] = { BOBCAT_R8(11), BOBCAT_R8(17), BOBCAT_R8(16), BOBCAT_R8(23) };
    alignas(64) static constexpr int16_t kP0H[32] = { BOBCAT_R8(12), BOBCAT_R8(22), BOBCAT_R8(20), BOBCAT_R8(18) };
    alignas(64) static constexpr int16_t kP1L[32] = { BOBCAT_R8(10), BOBCAT_R8(15), BOBCAT_R8(19), BOBCAT_R8(21) };
    alignas(64) static constexpr int16_t kP1H[32] = { BOBCAT_R8( 9), BOBCAT_R8(14), BOBCAT_R8( 4), BOBCAT_R8( 7) };
    alignas(64) static constexpr int16_t kP2L[32] = { BOBCAT_R8( 5), BOBCAT_R8( 8), BOBCAT_R8( 0), BOBCAT_R8(13) };
    alignas(64) static constexpr int16_t kP2H[32] = { BOBCAT_R8( 1), BOBCAT_R8( 6), BOBCAT_R8( 3), BOBCAT_R8( 2) };
    alignas(64) static constexpr int16_t kABias0[32] = { BOBCAT_R8(14), BOBCAT_R8(12), BOBCAT_R8(10), BOBCAT_R8(8) };
    alignas(64) static constexpr int16_t kABias4[32] = { BOBCAT_R8( 6), BOBCAT_R8( 4), BOBCAT_R8( 2), BOBCAT_R8(0) };
    #undef BOBCAT_R8

    const __m512i zero = _mm512_setzero_si512();
    __m512i a0_s, a4_s, b0_s, b4_s, c0_s, c4_s;
    walsh8_zmm_s16(raw24, kP0L, kP0H, zero, a0_s, a4_s);
    walsh8_zmm_s16(raw24, kP1L, kP1H, zero, b0_s, b4_s);
    walsh8_zmm_s16(raw24, kP2L, kP2H, zero, c0_s, c4_s);

    int16_t *out_w16 = reinterpret_cast<int16_t *>(out_w3x64);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w16 +   0), a0_s);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w16 +  32), a4_s);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w16 +  64), b0_s);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w16 +  96), b4_s);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w16 + 128), c0_s);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w16 + 160), c4_s);

    const uint64_t neg0 = (static_cast<uint64_t>(static_cast<uint32_t>(_mm512_cmplt_epi16_mask(a4_s, zero))) << 32u) |
                          static_cast<uint32_t>(_mm512_cmplt_epi16_mask(a0_s, zero));
    const uint64_t neg1 = (static_cast<uint64_t>(static_cast<uint32_t>(_mm512_cmplt_epi16_mask(b4_s, zero))) << 32u) |
                          static_cast<uint32_t>(_mm512_cmplt_epi16_mask(b0_s, zero));
    const uint64_t neg2 = (static_cast<uint64_t>(static_cast<uint32_t>(_mm512_cmplt_epi16_mask(c4_s, zero))) << 32u) |
                          static_cast<uint32_t>(_mm512_cmplt_epi16_mask(c0_s, zero));
    const uint64_t zer0 = (static_cast<uint64_t>(static_cast<uint32_t>(_mm512_cmpeq_epi16_mask(a4_s, zero))) << 32u) |
                          static_cast<uint32_t>(_mm512_cmpeq_epi16_mask(a0_s, zero));
    const uint64_t zer1 = (static_cast<uint64_t>(static_cast<uint32_t>(_mm512_cmpeq_epi16_mask(b4_s, zero))) << 32u) |
                          static_cast<uint32_t>(_mm512_cmpeq_epi16_mask(b0_s, zero));
    const uint64_t zer2 = (static_cast<uint64_t>(static_cast<uint32_t>(_mm512_cmpeq_epi16_mask(c4_s, zero))) << 32u) |
                          static_cast<uint32_t>(_mm512_cmpeq_epi16_mask(c0_s, zero));

    const __m512i a0 = _mm512_or_si512(_mm512_slli_epi16(_mm512_abs_epi16(a0_s), 4),
                                       _mm512_load_si512(reinterpret_cast<const __m512i *>(kABias0)));
    const __m512i a4 = _mm512_or_si512(_mm512_slli_epi16(_mm512_abs_epi16(a4_s), 4),
                                       _mm512_load_si512(reinterpret_cast<const __m512i *>(kABias4)));
    const __m512i b0 = _mm512_or_si512(_mm512_slli_epi16(_mm512_abs_epi16(b0_s), 4), _mm512_set1_epi16(1));
    const __m512i b4 = _mm512_slli_epi16(_mm512_abs_epi16(b4_s), 4);
    const __m512i c0_e4 = _mm512_slli_epi16(_mm512_abs_epi16(c0_s), 4);
    const __m512i c4_e4 = _mm512_slli_epi16(_mm512_abs_epi16(c4_s), 4);
    const __m512i c0_b1 = _mm512_shuffle_i32x4(c0_e4, c0_e4, 0xB1);
    const __m512i c0_4e = _mm512_shuffle_i32x4(c0_e4, c0_e4, 0x4E);
    const __m512i c0_1b = _mm512_shuffle_i32x4(c0_e4, c0_e4, 0x1B);
    const __m512i c4_b1 = _mm512_shuffle_i32x4(c4_e4, c4_e4, 0xB1);
    const __m512i c4_4e = _mm512_shuffle_i32x4(c4_e4, c4_e4, 0x4E);
    const __m512i c4_1b = _mm512_shuffle_i32x4(c4_e4, c4_e4, 0x1B);

    const __m512i aa0 = _mm512_shuffle_i32x4(a0, a0, 0x00);
    __m512i mf_e = _mm512_add_epi16(_mm512_add_epi16(aa0, b0), c0_e4);
    __m512i mf_o = _mm512_add_epi16(_mm512_add_epi16(aa0, b4), c4_e4);

    #define BOBCAT_DO_A(ASRC, LANE, CE, CO)                                                                 \
        do {                                                                                                \
            const __m512i aa = _mm512_shuffle_i32x4((ASRC), (ASRC), (LANE));                                \
            mf_e = _mm512_max_epu16(mf_e, _mm512_add_epi16(_mm512_add_epi16(aa, b0), (CE)));                \
            mf_o = _mm512_max_epu16(mf_o, _mm512_add_epi16(_mm512_add_epi16(aa, b4), (CO)));                \
        } while (0)

    BOBCAT_DO_A(a0, 0x55, c0_b1, c4_b1);
    BOBCAT_DO_A(a0, 0xAA, c0_4e, c4_4e);
    BOBCAT_DO_A(a0, 0xFF, c0_1b, c4_1b);
    BOBCAT_DO_A(a4, 0x00, c4_e4, c0_e4);
    BOBCAT_DO_A(a4, 0x55, c4_b1, c0_b1);
    BOBCAT_DO_A(a4, 0xAA, c4_4e, c0_4e);
    BOBCAT_DO_A(a4, 0xFF, c4_1b, c0_1b);
    #undef BOBCAT_DO_A

    const __m512i mf = _mm512_max_epu16(mf_e, mf_o);
    alignas(64) static constexpr int16_t kGrpBias32[32] = {
        3,3,3,3,3,3,3,3, 2,2,2,2,2,2,2,2, 1,1,1,1,1,1,1,1, 0,0,0,0,0,0,0,0
    };
    const __m512i cg = _mm512_or_si512(
        _mm512_and_si512(_mm512_srli_epi16(mf, 2), _mm512_set1_epi16(-4)),
        _mm512_load_si512(reinterpret_cast<const __m512i *>(kGrpBias32)));
    const __m256i cy = _mm256_max_epu16(_mm512_castsi512_si256(cg), _mm512_extracti64x4_epi64(cg, 1));
    const __m128i cx = _mm_max_epu16(_mm256_castsi256_si128(cy), _mm256_extracti128_si256(cy, 1));
    const uint32_t minp = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(_mm_xor_si128(cx, _mm_set1_epi16(-1)))));
    const uint32_t cg_win = 0xFFFFu ^ (minp & 0xFFFFu);
    const uint16_t best_c = static_cast<uint16_t>(cg_win >> 2u);
    const uint32_t l_first = ((3u - (cg_win & 3u)) << 3u) | ((minp >> 16u) & 7u);
    const uint32_t f_val = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm512_castsi512_si128(
        _mm512_permutexvar_epi16(_mm512_set1_epi16(static_cast<int16_t>(l_first)), mf)))) & 0xFFFFu;
    const uint32_t m_first = 15u - (f_val & 15u);
    const uint32_t tr1 = ((m_first >> 1u) << 6u) | ((((m_first & 1u) << 2u) | (l_first >> 3u)) << 3u) | (l_first & 7u);

    const uint32_t a1 = (tr1 >> 6u) & 7u;
    const uint32_t b1i = (tr1 >> 3u) & 7u;
    const uint32_t g1 = a1 ^ b1i;
    const uint32_t t = tr1 & 7u;
    const uint32_t i0 = a1 * 8u + t;
    const uint32_t i1 = b1i * 8u + t;
    const uint32_t i2 = g1 * 8u + t;

    auto pick_b = [](uint32_t blk, uint32_t base_oct, uint64_t nm, uint64_t zm, uint32_t idx) noexcept -> uint32_t {
        const uint32_t mp = kTurynBlkCw24[blk * 256u + base_oct];
        const uint32_t mn = mp ^ kTurynBlkFullMask24[blk];
        const uint32_t lo = (mn < mp) ? mn : mp;
        const uint32_t sg = ((nm >> idx) & 1u) != 0u ? mn : mp;
        return ((zm >> idx) & 1u) != 0u ? lo : sg;
    };

    const uint32_t cw =
        pick_b(0u, static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[a1]),  neg0, zer0, i0) |
        pick_b(1u, static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[b1i]), neg1, zer1, i1) |
        pick_b(2u, static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[g1]),  neg2, zer2, i2);

    out_summary_u32[0] = cw;
    out_summary_u32[1] = tr1;
    out_summary_u32[2] = 0u;
    out_summary_u32[3] = 1u;
    out_metrics_s32[0] = static_cast<int32_t>(best_c);
    out_metrics_s32[1] = 0;
}

[[maybe_unused]] __attribute__((noinline)) static int32_t turyn_avx512_wide32_key(
    __m512i raw24,
    int32_t *out_w3x64) noexcept {
    alignas(64) static constexpr int16_t kIdx01[32] = {
        11, 17, 16, 23, 11, 17, 16, 23, 10, 15, 19, 21, 10, 15, 19, 21,
        12, 22, 20, 18, 12, 22, 20, 18,  9, 14,  4,  7,  9, 14,  4,  7,
    };
    alignas(64) static constexpr int16_t kIdx2[32] = {
         5,  8,  0, 13,  5,  8,  0, 13,  1,  6,  3,  2,  1,  6,  3,  2,
        24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
    };
    alignas(64) static constexpr int32_t kAOff01[16] = {
        511, 495, 479, 463, 447, 431, 415, 399,
        509, 493, 477, 461, 445, 429, 413, 397,
    };
    alignas(64) static constexpr int32_t kBOff01[16] = {
          0,   0,   0,   0,   0,   0,   0,   0,
        128, 128, 128, 128, 128, 128, 128, 128,
    };
    alignas(64) static constexpr int32_t kBOff45[16] = {
          1,   1,   1,   1,   1,   1,   1,   1,
        129, 129, 129, 129, 129, 129, 129, 129,
    };

    const __m512i zero512 = _mm512_setzero_si512();
    const __m512i p01 = _mm512_permutexvar_epi16(
        _mm512_load_si512(reinterpret_cast<const __m512i *>(kIdx01)), raw24);
    const __m512i v01_lo = _mm512_cvtepi16_epi32(_mm512_castsi512_si256(p01));
    const __m512i v01_hi = _mm512_cvtepi16_epi32(_mm512_extracti64x4_epi64(p01, 1));

    const __m512i r0 = _mm512_shuffle_epi32(v01_lo, static_cast<_MM_PERM_ENUM>(0x00));
    const __m512i b1 = _mm512_shuffle_epi32(v01_lo, static_cast<_MM_PERM_ENUM>(0x55));
    const __m512i r1 = _mm512_mask_sub_epi32(b1, 0xAAAAu, zero512, b1);
    const __m512i b2 = _mm512_shuffle_epi32(v01_lo, static_cast<_MM_PERM_ENUM>(0xAA));
    const __m512i r2 = _mm512_mask_sub_epi32(b2, 0xCCCCu, zero512, b2);
    const __m512i b3 = _mm512_shuffle_epi32(v01_lo, static_cast<_MM_PERM_ENUM>(0xFF));
    const __m512i r3 = _mm512_mask_sub_epi32(b3, 0x3C3Cu, zero512, b3);
    const __m512i b4 = _mm512_shuffle_epi32(v01_hi, static_cast<_MM_PERM_ENUM>(0x00));
    const __m512i r4 = _mm512_mask_sub_epi32(b4, 0xF0F0u, zero512, b4);
    const __m512i b5 = _mm512_shuffle_epi32(v01_hi, static_cast<_MM_PERM_ENUM>(0x55));
    const __m512i r5 = _mm512_mask_sub_epi32(b5, 0x9696u, zero512, b5);
    const __m512i b6 = _mm512_shuffle_epi32(v01_hi, static_cast<_MM_PERM_ENUM>(0xAA));
    const __m512i r6 = _mm512_mask_sub_epi32(b6, 0x5A5Au, zero512, b6);
    const __m512i b7 = _mm512_shuffle_epi32(v01_hi, static_cast<_MM_PERM_ENUM>(0xFF));
    const __m512i r7 = _mm512_mask_sub_epi32(b7, 0x6666u, zero512, b7);

    const __m512i s1_0 = _mm512_add_epi32(r0, r1), s1_1 = _mm512_sub_epi32(r0, r1);
    const __m512i s1_2 = _mm512_add_epi32(r2, r3), s1_3 = _mm512_sub_epi32(r2, r3);
    const __m512i s1_4 = _mm512_add_epi32(r4, r5), s1_5 = _mm512_sub_epi32(r4, r5);
    const __m512i s1_6 = _mm512_add_epi32(r6, r7), s1_7 = _mm512_sub_epi32(r6, r7);

    const __m512i s2_0 = _mm512_add_epi32(s1_0, s1_2), s2_1 = _mm512_add_epi32(s1_1, s1_3);
    const __m512i s2_2 = _mm512_sub_epi32(s1_0, s1_2), s2_3 = _mm512_sub_epi32(s1_1, s1_3);
    const __m512i s2_4 = _mm512_add_epi32(s1_4, s1_6), s2_5 = _mm512_add_epi32(s1_5, s1_7);
    const __m512i s2_6 = _mm512_sub_epi32(s1_4, s1_6), s2_7 = _mm512_sub_epi32(s1_5, s1_7);

    const __m512i w01_0 = _mm512_add_epi32(s2_0, s2_4), w01_1 = _mm512_add_epi32(s2_1, s2_5);
    const __m512i w01_2 = _mm512_add_epi32(s2_2, s2_6), w01_3 = _mm512_add_epi32(s2_3, s2_7);
    const __m512i w01_4 = _mm512_sub_epi32(s2_0, s2_4), w01_5 = _mm512_sub_epi32(s2_1, s2_5);
    const __m512i w01_6 = _mm512_sub_epi32(s2_2, s2_6), w01_7 = _mm512_sub_epi32(s2_3, s2_7);

    const __m512i a01_raw = _mm512_shuffle_i64x2(w01_0, w01_1, 0x44);
    const __m512i b01_raw = _mm512_shuffle_i64x2(w01_0, w01_1, 0xEE);
    const __m512i a23_raw = _mm512_shuffle_i64x2(w01_2, w01_3, 0x44);
    const __m512i b23_raw = _mm512_shuffle_i64x2(w01_2, w01_3, 0xEE);
    const __m512i a45_raw = _mm512_shuffle_i64x2(w01_4, w01_5, 0x44);
    const __m512i b45_raw = _mm512_shuffle_i64x2(w01_4, w01_5, 0xEE);
    const __m512i a67_raw = _mm512_shuffle_i64x2(w01_6, w01_7, 0x44);
    const __m512i b67_raw = _mm512_shuffle_i64x2(w01_6, w01_7, 0xEE);

    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 0u * 64u +  0u), a01_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 0u * 64u + 16u), a23_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 0u * 64u + 32u), a45_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 0u * 64u + 48u), a67_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 1u * 64u +  0u), b01_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 1u * 64u + 16u), b23_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 1u * 64u + 32u), b45_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 1u * 64u + 48u), b67_raw);

    const __m512i a_off01 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kAOff01));
    const __m512i ay01 = _mm512_add_epi32(_mm512_slli_epi32(_mm512_abs_epi32(a01_raw), 10), a_off01);
    const __m512i ay23 = _mm512_add_epi32(_mm512_slli_epi32(_mm512_abs_epi32(a23_raw), 10),
                                          _mm512_sub_epi32(a_off01, _mm512_set1_epi32(4)));
    const __m512i ay45 = _mm512_add_epi32(_mm512_slli_epi32(_mm512_abs_epi32(a45_raw), 10),
                                          _mm512_sub_epi32(a_off01, _mm512_set1_epi32(8)));
    const __m512i ay67 = _mm512_add_epi32(_mm512_slli_epi32(_mm512_abs_epi32(a67_raw), 10),
                                          _mm512_sub_epi32(a_off01, _mm512_set1_epi32(12)));

    const __m512i b_off01 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kBOff01));
    const __m512i b_off45 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kBOff45));
    const __m512i bb01 = _mm512_sub_epi32(_mm512_slli_epi32(_mm512_abs_epi32(b01_raw), 10), b_off01);
    const __m512i bb23 = _mm512_sub_epi32(_mm512_slli_epi32(_mm512_abs_epi32(b23_raw), 10),
                                          _mm512_add_epi32(b_off01, _mm512_set1_epi32(256)));
    const __m512i bb45 = _mm512_sub_epi32(_mm512_slli_epi32(_mm512_abs_epi32(b45_raw), 10), b_off45);
    const __m512i bb67 = _mm512_sub_epi32(_mm512_slli_epi32(_mm512_abs_epi32(b67_raw), 10),
                                          _mm512_add_epi32(b_off45, _mm512_set1_epi32(256)));

    const __m512i p2 = _mm512_permutexvar_epi16(
        _mm512_load_si512(reinterpret_cast<const __m512i *>(kIdx2)), raw24);
    const __m512i p2_wide = _mm512_cvtepi16_epi32(_mm512_castsi512_si256(p2));
    const __m256i p2_low = _mm512_castsi512_si256(p2_wide);
    const __m256i p2_high = _mm512_extracti64x4_epi64(p2_wide, 1);
    const __m256i zero256 = _mm256_setzero_si256();

    const __m256i q0 = _mm256_shuffle_epi32(p2_low, 0x00);
    const __m256i d1 = _mm256_shuffle_epi32(p2_low, 0x55);
    const __m256i q1 = _mm256_mask_sub_epi32(d1, 0xAAu, zero256, d1);
    const __m256i d2 = _mm256_shuffle_epi32(p2_low, 0xAA);
    const __m256i q2 = _mm256_mask_sub_epi32(d2, 0xCCu, zero256, d2);
    const __m256i d3 = _mm256_shuffle_epi32(p2_low, 0xFF);
    const __m256i q3 = _mm256_mask_sub_epi32(d3, 0x3Cu, zero256, d3);
    const __m256i d4 = _mm256_shuffle_epi32(p2_high, 0x00);
    const __m256i q4 = _mm256_mask_sub_epi32(d4, 0xF0u, zero256, d4);
    const __m256i d5 = _mm256_shuffle_epi32(p2_high, 0x55);
    const __m256i q5 = _mm256_mask_sub_epi32(d5, 0x96u, zero256, d5);
    const __m256i d6 = _mm256_shuffle_epi32(p2_high, 0xAA);
    const __m256i q6 = _mm256_mask_sub_epi32(d6, 0x5Au, zero256, d6);
    const __m256i d7 = _mm256_shuffle_epi32(p2_high, 0xFF);
    const __m256i q7 = _mm256_mask_sub_epi32(d7, 0x66u, zero256, d7);

    const __m256i t1_0 = _mm256_add_epi32(q0, q1), t1_1 = _mm256_sub_epi32(q0, q1);
    const __m256i t1_2 = _mm256_add_epi32(q2, q3), t1_3 = _mm256_sub_epi32(q2, q3);
    const __m256i t1_4 = _mm256_add_epi32(q4, q5), t1_5 = _mm256_sub_epi32(q4, q5);
    const __m256i t1_6 = _mm256_add_epi32(q6, q7), t1_7 = _mm256_sub_epi32(q6, q7);

    const __m256i t2_0 = _mm256_add_epi32(t1_0, t1_2), t2_1 = _mm256_add_epi32(t1_1, t1_3);
    const __m256i t2_2 = _mm256_sub_epi32(t1_0, t1_2), t2_3 = _mm256_sub_epi32(t1_1, t1_3);
    const __m256i t2_4 = _mm256_add_epi32(t1_4, t1_6), t2_5 = _mm256_add_epi32(t1_5, t1_7);
    const __m256i t2_6 = _mm256_sub_epi32(t1_4, t1_6), t2_7 = _mm256_sub_epi32(t1_5, t1_7);

    const __m512i c01_raw = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_add_epi32(t2_0, t2_4)),
                                               _mm256_add_epi32(t2_1, t2_5), 1);
    const __m512i c23_raw = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_add_epi32(t2_2, t2_6)),
                                               _mm256_add_epi32(t2_3, t2_7), 1);
    const __m512i c45_raw = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_sub_epi32(t2_0, t2_4)),
                                               _mm256_sub_epi32(t2_1, t2_5), 1);
    const __m512i c67_raw = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_sub_epi32(t2_2, t2_6)),
                                               _mm256_sub_epi32(t2_3, t2_7), 1);

    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 2u * 64u +  0u), c01_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 2u * 64u + 16u), c23_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 2u * 64u + 32u), c45_raw);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(out_w3x64 + 2u * 64u + 48u), c67_raw);

    const __m512i cc01 = _mm512_slli_epi32(_mm512_abs_epi32(c01_raw), 10);
    const __m512i cc10 = _mm512_shuffle_i64x2(cc01, cc01, 0x4E);
    const __m512i cc23 = _mm512_slli_epi32(_mm512_abs_epi32(c23_raw), 10);
    const __m512i cc32 = _mm512_shuffle_i64x2(cc23, cc23, 0x4E);
    const __m512i cc45 = _mm512_slli_epi32(_mm512_abs_epi32(c45_raw), 10);
    const __m512i cc54 = _mm512_shuffle_i64x2(cc45, cc45, 0x4E);
    const __m512i cc67 = _mm512_slli_epi32(_mm512_abs_epi32(c67_raw), 10);
    const __m512i cc76 = _mm512_shuffle_i64x2(cc67, cc67, 0x4E);

    __m512i best_e = _mm512_set1_epi32(-1);
    __m512i best_o = _mm512_set1_epi32(-1);

    #define BOBCAT_EVAL_PAIR(AY_PAIR, C0A, C0B, C0C, C0D, C1A, C1B, C1C, C1D)                               \
        do {                                                                                                \
            const __m512i aa_e = _mm512_shuffle_i64x2((AY_PAIR), (AY_PAIR), 0x44);                          \
            const __m512i aa_o = _mm512_shuffle_i64x2((AY_PAIR), (AY_PAIR), 0xEE);                          \
            best_e = _mm512_max_epi32(best_e, _mm512_add_epi32(_mm512_add_epi32(aa_e, bb01), (C0A)));        \
            best_o = _mm512_max_epi32(best_o, _mm512_add_epi32(_mm512_add_epi32(aa_o, bb01), (C1A)));        \
            best_e = _mm512_max_epi32(best_e, _mm512_add_epi32(_mm512_add_epi32(aa_e, bb23), (C0B)));        \
            best_o = _mm512_max_epi32(best_o, _mm512_add_epi32(_mm512_add_epi32(aa_o, bb23), (C1B)));        \
            best_e = _mm512_max_epi32(best_e, _mm512_add_epi32(_mm512_add_epi32(aa_e, bb45), (C0C)));        \
            best_o = _mm512_max_epi32(best_o, _mm512_add_epi32(_mm512_add_epi32(aa_o, bb45), (C1C)));        \
            best_e = _mm512_max_epi32(best_e, _mm512_add_epi32(_mm512_add_epi32(aa_e, bb67), (C0D)));        \
            best_o = _mm512_max_epi32(best_o, _mm512_add_epi32(_mm512_add_epi32(aa_o, bb67), (C1D)));        \
        } while (0)

    BOBCAT_EVAL_PAIR(ay01, cc01, cc23, cc45, cc67, cc10, cc32, cc54, cc76);
    BOBCAT_EVAL_PAIR(ay23, cc23, cc01, cc67, cc45, cc32, cc10, cc76, cc54);
    BOBCAT_EVAL_PAIR(ay45, cc45, cc67, cc01, cc23, cc54, cc76, cc10, cc32);
    BOBCAT_EVAL_PAIR(ay67, cc67, cc45, cc23, cc01, cc76, cc54, cc32, cc10);
    #undef BOBCAT_EVAL_PAIR

    const __m512i best512 = _mm512_max_epi32(best_e, best_o);
    __m256i b256 = _mm256_max_epi32(_mm512_castsi512_si256(best512), _mm512_extracti64x4_epi64(best512, 1));
    b256 = _mm256_max_epi32(b256, _mm256_permute2x128_si256(b256, b256, 0x01));
    b256 = _mm256_max_epi32(b256, _mm256_shuffle_epi32(b256, 0x4E));
    b256 = _mm256_max_epi32(b256, _mm256_shuffle_epi32(b256, 0xB1));
    return _mm256_cvtsi256_si32(b256);
}

struct Pocsag32XorTables {
    alignas(64) int16_t xor_perm[32][32];
    alignas(64) uint8_t shuf8[8][64];
};

static consteval Pocsag32XorTables make_pocsag32_xor_tables() noexcept {
    Pocsag32XorTables t{};
    for (uint32_t m = 0u; m < 32u; ++m) {
        for (uint32_t l = 0u; l < 32u; ++l) {
            t.xor_perm[m][l] = static_cast<int16_t>(l ^ m);
        }
    }
    for (uint32_t lo3 = 0u; lo3 < 8u; ++lo3) {
        for (uint32_t blk = 0u; blk < 4u; ++blk) {
            for (uint32_t j = 0u; j < 8u; ++j) {
                const uint32_t src_j = j ^ lo3;
                t.shuf8[lo3][blk * 16u + j * 2u + 0u] = static_cast<uint8_t>(src_j * 2u + 0u);
                t.shuf8[lo3][blk * 16u + j * 2u + 1u] = static_cast<uint8_t>(src_j * 2u + 1u);
            }
        }
    }
    return t;
}

alignas(64) static constexpr Pocsag32XorTables kPoc32Xor = make_pocsag32_xor_tables();

static constexpr uint8_t kPoc32OrderBytes[32] = {
     7, 31, 16, 30, 26, 11, 18, 28,  3, 17, 12,  2, 24, 23,  8, 13,
    21,  5, 10, 20, 27, 15, 25,  9,  4,  1, 22, 29, 19, 14,  6,  0,
};
static constexpr uint8_t kPoc32OpsBytes[32] = {
    0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 3,
    1, 1, 1, 2, 1, 2, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2,
};
alignas(64) static constexpr int16_t kPoc32OrderPerm32[32] = {
     7, 31, 16, 30, 26, 11, 18, 28,  3, 17, 12,  2, 24, 23,  8, 13,
    21,  5, 10, 20, 27, 15, 25,  9,  4,  1, 22, 29, 19, 14,  6,  0,
};
static constexpr uint8_t kPoc32PreQ[32] = {
     0,  3, 29, 30, 14, 13, 19, 16, 25, 26,  4,  7, 23, 20, 10,  9,
     1,  2, 28, 31, 15, 12, 18, 17, 24, 27,  5,  6, 22, 21, 11,  8,
};
static constexpr uint8_t kPoc32PreXor[32] = {
     0,  3, 30, 29, 23, 20,  9, 10, 25, 26,  7,  4, 14, 13, 16, 19,
    26, 25,  4,  7, 13, 14, 19, 16,  3,  0, 29, 30, 20, 23, 10,  9,
};
static constexpr uint8_t kPoc32MidV[32] = {
     0,  1, 18, 19, 30, 31, 12, 13, 22, 23,  4,  5,  8,  9, 26, 27,
    20, 21,  6,  7, 10, 11, 24, 25,  2,  3, 16, 17, 28, 29, 14, 15,
};
static constexpr uint8_t kPoc32PostXor[32] = {
     0, 25,  3, 26,  4, 29,  7, 30,  8, 17, 11, 18, 12, 21, 15, 22,
    27,  2, 24,  1, 31,  6, 28,  5, 19, 10, 16,  9, 23, 14, 20, 13,
};

// 32-uint16 (64-byte) aligned offsets for cuts 0..32 (cut 15 omitted -> computed via cut 14)
static constexpr uint32_t kPoc32U16Off[33] = {
       0u,    32u,    64u,    96u,   128u,   160u,   192u,   256u,
     384u,   512u,   768u,  1280u,  1792u,  2816u,  3840u,     0u,
    4864u,  5888u,  6912u,  7936u,  8960u,  9472u,  9984u, 10240u,
   10496u, 10752u, 10880u, 10944u, 10976u, 11008u, 11040u, 11072u,
   11104u,
};

template <uint32_t GroupBit, uint32_t PostMask>
static inline __m512i pocsag32_finish_post(__m512i m01, __m512i m23) noexcept {
    constexpr uint32_t hi2 = (PostMask >> 3u) & 3u;
    constexpr int imm = ((hi2 & 1u) == 0u)
        ? ((GroupBit == 0u) ? 0x88 : 0xDD)
        : ((GroupBit == 0u) ? 0x22 : 0x77);
    __m512i v = ((hi2 & 2u) == 0u)
        ? _mm512_shuffle_i32x4(m01, m23, imm)
        : _mm512_shuffle_i32x4(m23, m01, imm);
    if constexpr ((PostMask & 7u) != 0u) {
        v = _mm512_shuffle_epi8(
            v, _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[PostMask & 7u])));
    }
    return v;
}

template <uint32_t LaneXor>
static inline __m512i pocsag32_xor_lanes_fast(__m512i v, __m512i shuf_lo3) noexcept {
    if constexpr ((LaneXor >> 3u) == 1u) {
        v = _mm512_shuffle_i32x4(v, v, 0xB1);
    } else if constexpr ((LaneXor >> 3u) == 2u) {
        v = _mm512_shuffle_i32x4(v, v, 0x4E);
    } else if constexpr ((LaneXor >> 3u) == 3u) {
        v = _mm512_shuffle_i32x4(v, v, 0x1B);
    }
    if constexpr ((LaneXor & 7u) != 0u) {
        v = _mm512_shuffle_epi8(v, shuf_lo3);
    }
    return v;
}

template <uint32_t G>
__attribute__((noinline)) static void pocsag32_transpose_grp_noinline(
    const uint16_t *p14, uint16_t *b2) noexcept {
    constexpr uint32_t B = G * 8u;
    #define BOBCAT_PRE_VEC_LOCAL(U) \
        pocsag32_xor_lanes_fast<kPoc32PreXor[(U)]>( \
            _mm512_load_si512(reinterpret_cast<const __m512i *>(p14 + (static_cast<uint32_t>(kPoc32PreQ[(U)]) << 5u))), \
            _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[kPoc32PreXor[(U)] & 7u])))
    const __m512i r0 = BOBCAT_PRE_VEC_LOCAL(B + 0u);
    const __m512i r1 = BOBCAT_PRE_VEC_LOCAL(B + 1u);
    const __m512i r2 = BOBCAT_PRE_VEC_LOCAL(B + 2u);
    const __m512i r3 = BOBCAT_PRE_VEC_LOCAL(B + 3u);
    const __m512i t0 = _mm512_unpacklo_epi16(r0, r1);
    const __m512i t1 = _mm512_unpackhi_epi16(r0, r1);
    const __m512i t2 = _mm512_unpacklo_epi16(r2, r3);
    const __m512i t3 = _mm512_unpackhi_epi16(r2, r3);
    const __m512i s0 = _mm512_unpacklo_epi32(t0, t2);
    const __m512i s1 = _mm512_unpackhi_epi32(t0, t2);
    const __m512i s2 = _mm512_unpacklo_epi32(t1, t3);
    const __m512i s3 = _mm512_unpackhi_epi32(t1, t3);

    const __m512i r4 = BOBCAT_PRE_VEC_LOCAL(B + 4u);
    const __m512i r5 = BOBCAT_PRE_VEC_LOCAL(B + 5u);
    const __m512i r6 = BOBCAT_PRE_VEC_LOCAL(B + 6u);
    const __m512i r7 = BOBCAT_PRE_VEC_LOCAL(B + 7u);
    const __m512i t4 = _mm512_unpacklo_epi16(r4, r5);
    const __m512i t5 = _mm512_unpackhi_epi16(r4, r5);
    const __m512i t6 = _mm512_unpacklo_epi16(r6, r7);
    const __m512i t7 = _mm512_unpackhi_epi16(r6, r7);
    const __m512i s4 = _mm512_unpacklo_epi32(t4, t6);
    const __m512i s5 = _mm512_unpackhi_epi32(t4, t6);
    const __m512i s6 = _mm512_unpacklo_epi32(t5, t7);
    const __m512i s7 = _mm512_unpackhi_epi32(t5, t7);

    _mm512_store_si512(reinterpret_cast<__m512i *>(b2 + ((B + 0u) << 5u)), _mm512_unpacklo_epi64(s0, s4));
    _mm512_store_si512(reinterpret_cast<__m512i *>(b2 + ((B + 1u) << 5u)), _mm512_unpackhi_epi64(s0, s4));
    _mm512_store_si512(reinterpret_cast<__m512i *>(b2 + ((B + 2u) << 5u)), _mm512_unpacklo_epi64(s1, s5));
    _mm512_store_si512(reinterpret_cast<__m512i *>(b2 + ((B + 3u) << 5u)), _mm512_unpackhi_epi64(s1, s5));
    _mm512_store_si512(reinterpret_cast<__m512i *>(b2 + ((B + 4u) << 5u)), _mm512_unpacklo_epi64(s2, s6));
    _mm512_store_si512(reinterpret_cast<__m512i *>(b2 + ((B + 5u) << 5u)), _mm512_unpackhi_epi64(s2, s6));
    _mm512_store_si512(reinterpret_cast<__m512i *>(b2 + ((B + 6u) << 5u)), _mm512_unpacklo_epi64(s3, s7));
    _mm512_store_si512(reinterpret_cast<__m512i *>(b2 + ((B + 7u) << 5u)), _mm512_unpackhi_epi64(s3, s7));
    #undef BOBCAT_PRE_VEC_LOCAL
}

template <uint32_t K0, uint32_t P_G0, uint32_t P_G1, uint32_t P_G2, uint32_t P_G3>
__attribute__((noinline)) static void pocsag32_bridge_slice_noinline(
    const uint16_t *b2, uint16_t *p16, uint32_t *sm,
    const uint16_t *c0_arr, const uint16_t *c1_arr) noexcept {
    constexpr uint32_t K1 = 7u - K0;
    const __m512i shuf2 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[2]));
    const __m512i vc00 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[14] + c0_arr[15]));
    const __m512i vc10 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[14] + c0_arr[15]));
    const __m512i vc01 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[14] + c1_arr[15]));
    const __m512i vc11 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[14] + c1_arr[15]));
    const __m512i add0_lo = _mm512_mask_mov_epi16(vc00, 0x66999966u, vc10);
    const __m512i add1_lo = _mm512_mask_mov_epi16(vc11, 0x66999966u, vc01);
    const __m512i add0_hi = _mm512_mask_mov_epi16(vc00, 0x99666699u, vc10);
    const __m512i add1_hi = _mm512_mask_mov_epi16(vc11, 0x99666699u, vc01);

    #define BOBCAT_BRIDGE_DIRECT_LOCAL(P0_VAL, G0_BIT, KM01, KM23, G1_BIT, RM01, RM23) \
        do { \
            constexpr uint32_t P0 = (P0_VAL); \
            constexpr uint32_t P1 = P0 ^ 5u; \
            constexpr bool INV0 = (((0x3333CCCCu >> P0) & 1u) != 0u); \
            constexpr bool INV1 = (((0x3333CCCCu >> P1) & 1u) != 0u); \
            const __m512i y0 = pocsag32_finish_post<(G0_BIT), kPoc32PostXor[P0]>((KM01), (KM23)); \
            const __m512i y1 = pocsag32_finish_post<(G1_BIT), kPoc32PostXor[P1]>((RM01), (RM23)); \
            const __m512i v0_0 = _mm512_add_epi16(y0, INV0 ? add0_hi : add0_lo); \
            const __m512i alt_p0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<18u>(y1, shuf2), INV0 ? add1_hi : add1_lo); \
            const __m512i v0_1 = _mm512_add_epi16(y1, INV1 ? add0_hi : add0_lo); \
            const __m512i alt_p1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<18u>(y0, shuf2), INV1 ? add1_hi : add1_lo); \
            sm[15u * 32u + P0] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(v0_0, alt_p0)); \
            sm[15u * 32u + P1] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(v0_1, alt_p1)); \
            _mm512_store_si512(reinterpret_cast<__m512i *>(p16 + (P0 << 5u)), _mm512_min_epu16(v0_0, alt_p0)); \
            _mm512_store_si512(reinterpret_cast<__m512i *>(p16 + (P1 << 5u)), _mm512_min_epu16(v0_1, alt_p1)); \
        } while (0)

    __m512i km01_lo, km23_lo, km01_hi, km23_hi;
    {
        const __m512i ka0 = _mm512_load_si512(reinterpret_cast<const __m512i *>(b2 + ((0u * 8u + K0) << 5u)));
        const __m512i ka1 = _mm512_load_si512(reinterpret_cast<const __m512i *>(b2 + ((1u * 8u + K0) << 5u)));
        const __m512i ka2 = _mm512_load_si512(reinterpret_cast<const __m512i *>(b2 + ((2u * 8u + K0) << 5u)));
        const __m512i ka3 = _mm512_load_si512(reinterpret_cast<const __m512i *>(b2 + ((3u * 8u + K0) << 5u)));
        km01_lo = _mm512_shuffle_i32x4(ka0, ka1, 0x44);
        km23_lo = _mm512_shuffle_i32x4(ka2, ka3, 0x44);
        km01_hi = _mm512_shuffle_i32x4(ka0, ka1, 0xEE);
        km23_hi = _mm512_shuffle_i32x4(ka2, ka3, 0xEE);
    }
    __m512i rm01_hi, rm23_hi, rm01_lo, rm23_lo;
    {
        const __m512i ra0 = _mm512_load_si512(reinterpret_cast<const __m512i *>(b2 + ((0u * 8u + K1) << 5u)));
        const __m512i ra1 = _mm512_load_si512(reinterpret_cast<const __m512i *>(b2 + ((1u * 8u + K1) << 5u)));
        const __m512i ra2 = _mm512_load_si512(reinterpret_cast<const __m512i *>(b2 + ((2u * 8u + K1) << 5u)));
        const __m512i ra3 = _mm512_load_si512(reinterpret_cast<const __m512i *>(b2 + ((3u * 8u + K1) << 5u)));
        rm01_hi = _mm512_shuffle_i32x4(ra0, ra1, 0xEE);
        rm23_hi = _mm512_shuffle_i32x4(ra2, ra3, 0xEE);
        rm01_lo = _mm512_shuffle_i32x4(ra0, ra1, 0x44);
        rm23_lo = _mm512_shuffle_i32x4(ra2, ra3, 0x44);
    }
    BOBCAT_BRIDGE_DIRECT_LOCAL(P_G0, 0u, km01_lo, km23_lo, 1u, rm01_hi, rm23_hi);
    BOBCAT_BRIDGE_DIRECT_LOCAL(P_G1, 1u, km01_lo, km23_lo, 0u, rm01_hi, rm23_hi);
    BOBCAT_BRIDGE_DIRECT_LOCAL(P_G2, 0u, km01_hi, km23_hi, 1u, rm01_lo, rm23_lo);
    BOBCAT_BRIDGE_DIRECT_LOCAL(P_G3, 1u, km01_hi, km23_hi, 0u, rm01_lo, rm23_lo);
    #undef BOBCAT_BRIDGE_DIRECT_LOCAL
}

template <bool NeedSecond>
static inline __attribute__((always_inline)) void pocsag32_fuse_11_12_13(
    uint32_t u0, __m512i mn_lo, __m512i mn_hi2,
    uint16_t *u16_base, uint16_t *p14, uint32_t *sm,
    int16_t s_c0_11, int16_t s_c1_11,
    __m512i shuf7, __m512i shuf4,
    __m512i vc00, __m512i vc11, __m512i vc10, __m512i vc01,
    __m512i vc0_13, __m512i vc1_13) noexcept {
    const uint32_t u1 = u0 ^ 18u;
    if constexpr (NeedSecond) {
        uint16_t *p12 = u16_base + kPoc32U16Off[12];
        _mm512_store_si512(reinterpret_cast<__m512i *>(p12 + (u0 << 5u)),
            _mm512_add_epi16(mn_lo, _mm512_set1_epi16(s_c0_11)));
        _mm512_store_si512(reinterpret_cast<__m512i *>(p12 + (u1 << 5u)),
            _mm512_add_epi16(mn_hi2, _mm512_set1_epi16(s_c1_11)));
    }
    const __m512i a0 = _mm512_add_epi16(mn_lo, vc00);
    const __m512i e0 = _mm512_add_epi16(_mm512_shuffle_epi8(mn_hi2, shuf7), vc11);
    const __m512i a1 = _mm512_add_epi16(mn_hi2, vc10);
    const __m512i e1 = _mm512_add_epi16(_mm512_shuffle_epi8(mn_lo, shuf7), vc01);
    sm[12u * 32u + u0] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
    sm[12u * 32u + u1] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
    const __m512i m0 = _mm512_min_epu16(a0, e0);
    const __m512i m1 = _mm512_min_epu16(a1, e1);
    if constexpr (NeedSecond) {
        _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[13] + (u0 << 5u)), m0);
        _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[13] + (u1 << 5u)), m1);
    }
    const __m512i x0 = _mm512_add_epi16(m0, vc0_13);
    const __m512i y0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<28u>(m1, shuf4), vc1_13);
    const __m512i x1 = _mm512_add_epi16(m1, vc0_13);
    const __m512i y1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<28u>(m0, shuf4), vc1_13);
    sm[13u * 32u + u0] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(x0, y0));
    sm[13u * 32u + u1] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(x1, y1));
    _mm512_store_si512(reinterpret_cast<__m512i *>(p14 + (u0 << 5u)), _mm512_min_epu16(x0, y0));
    _mm512_store_si512(reinterpret_cast<__m512i *>(p14 + (u1 << 5u)), _mm512_min_epu16(x1, y1));
}

template <bool NeedSecond>
[[maybe_unused]] static inline __attribute__((always_inline)) bool pocsag32_acs_avx512_fast(
    const uint8_t *order,
    const uint8_t *step_ops,
    const uint16_t *step_cur_sz,
    const uint16_t *step_nxt_sz,
    const uint16_t *step_delta,
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const int16_t *llr_q8,
    int32_t *fwd_layers,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8,
    uint8_t *out_second_bits_wire,
    int64_t *out_second_disagree_q8) noexcept {
    const __m512i raw_wire = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(llr_q8));
    const __m512i ord_perm = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32OrderPerm32));
    const __m512i raw_ord = _mm512_permutexvar_epi16(ord_perm, raw_wire);
    const __m512i zero = _mm512_setzero_si512();
    const __m512i mag_ord = _mm512_abs_epi16(raw_ord);
    const __mmask32 neg_mask = _mm512_cmplt_epi16_mask(raw_ord, zero);
    const __mmask32 pos_mask = _mm512_cmpgt_epi16_mask(raw_ord, zero);

    const __m256i or256 = _mm256_or_si256(_mm512_castsi512_si256(mag_ord), _mm512_extracti64x4_epi64(mag_ord, 1));
    __m128i or128 = _mm_or_si128(_mm256_castsi256_si128(or256), _mm256_extracti128_si256(or256, 1));
    or128 = _mm_or_si128(or128, _mm_srli_si128(or128, 8));
    or128 = _mm_or_si128(or128, _mm_srli_si128(or128, 4));
    const uint32_t or32 = static_cast<uint32_t>(_mm_cvtsi128_si32(or128));
    uint32_t or16 = (or32 | (or32 >> 16u)) & 0xFFFFu;
    uint32_t sh = 0u;
    if (or16 != 0u) {
        if ((or16 & 0xFFu) == 0u) { sh += 8u; or16 >>= 8u; }
        if ((or16 & 0x0Fu) == 0u) { sh += 4u; or16 >>= 4u; }
        if ((or16 & 0x03u) == 0u) { sh += 2u; or16 >>= 2u; }
        if ((or16 & 0x01u) == 0u) { sh += 1u; }
    }

    const __m512i sum512 = _mm512_add_epi32(
        _mm512_cvtepu16_epi32(_mm512_castsi512_si256(mag_ord)),
        _mm512_cvtepu16_epi32(_mm512_extracti64x4_epi64(mag_ord, 1)));
    const __m256i sum256 = _mm256_add_epi32(_mm512_castsi512_si256(sum512), _mm512_extracti64x4_epi64(sum512, 1));
    __m128i sum128 = _mm_add_epi32(_mm256_castsi256_si128(sum256), _mm256_extracti128_si256(sum256, 1));
    sum128 = _mm_add_epi32(sum128, _mm_srli_si128(sum128, 8));
    sum128 = _mm_add_epi32(sum128, _mm_srli_si128(sum128, 4));
    const uint32_t sum_mag = static_cast<uint32_t>(_mm_cvtsi128_si32(sum128));
    if ((sum_mag >> sh) > 65535u) {
        return false;
    }

    const __m512i mag_sh = _mm512_srl_epi16(mag_ord, _mm_cvtsi32_si128(static_cast<int>(sh)));
    const __m512i c0_z = _mm512_maskz_mov_epi16(neg_mask, mag_sh);
    const __m512i c1_z = _mm512_maskz_mov_epi16(pos_mask, mag_sh);
    const uintptr_t aligned_ws = (reinterpret_cast<uintptr_t>(fwd_layers) + 63u) & ~uintptr_t{63u};
    uint16_t *u16_base = reinterpret_cast<uint16_t *>(aligned_ws);
    uint16_t *b0 = NeedSecond ? nullptr : u16_base;
    uint16_t *b1 = NeedSecond ? nullptr : (u16_base + 1024u);
    uint16_t *b2 = NeedSecond ? (u16_base + 11136u) : (u16_base + 2048u);
    uint32_t *sm = reinterpret_cast<uint32_t *>(NeedSecond ? (u16_base + 12160u) : (u16_base + 3072u));
    uint16_t *c0_arr = reinterpret_cast<uint16_t *>(sm + 1024u);
    uint16_t *c1_arr = c0_arr + 32u;
    _mm512_store_si512(reinterpret_cast<__m512i *>(c0_arr), c0_z);
    _mm512_store_si512(reinterpret_cast<__m512i *>(c1_arr), c1_z);

    auto cut_ptr = [&](uint32_t k, uint16_t *ping) noexcept -> uint16_t * {
        return NeedSecond ? (u16_base + kPoc32U16Off[k]) : ping;
    };

    // Steps 0..9 in registers -> cut 10
    {
        __m512i z0 = _mm512_mask_mov_epi16(
            _mm512_set1_epi16(static_cast<int16_t>(c0_arr[0])), 0xAAAAAAAAu,
            _mm512_set1_epi16(static_cast<int16_t>(c1_arr[0])));
        z0 = _mm512_add_epi16(z0, _mm512_mask_mov_epi16(
            _mm512_set1_epi16(static_cast<int16_t>(c0_arr[1])), 0xCCCCCCCCu,
            _mm512_set1_epi16(static_cast<int16_t>(c1_arr[1]))));
        z0 = _mm512_add_epi16(z0, _mm512_mask_mov_epi16(
            _mm512_set1_epi16(static_cast<int16_t>(c0_arr[2])), 0xF0F0F0F0u,
            _mm512_set1_epi16(static_cast<int16_t>(c1_arr[2]))));
        z0 = _mm512_add_epi16(z0, _mm512_mask_mov_epi16(
            _mm512_set1_epi16(static_cast<int16_t>(c0_arr[3])), 0xFF00FF00u,
            _mm512_set1_epi16(static_cast<int16_t>(c1_arr[3]))));
        z0 = _mm512_add_epi16(z0, _mm512_mask_mov_epi16(
            _mm512_set1_epi16(static_cast<int16_t>(c0_arr[4])), 0xFFFF0000u,
            _mm512_set1_epi16(static_cast<int16_t>(c1_arr[4]))));

        __m512i z1 = _mm512_add_epi16(z0, _mm512_set1_epi16(static_cast<int16_t>(c1_arr[5])));
        z0 = _mm512_add_epi16(z0, _mm512_set1_epi16(static_cast<int16_t>(c0_arr[5])));

        const __m512i vc0_6 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[6]));
        const __m512i vc1_6 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[6]));
        __m512i z2 = _mm512_add_epi16(z0, vc1_6);
        __m512i z3 = _mm512_add_epi16(z1, vc1_6);
        z0 = _mm512_add_epi16(z0, vc0_6);
        z1 = _mm512_add_epi16(z1, vc0_6);

        if constexpr (NeedSecond) {
            uint16_t *p7 = u16_base + kPoc32U16Off[7];
            _mm512_store_si512(reinterpret_cast<__m512i *>(p7 +  0u), z0);
            _mm512_store_si512(reinterpret_cast<__m512i *>(p7 + 32u), z1);
            _mm512_store_si512(reinterpret_cast<__m512i *>(p7 + 64u), z2);
            _mm512_store_si512(reinterpret_cast<__m512i *>(p7 + 96u), z3);
        }

        // Step 7: stay 128, delta=(1, 23)
        const __m512i shuf7 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[7]));
        const __m512i vc0_7 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[7]));
        const __m512i vc1_7 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[7]));
        {
            const __m512i a0 = _mm512_add_epi16(z0, vc0_7);
            const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<23u>(z1, shuf7), vc1_7);
            const __m512i a1 = _mm512_add_epi16(z1, vc0_7);
            const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<23u>(z0, shuf7), vc1_7);
            sm[7u * 32u + 0u] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
            sm[7u * 32u + 1u] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
            z0 = _mm512_min_epu16(a0, e0);
            z1 = _mm512_min_epu16(a1, e1);
        }
        {
            const __m512i a2 = _mm512_add_epi16(z2, vc0_7);
            const __m512i e2 = _mm512_add_epi16(pocsag32_xor_lanes_fast<23u>(z3, shuf7), vc1_7);
            const __m512i a3 = _mm512_add_epi16(z3, vc0_7);
            const __m512i e3 = _mm512_add_epi16(pocsag32_xor_lanes_fast<23u>(z2, shuf7), vc1_7);
            sm[7u * 32u + 2u] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a2, e2));
            sm[7u * 32u + 3u] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a3, e3));
            z2 = _mm512_min_epu16(a2, e2);
            z3 = _mm512_min_epu16(a3, e3);
        }

        uint16_t *p10 = cut_ptr(10u, b0);
        const uint16_t adds89[4] = {
            static_cast<uint16_t>(c0_arr[8] + c0_arr[9]),
            static_cast<uint16_t>(c1_arr[8] + c0_arr[9]),
            static_cast<uint16_t>(c0_arr[8] + c1_arr[9]),
            static_cast<uint16_t>(c1_arr[8] + c1_arr[9]),
        };
        for (uint32_t g = 0u; g < 4u; ++g) {
            const __m512i va = _mm512_set1_epi16(static_cast<int16_t>(adds89[g]));
            _mm512_store_si512(reinterpret_cast<__m512i *>(p10 + ((g * 4u + 0u) << 5u)), _mm512_add_epi16(z0, va));
            _mm512_store_si512(reinterpret_cast<__m512i *>(p10 + ((g * 4u + 1u) << 5u)), _mm512_add_epi16(z1, va));
            _mm512_store_si512(reinterpret_cast<__m512i *>(p10 + ((g * 4u + 2u) << 5u)), _mm512_add_epi16(z2, va));
            _mm512_store_si512(reinterpret_cast<__m512i *>(p10 + ((g * 4u + 3u) << 5u)), _mm512_add_epi16(z3, va));
        }
    }

    // Steps 10+11+12+13 4-step coset fusion on {w, w^2, w^13, w^15} (cut 10 -> cut 14, 0 cut-12 L1D traffic!)
    {
        const uint16_t *p10 = cut_ptr(10u, b0);
        uint16_t *p14 = cut_ptr(14u, b1);
        const int16_t s_c0_10 = static_cast<int16_t>(c0_arr[10]);
        const int16_t s_c1_10 = static_cast<int16_t>(c1_arr[10]);
        const int16_t s_c0_11 = static_cast<int16_t>(c0_arr[11]);
        const int16_t s_c1_11 = static_cast<int16_t>(c1_arr[11]);
        const int16_t s_c00_11_12 = static_cast<int16_t>(c0_arr[11] + c0_arr[12]);
        const int16_t s_c11_11_12 = static_cast<int16_t>(c1_arr[11] + c1_arr[12]);
        const int16_t s_c10_11_12 = static_cast<int16_t>(c1_arr[11] + c0_arr[12]);
        const int16_t s_c01_11_12 = static_cast<int16_t>(c0_arr[11] + c1_arr[12]);
        const int16_t s_c0_13 = static_cast<int16_t>(c0_arr[13]);
        const int16_t s_c1_13 = static_cast<int16_t>(c1_arr[13]);

        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t ci = 0u; ci < 4u; ++ci) {
            const uint32_t w   = ((ci & 2u) << 1u) | (ci & 1u);
            const uint32_t w2  = w ^ 2u;
            const uint32_t w13 = w ^ 13u;
            const uint32_t w15 = w ^ 15u;
            __m512i mn_w, mn_w13, mn_w2, mn_w15;
            {
                const __m512i shuf5  = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[5]));
                const __m512i vc0_10 = _mm512_set1_epi16(s_c0_10);
                const __m512i vc1_10 = _mm512_set1_epi16(s_c1_10);
                {
                    const __m512i s0 = _mm512_load_si512(reinterpret_cast<const __m512i *>(p10 + (w << 5u)));
                    const __m512i s1 = _mm512_load_si512(reinterpret_cast<const __m512i *>(p10 + (w13 << 5u)));
                    const __m512i a0 = _mm512_add_epi16(s0, vc0_10);
                    const __m512i e0 = _mm512_add_epi16(_mm512_shuffle_epi8(s1, shuf5), vc1_10);
                    const __m512i a1 = _mm512_add_epi16(s1, vc0_10);
                    const __m512i e1 = _mm512_add_epi16(_mm512_shuffle_epi8(s0, shuf5), vc1_10);
                    sm[10u * 32u + w]   = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
                    sm[10u * 32u + w13] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
                    mn_w   = _mm512_min_epu16(a0, e0);
                    mn_w13 = _mm512_min_epu16(a1, e1);
                }
                {
                    const __m512i s0 = _mm512_load_si512(reinterpret_cast<const __m512i *>(p10 + (w2 << 5u)));
                    const __m512i s1 = _mm512_load_si512(reinterpret_cast<const __m512i *>(p10 + (w15 << 5u)));
                    const __m512i a0 = _mm512_add_epi16(s0, vc0_10);
                    const __m512i e0 = _mm512_add_epi16(_mm512_shuffle_epi8(s1, shuf5), vc1_10);
                    const __m512i a1 = _mm512_add_epi16(s1, vc0_10);
                    const __m512i e1 = _mm512_add_epi16(_mm512_shuffle_epi8(s0, shuf5), vc1_10);
                    sm[10u * 32u + w2]  = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
                    sm[10u * 32u + w15] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
                    mn_w2  = _mm512_min_epu16(a0, e0);
                    mn_w15 = _mm512_min_epu16(a1, e1);
                }
            }
            {
                const __m512i shuf7  = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[7]));
                const __m512i shuf4  = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[4]));
                const __m512i vc00   = _mm512_set1_epi16(s_c00_11_12);
                const __m512i vc11   = _mm512_set1_epi16(s_c11_11_12);
                const __m512i vc10   = _mm512_set1_epi16(s_c10_11_12);
                const __m512i vc01   = _mm512_set1_epi16(s_c01_11_12);
                const __m512i vc0_13 = _mm512_set1_epi16(s_c0_13);
                const __m512i vc1_13 = _mm512_set1_epi16(s_c1_13);
                pocsag32_fuse_11_12_13<NeedSecond>(w,   mn_w,   mn_w2,  u16_base, p14, sm, s_c0_11, s_c1_11, shuf7, shuf4, vc00, vc11, vc10, vc01, vc0_13, vc1_13);
                pocsag32_fuse_11_12_13<NeedSecond>(w2,  mn_w2,  mn_w,   u16_base, p14, sm, s_c0_11, s_c1_11, shuf7, shuf4, vc00, vc11, vc10, vc01, vc0_13, vc1_13);
                pocsag32_fuse_11_12_13<NeedSecond>(w13, mn_w13, mn_w15, u16_base, p14, sm, s_c0_11, s_c1_11, shuf7, shuf4, vc00, vc11, vc10, vc01, vc0_13, vc1_13);
                pocsag32_fuse_11_12_13<NeedSecond>(w15, mn_w15, mn_w13, u16_base, p14, sm, s_c0_11, s_c1_11, shuf7, shuf4, vc00, vc11, vc10, vc01, vc0_13, vc1_13);
            }
        }
    }

    // Steps 14+15 fused via single 32x32 Schur-complement transpose (0 VPERMWs, 0 table loads, 0 spills!)
    {
        const uint16_t *p14 = cut_ptr(14u, b1);
        pocsag32_transpose_grp_noinline<0u>(p14, b2);
        pocsag32_transpose_grp_noinline<1u>(p14, b2);
        pocsag32_transpose_grp_noinline<2u>(p14, b2);
        pocsag32_transpose_grp_noinline<3u>(p14, b2);

        uint16_t *p16 = cut_ptr(16u, b1);
        pocsag32_bridge_slice_noinline<0u,  0u, 12u, 26u, 22u>(b2, p16, sm, c0_arr, c1_arr);
        pocsag32_bridge_slice_noinline<1u,  1u, 13u, 27u, 23u>(b2, p16, sm, c0_arr, c1_arr);
        pocsag32_bridge_slice_noinline<2u, 24u, 20u,  2u, 14u>(b2, p16, sm, c0_arr, c1_arr);
        pocsag32_bridge_slice_noinline<3u, 25u, 21u,  3u, 15u>(b2, p16, sm, c0_arr, c1_arr);
    }

    // Steps 16+17 fused on 4-vector cosets {w, w^14, w^19, w^29} (cut 16 -> cut 18, -4 KiB L1D traffic!)
    {
        const uint16_t *p16 = cut_ptr(16u, b1);
        uint16_t *p18 = cut_ptr(18u, b1);
        const __m512i shuf5 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[5]));
        const __m512i vc0_16 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[16]));
        const __m512i vc1_16 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[16]));
        const __m512i vc0_17 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[17]));
        const __m512i vc1_17 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[17]));
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t w = 0u; w < 8u; ++w) {
            const uint32_t w14 = w ^ 14u;
            const uint32_t w19 = w ^ 19u;
            const uint32_t w29 = w ^ 29u;
            __m512i m_w, m_w29, m_w14, m_w19;
            {
                const __m512i s_a = _mm512_load_si512(reinterpret_cast<const __m512i *>(p16 + (w << 5u)));
                const __m512i s_b = _mm512_load_si512(reinterpret_cast<const __m512i *>(p16 + (w29 << 5u)));
                const __m512i a0 = _mm512_add_epi16(s_a, vc0_16);
                const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<13u>(s_b, shuf5), vc1_16);
                const __m512i a1 = _mm512_add_epi16(s_b, vc0_16);
                const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<13u>(s_a, shuf5), vc1_16);
                sm[16u * 32u + w]   = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
                sm[16u * 32u + w29] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
                m_w   = _mm512_min_epu16(a0, e0);
                m_w29 = _mm512_min_epu16(a1, e1);
            }
            {
                const __m512i s_c = _mm512_load_si512(reinterpret_cast<const __m512i *>(p16 + (w14 << 5u)));
                const __m512i s_d = _mm512_load_si512(reinterpret_cast<const __m512i *>(p16 + (w19 << 5u)));
                const __m512i a0 = _mm512_add_epi16(s_c, vc0_16);
                const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<13u>(s_d, shuf5), vc1_16);
                const __m512i a1 = _mm512_add_epi16(s_d, vc0_16);
                const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<13u>(s_c, shuf5), vc1_16);
                sm[16u * 32u + w14] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
                sm[16u * 32u + w19] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
                m_w14 = _mm512_min_epu16(a0, e0);
                m_w19 = _mm512_min_epu16(a1, e1);
            }
            if constexpr (NeedSecond) {
                uint16_t *p17 = u16_base + kPoc32U16Off[17];
                _mm512_store_si512(reinterpret_cast<__m512i *>(p17 + (w   << 5u)), m_w);
                _mm512_store_si512(reinterpret_cast<__m512i *>(p17 + (w14 << 5u)), m_w14);
                _mm512_store_si512(reinterpret_cast<__m512i *>(p17 + (w19 << 5u)), m_w19);
                _mm512_store_si512(reinterpret_cast<__m512i *>(p17 + (w29 << 5u)), m_w29);
            }
            {
                const __m512i a0 = _mm512_add_epi16(m_w, vc0_17);
                const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<29u>(m_w19, shuf5), vc1_17);
                const __m512i a1 = _mm512_add_epi16(m_w19, vc0_17);
                const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<29u>(m_w, shuf5), vc1_17);
                sm[17u * 32u + w]   = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
                sm[17u * 32u + w19] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
                _mm512_store_si512(reinterpret_cast<__m512i *>(p18 + (w   << 5u)), _mm512_min_epu16(a0, e0));
                _mm512_store_si512(reinterpret_cast<__m512i *>(p18 + (w19 << 5u)), _mm512_min_epu16(a1, e1));
            }
            {
                const __m512i a0 = _mm512_add_epi16(m_w14, vc0_17);
                const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<29u>(m_w29, shuf5), vc1_17);
                const __m512i a1 = _mm512_add_epi16(m_w29, vc0_17);
                const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<29u>(m_w14, shuf5), vc1_17);
                sm[17u * 32u + w14] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
                sm[17u * 32u + w29] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
                _mm512_store_si512(reinterpret_cast<__m512i *>(p18 + (w14 << 5u)), _mm512_min_epu16(a0, e0));
                _mm512_store_si512(reinterpret_cast<__m512i *>(p18 + (w29 << 5u)), _mm512_min_epu16(a1, e1));
            }
        }
    }
    // Steps 18+19 fused on 4-vector cosets {w, w^8, w^16, w^24} (cut 18 -> cut 20)
    {
        const uint16_t *p18 = cut_ptr(18u, b1);
        uint16_t *p20 = cut_ptr(20u, b1);
        const __m512i shuf6 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[6]));
        const __m512i vc0_18 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[18]));
        const __m512i vc1_18 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[18]));
        const __m512i vc0_19 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[19]));
        const __m512i vc1_19 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[19]));
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t w = 0u; w < 8u; ++w) {
            const uint32_t w8  = w ^ 8u;
            const uint32_t w16 = w ^ 16u;
            const uint32_t w24 = w ^ 24u;
            __m512i m_w, m_w24, m_w8, m_w16;
            {
                const __m512i s_a = _mm512_load_si512(reinterpret_cast<const __m512i *>(p18 + (w << 5u)));
                const __m512i s_b = _mm512_load_si512(reinterpret_cast<const __m512i *>(p18 + (w24 << 5u)));
                const __m512i a0 = _mm512_add_epi16(s_a, vc0_18);
                const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<14u>(s_b, shuf6), vc1_18);
                const __m512i a1 = _mm512_add_epi16(s_b, vc0_18);
                const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<14u>(s_a, shuf6), vc1_18);
                sm[18u * 32u + w]   = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
                sm[18u * 32u + w24] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
                m_w   = _mm512_min_epu16(a0, e0);
                m_w24 = _mm512_min_epu16(a1, e1);
            }
            {
                const __m512i s_c = _mm512_load_si512(reinterpret_cast<const __m512i *>(p18 + (w8 << 5u)));
                const __m512i s_d = _mm512_load_si512(reinterpret_cast<const __m512i *>(p18 + (w16 << 5u)));
                const __m512i a0 = _mm512_add_epi16(s_c, vc0_18);
                const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<14u>(s_d, shuf6), vc1_18);
                const __m512i a1 = _mm512_add_epi16(s_d, vc0_18);
                const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<14u>(s_c, shuf6), vc1_18);
                sm[18u * 32u + w8]  = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0));
                sm[18u * 32u + w16] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1));
                m_w8  = _mm512_min_epu16(a0, e0);
                m_w16 = _mm512_min_epu16(a1, e1);
            }
            if constexpr (NeedSecond) {
                uint16_t *p19 = u16_base + kPoc32U16Off[19];
                _mm512_store_si512(reinterpret_cast<__m512i *>(p19 + (w   << 5u)), m_w);
                _mm512_store_si512(reinterpret_cast<__m512i *>(p19 + (w8  << 5u)), m_w8);
                _mm512_store_si512(reinterpret_cast<__m512i *>(p19 + (w16 << 5u)), m_w16);
                _mm512_store_si512(reinterpret_cast<__m512i *>(p19 + (w24 << 5u)), m_w24);
            }
            const __m512i c0_a = _mm512_add_epi16(m_w, vc0_19);
            const __m512i c1_a = _mm512_add_epi16(m_w16, vc1_19);
            const __m512i c0_b = _mm512_add_epi16(m_w8, vc0_19);
            const __m512i c1_b = _mm512_add_epi16(m_w24, vc1_19);
            sm[19u * 32u + w]  = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(c0_a, c1_a));
            sm[19u * 32u + w8] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(c0_b, c1_b));
            _mm512_store_si512(reinterpret_cast<__m512i *>(p20 + (w  << 5u)), _mm512_min_epu16(c0_a, c1_a));
            _mm512_store_si512(reinterpret_cast<__m512i *>(p20 + (w8 << 5u)), _mm512_min_epu16(c0_b, c1_b));
        }
    }

    uint32_t best_u16 = 0u, m26_reg = 0u, m27_reg = 0u, m28_reg = 0u, m29_reg = 0u, m30_reg = 0u, b31_reg = 0u;
    {
        // Steps 20+21..26 strictly in named ZMM registers z0..z7 (0 stack array, 0 ZMM spills!)
        const uint16_t *p20 = cut_ptr(20u, b1);
        __m512i z0, z1, z2, z3, z4, z5, z6, z7;
        {
            const __m512i shuf5 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[5]));
            const __m512i vc0_20 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[20]));
            const __m512i vc1_20 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[20]));
            const __m512i vc0_21 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[21]));
            const __m512i vc1_21 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[21]));
            #define BOBCAT_FUSE_20_21(W, W6, W8, W14, ZW, ZW6) do { \
                __m512i m_w, m_w14, m_w6, m_w8; \
                { \
                    const __m512i s_a = _mm512_load_si512(reinterpret_cast<const __m512i *>(p20 + ((W) << 5u))); \
                    const __m512i s_b = _mm512_load_si512(reinterpret_cast<const __m512i *>(p20 + ((W14) << 5u))); \
                    const __m512i a0 = _mm512_add_epi16(s_a, vc0_20); \
                    const __m512i e0 = _mm512_add_epi16(_mm512_shuffle_epi8(s_b, shuf5), vc1_20); \
                    const __m512i a1 = _mm512_add_epi16(s_b, vc0_20); \
                    const __m512i e1 = _mm512_add_epi16(_mm512_shuffle_epi8(s_a, shuf5), vc1_20); \
                    sm[20u * 32u + (W)]   = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0)); \
                    sm[20u * 32u + (W14)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1)); \
                    m_w   = _mm512_min_epu16(a0, e0); \
                    m_w14 = _mm512_min_epu16(a1, e1); \
                } \
                { \
                    const __m512i s_c = _mm512_load_si512(reinterpret_cast<const __m512i *>(p20 + ((W6) << 5u))); \
                    const __m512i s_d = _mm512_load_si512(reinterpret_cast<const __m512i *>(p20 + ((W8) << 5u))); \
                    const __m512i a0 = _mm512_add_epi16(s_c, vc0_20); \
                    const __m512i e0 = _mm512_add_epi16(_mm512_shuffle_epi8(s_d, shuf5), vc1_20); \
                    const __m512i a1 = _mm512_add_epi16(s_d, vc0_20); \
                    const __m512i e1 = _mm512_add_epi16(_mm512_shuffle_epi8(s_c, shuf5), vc1_20); \
                    sm[20u * 32u + (W6)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0)); \
                    sm[20u * 32u + (W8)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1)); \
                    m_w6 = _mm512_min_epu16(a0, e0); \
                    m_w8 = _mm512_min_epu16(a1, e1); \
                } \
                if constexpr (NeedSecond) { \
                    uint16_t *p21 = u16_base + kPoc32U16Off[21]; \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(p21 + ((W)   << 5u)), m_w); \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(p21 + ((W6)  << 5u)), m_w6); \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(p21 + ((W8)  << 5u)), m_w8); \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(p21 + ((W14) << 5u)), m_w14); \
                } \
                const __m512i c0_a = _mm512_add_epi16(m_w, vc0_21); \
                const __m512i c1_a = _mm512_add_epi16(m_w8, vc1_21); \
                const __m512i c0_b = _mm512_add_epi16(m_w6, vc0_21); \
                const __m512i c1_b = _mm512_add_epi16(m_w14, vc1_21); \
                sm[21u * 32u + (W)]  = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(c0_a, c1_a)); \
                sm[21u * 32u + (W6)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(c0_b, c1_b)); \
                (ZW)  = _mm512_min_epu16(c0_a, c1_a); \
                (ZW6) = _mm512_min_epu16(c0_b, c1_b); \
                if constexpr (NeedSecond) { \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[22] + ((W)  << 5u)), (ZW)); \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[22] + ((W6) << 5u)), (ZW6)); \
                } \
            } while (0)

            BOBCAT_FUSE_20_21(0u, 6u,  8u, 14u, z0, z6);
            BOBCAT_FUSE_20_21(1u, 7u,  9u, 15u, z1, z7);
            BOBCAT_FUSE_20_21(2u, 4u, 10u, 12u, z2, z4);
            BOBCAT_FUSE_20_21(3u, 5u, 11u, 13u, z3, z5);
            #undef BOBCAT_FUSE_20_21
        }
        {
            const __m512i shuf2 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[2]));
            const __m512i vc0 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[22]));
            const __m512i vc1 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[22]));
            #define BOBCAT_S22(W0, W1, Z0, Z1) do { \
                const __m512i a0 = _mm512_add_epi16((Z0), vc0); \
                const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<26u>((Z1), shuf2), vc1); \
                const __m512i a1 = _mm512_add_epi16((Z1), vc0); \
                const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<26u>((Z0), shuf2), vc1); \
                sm[22u * 32u + (W0)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0)); \
                sm[22u * 32u + (W1)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1)); \
                (Z0) = _mm512_min_epu16(a0, e0); \
                (Z1) = _mm512_min_epu16(a1, e1); \
                if constexpr (NeedSecond) { \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[23] + ((W0) << 5u)), (Z0)); \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[23] + ((W1) << 5u)), (Z1)); \
                } \
            } while (0)
            BOBCAT_S22(0u, 6u, z0, z6);
            BOBCAT_S22(1u, 7u, z1, z7);
            BOBCAT_S22(2u, 4u, z2, z4);
            BOBCAT_S22(3u, 5u, z3, z5);
            #undef BOBCAT_S22
        }
        {
            const __m512i shuf7 = _mm512_load_si512(reinterpret_cast<const __m512i *>(kPoc32Xor.shuf8[7]));
            const __m512i vc0 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[23]));
            const __m512i vc1 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[23]));
            #define BOBCAT_S23(W0, W1, Z0, Z1) do { \
                const __m512i a0 = _mm512_add_epi16((Z0), vc0); \
                const __m512i e0 = _mm512_add_epi16(pocsag32_xor_lanes_fast<23u>((Z1), shuf7), vc1); \
                const __m512i a1 = _mm512_add_epi16((Z1), vc0); \
                const __m512i e1 = _mm512_add_epi16(pocsag32_xor_lanes_fast<23u>((Z0), shuf7), vc1); \
                sm[23u * 32u + (W0)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a0, e0)); \
                sm[23u * 32u + (W1)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a1, e1)); \
                (Z0) = _mm512_min_epu16(a0, e0); \
                (Z1) = _mm512_min_epu16(a1, e1); \
                if constexpr (NeedSecond) { \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[24] + ((W0) << 5u)), (Z0)); \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[24] + ((W1) << 5u)), (Z1)); \
                } \
            } while (0)
            BOBCAT_S23(0u, 1u, z0, z1);
            BOBCAT_S23(2u, 3u, z2, z3);
            BOBCAT_S23(4u, 5u, z4, z5);
            BOBCAT_S23(6u, 7u, z6, z7);
            #undef BOBCAT_S23
        }
        {
            const __m512i vc0 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[24]));
            const __m512i vc1 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[24]));
            #define BOBCAT_C24(W, ZA, ZB) do { \
                const __m512i a = _mm512_add_epi16((ZA), vc0); \
                const __m512i e = _mm512_add_epi16((ZB), vc1); \
                sm[24u * 32u + (W)] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a, e)); \
                (ZA) = _mm512_min_epu16(a, e); \
                if constexpr (NeedSecond) { \
                    _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[25] + ((W) << 5u)), (ZA)); \
                } \
            } while (0)
            BOBCAT_C24(0u, z0, z4);
            BOBCAT_C24(1u, z1, z5);
            BOBCAT_C24(2u, z2, z6);
            BOBCAT_C24(3u, z3, z7);
            #undef BOBCAT_C24
        }
        {
            const __m512i vc0 = _mm512_set1_epi16(static_cast<int16_t>(c0_arr[25]));
            const __m512i vc1 = _mm512_set1_epi16(static_cast<int16_t>(c1_arr[25]));
            {
                const __m512i a = _mm512_add_epi16(z0, vc0);
                const __m512i e = _mm512_add_epi16(z2, vc1);
                sm[25u * 32u + 0u] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a, e));
                z0 = _mm512_min_epu16(a, e);
            }
            {
                const __m512i a = _mm512_add_epi16(z1, vc0);
                const __m512i e = _mm512_add_epi16(z3, vc1);
                sm[25u * 32u + 1u] = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a, e));
                z1 = _mm512_min_epu16(a, e);
            }
            if constexpr (NeedSecond) {
                _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[26] +  0u), z0);
                _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[26] + 32u), z1);
            }
        }
        __m512i z32;
        {
            const __m512i a = _mm512_add_epi16(z0, _mm512_set1_epi16(static_cast<int16_t>(c0_arr[26])));
            const __m512i e = _mm512_add_epi16(z1, _mm512_set1_epi16(static_cast<int16_t>(c1_arr[26])));
            m26_reg = static_cast<uint32_t>(_mm512_cmpgt_epu16_mask(a, e));
            if constexpr (NeedSecond) { sm[26u * 32u] = m26_reg; }
            z32 = _mm512_min_epu16(a, e);
            if constexpr (NeedSecond) {
                _mm512_store_si512(reinterpret_cast<__m512i *>(u16_base + kPoc32U16Off[27]), z32);
            }
        }
        __m256i y0 = _mm512_castsi512_si256(z32);
        __m256i y1 = _mm512_extracti64x4_epi64(z32, 1);
        {
            const __m256i a = _mm256_add_epi16(y0, _mm256_set1_epi16(static_cast<int16_t>(c0_arr[27])));
            const __m256i e = _mm256_add_epi16(y1, _mm256_set1_epi16(static_cast<int16_t>(c1_arr[27])));
            m27_reg = static_cast<uint32_t>(_mm256_cmpgt_epu16_mask(a, e)); if constexpr (NeedSecond) { sm[27u * 32u] = m27_reg; }
            y0 = _mm256_min_epu16(a, e);
            if constexpr (NeedSecond) {
                _mm256_store_si256(reinterpret_cast<__m256i *>(u16_base + kPoc32U16Off[28]), y0);
            }
        }
        {
            y1 = _mm256_permute4x64_epi64(y0, 0x4E);
            const __m256i a = _mm256_add_epi16(y0, _mm256_set1_epi16(static_cast<int16_t>(c0_arr[28])));
            const __m256i e = _mm256_add_epi16(y1, _mm256_set1_epi16(static_cast<int16_t>(c1_arr[28])));
            m28_reg = static_cast<uint32_t>(_mm256_cmpgt_epu16_mask(a, e)) & 0xFFu; if constexpr (NeedSecond) { sm[28u * 32u] = m28_reg; }
            y0 = _mm256_min_epu16(a, e);
            if constexpr (NeedSecond) {
                _mm256_store_si256(reinterpret_cast<__m256i *>(u16_base + kPoc32U16Off[29]), y0);
            }
        }
        {
            y1 = _mm256_srli_si256(y0, 8);
            const __m256i a = _mm256_add_epi16(y0, _mm256_set1_epi16(static_cast<int16_t>(c0_arr[29])));
            const __m256i e = _mm256_add_epi16(y1, _mm256_set1_epi16(static_cast<int16_t>(c1_arr[29])));
            m29_reg = static_cast<uint32_t>(_mm256_cmpgt_epu16_mask(a, e)) & 0x0Fu; if constexpr (NeedSecond) { sm[29u * 32u] = m29_reg; }
            y0 = _mm256_min_epu16(a, e);
            if constexpr (NeedSecond) {
                _mm256_store_si256(reinterpret_cast<__m256i *>(u16_base + kPoc32U16Off[30]), y0);
            }
        }
        {
            y1 = _mm256_srli_si256(y0, 4);
            const __m256i a = _mm256_add_epi16(y0, _mm256_set1_epi16(static_cast<int16_t>(c0_arr[30])));
            const __m256i e = _mm256_add_epi16(y1, _mm256_set1_epi16(static_cast<int16_t>(c1_arr[30])));
            m30_reg = static_cast<uint32_t>(_mm256_cmpgt_epu16_mask(a, e)) & 0x03u; if constexpr (NeedSecond) { sm[30u * 32u] = m30_reg; }
            y0 = _mm256_min_epu16(a, e);
            if constexpr (NeedSecond) {
                _mm256_store_si256(reinterpret_cast<__m256i *>(u16_base + kPoc32U16Off[31]), y0);
            }
        }
        {
            const uint32_t pair31 = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm256_castsi256_si128(y0)));
            const uint32_t u0 = (pair31 & 0xFFFFu) + static_cast<uint32_t>(c0_arr[31]);
            const uint32_t u1 = (pair31 >> 16u) + static_cast<uint32_t>(c1_arr[31]);
            const uint32_t b31 = (u1 < u0) ? 1u : 0u;
            b31_reg = b31; if constexpr (NeedSecond) { sm[31u * 32u] = b31; }
            best_u16 = (u1 < u0) ? u1 : u0;
            *out_best_disagree_q8 = static_cast<int32_t>(best_u16 << sh);
        }
    }

    uint16_t win_state[33];
    win_state[32] = 0u;
    if constexpr (!NeedSecond) {
        uint32_t idx = 0u;
        #define BOBCAT_TB_CON_LO(T, ORD, SH) do { \
            const uint32_t b = (sm[(T) * 32u] >> idx) & 1u; \
            out_bits_wire[(ORD)] = static_cast<uint8_t>(b); \
            idx |= (b << (SH)); \
        } while (0)
        #define BOBCAT_TB_CON(T, ORD, SH) do { \
            const uint32_t b = (sm[(T) * 32u + (idx >> 5u)] >> (idx & 31u)) & 1u; \
            out_bits_wire[(ORD)] = static_cast<uint8_t>(b); \
            idx |= (b << (SH)); \
        } while (0)
        #define BOBCAT_TB_STAY(T, ORD, DLT) do { \
            const uint32_t b = (sm[(T) * 32u + (idx >> 5u)] >> (idx & 31u)) & 1u; \
            out_bits_wire[(ORD)] = static_cast<uint8_t>(b); \
            idx ^= (0u - b) & (DLT); \
        } while (0)
        #define BOBCAT_TB_EXP(ORD, SH) do { \
            const uint32_t b = (idx >> (SH)) & 1u; \
            out_bits_wire[(ORD)] = static_cast<uint8_t>(b); \
            idx &= ((1u << (SH)) - 1u); \
        } while (0)

        out_bits_wire[0u] = static_cast<uint8_t>(b31_reg);
        idx = b31_reg;
        { const uint32_t b = (m30_reg >> idx) & 1u; out_bits_wire[ 6u] = static_cast<uint8_t>(b); idx |= (b << 1u); }
        { const uint32_t b = (m29_reg >> idx) & 1u; out_bits_wire[14u] = static_cast<uint8_t>(b); idx |= (b << 2u); }
        { const uint32_t b = (m28_reg >> idx) & 1u; out_bits_wire[19u] = static_cast<uint8_t>(b); idx |= (b << 3u); }
        { const uint32_t b = (m27_reg >> idx) & 1u; out_bits_wire[29u] = static_cast<uint8_t>(b); idx |= (b << 4u); }
        { const uint32_t b = (m26_reg >> idx) & 1u; out_bits_wire[22u] = static_cast<uint8_t>(b); idx |= (b << 5u); }
        BOBCAT_TB_CON(25u,  1u, 6u);
        BOBCAT_TB_CON(24u,  4u, 7u);
        BOBCAT_TB_STAY(23u,  9u,  55u);
        BOBCAT_TB_STAY(22u, 25u, 218u);
        BOBCAT_TB_CON(21u, 15u, 8u);
        BOBCAT_TB_STAY(20u, 27u, 453u);
        BOBCAT_TB_CON(19u, 20u, 9u);
        BOBCAT_TB_STAY(18u, 10u, 782u);
        BOBCAT_TB_STAY(17u,  5u, 637u);
        BOBCAT_TB_STAY(16u, 21u, 941u);
        {
            const uint32_t b15 = (sm[15u * 32u + (idx >> 5u)] >> (idx & 31u)) & 1u;
            out_bits_wire[13u] = static_cast<uint8_t>(b15);
            const uint32_t s0 = bridge_src0[idx];
            const uint32_t s1 = bridge_src1[idx];
            idx = s0 ^ ((0u - b15) & (s0 ^ s1));
        }
        BOBCAT_TB_EXP( 8u, 10u);
        BOBCAT_TB_STAY(13u, 23u, 604u);
        BOBCAT_TB_STAY(12u, 24u, 583u);
        BOBCAT_TB_EXP( 2u, 9u);
        BOBCAT_TB_STAY(10u, 12u, 421u);
        BOBCAT_TB_EXP(17u, 8u);
        BOBCAT_TB_EXP( 3u, 7u);
        BOBCAT_TB_STAY( 7u, 28u,  55u);
        BOBCAT_TB_EXP(18u, 6u);
        BOBCAT_TB_EXP(11u, 5u);
        out_bits_wire[26u] = static_cast<uint8_t>((idx >> 4u) & 1u);
        out_bits_wire[30u] = static_cast<uint8_t>((idx >> 3u) & 1u);
        out_bits_wire[16u] = static_cast<uint8_t>((idx >> 2u) & 1u);
        out_bits_wire[31u] = static_cast<uint8_t>((idx >> 1u) & 1u);
        out_bits_wire[ 7u] = static_cast<uint8_t>(idx & 1u);

        #undef BOBCAT_TB_EXP
        #undef BOBCAT_TB_STAY
        #undef BOBCAT_TB_CON
        #undef BOBCAT_TB_CON_LO
        (void)step_ops; (void)step_cur_sz; (void)step_nxt_sz; (void)step_delta; (void)order;
    } else {
        uint32_t idx = 0u;
        for (uint32_t rev = 0u; rev < 32u; ++rev) {
            const uint32_t t = 31u - rev;
            const uint8_t op = step_ops[t];
            uint32_t b = 0u;
            if (op == 0u) {
                const uint32_t csz = step_cur_sz[t];
                b = (idx >= csz) ? 1u : 0u;
                if (b != 0u) { idx -= csz; }
            } else if (op == 1u) {
                b = (sm[t * 32u + (idx >> 5u)] >> (idx & 31u)) & 1u;
                if (b != 0u) { idx ^= static_cast<uint32_t>(step_delta[t]); }
            } else if (op == 2u) {
                b = (sm[t * 32u + (idx >> 5u)] >> (idx & 31u)) & 1u;
                if (b != 0u) { idx += static_cast<uint32_t>(step_nxt_sz[t]); }
            } else {
                b = (sm[t * 32u + (idx >> 5u)] >> (idx & 31u)) & 1u;
                idx = (b == 0u) ? static_cast<uint32_t>(bridge_src0[idx])
                                : static_cast<uint32_t>(bridge_src1[idx]);
            }
            out_bits_wire[order[t]] = static_cast<uint8_t>(b);
            win_state[t] = static_cast<uint16_t>(idx);
        }
    }

    if constexpr (NeedSecond) {
        uint32_t prefix_u16[33];
        prefix_u16[0] = 0u;
        for (uint32_t t = 0u; t < 32u; ++t) {
            prefix_u16[t + 1u] = prefix_u16[t] +
                ((out_bits_wire[order[t]] == 0u) ? static_cast<uint32_t>(c0_arr[t])
                                                 : static_cast<uint32_t>(c1_arr[t]));
        }

        uint32_t best_sec_u16 = 0xFFFFFFFFu;
        uint32_t best_merge_t = 32u;
        uint32_t best_src_alt = 0u;
        uint8_t best_b_alt = 0u;

        for (uint32_t t = 0u; t < 32u; ++t) {
            const uint8_t op = step_ops[t];
            if (op == 0u) {
                continue;
            }
            const uint32_t dst = win_state[t + 1u];
            const uint32_t b_win = (sm[t * 32u + (dst >> 5u)] >> (dst & 31u)) & 1u;
            const uint32_t b_alt = 1u ^ b_win;
            uint32_t src_alt = 0u;
            if (op == 1u) {
                src_alt = (b_alt == 0u) ? dst : (dst ^ static_cast<uint32_t>(step_delta[t]));
            } else if (op == 2u) {
                src_alt = (b_alt == 0u) ? dst : (dst + static_cast<uint32_t>(step_nxt_sz[t]));
            } else {
                src_alt = (b_alt == 0u) ? static_cast<uint32_t>(bridge_src0[dst])
                                        : static_cast<uint32_t>(bridge_src1[dst]);
            }

            uint32_t fwd_src = 0u;
            if (t == 15u) {
                fwd_src = static_cast<uint32_t>(u16_base[kPoc32U16Off[14] + (src_alt & 1023u)]) +
                          ((src_alt >= 1024u) ? static_cast<uint32_t>(c1_arr[14])
                                              : static_cast<uint32_t>(c0_arr[14]));
            } else {
                fwd_src = static_cast<uint32_t>(u16_base[kPoc32U16Off[t] + src_alt]);
            }
            const uint32_t edge_alt = (b_alt == 0u) ? static_cast<uint32_t>(c0_arr[t])
                                                    : static_cast<uint32_t>(c1_arr[t]);
            const uint32_t suffix_win = best_u16 - prefix_u16[t + 1u];
            const uint32_t c_alt = fwd_src + edge_alt + suffix_win;
            if (c_alt < best_sec_u16) {
                best_sec_u16 = c_alt;
                best_merge_t = t;
                best_src_alt = src_alt;
                best_b_alt = static_cast<uint8_t>(b_alt);
            }
        }

        for (uint32_t i = 0u; i < 32u; ++i) {
            out_second_bits_wire[i] = out_bits_wire[i];
        }
        if (best_merge_t < 32u) {
            out_second_bits_wire[order[best_merge_t]] = best_b_alt;
            uint32_t s_idx = best_src_alt;
            for (uint32_t rev = 0u; rev < best_merge_t; ++rev) {
                const uint32_t t = best_merge_t - 1u - rev;
                const uint8_t op = step_ops[t];
                uint32_t b = 0u;
                if (op == 0u) {
                    const uint32_t csz = step_cur_sz[t];
                    b = (s_idx >= csz) ? 1u : 0u;
                    if (b != 0u) { s_idx -= csz; }
                } else if (op == 1u) {
                    b = (sm[t * 32u + (s_idx >> 5u)] >> (s_idx & 31u)) & 1u;
                    if (b != 0u) { s_idx ^= static_cast<uint32_t>(step_delta[t]); }
                } else if (op == 2u) {
                    b = (sm[t * 32u + (s_idx >> 5u)] >> (s_idx & 31u)) & 1u;
                    if (b != 0u) { s_idx += static_cast<uint32_t>(step_nxt_sz[t]); }
                } else {
                    b = (sm[t * 32u + (s_idx >> 5u)] >> (s_idx & 31u)) & 1u;
                    s_idx = (b == 0u) ? static_cast<uint32_t>(bridge_src0[s_idx])
                                      : static_cast<uint32_t>(bridge_src1[s_idx]);
                }
                out_second_bits_wire[order[t]] = static_cast<uint8_t>(b);
            }
        }
        *out_second_disagree_q8 = static_cast<int64_t>(best_sec_u16) << sh;
    }
    return true;
}

[[maybe_unused]] __attribute__((noinline)) static bool pocsag32_acs_avx512_k6(
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const int16_t *llr_q8,
    int32_t *fwd_layers,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8) noexcept {
    return pocsag32_acs_avx512_fast<false>(
        nullptr, nullptr, nullptr, nullptr, nullptr,
        bridge_src0, bridge_src1, llr_q8, fwd_layers,
        out_bits_wire, out_best_disagree_q8, nullptr, nullptr);
}

[[maybe_unused]] __attribute__((noinline)) static void syndrome_acs_avx512_generic(
    uint32_t n_steps,
    const uint8_t *order,
    const uint8_t *step_ops,
    const uint16_t *step_cur_sz,
    const uint16_t *step_nxt_sz,
    const uint16_t *step_delta,
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const uint32_t *cut_offsets,
    const int16_t *llr_q8,
    int32_t *fwd_layers,
    uint8_t *survivors,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8,
    uint8_t *out_second_bits_wire,
    int64_t *out_second_disagree_q8) noexcept {
    using namespace golay_kern;
    const __m512i iota16 = _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    const __m128i zeros16 = _mm_setzero_si128();
    const __m128i ones16 = _mm_set1_epi8(1);
    fwd_layers[0] = 0;

    for (uint32_t t = 0u; t < n_steps; ++t) {
        const int32_t ell = static_cast<int32_t>(llr_q8[order[t]]);
        const int32_t c0 = (ell < 0) ? -ell : 0;
        const int32_t c1 = (ell > 0) ? ell : 0;
        const __m512i vc0 = _mm512_set1_epi32(c0);
        const __m512i vc1 = _mm512_set1_epi32(c1);
        const int32_t *cur = fwd_layers + cut_offsets[t];
        int32_t *nxt = fwd_layers + cut_offsets[t + 1u];
        uint8_t *surv = survivors + cut_offsets[t + 1u];
        const uint8_t op = step_ops[t];
        const uint32_t cur_sz = step_cur_sz[t];
        const uint32_t nxt_sz = step_nxt_sz[t];

        if (op == 0u) {
            uint32_t i = 0u;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; i + 16u <= cur_sz; i += 16u) {
                const __m512i v = _mm512_load_si512(reinterpret_cast<const __m512i *>(cur + i));
                _mm512_store_si512(reinterpret_cast<__m512i *>(nxt + i), _mm512_add_epi32(v, vc0));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(surv + i), zeros16);
                _mm512_storeu_si512(reinterpret_cast<__m512i *>(nxt + cur_sz + i), _mm512_add_epi32(v, vc1));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(surv + cur_sz + i), ones16);
            }
            scalar_acs_expand_range(cur, nxt, surv, i, cur_sz, c0, c1);
        } else if (op == 1u) {
            const uint32_t delta = step_delta[t];
            if (nxt_sz < 16u) {
                scalar_acs_stay_range(cur, nxt, surv, 0u, nxt_sz, delta, c0, c1);
            } else {
                const uint32_t vec_xor = delta & ~15u;
                const __m512i perm = _mm512_xor_si512(iota16, _mm512_set1_epi32(static_cast<int32_t>(delta & 15u)));
                #if defined(__clang__)
                #pragma clang loop unroll(disable)
                #endif
                for (uint32_t i = 0u; i < nxt_sz; i += 16u) {
                    const __m512i v0 = _mm512_add_epi32(_mm512_load_si512(reinterpret_cast<const __m512i *>(cur + i)), vc0);
                    const __m512i raw1 = _mm512_load_si512(reinterpret_cast<const __m512i *>(cur + (i ^ vec_xor)));
                    const __m512i lane_word_1 = _mm512_add_epi32(_mm512_permutexvar_epi32(perm, raw1), vc1);
                    const __mmask16 pick1 = _mm512_cmpgt_epi32_mask(v0, lane_word_1);
                    const __m512i mn = _mm512_min_epi32(v0, lane_word_1);
                    _mm512_store_si512(reinterpret_cast<__m512i *>(nxt + i), mn);
                    const __m128i s16 = _mm_maskz_mov_epi8(pick1, ones16);
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(surv + i), s16);
                }
            }
        } else if (op == 2u) {
            uint32_t i = 0u;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; i + 16u <= nxt_sz; i += 16u) {
                const __m512i v0 = _mm512_add_epi32(_mm512_load_si512(reinterpret_cast<const __m512i *>(cur + i)), vc0);
                const __m512i lane_word_1 = _mm512_add_epi32(_mm512_loadu_si512(reinterpret_cast<const __m512i *>(cur + nxt_sz + i)), vc1);
                const __mmask16 pick1 = _mm512_cmpgt_epi32_mask(v0, lane_word_1);
                const __m512i mn = _mm512_min_epi32(v0, lane_word_1);
                _mm512_store_si512(reinterpret_cast<__m512i *>(nxt + i), mn);
                const __m128i s16 = _mm_maskz_mov_epi8(pick1, ones16);
                _mm_storeu_si128(reinterpret_cast<__m128i *>(surv + i), s16);
            }
            scalar_acs_contract_range(cur, nxt, surv, i, nxt_sz, c0, c1);
        } else {
            scalar_acs_bridge(cur, nxt, surv, nxt_sz, bridge_src0, bridge_src1, c0, c1);
        }
    }

    traceback_syndrome_acs(
        n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
        bridge_src0, bridge_src1, cut_offsets, fwd_layers, survivors,
        out_bits_wire, out_best_disagree_q8);
    if (out_second_bits_wire != nullptr && out_second_disagree_q8 != nullptr) {
        find_trellis_runner_up_s32(
            n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
            bridge_src0, bridge_src1, cut_offsets, llr_q8, fwd_layers, survivors,
            out_bits_wire, *out_best_disagree_q8, out_second_bits_wire, out_second_disagree_q8);
    }
}


[[maybe_unused]] static inline void syndrome_acs_avx512_core(
    uint32_t n_steps,
    const uint8_t *order,
    const uint8_t *step_ops,
    const uint16_t *step_cur_sz,
    const uint16_t *step_nxt_sz,
    const uint16_t *step_delta,
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const uint32_t *cut_offsets,
    const int16_t *llr_q8,
    int32_t *fwd_layers,
    uint8_t *survivors,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8,
    uint8_t *out_second_bits_wire,
    int64_t *out_second_disagree_q8) noexcept {
    if (BOBCAT_LIKELY(n_steps == 32u && step_cur_sz[15] == 2048u && step_nxt_sz[15] == 1024u &&
                         bridge_src0[0] == 0u && bridge_src1[0] == 1324u && step_delta[12] == 583u)) {
        const __m256i v_ord = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(order));
        const __m256i v_ops = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(step_ops));
        const __m256i d_ord = _mm256_xor_si256(v_ord, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(kPoc32OrderBytes)));
        const __m256i d_ops = _mm256_xor_si256(v_ops, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(kPoc32OpsBytes)));
        const __m256i d_any = _mm256_or_si256(d_ord, d_ops);
        if (BOBCAT_LIKELY(_mm256_testz_si256(d_any, d_any) != 0)) {
            if (out_second_bits_wire == nullptr) {
                if (BOBCAT_LIKELY(
                        pocsag32_acs_avx512_k6(
                            bridge_src0, bridge_src1, llr_q8, fwd_layers,
                            out_bits_wire, out_best_disagree_q8))) {
                    return;
                }
            } else if (out_second_disagree_q8 != nullptr) {
                if (BOBCAT_LIKELY(
                        pocsag32_acs_avx512_fast<true>(
                            order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
                            bridge_src0, bridge_src1, llr_q8, fwd_layers,
                            out_bits_wire, out_best_disagree_q8,
                            out_second_bits_wire, out_second_disagree_q8))) {
                    return;
                }
            }
        }
    }
    syndrome_acs_avx512_generic(
        n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
        bridge_src0, bridge_src1, cut_offsets, llr_q8, fwd_layers, survivors,
        out_bits_wire, out_best_disagree_q8, out_second_bits_wire, out_second_disagree_q8);
}


[[maybe_unused]] static inline int32_t p25_nid_propose_avx512_core(
    const int16_t *llr_q8_64,
    int32_t *scratch_tbin384,
    int32_t *out_nested_scores,
    int32_t *out_bmax_256) noexcept {
    const int32_t sum_abs = golay_kern::prep_p25_tbin(llr_q8_64, scratch_tbin384, false);
    const int32_t (*tbin)[16] = reinterpret_cast<const int32_t (*)[16]>(scratch_tbin384);

    if (out_bmax_256 != nullptr) {
        const __m512i neg_inf = _mm512_set1_epi32(-0x3fffffff);
        for (uint32_t b = 0u; b < 256u; b += 16u) {
            _mm512_store_si512(out_bmax_256 + b, neg_inf);
        }
    }

    auto perm_bin = [&](uint32_t g, uint8_t dm_g, uint32_t b) noexcept -> __m512i {
        const __m128i idx16 = _mm_xor_si128(
            _mm_load_si128(reinterpret_cast<const __m128i *>(bobcat::golay::kP25Nested.v_mask_u8[g] + b)),
            _mm_set1_epi8(static_cast<char>(dm_g)));
        return _mm512_permutexvar_epi32(_mm512_cvtepu8_epi32(idx16), _mm512_load_si512(tbin[g]));
    };

    auto fwht4_32 = [](__m512i &x0, __m512i &x1, __m512i &x2, __m512i &x3) noexcept {
        const __m512i s0 = _mm512_add_epi32(x0, x1);
        const __m512i d0 = _mm512_sub_epi32(x0, x1);
        const __m512i s1 = _mm512_add_epi32(x2, x3);
        const __m512i d1 = _mm512_sub_epi32(x2, x3);
        x0 = _mm512_add_epi32(s0, s1);
        x1 = _mm512_add_epi32(d0, d1);
        x2 = _mm512_sub_epi32(s0, s1);
        x3 = _mm512_sub_epi32(d0, d1);
    };

    for (uint32_t di = 0u; di < 7u; ++di) {
        const __m512i vc0 = _mm512_set1_epi32(golay_kern::p25_duid_zero_bias(llr_q8_64, di));
        const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];
        int32_t *base_di = out_nested_scores + di * 4096u;

        for (uint32_t b = 0u; b < 256u; b += 16u) {
            __m512i h0  = vc0;
            __m512i h1  = perm_bin(1u,  dm[1],  b);
            __m512i h2  = perm_bin(2u,  dm[2],  b);
            __m512i h3  = perm_bin(3u,  dm[3],  b);
            __m512i h4  = perm_bin(4u,  dm[4],  b);
            __m512i h5  = perm_bin(5u,  dm[5],  b);
            __m512i h6  = perm_bin(6u,  dm[6],  b);
            __m512i h7  = perm_bin(7u,  dm[7],  b);
            __m512i h8  = perm_bin(8u,  dm[8],  b);
            __m512i h9  = perm_bin(9u,  dm[9],  b);
            __m512i h10 = perm_bin(10u, dm[10], b);
            __m512i h11 = perm_bin(11u, dm[11], b);
            __m512i h12 = perm_bin(12u, dm[12], b);
            __m512i h13 = perm_bin(13u, dm[13], b);
            __m512i h14 = perm_bin(14u, dm[14], b);
            __m512i h15 = perm_bin(15u, dm[15], b);

            fwht4_32(h0,  h1,  h2,  h3);
            fwht4_32(h4,  h5,  h6,  h7);
            fwht4_32(h8,  h9,  h10, h11);
            fwht4_32(h12, h13, h14, h15);

            fwht4_32(h0, h4, h8,  h12);
            fwht4_32(h1, h5, h9,  h13);
            fwht4_32(h2, h6, h10, h14);
            fwht4_32(h3, h7, h11, h15);

            int32_t *dst_di = base_di + b;
            _mm512_store_si512(dst_di +  0u * 256u, h0);
            _mm512_store_si512(dst_di +  1u * 256u, h1);
            _mm512_store_si512(dst_di +  2u * 256u, h2);
            _mm512_store_si512(dst_di +  3u * 256u, h3);
            _mm512_store_si512(dst_di +  4u * 256u, h4);
            _mm512_store_si512(dst_di +  5u * 256u, h5);
            _mm512_store_si512(dst_di +  6u * 256u, h6);
            _mm512_store_si512(dst_di +  7u * 256u, h7);
            _mm512_store_si512(dst_di +  8u * 256u, h8);
            _mm512_store_si512(dst_di +  9u * 256u, h9);
            _mm512_store_si512(dst_di + 10u * 256u, h10);
            _mm512_store_si512(dst_di + 11u * 256u, h11);
            _mm512_store_si512(dst_di + 12u * 256u, h12);
            _mm512_store_si512(dst_di + 13u * 256u, h13);
            _mm512_store_si512(dst_di + 14u * 256u, h14);
            _mm512_store_si512(dst_di + 15u * 256u, h15);

            if (out_bmax_256 != nullptr) {
                const __m512i m0 = _mm512_max_epi32(_mm512_max_epi32(h0, h1), _mm512_max_epi32(h2, h3));
                const __m512i m1 = _mm512_max_epi32(_mm512_max_epi32(h4, h5), _mm512_max_epi32(h6, h7));
                const __m512i m2 = _mm512_max_epi32(_mm512_max_epi32(h8, h9), _mm512_max_epi32(h10, h11));
                const __m512i m3 = _mm512_max_epi32(_mm512_max_epi32(h12, h13), _mm512_max_epi32(h14, h15));
                const __m512i mm = _mm512_max_epi32(_mm512_max_epi32(m0, m1), _mm512_max_epi32(m2, m3));
                _mm512_store_si512(out_bmax_256 + b, _mm512_max_epi32(_mm512_load_si512(out_bmax_256 + b), mm));
            }
        }
    }
    return sum_abs;
}

[[maybe_unused]] __attribute__((noinline)) static uint64_t avx512_turyn_part512(
    const int32_t *lblk,
    int32_t h_anchor) noexcept {
    const __m512i vh = _mm512_set1_epi32(h_anchor);
    const __m512i m15 = _mm512_set1_epi32(15);
    const __m512i mask_hi24 = _mm512_set1_epi32(static_cast<int32_t>(0xFFFFFF00u));
    const __m512i m4095 = _mm512_set1_epi32(4095);
    const __m512i v2778 = _mm512_set1_epi32(2778);
    const __m512i v65536 = _mm512_set1_epi32(65536);
    const __m512i v7 = _mm512_set1_epi32(7);
    const __m512i lut_lo = _mm512_broadcast_i32x4(
        _mm_load_si128(reinterpret_cast<const __m128i *>(golay_kern::kTurynBlockExpCLo)));
    const __m512i lut_hi = _mm512_broadcast_i32x4(
        _mm_load_si128(reinterpret_cast<const __m128i *>(golay_kern::kTurynBlockExpCHi)));

    __m512i acc = _mm512_setzero_si512();
    for (uint32_t a = 0u; a < 8u; ++a) {
        const __m256i la256 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lblk + a * 8u));
        const __m512i la_v = _mm512_broadcast_i64x4(la256);
        for (uint32_t b = 0u; b < 8u; b += 2u) {
            const __m512i lb_v = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(lblk + 64u + b * 8u));
            const uint32_t c0 = a ^ b;
            const uint32_t c1 = a ^ (b + 1u);
            const __m256i lc0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lblk + 128u + c0 * 8u));
            const __m256i lc1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lblk + 128u + c1 * 8u));
            const __m512i lc_v = _mm512_inserti64x4(_mm512_castsi256_si512(lc0), lc1, 1);

            const __m512i t_sum = _mm512_add_epi32(_mm512_add_epi32(la_v, lb_v), lc_v);
            const __m512i d = _mm512_sub_epi32(vh, t_sum);
            const __m512i q = _mm512_srli_epi32(d, 16);
            const __m512i idx_a = _mm512_or_si512(_mm512_and_si512(_mm512_srli_epi32(d, 12), m15), mask_hi24);
            const __m512i r = _mm512_and_si512(d, m4095);
            const __m512i f_r = _mm512_sub_epi32(v65536, _mm512_srli_epi32(_mm512_mullo_epi32(r, v2778), 12));
            const __m512i c_lo = _mm512_shuffle_epi8(lut_lo, idx_a);
            const __m512i c_hi = _mm512_slli_epi32(_mm512_shuffle_epi8(lut_hi, idx_a), 8);
            const __m512i p_d = _mm512_mullo_epi32(_mm512_or_si512(c_lo, c_hi), f_r);
            const __m512i term = _mm512_srlv_epi32(p_d, _mm512_add_epi32(q, v7));
            acc = _mm512_add_epi32(acc, term);
        }
    }
    uint32_t lanes[16];
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(lanes), acc);
    uint64_t sum_y = 512ULL;
    for (uint32_t i = 0u; i < 16u; ++i) {
        sum_y += lanes[i];
    }
    return sum_y;
}

} // namespace BOBCAT_GOLAY_AVX512_NS
namespace golay_avx512 = BOBCAT_GOLAY_AVX512_NS;

#endif // BOBCAT_GOLAY_SHORT_KERNELS_AVX512_COMMON_HPP
