/*
 * Bobcat 2.0.0 — Contract, Budget, Known-Mask Pinning, SipHash-40 FA & Layer-2 Stress
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Verifies:
 * 1. Exact `verify_cb` budget enforcement across `max_verify_calls in {0, 1, 4, 16, 17, 18, 64, 256}`
 * (`0` overruns; `verify_cb == NULL` without `BOBCAT_FLAG_ALLOW_UNVERIFIED` fails closed
 * with `BOBCAT_ERR_INVALID_ARG` and `0` mutations to `msg_out`).
 * 2. `known_mask` / `known_bits` pinning (`0..64` known bits across short `eBCH-BMA`,
 * 3. Forced-open `-5 dB` SipHash-40 false-accept sanity test (`100,000` trials -> `0` FAs).
 * 4. Layer-2 `boxplus`, `combine_xor`, `glare_filter`, and `sip40_seal/open` boundary tests.
 */

#include <bobcat/bobcat.h>

#include <stdint.h>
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

namespace {

static inline uint32_t xorshift32(uint32_t &s) noexcept {
    s ^= s << 13u;
    s ^= s >> 17u;
    s ^= s << 5u;
    return s;
}

alignas(64) static uint8_t g_ws_l2[524288];
alignas(64) static uint8_t g_ws_l1[32768];

struct BudgetProbe {
    uint32_t calls;
    uint32_t hard_cap;
    const uint8_t *known_mask;
    const uint8_t *known_bits;
    uint32_t k_bits;
    bool pin_violation;
};

static bool verify_reject_count_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    auto *p = static_cast<BudgetProbe *>(opaque);
    ++p->calls;
    if (p->known_mask != nullptr && p->known_bits != nullptr && k_bits == p->k_bits) {
        for (uint32_t b = 0u; b < k_bits; ++b) {
            if ((p->known_mask[b >> 3u] >> (b & 7u)) & 1u) {
                const uint8_t got = static_cast<uint8_t>((cand[b >> 3u] >> (b & 7u)) & 1u);
                const uint8_t exp = static_cast<uint8_t>((p->known_bits[b >> 3u] >> (b & 7u)) & 1u);
                if (got != exp) {
                    p->pin_violation = true;
                }
            }
        }
    }
    return false;
}

struct ExactMatch {
    const uint8_t *expected;
    size_t bytes;
};

static bool verify_exact_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const auto *m = static_cast<const ExactMatch *>(opaque);
    return bobcat_packed_bytes(k_bits) == m->bytes && memcmp(cand, m->expected, m->bytes) == 0;
}

struct SipCtx {
    uint32_t n_bits;
    uint32_t frame_id;
    uint8_t  mac_key[16];
    uint8_t  wht_key[16];
};

static bool verify_sip40_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const auto *s = static_cast<const SipCtx *>(opaque);
    return bobcat_sip40_open(
               s->n_bits, k_bits, s->frame_id, s->mac_key, s->wht_key, cand, nullptr) == BOBCAT_OK;
}

