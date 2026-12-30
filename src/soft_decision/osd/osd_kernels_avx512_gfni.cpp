/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — OSD AVX-512+GFNI 64-lane nibble-LUT Gray-code kernel TU (zero ZMM spills, zero AVX512DQ)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <immintrin.h>
#include "osd/kernels.hpp"

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl,gfni"))), apply_to=function)
#endif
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

    [[gnu::noinline]] static uint32_t score_batch64_p8_fast(OsdNibbleWorkspace *nw) noexcept {
        alignas(64) static constexpr uint8_t kPairShuf[64] = {
            0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15,
            0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15,
            0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15,
            0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15
        };
        const __m512i v_ps = _mm512_load_si512(kPairShuf);
        const uint8_t *tb = nw->tile_bytes;

        const __m512i z0 = _mm512_shuffle_epi8(_mm512_loadu_si512(tb + 0u * 64u), v_ps);
        const __m512i z2 = _mm512_shuffle_epi8(_mm512_loadu_si512(tb + 2u * 64u), v_ps);
        const __m512i z4 = _mm512_shuffle_epi8(_mm512_loadu_si512(tb + 4u * 64u), v_ps);
        const __m512i z6 = _mm512_shuffle_epi8(_mm512_loadu_si512(tb + 6u * 64u), v_ps);

        const __m512i u02_ab = _mm512_shuffle_i64x2(z0, z2, 0x44);
        const __m512i u46_ab = _mm512_shuffle_i64x2(z4, z6, 0x44);
        const __m512i t0 = _mm512_shuffle_i64x2(u02_ab, u46_ab, 0x88);
        const __m512i t1 = _mm512_shuffle_i64x2(u02_ab, u46_ab, 0xDD);

        const __m512i u02_cd = _mm512_shuffle_i64x2(z0, z2, 0xEE);
        const __m512i u46_cd = _mm512_shuffle_i64x2(z4, z6, 0xEE);
        const __m512i t2 = _mm512_shuffle_i64x2(u02_cd, u46_cd, 0x88);
        const __m512i t3 = _mm512_shuffle_i64x2(u02_cd, u46_cd, 0xDD);

        const __m512i p01_lo = _mm512_unpacklo_epi16(t0, t1);
        const __m512i p01_hi = _mm512_unpackhi_epi16(t0, t1);
        const __m512i p23_lo = _mm512_unpacklo_epi16(t2, t3);
        const __m512i p23_hi = _mm512_unpackhi_epi16(t2, t3);

        const __m512i q03_01 = _mm512_unpacklo_epi32(p01_lo, p23_lo);
        const __m512i q03_23 = _mm512_unpackhi_epi32(p01_lo, p23_lo);
        const __m512i q03_45 = _mm512_unpacklo_epi32(p01_hi, p23_hi);
        const __m512i q03_67 = _mm512_unpackhi_epi32(p01_hi, p23_hi);

        const __m512i z1 = _mm512_shuffle_epi8(_mm512_loadu_si512(tb + 1u * 64u), v_ps);
        const __m512i z3 = _mm512_shuffle_epi8(_mm512_loadu_si512(tb + 3u * 64u), v_ps);
        const __m512i z5 = _mm512_shuffle_epi8(_mm512_loadu_si512(tb + 5u * 64u), v_ps);
        const __m512i z7 = _mm512_shuffle_epi8(_mm512_loadu_si512(tb + 7u * 64u), v_ps);

        const __m512i u13_ab = _mm512_shuffle_i64x2(z1, z3, 0x44);
        const __m512i u57_ab = _mm512_shuffle_i64x2(z5, z7, 0x44);
        const __m512i t4 = _mm512_shuffle_i64x2(u13_ab, u57_ab, 0x88);
        const __m512i t5 = _mm512_shuffle_i64x2(u13_ab, u57_ab, 0xDD);

        const __m512i u13_cd = _mm512_shuffle_i64x2(z1, z3, 0xEE);
        const __m512i u57_cd = _mm512_shuffle_i64x2(z5, z7, 0xEE);
        const __m512i t6 = _mm512_shuffle_i64x2(u13_cd, u57_cd, 0x88);
        const __m512i t7 = _mm512_shuffle_i64x2(u13_cd, u57_cd, 0xDD);

        const __m512i p45_lo = _mm512_unpacklo_epi16(t4, t5);
        const __m512i p45_hi = _mm512_unpackhi_epi16(t4, t5);
        const __m512i p67_lo = _mm512_unpacklo_epi16(t6, t7);
        const __m512i p67_hi = _mm512_unpackhi_epi16(t6, t7);

        const __m512i q47_01 = _mm512_unpacklo_epi32(p45_lo, p67_lo);
        const __m512i q47_23 = _mm512_unpackhi_epi32(p45_lo, p67_lo);
        const __m512i q47_45 = _mm512_unpacklo_epi32(p45_hi, p67_hi);
        const __m512i q47_67 = _mm512_unpackhi_epi32(p45_hi, p67_hi);

        _mm512_store_si512(nw->byte_T[0], _mm512_unpacklo_epi64(q03_01, q47_01));
        _mm512_store_si512(nw->byte_T[1], _mm512_unpackhi_epi64(q03_01, q47_01));
        _mm512_store_si512(nw->byte_T[2], _mm512_unpacklo_epi64(q03_23, q47_23));
        _mm512_store_si512(nw->byte_T[3], _mm512_unpackhi_epi64(q03_23, q47_23));
        _mm512_store_si512(nw->byte_T[4], _mm512_unpacklo_epi64(q03_45, q47_45));
        _mm512_store_si512(nw->byte_T[5], _mm512_unpackhi_epi64(q03_45, q47_45));
        _mm512_store_si512(nw->byte_T[6], _mm512_unpacklo_epi64(q03_67, q47_67));
        _mm512_store_si512(nw->byte_T[7], _mm512_unpackhi_epi64(q03_67, q47_67));
        __asm__ volatile("" ::: "memory");

        const __m512i m0f = set1_u8(0x0Fu);
        const __m512i m00ff = set1_u16(0x00FFu);
        __m512i acc0_ev = zero();
        __m512i acc0_od = zero();
        __m512i acc1_ev = zero();
        __m512i acc1_od = zero();

#if defined(__clang__)
#pragma clang loop unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
        for (uint32_t b = 0u; b < 8u; ++b) {
            const __m512i raw = _mm512_load_si512(nw->byte_T[b]);
            const __m512i lo_nib = bit_and(raw, m0f);
            const __m512i hi_nib = srli_byte4(raw, m0f);
            const uint32_t g0 = 2u * b;
            const uint32_t g1 = g0 + 1u;
            const __m512i v0_lo = lut16(nw->b0[g0], lo_nib);
            const __m512i v0_hi = lut16(nw->b0[g1], hi_nib);
            acc0_ev = add_u16(acc0_ev, add_u16(bit_and(v0_lo, m00ff), bit_and(v0_hi, m00ff)));
            acc0_od = add_u16(acc0_od, add_u16(srli_u16_8(v0_lo), srli_u16_8(v0_hi)));
            const __m512i v1_lo = lut16(nw->b1[g0], lo_nib);
            const __m512i v1_hi = lut16(nw->b1[g1], hi_nib);
            acc1_ev = add_u16(acc1_ev, add_u16(bit_and(v1_lo, m00ff), bit_and(v1_hi, m00ff)));
            acc1_od = add_u16(acc1_od, add_u16(srli_u16_8(v1_lo), srli_u16_8(v1_hi)));
        }

        const __m512i z = _mm512_setzero_si512();
        const __m512i p0_lo = _mm512_unpacklo_epi16(acc0_ev, acc0_od);
        const __m512i p0_hi = _mm512_unpackhi_epi16(acc0_ev, acc0_od);
        const __m512i p1_lo = _mm512_unpacklo_epi16(acc1_ev, acc1_od);
        const __m512i p1_hi = _mm512_unpackhi_epi16(acc1_ev, acc1_od);

        const __m512i u0 = _mm512_add_epi32(_mm512_unpacklo_epi16(p0_lo, z), _mm512_slli_epi32(_mm512_unpacklo_epi16(p1_lo, z), 8));
        const __m512i u1 = _mm512_add_epi32(_mm512_unpackhi_epi16(p0_lo, z), _mm512_slli_epi32(_mm512_unpackhi_epi16(p1_lo, z), 8));
        const __m512i u2 = _mm512_add_epi32(_mm512_unpacklo_epi16(p0_hi, z), _mm512_slli_epi32(_mm512_unpacklo_epi16(p1_hi, z), 8));
        const __m512i u3 = _mm512_add_epi32(_mm512_unpackhi_epi16(p0_hi, z), _mm512_slli_epi32(_mm512_unpackhi_epi16(p1_hi, z), 8));

        const __m512i t01_lo = _mm512_shuffle_i32x4(u0, u1, 0x44);
        const __m512i t23_lo = _mm512_shuffle_i32x4(u2, u3, 0x44);
        const __m512i t01_hi = _mm512_shuffle_i32x4(u0, u1, 0xEE);
        const __m512i t23_hi = _mm512_shuffle_i32x4(u2, u3, 0xEE);

        const __m512i r0 = _mm512_add_epi32(_mm512_loadu_si512(nw->piv_costs + 0u),  _mm512_shuffle_i32x4(t01_lo, t23_lo, 0x88));
        const __m512i r1 = _mm512_add_epi32(_mm512_loadu_si512(nw->piv_costs + 16u), _mm512_shuffle_i32x4(t01_lo, t23_lo, 0xDD));
        const __m512i r2 = _mm512_add_epi32(_mm512_loadu_si512(nw->piv_costs + 32u), _mm512_shuffle_i32x4(t01_hi, t23_hi, 0x88));
        const __m512i r3 = _mm512_add_epi32(_mm512_loadu_si512(nw->piv_costs + 48u), _mm512_shuffle_i32x4(t01_hi, t23_hi, 0xDD));

        _mm512_storeu_si512(nw->out_costs + 0u,  r0);
        _mm512_storeu_si512(nw->out_costs + 16u, r1);
        _mm512_storeu_si512(nw->out_costs + 32u, r2);
        _mm512_storeu_si512(nw->out_costs + 48u, r3);

        const __m512i m = _mm512_min_epu32(_mm512_min_epu32(r0, r1), _mm512_min_epu32(r2, r3));
        const __m256i m256 = _mm256_min_epu32(_mm512_castsi512_si256(m), _mm512_extracti64x4_epi64(m, 1));
        const __m128i m128 = _mm_min_epu32(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
        uint32_t tmp[4];
        _mm_storeu_si128(reinterpret_cast<__m128i *>(tmp), m128);
        uint32_t b = (tmp[0] < tmp[1]) ? tmp[0] : tmp[1];
        if (tmp[2] < b) b = tmp[2];
        if (tmp[3] < b) b = tmp[3];
        return b;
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
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_osd_kernels_avx512_gfni = int; }
