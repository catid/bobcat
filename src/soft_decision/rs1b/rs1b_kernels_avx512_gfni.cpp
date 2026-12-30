/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — RS1B AVX-512 + GFNI 512-bit kernel TU (-mno-avx512dq clean, zero ZMM spills)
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
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl,gfni"))), apply_to=function)
#endif
#include "rs1b/kernels.hpp"

namespace bobcat::rs1b {

namespace k_avx512_gfni {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 64u;
    using Vec = __m512i;
    static constexpr bool has_r128_fast = true;
    static constexpr bool has_ribm_r128_fast = true;
    static inline Vec shift_up1_64(Vec hi, Vec lo) noexcept {
        const Vec perm = _mm512_setr_epi32(
            12, 13, 14, 15,
            16, 17, 18, 19,
            20, 21, 22, 23,
            24, 25, 26, 27
        );
        const Vec prev16 = _mm512_permutex2var_epi32(lo, perm, hi);
        return _mm512_alignr_epi8(hi, prev16, 15);
    }
    static inline uint32_t ribm_r128_fast(
        const Gf8Tables &gf, uint32_t r, uint32_t e, const uint8_t *s_gamma, Rs1bSingleScratch *sc) noexcept {
        memset(sc->omega, 0, 128u);
        memset(sc->c_loc, 0, 128u);
        memcpy(sc->omega, s_gamma, r);
        sc->c_loc[0] = 1u;

        const Vec z = zero();
        const __mmask64 m_om0 = (r >= 64u) ? ~__mmask64{0} : ((__mmask64{1} << r) - 1ULL);
        const __mmask64 m_om1 = (r <= 64u) ? __mmask64{0} : ((r >= 128u) ? ~__mmask64{0} : ((__mmask64{1} << (r - 64u)) - 1ULL));
        const uint32_t loc_cap = ((r - e) >> 1u) + 2u;
        const __mmask64 m_loc0 = (loc_cap >= 64u) ? ~__mmask64{0} : ((__mmask64{1} << loc_cap) - 1ULL);

        Vec vo0 = loadu(sc->omega);
        Vec vo1 = loadu(sc->omega + 64u);
        Vec vl0 = loadu(sc->c_loc);
        uint8_t vl64 = 0u;
        uint8_t wl64 = 0u;

        Vec wo0 = _mm512_maskz_mov_epi8(m_om0, shift_up1_64(vo0, z));
        Vec wo1 = _mm512_maskz_mov_epi8(m_om1, shift_up1_64(vo1, vo0));
        Vec wl0 = _mm512_maskz_mov_epi8(m_loc0, shift_up1_64(vl0, z));

        uint8_t b = 1u;
        uint32_t L = 0u;
        for (uint32_t i = 0u; i < r - e; ++i) {
            const uint32_t idx = e + i;
            const uint8_t d = (idx < 64u) ? extract_byte512(vo0, idx) : extract_byte512(vo1, idx - 64u);
            const Vec no0 = _mm512_xor_si512(mul_const(gf, vo0, b), mul_const(gf, wo0, d));
            const Vec no1 = _mm512_xor_si512(mul_const(gf, vo1, b), mul_const(gf, wo1, d));
            const Vec nl0 = _mm512_xor_si512(mul_const(gf, vl0, b), mul_const(gf, wl0, d));
            const uint8_t nl64 = static_cast<uint8_t>(aes_mul_scalar(gf, b, vl64) ^ aes_mul_scalar(gf, d, wl64));

            const bool swap = (d != 0u) && (2u * L <= i);
            const Vec bo0 = swap ? vo0 : wo0;
            const Vec bo1 = swap ? vo1 : wo1;
            const Vec bl0 = swap ? vl0 : wl0;
            if (swap) {
                L = i + 1u - L;
                b = d;
            }
            wl64 = (loc_cap > 64u) ? extract_byte512(bl0, 63u) : 0u;
            wo0 = _mm512_maskz_mov_epi8(m_om0, shift_up1_64(bo0, z));
            wo1 = _mm512_maskz_mov_epi8(m_om1, shift_up1_64(bo1, bo0));
            wl0 = _mm512_maskz_mov_epi8(m_loc0, shift_up1_64(bl0, z));
            vo0 = _mm512_maskz_mov_epi8(m_om0, no0);
            vo1 = _mm512_maskz_mov_epi8(m_om1, no1);
            vl0 = _mm512_maskz_mov_epi8(m_loc0, nl0);
            vl64 = nl64;
        }

        storeu(sc->omega, vo0);
        storeu(sc->omega + 64u, vo1);
        storeu(sc->c_loc, vl0);
        sc->c_loc[64] = vl64;
        return L;
    }
    static constexpr bool has_masked_store = true;
    static inline void store_prefix(uint8_t *p, Vec v, uint32_t count) noexcept {
        const __mmask64 m = (count >= 64u) ? ~__mmask64{0} : ((__mmask64{1} << count) - 1ULL);
        _mm512_mask_storeu_epi8(p, m, v);
    }
    static inline void encode_r128_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *msg_aes, uint8_t *parity_aes) noexcept {
        const Vec g3_0 = loadu(plan.gen_aes);
        const Vec g3_1 = loadu(plan.gen_aes + 64u);
        const Vec g0_0 = loadu(plan.gen_step4_aes[0]);
        const Vec g0_1 = loadu(plan.gen_step4_aes[0] + 64u);
        const Vec g1_0 = loadu(plan.gen_step4_aes[1]);
        const Vec g1_1 = loadu(plan.gen_step4_aes[1] + 64u);
        const Vec g2_0 = loadu(plan.gen_step4_aes[2]);
        const Vec g2_1 = loadu(plan.gen_step4_aes[2] + 64u);
        const Vec z = zero();
        Vec rem0 = z;
        Vec rem1 = z;
        uint32_t j = 0u;
        for (; j + 4u <= plan.k; j += 4u) {
            uint32_t m4 = 0u;
            memcpy(&m4, msg_aes + j, 4u);
            const uint32_t u4 = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm512_castsi512_si128(rem0))) ^ m4;
            const Vec b0 = set1(static_cast<uint8_t>(u4 & 0xFFu));
            const Vec b1 = set1(static_cast<uint8_t>((u4 >> 8u) & 0xFFu));
            const Vec b2 = set1(static_cast<uint8_t>((u4 >> 16u) & 0xFFu));
            const Vec b3 = set1(static_cast<uint8_t>((u4 >> 24u) & 0xFFu));
            const Vec s0 = _mm512_alignr_epi32(rem1, rem0, 1);
            const Vec s1 = _mm512_alignr_epi32(z, rem1, 1);
            const Vec p01_0 = _mm512_ternarylogic_epi64(
                s0, _mm512_gf2p8mul_epi8(g0_0, b0), _mm512_gf2p8mul_epi8(g1_0, b1), 0x96);
            rem0 = _mm512_ternarylogic_epi64(
                p01_0, _mm512_gf2p8mul_epi8(g2_0, b2), _mm512_gf2p8mul_epi8(g3_0, b3), 0x96);
            const Vec p01_1 = _mm512_ternarylogic_epi64(
                s1, _mm512_gf2p8mul_epi8(g0_1, b0), _mm512_gf2p8mul_epi8(g1_1, b1), 0x96);
            rem1 = _mm512_ternarylogic_epi64(
                p01_1, _mm512_gf2p8mul_epi8(g2_1, b2), _mm512_gf2p8mul_epi8(g3_1, b3), 0x96);
        }
        for (; j < plan.k; ++j) {
            const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(_mm512_castsi512_si128(rem0)) & 0xFF);
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
            // Shift 128-byte (rem0, rem1) down by 1 byte in registers via 16B lane alignr!
            const Vec cross0 = _mm512_alignr_epi32(rem1, rem0, 4);
            const Vec cross1 = _mm512_alignr_epi32(z, rem1, 4);
            const Vec s0 = _mm512_alignr_epi8(cross0, rem0, 1);
            const Vec s1 = _mm512_alignr_epi8(cross1, rem1, 1);
            rem0 = _mm512_xor_si512(s0, mul_const(gf, g3_0, fb));
            rem1 = _mm512_xor_si512(s1, mul_const(gf, g3_1, fb));
        }
        if (plan.r <= 64u) {
            store_prefix(parity_aes, rem0, plan.r);
        } else {
            storeu(parity_aes, rem0);
            store_prefix(parity_aes + 64u, rem1, plan.r - 64u);
        }
    }
    static constexpr bool has_r32_fast = true;
    static constexpr bool has_batch64_sr_fast = true;

    static inline Vec loadu(const uint8_t *p) noexcept {
        return _mm512_loadu_si512(reinterpret_cast<const void *>(p));
    }
    static inline void storeu(uint8_t *p, Vec v) noexcept {
        _mm512_storeu_si512(reinterpret_cast<void *>(p), v);
    }
    static inline Vec zero() noexcept { return _mm512_setzero_si512(); }
    static inline Vec set1(uint8_t b) noexcept { return _mm512_set1_epi8(static_cast<char>(b)); }
    static inline Vec bit_xor(Vec a, Vec b) noexcept { return _mm512_xor_si512(a, b); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return _mm512_and_si512(a, b); }
    static inline Vec bit_or(Vec a, Vec b) noexcept { return _mm512_or_si512(a, b); }
    static inline Vec bit_andnot(Vec mask, Vec a) noexcept { return _mm512_andnot_si512(mask, a); }
    static inline Vec blend(Vec m, Vec f, Vec t) noexcept {
        return _mm512_mask_blend_epi8(_mm512_cmpgt_epi8_mask(zero(), m), f, t);
    }
    static inline Vec mask64_to_vec(__mmask64 k) noexcept {
        return _mm512_maskz_set1_epi8(k, static_cast<char>(0xFF));
    }
    static inline Vec cmpeq_mask(Vec a, Vec b) noexcept {
        return mask64_to_vec(_mm512_cmpeq_epi8_mask(a, b));
    }
    static inline Vec cmple_u8_mask(Vec a, Vec b) noexcept {
        return mask64_to_vec(_mm512_cmple_epu8_mask(a, b));
    }
    static inline Vec add_u8(Vec a, Vec b) noexcept { return _mm512_add_epi8(a, b); }
    static inline Vec sub_u8(Vec a, Vec b) noexcept { return _mm512_sub_epi8(a, b); }
    static inline bool any_nonzero(Vec v) noexcept {
        __m256i m = _mm256_or_si256(_mm512_castsi512_si256(v), _mm512_extracti64x4_epi64(v, 1));
        __asm__ volatile("" : "+x"(m));
        return _mm256_testz_si256(m, m) == 0;
    }

    static inline Vec bcast128_512(const uint8_t *p16) noexcept {
        return _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(p16)));
    }

    static inline Vec nibble_map512(Vec x, Vec tbl_lo, Vec tbl_hi) noexcept {
        const Vec m0f = _mm512_set1_epi8(0x0F);
        const Vec lo = _mm512_and_si512(x, m0f);
        const Vec hi = _mm512_and_si512(_mm512_srli_epi16(x, 4), m0f);
        return _mm512_xor_si512(_mm512_shuffle_epi8(tbl_lo, lo), _mm512_shuffle_epi8(tbl_hi, hi));
    }

    static inline Vec mul_const(const Gf8Tables &gf, Vec x, uint8_t c) noexcept {
#if 1
        (void)gf;
        return _mm512_gf2p8mul_epi8(x, set1(c));
#else
        if (c == 0u) {
            return zero();
        }
        return nibble_map512(x, bcast128_512(gf.mul_lo16[c]), bcast128_512(gf.mul_hi16[c]));
#endif
    }

    static inline Vec mul_var(const Gf8Tables &gf, Vec a, Vec b) noexcept {
#if 1
        (void)gf;
        return _mm512_gf2p8mul_epi8(a, b);
#else
        (void)gf;
        const Vec z = zero();
        const Vec p1b = _mm512_set1_epi8(0x1B);
        Vec res = z;
        Vec by = b;
        for (uint32_t k = 0u; k < 8u; ++k) {
            if (k > 0u) {
                const __mmask64 hi = _mm512_cmpgt_epi8_mask(z, res);
                const Vec sh = _mm512_add_epi8(res, res);
                res = _mm512_xor_si512(sh, _mm512_maskz_mov_epi8(hi, p1b));
            }
            const __mmask64 bm = _mm512_cmpgt_epi8_mask(z, by);
            res = _mm512_xor_si512(res, _mm512_maskz_mov_epi8(bm, a));
            if (k < 7u) {
                by = _mm512_add_epi8(by, by);
            }
        }
        return res;
#endif
    }

    static inline Vec inv_aes(const Gf8Tables &gf, Vec x) noexcept {
#if 1
        const Vec ident = _mm512_set1_epi64(static_cast<long long>(gf.affine_ident_u64));
        return _mm512_gf2p8affineinv_epi64_epi8(x, ident, 0);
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
        return _mm512_gf2p8affine_epi64_epi8(x, _mm512_set1_epi64(static_cast<long long>(m64)), 0);
#else
        const Vec tlo = bcast128_512(to_aes ? gf.to_aes_lo16[rep_id] : gf.from_aes_lo16[rep_id]);
        const Vec thi = bcast128_512(to_aes ? gf.to_aes_hi16[rep_id] : gf.from_aes_hi16[rep_id]);
        return nibble_map512(x, tlo, thi);
#endif
    }

    static inline uint8_t extract_byte512(Vec v, uint32_t idx) noexcept {
        const Vec perm = _mm512_permutexvar_epi32(_mm512_set1_epi32(static_cast<int>(idx >> 2u)), v);
        const uint32_t dw = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm512_castsi512_si128(perm)));
        return static_cast<uint8_t>((dw >> ((idx & 3u) * 8u)) & 0xFFu);
    }

    static inline __m256i mul_const_256(const Gf8Tables &gf, __m256i x, uint8_t c) noexcept {
#if 1
        (void)gf;
        return _mm256_gf2p8mul_epi8(x, _mm256_set1_epi8(static_cast<char>(c)));
#else
        if (c == 0u) {
            return _mm256_setzero_si256();
        }
        const __m256i m0f = _mm256_set1_epi8(0x0F);
        const __m256i tlo = _mm256_broadcastsi128_si256(
            _mm_loadu_si128(reinterpret_cast<const __m128i *>(gf.mul_lo16[c])));
        const __m256i thi = _mm256_broadcastsi128_si256(
            _mm_loadu_si128(reinterpret_cast<const __m128i *>(gf.mul_hi16[c])));
        const __m256i lo = _mm256_and_si256(x, m0f);
        const __m256i hi = _mm256_and_si256(_mm256_srli_epi16(x, 4), m0f);
        return _mm256_xor_si256(_mm256_shuffle_epi8(tlo, lo), _mm256_shuffle_epi8(thi, hi));
#endif
    }

    static inline __m256i mul_var_256(const Gf8Tables &gf, __m256i a, __m256i b) noexcept {
#if 1
        (void)gf;
        return _mm256_gf2p8mul_epi8(a, b);
#else
        (void)gf;
        const __m256i z = _mm256_setzero_si256();
        const __m256i p1b = _mm256_set1_epi8(0x1B);
        __m256i res = z;
        __m256i by = b;
        for (uint32_t k = 0u; k < 8u; ++k) {
            if (k > 0u) {
                const __m256i hi = _mm256_cmpgt_epi8(z, res);
                res = _mm256_xor_si256(_mm256_add_epi8(res, res), _mm256_and_si256(p1b, hi));
            }
            const __m256i bm = _mm256_cmpgt_epi8(z, by);
            res = _mm256_xor_si256(res, _mm256_and_si256(a, bm));
            if (k < 7u) {
                by = _mm256_add_epi8(by, by);
            }
        }
        return res;
#endif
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

    // Self-reciprocal 27/32-ZMM pinned, retimed vpternlogq & statically-rotated r=16 LFSR:
    // Correspondence with Jeff Reid
    // Pins all 8 symmetric GFNI constants (vc0..vc7) + 16 parity state vectors (x0..x15) in ZMMs
    // across the 16-way statically rotated main loop (27/32 ZMMs peak, 0 spills, 0 vmovdqa64 shift
    // copies), retimes rx_T[j+1] into vpternlogq(x1, m0, d_next, 0x96) (5c -> 4c critical path,
    // hidden load latency), and finishes the <=15-byte tail with memory-folded cv[0..7] (18/32 ZMMs).
    __attribute__((noinline)) static void encode_batch64_sr_r16(
        const Rs1bPlan &plan, size_t lanes, Rs1bBatch64Scratch *sc) noexcept {
        const __mmask64 lane_mask = (lanes >= 64u) ? ~__mmask64{0} : ((__mmask64{1} << lanes) - 1ULL);
        const uint32_t k = plan.k;
        const Vec z = zero();
        if (k == 0u) {
            for (uint32_t i = 0u; i < 16u; ++i) {
                storeu(sc->par_T[i], z);
            }
            return;
        }

        uint8_t (*cv)[64] = sc->par_T + 32u;
        for (uint32_t i = 0u; i < 8u; ++i) {
            storeu(cv[i], set1(plan.gen_aes[i]));
        }
        __asm__ volatile("" : "+r"(cv) :: "memory");

        Vec x0 = _mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[0]);
        Vec x1 = z, x2 = z, x3 = z, x4 = z, x5 = z, x6 = z, x7 = z;
        Vec x8 = z, x9 = z, x10 = z, x11 = z, x12 = z, x13 = z, x14 = z, x15 = z;

        uint32_t j = 0u;
        if (k > 16u) {
            const Vec vc0 = loadu(cv[0]);
            const Vec vc1 = loadu(cv[1]);
            const Vec vc2 = loadu(cv[2]);
            const Vec vc3 = loadu(cv[3]);
            const Vec vc4 = loadu(cv[4]);
            const Vec vc5 = loadu(cv[5]);
            const Vec vc6 = loadu(cv[6]);
            const Vec vc7 = loadu(cv[7]);

            #define BOBCAT_SR16_STEP_LOAD(A0,A1,A2,A3,A4,A5,A6,A7,A8,A9,A10,A11,A12,A13,A14,A15, NEXT_IDX) \
                do {                                                                                       \
                    const uint8_t *rxp_ = sc->rx_T[(NEXT_IDX)];                                            \
                    __asm__ volatile("" : "+v"(A0), "+r"(rxp_));                                           \
                    const Vec dn_ = _mm512_maskz_loadu_epi8(lane_mask, rxp_);                              \
                    const Vec p0_ = _mm512_gf2p8mul_epi8(A0, vc0);                                         \
                    A1  = _mm512_ternarylogic_epi64(A1, p0_, dn_, 0x96);                                   \
                    A15 = _mm512_xor_si512(A15, p0_);                                                      \
                    const Vec p1_ = _mm512_gf2p8mul_epi8(A0, vc1);                                         \
                    A2  = _mm512_xor_si512(A2,  p1_);                                                      \
                    A14 = _mm512_xor_si512(A14, p1_);                                                      \
                    const Vec p2_ = _mm512_gf2p8mul_epi8(A0, vc2);                                         \
                    A3  = _mm512_xor_si512(A3,  p2_);                                                      \
                    A13 = _mm512_xor_si512(A13, p2_);                                                      \
                    const Vec p3_ = _mm512_gf2p8mul_epi8(A0, vc3);                                         \
                    A4  = _mm512_xor_si512(A4,  p3_);                                                      \
                    A12 = _mm512_xor_si512(A12, p3_);                                                      \
                    __asm__ volatile("" : "+v"(A1), "+v"(A2), "+v"(A3), "+v"(A4),                          \
                                          "+v"(A12), "+v"(A13), "+v"(A14), "+v"(A15));                     \
                    const Vec p4_ = _mm512_gf2p8mul_epi8(A0, vc4);                                         \
                    A5  = _mm512_xor_si512(A5,  p4_);                                                      \
                    A11 = _mm512_xor_si512(A11, p4_);                                                      \
                    const Vec p5_ = _mm512_gf2p8mul_epi8(A0, vc5);                                         \
                    A6  = _mm512_xor_si512(A6,  p5_);                                                      \
                    A10 = _mm512_xor_si512(A10, p5_);                                                      \
                    const Vec p6_ = _mm512_gf2p8mul_epi8(A0, vc6);                                         \
                    A7  = _mm512_xor_si512(A7,  p6_);                                                      \
                    A9  = _mm512_xor_si512(A9,  p6_);                                                      \
                    const Vec p7_ = _mm512_gf2p8mul_epi8(A0, vc7);                                         \
                    A8  = _mm512_xor_si512(A8,  p7_);                                                      \
                    __asm__ volatile("" : "+v"(A1), "+v"(A2), "+v"(A3), "+v"(A4), "+v"(A5),                \
                                          "+v"(A6), "+v"(A7), "+v"(A8), "+v"(A9), "+v"(A10),               \
                                          "+v"(A11), "+v"(A12), "+v"(A13), "+v"(A14), "+v"(A15));          \
                } while (0)

            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #elif defined(__GNUC__)
            #pragma GCC unroll 1
            #endif
            for (; j + 16u < k; j += 16u) {
                BOBCAT_SR16_STEP_LOAD(x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15, j + 1u);
                BOBCAT_SR16_STEP_LOAD(x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15, x0, j + 2u);
                BOBCAT_SR16_STEP_LOAD(x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15, x0, x1, j + 3u);
                BOBCAT_SR16_STEP_LOAD(x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15, x0, x1, x2, j + 4u);
                BOBCAT_SR16_STEP_LOAD(x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15, x0, x1, x2, x3, j + 5u);
                BOBCAT_SR16_STEP_LOAD(x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, x15, x0, x1, x2, x3, x4, j + 6u);
                BOBCAT_SR16_STEP_LOAD(x6, x7, x8, x9, x10, x11, x12, x13, x14, x15, x0, x1, x2, x3, x4, x5, j + 7u);
                BOBCAT_SR16_STEP_LOAD(x7, x8, x9, x10, x11, x12, x13, x14, x15, x0, x1, x2, x3, x4, x5, x6, j + 8u);
                BOBCAT_SR16_STEP_LOAD(x8, x9, x10, x11, x12, x13, x14, x15, x0, x1, x2, x3, x4, x5, x6, x7, j + 9u);
                BOBCAT_SR16_STEP_LOAD(x9, x10, x11, x12, x13, x14, x15, x0, x1, x2, x3, x4, x5, x6, x7, x8, j + 10u);
                BOBCAT_SR16_STEP_LOAD(x10, x11, x12, x13, x14, x15, x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, j + 11u);
                BOBCAT_SR16_STEP_LOAD(x11, x12, x13, x14, x15, x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, j + 12u);
                BOBCAT_SR16_STEP_LOAD(x12, x13, x14, x15, x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, j + 13u);
                BOBCAT_SR16_STEP_LOAD(x13, x14, x15, x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, j + 14u);
                BOBCAT_SR16_STEP_LOAD(x14, x15, x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, j + 15u);
                BOBCAT_SR16_STEP_LOAD(x15, x0, x1, x2, x3, x4, x5, x6, x7, x8, x9, x10, x11, x12, x13, x14, j + 16u);
            }
            #undef BOBCAT_SR16_STEP_LOAD
        }

        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (; j + 1u < k; ++j) {
            __asm__ volatile("" : "+r"(cv));
            const Vec dn = _mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 1u]);
            const Vec fb = x0;
            Vec m, q, qn;
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[0])); x0 = _mm512_ternarylogic_epi64(x1, m, dn, 0x96); q  = _mm512_xor_si512(x15, m); x15 = fb; __asm__ volatile("" : "+v"(x0), "+v"(q));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[1])); x1 = _mm512_xor_si512(x2, m); qn = _mm512_xor_si512(x14, m); x14 = q; q = qn; __asm__ volatile("" : "+v"(x1), "+v"(q));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[2])); x2 = _mm512_xor_si512(x3, m); qn = _mm512_xor_si512(x13, m); x13 = q; q = qn; __asm__ volatile("" : "+v"(x2), "+v"(q));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[3])); x3 = _mm512_xor_si512(x4, m); qn = _mm512_xor_si512(x12, m); x12 = q; q = qn; __asm__ volatile("" : "+v"(x3), "+v"(q));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[4])); x4 = _mm512_xor_si512(x5, m); qn = _mm512_xor_si512(x11, m); x11 = q; q = qn; __asm__ volatile("" : "+v"(x4), "+v"(q));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[5])); x5 = _mm512_xor_si512(x6, m); qn = _mm512_xor_si512(x10, m); x10 = q; q = qn; __asm__ volatile("" : "+v"(x5), "+v"(q));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[6])); x6 = _mm512_xor_si512(x7, m); qn = _mm512_xor_si512(x9,  m); x9  = q; q = qn; __asm__ volatile("" : "+v"(x6), "+v"(q));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[7])); x7 = _mm512_xor_si512(x8, m); x8 = q;
            __asm__ volatile("" : "+v"(x0));
        }

        {
            __asm__ volatile("" : "+r"(cv));
            const Vec fb = x0;
            Vec m;
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[0])); storeu(sc->par_T[0],  _mm512_xor_si512(x1,  m)); storeu(sc->par_T[14], _mm512_xor_si512(x15, m));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[1])); storeu(sc->par_T[1],  _mm512_xor_si512(x2,  m)); storeu(sc->par_T[13], _mm512_xor_si512(x14, m));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[2])); storeu(sc->par_T[2],  _mm512_xor_si512(x3,  m)); storeu(sc->par_T[12], _mm512_xor_si512(x13, m));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[3])); storeu(sc->par_T[3],  _mm512_xor_si512(x4,  m)); storeu(sc->par_T[11], _mm512_xor_si512(x12, m));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[4])); storeu(sc->par_T[4],  _mm512_xor_si512(x5,  m)); storeu(sc->par_T[10], _mm512_xor_si512(x11, m));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[5])); storeu(sc->par_T[5],  _mm512_xor_si512(x6,  m)); storeu(sc->par_T[9],  _mm512_xor_si512(x10, m));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[6])); storeu(sc->par_T[6],  _mm512_xor_si512(x7,  m)); storeu(sc->par_T[8],  _mm512_xor_si512(x9,  m));
            m = _mm512_gf2p8mul_epi8(fb, loadu(cv[7])); storeu(sc->par_T[7],  _mm512_xor_si512(x8,  m));
            storeu(sc->par_T[15], fb);
        }
    }

    // 4-step streaming self-reciprocal circular-ring LFSR (r=32):
    // Correspondence with Jeff Reid
    // Reuses all 6 cross-step feedback multiplies, halves vgf2p8mulb vs baseline 4-step
    // (64 vs 128 per 4 message bytes), cuts vpbroadcastb 8x (16 vs 128), keeps a 2 KiB
    // hot L1D ring, and uses ~15 ZMMs -> 0 ZMM spills on both GCC-13 and Clang-20.
    __attribute__((noinline)) static void encode_batch64_sr_r32(
        const Rs1bPlan &plan, size_t lanes, Rs1bBatch64Scratch *sc) noexcept {
        constexpr uint32_t R = 32u;
        constexpr uint32_t H = 16u;
        constexpr uint32_t M = 31u;
        const uint32_t k = plan.k;
        const __mmask64 lane_mask = (lanes >= 64u)
            ? ~uint64_t{0}
            : static_cast<__mmask64>((uint64_t{1} << lanes) - 1u);
        const Vec z = zero();
        uint8_t (*ring)[64] = sc->par_T + 32u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (uint32_t i = 0u; i < R; ++i) {
            storeu(ring[i], z);
        }
        const uint8_t *gen = plan.gen_aes;
        uint8_t (*cv)[64] = sc->par_T + 64u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t i = 0u; i < H; ++i) {
            storeu(cv[i], set1(gen[i]));
        }
        __asm__ volatile("" : "+r"(cv) :: "memory");
        const Vec vc0 = loadu(cv[0]);
        const Vec vc1 = loadu(cv[1]);
        const Vec vc2 = loadu(cv[2]);

        uint32_t w = 0u;
        uint32_t j = 0u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (; j + 4u <= k; j += 4u) {
            const Vec fb0 = _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 0u]), loadu(ring[w + 0u]));
            const Vec m0_0 = _mm512_gf2p8mul_epi8(fb0, vc0);
            const Vec fb1 = _mm512_ternarylogic_epi64(
                _mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 1u]), m0_0, loadu(ring[w + 1u]), 0x96);
            const Vec m0_1 = _mm512_gf2p8mul_epi8(fb0, vc1);
            const Vec m1_0 = _mm512_gf2p8mul_epi8(fb1, vc0);
            const Vec fb2 = _mm512_ternarylogic_epi64(
                _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 2u]), loadu(ring[w + 2u])),
                m0_1, m1_0, 0x96);
            const Vec m0_2 = _mm512_gf2p8mul_epi8(fb0, vc2);
            const Vec m1_1 = _mm512_gf2p8mul_epi8(fb1, vc1);
            const Vec m2_0 = _mm512_gf2p8mul_epi8(fb2, vc0);
            const Vec fb3 = _mm512_ternarylogic_epi64(
                _mm512_ternarylogic_epi64(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 3u]), m0_2, loadu(ring[w + 3u]), 0x96),
                m1_1, m2_0, 0x96);

            const Vec m3_0 = _mm512_gf2p8mul_epi8(fb3, vc0);
            storeu(ring[w + 3u], fb3);
            storeu(ring[w + 2u], _mm512_xor_si512(fb2, m3_0));
            Vec L0 = m3_0;
            Vec R2 = _mm512_xor_si512(fb1, m2_0);
            Vec R1 = _mm512_xor_si512(fb0, m1_0);
            Vec R0 = m0_0;

            const Vec m2_1 = _mm512_gf2p8mul_epi8(fb2, vc1);
            const Vec m3_1 = _mm512_gf2p8mul_epi8(fb3, vc1);
            storeu(ring[w + 1u], _mm512_xor_si512(R2, m3_1));
            Vec L1 = _mm512_xor_si512(L0, m2_1);
            L0 = m3_1;
            R2 = _mm512_xor_si512(R1, m2_1);
            R1 = _mm512_xor_si512(R0, m1_1);
            R0 = m0_1;

            const Vec m1_2 = _mm512_gf2p8mul_epi8(fb1, vc2);
            const Vec m2_2 = _mm512_gf2p8mul_epi8(fb2, vc2);
            const Vec m3_2 = _mm512_gf2p8mul_epi8(fb3, vc2);
            storeu(ring[w + 0u], _mm512_xor_si512(R2, m3_2));
            Vec L2 = _mm512_xor_si512(L1, m1_2);
            L1 = _mm512_xor_si512(L0, m2_2);
            L0 = m3_2;
            R2 = _mm512_xor_si512(R1, m2_2);
            R1 = _mm512_xor_si512(R0, m1_2);
            R0 = m0_2;

            w = (w + 4u) & M;
            #define BOBCAT_SR32_STEP_MID(IDX)                                                            \
                do {                                                                                     \
                    const Vec vc_ = loadu(cv[(IDX)]);                                                    \
                    const Vec m0_ = _mm512_gf2p8mul_epi8(fb0, vc_);                                      \
                    const Vec m1_ = _mm512_gf2p8mul_epi8(fb1, vc_);                                      \
                    const Vec m2_ = _mm512_gf2p8mul_epi8(fb2, vc_);                                      \
                    const Vec m3_ = _mm512_gf2p8mul_epi8(fb3, vc_);                                      \
                    const uint32_t il_ = (w + ((IDX) - 3u)) & M;                                         \
                    storeu(ring[il_], _mm512_ternarylogic_epi64(L2, m0_, loadu(ring[il_]), 0x96));       \
                    L2 = _mm512_xor_si512(L1, m1_);                                                      \
                    L1 = _mm512_xor_si512(L0, m2_);                                                      \
                    L0 = m3_;                                                                            \
                    const uint32_t ir_ = (w + (R - 2u) - (IDX)) & M;                                     \
                    storeu(ring[ir_], _mm512_ternarylogic_epi64(R2, m3_, loadu(ring[ir_]), 0x96));       \
                    R2 = _mm512_xor_si512(R1, m2_);                                                      \
                    R1 = _mm512_xor_si512(R0, m1_);                                                      \
                    R0 = m0_;                                                                            \
                } while (0)

            #if !defined(__clang__)
            BOBCAT_SR32_STEP_MID(3u);
            BOBCAT_SR32_STEP_MID(4u);
            BOBCAT_SR32_STEP_MID(5u);
            BOBCAT_SR32_STEP_MID(6u);
            BOBCAT_SR32_STEP_MID(7u);
            BOBCAT_SR32_STEP_MID(8u);
            BOBCAT_SR32_STEP_MID(9u);
            BOBCAT_SR32_STEP_MID(10u);
            BOBCAT_SR32_STEP_MID(11u);
            BOBCAT_SR32_STEP_MID(12u);
            BOBCAT_SR32_STEP_MID(13u);
            BOBCAT_SR32_STEP_MID(14u);
            #else
            #pragma clang loop unroll(disable)
            for (uint32_t i = 3u; i < H - 1u; ++i) {
                BOBCAT_SR32_STEP_MID(i);
            }
            #endif
            #undef BOBCAT_SR32_STEP_MID

            {
                const Vec vc = loadu(cv[H - 1u]);
                const Vec m0 = _mm512_gf2p8mul_epi8(fb0, vc);
                const Vec m1 = _mm512_gf2p8mul_epi8(fb1, vc);
                const Vec m2 = _mm512_gf2p8mul_epi8(fb2, vc);
                const Vec m3 = _mm512_gf2p8mul_epi8(fb3, vc);
                const uint32_t s0 = (w + H - 4u) & M;
                const uint32_t s1 = (w + H - 3u) & M;
                const uint32_t s2 = (w + H - 2u) & M;
                const uint32_t s3 = (w + H - 1u) & M;
                storeu(ring[s0], _mm512_ternarylogic_epi64(L2, m0, loadu(ring[s0]), 0x96));
                storeu(ring[s1], _mm512_ternarylogic_epi64(_mm512_xor_si512(L1, m1), R0, loadu(ring[s1]), 0x96));
                storeu(ring[s2], _mm512_ternarylogic_epi64(_mm512_xor_si512(L0, m2), R1, loadu(ring[s2]), 0x96));
                storeu(ring[s3], _mm512_ternarylogic_epi64(R2, m3, loadu(ring[s3]), 0x96));
            }
        }
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (; j < k; ++j) {
            const Vec fb = _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j]), loadu(ring[w]));
            storeu(ring[w], fb);
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #elif defined(__GNUC__)
            #pragma GCC unroll 1
            #endif
            for (uint32_t i = 0u; i < H - 1u; ++i) {
                const Vec m = _mm512_gf2p8mul_epi8(fb, loadu(cv[i]));
                const uint32_t a = (w + 1u + i) & M;
                const uint32_t b = (w + M - i) & M;
                storeu(ring[a], _mm512_xor_si512(loadu(ring[a]), m));
                storeu(ring[b], _mm512_xor_si512(loadu(ring[b]), m));
            }
            const Vec m = _mm512_gf2p8mul_epi8(fb, loadu(cv[H - 1u]));
            const uint32_t mid = (w + H) & M;
            storeu(ring[mid], _mm512_xor_si512(loadu(ring[mid]), m));
            w = (w + 1u) & M;
        }
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (uint32_t i = 0u; i < R; ++i) {
            storeu(sc->par_T[i], loadu(ring[(w + i) & M]));
        }
    }

    static inline void encode_batch64_sr_fast(
        const Gf8Tables &, const Rs1bPlan &plan, size_t lanes, Rs1bBatch64Scratch *sc) noexcept {
        if (plan.r == 16u) {
            encode_batch64_sr_r16(plan, lanes, sc);
        } else {
            encode_batch64_sr_r32(plan, lanes, sc);
        }
    }

    static inline void encode_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *msg_aes, uint8_t *parity_aes) noexcept {
        if (plan.r <= 16u) {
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
                    #if !defined(__clang__)
                    rem = _mm_ternarylogic_epi64(rem_sh4, p01, p23, 0x96);
                    #else
                    rem = _mm_xor_si128(rem_sh4, _mm_xor_si128(p01, p23));
                    #endif
                }
            }
            for (; j < plan.k; ++j) {
                const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(rem) & 0xFF);
                const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
                rem = _mm_xor_si128(_mm_srli_si128(rem, 1), _mm_gf2p8mul_epi8(g3, _mm_set1_epi8(static_cast<char>(fb))));
            }
            const __mmask16 r_mask = (plan.r == 16u) ? 0xFFFFu : static_cast<__mmask16>((uint32_t{1} << plan.r) - 1u);
            _mm_mask_storeu_epi8(parity_aes, r_mask, rem);
            return;
        }
        const __m256i g3 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.gen_aes));
        __m256i rem = _mm256_setzero_si256();
        uint32_t j = 0u;
        if (plan.r >= 4u) {
            const __m256i g0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.gen_step4_aes[0]));
            const __m256i g1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.gen_step4_aes[1]));
            const __m256i g2 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.gen_step4_aes[2]));
            const __m256i sh0 = _mm256_setzero_si256();
            const __m256i sh1 = _mm256_set1_epi8(1);
            const __m256i sh2 = _mm256_set1_epi8(2);
            const __m256i sh3 = _mm256_set1_epi8(3);
            for (; j + 4u <= plan.k; j += 4u) {
                uint32_t m4 = 0u;
                memcpy(&m4, msg_aes + j, 4u);
                const __m128i u128 = _mm_xor_si128(_mm256_castsi256_si128(rem), _mm_cvtsi32_si128(static_cast<int>(m4)));
                const __m256i u_dup = _mm256_inserti128_si256(_mm256_castsi128_si256(u128), u128, 1);
                const __m256i b0 = _mm256_shuffle_epi8(u_dup, sh0);
                const __m256i b1 = _mm256_shuffle_epi8(u_dup, sh1);
                const __m256i b2 = _mm256_shuffle_epi8(u_dup, sh2);
                const __m256i b3 = _mm256_shuffle_epi8(u_dup, sh3);
                const __m256i hi_to_lo = _mm256_permute2x128_si256(rem, rem, 0x81);
                const __m256i rem_sh4 = _mm256_alignr_epi8(hi_to_lo, rem, 4);
                const __m256i p01 = _mm256_xor_si256(_mm256_gf2p8mul_epi8(g0, b0), _mm256_gf2p8mul_epi8(g1, b1));
                const __m256i p23 = _mm256_xor_si256(_mm256_gf2p8mul_epi8(g2, b2), _mm256_gf2p8mul_epi8(g3, b3));
                #if !defined(__clang__)
                rem = _mm256_ternarylogic_epi64(rem_sh4, p01, p23, 0x96);
                #else
                rem = _mm256_xor_si256(rem_sh4, _mm256_xor_si256(p01, p23));
                #endif
            }
        }
        for (; j < plan.k; ++j) {
            const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(_mm256_castsi256_si128(rem)) & 0xFF);
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
            const __m256i hi_to_lo = _mm256_permute2x128_si256(rem, rem, 0x81);
            const __m256i sh = _mm256_alignr_epi8(hi_to_lo, rem, 1);
            rem = _mm256_xor_si256(sh, mul_const_256(gf, g3, fb));
        }
        const __mmask32 r_mask = (plan.r == 32u) ? 0xFFFFFFFFu : ((uint32_t{1} << plan.r) - 1u);
        _mm256_mask_storeu_epi8(parity_aes, r_mask, rem);
    }

    static inline void syndromes_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *word_aes, uint8_t *out_syn_aes) noexcept {
        const __m256i r1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.roots1_aes));
        const __m256i r2 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.roots2_aes));
        const __m256i r3 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.roots3_aes));
        const __m256i r4 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.roots4_aes));
        __m256i acc = _mm256_set1_epi8(static_cast<char>(word_aes[0]));
        uint32_t j = 1u;
        for (; j + 4u <= plan.n; j += 4u) {
            const __m256i t0 = mul_var_256(gf, acc, r4);
            const __m256i t1 = mul_const_256(gf, r3, word_aes[j]);
            const __m256i t2 = mul_const_256(gf, r2, word_aes[j + 1u]);
            const __m256i t3 = mul_const_256(gf, r1, word_aes[j + 2u]);
            const __m256i t4 = _mm256_set1_epi8(static_cast<char>(word_aes[j + 3u]));
            acc = _mm256_xor_si256(_mm256_xor_si256(t0, t1), _mm256_xor_si256(_mm256_xor_si256(t2, t3), t4));
        }
        for (; j < plan.n; ++j) {
            acc = _mm256_xor_si256(mul_var_256(gf, acc, r1), _mm256_set1_epi8(static_cast<char>(word_aes[j])));
        }
        const __mmask32 r_mask = (plan.r == 32u) ? 0xFFFFFFFFu : ((uint32_t{1} << plan.r) - 1u);
        _mm256_mask_storeu_epi8(out_syn_aes, r_mask, acc);
    }

    // True 1-ZMM 49-byte in-register riBM (bytes 0..31 = Omega/recurrence, bytes 32..48 = C[0..16])
    static inline uint32_t ribm_r32_fast(
        const Gf8Tables &gf, uint32_t r, uint32_t e, const uint8_t *s_gamma, Rs1bSingleScratch *sc) noexcept {
        memset(sc->v_ribm, 0, 64u);
        memcpy(sc->v_ribm, s_gamma, r);
        sc->v_ribm[32] = 1u;

        // Active mask for shifted W: bits 1..r-1 (om) and bits 33..48 (loc)
        const uint64_t om_shift_m = (r <= 1u) ? 0ULL : (((uint64_t{1} << r) - 1ULL) & ~uint64_t{1});
        const __mmask64 w_shift_mask = static_cast<__mmask64>(om_shift_m | (0x1FFFEULL << 32u));
        const Vec perm_prev128 = _mm512_setr_epi32(
            0, 0, 0, 0,   // L0 prev is zero
            0, 1, 2, 3,   // L1 prev is L0 (bytes 15 -> 16 carry)
            0, 0, 0, 0,   // L2 prev is zero (blocks byte 31 -> 32!)
            8, 9, 10, 11  // L3 prev is L2 (bytes 47 -> 48 carry)
        );

        Vec V = loadu(sc->v_ribm);
        const Vec prev0 = _mm512_maskz_permutexvar_epi32(0xF0F0u, perm_prev128, V);
        Vec W = _mm512_maskz_alignr_epi8(w_shift_mask, V, prev0, 15);

        uint8_t b = 1u;
        uint32_t L = 0u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (uint32_t i = 0u; i < r - e; ++i) {
            const uint8_t d = extract_byte512(V, e + i);
            const Vec V_next = _mm512_xor_si512(mul_const(gf, V, b), mul_const(gf, W, d));
            const bool swap = (d != 0u) && (2u * L <= i);
            const Vec W_base = swap ? V : W;
            if (swap) {
                L = i + 1u - L;
                b = d;
            }
            const Vec prev = _mm512_maskz_permutexvar_epi32(0xF0F0u, perm_prev128, W_base);
            W = _mm512_maskz_alignr_epi8(w_shift_mask, W_base, prev, 15);
            V = V_next;
        }

        storeu(sc->v_ribm, V);
        return L;
    }
};

#include "rs1b/kernels/engine_common.inl"

} // namespace
} // namespace k_avx512_gfni

const Rs1bKernelTable kRs1bKernelsAvx512Gfni = {
    &k_avx512_gfni::map_basis_impl,
    &k_avx512_gfni::transpose_rows_to_b64_impl,
    &k_avx512_gfni::transpose_b64_to_rows_impl,
    &k_avx512_gfni::encode_1cw_aes_impl,
    &k_avx512_gfni::syndromes_1cw_aes_impl,
    &k_avx512_gfni::decode_1cw_aes_impl,
    &k_avx512_gfni::encode_batch64_aes_impl,
    &k_avx512_gfni::decode_batch64_aes_impl,
    &k_avx512_gfni::decode_gmd64_from_sgamma_aes_impl,
};

} // namespace bobcat::rs1b
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#undef BOBCAT_HAS_TU_GFNI
#endif
namespace bobcat { using bobcat_tu_anchor_rs1b_kernels_avx512_gfni = int; }
