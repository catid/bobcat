/*
 * Bobcat (BOBCAT_1.0) — AVX-512 TU for K=7 6550 vs 6551 dispatch threshold witness (R3-P1-19)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdint.h>

namespace {
static uint32_t g_k7_u16_hits = 0u;
static uint32_t g_k7_list1_hits = 0u;
} // namespace

struct K7WitnessObserver {
    static inline void on_k7_u16() noexcept { ++g_k7_u16_hits; }
    static inline void on_k7_list1() noexcept { ++g_k7_list1_hits; }
};

#include "viterbi/avx512_common.hpp"

#define WCHECK(cond)                                                                   do {                                                                                   if (!(cond)) {                                                                         std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);               return 1;                                                                      }                                                                              } while (0)

namespace {

static uint32_t parity_u32(uint32_t v) noexcept {
    v ^= v >> 16u;
    v ^= v >> 8u;
    v ^= v >> 4u;
    v ^= v >> 2u;
    v ^= v >> 1u;
    return v & 1u;
}

static void build_k7_plan(bobcat::viterbi::ConvAcsPlan *plan) noexcept {
    *plan = bobcat::viterbi::ConvAcsPlan{};
    constexpr uint32_t S = 64u;
    constexpr uint32_t g0 = 0x6du;
    constexpr uint32_t g1 = 0x4fu;
    for (uint32_t s = 0u; s < S; ++s) {
        const uint32_t br0 = (parity_u32(s & g0) << 1u) | parity_u32(s & g1);
        const uint32_t br1 = (parity_u32((s | S) & g0) << 1u) | parity_u32((s | S) & g1);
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

static void fill_step_bm4_from_llrs(const int16_t *llrs, uint32_t steps, int32_t *step_bm4) noexcept {
    bobcat::viterbi::kern::scalar_build_step_bm4_unp_range(llrs, 0u, steps, step_bm4);
}

static int32_t max_bm4(const int32_t *step_bm4, uint32_t steps) noexcept {
    int32_t mx = 0;
    for (uint32_t i = 0u; i < steps * 4u; ++i) {
        if (step_bm4[i] > mx) mx = step_bm4[i];
    }
    return mx;
}

} // namespace

extern "C" int bobcat_viterbi_k7_witness_run_avx512(void) {
    using namespace bobcat::viterbi;
    static constexpr uint32_t kDataSteps = 32u;
    static constexpr uint32_t kTotalSteps = 38u;

    alignas(64) ConvAcsPlan plan{};
    build_k7_plan(&plan);

    struct CaseSpec {
        int16_t amp;
        bool odd_one;
        int32_t expected_max_bm;
        bool use_delta;
        uint32_t exp_u16;
        uint32_t exp_list1;
    };
    const CaseSpec cases[4] = {
        { 3275,  false, 6550,  false, 1u, 0u },
        { 3276,  true,  6551,  false, 0u, 1u },
        { 32767, false, 65534, false, 0u, 1u },
        { 3275,  false, 6550,  true,  0u, 0u },
    };

    alignas(64) int16_t llrs[kTotalSteps * 2u]{};
    alignas(64) int32_t step_bm4[kTotalSteps * 4u]{};
    alignas(64) int32_t met_a_avx[64]{}, met_b_avx[64]{};
    alignas(64) int32_t met_a_ref[64]{}, met_b_ref[64]{};
    alignas(64) uint8_t win_avx[kTotalSteps * 64u]{}, win_ref[kTotalSteps * 64u]{};
    alignas(64) uint32_t del_avx[kTotalSteps * 64u]{}, del_ref[kTotalSteps * 64u]{};

    for (const CaseSpec &cs : cases) {
        for (uint32_t i = 0u; i < kTotalSteps * 2u; ++i) {
            llrs[i] = ((i & 3u) == 0u) ? static_cast<int16_t>(-cs.amp) : cs.amp;
        }
        if (cs.odd_one) {
            llrs[0] = -3275;
            llrs[1] = 3276;
            for (uint32_t i = 2u; i < kTotalSteps * 2u; ++i) {
                llrs[i] = ((i & 3u) == 0u) ? static_cast<int16_t>(-3275) : static_cast<int16_t>(3275);
            }
        }
        fill_step_bm4_from_llrs(llrs, kTotalSteps, step_bm4);
        WCHECK(max_bm4(step_bm4, kTotalSteps) == cs.expected_max_bm);

        std::memset(met_a_avx, 0, sizeof(met_a_avx));
        std::memset(met_b_avx, 0, sizeof(met_b_avx));
        std::memset(met_a_ref, 0, sizeof(met_a_ref));
        std::memset(met_b_ref, 0, sizeof(met_b_ref));
        std::memset(win_avx, 0xCC, sizeof(win_avx));
        std::memset(win_ref, 0xCC, sizeof(win_ref));
        std::memset(del_avx, 0xDD, sizeof(del_avx));
        std::memset(del_ref, 0xDD, sizeof(del_ref));

        g_k7_u16_hits = 0u;
        g_k7_list1_hits = 0u;
        const int64_t norm_avx = avx512_core::conv_acs_avx512<K7WitnessObserver>(
            step_bm4, kTotalSteps, kDataSteps, 64u, 0u, &plan,
            met_a_avx, met_b_avx, win_avx, cs.use_delta ? del_avx : nullptr);
        WCHECK(g_k7_u16_hits == cs.exp_u16);
        WCHECK(g_k7_list1_hits == cs.exp_list1);

        const int64_t norm_ref = kern::scalar_conv_acs_forward(
            step_bm4, kTotalSteps, kDataSteps, 64u, 0u, &plan,
            met_a_ref, met_b_ref, win_ref, cs.use_delta ? del_ref : nullptr);
        WCHECK(norm_avx + static_cast<int64_t>(met_a_avx[0]) == norm_ref + static_cast<int64_t>(met_a_ref[0]));
        for (uint32_t s = 0u; s < 64u; ++s) {
            if (met_a_ref[s] == kInfMetric) {
                WCHECK(met_a_avx[s] == kInfMetric);
            } else {
                WCHECK(norm_avx + static_cast<int64_t>(met_a_avx[s]) ==
                       norm_ref + static_cast<int64_t>(met_a_ref[s]));
            }
        }
        WCHECK(std::memcmp(win_avx, win_ref, sizeof(win_avx)) == 0);
        if (cs.use_delta) {
            WCHECK(std::memcmp(del_avx, del_ref, sizeof(del_avx)) == 0);
        }
    }
    return 0;
}
