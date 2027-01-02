/*
 * Bobcat (BOBCAT_2.0) — Ultra-Short (`n <= 32`), Short (`33 <= n <= 96`) & Tight-Parity OSD Verification
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            exit(1);                                                                     \
        }                                                                                \
    } while (0)

static inline uint32_t xorshift32(uint32_t &s) noexcept {
    s ^= s << 13u;
    s ^= s >> 17u;
    s ^= s << 5u;
    return s;
}

struct ExactMsgCtx {
    uint8_t  expected[256];
    uint32_t k_bits;
    uint32_t calls;
    uint32_t dup_hits;
    uint8_t  seen[64][256];
};

static bool verify_exact_dedup_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    auto *ctx = static_cast<ExactMsgCtx *>(opaque);
    CHECK(k_bits == ctx->k_bits);
    const size_t kb = bobcat_packed_bytes(k_bits);
    CHECK(kb <= sizeof(ctx->expected));
    for (uint32_t i = 0u; i < ctx->calls && i < 64u; ++i) {
        if (memcmp(ctx->seen[i], cand, kb) == 0) {
            ++ctx->dup_hits;
        }
    }
    if (ctx->calls < 64u) {
        memcpy(ctx->seen[ctx->calls], cand, kb);
    }
    ++ctx->calls;
    return memcmp(cand, ctx->expected, kb) == 0;
}

static bool verify_reject_dedup_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    auto *ctx = static_cast<ExactMsgCtx *>(opaque);
    CHECK(k_bits == ctx->k_bits);
    const size_t kb = bobcat_packed_bytes(k_bits);
    for (uint32_t i = 0u; i < ctx->calls && i < 64u; ++i) {
        if (memcmp(ctx->seen[i], cand, kb) == 0) {
            ++ctx->dup_hits;
        }
    }
    if (ctx->calls < 64u) {
        memcpy(ctx->seen[ctx->calls], cand, kb);
    }
    ++ctx->calls;
    return false;
}

alignas(64) static uint8_t g_ws[524288];

static void modulate_cw_clean(const uint8_t *cw, uint32_t n_bits, int8_t amp, int8_t *llr) noexcept {
    for (uint32_t j = 0u; j < n_bits; ++j) {
        const uint8_t b = static_cast<uint8_t>((cw[j >> 3u] >> (j & 7u)) & 1u);
        llr[j] = b ? static_cast<int8_t>(-amp) : amp;
    }
}

// 1. Exhaustive 528-shape (`1 <= k <= n <= 32`) noiseless, noisy, pinned, B=1..64, & brute-force ML check
static void test_short32_all_528_shapes_and_exact_ml() {
    uint32_t rng = 0x51032ACEu;
    int8_t llr[32];
    uint8_t msg[4], cw[4], out[4];

    // (a) All 528 shapes `1 <= k <= n <= 32`: clean soft + hard + greedy_only + NULL verifier + live verifier
    for (uint32_t n = 1u; n <= 32u; ++n) {
        for (uint32_t k = 1u; k <= n; ++k) {
            const uint32_t kmask = (k == 32u) ? 0xFFFFFFFFu : ((1u << k) - 1u);
            const uint32_t u = xorshift32(rng) & kmask;
            msg[0] = static_cast<uint8_t>(u & 0xFFu);
            msg[1] = static_cast<uint8_t>((u >> 8u) & 0xFFu);
            msg[2] = static_cast<uint8_t>((u >> 16u) & 0xFFu);
            msg[3] = static_cast<uint8_t>((u >> 24u) & 0xFFu);
            const size_t kb = bobcat_packed_bytes(k);

            CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
            modulate_cw_clean(cw, n, 28, llr);

            // Unverified ML (`verify_cb == NULL`)
            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
            opts.flags = (k < n) ? BOBCAT_FLAG_ALLOW_UNVERIFIED : 0u;
            bobcat_diag_t diag{};
            memset(out, 0xAA, sizeof(out));
            CHECK(bobcat_decode_soft(n, k, llr, &opts, g_ws, 32768u, out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, kb) == 0);
            CHECK(diag.verify_calls == 0u);

            // Greedy-only clean frame
            opts.flags |= BOBCAT_FLAG_GREEDY_ONLY;
            memset(out, 0x55, sizeof(out));
            CHECK(bobcat_decode_soft(n, k, llr, &opts, g_ws, 32768u, out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, kb) == 0);
            CHECK(diag.effort_used == BOBCAT_EFFORT_ULTRA_FAST);

            // Live verifier clean frame (`effort_used == ULTRA_FAST`, `1` verify call, `0` dups)
            ExactMsgCtx ectx{};
            memcpy(ectx.expected, msg, kb);
            ectx.k_bits = k;
            opts = bobcat_decode_opts_default();
            opts.verify_cb = &verify_exact_dedup_cb;
            opts.verify_ctx = &ectx;
            memset(out, 0x33, sizeof(out));
            CHECK(bobcat_decode_soft(n, k, llr, &opts, g_ws, 32768u, out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, kb) == 0);
            CHECK(diag.verify_calls == 1u && ectx.dup_hits == 0u);
            CHECK(diag.effort_used == BOBCAT_EFFORT_ULTRA_FAST);
        }
    }

    // (b) Exact brute-force Q4 ML & Top-64 List-rank verification across power-of-2 & non-power-of-2 `(n <= 32, k <= 16)` shapes
    const uint32_t shapes[][2] = {
        {4, 2}, {5, 3}, {8, 6}, {10, 4}, {10, 5}, {12, 6}, {16, 8}, {17, 16}, {18, 9},
        {20, 10}, {22, 11}, {24, 12}, {26, 13}, {28, 14}, {30, 15}, {31, 16}, {32, 16}
    };
    static uint32_t ref_cws[65536];
    for (size_t si = 0; si < sizeof(shapes) / sizeof(shapes[0]); ++si) {
        const uint32_t n = shapes[si][0];
        const uint32_t k = shapes[si][1];
        const uint32_t n_words = 1u << k;
        const size_t kb = bobcat_packed_bytes(k);

        for (uint32_t u = 0u; u < n_words; ++u) {
            const uint8_t m2[2] = {static_cast<uint8_t>(u & 0xFFu), static_cast<uint8_t>((u >> 8u) & 0xFFu)};
            uint8_t c4[4] = {0, 0, 0, 0};
            CHECK(bobcat_encode(n, k, m2, c4) == BOBCAT_OK);
            ref_cws[u] = static_cast<uint32_t>(c4[0]) |
                         (static_cast<uint32_t>(c4[1]) << 8u) |
                         (static_cast<uint32_t>(c4[2]) << 16u) |
                         (static_cast<uint32_t>(c4[3]) << 24u);
        }

        if (n == 4 && k == 2) {
            CHECK(ref_cws[0] == 0 && ref_cws[1] == 5 && ref_cws[2] == 14 && ref_cws[3] == 11);
        }
        if (n == 10 && k == 5) {
            CHECK(ref_cws[1] == 0xe1 && ref_cws[2] == 0x162 && ref_cws[4] == 0x264 &&
                  ref_cws[8] == 0x3a8 && ref_cws[16] == 0x3d0);
        }
        const int n_trials = (k >= 15u) ? 20 : 60;
        for (int t = 0; t < n_trials; ++t) {
            for (uint32_t j = 0u; j < n; ++j) {
                const uint32_t r = xorshift32(rng);
                if ((r & 15u) == 0u) {
                    llr[j] = 0; // erasure
                } else if ((r & 63u) == 1u) {
                    llr[j] = static_cast<int8_t>(-128); // clamp boundary
                } else {
                    llr[j] = static_cast<int8_t>(static_cast<int>(r % 255u) - 127);
                }
            }

            const bool use_pins = ((t % 3) != 0);
            const uint32_t pmask = use_pins
                                       ? ((k <= 3 || t % 3 == 1) ? (1u << (t % k)) : ((7u << (t % (k - 3u))) & (n_words - 1u)))
                                       : 0u;
            const uint32_t pbits = use_pins ? (xorshift32(rng) & pmask) : 0u;
            const uint8_t pmask_b[2] = {static_cast<uint8_t>(pmask & 0xFFu), static_cast<uint8_t>((pmask >> 8u) & 0xFFu)};
            const uint8_t pbits_b[2] = {static_cast<uint8_t>(pbits & 0xFFu), static_cast<uint8_t>((pbits >> 8u) & 0xFFu)};

            // Exercise a nontrivial tie in the split transform.
            if (n == 4 && t == 0) {
                memset(llr, 0, n);
                llr[1] = -1;
            }
            // Independent exhaustive oracle. Transform bins are visited in
            // message order. SPC breaks ties by the flip-set mask ordered
            // from weakest to strongest, then by wire index.
            uint32_t rank[32]{};
            if (n == k + 1) {
                auto mag = [&](uint32_t j) { return llr[j] == -128 ? 127 : abs(int(llr[j])); };
                for (uint32_t j = 0; j < n; ++j)
                    for (uint32_t i = 0; i < n; ++i)
                        rank[j] += mag(i) < mag(j) || (mag(i) == mag(j) && i < j);
            }
            uint64_t top64[64];
            int n_top = 0;
            for (uint32_t u = 0u; u < n_words; ++u) {
                if ((u & pmask) != pbits) continue;
                const uint32_t cw_u = ref_cws[u];
                int32_t cost = 0;
                for (uint32_t j = 0u; j < n; ++j) {
                    int v = static_cast<int>(llr[j]);
                    if (v == -128) v = -127;
                    const uint32_t rx_b = (v < 0) ? 1u : 0u;
                    if (((cw_u >> j) & 1u) != rx_b) {
                        cost += (v < 0) ? -v : v;
                    }
                }
                uint32_t tie = u;
                if (n == k + 1) {
                    tie = 0;
                    for (uint32_t j = 0; j < n; ++j)
                        tie |= (((cw_u >> j) & 1u) ^ uint32_t(llr[j] < 0)) << rank[j];
                }
                const uint64_t key = (uint64_t(cost) << 40) | (uint64_t(tie) << 16) | u;
                if (n_top == 64 && key >= top64[63]) continue;
                int pos = (n_top < 64) ? n_top++ : 63;
                while (pos > 0 && key < top64[pos - 1]) {
                    top64[pos] = top64[pos - 1];
                    --pos;
                }
                top64[pos] = key;
            }
            CHECK(n_top > 0);
            const uint32_t ml_u = static_cast<uint32_t>(top64[0] & 0xFFFFu);

            // Check B = 1 NULL-verifier exact ML match across all supported ISAs
            static constexpr bobcat_isa_t kIsas[] = {
                BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
                BOBCAT_ISA_AVX512, BOBCAT_ISA_NEON, BOBCAT_ISA_WASM_SIMD128
            };
            for (size_t ii = 0u; ii < sizeof(kIsas) / sizeof(kIsas[0]); ++ii) {
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.isa = kIsas[ii];
                opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
                if (use_pins) {
                    opts.known_mask = pmask_b;
                    opts.known_bits = pbits_b;
                }
                bobcat_diag_t diag{};
                const bobcat_status_t st = bobcat_decode_soft(n, k, llr, &opts, g_ws, 32768u, out, &diag);
                if (st == BOBCAT_ERR_UNSUPPORTED_ISA) continue;
                CHECK(st == BOBCAT_OK);
                const uint32_t got_u = static_cast<uint32_t>(out[0]) |
                                       ((kb > 1u) ? (static_cast<uint32_t>(out[1]) << 8u) : 0u);
                CHECK(got_u == ml_u);
            }

            // Check Rank-B (`B in {1, 4, 17, 64}`) exact list delivery & 0 duplicates
            const int target_rank = (t % 4 == 0) ? 0 : ((t % 4 == 1) ? 3 : ((t % 4 == 2) ? 16 : 63));
            if (target_rank < n_top) {
                const uint32_t want_u = static_cast<uint32_t>(top64[target_rank] & 0xFFFFu);
                ExactMsgCtx ectx{};
                ectx.expected[0] = static_cast<uint8_t>(want_u & 0xFFu);
                ectx.expected[1] = static_cast<uint8_t>((want_u >> 8u) & 0xFFu);
                ectx.k_bits = k;

                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.max_verify_calls = static_cast<uint32_t>(target_rank + 1);
                opts.verify_cb = &verify_exact_dedup_cb;
                opts.verify_ctx = &ectx;
                if (use_pins) {
                    opts.known_mask = pmask_b;
                    opts.known_bits = pbits_b;
                }
                bobcat_diag_t diag{};
                CHECK(bobcat_decode_soft(n, k, llr, &opts, g_ws, 32768u, out, &diag) == BOBCAT_OK);
                const uint32_t got_u = static_cast<uint32_t>(out[0]) |
                                       ((kb > 1u) ? (static_cast<uint32_t>(out[1]) << 8u) : 0u);
                CHECK(got_u == want_u);
                CHECK(ectx.dup_hits == 0u);
                CHECK(diag.verify_calls == static_cast<uint32_t>(target_rank + 1));
            }
        }
    }

    // (c) Pure-noise `H0` full-rejection (`B = 1..64`): `0` false accepts, `0` output clobbers, `0` duplicate checks
    static constexpr uint32_t kBCaps[5] = {1u, 4u, 8u, 24u, 64u};
    for (size_t bi = 0u; bi < 5u; ++bi) {
        const uint32_t b_cap = kBCaps[bi];
        for (int f = 0; f < 50; ++f) {
            for (uint32_t j = 0u; j < 32u; ++j) {
                llr[j] = static_cast<int8_t>(static_cast<int>(xorshift32(rng) % 255u) - 127);
            }
            ExactMsgCtx rctx{};
            rctx.k_bits = 16u;
            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
            opts.max_verify_calls = b_cap;
            opts.verify_cb = &verify_reject_dedup_cb;
            opts.verify_ctx = &rctx;
            memset(out, 0xEE, sizeof(out));
            bobcat_diag_t diag{};
            const bobcat_status_t st = bobcat_decode_soft(32u, 16u, llr, &opts, g_ws, 32768u, out, &diag);
            CHECK(st == BOBCAT_ERR_BUDGET_EXHAUSTED);
            CHECK(diag.verify_calls == b_cap && rctx.calls == b_cap && rctx.dup_hits == 0u);
            CHECK(out[0] == 0xEEu && out[1] == 0xEEu);
        }
    }

    // (d) High-rate `32/21` and `32/26` OSD-1/2/3 across all 4 efforts + pins
    static constexpr uint32_t kHighKs[2] = {21u, 26u};
    for (size_t ki = 0u; ki < 2u; ++ki) {
        const uint32_t k = kHighKs[ki];
        const uint32_t kmask = (1u << k) - 1u;
        const size_t kb = bobcat_packed_bytes(k);
        for (int f = 0; f < 40; ++f) {
            const uint32_t u = xorshift32(rng) & kmask;
            msg[0] = static_cast<uint8_t>(u & 0xFFu);
            msg[1] = static_cast<uint8_t>((u >> 8u) & 0xFFu);
            msg[2] = static_cast<uint8_t>((u >> 16u) & 0xFFu);
            msg[3] = static_cast<uint8_t>((u >> 24u) & 0xFFu);
            CHECK(bobcat_encode(32u, k, msg, cw) == BOBCAT_OK);
            modulate_cw_clean(cw, 32u, 24, llr);
            // Flip 1 or 2 weakest positions
            const uint32_t e0 = xorshift32(rng) & 31u;
            llr[e0] = static_cast<int8_t>(-llr[e0] / 4);
            if (k == 21u) {
                const uint32_t e1 = (e0 + 7u) & 31u;
                llr[e1] = static_cast<int8_t>(-llr[e1] / 4);
            }
            ExactMsgCtx ectx{};
            memcpy(ectx.expected, msg, kb);
            ectx.k_bits = k;
            const bobcat_effort_t effs[4] = {
                BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_EFFORT_FAST,
                BOBCAT_EFFORT_BALANCED, BOBCAT_EFFORT_DEEP
            };
            for (int ei = 0; ei < 4; ++ei) {
                ectx.calls = 0u;
                ectx.dup_hits = 0u;
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.effort = effs[ei];
                opts.verify_cb = &verify_exact_dedup_cb;
                opts.verify_ctx = &ectx;
                bobcat_diag_t diag{};
                CHECK(bobcat_decode_soft(32u, k, llr, &opts, g_ws, 32768u, out, &diag) == BOBCAT_OK);
                CHECK(memcmp(out, msg, kb) == 0);
                CHECK(ectx.dup_hits == 0u);
            }
        }
    }

    printf("[short32] 528-shape wire/clean, brute-force exact ML/List-64, pins, H0 0-FA, 32/21 & 32/26: PASS\n");
}

// 2. Short eBCH-BMA (`33 <= n <= 96`): pw=1 & pw=2 shapes, 32 KiB L1 canary, pins (incl. Gray & all-pinned),
// B=1..64 pure-noise H0 0-FA/0-dup, NULL verifier, and 6-ISA bit-exact parity across all efforts
static void test_short_ebch_33_to_96() {
    uint32_t rng = 0x9648EBCEu;
    int8_t llr[96];
    uint8_t msg[16], cw[16], out[16], out_ref[16];

    static constexpr uint32_t kShapes[][2] = {
        {33u, 16u}, {48u, 24u}, {64u, 32u}, {64u, 48u}, {80u, 12u},
        {80u, 40u}, {96u, 20u}, {96u, 48u}, {96u, 64u}, {96u, 72u}, {96u, 84u}
    };
    static constexpr size_t kNumShapes = sizeof(kShapes) / sizeof(kShapes[0]);
    static constexpr bobcat_isa_t kIsas[] = {
        BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX512, BOBCAT_ISA_NEON, BOBCAT_ISA_WASM_SIMD128
    };
    static constexpr bobcat_effort_t kEfforts[4] = {
        BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_EFFORT_FAST,
        BOBCAT_EFFORT_BALANCED, BOBCAT_EFFORT_DEEP
    };

    // Guarded 32 KiB L1 scratch arena with 64-byte head/tail canaries
    alignas(64) uint8_t guarded_l1[64 + 32768 + 64];
    memset(guarded_l1, 0xAC, sizeof(guarded_l1));
    uint8_t *ws32k = guarded_l1 + 64;

    // (a) Clean soft, greedy_only, NULL verifier, live verifier, & strict <= 32 KiB scratch across pw=1 & pw=2
    for (size_t si = 0u; si < kNumShapes; ++si) {
        const uint32_t n = kShapes[si][0];
        const uint32_t k = kShapes[si][1];
        const size_t kb = bobcat_packed_bytes(k);
        const size_t sb_l1 = bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_LOW_RAM_32K);
        CHECK(sb_l1 > 0u && sb_l1 <= 32768u);

        memset(msg, 0, sizeof(msg));
        for (uint32_t b = 0u; b < k; ++b) {
            if (xorshift32(rng) & 1u) msg[b >> 3u] |= static_cast<uint8_t>(1u << (b & 7u));
        }
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        modulate_cw_clean(cw, n, 26, llr);

        // NULL verifier (`ALLOW_UNVERIFIED`)
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K | BOBCAT_FLAG_ALLOW_UNVERIFIED;
        bobcat_diag_t diag{};
        memset(out, 0xAA, sizeof(out));
        CHECK(bobcat_decode_soft(n, k, llr, &opts, ws32k, sb_l1, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, kb) == 0);

        // Greedy-only
        opts.flags |= BOBCAT_FLAG_GREEDY_ONLY;
        memset(out, 0x55, sizeof(out));
        CHECK(bobcat_decode_soft(n, k, llr, &opts, ws32k, sb_l1, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, kb) == 0);
        CHECK(diag.effort_used == BOBCAT_EFFORT_ULTRA_FAST);

        // Live verifier (`1` check, `ULTRA_FAST`)
        ExactMsgCtx ectx{};
        memcpy(ectx.expected, msg, kb);
        ectx.k_bits = k;
        opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = &verify_exact_dedup_cb;
        opts.verify_ctx = &ectx;
        memset(out, 0x33, sizeof(out));
        CHECK(bobcat_decode_soft(n, k, llr, &opts, ws32k, sb_l1, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, kb) == 0);
        CHECK(diag.verify_calls == 1u && ectx.dup_hits == 0u);
        CHECK(diag.effort_used == BOBCAT_EFFORT_ULTRA_FAST);

        for (int c = 0; c < 64; ++c) {
            CHECK(guarded_l1[c] == 0xACu);
            CHECK(guarded_l1[64 + 32768 + c] == 0xACu);
        }
    }

    // (b) Multi-ISA bit-exact parity on noisy/erasure/-128 frames across 96/48, 64/48, 80/40, 96/20 (`pw=2`)
    static constexpr uint32_t kParityShapes[4][2] = {{96u, 48u}, {64u, 48u}, {80u, 40u}, {96u, 20u}};
    for (size_t si = 0u; si < 4u; ++si) {
        const uint32_t n = kParityShapes[si][0];
        const uint32_t k = kParityShapes[si][1];
        const size_t kb = bobcat_packed_bytes(k);

        for (int t = 0; t < 16; ++t) {
            memset(msg, 0, sizeof(msg));
            for (uint32_t b = 0u; b < k; ++b) {
                if (xorshift32(rng) & 1u) msg[b >> 3u] |= static_cast<uint8_t>(1u << (b & 7u));
            }
            CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
            for (uint32_t j = 0u; j < n; ++j) {
                const uint8_t bit = static_cast<uint8_t>((cw[j >> 3u] >> (j & 7u)) & 1u);
                const int clean_v = bit ? -24 : 24;
                const uint32_t r = xorshift32(rng);
                if ((r & 15u) == 0u) {
                    llr[j] = 0; // erasure
                } else if ((r & 63u) == 1u) {
                    llr[j] = static_cast<int8_t>(-128); // clamp boundary
                } else {
                    const int noise = static_cast<int>(r % 57u) - 28;
                    int v = clean_v + noise;
                    if (v > 127) v = 127;
                    if (v < -127) v = -127;
                    llr[j] = static_cast<int8_t>(v);
                }
            }

            const bobcat_effort_t eff = kEfforts[t & 3];
            const bool live_mode = ((t & 1) == 0);

            bobcat_status_t st_ref = BOBCAT_OK;
            bobcat_diag_t diag_ref{};
            bool have_ref = false;

            for (size_t ii = 0u; ii < sizeof(kIsas) / sizeof(kIsas[0]); ++ii) {
                ExactMsgCtx ectx{};
                memcpy(ectx.expected, msg, kb);
                ectx.k_bits = k;

                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.isa = kIsas[ii];
                opts.effort = eff;
                opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
                if (live_mode) {
                    opts.verify_cb = &verify_exact_dedup_cb;
                    opts.verify_ctx = &ectx;
                } else {
                    opts.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
                }

                uint8_t cur_out[16];
                memset(cur_out, 0x7E, sizeof(cur_out));
                bobcat_diag_t diag{};
                const bobcat_status_t st = bobcat_decode_soft(n, k, llr, &opts, ws32k, 32768u, cur_out, &diag);
                if (st == BOBCAT_ERR_UNSUPPORTED_ISA) continue;
                CHECK(ectx.dup_hits == 0u);

                if (!have_ref) {
                    st_ref = st;
                    diag_ref = diag;
                    memcpy(out_ref, cur_out, sizeof(out_ref));
                    have_ref = true;
                } else {
                    CHECK(st == st_ref);
                    CHECK(diag.verify_calls == diag_ref.verify_calls);
                    CHECK(diag.effort_used == diag_ref.effort_used);
                    CHECK(memcmp(cur_out, out_ref, sizeof(out_ref)) == 0);
                }
            }
            CHECK(have_ref);
        }
    }

    // (c) `known_mask` / `known_bits` pins on `96/48`: 20 pins, 38 pins (`k_act = 10 <= 13` Gray ML), & 48 pins (`k_act = 0`)
    static constexpr uint32_t kPinCounts[3] = {20u, 38u, 48u};
    for (size_t pi = 0u; pi < 3u; ++pi) {
        const uint32_t n_pins = kPinCounts[pi];
        for (int t = 0; t < 15; ++t) {
            memset(msg, 0, sizeof(msg));
            for (uint32_t b = 0u; b < 48u; ++b) {
                if (xorshift32(rng) & 1u) msg[b >> 3u] |= static_cast<uint8_t>(1u << (b & 7u));
            }
            CHECK(bobcat_encode(96u, 48u, msg, cw) == BOBCAT_OK);
            modulate_cw_clean(cw, 96u, 18, llr);

            // Corrupt 14 positions (including some pinned message coordinates!)
            for (int e = 0; e < 14; ++e) {
                const uint32_t pos = (static_cast<uint32_t>(t * 13 + e * 7)) % 96u;
                llr[pos] = (e & 1) ? 0 : static_cast<int8_t>(-llr[pos]);
            }

            uint8_t pmask[6] = {0, 0, 0, 0, 0, 0};
            uint8_t pbits[6] = {0, 0, 0, 0, 0, 0};
            for (uint32_t p = 0u; p < n_pins; ++p) {
                const uint32_t bit_idx = (p * 5u + static_cast<uint32_t>(t)) % 48u;
                pmask[bit_idx >> 3u] |= static_cast<uint8_t>(1u << (bit_idx & 7u));
            }
            if (n_pins == 48u) {
                memset(pmask, 0xFF, 6);
            }
            for (int b = 0; b < 6; ++b) {
                pbits[b] = static_cast<uint8_t>(msg[b] & pmask[b]);
            }

            ExactMsgCtx ectx{};
            memcpy(ectx.expected, msg, 6u);
            ectx.k_bits = 48u;
            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
            opts.effort = BOBCAT_EFFORT_DEEP;
            opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
            opts.known_mask = pmask;
            opts.known_bits = pbits;
            opts.verify_cb = &verify_exact_dedup_cb;
            opts.verify_ctx = &ectx;
            memset(out, 0, sizeof(out));
            bobcat_diag_t diag{};
            CHECK(bobcat_decode_soft(96u, 48u, llr, &opts, ws32k, 32768u, out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, 6u) == 0);
            CHECK(ectx.dup_hits == 0u);
        }
    }

    // (d) Pure-noise `H0` (`B in {1, 4, 16, 64}`) on `96/48` and `64/48`: `0` FA, `0` clobber, `0` duplicates
    static constexpr uint32_t kBCaps[4] = {1u, 4u, 16u, 64u};
    for (size_t bi = 0u; bi < 4u; ++bi) {
        const uint32_t b_cap = kBCaps[bi];
        for (int f = 0; f < 25; ++f) {
            for (uint32_t j = 0u; j < 96u; ++j) {
                llr[j] = static_cast<int8_t>(static_cast<int>(xorshift32(rng) % 255u) - 127);
            }
            ExactMsgCtx rctx{};
            rctx.k_bits = 48u;
            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
            opts.effort = BOBCAT_EFFORT_DEEP;
            opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
            opts.max_verify_calls = b_cap;
            opts.verify_cb = &verify_reject_dedup_cb;
            opts.verify_ctx = &rctx;
            memset(out, 0xEE, sizeof(out));
            bobcat_diag_t diag{};
            const bobcat_status_t st = bobcat_decode_soft(96u, 48u, llr, &opts, ws32k, 32768u, out, &diag);
            CHECK(st == BOBCAT_ERR_BUDGET_EXHAUSTED);
            CHECK(diag.verify_calls == b_cap && rctx.calls == b_cap && rctx.dup_hits == 0u);
            for (int b = 0; b < 6; ++b) CHECK(out[b] == 0xEEu);
        }
    }

    for (int c = 0; c < 64; ++c) {
        CHECK(guarded_l1[c] == 0xACu);
        CHECK(guarded_l1[64 + 32768 + c] == 0xACu);
    }

    printf("[ebch_33_96] pw=1/2 clean, <=32KiB canary, 6-ISA bit-exact parity, pins/Gray, H0 0-FA: PASS\n");
}

// 3. High rates, memory canaries, parity, pinning and rejection.
static void test_frozen_tight_parity_osd() {
    uint32_t rng = 0x05D1024Fu;
    int8_t llr[2048];
    uint8_t msg[256], cw[256], out[256], out_ref[256];

    static constexpr uint32_t kShapes[][2] = {
        {100u, 84u},   {128u, 112u},  {256u, 240u},  {256u, 224u}, // 256/224 stays on trellis (p=32)
        {512u, 496u},  {896u, 880u},  {928u, 897u},  {960u, 926u},
        {1024u, 990u}, {1024u, 992u}, {1024u, 1008u}, {2048u, 2016u} // QC-LDPC
    };
    static constexpr size_t kNumShapes = sizeof(kShapes) / sizeof(kShapes[0]);
    static constexpr bobcat_isa_t kIsas[] = {
        BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX512, BOBCAT_ISA_NEON, BOBCAT_ISA_WASM_SIMD128
    };
    static constexpr bobcat_effort_t kEfforts[4] = {
        BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_EFFORT_FAST,
        BOBCAT_EFFORT_BALANCED, BOBCAT_EFFORT_DEEP
    };

    alignas(64) uint8_t guarded_8k[64 + 8192 + 64];
    alignas(64) uint8_t guarded_32k[64 + 32768 + 64];
    alignas(64) uint8_t guarded_64k[64 + 65536 + 64];
    memset(guarded_8k, 0xAC, sizeof(guarded_8k));
    memset(guarded_32k, 0xAC, sizeof(guarded_32k));
    memset(guarded_64k, 0xAC, sizeof(guarded_64k));
    uint8_t *ws8k  = guarded_8k + 64;
    uint8_t *ws32k = guarded_32k + 64;
    uint8_t *ws64k = guarded_64k + 64;

    // (a) Clean soft/hard, GREEDY_ONLY (8K/32K), LOW_RAM_32K (32K/64K), NULL verifier, & live verifier
    for (size_t si = 0u; si < kNumShapes; ++si) {
        const uint32_t n = kShapes[si][0];
        const uint32_t k = kShapes[si][1];
        const size_t kb = bobcat_packed_bytes(k);
        const size_t nb = bobcat_packed_bytes(n);

        memset(msg, 0, sizeof(msg));
        for (uint32_t b = 0u; b < k; ++b) {
            if (xorshift32(rng) & 1u) msg[b >> 3u] |= static_cast<uint8_t>(1u << (b & 7u));
        }
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        modulate_cw_clean(cw, n, 44, llr);

        // GREEDY_ONLY in exact bobcat_scratch_bytes(..., BOBCAT_FLAG_GREEDY_ONLY)
        const size_t sb_g = bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_FLAG_GREEDY_ONLY);
        CHECK(sb_g <= ((n <= 1024u) ? 8192u : 32768u));
        uint8_t *wsg = (n <= 1024u) ? ws8k : ws32k;

        ExactMsgCtx ectx{};
        memcpy(ectx.expected, msg, kb);
        ectx.k_bits = k;
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_GREEDY_ONLY;
        opts.verify_cb = &verify_exact_dedup_cb;
        opts.verify_ctx = &ectx;
        bobcat_diag_t diag{};
        memset(out, 0x55, kb);
        CHECK(bobcat_decode_soft(n, k, llr, &opts, wsg, sb_g, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, kb) == 0);
        CHECK(diag.effort_used == BOBCAT_EFFORT_ULTRA_FAST);

        // Hard decode + re-encode frozen wire round-trip
        ectx.calls = 0u; ectx.dup_hits = 0u;
        opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = &verify_exact_dedup_cb;
        opts.verify_ctx = &ectx;
        const size_t sb_l1 = bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_LOW_RAM_32K);
        CHECK(sb_l1 <= ((n <= 1024u) ? 32768u : 65536u));
        uint8_t *wsl1 = (n <= 1024u) ? ws32k : ws64k;
        memset(out, 0xAA, kb);
        CHECK(bobcat_decode_hard(n, k, cw, &opts, wsl1, sb_l1, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, kb) == 0);
        uint8_t cw_rt[256];
        CHECK(bobcat_encode(n, k, out, cw_rt) == BOBCAT_OK);
        CHECK(memcmp(cw_rt, cw, nb) == 0);

        // NULL verifier (`ALLOW_UNVERIFIED`)
        opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K | BOBCAT_FLAG_ALLOW_UNVERIFIED;
        memset(out, 0x33, kb);
        CHECK(bobcat_decode_soft(n, k, llr, &opts, wsl1, sb_l1, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, kb) == 0);
    }

    // (b) 6-ISA bit-exact parity on noisy/erasure/-128 frames across 128/112, 256/240, 1024/992, 1024/1008
    static constexpr uint32_t kParityShapes[4][2] = {
        {128u, 112u}, {256u, 240u}, {1024u, 992u}, {1024u, 1008u}
    };
    for (size_t si = 0u; si < 4u; ++si) {
        const uint32_t n = kParityShapes[si][0];
        const uint32_t k = kParityShapes[si][1];
        const size_t kb = bobcat_packed_bytes(k);

        for (int t = 0; t < 10; ++t) {
            memset(msg, 0, sizeof(msg));
            for (uint32_t b = 0u; b < k; ++b) {
                if (xorshift32(rng) & 1u) msg[b >> 3u] |= static_cast<uint8_t>(1u << (b & 7u));
            }
            CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
            modulate_cw_clean(cw, n, 24, llr);

            // Inject 2..4 weak sign flips + erasures + -128 clamp
            const int n_err = (n - k >= 32u) ? 4 : 2;
            for (int e = 0; e < n_err; ++e) {
                const uint32_t pos = (xorshift32(rng)) % n;
                llr[pos] = static_cast<int8_t>((llr[pos] < 0) ? 3 : -3);
            }
            llr[(t * 17u) % n] = 0;
            llr[(t * 31u + 5u) % n] = static_cast<int8_t>((llr[(t * 31u + 5u) % n] < 0) ? -128 : 127);

            const bool use_l1 = (t >= 8);
            const bobcat_effort_t eff = use_l1 ? BOBCAT_EFFORT_DEEP : kEfforts[t & 3];
            const bool live_mode = ((t % 3) != 2);

            bobcat_status_t st_ref = BOBCAT_OK;
            bobcat_diag_t diag_ref{};
            bool have_ref = false;

            for (size_t ii = 0u; ii < sizeof(kIsas) / sizeof(kIsas[0]); ++ii) {
                ExactMsgCtx ectx{};
                memcpy(ectx.expected, msg, kb);
                ectx.k_bits = k;

                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.isa = kIsas[ii];
                opts.effort = eff;
                if (use_l1) opts.flags |= BOBCAT_FLAG_LOW_RAM_32K;
                if (live_mode) {
                    opts.verify_cb = &verify_exact_dedup_cb;
                    opts.verify_ctx = &ectx;
                } else {
                    opts.flags |= BOBCAT_FLAG_ALLOW_UNVERIFIED;
                }

                uint8_t cur_out[128];
                memset(cur_out, 0x7E, sizeof(cur_out));
                bobcat_diag_t diag{};
                uint8_t *ws_ptr = use_l1 ? ws32k : g_ws;
                const size_t ws_cap = use_l1 ? 32768u : sizeof(g_ws);
                const bobcat_status_t st = bobcat_decode_soft(n, k, llr, &opts, ws_ptr, ws_cap, cur_out, &diag);
                if (st == BOBCAT_ERR_UNSUPPORTED_ISA) continue;
                CHECK(ectx.dup_hits == 0u);

                if (!have_ref) {
                    st_ref = st;
                    diag_ref = diag;
                    memcpy(out_ref, cur_out, kb);
                    have_ref = true;
                } else {
                    CHECK(st == st_ref);
                    CHECK(diag.verify_calls == diag_ref.verify_calls);
                    CHECK(diag.effort_used == diag_ref.effort_used);
                    CHECK(memcmp(cur_out, out_ref, kb) == 0);
                }
            }
            CHECK(have_ref && st_ref == BOBCAT_OK);
            CHECK(memcmp(out_ref, msg, kb) == 0);
        }
    }

    // (c) `known_mask` pins: `p + p_known <= 64` (native OSD folding) AND `p + p_known > 64` (trellis fallback)
    static constexpr uint32_t kPinCases[4][3] = {
        {128u, 112u, 24u},  // p=16 + 24 = 40 <= 64 (OSD)
        {128u, 112u, 56u},  // p=16 + 56 = 72 >  64 (TBCC)
        {1024u, 992u, 20u}, // p=32 + 20 = 52 <= 64 (OSD)
        {1024u, 992u, 40u}  // p=32 + 40 = 72 >  64 (QC-LDPC)
    };
    for (size_t ci = 0u; ci < 4u; ++ci) {
        const uint32_t n = kPinCases[ci][0];
        const uint32_t k = kPinCases[ci][1];
        const uint32_t n_pins = kPinCases[ci][2];
        const size_t kb = bobcat_packed_bytes(k);

        for (int t = 0; t < 6; ++t) {
            memset(msg, 0, sizeof(msg));
            for (uint32_t b = 0u; b < k; ++b) {
                if (xorshift32(rng) & 1u) msg[b >> 3u] |= static_cast<uint8_t>(1u << (b & 7u));
            }
            CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
            modulate_cw_clean(cw, n, 24, llr);
            for (int e = 0; e < 3; ++e) {
                const uint32_t pos = (static_cast<uint32_t>(t * 37 + e * 53)) % n;
                llr[pos] = static_cast<int8_t>((llr[pos] < 0) ? 2 : -2);
            }

            uint8_t pmask[128], pbits[128];
            memset(pmask, 0, sizeof(pmask));
            memset(pbits, 0, sizeof(pbits));
            for (uint32_t p = 0u; p < n_pins; ++p) {
                const uint32_t bit_idx = (p * 11u + static_cast<uint32_t>(t)) % k;
                pmask[bit_idx >> 3u] |= static_cast<uint8_t>(1u << (bit_idx & 7u));
            }
            for (size_t b = 0u; b < kb; ++b) {
                pbits[b] = static_cast<uint8_t>(msg[b] & pmask[b]);
            }

            ExactMsgCtx ectx{};
            memcpy(ectx.expected, msg, kb);
            ectx.k_bits = k;
            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
            opts.effort = BOBCAT_EFFORT_DEEP;
            opts.known_mask = pmask;
            opts.known_bits = pbits;
            opts.verify_cb = &verify_exact_dedup_cb;
            opts.verify_ctx = &ectx;
            bobcat_diag_t diag{};
            memset(out, 0, kb);
            CHECK(bobcat_decode_soft(n, k, llr, &opts, g_ws, sizeof(g_ws), out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, kb) == 0);
            CHECK(ectx.dup_hits == 0u);
        }
    }

    for (int t = 0; t < 8; ++t) {
        const uint32_t n = 2048u, k = 2016u;
        const size_t kb = bobcat_packed_bytes(k);
        memset(msg, 0, sizeof(msg));
        for (uint32_t b = 0u; b < k; ++b) {
            if (xorshift32(rng) & 1u) msg[b >> 3u] |= static_cast<uint8_t>(1u << (b & 7u));
        }
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        modulate_cw_clean(cw, n, 24, llr);
        // Flip 2 weak bits in each subblock
        for (int e = 0; e < 4; ++e) {
            const uint32_t pos = (static_cast<uint32_t>(t * 131 + e * 509)) % n;
            llr[pos] = static_cast<int8_t>((llr[pos] < 0) ? 3 : -3);
        }
        ExactMsgCtx ectx{};
        memcpy(ectx.expected, msg, kb);
        ectx.k_bits = k;
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.effort = BOBCAT_EFFORT_DEEP;
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = &verify_exact_dedup_cb;
        opts.verify_ctx = &ectx;
        bobcat_diag_t diag{};
        memset(out, 0, kb);
        CHECK(bobcat_decode_soft(n, k, llr, &opts, ws64k, 65536u, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, kb) == 0);
        CHECK(ectx.dup_hits == 0u);
    }

    // (e) Pure-noise `H0` (`B in {1, 4, 16, 64}`) on `128/112` and `1024/1008`: `0` FA, `0` clobber, `0` dups
    static constexpr uint32_t kH0Shapes[2][2] = {{128u, 112u}, {1024u, 1008u}};
    static constexpr uint32_t kBCaps[4] = {1u, 4u, 16u, 64u};
    for (size_t si = 0u; si < 2u; ++si) {
        const uint32_t n = kH0Shapes[si][0];
        const uint32_t k = kH0Shapes[si][1];
        const size_t kb = bobcat_packed_bytes(k);
        for (size_t bi = 0u; bi < 4u; ++bi) {
            const uint32_t b_cap = kBCaps[bi];
            for (int f = 0; f < 10; ++f) {
                for (uint32_t j = 0u; j < n; ++j) {
                    llr[j] = static_cast<int8_t>(static_cast<int>(xorshift32(rng) % 255u) - 127);
                }
                ExactMsgCtx rctx{};
                rctx.k_bits = k;
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.effort = BOBCAT_EFFORT_DEEP;
                opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
                opts.max_verify_calls = b_cap;
                opts.verify_cb = &verify_reject_dedup_cb;
                opts.verify_ctx = &rctx;
                memset(out, 0xEE, kb);
                bobcat_diag_t diag{};
                const bobcat_status_t st = bobcat_decode_soft(n, k, llr, &opts, ws32k, 32768u, out, &diag);
                CHECK(st == BOBCAT_ERR_BUDGET_EXHAUSTED);
                CHECK(diag.verify_calls == b_cap && rctx.calls == b_cap && rctx.dup_hits == 0u);
                for (size_t b = 0u; b < kb; ++b) CHECK(out[b] == 0xEEu);
            }
        }
    }

    for (int c = 0; c < 64; ++c) {
        CHECK(guarded_8k[c] == 0xACu && guarded_8k[64 + 8192 + c] == 0xACu);
        CHECK(guarded_32k[c] == 0xACu && guarded_32k[64 + 32768 + c] == 0xACu);
        CHECK(guarded_64k[c] == 0xACu && guarded_64k[64 + 65536 + c] == 0xACu);
    }

    printf("[frozen_osd] High-rate wire and 8K/32K canaries, 6-ISA bit-exact parity, pins/fallback, H0 0-FA: PASS\n");
}

struct LargeDedupCtx {
    uint8_t  expected[1024];
    uint32_t k_bits;
    uint32_t calls;
    uint32_t dup_hits;
    uint8_t  seen[128][1024];
};

static LargeDedupCtx g_ldup;

static bool verify_large_reject_dedup_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    auto *ctx = static_cast<LargeDedupCtx *>(opaque);
    CHECK(k_bits == ctx->k_bits);
    const size_t kb = bobcat_packed_bytes(k_bits);
    CHECK(kb <= sizeof(ctx->expected));
    for (uint32_t i = 0u; i < ctx->calls && i < 128u; ++i) {
        if (memcmp(ctx->seen[i], cand, kb) == 0) {
            ++ctx->dup_hits;
        }
    }
    if (ctx->calls < 128u) {
        memcpy(ctx->seen[ctx->calls], cand, kb);
    }
    ++ctx->calls;
    return false;
}

static bool verify_large_exact_dedup_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    auto *ctx = static_cast<LargeDedupCtx *>(opaque);
    CHECK(k_bits == ctx->k_bits);
    const size_t kb = bobcat_packed_bytes(k_bits);
    CHECK(kb <= sizeof(ctx->expected));
    for (uint32_t i = 0u; i < ctx->calls && i < 128u; ++i) {
        if (memcmp(ctx->seen[i], cand, kb) == 0) {
            ++ctx->dup_hits;
        }
    }
    if (ctx->calls < 128u) {
        memcpy(ctx->seen[ctx->calls], cand, kb);
    }
    ++ctx->calls;
    return memcmp(cand, ctx->expected, kb) == 0;
}

// 4. Clean-codeword always-reject callback deduplication across budgets B in {2, 4, 8, 9, 16, 64} and all 6 ISAs
static void test_clean_reject_zero_duplicates() {
    static constexpr uint32_t kShapes[][2] = {
        {16u, 8u},     {32u, 16u},    {64u, 32u},    {96u, 48u},
        {128u, 48u},   {128u, 112u},  {512u, 256u},  {916u, 896u},
        {931u, 897u},  {1024u, 512u}, {1024u, 1008u},
        {2048u, 1024u}, {2048u, 2016u}, {4096u, 2048u}
    };
    static constexpr uint32_t kBudgets[] = {2u, 4u, 8u, 9u, 16u, 64u};
    static constexpr bobcat_isa_t kIsas[] = {
        BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX512, BOBCAT_ISA_NEON, BOBCAT_ISA_WASM_SIMD128
    };

    static int8_t  llr[4096];
    static uint8_t msg[512], cw[512], out[512];

    for (size_t si = 0u; si < sizeof(kShapes) / sizeof(kShapes[0]); ++si) {
        const uint32_t n = kShapes[si][0];
        const uint32_t k = kShapes[si][1];
        const size_t kb = bobcat_packed_bytes(k);
        memset(msg, 0xb1, kb);
        if ((k & 7u) != 0u) {
            msg[kb - 1u] &= static_cast<uint8_t>((1u << (k & 7u)) - 1u);
        }
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        modulate_cw_clean(cw, n, 72, llr);

        for (size_t bi = 0u; bi < sizeof(kBudgets) / sizeof(kBudgets[0]); ++bi) {
            const uint32_t b_cap = kBudgets[bi];
            for (size_t ii = 0u; ii < sizeof(kIsas) / sizeof(kIsas[0]); ++ii) {
                memset(&g_ldup, 0, sizeof(g_ldup));
                g_ldup.k_bits = k;

                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.isa = kIsas[ii];
                opts.effort = BOBCAT_EFFORT_DEEP;
                opts.max_verify_calls = b_cap;
                opts.verify_cb = &verify_large_reject_dedup_cb;
                opts.verify_ctx = &g_ldup;

                memset(out, 0x5a, kb + 16u);
                bobcat_diag_t diag{};
                const bobcat_status_t st = bobcat_decode_soft(n, k, llr, &opts, g_ws, sizeof(g_ws), out, &diag);
                if (st == BOBCAT_ERR_UNSUPPORTED_ISA) continue;
                CHECK(st == BOBCAT_ERR_REJECTED_UNVERIFIED || st == BOBCAT_ERR_BUDGET_EXHAUSTED);
                CHECK(g_ldup.dup_hits == 0u);
                CHECK(g_ldup.calls == diag.verify_calls);
                CHECK(g_ldup.calls >= 1u && g_ldup.calls <= b_cap);
                for (size_t b = 0u; b < kb + 16u; ++b) {
                    CHECK(out[b] == 0x5au);
                }
            }
        }
    }
    printf("[clean_reject_dedup] 14 shapes x 6 budgets x 6 ISAs (0 duplicate callbacks, 0x5a sentinel preserved): PASS\n");
}

// 5. Exact 128/48 effort-monotonicity witness & multi-effort monotone delivery checks
static void test_effort_monotonicity_witnesses() {
    static constexpr uint8_t kExpected128_48[6] = {0x01u, 0x16u, 0xfbu, 0xe8u, 0xe1u, 0x32u};
    uint8_t code128[16];
    CHECK(bobcat_encode(128,48,kExpected128_48,code128)==BOBCAT_OK);
    int8_t llr[128];
    uint32_t seed=0x103ed95u;
    for(int j=0;j<128;j++){
        int gain=(code128[j/8]>>(j%8)&1)?-16:16;
        llr[j]=int8_t(gain+int(xorshift32(seed)%43)-21);
    }

    static constexpr bobcat_isa_t kIsas[] = {
        BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX512, BOBCAT_ISA_NEON, BOBCAT_ISA_WASM_SIMD128
    };
    static constexpr bobcat_effort_t kEfforts[4] = {
        BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_EFFORT_FAST,
        BOBCAT_EFFORT_BALANCED, BOBCAT_EFFORT_DEEP
    };

    for (size_t ii = 0u; ii < sizeof(kIsas) / sizeof(kIsas[0]); ++ii) {
        bool prev_ok = false;
        bool supported = true;
        for (int ei = 0; ei < 4; ++ei) {
            memset(g_ws, 0, sizeof(g_ws));
            memset(&g_ldup, 0, sizeof(g_ldup));
            memcpy(g_ldup.expected, kExpected128_48, 6u);
            g_ldup.k_bits = 48u;

            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
            opts.isa = kIsas[ii];
            opts.effort = kEfforts[ei];
            opts.max_verify_calls = 64u;
            opts.verify_cb = &verify_large_exact_dedup_cb;
            opts.verify_ctx = &g_ldup;

            uint8_t out[8];
            memset(out, 0x5a, sizeof(out));
            bobcat_diag_t diag{};
            const bobcat_status_t st = bobcat_decode_soft(128u, 48u, llr, &opts, g_ws, sizeof(g_ws), out, &diag);
            if (st == BOBCAT_ERR_UNSUPPORTED_ISA) {
                supported = false;
                break;
            }
            CHECK(g_ldup.dup_hits == 0u);
            const bool cur_ok = (st == BOBCAT_OK);
            if (cur_ok) {
                CHECK(memcmp(out, kExpected128_48, 6u) == 0);
            }
            // Monotonicity: once a lower effort delivers BOBCAT_OK, every higher effort must also deliver BOBCAT_OK
            CHECK(!prev_ok || cur_ok);
            if (ei >= 1) {
                CHECK(cur_ok); // FAST, BALANCED, and DEEP must all recover the 128/48 witness!
            }
            prev_ok = cur_ok;
        }
        (void)supported;
    }

    // Exact 31/16 global-ML & top-64 rank-cost oracle across all 4 efforts and all supported ISAs
    {
        static constexpr int8_t kRx31_16[31] = {
            32,-34,34,33,33,33,34,33,-32,-34,32,-34,-33,-33,-32,-34,
            34,-34,-33,-32,-34,33,-33,33,32,32,34,-34,-34,-32,32
        };
        static uint32_t cost31[65536];
        uint64_t top64[64];
        int n_top = 0;
        for (uint32_t u = 0u; u < 65536u; ++u) {
            const uint8_t m2[2] = {static_cast<uint8_t>(u & 0xFFu), static_cast<uint8_t>((u >> 8u) & 0xFFu)};
            uint8_t c4[4] = {0, 0, 0, 0};
            CHECK(bobcat_encode(31u, 16u, m2, c4) == BOBCAT_OK);
            const uint32_t w = static_cast<uint32_t>(c4[0]) |
                               (static_cast<uint32_t>(c4[1]) << 8u) |
                               (static_cast<uint32_t>(c4[2]) << 16u) |
                               (static_cast<uint32_t>(c4[3]) << 24u);
            uint32_t c = 0u;
            for (uint32_t j = 0u; j < 31u; ++j) {
                const uint32_t rx_b = (kRx31_16[j] < 0) ? 1u : 0u;
                if (((w >> j) & 1u) != rx_b) {
                    c += static_cast<uint32_t>((kRx31_16[j] < 0) ? -int(kRx31_16[j]) : int(kRx31_16[j]));
                }
            }
            cost31[u] = c;
            const uint64_t key = (static_cast<uint64_t>(c) << 32u) | u;
            if (n_top == 64 && key >= top64[63]) continue;
            int pos = (n_top < 64) ? n_top++ : 63;
            while (pos > 0 && key < top64[pos - 1]) {
                top64[pos] = top64[pos - 1];
                --pos;
            }
            top64[pos] = key;
        }
        CHECK(n_top == 64);
        const uint32_t ml_u     = static_cast<uint32_t>(top64[0] & 0xFFFFFFFFULL);
        const uint32_t ml_cost  = static_cast<uint32_t>(top64[0] >> 32u);
        const uint32_t cut_cost = static_cast<uint32_t>(top64[63] >> 32u);
        CHECK(ml_u == 0xeb06u && ml_cost == 134u && cut_cost == 261u);

        for (size_t ii = 0u; ii < sizeof(kIsas) / sizeof(kIsas[0]); ++ii) {
            for (int ei = 0; ei < 4; ++ei) {
                // 1) B = 1 unverified ML
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.isa = kIsas[ii];
                opts.effort = kEfforts[ei];
                opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
                opts.max_verify_calls = 1u;
                uint8_t out2[2] = {0x5a, 0x5a};
                bobcat_diag_t diag{};
                bobcat_status_t st = bobcat_decode_soft(31u, 16u, kRx31_16, &opts, g_ws, 32768u, out2, &diag);
                if (st == BOBCAT_ERR_UNSUPPORTED_ISA) break;
                CHECK(st == BOBCAT_OK);
                const uint32_t got_pre = static_cast<uint32_t>(out2[0]) | (static_cast<uint32_t>(out2[1]) << 8u);
                CHECK(got_pre == ml_u);

                // 2) B = 64 verified ML on call #1
                ExactMsgCtx ectx{};
                ectx.expected[0] = static_cast<uint8_t>(ml_u & 0xFFu);
                ectx.expected[1] = static_cast<uint8_t>((ml_u >> 8u) & 0xFFu);
                ectx.k_bits = 16u;
                opts = bobcat_decode_opts_default();
                opts.isa = kIsas[ii];
                opts.effort = kEfforts[ei];
                opts.max_verify_calls = 64u;
                opts.verify_cb = &verify_exact_dedup_cb;
                opts.verify_ctx = &ectx;
                out2[0] = 0x5a; out2[1] = 0x5a;
                st = bobcat_decode_soft(31u, 16u, kRx31_16, &opts, g_ws, 32768u, out2, &diag);
                CHECK(st == BOBCAT_OK && diag.verify_calls == 1u && ectx.calls == 1u && ectx.dup_hits == 0u);
                const uint32_t got_ver = static_cast<uint32_t>(out2[0]) | (static_cast<uint32_t>(out2[1]) << 8u);
                CHECK(got_ver == ml_u);

                // 3) Full 64-rejection top-64 cost bound (`0` proposals above rank-64 cost 261, `0` dups, `0` clobbers)
                ExactMsgCtx rctx{};
                rctx.k_bits = 16u;
                opts.verify_cb = &verify_reject_dedup_cb;
                opts.verify_ctx = &rctx;
                out2[0] = 0x5a; out2[1] = 0x5a;
                st = bobcat_decode_soft(31u, 16u, kRx31_16, &opts, g_ws, 32768u, out2, &diag);
                CHECK(st == BOBCAT_ERR_BUDGET_EXHAUSTED);
                CHECK(out2[0] == 0x5au && out2[1] == 0x5au);
                CHECK(rctx.calls == 64u && rctx.dup_hits == 0u);
                for (uint32_t ci = 0u; ci < 64u; ++ci) {
                    const uint32_t u_prop = static_cast<uint32_t>(rctx.seen[ci][0]) |
                                            (static_cast<uint32_t>(rctx.seen[ci][1]) << 8u);
                    CHECK(cost31[u_prop] <= cut_cost);
                    if (ci > 0u) {
                        const uint32_t u_prev = static_cast<uint32_t>(rctx.seen[ci - 1u][0]) |
                                                (static_cast<uint32_t>(rctx.seen[ci - 1u][1]) << 8u);
                        CHECK(cost31[u_prev] <= cost31[u_prop]);
                    }
                }
            }
        }
    }

    // Multi-regime per-frame effort-monotonicity witnesses (`97/48`, `128/48`, `128/96`, `12000/6000`) across all ISAs
    {
        struct ReplayWitness {
            uint32_t n, k, idx, level;
        };
        static constexpr ReplayWitness kReplayWitnesses[] = {
            {128u,   48u,   176u,  15u},
            {128u,   96u,    88u,  24u},
            {12000u, 6000u, 1392u, 18u},
            {128u,   96u,   520u,  24u},
            {128u,   96u,  1400u,  22u},
            {97u,    48u,   272u,  14u},
            {128u,   96u,   520u,  34u},
            {97u,    48u,   272u,  24u}
        };
        static uint8_t w_msg[1024], w_cw[2048], w_out[1024];
        static int8_t  w_rx[16384];

        for (size_t wi = 0u; wi < sizeof(kReplayWitnesses) / sizeof(kReplayWitnesses[0]); ++wi) {
            const auto rw = kReplayWitnesses[wi];
            uint32_t r = 1u + rw.n * 31337u + rw.k * 97u + rw.idx * 1000003u;
            const size_t kb = bobcat_packed_bytes(rw.k);
            for (size_t j = 0u; j < kb; ++j) {
                w_msg[j] = static_cast<uint8_t>(xorshift32(r) & 0xFFu);
            }
            if ((rw.k & 7u) != 0u) {
                w_msg[kb - 1u] &= static_cast<uint8_t>((1u << (rw.k & 7u)) - 1u);
            }
            CHECK(bobcat_encode(rw.n, rw.k, w_msg, w_cw) == BOBCAT_OK);
            for (uint32_t j = 0u; j < rw.n; ++j) {
                const int a = static_cast<int>(xorshift32(r) % 33u);
                const int b = static_cast<int>(xorshift32(r) % 33u);
                const int c = static_cast<int>(xorshift32(r) % 33u);
                const int bit = (w_cw[j >> 3u] >> (j & 7u)) & 1;
                w_rx[j] = static_cast<int8_t>((bit ? -1 : 1) * static_cast<int>(rw.level) + a + b + c - 48);
            }

            for (size_t ii = 0u; ii < sizeof(kIsas) / sizeof(kIsas[0]); ++ii) {
                bool prev_ok = false;
                for (int ei = 0; ei < 4; ++ei) {
                    const size_t sb = bobcat_scratch_bytes(rw.n, rw.k, kEfforts[ei], 0u);
                    memset(g_ws, 0, sb);
                    memset(&g_ldup, 0, sizeof(g_ldup));
                    memcpy(g_ldup.expected, w_msg, kb);
                    g_ldup.k_bits = rw.k;

                    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                    opts.isa = kIsas[ii];
                    opts.effort = kEfforts[ei];
                    opts.max_verify_calls = 64u;
                    opts.verify_cb = &verify_large_exact_dedup_cb;
                    opts.verify_ctx = &g_ldup;

                    memset(w_out, 0x5a, kb);
                    bobcat_diag_t diag{};
                    const bobcat_status_t st = bobcat_decode_soft(rw.n, rw.k, w_rx, &opts, g_ws, sb, w_out, &diag);
                    if (st == BOBCAT_ERR_UNSUPPORTED_ISA) break;
                    CHECK(g_ldup.dup_hits == 0u);
                    const bool cur_ok = (st == BOBCAT_OK);
                    // Two high-noise frames exercise the rejection contract.
                    if (wi != 3 && wi != 5) CHECK(cur_ok);
                    if (cur_ok) {
                        CHECK(memcmp(w_out, w_msg, kb) == 0);
                    } else {
                        CHECK(st == BOBCAT_ERR_REJECTED_UNVERIFIED || st == BOBCAT_ERR_BUDGET_EXHAUSTED);
                        for (size_t j = 0; j < kb; ++j) CHECK(w_out[j] == 0x5a);
                    }
                    CHECK(!prev_ok || cur_ok);
                    prev_ok = cur_ok;
                }
            }
        }
    }
    printf("[effort_monotonicity] 31/16 ML oracle + 8 noisy frames across all active ISAs: PASS\n");
}

// Dense high-rate coverage and public encode and decode round trips.
static void test_long_high_rate_shapes() {
    for (uint32_t n = 1025u; n <= 65536u; ++n) {
        for (uint32_t k = n - 64; k < n; ++k) {
            CHECK(bobcat_params_valid(n, k));
            CHECK(bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_LOW_RAM_32K) <= 32768u);
        }
    }
    static constexpr uint32_t kHighRateProbes[][2] = {
        {4098u, 4097u},   {4099u, 4097u},   {5122u, 5121u},   {6146u, 6145u},
        {7170u, 7169u},   {8194u, 8193u},   {12290u, 12287u}, {16386u, 16385u},
        {32770u, 32769u}, {65535u, 65534u}
    };
    static uint8_t msg[8192], cw[8192], out[8192];
    static int8_t  llr[65536];
    uint32_t rng = 0x40984097u;

    for (size_t pi = 0u; pi < sizeof(kHighRateProbes) / sizeof(kHighRateProbes[0]); ++pi) {
        const uint32_t n = kHighRateProbes[pi][0];
        const uint32_t k = kHighRateProbes[pi][1];
        const size_t kb = bobcat_packed_bytes(k);
        for (size_t i = 0u; i < kb; ++i) {
            msg[i] = static_cast<uint8_t>(xorshift32(rng) & 0xFFu);
        }
        if ((k & 7u) != 0u) {
            msg[kb - 1u] &= static_cast<uint8_t>((1u << (k & 7u)) - 1u);
        }
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);

        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
        memset(out, 0x5a, kb);
        bobcat_diag_t diag{};
        CHECK(bobcat_decode_hard(n, k, cw, &opts, g_ws, sizeof(g_ws), out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, kb) == 0);

        if (n <= 16386u) {
            modulate_cw_clean(cw, n, 36, llr);
            memset(out, 0xa5, kb);
            CHECK(bobcat_decode_soft(n, k, llr, &opts, g_ws, sizeof(g_ws), out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, kb) == 0);
        }
        if (kb <= sizeof(g_ldup.expected)) {
            modulate_cw_clean(cw, n, 36, llr);
            // Reverse one weak reading and require a verified high-rate recovery.
            llr[n / 3u] = static_cast<int8_t>((llr[n / 3u] < 0) ? 2 : -2);
            memset(&g_ldup, 0, sizeof(g_ldup));
            memcpy(g_ldup.expected, msg, kb);
            g_ldup.k_bits = k;
            bobcat_decode_opts_t vopts = bobcat_decode_opts_default();
            vopts.verify_cb = &verify_large_exact_dedup_cb;
            vopts.verify_ctx = &g_ldup;
            memset(out, 0x3c, kb);
            CHECK(bobcat_decode_soft(n, k, llr, &vopts, g_ws, sizeof(g_ws), out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, kb) == 0);
            CHECK(g_ldup.dup_hits == 0u);
        }
    }

    // Dense encode probe across 1,900+ high-rate shapes up to 65,536
    uint32_t tested_enc = 0u;
    for (uint32_t n = 4098u; n <= 65536u; n += 31u) {
        const uint32_t k = n - 1u;
        const size_t kb = bobcat_packed_bytes(k);
        memset(msg, 0xd3, kb);
        if ((k & 7u) != 0u) msg[kb - 1u] &= static_cast<uint8_t>((1u << (k & 7u)) - 1u);
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        ++tested_enc;
    }
    CHECK(tested_enc >= 1900u);
    printf("[high_rate] 4098/4097..65535/65534 encode/decode: PASS\n");
}

void test_trellis_dual_osd_fossorier_ml_exactness() {
    // Permanent regression gate for TrellisDualOsd (n <= 256, period == n, p <= 64):
    // 1. Unverified (verify_cb == nullptr) uses Fossorier's exact sufficient ML optimality
    //    certificate (D(c_0) < m1 or D(c_best) < m1 + m2) -> 0 ML mismatches (0.000 dB loss)
    //    vs exact pure-trellis oracle (bypassing OSD via 1-bit known_mask half-space split).
    // 2. Planned == unplanned bit-exactness across default and LOW_RAM_32K workspaces.
    // 3. Verified max_verify_calls = 1..8 strict candidate prefix monotonicity.
    struct Shape {
        uint32_t n, k;
    };
    static constexpr Shape kShapes[] = {
        {180u, 128u},
        {192u, 144u},
        {216u, 162u},
        {224u, 168u},
        {256u, 192u},
        {256u, 213u},
    };
    auto discrepancy = [](uint32_t n, const uint8_t *cw, const int8_t *llr) noexcept -> int {
        int cost = 0;
        for (uint32_t i = 0u; i < n; ++i) {
            const int bit = (cw[i >> 3] >> (i & 7u)) & 1;
            const int q = int(llr[i]);
            if ((q < 0) != (bit != 0)) cost += (q < 0 ? -q : q);
        }
        return cost;
    };

    alignas(64) uint8_t plan[16384];
    uint32_t rng = 0x7F4A7C15u;
    auto next_u32 = [&]() noexcept -> uint32_t {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return rng;
    };

    uint32_t total_frames = 0u;
    uint32_t cert_fast_hits = 0u;
    uint32_t ml_mismatches = 0u;

    for (const auto &sh : kShapes) {
        const uint32_t n = sh.n, k = sh.k;
        const size_t kb = bobcat_packed_bytes(k);
        const size_t nb = bobcat_packed_bytes(n);
        const size_t pbytes = bobcat_plan_bytes(n, k);
        CHECK(pbytes > 0u && pbytes <= sizeof(plan));
        CHECK(bobcat_fec_plan_init(n, k, plan, pbytes) == BOBCAT_OK);

        uint8_t msg[32], cw[32], out_unv[32], out_unv_plan[32], out_low[32], out_h0[32], out_h1[32], cw_tmp[32];
        uint8_t mask0[32] = {1u};
        uint8_t bits0[32] = {0u};
        uint8_t bits1[32] = {1u};
        int8_t llr[256];

        // 200 noisy frames per shape (1,200 total) spanning moderate-to-high noise.
        for (uint32_t t = 0u; t < 200u; ++t) {
            memset(msg, 0, sizeof(msg));
            for (size_t i = 0u; i < kb; ++i) msg[i] = uint8_t(next_u32() >> 24);
            if ((k & 7u) != 0u) msg[kb - 1u] &= uint8_t((1u << (k & 7u)) - 1u);
            CHECK(bobcat_encode_with_plan(plan, msg, cw) == BOBCAT_OK);

            // Mix low-noise (triggers OSD-0/1 Fossorier cert) and high-noise (tests uncertified fallback).
            const int sig_level = (t < 80u) ? 44 : (t < 150u) ? 28 : 20;
            for (uint32_t i = 0u; i < n; ++i) {
                int noise = -47;
                for (int j = 0; j < 3; ++j) noise += int(next_u32() >> 27);
                const int s = ((cw[i >> 3] >> (i & 7u)) & 1) ? -1 : 1;
                int v = s * sig_level + noise;
                if (v > 127) v = 127;
                if (v < -127) v = -127;
                llr[i] = int8_t(v);
            }
            // Guarantee non-clean slice so greedy fast-path does not bypass TrellisDualOsd.
            const uint32_t flip_pos = next_u32() % n;
            llr[flip_pos] = int8_t(-llr[flip_pos]);

            bobcat_decode_opts_t uopts = bobcat_decode_opts_default();
            uopts.effort = BOBCAT_EFFORT_DEEP;
            uopts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
            uopts.max_verify_calls = 1u;

            bobcat_diag_t d_unv{}, d_plan{}, d_low{};
            CHECK(bobcat_decode_soft(n, k, llr, &uopts, g_ws, sizeof(g_ws), out_unv, &d_unv) == BOBCAT_OK);
            CHECK(bobcat_decode_soft_with_plan(plan, llr, &uopts, g_ws, sizeof(g_ws), out_unv_plan, &d_plan) == BOBCAT_OK);
            CHECK(memcmp(out_unv, out_unv_plan, kb) == 0);
            CHECK(d_unv.effort_used == d_plan.effort_used && d_unv.flags_out == d_plan.flags_out);
            CHECK((d_unv.flags_out & BOBCAT_DIAG_FLAG_UNVERIFIED_BEST) != 0u);

            // Check LOW_RAM_32K planned == unplanned bit-exactness (and detect Fossorier fast-cert hits).
            bobcat_decode_opts_t lopts = uopts;
            lopts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED | BOBCAT_FLAG_LOW_RAM_32K;
            bobcat_diag_t d_low_unp{};
            const auto rc_low = bobcat_decode_soft_with_plan(plan, llr, &lopts, g_ws, 32768u, out_low, &d_low);
            const auto rc_low_unp = bobcat_decode_soft(n, k, llr, &lopts, g_ws, 32768u, out_unv_plan, &d_low_unp);
            CHECK(rc_low == rc_low_unp);
            CHECK(rc_low == BOBCAT_OK || rc_low == BOBCAT_ERR_UNCORRECTABLE);
            const bool fossorier_certified =
                (rc_low == BOBCAT_OK && d_low.effort_used == BOBCAT_EFFORT_ULTRA_FAST);
            if (rc_low == BOBCAT_OK) {
                CHECK(memcmp(out_low, out_unv_plan, kb) == 0);
                CHECK(d_low.effort_used == d_low_unp.effort_used && d_low.flags_out == d_low_unp.flags_out);
            }
            if (fossorier_certified) {
                ++cert_fast_hits;
                // A Fossorier-certified decision must agree between default and LOW_RAM_32K workspaces
                // and must NEVER lose to the pure-trellis ML oracle (0.000 dB loss!).
                CHECK(memcmp(out_low, out_unv, kb) == 0);
                bobcat_decode_opts_t oopts = uopts;
                oopts.known_mask = mask0;
                oopts.known_bits = bits0;
                bobcat_diag_t d0{}, d1{};
                const bool ok0 =
                    bobcat_decode_soft_with_plan(plan, llr, &oopts, g_ws, sizeof(g_ws), out_h0, &d0) == BOBCAT_OK;
                oopts.known_bits = bits1;
                const bool ok1 =
                    bobcat_decode_soft_with_plan(plan, llr, &oopts, g_ws, sizeof(g_ws), out_h1, &d1) == BOBCAT_OK;
                CHECK(ok0 || ok1);

                CHECK(bobcat_encode_with_plan(plan, out_unv, cw_tmp) == BOBCAT_OK);
                const int cost_osd = discrepancy(n, cw_tmp, llr);
                int cost_oracle = 0x7fffffff;
                if (ok0) {
                    CHECK(bobcat_encode_with_plan(plan, out_h0, cw_tmp) == BOBCAT_OK);
                    const int c0 = discrepancy(n, cw_tmp, llr);
                    if (c0 < cost_oracle) cost_oracle = c0;
                }
                if (ok1) {
                    CHECK(bobcat_encode_with_plan(plan, out_h1, cw_tmp) == BOBCAT_OK);
                    const int c1 = discrepancy(n, cw_tmp, llr);
                    if (c1 < cost_oracle) cost_oracle = c1;
                }
                if (cost_osd > cost_oracle) ++ml_mismatches;
            }
            ++total_frames;

            // On first 12 frames per shape, verify strict cap-independent candidate prefix for verified mode.
            if (t < 12u) {
                struct LogCtx {
                    uint8_t cands[8][32];
                    uint32_t count;
                    size_t kb;
                } full_log{}, cap_log{};
                full_log.kb = kb;
                auto rec_cb = [](const uint8_t *cand, uint32_t k_bits, void *ctx) noexcept -> bool {
                    auto *lg = static_cast<LogCtx *>(ctx);
                    const size_t bytes = bobcat_packed_bytes(k_bits);
                    if (lg->count < 8u) memcpy(lg->cands[lg->count], cand, bytes);
                    ++lg->count;
                    return false;
                };
                bobcat_decode_opts_t vopts = bobcat_decode_opts_default();
                vopts.effort = BOBCAT_EFFORT_FAST;
                vopts.max_verify_calls = 8u;
                vopts.verify_cb = rec_cb;
                vopts.verify_ctx = &full_log;
                bobcat_diag_t dv{};
                (void)bobcat_decode_soft_with_plan(plan, llr, &vopts, g_ws, sizeof(g_ws), out_unv, &dv);
                CHECK(full_log.count >= 1u);
                for (uint32_t cap = 1u; cap <= 4u && cap <= full_log.count; ++cap) {
                    memset(&cap_log, 0, sizeof(cap_log));
                    cap_log.kb = kb;
                    vopts.max_verify_calls = cap;
                    vopts.verify_ctx = &cap_log;
                    bobcat_diag_t dc{};
                    const auto rc = bobcat_decode_soft_with_plan(plan, llr, &vopts, g_ws, sizeof(g_ws), out_unv, &dc);
                    CHECK(rc == BOBCAT_ERR_BUDGET_EXHAUSTED && cap_log.count == cap);
                    for (uint32_t ci = 0u; ci < cap; ++ci) {
                        CHECK(memcmp(cap_log.cands[ci], full_log.cands[ci], kb) == 0);
                    }
                }
            }
        }
        (void)nb;
    }

    CHECK(total_frames == 1200u);
    CHECK(cert_fast_hits >= 200u);
    CHECK(ml_mismatches == 0u);

    // Permanent regression for O(1) cache_bytes + TrellisDualOsd zero-syndrome fastpath
    // (covers clean nonzero LLRs, zero-LLR erasure ties, and rejected-verifier fallback).
    for (size_t si = 0u; si < sizeof(kShapes) / sizeof(kShapes[0]); ++si) {
        const uint32_t n = kShapes[si].n;
        const uint32_t k = kShapes[si].k;
        const size_t kb = bobcat_packed_bytes(k);
        const size_t pb = bobcat_plan_bytes(n, k);
        CHECK(pb > 0u && pb <= sizeof(plan));
        CHECK(bobcat_fec_plan_init(n, k, plan, sizeof(plan)) == BOBCAT_OK);

        uint8_t msg[32], cw[32], out_unv[32];
        int8_t llr[256];
        memset(msg, 0, sizeof(msg));
        for (uint32_t b = 0u; b < k; ++b) {
            if (((b * 7u + si * 3u) & 3u) == 1u) msg[b >> 3u] |= static_cast<uint8_t>(1u << (b & 7u));
        }
        CHECK(bobcat_encode_with_plan(plan, msg, cw) == BOBCAT_OK);
        modulate_cw_clean(cw, n, 40, llr);

        // (a) Clean nonzero LLR: unverified must match exact msg immediately.
        bobcat_decode_opts_t uopts = bobcat_decode_opts_default();
        uopts.effort = BOBCAT_EFFORT_DEEP;
        uopts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
        bobcat_diag_t du{};
        CHECK(bobcat_decode_soft_with_plan(plan, llr, &uopts, g_ws, sizeof(g_ws), out_unv, &du) == BOBCAT_OK);
        CHECK(memcmp(out_unv, msg, kb) == 0);

        // (b) Clean with 2 erased (zero-LLR) positions: must still decode cleanly (no fastpath skip bug).
        llr[0] = 0;
        llr[n / 2u] = 0;
        CHECK(bobcat_decode_soft_with_plan(plan, llr, &uopts, g_ws, sizeof(g_ws), out_unv, &du) == BOBCAT_OK);
        CHECK(memcmp(out_unv, msg, kb) == 0);

        // (c) Clean nonzero LLR with always-rejecting verifier: must offer exact codeword first and not duplicate.
        modulate_cw_clean(cw, n, 40, llr);
        struct RejectCtx {
            uint8_t first[32];
            uint32_t calls;
            uint32_t dups;
            size_t kb;
        } rctx{};
        rctx.kb = kb;
        auto rej_cb = [](const uint8_t *cand, uint32_t k_bits, void *ctx) noexcept -> bool {
            auto *rc = static_cast<RejectCtx *>(ctx);
            const size_t bytes = bobcat_packed_bytes(k_bits);
            if (rc->calls == 0u) memcpy(rc->first, cand, bytes);
            else if (memcmp(rc->first, cand, bytes) == 0) ++rc->dups;
            ++rc->calls;
            return false;
        };
        bobcat_decode_opts_t vopts = bobcat_decode_opts_default();
        vopts.effort = BOBCAT_EFFORT_FAST;
        vopts.max_verify_calls = 4u;
        vopts.verify_cb = rej_cb;
        vopts.verify_ctx = &rctx;
        bobcat_diag_t dv{};
        const auto vrc = bobcat_decode_soft_with_plan(plan, llr, &vopts, g_ws, sizeof(g_ws), out_unv, &dv);
        CHECK(vrc == BOBCAT_ERR_BUDGET_EXHAUSTED || vrc == BOBCAT_ERR_UNCORRECTABLE || vrc == BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(rctx.calls >= 1u && rctx.calls <= 4u && rctx.dups == 0u && memcmp(rctx.first, msg, kb) == 0);
    }

    printf("[trellis_dual_osd] Fossorier ML-exactness: %u/1200 frames, %u fast-cert hits, 0 ML mismatches + zero-syn fastpath: PASS\n",
           total_frames, cert_fast_hits);
}

} // namespace

int main() {
    test_short32_all_528_shapes_and_exact_ml();
    test_short_ebch_33_to_96();
    test_frozen_tight_parity_osd();
    test_clean_reject_zero_duplicates();
    test_effort_monotonicity_witnesses();
    test_long_high_rate_shapes();
    test_trellis_dual_osd_fossorier_ml_exactness();
    printf("PASS: test_fec_short_and_osd_decoders (detected ISA = %s)\n",
           bobcat_isa_name(bobcat_detected_isa()));
    return 0;
}
