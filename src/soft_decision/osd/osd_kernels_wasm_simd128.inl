/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — OSD WebAssembly SIMD128 16-lane nibble-LUT Gray-code TU (zero FP ops)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <wasm_simd128.h>
#include "osd/kernels.hpp"

namespace bobcat::osd {

namespace k_wasm_simd128 {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 16u;
    using Vec = v128_t;

    static inline Vec zero() noexcept { return wasm_i8x16_const_splat(0); }
    static inline Vec set1_u8(uint8_t v) noexcept { return wasm_u8x16_splat(v); }
    static inline Vec set1_u16(uint16_t v) noexcept { return wasm_u16x8_splat(v); }
    static inline Vec loadu(const uint8_t *p) noexcept { return wasm_v128_load(p); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return wasm_v128_and(a, b); }
    static inline Vec srli_byte4(Vec a, Vec m0f) noexcept { return wasm_v128_and(wasm_u16x8_shr(a, 4), m0f); }
    static inline Vec lut16(const uint8_t *tbl, Vec idx) noexcept {
#if defined(BOBCAT_HAS_WASM_RELAXED_SIMD)
        return __builtin_wasm_relaxed_swizzle_i8x16(wasm_v128_load(tbl), idx);
#else
        return wasm_i8x16_swizzle(wasm_v128_load(tbl), idx);
#endif
    }
    static inline Vec add_u16(Vec a, Vec b) noexcept { return wasm_i16x8_add(a, b); }
    static inline Vec srli_u16_8(Vec a) noexcept { return wasm_u16x8_shr(a, 8); }

    static inline void swap_row80(uint64_t a[10], uint64_t b[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            const v128_t va = wasm_v128_load(a + off);
            const v128_t vb = wasm_v128_load(b + off);
            wasm_v128_store(a + off, vb);
            wasm_v128_store(b + off, va);
        }
    }

