/*
 * Bobcat 2.0.0 — Full Domain, GF(2) Linearity, Rank-K Bijection & Large Frame Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Verifies:
 * 1. Exhaustive all 4,465 short pairs `2 <= K < N <= 96` (`eBCH-BMA`):
 * - `E(0) == 0`
 * - `E(A ^ B) == E(A) ^ E(B)`
 * - Exact GF(2) generator rank `== K` (bijection on `GF(2)^K`)
 * - Noiseless round-trip across all 4 efforts (`ULTRA_FAST`, `FAST`, `BALANCED`, `DEEP`)
 * low/high rates, Wagner SPC `K = N - 1`, `K = 1` repetition, `K = N` identity):
 * - `E(0) == 0`, `E(A ^ B) == E(A) ^ E(B)`, trailing pad-bit hygiene, L2 & L1 (`32K`)
 * soft/hard round-trips across all 4 efforts.
 * - `E(0) == 0`, `E(A ^ B) == E(A) ^ E(B)`, constant scratch `<= 512 KiB` L2 / `<= 32 KiB` L1,
 */

#include <bobcat/bobcat.h>
#include "scratch_expectation.hpp"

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

static inline uint8_t tail_mask(uint32_t bits) noexcept {
    const uint32_t r = bits & 7u;
    return (r == 0u) ? 0xFFu : static_cast<uint8_t>((1u << r) - 1u);
}

static void random_bits(uint32_t &rng, uint32_t bits, uint8_t *dst) noexcept {
    const size_t nb = bobcat_packed_bytes(bits);
    for (size_t i = 0u; i < nb; ++i) {
        dst[i] = static_cast<uint8_t>(xorshift32(rng) & 0xFFu);
    }
    if (nb > 0u) {
        dst[nb - 1u] &= tail_mask(bits);
    }
}

struct ExactExpected {
    const uint8_t *msg;
    size_t bytes;
};

static bool verify_exact_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const auto *ctx = static_cast<const ExactExpected *>(opaque);
    const size_t kb = bobcat_packed_bytes(k_bits);
    if (kb != ctx->bytes) return false;
    // Candidate high pad bits must always be zeroed by Bobcat before callback
    if ((k_bits & 7u) != 0u && (cand[kb - 1u] & static_cast<uint8_t>(~tail_mask(k_bits))) != 0u) {
        return false;
    }
    return memcmp(cand, ctx->msg, kb) == 0;
}

alignas(64) static uint8_t g_ws_l2[524288];
alignas(64) static uint8_t g_ws_l1[32768];
static uint8_t g_zero[8192];
static uint8_t g_a[8192];
static uint8_t g_b[8192];
static uint8_t g_axb[8192];
static uint8_t g_c0[8192];
static uint8_t g_ca[8192];
static uint8_t g_cb[8192];
static uint8_t g_cab[8192];
static uint8_t g_out[8192];
static int8_t  g_llr[65536];

static constexpr bobcat_effort_t kAllEfforts[4] = {
    BOBCAT_EFFORT_ULTRA_FAST,
    BOBCAT_EFFORT_FAST,
    BOBCAT_EFFORT_BALANCED,
    BOBCAT_EFFORT_DEEP,
};

// Compute GF(2) row rank of `k` codewords of length `n <= 96` (`2 x uint64_t` each).
static int gf2_rank_96(int k, const uint64_t rows[][2]) noexcept {
    uint64_t basis[96][2] = {};
    int piv[96] = {};
    int rank = 0;
    for (int i = 0; i < k; ++i) {
        uint64_t r0 = rows[i][0];
        uint64_t r1 = rows[i][1];
        for (int b = 0; b < rank; ++b) {
            const int p = piv[b];
            const bool hit = (p < 64) ? (((r0 >> p) & 1ULL) != 0ULL)
                                      : (((r1 >> (p - 64)) & 1ULL) != 0ULL);
            if (hit) {
                r0 ^= basis[b][0];
                r1 ^= basis[b][1];
            }
        }
        if (r0 == 0ULL && r1 == 0ULL) {
            continue;
        }
        int lead = 0;
        if (r0 != 0ULL) {
            while (((r0 >> lead) & 1ULL) == 0ULL) ++lead;
        } else {
            while (((r1 >> lead) & 1ULL) == 0ULL) ++lead;
            lead += 64;
        }
        basis[rank][0] = r0;
        basis[rank][1] = r1;
        piv[rank] = lead;
        ++rank;
    }
    return rank;
}

