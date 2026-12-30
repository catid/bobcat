/*
 * Bobcat (BOBCAT_1.0) — Per-TU Single-Block 2-Family (`eBCH-BMA` + `ZT`) Solver Body
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Included strictly inside `namespace bobcat::fec_detail { namespace { ... } }` of each
 * isolated ISA TU (`SCALAR`, `SSSE3`, `AVX2`, `AVX512`, `NEON_V80`, `WASM_SIMD128`) so that
 * every helper template and kernel has internal (`static`) linkage (`0` `.text` COMDATs!).
 */

#include "fec_simd.inl"
#include "checkpoint.inl"
#include "p7_traits.inl"
#if !defined(BOBCAT_SLIM_ZT)
#include "p7_wave.inl"
#include "p7_paged.inl"
#include "p7_compact.inl"
#include "p7.inl"
#endif
#include "acs.inl"
#include "events.inl"
#include "multirate.inl"
#include "scheduled64.inl"
#if !defined(BOBCAT_SLIM_ZT)
#include "fec_highrate256.inl"
#include "fec_ebch_bma.inl"
#endif
#include "fec_fast_u8.inl"
#include "fec_layer2_kernels.inl"

inline constexpr zt_impl::Limits kGeneralMid{98, 4280, 8200, 7, 8, 0, 0};
inline constexpr zt_impl::Limits kGeneralMid128Low{104, 4280, 8200, 5, 8, 0, 0};
inline constexpr zt_impl::Limits kGeneralMid128High{98, 4800, 8800, 4, 8, 0, 0};
inline constexpr zt_impl::Limits kGeneralDeep128Low{118, 9800, 26000, 6, 8, 0, 0};
inline constexpr zt_impl::Limits kGeneralDeep128High{124, 9800, 23600, 1, 8, 0, 0};
inline constexpr zt_impl::Limits kGeneralMid1024Half{112, 6656, 12000, 6, 8, 0, 0};
inline constexpr zt_impl::Limits kGeneralTinyMid{66, 383, 2600, 9, 7, 0, 0};
inline constexpr zt_impl::Limits kGeneralTinyDeep{70, 511, 4200, 9, 7, 0, 0};
inline constexpr zt_impl::Limits kGeneralSub24UltraFast{52, 127, 540, 10, 7, 0, 0};
inline constexpr zt_impl::Limits kGeneralSub24Fast{58, 191, 900, 10, 7, 0, 0};
inline constexpr zt_impl::Limits kGeneralSub24Deep{70, 223, 3200, 9, 7, 0, 0};
inline constexpr zt_impl::Limits kGeneralDeep{124, 9800, 23600, 6, 8, 0, 0};

consteval zt_impl::Limits make_limits_256_nodes(zt_impl::Limits p) noexcept {
    p.max_nodes = (p.max_nodes * 3) / 2;
    return p;
}

consteval zt_impl::Limits make_limits_256_scale4(zt_impl::Limits p) noexcept {
    p.max_nodes = (p.max_nodes * 3) / 2;
    p.radius    = (p.radius * 4 + p.scale / 2) / p.scale;
    p.scale     = 4;
    p.band      = 4;
    return p;
}

inline constexpr zt_impl::Limits kGeneralMid256Tbl[3] = {
    kGeneralMid,
    make_limits_256_nodes(kGeneralMid),
    make_limits_256_scale4(kGeneralMid),
};
inline constexpr zt_impl::Limits kGeneralTinyMid256Tbl[3] = {
    kGeneralTinyMid,
    make_limits_256_nodes(kGeneralTinyMid),
    make_limits_256_scale4(kGeneralTinyMid),
};
inline constexpr zt_impl::Limits kGeneralTinyDeep256Tbl[3] = {
    kGeneralTinyDeep,
    make_limits_256_nodes(kGeneralTinyDeep),
    make_limits_256_scale4(kGeneralTinyDeep),
};
inline constexpr zt_impl::Limits kGeneralDeep256Tbl[3] = {
    kGeneralDeep,
    make_limits_256_nodes(kGeneralDeep),
    make_limits_256_scale4(kGeneralDeep),
};

inline constexpr zt_impl::Limits kP7TinyMid{84, 1600, 4800, 13, 7, -9, 20};

inline constexpr zt_impl::Limits kHrUltraFast{56, 96, 280, 10, 7, 0, 0};
inline constexpr zt_impl::Limits kHrFast{64, 160, 520, 9, 7, 0, 0};
inline constexpr zt_impl::Limits kHrMid{92, 340, 2400, 8, 7, 0, 0};
inline constexpr zt_impl::Limits kHrDeep{116, 511, 6400, 7, 7, 0, 0};
inline constexpr zt_impl::Limits kHr24UltraFast{56, 80, 240, 10, 7, 0, 0};
inline constexpr zt_impl::Limits kHr24Fast{64, 128, 440, 9, 7, 0, 0};
inline constexpr zt_impl::Limits kHr24Deep{108, 223, 3200, 7, 7, 0, 0};

// Compile-time workspace ceilings across all 6 ISAs
static_assert(sizeof(zt_impl::multirate::Small) <= 32768u);
static_assert(sizeof(zt_impl::multirate::Scheduled64) <= 32768u);
static_assert(sizeof(fast_u8::C2L1WorkspaceT<wire::Format>) <= 32768u);
static_assert(sizeof(fast_u8::Quick32_1024) <= 32768u);
static_assert(sizeof(fast_u8::FixedL1_1024) <= 32768u);
#if !defined(BOBCAT_SLIM_ZT)
static_assert(sizeof(ebch_impl::EbchShortWorkspaceL1) <= 32768u);
static_assert(sizeof(zt_impl::Compact) <= 32768u);
static_assert(sizeof(zt_impl::multirate::HighRate256) <= 32768u);
static_assert(sizeof(zt_impl::multirate::Small24K) <= 23808u);
static_assert(sizeof(zt_impl::multirate::HighRate24K) <= 23808u);
static_assert(sizeof(zt_impl::Middle) <= 504064u);
static_assert(sizeof(zt_impl::Thorough) <= 504064u);
static_assert(sizeof(zt_impl::multirate::Large) <= 504064u);
static_assert(sizeof(fast_u8::C1WorkspaceT<wire::Format>) <= 520192u);
static_assert(sizeof(fast_u8::C1WorkspaceT<wire::Format>) <= 522240u,
              "C1WorkspaceT must leave >= 2 KiB stack margin inside 512 KiB");
static_assert(sizeof(fast_u8::Fixed1024Workspace<8703>) <= 522240u);
static_assert(sizeof(fast_u8::Fixed1024DialWorkspace) <= 522240u);
#endif

// Progressive 4-tier `max_effort` ceiling policy (`ULTRA_FAST=0, FAST=1, BALANCED=2, DEEP=3`):
//   - `ULTRA_FAST`: `u8 UltraFast (cap B)`
//   - `FAST`:       `u8 UltraFast (cap <= 4) -> u8 Fast (cap B)`
//   - `BALANCED`:   `u8 UltraFast (cap <= 4) -> Balanced (cap B)`
//   - `DEEP`:       `u8 UltraFast (cap <= 4) -> Balanced (cap <= 16, reserving >= 8 for Deep) -> Deep (cap B)`
inline void compute_max_effort_stage_caps(
    bobcat_effort_t max_eff, int total,
    int &uf_cap, int &fast_cap, int &bal_cap, int &deep_cap) noexcept {
    uf_cap = 0;
    fast_cap = 0;
    bal_cap = 0;
    deep_cap = 0;
    if (max_eff == BOBCAT_EFFORT_ULTRA_FAST) {
        uf_cap = total;
        return;
    }
    if (max_eff == BOBCAT_EFFORT_FAST) {
        uf_cap = (total > 4) ? 4 : ((total > 1) ? (total / 2) : 0);
        fast_cap = total;
        return;
    }
    if (max_eff == BOBCAT_EFFORT_BALANCED) {
        uf_cap = (total > 8) ? 4 : ((total > 2) ? (total / 3) : 0);
        bal_cap = total;
        return;
    }
    // BOBCAT_EFFORT_DEEP (reserve-eight ladder)
    const int capped = (total < 64) ? total : 64;
    int avail = (capped > 8) ? (capped - 8) : 0;
    if (avail > 16) avail = 16;
    bal_cap = avail;
    uf_cap = (bal_cap >= 8) ? 4 : (bal_cap / 2);
    deep_cap = total;
}

inline void pack_u64_to_bytes_lsb(const U64 *u, int k_bits, uint8_t *dst) noexcept {
    const int k_bytes = (k_bits + 7) >> 3;
    BOBCAT_FEC_NOVEC_LOOP
    for (int b = 0; b < k_bytes; ++b) {
        dst[b] = static_cast<uint8_t>((u[b >> 3] >> ((b & 7) * 8)) & 0xFFu);
    }
    if ((k_bits & 7) != 0 && k_bytes > 0) {
        dst[k_bytes - 1] &= static_cast<uint8_t>((1u << (k_bits & 7)) - 1u);
    }
}

BOBCAT_FEC_SCALAR_FN inline int32_t compute_block_soft_cost(int n, int k, const U64 *u, const I8 *clean_rx) noexcept {
    uint8_t tx[wire::kMaxBlockN];
    uint8_t *txp = tx;
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(txp));
#endif
    if (!wire::encode_single_block_u64(n, k, u, txp)) {
        return 1000000000;
    }
    int32_t cost = 0;
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < n; ++j) {
        const int v = static_cast<int>(clean_rx[j]);
        const uint8_t rx_bit = (v < 0) ? 1u : 0u;
        if ((txp[j] & 1u) != rx_bit) {
            cost += (v < 0) ? -v : v;
        }
    }
    return cost;
}

struct BlockJudge {
    const SingleBlockDecodeReq &req;
    SingleBlockDecodeOut       &out;
    const I8                   *clean_rx;
    int                         words;
    bool                        live;
    int                         total_cap;
    int                         budget;
    int                         checks_used;
    bobcat_effort_t             stage_effort;
    bool                        accepted;
    bool                        budget_stopped;

    // Exact 128-bit deduplication across ALL stages & efforts (`0` duplicate verifier calls!)
    int                         n_prior;
    U64                         prior_fp0[128];
    U64                         prior_fp1[128];

    // Collected candidates when `req.capture_alts == true` (`S >= 2` sub-blocks)
    int                         n_collected;
    int32_t                     coll_cost[4];
    U64                         coll_u[4][16];

    BlockJudge(const SingleBlockDecodeReq &r, SingleBlockDecodeOut &o, const I8 *rx_clean) noexcept
        : req(r),
          out(o),
          clean_rx(rx_clean),
          words((r.k + 63) >> 6),
          live(!r.capture_alts && r.verify_cb != nullptr),
          total_cap(r.capture_alts
                        ? ((r.effort == BOBCAT_EFFORT_ULTRA_FAST || r.effort == BOBCAT_EFFORT_FAST) ? 2 : 4)
                        : (live ? static_cast<int>(r.max_verify_calls > 65535u ? 65535u : r.max_verify_calls) : 1)),
          budget(0),
          checks_used(0),
          stage_effort(r.effort),
          accepted(false),
          budget_stopped(false),
          n_prior(0),
          n_collected(0) {}

    static inline void compute_fp128(const U64 *u_clean, int nw, U64 &h0, U64 &h1) noexcept {
        if (nw <= 2) {
            h0 = (nw >= 1) ? u_clean[0] : 0ULL;
            h1 = (nw == 2) ? u_clean[1] : 0ULL;
            return;
        }
        U64 a = 0x9E3779B97F4A7C15ULL ^ static_cast<U64>(nw);
        U64 b = 0xD1B54A32D192ED03ULL;
        for (int w = 0; w < nw; ++w) {
            U64 x = u_clean[w] + 0x9E3779B97F4A7C15ULL * static_cast<U64>(w + 1);
            x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ULL;
            x = (x ^ (x >> 27u)) * 0x94D049BB133111EBULL;
            x ^= (x >> 31u);
            a = ((a << 13u) | (a >> 51u)) ^ x;
            b = (b * 0x9E3779B97F4A7C15ULL) + (x ^ u_clean[w]);
        }
        h0 = a;
        h1 = b;
    }

    bool check_or_record_fp(U64 h0, U64 h1) noexcept {
        BOBCAT_FEC_NOVEC_LOOP
        for (int p = 0; p < n_prior; ++p) {
            if (prior_fp0[p] == h0 && prior_fp1[p] == h1) return true;
        }
        if (n_prior < 128) {
            prior_fp0[n_prior] = h0;
            prior_fp1[n_prior] = h1;
            ++n_prior;
        }
        return false;
    }

    bool open(bobcat_effort_t which, int ceiling) noexcept {
        if (accepted) return false;
        if (checks_used >= ceiling) {
            if (checks_used >= total_cap) budget_stopped = true;
            return false;
        }
        stage_effort = which;
        budget = ceiling;
        return true;
    }

