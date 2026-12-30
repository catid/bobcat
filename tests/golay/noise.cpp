/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — 30,000,000-trial H0 null-noise certification across all 10 short decoder cells
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "verify/cell_registry.hpp"
#include "golay/internal.hpp"
#include "golay/kernels.hpp"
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
static constexpr size_t kRefCount = 128u;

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
            const double val = static_cast<double>(0.5L * (lo + hi));
            const int16_t q12 = bobcat::test_util::round_q12_clamped(val);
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
            const bool neg = ((w & 0x8000u) != 0u);
            dst_q12[i] = static_cast<int16_t>(neg ? -mag : mag);
        }
    }
}

struct ShortNullCell {
    const char *name;
    uint32_t profile;
    uint32_t algorithm;
    uint32_t uap;
};

static bool run_h1_sanity(
    const bobcat_context_t *ctx,
    const bobcat_verify_policy_t &pol,
    const ShortNullCell &cell) noexcept {
    bobcat::golay::ProfileGeometry geom{};
    if (!bobcat::golay::get_profile_geometry(cell.profile, &geom)) {
        return false;
    }
    bobcat_golay_short_params_t p{};
    p.profile = cell.profile;
    p.algorithm = cell.algorithm;
    p.uap = cell.uap;

    std::vector<uint8_t> ws_vec(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
    uint8_t *ws64 = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});
    const bobcat_rw_t ws = { ws64, 524288u };

    uint8_t d_in[8]{};
    d_in[0] = 0x54u;
    if (cell.profile == BOBCAT_SHORT_P25_NID) { d_in[1] = 0x35u; }

    uint8_t cw[8]{};
    if (bobcat_golay_short_encode(ctx, &p, { d_in, geom.data_bytes }, ws, { cw, geom.obs_bytes }) != BOBCAT_OK) {
        return false;
    }

    uint8_t zero_ref[16]{};
    const double sigma_sig = std::sqrt(0.125);
    uint32_t accepted_ok = 0u;

    for (uint32_t t = 0u; t < 64u; ++t) {
        bobcat::test_util::SplitMix64 rng(bobcat::test_util::b1_trial_seed("m1_h1_sanity", cell.name, 600, "train", t));
        alignas(64) int16_t data_q12[64];
        alignas(64) int16_t data_q8[64];
        alignas(64) int16_t ref_q12[kRefCount];
        alignas(64) int16_t ref_q8[kRefCount];

        bobcat::test_util::sample_awgn_q12(rng, cw, geom.obs_bits, 2.5, sigma_sig, data_q12);
        bobcat::test_util::sample_awgn_q12(rng, zero_ref, kRefCount, 2.5, sigma_sig, ref_q12);
        const bobcat_channel_model_t ch_sig{ (pol.tail_mode == BOBCAT_TAIL_CELL) ? bobcat::verify::matched_sigma2_q20(pol.es_n0_q20) : 524288u };
        if (bobcat_quantize(ctx, &ch_sig, { data_q12, geom.obs_bits * 2u }, 16u, { data_q8, geom.obs_bits * 2u }) != BOBCAT_OK ||
            bobcat_quantize(ctx, &ch_sig, { ref_q12, kRefCount * 2u }, 16u, { ref_q8, kRefCount * 2u }) != BOBCAT_OK) {
            return false;
        }
        bobcat_rx_t rx = { &pol, { data_q8, geom.obs_bits, 16u }, { ref_q8, kRefCount, 16u } };
        uint8_t out_d[8]{};
        bobcat_soft_result_t rep{};
        if (bobcat_golay_short_decode_soft(ctx, &p, &rx, ws, { out_d, geom.data_bytes }, &rep) == BOBCAT_OK &&
            rep.verify.accepted == 1u &&
            std::memcmp(out_d, d_in, geom.data_bytes) == 0) {
            ++accepted_ok;
        }
    }
    return accepted_ok >= 56u;
}

} // namespace

