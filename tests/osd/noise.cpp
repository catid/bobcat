/*
 * Bobcat (BOBCAT_1.0) — 3,000,000 independent H0 null-noise trials for bobcat_osd (0 false accepts)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"

#include <atomic>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

namespace {

static constexpr uint32_t kNumThreads = 30u;
static constexpr uint32_t kTotalTrials = 3000000u;
static constexpr uint32_t kTrialsPerThread = kTotalTrials / kNumThreads; // 100,000 per thread

static uint64_t splitmix64(uint64_t *state) noexcept {
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31u);
}

struct NoiseWorkerArg {
    const bobcat_context_t *ctx;
    uint32_t tid;
    std::atomic<uint64_t> *false_accepts;
};

static void *noise_worker(void *raw) {
    const NoiseWorkerArg *arg = static_cast<const NoiseWorkerArg *>(raw);
    alignas(64) uint8_t ws[131072];

    bobcat_verify_policy_t pol_analytic{};
    CHECK(bobcat_verify_policy_init(&pol_analytic, sizeof(pol_analytic)) == BOBCAT_OK);
    pol_analytic.fa_bits = 20u;
    pol_analytic.odds_bits = 10u;

    bobcat_verify_policy_t pol_cell = pol_analytic;
    pol_cell.tail_mode = BOBCAT_TAIL_CELL;

    bobcat_verify_policy_t pol_ref = pol_cell;
    pol_ref.model = BOBCAT_MODEL_REFERENCE;

    // Rotate across all 4 named OSD profiles (orders 1 & 2 so 3,000,000 complete decision trials run fast!)
    bobcat_osd_params_t profiles[4]{};
    const uint32_t p_ids[4] = { BOBCAT_OSD_QR1H, BOBCAT_OSD_QR2H, BOBCAT_OSD_EBCH128, BOBCAT_OSD_IL2P15 };
    const uint32_t p_ns[4]  = { 208u, 352u, 128u, 120u };
    const uint32_t p_ks[4]  = {  72u, 128u,  64u, 104u };
    const uint32_t p_ord[4] = {   1u,   1u,   2u,   1u };
    bobcat_verify_policy_t pol_cells[4]{};
    bobcat_verify_policy_t pol_refs[4]{};
    for (uint32_t i = 0u; i < 4u; ++i) {
        profiles[i].struct_bytes = sizeof(bobcat_osd_params_t);
        profiles[i].abi_version = BOBCAT_ABI_VERSION;
        profiles[i].profile = p_ids[i];
        profiles[i].order = p_ord[i];
        profiles[i].n = p_ns[i];
        profiles[i].k = p_ks[i];
        const bobcat::verify::DecoderCellSpec otag = bobcat::verify::make_osd_cell_tag(p_ids[i], p_ns[i], p_ks[i], p_ord[i]);
        pol_cells[i] = pol_cell;
        pol_cells[i].calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(otag, &pol_cells[i]);
        CHECK(pol_cells[i].calibration_id != 0u);
        pol_refs[i] = pol_ref;
        pol_refs[i].calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(otag, &pol_refs[i]);
        CHECK(pol_refs[i].calibration_id != 0u);
    }

    uint64_t rng = 0x4E554C4C05D00000ULL ^ (static_cast<uint64_t>(arg->tid + 1u) * 0x9e3779b97f4a7c15ULL);
    int16_t llrs[352];
    int16_t ref_llrs[32];
    uint8_t dec[16];
    uint8_t dec_guard[16];
    memset(dec, 0xAA, sizeof(dec));
    memset(dec_guard, 0xAA, sizeof(dec_guard));
    bobcat_result_t rep{};

    for (uint32_t t = 0u; t < kTrialsPerThread; ++t) {
        const bobcat_osd_params_t &p = profiles[t & 3u];
        // Generate H0 pure null noise: arbitrary positive magnitudes with independent fair-coin signs!
        uint64_t sign_bits = 0ULL;
        for (uint32_t j = 0u; j < p.n; ++j) {
            if ((j & 63u) == 0u) {
                sign_bits = splitmix64(&rng);
            }
            const int16_t mag = static_cast<int16_t>(256 + ((j * 97u + t * 13u) & 2047u));
            llrs[j] = ((sign_bits >> (j & 63u)) & 1ULL) ? static_cast<int16_t>(-mag) : mag;
        }

        const uint32_t mode_sel = t % 3u;
        bobcat_rx_t rx{};
        rx.data = { llrs, p.n, 16u, 0u };
        if (mode_sel == 0u) {
            rx.policy = &pol_analytic;
        } else if (mode_sel == 1u) {
            rx.policy = &pol_cells[t & 3u];
        } else {
            rx.policy = &pol_refs[t & 3u];
            const uint64_t ref_signs = splitmix64(&rng);
            for (uint32_t r = 0u; r < 32u; ++r) {
                const int16_t rmag = 1024;
                ref_llrs[r] = ((ref_signs >> r) & 1ULL) ? static_cast<int16_t>(-rmag) : rmag;
            }
            rx.reference = { ref_llrs, 32u, 16u, 0u };
        }

        const bobcat_status_t st = bobcat_osd_decode(
            arg->ctx, &p, &rx, { ws, sizeof(ws) }, { dec, p.k / 8u }, &rep);
        if (st == BOBCAT_OK) {
            arg->false_accepts->fetch_add(1ULL, std::memory_order_relaxed);
        } else {
            CHECK(st == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(memcmp(dec, dec_guard, p.k / 8u) == 0);
        }
    }
    return nullptr;
}

} // namespace

int main() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    std::atomic<uint64_t> false_accepts{0ULL};
    pthread_t threads[kNumThreads];
    NoiseWorkerArg args[kNumThreads];

    for (uint32_t i = 0u; i < kNumThreads; ++i) {
        args[i] = { &ctx, i, &false_accepts };
        CHECK(pthread_create(&threads[i], nullptr, &noise_worker, &args[i]) == 0);
    }
    for (uint32_t i = 0u; i < kNumThreads; ++i) {
        CHECK(pthread_join(threads[i], nullptr) == 0);
    }

    const uint64_t fa = false_accepts.load();
    printf("test_osd_noise: %u independent H0 null-noise trials -> %llu false accepts\n",
           kTotalTrials, static_cast<unsigned long long>(fa));
    CHECK(fa == 0ULL);
    return 0;
}
