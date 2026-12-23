/*
 * Bobcat (BOBCAT_2.0) — ARM64 KernelTable TU (neon_sha3) for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)

#include "tpc/neon_common.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes,dotprod,sha3"))), apply_to=function)
#endif

namespace bobcat::tpc {
namespace {

struct BackendNeonSha3 {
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
            sc->hard_row[j >> 3u] = neon_detail::pack_sign_msb8_neon(lin);

            int16x8_t v = vorrq_s16(vshlq_n_s16(vminq_s16(ab, vcap), 8), idx_v);
            int16x8_t t = vminq_s16(v, m0); v = vmaxq_s16(v, m0); m0 = t;
            t = vminq_s16(v, m1); v = vmaxq_s16(v, m1); m1 = t;
            t = vminq_s16(v, m2); v = vmaxq_s16(v, m2); m2 = t;
            m3 = vminq_s16(v, m3);
            idx_v = vaddq_s16(idx_v, step8);
        }
        neon_detail::reduce_min4_neon(m0, sc->min4_stage + 0u, k0, k1, k2, k3);
        neon_detail::reduce_min4_neon(m1, sc->min4_stage + 8u, k0, k1, k2, k3);
        neon_detail::reduce_min4_neon(m2, sc->min4_stage + 16u, k0, k1, k2, k3);
        neon_detail::reduce_min4_neon(m3, sc->min4_stage + 24u, k0, k1, k2, k3);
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
            const int16x8_t sm = ([](uint8_t hb) noexcept -> int16x8_t {
                static constexpr poly64_t kSpread = static_cast<poly64_t>(0x8040201008040201ULL);
                const uint64_t prod = static_cast<uint64_t>(vmull_p64(static_cast<poly64_t>(hb), kSpread));
                const uint8x8_t b7 = vshr_n_u8(vreinterpret_u8_u64(vcreate_u64(prod)), 7);
                return vreinterpretq_s16_u16(vceqq_u16(vmovl_u8(b7), vdupq_n_u16(1u)));
            })(hard_row[j >> 3u]);
            const int16x8_t soft = vsubq_s16(veorq_s16(delta, sm), sm);
            const int16x8_t lin = vld1q_s16(sc->l_in + j);
            const int16x8_t prod = vmulq_s16(vsubq_s16(soft, lin), valpha);
            const int16x8_t scaled = vshrq_n_s16(vaddq_s16(prod, vfour), 3);
            vst1q_s16(w_ext_out + j, vmaxq_s16(vemin, vminq_s16(vemax, scaled)));
        }
    }
};

static void encode_rows_neon_sha3(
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
            const uint8x16_t v0 = vld1q_u8(dst);
            const uint8x16_t v1 = vld1q_u8(dst + 16u);
            const uint8x16_t v_zero = vdupq_n_u8(0u);
            const uint8x16_t v = veor3q_u8(v0, v1, v_zero);
            const uint8x16_t p = veorq_u8(
                vqtbl1q_u8(par_lut, vandq_u8(v, m0f)),
                vqtbl1q_u8(par_lut, vshrq_n_u8(v, 4)));
            dst[31] |= static_cast<uint8_t>(vaddvq_u8(p) & 1u);
        }
    }
}

static void transpose_bits_neon_sha3(uint32_t n_dim, const uint8_t *src, uint8_t *dst) noexcept {
    const size_t stride = n_dim >> 3u;
    for (uint32_t rb = 0u; rb < stride; ++rb) {
        for (uint32_t cb = 0u; cb < stride; ++cb) {
            swar_transpose_8x8_msb(
                src + (rb * 8u) * stride + cb, stride,
                dst + (cb * 8u) * stride + rb, stride);
        }
    }
}

static void transpose_i16_neon_sha3(uint32_t n_dim, const int16_t *src, int16_t *dst) noexcept {
    for (uint32_t r0 = 0u; r0 < n_dim; r0 += 8u) {
        for (uint32_t c0 = 0u; c0 < n_dim; c0 += 8u) {
            neon_detail::neon_transpose_8x8_i16(
                src + r0 * n_dim + c0, n_dim,
                dst + c0 * n_dim + r0, n_dim);
        }
    }
}

static void chase_pyndiah_half_iter_neon_sha3(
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
        run_row_chase_pyndiah<BackendNeonSha3>(
            n_dim, chase_bits, alpha_q3, beta_q5,
            w_ch + static_cast<size_t>(r) * n_dim,
            w_ext_in + static_cast<size_t>(r) * n_dim,
            w_ext_out + static_cast<size_t>(r) * n_dim,
            out_hard_bits + static_cast<size_t>(r) * row_bytes,
            sc);
    }
}

} // namespace

extern const TpcKernelTable kTpcTableNeonSha3 = {
    &encode_rows_neon_sha3,
    &transpose_bits_neon_sha3,
    &transpose_i16_neon_sha3,
    &chase_pyndiah_half_iter_neon_sha3,
};

} // namespace bobcat::tpc
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif

#endif
namespace bobcat { using bobcat_tu_anchor_tpc_kernels_neon_sha3 = int; }
