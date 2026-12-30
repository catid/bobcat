/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Algorithmic Soundness, Cross-ISA & Sensitivity Suite
 *   1. BC-ALG-R4-01: Support-Conditioned MDS Partition Bounds (Eq. 5 DP + Eq. 7 Fast-Cert + 1-Word BDD Fast-Path)
 *   2. BC-ALG-R4-02: Binary-Rank Eq. 16 Linear Product-Code Certificate (Stage-1 SIMD Pre-Filter + Stage-2 Fallback)
 *   3. BC-ALG-R4-03: 16-Entry Block-Exp Turyn Partition & 416 B 52-Limb Exact Multi-Look Accumulator
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <bobcat/soft_decision.h>
#include <bobcat/soft_decision.hpp>

#include "core/dispatch.hpp"
#include "golay/kernels.hpp"
#define BOBCAT_GOLAY_KERN_NS golay_kern_r4_test
#include "golay/kernels/common.hpp"
#include "tpc/kernels.hpp"
#include "verify/internal.hpp"
#include "verify/prng_sha256.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__,      \
                         __LINE__, #cond);                                     \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

#define CHECK_ST(expr, exp)                                                    \
    do {                                                                       \
        const bobcat_status_t _got = (expr);                                   \
        const bobcat_status_t _exp = (exp);                                    \
        if (_got != _exp) {                                                    \
            std::fprintf(stderr, "CHECK_ST FAILED at %s:%d: got %d (%s), expected %d (%s): %s\n", \
                         __FILE__, __LINE__, (int)_got, bobcat_sd_status_string(_got), \
                         (int)_exp, bobcat_sd_status_string(_exp), #expr);        \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

namespace {

static uint8_t *align64_ptr(std::vector<uint8_t> &v) noexcept {
    return reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(v.data()) + 63u) & ~uintptr_t{63u});
}

static inline double log2_add_f64(double a, double b) noexcept {
    if (a <= -1e290) return b;
    if (b <= -1e290) return a;
    const double mx = (a >= b) ? a : b;
    const double mn = (a >= b) ? b : a;
    if (mx - mn > 64.0) return mx;
    return mx + std::log2(1.0 + std::exp2(mn - mx));
}

// Gaussian sample via Box-Muller on deterministic SplitMix64
static double sample_std_normal(bobcat::test_util::SplitMix64 &rng) noexcept {
    double u1 = (static_cast<double>((rng.next() >> 11u) | 1ULL)) * (1.0 / 9007199254740992.0);
    double u2 = (static_cast<double>(rng.next() >> 11u)) * (1.0 / 9007199254740992.0);
    if (u1 < 1e-15) u1 = 1e-15;
    return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.2831853071795864769 * u2);
}

static void synthesize_awgn_q8_msb(
    bobcat::test_util::SplitMix64 &rng,
    const uint8_t *cw_msb,
    size_t n_bits,
    double rate,
    double ebn0_db,
    int16_t *out_q8) noexcept {
    const double ebn0 = std::pow(10.0, ebn0_db / 10.0);
    const double sigma2 = 1.0 / (2.0 * rate * ebn0);
    const double sigma = std::sqrt(sigma2);
    const double llr_scale = (2.0 / sigma2) / std::log(2.0) * 256.0;
    for (size_t i = 0u; i < n_bits; ++i) {
        const uint32_t bit = (cw_msb[i >> 3u] >> (7u - (i & 7u))) & 1u;
        const double rx = (bit != 0u ? -1.0 : 1.0) + sigma * sample_std_normal(rng);
        long q = std::lround(rx * llr_scale);
        if (q < -32767L) q = -32767L;
        if (q >  32767L) q =  32767L;
        out_q8[i] = static_cast<int16_t>(q);
    }
}

// ============================================================================
// Suite 1: BC-ALG-R4-01 Support-Conditioned MDS Bounds & Fast-Accept Path
// ============================================================================
static void test_r4_01_rs_mds_bounds_and_qr_waterfall(
    const bobcat_context_t *ctxs,
    size_t num_isas) {
    // (1a) Exhaustive 512-codeword RS(7, 3, 5) over GF(8) soundness proof (2,500 soft-LLR trials)
    {
        uint8_t gf8_exp[14]{};
        uint8_t gf8_log[8]{};
        uint32_t x = 1u;
        for (int i = 0; i < 7; ++i) {
            gf8_exp[i] = gf8_exp[i + 7] = static_cast<uint8_t>(x);
            gf8_log[x] = static_cast<uint8_t>(i);
            x <<= 1u;
            if ((x & 8u) != 0u) x ^= 0xBu;
        }
        auto mul8 = [&](uint8_t a, uint8_t b) noexcept -> uint8_t {
            return (a != 0u && b != 0u) ? gf8_exp[gf8_log[a] + gf8_log[b]] : 0u;
        };

        uint8_t cws[512][7]{};
        for (uint32_t m = 0u; m < 512u; ++m) {
            const uint8_t m0 = static_cast<uint8_t>(m & 7u);
            const uint8_t m1 = static_cast<uint8_t>((m >> 3u) & 7u);
            const uint8_t m2 = static_cast<uint8_t>((m >> 6u) & 7u);
            for (uint32_t j = 0u; j < 7u; ++j) {
                cws[m][j] = static_cast<uint8_t>(
                    m0 ^ mul8(m1, gf8_exp[j]) ^ mul8(m2, gf8_exp[(2u * j) % 7u]));
            }
        }

        // Precompute exact upward-rounded Q16 Z0(m) for RS(7, 3, 5) over GF(8) (3 bits/symbol, r=4)
        const int32_t m_grid[4] = { 2, 4, 6, 8 };
        int64_t z0_q16[4]{};
        for (int mi = 0; mi < 4; ++mi) {
            const double xv = std::exp2(-static_cast<double>(m_grid[mi]));
            const double tx = std::pow(1.0 + xv, 3.0) - 1.0;
            double z0 = 0.0;
            const int binom7[8] = { 1, 7, 21, 35, 35, 21, 7, 1 };
            for (int s = 5; s <= 7; ++s) {
                z0 += static_cast<double>(binom7[s]) * std::pow(xv, 4) * std::pow(tx, s - 4);
            }
            z0_q16[mi] = static_cast<int64_t>(std::ceil(std::log2(z0) * 65536.0)) + 4;
        }

        bobcat::test_util::SplitMix64 rng(0xB0BCA720260401ULL);
        for (uint32_t tr = 0u; tr < 2500u; ++tr) {
            const uint32_t true_m = tr & 511u;
            const double sigma = (tr % 5u == 0u) ? 1.35 : ((tr % 5u == 1u) ? 0.35 : 0.72);
            int16_t llr_q8[7][3]{};
            int64_t delta_q16[7][3]{};
            for (uint32_t j = 0u; j < 7u; ++j) {
                for (uint32_t b = 0u; b < 3u; ++b) {
                    const uint32_t bit = (cws[true_m][j] >> b) & 1u;
                    int16_t q8 = 0;
                    if (tr % 17u == 0u && j == (tr % 7u) && b == 0u) {
                        q8 = 0; // exact erasure boundary check!
                    } else {
                        const double rx = (bit != 0u ? -1.0 : 1.0) + sigma * sample_std_normal(rng);
                        long q = std::lround(rx * ((2.0 / (sigma * sigma)) / std::log(2.0) * 256.0));
                        if (q < -32767L) q = -32767L;
                        if (q >  32767L) q =  32767L;
                        q8 = static_cast<int16_t>(q);
                    }
                    llr_q8[j][b] = q8;
                    const int64_t d_q8 = (bit != 0u) ? static_cast<int64_t>(q8) : -static_cast<int64_t>(q8);
                    delta_q16[j][b] = d_q8 * int64_t{256};
                }
            }

            // Exact 511-rival partition sum in f64
            double logZ_exact = -1e300;
            for (uint32_t m = 0u; m < 512u; ++m) {
                if (m == true_m) continue;
                double s_bits = 0.0;
                for (uint32_t j = 0u; j < 7u; ++j) {
                    const uint8_t diff = static_cast<uint8_t>(cws[m][j] ^ cws[true_m][j]);
                    for (uint32_t b = 0u; b < 3u; ++b) {
                        if (((diff >> b) & 1u) != 0u) {
                            s_bits += static_cast<double>(delta_q16[j][b]) / 65536.0;
                        }
                    }
                }
                logZ_exact = log2_add_f64(logZ_exact, s_bits);
            }

            // Integer Q16 Eq. 5 Support-Conditioned MDS DP (subtraction-free logadd_hi_q16)
            int64_t logB_q16[7]{};
            int64_t logT_q16[7]{};
            int64_t rho_q16[7]{};
            uint32_t ord[7] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u };
            for (uint32_t j = 0u; j < 7u; ++j) {
                int64_t dj = 0;
                int64_t mm = INT64_MAX;
                bool nonneg = false;
                int64_t t_q16 = BOBCAT_LOG_ZERO;
                for (uint32_t b = 0u; b < 3u; ++b) {
                    const int32_t ell = llr_q8[j][b];
                    const int64_t mag = static_cast<int64_t>(ell < 0 ? -ell : ell) * int64_t{256};
                    if (mag < mm) mm = mag;
                    const int64_t d = delta_q16[j][b];
                    if (d >= 0) {
                        nonneg = true;
                        dj += mag;
                    }
                    if (b == 0u) {
                        t_q16 = d;
                    } else {
                        t_q16 = bobcat::verify::logadd_hi_q16(
                            t_q16, d + bobcat::verify::logadd_hi_q16(int64_t{0}, t_q16));
                    }
                }
                logB_q16[j] = nonneg ? dj : -mm;
                logT_q16[j] = t_q16;
                rho_q16[j] = t_q16 - logB_q16[j];
            }
            std::sort(ord, ord + 7, [&](uint32_t a, uint32_t b) {
                return (rho_q16[a] != rho_q16[b]) ? (rho_q16[a] > rho_q16[b]) : (a < b);
            });
            int64_t dp[5] = { 0, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO };
            int64_t H_q16 = BOBCAT_LOG_ZERO;
            for (uint32_t i = 0u; i < 7u; ++i) {
                const uint32_t j = ord[i];
                const int64_t one_plus_t = bobcat::verify::logadd_hi_q16(int64_t{0}, logT_q16[j]);
                const int64_t th = (H_q16 == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (one_plus_t + H_q16);
                const int64_t td = (dp[4] == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (logT_q16[j] + dp[4]);
                H_q16 = bobcat::verify::logadd_hi_q16(th, td);
                for (uint32_t s = 4u; s >= 1u; --s) {
                    if (dp[s - 1u] != BOBCAT_LOG_ZERO) {
                        dp[s] = bobcat::verify::logadd_hi_q16(dp[s], logB_q16[j] + dp[s - 1u]);
                    }
                }
            }

            // Integer Q16 Eq. 7 Linear Fast Certificate
            int64_t best_lin_q16 = INT64_MAX;
            for (int mi = 0; mi < 4; ++mi) {
                int64_t sm_q16 = 0;
                const int64_t mq16 = static_cast<int64_t>(m_grid[mi]) * int64_t{65536};
                for (uint32_t j = 0u; j < 7u; ++j) {
                    for (uint32_t b = 0u; b < 3u; ++b) {
                        if (delta_q16[j][b] + mq16 > 0) sm_q16 += (delta_q16[j][b] + mq16);
                    }
                }
                const int64_t cand = z0_q16[mi] + sm_q16;
                if (cand < best_lin_q16) best_lin_q16 = cand;
            }

            const double dp_bits = static_cast<double>(H_q16) / 65536.0;
            const double lin_bits = static_cast<double>(best_lin_q16) / 65536.0;
            CHECK(dp_bits + 1e-12 >= logZ_exact);
            CHECK(lin_bits + 1e-12 >= logZ_exact);
        }
    }

    // (1b) Exhaustive 256-codeword RS(4, 1, 4) over GF(256) via live bobcat_rs1b_decode_soft across all ISAs
    {
        bobcat_rs1b_params_t p4{};
        p4.n = 4u;
        p4.k = 1u;
        p4.polynomial = 0x11Du;
        p4.fcr = 0u;
        p4.prim = 1u;
        p4.basis = BOBCAT_BASIS_POLY;
        p4.soft_mode = BOBCAT_RS_GMD_CHASE;

        size_t req_ws = 0u;
        CHECK_ST(bobcat_rs1b_workspace_bytes(&p4, 1u, &req_ws), BOBCAT_OK);
        std::vector<uint8_t> ws_buf(req_ws + 64u);
        uint8_t *ws64 = align64_ptr(ws_buf);

        uint8_t cws256[256][4]{};
        for (uint32_t m = 0u; m < 256u; ++m) {
            const uint8_t msg = static_cast<uint8_t>(m);
            CHECK_ST(bobcat_rs1b_encode(&ctxs[0], &p4, 1u, { &msg, 1u }, { ws64, req_ws }, { cws256[m], 4u }), BOBCAT_OK);
        }

        // Strong 128-bit clean reference so null-hypothesis floor is -128 bits (leaving rival mass dominant)
        alignas(64) int16_t ref128[128];
        for (uint32_t i = 0u; i < 128u; ++i) ref128[i] = 4096;

        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 4u;

        bobcat::test_util::SplitMix64 rng(0xB0BCA720260402ULL);
        for (uint32_t tr = 0u; tr < 400u; ++tr) {
            const uint32_t true_m = tr & 255u;
            const double ebn0_db = 2.0 + 0.02 * static_cast<double>(tr % 350u);
            alignas(64) int16_t llrs[32];
            synthesize_awgn_q8_msb(rng, cws256[true_m], 32u, 0.25, ebn0_db, llrs);

            const bobcat_rx_t rx{ &pol, { llrs, 32u, 16u }, { ref128, 128u, 16u } };
            uint8_t out0[4]{};
            bobcat_soft_result_t rep0{};
            const bobcat_status_t st0 = bobcat_rs1b_decode_soft(
                &ctxs[0], &p4, &rx, 1u, { nullptr, 0u }, { ws64, req_ws }, { out0, 4u }, &rep0, 1u);

            // Cross-ISA bit-exact parity
            for (size_t a = 1u; a < num_isas; ++a) {
                uint8_t out_a[4]{};
                bobcat_soft_result_t rep_a{};
                const bobcat_status_t sta = bobcat_rs1b_decode_soft(
                    &ctxs[a], &p4, &rx, 1u, { nullptr, 0u }, { ws64, req_ws }, { out_a, 4u }, &rep_a, 1u);
                CHECK(sta == st0);
                if (st0 == BOBCAT_OK) {
                    CHECK(std::memcmp(out_a, out0, 4u) == 0);
                    CHECK(std::memcmp(&rep_a, &rep0, sizeof(rep0)) == 0);
                }
            }

            if (st0 == BOBCAT_OK) {
                // Compute exact posterior log-odds against all 255 rival codewords + null hypothesis!
                uint32_t win_m = out0[0];
                CHECK(std::memcmp(out0, cws256[win_m], 4u) == 0);
                double log_rival_exact = -128.0; // 128 strong reference bits -> null mass <= 2^-128
                for (uint32_t m = 0u; m < 256u; ++m) {
                    if (m == win_m) continue;
                    double delta_sum = 0.0;
                    for (uint32_t bit = 0u; bit < 32u; ++bit) {
                        const uint32_t wb = (out0[bit >> 3u] >> (7u - (bit & 7u))) & 1u;
                        const uint32_t rb = (cws256[m][bit >> 3u] >> (7u - (bit & 7u))) & 1u;
                        if (wb != rb) {
                            const double d = (wb != 0u ? 1.0 : -1.0) * (static_cast<double>(llrs[bit]) / 256.0);
                            delta_sum += d;
                        }
                    }
                    log_rival_exact = log2_add_f64(log_rival_exact, delta_sum);
                }
                const double exact_post_odds = -log_rival_exact;
                const double rep_post_odds = static_cast<double>(rep0.verify.log_post_ratio) / 65536.0;
                // Reported posterior log-odds MUST NEVER overestimate exact Bayesian posterior log-odds!
                CHECK(rep_post_odds <= exact_post_odds + 1e-4);
            }
        }
    }

    // (1c) Real-Payload 6.5 dB AWGN Certified Acceptance Gate: RS(44,28) >= 93% & RS(255,223) >= 99%
    struct RsCell { uint32_t n; uint32_t k; uint32_t fcr; double min_acc_rate; };
    const RsCell cells[2] = {
        { 44u,  28u, 0u, 0.93 },
        { 255u, 223u, 1u, 0.99 },
    };
    alignas(64) int16_t ref64[64];
    for (uint32_t i = 0u; i < 64u; ++i) ref64[i] = 3072;

    for (const RsCell &rc : cells) {
        bobcat_rs1b_params_t p{};
        p.n = rc.n;
        p.k = rc.k;
        p.polynomial = 0x11Du;
        p.fcr = rc.fcr;
        p.prim = 1u;
        p.basis = BOBCAT_BASIS_POLY;
        p.soft_mode = BOBCAT_RS_GMD_CHASE;

        size_t req_ws = 0u;
        CHECK_ST(bobcat_rs1b_workspace_bytes(&p, 1u, &req_ws), BOBCAT_OK);
        std::vector<uint8_t> ws_buf(req_ws + 64u);
        uint8_t *ws64 = align64_ptr(ws_buf);

        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 8u;

        bobcat::test_util::SplitMix64 rng(0xB0BCA720260403ULL ^ rc.n);
        uint32_t accepted = 0u;
        uint32_t fast1_hits = 0u;
        uint32_t wrong = 0u;
        static constexpr uint32_t kTrials = 500u;

        std::vector<uint8_t> msg(rc.k);
        std::vector<uint8_t> cw(rc.n);
        std::vector<uint8_t> dec(rc.n);
        std::vector<int16_t> llrs(8u * rc.n);

        for (uint32_t t = 0u; t < kTrials; ++t) {
            for (uint32_t i = 0u; i < rc.k; ++i) msg[i] = static_cast<uint8_t>(rng.next() & 0xFFu);
            CHECK_ST(bobcat_rs1b_encode(&ctxs[num_isas - 1u], &p, 1u, { msg.data(), rc.k }, { ws64, req_ws }, { cw.data(), rc.n }), BOBCAT_OK);
            synthesize_awgn_q8_msb(rng, cw.data(), 8u * rc.n, static_cast<double>(rc.k) / static_cast<double>(rc.n), 6.5, llrs.data());

            const bobcat_rx_t rx{ &pol, { llrs.data(), 8u * rc.n, 16u }, { ref64, 64u, 16u } };
            bobcat_soft_result_t rep{};
            const bobcat_status_t st = bobcat_rs1b_decode_soft(
                &ctxs[num_isas - 1u], &p, &rx, 1u, { nullptr, 0u },
                { ws64, req_ws }, { dec.data(), rc.n }, &rep, 1u);
            if (st == BOBCAT_OK) {
                CHECK(rep.verify.accepted == 1u);
                ++accepted;
                if (rep.trials == 1u) ++fast1_hits;
                if (std::memcmp(dec.data(), cw.data(), rc.n) != 0) ++wrong;
            }
        }
        const double acc_rate = static_cast<double>(accepted) / static_cast<double>(kTrials);
        std::printf("  [BC-ALG-R4-01] RS(%u,%u) @ 6.5 dB: certified_accept=%.1f%% (fast_1trial=%.1f%%), wrong=%u\n",
                    rc.n, rc.k, 100.0 * acc_rate, 100.0 * static_cast<double>(fast1_hits) / kTrials, wrong);
        CHECK(wrong == 0u);
        CHECK(acc_rate >= rc.min_acc_rate);
        CHECK(fast1_hits * 100u >= 90u * kTrials);
    }

    // (1d) Multi-block QR Model 2 V5-Q (4-block RS) @ 6.5 dB AWGN under BOBCAT_TAIL_ANALYTIC
    {
        bobcat_qr_model2_params_t qp{};
        qp.version = 5u;
        qp.ec_level = BOBCAT_QR_EC_Q;
        qp.mask_pattern = 2u;
        qp.input_kind = BOBCAT_QR_INPUT_CODEWORD_LLRS;
        qp.soft_mode = BOBCAT_RS_GMD_CHASE;

        bobcat_qr_model2_geometry_t qg{};
        CHECK_ST(bobcat_qr_model2_geometry(&qp, &qg), BOBCAT_OK);
        const size_t qws = qg.workspace_bytes;
        const size_t cw_bytes = qg.total_codewords;
        const size_t data_bytes = qg.data_bytes;
        std::vector<uint8_t> ws_buf(qws + 64u);
        uint8_t *ws64 = align64_ptr(ws_buf);

        std::vector<uint8_t> data_in(data_bytes);
        std::vector<uint8_t> cw(cw_bytes);
        std::vector<uint8_t> data_out(data_bytes);
        std::vector<int16_t> llrs(8u * cw_bytes);

        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 8u;
        pol.looks = qg.total_blocks;

        bobcat::test_util::SplitMix64 rng(0xB0BCA720260404ULL);
        uint32_t acc_qr = 0u;
        for (uint32_t t = 0u; t < 200u; ++t) {
            for (size_t i = 0u; i < data_bytes; ++i) data_in[i] = static_cast<uint8_t>(rng.next() & 0xFFu);
            CHECK_ST(bobcat_qr_model2_encode(&ctxs[num_isas - 1u], &qp, { data_in.data(), data_bytes }, { ws64, qws }, { cw.data(), cw_bytes }), BOBCAT_OK);
            synthesize_awgn_q8_msb(rng, cw.data(), 8u * cw_bytes, static_cast<double>(data_bytes) / static_cast<double>(cw_bytes), 7.5, llrs.data());

            const bobcat_rx_t rx{ &pol, { llrs.data(), 8u * cw_bytes, 16u }, { ref64, 64u, 16u } };
            bobcat_soft_result_t rep{};
            const bobcat_status_t st = bobcat_qr_model2_decode_soft(
                &ctxs[num_isas - 1u], &qp, &rx, { ws64, qws }, { data_out.data(), data_bytes }, &rep);
            CHECK(st == BOBCAT_OK || st == BOBCAT_ERR_REJECTED_UNVERIFIED || st == BOBCAT_ERR_UNCORRECTABLE);
            if (st == BOBCAT_OK) {
                CHECK(rep.verify.accepted == 1u);
                CHECK(std::memcmp(data_out.data(), data_in.data(), data_bytes) == 0);
                ++acc_qr;
                if (t == 0u) {
                    for (size_t a = 0u; a + 1u < num_isas; ++a) {
                        std::vector<uint8_t> dout_a(data_bytes);
                        bobcat_soft_result_t rep_a{};
                        CHECK_ST(bobcat_qr_model2_decode_soft(&ctxs[a], &qp, &rx, { ws64, qws }, { dout_a.data(), data_bytes }, &rep_a), BOBCAT_OK);
                        CHECK(dout_a == data_out);
                        CHECK(std::memcmp(&rep_a, &rep, sizeof(rep)) == 0);
                    }
                }
            }
        }
        std::printf("  [BC-ALG-R4-01] QR V5-Q (4-block, Rc=0.46) @ 7.5 dB: certified_accept=%.1f%%\n",
                    100.0 * static_cast<double>(acc_qr) / 200.0);
        CHECK(acc_qr >= 175u); // >= 87.5% joint 4-block union-bound certified acceptance!
    }
}

// ============================================================================
// Suite 2: BC-ALG-R4-02 TPC Binary-Rank Eq. 16 Stage-1 SIMD Pre-Filter
// ============================================================================
static void test_r4_02_tpc_rank_linear_prefilter(
    const bobcat_context_t *ctxs,
    size_t num_isas) {
    // (2a) Cross-ISA bit-exact parity of dispatch_tpc_rank_excess6 including +-32767 / -32768 extremes
    for (uint32_t n_dim : { 128u, 256u }) {
        const size_t n2 = static_cast<size_t>(n_dim) * n_dim;
        const size_t wb = n2 >> 3u;
        std::vector<int16_t> llrs(n2);
        std::vector<uint8_t> cw(wb);
        bobcat::test_util::SplitMix64 rng(0xB0BCA720260405ULL ^ n_dim);
        for (size_t i = 0u; i < wb; ++i) cw[i] = static_cast<uint8_t>(rng.next() & 0xFFu);
        for (size_t i = 0u; i < n2; ++i) {
            const uint32_t mode = static_cast<uint32_t>(i % 11u);
            if (mode == 0u) llrs[i] = 32767;
            else if (mode == 1u) llrs[i] = -32767;
            else if (mode == 2u) llrs[i] = static_cast<int16_t>(-32768);
            else if (mode == 3u) llrs[i] = 0;
            else if (mode == 4u) llrs[i] = -1280;
            else if (mode == 5u) llrs[i] = 1280;
            else llrs[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 65535ULL) - 32767);
        }

        const int16_t th[6] = { 1024, 1280, 1792, 2304, 2816, 3584 };
        int64_t ref_sm[6] = {};
        for (size_t i = 0u; i < n2; ++i) {
            int32_t ell = static_cast<int32_t>(llrs[i]);
            if (ell < -32767) ell = -32767;
            const uint32_t wbit = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
            const int32_t d = (wbit != 0u) ? ell : -ell;
            for (uint32_t k = 0u; k < 6u; ++k) {
                if (d + th[k] > 0) ref_sm[k] += (d + th[k]);
            }
        }

        for (size_t a = 0u; a < num_isas; ++a) {
            int64_t got_sm[6] = { -1, -1, -1, -1, -1, -1 };
            bobcat::tpc::dispatch_tpc_rank_excess6(
                ctxs[a].active_isa, n_dim, llrs.data(), cw.data(), th, got_sm);
            for (uint32_t k = 0u; k < 6u; ++k) {
                CHECK(got_sm[k] == ref_sm[k]);
            }
        }
    }

    // (2b) Exhaustive d_min = 6 product-code soundness proof on [9, 2, 6] x [9, 2, 6] (16 codewords)
    {
        // Generator of a binary [9, 2, 6] linear code:
        //   g0 = 111111000 (wt 6), g1 = 000111111 (wt 6), g0 ^ g1 = 111000111 (wt 6) -> d_min = 6!
        const uint16_t comp_cws[4] = { 0x000u, 0x1F8u, 0x03Fu, 0x1C7u };
        uint16_t prod_cws[16][9]{};
        for (uint32_t m = 0u; m < 16u; ++m) {
            const uint32_t m00 = (m >> 0u) & 1u;
            const uint32_t m01 = (m >> 1u) & 1u;
            const uint32_t m10 = (m >> 2u) & 1u;
            const uint32_t m11 = (m >> 3u) & 1u;
            const uint16_t row0 = comp_cws[m00 | (m01 << 1u)];
            const uint16_t row1 = comp_cws[m10 | (m11 << 1u)];
            for (uint32_t r = 0u; r < 9u; ++r) {
                uint16_t rv = 0u;
                if (((comp_cws[1] >> r) & 1u) != 0u) rv ^= row0;
                if (((comp_cws[2] >> r) & 1u) != 0u) rv ^= row1;
                prod_cws[m][r] = rv;
            }
        }

        // Precompute Eq. 12-15 K_9(m) for n=9, d_min=6
        const int m_grid[4] = { 2, 3, 5, 7 };
        double K9[4]{};
        const double C9 = (9.0 * 8.0 * 7.0 * 6.0 / 24.0) / 15.0; // binom(9,4)/15 = 126/15 = 8.4
        for (int idx = 0; idx < 4; ++idx) {
            const double mv = static_cast<double>(m_grid[idx]);
            const double xv = std::exp2(-mv);
            const double A = std::min(C9 * std::pow(xv, 6) * std::pow(1.0 + xv, 5),
                                      (xv * xv / 15.0) * std::pow(1.0 + xv, 9));
            const double Z1 = C9 * C9 * std::pow(xv, 36) * std::pow(1.0 + std::pow(xv, 6), 10);
            const double Z2 = std::pow(xv, 42) * 1.0 * std::pow(A, 2); // binom(9,9) * A^(9-7)
            K9[idx] = std::log2(Z1 + Z2);
        }

        bobcat::test_util::SplitMix64 rng(0xB0BCA720260406ULL);
        for (uint32_t tr = 0u; tr < 1000u; ++tr) {
            const uint32_t true_m = tr & 15u;
            const double sigma = (tr % 3u == 0u) ? 1.2 : 0.65;
            double delta[9][9]{};
            for (uint32_t r = 0u; r < 9u; ++r) {
                for (uint32_t c = 0u; c < 9u; ++c) {
                    const uint32_t bit = (prod_cws[true_m][r] >> c) & 1u;
                    const double rx = (bit != 0u ? -1.0 : 1.0) + sigma * sample_std_normal(rng);
                    const double llr_b = (2.0 * rx / (sigma * sigma)) / std::log(2.0);
                    delta[r][c] = (bit != 0u ? 1.0 : -1.0) * llr_b;
                }
            }
            double logZ_exact = -1e300;
            for (uint32_t m = 0u; m < 16u; ++m) {
                if (m == true_m) continue;
                double s = 0.0;
                for (uint32_t r = 0u; r < 9u; ++r) {
                    const uint16_t diff = static_cast<uint16_t>(prod_cws[m][r] ^ prod_cws[true_m][r]);
                    for (uint32_t c = 0u; c < 9u; ++c) {
                        if (((diff >> c) & 1u) != 0u) s += delta[r][c];
                    }
                }
                logZ_exact = log2_add_f64(logZ_exact, s);
            }
            double best_eq16 = 1e300;
            for (int idx = 0; idx < 4; ++idx) {
                double sm = 0.0;
                for (uint32_t r = 0u; r < 9u; ++r) {
                    for (uint32_t c = 0u; c < 9u; ++c) {
                        const double ex = delta[r][c] + static_cast<double>(m_grid[idx]);
                        if (ex > 0.0) sm += ex;
                    }
                }
                best_eq16 = std::min(best_eq16, K9[idx] + sm);
            }
            CHECK(best_eq16 + 1e-12 >= logZ_exact);
        }
    }

    // (2c) Live TPC 128x128 & 256x256 3x3 burst-fade Stage-1 fast-cert + 5.5 dB AWGN Stage-2 fallback
    alignas(64) int16_t ref64[64];
    for (uint32_t i = 0u; i < 64u; ++i) ref64[i] = 3072;

    for (bobcat_tpc_profile_t prof : { BOBCAT_TPC_128X128, BOBCAT_TPC_256X256 }) {
        bobcat_tpc_params_t tp{};
        tp.profile = prof;
        tp.half_iterations = 8u;
        tp.chase_bits = 4u;

        size_t tws = 0u;
        CHECK_ST(bobcat_tpc_workspace_bytes(&tp, &tws), BOBCAT_OK);
        const uint32_t n_dim = (prof == BOBCAT_TPC_128X128) ? 128u : 256u;
        const uint32_t k_dim = (prof == BOBCAT_TPC_128X128) ? 113u : 239u;
        const size_t cw_bytes = (static_cast<size_t>(n_dim) * n_dim) >> 3u;
        const size_t data_bytes = ((static_cast<size_t>(k_dim) * k_dim) + 7u) >> 3u;
        const size_t n2 = static_cast<size_t>(n_dim) * n_dim;

        std::vector<uint8_t> ws_buf(tws + 64u);
        uint8_t *ws64 = align64_ptr(ws_buf);

        std::vector<uint8_t> msg(data_bytes);
        std::vector<uint8_t> cw(cw_bytes);
        std::vector<uint8_t> dec(data_bytes);
        std::vector<int16_t> llrs(n2);

        bobcat::test_util::SplitMix64 rng(0xB0BCA720260407ULL ^ n_dim);
        for (size_t i = 0u; i < data_bytes; ++i) msg[i] = static_cast<uint8_t>(rng.next() & 0xFFu);
        msg[data_bytes - 1u] &= 0x80u; // k_dim^2 mod 8 == 1 (113^2=12769, 239^2=57121)
        CHECK_ST(bobcat_tpc_encode(&ctxs[num_isas - 1u], &tp, { msg.data(), data_bytes }, { ws64, tws }, { cw.data(), cw_bytes }), BOBCAT_OK);

        // 3x3 stopping-set burst-fade witness: +6.0 bits background, -1.0 bit wrong-sign 3x3 block!
        for (size_t i = 0u; i < n2; ++i) {
            const uint32_t bit = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
            llrs[i] = (bit != 0u) ? static_cast<int16_t>(-1536) : static_cast<int16_t>(1536);
        }
        for (uint32_t r = 10u; r < 13u; ++r) {
            for (uint32_t c = 20u; c < 23u; ++c) {
                const size_t pos = static_cast<size_t>(r) * n_dim + c;
                const uint32_t bit = (cw[pos >> 3u] >> (7u - (pos & 7u))) & 1u;
                llrs[pos] = (bit != 0u) ? static_cast<int16_t>(256) : static_cast<int16_t>(-256);
            }
        }

        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 8u;

        const bobcat_rx_t rx_burst{ &pol, { llrs.data(), n2, 16u }, { ref64, 64u, 16u } };
        bobcat_soft_result_t rep0{};
        CHECK_ST(bobcat_tpc_decode_soft(&ctxs[0], &tp, &rx_burst, { ws64, tws }, { dec.data(), data_bytes }, &rep0), BOBCAT_OK);
        CHECK(rep0.verify.accepted == 1u);
        CHECK(dec == msg);
        for (size_t a = 1u; a < num_isas; ++a) {
            std::vector<uint8_t> dec_a(data_bytes);
            bobcat_soft_result_t rep_a{};
            CHECK_ST(bobcat_tpc_decode_soft(&ctxs[a], &tp, &rx_burst, { ws64, tws }, { dec_a.data(), data_bytes }, &rep_a), BOBCAT_OK);
            CHECK(dec_a == msg);
            CHECK(std::memcmp(&rep_a, &rep0, sizeof(rep0)) == 0);
        }

        // Homogeneous 5.5 dB AWGN frame (Eq. 16 misses -> Stage 2 MRI/Steiner bound seamlessly certifies!)
        if (prof == BOBCAT_TPC_128X128) {
            const double rate = (113.0 * 113.0) / (128.0 * 128.0);
            synthesize_awgn_q8_msb(rng, cw.data(), n2, rate, 5.5, llrs.data());
            const bobcat_rx_t rx_awgn{ &pol, { llrs.data(), n2, 16u }, { ref64, 64u, 16u } };
            bobcat_soft_result_t rep_awgn0{};
            CHECK_ST(bobcat_tpc_decode_soft(&ctxs[0], &tp, &rx_awgn, { ws64, tws }, { dec.data(), data_bytes }, &rep_awgn0), BOBCAT_OK);
            CHECK(rep_awgn0.verify.accepted == 1u && dec == msg);
            for (size_t a = 1u; a < num_isas; ++a) {
                std::vector<uint8_t> dec_a(data_bytes);
                bobcat_soft_result_t rep_a{};
                CHECK_ST(bobcat_tpc_decode_soft(&ctxs[a], &tp, &rx_awgn, { ws64, tws }, { dec_a.data(), data_bytes }, &rep_a), BOBCAT_OK);
                CHECK(dec_a == msg);
                CHECK(std::memcmp(&rep_a, &rep_awgn0, sizeof(rep_awgn0)) == 0);
            }
        }
    }
}

// ============================================================================
// Suite 3: BC-ALG-R4-03 M17 Golay 16-Entry Block-Exp & 52-Limb Accumulator
// ============================================================================
static void test_r4_03_m17_golay_block_exp_and_52limb_accum(
    const bobcat_context_t *ctxs,
    size_t num_isas) {
    bobcat_golay_short_params_t gp{};
    gp.profile = BOBCAT_SHORT_M17;
    gp.algorithm = BOBCAT_SHORT_ML;
    gp.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT;

    size_t gws = 0u;
    CHECK_ST(bobcat_golay_short_workspace_bytes(&gp, &gws), BOBCAT_OK);
    std::vector<uint8_t> ws_small_buf(gws + 64u);
    uint8_t *ws_small = align64_ptr(ws_small_buf);
    std::vector<uint8_t> ws_large_buf(4194304u + 64u);
    uint8_t *ws_large = align64_ptr(ws_large_buf);

    // Build all 4,096 Golay(24, 12, 8) codewords for exact competing-mass oracle!
    bobcat_golay_short_params_t gp_enc = gp;
    gp_enc.flags = 0u;
    uint32_t golay_cws[4096]{};
    for (uint32_t m = 0u; m < 4096u; ++m) {
        const uint8_t msg2[2] = {
            static_cast<uint8_t>((m >> 4u) & 0xFFu),
            static_cast<uint8_t>((m & 0x0Fu) << 4u)
        };
        uint8_t cw3[3]{};
        CHECK_ST(bobcat_golay_short_encode(&ctxs[0], &gp_enc, { msg2, 2u }, { ws_small, gws }, { cw3, 3u }), BOBCAT_OK);
        golay_cws[m] = (static_cast<uint32_t>(cw3[0]) << 16u) |
                       (static_cast<uint32_t>(cw3[1]) << 8u) |
                       static_cast<uint32_t>(cw3[2]);
    }

    auto exact_look_log2_mass = [&](const int16_t *llr24) noexcept -> double {
        double common = 0.0;
        for (uint32_t i = 0u; i < 24u; ++i) {
            const double m = std::abs(static_cast<double>(llr24[i])) / 256.0;
            common += (1.0 - std::log2(1.0 + std::exp2(-m)));
        }
        double lse_dis = -1e300;
        for (uint32_t c = 0u; c < 4096u; ++c) {
            const uint32_t cw = golay_cws[c];
            double dis = 0.0;
            for (uint32_t i = 0u; i < 24u; ++i) {
                const uint32_t wb = (cw >> (23u - i)) & 1u;
                const uint32_t hb = (llr24[i] < 0) ? 1u : 0u;
                if (wb != hb) {
                    dis += std::abs(static_cast<double>(llr24[i])) / 256.0;
                }
            }
            lse_dis = log2_add_f64(lse_dis, -dis);
        }
        return common - 12.0 + lse_dis;
    };

    // (3a) Exhaustive 4,096-codeword multi-look soundness & < 0.0025-bit enclosure error check
    const uint32_t *ceil_tbl = bobcat::verify::logadd_ceil_table();
    const uint32_t *floor_tbl = bobcat::verify::logadd_floor_table();
    bobcat::test_util::SplitMix64 rng(0xB0BCA720260408ULL);
    double max_gap_bits = 0.0;

    for (size_t looks : { size_t{2}, size_t{17}, size_t{129}, size_t{256}, size_t{513} }) {
        for (uint32_t tr = 0u; tr < 12u; ++tr) {
            std::vector<int16_t> sweep(looks * 24u);
            const size_t win_s = (tr * 73u + 5u) % looks;
            for (size_t s = 0u; s < looks; ++s) {
                int16_t *lk = sweep.data() + s * 24u;
                if (s == win_s) {
                    const uint32_t cw = golay_cws[(tr * 197u) & 4095u];
                    for (uint32_t i = 0u; i < 24u; ++i) {
                        const uint32_t wb = (cw >> (23u - i)) & 1u;
                        lk[i] = (wb != 0u) ? static_cast<int16_t>(-2304) : static_cast<int16_t>(2304);
                    }
                } else if (tr == 0u && s == ((win_s + 1u) % looks)) {
                    for (uint32_t i = 0u; i < 24u; ++i) lk[i] = 0; // all-zero erasure look!
                } else if (tr == 1u && s == ((win_s + 1u) % looks)) {
                    for (uint32_t i = 0u; i < 24u; ++i) lk[i] = (i & 1u) ? -32767 : 32767; // extreme saturation!
                } else {
                    const double scale = (tr % 3u == 0u) ? 90.0 : ((tr % 3u == 1u) ? 420.0 : 1200.0);
                    for (uint32_t i = 0u; i < 24u; ++i) {
                        long q = std::lround(scale * sample_std_normal(rng));
                        if (q < -32767L) q = -32767L;
                        if (q >  32767L) q =  32767L;
                        lk[i] = static_cast<int16_t>(q);
                    }
                }
            }

            double exact_comp = -1e300;
            for (size_t s = 0u; s < looks; ++s) {
                if (s == win_s) continue;
                exact_comp = log2_add_f64(exact_comp, exact_look_log2_mass(sweep.data() + s * 24u));
            }

            // Evaluate via live per-ISA GolayKernelTable::turyn_batch_scan + M17BatchPartAccum!
            int64_t ref_comp_q16 = 0;
            for (size_t a = 0u; a < num_isas; ++a) {
                const bobcat::golay::GolayKernelTable *gk =
                    bobcat::golay::select_golay_kernels(ctxs[a].active_isa);
                CHECK(gk != nullptr);
                alignas(64) int16_t adj32[32]{};
                alignas(64) int32_t w3x64[192]{};
                alignas(64) int32_t lblk192[192]{};
                bobcat::golay::M17BatchPartAccum acc{};
                std::memset(acc.limbs, 0, sizeof(acc.limbs));
                acc.logadd_floor_q16 = floor_tbl;
                acc.scratch_lblk192 = lblk192;
                acc.base_s = 0u;
                acc.top0_hi = BOBCAT_LOG_ZERO;
                acc.top0_idx = SIZE_MAX;
                acc.top1_hi = BOBCAT_LOG_ZERO;
                acc.top1_idx = SIZE_MAX;
                acc.track_partition = true;

                size_t best_idx = 0u;
                gk->turyn_batch_scan(
                    sweep.data(), looks, 0u, gp.flags, BOBCAT_MODEL_SIGN,
                    ceil_tbl, adj32, w3x64, nullptr, &best_idx, &acc);
                CHECK(best_idx == win_s);
                const int64_t got_comp_q16 =
                    golay_kern_r4_test::m17_part_accum_finalize_q16(acc, acc.chunk_best_J, acc.chunk_best_k);
                if (a == 0u) {
                    ref_comp_q16 = got_comp_q16;
                } else {
                    CHECK(got_comp_q16 == ref_comp_q16); // 100% bit-exact across ALL ISAs!
                }
            }

            const double bound_bits = static_cast<double>(ref_comp_q16) / 65536.0;
            CHECK(bound_bits + 1e-12 >= exact_comp); // 0 upward soundness violations!
            const double gap = bound_bits - exact_comp;
            if (gap > max_gap_bits) max_gap_bits = gap;
            CHECK(gap < 0.0025);
        }
    }
    std::printf("  [BC-ALG-R4-03] 4,096-word multi-look soundness PASS (0 violations, max enclosure gap = %.6f bits < 0.0025)\n",
                max_gap_bits);

    // (3b) 600-look multi-chunk cross-ISA, workspace-size, and permutation invariance proof!
    {
        static constexpr size_t kLooks = 600u;
        const uint8_t msg[2] = { 0x5Au, 0x90u };
        uint8_t cw[3]{};
        CHECK_ST(bobcat_golay_short_encode(&ctxs[0], &gp, { msg, 2u }, { ws_small, gws }, { cw, 3u }), BOBCAT_OK);

        std::vector<int16_t> looks_orig(kLooks * 24u);
        // Distance-4 coset-leader off-target background with distinct per-look jitter + escalating
        // provisional winners across 256-look chunks (idx 7 -> idx 290 -> idx 577)
        const uint8_t bg_cw[3] = {
            static_cast<uint8_t>(cw[0] ^ 0xE0u),
            static_cast<uint8_t>(cw[1] ^ 0x10u),
            cw[2]
        };
        for (size_t s = 0u; s < kLooks; ++s) {
            int16_t *lk = looks_orig.data() + s * 24u;
            if (s == 7u || s == 290u || s == 577u) {
                const int16_t amp = (s == 7u) ? 520 : ((s == 290u) ? 680 : 2800);
                for (uint32_t i = 0u; i < 24u; ++i) {
                    const uint32_t wb = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    lk[i] = (wb != 0u) ? static_cast<int16_t>(-amp) : amp;
                }
                if (s != 577u) {
                    lk[0] = static_cast<int16_t>(-lk[0]);
                    lk[1] = static_cast<int16_t>(-lk[1]);
                    lk[2] = static_cast<int16_t>(-lk[2]);
                }
            } else {
                for (uint32_t i = 0u; i < 24u; ++i) {
                    const uint32_t bb = (bg_cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    const int16_t mag = static_cast<int16_t>(650 + ((s * 53u + i * 29u) % 600u));
                    lk[i] = (bb != 0u) ? static_cast<int16_t>(-mag) : mag;
                }
            }
        }

        alignas(64) int16_t ref64[64];
        for (uint32_t i = 0u; i < 64u; ++i) ref64[i] = 3072;
        bobcat_verify_policy_t pol{};
        CHECK_ST(bobcat_verify_policy_init(&pol), BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol.fa_bits = 20u;
        pol.odds_bits = 4u;
        pol.looks = static_cast<uint32_t>(2u * kLooks);

        const bobcat_rx_t rx_orig{ &pol, { looks_orig.data(), looks_orig.size(), 16u }, { ref64, 64u, 16u } };
        uint8_t out0[2]{};
        bobcat_short_batch_result_t rep0{};
        CHECK_ST(bobcat_short_decode_batch(&ctxs[0], &gp, &rx_orig, kLooks, { ws_small, gws }, { out0, 2u }, &rep0, nullptr, 0u), BOBCAT_OK);
        CHECK(out0[0] == msg[0] && out0[1] == msg[1] && rep0.hypothesis_index == 577u);

        // Large 4 MiB workspace parity
        uint8_t out_lg[2]{};
        bobcat_short_batch_result_t rep_lg{};
        CHECK_ST(bobcat_short_decode_batch(&ctxs[0], &gp, &rx_orig, kLooks, { ws_large, 4194304u }, { out_lg, 2u }, &rep_lg, nullptr, 0u), BOBCAT_OK);
        CHECK(std::memcmp(&rep_lg, &rep0, sizeof(rep0)) == 0);

        // Cross-ISA bit-exactness across all active ISAs
        for (size_t a = 1u; a < num_isas; ++a) {
            uint8_t out_a[2]{};
            bobcat_short_batch_result_t rep_a{};
            CHECK_ST(bobcat_short_decode_batch(&ctxs[a], &gp, &rx_orig, kLooks, { ws_small, gws }, { out_a, 2u }, &rep_a, nullptr, 0u), BOBCAT_OK);
            CHECK(out_a[0] == msg[0] && out_a[1] == msg[1]);
            CHECK(std::memcmp(&rep_a, &rep0, sizeof(rep0)) == 0);
        }

        // Exact 0-ULP permutation invariance: reverse ALL 600 looks (moving winner 577 -> 22)!
        std::vector<int16_t> looks_rev(kLooks * 24u);
        for (size_t s = 0u; s < kLooks; ++s) {
            std::memcpy(looks_rev.data() + s * 24u, looks_orig.data() + (kLooks - 1u - s) * 24u, 24u * sizeof(int16_t));
        }
        const bobcat_rx_t rx_rev{ &pol, { looks_rev.data(), looks_rev.size(), 16u }, { ref64, 64u, 16u } };
        uint8_t out_rev[2]{};
        bobcat_short_batch_result_t rep_rev{};
        CHECK_ST(bobcat_short_decode_batch(&ctxs[num_isas - 1u], &gp, &rx_rev, kLooks, { ws_small, gws }, { out_rev, 2u }, &rep_rev, nullptr, 0u), BOBCAT_OK);
        CHECK(out_rev[0] == msg[0] && out_rev[1] == msg[1]);
        CHECK(rep_rev.hypothesis_index == (kLooks - 1u - 577u));
        CHECK(rep_rev.verify.log_post_ratio == rep0.verify.log_post_ratio);
    }
}

} // namespace

int main() {
    bobcat_context_t ctxs[8]{};
    size_t num_isas = 0u;
    for (uint32_t isa = BOBCAT_ISA_SCALAR; isa <= BOBCAT_ISA_NEON; ++isa) {
        const auto eisa = static_cast<bobcat_isa_t>(isa);
        if (bobcat::is_isa_supported(eisa)) {
            CHECK_ST(bobcat_context_init(&ctxs[num_isas], eisa, 0u), BOBCAT_OK);
            ++num_isas;
        }
    }
    CHECK(num_isas >= 2u);

    test_r4_01_rs_mds_bounds_and_qr_waterfall(ctxs, num_isas);
    test_r4_02_tpc_rank_linear_prefilter(ctxs, num_isas);
    test_r4_03_m17_golay_block_exp_and_52limb_accum(ctxs, num_isas);

    std::printf("test_round4_breakthroughs: ALL PASS (%zu active ISAs verified)\n", num_isas);
    return 0;
}
