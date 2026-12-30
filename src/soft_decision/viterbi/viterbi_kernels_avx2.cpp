/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Viterbi/WAVA/MLSE KernelTable TU (avx2)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <string.h>
#include <immintrin.h>
#include "viterbi/kernels_common.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx2"))), apply_to=function)
#endif
#include "viterbi/avx2_common.hpp"

namespace bobcat::viterbi {
namespace k_avx2 {
namespace {

static inline __m256i bcast128_to_256(const uint8_t *tbl16) noexcept {
    return _mm256_broadcastsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i *>(tbl16)));
}

static void conv_encode_bytes_impl(
    const uint8_t *in_bytes,
    size_t byte_count,
    uint8_t init_prev_byte,
    const ConvBytePlan *plan,
    uint8_t *out_coded_bytes) noexcept {
    const __m256i mask_lo = _mm256_set1_epi8(0x0F);
    const __m256i v_inv = _mm256_set1_epi8(static_cast<char>(plan->inv_byte));
    const __m256i tp_hi_lo = bcast128_to_256(plan->nib_prev_hi_lo);
    const __m256i tp_hi_hi = bcast128_to_256(plan->nib_prev_hi_hi);
    const __m256i tc_hi_lo = bcast128_to_256(plan->nib_cur_hi_lo);
    const __m256i tc_hi_hi = bcast128_to_256(plan->nib_cur_hi_hi);
    const __m256i tp_lo_lo = bcast128_to_256(plan->nib_prev_lo_lo);
    const __m256i tp_lo_hi = bcast128_to_256(plan->nib_prev_lo_hi);
    const __m256i tc_lo_lo = bcast128_to_256(plan->nib_cur_lo_lo);
    const __m256i tc_lo_hi = bcast128_to_256(plan->nib_cur_lo_hi);

    size_t j = 0u;
    for (; j + 32u <= byte_count; j += 32u) {
        const __m256i cur = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in_bytes + j));
        const __m256i prev = (j == 0u)
            ? _mm256_alignr_epi8(
                  cur,
                  _mm256_permute2x128_si256(cur, _mm256_set1_epi8(static_cast<char>(init_prev_byte)), 0x02),
                  15)
            : _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in_bytes + j - 1u));

        const __m256i p_lo = _mm256_and_si256(prev, mask_lo);
        const __m256i p_hi = _mm256_and_si256(_mm256_srli_epi16(prev, 4), mask_lo);
        const __m256i c_lo = _mm256_and_si256(cur, mask_lo);
        const __m256i c_hi = _mm256_and_si256(_mm256_srli_epi16(cur, 4), mask_lo);

        const __m256i hi = _mm256_xor_si256(
            _mm256_xor_si256(_mm256_shuffle_epi8(tp_hi_lo, p_lo), _mm256_shuffle_epi8(tp_hi_hi, p_hi)),
            _mm256_xor_si256(
                _mm256_xor_si256(_mm256_shuffle_epi8(tc_hi_lo, c_lo), _mm256_shuffle_epi8(tc_hi_hi, c_hi)),
                v_inv));
        const __m256i lo = _mm256_xor_si256(
            _mm256_xor_si256(_mm256_shuffle_epi8(tp_lo_lo, p_lo), _mm256_shuffle_epi8(tp_lo_hi, p_hi)),
            _mm256_xor_si256(
                _mm256_xor_si256(_mm256_shuffle_epi8(tc_lo_lo, c_lo), _mm256_shuffle_epi8(tc_lo_hi, c_hi)),
                v_inv));

        const __m256i unp_lo = _mm256_unpacklo_epi8(hi, lo);
        const __m256i unp_hi = _mm256_unpackhi_epi8(hi, lo);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_coded_bytes + 2u * j),
                            _mm256_permute2x128_si256(unp_lo, unp_hi, 0x20));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_coded_bytes + 2u * j + 32u),
                            _mm256_permute2x128_si256(unp_lo, unp_hi, 0x31));
    }
    kern::scalar_conv_encode_range(in_bytes, j, byte_count, init_prev_byte, plan, out_coded_bytes);
}

static int64_t conv_acs_forward_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t data_steps,
    uint32_t num_states,
    uint32_t start_state,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    return avx2_core::conv_acs_avx2(
        step_bm4, total_steps, data_steps, num_states, start_state,
        plan, metric_a, metric_b, win_out, delta_out);
}

static uint32_t circular_acs_wava4_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t num_states,
    const ConvAcsPlan *plan,
    int32_t *metric_a,
    int32_t *metric_b,
    uint8_t *pass_win_out,
    int32_t *pass1_end_metrics) noexcept {
    return avx2_core::circular_wava4_avx2(
        step_bm4, total_steps, num_states, plan,
        metric_a, metric_b, pass_win_out, pass1_end_metrics);
}

static int64_t line_acs_forward_impl(
    const int32_t *step_bm4,
    uint32_t total_steps,
    uint32_t line_code,
    uint32_t start_state,
    int32_t *end_metrics,
    uint8_t *win_out,
    uint32_t *delta_out) noexcept {
    return avx2_core::line_acs_avx2(
        step_bm4, total_steps, line_code, start_state, end_metrics, win_out, delta_out);
}

static void ccsds_dual_xform_impl(
    const uint8_t *src,
    size_t count,
    uint32_t to_dual,
    uint8_t *dst) noexcept {
    const __m256i mask_lo = _mm256_set1_epi8(0x0F);
    const __m256i t_lo = bcast128_to_256(
        (to_dual != 0u) ? kern::kDualLuts.nib_to_dual_lo : kern::kDualLuts.nib_to_conv_lo);
    const __m256i t_hi = bcast128_to_256(
        (to_dual != 0u) ? kern::kDualLuts.nib_to_dual_hi : kern::kDualLuts.nib_to_conv_hi);

    size_t i = 0u;
    for (; i + 32u <= count; i += 32u) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + i));
        const __m256i lo = _mm256_and_si256(v, mask_lo);
        const __m256i hi = _mm256_and_si256(_mm256_srli_epi16(v, 4), mask_lo);
        const __m256i out = _mm256_xor_si256(_mm256_shuffle_epi8(t_lo, lo), _mm256_shuffle_epi8(t_hi, hi));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), out);
    }
    kern::scalar_ccsds_dual_range(src, i, count, to_dual, dst);
}

static void wava_closed_origins_impl(
    const uint8_t *pass_win_out, uint32_t total_steps, uint32_t num_states,
    uint8_t *orig_scratch, uint8_t *closed_out) noexcept {
    avx2_core::wava_closed_origins_avx2(pass_win_out, total_steps, num_states, orig_scratch, closed_out);
}

static void build_step_bm4_unp_impl(
    const int16_t *llrs_q8, uint32_t total_steps, int32_t *step_bm4) noexcept {
    avx2_core::build_step_bm4_unp_avx2(llrs_q8, total_steps, step_bm4);
}

} // namespace
} // namespace k_avx2

extern const ViterbiKernelTable kViterbiAvx2 = {
    &k_avx2::conv_encode_bytes_impl,
    &k_avx2::conv_acs_forward_impl,
    &k_avx2::circular_acs_wava4_impl,
    &k_avx2::line_acs_forward_impl,
    &k_avx2::ccsds_dual_xform_impl,
    &k_avx2::wava_closed_origins_impl,
    &k_avx2::build_step_bm4_unp_impl,
};

} // namespace bobcat::viterbi
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_viterbi_kernels_avx2 = int; }
