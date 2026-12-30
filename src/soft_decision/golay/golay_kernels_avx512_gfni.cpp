/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — AVX-512 kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#define BOBCAT_GOLAY_KERN_NS golay_kern_avx512_gfni
#define BOBCAT_GOLAY_AVX2_NS golay_avx2_in512g
#define BOBCAT_GOLAY_AVX512_NS golay_avx512_gfni
#include <immintrin.h>
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"
#include <string.h>
#include "core/checked.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl,gfni"))), apply_to=function)
#endif
#include "golay/kernels/avx2_common.hpp"
#include "golay/kernels/avx512_common.hpp"
#include "core/checked.hpp"

namespace bobcat::golay {
namespace {
namespace isa_avx512_gfni {

static void turyn_ml_impl(
    const int16_t *llr_q8_24,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    const __m256i raw_lo = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(llr_q8_24));
    const __m128i raw_hi = _mm_loadu_si128(reinterpret_cast<const __m128i *>(llr_q8_24 + 16));
    const __m512i raw24 = _mm512_inserti32x4(_mm512_zextsi256_si512(raw_lo), raw_hi, 2);

    if (BOBCAT_LIKELY(
            _mm512_cmpgt_epu16_mask(_mm512_abs_epi16(raw24), _mm512_set1_epi16(170)) == 0u)) {
        golay_avx512::turyn_avx512_fast16(raw24, out_w3x64, out_summary_u32, out_metrics_s32);
        return;
    }
    const int32_t top1_key = golay_avx512::turyn_avx512_wide32_key(raw24, out_w3x64);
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
    golay_avx512::syndrome_acs_avx512_core(
        n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
        bridge_src0, bridge_src1, cut_offsets, llr_q8, fwd_layers,
        survivors, out_bits_wire, out_best_disagree_q8,
        out_second_bits_wire, out_second_disagree_q8);
}


static inline void avx512_prep_look24(
    const int16_t *src24,
    uint32_t coset_mask24,
    bool sign_model,
    const uint32_t *logadd_ceil_q16,
    int16_t *dst_adj32,
    int64_t *out_sum_abs_q8,
    int64_t *out_common_lo) noexcept {
    const __m512i zero = _mm512_setzero_si512();
    const __m256i raw_lo = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src24));
    const __m128i raw_hi = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src24 + 16));
    const __m512i raw24 = _mm512_inserti32x4(_mm512_zextsi256_si512(raw_lo), raw_hi, 2);
    const __mmask32 flip_m = _cvtu32_mask32(coset_mask24 & 0xFFFFFFu);
    const __m512i adj24 = _mm512_mask_sub_epi16(raw24, flip_m, zero, raw24);
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(dst_adj32), adj24);

    int64_t sum_abs = 0;
    int64_t common_lo = 0;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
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
    size_t *out_best_idx,
    M17BatchPartAccum *opt_part_acc) noexcept {
    golay_kern::run_turyn_batch_scan_generic(
        looks_q8, looks, coset_mask24, flags, model, logadd_ceil_q16,
        scratch_adj32, scratch_w3x64, out_looks, out_best_idx, opt_part_acc,
        turyn_ml_impl, turyn_runner_up_impl, avx512_prep_look24, golay_avx512::avx512_turyn_part512);
}


static int32_t p25_nid_propose_impl(
    const int16_t *llr_q8_64,
    int32_t *scratch_tbin384,
    int32_t *out_nested_scores,
    int32_t *out_bmax_256) noexcept {
    return golay_avx512::p25_nid_propose_avx512_core(
        llr_q8_64, scratch_tbin384, out_nested_scores, out_bmax_256);
}

} // namespace isa_avx512_gfni
} // namespace

const GolayKernelTable kGolayKernelsAvx512Gfni = {
    isa_avx512_gfni::turyn_ml_impl,
    isa_avx512_gfni::turyn_runner_up_impl,
    isa_avx512_gfni::syndrome_acs_impl,
    isa_avx512_gfni::turyn_batch_scan_impl,
    isa_avx512_gfni::p25_nid_propose_impl,
};

} // namespace bobcat::golay
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_golay_kernels_avx512_gfni = int; }
