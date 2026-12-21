/*
 * Bobcat (BOBCAT_1.0) — M17 Extended Golay (24,12) Hard BDD & Soft-ML Turyn Decoder
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "golay/internal.hpp"
#include "golay/kernels/common.hpp"
#include "verify/internal.hpp"

#include <string.h>

namespace bobcat::golay {

namespace {

#include "generated/short_codes.inc"

static constexpr uint8_t kA0Pos[8] = { 0, 1, 3, 5, 6, 7, 11, 12 };
static constexpr uint8_t kA1Pos[8] = { 2, 9, 19, 16, 8, 4, 14, 13 };
static constexpr uint8_t kA2Pos[8] = { 10, 17, 20, 21, 15, 23, 22, 18 };

static inline void invert_turyn_cw24(uint32_t cw24, uint32_t *out_tr, uint32_t *out_s) noexcept {
    uint32_t oct0 = 0u;
    uint32_t oct1 = 0u;
    uint32_t oct2 = 0u;
    for (uint32_t j = 0u; j < 8u; ++j) {
        oct0 |= (((cw24 >> kA0Pos[j]) & 1u) << j);
        oct1 |= (((cw24 >> kA1Pos[j]) & 1u) << j);
        oct2 |= (((cw24 >> kA2Pos[j]) & 1u) << j);
    }
    const uint32_t s0 = (oct0 >> 7u) & 1u;
    const uint32_t s1 = (oct1 >> 7u) & 1u;
    const uint32_t s2 = (oct2 >> 7u) & 1u;
    const uint32_t u0 = oct0 ^ (s0 != 0u ? 0xFFu : 0u);
    const uint32_t u1 = oct1 ^ (s1 != 0u ? 0xFFu : 0u);
    const uint32_t u2 = oct2 ^ (s2 != 0u ? 0xFFu : 0u);

    const uint32_t tr_val = u0 ^ u1 ^ u2;
    const uint32_t ha_val = u1 ^ u2;
    const uint32_t hb_val = u0 ^ u2;

    uint32_t t_idx = 0u;
    uint32_t a_idx = 0u;
    uint32_t b_idx = 0u;
    for (uint32_t i = 0u; i < 8u; ++i) {
        if (kTurynTr8[i] == tr_val) { t_idx = i; }
        if (kTurynHr8[i] == ha_val) { a_idx = i; }
        if (kTurynHr8[i] == hb_val) { b_idx = i; }
    }
    *out_tr = (a_idx << 6u) | (b_idx << 3u) | t_idx;
    *out_s = s0 | (s1 << 1u) | (s2 << 2u);
}

static inline int64_t exact_disagree24_q8(const int16_t *llr_q8_24, uint32_t cw24) noexcept {
    int64_t dis = 0;
    for (uint32_t i = 0u; i < 24u; ++i) {
        const int32_t ell = static_cast<int32_t>(llr_q8_24[i]);
        const uint32_t bit = (cw24 >> (23u - i)) & 1u;
        if (bit == 0u && ell < 0) {
            dis += static_cast<int64_t>(-ell);
        } else if (bit == 1u && ell > 0) {
            dis += static_cast<int64_t>(ell);
        }
    }
    return dis;
}

} // namespace

uint32_t m17_encode_u12(uint32_t m12) noexcept {
    return kM17EncHi8[(m12 >> 4u) & 0xFFu] ^ kM17EncLo4[m12 & 0x0Fu];
}

uint16_t m17_syndrome_u24(uint32_t w24) noexcept {
    return static_cast<uint16_t>(
        kM17SynByte0[(w24 >> 16u) & 0xFFu] ^
        kM17SynByte1[(w24 >> 8u) & 0xFFu] ^
        kM17SynByte2[w24 & 0xFFu]);
}

void m17_encode_bytes(const uint8_t *data_msb2, uint8_t *out_cw_msb3) noexcept {
    const uint32_t m12 =
        (static_cast<uint32_t>(data_msb2[0]) << 4u) |
        (static_cast<uint32_t>(data_msb2[1]) >> 4u);
    const uint32_t cw24 = m17_encode_u12(m12);
    out_cw_msb3[0] = static_cast<uint8_t>((cw24 >> 16u) & 0xFFu);
    out_cw_msb3[1] = static_cast<uint8_t>((cw24 >> 8u) & 0xFFu);
    out_cw_msb3[2] = static_cast<uint8_t>(cw24 & 0xFFu);
}

bobcat_status_t m17_decode_hard(
    const uint8_t *rx_msb3,
    uint8_t *out_data_msb2,
    uint32_t *out_corrected) noexcept {
    const uint32_t r24 =
        (static_cast<uint32_t>(rx_msb3[0]) << 16u) |
        (static_cast<uint32_t>(rx_msb3[1]) << 8u) |
        static_cast<uint32_t>(rx_msb3[2]);
    const uint16_t syn = m17_syndrome_u24(r24);
    const uint32_t leader = kM17Leader24[syn & 0xFFFu];
    if (leader == 0xFFFFFFFFu) {
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    const uint32_t c24 = r24 ^ leader;
    const uint32_t wt = swar_popcnt32(leader);
    const uint32_t m12 = (c24 >> 12u) & 0xFFFu;
    if (wt > 3u || m17_syndrome_u24(c24) != 0u || m17_encode_u12(m12) != c24) {
        return BOBCAT_ERR_INTERNAL;
    }

    out_data_msb2[0] = static_cast<uint8_t>((m12 >> 4u) & 0xFFu);
    out_data_msb2[1] = static_cast<uint8_t>((m12 & 0x0Fu) << 4u);
    *out_corrected = wt;
    return BOBCAT_OK;
}

bobcat_status_t m17_propose_soft_turyn(
    const GolayKernelTable &gk,
    const bobcat_verify_policy_t &policy,
    const int16_t *llr_q8_24,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    uint32_t cand_checked_mask,
    ArenaCursor &arena,
    bobcat_candidate_t *out_cands,
    SoftProposalOutput *out_prop) noexcept {
    const size_t saved = arena.mark();
    int32_t *w3x64 = arena.alloc_array<int32_t>(192u);
    if (w3x64 == nullptr) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t summary_u32[4] = { 0u, 0u, 0u, 0u };
    int32_t metrics_s32[2] = { 0, 0 };
    gk.turyn_ml(llr_q8_24, w3x64, summary_u32, metrics_s32);

    const int32_t corr0 = metrics_s32[0];
    const uint32_t tr_win = summary_u32[1] & 511u;
    uint32_t cw0 = 0u;
    uint32_t cw1 = 0u;
    int32_t corr1 = 0;
    gk.turyn_runner_up(w3x64, summary_u32[3], summary_u32[0], tr_win, corr0, &cw0, &cw1, &corr1);

    if (cw0 == cw1 ||
        m17_syndrome_u24(cw0) != 0u ||
        m17_syndrome_u24(cw1) != 0u ||
        m17_encode_u12((cw0 >> 12u) & 0xFFFu) != cw0 ||
        m17_encode_u12((cw1 >> 12u) & 0xFFFu) != cw1) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }

    (void)&exact_disagree24_q8;
    int64_t sum_abs_q8 = 0;
    uint32_t hard_mask24 = 0u;
    for (uint32_t i = 0u; i < 24u; ++i) {
        const int32_t ell = static_cast<int32_t>(llr_q8_24[i]);
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
        sum_abs_q8 += static_cast<int64_t>(mag);
        hard_mask24 = (hard_mask24 << 1u) | static_cast<uint32_t>(ell < 0);
    }
    const int64_t num0 = sum_abs_q8 - static_cast<int64_t>(corr0);
    const int64_t num1 = sum_abs_q8 - static_cast<int64_t>(corr1);
    if (num0 < 0 || num1 < 0 || ((num0 | num1) & 1) != 0 || num0 > num1) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }
    const int64_t dis0 = num0 >> 1;
    const int64_t dis1 = num1 >> 1;
    const uint32_t changed_bits = swar_popcnt32((cw0 ^ hard_mask24) & 0xFFFFFFu);

    static constexpr int64_t kPriorQ16 = int64_t{12} * int64_t{65536};
    const int64_t base_lo = (policy.model == BOBCAT_MODEL_SIGN ? common_lo_q16 : int64_t{0}) - kPriorQ16;
    const int64_t base_hi = (policy.model == BOBCAT_MODEL_SIGN ? common_hi_q16 : int64_t{0}) - kPriorQ16;

    out_cands[0].log_mass_lo = base_lo - dis0 * int64_t{256};
    out_cands[0].log_mass_hi = base_hi - dis0 * int64_t{256};
    out_cands[0].index = 0u;
    out_cands[0].checked = cand_checked_mask;
    out_cands[0].failed = 0u;
    out_cands[0].residual_rank = 0u;

    out_cands[1].log_mass_lo = base_lo - dis1 * int64_t{256};
    out_cands[1].log_mass_hi = base_hi - dis1 * int64_t{256};
    out_cands[1].index = 1u;
    out_cands[1].checked = cand_checked_mask;
    out_cands[1].failed = 0u;
    out_cands[1].residual_rank = 0u;

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    if (policy.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        const uint32_t *ceil_tbl = bobcat::verify::logadd_ceil_table();
        auto fast_lse_hi = [ceil_tbl](int64_t a, int64_t b) noexcept -> int64_t {
            if (a == BOBCAT_LOG_ZERO) { return b; }
            const int64_t hi = (a >= b) ? a : b;
            const int64_t lo = (a >= b) ? b : a;
            const uint64_t j = static_cast<uint64_t>(hi - lo) >> 8u;
            return hi + static_cast<int64_t>(j <= 8192u ? ceil_tbl[j] : 1u);
        };

        uint32_t tr0 = 0u, s0 = 0u, tr1 = 0u, s1 = 0u;
        invert_turyn_cw24(cw0, &tr0, &s0);
        invert_turyn_cw24(cw1, &tr1, &s1);

        auto fast_lse_hi_nz = [ceil_tbl](int64_t a, int64_t b) noexcept -> int64_t {
            const int64_t hi = (a >= b) ? a : b;
            const int64_t lo = (a >= b) ? b : a;
            const uint64_t j = static_cast<uint64_t>(hi - lo) >> 8u;
            return hi + static_cast<int64_t>(j <= 8192u ? ceil_tbl[j] : 1u);
        };

        int64_t *l_blk_cap = arena.alloc_array<int64_t>(192u);
        if (l_blk_cap == nullptr) {
            (void)arena.rewind(saved);
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        int32_t *l_blk = reinterpret_cast<int32_t *>(l_blk_cap);
        for (uint32_t idx = 0u; idx < 192u; ++idx) {
            const int32_t w = w3x64[idx];
            const uint32_t abs_w = static_cast<uint32_t>(w < 0 ? -w : w);
            l_blk[idx] = static_cast<int32_t>((abs_w << 7u) + (abs_w <= 8192u ? ceil_tbl[abs_w] : 1u));
        }

        const uint32_t tr0_base = tr0 & ~7u;
        const uint32_t tr1_base = tr1 & ~7u;
        int64_t acc_rel = BOBCAT_LOG_ZERO;
        for (uint32_t a = 0u; a < 8u; ++a) {
            const int32_t *la = l_blk + 0u * 64u + a * 8u;
            for (uint32_t b = 0u; b < 8u; ++b) {
                const uint32_t c = a ^ b;
                const int32_t *lb = l_blk + 1u * 64u + b * 8u;
                const int32_t *lc = l_blk + 2u * 64u + c * 8u;
                const uint32_t tr_base = (a << 6u) | (b << 3u);
                if (tr_base != tr0_base && tr_base != tr1_base && acc_rel != BOBCAT_LOG_ZERO) {
                    const int32_t g0 = la[0] + lb[0] + lc[0];
                    const int32_t g1 = la[1] + lb[1] + lc[1];
                    const int32_t g2 = la[2] + lb[2] + lc[2];
                    const int32_t g3 = la[3] + lb[3] + lc[3];
                    const int32_t g4 = la[4] + lb[4] + lc[4];
                    const int32_t g5 = la[5] + lb[5] + lc[5];
                    const int32_t g6 = la[6] + lb[6] + lc[6];
                    const int32_t g7 = la[7] + lb[7] + lc[7];
                    const int32_t m01 = (g0 >= g1) ? g0 : g1;
                    const int32_t m23 = (g2 >= g3) ? g2 : g3;
                    const int32_t m45 = (g4 >= g5) ? g4 : g5;
                    const int32_t m67 = (g6 >= g7) ? g6 : g7;
                    const int32_t m03 = (m01 >= m23) ? m01 : m23;
                    const int32_t m47 = (m45 >= m67) ? m45 : m67;
                    const int64_t gmax = static_cast<int64_t>((m03 >= m47) ? m03 : m47);
                    if (acc_rel >= gmax && (static_cast<uint64_t>(acc_rel - gmax) >> 8u) > 8192u) {
                        acc_rel += 8;
                    } else {
                        acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g0));
                        acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g1));
                        acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g2));
                        acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g3));
                        acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g4));
                        acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g5));
                        acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g6));
                        acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g7));
                    }
                } else {
                    for (uint32_t t = 0u; t < 8u; ++t) {
                        const uint32_t tr = tr_base | t;
                        if (tr != tr0 && tr != tr1) {
                            acc_rel = fast_lse_hi(acc_rel, static_cast<int64_t>(la[t] + lb[t] + lc[t]));
                        } else {
                            const int64_t w0 = static_cast<int64_t>(w3x64[0u * 64u + a * 8u + t]);
                            const int64_t w1 = static_cast<int64_t>(w3x64[1u * 64u + b * 8u + t]);
                            const int64_t w2 = static_cast<int64_t>(w3x64[2u * 64u + c * 8u + t]);
                            for (uint32_t s = 0u; s < 8u; ++s) {
                                if ((tr == tr0 && s == s0) || (tr == tr1 && s == s1)) {
                                    continue;
                                }
                                const int64_t c_val =
                                    ((s & 1u) != 0u ? -w0 : w0) +
                                    ((s & 2u) != 0u ? -w1 : w1) +
                                    ((s & 4u) != 0u ? -w2 : w2);
                                acc_rel = fast_lse_hi(acc_rel, c_val * int64_t{128});
                            }
                        }
                    }
                }
            }
        }
        const int64_t k_base = common_hi_q16 - kPriorQ16 - sum_abs_q8 * int64_t{128};
        omitted_hi = k_base + acc_rel;
    }

    const uint32_t m12 = (cw0 >> 12u) & 0xFFFu;
    out_prop->cand_count = 2u;
    out_prop->trials = 1u;
    out_prop->iterations = 0u;
    out_prop->corrected_bits = changed_bits;
    out_prop->best_disagree_q8 = dis0;
    out_prop->second_disagree_q8 = dis1;
    out_prop->omitted_hi_q16 = omitted_hi;
    out_prop->best_data_msb[0] = static_cast<uint8_t>((m12 >> 4u) & 0xFFu);
    out_prop->best_data_msb[1] = static_cast<uint8_t>((m12 & 0x0Fu) << 4u);
    out_prop->best_wire_msb[0] = static_cast<uint8_t>((cw0 >> 16u) & 0xFFu);
    out_prop->best_wire_msb[1] = static_cast<uint8_t>((cw0 >> 8u) & 0xFFu);
    out_prop->best_wire_msb[2] = static_cast<uint8_t>(cw0 & 0xFFu);

    (void)arena.rewind(saved);
    return BOBCAT_OK;
}


bobcat_status_t m17_propose_soft_halfspace(
    const bobcat_verify_policy_t &policy,
    const int16_t *llr_q8_24,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    uint32_t cand_checked_mask,
    ArenaCursor &arena,
    bobcat_candidate_t *out_cands,
    SoftProposalOutput *out_prop) noexcept {
    const size_t saved = arena.mark();
    uint64_t *top_keys = arena.alloc_array<uint64_t>(64u);
    if (top_keys == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t byte_dis[3][256];
    for (uint32_t b = 0u; b < 3u; ++b) {
        const int16_t *lb = llr_q8_24 + b * 8u;
        for (uint32_t v = 0u; v < 256u; ++v) {
            uint32_t d = 0u;
            for (uint32_t k = 0u; k < 8u; ++k) {
                const int32_t ell = static_cast<int32_t>(lb[k]);
                const uint32_t bit = (v >> (7u - k)) & 1u;
                d += static_cast<uint32_t>((bit == 0u) ? ((ell < 0) ? -ell : 0) : ((ell > 0) ? ell : 0));
            }
            byte_dis[b][v] = d;
        }
    }

    const bool analytic = (policy.tail_mode == BOBCAT_TAIL_ANALYTIC);
    const uint32_t *ceil_tbl = bobcat::verify::logadd_ceil_table();
    auto push_key = [&](uint64_t *heap, uint32_t *cnt_ptr, uint64_t key, int64_t *omitted_ptr) noexcept {
        uint32_t cnt = *cnt_ptr;
        if (cnt < 64u) {
            uint32_t idx = cnt++;
            while (idx > 0u) {
                const uint32_t parent = (idx - 1u) >> 1u;
                if (heap[parent] >= key) break;
                heap[idx] = heap[parent];
                idx = parent;
            }
            heap[idx] = key;
            *cnt_ptr = cnt;
            return;
        }
        if (key >= heap[0]) {
            if (analytic) {
                const int64_t dis = static_cast<int64_t>(key >> 16u);
                *omitted_ptr = bobcat::verify::logadd_hi_q16(*omitted_ptr, -dis * int64_t{256});
            }
            return;
        }
        if (analytic) {
            const int64_t ev_dis = static_cast<int64_t>(heap[0] >> 16u);
            *omitted_ptr = bobcat::verify::logadd_hi_q16(*omitted_ptr, -ev_dis * int64_t{256});
        }
        uint32_t idx = 0u;
        for (;;) {
            const uint32_t left = (idx << 1u) + 1u;
            if (left >= 64u) break;
            const uint32_t right = left + 1u;
            const uint32_t child = (right < 64u && heap[right] > heap[left]) ? right : left;
            if (key >= heap[child]) break;
            heap[idx] = heap[child];
            idx = child;
        }
        heap[idx] = key;
    };

    uint32_t top_cnt = 0u;
    int64_t omitted_rel = BOBCAT_LOG_ZERO;
    // Half-space MSB == 0 corresponds strictly to m12 in 0..2047 (2048 codewords, prior 2^-11).
    for (uint32_t m12 = 0u; m12 < 2048u; ++m12) {
        const uint32_t cw24 = m17_encode_u12(m12);
        const uint32_t dis =
            byte_dis[0][(cw24 >> 16u) & 0xFFu] +
            byte_dis[1][(cw24 >> 8u) & 0xFFu] +
            byte_dis[2][cw24 & 0xFFu];
        const uint64_t key = (static_cast<uint64_t>(dis) << 16u) | static_cast<uint64_t>(m12);
        push_key(top_keys, &top_cnt, key, &omitted_rel);
    }

    for (uint32_t i = 1u; i < top_cnt; ++i) {
        const uint64_t v = top_keys[i];
        uint32_t j = i;
        while (j > 0u && v < top_keys[j - 1u]) {
            top_keys[j] = top_keys[j - 1u];
            --j;
        }
        top_keys[j] = v;
    }

    const uint32_t win_m12 = static_cast<uint32_t>(top_keys[0] & 0xFFFFULL);
    const uint32_t win_cw24 = m17_encode_u12(win_m12);
    const int64_t win_dis = static_cast<int64_t>(top_keys[0] >> 16u);
    if (m17_syndrome_u24(win_cw24) != 0u || exact_disagree24_q8(llr_q8_24, win_cw24) != win_dis) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }

    static constexpr int64_t kHalfPriorQ16 = int64_t{11} * int64_t{65536};
    const int64_t base_lo = (policy.model == BOBCAT_MODEL_SIGN ? common_lo_q16 : int64_t{0}) - kHalfPriorQ16;
    const int64_t base_hi = (policy.model == BOBCAT_MODEL_SIGN ? common_hi_q16 : int64_t{0}) - kHalfPriorQ16;
    for (uint32_t i = 0u; i < top_cnt; ++i) {
        const int64_t dis_i = static_cast<int64_t>(top_keys[i] >> 16u);
        out_cands[i] = { base_lo - dis_i * int64_t{256}, base_hi - dis_i * int64_t{256}, i, cand_checked_mask, 0u, 0u };
    }

    uint32_t chg = 0u;
    for (uint32_t i = 0u; i < 24u; ++i) {
        const uint32_t hard_b = (llr_q8_24[i] < 0) ? 1u : 0u;
        chg += (((win_cw24 >> (23u - i)) & 1u) ^ hard_b);
    }

    out_prop->cand_count = top_cnt;
    out_prop->trials = 1u;
    out_prop->iterations = 0u;
    out_prop->corrected_bits = chg;
    out_prop->best_disagree_q8 = win_dis;
    out_prop->second_disagree_q8 = (top_cnt >= 2u) ? static_cast<int64_t>(top_keys[1] >> 16u) : INT64_MAX;
    out_prop->omitted_hi_q16 = (analytic && omitted_rel != BOBCAT_LOG_ZERO)
        ? ((common_hi_q16 - kHalfPriorQ16) + omitted_rel)
        : BOBCAT_LOG_ZERO;
    out_prop->best_data_msb[0] = static_cast<uint8_t>((win_m12 >> 4u) & 0xFFu);
    out_prop->best_data_msb[1] = static_cast<uint8_t>((win_m12 & 0x0Fu) << 4u);
    out_prop->best_wire_msb[0] = static_cast<uint8_t>((win_cw24 >> 16u) & 0xFFu);
    out_prop->best_wire_msb[1] = static_cast<uint8_t>((win_cw24 >> 8u) & 0xFFu);
    out_prop->best_wire_msb[2] = static_cast<uint8_t>(win_cw24 & 0xFFu);
    out_prop->is_complete = false;
    (void)ceil_tbl;
    (void)arena.rewind(saved);
    return BOBCAT_OK;
}

void m17_look_competing_bounds(
    const GolayKernelTable &gk,
    const bobcat_verify_policy_t &policy,
    const int16_t *adj_llr_q8_32,
    int64_t sum_abs_q8,
    int64_t common_hi_q16,
    int32_t *w3x64_scratch,
    int32_t *l_blk_scratch,
    int64_t *out_best_cand_hi_q16,
    int64_t *out_total_mass_hi_q16) noexcept {
    uint32_t summary_u32[4] = { 0u, 0u, 0u, 0u };
    int32_t metrics_s32[2] = { 0, 0 };
    gk.turyn_ml(adj_llr_q8_32, w3x64_scratch, summary_u32, metrics_s32);
    if (summary_u32[3] != 0u) {
        const uint8_t *src_b = reinterpret_cast<const uint8_t *>(w3x64_scratch);
        for (int i = 191; i >= 0; --i) {
            int16_t v16 = 0;
            memcpy(&v16, src_b + static_cast<size_t>(i) * sizeof(int16_t), sizeof(int16_t));
            w3x64_scratch[i] = static_cast<int32_t>(v16);
        }
    }

    static constexpr int64_t kPriorQ16 = int64_t{12} * int64_t{65536};
    const int64_t dis0 = (sum_abs_q8 - static_cast<int64_t>(metrics_s32[0])) >> 1u;
    const int64_t base_hi = (policy.model == BOBCAT_MODEL_SIGN ? common_hi_q16 : int64_t{0}) - kPriorQ16;
    *out_best_cand_hi_q16 = base_hi - dis0 * int64_t{256};

    if (policy.tail_mode != BOBCAT_TAIL_ANALYTIC) {
        *out_total_mass_hi_q16 = BOBCAT_LOG_ZERO;
        return;
    }

    const uint32_t *ceil_tbl = bobcat::verify::logadd_ceil_table();
    auto fast_lse_hi_nz = [ceil_tbl](int64_t a, int64_t b) noexcept -> int64_t {
        const int64_t hi = (a >= b) ? a : b;
        const int64_t lo = (a >= b) ? b : a;
        const uint64_t j = static_cast<uint64_t>(hi - lo) >> 8u;
        return hi + static_cast<int64_t>(j <= 8192u ? ceil_tbl[j] : 1u);
    };

    for (uint32_t idx = 0u; idx < 192u; ++idx) {
        const int32_t w = w3x64_scratch[idx];
        const uint32_t abs_w = static_cast<uint32_t>(w < 0 ? -w : w);
        l_blk_scratch[idx] = static_cast<int32_t>((abs_w << 7u) + (abs_w <= 8192u ? ceil_tbl[abs_w] : 1u));
    }

    int64_t acc_rel = BOBCAT_LOG_ZERO;
    for (uint32_t a = 0u; a < 8u; ++a) {
        const int32_t *la = l_blk_scratch + 0u * 64u + a * 8u;
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t c = a ^ b;
            const int32_t *lb = l_blk_scratch + 1u * 64u + b * 8u;
            const int32_t *lc = l_blk_scratch + 2u * 64u + c * 8u;
            if (acc_rel != BOBCAT_LOG_ZERO) {
                const int32_t g0 = la[0] + lb[0] + lc[0];
                const int32_t g1 = la[1] + lb[1] + lc[1];
                const int32_t g2 = la[2] + lb[2] + lc[2];
                const int32_t g3 = la[3] + lb[3] + lc[3];
                const int32_t g4 = la[4] + lb[4] + lc[4];
                const int32_t g5 = la[5] + lb[5] + lc[5];
                const int32_t g6 = la[6] + lb[6] + lc[6];
                const int32_t g7 = la[7] + lb[7] + lc[7];
                const int32_t m01 = (g0 >= g1) ? g0 : g1;
                const int32_t m23 = (g2 >= g3) ? g2 : g3;
                const int32_t m45 = (g4 >= g5) ? g4 : g5;
                const int32_t m67 = (g6 >= g7) ? g6 : g7;
                const int32_t m03 = (m01 >= m23) ? m01 : m23;
                const int32_t m47 = (m45 >= m67) ? m45 : m67;
                const int64_t gmax = static_cast<int64_t>((m03 >= m47) ? m03 : m47);
                if (acc_rel >= gmax && (static_cast<uint64_t>(acc_rel - gmax) >> 8u) > 8192u) {
                    acc_rel += 8;
                } else {
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g0));
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g1));
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g2));
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g3));
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g4));
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g5));
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g6));
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(g7));
                }
            } else {
                acc_rel = static_cast<int64_t>(la[0] + lb[0] + lc[0]);
                for (uint32_t t = 1u; t < 8u; ++t) {
                    acc_rel = fast_lse_hi_nz(acc_rel, static_cast<int64_t>(la[t] + lb[t] + lc[t]));
                }
            }
        }
    }
    *out_total_mass_hi_q16 = (common_hi_q16 - kPriorQ16) + acc_rel - (sum_abs_q8 * int64_t{128});
}

} // namespace bobcat::golay
