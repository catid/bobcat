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

    // 4. Verify lossless structural DecoderCellSpec lookup, R2-P0-01..03 regime invariants & Q_cell enclosure
    {
        // Global table audit across 100% of registered cells (R2-P0-02 & R2-P0-03)
        CHECK(bobcat::verify::kCalibratedCellCount == 161u);
        size_t above_0db_cells = 0u;
        for (size_t i = 0u; i < bobcat::verify::kCalibratedCellCount; ++i) {
            const auto &rec = bobcat::verify::kCalibratedCells[i];
            CHECK(rec.spec.family != bobcat::verify::kFamilyStandalone);
            CHECK(rec.spec.llr_widths == 0u);
            CHECK(rec.cal_ref_bits == rec.min_ref_bits);
            CHECK(rec.min_llr_scale_q16 == 65536u && rec.max_llr_scale_q16 == 65536u);
            CHECK(rec.min_np_excess_q16 > 0u);
            CHECK(rec.min_es_n0_q20 > 0u);
            if (rec.min_es_n0_q20 > 1048576u) ++above_0db_cells;
        }

        CHECK(above_0db_cells == 155u);

        // R2-P0-02: Standalone kVerifyStandaloneCellTag is forbidden in both registry & external bobcat_verify()
        CHECK(bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::kVerifyStandaloneCellTag, BOBCAT_MODEL_SIGN, 20u, 10u, 1u) == 0u);
        CHECK(bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::kVerifyStandaloneCellTag, BOBCAT_MODEL_REFERENCE, 20u, 18u, 16u) == 0u);

        // Test both BOBCAT_MODEL_SIGN (M17 Golay) and BOBCAT_MODEL_REFERENCE (Viterbi K=9 WAVA) real decoder cells
        const bobcat::verify::DecoderCellSpec specs[2] = {
            bobcat::verify::make_golay_short_cell_tag(BOBCAT_SHORT_M17, BOBCAT_SHORT_ML, 0u),
            bobcat::verify::make_viterbi_wava_cell_tag(7u, 32u, 0x4Fu, 0x6Du, 2u, BOBCAT_ZERO_TAIL, 0u, 1u, 1u, 1ULL, 0u)
        };
        const uint32_t models[2] = { BOBCAT_MODEL_SIGN, BOBCAT_MODEL_REFERENCE };

        for (size_t m = 0u; m < 2u; ++m) {
            const uint32_t cid = bobcat::verify::find_calibrated_cell_id(specs[m], models[m], 20u, 10u, 1u);
            CHECK(cid != 0u);

            bobcat_verify_policy_t pol{};
            CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
            pol.model = models[m];
            pol.tail_mode = BOBCAT_TAIL_CELL;
            pol.calibration_id = cid;
            pol.fa_bits = 20u;
            pol.odds_bits = 10u;
            pol.looks = 1u;

            bobcat::verify::CalibratedCellInfo cell{};
            // R3-P0-01: Unmodified default es_n0_q20 == 1048576u (0 dB) and es_n0_q20 == 0u MUST fail closed!
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.es_n0_q20 = 0u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            (void)bobcat::verify::bind_calibrated_cell_at_floor(specs[m], &pol);
            CHECK(pol.calibration_id == cid);
            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            // R3-P0-03: Non-Q8 8-bit data or reference width MUST fail closed!
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, bobcat::verify::with_llr_widths(specs[m], 8u, 16u), pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, bobcat::verify::with_llr_widths(specs[m], 16u, 8u), pol, &cell));

            // Standalone tag or cross-decoder tag MUST fail closed
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, bobcat::verify::kVerifyStandaloneCellTag, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, bobcat::verify::make_qr_header_cell_tag(BOBCAT_QR_FORMAT, 2u), pol, &cell));

            // Unknown calibration ID fails closed
            pol.calibration_id = 0xdeadbeefu;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.calibration_id = cid;

            // Mismatched fa_bits, odds_bits, looks, or model fails closed
            pol.fa_bits = 19u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.fa_bits = 24u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.fa_bits = 20u;

            pol.odds_bits = 8u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.odds_bits = 12u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.odds_bits = 10u;

            pol.looks = 2u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.looks = 1u;

            pol.model = (models[m] == BOBCAT_MODEL_SIGN) ? BOBCAT_MODEL_REFERENCE : BOBCAT_MODEL_SIGN;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.model = models[m];

            // R2-P0-03: Strict 1.0x calibrated llr_scale_q16 == 65536 (even +-1 Q16 off fails closed!)
            pol.llr_scale_q16 = 65535u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.llr_scale_q16 = 65537u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.llr_scale_q16 = 65536u;

            // R2-P0-03: Explicit es_n0_q20 below calibrated SNR floor fails closed
            pol.es_n0_q20 = cell.min_es_n0_q20 - 1u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.es_n0_q20 = 0u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.es_n0_q20 = 1048576u;
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            pol.es_n0_q20 = cell.min_es_n0_q20;
            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));

            // R2-P0-02: Standalone external bobcat_verify() MUST reject BOBCAT_TAIL_CELL with BOBCAT_ERR_CALIBRATION
            {
                bobcat_context_t vctx{};
                CHECK(bobcat_context_init(&vctx, sizeof(vctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
                alignas(64) uint8_t vws[4608];
                bobcat_candidate_t sc[2] = {
                    { 40LL * 65536LL, 40LL * 65536LL, 0u, BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_CRC, 0u, 16u },
                    { 10LL * 65536LL, 10LL * 65536LL, 1u, BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_CRC, 0u, 16u }
                };
                bobcat_evidence_t sev{ sizeof(sev), BOBCAT_ABI_VERSION, 0u, 0u, BOBCAT_LOG_ZERO, 32LL * 65536LL };
                bobcat_verify_result_t svr{};
                CHECK(bobcat_verify(&vctx, &pol, &sev, sc, 1u, { vws, sizeof(vws) }, &svr) == BOBCAT_ERR_CALIBRATION);
                CHECK(bobcat_verify(&vctx, &pol, &sev, sc, 2u, { vws, sizeof(vws) }, &svr) == BOBCAT_ERR_CALIBRATION);
            }

            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, specs[m], pol, &cell));
            static const uint32_t kFaSweep[5] = { 20u, 24u, 32u, 48u, 60u };
            static const int32_t kPriorSweep[6] = {
                0, 1, 12345, 65536, 131072 + 33333, 32 * 65536
            };
            for (size_t fi = 0u; fi < 5u; ++fi) {
                pol.fa_bits = kFaSweep[fi];
                for (size_t hi = 0u; hi < 6u; ++hi) {
                    pol.log_h0_h1_q16 = kPriorSweep[hi];
                    pol.odds_bits = 10u;
                    pol.looks = 1u;
                    int64_t q_cell_q16 = BOBCAT_LOG_ZERO;
                    CHECK(bobcat::verify::compute_cell_posterior_q16(cell, pol, &q_cell_q16));
                    const long double l_lo = static_cast<long double>(cell.l_lo_q48) / std::exp2l(48.0L);
                    const long double u_hi = static_cast<long double>(cell.u_hi_q48) / std::exp2l(48.0L);
                    const long double h_bits = static_cast<long double>(pol.log_h0_h1_q16) / 65536.0L;
                    const long double noise_term = std::exp2l(h_bits - static_cast<long double>(pol.fa_bits));
                    const long double exact_q16 = 65536.0L * std::log2l(((1.0L - u_hi) * l_lo) / (u_hi * l_lo + noise_term));
                    const int64_t exact_floor = static_cast<int64_t>(std::floor(exact_q16));
                    CHECK(q_cell_q16 <= exact_floor);
                    CHECK(exact_floor - q_cell_q16 <= 2);
                }
            }
        }

        // R2-P0-01: Lossless parameter & SHA-256 binding checks across BT_HEC uap, MLSE initial state,
        // RS1B erasure count + mask SHA-256, VARA HARQ history, and custom OSD full generator SHA-256!
        {
            bobcat::verify::CalibratedCellInfo cell{};
            bobcat_verify_policy_t pol{};
            CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
            pol.tail_mode = BOBCAT_TAIL_CELL;
            pol.fa_bits = 20u;
            pol.odds_bits = 10u;
            pol.looks = 1u;

            // (a) BT_HEC uap = 0x47 vs 0x48
            const auto bt47 = bobcat::verify::make_golay_short_cell_tag(BOBCAT_SHORT_BT_HEC, BOBCAT_SHORT_ML, 0x47u);
            const auto bt48 = bobcat::verify::make_golay_short_cell_tag(BOBCAT_SHORT_BT_HEC, BOBCAT_SHORT_ML, 0x48u);
            pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bt47, &pol);
            CHECK(pol.calibration_id != 0u);
            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, bt47, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, bt48, pol, &cell));

            // (b) MLSE last_level / last_bit
            pol.odds_bits = 10u;
            const auto ml_ok = bobcat::verify::make_mlse_cell_tag(BOBCAT_FM0, 128u, 1u, 1u, 1u, 0u);
            const auto ml_bad_lvl = bobcat::verify::make_mlse_cell_tag(BOBCAT_FM0, 128u, 1u, 1u, 0u, 0u);
            const auto ml_bad_bit = bobcat::verify::make_mlse_cell_tag(BOBCAT_FM0, 128u, 1u, 1u, 1u, 1u);
            pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(ml_ok, &pol);
            CHECK(pol.calibration_id != 0u);
            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, ml_ok, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, ml_bad_lvl, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, ml_bad_bit, pol, &cell));

            // (c) RS1B GMD-Chase 0 erasures vs nonzero byte erasures, and Bit-Erasures exact 160-bit mask SHA-256
            pol.odds_bits = 10u;
            uint8_t er160_ok[155] = {};
            uint8_t er160_bad[155] = {};
            for (uint32_t b = 0u; b < 20u; ++b) er160_ok[b] = 0xFFu;
            for (uint32_t b = 0u; b < 20u; ++b) er160_bad[b * 2u] = 0xFFu;
            const auto rs_gmd0 = bobcat::verify::make_rs1b_cell_tag(155u, 125u, 0x11Du, 1u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE, 0u, nullptr);
            const auto rs_gmd8 = bobcat::verify::make_rs1b_cell_tag(155u, 125u, 0x11Du, 1u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE, 8u, er160_ok);
            pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(rs_gmd0, &pol);
            CHECK(pol.calibration_id != 0u);
            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, rs_gmd0, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, rs_gmd8, pol, &cell));

            const auto rs_er_ok = bobcat::verify::make_rs1b_cell_tag(155u, 125u, 0x11Du, 1u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_BIT_ERASURES, 160u, er160_ok);
            const auto rs_er_bad = bobcat::verify::make_rs1b_cell_tag(155u, 125u, 0x11Du, 1u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_BIT_ERASURES, 160u, er160_bad);
            pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(rs_er_ok, &pol);
            CHECK(pol.calibration_id != 0u);
            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, rs_er_ok, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, rs_er_bad, pol, &cell));

            // (d) VARA HARQ seen_mask & combine_count
            pol.fa_bits = 24u;
            pol.odds_bits = 20u;
            pol.looks = 16u;
            const auto vb_2rv = bobcat::verify::make_vara_hf_bulk_cell_tag(512u, BOBCAT_RATE_1_2, 17u, 2u);
            const auto vb_rep = bobcat::verify::make_vara_hf_bulk_cell_tag(512u, BOBCAT_RATE_1_2, 3u, 2u);
            const auto vb_3rv = bobcat::verify::make_vara_hf_bulk_cell_tag(512u, BOBCAT_RATE_1_2, 273u, 3u);
            pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(vb_2rv, &pol);
            CHECK(pol.calibration_id != 0u);
            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, vb_2rv, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, vb_rep, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, vb_3rv, pol, &cell));

            // (e) Custom OSD full generator matrix SHA-256 (even last byte flip changes 256-bit digest!)
            pol.fa_bits = 20u;
            pol.odds_bits = 2u;
            pol.looks = 1u;
            uint8_t g16_ok[8] = { 0xFFu, 0x81u, 0x00u, 0x43u, 0x00u, 0x25u, 0x00u, 0x19u };
            uint8_t g16_bad[8] = { 0xFFu, 0x81u, 0x00u, 0x43u, 0x00u, 0x25u, 0x00u, 0x18u };
            const auto osd_ok = bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_CUSTOM, 16u, 4u, 0u, g16_ok, 8u);
            const auto osd_bad = bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_CUSTOM, 16u, 4u, 0u, g16_bad, 8u);
            pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(osd_ok, &pol);
            CHECK(pol.calibration_id != 0u);
            CHECK(bobcat::verify::lookup_calibrated_cell(pol.calibration_id, osd_ok, pol, &cell));
            CHECK(!bobcat::verify::lookup_calibrated_cell(pol.calibration_id, osd_bad, pol, &cell));
        }
    }

    std::printf("test_verify_reference: PASS\n");
    return 0;
}
