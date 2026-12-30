/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Deterministic B1 SHA-256 + SplitMix64 test harness PRNG
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_TESTS_VERIFY_PRNG_SHA256_HPP
#define BOBCAT_TESTS_VERIFY_PRNG_SHA256_HPP

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace bobcat::test_util {

struct SplitMix64 {
    uint64_t state;

    explicit constexpr SplitMix64(uint64_t seed) noexcept : state(seed) {}

    constexpr uint64_t next() noexcept {
        uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31u);
    }

    double next_uniform01() noexcept {
        return (static_cast<double>(next() >> 11u) + 0.5) * (1.0 / 9007199254740992.0);
    }
};

static inline uint32_t rotr32(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

static inline uint64_t sha256_first64_be(const void *data, size_t len) noexcept {
    static constexpr uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };

    uint32_t h0 = 0x6a09e667u;
    uint32_t h1 = 0xbb67ae85u;
    uint32_t h2 = 0x3c6ef372u;
    uint32_t h3 = 0xa54ff53au;
    uint32_t h4 = 0x510e527fu;
    uint32_t h5 = 0x9b05688cu;
    uint32_t h6 = 0x1f83d9abu;
    uint32_t h7 = 0x5be0cd19u;

    const uint8_t *bytes = static_cast<const uint8_t *>(data);
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ULL;

    size_t total_blocks = ((len + 9u + 63u) / 64u);
    for (size_t blk = 0u; blk < total_blocks; ++blk) {
        uint8_t block[64];
        std::memset(block, 0, sizeof(block));
        const size_t base = blk * 64u;
        for (size_t i = 0u; i < 64u; ++i) {
            const size_t pos = base + i;
            if (pos < len) {
                block[i] = bytes[pos];
            } else if (pos == len) {
                block[i] = 0x80u;
            }
        }
        if (blk + 1u == total_blocks) {
            for (size_t b = 0u; b < 8u; ++b) {
                block[63u - b] = static_cast<uint8_t>((bit_len >> (b * 8u)) & 0xFFu);
            }
        }

        uint32_t w[64];
        for (size_t i = 0u; i < 16u; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4u + 0u]) << 24u) |
                   (static_cast<uint32_t>(block[i * 4u + 1u]) << 16u) |
                   (static_cast<uint32_t>(block[i * 4u + 2u]) << 8u) |
                   (static_cast<uint32_t>(block[i * 4u + 3u]));
        }
        for (size_t i = 16u; i < 64u; ++i) {
            const uint32_t s0 = rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const uint32_t s1 = rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }

        uint32_t a = h0;
        uint32_t b = h1;
        uint32_t c = h2;
        uint32_t d = h3;
        uint32_t e = h4;
        uint32_t f = h5;
        uint32_t g = h6;
        uint32_t h = h7;

        for (size_t i = 0u; i < 64u; ++i) {
            const uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = h + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        h0 += a;
        h1 += b;
        h2 += c;
        h3 += d;
        h4 += e;
        h5 += f;
        h6 += g;
        h7 += h;
    }

    return (static_cast<uint64_t>(h0) << 32u) | static_cast<uint64_t>(h1);
}

static inline uint64_t b1_trial_seed(
    const char *suite,
    const char *profile,
    int32_t snr_cdb,
    const char *split,
    uint64_t trial) noexcept {
    char buf[128];
    const int n = std::snprintf(
        buf, sizeof(buf), "B1/%s/%s/%d/%s/%llu",
        suite, profile, static_cast<int>(snr_cdb), split,
        static_cast<unsigned long long>(trial));
    if (n <= 0) {
        return 0ULL;
    }
    const size_t len = (static_cast<size_t>(n) < sizeof(buf))
        ? static_cast<size_t>(n)
        : (sizeof(buf) - 1u);
    return sha256_first64_be(buf, len);
}

static inline int16_t round_q12_clamped(double x) noexcept {
    const double scaled = std::nearbyint(x * 4096.0);
    if (scaled >= 32767.0) {
        return 32767;
    }
    if (scaled <= -32768.0) {
        return -32768;
    }
    return static_cast<int16_t>(scaled);
}

// Section 5.4 Box-Muller cosine then sine channel sample generator -> Q12
static inline void sample_awgn_q12(
    SplitMix64 &rng,
    const uint8_t *tx_bits_msb,
    size_t count,
    double signal_amp,
    double sigma,
    int16_t *out_q12) noexcept {
    static constexpr double kTwoPi = 6.283185307179586476925286766559;
    size_t i = 0u;
    while (i < count) {
        const double u1 = rng.next_uniform01();
        const double u2 = rng.next_uniform01();
        const double r = sigma * std::sqrt(-2.0 * std::log(u1));
        const double theta = kTwoPi * u2;
        const double n0 = r * std::cos(theta);
        const double n1 = r * std::sin(theta);

        const uint32_t b0 = (tx_bits_msb != nullptr)
            ? ((tx_bits_msb[i >> 3u] >> (7u - (i & 7u))) & 1u)
            : 0u;
        const double s0 = (b0 == 0u) ? signal_amp : -signal_amp;
        out_q12[i] = round_q12_clamped(s0 + n0);
        ++i;

        if (i < count) {
            const uint32_t b1 = (tx_bits_msb != nullptr)
                ? ((tx_bits_msb[i >> 3u] >> (7u - (i & 7u))) & 1u)
                : 0u;
            const double s1 = (b1 == 0u) ? signal_amp : -signal_amp;
            out_q12[i] = round_q12_clamped(s1 + n1);
            ++i;
        }
    }
}

} // namespace bobcat::test_util

#endif // BOBCAT_TESTS_VERIFY_PRNG_SHA256_HPP
