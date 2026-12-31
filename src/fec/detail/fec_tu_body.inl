// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#include "fec_simd.inl"
#include "fec_layer2_kernels.inl"
#if BOBCAT_ENABLE_REGIME_SHORT
#include "fec_ebch_bma.inl"
static_assert(sizeof(ebch_impl::EbchShortWorkspaceL1) <= 32768u);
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

struct BlockJudge {
    const SingleBlockDecodeReq &req;
    SingleBlockDecodeOut       &out;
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


    BlockJudge(const SingleBlockDecodeReq &r, SingleBlockDecodeOut &o) noexcept
        : req(r),
          out(o),
          words((r.k + 63) >> 6),
          live(r.verify_cb != nullptr),
          total_cap(live ? int(r.max_verify_calls > 65535u ? 65535u : r.max_verify_calls) : 1),
          budget(0),
          checks_used(0),
          stage_effort(r.effort),
          accepted(false),
          budget_stopped(false),
          n_prior(0) {}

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

    BOBCAT_FEC_SCALAR_FN bool verify_candidate_short2(uint64_t v0, uint64_t lane_word_1) noexcept {
        if (!remaining()) {
            if (!accepted && checks_used >= total_cap) budget_stopped = true;
            return accepted;
        }
        U64 u0 = v0;
        U64 u1 = (words == 2) ? lane_word_1 : 0ULL;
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

#include "fec_short32_ml.inl"
#include "fec_short_fast.inl"

__attribute__((always_inline)) inline uint64_t ebch_tested_bloom_bit(uint64_t v0, uint64_t lane_word_1) noexcept {
    return uint64_t{1} << static_cast<unsigned>(((v0 ^ (lane_word_1 * 0x9E3779B97F4A7C15ULL)) * 0xBF58476D1CE4E5B9ULL) >> 58u);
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
        if (ws.top.cost(i) > max_cost_inclusive) break;
        const uint64_t word_lo = ws.top.lo(i);
        const uint64_t word_hi = ws.top.hi(i);
        const uint64_t hbit = ebch_tested_bloom_bit(word_lo, word_hi);
        if ((tested_bloom & hbit) != 0ULL) {
            bool seen = false;
            for (int t = 0; t < n_tested; ++t) {
                if (tested_u[t][0] == word_lo && tested_u[t][1] == word_hi) {
                    seen = true;
                    break;
                }
            }
            if (seen) continue;
        }
        tested_bloom |= hbit;
        if (n_tested < 64) {
            tested_u[n_tested][0] = word_lo;
            tested_u[n_tested][1] = word_hi;
            ++n_tested;
        }
        if (judge.verify_candidate_short2(word_lo, word_hi)) return;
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
        ws.template box_pass<3>(b3_lw, b3_w, 2, 1, b3_hits, 2);
    }
}

// Live progressive state handed from the `ULTRA_FAST` front half of the eBCH list search to its
// `FAST` / `BALANCED` / `DEEP` continuation.
struct EbchSearchTail {
    uint64_t (*tested_u)[2];
    int      n_tested;
    uint64_t tested_bloom;
    bool     uf_already_opened;
    int      pre_uf_cap, pre_fast_cap, pre_bal_cap, pre_deep_cap;
    int      sum_abs_free, surv_free;
    int      p0_b2_lw, p0_b32_lw;
    int      b2_sp, b2_ep, b2_ri;
    int      b32_sp, b32_ep, b32_ri;
};

// `FAST` / `BALANCED` / `DEEP` continuation of the eBCH list search (kept out of line so the
// `ULTRA_FAST` front half stays small; JIT runtimes compile and tier the two halves separately).
BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_short_ebch_search_tail(
    const SingleBlockDecodeReq &req,
    BlockJudge &judge,
    ebch_impl::EbchShortWorkspaceL1 &ws,
    EbchSearchTail &st) noexcept {
    uint64_t (*tested_u)[2] = st.tested_u;
    int &n_tested           = st.n_tested;
    uint64_t &tested_bloom  = st.tested_bloom;
    const int pre_fast_cap  = st.pre_fast_cap;
    const int pre_bal_cap   = st.pre_bal_cap;
    const int pre_deep_cap  = st.pre_deep_cap;
    const int sum_abs_free  = st.sum_abs_free;
    const int surv_free     = st.surv_free;
    const int p0_b2_lw      = st.p0_b2_lw;
    const int p0_b32_lw     = st.p0_b32_lw;
    const int b2_sp = st.b2_sp, b2_ep = st.b2_ep, b2_ri = st.b2_ri;
    const int b32_sp = st.b32_sp, b32_ep = st.b32_ep, b32_ri = st.b32_ri;

    const bool is_live_prog = (judge.live);
    const bobcat_effort_t max_eff = req.effort;
    const bool is_deep = (max_eff == BOBCAT_EFFORT_DEEP);

    auto drain_unique = [&]() noexcept BOBCAT_FEC_SCALAR_FN {
        drain_ebch_unique(ws, judge, tested_u, n_tested, tested_bloom);
    };

    auto has_untested_top = [&](int scan_lim) noexcept BOBCAT_FEC_SCALAR_FN -> bool {
        const int lim = mn(ws.top.cnt, scan_lim);
        for (int i = 0; i < lim; ++i) {
            const uint64_t word_lo = ws.top.lo(i);
            const uint64_t word_hi = ws.top.hi(i);
            const uint64_t hbit = ebch_tested_bloom_bit(word_lo, word_hi);
            if ((tested_bloom & hbit) == 0ULL) return true;
            bool seen = false;
            for (int t = 0; t < n_tested; ++t) {
                if (tested_u[t][0] == word_lo && tested_u[t][1] == word_hi) {
                    seen = true;
                    break;
                }
            }
            if (!seen) return true;
        }
        return false;
    };

    // Perturbed multi-basis OSD + Box-and-Match helper (`s_cap = 10`, incremental `delta_mrb`)
    const int mean_q = (sum_abs_free * 4) / (surv_free > 0 ? surv_free : 1);
    auto run_perturbed_pass = [&](int pass, bool with_o3, int b2_lw_cap, int b2_hits, bool with_bma3, int b3_lw, int b3_w, int b3_hits) noexcept {
        run_perturbed_ebch_pass(ws, mean_q, pass, with_o3, b2_lw_cap, b2_hits, with_bma3, b3_lw, b3_w, b3_hits);
    };


    if (max_eff >= BOBCAT_EFFORT_BALANCED && (b2_sp < p0_b2_lw || b2_ri > 0)) {
        ws.template box_pass<2>(p0_b2_lw, ws.length, 2, 0, is_deep ? 2300 : 860, b2_sp, b2_ep, b2_ri);
    }
    if (b32_sp < p0_b32_lw || b32_ri > 0) {
        const int b32_rem_hits = (max_eff == BOBCAT_EFFORT_FAST) ? 520 : (is_deep ? 2700 : 1080);
        ws.template box_pass<3>(p0_b32_lw, ws.length, 2, 1, b32_rem_hits, b32_sp, b32_ep, b32_ri);
    }

    // Continue on the initial MRB with the same verification budget.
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
        if (judge.live) {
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

    const bool is_live_prog = (judge.live);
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
            const uint64_t word_lo = ws.top.lo(i);
            const uint64_t word_hi = ws.top.hi(i);
            const uint64_t hbit = ebch_tested_bloom_bit(word_lo, word_hi);
            if ((tested_bloom & hbit) == 0ULL) return true;
            bool seen = false;
            for (int t = 0; t < n_tested; ++t) {
                if (tested_u[t][0] == word_lo && tested_u[t][1] == word_hi) {
                    seen = true;
                    break;
                }
            }
            if (!seen) return true;
        }
        return false;
    };

