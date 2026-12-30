/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Multi-threaded shared immutable context & dispatch race test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"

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
    bobcat_channel_model_t shared_ch;
    alignas(64) uint8_t plan_storage[4096];
    const bobcat_plan_t *shared_plan;
    bobcat_verify_policy_t plan_pol;
};

static void *worker_fn(void *arg) {
    const auto *env = static_cast<const SharedEnv *>(arg);
    void *local_ws_ptr = nullptr;
    CHECK(posix_memalign(&local_ws_ptr, 64u, 524288u) == 0 && local_ws_ptr != nullptr);
    uint8_t *local_ws = static_cast<uint8_t *>(local_ws_ptr);
    const int16_t q12_in[6] = { 0, 256, 4096, -4096, 32767, -32768 };
    const int8_t exp_w8[6] = { 0, 3, 46, -46, 127, -127 };
    int8_t got_w8[6];

    const bobcat_candidate_t list[2] = {
        { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u },
        { -1310720, -1310720, 1u, BOBCAT_CHECK_REENCODE, 0u, 0u }
    };
    const bobcat_evidence_t ev = {
        BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1310720
    };

    for (size_t it = 0u; it < 4000u; ++it) {
        const bobcat_isa_t det = bobcat_sd_detected_isa();
        CHECK(det >= BOBCAT_ISA_SCALAR && det <= BOBCAT_ISA_WASM_SIMD128);

        bobcat_context_t own_ctx{};
        CHECK(bobcat_context_init(&own_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        const bobcat_context_t *use_ctx = ((it & 1u) == 0u) ? &env->shared_ctx : &own_ctx;

        CHECK(bobcat_quantize(use_ctx, &env->shared_ch, { q12_in, sizeof(q12_in) }, 8u,
                              { got_w8, sizeof(got_w8) }) == BOBCAT_OK);
        CHECK(memcmp(got_w8, exp_w8, sizeof(exp_w8)) == 0);

        bobcat_verify_result_t vr{};
        CHECK(bobcat_verify(use_ctx, &env->shared_pol, &ev, list, 2u,
                            { local_ws, 384u }, &vr) == BOBCAT_OK);
        CHECK(vr.log_post_ratio == 1245184 && vr.accepted == 1u);

        if ((it & 15u) == 0u) {
            bobcat_geometry_t geom{};
            CHECK(bobcat_plan_geometry(env->shared_plan, &geom) == BOBCAT_OK && geom.wire_bits == 15u);
            const uint8_t msg = static_cast<uint8_t>((it & 31u) << 3u);
            uint8_t cw[2]{};
            CHECK(bobcat_plan_encode(env->shared_plan, { &msg, 1u }, { local_ws, 524288u }, { cw, 2u }) == BOBCAT_OK);
            uint8_t hdec = 0xFFu, sdec = 0xFFu;
            bobcat_hard_result_t hr{};
            bobcat_soft_result_t sr{};
            CHECK(bobcat_plan_decode(env->shared_plan, { cw, 2u }, { nullptr, 0u }, { local_ws, 524288u },
                                     { &hdec, 1u }, &hr, 1u) == BOBCAT_OK && hdec == msg);
            int16_t llrs[15], ref16[16];
            for (int b = 0; b < 15; ++b) llrs[b] = ((cw[b >> 3] >> (7 - (b & 7))) & 1u) ? -3200 : 3200;
            for (int b = 0; b < 16; ++b) ref16[b] = 3200;
            const bobcat_rx_t rx{ &env->plan_pol, { llrs, 15u, 16u }, { ref16, 16u, 16u } };
            CHECK(bobcat_plan_decode_soft(env->shared_plan, &rx, { nullptr, 0u }, { local_ws, 524288u },
                                          { &sdec, 1u }, &sr, 1u) == BOBCAT_OK && sdec == msg && sr.verify.accepted == 1u);
        }
    }
    free(local_ws_ptr);
    return nullptr;
}

int main() {
    SharedEnv env{};
    CHECK(bobcat_context_init(&env.shared_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&env.shared_pol) == BOBCAT_OK);
    env.shared_ch.sigma2_q20 = 524288u;
    env.shared_pol.odds_bits = 19u;
    CHECK(bobcat_verify_policy_init(&env.plan_pol) == BOBCAT_OK);
    env.plan_pol.odds_bits = 4u;
    bobcat_golay_short_params_t qp{ BOBCAT_SHORT_QR_FORMAT, BOBCAT_SHORT_ML, 0u, 0u, 1u, 0ULL };
    const bobcat_plan_spec_t qspec = bobcat_plan_for_golay_short(&qp);
    size_t pbytes = 0u;
    CHECK(bobcat_plan_storage_bytes(&qspec, &pbytes) == BOBCAT_OK && pbytes <= sizeof(env.plan_storage));
    CHECK(bobcat_plan_init(&env.shared_ctx, &qspec, { env.plan_storage, pbytes }, &env.shared_plan) == BOBCAT_OK && env.shared_plan != nullptr);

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
