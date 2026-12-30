/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — RS1B AVX2 + GFNI 256-bit kernel TU
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <immintrin.h>
#include <string.h>
#include "../core/simd_defaults.hpp"
#include "rs1b/field.hpp"
#include "rs1b/cantor11b.hpp"

#define BOBCAT_HAS_TU_GFNI 1
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx2,gfni"))), apply_to=function)
#endif
#include "rs1b/kernels.hpp"

namespace bobcat::rs1b {

namespace k_avx2_gfni {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 32u;
    using Vec = __m256i;
    static constexpr bool has_r128_fast = false;
    static constexpr bool has_ribm_r128_fast = false;
    static inline uint32_t ribm_r128_fast(const Gf8Tables &, uint32_t, uint32_t, const uint8_t *, Rs1bSingleScratch *) noexcept { return 0u; }
    static constexpr bool has_masked_store = false;
    static inline void encode_r128_fast(const Gf8Tables &, const Rs1bPlan &, const uint8_t *, uint8_t *) noexcept {}
    static inline void store_prefix(uint8_t *, Vec, uint32_t) noexcept {}
    static constexpr bool has_r32_fast = true;
    static constexpr bool has_batch64_sr_fast = true;

    static inline Vec loadu(const uint8_t *p) noexcept {
        return _mm256_loadu_si256(reinterpret_cast<const __m256i *>(p));
    }
    static inline void storeu(uint8_t *p, Vec v) noexcept {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(p), v);
    }
    static inline Vec zero() noexcept { return _mm256_setzero_si256(); }
    static inline Vec set1(uint8_t b) noexcept { return _mm256_set1_epi8(static_cast<char>(b)); }
    static inline Vec bit_xor(Vec a, Vec b) noexcept { return _mm256_xor_si256(a, b); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return _mm256_and_si256(a, b); }
    static inline Vec bit_or(Vec a, Vec b) noexcept { return _mm256_or_si256(a, b); }
    static inline Vec bit_andnot(Vec mask, Vec a) noexcept { return _mm256_andnot_si256(mask, a); }
    static inline Vec blend(Vec m, Vec f, Vec t) noexcept { return _mm256_blendv_epi8(f, t, m); }
    static inline Vec cmpeq_mask(Vec a, Vec b) noexcept { return _mm256_cmpeq_epi8(a, b); }
    static inline Vec cmple_u8_mask(Vec a, Vec b) noexcept {
        return _mm256_cmpeq_epi8(a, _mm256_min_epu8(a, b));
    }
    static inline Vec add_u8(Vec a, Vec b) noexcept { return _mm256_add_epi8(a, b); }
    static inline Vec sub_u8(Vec a, Vec b) noexcept { return _mm256_sub_epi8(a, b); }
    static inline bool any_nonzero(Vec v) noexcept {
        return static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, zero()))) != 0xFFFFFFFFu;
    }

    static inline Vec bcast128(const uint8_t *p16) noexcept {
        return _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(p16)));
    }

    static inline Vec nibble_map(Vec x, Vec tbl_lo, Vec tbl_hi) noexcept {
        const Vec m0f = _mm256_set1_epi8(0x0F);
        const Vec lo = _mm256_and_si256(x, m0f);
        const Vec hi = _mm256_and_si256(_mm256_srli_epi16(x, 4), m0f);
        return _mm256_xor_si256(_mm256_shuffle_epi8(tbl_lo, lo), _mm256_shuffle_epi8(tbl_hi, hi));
    }

    static inline Vec mul_const(const Gf8Tables &gf, Vec x, uint8_t c) noexcept {
#if 1
        (void)gf;
        return _mm256_gf2p8mul_epi8(x, set1(c));
#else
        if (c == 0u) {
            return zero();
        }
        return nibble_map(x, bcast128(gf.mul_lo16[c]), bcast128(gf.mul_hi16[c]));
#endif
    }

    static inline Vec mul_var(const Gf8Tables &gf, Vec a, Vec b) noexcept {
#if 1
        (void)gf;
        return _mm256_gf2p8mul_epi8(a, b);
#else
        (void)gf;
        const Vec z = zero();
        const Vec p1b = _mm256_set1_epi8(0x1B);
        Vec res = z;
        Vec by = b;
        for (uint32_t k = 0u; k < 8u; ++k) {
            if (k > 0u) {
                const Vec hi = _mm256_cmpgt_epi8(z, res);
                res = _mm256_xor_si256(_mm256_add_epi8(res, res), _mm256_and_si256(p1b, hi));
            }
            const Vec bm = _mm256_cmpgt_epi8(z, by);
            res = _mm256_xor_si256(res, _mm256_and_si256(a, bm));
            if (k < 7u) {
                by = _mm256_add_epi8(by, by);
            }
        }
        return res;
#endif
    }

    static inline Vec inv_aes(const Gf8Tables &gf, Vec x) noexcept {
#if 1
        const Vec ident = _mm256_set1_epi64x(static_cast<long long>(gf.affine_ident_u64));
        return _mm256_gf2p8affineinv_epi64_epi8(x, ident, 0);
#else
        const Vec x2 = mul_var(gf, x, x);
        const Vec x3 = mul_var(gf, x2, x);
        const Vec x6 = mul_var(gf, x3, x3);
        const Vec x7 = mul_var(gf, x6, x);
        const Vec x14 = mul_var(gf, x7, x7);
        const Vec x15 = mul_var(gf, x14, x);
        const Vec x30 = mul_var(gf, x15, x15);
        const Vec x60 = mul_var(gf, x30, x30);
        const Vec x63 = mul_var(gf, x60, x3);
        const Vec x126 = mul_var(gf, x63, x63);
        const Vec x127 = mul_var(gf, x126, x);
        return mul_var(gf, x127, x127);
#endif
    }

    static inline Vec map_basis_vec(const Gf8Tables &gf, Vec x, uint32_t rep_id, bool to_aes) noexcept {
#if 1
        const uint64_t m64 = to_aes ? gf.affine_to_aes_u64[rep_id] : gf.affine_from_aes_u64[rep_id];
        return _mm256_gf2p8affine_epi64_epi8(x, _mm256_set1_epi64x(static_cast<long long>(m64)), 0);
#else
        const Vec tlo = bcast128(to_aes ? gf.to_aes_lo16[rep_id] : gf.from_aes_lo16[rep_id]);
        const Vec thi = bcast128(to_aes ? gf.to_aes_hi16[rep_id] : gf.from_aes_hi16[rep_id]);
        return nibble_map(x, tlo, thi);
#endif
    }

    static inline uint8_t extract_byte32(Vec v, uint32_t idx) noexcept {
        const Vec perm = _mm256_permutevar8x32_epi32(v, _mm256_set1_epi32(static_cast<int>(idx >> 2u)));
        const uint32_t dw = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm256_castsi256_si128(perm)));
        return static_cast<uint8_t>((dw >> ((idx & 3u) * 8u)) & 0xFFu);
    }

    // Shift 32-byte register down by 1 byte: out[u] = v[u + 1] (u=0..30), out[31] = 0
    static inline Vec shift_down1_32(Vec v) noexcept {
        const Vec hi_to_lo = _mm256_permute2x128_si256(v, v, 0x81);
        return _mm256_alignr_epi8(hi_to_lo, v, 1);
    }

    // Shift 32-byte register up by 1 byte: out[0] = 0, out[u] = v[u - 1] (u=1..31)
    static inline Vec shift_up1_32(Vec v) noexcept {
        const Vec lo_to_hi = _mm256_permute2x128_si256(v, v, 0x08);
        return _mm256_alignr_epi8(v, lo_to_hi, 15);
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

    // 4-step streaming self-reciprocal circular-ring LFSR (r=16 & r=32, AVX2+GFNI):
    // Correspondence with Jeff Reid
    // Halves vgf2p8mulb vs baseline 4-step, cuts vpbroadcastb 8x, keeps a 1-2 KiB hot L1D ring,
    // and fits in 13 YMM registers with 0 spills on both GCC-13 and Clang-20.
    template <uint32_t R, bool Full64>
    __attribute__((noinline)) static void encode_batch64_sr4_ring(
        const Rs1bPlan &plan, Rs1bBatch64Scratch *sc) noexcept {
        static_assert(R == 16u || R == 32u);
        constexpr uint32_t H = R / 2u;
        constexpr uint32_t M = R - 1u;
        const uint32_t k = plan.k;
        const Vec z = zero();
        uint8_t (*ring)[64] = sc->par_T + 32u;
        const uint8_t *gen = plan.gen_aes;
        for (size_t off = 0u; off < 64u; off += 32u) {
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (uint32_t i = 0u; i < R; ++i) {
                storeu(ring[i] + off, z);
            }
            const Vec act = Full64 ? z : loadu(sc->active_mask + off);
            auto load_msg = [&](uint32_t row) noexcept -> Vec {
                Vec v = loadu(sc->rx_T[row] + off);
                if constexpr (!Full64) {
                    v = _mm256_and_si256(v, act);
                }
                return v;
            };
            uint32_t w = 0u;
            uint32_t j = 0u;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; j + 4u <= k; j += 4u) {
                const Vec vc0 = set1(gen[0]);
                const Vec vc1 = set1(gen[1]);
                const Vec vc2 = set1(gen[2]);
                const Vec fb0 = _mm256_xor_si256(load_msg(j + 0u), loadu(ring[w + 0u] + off));
                const Vec m0_0 = _mm256_gf2p8mul_epi8(fb0, vc0);
                const Vec fb1 = _mm256_xor_si256(_mm256_xor_si256(load_msg(j + 1u), loadu(ring[w + 1u] + off)), m0_0);
                const Vec m0_1 = _mm256_gf2p8mul_epi8(fb0, vc1);
                const Vec m1_0 = _mm256_gf2p8mul_epi8(fb1, vc0);
                const Vec fb2 = _mm256_xor_si256(
                    _mm256_xor_si256(load_msg(j + 2u), loadu(ring[w + 2u] + off)),
                    _mm256_xor_si256(m0_1, m1_0));
                const Vec m0_2 = _mm256_gf2p8mul_epi8(fb0, vc2);
                const Vec m1_1 = _mm256_gf2p8mul_epi8(fb1, vc1);
                const Vec m2_0 = _mm256_gf2p8mul_epi8(fb2, vc0);
                const Vec fb3 = _mm256_xor_si256(
                    _mm256_xor_si256(load_msg(j + 3u), loadu(ring[w + 3u] + off)),
                    _mm256_xor_si256(m0_2, _mm256_xor_si256(m1_1, m2_0)));

                const Vec m3_0 = _mm256_gf2p8mul_epi8(fb3, vc0);
                storeu(ring[w + 3u] + off, fb3);
                storeu(ring[w + 2u] + off, _mm256_xor_si256(fb2, m3_0));
                Vec L0 = m3_0;
                Vec R2 = _mm256_xor_si256(fb1, m2_0);
                Vec R1 = _mm256_xor_si256(fb0, m1_0);
                Vec R0 = m0_0;

                const Vec m2_1 = _mm256_gf2p8mul_epi8(fb2, vc1);
                const Vec m3_1 = _mm256_gf2p8mul_epi8(fb3, vc1);
                storeu(ring[w + 1u] + off, _mm256_xor_si256(R2, m3_1));
                Vec L1 = _mm256_xor_si256(L0, m2_1);
                L0 = m3_1;
                R2 = _mm256_xor_si256(R1, m2_1);
                R1 = _mm256_xor_si256(R0, m1_1);
                R0 = m0_1;

                const Vec m1_2 = _mm256_gf2p8mul_epi8(fb1, vc2);
                const Vec m2_2 = _mm256_gf2p8mul_epi8(fb2, vc2);
                const Vec m3_2 = _mm256_gf2p8mul_epi8(fb3, vc2);
                storeu(ring[w + 0u] + off, _mm256_xor_si256(R2, m3_2));
                Vec L2 = _mm256_xor_si256(L1, m1_2);
                L1 = _mm256_xor_si256(L0, m2_2);
                L0 = m3_2;
                R2 = _mm256_xor_si256(R1, m2_2);
                R1 = _mm256_xor_si256(R0, m1_2);
                R0 = m0_2;

                w = (w + 4u) & M;
                #if defined(__clang__)
                #pragma clang loop unroll(disable)
                #endif
                for (uint32_t i = 3u; i < H - 1u; ++i) {
                    const Vec vc = set1(gen[i]);
                    const Vec m0 = _mm256_gf2p8mul_epi8(fb0, vc);
                    const Vec m1 = _mm256_gf2p8mul_epi8(fb1, vc);
                    const Vec m2 = _mm256_gf2p8mul_epi8(fb2, vc);
                    const Vec m3 = _mm256_gf2p8mul_epi8(fb3, vc);

                    const uint32_t il = (w + (i - 3u)) & M;
                    storeu(ring[il] + off, _mm256_xor_si256(loadu(ring[il] + off), _mm256_xor_si256(L2, m0)));
                    L2 = _mm256_xor_si256(L1, m1);
                    L1 = _mm256_xor_si256(L0, m2);
                    L0 = m3;

                    const uint32_t ir = (w + (R - 2u) - i) & M;
                    storeu(ring[ir] + off, _mm256_xor_si256(loadu(ring[ir] + off), _mm256_xor_si256(R2, m3)));
                    R2 = _mm256_xor_si256(R1, m2);
                    R1 = _mm256_xor_si256(R0, m1);
                    R0 = m0;
                }
                {
                    const Vec vc = set1(gen[H - 1u]);
                    const Vec m0 = _mm256_gf2p8mul_epi8(fb0, vc);
                    const Vec m1 = _mm256_gf2p8mul_epi8(fb1, vc);
                    const Vec m2 = _mm256_gf2p8mul_epi8(fb2, vc);
                    const Vec m3 = _mm256_gf2p8mul_epi8(fb3, vc);
                    const uint32_t s0 = (w + H - 4u) & M;
                    const uint32_t s1 = (w + H - 3u) & M;
                    const uint32_t s2 = (w + H - 2u) & M;
                    const uint32_t s3 = (w + H - 1u) & M;
                    storeu(ring[s0] + off, _mm256_xor_si256(loadu(ring[s0] + off), _mm256_xor_si256(L2, m0)));
                    storeu(ring[s1] + off, _mm256_xor_si256(loadu(ring[s1] + off), _mm256_xor_si256(_mm256_xor_si256(L1, m1), R0)));
                    storeu(ring[s2] + off, _mm256_xor_si256(loadu(ring[s2] + off), _mm256_xor_si256(_mm256_xor_si256(L0, m2), R1)));
                    storeu(ring[s3] + off, _mm256_xor_si256(loadu(ring[s3] + off), _mm256_xor_si256(R2, m3)));
                }
            }
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; j < k; ++j) {
                const Vec fb = _mm256_xor_si256(load_msg(j), loadu(ring[w] + off));
                storeu(ring[w] + off, fb);
                #if defined(__clang__)
                #pragma clang loop unroll(disable)
                #endif
                for (uint32_t i = 0u; i < H - 1u; ++i) {
                    const Vec m = _mm256_gf2p8mul_epi8(fb, set1(gen[i]));
                    const uint32_t a = (w + 1u + i) & M;
                    const uint32_t b = (w + M - i) & M;
                    storeu(ring[a] + off, _mm256_xor_si256(loadu(ring[a] + off), m));
                    storeu(ring[b] + off, _mm256_xor_si256(loadu(ring[b] + off), m));
                }
                const Vec m = _mm256_gf2p8mul_epi8(fb, set1(gen[H - 1u]));
                const uint32_t mid = (w + H) & M;
                storeu(ring[mid] + off, _mm256_xor_si256(loadu(ring[mid] + off), m));
                w = (w + 1u) & M;
            }
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (uint32_t i = 0u; i < R; ++i) {
                storeu(sc->par_T[i] + off, loadu(ring[(w + i) & M] + off));
            }
        }
    }

    static inline void encode_batch64_sr_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, size_t lanes, Rs1bBatch64Scratch *sc) noexcept {
        (void)gf;
        if (plan.r == 16u) {
            if (lanes == 64u) {
                encode_batch64_sr4_ring<16u, true>(plan, sc);
            } else {
                encode_batch64_sr4_ring<16u, false>(plan, sc);
            }
        } else {
            if (lanes == 64u) {
                encode_batch64_sr4_ring<32u, true>(plan, sc);
            } else {
                encode_batch64_sr4_ring<32u, false>(plan, sc);
            }
        }
    }

    __attribute__((noinline)) static void encode_r16_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *msg_aes, uint8_t *parity_aes) noexcept {
        (void)gf;

            const __m128i g3 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(plan.gen_aes));
            __m128i rem = _mm_setzero_si128();
            uint32_t j = 0u;
            if (plan.r >= 4u) {
                const __m128i g0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(plan.gen_step4_aes[0]));
                const __m128i g1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(plan.gen_step4_aes[1]));
                const __m128i g2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(plan.gen_step4_aes[2]));
                const __m128i sh0 = _mm_setzero_si128();
                const __m128i sh1 = _mm_set1_epi8(1);
                const __m128i sh2 = _mm_set1_epi8(2);
                const __m128i sh3 = _mm_set1_epi8(3);
                for (; j + 4u <= plan.k; j += 4u) {
                    uint32_t m4 = 0u;
                    memcpy(&m4, msg_aes + j, 4u);
                    const __m128i u128 = _mm_xor_si128(rem, _mm_cvtsi32_si128(static_cast<int>(m4)));
                    const __m128i b0 = _mm_shuffle_epi8(u128, sh0);
                    const __m128i b1 = _mm_shuffle_epi8(u128, sh1);
                    const __m128i b2 = _mm_shuffle_epi8(u128, sh2);
                    const __m128i b3 = _mm_shuffle_epi8(u128, sh3);
                    const __m128i rem_sh4 = _mm_srli_si128(rem, 4);
                    const __m128i p01 = _mm_xor_si128(_mm_gf2p8mul_epi8(g0, b0), _mm_gf2p8mul_epi8(g1, b1));
                    const __m128i p23 = _mm_xor_si128(_mm_gf2p8mul_epi8(g2, b2), _mm_gf2p8mul_epi8(g3, b3));
                    rem = _mm_xor_si128(rem_sh4, _mm_xor_si128(p01, p23));
                }
            }
            for (; j < plan.k; ++j) {
                const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(rem) & 0xFF);
                const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
                rem = _mm_xor_si128(_mm_srli_si128(rem, 1), _mm_gf2p8mul_epi8(g3, _mm_set1_epi8(static_cast<char>(fb))));
            }
            alignas(16) uint8_t tmp[16];
            _mm_storeu_si128(reinterpret_cast<__m128i *>(tmp), rem);
            memcpy(parity_aes, tmp, plan.r);
    }

    static inline void encode_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *msg_aes, uint8_t *parity_aes) noexcept {
        if (plan.r <= 16u) {
            encode_r16_fast(gf, plan, msg_aes, parity_aes);
            return;
        }
        const Vec g3 = loadu(plan.gen_aes);
        Vec rem = zero();
        uint32_t j = 0u;
        if (plan.r >= 4u) {
            const Vec g0 = loadu(plan.gen_step4_aes[0]);
            const Vec g1 = loadu(plan.gen_step4_aes[1]);
            const Vec g2 = loadu(plan.gen_step4_aes[2]);
            const Vec sh0 = zero();
            const Vec sh1 = set1(1u);
            const Vec sh2 = set1(2u);
            const Vec sh3 = set1(3u);
            for (; j + 4u <= plan.k; j += 4u) {
                uint32_t m4 = 0u;
                memcpy(&m4, msg_aes + j, 4u);
                const __m128i u128 = _mm_xor_si128(_mm256_castsi256_si128(rem), _mm_cvtsi32_si128(static_cast<int>(m4)));
                const Vec u_dup = _mm256_inserti128_si256(_mm256_castsi128_si256(u128), u128, 1);
                const Vec b0 = _mm256_shuffle_epi8(u_dup, sh0);
                const Vec b1 = _mm256_shuffle_epi8(u_dup, sh1);
                const Vec b2 = _mm256_shuffle_epi8(u_dup, sh2);
                const Vec b3 = _mm256_shuffle_epi8(u_dup, sh3);
                const Vec hi_to_lo = _mm256_permute2x128_si256(rem, rem, 0x81);
                const Vec rem_sh4 = _mm256_alignr_epi8(hi_to_lo, rem, 4);
                const Vec p01 = _mm256_xor_si256(_mm256_gf2p8mul_epi8(g0, b0), _mm256_gf2p8mul_epi8(g1, b1));
                const Vec p23 = _mm256_xor_si256(_mm256_gf2p8mul_epi8(g2, b2), _mm256_gf2p8mul_epi8(g3, b3));
                rem = _mm256_xor_si256(rem_sh4, _mm256_xor_si256(p01, p23));
            }
        }
        for (; j < plan.k; ++j) {
            const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(_mm256_castsi256_si128(rem)) & 0xFF);
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
            rem = _mm256_xor_si256(shift_down1_32(rem), mul_const(gf, g3, fb));
        }
        alignas(32) uint8_t tmp[32];
        storeu(tmp, rem);
        memcpy(parity_aes, tmp, plan.r);
    }

    static inline void syndromes_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *word_aes, uint8_t *out_syn_aes) noexcept {
        const Vec r1 = loadu(plan.roots1_aes);
        const Vec r2 = loadu(plan.roots2_aes);
        const Vec r3 = loadu(plan.roots3_aes);
        const Vec r4 = loadu(plan.roots4_aes);
        Vec acc = set1(word_aes[0]);
        uint32_t j = 1u;
        for (; j + 4u <= plan.n; j += 4u) {
            const Vec t0 = mul_var(gf, acc, r4);
            const Vec t1 = mul_const(gf, r3, word_aes[j]);
            const Vec t2 = mul_const(gf, r2, word_aes[j + 1u]);
            const Vec t3 = mul_const(gf, r1, word_aes[j + 2u]);
            const Vec t4 = set1(word_aes[j + 3u]);
            acc = _mm256_xor_si256(_mm256_xor_si256(t0, t1), _mm256_xor_si256(_mm256_xor_si256(t2, t3), t4));
        }
        for (; j < plan.n; ++j) {
            acc = _mm256_xor_si256(mul_var(gf, acc, r1), set1(word_aes[j]));
        }
        if (plan.r == 32u) {
            storeu(out_syn_aes, acc);
        } else {
            for (uint32_t i = 0u; i < plan.r; ++i) {
                out_syn_aes[i] = extract_byte32(acc, i);
            }
        }
    }

    static inline uint32_t ribm_r32_fast(
        const Gf8Tables &gf, uint32_t r, uint32_t e, const uint8_t *s_gamma, Rs1bSingleScratch *sc) noexcept {
        memset(sc->v_ribm, 0, 64u);
        memcpy(sc->v_ribm, s_gamma, r);
        sc->v_ribm[32] = 1u;

        uint8_t mask_om_bytes[32];
        uint8_t mask_loc_bytes[32];
        for (uint32_t k = 0u; k < 32u; ++k) {
            mask_om_bytes[k] = (k < r) ? 0xFFu : 0x00u;
            mask_loc_bytes[k] = (k < 17u) ? 0xFFu : 0x00u;
        }
        const Vec m_om = loadu(mask_om_bytes);
        const Vec m_loc = loadu(mask_loc_bytes);

        Vec v_om = loadu(sc->v_ribm);
        Vec v_loc = loadu(sc->v_ribm + 32u);
        Vec w_om = _mm256_and_si256(m_om, shift_up1_32(v_om));
        Vec w_loc = _mm256_and_si256(m_loc, shift_up1_32(v_loc));

        uint8_t b = 1u;
        uint32_t L = 0u;
        for (uint32_t i = 0u; i < r - e; ++i) {
            const uint8_t d = extract_byte32(v_om, e + i);
            const Vec n_om = _mm256_xor_si256(mul_const(gf, v_om, b), mul_const(gf, w_om, d));
            const Vec n_loc = _mm256_xor_si256(mul_const(gf, v_loc, b), mul_const(gf, w_loc, d));

            const bool swap = (d != 0u) && (2u * L <= i);
            const Vec b_om = swap ? v_om : w_om;
            const Vec b_loc = swap ? v_loc : w_loc;
            if (swap) {
                L = i + 1u - L;
                b = d;
            }
            w_om = _mm256_and_si256(m_om, shift_up1_32(b_om));
            w_loc = _mm256_and_si256(m_loc, shift_up1_32(b_loc));
            v_om = n_om;
            v_loc = n_loc;
        }

        storeu(sc->v_ribm, v_om);
        storeu(sc->v_ribm + 32u, v_loc);
        return L;
    }
};

#include "rs1b/kernels/engine_common.inl"

} // namespace
} // namespace k_avx2_gfni

const Rs1bKernelTable kRs1bKernelsAvx2Gfni = {
    &k_avx2_gfni::map_basis_impl,
    &k_avx2_gfni::transpose_rows_to_b64_impl,
    &k_avx2_gfni::transpose_b64_to_rows_impl,
    &k_avx2_gfni::encode_1cw_aes_impl,
    &k_avx2_gfni::syndromes_1cw_aes_impl,
    &k_avx2_gfni::decode_1cw_aes_impl,
    &k_avx2_gfni::encode_batch64_aes_impl,
    &k_avx2_gfni::decode_batch64_aes_impl,
    &k_avx2_gfni::decode_gmd64_from_sgamma_aes_impl,
};

} // namespace bobcat::rs1b
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#undef BOBCAT_HAS_TU_GFNI
#endif
namespace bobcat { using bobcat_tu_anchor_rs1b_kernels_avx2_gfni = int; }
