/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared 32-lane OSD kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

struct Backend {
    static constexpr size_t kVecBytes = 32u;
    using Vec = __m256i;

    static inline Vec zero() noexcept { return _mm256_setzero_si256(); }
    static inline Vec set1_u8(uint8_t v) noexcept { return _mm256_set1_epi8(static_cast<char>(v)); }
    static inline Vec set1_u16(uint16_t v) noexcept { return _mm256_set1_epi16(static_cast<short>(v)); }
    static inline Vec loadu(const uint8_t *p) noexcept { return _mm256_loadu_si256(reinterpret_cast<const __m256i *>(p)); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return _mm256_and_si256(a, b); }
    static inline Vec srli_byte4(Vec a, Vec m0f) noexcept { return _mm256_and_si256(_mm256_srli_epi16(a, 4), m0f); }
    static inline Vec lut16(const uint8_t *tbl, Vec idx) noexcept {
        const __m128i t128 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(tbl));
        return _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(t128), idx);
    }
    static inline Vec add_u16(Vec a, Vec b) noexcept { return _mm256_add_epi16(a, b); }
    static inline Vec srli_u16_8(Vec a) noexcept { return _mm256_srli_epi16(a, 8); }

    static inline void swap_row80(uint64_t a[10], uint64_t b[10]) noexcept {
        const __m256i a0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + 0u));
        const __m256i b0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + 0u));
        const __m256i a1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + 4u));
        const __m256i b1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + 4u));
        const __m128i a2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + 8u));
        const __m128i b2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + 8u));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a + 0u), b0);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(b + 0u), a0);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a + 4u), b1);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(b + 4u), a1);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(a + 8u), b2);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(b + 8u), a2);
    }

    static inline void copy_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 0u), _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 0u)));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 4u), _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 4u)));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8u), _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 8u)));
    }

    static inline void mask_xor_row80(uint64_t dst[10], const uint64_t src[10], uint64_t m64) noexcept {
        const __m256i vm = _mm256_set1_epi64x(static_cast<long long>(m64));
        const __m128i vm128 = _mm256_castsi256_si128(vm);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 0u),
            _mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 0u)),
                             _mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 0u)), vm)));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 4u),
            _mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 4u)),
                             _mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 4u)), vm)));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8u),
            _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 8u)),
                          _mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 8u)), vm128)));
    }

    static inline uint32_t min_costs64(const uint32_t c[64]) noexcept {
        __m256i acc = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(c));
        for (uint32_t off = 8u; off < 64u; off += 8u) {
            acc = _mm256_min_epu32(acc, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(c + off)));
        }
        const __m128i m128 = _mm_min_epu32(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
        uint32_t tmp[4];
        _mm_storeu_si128(reinterpret_cast<__m128i *>(tmp), m128);
        uint32_t b = (tmp[0] < tmp[1]) ? tmp[0] : tmp[1];
        if (tmp[2] < b) b = tmp[2];
        if (tmp[3] < b) b = tmp[3];
        return b;
    }

    static inline void xor_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 0u),
            _mm256_xor_si256(
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 0u)),
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 0u))));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 4u),
            _mm256_xor_si256(
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 4u)),
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 4u))));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8u),
            _mm_xor_si128(
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 8u)),
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 8u))));
    }

    static inline void xor_row64(uint64_t dst[8], const uint64_t src[8]) noexcept {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 0u),
            _mm256_xor_si256(
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 0u)),
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 0u))));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 4u),
            _mm256_xor_si256(
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 4u)),
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 4u))));
    }

    // Each 128-bit lane transposes 16 adjacent eight-byte proposals.
    // Interleaving pairs of rows in each lane produces natural proposal order.
    static inline void transpose32x8(OsdNibbleWorkspace *nw, uint32_t first) noexcept {
        const auto *src = nw->tile_bytes + first * 8u;
        const auto rows = [src](uint32_t index) noexcept {
            const auto *p = src + 8u * index;
            const __m256i xy = _mm256_loadu2_m128i(reinterpret_cast<const __m128i *>(p + 128u),
                                                   reinterpret_cast<const __m128i *>(p));
            const __m128i pairs = _mm_setr_epi8(0, 8, 1, 9, 2, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15);
            return _mm256_shuffle_epi8(xy, _mm256_broadcastsi128_si256(pairs));
        };
        const auto group = [nw, first](uint32_t byte, __m256i a, __m256i b) noexcept {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(nw->byte_T[byte] + first),
                                _mm256_unpacklo_epi64(a, b));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(nw->byte_T[byte + 1u] + first),
                                _mm256_unpackhi_epi64(a, b));
        };
        const auto quartets = [&group](uint32_t byte, __m256i a, __m256i b, __m256i c, __m256i d) noexcept {
            group(byte, _mm256_unpacklo_epi32(a, b), _mm256_unpacklo_epi32(c, d));
            group(byte + 2u, _mm256_unpackhi_epi32(a, b), _mm256_unpackhi_epi32(c, d));
        };
        const auto a = rows(0), b = rows(2), c = rows(4), d = rows(6);
        const auto e = rows(8), f = rows(10), g = rows(12), h = rows(14);
        quartets(0, _mm256_unpacklo_epi16(a, b), _mm256_unpacklo_epi16(c, d), _mm256_unpacklo_epi16(e, f),
                 _mm256_unpacklo_epi16(g, h));
        quartets(4, _mm256_unpackhi_epi16(a, b), _mm256_unpackhi_epi16(c, d), _mm256_unpackhi_epi16(e, f),
                 _mm256_unpackhi_epi16(g, h));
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
        const __m256i a0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + 0u));
        const __m256i b0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + 0u));
        const __m256i a1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + 4u));
        const __m256i b1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + 4u));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a + 0u), b0);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(b + 0u), a0);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a + 4u), b1);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(b + 4u), a1);
    }
    static inline void copy_row64(uint64_t d[8], const uint64_t s[8]) noexcept {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(d + 0u), _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0u)));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(d + 4u), _mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 4u)));
    }
    static inline void mask_xor_row64(uint64_t d[8], const uint64_t s[8], uint64_t m64) noexcept {
        const __m256i vm = _mm256_set1_epi64x(static_cast<long long>(m64));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(d + 0u),
            _mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(d + 0u)),
                             _mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 0u)), vm)));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(d + 4u),
            _mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(d + 4u)),
                             _mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(s + 4u)), vm)));
    }
    static inline void store_combined_u32(
        uint32_t *dst, const uint32_t *piv, Vec ev0, Vec od0, Vec ev1, Vec od1) noexcept {
        const __m256i z = _mm256_setzero_si256();
        const __m256i p0_lo = _mm256_unpacklo_epi16(ev0, od0);
        const __m256i p0_hi = _mm256_unpackhi_epi16(ev0, od0);
        const __m256i p1_lo = _mm256_unpacklo_epi16(ev1, od1);
        const __m256i p1_hi = _mm256_unpackhi_epi16(ev1, od1);

        const __m256i a0 = _mm256_add_epi32(_mm256_unpacklo_epi16(p0_lo, z), _mm256_slli_epi32(_mm256_unpacklo_epi16(p1_lo, z), 8));
        const __m256i a1 = _mm256_add_epi32(_mm256_unpackhi_epi16(p0_lo, z), _mm256_slli_epi32(_mm256_unpackhi_epi16(p1_lo, z), 8));
        const __m256i a2 = _mm256_add_epi32(_mm256_unpacklo_epi16(p0_hi, z), _mm256_slli_epi32(_mm256_unpacklo_epi16(p1_hi, z), 8));
        const __m256i a3 = _mm256_add_epi32(_mm256_unpackhi_epi16(p0_hi, z), _mm256_slli_epi32(_mm256_unpackhi_epi16(p1_hi, z), 8));

        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 0u),
            _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(piv + 0u)), _mm256_permute2x128_si256(a0, a1, 0x20)));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 8u),
            _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(piv + 8u)), _mm256_permute2x128_si256(a2, a3, 0x20)));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 16u),
            _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(piv + 16u)), _mm256_permute2x128_si256(a0, a1, 0x31)));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 24u),
            _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(piv + 24u)), _mm256_permute2x128_si256(a2, a3, 0x31)));
    }

    static inline void add_ev_od_u16_to_u32(uint32_t *dst, Vec ev, Vec od, uint32_t shift_bits) noexcept {
        const __m256i z = _mm256_setzero_si256();
        const __m256i p_lo = _mm256_unpacklo_epi16(ev, od);
        const __m256i p_hi = _mm256_unpackhi_epi16(ev, od);
        const __m256i u0 = _mm256_unpacklo_epi16(p_lo, z);
        const __m256i u1 = _mm256_unpackhi_epi16(p_lo, z);
        const __m256i u2 = _mm256_unpacklo_epi16(p_hi, z);
        const __m256i u3 = _mm256_unpackhi_epi16(p_hi, z);
        __m256i c0 = _mm256_permute2x128_si256(u0, u1, 0x20);
        __m256i c1 = _mm256_permute2x128_si256(u2, u3, 0x20);
        __m256i c2 = _mm256_permute2x128_si256(u0, u1, 0x31);
        __m256i c3 = _mm256_permute2x128_si256(u2, u3, 0x31);
        if (shift_bits == 8u) {
            c0 = _mm256_slli_epi32(c0, 8);
            c1 = _mm256_slli_epi32(c1, 8);
            c2 = _mm256_slli_epi32(c2, 8);
            c3 = _mm256_slli_epi32(c3, 8);
        } else if (shift_bits == 16u) {
            c0 = _mm256_slli_epi32(c0, 16);
            c1 = _mm256_slli_epi32(c1, 16);
            c2 = _mm256_slli_epi32(c2, 16);
            c3 = _mm256_slli_epi32(c3, 16);
        }
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 0u),
            _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 0u)), c0));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 8u),
            _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 8u)), c1));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 16u),
            _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 16u)), c2));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 24u),
            _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst + 24u)), c3));
    }
};
