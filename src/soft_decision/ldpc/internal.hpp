/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Internal declarations for M3-A LDPC_HF (22 profiles, 16 parent graphs)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_LDPC_INTERNAL_HPP
#define BOBCAT_LDPC_INTERNAL_HPP

#include "core/checked.hpp"
#include "bobcat/soft_decision.h"
#include <stddef.h>
#include <stdint.h>

namespace bobcat::ldpc {

static constexpr size_t kLdpcWorkspaceBytes = 524288u;

enum LdpcOuterKind : uint8_t {
    kOuterNone        = 0u,
    kOuterCrc14Ft8    = 1u, // 77 bits + 5 zeros, poly 0x2757, seed 0, final 0
    kOuterHash8Msk80  = 2u, // 72 bits (9 bytes), Bob Jenkins lookup3 nhash(..., 9, 146)
    kOuterCrc13Msk90  = 3u, // 77 bits + 6 zeros, poly 0x15d7, seed 0, final 0
    kOuterCrc24Fst    = 4u, // u bits (77 or 50), poly 0x00065b, seed 0, final 0
    kOuterCrc16Datac  = 5u  // u bits (byte-multiple), poly 0x1021, seed 0xffff, final 0, big-endian
};

struct ParentGraphInfo {
    uint16_t n;
    uint16_t k;
    uint16_t m;
    uint16_t max_row_deg;
    uint32_t num_edges;
    const uint32_t *row_offsets;    // length m + 1, offsets into check_cols
    const uint16_t *check_cols;     // full check_cols table base
    const uint64_t *dense_gen_rows; // nullptr for running-XOR RA graphs (IDs 9..16), else k * ((n+63)/64)
    uint8_t scale_num;              // 7 for 7/8, 6 for 3/4
};

struct LdpcProfileSpec {
    uint8_t graph_id;       // 1..22
    uint8_t parent_id;      // 1..16
    uint16_t n_wire;        // transmitted wire bits
    uint16_t k_parent;      // parent k
    uint16_t u_bits;        // user payload bits
    uint16_t s_sent;        // transmitted systematic bits (k_parent - fixed_ones)
    uint16_t fixed_ones;    // shortened known-1 systematic bits [s_sent .. k_parent-1]
    uint8_t max_order;      // 0, 2, or 3
    uint8_t full_order3;    // 1 for TC128 (full C(64,3)), 0 for pruned C(32,3)
    uint8_t outer_kind;     // LdpcOuterKind
    uint8_t residual_rank;  // unfolded linear check bits (0 for raw, MSK80 hash, or when fold_crc==1)
    uint8_t require_sync;   // 1 for IDs 1..5 and IDs 17..21
};

const LdpcProfileSpec *get_profile_spec(uint32_t graph_id) noexcept;
bool get_parent_graph(uint32_t parent_id, ParentGraphInfo *out_info) noexcept;
const uint8_t *get_msk80_colorder() noexcept;
const uint64_t *get_ft8_folded_gen_rows() noexcept; // 77 * 3 uint64_t limbs
const uint64_t *get_ra_osd_gen_rows_4w(uint32_t parent_id) noexcept;

// Bit manipulation helpers (MSB-first external bytes <-> bit index 0..len-1)
static inline uint32_t get_bit_msb(const uint8_t *buf, uint32_t bit_idx) noexcept {
    return (static_cast<uint32_t>(buf[bit_idx >> 3u]) >> (7u - (bit_idx & 7u))) & 1u;
}

static inline void set_bit_msb(uint8_t *buf, uint32_t bit_idx, uint32_t val) noexcept {
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - (bit_idx & 7u)));
    if ((val & 1u) != 0u) {
        buf[bit_idx >> 3u] = static_cast<uint8_t>(buf[bit_idx >> 3u] | mask);
    } else {
        buf[bit_idx >> 3u] = static_cast<uint8_t>(buf[bit_idx >> 3u] & static_cast<uint8_t>(~mask));
    }
}

