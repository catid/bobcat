/*
 * Bobcat (BOBCAT_1.0) — RS1B AVX-512 (F+BW+VL, no GFNI) 512-bit kernel TU (-mno-avx512dq clean, zero ZMM spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <immintrin.h>
#include "rs1b/kernels.hpp"

namespace bobcat::rs1b {

namespace k_avx512 {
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
        __builtin_memset(sc->omega, 0, 128u);
        __builtin_memset(sc->c_loc, 0, 128u);
        __builtin_memcpy(sc->omega, s_gamma, r);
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
            __builtin_memcpy(&m4, msg_aes + j, 4u);
            const uint32_t u4 = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm512_castsi512_si128(rem0))) ^ m4;
            const uint8_t u0 = static_cast<uint8_t>(u4 & 0xFFu);
            const uint8_t u1 = static_cast<uint8_t>((u4 >> 8u) & 0xFFu);
            const uint8_t u2 = static_cast<uint8_t>((u4 >> 16u) & 0xFFu);
            const uint8_t u3 = static_cast<uint8_t>((u4 >> 24u) & 0xFFu);
            const Vec s0 = _mm512_alignr_epi32(rem1, rem0, 1);
            const Vec s1 = _mm512_alignr_epi32(z, rem1, 1);
            rem0 = _mm512_xor_si512(s0, _mm512_xor_si512(
                _mm512_xor_si512(mul_const(gf, g0_0, u0), mul_const(gf, g1_0, u1)),
                _mm512_xor_si512(mul_const(gf, g2_0, u2), mul_const(gf, g3_0, u3))));
            rem1 = _mm512_xor_si512(s1, _mm512_xor_si512(
                _mm512_xor_si512(mul_const(gf, g0_1, u0), mul_const(gf, g1_1, u1)),
                _mm512_xor_si512(mul_const(gf, g2_1, u2), mul_const(gf, g3_1, u3))));
        }
        for (; j < plan.k; ++j) {
            const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(_mm512_castsi512_si128(rem0)) & 0xFF);
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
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
        const __m256i m = _mm256_or_si256(_mm512_castsi512_si256(v), _mm512_extracti64x4_epi64(v, 1));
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
#if 0
        return _mm512_gf2p8mul_epi8(x, set1(c));
#else
        if (c == 0u) {
            return zero();
        }
        return nibble_map512(x, bcast128_512(gf.mul_lo16[c]), bcast128_512(gf.mul_hi16[c]));
#endif
    }

    static inline Vec mul_var(const Gf8Tables &gf, Vec a, Vec b) noexcept {
#if 0
        (void)gf;
        return _mm512_gf2p8mul_epi8(a, b);
#else
        (void)gf;
        const Vec z = zero();
        const Vec p1b = _mm512_set1_epi8(0x1B);
        Vec res = z;
        Vec by = b;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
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
#if 0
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
#if 0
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
#if 0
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
#if 0
        (void)gf;
        return _mm256_gf2p8mul_epi8(a, b);
#else
        (void)gf;
        const __m256i z = _mm256_setzero_si256();
        const __m256i p1b = _mm256_set1_epi8(0x1B);
        __m256i res = z;
        __m256i by = b;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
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

    // 4-step streaming self-reciprocal circular-ring LFSR (r=16 & r=32, vpshufb):
    // Correspondence with Jeff Reid <jeffareid@jeffareid.net>
    // Halves vpshufb multiplies, cuts vbroadcasti32x4 table loads 8x, keeps a 1-2 KiB
    // hot L1D ring, and guarantees 0 ZMM register spills on both GCC-13 and Clang-20.
    static inline Vec mul_nib_512(Vec lo, Vec hi, Vec tlo, Vec thi) noexcept {
        return _mm512_xor_si512(_mm512_shuffle_epi8(tlo, lo), _mm512_shuffle_epi8(thi, hi));
    }

    template <uint32_t R>
    __attribute__((noinline)) static void encode_batch64_sr4_ring(
        const Gf8Tables &gf, const Rs1bPlan &plan, __mmask64 lane_mask, Rs1bBatch64Scratch *sc) noexcept {
        if constexpr (R != 32u) {
        static_assert(R == 16u || R == 32u);
        constexpr uint32_t H = R / 2u;
        constexpr uint32_t M = R - 1u;
        const uint32_t k = plan.k;
        const Vec z = zero();
        const Vec m0f = _mm512_set1_epi8(0x0F);
        uint8_t (*ring)[64] = sc->par_T + 32u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (uint32_t i = 0u; i < R; ++i) {
            storeu(ring[i], z);
        }
        const uint8_t *gen = plan.gen_aes;
        uint8_t (*tcache)[64] = sc->par_T + 64u;
        storeu(tcache[0], bcast128_512(gf.mul_lo16[gen[0]]));
        storeu(tcache[1], bcast128_512(gf.mul_hi16[gen[0]]));
        storeu(tcache[2], bcast128_512(gf.mul_lo16[gen[1]]));
        storeu(tcache[3], bcast128_512(gf.mul_hi16[gen[1]]));
        storeu(tcache[4], bcast128_512(gf.mul_lo16[gen[2]]));
        storeu(tcache[5], bcast128_512(gf.mul_hi16[gen[2]]));
        __asm__ volatile("" : "+r"(tcache) :: "memory");
        auto mul_t = [&](Vec lo, Vec hi, uint32_t tidx) noexcept -> Vec {
            return mul_nib_512(lo, hi, loadu(tcache[tidx * 2u]), loadu(tcache[tidx * 2u + 1u]));
        };

        uint32_t w = 0u;
        uint32_t j = 0u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (; j + 4u <= k; j += 4u) {
            const Vec fb0 = _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 0u]), loadu(ring[w + 0u]));
            const Vec lo0 = _mm512_and_si512(fb0, m0f), hi0 = _mm512_and_si512(_mm512_srli_epi16(fb0, 4), m0f);
            const Vec m0_0 = mul_t(lo0, hi0, 0u);
            const Vec fb1 = _mm512_xor_si512(
                _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 1u]), loadu(ring[w + 1u])),
                m0_0);
            const Vec lo1 = _mm512_and_si512(fb1, m0f), hi1 = _mm512_and_si512(_mm512_srli_epi16(fb1, 4), m0f);
            const Vec m0_1 = mul_t(lo0, hi0, 1u);
            const Vec m1_0 = mul_t(lo1, hi1, 0u);
            const Vec fb2 = _mm512_xor_si512(
                _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 2u]), loadu(ring[w + 2u])),
                _mm512_xor_si512(m0_1, m1_0));
            const Vec lo2 = _mm512_and_si512(fb2, m0f), hi2 = _mm512_and_si512(_mm512_srli_epi16(fb2, 4), m0f);
            const Vec m0_2 = mul_t(lo0, hi0, 2u);
            const Vec m1_1 = mul_t(lo1, hi1, 1u);
            const Vec m2_0 = mul_t(lo2, hi2, 0u);
            const Vec fb3 = _mm512_xor_si512(
                _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 3u]), loadu(ring[w + 3u])),
                _mm512_xor_si512(m0_2, _mm512_xor_si512(m1_1, m2_0)));
            const Vec lo3 = _mm512_and_si512(fb3, m0f), hi3 = _mm512_and_si512(_mm512_srli_epi16(fb3, 4), m0f);

            const Vec m3_0 = mul_t(lo3, hi3, 0u);
            storeu(ring[w + 3u], fb3);
            storeu(ring[w + 2u], _mm512_xor_si512(fb2, m3_0));
            Vec L0 = m3_0;
            Vec R2 = _mm512_xor_si512(fb1, m2_0);
            Vec R1 = _mm512_xor_si512(fb0, m1_0);
            Vec R0 = m0_0;

            const Vec m2_1 = mul_t(lo2, hi2, 1u);
            const Vec m3_1 = mul_t(lo3, hi3, 1u);
            storeu(ring[w + 1u], _mm512_xor_si512(R2, m3_1));
            Vec L1 = _mm512_xor_si512(L0, m2_1);
            L0 = m3_1;
            R2 = _mm512_xor_si512(R1, m2_1);
            R1 = _mm512_xor_si512(R0, m1_1);
            R0 = m0_1;

            const Vec m1_2 = mul_t(lo1, hi1, 2u);
            const Vec m2_2 = mul_t(lo2, hi2, 2u);
            const Vec m3_2 = mul_t(lo3, hi3, 2u);
            storeu(ring[w + 0u], _mm512_xor_si512(R2, m3_2));
            Vec L2 = _mm512_xor_si512(L1, m1_2);
            L1 = _mm512_xor_si512(L0, m2_2);
            L0 = m3_2;
            R2 = _mm512_xor_si512(R1, m2_2);
            R1 = _mm512_xor_si512(R0, m1_2);
            R0 = m0_2;

            w = (w + 4u) & M;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (uint32_t i = 3u; i < H - 1u; ++i) {
                const uint8_t c = gen[i];
                const Vec tlo = bcast128_512(gf.mul_lo16[c]);
                const Vec thi = bcast128_512(gf.mul_hi16[c]);
                const Vec m0 = mul_nib_512(lo0, hi0, tlo, thi);
                const Vec m1 = mul_nib_512(lo1, hi1, tlo, thi);
                const Vec m2 = mul_nib_512(lo2, hi2, tlo, thi);
                const Vec m3 = mul_nib_512(lo3, hi3, tlo, thi);

                const uint32_t il = (w + (i - 3u)) & M;
                storeu(ring[il], _mm512_xor_si512(loadu(ring[il]), _mm512_xor_si512(L2, m0)));
                L2 = _mm512_xor_si512(L1, m1);
                L1 = _mm512_xor_si512(L0, m2);
                L0 = m3;

                const uint32_t ir = (w + (R - 2u) - i) & M;
                storeu(ring[ir], _mm512_xor_si512(loadu(ring[ir]), _mm512_xor_si512(R2, m3)));
                R2 = _mm512_xor_si512(R1, m2);
                R1 = _mm512_xor_si512(R0, m1);
                R0 = m0;
            }
            {
                const uint8_t c = gen[H - 1u];
                const Vec tlo = bcast128_512(gf.mul_lo16[c]);
                const Vec thi = bcast128_512(gf.mul_hi16[c]);
                const Vec m0 = mul_nib_512(lo0, hi0, tlo, thi);
                const Vec m1 = mul_nib_512(lo1, hi1, tlo, thi);
                const Vec m2 = mul_nib_512(lo2, hi2, tlo, thi);
                const Vec m3 = mul_nib_512(lo3, hi3, tlo, thi);
                const uint32_t s0 = (w + H - 4u) & M;
                const uint32_t s1 = (w + H - 3u) & M;
                const uint32_t s2 = (w + H - 2u) & M;
                const uint32_t s3 = (w + H - 1u) & M;
                storeu(ring[s0], _mm512_xor_si512(loadu(ring[s0]), _mm512_xor_si512(L2, m0)));
                storeu(ring[s1], _mm512_xor_si512(loadu(ring[s1]), _mm512_xor_si512(_mm512_xor_si512(L1, m1), R0)));
                storeu(ring[s2], _mm512_xor_si512(loadu(ring[s2]), _mm512_xor_si512(_mm512_xor_si512(L0, m2), R1)));
                storeu(ring[s3], _mm512_xor_si512(loadu(ring[s3]), _mm512_xor_si512(R2, m3)));
            }
        }
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (; j < k; ++j) {
            const Vec fb = _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j]), loadu(ring[w]));
            storeu(ring[w], fb);
            const Vec lo = _mm512_and_si512(fb, m0f), hi = _mm512_and_si512(_mm512_srli_epi16(fb, 4), m0f);
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (uint32_t i = 0u; i < H - 1u; ++i) {
                const uint8_t c = gen[i];
                const Vec m = mul_nib_512(lo, hi, bcast128_512(gf.mul_lo16[c]), bcast128_512(gf.mul_hi16[c]));
                const uint32_t a = (w + 1u + i) & M;
                const uint32_t b = (w + M - i) & M;
                storeu(ring[a], _mm512_xor_si512(loadu(ring[a]), m));
                storeu(ring[b], _mm512_xor_si512(loadu(ring[b]), m));
            }
            const uint8_t c = gen[H - 1u];
            const Vec m = mul_nib_512(lo, hi, bcast128_512(gf.mul_lo16[c]), bcast128_512(gf.mul_hi16[c]));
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
            return;
        }
        static_assert(R == 16u || R == 32u);
        constexpr uint32_t H = R / 2u;
        constexpr uint32_t M = R - 1u;
        const uint32_t k = plan.k;
        const Vec z = zero();
        const Vec m0f = _mm512_set1_epi8(0x0F);
        uint8_t (*ring)[64] = sc->par_T + 32u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t i = 0u; i < R; ++i) {
            storeu(ring[i], z);
        }
        const uint8_t *gen = plan.gen_aes;
        uint8_t (*tcache)[64] = sc->par_T + 64u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t i = 0u; i < H; ++i) {
            const uint8_t c = gen[i];
            storeu(tcache[2u * i + 0u], bcast128_512(gf.mul_lo16[c]));
            storeu(tcache[2u * i + 1u], bcast128_512(gf.mul_hi16[c]));
        }
        __asm__ volatile("" : "+r"(tcache) :: "memory");
        auto mul_t = [&](Vec lo, Vec hi, uint32_t tidx) noexcept -> Vec {
            return mul_nib_512(lo, hi, loadu(tcache[tidx * 2u]), loadu(tcache[tidx * 2u + 1u]));
        };

        uint32_t w = 0u;
        uint32_t j = 0u;
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (; j + 4u <= k; j += 4u) {
            const Vec fb0 = _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 0u]), loadu(ring[w + 0u]));
            const Vec lo0 = _mm512_and_si512(fb0, m0f), hi0 = _mm512_and_si512(_mm512_srli_epi16(fb0, 4), m0f);
            const Vec m0_0 = mul_t(lo0, hi0, 0u);
            const Vec fb1 = _mm512_ternarylogic_epi64(
                _mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 1u]), m0_0, loadu(ring[w + 1u]), 0x96);
            const Vec lo1 = _mm512_and_si512(fb1, m0f), hi1 = _mm512_and_si512(_mm512_srli_epi16(fb1, 4), m0f);
            const Vec m0_1 = mul_t(lo0, hi0, 1u);
            const Vec m1_0 = mul_t(lo1, hi1, 0u);
            const Vec fb2 = _mm512_ternarylogic_epi64(
                _mm512_xor_si512(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 2u]), loadu(ring[w + 2u])),
                m0_1, m1_0, 0x96);
            const Vec lo2 = _mm512_and_si512(fb2, m0f), hi2 = _mm512_and_si512(_mm512_srli_epi16(fb2, 4), m0f);
            const Vec m0_2 = mul_t(lo0, hi0, 2u);
            const Vec m1_1 = mul_t(lo1, hi1, 1u);
            const Vec m2_0 = mul_t(lo2, hi2, 0u);
            const Vec fb3 = _mm512_ternarylogic_epi64(
                _mm512_ternarylogic_epi64(_mm512_maskz_loadu_epi8(lane_mask, sc->rx_T[j + 3u]), m0_2, loadu(ring[w + 3u]), 0x96),
                m1_1, m2_0, 0x96);
            const Vec lo3 = _mm512_and_si512(fb3, m0f), hi3 = _mm512_and_si512(_mm512_srli_epi16(fb3, 4), m0f);

            const Vec m3_0 = mul_t(lo3, hi3, 0u);
            storeu(ring[w + 3u], fb3);
            storeu(ring[w + 2u], _mm512_xor_si512(fb2, m3_0));
            Vec L0 = m3_0;
            Vec R2 = _mm512_xor_si512(fb1, m2_0);
            Vec R1 = _mm512_xor_si512(fb0, m1_0);
            Vec R0 = m0_0;

            const Vec m2_1 = mul_t(lo2, hi2, 1u);
            const Vec m3_1 = mul_t(lo3, hi3, 1u);
            storeu(ring[w + 1u], _mm512_xor_si512(R2, m3_1));
            Vec L1 = _mm512_xor_si512(L0, m2_1);
            L0 = m3_1;
            R2 = _mm512_xor_si512(R1, m2_1);
            R1 = _mm512_xor_si512(R0, m1_1);
            R0 = m0_1;

            const Vec m1_2 = mul_t(lo1, hi1, 2u);
            const Vec m2_2 = mul_t(lo2, hi2, 2u);
            const Vec m3_2 = mul_t(lo3, hi3, 2u);
            storeu(ring[w + 0u], _mm512_xor_si512(R2, m3_2));
            Vec L2 = _mm512_xor_si512(L1, m1_2);
            L1 = _mm512_xor_si512(L0, m2_2);
            L0 = m3_2;
            R2 = _mm512_xor_si512(R1, m2_2);
            R1 = _mm512_xor_si512(R0, m1_2);
            R0 = m0_2;

            w = (w + 4u) & M;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #elif defined(__GNUC__)
            #pragma GCC unroll 1
            #endif
            for (uint32_t i = 3u; i < H - 1u; ++i) {
                const Vec tlo = loadu(tcache[2u * i + 0u]);
                const Vec thi = loadu(tcache[2u * i + 1u]);
                const Vec m0 = mul_nib_512(lo0, hi0, tlo, thi);
                const Vec m1 = mul_nib_512(lo1, hi1, tlo, thi);
                const Vec m2 = mul_nib_512(lo2, hi2, tlo, thi);
                const Vec m3 = mul_nib_512(lo3, hi3, tlo, thi);

                const uint32_t il = (w + (i - 3u)) & M;
                storeu(ring[il], _mm512_ternarylogic_epi64(L2, m0, loadu(ring[il]), 0x96));
                L2 = _mm512_xor_si512(L1, m1);
                L1 = _mm512_xor_si512(L0, m2);
                L0 = m3;

                const uint32_t ir = (w + (R - 2u) - i) & M;
                storeu(ring[ir], _mm512_ternarylogic_epi64(R2, m3, loadu(ring[ir]), 0x96));
                R2 = _mm512_xor_si512(R1, m2);
                R1 = _mm512_xor_si512(R0, m1);
                R0 = m0;
            }
            {
                const Vec tlo = loadu(tcache[2u * (H - 1u) + 0u]);
                const Vec thi = loadu(tcache[2u * (H - 1u) + 1u]);
                const Vec m0 = mul_nib_512(lo0, hi0, tlo, thi);
                const Vec m1 = mul_nib_512(lo1, hi1, tlo, thi);
                const Vec m2 = mul_nib_512(lo2, hi2, tlo, thi);
                const Vec m3 = mul_nib_512(lo3, hi3, tlo, thi);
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
            const Vec lo = _mm512_and_si512(fb, m0f), hi = _mm512_and_si512(_mm512_srli_epi16(fb, 4), m0f);
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #elif defined(__GNUC__)
            #pragma GCC unroll 1
            #endif
            for (uint32_t i = 0u; i < H - 1u; ++i) {
                const Vec m = mul_nib_512(lo, hi, loadu(tcache[2u * i + 0u]), loadu(tcache[2u * i + 1u]));
                const uint32_t a = (w + 1u + i) & M;
                const uint32_t b = (w + M - i) & M;
                storeu(ring[a], _mm512_xor_si512(loadu(ring[a]), m));
                storeu(ring[b], _mm512_xor_si512(loadu(ring[b]), m));
            }
            const Vec m = mul_nib_512(lo, hi, loadu(tcache[2u * (H - 1u) + 0u]), loadu(tcache[2u * (H - 1u) + 1u]));
            const uint32_t mid = (w + H) & M;
            storeu(ring[mid], _mm512_xor_si512(loadu(ring[mid]), m));
            w = (w + 1u) & M;
        }
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #elif defined(__GNUC__)
        #pragma GCC unroll 1
        #endif
        for (uint32_t i = 0u; i < R; ++i) {
            storeu(sc->par_T[i], loadu(ring[(w + i) & M]));
        }
    }

    static inline void encode_batch64_sr_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, size_t lanes, Rs1bBatch64Scratch *sc) noexcept {
        const __mmask64 lane_mask = (lanes >= 64u)
            ? ~uint64_t{0}
            : static_cast<__mmask64>((uint64_t{1} << lanes) - 1u);
        if (plan.r == 16u) {
            encode_batch64_sr4_ring<16u>(gf, plan, lane_mask, sc);
        } else {
            encode_batch64_sr4_ring<32u>(gf, plan, lane_mask, sc);
        }
    }

    static inline __m256i mul_presplit_256(
        const Gf8Tables &gf, __m256i xlo, __m256i xhi, uint8_t c) noexcept {
        const __m256i tlo = _mm256_broadcastsi128_si256(
            _mm_loadu_si128(reinterpret_cast<const __m128i *>(gf.mul_lo16[c])));
        const __m256i thi = _mm256_broadcastsi128_si256(
            _mm_loadu_si128(reinterpret_cast<const __m128i *>(gf.mul_hi16[c])));
        return _mm256_xor_si256(_mm256_shuffle_epi8(tlo, xlo), _mm256_shuffle_epi8(thi, xhi));
    }

    static inline void encode_r32_fast(
        const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *msg_aes, uint8_t *parity_aes) noexcept {
        if (plan.r <= 16u) {
            const __m128i m0f = _mm_set1_epi8(0x0F);
            const __m128i g3 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(plan.gen_aes));
            const __m128i g3_lo = _mm_and_si128(g3, m0f);
            const __m128i g3_hi = _mm_and_si128(_mm_srli_epi16(g3, 4), m0f);
            __m128i rem = _mm_setzero_si128();
            uint32_t j = 0u;
            if (plan.r >= 4u) {
                const __m128i g0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(plan.gen_step4_aes[0]));
                const __m128i g1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(plan.gen_step4_aes[1]));
                const __m128i g2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(plan.gen_step4_aes[2]));
                const __m128i g0_lo = _mm_and_si128(g0, m0f), g0_hi = _mm_and_si128(_mm_srli_epi16(g0, 4), m0f);
                const __m128i g1_lo = _mm_and_si128(g1, m0f), g1_hi = _mm_and_si128(_mm_srli_epi16(g1, 4), m0f);
                const __m128i g2_lo = _mm_and_si128(g2, m0f), g2_hi = _mm_and_si128(_mm_srli_epi16(g2, 4), m0f);
                auto mul128 = [&](__m128i xlo, __m128i xhi, uint8_t c) noexcept -> __m128i {
                    const __m128i tlo = _mm_loadu_si128(reinterpret_cast<const __m128i *>(gf.mul_lo16[c]));
                    const __m128i thi = _mm_loadu_si128(reinterpret_cast<const __m128i *>(gf.mul_hi16[c]));
                    return _mm_xor_si128(_mm_shuffle_epi8(tlo, xlo), _mm_shuffle_epi8(thi, xhi));
                };
                for (; j + 4u <= plan.k; j += 4u) {
                    uint32_t m4 = 0u;
                    __builtin_memcpy(&m4, msg_aes + j, 4u);
                    const uint32_t u4 = static_cast<uint32_t>(_mm_cvtsi128_si32(rem)) ^ m4;
                    const __m128i rem_sh4 = _mm_srli_si128(rem, 4);
                    const __m128i p01 = _mm_xor_si128(
                        mul128(g0_lo, g0_hi, static_cast<uint8_t>(u4 & 0xFFu)),
                        mul128(g1_lo, g1_hi, static_cast<uint8_t>((u4 >> 8u) & 0xFFu)));
                    const __m128i p23 = _mm_xor_si128(
                        mul128(g2_lo, g2_hi, static_cast<uint8_t>((u4 >> 16u) & 0xFFu)),
                        mul128(g3_lo, g3_hi, static_cast<uint8_t>((u4 >> 24u) & 0xFFu)));
                    rem = _mm_xor_si128(rem_sh4, _mm_xor_si128(p01, p23));
                }
            }
            for (; j < plan.k; ++j) {
                const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(rem) & 0xFF);
                const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
                const __m128i tlo = _mm_loadu_si128(reinterpret_cast<const __m128i *>(gf.mul_lo16[fb]));
                const __m128i thi = _mm_loadu_si128(reinterpret_cast<const __m128i *>(gf.mul_hi16[fb]));
                rem = _mm_xor_si128(_mm_srli_si128(rem, 1),
                    _mm_xor_si128(_mm_shuffle_epi8(tlo, g3_lo), _mm_shuffle_epi8(thi, g3_hi)));
            }
            const __mmask16 r_mask = (plan.r == 16u) ? 0xFFFFu : static_cast<__mmask16>((uint32_t{1} << plan.r) - 1u);
            _mm_mask_storeu_epi8(parity_aes, r_mask, rem);
            return;
        }
        const __m256i m0f = _mm256_set1_epi8(0x0F);
        const __m256i g3 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.gen_aes));
        const __m256i g3_lo = _mm256_and_si256(g3, m0f);
        const __m256i g3_hi = _mm256_and_si256(_mm256_srli_epi16(g3, 4), m0f);
        __m256i rem = _mm256_setzero_si256();
        uint32_t j = 0u;
        if (plan.r >= 4u) {
            const __m256i g0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.gen_step4_aes[0]));
            const __m256i g1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.gen_step4_aes[1]));
            const __m256i g2 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(plan.gen_step4_aes[2]));
            const __m256i g0_lo = _mm256_and_si256(g0, m0f), g0_hi = _mm256_and_si256(_mm256_srli_epi16(g0, 4), m0f);
            const __m256i g1_lo = _mm256_and_si256(g1, m0f), g1_hi = _mm256_and_si256(_mm256_srli_epi16(g1, 4), m0f);
            const __m256i g2_lo = _mm256_and_si256(g2, m0f), g2_hi = _mm256_and_si256(_mm256_srli_epi16(g2, 4), m0f);
            for (; j + 4u <= plan.k; j += 4u) {
                uint32_t m4 = 0u;
                __builtin_memcpy(&m4, msg_aes + j, 4u);
                const uint32_t u4 = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm256_castsi256_si128(rem))) ^ m4;
                const __m256i hi_to_lo = _mm256_permute2x128_si256(rem, rem, 0x81);
                const __m256i rem_sh4 = _mm256_alignr_epi8(hi_to_lo, rem, 4);
                const __m256i p01 = _mm256_xor_si256(
                    mul_presplit_256(gf, g0_lo, g0_hi, static_cast<uint8_t>(u4 & 0xFFu)),
                    mul_presplit_256(gf, g1_lo, g1_hi, static_cast<uint8_t>((u4 >> 8u) & 0xFFu)));
                const __m256i p23 = _mm256_xor_si256(
                    mul_presplit_256(gf, g2_lo, g2_hi, static_cast<uint8_t>((u4 >> 16u) & 0xFFu)),
                    mul_presplit_256(gf, g3_lo, g3_hi, static_cast<uint8_t>((u4 >> 24u) & 0xFFu)));
                rem = _mm256_xor_si256(rem_sh4, _mm256_xor_si256(p01, p23));
            }
        }
        for (; j < plan.k; ++j) {
            const uint8_t r0 = static_cast<uint8_t>(_mm_cvtsi128_si32(_mm256_castsi256_si128(rem)) & 0xFF);
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ r0);
            const __m256i hi_to_lo = _mm256_permute2x128_si256(rem, rem, 0x81);
            const __m256i sh = _mm256_alignr_epi8(hi_to_lo, rem, 1);
            rem = _mm256_xor_si256(sh, mul_presplit_256(gf, g3_lo, g3_hi, fb));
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
        __builtin_memset(sc->v_ribm, 0, 64u);
        __builtin_memcpy(sc->v_ribm, s_gamma, r);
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
} // namespace k_avx512

const Rs1bKernelTable kRs1bKernelsAvx512 = {
    &k_avx512::map_basis_impl,
    &k_avx512::transpose_rows_to_b64_impl,
    &k_avx512::transpose_b64_to_rows_impl,
    &k_avx512::encode_1cw_aes_impl,
    &k_avx512::syndromes_1cw_aes_impl,
    &k_avx512::decode_1cw_aes_impl,
    &k_avx512::encode_batch64_aes_impl,
    &k_avx512::decode_batch64_aes_impl,
    &k_avx512::decode_gmd64_from_sgamma_aes_impl,
};

} // namespace bobcat::rs1b
