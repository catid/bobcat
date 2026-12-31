/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Viterbi/WAVA/MLSE KernelTable TU (avx2_gfni)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <string.h>
#include <immintrin.h>
#include "viterbi/kernels_common.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx2,gfni"))), apply_to=function)
#endif
#include "viterbi/avx2_common.hpp"
#include "viterbi/ccsds_chien_simd.hpp"
#include "rs1b/kernels.hpp"

namespace bobcat::viterbi {
namespace k_avx2_gfni {
namespace {

static void conv_encode_bytes_impl(
    const uint8_t *in_bytes,
    size_t byte_count,
    uint8_t init_prev_byte,
    const ConvBytePlan *plan,
    uint8_t *out_coded_bytes) noexcept {
    // 1-instruction VGF2P8AFFINEQB parallel GF(2) byte convolution + interleave
    const __m256i mp_hi = _mm256_set1_epi64x(static_cast<int64_t>(plan->mat_prev_hi));
    const __m256i mc_hi = _mm256_set1_epi64x(static_cast<int64_t>(plan->mat_cur_hi));
    const __m256i mp_lo = _mm256_set1_epi64x(static_cast<int64_t>(plan->mat_prev_lo));
    const __m256i mc_lo = _mm256_set1_epi64x(static_cast<int64_t>(plan->mat_cur_lo));
    const __m256i v_inv = _mm256_set1_epi8(static_cast<char>(plan->inv_byte));

    size_t j = 0u;
    for (; j + 32u <= byte_count; j += 32u) {
        const __m256i cur = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in_bytes + j));
        const __m256i prev = (j == 0u)
            ? _mm256_alignr_epi8(
                  cur,
                  _mm256_permute2x128_si256(cur, _mm256_set1_epi8(static_cast<char>(init_prev_byte)), 0x02),
                  15)
            : _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in_bytes + j - 1u));

        const __m256i hi = _mm256_xor_si256(
            _mm256_xor_si256(
                _mm256_gf2p8affine_epi64_epi8(prev, mp_hi, 0),
                _mm256_gf2p8affine_epi64_epi8(cur, mc_hi, 0)),
            v_inv);
        const __m256i lo = _mm256_xor_si256(
            _mm256_xor_si256(
                _mm256_gf2p8affine_epi64_epi8(prev, mp_lo, 0),
                _mm256_gf2p8affine_epi64_epi8(cur, mc_lo, 0)),
            v_inv);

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
    const uint64_t mat_u64 = (to_dual != 0u) ? kern::kConvToDualMat : kern::kDualToConvMat;
    const __m256i mat = _mm256_set1_epi64x(static_cast<int64_t>(mat_u64));
    size_t i = 0u;
    for (; i + 32u <= count; i += 32u) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + i));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), _mm256_gf2p8affine_epi64_epi8(v, mat, 0));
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
} // namespace k_avx2_gfni

void ccsds_chien_avx2_gfni(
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
    const __m256i zero = _mm256_setzero_si256();
    for (uint32_t base = 0u; base < 256u; base += 128u) {
        const __m256i x0 = _mm256_load_si256(reinterpret_cast<const __m256i *>(xx + base + 0));
        const __m256i x1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(xx + base + 32));
        const __m256i x2 = _mm256_load_si256(reinterpret_cast<const __m256i *>(xx + base + 64));
        const __m256i x3 = _mm256_load_si256(reinterpret_cast<const __m256i *>(xx + base + 96));
        __m256i a = _mm256_set1_epi8(static_cast<char>(map[lambda[tot_deg]]));
        __m256i b = a;
        __m256i c = a;
        __m256i d = a;
        for (uint32_t i = tot_deg; i-- > 0u;) {
            const __m256i t = _mm256_set1_epi8(static_cast<char>(map[lambda[i]]));
            a = _mm256_xor_si256(t, _mm256_gf2p8mul_epi8(a, x0));
            b = _mm256_xor_si256(t, _mm256_gf2p8mul_epi8(b, x1));
            c = _mm256_xor_si256(t, _mm256_gf2p8mul_epi8(c, x2));
            d = _mm256_xor_si256(t, _mm256_gf2p8mul_epi8(d, x3));
        }
        auto collect = [&](uint32_t off, __m256i val) noexcept {
            uint64_t m = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(val, zero)));
            while (m != 0ULL) {
                const uint32_t j = base + off + ctz64(m);
                if (j < 255u && root_cnt < tot_deg) {
                    root_pos[root_cnt++] = static_cast<uint8_t>(j);
                    eras_found += static_cast<uint32_t>(is_erased_255[j] != 0u);
                }
                m &= (m - 1ULL);
            }
        };
        collect(0u, a);
        collect(32u, b);
        collect(64u, c);
        collect(96u, d);
    }
}

extern const ViterbiKernelTable kViterbiAvx2Gfni = {
    &k_avx2_gfni::conv_encode_bytes_impl,
    &k_avx2_gfni::conv_acs_forward_impl,
    &k_avx2_gfni::circular_acs_wava4_impl,
    &k_avx2_gfni::line_acs_forward_impl,
    &k_avx2_gfni::ccsds_dual_xform_impl,
    &k_avx2_gfni::wava_closed_origins_impl,
    &k_avx2_gfni::build_step_bm4_unp_impl,
};

} // namespace bobcat::viterbi
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_viterbi_kernels_avx2_gfni = int; }
