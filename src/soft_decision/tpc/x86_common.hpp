/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Parameterized x86 SIMD kernels for Rectangular TPC (SSSE3 / AVX2 / AVX-512 / GFNI)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_TPC_X86_COMMON_HPP
#define BOBCAT_TPC_X86_COMMON_HPP

#include "tpc/kernels_common.hpp"
#include <immintrin.h>

namespace bobcat::tpc::x86_detail {

// 15-instruction 8x8 MSB-first bit-block transpose via _mm_movemask_epi8 + _mm_add_epi8
static BOBCAT_TPC_FORCEINLINE void sse2_transpose_8x8_msb(
    const uint8_t *src, size_t src_stride,
    uint8_t *dst, size_t dst_stride) noexcept {
    __m128i v = _mm_set_epi8(
        0, 0, 0, 0, 0, 0, 0, 0,
        static_cast<char>(src[0u * src_stride]),
        static_cast<char>(src[1u * src_stride]),
        static_cast<char>(src[2u * src_stride]),
        static_cast<char>(src[3u * src_stride]),
        static_cast<char>(src[4u * src_stride]),
        static_cast<char>(src[5u * src_stride]),
        static_cast<char>(src[6u * src_stride]),
        static_cast<char>(src[7u * src_stride]));
    for (uint32_t c = 0u; c < 8u; ++c) {
        dst[c * dst_stride] = static_cast<uint8_t>(_mm_movemask_epi8(v) & 0xFF);
        v = _mm_add_epi8(v, v);
    }
}

static BOBCAT_TPC_FORCEINLINE void sse2_transpose_8x8_i16(
    const int16_t *src, size_t src_stride,
    int16_t *dst, size_t dst_stride) noexcept {
    const __m128i r0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 0u * src_stride));
    const __m128i r1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 1u * src_stride));
    const __m128i r2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 2u * src_stride));
    const __m128i r3 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 3u * src_stride));
    const __m128i r4 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 4u * src_stride));
    const __m128i r5 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 5u * src_stride));
    const __m128i r6 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 6u * src_stride));
    const __m128i r7 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 7u * src_stride));

    const __m128i a0 = _mm_unpacklo_epi16(r0, r1);
    const __m128i a1 = _mm_unpackhi_epi16(r0, r1);
    const __m128i a2 = _mm_unpacklo_epi16(r2, r3);
    const __m128i a3 = _mm_unpackhi_epi16(r2, r3);
    const __m128i a4 = _mm_unpacklo_epi16(r4, r5);
    const __m128i a5 = _mm_unpackhi_epi16(r4, r5);
    const __m128i a6 = _mm_unpacklo_epi16(r6, r7);
    const __m128i a7 = _mm_unpackhi_epi16(r6, r7);

    const __m128i b0 = _mm_unpacklo_epi32(a0, a2);
    const __m128i b1 = _mm_unpackhi_epi32(a0, a2);
    const __m128i b2 = _mm_unpacklo_epi32(a1, a3);
    const __m128i b3 = _mm_unpackhi_epi32(a1, a3);
    const __m128i b4 = _mm_unpacklo_epi32(a4, a6);
    const __m128i b5 = _mm_unpackhi_epi32(a4, a6);
    const __m128i b6 = _mm_unpacklo_epi32(a5, a7);
    const __m128i b7 = _mm_unpackhi_epi32(a5, a7);

    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 0u * dst_stride), _mm_unpacklo_epi64(b0, b4));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 1u * dst_stride), _mm_unpackhi_epi64(b0, b4));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 2u * dst_stride), _mm_unpacklo_epi64(b1, b5));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 3u * dst_stride), _mm_unpackhi_epi64(b1, b5));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 4u * dst_stride), _mm_unpacklo_epi64(b2, b6));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 5u * dst_stride), _mm_unpackhi_epi64(b2, b6));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 6u * dst_stride), _mm_unpacklo_epi64(b3, b7));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 7u * dst_stride), _mm_unpackhi_epi64(b3, b7));
}

static BOBCAT_TPC_FORCEINLINE void merge_sorted_min4_m128i(
    __m128i &a0, __m128i &a1, __m128i &a2, __m128i &a3,
    __m128i b0, __m128i b1, __m128i b2, __m128i b3) noexcept {
    __m128i v = b0;
    __m128i t = _mm_min_epi16(v, a0); v = _mm_max_epi16(v, a0); a0 = t;
    t = _mm_min_epi16(v, a1); v = _mm_max_epi16(v, a1); a1 = t;
    t = _mm_min_epi16(v, a2); v = _mm_max_epi16(v, a2); a2 = t;
    a3 = _mm_min_epi16(v, a3);

    v = b1;
    t = _mm_min_epi16(v, a1); v = _mm_max_epi16(v, a1); a1 = t;
    t = _mm_min_epi16(v, a2); v = _mm_max_epi16(v, a2); a2 = t;
    a3 = _mm_min_epi16(v, a3);

    v = b2;
    t = _mm_min_epi16(v, a2); v = _mm_max_epi16(v, a2); a2 = t;
    a3 = _mm_min_epi16(v, a3);

    a3 = _mm_min_epi16(b3, a3);
}

static BOBCAT_TPC_FORCEINLINE void finish_sorted_min4_m128i(
    __m128i a0, __m128i a1, __m128i a2, __m128i a3,
    int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
    merge_sorted_min4_m128i(
        a0, a1, a2, a3,
        _mm_srli_si128(a0, 8), _mm_srli_si128(a1, 8), _mm_srli_si128(a2, 8), _mm_srli_si128(a3, 8));
    merge_sorted_min4_m128i(
        a0, a1, a2, a3,
        _mm_srli_si128(a0, 4), _mm_srli_si128(a1, 4), _mm_srli_si128(a2, 4), _mm_srli_si128(a3, 4));
    merge_sorted_min4_m128i(
        a0, a1, a2, a3,
        _mm_srli_si128(a0, 2), _mm_srli_si128(a1, 2), _mm_srli_si128(a2, 2), _mm_srli_si128(a3, 2));
    k0 = static_cast<int16_t>(_mm_extract_epi16(a0, 0));
    k1 = static_cast<int16_t>(_mm_extract_epi16(a1, 0));
    k2 = static_cast<int16_t>(_mm_extract_epi16(a2, 0));
    k3 = static_cast<int16_t>(_mm_extract_epi16(a3, 0));
}

static BOBCAT_TPC_FORCEINLINE uint8_t pack_sign_msb8_m128i(__m128i lin8) noexcept {
    // Lane 0 -> bit 7 (MSB), ..., lane 7 -> bit 0 (LSB)
    const __m128i neg = _mm_srai_epi16(lin8, 15);
    const __m128i rev_shuf = _mm_set_epi8(
        -1, -1, -1, -1, -1, -1, -1, -1,
        0, 2, 4, 6, 8, 10, 12, 14);
    const __m128i packed = _mm_shuffle_epi8(neg, rev_shuf);
    return static_cast<uint8_t>(_mm_movemask_epi8(packed) & 0xFF);
}

static BOBCAT_TPC_FORCEINLINE __m128i unpack_sign_msb8_m128i(uint8_t hb) noexcept {
    const __m128i bvec = _mm_set1_epi16(static_cast<int16_t>(hb));
    const __m128i masks = _mm_set_epi16(0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80);
    return _mm_cmpeq_epi16(_mm_and_si128(bvec, masks), masks);
}

} // namespace bobcat::tpc::x86_detail

#endif // BOBCAT_TPC_X86_COMMON_HPP
