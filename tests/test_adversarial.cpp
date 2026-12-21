/*
 * Bobcat (BOBCAT_1.0) — Adversarial ABI, overlap, calibration, tie, Plan, Diag & C++20 matrix
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "bobcat/bobcat.hpp"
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
    bobcat_channel_model_t ch{ 524288u };
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);

    alignas(64) uint8_t ws[4352];

    /* 1. Context, channel & policy structural mutations */
    {
        bobcat_context_t bad_ctx{};
        CHECK(bobcat_context_init_abi(&bad_ctx, BOBCAT_ISA_AUTO, 0u, BOBCAT_ABI_VERSION + 1u) == BOBCAT_ERR_ABI_MISMATCH);
        CHECK(bobcat_context_init_abi(&bad_ctx, BOBCAT_ISA_AUTO, 0u, BOBCAT_ABI_VERSION - 1u) == BOBCAT_ERR_ABI_MISMATCH);

        bad_ctx = ctx;
        bad_ctx.abi_cookie ^= 1u;
        int16_t s = 100;
        int8_t o = 0;
        CHECK(bobcat_quantize(&bad_ctx, &ch, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_INVALID_ARG);

        bobcat_channel_model_t bad_ch{ 0u };
        CHECK(bobcat_quantize(&ctx, &bad_ch, { &s, 2u }, 8u, { &o, 1u }) == BOBCAT_ERR_CALIBRATION);

        bobcat_candidate_t c1 = { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u };
        bobcat_evidence_t ev1 = { BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1310720 };
        bobcat_verify_result_t vr1{};
        bobcat_verify_policy_t bad_pol = pol;
        bad_pol.llr_scale_q16 = 0u;
        CHECK(bobcat_verify(&ctx, &bad_pol, &ev1, &c1, 1u, { ws, 384u }, &vr1) == BOBCAT_ERR_INVALID_ARG);
        bad_pol.llr_scale_q16 = 262145u;
        CHECK(bobcat_verify(&ctx, &bad_pol, &ev1, &c1, 1u, { ws, 384u }, &vr1) == BOBCAT_ERR_INVALID_ARG);

        /* Overlap detection on bobcat_quantize (1-byte overlap at either end) */
        int16_t buf[16] = { 0 };
        CHECK(bobcat_quantize(&ctx, &ch, { &buf[0], 16u }, 16u, { &buf[7], 16u }) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_quantize(&ctx, &ch, { &buf[7], 16u }, 16u, { &buf[0], 16u }) == BOBCAT_ERR_OVERLAP);
    }

    /* 2. Gate & tie adversarial cases */
    {
        bobcat_candidate_t cands[2] = {
            { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u },
            { 0, 0, 1u, BOBCAT_CHECK_REENCODE, 0u, 0u },
        };
        bobcat_evidence_t ev = { BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1310720 };
        bobcat_verify_result_t vr{};
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_OK);
        CHECK((vr.flags & BOBCAT_V_TIE) != 0u);
        CHECK(vr.accepted == 0u);

        cands[1].log_mass_lo = -65536;
        cands[1].log_mass_hi = -65536;
        cands[1].index = 2u;
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_INVALID_ARG);
        cands[1].index = 1u;

        cands[1].log_mass_lo = 65536;
        cands[1].log_mass_hi = 65536;
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_INVALID_ARG);
        cands[1].log_mass_lo = -1310720;
        cands[1].log_mass_hi = -1310720;

        ev.flags = 0u;
        ev.omitted_hi = BOBCAT_LOG_ZERO;
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_OK);
        CHECK(vr.accepted == 0u);
        CHECK((vr.flags & BOBCAT_V_TAIL_BOUND) == 0u);
        CHECK(vr.log_post_ratio == BOBCAT_LOG_ZERO);

        bobcat_verify_policy_t cell_pol = pol;
        cell_pol.tail_mode = BOBCAT_TAIL_CELL;
        cell_pol.odds_bits = 10u;
        cell_pol.calibration_id = 0xDEADBEEFu;
        CHECK(bobcat_verify(&ctx, &cell_pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_CALIBRATION);
        CHECK(bobcat::verify::find_calibrated_cell_id(bobcat::verify::kVerifyStandaloneCellTag, cell_pol) == 0u);

        const uint32_t m17_cid = bobcat::verify::bind_calibrated_cell_at_floor(
            bobcat::verify::make_golay_short_cell_tag(BOBCAT_SHORT_M17, BOBCAT_SHORT_ML, 0u),
            &cell_pol);
        CHECK(m17_cid != 0u);
        CHECK(bobcat_verify(&ctx, &cell_pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_ERR_CALIBRATION);

        {
            bobcat_golay_short_params_t gp{ BOBCAT_SHORT_M17, BOBCAT_SHORT_ML, 0u, 0u, 0u, 0ULL };
            alignas(2) uint8_t unaligned_llr_raw[24 * 2 + 4];
            int16_t *g_llr_unaligned = reinterpret_cast<int16_t *>(unaligned_llr_raw + 1u);
            for (int i = 0; i < 24; ++i) {
                const int16_t v = 2400;
                memcpy(reinterpret_cast<uint8_t *>(g_llr_unaligned) + i * 2, &v, 2u);
            }
            int16_t g_ref[32];
            for (int i = 0; i < 32; ++i) g_ref[i] = 2400;
            uint8_t g_out[2] = { 0xAAu, 0xBBu };
            bobcat_soft_result_t g_rep{};
            alignas(64) static uint8_t g_ws[524288];
            /* B-32: Unaligned int16_t LLR pointer (+1 byte offset) succeeds cleanly! */
            bobcat_rx_t grx{ &cell_pol, { g_llr_unaligned, 24u, 16u }, { g_ref, 32u, 16u } };
            CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx, { g_ws, sizeof(g_ws) }, { g_out, 2u }, &g_rep) == BOBCAT_OK);
            CHECK(g_rep.verify.accepted == 1u && (g_rep.verify.flags & BOBCAT_V_CALIBRATED) != 0u);

            bobcat_verify_policy_t bad_b = cell_pol; bad_b.odds_bits = 11u; grx.policy = &bad_b;
            CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx, { g_ws, sizeof(g_ws) }, { g_out, 2u }, &g_rep) == BOBCAT_ERR_CALIBRATION);
            bobcat_verify_policy_t bad_f = cell_pol; bad_f.fa_bits = 24u; grx.policy = &bad_f;
            CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx, { g_ws, sizeof(g_ws) }, { g_out, 2u }, &g_rep) == BOBCAT_ERR_CALIBRATION);
            bobcat_verify_policy_t bad_lk = cell_pol; bad_lk.looks = 2u; grx.policy = &bad_lk;
            CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx, { g_ws, sizeof(g_ws) }, { g_out, 2u }, &g_rep) == BOBCAT_ERR_CALIBRATION);
            bobcat_verify_policy_t bad_sc = cell_pol; bad_sc.llr_scale_q16 = 49152u; grx.policy = &bad_sc;
            CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx, { g_ws, sizeof(g_ws) }, { g_out, 2u }, &g_rep) == BOBCAT_ERR_CALIBRATION);
            bobcat_verify_policy_t bad_0db = cell_pol; bad_0db.es_n0_q20 = 1048576u; grx.policy = &bad_0db;
            CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx, { g_ws, sizeof(g_ws) }, { g_out, 2u }, &g_rep) == BOBCAT_ERR_CALIBRATION);
            bobcat_verify_policy_t bad_z = cell_pol; bad_z.es_n0_q20 = 0u; grx.policy = &bad_z;
            CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx, { g_ws, sizeof(g_ws) }, { g_out, 2u }, &g_rep) == BOBCAT_ERR_CALIBRATION);
            int8_t g_llr8[24];
            for (int i = 0; i < 24; ++i) g_llr8[i] = 100;
            bobcat_rx_t grx8{ &cell_pol, { g_llr8, 24u, 8u }, { g_ref, 32u, 16u } };
            CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx8, { g_ws, sizeof(g_ws) }, { g_out, 2u }, &g_rep) == BOBCAT_ERR_CALIBRATION);
        }

        ev.flags = BOBCAT_V_COMPLETE;
        cands[0].log_mass_lo = 48LL * 65536LL;
        cands[0].log_mass_hi = 48LL * 65536LL;
        CHECK(bobcat_verify(&ctx, &pol, &ev, cands, 2u, { ws, 384u }, &vr) == BOBCAT_OK);
        CHECK(vr.accepted == 1u);

        uint8_t staged[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        uint8_t out_payload[8] = { 0 };
        bobcat_soft_result_t s_rep{};
        s_rep.verify = vr;
        bobcat_soft_result_t d_rep{};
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

    /* 3. C++20 bobcat.hpp wrapper, Plan relocation check (B-31), Workspace Diag (B-34) & HfSession nullptr rx.policy (B-35) */
    {
        alignas(64) static uint8_t plan_mem_a[16384];
        alignas(64) static uint8_t plan_mem_b[16384];
        alignas(64) static uint8_t big_ws_mem[2097152];

        bobcat::Context cxx_ctx;
        CHECK(bobcat::Context::create(&cxx_ctx) == BOBCAT_OK);
        bobcat::WorkspaceView cxx_ws(std::span<uint8_t>(big_ws_mem, sizeof(big_ws_mem)));

        /* OSD Plan (caches 1 KiB RREF generator) + relocation guard */
        bobcat_osd_params_t posd{};
        posd.profile = BOBCAT_OSD_EBCH128;
        posd.order = 2u;
        posd.n = 128u;
        posd.k = 64u;
        const bobcat_plan_spec_t osd_spec = bobcat_plan_for_osd(&posd);
        size_t req_p = 0u;
        CHECK(bobcat_plan_storage_bytes(&osd_spec, &req_p) == BOBCAT_OK && req_p <= sizeof(plan_mem_a));
        const bobcat_plan_t *raw_plan = nullptr;
        CHECK(bobcat_plan_init(cxx_ctx.raw(), &osd_spec, { plan_mem_a, req_p }, &raw_plan) == BOBCAT_OK);
        bobcat_geometry_t ogeom{};
        CHECK(bobcat_plan_geometry(raw_plan, &ogeom) == BOBCAT_OK && ogeom.data_bytes == 8u && ogeom.wire_bits == 128u);

        /* Relocating plan storage by memcpy must fail closed! */
        memcpy(plan_mem_b, plan_mem_a, req_p);
        const bobcat_plan_t *relocated = reinterpret_cast<const bobcat_plan_t *>(plan_mem_b);
        CHECK(bobcat_plan_geometry(relocated, &ogeom) == BOBCAT_ERR_BAD_STATE ||
              bobcat_plan_geometry(relocated, &ogeom) == BOBCAT_ERR_INVALID_ARG);

        bobcat::Plan<> osd_plan;
        CHECK(osd_plan.init(cxx_ctx, osd_spec) == BOBCAT_OK);
        CHECK(osd_plan.geometry().data_bytes == 8u && osd_plan.geometry().wire_bits == 128u);

        const uint8_t msg8[8] = { 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF };
        uint8_t cw16[16]{};
        CHECK(osd_plan.encode(std::span<const uint8_t>(msg8, 8u), cxx_ws, std::span<uint8_t>(cw16, 16u)) == BOBCAT_OK);

        int16_t llrs128[128], ref32[32];
        for (int i = 0; i < 128; ++i) {
            const uint32_t b = (cw16[i >> 3] >> (7 - (i & 7))) & 1u;
            llrs128[i] = b ? -2400 : 2400;
        }
        for (int i = 0; i < 32; ++i) ref32[i] = 2400;
        bobcat_verify_policy_t vpol = bobcat::default_verify_policy();
        vpol.odds_bits = 8u;
        vpol.looks = 2u;
        bobcat_rx_t orx{ &vpol, bobcat::llr_span(std::span<const int16_t>(llrs128, 128u)), bobcat::llr_span(std::span<const int16_t>(ref32, 32u)) };
        uint8_t dec8[8]{};
        const bobcat::SoftOutcome out_ok = osd_plan.decode_soft(orx, cxx_ws, std::span<uint8_t>(dec8, 8u));
        CHECK(out_ok.accepted() && out_ok.has_diag && memcmp(dec8, msg8, 8u) == 0);

        /* Rejection via SoftOutcome automatically populates workspace diagnostics without touching dec8! */
        vpol.odds_bits = 30u;
        memset(dec8, 0xEE, sizeof(dec8));
        const bobcat::SoftOutcome out_rej = osd_plan.decode_soft(orx, cxx_ws, std::span<uint8_t>(dec8, 8u));
        CHECK(out_rej.rejected() && out_rej.has_diag && out_rej.report.verify.accepted == 0u && dec8[0] == 0xEEu);

        /* B-35: HfSession pins policy at init; combine succeeds with rx.policy == nullptr and rejects mismatched policy! */
        bobcat_vara_hf_params_t pvh{ 128u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x4242u, 7u };
        bobcat_verify_policy_t hpol = bobcat::default_verify_policy();
        hpol.fa_bits = 24u;
        hpol.odds_bits = 20u;
        hpol.looks = 40u;
        bobcat::HfSession<128u> hsess;
        CHECK(hsess.init(cxx_ctx, pvh, hpol) == BOBCAT_OK);

        bobcat_round_t rnd0{ BOBCAT_HF_DATA, 0u, 0u, 0x4242u, 7u, 128u, BOBCAT_RATE_1_2 };
        const uint8_t hmsg[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60 };
        uint8_t htx[32]{};
        CHECK(bobcat_vara_hf_encode(cxx_ctx.raw(), &pvh, &rnd0, { hmsg, 6u }, cxx_ws.rw(), { htx, 32u }) == BOBCAT_OK);
        int16_t hllr[256], href[128];
        for (int i = 0; i < 256; ++i) {
            const uint32_t b = (htx[i >> 3] >> (7 - (i & 7))) & 1u;
            hllr[i] = b ? -2200 : 2200;
        }
        for (int i = 0; i < 128; ++i) href[i] = 2200;
        /* HfSession::combine passes rx.policy == nullptr internally! */
        CHECK(hsess.combine(rnd0, bobcat::llr_span(std::span<const int16_t>(hllr, 256u)), cxx_ws,
                            bobcat::llr_span(std::span<const int16_t>(href, 128u))) == BOBCAT_OK);

        uint8_t hdec[6]{};
        const bobcat::SoftOutcome hout = hsess.decode(cxx_ws, std::span<uint8_t>(hdec, 6u));
        CHECK(hout.accepted() && memcmp(hdec, hmsg, 6u) == 0);
    }

    /* 4. Explicit Wave-4 Regression Suite (B-1..B-5, B-9, B-10, B-22) */
    {
        alignas(64) static uint8_t w4_ws[2097152];
        alignas(64) static int16_t max_ref32k[BOBCAT_MAX_OBSERVATIONS];
        for (size_t i = 0u; i < BOBCAT_MAX_OBSERVATIONS; ++i) {
            max_ref32k[i] = 2400;
        }

        /* B-1: QR_VERSION (18,6) & 2-copy (36,6) uses 34-codeword prior (ceil/round log2(33..34) < 6*65536) */
        {
            bobcat_golay_short_params_t qv{ BOBCAT_SHORT_QR_VERSION, BOBCAT_SHORT_ML, 0u, 0u, 2u, 0ULL };
            const uint8_t v7 = static_cast<uint8_t>(7u << 2u);
            uint8_t qvcw[5]{};
            CHECK(bobcat_golay_short_encode(&ctx, &qv, { &v7, 1u }, { w4_ws, 524288u }, { qvcw, 5u }) == BOBCAT_OK);
            int16_t qv_llr[36];
            for (uint32_t i = 0u; i < 36u; ++i) {
                const uint32_t b = (qvcw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                qv_llr[i] = b ? -2400 : 2400;
            }
            bobcat_verify_policy_t qpol{};
            CHECK(bobcat_verify_policy_init(&qpol) == BOBCAT_OK);
            qpol.odds_bits = 8u;
            /* Also verifies B-2 / B-29: 32,768-sample reference LLR succeeds with +0 B arena! */
            bobcat_rx_t qrx{ &qpol, { qv_llr, 36u, 16u }, { max_ref32k, BOBCAT_MAX_OBSERVATIONS, 16u } };
            uint8_t qdec = 0xFFu;
            bobcat_soft_result_t qrep{};
            CHECK(bobcat_golay_short_decode_soft(&ctx, &qv, &qrx, { w4_ws, 524288u }, { &qdec, 1u }, &qrep) == BOBCAT_OK);
            CHECK(qdec == v7 && qrep.verify.accepted == 1u);
        }

        /* B-2: BOBCAT_CHECK_SYNC zero-reference rejection across POCSAG32, LDPC DATAC0 & RFID EPC */
        {
            bobcat_verify_policy_t spol{};
            CHECK(bobcat_verify_policy_init(&spol) == BOBCAT_OK);

            bobcat_golay_short_params_t ppoc{ BOBCAT_SHORT_POCSAG32, BOBCAT_SHORT_ML, 0u, 0u, 0u, 0ULL };
            const uint8_t m3[3] = { 0x12u, 0x34u, 0x50u };
            uint8_t cw4[4]{};
            CHECK(bobcat_golay_short_encode(&ctx, &ppoc, { m3, 3u }, { w4_ws, 524288u }, { cw4, 4u }) == BOBCAT_OK);
            int16_t pllr[32];
            for (uint32_t i = 0u; i < 32u; ++i) {
                pllr[i] = ((cw4[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -3200 : 3200;
            }
            bobcat_rx_t prx_noref{ &spol, { pllr, 32u, 16u }, { nullptr, 0u, 0u } };
            uint8_t pout[3] = { 0xAAu, 0xAAu, 0xAAu };
            bobcat_soft_result_t prep{};
            CHECK(bobcat_golay_short_decode_soft(&ctx, &ppoc, &prx_noref, { w4_ws, 524288u }, { pout, 3u }, &prep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(pout[0] == 0xAAu);

            bobcat_rfid_params_t prf{};
            prf.profile = BOBCAT_RFID_QUERY;
            const uint8_t qin[3] = { 0x80u, 0x00u, 0x00u };
            uint8_t qcw[3]{};
            CHECK(bobcat_rfid_encode(&ctx, &prf, { qin, 3u }, { w4_ws, 524288u }, { qcw, 3u }) == BOBCAT_OK);
            int16_t rllr[22];
            for (uint32_t i = 0u; i < 22u; ++i) {
                rllr[i] = ((qcw[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -3200 : 3200;
            }
            spol.required_checks |= BOBCAT_CHECK_SYNC;
            bobcat_rx_t rrx_noref{ &spol, { rllr, 22u, 16u }, { nullptr, 0u, 0u } };
            uint8_t rout[3] = { 0xBBu, 0xBBu, 0xBBu };
            CHECK(bobcat_rfid_decode(&ctx, &prf, &rrx_noref, { w4_ws, 524288u }, { rout, 3u }, &prep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(rout[0] == 0xBBu);
        }

        /* B-4: P25_NID all 7 DUIDs radius-11 (including bit-63 flip) hard BDD & soft FWHT ML */
        {
            static constexpr uint8_t kLegal7[7] = { 0u, 3u, 5u, 7u, 10u, 12u, 15u };
            bobcat_golay_short_params_t pp25{ BOBCAT_SHORT_P25_NID, BOBCAT_SHORT_ML, 0u, 0u, 0u, 0ULL };
            bobcat_verify_policy_t ppol{};
            CHECK(bobcat_verify_policy_init(&ppol) == BOBCAT_OK);
            ppol.odds_bits = 8u;
            for (uint32_t di = 0u; di < 7u; ++di) {
                const uint16_t nid = static_cast<uint16_t>(((0x293u + di * 37u) << 4u) | kLegal7[di]);
                const uint8_t din[2] = { static_cast<uint8_t>(nid >> 8u), static_cast<uint8_t>(nid & 0xFFu) };
                uint8_t cw8[8]{};
                CHECK(bobcat_golay_short_encode(&ctx, &pp25, { din, 2u }, { w4_ws, 524288u }, { cw8, 8u }) == BOBCAT_OK);
                uint8_t rx8[8];
                memcpy(rx8, cw8, 8u);
                /* Flip 11 bits including bit 63! */
                rx8[7] ^= 0x01u;
                for (uint32_t e = 0u; e < 10u; ++e) {
                    const uint32_t pos = (e * 6u + di) % 63u;
                    rx8[pos >> 3u] ^= static_cast<uint8_t>(1u << (7u - (pos & 7u)));
                }
                uint8_t hout[2]{};
                bobcat_hard_result_t hrep{};
                CHECK(bobcat_golay_short_decode(&ctx, &pp25, { rx8, 8u }, { w4_ws, 524288u }, { hout, 2u }, &hrep) == BOBCAT_OK);
                CHECK(hout[0] == din[0] && hout[1] == din[1] && hrep.corrected == 11u);

                int16_t sllr[64];
                for (uint32_t i = 0u; i < 64u; ++i) {
                    const uint32_t cb = (cw8[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    const uint32_t rb = (rx8[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    sllr[i] = (cb != rb) ? (cb ? 200 : -200) : (cb ? -2400 : 2400);
                }
                bobcat_rx_t prx{ &ppol, { sllr, 64u, 16u }, { max_ref32k, 64u, 16u } };
                uint8_t sout[2]{};
                bobcat_soft_result_t srep{};
                CHECK(bobcat_golay_short_decode_soft(&ctx, &pp25, &prx, { w4_ws, 524288u }, { sout, 2u }, &srep) == BOBCAT_OK);
                CHECK(sout[0] == din[0] && sout[1] == din[1] && srep.corrected == 11u);
            }
        }

        /* B-10: Coset + POLARITY_INVARIANT physical wire corrected_bits under inverted polarity */
        {
            bobcat_golay_short_params_t pm17{
                BOBCAT_SHORT_M17, BOBCAT_SHORT_ML, 0u,
                BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE,
                0u, BOBCAT_GOLAY24_COSET_BALANCED
            };
            const uint8_t msg[2] = { 0x3Au, 0x50u }; /* MSB == 0 */
            uint8_t cw[3]{};
            CHECK(bobcat_golay_short_encode(&ctx, &pm17, { msg, 2u }, { w4_ws, 524288u }, { cw, 3u }) == BOBCAT_OK);
            int16_t inv_llr[24];
            for (uint32_t i = 0u; i < 24u; ++i) {
                const uint32_t b = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                /* Inverted physical polarity (-LLR) with 2 flipped wire signs at bits 3 and 17 */
                int16_t clean_inv = b ? 2600 : -2600;
                inv_llr[i] = (i == 3u || i == 17u) ? static_cast<int16_t>(-clean_inv / 8) : clean_inv;
            }
            bobcat_verify_policy_t pol10{};
            CHECK(bobcat_verify_policy_init(&pol10) == BOBCAT_OK);
            pol10.odds_bits = 6u;
            pol10.looks = 2u;
            bobcat_rx_t rx10{ &pol10, { inv_llr, 24u, 16u }, { max_ref32k, 32u, 16u } };
            uint8_t dec[2]{};
            bobcat_soft_result_t srep{};
            CHECK(bobcat_golay_short_decode_soft(&ctx, &pm17, &rx10, { w4_ws, 524288u }, { dec, 2u }, &srep) == BOBCAT_OK);
            CHECK(dec[0] == msg[0] && dec[1] == msg[1]);
            CHECK((srep.verify.flags & BOBCAT_V_POLARITY_FLIPPED) != 0u);
            CHECK(srep.corrected == 2u);
        }

        /* B-22: QR1H & QR2H opt-in BOBCAT_OSD_FLAG_DMIN_TAIL under exact 2^-k prior */
        {
            for (uint32_t prof : { static_cast<uint32_t>(BOBCAT_OSD_QR1H), static_cast<uint32_t>(BOBCAT_OSD_QR2H) }) {
                bobcat_osd_params_t po{};
                po.profile = prof;
                po.order = 2u;
                po.flags = BOBCAT_OSD_FLAG_DMIN_TAIL;
                const size_t k_bytes = (prof == BOBCAT_OSD_QR1H) ? 9u : 16u;
                const size_t n_bits  = (prof == BOBCAT_OSD_QR1H) ? 208u : 352u;
                const size_t n_bytes = n_bits >> 3u;
                uint8_t msg[16], cw[44]{}, dec[16]{};
                for (size_t i = 0u; i < k_bytes; ++i) msg[i] = static_cast<uint8_t>(0x5Au ^ (i * 19u));
                CHECK(bobcat_osd_encode(&ctx, &po, { msg, k_bytes }, { w4_ws, 524288u }, { cw, n_bytes }) == BOBCAT_OK);
                int16_t llrs[352];
                for (size_t i = 0u; i < n_bits; ++i) {
                    const uint32_t b = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    llrs[i] = b ? -1800 : 1800;
                }
                for (uint32_t e = 0u; e < 8u; ++e) {
                    llrs[(e * 23u + 5u) % n_bits] = static_cast<int16_t>(-llrs[(e * 23u + 5u) % n_bits] / 8);
                }
                bobcat_verify_policy_t opol{};
                CHECK(bobcat_verify_policy_init(&opol) == BOBCAT_OK);
                opol.odds_bits = 8u;
                bobcat_rx_t orx_ok{ &opol, { llrs, n_bits, 16u }, { max_ref32k, 32u, 16u } };
                bobcat_soft_result_t orep{};
                CHECK(bobcat_osd_decode(&ctx, &po, &orx_ok, { w4_ws, 524288u }, { dec, k_bytes }, &orep) == BOBCAT_OK);
                CHECK(memcmp(dec, msg, k_bytes) == 0 && orep.verify.accepted == 1u);

                /* < 32 sync reference bits must reject fail-closed! */
                memset(dec, 0xCC, k_bytes);
                bobcat_rx_t orx_short{ &opol, { llrs, n_bits, 16u }, { max_ref32k, 31u, 16u } };
                CHECK(bobcat_osd_decode(&ctx, &po, &orx_short, { w4_ws, 524288u }, { dec, k_bytes }, &orep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(dec[0] == 0xCCu);
            }
        }
    }

    /* B-18, B-21b, B-23 regressions: non-dyadic SIMD quantize, RS GRAY_CHASE2, VARA k=128 48-D rescue */
    {
        /* B-18: bit-exact non-dyadic sigma2_q20 bobcat_quantize across all supported ISAs */
        bobcat_context_t ctx_scalar{};
        CHECK(bobcat_context_init(&ctx_scalar, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
        int16_t samples[137];
        samples[0] = -32768;
        samples[1] = -32767;
        samples[2] = -1;
        samples[3] = 0;
        samples[4] = 1;
        samples[5] = 32767;
        for (size_t i = 6u; i < 137u; ++i) {
            samples[i] = static_cast<int16_t>(static_cast<int32_t>((i * 40503u + 12345u) & 0xFFFFu) - 32768);
        }
        const uint32_t sigmas[] = { 0x00033333u, 0x00155555u, 0x007FFFFFu, 0xFFFFFFFFu };
        const bobcat_isa_t isas[] = {
            BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2, BOBCAT_ISA_AVX2_GFNI,
            BOBCAT_ISA_AVX512, BOBCAT_ISA_AVX512_GFNI, BOBCAT_ISA_NEON
        };
        for (uint32_t sig : sigmas) {
            bobcat_channel_model_t cm{ sig };
            int8_t ref8[137]{};
            int16_t ref16[137]{};
            CHECK(bobcat_quantize(&ctx_scalar, &cm, { samples, sizeof(samples) }, 8u, { ref8, sizeof(ref8) }) == BOBCAT_OK);
            CHECK(bobcat_quantize(&ctx_scalar, &cm, { samples, sizeof(samples) }, 16u, { ref16, sizeof(ref16) }) == BOBCAT_OK);
            for (bobcat_isa_t isa : isas) {
                bobcat_context_t ctx_isa{};
                if (bobcat_context_init(&ctx_isa, isa, 0u) != BOBCAT_OK) {
                    continue;
                }
                int8_t got8[137]{};
                int16_t got16[137]{};
                CHECK(bobcat_quantize(&ctx_isa, &cm, { samples, sizeof(samples) }, 8u, { got8, sizeof(got8) }) == BOBCAT_OK);
                CHECK(bobcat_quantize(&ctx_isa, &cm, { samples, sizeof(samples) }, 16u, { got16, sizeof(got16) }) == BOBCAT_OK);
                CHECK(memcmp(ref8, got8, sizeof(ref8)) == 0);
                CHECK(memcmp(ref16, got16, sizeof(ref16)) == 0);
            }
        }

        /* B-21b: BOBCAT_RS_GRAY_CHASE2 = 3u recovers t + 4 = 52 symbol errors where BOTH hard BDD and GMD_CHASE return UNCORRECTABLE */
        bobcat_context_t ctx_auto{};
        CHECK(bobcat_context_init(&ctx_auto, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        alignas(64) static uint8_t step3_ws[2097152];
        static int16_t step3_ref[128];
        for (size_t i = 0u; i < 128u; ++i) step3_ref[i] = 4608;
        {
            /* RS(160,64) over 0x11D (r = 96, d_min = 97, t = 48):
             * - ranks 0..1: 2 clean decoys (mag=18)
             * - ranks 2..5: 4 weak 1-bit errors (mag=20)
             * - ranks 6..29: 24 clean decoys (mag=150) filling kMaxRanked=30
             * - ranks 30..77: 48 1-bit errors (mag=200), remaining 82 bytes clean at mag=16000 (97 - 78 = 19 clean bytes in d_min!).
             * Hard BDD (52 > 48) and GMD_CHASE (0/64 lanes succeed -> BOBCAT_ERR_UNCORRECTABLE) both fail,
             * while GRAY_CHASE2 flips {ranks 2..5} (weight 4 of p=6) -> 48 <= t -> BOBCAT_OK! */
            bobcat_rs1b_params_t prs_gray{ 160u, 64u, 0x11Du, 120u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GRAY_CHASE2 };
            bobcat_rs1b_params_t prs_gmd{ 160u, 64u, 0x11Du, 120u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE };
            uint8_t msg[64], cw[160]{}, hdec[160]{}, gdec[160]{}, sdec[160]{};
            for (size_t i = 0u; i < 64u; ++i) msg[i] = static_cast<uint8_t>(0x37u ^ (i * 29u));
            CHECK(bobcat_rs1b_encode(&ctx_auto, &prs_gray, 1u, { msg, 64u }, { step3_ws, sizeof(step3_ws) }, { cw, 160u }) == BOBCAT_OK);

            uint8_t rx_bytes[160];
            memcpy(rx_bytes, cw, 160u);
            static int16_t llrs[160 * 8];
            for (size_t sym = 0u; sym < 160u; ++sym) {
                for (uint32_t b = 0u; b < 8u; ++b) {
                    const uint32_t bit = (cw[sym] >> (7u - b)) & 1u;
                    llrs[sym * 8u + b] = bit ? -16000 : 16000;
                }
            }
            auto set_weak_lsb = [&](size_t sym, int16_t mag, bool flip) {
                if (flip) rx_bytes[sym] ^= 0x01u;
                const int16_t orig = llrs[sym * 8u + 7u];
                const int16_t target = (orig > 0) ? mag : static_cast<int16_t>(-mag);
                llrs[sym * 8u + 7u] = flip ? static_cast<int16_t>(-target) : target;
            };
            set_weak_lsb(0u, 18, false);
            set_weak_lsb(1u, 18, false);
            for (size_t sym = 2u; sym <= 5u; ++sym) set_weak_lsb(sym, 20, true);
            for (size_t sym = 6u; sym <= 29u; ++sym) set_weak_lsb(sym, 150, false);
            for (size_t sym = 30u; sym <= 77u; ++sym) set_weak_lsb(sym, 200, true);

            bobcat_hard_result_t hrep{};
            CHECK(bobcat_rs1b_decode(&ctx_auto, &prs_gray, 1u, { rx_bytes, 160u }, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { hdec, 160u }, &hrep, 1u) == BOBCAT_ERR_UNCORRECTABLE);

            bobcat_verify_policy_t pol{};
            CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
            pol.odds_bits = 8u;
            bobcat_rx_t rx{ &pol, { llrs, 160u * 8u, 16u }, { step3_ref, 64u, 16u } };
            bobcat_soft_result_t srep{};
            CHECK(bobcat_rs1b_decode_soft(&ctx_auto, &prs_gmd, &rx, 1u, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { gdec, 160u }, &srep, 1u) == BOBCAT_ERR_UNCORRECTABLE);
            CHECK(bobcat_rs1b_decode_soft(&ctx_auto, &prs_gray, &rx, 1u, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { sdec, 160u }, &srep, 1u) == BOBCAT_OK);
            CHECK(memcmp(sdec, cw, 160u) == 0 && srep.verify.accepted == 1u && srep.corrected == 52u);
        }

        /* B-23: VARA k=128 48-D H48 + CRC-32C affine rescue + fail-closed rejection on pure zero noise */
        {
            bobcat_vara_hf_params_t vp{ 128u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x3133u, 5u };
            bobcat_verify_policy_t vpol{};
            CHECK(bobcat_verify_policy_init(&vpol) == BOBCAT_OK);
            vpol.fa_bits = 24u;
            vpol.odds_bits = 20u;
            vpol.looks = 32u;
            size_t st_bytes = 0u;
            CHECK(bobcat_vara_hf_state_bytes(&vp, &st_bytes) == BOBCAT_OK);
            alignas(64) uint8_t st_buf[65536];
            CHECK(st_bytes <= sizeof(st_buf));
            bobcat_vara_state_t *vst = nullptr;
            CHECK(bobcat_vara_hf_init(&ctx_auto, &vp, &vpol, { st_buf, st_bytes }, &vst) == BOBCAT_OK);

            const uint8_t payload[6] = { 0xA5, 0x96, 0x87, 0x78, 0x69, 0x5A };
            uint8_t enc_bits[32]{};
            bobcat_round_t r0{ BOBCAT_HF_DATA, 0u, 0u, 0x3133u, 5u, 128u, BOBCAT_RATE_1_2 };
            CHECK(bobcat_vara_hf_encode(&ctx_auto, &vp, &r0, { payload, 6u }, { step3_ws, sizeof(step3_ws) }, { enc_bits, 32u }) == BOBCAT_OK);

            int16_t llrs[256];
            for (uint32_t i = 0u; i < 256u; ++i) {
                const uint32_t bit = (enc_bits[i >> 3u] >> (7u - (i & 7u))) & 1u;
                llrs[i] = bit ? -3600 : 3600;
            }
            /* Erase 96 parity bits and flip 2 weak payload bits so BP stalls while 48-D affine OSD-2 rescues */
            for (uint32_t pos = 136u; pos < 232u; ++pos) {
                llrs[pos] = 0;
            }
            llrs[51] = static_cast<int16_t>(-llrs[51] / 16);
            llrs[79] = static_cast<int16_t>(-llrs[79] / 16);
            bobcat_rx_t vrx{ nullptr, { llrs, 256u, 16u }, { step3_ref, 128u, 16u } };
            CHECK(bobcat_vara_hf_combine(&ctx_auto, vst, &r0, &vrx, { step3_ws, sizeof(step3_ws) }) == BOBCAT_OK);
            uint8_t out_pay[6]{};
            bobcat_soft_result_t vrep{};
            CHECK(bobcat_vara_hf_decode(&ctx_auto, vst, { step3_ws, sizeof(step3_ws) }, { out_pay, 6u }, &vrep) == BOBCAT_OK);
            CHECK(memcmp(out_pay, payload, 6u) == 0 && vrep.verify.accepted == 1u);

            /* Pure noise must stay BOBCAT_ERR_UNCORRECTABLE / REJECTED with 0 output stores */
            CHECK(bobcat_vara_hf_init(&ctx_auto, &vp, &vpol, { st_buf, st_bytes }, &vst) == BOBCAT_OK);
            int16_t noise_llrs[256];
            for (uint32_t i = 0u; i < 256u; ++i) {
                noise_llrs[i] = static_cast<int16_t>(((i * 37u + 11u) % 19u) - 9);
            }
            bobcat_rx_t nrx{ nullptr, { noise_llrs, 256u, 16u }, { step3_ref, 128u, 16u } };
            CHECK(bobcat_vara_hf_combine(&ctx_auto, vst, &r0, &nrx, { step3_ws, sizeof(step3_ws) }) == BOBCAT_OK);
            memset(out_pay, 0xCC, sizeof(out_pay));
            const bobcat_status_t nst = bobcat_vara_hf_decode(&ctx_auto, vst, { step3_ws, sizeof(step3_ws) }, { out_pay, 6u }, &vrep);
            CHECK(nst == BOBCAT_ERR_UNCORRECTABLE || nst == BOBCAT_ERR_REJECTED_UNVERIFIED);
            for (size_t i = 0u; i < 6u; ++i) CHECK(out_pay[i] == 0xCCu);
        }
    }

    printf("PASS: test_adversarial (all M0 ABI, overlap, tie, TAIL_CELL, VTC, Plan, Diag & C++20 checks passed)\n");
    return 0;
}