    // With one parity bit the first MRB proposal is the Wagner word.
    // Require a unique weakest coordinate and a positive two-pivot
    // bound. Ties and pinned blocks use the general ranking below.
    if (ws.m == 1 && !req.known_mask && is_live_prog && pre_uf_cap && !n_tested) {
        int weak = 0, second = 128;
        unsigned syndrome = 0;
        for (int j = 0; j < ws.n_act; ++j) {
            syndrome ^= unsigned(ws.y_log[j] < 0);
            if (!j) continue;
            if (ws.abs_y[j] < ws.abs_y[weak]) {
                second = ws.abs_y[weak];
                weak = j;
            } else second = mn(second, ws.abs_y[j]);
        }
        if (ws.abs_y[weak] < second) {
            uint64_t result[2] = {ws.sign_y[0], ws.sign_y[1]};
            if (syndrome) flip(result, weak);
            result[req.k >> 6] &= ~bit(req.k);
            ws.top.offer(syndrome ? ws.abs_y[weak] : 0, result[0], result[1]);
            if (try_live_uf_probe(1)) return;
            ws.top.init(req.n <= 64 ? 72 : 64);
        }
    }

    // Unified single-basis MRB setup (`s_cap = 11`) + OSD-0/1 + Kaneko Order-2 ML early-stop
    ws.init_mrb(ws.llr_free, 11);
    // Probe only the first candidate that the full list would submit.
    // On rejection, replay with the original list width and probe quotas.
    bool used_one_probe = false, used_two_probe = false;
    if (is_live_prog && pre_uf_cap > 0 && !n_tested && ws.pw == 1) {
        const int full = ws.top.cap;
        ws.top.init(1);
        ws.order_one();
        const int best = ws.top.cost(0);
        const bool cert = ws.order2_lb > 0 && best <= ws.order2_lb;
        if (cert || (judge.total_cap >= 16 && best * 5 <= sum_abs_free)) {
            if (try_live_uf_probe(1)) return;
            used_one_probe = !cert;
        } else {
            ws.best_pair();
            const int pair_cost = ws.top.cost(0);
            const bool cert_pair = ws.order3_lb > 0 && pair_cost <= ws.order3_lb;
            if (cert_pair || (judge.total_cap >= 16 && (req.n <= 64 || pair_cost * 7 <= sum_abs_free * 2))) {
                if (try_live_uf_probe(1)) return;
                used_two_probe = !cert_pair;
            }
        }
        ws.top.init(full);
    }
    // In the unperturbed basis every additional pivot discrepancy
    // costs its original magnitude. After a complete order, the next
    // order's cheapest pivots alone bound every unseen codeword.
    auto single_winner = [&](int bound) noexcept BOBCAT_FEC_SCALAR_FN {
        if (judge.total_cap != 1 || !ws.top.cnt || ws.top.cost(0) >= bound ||
            (ws.top.cnt > 1 && ws.top.cost(0) == ws.top.cost(1)))
            return false;
        return judge.open(max_eff, 1) &&
               (judge.verify_candidate_short2(ws.top.lo(0), ws.top.hi(0)) || !judge.remaining());
    };
    ws.order_one();
    if (single_winner(ws.order2_lb)) return;