    bool remaining() const noexcept {
        return !accepted && (checks_used < budget);
    }

    bool same_u(const U64 *a, const U64 *b) const noexcept {
        for (int w = 0; w < words; ++w) {
            if (a[w] != b[w]) return false;
        }
        return true;
    }

    bool pins_ok(const U64 *u) const noexcept {
        if (!req.known_mask || !req.known_bits) return true;
        for (int w = 0; w < words; ++w) {
            const U64 m = (w + 1 == words) ? (req.known_mask[w] & low(req.k)) : req.known_mask[w];
            if ((u[w] & m) != (req.known_bits[w] & m)) return false;
        }
        return true;
    }

    bool verify_candidate(const U64 *u_raw, U64 *) noexcept {
        if (!remaining()) {
            if (!accepted && checks_used >= total_cap) budget_stopped = true;
            return accepted;
        }

        U64 u_clean[16];
        zero_bytes_novec(u_clean, sizeof(u_clean));
        copy_u64_n_novec(u_clean, u_raw, words);
        if (words > 0) u_clean[words - 1] &= low(req.k);
        if (!pins_ok(u_clean)) return false;

        if (req.capture_alts) {
            for (int c = 0; c < n_collected; ++c) {
                if (same_u(coll_u[c], u_clean)) return false;
            }
            const int32_t c_cost = compute_block_soft_cost(req.n, req.k, u_clean, clean_rx);
            if (n_collected < 4) {
                int pos = n_collected++;
                while (pos > 0 && c_cost < coll_cost[pos - 1]) {
                    coll_cost[pos] = coll_cost[pos - 1];
                    copy_u64_16_novec(coll_u[pos], coll_u[pos - 1]);
                    --pos;
                }
                coll_cost[pos] = c_cost;
                copy_u64_16_novec(coll_u[pos], u_clean);
            }
            ++checks_used;
            if (checks_used >= budget) {
                accepted = true;
                return true;
            }
            return false;
        }

        U64 fp0 = 0ULL, fp1 = 0ULL;
        compute_fp128(u_clean, words, fp0, fp1);
        if (check_or_record_fp(fp0, fp1)) return false;

        if (live) {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
            if ((req.k & 63) == 0) {
                ++checks_used;
                if (!req.verify_cb(reinterpret_cast<const uint8_t *>(u_clean), static_cast<uint32_t>(req.k), req.verify_ctx)) {
                    if (checks_used >= total_cap) budget_stopped = true;
                    return false;
                }
            } else
#endif
            {
                uint8_t cand_bytes[128];
                zero_bytes_novec(cand_bytes, sizeof(cand_bytes));
                pack_u64_to_bytes_lsb(u_clean, req.k, cand_bytes);
                ++checks_used;
                if (!req.verify_cb(cand_bytes, static_cast<uint32_t>(req.k), req.verify_ctx)) {
                    if (checks_used >= total_cap) budget_stopped = true;
                    return false;
                }
            }
        } else {
            ++checks_used;
        }

        accepted = true;
        copy_u64_16_novec(out.u_best, u_clean);
        out.effort_used = stage_effort;
        return true;
    }

    BOBCAT_FEC_SCALAR_FN bool verify_candidate_short2(uint64_t v0, uint64_t v1) noexcept {
        if (!remaining()) {
            if (!accepted && checks_used >= total_cap) budget_stopped = true;
            return accepted;
        }
        if (req.capture_alts || words > 2) {
            U64 u_tmp[16];
            zero_bytes_novec(u_tmp, sizeof(u_tmp));
            u_tmp[0] = v0;
            u_tmp[1] = v1;
            return verify_candidate(u_tmp, nullptr);
        }
        U64 u0 = v0;
        U64 u1 = (words == 2) ? v1 : 0ULL;
        if (words == 1) u0 &= low(req.k);
        else if (words == 2) u1 &= low(req.k);
        if (req.known_mask && req.known_bits) {
            if (words >= 1) {
                const U64 m0 = (words == 1) ? (req.known_mask[0] & low(req.k)) : req.known_mask[0];
                if ((u0 & m0) != (req.known_bits[0] & m0)) return false;
            }
            if (words == 2) {
                const U64 m1 = req.known_mask[1] & low(req.k);
                if ((u1 & m1) != (req.known_bits[1] & m1)) return false;
            }
        }

        if (check_or_record_fp(u0, u1)) return false;

        if (live) {
            uint8_t cand_bytes[16];
            const int kb = mn(16, (req.k + 7) >> 3);
            BOBCAT_FEC_NOVEC_LOOP
            for (int b = 0; b < kb; ++b) {
                const U64 wv = (b < 8) ? u0 : u1;
                cand_bytes[b] = static_cast<uint8_t>((wv >> ((b & 7) * 8)) & 0xFFu);
            }
            if ((req.k & 7) != 0 && kb > 0) {
                cand_bytes[kb - 1] &= static_cast<uint8_t>((1u << (req.k & 7)) - 1u);
            }
            ++checks_used;
            if (!req.verify_cb(cand_bytes, static_cast<uint32_t>(req.k), req.verify_ctx)) {
                if (checks_used >= total_cap) budget_stopped = true;
                return false;
            }
        } else {
            ++checks_used;
        }

        accepted = true;
        zero_bytes_novec(out.u_best, sizeof(out.u_best));
        out.u_best[0] = u0;
        out.u_best[1] = u1;
        out.effort_used = stage_effort;
        return true;
    }

    void finalize_out() noexcept {
        if (req.capture_alts) {
            out.verify_calls = 0u;
            out.effort_used = stage_effort;
            if (n_collected == 0) {
                out.status = BlockSolveStatus::kRejected;
                out.margin = 0;
                out.n_alts = 0u;
                return;
            }
            out.status = BlockSolveStatus::kUnverifiedBest;
            copy_u64_16_novec(out.u_best, coll_u[0]);
            out.n_alts = static_cast<uint8_t>(n_collected - 1);
            for (int a = 0; a < int(out.n_alts); ++a) {
                const int32_t d = coll_cost[a + 1] - coll_cost[0];
                out.alt_delta[a] = (d > 0) ? d : 0;
                copy_u64_16_novec(out.u_alt[a], coll_u[a + 1]);
            }
            out.margin = (out.n_alts > 0u) ? out.alt_delta[0] : 32767;
            return;
        }

        out.verify_calls = live ? static_cast<uint32_t>(checks_used) : 0u;
        if (accepted) {
            out.status = live ? BlockSolveStatus::kVerified : BlockSolveStatus::kUnverifiedBest;
            return;
        }
        out.effort_used = req.effort;
        out.status = (live && (budget_stopped || checks_used >= total_cap))
                         ? BlockSolveStatus::kBudgetExhausted
                         : BlockSolveStatus::kRejected;
    }
};

#if !defined(BOBCAT_SLIM_ZT)
#include "fec_short32_ml.inl"
#include "fec_frozen_osd.inl"

__attribute__((always_inline)) inline uint64_t ebch_tested_bloom_bit(uint64_t v0, uint64_t v1) noexcept {
    return uint64_t{1} << static_cast<unsigned>(((v0 ^ (v1 * 0x9E3779B97F4A7C15ULL)) * 0xBF58476D1CE4E5B9ULL) >> 58u);
}

BOBCAT_FEC_SCALAR_FN void drain_ebch_unique_limit(
    const ebch_impl::EbchShortWorkspaceL1 &ws,
    BlockJudge &judge,
    uint64_t (*tested_u)[2],
    int &n_tested,
    uint64_t &tested_bloom,
    int max_checks_here,
    int max_cost_inclusive) noexcept {
    for (int i = 0; i < ws.top.cnt && judge.remaining() && judge.checks_used < max_checks_here; ++i) {
        if (ws.top.cost[i] > max_cost_inclusive) break;
        const uint64_t v0 = ws.top.u0[i];
        const uint64_t v1 = ws.top.u1[i];
        const uint64_t hbit = ebch_tested_bloom_bit(v0, v1);
        if ((tested_bloom & hbit) != 0ULL) {
            bool seen = false;
            for (int t = 0; t < n_tested; ++t) {
                if (tested_u[t][0] == v0 && tested_u[t][1] == v1) {
                    seen = true;
                    break;
                }
            }
            if (seen) continue;
        }
        tested_bloom |= hbit;
        if (n_tested < 64) {
            tested_u[n_tested][0] = v0;
            tested_u[n_tested][1] = v1;
            ++n_tested;
        }
        if (judge.verify_candidate_short2(v0, v1)) return;
    }
}

BOBCAT_FEC_SCALAR_FN void drain_ebch_unique(
    const ebch_impl::EbchShortWorkspaceL1 &ws,
    BlockJudge &judge,
    uint64_t (*tested_u)[2],
    int &n_tested,
    uint64_t &tested_bloom) noexcept {
    drain_ebch_unique_limit(ws, judge, tested_u, n_tested, tested_bloom, judge.budget, 1000000000);
}

#if BOBCAT_FEC_TU_ISA == 5
__attribute__((always_inline))
#endif
BOBCAT_FEC_SCALAR_FN inline void run_perturbed_ebch_pass(
    ebch_impl::EbchShortWorkspaceL1 &ws,
    int mean_q,
    int pass,
    bool with_o3,
    int b2_lw_cap,
    int b2_hits,
    bool with_bma3,
    int b3_lw,
    int b3_w,
    int b3_hits) noexcept {
    const int sc_num = (pass < 3) ? 11 : ((pass < 5) ? 16 : 22);
    const int amp    = ((mean_q * sc_num) >> 4) + 6;
    uint32_t lcg     = 0x9E4A2B53u + 0xA3613059u * static_cast<uint32_t>(pass);
    for (int j = 0; j < ws.n_act; ++j) {
        const int base = ws.llr_free[j];
        if (base == 0) {
            ws.llr_pert[j] = 0;
        } else {
            lcg = 1664525u * lcg + 1013904223u;
            const uint8_t u8 = static_cast<uint8_t>(lcg >> 24u);
            const int pen    = (amp * static_cast<int>(ebch_impl::short_exp_lut_u8(u8)) + 16) >> 5;
            const int mg     = mx(1, mn(1023, mag(base) + 256 - pen));
            ws.llr_pert[j]   = static_cast<int16_t>((base < 0) ? -mg : mg);
        }
    }
    ws.delta_mrb(ws.llr_pert, 10);
    ws.order_one();
    ws.order_two(ws.length);
    if (with_o3) {
        ws.order_three(mn(ws.length, 16));
    }
    ws.template box_pass<2>(mn(ws.length, b2_lw_cap), ws.length, 2, 0, b2_hits, 1);
    if (with_bma3) {
        ws.template box_pass<3>(b3_lw, mn(ws.length, b3_w), 2, 1, b3_hits, 2);
    }
}

