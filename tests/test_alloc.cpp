/*
 * Bobcat (BOBCAT_1.0) — Hot-path zero-allocation interposition test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "bobcat/bobcat.h"

#include <stdio.h>
#include <stdlib.h>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define BOBCAT_UNDER_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define BOBCAT_UNDER_ASAN 1
#endif
#endif

#ifndef BOBCAT_UNDER_ASAN
#include <dlfcn.h>

static volatile uint64_t g_arm_trap = 0u;
static volatile uint64_t g_alloc_hits = 0u;

extern "C" {

void *malloc(size_t sz) {
    if (__atomic_load_n(&g_arm_trap, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_hits, 1u, __ATOMIC_RELAXED);
    }
    using Fn = void *(*)(size_t);
    static Fn real_fn = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "malloc"));
    return real_fn(sz);
}

void *calloc(size_t n, size_t sz) {
    if (__atomic_load_n(&g_arm_trap, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_hits, 1u, __ATOMIC_RELAXED);
    }
    using Fn = void *(*)(size_t, size_t);
    static Fn real_fn = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "calloc"));
    return real_fn(n, sz);
}

void *realloc(void *p, size_t sz) {
    if (__atomic_load_n(&g_arm_trap, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_hits, 1u, __ATOMIC_RELAXED);
    }
    using Fn = void *(*)(void *, size_t);
    static Fn real_fn = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "realloc"));
    return real_fn(p, sz);
}

void free(void *p) {
    if (p != nullptr && __atomic_load_n(&g_arm_trap, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_alloc_hits, 1u, __ATOMIC_RELAXED);
    }
    using Fn = void (*)(void *);
    static Fn real_fn = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "free"));
    real_fn(p);
}

} // extern "C"
#endif

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

int main() {
    alignas(64) uint8_t ws[4352];
    int16_t samples[128];
    int8_t llrs8[128];
    int16_t llrs16[128];
    for (int i = 0; i < 128; ++i) {
        samples[i] = static_cast<int16_t>((i * 511) - 16384);
    }

#ifndef BOBCAT_UNDER_ASAN
    __atomic_store_n(&g_alloc_hits, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_arm_trap, 1u, __ATOMIC_SEQ_CST);
#endif

    bobcat_context_t ctx{};
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.odds_bits = 19u;

    const bobcat_candidate_t cands[2] = {
        { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u },
        { -1310720, -1310720, 1u, BOBCAT_CHECK_REENCODE, 0u, 0u },
    };
    const bobcat_evidence_t ev = {
        sizeof(ev), BOBCAT_ABI_VERSION, BOBCAT_V_COMPLETE, 0u, BOBCAT_LOG_ZERO, 1310720
    };

    for (size_t iter = 0u; iter < 5000u; ++iter) {
        CHECK(bobcat_quantize(&ctx, &pol, { samples, sizeof(samples) }, 8u, { llrs8, sizeof(llrs8) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(&ctx, &pol, { samples, sizeof(samples) }, 16u, { llrs16, sizeof(llrs16) }) == BOBCAT_OK);
        bobcat_verify_result_t vr{};
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_OK);
        CHECK(vr.accepted == 1u);
    }

#ifndef BOBCAT_UNDER_ASAN
    __atomic_store_n(&g_arm_trap, 0u, __ATOMIC_SEQ_CST);
    const uint64_t hits = __atomic_load_n(&g_alloc_hits, __ATOMIC_SEQ_CST);
    CHECK(hits == 0u);
#endif

    printf("PASS: test_alloc (0 heap allocations across 15,000 init/quantize/verify calls)\n");
    return 0;
}
