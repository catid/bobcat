namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — OSD baseline ARMv8.0-A NEON 16-lane nibble-LUT Gray-code TU (zero crypto/SVE/Q-spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <arm_neon.h>
#include "osd/kernels.hpp"

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes,dotprod,sha3"))), apply_to=function)
#endif

namespace bobcat::osd {

namespace k_neon_sha3 {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 16u;
    using Vec = uint8x16_t;

    static inline Vec zero() noexcept { return vdupq_n_u8(0u); }
    static inline Vec set1_u8(uint8_t v) noexcept { return vdupq_n_u8(v); }
    static inline Vec set1_u16(uint16_t v) noexcept { return vreinterpretq_u8_u16(vdupq_n_u16(v)); }
    static inline Vec loadu(const uint8_t *p) noexcept { return vld1q_u8(p); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return vandq_u8(a, b); }
    static inline Vec srli_byte4(Vec a, Vec) noexcept { return vshrq_n_u8(a, 4); }
    static inline Vec lut16(const uint8_t *tbl, Vec idx) noexcept {
        return vqtbl1q_u8(vld1q_u8(tbl), idx);
    }
    static inline Vec add_u16(Vec a, Vec b) noexcept {
        return vreinterpretq_u8_u16(vaddq_u16(vreinterpretq_u16_u8(a), vreinterpretq_u16_u8(b)));
    }
    static inline Vec srli_u16_8(Vec a) noexcept {
        return vreinterpretq_u8_u16(vshrq_n_u16(vreinterpretq_u16_u8(a), 8));
    }

    static inline void swap_row80(uint64_t a[10], uint64_t b[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            const uint8x16_t va = vld1q_u8(reinterpret_cast<const uint8_t *>(a + off));
            const uint8x16_t vb = vld1q_u8(reinterpret_cast<const uint8_t *>(b + off));
            vst1q_u8(reinterpret_cast<uint8_t *>(a + off), vb);
            vst1q_u8(reinterpret_cast<uint8_t *>(b + off), va);
        }
    }

    static inline void copy_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            vst1q_u8(reinterpret_cast<uint8_t *>(dst + off), vld1q_u8(reinterpret_cast<const uint8_t *>(src + off)));
        }
    }

    static inline void mask_xor_row80(uint64_t dst[10], const uint64_t src[10], uint64_t m64) noexcept {
        // FEAT_SHA3 BCAX: vd ^ (vs & ~vm_inv) == vd ^ (vs & m64) in 1 instruction
        const uint8x16_t vm_inv = vreinterpretq_u8_u64(vdupq_n_u64(~m64));
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            const uint8x16_t vd = vld1q_u8(reinterpret_cast<const uint8_t *>(dst + off));
            const uint8x16_t vs = vld1q_u8(reinterpret_cast<const uint8_t *>(src + off));
            vst1q_u8(reinterpret_cast<uint8_t *>(dst + off), vbcaxq_u8(vd, vs, vm_inv));
        }
    }

    static inline void copy_costs64(uint32_t dst[64], const uint32_t src[64]) noexcept {
        for (uint32_t off = 0u; off < 64u; off += 4u) {
            vst1q_u32(dst + off, vld1q_u32(src + off));
        }
    }

    static inline uint32_t min_costs64(const uint32_t c[64]) noexcept {
        uint32x4_t acc = vld1q_u32(c);
        for (uint32_t off = 4u; off < 64u; off += 4u) {
            acc = vminq_u32(acc, vld1q_u32(c + off));
        }
        return vminvq_u32(acc);
    }

    static inline void xor_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        for (uint32_t off = 0u; off < 10u; off += 2u) {
            const uint8x16_t vd = vld1q_u8(reinterpret_cast<const uint8_t *>(dst + off));
            const uint8x16_t vs = vld1q_u8(reinterpret_cast<const uint8_t *>(src + off));
            vst1q_u8(reinterpret_cast<uint8_t *>(dst + off), veorq_u8(vd, vs));
        }
    }

    static inline void xor_row64(uint64_t dst[8], const uint64_t src[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            const uint8x16_t vd = vld1q_u8(reinterpret_cast<const uint8_t *>(dst + off));
            const uint8x16_t vs = vld1q_u8(reinterpret_cast<const uint8_t *>(src + off));
            vst1q_u8(reinterpret_cast<uint8_t *>(dst + off), veorq_u8(vd, vs));
        }
    }

    static inline void transpose8x8(
        const uint8_t *src, size_t src_stride, uint8_t *dst, size_t dst_stride) noexcept {
        const uint8x8_t z8 = vdup_n_u8(0u);
        const uint8x16_t r0 = vcombine_u8(vld1_u8(src + 0u * src_stride), z8);
        const uint8x16_t r1 = vcombine_u8(vld1_u8(src + 1u * src_stride), z8);
        const uint8x16_t r2 = vcombine_u8(vld1_u8(src + 2u * src_stride), z8);
        const uint8x16_t r3 = vcombine_u8(vld1_u8(src + 3u * src_stride), z8);
        const uint16x8_t v01 = vreinterpretq_u16_u8(vzip1q_u8(r0, r1));
        const uint16x8_t v23 = vreinterpretq_u16_u8(vzip1q_u8(r2, r3));
        const uint32x4_t w0123_lo = vreinterpretq_u32_u16(vzip1q_u16(v01, v23));
        const uint32x4_t w0123_hi = vreinterpretq_u32_u16(vzip2q_u16(v01, v23));

        const uint8x16_t r4 = vcombine_u8(vld1_u8(src + 4u * src_stride), z8);
        const uint8x16_t r5 = vcombine_u8(vld1_u8(src + 5u * src_stride), z8);
        const uint8x16_t r6 = vcombine_u8(vld1_u8(src + 6u * src_stride), z8);
        const uint8x16_t r7 = vcombine_u8(vld1_u8(src + 7u * src_stride), z8);
        const uint16x8_t v45 = vreinterpretq_u16_u8(vzip1q_u8(r4, r5));
        const uint16x8_t v67 = vreinterpretq_u16_u8(vzip1q_u8(r6, r7));
        const uint32x4_t w4567_lo = vreinterpretq_u32_u16(vzip1q_u16(v45, v67));
        const uint32x4_t w4567_hi = vreinterpretq_u32_u16(vzip2q_u16(v45, v67));

        const uint8x16_t c01 = vreinterpretq_u8_u32(vzip1q_u32(w0123_lo, w4567_lo));
        const uint8x16_t c23 = vreinterpretq_u8_u32(vzip2q_u32(w0123_lo, w4567_lo));
        const uint8x16_t c45 = vreinterpretq_u8_u32(vzip1q_u32(w0123_hi, w4567_hi));
        const uint8x16_t c67 = vreinterpretq_u8_u32(vzip2q_u32(w0123_hi, w4567_hi));

        vst1_u8(dst + 0u * dst_stride, vget_low_u8(c01));
        vst1_u8(dst + 1u * dst_stride, vget_high_u8(c01));
        vst1_u8(dst + 2u * dst_stride, vget_low_u8(c23));
        vst1_u8(dst + 3u * dst_stride, vget_high_u8(c23));
        vst1_u8(dst + 4u * dst_stride, vget_low_u8(c45));
        vst1_u8(dst + 5u * dst_stride, vget_high_u8(c45));
        vst1_u8(dst + 6u * dst_stride, vget_low_u8(c67));
        vst1_u8(dst + 7u * dst_stride, vget_high_u8(c67));
    }

    static inline void swap_row32(uint64_t a[4], uint64_t b[4]) noexcept {
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            const uint8x16_t va = vld1q_u8(reinterpret_cast<const uint8_t *>(a + off));
            const uint8x16_t vb = vld1q_u8(reinterpret_cast<const uint8_t *>(b + off));
            vst1q_u8(reinterpret_cast<uint8_t *>(a + off), vb);
            vst1q_u8(reinterpret_cast<uint8_t *>(b + off), va);
        }
    }
    static inline void copy_row32(uint64_t d[4], const uint64_t s[4]) noexcept {
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            vst1q_u8(reinterpret_cast<uint8_t *>(d + off), vld1q_u8(reinterpret_cast<const uint8_t *>(s + off)));
        }
    }
    static inline void mask_xor_row32(uint64_t d[4], const uint64_t s[4], uint64_t m64) noexcept {
        const uint8x16_t vm_inv = vreinterpretq_u8_u64(vdupq_n_u64(~m64));
        for (uint32_t off = 0u; off < 4u; off += 2u) {
            vst1q_u8(reinterpret_cast<uint8_t *>(d + off),
                vbcaxq_u8(vld1q_u8(reinterpret_cast<const uint8_t *>(d + off)),
                          vld1q_u8(reinterpret_cast<const uint8_t *>(s + off)), vm_inv));
        }
    }
    static inline void swap_row64(uint64_t a[8], uint64_t b[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            const uint8x16_t va = vld1q_u8(reinterpret_cast<const uint8_t *>(a + off));
            const uint8x16_t vb = vld1q_u8(reinterpret_cast<const uint8_t *>(b + off));
            vst1q_u8(reinterpret_cast<uint8_t *>(a + off), vb);
            vst1q_u8(reinterpret_cast<uint8_t *>(b + off), va);
        }
    }
    static inline void copy_row64(uint64_t d[8], const uint64_t s[8]) noexcept {
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            vst1q_u8(reinterpret_cast<uint8_t *>(d + off), vld1q_u8(reinterpret_cast<const uint8_t *>(s + off)));
        }
    }
    static inline void mask_xor_row64(uint64_t d[8], const uint64_t s[8], uint64_t m64) noexcept {
        const uint8x16_t vm_inv = vreinterpretq_u8_u64(vdupq_n_u64(~m64));
        for (uint32_t off = 0u; off < 8u; off += 2u) {
            vst1q_u8(reinterpret_cast<uint8_t *>(d + off),
                vbcaxq_u8(vld1q_u8(reinterpret_cast<const uint8_t *>(d + off)),
                          vld1q_u8(reinterpret_cast<const uint8_t *>(s + off)), vm_inv));
        }
    }
    static inline void store_combined_u32(
        uint32_t *dst, const uint32_t *piv, Vec ev0, Vec od0, Vec ev1, Vec od1) noexcept {
        // Fuse the pivot cost into each output, avoiding a separate copy.
        const uint16x8_t l0 = vzip1q_u16(vreinterpretq_u16_u8(ev0), vreinterpretq_u16_u8(od0));
        const uint16x8_t l1 = vzip2q_u16(vreinterpretq_u16_u8(ev0), vreinterpretq_u16_u8(od0));
        const uint16x8_t h0 = vzip1q_u16(vreinterpretq_u16_u8(ev1), vreinterpretq_u16_u8(od1));
        const uint16x8_t h1 = vzip2q_u16(vreinterpretq_u16_u8(ev1), vreinterpretq_u16_u8(od1));
        store_eight(dst, piv, l0, h0);
        store_eight(dst + 8, piv + 8, l1, h1);
    }

    static inline void store_eight(
        uint32_t *dst, const uint32_t *piv, uint16x8_t lo, uint16x8_t hi) noexcept {
        const uint32x4_t a = vaddw_u16(vld1q_u32(piv), vget_low_u16(lo));
        const uint32x4_t b = vaddw_high_u16(vld1q_u32(piv + 4), lo);
        vst1q_u32(dst, vaddq_u32(a, vshll_n_u16(vget_low_u16(hi), 8)));
        vst1q_u32(dst + 4, vaddq_u32(b, vshll_high_n_u16(hi, 8)));
    }

    static inline void add_ev_od_u16_to_u32(uint32_t *dst, Vec ev, Vec od, uint32_t shift_bits) noexcept {
        const uint16x8_t ev16 = vreinterpretq_u16_u8(ev);
        const uint16x8_t od16 = vreinterpretq_u16_u8(od);
        const uint16x8_t z16 = vdupq_n_u16(0u);
        const uint16x8_t p0_7 = vzip1q_u16(ev16, od16);
        const uint16x8_t p8_15 = vzip2q_u16(ev16, od16);
        uint32x4_t c0 = vreinterpretq_u32_u16(vzip1q_u16(p0_7, z16));
        uint32x4_t c1 = vreinterpretq_u32_u16(vzip2q_u16(p0_7, z16));
        uint32x4_t c2 = vreinterpretq_u32_u16(vzip1q_u16(p8_15, z16));
        uint32x4_t c3 = vreinterpretq_u32_u16(vzip2q_u16(p8_15, z16));
        if (shift_bits == 8u) {
            c0 = vshlq_n_u32(c0, 8);
            c1 = vshlq_n_u32(c1, 8);
            c2 = vshlq_n_u32(c2, 8);
            c3 = vshlq_n_u32(c3, 8);
        } else if (shift_bits == 16u) {
            c0 = vshlq_n_u32(c0, 16);
            c1 = vshlq_n_u32(c1, 16);
            c2 = vshlq_n_u32(c2, 16);
            c3 = vshlq_n_u32(c3, 16);
        }
        vst1q_u32(dst + 0u,  vaddq_u32(vld1q_u32(dst + 0u),  c0));
        vst1q_u32(dst + 4u,  vaddq_u32(vld1q_u32(dst + 4u),  c1));
        vst1q_u32(dst + 8u,  vaddq_u32(vld1q_u32(dst + 8u),  c2));
        vst1q_u32(dst + 12u, vaddq_u32(vld1q_u32(dst + 12u), c3));
    }
};

