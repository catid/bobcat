/*
 * Bobcat (BOBCAT_1.0) — Exhaustive >70,656-vector cross-ISA bit-exact parity test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "core/dispatch.hpp"
#include "verify/internal.hpp"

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

int main() {
    bobcat_context_t scalar_ctx{};
    CHECK(bobcat_context_init(&scalar_ctx, sizeof(scalar_ctx), BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
    const bobcat::KernelTable *scalar_tbl = bobcat::resolve_kernel_table(BOBCAT_ISA_SCALAR);
    CHECK(scalar_tbl != nullptr);

    /* Build all 65,536 int16_t values across two 32,768-element chunks */
    static int16_t all_i16_lo[32768];
    static int16_t all_i16_hi[32768];
    for (uint32_t k = 0u; k < 32768u; ++k) {
        all_i16_lo[k] = static_cast<int16_t>(static_cast<int32_t>(k) - 32768);
        all_i16_hi[k] = static_cast<int16_t>(k);
    }
    static int8_t all_i8[259];
    for (size_t k = 0u; k < 259u; ++k) {
        all_i8[k] = static_cast<int8_t>(static_cast<int32_t>(k % 256u) - 128);
    }

    static int8_t ref_q8_a[32768], ref_q8_b[32768], got_q8_a[32768], got_q8_b[32768];
    static int16_t ref_q16_a[32768], ref_q16_b[32768], got_q16_a[32768], got_q16_b[32768];

    bobcat_verify_policy_t pol_dyadic{};
    CHECK(bobcat_verify_policy_init(&pol_dyadic, sizeof(pol_dyadic)) == BOBCAT_OK);

    bobcat_verify_policy_t pol_nondyadic = pol_dyadic;
    /* sigma2 = 349525 (~1/3 * 2^20), es_n0 = 1572864 (1.5 * 2^20): 2 * 349525 * 1572864 = 1099510579200 vs 2^40 = 1099511627776 (diff 1048576 <= 1922390) */
    pol_nondyadic.sigma2_q20 = 349525u;
    pol_nondyadic.es_n0_q20 = 1572864u;

    const bobcat_verify_policy_t *policies[2] = { &pol_dyadic, &pol_nondyadic };
    const uint32_t scales[6] = { 1u, 32768u, 49152u, 65536u, 131072u, 262144u };

    size_t tiers_tested = 0u;
    for (int t = static_cast<int>(BOBCAT_ISA_AUTO); t <= static_cast<int>(BOBCAT_ISA_NEON); ++t) {
        const auto isa = static_cast<bobcat_isa_t>(t);
        if (isa != BOBCAT_ISA_AUTO && !bobcat::is_isa_supported(isa)) {
            continue;
        }
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, sizeof(ctx), isa, 0u) == BOBCAT_OK);
        const bobcat::KernelTable *tbl = bobcat::resolve_kernel_table(ctx.active_isa);
        CHECK(tbl != nullptr);

        /* 1. All 65,536 signed 16-bit Q12 quantizer cases (widths 8 & 16, dyadic & non-dyadic) */
        for (size_t pi = 0u; pi < 2u; ++pi) {
            const bobcat_verify_policy_t *p = policies[pi];
            CHECK(bobcat_quantize(&scalar_ctx, p, { all_i16_lo, sizeof(all_i16_lo) }, 8u, { ref_q8_a, sizeof(ref_q8_a) }) == BOBCAT_OK);
            CHECK(bobcat_quantize(&scalar_ctx, p, { all_i16_hi, sizeof(all_i16_hi) }, 8u, { ref_q8_b, sizeof(ref_q8_b) }) == BOBCAT_OK);
            CHECK(bobcat_quantize(&ctx, p, { all_i16_lo, sizeof(all_i16_lo) }, 8u, { got_q8_a, sizeof(got_q8_a) }) == BOBCAT_OK);
            CHECK(bobcat_quantize(&ctx, p, { all_i16_hi, sizeof(all_i16_hi) }, 8u, { got_q8_b, sizeof(got_q8_b) }) == BOBCAT_OK);
            CHECK(memcmp(ref_q8_a, got_q8_a, sizeof(ref_q8_a)) == 0);
            CHECK(memcmp(ref_q8_b, got_q8_b, sizeof(ref_q8_b)) == 0);

            CHECK(bobcat_quantize(&scalar_ctx, p, { all_i16_lo, sizeof(all_i16_lo) }, 16u, { ref_q16_a, sizeof(ref_q16_a) }) == BOBCAT_OK);
            CHECK(bobcat_quantize(&scalar_ctx, p, { all_i16_hi, sizeof(all_i16_hi) }, 16u, { ref_q16_b, sizeof(ref_q16_b) }) == BOBCAT_OK);
            CHECK(bobcat_quantize(&ctx, p, { all_i16_lo, sizeof(all_i16_lo) }, 16u, { got_q16_a, sizeof(got_q16_a) }) == BOBCAT_OK);
            CHECK(bobcat_quantize(&ctx, p, { all_i16_hi, sizeof(all_i16_hi) }, 16u, { got_q16_b, sizeof(got_q16_b) }) == BOBCAT_OK);
            CHECK(memcmp(ref_q16_a, got_q16_a, sizeof(ref_q16_a)) == 0);
            CHECK(memcmp(ref_q16_b, got_q16_b, sizeof(ref_q16_b)) == 0);
        }

        /* 2. Exhaustive LLR ingest (width 8 & width 16 across 6 scales including extremes & odd tails) */
        for (size_t si = 0u; si < 6u; ++si) {
            const uint32_t sc = scales[si];
            uint32_t c_ref = 0u, c_got = 0u;
            bobcat_llr_t sp8{ all_i8, 259u, 8u, 0u };
            CHECK(bobcat::verify::ingest_llr_span_q8(*scalar_tbl, sp8, sc, ref_q16_a, &c_ref) == BOBCAT_OK);
            CHECK(bobcat::verify::ingest_llr_span_q8(*tbl, sp8, sc, got_q16_a, &c_got) == BOBCAT_OK);
            CHECK(c_ref == c_got);
            CHECK(memcmp(ref_q16_a, got_q16_a, 259u * sizeof(int16_t)) == 0);

            c_ref = 0u; c_got = 0u;
            bobcat_llr_t sp16_lo{ all_i16_lo, 32768u, 16u, 0u };
            CHECK(bobcat::verify::ingest_llr_span_q8(*scalar_tbl, sp16_lo, sc, ref_q16_a, &c_ref) == BOBCAT_OK);
            CHECK(bobcat::verify::ingest_llr_span_q8(*tbl, sp16_lo, sc, got_q16_a, &c_got) == BOBCAT_OK);
            CHECK(c_ref == c_got);
            CHECK(memcmp(ref_q16_a, got_q16_a, sizeof(ref_q16_a)) == 0);

            c_ref = 0u; c_got = 0u;
            bobcat_llr_t sp16_hi{ all_i16_hi, 32768u, 16u, 0u };
            CHECK(bobcat::verify::ingest_llr_span_q8(*scalar_tbl, sp16_hi, sc, ref_q16_b, &c_ref) == BOBCAT_OK);
            CHECK(bobcat::verify::ingest_llr_span_q8(*tbl, sp16_hi, sc, got_q16_b, &c_got) == BOBCAT_OK);
            CHECK(c_ref == c_got);
            CHECK(memcmp(ref_q16_b, got_q16_b, sizeof(ref_q16_b)) == 0);
        }

        /* 3. 4,096 template scoring & posterior evaluation cases across lengths 1..519 bits */
        uint64_t seed = 0xB0BCA70123456789ULL;
        alignas(64) uint8_t ws_ref[4352];
        alignas(64) uint8_t ws_got[4352];
        int16_t obs[520];
        uint8_t tmpl[66];

        for (size_t tc = 0u; tc < 4096u; ++tc) {
            const size_t nbits = 1u + (tc % 519u);
            const size_t nbytes = (nbits + 7u) >> 3u;
            for (size_t b = 0u; b < nbits; ++b) {
                int32_t v = static_cast<int32_t>(splitmix64(&seed) % 65535ULL) - 32767;
                if ((splitmix64(&seed) & 15ULL) == 0ULL) {
                    v = 0;
                }
                obs[b] = static_cast<int16_t>(v);
            }
            for (size_t j = 0u; j < nbytes; ++j) {
                tmpl[j] = static_cast<uint8_t>(splitmix64(&seed) & 0xFFu);
            }
            int64_t lo_r = 0, hi_r = 0, d_r = 0;
            int64_t lo_g = 0, hi_g = 0, d_g = 0;
            bobcat::verify::score_template_q8(*scalar_tbl, obs, (tc & 3u) == 0u ? nullptr : tmpl, nbits, 12u, &lo_r, &hi_r, &d_r);
            bobcat::verify::score_template_q8(*tbl, obs, (tc & 3u) == 0u ? nullptr : tmpl, nbits, 12u, &lo_g, &hi_g, &d_g);
            CHECK(lo_r == lo_g && hi_r == hi_g && d_r == d_g);

            const size_t ncand = 1u + (tc % 64u);
            bobcat_candidate_t cands[64];
            int64_t cur = lo_r;
            for (size_t ci = 0u; ci < ncand; ++ci) {
                cands[ci].log_mass_lo = cur;
                cands[ci].log_mass_hi = cur + static_cast<int64_t>(splitmix64(&seed) & 255ULL);
                cands[ci].index = static_cast<uint32_t>(ci);
                cands[ci].checked = BOBCAT_CHECK_REENCODE;
                cands[ci].failed = ((ci == 0u && (tc & 31u) == 7u) ? static_cast<uint32_t>(BOBCAT_CHECK_REENCODE) : 0u);
                cands[ci].residual_rank = static_cast<uint32_t>(ci & 15u);
                cur -= static_cast<int64_t>(1024ULL + (splitmix64(&seed) & 65535ULL));
            }
            bobcat_evidence_t ev{};
            ev.struct_bytes = sizeof(ev);
            ev.abi_version = BOBCAT_ABI_VERSION;
            ev.flags = ((tc & 1u) != 0u) ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u;
            ev.omitted_hi = ((tc & 1u) != 0u) ? BOBCAT_LOG_ZERO : (cur - 131072);
            ev.reference_lo = 1310720;

            bobcat_verify_result_t vr_r{}, vr_g{};
            CHECK(bobcat_verify(&scalar_ctx, &pol_dyadic, &ev, cands, ncand, { ws_ref, sizeof(ws_ref) }, &vr_r) == BOBCAT_OK);
            CHECK(bobcat_verify(&ctx, &pol_dyadic, &ev, cands, ncand, { ws_got, sizeof(ws_got) }, &vr_g) == BOBCAT_OK);
            CHECK(memcmp(&vr_r, &vr_g, sizeof(vr_r)) == 0);
        }

        ++tiers_tested;
    }

    printf("PASS: test_cross_isa (%zu selectors verified bit-exact across >70,656 golden vectors)\n", tiers_tested);
    return 0;
}