    static inline void copy_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            wasm_v128_store(dst + off, wasm_v128_load(src + off));
        }
    }

    static inline void mask_xor_row80(uint64_t dst[10], const uint64_t src[10], uint64_t m64) noexcept {
        const v128_t vm = wasm_u64x2_splat(m64);
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            wasm_v128_store(dst + off,
                wasm_v128_xor(wasm_v128_load(dst + off), wasm_v128_and(wasm_v128_load(src + off), vm)));
        }
    }

    static inline void copy_costs64(uint32_t dst[64], const uint32_t src[64]) noexcept {
        for (uint32_t off = 0u; off < 64u; off += 4u) {
            wasm_v128_store(dst + off, wasm_v128_load(src + off));
        }
    }

    static inline uint32_t min_costs64(const uint32_t c[64]) noexcept {
        v128_t acc = wasm_v128_load(c);
        for (uint32_t off = 4u; off < 64u; off += 4u) {
            acc = wasm_u32x4_min(acc, wasm_v128_load(c + off));
        }
        acc = wasm_u32x4_min(acc, wasm_i32x4_shuffle(acc, acc, 2, 3, 0, 1));
        acc = wasm_u32x4_min(acc, wasm_i32x4_shuffle(acc, acc, 1, 0, 3, 2));
        return wasm_u32x4_extract_lane(acc, 0);
    }

    static inline void xor_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            wasm_v128_store(dst + off, wasm_v128_xor(wasm_v128_load(dst + off), wasm_v128_load(src + off)));
        }
    }

    static inline void xor_row64(uint64_t dst[8], const uint64_t src[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            wasm_v128_store(dst + off, wasm_v128_xor(wasm_v128_load(dst + off), wasm_v128_load(src + off)));
        }
    }

    static inline void transpose8x8(
        const uint8_t *src, size_t src_stride, uint8_t *dst, size_t dst_stride) noexcept {
        const v128_t r0 = wasm_v128_load64_zero(src + 0u * src_stride);
        const v128_t r1 = wasm_v128_load64_zero(src + 1u * src_stride);
        const v128_t r2 = wasm_v128_load64_zero(src + 2u * src_stride);
        const v128_t r3 = wasm_v128_load64_zero(src + 3u * src_stride);
        const v128_t v01 = wasm_i8x16_shuffle(r0, r1, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
        const v128_t v23 = wasm_i8x16_shuffle(r2, r3, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
        const v128_t w0123_lo = wasm_i16x8_shuffle(v01, v23, 0,8, 1,9, 2,10, 3,11);
        const v128_t w0123_hi = wasm_i16x8_shuffle(v01, v23, 4,12, 5,13, 6,14, 7,15);

        const v128_t r4 = wasm_v128_load64_zero(src + 4u * src_stride);
        const v128_t r5 = wasm_v128_load64_zero(src + 5u * src_stride);
        const v128_t r6 = wasm_v128_load64_zero(src + 6u * src_stride);
        const v128_t r7 = wasm_v128_load64_zero(src + 7u * src_stride);
        const v128_t v45 = wasm_i8x16_shuffle(r4, r5, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
        const v128_t v67 = wasm_i8x16_shuffle(r6, r7, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
        const v128_t w4567_lo = wasm_i16x8_shuffle(v45, v67, 0,8, 1,9, 2,10, 3,11);
        const v128_t w4567_hi = wasm_i16x8_shuffle(v45, v67, 4,12, 5,13, 6,14, 7,15);

        const v128_t c01 = wasm_i32x4_shuffle(w0123_lo, w4567_lo, 0,4, 1,5);
        const v128_t c23 = wasm_i32x4_shuffle(w0123_lo, w4567_lo, 2,6, 3,7);
        const v128_t c45 = wasm_i32x4_shuffle(w0123_hi, w4567_hi, 0,4, 1,5);
        const v128_t c67 = wasm_i32x4_shuffle(w0123_hi, w4567_hi, 2,6, 3,7);

        wasm_v128_store64_lane(dst + 0u * dst_stride, c01, 0);
        wasm_v128_store64_lane(dst + 1u * dst_stride, c01, 1);
        wasm_v128_store64_lane(dst + 2u * dst_stride, c23, 0);
        wasm_v128_store64_lane(dst + 3u * dst_stride, c23, 1);
        wasm_v128_store64_lane(dst + 4u * dst_stride, c45, 0);
        wasm_v128_store64_lane(dst + 5u * dst_stride, c45, 1);
        wasm_v128_store64_lane(dst + 6u * dst_stride, c67, 0);
        wasm_v128_store64_lane(dst + 7u * dst_stride, c67, 1);
    }

    static inline void swap_row32(uint64_t a[4], uint64_t b[4]) noexcept {
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            const v128_t va = wasm_v128_load(a + off);
            const v128_t vb = wasm_v128_load(b + off);
            wasm_v128_store(a + off, vb);
            wasm_v128_store(b + off, va);
        }
    }
    static inline void copy_row32(uint64_t d[4], const uint64_t s[4]) noexcept {
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            wasm_v128_store(d + off, wasm_v128_load(s + off));
        }
    }
    static inline void mask_xor_row32(uint64_t d[4], const uint64_t s[4], uint64_t m64) noexcept {
        const v128_t vm = wasm_u64x2_splat(m64);
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            wasm_v128_store(d + off,
                wasm_v128_xor(wasm_v128_load(d + off), wasm_v128_and(wasm_v128_load(s + off), vm)));
        }
    }
    static inline void swap_row64(uint64_t a[8], uint64_t b[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            const v128_t va = wasm_v128_load(a + off);
            const v128_t vb = wasm_v128_load(b + off);
            wasm_v128_store(a + off, vb);
            wasm_v128_store(b + off, va);
        }
    }
    static inline void copy_row64(uint64_t d[8], const uint64_t s[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            wasm_v128_store(d + off, wasm_v128_load(s + off));
        }
    }
    static inline void mask_xor_row64(uint64_t d[8], const uint64_t s[8], uint64_t m64) noexcept {
        const v128_t vm = wasm_u64x2_splat(m64);
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            wasm_v128_store(d + off,
                wasm_v128_xor(wasm_v128_load(d + off), wasm_v128_and(wasm_v128_load(s + off), vm)));
        }
    }

    static inline void store_combined_u32(
        uint32_t *dst, const uint32_t *piv, Vec lo_e, Vec lo_o, Vec hi_e, Vec hi_o) noexcept {
        const Vec weights = wasm_i16x8_const(1, 256, 1, 256, 1, 256, 1, 256);
        const Vec even0 = wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(lo_e, hi_e, 0,8, 1,9, 2,10, 3,11), weights);
        const Vec even1 = wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(lo_e, hi_e, 4,12, 5,13, 6,14, 7,15), weights);
        const Vec odd0  = wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(lo_o, hi_o, 0,8, 1,9, 2,10, 3,11), weights);
        const Vec odd1  = wasm_i32x4_dot_i16x8(wasm_i16x8_shuffle(lo_o, hi_o, 4,12, 5,13, 6,14, 7,15), weights);
        wasm_v128_store(dst +  0u, wasm_i32x4_add(wasm_v128_load(piv +  0u), wasm_i32x4_shuffle(even0, odd0, 0,4, 1,5)));
        wasm_v128_store(dst +  4u, wasm_i32x4_add(wasm_v128_load(piv +  4u), wasm_i32x4_shuffle(even0, odd0, 2,6, 3,7)));
        wasm_v128_store(dst +  8u, wasm_i32x4_add(wasm_v128_load(piv +  8u), wasm_i32x4_shuffle(even1, odd1, 0,4, 1,5)));
        wasm_v128_store(dst + 12u, wasm_i32x4_add(wasm_v128_load(piv + 12u), wasm_i32x4_shuffle(even1, odd1, 2,6, 3,7)));
    }

    static inline void add_ev_od_u16_to_u32(uint32_t *dst, Vec ev, Vec od, uint32_t shift_bits) noexcept {
        const v128_t p0_7 = wasm_i16x8_shuffle(ev, od, 0,8, 1,9, 2,10, 3,11);
        const v128_t p8_15 = wasm_i16x8_shuffle(ev, od, 4,12, 5,13, 6,14, 7,15);
        v128_t c0 = wasm_u32x4_extend_low_u16x8(p0_7);
        v128_t c1 = wasm_u32x4_extend_high_u16x8(p0_7);
        v128_t c2 = wasm_u32x4_extend_low_u16x8(p8_15);
        v128_t c3 = wasm_u32x4_extend_high_u16x8(p8_15);
        if (shift_bits == 8u) {
            c0 = wasm_i32x4_shl(c0, 8);
            c1 = wasm_i32x4_shl(c1, 8);
            c2 = wasm_i32x4_shl(c2, 8);
            c3 = wasm_i32x4_shl(c3, 8);
        } else if (shift_bits == 16u) {
            c0 = wasm_i32x4_shl(c0, 16);
            c1 = wasm_i32x4_shl(c1, 16);
            c2 = wasm_i32x4_shl(c2, 16);
            c3 = wasm_i32x4_shl(c3, 16);
        }
        wasm_v128_store(dst +  0u, wasm_i32x4_add(wasm_v128_load(dst +  0u), c0));
        wasm_v128_store(dst +  4u, wasm_i32x4_add(wasm_v128_load(dst +  4u), c1));
        wasm_v128_store(dst +  8u, wasm_i32x4_add(wasm_v128_load(dst +  8u), c2));
        wasm_v128_store(dst + 12u, wasm_i32x4_add(wasm_v128_load(dst + 12u), c3));
    }
};

#include "osd/kernels/osd_common.inl"

constexpr OsdKernelSet kSet = {
    BOBCAT_ISA_WASM_SIMD128,
    &mrip_reduce_impl,
    &encode_uG_impl,
    &tep_score_batch64_impl,
};

} // namespace
} // namespace k_wasm_simd128

const OsdKernelSet &osd_kernels_wasm_simd128() noexcept {
    return k_wasm_simd128::kSet;
}

} // namespace bobcat::osd
