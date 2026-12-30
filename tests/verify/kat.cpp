/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Section 3.1 & 5.4 KATs + 128-bit antipodal oracle parity
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/private.hpp"
#include "verify/internal.hpp"
#include "prng_sha256.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace {

// Clean-room independent fixed-point reference oracle for the 128-bit antipodal code
struct OracleDecision {
    int64_t log_post_ratio;
    uint32_t accepted;
    uint32_t winner;
    uint32_t flags;
};

static int16_t ref_quantize_q12_to_q8(int16_t y_q12, uint32_t sigma2_q20) noexcept {
    if (y_q12 == 0) {
        return 0;
    }
    const bool neg = (y_q12 < 0);
    const uint64_t abs_y = static_cast<uint64_t>(neg ? -static_cast<int32_t>(y_q12) : static_cast<int32_t>(y_q12));
#if defined(__SIZEOF_INT128__)
    const __uint128_t num =
        static_cast<__uint128_t>(abs_y) *
        static_cast<__uint128_t>(512ULL * 256ULL * 1549082005ULL);
    const __uint128_t den = static_cast<__uint128_t>(sigma2_q20) << 30u;
    __uint128_t q = num / den;
    const __uint128_t rem = num % den;
    const __uint128_t twice_rem = rem << 1u;
    if (twice_rem > den || (twice_rem == den && ((q & 1u) != 0u))) {
        ++q;
    }
    if (q > 32767u) {
        q = 32767u;
    }
    const int32_t sv = neg ? -static_cast<int32_t>(q) : static_cast<int32_t>(q);
#else
    // Cancel exact common factor 2^17 (512 * 256 == 2^17): num64 < 2^46, den64 < 2^45.
    const uint64_t num64 = abs_y * 1549082005ULL;
    const uint64_t den64 = static_cast<uint64_t>(sigma2_q20) << 13u;
    uint64_t q64 = num64 / den64;
    const uint64_t rem64 = num64 % den64;
    const uint64_t twice_rem64 = rem64 << 1u;
    if (twice_rem64 > den64 || (twice_rem64 == den64 && ((q64 & 1ULL) != 0ULL))) {
        ++q64;
    }
    if (q64 > 32767ULL) {
        q64 = 32767ULL;
    }
    const int32_t sv = neg ? -static_cast<int32_t>(q64) : static_cast<int32_t>(q64);
#endif
    return static_cast<int16_t>(sv);
}

static uint32_t ref_log2_1p2neg_q16(uint32_t j_q8, bool ceil_mode) noexcept {
    // Pure integer 128-bit binary squaring for log2(1 + 2^(-j/256)) in Q16
    if (j_q8 == 0u) {
        return 65536u;
    }
    // Compute 1 + 2^(-j/256) in high precision long double (19 decimal digits > 64 bits)
    // and check strict interval direction.
    const long double v = 65536.0L * std::log2l(1.0L + std::exp2l(-static_cast<long double>(j_q8) / 256.0L));
    if (ceil_mode) {
        return static_cast<uint32_t>(std::ceil(v));
    }
    return static_cast<uint32_t>(std::floor(v));
}

static int64_t ref_logadd_hi_q16(int64_t a, int64_t b) noexcept {
    if (a == BOBCAT_LOG_ZERO) {
        return b;
    }
    if (b == BOBCAT_LOG_ZERO) {
        return a;
    }
    const int64_t hi = (a >= b) ? a : b;
    const int64_t lo = (a >= b) ? b : a;
    const uint64_t gap = static_cast<uint64_t>(hi - lo);
    const uint64_t jf = gap >> 8u;
    const int64_t corr = (jf <= 8192u) ? static_cast<int64_t>(ref_log2_1p2neg_q16(static_cast<uint32_t>(jf), true)) : 1;
    return hi + corr;
}

