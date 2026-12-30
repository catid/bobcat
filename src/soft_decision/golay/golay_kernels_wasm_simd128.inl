/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — WebAssembly SIMD128 kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define BOBCAT_GOLAY_KERN_NS golay_kern_wasm_simd128
#include <wasm_simd128.h>
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"

namespace bobcat::golay {
namespace {
namespace isa_wasm_simd128 {
#include "golay/kernels/wasm_simd128.inl"

__attribute__((noinline)) static void wasm_prep_look24(
    const int16_t *src24,
    uint32_t coset_mask24,
    bool sign_model,
    const uint32_t *logadd_ceil_q16,
    int16_t *dst_adj32,
    int64_t *out_sum_abs_q8,
    int64_t *out_common_lo) noexcept {
    const v128_t bpos = wasm_u16x8_const(1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u);
    const v128_t m0 = wasm_i16x8_eq(wasm_v128_and(wasm_u16x8_splat(static_cast<uint16_t>(coset_mask24 & 0xFFu)), bpos), bpos);
    const v128_t m1 = wasm_i16x8_eq(wasm_v128_and(wasm_u16x8_splat(static_cast<uint16_t>((coset_mask24 >> 8u) & 0xFFu)), bpos), bpos);
    const v128_t m2 = wasm_i16x8_eq(wasm_v128_and(wasm_u16x8_splat(static_cast<uint16_t>((coset_mask24 >> 16u) & 0xFFu)), bpos), bpos);

    const v128_t r0 = wasm_v128_load(src24 + 0);
    const v128_t r1 = wasm_v128_load(src24 + 8);
    const v128_t r2 = wasm_v128_load(src24 + 16);
    wasm_v128_store(dst_adj32 + 0, wasm_v128_bitselect(wasm_i16x8_neg(r0), r0, m0));
    wasm_v128_store(dst_adj32 + 8, wasm_v128_bitselect(wasm_i16x8_neg(r1), r1, m1));
    wasm_v128_store(dst_adj32 + 16, wasm_v128_bitselect(wasm_i16x8_neg(r2), r2, m2));
    wasm_v128_store(dst_adj32 + 24, wasm_i16x8_const_splat(0));

    const v128_t s0 = wasm_u32x4_extadd_pairwise_u16x8(wasm_i16x8_abs(r0));
    const v128_t s1 = wasm_u32x4_extadd_pairwise_u16x8(wasm_i16x8_abs(r1));
    const v128_t s2 = wasm_u32x4_extadd_pairwise_u16x8(wasm_i16x8_abs(r2));
    const v128_t s012 = wasm_i32x4_add(wasm_i32x4_add(s0, s1), s2);
    const uint32_t sum_u32 = wasm_u32x4_extract_lane(s012, 0) + wasm_u32x4_extract_lane(s012, 1) +
                             wasm_u32x4_extract_lane(s012, 2) + wasm_u32x4_extract_lane(s012, 3);
    *out_sum_abs_q8 = static_cast<int64_t>(sum_u32);

    int64_t common_lo = 0;
    if (sign_model) {
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (uint32_t i = 0u; i < 24u; ++i) {
            const int32_t v = static_cast<int32_t>(src24[i]);
            const uint32_t m = static_cast<uint32_t>(v < 0 ? -v : v);
            if (m != 0u) {
                const int64_t fc = (m <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m]) : int64_t{1};
                common_lo += (int64_t{65536} - fc);
            }
        }
    }
    *out_common_lo = common_lo;
}

static void turyn_batch_scan_impl(
    const int16_t *looks_q8,
    size_t looks,
    uint32_t coset_mask24,
    uint32_t flags,
    uint32_t model,
    const uint32_t *logadd_ceil_q16,
    int16_t *scratch_adj32,
    int32_t *scratch_w3x64,
    bobcat_short_look_t *out_looks,
    size_t *out_best_idx,
    M17BatchPartAccum *opt_part_acc) noexcept {
    golay_kern::run_turyn_batch_scan_generic(
        looks_q8, looks, coset_mask24, flags, model, logadd_ceil_q16,
        scratch_adj32, scratch_w3x64, out_looks, out_best_idx, opt_part_acc,
        turyn_ml_impl, turyn_runner_up_impl, wasm_prep_look24, wasm_turyn_part512);
}
} // namespace isa_wasm_simd128
} // namespace

const GolayKernelTable kGolayKernelsWasmSimd128 = {
    isa_wasm_simd128::turyn_ml_impl,
    isa_wasm_simd128::turyn_runner_up_impl,
    isa_wasm_simd128::syndrome_acs_impl,
    isa_wasm_simd128::turyn_batch_scan_impl,
    isa_wasm_simd128::p25_nid_propose_impl,
};

} // namespace bobcat::golay
