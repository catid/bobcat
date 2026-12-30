/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — WebAssembly SIMD128 KernelTable TU for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "tpc/kernels_common.hpp"
#include <wasm_simd128.h>

namespace bobcat::tpc {
namespace {

static inline v128_t wasm_swizzle_nib(v128_t lut, v128_t idx) noexcept {
#if defined(BOBCAT_HAS_WASM_RELAXED_SIMD)
    return __builtin_wasm_relaxed_swizzle_i8x16(lut, idx);
#else
    return wasm_i8x16_swizzle(lut, idx);
#endif
}

static inline void wasm_transpose_8x8_msb(
    const uint8_t *src, size_t src_stride,
    uint8_t *dst, size_t dst_stride) noexcept {
    v128_t v = wasm_i8x16_make(
        static_cast<int8_t>(src[7u * src_stride]),
        static_cast<int8_t>(src[6u * src_stride]),
        static_cast<int8_t>(src[5u * src_stride]),
        static_cast<int8_t>(src[4u * src_stride]),
        static_cast<int8_t>(src[3u * src_stride]),
        static_cast<int8_t>(src[2u * src_stride]),
        static_cast<int8_t>(src[1u * src_stride]),
        static_cast<int8_t>(src[0u * src_stride]),
        0, 0, 0, 0, 0, 0, 0, 0);
    for (uint32_t c = 0u; c < 8u; ++c) {
        dst[c * dst_stride] = static_cast<uint8_t>(wasm_i8x16_bitmask(v) & 0xFF);
        v = wasm_i8x16_add(v, v);
    }
}

static inline void wasm_transpose_8x8_i16(
    const int16_t *src, size_t src_stride,
    int16_t *dst, size_t dst_stride) noexcept {
    const v128_t r0 = wasm_v128_load(src + 0u * src_stride);
    const v128_t r1 = wasm_v128_load(src + 1u * src_stride);
    const v128_t r2 = wasm_v128_load(src + 2u * src_stride);
    const v128_t r3 = wasm_v128_load(src + 3u * src_stride);
    const v128_t r4 = wasm_v128_load(src + 4u * src_stride);
    const v128_t r5 = wasm_v128_load(src + 5u * src_stride);
    const v128_t r6 = wasm_v128_load(src + 6u * src_stride);
    const v128_t r7 = wasm_v128_load(src + 7u * src_stride);

    const v128_t a0 = wasm_i16x8_shuffle(r0, r1, 0, 8, 1, 9, 2, 10, 3, 11);
    const v128_t a1 = wasm_i16x8_shuffle(r0, r1, 4, 12, 5, 13, 6, 14, 7, 15);
    const v128_t a2 = wasm_i16x8_shuffle(r2, r3, 0, 8, 1, 9, 2, 10, 3, 11);
    const v128_t a3 = wasm_i16x8_shuffle(r2, r3, 4, 12, 5, 13, 6, 14, 7, 15);
    const v128_t a4 = wasm_i16x8_shuffle(r4, r5, 0, 8, 1, 9, 2, 10, 3, 11);
    const v128_t a5 = wasm_i16x8_shuffle(r4, r5, 4, 12, 5, 13, 6, 14, 7, 15);
    const v128_t a6 = wasm_i16x8_shuffle(r6, r7, 0, 8, 1, 9, 2, 10, 3, 11);
    const v128_t a7 = wasm_i16x8_shuffle(r6, r7, 4, 12, 5, 13, 6, 14, 7, 15);

    const v128_t b0 = wasm_i32x4_shuffle(a0, a2, 0, 4, 1, 5);
    const v128_t b1 = wasm_i32x4_shuffle(a0, a2, 2, 6, 3, 7);
    const v128_t b2 = wasm_i32x4_shuffle(a1, a3, 0, 4, 1, 5);
    const v128_t b3 = wasm_i32x4_shuffle(a1, a3, 2, 6, 3, 7);
    const v128_t b4 = wasm_i32x4_shuffle(a4, a6, 0, 4, 1, 5);
    const v128_t b5 = wasm_i32x4_shuffle(a4, a6, 2, 6, 3, 7);
    const v128_t b6 = wasm_i32x4_shuffle(a5, a7, 0, 4, 1, 5);
    const v128_t b7 = wasm_i32x4_shuffle(a5, a7, 2, 6, 3, 7);

    wasm_v128_store(dst + 0u * dst_stride, wasm_i64x2_shuffle(b0, b4, 0, 2));
    wasm_v128_store(dst + 1u * dst_stride, wasm_i64x2_shuffle(b0, b4, 1, 3));
    wasm_v128_store(dst + 2u * dst_stride, wasm_i64x2_shuffle(b1, b5, 0, 2));
    wasm_v128_store(dst + 3u * dst_stride, wasm_i64x2_shuffle(b1, b5, 1, 3));
    wasm_v128_store(dst + 4u * dst_stride, wasm_i64x2_shuffle(b2, b6, 0, 2));
    wasm_v128_store(dst + 5u * dst_stride, wasm_i64x2_shuffle(b2, b6, 1, 3));
    wasm_v128_store(dst + 6u * dst_stride, wasm_i64x2_shuffle(b3, b7, 0, 2));
    wasm_v128_store(dst + 7u * dst_stride, wasm_i64x2_shuffle(b3, b7, 1, 3));
}

static inline void reduce_min4_wasm(v128_t keys, int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
    alignas(16) int16_t buf[8];
    wasm_v128_store(buf, keys);
    for (uint32_t i = 0u; i < 8u; ++i) {
        min4_insert_key16(buf[i], k0, k1, k2, k3);
    }
}

static inline uint8_t pack_sign_msb8_wasm(v128_t lin8) noexcept {
    const v128_t neg = wasm_i16x8_shr(lin8, 15);
    const v128_t rev = wasm_i8x16_shuffle(
        neg, neg, 14, 12, 10, 8, 6, 4, 2, 0, 14, 12, 10, 8, 6, 4, 2, 0);
    return static_cast<uint8_t>(wasm_i8x16_bitmask(rev) & 0xFF);
}

static inline v128_t unpack_sign_msb8_wasm(uint8_t hb) noexcept {
    const v128_t b = wasm_i16x8_splat(static_cast<int16_t>(hb));
    const v128_t masks = wasm_i16x8_const(0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01);
    return wasm_i16x8_eq(wasm_v128_and(b, masks), masks);
}

struct BackendWasm {
    static inline void fill_i16(int16_t *dst, uint32_t n, int16_t val) noexcept {
        const v128_t v = wasm_i16x8_splat(val);
        for (uint32_t i = 0u; i < n; i += 8u) {
            wasm_v128_store(dst + i, v);
        }
    }

