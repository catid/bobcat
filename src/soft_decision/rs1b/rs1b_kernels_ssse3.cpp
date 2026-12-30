/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — RS1B SSSE3 128-bit pshufb kernel TU (zero SSE4.1+ leaks)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <tmmintrin.h>
#include "rs1b/kernels.hpp"
#include <string.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif
namespace bobcat::rs1b {

namespace k_ssse3 {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 16u;
    using Vec = __m128i;
    static constexpr bool has_r128_fast = false;
    static constexpr bool has_ribm_r128_fast = false;
    static inline uint32_t ribm_r128_fast(const Gf8Tables &, uint32_t, uint32_t, const uint8_t *, Rs1bSingleScratch *) noexcept { return 0u; }
    static constexpr bool has_masked_store = false;
    static inline void encode_r128_fast(const Gf8Tables &, const Rs1bPlan &, const uint8_t *, uint8_t *) noexcept {}
    static inline void store_prefix(uint8_t *, Vec, uint32_t) noexcept {}
    static constexpr bool has_r32_fast = true;
    static constexpr bool has_batch64_sr_fast = true;

    static inline Vec loadu(const uint8_t *p) noexcept {
        return _mm_loadu_si128(reinterpret_cast<const __m128i *>(p));
    }
    static inline void storeu(uint8_t *p, Vec v) noexcept {
        _mm_storeu_si128(reinterpret_cast<__m128i *>(p), v);
    }
    static inline Vec zero() noexcept { return _mm_setzero_si128(); }
    static inline Vec set1(uint8_t b) noexcept { return _mm_set1_epi8(static_cast<char>(b)); }
    static inline Vec bit_xor(Vec a, Vec b) noexcept { return _mm_xor_si128(a, b); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return _mm_and_si128(a, b); }
    static inline Vec bit_or(Vec a, Vec b) noexcept { return _mm_or_si128(a, b); }
    static inline Vec bit_andnot(Vec mask, Vec a) noexcept { return _mm_andnot_si128(mask, a); }
    static inline Vec blend(Vec m, Vec f, Vec t) noexcept {
        return _mm_or_si128(_mm_andnot_si128(m, f), _mm_and_si128(m, t));
    }
    static inline Vec cmpeq_mask(Vec a, Vec b) noexcept { return _mm_cmpeq_epi8(a, b); }
    static inline Vec cmple_u8_mask(Vec a, Vec b) noexcept {
        return _mm_cmpeq_epi8(a, _mm_min_epu8(a, b));
    }
    static inline Vec add_u8(Vec a, Vec b) noexcept { return _mm_add_epi8(a, b); }
    static inline Vec sub_u8(Vec a, Vec b) noexcept { return _mm_sub_epi8(a, b); }
    static inline bool any_nonzero(Vec v) noexcept {
        return _mm_movemask_epi8(_mm_cmpeq_epi8(v, _mm_setzero_si128())) != 0xFFFF;
    }

    static inline Vec nibble_map(Vec x, Vec tbl_lo, Vec tbl_hi) noexcept {
        const Vec m0f = _mm_set1_epi8(0x0F);
        const Vec lo = _mm_and_si128(x, m0f);
        const Vec hi = _mm_and_si128(_mm_srli_epi16(x, 4), m0f);
        return _mm_xor_si128(_mm_shuffle_epi8(tbl_lo, lo), _mm_shuffle_epi8(tbl_hi, hi));
    }

    static inline Vec mul_const(const Gf8Tables &gf, Vec x, uint8_t c) noexcept {
        if (c == 0u) {
            return zero();
        }
        const Vec tlo = loadu(gf.mul_lo16[c]);
        const Vec thi = loadu(gf.mul_hi16[c]);
        return nibble_map(x, tlo, thi);
    }