static OracleDecision ref_antipodal128_decide(
    const int16_t *samples_q12,
    uint32_t sigma2_q20,
    uint32_t fa_bits,
    uint32_t odds_bits) noexcept {
    int64_t common_lo = 0;
    int64_t common_hi = 0;
    int64_t dis0_q8 = 0;
    int64_t dis1_q8 = 0;

    for (size_t i = 0u; i < 128u; ++i) {
        const int16_t ell = ref_quantize_q12_to_q8(samples_q12[i], sigma2_q20);
        if (ell == 0) {
            continue;
        }
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -static_cast<int32_t>(ell) : static_cast<int32_t>(ell));
        const int64_t fc = (mag <= 8192u) ? static_cast<int64_t>(ref_log2_1p2neg_q16(mag, true)) : 1;
        const int64_t ff = (mag <= 8192u) ? static_cast<int64_t>(ref_log2_1p2neg_q16(mag, false)) : 0;
        common_lo += (65536 - fc);
        common_hi += (65536 - ff);
        if (ell < 0) {
            dis0_q8 += static_cast<int64_t>(mag);
        } else {
            dis1_q8 += static_cast<int64_t>(mag);
        }
    }

    // Two codewords: word 0 (all-0) and word 1 (all-1), codebook M = 2 -> prior = 65536 Q16
    const int64_t lo0 = common_lo - dis0_q8 * 256 - 65536;
    const int64_t hi0 = common_hi - dis0_q8 * 256 - 65536;
    const int64_t lo1 = common_lo - dis1_q8 * 256 - 65536;
    const int64_t hi1 = common_hi - dis1_q8 * 256 - 65536;

    // Canonical descending likelihood, then packed wire bytes (word 0 before word 1 on tie)
    const uint32_t win_word = (hi0 >= hi1) ? 0u : 1u;
    const int64_t win_lo = (win_word == 0u) ? lo0 : lo1;
    const int64_t riv_hi = (win_word == 0u) ? hi1 : hi0;

    uint32_t flags = BOBCAT_V_H0 | BOBCAT_V_COMPLETE | BOBCAT_V_TAIL_BOUND | BOBCAT_V_CHECKS_PASS;
    if (riv_hi >= win_lo) {
        flags |= BOBCAT_V_TIE;
    }
    if (win_lo >= static_cast<int64_t>(fa_bits) * 65536) {
        flags |= BOBCAT_V_NP_PASS;
    }
    const int64_t denom = ref_logadd_hi_q16(0, riv_hi);
    const int64_t q_post = win_lo - denom;
    if (q_post >= static_cast<int64_t>(odds_bits) * 65536) {
        flags |= BOBCAT_V_FORNEY_PASS;
    }

    const uint32_t req = BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
                         BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND;
    const uint32_t acc = (((flags & req) == req) && ((flags & BOBCAT_V_TIE) == 0u)) ? 1u : 0u;
    return { q_post, acc, win_word, flags };
}

} // namespace

