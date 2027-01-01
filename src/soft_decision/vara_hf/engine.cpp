/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — BHF1 Open HF Control, QRN & QC-LDPC IR-HARQ Engine
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <string.h>
#include "vara_hf/internal.hpp"
#include "vara_hf/kernels_common.hpp"

#include "core/arena.hpp"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/deferred/common_deferred.hpp"
#include "core/metrics.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

#include <bit>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

namespace bobcat::vara_hf {

namespace {

static constexpr uint32_t kVaraVtcCtrlProfileTag = 0x56484300u;
static constexpr uint32_t kVaraVtcDataProfileTag = 0x56484400u;

// Directed Q16 enclosures of log2(M) for M = 3 * 4 * (5 - q) in {60, 48, 36, 24, 12} (q = 0..4).
static constexpr int64_t kCtrlLog2MFloorQ16[5] = {
    387113, // q=0, M=60
    366016, // q=1, M=48
    338816, // q=2, M=36
    300480, // q=3, M=24
    234944  // q=4, M=12
};
static constexpr int64_t kCtrlLog2MCeilQ16[5] = {
    387114, // q=0, M=60
    366017, // q=1, M=48
    338817, // q=2, M=36
    300481, // q=3, M=24
    234945  // q=4, M=12
};

// 24x8 QC-LDPC shift triples (Section 3.7)
static constexpr uint16_t kQcShifts[24][3] = {
    {206, 194, 102}, {204,  88, 135}, {171, 253,  96}, { 12, 111, 152},
    {246, 163,  90}, {132, 126, 161}, { 82, 124, 145}, {125,  27, 146},
    {206,  48, 171}, { 11, 145, 250}, { 99, 176, 120}, { 72,  80,  59},
    {185, 108, 149}, {216,  26,   6}, { 74, 252,  28}, {226, 111, 217},
    {153, 207,  28}, {165, 167, 192}, { 64, 216, 102}, { 97,  27, 104},
    { 89,  71, 247}, {174, 168, 100}, {128, 122, 192}, {155, 237, 172}
};

static constexpr uint8_t kQcSysOffsets[3][3] = {
    {0, 1, 3}, {0, 2, 5}, {0, 3, 7}
};

// Serialized parity block order: rows 7,3,5,1,6,2,4,0,8..23
static constexpr uint8_t kQcRowOrder[24] = {
    7, 3, 5, 1, 6, 2, 4, 0,
    8, 9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 21, 22, 23
};

static inline bool lift_index_for_k(uint32_t k, uint32_t *out_lift) noexcept {
    switch (k) {
        case 128u:  *out_lift = 0u; return true;
        case 256u:  *out_lift = 1u; return true;
        case 512u:  *out_lift = 2u; return true;
        case 1024u: *out_lift = 3u; return true;
        case 2048u: *out_lift = 4u; return true;
        default: return false;
    }
}

static inline void cumulative_parity_D(uint32_t k, uint32_t out_D[5]) noexcept {
    out_D[0] = (k + 6u) / 7u;
    out_D[1] = (k + 2u) / 3u;
    out_D[2] = k;
    out_D[3] = 2u * k;
    out_D[4] = 3u * k;
}

static inline uint32_t rv_transmitted_bits(uint32_t k, uint32_t rate, uint32_t rv) noexcept {
    uint32_t D[5];
    cumulative_parity_D(k, D);
    if (rv == 0u) {
        return k + D[rate];
    }
    return (k >> 2u) + (D[rate + rv] - D[rate + rv - 1u]);
}

static inline bobcat_status_t validate_vara_params_profile(
    const bobcat_vara_hf_params_t *p, uint32_t *out_lift = nullptr) noexcept {
    uint32_t lift = 0u;
    if (!lift_index_for_k(p->k, &lift) ||
        p->rate > BOBCAT_RATE_1_4 ||
        (p->control != BOBCAT_CONTROL_WAVA && p->control != BOBCAT_CONTROL_EBCH)) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->session > 0xFFFFu || p->sequence > 0xFFFFu) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (out_lift != nullptr) {
        *out_lift = lift;
    }
    return BOBCAT_OK;
}

static inline void bit_set_msb(uint8_t *buf, size_t bit_idx, uint32_t bit_val) noexcept {
    const size_t byte_i = bit_idx >> 3u;
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(bit_idx & 7u)));
    if (bit_val != 0u) {
        buf[byte_i] |= mask;
    } else {
        buf[byte_i] &= static_cast<uint8_t>(~mask);
    }
}

// CRC-16 (poly 0x1021, seed 0xFFFF, xorout 0x0000, chronological MSB-first)
static inline uint16_t crc16_ccitt_msb(const uint8_t *bytes, size_t bit_count) noexcept {
    uint16_t reg = 0xFFFFu;
    for (size_t i = 0u; i < bit_count; ++i) {
        const uint32_t b = bit_get_msb(bytes, i);
        const uint32_t fb = ((static_cast<uint32_t>(reg) >> 15u) & 1u) ^ b;
        reg = static_cast<uint16_t>((static_cast<uint32_t>(reg) << 1u) & 0xFFFFu);
        if (fb != 0u) {
            reg ^= 0x1021u;
        }
    }
    return reg;
}

// CRC-32C (poly 0x1EDC6F41, seed 0xFFFFFFFF, xorout 0xFFFFFFFF, chronological MSB-first)
static inline uint32_t crc32c_msb(const uint8_t *bytes, size_t bit_count) noexcept {
    uint32_t reg = 0xFFFFFFFFu;
    for (size_t i = 0u; i < bit_count; ++i) {
        const uint32_t b = bit_get_msb(bytes, i);
        const uint32_t fb = ((reg >> 31u) & 1u) ^ b;
        reg = (reg << 1u) ^ (fb != 0u ? 0x1EDC6F41u : 0u);
    }
    return reg ^ 0xFFFFFFFFu;
}

// Pack H48 into 6 MSB-first bytes:
// version(2)=01 | kind(2) | session(16) | sequence(16) | lift(3) | rate(3) | rv(3) | repeat(3)
static inline void pack_h48_bytes(
    uint32_t kind, uint32_t session, uint32_t sequence,
    uint32_t lift_idx, uint32_t rate, uint32_t rv, uint32_t repeat,
    uint8_t out6[6]) noexcept {
    const uint32_t top4 = (1u << 2u) | (kind & 3u);
    out6[0] = static_cast<uint8_t>((top4 << 4u) | ((session >> 12u) & 0x0Fu));
    out6[1] = static_cast<uint8_t>((session >> 4u) & 0xFFu);
    out6[2] = static_cast<uint8_t>(((session & 0x0Fu) << 4u) | ((sequence >> 12u) & 0x0Fu));
    out6[3] = static_cast<uint8_t>((sequence >> 4u) & 0xFFu);
    const uint32_t low12 =
        ((lift_idx & 7u) << 9u) | ((rate & 7u) << 6u) | ((rv & 7u) << 3u) | (repeat & 7u);
    out6[4] = static_cast<uint8_t>(((sequence & 0x0Fu) << 4u) | ((low12 >> 8u) & 0x0Fu));
    out6[5] = static_cast<uint8_t>(low12 & 0xFFu);
}

static inline void pack_c64_bytes(
    uint32_t kind, uint32_t session, uint32_t sequence,
    uint32_t lift_idx, uint32_t rate, uint32_t rv, uint32_t repeat,
    uint8_t out8[8]) noexcept {
    pack_h48_bytes(kind, session, sequence, lift_idx, rate, rv, repeat, out8);
    const uint16_t c16 = crc16_ccitt_msb(out8, 48u);
    out8[6] = static_cast<uint8_t>((c16 >> 8u) & 0xFFu);
    out8[7] = static_cast<uint8_t>(c16 & 0xFFu);
}

static inline uint64_t load_be64_bytes(const uint8_t b[8]) noexcept {
    return (static_cast<uint64_t>(b[0]) << 56u) |
           (static_cast<uint64_t>(b[1]) << 48u) |
           (static_cast<uint64_t>(b[2]) << 40u) |
           (static_cast<uint64_t>(b[3]) << 32u) |
           (static_cast<uint64_t>(b[4]) << 24u) |
           (static_cast<uint64_t>(b[5]) << 16u) |
           (static_cast<uint64_t>(b[6]) <<  8u) |
            static_cast<uint64_t>(b[7]);
}

static inline void store_be64_bytes(uint64_t v, uint8_t b[8]) noexcept {
    b[0] = static_cast<uint8_t>((v >> 56u) & 0xFFu);
    b[1] = static_cast<uint8_t>((v >> 48u) & 0xFFu);
    b[2] = static_cast<uint8_t>((v >> 40u) & 0xFFu);
    b[3] = static_cast<uint8_t>((v >> 32u) & 0xFFu);
    b[4] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
    b[5] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
    b[6] = static_cast<uint8_t>((v >>  8u) & 0xFFu);
    b[7] = static_cast<uint8_t>(v & 0xFFu);
}

// K=9 (0x1af, 0x11d) tail-biting 64->128 bit control encoder (register-packed)
static inline void encode_wava_k9_c64(const uint8_t c64[8], uint8_t out16[16]) noexcept {
    const uint64_t msg = load_be64_bytes(c64);
    uint32_t state = static_cast<uint32_t>(msg & 0xFFULL); // last 8 chronological bits shifted in!
    uint64_t cw_hi = 0ULL;
    for (uint32_t i = 0u; i < 32u; ++i) {
        const uint32_t b = static_cast<uint32_t>((msg >> (63u - i)) & 1ULL);
        const uint32_t v = ((state << 1u) | b) & 0x1FFu;
        const uint32_t y0 = static_cast<uint32_t>(popcount32(v & 0x1AFu) & 1);
        const uint32_t y1 = static_cast<uint32_t>(popcount32(v & 0x11Du) & 1);
        cw_hi = (cw_hi << 2u) | static_cast<uint64_t>((y0 << 1u) | y1);
        state = v & 0xFFu;
    }
    uint64_t cw_lo = 0ULL;
    for (uint32_t i = 32u; i < 64u; ++i) {
        const uint32_t b = static_cast<uint32_t>((msg >> (63u - i)) & 1ULL);
        const uint32_t v = ((state << 1u) | b) & 0x1FFu;
        const uint32_t y0 = static_cast<uint32_t>(popcount32(v & 0x1AFu) & 1);
        const uint32_t y1 = static_cast<uint32_t>(popcount32(v & 0x11Du) & 1);
        cw_lo = (cw_lo << 2u) | static_cast<uint64_t>((y0 << 1u) | y1);
        state = v & 0xFFu;
    }
    store_be64_bytes(cw_hi, out16);
    store_be64_bytes(cw_lo, out16 + 8u);
}

// eBCH(128, 64) systematic cyclic encoder with generator 0xa1ab815bc7ec8025 + even parity bit
static inline void encode_ebch128_c64(const uint8_t c64[8], uint8_t out16[16]) noexcept {
    static constexpr uint64_t kGenMask63 = 0xA1AB815BC7EC8025ULL & ((uint64_t{1} << 63u) - 1ULL);
    static constexpr uint64_t kMask63 = (uint64_t{1} << 63u) - 1ULL;
    memcpy(out16, c64, 8u);
    uint64_t reg = 0ULL;
    uint32_t weight = 0u;
    for (uint32_t i = 0u; i < 64u; ++i) {
        const uint32_t b = bit_get_msb(c64, i);
        weight ^= b;
        const uint64_t fb = ((reg >> 62u) & 1ULL) ^ static_cast<uint64_t>(b);
        reg = ((reg << 1u) & kMask63) ^ (fb != 0ULL ? kGenMask63 : 0ULL);
    }
    weight ^= static_cast<uint32_t>(popcount64(reg) & 1);
    const uint64_t par64 = (reg << 1u) | static_cast<uint64_t>(weight & 1u);
    for (uint32_t bi = 0u; bi < 8u; ++bi) {
        out16[8u + bi] = static_cast<uint8_t>((par64 >> (56u - 8u * bi)) & 0xFFu);
    }
}

static inline void encode_control_128(uint32_t control_mode, const uint8_t c64[8], uint8_t out16[16]) noexcept {
    if (control_mode == BOBCAT_CONTROL_WAVA) {
        encode_wava_k9_c64(c64, out16);
    } else {
        encode_ebch128_c64(c64, out16);
    }
}

// Exact integer floor(sqrt(v)) for uint32_t v
static inline uint32_t isqrt_u32(uint32_t v) noexcept {
    uint32_t res = 0u;
    if (v == 0u) return 0u;
    // Start at the highest power of four that fits the variance.
    uint32_t bit = uint32_t{1} << ((31u - static_cast<uint32_t>(std::countl_zero(v))) & ~1u);
    uint32_t rem = v;
    while (bit != 0u) {
        if (rem >= res + bit) {
            rem -= (res + bit);
            res = (res >> 1u) + bit;
        } else {
            res >>= 1u;
        }
        bit >>= 2u;
    }
    return res;
}

// Encode U_k (unpacked uint8_t u_bits[k]) into serialized parity P_bits[3*k]
static void qc_encode_mother_bits(const uint8_t *u_bits, uint32_t k, uint8_t *par_by_row, uint8_t *p_serial) noexcept {
    const uint32_t Z = k >> 3u;
    for (uint32_t r = 0u; r < 24u; ++r) {
        const uint8_t *d = kQcSysOffsets[r >> 3u];
        const uint16_t *s = kQcShifts[r];
        const uint8_t *prev = (r > 0u) ? (par_by_row + (r - 1u) * Z) : nullptr;
        uint8_t *cur = par_by_row + r * Z;
        const uint32_t b0 = ((r + d[0]) & 7u) * Z;
        const uint32_t b1 = ((r + d[1]) & 7u) * Z;
        const uint32_t b2 = ((r + d[2]) & 7u) * Z;
        const uint32_t s0 = s[0] % Z;
        const uint32_t s1 = s[1] % Z;
        const uint32_t s2 = s[2] % Z;
        for (uint32_t t = 0u; t < Z; ++t) {
            uint8_t val = (prev != nullptr) ? prev[t] : 0u;
            val ^= u_bits[b0 + ((t + s0) % Z)];
            val ^= u_bits[b1 + ((t + s1) % Z)];
            val ^= u_bits[b2 + ((t + s2) % Z)];
            cur[t] = val;
        }
    }
    for (uint32_t sb = 0u; sb < 24u; ++sb) {
        const uint32_t r = kQcRowOrder[sb];
        memcpy(p_serial + sb * Z, par_by_row + r * Z, Z);
    }
}

// Score reference span and return (ref_lo, has_nonzero_ref)
static bobcat_status_t ingest_and_score_reference(
    const KernelTable &core_tbl,
    const bobcat_llr_t &reference,
    uint32_t llr_scale_q16,
    uint32_t *inout_clamped,
    int64_t *out_ref_lo,
    bool *out_has_nonzero_ref) noexcept {
    return verify::stream_score_reference_q8(
        core_tbl, reference, llr_scale_q16, inout_clamped, out_ref_lo, out_has_nonzero_ref);
}

static bobcat_status_t fail_vara_soft_diag(
    bobcat_rw_t workspace,
    bool stage_diag,
    bobcat_status_t err,
    const bobcat_verify_result_t *opt_vr,
    int64_t best_m,
    int64_t second_m,
    uint32_t iters,
    uint32_t trials) noexcept {
    if (stage_diag) {
        bobcat_soft_result_t diag{};
        if (opt_vr != nullptr) {
            diag.verify = *opt_vr;
        } else {
            diag.verify.log_post_ratio = BOBCAT_LOG_ZERO;
            diag.verify.pfa_bound_log2 = 0;
            diag.verify.winner = BOBCAT_NO_INDEX;
        }
        diag.best_metric = best_m;
        diag.second_metric = second_m;
        diag.kind = 0u;
        diag.corrected = 0u;
        diag.iterations = iters;
        diag.trials = trials;
        stage_workspace_soft_diag(workspace, diag);
    }
    return err;
}

// ============================================================================
// Control Decode Workspace & Solvers (WAVA K=9 4-pass + eBCH128 OSD-2/3)
// ============================================================================

struct CtrlProposal {
    uint64_t c64_be;
    uint64_t cw_hi;
    uint64_t cw_lo;
    uint8_t c64[8];
    uint8_t cw16[16];
    int64_t disagree_q8;
};

struct CtrlWorkspace {
    alignas(64) int32_t wava_m0[256];
    alignas(64) int32_t wava_m1[256];
    alignas(64) uint8_t wava_o0[256];
    alignas(64) uint8_t wava_o1[256];
    alignas(64) uint8_t wava_pred[64][256];
    alignas(64) int16_t data_q8[128];
    alignas(64) int32_t data_i32[128];

    // eBCH(128, 64) MRIP matrices & LUT (all in arena so .su <= 512 B)
    alignas(64) uint64_t ebch_g_orig[64][2];
    alignas(64) uint64_t ebch_g_sys[64][2];
    alignas(64) uint64_t ebch_u_mat[64];
    alignas(64) uint64_t ebch_p_rows[64];
    // Only one control decoder runs per call. Neither member overlaps
    // the survivor rows, proposals or the verification workspace.
    union {
        uint32_t ebch_byte_lut[8][256];
        int32_t wava_start[256];
    };
    uint32_t ctrl_nib_dis_lut[32][16];
    uint16_t ebch_piv_mag[64];
    uint16_t ebch_np_mag[64];
    uint8_t ebch_piv_col[64];
    uint8_t ebch_nonpiv_col[64];
    uint8_t ebch_col_order[128];

    CtrlProposal proposals[64];
    uint32_t num_proposals;

    // Complete legal tuple enumeration (M <= 60)
    bobcat_round_t legal_rounds[64];
    uint64_t legal_cw_hi[64];
    uint64_t legal_cw_lo[64];
    uint8_t legal_cw16[64][16];
    int64_t legal_lo[64];
    int64_t legal_hi[64];
    int64_t legal_dis[64];
    bool legal_was_proposed[64];
    uint32_t legal_order[64];
    bobcat_candidate_t cand_list[64];
    alignas(64) uint8_t verify_ws[8192];
};

static inline void insert_ctrl_proposal(
    CtrlWorkspace *ws, const uint8_t c64[8], const uint8_t cw16[16], int64_t dis_q8) noexcept {
    const uint64_t cw_hi = load_be64_bytes(cw16);
    const uint64_t cw_lo = load_be64_bytes(cw16 + 8u);
    for (uint32_t i = 0u; i < ws->num_proposals; ++i) {
        if (ws->proposals[i].cw_hi == cw_hi && ws->proposals[i].cw_lo == cw_lo) {
            return;
        }
    }
    const uint64_t c64_be = load_be64_bytes(c64);
    if (ws->num_proposals < 64u) {
        CtrlProposal &dst = ws->proposals[ws->num_proposals++];
        dst.c64_be = c64_be;
        dst.cw_hi = cw_hi;
        dst.cw_lo = cw_lo;
        memcpy(dst.c64, c64, 8u);
        memcpy(dst.cw16, cw16, 16u);
        dst.disagree_q8 = dis_q8;
        return;
    }
    uint32_t worst = 0u;
    for (uint32_t i = 1u; i < 64u; ++i) {
        if (ws->proposals[i].disagree_q8 > ws->proposals[worst].disagree_q8 ||
            (ws->proposals[i].disagree_q8 == ws->proposals[worst].disagree_q8 &&
             (ws->proposals[i].cw_hi > ws->proposals[worst].cw_hi ||
              (ws->proposals[i].cw_hi == ws->proposals[worst].cw_hi &&
               ws->proposals[i].cw_lo > ws->proposals[worst].cw_lo)))) {
            worst = i;
        }
    }
    if (dis_q8 < ws->proposals[worst].disagree_q8 ||
        (dis_q8 == ws->proposals[worst].disagree_q8 &&
         (cw_hi < ws->proposals[worst].cw_hi ||
          (cw_hi == ws->proposals[worst].cw_hi && cw_lo < ws->proposals[worst].cw_lo)))) {
        ws->proposals[worst].c64_be = c64_be;
        ws->proposals[worst].cw_hi = cw_hi;
        ws->proposals[worst].cw_lo = cw_lo;
        memcpy(ws->proposals[worst].c64, c64, 8u);
        memcpy(ws->proposals[worst].cw16, cw16, 16u);
        ws->proposals[worst].disagree_q8 = dis_q8;
    }
}

