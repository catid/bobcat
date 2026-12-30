/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — WebAssembly SIMD128 Kernel Tier for Gated Wireless Adapters
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "wireless/kernels_common.hpp"
#include <wasm_simd128.h>

namespace bobcat::wireless {

namespace {

static inline v128_t wasm_swizzle_nib(v128_t lut, v128_t idx) noexcept {
#if defined(BOBCAT_HAS_WASM_RELAXED_SIMD)
    return __builtin_wasm_relaxed_swizzle_i8x16(lut, idx);
#else
    return wasm_i8x16_swizzle(lut, idx);
#endif
}

static uint32_t adsb_count_valid_sums_wasm(
    const int16_t *sums_q12, uint32_t burst_start, uint32_t burst_bits) noexcept {
    const v128_t lo = wasm_i16x8_const_splat(2048);
    const v128_t span = wasm_u16x8_const_splat(4096u);
    v128_t acc = wasm_i16x8_const_splat(0);
    for (uint32_t i = 0u; i < 112u; i += 8u) {
        const v128_t v = wasm_v128_load(sums_q12 + i);
        const v128_t m = wasm_u16x8_le(wasm_i16x8_sub(v, lo), span);
        acc = wasm_i16x8_sub(acc, m);
    }
    const v128_t s32 = wasm_u32x4_extadd_pairwise_u16x8(acc);
    uint32_t good = wasm_u32x4_extract_lane(s32, 0) + wasm_u32x4_extract_lane(s32, 1) +
                    wasm_u32x4_extract_lane(s32, 2) + wasm_u32x4_extract_lane(s32, 3);
    for (uint32_t i = 0u; i < burst_bits; ++i) {
        const uint16_t d = static_cast<uint16_t>(static_cast<uint16_t>(sums_q12[burst_start + i]) - 2048u);
        if (d <= 4096u) {
            --good;
        }
    }
    return good;
}

static void ble_demap_p4_q8_wasm(
    const int16_t *chip_llrs_q8, size_t coded_count, int32_t *out_coded_q8) noexcept {
    const v128_t w = wasm_i16x8_const(1, 1, -1, -1, 1, 1, -1, -1);
    size_t i = 0u;
    for (; i + 4u <= coded_count; i += 4u) {
        const v128_t v0 = wasm_v128_load(chip_llrs_q8 + (i << 2u));
        const v128_t lane_word_1 = wasm_v128_load(chip_llrs_q8 + (i << 2u) + 8u);
        const v128_t d0 = wasm_i32x4_dot_i16x8(v0, w);
        const v128_t d1 = wasm_i32x4_dot_i16x8(lane_word_1, w);
        const v128_t even = wasm_i32x4_shuffle(d0, d1, 0, 2, 4, 6);
        const v128_t odd  = wasm_i32x4_shuffle(d0, d1, 1, 3, 5, 7);
        wasm_v128_store(out_coded_q8 + i, wasm_i32x4_add(even, odd));
    }
    for (; i < coded_count; ++i) {
        const int16_t *p = chip_llrs_q8 + (i << 2u);
        out_coded_q8[i] = static_cast<int32_t>(p[0]) + p[1] - p[2] - p[3];
    }
}

static void ble_k4_forward_acs_8_wasm(
    const int32_t *coded_llrs, uint32_t data_steps, uint32_t total_steps,
    int32_t *end_metrics_out, uint8_t *pred_states_out, int32_t *runner_up_delta) noexcept {
    const v128_t vinf = wasm_i32x4_splat(kK4InfMetric);
    const v128_t vmax32 = wasm_i32x4_const_splat(INT32_MAX);
    const v128_t p0 = wasm_u32x4_const(0u, 1u, 2u, 3u);
    const v128_t c4 = wasm_u32x4_const_splat(4u);

    v128_t m_lo = wasm_i32x4_make(0, kK4InfMetric, kK4InfMetric, kK4InfMetric);
    v128_t m_hi = vinf;

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const int32_t l0 = coded_llrs[2u * t];
        const int32_t l1 = coded_llrs[2u * t + 1u];
        const int32_t d00 = (l0 < 0) ? -l0 : 0;
        const int32_t d01 = (l0 > 0) ?  l0 : 0;
        const int32_t d10 = (l1 < 0) ? -l1 : 0;
        const int32_t d11 = (l1 > 0) ?  l1 : 0;

        const v128_t ce = wasm_i32x4_make(d00 + d10, d01 + d10, d01 + d11, d00 + d11);
        const v128_t cc = wasm_i32x4_shuffle(ce, ce, 2, 3, 0, 1);

        const v128_t e0 = wasm_i32x4_min(vinf, wasm_i32x4_add(m_lo, ce));
        const v128_t e1 = wasm_i32x4_min(vinf, wasm_i32x4_add(m_hi, cc));
        const v128_t best_e = wasm_i32x4_min(e0, e1);
        const v128_t lose_e = wasm_i32x4_max(e0, e1);
        const v128_t pred_e = wasm_v128_or(p0, wasm_v128_and(wasm_i32x4_lt(e1, e0), c4));
        const v128_t del_e = wasm_v128_bitselect(vmax32, wasm_i32x4_sub(lose_e, best_e), wasm_i32x4_eq(lose_e, vinf));

        v128_t best_o = vinf;
        v128_t pred_o = p0;
        v128_t del_o = vmax32;
        if (t < data_steps) {
            const v128_t o0 = wasm_i32x4_min(vinf, wasm_i32x4_add(m_lo, cc));
            const v128_t o1 = wasm_i32x4_min(vinf, wasm_i32x4_add(m_hi, ce));
            best_o = wasm_i32x4_min(o0, o1);
            const v128_t lose_o = wasm_i32x4_max(o0, o1);
            pred_o = wasm_v128_or(p0, wasm_v128_and(wasm_i32x4_lt(o1, o0), c4));
            del_o = wasm_v128_bitselect(vmax32, wasm_i32x4_sub(lose_o, best_o), wasm_i32x4_eq(lose_o, vinf));
        }

        const v128_t nxt_lo = wasm_i32x4_shuffle(best_e, best_o, 0, 4, 1, 5);
        const v128_t nxt_hi = wasm_i32x4_shuffle(best_e, best_o, 2, 6, 3, 7);

        v128_t vmin = wasm_i32x4_min(nxt_lo, nxt_hi);
        vmin = wasm_i32x4_min(vmin, wasm_i32x4_shuffle(vmin, vmin, 2, 3, 0, 1));
        vmin = wasm_i32x4_min(vmin, wasm_i32x4_shuffle(vmin, vmin, 1, 0, 3, 2));

        m_lo = wasm_i32x4_sub(nxt_lo, wasm_v128_and(vmin, wasm_i32x4_lt(nxt_lo, vinf)));
        m_hi = wasm_i32x4_sub(nxt_hi, wasm_v128_and(vmin, wasm_i32x4_lt(nxt_hi, vinf)));

        wasm_v128_store64_lane(
            pred_states_out + static_cast<size_t>(t) * 8u,
            wasm_i8x16_shuffle(pred_e, pred_o, 0, 16, 4, 20, 8, 24, 12, 28, 0, 0, 0, 0, 0, 0, 0, 0),
            0);

        wasm_v128_store(runner_up_delta + static_cast<size_t>(t) * 8u,
                        wasm_i32x4_shuffle(del_e, del_o, 0, 4, 1, 5));
        wasm_v128_store(runner_up_delta + static_cast<size_t>(t) * 8u + 4u,
                        wasm_i32x4_shuffle(del_e, del_o, 2, 6, 3, 7));
    }

