namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — RS1B Baseline ARMv8.0-A NEON kernel TU (zero crypto/SVE leaks, zero Q spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <arm_neon.h>
#include "rs1b/kernels.hpp"
#include <string.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes"))), apply_to=function)
#endif

namespace bobcat::rs1b {

namespace k_neon_pmull {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 16u;
    using Vec = uint8x16_t;
    static constexpr bool has_r128_fast = false;
    static constexpr bool has_ribm_r128_fast = false;
    static inline uint32_t ribm_r128_fast(const Gf8Tables &, uint32_t, uint32_t, const uint8_t *, Rs1bSingleScratch *) noexcept { return 0u; }
    static constexpr bool has_masked_store = false;
    static inline void encode_r128_fast(const Gf8Tables &, const Rs1bPlan &, const uint8_t *, uint8_t *) noexcept {}
    static inline void store_prefix(uint8_t *, Vec, uint32_t) noexcept {}
    static constexpr bool has_r32_fast = true;
    static constexpr bool has_batch64_sr_fast = false;

    static inline Vec loadu(const uint8_t *p) noexcept { return vld1q_u8(p); }
    static inline void storeu(uint8_t *p, Vec v) noexcept { vst1q_u8(p, v); }
    static inline Vec zero() noexcept { return vdupq_n_u8(0u); }
    static inline Vec set1(uint8_t b) noexcept { return vdupq_n_u8(b); }
    static inline Vec bit_xor(Vec a, Vec b) noexcept { return veorq_u8(a, b); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return vandq_u8(a, b); }
    static inline Vec bit_or(Vec a, Vec b) noexcept { return vorrq_u8(a, b); }
    static inline Vec bit_andnot(Vec mask, Vec a) noexcept { return vbicq_u8(a, mask); }
    static inline Vec blend(Vec m, Vec f, Vec t) noexcept { return vbslq_u8(m, t, f); }
    static inline Vec cmpeq_mask(Vec a, Vec b) noexcept { return vceqq_u8(a, b); }
    static inline Vec cmple_u8_mask(Vec a, Vec b) noexcept { return vcleq_u8(a, b); }
    static inline Vec add_u8(Vec a, Vec b) noexcept { return vaddq_u8(a, b); }
    static inline Vec sub_u8(Vec a, Vec b) noexcept { return vsubq_u8(a, b); }
    static inline bool any_nonzero(Vec v) noexcept {
        const uint64x2_t u64 = vreinterpretq_u64_u8(v);
        return (vgetq_lane_u64(u64, 0) | vgetq_lane_u64(u64, 1)) != 0ULL;
    }

    static inline Vec nibble_map(Vec x, Vec tbl_lo, Vec tbl_hi) noexcept {
        const Vec m0f = vdupq_n_u8(0x0Fu);
        const Vec lo = vandq_u8(x, m0f);
        const Vec hi = vshrq_n_u8(x, 4);
        return veorq_u8(vqtbl1q_u8(tbl_lo, lo), vqtbl1q_u8(tbl_hi, hi));
    }

    static inline Vec mul_const(const Gf8Tables &gf, Vec x, uint8_t c) noexcept {
        if (c == 0u) {
            return zero();
        }
        return nibble_map(x, loadu(gf.mul_lo16[c]), loadu(gf.mul_hi16[c]));
    }

    // ARMv8.0 polynomial byte products. Keep the two halves unreduced
    // across XORs, then fold the high byte by x^8 = 0x1b modulo 0x11b.
    struct Product { Vec lo, hi; };

    static inline Product product(Vec a, Vec b) noexcept {
        const poly8x16_t x = vreinterpretq_p8_u8(a);
        const poly8x16_t y = vreinterpretq_p8_u8(b);
        return {vreinterpretq_u8_p16(vmull_p8(vget_low_p8(x), vget_low_p8(y))),
                vreinterpretq_u8_p16(vmull_high_p8(x, y))};
    }

    static inline Product sum(Product x, Product y) noexcept {
        return {veorq_u8(x.lo, y.lo), veorq_u8(x.hi, y.hi)};
    }

    static inline Vec reduce(const Gf8Tables &gf, Product p) noexcept {
        return veorq_u8(vuzp1q_u8(p.lo, p.hi),
                        mul_const(gf, vuzp2q_u8(p.lo, p.hi), 0x1bu));
    }

    static inline Vec mul_var(const Gf8Tables &gf, Vec a, Vec b) noexcept {
        return reduce(gf, product(a, b));
    }

    struct AesInvTables {
        uint8_t lo[16];
        uint8_t hi[16];
        uint8_t unshift[16];
    };

    static consteval uint8_t rotl8_ce(uint8_t v, uint32_t r) noexcept {
        return static_cast<uint8_t>((static_cast<uint32_t>(v) << r) | (static_cast<uint32_t>(v) >> (8u - r)));
    }

    static consteval uint8_t inv_aes_affine_ce(uint8_t w) noexcept {
        return static_cast<uint8_t>(rotl8_ce(w, 1u) ^ rotl8_ce(w, 3u) ^ rotl8_ce(w, 6u));
    }

    static consteval AesInvTables make_aes_inv_tables() noexcept {
        AesInvTables t{};
        for (uint32_t nib = 0u; nib < 16u; ++nib) {
            t.lo[nib] = inv_aes_affine_ce(static_cast<uint8_t>(nib ^ 0x03u));
            t.hi[nib] = inv_aes_affine_ce(static_cast<uint8_t>((nib << 4u) ^ 0x60u));
        }
        const uint8_t inv_sr[16] = { 0, 13, 10, 7, 4, 1, 14, 11, 8, 5, 2, 15, 12, 9, 6, 3 };
        for (uint32_t i = 0u; i < 16u; ++i) {
            t.unshift[i] = inv_sr[i];
        }
        return t;
    }

    static inline Vec inv_aes(const Gf8Tables &, Vec x) noexcept {
        alignas(16) static constexpr AesInvTables kTbl = make_aes_inv_tables();
        // FEAT_AES hardware AESE applies ShiftRows + SubBytes(x ^ 0); un-ShiftRows and invert AES affine map.
        const Vec sb = vqtbl1q_u8(vaeseq_u8(x, zero()), loadu(kTbl.unshift));
        return nibble_map(sb, loadu(kTbl.lo), loadu(kTbl.hi));
    }

    static inline Vec map_basis_vec(const Gf8Tables &gf, Vec x, uint32_t rep_id, bool to_aes) noexcept {
        const Vec tlo = loadu(to_aes ? gf.to_aes_lo16[rep_id] : gf.from_aes_lo16[rep_id]);
        const Vec thi = loadu(to_aes ? gf.to_aes_hi16[rep_id] : gf.from_aes_hi16[rep_id]);
        return nibble_map(x, tlo, thi);
    }

    static inline uint8_t extract_byte16(Vec v, uint32_t lane) noexcept {
        return vgetq_lane_u8(vqtbl1q_u8(v, vdupq_n_u8(static_cast<uint8_t>(lane & 15u))), 0);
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

    static inline void encode_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *msg_aes, uint8_t *parity_aes) noexcept {
        const Vec g3_lo = loadu(plan.gen_aes);
        const Vec g3_hi = loadu(plan.gen_aes + 16u);
        const Vec z = zero();
        Vec rlo = z;
        Vec rhi = z;
        uint32_t j = 0u;
        if (plan.r >= 4u) {
            const Vec g0_lo = loadu(plan.gen_step4_aes[0]);
            const Vec g0_hi = loadu(plan.gen_step4_aes[0] + 16u);
            const Vec g1_lo = loadu(plan.gen_step4_aes[1]);
            const Vec g1_hi = loadu(plan.gen_step4_aes[1] + 16u);
            const Vec g2_lo = loadu(plan.gen_step4_aes[2]);
            const Vec g2_hi = loadu(plan.gen_step4_aes[2] + 16u);
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; j + 4u <= plan.k; j += 4u) {
                uint32_t m4 = 0u;
                memcpy(&m4, msg_aes + j, 4u);
                const uint32_t u4 = vgetq_lane_u32(vreinterpretq_u32_u8(rlo), 0) ^ m4;
                Vec nlo = vextq_u8(rlo, rhi, 4);
                Vec nhi = vextq_u8(rhi, z, 4);
                const uint8_t u0 = static_cast<uint8_t>(u4 & 0xFFu);
                const uint8_t u1 = static_cast<uint8_t>((u4 >> 8u) & 0xFFu);
                const uint8_t u2 = static_cast<uint8_t>((u4 >> 16u) & 0xFFu);
                const uint8_t u3 = static_cast<uint8_t>((u4 >> 24u) & 0xFFu);
                nlo = veorq_u8(nlo, mul_const(gf, g0_lo, u0));
                nhi = veorq_u8(nhi, mul_const(gf, g0_hi, u0));
                nlo = veorq_u8(nlo, mul_const(gf, g1_lo, u1));
                nhi = veorq_u8(nhi, mul_const(gf, g1_hi, u1));
                nlo = veorq_u8(nlo, mul_const(gf, g2_lo, u2));
                nhi = veorq_u8(nhi, mul_const(gf, g2_hi, u2));
                nlo = veorq_u8(nlo, mul_const(gf, g3_lo, u3));
                nhi = veorq_u8(nhi, mul_const(gf, g3_hi, u3));
                rlo = nlo;
                rhi = nhi;
            }
        }
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (; j < plan.k; ++j) {
            const uint8_t r0 = vgetq_lane_u8(rlo, 0);
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
            const Vec s_lo = vextq_u8(rlo, rhi, 1);
            const Vec s_hi = vextq_u8(rhi, z, 1);
            rlo = veorq_u8(s_lo, mul_const(gf, g3_lo, fb));
            rhi = veorq_u8(s_hi, mul_const(gf, g3_hi, fb));
        }
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t i = 0u; i < plan.r; ++i) {
            parity_aes[i] = extract_byte16((i < 16u) ? rlo : rhi, i);
        }
    }

    static inline void syndromes_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *word_aes, uint8_t *out_syn_aes) noexcept {
        for (uint32_t off = 0; off < plan.r; off += 16u) {
            const Vec r1 = loadu(plan.roots1_aes + off);
            const Vec r2 = loadu(plan.roots2_aes + off);
            const Vec r3 = loadu(plan.roots3_aes + off);
            const Vec r4 = loadu(plan.roots4_aes + off);
            Vec acc = set1(word_aes[0]);
            uint32_t j = 1u;
            for (; j + 4u <= plan.n; j += 4u) {
                const Product a = sum(product(acc, r4), product(set1(word_aes[j]), r3));
                const Product b = sum(product(set1(word_aes[j + 1u]), r2),
                                      product(set1(word_aes[j + 2u]), r1));
                acc = veorq_u8(reduce(gf, sum(a, b)), set1(word_aes[j + 3u]));
            }
            for (; j < plan.n; ++j) {
                acc = veorq_u8(mul_var(gf, acc, r1), set1(word_aes[j]));
            }
            if (off + 16u <= plan.r) {
                storeu(out_syn_aes + off, acc);
            } else {
                for (uint32_t i = off; i < plan.r; ++i) {
                    out_syn_aes[i] = extract_byte16(acc, i);
                }
            }
        }
    }

    static inline uint32_t ribm_r32_fast(
        const Gf8Tables &gf, uint32_t r, uint32_t e, const uint8_t *s_gamma, Rs1bSingleScratch *sc) noexcept {
        memset(sc->v_ribm, 0, 64u);
        memcpy(sc->v_ribm, s_gamma, r);
        sc->v_ribm[32] = 1u;

        static constexpr uint8_t indices[16] = {
            0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
        };
        const Vec idx = loadu(indices);
        const Vec len = set1(static_cast<uint8_t>(r));
        const Vec m_om0 = vcltq_u8(idx, len);
        const Vec m_om1 = vcltq_u8(vaddq_u8(idx, set1(16)), len);
        const Vec m_hi1 = vceqzq_u8(idx);
        const Vec z = zero();

        Vec v0 = loadu(sc->v_ribm);
        Vec lane_word_1 = loadu(sc->v_ribm + 16u);
        Vec lane_word_2 = loadu(sc->v_ribm + 32u);
        Vec v3 = loadu(sc->v_ribm + 48u);

        Vec w0 = vandq_u8(m_om0, vextq_u8(z, v0, 15));
        Vec w1 = vandq_u8(m_om1, vextq_u8(v0, lane_word_1, 15));
        Vec w2 = vextq_u8(z, lane_word_2, 15);
        Vec w3 = vandq_u8(m_hi1, vextq_u8(lane_word_2, v3, 15));

        uint8_t b = 1u;
        uint32_t L = 0u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (uint32_t i = 0u; i < r - e; ++i) {
            const uint32_t idx = e + i;
            const uint8_t d = extract_byte16((idx < 16u) ? v0 : lane_word_1, idx);

            const Vec bv = set1(b);
            const Vec dv = set1(d);
            const Vec n0 = reduce(gf, sum(product(v0, bv), product(w0, dv)));
            const Vec n1 = reduce(gf, sum(product(lane_word_1, bv), product(w1, dv)));
            const Vec n2 = reduce(gf, sum(product(lane_word_2, bv), product(w2, dv)));
            const Vec n3 = reduce(gf, sum(product(v3, bv), product(w3, dv)));

            const bool swap = (d != 0u) && (2u * L <= i);
            const Vec b0 = swap ? v0 : w0;
            const Vec b1 = swap ? lane_word_1 : w1;
            const Vec b2 = swap ? lane_word_2 : w2;
            const Vec b3 = swap ? v3 : w3;
            if (swap) {
                L = i + 1u - L;
                b = d;
            }
            w0 = vandq_u8(m_om0, vextq_u8(z, b0, 15));
            w1 = vandq_u8(m_om1, vextq_u8(b0, b1, 15));
            w2 = vextq_u8(z, b2, 15);
            w3 = vandq_u8(m_hi1, vextq_u8(b2, b3, 15));

            v0 = n0;
            lane_word_1 = n1;
            lane_word_2 = n2;
            v3 = vandq_u8(m_hi1, n3);
        }

        storeu(sc->v_ribm, v0);
        storeu(sc->v_ribm + 16u, lane_word_1);
        storeu(sc->v_ribm + 32u, lane_word_2);
        storeu(sc->v_ribm + 48u, v3);
        return L;
    }
};

#include "rs1b/kernels/engine_common.inl"

} // namespace
} // namespace k_neon_pmull

const Rs1bKernelTable kRs1bKernelsNeonPmull = {
    &k_neon_pmull::map_basis_impl,
    &k_neon_pmull::transpose_rows_to_b64_impl,
    &k_neon_pmull::transpose_b64_to_rows_impl,
    &k_neon_pmull::encode_1cw_aes_impl,
    &k_neon_pmull::syndromes_1cw_aes_impl,
    &k_neon_pmull::decode_1cw_aes_impl,
    &k_neon_pmull::encode_batch64_aes_impl,
    &k_neon_pmull::decode_batch64_aes_impl,
    &k_neon_pmull::decode_gmd64_from_sgamma_aes_impl,
};

} // namespace bobcat::rs1b

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_rs1b_kernels_neon_pmull = int; }
