/*
 * Bobcat (BOBCAT_1.0) — BHF1 / bobcat_vara_hf Section 5.2 Latency Ceiling Benchmark
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__APPLE__)
#include <pthread.h>
#endif

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static inline uint64_t now_ns() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

int main() {
#if defined(__APPLE__)
    (void)pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 20u;
    pol.looks = 2u;

    void *ws_mem = nullptr, *st_mem = nullptr;
    CHECK(posix_memalign(&ws_mem, 64u, 2097152u) == 0);
    CHECK(posix_memalign(&st_mem, 64u, 66048u) == 0);
    bobcat_rw_t ws = { ws_mem, 2097152u };

    // 1. QRN 16 symbols x 32 tones, 9 pilots (Zen ceiling: 6.0 us)
    double us_qrn = 0.0;
    {
        bobcat_qrn_params_t qp = { sizeof(qp), BOBCAT_ABI_VERSION, 16u, 32u, 9u, 65536u, 16777216u, 0u };
        int16_t res[16 * 9], mat[16 * 32], llrs[16 * 32];
        uint32_t var[16];
        for (uint32_t i = 0u; i < 144u; ++i) res[i] = static_cast<int16_t>((i * 173u) % 900u - 450);
        for (uint32_t i = 0u; i < 512u; ++i) mat[i] = static_cast<int16_t>((i & 1u) ? -3800 : 3800);

#if defined(__APPLE__)
        // Let the scheduler ramp up before the first warm measurement.
        const uint64_t warm_start = now_ns();
        do {
            for (uint32_t w = 0u; w < 200u; ++w) {
                CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { res, sizeof(res) }, { mat, sizeof(mat) }, { var, sizeof(var) }, { llrs, sizeof(llrs) }) == BOBCAT_OK);
            }
        } while (now_ns() - warm_start < 20000000u);
#else
        for (uint32_t w = 0u; w < 200u; ++w) {
            CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { res, sizeof(res) }, { mat, sizeof(mat) }, { var, sizeof(var) }, { llrs, sizeof(llrs) }) == BOBCAT_OK);
        }
#endif
        const uint32_t iters = 4000u;
        const uint64_t t0 = now_ns();
        for (uint32_t it = 0u; it < iters; ++it) {
            CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { res, sizeof(res) }, { mat, sizeof(mat) }, { var, sizeof(var) }, { llrs, sizeof(llrs) }) == BOBCAT_OK);
        }
        us_qrn = static_cast<double>(now_ns() - t0) / (1000.0 * iters);
    }

    // 2. WAVA control (Zen ceiling: 7.0 us) & eBCH control (Zen ceiling: 128.0 us)
    double us_wava = 0.0, us_ebch = 0.0;
    int16_t ref_llrs[128];
    for (uint32_t i = 0u; i < 128u; ++i) ref_llrs[i] = 3000;
    {
        bobcat_vara_hf_params_t p = { sizeof(p), BOBCAT_ABI_VERSION, 512u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x1234u, 0x5678u, 0u };
        bobcat_round_t rnd = { BOBCAT_HF_DATA, 0u, 0u, 0u, 0x1234u, 0x5678u, 512u, BOBCAT_RATE_1_2 };
        uint8_t cw[16] = {};
        CHECK(bobcat_vara_hf_control_encode(&ctx, &p, &rnd, ws, { cw, 16u }) == BOBCAT_OK);
        int16_t llrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) llrs[i] = ((cw[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -2200 : 2200;
        llrs[13] = static_cast<int16_t>(-llrs[13] / 2);
        llrs[71] = static_cast<int16_t>(-llrs[71] / 2);

        pol.looks = 1u;
        bobcat_rx_t rx = { &pol, { llrs, 128u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
        bobcat_round_t out_r{};
        bobcat_result_t rep{};
        for (uint32_t w = 0u; w < 100u; ++w) {
            CHECK(bobcat_vara_hf_control_decode(&ctx, &p, &rx, ws, &out_r, &rep) == BOBCAT_OK);
        }
        const uint32_t iters = 2000u;
        const uint64_t t0 = now_ns();
        for (uint32_t it = 0u; it < iters; ++it) {
            CHECK(bobcat_vara_hf_control_decode(&ctx, &p, &rx, ws, &out_r, &rep) == BOBCAT_OK);
        }
        us_wava = static_cast<double>(now_ns() - t0) / (1000.0 * iters);

        p.control = BOBCAT_CONTROL_EBCH;
        pol.looks = 2u;
        CHECK(bobcat_vara_hf_control_encode(&ctx, &p, &rnd, ws, { cw, 16u }) == BOBCAT_OK);
        for (uint32_t i = 0u; i < 128u; ++i) llrs[i] = ((cw[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -2200 : 2200;
        llrs[11] = -80; llrs[45] = 80;
        for (uint32_t w = 0u; w < 50u; ++w) {
            CHECK(bobcat_vara_hf_control_decode(&ctx, &p, &rx, ws, &out_r, &rep) == BOBCAT_OK);
        }
        const uint32_t e_iters = 500u;
        const uint64_t t1 = now_ns();
        for (uint32_t it = 0u; it < e_iters; ++it) {
            CHECK(bobcat_vara_hf_control_decode(&ctx, &p, &rx, ws, &out_r, &rep) == BOBCAT_OK);
        }
        us_ebch = static_cast<double>(now_ns() - t1) / (1000.0 * e_iters);
    }

    // 3. HF k=512 half-rate encode+combine (Zen ceiling: 30.0 us) & decode after two RVs (Zen ceiling: 300.0 us)
    double us_enc_comb = 0.0, us_dec_2rv = 0.0;
    {
        bobcat_vara_hf_params_t p = { sizeof(p), BOBCAT_ABI_VERSION, 512u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x2222u, 0x3333u, 0u };
        pol.looks = 12u;
        pol.tail_mode = BOBCAT_TAIL_CELL;
        pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_vara_hf_bulk_cell_tag(p.k, p.rate), &pol);
        CHECK(pol.calibration_id != 0u);
        uint8_t pay[54];
        for (uint32_t i = 0u; i < 54u; ++i) pay[i] = static_cast<uint8_t>(i * 19u + 5u);
        bobcat_round_t r0 = { BOBCAT_HF_DATA, 0u, 0u, 0u, p.session, p.sequence, 512u, BOBCAT_RATE_1_2 };
        bobcat_round_t r1 = { BOBCAT_HF_DATA, 1u, 0u, 0u, p.session, p.sequence, 512u, BOBCAT_RATE_1_2 };
        uint8_t tx0[128] = {}, tx1[80] = {};
        CHECK(bobcat_vara_hf_encode(&ctx, &p, &r0, { pay, 54u }, ws, { tx0, 128u }) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_encode(&ctx, &p, &r1, { pay, 54u }, ws, { tx1, 80u }) == BOBCAT_OK);

        int16_t l0[1024], l1[640];
        for (uint32_t i = 0u; i < 1024u; ++i) l0[i] = ((tx0[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -2800 : 2800;
        for (uint32_t i = 0u; i < 640u; ++i) l1[i] = ((tx1[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -2800 : 2800;
        for (uint32_t e = 0u; e < 8u; ++e) l0[e * 127u] = static_cast<int16_t>(-l0[e * 127u] / 2);

        bobcat_rx_t rx0 = { &pol, { l0, 1024u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };

        bobcat_vara_state_t *vs = nullptr;
        const uint32_t ec_iters = 1000u;
        const uint64_t t0 = now_ns();
        for (uint32_t it = 0u; it < ec_iters; ++it) {
            CHECK(bobcat_vara_hf_encode(&ctx, &p, &r0, { pay, 54u }, ws, { tx0, 128u }) == BOBCAT_OK);
            CHECK(bobcat_vara_hf_init(&ctx, &p, { st_mem, 16896u }, &vs) == BOBCAT_OK);
            CHECK(bobcat_vara_hf_combine(&ctx, vs, &r0, &rx0, ws) == BOBCAT_OK);
        }
        us_enc_comb = static_cast<double>(now_ns() - t0) / (1000.0 * ec_iters);

        bobcat_verify_policy_t pol_2rv = pol;
        pol_2rv.looks = 16u;
        pol_2rv.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_vara_hf_bulk_cell_tag(p.k, p.rate, 17u, 2u), &pol_2rv);
        CHECK(pol_2rv.calibration_id != 0u);
        bobcat_rx_t rx0_2rv = { &pol_2rv, { l0, 1024u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
        bobcat_rx_t rx1_2rv = { &pol_2rv, { l1, 640u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
        CHECK(bobcat_vara_hf_init(&ctx, &p, { st_mem, 16896u }, &vs) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_combine(&ctx, vs, &r0, &rx0_2rv, ws) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_combine(&ctx, vs, &r1, &rx1_2rv, ws) == BOBCAT_OK);

        uint8_t dec[54] = {};
        bobcat_result_t rep{};
        for (uint32_t w = 0u; w < 50u; ++w) {
            CHECK(bobcat_vara_hf_decode(&ctx, vs, ws, { dec, 54u }, &rep) == BOBCAT_OK);
        }
        const uint32_t d_iters = 500u;
        const uint64_t t1 = now_ns();
        for (uint32_t it = 0u; it < d_iters; ++it) {
            CHECK(bobcat_vara_hf_decode(&ctx, vs, ws, { dec, 54u }, &rep) == BOBCAT_OK);
        }
        us_dec_2rv = static_cast<double>(now_ns() - t1) / (1000.0 * d_iters);
        CHECK(memcmp(dec, pay, 54u) == 0);
    }

    printf("PERF [ISA=%s]: QRN=%.2f us (<=6.0), WAVA=%.2f us (<=7.0), eBCH=%.2f us (<=128.0), HF512_enc+comb=%.2f us (<=30.0), HF512_dec2RV=%.2f us (<=300.0)\n",
           bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)),
           us_qrn, us_wava, us_ebch, us_enc_comb, us_dec_2rv);

    // Enforce Zen ceilings under optimized non-sanitizer builds (strict 1.0x under BOBCAT_ENFORCE_PERF=1, 1.5x slack under -O2/shared ctest)
    bool sanitizer_active = false;
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(BOBCAT_SANITIZER_ACTIVE)
    sanitizer_active = true;
#endif
#if defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
    sanitizer_active = true;
#  endif
#endif
#if defined(__OPTIMIZE__)
    const bool enforce_perf = !sanitizer_active;
#else
    const bool enforce_perf = false;
#endif
    const double slack = (getenv("BOBCAT_ENFORCE_PERF") != nullptr) ? 1.0 : 1.5;
    if (enforce_perf) {
        CHECK(us_qrn <= 6.0 * slack);
        CHECK(us_wava <= 7.0 * slack);
        CHECK(us_ebch <= 128.0 * slack);
        CHECK(us_enc_comb <= 30.0 * slack);
        CHECK(us_dec_2rv <= 300.0 * slack);
    }

    free(st_mem);
    free(ws_mem);
    return 0;
}