    if (is_live_prog && ws.top.cnt > 0) {
        if (ws.order2_lb > 0 && ws.top.cost(0) <= ws.order2_lb) {
            if (try_live_uf_probe(pre_uf_cap, ws.order2_lb)) return;
        }
        if (!used_one_probe && judge.total_cap >= 16 && (ws.top.cost(0) * 5 <= sum_abs_free)) {
            if (try_live_uf_probe(judge.checks_used + 1)) return;
        }
    }

    // SIMD OSD-2 + Kaneko Order-3 ML early-stop (`~3.3-5.0 us` wf p50) before OSD-3(24)
    ws.order_two(ws.length);
    if (single_winner(ws.order3_lb)) return;
    if (is_live_prog && ws.top.cnt > 0) {
        if (ws.order3_lb > 0 && ws.top.cost(0) <= ws.order3_lb) {
            if (try_live_uf_probe(pre_uf_cap, ws.order3_lb)) return;
        }
        if (!used_two_probe && judge.total_cap >= 16 && (req.n <= 64 || (ws.top.cost(0) * 7 <= sum_abs_free * 2))) {
            if (try_live_uf_probe(mn(2, judge.checks_used + 1))) return;
        }
    }
    ws.order_three(mn(ws.length, (is_deep && req.n > 64) ? 24 : 18));
    if (is_live_prog && ws.top.cnt > 0 && judge.total_cap >= 16 &&
        (req.n <= 64 || (ws.top.cost(0) * 7 <= sum_abs_free * 2))) {
        if (try_live_uf_probe(mn(3, judge.checks_used + 1))) return;
    }
    if (is_deep && req.n <= 64) {
        ws.order_three(mn(ws.length, 24), 18);
        if (is_live_prog && judge.total_cap >= 16 && has_untested_top(1)) {
            if (try_live_uf_probe(mn(3, judge.checks_used + 1))) return;
        }
    }

    // The third order covers a prefix only. A word outside that prefix
    // either changes at least four pivots, or has a triple ending later.
    // Check only triples whose pivot cost could tie or improve the best.
    // These comparisons never add proposals or change the fallback order.
    auto triple_bound = [&]() noexcept BOBCAT_FEC_SCALAR_FN {
        if (judge.total_cap != 1 || ws.pw != 1 || !ws.top.cnt || !ws.all_nonneg_dc)
            return 0;
        const int best = ws.top.cost(0);
        int seen = 0, bound = ws.pivot_base_cost;
        for (int i = 0; i < ws.length && seen < 4; ++i)
            if (ws.index[i] >= 0) {
                bound += ws.delta_cost[i];
                ++seen;
            }
        if (seen != 4 || best >= bound)
            return 0;
        int probes = 0;
        for (int l = is_deep ? 24 : 18; l < ws.length; ++l) {
            if (ws.index[l] < 0)
                continue;
            if (ws.order2_lb + ws.delta_cost[l] > best)
                break;
            const uint64_t base = ws.base_np[0] ^ ws.item_np[l][0];
            for (int i = 0; i + 1 < l; ++i) {
                if (ws.index[i] < 0)
                    continue;
                int part = ws.pivot_base_cost + ws.delta_cost[l] + ws.delta_cost[i];
                if (part + ws.delta_cost[i] > best)
                    break;
                for (int j = i + 1; j < l; ++j) {
                    if (ws.index[j] < 0)
                        continue;
                    int cost = part + ws.delta_cost[j];
                    if (cost > best)
                        break;
                    if (++probes > 256 ||
                        cost + ws.np_metric_w1(base ^ ws.item_np[i][0] ^ ws.item_np[j][0]) <= best)
                        return 0;
                }
            }
        }
        return bound;
    };
    if (single_winner(triple_bound())) return;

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

