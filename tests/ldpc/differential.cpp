/*
 * Bobcat (BOBCAT_1.0) — M3-A LDPC_HF 7-ISA Bit-Exact Parity & Section 5.4 AWGN Sensitivity Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include <atomic>
#include <thread>
#include "ldpc/internal.hpp"
#include "ldpc/kernels.hpp"
#include "../verify/prng_sha256.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::fflush(stdout); std::abort();                                                      \
        }                                                                      \
    } while (0)

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define BOBCAT_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
#define BOBCAT_SANITIZER_ACTIVE 1
#endif
#endif

namespace {

using namespace bobcat::ldpc;
using bobcat::test_util::SplitMix64;

static inline int16_t clamp_q8_llr(double v) noexcept {
    const double r = std::nearbyint(v);
    if (r >= 32767.0) return 32767;
    if (r <= -32767.0) return -32767;
    return static_cast<int16_t>(r);
}

static void box_muller_pair(SplitMix64 &rng, double *z0, double *z1) noexcept {
    static constexpr double kTwoPi = 6.283185307179586476925286766559;
    const double u1 = rng.next_uniform01();
    const double u2 = rng.next_uniform01();
    const double rad = std::sqrt(-2.0 * std::log(u1));
    const double th  = kTwoPi * u2;
    *z0 = rad * std::cos(th);
    *z1 = rad * std::sin(th);
}

// Standalone flooding normalized min-sum BP reference oracle (ft8_lib / CCSDS flooding schedule)
static bool flooding_bp_oracle_decode(
    const LdpcProfileSpec &spec,
    const ParentGraphInfo &pg,
    const int16_t *llrs_q8,
    uint32_t max_iters,
    uint8_t *out_user_msb) {
    std::vector<int32_t> ch_llr(pg.n, 0);
    auto q8_to_bp = [](int16_t q8) -> int32_t {
        int32_t x = static_cast<int32_t>(q8);
        uint32_t u = static_cast<uint32_t>(x < 0 ? -x : x);
        uint32_t m = (u + 15u + ((u >> 5u) & 1u)) >> 5u;
        if (m > 127u) m = 127u;
        return (x < 0) ? -static_cast<int32_t>(m) : static_cast<int32_t>(m);
    };
    for (uint32_t w = 0u; w < spec.s_sent; ++w) ch_llr[w] = q8_to_bp(llrs_q8[w]);
    for (uint32_t v = spec.s_sent; v < pg.k; ++v) ch_llr[v] = -16384;
    for (uint32_t w = spec.s_sent; w < spec.n_wire; ++w) ch_llr[w + spec.fixed_ones] = q8_to_bp(llrs_q8[w]);

    std::vector<int32_t> var_tot = ch_llr;
    std::vector<int8_t> edge_msg(pg.num_edges, 0);
    std::vector<int8_t> next_msg(pg.num_edges, 0);
    std::vector<uint64_t> cw_words((pg.n + 63u) >> 6u, 0ULL);

    for (uint32_t it = 1u; it <= max_iters; ++it) {
        // Simultaneous check-node pass from frozen `var_tot`
        for (uint32_t r = 0u; r < pg.m; ++r) {
            const uint32_t e0 = pg.row_offsets[r];
            const uint32_t e1 = pg.row_offsets[r + 1u];
            const uint32_t deg = e1 - e0;
            uint32_t min1 = 2000u, min2 = 2000u, idx1 = 0u, tot_sgn = 0u;
            uint32_t sgn[16];
            for (uint32_t i = 0u; i < deg; ++i) {
                int32_t x = var_tot[pg.check_cols[e0 + i]] - static_cast<int32_t>(edge_msg[e0 + i]);
                if (x < -127) x = -127;
                if (x >  127) x =  127;
                sgn[i] = (x < 0) ? 1u : 0u;
                tot_sgn ^= sgn[i];
                const uint32_t ax = static_cast<uint32_t>(x < 0 ? -x : x);
                if (ax < min1) { min2 = min1; min1 = ax; idx1 = i; }
                else if (ax < min2) { min2 = ax; }
            }
            const int32_t s1 = static_cast<int32_t>((pg.scale_num * min1) >> 3u);
            const int32_t s2 = static_cast<int32_t>((pg.scale_num * min2) >> 3u);
            for (uint32_t i = 0u; i < deg; ++i) {
                const int32_t mo = (i == idx1) ? s2 : s1;
                next_msg[e0 + i] = static_cast<int8_t>(((tot_sgn ^ sgn[i]) != 0u) ? -mo : mo);
            }
        }
        edge_msg.swap(next_msg);
        var_tot = ch_llr;
        for (uint32_t e = 0u; e < pg.num_edges; ++e) {
            var_tot[pg.check_cols[e]] += static_cast<int32_t>(edge_msg[e]);
        }

        std::fill(cw_words.begin(), cw_words.end(), 0ULL);
        for (uint32_t v = 0u; v < pg.n; ++v) {
            const uint32_t bit = (v >= spec.s_sent && v < pg.k) ? 1u : ((var_tot[v] < 0) ? 1u : 0u);
            if (bit != 0u) cw_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
        }
        bool syn_ok = true;
        for (uint32_t r = 0u; r < pg.m; ++r) {
            uint32_t acc = 0u;
            for (uint32_t e = pg.row_offsets[r]; e < pg.row_offsets[r + 1u]; ++e) {
                const uint32_t col = pg.check_cols[e];
                acc ^= static_cast<uint32_t>((cw_words[col >> 6u] >> (col & 63u)) & 1ULL);
            }
            if (acc != 0u) { syn_ok = false; break; }
        }
        if (syn_ok && extract_and_verify_outer(spec, false, cw_words.data(), out_user_msb)) {
            return true;
        }
    }
    return false;
}

static void verify_cross_isa_bit_exact_parity() {
    std::vector<bobcat_context_t> ctxs;
    const bobcat_isa_t candidates[] = {
        BOBCAT_ISA_SCALAR,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX512_GFNI,
        BOBCAT_ISA_NEON,
        BOBCAT_ISA_AUTO,
    };
    for (bobcat_isa_t isa : candidates) {
        bobcat_context_t c{};
        if (bobcat_context_init(&c, sizeof(c), isa, 0u) == BOBCAT_OK) {
            ctxs.push_back(c);
        }
    }
    CHECK(ctxs.size() >= 2u);
    std::printf("  Active ISA contexts tested for bit-exact parity: %zu\n", ctxs.size());

    alignas(64) static uint8_t ws_ref[kLdpcWorkspaceBytes];
    alignas(64) static uint8_t ws_cur[kLdpcWorkspaceBytes];

    bobcat_verify_policy_t pol_cell{};
    CHECK(bobcat_verify_policy_init(&pol_cell, sizeof(pol_cell)) == BOBCAT_OK);
    pol_cell.tail_mode      = BOBCAT_TAIL_CELL;
    pol_cell.looks          = 2u;
    pol_cell.odds_bits      = 4u;

    bobcat_verify_policy_t pol_analytic = pol_cell;
    pol_analytic.tail_mode      = BOBCAT_TAIL_ANALYTIC;
    pol_analytic.calibration_id = 0u;

    int16_t ref_llrs[128];
    for (int i = 0; i < 128; ++i) ref_llrs[i] = 1024;

    SplitMix64 rng(0xD1FF222026ULL);

    for (uint32_t gid = 1u; gid <= 22u; ++gid) {
        const LdpcProfileSpec *spec = get_profile_spec(gid);
        CHECK(spec != nullptr);
        const size_t u_bytes = (spec->u_bits + 7u) >> 3u;
        const size_t n_bytes = (spec->n_wire + 7u) >> 3u;

#if defined(BOBCAT_SANITIZER_ACTIVE)
        const uint32_t num_trials = (spec->n_wire > 2048u || spec->max_order >= 3u) ? 2u : 4u;
#else
        const bool deep_parity = (std::getenv("BOBCAT_DEEP_DIFF") != nullptr);
        const uint32_t num_trials = deep_parity
            ? ((spec->n_wire > 2048u) ? 4u : 12u)
            : ((spec->n_wire > 2048u || spec->max_order >= 3u) ? 4u : 12u);
#endif
        for (uint32_t t = 0u; t < num_trials; ++t) {
            std::vector<uint8_t> msg(u_bytes, 0u);
            for (size_t j = 0u; j < u_bytes; ++j) msg[j] = static_cast<uint8_t>(rng.next());
            if ((spec->u_bits & 7u) != 0u) {
                msg.back() &= static_cast<uint8_t>(0xFFu << (8u - (spec->u_bits & 7u)));
            }

            bobcat_ldpc_hf_params_t p{};
            p.struct_bytes = sizeof(p);
            p.abi_version  = BOBCAT_ABI_VERSION;
            p.graph        = gid;
            p.iterations   = 25u;
            p.order        = spec->max_order;
            p.fold_crc     = 0u;

            std::vector<uint8_t> cw_ref(n_bytes, 0u);
            CHECK(bobcat_ldpc_hf_encode(&ctxs[0], &p, { msg.data(), u_bytes }, { ws_ref, sizeof(ws_ref) }, { cw_ref.data(), n_bytes }) == BOBCAT_OK);

            // Mix clean, noisy-OSD-rescue, extreme +-32767 (exercises 18-bit lut_top!), and pure-noise rejected frames
            std::vector<int16_t> llrs(spec->n_wire);
            for (uint32_t i = 0u; i < spec->n_wire; ++i) {
                const uint32_t b = get_bit_msb(cw_ref.data(), i);
                if ((t % 4u) == 0u) {
                    // Extreme 32767 saturation + 3 flipped bits
                    llrs[i] = (b != 0u) ? int16_t{-32767} : int16_t{32767};
                    if (i < 3u) llrs[i] = static_cast<int16_t>(-llrs[i]);
                } else if ((t % 4u) == 3u) {
                    // Pure null noise (exercises rejection parity)
                    llrs[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 601ULL) - 300);
                } else {
                    // Noisy waterfall SNR
                    double z0 = 0.0, z1 = 0.0;
                    box_muller_pair(rng, &z0, &z1);
                    const double tx = (b == 0u) ? 1.0 : -1.0;
                    llrs[i] = clamp_q8_llr((tx + 0.72 * z0) * 900.0);
                }
            }

            bobcat_verify_policy_t cur_pol_cell = pol_cell;
            cur_pol_cell.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
                bobcat::verify::make_ldpc_hf_cell_tag(p), &cur_pol_cell);
            CHECK(cur_pol_cell.calibration_id != 0u);
            const bobcat_verify_policy_t *use_pol = ((t & 1u) == 0u) ? &cur_pol_cell : &pol_analytic;
            bobcat_rx_t rx = {
                use_pol,
                { llrs.data(), spec->n_wire, 16u, 0u },
                (spec->require_sync != 0u)
                    ? bobcat_llr_t{ ref_llrs, 128u, 16u, 0u }
                    : bobcat_llr_t{ nullptr, 0u, 0u, 0u }
            };

            std::vector<uint8_t> dec_ref(u_bytes, 0xCCu);
            bobcat_result_t rep_ref{};
            std::memset(&rep_ref, 0xCC, sizeof(rep_ref));
            const bobcat_status_t st_ref = bobcat_ldpc_hf_decode(
                &ctxs[0], &p, &rx, { ws_ref, sizeof(ws_ref) }, { dec_ref.data(), u_bytes }, &rep_ref);

            for (size_t ci = 1u; ci < ctxs.size(); ++ci) {
                std::vector<uint8_t> cw_cur(n_bytes, 0u);
                CHECK(bobcat_ldpc_hf_encode(&ctxs[ci], &p, { msg.data(), u_bytes }, { ws_cur, sizeof(ws_cur) }, { cw_cur.data(), n_bytes }) == BOBCAT_OK);
                CHECK(cw_cur == cw_ref);

                std::vector<uint8_t> dec_cur(u_bytes, 0xCCu);
                bobcat_result_t rep_cur{};
                std::memset(&rep_cur, 0xCC, sizeof(rep_cur));
                const bobcat_status_t st_cur = bobcat_ldpc_hf_decode(
                    &ctxs[ci], &p, &rx, { ws_cur, sizeof(ws_cur) }, { dec_cur.data(), u_bytes }, &rep_cur);
                CHECK(st_cur == st_ref);
                CHECK(dec_cur == dec_ref);
                CHECK(std::memcmp(&rep_cur, &rep_ref, sizeof(rep_ref)) == 0);
            }
        }
    }
}

struct AwgnCurvePoint {
    double fer_cand_k;
    double fer_cand_a;
    double fer_ref_k;
    double fer_ref_a;
};

static double find_crossing_db(const std::vector<double> &snrs, const std::vector<double> &fers, double target) {
    // Nonincreasing PAV smoothing + log10 linear interpolation (Section 5.4)
    std::vector<double> y = fers;
    const size_t n = y.size();
    for (size_t i = 1u; i < n; ++i) {
        if (y[i] > y[i - 1u]) {
            // Simple monotonic nonincreasing projection
            size_t j = i;
            while (j > 0u && y[j] > y[j - 1u]) {
                const double avg = 0.5 * (y[j] + y[j - 1u]);
                y[j] = avg;
                y[j - 1u] = avg;
                --j;
            }
        }
    }
    for (size_t i = 1u; i < n; ++i) {
        if (y[i - 1u] >= target && y[i] <= target) {
            const double l0 = std::log10(std::max(y[i - 1u], 1e-7));
            const double l1 = std::log10(std::max(y[i], 1e-7));
            const double lt = std::log10(target);
            if (std::abs(l1 - l0) < 1e-12) return snrs[i];
            const double frac = (lt - l0) / (l1 - l0);
            return snrs[i - 1u] + frac * (snrs[i] - snrs[i - 1u]);
        }
    }
    return (y.back() > target) ? (snrs.back() + 2.0) : snrs.front();
}

// Pure proposal-kernel [K] top-1 recoverability check (without verifier Forney rival-sum erasure gate)
// using the exact active-ISA BP + OSD-q kernel pipeline (Section 5.4: K = proposal recoverability,
// A = verified public bobcat_ldpc_hf_decode delivery including rejections & false accepts).
static bool proposal_kernel_top1_matches(
    uint32_t active_isa,
    const LdpcProfileSpec &spec,
    const ParentGraphInfo &parent,
    const int16_t *llrs_q8,
    uint32_t max_iters,
    uint32_t order,
    const uint8_t *expected_msg,
    size_t u_bytes) {
    const LdpcKernelTable *ltbl = resolve_ldpc_kernel_table(active_isa);
    CHECK(ltbl != nullptr);

    alignas(64) int16_t  var_tot[512] = {};
    alignas(64) uint64_t chan_hard[8] = {};
    alignas(64) uint16_t chan_abs[512] = {};
    alignas(64) int8_t   edge_msg[4096] = {};
    alignas(64) int16_t  row_scratch[64] = {};
    alignas(64) uint8_t  hard_bits[512] = {};
    alignas(64) uint64_t bp_cw[8] = {};

    ltbl->init_var_totals_q8(
        llrs_q8, spec.n_wire, spec.s_sent, parent.k, parent.n, var_tot, chan_hard, chan_abs);

    bool bp_valid = false;
    uint8_t bp_user[32] = {};
    uint32_t best_dis = 0xFFFFFFFFu;
    uint8_t best_user[32] = {};

    auto wire_dis_le64 = [&](const uint64_t *cw4) -> uint32_t {
        uint32_t d = 0u;
        const uint32_t nw = (spec.n_wire + 63u) >> 6u;
        for (uint32_t w = 0u; w < nw; ++w) {
            uint64_t diff = cw4[w] ^ chan_hard[w];
            if (w + 1u == nw && (spec.n_wire & 63u) != 0u) {
                diff &= ((uint64_t{1} << (spec.n_wire & 63u)) - 1ULL);
            }
            while (diff != 0ULL) {
                const uint32_t b = static_cast<uint32_t>(__builtin_ctzll(diff));
                diff &= (diff - 1ULL);
                d += chan_abs[w * 64u + b];
            }
        }
        return d;
    };

    for (uint32_t it = 1u; it <= max_iters; ++it) {
        ltbl->bp_layered_sweep(
            parent.m, parent.row_offsets, parent.check_cols, parent.scale_num, var_tot, edge_msg, row_scratch);
        if (ltbl->slice_and_check_syndrome(
                parent.n, spec.s_sent, parent.k, parent.m, parent.row_offsets, parent.check_cols,
                var_tot, hard_bits, bp_cw) != 0u) {
            if (extract_and_verify_outer(spec, false, bp_cw, bp_user)) {
                bp_valid = true;
                best_dis = wire_dis_le64(bp_cw);
                std::memcpy(best_user, bp_user, u_bytes);
                if (true) {
                    return std::memcmp(best_user, expected_msg, u_bytes) == 0;
                }
                break;
            }
        }
    }

    if (order == 0u) {
        return bp_valid && (std::memcmp(best_user, expected_msg, u_bytes) == 0);
    }

    const uint32_t k_rows = parent.k;
    const uint32_t n_cols = parent.n;
    const uint32_t p_words = (n_cols + 63u) >> 6u;
    alignas(64) uint64_t rows_4w[128u * 4u] = {};
    if (parent.dense_gen_rows != nullptr) {
        for (uint32_t r = 0u; r < k_rows; ++r) {
            for (uint32_t l = 0u; l < p_words; ++l) {
                rows_4w[4u * r + l] = parent.dense_gen_rows[r * p_words + l];
            }
        }
    } else {
        for (uint32_t u = 0u; u < k_rows; ++u) set_bit_le64(rows_4w + 4u * u, u, 1u);
        uint64_t acc0 = 0ULL, acc1 = 0ULL;
        for (uint32_t t = 0u; t < parent.m; ++t) {
            for (uint32_t e = parent.row_offsets[t]; e < parent.row_offsets[t + 1u]; ++e) {
                const uint32_t col = parent.check_cols[e];
                if (col < k_rows) {
                    if (col < 64u) acc0 ^= (uint64_t{1} << col);
                    else           acc1 ^= (uint64_t{1} << (col - 64u));
                }
            }
            const uint32_t pcol = k_rows + t;
            for (uint32_t u = 0u; u < k_rows; ++u) {
                const uint64_t b = (u < 64u) ? ((acc0 >> u) & 1ULL) : ((acc1 >> (u - 64u)) & 1ULL);
                rows_4w[4u * u + (pcol >> 6u)] |= (b << (pcol & 63u));
            }
        }
    }

    uint16_t col_order[256];
    uint64_t keys[256];
    const bool use_pure_chan_mrip = (spec.full_order3 != 0u && order >= 3u);
    for (uint32_t c = 0u; c < n_cols; ++c) {
        uint32_t a = chan_abs[c];
        if (!use_pure_chan_mrip) {
            const int32_t ch_s = (get_bit_le64(chan_hard, c) != 0u)
                ? -static_cast<int32_t>(chan_abs[c])
                :  static_cast<int32_t>(chan_abs[c]);
            const int32_t comb = ch_s + 8 * static_cast<int32_t>(var_tot[c]);
            a = static_cast<uint32_t>(comb < 0 ? -comb : comb);
            if (a > 65535u) a = 65535u;
        }
        keys[c] = (static_cast<uint64_t>(0xFFFFu - a) << 32u) |
                  (static_cast<uint64_t>(0xFFFFu - chan_abs[c]) << 16u) | c;
    }
    for (uint32_t i = 1u; i < n_cols; ++i) {
        const uint64_t kv = keys[i];
        uint32_t j = i;
        while (j > 0u && keys[j - 1u] > kv) { keys[j] = keys[j - 1u]; --j; }
        keys[j] = kv;
    }
    for (uint32_t i = 0u; i < n_cols; ++i) col_order[i] = static_cast<uint16_t>(keys[i] & 0xFFFFu);

    uint16_t piv_cols[128], nonpiv_cols[256];
    const uint32_t k_eff = ltbl->gauss_jordan_rref_256(k_rows, n_cols, col_order, rows_4w, piv_cols, nonpiv_cols);
    for (uint32_t i = 0u, j = k_eff - 1u; i < j; ++i, --j) {
        std::swap(piv_cols[i], piv_cols[j]);
        for (uint32_t l = 0u; l < 4u; ++l) std::swap(rows_4w[4u * i + l], rows_4w[4u * j + l]);
    }

    uint64_t c0_4w[4] = {};
    int32_t base_piv_cost = 0;
    int32_t piv_delta[128];
    for (uint32_t i = 0u; i < k_eff; ++i) {
        const uint16_t pcol = piv_cols[i];
        const uint16_t ch_m = chan_abs[pcol];
        const uint32_t ch_bit = get_bit_le64(chan_hard, pcol);
        const int32_t  ch_s   = (ch_bit != 0u) ? -static_cast<int32_t>(ch_m) : static_cast<int32_t>(ch_m);
        const uint32_t bp_bit = use_pure_chan_mrip ? ch_bit : (((ch_s + 8 * static_cast<int32_t>(var_tot[pcol])) < 0) ? 1u : 0u);
        if (bp_bit != 0u) {
            for (uint32_t l = 0u; l < 4u; ++l) c0_4w[l] ^= rows_4w[4u * i + l];
        }
        if (bp_bit == ch_bit) { piv_delta[i] = static_cast<int32_t>(ch_m); }
        else { base_piv_cost += static_cast<int32_t>(ch_m); piv_delta[i] = -static_cast<int32_t>(ch_m); }
    }

    const uint32_t m_np = n_cols - k_eff;
    const uint32_t nw   = (m_np == 0u) ? 1u : ((m_np + 63u) >> 6u);
    uint64_t d0_4w[4] = { c0_4w[0] ^ chan_hard[0], c0_4w[1] ^ chan_hard[1], c0_4w[2] ^ chan_hard[2], c0_4w[3] ^ chan_hard[3] };
    uint64_t d0_np[3] = {};
    for (uint32_t b = 0u; b < m_np; ++b) {
        if (get_bit_le64(d0_4w, nonpiv_cols[b]) != 0u) d0_np[b >> 6u] |= (uint64_t{1} << (b & 63u));
    }

    alignas(64) uint64_t g_np[3u * 256u] = {};
    alignas(64) uint8_t lut_lo[48u * 16u], lut_mid[48u * 16u], lut_top[48u * 16u], xp[128];
    ltbl->osd_prep_gnp_luts(rows_4w, k_eff, nonpiv_cols, m_np, chan_abs, g_np, lut_lo, lut_mid, lut_top);

    alignas(64) uint64_t bw[48] = {};
    alignas(64) uint32_t bp[16] = {}, bm[16] = {}, od[16] = {};
    uint32_t slot = 0u;

    auto consider_cw = [&](uint32_t dis, uint32_t meta) {
        if (dis >= best_dis) return;
        const uint32_t wt = meta & 0xFFu;
        uint64_t cw4[4] = { c0_4w[0], c0_4w[1], c0_4w[2], c0_4w[3] };
        for (uint32_t f = 0u; f < wt; ++f) {
            const uint64_t *gr = rows_4w + 4u * ((meta >> (8u * (f + 1u))) & 0xFFu);
            cw4[0] ^= gr[0]; cw4[1] ^= gr[1]; cw4[2] ^= gr[2]; cw4[3] ^= gr[3];
        }
        uint8_t ub[32] = {};
        if (extract_and_verify_outer(spec, false, cw4, ub)) {
            best_dis = dis;
            std::memcpy(best_user, ub, u_bytes);
        }
    };

    auto push_one = [&](uint64_t n0, uint64_t n1, uint64_t n2, uint32_t pc, uint32_t meta) {
        bw[slot] = n0;
        if (nw >= 2u) bw[16u + slot] = n1;
        if (nw >= 3u) bw[32u + slot] = n2;
        bp[slot] = pc;
        bm[slot] = meta;
        if (++slot == 16u) {
            ltbl->tep_score_batch16(bw, nw, lut_lo, lut_mid, lut_top, bp, xp, od);
            for (uint32_t c = 0u; c < 16u; ++c) consider_cw(od[c], bm[c]);
            slot = 0u;
        }
    };

    push_one(d0_np[0], d0_np[1], d0_np[2], static_cast<uint32_t>(base_piv_cost), 0u);
    for (uint32_t i = 0u; i < k_eff; ++i) {
        push_one(d0_np[0] ^ g_np[i], d0_np[1] ^ g_np[256u + i], d0_np[2] ^ g_np[512u + i],
                 static_cast<uint32_t>(base_piv_cost + piv_delta[i]), 1u | (i << 8u));
    }
    OsdFeedArgs fa{nullptr, g_np, piv_delta, lut_lo, lut_mid, lut_top, bw, bp, bm, od, xp, 0, 0, 0, nw, best_dis};
    if (order >= 2u) {
        for (uint32_t j = 1u; j < k_eff; ++j) {
            const uint64_t np_j[3] = { d0_np[0] ^ g_np[j], d0_np[1] ^ g_np[256u + j], d0_np[2] ^ g_np[512u + j] };
            fa.np_base = np_j; fa.cost_base = base_piv_cost + piv_delta[j]; fa.meta_base = 2u | (j << 16u); fa.j_len = j;
            uint32_t ic = 0u;
            while (ic < j) {
                fa.worst_u32 = (best_dis > 0u) ? (best_dis - 1u) : 0u;
                if (ltbl->osd_feed_prefix(&fa, &ic, &slot) != 0u) {
                    for (uint32_t c = 0u; c < 16u; ++c) consider_cw(od[c], bm[c]);
                }
            }
        }
    }
    if (order >= 3u) {
        const uint32_t m3 = (spec.full_order3 != 0u || k_eff < 32u) ? k_eff : 32u;
        for (uint32_t l = 2u; l < m3; ++l) {
            const uint64_t n0 = d0_np[0] ^ g_np[l], n1 = d0_np[1] ^ g_np[256u + l], n2 = d0_np[2] ^ g_np[512u + l];
            const int32_t cl = base_piv_cost + piv_delta[l];
            for (uint32_t j = 1u; j < l; ++j) {
                const uint64_t np_lj[3] = { n0 ^ g_np[j], n1 ^ g_np[256u + j], n2 ^ g_np[512u + j] };
                fa.np_base = np_lj; fa.cost_base = cl + piv_delta[j]; fa.meta_base = 3u | (l << 24u) | (j << 16u); fa.j_len = j;
                uint32_t ic = 0u;
                while (ic < j) {
                    fa.worst_u32 = (best_dis > 0u) ? (best_dis - 1u) : 0u;
                    if (ltbl->osd_feed_prefix(&fa, &ic, &slot) != 0u) {
                        for (uint32_t c = 0u; c < 16u; ++c) consider_cw(od[c], bm[c]);
                    }
                }
            }
        }
    }
    if (slot > 0u) {
        for (uint32_t c = slot; c < 16u; ++c) { bw[c] = bw[16u+c] = bw[32u+c] = 0ULL; bp[c] = 0u; }
        ltbl->tep_score_batch16(bw, nw, lut_lo, lut_mid, lut_top, bp, xp, od);
        for (uint32_t c = 0u; c < slot; ++c) consider_cw(od[c], bm[c]);
    }
    return (best_dis != 0xFFFFFFFFu) && (std::memcmp(best_user, expected_msg, u_bytes) == 0);
}

static void eval_ldpc_frame_range(
    const bobcat_context_t *ctx,
    uint32_t graph_id,
    uint32_t cand_order,
    bool ref_is_flooding,
    double ebn0_db,
    uint32_t f_beg,
    uint32_t f_end,
    uint64_t seed_base,
    uint8_t *ws,
    uint32_t *out_ck,
    uint32_t *out_ca,
    uint32_t *out_rk,
    uint32_t *out_ra) {
    const LdpcProfileSpec *spec = get_profile_spec(graph_id);
    CHECK(spec != nullptr);
    ParentGraphInfo pg{};
    CHECK(get_parent_graph(spec->parent_id, &pg));

    const double rate = static_cast<double>(spec->u_bits) / static_cast<double>(spec->n_wire);
    const double esn0 = std::pow(10.0, ebn0_db / 10.0) * rate;
    const double sigma = std::sqrt(1.0 / (2.0 * esn0));
    const double llr_mult_q8 = (2.0 / (sigma * sigma)) / std::log(2.0) * 256.0;

    const double ref_esn0 = std::pow(10.0, 3.0 / 10.0);
    const double ref_sigma = std::sqrt(1.0 / (2.0 * ref_esn0));
    const double ref_mult_q8 = (2.0 / (ref_sigma * ref_sigma)) / std::log(2.0) * 256.0;

    bobcat_verify_policy_t pol_a2{};
    CHECK(bobcat_verify_policy_init(&pol_a2, sizeof(pol_a2)) == BOBCAT_OK);
    pol_a2.tail_mode      = BOBCAT_TAIL_ANALYTIC;
    pol_a2.calibration_id = 0u;
    pol_a2.looks          = 2u;
    pol_a2.odds_bits      = 4u;

    bobcat_verify_policy_t pol_a1 = pol_a2;
    pol_a1.looks = 1u;

    const size_t u_bytes = (spec->u_bits + 7u) >> 3u;
    const size_t n_bytes = (spec->n_wire + 7u) >> 3u;
    uint8_t msg[32] = {};
    uint8_t cw[64] = {};
    uint8_t dec[32] = {};
    int16_t llrs[512];
    int16_t ref_llrs[128];

    bobcat_ldpc_hf_params_t p_cand{};
    p_cand.struct_bytes = sizeof(p_cand);
    p_cand.abi_version  = BOBCAT_ABI_VERSION;
    p_cand.graph        = graph_id;
    p_cand.iterations   = 25u;
    p_cand.order        = cand_order;

    bobcat_ldpc_hf_params_t p_bp = p_cand;
    p_bp.order = 0u;

    uint32_t err_cand_k = 0u, err_cand_a = 0u, err_ref_k = 0u, err_ref_a = 0u;
    for (uint32_t f = f_beg; f < f_end; ++f) {
        SplitMix64 rng(seed_base ^ (static_cast<uint64_t>(f) * 0x9e3779b97f4a7c15ULL));
        for (size_t j = 0u; j < u_bytes; ++j) msg[j] = static_cast<uint8_t>(rng.next());
        { bool any_nz = false; for (size_t j = 0u; j < u_bytes; ++j) if (msg[j] != 0u) any_nz = true; if (!any_nz) msg[0] = 0x80u; }
        if ((spec->u_bits & 7u) != 0u) {
            msg[u_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - (spec->u_bits & 7u)));
        }
        CHECK(bobcat_ldpc_hf_encode(ctx, &p_cand, { msg, u_bytes }, { ws, kLdpcWorkspaceBytes }, { cw, n_bytes }) == BOBCAT_OK);

        double z0 = 0.0, z1 = 0.0;
        for (uint32_t i = 0u; i < spec->n_wire; ++i) {
            if ((i & 1u) == 0u) box_muller_pair(rng, &z0, &z1);
            const double n_val = ((i & 1u) == 0u) ? z0 : z1;
            const double tx = (get_bit_msb(cw, i) == 0u) ? 1.0 : -1.0;
            llrs[i] = clamp_q8_llr((tx + sigma * n_val) * llr_mult_q8);
        }
        for (uint32_t r = 0u; r < 128u; r += 2u) {
            box_muller_pair(rng, &z0, &z1);
            ref_llrs[r + 0u] = clamp_q8_llr((1.0 + ref_sigma * z0) * ref_mult_q8);
            ref_llrs[r + 1u] = clamp_q8_llr((1.0 + ref_sigma * z1) * ref_mult_q8);
        }

        bobcat_result_t rep{};
        bobcat_rx_t rx_ca = { &pol_a2, { llrs, spec->n_wire, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
        if (bobcat_ldpc_hf_decode(ctx, &p_cand, &rx_ca, { ws, kLdpcWorkspaceBytes }, { dec, u_bytes }, &rep) != BOBCAT_OK ||
            std::memcmp(dec, msg, u_bytes) != 0) {
            ++err_cand_a;
            if (!proposal_kernel_top1_matches(ctx->active_isa, *spec, pg, llrs, 25u, cand_order, msg, u_bytes)) {
                ++err_cand_k;
            }
        }

        if (ref_is_flooding) {
            uint8_t fdec[32] = {};
            const bool f_ok = flooding_bp_oracle_decode(*spec, pg, llrs, 25u, fdec) &&
                              (std::memcmp(fdec, msg, u_bytes) == 0);
            if (!f_ok) {
                ++err_ref_k;
                ++err_ref_a;
            } else {
                uint8_t fcw[64] = {};
                CHECK(bobcat_ldpc_hf_encode(ctx, &p_bp, { fdec, u_bytes }, { ws, kLdpcWorkspaceBytes }, { fcw, n_bytes }) == BOBCAT_OK);
                int64_t ref_sum_q16 = 0;
                for (int r = 0; r < 128; ++r) {
                    const int32_t el = ref_llrs[r];
                    const uint32_t m = static_cast<uint32_t>(el < 0 ? -el : el);
                    ref_sum_q16 += int64_t{65536} - static_cast<int64_t>(std::ceil(65536.0 * std::log2(1.0 + std::pow(2.0, -double(m) / 256.0))));
                    if (el < 0) ref_sum_q16 -= static_cast<int64_t>(m) * 256;
                }
                int64_t cw_lo_q16 = -static_cast<int64_t>(spec->u_bits) * 65536;
                for (uint32_t i = 0u; i < spec->n_wire; ++i) {
                    const int32_t el = llrs[i];
                    const uint32_t m = static_cast<uint32_t>(el < 0 ? -el : el);
                    cw_lo_q16 += int64_t{65536} - static_cast<int64_t>(std::ceil(65536.0 * std::log2(1.0 + std::pow(2.0, -double(m) / 256.0))));
                    const uint32_t b = get_bit_msb(fcw, i);
                    if ((b == 0u && el < 0) || (b != 0u && el > 0)) cw_lo_q16 -= static_cast<int64_t>(m) * 256;
                }
                if (ref_sum_q16 < 0 || (ref_sum_q16 + cw_lo_q16) < int64_t{20} * 65536) {
                    ++err_ref_a;
                }
            }
        } else {
            bobcat_rx_t rx_ra = { &pol_a1, { llrs, spec->n_wire, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
            if (bobcat_ldpc_hf_decode(ctx, &p_bp, &rx_ra, { ws, kLdpcWorkspaceBytes }, { dec, u_bytes }, &rep) != BOBCAT_OK ||
                std::memcmp(dec, msg, u_bytes) != 0) {
                ++err_ref_a;
                if (!proposal_kernel_top1_matches(ctx->active_isa, *spec, pg, llrs, 25u, 0u, msg, u_bytes)) {
                    ++err_ref_k;
                }
            }
        }
    }
    *out_ck = err_cand_k;
    *out_ca = err_cand_a;
    *out_rk = err_ref_k;
    *out_ra = err_ref_a;
}

static void verify_section_5_4_awgn_sensitivity_gates() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    struct GateCell {
        const char *name;
        uint32_t graph_id;
        uint32_t order;
        bool ref_flooding;
        double snr_min;
        double snr_max;
        double min_k_gain;
        double min_a_gain;
        double max_k_ceil;
    };

    const GateCell cells[] = {
        { "FT8 rescue(3) vs ft8_lib BP",   BOBCAT_LDPC_FT8,       3u, true,  1.25, 5.25, 0.50, 0.50, 99.0 },
        { "MSK80 rescue(3) vs matched BP", BOBCAT_LDPC_MSK80,     3u, false, 2.00, 6.00, 0.30, 0.20, 99.0 },
        { "MSK90 rescue(3) vs matched BP", BOBCAT_LDPC_MSK90,     3u, false, 2.50, 6.50, 0.30, 0.20, 99.0 },
        { "FST101 rescue(3) vs matched BP",BOBCAT_LDPC_FST101,    3u, false, 1.25, 5.25, 0.30, 0.20, 99.0 },
        { "FST74 rescue(3) vs matched BP", BOBCAT_LDPC_FST74,     3u, false, 1.50, 5.50, 0.30, 0.20, 99.0 },
        { "TC128 BP+OSD-3 vs flooding BP", BOBCAT_LDPC_TC128,     3u, true,  1.00, 5.50, 1.00, 0.70, 2.35 },
        { "TC256 rescue(2) vs matched BP", BOBCAT_LDPC_TC256,     2u, false, 1.50, 5.50, 0.30, 0.20, 99.0 },
        { "HRA56 rescue(2) vs BP",         BOBCAT_LDPC_HRA56,     2u, false, 2.00, 6.50, 0.15, 0.10, 99.0 },
        { "HRA112 rescue(2) vs BP",        BOBCAT_LDPC_HRA112,    2u, false, 1.75, 5.75, 0.15, 0.10, 99.0 },
        { "C2_128_256 rescue(2) vs BP",    BOBCAT_LDPC_C2_128_256,2u, false, 1.50, 5.50, 0.15, 0.10, 99.0 },
        { "DATAC0 rescue(2) vs BP",        BOBCAT_LDPC_DATAC0,    2u, false, 1.75, 5.75, 0.15, 0.10, 99.0 },
    };

    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned nth = (hw == 0u) ? 4u : ((hw > 16u) ? 16u : hw);
    static constexpr uint32_t kFrameBatch = 16u;

    for (const GateCell &gc : cells) {
        std::vector<double> snrs, fk_c, fa_c, fk_r, fa_r;
        const bool deep_diff = (std::getenv("BOBCAT_DEEP_DIFF") != nullptr);
#if defined(BOBCAT_SANITIZER_ACTIVE)
        if (!deep_diff && gc.graph_id != BOBCAT_LDPC_FT8 &&
            gc.graph_id != BOBCAT_LDPC_TC128 && gc.graph_id != BOBCAT_LDPC_DATAC0) {
            continue;
        }
        const double step_db = (gc.graph_id == BOBCAT_LDPC_TC128) ? 0.25 : 0.50;
        const bool is_san_mode = true;
#else
        const double step_db = deep_diff ? 0.25 : ((gc.graph_id == BOBCAT_LDPC_TC128) ? 0.25 : 0.50);
        const bool is_san_mode = false;
#endif
        for (double db = gc.snr_min; db <= gc.snr_max + 1e-9; db += step_db) {
            snrs.push_back(db);
        }
        const size_t n_pts = snrs.size();
        // R2-P2-02: 100% deterministic, thread-schedule-independent frame count per (graph, SNR) point
        // (BOBCAT_DEEP_DIFF=1 runs the full uniform 1500/800 deep sweep across all points).
        struct BatchJob { size_t pi; uint32_t f_beg; uint32_t f_end; };
        std::vector<BatchJob> jobs;
        for (size_t pi = 0u; pi < n_pts; ++pi) {
            const double db = snrs[pi];
            uint32_t pt_frames = 0u;
            if (is_san_mode) {
                pt_frames = (gc.graph_id == BOBCAT_LDPC_TC128)
                    ? ((db < 2.00 - 1e-9) ? 80u : 320u)
                    : ((db < gc.snr_min + 1.00 - 1e-9) ? 80u : 200u);
            } else if (deep_diff) {
                pt_frames = (gc.graph_id == BOBCAT_LDPC_TC128) ? 1500u : 800u;
            } else if (gc.graph_id == BOBCAT_LDPC_TC128) {
                pt_frames = (db < 2.00 - 1e-9) ? 128u : 1500u;
            } else {
                pt_frames = (db < gc.snr_min + 1.00 - 1e-9) ? 128u : 360u;
            }
            for (uint32_t fb = 0u; fb < pt_frames; fb += kFrameBatch) {
                jobs.push_back({ pi, fb, std::min<uint32_t>(pt_frames, fb + kFrameBatch) });
            }
        }
        const size_t total_jobs = jobs.size();

        std::vector<std::atomic<uint32_t>> pt_f(n_pts), pt_ck(n_pts), pt_ca(n_pts), pt_rk(n_pts), pt_ra(n_pts);
        for (size_t pi = 0u; pi < n_pts; ++pi) {
            pt_f[pi].store(0u);
            pt_ck[pi].store(0u);
            pt_ca[pi].store(0u);
            pt_rk[pi].store(0u);
            pt_ra[pi].store(0u);
        }
        std::atomic<size_t> next_job{0u};
        std::vector<std::thread> workers;
        workers.reserve(nth);
        for (unsigned tid = 0u; tid < nth; ++tid) {
            workers.emplace_back([&]() {
                std::vector<uint8_t> raw_ws(kLdpcWorkspaceBytes + 64u);
                uint8_t *tws = reinterpret_cast<uint8_t *>(
                    (reinterpret_cast<uintptr_t>(raw_ws.data()) + 63u) & ~uintptr_t{63u});
                for (;;) {
                    const size_t jid = next_job.fetch_add(1u, std::memory_order_relaxed);
                    if (jid >= total_jobs) break;
                    const size_t pi = jobs[jid].pi;
                    const uint32_t f_beg = jobs[jid].f_beg;
                    const uint32_t f_end = jobs[jid].f_end;
                    const double db = snrs[pi];
                    const uint64_t seed = 0x54000000ULL ^
                        (static_cast<uint64_t>(gc.graph_id) << 20u) ^
                        static_cast<uint64_t>(std::nearbyint(db * 100.0));
                    uint32_t ck = 0u, ca = 0u, rk = 0u, ra = 0u;
                    eval_ldpc_frame_range(&ctx, gc.graph_id, gc.order, gc.ref_flooding, db,
                                          f_beg, f_end, seed, tws, &ck, &ca, &rk, &ra);
                    pt_f[pi].fetch_add(f_end - f_beg, std::memory_order_relaxed);
                    pt_ck[pi].fetch_add(ck, std::memory_order_relaxed);
                    pt_ca[pi].fetch_add(ca, std::memory_order_relaxed);
                    pt_rk[pi].fetch_add(rk, std::memory_order_relaxed);
                    pt_ra[pi].fetch_add(ra, std::memory_order_relaxed);
                }
            });
        }
        for (auto &th : workers) th.join();

        for (size_t pi = 0u; pi < n_pts; ++pi) {
            const double denom = static_cast<double>(std::max<uint32_t>(1u, pt_f[pi].load()));
            fk_c.push_back(static_cast<double>(pt_ck[pi].load()) / denom);
            fa_c.push_back(static_cast<double>(pt_ca[pi].load()) / denom);
            fk_r.push_back(static_cast<double>(pt_rk[pi].load()) / denom);
            fa_r.push_back(static_cast<double>(pt_ra[pi].load()) / denom);
        }
        const double xk_c = find_crossing_db(snrs, fk_c, 0.01);
        const double xa_c = find_crossing_db(snrs, fa_c, 0.01);
        const double xk_r = find_crossing_db(snrs, fk_r, 0.01);
        const double xa_r = find_crossing_db(snrs, fa_r, 0.01);
        const double k_gain = xk_r - xk_c;
        const double a_gain = xa_r - xa_c;

        std::printf("  %-30s @ FER=0.01: ref K/A = %.2f / %.2f dB, cand K/A = %.2f / %.2f dB -> K_gain = +%.2f dB (>= %.2f), A_gain = +%.2f dB (>= %.2f)\n",
                    gc.name, xk_r, xa_c + a_gain, xk_c, xa_c, k_gain, gc.min_k_gain, a_gain, gc.min_a_gain);
        CHECK(xk_c <= gc.max_k_ceil);
        CHECK(k_gain >= gc.min_k_gain);
        CHECK(a_gain >= gc.min_a_gain);
    }
}

static void verify_section_5_4_row5_large_bp_zero_delta() {
    bobcat_context_t ctx_auto{}, ctx_scal{};
    CHECK(bobcat_context_init(&ctx_auto, sizeof(ctx_auto), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_context_init(&ctx_scal, sizeof(ctx_scal), BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
    alignas(64) static uint8_t ws_a[kLdpcWorkspaceBytes];
    alignas(64) static uint8_t ws_s[kLdpcWorkspaceBytes];

    const uint32_t row5_ids[] = {
        BOBCAT_LDPC_TC512,
        BOBCAT_LDPC_C2_256_512,
        BOBCAT_LDPC_HRAB396,
        BOBCAT_LDPC_H2064_516,
        BOBCAT_LDPC_C2_1024_2048,
        BOBCAT_LDPC_C2_4096_8192,
        BOBCAT_LDPC_DATAC1,
        BOBCAT_LDPC_DATAC3,
        BOBCAT_LDPC_DATAC4,
        BOBCAT_LDPC_DATAC13,
        BOBCAT_LDPC_C2_2020
    };

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode      = BOBCAT_TAIL_CELL;
    pol.looks          = 1u;
    pol.odds_bits      = 4u;

    for (uint32_t gid : row5_ids) {
        const auto *rec_r5 = bobcat::verify::find_calibrated_cell_record(
            bobcat::verify::make_ldpc_hf_cell_tag(gid, 25u, 0u, 0u),
            BOBCAT_MODEL_SIGN, pol.fa_bits, pol.odds_bits, pol.looks);
        CHECK(rec_r5 != nullptr);
        const LdpcProfileSpec *spec = get_profile_spec(gid);
        CHECK(spec != nullptr);
        const size_t u_bytes = (spec->u_bits + 7u) >> 3u;
        const size_t n_bytes = (spec->n_wire + 7u) >> 3u;
        const double rate = static_cast<double>(spec->u_bits) / static_cast<double>(spec->n_wire);
        const double ebn0_db = (rate > 0.70) ? 3.50 : 2.00;
        const double esn0 = std::pow(10.0, ebn0_db / 10.0) * rate;
        const uint32_t true_es_q20 = static_cast<uint32_t>(std::floor(esn0 * 1048576.0));
        bobcat::verify::set_policy_es_n0_q20(&pol, true_es_q20 > 0u ? true_es_q20 : 1u);
        if (true_es_q20 >= rec_r5->min_es_n0_q20) {
            pol.tail_mode = BOBCAT_TAIL_CELL;
            pol.calibration_id = rec_r5->calibration_id;
        } else {
            pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
            pol.calibration_id = 0u;
        }
        const double sigma = std::sqrt(1.0 / (2.0 * esn0));
        const double llr_mult_q8 = (2.0 / (sigma * sigma)) / std::log(2.0) * 256.0;

        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = gid;
        p.iterations   = 25u;
        p.order        = 0u;

        std::vector<uint8_t> msg(u_bytes), cw(n_bytes), dec_a(u_bytes), dec_s(u_bytes);
        std::vector<int16_t> llrs(spec->n_wire);
        int16_t ref_llrs[128];
        for (int r = 0; r < 128; ++r) ref_llrs[r] = 1024;

        const uint32_t trials = (spec->n_wire >= 4096u) ? 24u : 64u;
        for (uint32_t f = 0u; f < trials; ++f) {
            SplitMix64 rng(0x54050000ULL ^ (static_cast<uint64_t>(gid) << 16u) ^ f);
            for (size_t j = 0u; j < u_bytes; ++j) msg[j] = static_cast<uint8_t>(rng.next());
            if ((spec->u_bits & 7u) != 0u) {
                msg[u_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - (spec->u_bits & 7u)));
            }
            CHECK(bobcat_ldpc_hf_encode(&ctx_auto, &p, { msg.data(), u_bytes }, { ws_a, sizeof(ws_a) }, { cw.data(), n_bytes }) == BOBCAT_OK);
            double z0 = 0.0, z1 = 0.0;
            for (uint32_t i = 0u; i < spec->n_wire; ++i) {
                if ((i & 1u) == 0u) box_muller_pair(rng, &z0, &z1);
                const double nv = ((i & 1u) == 0u) ? z0 : z1;
                const double tx = (get_bit_msb(cw.data(), i) == 0u) ? 1.0 : -1.0;
                llrs[i] = clamp_q8_llr((tx + sigma * nv) * llr_mult_q8);
            }
            bobcat_rx_t rx = { &pol, { llrs.data(), spec->n_wire, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
            std::fill(dec_a.begin(), dec_a.end(), 0xAAu);
            std::fill(dec_s.begin(), dec_s.end(), 0xAAu);
            bobcat_result_t rep_a{}, rep_s{};
            std::memset(&rep_a, 0xAA, sizeof(rep_a));
            std::memset(&rep_s, 0xAA, sizeof(rep_s));
            const bobcat_status_t st_a = bobcat_ldpc_hf_decode(&ctx_auto, &p, &rx, { ws_a, sizeof(ws_a) }, { dec_a.data(), u_bytes }, &rep_a);
            const bobcat_status_t st_s = bobcat_ldpc_hf_decode(&ctx_scal, &p, &rx, { ws_s, sizeof(ws_s) }, { dec_s.data(), u_bytes }, &rep_s);
            CHECK(st_a == st_s);
            CHECK(dec_a == dec_s);
            CHECK(std::memcmp(&rep_a, &rep_s, sizeof(rep_a)) == 0);
        }
    }
}


static void verify_tc128_order3_8basis_regression() {
    static const int16_t kTc128Llrs[128] = { -2300, 2143, -2959, 1663, 1436, -385, -1415, -1703, 117, 723, -224, -420, -2082, -586, 505, 1888, 1146, 1667, 1100, -1580, 1021, -2968, -288, 2157, 27, -1649, 2065, -2516, -728, 320, -2762, 2334, -276, -1189, 1058, 1936, 1277, 2665, -667, -567, 3447, -300, -170, 1440, -1747, 1686, -225, -2203, 3105, 1649, 2254, -2829, -623, -1472, -936, -1140, -151, -1980, 14, -493, 2056, 418, -2095, -142, 1322, -1403, 170, 570, -488, 2496, -780, 2016, -684, -1641, -1515, -1210, 797, 323, -2831, 1288, 1781, -733, 321, 892, 2654, -698, 2583, 1149, 1374, -415, -68, 2725, 1075, 310, -821, -1073, -3, 2781, -1383, -1401, -1483, 1880, 1767, 3245, -182, 572, 1523, 2349, -1912, -1253, 2653, -3245, -200, 919, 3340, 1602, -1399, 1668, 444, -2531, 838, 1664, 233, -147, -1780, 1469, 3200, -1176 };
    static const uint8_t kExpPayload[8] = { 0xa5u, 0x3cu, 0x96u, 0x5au, 0xc3u, 0x69u, 0x1fu, 0xe2u };
    static const uint8_t kExpCw[16] = {
        0xa5u, 0x3cu, 0x96u, 0x5au, 0xc3u, 0x69u, 0x1fu, 0xe2u,
        0xdau, 0x7au, 0x44u, 0x41u, 0x38u, 0x0du, 0x09u, 0x19u
    };

    int16_t ref64[64];
    for (int i = 0; i < 64; ++i) ref64[i] = 150;

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.looks = 2u;
    pol.odds_bits = 4u;
    pol.log_h0_h1_q16 = 1376474;

    bobcat_ldpc_hf_params_t ptc{ sizeof(ptc), BOBCAT_ABI_VERSION, BOBCAT_LDPC_TC128, 25u, 3u, 0u, { 0u, 0u } };
    size_t ws_bytes = 0u;
    CHECK(bobcat_ldpc_hf_workspace_bytes(&ptc, &ws_bytes) == BOBCAT_OK);
    alignas(64) static uint8_t ws_tc[524288];
    CHECK(ws_bytes <= sizeof(ws_tc));

    static const uint32_t kSels[8] = {
        BOBCAT_ISA_AUTO, BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI, BOBCAT_ISA_AVX512, BOBCAT_ISA_AVX512_GFNI, BOBCAT_ISA_NEON
    };
    uint32_t tested = 0u;
    for (uint32_t sel : kSels) {
        bobcat_context_t ctx{};
        const bobcat_status_t st_i = bobcat_context_init(
            &ctx, sizeof(ctx), static_cast<bobcat_isa_t>(sel), 0u);
        if (st_i == BOBCAT_ERR_UNSUPPORTED_ISA) continue;
        CHECK(st_i == BOBCAT_OK);
        ++tested;

        uint8_t cw[16]{};
        std::memset(ws_tc, 0xA5, ws_bytes);
        CHECK(bobcat_ldpc_hf_encode(&ctx, &ptc, { kExpPayload, 8u }, { ws_tc, ws_bytes }, { cw, 16u }) == BOBCAT_OK);
        CHECK(std::memcmp(cw, kExpCw, 16u) == 0);

        bobcat_rx_t rx{ &pol, { kTc128Llrs, 128u, 16u, 0u }, { ref64, 64u, 16u, 0u } };
        uint8_t dec[8];
        std::memset(dec, 0x5A, sizeof(dec));
        bobcat_result_t rep{};
        std::memset(&rep, 0x5A, sizeof(rep));
        std::memset(ws_tc, 0xA5, ws_bytes);
        const bobcat_status_t st = bobcat_ldpc_hf_decode(&ctx, &ptc, &rx, { ws_tc, ws_bytes }, { dec, 8u }, &rep);
        CHECK(st == BOBCAT_OK);
        CHECK(rep.verify.accepted == 1u);
        CHECK(rep.verify.log_post_ratio == 267909);
        CHECK(std::memcmp(dec, kExpPayload, 8u) == 0);
    }
    CHECK(tested >= 2u);
}

} // namespace

int main() {
    std::printf("[test_ldpc_differential] Verifying 7-ISA bit-exact parity across all 22 LDPC profiles...\n");
    verify_cross_isa_bit_exact_parity();

    std::printf("[test_ldpc_differential] Verifying Section 5.4 AWGN @ FER=0.01 sensitivity gains & ceilings...\n");
    verify_section_5_4_awgn_sensitivity_gates();
    std::printf("[test_ldpc_differential] Verifying Section 5.4 Row 5 (TC512 & IDs 12..16, 18..22) 0 per-frame delta vs Scalar...\n");
    verify_section_5_4_row5_large_bp_zero_delta();

    verify_tc128_order3_8basis_regression();
    std::printf("[test_ldpc_differential] PASS\n");
    return 0;
}