int main() {
    GaussMagnitudeTable gtbl{};
    gtbl.init(std::sqrt(0.5));

    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 4u;
    pol.looks = 1u;

    static const ShortNullCell kCells[10] = {
        { "m17_ml",        BOBCAT_SHORT_M17,      BOBCAT_SHORT_ML,    0u },
        { "pocsag31_ml",   BOBCAT_SHORT_POCSAG31, BOBCAT_SHORT_ML,    0u },
        { "pocsag31_ch",   BOBCAT_SHORT_POCSAG31, BOBCAT_SHORT_CHASE, 0u },
        { "pocsag32_ml",   BOBCAT_SHORT_POCSAG32, BOBCAT_SHORT_ML,    0u },
        { "pocsag32_ch",   BOBCAT_SHORT_POCSAG32, BOBCAT_SHORT_CHASE, 0u },
        { "bt15_ml",       BOBCAT_SHORT_BT15,     BOBCAT_SHORT_ML,    0u },
        { "bt_hec_ml",     BOBCAT_SHORT_BT_HEC,   BOBCAT_SHORT_ML,    0x47u },
        { "tc63_ml",       BOBCAT_SHORT_TC63,     BOBCAT_SHORT_ML,    0u },
        { "p25_nid_ml",    BOBCAT_SHORT_P25_NID,  BOBCAT_SHORT_ML,    0u },
        { "dmr_qr16_ml",   BOBCAT_SHORT_DMR_QR16, BOBCAT_SHORT_ML,    0u },
    };

    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned nthreads = (hw == 0u) ? 8u : (hw > 128u ? 128u : hw);

    for (const ShortNullCell &cell : kCells) {
        CHECK(run_h1_sanity(&ctx, pol, cell));

        bobcat::golay::ProfileGeometry geom{};
        CHECK(bobcat::golay::get_profile_geometry(cell.profile, &geom));
        bobcat_golay_short_params_t p{};
        p.profile = cell.profile;
        p.algorithm = cell.algorithm;
        p.uap = cell.uap;

        std::atomic<uint64_t> false_accepts{0ULL};
        std::atomic<uint64_t> bad_statuses{0ULL};
        std::atomic<uint64_t> mutations{0ULL};

        std::vector<std::thread> workers;
        for (unsigned tid = 0u; tid < nthreads; ++tid) {
            workers.emplace_back([&, tid]() {
                std::vector<uint8_t> ws_vec(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
                uint8_t *ws64 = reinterpret_cast<uint8_t *>(
                    (reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});
                const bobcat_rw_t ws = { ws64, 524288u };

                const uint64_t begin_t = (kTrialsPerCell * tid) / nthreads;
                const uint64_t end_t = (kTrialsPerCell * (tid + 1u)) / nthreads;
                bobcat::test_util::SplitMix64 rng(
                    bobcat::test_util::b1_trial_seed("m1_short_null", cell.name, 0, "release", begin_t));

                alignas(64) int16_t data_q12[64];
                alignas(64) int16_t data_q8[64];
                alignas(64) int16_t ref_q12[kRefCount];
                alignas(64) int16_t ref_q8[kRefCount];

                uint8_t sink_data[8];
                bobcat_soft_result_t sink_rep;
                std::memset(sink_data, 0xA5, sizeof(sink_data));
                std::memset(&sink_rep, 0x5A, sizeof(sink_rep));

                uint64_t l_fa = 0ULL;
                uint64_t l_err = 0ULL;
                uint64_t l_mut = 0ULL;

                for (uint64_t tr = begin_t; tr < end_t; ++tr) {
                    if ((tr - begin_t) % 4096ULL == 0ULL && tr != begin_t) {
                        rng = bobcat::test_util::SplitMix64(
                            bobcat::test_util::b1_trial_seed("m1_short_null", cell.name, 0, "release", tr));
                    }

                    draw_pure_noise_q12(rng, gtbl, data_q12, geom.obs_bits);
                    draw_pure_noise_q12(rng, gtbl, ref_q12, kRefCount);

                    const bobcat_channel_model_t ch_h0{ (pol.tail_mode == BOBCAT_TAIL_CELL) ? bobcat::verify::matched_sigma2_q20(pol.es_n0_q20) : 524288u };
                    if (bobcat_quantize(&ctx, &ch_h0, { data_q12, geom.obs_bits * 2u }, 16u, { data_q8, geom.obs_bits * 2u }) != BOBCAT_OK ||
                        bobcat_quantize(&ctx, &ch_h0, { ref_q12, kRefCount * 2u }, 16u, { ref_q8, kRefCount * 2u }) != BOBCAT_OK) {
                        ++l_err;
                        continue;
                    }

                    bobcat_rx_t rx = { &pol, { data_q8, geom.obs_bits, 16u }, { ref_q8, kRefCount, 16u } };
                    const bobcat_status_t st = bobcat_golay_short_decode_soft(
                        &ctx, &p, &rx, ws, { sink_data, sizeof(sink_data) }, &sink_rep);

                    if (st == BOBCAT_OK) {
                        ++l_fa;
                        std::memset(sink_data, 0xA5, sizeof(sink_data));
                        std::memset(&sink_rep, 0x5A, sizeof(sink_rep));
                    } else if (st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) {
                        ++l_err;
                    } else {
                        for (size_t b = 0u; b < sizeof(sink_data); ++b) {
                            if (sink_data[b] != 0xA5u) { ++l_mut; break; }
                        }
                        const uint8_t *rp = reinterpret_cast<const uint8_t *>(&sink_rep);
                        for (size_t b = 0u; b < sizeof(sink_rep); ++b) {
                            if (rp[b] != 0x5Au) { ++l_mut; break; }
                        }
                    }
                }

                false_accepts.fetch_add(l_fa, std::memory_order_relaxed);
                bad_statuses.fetch_add(l_err, std::memory_order_relaxed);
                mutations.fetch_add(l_mut, std::memory_order_relaxed);
            });
        }
        for (auto &th : workers) {
            th.join();
        }

        CHECK(bad_statuses.load() == 0ULL);
        CHECK(mutations.load() == 0ULL);
        CHECK(false_accepts.load() == 0ULL);
        std::printf("  cell %-12s: 3,000,000 H0 trials -> 0 false accepts, 0 unverified commits\n", cell.name);
    }

    std::printf("PASS: test_golay_noise (30,000,000 independent H0 trials across 10 short decoder cells, 0 false accepts)\n");
    return 0;
}
