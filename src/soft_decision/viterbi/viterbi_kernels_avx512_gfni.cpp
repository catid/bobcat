/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Viterbi/WAVA/MLSE KernelTable TU (avx512_gfni)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <string.h>
#include <immintrin.h>
#include "viterbi/kernels_common.hpp"
#define BOBCAT_HAS_TU_GFNI 1
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl,gfni"))), apply_to=function)
#endif
#include "viterbi/avx512_common.hpp"
#include "viterbi/ccsds_chien_simd.hpp"
#include "rs1b/kernels.hpp"

namespace bobcat::viterbi {
namespace k_avx512_gfni {
namespace {

static void conv_encode_bytes_impl(
    const uint8_t *in_bytes,
    size_t byte_count,
    uint8_t init_prev_byte,
    const ConvBytePlan *plan,
    uint8_t *out_coded_bytes) noexcept {
    const __m512i mp_hi = _mm512_set1_epi64(static_cast<int64_t>(plan->mat_prev_hi));
    const __m512i mc_hi = _mm512_set1_epi64(static_cast<int64_t>(plan->mat_cur_hi));
    const __m512i mp_lo = _mm512_set1_epi64(static_cast<int64_t>(plan->mat_prev_lo));
    const __m512i mc_lo = _mm512_set1_epi64(static_cast<int64_t>(plan->mat_cur_lo));
    const __m512i v_inv = _mm512_set1_epi8(static_cast<char>(plan->inv_byte));
    const __m512i qidx0 = _mm512_setr_epi64(0, 1, 8, 9, 2, 3, 10, 11);
    const __m512i qidx1 = _mm512_setr_epi64(4, 5, 12, 13, 6, 7, 14, 15);

    size_t j = 0u;
    for (; j + 64u <= byte_count; j += 64u) {
        const __m512i cur = _mm512_loadu_si512(in_bytes + j);
        const __m512i prev = (j == 0u)
            ? _mm512_alignr_epi8(
                  cur,
                  _mm512_alignr_epi32(cur, _mm512_set1_epi8(static_cast<char>(init_prev_byte)), 12),
                  15)
            : _mm512_loadu_si512(in_bytes + j - 1u);

        const __m512i hi = _mm512_xor_si512(
            _mm512_xor_si512(
                _mm512_gf2p8affine_epi64_epi8(prev, mp_hi, 0),
                _mm512_gf2p8affine_epi64_epi8(cur, mc_hi, 0)),
            v_inv);
        const __m512i lo = _mm512_xor_si512(
            _mm512_xor_si512(
                _mm512_gf2p8affine_epi64_epi8(prev, mp_lo, 0),
                _mm512_gf2p8affine_epi64_epi8(cur, mc_lo, 0)),
            v_inv);

        const __m512i unp_lo = _mm512_unpacklo_epi8(hi, lo);
        const __m512i unp_hi = _mm512_unpackhi_epi8(hi, lo);
        _mm512_storeu_si512(out_coded_bytes + 2u * j, _mm512_permutex2var_epi64(unp_lo, qidx0, unp_hi));
        _mm512_storeu_si512(out_coded_bytes + 2u * j + 64u, _mm512_permutex2var_epi64(unp_lo, qidx1, unp_hi));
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
    return avx512_core::conv_acs_avx512(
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
    return avx512_core::circular_wava4_avx512(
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
    const uint64_t mat_u64 = (to_dual != 0u) ? kern::kConvToDualMat : kern::kDualToConvMat;
    const __m512i mat = _mm512_set1_epi64(static_cast<int64_t>(mat_u64));
    size_t i = 0u;
    for (; i + 64u <= count; i += 64u) {
        const __m512i v = _mm512_loadu_si512(src + i);
        _mm512_storeu_si512(dst + i, _mm512_gf2p8affine_epi64_epi8(v, mat, 0));
    }
    kern::scalar_ccsds_dual_range(src, i, count, to_dual, dst);
}

static void wava_closed_origins_impl(
    const uint8_t *pass_win_out, uint32_t total_steps, uint32_t num_states,
    uint8_t *orig_scratch, uint8_t *closed_out) noexcept {
    avx512_core::wava_closed_origins_avx512(pass_win_out, total_steps, num_states, orig_scratch, closed_out);
}

static void build_step_bm4_unp_impl(
    const int16_t *llrs_q8, uint32_t total_steps, int32_t *step_bm4) noexcept {
    avx2_core::build_step_bm4_unp_avx2(llrs_q8, total_steps, step_bm4);
}

} // namespace
} // namespace k_avx512_gfni

void ccsds_chien_avx512_gfni(
    const uint8_t *lambda,
    uint32_t tot_deg,
    const uint8_t *is_erased_255,
    uint8_t *root_pos,
    uint32_t &root_cnt,
    uint32_t &eras_found) noexcept {
    if (tot_deg <= 4u) {
        ccsds_simd::ccsds_solve_deg234(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return;
    }
    root_cnt = 0u;
    eras_found = 0u;
    const uint8_t *map = rs1b::gf8_tables().to_aes_lut[rs1b::kRep187Poly];
    const uint8_t *xx = rs1b::ccsds_poly_255_223_plan().xj_inv_aes;
    const __m512i x0 = _mm512_load_si512(xx + 0);
    const __m512i x1 = _mm512_load_si512(xx + 64);
    const __m512i x2 = _mm512_load_si512(xx + 128);
    const __m512i x3 = _mm512_load_si512(xx + 192);
    __m512i a = _mm512_set1_epi8(static_cast<char>(map[lambda[tot_deg]]));
    __m512i b = a;
    __m512i c = a;
    __m512i d = a;
    for (uint32_t i = tot_deg; i-- > 0u;) {
        const __m512i t = _mm512_set1_epi8(static_cast<char>(map[lambda[i]]));
        a = _mm512_xor_si512(t, _mm512_gf2p8mul_epi8(a, x0));
        b = _mm512_xor_si512(t, _mm512_gf2p8mul_epi8(b, x1));
        c = _mm512_xor_si512(t, _mm512_gf2p8mul_epi8(c, x2));
        d = _mm512_xor_si512(t, _mm512_gf2p8mul_epi8(d, x3));
    }
    const __m512i zero = _mm512_setzero_si512();
    auto collect = [&](uint32_t off, __m512i val) noexcept {
        uint64_t m = _mm512_cmpeq_epi8_mask(val, zero);
        while (m != 0ULL) {
            const uint32_t j = off + ctz64(m);
            if (j < 255u && root_cnt < tot_deg) {
                root_pos[root_cnt++] = static_cast<uint8_t>(j);
                eras_found += static_cast<uint32_t>(is_erased_255[j] != 0u);
            }
            m &= (m - 1ULL);
        }
    };
    collect(0u, a);
    collect(64u, b);
    collect(128u, c);
    collect(192u, d);
}

extern const ViterbiKernelTable kViterbiAvx512Gfni = {
    &k_avx512_gfni::conv_encode_bytes_impl,
    &k_avx512_gfni::conv_acs_forward_impl,
    &k_avx512_gfni::circular_acs_wava4_impl,
    &k_avx512_gfni::line_acs_forward_impl,
    &k_avx512_gfni::ccsds_dual_xform_impl,
    &k_avx512_gfni::wava_closed_origins_impl,
    &k_avx512_gfni::build_step_bm4_unp_impl,
};

} // namespace bobcat::viterbi
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#undef BOBCAT_HAS_TU_GFNI
#endif
namespace bobcat { using bobcat_tu_anchor_viterbi_kernels_avx512_gfni = int; }