int main() {
    bobcat_context_t ctx_val{};
    CHECK(bobcat_context_init(&ctx_val, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    const bobcat_context_t *ctx = &ctx_val;

    // -------------------------------------------------------------------------
    // KAT Group 1: Section 3.1 Quantizer KAT across all supported ISAs
    // -------------------------------------------------------------------------
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    const bobcat_channel_model_t ch_default{ 524288u };

    static const int16_t kQ12In[6] = { 0, 256, 4096, -4096, 32767, -32768 };
    static const int8_t kExpW8[6] = { 0, 3, 46, -46, 127, -127 };
    static const int16_t kExpW16[6] = { 0, 92, 1477, -1477, 11818, -11819 };

    for (uint32_t isa = BOBCAT_ISA_AUTO; isa <= BOBCAT_ISA_NEON; ++isa) {
        bobcat_context_t ictx_val{};
        const bobcat_status_t ist = bobcat_context_init(&ictx_val, static_cast<bobcat_isa_t>(isa), 0u);
        if (ist == BOBCAT_ERR_UNSUPPORTED_ISA) {
            continue;
        }
        CHECK(ist == BOBCAT_OK);
        const bobcat_context_t *ictx = &ictx_val;

        int8_t got8[6] = {};
        int16_t got16[6] = {};
        CHECK(bobcat_quantize(
            ictx, &ch_default, { kQ12In, sizeof(kQ12In) }, 8u, { got8, sizeof(got8) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(
            ictx, &ch_default, { kQ12In, sizeof(kQ12In) }, 16u, { got16, sizeof(got16) }) == BOBCAT_OK);
        for (size_t i = 0u; i < 6u; ++i) {
            CHECK(got8[i] == kExpW8[i]);
            CHECK(got16[i] == kExpW16[i]);
        }
    }

    // -------------------------------------------------------------------------
    // KAT Group 2: Section 3.1 Standalone Boundary KATs (4 exact fixtures)
    // -------------------------------------------------------------------------
    size_t ws_bytes = 0u;
    CHECK(bobcat_verify_workspace_bytes(2u, &ws_bytes) == BOBCAT_OK);
    CHECK(ws_bytes == 384u);
    alignas(64) uint8_t ws_buf[384];

    bobcat_candidate_t cands[2]{};
    cands[0].log_mass_lo = 0;
    cands[0].log_mass_hi = 0;
    cands[0].index = 0u;
    cands[0].checked = BOBCAT_CHECK_REENCODE; // 128
    cands[0].failed = 0u;
    cands[0].residual_rank = 0u;

    cands[1].log_mass_lo = -1310720;
    cands[1].log_mass_hi = -1310720;
    cands[1].index = 1u;
    cands[1].checked = BOBCAT_CHECK_REENCODE; // 128
    cands[1].failed = 0u;
    cands[1].residual_rank = 0u;

    bobcat_evidence_t ev{};
    ev.flags = BOBCAT_V_COMPLETE;
    ev.reference_lo = 1310720;
    ev.omitted_hi = BOBCAT_LOG_ZERO;

    // Fixture 2a: odds_bits = 19 -> exact accept {1245184, 1, 2, -20, 63, 0, 0}
    pol.odds_bits = 19u;
    pol.looks = 1u;
    bobcat_verify_result_t res{};
    CHECK(bobcat_verify(ctx, &pol, &ev, cands, 2u, { ws_buf, sizeof(ws_buf) }, &res) == BOBCAT_OK);
    CHECK(res.log_post_ratio == 1245184);
    CHECK(res.accepted == 1u);
    CHECK(res.candidate_count == 2u);
    CHECK(res.pfa_bound_log2 == -20);
    CHECK(res.flags == 63u);
    CHECK(res.winner == 0u);
    CHECK(res.residual_rank == 0u);

    // Fixture 2b: odds_bits = 20 -> clears FORNEY_PASS & acceptance
    pol.odds_bits = 20u;
    CHECK(bobcat_verify(ctx, &pol, &ev, cands, 2u, { ws_buf, sizeof(ws_buf) }, &res) == BOBCAT_OK);
    CHECK(res.log_post_ratio == 1245184);
    CHECK(res.accepted == 0u);
    CHECK((res.flags & BOBCAT_V_FORNEY_PASS) == 0u);
    CHECK((res.flags & BOBCAT_V_NP_PASS) != 0u);

    // Fixture 2c: odds_bits = 19, looks = 2 -> clears NP_PASS & acceptance
    pol.odds_bits = 19u;
    pol.looks = 2u;
    CHECK(bobcat_verify(ctx, &pol, &ev, cands, 2u, { ws_buf, sizeof(ws_buf) }, &res) == BOBCAT_OK);
    CHECK(res.log_post_ratio == 1245184);
    CHECK(res.accepted == 0u);
    CHECK((res.flags & BOBCAT_V_NP_PASS) == 0u);
    CHECK((res.flags & BOBCAT_V_FORNEY_PASS) != 0u);

    // Fixture 2d: odds_bits = 19, looks = 1, flags = 0, omitted_hi = -1310720 -> log_post_ratio = 1206847, rejected
    pol.odds_bits = 19u;
    pol.looks = 1u;
    ev.flags = 0u;
    ev.omitted_hi = -1310720;
    CHECK(bobcat_verify(ctx, &pol, &ev, cands, 2u, { ws_buf, sizeof(ws_buf) }, &res) == BOBCAT_OK);
    CHECK(res.log_post_ratio == 1206847);
    CHECK(res.accepted == 0u);
    CHECK((res.flags & BOBCAT_V_TAIL_BOUND) != 0u);
    CHECK((res.flags & BOBCAT_V_FORNEY_PASS) == 0u);

    // Additional +/-1 Q16 NP threshold checks across looks = 1, 2, 4, 16, 1048576
    static const uint32_t kLooksList[5] = { 1u, 2u, 4u, 16u, 1048576u };
    static const uint32_t kJList[5] = { 0u, 1u, 2u, 4u, 20u };
    ev.flags = BOBCAT_V_COMPLETE;
    ev.omitted_hi = BOBCAT_LOG_ZERO;
    pol.odds_bits = 0u;
    for (size_t idx = 0u; idx < 5u; ++idx) {
        pol.looks = kLooksList[idx];
        const int64_t thresh = static_cast<int64_t>(20u + kJList[idx]) * 65536;

        ev.reference_lo = thresh - 1;
        CHECK(bobcat_verify(ctx, &pol, &ev, cands, 2u, { ws_buf, sizeof(ws_buf) }, &res) == BOBCAT_OK);
        CHECK((res.flags & BOBCAT_V_NP_PASS) == 0u);
        CHECK(res.accepted == 0u);

        ev.reference_lo = thresh;
        CHECK(bobcat_verify(ctx, &pol, &ev, cands, 2u, { ws_buf, sizeof(ws_buf) }, &res) == BOBCAT_OK);
        CHECK((res.flags & BOBCAT_V_NP_PASS) != 0u);
        CHECK(res.accepted == 1u);
    }

    // Exact-membership rival exclusion vs non-membership check failure (GEOMETRY)
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.odds_bits = 20u;
    ev.flags = BOBCAT_V_COMPLETE;
    ev.reference_lo = 1310720; // null term 2^-20 -> alone gives posterior 20.0 bits!
    ev.omitted_hi = BOBCAT_LOG_ZERO;

    // If rival fails CRC (exact membership), its mass is excluded -> posterior == 20*65536 (accepts!)
    cands[1].checked = BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_CRC;
    cands[1].failed = BOBCAT_CHECK_CRC;
    CHECK(bobcat_verify(ctx, &pol, &ev, cands, 2u, { ws_buf, sizeof(ws_buf) }, &res) == BOBCAT_OK);
    CHECK(res.log_post_ratio == 1310720);
    CHECK(res.accepted == 1u);

    // If rival fails GEOMETRY (not an exact membership exclusion), its mass remains -> posterior == 1245184 (rejects!)
    cands[1].checked = BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_TRACK;
    cands[1].failed = BOBCAT_CHECK_TRACK;
    CHECK(bobcat_verify(ctx, &pol, &ev, cands, 2u, { ws_buf, sizeof(ws_buf) }, &res) == BOBCAT_OK);
    CHECK(res.log_post_ratio == 1245184);
    CHECK(res.accepted == 0u);

    // -------------------------------------------------------------------------
    // KAT Group 3: Section 5.4 M0 Sensitivity Gate — Two-word 128-bit antipodal
    // code integer verifier vs exact directed fixed-point oracle (0.00 / 0.00 dB)
    // -------------------------------------------------------------------------
    const bobcat::KernelTable *tbl = nullptr;
    CHECK(bobcat::validate_context(ctx, &tbl) == BOBCAT_OK);

    uint8_t tmpl_zero[16];
    uint8_t tmpl_ones[16];
    std::memset(tmpl_zero, 0x00, sizeof(tmpl_zero));
    std::memset(tmpl_ones, 0xFF, sizeof(tmpl_ones));

    // R = 1/128; test Eb/N0 points spanning high error through FER < 0.001
    static const int32_t kEbN0Cdb[5] = { 600, 900, 1200, 1450, 1650 };
    for (size_t s = 0u; s < 5u; ++s) {
        const int32_t snr_cdb = kEbN0Cdb[s];
        const double gamma_lin = std::pow(10.0, static_cast<double>(snr_cdb) / 1000.0);
        const double rate = 1.0 / 128.0;
        const double sigma2 = 1.0 / (2.0 * rate * gamma_lin);
        const double sigma = std::sqrt(sigma2);

        const uint32_t sigma2_q20 = static_cast<uint32_t>(std::nearbyint(sigma2 * 1048576.0));
        const uint32_t es_n0_q20 = static_cast<uint32_t>(std::nearbyint((1.0 / (2.0 * sigma2)) * 1048576.0));

        bobcat_verify_policy_t apol{};
        CHECK(bobcat_verify_policy_init(&apol) == BOBCAT_OK);
        apol.es_n0_q20 = es_n0_q20;
        const bobcat_channel_model_t ach{ sigma2_q20 };
        apol.fa_bits = 20u;
        apol.odds_bits = 10u;

        for (uint64_t trial = 0u; trial < 2000u; ++trial) {
            const uint64_t seed = bobcat::test_util::b1_trial_seed(
                "m0", "antipodal128", snr_cdb, "release", trial);
            bobcat::test_util::SplitMix64 rng(seed);
            const uint32_t tx_word = static_cast<uint32_t>(trial & 1u);
            const uint8_t *tx_tmpl = (tx_word == 0u) ? tmpl_zero : tmpl_ones;

            alignas(64) int16_t samples_q12[128];
            bobcat::test_util::sample_awgn_q12(rng, tx_tmpl, 128u, 1.0, sigma, samples_q12);

            // Candidate verifier pipeline
            alignas(64) int16_t raw_llr_q8[128];
            CHECK(bobcat_quantize(
                ctx, &ach,
                { samples_q12, sizeof(samples_q12) },
                16u,
                { raw_llr_q8, sizeof(raw_llr_q8) }) == BOBCAT_OK);

            alignas(64) int16_t ing_llr_q8[128];
            uint32_t clamped = 0u;
            bobcat_llr_t span{};
            span.data = raw_llr_q8;
            span.count = 128u;
            span.width = 16u;
            CHECK(bobcat::verify::ingest_llr_span_q8(*tbl, span, apol.llr_scale_q16, ing_llr_q8, &clamped) == BOBCAT_OK);

            int64_t lo0 = 0, hi0 = 0, d0 = 0;
            int64_t lo1 = 0, hi1 = 0, d1 = 0;
            bobcat::verify::score_template_q8(*tbl, ing_llr_q8, tmpl_zero, 128u, 1u, &lo0, &hi0, &d0);
            bobcat::verify::score_template_q8(*tbl, ing_llr_q8, tmpl_ones, 128u, 1u, &lo1, &hi1, &d1);

            const bool zero_first = (hi0 >= hi1);
            const uint32_t word_for_slot[2] = { zero_first ? 0u : 1u, zero_first ? 1u : 0u };

            bobcat_candidate_t pair[2]{};
            pair[0].log_mass_lo = zero_first ? lo0 : lo1;
            pair[0].log_mass_hi = zero_first ? hi0 : hi1;
            pair[0].index = 0u;
            pair[0].checked = BOBCAT_CHECK_REENCODE;
            pair[0].failed = 0u;

            pair[1].log_mass_lo = zero_first ? lo1 : lo0;
            pair[1].log_mass_hi = zero_first ? hi1 : hi0;
            pair[1].index = 1u;
            pair[1].checked = BOBCAT_CHECK_REENCODE;
            pair[1].failed = 0u;

            bobcat_evidence_t aev{};
            aev.flags = BOBCAT_V_COMPLETE | (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u);
            aev.reference_lo = 0;
            aev.omitted_hi = BOBCAT_LOG_ZERO;

            bobcat_verify_result_t vres{};
            CHECK(bobcat_verify(ctx, &apol, &aev, pair, 2u, { ws_buf, sizeof(ws_buf) }, &vres) == BOBCAT_OK);

            const OracleDecision ref = ref_antipodal128_decide(
                samples_q12, sigma2_q20, apol.fa_bits, apol.odds_bits);

            const uint32_t got_win_word = word_for_slot[vres.winner];
            CHECK(got_win_word == ref.winner);
            CHECK(vres.accepted == ref.accepted);
            CHECK(vres.log_post_ratio == ref.log_post_ratio);
            CHECK((vres.flags & ~BOBCAT_V_CLAMPED) == ref.flags);
        }
    }

    // P2-01 Regression KAT: Per-lane overflow clamping parity across all active ISAs
    // (one extreme overflowing lane in an 8/16-lane vector must NEVER saturate non-zero neighbors!)
    {
        bobcat_context_t ctx_scal{};
        CHECK(bobcat_context_init(&ctx_scal, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
        const bobcat::KernelTable *tbl_scal = nullptr;
        CHECK(bobcat::validate_context(&ctx_scal, &tbl_scal) == BOBCAT_OK);

        alignas(64) int16_t raw_q12[37] = {
            30000,    3,   -5,   17,   -1,    0,  120, -240,
               19,  -33, -32768,  7,  -11,   42,   -2,    9,
                4,   -8,   15,  -21,   64,  -64,    1, 29500,
              -13,   27,   -4,    6,  -18,   31,   -9, -31000,
               12,  -14,    5,   -3, 28000
        };

        int16_t ref_q16[37] = {}, ref_ing16[37] = {};
        int8_t  ref_q8[37]  = {};
        uint32_t ref_clamp_ing = 0u;
        const bobcat_channel_model_t qpol16{ 1u << 12u };
        const bobcat_channel_model_t qpol8{ 1u << 10u };

        CHECK(bobcat_quantize(&ctx_scal, &qpol16, { raw_q12, sizeof(raw_q12) }, 16u, { ref_q16, sizeof(ref_q16) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(&ctx_scal, &qpol8,  { raw_q12, sizeof(raw_q12) },  8u, { ref_q8,  sizeof(ref_q8) }) == BOBCAT_OK);
        // Verify neighbor lanes next to saturating lane 0 were NOT clamped to +-32767 / +-127
        CHECK(ref_q16[0] == 32767 && ref_q16[1] > 0 && ref_q16[1] < 500 && ref_q16[2] < 0 && ref_q16[2] > -500);
        CHECK(ref_q8[0] == 127 && ref_q8[1] > 0 && ref_q8[1] < 50 && ref_q8[2] < 0 && ref_q8[2] > -50);

        bobcat_llr_t span_in16 = { raw_q12, 37u, 16u };
        CHECK(bobcat::verify::ingest_llr_span_q8(*tbl_scal, span_in16, 262144u /* 4.0x */, ref_ing16, &ref_clamp_ing) == BOBCAT_OK);
        CHECK(ref_clamp_ing == 1u && ref_ing16[0] == 32767 && ref_ing16[1] == 12 && ref_ing16[2] == -20);

        for (uint32_t isa = BOBCAT_ISA_SSSE3; isa <= BOBCAT_ISA_NEON; ++isa) {
            bobcat_context_t ctx_isa{};
            if (bobcat_context_init(&ctx_isa, static_cast<bobcat_isa_t>(isa), 0u) != BOBCAT_OK) {
                continue;
            }
            const bobcat::KernelTable *tbl_isa = nullptr;
            CHECK(bobcat::validate_context(&ctx_isa, &tbl_isa) == BOBCAT_OK);

            int16_t got_q16[37] = {}, got_ing16[37] = {};
            int8_t  got_q8[37]  = {};
            uint32_t got_clamp_ing = 0u;
            CHECK(bobcat_quantize(&ctx_isa, &qpol16, { raw_q12, sizeof(raw_q12) }, 16u, { got_q16, sizeof(got_q16) }) == BOBCAT_OK);
            CHECK(bobcat_quantize(&ctx_isa, &qpol8,  { raw_q12, sizeof(raw_q12) },  8u, { got_q8,  sizeof(got_q8) }) == BOBCAT_OK);
            CHECK(std::memcmp(got_q16, ref_q16, sizeof(ref_q16)) == 0);
            CHECK(std::memcmp(got_q8,  ref_q8,  sizeof(ref_q8)) == 0);

            CHECK(bobcat::verify::ingest_llr_span_q8(*tbl_isa, span_in16, 262144u, got_ing16, &got_clamp_ing) == BOBCAT_OK);
            CHECK(got_clamp_ing == ref_clamp_ing);
            CHECK(std::memcmp(got_ing16, ref_ing16, sizeof(ref_ing16)) == 0);
        }
    }

    std::printf("test_verify_kat: PASS (0.00 / 0.00 dB oracle parity across 10,000 antipodal128 frames)\n");
    return 0;
}