    static inline Vec adds_u8(Vec a, Vec b) noexcept { return _mm_adds_epu8(a, b); }
    static inline Vec min_u8(Vec a, Vec b) noexcept { return _mm_min_epu8(a, b); }
    static inline Vec srli4_nib(Vec x, Vec m0f) noexcept { return _mm_and_si128(_mm_srli_epi16(x, 4), m0f); }
    static inline Vec shuf16(const uint8_t *tbl16, Vec idx) noexcept { return _mm_shuffle_epi8(loadu(tbl16), idx); }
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
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 1u * dst_stride), _mm_unpackhi_epi64(c01, c01));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 2u * dst_stride), c23);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 3u * dst_stride), _mm_unpackhi_epi64(c23, c23));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 4u * dst_stride), c45);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 5u * dst_stride), _mm_unpackhi_epi64(c45, c45));
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 6u * dst_stride), c67);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(dst + 7u * dst_stride), _mm_unpackhi_epi64(c67, c67));
    }

    // Self-reciprocal polynomial constant-sharing & paired-XMM ring LFSR + 128-bit palindromic B=1:
    // Correspondence with Jeff Reid
    template <uint32_t R, bool Full64>
    __attribute__((noinline)) static void encode_batch64_sr_ring(
        const Gf8Tables &gf, const Rs1bPlan &plan, Rs1bBatch64Scratch *sc) noexcept {
        constexpr uint32_t H = R >> 1u;
        constexpr uint32_t MASK = R - 1u;
        const uint32_t k = plan.k;
        const Vec z = zero();
        uint8_t (*ring)[64] = sc->par_T + 32u;
        const Vec m0f = _mm_set1_epi8(0x0F);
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
                    msg0 = _mm_and_si128(msg0, act0);
                    msg1 = _mm_and_si128(msg1, act1);
                }
                const Vec fb0 = _mm_xor_si128(msg0, loadu(ring[w] + off));
                const Vec fb1 = _mm_xor_si128(msg1, loadu(ring[w] + off + 16u));
                storeu(ring[w] + off, fb0);
                storeu(ring[w] + off + 16u, fb1);
                const Vec lo0 = _mm_and_si128(fb0, m0f);
                const Vec hi0 = _mm_and_si128(_mm_srli_epi16(fb0, 4), m0f);
                const Vec lo1 = _mm_and_si128(fb1, m0f);
                const Vec hi1 = _mm_and_si128(_mm_srli_epi16(fb1, 4), m0f);
                for (uint32_t i = 0u; i + 1u < H; ++i) {
                    const uint8_t c = plan.gen_aes[i];
                    const Vec tlo = loadu(gf.mul_lo16[c]);
                    const Vec thi = loadu(gf.mul_hi16[c]);
                    const Vec m0 = _mm_xor_si128(_mm_shuffle_epi8(tlo, lo0), _mm_shuffle_epi8(thi, hi0));
                    const Vec m1 = _mm_xor_si128(_mm_shuffle_epi8(tlo, lo1), _mm_shuffle_epi8(thi, hi1));
                    const uint32_t a = (w + 1u + i) & MASK;
                    const uint32_t b = (w + R - 1u - i) & MASK;
                    storeu(ring[a] + off,       _mm_xor_si128(loadu(ring[a] + off),       m0));
                    storeu(ring[a] + off + 16u, _mm_xor_si128(loadu(ring[a] + off + 16u), m1));
                    storeu(ring[b] + off,       _mm_xor_si128(loadu(ring[b] + off),       m0));
                    storeu(ring[b] + off + 16u, _mm_xor_si128(loadu(ring[b] + off + 16u), m1));
                }
                {
                    const uint8_t c = plan.gen_aes[H - 1u];
                    const Vec tlo = loadu(gf.mul_lo16[c]);
                    const Vec thi = loadu(gf.mul_hi16[c]);
                    const Vec m0 = _mm_xor_si128(_mm_shuffle_epi8(tlo, lo0), _mm_shuffle_epi8(thi, hi0));
                    const Vec m1 = _mm_xor_si128(_mm_shuffle_epi8(tlo, lo1), _mm_shuffle_epi8(thi, hi1));
                    const uint32_t mid = (w + H) & MASK;
                    storeu(ring[mid] + off,       _mm_xor_si128(loadu(ring[mid] + off),       m0));
                    storeu(ring[mid] + off + 16u, _mm_xor_si128(loadu(ring[mid] + off + 16u), m1));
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
        const Vec m0f = _mm_set1_epi8(0x0F);
        const Vec g3_lo = loadu(plan.gen_aes);
        const Vec g3_lo_l = _mm_and_si128(g3_lo, m0f);
        const Vec g3_lo_h = _mm_and_si128(_mm_srli_epi16(g3_lo, 4), m0f);
        auto mul_spl = [&](Vec xlo, Vec xhi, uint8_t c) noexcept -> Vec {
            const Vec tlo = loadu(gf.mul_lo16[c]);
            const Vec thi = loadu(gf.mul_hi16[c]);
            return _mm_xor_si128(_mm_shuffle_epi8(tlo, xlo), _mm_shuffle_epi8(thi, xhi));
        };
        if (plan.r <= 16u) {
            Vec rlo = zero();
            uint32_t j = 0u;
            if (plan.r >= 4u) {
                const Vec g0 = loadu(plan.gen_step4_aes[0]);
                const Vec g1 = loadu(plan.gen_step4_aes[1]);
                const Vec g2 = loadu(plan.gen_step4_aes[2]);
                const Vec g0_l = _mm_and_si128(g0, m0f), g0_h = _mm_and_si128(_mm_srli_epi16(g0, 4), m0f);
                const Vec g1_l = _mm_and_si128(g1, m0f), g1_h = _mm_and_si128(_mm_srli_epi16(g1, 4), m0f);
                const Vec g2_l = _mm_and_si128(g2, m0f), g2_h = _mm_and_si128(_mm_srli_epi16(g2, 4), m0f);
                for (; j + 4u <= plan.k; j += 4u) {
                    uint32_t m4 = 0u;
                    memcpy(&m4, msg_aes + j, 4u);
                    const uint32_t u4 = static_cast<uint32_t>(_mm_cvtsi128_si32(rlo)) ^ m4;
                    const Vec s = _mm_srli_si128(rlo, 4);
                    const Vec p01 = _mm_xor_si128(
                        mul_spl(g0_l, g0_h, static_cast<uint8_t>(u4 & 0xFFu)),
                        mul_spl(g1_l, g1_h, static_cast<uint8_t>((u4 >> 8u) & 0xFFu)));
                    const Vec p23 = _mm_xor_si128(
                        mul_spl(g2_l, g2_h, static_cast<uint8_t>((u4 >> 16u) & 0xFFu)),
                        mul_spl(g3_lo_l, g3_lo_h, static_cast<uint8_t>((u4 >> 24u) & 0xFFu)));
                    rlo = _mm_xor_si128(s, _mm_xor_si128(p01, p23));
                }
            }
            for (; j < plan.k; ++j) {
                const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(rlo) & 0xFF);
                const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
                rlo = _mm_xor_si128(_mm_srli_si128(rlo, 1), mul_spl(g3_lo_l, g3_lo_h, fb));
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
        const Vec g3_hi_l = _mm_and_si128(g3_hi, m0f);
        const Vec g3_hi_h = _mm_and_si128(_mm_srli_epi16(g3_hi, 4), m0f);
        Vec rlo = zero();
        Vec rhi = zero();
        uint32_t j = 0u;
        if (plan.r >= 4u) {
            // 4-byte-step branchless SSSE3 LFSR (breaks serial movd dependency 4x);
            // when r==32 & self-reciprocal, u3*g3_hi reuses palindromic reverse of u3*g3_lo:
            // Correspondence with Jeff Reid
            alignas(16) static constexpr uint8_t kRev15[16] = {
                14u, 13u, 12u, 11u, 10u, 9u, 8u, 7u, 6u, 5u, 4u, 3u, 2u, 1u, 0u, 0x80u
            };
            const Vec rev15 = loadu(kRev15);
            const bool sr32 = (plan.is_self_reciprocal != 0u && plan.r == 32u);
            for (; j + 4u <= plan.k; j += 4u) {
                uint32_t m4 = 0u;
                memcpy(&m4, msg_aes + j, 4u);
                const uint32_t u4 = static_cast<uint32_t>(_mm_cvtsi128_si32(rlo)) ^ m4;
                const uint8_t u0 = static_cast<uint8_t>(u4 & 0xFFu);
                const uint8_t u1 = static_cast<uint8_t>((u4 >> 8u) & 0xFFu);
                const uint8_t u2 = static_cast<uint8_t>((u4 >> 16u) & 0xFFu);
                const uint8_t u3 = static_cast<uint8_t>((u4 >> 24u) & 0xFFu);
                Vec nlo = _mm_alignr_epi8(rhi, rlo, 4);
                Vec nhi = _mm_srli_si128(rhi, 4);
                {
                    const Vec tlo = loadu(gf.mul_lo16[u0]), thi = loadu(gf.mul_hi16[u0]);
                    nlo = _mm_xor_si128(nlo, nibble_map(loadu(plan.gen_step4_aes[0]), tlo, thi));
                    nhi = _mm_xor_si128(nhi, nibble_map(loadu(plan.gen_step4_aes[0] + 16u), tlo, thi));
                }
                {
                    const Vec tlo = loadu(gf.mul_lo16[u1]), thi = loadu(gf.mul_hi16[u1]);
                    nlo = _mm_xor_si128(nlo, nibble_map(loadu(plan.gen_step4_aes[1]), tlo, thi));
                    nhi = _mm_xor_si128(nhi, nibble_map(loadu(plan.gen_step4_aes[1] + 16u), tlo, thi));
                }
                {
                    const Vec tlo = loadu(gf.mul_lo16[u2]), thi = loadu(gf.mul_hi16[u2]);
                    nlo = _mm_xor_si128(nlo, nibble_map(loadu(plan.gen_step4_aes[2]), tlo, thi));
                    nhi = _mm_xor_si128(nhi, nibble_map(loadu(plan.gen_step4_aes[2] + 16u), tlo, thi));
                }
                {
                    const Vec tlo = loadu(gf.mul_lo16[u3]), thi = loadu(gf.mul_hi16[u3]);
                    const Vec p3_lo = _mm_xor_si128(_mm_shuffle_epi8(tlo, g3_lo_l), _mm_shuffle_epi8(thi, g3_lo_h));
                    const Vec p3_hi = sr32
                        ? _mm_or_si128(_mm_shuffle_epi8(p3_lo, rev15), _mm_slli_si128(_mm_cvtsi32_si128(static_cast<int>(u3)), 15))
                        : _mm_xor_si128(_mm_shuffle_epi8(tlo, g3_hi_l), _mm_shuffle_epi8(thi, g3_hi_h));
                    nlo = _mm_xor_si128(nlo, p3_lo);
                    nhi = _mm_xor_si128(nhi, p3_hi);
                }
                rlo = nlo;
                rhi = nhi;
            }
        }
        for (; j < plan.k; ++j) {
            const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(rlo) & 0xFF);
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
            const Vec s_lo = _mm_alignr_epi8(rhi, rlo, 1);
            const Vec s_hi = _mm_srli_si128(rhi, 1);
            const Vec tlo = loadu(gf.mul_lo16[fb]), thi = loadu(gf.mul_hi16[fb]);
            rlo = _mm_xor_si128(s_lo, _mm_xor_si128(_mm_shuffle_epi8(tlo, g3_lo_l), _mm_shuffle_epi8(thi, g3_lo_h)));
            rhi = _mm_xor_si128(s_hi, _mm_xor_si128(_mm_shuffle_epi8(tlo, g3_hi_l), _mm_shuffle_epi8(thi, g3_hi_h)));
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
                slo = _mm_xor_si128(_mm_xor_si128(t0, t1), _mm_xor_si128(_mm_xor_si128(t2, t3), set1(word_aes[j + 3u])));
            }
            for (; j < plan.n; ++j) {
                slo = _mm_xor_si128(mul_var(gf, slo, r1_lo), set1(word_aes[j]));
            }
        } else {
            const Vec r1_hi = loadu(plan.roots1_aes + 16u);
            const Vec r2_hi = loadu(plan.roots2_aes + 16u);
            const Vec r3_hi = loadu(plan.roots3_aes + 16u);
            const MulPrep r4p_hi = prep_mul_var(loadu(plan.roots4_aes + 16u));
            for (; j + 4u <= plan.n; j += 4u) {
                const uint8_t w0 = word_aes[j], w1 = word_aes[j + 1u], w2 = word_aes[j + 2u];
                const Vec t4 = set1(word_aes[j + 3u]);
                slo = _mm_xor_si128(_mm_xor_si128(mul_var_prepped(slo, r4p_lo), mul_const(gf, r3_lo, w0)),
                    _mm_xor_si128(_mm_xor_si128(mul_const(gf, r2_lo, w1), mul_const(gf, r1_lo, w2)), t4));
                shi = _mm_xor_si128(_mm_xor_si128(mul_var_prepped(shi, r4p_hi), mul_const(gf, r3_hi, w0)),
                    _mm_xor_si128(_mm_xor_si128(mul_const(gf, r2_hi, w1), mul_const(gf, r1_hi, w2)), t4));
            }
            for (; j < plan.n; ++j) {
                const Vec y = set1(word_aes[j]);
                slo = _mm_xor_si128(mul_var(gf, slo, r1_lo), y);
                shi = _mm_xor_si128(mul_var(gf, shi, r1_hi), y);
            }
        }
        for (uint32_t i = 0u; i < plan.r; ++i) {
            const Vec src = (i < 16u) ? slo : shi;
            const Vec shf = _mm_shuffle_epi8(src, _mm_cvtsi32_si128(static_cast<int>(i & 15u)));
            out_syn_aes[i] = static_cast<uint8_t>(_mm_cvtsi128_si32(shf) & 0xFF);
        }
    }

    static inline uint32_t ribm_r32_fast(
        const Gf8Tables &gf, uint32_t r, uint32_t e, const uint8_t *s_gamma, Rs1bSingleScratch *sc) noexcept {
        memset(sc->v_ribm, 0, 64u);
        memcpy(sc->v_ribm, s_gamma, r);
        sc->v_ribm[32] = 1u;

        // Build active byte mask for 0..r-1 in w0, w1
        uint8_t r_mask_bytes[32];
        for (uint32_t k = 0u; k < 32u; ++k) {
            r_mask_bytes[k] = (k < r) ? 0xFFu : 0x00u;
        }
        const Vec m_om0 = loadu(r_mask_bytes);
        const Vec m_om1 = loadu(r_mask_bytes + 16u);
        const Vec z = zero();

        Vec v0 = loadu(sc->v_ribm);
        Vec lane_word_1 = loadu(sc->v_ribm + 16u);
        Vec lane_word_2 = loadu(sc->v_ribm + 32u);
        Vec v3 = loadu(sc->v_ribm + 48u);

        Vec w0 = _mm_and_si128(m_om0, _mm_slli_si128(v0, 1));
        Vec w1 = _mm_and_si128(m_om1, _mm_alignr_epi8(lane_word_1, v0, 15));
        Vec w2 = _mm_slli_si128(lane_word_2, 1);
        Vec w3 = _mm_alignr_epi8(v3, lane_word_2, 15);

        uint8_t b = 1u;
        uint32_t L = 0u;
        for (uint32_t i = 0u; i < r - e; ++i) {
            const uint32_t idx = e + i;
            const Vec d_src = (idx < 16u) ? v0 : lane_word_1;
            const Vec d_shf = _mm_shuffle_epi8(d_src, _mm_cvtsi32_si128(static_cast<int>(idx & 15u)));
            const uint8_t d = static_cast<uint8_t>(_mm_cvtsi128_si32(d_shf) & 0xFF);

            const Vec blo = loadu(gf.mul_lo16[b]);
            const Vec bhi = loadu(gf.mul_hi16[b]);
            Vec n0 = nibble_map(v0, blo, bhi);
            Vec n1 = nibble_map(lane_word_1, blo, bhi);
            Vec n2 = nibble_map(lane_word_2, blo, bhi);
            Vec n3 = nibble_map(v3, blo, bhi);

            if (d != 0u) {
                const Vec dlo = loadu(gf.mul_lo16[d]);
                const Vec dhi = loadu(gf.mul_hi16[d]);
                n0 = _mm_xor_si128(n0, nibble_map(w0, dlo, dhi));
                n1 = _mm_xor_si128(n1, nibble_map(w1, dlo, dhi));
                n2 = _mm_xor_si128(n2, nibble_map(w2, dlo, dhi));
                n3 = _mm_xor_si128(n3, nibble_map(w3, dlo, dhi));
            }

            const bool swap = (d != 0u) && (2u * L <= i);
            const Vec b0 = swap ? v0 : w0;
            const Vec b1 = swap ? lane_word_1 : w1;
            const Vec b2 = swap ? lane_word_2 : w2;
            if (swap) {
                L = i + 1u - L;
                b = d;
            }
            w0 = _mm_and_si128(m_om0, _mm_slli_si128(b0, 1));
            w1 = _mm_and_si128(m_om1, _mm_alignr_epi8(b1, b0, 15));
            w2 = _mm_slli_si128(b2, 1);
            w3 = _mm_and_si128(_mm_set_epi32(0, 0, 0, 0xFF), _mm_srli_si128(b2, 15));

            v0 = n0;
            lane_word_1 = n1;
            lane_word_2 = n2;
            v3 = _mm_and_si128(_mm_set_epi32(0, 0, 0, 0xFF), n3);
            (void)z;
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
} // namespace k_ssse3

const Rs1bKernelTable kRs1bKernelsSsse3 = {
    &k_ssse3::map_basis_impl,
    &k_ssse3::transpose_rows_to_b64_impl,
    &k_ssse3::transpose_b64_to_rows_impl,
    &k_ssse3::encode_1cw_aes_impl,
    &k_ssse3::syndromes_1cw_aes_impl,
    &k_ssse3::decode_1cw_aes_impl,
    &k_ssse3::encode_batch64_aes_impl,
    &k_ssse3::decode_batch64_aes_impl,
    &k_ssse3::decode_gmd64_from_sgamma_aes_impl,
};

} // namespace bobcat::rs1b
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_rs1b_kernels_ssse3 = int; }