// Ordered-statistics / Box-and-Match list search for `33 <= n <= 96` (kept out of line so the
// O(n) clean hard-decision front end stays small; JIT runtimes tier the two parts up separately).
BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_short_ebch_search(
    const SingleBlockDecodeReq &req,
    const I8 *clean_rx,
    BlockJudge &judge,
    ebch_impl::EbchShortWorkspaceL1 &ws,
    uint64_t (*tested_u)[2],
    int n_tested,
    uint64_t tested_bloom,
    bool uf_already_opened,
    int pre_uf_cap,
    int pre_fast_cap,
    int pre_bal_cap,
    int pre_deep_cap) noexcept {
    ws.top.init((req.n <= 64) ? 72 : 64);

    ws.pinned_u[0]   = 0ULL;
    ws.pinned_u[1]   = 0ULL;
    ws.pinned_par[0] = 0ULL;
    ws.pinned_par[1] = 0ULL;
    ws.k_act         = 0;
    ws.m             = req.n - req.k;
    ws.pw            = ws.u_mem.setup.code.pw;
    ws.sign_y[0]     = 0ULL;
    ws.sign_y[1]     = 0ULL;

    int sum_abs_free = 0;
    int surv_free    = 0;

    for (int i = 0; i < req.k; ++i) {
        const bool is_pinned = (req.known_mask && req.known_bits) &&
                               (((req.known_mask[i >> 6] >> (i & 63)) & 1ULL) != 0ULL);
        if (is_pinned) {
            const bool b_val = ((req.known_bits[i >> 6] >> (i & 63)) & 1ULL) != 0ULL;
            if (b_val) {
                if (i < 64) ws.pinned_u[0] |= (uint64_t{1} << i);
                else        ws.pinned_u[1] |= (uint64_t{1} << (i - 64));
                ws.pinned_par[0] ^= ws.u_mem.setup.code.r_words[i][0];
                ws.pinned_par[1] ^= ws.u_mem.setup.code.r_words[i][1];
            }
        } else {
            const int idx = ws.k_act++;
            ws.act_orig_col[idx]  = static_cast<uint8_t>(i);
            ws.u_mem.setup.act_parity[idx][0] = ws.u_mem.setup.code.r_words[i][0];
            ws.u_mem.setup.act_parity[idx][1] = ws.u_mem.setup.code.r_words[i][1];
            const int v = static_cast<int>(clean_rx[ws.u_mem.setup.code.sys_perm[i]]);
            ws.y_log[idx]    = static_cast<int8_t>(v);
            ws.abs_y[idx]    = static_cast<uint8_t>(mag(v));
            ws.llr_free[idx] = static_cast<int16_t>(v * 4);
            if (v < 0) ws.sign_y[idx >> 6] |= (uint64_t{1} << (idx & 63));
            if (v != 0) { sum_abs_free += mag(v); ++surv_free; }
        }
    }

    ws.n_act = ws.k_act + ws.m;
    for (int c = 0; c < ws.m; ++c) {
        const int idx = ws.k_act + c;
        ws.act_orig_col[idx] = static_cast<uint8_t>(req.k + c);
        int v = static_cast<int>(clean_rx[ws.u_mem.setup.code.sys_perm[req.k + c]]);
        if ((ws.pinned_par[c >> 6] >> (c & 63)) & 1ULL) v = -v;
        ws.y_log[idx]    = static_cast<int8_t>(v);
        ws.abs_y[idx]    = static_cast<uint8_t>(mag(v));
        ws.llr_free[idx] = static_cast<int16_t>(v * 4);
        if (v < 0) ws.sign_y[idx >> 6] |= (uint64_t{1} << (idx & 63));
        if (v != 0) { sum_abs_free += mag(v); ++surv_free; }
    }

    if (ws.k_act == 0) {
        const bobcat_effort_t rep_eff = judge.live ? BOBCAT_EFFORT_ULTRA_FAST : req.effort;
        if (judge.open(rep_eff, judge.total_cap)) {
            U64 u_full[16];
            zero_bytes_novec(u_full, sizeof(u_full));
            copy_u64_n_novec(u_full, ws.pinned_u, 2);
            judge.verify_candidate(u_full, nullptr);
        }
        return;
    }

    auto drain_unique = [&]() noexcept BOBCAT_FEC_SCALAR_FN {
        drain_ebch_unique(ws, judge, tested_u, n_tested, tested_bloom);
    };

    if (ws.k_act <= 13) {
        ws.exact_gray_codebook_ml();
        if (judge.live && !req.capture_alts) {
            if (pre_uf_cap > judge.checks_used &&
                (uf_already_opened || judge.open(BOBCAT_EFFORT_ULTRA_FAST, pre_uf_cap))) {
                drain_unique();
            }
            if (!judge.accepted && pre_fast_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_FAST, pre_fast_cap)) drain_unique();
            if (!judge.accepted && pre_bal_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_BALANCED, pre_bal_cap)) drain_unique();
            if (!judge.accepted && pre_deep_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_DEEP, pre_deep_cap)) drain_unique();
            return;
        }
        if (judge.open(req.effort, judge.total_cap)) drain_unique();
        return;
    }

    const bool is_live_prog = (judge.live && !req.capture_alts);
    const bobcat_effort_t max_eff = req.effort;
    const bool is_deep = (max_eff == BOBCAT_EFFORT_DEEP);

    auto try_live_uf_probe = [&](int sub_cap, int max_cost_inc = 1000000000) noexcept BOBCAT_FEC_SCALAR_FN -> bool {
        if (!is_live_prog || pre_uf_cap <= judge.checks_used) return false;
        const int target_checks = mn(pre_uf_cap, sub_cap);
        if (target_checks <= judge.checks_used) return false;
        if (uf_already_opened || judge.open(BOBCAT_EFFORT_ULTRA_FAST, pre_uf_cap)) {
            uf_already_opened = true;
            drain_ebch_unique_limit(ws, judge, tested_u, n_tested, tested_bloom, target_checks, max_cost_inc);
        }
        return judge.accepted || (!judge.remaining() && judge.checks_used >= judge.total_cap);
    };

    auto has_untested_top = [&](int scan_lim) noexcept BOBCAT_FEC_SCALAR_FN -> bool {
        const int lim = mn(ws.top.cnt, scan_lim);
        for (int i = 0; i < lim; ++i) {
            const uint64_t v0 = ws.top.u0[i];
            const uint64_t v1 = ws.top.u1[i];
            const uint64_t hbit = ebch_tested_bloom_bit(v0, v1);
            if ((tested_bloom & hbit) == 0ULL) return true;
            bool seen = false;
            for (int t = 0; t < n_tested; ++t) {
                if (tested_u[t][0] == v0 && tested_u[t][1] == v1) {
                    seen = true;
                    break;
                }
            }
            if (!seen) return true;
        }
        return false;
    };

    // Unified single-basis MRB setup (`s_cap = 11`) + OSD-0/1 + Kaneko Order-2 ML early-stop
    ws.init_mrb(ws.llr_free, 11);
    ws.order_one();

    if (is_live_prog && ws.top.cnt > 0) {
        if (ws.order2_lb > 0 && ws.top.cost[0] <= ws.order2_lb) {
            if (try_live_uf_probe(pre_uf_cap, ws.order2_lb)) return;
        }
        if (judge.total_cap >= 16 && (ws.top.cost[0] * 5 <= sum_abs_free)) {
            if (try_live_uf_probe(judge.checks_used + 1)) return;
        }
    }

    // SIMD OSD-2 + Kaneko Order-3 ML early-stop (`~3.3-5.0 us` wf p50) before OSD-3(24)
    ws.order_two(ws.length);
    if (is_live_prog && ws.top.cnt > 0) {
        if (ws.order3_lb > 0 && ws.top.cost[0] <= ws.order3_lb) {
            if (try_live_uf_probe(pre_uf_cap, ws.order3_lb)) return;
        }
        if (judge.total_cap >= 16 && (req.n <= 64 || (ws.top.cost[0] * 7 <= sum_abs_free * 2))) {
            if (try_live_uf_probe(mn(2, judge.checks_used + 1))) return;
        }
    }
    ws.order_three(mn(ws.length, (is_deep && req.n > 64) ? 24 : 18));
    if (is_live_prog && ws.top.cnt > 0 && judge.total_cap >= 16 &&
        (req.n <= 64 || (ws.top.cost[0] * 7 <= sum_abs_free * 2))) {
        if (try_live_uf_probe(mn(3, judge.checks_used + 1))) return;
    }
    if (is_deep && req.n <= 64) {
        ws.order_three(mn(ws.length, 24), 18);
        if (is_live_prog && judge.total_cap >= 16 && has_untested_top(1)) {
            if (try_live_uf_probe(mn(3, judge.checks_used + 1))) return;
        }
    }

    // Perturbed multi-basis OSD + Box-and-Match helper (`s_cap = 10`, incremental `delta_mrb`)
    const int mean_q = (sum_abs_free * 4) / (surv_free > 0 ? surv_free : 1);
    auto run_perturbed_pass = [&](int pass, bool with_o3, int b2_lw_cap, int b2_hits, bool with_bma3, int b3_lw, int b3_w, int b3_hits) noexcept {
        run_perturbed_ebch_pass(ws, mean_q, pass, with_o3, b2_lw_cap, b2_hits, with_bma3, b3_lw, b3_w, b3_hits);
    };

    // Pass 0B (`ULTRA_FAST` tier; uses target `left_width` when escalating so Pass 0C resumes seamlessly)
    const int p0_b2_lw  = (max_eff >= BOBCAT_EFFORT_BALANCED) ? ws.length : mn(ws.length, 45);
    const int p0_b32_lw = (max_eff == BOBCAT_EFFORT_ULTRA_FAST) ? 22 : ((max_eff == BOBCAT_EFFORT_FAST) ? 26 : 29);

    ws.template box_pass<2>(p0_b2_lw, ws.length, 2, 0, 960, 1);
    const int b2_sp = ws.last_clean_p;
    const int b2_ep = ws.last_end_p;
    const int b2_ri = ws.last_resume_i;
    if (req.n <= 64 && is_live_prog && judge.total_cap >= 16 && has_untested_top(1)) {
        if (try_live_uf_probe(mn(4, judge.checks_used + 1))) return;
    }

    ws.template box_pass<3>(p0_b32_lw, ws.length, 2, 1, 760, 2);
    const int b32_sp = ws.last_clean_p;
    const int b32_ep = ws.last_end_p;
    const int b32_ri = ws.last_resume_i;

    if (max_eff == BOBCAT_EFFORT_ULTRA_FAST) {
        if (req.n <= 64 && is_live_prog && judge.total_cap >= 16 && has_untested_top(4)) {
            if (try_live_uf_probe(mn(8, judge.checks_used + 4))) return;
        }
        ws.template box_pass<3>(16, mn(ws.length, 30), 3, 3, 200, 2);
        if (is_live_prog) {
            if (pre_uf_cap > judge.checks_used &&
                (uf_already_opened || judge.open(BOBCAT_EFFORT_ULTRA_FAST, pre_uf_cap))) {
                drain_unique();
            }
        } else if (judge.open(max_eff, judge.total_cap)) {
            drain_unique();
        }
        return;
    }

    if (is_live_prog && try_live_uf_probe(pre_uf_cap)) return;

    if (max_eff >= BOBCAT_EFFORT_BALANCED && (b2_sp < p0_b2_lw || b2_ri > 0)) {
        ws.template box_pass<2>(p0_b2_lw, ws.length, 2, 0, is_deep ? 2300 : 860, b2_sp, b2_ep, b2_ri);
    }
    if (b32_sp < p0_b32_lw || b32_ri > 0) {
        const int b32_rem_hits = (max_eff == BOBCAT_EFFORT_FAST) ? 520 : (is_deep ? 2700 : 1080);
        ws.template box_pass<3>(p0_b32_lw, ws.length, 2, 1, b32_rem_hits, b32_sp, b32_ep, b32_ri);
    }

    // Pass 0C/0D (exact seamless continuation on true `init_mrb` Basis 0, matching full v1.0.0 hit budgets!)
    bool bal_opened = false;
    auto probe_bal_top = [&](int scan_lim, int step_calls) noexcept BOBCAT_FEC_SCALAR_FN -> bool {
        if (!is_live_prog || pre_bal_cap <= judge.checks_used || judge.total_cap < 16 || !has_untested_top(scan_lim)) {
            return false;
        }
        if (bal_opened || judge.open(BOBCAT_EFFORT_BALANCED, pre_bal_cap)) {
            bal_opened = true;
            drain_ebch_unique_limit(
                ws, judge, tested_u, n_tested, tested_bloom,
                mn(pre_bal_cap, judge.checks_used + step_calls), 1000000000);
        }
        return judge.accepted || (!judge.remaining() && judge.checks_used >= judge.total_cap);
    };

    if (max_eff >= BOBCAT_EFFORT_BALANCED && probe_bal_top(is_deep ? 4 : 8, is_deep ? 2 : 3)) return;

    if (max_eff == BOBCAT_EFFORT_FAST) {
        ws.template box_pass<3>(19, mn(ws.length, 35), 3, 3, 240, 2);
    } else if (!is_deep) {
        ws.template box_pass<3>(23, mn(ws.length, 42), 3, 3, 620, 2);
    } else {
        ws.template box_pass<3>(26, mn(ws.length, 48), 3, 3, 2800, 2);
        if (probe_bal_top(4, 2)) return;
        ws.template box_pass<4>(18, mn(ws.length, 38), 3, 2, 2200, 3);
    }

    if (max_eff == BOBCAT_EFFORT_FAST) {
        if (is_live_prog && pre_fast_cap > judge.checks_used && judge.total_cap >= 16 && has_untested_top(8)) {
            if (judge.open(BOBCAT_EFFORT_FAST, pre_fast_cap)) {
                drain_ebch_unique_limit(ws, judge, tested_u, n_tested, tested_bloom,
                                        mn(pre_fast_cap, judge.checks_used + 4), 1000000000);
                if (judge.accepted || (!judge.remaining() && judge.checks_used >= judge.total_cap)) return;
            }
        }
        run_perturbed_pass(1, false, 44, 500, false, 0, 0, 0);
        if (is_live_prog) {
            if (!judge.accepted && pre_fast_cap > judge.checks_used &&
                judge.open(BOBCAT_EFFORT_FAST, pre_fast_cap)) {
                drain_unique();
            }
        } else if (judge.open(max_eff, judge.total_cap)) {
            drain_unique();
        }
        return;
    }

    // Probe newly found Basis-0 Order-5/6/7 candidates immediately before perturbed bases (`BALANCED` & `DEEP`)!
    if (probe_bal_top(is_deep ? 8 : 16, 4)) return;

    // `BALANCED` stage (`passes 1..2`, 3 bases `0..2`)
    for (int pass = 1; pass <= 2; ++pass) {
        if (is_deep) {
            run_perturbed_pass(pass, true, 68, 1000, true, 24, 56, 1000);
            if (pass == 1) {
                if (probe_bal_top(8, 3)) return;
            } else {
                const int scan_lim = (req.n <= 64) ? 16 : 8;
                const int call_lim = (req.n <= 64) ? 16 : 5;
                if (probe_bal_top(scan_lim, call_lim)) return;
            }
        } else {
            run_perturbed_pass(pass, pass == 1, (pass == 1) ? 48 : 44, (pass == 1) ? 660 : 500,
                               pass == 1, 21, 50, 520);
            if (probe_bal_top(16, 4)) return;
        }
    }

    if (!is_deep) {
        if (is_live_prog) {
            if (!judge.accepted && pre_bal_cap > judge.checks_used &&
                (bal_opened || judge.open(BOBCAT_EFFORT_BALANCED, pre_bal_cap))) {
                drain_unique();
            }
        } else if (judge.open(max_eff, judge.total_cap)) {
            drain_unique();
        }
        return;
    }

    // `DEEP` tail stage (`passes 3..9`, 10 total bases `0..9`; conserve verify slots for final global TopList64!)
    bool deep_opened = false;
    auto probe_deep_top1 = [&]() noexcept BOBCAT_FEC_SCALAR_FN -> bool {
        if (!is_live_prog || pre_deep_cap <= judge.checks_used || judge.total_cap < 16 || !has_untested_top(1)) {
            return false;
        }
        if (deep_opened || judge.open(BOBCAT_EFFORT_DEEP, pre_deep_cap)) {
            deep_opened = true;
            drain_ebch_unique_limit(ws, judge, tested_u, n_tested, tested_bloom,
                                    mn(pre_deep_cap, judge.checks_used + 1), 1000000000);
        }
        return judge.accepted || (!judge.remaining() && judge.checks_used >= judge.total_cap);
    };

    const int max_deep_pass = (req.n <= 64) ? 7 : 9;
    for (int pass = 3; pass <= max_deep_pass; ++pass) {
        run_perturbed_pass(pass, true, 68, 1000, (req.n > 64 && pass <= 4), 22, 52, 800);
        if (probe_deep_top1()) return;
    }

    if (is_live_prog) {
        if (!judge.accepted && pre_bal_cap > judge.checks_used &&
            (bal_opened || judge.open(BOBCAT_EFFORT_BALANCED, pre_bal_cap))) {
            bal_opened = true;
            drain_ebch_unique_limit(ws, judge, tested_u, n_tested, tested_bloom, pre_bal_cap, 1000000000);
            if (judge.accepted || (!judge.remaining() && judge.checks_used >= judge.total_cap)) return;
        }
        if (!judge.accepted && pre_deep_cap > judge.checks_used &&
            (deep_opened || judge.open(BOBCAT_EFFORT_DEEP, pre_deep_cap))) {
            drain_unique();
        }
        return;
    }

    if (judge.open(max_eff, judge.total_cap)) {
        drain_unique();
    }
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_short_ebch_block(
    const SingleBlockDecodeReq &req,
    const I8 *clean_rx,
    BlockJudge &judge) noexcept {
    if (req.greedy_only) {
        auto &code_only = create<wire::EbchShortCode>(req.scratch);
        wire::build_short_ebch_nk(req.n, req.k, code_only);
        uint64_t u_hard[2];
        if (ebch_impl::try_clean_hard_ebch(code_only, clean_rx, req.known_mask, req.known_bits, u_hard) &&
            judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) {
            judge.verify_candidate_short2(u_hard[0], u_hard[1]);
        }
        return;
    }

    auto &ws = create<ebch_impl::EbchShortWorkspaceL1>(req.scratch);
    wire::build_short_ebch_nk(req.n, req.k, ws.u_mem.setup.code);

    uint64_t tested_u[64][2];
    int n_tested = 0;
    uint64_t tested_bloom = 0ULL;
    bool uf_already_opened = false;
    int pre_uf_cap = 0, pre_fast_cap = 0, pre_bal_cap = 0, pre_deep_cap = 0;

    if (judge.live && !req.capture_alts) {
        compute_max_effort_stage_caps(
            req.effort, judge.total_cap, pre_uf_cap, pre_fast_cap, pre_bal_cap, pre_deep_cap);
        uint64_t u_hard[2];
        if (pre_uf_cap > 0 &&
            ebch_impl::try_clean_hard_ebch(ws.u_mem.setup.code, clean_rx, req.known_mask, req.known_bits, u_hard) &&
            judge.open(BOBCAT_EFFORT_ULTRA_FAST, pre_uf_cap)) {
            uf_already_opened = true;
            tested_u[0][0] = u_hard[0];
            tested_u[0][1] = u_hard[1];
            n_tested = 1;
            tested_bloom = ebch_tested_bloom_bit(u_hard[0], u_hard[1]);
            if (judge.verify_candidate_short2(u_hard[0], u_hard[1]) ||
                (!judge.remaining() && judge.checks_used >= judge.total_cap)) {
                return;
            }
        }
    } else if (!judge.live && !req.capture_alts && req.known_mask == nullptr) {
        uint64_t u_hard[2];
        if (ebch_impl::try_clean_hard_ebch(ws.u_mem.setup.code, clean_rx, nullptr, nullptr, u_hard) &&
            judge.open(req.effort, judge.total_cap)) {
            judge.verify_candidate_short2(u_hard[0], u_hard[1]);
            return;
        }
    }

    solve_short_ebch_search(req, clean_rx, judge, ws, tested_u, n_tested, tested_bloom, uf_already_opened,
                            pre_uf_cap, pre_fast_cap, pre_bal_cap, pre_deep_cap);
}
#endif // !defined(BOBCAT_SLIM_ZT)

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_spc_wagner_block(
    const SingleBlockDecodeReq &req,
    const I8 *clean_rx,
    BlockJudge &judge) noexcept {
    const int s = wire::formula::stride(req.n);
    U64 base_u[16];
    zero_bytes_novec(base_u, sizeof(base_u));
    unsigned par = 0u;

    // Collect up to 7 weakest free coordinates among `{0..k-1} U {k}` (`2^6 = 64` valid-parity subsets!)
    int weak_pos[7];
    int weak_mag[7];
    BOBCAT_FEC_NOVEC_LOOP
    for (int r = 0; r < 7; ++r) {
        weak_pos[r] = -1;
        weak_mag[r] = 100000;
#if defined(__GNUC__) || defined(__clang__)
        __asm__ volatile("" : : "r"(weak_pos), "r"(weak_mag) : "memory");
#endif
    }
    int n_weak = 0;

    auto consider_free = [&](int logical_j, int w_abs) noexcept {
        int pos = n_weak;
        if (n_weak < 7) ++n_weak;
        else if (w_abs >= weak_mag[6]) return;
        else pos = 6;
        while (pos > 0 && w_abs < weak_mag[pos - 1]) {
            weak_mag[pos] = weak_mag[pos - 1];
            weak_pos[pos] = weak_pos[pos - 1];
            --pos;
        }
        weak_mag[pos] = w_abs;
        weak_pos[pos] = logical_j;
    };

    for (int i = 0; i < req.k; ++i) {
        const bool is_pinned = (req.known_mask && req.known_bits) && test(req.known_mask, i);
        unsigned bi = 0u;
        if (is_pinned) {
            bi = unsigned(test(req.known_bits, i));
        } else {
            const int phys = static_cast<int>((int64_t(s) * int64_t(i)) % int64_t(req.n));
            const int v = static_cast<int>(clean_rx[phys]);
            bi = (v < 0) ? 1u : 0u;
            consider_free(i, mag(v));
        }
        if (bi) base_u[i >> 6] |= (U64(1) << (i & 63));
        par ^= bi;
    }
    {
        const int pphys = static_cast<int>((int64_t(s) * int64_t(req.k)) % int64_t(req.n));
        const int vp = static_cast<int>(clean_rx[pphys]);
        const unsigned bp = (vp < 0) ? 1u : 0u;
        par ^= bp;
        consider_free(req.k, mag(vp));
    }

    if (n_weak == 0) {
        // All k info bits pinned; parity bit k is forced, so base_u is unique!
        const bobcat_effort_t eff = (judge.live || req.greedy_only) ? BOBCAT_EFFORT_ULTRA_FAST : req.effort;
        if (judge.open(eff, judge.total_cap)) {
            judge.verify_candidate(base_u, nullptr);
        }
        return;
    }

    if (req.greedy_only) {
        if ((par & 1u) == 0u && weak_mag[0] > 0 && judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) {
            judge.verify_candidate(base_u, nullptr);
        }
        return;
    }

    uint32_t valid_masks[64];
    int32_t  valid_costs[64];
    int n_valid = 0;
    const unsigned total_masks = 1u << static_cast<unsigned>(n_weak);
    for (unsigned m = 0u; m < total_masks; ++m) {
        unsigned p_cnt = 0u;
        int32_t  c_sum = 0;
        for (int r = 0; r < n_weak; ++r) {
            if ((m >> static_cast<unsigned>(r)) & 1u) {
                p_cnt ^= 1u;
                c_sum += weak_mag[r];
            }
        }
        if (p_cnt != (par & 1u)) continue;
        int pos = n_valid++;
        while (pos > 0 && c_sum < valid_costs[pos - 1]) {
            valid_costs[pos] = valid_costs[pos - 1];
            valid_masks[pos] = valid_masks[pos - 1];
            --pos;
        }
        valid_costs[pos] = c_sum;
        valid_masks[pos] = m;
    }

    int idx_cur = 0;
    auto submit_up_to = [&]() noexcept {
        while (idx_cur < n_valid && judge.remaining()) {
            const uint32_t m = valid_masks[idx_cur++];
            U64 uc[16];
            copy_u64_16_novec(uc, base_u);
            for (int r = 0; r < n_weak; ++r) {
                if (((m >> static_cast<unsigned>(r)) & 1u) && weak_pos[r] < req.k) {
                    flip(uc, weak_pos[r]);
                }
            }
            if (judge.verify_candidate(uc, nullptr)) return;
        }
    };

    if (judge.live && !req.capture_alts) {
        int uf_cap = 0, fast_cap = 0, bal_cap = 0, deep_cap = 0;
        compute_max_effort_stage_caps(req.effort, judge.total_cap, uf_cap, fast_cap, bal_cap, deep_cap);
        if (uf_cap > 0 && judge.open(BOBCAT_EFFORT_ULTRA_FAST, uf_cap)) submit_up_to();
        if (!judge.accepted && fast_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_FAST, fast_cap)) submit_up_to();
        if (!judge.accepted && bal_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_BALANCED, bal_cap)) submit_up_to();
        if (!judge.accepted && deep_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_DEEP, deep_cap)) submit_up_to();
        return;
    }
    if (judge.open(req.effort, judge.total_cap)) submit_up_to();
}