static inline uint32_t get_bit_le64(const uint64_t *words, uint32_t bit_idx) noexcept {
    return static_cast<uint32_t>((words[bit_idx >> 6u] >> (bit_idx & 63u)) & 1ULL);
}

static inline void set_bit_le64(uint64_t *words, uint32_t bit_idx, uint32_t val) noexcept {
    const uint64_t mask = uint64_t{1} << (bit_idx & 63u);
    if ((val & 1u) != 0u) {
        words[bit_idx >> 6u] |= mask;
    } else {
        words[bit_idx >> 6u] &= ~mask;
    }
}

// Outer CRC / MSK80 hash / FT8 Type-1 grammar routines (src/ldpc/crc.cpp)
uint16_t compute_crc14_ft8_msb(const uint8_t *msg77_msb) noexcept;
uint16_t compute_crc13_msk90_msb(const uint8_t *msg77_msb) noexcept;
uint32_t compute_crc24_fst_msb(const uint8_t *msg_msb, uint32_t u_bits) noexcept;
uint16_t compute_crc16_datac_bytes(const uint8_t *msg_bytes, size_t num_bytes) noexcept;
uint8_t  compute_hash8_msk80_bytes(const uint8_t *msg9_bytes) noexcept;
bool     check_ft8_type1_syntax_msb(const uint8_t *msg77_msb) noexcept;

// Builds the s_sent-bit systematic buffer (MSB-first packed bytes) from u_bits user data bytes.
void build_systematic_with_outer_msb(
    const LdpcProfileSpec &spec,
    const uint8_t *user_msb,
    uint8_t *out_sys_msb) noexcept;

// Extracts systematic bits from a parent codeword `cw_words` (n_parent bits in LE uint64_t limbs),
// verifies outer CRC / MSK80 hash / FT8 Type-1 grammar (when fold_crc != 0), and writes b(u_bits)
// clean zero-padded user bytes to `out_user_msb` on success.
bool extract_and_verify_outer(
    const LdpcProfileSpec &spec,
    bool fold_crc,
    const uint64_t *cw_words,
    uint8_t *out_user_msb) noexcept;

// Computes linear outer-CRC syndrome (bits 0..W-1) of a 256-bit LE64 codeword `cw_words[0..3]`
// for homogeneous linear CRC profiles (IDs 1, 3, 4, 5, 17). For affine seeded CRC-16 (ID 17),
// `is_homogeneous_row == true` omits the 0xFFFF seed offset so S(c0 ^ g_r) == S(c0) ^ S_hom(g_r).
uint32_t compute_linear_crc_syndrome_le64(
    const LdpcProfileSpec &spec,
    const uint64_t *cw_words,
    bool is_homogeneous_row) noexcept;

bobcat_status_t ldpc_hf_workspace_bytes_entry(
    const bobcat_ldpc_hf_params_t *p, size_t *bytes) noexcept;

bobcat_status_t ldpc_hf_encode_entry(
    const bobcat_context_t *ctx, const bobcat_ldpc_hf_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword) noexcept;

// Production W=5 / W=6 deep multi-basis metadata packing & visited-union deduplication (R2-P2-01)
[[maybe_unused]] static inline constexpr uint64_t pack_deep_w5_meta(
    uint32_t r5, uint32_t q, uint32_t l, uint32_t j, uint32_t i) noexcept {
    return 0x80000000ULL |
        (static_cast<uint64_t>(r5 & 0x3Fu) << 24u) |
        (static_cast<uint64_t>(q  & 0x3Fu) << 18u) |
        (static_cast<uint64_t>(l  & 0x3Fu) << 12u) |
        (static_cast<uint64_t>(j  & 0x3Fu) << 6u)  |
        static_cast<uint64_t>(i & 0x3Fu);
}

