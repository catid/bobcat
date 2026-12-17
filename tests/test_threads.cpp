/*
 * Bobcat (BOBCAT_1.0) — Multi-threaded shared immutable context & dispatch race test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

struct SharedEnv {
    bobcat_context_t shared_ctx;
    bobcat_verify_policy_t shared_pol;
};

static void *worker_fn(void *arg) {
    const auto *env = static_cast<const SharedEnv *>(arg);
    alignas(64) uint8_t local_ws[512];
    const int16_t q12_in[6] = { 0, 256, 4096, -4096, 32767, -32768 };
    const int8_t exp_w8[6] = { 0, 3, 46, -46, 127, -127 };
    int8_t got_w8[6];

    const bobcat_candidate_t list[2] = {
        { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u },
        { -1310720, -1310720, 1u, BOBCAT_CHECK_REENCODE, 0u, 0u }
    };
    const bobcat_evidence_t ev = {
        sizeof(ev), BOBCAT_ABI_VERSION, BOBCAT_V_COMPLETE, 0u, BOBCAT_LOG_ZERO, 1310720
    };

    for (size_t it = 0u; it < 4000u; ++it) {
        const bobcat_isa_t det = bobcat_detected_isa();
        CHECK(det >= BOBCAT_ISA_SCALAR && det <= BOBCAT_ISA_NEON);

        bobcat_context_t own_ctx{};
        CHECK(bobcat_context_init(&own_ctx, sizeof(own_ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        const bobcat_context_t *use_ctx = ((it & 1u) == 0u) ? &env->shared_ctx : &own_ctx;

        CHECK(bobcat_quantize(use_ctx, &env->shared_pol, { q12_in, sizeof(q12_in) }, 8u,
                              { got_w8, sizeof(got_w8) }) == BOBCAT_OK);
        CHECK(memcmp(got_w8, exp_w8, sizeof(exp_w8)) == 0);

        bobcat_verify_result_t vr{};
        CHECK(bobcat_verify(use_ctx, &env->shared_pol, &ev, list, 2u,
                            { local_ws, 384u }, &vr) == BOBCAT_OK);
        CHECK(vr.log_post_ratio == 1245184 && vr.accepted == 1u);
    }
    return nullptr;
}

int main() {
    SharedEnv env{};
    CHECK(bobcat_context_init(&env.shared_ctx, sizeof(env.shared_ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&env.shared_pol, sizeof(env.shared_pol)) == BOBCAT_OK);
    env.shared_pol.odds_bits = 19u;

    static constexpr size_t kThreads = 16u;
    pthread_t tids[kThreads];
    for (size_t i = 0u; i < kThreads; ++i) {
        CHECK(pthread_create(&tids[i], nullptr, &worker_fn, &env) == 0);
    }
    for (size_t i = 0u; i < kThreads; ++i) {
        CHECK(pthread_join(tids[i], nullptr) == 0);
    }

    printf("PASS: test_threads (16 threads x 4,000 shared/private operations race-free)\n");
    return 0;
}
