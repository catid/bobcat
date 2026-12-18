/*
 * Bobcat (BOBCAT_1.0) — Outward-rounded Q16 log-add & TAIL_CELL enclosure tests
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/internal.hpp"
#include "prng_sha256.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

int main() {
    // 1. Verify NIST SHA-256 test vector ("abc") first 64 bits big-endian
    const uint64_t abc_seed = bobcat::test_util::sha256_first64_be("abc", 3u);
    CHECK(abc_seed == 0xba7816bf8f01cfeaULL);

    // 2. Verify all 8,193 kLogAddFloorQ16 / kLogAddCeilQ16 entries
    const uint32_t *fl_tbl = bobcat::verify::logadd_floor_table();
    const uint32_t *ce_tbl = bobcat::verify::logadd_ceil_table();
    CHECK(fl_tbl != nullptr);
    CHECK(ce_tbl != nullptr);

    CHECK(fl_tbl[0] == 65536u);
    CHECK(ce_tbl[0] == 65536u);
    CHECK(fl_tbl[256] == 38336u);
    CHECK(ce_tbl[256] == 38337u);
    CHECK(fl_tbl[8192] == 0u);
    CHECK(ce_tbl[8192] == 1u);

    for (uint32_t j = 0u; j <= 8192u; ++j) {
        CHECK(fl_tbl[j] <= ce_tbl[j]);
        CHECK(ce_tbl[j] - fl_tbl[j] <= 1u);
        if (j > 0u) {
            CHECK(fl_tbl[j] <= fl_tbl[j - 1u]);
            CHECK(ce_tbl[j] <= ce_tbl[j - 1u]);
        }

        const long double x = -static_cast<long double>(j) / 256.0L;
        const long double exact_q16 = 65536.0L * std::log2l(1.0L + std::exp2l(x));
        // Allow 1e-13L tolerance only for 80-bit/128-bit long double transcendental noise
        CHECK(static_cast<long double>(fl_tbl[j]) <= exact_q16 + 1.0e-12L);
        CHECK(static_cast<long double>(ce_tbl[j]) + 1.0e-12L >= exact_q16);
    }

    // 3. Verify logadd_lo_q16 / logadd_hi_q16 properties and tight interval brackets
    CHECK(bobcat::verify::logadd_lo_q16(BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO) == BOBCAT_LOG_ZERO);
    CHECK(bobcat::verify::logadd_hi_q16(BOBCAT_LOG_ZERO, BOBCAT_LOG_ZERO) == BOBCAT_LOG_ZERO);
    CHECK(bobcat::verify::logadd_lo_q16(123456, BOBCAT_LOG_ZERO) == 123456);
    CHECK(bobcat::verify::logadd_hi_q16(BOBCAT_LOG_ZERO, -654321) == -654321);

    // Equal arguments: log2(2^a + 2^a) == a + 1.0 exact (65536 Q16)
    for (int64_t a = -2097152; a <= 2097152; a += 13107) {
        CHECK(bobcat::verify::logadd_lo_q16(a, a) == a + 65536);
        CHECK(bobcat::verify::logadd_hi_q16(a, a) == a + 65536);
    }

    // Sweep gaps from 0 to past 8192 * 256 (= 2097152)
    static constexpr int64_t kAnchor = 1048576;
    for (int64_t gap = 0; gap <= 2300000; gap += 37) {
        const int64_t b = kAnchor - gap;
        const int64_t lo_ab = bobcat::verify::logadd_lo_q16(kAnchor, b);
        const int64_t lo_ba = bobcat::verify::logadd_lo_q16(b, kAnchor);
        const int64_t hi_ab = bobcat::verify::logadd_hi_q16(kAnchor, b);
        const int64_t hi_ba = bobcat::verify::logadd_hi_q16(b, kAnchor);

        CHECK(lo_ab == lo_ba);
        CHECK(hi_ab == hi_ba);
        CHECK(lo_ab <= hi_ab);
        CHECK(hi_ab - lo_ab <= 260);

        const long double diff_bits = -static_cast<long double>(gap) / 65536.0L;
        const long double exact_q16 =
            static_cast<long double>(kAnchor) + 65536.0L * std::log2l(1.0L + std::exp2l(diff_bits));
        CHECK(static_cast<long double>(lo_ab) <= exact_q16 + 1.0e-11L);
        CHECK(static_cast<long double>(hi_ab) + 1.0e-11L >= exact_q16);
    }

    // Beyond 32 bits gap (2097152 Q16), hi adds +1 Q16 LSB and lo adds +0
    CHECK(bobcat::verify::logadd_hi_q16(0, -3000000) == 1);
    CHECK(bobcat::verify::logadd_lo_q16(0, -3000000) == 0);

    // 4. Verify exact-match DecoderCellTag calibrated cell lookup and downward-rounded Q_cell enclosure
    const uint32_t models[2] = { BOBCAT_MODEL_SIGN, BOBCAT_MODEL_REFERENCE };

    for (size_t m = 0u; m < 2u; ++m) {
        const uint32_t cid = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::kVerifyStandaloneCellTag, models[m], 20u, 18u, 16u);
        CHECK(cid != 0u);

        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
        pol.model = models[m];
        pol.tail_mode = BOBCAT_TAIL_CELL;
        pol.calibration_id = cid;
        pol.fa_bits = 20u;
        pol.odds_bits = 18u;
        pol.looks = 16u;

        bobcat::verify::CalibratedCellInfo cell{};
        // Exact match succeeds
        CHECK(bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));

        // Wrong decoder_tag (cross-decoder reuse!) MUST fail closed
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::make_golay_short_cell_tag(1u, 1u), pol, &cell));

        // Unknown calibration ID fails closed
        pol.calibration_id = 0xdeadbeefu;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.calibration_id = cid;

        // Mismatched fa_bits in EITHER direction fails closed
        pol.fa_bits = 19u;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.fa_bits = 24u;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.fa_bits = 20u;

        // Mismatched odds_bits in EITHER direction fails closed
        pol.odds_bits = 17u;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.odds_bits = 19u;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.odds_bits = 18u;

        // Mismatched looks in EITHER direction fails closed
        pol.looks = 15u;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.looks = 17u;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.looks = 16u;

        // Mismatched model fails closed
        pol.model = (models[m] == BOBCAT_MODEL_SIGN) ? BOBCAT_MODEL_REFERENCE : BOBCAT_MODEL_SIGN;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.model = models[m];

        // BC-P0-05: Out-of-regime llr_scale_q16 fails closed
        pol.llr_scale_q16 = 1024u;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.llr_scale_q16 = 250000u;
        CHECK(!bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
        pol.llr_scale_q16 = 65536u;

        // BC-P0-04: Standalone BOBCAT_TAIL_CELL MUST reject singleton lists (count == 1)
        // and 2-candidate lists where all rivals failed deterministic checks (rivals_lse == LOG_ZERO)
        {
            bobcat_context_t vctx{};
            CHECK(bobcat_context_init(&vctx, sizeof(vctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
            alignas(64) uint8_t vws[1024];
            bobcat_candidate_t sc1[2] = {
                { 40LL * 65536LL, 40LL * 65536LL, 0u, BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_CRC, 0u, 16u },
                { 10LL * 65536LL, 10LL * 65536LL, 1u, BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_CRC, BOBCAT_CHECK_CRC, 16u }
            };
            bobcat_evidence_t sev{ sizeof(sev), BOBCAT_ABI_VERSION, 0u, 0u, BOBCAT_LOG_ZERO, 32LL * 65536LL };
            bobcat_verify_result_t svr{};
            CHECK(bobcat_verify(&vctx, &pol, &sev, sc1, 1u, { vws, sizeof(vws) }, &svr) == BOBCAT_OK);
            CHECK(svr.accepted == 0u && (svr.flags & BOBCAT_V_CALIBRATED) == 0u);
            CHECK(bobcat_verify(&vctx, &pol, &sev, sc1, 2u, { vws, sizeof(vws) }, &svr) == BOBCAT_OK);
            CHECK(svr.accepted == 0u && (svr.flags & BOBCAT_V_CALIBRATED) == 0u);
            sc1[1].failed = 0u;
            CHECK(bobcat_verify(&vctx, &pol, &sev, sc1, 2u, { vws, sizeof(vws) }, &svr) == BOBCAT_OK);
            CHECK(svr.accepted == 1u && (svr.flags & BOBCAT_V_CALIBRATED) != 0u);
        }

        CHECK(bobcat::verify::lookup_calibrated_cell(
            pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));

        static const uint32_t kFaSweep[5] = { 20u, 24u, 32u, 48u, 60u };
        static const int32_t kPriorSweep[6] = {
            0, 1, 12345, 65536, 131072 + 33333, 32 * 65536
        };

        for (size_t fi = 0u; fi < 5u; ++fi) {
            pol.fa_bits = kFaSweep[fi];
            for (size_t hi = 0u; hi < 6u; ++hi) {
                pol.log_h0_h1_q16 = kPriorSweep[hi];
                pol.odds_bits = 18u;
                pol.looks = 16u;

                int64_t q_cell_q16 = BOBCAT_LOG_ZERO;
                CHECK(bobcat::verify::compute_cell_posterior_q16(cell, pol, &q_cell_q16));

                const long double l_lo =
                    static_cast<long double>(cell.l_lo_q48) / std::exp2l(48.0L);
                const long double u_hi =
                    static_cast<long double>(cell.u_hi_q48) / std::exp2l(48.0L);
                const long double h_bits =
                    static_cast<long double>(pol.log_h0_h1_q16) / 65536.0L;
                const long double noise_term =
                    std::exp2l(h_bits - static_cast<long double>(pol.fa_bits));
                const long double exact_q16 =
                    65536.0L * std::log2l(((1.0L - u_hi) * l_lo) / (u_hi * l_lo + noise_term));
                const int64_t exact_floor = static_cast<int64_t>(std::floor(exact_q16));

                CHECK(q_cell_q16 <= exact_floor);
                CHECK(exact_floor - q_cell_q16 <= 2);
            }
        }
    }

    std::printf("test_verify_reference: PASS\n");
    return 0;
}