static void verify_linearity_and_pad_hygiene(uint32_t &rng, uint32_t n_bits, uint32_t k_bits) {
    const size_t kb = bobcat_packed_bytes(k_bits);
    const size_t nb = bobcat_packed_bytes(n_bits);

    // 1. E(0) == 0 (and trailing unused high bits in msg_bytes ignored on input!)
    memset(g_zero, 0, kb);
    memset(g_c0, 0xFF, nb);
    CHECK(bobcat_encode(n_bits, k_bits, g_zero, g_c0) == BOBCAT_OK);
    for (size_t i = 0u; i < nb; ++i) {
        CHECK(g_c0[i] == 0u);
    }

    if ((k_bits & 7u) != 0u) {
        uint8_t dirty_zero[8192];
        memset(dirty_zero, 0, kb);
        dirty_zero[kb - 1u] = static_cast<uint8_t>(~tail_mask(k_bits));
        memset(g_c0, 0xAA, nb);
        CHECK(bobcat_encode(n_bits, k_bits, dirty_zero, g_c0) == BOBCAT_OK);
        for (size_t i = 0u; i < nb; ++i) {
            CHECK(g_c0[i] == 0u);
        }
    }

    // 2. E(A ^ B) == E(A) ^ E(B) and trailing codeword pad bits zeroed
    random_bits(rng, k_bits, g_a);
    random_bits(rng, k_bits, g_b);
    // Ensure non-zero A so bijection check E(A) != 0 holds
    g_a[0] |= 1u;
    for (size_t i = 0u; i < kb; ++i) {
        g_axb[i] = static_cast<uint8_t>(g_a[i] ^ g_b[i]);
    }
    memset(g_ca, 0xFF, nb);
    memset(g_cb, 0xFF, nb);
    memset(g_cab, 0xFF, nb);
    CHECK(bobcat_encode(n_bits, k_bits, g_a, g_ca) == BOBCAT_OK);
    CHECK(bobcat_encode(n_bits, k_bits, g_b, g_cb) == BOBCAT_OK);
    CHECK(bobcat_encode(n_bits, k_bits, g_axb, g_cab) == BOBCAT_OK);

    CHECK((g_ca[nb - 1u] & static_cast<uint8_t>(~tail_mask(n_bits))) == 0u);
    CHECK((g_cb[nb - 1u] & static_cast<uint8_t>(~tail_mask(n_bits))) == 0u);
    CHECK((g_cab[nb - 1u] & static_cast<uint8_t>(~tail_mask(n_bits))) == 0u);

    bool any_ca_nonzero = false;
    for (size_t i = 0u; i < nb; ++i) {
        if (g_ca[i] != 0u) any_ca_nonzero = true;
        CHECK(g_cab[i] == static_cast<uint8_t>(g_ca[i] ^ g_cb[i]));
    }
    CHECK(any_ca_nonzero);
}