#if !defined(BOBCAT_SLIM_ZT)
BOBCAT_FEC_SCALAR_FN static bool try_clean_strict_greedy_shortcut(
    const wire::Format &c,
    const SingleBlockDecodeReq &req,
    const I8 *rx_use,
    const U64 *mask_use,
    const U64 *bits_use,
    BlockJudge &judge,
    bobcat_effort_t stage_eff,
    int stage_cap) noexcept;

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_trellis_highk_block(
    const wire::Format &c,
    const SingleBlockDecodeReq &req,
    const I8 *rx_use,
    const U64 *mask_use,
    const U64 *bits_use,
    BlockJudge &judge,
    int pre_sum_mag = -1) noexcept {
    int sum_mag_hint = pre_sum_mag;
    if (sum_mag_hint < 0) {
        sum_mag_hint = 0;
        BOBCAT_FEC_NOVEC_LOOP
        for (int i = 0; i < c.n; ++i) {
            sum_mag_hint += mag(static_cast<int>(rx_use[i]));
        }
    }

    const bool sub24 = req.scratch_bytes < 32768u;
    if (sub24) {
        const bobcat_effort_t eff = req.effort;
        if (!req.capture_alts && sum_mag_hint >= 42 * c.n &&
            try_clean_strict_greedy_shortcut(c, req, rx_use, mask_use, bits_use, judge, eff, judge.total_cap)) {
            return;
        }
        const auto &lim = (eff == BOBCAT_EFFORT_ULTRA_FAST)
                              ? kHr24UltraFast
                              : ((eff == BOBCAT_EFFORT_FAST) ? kHr24Fast : kHr24Deep);
        if (judge.open(eff, judge.total_cap)) {
            create<zt_impl::multirate::HighRate24K>(req.scratch).decode(
                c, rx_use, mask_use, bits_use, lim, judge);
        }
        return;
    }

    if (judge.live && !req.capture_alts) {
        int uf_cap = 0, fast_cap = 0, bal_cap = 0, deep_cap = 0;
        compute_max_effort_stage_caps(req.effort, judge.total_cap, uf_cap, fast_cap, bal_cap, deep_cap);
        if (sum_mag_hint >= 42 * c.n) {
            const bobcat_effort_t sc_eff = (uf_cap > 0)
                                               ? BOBCAT_EFFORT_ULTRA_FAST
                                               : ((fast_cap > 0)
                                                      ? BOBCAT_EFFORT_FAST
                                                      : ((bal_cap > 0) ? BOBCAT_EFFORT_BALANCED : BOBCAT_EFFORT_DEEP));
            const int sc_cap = (uf_cap > 0)
                                   ? uf_cap
                                   : ((fast_cap > 0) ? fast_cap : ((bal_cap > 0) ? bal_cap : deep_cap));
            if (sc_cap > 0 &&
                try_clean_strict_greedy_shortcut(c, req, rx_use, mask_use, bits_use, judge, sc_eff, sc_cap)) {
                return;
            }
        }
        if (uf_cap > 0 && judge.open(BOBCAT_EFFORT_ULTRA_FAST, uf_cap)) {
            create<zt_impl::multirate::HighRate256>(req.scratch).decode(
                c, rx_use, mask_use, bits_use, kHrUltraFast, judge);
        }
        if (!judge.accepted && fast_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_FAST, fast_cap)) {
            create<zt_impl::multirate::HighRate256>(req.scratch).decode(
                c, rx_use, mask_use, bits_use, kHrFast, judge);
        }
        if (!judge.accepted && bal_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_BALANCED, bal_cap)) {
            create<zt_impl::multirate::HighRate256>(req.scratch).decode(
                c, rx_use, mask_use, bits_use, kHrMid, judge);
        }
        if (!judge.accepted && deep_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_DEEP, deep_cap)) {
            create<zt_impl::multirate::HighRate256>(req.scratch).decode(
                c, rx_use, mask_use, bits_use, kHrDeep, judge);
        }
        return;
    }

    const bobcat_effort_t eff = req.effort;
    if (!req.capture_alts && sum_mag_hint >= 42 * c.n &&
        try_clean_strict_greedy_shortcut(c, req, rx_use, mask_use, bits_use, judge, eff, judge.total_cap)) {
        return;
    }
    const auto &lim = (eff == BOBCAT_EFFORT_ULTRA_FAST)
                          ? kHrUltraFast
                          : ((eff == BOBCAT_EFFORT_FAST)
                                 ? kHrFast
                                 : ((eff == BOBCAT_EFFORT_BALANCED) ? kHrMid : kHrDeep));
    if (judge.open(eff, judge.total_cap)) {
        create<zt_impl::multirate::HighRate256>(req.scratch).decode(
            c, rx_use, mask_use, bits_use, lim, judge);
    }
}
#endif // !defined(BOBCAT_SLIM_ZT)