    EbchSearchTail tail{tested_u, n_tested, tested_bloom, uf_already_opened,
                        pre_uf_cap, pre_fast_cap, pre_bal_cap, pre_deep_cap,
                        sum_abs_free, surv_free, p0_b2_lw, p0_b32_lw,
                        b2_sp, b2_ep, b2_ri, b32_sp, b32_ep, b32_ri};
    solve_short_ebch_search_tail(req, judge, ws, tail);
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_short_ebch_block(
    const SingleBlockDecodeReq &req,
    const I8 *clean_rx,
    BlockJudge &judge) noexcept {
    if (req.greedy_only) {
        auto &code_only = create<wire::EbchShortCode>(req.scratch);
        if(req.plan)__builtin_memcpy(&code_only,req.plan,sizeof(code_only));
    else wire::build_short_ebch_nk(req.n, req.k, code_only);
        uint64_t u_hard[2];
        if (ebch_impl::try_clean_hard_ebch(code_only, clean_rx, req.known_mask, req.known_bits, u_hard) &&
            judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) {
            judge.verify_candidate_short2(u_hard[0], u_hard[1]);
        }
        return;
    }

    auto &ws = create<ebch_impl::EbchShortWorkspaceL1>(req.scratch);
    if(req.plan)__builtin_memcpy(&ws.u_mem.setup.code,req.plan,sizeof(ws.u_mem.setup.code));
    else wire::build_short_ebch_nk(req.n, req.k, ws.u_mem.setup.code);

    uint64_t tested_u[64][2];
    int n_tested = 0;
    uint64_t tested_bloom = 0ULL;
    bool uf_already_opened = false;
    int pre_uf_cap = 0, pre_fast_cap = 0, pre_bal_cap = 0, pre_deep_cap = 0;

    if (judge.live) {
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
    } else if (!judge.live && req.known_mask == nullptr) {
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
BOBCAT_FEC_SCALAR_FN void decode_single_block_impl(
    const SingleBlockDecodeReq &req,
    SingleBlockDecodeOut &out) noexcept {
    zero_bytes_novec(&out, sizeof(out));
    out.effort_used = req.effort;
    alignas(64) I8 clean_rx[wire::kMaxBlockN];
    int pre_sum_mag = 0;
    int pre_zero_cnt = 0;
    sanitize_rx_and_stats(req.llr_q4, clean_rx, req.n, pre_sum_mag, pre_zero_cnt);

    // Each higher effort reuses the same admission history. Bound the
    // earlier stages so their full ordered prefix still fits at DEEP.
    SingleBlockDecodeReq stage = req;
    BlockJudge judge(stage, out);
    // Both the prefix and the search use this judge's exact two-word history.
    if (ebch_impl::fast_prefix(req, clean_rx, pre_zero_cnt, judge)) {
        judge.finalize_out();
        return;
    }
    const int cap = judge.total_cap;
    const bool progressive = judge.live && !req.greedy_only && cap > 1 &&
                             (req.n > 32 || req.k > 16);
    for (int e = progressive ? 0 : int(req.effort); e <= int(req.effort); ++e) {
        stage.effort = static_cast<bobcat_effort_t>(e);
        const int ceiling = e==0?8:e==1?20:e==2?40:cap;
        judge.total_cap = progressive ? mn(ceiling, cap) : cap;
        judge.budget_stopped = false;
        if (req.n <= 32)
            short32_impl::solve_short32_block(stage, clean_rx, judge);
        else
            solve_short_ebch_block(stage, clean_rx, judge);
        if (judge.accepted || judge.checks_used >= cap) break;
    }
    judge.total_cap = cap;
    judge.budget_stopped = judge.checks_used >= cap;
    stage.effort = req.effort;
    judge.finalize_out();
}
#else
static void decode_single_block_impl(const SingleBlockDecodeReq &,SingleBlockDecodeOut &out) noexcept {
    out.status=BlockSolveStatus::kRejected;
}
#endif
#include "fec_unified.inl"
const FecKernelTable kTuKernelTable = {
    BOBCAT_FEC_TU_ISA_ENUM,
    &decode_single_block_impl,
    &decode_frame,
    &layer2_impl::boxplus_q4_array_impl,
    &layer2_impl::combine_xor_q4_impl,
    &layer2_impl::glare_filter_q4_impl,
    &layer2_impl::glare_filter_quads224_q4_impl,
};
