/*
 * Bobcat (BOBCAT_1.0) — Adversarial ABI, overlap, reserve, calibration & tie matrix (Section 7.5)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "core/commit.hpp"

#include <limits.h>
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

int main() {
    bobcat_context_t ctx{};
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);

    alignas(64) uint8_t ws[4352];

    /* 1. Context & policy structural mutations (ABI +-1, struct_bytes +-1, reserved nonzero, Q20 mismatch) */
    {
        bobcat_context_t bad_ctx = ctx;
        bad_ctx.abi_version = BOBCAT_ABI_VERSION + 1u;
        int16_t s = 100;
        int8_t o = 0;
        CHECK(bobcat_quantize(&bad_ctx, &pol, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_ABI_MISMATCH);

        bad_ctx = ctx;
        bad_ctx.struct_bytes = sizeof(ctx) - 1u;
        CHECK(bobcat_quantize(&bad_ctx, &pol, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_INVALID_ARG);

        bad_ctx = ctx;
        bad_ctx.reserved[1] = 1u;
        CHECK(bobcat_quantize(&bad_ctx, &pol, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_RESERVED_NONZERO);

        bobcat_verify_policy_t bad_pol = pol;
        bad_pol.sigma2_q20 = 524288u;
        bad_pol.es_n0_q20 = 524288u; /* product off by 2x -> CALIBRATION error */
        CHECK(bobcat_quantize(&ctx, &bad_pol, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_CALIBRATION);

        bad_pol = pol;
        bad_pol.sigma2_q20 = 0u;
        bad_pol.es_n0_q20 = 0u;
        /* (0,0) forbidden on bobcat_quantize, permitted on bobcat_verify */
        CHECK(bobcat_quantize(&ctx, &bad_pol, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_CALIBRATION);

        bad_pol = pol;
        bad_pol.llr_scale_q16 = 0u;
        CHECK(bobcat_quantize(&ctx, &bad_pol, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_INVALID_ARG);
        bad_pol.llr_scale_q16 = 262145u;
        CHECK(bobcat_quantize(&ctx, &bad_pol, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_INVALID_ARG);

        /* Overlap detection on bobcat_quantize (1-byte overlap at either end) */
        int16_t buf[16] = { 0 };
        CHECK(bobcat_quantize(&ctx, &pol, { &buf[0], 16u }, 16u, { &buf[7], 16u }) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_quantize(&ctx, &pol, { &buf[7], 16u }, 16u, { &buf[0], 16u }) == BOBCAT_ERR_OVERLAP);
    }

    /* 2. Gate & tie adversarial cases */
    {
        bobcat_candidate_t cands[2] = {
            { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u },
            { 0, 0, 1u, BOBCAT_CHECK_REENCODE, 0u, 0u }, /* Hidden equal-cost rival! */
        };
        bobcat_evidence_t ev = { sizeof(ev), BOBCAT_ABI_VERSION, BOBCAT_V_COMPLETE, 0u, BOBCAT_LOG_ZERO, 1310720 };
        bobcat_verify_result_t vr{};
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_OK);
        CHECK((vr.flags & BOBCAT_V_TIE) != 0u);
        CHECK(vr.accepted == 0u);

        /* Unordered candidate indices must fail */
        cands[1].log_mass_lo = -65536;
        cands[1].log_mass_hi = -65536;
        cands[1].index = 2u;
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_INVALID_ARG);
        cands[1].index = 1u;

        /* Ascending likelihood (violating descending order) must fail */
        cands[1].log_mass_lo = 65536;
        cands[1].log_mass_hi = 65536;
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_INVALID_ARG);
        cands[1].log_mass_lo = -1310720;
        cands[1].log_mass_hi = -1310720;

        /* Missing tail certificate (COMPLETE clear AND omitted_hi == LOG_ZERO) must return OK with accepted=0 & TAIL_BOUND clear */
        ev.flags = 0u;
        ev.omitted_hi = BOBCAT_LOG_ZERO;
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_OK);
        CHECK(vr.accepted == 0u);
        CHECK((vr.flags & BOBCAT_V_TAIL_BOUND) == 0u);
        CHECK(vr.log_post_ratio == BOBCAT_LOG_ZERO);

        /* Stale/unknown calibration_id in TAIL_CELL must fail closed with BOBCAT_ERR_CALIBRATION */
        bobcat_verify_policy_t cell_pol = pol;
        cell_pol.tail_mode = BOBCAT_TAIL_CELL;
        cell_pol.calibration_id = 0xDEADBEEFu;
        CHECK(bobcat_verify(&ctx, &cell_pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_CALIBRATION);

        /* Valid registered standalone TAIL_CELL ID must succeed */
        cell_pol.odds_bits = 10u;
        cell_pol.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::kVerifyStandaloneCellTag, cell_pol);
        CHECK(cell_pol.calibration_id != 0u);
        CHECK(bobcat_verify(&ctx, &cell_pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_OK);
        CHECK((vr.flags & BOBCAT_V_CALIBRATED) != 0u);
        CHECK((vr.flags & BOBCAT_V_TAIL_BOUND) != 0u);

        /* Cross-decoder calibration_id (valid RS1B or Golay ID passed to bobcat_verify) must fail closed! */
        const uint32_t rs_cid = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_rs1b_cell_tag(44u, 28u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE),
            cell_pol);
        CHECK(rs_cid != 0u && rs_cid != cell_pol.calibration_id);
        bobcat_verify_policy_t cross_pol = cell_pol;
        cross_pol.calibration_id = rs_cid;
        CHECK(bobcat_verify(&ctx, &cross_pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_CALIBRATION);

        /* Policy mismatch on odds_bits, fa_bits, or looks in either direction must fail closed! */
        bobcat_verify_policy_t bad_b = cell_pol;
        bad_b.odds_bits = 9u;
        CHECK(bobcat_verify(&ctx, &bad_b, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_CALIBRATION);
        bad_b.odds_bits = 11u;
        CHECK(bobcat_verify(&ctx, &bad_b, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_CALIBRATION);

        bobcat_verify_policy_t bad_f = cell_pol;
        bad_f.fa_bits = 24u;
        CHECK(bobcat_verify(&ctx, &bad_f, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_CALIBRATION);

        bobcat_verify_policy_t bad_lk = cell_pol;
        bad_lk.looks = 2u;
        CHECK(bobcat_verify(&ctx, &bad_lk, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_CALIBRATION);
        CHECK(vr.accepted == 1u);

        /* Double-consuming a single-use VerifiedTicket must fail with BOBCAT_ERR_INTERNAL */
        uint8_t staged[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        uint8_t out_payload[8] = { 0 };
        bobcat_result_t s_rep{};
        s_rep.verify = vr;
        bobcat_result_t d_rep{};
        bobcat::VerifiedTicket tk{};
        CHECK(bobcat::VerifiedTicket::issue(&tk, staged, sizeof(staged), 7u, 1u, vr));
        CHECK(tk.commit_soft({ out_payload, sizeof(out_payload) }, staged, sizeof(staged), 7u, 1u, s_rep, &d_rep) == BOBCAT_OK);
        CHECK(memcmp(out_payload, staged, sizeof(staged)) == 0);
        memset(out_payload, 0xAA, sizeof(out_payload));
        CHECK(tk.commit_soft({ out_payload, sizeof(out_payload) }, staged, sizeof(staged), 7u, 1u, s_rep, &d_rep) == BOBCAT_ERR_INTERNAL);
        for (size_t k = 0u; k < sizeof(out_payload); ++k) {
            CHECK(out_payload[k] == 0xAAu);
        }
    }

    printf("PASS: test_adversarial (all M0 ABI, overlap, tie, TAIL_CELL & VTC replay checks passed)\n");
    return 0;
}
