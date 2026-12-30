/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Adversarial ABI, overlap, calibration, tie, Plan, Diag & C++20 matrix
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "bobcat/soft_decision.hpp"
#include "verify/cell_registry.hpp"
#include "core/commit.hpp"
#include "core/dispatch.hpp"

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

        bobcat::soft_decision::Context cxx_ctx;
        CHECK(bobcat::soft_decision::Context::create(&cxx_ctx) == BOBCAT_OK);
        bobcat::soft_decision::WorkspaceView cxx_ws(std::span<uint8_t>(big_ws_mem, sizeof(big_ws_mem)));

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

        bobcat::soft_decision::Plan<> osd_plan;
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
        bobcat_verify_policy_t vpol = bobcat::soft_decision::default_verify_policy();
        vpol.odds_bits = 8u;
        vpol.looks = 2u;
        bobcat_rx_t orx{ &vpol, bobcat::soft_decision::llr_span(std::span<const int16_t>(llrs128, 128u)), bobcat::soft_decision::llr_span(std::span<const int16_t>(ref32, 32u)) };
        uint8_t dec8[8]{};
        const bobcat::soft_decision::SoftOutcome out_ok = osd_plan.decode_soft(orx, cxx_ws, std::span<uint8_t>(dec8, 8u));
        CHECK(out_ok.accepted() && out_ok.has_diag && memcmp(dec8, msg8, 8u) == 0);

        /* Rejection via SoftOutcome automatically populates workspace diagnostics without touching dec8! */
        vpol.odds_bits = 30u;
        memset(dec8, 0xEE, sizeof(dec8));
        const bobcat::soft_decision::SoftOutcome out_rej = osd_plan.decode_soft(orx, cxx_ws, std::span<uint8_t>(dec8, 8u));
        CHECK(out_rej.rejected() && out_rej.has_diag && out_rej.report.verify.accepted == 0u);
        for (size_t i = 0u; i < sizeof(dec8); ++i) CHECK(dec8[i] == 0xEEu);

        /* B-35: HfSession pins policy at init; combine succeeds with rx.policy == nullptr and rejects mismatched policy! */
        bobcat_vara_hf_params_t pvh{ 128u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x4242u, 7u };
        bobcat_verify_policy_t hpol = bobcat::soft_decision::default_verify_policy();
        hpol.fa_bits = 24u;
        hpol.odds_bits = 20u;
        hpol.looks = 40u;
        bobcat::soft_decision::HfSession<128u> hsess;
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
        CHECK(hsess.combine(rnd0, bobcat::soft_decision::llr_span(std::span<const int16_t>(hllr, 256u)), cxx_ws,
                            bobcat::soft_decision::llr_span(std::span<const int16_t>(href, 128u))) == BOBCAT_OK);

        uint8_t hdec[6]{};
        const bobcat::soft_decision::SoftOutcome hout = hsess.decode(cxx_ws, std::span<uint8_t>(hdec, 6u));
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

            /* Tight 2-copy QR Version prior boundary distinguishing 34-codeword prior (333412) vs wrong 64-codeword prior (393216):
             * 36 wire bits at mag=2000 (each log_ratio_q16 = 64075 -> 36*64075 = 2,306,700; subtracting 333412 gives 1,973,288 > 30*65536=1,966,080;
             * subtracting wrong 393216 would give 1,913,484 < 1,966,080). At fa_bits=30, 34-codeword prior accepts while fa_bits=31 rejects! */
            int16_t qv_tight[36];
            for (uint32_t i = 0u; i < 36u; ++i) {
                const uint32_t b = (qvcw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                qv_tight[i] = b ? -2000 : 2000;
            }
            bobcat_verify_policy_t qpol_t{};
            CHECK(bobcat_verify_policy_init(&qpol_t) == BOBCAT_OK);
            qpol_t.fa_bits = 30u;
            qpol_t.odds_bits = 1u;
            qpol_t.looks = 1u;
            bobcat_rx_t qrx_acc{ &qpol_t, { qv_tight, 36u, 16u }, { nullptr, 0u, 0u } };
            qdec = 0xEEu;
            CHECK(bobcat_golay_short_decode_soft(&ctx, &qv, &qrx_acc, { w4_ws, 524288u }, { &qdec, 1u }, &qrep) == BOBCAT_OK);
            CHECK(qdec == v7 && qrep.verify.accepted == 1u);
            qpol_t.fa_bits = 31u;
            qdec = 0xEEu;
            CHECK(bobcat_golay_short_decode_soft(&ctx, &qv, &qrx_acc, { w4_ws, 524288u }, { &qdec, 1u }, &qrep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(qdec == 0xEEu);
        }

        /* B-2 & R1-P0-02: BOBCAT_CHECK_SYNC nonempty all-zero & split-sync rejection + positive control across POCSAG32, LDPC DATAC0, RFID Query & EPC */
        {
            int16_t zero_ref64[64]{};
            int16_t pos_ref64[64];
            int16_t split_ref64[64]{};
            for (size_t i = 0u; i < 64u; ++i) {
                pos_ref64[i] = 3200;
                split_ref64[i] = (i < 32u) ? 0 : 3200;
            }
            bobcat_verify_policy_t spol{};
            CHECK(bobcat_verify_policy_init(&spol) == BOBCAT_OK);
            spol.odds_bits = 4u;

            /* 1) POCSAG32: null ref, all-zero 32-ref, AND R1-P0-02 (32 zero sync + 32 positive trailing) MUST reject; positive control accepts */
            bobcat_golay_short_params_t ppoc{ BOBCAT_SHORT_POCSAG32, BOBCAT_SHORT_ML, 0u, 0u, 0u, 0ULL };
            const uint8_t m3[3] = { 0x12u, 0x34u, 0x50u };
            uint8_t cw4[4]{};
            CHECK(bobcat_golay_short_encode(&ctx, &ppoc, { m3, 3u }, { w4_ws, 524288u }, { cw4, 4u }) == BOBCAT_OK);
            int16_t pllr[32];
            for (uint32_t i = 0u; i < 32u; ++i) {
                pllr[i] = ((cw4[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -3200 : 3200;
            }
            bobcat_soft_result_t prep{};
            uint8_t pout[3];
            const bobcat_llr_t bad_poc_refs[3] = {
                { nullptr, 0u, 0u },
                { zero_ref64, 32u, 16u },
                { split_ref64, 64u, 16u },
            };
            for (const bobcat_llr_t &br : bad_poc_refs) {
                bobcat_rx_t prx{ &spol, { pllr, 32u, 16u }, br };
                memset(pout, 0xAA, sizeof(pout));
                memset(&prep, 0xCC, sizeof(prep));
                CHECK(bobcat_golay_short_decode_soft(&ctx, &ppoc, &prx, { w4_ws, 524288u }, { pout, 3u }, &prep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                for (size_t i = 0u; i < sizeof(pout); ++i) CHECK(pout[i] == 0xAAu);
                for (size_t i = 0u; i < sizeof(prep); ++i) CHECK(reinterpret_cast<const uint8_t *>(&prep)[i] == 0xCCu);
            }
            {
                bobcat_rx_t prx_ok{ &spol, { pllr, 32u, 16u }, { pos_ref64, 32u, 16u } };
                CHECK(bobcat_golay_short_decode_soft(&ctx, &ppoc, &prx_ok, { w4_ws, 524288u }, { pout, 3u }, &prep) == BOBCAT_OK);
                CHECK(memcmp(pout, m3, 3u) == 0 && prep.verify.accepted == 1u);
            }

            /* 2) LDPC DATAC0: nonempty all-zero ref rejects with zero mutation; positive control accepts */
            {
                bobcat_ldpc_hf_params_t pld{ BOBCAT_LDPC_DATAC0, 25u, 0u, 0u };
                const uint8_t dmsg[14] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE };
                uint8_t dcw[32]{};
                CHECK(bobcat_ldpc_hf_encode(&ctx, &pld, { dmsg, 14u }, { w4_ws, 524288u }, { dcw, 32u }) == BOBCAT_OK);
                int16_t dllr[256];
                for (uint32_t i = 0u; i < 256u; ++i) {
                    dllr[i] = ((dcw[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -3200 : 3200;
                }
                bobcat_verify_policy_t dpol = spol;
                dpol.required_checks |= BOBCAT_CHECK_SYNC;
                uint8_t dout[14];
                memset(dout, 0xBB, sizeof(dout));
                memset(&prep, 0xCC, sizeof(prep));
                bobcat_rx_t drx_zero{ &dpol, { dllr, 256u, 16u }, { zero_ref64, 32u, 16u } };
                CHECK(bobcat_ldpc_hf_decode(&ctx, &pld, &drx_zero, { w4_ws, 524288u }, { dout, 14u }, &prep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                for (size_t i = 0u; i < sizeof(dout); ++i) CHECK(dout[i] == 0xBBu);
                bobcat_rx_t drx_ok{ &dpol, { dllr, 256u, 16u }, { pos_ref64, 32u, 16u } };
                CHECK(bobcat_ldpc_hf_decode(&ctx, &pld, &drx_ok, { w4_ws, 524288u }, { dout, 14u }, &prep) == BOBCAT_OK);
                CHECK(memcmp(dout, dmsg, 14u) == 0 && prep.verify.accepted == 1u);
            }

            /* 3) RFID Query & EPC: nonempty all-zero ref rejects with zero mutation; positive controls accept */
            {
                bobcat_verify_policy_t rpol = spol;
                rpol.required_checks |= BOBCAT_CHECK_SYNC;
                bobcat_rfid_params_t prf{};
                prf.profile = BOBCAT_RFID_QUERY;
                const uint8_t qin[3] = { 0x80u, 0x00u, 0x00u };
                uint8_t qcw[3]{};
                CHECK(bobcat_rfid_encode(&ctx, &prf, { qin, 3u }, { w4_ws, 524288u }, { qcw, 3u }) == BOBCAT_OK);
                int16_t rllr[22];
                for (uint32_t i = 0u; i < 22u; ++i) {
                    rllr[i] = ((qcw[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -3200 : 3200;
                }
                uint8_t rout[3];
                memset(rout, 0xBB, sizeof(rout));
                bobcat_rx_t rrx_zero{ &rpol, { rllr, 22u, 16u }, { zero_ref64, 16u, 16u } };
                CHECK(bobcat_rfid_decode(&ctx, &prf, &rrx_zero, { w4_ws, 524288u }, { rout, 3u }, &prep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                for (size_t i = 0u; i < sizeof(rout); ++i) CHECK(rout[i] == 0xBBu);
                bobcat_rx_t rrx_ok{ &rpol, { rllr, 22u, 16u }, { pos_ref64, 16u, 16u } };
                CHECK(bobcat_rfid_decode(&ctx, &prf, &rrx_ok, { w4_ws, 524288u }, { rout, 3u }, &prep) == BOBCAT_OK);
                CHECK(memcmp(rout, qin, 3u) == 0);

                bobcat_rfid_params_t pepc{};
                pepc.profile = BOBCAT_RFID_EPC;
                pepc.line = { BOBCAT_FM0, 128u, 1u, 16u, 0u, 0u };
                const uint8_t epc_in[14] = { 0x30, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC };
                uint8_t epc_cw[32]{};
                CHECK(bobcat_rfid_encode(&ctx, &pepc, { epc_in, 14u }, { w4_ws, 524288u }, { epc_cw, 32u }) == BOBCAT_OK);
                int16_t ellr[256];
                for (uint32_t i = 0u; i < 256u; ++i) {
                    ellr[i] = ((epc_cw[i >> 3u] >> (7u - (i & 7u))) & 1u) ? -3200 : 3200;
                }
                uint8_t eout[14];
                memset(eout, 0xDD, sizeof(eout));
                bobcat_rx_t erx_zero{ &rpol, { ellr, 256u, 16u }, { zero_ref64, 16u, 16u } };
                CHECK(bobcat_rfid_decode(&ctx, &pepc, &erx_zero, { w4_ws, 524288u }, { eout, 14u }, &prep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                for (size_t i = 0u; i < sizeof(eout); ++i) CHECK(eout[i] == 0xDDu);
                bobcat_rx_t erx_ok{ &rpol, { ellr, 256u, 16u }, { pos_ref64, 16u, 16u } };
                CHECK(bobcat_rfid_decode(&ctx, &pepc, &erx_ok, { w4_ws, 524288u }, { eout, 14u }, &prep) == BOBCAT_OK);
                CHECK(memcmp(eout, epc_in, 14u) == 0);
            }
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
                const bobcat_status_t ist = bobcat_context_init(&ctx_isa, isa, 0u);
                if (!bobcat::is_isa_supported(isa)) {
                    CHECK(ist == BOBCAT_ERR_UNSUPPORTED_ISA);
                    continue;
                }
                CHECK(ist == BOBCAT_OK);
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
            CHECK(memcmp(sdec, cw, 160u) == 0 && srep.verify.accepted == 1u && srep.corrected == 52u && srep.trials == 64u);

            /* R1-P0-07: 49-error RS(160,64) requiring even erasure count e=2 (2*47 + 2 = 96 = r) across ALL supported ISAs! */
            static int16_t llrs49[160 * 8];
            for (size_t sym = 0u; sym < 160u; ++sym) {
                for (uint32_t b = 0u; b < 8u; ++b) {
                    const uint32_t bit = (cw[sym] >> (7u - b)) & 1u;
                    llrs49[sym * 8u + b] = bit ? -16000 : 16000;
                }
            }
            /* Ranks 0..1: 2 weak multi-bit (2-bit) symbol errors (mag=20 -> single-bit flip cannot fix them, e=2 erasure DOES fix them!)
             * Ranks 2..29: 28 clean decoys (mag=150)
             * Symbols 30..76: 47 1-bit errors (mag=200) -> total 49 errors (> t=48), 2 erased + 47 remaining => 2*47+2 = 96 <= r! */
            for (size_t sym = 0u; sym < 2u; ++sym) {
                for (uint32_t b = 6u; b < 8u; ++b) {
                    const int16_t orig = llrs49[sym * 8u + b];
                    llrs49[sym * 8u + b] = (orig > 0) ? -20 : 20;
                }
            }
            for (size_t sym = 2u; sym <= 29u; ++sym) {
                const int16_t orig = llrs49[sym * 8u + 7u];
                llrs49[sym * 8u + 7u] = (orig > 0) ? 150 : -150;
            }
            for (size_t sym = 30u; sym <= 76u; ++sym) {
                const int16_t orig = llrs49[sym * 8u + 7u];
                llrs49[sym * 8u + 7u] = (orig > 0) ? -200 : 200;
            }
            bobcat_rx_t rx49{ &pol, { llrs49, 160u * 8u, 16u }, { step3_ref, 64u, 16u } };
            for (uint32_t isa_u = BOBCAT_ISA_SCALAR; isa_u <= BOBCAT_ISA_NEON; ++isa_u) {
                const auto isa = static_cast<bobcat_isa_t>(isa_u);
                if (!bobcat::is_isa_supported(isa)) continue;
                bobcat_context_t ctx_i{};
                CHECK(bobcat_context_init(&ctx_i, isa, 0u) == BOBCAT_OK);
                memset(gdec, 0xCC, 160u);
                memset(sdec, 0xCC, 160u);
                bobcat_soft_result_t rep_g{}, rep_c{};
                CHECK(bobcat_rs1b_decode_soft(&ctx_i, &prs_gmd, &rx49, 1u, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { gdec, 160u }, &rep_g, 1u) == BOBCAT_OK);
                CHECK(memcmp(gdec, cw, 160u) == 0);
                CHECK(bobcat_rs1b_decode_soft(&ctx_i, &prs_gray, &rx49, 1u, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { sdec, 160u }, &rep_c, 1u) == BOBCAT_OK);
                CHECK(memcmp(sdec, cw, 160u) == 0 && rep_c.verify.accepted == 1u && rep_c.trials == 64u);
            }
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
            /* Erase ALL 128 parity bits and flip 2 weak payload bits so ordinary BP produces 0 candidates (UNCORRECTABLE)
             * and 48-D H48 + CRC-32C affine OSD-2 rescue MUST execute (trials >= 1177) to recover! */
            for (uint32_t pos = 128u; pos < 256u; ++pos) {
                llrs[pos] = 0;
            }
            llrs[51] = static_cast<int16_t>(-llrs[51] / 16);
            llrs[79] = static_cast<int16_t>(-llrs[79] / 16);
            bobcat_rx_t vrx{ nullptr, { llrs, 256u, 16u }, { step3_ref, 128u, 16u } };
            CHECK(bobcat_vara_hf_combine(&ctx_auto, vst, &r0, &vrx, { step3_ws, sizeof(step3_ws) }) == BOBCAT_OK);
            uint8_t out_pay[6]{};
            bobcat_soft_result_t vrep{};
            CHECK(bobcat_vara_hf_decode(&ctx_auto, vst, { step3_ws, sizeof(step3_ws) }, { out_pay, 6u }, &vrep) == BOBCAT_OK);
            CHECK(memcmp(out_pay, payload, 6u) == 0 && vrep.verify.accepted == 1u && vrep.trials >= 1177u);

            /* Pure noise must stay BOBCAT_ERR_UNCORRECTABLE / REJECTED with 0 output stores */
            CHECK(bobcat_vara_hf_init(&ctx_auto, &vp, &vpol, { st_buf, st_bytes }, &vst) == BOBCAT_OK);
            int16_t noise_llrs[256];
            for (uint32_t i = 0u; i < 256u; ++i) {
                noise_llrs[i] = static_cast<int16_t>(((i * 37u + 11u) % 19u) - 9);
            }
            bobcat_rx_t nrx{ nullptr, { noise_llrs, 256u, 16u }, { step3_ref, 128u, 16u } };
            CHECK(bobcat_vara_hf_combine(&ctx_auto, vst, &r0, &nrx, { step3_ws, sizeof(step3_ws) }) == BOBCAT_OK);
            memset(out_pay, 0xCC, sizeof(out_pay));
            memset(&vrep, 0x5A, sizeof(vrep));
            const bobcat_status_t nst = bobcat_vara_hf_decode(&ctx_auto, vst, { step3_ws, sizeof(step3_ws) }, { out_pay, 6u }, &vrep);
            CHECK(nst == BOBCAT_ERR_UNCORRECTABLE || nst == BOBCAT_ERR_REJECTED_UNVERIFIED);
            for (size_t i = 0u; i < 6u; ++i) CHECK(out_pay[i] == 0xCCu);
            for (size_t i = 0u; i < sizeof(vrep); ++i) CHECK(reinterpret_cast<const uint8_t *>(&vrep)[i] == 0x5Au);
        }

        /* 5. Wave-4 R2 Comprehensive P0/P1 Regression Suite */
        /* R1-P0-01: OSD BOBCAT_OSD_FLAG_DMIN_TAIL requires >= 32 post-scale nonzero reference observations (all 3 presets, direct & Plan) */
        {
            const uint32_t dmin_profs[3] = { BOBCAT_OSD_EBCH128, BOBCAT_OSD_QR1H, BOBCAT_OSD_QR2H };
            const uint32_t dmin_ns[3]    = { 128u, 208u, 352u };
            const uint32_t dmin_ks[3]    = {  64u,  72u, 128u };
            const uint32_t dmin_ord[3]   = {   2u,   1u,   1u };
            bobcat_verify_policy_t dpol{};
            CHECK(bobcat_verify_policy_init(&dpol) == BOBCAT_OK);
            dpol.fa_bits = 20u;
            dpol.odds_bits = 6u;
            dpol.looks = 1u;

            for (size_t pi = 0u; pi < 3u; ++pi) {
                bobcat_osd_params_t op{};
                op.profile = dmin_profs[pi];
                op.order = dmin_ord[pi];
                op.n = dmin_ns[pi];
                op.k = dmin_ks[pi];
                op.flags = BOBCAT_OSD_FLAG_DMIN_TAIL;

                const size_t k_bytes = op.k / 8u;
                const size_t n_bytes = op.n / 8u;
                uint8_t msg[16]{}, cw[44]{};
                for (size_t j = 0u; j < k_bytes; ++j) msg[j] = static_cast<uint8_t>(0xA1u + j * 13u + pi);
                CHECK(bobcat_osd_encode(&ctx_auto, &op, { msg, k_bytes }, { step3_ws, sizeof(step3_ws) }, { cw, n_bytes }) == BOBCAT_OK);
                int16_t llrs[352];
                for (uint32_t b = 0u; b < op.n; ++b) {
                    llrs[b] = ((cw[b >> 3u] >> (7u - (b & 7u))) & 1u) ? -4096 : 4096;
                }

                /* Plan geometry must include BOBCAT_CHECK_SYNC (R1-P1-04) */
                const bobcat_plan_spec_t dspec = bobcat_plan_for_osd(&op);
                size_t pbytes = 0u;
                CHECK(bobcat_plan_storage_bytes(&dspec, &pbytes) == BOBCAT_OK && pbytes <= 16384u);
                alignas(64) uint8_t pmem[16384];
                const bobcat_plan_t *dplan = nullptr;
                CHECK(bobcat_plan_init(&ctx_auto, &dspec, { pmem, pbytes }, &dplan) == BOBCAT_OK);
                bobcat_geometry_t dg{};
                CHECK(bobcat_plan_geometry(dplan, &dg) == BOBCAT_OK);
                CHECK((dg.mandatory_checks & BOBCAT_CHECK_SYNC) != 0u);

                /* 31 nonzero + 1 zero => MUST REJECT (both direct and Plan); 32 nonzero => ACCEPTS with BOBCAT_V_EXPERIMENTAL! */
                int16_t ref31[32]{}, ref32[32]{}, ref_scaled_zero[32]{};
                for (int r = 0; r < 31; ++r) ref31[r] = 4096;
                ref31[31] = 0;
                for (int r = 0; r < 32; ++r) {
                    ref32[r] = 4096;
                    ref_scaled_zero[r] = (r == 31) ? 1 : 4096; // scale 1/256 rounds 1 -> 0!
                }

                uint8_t out[16];
                bobcat_soft_result_t rep{};
                bobcat_rx_t rx31{ &dpol, { llrs, op.n, 16u }, { ref31, 32u, 16u } };
                memset(out, 0xCC, sizeof(out));
                CHECK(bobcat_osd_decode(&ctx_auto, &op, &rx31, { step3_ws, sizeof(step3_ws) }, { out, k_bytes }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(out[0] == 0xCCu);
                CHECK(bobcat_plan_decode_soft(dplan, &rx31, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { out, k_bytes }, &rep, 1u) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(out[0] == 0xCCu);

                /* Scale-to-zero boundary: llr_scale_q16 = 256 makes ref=1 scale to 0 -> only 31 post-scale nonzeros -> REJECT */
                bobcat_verify_policy_t dpol_s = dpol;
                dpol_s.llr_scale_q16 = 256u;
                bobcat_rx_t rx_sz{ &dpol_s, { llrs, op.n, 16u }, { ref_scaled_zero, 32u, 16u } };
                CHECK(bobcat_osd_decode(&ctx_auto, &op, &rx_sz, { step3_ws, sizeof(step3_ws) }, { out, k_bytes }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);

                bobcat_rx_t rx32{ &dpol, { llrs, op.n, 16u }, { ref32, 32u, 16u } };
                CHECK(bobcat_osd_decode(&ctx_auto, &op, &rx32, { step3_ws, sizeof(step3_ws) }, { out, k_bytes }, &rep) == BOBCAT_OK);
                CHECK(memcmp(out, msg, k_bytes) == 0 && (rep.verify.flags & BOBCAT_V_EXPERIMENTAL) != 0u);
                memset(out, 0xEE, sizeof(out));
                CHECK(bobcat_plan_decode_soft(dplan, &rx32, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { out, k_bytes }, &rep, 1u) == BOBCAT_OK);
                CHECK(memcmp(out, msg, k_bytes) == 0 && (rep.verify.flags & BOBCAT_V_EXPERIMENTAL) != 0u);
            }
        }

        /* R1-P0-08: Freeze canonical BT15 Vector A (+61, accept) & Vector B (-8, reject) across all supported ISAs */
        {
            const int16_t vec_a[15] = { 565, 588, 425, 536, 163, 594, 305, 577, 558, 553, 358, 288, 656, 285, 673 };
            const int16_t vec_b[15] = { 405, 1076, 192, 507, 579, 630, 307, 729, 223, 261, 785, 342, 394, 1000, 300 };
            int16_t strong_ref[64];
            for (int i = 0; i < 64; ++i) strong_ref[i] = 4096;
            bobcat_golay_short_params_t p_bt15{ BOBCAT_SHORT_BT15, BOBCAT_SHORT_ML, 0u, 0u, 0u, 0ULL };
            bobcat_verify_policy_t bt_pol{};
            CHECK(bobcat_verify_policy_init(&bt_pol) == BOBCAT_OK);
            bt_pol.fa_bits = 20u;
            bt_pol.odds_bits = 0u;
            bt_pol.looks = 1u;
            bobcat_rx_t rx_a{ &bt_pol, { vec_a, 15u, 16u }, { strong_ref, 64u, 16u } };
            bobcat_rx_t rx_b{ &bt_pol, { vec_b, 15u, 16u }, { strong_ref, 64u, 16u } };
            for (uint32_t isa_u = BOBCAT_ISA_SCALAR; isa_u <= BOBCAT_ISA_NEON; ++isa_u) {
                const auto isa = static_cast<bobcat_isa_t>(isa_u);
                if (!bobcat::is_isa_supported(isa)) continue;
                bobcat_context_t ci{};
                CHECK(bobcat_context_init(&ci, isa, 0u) == BOBCAT_OK);
                uint8_t out2[2]{};
                bobcat_soft_result_t ra{}, rb{}, db{};
                CHECK(bobcat_golay_short_decode_soft(&ci, &p_bt15, &rx_a, { step3_ws, sizeof(step3_ws) }, { out2, 2u }, &ra) == BOBCAT_OK);
                CHECK(ra.verify.log_post_ratio == 61 && ra.verify.accepted == 1u);
                memset(out2, 0xCC, 2u);
                CHECK(bobcat_golay_short_decode_soft(&ci, &p_bt15, &rx_b, { step3_ws, sizeof(step3_ws) }, { out2, 2u }, &rb) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(out2[0] == 0xCCu && out2[1] == 0xCCu);
                CHECK(bobcat_workspace_soft_diag({ step3_ws, sizeof(step3_ws) }, &db) == BOBCAT_OK);
                CHECK(db.verify.log_post_ratio == -8 && db.verify.accepted == 0u);
            }
        }

        /* R1-P0-09: VARA k=128 rate 1/2 sweep-1 counterexample MUST complete >= 2 sweeps before early exit */
        {
            bobcat_vara_hf_params_t vp{ 128u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x55AAu, 9u };
            bobcat_verify_policy_t vpol{};
            CHECK(bobcat_verify_policy_init(&vpol) == BOBCAT_OK);
            vpol.fa_bits = 24u;
            vpol.odds_bits = 20u;
            vpol.looks = 40u;
            alignas(64) uint8_t st_buf[65536];
            size_t st_bytes = 0u;
            CHECK(bobcat_vara_hf_state_bytes(&vp, &st_bytes) == BOBCAT_OK && st_bytes <= sizeof(st_buf));
            bobcat_vara_state_t *vst = nullptr;
            CHECK(bobcat_vara_hf_init(&ctx_auto, &vp, &vpol, { st_buf, st_bytes }, &vst) == BOBCAT_OK);
            const uint8_t pay[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
            uint8_t tx[32]{};
            bobcat_round_t r0{ BOBCAT_HF_DATA, 0u, 0u, 0x55AAu, 9u, 128u, BOBCAT_RATE_1_2 };
            CHECK(bobcat_vara_hf_encode(&ctx_auto, &vp, &r0, { pay, 6u }, { step3_ws, sizeof(step3_ws) }, { tx, 32u }) == BOBCAT_OK);
            int16_t llrs[256];
            for (uint32_t i = 0u; i < 256u; ++i) {
                const uint32_t bit = (tx[i >> 3u] >> (7u - (i & 7u))) & 1u;
                const int16_t mag = (i == 144u) ? 113 : 60;
                llrs[i] = bit ? static_cast<int16_t>(-mag) : mag;
            }
            bobcat_rx_t rx{ nullptr, { llrs, 256u, 16u }, { step3_ref, 128u, 16u } };
            CHECK(bobcat_vara_hf_combine(&ctx_auto, vst, &r0, &rx, { step3_ws, sizeof(step3_ws) }) == BOBCAT_OK);
            uint8_t dec[6]{};
            bobcat_soft_result_t rep{}, diag{};
            const bobcat_status_t vst_s1 = bobcat_vara_hf_decode(&ctx_auto, vst, { step3_ws, sizeof(step3_ws) }, { dec, 6u }, &rep);
            if (vst_s1 == BOBCAT_OK) {
                CHECK(memcmp(dec, pay, 6u) == 0 && rep.iterations >= 2u);
            } else {
                CHECK(vst_s1 == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(bobcat_workspace_soft_diag({ step3_ws, sizeof(step3_ws) }, &diag) == BOBCAT_OK);
                CHECK(diag.iterations >= 2u);
            }
        }

        /* R1-P0-11: ADS-B weight-6 rival counterexample (1024:1 gate MUST reject because weight-6 valid rival caps odds <= 64:1) */
        {
            bobcat_context_t ctx_adsb{};
            CHECK(bobcat_context_init(&ctx_adsb, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
            bobcat_adsb_params_t ap{ BOBCAT_EXPERIMENTAL_ADSB, 0xABCDEFu, 1u, BOBCAT_NO_INDEX, 0u };
            const uint8_t ad_in[11] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu };
            uint8_t ad_cw[14]{};
            CHECK(bobcat_adsb_encode(&ctx_adsb, &ap, { ad_in, 11u }, { step3_ws, sizeof(step3_ws) }, { ad_cw, 14u }) == BOBCAT_OK);
            int16_t ad_llr[112], ad_sums[112], ad_ref[16];
            for (int i = 0; i < 112; ++i) {
                const uint32_t bit = (ad_cw[i >> 3] >> (7 - (i & 7))) & 1u;
                const bool weak = (i == 47 || i == 53 || i == 54 || i == 57 || i == 98 || (i >= 103 && i <= 111));
                const int16_t mag = weak ? 256 : 30720;
                ad_llr[i] = bit ? static_cast<int16_t>(-mag) : mag;
                ad_sums[i] = 4096;
            }
            for (int i = 0; i < 16; ++i) ad_ref[i] = 4096;
            bobcat_verify_policy_t apol{};
            CHECK(bobcat_verify_policy_init(&apol) == BOBCAT_OK);
            apol.fa_bits = 24u;
            apol.odds_bits = 10u; // 1024:1 required; weight-6 rival has 2^-6 => max 64:1!
            apol.looks = 1u;
            bobcat_rx_t arx{ &apol, { ad_llr, 112u, 16u }, { ad_ref, 16u, 16u } };
            uint8_t aout[14];
            memset(aout, 0xCC, sizeof(aout));
            bobcat_soft_result_t arep{}, adiag{};
            CHECK(bobcat_adsb_decode(&ctx_adsb, &ap, &arx, { ad_sums, sizeof(ad_sums) }, { step3_ws, sizeof(step3_ws) }, { aout, 14u }, &arep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            for (size_t i = 0u; i < 14u; ++i) CHECK(aout[i] == 0xCCu);
            CHECK(bobcat_workspace_soft_diag({ step3_ws, sizeof(step3_ws) }, &adiag) == BOBCAT_OK);
            CHECK(adiag.verify.accepted == 0u && adiag.verify.log_post_ratio <= (7LL * 65536LL));
        }

        /* R1-P0-06, R1-P1-07/08/09: HfSession failed re-init preserves live state + temp Context + C++20 multi-word RS Plan + stale diag clearing */
        {
            bobcat::soft_decision::Context ctmp;
            CHECK(bobcat::soft_decision::Context::create(&ctmp) == BOBCAT_OK);
            static bobcat::soft_decision::Workspace<2097152u> ws_buf;
            bobcat::soft_decision::WorkspaceView ws_c = ws_buf.view();
            bobcat_vara_hf_params_t vp_ok{ 128u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x7777u, 1u };
            bobcat_verify_policy_t hpol = bobcat::soft_decision::default_verify_policy();
            hpol.fa_bits = 24u; hpol.odds_bits = 20u; hpol.looks = 40u;
            bobcat::soft_decision::HfSession<128u> sess;
            {
                bobcat::soft_decision::Context short_lived;
                CHECK(bobcat::soft_decision::Context::create(&short_lived) == BOBCAT_OK);
                CHECK(sess.init(short_lived, vp_ok, hpol) == BOBCAT_OK);
            }
            bobcat_round_t r0{ BOBCAT_HF_DATA, 0u, 0u, 0x7777u, 1u, 128u, BOBCAT_RATE_1_2 };
            const uint8_t msg[6] = { 1, 2, 3, 4, 5, 6 };
            uint8_t tx[32]{};
            CHECK(bobcat_vara_hf_encode(ctmp.raw(), &vp_ok, &r0, { msg, 6u }, ws_c.rw(), { tx, 32u }) == BOBCAT_OK);
            int16_t llrs[256], ref128[128];
            for (int i = 0; i < 256; ++i) llrs[i] = ((tx[i >> 3] >> (7 - (i & 7))) & 1u) ? -2400 : 2400;
            for (int i = 0; i < 128; ++i) ref128[i] = 2400;
            CHECK(sess.combine(r0, bobcat::soft_decision::llr_span(std::span<const int16_t>(llrs, 256u)), ws_c, bobcat::soft_decision::llr_span(std::span<const int16_t>(ref128, 128u))) == BOBCAT_OK);

            /* Failed re-init MUST NOT destroy live session state! */
            bobcat_vara_hf_params_t vp_bad{ 999u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x7777u, 1u };
            CHECK(sess.init(ctmp, vp_bad, hpol) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
            uint8_t dec6[6]{};
            const bobcat::soft_decision::SoftOutcome ho = sess.decode(ws_c, std::span<uint8_t>(dec6, 6u));
            CHECK(ho.accepted() && memcmp(dec6, msg, 6u) == 0);

            /* C++20 multi-word RS Plan + min_looks == words (R1-P1-04, R1-P1-07) */
            bobcat_rs1b_params_t prs{ 44u, 28u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE };
            bobcat::soft_decision::Plan<4096u> rs_plan;
            CHECK(rs_plan.init(ctmp, bobcat_plan_for_rs1b(&prs, 2u)) == BOBCAT_OK);
            CHECK(rs_plan.geometry().min_looks == 2u && rs_plan.geometry().max_batch == 2u);
            uint8_t rmsg[56], rcw[88]{}, rhdec[88]{}, rsdec[88]{};
            for (size_t i = 0u; i < 56u; ++i) rmsg[i] = static_cast<uint8_t>(0x31u + i);
            CHECK(rs_plan.encode(std::span<const uint8_t>(rmsg, 56u), ws_c, std::span<uint8_t>(rcw, 88u)) == BOBCAT_OK);
            bobcat_hard_result_t hreps[2]{};
            CHECK(rs_plan.decode_batch(std::span<const uint8_t>(rcw, 88u), ws_c, std::span<uint8_t>(rhdec, 88u), std::span<bobcat_hard_result_t>(hreps, 2u)) == BOBCAT_OK);
            CHECK(memcmp(rhdec, rcw, 88u) == 0);

            /* R2-P2-01 + R2-P1-03: Unambiguous 4-arg decode(..., {}) AND copied PlanView live geometry check across Plan reinit! */
            bobcat::soft_decision::Plan<4096u> rs1_plan;
            CHECK(rs1_plan.init(ctmp, bobcat_plan_for_rs1b(&prs, 1u)) == BOBCAT_OK);
            const bobcat::soft_decision::PlanView stale_view = rs1_plan.view();
            const bobcat::soft_decision::HardOutcome ho_unamb = rs1_plan.decode(std::span<const uint8_t>(rcw, 44u), ws_c, std::span<uint8_t>(rhdec, 44u), {});
            CHECK(ho_unamb.ok() && memcmp(rhdec, rcw, 44u) == 0);
            CHECK(rs1_plan.init(ctmp, bobcat_plan_for_rs1b(&prs, 2u)) == BOBCAT_OK);

            int16_t rllr[2][44 * 8];
            for (size_t w = 0u; w < 2u; ++w) {
                for (size_t b = 0u; b < 44u * 8u; ++b) {
                    const uint32_t bit = (rcw[w * 44u + (b >> 3u)] >> (7u - (b & 7u))) & 1u;
                    rllr[w][b] = bit ? -4608 : 4608;
                }
            }
            bobcat_verify_policy_t rpol = bobcat::soft_decision::default_verify_policy();
            rpol.looks = 2u; rpol.odds_bits = 6u;
            bobcat_rx_t rxs[2] = {
                { &rpol, { rllr[0], 352u, 16u }, { ref128, 32u, 16u } },
                { &rpol, { rllr[1], 352u, 16u }, { ref128, 32u, 16u } }
            };
            bobcat_soft_result_t sreps[2]{};
            /* Stale copied PlanView (cached max_batch=1) must query live max_batch=2 and reject rx_batch size 1! */
            CHECK(stale_view.decode_soft_batch(std::span<const bobcat_rx_t>(rxs, 1u), ws_c, std::span<uint8_t>(rsdec, 88u), std::span<bobcat_soft_result_t>(sreps, 2u)) == BOBCAT_ERR_INVALID_ARG);
            CHECK(rs_plan.decode_soft_batch(std::span<const bobcat_rx_t>(rxs, 2u), ws_c, std::span<uint8_t>(rsdec, 88u), std::span<bobcat_soft_result_t>(sreps, 2u)) == BOBCAT_OK);
            CHECK(memcmp(rsdec, rcw, 88u) == 0 && sreps[0].verify.accepted == 1u && sreps[1].verify.accepted == 1u);
            /* Wrong rx_batch length must fail closed without OOB */
            CHECK(rs_plan.decode_soft_batch(std::span<const bobcat_rx_t>(rxs, 1u), ws_c, std::span<uint8_t>(rsdec, 88u), std::span<bobcat_soft_result_t>(sreps, 2u)) == BOBCAT_ERR_INVALID_ARG);

            /* R2-P1-01 / R3-P2-05: Nested RS1B soft LLR aliasing workspace must preserve ALL 704 aliased bytes! */
            uint8_t ws_alias_snap[704]{};
            for (size_t i = 0u; i < sizeof(ws_alias_snap); ++i) {
                static_cast<uint8_t *>(ws_c.rw().data)[i] = static_cast<uint8_t>((i * 37u + 0x7Eu) & 0xFFu);
            }
            memcpy(ws_alias_snap, ws_c.rw().data, sizeof(ws_alias_snap));
            bobcat_rx_t rx_alias[2] = {
                { &rpol, { ws_c.rw().data, 352u, 16u }, { ref128, 32u, 16u } },
                { &rpol, { rllr[1], 352u, 16u }, { ref128, 32u, 16u } }
            };
            CHECK(rs_plan.decode_soft_batch(std::span<const bobcat_rx_t>(rx_alias, 2u), ws_c, std::span<uint8_t>(rsdec, 88u), std::span<bobcat_soft_result_t>(sreps, 2u)) == BOBCAT_ERR_OVERLAP);
            CHECK(memcmp(ws_c.rw().data, ws_alias_snap, sizeof(ws_alias_snap)) == 0);

            /* R1-P1-08, R2-P1-02, R3-P1-01 & R3-P1-02: Diagnostic lifetime across RS1B soft invalid erasures, hard decode & planned VARA! */
            rpol.odds_bits = 30u;
            rpol.llr_scale_q16 = 8192u;
            rpol.log_h0_h1_q16 = 24 * 65536;
            CHECK(rs_plan.decode_soft_batch(std::span<const bobcat_rx_t>(rxs, 2u), ws_c, std::span<uint8_t>(rsdec, 88u), std::span<bobcat_soft_result_t>(sreps, 2u)) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            bobcat_soft_result_t sdiag{}, sdiag_before{};
            CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag_before) == BOBCAT_OK);

            /* R3-P1-01: Invalid RS1B soft erasure mask (0x42 in GMD & 0-bit mask in BIT_ERASURES) returns INVALID_ARG WITHOUT clobbering workspace diag! */
            uint8_t bad_er[88]{};
            bad_er[5] = 0x42u;
            CHECK(bobcat_rs1b_decode_soft(ctmp.raw(), &prs, rxs, 2u, { bad_er, 88u }, ws_c.rw(), { rsdec, 88u }, sreps, 2u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_OK && memcmp(&sdiag, &sdiag_before, sizeof(sdiag)) == 0);
            bobcat_rs1b_params_t rsp_bit{ 155u, 125u, 0x11Du, 1u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_BIT_ERASURES };
            uint8_t zero_er[155]{}, out155[155]{};
            int16_t llr155[155 * 8]{};
            bobcat_rx_t rx155{ &rpol, { llr155, 155u * 8u, 16u }, { ref128, 32u, 16u } };
            CHECK(bobcat_rs1b_decode_soft(ctmp.raw(), &rsp_bit, &rx155, 1u, { zero_er, 155u }, ws_c.rw(), { out155, 155u }, &sreps[0], 1u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_OK && memcmp(&sdiag, &sdiag_before, sizeof(sdiag)) == 0);

            /* R3-P1-02: Planned VARA-HF decode checks overlap before workspace diag clear, and clears diag on semantic INVALID_ARG (255 != 256 obs)! */
            {
                bobcat_vara_hf_params_t vp_pl{ 128u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x1122u, 0x3344u };
                const bobcat_plan_spec_t vspec = bobcat_plan_for_vara_hf(&vp_pl);
                size_t vp_bytes = 0u;
                CHECK(bobcat_plan_storage_bytes(&vspec, &vp_bytes) == BOBCAT_OK);
                alignas(64) uint8_t vp_mem[4096]{};
                CHECK(vp_bytes <= sizeof(vp_mem));
                const bobcat_plan_t *vplan = nullptr;
                CHECK(bobcat_plan_init(ctmp.raw(), &vspec, { vp_mem, vp_bytes }, &vplan) == BOBCAT_OK && vplan != nullptr);
                bobcat_verify_policy_t vpol_pl = bobcat::soft_decision::default_verify_policy();
                int16_t vllr256[256]{};
                bobcat_rx_t vrx_bad{ &vpol_pl, { vllr256, 255u, 16u }, { ref128, 32u, 16u } };
                uint8_t vout6[6]{};
                bobcat_soft_result_t vrep_pl{};
                // Overlap between output and workspace must return OVERLAP without clobbering workspace diag
                CHECK(bobcat_plan_decode_soft(vplan, &vrx_bad, { nullptr, 0u }, ws_c.rw(), { ws_c.rw().data, 6u }, &vrep_pl, 1u) == BOBCAT_ERR_OVERLAP);
                CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_OK && memcmp(&sdiag, &sdiag_before, sizeof(sdiag)) == 0);
                // Non-overlapping semantic INVALID_ARG (255 != 256 obs) MUST clear stale workspace diag
                CHECK(bobcat_plan_decode_soft(vplan, &vrx_bad, { nullptr, 0u }, ws_c.rw(), { vout6, 6u }, &vrep_pl, 1u) == BOBCAT_ERR_INVALID_ARG);
                CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_ERR_BAD_STATE);
            }

            /* Re-seed stale diag then verify hard RS1B invalid erasure clears it */
            CHECK(rs_plan.decode_soft_batch(std::span<const bobcat_rx_t>(rxs, 2u), ws_c, std::span<uint8_t>(rsdec, 88u), std::span<bobcat_soft_result_t>(sreps, 2u)) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_OK);
            CHECK(rs_plan.decode_batch(std::span<const uint8_t>(rcw, 88u), ws_c, std::span<uint8_t>(rhdec, 88u), std::span<bobcat_hard_result_t>(hreps, 2u), std::span<const uint8_t>(bad_er, 88u)) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_ERR_BAD_STATE);

            /* Re-seed stale diag then verify bobcat_verify clears it too */
            CHECK(rs_plan.decode_soft_batch(std::span<const bobcat_rx_t>(rxs, 2u), ws_c, std::span<uint8_t>(rsdec, 88u), std::span<bobcat_soft_result_t>(sreps, 2u)) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_OK);
            bobcat_candidate_t vc[2] = { { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u }, { -1310720, -1310720, 1u, BOBCAT_CHECK_REENCODE, 0u, 0u } };
            bobcat_evidence_t vev{ BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1310720 };
            bobcat_verify_policy_t vpol2 = bobcat::soft_decision::default_verify_policy();
            vpol2.odds_bits = 19u;
            bobcat_verify_result_t vres{};
            CHECK(bobcat_verify(ctmp.raw(), &vpol2, &vev, vc, 2u, ws_c.rw(), &vres) == BOBCAT_OK && vres.accepted == 1u);
            CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_ERR_BAD_STATE);

            /* R2-P1-06: OSD encode with payload matching soft diag magic (0x4243534F46544447) must NOT forge workspace diagnostics! */
            bobcat_osd_params_t op_mag{ BOBCAT_OSD_EBCH128, 2u, 128u, 64u, 0u, { nullptr, 0u } };
            const uint8_t magic_pay[8] = { 0x47u, 0x44u, 0x54u, 0x46u, 0x4Fu, 0x53u, 0x43u, 0x42u };
            uint8_t magic_cw[16]{};
            CHECK(bobcat_osd_encode(ctmp.raw(), &op_mag, { magic_pay, 8u }, ws_c.rw(), { magic_cw, 16u }) == BOBCAT_OK);
            CHECK(bobcat_workspace_soft_diag(ws_c.ro(), &sdiag) == BOBCAT_ERR_BAD_STATE);
        }

        /* R1-P1-02/03 & S4-P1-16: Custom OSD plan generator overlap, custom cell 0x7e7fd086 calibration digest & invalid plan arenas */
        {
            alignas(8) uint8_t gen_bytes[8] = { 0xFFu, 0x81u, 0x00u, 0x43u, 0x00u, 0x25u, 0x00u, 0x19u };
            bobcat_osd_params_t cop{ BOBCAT_OSD_CUSTOM, 0u, 16u, 4u, 0u, { gen_bytes, sizeof(gen_bytes) } };
            const bobcat_plan_spec_t cspec = bobcat_plan_for_osd(&cop);
            size_t pbytes = 0u;
            CHECK(bobcat_plan_storage_bytes(&cspec, &pbytes) == BOBCAT_OK);
            /* Overlap between out_bytes and custom generator in storage_bytes -> BOBCAT_ERR_OVERLAP */
            CHECK(bobcat_plan_storage_bytes(&cspec, reinterpret_cast<size_t *>(gen_bytes)) == BOBCAT_ERR_OVERLAP);
            /* Overlap between storage and custom generator in plan_init -> BOBCAT_ERR_OVERLAP */
            alignas(64) uint8_t overlap_buf[16384];
            alignas(64) uint8_t overlap_snap[16384];
            CHECK(pbytes <= sizeof(overlap_buf));
            memset(overlap_buf, 0x5Du, sizeof(overlap_buf));
            memcpy(overlap_buf, gen_bytes, sizeof(gen_bytes));
            memcpy(overlap_snap, overlap_buf, sizeof(overlap_buf));
            bobcat_osd_params_t cop_ov = cop;
            cop_ov.generator = { overlap_buf, sizeof(gen_bytes) };
            const bobcat_plan_spec_t cspec_ov = bobcat_plan_for_osd(&cop_ov);
            const bobcat_plan_t *bad_p = nullptr;
            CHECK(bobcat_plan_init(&ctx_auto, &cspec_ov, { overlap_buf, sizeof(overlap_buf) }, &bad_p) == BOBCAT_ERR_OVERLAP && bad_p == nullptr);
            CHECK(memcmp(overlap_buf, overlap_snap, sizeof(overlap_buf)) == 0);

            /* Invalid arenas: undersized, misaligned, overlapping out_plan (R3-P2-05: check ALL bytes!) */
            alignas(64) uint8_t pbuf[16384];
            alignas(64) uint8_t pbuf_snap[16384];
            CHECK(pbytes <= sizeof(pbuf));
            memset(pbuf, 0xA5, sizeof(pbuf));
            memcpy(pbuf_snap, pbuf, sizeof(pbuf));
            CHECK(bobcat_plan_init(&ctx_auto, &cspec, { pbuf, pbytes - 1u }, &bad_p) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
            CHECK(bobcat_plan_init(&ctx_auto, &cspec, { pbuf + 1u, pbytes }, &bad_p) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
            CHECK(bobcat_plan_init(&ctx_auto, &cspec, { pbuf, pbytes }, reinterpret_cast<const bobcat_plan_t **>(pbuf)) == BOBCAT_ERR_OVERLAP);
            CHECK(memcmp(pbuf, pbuf_snap, sizeof(pbuf)) == 0);

            /* Registered OSD_CUSTOM_16_4_O0_B2_L1 cell via Plan TAIL_CELL (R1-P1-03) */
            bobcat_verify_policy_t cpol{};
            CHECK(bobcat_verify_policy_init(&cpol) == BOBCAT_OK);
            cpol.tail_mode = BOBCAT_TAIL_CELL;
            cpol.fa_bits = 20u;
            cpol.odds_bits = 2u;
            cpol.looks = 1u;
            const bobcat::verify::DecoderCellSpec ctag = bobcat::verify::make_osd_cell_tag(cop.profile, cop.n, cop.k, cop.order, gen_bytes, sizeof(gen_bytes));
            cpol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(ctag, &cpol);
            CHECK(cpol.calibration_id == 0x7e7fd086u);

            const bobcat_plan_t *cplan = nullptr;
            CHECK(bobcat_plan_init(&ctx_auto, &cspec, { pbuf, pbytes }, &cplan) == BOBCAT_OK && cplan != nullptr);
            /* Destroy caller generator buffer after plan init to confirm deep copy + cached cell digest! */
            memset(gen_bytes, 0, sizeof(gen_bytes));
            const uint8_t cmsg = 0xB0u;
            uint8_t ccw[2]{};
            CHECK(bobcat_plan_encode(cplan, { &cmsg, 1u }, { step3_ws, sizeof(step3_ws) }, { ccw, 2u }) == BOBCAT_OK);
            int16_t cllr[16];
            for (int i = 0; i < 16; ++i) cllr[i] = ((ccw[i >> 3] >> (7 - (i & 7))) & 1u) ? -3200 : 3200;
            bobcat_rx_t crx{ &cpol, { cllr, 16u, 16u }, { step3_ref, 24u, 16u } };
            uint8_t cdec = 0xEEu;
            bobcat_soft_result_t crep{};
            CHECK(bobcat_plan_decode_soft(cplan, &crx, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { &cdec, 1u }, &crep, 1u) == BOBCAT_OK);
            CHECK(cdec == cmsg && crep.verify.accepted == 1u);
        }

        /* R1-P1-13: RS1B single-word & 2-word batch failure diagnostics report exact erased_used (incl. e > r excess erasures) */
        {
            bobcat_rs1b_params_t prs{ 16u, 10u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, 0u };
            uint8_t cw[32]{}, er[32]{}, out[32]{};
            bobcat_hard_result_t hrep[2]{}, hdiag[2]{};
            size_t dcnt = 0u;
            /* 1-word excess erasures (7 > r=6): erased_used == 7u */
            for (int i = 0; i < 7; ++i) er[i] = 0xFFu;
            CHECK(bobcat_rs1b_decode(&ctx_auto, &prs, 1u, { cw, 16u }, { er, 16u }, { step3_ws, sizeof(step3_ws) }, { out, 16u }, hrep, 1u) == BOBCAT_ERR_UNCORRECTABLE);
            CHECK(bobcat_workspace_hard_diag({ step3_ws, sizeof(step3_ws) }, hdiag, 2u, &dcnt) == BOBCAT_OK && dcnt == 1u);
            CHECK(hdiag[0].erased_used == 7u && hdiag[0].status == static_cast<int32_t>(BOBCAT_ERR_UNCORRECTABLE));

            /* 2-word batch: word 0 has 2 erasures + 3 errors (2*3+2=8 > 6 -> uncorrectable), word 1 clean with 1 erasure */
            memset(er, 0, sizeof(er));
            er[0] = 0xFFu; er[1] = 0xFFu;
            cw[2] ^= 0x11u; cw[3] ^= 0x22u; cw[4] ^= 0x33u;
            er[16] = 0xFFu;
            CHECK(bobcat_rs1b_decode(&ctx_auto, &prs, 2u, { cw, 32u }, { er, 32u }, { step3_ws, sizeof(step3_ws) }, { out, 32u }, hrep, 2u) == BOBCAT_ERR_UNCORRECTABLE);
            CHECK(bobcat_workspace_hard_diag({ step3_ws, sizeof(step3_ws) }, hdiag, 2u, &dcnt) == BOBCAT_OK && dcnt == 2u);
            CHECK(hdiag[0].erased_used == 2u && hdiag[0].status == static_cast<int32_t>(BOBCAT_ERR_UNCORRECTABLE));
            CHECK(hdiag[1].erased_used == 1u && hdiag[1].status == static_cast<int32_t>(BOBCAT_OK));
        }
        /* R6: Zero-init effort knobs, (SIZE_MAX>>1)+1 width=16 LLR wrap-around, bobcat_decoded_bytes & extreme logadd */
        {
            const size_t wrap_cnt = (SIZE_MAX >> 1u) + 1u;
            bobcat_verify_policy_t wpol{};
            CHECK(bobcat_verify_policy_init(&wpol) == BOBCAT_OK);
            bobcat_rx_t wrx{ &wpol, { step3_ref, wrap_cnt, 16u }, bobcat_llr_empty() };
            uint8_t wout[64];
            memset(wout, 0xA5, sizeof(wout));
            bobcat_soft_result_t wrep{};

            bobcat_qr_model2_params_t p_qr{};
            p_qr.version = 1u;
            p_qr.ec_level = BOBCAT_QR_EC_L;
            p_qr.input_kind = BOBCAT_QR_INPUT_GRID_LLRS;
            CHECK(bobcat_qr_model2_decode_soft(&ctx_auto, &p_qr, &wrx, { step3_ws, sizeof(step3_ws) }, { wout, sizeof(wout) }, &wrep) == BOBCAT_ERR_OVERFLOW);

            bobcat_tpc_params_t p_tpc{};
            p_tpc.profile = BOBCAT_TPC_128X128;
            CHECK(bobcat_tpc_decode_soft(&ctx_auto, &p_tpc, &wrx, { step3_ws, sizeof(step3_ws) }, { wout, sizeof(wout) }, &wrep) == BOBCAT_ERR_OVERFLOW);

            bobcat_ble_params_t p_ble{};
            p_ble.spreading = 8u;
            p_ble.pdu_bits = 16u;
            p_ble.access_address = 0x8E89BED6u;
            p_ble.crc_init = 0x555555u;
            const bobcat_status_t st_ble = bobcat_ble_decode(&ctx_auto, &p_ble, &wrx, { step3_ws, sizeof(step3_ws) }, { wout, sizeof(wout) }, &wrep);
            CHECK(st_ble == BOBCAT_ERR_OVERFLOW || st_ble == BOBCAT_ERR_INVALID_ARG);

            bobcat_rfid_params_t p_rf{};
            p_rf.profile = BOBCAT_RFID_QUERY;
            const bobcat_status_t st_rf = bobcat_rfid_decode(&ctx_auto, &p_rf, &wrx, { step3_ws, sizeof(step3_ws) }, { wout, sizeof(wout) }, &wrep);
            CHECK(st_rf == BOBCAT_ERR_OVERFLOW || st_rf == BOBCAT_ERR_INVALID_ARG);

            bobcat_context_t ctx_adsb_r6{};
            CHECK(bobcat_context_init(&ctx_adsb_r6, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
            bobcat_adsb_params_t p_ad{};
            p_ad.flags = BOBCAT_EXPERIMENTAL_ADSB;
            p_ad.known_address = BOBCAT_NO_INDEX;
            p_ad.burst_start = BOBCAT_NO_INDEX;
            const bobcat_status_t st_ad = bobcat_adsb_decode(&ctx_adsb_r6, &p_ad, &wrx, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { wout, sizeof(wout) }, &wrep);
            CHECK(st_ad == BOBCAT_ERR_OVERFLOW || st_ad == BOBCAT_ERR_INVALID_ARG);

            bobcat_vara_hf_params_t p_vh{};
            p_vh.k = 128u;
            p_vh.rate = BOBCAT_RATE_1_2;
            p_vh.control = BOBCAT_CONTROL_WAVA;
            p_vh.session = 0x1234u;
            p_vh.sequence = 1u;
            bobcat_round_t wrnd{};
            const bobcat_status_t st_vc = bobcat_vara_hf_control_decode(&ctx_auto, &p_vh, &wrx, { step3_ws, sizeof(step3_ws) }, &wrnd, &wrep);
            CHECK(st_vc == BOBCAT_ERR_OVERFLOW || st_vc == BOBCAT_ERR_INVALID_ARG);
            bobcat_verify_policy_t vpol_r6 = wpol;
            vpol_r6.tail_mode = BOBCAT_TAIL_ANALYTIC;
            vpol_r6.fa_bits = 24u;
            vpol_r6.odds_bits = 20u;
            vpol_r6.looks = 40u;
            size_t vh_st_r6 = 0u;
            CHECK(bobcat_vara_hf_state_bytes(&p_vh, &vh_st_r6) == BOBCAT_OK && vh_st_r6 <= 66048u);
            alignas(64) static uint8_t s_vstate_buf[66048];
            bobcat_vara_state_t *vstate_r6 = nullptr;
            CHECK(bobcat_vara_hf_init(&ctx_auto, &p_vh, &vpol_r6, { s_vstate_buf, vh_st_r6 }, &vstate_r6) == BOBCAT_OK);
            bobcat_round_t crnd{ BOBCAT_HF_DATA, 0u, 0u, 0x1234u, 1u, 128u, BOBCAT_RATE_1_2 };
            const bobcat_status_t st_vb = bobcat_vara_hf_combine(&ctx_auto, vstate_r6, &crnd, &wrx, { step3_ws, sizeof(step3_ws) });
            CHECK(st_vb == BOBCAT_ERR_OVERFLOW || st_vb == BOBCAT_ERR_INVALID_ARG);

            bobcat_rx_t wrx_ref{ &wpol, { step3_ref, 16u, 16u }, { step3_ref, wrap_cnt, 16u } };
            const bobcat_status_t st_qref = bobcat_qr_model2_decode_soft(&ctx_auto, &p_qr, &wrx_ref, { step3_ws, sizeof(step3_ws) }, { wout, sizeof(wout) }, &wrep); CHECK(st_qref == BOBCAT_ERR_OVERFLOW || st_qref == BOBCAT_ERR_INVALID_ARG);
            for (size_t i = 0u; i < sizeof(wout); ++i) CHECK(wout[i] == 0xA5u);

            bobcat_rs1b_params_t z_rs{ 26u, 19u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, 0u };
            uint8_t rs_msg[19]{ 1, 2, 3, 4, 5 }, rs_cw[26]{}, rs_dec[26]{};
            CHECK(bobcat_rs1b_encode(&ctx_auto, &z_rs, 1u, { rs_msg, 19u }, { step3_ws, sizeof(step3_ws) }, { rs_cw, 26u }) == BOBCAT_OK);
            int16_t rs_llr[26 * 8];
            for (size_t b = 0u; b < 26u * 8u; ++b) {
                rs_llr[b] = ((rs_cw[b >> 3u] >> (7u - (b & 7u))) & 1u) ? int16_t{-3200} : int16_t{3200};
            }
            bobcat_rx_t z_rs_rx{ &wpol, { rs_llr, 26u * 8u, 16u }, { step3_ref, 24u, 16u } };
            CHECK(bobcat_rs1b_decode_soft(&ctx_auto, &z_rs, &z_rs_rx, 1u, { nullptr, 0u }, { step3_ws, sizeof(step3_ws) }, { rs_dec, 26u }, &wrep, 1u) == BOBCAT_OK);
            CHECK(memcmp(rs_dec, rs_msg, 19u) == 0);

            bobcat_ldpc_hf_params_t z_ldpc{};
            z_ldpc.graph = BOBCAT_LDPC_TC128;
            size_t ldpc_ws = 0u;
            CHECK(bobcat_ldpc_hf_workspace_bytes(&z_ldpc, &ldpc_ws) == BOBCAT_OK);

            bobcat_viterbi_wava_params_t z_vit{};
            z_vit.constraint = 5u;
            z_vit.data_bits = 240u;
            z_vit.g0 = 0x19u;
            z_vit.g1 = 0x17u;
            z_vit.termination = BOBCAT_ZERO_TAIL;
            z_vit.puncture = 0x1bbbbbbbbbbbbbbbULL;
            z_vit.period = 61u;
            z_vit.list = 0u;
            z_vit.profile = BOBCAT_TRELLIS_M17_LSF;
            size_t vit_ws = 0u;
            CHECK(bobcat_viterbi_wava_workspace_bytes(&z_vit, &vit_ws) == BOBCAT_OK);

            bobcat_viterbi_wava_params_t z_ccsds{};
            z_ccsds.constraint = 7u;
            z_ccsds.data_bits = 2040u;
            z_ccsds.g0 = 0x4fu;
            z_ccsds.g1 = 0x6du;
            z_ccsds.invert = 2u;
            z_ccsds.termination = BOBCAT_ZERO_TAIL;
            z_ccsds.puncture = 1ULL;
            z_ccsds.period = 1u;
            z_ccsds.list = 0u;
            z_ccsds.profile = BOBCAT_TRELLIS_CCSDS_RS;
            z_ccsds.interleave = 1u;
            CHECK(bobcat_viterbi_wava_workspace_bytes(&z_ccsds, &vit_ws) == BOBCAT_OK);

            bobcat_mlse_params_t z_mlse{};
            z_mlse.line_code = BOBCAT_FM0;
            z_mlse.data_bits = 32u;
            z_mlse.m = 1u;
            size_t mlse_ws = 0u;
            CHECK(bobcat_mlse_workspace_bytes(&z_mlse, &mlse_ws) == BOBCAT_OK);

            size_t ble_ws = 0u;
            CHECK(bobcat_ble_workspace_bytes(&p_ble, &ble_ws) == BOBCAT_OK);

            bobcat_rfid_params_t z_rf_epc{};
            z_rf_epc.profile = BOBCAT_RFID_EPC;
            z_rf_epc.line.line_code = BOBCAT_FM0;
            z_rf_epc.line.data_bits = 128u;
            z_rf_epc.line.m = 1u;
            size_t rf_ws = 0u;
            CHECK(bobcat_rfid_workspace_bytes(&z_rf_epc, &rf_ws) == BOBCAT_OK);

            CHECK(bobcat_decoded_bytes(nullptr) == 0u);
            bobcat_geometry_t g_test{};
            g_test.data_bytes = 19u;
            g_test.wire_bytes = 26u;
            g_test.codec = BOBCAT_CODEC_RS1B;
            CHECK(bobcat_decoded_bytes(&g_test) == 26u && bobcat::soft_decision::decoded_bytes(g_test) == 26u);
            g_test.codec = BOBCAT_CODEC_ADSB;
            CHECK(bobcat_decoded_bytes(&g_test) == 26u && bobcat::soft_decision::decoded_bytes(g_test) == 26u);
            g_test.codec = BOBCAT_CODEC_TPC;
            CHECK(bobcat_decoded_bytes(&g_test) == 19u && bobcat::soft_decision::decoded_bytes(g_test) == 19u);
            g_test.codec = BOBCAT_CODEC_QR_MODEL2;
            CHECK(bobcat_decoded_bytes(&g_test) == 19u && bobcat::soft_decision::decoded_bytes(g_test) == 19u);

            bobcat_candidate_t ext_cands[3]{};
            ext_cands[0].log_mass_lo = INT64_MAX;
            ext_cands[0].log_mass_hi = INT64_MAX;
            ext_cands[0].index = 0u;
            ext_cands[0].checked = BOBCAT_CHECK_SYNDROME;
            ext_cands[1].log_mass_lo = INT64_MIN + 1;
            ext_cands[1].log_mass_hi = INT64_MIN + 1;
            ext_cands[1].index = 1u;
            ext_cands[1].checked = BOBCAT_CHECK_SYNDROME;
            ext_cands[2].log_mass_lo = 0;
            ext_cands[2].log_mass_hi = INT64_MAX;
            ext_cands[2].index = 2u;
            ext_cands[2].checked = BOBCAT_CHECK_SYNDROME;
            bobcat_evidence_t ext_ev{};
            ext_ev.flags = BOBCAT_V_COMPLETE;
            ext_ev.omitted_hi = INT64_MIN + 1;
            ext_ev.reference_lo = INT64_MIN + 1;
            bobcat_verify_policy_t apol_ext = wpol;
            apol_ext.tail_mode = BOBCAT_TAIL_ANALYTIC;
            bobcat_verify_result_t ext_vr;
            memset(&ext_vr, 0xA5, sizeof(ext_vr));
            CHECK(bobcat_verify(&ctx_auto, &apol_ext, &ext_ev, ext_cands, 3u, { step3_ws, sizeof(step3_ws) }, &ext_vr) == BOBCAT_ERR_INVALID_ARG);
            for (size_t i = 0u; i < sizeof(ext_vr); ++i) CHECK(reinterpret_cast<const uint8_t *>(&ext_vr)[i] == 0xA5u);
        }
    }

    printf("PASS: test_adversarial (all M0 ABI, overlap, tie, TAIL_CELL, VTC, Plan, Diag & C++20 checks passed)\n");
    return 0;
}
