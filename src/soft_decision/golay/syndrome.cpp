/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Short Block Encoders, Hard BDD, Reduced Syndrome Trellises & Enumerators
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "golay/internal.hpp"
#include "core/bitspan.hpp"
#include "verify/internal.hpp"

#include <string.h>

namespace bobcat::golay {

namespace {

#include "generated/short_codes.inc"

struct ShortQrCodebooks {
    uint16_t format15[32];
    uint32_t version18[34];
};

consteval uint32_t ce_short_bch_rem(uint32_t shifted, uint32_t gen, uint32_t gen_deg) noexcept {
    uint32_t v = shifted;
    for (int bit = 31; bit >= static_cast<int>(gen_deg); --bit) {
        if (((v >> static_cast<uint32_t>(bit)) & 1u) != 0u) {
            v ^= (gen << (static_cast<uint32_t>(bit) - gen_deg));
        }
    }
    return v;
}

consteval ShortQrCodebooks build_short_qr_codebooks() noexcept {
    ShortQrCodebooks cb{};
    for (uint32_t a = 0u; a < 32u; ++a) {
        const uint32_t sh = a << 10u;
        cb.format15[a] = static_cast<uint16_t>((sh ^ ce_short_bch_rem(sh, 0x537u, 10u)) ^ 0x5412u);
    }
    for (uint32_t idx = 0u; idx < 34u; ++idx) {
        const uint32_t v = 7u + idx;
        const uint32_t sh = v << 12u;
        cb.version18[idx] = (sh ^ ce_short_bch_rem(sh, 0x1f25u, 12u));
    }
    return cb;
}

static constexpr ShortQrCodebooks kShortQrCb = build_short_qr_codebooks();

struct TrellisDescriptor {
    uint32_t n_steps;
    uint32_t peak_step;
    const uint8_t *order;
    const uint16_t *cut_sizes;
    const uint8_t *step_ops;
    const uint16_t *step_cur_sz;
    const uint16_t *step_nxt_sz;
    const uint16_t *step_delta;
    const uint16_t *bridge_src0;
    const uint16_t *bridge_src1;
};

static const TrellisDescriptor kTrellisPocsag32 = {
    32u, 15u, kTrellisPocsag32Order, kTrellisPocsag32CutSizes,
    kTrellisPocsag32StepOps, kTrellisPocsag32StepCurSz, kTrellisPocsag32StepNxtSz,
    kTrellisPocsag32StepDelta, kTrellisPocsag32BridgeSrc0, kTrellisPocsag32BridgeSrc1
};

static const TrellisDescriptor kTrellisPocsag31 = {
    31u, 10u, kTrellisPocsag31Order, kTrellisPocsag31CutSizes,
    kTrellisPocsag31StepOps, kTrellisPocsag31StepCurSz, kTrellisPocsag31StepNxtSz,
    kTrellisPocsag31StepDelta, kTrellisPocsag31BridgeSrc0, kTrellisPocsag31BridgeSrc1
};

static const TrellisDescriptor kTrellisBt15 = {
    15u, 6u, kTrellisBt15Order, kTrellisBt15CutSizes,
    kTrellisBt15StepOps, kTrellisBt15StepCurSz, kTrellisBt15StepNxtSz,
    kTrellisBt15StepDelta, kTrellisBt15BridgeSrc0, kTrellisBt15BridgeSrc1
};

static const TrellisDescriptor kTrellisTc63 = {
    63u, 7u, kTrellisTc63Order, kTrellisTc63CutSizes,
    kTrellisTc63StepOps, kTrellisTc63StepCurSz, kTrellisTc63StepNxtSz,
    kTrellisTc63StepDelta, kTrellisTc63BridgeSrc0, kTrellisTc63BridgeSrc1
};

static inline uint32_t read_be32(const uint8_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24u) |
           (static_cast<uint32_t>(p[1]) << 16u) |
           (static_cast<uint32_t>(p[2]) << 8u) |
           static_cast<uint32_t>(p[3]);
}

static inline void write_be32(uint8_t *p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
    p[3] = static_cast<uint8_t>(v & 0xFFu);
}

static inline uint64_t read_be64(const uint8_t *p) noexcept {
    return (static_cast<uint64_t>(read_be32(p)) << 32u) |
           static_cast<uint64_t>(read_be32(p + 4u));
}

static inline void write_be64(uint8_t *p, uint64_t v) noexcept {
    write_be32(p, static_cast<uint32_t>(v >> 32u));
    write_be32(p + 4u, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
}

static inline uint32_t pocsag_encode32_u21(uint32_t m21) noexcept {
    return kPocsagEncB0[(m21 >> 13u) & 0xFFu] ^
           kPocsagEncB1[(m21 >> 5u) & 0xFFu] ^
           kPocsagEncB2[m21 & 0x1Fu];
}

static inline uint16_t pocsag31_syndrome_msb32(uint32_t w31_msb32) noexcept {
    return static_cast<uint16_t>(
        kPocsag31SynBytes[0u * 256u + ((w31_msb32 >> 24u) & 0xFFu)] ^
        kPocsag31SynBytes[1u * 256u + ((w31_msb32 >> 16u) & 0xFFu)] ^
        kPocsag31SynBytes[2u * 256u + ((w31_msb32 >> 8u) & 0xFFu)] ^
        kPocsag31SynBytes[3u * 256u + (w31_msb32 & 0xFFu)]);
}

static inline uint16_t pocsag32_syndrome_u32(uint32_t w32) noexcept {
    return static_cast<uint16_t>(
        kPocsag32SynBytes[0u * 256u + ((w32 >> 24u) & 0xFFu)] ^
        kPocsag32SynBytes[1u * 256u + ((w32 >> 16u) & 0xFFu)] ^
        kPocsag32SynBytes[2u * 256u + ((w32 >> 8u) & 0xFFu)] ^
        kPocsag32SynBytes[3u * 256u + (w32 & 0xFFu)]);
}

static inline uint32_t rem_bt15_u15(uint32_t v15) noexcept {
    for (int b = 14; b >= 5; --b) {
        if (((v15 >> static_cast<uint32_t>(b)) & 1u) != 0u) {
            v15 ^= (0x35u << static_cast<uint32_t>(b - 5));
        }
    }
    return v15 & 0x1Fu;
}

static inline uint64_t rem_p25_u63(uint64_t v63) noexcept {
    static constexpr uint64_t kGenP25 = 0xCD930BDD3B2BULL;
    for (int b = 62; b >= 47; --b) {
        if (((v63 >> static_cast<uint32_t>(b)) & 1ULL) != 0ULL) {
            v63 ^= (kGenP25 << static_cast<uint32_t>(b - 47));
        }
    }
    return v63 & ((1ULL << 47u) - 1ULL);
}

static inline void bt_hec_encode_bytes(uint32_t m10, uint32_t uap8, uint8_t *out_cw7) noexcept {
    const uint32_t hec8 = static_cast<uint32_t>(kBtHecHdr0[m10 & 0x3FFu] ^ kBtHecUap0[uap8 & 0xFFu]);
    const uint32_t h18 = ((m10 & 0x3FFu) << 8u) | hec8;
    memset(out_cw7, 0, 7u);
    for (uint32_t j = 0u; j < 18u; ++j) {
        if (((h18 >> (17u - j)) & 1u) != 0u) {
            for (uint32_t r = 0u; r < 3u; ++r) {
                const uint32_t w = j * 3u + r;
                out_cw7[w >> 3u] = static_cast<uint8_t>(out_cw7[w >> 3u] | (1u << (7u - (w & 7u))));
            }
        }
    }
}

static inline uint8_t tc63_syndrome_u64msb(uint64_t u64_msb) noexcept {
    uint8_t syn = 0u;
    for (uint32_t b = 0u; b < 8u; ++b) {
        const uint32_t byte_v = static_cast<uint32_t>((u64_msb >> (56u - 8u * b)) & 0xFFULL);
        syn ^= kTc63SynBytes[b * 256u + byte_v];
    }
    return syn;
}

static inline int64_t disagree_packed_msb_q8(
    const int16_t *llr_q8, const uint8_t *wire_msb, uint32_t bits) noexcept {
    int64_t dis = 0;
    for (uint32_t i = 0u; i < bits; ++i) {
        const int32_t ell = static_cast<int32_t>(llr_q8[i]);
        const uint32_t b = bit_get_msb(wire_msb, i);
        if (b == 0u && ell < 0) {
            dis += static_cast<int64_t>(-ell);
        } else if (b == 1u && ell > 0) {
            dis += static_cast<int64_t>(ell);
        }
    }
    return dis;
}

static inline uint32_t count_hard_changes_msb(
    const int16_t *llr_q8, const uint8_t *wire_msb, uint32_t bits) noexcept {
    uint32_t chg = 0u;
    for (uint32_t i = 0u; i < bits; ++i) {
        const uint32_t hard_b = (llr_q8[i] < 0) ? 1u : 0u;
        if (bit_get_msb(wire_msb, i) != hard_b) {
            ++chg;
        }
    }
    return chg;
}

static inline void pack_bits_array_msb(
    const uint8_t *bit_arr, uint32_t bits, uint8_t *out_msb, uint32_t out_bytes) noexcept {
    memset(out_msb, 0, out_bytes);
    for (uint32_t i = 0u; i < bits; ++i) {
        if (bit_arr[i] != 0u) {
            out_msb[i >> 3u] = static_cast<uint8_t>(out_msb[i >> 3u] | (1u << (7u - (i & 7u))));
        }
    }
}

static inline int64_t inline_logadd_hi_q16(
    int64_t a, int64_t b, const uint32_t *ceil_tbl) noexcept {
    if (a == BOBCAT_LOG_ZERO) {
        return b;
    }
    if (b == BOBCAT_LOG_ZERO) {
        return a;
    }
    const int64_t hi = (a >= b) ? a : b;
    const int64_t lo = (a >= b) ? b : a;
    const uint64_t gap = static_cast<uint64_t>(hi - lo);
    const uint64_t j_floor = gap >> 8u;
    const int64_t corr = (j_floor <= 8192u)
        ? static_cast<int64_t>(ceil_tbl[j_floor])
        : int64_t{1};
    return hi + corr;
}

struct TrieNode {
    int32_t child[2];
};

struct TrieDfsFrame {
    uint16_t t;
    uint16_t idx;
    int32_t node;
    int64_t rel_q16;
};

static inline int32_t fast_logadd_hi_s32(
    int32_t a, int32_t b, const uint32_t *ceil_tbl) noexcept {
    const int32_t hi = (a >= b) ? a : b;
    const int32_t lo = (a >= b) ? b : a;
    const uint32_t j = static_cast<uint32_t>(hi - lo) >> 8u;
    return hi + static_cast<int32_t>(j <= 8192u ? ceil_tbl[j] : 1u);
}

static bobcat_status_t trellis_omitted_analytic_only(
    const TrellisDescriptor &tr,
    const uint32_t *cut_offsets,
    uint32_t total_slots,
    const int16_t *llr_trellis_q8,
    const uint8_t (*cand_bits_wire)[64],
    uint32_t cand_count,
    ArenaCursor &arena,
    int64_t *out_omitted_rel_q16,
    bool strict_half_bit0 = false) noexcept {
    static constexpr int32_t kLogZero32 = INT32_MIN;
    int32_t *bwd_lse = arena.alloc_array<int32_t>(total_slots);
    int16_t *bridge_out = arena.alloc_array<int16_t>(4096u);
    const uint32_t n = tr.n_steps;
    const size_t max_nodes = static_cast<size_t>(cand_count) * static_cast<size_t>(n) + 2u;
    TrieNode *trie = arena.alloc_array<TrieNode>(max_nodes);
    TrieDfsFrame *dfs_stack = arena.alloc_array<TrieDfsFrame>(max_nodes);
    if (bwd_lse == nullptr || bridge_out == nullptr || trie == nullptr || dfs_stack == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const uint32_t *ceil_tbl = bobcat::verify::logadd_ceil_table();
    auto add_edge_bwd = [](int32_t edge_hi, int32_t nxt_val) noexcept -> int32_t {
        if (edge_hi == kLogZero32 || nxt_val == kLogZero32) {
            return kLogZero32;
        }
        return edge_hi + nxt_val;
    };
    auto lse_bwd = [ceil_tbl](int32_t a, int32_t b) noexcept -> int32_t {
        if (a == kLogZero32) {
            return b;
        }
        if (b == kLogZero32) {
            return a;
        }
        return fast_logadd_hi_s32(a, b, ceil_tbl);
    };

    bwd_lse[cut_offsets[n]] = 0;

    for (uint32_t rev = 0u; rev < n; ++rev) {
        const uint32_t t = n - 1u - rev;
        const bool forbid_b1 = strict_half_bit0 && (tr.order[t] == 0u);
        const int32_t ell = static_cast<int32_t>(llr_trellis_q8[tr.order[t]]);
        const int32_t e0_hi = -((ell < 0) ? -ell : 0) * 256;
        const int32_t e1_hi = forbid_b1 ? kLogZero32 : (-((ell > 0) ? ell : 0) * 256);

        int32_t *cur_l = bwd_lse + cut_offsets[t];
        const int32_t *nxt_l = bwd_lse + cut_offsets[t + 1u];
        const uint8_t op = tr.step_ops[t];
        const uint32_t cur_sz = tr.step_cur_sz[t];
        const uint32_t nxt_sz = tr.step_nxt_sz[t];

        if (op == 0u) {
            for (uint32_t s = 0u; s < cur_sz; ++s) {
                cur_l[s] = lse_bwd(
                    add_edge_bwd(e0_hi, nxt_l[s]),
                    add_edge_bwd(e1_hi, nxt_l[s + cur_sz]));
            }
        } else if (op == 1u) {
            const uint32_t delta = tr.step_delta[t];
            for (uint32_t s = 0u; s < cur_sz; ++s) {
                cur_l[s] = lse_bwd(
                    add_edge_bwd(e0_hi, nxt_l[s]),
                    add_edge_bwd(e1_hi, nxt_l[s ^ delta]));
            }
        } else if (op == 2u) {
            for (uint32_t dst = 0u; dst < nxt_sz; ++dst) {
                const int32_t nl = nxt_l[dst];
                cur_l[dst] = add_edge_bwd(e0_hi, nl);
                cur_l[dst + nxt_sz] = add_edge_bwd(e1_hi, nl);
            }
        } else {
            for (uint32_t i = 0u; i < cur_sz * 2u; ++i) {
                bridge_out[i] = -1;
            }
            for (uint32_t s = 0u; s < cur_sz; ++s) {
                cur_l[s] = kLogZero32;
            }
            for (uint32_t dst = 0u; dst < nxt_sz; ++dst) {
                const uint32_t s0 = tr.bridge_src0[dst];
                const uint32_t s1 = tr.bridge_src1[dst];
                bridge_out[s0 * 2u + 0u] = static_cast<int16_t>(dst);
                if (!forbid_b1) {
                    bridge_out[s1 * 2u + 1u] = static_cast<int16_t>(dst);
                }
                const int32_t v0 = add_edge_bwd(e0_hi, nxt_l[dst]);
                const int32_t lane_word_1 = add_edge_bwd(e1_hi, nxt_l[dst]);
                cur_l[s0] = lse_bwd(cur_l[s0], v0);
                cur_l[s1] = lse_bwd(cur_l[s1], lane_word_1);
            }
        }
    }

    auto step_forward = [&](uint32_t t, uint32_t idx, uint8_t bit) noexcept -> int32_t {
        if (strict_half_bit0 && tr.order[t] == 0u && bit != 0u) {
            return -1;
        }
        const uint8_t op = tr.step_ops[t];
        if (op == 0u) {
            return static_cast<int32_t>(bit == 0u ? idx : (idx + tr.step_cur_sz[t]));
        }
        if (op == 1u) {
            return static_cast<int32_t>(bit == 0u ? idx : (idx ^ tr.step_delta[t]));
        }
        if (op == 2u) {
            const uint32_t nsz = tr.step_nxt_sz[t];
            if (idx < nsz) {
                return (bit == 0u) ? static_cast<int32_t>(idx) : -1;
            }
            return (bit == 1u) ? static_cast<int32_t>(idx - nsz) : -1;
        }
        return static_cast<int32_t>(bridge_out[idx * 2u + bit]);
    };

    trie[0].child[0] = -1;
    trie[0].child[1] = -1;
    int32_t node_cnt = 1;

    for (uint32_t c = 0u; c < cand_count; ++c) {
        int32_t cur = 0;
        for (uint32_t t = 0u; t < n; ++t) {
            const uint8_t b = cand_bits_wire[c][tr.order[t]];
            int32_t nxt_node = trie[cur].child[b];
            if (nxt_node < 0) {
                nxt_node = node_cnt++;
                trie[nxt_node].child[0] = -1;
                trie[nxt_node].child[1] = -1;
                trie[cur].child[b] = nxt_node;
            }
            cur = nxt_node;
        }
    }

    int64_t omitted_rel = BOBCAT_LOG_ZERO;
    size_t sp = 0u;
    dfs_stack[sp++] = { 0u, 0u, 0, 0 };

    while (sp > 0u) {
        const TrieDfsFrame fr = dfs_stack[--sp];
        const uint32_t t = fr.t;
        const int32_t ell = static_cast<int32_t>(llr_trellis_q8[tr.order[t]]);
        const int32_t c0 = (ell < 0) ? -ell : 0;
        const int32_t c1 = (ell > 0) ? ell : 0;

        for (uint8_t b = 0u; b < 2u; ++b) {
            const int32_t nxt_idx = step_forward(t, fr.idx, b);
            if (nxt_idx < 0) {
                continue;
            }
            const int64_t edge_q16 = -static_cast<int64_t>(b == 0u ? c0 : c1) * int64_t{256};
            const int64_t br_rel = fr.rel_q16 + edge_q16;
            const int32_t ch = trie[fr.node].child[b];
            if (ch < 0) {
                const int32_t sub_bwd = bwd_lse[cut_offsets[t + 1u] + static_cast<uint32_t>(nxt_idx)];
                if (sub_bwd != kLogZero32) {
                    const int64_t sub_hi = br_rel + static_cast<int64_t>(sub_bwd);
                    omitted_rel = inline_logadd_hi_q16(omitted_rel, sub_hi, ceil_tbl);
                }
            } else if (t + 1u < n) {
                dfs_stack[sp++] = {
                    static_cast<uint16_t>(t + 1u),
                    static_cast<uint16_t>(nxt_idx),
                    ch,
                    br_rel
                };
            }
        }
    }
    *out_omitted_rel_q16 = omitted_rel;
    return BOBCAT_OK;
}

static void syndrome_acs_halfspace_bit0(
    const TrellisDescriptor &tr,
    const uint32_t *cut_offsets,
    const int16_t *llr_q8,
    int32_t *fwd_layers,
    uint8_t *survivors,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8,
    uint8_t *out_second_bits_wire,
    int64_t *out_second_disagree_q8) noexcept {
    static constexpr int32_t kForbidCost32 = int32_t{1} << 28;
    const uint32_t n_steps = tr.n_steps;
    fwd_layers[0] = 0;
    for (uint32_t t = 0u; t < n_steps; ++t) {
        const int32_t ell = static_cast<int32_t>(llr_q8[tr.order[t]]);
        const int32_t c0 = (ell < 0) ? -ell : 0;
        const int32_t c1 = (tr.order[t] == 0u) ? kForbidCost32 : ((ell > 0) ? ell : 0);
        const int32_t *cur = fwd_layers + cut_offsets[t];
        int32_t *nxt = fwd_layers + cut_offsets[t + 1u];
        uint8_t *surv = survivors + cut_offsets[t + 1u];
        const uint8_t op = tr.step_ops[t];
        const uint32_t cur_sz = tr.step_cur_sz[t];
        const uint32_t nxt_sz = tr.step_nxt_sz[t];
        if (op == 0u) {
            for (uint32_t i = 0u; i < cur_sz; ++i) {
                const int32_t v = cur[i];
                nxt[i] = v + c0;
                surv[i] = 0u;
                nxt[i + cur_sz] = v + c1;
                surv[i + cur_sz] = 1u;
            }
        } else if (op == 1u) {
            const uint32_t delta = tr.step_delta[t];
            for (uint32_t i = 0u; i < nxt_sz; ++i) {
                const int32_t v0 = cur[i] + c0;
                const int32_t lane_word_1 = cur[i ^ delta] + c1;
                const bool p1 = (lane_word_1 < v0);
                nxt[i] = p1 ? lane_word_1 : v0;
                surv[i] = p1 ? 1u : 0u;
            }
        } else if (op == 2u) {
            for (uint32_t i = 0u; i < nxt_sz; ++i) {
                const int32_t v0 = cur[i] + c0;
                const int32_t lane_word_1 = cur[i + nxt_sz] + c1;
                const bool p1 = (lane_word_1 < v0);
                nxt[i] = p1 ? lane_word_1 : v0;
                surv[i] = p1 ? 1u : 0u;
            }
        } else {
            for (uint32_t i = 0u; i < nxt_sz; ++i) {
                const int32_t v0 = cur[tr.bridge_src0[i]] + c0;
                const int32_t lane_word_1 = cur[tr.bridge_src1[i]] + c1;
                const bool p1 = (lane_word_1 < v0);
                nxt[i] = p1 ? lane_word_1 : v0;
                surv[i] = p1 ? 1u : 0u;
            }
        }
    }

    *out_best_disagree_q8 = fwd_layers[cut_offsets[n_steps]];
    uint16_t win_state[65];
    win_state[n_steps] = 0u;
    for (uint32_t rev = 0u; rev < n_steps; ++rev) {
        const uint32_t t = n_steps - 1u - rev;
        const uint32_t idx = win_state[t + 1u];
        const uint8_t b = survivors[cut_offsets[t + 1u] + idx];
        out_bits_wire[tr.order[t]] = b;
        const uint8_t op = tr.step_ops[t];
        if (op == 0u) {
            win_state[t] = static_cast<uint16_t>(b == 0u ? idx : (idx - tr.step_cur_sz[t]));
        } else if (op == 1u) {
            win_state[t] = static_cast<uint16_t>(b == 0u ? idx : (idx ^ tr.step_delta[t]));
        } else if (op == 2u) {
            win_state[t] = static_cast<uint16_t>(b == 0u ? idx : (idx + tr.step_nxt_sz[t]));
        } else {
            win_state[t] = (b == 0u) ? tr.bridge_src0[idx] : tr.bridge_src1[idx];
        }
    }

    int64_t best_sec = INT64_MAX;
    uint32_t best_merge_t = n_steps;
    uint32_t best_src_alt = 0u;
    uint8_t best_b_alt = 0u;
    for (uint32_t t = 0u; t < n_steps; ++t) {
        const uint8_t op = tr.step_ops[t];
        if (op == 0u) {
            continue;
        }
        const uint32_t dst = win_state[t + 1u];
        const uint8_t b_win = survivors[cut_offsets[t + 1u] + dst];
        const uint8_t b_alt = static_cast<uint8_t>(1u ^ b_win);
        if (tr.order[t] == 0u && b_alt != 0u) {
            continue;
        }
        uint32_t src_alt = 0u;
        if (op == 1u) {
            src_alt = (b_alt == 0u) ? dst : (dst ^ static_cast<uint32_t>(tr.step_delta[t]));
        } else if (op == 2u) {
            src_alt = (b_alt == 0u) ? dst : (dst + static_cast<uint32_t>(tr.step_nxt_sz[t]));
        } else {
            src_alt = (b_alt == 0u) ? static_cast<uint32_t>(tr.bridge_src0[dst])
                                    : static_cast<uint32_t>(tr.bridge_src1[dst]);
        }
        if (fwd_layers[cut_offsets[t] + src_alt] >= kForbidCost32) {
            continue;
        }
        const int32_t ell = static_cast<int32_t>(llr_q8[tr.order[t]]);
        const int32_t edge_alt = (b_alt == 0u) ? ((ell < 0) ? -ell : 0) : ((ell > 0) ? ell : 0);
        const int64_t suffix_win = static_cast<int64_t>(*out_best_disagree_q8) -
                                   static_cast<int64_t>(fwd_layers[cut_offsets[t + 1u] + dst]);
        const int64_t c_alt = static_cast<int64_t>(fwd_layers[cut_offsets[t] + src_alt]) +
                              static_cast<int64_t>(edge_alt) + suffix_win;
        if (c_alt < best_sec) {
            best_sec = c_alt;
            best_merge_t = t;
            best_src_alt = src_alt;
            best_b_alt = b_alt;
        }
    }

    for (uint32_t i = 0u; i < n_steps; ++i) {
        out_second_bits_wire[i] = out_bits_wire[i];
    }
    if (best_merge_t < n_steps) {
        out_second_bits_wire[tr.order[best_merge_t]] = best_b_alt;
        uint32_t idx = best_src_alt;
        for (uint32_t rev = 0u; rev < best_merge_t; ++rev) {
            const uint32_t t = best_merge_t - 1u - rev;
            const uint8_t b = survivors[cut_offsets[t + 1u] + idx];
            out_second_bits_wire[tr.order[t]] = b;
            const uint8_t op = tr.step_ops[t];
            if (op == 0u) {
                idx = (b == 0u) ? idx : (idx - static_cast<uint32_t>(tr.step_cur_sz[t]));
            } else if (op == 1u) {
                idx = (b == 0u) ? idx : (idx ^ static_cast<uint32_t>(tr.step_delta[t]));
            } else if (op == 2u) {
                idx = (b == 0u) ? idx : (idx + static_cast<uint32_t>(tr.step_nxt_sz[t]));
            } else {
                idx = (b == 0u) ? static_cast<uint32_t>(tr.bridge_src0[idx])
                                : static_cast<uint32_t>(tr.bridge_src1[idx]);
            }
        }
    }
    *out_second_disagree_q8 = best_sec;
}

static bobcat_status_t run_trellis_ml_profile(
    const GolayKernelTable &gk,
    uint32_t profile,
    const TrellisDescriptor &tr,
    const bobcat_verify_policy_t &policy,
    const ProfileGeometry &geom,
    const int16_t *llr_q8,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    uint32_t cand_checked_mask,
    uint32_t cand_failed_mask,
    ArenaCursor &arena,
    bobcat_candidate_t *out_cands,
    SoftProposalOutput *out_prop,
    bool strict_half_only = false) noexcept {
    const size_t saved = arena.mark();
    uint32_t cut_offsets[65];
    uint32_t off = 0u;
    for (uint32_t k = 0u; k <= tr.n_steps; ++k) {
        cut_offsets[k] = off;
        const uint32_t sz = tr.cut_sizes[k];
        const uint32_t padded = (sz + 15u) & ~15u;
        off += padded;
    }

    int32_t *fwd_layers = arena.alloc_array<int32_t>(off);
    uint8_t *survivors = arena.alloc_array<uint8_t>(off);
    int16_t *llr_tr = arena.alloc_array<int16_t>(64u);
    if (fwd_layers == nullptr || survivors == nullptr || llr_tr == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    for (uint32_t i = 0u; i < tr.n_steps; ++i) {
        int16_t v = llr_q8[i];
        if (profile == BOBCAT_SHORT_TC63 && i >= 56u && i < 63u) {
            v = static_cast<int16_t>(-static_cast<int32_t>(v));
        }
        llr_tr[i] = v;
    }

    uint8_t cand_bits[2][64]{};
    int32_t best_dis32 = 0;
    int64_t sec_dis_tr = 0;
    if (strict_half_only) {
        syndrome_acs_halfspace_bit0(
            tr, cut_offsets, llr_tr, fwd_layers, survivors,
            cand_bits[0], &best_dis32, cand_bits[1], &sec_dis_tr);
    } else {
        gk.syndrome_acs(
            tr.n_steps, tr.order, tr.step_ops, tr.step_cur_sz, tr.step_nxt_sz,
            tr.step_delta, tr.bridge_src0, tr.bridge_src1, cut_offsets,
            llr_tr, fwd_layers, survivors, cand_bits[0], &best_dis32,
            cand_bits[1], &sec_dis_tr);
    }

    const bool analytic = (policy.tail_mode == BOBCAT_TAIL_ANALYTIC);
    int64_t omitted_rel = BOBCAT_LOG_ZERO;
    bobcat_status_t st = BOBCAT_OK;

    if (analytic) {
        st = trellis_omitted_analytic_only(
            tr, cut_offsets, off, llr_tr, cand_bits, 2u, arena, &omitted_rel, strict_half_only);
        if (st != BOBCAT_OK) {
            (void)arena.rewind(saved);
            return st;
        }
    }

    uint8_t wire_msb[2][8]{};
    uint8_t data_msb[2][8]{};
    for (uint32_t c = 0u; c < 2u; ++c) {
        uint8_t full_bits[64]{};
        for (uint32_t i = 0u; i < tr.n_steps; ++i) {
            uint8_t b = cand_bits[c][i];
            if (profile == BOBCAT_SHORT_TC63 && i >= 56u && i < 63u) {
                b = static_cast<uint8_t>(1u ^ b);
            }
            full_bits[i] = b;
        }
        if (profile == BOBCAT_SHORT_TC63) {
            full_bits[63] = 0u;
        }
        pack_bits_array_msb(full_bits, geom.obs_bits, wire_msb[c], geom.obs_bytes);
        pack_bits_array_msb(full_bits, geom.data_bits, data_msb[c], geom.data_bytes);

        bobcat_golay_short_params_t p_chk{};
        p_chk.profile = profile;
        uint8_t re_wire[8]{};
        if (short_encode_profile(p_chk, data_msb[c], re_wire) != BOBCAT_OK ||
            memcmp(re_wire, wire_msb[c], geom.obs_bytes) != 0) {
            (void)arena.rewind(saved);
            return BOBCAT_ERR_INTERNAL;
        }
    }

    const int64_t dis0 = disagree_packed_msb_q8(llr_q8, wire_msb[0], geom.obs_bits);
    const int64_t dis1 = disagree_packed_msb_q8(llr_q8, wire_msb[1], geom.obs_bits);
    if (memcmp(wire_msb[0], wire_msb[1], geom.obs_bytes) == 0 || dis0 > dis1) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }

    if (dis0 == dis1 && memcmp(wire_msb[1], wire_msb[0], geom.obs_bytes) < 0) {
        uint8_t tmp[8];
        memcpy(tmp, wire_msb[0], 8u);
        memcpy(wire_msb[0], wire_msb[1], 8u);
        memcpy(wire_msb[1], tmp, 8u);
        memcpy(tmp, data_msb[0], 8u);
        memcpy(data_msb[0], data_msb[1], 8u);
        memcpy(data_msb[1], tmp, 8u);
    }

    const int64_t base_lo = (policy.model == BOBCAT_MODEL_SIGN ? common_lo_q16 : int64_t{0}) - geom.prior_lo_q16;
    const int64_t base_hi = (policy.model == BOBCAT_MODEL_SIGN ? common_hi_q16 : int64_t{0}) - geom.prior_hi_q16;

    out_cands[0] = { base_lo - dis0 * int64_t{256}, base_hi - dis0 * int64_t{256}, 0u, cand_checked_mask, cand_failed_mask, 0u };
    out_cands[1] = { base_lo - dis1 * int64_t{256}, base_hi - dis1 * int64_t{256}, 1u, cand_checked_mask, cand_failed_mask, 0u };

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    if (analytic && omitted_rel != BOBCAT_LOG_ZERO) {
        int64_t fill_dis_q16 = 0;
        if (profile == BOBCAT_SHORT_TC63 && llr_q8[63] < 0) {
            fill_dis_q16 = -static_cast<int64_t>(-static_cast<int32_t>(llr_q8[63])) * int64_t{256};
        }
        omitted_hi = (common_hi_q16 - geom.prior_hi_q16) + fill_dis_q16 + omitted_rel;
    }

    out_prop->cand_count = 2u;
    out_prop->trials = 1u;
    out_prop->iterations = 1u;
    out_prop->corrected_bits = count_hard_changes_msb(llr_q8, wire_msb[0], geom.obs_bits);
    out_prop->best_disagree_q8 = dis0;
    out_prop->second_disagree_q8 = dis1;
    out_prop->omitted_hi_q16 = omitted_hi;
    memcpy(out_prop->best_data_msb, data_msb[0], geom.data_bytes);
    memcpy(out_prop->best_wire_msb, wire_msb[0], geom.obs_bytes);

    (void)arena.rewind(saved);
    return BOBCAT_OK;
}

static bobcat_status_t run_pocsag_chase(
    const GolayKernelTable &gk,
    uint32_t profile,
    const bobcat_verify_policy_t &policy,
    const ProfileGeometry &geom,
    const int16_t *llr_q8,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    uint32_t cand_checked_mask,
    uint32_t cand_failed_mask,
    ArenaCursor &arena,
    bobcat_candidate_t *out_cands,
    SoftProposalOutput *out_prop,
    bool strict_half_only = false) noexcept {
    const size_t saved = arena.mark();
    const uint32_t n_bits = geom.obs_bits;
    const uint32_t start_i = strict_half_only ? 1u : 0u;

    uint32_t weak_idx[6] = { 1, 2, 3, 4, 5, 6 };
    bool picked[32]{};
    for (uint32_t k = 0u; k < 6u; ++k) {
        int32_t best_mag = 0x7FFFFFFF;
        uint32_t best_i = start_i;
        for (uint32_t i = start_i; i < n_bits; ++i) {
            if (picked[i]) {
                continue;
            }
            const int32_t v = static_cast<int32_t>(llr_q8[i]);
            const int32_t mag = (v < 0) ? -v : v;
            if (mag < best_mag) {
                best_mag = mag;
                best_i = i;
            }
        }
        picked[best_i] = true;
        weak_idx[k] = best_i;
    }

    uint32_t r_base_msb32 = 0u;
    for (uint32_t i = start_i; i < n_bits; ++i) {
        if (llr_q8[i] < 0) {
            r_base_msb32 |= (1u << (31u - i));
        }
    }
    const uint32_t msb_gen32 = pocsag_encode32_u21(1u << 20u);
    const uint32_t half_proj_xor = (profile == BOBCAT_SHORT_POCSAG31) ? (msb_gen32 & ~1u) : msb_gen32;

    uint32_t uniq_cw32[64];
    uint32_t uniq_cnt = 0u;

    for (uint32_t s = 0u; s < 64u; ++s) {
        const uint32_t gray = s ^ (s >> 1u);
        uint32_t r_try = r_base_msb32;
        for (uint32_t k = 0u; k < 6u; ++k) {
            if (((gray >> k) & 1u) != 0u) {
                r_try ^= (1u << (31u - weak_idx[k]));
            }
        }

        uint32_t dec_msb32 = 0u;
        bool ok = false;
        if (profile == BOBCAT_SHORT_POCSAG31) {
            const uint16_t syn = pocsag31_syndrome_msb32(r_try & ~1u);
            const uint32_t ldr = kPocsag31Leader[syn & 0x3FFu];
            if (ldr != 0xFFFFFFFFu) {
                const uint32_t c31 = (r_try >> 1u) ^ ldr;
                const uint32_t m21 = (c31 >> 10u) & 0x1FFFFFu;
                const uint32_t re31 = pocsag_encode32_u21(m21) >> 1u;
                if (re31 == c31) {
                    dec_msb32 = c31 << 1u;
                    ok = true;
                }
            }
        } else {
            const uint16_t syn = pocsag32_syndrome_u32(r_try);
            const uint32_t ldr = kPocsag32Leader[syn & 0x7FFu];
            if (ldr != 0xFFFFFFFFu) {
                const uint32_t c32 = r_try ^ ldr;
                const uint32_t m21 = (c32 >> 11u) & 0x1FFFFFu;
                if (pocsag_encode32_u21(m21) == c32) {
                    dec_msb32 = c32;
                    ok = true;
                }
            }
        }

        if (ok) {
            if (strict_half_only && (dec_msb32 & 0x80000000u) != 0u) {
                dec_msb32 ^= half_proj_xor;
            }
            bool dup = false;
            for (uint32_t j = 0u; j < uniq_cnt; ++j) {
                if (uniq_cw32[j] == dec_msb32) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                uniq_cw32[uniq_cnt++] = dec_msb32;
            }
        }
    }

    if (uniq_cnt == 0u) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    int64_t uniq_dis[64];
    for (uint32_t j = 0u; j < uniq_cnt; ++j) {
        uint8_t wb[4];
        write_be32(wb, uniq_cw32[j]);
        uniq_dis[j] = disagree_packed_msb_q8(llr_q8, wb, n_bits);
    }

    for (uint32_t i = 1u; i < uniq_cnt; ++i) {
        const uint32_t cw_k = uniq_cw32[i];
        const int64_t dis_k = uniq_dis[i];
        uint32_t j = i;
        while (j > 0u && (dis_k < uniq_dis[j - 1u] ||
                          (dis_k == uniq_dis[j - 1u] && cw_k < uniq_cw32[j - 1u]))) {
            uniq_cw32[j] = uniq_cw32[j - 1u];
            uniq_dis[j] = uniq_dis[j - 1u];
            --j;
        }
        uniq_cw32[j] = cw_k;
        uniq_dis[j] = dis_k;
    }

    const int64_t base_lo = (policy.model == BOBCAT_MODEL_SIGN ? common_lo_q16 : int64_t{0}) - geom.prior_lo_q16;
    const int64_t base_hi = (policy.model == BOBCAT_MODEL_SIGN ? common_hi_q16 : int64_t{0}) - geom.prior_hi_q16;

    for (uint32_t i = 0u; i < uniq_cnt; ++i) {
        out_cands[i] = {
            base_lo - uniq_dis[i] * int64_t{256},
            base_hi - uniq_dis[i] * int64_t{256},
            i,
            cand_checked_mask,
            cand_failed_mask,
            0u
        };
    }

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    if (policy.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        const TrellisDescriptor &tr = (profile == BOBCAT_SHORT_POCSAG31) ? kTrellisPocsag31 : kTrellisPocsag32;
        uint32_t cut_offsets[34];
        uint32_t off = 0u;
        for (uint32_t k = 0u; k <= tr.n_steps; ++k) {
            cut_offsets[k] = off;
            off += ((static_cast<uint32_t>(tr.cut_sizes[k]) + 15u) & ~15u);
        }
        uint8_t (*cand_bits)[64] = reinterpret_cast<uint8_t (*)[64]>(arena.alloc_array<uint8_t>(64u * 64u));
        if (cand_bits == nullptr) {
            (void)arena.rewind(saved);
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        (void)gk;

        for (uint32_t c = 0u; c < uniq_cnt; ++c) {
            for (uint32_t b = 0u; b < n_bits; ++b) {
                cand_bits[c][b] = static_cast<uint8_t>((uniq_cw32[c] >> (31u - b)) & 1u);
            }
        }
        int64_t omitted_rel = BOBCAT_LOG_ZERO;
        bobcat_status_t st = trellis_omitted_analytic_only(
            tr, cut_offsets, off, llr_q8, cand_bits, uniq_cnt, arena, &omitted_rel, strict_half_only);
        if (st != BOBCAT_OK) {
            (void)arena.rewind(saved);
            return st;
        }
        if (omitted_rel != BOBCAT_LOG_ZERO) {
            omitted_hi = (common_hi_q16 - geom.prior_hi_q16) + omitted_rel;
        }
    }

    const uint32_t win_cw32 = uniq_cw32[0];
    const uint32_t m21 = (win_cw32 >> 11u) & 0x1FFFFFu;
    write_be32(out_prop->best_wire_msb, win_cw32);
    out_prop->best_data_msb[0] = static_cast<uint8_t>((m21 >> 13u) & 0xFFu);
    out_prop->best_data_msb[1] = static_cast<uint8_t>((m21 >> 5u) & 0xFFu);
    out_prop->best_data_msb[2] = static_cast<uint8_t>((m21 & 0x1Fu) << 3u);

    out_prop->cand_count = uniq_cnt;
    out_prop->trials = 64u;
    out_prop->iterations = 0u;
    out_prop->corrected_bits = count_hard_changes_msb(llr_q8, out_prop->best_wire_msb, n_bits);
    out_prop->best_disagree_q8 = uniq_dis[0];
    out_prop->second_disagree_q8 = (uniq_cnt >= 2u) ? uniq_dis[1] : INT64_MAX;
    out_prop->omitted_hi_q16 = omitted_hi;

    (void)arena.rewind(saved);
    return BOBCAT_OK;
}

static inline void heap64_push_or_fold(
    const uint32_t *ceil_tbl,
    uint64_t *heap,
    uint32_t *inout_cnt,
    uint64_t key,
    bool fold_omitted,
    int64_t *inout_omitted_rel_q16) noexcept {
    uint32_t cnt = *inout_cnt;
    if (cnt < 64u) {
        uint32_t idx = cnt++;
        while (idx > 0u) {
            const uint32_t parent = (idx - 1u) >> 1u;
            if (heap[parent] >= key) {
                break;
            }
            heap[idx] = heap[parent];
            idx = parent;
        }
        heap[idx] = key;
        *inout_cnt = cnt;
        return;
    }

    if (key >= heap[0]) {
        if (fold_omitted) {
            const int64_t dis = static_cast<int64_t>(key >> 16u);
            *inout_omitted_rel_q16 = inline_logadd_hi_q16(*inout_omitted_rel_q16, -dis * int64_t{256}, ceil_tbl);
        }
        return;
    }

    if (fold_omitted) {
        const int64_t evicted_dis = static_cast<int64_t>(heap[0] >> 16u);
        *inout_omitted_rel_q16 = inline_logadd_hi_q16(*inout_omitted_rel_q16, -evicted_dis * int64_t{256}, ceil_tbl);
    }

    uint32_t idx = 0u;
    for (;;) {
        const uint32_t left = (idx << 1u) + 1u;
        if (left >= 64u) {
            break;
        }
        const uint32_t right = left + 1u;
        const uint32_t child = (right < 64u && heap[right] > heap[left]) ? right : left;
        if (key >= heap[child]) {
            break;
        }
        heap[idx] = heap[child];
        idx = child;
    }
    heap[idx] = key;
}

static inline void sort_u64_asc(uint64_t *arr, uint32_t cnt) noexcept {
    for (uint32_t i = 1u; i < cnt; ++i) {
        const uint64_t v = arr[i];
        uint32_t j = i;
        while (j > 0u && v < arr[j - 1u]) {
            arr[j] = arr[j - 1u];
            --j;
        }
        arr[j] = v;
    }
}


/*
 * P25 NID Nested_8K 16-Point SIMD Walsh Factorization (GolayKernelTable::p25_nid_propose)
 * =======================================================================================
 * The 64-bit P25 NID codeword w(x, di) = kP25NacHi6[hi] ^ kP25NacLo6[lo] ^ kP25DuidCw64[duid]
 * spans 7 legal DUID cosets of a 12-bit linear NAC subspace (x = (hi << 6) | lo in F_2^12,
 * 7 * 4,096 = 28,672 total hypotheses). Five wire bit indices [12, 13, 14, 15, 63] have zero
 * NAC projection (c_i = 0) and contribute only a per-DUID constant bias c0(di).
 *
 * Partitioning the remaining 59 non-zero columns c_i in F_2^12 by their 4-bit inner-product
 * signature g_i = (<c_i, r_0>, <c_i, r_1>, <c_i, r_2>, <c_i, r_3>) against the rank-4 dual
 * subspace U = span(1751, 391, 1968, 3245) yields 15 non-empty quotient bins (bin 0 empty,
 * bin 11 size 3, remaining 14 bins size 4; coset occupancy spectrum [0: 199, 1: 40, 2: 3, 3: 16]).
 *
 * 64-bit P25 frame -> XOR kP25DuidCw64[di] -> puncture [12..15, 63] (59 active cols)
 * -> 15 shared 16-entry bin LUTs T_bin[g] -> 256 U-cosets b in F_2^8 x 16-pt Walsh over a in F_2^4
 * -> id16 = kP25Nested.nac_soa8k[(a << 8) | b] | kP25LegalDuids[di]   [8 KiB shared .rodata]
 *
 * Because the 12-bit NAC subspace is identical across all 7 legal DUIDs, each DUID merely XORs a
 * 4-bit mask duid_mask[di][g] into the bin LUT index and ORs its 4-bit DUID into bits 0..3 of
 * id16 — factoring out all 7 DUID cosets into one shared 8 KiB nac_soa8k[4096] permutation.
 *
 * TAIL_ANALYTIC 0-ULP Determinism:
 * Bobcat's upward-rounded logadd_hi_q16 uses gap >> 8, which has a 126-ULP step at
 * diff = 256 (making multi-term LSE folding non-associative at the Q16 ULP level). Therefore:
 * - BOBCAT_TAIL_CELL (!analytic) prunes directly on the 64th largest 256-coset column maximum
 * tau = sorted_asc(bmax_256)[192], guaranteeing >= 64 hypotheses satisfy s >= tau.
 * - BOBCAT_TAIL_ANALYTIC scatters the 28,672 SIMD Walsh scores back into canonical (x, di)
 * order (x = nac_soa8k[so] >> 4) before folding inline_logadd_hi_q16 for 0-ULP parity.
 */
constexpr uint32_t ce_parity12(uint32_t x) noexcept {
    uint32_t p = 0u;
    for (uint32_t b = 0u; b < 12u; ++b) {
        p ^= ((x >> b) & 1u);
    }
    return p;
}

constexpr int ce_msb12(uint16_t x) noexcept {
    for (int b = 11; b >= 0; --b) {
        if (((x >> static_cast<uint32_t>(b)) & 1u) != 0u) {
            return b;
        }
    }
    return -1;
}

consteval P25NestedTables build_p25_nested_tables() noexcept {
    P25NestedTables t{};
    uint16_t col12[64]{};
    for (uint32_t i = 0u; i < 64u; ++i) {
        const uint32_t sh = 63u - i;
        uint16_t c = 0u;
        for (uint32_t b = 0u; b < 6u; ++b) {
            if (((kP25NacLo6[1u << b] >> sh) & 1ULL) != 0ULL) {
                c = static_cast<uint16_t>(c | (1u << b));
            }
            if (((kP25NacHi6[1u << b] >> sh) & 1ULL) != 0ULL) {
                c = static_cast<uint16_t>(c | (1u << (6u + b)));
            }
        }
        col12[i] = c;
    }

    constexpr uint16_t dirs[4] = { 1751u, 391u, 1968u, 3245u };
    uint16_t basis12[12] = { dirs[0], dirs[1], dirs[2], dirs[3] };
    uint16_t rref[12]{};
    uint32_t rank = 0u;
    auto try_insert = [&](uint16_t vec) noexcept -> bool {
        uint16_t v = vec;
        for (uint32_t r = 0u; r < rank; ++r) {
            const int hb = ce_msb12(rref[r]);
            if (hb >= 0 && ((v >> static_cast<uint32_t>(hb)) & 1u) != 0u) {
                v = static_cast<uint16_t>(v ^ rref[r]);
            }
        }
        if (v == 0u) {
            return false;
        }
        rref[rank++] = v;
        return true;
    };
    for (uint32_t j = 0u; j < 4u; ++j) {
        (void)try_insert(dirs[j]);
    }
    uint32_t comp_idx = 4u;
    for (uint32_t bit = 0u; bit < 12u && comp_idx < 12u; ++bit) {
        const uint16_t cand = static_cast<uint16_t>(1u << bit);
        if (try_insert(cand)) {
            basis12[comp_idx++] = cand;
        }
    }

    uint16_t v_vec[256]{};
    for (uint32_t b = 0u; b < 256u; ++b) {
        uint16_t v = 0u;
        for (uint32_t k = 0u; k < 8u; ++k) {
            if (((b >> k) & 1u) != 0u) {
                v = static_cast<uint16_t>(v ^ basis12[4u + k]);
            }
        }
        v_vec[b] = v;
        for (uint32_t a = 0u; a < 16u; ++a) {
            uint16_t m = v;
            for (uint32_t j = 0u; j < 4u; ++j) {
                if (((a >> j) & 1u) != 0u) {
                    m = static_cast<uint16_t>(m ^ dirs[j]);
                }
            }
            t.nac_soa8k[a * 256u + b] = static_cast<uint16_t>(m << 4u);
        }
    }

    for (uint32_t i = 0u; i < 64u; ++i) {
        const uint16_t c = col12[i];
        if (c == 0u) {
            t.zero_cols[t.zero_cnt++] = static_cast<uint8_t>(i);
            continue;
        }
        uint32_t g = 0u;
        for (uint32_t j = 0u; j < 4u; ++j) {
            g |= (ce_parity12(static_cast<uint32_t>(c) & static_cast<uint32_t>(dirs[j])) << j);
        }
        const uint8_t pos = t.bin_sz[g]++;
        t.bin_cols[g][pos] = static_cast<uint8_t>(i);
    }

    for (uint32_t g = 1u; g < 16u; ++g) {
        for (uint32_t b = 0u; b < 256u; ++b) {
            uint32_t mask = 0u;
            for (uint32_t k = 0u; k < t.bin_sz[g]; ++k) {
                const uint16_t c = col12[t.bin_cols[g][k]];
                if (ce_parity12(static_cast<uint32_t>(c) & static_cast<uint32_t>(v_vec[b])) != 0u) {
                    mask |= (1u << k);
                }
            }
            t.v_mask_u8[g][b] = static_cast<uint8_t>(mask);
        }
    }

    for (uint32_t di = 0u; di < 7u; ++di) {
        const uint64_t dcw = kP25DuidCw64[kP25LegalDuids[di]];
        for (uint32_t z = 0u; z < t.zero_cnt; ++z) {
            t.duid_zero_sign[di][z] =
                static_cast<uint8_t>((dcw >> (63u - t.zero_cols[z])) & 1ULL);
        }
        for (uint32_t g = 1u; g < 16u; ++g) {
            uint32_t dmask = 0u;
            for (uint32_t k = 0u; k < t.bin_sz[g]; ++k) {
                const uint32_t col = t.bin_cols[g][k];
                if (((dcw >> (63u - col)) & 1ULL) != 0ULL) {
                    dmask |= (1u << k);
                }
            }
            t.duid_mask[di][g] = static_cast<uint8_t>(dmask);
        }
    }
    return t;
}

static inline int32_t select_bmax256_top64_floor(int32_t *bmax_256) noexcept {
    static constexpr uint32_t kGaps[6] = { 132u, 57u, 23u, 10u, 4u, 1u };
    for (uint32_t gi = 0u; gi < 6u; ++gi) {
        const uint32_t gap = kGaps[gi];
        for (uint32_t i = gap; i < 256u; ++i) {
            const int32_t v = bmax_256[i];
            uint32_t j = i;
            while (j >= gap && bmax_256[j - gap] > v) {
                bmax_256[j] = bmax_256[j - gap];
                j -= gap;
            }
            bmax_256[j] = v;
        }
    }
    return bmax_256[256u - 64u];
}

} // namespace

extern constexpr P25NestedTables kP25Nested = build_p25_nested_tables();
static_assert(kP25Nested.zero_cnt == 5u && kP25Nested.bin_sz[0] == 0u && kP25Nested.bin_sz[11] == 3u,
              "P25 Nested_8K algebraic U-quotient invariants violated");

bool get_profile_geometry(uint32_t profile, ProfileGeometry *out, uint32_t copies) noexcept {
    if (out == nullptr) {
        return false;
    }
    if (profile != BOBCAT_SHORT_QR_FORMAT && profile != BOBCAT_SHORT_QR_VERSION && copies > 1u) {
        return false;
    }
    switch (profile) {
        case BOBCAT_SHORT_M17:
            *out = { 12u, 24u, 2u, 3u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_PARITY | BOBCAT_CHECK_REENCODE,
                     int64_t{12} * 65536, int64_t{12} * 65536 };
            return true;
        case BOBCAT_SHORT_POCSAG31:
            *out = { 21u, 31u, 3u, 4u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE,
                     int64_t{21} * 65536, int64_t{21} * 65536 };
            return true;
        case BOBCAT_SHORT_POCSAG32:
            *out = { 21u, 32u, 3u, 4u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_PARITY | BOBCAT_CHECK_SYNC | BOBCAT_CHECK_REENCODE,
                     int64_t{21} * 65536, int64_t{21} * 65536 };
            return true;
        case BOBCAT_SHORT_BT15:
            *out = { 10u, 15u, 2u, 2u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE,
                     int64_t{10} * 65536, int64_t{10} * 65536 };
            return true;
        case BOBCAT_SHORT_BT_HEC:
            *out = { 10u, 54u, 2u, 7u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_CRC | BOBCAT_CHECK_REENCODE,
                     int64_t{10} * 65536, int64_t{10} * 65536 };
            return true;
        case BOBCAT_SHORT_TC63:
            *out = { 56u, 64u, 7u, 8u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_PARITY | BOBCAT_CHECK_REENCODE,
                     int64_t{56} * 65536, int64_t{56} * 65536 };
            return true;
        case BOBCAT_SHORT_P25_NID:
            *out = { 16u, 64u, 2u, 8u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_PARITY | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_REENCODE,
                     int64_t{970415}, int64_t{970414} };
            return true;
        case BOBCAT_SHORT_DMR_QR16:
            *out = { 7u, 16u, 1u, 2u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_PARITY | BOBCAT_CHECK_REENCODE,
                     int64_t{7} * 65536, int64_t{7} * 65536 };
            return true;
        case BOBCAT_SHORT_QR_FORMAT: {
            const uint32_t eff_c = (copies == 0u) ? 1u : copies;
            if (eff_c != 1u && eff_c != 2u) {
                return false;
            }
            const uint32_t obs_b = 15u * eff_c;
            *out = { 5u, obs_b, 1u, (obs_b + 7u) >> 3u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_REENCODE,
                     int64_t{5} * 65536, int64_t{5} * 65536 };
            return true;
        }
        case BOBCAT_SHORT_QR_VERSION: {
            const uint32_t eff_c = (copies == 0u) ? 1u : copies;
            if (eff_c != 1u && eff_c != 2u) {
                return false;
            }
            const uint32_t obs_b = 18u * eff_c;
            *out = { 6u, obs_b, 1u, (obs_b + 7u) >> 3u,
                     BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_REENCODE,
                     int64_t{333412}, int64_t{333411} };
            return true;
        }
        default:
            return false;
    }
}

bool is_antipodal_short_profile(uint32_t profile) noexcept {
    return profile == BOBCAT_SHORT_M17 ||
           profile == BOBCAT_SHORT_POCSAG31 ||
           profile == BOBCAT_SHORT_POCSAG32 ||
           profile == BOBCAT_SHORT_QR_FORMAT;
}

bobcat_status_t short_encode_profile(
    const bobcat_golay_short_params_t &p,
    const uint8_t *data_msb,
    uint8_t *out_cw_msb) noexcept {
    switch (p.profile) {
        case BOBCAT_SHORT_M17:
            m17_encode_bytes(data_msb, out_cw_msb);
            return BOBCAT_OK;
        case BOBCAT_SHORT_POCSAG31:
        case BOBCAT_SHORT_POCSAG32: {
            const uint32_t m21 =
                (static_cast<uint32_t>(data_msb[0]) << 13u) |
                (static_cast<uint32_t>(data_msb[1]) << 5u) |
                (static_cast<uint32_t>(data_msb[2]) >> 3u);
            uint32_t cw32 = pocsag_encode32_u21(m21);
            if (p.profile == BOBCAT_SHORT_POCSAG31) {
                cw32 &= ~1u;
            }
            write_be32(out_cw_msb, cw32);
            return BOBCAT_OK;
        }
        case BOBCAT_SHORT_BT15: {
            const uint32_t m10 =
                (static_cast<uint32_t>(data_msb[0]) << 2u) |
                (static_cast<uint32_t>(data_msb[1]) >> 6u);
            const uint16_t cw16 = static_cast<uint16_t>(kBt15Codewords[m10 & 0x3FFu] << 1u);
            out_cw_msb[0] = static_cast<uint8_t>((cw16 >> 8u) & 0xFFu);
            out_cw_msb[1] = static_cast<uint8_t>(cw16 & 0xFFu);
            return BOBCAT_OK;
        }
        case BOBCAT_SHORT_BT_HEC: {
            const uint32_t m10 =
                (static_cast<uint32_t>(data_msb[0]) << 2u) |
                (static_cast<uint32_t>(data_msb[1]) >> 6u);
            bt_hec_encode_bytes(m10, p.uap, out_cw_msb);
            return BOBCAT_OK;
        }
        case BOBCAT_SHORT_TC63: {
            uint8_t rem7 = 0u;
            for (uint32_t b = 0u; b < 7u; ++b) {
                out_cw_msb[b] = data_msb[b];
                rem7 ^= kTc63RemBytes[b * 256u + data_msb[b]];
            }
            out_cw_msb[7] = static_cast<uint8_t>(((rem7 ^ 0x7Fu) & 0x7Fu) << 1u);
            return BOBCAT_OK;
        }
        case BOBCAT_SHORT_P25_NID: {
            const uint32_t m16 =
                (static_cast<uint32_t>(data_msb[0]) << 8u) |
                static_cast<uint32_t>(data_msb[1]);
            const uint32_t duid = m16 & 0x0Fu;
            const uint64_t duid_cw = kP25DuidCw64[duid];
            if (duid_cw == 0xFFFFFFFFFFFFFFFFULL) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const uint32_t nac = (m16 >> 4u) & 0xFFFu;
            const uint64_t w64 = kP25NacHi6[nac >> 6u] ^ kP25NacLo6[nac & 63u] ^ duid_cw;
            write_be64(out_cw_msb, w64);
            return BOBCAT_OK;
        }
        case BOBCAT_SHORT_DMR_QR16: {
            const uint32_t m7 = (static_cast<uint32_t>(data_msb[0]) >> 1u) & 0x7Fu;
            const uint16_t cw16 = kDmrQr16Codewords[m7];
            out_cw_msb[0] = static_cast<uint8_t>((cw16 >> 8u) & 0xFFu);
            out_cw_msb[1] = static_cast<uint8_t>(cw16 & 0xFFu);
            return BOBCAT_OK;
        }
        case BOBCAT_SHORT_QR_FORMAT: {
            const uint32_t m5 = (static_cast<uint32_t>(data_msb[0]) >> 3u) & 0x1Fu;
            const uint32_t cw15 = static_cast<uint32_t>(kShortQrCb.format15[m5]);
            if (p.copies == 2u) {
                const uint32_t cw32 = ((cw15 << 15u) | cw15) << 2u;
                write_be32(out_cw_msb, cw32);
            } else {
                const uint16_t cw16 = static_cast<uint16_t>(cw15 << 1u);
                out_cw_msb[0] = static_cast<uint8_t>((cw16 >> 8u) & 0xFFu);
                out_cw_msb[1] = static_cast<uint8_t>(cw16 & 0xFFu);
            }
            return BOBCAT_OK;
        }
        case BOBCAT_SHORT_QR_VERSION: {
            const uint32_t v6 = (static_cast<uint32_t>(data_msb[0]) >> 2u) & 0x3Fu;
            if (v6 < 7u || v6 > 40u) {
                return BOBCAT_ERR_INVALID_ARG;
            }
            const uint32_t cw18 = kShortQrCb.version18[v6 - 7u];
            if (p.copies == 2u) {
                const uint64_t cw40 = ((static_cast<uint64_t>(cw18) << 18u) | static_cast<uint64_t>(cw18)) << 4u;
                out_cw_msb[0] = static_cast<uint8_t>((cw40 >> 32u) & 0xFFULL);
                out_cw_msb[1] = static_cast<uint8_t>((cw40 >> 24u) & 0xFFULL);
                out_cw_msb[2] = static_cast<uint8_t>((cw40 >> 16u) & 0xFFULL);
                out_cw_msb[3] = static_cast<uint8_t>((cw40 >> 8u) & 0xFFULL);
                out_cw_msb[4] = static_cast<uint8_t>(cw40 & 0xFFULL);
            } else {
                const uint32_t cw24 = cw18 << 6u;
                out_cw_msb[0] = static_cast<uint8_t>((cw24 >> 16u) & 0xFFu);
                out_cw_msb[1] = static_cast<uint8_t>((cw24 >> 8u) & 0xFFu);
                out_cw_msb[2] = static_cast<uint8_t>(cw24 & 0xFFu);
            }
            return BOBCAT_OK;
        }
        default:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
}

bobcat_status_t short_decode_hard_profile(
    const bobcat_golay_short_params_t &p,
    const uint8_t *rx_msb,
    ArenaCursor &arena,
    uint8_t *out_data_msb,
    uint32_t *out_corrected) noexcept {
    switch (p.profile) {
        case BOBCAT_SHORT_M17:
            return m17_decode_hard(rx_msb, out_data_msb, out_corrected);

        case BOBCAT_SHORT_POCSAG31: {
            const uint32_t r32 = read_be32(rx_msb);
            const uint16_t syn = pocsag31_syndrome_msb32(r32);
            const uint32_t ldr = kPocsag31Leader[syn & 0x3FFu];
            if (ldr == 0xFFFFFFFFu) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            const uint32_t c31 = (r32 >> 1u) ^ ldr;
            const uint32_t wt = swar_popcnt32(ldr);
            const uint32_t m21 = (c31 >> 10u) & 0x1FFFFFu;
            if (wt > 2u || (pocsag_encode32_u21(m21) >> 1u) != c31) {
                return BOBCAT_ERR_INTERNAL;
            }
            out_data_msb[0] = static_cast<uint8_t>((m21 >> 13u) & 0xFFu);
            out_data_msb[1] = static_cast<uint8_t>((m21 >> 5u) & 0xFFu);
            out_data_msb[2] = static_cast<uint8_t>((m21 & 0x1Fu) << 3u);
            *out_corrected = wt;
            return BOBCAT_OK;
        }

        case BOBCAT_SHORT_POCSAG32: {
            const uint32_t r32 = read_be32(rx_msb);
            const uint16_t syn = pocsag32_syndrome_u32(r32);
            const uint32_t ldr = kPocsag32Leader[syn & 0x7FFu];
            if (ldr == 0xFFFFFFFFu) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            const uint32_t c32 = r32 ^ ldr;
            const uint32_t wt = swar_popcnt32(ldr);
            const uint32_t m21 = (c32 >> 11u) & 0x1FFFFFu;
            if (wt > 2u || pocsag_encode32_u21(m21) != c32) {
                return BOBCAT_ERR_INTERNAL;
            }
            out_data_msb[0] = static_cast<uint8_t>((m21 >> 13u) & 0xFFu);
            out_data_msb[1] = static_cast<uint8_t>((m21 >> 5u) & 0xFFu);
            out_data_msb[2] = static_cast<uint8_t>((m21 & 0x1Fu) << 3u);
            *out_corrected = wt;
            return BOBCAT_OK;
        }

        case BOBCAT_SHORT_BT15: {
            const uint32_t r15 =
                ((static_cast<uint32_t>(rx_msb[0]) << 8u) | static_cast<uint32_t>(rx_msb[1])) >> 1u;
            const uint32_t syn = rem_bt15_u15(r15);
            const uint16_t ldr = kBt15Leader[syn & 0x1Fu];
            if (ldr == 0xFFFFu) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            const uint32_t c15 = r15 ^ static_cast<uint32_t>(ldr);
            const uint32_t wt = swar_popcnt32(ldr);
            const uint32_t m10 = (c15 >> 5u) & 0x3FFu;
            if (wt > 1u || kBt15Codewords[m10] != c15) {
                return BOBCAT_ERR_INTERNAL;
            }
            out_data_msb[0] = static_cast<uint8_t>((m10 >> 2u) & 0xFFu);
            out_data_msb[1] = static_cast<uint8_t>((m10 & 3u) << 6u);
            *out_corrected = wt;
            return BOBCAT_OK;
        }

        case BOBCAT_SHORT_BT_HEC: {
            uint32_t h18 = 0u;
            for (uint32_t j = 0u; j < 18u; ++j) {
                const uint32_t ones =
                    bit_get_msb(rx_msb, j * 3u + 0u) +
                    bit_get_msb(rx_msb, j * 3u + 1u) +
                    bit_get_msb(rx_msb, j * 3u + 2u);
                if (ones >= 2u) {
                    h18 |= (1u << (17u - j));
                }
            }
            const uint32_t m10 = (h18 >> 8u) & 0x3FFu;
            const uint32_t got_hec = h18 & 0xFFu;
            const uint32_t exp_hec = static_cast<uint32_t>(kBtHecHdr0[m10] ^ kBtHecUap0[p.uap & 0xFFu]);
            if (got_hec != exp_hec) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            uint8_t re_cw[7];
            bt_hec_encode_bytes(m10, p.uap, re_cw);
            uint32_t hd = 0u;
            for (uint32_t b = 0u; b < 7u; ++b) {
                hd += swar_popcnt32(static_cast<uint32_t>(re_cw[b] ^ rx_msb[b]));
            }
            out_data_msb[0] = static_cast<uint8_t>((m10 >> 2u) & 0xFFu);
            out_data_msb[1] = static_cast<uint8_t>((m10 & 3u) << 6u);
            *out_corrected = hd;
            return BOBCAT_OK;
        }

        case BOBCAT_SHORT_TC63: {
            if ((p.flags & BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) == 0u && (rx_msb[7] & 1u) != 0u) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            const uint64_t r64 = read_be64(rx_msb) & ~1ULL;
            const uint64_t u64_msb = r64 ^ (0x7FULL << 1u);
            const uint8_t syn = tc63_syndrome_u64msb(u64_msb);
            const uint64_t ldr = kTc63Leader[syn & 0x7Fu];
            if (ldr == 0xFFFFFFFFFFFFFFFFULL) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            const uint32_t wt = swar_popcnt64(ldr);
            const uint64_t c64 = r64 ^ (ldr << 1u);
            uint8_t d7[7];
            uint8_t re8[8];
            write_be64(re8, c64);
            for (uint32_t b = 0u; b < 7u; ++b) {
                d7[b] = re8[b];
            }
            uint8_t chk8[8];
            if (wt > 1u || short_encode_profile(p, d7, chk8) != BOBCAT_OK ||
                memcmp(chk8, re8, 8u) != 0) {
                return BOBCAT_ERR_INTERNAL;
            }
            memcpy(out_data_msb, d7, 7u);
            *out_corrected = wt;
            return BOBCAT_OK;
        }

        case BOBCAT_SHORT_P25_NID: {
            const uint64_t r64 = read_be64(rx_msb);
            const uint64_t r_flag = r64 & 1ULL;
            const uint64_t r63 = r64 >> 1u;

            if (rem_p25_u63(r63) == 0ULL) {
                const uint32_t m16 = static_cast<uint32_t>((r63 >> 47u) & 0xFFFFULL);
                const uint32_t duid = m16 & 0x0Fu;
                const uint64_t dcw = kP25DuidCw64[duid];
                if (dcw != 0xFFFFFFFFFFFFFFFFULL) {
                    out_data_msb[0] = static_cast<uint8_t>((m16 >> 8u) & 0xFFu);
                    out_data_msb[1] = static_cast<uint8_t>(m16 & 0xFFu);
                    *out_corrected = ((dcw & 1ULL) != r_flag) ? 1u : 0u;
                    return BOBCAT_OK;
                }
            }

            const size_t saved = arena.mark();
            uint8_t *byte_hd = arena.alloc_array<uint8_t>(8u * 256u);
            if (byte_hd == nullptr) {
                return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
            }
            for (uint32_t b = 0u; b < 8u; ++b) {
                const uint32_t rb = rx_msb[b];
                for (uint32_t v = 0u; v < 256u; ++v) {
                    byte_hd[b * 256u + v] = static_cast<uint8_t>(swar_popcnt32(v ^ rb));
                }
            }

            bool found = false;
            uint32_t best_m16 = 0u;
            uint32_t best_hd = 65u;

            for (uint32_t hi = 0u; hi < 64u && !found; ++hi) {
                const uint64_t base_hi = kP25NacHi6[hi];
                for (uint32_t di = 0u; di < 7u && !found; ++di) {
                    const uint32_t dv = kP25LegalDuids[di];
                    const uint64_t base_hd = base_hi ^ kP25DuidCw64[dv];
                    for (uint32_t lo = 0u; lo < 64u; ++lo) {
                        const uint64_t w64 = base_hd ^ kP25NacLo6[lo];
                        const uint32_t hd =
                            static_cast<uint32_t>(byte_hd[0u * 256u + ((w64 >> 56u) & 0xFFULL)]) +
                            static_cast<uint32_t>(byte_hd[1u * 256u + ((w64 >> 48u) & 0xFFULL)]) +
                            static_cast<uint32_t>(byte_hd[2u * 256u + ((w64 >> 40u) & 0xFFULL)]) +
                            static_cast<uint32_t>(byte_hd[3u * 256u + ((w64 >> 32u) & 0xFFULL)]) +
                            static_cast<uint32_t>(byte_hd[4u * 256u + ((w64 >> 24u) & 0xFFULL)]) +
                            static_cast<uint32_t>(byte_hd[5u * 256u + ((w64 >> 16u) & 0xFFULL)]) +
                            static_cast<uint32_t>(byte_hd[6u * 256u + ((w64 >> 8u) & 0xFFULL)]) +
                            static_cast<uint32_t>(byte_hd[7u * 256u + (w64 & 0xFFULL)]);
                        if (hd <= 11u) {
                            best_m16 = (hi << 10u) | (lo << 4u) | dv;
                            best_hd = hd;
                            found = true;
                            break;
                        }
                    }
                }
            }
            (void)arena.rewind(saved);

            if (!found) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            uint8_t d2[2] = {
                static_cast<uint8_t>((best_m16 >> 8u) & 0xFFu),
                static_cast<uint8_t>(best_m16 & 0xFFu)
            };
            uint8_t chk8[8];
            if (short_encode_profile(p, d2, chk8) != BOBCAT_OK ||
                rem_p25_u63(read_be64(chk8) >> 1u) != 0ULL ||
                swar_popcnt64(read_be64(chk8) ^ r64) != best_hd) {
                return BOBCAT_ERR_INTERNAL;
            }
            out_data_msb[0] = d2[0];
            out_data_msb[1] = d2[1];
            *out_corrected = best_hd;
            return BOBCAT_OK;
        }

        case BOBCAT_SHORT_DMR_QR16: {
            const uint32_t r16 =
                (static_cast<uint32_t>(rx_msb[0]) << 8u) | static_cast<uint32_t>(rx_msb[1]);
            const uint16_t syn = static_cast<uint16_t>(kDmrQr16SynB0[rx_msb[0]] ^ kDmrQr16SynB1[rx_msb[1]]);
            const uint32_t ldr = kDmrQr16Leader[syn & 0x1FFu];
            if (ldr == 0xFFFFFFFFu) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            const uint32_t c16 = r16 ^ ldr;
            const uint32_t wt = swar_popcnt32(ldr);
            const uint32_t m7 = (c16 >> 9u) & 0x7Fu;
            if (wt > 2u || kDmrQr16Codewords[m7] != c16) {
                return BOBCAT_ERR_INTERNAL;
            }
            out_data_msb[0] = static_cast<uint8_t>(m7 << 1u);
            *out_corrected = wt;
            return BOBCAT_OK;
        }

        case BOBCAT_SHORT_QR_FORMAT: {
            if (p.copies == 2u) {
                const uint32_t r30 = read_be32(rx_msb) >> 2u;
                for (uint32_t m5 = 0u; m5 < 32u; ++m5) {
                    const uint32_t cw15 = static_cast<uint32_t>(kShortQrCb.format15[m5]);
                    const uint32_t wt = swar_popcnt32(r30 ^ ((cw15 << 15u) | cw15));
                    if (wt <= 6u) {
                        out_data_msb[0] = static_cast<uint8_t>(m5 << 3u);
                        *out_corrected = wt;
                        return BOBCAT_OK;
                    }
                }
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            const uint32_t r15 =
                ((static_cast<uint32_t>(rx_msb[0]) << 8u) | static_cast<uint32_t>(rx_msb[1])) >> 1u;
            for (uint32_t m5 = 0u; m5 < 32u; ++m5) {
                const uint32_t wt = swar_popcnt32(r15 ^ static_cast<uint32_t>(kShortQrCb.format15[m5]));
                if (wt <= 3u) {
                    out_data_msb[0] = static_cast<uint8_t>(m5 << 3u);
                    *out_corrected = wt;
                    return BOBCAT_OK;
                }
            }
            return BOBCAT_ERR_UNCORRECTABLE;
        }

        case BOBCAT_SHORT_QR_VERSION: {
            if (p.copies == 2u) {
                const uint64_t r36 =
                    ((static_cast<uint64_t>(read_be32(rx_msb)) << 8u) | static_cast<uint64_t>(rx_msb[4])) >> 4u;
                for (uint32_t idx = 0u; idx < 34u; ++idx) {
                    const uint64_t cw18 = static_cast<uint64_t>(kShortQrCb.version18[idx]);
                    const uint32_t wt = swar_popcnt64(r36 ^ ((cw18 << 18u) | cw18));
                    if (wt <= 6u) {
                        out_data_msb[0] = static_cast<uint8_t>((7u + idx) << 2u);
                        *out_corrected = wt;
                        return BOBCAT_OK;
                    }
                }
                return BOBCAT_ERR_UNCORRECTABLE;
            }
            const uint32_t r18 =
                ((static_cast<uint32_t>(rx_msb[0]) << 16u) |
                 (static_cast<uint32_t>(rx_msb[1]) << 8u) |
                 static_cast<uint32_t>(rx_msb[2])) >> 6u;
            for (uint32_t idx = 0u; idx < 34u; ++idx) {
                const uint32_t wt = swar_popcnt32(r18 ^ kShortQrCb.version18[idx]);
                if (wt <= 3u) {
                    out_data_msb[0] = static_cast<uint8_t>((7u + idx) << 2u);
                    *out_corrected = wt;
                    return BOBCAT_OK;
                }
            }
            return BOBCAT_ERR_UNCORRECTABLE;
        }

        default:
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
}

bobcat_status_t short_propose_soft_profile(
    const GolayKernelTable &gk,
    const bobcat_golay_short_params_t &p,
    const bobcat_verify_policy_t &policy,
    const ProfileGeometry &geom,
    const int16_t *llr_q8,
    int64_t common_lo_q16,
    int64_t common_hi_q16,
    uint32_t cand_checked_mask,
    uint32_t cand_failed_mask,
    ArenaCursor &arena,
    bobcat_candidate_t *out_cands,
    SoftProposalOutput *out_prop,
    int64_t precomputed_zero_dis_q8) noexcept {
    const bool strict_half_only =
        ((p.flags & BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE) != 0u) &&
        ((p.flags & BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) == 0u);
    ProfileGeometry eff_geom = geom;
    if (strict_half_only && is_antipodal_short_profile(p.profile)) {
        eff_geom.prior_lo_q16 -= int64_t{65536};
        eff_geom.prior_hi_q16 -= int64_t{65536};
    }

    if (p.profile == BOBCAT_SHORT_M17) {
        if (strict_half_only) {
            return m17_propose_soft_halfspace(
                policy, llr_q8, common_lo_q16, common_hi_q16,
                cand_checked_mask, arena, out_cands, out_prop);
        }
        return m17_propose_soft_turyn(
            gk, policy, llr_q8, common_lo_q16, common_hi_q16,
            cand_checked_mask, arena, out_cands, out_prop);
    }

    if (p.profile == BOBCAT_SHORT_POCSAG31 || p.profile == BOBCAT_SHORT_POCSAG32) {
        if (p.algorithm == BOBCAT_SHORT_CHASE) {
            return run_pocsag_chase(
                gk, p.profile, policy, eff_geom, llr_q8, common_lo_q16, common_hi_q16,
                cand_checked_mask, cand_failed_mask, arena, out_cands, out_prop, strict_half_only);
        }
        const TrellisDescriptor &tr = (p.profile == BOBCAT_SHORT_POCSAG31) ? kTrellisPocsag31 : kTrellisPocsag32;
        return run_trellis_ml_profile(
            gk, p.profile, tr, policy, eff_geom, llr_q8, common_lo_q16, common_hi_q16,
            cand_checked_mask, cand_failed_mask, arena, out_cands, out_prop, strict_half_only);
    }

    if (p.profile == BOBCAT_SHORT_BT15) {
        return run_trellis_ml_profile(
            gk, p.profile, kTrellisBt15, policy, geom, llr_q8, common_lo_q16, common_hi_q16,
            cand_checked_mask, cand_failed_mask, arena, out_cands, out_prop);
    }

    if (p.profile == BOBCAT_SHORT_TC63) {
        return run_trellis_ml_profile(
            gk, p.profile, kTrellisTc63, policy, geom, llr_q8, common_lo_q16, common_hi_q16,
            cand_checked_mask, cand_failed_mask, arena, out_cands, out_prop);
    }

    if (p.profile == BOBCAT_SHORT_QR_FORMAT || p.profile == BOBCAT_SHORT_QR_VERSION) {
        const bool is_fmt = (p.profile == BOBCAT_SHORT_QR_FORMAT);
        const uint32_t word_len = is_fmt ? 15u : 18u;
        const uint32_t eff_copies = (p.copies == 2u) ? 2u : 1u;
        const uint32_t total_obs = eff_copies * word_len;
        int64_t zero_dis = precomputed_zero_dis_q8;
        if (zero_dis < 0) {
            zero_dis = 0;
            for (uint32_t obs = 0u; obs < total_obs; ++obs) {
                const int32_t ell = static_cast<int32_t>(llr_q8[obs]);
                if (ell < 0) {
                    zero_dis += static_cast<int64_t>(-ell);
                }
            }
        }
        int32_t w_by_bit[20] = { 0 };
        if (eff_copies == 2u) {
            for (uint32_t j = 0u; j < word_len; ++j) {
                w_by_bit[word_len - 1u - j] =
                    static_cast<int32_t>(llr_q8[j]) + static_cast<int32_t>(llr_q8[word_len + j]);
            }
        } else {
            for (uint32_t j = 0u; j < word_len; ++j) {
                w_by_bit[word_len - 1u - j] = static_cast<int32_t>(llr_q8[j]);
            }
        }
        int32_t nib_lut[5][16];
        const uint32_t n_nib_groups = (word_len + 3u) >> 2u;
        for (uint32_t g = 0u; g < n_nib_groups; ++g) {
            const int32_t b0 = w_by_bit[4u * g + 0u];
            const int32_t b1 = w_by_bit[4u * g + 1u];
            const int32_t b2 = w_by_bit[4u * g + 2u];
            const int32_t b3 = w_by_bit[4u * g + 3u];
            int32_t *t = nib_lut[g];
            t[0] = 0;          t[1] = b0;          t[2] = b1;          t[3] = b0 + b1;
            t[4] = b2;         t[5] = b0 + b2;     t[6] = b1 + b2;     t[7] = t[3] + b2;
            t[8] = b3;         t[9] = b0 + b3;     t[10] = b1 + b3;    t[11] = t[3] + b3;
            t[12] = t[4] + b3; t[13] = t[5] + b3;  t[14] = t[6] + b3;  t[15] = t[7] + b3;
        }
        // Complete codebook (<= 34 <= 64): linear fill with zero max-heap overhead + fast shell sort.
        uint64_t qr_keys[34];
        uint32_t qr_cnt = 0u;
        if (is_fmt) {
            qr_cnt = strict_half_only ? 16u : 32u;
            for (uint32_t m5 = 0u; m5 < qr_cnt; ++m5) {
                const uint32_t cw15 = kShortQrCb.format15[m5];
                const int32_t d32 =
                    nib_lut[0][cw15 & 15u] +
                    nib_lut[1][(cw15 >> 4u) & 15u] +
                    nib_lut[2][(cw15 >> 8u) & 15u] +
                    nib_lut[3][(cw15 >> 12u) & 15u];
                const uint32_t dis = static_cast<uint32_t>(zero_dis + static_cast<int64_t>(d32));
                qr_keys[m5] = (static_cast<uint64_t>(dis) << 16u) | static_cast<uint64_t>(m5);
            }
        } else {
            qr_cnt = 34u;
            for (uint32_t idx = 0u; idx < 34u; ++idx) {
                const uint32_t cw18 = kShortQrCb.version18[idx];
                const int32_t d32 =
                    nib_lut[0][cw18 & 15u] +
                    nib_lut[1][(cw18 >> 4u) & 15u] +
                    nib_lut[2][(cw18 >> 8u) & 15u] +
                    nib_lut[3][(cw18 >> 12u) & 15u] +
                    nib_lut[4][(cw18 >> 16u) & 3u];
                const uint32_t dis = static_cast<uint32_t>(zero_dis + static_cast<int64_t>(d32));
                qr_keys[idx] = (static_cast<uint64_t>(dis) << 16u) | static_cast<uint64_t>(7u + idx);
            }
        }
        static constexpr uint32_t kShellGaps[3] = { 13u, 4u, 1u };
        for (uint32_t gi = 0u; gi < 3u; ++gi) {
            const uint32_t gap = kShellGaps[gi];
            for (uint32_t i = gap; i < qr_cnt; ++i) {
                const uint64_t v = qr_keys[i];
                uint32_t j = i;
                while (j >= gap && qr_keys[j - gap] > v) {
                    qr_keys[j] = qr_keys[j - gap];
                    j -= gap;
                }
                qr_keys[j] = v;
            }
        }
        const uint32_t win_val = static_cast<uint32_t>(qr_keys[0] & 0xFFFFULL);
        const int64_t win_dis = static_cast<int64_t>(qr_keys[0] >> 16u);
        out_prop->best_data_msb[0] = is_fmt
            ? static_cast<uint8_t>(win_val << 3u)
            : static_cast<uint8_t>(win_val << 2u);
        if (short_encode_profile(p, out_prop->best_data_msb, out_prop->best_wire_msb) != BOBCAT_OK) {
            return BOBCAT_ERR_INTERNAL;
        }
        const uint32_t win_cw = is_fmt
            ? static_cast<uint32_t>(kShortQrCb.format15[win_val])
            : kShortQrCb.version18[win_val - 7u];
        int64_t check_dis = 0;
        uint32_t corr = 0u;
        for (uint32_t copy = 0u; copy < eff_copies; ++copy) {
            const int16_t *lc = llr_q8 + copy * word_len;
            for (uint32_t j = 0u; j < word_len; ++j) {
                const int32_t ell = static_cast<int32_t>(lc[j]);
                const uint32_t b = (win_cw >> (word_len - 1u - j)) & 1u;
                const uint32_t hb = (ell < 0) ? 1u : 0u;
                corr += (b ^ hb);
                if (b == 0u && ell < 0) {
                    check_dis += static_cast<int64_t>(-ell);
                } else if (b == 1u && ell > 0) {
                    check_dis += static_cast<int64_t>(ell);
                }
            }
        }
        if (check_dis != win_dis) {
            return BOBCAT_ERR_INTERNAL;
        }
        const int64_t base_lo = (policy.model == BOBCAT_MODEL_SIGN ? common_lo_q16 : int64_t{0}) - eff_geom.prior_lo_q16;
        const int64_t base_hi = (policy.model == BOBCAT_MODEL_SIGN ? common_hi_q16 : int64_t{0}) - eff_geom.prior_hi_q16;
        for (uint32_t i = 0u; i < qr_cnt; ++i) {
            const int64_t dis_i = static_cast<int64_t>(qr_keys[i] >> 16u);
            out_cands[i] = {
                base_lo - dis_i * int64_t{256},
                base_hi - dis_i * int64_t{256},
                i,
                cand_checked_mask,
                cand_failed_mask,
                0u
            };
        }
        out_prop->cand_count = qr_cnt;
        out_prop->trials = 1u;
        out_prop->iterations = 0u;
        out_prop->corrected_bits = corr;
        out_prop->best_disagree_q8 = win_dis;
        out_prop->second_disagree_q8 = (qr_cnt >= 2u) ? static_cast<int64_t>(qr_keys[1] >> 16u) : INT64_MAX;
        out_prop->omitted_hi_q16 = BOBCAT_LOG_ZERO;
        out_prop->is_complete = true;
        return BOBCAT_OK;
    }

    const size_t saved = arena.mark();
    uint64_t *top_keys = arena.alloc_array<uint64_t>(64u);
    if (top_keys == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const bool analytic = (policy.tail_mode == BOBCAT_TAIL_ANALYTIC);
    const uint32_t *ceil_tbl = bobcat::verify::logadd_ceil_table();
    uint32_t top_cnt = 0u;
    int64_t omitted_rel = BOBCAT_LOG_ZERO;

    if (p.profile == BOBCAT_SHORT_DMR_QR16) {
        uint32_t lut4[4][16];
        for (uint32_t nib = 0u; nib < 4u; ++nib) {
            const int16_t *ln = llr_q8 + nib * 4u;
            for (uint32_t v = 0u; v < 16u; ++v) {
                uint32_t d = 0u;
                for (uint32_t k = 0u; k < 4u; ++k) {
                    const int32_t ell = static_cast<int32_t>(ln[k]);
                    const uint32_t bit = (v >> (3u - k)) & 1u;
                    d += static_cast<uint32_t>((bit == 0u) ? ((ell < 0) ? -ell : 0) : ((ell > 0) ? ell : 0));
                }
                lut4[nib][v] = d;
            }
        }
        for (uint32_t m7 = 0u; m7 < 128u; ++m7) {
            const uint16_t cw16 = kDmrQr16Codewords[m7];
            const uint32_t dis =
                lut4[0][(cw16 >> 12u) & 15u] +
                lut4[1][(cw16 >> 8u) & 15u] +
                lut4[2][(cw16 >> 4u) & 15u] +
                lut4[3][cw16 & 15u];
            const uint64_t key = (static_cast<uint64_t>(dis) << 16u) | static_cast<uint64_t>(m7);
            heap64_push_or_fold(ceil_tbl, top_keys, &top_cnt, key, analytic, &omitted_rel);
        }
        sort_u64_asc(top_keys, top_cnt);
        const uint32_t win_m7 = static_cast<uint32_t>(top_keys[0] & 0xFFFFULL);
        const uint16_t win_cw16 = kDmrQr16Codewords[win_m7];
        out_prop->best_wire_msb[0] = static_cast<uint8_t>((win_cw16 >> 8u) & 0xFFu);
        out_prop->best_wire_msb[1] = static_cast<uint8_t>(win_cw16 & 0xFFu);
        out_prop->best_data_msb[0] = static_cast<uint8_t>(win_m7 << 1u);
    } else if (p.profile == BOBCAT_SHORT_BT_HEC) {
        uint32_t bit_dis[18][2];
        for (uint32_t j = 0u; j < 18u; ++j) {
            uint32_t d0 = 0u;
            uint32_t d1 = 0u;
            for (uint32_t r = 0u; r < 3u; ++r) {
                const int32_t ell = static_cast<int32_t>(llr_q8[j * 3u + r]);
                d0 += static_cast<uint32_t>((ell < 0) ? -ell : 0);
                d1 += static_cast<uint32_t>((ell > 0) ? ell : 0);
            }
            bit_dis[j][0] = d0;
            bit_dis[j][1] = d1;
        }
        uint32_t lut6[3][64];
        for (uint32_t g = 0u; g < 3u; ++g) {
            for (uint32_t v = 0u; v < 64u; ++v) {
                uint32_t d = 0u;
                for (uint32_t k = 0u; k < 6u; ++k) {
                    d += bit_dis[g * 6u + k][(v >> (5u - k)) & 1u];
                }
                lut6[g][v] = d;
            }
        }
        const uint32_t uap_xor = kBtHecUap0[p.uap & 0xFFu];
        uint32_t dis_all[1024];
        uint16_t hist_hi[256]{};
        for (uint32_t m10 = 0u; m10 < 1024u; ++m10) {
            const uint32_t h18 = (m10 << 8u) | static_cast<uint32_t>(kBtHecHdr0[m10] ^ uap_xor);
            const uint32_t dis =
                lut6[0][(h18 >> 12u) & 63u] +
                lut6[1][(h18 >> 6u) & 63u] +
                lut6[2][h18 & 63u];
            dis_all[m10] = dis;
            ++hist_hi[(dis >> 13u) & 0xFFu];
        }
        uint32_t acc_cnt = 0u;
        uint32_t bin_hi = 255u;
        for (uint32_t b = 0u; b < 256u; ++b) {
            acc_cnt += hist_hi[b];
            if (acc_cnt >= 64u) {
                bin_hi = b;
                break;
            }
        }
        uint32_t cutoff_dis = (bin_hi + 1u) << 13u;
        if (hist_hi[bin_hi] > 96u) {
            const uint32_t base_cnt = acc_cnt - hist_hi[bin_hi];
            uint16_t hist_lo[256]{};
            for (uint32_t m10 = 0u; m10 < 1024u; ++m10) {
                const uint32_t d = dis_all[m10];
                if ((d >> 13u) == bin_hi) {
                    ++hist_lo[(d >> 5u) & 0xFFu];
                }
            }
            uint32_t sub_acc = base_cnt;
            for (uint32_t s = 0u; s < 256u; ++s) {
                sub_acc += hist_lo[s];
                if (sub_acc >= 64u) {
                    cutoff_dis = (bin_hi << 13u) + ((s + 1u) << 5u);
                    break;
                }
            }
        }
        for (uint32_t m10 = 0u; m10 < 1024u; ++m10) {
            const uint32_t dis = dis_all[m10];
            if (dis >= cutoff_dis) {
                if (analytic) {
                    omitted_rel = inline_logadd_hi_q16(
                        omitted_rel, -static_cast<int64_t>(dis) * int64_t{256}, ceil_tbl);
                }
                continue;
            }
            const uint64_t key = (static_cast<uint64_t>(dis) << 16u) | static_cast<uint64_t>(m10);
            heap64_push_or_fold(ceil_tbl, top_keys, &top_cnt, key, analytic, &omitted_rel);
        }
        sort_u64_asc(top_keys, top_cnt);
        const uint32_t win_m10 = static_cast<uint32_t>(top_keys[0] & 0xFFFFULL);
        bt_hec_encode_bytes(win_m10, p.uap, out_prop->best_wire_msb);
        out_prop->best_data_msb[0] = static_cast<uint8_t>((win_m10 >> 2u) & 0xFFu);
        out_prop->best_data_msb[1] = static_cast<uint8_t>((win_m10 & 3u) << 6u);
    } else if (p.profile == BOBCAT_SHORT_P25_NID) {
        int32_t *tbin_scratch = arena.alloc_array<int32_t>(384u);
        int32_t *nested_scores = arena.alloc_array<int32_t>(7u * 4096u);
        int32_t *bmax_256 = (!analytic) ? arena.alloc_array<int32_t>(256u) : nullptr;
        int32_t *canon_sc = analytic ? arena.alloc_array<int32_t>(7u * 4096u) : nullptr;
        if (tbin_scratch == nullptr || nested_scores == nullptr ||
            (!analytic && bmax_256 == nullptr) || (analytic && canon_sc == nullptr)) {
            (void)arena.rewind(saved);
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }

        const int32_t sum_abs = gk.p25_nid_propose(llr_q8, tbin_scratch, nested_scores, bmax_256);

        if (!analytic) {
            const int32_t tau = select_bmax256_top64_floor(bmax_256);
            for (uint32_t di = 0u; di < 7u; ++di) {
                const uint16_t duid = static_cast<uint16_t>(kP25LegalDuids[di]);
                const int32_t *sc = nested_scores + di * 4096u;
                for (uint32_t so = 0u; so < 4096u; ++so) {
                    const int32_t s = sc[so];
                    if (s < tau) {
                        continue;
                    }
                    const uint32_t dis = static_cast<uint32_t>((sum_abs - s) >> 1);
                    const uint16_t id16 = static_cast<uint16_t>(kP25Nested.nac_soa8k[so] | duid);
                    const uint64_t key = (static_cast<uint64_t>(dis) << 16u) | static_cast<uint64_t>(id16);
                    if (top_cnt == 64u && key >= top_keys[0]) {
                        continue;
                    }
                    heap64_push_or_fold(ceil_tbl, top_keys, &top_cnt, key, false, &omitted_rel);
                }
            }
        } else {
            // Scatter SoA [di * 4096 + so] into contiguous canonical (x * 7 + di) order so the
            // upward-rounded inline_logadd_hi_q16 fold visits all 28,672 hypotheses in exact
            // canonical (hi, lo, di) order with 0-ULP drift.
            const int32_t *s0 = nested_scores + 0u * 4096u;
            const int32_t *s1 = nested_scores + 1u * 4096u;
            const int32_t *s2 = nested_scores + 2u * 4096u;
            const int32_t *s3 = nested_scores + 3u * 4096u;
            const int32_t *s4 = nested_scores + 4u * 4096u;
            const int32_t *s5 = nested_scores + 5u * 4096u;
            const int32_t *s6 = nested_scores + 6u * 4096u;
            for (uint32_t so = 0u; so < 4096u; ++so) {
                int32_t *dst = canon_sc + static_cast<uint32_t>(kP25Nested.nac_soa8k[so] >> 4u) * 7u;
                dst[0] = s0[so];
                dst[1] = s1[so];
                dst[2] = s2[so];
                dst[3] = s3[so];
                dst[4] = s4[so];
                dst[5] = s5[so];
                dst[6] = s6[so];
            }
            for (uint32_t x = 0u; x < 4096u; ++x) {
                const uint32_t nac_m = x << 4u;
                const int32_t *row7 = canon_sc + x * 7u;
                for (uint32_t di = 0u; di < 7u; ++di) {
                    const uint32_t dis = static_cast<uint32_t>((sum_abs - row7[di]) >> 1);
                    const uint64_t key = (static_cast<uint64_t>(dis) << 16u) |
                                         static_cast<uint64_t>(nac_m | kP25LegalDuids[di]);
                    if (top_cnt == 64u && key >= top_keys[0]) {
                        omitted_rel = inline_logadd_hi_q16(
                            omitted_rel, -static_cast<int64_t>(dis) * int64_t{256}, ceil_tbl);
                        continue;
                    }
                    heap64_push_or_fold(ceil_tbl, top_keys, &top_cnt, key, true, &omitted_rel);
                }
            }
        }
        sort_u64_asc(top_keys, top_cnt);
        const uint32_t win_m16 = static_cast<uint32_t>(top_keys[0] & 0xFFFFULL);
        out_prop->best_data_msb[0] = static_cast<uint8_t>((win_m16 >> 8u) & 0xFFu);
        out_prop->best_data_msb[1] = static_cast<uint8_t>(win_m16 & 0xFFu);
        const uint64_t win_w64 =
            kP25NacHi6[(win_m16 >> 10u) & 63u] ^
            kP25NacLo6[(win_m16 >> 4u) & 63u] ^
            kP25DuidCw64[win_m16 & 15u];
        write_be64(out_prop->best_wire_msb, win_w64);
    } else {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }

    const int64_t win_dis = static_cast<int64_t>(top_keys[0] >> 16u);
    uint8_t re_wire[8]{};
    if (short_encode_profile(p, out_prop->best_data_msb, re_wire) != BOBCAT_OK ||
        memcmp(re_wire, out_prop->best_wire_msb, geom.obs_bytes) != 0 ||
        disagree_packed_msb_q8(llr_q8, re_wire, geom.obs_bits) != win_dis) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }

    const int64_t base_lo = (policy.model == BOBCAT_MODEL_SIGN ? common_lo_q16 : int64_t{0}) - eff_geom.prior_lo_q16;
    const int64_t base_hi = (policy.model == BOBCAT_MODEL_SIGN ? common_hi_q16 : int64_t{0}) - eff_geom.prior_hi_q16;

    for (uint32_t i = 0u; i < top_cnt; ++i) {
        const int64_t dis_i = static_cast<int64_t>(top_keys[i] >> 16u);
        out_cands[i] = {
            base_lo - dis_i * int64_t{256},
            base_hi - dis_i * int64_t{256},
            i,
            cand_checked_mask,
            cand_failed_mask,
            0u
        };
    }

    out_prop->cand_count = top_cnt;
    out_prop->trials = 1u;
    out_prop->iterations = 0u;
    out_prop->corrected_bits = count_hard_changes_msb(llr_q8, out_prop->best_wire_msb, geom.obs_bits);
    out_prop->best_disagree_q8 = win_dis;
    out_prop->second_disagree_q8 = (top_cnt >= 2u) ? static_cast<int64_t>(top_keys[1] >> 16u) : INT64_MAX;
    out_prop->omitted_hi_q16 = (analytic && omitted_rel != BOBCAT_LOG_ZERO)
        ? ((common_hi_q16 - eff_geom.prior_hi_q16) + omitted_rel)
        : BOBCAT_LOG_ZERO;

    (void)arena.rewind(saved);
    return BOBCAT_OK;
}

} // namespace bobcat::golay