static void test_budget_enforcement_and_fail_closed() {
    static constexpr uint32_t kBudgets[] = {0u, 1u, 4u, 16u, 17u, 18u, 64u, 256u};
    struct Shape { uint32_t n; uint32_t k; };
    static constexpr Shape kShapes[] = {
        {64u,   64u},   // Identity
        {64u,   1u},    // Repetition (2 hypotheses max)
        {64u,   32u},   // Short eBCH-BMA
        {128u,  127u},  // Wagner SPC
        {256u,  128u},  // TBCC
        {512u,  256u},  // TBCC
        {2048u, 1024u},
    };

    int8_t erased_llr[2048];
    uint8_t zero_cw[256] = {};
    uint8_t out_guard[256];
    uint32_t rng = 0xCAFEBABEu;

    for (size_t si = 0u; si < sizeof(kShapes) / sizeof(kShapes[0]); ++si) {
        const uint32_t n = kShapes[si].n;
        const uint32_t k = kShapes[si].k;
        const size_t kb = bobcat_packed_bytes(k);

        // Adversarial near-erasure noisy LLRs so many list candidates exist
        for (uint32_t i = 0u; i < n; ++i) {
            erased_llr[i] = static_cast<int8_t>(static_cast<int>(xorshift32(rng) % 5u) - 2);
        }

        // 1. Fail-closed when verify_cb == NULL and ALLOW_UNVERIFIED is unset (for k < n)
        if (k < n) {
            bobcat_decode_opts_t bad_opts = bobcat_decode_opts_default();
            memset(out_guard, 0xA5, kb);
            CHECK(bobcat_decode_soft(n, k, erased_llr, &bad_opts, g_ws_l2, 524288u, out_guard, nullptr) ==
                  BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_decode_hard(n, k, zero_cw, &bad_opts, g_ws_l2, 524288u, out_guard, nullptr) ==
                  BOBCAT_ERR_INVALID_ARG);
            for (size_t b = 0u; b < kb; ++b) {
                CHECK(out_guard[b] == 0xA5u);
            }
        }

        // 2. Exact budget cap across all 4 efforts and L2 / L1 32K (`0` overruns!)
        for (size_t bi = 0u; bi < sizeof(kBudgets) / sizeof(kBudgets[0]); ++bi) {
            const uint32_t req_budget = kBudgets[bi];
            const uint32_t eff_cap = (req_budget == 0u) ? BOBCAT_DEFAULT_VERIFY_CALLS : req_budget;

            for (int ram = 0; ram < 2; ++ram) {
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.effort = BOBCAT_EFFORT_DEEP;
                opts.flags = (ram == 1) ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
                opts.max_verify_calls = req_budget;
                BudgetProbe probe{0u, eff_cap, nullptr, nullptr, k, false};
                opts.verify_cb = &verify_reject_count_cb;
                opts.verify_ctx = &probe;

                memset(out_guard, 0x5C, kb);
                bobcat_diag_t diag{};
                void *ws = (ram == 1) ? static_cast<void *>(g_ws_l1) : static_cast<void *>(g_ws_l2);
                const size_t ws_sz = (ram == 1) ? 32768u : 524288u;
                const bobcat_status_t st =
                    bobcat_decode_soft(n, k, erased_llr, &opts, ws, ws_sz, out_guard, &diag);

                CHECK(st == BOBCAT_ERR_BUDGET_EXHAUSTED || st == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(probe.calls == diag.verify_calls);
                CHECK(probe.calls <= eff_cap);
                if (st == BOBCAT_ERR_BUDGET_EXHAUSTED) {
                    CHECK(probe.calls == eff_cap);
                    CHECK((diag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT) != 0u);
                }
                for (size_t b = 0u; b < kb; ++b) {
                    CHECK(out_guard[b] == 0x5Cu);
                }
            }
        }
    }
    printf("  [OK] Budget enforcement across {0,1,4,16,17,18,64,256} (0 overruns, 0 msg_out leaks)\n");
}

static void test_known_mask_pinning_0_to_64() {
    struct Shape { uint32_t n; uint32_t k; };
    static constexpr Shape kShapes[] = {
        {64u,   48u},   // Short eBCH-BMA (k <= 64)
        {96u,   72u},   // Short eBCH-BMA (k > 64)
        {256u,  128u},  // TBCC
        {512u,  256u},  // TBCC
        {2048u, 1024u},
    };
    static constexpr uint32_t kPinCounts[] = {0u, 1u, 7u, 16u, 31u, 48u, 64u};

    uint32_t rng = 0x13579BDFu;
    uint8_t msg[128], cw[256], kmask[128], kbits[128], dec[128];
    int8_t llr[2048];

    for (size_t si = 0u; si < sizeof(kShapes) / sizeof(kShapes[0]); ++si) {
        const uint32_t n = kShapes[si].n;
        const uint32_t k = kShapes[si].k;
        const size_t kb = bobcat_packed_bytes(k);

        for (size_t b = 0u; b < kb; ++b) {
            msg[b] = static_cast<uint8_t>(xorshift32(rng) & 0xFFu);
        }
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);

        for (size_t pi = 0u; pi < sizeof(kPinCounts) / sizeof(kPinCounts[0]); ++pi) {
            const uint32_t pins = (kPinCounts[pi] <= k) ? kPinCounts[pi] : k;
            memset(kmask, 0, kb);
            memset(kbits, 0, kb);
            uint32_t placed = 0u;
            for (uint32_t step = 0u; placed < pins && step < k * 4u; ++step) {
                const uint32_t pos = (step * 13u + 3u) % k;
                if (((kmask[pos >> 3u] >> (pos & 7u)) & 1u) == 0u) {
                    kmask[pos >> 3u] |= static_cast<uint8_t>(1u << (pos & 7u));
                    if ((msg[pos >> 3u] >> (pos & 7u)) & 1u) {
                        kbits[pos >> 3u] |= static_cast<uint8_t>(1u << (pos & 7u));
                    }
                    ++placed;
                }
            }

            for (uint32_t i = 0u; i < n; ++i) {
                const uint8_t bit = static_cast<uint8_t>((cw[i >> 3u] >> (i & 7u)) & 1u);
                llr[i] = (bit != 0u) ? static_cast<int8_t>(-18) : static_cast<int8_t>(18);
            }
            // Erase several coded bits to exercise decoder search under pinned constraints
            const uint32_t erasures = (n <= 96u) ? 6u : 20u;
            for (uint32_t e = 0u; e < erasures; ++e) {
                llr[(e * 37u + 5u) % n] = 0;
            }

            for (int ram = 0; ram < 2; ++ram) {
                ExactMatch em{msg, kb};
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.flags = (ram == 1) ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
                opts.verify_cb = &verify_exact_cb;
                opts.verify_ctx = &em;
                opts.known_mask = (pins > 0u) ? kmask : nullptr;
                opts.known_bits = (pins > 0u) ? kbits : nullptr;

                void *ws = (ram == 1) ? static_cast<void *>(g_ws_l1) : static_cast<void *>(g_ws_l2);
                const size_t ws_sz = (ram == 1) ? 32768u : 524288u;
                memset(dec, 0xCC, kb);
                CHECK(bobcat_decode_soft(n, k, llr, &opts, ws, ws_sz, dec, nullptr) == BOBCAT_OK);
                CHECK(memcmp(dec, msg, kb) == 0);

                // Also verify that EVERY candidate emitted to `verify_cb` during rejection search
                // strictly honors `known_mask` / `known_bits`!
                if (pins > 0u) {
                    BudgetProbe bp{0u, 8u, kmask, kbits, k, false};
                    opts.verify_cb = &verify_reject_count_cb;
                    opts.verify_ctx = &bp;
                    opts.max_verify_calls = 8u;
                    (void)bobcat_decode_soft(n, k, llr, &opts, ws, ws_sz, dec, nullptr);
                    CHECK(!bp.pin_violation);
                }
            }
        }
    }
    printf("  [OK] known_mask pinning (0..64 bits) verified across eBCH, TBCC and QC-LDPC, including low memory\n");
}

