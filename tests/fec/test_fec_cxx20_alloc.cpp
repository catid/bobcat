/*
 * Bobcat 2.0.0 — C++20 `bobcat.hpp` Wrapper, Zero-Heap Allocation & Thread-Safety Test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <bobcat/bobcat.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define BOBCAT_FEC_UNDER_SAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define BOBCAT_FEC_UNDER_SAN 1
#endif
#endif

#if !defined(BOBCAT_FEC_UNDER_SAN) && !defined(_WIN32)
#include <dlfcn.h>

static volatile uint64_t g_fec_arm_trap = 0u;
static volatile uint64_t g_fec_alloc_hits = 0u;

extern "C" {

void *malloc(size_t sz) {
    if (__atomic_load_n(&g_fec_arm_trap, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_fec_alloc_hits, 1u, __ATOMIC_RELAXED);
    }
    using Fn = void *(*)(size_t);
    static Fn real_fn = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "malloc"));
    return real_fn(sz);
}

void *calloc(size_t n, size_t sz) {
    if (__atomic_load_n(&g_fec_arm_trap, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_fec_alloc_hits, 1u, __ATOMIC_RELAXED);
    }
    using Fn = void *(*)(size_t, size_t);
    static Fn real_fn = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "calloc"));
    return real_fn(n, sz);
}

void *realloc(void *p, size_t sz) {
    if (__atomic_load_n(&g_fec_arm_trap, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_fec_alloc_hits, 1u, __ATOMIC_RELAXED);
    }
    using Fn = void *(*)(void *, size_t);
    static Fn real_fn = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "realloc"));
    return real_fn(p, sz);
}

void free(void *p) {
    if (p != nullptr && __atomic_load_n(&g_fec_arm_trap, __ATOMIC_RELAXED) != 0u) {
        __atomic_fetch_add(&g_fec_alloc_hits, 1u, __ATOMIC_RELAXED);
    }
    using Fn = void (*)(void *);
    static Fn real_fn = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "free"));
    real_fn(p);
}

} // extern "C"
#endif

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

namespace {

alignas(64) static bobcat::WorkspaceL2 g_ws_main;
alignas(64) static bobcat::WorkspaceL1 g_ws_threads[4];

} // namespace

int main() {
    // 1. Hot-path zero-heap-allocation verification across all four regimes & Layer-2 helpers
    {
        std::array<uint8_t, 16> mac_key{};
        std::array<uint8_t, 16> wht_key{};
        for (size_t i = 0u; i < 16u; ++i) {
            mac_key[i] = static_cast<uint8_t>(0x15u + i);
            wht_key[i] = static_cast<uint8_t>(0x75u + i);
        }

        std::array<uint8_t, 256> payload{};
        for (size_t i = 0u; i < payload.size(); ++i) {
            payload[i] = static_cast<uint8_t>(i * 37u + 9u);
        }
        std::array<uint8_t, 256> framed{};
        std::array<uint8_t, 512> cw{};
        std::array<int8_t, 4096> llr{};
        std::array<uint8_t, 256> out_msg{};
        std::array<uint8_t, 256> out_pay{};
        std::array<int16_t, 256> raw_q3{};
        std::array<int8_t, 256> glare_q4{};
        std::array<int8_t, 256> box_out{};

        for (size_t i = 0u; i < 256u; ++i) {
            raw_q3[i] = static_cast<int16_t>((static_cast<int>(i) - 128) * 2);
        }

#if !defined(BOBCAT_FEC_UNDER_SAN) && !defined(_WIN32)
        // Warm up one ISA probe before arming trap (pure atomic, 0 allocs either way)
        (void)bobcat_detected_isa();
        __atomic_store_n(&g_fec_alloc_hits, 0u, __ATOMIC_SEQ_CST);
        __atomic_store_n(&g_fec_arm_trap, 1u, __ATOMIC_SEQ_CST);
#endif

        static constexpr uint32_t kShapes[][2] = {
            { 64u, 64u },     // Identity
            { 64u, 1u },      // Repetition
            { 64u, 32u },     // Short eBCH-BMA
            { 512u, 256u },   // TBCC
            { 2048u, 1024u }, // QC-LDPC
            { 4096u, 2048u }, // Multi-hub
        };

        for (size_t s = 0u; s < sizeof(kShapes) / sizeof(kShapes[0]); ++s) {
            const uint32_t n = kShapes[s][0];
            const uint32_t k = kShapes[s][1];
            const size_t kb = bobcat::packed_bytes(k);
            const size_t nb = bobcat::packed_bytes(n);

            std::memcpy(framed.data(), payload.data(), kb);
            if ((k & 7u) != 0u) {
                framed[kb - 1u] &= static_cast<uint8_t>((1u << (k & 7u)) - 1u);
            }
            CHECK(bobcat::encode(
                n, k,
                std::span<const uint8_t>(framed.data(), kb),
                std::span<uint8_t>(cw.data(), nb)) == BOBCAT_OK);

            for (uint32_t i = 0u; i < n; ++i) {
                const uint8_t b = static_cast<uint8_t>((cw[i >> 3u] >> (i & 7u)) & 1u);
                llr[i] = (b != 0u) ? static_cast<int8_t>(-20) : static_cast<int8_t>(20);
            }
            if (n > k) {
                llr[5u % n] = static_cast<int8_t>(-llr[5u % n]);
            }

            const auto res = bobcat::decode_soft(
                n, k,
                std::span<const int8_t>(llr.data(), n),
                g_ws_main.view(),
                std::span<uint8_t>(out_msg.data(), kb),
                [&](std::span<const uint8_t> cand, uint32_t cand_k) noexcept {
                    return cand_k == k && std::memcmp(cand.data(), framed.data(), kb) == 0;
                });
            CHECK(res.ok());
            CHECK(std::memcmp(out_msg.data(), framed.data(), kb) == 0);
        }

        CHECK(bobcat::glare_filter_q4(raw_q3, glare_q4) == BOBCAT_OK);
        CHECK(bobcat::boxplus_q4_array(glare_q4, glare_q4, box_out) == BOBCAT_OK);
        CHECK(bobcat::sip40_seal(
            512u, 256u, 99u, mac_key, wht_key,
            std::span<const uint8_t>(payload.data(), bobcat::packed_bytes(216u)),
            std::span<uint8_t>(framed.data(), 32u)) == BOBCAT_OK);
        CHECK(bobcat::sip40_open(
            512u, 256u, 99u, mac_key, wht_key,
            std::span<const uint8_t>(framed.data(), 32u),
            std::span<uint8_t>(out_pay.data(), bobcat::packed_bytes(216u))) == BOBCAT_OK);

#if !defined(BOBCAT_FEC_UNDER_SAN) && !defined(_WIN32)
        __atomic_store_n(&g_fec_arm_trap, 0u, __ATOMIC_SEQ_CST);
        const uint64_t hits = __atomic_load_n(&g_fec_alloc_hits, __ATOMIC_SEQ_CST);
        CHECK(hits == 0u);
#endif
    }

    // 2. Concurrent 4-thread stateless decode stress (32 KiB L1 per thread)
    {
        std::vector<std::thread> pool;
        pool.reserve(4u);
        for (size_t tid = 0u; tid < 4u; ++tid) {
            pool.emplace_back([tid]() {
                std::array<uint8_t, 48> msg{};
                std::array<uint8_t, 64> cw{};
                std::array<int8_t, 512> llr{};
                std::array<uint8_t, 48> dec{};
                for (uint32_t iter = 0u; iter < 16u; ++iter) {
                    const uint32_t n = (iter & 1u) ? 512u : 96u;
                    const uint32_t k = (iter & 1u) ? 384u : 48u;
                    const size_t kb = bobcat::packed_bytes(k);
                    const size_t nb = bobcat::packed_bytes(n);
                    for (size_t b = 0u; b < kb; ++b) {
                        msg[b] = static_cast<uint8_t>((tid * 53u) ^ (iter * 19u) ^ (b * 7u));
                    }
                    CHECK(bobcat::encode(
                        n, k,
                        std::span<const uint8_t>(msg.data(), kb),
                        std::span<uint8_t>(cw.data(), nb)) == BOBCAT_OK);
                    for (uint32_t i = 0u; i < n; ++i) {
                        const uint8_t bit = static_cast<uint8_t>((cw[i >> 3u] >> (i & 7u)) & 1u);
                        llr[i] = (bit != 0u) ? static_cast<int8_t>(-22) : static_cast<int8_t>(22);
                    }
                    llr[(tid * 13u + iter) % n] = static_cast<int8_t>(-llr[(tid * 13u + iter) % n]);
                    bobcat::Options opts{};
                    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
                    const auto out = bobcat::decode_soft(
                        n, k,
                        std::span<const int8_t>(llr.data(), n),
                        g_ws_threads[tid].view(),
                        std::span<uint8_t>(dec.data(), kb),
                        [&](std::span<const uint8_t> cand, uint32_t ck) noexcept {
                            return ck == k && std::memcmp(cand.data(), msg.data(), kb) == 0;
                        },
                        opts);
                    CHECK(out.ok() && out.verified());
                    CHECK(std::memcmp(dec.data(), msg.data(), kb) == 0);
                }
            });
        }
        for (auto &t : pool) {
            t.join();
        }
    }

    std::printf("PASS: test_fec_cxx20_alloc (0 heap allocations, 4-thread L1 concurrent stress clean)\n");
    return 0;
}