static void test_exhaustive_4465_short_ebch_pairs() {
    uint32_t rng = 0x9E3779B9u;
    uint32_t pair_count = 0u;

    for (uint32_t n = 3u; n <= 96u; ++n) {
        for (uint32_t k = 2u; k < n; ++k) {
            ++pair_count;
            verify_linearity_and_pad_hygiene(rng, n, k);

            const size_t kb = bobcat_packed_bytes(k);
            const size_t nb = bobcat_packed_bytes(n);

            // Synthesize full K x N generator rows from unit basis vectors -> exact rank == K!
            uint64_t gen_rows[96][2] = {};
            uint8_t unit_msg[12];
            uint8_t unit_cw[16];
            for (uint32_t bi = 0u; bi < k; ++bi) {
                memset(unit_msg, 0, kb);
                memset(unit_cw, 0, sizeof(unit_cw));
                unit_msg[bi >> 3u] = static_cast<uint8_t>(1u << (bi & 7u));
                CHECK(bobcat_encode(n, k, unit_msg, unit_cw) == BOBCAT_OK);
                uint64_t r0 = 0ULL, r1 = 0ULL;
                memcpy(&r0, unit_cw, 8u);
                memcpy(&r1, unit_cw + 8u, 8u);
                gen_rows[bi][0] = r0;
                gen_rows[bi][1] = r1;
            }
            CHECK(gf2_rank_96(static_cast<int>(k), gen_rows) == static_cast<int>(k));

            // Verify E(g_a) equals XOR superposition of basis rows!
            uint64_t sup0 = 0ULL, sup1 = 0ULL;
            for (uint32_t bi = 0u; bi < k; ++bi) {
                if ((g_a[bi >> 3u] >> (bi & 7u)) & 1u) {
                    sup0 ^= gen_rows[bi][0];
                    sup1 ^= gen_rows[bi][1];
                }
            }
            uint8_t sup_bytes[16] = {};
            memcpy(sup_bytes, &sup0, 8u);
            memcpy(sup_bytes + 8u, &sup1, 8u);
            CHECK(memcmp(sup_bytes, g_ca, nb) == 0);

            // Noiseless round-trip across ALL 4 efforts inside 32 KiB L1
            ExactExpected vctx{g_a, kb};
            for (int ei = 0; ei < 4; ++ei) {
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.effort = kAllEfforts[ei];
                opts.verify_cb = &verify_exact_cb;
                opts.verify_ctx = &vctx;
                CHECK(bobcat_scratch_bytes(n, k, opts.effort, 0u) == ((k==1 || k+1>=n)?8192u:32768u));
                memset(g_out, 0xCC, kb);
                bobcat_diag_t diag{};
                CHECK(bobcat_decode_hard(n, k, g_ca, &opts, g_ws_l1, 32768u, g_out, &diag) == BOBCAT_OK);
                CHECK(memcmp(g_out, g_a, kb) == 0);
                CHECK((diag.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) != 0u);
                CHECK(diag.verify_calls == 1u);
            }
        }
    }
    CHECK(pair_count == 4465u);
    printf("  [OK] All %u short (2 <= K < N <= 96) eBCH-BMA pairs: rank==K, linearity & 4-effort round-trip\n",
           pair_count);
}