#include "osd/kernels/osd_common.inl"

static inline void osd_udot_add4(
    uint32x4_t &a0, uint32x4_t &a1, uint32x4_t &a2, uint32x4_t &a3,
    uint8x16_t c0, uint8x16_t c1, uint8x16_t c2, uint8x16_t c3, uint8x16_t ones) noexcept {
    const uint16x8_t z01_lo = vreinterpretq_u16_u8(vzip1q_u8(c0, c1));
    const uint16x8_t z23_lo = vreinterpretq_u16_u8(vzip1q_u8(c2, c3));
    const uint16x8_t z01_hi = vreinterpretq_u16_u8(vzip2q_u8(c0, c1));
    const uint16x8_t z23_hi = vreinterpretq_u16_u8(vzip2q_u8(c2, c3));
    a0 = vdotq_u32(a0, vreinterpretq_u8_u16(vzip1q_u16(z01_lo, z23_lo)), ones);
    a1 = vdotq_u32(a1, vreinterpretq_u8_u16(vzip2q_u16(z01_lo, z23_lo)), ones);
    a2 = vdotq_u32(a2, vreinterpretq_u8_u16(vzip1q_u16(z01_hi, z23_hi)), ones);
    a3 = vdotq_u32(a3, vreinterpretq_u8_u16(vzip2q_u16(z01_hi, z23_hi)), ones);
}

