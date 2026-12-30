/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Read-only .rodata graph & profile tables for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "ldpc/internal.hpp"

namespace bobcat::ldpc {

namespace {

#include "ldpc/graphs_data.inc"

static constexpr LdpcProfileSpec kProfileSpecs[23] = {
    {  0u,  0u,    0u,    0u,    0u,    0u,   0u, 0u, 0u, kOuterNone,        0u, 0u },
    {  1u,  1u,  174u,   91u,   77u,   91u,   0u, 3u, 0u, kOuterCrc14Ft8,   14u, 1u }, // FT8
    {  2u,  2u,  128u,   80u,   72u,   80u,   0u, 3u, 0u, kOuterHash8Msk80,  0u, 1u }, // MSK80
    {  3u,  3u,  128u,   90u,   77u,   90u,   0u, 3u, 0u, kOuterCrc13Msk90, 13u, 1u }, // MSK90
    {  4u,  4u,  240u,  101u,   77u,  101u,   0u, 3u, 0u, kOuterCrc24Fst,   24u, 1u }, // FST101
    {  5u,  5u,  240u,   74u,   50u,   74u,   0u, 3u, 0u, kOuterCrc24Fst,   24u, 1u }, // FST74
    {  6u,  6u,  128u,   64u,   64u,   64u,   0u, 3u, 1u, kOuterNone,        0u, 0u }, // TC128
    {  7u,  7u,  256u,  128u,  128u,  128u,   0u, 2u, 0u, kOuterNone,        0u, 0u }, // TC256
    {  8u,  8u,  512u,  256u,  256u,  256u,   0u, 0u, 0u, kOuterNone,        0u, 0u }, // TC512
    {  9u,  9u,  112u,   56u,   56u,   56u,   0u, 2u, 0u, kOuterNone,        0u, 0u }, // HRA56
    { 10u, 10u,  224u,  112u,  112u,  112u,   0u, 2u, 0u, kOuterNone,        0u, 0u }, // HRA112
    { 11u, 11u,  256u,  128u,  128u,  128u,   0u, 2u, 0u, kOuterNone,        0u, 0u }, // C2_128_256
    { 12u, 12u,  512u,  256u,  256u,  256u,   0u, 0u, 0u, kOuterNone,        0u, 0u }, // C2_256_512
    { 13u, 13u,  504u,  396u,  396u,  396u,   0u, 0u, 0u, kOuterNone,        0u, 0u }, // HRAB396
    { 14u, 14u, 2580u, 2064u, 2064u, 2064u,   0u, 0u, 0u, kOuterNone,        0u, 0u }, // H2064_516
    { 15u, 15u, 2048u, 1024u, 1024u, 1024u,   0u, 0u, 0u, kOuterNone,        0u, 0u }, // C2_1024_2048
    { 16u, 16u, 8192u, 4096u, 4096u, 4096u,   0u, 0u, 0u, kOuterNone,        0u, 0u }, // C2_4096_8192
    { 17u, 11u,  256u,  128u,  112u,  128u,   0u, 2u, 0u, kOuterCrc16Datac, 16u, 1u }, // DATAC0
    { 18u, 16u, 8192u, 4096u, 4080u, 4096u,   0u, 0u, 0u, kOuterCrc16Datac, 16u, 1u }, // DATAC1
    { 19u, 15u, 2048u, 1024u, 1008u, 1024u,   0u, 0u, 0u, kOuterCrc16Datac, 16u, 1u }, // DATAC3
    { 20u, 15u, 1472u, 1024u,  432u,  448u, 576u, 0u, 0u, kOuterCrc16Datac, 16u, 1u }, // DATAC4
    { 21u, 12u,  384u,  256u,  112u,  128u, 128u, 0u, 0u, kOuterCrc16Datac, 16u, 1u }, // DATAC13
    { 22u, 13u,  420u,  396u,  312u,  312u,  84u, 0u, 0u, kOuterNone,        0u, 0u }, // C2_2020
};

} // namespace

const LdpcProfileSpec *get_profile_spec(uint32_t graph_id) noexcept {
    if (graph_id < 1u || graph_id > 22u) {
        return nullptr;
    }
    return &kProfileSpecs[graph_id];
}


constexpr bool verify_all_ldpc_row_degrees() noexcept {
    for (uint32_t g = 1u; g <= 16u; ++g) {
        const ParentGraphDesc &d = kParentGraphs[g];
        if (d.max_row_deg < 2u || d.max_row_deg > 16u) {
            return false;
        }
        for (uint32_t r = 0u; r < d.m; ++r) {
            const uint32_t e0 = kLdpcRowOffsets[d.row_off_start + r];
            const uint32_t e1 = kLdpcRowOffsets[d.row_off_start + r + 1u];
            if (e1 <= e0 || (e1 - e0) < 2u || (e1 - e0) > 16u || (e1 - e0) > d.max_row_deg) {
                return false;
            }
        }
    }
    return true;
}
static_assert(verify_all_ldpc_row_degrees(), "All LDPC check rows must satisfy 2 <= deg <= 16");

bool get_parent_graph(uint32_t parent_id, ParentGraphInfo *out_info) noexcept {
    if (parent_id < 1u || parent_id > 16u || out_info == nullptr) {
        return false;
    }
    const ParentGraphDesc &d = kParentGraphs[parent_id];
    out_info->n = d.n;
    out_info->k = d.k;
    out_info->m = d.m;
    out_info->max_row_deg = d.max_row_deg;
    out_info->num_edges = d.num_edges;
    out_info->row_offsets = kLdpcRowOffsets + d.row_off_start;
    out_info->check_cols = kLdpcCheckCols + d.edge_start;
    out_info->dense_gen_rows = (d.dense_gen_off == 0xFFFFFFFFu)
        ? nullptr
        : (kLdpcDenseGenWords + d.dense_gen_off);
    out_info->scale_num = d.scale_num;
    return true;
}

const uint8_t *get_msk80_colorder() noexcept {
    return kMsk80ColOrder;
}

namespace {

template <uint32_t ParentId, uint32_t KRows>
struct RaOsdGen4w {
    alignas(64) uint64_t rows[KRows * 4u];
};

template <uint32_t ParentId, uint32_t KRows>
static consteval RaOsdGen4w<ParentId, KRows> build_ra_osd_gen_4w() noexcept {
    RaOsdGen4w<ParentId, KRows> out{};
    const ParentGraphDesc &d = kParentGraphs[ParentId];
    for (uint32_t u = 0u; u < KRows; ++u) {
        out.rows[4u * u + (u >> 6u)] |= (uint64_t{1} << (u & 63u));
    }
    uint64_t acc0 = 0ULL;
    uint64_t acc1 = 0ULL;
    for (uint32_t t = 0u; t < d.m; ++t) {
        const uint32_t e0 = kLdpcRowOffsets[d.row_off_start + t];
        const uint32_t e1 = kLdpcRowOffsets[d.row_off_start + t + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t col = kLdpcCheckCols[d.edge_start + e];
            if (col < KRows) {
                if (col < 64u) acc0 ^= (uint64_t{1} << col);
                else           acc1 ^= (uint64_t{1} << (col - 64u));
            }
        }
        const uint32_t pcol = KRows + t;
        const uint32_t pw = pcol >> 6u;
        const uint64_t pbit = (uint64_t{1} << (pcol & 63u));
        for (uint32_t u = 0u; u < KRows; ++u) {
            const uint64_t bit = (u < 64u) ? ((acc0 >> u) & 1ULL) : ((acc1 >> (u - 64u)) & 1ULL);
            if (bit != 0ULL) {
                out.rows[4u * u + pw] |= pbit;
            }
        }
    }
    return out;
}

static constexpr auto kRaOsdGen9  = build_ra_osd_gen_4w<9u, 56u>();
static constexpr auto kRaOsdGen10 = build_ra_osd_gen_4w<10u, 112u>();
static constexpr auto kRaOsdGen11 = build_ra_osd_gen_4w<11u, 128u>();

} // namespace

const uint64_t *get_ra_osd_gen_rows_4w(uint32_t parent_id) noexcept {
    if (parent_id == 9u)  return kRaOsdGen9.rows;
    if (parent_id == 10u) return kRaOsdGen10.rows;
    if (parent_id == 11u) return kRaOsdGen11.rows;
    return nullptr;
}

const uint64_t *get_ft8_folded_gen_rows() noexcept {
    return kFt8FoldedGenWords;
}

} // namespace bobcat::ldpc
