/*
 * Bobcat (BOBCAT_1.0) — Freestanding Dual-Basis CCSDS RS(255, 223) Encoder & BDD
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Self-reciprocal CCSDS RS(255, 223) SIMD delegation via rs1b per-ISA kernels:
 * Correspondence with Jeff Reid <jeffareid@jeffareid.net>
 */

#include "viterbi/internal.hpp"
#include "rs1b/kernels.hpp"

namespace bobcat::viterbi {

namespace {

static inline const rs1b::Rs1bKernelTable &resolve_ccsds_rs_kernels(uint32_t active_isa) noexcept {
    const rs1b::Rs1bKernelTable *kt = rs1b::select_rs1b_kernels(active_isa);
    return (kt != nullptr) ? *kt : rs1b::kRs1bKernelsScalar;
}

} // namespace

void ccsds_rs255_223_encode_dual(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *msg_dual_223,
    uint8_t *cw_dual_255) noexcept {
    const rs1b::Rs1bKernelTable &rs_kt = resolve_ccsds_rs_kernels(active_isa);
    const rs1b::Gf8Tables &gf = rs1b::gf8_tables();
    const rs1b::Rs1bPlan &plan = rs1b::ccsds_poly_255_223_plan();

    alignas(64) uint8_t msg_conv[256];
    alignas(64) uint8_t msg_aes[256];
    alignas(64) uint8_t par_aes[64];
    alignas(64) uint8_t par_conv[64];

    vtbl.ccsds_dual_xform(msg_dual_223, 223u, 0u, msg_conv);
    rs_kt.map_basis(gf, msg_conv, msg_aes, 223u, rs1b::kRep187Poly, /*to_aes=*/true);
    rs_kt.encode_1cw_aes(gf, plan, msg_aes, par_aes);
    rs_kt.map_basis(gf, par_aes, par_conv, 32u, rs1b::kRep187Poly, /*to_aes=*/false);

    __builtin_memcpy(cw_dual_255, msg_dual_223, 223u);
    vtbl.ccsds_dual_xform(par_conv, 32u, 1u, cw_dual_255 + 223u);
}

bool ccsds_rs255_223_decode_dual(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *rx_dual_255,
    const uint8_t *eras_positions,
    uint32_t eras_count,
    uint8_t *out_cw_dual_255,
    uint32_t *out_residual_byte_rank) noexcept {
    if (eras_count > 32u) {
        return false;
    }

    alignas(64) uint8_t erase_mask[256];
    if (eras_count > 0u) {
        __builtin_memset(erase_mask, 0, 256u);
        for (uint32_t i = 0u; i < eras_count; ++i) {
            const uint8_t pos = eras_positions[i];
            if (pos >= 255u || erase_mask[pos] != 0u) {
                return false;
            }
            erase_mask[pos] = 0xFFu;
        }
    }

    const rs1b::Rs1bKernelTable &rs_kt = resolve_ccsds_rs_kernels(active_isa);
    const rs1b::Gf8Tables &gf = rs1b::gf8_tables();
    const rs1b::Rs1bPlan &plan = rs1b::ccsds_poly_255_223_plan();

    alignas(64) uint8_t y_conv[256];
    vtbl.ccsds_dual_xform(rx_dual_255, 255u, 0u, y_conv);

    rs1b::Rs1bSingleScratch sc;
    rs_kt.map_basis(gf, y_conv, sc.rx_aes, 255u, rs1b::kRep187Poly, /*to_aes=*/true);

    uint32_t e_cnt = 0u;
    uint32_t chg_out = 0u;
    uint32_t tot_chg = 0u;
    const uint8_t *er_ptr = (eras_count > 0u) ? erase_mask : nullptr;
    if (!rs_kt.decode_1cw_aes(
            gf, plan, sc.rx_aes, er_ptr, sc.corr_aes, &sc, &e_cnt, &chg_out, &tot_chg)) {
        return false;
    }

    if (tot_chg == 0u) {
        __builtin_memcpy(out_cw_dual_255, rx_dual_255, 255u);
    } else {
        rs_kt.map_basis(gf, sc.corr_aes, y_conv, 255u, rs1b::kRep187Poly, /*to_aes=*/false);
        vtbl.ccsds_dual_xform(y_conv, 255u, 1u, out_cw_dual_255);
    }
    *out_residual_byte_rank = 32u - (2u * chg_out + eras_count);
    return true;
}

} // namespace bobcat::viterbi
