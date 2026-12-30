/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — ARM64 KernelTable TU (neon_sha3) for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)

#define BOBCAT_TPC_NEON_DETAIL_NS neon_sha3_detail
#include "tpc/neon_common.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes,dotprod,sha3"))), apply_to=function)
#endif

namespace bobcat::tpc {
namespace {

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
            const uint8x16_t lane_word_1 = vld1q_u8(dst + 16u);
            const uint8x16_t p0_lo = vqtbl1q_u8(par_lut, vandq_u8(v0, m0f));
            const uint8x16_t p0_hi = vqtbl1q_u8(par_lut, vshrq_n_u8(v0, 4));
            const uint8x16_t p1_lo = vqtbl1q_u8(par_lut, vandq_u8(lane_word_1, m0f));
            const uint8x16_t p1_hi = vqtbl1q_u8(par_lut, vshrq_n_u8(lane_word_1, 4));
            const uint8x16_t p = veorq_u8(veor3q_u8(p0_lo, p0_hi, p1_lo), p1_hi);
            dst[31] |= static_cast<uint8_t>(vaddvq_u8(p) & 1u);
        }
    }
}

static void chase_pyndiah_half_iter_neon_sha3(
    uint32_t n_dim, uint32_t chase_bits, int16_t alpha_q3, int16_t beta_q5,
    const int16_t *w_ch, const int16_t *w_ext_in, int16_t *w_ext_out,
    uint8_t *out_hard_bits, TpcRowScratch *sc) noexcept {
    neon_detail::chase_pyndiah_half_iter_neon_shared(
        n_dim, chase_bits, alpha_q3, beta_q5, w_ch, w_ext_in, w_ext_out, out_hard_bits, sc);
}

} // namespace

extern const TpcKernelTable kTpcTableNeonSha3 = {
    &encode_rows_neon_sha3,
    &neon_detail::transpose_bits_neon_shared,
    &neon_detail::transpose_i16_neon_shared,
    &chase_pyndiah_half_iter_neon_sha3,
};

} // namespace bobcat::tpc
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif

#endif
namespace bobcat { using bobcat_tu_anchor_tpc_kernels_neon_sha3 = int; }
