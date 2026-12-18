/*
 * Bobcat (BOBCAT_1.0) — Frozen KAT & Preset Wire-Vector Suite for Viterbi, WAVA, CCSDS & MLSE
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond);  \
            exit(1);                                                           \
        }                                                                      \
    } while (0)

// Minimal freestanding SHA-256 for verifying normative M17 LSF digest prefix c94fb1fc175140fb
static inline uint32_t rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_compute(const uint8_t *msg, size_t len, uint8_t out32[32]) {
    static constexpr uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    uint8_t block[128] = { 0 };
    REQUIRE(len < 56u);
    memcpy(block, msg, len);
    block[len] = 0x80u;
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ULL;
    for (int i = 0; i < 8; ++i) {
        block[63 - i] = static_cast<uint8_t>((bit_len >> (8 * i)) & 0xFFu);
    }

    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[4 * i]) << 24u) |
               (static_cast<uint32_t>(block[4 * i + 1]) << 16u) |
               (static_cast<uint32_t>(block[4 * i + 2]) << 8u) |
               static_cast<uint32_t>(block[4 * i + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr32(w[i - 15], 7u) ^ rotr32(w[i - 15], 18u) ^ (w[i - 15] >> 3u);
        const uint32_t s1 = rotr32(w[i - 2], 17u) ^ rotr32(w[i - 2], 19u) ^ (w[i - 2] >> 10u);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t temp1 = hh + S1 + ch + kK[i] + w[i];
        const uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t temp2 = S0 + maj;
        hh = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;

    for (int i = 0; i < 8; ++i) {
        out32[4 * i]     = static_cast<uint8_t>((h[i] >> 24u) & 0xFFu);
        out32[4 * i + 1] = static_cast<uint8_t>((h[i] >> 16u) & 0xFFu);
        out32[4 * i + 2] = static_cast<uint8_t>((h[i] >> 8u) & 0xFFu);
        out32[4 * i + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
    }
}

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t idx) {
    return (static_cast<uint32_t>(buf[idx >> 3u]) >> (7u - static_cast<uint32_t>(idx & 7u))) & 1u;
}

static void *alloc_ws(size_t bytes) {
    void *ptr = nullptr;
    REQUIRE(posix_memalign(&ptr, 64u, bytes) == 0);
    return ptr;
}

// 1. Frozen K=7 1-bit impulse vectors: ba48 (CCSDS), 7584 (DSN), df2c (WLAN), ef1c (DVB)
static void test_k7_impulse_vectors(const bobcat_context_t *ctx) {
    struct ImpulseVec {
        uint32_t g0, g1, inv;
        uint8_t exp0, exp1;
    };
    const ImpulseVec vecs[4] = {
        { 0x4fu, 0x6du, 2u, 0xbau, 0x48u }, // CCSDS
        { 0x6du, 0x4fu, 1u, 0x75u, 0x84u }, // Voyager / DSN
        { 0x6du, 0x4fu, 0u, 0xdfu, 0x2cu }, // 802.11 WLAN
        { 0x4fu, 0x6du, 0u, 0xefu, 0x1cu }, // DVB-S
    };
    const uint8_t msg[1] = { 0x80u }; // 1-bit message `1` MSB-first

    for (int i = 0; i < 4; ++i) {
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = 7u;
        p.data_bits = 1u;
        p.g0 = vecs[i].g0;
        p.g1 = vecs[i].g1;
        p.invert = vecs[i].inv;
        p.termination = BOBCAT_ZERO_TAIL;
        p.puncture = 1ULL;
        p.period = 1u;
        p.list = 1u;
        p.profile = BOBCAT_TRELLIS_RAW;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);
        uint8_t coded[2] = { 0u, 0u };
        REQUIRE(bobcat_viterbi_wava_encode(ctx, &p, { msg, 1u }, { ws, ws_bytes }, { coded, 2u }) == BOBCAT_OK);
        REQUIRE(coded[0] == vecs[i].exp0);
        REQUIRE(coded[1] == vecs[i].exp1);
        free(ws);
    }
}

// 2. Frozen M17 LSF golden vector: bytes 00..1b -> SHA-256 prefix c94fb1fc175140fb + list-8 CRC rescue
static void test_m17_lsf_kat(const bobcat_context_t *ctx) {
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
    for (uint32_t i = 0u; i < 28u; ++i) {
        msg[i] = static_cast<uint8_t>(i);
    }
    uint8_t coded[46] = { 0 };
    REQUIRE(bobcat_viterbi_wava_encode(ctx, &p, { msg, 28u }, { ws, ws_bytes }, { coded, 46u }) == BOBCAT_OK);

    uint8_t digest[32];
    sha256_compute(coded, 46u, digest);
    const uint8_t exp_prefix[8] = { 0xc9u, 0x4fu, 0xb1u, 0xfcu, 0x17u, 0x51u, 0x40u, 0xfbu };
    REQUIRE(memcmp(digest, exp_prefix, 8u) == 0);

    // Inject a localized burst where list=1 ML picks a wrong nearby trellis detour (failing CRC),
    // while list=8 serial list-Viterbi finds the valid CRC-16 codeword and commits!
    int16_t llrs[368];
    for (uint32_t i = 0u; i < 368u; ++i) {
        llrs[i] = (get_bit_msb(coded, i) == 0u) ? 2600 : -2600;
    }
    // Flip 3 clustered punctured bits so ML path 0 picks an invalid-CRC detour (list=1 rejects),
    // while list=8 serial list-Viterbi rescues the valid CRC-16 codeword!
    llrs[40] = (llrs[40] > 0) ? -3000 : 3000;
    llrs[41] = (llrs[41] > 0) ? -3000 : 3000;
    llrs[43] = (llrs[43] > 0) ? -3000 : 3000;

    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.odds_bits = 8u;

    bobcat_rx_t rx{};
    rx.policy = &pol;
    rx.data = { llrs, 368u, 16u, 0u };

    uint8_t dec[28] = { 0 };
    bobcat_result_t rep{};
    bobcat_viterbi_wava_params_t p_l1 = p;
    p_l1.list = 1u;
    REQUIRE(bobcat_viterbi_wava_decode(ctx, &p_l1, &rx, { ws, ws_bytes }, { dec, 28u }, &rep)
            == BOBCAT_ERR_REJECTED_UNVERIFIED);
    REQUIRE(bobcat_viterbi_wava_decode(ctx, &p, &rx, { ws, ws_bytes }, { dec, 28u }, &rep) == BOBCAT_OK);
    REQUIRE(memcmp(dec, msg, 28u) == 0);
    REQUIRE(rep.verify.accepted == 1u);
    REQUIRE((rep.verify.flags & BOBCAT_V_CHECKS_PASS) != 0u);

    free(ws);
}

// 3. Preset round-trips: BLE K=4, M17 stream/packet, 802.11 1/2..5/6, DVB-S 1/2..7/8, HF-CTRL K=9 WAVA
static void test_all_presets_roundtrip(const bobcat_context_t *ctx) {
    struct Preset {
        uint32_t K, bits, g0, g1, inv, term, period, list;
        uint64_t punc;
        uint32_t exp_coded_bits;
    };
    const Preset presets[] = {
        // BLE K=4
        { 4u, 144u, 0x0fu, 0x0du, 0u, BOBCAT_ZERO_TAIL,   1u,  1u, 1ULL,     294u },
        // M17 stream & packet
        { 5u, 144u, 0x19u, 0x17u, 0u, BOBCAT_ZERO_TAIL,   12u, 4u, 0x7ffULL, 272u },
        { 5u, 206u, 0x19u, 0x17u, 0u, BOBCAT_ZERO_TAIL,   8u,  4u, 0x7fULL,  368u },
        // 802.11 BCC rates 1/2, 2/3, 3/4, 5/6
        { 7u, 120u, 0x6du, 0x4fu, 0u, BOBCAT_ZERO_TAIL,   1u,  1u, 1ULL,     252u },
        { 7u, 120u, 0x6du, 0x4fu, 0u, BOBCAT_TRUNCATED,   4u,  4u, 0x7ULL,   180u },
        { 7u, 120u, 0x6du, 0x4fu, 0u, BOBCAT_TRUNCATED,   6u,  4u, 0x27ULL,  160u },
        { 7u, 120u, 0x6du, 0x4fu, 0u, BOBCAT_TRUNCATED,   10u, 8u, 0x267ULL, 144u },
        // DVB-S rates 1/2, 2/3, 3/4, 5/6, 7/8
        { 7u, 168u, 0x4fu, 0x6du, 0u, BOBCAT_TRUNCATED,   1u,  1u, 1ULL,     336u },
        { 7u, 168u, 0x4fu, 0x6du, 0u, BOBCAT_TRUNCATED,   4u,  4u, 0xDULL,   252u },
        { 7u, 168u, 0x4fu, 0x6du, 0u, BOBCAT_TRUNCATED,   6u,  4u, 0x1BULL,  224u },
        { 7u, 168u, 0x4fu, 0x6du, 0u, BOBCAT_TRUNCATED,   10u, 8u, 0x19BULL, 202u },
        { 7u, 168u, 0x4fu, 0x6du, 0u, BOBCAT_TRUNCATED,   14u, 8u, 0x19ABULL,192u },
        // HF-CTRL K=9 4-pass WAVA
        { 9u, 64u,  0x1afu,0x11du,0u, BOBCAT_TAIL_BITING, 1u,  1u, 1ULL,     128u },
    };

    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.odds_bits = 8u;

    for (size_t idx = 0u; idx < sizeof(presets) / sizeof(presets[0]); ++idx) {
        const Preset &pr = presets[idx];
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = pr.K;
        p.data_bits = pr.bits;
        p.g0 = pr.g0;
        p.g1 = pr.g1;
        p.invert = pr.inv;
        p.termination = pr.term;
        p.puncture = pr.punc;
        p.period = pr.period;
        p.list = pr.list;
        p.profile = BOBCAT_TRELLIS_RAW;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        const size_t in_bytes = (pr.bits + 7u) / 8u;
        const size_t coded_bytes = (pr.exp_coded_bits + 7u) / 8u;
        uint8_t msg[32] = { 0 };
        for (size_t j = 0u; j < in_bytes; ++j) {
            msg[j] = static_cast<uint8_t>(0x37u + 19u * j + idx);
        }
        if ((pr.bits & 7u) != 0u) {
            msg[in_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - (pr.bits & 7u)));
        }

        uint8_t coded[64] = { 0 };
        REQUIRE(bobcat_viterbi_wava_encode(ctx, &p, { msg, in_bytes }, { ws, ws_bytes }, { coded, coded_bytes }) == BOBCAT_OK);

        int16_t llrs[512];
        for (uint32_t i = 0u; i < pr.exp_coded_bits; ++i) {
            llrs[i] = (get_bit_msb(coded, i) == 0u) ? 3200 : -3200;
        }
        uint32_t exp_corr = 2u;
        if (pr.period == 14u) {
            llrs[7] = (llrs[7] > 0) ? -300 : 300;
            exp_corr = 1u;
        } else if (pr.period == 10u) {
            llrs[7] = static_cast<int16_t>(-llrs[7]);
            exp_corr = 1u;
        } else {
            llrs[7] = static_cast<int16_t>(-llrs[7]);
            llrs[pr.exp_coded_bits / 2u] = static_cast<int16_t>(-llrs[pr.exp_coded_bits / 2u]);
            exp_corr = 2u;
        }

        int16_t ref_llrs[32];
        for (int r = 0; r < 32; ++r) ref_llrs[r] = 2000;
        bobcat_rx_t rx{};
        rx.policy = &pol;
        rx.data = { llrs, pr.exp_coded_bits, 16u, 0u };
        rx.reference = { ref_llrs, 32u, 16u, 0u };

        uint8_t dec[32] = { 0 };
        bobcat_result_t rep{};
        REQUIRE(bobcat_viterbi_wava_decode(ctx, &p, &rx, { ws, ws_bytes }, { dec, in_bytes }, &rep) == BOBCAT_OK);
        REQUIRE(memcmp(dec, msg, in_bytes) == 0);
        REQUIRE(rep.corrected == exp_corr);
        free(ws);
    }
}

// 4. Concatenated CCSDS_RS: terminated laboratory fixture (I=1,2) & truncated known-start flight fixture (I=3)
static void test_ccsds_concatenated_fixtures(const bobcat_context_t *ctx) {
    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.odds_bits = 10u;

    for (uint32_t mode = 0u; mode < 2u; ++mode) {
        const uint32_t I = (mode == 0u) ? 1u : 3u;
        bobcat_viterbi_wava_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.constraint = 7u;
        p.data_bits = 2040u * I;
        p.g0 = 0x4fu;
        p.g1 = 0x6du;
        p.invert = 2u;
        p.termination = (mode == 0u) ? BOBCAT_ZERO_TAIL : BOBCAT_TRUNCATED;
        p.puncture = 1ULL;
        p.period = 1u;
        p.list = 32u;
        p.profile = BOBCAT_TRELLIS_CCSDS_RS;
        p.interleave = I;
        p.start_state = (mode == 0u) ? 0u : 0x2Bu;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        const size_t msg_bytes = 223u * I;
        const uint32_t T = (mode == 0u) ? (2040u * I + 6u) : (2040u * I);
        const uint32_t coded_bits = 2u * T;
        const size_t coded_bytes = (coded_bits + 7u) / 8u;

        uint8_t *msg = static_cast<uint8_t *>(calloc(msg_bytes, 1u));
        uint8_t *coded = static_cast<uint8_t *>(calloc(coded_bytes, 1u));
        int16_t *llrs = static_cast<int16_t *>(calloc(coded_bits, sizeof(int16_t)));
        uint8_t *dec = static_cast<uint8_t *>(calloc(msg_bytes, 1u));
        REQUIRE(msg && coded && llrs && dec);

        for (size_t j = 0u; j < msg_bytes; ++j) {
            msg[j] = static_cast<uint8_t>((j * 73u + 19u + mode) & 0xFFu);
        }

        REQUIRE(bobcat_viterbi_wava_encode(ctx, &p, { msg, msg_bytes }, { ws, ws_bytes }, { coded, coded_bytes }) == BOBCAT_OK);

        for (uint32_t i = 0u; i < coded_bits; ++i) {
            llrs[i] = (get_bit_msb(coded, i) == 0u) ? 900 : -900;
        }
        // Inject 12 multi-bit inner bursts (erased/inverted LLRs) across the frame
        for (uint32_t burst = 0u; burst < 12u; ++burst) {
            const uint32_t base = 60u + burst * 290u;
            if (base + 5u < coded_bits) {
                llrs[base + 0u] = static_cast<int16_t>(-llrs[base + 0u] / 4);
                llrs[base + 1u] = 0;
                llrs[base + 2u] = static_cast<int16_t>(-llrs[base + 2u] / 2);
                llrs[base + 3u] = 0;
                llrs[base + 4u] = static_cast<int16_t>(-llrs[base + 4u] / 4);
            }
        }

        bobcat_rx_t rx{};
        rx.policy = &pol;
        rx.data = { llrs, coded_bits, 16u, 0u };

        // Must reject via regular decode and succeed via decode_ccsds!
        bobcat_result_t rep{};
        REQUIRE(bobcat_viterbi_wava_decode(ctx, &p, &rx, { ws, ws_bytes }, { dec, msg_bytes }, &rep)
                == BOBCAT_ERR_INVALID_ARG);
        REQUIRE(bobcat_viterbi_wava_decode_ccsds(ctx, &p, &rx, { ws, ws_bytes }, { dec, msg_bytes }, &rep)
                == BOBCAT_OK);
        REQUIRE(memcmp(dec, msg, msg_bytes) == 0);
        REQUIRE(rep.verify.accepted == 1u);
        REQUIRE(rep.kind == BOBCAT_SOFT_LIST_CONFIRMED);

        free(dec);
        free(llrs);
        free(coded);
        free(msg);
        free(ws);
    }
}

// 5. FM0 & Miller (M = 2, 4, 8) 128-bit RFID Gen2 KAT (recovering half-symbol errors that break pair-slicing)
static void test_fm0_miller_128_kat(const bobcat_context_t *ctx) {
    bobcat_verify_policy_t pol{};
    REQUIRE(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.odds_bits = 8u;

    const uint8_t epc128[16] = {
        0x30, 0x00, 0xE2, 0x80, 0x11, 0x60, 0x60, 0x00,
        0x02, 0x0B, 0x5A, 0x9C, 0xD3, 0x4E, 0x71, 0x19
    };

    for (uint32_t mode = 0u; mode < 4u; ++mode) {
        bobcat_mlse_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.line_code = (mode == 0u) ? BOBCAT_FM0 : BOBCAT_MILLER;
        p.data_bits = 128u;
        p.m = (mode == 0u) ? 1u : (1u << mode); // 1 for FM0, 2/4/8 for Miller
        p.list = (mode == 3u) ? 8u : 1u;
        p.last_level = 1u;
        p.last_bit = (mode == 0u) ? 0u : 1u;

        size_t ws_bytes = 0u;
        REQUIRE(bobcat_mlse_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws = alloc_ws(ws_bytes);

        int16_t llrs[256];
        uint32_t l = p.last_level;
        uint32_t pb = p.last_bit;
        for (uint32_t t = 0u; t < 128u; ++t) {
            const uint32_t b = get_bit_msb(epc128, t);
            uint32_t a = 0u, d = 0u;
            if (p.line_code == BOBCAT_FM0) {
                a = l ^ 1u;
                d = a ^ (1u - b);
                l = d;
            } else {
                a = l ^ ((1u - pb) & (1u - b));
                d = a ^ b;
                l = d;
                pb = b;
            }
            llrs[2u * t]      = (a == 0u) ? 3800 : -3800;
            llrs[2u * t + 1u] = (d == 0u) ? 3800 : -3800;
        }
        // Corrupt isolated single half-symbols so naive symbol-by-symbol pair slicing is ambiguous,
        // while sequence MLSE resolves every bit uniquely via trellis memory!
        llrs[11] = static_cast<int16_t>(-llrs[11] / 6);
        llrs[74] = static_cast<int16_t>(-llrs[74] / 6);
        llrs[199] = static_cast<int16_t>(-llrs[199] / 6);

        bobcat_rx_t rx{};
        rx.policy = &pol;
        rx.data = { llrs, 256u, 16u, 0u };

        uint8_t dec[16] = { 0 };
        bobcat_result_t rep{};
        REQUIRE(bobcat_mlse_decode(ctx, &p, &rx, { ws, ws_bytes }, { dec, 16u }, &rep) == BOBCAT_OK);
        REQUIRE(memcmp(dec, epc128, 16u) == 0);
        REQUIRE(rep.corrected == 3u);
        free(ws);
    }
}

static void test_wava_same_state_tie_rejection(const bobcat_context_t *ctx) {
    bobcat_viterbi_wava_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version = BOBCAT_ABI_VERSION;
    p.profile = BOBCAT_TRELLIS_RAW;
    p.constraint = 7u;
    p.g0 = 0171u;
    p.g1 = 0133u;
    p.termination = BOBCAT_TAIL_BITING;
    p.data_bits = 32u;
    p.period = 1u;
    p.puncture = 1ULL;
    p.list = 1u;

    size_t ws_bytes = 0u;
    REQUIRE(bobcat_viterbi_wava_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
    void *ws = nullptr;
    REQUIRE(posix_memalign(&ws, 64u, ws_bytes) == 0);

    const uint8_t msg0[4] = { 0x00u, 0x00u, 0x00u, 0x00u };
    const uint8_t msg1[4] = { 0x80u, 0x00u, 0x00u, 0x00u };
    uint8_t cw0[8] = {}, cw1[8] = {};
    REQUIRE(bobcat_viterbi_wava_encode(ctx, &p, { msg0, 4u }, { ws, ws_bytes }, { cw0, 8u }) == BOBCAT_OK);
    REQUIRE(bobcat_viterbi_wava_encode(ctx, &p, { msg1, 4u }, { ws, ws_bytes }, { cw1, 8u }) == BOBCAT_OK);
    REQUIRE(memcmp(cw0, cw1, 8u) != 0);

    int16_t llrs[64];
    for (uint32_t i = 0u; i < 64u; ++i) {
        const uint32_t b0 = (cw0[i >> 3u] >> (7u - (i & 7u))) & 1u;
        const uint32_t b1 = (cw1[i >> 3u] >> (7u - (i & 7u))) & 1u;
        llrs[i] = (b0 != b1) ? int16_t{0} : (b0 ? int16_t{-2400} : int16_t{2400});
    }
    int16_t ref32[32];
    for (int i = 0; i < 32; ++i) ref32[i] = 2400;

    bobcat_verify_policy_t pol_a{};
    REQUIRE(bobcat_verify_policy_init(&pol_a, sizeof(pol_a)) == BOBCAT_OK);
    pol_a.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol_a.odds_bits = 4u;

    uint8_t dec[4];
    memset(dec, 0xCC, sizeof(dec));
    bobcat_result_t rep{};
    bobcat_rx_t rx_a = { &pol_a, { llrs, 64u, 16u, 0u }, { ref32, 32u, 16u, 0u } };
    REQUIRE(bobcat_viterbi_wava_decode(ctx, &p, &rx_a, { ws, ws_bytes }, { dec, 4u }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
    for (int i = 0; i < 4; ++i) REQUIRE(dec[i] == 0xCCu);

    free(ws);
}

} // namespace

int main() {
    bobcat_context_t ctx{};
    REQUIRE(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    test_k7_impulse_vectors(&ctx);
    test_m17_lsf_kat(&ctx);
    test_all_presets_roundtrip(&ctx);
    test_ccsds_concatenated_fixtures(&ctx);
    test_fm0_miller_128_kat(&ctx);
    test_wava_same_state_tie_rejection(&ctx);
    {
        // BC-P0-02 regression: K=9, 64-bit tail-biting exact circular tie where
        // pass-0 unconstrained minimum states (states 2, 3) differ from equal-cost
        // closed circular minima (states 0, 1 both at dis=1600).
        bobcat_viterbi_wava_params_t pk9{};
        pk9.struct_bytes = sizeof(pk9);
        pk9.abi_version = BOBCAT_ABI_VERSION;
        pk9.constraint = 9u;
        pk9.data_bits = 64u;
        pk9.g0 = 0x1AFu;
        pk9.g1 = 0x11Du;
        pk9.invert = 0u;
        pk9.termination = BOBCAT_TAIL_BITING;
        pk9.period = 1u;
        pk9.puncture = 1ULL;
        pk9.list = 1u;
        pk9.profile = BOBCAT_TRELLIS_RAW;
        size_t wk9 = 0u;
        REQUIRE(bobcat_viterbi_wava_workspace_bytes(&pk9, &wk9) == BOBCAT_OK);
        void *wsk9 = nullptr;
        REQUIRE(posix_memalign(&wsk9, 64u, wk9) == 0);
        const uint8_t m0[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
        const uint8_t m1[8] = { 0, 0, 0, 0, 0, 0, 0, 1 };
        uint8_t c0[16] = {}, c1[16] = {};
        REQUIRE(bobcat_viterbi_wava_encode(&ctx, &pk9, { m0, 8u }, { wsk9, wk9 }, { c0, 16u }) == BOBCAT_OK);
        REQUIRE(bobcat_viterbi_wava_encode(&ctx, &pk9, { m1, 8u }, { wsk9, wk9 }, { c1, 16u }) == BOBCAT_OK);
        int16_t llrs[128];
        for (int i = 0; i < 128; ++i) llrs[i] = 2400;
        const int16_t head16[16] = {
            100, 2400, 100, 100,  100, 100, 2400, 100,
            100, 2400, 2400, 2400,  100, 2400, 100, 100
        };
        for (int i = 0; i < 16; ++i) llrs[i] = head16[i];
        llrs[124] = -300; llrs[125] = -300; llrs[126] = -500; llrs[127] = -500;
        auto cw_dis = [&](const uint8_t *cw) {
            int64_t d = 0;
            for (uint32_t i = 0u; i < 128u; ++i) {
                const uint32_t b = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                const int16_t v = llrs[i];
                if ((b == 0u && v < 0) || (b == 1u && v > 0)) d += (v < 0 ? -v : v);
            }
            return d;
        };
        REQUIRE(cw_dis(c0) == 1600 && cw_dis(c1) == 1600);
        int16_t ref32[32];
        for (int i = 0; i < 32; ++i) ref32[i] = 2400;
        bobcat_verify_policy_t pol_a{};
        REQUIRE(bobcat_verify_policy_init(&pol_a, sizeof(pol_a)) == BOBCAT_OK);
        pol_a.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_a.odds_bits = 6u;
        uint8_t out[8];
        memset(out, 0xEE, sizeof(out));
        bobcat_result_t rep{};
        bobcat_rx_t rx_a{ &pol_a, { llrs, 128u, 16u, 0u }, { ref32, 32u, 16u, 0u } };
        REQUIRE(bobcat_viterbi_wava_decode(&ctx, &pk9, &rx_a, { wsk9, wk9 }, { out, 8u }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        for (int i = 0; i < 8; ++i) REQUIRE(out[i] == 0xEEu);
        bobcat_verify_policy_t pol_c = pol_a;
        pol_c.tail_mode = BOBCAT_TAIL_CELL;
        pol_c.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_viterbi_wava_cell_tag(pk9), &pol_c);
        REQUIRE(pol_c.calibration_id != 0u);
        bobcat_rx_t rx_c{ &pol_c, { llrs, 128u, 16u, 0u }, { ref32, 32u, 16u, 0u } };
        REQUIRE(bobcat_viterbi_wava_decode(&ctx, &pk9, &rx_c, { wsk9, wk9 }, { out, 8u }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        for (int i = 0; i < 8; ++i) REQUIRE(out[i] == 0xEEu);
        // BC-P0-03 regression: weak d_min=2 trellis (g0=0x100, g1=0x001) reusing (0x1AF, 0x11D) cal_id MUST fail closed!
        bobcat_viterbi_wava_params_t pweak = pk9;
        pweak.g0 = 0x100u;
        pweak.g1 = 0x001u;
        int16_t clean_k9[128];
        for (int i = 0; i < 128; ++i) clean_k9[i] = 2400;
        bobcat_rx_t rx_weak{ &pol_c, { clean_k9, 128u, 16u, 0u }, { ref32, 32u, 16u, 0u } };
        REQUIRE(bobcat_viterbi_wava_decode(&ctx, &pweak, &rx_weak, { wsk9, wk9 }, { out, 8u }, &rep) == BOBCAT_ERR_CALIBRATION);
        for (int i = 0; i < 8; ++i) REQUIRE(out[i] == 0xEEu);

        // R2-P0-01: MLSE last_level / last_bit mismatch MUST fail closed under BOBCAT_TAIL_CELL!
        bobcat_mlse_params_t pml_ok{ sizeof(pml_ok), BOBCAT_ABI_VERSION, BOBCAT_FM0, 128u, 1u, 1u, 1u, 0u };
        bobcat_verify_policy_t pol_ml{};
        REQUIRE(bobcat_verify_policy_init(&pol_ml, sizeof(pol_ml)) == BOBCAT_OK);
        pol_ml.tail_mode = BOBCAT_TAIL_CELL;
        pol_ml.fa_bits = 20u;
        pol_ml.odds_bits = 10u;
        pol_ml.looks = 1u;
        pol_ml.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_mlse_cell_tag(pml_ok), &pol_ml);
        REQUIRE(pol_ml.calibration_id != 0u);
        bobcat_mlse_params_t pml_bad = pml_ok;
        pml_bad.last_level = 0u;
        int16_t ml_llrs[256];
        for (int i = 0; i < 256; ++i) ml_llrs[i] = 2000;
        uint8_t out_ml[16];
        memset(out_ml, 0xEE, sizeof(out_ml));
        bobcat_rx_t rx_ml{ &pol_ml, { ml_llrs, 256u, 16u, 0u }, { ref32, 32u, 16u, 0u } };
        REQUIRE(bobcat_mlse_decode(&ctx, &pml_bad, &rx_ml, { wsk9, wk9 }, { out_ml, 16u }, &rep) == BOBCAT_ERR_CALIBRATION);
        for (int i = 0; i < 16; ++i) REQUIRE(out_ml[i] == 0xEEu);
        // R3-P0-01: Default 0.00 dB (es_n0_q20 == 1048576u) and es_n0_q20 == 0u MUST fail closed on FM0!
        // Encode a valid FM0 codeword from last_level = 1 so valid SNR accepts while 0 dB / Q3 reject:
        for (int t = 0; t < 128; ++t) {
            // FM0 all-zero data from l = 1: a = l ^ 1, d = a ^ 1 = l => alternating (0,1), (0,1), ...
            ml_llrs[2 * t]     =  2400; // a = 0
            ml_llrs[2 * t + 1] = -2400; // d = 1
        }
        bobcat_verify_policy_t pol_ml_0db = pol_ml;
        pol_ml_0db.es_n0_q20 = 1048576u; // 0.00 dB default from bobcat_verify_policy_init
        bobcat_rx_t rx_ml_0db{ &pol_ml_0db, { ml_llrs, 256u, 16u, 0u }, { ref32, 32u, 16u, 0u } };
        REQUIRE(bobcat_mlse_decode(&ctx, &pml_ok, &rx_ml_0db, { wsk9, wk9 }, { out_ml, 16u }, &rep) == BOBCAT_ERR_CALIBRATION);
        for (int i = 0; i < 16; ++i) REQUIRE(out_ml[i] == 0xEEu);
        pol_ml_0db.es_n0_q20 = 0u;
        REQUIRE(bobcat_mlse_decode(&ctx, &pml_ok, &rx_ml_0db, { wsk9, wk9 }, { out_ml, 16u }, &rep) == BOBCAT_ERR_CALIBRATION);
        for (int i = 0; i < 16; ++i) REQUIRE(out_ml[i] == 0xEEu);
        // R3-P0-03: 8-bit Q3 LLRs under valid >= floor SNR MUST fail closed on FM0 under BOBCAT_TAIL_CELL!
        int8_t fm0_q3[256];
        for (int i = 0; i < 256; ++i) fm0_q3[i] = (ml_llrs[i] < 0) ? int8_t{-96} : int8_t{96};
        bobcat_rx_t rx_ml_q3{ &pol_ml, { fm0_q3, 256u, 8u, 0u }, { ref32, 32u, 16u, 0u } };
        REQUIRE(bobcat_mlse_decode(&ctx, &pml_ok, &rx_ml_q3, { wsk9, wk9 }, { out_ml, 16u }, &rep) == BOBCAT_ERR_CALIBRATION);
        for (int i = 0; i < 16; ++i) REQUIRE(out_ml[i] == 0xEEu);
        // Positive control: 16-bit Q8 at calibrated >= floor SNR succeeds with BOBCAT_V_CALIBRATED!
        REQUIRE(bobcat_mlse_decode(&ctx, &pml_ok, &rx_ml, { wsk9, wk9 }, { out_ml, 16u }, &rep) == BOBCAT_OK);
        REQUIRE(rep.verify.accepted == 1u && (rep.verify.flags & BOBCAT_V_CALIBRATED) != 0u);
        for (int i = 0; i < 8; ++i) REQUIRE(out[i] == 0xEEu);
        free(wsk9);
    }

    printf("test_viterbi_kat: ALL PASSED\n");
    return 0;
}