static void test_medium_and_degenerate_shapes() {
    struct Pair { uint32_t n; uint32_t k; int flip_bits; };
    static constexpr Pair kGrid[] = {
        // Identity K == N
        {1u, 1u, 0}, {7u, 7u, 0}, {97u, 97u, 0}, {513u, 513u, 0}, {1024u, 1024u, 0},
        // Repetition K == 1
        {2u, 1u, 0}, {15u, 1u, 3}, {97u, 1u, 20}, {512u, 1u, 120}, {1024u, 1u, 240},
        // Wagner SPC K == N - 1
        {97u, 96u, 1}, {128u, 127u, 1}, {257u, 256u, 1}, {512u, 511u, 1}, {1024u, 1023u, 1},
        // Extreme low-rate repetition (K < ceil(N/8), n > 8*t)
        {128u, 3u, 12}, {256u, 4u, 24}, {512u, 12u, 40}, {1024u, 20u, 80},

        {97u, 13u, 6}, {97u, 48u, 4}, {97u, 84u, 1},
        {128u, 16u, 10}, {128u, 32u, 8}, {128u, 64u, 4}, {128u, 96u, 2}, {128u, 112u, 1},
        {150u, 73u, 4}, {192u, 96u, 5}, {192u, 144u, 2}, {192u, 168u, 1},
        {256u, 32u, 16}, {256u, 64u, 12}, {256u, 128u, 6}, {256u, 184u, 3}, {256u, 192u, 3}, {256u, 224u, 1},
        {333u, 177u, 5},
        {512u, 64u, 24}, {512u, 128u, 16}, {512u, 256u, 10}, {512u, 376u, 4}, {512u, 384u, 4}, {512u, 448u, 2},
        {768u, 384u, 10}, {768u, 576u, 4}, {777u, 555u, 4},
        {1023u, 511u, 10},
        {1024u, 128u, 32}, {1024u, 256u, 20}, {1024u, 512u, 12}, {1024u, 768u, 5}, {1024u, 896u, 2},
        // Extreme high-rate (K > floor(7N/8) and 897 <= K <= 1022)
        {128u, 118u, 1}, {256u, 240u, 1}, {512u, 480u, 1},
        {900u, 897u, 1}, {960u, 900u, 2}, {1024u, 900u, 2}, {1024u, 960u, 2}, {1024u, 1022u, 1},
    };

    uint32_t rng = 0x517CC1B7u;
    for (size_t gi = 0u; gi < sizeof(kGrid) / sizeof(kGrid[0]); ++gi) {
        const uint32_t n = kGrid[gi].n;
        const uint32_t k = kGrid[gi].k;
        verify_linearity_and_pad_hygiene(rng, n, k);

        const size_t kb = bobcat_packed_bytes(k);
        for (uint32_t i = 0u; i < n; ++i) {
            const uint8_t bit = static_cast<uint8_t>((g_ca[i >> 3u] >> (i & 7u)) & 1u);
            g_llr[i] = (bit != 0u) ? static_cast<int8_t>(-22) : static_cast<int8_t>(22);
        }
        // Inject deterministic weak/inverted LLRs within error-correction capability
        for (int f = 0; f < kGrid[gi].flip_bits; ++f) {
            const uint32_t pos = (static_cast<uint32_t>(f) * 73u + 11u) % n;
            g_llr[pos] = static_cast<int8_t>(-g_llr[pos] / 2);
        }

        ExactExpected vctx{g_a, kb};
        for (int ram = 0; ram < 2; ++ram) {
            const uint32_t flags = (ram == 1) ? BOBCAT_FLAG_LOW_RAM_32K : 0u;
            void *ws = (ram == 1) ? static_cast<void *>(g_ws_l1) : static_cast<void *>(g_ws_l2);
            for (int ei = 0; ei < 4; ++ei) {
                bobcat_decode_opts_t opts = bobcat_decode_opts_default();
                opts.effort = kAllEfforts[ei];
                opts.flags = flags;
                opts.verify_cb = &verify_exact_cb;
                opts.verify_ctx = &vctx;
                const size_t req = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
                CHECK(req == fec_test::scratch(n, k, opts.effort, opts.flags));
                if (ram == 1) CHECK(req == ((k==1 || k+1>=n)?8192u:32768u));

                memset(g_out, 0xEE, kb);
                bobcat_diag_t diag{};
                CHECK(bobcat_decode_soft(n, k, g_llr, &opts, ws, req, g_out, &diag) == BOBCAT_OK);
                CHECK(memcmp(g_out, g_a, kb) == 0);
                if ((k & 7u) != 0u) {
                    CHECK((g_out[kb - 1u] & static_cast<uint8_t>(~tail_mask(k))) == 0u);
                }
            }
        }
    }
    printf("  [OK] %zu TBCC + extreme-rate + SPC + Rep + Identity shapes verified (L2 & L1 32K, 4 efforts)\n",
           sizeof(kGrid) / sizeof(kGrid[0]));
}

