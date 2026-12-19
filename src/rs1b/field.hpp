/*
 * Bobcat (BOBCAT_1.0) — Canonical AES(0x11B) GF(2^8) & 4-representation isomorphisms
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_RS1B_FIELD_HPP
#define BOBCAT_RS1B_FIELD_HPP

#include "bobcat/bobcat.h"

namespace bobcat::rs1b {

enum RepId : uint32_t {
    kRep11DPoly   = 0u,
    kRep12DPoly   = 1u,
    kRep187Poly   = 2u,
    kRep187Dual   = 3u,
    kRepCount     = 4u
};

struct alignas(64) Gf8Tables {
    uint8_t exp_tbl[512];
    uint8_t log_tbl[256];
    uint8_t inv_tbl[256];

    alignas(64) uint8_t mul_lo16[256][16];
    alignas(64) uint8_t mul_hi16[256][16];

    uint64_t affine_to_aes_u64[kRepCount];
    uint64_t affine_from_aes_u64[kRepCount];
    uint64_t affine_ident_u64;

    alignas(64) uint8_t to_aes_lut[kRepCount][256];
    alignas(64) uint8_t from_aes_lut[kRepCount][256];
    alignas(64) uint8_t to_aes_lo16[kRepCount][16];
    alignas(64) uint8_t to_aes_hi16[kRepCount][16];
    alignas(64) uint8_t from_aes_lo16[kRepCount][16];
    alignas(64) uint8_t from_aes_hi16[kRepCount][16];

    uint8_t alpha_aes[kRepCount];
};

const Gf8Tables &gf8_tables() noexcept;

static inline constexpr uint8_t aes_mul_scalar(const Gf8Tables &t, uint8_t a, uint8_t b) noexcept {
    if (a == 0u || b == 0u) {
        return 0u;
    }
    const uint32_t s = static_cast<uint32_t>(t.log_tbl[a]) + static_cast<uint32_t>(t.log_tbl[b]);
    return t.exp_tbl[s];
}

static inline constexpr uint8_t aes_div_scalar(const Gf8Tables &t, uint8_t a, uint8_t b) noexcept {
    if (a == 0u || b == 0u) {
        return 0u;
    }
    const uint32_t s =
        static_cast<uint32_t>(t.log_tbl[a]) + 255u - static_cast<uint32_t>(t.log_tbl[b]);
    return t.exp_tbl[s];
}

struct alignas(64) Rs1bPlan {
    uint32_t rep_id;
    uint32_t n;
    uint32_t k;
    uint32_t r;
    uint32_t fcr;
    uint32_t prim;
    uint32_t soft_mode;
    // Nonzero iff monic palindromic generator: g_0 = 1 and g_i = g_{r-i}
    // Correspondence with Jeff Reid <jeffareid@jeffareid.net>
    uint32_t is_self_reciprocal;

    alignas(64) uint8_t gen_aes[256];
    alignas(64) uint8_t gen_step4_aes[4][256];
    alignas(64) uint8_t roots1_aes[256];
    alignas(64) uint8_t roots2_aes[256];
    alignas(64) uint8_t roots3_aes[256];
    alignas(64) uint8_t roots4_aes[256];

    alignas(64) uint8_t xj_aes[256];
    alignas(64) uint8_t xj_inv_aes[256];
    alignas(64) uint8_t xj_inv2_aes[256];
    alignas(64) uint8_t forney_pref_aes[256];
};

bobcat_status_t validate_rs1b_params(
    const bobcat_rs1b_params_t *p,
    bool require_soft_mode,
    uint32_t *out_rep_id) noexcept;

// Returns a pointer to a precomputed immutable .rodata Rs1bPlan if standard,
// else populates `scratch_plan` in < 100 ns without integer division and returns `scratch_plan`.
const Rs1bPlan *resolve_rs1b_plan(
    const bobcat_rs1b_params_t &p,
    uint32_t rep_id,
    Rs1bPlan *scratch_plan) noexcept;

void init_rs1b_plan(
    const bobcat_rs1b_params_t &p,
    uint32_t rep_id,
    Rs1bPlan *out_plan) noexcept;

struct alignas(64) Cimbar155ParityTable {
    uint64_t cols[1000][4];
};

const Cimbar155ParityTable &cimbar155_parity_table() noexcept;
const Rs1bPlan &ccsds_poly_255_223_plan() noexcept;

} // namespace bobcat::rs1b

#endif // BOBCAT_RS1B_FIELD_HPP
