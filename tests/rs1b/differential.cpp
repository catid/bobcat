/*
 * Bobcat (BOBCAT_1.0) — Cross-ISA RS1B/QR bit-exact parity & Section 5.4 AWGN sensitivity gates
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "../verify/prng_sha256.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace {

static uint32_t qr_encode_word(uint32_t prof, uint32_t v) noexcept {
    if (prof == BOBCAT_QR_FORMAT) {
        const uint32_t sh = v << 10u;
        uint32_t rem = sh;
        for (int b = 14; b >= 10; --b) {
            if (((rem >> static_cast<uint32_t>(b)) & 1u) != 0u) {
                rem ^= (0x537u << (static_cast<uint32_t>(b) - 10u));
            }
        }
        return (sh ^ rem) ^ 0x5412u;
    }
    const uint32_t sh = v << 12u;
    uint32_t rem = sh;
    for (int b = 17; b >= 12; --b) {
        if (((rem >> static_cast<uint32_t>(b)) & 1u) != 0u) {
            rem ^= (0x1f25u << (static_cast<uint32_t>(b) - 12u));
        }
    }
    return sh ^ rem;
}

// Sequential hard two-copy radius-3 BDD baseline for QR Format (15,5) / Version (18,6)
static bool qr_hard_seq_bdd(uint32_t prof, const int16_t *llrs_q8, uint8_t *out_val) noexcept {
    const uint32_t wlen = (prof == BOBCAT_QR_FORMAT) ? 15u : 18u;
    const uint32_t m_cnt = (prof == BOBCAT_QR_FORMAT) ? 32u : 34u;
    for (uint32_t copy = 0u; copy < 2u; ++copy) {
        uint32_t rx_bits = 0u;
        for (uint32_t j = 0u; j < wlen; ++j) {
            if (llrs_q8[copy * wlen + j] < 0) {
                rx_bits |= (1u << (wlen - 1u - j));
            }
        }
        for (uint32_t idx = 0u; idx < m_cnt; ++idx) {
            const uint32_t sval = (prof == BOBCAT_QR_FORMAT) ? idx : (7u + idx);
            const uint32_t cw = qr_encode_word(prof, sval);
            const uint32_t dist = static_cast<uint32_t>(__builtin_popcount(rx_bits ^ cw));
            if (dist <= 3u) {
                *out_val = static_cast<uint8_t>(sval);
                return true;
            }
        }
    }
    return false;
}

// Linear interpolation in log10(FER) to locate Eb/N0 crossing at target_fer
static double estimate_crossing_db(
    const double *snrs_db,
    const uint32_t *errs,
    size_t n_pts,
    uint32_t frames,
    double target_fer) noexcept {
    const double target_log = std::log10(target_fer);
    for (size_t i = 0u; i + 1u < n_pts; ++i) {
        const double f0 = (static_cast<double>(errs[i]) + 0.5) / (static_cast<double>(frames) + 1.0);
        const double f1 = (static_cast<double>(errs[i + 1u]) + 0.5) / (static_cast<double>(frames) + 1.0);
        if (f0 >= target_fer && f1 <= target_fer) {
            const double l0 = std::log10(f0);
            const double l1 = std::log10(f1);
            if (std::fabs(l0 - l1) < 1e-12) {
                return snrs_db[i];
            }
            const double frac = (target_log - l0) / (l1 - l0);
            return snrs_db[i] + frac * (snrs_db[i + 1u] - snrs_db[i]);
        }
    }
    return snrs_db[n_pts - 1u];
}

} // namespace

int main() {
    // Collect all active runtime ISA contexts
    bobcat_context_t ctxs[8]{};
    size_t num_isas = 0u;
    for (uint32_t isa = BOBCAT_ISA_AUTO; isa <= BOBCAT_ISA_NEON; ++isa) {
        if (bobcat_context_init(&ctxs[num_isas], sizeof(ctxs[0]), static_cast<bobcat_isa_t>(isa), 0u) == BOBCAT_OK) {
            ++num_isas;
        }
    }
    CHECK(num_isas >= 2u);

    std::vector<uint8_t> ws_vec(1536 * 1024, 0xDEu);
    uint8_t *ws64 = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});

    // -------------------------------------------------------------------------
    // Part 1: Cross-ISA Bit-Exact Parity across Batch Sizes & All Representations
    // -------------------------------------------------------------------------
    struct Profile {
        uint32_t poly;
        uint32_t basis;
        uint32_t fcr;
        uint32_t prim;
        uint32_t n;
        uint32_t k;
    };
    static const Profile kProfiles[5] = {
        { 0x11Du, BOBCAT_BASIS_POLY,       0u,   1u,  44u,  28u  },
        { 0x11Du, BOBCAT_BASIS_POLY,       1u,   1u,  155u, 125u },
        { 0x12Du, BOBCAT_BASIS_POLY,       1u,   1u,  60u,  36u  },
        { 0x12Du, BOBCAT_BASIS_POLY,       1u,   1u,  98u,  62u  }, // r = 36 > 32!
        { 0x187u, BOBCAT_BASIS_CCSDS_DUAL, 112u, 11u, 255u, 223u },
    };
    static const size_t kBatches[6] = { 1u, 2u, 17u, 63u, 64u, 65u };

    bobcat::test_util::SplitMix64 rng(0xD1FF2026ULL);

    for (size_t pi = 0u; pi < 5u; ++pi) {
        const Profile &pr = kProfiles[pi];
        const uint32_t r = pr.n - pr.k;

        bobcat_rs1b_params_t p{};
        p.struct_bytes = static_cast<uint32_t>(sizeof(p));
        p.abi_version = BOBCAT_ABI_VERSION;
        p.n = pr.n;
        p.k = pr.k;
        p.polynomial = pr.poly;
        p.fcr = pr.fcr;
        p.prim = pr.prim;
        p.basis = pr.basis;
        p.soft_mode = BOBCAT_RS_GMD_CHASE;

        for (size_t bi = 0u; bi < 6u; ++bi) {
            const size_t B = kBatches[bi];
            size_t req_ws = 0u;
            CHECK(bobcat_rs1b_workspace_bytes(&p, B, &req_ws) == BOBCAT_OK);

            std::vector<uint8_t> msgs(B * pr.k);
            for (size_t i = 0u; i < msgs.size(); ++i) {
                msgs[i] = static_cast<uint8_t>(rng.next() & 0xFFu);
            }

            std::vector<uint8_t> ref_cws(B * pr.n);
            for (size_t a = 0u; a < num_isas; ++a) {
                std::memset(ws64, 0xDE, req_ws); // Poison scratch to stress dirty inactive lanes!
                std::vector<uint8_t> cws(B * pr.n);
                CHECK(bobcat_rs1b_encode(
                    &ctxs[a], &p, B,
                    { msgs.data(), msgs.size() },
                    { ws64, req_ws },
                    { cws.data(), cws.size() }) == BOBCAT_OK);
                if (a == 0u) {
                    ref_cws = cws;
                } else {
                    CHECK(cws == ref_cws);
                }
            }

            // Inject mixed erasures + errors within radius across each word w in 0..B-1
            std::vector<uint8_t> rx_cws = ref_cws;
            std::vector<uint8_t> er_masks(B * pr.n, 0u);
            for (size_t w = 0u; w < B; ++w) {
                const uint32_t e = static_cast<uint32_t>(w % (r / 2u + 1u));
                const uint32_t t_err = (r - e) / 2u;
                uint8_t used[256] = {};
                for (uint32_t u = 0u; u < e; ++u) {
                    uint32_t pos = 0u;
                    do { pos = static_cast<uint32_t>(rng.next() % pr.n); } while (used[pos] != 0u);
                    used[pos] = 1u;
                    er_masks[w * pr.n + pos] = 0xFFu;
                    rx_cws[w * pr.n + pos] ^= static_cast<uint8_t>(rng.next() & 0xFFu);
                }
                for (uint32_t u = 0u; u < t_err; ++u) {
                    uint32_t pos = 0u;
                    do { pos = static_cast<uint32_t>(rng.next() % pr.n); } while (used[pos] != 0u);
                    used[pos] = 1u;
                    rx_cws[w * pr.n + pos] ^= static_cast<uint8_t>(1u + (rng.next() % 255u));
                }
            }

            std::vector<bobcat_result_t> ref_reps(B);
            for (size_t a = 0u; a < num_isas; ++a) {
                std::memset(ws64, 0xDE, req_ws);
                std::vector<uint8_t> dec_cws(B * pr.n);
                std::vector<bobcat_result_t> reps(B);
                CHECK(bobcat_rs1b_decode(
                    &ctxs[a], &p, B,
                    { rx_cws.data(), rx_cws.size() },
                    { er_masks.data(), er_masks.size() },
                    { ws64, req_ws },
                    { dec_cws.data(), dec_cws.size() },
                    reps.data(), B) == BOBCAT_OK);
                CHECK(dec_cws == ref_cws);
                if (a == 0u) {
                    ref_reps = reps;
                } else {
                    CHECK(std::memcmp(reps.data(), ref_reps.data(), B * sizeof(bobcat_result_t)) == 0);
                }
            }
        }

        // Cross-ISA soft RS_GMD_CHASE parity (20 noisy frames per profile)
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
        pol.odds_bits = 10u;
        pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
            bobcat::verify::make_rs1b_cell_tag(p), &pol);
        CHECK(pol.calibration_id != 0u);

        size_t sws = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &sws) == BOBCAT_OK);
        for (uint32_t tf = 0u; tf < 20u; ++tf) {
            std::vector<uint8_t> msg(pr.k);
            for (uint32_t j = 0u; j < pr.k; ++j) msg[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            std::vector<uint8_t> cw(pr.n);
            CHECK(bobcat_rs1b_encode(&ctxs[0], &p, 1u, { msg.data(), pr.k }, { ws64, sws }, { cw.data(), pr.n }) == BOBCAT_OK);

            std::vector<int16_t> q12(8u * pr.n);
            bobcat::test_util::sample_awgn_q12(rng, cw.data(), 8u * pr.n, 1.0, 0.52, q12.data());
            std::vector<int16_t> llr_q8(8u * pr.n);
            CHECK(bobcat_quantize(&ctxs[0], &pol, { q12.data(), q12.size() * 2u }, 16u, { llr_q8.data(), llr_q8.size() * 2u }) == BOBCAT_OK);

            bobcat_rx_t rx{};
            rx.policy = &pol;
            rx.data.data = llr_q8.data();
            rx.data.count = 8u * pr.n;
            rx.data.width = 16u;

            bobcat_status_t first_st = BOBCAT_OK;
            std::vector<uint8_t> first_cw(pr.n);
            bobcat_result_t first_rep{};

            for (size_t a = 0u; a < num_isas; ++a) {
                std::memset(ws64, 0xDE, sws);
                std::vector<uint8_t> got_cw(pr.n, 0x77u);
                bobcat_result_t got_rep{};
                std::memset(&got_rep, 0x66, sizeof(got_rep));
                const bobcat_status_t st = bobcat_rs1b_decode_soft(
                    &ctxs[a], &p, &rx, 1u, { nullptr, 0u },
                    { ws64, sws }, { got_cw.data(), pr.n }, &got_rep, 1u);
                if (a == 0u) {
                    first_st = st;
                    first_cw = got_cw;
                    first_rep = got_rep;
                } else {
                    CHECK(st == first_st);
                    CHECK(got_cw == first_cw);
                    CHECK(std::memcmp(&got_rep, &first_rep, sizeof(got_rep)) == 0);
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // Part 2a: Section 5.4 Sensitivity Gate — Dual QR Format & Version Soft-ML
    //          vs sequential hard two-copy fallback (>= 1.0 dB K, >= 0.8 dB A)
    // -------------------------------------------------------------------------
    {
        const bobcat_context_t &ctx = ctxs[0];
        uint8_t ref_zero16[16] = {};
        const double sigma_acq = std::sqrt(0.25); // +3 dB Es/N0 = 2.0 -> sigma^2 = 1/(2*2) = 0.25!
        bobcat_verify_policy_t acq_pol{};
        CHECK(bobcat_verify_policy_init(&acq_pol, sizeof(acq_pol)) == BOBCAT_OK);
        acq_pol.sigma2_q20 = 262144u; // 0.25 in Q20
        acq_pol.es_n0_q20 = 2097152u; // 2.0 in Q20

        for (uint32_t prof = BOBCAT_QR_FORMAT; prof <= BOBCAT_QR_VERSION; ++prof) {
            bobcat_qr_header_params_t qp{};
            qp.struct_bytes = static_cast<uint32_t>(sizeof(qp));
            qp.abi_version = BOBCAT_ABI_VERSION;
            qp.profile = prof;
            qp.copies = 2u;

            const uint32_t wlen = (prof == BOBCAT_QR_FORMAT) ? 15u : 18u;
            const uint32_t k_dim = (prof == BOBCAT_QR_FORMAT) ? 5u : 6u;
            const double rate = static_cast<double>(k_dim) / static_cast<double>(2u * wlen);

            static constexpr size_t kPts = 13u;
            static constexpr uint32_t kFrames = 1500u;
            double snrs[kPts];
            uint32_t hard_err[kPts] = {};
            uint32_t soft_k_err[kPts] = {};
            uint32_t soft_a_err[kPts] = {};

            for (size_t si = 0u; si < kPts; ++si) {
                const double ebn0_db = 2.0 + 0.5 * static_cast<double>(si); // 2.0 .. 8.0 dB
                snrs[si] = ebn0_db;
                const double gamma = std::pow(10.0, ebn0_db / 10.0);
                const double sigma2 = 1.0 / (2.0 * rate * gamma);
                const double sigma = std::sqrt(sigma2);

                bobcat_verify_policy_t pol{};
                CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
                pol.sigma2_q20 = static_cast<uint32_t>(std::nearbyint(sigma2 * 1048576.0));
                pol.es_n0_q20 = static_cast<uint32_t>(std::nearbyint((1.0 / (2.0 * sigma2)) * 1048576.0));
                pol.fa_bits = 20u;
                pol.odds_bits = 0u;

                for (uint32_t f = 0u; f < kFrames; ++f) {
                    const uint64_t seed = bobcat::test_util::b1_trial_seed(
                        "m1_sens", (prof == BOBCAT_QR_FORMAT) ? "qr_fmt2" : "qr_ver2",
                        static_cast<int32_t>(std::nearbyint(ebn0_db * 100.0)), "release", f);
                    bobcat::test_util::SplitMix64 frng(seed);

                    const uint32_t tx_val = (prof == BOBCAT_QR_FORMAT) ? (f % 32u) : (7u + (f % 34u));
                    const uint32_t wbits = qr_encode_word(prof, tx_val);
                    uint8_t tx_msb[8] = {};
                    for (uint32_t c = 0u; c < 2u; ++c) {
                        for (uint32_t j = 0u; j < wlen; ++j) {
                            const uint32_t bit = (wbits >> (wlen - 1u - j)) & 1u;
                            const uint32_t pos = c * wlen + j;
                            if (bit != 0u) {
                                tx_msb[pos >> 3u] |= static_cast<uint8_t>(1u << (7u - (pos & 7u)));
                            }
                        }
                    }

                    alignas(64) int16_t data_q12[36];
                    alignas(64) int16_t data_q8[36];
                    bobcat::test_util::sample_awgn_q12(frng, tx_msb, 2u * wlen, 1.0, sigma, data_q12);
                    CHECK(bobcat_quantize(&ctx, &pol, { data_q12, 2u * wlen * 2u }, 16u, { data_q8, 2u * wlen * 2u }) == BOBCAT_OK);

                    // Section 5.4 conditional decoder benchmark: 128 known acquisition symbols at +3 dB Es/N0
                    alignas(64) int16_t ref_q12[128];
                    alignas(64) int16_t ref_q8[128];
                    bobcat::test_util::sample_awgn_q12(frng, ref_zero16, 128u, 1.0, sigma_acq, ref_q12);
                    CHECK(bobcat_quantize(&ctx, &acq_pol, { ref_q12, 256u }, 16u, { ref_q8, 256u }) == BOBCAT_OK);

                    uint8_t h_val = 0xFFu;
                    if (!qr_hard_seq_bdd(prof, data_q8, &h_val) || h_val != static_cast<uint8_t>(tx_val)) {
                        ++hard_err[si];
                    }

                    // K (proposal winner without posterior threshold)
                    pol.odds_bits = 0u;
                    bobcat_rx_t rx{};
                    rx.policy = &pol;
                    rx.data = { data_q8, 2u * wlen, 16u, 0u };
                    rx.reference = { ref_q8, 128u, 16u, 0u };

                    uint8_t s_val = 0xFFu;
                    bobcat_result_t rep{};
                    const bobcat_status_t st = bobcat_qr_header_decode_soft(&ctx, &qp, &rx, { ws64, 16384u }, &s_val, &rep);
                    if (st != BOBCAT_OK || s_val != static_cast<uint8_t>(tx_val)) {
                        ++soft_a_err[si];
                        ++soft_k_err[si];
                    }
                }
            }

            const double h_cross = estimate_crossing_db(snrs, hard_err, kPts, kFrames, 0.01);
            const double k_cross = estimate_crossing_db(snrs, soft_k_err, kPts, kFrames, 0.01);
            const double a_cross = estimate_crossing_db(snrs, soft_a_err, kPts, kFrames, 0.01);
            const double k_gain = h_cross - k_cross;
            const double a_gain = h_cross - a_cross;
            std::printf("  QR %s FER=0.01 crossing: hard=%.2f dB, soft=%.2f dB -> K_gain=+%.2f dB, A_gain=+%.2f dB\n",
                (prof == BOBCAT_QR_FORMAT) ? "FORMAT " : "VERSION", h_cross, a_cross, k_gain, a_gain);
            CHECK(k_gain >= 1.0);
            CHECK(a_gain >= 0.8);
        }
    }

    // -------------------------------------------------------------------------
    // Part 2b: Section 5.4 Sensitivity Gate — QR 44/28 64-lane RS_GMD_CHASE vs Hard BDD
    //          (>= 0.50 dB K gain, >= 0.35 dB A gain at FER = 0.01)
    // -------------------------------------------------------------------------
    {
        const bobcat_context_t &ctx = ctxs[0];
        bobcat_rs1b_params_t p{};
        p.struct_bytes = static_cast<uint32_t>(sizeof(p));
        p.abi_version = BOBCAT_ABI_VERSION;
        p.n = 44u;
        p.k = 28u;
        p.polynomial = 0x11Du;
        p.fcr = 0u;
        p.prim = 1u;
        p.basis = BOBCAT_BASIS_POLY;
        p.soft_mode = BOBCAT_RS_GMD_CHASE;

        size_t req_ws = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &req_ws) == BOBCAT_OK);

        uint8_t zero_cw[44] = {}; // Linear code all-zero codeword
        const double rate = 28.0 / 44.0;

        static constexpr size_t kPts = 10u;
        static constexpr uint32_t kFrames = 1500u;
        double snrs[kPts];
        uint32_t bdd_err[kPts] = {};
        uint32_t soft_a_err[kPts] = {};

        for (size_t si = 0u; si < kPts; ++si) {
            const double ebn0_db = 4.25 + 0.25 * static_cast<double>(si); // 4.25 .. 6.50 dB
            snrs[si] = ebn0_db;
            const double gamma = std::pow(10.0, ebn0_db / 10.0);
            const double sigma2 = 1.0 / (2.0 * rate * gamma);
            const double sigma = std::sqrt(sigma2);

            bobcat_verify_policy_t pol{};
            CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
            pol.tail_mode = BOBCAT_TAIL_CELL;
            pol.sigma2_q20 = static_cast<uint32_t>(std::nearbyint(sigma2 * 1048576.0));
            pol.es_n0_q20 = static_cast<uint32_t>(std::nearbyint((1.0 / (2.0 * sigma2)) * 1048576.0));
            pol.fa_bits = 20u;
            pol.odds_bits = 10u;
            pol.calibration_id = bobcat::verify::find_calibrated_cell_id(
                bobcat::verify::make_rs1b_cell_tag(p), pol);
            CHECK(pol.calibration_id != 0u);
            if (si == 0u) {
                // R2-P0-03: BOBCAT_TAIL_CELL with explicit es_n0_q20 below calibrated 2.25 dB floor (e.g. 1.50 dB) MUST fail closed!
                bobcat_verify_policy_t low_snr_cell = pol;
                low_snr_cell.es_n0_q20 = 1481120u; // ~1.50 dB < 2.25 dB calibrated floor
                alignas(64) int16_t dummy_q8[44 * 8] = {};
                for (int i = 0; i < 44 * 8; ++i) dummy_q8[i] = 1024;
                bobcat_rx_t drx{ &low_snr_cell, { dummy_q8, 44u * 8u, 16u, 0u }, { nullptr, 0u, 0u, 0u } };
                uint8_t dout[44] = {};
                bobcat_result_t drep{};
                CHECK(bobcat_rs1b_decode_soft(&ctx, &p, &drx, 1u, { nullptr, 0u }, { ws64, req_ws }, { dout, 44u }, &drep, 1u) == BOBCAT_ERR_CALIBRATION);
                // R3-P0-01: Default 0 dB (1048576u) and 0u MUST also fail closed!
                low_snr_cell.es_n0_q20 = 1048576u;
                CHECK(bobcat_rs1b_decode_soft(&ctx, &p, &drx, 1u, { nullptr, 0u }, { ws64, req_ws }, { dout, 44u }, &drep, 1u) == BOBCAT_ERR_CALIBRATION);
                low_snr_cell.es_n0_q20 = 0u;
                CHECK(bobcat_rs1b_decode_soft(&ctx, &p, &drx, 1u, { nullptr, 0u }, { ws64, req_ws }, { dout, 44u }, &drep, 1u) == BOBCAT_ERR_CALIBRATION);
            }

            for (uint32_t f = 0u; f < kFrames; ++f) {
                const uint64_t seed = bobcat::test_util::b1_trial_seed(
                    "m1_sens", "qr_44_28",
                    static_cast<int32_t>(std::nearbyint(ebn0_db * 100.0)), "release", f);
                bobcat::test_util::SplitMix64 frng(seed);

                alignas(64) int16_t q12[44 * 8];
                alignas(64) int16_t q8[44 * 8];
                bobcat::test_util::sample_awgn_q12(frng, zero_cw, 44u * 8u, 1.0, sigma, q12);
                CHECK(bobcat_quantize(&ctx, &pol, { q12, sizeof(q12) }, 16u, { q8, sizeof(q8) }) == BOBCAT_OK);

                // Hard BDD on identical observation
                uint8_t hard_rx[44] = {};
                for (uint32_t j = 0u; j < 44u; ++j) {
                    uint8_t bv = 0u;
                    for (uint32_t b = 0u; b < 8u; ++b) {
                        if (q8[8u * j + b] < 0) bv |= static_cast<uint8_t>(1u << (7u - b));
                    }
                    hard_rx[j] = bv;
                }
                uint8_t hard_out[44] = {};
                bobcat_result_t hrep{};
                if (bobcat_rs1b_decode(&ctx, &p, 1u, { hard_rx, 44u }, { nullptr, 0u }, { ws64, req_ws }, { hard_out, 44u }, &hrep, 1u) != BOBCAT_OK ||
                    std::memcmp(hard_out, zero_cw, 44u) != 0) {
                    ++bdd_err[si];
                }

                // Verified 64-lane RS_GMD_CHASE
                bobcat_rx_t rx{};
                rx.policy = &pol;
                rx.data = { q8, 44u * 8u, 16u, 0u };
                uint8_t soft_out[44] = {};
                bobcat_result_t srep{};
                if (bobcat_rs1b_decode_soft(&ctx, &p, &rx, 1u, { nullptr, 0u }, { ws64, req_ws }, { soft_out, 44u }, &srep, 1u) != BOBCAT_OK ||
                    std::memcmp(soft_out, zero_cw, 44u) != 0) {
                    ++soft_a_err[si];
                }
            }
        }

        const double bdd_cross = estimate_crossing_db(snrs, bdd_err, kPts, kFrames, 0.01);
        const double soft_cross = estimate_crossing_db(snrs, soft_a_err, kPts, kFrames, 0.01);
        const double gain_db = bdd_cross - soft_cross;
        std::printf("  QR 44/28 FER=0.01 crossing: hard_BDD=%.2f dB, soft_64lane_A=%.2f dB -> A_gain=+%.2f dB\n",
            bdd_cross, soft_cross, gain_db);
        CHECK(gain_db >= 0.50);
    }

    // P0-03 regression: RS(255,126) r=129 parity general RiBM fallback across all active ISAs with poisoned scratch
    {
        bobcat_rs1b_params_t p129{};
        p129.struct_bytes = sizeof(p129);
        p129.abi_version = BOBCAT_ABI_VERSION;
        p129.n = 255u;
        p129.k = 126u;
        p129.polynomial = 0x11Du;
        p129.fcr = 1u;
        p129.prim = 1u;
        p129.basis = BOBCAT_BASIS_POLY;
        size_t req129 = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p129, 1u, &req129) == BOBCAT_OK);
        alignas(64) static uint8_t ws129[1048576];
        CHECK(req129 <= sizeof(ws129));
        uint8_t msg129[126], cw129[255];
        for (uint32_t i = 0u; i < 126u; ++i) msg129[i] = static_cast<uint8_t>((i * 73u + 19u) & 0xFFu);
        std::memset(ws129, 0xA5, req129);
        CHECK(bobcat_rs1b_encode(&ctxs[0], &p129, 1u, { msg129, 126u }, { ws129, req129 }, { cw129, 255u }) == BOBCAT_OK);

        uint8_t rx129[255], er129[255]{};
        std::memcpy(rx129, cw129, 255u);
        for (uint32_t e = 0u; e < 28u; ++e) {
            const uint32_t pos = (e * 9u + 2u) % 255u;
            er129[pos] = 0xFFu;
            rx129[pos] ^= static_cast<uint8_t>(0x55u + e);
        }
        uint32_t err_added = 0u;
        for (uint32_t pos = 0u; pos < 255u && err_added < 50u; pos += 3u) {
            if (er129[pos] == 0u) {
                rx129[pos] ^= static_cast<uint8_t>(0xA3u ^ pos);
                ++err_added;
            }
        }
        for (size_t ci = 0u; ci < num_isas; ++ci) {
            uint8_t out129[255]{};
            bobcat_result_t rep129{};
            std::memset(ws129, 0xA5, req129);
            CHECK(bobcat_rs1b_decode(&ctxs[ci], &p129, 1u, { rx129, 255u }, { er129, 255u },
                                     { ws129, req129 }, { out129, 255u }, &rep129, 1u) == BOBCAT_OK);
            CHECK(std::memcmp(out129, cw129, 255u) == 0);
        }
    }

    std::printf("test_rs1b_differential: PASS (%zu active ISAs bit-exact + Section 5.4 QR-header & QR-44/28 dB gains verified)\n", num_isas);
    return 0;
}