struct FastU8JudgeAdapter {
    BlockJudge &judge;
    bool        live_verifier;
    int         stage_cap;
    int         calls_used;
    bool        accepted;

    explicit FastU8JudgeAdapter(BlockJudge &j) noexcept
        : judge(j),
          live_verifier(j.live || j.req.capture_alts),
          stage_cap(j.budget),
          calls_used(j.checks_used),
          accepted(j.accepted) {}

    int remaining_calls() const noexcept {
        return judge.accepted ? 0 : (judge.budget - judge.checks_used);
    }

    bool stop_stage() noexcept {
        calls_used = judge.checks_used;
        accepted = judge.accepted;
        return !judge.remaining();
    }

    bool submit_candidate(const U64 *u, int /*k_bits*/) noexcept {
        const bool ok = judge.verify_candidate(u, nullptr);
        calls_used = judge.checks_used;
        accepted = judge.accepted;
        return ok;
    }
};

#include "fec_treetrellis.inl"

struct FastU8BuildJudgeAdapter {
    BlockJudge &judge;
    int         uf_cap;
    int         fast_cap;
    int         bal_cap;
    int         deep_cap;
    bool        live_verifier;
    int         stage_cap;
    int         calls_used;
    bool        accepted;

    FastU8BuildJudgeAdapter(BlockJudge &j, int uc, int fc, int bc, int dc) noexcept
        : judge(j),
          uf_cap(uc),
          fast_cap(fc),
          bal_cap(bc),
          deep_cap(dc),
          live_verifier(j.live || j.req.capture_alts),
          stage_cap(j.total_cap),
          calls_used(j.checks_used),
          accepted(j.accepted) {
        advance_open();
    }

    int remaining_calls() const noexcept {
        return judge.accepted ? 0 : (judge.total_cap - judge.checks_used);
    }

    void advance_open() noexcept {
        if (judge.accepted) return;
        if (uf_cap > judge.checks_used) {
            (void)judge.open(BOBCAT_EFFORT_ULTRA_FAST, uf_cap);
        } else if (fast_cap > judge.checks_used) {
            (void)judge.open(BOBCAT_EFFORT_FAST, fast_cap);
        } else if (bal_cap > judge.checks_used) {
            (void)judge.open(BOBCAT_EFFORT_BALANCED, bal_cap);
        } else if (deep_cap > judge.checks_used) {
            (void)judge.open(BOBCAT_EFFORT_DEEP, deep_cap);
        }
    }

    bool stop_stage() noexcept {
        advance_open();
        calls_used = judge.checks_used;
        accepted = judge.accepted;
        return judge.accepted || (judge.checks_used >= judge.total_cap);
    }

    bool submit_candidate(const U64 *u, int /*k_bits*/) noexcept {
        advance_open();
        const bool ok = judge.verify_candidate(u, nullptr);
        advance_open();
        calls_used = judge.checks_used;
        accepted = judge.accepted;
        return ok;
    }
};

struct alignas(64) CleanGreedyOnlyScratch {
    fast_u8::PlaceOnWire at[wire::kMaxHighT + 16];
    U64                  u_cand[16];
};
static_assert(sizeof(CleanGreedyOnlyScratch) <= kFecScratchGreedyBytes,
              "CleanGreedyOnlyScratch must fit inside 8,192 B BOBCAT_FLAG_GREEDY_ONLY scratch");

struct alignas(64) CleanGreedyFanoScratch {
    fast_u8::PlaceOnWire at[wire::kMaxBlockN + 16];
    fast_u8::FanoScratch fs;
};
static_assert(sizeof(CleanGreedyFanoScratch) <= 23808u,
              "CleanGreedyFanoScratch must fit inside 23,808 B S>=2 L1 solver slice");

struct NullSeenFastU8 {
    bool contains(const U64 *, int) const noexcept { return false; }
    void insert(const U64 *, int) noexcept {}
};

BOBCAT_FEC_SCALAR_FN static bool try_clean_greedy_zt_strict(
    const wire::Format &c,
    const fast_u8::PlaceOnWire *at,
    const I8 *rx,
    const U64 *known_mask,
    const U64 *known_bits,
    U64 *u_cand) noexcept {
    const int len         = c.length();
    const int rows        = c.rows();
    const int nw          = (c.k + 63) >> 6;
    const unsigned s_mask = (1u << c.v) - 1u;
    const unsigned poly   = c.polynomial();
    const unsigned r_mask = (c.r > 0) ? ((1u << c.r) - 1u) : 0u;
    const bool is_m2      = (c.m == 2);
    const unsigned g0     = c.g.g[0];
    const unsigned g1     = c.g.g[1];

    zero_bytes_novec(u_cand, static_cast<size_t>(nw) * sizeof(U64));
    unsigned st  = 0u;
    unsigned crc = 0u;

    for (int t = 0; t < len; ++t) {
        const fast_u8::PlaceOnWire a = at[t];
        int j = static_cast<int>(a.wire0);
        const unsigned w0 = st << 1u;
        int c0 = 0;
        int tot = 0;
        if (is_m2) {
            if (!(a.omitted & 1u)) {
                const int ll = static_cast<int>(rx[j]);
                if (ll == 0) return false;
                const int w  = mag(ll);
                tot += w;
                if ((ll < 0) != (fast_u8::kParity12U8.p[w0 & g0] != 0u)) c0 += w;
                j += c.stride_s;
                if (j >= c.n) j -= c.n;
            }
            if (!(a.omitted & 2u)) {
                const int ll = static_cast<int>(rx[j]);
                if (ll == 0) return false;
                const int w  = mag(ll);
                tot += w;
                if ((ll < 0) != (fast_u8::kParity12U8.p[w0 & g1] != 0u)) c0 += w;
            }
        } else {
            for (int b = 0; b < c.m; ++b) {
                if (a.omitted & (1u << b)) continue;
                const int ll = static_cast<int>(rx[j]);
                if (ll == 0) return false;
                const int w  = mag(ll);
                tot += w;
                if ((ll < 0) != (fast_u8::kParity12U8.p[w0 & c.g.g[b]] != 0u)) c0 += w;
                j += c.stride_s;
                if (j >= c.n) j -= c.n;
            }
        }
        const int c1 = tot - c0;
        unsigned b = static_cast<unsigned>(c1 < c0);
        if (t < c.k) {
            const bool pinned = (known_mask != nullptr && known_bits != nullptr) && test(known_mask, t);
            if (pinned) {
                b = static_cast<unsigned>(test(known_bits, t));
                if ((b ? c1 : c0) != 0) return false;
            } else if (c0 == c1 || (b ? c1 : c0) != 0) {
                return false;
            }
            if (b) u_cand[t >> 6] |= (U64(1) << (t & 63));
            if (c.r > 0) {
                const unsigned top = ((crc >> (c.r - 1)) ^ b) & 1u;
                crc = ((crc << 1u) ^ (poly * top)) & r_mask;
            }
        } else {
            const unsigned forced = (t < rows) ? ((crc >> (rows - 1 - t)) & 1u) : 0u;
            if ((forced ? c1 : c0) != 0) return false;
            b = forced;
        }
        st = ((st << 1u) | b) & s_mask;
    }
    return (st == 0u);
}

