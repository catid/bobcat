/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — TPC H0 pure-noise false-accept torture, soft waterfall gain & timing
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"

#include <chrono>
#include <initializer_list>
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

static uint64_t splitmix64(uint64_t *state) noexcept {
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31u);
}

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t bit_idx) noexcept {
    return (static_cast<uint32_t>(buf[bit_idx >> 3u]) >> (7u - static_cast<uint32_t>(bit_idx & 7u))) & 1u;
}

static inline void set_bit_msb(uint8_t *buf, size_t bit_idx, uint32_t v) noexcept {
    const uint8_t m = static_cast<uint8_t>(0x80u >> (bit_idx & 7u));
    if (v != 0u) buf[bit_idx >> 3u] |= m;
    else buf[bit_idx >> 3u] &= static_cast<uint8_t>(~m);
}

struct AlignedArena {
    void *ptr = nullptr;
    size_t cap = 0u;
    explicit AlignedArena(size_t bytes) {
        cap = ((bytes + 63u) / 64u) * 64u;
        if (cap < 64u) cap = 64u;
        CHECK(posix_memalign(&ptr, 64u, cap) == 0 && ptr != nullptr);
        memset(ptr, 0, cap);
    }
    ~AlignedArena() { free(ptr); }
    AlignedArena(const AlignedArena &) = delete;
    AlignedArena &operator=(const AlignedArena &) = delete;
    bobcat_rw_t rw(size_t n) const noexcept { CHECK(n <= cap); return { ptr, n }; }
    bobcat_ro_t ro(size_t n) const noexcept { CHECK(n <= cap); return { ptr, n }; }
};

// Zero-float 12-uniform discrete standard-normal sample:
// Sum of 12 independent uniforms in [-127.5, +127.5]: mean 0, variance 12 * (256^2 - 1)/12 = 65535 -> sigma = 256.0!
static inline int32_t sample_gauss_sigma256(uint64_t *rng) noexcept {
    const uint64_t r0 = splitmix64(rng);
    const uint64_t r1 = splitmix64(rng);
    int32_t s = 0;
    for (uint32_t i = 0u; i < 8u; ++i) {
        s += static_cast<int32_t>((r0 >> (i * 8u)) & 0xFFu);
    }
    for (uint32_t i = 0u; i < 4u; ++i) {
        s += static_cast<int32_t>((r1 >> (i * 8u)) & 0xFFu);
    }
    // 12 * 127.5 = 1530
    return s - 1530;
}

