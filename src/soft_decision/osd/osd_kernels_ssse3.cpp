/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — OSD SSSE3 16-lane nibble-LUT Gray-code kernel TU (zero SSE4.1/VEX leaks)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <tmmintrin.h>
#include "osd/kernels.hpp"

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif
namespace bobcat::osd {

namespace k_ssse3 {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 16u;
    using Vec = __m128i;

    static inline Vec zero() noexcept { return _mm_setzero_si128(); }
    static inline Vec set1_u8(uint8_t v) noexcept { return _mm_set1_epi8(static_cast<char>(v)); }
    static inline Vec set1_u16(uint16_t v) noexcept { return _mm_set1_epi16(static_cast<short>(v)); }
    static inline Vec loadu(const uint8_t *p) noexcept { return _mm_loadu_si128(reinterpret_cast<const __m128i *>(p)); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return _mm_and_si128(a, b); }
    static inline Vec srli_byte4(Vec a, Vec m0f) noexcept { return _mm_and_si128(_mm_srli_epi16(a, 4), m0f); }
    static inline Vec lut16(const uint8_t *tbl, Vec idx) noexcept {
        return _mm_shuffle_epi8(loadu(tbl), idx);
    }
    static inline Vec add_u16(Vec a, Vec b) noexcept { return _mm_add_epi16(a, b); }
    static inline Vec srli_u16_8(Vec a) noexcept { return _mm_srli_epi16(a, 8); }

