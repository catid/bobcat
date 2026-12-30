/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared ARM64 NEON primitives & template kernels for Rectangular TPC (0 Q-spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_TPC_NEON_COMMON_HPP
#define BOBCAT_TPC_NEON_COMMON_HPP

#include "tpc/kernels_common.hpp"
#include <arm_neon.h>

#ifndef BOBCAT_TPC_NEON_DETAIL_NS
#define BOBCAT_TPC_NEON_DETAIL_NS neon_detail_default
#endif

namespace bobcat::tpc::BOBCAT_TPC_NEON_DETAIL_NS {
namespace {

static BOBCAT_TPC_FORCEINLINE void neon_transpose_8x8_i16(
    const int16_t *src, size_t src_stride,
    int16_t *dst, size_t dst_stride) noexcept {
    const int16x8_t r0 = vld1q_s16(src + 0u * src_stride);
    const int16x8_t r1 = vld1q_s16(src + 1u * src_stride);
    const int16x8_t r2 = vld1q_s16(src + 2u * src_stride);
    const int16x8_t r3 = vld1q_s16(src + 3u * src_stride);
    const int16x8_t r4 = vld1q_s16(src + 4u * src_stride);
    const int16x8_t r5 = vld1q_s16(src + 5u * src_stride);
    const int16x8_t r6 = vld1q_s16(src + 6u * src_stride);
    const int16x8_t r7 = vld1q_s16(src + 7u * src_stride);

    const int32x4_t a0 = vreinterpretq_s32_s16(vtrn1q_s16(r0, r1));
    const int32x4_t a1 = vreinterpretq_s32_s16(vtrn2q_s16(r0, r1));
    const int32x4_t a2 = vreinterpretq_s32_s16(vtrn1q_s16(r2, r3));
    const int32x4_t a3 = vreinterpretq_s32_s16(vtrn2q_s16(r2, r3));
    const int32x4_t a4 = vreinterpretq_s32_s16(vtrn1q_s16(r4, r5));
    const int32x4_t a5 = vreinterpretq_s32_s16(vtrn2q_s16(r4, r5));
    const int32x4_t a6 = vreinterpretq_s32_s16(vtrn1q_s16(r6, r7));
    const int32x4_t a7 = vreinterpretq_s32_s16(vtrn2q_s16(r6, r7));

    const int64x2_t b0 = vreinterpretq_s64_s32(vtrn1q_s32(a0, a2));
    const int64x2_t b1 = vreinterpretq_s64_s32(vtrn1q_s32(a1, a3));
    const int64x2_t b2 = vreinterpretq_s64_s32(vtrn2q_s32(a0, a2));
    const int64x2_t b3 = vreinterpretq_s64_s32(vtrn2q_s32(a1, a3));
    const int64x2_t b4 = vreinterpretq_s64_s32(vtrn1q_s32(a4, a6));
    const int64x2_t b5 = vreinterpretq_s64_s32(vtrn1q_s32(a5, a7));
    const int64x2_t b6 = vreinterpretq_s64_s32(vtrn2q_s32(a4, a6));
    const int64x2_t b7 = vreinterpretq_s64_s32(vtrn2q_s32(a5, a7));

    vst1q_s16(dst + 0u * dst_stride, vreinterpretq_s16_s64(vtrn1q_s64(b0, b4)));
    vst1q_s16(dst + 1u * dst_stride, vreinterpretq_s16_s64(vtrn1q_s64(b1, b5)));
    vst1q_s16(dst + 2u * dst_stride, vreinterpretq_s16_s64(vtrn1q_s64(b2, b6)));
    vst1q_s16(dst + 3u * dst_stride, vreinterpretq_s16_s64(vtrn1q_s64(b3, b7)));
    vst1q_s16(dst + 4u * dst_stride, vreinterpretq_s16_s64(vtrn2q_s64(b0, b4)));
    vst1q_s16(dst + 5u * dst_stride, vreinterpretq_s16_s64(vtrn2q_s64(b1, b5)));
    vst1q_s16(dst + 6u * dst_stride, vreinterpretq_s16_s64(vtrn2q_s64(b2, b6)));
    vst1q_s16(dst + 7u * dst_stride, vreinterpretq_s16_s64(vtrn2q_s64(b3, b7)));
}

static BOBCAT_TPC_FORCEINLINE void reduce_min4_neon(
    int16x8_t keys, int16_t *buf, int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
    vst1q_s16(buf, keys);
    for (uint32_t i = 0u; i < 8u; ++i) {
        min4_insert_key16(buf[i], k0, k1, k2, k3);
    }
}

static BOBCAT_TPC_FORCEINLINE uint8_t pack_sign_msb8_neon(int16x8_t lin8) noexcept {
    static constexpr uint16_t kWeights[8] = { 0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u };
    const uint16x8_t neg = vcltq_s16(lin8, vdupq_n_s16(0));
    const uint16x8_t w = vld1q_u16(kWeights);
    return static_cast<uint8_t>(vaddvq_u16(vandq_u16(neg, w)));
}

static BOBCAT_TPC_FORCEINLINE int16x8_t unpack_sign_msb8_neon(uint8_t hb) noexcept {
    static constexpr uint16_t kWeights[8] = { 0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u };
    const uint16x8_t w = vld1q_u16(kWeights);
    const uint16x8_t b = vdupq_n_u16(hb);
    return vreinterpretq_s16_u16(vceqq_u16(vandq_u16(b, w), w));
}

struct BackendNeonShared {
    static inline void fill_i16(int16_t *dst, uint32_t n, int16_t val) noexcept {
        const int16x8_t v = vdupq_n_s16(val);
        for (uint32_t i = 0u; i < n; i += 8u) {
            vst1q_s16(dst + i, v);
        }
    }

    static BOBCAT_TPC_NOINLINE void as_solve16(bool is_256, const uint8_t in_c[16], uint8_t out_zt[16]) noexcept {
        const uint8x16_t vc = vld1q_u8(in_c);
        const uint8x16_t m0f = vdupq_n_u8(0x0Fu);
        const uint8x16_t lo_idx = vandq_u8(vc, m0f);
        const uint8x16_t hi_idx = vshrq_n_u8(vc, 4);
        const uint8x16_t lut_lo = vld1q_u8(is_256 ? kAsLo256 : kAsLo128);
        const uint8x16_t lut_hi = vld1q_u8(is_256 ? kAsHi256 : kAsHi128);
        const uint8x16_t res = veorq_u8(vqtbl1q_u8(lut_lo, lo_idx), vqtbl1q_u8(lut_hi, hi_idx));
        vst1q_u8(out_zt, res);
    }

    static BOBCAT_TPC_NOINLINE void prep_row_pass1(
        uint32_t n_dim,
        const int16_t *w_ch,
        const int16_t *w_ext_in,
        TpcRowScratch *sc,
        int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
        static constexpr int16_t kInitIdx[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
        const int16x8_t vmax = vdupq_n_s16(1022);
        const int16x8_t vmin = vdupq_n_s16(-1022);
        const int16x8_t vcap = vdupq_n_s16(126);
        const int16x8_t step8 = vdupq_n_s16(8);
        int16x8_t idx_v = vld1q_s16(kInitIdx);
        int16x8_t m0 = vdupq_n_s16(32767);
        int16x8_t m1 = m0, m2 = m0, m3 = m0;

        for (uint32_t j = 0u; j < n_dim; j += 8u) {
            const int16x8_t ch = vld1q_s16(w_ch + j);
            const int16x8_t ex = vld1q_s16(w_ext_in + j);
            const int16x8_t lin = vmaxq_s16(vmin, vminq_s16(vmax, vaddq_s16(ch, ex)));
            const int16x8_t ab = vabsq_s16(lin);
            vst1q_s16(sc->l_in + j, lin);
            vst1q_s16(sc->abs_l + j, ab);
            sc->hard_row[j >> 3u] = pack_sign_msb8_neon(lin);

            int16x8_t v = vorrq_s16(vshlq_n_s16(vminq_s16(ab, vcap), 8), idx_v);
            int16x8_t t = vminq_s16(v, m0); v = vmaxq_s16(v, m0); m0 = t;
            t = vminq_s16(v, m1); v = vmaxq_s16(v, m1); m1 = t;
            t = vminq_s16(v, m2); v = vmaxq_s16(v, m2); m2 = t;
            m3 = vminq_s16(v, m3);
            idx_v = vaddq_s16(idx_v, step8);
        }
        reduce_min4_neon(m0, sc->min4_stage + 0u, k0, k1, k2, k3);
        reduce_min4_neon(m1, sc->min4_stage + 8u, k0, k1, k2, k3);
        reduce_min4_neon(m2, sc->min4_stage + 16u, k0, k1, k2, k3);
        reduce_min4_neon(m3, sc->min4_stage + 24u, k0, k1, k2, k3);
    }

    static BOBCAT_TPC_NOINLINE void finish_row_pass3(
        uint32_t n_dim,
        int16_t m_win,
        int16_t fallback_delta,
        int16_t alpha_q3,
        const uint8_t *hard_row,
        const TpcRowScratch *sc,
        int16_t *w_ext_out) noexcept {
        const int16x8_t vinf = vdupq_n_s16(32767);
        const int16x8_t vmwin = vdupq_n_s16(m_win);
        const int16x8_t vfb = vdupq_n_s16(fallback_delta);
        const int16x8_t vdmax = vdupq_n_s16(1022);
        const int16x8_t valpha = vdupq_n_s16(alpha_q3);
        const int16x8_t vfour = vdupq_n_s16(4);
        const int16x8_t vemax = vdupq_n_s16(511);
        const int16x8_t vemin = vdupq_n_s16(-511);

        for (uint32_t j = 0u; j < n_dim; j += 8u) {
            const int16x8_t opp = vld1q_s16(sc->best_in_f + j);
            const uint16x8_t is_inf = vceqq_s16(opp, vinf);
            const int16x8_t d_cand = vminq_s16(vsubq_s16(opp, vmwin), vdmax);
            const int16x8_t delta = vbslq_s16(is_inf, vfb, d_cand);
            const int16x8_t sm = unpack_sign_msb8_neon(hard_row[j >> 3u]);
            const int16x8_t soft = vsubq_s16(veorq_s16(delta, sm), sm);
            const int16x8_t lin = vbicq_s16(vld1q_s16(sc->l_in + j), vreinterpretq_s16_u16(is_inf));
            const int16x8_t prod = vmulq_s16(vsubq_s16(soft, lin), valpha);
            const int16x8_t scaled = vshrq_n_s16(vaddq_s16(prod, vfour), 3);
            vst1q_s16(w_ext_out + j, vmaxq_s16(vemin, vminq_s16(vemax, scaled)));
        }
    }
};

static inline void encode_rows_neon_base(
    uint32_t n_dim, const uint8_t *in_rows, uint32_t num_rows, uint8_t *out_rows) noexcept {
    const size_t stride = n_dim >> 3u;
    const uint8x16_t par_lut = vld1q_u8(kNibbleParity);
    const uint8x16_t m0f = vdupq_n_u8(0x0Fu);
    if (n_dim == 128u) {
        for (uint32_t r = 0u; r < num_rows; ++r) {
            uint8_t *dst = out_rows + r * stride;
            encode_one_row_128(in_rows + r * stride, dst);
            const uint8x16_t v = vld1q_u8(dst);
            const uint8x16_t p = veorq_u8(
                vqtbl1q_u8(par_lut, vandq_u8(v, m0f)),
                vqtbl1q_u8(par_lut, vshrq_n_u8(v, 4)));
            dst[15] |= static_cast<uint8_t>(vaddvq_u8(p) & 1u);
        }
    } else {
        for (uint32_t r = 0u; r < num_rows; ++r) {
            uint8_t *dst = out_rows + r * stride;
            encode_one_row_256(in_rows + r * stride, dst);
            const uint8x16_t v = veorq_u8(vld1q_u8(dst), vld1q_u8(dst + 16u));
            const uint8x16_t p = veorq_u8(
                vqtbl1q_u8(par_lut, vandq_u8(v, m0f)),
                vqtbl1q_u8(par_lut, vshrq_n_u8(v, 4)));
            dst[31] |= static_cast<uint8_t>(vaddvq_u8(p) & 1u);
        }
    }
}

static inline void transpose_bits_neon_shared(uint32_t n_dim, const uint8_t *src, uint8_t *dst) noexcept {
    const size_t stride = n_dim >> 3u;
    for (uint32_t rb = 0u; rb < stride; ++rb) {
        for (uint32_t cb = 0u; cb < stride; ++cb) {
            swar_transpose_8x8_msb(
                src + (rb * 8u) * stride + cb, stride,
                dst + (cb * 8u) * stride + rb, stride);
        }
    }
}

static inline void transpose_i16_neon_shared(uint32_t n_dim, const int16_t *src, int16_t *dst) noexcept {
    for (uint32_t r0 = 0u; r0 < n_dim; r0 += 8u) {
        for (uint32_t c0 = 0u; c0 < n_dim; c0 += 8u) {
            neon_transpose_8x8_i16(
                src + r0 * n_dim + c0, n_dim,
                dst + c0 * n_dim + r0, n_dim);
        }
    }
}

static inline void chase_pyndiah_half_iter_neon_shared(
    uint32_t n_dim,
    uint32_t chase_bits,
    int16_t alpha_q3,
    int16_t beta_q5,
    const int16_t *w_ch,
    const int16_t *w_ext_in,
    int16_t *w_ext_out,
    uint8_t *out_hard_bits,
    TpcRowScratch *sc) noexcept {
    const size_t row_bytes = n_dim >> 3u;
    for (uint32_t r = 0u; r < n_dim; ++r) {
        run_row_chase_pyndiah<BackendNeonShared>(
            n_dim, chase_bits, alpha_q3, beta_q5,
            w_ch + static_cast<size_t>(r) * n_dim,
            w_ext_in + static_cast<size_t>(r) * n_dim,
            w_ext_out + static_cast<size_t>(r) * n_dim,
            out_hard_bits + static_cast<size_t>(r) * row_bytes,
            sc);
    }
}

} // namespace
} // namespace bobcat::tpc::BOBCAT_TPC_NEON_DETAIL_NS

namespace bobcat::tpc {
namespace neon_detail = BOBCAT_TPC_NEON_DETAIL_NS;
} // namespace bobcat::tpc

#endif // BOBCAT_TPC_NEON_COMMON_HPP