static void run_wava_k9_proposals(
    CtrlWorkspace *ws, const VaraKernelTable &vk, int64_t abs_sum_q8, uint32_t *out_trials) noexcept {
    ws->num_proposals = 0u;
    uint32_t trials = 0u;
    memset(ws->wava_m0, 0, sizeof(ws->wava_m0));

    int32_t bm4_seq[64][4];
    for (uint32_t t = 0u; t < 64u; ++t) {
        const int32_t l0 = ws->data_i32[2u * t];
        const int32_t l1 = ws->data_i32[2u * t + 1u];
        const int32_t d00 = (l0 < 0) ? -l0 : 0;
        const int32_t d01 = (l0 > 0) ?  l0 : 0;
        const int32_t d10 = (l1 < 0) ? -l1 : 0;
        const int32_t d11 = (l1 > 0) ?  l1 : 0;
        bm4_seq[t][0] = d00 + d10;
        bm4_seq[t][1] = d00 + d11;
        bm4_seq[t][2] = d01 + d10;
        bm4_seq[t][3] = d01 + d11;
    }

    // Quantized soft inputs can share a common unit. Dividing every
    // branch by that unit preserves all path comparisons and ties over
    // all four passes. Rescoring still uses the original Q8 observations.
    if (&vk != &kVaraTableScalar) {
        uint32_t unit = 0;
        for (uint32_t i = 0; i < 128 && unit != 1; ++i) {
            const int32_t x = ws->data_i32[i];
            uint32_t v = static_cast<uint32_t>(x < 0 ? -x : x);
            if (v == unit) continue;
            while (v != 0) {
                const uint32_t rem = unit % v;
                unit = v;
                v = rem;
            }
        }
        if (unit > 1) {
            for (auto &row : bm4_seq) {
                for (int32_t &cost : row) cost /= static_cast<int32_t>(unit);
            }
        }
    }

    bool reuse_paths = false;
    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        if (!reuse_paths) {
            if (pass == 1u) {
                memcpy(ws->wava_start, ws->wava_m0, sizeof(ws->wava_m0));
            }
            for (uint32_t s = 0u; s < 256u; ++s) {
                ws->wava_o0[s] = static_cast<uint8_t>(s);
            }
            vk.wava_k9_pass_64(ws->wava_m0, ws->wava_m1, ws->wava_o0, ws->wava_o1,
                               bm4_seq, ws->wava_pred);
            if (pass == 1u) {
                // Packed passes have restored the full metrics and their
                // common offset. Both rows use the same branch-cost unit.
                // Adding one constant to every input metric preserves every
                // comparison (including ties) and translates every output by
                // that constant. Four passes cost at most 512 * 32767.
                const int32_t delta = ws->wava_m0[0] - ws->wava_start[0];
                reuse_paths = true;
                for (uint32_t s = 1u; s < 256u; ++s) {
                    if (ws->wava_m0[s] - ws->wava_start[s] != delta) {
                        reuse_paths = false;
                        break;
                    }
                }
            }
        }

        // Trace all four passes in order, including repeated closed paths.
        for (uint32_t s = 0u; s < 256u; ++s) {
            if (ws->wava_o0[s] != static_cast<uint8_t>(s)) {
                continue;
            }
            uint64_t c64_be = 0ULL;
            uint32_t st = s;
            for (uint32_t rev = 0u; rev < 64u; ++rev) {
                const uint32_t t = 63u - rev;
                c64_be |= (static_cast<uint64_t>(st & 1u) << rev);
                st = ws->wava_pred[t][st];
            }
            if (st != s) {
                continue;
            }
            ++trials;
            bool seen = false;
            for (uint32_t pi = 0u; pi < ws->num_proposals; ++pi) {
                if (ws->proposals[pi].c64_be == c64_be) {
                    seen = true;
                    break;
                }
            }
            if (seen) {
                continue;
            }
            uint8_t c64[8];
            uint8_t cw16[16];
            store_be64_bytes(c64_be, c64);
            encode_wava_k9_c64(c64, cw16);
            const int64_t dot = vk.dot_codeword_llr_q8(cw16, ws->data_i32, 128u);
            const int64_t dis_q8 = (abs_sum_q8 - dot) >> 1;
            insert_ctrl_proposal(ws, c64, cw16, dis_q8);
        }
    }
    *out_trials = trials;
}

struct alignas(64) Ebch128GenTable {
    uint64_t rows[64][2];
};

consteval Ebch128GenTable build_ebch128_gen_table() noexcept {
    Ebch128GenTable t{};
    constexpr uint64_t kGenMask63 = 0xA1AB815BC7EC8025ULL & ((uint64_t{1} << 63u) - 1ULL);
    constexpr uint64_t kMask63 = (uint64_t{1} << 63u) - 1ULL;
    for (uint32_t r = 0u; r < 64u; ++r) {
        uint64_t reg = 0ULL;
        uint32_t weight = 1u;
        for (uint32_t i = 0u; i < 64u; ++i) {
            const uint64_t b = (i == r) ? 1ULL : 0ULL;
            const uint64_t fb = ((reg >> 62u) & 1ULL) ^ b;
            reg = ((reg << 1u) & kMask63) ^ (fb != 0ULL ? kGenMask63 : 0ULL);
        }
        uint32_t pop = 0u;
        uint64_t tmp = reg;
        while (tmp != 0ULL) {
            pop ^= static_cast<uint32_t>(tmp & 1ULL);
            tmp >>= 1u;
        }
        weight ^= pop;
        const uint64_t par64 = (reg << 1u) | static_cast<uint64_t>(weight & 1u);
        const uint64_t l0 = uint64_t{1} << r;
        uint64_t l1 = 0ULL;
        for (uint32_t j = 0u; j < 64u; ++j) {
            if (((par64 >> (63u - j)) & 1ULL) != 0ULL) {
                l1 |= (uint64_t{1} << j);
            }
        }
        t.rows[r][0] = l0;
        t.rows[r][1] = l1;
    }
    return t;
}

alignas(64) static constexpr Ebch128GenTable kEbch128Gen = build_ebch128_gen_table();

static inline constexpr uint64_t bitrev64(uint64_t x) noexcept {
    x = bswap64(x);
    x = ((x & 0xF0F0F0F0F0F0F0F0ULL) >> 4u) | ((x & 0x0F0F0F0F0F0F0F0FULL) << 4u);
    x = ((x & 0xCCCCCCCCCCCCCCCCULL) >> 2u) | ((x & 0x3333333333333333ULL) << 2u);
    x = ((x & 0xAAAAAAAAAAAAAAAAULL) >> 1u) | ((x & 0x5555555555555555ULL) << 1u);
    return x;
}

static void prepare_ebch128_mrip(CtrlWorkspace *ws) noexcept {
    memcpy(ws->ebch_g_sys, kEbch128Gen.rows, sizeof(kEbch128Gen.rows));

    for (uint32_t j = 0u; j < 128u; ++j) {
        ws->ebch_col_order[j] = static_cast<uint8_t>(j);
    }
    for (uint32_t i = 1u; i < 128u; ++i) {
        const uint8_t key = ws->ebch_col_order[i];
        const int32_t lk = ws->data_q8[key];
        const uint32_t mk = static_cast<uint32_t>(lk < 0 ? -lk : lk);
        uint32_t pos = i;
        while (pos > 0u) {
            const uint8_t prev = ws->ebch_col_order[pos - 1u];
            const int32_t lp = ws->data_q8[prev];
            const uint32_t mp = static_cast<uint32_t>(lp < 0 ? -lp : lp);
            if (mp > mk || (mp == mk && prev < key)) {
                break;
            }
            ws->ebch_col_order[pos] = prev;
            --pos;
        }
        ws->ebch_col_order[pos] = key;
    }

    uint8_t sel_piv[64];
    bool is_piv[128] = {};
    uint32_t rank = 0u;
    for (uint32_t ord = 0u; ord < 128u && rank < 64u; ++ord) {
        const uint32_t col = ws->ebch_col_order[ord];
        const uint32_t limb = col >> 6u;
        const uint64_t bit = uint64_t{1} << (col & 63u);
        uint32_t piv_row = 64u;
        for (uint32_t r = rank; r < 64u; ++r) {
            if ((ws->ebch_g_sys[r][limb] & bit) != 0ULL) {
                piv_row = r;
                break;
            }
        }
        if (piv_row == 64u) {
            continue;
        }
        if (piv_row != rank) {
            uint64_t t0 = ws->ebch_g_sys[rank][0]; ws->ebch_g_sys[rank][0] = ws->ebch_g_sys[piv_row][0]; ws->ebch_g_sys[piv_row][0] = t0;
            uint64_t t1 = ws->ebch_g_sys[rank][1]; ws->ebch_g_sys[rank][1] = ws->ebch_g_sys[piv_row][1]; ws->ebch_g_sys[piv_row][1] = t1;
        }
        for (uint32_t r = 0u; r < 64u; ++r) {
            if (r != rank && (ws->ebch_g_sys[r][limb] & bit) != 0ULL) {
                ws->ebch_g_sys[r][0] ^= ws->ebch_g_sys[rank][0];
                ws->ebch_g_sys[r][1] ^= ws->ebch_g_sys[rank][1];
            }
        }
        sel_piv[rank] = static_cast<uint8_t>(col);
        is_piv[col] = true;
        ++rank;
    }

    for (uint32_t r = 0u; r < 32u; ++r) {
        const uint32_t o = 63u - r;
        uint8_t tc = sel_piv[r]; sel_piv[r] = sel_piv[o]; sel_piv[o] = tc;
        uint64_t t0 = ws->ebch_g_sys[r][0]; ws->ebch_g_sys[r][0] = ws->ebch_g_sys[o][0]; ws->ebch_g_sys[o][0] = t0;
        uint64_t t1 = ws->ebch_g_sys[r][1]; ws->ebch_g_sys[r][1] = ws->ebch_g_sys[o][1]; ws->ebch_g_sys[o][1] = t1;
    }
    uint32_t np_cnt = 0u;
    for (uint32_t j = 0u; j < 128u; ++j) {
        if (!is_piv[j]) {
            ws->ebch_nonpiv_col[np_cnt++] = static_cast<uint8_t>(j);
        }
    }
    for (uint32_t r = 0u; r < 64u; ++r) {
        const uint8_t col = sel_piv[r];
        ws->ebch_piv_col[r] = col;
        const int32_t lv = ws->data_q8[col];
        ws->ebch_piv_mag[r] = static_cast<uint16_t>(lv < 0 ? -lv : lv);
        uint64_t pm = 0ULL;
        for (uint32_t s = 0u; s < 64u; ++s) {
            const uint32_t c = ws->ebch_nonpiv_col[s];
            if (((ws->ebch_g_sys[r][c >> 6u] >> (c & 63u)) & 1ULL) != 0ULL) {
                pm |= (uint64_t{1} << s);
            }
        }
        ws->ebch_p_rows[r] = pm;
    }
}

static bobcat_status_t verify_ebch128_winner_mrip_membership(
    CtrlWorkspace *ws,
    uint32_t win_orig,
    uint32_t *out_trials) noexcept {
    prepare_ebch128_mrip(ws);

    const uint64_t H_w = ws->legal_cw_hi[win_orig];
    const uint64_t L_w = ws->legal_cw_lo[win_orig];
    const int64_t D_w = ws->legal_dis[win_orig];

    uint64_t base_v = 0ULL;
    uint64_t win_v = 0ULL;
    for (uint32_t r = 0u; r < 64u; ++r) {
        const uint32_t col = ws->ebch_piv_col[r];
        if (ws->data_q8[col] < 0) {
            base_v |= (uint64_t{1} << r);
        }
        const uint64_t wb = (col < 64u)
            ? ((H_w >> (63u - col)) & 1ULL)
            : ((L_w >> (127u - col)) & 1ULL);
        win_v |= (wb << r);
    }

    const uint64_t win_flip = base_v ^ win_v;
    const uint32_t t_w = static_cast<uint32_t>(popcount64(win_flip));
    if (t_w > 3u) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    // Zero-LUT fast accept when winner has 0 pivot flips and strictly beats every >= 1-flip pivot lower bound!
    if (t_w == 0u && static_cast<int64_t>(ws->ebch_piv_mag[0]) > D_w) {
        *out_trials = 2081u;
        return BOBCAT_OK;
    }

    uint64_t base_np_cw = 0ULL;
    for (uint32_t r = 0u; r < 64u; ++r) {
        if (((base_v >> r) & 1ULL) != 0ULL) {
            base_np_cw ^= ws->ebch_p_rows[r];
        }
    }
    uint64_t hard_np = 0ULL;
    for (uint32_t s = 0u; s < 64u; ++s) {
        const int32_t lv = ws->data_q8[ws->ebch_nonpiv_col[s]];
        if (lv < 0) {
            hard_np |= (uint64_t{1} << s);
        }
        ws->ebch_np_mag[s] = static_cast<uint16_t>(lv < 0 ? -lv : lv);
    }
    const uint64_t delta0_np = base_np_cw ^ hard_np;

    for (uint32_t blk = 0u; blk < 8u; ++blk) {
        const uint16_t *mags = ws->ebch_np_mag + blk * 8u;
        uint32_t *lut = ws->ebch_byte_lut[blk];
        lut[0] = 0u;
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t step = 1u << b;
            const uint32_t mv = mags[b];
            for (uint32_t m = 0u; m < step; ++m) {
                lut[step + m] = lut[m] + mv;
            }
        }
    }

    auto score_np = [&](uint64_t d_np) noexcept -> int64_t {
        return static_cast<int64_t>(
            ws->ebch_byte_lut[0][ d_np        & 0xFFu] +
            ws->ebch_byte_lut[1][(d_np >>  8u) & 0xFFu] +
            ws->ebch_byte_lut[2][(d_np >> 16u) & 0xFFu] +
            ws->ebch_byte_lut[3][(d_np >> 24u) & 0xFFu] +
            ws->ebch_byte_lut[4][(d_np >> 32u) & 0xFFu] +
            ws->ebch_byte_lut[5][(d_np >> 40u) & 0xFFu] +
            ws->ebch_byte_lut[6][(d_np >> 48u) & 0xFFu] +
            ws->ebch_byte_lut[7][(d_np >> 56u) & 0xFFu]);
    };

    bool have_base_g = false;
    uint64_t base_g0 = 0ULL;
    uint64_t base_g1 = 0ULL;
    auto ensure_base_g = [&]() noexcept {
        if (!have_base_g) {
            uint64_t g0 = 0ULL, g1 = 0ULL;
            for (uint32_t r = 0u; r < 64u; ++r) {
                if (((base_v >> r) & 1ULL) != 0ULL) {
                    g0 ^= ws->ebch_g_sys[r][0];
                    g1 ^= ws->ebch_g_sys[r][1];
                }
            }
            base_g0 = g0;
            base_g1 = g1;
            have_base_g = true;
        }
    };

    uint32_t pred_cnt = 0u;
    auto precedes_on_tie = [&](uint64_t xor_g0, uint64_t xor_g1) noexcept -> bool {
        ensure_base_g();
        const uint64_t ch = bitrev64(base_g0 ^ xor_g0);
        if (ch != H_w) {
            return ch < H_w;
        }
        const uint64_t cl = bitrev64(base_g1 ^ xor_g1);
        return cl < L_w;
    };

    // Shell 0
    if (win_flip != 0ULL) {
        const int64_t d0 = score_np(delta0_np);
        if (d0 < D_w || (d0 == D_w && precedes_on_tie(0ULL, 0ULL))) {
            ++pred_cnt;
        }
    }

    // Shell 1 (ebch_piv_mag is sorted non-decreasing!)
    for (uint32_t i = 0u; i < 64u; ++i) {
        const int64_t ci = static_cast<int64_t>(ws->ebch_piv_mag[i]);
        if (ci > D_w) {
            break;
        }
        const uint64_t fm = uint64_t{1} << i;
        if (fm == win_flip) {
            continue;
        }
        const int64_t d = ci + score_np(delta0_np ^ ws->ebch_p_rows[i]);
        if (d < D_w || (d == D_w && precedes_on_tie(ws->ebch_g_sys[i][0], ws->ebch_g_sys[i][1]))) {
            if (++pred_cnt >= 64u) {
                return BOBCAT_ERR_REJECTED_UNVERIFIED;
            }
        }
    }

    // Shell 2
    const int64_t m0 = static_cast<int64_t>(ws->ebch_piv_mag[0]);
    for (uint32_t i = 1u; i < 64u; ++i) {
        const int64_t ci = static_cast<int64_t>(ws->ebch_piv_mag[i]);
        if (ci + m0 > D_w) {
            break;
        }
        const uint64_t di = delta0_np ^ ws->ebch_p_rows[i];
        const uint64_t gi0 = ws->ebch_g_sys[i][0];
        const uint64_t gi1 = ws->ebch_g_sys[i][1];
        for (uint32_t j = 0u; j < i; ++j) {
            const int64_t cij = ci + static_cast<int64_t>(ws->ebch_piv_mag[j]);
            if (cij > D_w) {
                break;
            }
            const uint64_t fm = (uint64_t{1} << i) | (uint64_t{1} << j);
            if (fm == win_flip) {
                continue;
            }
            const int64_t d = cij + score_np(di ^ ws->ebch_p_rows[j]);
            if (d < D_w || (d == D_w && precedes_on_tie(gi0 ^ ws->ebch_g_sys[j][0], gi1 ^ ws->ebch_g_sys[j][1]))) {
                if (++pred_cnt >= 64u) {
                    return BOBCAT_ERR_REJECTED_UNVERIFIED;
                }
            }
        }
    }

    if (t_w <= 2u) {
        *out_trials = 2081u;
        return BOBCAT_OK;
    }

    // Shell 3 (only reached when t_w == 3 and pred_cnt < 64!)
    const int64_t m01 = m0 + static_cast<int64_t>(ws->ebch_piv_mag[1]);
    for (uint32_t i = 2u; i < 64u; ++i) {
        const int64_t ci = static_cast<int64_t>(ws->ebch_piv_mag[i]);
        if (ci + m01 > D_w) {
            break;
        }
        const uint64_t di = delta0_np ^ ws->ebch_p_rows[i];
        const uint64_t gi0 = ws->ebch_g_sys[i][0];
        const uint64_t gi1 = ws->ebch_g_sys[i][1];
        for (uint32_t j = 1u; j < i; ++j) {
            const int64_t cij = ci + static_cast<int64_t>(ws->ebch_piv_mag[j]);
            if (cij + m0 > D_w) {
                break;
            }
            const uint64_t dij = di ^ ws->ebch_p_rows[j];
            const uint64_t gij0 = gi0 ^ ws->ebch_g_sys[j][0];
            const uint64_t gij1 = gi1 ^ ws->ebch_g_sys[j][1];
            for (uint32_t u = 0u; u < j; ++u) {
                const int64_t ciju = cij + static_cast<int64_t>(ws->ebch_piv_mag[u]);
                if (ciju > D_w) {
                    break;
                }
                const uint64_t fm = (uint64_t{1} << i) | (uint64_t{1} << j) | (uint64_t{1} << u);
                if (fm == win_flip) {
                    continue;
                }
                const int64_t d = ciju + score_np(dij ^ ws->ebch_p_rows[u]);
                if (d < D_w || (d == D_w && precedes_on_tie(gij0 ^ ws->ebch_g_sys[u][0], gij1 ^ ws->ebch_g_sys[u][1]))) {
                    if (++pred_cnt >= 64u) {
                        return BOBCAT_ERR_REJECTED_UNVERIFIED;
                    }
                }
            }
        }
    }

    *out_trials = 43745u;
    return BOBCAT_OK;
}