    static inline void swap_row80(uint64_t a[10], uint64_t b[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            const __m128i va = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + off));
            const __m128i vb = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + off));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(a + off), vb);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(b + off), va);
        }
    }

    static inline void copy_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + off),
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + off)));
        }
    }

    static inline void mask_xor_row80(uint64_t dst[10], const uint64_t src[10], uint64_t m64) noexcept {
        const __m128i vm = _mm_set1_epi64x(static_cast<long long>(m64));
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            const __m128i vd = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + off));
            const __m128i vs = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + off));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + off), _mm_xor_si128(vd, _mm_and_si128(vs, vm)));
        }
    }

    static inline uint32_t min_costs64(const uint32_t c[64]) noexcept {
        __m128i acc = _mm_loadu_si128(reinterpret_cast<const __m128i *>(c));
        for (uint32_t off = 4u; off < 64u; off += 4u) {
            const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(c + off));
            const __m128i gt = _mm_cmpgt_epi32(acc, v);
            acc = _mm_or_si128(_mm_and_si128(gt, v), _mm_andnot_si128(gt, acc));
        }
        uint32_t tmp[4];
        _mm_storeu_si128(reinterpret_cast<__m128i *>(tmp), acc);
        uint32_t b = (tmp[0] < tmp[1]) ? tmp[0] : tmp[1];
        if (tmp[2] < b) b = tmp[2];
        if (tmp[3] < b) b = tmp[3];
        return b;
    }

    static inline void xor_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            const __m128i vd = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + off));
            const __m128i vs = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + off));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + off), _mm_xor_si128(vd, vs));
        }
    }

    static inline void xor_row64(uint64_t dst[8], const uint64_t src[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            const __m128i vd = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + off));
            const __m128i vs = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + off));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + off), _mm_xor_si128(vd, vs));
        }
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
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            const __m128i va = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + off));
            const __m128i vb = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + off));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(a + off), vb);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(b + off), va);
        }
    }
    static inline void copy_row32(uint64_t d[4], const uint64_t s[4]) noexcept {
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(d + off), _mm_loadu_si128(reinterpret_cast<const __m128i *>(s + off)));
        }
    }
    static inline void mask_xor_row32(uint64_t d[4], const uint64_t s[4], uint64_t m64) noexcept {
        const __m128i vm = _mm_set1_epi64x(static_cast<long long>(m64));
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(d + off),
                _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(d + off)),
                              _mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(s + off)), vm)));
        }
    }
    static inline void swap_row64(uint64_t a[8], uint64_t b[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            const __m128i va = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + off));
            const __m128i vb = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + off));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(a + off), vb);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(b + off), va);
        }
    }
    static inline void copy_row64(uint64_t d[8], const uint64_t s[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(d + off), _mm_loadu_si128(reinterpret_cast<const __m128i *>(s + off)));
        }
    }
    static inline void mask_xor_row64(uint64_t d[8], const uint64_t s[8], uint64_t m64) noexcept {
        const __m128i vm = _mm_set1_epi64x(static_cast<long long>(m64));
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(d + off),
                _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(d + off)),
                              _mm_and_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(s + off)), vm)));
        }
    }
    // Unpack before adding. Each unsigned pair sums to at most 510.
    // The two accumulators hold contiguous halves of a stripe.
    static inline void add_pair(Vec &first, Vec &last, Vec a, Vec b) noexcept {
        const Vec unit = _mm_set1_epi8(1);
        first = _mm_add_epi16(first, _mm_maddubs_epi16(_mm_unpacklo_epi8(a, b), unit));
        last = _mm_add_epi16(last, _mm_maddubs_epi16(_mm_unpackhi_epi8(a, b), unit));
    }

    static inline void store_combined_u32(
        uint32_t *dst, const uint32_t *piv, Vec a0, Vec b0, Vec a1, Vec b1) noexcept {
        // Each sum fits a signed word before applying its base-256 weight.
        const auto store = [dst, piv](unsigned index, Vec pair) noexcept {
            const Vec base = _mm_loadu_si128(reinterpret_cast<const Vec *>(piv + index));
            const Vec cost = _mm_madd_epi16(pair, _mm_set1_epi32(0x01000001));
            _mm_storeu_si128(reinterpret_cast<Vec *>(dst + index), _mm_add_epi32(base, cost));
        };
        store(0, _mm_unpacklo_epi16(a0, a1));
        store(4, _mm_unpackhi_epi16(a0, a1));
        store(8, _mm_unpacklo_epi16(b0, b1));
        store(12, _mm_unpackhi_epi16(b0, b1));
    }

    static inline void add_ev_od_u16_to_u32(uint32_t *dst, Vec ev, Vec od, uint32_t shift_bits) noexcept {
        const __m128i z = _mm_setzero_si128();
        const __m128i p0_7 = _mm_unpacklo_epi16(ev, od);
        const __m128i p8_15 = _mm_unpackhi_epi16(ev, od);
        __m128i c0 = _mm_unpacklo_epi16(p0_7, z);
        __m128i c1 = _mm_unpackhi_epi16(p0_7, z);
        __m128i c2 = _mm_unpacklo_epi16(p8_15, z);
        __m128i c3 = _mm_unpackhi_epi16(p8_15, z);
        if (shift_bits == 8u) {
            c0 = _mm_slli_epi32(c0, 8);
            c1 = _mm_slli_epi32(c1, 8);
            c2 = _mm_slli_epi32(c2, 8);
            c3 = _mm_slli_epi32(c3, 8);
        } else if (shift_bits == 16u) {
            c0 = _mm_slli_epi32(c0, 16);
            c1 = _mm_slli_epi32(c1, 16);
            c2 = _mm_slli_epi32(c2, 16);
            c3 = _mm_slli_epi32(c3, 16);
        }
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 0u),
            _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 0u)), c0));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 4u),
            _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 4u)), c1));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8u),
            _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 8u)), c2));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 12u),
            _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + 12u)), c3));
    }
};

#include "osd/kernels/osd_common.inl"

constexpr OsdKernelSet kSet = {
    BOBCAT_ISA_SSSE3,
    &mrip_reduce_impl,
    &encode_uG_impl,
    &tep_score_batch64_impl,
};

} // namespace
} // namespace k_ssse3

const OsdKernelSet &osd_kernels_ssse3() noexcept {
    return k_ssse3::kSet;
}

} // namespace bobcat::osd
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_osd_kernels_ssse3 = int; }
