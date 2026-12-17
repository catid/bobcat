/*
 * Bobcat (BOBCAT_1.0) — OSD AVX-512+GFNI 64-lane nibble-LUT Gray-code kernel TU (zero ZMM spills, zero AVX512DQ)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <immintrin.h>
#include "osd/kernels.hpp"

namespace bobcat::osd {

namespace k_avx512_gfni {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 64u;
    using Vec = __m512i;

    static inline Vec zero() noexcept { return _mm512_setzero_si512(); }
    static inline Vec set1_u8(uint8_t v) noexcept { return _mm512_set1_epi8(static_cast<char>(v)); }
    static inline Vec set1_u16(uint16_t v) noexcept { return _mm512_set1_epi16(static_cast<short>(v)); }
    static inline Vec loadu(const uint8_t *p) noexcept { return _mm512_loadu_si512(p); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return _mm512_and_si512(a, b); }
    static inline Vec srli_byte4(Vec a, Vec m0f) noexcept { return _mm512_and_si512(_mm512_srli_epi16(a, 4), m0f); }
    static inline Vec lut16(const uint8_t *tbl, Vec idx) noexcept {
        const __m128i t128 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(tbl));
        return _mm512_shuffle_epi8(_mm512_broadcast_i32x4(t128), idx);
    }
    static inline Vec add_u16(Vec a, Vec b) noexcept { return _mm512_add_epi16(a, b); }
    static inline Vec srli_u16_8(Vec a) noexcept { return _mm512_srli_epi16(a, 8); }

    static inline void swap_row80(uint64_t a[10], uint64_t b[10]) noexcept {
        const __m512i a0 = _mm512_loadu_si512(a);
        const __m512i b0 = _mm512_loadu_si512(b);
        const __m128i a1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + 8u));
        const __m128i b1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + 8u));
        _mm512_storeu_si512(a, b0);
        _mm512_storeu_si512(b, a0);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(a + 8u), b1);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(b + 8u), a1);
    }

    static inline void copy_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        _mm512_storeu_si512(dst, _mm512_loadu_si512(src));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8u), _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 8u)));
    }

    static inline void mask_xor_row80(uint64_t dst[10], const uint64_t src[10], uint64_t m64) noexcept {
        const __m512i vm = _mm512_set1_epi64(static_cast<long long>(m64));
        const __m128i vm128 = _mm512_castsi512_si128(vm);
        _mm512_storeu_si512(dst, _mm512_xor_si512(_mm512_loadu_si512(dst), _mm512_and_si512(_mm512_loadu_si512(src), vm)));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8u),
            _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 8u)),
                          _mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 8u)), vm128)));
    }

    static inline void copy_costs64(uint32_t dst[64], const uint32_t src[64]) noexcept {
        _mm512_storeu_si512(dst + 0u,  _mm512_loadu_si512(src + 0u));
        _mm512_storeu_si512(dst + 16u, _mm512_loadu_si512(src + 16u));
        _mm512_storeu_si512(dst + 32u, _mm512_loadu_si512(src + 32u));
        _mm512_storeu_si512(dst + 48u, _mm512_loadu_si512(src + 48u));
    }

    static inline uint32_t min_costs64(const uint32_t c[64]) noexcept {
        const __m512i m01 = _mm512_min_epu32(_mm512_loadu_si512(c + 0u),  _mm512_loadu_si512(c + 16u));
        const __m512i m23 = _mm512_min_epu32(_mm512_loadu_si512(c + 32u), _mm512_loadu_si512(c + 48u));
        const __m512i m = _mm512_min_epu32(m01, m23);
        const __m256i m256 = _mm256_min_epu32(_mm512_castsi512_si256(m), _mm512_extracti64x4_epi64(m, 1));
        const __m128i m128 = _mm_min_epu32(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
        uint32_t tmp[4];
        _mm_storeu_si128(reinterpret_cast<__m128i *>(tmp), m128);
        uint32_t b = (tmp[0] < tmp[1]) ? tmp[0] : tmp[1];
        if (tmp[2] < b) b = tmp[2];
        if (tmp[3] < b) b = tmp[3];
        return b;
    }

    static inline void xor_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        _mm512_storeu_si512(dst, _mm512_xor_si512(_mm512_loadu_si512(dst), _mm512_loadu_si512(src)));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8u),
            _mm_xor_si128(
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 8u)),
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 8u))));
    }

    static inline void xor_row64(uint64_t dst[8], const uint64_t src[8]) noexcept {
        _mm512_storeu_si512(dst, _mm512_xor_si512(_mm512_loadu_si512(dst), _mm512_loadu_si512(src)));
    }

    static inline void transpose8x8(
        const uint8_t *src, size_t src_stride, uint8_t *dst, size_t dst_stride) noexcept {
        const __m128i r0 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + 0u * src_stride));
        const __m128i r1 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + 1u * src_stride));
        const __m128i r2 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + 2u * src_stride));
        const __m128i r3 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + 3u * src_stride));
        const __m128i v01 = _mm_unpacklo_epi8(r0, r1);
        const __m128i v23 = _mm_unpacklo_epi8(r2, r3);
        const __m128i w0123_lo = _mm_unpacklo_epi16(v01, v23);
        const __m128i w0123_hi = _mm_unpackhi_epi16(v01, v23);

        const __m128i r4 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + 4u * src_stride));
        const __m128i r5 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + 5u * src_stride));
        const __m128i r6 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + 6u * src_stride));
        const __m128i r7 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(src + 7u * src_stride));
        const __m128i v45 = _mm_unpacklo_epi8(r4, r5);
        const __m128i v67 = _mm_unpacklo_epi8(r6, r7);
        const __m128i w4567_lo = _mm_unpacklo_epi16(v45, v67);
        const __m128i w4567_hi = _mm_unpackhi_epi16(v45, v67);

        const __m128i c01 = _mm_unpacklo_epi32(w0123_lo, w4567_lo);
        const __m128i c23 = _mm_unpackhi_epi32(w0123_lo, w4567_lo);
        const __m128i c45 = _mm_unpacklo_epi32(w0123_hi, w4567_hi);
        const __m128i c67 = _mm_unpackhi_epi32(w0123_hi, w4567_hi);

        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 0u * dst_stride), c01);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 1u * dst_stride), _mm_srli_si128(c01, 8));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 2u * dst_stride), c23);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 3u * dst_stride), _mm_srli_si128(c23, 8));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 4u * dst_stride), c45);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 5u * dst_stride), _mm_srli_si128(c45, 8));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 6u * dst_stride), c67);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 7u * dst_stride), _mm_srli_si128(c67, 8));
    }

    static inline void swap_row32(uint64_t a[4], uint64_t b[4]) noexcept {
        const __m256i va = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a));
        const __m256i vb = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a), vb);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(b), va);
    }
    static inline void copy_row32(uint64_t d[4], const uint64_t s[4]) noexcept {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(d), _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s)));
    }
    static inline void mask_xor_row32(uint64_t d[4], const uint64_t s[4], uint64_t m64) noexcept {
        const __m256i vm = _mm256_set1_epi64x(static_cast<long long>(m64));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(d),
            _mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(d)),
                             _mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(s)), vm)));
    }
    static inline void swap_row64(uint64_t a[8], uint64_t b[8]) noexcept {
        const __m512i va = _mm512_loadu_si512(a);
        const __m512i vb = _mm512_loadu_si512(b);
        _mm512_storeu_si512(a, vb);
        _mm512_storeu_si512(b, va);
    }
    static inline void copy_row64(uint64_t d[8], const uint64_t s[8]) noexcept {
        _mm512_storeu_si512(d, _mm512_loadu_si512(s));
    }
    static inline void mask_xor_row64(uint64_t d[8], const uint64_t s[8], uint64_t m64) noexcept {
        const __m512i vm = _mm512_set1_epi64(static_cast<long long>(m64));
        _mm512_storeu_si512(d, _mm512_xor_si512(_mm512_loadu_si512(d), _mm512_and_si512(_mm512_loadu_si512(s), vm)));
    }
    static inline void store_combined_u32(
        uint32_t *dst, const uint32_t *piv, Vec ev0, Vec od0, Vec ev1, Vec od1) noexcept {
        const __m512i z = _mm512_setzero_si512();
        const __m512i p0_lo = _mm512_unpacklo_epi16(ev0, od0);
        const __m512i p0_hi = _mm512_unpackhi_epi16(ev0, od0);
        const __m512i p1_lo = _mm512_unpacklo_epi16(ev1, od1);
        const __m512i p1_hi = _mm512_unpackhi_epi16(ev1, od1);

        const __m512i u0 = _mm512_add_epi32(_mm512_unpacklo_epi16(p0_lo, z), _mm512_slli_epi32(_mm512_unpacklo_epi16(p1_lo, z), 8));
        const __m512i u1 = _mm512_add_epi32(_mm512_unpackhi_epi16(p0_lo, z), _mm512_slli_epi32(_mm512_unpackhi_epi16(p1_lo, z), 8));
        const __m512i u2 = _mm512_add_epi32(_mm512_unpacklo_epi16(p0_hi, z), _mm512_slli_epi32(_mm512_unpacklo_epi16(p1_hi, z), 8));
        const __m512i u3 = _mm512_add_epi32(_mm512_unpackhi_epi16(p0_hi, z), _mm512_slli_epi32(_mm512_unpackhi_epi16(p1_hi, z), 8));

        const __m512i t01_lo = _mm512_shuffle_i32x4(u0, u1, 0x44);
        const __m512i t23_lo = _mm512_shuffle_i32x4(u2, u3, 0x44);
        const __m512i t01_hi = _mm512_shuffle_i32x4(u0, u1, 0xEE);
        const __m512i t23_hi = _mm512_shuffle_i32x4(u2, u3, 0xEE);

        _mm512_storeu_si512(dst + 0u,  _mm512_add_epi32(_mm512_loadu_si512(piv + 0u),  _mm512_shuffle_i32x4(t01_lo, t23_lo, 0x88)));
        _mm512_storeu_si512(dst + 16u, _mm512_add_epi32(_mm512_loadu_si512(piv + 16u), _mm512_shuffle_i32x4(t01_lo, t23_lo, 0xDD)));
        _mm512_storeu_si512(dst + 32u, _mm512_add_epi32(_mm512_loadu_si512(piv + 32u), _mm512_shuffle_i32x4(t01_hi, t23_hi, 0x88)));
        _mm512_storeu_si512(dst + 48u, _mm512_add_epi32(_mm512_loadu_si512(piv + 48u), _mm512_shuffle_i32x4(t01_hi, t23_hi, 0xDD)));
    }

    static inline void add_ev_od_u16_to_u32(uint32_t *dst, Vec ev, Vec od, uint32_t shift_bits) noexcept {
        const __m512i z = _mm512_setzero_si512();
        const __m512i p_lo = _mm512_unpacklo_epi16(ev, od);
        const __m512i p_hi = _mm512_unpackhi_epi16(ev, od);
        const __m512i u0 = _mm512_unpacklo_epi16(p_lo, z);
        const __m512i u1 = _mm512_unpackhi_epi16(p_lo, z);
        const __m512i u2 = _mm512_unpacklo_epi16(p_hi, z);
        const __m512i u3 = _mm512_unpackhi_epi16(p_hi, z);

        const __m512i t01_lo = _mm512_shuffle_i32x4(u0, u1, 0x44);
        const __m512i t23_lo = _mm512_shuffle_i32x4(u2, u3, 0x44);
        const __m512i t01_hi = _mm512_shuffle_i32x4(u0, u1, 0xEE);
        const __m512i t23_hi = _mm512_shuffle_i32x4(u2, u3, 0xEE);

        __m512i c0 = _mm512_shuffle_i32x4(t01_lo, t23_lo, 0x88);
        __m512i c1 = _mm512_shuffle_i32x4(t01_lo, t23_lo, 0xDD);
        __m512i c2 = _mm512_shuffle_i32x4(t01_hi, t23_hi, 0x88);
        __m512i c3 = _mm512_shuffle_i32x4(t01_hi, t23_hi, 0xDD);

        if (shift_bits == 8u) {
            c0 = _mm512_slli_epi32(c0, 8);
            c1 = _mm512_slli_epi32(c1, 8);
            c2 = _mm512_slli_epi32(c2, 8);
            c3 = _mm512_slli_epi32(c3, 8);
        } else if (shift_bits == 16u) {
            c0 = _mm512_slli_epi32(c0, 16);
            c1 = _mm512_slli_epi32(c1, 16);
            c2 = _mm512_slli_epi32(c2, 16);
            c3 = _mm512_slli_epi32(c3, 16);
        }

        _mm512_storeu_si512(dst + 0u,  _mm512_add_epi32(_mm512_loadu_si512(dst + 0u),  c0));
        _mm512_storeu_si512(dst + 16u, _mm512_add_epi32(_mm512_loadu_si512(dst + 16u), c1));
        _mm512_storeu_si512(dst + 32u, _mm512_add_epi32(_mm512_loadu_si512(dst + 32u), c2));
        _mm512_storeu_si512(dst + 48u, _mm512_add_epi32(_mm512_loadu_si512(dst + 48u), c3));
    }
};

#include "osd/kernels/osd_common.inl"

constexpr OsdKernelSet kSet = {
    BOBCAT_ISA_AVX512_GFNI,
    &mrip_reduce_impl,
    &encode_uG_impl,
    &tep_score_batch64_impl,
};

} // namespace
} // namespace k_avx512_gfni

const OsdKernelSet &osd_kernels_avx512_gfni() noexcept {
    return k_avx512_gfni::kSet;
}

} // namespace bobcat::osd
