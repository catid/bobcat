/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — ARM64 KernelTable TU (neon_pmull) for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)

#define BOBCAT_TPC_NEON_DETAIL_NS neon_pmull_detail
#include "tpc/neon_common.hpp"
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("aes"))), apply_to=function)
#endif

namespace bobcat::tpc {
namespace {

static void encode_rows_neon_pmull(
    uint32_t n_dim, const uint8_t *in_rows, uint32_t num_rows, uint8_t *out_rows) noexcept {
    neon_detail::encode_rows_neon_base(n_dim, in_rows, num_rows, out_rows);
}

static void chase_pyndiah_half_iter_neon_pmull(
    uint32_t n_dim, uint32_t chase_bits, int16_t alpha_q3, int16_t beta_q5,
    const int16_t *w_ch, const int16_t *w_ext_in, int16_t *w_ext_out,
    uint8_t *out_hard_bits, TpcRowScratch *sc) noexcept {
    neon_detail::chase_pyndiah_half_iter_neon_shared(
        n_dim, chase_bits, alpha_q3, beta_q5, w_ch, w_ext_in, w_ext_out, out_hard_bits, sc);
}

} // namespace

extern const TpcKernelTable kTpcTableNeonPmull = {
    &encode_rows_neon_pmull,
    &neon_detail::transpose_bits_neon_shared,
    &neon_detail::transpose_i16_neon_shared,
    &chase_pyndiah_half_iter_neon_pmull,
};

} // namespace bobcat::tpc
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif

#endif
namespace bobcat { using bobcat_tu_anchor_tpc_kernels_neon_pmull = int; }