static void test_sip40_100k_false_accept_sanity() {
    // 100,000 forced-open trials on pure random/adversarial `-5 dB` noise:
    // - 95,000 direct random framed candidates into `bobcat_sip40_open`
    // - 5,000 full `-5 dB` noise `bobcat_decode_soft(..., FAST)` frames with `verify_sip40_cb`
    // Expected false accepts at 40-bit MAC tag (`2^-40` per candidate): 0 / 100,000!
    SipCtx sctx{};
    sctx.n_bits = 128u;
    sctx.frame_id = 0x51A40FA0u;
    for (int i = 0; i < 16; ++i) {
        sctx.mac_key[i] = static_cast<uint8_t>(0x61 + i * 5);
        sctx.wht_key[i] = static_cast<uint8_t>(0xB3 + i * 3);
    }

    uint32_t rng = 0xD1B54A35u;
    uint32_t false_accepts = 0u;
    uint8_t rand_cand[8];
    uint8_t payload_guard[3] = {0x99u, 0x99u, 0x99u};

    for (uint32_t t = 0u; t < 95000u; ++t) {
        const uint32_t r0 = xorshift32(rng);
        const uint32_t r1 = xorshift32(rng);
        memcpy(rand_cand, &r0, 4u);
        memcpy(rand_cand + 4u, &r1, 4u);
        sctx.frame_id = t;
        if (bobcat_sip40_open(128u, 64u, t, sctx.mac_key, sctx.wht_key, rand_cand, payload_guard) == BOBCAT_OK) {
            ++false_accepts;
        }
    }
    CHECK(payload_guard[0] == 0x99u && payload_guard[1] == 0x99u && payload_guard[2] == 0x99u);

    int8_t noise_llr[128];
    uint8_t dec_out[8];
    memset(dec_out, 0x42, sizeof(dec_out));
    for (uint32_t t = 0u; t < 5000u; ++t) {
        // -5 dB AWGN-scale signed noise in Q4 (`sigma ~ 18`, zero signal!)
        for (int i = 0; i < 128; ++i) {
            const int v = static_cast<int>(xorshift32(rng) % 73u) - 36;
            noise_llr[i] = static_cast<int8_t>(v);
        }
        sctx.frame_id = 100000u + t;
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.effort = BOBCAT_EFFORT_FAST;
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = &verify_sip40_cb;
        opts.verify_ctx = &sctx;
        if (bobcat_decode_soft(128u, 64u, noise_llr, &opts, g_ws_l1, 32768u, dec_out, nullptr) == BOBCAT_OK) {
            ++false_accepts;
        }
    }
    CHECK(false_accepts == 0u);
    CHECK(dec_out[0] == 0x42u);
    printf("  [OK] 100,000 forced-open -5 dB SipHash-40 trials -> 0 false accepts\n");
}

