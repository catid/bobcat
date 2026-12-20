/*
 * Bobcat (BOBCAT_1.0) — AVX2 kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define BOBCAT_GOLAY_KERN_NS golay_kern_avx2_gfni
#define BOBCAT_GOLAY_AVX2_NS golay_avx2_gfni
#include <immintrin.h>
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"
#include "golay/kernels/avx2_common.hpp"

namespace bobcat::golay {
namespace {
namespace isa_avx2_gfni {

static void turyn_ml_impl(
    const int16_t *llr_q8_24,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    const __m256i raw_lo = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(llr_q8_24));
    const __m128i raw_hi = _mm_loadu_si128(reinterpret_cast<const __m128i *>(llr_q8_24 + 16));
    const __m256i over_lo = _mm256_subs_epu16(_mm256_abs_epi16(raw_lo), _mm256_set1_epi16(170));
    const __m128i over_hi = _mm_subs_epu16(_mm_abs_epi16(raw_hi), _mm_set1_epi16(170));
    const __m256i over = _mm256_or_si256(over_lo, _mm256_broadcastsi128_si256(over_hi));

    if (__builtin_expect(_mm256_testz_si256(over, over) != 0, 1)) {
        golay_avx2::turyn_avx2_fast16(raw_lo, raw_hi, out_w3x64, out_summary_u32, out_metrics_s32);
        return;
    }
    const int32_t top1_key = golay_avx2::turyn_avx2_wide32_key(llr_q8_24, out_w3x64);
    golay_kern::finalize_turyn_top1_w32(
        out_w3x64, top1_key, 0u, 0u, 0u, false, out_summary_u32, out_metrics_s32);
}

static void turyn_runner_up_impl(
    int32_t *w3x64,
    uint32_t summary_flag16,
    uint32_t cw0_in,
    uint32_t tr_win,
    int32_t corr0,
    uint32_t *out_cw0,
    uint32_t *out_cw1,
    int32_t *out_corr1) noexcept {
    golay_avx2::turyn_runner_up_ymm(
        w3x64, summary_flag16, cw0_in, tr_win, corr0, out_cw0, out_cw1, out_corr1);
}

static void syndrome_acs_impl(
    uint32_t n_steps,
    const uint8_t *order,
    const uint8_t *step_ops,
    const uint16_t *step_cur_sz,
    const uint16_t *step_nxt_sz,
    const uint16_t *step_delta,
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const uint32_t *cut_offsets,
    const int16_t *llr_q8,
    int32_t *fwd_layers,
    uint8_t *survivors,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8,
    uint8_t *out_second_bits_wire,
    int64_t *out_second_disagree_q8) noexcept {
    golay_avx2::syndrome_acs_avx2_core(
        n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
        bridge_src0, bridge_src1, cut_offsets, llr_q8, fwd_layers,
        survivors, out_bits_wire, out_best_disagree_q8,
        out_second_bits_wire, out_second_disagree_q8);
}


static inline void avx2_prep_look24(
    const int16_t *src24,
    uint32_t coset_mask24,
    bool sign_model,
    const uint32_t *logadd_ceil_q16,
    int16_t *dst_adj32,
    int64_t *out_sum_abs_q8,
    int64_t *out_common_lo) noexcept {
    const __m256i s_lo = _mm256_setr_epi16(
        (coset_mask24 & (1u << 0)) ? -1 : 1,  (coset_mask24 & (1u << 1)) ? -1 : 1,
        (coset_mask24 & (1u << 2)) ? -1 : 1,  (coset_mask24 & (1u << 3)) ? -1 : 1,
        (coset_mask24 & (1u << 4)) ? -1 : 1,  (coset_mask24 & (1u << 5)) ? -1 : 1,
        (coset_mask24 & (1u << 6)) ? -1 : 1,  (coset_mask24 & (1u << 7)) ? -1 : 1,
        (coset_mask24 & (1u << 8)) ? -1 : 1,  (coset_mask24 & (1u << 9)) ? -1 : 1,
        (coset_mask24 & (1u << 10)) ? -1 : 1, (coset_mask24 & (1u << 11)) ? -1 : 1,
        (coset_mask24 & (1u << 12)) ? -1 : 1, (coset_mask24 & (1u << 13)) ? -1 : 1,
        (coset_mask24 & (1u << 14)) ? -1 : 1, (coset_mask24 & (1u << 15)) ? -1 : 1);
    const __m128i s_hi = _mm_setr_epi16(
        (coset_mask24 & (1u << 16)) ? -1 : 1, (coset_mask24 & (1u << 17)) ? -1 : 1,
        (coset_mask24 & (1u << 18)) ? -1 : 1, (coset_mask24 & (1u << 19)) ? -1 : 1,
        (coset_mask24 & (1u << 20)) ? -1 : 1, (coset_mask24 & (1u << 21)) ? -1 : 1,
        (coset_mask24 & (1u << 22)) ? -1 : 1, (coset_mask24 & (1u << 23)) ? -1 : 1);

    const __m256i vlo = _mm256_sign_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(src24)), s_lo);
    const __m128i vhi = _mm_sign_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src24 + 16)), s_hi);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst_adj32), vlo);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst_adj32 + 16), vhi);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst_adj32 + 24), _mm_setzero_si128());

    int64_t sum_abs = 0;
    int64_t common_lo = 0;
    for (uint32_t i = 0u; i < 24u; ++i) {
        const int32_t v = static_cast<int32_t>(dst_adj32[i]);
        const uint32_t m = static_cast<uint32_t>(v < 0 ? -v : v);
        sum_abs += static_cast<int64_t>(m);
        if (sign_model && m != 0u) {
            const int64_t fc = (m <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m]) : int64_t{1};
            common_lo += (int64_t{65536} - fc);
        }
    }
    *out_sum_abs_q8 = sum_abs;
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
    size_t *out_best_idx) noexcept {
    golay_kern::run_turyn_batch_scan_generic(
        looks_q8, looks, coset_mask24, flags, model, logadd_ceil_q16,
        scratch_adj32, scratch_w3x64, out_looks, out_best_idx,
        turyn_ml_impl, turyn_runner_up_impl, avx2_prep_look24);
}

} // namespace isa_avx2_gfni
} // namespace

const GolayKernelTable kGolayKernelsAvx2Gfni = {
    isa_avx2_gfni::turyn_ml_impl,
    isa_avx2_gfni::turyn_runner_up_impl,
    isa_avx2_gfni::syndrome_acs_impl,
    isa_avx2_gfni::turyn_batch_scan_impl,
};

} // namespace bobcat::golay