static void test_large_frame_recovery() {
    struct LargeShape { uint32_t n; uint32_t k; uint32_t injected_errors; };
    static constexpr LargeShape kLarge[] = {
        {1025u,  512u,   2u},
        {2048u,  1024u,  2u},
        {4096u,  3072u,  4u},
        {12000u, 8000u,  12u},
        {32768u, 16384u, 32u},
        {65536u, 32768u, 64u},
        {65536u, 1u,     64u},
        {65536u, 65536u, 1u},
    };

    uint32_t rng = 0x243F6A88u;
    for (size_t li = 0u; li < sizeof(kLarge) / sizeof(kLarge[0]); ++li) {
        const uint32_t n = kLarge[li].n;
        const uint32_t k = kLarge[li].k;
        verify_linearity_and_pad_hygiene(rng, n, k);

        const size_t req_l2 = bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, 0u);
        const size_t req_l1 = bobcat_scratch_bytes(n, k, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_LOW_RAM_32K);
        CHECK(req_l2 <= 524288u);
        CHECK(req_l1 == ((k==1 || k+1>=n)?8192u:32768u));

        const size_t kb = bobcat_packed_bytes(k);
        for (uint32_t i = 0u; i < n; ++i) {
            const uint8_t bit = static_cast<uint8_t>((g_ca[i >> 3u] >> (i & 7u)) & 1u);
            g_llr[i] = (bit != 0u) ? static_cast<int8_t>(-20) : static_cast<int8_t>(20);
        }
        if (k < n && k > 1u) {
            // Scatter sign errors 1,009 positions apart.
            for (uint32_t sb = 0u; sb < kLarge[li].injected_errors; ++sb) {
                const uint32_t pos = (sb * 1009u + 7u) % n;
                g_llr[pos] = static_cast<int8_t>(-g_llr[pos]);
            }
        }

        ExactExpected vctx{g_a, kb};
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = &verify_exact_cb;
        opts.verify_ctx = &vctx;
        bobcat_diag_t diag{};
        memset(g_out, 0xAA, kb);
        CHECK(bobcat_decode_soft(n, k, g_llr, &opts, g_ws_l1, 32768u, g_out, &diag) == BOBCAT_OK);
        CHECK(memcmp(g_out, g_a, kb) == 0);
        if (k < n && k > 1u) {
            CHECK(diag.subblocks == 1u);
            CHECK(diag.subblocks_verified == 1u);
        }
    }

    // The first hard word is valid but the verifier rejects it. The
    // nearest competing message differs at one input coordinate.
    {
        const uint32_t n = 2048u;
        const uint32_t k = 3u;
        uint8_t msg[1] = {0x04u}, other[1] = {0x05u};
        uint8_t cw[256] = {}, alternate[256] = {};
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        CHECK(bobcat_encode(n, k, other, alternate) == BOBCAT_OK);
        for (uint32_t i = 0u; i < n; ++i) {
            const unsigned b = (alternate[i / 8] >> (i % 8)) & 1u;
            const int q = b == ((cw[i / 8] >> (i % 8)) & 1u) ? 24 : 1;
            g_llr[i] = static_cast<int8_t>(b ? -q : q);
        }
        ExactExpected vctx{msg, 1u};
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.verify_cb = &verify_exact_cb;
        opts.verify_ctx = &vctx;
        bobcat_diag_t diag{};
        uint8_t dec[1] = {0x7Fu};
        CHECK(bobcat_decode_soft(n, k, g_llr, &opts, g_ws_l2, 524288u, dec, &diag) == BOBCAT_OK);
        CHECK(dec[0] == msg[0]);
        CHECK(diag.subblocks == 1u);
        CHECK(diag.verify_calls == 2u);
    }

    printf("  [OK] Long-frame linearity, 32 KiB decoding and verifier escalation\n");
}

} // namespace

int main() {
    printf("Running test_fec_domain_linearity...\n");
    test_exhaustive_4465_short_ebch_pairs();
    test_medium_and_degenerate_shapes();
    test_large_frame_recovery();
    printf("PASS: test_fec_domain_linearity\n");
    return 0;
}
