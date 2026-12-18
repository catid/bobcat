/*
 * Bobcat (BOBCAT_1.0) — Pinned Single-Core Latency & B64 Speed-Matrix Smoke Gate (M2 Trellis)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "viterbi/kernels.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sched.h>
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

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t idx) {
    return (static_cast<uint32_t>(buf[idx >> 3u]) >> (7u - static_cast<uint32_t>(idx & 7u))) & 1u;
}

static void *alloc_ws(size_t bytes) {
    void *ptr = nullptr;
    REQUIRE(posix_memalign(&ptr, 64u, bytes) == 0);
    return ptr;
}

static void pin_to_single_core() {
    cpu_set_t set;
    CPU_ZERO(&set);
    // Prefer core 2 (avoiding core 0 IRQ jitter) if available in current mask
    cpu_set_t cur;
    CPU_ZERO(&cur);
    if (sched_getaffinity(0, sizeof(cur), &cur) == 0) {
        int chosen = -1;
        for (int c = 2; c < CPU_SETSIZE; ++c) {
            if (CPU_ISSET(c, &cur)) {
                chosen = c;
                break;
            }
        }
        if (chosen < 0) {
            for (int c = 0; c < CPU_SETSIZE; ++c) {
                if (CPU_ISSET(c, &cur)) {
                    chosen = c;
                    break;
                }
            }
        }
        if (chosen >= 0) {
            CPU_SET(chosen, &set);
            (void)sched_setaffinity(0, sizeof(set), &set);
        }
    }
}

template <typename Fn>
static double measure_median_us(size_t warmup, size_t reps, Fn &&fn) {
    for (size_t i = 0u; i < warmup; ++i) {
        fn(i);
    }
    std::vector<double> samples(reps);
    for (size_t r = 0u; r < reps; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        fn(r);
        const auto t1 = std::chrono::steady_clock::now();
        samples[r] = std::chrono::duration<double, std::micro>(t1 - t0).count();
    }
    std::sort(samples.begin(), samples.end());
    return samples[reps / 2u];
}

static void build_k9_acs_plan(bobcat::viterbi::ConvAcsPlan *plan) {
    std::memset(plan, 0, sizeof(*plan));
    for (uint32_t s = 0u; s < 256u; ++s) {
        const uint32_t v0 = s;
        const uint32_t v1 = s | 256u;
        const uint32_t br0 = ((static_cast<uint32_t>(__builtin_parity(v0 & 0x1afu)) & 1u) << 1u) |
                             (static_cast<uint32_t>(__builtin_parity(v0 & 0x11du)) & 1u);
        const uint32_t br1 = ((static_cast<uint32_t>(__builtin_parity(v1 & 0x1afu)) & 1u) << 1u) |
                             (static_cast<uint32_t>(__builtin_parity(v1 & 0x11du)) & 1u);
        plan->br_p0[s] = static_cast<uint8_t>(br0);
        plan->br_p1[s] = static_cast<uint8_t>(br1);
        plan->sel32_p0[s] = static_cast<int32_t>(br0);
        plan->sel32_p1[s] = static_cast<int32_t>(br1);
        plan->sel16_p0[s] = static_cast<uint16_t>(br0);
        plan->sel16_p1[s] = static_cast<uint16_t>(br1);
        plan->shuf16x16_p0[2u * s]      = static_cast<uint8_t>(2u * br0);
        plan->shuf16x16_p0[2u * s + 1u] = static_cast<uint8_t>(2u * br0 + 1u);
        plan->shuf16x16_p1[2u * s]      = static_cast<uint8_t>(2u * br1);
        plan->shuf16x16_p1[2u * s + 1u] = static_cast<uint8_t>(2u * br1 + 1u);
        for (uint32_t k = 0u; k < 4u; ++k) {
            plan->shuf16_p0[4u * s + k] = static_cast<uint8_t>(4u * br0 + k);
            plan->shuf16_p1[4u * s + k] = static_cast<uint8_t>(4u * br1 + k);
        }
    }
}

} // namespace

int main() {
    pin_to_single_core();

    bobcat_context_t ctx{};
    REQUIRE(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    // Certified calibrated cell policy + nonempty held-out reference evidence (§5.2)
    bobcat_verify_policy_t pol_cell{};
    REQUIRE(bobcat_verify_policy_init(&pol_cell, sizeof(pol_cell)) == BOBCAT_OK);
    pol_cell.model = BOBCAT_MODEL_SIGN;
    pol_cell.tail_mode = BOBCAT_TAIL_CELL;
    pol_cell.fa_bits = 20u;
    pol_cell.odds_bits = 10u;

    // Also test default analytic tail policy!
    bobcat_verify_policy_t pol_analytic{};
    REQUIRE(bobcat_verify_policy_init(&pol_analytic, sizeof(pol_analytic)) == BOBCAT_OK);
    pol_analytic.fa_bits = 20u;
    pol_analytic.odds_bits = 10u;

    int16_t ref_llrs[32];
    for (int i = 0; i < 32; ++i) ref_llrs[i] = 1600;

#if defined(BOBCAT_VIT_SANITIZER_ACTIVE)
    const size_t kFastReps = 25u;
    const size_t kSlowReps = 9u;
    const bool enforce_timing = false;
#else
    const size_t kFastReps = 501u;
    const size_t kSlowReps = 65u;
    const bool enforce_timing = (ctx.active_isa == BOBCAT_ISA_AVX512 || ctx.active_isa == BOBCAT_ISA_AVX512_GFNI);
#endif

    std::printf("=== M2 Trellis Speed Matrix (active_isa=%s, enforce=%d) ===\n",
                bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)),
                enforce_timing ? 1 : 0);

    // 1. K four-pass K9 (limit <= 4.16 us on AVX-512, <= 7.36 us on AVX2)
    {
        bobcat::viterbi::ConvAcsPlan plan{};
        build_k9_acs_plan(&plan);
        alignas(64) int32_t step_bm4[64 * 4];
        for (int i = 0; i < 256; ++i) step_bm4[i] = (i * 197 + 43) & 1023;
        alignas(64) int32_t ma[256], mb[256], p1[256];
        alignas(64) uint8_t pwin[4 * 64 * 256];

        const auto *vtbl_auto = bobcat::viterbi::resolve_viterbi_kernels(ctx.active_isa);
        REQUIRE(vtbl_auto != nullptr);
        volatile int32_t sink = 0;
        const double k9_auto_us = measure_median_us(64u, kFastReps, [&](size_t r) {
            step_bm4[0] = static_cast<int32_t>((r & 63u) * 7u);
            vtbl_auto->circular_acs_wava4(step_bm4, 64u, 256u, &plan, ma, mb, pwin, p1);
            sink += ma[0];
        });
        std::printf("  [K] K=9 4-pass WAVA (%s):        %6.3f us  (limit <= 4.160 us)\n",
                    bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)), k9_auto_us);
        if (enforce_timing) {
            REQUIRE(k9_auto_us <= 4.16);
        }

        bobcat_context_t ctx_avx2{};
        if (bobcat_context_init(&ctx_avx2, sizeof(ctx_avx2), BOBCAT_ISA_AVX2, 0u) == BOBCAT_OK) {
            const auto *vtbl_avx2 = bobcat::viterbi::resolve_viterbi_kernels(BOBCAT_ISA_AVX2);
            const double k9_avx2_us = measure_median_us(64u, kFastReps, [&](size_t r) {
                step_bm4[0] = static_cast<int32_t>((r & 63u) * 7u);
                vtbl_avx2->circular_acs_wava4(step_bm4, 64u, 256u, &plan, ma, mb, pwin, p1);
                sink += ma[0];
            });
            std::printf("  [K] K=9 4-pass WAVA (AVX2):          %6.3f us  (limit <= 7.360 us)\n", k9_avx2_us);
#if !defined(BOBCAT_VIT_SANITIZER_ACTIVE)
            REQUIRE(k9_avx2_us <= 7.36);
#endif
        }
        (void)sink;
    }

    // 2. A verified four-pass K9 (limit <= 6.00 us)
    {
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = 9u;
        p.data_bits = 64u;
        p.g0 = 0x1afu;
        p.g1 = 0x11du;
        p.invert = 0u;
        p.termination = BOBCAT_TAIL_BITING;
        p.puncture = 1ULL;
        p.period = 1u;
        p.list = 1u;
        p.profile = BOBCAT_TRELLIS_RAW;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        const uint8_t msg[8] = { 0x5A, 0xC3, 0x91, 0xE7, 0x24, 0x68, 0xBD, 0x1F };
        uint8_t coded[16] = { 0 };
        REQUIRE(bobcat_viterbi_wava_encode(&ctx, &p, { msg, 8u }, { ws, ws_bytes }, { coded, 16u }) == BOBCAT_OK);
        int16_t llrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) llrs[i] = (get_bit_msb(coded, i) == 0u) ? 1400 : -1400;
        llrs[19] = static_cast<int16_t>(-llrs[19]);

        bobcat_verify_policy_t cpol = pol_cell;
        cpol.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_viterbi_wava_cell_tag(
                p.constraint, p.data_bits, p.termination, p.profile, p.list, (p.period > 1u) ? 1u : 0u), cpol);
        REQUIRE(cpol.calibration_id != 0u);
        bobcat_rx_t rx_cell{ &cpol, { llrs, 128u, 16u, 0u }, { ref_llrs, 32u, 16u, 0u } };
        uint8_t out[8] = { 0 };
        bobcat_result_t rep{};
        const double a_k9_cell_us = measure_median_us(32u, kFastReps, [&](size_t) {
            REQUIRE(bobcat_viterbi_wava_decode(&ctx, &p, &rx_cell, { ws, ws_bytes }, { out, 8u }, &rep) == BOBCAT_OK);
        });
        std::printf("  [A] Verified K=9 WAVA (TAIL_CELL):   %6.3f us  (limit <= 6.000 us)\n", a_k9_cell_us);
        if (enforce_timing) {
            REQUIRE(a_k9_cell_us <= 6.00);
        }

        bobcat_rx_t rx_ana{ &pol_analytic, { llrs, 128u, 16u, 0u }, { ref_llrs, 32u, 16u, 0u } };
        const double a_k9_ana_us = measure_median_us(16u, kSlowReps, [&](size_t) {
            REQUIRE(bobcat_viterbi_wava_decode(&ctx, &p, &rx_ana, { ws, ws_bytes }, { out, 8u }, &rep) == BOBCAT_OK);
        });
        std::printf("  [A] Verified K=9 WAVA (ANALYTIC):    %6.3f us\n", a_k9_ana_us);
        free(ws);
    }

    // 3. A RAW K4 and K5, 144 bits, unpunctured list 1 (limit <= 2.00 us)
    for (uint32_t K : { 4u, 5u }) {
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = K;
        p.data_bits = 144u;
        p.g0 = (K == 4u) ? 0x0fu : 0x19u;
        p.g1 = (K == 4u) ? 0x0du : 0x17u;
        p.invert = 0u;
        p.termination = BOBCAT_ZERO_TAIL;
        p.puncture = 1ULL;
        p.period = 1u;
        p.list = 1u;
        p.profile = BOBCAT_TRELLIS_RAW;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        uint8_t msg[18];
        for (int i = 0; i < 18; ++i) msg[i] = static_cast<uint8_t>(0x21 + 13 * i);
        const uint32_t cbits = 2u * (144u + K - 1u);
        uint8_t coded[40] = { 0 };
        REQUIRE(bobcat_viterbi_wava_encode(&ctx, &p, { msg, 18u }, { ws, ws_bytes }, { coded, (cbits + 7u) / 8u }) == BOBCAT_OK);
        int16_t llrs[320];
        for (uint32_t i = 0u; i < cbits; ++i) llrs[i] = (get_bit_msb(coded, i) == 0u) ? 1400 : -1400;
        llrs[15] = static_cast<int16_t>(-llrs[15]);

        bobcat_verify_policy_t cpol = pol_cell;
        cpol.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_viterbi_wava_cell_tag(
                p.constraint, p.data_bits, p.termination, p.profile, p.list, (p.period > 1u) ? 1u : 0u), cpol);
        REQUIRE(cpol.calibration_id != 0u);
        bobcat_rx_t rx{ &cpol, { llrs, cbits, 16u, 0u }, { ref_llrs, 32u, 16u, 0u } };
        uint8_t out[18] = { 0 };
        bobcat_result_t rep{};
        const double us = measure_median_us(64u, kFastReps, [&](size_t) {
            REQUIRE(bobcat_viterbi_wava_decode(&ctx, &p, &rx, { ws, ws_bytes }, { out, 18u }, &rep) == BOBCAT_OK);
        });
        std::printf("  [A] Verified RAW K=%u 144b list 1:    %6.3f us  (limit <= 2.000 us)\n", K, us);
        if (enforce_timing) {
            REQUIRE(us <= 2.00);
        }
        free(ws);
    }

    // 4. A M17 LSF list 8 (limit <= 15.00 us)
    {
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = 5u;
        p.data_bits = 240u;
        p.g0 = 0x19u;
        p.g1 = 0x17u;
        p.invert = 0u;
        p.termination = BOBCAT_ZERO_TAIL;
        p.puncture = 0x1bbbbbbbbbbbbbbbULL;
        p.period = 61u;
        p.list = 8u;
        p.profile = BOBCAT_TRELLIS_M17_LSF;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        uint8_t msg[28];
        for (int i = 0; i < 28; ++i) msg[i] = static_cast<uint8_t>(i + 1);
        uint8_t coded[46] = { 0 };
        REQUIRE(bobcat_viterbi_wava_encode(&ctx, &p, { msg, 28u }, { ws, ws_bytes }, { coded, 46u }) == BOBCAT_OK);
        int16_t llrs[368];
        for (uint32_t i = 0u; i < 368u; ++i) llrs[i] = (get_bit_msb(coded, i) == 0u) ? 2600 : -2600;
        llrs[40] = static_cast<int16_t>(-llrs[40]);
        llrs[41] = static_cast<int16_t>(-llrs[41]);
        llrs[43] = static_cast<int16_t>(-llrs[43]);

        bobcat_verify_policy_t cpol = pol_cell;
        cpol.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_viterbi_wava_cell_tag(
                p.constraint, p.data_bits, p.termination, p.profile, p.list, (p.period > 1u) ? 1u : 0u), cpol);
        REQUIRE(cpol.calibration_id != 0u);
        bobcat_rx_t rx{ &cpol, { llrs, 368u, 16u, 0u }, { ref_llrs, 32u, 16u, 0u } };
        uint8_t out[28] = { 0 };
        bobcat_result_t rep{};
        const double us = measure_median_us(32u, kFastReps, [&](size_t) {
            REQUIRE(bobcat_viterbi_wava_decode(&ctx, &p, &rx, { ws, ws_bytes }, { out, 28u }, &rep) == BOBCAT_OK);
        });
        std::printf("  [A] Verified M17 LSF list 8:         %6.3f us  (limit <= 15.00 us)\n", us);
        if (enforce_timing) {
            REQUIRE(us <= 15.00);
        }
        free(ws);
    }

    // 5. A RAW K7, 1024 bits, list 1 (limit <= 12.00 us)
    {
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = 7u;
        p.data_bits = 1024u;
        p.g0 = 0x4fu;
        p.g1 = 0x6du;
        p.invert = 2u;
        p.termination = BOBCAT_ZERO_TAIL;
        p.puncture = 1ULL;
        p.period = 1u;
        p.list = 1u;
        p.profile = BOBCAT_TRELLIS_RAW;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        uint8_t msg[128];
        for (int i = 0; i < 128; ++i) msg[i] = static_cast<uint8_t>(0x93 + 29 * i);
        uint8_t coded[258] = { 0 };
        REQUIRE(bobcat_viterbi_wava_encode(&ctx, &p, { msg, 128u }, { ws, ws_bytes }, { coded, 258u }) == BOBCAT_OK);
        int16_t llrs[2060];
        for (uint32_t i = 0u; i < 2060u; ++i) llrs[i] = (get_bit_msb(coded, i) == 0u) ? 1400 : -1400;
        llrs[333] = static_cast<int16_t>(-llrs[333]);

        bobcat_verify_policy_t cpol = pol_cell;
        cpol.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_viterbi_wava_cell_tag(
                p.constraint, p.data_bits, p.termination, p.profile, p.list, (p.period > 1u) ? 1u : 0u), cpol);
        REQUIRE(cpol.calibration_id != 0u);
        bobcat_rx_t rx{ &cpol, { llrs, 2060u, 16u, 0u }, { ref_llrs, 32u, 16u, 0u } };
        uint8_t out[128] = { 0 };
        bobcat_result_t rep{};
        const double us = measure_median_us(32u, kFastReps, [&](size_t) {
            REQUIRE(bobcat_viterbi_wava_decode(&ctx, &p, &rx, { ws, ws_bytes }, { out, 128u }, &rep) == BOBCAT_OK);
        });
        std::printf("  [A] Verified RAW K=7 1024b list 1:   %6.3f us  (limit <= 12.00 us)\n", us);
        if (enforce_timing) {
            REQUIRE(us <= 12.00);
        }
        free(ws);
    }

    // 6. K & A FM0 and Miller 128 bits, list 1 (K <= 0.20 us, A <= 2.00 us)
    for (uint32_t lc : { static_cast<uint32_t>(BOBCAT_FM0), static_cast<uint32_t>(BOBCAT_MILLER) }) {
        const auto *vtbl = bobcat::viterbi::resolve_viterbi_kernels(ctx.active_isa);
        alignas(64) int32_t step_bm4[128 * 4];
        for (int i = 0; i < 512; ++i) step_bm4[i] = (i * 71 + 13) & 1023;
        alignas(64) int32_t end_m[4];
        alignas(64) uint8_t win_out[128 * 4];
        volatile int64_t sink = 0;
        const double k_us = measure_median_us(32u, kFastReps, [&](size_t r) {
            for (size_t j = 0u; j < 16u; ++j) {
                step_bm4[0] = static_cast<int32_t>(((r + j) & 63u) * 5u);
                sink += vtbl->line_acs_forward(step_bm4, 128u, lc, 1u, end_m, win_out, nullptr);
            }
        }) / 16.0;
        (void)sink;

        bobcat_mlse_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.line_code = lc;
        p.data_bits = 128u;
        p.m = (lc == BOBCAT_FM0) ? 1u : 4u;
        p.list = 1u;
        p.last_level = 1u;
        p.last_bit = (lc == BOBCAT_FM0) ? 0u : 1u;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_mlse_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        int16_t llrs[256];
        uint32_t l = p.last_level, pb = p.last_bit;
        for (uint32_t t = 0u; t < 128u; ++t) {
            const uint32_t b = (t * 7u + 3u) & 1u;
            uint32_t a = 0u, d = 0u;
            if (lc == BOBCAT_FM0) { a = l ^ 1u; d = a ^ (1u - b); l = d; }
            else { a = l ^ ((1u - pb) & (1u - b)); d = a ^ b; l = d; pb = b; }
            llrs[2u * t]      = (a == 0u) ? 1200 : -1200;
            llrs[2u * t + 1u] = (d == 0u) ? 1200 : -1200;
        }
        llrs[31] = static_cast<int16_t>(-llrs[31] / 3);

        bobcat_verify_policy_t cpol = pol_cell;
        cpol.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_mlse_cell_tag(p.line_code, p.data_bits, p.m, p.list), cpol);
        REQUIRE(cpol.calibration_id != 0u);
        bobcat_rx_t rx{ &cpol, { llrs, 256u, 16u, 0u }, { ref_llrs, 32u, 16u, 0u } };
        uint8_t out[16] = { 0 };
        bobcat_result_t rep{};
        const double a_us = measure_median_us(64u, kFastReps, [&](size_t) {
            REQUIRE(bobcat_mlse_decode(&ctx, &p, &rx, { ws, ws_bytes }, { out, 16u }, &rep) == BOBCAT_OK);
        });
        std::printf("  [K/A] %-6s 128b list 1:           K=%5.3f us (<=0.200)  A=%5.3f us (<=2.000)\n",
                    (lc == BOBCAT_FM0) ? "FM0" : "Miller", k_us, a_us);
        if (enforce_timing) {
            REQUIRE(k_us <= 0.20);
            REQUIRE(a_us <= 2.00);
        }
        free(ws);
    }

    // 7. A concatenated CCSDS I=1, list 32 (limit <= 550.00 us)
    {
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = 7u;
        p.data_bits = 2040u;
        p.g0 = 0x4fu;
        p.g1 = 0x6du;
        p.invert = 2u;
        p.termination = BOBCAT_ZERO_TAIL;
        p.puncture = 1ULL;
        p.period = 1u;
        p.list = 32u;
        p.profile = BOBCAT_TRELLIS_CCSDS_RS;
        p.interleave = 1u;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        uint8_t msg[223];
        for (int i = 0; i < 223; ++i) msg[i] = static_cast<uint8_t>(i * 37 + 11);
        uint8_t coded[512] = { 0 };
        REQUIRE(bobcat_viterbi_wava_encode(&ctx, &p, { msg, 223u }, { ws, ws_bytes }, { coded, 512u }) == BOBCAT_OK);
        int16_t llrs[4092];
        for (uint32_t i = 0u; i < 4092u; ++i) llrs[i] = (get_bit_msb(coded, i) == 0u) ? 1000 : -1000;
        for (int b = 0; b < 8; ++b) {
            llrs[100 + b * 400] = static_cast<int16_t>(-llrs[100 + b * 400]);
            llrs[101 + b * 400] = 0;
        }

        bobcat_rx_t rx{ &pol_analytic, { llrs, 4092u, 16u, 0u }, { ref_llrs, 32u, 16u, 0u } };
        uint8_t out[223] = { 0 };
        bobcat_result_t rep{};
        const double us = measure_median_us(8u, kSlowReps, [&](size_t) {
            REQUIRE(bobcat_viterbi_wava_decode_ccsds(&ctx, &p, &rx, { ws, ws_bytes }, { out, 223u }, &rep) == BOBCAT_OK);
        });
        std::printf("  [A] Verified CCSDS I=1 list 32:     %6.2f us  (limit <= 550.00 us)\n", us);
        if (enforce_timing) {
            REQUIRE(us <= 550.00);
        }
        free(ws);
    }

    std::printf("test_viterbi_perf_smoke: ALL PASSED\n");
    return 0;
}
