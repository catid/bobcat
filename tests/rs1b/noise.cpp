/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — 9,000,000-trial M1-A H0 null-noise certification (0 false accepts!)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "verify/cell_registry.hpp"
#include "../verify/prng_sha256.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace {

static constexpr uint64_t kTrialsPerCell = 3000000ULL;

struct GaussMagnitudeTable {
    uint16_t abs_q12[32768];

    void init(double sigma) noexcept {
        const double scale = sigma * std::sqrt(2.0);
        for (uint32_t u = 0u; u < 32768u; ++u) {
            const long double target = (static_cast<long double>(u) + 0.5L) / 32768.0L;
            long double lo = 0.0L;
            long double hi = 12.0L * static_cast<long double>(sigma);
            for (int iter = 0; iter < 64; ++iter) {
                const long double mid = 0.5L * (lo + hi);
                if (std::erfl(mid / static_cast<long double>(scale)) < target) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            const int16_t q12 = bobcat::test_util::round_q12_clamped(static_cast<double>(0.5L * (lo + hi)));
            abs_q12[u] = static_cast<uint16_t>(q12 < 0 ? 0 : q12);
        }
    }
};

static inline void draw_pure_noise_q12(
    bobcat::test_util::SplitMix64 &rng,
    const GaussMagnitudeTable &gtbl,
    int16_t *dst_q12,
    size_t count) noexcept {
    size_t i = 0u;
    while (i < count) {
        uint64_t r = rng.next();
        for (uint32_t k = 0u; k < 4u && i < count; ++k, ++i) {
            const uint16_t w = static_cast<uint16_t>(r & 0xFFFFu);
            r >>= 16u;
            const int32_t mag = static_cast<int32_t>(gtbl.abs_q12[w & 0x7FFFu]);
            dst_q12[i] = static_cast<int16_t>(((w & 0x8000u) != 0u) ? -mag : mag);
        }
    }
}

} // namespace

