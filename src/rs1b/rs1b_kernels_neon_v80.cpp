/*
 * Bobcat (BOBCAT_1.0) — RS1B Baseline ARMv8.0-A NEON kernel TU (zero crypto/SVE leaks, zero Q spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <arm_neon.h>
#include "rs1b/kernels.hpp"

namespace bobcat::rs1b {

namespace k_neon_v80 {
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

    static inline Vec mul_var(const Gf8Tables &, Vec a, Vec b) noexcept {
        const int8x16_t z_s8 = vdupq_n_s8(0);
        const Vec p1b = vdupq_n_u8(0x1Bu);
        Vec res = zero();
        Vec by = b;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (uint32_t k = 0u; k < 8u; ++k) {
            if (k > 0u) {
                const Vec hi = clt_zero(res, z_s8);
                res = veorq_u8(vaddq_u8(res, res), vandq_u8(p1b, hi));
            }
            const Vec bm = clt_zero(by, z_s8);
            res = veorq_u8(res, vandq_u8(a, bm));
            if (k < 7u) {
                by = vaddq_u8(by, by);
            }
        }
        return res;
    }

    static inline Vec clt_zero(Vec v, int8x16_t z_s8) noexcept {
        return vcltq_s8(vreinterpretq_s8_u8(v), z_s8);
    }

    static inline Vec inv_aes(const Gf8Tables &gf, Vec x) noexcept {
        Vec acc = zero();
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t c = 0u; c < 16u; ++c) {
            const Vec tbl = vld1q_u8(gf.inv_tbl + (c << 4u));
            const Vec idx = veorq_u8(x, vdupq_n_u8(static_cast<uint8_t>(c << 4u)));
            acc = veorq_u8(acc, vqtbl1q_u8(tbl, idx));
        }
        return acc;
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
                __builtin_memcpy(&m4, msg_aes + j, 4u);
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
        const Vec rt_lo = loadu(plan.roots1_aes);
        const Vec rt_hi = loadu(plan.roots1_aes + 16u);
        Vec slo = set1(word_aes[0]);
        Vec shi = slo;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (uint32_t j = 1u; j < plan.n; ++j) {
            const Vec y = set1(word_aes[j]);
            slo = veorq_u8(mul_var(gf, slo, rt_lo), y);
            if (plan.r > 16u) {
                shi = veorq_u8(mul_var(gf, shi, rt_hi), y);
            }
        }
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t i = 0u; i < plan.r; ++i) {
            out_syn_aes[i] = extract_byte16((i < 16u) ? slo : shi, i);
        }
    }

    static inline uint32_t ribm_r32_fast(
        const Gf8Tables &gf, uint32_t r, uint32_t e, const uint8_t *s_gamma, Rs1bSingleScratch *sc) noexcept {
        __builtin_memset(sc->v_ribm, 0, 64u);
        __builtin_memcpy(sc->v_ribm, s_gamma, r);
        sc->v_ribm[32] = 1u;

        // Build r mask inside sc->ev_chunk (caller workspace, 0 stack Q stores!)
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t k = 0u; k < 32u; ++k) {
            #if defined(__GNUC__) && !defined(__clang__)
            __asm__ volatile("" : "+r"(k));
            #endif
            sc->ev_chunk[k] = (k < r) ? 0xFFu : 0x00u;
        }
        __builtin_memset(sc->ev_chunk + 32u, 0, 16u);
        sc->ev_chunk[32] = 0xFFu;

        const Vec z = zero();

        Vec v0 = loadu(sc->v_ribm);
        Vec v1 = loadu(sc->v_ribm + 16u);
        Vec v2 = loadu(sc->v_ribm + 32u);
        Vec v3 = loadu(sc->v_ribm + 48u);

        Vec w0 = vandq_u8(loadu(sc->ev_chunk), vextq_u8(z, v0, 15));
        Vec w1 = vandq_u8(loadu(sc->ev_chunk + 16u), vextq_u8(v0, v1, 15));
        Vec w2 = vextq_u8(z, v2, 15);
        Vec w3 = vandq_u8(loadu(sc->ev_chunk + 32u), vextq_u8(v2, v3, 15));

        uint8_t b = 1u;
        uint32_t L = 0u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t i = 0u; i < r - e; ++i) {
            const uint32_t idx = e + i;
            const uint8_t d = extract_byte16((idx < 16u) ? v0 : v1, idx);

            const bool swap = (d != 0u) && (2u * L <= i);
            const Vec blo = loadu(gf.mul_lo16[b]);
            const Vec bhi = loadu(gf.mul_hi16[b]);
            const Vec dlo = (d != 0u) ? loadu(gf.mul_lo16[d]) : z;
            const Vec dhi = (d != 0u) ? loadu(gf.mul_hi16[d]) : z;

            {
                Vec n0 = nibble_map(v0, blo, bhi);
                Vec n1 = nibble_map(v1, blo, bhi);
                if (d != 0u) {
                    n0 = veorq_u8(n0, nibble_map(w0, dlo, dhi));
                    n1 = veorq_u8(n1, nibble_map(w1, dlo, dhi));
                }
                const Vec b0 = swap ? v0 : w0;
                const Vec b1 = swap ? v1 : w1;
                w0 = vandq_u8(loadu(sc->ev_chunk), vextq_u8(z, b0, 15));
                w1 = vandq_u8(loadu(sc->ev_chunk + 16u), vextq_u8(b0, b1, 15));
                v0 = n0;
                v1 = n1;
            }
            {
                Vec n2 = nibble_map(v2, blo, bhi);
                Vec n3 = nibble_map(v3, blo, bhi);
                if (d != 0u) {
                    n2 = veorq_u8(n2, nibble_map(w2, dlo, dhi));
                    n3 = veorq_u8(n3, nibble_map(w3, dlo, dhi));
                }
                const Vec b2 = swap ? v2 : w2;
                const Vec b3 = swap ? v3 : w3;
                const Vec m_hi1 = loadu(sc->ev_chunk + 32u);
                w2 = vextq_u8(z, b2, 15);
                w3 = vandq_u8(m_hi1, vextq_u8(b2, b3, 15));
                v2 = n2;
                v3 = vandq_u8(m_hi1, n3);
            }
            if (swap) {
                L = i + 1u - L;
                b = d;
            }
        }

        storeu(sc->v_ribm, v0);
        storeu(sc->v_ribm + 16u, v1);
        storeu(sc->v_ribm + 32u, v2);
        storeu(sc->v_ribm + 48u, v3);
        return L;
    }
};

#include "rs1b/kernels/engine_common.inl"

} // namespace
} // namespace k_neon_v80

const Rs1bKernelTable kRs1bKernelsNeonV80 = {
    &k_neon_v80::map_basis_impl,
    &k_neon_v80::transpose_rows_to_b64_impl,
    &k_neon_v80::transpose_b64_to_rows_impl,
    &k_neon_v80::encode_1cw_aes_impl,
    &k_neon_v80::syndromes_1cw_aes_impl,
    &k_neon_v80::decode_1cw_aes_impl,
    &k_neon_v80::encode_batch64_aes_impl,
    &k_neon_v80::decode_batch64_aes_impl,
    &k_neon_v80::decode_gmd64_from_sgamma_aes_impl,
};

} // namespace bobcat::rs1b
