/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — BHF1 / bobcat_vara_hf H0 Null-Noise & Zero-False-ACK Suite (up to 60M)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"

#include <atomic>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

namespace {

struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    inline uint64_t next() noexcept {
        uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31u);
    }
};

struct NoiseJob {
    uint64_t total_trials;
    uint32_t num_threads;
    std::atomic<uint64_t> false_ctrl_accepts{0};
    std::atomic<uint64_t> false_data_accepts{0};
    std::atomic<uint64_t> false_ack_accepts{0};
    std::atomic<uint64_t> ctrl_wava_done{0};
    std::atomic<uint64_t> ctrl_ebch_done{0};
    std::atomic<uint64_t> data_done{0};
    std::atomic<uint64_t> ack_done{0};
    std::atomic<uint32_t> worker_errors{0};
};

struct WorkerCtx {
    NoiseJob *job;
    uint32_t tid;
};

static void *noise_worker(void *arg_ptr) {
    WorkerCtx *wc = static_cast<WorkerCtx *>(arg_ptr);
    NoiseJob *job = wc->job;
    const uint64_t base = (job->total_trials * wc->tid) / job->num_threads;
    const uint64_t end = (job->total_trials * (wc->tid + 1u)) / job->num_threads;

    bobcat_context_t ctx{};
    if (bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK) {
        job->worker_errors.fetch_add(1u);
        return nullptr;
    }

    bobcat_verify_policy_t pol{};
    if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) {
        job->worker_errors.fetch_add(1u);
        return nullptr;
    }
    pol.fa_bits = 24u;
    pol.odds_bits = 20u;
    pol.looks = 2u;

    void *ws_mem = nullptr;
    void *st_mem = nullptr;
    if (posix_memalign(&ws_mem, 64u, 2097152u) != 0 ||
        posix_memalign(&st_mem, 64u, 8704u) != 0) {
        free(ws_mem);
        free(st_mem);
        job->worker_errors.fetch_add(1u);
        return nullptr;
    }

    bobcat_vara_hf_params_t p{};
    p.k = 128u;
    p.rate = BOBCAT_RATE_7_8;
    p.control = BOBCAT_CONTROL_WAVA;
    p.session = 0x5A5Au;
    p.sequence = 0xA5A5u;

    // Also pre-encode a foreign-session codeword for independently-triggered interference tests!
    bobcat_vara_hf_params_t p_foreign = p;
    p_foreign.session = 0x9999u;
    p_foreign.sequence = 0x7777u;
    bobcat_round_t rnd_foreign = { BOBCAT_HF_DATA, 0u, 0u, 0x9999u, 0x7777u, 128u, BOBCAT_RATE_7_8 };
    uint8_t foreign_ctrl[16] = {};
    if (bobcat_vara_hf_control_encode(&ctx, &p_foreign, &rnd_foreign, { ws_mem, 2097152u }, { foreign_ctrl, 16u }) != BOBCAT_OK) {
        free(ws_mem);
        free(st_mem);
        job->worker_errors.fetch_add(1u);
        return nullptr;
    }

    SplitMix64 rng(0x48464E554C4C2026ULL ^ (static_cast<uint64_t>(wc->tid + 1u) * 0x9E3779B97F4A7C15ULL));

    int8_t data_w8[160];
    int8_t ref_w8[128];
    bobcat_round_t dec_rnd{};
    bobcat_soft_result_t rep{};
    const uint8_t trusted6[6] = { 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC };

    for (uint64_t t = base; t < end; ++t) {
        // Fill 128 reference LLRs and 128/147 data LLRs under H0 fair independent signs
        // Half pure uniform/impulsive magnitudes with fair signs, half independently-triggered foreign interference
        // (Note: on every 64th trial also exercise eBCH control & bulk HARQ decode+ack!)
        const bool foreign_mode = ((t & 3ULL) == 3ULL);
        for (uint32_t i = 0u; i < 128u; i += 8u) {
            uint64_t w = rng.next();
            for (uint32_t b = 0u; b < 8u; ++b) {
                const int8_t mag = static_cast<int8_t>(16 + ((w >> (b * 8u)) & 0x6Fu));
                const bool neg = (((w >> (b * 8u + 7u)) & 1ULL) != 0ULL);
                // Even if reference happens to trigger (e.g. post-trigger interference on 1/8 of trials), data signs are H0/foreign!
                if (foreign_mode) {
                    ref_w8[i + b] = mag; // post-trigger synced reference + foreign-session codeword!
                } else {
                    ref_w8[i + b] = neg ? static_cast<int8_t>(-mag) : mag;
                }
            }
        }

        if (foreign_mode) {
            for (uint32_t i = 0u; i < 128u; ++i) {
                const uint32_t bit = (foreign_ctrl[i >> 3u] >> (7u - (i & 7u))) & 1u;
                data_w8[i] = bit ? -100 : 100;
            }
        } else {
            for (uint32_t i = 0u; i < 152u; i += 8u) {
                uint64_t w = rng.next();
                for (uint32_t b = 0u; b < 8u; ++b) {
                    const int8_t mag = static_cast<int8_t>(8 + ((w >> (b * 8u)) & 0x77u));
                    const bool neg = (((w >> (b * 8u + 7u)) & 1ULL) != 0ULL);
                    data_w8[i + b] = neg ? static_cast<int8_t>(-mag) : mag;
                }
            }
        }

        // Balance 1/16 eBCH so 60M elevated reaches 3.75M >= 3M eBCH control trials!
        p.control = ((t & 15ULL) == 0ULL) ? BOBCAT_CONTROL_EBCH : BOBCAT_CONTROL_WAVA;
        pol.looks = (p.control == BOBCAT_CONTROL_EBCH) ? 2u : 1u;

        bobcat_round_t rnd_snap{};
        bobcat_soft_result_t rep_snap{};
        memset(&dec_rnd, 0xA5, sizeof(dec_rnd));
        memset(&rnd_snap, 0xA5, sizeof(rnd_snap));
        memset(&rep, 0x5A, sizeof(rep));
        memset(&rep_snap, 0x5A, sizeof(rep_snap));

        bobcat_rx_t rx_ctrl = { &pol, { data_w8, 128u, 8u }, { ref_w8, 128u, 8u } };
        bobcat_status_t cst = bobcat_vara_hf_control_decode(&ctx, &p, &rx_ctrl, { ws_mem, 2097152u }, &dec_rnd, &rep);
        if (cst == BOBCAT_OK) {
            job->false_ctrl_accepts.fetch_add(1u);
        } else if ((cst != BOBCAT_ERR_REJECTED_UNVERIFIED && cst != BOBCAT_ERR_UNCORRECTABLE) ||
                   memcmp(&dec_rnd, &rnd_snap, sizeof(dec_rnd)) != 0 ||
                   memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
            job->worker_errors.fetch_add(1u);
        }
        if (p.control == BOBCAT_CONTROL_EBCH) job->ctrl_ebch_done.fetch_add(1u, std::memory_order_relaxed);
        else job->ctrl_wava_done.fetch_add(1u, std::memory_order_relaxed);

        if ((t & 15ULL) == 0ULL && !foreign_mode) {
            pol.looks = 40u;
            bobcat_vara_state_t *vs = nullptr;
            if (bobcat_vara_hf_init(&ctx, &p, &pol, { st_mem, 4608u }, &vs) != BOBCAT_OK) {
                job->worker_errors.fetch_add(1u);
            } else {
                bobcat_round_t r0 = { BOBCAT_HF_DATA, 0u, 0u, p.session, p.sequence, 128u, BOBCAT_RATE_7_8 };
                bobcat_rx_t rx_d = { &pol, { data_w8, 147u, 8u }, { ref_w8, 128u, 8u } };
                if (bobcat_vara_hf_combine(&ctx, vs, &r0, &rx_d, { ws_mem, 2097152u }) != BOBCAT_OK) {
                    job->worker_errors.fetch_add(1u);
                } else {
                    alignas(64) uint8_t st_snap[4608];
                    memcpy(st_snap, st_mem, 4608u);
                    uint8_t out6[6], out6_snap[6];
                    memset(out6, 0xC3, sizeof(out6));
                    memset(out6_snap, 0xC3, sizeof(out6_snap));
                    memset(&rep, 0x5A, sizeof(rep));
                    const bobcat_status_t dst = bobcat_vara_hf_decode(&ctx, vs, { ws_mem, 2097152u }, { out6, 6u }, &rep);
                    if (dst == BOBCAT_OK) {
                        job->false_data_accepts.fetch_add(1u);
                    } else if ((dst != BOBCAT_ERR_REJECTED_UNVERIFIED && dst != BOBCAT_ERR_UNCORRECTABLE) ||
                               memcmp(out6, out6_snap, sizeof(out6)) != 0 ||
                               memcmp(&rep, &rep_snap, sizeof(rep)) != 0 ||
                               memcmp(st_mem, st_snap, 4608u) != 0) {
                        job->worker_errors.fetch_add(1u);
                    }
                    job->data_done.fetch_add(1u, std::memory_order_relaxed);

                    uint8_t ack16[16], ack16_snap[16];
                    memset(ack16, 0x77, sizeof(ack16));
                    memset(ack16_snap, 0x77, sizeof(ack16_snap));
                    const bobcat_status_t ast = bobcat_vara_hf_ack(&ctx, vs, { trusted6, 6u }, { ws_mem, 2097152u }, { ack16, 16u });
                    if (ast == BOBCAT_OK) {
                        job->false_ack_accepts.fetch_add(1u);
                    } else if ((ast != BOBCAT_ERR_REJECTED_UNVERIFIED && ast != BOBCAT_ERR_UNCORRECTABLE) ||
                               memcmp(ack16, ack16_snap, sizeof(ack16)) != 0 ||
                               memcmp(st_mem, st_snap, 4608u) != 0) {
                        job->worker_errors.fetch_add(1u);
                    }
                    job->ack_done.fetch_add(1u, std::memory_order_relaxed);
                }
            }
        }
    }

    free(st_mem);
    free(ws_mem);
    return nullptr;
}

} // namespace

