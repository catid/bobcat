/*
 * Bobcat (BOBCAT_1.0) — 3,100,000-Trial H0 Null-Noise False-Acceptance Gate (Viterbi/WAVA/CCSDS/MLSE)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "../../tests/verify/prng_sha256.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#  define BOBCAT_VIT_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#  if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#    define BOBCAT_VIT_SANITIZER_ACTIVE 1
#  endif
#endif

namespace {

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

struct PrecomputedNoiseLut {
    int16_t q8_lut[65536];

    void init(const bobcat_context_t *ctx, const bobcat_verify_policy_t &pol, double sigma) {
        const double scale = sigma * std::sqrt(2.0);
        int16_t q12_samples[65536];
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
            const int16_t mag = bobcat::test_util::round_q12_clamped(static_cast<double>(0.5L * (lo + hi)));
            const int16_t pos = (mag < 0) ? 0 : mag;
            q12_samples[u] = pos;
            q12_samples[32768u + u] = static_cast<int16_t>(-pos);
        }
        REQUIRE(bobcat_quantize(
                    ctx, &pol,
                    { q12_samples, 32768u * sizeof(int16_t) },
                    16u,
                    { q8_lut, 32768u * sizeof(int16_t) }) == BOBCAT_OK);
        REQUIRE(bobcat_quantize(
                    ctx, &pol,
                    { q12_samples + 32768u, 32768u * sizeof(int16_t) },
                    16u,
                    { q8_lut + 32768u, 32768u * sizeof(int16_t) }) == BOBCAT_OK);
    }

    inline void draw_q8(bobcat::test_util::SplitMix64 &rng, int16_t *dst, size_t count) const noexcept {
        size_t i = 0u;
        while (i < count) {
            uint64_t r = rng.next();
            for (uint32_t k = 0u; k < 4u && i < count; ++k, ++i) {
                dst[i] = q8_lut[r & 0xFFFFu];
                r >>= 16u;
            }
        }
    }
};

static void *alloc_ws(size_t bytes) {
    void *ptr = nullptr;
    REQUIRE(posix_memalign(&ptr, 64u, bytes) == 0);
    return ptr;
}

struct FamilyCell {
    const char *name;
    uint32_t kind; // 0 = viterbi_wava, 1 = ccsds, 2 = fm0, 3 = miller
    uint64_t release_trials;
    uint64_t san_trials;
    bobcat_viterbi_wava_params_t vp;
    bobcat_mlse_params_t mp;
    size_t obs_count;
    size_t out_bytes;
};

} // namespace

int main() {
    bobcat_context_t ctx{};
    REQUIRE(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 12u;
    pol.looks = 1u;

    PrecomputedNoiseLut noise_lut{};
    noise_lut.init(&ctx, pol, std::sqrt(0.5));

    FamilyCell cells[6]{};

    // 1. K=9 4-pass tail-biting WAVA (64 data bits -> 128 obs)
    cells[0].name = "k9_wava4";
    cells[0].kind = 0u;
    cells[0].release_trials = 650000ULL;
    cells[0].san_trials = 8000ULL;
    cells[0].vp = { sizeof(bobcat_viterbi_wava_params_t), BOBCAT_ABI_VERSION, 9u, 64u, 0x1afu, 0x11du,
                    0u, BOBCAT_TAIL_BITING, 1ULL, 1u, 1u, BOBCAT_TRELLIS_RAW, 0u, 0u, 0u };
    cells[0].obs_count = 128u;
    cells[0].out_bytes = 8u;

    // 2. M17 LSF K=5 list=8 (240 data bits -> 368 obs, 28 output bytes)
    cells[1].name = "m17_lsf_l8";
    cells[1].kind = 0u;
    cells[1].release_trials = 400000ULL;
    cells[1].san_trials = 6000ULL;
    cells[1].vp = { sizeof(bobcat_viterbi_wava_params_t), BOBCAT_ABI_VERSION, 5u, 240u, 0x19u, 0x17u,
                    0u, BOBCAT_ZERO_TAIL, 0x1bbbbbbbbbbbbbbbULL, 61u, 8u, BOBCAT_TRELLIS_M17_LSF, 0u, 0u, 0u };
    cells[1].obs_count = 368u;
    cells[1].out_bytes = 28u;

    // 3. RAW K=7 CCSDS list=8 (64 data bits -> 140 obs)
    cells[2].name = "k7_raw_l8";
    cells[2].kind = 0u;
    cells[2].release_trials = 450000ULL;
    cells[2].san_trials = 6000ULL;
    cells[2].vp = { sizeof(bobcat_viterbi_wava_params_t), BOBCAT_ABI_VERSION, 7u, 64u, 0x4fu, 0x6du,
                    2u, BOBCAT_ZERO_TAIL, 1ULL, 1u, 8u, BOBCAT_TRELLIS_RAW, 0u, 0u, 0u };
    cells[2].obs_count = 140u;
    cells[2].out_bytes = 8u;

    // 4. Concatenated CCSDS_RS I=1 list=32 (2040 inner bits -> 4092 obs, 223 output bytes)
    cells[3].name = "ccsds_rs_i1";
    cells[3].kind = 1u;
    cells[3].release_trials = 100000ULL;
    cells[3].san_trials = 1500ULL;
    cells[3].vp = { sizeof(bobcat_viterbi_wava_params_t), BOBCAT_ABI_VERSION, 7u, 2040u, 0x4fu, 0x6du,
                    2u, BOBCAT_ZERO_TAIL, 1ULL, 1u, 32u, BOBCAT_TRELLIS_CCSDS_RS, 1u, 0u, 0u };
    cells[3].obs_count = 4092u;
    cells[3].out_bytes = 223u;

    // 5. FM0 MLSE list=8 (64 data bits -> 128 obs)
    cells[4].name = "fm0_mlse_l8";
    cells[4].kind = 2u;
    cells[4].release_trials = 750000ULL;
    cells[4].san_trials = 10000ULL;
    cells[4].mp = { sizeof(bobcat_mlse_params_t), BOBCAT_ABI_VERSION, BOBCAT_FM0, 64u, 1u, 8u, 1u, 0u };
    cells[4].obs_count = 128u;
    cells[4].out_bytes = 8u;

    // 6. Miller M=4 MLSE list=8 (64 data bits -> 128 obs)
    cells[5].name = "miller_mlse_l8";
    cells[5].kind = 3u;
    cells[5].release_trials = 750000ULL;
    cells[5].san_trials = 10000ULL;
    cells[5].mp = { sizeof(bobcat_mlse_params_t), BOBCAT_ABI_VERSION, BOBCAT_MILLER, 64u, 4u, 8u, 1u, 1u };
    cells[5].obs_count = 128u;
    cells[5].out_bytes = 8u;
    // Total Release trials = 650k + 400k + 450k + 100k + 750k + 750k = 3,100,000 (>= 3,000,000)!

    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned nthreads = (hw == 0u) ? 8u : (hw > 64u ? 64u : hw);

    uint64_t cumulative_trials = 0ULL;

    for (size_t ci = 0u; ci < 6u; ++ci) {
        const FamilyCell &fc = cells[ci];
#if defined(BOBCAT_VIT_SANITIZER_ACTIVE)
        const uint64_t ntrials = fc.san_trials;
#else
        const uint64_t ntrials = fc.release_trials;
#endif
        cumulative_trials += ntrials;

        size_t ws_bytes = 0u;
        if (fc.kind <= 1u) {
            REQUIRE(bobcat_viterbi_wava_workspace_bytes(&fc.vp, &ws_bytes) == BOBCAT_OK);
        } else {
            REQUIRE(bobcat_mlse_workspace_bytes(&fc.mp, &ws_bytes) == BOBCAT_OK);
        }

        std::atomic<uint64_t> false_accepts{0ULL};
        std::atomic<uint64_t> bad_statuses{0ULL};
        std::atomic<uint64_t> mutations{0ULL};

        std::vector<std::thread> workers;
        workers.reserve(nthreads);

        for (unsigned tid = 0u; tid < nthreads; ++tid) {
            const uint64_t t0 = (ntrials * static_cast<uint64_t>(tid)) / static_cast<uint64_t>(nthreads);
            const uint64_t t1 = (ntrials * static_cast<uint64_t>(tid + 1u)) / static_cast<uint64_t>(nthreads);

            workers.emplace_back([&, t0, t1, ws_bytes]() {
                void *ws = alloc_ws(ws_bytes);
                std::vector<int16_t> llrs(fc.obs_count);
                uint8_t out_buf[256];
                uint8_t sentinel_buf[256];
                std::memset(out_buf, 0xCC, sizeof(out_buf));
                std::memset(sentinel_buf, 0xCC, sizeof(sentinel_buf));
                bobcat_result_t rep{};
                bobcat_result_t rep_sentinel{};
                std::memset(&rep, 0xCC, sizeof(rep));
                std::memset(&rep_sentinel, 0xCC, sizeof(rep_sentinel));

                uint64_t loc_fa = 0ULL;
                uint64_t loc_bad = 0ULL;
                uint64_t loc_mut = 0ULL;

                for (uint64_t tr = t0; tr < t1; ++tr) {
                    const uint64_t seed = bobcat::test_util::b1_trial_seed(
                        "m2_viterbi_null", fc.name, -9999, "release", tr);
                    bobcat::test_util::SplitMix64 rng(seed);
                    noise_lut.draw_q8(rng, llrs.data(), fc.obs_count);

                    bobcat_rx_t rx{};
                    rx.policy = &pol;
                    rx.data = { llrs.data(), fc.obs_count, 16u, 0u };

                    bobcat_status_t st = BOBCAT_ERR_INTERNAL;
                    if (fc.kind == 0u) {
                        st = bobcat_viterbi_wava_decode(
                            &ctx, &fc.vp, &rx, { ws, ws_bytes }, { out_buf, fc.out_bytes }, &rep);
                    } else if (fc.kind == 1u) {
                        st = bobcat_viterbi_wava_decode_ccsds(
                            &ctx, &fc.vp, &rx, { ws, ws_bytes }, { out_buf, fc.out_bytes }, &rep);
                    } else {
                        st = bobcat_mlse_decode(
                            &ctx, &fc.mp, &rx, { ws, ws_bytes }, { out_buf, fc.out_bytes }, &rep);
                    }

                    if (st == BOBCAT_OK) {
                        ++loc_fa;
                        std::memset(out_buf, 0xCC, sizeof(out_buf));
                        std::memset(&rep, 0xCC, sizeof(rep));
                    } else if (st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) {
                        ++loc_bad;
                    } else {
                        if (std::memcmp(out_buf, sentinel_buf, sizeof(out_buf)) != 0 ||
                            std::memcmp(&rep, &rep_sentinel, sizeof(rep)) != 0) {
                            ++loc_mut;
                            std::memset(out_buf, 0xCC, sizeof(out_buf));
                            std::memset(&rep, 0xCC, sizeof(rep));
                        }
                    }
                }

                false_accepts.fetch_add(loc_fa, std::memory_order_relaxed);
                bad_statuses.fetch_add(loc_bad, std::memory_order_relaxed);
                mutations.fetch_add(loc_mut, std::memory_order_relaxed);
                free(ws);
            });
        }

        for (auto &th : workers) {
            th.join();
        }

        std::printf("  [H0] %-16s trials=%llu false_accepts=%llu bad_status=%llu mutations=%llu\n",
                    fc.name,
                    static_cast<unsigned long long>(ntrials),
                    static_cast<unsigned long long>(false_accepts.load()),
                    static_cast<unsigned long long>(bad_statuses.load()),
                    static_cast<unsigned long long>(mutations.load()));
        REQUIRE(false_accepts.load() == 0ULL);
        REQUIRE(bad_statuses.load() == 0ULL);
        REQUIRE(mutations.load() == 0ULL);
    }

    std::printf("test_viterbi_noise: ALL PASSED (%llu total H0 null-noise trials, 0 false accepts)\n",
                static_cast<unsigned long long>(cumulative_trials));
    return 0;
}
