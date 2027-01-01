/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — RS1B WebAssembly SIMD128 128-bit swizzle kernel TU (zero FP ops)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <wasm_simd128.h>
#include "rs1b/kernels.hpp"
#include <string.h>

namespace bobcat::rs1b {

namespace k_wasm_simd128 {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 16u;
    using Vec = v128_t;
    static constexpr bool has_r128_fast = false;
    static constexpr bool has_ribm_r128_fast = false;
    static inline uint32_t ribm_r128_fast(const Gf8Tables &, uint32_t, uint32_t, const uint8_t *, Rs1bSingleScratch *) noexcept { return 0u; }
    static constexpr bool has_masked_store = true;
    static inline void encode_r128_fast(const Gf8Tables &, const Rs1bPlan &, const uint8_t *, uint8_t *) noexcept {}
    static inline void store_prefix(uint8_t *dst, Vec v, uint32_t len) noexcept {
        if (len >= 16u) {
            wasm_v128_store(dst, v);
        } else if (len != 0u) {
            alignas(16) uint8_t tmp[16];
            wasm_v128_store(tmp, v);
            memcpy(dst, tmp, len);
        }
    }
    static constexpr bool has_r32_fast = true;
    static constexpr bool has_batch64_sr_fast = true;

    static inline Vec loadu(const uint8_t *p) noexcept { return wasm_v128_load(p); }
    static inline void storeu(uint8_t *p, Vec v) noexcept { wasm_v128_store(p, v); }
    static inline Vec zero() noexcept { return wasm_i8x16_const_splat(0); }
    static inline Vec set1(uint8_t b) noexcept { return wasm_u8x16_splat(b); }
    static inline Vec bit_xor(Vec a, Vec b) noexcept { return wasm_v128_xor(a, b); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return wasm_v128_and(a, b); }
    static inline Vec bit_or(Vec a, Vec b) noexcept { return wasm_v128_or(a, b); }
    static inline Vec bit_andnot(Vec mask, Vec a) noexcept { return wasm_v128_andnot(a, mask); }
    static inline Vec blend(Vec m, Vec f, Vec t) noexcept { return wasm_v128_bitselect(t, f, m); }
    static inline Vec cmpeq_mask(Vec a, Vec b) noexcept { return wasm_i8x16_eq(a, b); }
    static inline Vec cmple_u8_mask(Vec a, Vec b) noexcept { return wasm_u8x16_le(a, b); }
    static inline Vec add_u8(Vec a, Vec b) noexcept { return wasm_i8x16_add(a, b); }
    static inline Vec sub_u8(Vec a, Vec b) noexcept { return wasm_i8x16_sub(a, b); }
    static inline bool any_nonzero(Vec v) noexcept { return wasm_v128_any_true(v); }

    static inline Vec swizzle_nib(Vec lut, Vec idx) noexcept {
#if defined(BOBCAT_HAS_WASM_RELAXED_SIMD)
        return __builtin_wasm_relaxed_swizzle_i8x16(lut, idx);
#else
        return wasm_i8x16_swizzle(lut, idx);
#endif
    }

    static inline Vec nibble_map(Vec x, Vec tbl_lo, Vec tbl_hi) noexcept {
        const Vec m0f = wasm_u8x16_const_splat(0x0Fu);
        const Vec lo = wasm_v128_and(x, m0f);
        const Vec hi = wasm_v128_and(wasm_u16x8_shr(x, 4), m0f);
        return wasm_v128_xor(swizzle_nib(tbl_lo, lo), swizzle_nib(tbl_hi, hi));
    }

    static inline Vec mul_const(const Gf8Tables &gf, Vec x, uint8_t c) noexcept {
        if (c == 0u) {
            return zero();
        }
        return nibble_map(x, loadu(gf.mul_lo16[c]), loadu(gf.mul_hi16[c]));
    }