__attribute__((noinline)) static void osd_udot_plane16(
    const uint8_t (*byte_T)[64],
    const uint8_t (*lut)[16],
    uint32_t off,
    uint32_t p_bytes,
    uint32_t shift_bits,
    uint32_t *dst16) noexcept {
    const uint8x16_t m0f = vdupq_n_u8(0x0Fu);
    const uint8x16_t ones = vdupq_n_u8(1u);
    const uint8x16_t z8 = vdupq_n_u8(0u);
    uint32x4_t a0 = vdupq_n_u32(0u);
    uint32x4_t a1 = vdupq_n_u32(0u);
    uint32x4_t a2 = vdupq_n_u32(0u);
    uint32x4_t a3 = vdupq_n_u32(0u);

    uint32_t b = 0u;
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; b + 2u <= p_bytes; b += 2u) {
        const uint8x16_t r0 = vld1q_u8(&byte_T[b][off]);
        const uint8x16_t r1 = vld1q_u8(&byte_T[b + 1u][off]);
        const uint8x16_t c0 = vqtbl1q_u8(vld1q_u8(lut[2u * b]), vandq_u8(r0, m0f));
        const uint8x16_t c1 = vqtbl1q_u8(vld1q_u8(lut[2u * b + 1u]), vshrq_n_u8(r0, 4));
        const uint8x16_t c2 = vqtbl1q_u8(vld1q_u8(lut[2u * b + 2u]), vandq_u8(r1, m0f));
        const uint8x16_t c3 = vqtbl1q_u8(vld1q_u8(lut[2u * b + 3u]), vshrq_n_u8(r1, 4));
        osd_udot_add4(a0, a1, a2, a3, c0, c1, c2, c3, ones);
    }
    if (b < p_bytes) {
        const uint8x16_t r0 = vld1q_u8(&byte_T[b][off]);
        const uint8x16_t c0 = vqtbl1q_u8(vld1q_u8(lut[2u * b]), vandq_u8(r0, m0f));
        const uint8x16_t c1 = vqtbl1q_u8(vld1q_u8(lut[2u * b + 1u]), vshrq_n_u8(r0, 4));
        osd_udot_add4(a0, a1, a2, a3, c0, c1, z8, z8, ones);
    }
    if (shift_bits == 8u) {
        a0 = vshlq_n_u32(a0, 8);
        a1 = vshlq_n_u32(a1, 8);
        a2 = vshlq_n_u32(a2, 8);
        a3 = vshlq_n_u32(a3, 8);
    } else if (shift_bits == 16u) {
        a0 = vshlq_n_u32(a0, 16);
        a1 = vshlq_n_u32(a1, 16);
        a2 = vshlq_n_u32(a2, 16);
        a3 = vshlq_n_u32(a3, 16);
    }
    vst1q_u32(dst16 + 0u,  vaddq_u32(vld1q_u32(dst16 + 0u),  a0));
    vst1q_u32(dst16 + 4u,  vaddq_u32(vld1q_u32(dst16 + 4u),  a1));
    vst1q_u32(dst16 + 8u,  vaddq_u32(vld1q_u32(dst16 + 8u),  a2));
    vst1q_u32(dst16 + 12u, vaddq_u32(vld1q_u32(dst16 + 12u), a3));
}