BOBCAT_FEC_SCALAR_FN static bool try_clean_strict_greedy_shortcut(
    const wire::Format &c,
    const SingleBlockDecodeReq &req,
    const I8 *rx_use,
    const U64 *mask_use,
    const U64 *bits_use,
    BlockJudge &judge,
    bobcat_effort_t stage_eff,
    int stage_cap) noexcept {
    if (req.scratch_bytes < sizeof(CleanGreedyOnlyScratch)) return false;
    auto &gws = create<CleanGreedyOnlyScratch>(req.scratch);
    int cur_pos = 0;
    int cur_w   = 0;
    c.puncture_masks([&](int i, int first, unsigned omit) noexcept {
        while (cur_pos < first) {
            cur_w += c.stride_s;
            if (cur_w >= c.n) cur_w -= c.n;
            ++cur_pos;
        }
        gws.at[i].wire0   = static_cast<fast_u8::U16>(cur_w);
        gws.at[i].omitted = static_cast<fast_u8::U8>(omit);
        gws.at[i].col     = 0u;
    });
    if (!try_clean_greedy_zt_strict(c, gws.at, rx_use, mask_use, bits_use, gws.u_cand)) {
        return false;
    }
    if (!judge.open(stage_eff, stage_cap)) return true;
    return judge.verify_candidate(gws.u_cand, nullptr) ||
           (!judge.remaining() && judge.checks_used >= judge.total_cap);
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_zt_greedy_only(
    const wire::Format &c,
    const SingleBlockDecodeReq &req,
    const I8 *rx_use,
    const U64 *mask_use,
    const U64 *bits_use,
    BlockJudge &judge,
    int pre_sum_mag = -1) noexcept {
    if (req.scratch_bytes < sizeof(CleanGreedyOnlyScratch)) return;
    int sum_mag = pre_sum_mag;
    if (sum_mag < 0) {
        sum_mag = 0;
        BOBCAT_FEC_NOVEC_LOOP
        for (int i = 0; i < c.n; ++i) sum_mag += mag(static_cast<int>(rx_use[i]));
    }
    if (sum_mag < c.n) return;

    auto &gonly = create<CleanGreedyOnlyScratch>(req.scratch);
    int cur_pos = 0;
    int cur_w   = 0;
    c.puncture_masks([&](int i, int first, unsigned omit) noexcept {
        while (cur_pos < first) {
            cur_w += c.stride_s;
            if (cur_w >= c.n) cur_w -= c.n;
            ++cur_pos;
        }
        gonly.at[i].wire0   = static_cast<fast_u8::U16>(cur_w);
        gonly.at[i].omitted = static_cast<fast_u8::U8>(omit);
        gonly.at[i].col     = 0u;
    });

    if (try_clean_greedy_zt_strict(c, gonly.at, rx_use, mask_use, bits_use, gonly.u_cand)) {
        if (!judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) return;
        if (judge.verify_candidate(gonly.u_cand, nullptr)) return;
    }
    if (!req.allow_greedy_fano || req.max_verify_calls < 2u ||
        req.scratch_bytes < sizeof(CleanGreedyFanoScratch)) {
        return;
    }
    if (!judge.accepted &&
        c.k <= fast_u8::kMaxK && c.length() <= fast_u8::kMaxT && sum_mag >= 72 * c.n) {
        if (!judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) return;
        if (!judge.remaining()) return;
        auto &gws = create<CleanGreedyFanoScratch>(req.scratch);
        cur_pos = 0;
        cur_w   = 0;
        c.puncture_masks([&](int i, int first, unsigned omit) noexcept {
            while (cur_pos < first) {
                cur_w += c.stride_s;
                if (cur_w >= c.n) cur_w -= c.n;
                ++cur_pos;
            }
            gws.at[i].wire0   = static_cast<fast_u8::U16>(cur_w);
            gws.at[i].omitted = static_cast<fast_u8::U8>(omit);
            gws.at[i].col     = 0u;
        });
        NullSeenFastU8 seen_none{};
        FastU8JudgeAdapter g_fano(judge);
        const auto pol = fast_u8::policy_for_c2_ultra_nk(c.n, c.k);
        (void)fast_u8::try_fano_1963_fast(
            c, gws.at, rx_use, mask_use, bits_use, pol.scale, gws.fs, seen_none, g_fano);
    }
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_trellis_core_block(
    const wire::Format &c,
    const SingleBlockDecodeReq &req,
    const I8 *rx_use,
    const U64 *mask_use,
    const U64 *bits_use,
    BlockJudge &judge,
    int pre_sum_mag = -1,
    int pre_zero_cnt = -1) noexcept {
    using TinyGeneric = zt_impl::multirate::Small;
    using FastL1 = fast_u8::C2L1WorkspaceT<wire::Format>;
#if !defined(BOBCAT_SLIM_ZT)
    using Generic = zt_impl::multirate::Large;
    using FastL2 = fast_u8::C1WorkspaceT<wire::Format>;

    // 1. Sub-block 24K L1 mode (`S >= 2` with `BOBCAT_FLAG_LOW_RAM_32K`)
    if (req.scratch_bytes < 32768u) {
        const bobcat_effort_t eff = req.effort;
        const auto &lim = (eff == BOBCAT_EFFORT_ULTRA_FAST)
                              ? kGeneralSub24UltraFast
                              : ((eff == BOBCAT_EFFORT_FAST) ? kGeneralSub24Fast : kGeneralSub24Deep);
        if (judge.open(eff, judge.total_cap)) {
            create<zt_impl::multirate::Small24K>(req.scratch).decode(
                c, rx_use, mask_use, bits_use, lim, judge);
        }
        return;
    }
#endif

    const bool is_p7 = (c.n == 512 && c.k == 256 && c.stride_s == wire::formula::stride(512));
#if !defined(BOBCAT_SLIM_ZT)
    const zt_impl::Format p7_prof{is_p7 ? mask_use : nullptr, bits_use};
#endif

    int sum_mag_hint = pre_sum_mag;
    int zero_count_hint = pre_zero_cnt;
    if (sum_mag_hint < 0 || zero_count_hint < 0) {
        sum_mag_hint = 0;
        zero_count_hint = 0;
        BOBCAT_FEC_NOVEC_LOOP
        for (int i = 0; i < c.n; ++i) {
            sum_mag_hint += mag(static_cast<int>(rx_use[i]));
            zero_count_hint += static_cast<int>(rx_use[i] == 0);
        }
    }

    // Frame-local immutable high-rate policy refinement for N = 256 (R >= 1/2, non-erasure):
    int mode_256 = 0;
#if defined(BOBCAT_SLIM_ZT)
    const bool use_l1_32k = true;
#else
    const bool use_l1_32k = req.low_ram_32k;
#endif
    if (c.n == 256 && 2 * c.k >= c.n && 8 * zero_count_hint < c.n &&
        !(req.effort == BOBCAT_EFFORT_DEEP && !use_l1_32k) &&
        !(req.effort == BOBCAT_EFFORT_BALANCED && 10 * c.k < 7 * c.n)) {
        mode_256 = (req.effort != BOBCAT_EFFORT_ULTRA_FAST && 2 * c.k > c.n) ? 2 : 1;
    }
    auto tune_256_highrate = [&](auto p) noexcept {
        if (mode_256 == 0) return p;
        p.max_nodes = (p.max_nodes * 3) / 2;
        if (req.effort == BOBCAT_EFFORT_ULTRA_FAST) {
            if constexpr (requires { p.adaptive_cut; }) {
                p.adaptive_cut = 0;
            }
        } else if (mode_256 == 2) {
            p.radius = (p.radius * 4 + p.scale / 2) / p.scale;
            p.scale  = 4;
            p.band   = 4;
        }
        return p;
    };
#if !defined(BOBCAT_SLIM_ZT)
    const auto &mid_lim = (c.n == 1024 && c.k == 512)
                              ? kGeneralMid1024Half
                              : ((c.n <= 128)
                                     ? ((2 * c.k < c.n && 3 * c.k >= c.n)
                                            ? kGeneralMid128Low
                                            : ((2 * c.k > c.n) ? kGeneralMid128High : kGeneralMid))
                                     : kGeneralMid256Tbl[mode_256]);
    const auto &deep_lim = (c.n <= 128)
                               ? ((2 * c.k < c.n && 3 * c.k >= c.n)
                                      ? kGeneralDeep128Low
                                      : ((2 * c.k > c.n) ? kGeneralDeep128High
                                                         : kGeneralDeep256Tbl[mode_256]))
                               : kGeneralDeep256Tbl[mode_256];
#endif

    // 1b. Specialized frozen-wire (1024, 512) 6-ISA bit-exact fast engine (`<= 32 KiB` L1 / `<= 512 KiB` L2):
    if (c.n == 1024 && c.k == 512 && mask_use == nullptr && !req.capture_alts &&
        c.stride_s == fast_u8::kFmt1024.stride_s) {
        if (use_l1_32k) {
            if (req.effort == BOBCAT_EFFORT_DEEP || req.effort == BOBCAT_EFFORT_BALANCED) {
                const fast_u8::C2L1Policy l1_pol =
                    (req.effort == BOBCAT_EFFORT_DEEP)
                        ? fast_u8::C2L1Policy{95, 1023, 12000, 5, 7}
                        : fast_u8::C2L1Policy{88, 1023,  3800, 6, 7};
                if (judge.live) {
                    int uf_cap = 0, fast_cap = 0, bal_cap = 0, deep_cap = 0;
                    compute_max_effort_stage_caps(req.effort, judge.total_cap, uf_cap, fast_cap, bal_cap, deep_cap);
                    const int fl1_deep_cap = (req.effort == BOBCAT_EFFORT_DEEP && deep_cap > 28)
                                                 ? mx(bal_cap, 28)
                                                 : deep_cap;
                    FastU8BuildJudgeAdapter g_l1(judge, uf_cap, fast_cap, bal_cap, fl1_deep_cap);
                    U64 prior_msg[8];
                    bool has_prior = false;
                    if (sum_mag_hint < 42 * 1024 && g_l1.remaining_calls() > 0) {
                        auto &q32 = create<fast_u8::Quick32_1024>(req.scratch);
                        const int before_c = judge.checks_used;
                        if (q32.try_path(rx_use, 7, g_l1)) return;
                        if (judge.checks_used > before_c) {
                            copy_u64_n_novec(prior_msg, q32.msg, 8);
                            has_prior = true;
                        }
                        if (g_l1.stop_stage()) return;
                    }
                    {
                        auto &fl1 = create<fast_u8::FixedL1_1024>(req.scratch);
                        fl1.seen.reset();
                        if (has_prior) fl1.seen.insert(prior_msg);
                        fl1.decode_fixed_l1(rx_use, l1_pol, g_l1, sum_mag_hint, false);
                    }
                    if (!judge.accepted && req.effort == BOBCAT_EFFORT_DEEP &&
                        deep_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_DEEP, deep_cap)) {
                        create<zt_impl::multirate::Scheduled64>(req.scratch).decode(
                            c, rx_use, nullptr, nullptr, kGeneralTinyDeep256Tbl[0], judge);
                    }
                    return;
                }
                if (!judge.open(req.effort, judge.total_cap)) return;
                FastU8JudgeAdapter g_l1(judge);
                create<fast_u8::FixedL1_1024>(req.scratch).decode_fixed_l1(rx_use, l1_pol, g_l1, sum_mag_hint, true);
                return;
            }
        }
#if !defined(BOBCAT_SLIM_ZT)
        else {
            const int eff_idx = static_cast<int>(req.effort);
            if (judge.live) {
                int uf_cap = 0, fast_cap = 0, bal_cap = 0, deep_cap = 0;
                compute_max_effort_stage_caps(req.effort, judge.total_cap, uf_cap, fast_cap, bal_cap, deep_cap);
                if (eff_idx == 0) {
                    FastU8BuildJudgeAdapter g_l2(judge, uf_cap, fast_cap, bal_cap, deep_cap);
                    create<fast_u8::Fixed1024DialWorkspace>(req.scratch).decode_dial_1024(
                        rx_use, fast_u8::kDial1024Policies[0], g_l2, sum_mag_hint);
                    return;
                }
                FastU8BuildJudgeAdapter g_l2(judge, uf_cap, fast_cap, bal_cap, deep_cap);
                const auto pol = fast_u8::kFixed1024Policies[(eff_idx >= 0 && eff_idx < 4) ? eff_idx : 3];
                create<fast_u8::Fixed1024Workspace<8703>>(req.scratch).decode_fixed_1024(
                    rx_use, pol, g_l2, sum_mag_hint, true);
                if (eff_idx == 3 && !judge.accepted && g_l2.remaining_calls() > 0) {
                    create<fast_u8::Fixed1024DialWorkspace>(req.scratch).decode_dial_1024(
                        rx_use, fast_u8::kDial1024Policies[1], g_l2, sum_mag_hint);
                }
                return;
            }
            if (!judge.open(req.effort, judge.total_cap)) return;
            FastU8JudgeAdapter g_l2(judge);
            if (eff_idx == 0) {
                create<fast_u8::Fixed1024DialWorkspace>(req.scratch).decode_dial_1024(
                    rx_use, fast_u8::kDial1024Policies[0], g_l2, sum_mag_hint);
            } else {
                const auto pol = fast_u8::kFixed1024Policies[(eff_idx >= 0 && eff_idx < 4) ? eff_idx : 3];
                create<fast_u8::Fixed1024Workspace<8703>>(req.scratch).decode_fixed_1024(
                    rx_use, pol, g_l2, sum_mag_hint, true);
            }
            return;
        }
#endif
    }

    // 2. Single-block 32K L1 mode (`S == 1` with `BOBCAT_FLAG_LOW_RAM_32K` or `BOBCAT_SLIM_ZT`)
    if (use_l1_32k) {
        auto run_l1_mid_deep = [&](bobcat_effort_t st_eff, int cap) noexcept {
            if (!judge.open(st_eff, cap)) return;
#if !defined(BOBCAT_SLIM_ZT)
            if (is_p7) {
                const auto &lim = (st_eff == BOBCAT_EFFORT_BALANCED) ? kP7TinyMid : zt_impl::tiny_limits;
                create<zt_impl::Compact>(req.scratch).decode(p7_prof, rx_use, lim, judge, nullptr);
                return;
            }
#else
            (void)is_p7;
#endif
            const auto &lim = (st_eff == BOBCAT_EFFORT_BALANCED)
                                  ? kGeneralTinyMid256Tbl[mode_256]
                                  : kGeneralTinyDeep256Tbl[mode_256];
            if (judge.budget - judge.checks_used > 32) {
                create<zt_impl::multirate::Scheduled64>(req.scratch).decode(
                    c, rx_use, mask_use, bits_use, lim, judge);
            } else {
                create<TinyGeneric>(req.scratch).decode(
                    c, rx_use, mask_use, bits_use, lim, judge);
            }
        };

        if (judge.live && !req.capture_alts) {
            int uf_cap = 0, fast_cap = 0, bal_cap = 0, deep_cap = 0;
            compute_max_effort_stage_caps(req.effort, judge.total_cap, uf_cap, fast_cap, bal_cap, deep_cap);
            if (uf_cap == 0 && fast_cap == 0 && sum_mag_hint >= 42 * c.n) {
                const bobcat_effort_t sc_eff = (bal_cap > 0) ? BOBCAT_EFFORT_BALANCED : BOBCAT_EFFORT_DEEP;
                const int sc_cap = (bal_cap > 0) ? bal_cap : deep_cap;
                if (sc_cap > 0 &&
                    try_clean_strict_greedy_shortcut(c, req, rx_use, mask_use, bits_use, judge, sc_eff, sc_cap)) {
                    return;
                }
            }
            {
                bool l1_inited = false;
                if (uf_cap > 0 && judge.open(BOBCAT_EFFORT_ULTRA_FAST, uf_cap)) {
                    FastU8JudgeAdapter g_uf(judge);
                    const auto pol = tune_256_highrate(fast_u8::policy_for_c2_ultra_nk(c.n, c.k));
                    U64 first[16];
                    static constexpr int kQuick32MinK = (BOBCAT_FEC_TU_ISA == 4) ? 384 : 192;
                    const bool probe = (c.k >= kQuick32MinK) && (c.v == 11) && (c.m == 2) && (uf_cap <= 8) &&
                                       (mask_use == nullptr) && (pol.scale == 8) && (sum_mag_hint < 42 * c.n);
                    const bool checked = probe && tree_trellis::first_path(c, rx_use, req.scratch, first);
                    if (checked && g_uf.submit_candidate(first, c.k)) return;

                    auto &ws_l1 = create<FastL1>(req.scratch);
                    ws_l1.seen.reset();
                    if (checked) ws_l1.seen.insert(first, judge.words);
                    if (!g_uf.stop_stage()) {
                        ws_l1.decode_c2(c, rx_use, mask_use, bits_use, pol, g_uf, sum_mag_hint, false);
                    }
                    l1_inited = true;
                }
                if (!judge.accepted && fast_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_FAST, fast_cap)) {
                    FastU8JudgeAdapter g_fast(judge);
                    auto &ws_l1 = create<FastL1>(req.scratch);
                    ws_l1.decode_c2(c, rx_use, mask_use, bits_use,
                                    tune_256_highrate(fast_u8::policy_for_c2_nk(c.n, c.k)),
                                    g_fast, sum_mag_hint, !l1_inited);
                }
            }
            if (!judge.accepted && bal_cap > judge.checks_used) run_l1_mid_deep(BOBCAT_EFFORT_BALANCED, bal_cap);
            if (!judge.accepted && deep_cap > judge.checks_used) run_l1_mid_deep(BOBCAT_EFFORT_DEEP, deep_cap);
            return;
        }
        const bobcat_effort_t eff = req.effort;
        if (eff == BOBCAT_EFFORT_ULTRA_FAST || eff == BOBCAT_EFFORT_FAST) {
            if (!judge.open(eff, judge.total_cap)) return;
            FastU8JudgeAdapter g_l1(judge);
            const auto pol = (eff == BOBCAT_EFFORT_ULTRA_FAST)
                                 ? tune_256_highrate(fast_u8::policy_for_c2_ultra_nk(c.n, c.k))
                                 : tune_256_highrate(fast_u8::policy_for_c2_nk(c.n, c.k));
            create<FastL1>(req.scratch).decode_c2(c, rx_use, mask_use, bits_use, pol, g_l1, sum_mag_hint, true);
            return;
        }
        if (!req.capture_alts && sum_mag_hint >= 42 * c.n &&
            try_clean_strict_greedy_shortcut(c, req, rx_use, mask_use, bits_use, judge, eff, judge.total_cap)) {
            return;
        }
        run_l1_mid_deep(eff, judge.total_cap);
        return;
    }

#if !defined(BOBCAT_SLIM_ZT)
    auto target_fast_l2_policy = [&](bobcat_effort_t eff_sel) noexcept {
        if (eff_sel == BOBCAT_EFFORT_ULTRA_FAST) return fast_u8::policy_ultra_fast_nk(c.n, c.k);
        if (eff_sel == BOBCAT_EFFORT_FAST)       return fast_u8::policy_fast_nk(c.n, c.k);
        if (eff_sel == BOBCAT_EFFORT_BALANCED)   return fast_u8::policy_balanced_nk(c.n, c.k);
        return fast_u8::policy_deep_nk(c.n, c.k);
    };

    // 3. Full 512 KiB L2 progressive `max_effort` mode (`verify_cb != NULL`):
    if (judge.live && !req.capture_alts) {
        int uf_cap = 0, fast_cap = 0, bal_cap = 0, deep_cap = 0;
        compute_max_effort_stage_caps(req.effort, judge.total_cap, uf_cap, fast_cap, bal_cap, deep_cap);

        // Stage 1: L1D-resident `UltraFast` (`uf_cap <= 4`) solves 85-95% of waterfall frames
        // and 100% of clean frames at `UltraFast` median latency, populating `ws_l2.seen` so
        // Stage 2 (`0` Balanced->Deep rebuild!) never re-tests an already-checked candidate.
        const bool use_fast_l2_all_tiers =
            (!is_p7 && c.n > 128) ||
            (req.effort == BOBCAT_EFFORT_ULTRA_FAST) ||
            (req.effort == BOBCAT_EFFORT_FAST);

        if (use_fast_l2_all_tiers) {
            auto &ws_l2 = create<FastL2>(req.scratch);
            // For `N <= 512, R <= 1/2` (except P7), 0-replay `u_ml` already solves >75% of waterfall
            // frames inside `build_graph_only`'s forward pass (`4-10 us`), so building `target_pol`
            // directly in one pass preserves `p50` while eliminating Stage 1's ~50 us `p99` overhead.
            const bool direct_single_build =
                (req.effort == BOBCAT_EFFORT_ULTRA_FAST) ||
                (req.effort == BOBCAT_EFFORT_FAST) ||
                (c.n > 128 && c.n <= 512 && 2 * c.k <= c.n);

            bool seen_inited = false;
            if (!direct_single_build && uf_cap > 0 && judge.open(BOBCAT_EFFORT_ULTRA_FAST, uf_cap)) {
                FastU8JudgeAdapter g_uf(judge);
                ws_l2.decode_c1(
                    c, rx_use, mask_use, bits_use,
                    fast_u8::policy_ultra_fast_nk(c.n, c.k), g_uf, sum_mag_hint, true);
                seen_inited = true;
            }
            if (judge.accepted || (!direct_single_build && req.effort == BOBCAT_EFFORT_ULTRA_FAST)) {
                return;
            }
            const int build_uf_cap = direct_single_build ? uf_cap : 0;
            const bool need_higher = (build_uf_cap > judge.checks_used) ||
                                     (fast_cap > judge.checks_used) ||
                                     (bal_cap > judge.checks_used) ||
                                     (deep_cap > judge.checks_used);
            if (!need_higher) {
                return;
            }

            // Build ONE unified target-effort (`UltraFast`, `Fast`, `Balanced`, or `Deep`) graph
            // (`0` redundant multi-rebuilds!) and walk progressively across active stage caps.
            const auto target_pol = target_fast_l2_policy(req.effort);
            const bool small_cap  = (target_pol.max_nodes <= 511);
            FastU8BuildJudgeAdapter g_build(judge, build_uf_cap, fast_cap, bal_cap, deep_cap);
            if (ws_l2.build_graph_only(
                    c, rx_use, mask_use, bits_use, target_pol, g_build,
                    sum_mag_hint, !seen_inited, seen_inited)) {
                return;
            }
            if (req.effort == BOBCAT_EFFORT_FAST) {
                ws_l2.walk_prepared(c, target_pol, g_build, small_cap);
                if (!judge.accepted && c.n <= 128 && 2 * c.k > c.n && g_build.remaining_calls() > 0) {
                    ws_l2.decode_c1(
                        c, rx_use, mask_use, bits_use,
                        fast_u8::policy_ultra_fast_nk(c.n, c.k), g_build, sum_mag_hint, false);
                }
                return;
            }
            if (!judge.accepted && build_uf_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_ULTRA_FAST, build_uf_cap)) {
                auto uf_walk = target_pol;
                if (req.effort != BOBCAT_EFFORT_ULTRA_FAST) {
                    const auto uf_base = fast_u8::policy_ultra_fast_nk(c.n, c.k);
                    if (uf_base.max_steps < uf_walk.max_steps) uf_walk.max_steps = uf_base.max_steps;
                }
                FastU8JudgeAdapter g_uf(judge);
                ws_l2.walk_prepared(c, uf_walk, g_uf, small_cap);
            }
            if (!judge.accepted && fast_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_FAST, fast_cap)) {
                FastU8JudgeAdapter g_fast(judge);
                ws_l2.walk_prepared(c, target_pol, g_fast, small_cap);
            }
            if (!judge.accepted && bal_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_BALANCED, bal_cap)) {
                auto bal_walk = target_pol;
                if (req.effort != BOBCAT_EFFORT_BALANCED && bal_walk.max_steps > 3200) {
                    bal_walk.max_steps = 3200;
                }
                FastU8JudgeAdapter g_bal(judge);
                ws_l2.walk_prepared(c, bal_walk, g_bal, small_cap);
            }
            if (!judge.accepted && deep_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_DEEP, deep_cap)) {
                FastU8JudgeAdapter g_deep(judge);
                ws_l2.walk_prepared(c, target_pol, g_deep, small_cap);
            }
            return;
        }

        // Dedicated P7 (`512/256`) and short `N <= 128` unclipped `int16` `Balanced` / `Deep` ladder:
        // For `N <= 128` `DEEP`, skip the intermediate `Generic(mid_lim)` build and run ONE unclipped
        // `Generic(deep_lim)` build (`0.63x` `p99` with `0.000 dB` exact unclipped sensitivity!).
        if (uf_cap > 0 && judge.open(BOBCAT_EFFORT_ULTRA_FAST, uf_cap)) {
            FastU8JudgeAdapter g_uf(judge);
            create<FastL2>(req.scratch).decode_c1(
                c, rx_use, mask_use, bits_use,
                fast_u8::policy_ultra_fast_nk(c.n, c.k), g_uf, sum_mag_hint, true);
        } else if (uf_cap == 0 && sum_mag_hint >= 42 * c.n) {
            const bobcat_effort_t sc_eff = (bal_cap > 0) ? BOBCAT_EFFORT_BALANCED : BOBCAT_EFFORT_DEEP;
            const int sc_cap = (bal_cap > 0) ? bal_cap : deep_cap;
            if (sc_cap > 0 &&
                try_clean_strict_greedy_shortcut(c, req, rx_use, mask_use, bits_use, judge, sc_eff, sc_cap)) {
                return;
            }
        }
        if (is_p7) {
            if (!judge.accepted && bal_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_BALANCED, bal_cap)) {
                auto &mid_s = create<zt_impl::Middle>(req.scratch);
                mid_s.begin(p7_prof, rx_use, judge, mn(8, bal_cap));
                if (judge.remaining()) {
                    mid_s.resume(p7_prof, rx_use, judge);
                }
            }
            if (!judge.accepted && deep_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_DEEP, deep_cap)) {
                create<zt_impl::Thorough>(req.scratch).decode(
                    p7_prof, rx_use, zt_impl::deep_limits, judge, nullptr);
            }
        } else if (req.effort == BOBCAT_EFFORT_BALANCED) {
            if (!judge.accepted && bal_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_BALANCED, bal_cap)) {
                create<Generic>(req.scratch).decode(
                    c, rx_use, mask_use, bits_use, mid_lim, judge);
            }
        } else {
            const int target_cap = (deep_cap > 0) ? deep_cap : bal_cap;
            if (!judge.accepted && target_cap > judge.checks_used && judge.open(BOBCAT_EFFORT_DEEP, target_cap)) {
                create<Generic>(req.scratch).decode(
                    c, rx_use, mask_use, bits_use, deep_lim, judge);
            }
        }
        return;
    }

    // Unverified (`verify_cb == NULL` with `ALLOW_UNVERIFIED`) or `capture_alts` (`S >= 2`):
    const bobcat_effort_t eff = req.effort;
    if (!req.capture_alts && (is_p7 || c.n <= 128) &&
        (eff == BOBCAT_EFFORT_BALANCED || eff == BOBCAT_EFFORT_DEEP) &&
        sum_mag_hint >= 42 * c.n &&
        try_clean_strict_greedy_shortcut(c, req, rx_use, mask_use, bits_use, judge, eff, judge.total_cap)) {
        return;
    }
    if (!judge.open(eff, judge.total_cap)) return;

    if (!req.capture_alts && ((!is_p7 && c.n > 128) || eff == BOBCAT_EFFORT_ULTRA_FAST || eff == BOBCAT_EFFORT_FAST)) {
        FastU8JudgeAdapter g_l2(judge);
        create<FastL2>(req.scratch).decode_c1(
            c, rx_use, mask_use, bits_use, target_fast_l2_policy(eff), g_l2, sum_mag_hint, true);
        return;
    }

    if (eff == BOBCAT_EFFORT_ULTRA_FAST || eff == BOBCAT_EFFORT_FAST) {
        FastU8JudgeAdapter g_l2(judge);
        create<FastL2>(req.scratch).decode_c1(
            c, rx_use, mask_use, bits_use, target_fast_l2_policy(eff), g_l2, sum_mag_hint, true);
    } else if (eff == BOBCAT_EFFORT_BALANCED) {
        if (is_p7) {
            auto &mid_s = create<zt_impl::Middle>(req.scratch);
            mid_s.begin(p7_prof, rx_use, judge, mn(8, judge.total_cap));
            if (judge.remaining()) mid_s.resume(p7_prof, rx_use, judge);
        } else {
            create<Generic>(req.scratch).decode(
                c, rx_use, mask_use, bits_use, mid_lim, judge);
        }
    } else {
        if (is_p7) {
            create<zt_impl::Thorough>(req.scratch).decode(
                p7_prof, rx_use, zt_impl::deep_limits, judge, nullptr);
        } else {
            create<Generic>(req.scratch).decode(
                c, rx_use, mask_use, bits_use, deep_lim, judge);
        }
    }