static bobcat_status_t evaluate_ctrl_complete_set(
    CtrlWorkspace *ws,
    const KernelTable &core_tbl,
    const VaraKernelTable &vk,
    int64_t abs_sum_q8,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    const bobcat_vara_hf_params_t &p,
    uint32_t lift_idx,
    const bobcat_verify_policy_t &pol,
    int64_t ref_lo,
    bool sync_ok,
    uint32_t clamped,
    uint32_t observed_ref_bits,
    uint32_t encoded_llr_widths,
    bool require_proposal,
    bobcat_verify_result_t *out_vr,
    uint32_t *out_win_legal_idx,
    int64_t *out_best_dis,
    int64_t *out_second_dis) noexcept {
    // Exploit F2-affinity of C64 (CRC-16) + linear WAVA K=9 / eBCH(128,64):
    // 1 base encode (0,0,0) + 7 basis difference encodes (kind 2b, rv 3b, repeat 2b) = 8 encodes total!
    uint8_t base_c64[8], base_cw16[16];
    pack_c64_bytes(0u, p.session, p.sequence, lift_idx, p.rate, 0u, 0u, base_c64);
    encode_control_128(p.control, base_c64, base_cw16);
    const uint64_t base_cw_hi  = load_be64_bytes(base_cw16);
    const uint64_t base_cw_lo  = load_be64_bytes(base_cw16 + 8u);

    static constexpr uint8_t kBasisTuple[7][3] = {
        {1u, 0u, 0u}, {2u, 0u, 0u}, // kind bits 0, 1
        {0u, 1u, 0u}, {0u, 2u, 0u}, {0u, 4u, 0u}, // rv bits 0, 1, 2
        {0u, 0u, 1u}, {0u, 0u, 2u}  // repeat bits 0, 1
    };
    uint64_t diff_cw_hi[7], diff_cw_lo[7];
    for (uint32_t b = 0u; b < 7u; ++b) {
        uint8_t tc64[8], tcw16[16];
        pack_c64_bytes(
            kBasisTuple[b][0], p.session, p.sequence, lift_idx, p.rate,
            kBasisTuple[b][1], kBasisTuple[b][2], tc64);
        encode_control_128(p.control, tc64, tcw16);
        diff_cw_hi[b] = load_be64_bytes(tcw16) ^ base_cw_hi;
        diff_cw_lo[b] = load_be64_bytes(tcw16 + 8u) ^ base_cw_lo;
    }

    (void)vk;
    (void)abs_sum_q8;
    for (uint32_t ni = 0u; ni < 32u; ++ni) {
        const int32_t *lp = ws->data_i32 + (ni << 2u);
        const int32_t l0 = lp[0], l1 = lp[1], l2 = lp[2], l3 = lp[3];
        const uint32_t a0 = static_cast<uint32_t>(l0 < 0 ? -l0 : 0), b0 = static_cast<uint32_t>(l0 > 0 ? l0 : 0);
        const uint32_t a1 = static_cast<uint32_t>(l1 < 0 ? -l1 : 0), b1 = static_cast<uint32_t>(l1 > 0 ? l1 : 0);
        const uint32_t a2 = static_cast<uint32_t>(l2 < 0 ? -l2 : 0), b2 = static_cast<uint32_t>(l2 > 0 ? l2 : 0);
        const uint32_t a3 = static_cast<uint32_t>(l3 < 0 ? -l3 : 0), b3 = static_cast<uint32_t>(l3 > 0 ? l3 : 0);
        uint32_t *lut = ws->ctrl_nib_dis_lut[ni];
        const uint32_t s00 = a0 + a1, s01 = a0 + b1, s10 = b0 + a1, s11 = b0 + b1;
        const uint32_t t00 = a2 + a3, t01 = a2 + b3, t10 = b2 + a3, t11 = b2 + b3;
        lut[ 0] = s00 + t00; lut[ 1] = s00 + t01; lut[ 2] = s00 + t10; lut[ 3] = s00 + t11;
        lut[ 4] = s01 + t00; lut[ 5] = s01 + t01; lut[ 6] = s01 + t10; lut[ 7] = s01 + t11;
        lut[ 8] = s10 + t00; lut[ 9] = s10 + t01; lut[10] = s10 + t10; lut[11] = s10 + t11;
        lut[12] = s11 + t00; lut[13] = s11 + t01; lut[14] = s11 + t10; lut[15] = s11 + t11;
    }

    const int64_t base_lo_prior = common_lo_q16 - kCtrlLog2MCeilQ16[p.rate];
    const int64_t base_hi_prior = common_hi_q16 - kCtrlLog2MFloorQ16[p.rate];

    uint32_t M = 0u;
    for (uint32_t kind = 0u; kind < 3u; ++kind) {
        uint64_t kh = base_cw_hi;
        uint64_t kl = base_cw_lo;
        if ((kind & 1u) != 0u) { kh ^= diff_cw_hi[0]; kl ^= diff_cw_lo[0]; }
        if ((kind & 2u) != 0u) { kh ^= diff_cw_hi[1]; kl ^= diff_cw_lo[1]; }

        for (uint32_t rv = 0u; rv <= 4u - p.rate; ++rv) {
            uint64_t rvh = kh;
            uint64_t rvl = kl;
            if ((rv & 1u) != 0u) { rvh ^= diff_cw_hi[2]; rvl ^= diff_cw_lo[2]; }
            if ((rv & 2u) != 0u) { rvh ^= diff_cw_hi[3]; rvl ^= diff_cw_lo[3]; }
            if ((rv & 4u) != 0u) { rvh ^= diff_cw_hi[4]; rvl ^= diff_cw_lo[4]; }

            for (uint32_t rep = 0u; rep < 4u; ++rep) {
                uint64_t fh = rvh;
                uint64_t fl = rvl;
                if ((rep & 1u) != 0u) { fh ^= diff_cw_hi[5]; fl ^= diff_cw_lo[5]; }
                if ((rep & 2u) != 0u) { fh ^= diff_cw_hi[6]; fl ^= diff_cw_lo[6]; }

                bobcat_round_t &r = ws->legal_rounds[M];
                r.kind = kind;
                r.rv = rv;
                r.repeat = rep;
                r.session = p.session;
                r.sequence = p.sequence;
                r.k = p.k;
                r.rate = p.rate;
                ws->legal_cw_hi[M] = fh;
                ws->legal_cw_lo[M] = fl;

                const int64_t dis_q8 = static_cast<int64_t>(
                    ws->ctrl_nib_dis_lut[ 0][(fh >> 60u) & 0xFu] + ws->ctrl_nib_dis_lut[ 1][(fh >> 56u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[ 2][(fh >> 52u) & 0xFu] + ws->ctrl_nib_dis_lut[ 3][(fh >> 48u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[ 4][(fh >> 44u) & 0xFu] + ws->ctrl_nib_dis_lut[ 5][(fh >> 40u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[ 6][(fh >> 36u) & 0xFu] + ws->ctrl_nib_dis_lut[ 7][(fh >> 32u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[ 8][(fh >> 28u) & 0xFu] + ws->ctrl_nib_dis_lut[ 9][(fh >> 24u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[10][(fh >> 20u) & 0xFu] + ws->ctrl_nib_dis_lut[11][(fh >> 16u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[12][(fh >> 12u) & 0xFu] + ws->ctrl_nib_dis_lut[13][(fh >>  8u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[14][(fh >>  4u) & 0xFu] + ws->ctrl_nib_dis_lut[15][ fh         & 0xFu] +
                    ws->ctrl_nib_dis_lut[16][(fl >> 60u) & 0xFu] + ws->ctrl_nib_dis_lut[17][(fl >> 56u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[18][(fl >> 52u) & 0xFu] + ws->ctrl_nib_dis_lut[19][(fl >> 48u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[20][(fl >> 44u) & 0xFu] + ws->ctrl_nib_dis_lut[21][(fl >> 40u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[22][(fl >> 36u) & 0xFu] + ws->ctrl_nib_dis_lut[23][(fl >> 32u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[24][(fl >> 28u) & 0xFu] + ws->ctrl_nib_dis_lut[25][(fl >> 24u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[26][(fl >> 20u) & 0xFu] + ws->ctrl_nib_dis_lut[27][(fl >> 16u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[28][(fl >> 12u) & 0xFu] + ws->ctrl_nib_dis_lut[29][(fl >>  8u) & 0xFu] +
                    ws->ctrl_nib_dis_lut[30][(fl >>  4u) & 0xFu] + ws->ctrl_nib_dis_lut[31][ fl         & 0xFu]);
                const int64_t dist_q16 = dis_q8 * int64_t{256};
                ws->legal_lo[M] = base_lo_prior - dist_q16;
                ws->legal_hi[M] = base_hi_prior - dist_q16;
                ws->legal_dis[M] = dis_q8;

                bool prop = !require_proposal;
                if (require_proposal) {
                    for (uint32_t pi = 0u; pi < ws->num_proposals; ++pi) {
                        if (ws->proposals[pi].cw_hi == fh && ws->proposals[pi].cw_lo == fl) {
                            prop = true;
                            break;
                        }
                    }
                }
                ws->legal_was_proposed[M] = prop;
                ws->legal_order[M] = M;
                ++M;
            }
        }
    }

    for (uint32_t i = 1u; i < M; ++i) {
        const uint32_t key = ws->legal_order[i];
        uint32_t pos = i;
        while (pos > 0u) {
            const uint32_t prev = ws->legal_order[pos - 1u];
            if (ws->legal_dis[prev] < ws->legal_dis[key] ||
                (ws->legal_dis[prev] == ws->legal_dis[key] &&
                 (ws->legal_cw_hi[prev] < ws->legal_cw_hi[key] ||
                  (ws->legal_cw_hi[prev] == ws->legal_cw_hi[key] &&
                   ws->legal_cw_lo[prev] <= ws->legal_cw_lo[key])))) {
                break;
            }
            ws->legal_order[pos] = prev;
            --pos;
        }
        ws->legal_order[pos] = key;
    }

    const uint32_t req_chk =
        BOBCAT_CHECK_CRC | BOBCAT_CHECK_SESSION | BOBCAT_CHECK_SYNTAX |
        BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE;
    const uint32_t sync_fail = sync_ok ? 0u : static_cast<uint32_t>(BOBCAT_CHECK_SYNC);

    for (uint32_t i = 0u; i < M; ++i) {
        const uint32_t idx = ws->legal_order[i];
        bobcat_candidate_t &c = ws->cand_list[i];
        c.log_mass_lo = ws->legal_lo[idx];
        c.log_mass_hi = ws->legal_hi[idx];
        c.index = i;
        c.checked = req_chk;
        c.failed = sync_fail;
        c.residual_rank = 56u;
    }

    *out_best_dis = ws->legal_dis[ws->legal_order[0]];
    *out_second_dis = (M >= 2u) ? ws->legal_dis[ws->legal_order[1]] : INT64_MAX;
    const bool tied = (M >= 2u && *out_best_dis == *out_second_dis);

    bobcat_verify_policy_t pol_eff = pol;
    pol_eff.required_checks |= req_chk;

    bobcat_evidence_t ev{};
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (tied ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u) |
               (pol_eff.tail_mode == BOBCAT_TAIL_ANALYTIC ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u);
    ev.omitted_hi = BOBCAT_LOG_ZERO;
    ev.reference_lo = ref_lo;

    const bobcat_status_t st = verify::evaluate_candidates(
        core_tbl, pol_eff, ev, ws->cand_list, M, { ws->verify_ws, sizeof(ws->verify_ws) }, out_vr,
        verify::with_encoded_llr_widths(
            verify::make_vara_hf_ctrl_cell_tag(p.control, p.rate),
            encoded_llr_widths),
        observed_ref_bits);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (out_vr->accepted != 1u || out_vr->winner >= M) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    const uint32_t win_orig = ws->legal_order[out_vr->winner];
    if (!ws->legal_was_proposed[win_orig]) {
        out_vr->accepted = 0u;
        out_vr->winner = BOBCAT_NO_INDEX;
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    store_be64_bytes(ws->legal_cw_hi[win_orig], ws->legal_cw16[win_orig]);
    store_be64_bytes(ws->legal_cw_lo[win_orig], ws->legal_cw16[win_orig] + 8u);
    *out_win_legal_idx = win_orig;
    return BOBCAT_OK;
}

// ============================================================================
// Bulk QC-LDPC & HARQ Decode Workspace & Engine
// ============================================================================

struct BulkCandidate {
    uint8_t payload[256];
    uint8_t mother_msb[1024];
    uint64_t pay_hash;
    int64_t disagree_q8;
    int64_t log_mass_lo;
    int64_t log_mass_hi;
    uint32_t changed_bits;
};

template <uint32_t K, uint32_t U = K - 80u, uint32_t Limbs = (4u * K) / 64u>
struct VaraAffineDiffTable {
    alignas(64) uint64_t rows[U][Limbs];
};

template <uint32_t K>
static consteval VaraAffineDiffTable<K> build_vara_affine_diff_table() noexcept {
    constexpr uint32_t U = K - 80u;
    constexpr uint32_t Z = K >> 3u;
    VaraAffineDiffTable<K> tbl{};

    for (uint32_t base_r = 0u; base_r < U; base_r += 64u) {
        const uint32_t batch = ((U - base_r) < 64u) ? (U - base_r) : 64u;
        uint64_t u_planes[K]{};
        for (uint32_t b = 0u; b < batch; ++b) {
            u_planes[48u + base_r + b] = (uint64_t{1} << b);
        }
        uint64_t reg[32]{};
        for (uint32_t i = 48u; i < K - 32u; ++i) {
            const uint64_t fb = reg[31] ^ u_planes[i];
            for (uint32_t p = 31u; p > 0u; --p) {
                reg[p] = reg[p - 1u];
            }
            reg[0] = 0ULL;
            for (uint32_t p = 0u; p < 32u; ++p) {
                if (((0x1EDC6F41u >> p) & 1u) != 0u) {
                    reg[p] ^= fb;
                }
            }
        }
        for (uint32_t b = 0u; b < 32u; ++b) {
            u_planes[K - 32u + b] = reg[31u - b];
        }

        uint64_t par_planes[24u * Z]{};
        for (uint32_t r = 0u; r < 24u; ++r) {
            const uint8_t *d = kQcSysOffsets[r >> 3u];
            const uint16_t *s = kQcShifts[r];
            const uint32_t b0 = ((r + d[0]) & 7u) * Z;
            const uint32_t b1 = ((r + d[1]) & 7u) * Z;
            const uint32_t b2 = ((r + d[2]) & 7u) * Z;
            const uint32_t s0 = s[0] % Z;
            const uint32_t s1 = s[1] % Z;
            const uint32_t s2 = s[2] % Z;
            for (uint32_t t = 0u; t < Z; ++t) {
                uint64_t val = (r > 0u) ? par_planes[(r - 1u) * Z + t] : 0ULL;
                val ^= u_planes[b0 + ((t + s0) % Z)];
                val ^= u_planes[b1 + ((t + s1) % Z)];
                val ^= u_planes[b2 + ((t + s2) % Z)];
                par_planes[r * Z + t] = val;
            }
        }

        for (uint32_t j = 48u; j < K; ++j) {
            uint64_t m = u_planes[j];
            for (uint32_t b = 0u; b < batch; ++b) {
                if (((m >> b) & 1ULL) != 0ULL) {
                    tbl.rows[base_r + b][j >> 6u] |= (uint64_t{1} << (j & 63u));
                }
            }
        }
        for (uint32_t sb = 0u; sb < 24u; ++sb) {
            const uint32_t r = kQcRowOrder[sb];
            for (uint32_t t = 0u; t < Z; ++t) {
                const uint32_t j = K + sb * Z + t;
                uint64_t m = par_planes[r * Z + t];
                for (uint32_t b = 0u; b < batch; ++b) {
                    if (((m >> b) & 1ULL) != 0ULL) {
                        tbl.rows[base_r + b][j >> 6u] |= (uint64_t{1} << (j & 63u));
                    }
                }
            }
        }
    }
    return tbl;
}

static constexpr auto kVaraDiff128 = build_vara_affine_diff_table<128u>();
static constexpr auto kVaraDiff256 = build_vara_affine_diff_table<256u>();

static void build_vara_diff_512_bitsliced(uint64_t out_rows[512][32]) noexcept {
    constexpr uint32_t K = 512u;
    constexpr uint32_t U = 432u;
    constexpr uint32_t Z = 64u;
    memset(out_rows, 0, U * 32u * sizeof(uint64_t));
    uint8_t row_to_sb[24]{};
    for (uint32_t sb = 0u; sb < 24u; ++sb) {
        row_to_sb[kQcRowOrder[sb]] = static_cast<uint8_t>(sb);
    }
    for (uint32_t base_r = 0u; base_r < U; base_r += 64u) {
        const uint32_t batch = ((U - base_r) < 64u) ? (U - base_r) : 64u;
        uint64_t u_planes[K]{};
        for (uint32_t b = 0u; b < batch; ++b) {
            u_planes[48u + base_r + b] = (uint64_t{1} << b);
        }
        uint64_t reg[32]{};
        for (uint32_t i = 48u; i < K - 32u; ++i) {
            const uint64_t fb = reg[31] ^ u_planes[i];
            for (uint32_t p = 31u; p > 0u; --p) {
                reg[p] = reg[p - 1u];
            }
            reg[0] = 0ULL;
            for (uint32_t p = 0u; p < 32u; ++p) {
                if (((0x1EDC6F41u >> p) & 1u) != 0u) {
                    reg[p] ^= fb;
                }
            }
        }
        for (uint32_t b = 0u; b < 32u; ++b) {
            u_planes[K - 32u + b] = reg[31u - b];
        }
        for (uint32_t j = 48u; j < K; ++j) {
            uint64_t m = u_planes[j];
            while (m != 0ULL) {
                const uint32_t b = ctz64(m);
                out_rows[base_r + b][j >> 6u] |= (uint64_t{1} << (j & 63u));
                m &= (m - 1ULL);
            }
        }
        uint64_t par_prev[Z]{};
        for (uint32_t r = 0u; r < 24u; ++r) {
            const uint8_t *d = kQcSysOffsets[r >> 3u];
            const uint16_t *s = kQcShifts[r];
            const uint32_t b0 = ((r + d[0]) & 7u) * Z;
            const uint32_t b1 = ((r + d[1]) & 7u) * Z;
            const uint32_t b2 = ((r + d[2]) & 7u) * Z;
            const uint32_t s0 = s[0] % Z;
            const uint32_t s1 = s[1] % Z;
            const uint32_t s2 = s[2] % Z;
            const uint32_t sb = row_to_sb[r];
            for (uint32_t t = 0u; t < Z; ++t) {
                uint64_t val = par_prev[t];
                val ^= u_planes[b0 + ((t + s0) % Z)];
                val ^= u_planes[b1 + ((t + s1) % Z)];
                val ^= u_planes[b2 + ((t + s2) % Z)];
                par_prev[t] = val;
                const uint32_t j = K + sb * Z + t;
                uint64_t m = val;
                while (m != 0ULL) {
                    const uint32_t b = ctz64(m);
                    out_rows[base_r + b][j >> 6u] |= (uint64_t{1} << (j & 63u));
                    m &= (m - 1ULL);
                }
            }
        }
    }
}

struct BulkPrefixGroup {
    uint64_t mask;
    int64_t dis_q8;
    uint32_t wt;
};

struct DisjointSuperCoord {
    uint16_t cols[3];
    uint8_t n_cols;
    uint8_t fixed_parity;
    uint16_t p_col0;
    uint16_t p_col1;
    uint8_t has_p_pair;
};

struct BulkDecodeWorkspace {
    alignas(64) int16_t bp_sys[2048];
    alignas(64) int16_t bp_par[24 * 256];
    alignas(64) int16_t rot_buf[3][256];
    alignas(64) int8_t bp_msgs[24][5][256];

    uint8_t u_bits[2048];
    uint8_t par_by_row[24 * 256];
    uint8_t p_serial[3 * 2048];
    uint8_t uk_bytes[256];
    uint8_t tmp_pay[256];
    uint8_t tmp_mother[1024];

    // k=128 48-D affine OSD-2 rescue & word-packed candidate scratch
    alignas(64) uint64_t osd_g_sys[48][8];
    alignas(64) uint64_t osd_u_mat[48][2];
    uint16_t osd_piv_col[48];
    uint16_t osd_col_order[512];
    int64_t osd_prop_rel[512];
    uint64_t hard_mother_msb_u64[128];
    uint64_t visited_mother_msb_u64[128];
    uint8_t prev_u_bits[2048];
    alignas(64) int16_t prev_bp_sys[2048];
    alignas(64) int16_t prev_bp_par[24 * 256];
    alignas(64) int8_t prev_bp_msgs[24][5][256];

    // Analytic prefix-tree & MRIP scratch (kept in arena so .su <= 512 B!)
    int64_t suf_exact_q16[2049][6];
    int64_t suf_ge6_q16[2049];
    uint16_t non_piv_cols[8192];
    int32_t non_piv_mu[8192];
    int32_t dual_err_rem[8192];
    int32_t dual_clean_rem[8192];
    int32_t eff_sums[8192];
    uint8_t payload_grouped[2048];
    BulkPrefixGroup pfx_groups[64];
    BulkPrefixGroup pfx_nxt_groups[64];
    DisjointSuperCoord super_coords[2048];
    alignas(64) uint64_t mrip_rows[512][32];
    uint16_t mrip_piv_cols[2048];
    uint16_t mrip_col_ord[2048];
    uint8_t mrip_zero_u[512];
    uint8_t mrip_unit_u[512];
    uint8_t mrip_base_par_row[24 * 64];
    uint8_t mrip_base_p_ser[3 * 512];

    BulkCandidate cands[64];
    uint32_t num_cands;
    bobcat_candidate_t verify_list[64];
    alignas(64) uint8_t verify_ws[8192];
};

static_assert(
    sizeof(BulkDecodeWorkspace) + 512u + static_cast<size_t>(32u * 2048u) + 65536u <= kVaraWorkspaceBytes,
    "kVaraWorkspaceBytes must cover BulkDecodeWorkspace (incl. BP snapshots) + k=2048 planned state + headroom");

static inline int16_t quantize_harq_sum_to_bp(int32_t sum_q8, uint32_t visits) noexcept {
    if (visits == 0u || sum_q8 == 0) {
        return 0;
    }
    const bool neg = (sum_q8 < 0);
    const uint64_t mag = static_cast<uint64_t>(neg ? -static_cast<int64_t>(sum_q8) : static_cast<int64_t>(sum_q8));
    uint64_t q = (mag + 15ULL + ((mag >> 5u) & 1ULL)) >> 5u;
    if (q > 127ULL) {
        q = 127ULL;
    }
    return static_cast<int16_t>(neg ? -static_cast<int32_t>(q) : static_cast<int32_t>(q));
}

static void insert_bulk_candidate(
    BulkDecodeWorkspace *ws,
    const VaraKernelTable &vk,
    const bobcat_vara_state_t &st,
    const uint8_t *u_bits,
    int64_t *inout_best_dis,
    int64_t *inout_second_dis) noexcept {
    const uint32_t k = st.k;
    const uint32_t payload_bytes = (k - 80u) >> 3u;
    uint8_t *pay = ws->tmp_pay;
    memset(pay, 0, payload_bytes);
    for (uint32_t i = 0u; i < k - 80u; ++i) {
        if (u_bits[48u + i] != 0u) {
            bit_set_msb(pay, i, 1u);
        }
    }
    uint64_t ph = 14695981039346656037ULL;
    for (uint32_t i = 0u; i < payload_bytes; ++i) {
        ph ^= static_cast<uint64_t>(pay[i]);
        ph *= 1099511628211ULL;
    }
    for (uint32_t c = 0u; c < ws->num_cands; ++c) {
        if (ws->cands[c].pay_hash == ph && memcmp(ws->cands[c].payload, pay, payload_bytes) == 0) {
            return;
        }
    }

    qc_encode_mother_bits(u_bits, k, ws->par_by_row, ws->p_serial);
    const uint32_t mother_bits = 4u * k;
    const uint32_t mother_bytes = mother_bits >> 3u;
    const uint32_t mother_words = mother_bytes >> 3u;

    uint8_t *tmp_mother = ws->tmp_mother;
    memset(tmp_mother, 0, mother_bytes);
    for (uint32_t i = 0u; i < k; ++i) {
        if (u_bits[i] != 0u) {
            bit_set_msb(tmp_mother, i, 1u);
        }
    }
    for (uint32_t i = 0u; i < 3u * k; ++i) {
        if (ws->p_serial[i] != 0u) {
            bit_set_msb(tmp_mother, k + i, 1u);
        }
    }

    const int32_t *sums = state_llr_sums_ro(&st);
    const int64_t dot = vk.dot_codeword_llr_q8(tmp_mother, sums, mother_bits);
    const int64_t dis_q8 = (st.abs_llr_sum_q8 - dot) / 2;

    if (dis_q8 < *inout_best_dis) {
        *inout_second_dis = *inout_best_dis;
        *inout_best_dis = dis_q8;
    } else if (dis_q8 < *inout_second_dis) {
        *inout_second_dis = dis_q8;
    }

    uint32_t changed = 0u;
    for (uint32_t w = 0u; w < mother_words; ++w) {
        uint64_t cw_w = 0ULL;
        memcpy(&cw_w, tmp_mother + 8u * w, sizeof(uint64_t));
        changed += static_cast<uint32_t>(
            popcount64((cw_w ^ ws->hard_mother_msb_u64[w]) & ws->visited_mother_msb_u64[w]));
    }

    const int64_t prior_q16 = static_cast<int64_t>(k - 80u) * int64_t{65536};
    const int64_t dist_q16 = dis_q8 * int64_t{256};
    const int64_t lo = st.common_lo_sum_q16 - dist_q16 - prior_q16;
    const int64_t hi = st.common_hi_sum_q16 - dist_q16 - prior_q16;

    uint32_t slot = ws->num_cands;
    if (slot < 64u) {
        ++ws->num_cands;
    } else {
        uint32_t worst = 0u;
        for (uint32_t i = 1u; i < 64u; ++i) {
            if (ws->cands[i].disagree_q8 > ws->cands[worst].disagree_q8 ||
                (ws->cands[i].disagree_q8 == ws->cands[worst].disagree_q8 &&
                 memcmp(ws->cands[i].mother_msb, ws->cands[worst].mother_msb, mother_bytes) > 0)) {
                worst = i;
            }
        }
        if (dis_q8 > ws->cands[worst].disagree_q8 ||
            (dis_q8 == ws->cands[worst].disagree_q8 &&
             memcmp(tmp_mother, ws->cands[worst].mother_msb, mother_bytes) >= 0)) {
            return;
        }
        slot = worst;
    }

    BulkCandidate &dst = ws->cands[slot];
    memcpy(dst.payload, pay, payload_bytes);
    memcpy(dst.mother_msb, tmp_mother, mother_bytes);
    dst.pay_hash = ph;
    dst.disagree_q8 = dis_q8;
    dst.log_mass_lo = lo;
    dst.log_mass_hi = hi;
    dst.changed_bits = changed;
}

static bool test_uk_header_and_crc32(
    BulkDecodeWorkspace *ws,
    const uint8_t expected_h48[6],
    uint32_t k) noexcept {
    memset(ws->uk_bytes, 0, k >> 3u);
    for (uint32_t i = 0u; i < k; ++i) {
        if (ws->u_bits[i] != 0u) {
            bit_set_msb(ws->uk_bytes, i, 1u);
        }
    }
    if (memcmp(ws->uk_bytes, expected_h48, 6u) != 0) {
        return false;
    }
    const uint32_t exp_crc = crc32c_msb(ws->uk_bytes, k - 32u);
    const uint32_t off = (k - 32u) >> 3u;
    const uint32_t got_crc =
        (static_cast<uint32_t>(ws->uk_bytes[off]) << 24u) |
        (static_cast<uint32_t>(ws->uk_bytes[off + 1u]) << 16u) |
        (static_cast<uint32_t>(ws->uk_bytes[off + 2u]) << 8u) |
        static_cast<uint32_t>(ws->uk_bytes[off + 3u]);
    return (exp_crc == got_crc);
}

static int64_t eval_bulk_prefix_tree(
    BulkDecodeWorkspace *ws,
    const bobcat_vara_state_t &st,
    const int32_t *sums,
    const uint16_t *free_cols,
    uint32_t num_free,
    const uint16_t *non_piv_cols,
    uint32_t num_non_piv,
    int64_t fixed_dis_lb_q8,
    bool skip_w1) noexcept {
    const uint32_t u = st.k - 80u;
    const uint32_t L = ws->num_cands;
    const uint8_t *ref_mother = ws->cands[0].mother_msb;

    auto coord_dis_lb = [&](uint32_t j, uint32_t b) noexcept -> int64_t {
        const int64_t sj = static_cast<int64_t>(sums[j]);
        return (b == 0u) ? ((sj < 0) ? -sj : 0) : ((sj > 0) ? sj : 0);
    };

    // Sort non-pivot magnitudes ascending for CRC-32C d_min >= 6 (n <= 2000) triangle inequality
    uint32_t e_K = 0u;
    int64_t ref_dis_K_q8 = 0;
    for (uint32_t t = 0u; t < num_non_piv; ++t) {
        const uint16_t q = non_piv_cols[t];
        const int32_t sq = sums[q];
        const int32_t mq = (sq < 0) ? -sq : sq;
        ws->non_piv_mu[t] = mq;
        const uint32_t hq = (sq < 0) ? 1u : 0u;
        if (bit_get_msb(ref_mother, q) != hq) {
            ++e_K;
            ref_dis_K_q8 += mq;
        }
    }
    for (uint32_t i = 1u; i < num_non_piv; ++i) {
        const int32_t key = ws->non_piv_mu[i];
        uint32_t pos = i;
        while (pos > 0u && ws->non_piv_mu[pos - 1u] > key) {
            ws->non_piv_mu[pos] = ws->non_piv_mu[pos - 1u];
            --pos;
        }
        ws->non_piv_mu[pos] = key;
    }

    int64_t phi_K_q8[7] = {};
    phi_K_q8[0] = ref_dis_K_q8;
    for (uint32_t w = 1u; w <= 5u; ++w) {
        const uint32_t req = (6u > w + e_K) ? (6u - w - e_K) : 0u;
        int64_t sum_mu = 0;
        for (uint32_t t = 0u; t < req && t < num_non_piv; ++t) {
            sum_mu += ws->non_piv_mu[t];
        }
        phi_K_q8[w] = sum_mu;
    }

    auto add_log_q16 = [](int64_t f, int64_t s_val) noexcept -> int64_t {
        return (s_val == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (f + s_val);
    };

    ws->suf_exact_q16[num_free][0] = 0;
    for (uint32_t k = 1u; k < 6u; ++k) ws->suf_exact_q16[num_free][k] = BOBCAT_LOG_ZERO;
    ws->suf_ge6_q16[num_free] = BOBCAT_LOG_ZERO;

    for (uint32_t r = num_free; r > 0u; ) {
        --r;
        const uint32_t col = free_cols[r];
        const int64_t d0 = coord_dis_lb(col, 0u);
        const int64_t d1 = coord_dis_lb(col, 1u);
        const uint32_t rb = bit_get_msb(ref_mother, col);
        const int64_t f_same = -((rb == 0u) ? d0 : d1) * int64_t{256};
        const int64_t f_diff = -((rb == 0u) ? d1 : d0) * int64_t{256};

        ws->suf_exact_q16[r][0] = add_log_q16(f_same, ws->suf_exact_q16[r + 1u][0]);
        for (uint32_t k = 1u; k < 6u; ++k) {
            ws->suf_exact_q16[r][k] = verify::logadd_hi_q16(
                add_log_q16(f_same, ws->suf_exact_q16[r + 1u][k]),
                add_log_q16(f_diff, ws->suf_exact_q16[r + 1u][k - 1u]));
        }
        const int64_t prev_ge5 = verify::logadd_hi_q16(ws->suf_exact_q16[r + 1u][5], ws->suf_ge6_q16[r + 1u]);
        ws->suf_ge6_q16[r] = verify::logadd_hi_q16(
            add_log_q16(f_same, ws->suf_ge6_q16[r + 1u]),
            add_log_q16(f_diff, prev_ge5));
    }

    const int64_t base_hi = st.common_hi_sum_q16 -
                            fixed_dis_lb_q8 * int64_t{256} -
                            static_cast<int64_t>(u) * int64_t{65536};

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    auto emit_subtree = [&](int64_t pfx_dis_q8, uint32_t pfx_wt, uint32_t next_r) noexcept {
        const uint32_t cap_wt = (pfx_wt > 6u) ? 6u : pfx_wt;
        for (uint32_t dw = 0u; cap_wt + dw < 6u; ++dw) {
            const uint32_t W = cap_wt + dw;
            if (skip_w1 && W <= 1u) {
                continue;
            }
            const int64_t sv = ws->suf_exact_q16[next_r][dw];
            if (sv != BOBCAT_LOG_ZERO) {
                omitted_hi = verify::logadd_hi_q16(
                    omitted_hi, base_hi - (pfx_dis_q8 + phi_K_q8[W]) * int64_t{256} + sv);
            }
        }
        int64_t ge_tail = ws->suf_ge6_q16[next_r];
        for (uint32_t dw = 6u - cap_wt; dw < 6u; ++dw) {
            ge_tail = verify::logadd_hi_q16(ge_tail, ws->suf_exact_q16[next_r][dw]);
        }
        if (ge_tail != BOBCAT_LOG_ZERO) {
            omitted_hi = verify::logadd_hi_q16(omitted_hi, base_hi - pfx_dis_q8 * int64_t{256} + ge_tail);
        }
    };

    ws->pfx_groups[0].mask = (L == 64u) ? ~uint64_t{0} : ((uint64_t{1} << L) - 1ULL);
    ws->pfx_groups[0].dis_q8 = 0;
    ws->pfx_groups[0].wt = 0u;
    uint32_t ng = 1u;

    for (uint32_t r = 0u; r < num_free; ++r) {
        const uint32_t col = free_cols[r];
        const int64_t d0 = coord_dis_lb(col, 0u);
        const int64_t d1 = coord_dis_lb(col, 1u);
        const uint32_t rb = bit_get_msb(ref_mother, col);
        uint64_t bit1_mask = 0ULL;
        for (uint32_t c = 0u; c < L; ++c) {
            if (bit_get_msb(ws->cands[c].mother_msb, col) != 0u) {
                bit1_mask |= (uint64_t{1} << c);
            }
        }
        uint32_t nxt_ng = 0u;
        for (uint32_t g = 0u; g < ng; ++g) {
            const uint64_t m = ws->pfx_groups[g].mask;
            const uint64_t m1 = m & bit1_mask;
            const uint64_t m0 = m & ~bit1_mask;
            const uint32_t w0 = (ws->pfx_groups[g].wt + (rb != 0u ? 1u : 0u) > 6u)
                ? 6u : (ws->pfx_groups[g].wt + (rb != 0u ? 1u : 0u));
            const uint32_t w1 = (ws->pfx_groups[g].wt + (rb != 1u ? 1u : 0u) > 6u)
                ? 6u : (ws->pfx_groups[g].wt + (rb != 1u ? 1u : 0u));

            if (m0 == 0ULL) {
                emit_subtree(ws->pfx_groups[g].dis_q8 + d0, w0, r + 1u);
            } else {
                ws->pfx_nxt_groups[nxt_ng++] = { m0, ws->pfx_groups[g].dis_q8 + d0, w0 };
            }

            if (m1 == 0ULL) {
                emit_subtree(ws->pfx_groups[g].dis_q8 + d1, w1, r + 1u);
            } else {
                ws->pfx_nxt_groups[nxt_ng++] = { m1, ws->pfx_groups[g].dis_q8 + d1, w1 };
            }
        }
        for (uint32_t g = 0u; g < nxt_ng; ++g) {
            ws->pfx_groups[g] = ws->pfx_nxt_groups[g];
        }
        ng = nxt_ng;
    }
    return omitted_hi;
}

static int64_t eval_disjoint_super_tree_hi(
    BulkDecodeWorkspace *ws,
    const bobcat_vara_state_t &st,
    const int32_t *eff_sums,
    const uint8_t exp_h48[6],
    int64_t fixed_dis_lb_q8,
    uint32_t row_a,
    uint32_t row_b) noexcept {
    const uint32_t k = st.k;
    const uint32_t Z = k >> 3u;
    const uint32_t u = k - 80u;
    const uint32_t n_obs = k + st.max_parity_len;
    const uint32_t L = ws->num_cands;
    const uint8_t *ref_m = ws->cands[0].mother_msb;

    uint8_t row_to_sb[24];
    for (uint32_t sb = 0u; sb < 24u; ++sb) {
        row_to_sb[kQcRowOrder[sb]] = static_cast<uint8_t>(sb);
    }

    memset(ws->payload_grouped, 0, k);
    DisjointSuperCoord *groups = ws->super_coords;
    uint32_t n_groups = 0u;

    auto try_add_check_row = [&](uint32_t r) noexcept {
        const uint32_t p_cur_base = k + static_cast<uint32_t>(row_to_sb[r]) * Z;
        const uint32_t p_prv_base = k + static_cast<uint32_t>(row_to_sb[r - 1u]) * Z;
        if (p_cur_base + Z > n_obs || p_prv_base + Z > n_obs) {
            return;
        }
        const uint8_t *d = kQcSysOffsets[r >> 3u];
        const uint16_t *sh = kQcShifts[r];
        const uint32_t b0 = ((r + d[0]) & 7u) * Z;
        const uint32_t b1 = ((r + d[1]) & 7u) * Z;
        const uint32_t b2 = ((r + d[2]) & 7u) * Z;
        if (b0 + Z > k - 32u || b1 + Z > k - 32u || b2 + Z > k - 32u) {
            return;
        }
        const uint32_t s0 = sh[0] % Z;
        const uint32_t s1 = sh[1] % Z;
        const uint32_t s2 = sh[2] % Z;
        for (uint32_t t = 0u; t < Z; ++t) {
            const uint32_t idx[3] = {
                b0 + ((t + s0) % Z),
                b1 + ((t + s1) % Z),
                b2 + ((t + s2) % Z)
            };
            DisjointSuperCoord g{};
            g.n_cols = 0u;
            g.fixed_parity = 0u;
            for (uint32_t m = 0u; m < 3u; ++m) {
                if (idx[m] < 48u) {
                    g.fixed_parity ^= static_cast<uint8_t>(bit_get_msb(exp_h48, idx[m]));
                } else {
                    g.cols[g.n_cols++] = static_cast<uint16_t>(idx[m]);
                    ws->payload_grouped[idx[m]] = 1u;
                }
            }
            if (g.n_cols > 0u) {
                g.p_col0 = static_cast<uint16_t>(p_prv_base + t);
                g.p_col1 = static_cast<uint16_t>(p_cur_base + t);
                g.has_p_pair = 1u;
                groups[n_groups++] = g;
            }
        }
    };

    try_add_check_row(row_a);
    try_add_check_row(row_b);

    for (uint32_t j = 48u; j < k - 32u; ++j) {
        if (ws->payload_grouped[j] == 0u) {
            DisjointSuperCoord g{};
            g.cols[0] = static_cast<uint16_t>(j);
            g.n_cols = 1u;
            g.fixed_parity = 0u;
            g.has_p_pair = 0u;
            groups[n_groups++] = g;
        }
    }

    auto c_dis = [&](uint32_t j, uint32_t b) noexcept -> int64_t {
        const int64_t sj = eff_sums[j];
        return (b == 0u) ? ((sj < 0) ? -sj : 0) : ((sj > 0) ? sj : 0);
    };

    // CRC-32C non-pivot [k-32 .. k-1] d_min >= 6 triangle-inequality table (disjoint from {p0,p1,p4,p5})
    uint32_t e_K = 0u;
    int64_t ref_dis_K_q8 = 0;
    for (uint32_t b = 0u; b < 32u; ++b) {
        const uint32_t q = k - 32u + b;
        const int32_t sq = eff_sums[q];
        const int32_t mq = (sq < 0) ? -sq : sq;
        ws->non_piv_mu[b] = mq;
        const uint32_t hq = (sq < 0) ? 1u : 0u;
        if (bit_get_msb(ref_m, q) != hq) {
            ++e_K;
            ref_dis_K_q8 += mq;
        }
    }
    for (uint32_t i = 1u; i < 32u; ++i) {
        const int32_t key = ws->non_piv_mu[i];
        uint32_t pos = i;
        while (pos > 0u && ws->non_piv_mu[pos - 1u] > key) {
            ws->non_piv_mu[pos] = ws->non_piv_mu[pos - 1u];
            --pos;
        }
        ws->non_piv_mu[pos] = key;
    }
    int64_t phi_K_q8[7] = {};
    phi_K_q8[0] = ref_dis_K_q8;
    for (uint32_t w = 1u; w <= 5u; ++w) {
        const uint32_t req = (6u > w + e_K) ? (6u - w - e_K) : 0u;
        int64_t sum_mu = 0;
        for (uint32_t t = 0u; t < req && t < 32u; ++t) sum_mu += ws->non_piv_mu[t];
        phi_K_q8[w] = sum_mu;
    }

    auto add_log_q16 = [](int64_t f, int64_t sv) noexcept -> int64_t {
        return (sv == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (f + sv);
    };

    ws->suf_exact_q16[n_groups][0] = 0;
    for (uint32_t w = 1u; w < 6u; ++w) ws->suf_exact_q16[n_groups][w] = BOBCAT_LOG_ZERO;
    ws->suf_ge6_q16[n_groups] = BOBCAT_LOG_ZERO;

    for (uint32_t gi = n_groups; gi > 0u; ) {
        --gi;
        const DisjointSuperCoord &g = groups[gi];
        int64_t p_cost[2] = { 0, 0 };
        if (g.has_p_pair != 0u) {
            const int64_t d00 = c_dis(g.p_col0, 0u) + c_dis(g.p_col1, 0u);
            const int64_t d11 = c_dis(g.p_col0, 1u) + c_dis(g.p_col1, 1u);
            const int64_t d01 = c_dis(g.p_col0, 0u) + c_dis(g.p_col1, 1u);
            const int64_t d10 = c_dis(g.p_col0, 1u) + c_dis(g.p_col1, 0u);
            p_cost[0] = (d00 < d11) ? d00 : d11;
            p_cost[1] = (d01 < d10) ? d01 : d10;
        }
        int64_t nxt_ex[6];
        for (uint32_t w = 0u; w < 6u; ++w) nxt_ex[w] = BOBCAT_LOG_ZERO;
        int64_t nxt_ge6 = BOBCAT_LOG_ZERO;

        const uint32_t n_assn = 1u << g.n_cols;
        for (uint32_t a = 0u; a < n_assn; ++a) {
            uint32_t dw = 0u;
            uint32_t par = g.fixed_parity;
            int64_t dis_a = 0;
            for (uint32_t m = 0u; m < g.n_cols; ++m) {
                const uint32_t bit = (a >> m) & 1u;
                par ^= bit;
                dis_a += c_dis(g.cols[m], bit);
                if (bit != bit_get_msb(ref_m, g.cols[m])) ++dw;
            }
            dis_a += p_cost[par & 1u];
            const int64_t f_a = -dis_a * int64_t{256};

            for (uint32_t w = 0u; w < 6u; ++w) {
                const int64_t prev = ws->suf_exact_q16[gi + 1u][w];
                if (prev == BOBCAT_LOG_ZERO) continue;
                if (w + dw < 6u) {
                    nxt_ex[w + dw] = verify::logadd_hi_q16(nxt_ex[w + dw], f_a + prev);
                } else {
                    nxt_ge6 = verify::logadd_hi_q16(nxt_ge6, f_a + prev);
                }
            }
            if (ws->suf_ge6_q16[gi + 1u] != BOBCAT_LOG_ZERO) {
                nxt_ge6 = verify::logadd_hi_q16(nxt_ge6, add_log_q16(f_a, ws->suf_ge6_q16[gi + 1u]));
            }
        }
        for (uint32_t w = 0u; w < 6u; ++w) ws->suf_exact_q16[gi][w] = nxt_ex[w];
        ws->suf_ge6_q16[gi] = nxt_ge6;
    }

    const int64_t base_hi = st.common_hi_sum_q16 -
                            fixed_dis_lb_q8 * int64_t{256} -
                            static_cast<int64_t>(u) * int64_t{65536};
    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    auto emit_sub = [&](int64_t pfx_dis_q8, uint32_t pfx_wt, uint32_t next_gi) noexcept {
        const uint32_t cap_wt = (pfx_wt > 6u) ? 6u : pfx_wt;
        for (uint32_t dw = 0u; cap_wt + dw < 6u; ++dw) {
            const int64_t sv = ws->suf_exact_q16[next_gi][dw];
            if (sv != BOBCAT_LOG_ZERO) {
                const uint32_t W = cap_wt + dw;
                omitted_hi = verify::logadd_hi_q16(
                    omitted_hi, base_hi - (pfx_dis_q8 + phi_K_q8[W]) * int64_t{256} + sv);
            }
        }
        int64_t ge_tail = ws->suf_ge6_q16[next_gi];
        for (uint32_t dw = 6u - cap_wt; dw < 6u; ++dw) {
            ge_tail = verify::logadd_hi_q16(ge_tail, ws->suf_exact_q16[next_gi][dw]);
        }
        if (ge_tail != BOBCAT_LOG_ZERO) {
            omitted_hi = verify::logadd_hi_q16(omitted_hi, base_hi - pfx_dis_q8 * int64_t{256} + ge_tail);
        }
    };

    ws->pfx_groups[0] = { (L == 64u) ? ~uint64_t{0} : ((uint64_t{1} << L) - 1ULL), 0, 0u };
    uint32_t ng = 1u;

    for (uint32_t gi = 0u; gi < n_groups; ++gi) {
        const DisjointSuperCoord &g = groups[gi];
        int64_t p_cost[2] = { 0, 0 };
        if (g.has_p_pair != 0u) {
            const int64_t d00 = c_dis(g.p_col0, 0u) + c_dis(g.p_col1, 0u);
            const int64_t d11 = c_dis(g.p_col0, 1u) + c_dis(g.p_col1, 1u);
            const int64_t d01 = c_dis(g.p_col0, 0u) + c_dis(g.p_col1, 1u);
            const int64_t d10 = c_dis(g.p_col0, 1u) + c_dis(g.p_col1, 0u);
            p_cost[0] = (d00 < d11) ? d00 : d11;
            p_cost[1] = (d01 < d10) ? d01 : d10;
        }
        const uint32_t n_assn = 1u << g.n_cols;
        uint64_t assn_mask[8] = {};
        for (uint32_t c = 0u; c < L; ++c) {
            uint32_t ca = 0u;
            for (uint32_t m = 0u; m < g.n_cols; ++m) {
                ca |= (bit_get_msb(ws->cands[c].mother_msb, g.cols[m]) << m);
            }
            assn_mask[ca] |= (uint64_t{1} << c);
        }
        uint32_t nxt_ng = 0u;
        for (uint32_t pg = 0u; pg < ng; ++pg) {
            const uint64_t pm = ws->pfx_groups[pg].mask;
            for (uint32_t a = 0u; a < n_assn; ++a) {
                uint32_t dw = 0u;
                uint32_t par = g.fixed_parity;
                int64_t dis_a = 0;
                for (uint32_t m = 0u; m < g.n_cols; ++m) {
                    const uint32_t bit = (a >> m) & 1u;
                    par ^= bit;
                    dis_a += c_dis(g.cols[m], bit);
                    if (bit != bit_get_msb(ref_m, g.cols[m])) ++dw;
                }
                dis_a += p_cost[par & 1u];
                const uint32_t nw = (ws->pfx_groups[pg].wt + dw > 6u) ? 6u : (ws->pfx_groups[pg].wt + dw);
                const uint64_t cm = pm & assn_mask[a];
                if (cm == 0ULL) {
                    emit_sub(ws->pfx_groups[pg].dis_q8 + dis_a, nw, gi + 1u);
                } else {
                    ws->pfx_nxt_groups[nxt_ng++] = { cm, ws->pfx_groups[pg].dis_q8 + dis_a, nw };
                }
            }
        }
        for (uint32_t pg = 0u; pg < nxt_ng; ++pg) {
            ws->pfx_groups[pg] = ws->pfx_nxt_groups[pg];
        }
        ng = nxt_ng;
    }
    return omitted_hi;
}

static int64_t compute_bulk_analytic_omitted_hi_q16(
    BulkDecodeWorkspace *ws,
    const bobcat_vara_state_t &st) noexcept {
    const uint32_t k = st.k;
    const uint32_t Z = k >> 3u;
    const uint32_t u = k - 80u;
    const uint32_t n_obs = k + st.max_parity_len;
    const int32_t *sums = state_llr_sums_ro(&st);
    const uint8_t *ref_m = ws->cands[0].mother_msb;

    // 1. Inductive Dual Parity-Check Reweighting across all active QC-LDPC checks:
    //    Neutralizes isolated bit errors against their clean check neighbors into dual_floor_q8!
    for (uint32_t j = 0u; j < n_obs; ++j) {
        const int32_t sj = sums[j];
        const int32_t mj = (sj < 0) ? -sj : sj;
        const uint32_t rb = bit_get_msb(ref_m, j);
        const bool is_err = (sj != 0) && ((rb == 0u && sj < 0) || (rb != 0u && sj > 0));
        ws->dual_err_rem[j] = is_err ? mj : 0;
        ws->dual_clean_rem[j] = is_err ? 0 : mj;
    }
    uint8_t row_to_sb[24];
    for (uint32_t sb = 0u; sb < 24u; ++sb) {
        row_to_sb[kQcRowOrder[sb]] = static_cast<uint8_t>(sb);
    }
    int64_t dual_floor_q8 = 0;
    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        const int32_t div_rem = static_cast<int32_t>(4u - pass);
        for (uint32_t r = 0u; r < 24u; ++r) {
            const uint32_t p_cur_base = k + static_cast<uint32_t>(row_to_sb[r]) * Z;
            if (p_cur_base + Z > n_obs) continue;
            const uint32_t p_prv_base = (r > 0u) ? (k + static_cast<uint32_t>(row_to_sb[r - 1u]) * Z) : 0u;
            if (r > 0u && p_prv_base + Z > n_obs) continue;

            const uint8_t *d = kQcSysOffsets[r >> 3u];
            const uint16_t *sh = kQcShifts[r];
            const uint32_t b0 = ((r + d[0]) & 7u) * Z;
            const uint32_t b1 = ((r + d[1]) & 7u) * Z;
            const uint32_t b2 = ((r + d[2]) & 7u) * Z;
            const uint32_t s0 = sh[0] % Z;
            const uint32_t s1 = sh[1] % Z;
            const uint32_t s2 = sh[2] % Z;

            for (uint32_t t = 0u; t < Z; ++t) {
                uint32_t vars[5];
                vars[0] = b0 + ((t + s0) % Z);
                vars[1] = b1 + ((t + s1) % Z);
                vars[2] = b2 + ((t + s2) % Z);
                vars[3] = p_cur_base + t;
                const uint32_t deg = (r > 0u) ? 5u : 4u;
                if (r > 0u) vars[4] = p_prv_base + t;

                uint32_t err_cnt = 0u, err_idx = 0u;
                int32_t min_clean = INT32_MAX;
                for (uint32_t m = 0u; m < deg; ++m) {
                    const uint32_t v = vars[m];
                    if (ws->dual_err_rem[v] > 0) {
                        ++err_cnt;
                        err_idx = v;
                    } else if (ws->dual_clean_rem[v] < min_clean) {
                        min_clean = ws->dual_clean_rem[v];
                    }
                }
                if (err_cnt == 1u && min_clean > 4) {
                    const int32_t cap_clean = min_clean / 4;
                    const int32_t target_share = (ws->dual_err_rem[err_idx] + div_rem - 1) / div_rem;
                    const int32_t alpha = (target_share < cap_clean) ? target_share : cap_clean;
                    dual_floor_q8 += alpha;
                    ws->dual_err_rem[err_idx] -= alpha;
                    for (uint32_t m = 0u; m < deg; ++m) {
                        const uint32_t v = vars[m];
                        if (v != err_idx) {
                            ws->dual_clean_rem[v] -= alpha;
                        }
                    }
                }
            }
        }
    }
    for (uint32_t j = 0u; j < n_obs; ++j) {
        const uint32_t rb = bit_get_msb(ref_m, j);
        if (ws->dual_err_rem[j] > 0) {
            ws->eff_sums[j] = (rb == 0u) ? -ws->dual_err_rem[j] : ws->dual_err_rem[j];
        } else if (ws->dual_clean_rem[j] > 0) {
            ws->eff_sums[j] = (rb == 0u) ? ws->dual_clean_rem[j] : -ws->dual_clean_rem[j];
        } else {
            ws->eff_sums[j] = 0;
        }
    }

    uint8_t exp_h48[6];
    pack_h48_bytes(BOBCAT_HF_DATA, st.session, st.sequence, st.lift_index, st.rate, 0u, 0u, exp_h48);
    int64_t h48_dis_lb = dual_floor_q8;
    for (uint32_t j = 0u; j < 48u; ++j) {
        const int64_t sj = static_cast<int64_t>(ws->eff_sums[j]);
        const uint32_t hb = bit_get_msb(exp_h48, j);
        h48_dis_lb += (hb == 0u) ? ((sj < 0) ? -sj : 0) : ((sj > 0) ? sj : 0);
    }

    int64_t sys_omitted_hi = eval_disjoint_super_tree_hi(ws, st, ws->eff_sums, exp_h48, h48_dis_lb, 1u, 5u);
    if (st.max_parity_len >= 13u * Z) {
        const int64_t alt_hi = eval_disjoint_super_tree_hi(ws, st, ws->eff_sums, exp_h48, h48_dis_lb, 8u, 12u);
        if (alt_hi < sys_omitted_hi) {
            sys_omitted_hi = alt_hi;
        }
    }

    const int64_t win_lo = ws->cands[0].log_mass_lo;
    const int64_t need_margin = static_cast<int64_t>(st.pinned_policy.odds_bits + 2u) * int64_t{65536};
    if (k <= 512u && (sys_omitted_hi != BOBCAT_LOG_ZERO) && (win_lo - sys_omitted_hi) < need_margin) {
        const uint32_t n_obs = k + st.max_parity_len;
        const uint32_t n_limbs = (n_obs + 63u) >> 6u;
        if (k == 128u) {
            for (uint32_t r = 0u; r < u; ++r) {
                memcpy(ws->mrip_rows[r], kVaraDiff128.rows[r], n_limbs * sizeof(uint64_t));
            }
        } else if (k == 256u) {
            for (uint32_t r = 0u; r < u; ++r) {
                memcpy(ws->mrip_rows[r], kVaraDiff256.rows[r], n_limbs * sizeof(uint64_t));
            }
        } else {
            build_vara_diff_512_bitsliced(ws->mrip_rows);
        }

        const uint32_t m_cand_cols = n_obs - 48u;
        for (uint32_t i = 0u; i < m_cand_cols; ++i) {
            ws->mrip_col_ord[i] = static_cast<uint16_t>(48u + i);
        }
        for (uint32_t i = 1u; i < m_cand_cols; ++i) {
            const uint16_t key = ws->mrip_col_ord[i];
            const int32_t sk = ws->eff_sums[key];
            const uint32_t mk = static_cast<uint32_t>(sk < 0 ? -sk : sk);
            uint32_t pos = i;
            while (pos > 0u) {
                const uint16_t prev = ws->mrip_col_ord[pos - 1u];
                const int32_t sp = ws->eff_sums[prev];
                const uint32_t mp = static_cast<uint32_t>(sp < 0 ? -sp : sp);
                if (mp > mk || (mp == mk && prev < key)) {
                    break;
                }
                ws->mrip_col_ord[pos] = prev;
                --pos;
            }
            ws->mrip_col_ord[pos] = key;
        }

        uint32_t rank = 0u;
        for (uint32_t idx = 0u; idx < m_cand_cols && rank < u; ++idx) {
            const uint16_t col = ws->mrip_col_ord[idx];
            const uint32_t limb = col >> 6u;
            const uint64_t bit = uint64_t{1} << (col & 63u);
            uint32_t piv = u;
            for (uint32_t r = rank; r < u; ++r) {
                if ((ws->mrip_rows[r][limb] & bit) != 0ULL) {
                    piv = r;
                    break;
                }
            }
            if (piv == u) {
                continue;
            }
            if (piv != rank) {
                for (uint32_t l = 0u; l < n_limbs; ++l) {
                    uint64_t tmp = ws->mrip_rows[rank][l];
                    ws->mrip_rows[rank][l] = ws->mrip_rows[piv][l];
                    ws->mrip_rows[piv][l] = tmp;
                }
            }
            // Full Gauss-Jordan RREF so mrip_rows[r] is the exact difference codeword for MRB flip r!
            for (uint32_t r = 0u; r < u; ++r) {
                if (r != rank && (ws->mrip_rows[r][limb] & bit) != 0ULL) {
                    for (uint32_t l = 0u; l < n_limbs; ++l) {
                        ws->mrip_rows[r][l] ^= ws->mrip_rows[rank][l];
                    }
                }
            }
            ws->mrip_piv_cols[rank++] = col;
        }
        if (rank == u) {
            // CRC-32C d_min >= 6 holds strictly on U_k [48 .. k-1], so wt_J + wt_{K cap U_k} >= wt_{U_k} >= 6!
            uint32_t n_np = 0u;
            for (uint32_t j = 48u; j < k; ++j) {
                bool piv_found = false;
                for (uint32_t r = 0u; r < u; ++r) {
                    if (ws->mrip_piv_cols[r] == j) {
                        piv_found = true;
                        break;
                    }
                }
                if (!piv_found) {
                    ws->non_piv_cols[n_np++] = static_cast<uint16_t>(j);
                }
            }

            // Evaluate W >= 2 via suffix DP, and evaluate all u single-MRB-flip neighbors (W == 1) EXACTLY across all n_obs bits!
            int64_t mrip_hi = eval_bulk_prefix_tree(
                ws, st, ws->eff_sums, ws->mrip_piv_cols, u, ws->non_piv_cols, n_np, h48_dis_lb, /*skip_w1=*/true);

            const uint8_t *ref_m = ws->cands[0].mother_msb;
            const int64_t base_full_hi = st.common_hi_sum_q16 - static_cast<int64_t>(u) * int64_t{65536};
            const uint32_t full_bytes = (n_obs + 7u) >> 3u;
            const uint32_t sys_bytes = k >> 3u;

            for (uint32_t r = 0u; r < u; ++r) {
                memcpy(ws->tmp_mother, ref_m, full_bytes);
                for (uint32_t j = 48u; j < n_obs; ++j) {
                    if (((ws->mrip_rows[r][j >> 6u] >> (j & 63u)) & 1ULL) != 0ULL) {
                        bit_set_msb(ws->tmp_mother, j, bit_get_msb(ws->tmp_mother, j) ^ 1u);
                    }
                }
                bool is_retained = false;
                for (uint32_t c = 1u; c < ws->num_cands; ++c) {
                    if (memcmp(ws->cands[c].mother_msb, ws->tmp_mother, sys_bytes) == 0) {
                        is_retained = true;
                        break;
                    }
                }
                if (!is_retained) {
                    int64_t dis_r = h48_dis_lb;
                    for (uint32_t j = 48u; j < n_obs; ++j) {
                        const int64_t sj = ws->eff_sums[j];
                        const uint32_t bj = bit_get_msb(ws->tmp_mother, j);
                        dis_r += (bj == 0u) ? ((sj < 0) ? -sj : 0) : ((sj > 0) ? sj : 0);
                    }
                    mrip_hi = verify::logadd_hi_q16(mrip_hi, base_full_hi - dis_r * int64_t{256});
                }
            }

            if (mrip_hi < sys_omitted_hi) {
                sys_omitted_hi = mrip_hi;
            }
        }
    }

    return sys_omitted_hi;
}

static void run_k128_osd2_rescue(
    BulkDecodeWorkspace *ws,
    const VaraKernelTable &vk,
    const bobcat_vara_state_t &st,
    const uint8_t expected_h48[6],
    int64_t *inout_best_dis,
    int64_t *inout_second_dis,
    uint32_t *inout_trials) noexcept {
    // B-23: Exact 48-D H48 + CRC-32C affine basis (1 + 48 + C(48,2) = 1,177 proposals, 7.0x fewer!)
    memset(ws->mrip_zero_u, 0, 128u);
    for (uint32_t j = 0u; j < 48u; ++j) {
        ws->mrip_zero_u[j] = static_cast<uint8_t>(bit_get_msb(expected_h48, j));
    }
    memset(ws->uk_bytes, 0, 16u);
    memcpy(ws->uk_bytes, expected_h48, 6u);
    const uint32_t c0 = crc32c_msb(ws->uk_bytes, 96u);
    for (uint32_t b = 0u; b < 32u; ++b) {
        ws->mrip_zero_u[96u + b] = static_cast<uint8_t>((c0 >> (31u - b)) & 1u);
    }
    qc_encode_mother_bits(ws->mrip_zero_u, 128u, ws->par_by_row, ws->p_serial);

    uint64_t orig_cw[8]{};
    for (uint32_t j = 0u; j < 128u; ++j) {
        if (ws->mrip_zero_u[j] != 0u) {
            orig_cw[j >> 6u] |= (uint64_t{1} << (j & 63u));
        }
    }
    for (uint32_t j = 0u; j < 384u; ++j) {
        if (ws->p_serial[j] != 0u) {
            const uint32_t mj = 128u + j;
            orig_cw[mj >> 6u] |= (uint64_t{1} << (mj & 63u));
        }
    }

    for (uint32_t r = 0u; r < 48u; ++r) {
        memcpy(ws->osd_g_sys[r], kVaraDiff128.rows[r], sizeof(ws->osd_g_sys[r]));
        ws->osd_u_mat[r][0] = kVaraDiff128.rows[r][0];
        ws->osd_u_mat[r][1] = kVaraDiff128.rows[r][1];
    }

    const int32_t *sums = state_llr_sums_ro(&st);
    const uint32_t *visits = state_visit_counts_ro(&st);
    const uint32_t n_obs = 128u + st.max_parity_len;
    const uint32_t n_cand = n_obs - 48u;

    for (uint32_t j = 48u; j < 128u; ++j) {
        const int64_t bpv = ws->bp_sys[j];
        const int64_t chv = sums[j];
        const uint64_t abp = static_cast<uint64_t>(bpv < 0 ? -bpv : bpv);
        const uint64_t ach = static_cast<uint64_t>(chv < 0 ? -chv : chv);
        ws->osd_prop_rel[j] = (visits[j] == 0u)
            ? -1LL
            : static_cast<int64_t>((abp << 32u) | (ach > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : ach));
    }
    for (uint32_t j = 0u; j < st.max_parity_len; ++j) {
        const uint32_t r = kQcRowOrder[j >> 4u];
        const uint32_t t = j & 15u;
        const int64_t bpv = ws->bp_par[r * 16u + t];
        const int64_t chv = sums[128u + j];
        const uint64_t abp = static_cast<uint64_t>(bpv < 0 ? -bpv : bpv);
        const uint64_t ach = static_cast<uint64_t>(chv < 0 ? -chv : chv);
        ws->osd_prop_rel[128u + j] = (visits[128u + j] == 0u)
            ? -1LL
            : static_cast<int64_t>((abp << 32u) | (ach > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : ach));
    }

    for (uint32_t idx = 0u; idx < n_cand; ++idx) {
        ws->osd_col_order[idx] = static_cast<uint16_t>(48u + idx);
    }
    for (uint32_t i = 1u; i < n_cand; ++i) {
        const uint16_t key = ws->osd_col_order[i];
        const int64_t rk = ws->osd_prop_rel[key];
        uint32_t pos = i;
        while (pos > 0u) {
            const uint16_t prev = ws->osd_col_order[pos - 1u];
            if (ws->osd_prop_rel[prev] > rk || (ws->osd_prop_rel[prev] == rk && prev < key)) {
                break;
            }
            ws->osd_col_order[pos] = prev;
            --pos;
        }
        ws->osd_col_order[pos] = key;
    }

    const uint32_t n_limbs = (n_obs + 63u) >> 6u;
    uint32_t rank = 0u;
    for (uint32_t ord = 0u; ord < n_cand && rank < 48u; ++ord) {
        const uint16_t col = ws->osd_col_order[ord];
        const uint32_t limb = col >> 6u;
        const uint64_t bit = uint64_t{1} << (col & 63u);
        uint32_t piv = 48u;
        for (uint32_t r = rank; r < 48u; ++r) {
            if ((ws->osd_g_sys[r][limb] & bit) != 0ULL) {
                piv = r;
                break;
            }
        }
        if (piv == 48u) continue;
        if (piv != rank) {
            for (uint32_t l = 0u; l < n_limbs; ++l) {
                uint64_t tmp = ws->osd_g_sys[rank][l];
                ws->osd_g_sys[rank][l] = ws->osd_g_sys[piv][l];
                ws->osd_g_sys[piv][l] = tmp;
            }
            for (uint32_t l = 0u; l < 2u; ++l) {
                uint64_t tmp = ws->osd_u_mat[rank][l];
                ws->osd_u_mat[rank][l] = ws->osd_u_mat[piv][l];
                ws->osd_u_mat[piv][l] = tmp;
            }
        }
        for (uint32_t r = 0u; r < 48u; ++r) {
            if (r != rank && (ws->osd_g_sys[r][limb] & bit) != 0ULL) {
                for (uint32_t l = 0u; l < n_limbs; ++l) ws->osd_g_sys[r][l] ^= ws->osd_g_sys[rank][l];
                for (uint32_t l = 0u; l < 2u; ++l) ws->osd_u_mat[r][l] ^= ws->osd_u_mat[rank][l];
            }
        }
        ws->osd_piv_col[rank++] = col;
    }

    uint64_t u0_0 = orig_cw[0], u0_1 = orig_cw[1];
    for (uint32_t r = 0u; r < rank; ++r) {
        const uint16_t col = ws->osd_piv_col[r];
        const uint32_t hb = (visits[col] != 0u && sums[col] < 0) ? 1u : 0u;
        const uint32_t orig_b = static_cast<uint32_t>((orig_cw[col >> 6u] >> (col & 63u)) & 1ULL);
        if ((hb ^ orig_b) != 0u) {
            u0_0 ^= ws->osd_u_mat[r][0];
            u0_1 ^= ws->osd_u_mat[r][1];
        }
    }

    auto try_u_limbs = [&](uint64_t u_lo, uint64_t u_hi) noexcept {
        ++(*inout_trials);
        for (uint32_t j = 0u; j < 64u; ++j) {
            ws->u_bits[j] = static_cast<uint8_t>((u_lo >> j) & 1ULL);
            ws->u_bits[64u + j] = static_cast<uint8_t>((u_hi >> j) & 1ULL);
        }
        if (test_uk_header_and_crc32(ws, expected_h48, 128u)) {
            insert_bulk_candidate(ws, vk, st, ws->u_bits, inout_best_dis, inout_second_dis);
        }
    };

    try_u_limbs(u0_0, u0_1);
    for (uint32_t i = 0u; i < rank; ++i) {
        try_u_limbs(u0_0 ^ ws->osd_u_mat[i][0], u0_1 ^ ws->osd_u_mat[i][1]);
    }
    for (uint32_t i = 1u; i < rank; ++i) {
        const uint64_t ui0 = u0_0 ^ ws->osd_u_mat[i][0];
        const uint64_t ui1 = u0_1 ^ ws->osd_u_mat[i][1];
        for (uint32_t j = 0u; j < i; ++j) {
            try_u_limbs(ui0 ^ ws->osd_u_mat[j][0], ui1 ^ ws->osd_u_mat[j][1]);
        }
    }
}

static bobcat_status_t run_bulk_decode_internal(
    const KernelTable &core_tbl,
    const VaraKernelTable &vk,
    const bobcat_vara_state_t &st,
    bobcat_rw_t workspace,
    bobcat_rw_t dst_payload,
    bobcat_soft_result_t *dst_report,
    bool stage_diag = true,
    ArenaCursor *opt_arena = nullptr) noexcept {
    ArenaCursor local_arena{};
    ArenaCursor *arena_ptr = opt_arena;
    if (arena_ptr == nullptr) {
        if (!ArenaCursor::init(&local_arena, workspace)) {
            return BOBCAT_ERR_INTERNAL;
        }
        arena_ptr = &local_arena;
    }
    BulkDecodeWorkspace *ws = arena_ptr->alloc_array<BulkDecodeWorkspace>(1u);
    if (ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const uint32_t k = st.k;
    const uint32_t Z = k >> 3u;
    const uint32_t active_rows = (st.max_parity_len <= k) ? 8u : ((st.max_parity_len <= 2u * k) ? 16u : 24u);
    const int32_t *sums = state_llr_sums_ro(&st);
    const uint32_t *visits = state_visit_counts_ro(&st);

    for (uint32_t j = 0u; j < k; ++j) {
        ws->bp_sys[j] = quantize_harq_sum_to_bp(sums[j], visits[j]);
    }
    for (uint32_t sb = 0u; sb < 24u; ++sb) {
        const uint32_t r = kQcRowOrder[sb];
        for (uint32_t t = 0u; t < Z; ++t) {
            const uint32_t midx = k + sb * Z + t;
            ws->bp_par[r * Z + t] = quantize_harq_sum_to_bp(sums[midx], visits[midx]);
        }
    }
    for (uint32_t r = 0u; r < active_rows; ++r) {
        for (uint32_t e = 0u; e < 5u; ++e) {
            memset(ws->bp_msgs[r][e], 0, Z);
        }
    }

    // Pre-pack hard_mother_msb_u64 & visited_mother_msb_u64 once per decode (B-13)
    const uint32_t mother_bits = 4u * k;
    const uint32_t mother_bytes = mother_bits >> 3u;
    memset(ws->tmp_mother, 0, mother_bytes);
    for (uint32_t j = 0u; j < mother_bits; ++j) {
        if (visits[j] != 0u && sums[j] < 0) {
            bit_set_msb(ws->tmp_mother, j, 1u);
        }
    }
    memcpy(ws->hard_mother_msb_u64, ws->tmp_mother, mother_bytes);
    memset(ws->tmp_mother, 0, mother_bytes);
    for (uint32_t j = 0u; j < mother_bits; ++j) {
        if (visits[j] != 0u) {
            bit_set_msb(ws->tmp_mother, j, 1u);
        }
    }
    memcpy(ws->visited_mother_msb_u64, ws->tmp_mother, mother_bytes);

    uint8_t exp_h48[6];
    pack_h48_bytes(BOBCAT_HF_DATA, st.session, st.sequence, st.lift_index, st.rate, 0u, 0u, exp_h48);

    ws->num_cands = 0u;
    int64_t best_dis = INT64_MAX;
    int64_t second_dis = INT64_MAX;
    uint32_t trials = 0u;
    uint32_t sweeps_done = 0u;

    auto check_current_hard_sys = [&]() noexcept -> bool {
        ++trials;
        for (uint32_t j = 0u; j < k; ++j) {
            ws->u_bits[j] = (ws->bp_sys[j] < 0) ? 1u : 0u;
        }
        if (test_uk_header_and_crc32(ws, exp_h48, k)) {
            insert_bulk_candidate(ws, vk, st, ws->u_bits, &best_dis, &second_dis);
            return true;
        }
        return false;
    };

    const uint32_t z_mask = Z - 1u;  // Z = k >> 3 is always power of two in {16, 32, 64, 128, 256}
    auto check_all_qc_parities = [&]() noexcept -> bool {
        for (uint32_t r = 0u; r < active_rows; ++r) {
            const uint8_t *d = kQcSysOffsets[r >> 3u];
            const uint16_t *s = kQcShifts[r];
            const uint32_t b0 = ((r + d[0]) & 7u) * Z;
            const uint32_t b1 = ((r + d[1]) & 7u) * Z;
            const uint32_t b2 = ((r + d[2]) & 7u) * Z;
            const uint32_t s0 = static_cast<uint32_t>(s[0]) & z_mask;
            const uint32_t s1 = static_cast<uint32_t>(s[1]) & z_mask;
            const uint32_t s2 = static_cast<uint32_t>(s[2]) & z_mask;
            const int16_t *p_cur = ws->bp_par + r * Z;
            const int16_t *p_prv = (r > 0u) ? (ws->bp_par + (r - 1u) * Z) : nullptr;
            const int16_t *sys0 = ws->bp_sys + b0;
            const int16_t *sys1 = ws->bp_sys + b1;
            const int16_t *sys2 = ws->bp_sys + b2;
            for (uint32_t t = 0u; t < Z; ++t) {
                int16_t x = p_cur[t];
                if (p_prv != nullptr) x = static_cast<int16_t>(x ^ p_prv[t]);
                x = static_cast<int16_t>(x ^ sys0[(t + s0) & z_mask]);
                x = static_cast<int16_t>(x ^ sys1[(t + s1) & z_mask]);
                x = static_cast<int16_t>(x ^ sys2[(t + s2) & z_mask]);
                if (x < 0) {
                    return false;
                }
            }
        }
        return true;
    };

    (void)check_current_hard_sys();
    bool prev_valid_and_qc = false;
    memset(ws->prev_u_bits, 0, k);

    for (uint32_t sweep = 1u; sweep <= 25u; ++sweep) {
        // Only snapshot BP state when the previous completed sweep already satisfied H48+CRC32C and
        // all active QC parity checks: an exact fixed point S_t == S_{t-1} with zero QC parities at
        // sweep t is mathematically impossible unless sweep t-1 also had zero QC parities.
        const bool check_fp_this_sweep = (sweep >= 2u && prev_valid_and_qc);
        if (check_fp_this_sweep) {
            memcpy(ws->prev_bp_sys, ws->bp_sys, static_cast<size_t>(k) * sizeof(int16_t));
            memcpy(ws->prev_bp_par, ws->bp_par, static_cast<size_t>(active_rows) * static_cast<size_t>(Z) * sizeof(int16_t));
            for (uint32_t r = 0u; r < active_rows; ++r) {
                const uint32_t deg = (r == 0u) ? 4u : 5u;
                for (uint32_t m_idx = 0u; m_idx < deg; ++m_idx) {
                    memcpy(ws->prev_bp_msgs[r][m_idx], ws->bp_msgs[r][m_idx], Z);
                }
            }
        }
        // Contiguous cyclic rotation into L1-resident rot_buf so qc_ldpc_row_minsum executes
        // full-width SIMD (Z=64 -> two 32-wide AVX-512 passes, zero scalar segment fragmentation).
        for (uint32_t r = 0u; r < active_rows; ++r) {
            const uint8_t *d = kQcSysOffsets[r >> 3u];
            const uint16_t *s = kQcShifts[r];
            for (uint32_t j = 0u; j < 3u; ++j) {
                const uint32_t blk = (r + d[j]) & 7u;
                const uint32_t sh = static_cast<uint32_t>(s[j]) & z_mask;
                const int16_t *src = ws->bp_sys + blk * Z;
                memcpy(ws->rot_buf[j], src + sh, static_cast<size_t>(Z - sh) * sizeof(int16_t));
                if (sh > 0u) {
                    memcpy(ws->rot_buf[j] + (Z - sh), src, static_cast<size_t>(sh) * sizeof(int16_t));
                }
            }
            int16_t *var_ptrs[5];
            int8_t *msg_ptrs[5];
            var_ptrs[0] = ws->rot_buf[0];
            var_ptrs[1] = ws->rot_buf[1];
            var_ptrs[2] = ws->rot_buf[2];
            msg_ptrs[0] = ws->bp_msgs[r][0];
            msg_ptrs[1] = ws->bp_msgs[r][1];
            msg_ptrs[2] = ws->bp_msgs[r][2];
            uint32_t deg = 4u;
            if (r == 0u) {
                var_ptrs[3] = ws->bp_par;
                msg_ptrs[3] = ws->bp_msgs[0][3];
            } else {
                var_ptrs[3] = ws->bp_par + (r - 1u) * Z;
                var_ptrs[4] = ws->bp_par + r * Z;
                msg_ptrs[3] = ws->bp_msgs[r][3];
                msg_ptrs[4] = ws->bp_msgs[r][4];
                deg = 5u;
            }
            vk.qc_ldpc_row_minsum(var_ptrs, msg_ptrs, deg, Z);
            for (uint32_t j = 0u; j < 3u; ++j) {
                const uint32_t blk = (r + d[j]) & 7u;
                const uint32_t sh = static_cast<uint32_t>(s[j]) & z_mask;
                int16_t *dst = ws->bp_sys + blk * Z;
                memcpy(dst + sh, ws->rot_buf[j], static_cast<size_t>(Z - sh) * sizeof(int16_t));
                if (sh > 0u) {
                    memcpy(dst, ws->rot_buf[j] + (Z - sh), static_cast<size_t>(sh) * sizeof(int16_t));
                }
            }
        }
        sweeps_done = sweep;
        const bool cur_valid = check_current_hard_sys();
        const bool cur_valid_and_qc = cur_valid && check_all_qc_parities();
        if (check_fp_this_sweep && cur_valid_and_qc && ws->num_cands >= 1u &&
            memcmp(ws->u_bits, ws->prev_u_bits, k) == 0) {
            bool fixed_point =
                (memcmp(ws->bp_sys, ws->prev_bp_sys, static_cast<size_t>(k) * sizeof(int16_t)) == 0) &&
                (memcmp(ws->bp_par, ws->prev_bp_par, static_cast<size_t>(active_rows) * static_cast<size_t>(Z) * sizeof(int16_t)) == 0);
            for (uint32_t r = 0u; fixed_point && r < active_rows; ++r) {
                const uint32_t deg = (r == 0u) ? 4u : 5u;
                for (uint32_t m_idx = 0u; m_idx < deg; ++m_idx) {
                    if (memcmp(ws->bp_msgs[r][m_idx], ws->prev_bp_msgs[r][m_idx], Z) != 0) {
                        fixed_point = false;
                        break;
                    }
                }
            }
            if (fixed_point) {
                break;
            }
        }
        prev_valid_and_qc = cur_valid_and_qc;
        if (cur_valid_and_qc) {
            memcpy(ws->prev_u_bits, ws->u_bits, k);
        }
    }

    auto evaluate_current_cands = [&](bobcat_verify_result_t *out_vr) noexcept -> bobcat_status_t {
        if (ws->num_cands == 0u) {
            return BOBCAT_ERR_UNCORRECTABLE;
        }
        const uint32_t mother_bytes = (4u * k) >> 3u;
        for (uint32_t i = 1u; i < ws->num_cands; ++i) {
            BulkCandidate key = ws->cands[i];
            uint32_t pos = i;
            while (pos > 0u) {
                if (ws->cands[pos - 1u].disagree_q8 < key.disagree_q8 ||
                    (ws->cands[pos - 1u].disagree_q8 == key.disagree_q8 &&
                     memcmp(ws->cands[pos - 1u].mother_msb, key.mother_msb, mother_bytes) <= 0)) {
                    break;
                }
                ws->cands[pos] = ws->cands[pos - 1u];
                --pos;
            }
            ws->cands[pos] = key;
        }

        const uint32_t req_chk =
            BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_CRC | BOBCAT_CHECK_SESSION |
            BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE;
        const bool sync_ok = (st.ref_total_obs > 0u && st.ref_nonzero_all != 0u && st.ref_lo_sum_q16 >= 0);

        for (uint32_t i = 0u; i < ws->num_cands; ++i) {
            bobcat_candidate_t &c = ws->verify_list[i];
            c.log_mass_lo = ws->cands[i].log_mass_lo;
            c.log_mass_hi = ws->cands[i].log_mass_hi;
            c.index = i;
            c.checked = req_chk;
            c.failed = sync_ok ? 0u : static_cast<uint32_t>(BOBCAT_CHECK_SYNC);
            c.residual_rank = 80u;
        }

        const bool tied = (ws->num_cands >= 2u && ws->cands[0].disagree_q8 == ws->cands[1].disagree_q8);
        bobcat_verify_policy_t pol_eff = st.pinned_policy;
        pol_eff.required_checks |= req_chk;

        bobcat_evidence_t ev{};
        ev.flags = (st.clamped_any != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
                   (tied ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
        ev.reference_lo = st.ref_lo_sum_q16;
        if (pol_eff.tail_mode == BOBCAT_TAIL_ANALYTIC) {
            ev.omitted_hi = compute_bulk_analytic_omitted_hi_q16(ws, st);
        } else {
            ev.omitted_hi = BOBCAT_LOG_ZERO;
        }

        bobcat_status_t vst = verify::evaluate_candidates(
            core_tbl, pol_eff, ev, ws->verify_list, ws->num_cands,
            { ws->verify_ws, sizeof(ws->verify_ws) }, out_vr,
            verify::with_llr_widths(
                verify::make_vara_hf_bulk_cell_tag(st.k, st.rate, st.seen_mask, st.combine_count),
                (st.non_q8_any != 0u) ? 8u : 16u,
                16u),
            st.ref_total_obs);
        if (vst != BOBCAT_OK) {
            return vst;
        }
        return (out_vr->accepted == 1u && out_vr->winner < ws->num_cands)
            ? BOBCAT_OK
            : BOBCAT_ERR_REJECTED_UNVERIFIED;
    };

    bobcat_verify_result_t vr{};
    bobcat_status_t dec_st = evaluate_current_cands(&vr);
    if ((dec_st == BOBCAT_ERR_UNCORRECTABLE || dec_st == BOBCAT_ERR_REJECTED_UNVERIFIED) && k == 128u) {
        const bobcat_status_t pre_rescue_st = dec_st;
        run_k128_osd2_rescue(ws, vk, st, exp_h48, &best_dis, &second_dis, &trials);
        const bobcat_status_t post_st = evaluate_current_cands(&vr);
        if (post_st == BOBCAT_OK ||
            pre_rescue_st != BOBCAT_ERR_UNCORRECTABLE ||
            (post_st != BOBCAT_ERR_UNCORRECTABLE && post_st != BOBCAT_ERR_REJECTED_UNVERIFIED)) {
            dec_st = post_st;
        }
    }
    if (dec_st != BOBCAT_OK) {
        const int64_t d_best = (ws->num_cands >= 1u) ? ws->cands[0].disagree_q8 : INT64_MAX;
        const int64_t d_sec  = (ws->num_cands >= 2u) ? ws->cands[1].disagree_q8 : INT64_MAX;
        return fail_vara_soft_diag(
            workspace, stage_diag, dec_st,
            (ws->num_cands >= 1u) ? &vr : nullptr,
            d_best, d_sec, sweeps_done, trials);
    }

    const BulkCandidate &win = ws->cands[vr.winner];
    const size_t payload_bytes = static_cast<size_t>((k - 80u) >> 3u);
    const int64_t second_m = (ws->num_cands >= 2u) ? ws->cands[(vr.winner == 0u) ? 1u : 0u].disagree_q8 : INT64_MAX;
    bobcat_soft_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = win.disagree_q8;
    staged_rep.second_metric = second_m;
    staged_rep.kind = BOBCAT_SOFT_LIST_CONFIRMED;
    staged_rep.corrected = win.changed_bits;
    staged_rep.iterations = sweeps_done;
    staged_rep.trials = trials;

    const uint32_t ptag = kVaraVtcDataProfileTag ^ st.lift_index ^ (st.rate << 4u);
    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, win.payload, payload_bytes, ptag, st.generation, vr)) {
        return fail_vara_soft_diag(
            workspace, stage_diag, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr,
            win.disagree_q8, second_m, sweeps_done, trials);
    }
    const bobcat_status_t cst = ticket.commit_soft(
        dst_payload, win.payload, payload_bytes, ptag, st.generation, staged_rep, dst_report);
    if (cst == BOBCAT_OK && stage_diag) {
        clear_workspace_diag(workspace);
    }
    return cst;
}

} // namespace

// ============================================================================
// Public Entry Implementations (Exports 34–43)
// ============================================================================

bobcat_status_t validate_vara_params_geom(
    const bobcat_vara_hf_params_t *p,
    uint32_t *out_payload_bits,
    uint32_t *out_rv0_wire_bits,
    uint32_t *out_min_looks) noexcept {
    bobcat_status_t st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_vara_params_profile(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    *out_payload_bits = p->k - 80u;
    *out_rv0_wire_bits = rv_transmitted_bits(p->k, p->rate, 0u);
    *out_min_looks = ((p->k == 128u) ? 8u : 4u) * (5u - p->rate);
    return BOBCAT_OK;
}

bobcat_status_t workspace_bytes_entry(const bobcat_vara_hf_params_t *p, size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_vara_params_profile(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = kVaraWorkspaceBytes;
    return BOBCAT_OK;
}

bobcat_status_t state_bytes_entry(const bobcat_vara_hf_params_t *p, size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_vara_params_profile(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t out_sz = 0u;
    if (!round_up_64(512u + static_cast<size_t>(32u * p->k), &out_sz)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    *bytes = out_sz;
    return BOBCAT_OK;
}

bobcat_status_t init_entry(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_verify_policy_t *policy, bobcat_rw_t state_storage,
    bobcat_vara_state_t **out) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_policy(policy);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (out == nullptr || !is_aligned_ptr(out, alignof(bobcat_vara_state_t *))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(state_storage, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { policy, sizeof(*policy), false },
        { state_storage.data, state_storage.bytes, true },
        { out, sizeof(*out), true }
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    uint32_t lift = 0u;
    st = validate_vara_params_profile(p, &lift);
    if (st != BOBCAT_OK) {
        return st;
    }
    const uint32_t min_looks = ((p->k == 128u) ? 8u : 4u) * (5u - p->rate);
    if (policy->fa_bits < 24u || policy->odds_bits < 20u || policy->looks < min_looks) {
        return BOBCAT_ERR_CALIBRATION;
    }
    const size_t req_bytes = 512u + static_cast<size_t>(32u * p->k);
    if (state_storage.bytes < req_bytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    memset(state_storage.data, 0, req_bytes);
    bobcat_vara_state_t *s = static_cast<bobcat_vara_state_t *>(state_storage.data);
    s->magic = kVaraStateMagic;
    s->self_addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(state_storage.data));
    s->abi_cookie = BOBCAT_SD_ABI_VERSION;
    s->total_bytes = static_cast<uint32_t>(req_bytes);
    s->k = p->k;
    s->lift_index = lift;
    s->rate = p->rate;
    s->control = p->control;
    s->session = p->session;
    s->sequence = p->sequence;
    s->generation = 1u;
    s->has_policy = 1u;
    s->ref_nonzero_all = 1u;
    s->pinned_policy = *policy;
    *out = s;
    return BOBCAT_OK;
}

// Sort three independent triples. Two of their minima are below the
// median and two maxima are above it (allowing equal values). Retain
// the largest minimum, the middle of the middles and the smallest
// maximum. The median of those three is the fifth order statistic.
static inline uint32_t median_abs9(const int16_t *rp) noexcept {
    auto magnitude = [](int32_t x) { return static_cast<uint32_t>(x < 0 ? -x : x); };
    auto sort3 = [](uint32_t &a, uint32_t &b, uint32_t &c) {
        const uint32_t lo = a < b ? a : b;
        const uint32_t hi = a > b ? a : b;
        a = lo < c ? lo : c;
        b = c < lo ? lo : (c > hi ? hi : c);
        c = hi > c ? hi : c;
    };
    uint32_t a = magnitude(rp[0]), b = magnitude(rp[1]), c = magnitude(rp[2]);
    uint32_t d = magnitude(rp[3]), e = magnitude(rp[4]), f = magnitude(rp[5]);
    uint32_t g = magnitude(rp[6]), h = magnitude(rp[7]), i = magnitude(rp[8]);
    sort3(a, b, c);
    sort3(d, e, f);
    sort3(g, h, i);
    sort3(a, d, g);
    sort3(b, e, h);
    sort3(c, f, i);
    sort3(c, e, g);
    return e;
}

static inline uint32_t pilot_median(const int16_t *rp, uint32_t count) noexcept {
    if (count == 9u) return median_abs9(rp);
    uint32_t mag[64];
    for (uint32_t j = 0; j < count; ++j) {
        const int32_t val = rp[j];
        const uint32_t m = static_cast<uint32_t>(val < 0 ? -val : val);
        uint32_t pos = j;
        while (pos > 0u && mag[pos - 1u] > m) {
            mag[pos] = mag[pos - 1u];
            --pos;
        }
        mag[pos] = m;
    }
    return mag[(count - 1u) >> 1u];
}

bobcat_status_t qrn_entry(
    const bobcat_context_t *ctx, const bobcat_qrn_params_t *p,
    bobcat_ro_t residuals_q12, bobcat_ro_t matched_q12,
    bobcat_rw_t variance_q24, bobcat_rw_t llrs_q8) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (residuals_q12.data == nullptr || matched_q12.data == nullptr ||
        variance_q24.data == nullptr || llrs_q8.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { residuals_q12.data, residuals_q12.bytes, false },
        { matched_q12.data, matched_q12.bytes, false },
        { variance_q24.data, variance_q24.bytes, true },
        { llrs_q8.data, llrs_q8.bytes, true }
    };
    st = check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (p->symbols == 0u && p->tones == 0u && p->pilots == 0u) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->symbols < 1u || p->symbols > 512u ||
        p->tones < 1u || p->tones > 256u ||
        (p->symbols * p->tones) > 32768u ||
        p->pilots < 5u || p->pilots > 64u ||
        p->floor_q24 < 1u || p->floor_q24 > p->nominal_q24 ||
        p->nominal_q24 > (uint32_t{1} << 28u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!is_aligned_ptr(residuals_q12.data, alignof(int16_t)) ||
        !is_aligned_ptr(matched_q12.data, alignof(int16_t)) ||
        !is_aligned_ptr(variance_q24.data, alignof(uint32_t)) ||
        !is_aligned_ptr(llrs_q8.data, alignof(int16_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const size_t req_res_bytes = static_cast<size_t>(p->symbols) * static_cast<size_t>(p->pilots) * sizeof(int16_t);
    const size_t req_mat_bytes = static_cast<size_t>(p->symbols) * static_cast<size_t>(p->tones) * sizeof(int16_t);
    const size_t req_var_bytes = static_cast<size_t>(p->symbols) * sizeof(uint32_t);
    const size_t req_llr_bytes = req_mat_bytes;

    if (residuals_q12.bytes != req_res_bytes || matched_q12.bytes != req_mat_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (variance_q24.bytes < req_var_bytes || llrs_q8.bytes < req_llr_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    const VaraKernelTable *vk = resolve_vara_kernels(ctx->active_isa);
    const int16_t *res_in = static_cast<const int16_t *>(residuals_q12.data);
    const int16_t *mat_in = static_cast<const int16_t *>(matched_q12.data);
    uint32_t *var_out = static_cast<uint32_t *>(variance_q24.data);
    int16_t *llr_out = static_cast<int16_t *>(llrs_q8.data);

    // Finite-sample unbiased Gaussian folded-normal order-statistic Q20 variance scale table:
    // kQrnPilotScaleQ20[P] = round(2^20 / E[|Z|_{(k:P)}^2]) for k = ((P - 1) >> 1) + 1, P in [5..64].
    static constexpr uint32_t kQrnPilotScaleQ20[65] = {
        2304885u, 2304885u, 2304885u, 2304885u, 2304885u, 1702465u, 2467092u, 1828004u,
        2422233u, 1910338u, 2396537u, 1968461u, 2379967u, 2011671u, 2368423u, 2045050u,
        2359932u, 2071610u, 2353430u, 2093246u, 2348294u, 2111210u, 2344136u, 2126363u,
        2340702u, 2139318u, 2337818u, 2150520u, 2335363u, 2160303u, 2333248u, 2168919u,
        2331406u, 2176567u, 2329789u, 2183400u, 2328357u, 2189542u, 2327080u, 2195093u,
        2325935u, 2200135u, 2324903u, 2204733u, 2323966u, 2208945u, 2323113u, 2212817u,
        2322333u, 2216389u, 2321617u, 2219694u, 2320958u, 2222761u, 2320348u, 2225614u,
        2319783u, 2228276u, 2319258u, 2230766u, 2318768u, 2233098u, 2318311u, 2235288u,
        2317883u,
    };

    const uint32_t P = p->pilots;
    const uint32_t T = p->tones;
    const uint64_t scale_q20 = static_cast<uint64_t>(kQrnPilotScaleQ20[P]);

    for (uint32_t sym = 0u; sym < p->symbols; ++sym) {
        const int16_t *rp = res_in + static_cast<size_t>(sym) * P;
        const uint64_t r_med = pilot_median(rp, P);
        const uint64_t prod = scale_q20 * r_med * r_med;
        const uint64_t rne_v = (prod + ((uint64_t{1} << 19u) - 1ULL) + ((prod >> 20u) & 1ULL)) >> 20u;
        uint64_t v64 = (rne_v < static_cast<uint64_t>(p->floor_q24)) ? static_cast<uint64_t>(p->floor_q24) : rne_v;
        if (v64 > 0xFFFFFFFFULL) {
            v64 = 0xFFFFFFFFULL;
        }
        const uint32_t v = static_cast<uint32_t>(v64);
        var_out[sym] = v;

        int16_t *dst_t = llr_out + static_cast<size_t>(sym) * T;
        const int16_t *src_t = mat_in + static_cast<size_t>(sym) * T;
        if (uint64_t{4} * static_cast<uint64_t>(v) > uint64_t{81} * static_cast<uint64_t>(p->nominal_q24)) {
            vk->qrn_scale_tones(src_t, T, 0, 0u, dst_t);
        } else {
            // When the multiplier is at least one, magnitudes above 4096
            // saturate even at the smallest possible winsorization limit.
            const int32_t a = v <= (1549082005u >> 9u) ? 4096
                : 4096 + 3 * static_cast<int32_t>(isqrt_u32(v));
            vk->qrn_scale_tones(src_t, T, a, v, dst_t);
        }
    }
    return BOBCAT_OK;
}

bobcat_status_t control_encode_entry(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_rw_t workspace, bobcat_rw_t coded) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (round == nullptr || !is_aligned_ptr(round, alignof(bobcat_round_t)) || coded.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { round, sizeof(*round), false },
        { workspace.data, workspace.bytes, true },
        { coded.data, coded.bytes, true }
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    uint32_t lift = 0u;
    st = validate_vara_params_profile(p, &lift);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < kVaraWorkspaceBytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if ((round->kind != BOBCAT_HF_DATA && round->kind != BOBCAT_HF_NAK) ||
        round->session != p->session ||
        round->sequence != p->sequence ||
        round->k != p->k ||
        round->rate != p->rate ||
        round->rv > (4u - p->rate) ||
        round->repeat > 3u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (coded.bytes < 16u) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    uint8_t c64[8];
    uint8_t out16[16];
    pack_c64_bytes(round->kind, p->session, p->sequence, lift, p->rate, round->rv, round->repeat, c64);
    encode_control_128(p->control, c64, out16);
    commit_bytes_exact(coded, out16, 16u);
    return BOBCAT_OK;
}

bobcat_status_t control_decode_entry(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_round_t *round,
    bobcat_soft_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (round == nullptr || report == nullptr ||
        !is_aligned_ptr(round, alignof(bobcat_round_t)) ||
        !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[7] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { workspace.data, workspace.bytes, true },
        { round, sizeof(*round), true },
        { report, sizeof(*report), true }
    };
    st = check_no_writable_overlaps(spans, 7u);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t rx_data_bytes = 0u;
    size_t rx_ref_bytes = 0u;
    if (!checked_llr_span_bytes(rx->data, &rx_data_bytes) ||
        !checked_llr_span_bytes(rx->reference, &rx_ref_bytes) ||
        !span_address_valid(round, sizeof(*round)) ||
        !span_address_valid(report, sizeof(*report))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const SpanRef rx_spans[5] = {
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { round, sizeof(*round), true },
        { report, sizeof(*report), true }
    };
    st = check_no_writable_overlaps(rx_spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    uint32_t lift = 0u;
    st = validate_vara_params_profile(p, &lift);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < kVaraWorkspaceBytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (rx->data.count != 128u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t min_looks = (p->control == BOBCAT_CONTROL_EBCH) ? 2u : 1u;
    if (rx->policy->fa_bits < 24u || rx->policy->odds_bits < 20u || rx->policy->looks < min_looks) {
        return BOBCAT_ERR_CALIBRATION;
    }
    clear_workspace_diag(workspace);

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    CtrlWorkspace *ws = arena.alloc_array<CtrlWorkspace>(1u);
    if (ws == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, rx->policy->llr_scale_q16, ws->data_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }
    int64_t ref_lo = 0;
    bool has_nz_ref = false;
    st = ingest_and_score_reference(*core_tbl, rx->reference, rx->policy->llr_scale_q16, &clamped, &ref_lo, &has_nz_ref);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bool sync_ok = (rx->reference.count > 0u && has_nz_ref && ref_lo >= 0);

    int64_t abs_sum_q8 = 0;
    for (uint32_t i = 0u; i < 128u; ++i) {
        const int32_t lv = static_cast<int32_t>(ws->data_q8[i]);
        ws->data_i32[i] = lv;
        abs_sum_q8 += (lv < 0) ? -lv : lv;
    }
    static constexpr uint8_t kZeroCw16[16] = {};
    int64_t zero_lo = 0, zero_hi = 0, zero_dis = 0;
    verify::score_template_q8(*core_tbl, ws->data_q8, kZeroCw16, 128u, 0u, &zero_lo, &zero_hi, &zero_dis);
    const int64_t common_lo_q16 = zero_lo + zero_dis * int64_t{256};
    const int64_t common_hi_q16 = zero_hi + zero_dis * int64_t{256};

    const VaraKernelTable *vk = resolve_vara_kernels(ctx->active_isa);
    bobcat_verify_result_t vr{};
    uint32_t win_idx = 0u;
    int64_t best_dis = INT64_MAX;
    int64_t second_dis = INT64_MAX;
    uint32_t trials = 0u;
    uint32_t iters = 0u;

    if (p->control == BOBCAT_CONTROL_WAVA) {
        run_wava_k9_proposals(ws, *vk, abs_sum_q8, &trials);
        iters = 4u;
        if (ws->num_proposals == 0u) {
            return fail_vara_soft_diag(
                workspace, true, BOBCAT_ERR_UNCORRECTABLE, nullptr, INT64_MAX, INT64_MAX, iters, trials);
        }
        const uint32_t enc_widths = verify::encode_rx_widths(*rx);
        const bobcat_status_t cst = evaluate_ctrl_complete_set(
            ws, *core_tbl, *vk, abs_sum_q8, common_lo_q16, common_hi_q16,
            *p, lift, *rx->policy, ref_lo, sync_ok, clamped, static_cast<uint32_t>(rx->reference.count),
            enc_widths, /*require_proposal=*/true, &vr, &win_idx, &best_dis, &second_dis);
        if (cst != BOBCAT_OK) {
            return fail_vara_soft_diag(
                workspace, true, cst, &vr, best_dis, second_dis, iters, trials);
        }
    } else {
        ws->num_proposals = 0u;
        const uint32_t enc_widths = verify::encode_rx_widths(*rx);
        bobcat_status_t cst = evaluate_ctrl_complete_set(
            ws, *core_tbl, *vk, abs_sum_q8, common_lo_q16, common_hi_q16,
            *p, lift, *rx->policy, ref_lo, sync_ok, clamped, static_cast<uint32_t>(rx->reference.count),
            enc_widths, /*require_proposal=*/false, &vr, &win_idx, &best_dis, &second_dis);
        if (cst != BOBCAT_OK) {
            return fail_vara_soft_diag(
                workspace, true, cst, &vr, best_dis, second_dis, iters, trials);
        }
        cst = verify_ebch128_winner_mrip_membership(ws, win_idx, &trials);
        if (cst != BOBCAT_OK) {
            bobcat_verify_result_t rej_vr = vr;
            rej_vr.accepted = 0u;
            rej_vr.winner = BOBCAT_NO_INDEX;
            return fail_vara_soft_diag(
                workspace, true, cst, &rej_vr, best_dis, second_dis, iters, trials);
        }
    }

    uint32_t changed = 0u;
    for (uint32_t i = 0u; i < 128u; ++i) {
        const uint32_t hb = (ws->data_q8[i] < 0) ? 1u : 0u;
        if (hb != bit_get_msb(ws->legal_cw16[win_idx], i)) {
            ++changed;
        }
    }

    bobcat_soft_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = best_dis;
    staged_rep.second_metric = second_dis;
    staged_rep.kind = (vr.flags & BOBCAT_V_COMPLETE) != 0u
        ? static_cast<uint32_t>(BOBCAT_SOFT_ML_CONFIRMED)
        : static_cast<uint32_t>(BOBCAT_SOFT_LIST_CONFIRMED);
    staged_rep.corrected = changed;
    staged_rep.iterations = iters;
    staged_rep.trials = trials;

    const bobcat_round_t &staged_rnd = ws->legal_rounds[win_idx];
    const uint32_t ptag = kVaraVtcCtrlProfileTag ^ p->control;
    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, &staged_rnd, sizeof(staged_rnd), ptag, 1u, vr)) {
        return fail_vara_soft_diag(
            workspace, true, BOBCAT_ERR_REJECTED_UNVERIFIED, &vr, best_dis, second_dis, iters, trials);
    }
    st = ticket.commit_soft(
        { round, sizeof(*round) }, &staged_rnd, sizeof(staged_rnd), ptag, 1u, staged_rep, report);
    if (st == BOBCAT_OK) {
        clear_workspace_diag(workspace);
    }
    return st;
}

bobcat_status_t encode_entry(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_ro_t data, bobcat_rw_t workspace,
    bobcat_rw_t transmitted) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (round == nullptr || !is_aligned_ptr(round, alignof(bobcat_round_t)) ||
        data.data == nullptr || transmitted.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { round, sizeof(*round), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { transmitted.data, transmitted.bytes, true }
    };
    st = check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) {
        return st;
    }
    uint32_t lift = 0u;
    st = validate_vara_params_profile(p, &lift);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < kVaraWorkspaceBytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (round->kind != BOBCAT_HF_DATA ||
        round->session != p->session ||
        round->sequence != p->sequence ||
        round->k != p->k ||
        round->rate != p->rate ||
        round->rv > (4u - p->rate) ||
        round->repeat > 3u) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const size_t req_data_bytes = static_cast<size_t>((p->k - 80u) >> 3u);
    if (data.bytes != req_data_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t tx_bits = rv_transmitted_bits(p->k, p->rate, round->rv);
    const size_t req_tx_bytes = packed_bit_bytes(tx_bits);
    if (transmitted.bytes < req_tx_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *uk_bytes = arena.alloc_array<uint8_t>(256u);
    uint8_t *u_bits = arena.alloc_array<uint8_t>(2048u);
    uint8_t *par_by_row = arena.alloc_array<uint8_t>(24u * 256u);
    uint8_t *p_serial = arena.alloc_array<uint8_t>(3u * 2048u);
    uint8_t *staged_tx = arena.alloc_array<uint8_t>(req_tx_bytes);
    if (staged_tx == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    pack_h48_bytes(BOBCAT_HF_DATA, p->session, p->sequence, lift, p->rate, 0u, 0u, uk_bytes);
    memcpy(uk_bytes + 6u, data.data, req_data_bytes);
    const uint32_t c32 = crc32c_msb(uk_bytes, p->k - 32u);
    const size_t c_off = 6u + req_data_bytes;
    uk_bytes[c_off + 0u] = static_cast<uint8_t>((c32 >> 24u) & 0xFFu);
    uk_bytes[c_off + 1u] = static_cast<uint8_t>((c32 >> 16u) & 0xFFu);
    uk_bytes[c_off + 2u] = static_cast<uint8_t>((c32 >> 8u) & 0xFFu);
    uk_bytes[c_off + 3u] = static_cast<uint8_t>(c32 & 0xFFu);

    for (uint32_t i = 0u; i < p->k; ++i) {
        u_bits[i] = static_cast<uint8_t>(bit_get_msb(uk_bytes, i));
    }
    qc_encode_mother_bits(u_bits, p->k, par_by_row, p_serial);

    memset(staged_tx, 0, req_tx_bytes);
    uint32_t D[5];
    cumulative_parity_D(p->k, D);
    uint32_t out_pos = 0u;
    if (round->rv == 0u) {
        for (uint32_t i = 0u; i < p->k; ++i) {
            bit_set_msb(staged_tx, out_pos++, u_bits[i]);
        }
        for (uint32_t i = 0u; i < D[p->rate]; ++i) {
            bit_set_msb(staged_tx, out_pos++, p_serial[i]);
        }
    } else {
        const uint32_t qtr = p->k >> 2u;
        const uint32_t u_start = (round->rv - 1u) * qtr;
        for (uint32_t i = 0u; i < qtr; ++i) {
            bit_set_msb(staged_tx, out_pos++, u_bits[u_start + i]);
        }
        const uint32_t p_start = D[p->rate + round->rv - 1u];
        const uint32_t p_end = D[p->rate + round->rv];
        for (uint32_t i = p_start; i < p_end; ++i) {
            bit_set_msb(staged_tx, out_pos++, p_serial[i]);
        }
    }

    commit_bytes_exact(transmitted, staged_tx, req_tx_bytes);
    return BOBCAT_OK;
}

bobcat_status_t combine_entry(
    const bobcat_context_t *ctx, bobcat_vara_state_t *state,
    const bobcat_round_t *round, const bobcat_rx_t *rx, bobcat_rw_t workspace) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (state == nullptr || round == nullptr || !is_aligned_ptr(round, alignof(bobcat_round_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!is_aligned_ptr(state, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    st = deferred::check_rx_ptr(rx, /*allow_null_policy=*/true);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const size_t rx_pol_bytes = (rx->policy != nullptr) ? sizeof(*rx->policy) : 0u;
    const SpanRef hdr_spans[6] = {
        { ctx, sizeof(*ctx), false },
        { round, sizeof(*round), false },
        { rx, sizeof(*rx), false },
        { rx->policy, rx_pol_bytes, false },
        { state, sizeof(*state), true },
        { workspace.data, workspace.bytes, true }
    };
    st = check_no_writable_overlaps(hdr_spans, 6u);
    if (st != BOBCAT_OK) {
        return st;
    }

    uint32_t rnd_lift = 0u;
    if (!lift_index_for_k(round->k, &rnd_lift) || round->rate > BOBCAT_RATE_1_4) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }

    uint64_t magic = 0ULL;
    memcpy(&magic, state, sizeof(magic));
    if (magic != kVaraStateMagic ||
        state->self_addr != static_cast<uint64_t>(reinterpret_cast<uintptr_t>(state)) ||
        state->abi_cookie != BOBCAT_SD_ABI_VERSION ||
        state->has_policy == 0u) {
        return BOBCAT_ERR_BAD_STATE;
    }
    uint32_t st_lift = 0u;
    if (!lift_index_for_k(state->k, &st_lift) || state->lift_index != st_lift ||
        state->rate > BOBCAT_RATE_1_4 || state->max_parity_len > 3u * state->k) {
        return BOBCAT_ERR_BAD_STATE;
    }
    const size_t expected_state_bytes = 512u + static_cast<size_t>(32u * state->k);
    if (state->total_bytes != expected_state_bytes) {
        return BOBCAT_ERR_BAD_STATE;
    }

    size_t rx_data_bytes = 0u;
    size_t rx_ref_bytes = 0u;
    if (!checked_llr_span_bytes(rx->data, &rx_data_bytes) ||
        !checked_llr_span_bytes(rx->reference, &rx_ref_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const SpanRef full_spans[8] = {
        { ctx, sizeof(*ctx), false },
        { round, sizeof(*round), false },
        { rx, sizeof(*rx), false },
        { rx->policy, rx_pol_bytes, false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { state, expected_state_bytes, true },
        { workspace.data, workspace.bytes, true }
    };
    st = check_no_writable_overlaps(full_spans, 8u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < kVaraWorkspaceBytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    if (round->kind != BOBCAT_HF_DATA) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (round->session != state->session ||
        round->sequence != state->sequence ||
        round->k != state->k ||
        round->rate != state->rate) {
        return BOBCAT_ERR_BAD_STATE;
    }
    if (round->rv > (4u - state->rate) || round->repeat > 3u) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const uint32_t pair_bit = 1u << (round->rv * 4u + round->repeat);
    if (state->combine_count == 0u) {
        if (round->rv != 0u || round->repeat != 0u) {
            return BOBCAT_ERR_BAD_STATE;
        }
    } else {
        if ((state->seen_mask & pair_bit) != 0u) {
            return BOBCAT_ERR_DUPLICATE;
        }
        const bool ok_next =
            (round->rv == state->last_rv && round->repeat == state->last_repeat + 1u) ||
            (round->rv == state->last_rv + 1u && round->repeat == 0u);
        if (!ok_next) {
            return BOBCAT_ERR_BAD_STATE;
        }
    }

    const uint32_t exp_tx_bits = rv_transmitted_bits(state->k, state->rate, round->rv);
    if (rx->data.count != exp_tx_bits) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const bobcat_verify_policy_t &eff_pol = state->pinned_policy;
    const uint32_t min_looks = ((state->k == 128u) ? 8u : 4u) * (5u - state->rate);
    if (eff_pol.fa_bits < 24u || eff_pol.odds_bits < 20u || eff_pol.looks < min_looks) {
        return BOBCAT_ERR_CALIBRATION;
    }
    if (rx->policy != nullptr &&
        memcmp(&state->pinned_policy, rx->policy, sizeof(bobcat_verify_policy_t)) != 0) {
        return BOBCAT_ERR_CALIBRATION;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    int16_t *rx_q8 = arena.alloc_array<int16_t>(exp_tx_bits);
    uint32_t *m_coords = arena.alloc_array<uint32_t>(exp_tx_bits);
    if (rx_q8 == nullptr || m_coords == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, eff_pol.llr_scale_q16, rx_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }
    int64_t round_ref_lo = 0;
    bool round_has_nz_ref = false;
    st = ingest_and_score_reference(
        *core_tbl, rx->reference, eff_pol.llr_scale_q16, &clamped, &round_ref_lo, &round_has_nz_ref);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t z_lo = 0, z_hi = 0, z_dis_neg_q8 = 0;
    verify::score_template_q8(*core_tbl, rx_q8, nullptr, exp_tx_bits, 0u, &z_lo, &z_hi, &z_dis_neg_q8);
    const int64_t round_common_lo = z_lo + z_dis_neg_q8 * int64_t{256};
    const int64_t round_common_hi = z_hi + z_dis_neg_q8 * int64_t{256};
    int64_t round_abs_q8 = 0;
    for (uint32_t i = 0u; i < exp_tx_bits; ++i) {
        const int32_t v = static_cast<int32_t>(rx_q8[i]);
        round_abs_q8 += (v < 0) ? -v : v;
    }

    uint32_t D[5];
    cumulative_parity_D(state->k, D);
    uint32_t pos = 0u;
    uint32_t new_max_par = state->max_parity_len;
    if (round->rv == 0u) {
        for (uint32_t i = 0u; i < state->k; ++i) {
            m_coords[pos++] = i;
        }
        for (uint32_t i = 0u; i < D[state->rate]; ++i) {
            m_coords[pos++] = state->k + i;
        }
        if (D[state->rate] > new_max_par) {
            new_max_par = D[state->rate];
        }
    } else {
        const uint32_t qtr = state->k >> 2u;
        const uint32_t u_start = (round->rv - 1u) * qtr;
        for (uint32_t i = 0u; i < qtr; ++i) {
            m_coords[pos++] = u_start + i;
        }
        const uint32_t p_start = D[state->rate + round->rv - 1u];
        const uint32_t p_end = D[state->rate + round->rv];
        for (uint32_t i = p_start; i < p_end; ++i) {
            m_coords[pos++] = state->k + i;
        }
        if (p_end > new_max_par) {
            new_max_par = p_end;
        }
    }

    int32_t *sums = state_llr_sums_mut(state);
    uint32_t *visits = state_visit_counts_mut(state);
    for (uint32_t i = 0u; i < exp_tx_bits; ++i) {
        const uint32_t mc = m_coords[i];
        const uint32_t max_v = (mc < state->k) ? 8u : 4u;
        if (visits[mc] + 1u > max_v) {
            return BOBCAT_ERR_BAD_STATE;
        }
    }


    for (uint32_t i = 0u; i < exp_tx_bits; ++i) {
        const uint32_t mc = m_coords[i];
        sums[mc] += static_cast<int32_t>(rx_q8[i]);
        visits[mc] += 1u;
    }
    state->common_lo_sum_q16 += round_common_lo;
    state->common_hi_sum_q16 += round_common_hi;
    state->abs_llr_sum_q8 += round_abs_q8;
    state->ref_lo_sum_q16 += round_ref_lo;
    if (rx->reference.count == 0u || !round_has_nz_ref) {
        state->ref_nonzero_all = 0u;
    }
    state->ref_total_obs += static_cast<uint32_t>(rx->reference.count);
    if (clamped != 0u) {
        state->clamped_any = 1u;
    }
    if (rx->data.width != 16u || (rx->reference.count > 0u && rx->reference.width != 16u)) {
        state->non_q8_any = 1u;
    }
    state->max_parity_len = new_max_par;
    state->total_obs_count += exp_tx_bits;
    state->last_rv = round->rv;
    state->last_repeat = round->repeat;
    state->seen_mask |= pair_bit;
    state->combine_count += 1u;
    state->generation += 1u;
    return BOBCAT_OK;
}

bobcat_status_t decode_entry(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_rw_t workspace, bobcat_rw_t data, bobcat_soft_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (state == nullptr || data.data == nullptr || report == nullptr ||
        !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!is_aligned_ptr(state, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef hdr_spans[5] = {
        { ctx, sizeof(*ctx), false },
        { state, sizeof(*state), false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true }
    };
    st = check_no_writable_overlaps(hdr_spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }

    uint64_t magic = 0ULL;
    memcpy(&magic, state, sizeof(magic));
    if (magic != kVaraStateMagic) {
        return BOBCAT_ERR_BAD_STATE;
    }
    if (state->self_addr != static_cast<uint64_t>(reinterpret_cast<uintptr_t>(state)) ||
        state->abi_cookie != BOBCAT_SD_ABI_VERSION) {
        return BOBCAT_ERR_BAD_STATE;
    }
    uint32_t lift = 0u;
    if (!lift_index_for_k(state->k, &lift) || state->lift_index != lift ||
        state->rate > BOBCAT_RATE_1_4 || state->max_parity_len > 3u * state->k) {
        return BOBCAT_ERR_BAD_STATE;
    }
    const size_t expected_state_bytes = 512u + static_cast<size_t>(32u * state->k);
    if (state->total_bytes != expected_state_bytes) {
        return BOBCAT_ERR_BAD_STATE;
    }
    const SpanRef full_spans[5] = {
        { ctx, sizeof(*ctx), false },
        { state, expected_state_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true }
    };
    st = check_no_writable_overlaps(full_spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < kVaraWorkspaceBytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    clear_workspace_diag(workspace);
    if (state->combine_count == 0u || state->has_policy == 0u) {
        return BOBCAT_ERR_NEED_MORE;
    }
    const size_t req_data_bytes = static_cast<size_t>((state->k - 80u) >> 3u);
    if (data.bytes < req_data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    const VaraKernelTable *vk = resolve_vara_kernels(ctx->active_isa);
    return run_bulk_decode_internal(*core_tbl, *vk, *state, workspace, data, report);
}

bobcat_status_t ack_entry(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_ro_t trusted_payload, bobcat_rw_t workspace, bobcat_rw_t coded) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (state == nullptr || trusted_payload.data == nullptr || coded.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!is_aligned_ptr(state, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef hdr_spans[5] = {
        { ctx, sizeof(*ctx), false },
        { state, sizeof(*state), false },
        { trusted_payload.data, trusted_payload.bytes, false },
        { workspace.data, workspace.bytes, true },
        { coded.data, coded.bytes, true }
    };
    st = check_no_writable_overlaps(hdr_spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }

    uint64_t magic = 0ULL;
    memcpy(&magic, state, sizeof(magic));
    if (magic != kVaraStateMagic) {
        return BOBCAT_ERR_BAD_STATE;
    }
    if (state->self_addr != static_cast<uint64_t>(reinterpret_cast<uintptr_t>(state)) ||
        state->abi_cookie != BOBCAT_SD_ABI_VERSION) {
        return BOBCAT_ERR_BAD_STATE;
    }
    uint32_t lift = 0u;
    if (!lift_index_for_k(state->k, &lift) || state->lift_index != lift ||
        state->rate > BOBCAT_RATE_1_4 || state->max_parity_len > 3u * state->k ||
        (state->control != BOBCAT_CONTROL_WAVA && state->control != BOBCAT_CONTROL_EBCH)) {
        return BOBCAT_ERR_BAD_STATE;
    }
    const size_t expected_state_bytes = 512u + static_cast<size_t>(32u * state->k);
    if (state->total_bytes != expected_state_bytes) {
        return BOBCAT_ERR_BAD_STATE;
    }
    const SpanRef full_spans[5] = {
        { ctx, sizeof(*ctx), false },
        { state, expected_state_bytes, false },
        { trusted_payload.data, trusted_payload.bytes, false },
        { workspace.data, workspace.bytes, true },
        { coded.data, coded.bytes, true }
    };
    st = check_no_writable_overlaps(full_spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < kVaraWorkspaceBytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    clear_workspace_diag(workspace);
    if (state->combine_count == 0u || state->has_policy == 0u) {
        return BOBCAT_ERR_NEED_MORE;
    }
    const size_t req_payload_bytes = static_cast<size_t>((state->k - 80u) >> 3u);
    if (trusted_payload.bytes != req_payload_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (coded.bytes < 16u) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }

    uint8_t staged_payload[256] = {};
    bobcat_soft_result_t staged_rep{};
    const VaraKernelTable *vk = resolve_vara_kernels(ctx->active_isa);
    st = run_bulk_decode_internal(
        *core_tbl, *vk, *state, workspace, { staged_payload, req_payload_bytes }, &staged_rep, /*stage_diag=*/false);
    if (st != BOBCAT_OK) {
        return st;
    }

    uint8_t diff = 0u;
    const uint8_t *tp = static_cast<const uint8_t *>(trusted_payload.data);
    for (size_t i = 0u; i < req_payload_bytes; ++i) {
        diff |= static_cast<uint8_t>(staged_payload[i] ^ tp[i]);
    }
    if (diff != 0u) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    uint8_t c64_ack[8];
    uint8_t ack16[16];
    pack_c64_bytes(
        BOBCAT_HF_ACK, state->session, state->sequence, state->lift_index,
        state->rate, state->last_rv, state->last_repeat, c64_ack);
    encode_control_128(state->control, c64_ack, ack16);
    commit_bytes_exact(coded, ack16, 16u);
    return BOBCAT_OK;
}

bobcat_status_t single_round_decode_planned(
    const bobcat_context_t *ctx,
    const bobcat_vara_hf_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = deferred::check_hdr_res1(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx == nullptr || !is_aligned_ptr(rx, alignof(bobcat_rx_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(rx, sizeof(*rx))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (rx->policy == nullptr || !is_aligned_ptr(rx->policy, alignof(bobcat_verify_policy_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(rx->policy, sizeof(*rx->policy))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (rx->data.data == nullptr || rx->data.count == 0u ||
        rx->data.count > BOBCAT_MAX_OBSERVATIONS ||
        (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    size_t rx_data_bytes = 0u;
    if (!checked_mul_size(rx->data.count, (rx->data.width == 16u ? 2u : 1u), &rx_data_bytes) ||
        !span_address_valid(rx->data.data, rx_data_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    size_t rx_ref_bytes = 0u;
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (rx->reference.data == nullptr || rx->reference.count > BOBCAT_MAX_OBSERVATIONS ||
            (rx->reference.width != 8u && rx->reference.width != 16u)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (!checked_mul_size(rx->reference.count, (rx->reference.width == 16u ? 2u : 1u), &rx_ref_bytes) ||
            !span_address_valid(rx->reference.data, rx_ref_bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
    }
    if (data.data == nullptr || report == nullptr ||
        !is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(data.data, data.bytes) ||
        !span_address_valid(report, sizeof(*report))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    st = validate_workspace_span(workspace, kVaraWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    const SpanRef spans[9] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true }
    };
    st = check_no_writable_overlaps(spans, 9u);
    if (st != BOBCAT_OK) {
        return st;
    }
    clear_workspace_diag(workspace);

    st = validate_policy(rx->policy);
    if (st != BOBCAT_OK) {
        return st;
    }
    uint32_t lift = 0u;
    st = validate_vara_params_profile(p, &lift);
    if (st != BOBCAT_OK) {
        return st;
    }
    const uint32_t exp_tx_bits = rv_transmitted_bits(p->k, p->rate, 0u);
    if (rx->data.count != exp_tx_bits) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t req_data_bytes = static_cast<size_t>((p->k - 80u) >> 3u);
    if (data.bytes < req_data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    const uint32_t min_looks = ((p->k == 128u) ? 8u : 4u) * (5u - p->rate);
    if (rx->policy->fa_bits < 24u || rx->policy->odds_bits < 20u || rx->policy->looks < min_looks) {
        return BOBCAT_ERR_CALIBRATION;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    const size_t req_state_bytes = 512u + static_cast<size_t>(32u * p->k);
    uint8_t *state_mem = arena.alloc_array<uint8_t>(req_state_bytes);
    if (state_mem == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    memset(state_mem, 0, req_state_bytes);
    bobcat_vara_state_t *s = reinterpret_cast<bobcat_vara_state_t *>(state_mem);
    s->magic = kVaraStateMagic;
    s->self_addr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(state_mem));
    s->abi_cookie = BOBCAT_SD_ABI_VERSION;
    s->total_bytes = static_cast<uint32_t>(req_state_bytes);
    s->k = p->k;
    s->lift_index = lift;
    s->rate = p->rate;
    s->control = p->control;
    s->session = p->session;
    s->sequence = p->sequence;
    s->generation = 2u;
    s->has_policy = 1u;
    s->ref_nonzero_all = 1u;
    s->pinned_policy = *rx->policy;

    const size_t rx_mark = arena.mark();
    int16_t *rx_q8 = arena.alloc_array<int16_t>(exp_tx_bits);
    if (rx_q8 == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, rx->policy->llr_scale_q16, rx_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }
    int64_t round_ref_lo = 0;
    bool round_has_nz_ref = false;
    st = ingest_and_score_reference(
        *core_tbl, rx->reference, rx->policy->llr_scale_q16, &clamped, &round_ref_lo, &round_has_nz_ref);
    if (st != BOBCAT_OK) {
        return st;
    }
    int64_t z_lo = 0, z_hi = 0, z_dis_neg_q8 = 0;
    verify::score_template_q8(*core_tbl, rx_q8, nullptr, exp_tx_bits, 0u, &z_lo, &z_hi, &z_dis_neg_q8);
    int64_t round_abs_q8 = 0;
    for (uint32_t i = 0u; i < exp_tx_bits; ++i) {
        const int32_t v = static_cast<int32_t>(rx_q8[i]);
        round_abs_q8 += (v < 0) ? -v : v;
    }
    uint32_t D[5];
    cumulative_parity_D(p->k, D);
    int32_t *sums = state_llr_sums_mut(s);
    uint32_t *visits = state_visit_counts_mut(s);
    for (uint32_t i = 0u; i < exp_tx_bits; ++i) {
        sums[i] = static_cast<int32_t>(rx_q8[i]);
        visits[i] = 1u;
    }
    arena.rewind(rx_mark);

    s->common_lo_sum_q16 = z_lo + z_dis_neg_q8 * int64_t{256};
    s->common_hi_sum_q16 = z_hi + z_dis_neg_q8 * int64_t{256};
    s->abs_llr_sum_q8 = round_abs_q8;
    s->ref_lo_sum_q16 = round_ref_lo;
    if (rx->reference.count == 0u || !round_has_nz_ref) {
        s->ref_nonzero_all = 0u;
    }
    s->ref_total_obs = static_cast<uint32_t>(rx->reference.count);
    if (clamped != 0u) {
        s->clamped_any = 1u;
    }
    if (rx->data.width != 16u || (rx->reference.count > 0u && rx->reference.width != 16u)) {
        s->non_q8_any = 1u;
    }
    s->max_parity_len = D[p->rate];
    s->total_obs_count = exp_tx_bits;
    s->last_rv = 0u;
    s->last_repeat = 0u;
    s->seen_mask = 1u;
    s->combine_count = 1u;

    const VaraKernelTable *vk = resolve_vara_kernels(ctx->active_isa);
    return run_bulk_decode_internal(
        *core_tbl, *vk, *s, workspace, data, report, /*stage_diag=*/true, &arena);
}

} // namespace bobcat::vara_hf