int main(int argc, char **argv) {
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    uint64_t total_trials = 16000ULL;
    uint32_t num_threads = 8u;
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
    uint64_t total_trials = 16000ULL;
    uint32_t num_threads = 8u;
#  else
    uint64_t total_trials = 300000ULL;
    uint32_t num_threads = 16u;
#  endif
#else
    uint64_t total_trials = 300000ULL;
    uint32_t num_threads = 16u;
#endif
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--elevated-60m") == 0) {
            total_trials = 60000000ULL;
            num_threads = 32u;
        } else if (strncmp(argv[i], "--trials=", 9) == 0) {
            total_trials = strtoull(argv[i] + 9, nullptr, 10);
        } else if (strncmp(argv[i], "--threads=", 10) == 0) {
            num_threads = static_cast<uint32_t>(strtoul(argv[i] + 10, nullptr, 10));
        }
    }
    if (total_trials == 0ULL) {
        fprintf(stderr, "ERROR: --trials must be > 0\n");
        return 2;
    }
    if (num_threads < 1u) num_threads = 1u;
    if (num_threads > 64u) num_threads = 64u;

    NoiseJob job{};
    job.total_trials = total_trials;
    job.num_threads = num_threads;

    pthread_t th[64];
    WorkerCtx wctx[64];
    for (uint32_t t = 0u; t < num_threads; ++t) {
        wctx[t].job = &job;
        wctx[t].tid = t;
        CHECK(pthread_create(&th[t], nullptr, &noise_worker, &wctx[t]) == 0);
    }
    for (uint32_t t = 0u; t < num_threads; ++t) {
        CHECK(pthread_join(th[t], nullptr) == 0);
    }

    CHECK(job.worker_errors.load() == 0u);
    CHECK(job.false_ctrl_accepts.load() == 0ULL);
    CHECK(job.false_data_accepts.load() == 0ULL);
    CHECK(job.false_ack_accepts.load() == 0ULL);

    // Deterministic wrong-ACK safety test on actual valid signal with intentionally mismatched reference
    {
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.fa_bits = 24u;
        pol.odds_bits = 20u;
        pol.looks = 40u;

        void *ws_mem = nullptr, *st_mem = nullptr;
        CHECK(posix_memalign(&ws_mem, 64u, 2097152u) == 0);
        CHECK(posix_memalign(&st_mem, 64u, 4608u) == 0);

        bobcat_vara_hf_params_t p = { 128u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x1122u, 0x3344u };
        const uint8_t true_pay[6] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE };
        bobcat_round_t r0 = { BOBCAT_HF_DATA, 0u, 0u, p.session, p.sequence, 128u, BOBCAT_RATE_1_2 };
        uint8_t tx[32] = {};
        CHECK(bobcat_vara_hf_encode(&ctx, &p, &r0, { true_pay, 6u }, { ws_mem, 2097152u }, { tx, 32u }) == BOBCAT_OK);

        int16_t llrs[256], ref_l[128];
        for (uint32_t i = 0u; i < 256u; ++i) llrs[i] = ((tx[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -3000 : 3000;
        for (uint32_t i = 0u; i < 128u; ++i) ref_l[i] = 3000;

        bobcat_vara_state_t *vs = nullptr;
        CHECK(bobcat_vara_hf_init(&ctx, &p, &pol, { st_mem, 4608u }, &vs) == BOBCAT_OK);
        bobcat_rx_t rx = { &pol, { llrs, 256u, 16u }, { ref_l, 128u, 16u } };
        CHECK(bobcat_vara_hf_combine(&ctx, vs, &r0, &rx, { ws_mem, 2097152u }) == BOBCAT_OK);

        // Test all 48 single-bit perturbations of trusted_payload -> 0 wrong ACKs & 0 state mutations!
        alignas(64) uint8_t det_st_snap[4608];
        memcpy(det_st_snap, st_mem, 4608u);
        for (uint32_t bit = 0u; bit < 48u; ++bit) {
            uint8_t bad_pay[6];
            memcpy(bad_pay, true_pay, 6u);
            bad_pay[bit >> 3u] ^= static_cast<uint8_t>(1u << (bit & 7u));
            uint8_t ack16[16];
            memset(ack16, 0x77, 16u);
            CHECK(bobcat_vara_hf_ack(&ctx, vs, { bad_pay, 6u }, { ws_mem, 2097152u }, { ack16, 16u }) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            for (uint32_t b = 0u; b < 16u; ++b) CHECK(ack16[b] == 0x77u);
            CHECK(memcmp(st_mem, det_st_snap, 4608u) == 0);
        }

        free(st_mem);
        free(ws_mem);
    }

    const uint64_t n_cw = job.ctrl_wava_done.load();
    const uint64_t n_ce = job.ctrl_ebch_done.load();
    const uint64_t n_dt = job.data_done.load();
    const uint64_t n_ak = job.ack_done.load();
    const uint64_t exp_ce = (total_trials + 15ULL) / 16ULL;
    const uint64_t exp_cw = total_trials - exp_ce;
    const uint64_t exp_dt = exp_ce; // (t & 15) == 0 implies (t & 3) == 0 (!foreign_mode)
    CHECK(n_cw + n_ce == total_trials);
    CHECK(n_ce == exp_ce && n_cw == exp_cw && n_dt == exp_dt && n_ak == exp_dt);
    if (total_trials >= 2ULL) {
        CHECK(n_cw > 0ULL && n_ce > 0ULL && n_dt > 0ULL);
    }
    const double p95_cw = (n_cw > 0u) ? (1.0 - pow(0.05, 1.0 / static_cast<double>(n_cw))) : 1.0;
    const double p95_ce = (n_ce > 0u) ? (1.0 - pow(0.05, 1.0 / static_cast<double>(n_ce))) : 1.0;
    const double p95_dt = (n_dt > 0u) ? (1.0 - pow(0.05, 1.0 / static_cast<double>(n_dt))) : 1.0;
    printf("PASS: test_vara_hf_noise (wava_ctrl=%llu p95=%.3e, ebch_ctrl=%llu p95=%.3e, data=%llu p95=%.3e, ack=%llu, 0 false accepts, 0 unexpected statuses)\n",
           static_cast<unsigned long long>(n_cw), p95_cw,
           static_cast<unsigned long long>(n_ce), p95_ce,
           static_cast<unsigned long long>(n_dt), p95_dt,
           static_cast<unsigned long long>(n_ak));
    return 0;
}