[[maybe_unused]] static inline constexpr uint64_t pack_deep_w6_meta(
    uint32_t s6, uint32_t r5, uint32_t q, uint32_t l, uint32_t j, uint32_t i) noexcept {
    return (uint64_t{1} << 63u) |
        (static_cast<uint64_t>(s6 & 0x3Fu) << 30u) |
        (static_cast<uint64_t>(r5 & 0x3Fu) << 24u) |
        (static_cast<uint64_t>(q  & 0x3Fu) << 18u) |
        (static_cast<uint64_t>(l  & 0x3Fu) << 12u) |
        (static_cast<uint64_t>(j  & 0x3Fu) << 6u)  |
        static_cast<uint64_t>(i & 0x3Fu);
}

[[maybe_unused]] static inline bool unpack_and_dedup_deep_batch_meta(
    uint64_t meta,
    const uint64_t *r4_bm,
    uint32_t m_new,
    uint32_t nb_built,
    const uint64_t *piv_mask_all,
    const uint64_t *str5_mask_all,
    const uint64_t *str6_mask_all,
    const uint32_t *m5_cap_bm,
    const uint32_t *m6_cap_bm,
    uint64_t out_diff_c[4]) noexcept {
    out_diff_c[0] = 0ULL;
    out_diff_c[1] = 0ULL;
    out_diff_c[2] = 0ULL;
    out_diff_c[3] = 0ULL;
    const uint32_t nf = ((meta & (uint64_t{1} << 63u)) != 0ULL) ? 6u : 5u;
    for (uint32_t f = 0u; f < nf; ++f) {
        const uint32_t ri = static_cast<uint32_t>((meta >> (6u * f)) & 0x3FULL);
        out_diff_c[0] ^= r4_bm[4u * ri + 0u];
        out_diff_c[1] ^= r4_bm[4u * ri + 1u];
        out_diff_c[2] ^= r4_bm[4u * ri + 2u];
        out_diff_c[3] ^= r4_bm[4u * ri + 3u];
    }
    for (uint32_t pm = 0u; pm < nb_built; ++pm) {
        if (pm == m_new) continue;
        const uint64_t *pm_piv  = piv_mask_all  + pm * 4u;
        const uint64_t *pm_str5 = str5_mask_all + pm * 4u;
        const uint64_t *pm_str6 = str6_mask_all + pm * 4u;
        const uint32_t wt_p = static_cast<uint32_t>(
            popcount64(out_diff_c[0] & pm_piv[0]) +
            popcount64(out_diff_c[1] & pm_piv[1]) +
            popcount64(out_diff_c[2] & pm_piv[2]) +
            popcount64(out_diff_c[3] & pm_piv[3]));
        const uint64_t str5_any =
            (out_diff_c[0] & pm_str5[0]) | (out_diff_c[1] & pm_str5[1]) |
            (out_diff_c[2] & pm_str5[2]) | (out_diff_c[3] & pm_str5[3]);
        const uint64_t str6_any =
            (out_diff_c[0] & pm_str6[0]) | (out_diff_c[1] & pm_str6[1]) |
            (out_diff_c[2] & pm_str6[2]) | (out_diff_c[3] & pm_str6[3]);
        if (wt_p <= 4u ||
            (m5_cap_bm[pm] > 0u && wt_p == 5u && str5_any == 0ULL) ||
            (m6_cap_bm[pm] > 0u && wt_p == 6u && str6_any == 0ULL)) {
            return true;
        }
    }
    return false;
}

bobcat_status_t validate_ldpc_params_geom(
    const bobcat_ldpc_hf_params_t *p,
    const LdpcProfileSpec **out_spec,
    ParentGraphInfo *out_parent) noexcept;

bobcat_status_t ldpc_hf_decode_entry(
    const bobcat_context_t *ctx, const bobcat_ldpc_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept;

} // namespace bobcat::ldpc

#endif // BOBCAT_LDPC_INTERNAL_HPP
