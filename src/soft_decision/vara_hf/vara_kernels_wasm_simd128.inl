/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — WebAssembly SIMD128 Kernel Tier for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "vara_hf/kernels_common.hpp"
#include <wasm_simd128.h>

namespace bobcat::vara_hf {

namespace {

static inline uint16_t wasm_hmin_u16(v128_t v) noexcept {
    v128_t t = wasm_u16x8_min(v, wasm_i32x4_shuffle(v, v, 2, 3, 0, 1));
    t = wasm_u16x8_min(t, wasm_i32x4_shuffle(t, t, 1, 0, 3, 2));
    const uint32_t w = wasm_u32x4_extract_lane(t, 0);
    const uint16_t a = static_cast<uint16_t>(w & 0xFFFFu);
    const uint16_t b = static_cast<uint16_t>(w >> 16u);
    return (a < b) ? a : b;
}

static inline uint8_t wasm_hmin_u8(v128_t v) noexcept {
    v128_t t = wasm_u8x16_min(v, wasm_i32x4_shuffle(v, v, 2, 3, 0, 1));
    t = wasm_u8x16_min(t, wasm_i32x4_shuffle(t, t, 1, 0, 3, 2));
    const uint32_t w = wasm_u32x4_extract_lane(t, 0);
    uint8_t m = static_cast<uint8_t>(w & 0xFFu);
    const uint8_t b1 = static_cast<uint8_t>((w >> 8u) & 0xFFu);
    const uint8_t b2 = static_cast<uint8_t>((w >> 16u) & 0xFFu);
    const uint8_t b3 = static_cast<uint8_t>((w >> 24u) & 0xFFu);
    if (b1 < m) m = b1;
    if (b2 < m) m = b2;
    if (b3 < m) m = b3;
    return m;
}

static inline int32_t wasm_hmin_i32(v128_t v) noexcept {
    v128_t t = wasm_i32x4_min(v, wasm_i32x4_shuffle(v, v, 2, 3, 0, 1));
    t = wasm_i32x4_min(t, wasm_i32x4_shuffle(t, t, 1, 0, 3, 2));
    return wasm_i32x4_extract_lane(t, 0);
}

static inline int32_t wasm_hmax_i32(v128_t v) noexcept {
    v128_t t = wasm_i32x4_max(v, wasm_i32x4_shuffle(v, v, 2, 3, 0, 1));
    t = wasm_i32x4_max(t, wasm_i32x4_shuffle(t, t, 1, 0, 3, 2));
    return wasm_i32x4_extract_lane(t, 0);
}

static inline uint32_t wasm_hmax_u32(v128_t v) noexcept {
    v128_t t = wasm_u32x4_max(v, wasm_i32x4_shuffle(v, v, 2, 3, 0, 1));
    t = wasm_u32x4_max(t, wasm_i32x4_shuffle(t, t, 1, 0, 3, 2));
    return wasm_u32x4_extract_lane(t, 0);
}

static void qrn_scale_tones_wasm(
    const int16_t *matched_q12, size_t tones, int32_t winsor_a,
    uint32_t variance_q24, int16_t *out_llrs_q8) noexcept {
    size_t i = 0u;
    const v128_t z = wasm_i16x8_const_splat(0);
    if (variance_q24 == 0u) {
        for (; i + 8u <= tones; i += 8u) {
            wasm_v128_store(out_llrs_q8 + i, z);
        }
        for (; i < tones; ++i) {
            out_llrs_q8[i] = 0;
        }
        return;
    }
    if (variance_q24 <= 738u) {
        const v128_t cpos = wasm_i16x8_const_splat(4096);
        const v128_t cneg = wasm_i16x8_const_splat(-4096);
        for (; i + 8u <= tones; i += 8u) {
            const v128_t y = wasm_v128_load(matched_q12 + i);
            v128_t r = wasm_v128_bitselect(cpos, z, wasm_i16x8_gt(y, z));
            r = wasm_v128_bitselect(cneg, r, wasm_i16x8_lt(y, z));
            wasm_v128_store(out_llrs_q8 + i, r);
        }
        for (; i < tones; ++i) {
            out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
        }
        return;
    }

    if ((tones & 7u) == 0u && variance_q24 <= 4096u * 512u && winsor_a >= 4096) {
        const v128_t cpos = wasm_i16x8_const_splat(4096);
        const v128_t cneg = wasm_i16x8_const_splat(-4096);
        const auto saturated = [&](v128_t x) noexcept -> v128_t {
            return wasm_v128_bitselect(cneg, cpos, wasm_i16x8_lt(x, z));
        };
        for (; i + 32u <= tones; i += 32u) {
            const v128_t y0 = wasm_v128_load(matched_q12 + i);
            const v128_t y1 = wasm_v128_load(matched_q12 + i + 8u);
            const v128_t y2 = wasm_v128_load(matched_q12 + i + 16u);
            const v128_t y3 = wasm_v128_load(matched_q12 + i + 24u);
            const v128_t a = wasm_u16x8_min(wasm_i16x8_abs(y0), wasm_i16x8_abs(y1));
            const v128_t b = wasm_u16x8_min(wasm_i16x8_abs(y2), wasm_i16x8_abs(y3));
            if (static_cast<uint32_t>(wasm_hmin_u16(wasm_u16x8_min(a, b))) * 512u < variance_q24) break;
            wasm_v128_store(out_llrs_q8 + i,       saturated(y0));
            wasm_v128_store(out_llrs_q8 + i + 8u,  saturated(y1));
            wasm_v128_store(out_llrs_q8 + i + 16u, saturated(y2));
            wasm_v128_store(out_llrs_q8 + i + 24u, saturated(y3));
        }
        if (i == tones) return;
        if (i + 32u > tones) {
            v128_t least = wasm_u16x8_const_splat(32768u);
            for (size_t j = i; j < tones; j += 8u) {
                least = wasm_u16x8_min(least, wasm_i16x8_abs(wasm_v128_load(matched_q12 + j)));
            }
            if (static_cast<uint32_t>(wasm_hmin_u16(least)) * 512u >= variance_q24) {
                for (; i < tones; i += 8u) {
                    wasm_v128_store(out_llrs_q8 + i, saturated(wasm_v128_load(matched_q12 + i)));
                }
                return;
            }
        }
    }

    const uint64_t den = static_cast<uint64_t>(variance_q24) << 9u;
    uint32_t sh = 20u;
    if ((uint64_t{1549082005} >> 1u) < den) {
        sh = 31u;
    } else {
        while (sh < 31u && (uint64_t{1549082005} >> (32u - (sh + 1u))) < den) {
            ++sh;
        }
    }
    const uint32_t recip = static_cast<uint32_t>((uint64_t{1549082005} << sh) / den);
    const uint64_t half = uint64_t{1} << (sh - 1u);
    const uint64_t guard_lo = half - 32768u;
    const uint64_t mask_f = (uint64_t{1} << sh) - 1u;
    const v128_t va_pos = wasm_i32x4_splat(winsor_a);
    const v128_t va_neg = wasm_i32x4_splat(-winsor_a);
    const v128_t vrecip = wasm_u32x4_splat(recip);
    const v128_t v4096_32 = wasm_i32x4_const_splat(4096);
    const v128_t zero32 = wasm_i32x4_const_splat(0);

    for (; i + 4u <= tones; i += 4u) {
        const v128_t raw16 = wasm_v128_load64_zero(matched_q12 + i);
        const v128_t yw = wasm_i32x4_min(va_pos, wasm_i32x4_max(va_neg, wasm_i32x4_extend_low_i16x8(raw16)));
        const v128_t mag = wasm_i32x4_abs(yw);
        const v128_t p_lo = wasm_u64x2_extmul_low_u32x4(mag, vrecip);
        const v128_t p_hi = wasm_u64x2_extmul_high_u32x4(mag, vrecip);

        const uint64_t u0 = wasm_u64x2_extract_lane(p_lo, 0);
        const uint64_t u1 = wasm_u64x2_extract_lane(p_lo, 1);
        const uint64_t u2 = wasm_u64x2_extract_lane(p_hi, 0);
        const uint64_t u3 = wasm_u64x2_extract_lane(p_hi, 1);
        const uint64_t f0 = u0 & mask_f;
        const uint64_t f1 = u1 & mask_f;
        const uint64_t f2 = u2 & mask_f;
        const uint64_t f3 = u3 & mask_f;

        if (((f0 - guard_lo) <= 32768u) || ((f1 - guard_lo) <= 32768u) ||
            ((f2 - guard_lo) <= 32768u) || ((f3 - guard_lo) <= 32768u)) {
            for (size_t k = 0u; k < 4u; ++k) {
                out_llrs_q8[i + k] = qrn_scale_one_scalar(matched_q12[i + k], winsor_a, variance_q24);
            }
            continue;
        }

        const v128_t qv = wasm_i32x4_make(
            static_cast<int32_t>((u0 >> sh) + (f0 > half ? 1u : 0u)),
            static_cast<int32_t>((u1 >> sh) + (f1 > half ? 1u : 0u)),
            static_cast<int32_t>((u2 >> sh) + (f2 > half ? 1u : 0u)),
            static_cast<int32_t>((u3 >> sh) + (f3 > half ? 1u : 0u)));
        const v128_t qc = wasm_i32x4_min(qv, v4096_32);
        const v128_t is_neg = wasm_i32x4_lt(yw, zero32);
        const v128_t is_zero = wasm_i32x4_eq(yw, zero32);
        v128_t signed_q = wasm_v128_bitselect(wasm_i32x4_neg(qc), qc, is_neg);
        signed_q = wasm_v128_bitselect(zero32, signed_q, is_zero);
        const v128_t res16 = wasm_i16x8_narrow_i32x4(signed_q, signed_q);
        wasm_v128_store64_lane(out_llrs_q8 + i, res16, 0);
    }
    for (; i < tones; ++i) {
        out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
    }
}

template<unsigned Width>
struct WavaIndices {
    uint8_t bytes[128 * Width]{};
    constexpr WavaIndices() {
        for (unsigned i = 0; i < 128 * Width; ++i) {
            bytes[i] = static_cast<uint8_t>(Width * kWavaK9Br0[i / Width] + i % Width);
        }
    }
};

static void wava_byte_pass(
    int32_t *m0, int32_t *m1, uint8_t *o0, uint8_t *o1,
    const int32_t (*bm)[4], uint8_t (*pred)[256]) noexcept {
    uint32_t offset = 0u;
    uint8_t *cur = reinterpret_cast<uint8_t *>(m0);
    uint8_t *next = reinterpret_cast<uint8_t *>(m1);
    for (unsigned s = 0u; s < 256u; s += 16u) {
        const v128_t a = wasm_i16x8_shuffle(wasm_v128_load(m0 + s), wasm_v128_load(m0 + s + 4u), 0, 2, 4, 6, 8, 10, 12, 14);
        const v128_t b = wasm_i16x8_shuffle(wasm_v128_load(m0 + s + 8u), wasm_v128_load(m0 + s + 12u), 0, 2, 4, 6, 8, 10, 12, 14);
        wasm_v128_store(cur + s, wasm_i8x16_shuffle(a, b, 0,2,4,6,8,10,12,14, 16,18,20,22,24,26,28,30));
    }
    const v128_t base_v = wasm_u8x16_const(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
    const v128_t idx = wasm_i16x8_shl(wasm_v128_load(kWavaK9Br0), 2);
    const v128_t idx_comp = wasm_v128_xor(idx, wasm_u8x16_const_splat(12u));
    const v128_t c128 = wasm_u8x16_const_splat(128u);

    for (unsigned t = 0u; t < 64u; ++t) {
        const v128_t table = wasm_v128_load(bm[t]);
        const bool normalize = (t % 16u == 15u && t != 63u);
        v128_t floor_v = wasm_u8x16_const_splat(255u);
        const v128_t a0 = wasm_i8x16_swizzle(table, idx);
        const v128_t b0 = wasm_i8x16_swizzle(table, idx_comp);
        const v128_t a1 = wasm_i8x16_shuffle(a0, a0, 1,0, 3,2, 5,4, 7,6, 9,8, 11,10, 13,12, 15,14);
        const v128_t b1 = wasm_i8x16_shuffle(b0, b0, 1,0, 3,2, 5,4, 7,6, 9,8, 11,10, 13,12, 15,14);
        auto group = [&](unsigned h, v128_t a, v128_t b) noexcept {
            const v128_t states = wasm_i8x16_add(base_v, wasm_u8x16_splat(static_cast<uint8_t>(h)));
            const v128_t x = wasm_v128_load(cur + h), y = wasm_v128_load(cur + h + 128u);
            const v128_t e0 = wasm_i8x16_add(x, a), e1 = wasm_i8x16_add(y, b);
            const v128_t d0 = wasm_i8x16_add(x, b), d1 = wasm_i8x16_add(y, a);
            const v128_t em = wasm_u8x16_lt(e1, e0), om = wasm_u8x16_lt(d1, d0);
            const v128_t u = wasm_v128_load(o0 + h), v = wasm_v128_load(o0 + h + 128u);
            const v128_t upper = wasm_v128_or(states, c128);
            const v128_t even = wasm_u8x16_min(e0, e1), odd = wasm_u8x16_min(d0, d1);
            if (normalize) floor_v = wasm_u8x16_min(floor_v, wasm_u8x16_min(even, odd));
            auto interleave = [](uint8_t *dst, v128_t e, v128_t d) noexcept {
                wasm_v128_store(dst,       wasm_i8x16_shuffle(e, d, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23));
                wasm_v128_store(dst + 16u, wasm_i8x16_shuffle(e, d, 8,24, 9,25, 10,26, 11,27, 12,28, 13,29, 14,30, 15,31));
            };
            interleave(next + 2u * h, even, odd);
            interleave(o1 + 2u * h, wasm_v128_bitselect(v, u, em), wasm_v128_bitselect(v, u, om));
            interleave(pred[t] + 2u * h, wasm_v128_bitselect(upper, states, em), wasm_v128_bitselect(upper, states, om));
        };
        for (unsigned h = 0u; h < 64u; h += 32u) {
            group(h, a0, b0);
            group(h + 16u, a1, b1);
            group(h + 64u, a1, b1);
            group(h + 80u, a0, b0);
        }
        if (normalize) {
            const uint8_t shift = wasm_hmin_u8(floor_v);
            offset += shift;
            if (shift != 0u) {
                const v128_t vsh = wasm_u8x16_splat(shift);
                for (unsigned i = 0u; i < 256u; i += 16u) {
                    wasm_v128_store(next + i, wasm_i8x16_sub(wasm_v128_load(next + i), vsh));
                }
            }
        }
        uint8_t *tmp = cur; cur = next; next = tmp;
        tmp = o0; o0 = o1; o1 = tmp;
    }
    const v128_t bias = wasm_u32x4_splat(offset);
    for (unsigned r = 0u; r < 2u; ++r) {
        int32_t *m = r ? m1 : m0;
        for (int i = 248; i >= 0; i -= 8) {
            const v128_t v16 = wasm_u16x8_load8x8(reinterpret_cast<const uint8_t *>(m) + i);
            wasm_v128_store(m + i,     wasm_i32x4_add(bias, wasm_u32x4_extend_low_u16x8(v16)));
            wasm_v128_store(m + i + 4, wasm_i32x4_add(bias, wasm_u32x4_extend_high_u16x8(v16)));
        }
    }
}

static bool wava_narrow(
    int32_t *m0, int32_t *m1, uint8_t *o0, uint8_t *o1,
    const int32_t (*bm)[4], uint8_t (*pred)[256]) noexcept {
    v128_t max_cost = wasm_u32x4_const_splat(0u);
    for (unsigned t = 0u; t < 64u; ++t) {
        max_cost = wasm_u32x4_max(max_cost, wasm_v128_load(bm[t]));
    }
    const uint32_t bound = wasm_hmax_u32(max_cost);
    if (bound > 65535u / 12u) return false;

    v128_t lo = wasm_v128_load(m0), hi = lo;
    for (unsigned i = 4u; i < 256u; i += 4u) {
        const v128_t x = wasm_v128_load(m0 + i);
        lo = wasm_i32x4_min(lo, x);
        hi = wasm_i32x4_max(hi, x);
    }
    int32_t offset = wasm_hmin_i32(lo);
    const int32_t peak = wasm_hmax_i32(hi);
    if (offset < 0) return false;
    if (peak - offset > static_cast<int32_t>(8u * bound)) return false;
    if (bound <= 255u / 24u && peak <= 255 - static_cast<int32_t>(16u * bound)) {
        wava_byte_pass(m0, m1, o0, o1, bm, pred);
        return true;
    }
    if (static_cast<uint32_t>(peak - offset) + 8u * bound > 65535u) return false;

    const v128_t voff = wasm_i32x4_splat(offset);
    for (unsigned i = 0u; i < 256u; i += 8u) {
        const v128_t a = wasm_i32x4_sub(wasm_v128_load(m0 + i), voff);
        const v128_t b = wasm_i32x4_sub(wasm_v128_load(m0 + i + 4u), voff);
        wasm_v128_store(m0 + i / 2u, wasm_i16x8_shuffle(a, b, 0, 2, 4, 6, 8, 10, 12, 14));
    }

    alignas(16) static constexpr WavaIndices<2> indices;
    const v128_t base_init = wasm_u8x16_const(0,1,2,3,4,5,6,7, 0,1,2,3,4,5,6,7);
    const v128_t c8_u8 = wasm_u8x16_const_splat(8u);
    const v128_t c128_u8 = wasm_u8x16_const_splat(128u);
    int32_t *cur = m0, *next = m1;
    for (unsigned t = 0u; t < 64u; ++t) {
        const v128_t bmv = wasm_v128_load(bm[t]);
        const v128_t tbl = wasm_i16x8_shuffle(bmv, bmv, 0, 2, 4, 6, 6, 4, 2, 0);
        v128_t states = base_init;
        const bool normalize = (t % 4u == 3u && t != 63u);
        v128_t floor_v = wasm_u16x8_const_splat(65535u);
        for (unsigned h = 0u; h < 128u; h += 8u) {
            const v128_t idx = wasm_v128_load(indices.bytes + 2u * h);
            const v128_t a = wasm_i8x16_swizzle(tbl, idx);
            const v128_t b = wasm_i8x16_swizzle(tbl, wasm_i8x16_add(idx, c8_u8));
            const v128_t x = wasm_v128_load(cur + h / 2u);
            const v128_t y = wasm_v128_load(cur + h / 2u + 64u);
            const v128_t e0 = wasm_i16x8_add(x, a), e1 = wasm_i16x8_add(y, b);
            const v128_t d0 = wasm_i16x8_add(x, b), d1 = wasm_i16x8_add(y, a);
            const v128_t even = wasm_u16x8_min(e0, e1), odd = wasm_u16x8_min(d0, d1);
            if (normalize) floor_v = wasm_u16x8_min(floor_v, wasm_u16x8_min(even, odd));
            wasm_v128_store(next + h,      wasm_i16x8_shuffle(even, odd, 0,8, 1,9, 2,10, 3,11));
            wasm_v128_store(next + h + 4u, wasm_i16x8_shuffle(even, odd, 4,12, 5,13, 6,14, 7,15));

            const v128_t em16 = wasm_u16x8_lt(e1, e0);
            const v128_t om16 = wasm_u16x8_lt(d1, d0);
            const v128_t em8 = wasm_i8x16_narrow_i16x8(em16, em16);
            const v128_t om8 = wasm_i8x16_narrow_i16x8(om16, om16);
            const v128_t u = wasm_v128_load64_zero(o0 + h);
            const v128_t v = wasm_v128_load64_zero(o0 + h + 128u);
            const v128_t oe = wasm_v128_bitselect(v, u, em8);
            const v128_t oo = wasm_v128_bitselect(v, u, om8);
            wasm_v128_store(o1 + 2u * h, wasm_i8x16_shuffle(oe, oo, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23));

            const v128_t upper = wasm_v128_or(states, c128_u8);
            const v128_t pe = wasm_v128_bitselect(upper, states, em8);
            const v128_t po = wasm_v128_bitselect(upper, states, om8);
            wasm_v128_store(pred[t] + 2u * h, wasm_i8x16_shuffle(pe, po, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23));
            states = wasm_i8x16_add(states, c8_u8);
        }
        if (normalize) {
            const uint16_t shift = wasm_hmin_u16(floor_v);
            offset += shift;
            if (shift != 0u) {
                const v128_t vsh = wasm_u16x8_splat(shift);
                for (unsigned i = 0u; i < 128u; i += 4u) {
                    wasm_v128_store(next + i, wasm_i16x8_sub(wasm_v128_load(next + i), vsh));
                }
            }
        }
        int32_t *tmp = cur; cur = next; next = tmp;
        uint8_t *orig = o0; o0 = o1; o1 = orig;
    }

    const v128_t bias = wasm_u32x4_splat(static_cast<uint32_t>(offset));
    for (unsigned r = 0u; r < 2u; ++r) {
        int32_t *m = r ? m1 : m0;
        for (int i = 248; i >= 0; i -= 8) {
            const v128_t v16 = wasm_v128_load(m + i / 2);
            wasm_v128_store(m + i,     wasm_i32x4_add(bias, wasm_u32x4_extend_low_u16x8(v16)));
            wasm_v128_store(m + i + 4, wasm_i32x4_add(bias, wasm_u32x4_extend_high_u16x8(v16)));
        }
    }
    return true;
}

static inline v128_t wava_four_wasm(
    const int32_t *prev, int32_t *next, v128_t cost, v128_t comp) noexcept {
    const v128_t a = wasm_v128_load(prev);
    const v128_t b = wasm_v128_load(prev + 128u);
    const v128_t e0 = wasm_i32x4_add(a, cost), e1 = wasm_i32x4_add(b, comp);
    const v128_t o0 = wasm_i32x4_add(a, comp), o1 = wasm_i32x4_add(b, cost);
    const v128_t even = wasm_i32x4_min(e0, e1), odd = wasm_i32x4_min(o0, o1);
    wasm_v128_store(next,      wasm_i32x4_shuffle(even, odd, 0, 4, 1, 5));
    wasm_v128_store(next + 4u, wasm_i32x4_shuffle(even, odd, 2, 6, 3, 7));
    return wasm_i16x8_narrow_i32x4(wasm_i32x4_lt(e1, e0), wasm_i32x4_lt(o1, o0));
}

static void wava_k9_step_256_wasm(
    const int32_t *prev_metric, const uint8_t *prev_origin, const int32_t *bm4,
    int32_t *next_metric, uint8_t *next_origin, uint8_t *pred_state_out) noexcept {
    alignas(16) static constexpr WavaIndices<4> indices;
    const v128_t bm = wasm_v128_load(bm4);
    const v128_t base = wasm_u8x16_const(0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7);
    const v128_t order = wasm_u8x16_const(0,4,1,5,2,6,3,7,8,12,9,13,10,14,11,15);
    const v128_t c128 = wasm_u8x16_const_splat(128u);

    for (uint32_t h = 0u; h < 128u; h += 8u) {
        const v128_t cost = wasm_i8x16_swizzle(bm, wasm_v128_load(indices.bytes + 4u * h));
        const v128_t comp = wasm_i32x4_shuffle(cost, cost, 2, 3, 0, 1);
        const v128_t lo = wava_four_wasm(prev_metric + h,      next_metric + 2u * h,      cost, comp);
        const v128_t hi = wava_four_wasm(prev_metric + h + 4u, next_metric + 2u * h + 8u, comp, cost);
        const v128_t masks = wasm_i8x16_narrow_i16x8(lo, hi);
        const v128_t pick = wasm_i8x16_swizzle(masks, order);

        const v128_t o_lo = wasm_v128_load64_zero(prev_origin + h);
        const v128_t o_hi = wasm_v128_load64_zero(prev_origin + h + 128u);
        const v128_t o0_dup = wasm_i8x16_shuffle(o_lo, o_lo, 0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7);
        const v128_t o1_dup = wasm_i8x16_shuffle(o_hi, o_hi, 0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7);
        const v128_t pred = wasm_v128_or(
            wasm_i8x16_add(base, wasm_u8x16_splat(static_cast<uint8_t>(h))),
            wasm_v128_and(pick, c128));
        wasm_v128_store(next_origin + 2u * h, wasm_v128_bitselect(o1_dup, o0_dup, pick));
        wasm_v128_store(pred_state_out + 2u * h, pred);
    }
}

[[maybe_unused]] BOBCAT_NOINLINE
static void wava_k9_pass_64_wasm(
    int32_t *m_buf0, int32_t *m_buf1, uint8_t *o_buf0, uint8_t *o_buf1,
    const int32_t (*bm4_64)[4], uint8_t (*pred_64)[256]) noexcept {
    if (wava_narrow(m_buf0, m_buf1, o_buf0, o_buf1, bm4_64, pred_64)) return;
    int32_t *cm = m_buf0;
    int32_t *nm = m_buf1;
    uint8_t *co = o_buf0;
    uint8_t *no = o_buf1;
    for (uint32_t t = 0u; t < 64u; ++t) {
        wava_k9_step_256_wasm(cm, co, bm4_64[t], nm, no, pred_64[t]);
        int32_t *tm = cm; cm = nm; nm = tm;
        uint8_t *to = co; co = no; no = to;
    }
}

static void qc_ldpc_row_deg4_wasm(
    int16_t *v0, int16_t *lane_word_1, int16_t *lane_word_2, int16_t *v3,
    int8_t *m0, int8_t *m1, int8_t *m2, int8_t *m3, uint32_t Z) noexcept {
    const v128_t c127 = wasm_i16x8_const_splat(127);
    const v128_t c7 = wasm_i16x8_const_splat(7);

    for (uint32_t t = 0u; t < Z; t += 8u) {
        const v128_t u0 = wasm_i16x8_sub(wasm_v128_load(v0 + t), wasm_i16x8_load8x8(m0 + t));
        const v128_t u1 = wasm_i16x8_sub(wasm_v128_load(lane_word_1 + t), wasm_i16x8_load8x8(m1 + t));
        const v128_t u2 = wasm_i16x8_sub(wasm_v128_load(lane_word_2 + t), wasm_i16x8_load8x8(m2 + t));
        const v128_t u3 = wasm_i16x8_sub(wasm_v128_load(v3 + t), wasm_i16x8_load8x8(m3 + t));

        const v128_t a0 = wasm_u16x8_min(wasm_i16x8_abs(u0), c127);
        const v128_t a1 = wasm_u16x8_min(wasm_i16x8_abs(u1), c127);
        const v128_t a2 = wasm_u16x8_min(wasm_i16x8_abs(u2), c127);
        const v128_t a3 = wasm_u16x8_min(wasm_i16x8_abs(u3), c127);

        v128_t min1 = wasm_i16x8_min(a0, a1);
        v128_t min2 = wasm_i16x8_max(a0, a1);
        min2 = wasm_i16x8_min(min2, wasm_i16x8_max(min1, a2));
        min1 = wasm_i16x8_min(min1, a2);
        min2 = wasm_i16x8_min(min2, wasm_i16x8_max(min1, a3));
        min1 = wasm_i16x8_min(min1, a3);

        const v128_t sx = wasm_v128_xor(
            wasm_v128_xor(wasm_i16x8_shr(u0, 15), wasm_i16x8_shr(u1, 15)),
            wasm_v128_xor(wasm_i16x8_shr(u2, 15), wasm_i16x8_shr(u3, 15)));

        auto emit = [&](int16_t *vp, int8_t *mp, v128_t ue, v128_t ae) noexcept {
            const v128_t mo = wasm_v128_bitselect(min2, min1, wasm_i16x8_eq(ae, min1));
            const v128_t sc = wasm_u16x8_shr(wasm_i16x8_mul(mo, c7), 3);
            const v128_t neg_mask = wasm_v128_xor(sx, wasm_i16x8_shr(ue, 15));
            const v128_t nm = wasm_i16x8_sub(wasm_v128_xor(sc, neg_mask), neg_mask);
            wasm_v128_store64_lane(mp, wasm_i8x16_narrow_i16x8(nm, nm), 0);
            wasm_v128_store(vp, wasm_i16x8_add(ue, nm));
        };
        emit(v0 + t, m0 + t, u0, a0);
        emit(lane_word_1 + t, m1 + t, u1, a1);
        emit(lane_word_2 + t, m2 + t, u2, a2);
        emit(v3 + t, m3 + t, u3, a3);
    }
}

[[maybe_unused]] BOBCAT_NOINLINE
static void qc_ldpc_row_deg5_wasm(
    int16_t *v0, int16_t *lane_word_1, int16_t *lane_word_2, int16_t *v3, int16_t *v4,
    int8_t *m0, int8_t *m1, int8_t *m2, int8_t *m3, int8_t *m4, uint32_t Z) noexcept {
    const v128_t c127 = wasm_i16x8_const_splat(127);
    const v128_t c7 = wasm_i16x8_const_splat(7);

    for (uint32_t t = 0u; t < Z; t += 8u) {
        const v128_t u0 = wasm_i16x8_sub(wasm_v128_load(v0 + t), wasm_i16x8_load8x8(m0 + t));
        const v128_t u1 = wasm_i16x8_sub(wasm_v128_load(lane_word_1 + t), wasm_i16x8_load8x8(m1 + t));
        const v128_t u2 = wasm_i16x8_sub(wasm_v128_load(lane_word_2 + t), wasm_i16x8_load8x8(m2 + t));
        const v128_t u3 = wasm_i16x8_sub(wasm_v128_load(v3 + t), wasm_i16x8_load8x8(m3 + t));
        const v128_t u4 = wasm_i16x8_sub(wasm_v128_load(v4 + t), wasm_i16x8_load8x8(m4 + t));

        const v128_t a0 = wasm_u16x8_min(wasm_i16x8_abs(u0), c127);
        const v128_t a1 = wasm_u16x8_min(wasm_i16x8_abs(u1), c127);
        const v128_t a2 = wasm_u16x8_min(wasm_i16x8_abs(u2), c127);
        const v128_t a3 = wasm_u16x8_min(wasm_i16x8_abs(u3), c127);
        const v128_t a4 = wasm_u16x8_min(wasm_i16x8_abs(u4), c127);

        v128_t min1 = wasm_i16x8_min(a0, a1);
        v128_t min2 = wasm_i16x8_max(a0, a1);
        min2 = wasm_i16x8_min(min2, wasm_i16x8_max(min1, a2));
        min1 = wasm_i16x8_min(min1, a2);
        min2 = wasm_i16x8_min(min2, wasm_i16x8_max(min1, a3));
        min1 = wasm_i16x8_min(min1, a3);
        min2 = wasm_i16x8_min(min2, wasm_i16x8_max(min1, a4));
        min1 = wasm_i16x8_min(min1, a4);

        const v128_t sx = wasm_v128_xor(
            wasm_v128_xor(
                wasm_v128_xor(wasm_i16x8_shr(u0, 15), wasm_i16x8_shr(u1, 15)),
                wasm_v128_xor(wasm_i16x8_shr(u2, 15), wasm_i16x8_shr(u3, 15))),
            wasm_i16x8_shr(u4, 15));

        auto emit = [&](int16_t *vp, int8_t *mp, v128_t ue, v128_t ae) noexcept {
            const v128_t mo = wasm_v128_bitselect(min2, min1, wasm_i16x8_eq(ae, min1));
            const v128_t sc = wasm_u16x8_shr(wasm_i16x8_mul(mo, c7), 3);
            const v128_t neg_mask = wasm_v128_xor(sx, wasm_i16x8_shr(ue, 15));
            const v128_t nm = wasm_i16x8_sub(wasm_v128_xor(sc, neg_mask), neg_mask);
            wasm_v128_store64_lane(mp, wasm_i8x16_narrow_i16x8(nm, nm), 0);
            wasm_v128_store(vp, wasm_i16x8_add(ue, nm));
        };
        emit(v0 + t, m0 + t, u0, a0);
        emit(lane_word_1 + t, m1 + t, u1, a1);
        emit(lane_word_2 + t, m2 + t, u2, a2);
        emit(v3 + t, m3 + t, u3, a3);
        emit(v4 + t, m4 + t, u4, a4);
    }
}

static void qc_ldpc_row_minsum_wasm(
    int16_t * const *var_ptrs, int8_t * const *msg_ptrs, uint32_t deg, uint32_t Z) noexcept {
    const uint32_t z_vec = Z & ~uint32_t{7u};
    if (z_vec > 0u) {
        if (deg == 5u) {
            qc_ldpc_row_deg5_wasm(
                var_ptrs[0], var_ptrs[1], var_ptrs[2], var_ptrs[3], var_ptrs[4],
                msg_ptrs[0], msg_ptrs[1], msg_ptrs[2], msg_ptrs[3], msg_ptrs[4], z_vec);
        } else {
            qc_ldpc_row_deg4_wasm(
                var_ptrs[0], var_ptrs[1], var_ptrs[2], var_ptrs[3],
                msg_ptrs[0], msg_ptrs[1], msg_ptrs[2], msg_ptrs[3], z_vec);
        }
    }
    if (z_vec < Z) {
        qc_ldpc_row_minsum_scalar_impl(var_ptrs, msg_ptrs, deg, Z, z_vec);
    }
}

static int64_t dot_codeword_llr_q8_wasm(
    const uint8_t *codeword_msb, const int32_t *llr_sums_q8, size_t bit_count) noexcept {
    const size_t full_bytes = bit_count >> 3u;
    const v128_t m_hi4 = wasm_u32x4_const(0x80u, 0x40u, 0x20u, 0x10u);
    const v128_t m_lo4 = wasm_u32x4_const(0x08u, 0x04u, 0x02u, 0x01u);
    const v128_t zero = wasm_i32x4_const_splat(0);
    v128_t acc64 = wasm_i64x2_const_splat(0);

    for (size_t bi = 0u; bi < full_bytes; ++bi) {
        const v128_t bv = wasm_u32x4_splat(static_cast<uint32_t>(codeword_msb[bi]));
        const v128_t l0 = wasm_v128_load(llr_sums_q8 + (bi << 3u));
        const v128_t l1 = wasm_v128_load(llr_sums_q8 + (bi << 3u) + 4u);
        const v128_t s0 = wasm_i32x4_gt(wasm_v128_and(bv, m_hi4), zero);
        const v128_t s1 = wasm_i32x4_gt(wasm_v128_and(bv, m_lo4), zero);
        const v128_t x0 = wasm_v128_xor(l0, s0);
        const v128_t x1 = wasm_v128_xor(l1, s1);
        acc64 = wasm_i64x2_add(acc64, wasm_i64x2_sub(wasm_i64x2_extend_low_i32x4(x0), wasm_i64x2_extend_low_i32x4(s0)));
        acc64 = wasm_i64x2_add(acc64, wasm_i64x2_sub(wasm_i64x2_extend_high_i32x4(x0), wasm_i64x2_extend_high_i32x4(s0)));
        acc64 = wasm_i64x2_add(acc64, wasm_i64x2_sub(wasm_i64x2_extend_low_i32x4(x1), wasm_i64x2_extend_low_i32x4(s1)));
        acc64 = wasm_i64x2_add(acc64, wasm_i64x2_sub(wasm_i64x2_extend_high_i32x4(x1), wasm_i64x2_extend_high_i32x4(s1)));
    }

    int64_t total = wasm_i64x2_extract_lane(acc64, 0) + wasm_i64x2_extract_lane(acc64, 1);
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        const uint32_t bit = (static_cast<uint32_t>(codeword_msb[i >> 3u]) >> (7u - static_cast<uint32_t>(i & 7u))) & 1u;
        const int32_t v = llr_sums_q8[i];
        total += (bit != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
    }
    return total;
}

} // namespace

extern const VaraKernelTable kVaraTableWasmSimd128 = {
    &qrn_scale_tones_wasm,
    &wava_k9_pass_64_wasm,
    &qc_ldpc_row_minsum_wasm,
    &dot_codeword_llr_q8_wasm,
};

} // namespace bobcat::vara_hf