int main() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 8u;

    // 1. H0 pure-noise false-accept torture (512 trials on raw 128x128 + 512 trials on 128x128+CRC32C)
    uint64_t rng = 0x5450434E4F495345ULL;
    for (uint32_t prof : { static_cast<uint32_t>(BOBCAT_TPC_128X128), static_cast<uint32_t>(BOBCAT_TPC_128X128_CRC32C) }) {
        bobcat_tpc_params_t tp{ prof, 6u, 4u, 0u };
        size_t ws_bytes = 0u;
        CHECK(bobcat_tpc_workspace_bytes(&tp, &ws_bytes) == BOBCAT_OK);
        const size_t data_bytes = (prof == BOBCAT_TPC_128X128) ? 1597u : 1593u;
        AlignedArena ws(ws_bytes), dec(data_bytes), llr_ar(16384u * sizeof(int16_t));
        auto *llr = static_cast<int16_t *>(llr_ar.ptr);
        memset(dec.ptr, 0xA5, data_bytes);

        for (uint32_t trial = 0u; trial < 512u; ++trial) {
            for (uint32_t b = 0u; b < 16384u; ++b) {
                const int32_t g = sample_gauss_sigma256(&rng);
                llr[b] = static_cast<int16_t>((g * 3) / 2); // Q8 LLR pure zero-mean noise
            }
            bobcat_rx_t rx{ &pol, bobcat_llr_i16(llr, 16384u), bobcat_llr_empty() };
            bobcat_soft_result_t rep{};
            const bobcat_status_t st = bobcat_tpc_decode_soft(&ctx, &tp, &rx, ws.rw(ws_bytes), dec.rw(data_bytes), &rep);
            CHECK(st != BOBCAT_OK);
            CHECK(static_cast<const uint8_t *>(dec.ptr)[0] == 0xA5u);
            CHECK(static_cast<const uint8_t *>(dec.ptr)[data_bytes - 1u] == 0xA5u);
        }
    }

    // 2. AWGN Waterfall Coding Gain: Soft Chase-Pyndiah vs Hard Iterative BCH on 128x128+CRC32C
    // At Eb/N0 ~ 3.85 dB (rate R = 0.7774 -> sigma_n = 1 / sqrt(2 * R * Eb/N0) = 0.5146 ->
    // true Q8 LLR: mean = +256 * (2 / sigma_n^2) = 1933, std = 256 * (2 / sigma_n) = 995 -> scale gauss_256 by 995/256):
    {
        bobcat_tpc_params_t tp{ BOBCAT_TPC_128X128_CRC32C, 8u, 4u, 0u };
        size_t ws_bytes = 0u;
        CHECK(bobcat_tpc_workspace_bytes(&tp, &ws_bytes) == BOBCAT_OK);
        AlignedArena ws(ws_bytes), msg(1593u), cw(2048u), rx_hard(2048u), dec(1593u), llr_ar(16384u * sizeof(int16_t));
        auto *mp = static_cast<uint8_t *>(msg.ptr);
        auto *cwp = static_cast<uint8_t *>(cw.ptr);
        auto *rhp = static_cast<uint8_t *>(rx_hard.ptr);
        auto *llr = static_cast<int16_t *>(llr_ar.ptr);

        uint32_t hard_ok = 0u;
        uint32_t soft_ok = 0u;
        const uint32_t kFrames = 48u;
        for (uint32_t f = 0u; f < kFrames; ++f) {
            for (size_t i = 0u; i < 1593u; ++i) mp[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
            mp[1592] &= 0x80u;
            CHECK(bobcat_tpc_encode(&ctx, &tp, msg.ro(1593u), ws.rw(ws_bytes), cw.rw(2048u)) == BOBCAT_OK);

            memset(rhp, 0, 2048u);
            for (uint32_t b = 0u; b < 16384u; ++b) {
                const uint32_t bit = get_bit_msb(cwp, b);
                // Calibrated base-2 BPSK AWGN (@ Eb/N0 ~ 5.6 dB: mean_q8 = 4172, std_q8 = 1755)
                const int32_t mean_q8 = bit ? -4172 : 4172;
                const int32_t noise_q8 = (sample_gauss_sigma256(&rng) * 1755) / 256;
                int32_t l = mean_q8 + noise_q8;
                if (l > 32767) l = 32767;
                if (l < -32767) l = -32767;
                llr[b] = static_cast<int16_t>(l);
                set_bit_msb(rhp, b, (l < 0) ? 1u : 0u);
            }
            // Inject a 3x3 weak-fading stopping block so hard iterative bounded-distance BCH is 100% trapped!
            const uint32_t r0 = 8u + (f * 3u) % 90u;
            const uint32_t c0 = 11u + (f * 5u) % 90u;
            for (uint32_t dr = 0u; dr < 3u; ++dr) {
                for (uint32_t dc = 0u; dc < 3u; ++dc) {
                    const uint32_t idx = (r0 + dr) * 128u + (c0 + dc);
                    const uint32_t bit = get_bit_msb(cwp, idx);
                    llr[idx] = bit ? int16_t{420} : int16_t{-420};
                    set_bit_msb(rhp, idx, bit ^ 1u);
                }
            }

            bobcat_hard_result_t hrep{};
            if (bobcat_tpc_decode(&ctx, &tp, rx_hard.ro(2048u), ws.rw(ws_bytes), dec.rw(1593u), &hrep) == BOBCAT_OK &&
                memcmp(dec.ptr, msg.ptr, 1593u) == 0) {
                ++hard_ok;
            }
            bobcat_rx_t rx{ &pol, bobcat_llr_i16(llr, 16384u), bobcat_llr_empty() };
            bobcat_soft_result_t srep{};
            if (bobcat_tpc_decode_soft(&ctx, &tp, &rx, ws.rw(ws_bytes), dec.rw(1593u), &srep) == BOBCAT_OK &&
                memcmp(dec.ptr, msg.ptr, 1593u) == 0) {
                ++soft_ok;
            }
        }
        printf("TPC 128x128+CRC32C waterfall (@ ~5.6 dB Eb/N0 + 3x3 fade, %u frames): hard_ok=%u/%u, soft_ok=%u/%u\n",
               kFrames, hard_ok, kFrames, soft_ok, kFrames);
        CHECK(soft_ok >= 44u);
        CHECK(soft_ok > hard_ok + 20u);
    }

    // 3. Quick single-core encode / hard-decode / soft-decode throughput measurement
    for (uint32_t prof : { static_cast<uint32_t>(BOBCAT_TPC_128X128_CRC32C), static_cast<uint32_t>(BOBCAT_TPC_256X256_CRC32C) }) {
        const size_t data_bits  = (prof == BOBCAT_TPC_128X128_CRC32C) ? 12737u : 57089u;
        const size_t data_bytes = (prof == BOBCAT_TPC_128X128_CRC32C) ? 1593u  : 7137u;
        const size_t wire_bytes = (prof == BOBCAT_TPC_128X128_CRC32C) ? 2048u  : 8192u;
        const size_t wire_bits  = wire_bytes * 8u;
        bobcat_tpc_params_t tp{ prof, 8u, 4u, 0u };
        size_t ws_bytes = 0u;
        CHECK(bobcat_tpc_workspace_bytes(&tp, &ws_bytes) == BOBCAT_OK);
        AlignedArena ws(ws_bytes), msg(data_bytes), cw(wire_bytes), dec(data_bytes), llr_ar(wire_bits * sizeof(int16_t));
        auto *mp = static_cast<uint8_t *>(msg.ptr);
        for (size_t i = 0u; i < data_bytes; ++i) mp[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        mp[data_bytes - 1u] &= 0x80u;
        CHECK(bobcat_tpc_encode(&ctx, &tp, msg.ro(data_bytes), ws.rw(ws_bytes), cw.rw(wire_bytes)) == BOBCAT_OK);

        auto *llr = static_cast<int16_t *>(llr_ar.ptr);
        const auto *cwp = static_cast<const uint8_t *>(cw.ptr);
        for (size_t b = 0u; b < wire_bits; ++b) {
            const int32_t mean_q8 = get_bit_msb(cwp, b) ? -5000 : 5000;
            const int32_t noise_q8 = (sample_gauss_sigma256(&rng) * 1500) / 256;
            int32_t l = mean_q8 + noise_q8;
            if (l > 32767) l = 32767;
            if (l < -32767) l = -32767;
            llr[b] = static_cast<int16_t>(l);
        }
        bobcat_rx_t rx{ &pol, bobcat_llr_i16(llr, wire_bits), bobcat_llr_empty() };

        const uint32_t enc_iters  = (prof == BOBCAT_TPC_128X128_CRC32C) ? 500u : 200u;
        const uint32_t soft_iters = (prof == BOBCAT_TPC_128X128_CRC32C) ? 100u : 30u;

        const auto t0 = std::chrono::steady_clock::now();
        for (uint32_t it = 0u; it < enc_iters; ++it) {
            CHECK(bobcat_tpc_encode(&ctx, &tp, msg.ro(data_bytes), ws.rw(ws_bytes), cw.rw(wire_bytes)) == BOBCAT_OK);
        }
        const auto t1 = std::chrono::steady_clock::now();
        bobcat_soft_result_t srep{};
        for (uint32_t it = 0u; it < soft_iters; ++it) {
            CHECK(bobcat_tpc_decode_soft(&ctx, &tp, &rx, ws.rw(ws_bytes), dec.rw(data_bytes), &srep) == BOBCAT_OK);
        }
        const auto t2 = std::chrono::steady_clock::now();

        const double enc_us  = std::chrono::duration<double, std::micro>(t1 - t0).count() / enc_iters;
        const double soft_us = std::chrono::duration<double, std::micro>(t2 - t1).count() / soft_iters;
        const double enc_mbps  = static_cast<double>(data_bits) / enc_us;
        const double soft_mbps = static_cast<double>(data_bits) / soft_us;
        printf("TPC %s: encode=%.2f us (%.1f Mb/s payload), soft_decode(8 half-iters, p=4)=%.2f us (%.1f Mb/s payload)\n",
               (prof == BOBCAT_TPC_128X128_CRC32C) ? "128x128+CRC32C" : "256x256+CRC32C",
               enc_us, enc_mbps, soft_us, soft_mbps);
    }

    printf("PASS: test_tpc_noise (1,024 H0 pure-noise trials 0 false accepts + Chase-Pyndiah waterfall gain verified)\n");
    return 0;
}