int main() {
    GaussMagnitudeTable gtbl{};
    gtbl.init(std::sqrt(0.5));

    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned nthreads = (hw == 0u) ? 8u : (hw > 64u ? 64u : hw);

    // -------------------------------------------------------------------------
    // Cell 1: 3,000,000 H0 trials on bobcat_golay_short_decode_soft (QR Format & Version 2-copy)
    // -------------------------------------------------------------------------
    {
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.fa_bits = 20u;
        pol.odds_bits = 12u;

        std::atomic<uint64_t> false_accepts{0ULL};
        std::atomic<uint64_t> mutations{0ULL};
        std::atomic<uint64_t> done_fmt{0ULL};
        std::atomic<uint64_t> done_ver{0ULL};

        std::vector<std::thread> workers;
        workers.reserve(nthreads);
        for (unsigned tid = 0u; tid < nthreads; ++tid) {
            const uint64_t t0 = (kTrialsPerCell * tid) / nthreads;
            const uint64_t t1 = (kTrialsPerCell * (tid + 1u)) / nthreads;
            workers.emplace_back([&, t0, t1]() {
                std::vector<uint8_t> ws_vec(524288u + 64u);
                uint8_t *ws = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});
                alignas(64) int16_t q12[164];
                alignas(64) int16_t q8[164];

                uint64_t l_fa = 0ULL;
                uint64_t l_mut = 0ULL;
                uint64_t l_fmt = 0ULL;
                uint64_t l_ver = 0ULL;

                for (uint64_t tr = t0; tr < t1; ++tr) {
                    const uint32_t prof = ((tr & 1u) == 0u) ? BOBCAT_SHORT_QR_FORMAT : BOBCAT_SHORT_QR_VERSION;
                    const uint32_t wlen = (prof == BOBCAT_SHORT_QR_FORMAT) ? 15u : 18u;
                    const size_t obs = 2u * wlen;

                    bobcat_golay_short_params_t qp{};
                    qp.profile = prof;
                    qp.algorithm = BOBCAT_SHORT_ML;
                    qp.copies = 2u;

                    const uint64_t seed = bobcat::test_util::b1_trial_seed("m1_null", "qr_header", -9999, "release", tr);
                    bobcat::test_util::SplitMix64 rng(seed);
                    // Draw 2*wlen header noise samples + 128 reference noise samples under H0
                    draw_pure_noise_q12(rng, gtbl, q12, obs + 128u);
                    const bobcat_channel_model_t ch_q0{ 524288u };
                    if (bobcat_quantize(&ctx, &ch_q0, { q12, (obs + 128u) * 2u }, 16u, { q8, (obs + 128u) * 2u }) != BOBCAT_OK) {
                        ++l_mut;
                        continue;
                    }

                    bobcat_rx_t rx{};
                    rx.policy = &pol;
                    rx.data = { q8, obs, 16u };
                    rx.reference = { q8 + obs, 128u, 16u };

                    uint8_t out_v = 0xA5u;
                    bobcat_soft_result_t rep{}, rep_snap{};
                    std::memset(&rep, 0x5A, sizeof(rep));
                    std::memset(&rep_snap, 0x5A, sizeof(rep_snap));
                    const bobcat_status_t st = bobcat_golay_short_decode_soft(&ctx, &qp, &rx, { ws, 524288u }, { &out_v, 1u }, &rep);
                    if (prof == BOBCAT_SHORT_QR_FORMAT) ++l_fmt; else ++l_ver;
                    if (st == BOBCAT_OK) {
                        ++l_fa;
                    } else if ((st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) ||
                               out_v != 0xA5u || std::memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                        ++l_mut;
                    }
                }
                false_accepts.fetch_add(l_fa, std::memory_order_relaxed);
                mutations.fetch_add(l_mut, std::memory_order_relaxed);
                done_fmt.fetch_add(l_fmt, std::memory_order_relaxed);
                done_ver.fetch_add(l_ver, std::memory_order_relaxed);
            });
        }
        for (auto &th : workers) th.join();
        CHECK(done_fmt.load() == kTrialsPerCell / 2ULL);
        CHECK(done_ver.load() == kTrialsPerCell / 2ULL);
        CHECK(done_fmt.load() + done_ver.load() == kTrialsPerCell);
        CHECK(mutations.load() == 0ULL);
        CHECK(false_accepts.load() == 0ULL);
        std::printf("  cell qr_header_2copy: 3,000,000 H0 trials -> 0 false accepts, 0 mutations\n");
    }

    // -------------------------------------------------------------------------
    // Cell 2: 3,000,000 H0 trials on bobcat_rs1b_decode_soft (QR 44/28 RS_GMD_CHASE 64-lane)
    // -------------------------------------------------------------------------
    {
        bobcat_rs1b_params_t p{};
        p.n = 44u;
        p.k = 28u;
        p.polynomial = 0x11Du;
        p.fcr = 0u;
        p.prim = 1u;
        p.basis = BOBCAT_BASIS_POLY;
        p.soft_mode = BOBCAT_RS_GMD_CHASE;

        size_t req_ws = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &req_ws) == BOBCAT_OK);

        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_CELL;
        pol.fa_bits = 20u;
        pol.odds_bits = 10u;
        pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_rs1b_cell_tag(p), &pol);
        CHECK(pol.calibration_id != 0u);

        std::atomic<uint64_t> false_accepts{0ULL};
        std::atomic<uint64_t> mutations{0ULL};
        std::atomic<uint64_t> done_gmd{0ULL};

        std::vector<std::thread> workers;
        workers.reserve(nthreads);
        for (unsigned tid = 0u; tid < nthreads; ++tid) {
            const uint64_t t0 = (kTrialsPerCell * tid) / nthreads;
            const uint64_t t1 = (kTrialsPerCell * (tid + 1u)) / nthreads;
            workers.emplace_back([&, t0, t1]() {
                std::vector<uint8_t> ws_v(req_ws + 64u);
                uint8_t *ws = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_v.data()) + 63u) & ~uintptr_t{63u});
                alignas(64) int16_t q12[44 * 8];
                alignas(64) int16_t q8[44 * 8];
                uint8_t out_cw[44];
                std::memset(out_cw, 0xA5, sizeof(out_cw));

                uint64_t l_fa = 0ULL;
                uint64_t l_mut = 0ULL;
                uint64_t l_done = 0ULL;

                for (uint64_t tr = t0; tr < t1; ++tr) {
                    const uint64_t seed = bobcat::test_util::b1_trial_seed("m1_null", "rs_gmd_44_28", -9999, "release", tr);
                    bobcat::test_util::SplitMix64 rng(seed);
                    draw_pure_noise_q12(rng, gtbl, q12, 44u * 8u);
                    const bobcat_channel_model_t ch_h0{ (pol.tail_mode == BOBCAT_TAIL_CELL) ? bobcat::verify::matched_sigma2_q20(pol.es_n0_q20) : 524288u };
                    if (bobcat_quantize(&ctx, &ch_h0, { q12, sizeof(q12) }, 16u, { q8, sizeof(q8) }) != BOBCAT_OK) {
                        ++l_mut;
                        continue;
                    }
                    bobcat_rx_t rx{};
                    rx.policy = &pol;
                    rx.data = { q8, 44u * 8u, 16u };

                    uint8_t out_snap[44];
                    std::memset(out_snap, 0xA5, sizeof(out_snap));
                    bobcat_soft_result_t rep{}, rep_snap{};
                    std::memset(&rep, 0x5A, sizeof(rep));
                    std::memset(&rep_snap, 0x5A, sizeof(rep_snap));
                    const bobcat_status_t st = bobcat_rs1b_decode_soft(
                        &ctx, &p, &rx, 1u, { nullptr, 0u }, { ws, req_ws }, { out_cw, sizeof(out_cw) }, &rep, 1u);
                    ++l_done;
                    if (st == BOBCAT_OK) {
                        ++l_fa;
                    } else if ((st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) ||
                               std::memcmp(out_cw, out_snap, sizeof(out_cw)) != 0 ||
                               std::memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                        ++l_mut;
                    }
                }
                false_accepts.fetch_add(l_fa, std::memory_order_relaxed);
                mutations.fetch_add(l_mut, std::memory_order_relaxed);
                done_gmd.fetch_add(l_done, std::memory_order_relaxed);
            });
        }
        for (auto &th : workers) th.join();
        CHECK(done_gmd.load() == kTrialsPerCell);
        CHECK(mutations.load() == 0ULL);
        CHECK(false_accepts.load() == 0ULL);
        std::printf("  cell rs_gmd_44_28   : 3,000,000 H0 trials -> 0 false accepts, 0 mutations\n");
    }

    // -------------------------------------------------------------------------
    // Cell 3: 3,000,000 H0 trials on bobcat_rs1b_decode_soft (155/125 RS_BIT_ERASURES)
    // -------------------------------------------------------------------------
    {
        bobcat_rs1b_params_t p{};
        p.n = 155u;
        p.k = 125u;
        p.polynomial = 0x11Du;
        p.fcr = 1u;
        p.prim = 1u;
        p.basis = BOBCAT_BASIS_POLY;
        p.soft_mode = BOBCAT_RS_BIT_ERASURES;

        size_t req_ws = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &req_ws) == BOBCAT_OK);

        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.fa_bits = 20u;
        pol.odds_bits = 10u;

        // 32-bit localized glare mask (4 bytes erased, 208 residual binary parity checks!)
        uint8_t er_mask[155] = {};
        er_mask[10] = 0xFFu;
        er_mask[11] = 0xFFu;
        er_mask[12] = 0xFFu;
        er_mask[13] = 0xFFu;

        std::atomic<uint64_t> false_accepts{0ULL};
        std::atomic<uint64_t> mutations{0ULL};
        std::atomic<uint64_t> done_glare{0ULL};

        std::vector<std::thread> workers;
        workers.reserve(nthreads);
        for (unsigned tid = 0u; tid < nthreads; ++tid) {
            const uint64_t t0 = (kTrialsPerCell * tid) / nthreads;
            const uint64_t t1 = (kTrialsPerCell * (tid + 1u)) / nthreads;
            workers.emplace_back([&, t0, t1]() {
                std::vector<uint8_t> ws_v(req_ws + 64u);
                uint8_t *ws = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_v.data()) + 63u) & ~uintptr_t{63u});
                alignas(64) int16_t q12[155 * 8];
                alignas(64) int16_t q8[155 * 8];
                uint8_t out_cw[155];
                std::memset(out_cw, 0xA5, sizeof(out_cw));

                uint64_t l_fa = 0ULL;
                uint64_t l_mut = 0ULL;
                uint64_t l_done = 0ULL;

                for (uint64_t tr = t0; tr < t1; ++tr) {
                    const uint64_t seed = bobcat::test_util::b1_trial_seed("m1_null", "rs_glare_155", -9999, "release", tr);
                    bobcat::test_util::SplitMix64 rng(seed);
                    draw_pure_noise_q12(rng, gtbl, q12, 155u * 8u);
                    const bobcat_channel_model_t ch_h0{ (pol.tail_mode == BOBCAT_TAIL_CELL) ? bobcat::verify::matched_sigma2_q20(pol.es_n0_q20) : 524288u };
                    if (bobcat_quantize(&ctx, &ch_h0, { q12, sizeof(q12) }, 16u, { q8, sizeof(q8) }) != BOBCAT_OK) {
                        ++l_mut;
                        continue;
                    }
                    bobcat_rx_t rx{};
                    rx.policy = &pol;
                    rx.data = { q8, 155u * 8u, 16u };

                    uint8_t out_snap[155];
                    std::memset(out_snap, 0xA5, sizeof(out_snap));
                    bobcat_soft_result_t rep{}, rep_snap{};
                    std::memset(&rep, 0x5A, sizeof(rep));
                    std::memset(&rep_snap, 0x5A, sizeof(rep_snap));
                    const bobcat_status_t st = bobcat_rs1b_decode_soft(
                        &ctx, &p, &rx, 1u, { er_mask, sizeof(er_mask) }, { ws, req_ws }, { out_cw, sizeof(out_cw) }, &rep, 1u);
                    ++l_done;
                    if (st == BOBCAT_OK) {
                        ++l_fa;
                    } else if ((st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) ||
                               std::memcmp(out_cw, out_snap, sizeof(out_cw)) != 0 ||
                               std::memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                        ++l_mut;
                    }
                }
                false_accepts.fetch_add(l_fa, std::memory_order_relaxed);
                mutations.fetch_add(l_mut, std::memory_order_relaxed);
                done_glare.fetch_add(l_done, std::memory_order_relaxed);
            });
        }
        for (auto &th : workers) th.join();
        CHECK(done_glare.load() == kTrialsPerCell);
        CHECK(mutations.load() == 0ULL);
        CHECK(false_accepts.load() == 0ULL);
        std::printf("  cell rs_glare_155   : 3,000,000 H0 trials -> 0 false accepts, 0 mutations\n");
    }

    std::printf("test_rs1b_noise: PASS (9,000,000 independent M1-A H0 trials, 0 false accepts)\n");
    return 0;
}