    wasm_v128_store(end_metrics_out, m_lo);
    wasm_v128_store(end_metrics_out + 4u, m_hi);
}

static void reverse_bytes_lsb_msb_wasm(
    const uint8_t *src, uint8_t *dst, size_t byte_count) noexcept {
    const v128_t lut_lo = wasm_u8x16_const(
        0x00u, 0x80u, 0x40u, 0xC0u, 0x20u, 0xA0u, 0x60u, 0xE0u,
        0x10u, 0x90u, 0x50u, 0xD0u, 0x30u, 0xB0u, 0x70u, 0xF0u);
    const v128_t lut_hi = wasm_u8x16_const(
        0x00u, 0x08u, 0x04u, 0x0Cu, 0x02u, 0x0Au, 0x06u, 0x0Eu,
        0x01u, 0x09u, 0x05u, 0x0Du, 0x03u, 0x0Bu, 0x07u, 0x0Fu);
    const v128_t m0f = wasm_u8x16_const_splat(0x0Fu);
    size_t i = 0u;
    for (; i + 16u <= byte_count; i += 16u) {
        const v128_t v = wasm_v128_load(src + i);
        const v128_t lo = wasm_swizzle_nib(lut_lo, wasm_v128_and(v, m0f));
        const v128_t hi = wasm_swizzle_nib(lut_hi, wasm_v128_and(wasm_u16x8_shr(v, 4), m0f));
        wasm_v128_store(dst + i, wasm_v128_or(lo, hi));
    }
    for (; i < byte_count; ++i) {
        dst[i] = bitrev8_scalar(src[i]);
    }
}

} // namespace

extern const WirelessKernelTable kWirelessTableWasmSimd128 = {
    &adsb_count_valid_sums_wasm,
    &ble_demap_p4_q8_wasm,
    &ble_k4_forward_acs_8_wasm,
    &reverse_bytes_lsb_msb_wasm,
};

} // namespace bobcat::wireless