#endif // !defined(BOBCAT_SLIM_ZT)
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) static void solve_identity_block(
    const SingleBlockDecodeReq &req,
    const I8 *clean_rx,
    BlockJudge &judge) noexcept {
    U64 base_u[16];
    zero_bytes_novec(base_u, sizeof(base_u));
    int weak_pos[6];
    int weak_mag[6];
    BOBCAT_FEC_NOVEC_LOOP
    for (int r = 0; r < 6; ++r) {
        weak_pos[r] = -1;
        weak_mag[r] = 100000;
#if defined(__GNUC__) || defined(__clang__)
        __asm__ volatile("" : : "r"(weak_pos), "r"(weak_mag) : "memory");
#endif
    }
    int n_weak = 0;
    for (int i = 0; i < req.k; ++i) {
        const bool pinned = (req.known_mask && req.known_bits) && test(req.known_mask, i);
        unsigned bi = 0u;
        if (pinned) {
            bi = unsigned(test(req.known_bits, i));
        } else {
            const int v = static_cast<int>(clean_rx[i]);
            bi = (v < 0) ? 1u : 0u;
            const int w = mag(v);
            int pos = n_weak;
            if (n_weak < 6) ++n_weak;
            else if (w >= weak_mag[5]) pos = -1;
            else pos = 5;
            if (pos >= 0) {
                while (pos > 0 && w < weak_mag[pos - 1]) {
                    weak_mag[pos] = weak_mag[pos - 1];
                    weak_pos[pos] = weak_pos[pos - 1];
                    --pos;
                }
                weak_mag[pos] = w;
                weak_pos[pos] = i;
            }
        }
        if (bi) base_u[i >> 6] |= (U64(1) << (i & 63));
    }
    if (req.greedy_only) {
        if ((n_weak == 0 || weak_mag[0] > 0) && judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) {
            judge.verify_candidate(base_u, nullptr);
        }
        judge.finalize_out();
        return;
    }
    uint32_t masks[64];
    int32_t  costs[64];
    const int total_m = 1 << n_weak;
    for (int m = 0; m < total_m; ++m) {
        int32_t c_sum = 0;
        for (int r = 0; r < n_weak; ++r) if ((m >> r) & 1) c_sum += weak_mag[r];
        int pos = m;
        while (pos > 0 && c_sum < costs[pos - 1]) {
            costs[pos] = costs[pos - 1];
            masks[pos] = masks[pos - 1];
            --pos;
        }
        costs[pos] = c_sum;
        masks[pos] = static_cast<uint32_t>(m);
    }
    const bobcat_effort_t eff = judge.live ? BOBCAT_EFFORT_ULTRA_FAST : req.effort;
    if (judge.open(eff, judge.total_cap)) {
        for (int m_i = 0; m_i < total_m && judge.remaining(); ++m_i) {
            U64 uc[16];
            copy_u64_16_novec(uc, base_u);
            for (int r = 0; r < n_weak; ++r) {
                if ((masks[m_i] >> static_cast<unsigned>(r)) & 1u) flip(uc, weak_pos[r]);
            }
            if (judge.verify_candidate(uc, nullptr)) break;
        }
    }
    judge.finalize_out();
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) static void solve_cycled_low_rate_block(
    const SingleBlockDecodeReq &req,
    SingleBlockDecodeOut &out,
    const I8 *clean_rx,
    const U64 *mask_use,
    const U64 *bits_use,
    BlockJudge &judge) noexcept {
    const wire::Format c_base = wire::Format::make_cycled_base(req.n, req.k);
    if (!c_base.valid()) {
        out.status = BlockSolveStatus::kInvalidArgs;
        return;
    }
    int32_t acc[wire::kMaxBlockN];
    zero_bytes_novec(acc, sizeof(acc));
    const int s = wire::formula::stride(req.n);
    bool any_disagree = false;
    for (int j = 0; j < req.n; ++j) {
        const int phys = static_cast<int>((int64_t(s) * int64_t(j)) % int64_t(req.n));
        const int32_t v = static_cast<int32_t>(clean_rx[phys]);
        const int b = j % c_base.n;
        if (req.greedy_only && !req.allow_greedy_fano) {
            if (v == 0 || (acc[b] != 0 && ((acc[b] < 0) != (v < 0)))) {
                any_disagree = true;
            }
        }
        acc[b] += v;
    }
    if (req.greedy_only && !req.allow_greedy_fano && any_disagree) {
        judge.finalize_out();
        return;
    }
    int32_t peak = 0;
    for (int b = 0; b < c_base.n; ++b) {
        const int32_t mg = (acc[b] < 0) ? -acc[b] : acc[b];
        if (mg > peak) peak = mg;
    }
    alignas(64) I8 rx_base[wire::kMaxBlockN];
    const int32_t half = peak >> 1;
    for (int b = 0; b < c_base.n; ++b) {
        int32_t v = acc[b];
        if (peak > 60) {
            v = (v * 60 + ((v >= 0) ? half : -half)) / peak;
        }
        rx_base[b] = static_cast<I8>(clamp_q4_val(v));
    }
    if (req.greedy_only) {
        solve_zt_greedy_only(c_base, req, rx_base, mask_use, bits_use, judge);
    } else {
        solve_trellis_core_block(c_base, req, rx_base, mask_use, bits_use, judge);
    }
    judge.finalize_out();
}

