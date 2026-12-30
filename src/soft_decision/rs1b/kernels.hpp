/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Modular 7-ISA RS1B & QR-Header kernel dispatch table
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_RS1B_KERNELS_HPP
#define BOBCAT_RS1B_KERNELS_HPP

#include "../core/simd_defaults.hpp"
#include "rs1b/field.hpp"
#include "rs1b/cantor11b.hpp"
#include "rs1b/tower16_11b.hpp"

namespace bobcat::rs1b {

// Caller-workspace scratch for single-codeword B=1 hard encode/decode (<= 5 KiB, 64B aligned)
struct alignas(64) Rs1bSingleScratch {
    alignas(64) uint8_t rx_aes[256];
    alignas(64) uint8_t corr_aes[256];
    alignas(64) uint8_t regen_par_aes[256];
    alignas(64) uint8_t syn[256];
    alignas(64) uint8_t check_syn[256];
    alignas(64) uint8_t s_gamma[256];
    alignas(64) uint8_t gamma[256];
    alignas(64) uint8_t v_ribm[64];
    alignas(64) uint8_t c_loc[256];
    alignas(64) uint8_t b_loc[256];
    alignas(64) uint8_t omega[256];
    alignas(64) uint8_t lambda[256];
    alignas(64) uint8_t lam_ev[128];
    alignas(64) uint8_t lam_od[128];
    alignas(64) uint8_t ev_chunk[256];
    alignas(64) uint8_t od_chunk[256];
    alignas(64) uint8_t om_chunk[256];
    alignas(64) uint8_t delta_chunk[256];
    uint16_t erased_pos[256];
};

// Caller-workspace scratch for 64-lane lockstep transposed batch & RS_GMD_CHASE (<= 166 KiB, 64B aligned)
struct alignas(64) Rs1bBatch64Scratch {
    alignas(64) uint8_t rx_T[256][64];
    alignas(64) uint8_t er_T[256][64];
    alignas(64) uint8_t syn_T[256][64];
    alignas(64) uint8_t sgam_T[256][64];
    alignas(64) uint8_t gam_T[256][64];
    alignas(64) uint8_t v_om_T[256][64];
    alignas(64) uint8_t w_om_T[256][64];
    alignas(64) uint8_t v_loc_T[130][64];
    alignas(64) uint8_t w_loc_T[130][64];
    alignas(64) uint8_t lam_T[256][64];
    alignas(64) uint8_t par_T[256][64];

    alignas(64) uint8_t active_mask[64];
    alignas(64) uint8_t e_cnt[64];
    alignas(64) uint8_t l_deg[64];
    alignas(64) uint8_t b_val[64];
    alignas(64) uint8_t roots_cnt[64];
    alignas(64) uint8_t er_roots_cnt[64];
    alignas(64) uint8_t chg_out_cnt[64];
    alignas(64) uint8_t tot_chg_cnt[64];
    alignas(64) uint8_t lane_ok[64];
};

struct Rs1bKernelTable {
    void (*map_basis)(
        const Gf8Tables &gf,
        const uint8_t *src,
        uint8_t *dst,
        size_t len,
        uint32_t rep_id,
        bool to_aes) noexcept;

    void (*transpose_rows_to_b64)(
        const uint8_t *src,
        size_t tile,
        uint32_t cols,
        uint8_t dst_T[256][64]) noexcept;

    void (*transpose_b64_to_rows)(
        const uint8_t src_T[256][64],
        size_t tile,
        uint32_t cols,
        uint8_t *dst) noexcept;

    void (*encode_1cw_aes)(
        const Gf8Tables &gf,
        const Rs1bPlan &plan,
        const uint8_t *msg_aes,
        uint8_t *parity_aes) noexcept;

    void (*syndromes_1cw_aes)(
        const Gf8Tables &gf,
        const Rs1bPlan &plan,
        const uint8_t *word_aes,
        uint8_t *out_syn_aes) noexcept;

    bool (*decode_1cw_aes)(
        const Gf8Tables &gf,
        const Rs1bPlan &plan,
        const uint8_t *rx_aes,
        const uint8_t *erase_mask00ff,
        uint8_t *corr_aes,
        Rs1bSingleScratch *scratch,
        uint32_t *out_erasure_count,
        uint32_t *out_changed_outside_e,
        uint32_t *out_total_changed) noexcept;

    void (*encode_batch64_aes)(
        const Gf8Tables &gf,
        const Rs1bPlan &plan,
        size_t lanes,
        Rs1bBatch64Scratch *scratch) noexcept;

    bool (*decode_batch64_aes)(
        const Gf8Tables &gf,
        const Rs1bPlan &plan,
        size_t lanes,
        bool has_erasures,
        Rs1bBatch64Scratch *scratch) noexcept;

    void (*decode_gmd64_from_sgamma_aes)(
        const Gf8Tables &gf,
        const Rs1bPlan &plan,
        uint32_t e_max,
        Rs1bBatch64Scratch *scratch) noexcept;
};

extern const Rs1bKernelTable kRs1bKernelsScalar;
extern const Rs1bKernelTable kRs1bKernelsSsse3;
extern const Rs1bKernelTable kRs1bKernelsAvx2;
extern const Rs1bKernelTable kRs1bKernelsAvx2Gfni;
extern const Rs1bKernelTable kRs1bKernelsAvx512;
extern const Rs1bKernelTable kRs1bKernelsAvx512Gfni;
extern const Rs1bKernelTable kRs1bKernelsNeonV80;
extern const Rs1bKernelTable kRs1bKernelsNeonPmull;
extern const Rs1bKernelTable kRs1bKernelsNeonSha3;
extern const Rs1bKernelTable kRs1bKernelsWasmSimd128;

const Rs1bKernelTable *select_rs1b_kernels(uint32_t active_isa) noexcept;

} // namespace bobcat::rs1b

#endif // BOBCAT_RS1B_KERNELS_HPP