static uint32_t tep_score_batch64_udot(
    OsdNibbleWorkspace *nw,
    uint32_t count,
    uint32_t p_bytes,
    uint32_t p_stride) noexcept {
    (void)&tep_score_batch64_impl;
    const uint32_t p_bytes8 = (p_bytes + 7u) & ~7u;
    for (uint32_t rb = 0u; rb < count; rb += 8u) {
        const uint8_t *src_base = nw->tile_bytes + static_cast<size_t>(rb) * p_stride;
        for (uint32_t cb = 0u; cb < p_bytes8; cb += 8u) {
            Backend::transpose8x8(src_base + cb, p_stride, &nw->byte_T[cb][rb], 64u);
        }
    }
    Backend::copy_costs64(nw->out_costs, nw->piv_costs);
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t off = 0u; off < count; off += 16u) {
        osd_udot_plane16(nw->byte_T, nw->b0, off, p_bytes, 0u, nw->out_costs + off);
        osd_udot_plane16(nw->byte_T, nw->b1, off, p_bytes, 8u, nw->out_costs + off);
        if (nw->has_b2 != 0u) {
            osd_udot_plane16(nw->byte_T, nw->b2, off, p_bytes, 16u, nw->out_costs + off);
        }
    }
    if (count == 64u) {
        return Backend::min_costs64(nw->out_costs);
    }
    uint32_t best = 0xFFFFFFFFu;
    for (uint32_t p = 0u; p < count; ++p) {
        if (nw->out_costs[p] < best) {
            best = nw->out_costs[p];
        }
    }
    return best;
}

constexpr OsdKernelSet kSet = {
    BOBCAT_ISA_NEON,
    &mrip_reduce_impl,
    &encode_uG_impl,
    &tep_score_batch64_udot,
};

} // namespace
} // namespace k_neon_sha3

const OsdKernelSet &osd_kernels_neon_sha3() noexcept {
    return k_neon_sha3::kSet;
}

} // namespace bobcat::osd

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_osd_kernels_neon_sha3 = int; }
