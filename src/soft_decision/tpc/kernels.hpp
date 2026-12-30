/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA KernelTable for Rectangular Extended-BCH Turbo Product Codes (TPC)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_TPC_KERNELS_HPP
#define BOBCAT_TPC_KERNELS_HPP

#include <stddef.h>
#include <stdint.h>

namespace bobcat::tpc {

struct alignas(64) TpcRowScratch {
    int16_t l_in[256];
    int16_t abs_l[256];
    alignas(64) int16_t min4_stage[256];
    int16_t best_in_f[256];
    uint8_t hard_row[32];
    uint8_t s1_arr[16];
    uint8_t s3_arr[16];
    uint8_t par_arr[16];
    uint8_t c_arr[16];
    uint8_t zt_arr[16];
    int16_t m_arr[16];
    uint8_t valid_arr[16];
    uint8_t flen_arr[16];
    uint8_t fidx_arr[16][6];
};

struct TpcKernelTable {
    void (*encode_rows)(
        uint32_t n_dim,
        const uint8_t *in_rows,
        uint32_t num_rows,
        uint8_t *out_rows) noexcept;

    void (*transpose_bits)(
        uint32_t n_dim,
        const uint8_t *src,
        uint8_t *dst) noexcept;

    void (*transpose_i16)(
        uint32_t n_dim,
        const int16_t *src,
        int16_t *dst) noexcept;

    void (*chase_pyndiah_half_iter)(
        uint32_t n_dim,
        uint32_t chase_bits,
        int16_t alpha_q3,
        int16_t beta_q5,
        const int16_t *w_ch,
        const int16_t *w_ext_in,
        int16_t *w_ext_out,
        uint8_t *out_hard_bits,
        TpcRowScratch *sc) noexcept;
};

extern const TpcKernelTable kTpcTableScalar;
extern const TpcKernelTable kTpcTableSsse3;
extern const TpcKernelTable kTpcTableAvx2;
extern const TpcKernelTable kTpcTableAvx2Gfni;
extern const TpcKernelTable kTpcTableAvx512;
extern const TpcKernelTable kTpcTableAvx512Gfni;
extern const TpcKernelTable kTpcTableNeonV80;
extern const TpcKernelTable kTpcTableNeonPmull;
extern const TpcKernelTable kTpcTableNeonSha3;
extern const TpcKernelTable kTpcTableWasmSimd128;

const TpcKernelTable *resolve_tpc_kernels(uint32_t active_isa) noexcept;

// BC-ALG-R4-02: Per-ISA 6-threshold excess sum S_m = sum_i [delta_i + m_q8]_+ for Eq. 16 Stage-1 certificate
void tpc_rank_excess6_scalar(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept;
void tpc_rank_excess6_ssse3(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept;
void tpc_rank_excess6_avx2(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept;
void tpc_rank_excess6_avx512(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept;
void tpc_rank_excess6_neon_v80(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept;
void tpc_rank_excess6_wasm(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept;

void dispatch_tpc_rank_excess6(
    uint32_t active_isa,
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept;

} // namespace bobcat::tpc

#endif // BOBCAT_TPC_KERNELS_HPP