    static BOBCAT_TPC_NOINLINE void as_solve16(bool is_256, const uint8_t in_c[16], uint8_t out_zt[16]) noexcept {
        const v128_t vc = wasm_v128_load(in_c);
        const v128_t m0f = wasm_i8x16_const_splat(0x0F);
        const v128_t lo_idx = wasm_v128_and(vc, m0f);
        const v128_t hi_idx = wasm_v128_and(wasm_u16x8_shr(vc, 4), m0f);
        const v128_t lut_lo = wasm_v128_load(is_256 ? kAsLo256 : kAsLo128);
        const v128_t lut_hi = wasm_v128_load(is_256 ? kAsHi256 : kAsHi128);
        const v128_t res = wasm_v128_xor(wasm_swizzle_nib(lut_lo, lo_idx), wasm_swizzle_nib(lut_hi, hi_idx));
        wasm_v128_store(out_zt, res);
    }

    static BOBCAT_TPC_NOINLINE void prep_row_pass1(
        uint32_t n_dim,
        const int16_t *w_ch,
        const int16_t *w_ext_in,
        TpcRowScratch *sc,
        int16_t &k0, int16_t &k1, int16_t &k2, int16_t &k3) noexcept {
        const v128_t vmax = wasm_i16x8_const_splat(1022);
        const v128_t vmin = wasm_i16x8_const_splat(-1022);
        const v128_t vcap = wasm_i16x8_const_splat(126);
        const v128_t step8 = wasm_i16x8_const_splat(8);
        v128_t idx_v = wasm_i16x8_const(0, 1, 2, 3, 4, 5, 6, 7);
        v128_t m0 = wasm_i16x8_const_splat(32767);
        v128_t m1 = m0, m2 = m0, m3 = m0;

        for (uint32_t j = 0u; j < n_dim; j += 8u) {
            const v128_t ch = wasm_v128_load(w_ch + j);
            const v128_t ex = wasm_v128_load(w_ext_in + j);
            const v128_t lin = wasm_i16x8_max(vmin, wasm_i16x8_min(vmax, wasm_i16x8_add(ch, ex)));
            const v128_t ab = wasm_i16x8_abs(lin);
            wasm_v128_store(sc->l_in + j, lin);
            wasm_v128_store(sc->abs_l + j, ab);
            sc->hard_row[j >> 3u] = pack_sign_msb8_wasm(lin);

            v128_t v = wasm_v128_or(wasm_i16x8_shl(wasm_i16x8_min(ab, vcap), 8), idx_v);
            v128_t t = wasm_i16x8_min(v, m0); v = wasm_i16x8_max(v, m0); m0 = t;
            t = wasm_i16x8_min(v, m1); v = wasm_i16x8_max(v, m1); m1 = t;
            t = wasm_i16x8_min(v, m2); v = wasm_i16x8_max(v, m2); m2 = t;
            m3 = wasm_i16x8_min(v, m3);
            idx_v = wasm_i16x8_add(idx_v, step8);
        }
        reduce_min4_wasm(m0, k0, k1, k2, k3);
        reduce_min4_wasm(m1, k0, k1, k2, k3);
        reduce_min4_wasm(m2, k0, k1, k2, k3);
        reduce_min4_wasm(m3, k0, k1, k2, k3);
    }

