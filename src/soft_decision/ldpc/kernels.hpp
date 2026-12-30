/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA SIMD Kernel Table for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_LDPC_KERNELS_HPP
#define BOBCAT_LDPC_KERNELS_HPP

#include <stddef.h>
#include <stdint.h>
#include "../core/simd_defaults.hpp"

namespace bobcat::ldpc {

struct OsdFeedArgs {
    const uint64_t *np_base;
    const uint64_t *g_np_wm;
    const int32_t  *piv_delta;
    const uint8_t  *lut_lo;
    const uint8_t  *lut_mid;
    const uint8_t  *lut_top;
    uint64_t       *batch_words;
    uint32_t       *batch_piv_dis;
    uint32_t       *batch_meta;
    uint32_t       *batch_out_dis;
    uint8_t        *xpose_scratch;
    int32_t         cost_base;
    uint32_t        meta_base;
    uint32_t        j_len;
    uint32_t        num_np_words;
    uint32_t        worst_u32;
};

struct LdpcKernelTable {
    void (*init_var_totals_q8)(
        const int16_t *llrs_q8,
        uint32_t n_wire,
        uint32_t s_sent,
        uint32_t k_parent,
        uint32_t n_parent,
        int16_t *var_tot,
        uint64_t *chan_hard_words,
        uint16_t *chan_abs_q8) noexcept;

    void (*bp_layered_sweep)(
        uint32_t m_rows,
        const uint32_t *row_offsets,
        const uint16_t *check_cols,
        uint32_t scale_num,
        int16_t *var_tot,
        int8_t *edge_msg,
        int16_t *row_scratch) noexcept;

    uint32_t (*slice_and_check_syndrome)(
        uint32_t n_parent,
        uint32_t s_sent,
        uint32_t k_parent,
        uint32_t m_rows,
        const uint32_t *row_offsets,
        const uint16_t *check_cols,
        const int16_t *var_tot,
        uint8_t *hard_bits,
        uint64_t *cw_words) noexcept;

    uint32_t (*gauss_jordan_rref_256)(
        uint32_t k_rows,
        uint32_t n_cols,
        const uint16_t *col_order,
        uint64_t *rows_4w,
        uint16_t *piv_cols_out,
        uint16_t *nonpiv_cols_out) noexcept;

    void (*tep_score_batch16)(
        const uint64_t *batch_words,
        uint32_t num_words,
        const uint8_t *lut_lo,
        const uint8_t *lut_mid,
        const uint8_t *lut_top,
        const uint32_t *batch_piv_dis,
        uint8_t *xpose_scratch,
        uint32_t *out_dis_q8) noexcept;

    void (*osd_prep_gnp_luts)(
        const uint64_t *rows_4w,
        uint32_t k_eff,
        const uint16_t *nonpiv_cols,
        uint32_t m_np,
        const uint16_t *chan_abs_q8,
        uint64_t *g_np_wm,
        uint8_t *lut_lo,
        uint8_t *lut_mid,
        uint8_t *lut_top) noexcept;

    uint32_t (*osd_feed_prefix)(
        const OsdFeedArgs *args,
        uint32_t *io_i,
        uint32_t *io_slot) noexcept;

    void (*pack_le64_to_msb)(
        const uint64_t *src_le64,
        uint32_t bit_count,
        uint8_t *dst_msb) noexcept;
};

extern const LdpcKernelTable kLdpcTableScalar;
extern const LdpcKernelTable kLdpcTableSsse3;
extern const LdpcKernelTable kLdpcTableAvx2;
extern const LdpcKernelTable kLdpcTableAvx2Gfni;
extern const LdpcKernelTable kLdpcTableAvx512;
extern const LdpcKernelTable kLdpcTableAvx512Gfni;
extern const LdpcKernelTable kLdpcTableNeonV80;
extern const LdpcKernelTable kLdpcTableNeonPmull;
extern const LdpcKernelTable kLdpcTableNeonDotprod;
extern const LdpcKernelTable kLdpcTableNeonSha3;
extern const LdpcKernelTable kLdpcTableWasmSimd128;

const LdpcKernelTable *resolve_ldpc_kernel_table(uint32_t active_isa) noexcept;

} // namespace bobcat::ldpc

#endif // BOBCAT_LDPC_KERNELS_HPP