    static inline Vec adds_u8(Vec a, Vec b) noexcept { return wasm_u8x16_add_sat(a, b); }
    static inline Vec min_u8(Vec a, Vec b) noexcept { return wasm_u8x16_min(a, b); }
    static inline Vec srli4_nib(Vec x, Vec m0f) noexcept { return wasm_v128_and(wasm_u16x8_shr(x, 4), m0f); }
    // The tower log table uses out-of-range zeroing sentinels.
    static inline Vec shuf16(const uint8_t *tbl16, Vec idx) noexcept { return wasm_i8x16_swizzle(loadu(tbl16), idx); }
    using MulPrep = TowerMulPrep<Backend>;
    static inline MulPrep prep_mul_var(Vec b) noexcept { return tower_prep_mul<Backend>(b); }
    static inline Vec mul_var_prepped(Vec a, const MulPrep &pb) noexcept { return tower_mul_prepped<Backend>(a, pb); }
    static inline Vec mul_var(const Gf8Tables &, Vec a, Vec b) noexcept { return tower_mul_var<Backend>(a, b); }
    static inline Vec inv_aes(const Gf8Tables &, Vec x) noexcept { return tower_inv_aes<Backend>(x); }

    static inline Vec map_basis_vec(const Gf8Tables &gf, Vec x, uint32_t rep_id, bool to_aes) noexcept {
        const Vec tlo = loadu(to_aes ? gf.to_aes_lo16[rep_id] : gf.from_aes_lo16[rep_id]);
        const Vec thi = loadu(to_aes ? gf.to_aes_hi16[rep_id] : gf.from_aes_hi16[rep_id]);
        return nibble_map(x, tlo, thi);
    }

    static inline uint8_t extract_byte16(Vec v, uint32_t lane) noexcept {
        const Vec s = wasm_i8x16_swizzle(v, wasm_u8x16_splat(static_cast<uint8_t>(lane & 15u)));
        return static_cast<uint8_t>(wasm_u8x16_extract_lane(s, 0));
    }