    static BOBCAT_TPC_NOINLINE void finish_row_pass3(
        uint32_t n_dim,
        int16_t m_win,
        int16_t fallback_delta,
        int16_t alpha_q3,
        const uint8_t *hard_row,
        const TpcRowScratch *sc,
        int16_t *w_ext_out) noexcept {
        const v128_t vinf = wasm_i16x8_const_splat(32767);
        const v128_t vmwin = wasm_i16x8_splat(m_win);
        const v128_t vfb = wasm_i16x8_splat(fallback_delta);
        const v128_t vdmax = wasm_i16x8_const_splat(1022);
        const v128_t valpha = wasm_i16x8_splat(alpha_q3);
        const v128_t vfour = wasm_i16x8_const_splat(4);
        const v128_t vemax = wasm_i16x8_const_splat(511);
        const v128_t vemin = wasm_i16x8_const_splat(-511);

        for (uint32_t j = 0u; j < n_dim; j += 8u) {
            const v128_t opp = wasm_v128_load(sc->best_in_f + j);
            const v128_t is_inf = wasm_i16x8_eq(opp, vinf);
            const v128_t d_cand = wasm_i16x8_min(wasm_i16x8_sub(opp, vmwin), vdmax);
            const v128_t delta = wasm_v128_bitselect(vfb, d_cand, is_inf);
            const v128_t sm = unpack_sign_msb8_wasm(hard_row[j >> 3u]);
            const v128_t soft = wasm_i16x8_sub(wasm_v128_xor(delta, sm), sm);
            const v128_t lin = wasm_v128_andnot(wasm_v128_load(sc->l_in + j), is_inf);
            const v128_t prod = wasm_i16x8_mul(wasm_i16x8_sub(soft, lin), valpha);
            const v128_t scaled = wasm_i16x8_shr(wasm_i16x8_add(prod, vfour), 3);
            wasm_v128_store(w_ext_out + j, wasm_i16x8_max(vemin, wasm_i16x8_min(vemax, scaled)));
        }
    }
};

static void encode_rows_wasm(
    uint32_t n_dim, const uint8_t *in_rows, uint32_t num_rows, uint8_t *out_rows) noexcept {
    const size_t stride = n_dim >> 3u;
    const v128_t par_lut = wasm_v128_load(kNibbleParity);
    const v128_t m0f = wasm_i8x16_const_splat(0x0F);
    if (n_dim == 128u) {
        for (uint32_t r = 0u; r < num_rows; ++r) {
            uint8_t *dst = out_rows + r * stride;
            encode_one_row_128(in_rows + r * stride, dst);
            const v128_t v = wasm_v128_load(dst);
            const v128_t p = wasm_v128_xor(
                wasm_swizzle_nib(par_lut, wasm_v128_and(v, m0f)),
                wasm_swizzle_nib(par_lut, wasm_v128_and(wasm_u16x8_shr(v, 4), m0f)));
            const uint64_t lo = static_cast<uint64_t>(wasm_i64x2_extract_lane(p, 0));
            const uint64_t hi = static_cast<uint64_t>(wasm_i64x2_extract_lane(p, 1));
            uint64_t x = lo ^ hi;
            x ^= (x >> 32u);
            x ^= (x >> 16u);
            x ^= (x >> 8u);
            dst[15] |= static_cast<uint8_t>(x & 1u);
        }
    } else {
        for (uint32_t r = 0u; r < num_rows; ++r) {
            uint8_t *dst = out_rows + r * stride;
            encode_one_row_256(in_rows + r * stride, dst);
            const v128_t v = wasm_v128_xor(wasm_v128_load(dst), wasm_v128_load(dst + 16u));
            const v128_t p = wasm_v128_xor(
                wasm_swizzle_nib(par_lut, wasm_v128_and(v, m0f)),
                wasm_swizzle_nib(par_lut, wasm_v128_and(wasm_u16x8_shr(v, 4), m0f)));
            const uint64_t lo = static_cast<uint64_t>(wasm_i64x2_extract_lane(p, 0));
            const uint64_t hi = static_cast<uint64_t>(wasm_i64x2_extract_lane(p, 1));
            uint64_t x = lo ^ hi;
            x ^= (x >> 32u);
            x ^= (x >> 16u);
            x ^= (x >> 8u);
            dst[31] |= static_cast<uint8_t>(x & 1u);
        }
    }
}

static void transpose_bits_wasm(uint32_t n_dim, const uint8_t *src, uint8_t *dst) noexcept {
    const size_t stride = n_dim >> 3u;
    for (uint32_t rb = 0u; rb < stride; ++rb) {
        for (uint32_t cb = 0u; cb < stride; ++cb) {
            wasm_transpose_8x8_msb(
                src + (rb * 8u) * stride + cb, stride,
                dst + (cb * 8u) * stride + rb, stride);
        }
    }
}

static void transpose_i16_wasm(uint32_t n_dim, const int16_t *src, int16_t *dst) noexcept {
    for (uint32_t r0 = 0u; r0 < n_dim; r0 += 8u) {
        for (uint32_t c0 = 0u; c0 < n_dim; c0 += 8u) {
            wasm_transpose_8x8_i16(
                src + r0 * n_dim + c0, n_dim,
                dst + c0 * n_dim + r0, n_dim);
        }
    }
}

static void chase_pyndiah_half_iter_wasm(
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
        run_row_chase_pyndiah<BackendWasm>(
            n_dim, chase_bits, alpha_q3, beta_q5,
            w_ch + static_cast<size_t>(r) * n_dim,
            w_ext_in + static_cast<size_t>(r) * n_dim,
            w_ext_out + static_cast<size_t>(r) * n_dim,
            out_hard_bits + static_cast<size_t>(r) * row_bytes,
            sc);
    }
}

static BOBCAT_TPC_NOINLINE void wasm_rank_excess3_pass(
    size_t total_bytes,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    uint16_t sub0,
    uint16_t sub1,
    uint16_t sub2,
    int64_t *o0,
    int64_t *o1,
    int64_t *o2) noexcept {
    const v128_t zero = wasm_i16x8_splat(0);
    const v128_t vmin = wasm_i16x8_splat(-32767);
    const v128_t bias = wasm_u16x8_splat(0x8000u);
    const v128_t bsel = wasm_u16x8_const(0x0080, 0x0040, 0x0020, 0x0010, 0x0008, 0x0004, 0x0002, 0x0001);
    const v128_t th0 = wasm_u16x8_splat(sub0);
    const v128_t th1 = wasm_u16x8_splat(sub1);
    const v128_t th2 = wasm_u16x8_splat(sub2);
    v128_t acc0 = zero;
    v128_t acc1 = zero;
    v128_t acc2 = zero;
    for (size_t bi = 0u; bi < total_bytes; ++bi) {
        const v128_t vb = wasm_u16x8_splat(lead_cw_msb[bi]);
        const v128_t mneg = wasm_i16x8_eq(wasm_v128_and(vb, bsel), zero);
        const v128_t raw = wasm_i16x8_max(wasm_v128_load(llr_q8 + (bi << 3u)), vmin);
        const v128_t d = wasm_i16x8_sub(wasm_v128_xor(raw, mneg), mneg);
        const v128_t u = wasm_v128_xor(d, bias);
        acc0 = wasm_i32x4_add(acc0, wasm_u32x4_extadd_pairwise_u16x8(wasm_u16x8_sub_sat(u, th0)));
        acc1 = wasm_i32x4_add(acc1, wasm_u32x4_extadd_pairwise_u16x8(wasm_u16x8_sub_sat(u, th1)));
        acc2 = wasm_i32x4_add(acc2, wasm_u32x4_extadd_pairwise_u16x8(wasm_u16x8_sub_sat(u, th2)));
    }
    uint32_t r0[4], r1[4], r2[4];
    wasm_v128_store(r0, acc0);
    wasm_v128_store(r1, acc1);
    wasm_v128_store(r2, acc2);
    *o0 = static_cast<int64_t>(r0[0]) + r0[1] + r0[2] + r0[3];
    *o1 = static_cast<int64_t>(r1[0]) + r1[1] + r1[2] + r1[3];
    *o2 = static_cast<int64_t>(r2[0]) + r2[1] + r2[2] + r2[3];
}

} // namespace

void tpc_rank_excess6_wasm(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept {
    const size_t total_bytes = (static_cast<size_t>(n_dim) * n_dim) >> 3u;
    wasm_rank_excess3_pass(
        total_bytes, llr_q8, lead_cw_msb,
        static_cast<uint16_t>(32768 - thresh_q8[0]),
        static_cast<uint16_t>(32768 - thresh_q8[1]),
        static_cast<uint16_t>(32768 - thresh_q8[2]),
        &out_sm_q8[0], &out_sm_q8[1], &out_sm_q8[2]);
    wasm_rank_excess3_pass(
        total_bytes, llr_q8, lead_cw_msb,
        static_cast<uint16_t>(32768 - thresh_q8[3]),
        static_cast<uint16_t>(32768 - thresh_q8[4]),
        static_cast<uint16_t>(32768 - thresh_q8[5]),
        &out_sm_q8[3], &out_sm_q8[4], &out_sm_q8[5]);
}

extern const TpcKernelTable kTpcTableWasmSimd128 = {
    &encode_rows_wasm,
    &transpose_bits_wasm,
    &transpose_i16_wasm,
    &chase_pyndiah_half_iter_wasm,
};

} // namespace bobcat::tpc