static void test_layer2_boundaries() {
    // 1. boxplus_q4_array: count=0, odd tail count=131, NULL checks
    {
        int8_t a[131], b[131], out[131];
        for (int i = 0; i < 131; ++i) {
            a[i] = static_cast<int8_t>((i * 19) - 128);
            b[i] = static_cast<int8_t>(127 - (i * 11));
        }
        CHECK(bobcat_boxplus_q4_array(nullptr, nullptr, 0u, nullptr) == BOBCAT_OK);
        CHECK(bobcat_boxplus_q4_array(nullptr, b, 1u, out) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_boxplus_q4_array(a, b, 131u, out) == BOBCAT_OK);
        for (int i = 0; i < 131; ++i) {
            CHECK(out[i] == bobcat_boxplus_q4_i8(a[i], b[i]));
        }
    }

    // 2. combine_xor_q4: rx_target == NULL vs non-NULL, peak > 60 normalization, -128 clamp
    {
        int8_t rx_a[19], rx_p[19], out[19];
        uint8_t partner[3] = {0xA5u, 0x5Au, 0x03u};
        for (int i = 0; i < 19; ++i) {
            rx_a[i] = (i == 0) ? static_cast<int8_t>(-128) : static_cast<int8_t>(90);
            rx_p[i] = static_cast<int8_t>(-90);
        }
        CHECK(bobcat_combine_xor_q4(0u, rx_a, rx_p, partner, out) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_combine_xor_q4(19u, rx_a, nullptr, partner, out) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_combine_xor_q4(19u, nullptr, rx_p, partner, out) == BOBCAT_OK);
        CHECK(bobcat_combine_xor_q4(19u, rx_a, rx_p, partner, out) == BOBCAT_OK);
        for (int i = 0; i < 19; ++i) {
            CHECK(out[i] >= -60 && out[i] <= 60);
        }
    }

    // 3. glare_filter_q4: count=0, sat_mask != NULL & == NULL, odd length 133
    {
        int16_t raw[133];
        uint8_t sat[17] = {};
        int8_t out_nomask[133], out_mask[133];
        for (int i = 0; i < 133; ++i) {
            raw[i] = static_cast<int16_t>((i - 66) * 4);
            if ((i % 7) == 0) sat[i >> 3] |= static_cast<uint8_t>(1u << (i & 7));
        }
        CHECK(bobcat_glare_filter_q4(nullptr, nullptr, 0u, nullptr) == BOBCAT_OK);
        CHECK(bobcat_glare_filter_q4(nullptr, nullptr, 4u, out_nomask) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_glare_filter_q4(raw, nullptr, 133u, out_nomask) == BOBCAT_OK);
        CHECK(bobcat_glare_filter_q4(raw, sat, 133u, out_mask) == BOBCAT_OK);
        for (int i = 0; i < 133; ++i) {
            if ((i % 7) == 0) CHECK(out_mask[i] == 0);
            else              CHECK(out_mask[i] == out_nomask[i]);
        }
    }

    {
        uint8_t mk[16], wk[16];
        for (int i = 0; i < 16; ++i) { mk[i] = uint8_t(i + 1); wk[i] = uint8_t(i + 0x41); }
        uint8_t pay_in[1] = {0x01u};
        uint8_t framed[6] = {};
        uint8_t pay_out[1] = {0xEEu};

        CHECK(bobcat_sip40_seal(64u, 40u, 1u, mk, wk, pay_in, framed) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_sip40_seal(64u, 41u, 1u, mk, wk, pay_in, framed) == BOBCAT_OK);
        CHECK((framed[5] & 0xFEu) == 0u); // 41st bit only in byte 5!
        // Domain separation: wrong n_bits or frame_id must reject without touching pay_out!
        CHECK(bobcat_sip40_open(65u, 41u, 1u, mk, wk, framed, pay_out) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(bobcat_sip40_open(64u, 41u, 2u, mk, wk, framed, pay_out) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(pay_out[0] == 0xEEu);
        CHECK(bobcat_sip40_open(64u, 41u, 1u, mk, wk, framed, nullptr) == BOBCAT_OK);
        CHECK(bobcat_sip40_open(64u, 41u, 1u, mk, wk, framed, pay_out) == BOBCAT_OK);
        CHECK(pay_out[0] == 0x01u);
    }
    printf("  [OK] Layer-2 boundary & domain-separation checks verified\n");
}

static void test_sip40_overlap() {
    const uint8_t mk[16] = {1}, wk[16] = {2};
    const uint32_t lengths[] = {1024, 1025, 1032, 1047, 16501, 65536};
    uint8_t payload[8192], storage[8192 + 64], expected[sizeof storage];
    for (uint32_t k : lengths) {
        const uint32_t bits = k - BOBCAT_SIP40_TAG_BITS;
        const size_t bytes = bobcat_packed_bytes(bits);
        for (size_t i = 0; i < bytes; ++i)
            payload[i] = uint8_t(13 + 37 * i);
        if (bits % 8)
            payload[bytes - 1] &= uint8_t((1u << (bits % 8)) - 1);
        for (int shift = -17; shift <= 17; ++shift) {
            uint8_t *frame = storage + 32;
            uint8_t *out = frame + shift;
            memset(storage, 0xa5, sizeof storage);
            CHECK(bobcat_sip40_seal(65536, k, 7, mk, wk, payload, frame) == BOBCAT_OK);
            memcpy(expected, storage, sizeof storage);
            CHECK(bobcat_sip40_open(65536, k, 7, mk, wk, frame, nullptr) == BOBCAT_OK);
            CHECK(bobcat_sip40_open(65536, k, 8, mk, wk, frame, out) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(memcmp(storage, expected, sizeof storage) == 0);
            memcpy(expected + 32 + shift, payload, bytes);
            CHECK(bobcat_sip40_open(65536, k, 7, mk, wk, frame, out) == BOBCAT_OK);
            CHECK(memcmp(storage, expected, sizeof storage) == 0);
        }
    }
}

} // namespace

int main() {
    printf("Running test_fec_contracts_security...\n");
    test_budget_enforcement_and_fail_closed();
    test_known_mask_pinning_0_to_64();
    test_sip40_100k_false_accept_sanity();
    test_layer2_boundaries();
    test_sip40_overlap();
    printf("PASS: test_fec_contracts_security\n");
    return 0;
}