    static inline void transpose8x8(
        const uint8_t *src, size_t src_stride, uint8_t *dst, size_t dst_stride) noexcept {
        const Vec r0 = wasm_v128_load64_zero(src + 0u * src_stride);
        const Vec r1 = wasm_v128_load64_zero(src + 1u * src_stride);
        const Vec r2 = wasm_v128_load64_zero(src + 2u * src_stride);
        const Vec r3 = wasm_v128_load64_zero(src + 3u * src_stride);
        const Vec v01 = wasm_i8x16_shuffle(r0, r1, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
        const Vec v23 = wasm_i8x16_shuffle(r2, r3, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
        const Vec w0123_lo = wasm_i16x8_shuffle(v01, v23, 0,8, 1,9, 2,10, 3,11);
        const Vec w0123_hi = wasm_i16x8_shuffle(v01, v23, 4,12, 5,13, 6,14, 7,15);

        const Vec r4 = wasm_v128_load64_zero(src + 4u * src_stride);
        const Vec r5 = wasm_v128_load64_zero(src + 5u * src_stride);
        const Vec r6 = wasm_v128_load64_zero(src + 6u * src_stride);
        const Vec r7 = wasm_v128_load64_zero(src + 7u * src_stride);
        const Vec v45 = wasm_i8x16_shuffle(r4, r5, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
        const Vec v67 = wasm_i8x16_shuffle(r6, r7, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
        const Vec w4567_lo = wasm_i16x8_shuffle(v45, v67, 0,8, 1,9, 2,10, 3,11);
        const Vec w4567_hi = wasm_i16x8_shuffle(v45, v67, 4,12, 5,13, 6,14, 7,15);

        const Vec c01 = wasm_i32x4_shuffle(w0123_lo, w4567_lo, 0,4, 1,5);
        const Vec c23 = wasm_i32x4_shuffle(w0123_lo, w4567_lo, 2,6, 3,7);
        const Vec c45 = wasm_i32x4_shuffle(w0123_hi, w4567_hi, 0,4, 1,5);
        const Vec c67 = wasm_i32x4_shuffle(w0123_hi, w4567_hi, 2,6, 3,7);

        wasm_v128_store64_lane(dst + 0u * dst_stride, c01, 0);
        wasm_v128_store64_lane(dst + 1u * dst_stride, c01, 1);
        wasm_v128_store64_lane(dst + 2u * dst_stride, c23, 0);
        wasm_v128_store64_lane(dst + 3u * dst_stride, c23, 1);
        wasm_v128_store64_lane(dst + 4u * dst_stride, c45, 0);
        wasm_v128_store64_lane(dst + 5u * dst_stride, c45, 1);
        wasm_v128_store64_lane(dst + 6u * dst_stride, c67, 0);
        wasm_v128_store64_lane(dst + 7u * dst_stride, c67, 1);
    }

    // Self-reciprocal polynomial constant-sharing & paired-v128 ring LFSR
    template <uint32_t R, bool Full64>
    __attribute__((noinline)) static void encode_batch64_sr_ring(
        const Gf8Tables &gf, const Rs1bPlan &plan, Rs1bBatch64Scratch *sc) noexcept {
        constexpr uint32_t H = R >> 1u;
        constexpr uint32_t MASK = R - 1u;
        const uint32_t k = plan.k;
        const Vec z = zero();
        uint8_t (*ring)[64] = sc->par_T + 32u;
        const Vec m0f = wasm_u8x16_const_splat(0x0Fu);
        for (size_t off = 0u; off < 64u; off += 32u) {
            for (uint32_t i = 0u; i < R; ++i) {
                storeu(ring[i] + off, z);
                storeu(ring[i] + off + 16u, z);
            }
            const Vec act0 = Full64 ? z : loadu(sc->active_mask + off);
            const Vec act1 = Full64 ? z : loadu(sc->active_mask + off + 16u);
            uint32_t w = 0u;
            for (uint32_t j = 0u; j < k; ++j) {
                Vec msg0 = loadu(sc->rx_T[j] + off);
                Vec msg1 = loadu(sc->rx_T[j] + off + 16u);
                if constexpr (!Full64) {
                    msg0 = wasm_v128_and(msg0, act0);
                    msg1 = wasm_v128_and(msg1, act1);
                }
                const Vec fb0 = wasm_v128_xor(msg0, loadu(ring[w] + off));
                const Vec fb1 = wasm_v128_xor(msg1, loadu(ring[w] + off + 16u));
                storeu(ring[w] + off, fb0);
                storeu(ring[w] + off + 16u, fb1);
                const Vec lo0 = wasm_v128_and(fb0, m0f);
                const Vec hi0 = wasm_v128_and(wasm_u16x8_shr(fb0, 4), m0f);
                const Vec lo1 = wasm_v128_and(fb1, m0f);
                const Vec hi1 = wasm_v128_and(wasm_u16x8_shr(fb1, 4), m0f);
                for (uint32_t i = 0u; i + 1u < H; ++i) {
                    const uint8_t c = plan.gen_aes[i];
                    const Vec tlo = loadu(gf.mul_lo16[c]);
                    const Vec thi = loadu(gf.mul_hi16[c]);
                    const Vec m0 = wasm_v128_xor(swizzle_nib(tlo, lo0), swizzle_nib(thi, hi0));
                    const Vec m1 = wasm_v128_xor(swizzle_nib(tlo, lo1), swizzle_nib(thi, hi1));
                    const uint32_t a = (w + 1u + i) & MASK;
                    const uint32_t b = (w + R - 1u - i) & MASK;
                    storeu(ring[a] + off,       wasm_v128_xor(loadu(ring[a] + off),       m0));
                    storeu(ring[a] + off + 16u, wasm_v128_xor(loadu(ring[a] + off + 16u), m1));
                    storeu(ring[b] + off,       wasm_v128_xor(loadu(ring[b] + off),       m0));
                    storeu(ring[b] + off + 16u, wasm_v128_xor(loadu(ring[b] + off + 16u), m1));
                }
                {
                    const uint8_t c = plan.gen_aes[H - 1u];
                    const Vec tlo = loadu(gf.mul_lo16[c]);
                    const Vec thi = loadu(gf.mul_hi16[c]);
                    const Vec m0 = wasm_v128_xor(swizzle_nib(tlo, lo0), swizzle_nib(thi, hi0));
                    const Vec m1 = wasm_v128_xor(swizzle_nib(tlo, lo1), swizzle_nib(thi, hi1));
                    const uint32_t mid = (w + H) & MASK;
                    storeu(ring[mid] + off,       wasm_v128_xor(loadu(ring[mid] + off),       m0));
                    storeu(ring[mid] + off + 16u, wasm_v128_xor(loadu(ring[mid] + off + 16u), m1));
                }
                w = (w + 1u) & MASK;
            }
            for (uint32_t i = 0u; i < R; ++i) {
                const uint32_t idx = (w + i) & MASK;
                storeu(sc->par_T[i] + off,       loadu(ring[idx] + off));
                storeu(sc->par_T[i] + off + 16u, loadu(ring[idx] + off + 16u));
            }
        }
    }

    static inline void encode_batch64_sr_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, size_t lanes, Rs1bBatch64Scratch *sc) noexcept {
        if (plan.r == 16u) {
            if (lanes == 64u) {
                encode_batch64_sr_ring<16u, true>(gf, plan, sc);
            } else {
                encode_batch64_sr_ring<16u, false>(gf, plan, sc);
            }
        } else {
            if (lanes == 64u) {
                encode_batch64_sr_ring<32u, true>(gf, plan, sc);
            } else {
                encode_batch64_sr_ring<32u, false>(gf, plan, sc);
            }
        }
    }

    static inline void encode_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *msg_aes, uint8_t *parity_aes) noexcept {
        const Vec z = zero();
        const Vec m0f = wasm_u8x16_const_splat(0x0Fu);
        const Vec g3_lo = loadu(plan.gen_aes);
        const Vec g3_lo_l = wasm_v128_and(g3_lo, m0f);
        const Vec g3_lo_h = wasm_v128_and(wasm_u16x8_shr(g3_lo, 4), m0f);
        auto mul_spl = [&](Vec xlo, Vec xhi, uint8_t c) noexcept -> Vec {
            const Vec tlo = loadu(gf.mul_lo16[c]);
            const Vec thi = loadu(gf.mul_hi16[c]);
            return wasm_v128_xor(swizzle_nib(tlo, xlo), swizzle_nib(thi, xhi));
        };
        if (plan.r <= 16u) {
            Vec rlo = z;
            uint32_t j = 0u;
            if (plan.r >= 4u) {
                const Vec g0 = loadu(plan.gen_step4_aes[0]);
                const Vec g1 = loadu(plan.gen_step4_aes[1]);
                const Vec g2 = loadu(plan.gen_step4_aes[2]);
                const Vec g0_l = wasm_v128_and(g0, m0f), g0_h = wasm_v128_and(wasm_u16x8_shr(g0, 4), m0f);
                const Vec g1_l = wasm_v128_and(g1, m0f), g1_h = wasm_v128_and(wasm_u16x8_shr(g1, 4), m0f);
                const Vec g2_l = wasm_v128_and(g2, m0f), g2_h = wasm_v128_and(wasm_u16x8_shr(g2, 4), m0f);
                for (; j + 4u <= plan.k; j += 4u) {
                    uint32_t m4 = 0u;
                    memcpy(&m4, msg_aes + j, 4u);
                    const uint32_t u4 = wasm_u32x4_extract_lane(rlo, 0) ^ m4;
                    const Vec s = wasm_i8x16_shuffle(rlo, z, 4,5,6,7, 8,9,10,11, 12,13,14,15, 16,16,16,16);
                    const Vec p01 = wasm_v128_xor(
                        mul_spl(g0_l, g0_h, static_cast<uint8_t>(u4 & 0xFFu)),
                        mul_spl(g1_l, g1_h, static_cast<uint8_t>((u4 >> 8u) & 0xFFu)));
                    const Vec p23 = wasm_v128_xor(
                        mul_spl(g2_l, g2_h, static_cast<uint8_t>((u4 >> 16u) & 0xFFu)),
                        mul_spl(g3_lo_l, g3_lo_h, static_cast<uint8_t>((u4 >> 24u) & 0xFFu)));
                    rlo = wasm_v128_xor(s, wasm_v128_xor(p01, p23));
                }
            }
            for (; j < plan.k; ++j) {
                const uint8_t r0 = wasm_u8x16_extract_lane(rlo, 0);
                const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
                const Vec s = wasm_i8x16_shuffle(rlo, z, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, 16);
                rlo = wasm_v128_xor(s, mul_spl(g3_lo_l, g3_lo_h, fb));
            }
            if (plan.r == 16u) {
                storeu(parity_aes, rlo);
            } else {
                alignas(16) uint8_t tmp[16];
                storeu(tmp, rlo);
                memcpy(parity_aes, tmp, plan.r);
            }
            return;
        }
        const Vec g3_hi = loadu(plan.gen_aes + 16u);
        const Vec g3_hi_l = wasm_v128_and(g3_hi, m0f);
        const Vec g3_hi_h = wasm_v128_and(wasm_u16x8_shr(g3_hi, 4), m0f);
        Vec rlo = z;
        Vec rhi = z;
        uint32_t j = 0u;
        if (plan.r >= 4u) {
            alignas(16) static constexpr uint8_t kRev15[16] = {
                14u, 13u, 12u, 11u, 10u, 9u, 8u, 7u, 6u, 5u, 4u, 3u, 2u, 1u, 0u, 0x80u
            };
            const Vec rev15 = loadu(kRev15);
            const bool sr32 = (plan.is_self_reciprocal != 0u && plan.r == 32u);
            for (; j + 4u <= plan.k; j += 4u) {
                uint32_t m4 = 0u;
                memcpy(&m4, msg_aes + j, 4u);
                const uint32_t u4 = wasm_u32x4_extract_lane(rlo, 0) ^ m4;
                const uint8_t u0 = static_cast<uint8_t>(u4 & 0xFFu);
                const uint8_t u1 = static_cast<uint8_t>((u4 >> 8u) & 0xFFu);
                const uint8_t u2 = static_cast<uint8_t>((u4 >> 16u) & 0xFFu);
                const uint8_t u3 = static_cast<uint8_t>((u4 >> 24u) & 0xFFu);
                Vec nlo = wasm_i8x16_shuffle(rlo, rhi, 4,5,6,7,8,9,10,11,12,13,14,15, 16,17,18,19);
                Vec nhi = wasm_i8x16_shuffle(rhi, z,   4,5,6,7,8,9,10,11,12,13,14,15, 16,16,16,16);
                {
                    const Vec tlo = loadu(gf.mul_lo16[u0]), thi = loadu(gf.mul_hi16[u0]);
                    nlo = wasm_v128_xor(nlo, nibble_map(loadu(plan.gen_step4_aes[0]), tlo, thi));
                    nhi = wasm_v128_xor(nhi, nibble_map(loadu(plan.gen_step4_aes[0] + 16u), tlo, thi));
                }
                {
                    const Vec tlo = loadu(gf.mul_lo16[u1]), thi = loadu(gf.mul_hi16[u1]);
                    nlo = wasm_v128_xor(nlo, nibble_map(loadu(plan.gen_step4_aes[1]), tlo, thi));
                    nhi = wasm_v128_xor(nhi, nibble_map(loadu(plan.gen_step4_aes[1] + 16u), tlo, thi));
                }
                {
                    const Vec tlo = loadu(gf.mul_lo16[u2]), thi = loadu(gf.mul_hi16[u2]);
                    nlo = wasm_v128_xor(nlo, nibble_map(loadu(plan.gen_step4_aes[2]), tlo, thi));
                    nhi = wasm_v128_xor(nhi, nibble_map(loadu(plan.gen_step4_aes[2] + 16u), tlo, thi));
                }
                {
                    const Vec tlo = loadu(gf.mul_lo16[u3]), thi = loadu(gf.mul_hi16[u3]);
                    const Vec p3_lo = wasm_v128_xor(swizzle_nib(tlo, g3_lo_l), swizzle_nib(thi, g3_lo_h));
                    const Vec p3_hi = sr32
                        ? wasm_v128_or(wasm_i8x16_swizzle(p3_lo, rev15), wasm_u8x16_replace_lane(z, 15, u3))
                        : wasm_v128_xor(swizzle_nib(tlo, g3_hi_l), swizzle_nib(thi, g3_hi_h));
                    nlo = wasm_v128_xor(nlo, p3_lo);
                    nhi = wasm_v128_xor(nhi, p3_hi);
                }
                rlo = nlo;
                rhi = nhi;
            }
        }
        for (; j < plan.k; ++j) {
            const uint8_t r0 = wasm_u8x16_extract_lane(rlo, 0);
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
            const Vec s_lo = wasm_i8x16_shuffle(rlo, rhi, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, 16);
            const Vec s_hi = wasm_i8x16_shuffle(rhi, z,   1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, 16);
            const Vec tlo = loadu(gf.mul_lo16[fb]), thi = loadu(gf.mul_hi16[fb]);
            rlo = wasm_v128_xor(s_lo, wasm_v128_xor(swizzle_nib(tlo, g3_lo_l), swizzle_nib(thi, g3_lo_h)));
            rhi = wasm_v128_xor(s_hi, wasm_v128_xor(swizzle_nib(tlo, g3_hi_l), swizzle_nib(thi, g3_hi_h)));
        }
        if (plan.r == 32u) {
            storeu(parity_aes, rlo);
            storeu(parity_aes + 16u, rhi);
        } else {
            alignas(16) uint8_t tmp[32];
            storeu(tmp, rlo);
            storeu(tmp + 16u, rhi);
            memcpy(parity_aes, tmp, plan.r);
        }
    }

    static inline void syndromes_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *word_aes, uint8_t *out_syn_aes) noexcept {
        const Vec r1_lo = loadu(plan.roots1_aes);
        const Vec r2_lo = loadu(plan.roots2_aes);
        const Vec r3_lo = loadu(plan.roots3_aes);
        const MulPrep r4p_lo = prep_mul_var(loadu(plan.roots4_aes));
        Vec slo = set1(word_aes[0]);
        Vec shi = slo;
        uint32_t j = 1u;
        if (plan.r <= 16u) {
            for (; j + 4u <= plan.n; j += 4u) {
                const Vec t0 = mul_var_prepped(slo, r4p_lo);
                const Vec t1 = mul_const(gf, r3_lo, word_aes[j]);
                const Vec t2 = mul_const(gf, r2_lo, word_aes[j + 1u]);
                const Vec t3 = mul_const(gf, r1_lo, word_aes[j + 2u]);
                slo = wasm_v128_xor(wasm_v128_xor(t0, t1), wasm_v128_xor(wasm_v128_xor(t2, t3), set1(word_aes[j + 3u])));
            }
            for (; j < plan.n; ++j) {
                slo = wasm_v128_xor(mul_var(gf, slo, r1_lo), set1(word_aes[j]));
            }
        } else {
            const Vec r1_hi = loadu(plan.roots1_aes + 16u);
            const Vec r2_hi = loadu(plan.roots2_aes + 16u);
            const Vec r3_hi = loadu(plan.roots3_aes + 16u);
            const MulPrep r4p_hi = prep_mul_var(loadu(plan.roots4_aes + 16u));
            for (; j + 4u <= plan.n; j += 4u) {
                const uint8_t w0 = word_aes[j], w1 = word_aes[j + 1u], w2 = word_aes[j + 2u];
                const Vec t4 = set1(word_aes[j + 3u]);
                slo = wasm_v128_xor(wasm_v128_xor(mul_var_prepped(slo, r4p_lo), mul_const(gf, r3_lo, w0)),
                    wasm_v128_xor(wasm_v128_xor(mul_const(gf, r2_lo, w1), mul_const(gf, r1_lo, w2)), t4));
                shi = wasm_v128_xor(wasm_v128_xor(mul_var_prepped(shi, r4p_hi), mul_const(gf, r3_hi, w0)),
                    wasm_v128_xor(wasm_v128_xor(mul_const(gf, r2_hi, w1), mul_const(gf, r1_hi, w2)), t4));
            }
            for (; j < plan.n; ++j) {
                const Vec y = set1(word_aes[j]);
                slo = wasm_v128_xor(mul_var(gf, slo, r1_lo), y);
                shi = wasm_v128_xor(mul_var(gf, shi, r1_hi), y);
            }
        }
        store_prefix(out_syn_aes, slo, (plan.r < 16u) ? plan.r : 16u);
        if (plan.r > 16u) {
            store_prefix(out_syn_aes + 16u, shi, plan.r - 16u);
        }
    }

    static inline uint32_t ribm_r32_fast(
        const Gf8Tables &gf, uint32_t r, uint32_t e, const uint8_t *s_gamma, Rs1bSingleScratch *sc) noexcept {
        memset(sc->v_ribm, 0, 64u);
        memcpy(sc->v_ribm, s_gamma, r);
        sc->v_ribm[32] = 1u;

        static constexpr uint8_t kIdx16[16] = {
            0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
        };
        const Vec idx16 = loadu(kIdx16);
        const Vec len = set1(static_cast<uint8_t>(r));
        const Vec z = zero();
        const Vec m_om0 = wasm_u8x16_lt(idx16, len);
        const Vec m_om1 = wasm_u8x16_lt(wasm_i8x16_add(idx16, set1(16u)), len);
        const Vec m_hi1 = wasm_i8x16_eq(idx16, z);

        Vec v0 = loadu(sc->v_ribm);
        Vec lane_word_1 = loadu(sc->v_ribm + 16u);
        Vec lane_word_2 = loadu(sc->v_ribm + 32u);
        Vec v3 = loadu(sc->v_ribm + 48u);

        Vec w0 = wasm_v128_and(m_om0, wasm_i8x16_shuffle(z,  v0, 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30));
        Vec w1 = wasm_v128_and(m_om1, wasm_i8x16_shuffle(v0, lane_word_1, 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30));
        Vec w2 = wasm_i8x16_shuffle(z, lane_word_2, 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30);
        Vec w3 = wasm_v128_and(m_hi1, wasm_i8x16_shuffle(lane_word_2, v3, 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30));

        uint8_t b = 1u;
        uint32_t L = 0u;
        for (uint32_t i = 0u; i < r - e; ++i) {
            const uint32_t idx = e + i;
            const uint8_t d = extract_byte16((idx < 16u) ? v0 : lane_word_1, idx);

            const Vec blo = loadu(gf.mul_lo16[b]);
            const Vec bhi = loadu(gf.mul_hi16[b]);
            Vec n0 = nibble_map(v0, blo, bhi);
            Vec n1 = nibble_map(lane_word_1, blo, bhi);
            Vec n2 = nibble_map(lane_word_2, blo, bhi);
            Vec n3 = nibble_map(v3, blo, bhi);

            if (d != 0u) {
                const Vec dlo = loadu(gf.mul_lo16[d]);
                const Vec dhi = loadu(gf.mul_hi16[d]);
                n0 = wasm_v128_xor(n0, nibble_map(w0, dlo, dhi));
                n1 = wasm_v128_xor(n1, nibble_map(w1, dlo, dhi));
                n2 = wasm_v128_xor(n2, nibble_map(w2, dlo, dhi));
                n3 = wasm_v128_xor(n3, nibble_map(w3, dlo, dhi));
            }

            const bool swap = (d != 0u) && (2u * L <= i);
            const Vec b0 = swap ? v0 : w0;
            const Vec b1 = swap ? lane_word_1 : w1;
            const Vec b2 = swap ? lane_word_2 : w2;
            const Vec b3 = swap ? v3 : w3;
            if (swap) {
                L = i + 1u - L;
                b = d;
            }
            w0 = wasm_v128_and(m_om0, wasm_i8x16_shuffle(z,  b0, 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30));
            w1 = wasm_v128_and(m_om1, wasm_i8x16_shuffle(b0, b1, 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30));
            w2 = wasm_i8x16_shuffle(z, b2, 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30);
            w3 = wasm_v128_and(m_hi1, wasm_i8x16_shuffle(b2, b3, 15, 16,17,18,19,20,21,22,23,24,25,26,27,28,29,30));

            v0 = n0;
            lane_word_1 = n1;
            lane_word_2 = n2;
            v3 = wasm_v128_and(m_hi1, n3);
        }

        storeu(sc->v_ribm, v0);
        storeu(sc->v_ribm + 16u, lane_word_1);
        storeu(sc->v_ribm + 32u, lane_word_2);
        storeu(sc->v_ribm + 48u, v3);
        return L;
    }
};

#define BOBCAT_RS1B_HAS_TOWER16 1
#include "rs1b/kernels/engine_common.inl"
#undef BOBCAT_RS1B_HAS_TOWER16

} // namespace
} // namespace k_wasm_simd128

const Rs1bKernelTable kRs1bKernelsWasmSimd128 = {
    &k_wasm_simd128::map_basis_impl,
    &k_wasm_simd128::transpose_rows_to_b64_impl,
    &k_wasm_simd128::transpose_b64_to_rows_impl,
    &k_wasm_simd128::encode_1cw_aes_impl,
    &k_wasm_simd128::syndromes_1cw_aes_impl,
    &k_wasm_simd128::decode_1cw_aes_impl,
    &k_wasm_simd128::encode_batch64_aes_impl,
    &k_wasm_simd128::decode_batch64_aes_impl,
    &k_wasm_simd128::decode_gmd64_from_sgamma_aes_impl,
};

} // namespace bobcat::rs1b