BOBCAT_FEC_SCALAR_FN void decode_single_block_impl(
    const SingleBlockDecodeReq &req,
    SingleBlockDecodeOut &out) noexcept {
    zero_bytes_novec(&out, sizeof(out));
    out.effort_used = req.effort;
    out.margin = 32767;

    const wire::BlockKind kind = wire::classify_single_block(req.n, req.k);
    if (kind == wire::BlockKind::kInvalid || (!req.llr_q4 && req.n > 0)) {
        out.status = BlockSolveStatus::kInvalidArgs;
        return;
    }
    if (kind == wire::BlockKind::kZero) {
        out.status = BlockSolveStatus::kUnverifiedBest;
        return;
    }

    alignas(64) I8 clean_rx[wire::kMaxBlockN];
    int pre_sum_mag = 0;
    int pre_zero_cnt = 0;
    sanitize_rx_and_stats(req.llr_q4, clean_rx, req.n, pre_sum_mag, pre_zero_cnt);

    BlockJudge judge(req, out, clean_rx);
    if (judge.live && req.max_verify_calls == 0u) {
        out.status = BlockSolveStatus::kBudgetExhausted;
        return;
    }

    if (kind == wire::BlockKind::kIdentity) {
        solve_identity_block(req, clean_rx, judge);
        return;
    }

    if (kind == wire::BlockKind::kRepetition1) {
        if (req.greedy_only) {
            int32_t sum = 0;
            bool has_pos = false, has_neg = false, has_zero = false;
            for (int j = 0; j < req.n; ++j) {
                const int32_t v = static_cast<int32_t>(clean_rx[j]);
                sum += v;
                if (v > 0) has_pos = true;
                else if (v < 0) has_neg = true;
                else has_zero = true;
            }
            const bool strict_rep = !req.allow_greedy_fano;
            const bool pinned = (req.known_mask && req.known_bits && (req.known_mask[0] & 1ULL));
            if (pinned) {
                const U64 pb = req.known_bits[0] & 1ULL;
                const bool ok_pin = !strict_rep || (!has_zero && (pb ? !has_pos : !has_neg));
                if (ok_pin && judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) {
                    U64 u0[16];
                    zero_bytes_novec(u0, sizeof(u0));
                    u0[0] = pb;
                    judge.verify_candidate(u0, nullptr);
                }
            } else {
                const bool ok_unp = strict_rep ? (!has_zero && !(has_pos && has_neg)) : (sum != 0);
                if (ok_unp && judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) {
                    U64 u0[16];
                    zero_bytes_novec(u0, sizeof(u0));
                    u0[0] = (sum < 0) ? 1ULL : 0ULL;
                    judge.verify_candidate(u0, nullptr);
                }
            }
            judge.finalize_out();
            return;
        }
        const bobcat_effort_t eff = judge.live ? BOBCAT_EFFORT_ULTRA_FAST : req.effort;
        if (judge.open(eff, judge.total_cap)) {
            if (req.known_mask && req.known_bits && (req.known_mask[0] & 1ULL)) {
                U64 u0[16];
                zero_bytes_novec(u0, sizeof(u0));
                u0[0] = req.known_bits[0] & 1ULL;
                judge.verify_candidate(u0, nullptr);
            } else {
                int32_t sum = 0;
                for (int j = 0; j < req.n; ++j) sum += static_cast<int32_t>(clean_rx[j]);
                const U64 b0 = (sum < 0) ? 1ULL : 0ULL;
                U64 u0[16];
                zero_bytes_novec(u0, sizeof(u0));
                u0[0] = b0;
                if (!judge.verify_candidate(u0, nullptr) && judge.remaining()) {
                    U64 u1[16];
                    zero_bytes_novec(u1, sizeof(u1));
                    u1[0] = b0 ^ 1ULL;
                    judge.verify_candidate(u1, nullptr);
                }
            }
        }
        judge.finalize_out();
        return;
    }

    if (kind == wire::BlockKind::kShortEbch) {
#if defined(BOBCAT_SLIM_ZT)
        out.status = BlockSolveStatus::kInvalidArgs;
        return;
#else
        if (req.n <= 32) {
            short32_impl::solve_short32_block(req, clean_rx, judge);
        } else {
            solve_short_ebch_block(req, clean_rx, judge);
        }
        judge.finalize_out();
        return;
#endif
    }

    if (kind == wire::BlockKind::kSpc) {
        solve_spc_wagner_block(req, clean_rx, judge);
        judge.finalize_out();
        return;
    }

    // Normalize `known_mask` / `known_bits` and check `fully_pinned` for `ZT` trellis blocks
    const U64 *mask_use = req.known_mask;
    const U64 *bits_use = req.known_bits;
    bool fully_pinned = false;
    if (mask_use && bits_use) {
        const int words = (req.k + 63) >> 6;
        const U64 tail = low(req.k);
        U64 set_b = mask_use[words - 1] & tail;
        U64 unset_b = (~mask_use[words - 1]) & tail;
        for (int w = 0; w < words - 1; ++w) {
            set_b   |= mask_use[w];
            unset_b |= ~mask_use[w];
        }
        if (!set_b) {
            mask_use = nullptr;
            bits_use = nullptr;
        }
        fully_pinned = (unset_b == 0ULL);
    }

    if (fully_pinned && !req.greedy_only) {
        const bobcat_effort_t eff = judge.live ? BOBCAT_EFFORT_ULTRA_FAST : req.effort;
        if (judge.open(eff, judge.total_cap)) {
            U64 u_pin[16];
            zero_bytes_novec(u_pin, sizeof(u_pin));
            const int words = (req.k + 63) >> 6;
            copy_u64_n_novec(u_pin, req.known_bits, words);
            u_pin[words - 1] &= low(req.k);
            judge.verify_candidate(u_pin, nullptr);
        }
        judge.finalize_out();
        return;
    }

    if (kind == wire::BlockKind::kCycledLowRate) {
        solve_cycled_low_rate_block(req, out, clean_rx, mask_use, bits_use, judge);
        return;
    }

    const wire::Format c(req.n, req.k);
    if (!c.valid()) {
        out.status = BlockSolveStatus::kInvalidArgs;
        return;
    }
#if !defined(BOBCAT_SLIM_ZT)
    if (frozen_osd_impl::use_frozen_osd(req.n, req.k) &&
        (!req.greedy_only || (!req.allow_greedy_fano && mask_use == nullptr)) &&
        frozen_osd_impl::try_solve_frozen_osd_block(c, req, clean_rx, mask_use, bits_use, judge)) {
        judge.finalize_out();
        return;
    }
#endif
    if (req.greedy_only) {
        solve_zt_greedy_only(c, req, clean_rx, mask_use, bits_use, judge, pre_sum_mag);
    } else if (kind == wire::BlockKind::kTrellisHighK) {
#if defined(BOBCAT_SLIM_ZT)
        out.status = BlockSolveStatus::kInvalidArgs;
        return;
#else
        solve_trellis_highk_block(c, req, clean_rx, mask_use, bits_use, judge, pre_sum_mag);
#endif
    } else {
        solve_trellis_core_block(c, req, clean_rx, mask_use, bits_use, judge, pre_sum_mag, pre_zero_cnt);
    }
    judge.finalize_out();
}

const FecKernelTable kTuKernelTable = {
    BOBCAT_FEC_TU_ISA_ENUM,
    &decode_single_block_impl,
    &layer2_impl::boxplus_q4_array_impl,
    &layer2_impl::combine_xor_q4_impl,
    &layer2_impl::glare_filter_q4_impl,
    &layer2_impl::glare_filter_quads224_q4_impl,
};
