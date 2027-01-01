/*
 * Bobcat (BOBCAT_2.0) — Pure C99 (-std=c99 -Wpadded -fshort-enums) 60-symbol ABI & KAT test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static int check_all_bytes(const uint8_t *buf, size_t n, uint8_t expected) {
    size_t i;
    for (i = 0u; i < n; ++i) {
        if (buf[i] != expected) {
            return 0;
        }
    }
    return 1;
}

int main(void) {
    union {
        bobcat_context_t v;
        uint8_t raw[64];
    } ctx_u;
    union {
        bobcat_verify_policy_t v;
        uint8_t raw[128];
    } pol_u;
    bobcat_context_t *ctx;
    bobcat_verify_policy_t *pol;
    bobcat_channel_model_t ch;
    uint8_t raw_ws[1024 + 64];
    uintptr_t ws_addr;
    uint8_t *ws64;
    size_t ws_bytes = 0u;

    /* 01–07: Version, status, ISA & context */
    CHECK(strcmp(bobcat_sd_version_string(), "2.0.0") == 0);
    CHECK(bobcat_sd_abi_version() == BOBCAT_ABI_VERSION);
    CHECK(bobcat_sd_workspace_alignment() == 64u);
    CHECK(strcmp(bobcat_sd_status_string(BOBCAT_OK), "BOBCAT_OK") == 0);
    CHECK(strcmp(bobcat_sd_status_string(BOBCAT_ERR_REJECTED_UNVERIFIED), "BOBCAT_ERR_REJECTED_UNVERIFIED") == 0);
    CHECK(strcmp(bobcat_sd_status_string(BOBCAT_ERR_INTERNAL), "BOBCAT_ERR_INTERNAL") == 0);
    CHECK(strcmp(bobcat_sd_status_string(BOBCAT_STATUS_PADDING), "UNKNOWN") == 0);
    CHECK(strcmp(bobcat_sd_isa_name(BOBCAT_ISA_AUTO), "Auto") == 0);
    CHECK(strcmp(bobcat_sd_isa_name(BOBCAT_ISA_SCALAR), "Scalar") == 0);
    CHECK(strcmp(bobcat_sd_isa_name(BOBCAT_ISA_AVX512_GFNI), "AVX512_GFNI") == 0);
    CHECK(strcmp(bobcat_sd_isa_name(BOBCAT_ISA_NEON), "NEON") == 0);
    CHECK(strcmp(bobcat_sd_isa_name(BOBCAT_ISA_WASM_SIMD128), "WASM_SIMD128") == 0);
    CHECK(strcmp(bobcat_sd_isa_name(BOBCAT_ISA_PADDING), "UNKNOWN") == 0);

    CHECK(bobcat_sd_detected_isa() >= BOBCAT_ISA_SCALAR && bobcat_sd_detected_isa() <= BOBCAT_ISA_WASM_SIMD128);

    /* Context & policy trailing-byte preservation & ABI version guard */
    memset(ctx_u.raw, 0xA5, sizeof(ctx_u.raw));
    ctx = &ctx_u.v;
    CHECK(bobcat_context_init_abi(ctx, BOBCAT_ISA_AUTO, 0u, BOBCAT_ABI_VERSION - (1u << 16)) == BOBCAT_ERR_ABI_MISMATCH);
    CHECK(check_all_bytes(ctx_u.raw, sizeof(ctx_u.raw), 0xA5u));
    CHECK(bobcat_context_init_abi(ctx, BOBCAT_ISA_AUTO, 0u, BOBCAT_ABI_VERSION + 1u) == BOBCAT_ERR_ABI_MISMATCH);
    CHECK(check_all_bytes(ctx_u.raw, sizeof(ctx_u.raw), 0xA5u));
    CHECK(bobcat_context_init(ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(ctx->active_isa == (uint32_t)bobcat_sd_detected_isa());
    CHECK(check_all_bytes(ctx_u.raw + sizeof(bobcat_context_t), sizeof(ctx_u.raw) - sizeof(bobcat_context_t), 0xA5u));

    memset(pol_u.raw, 0x5A, sizeof(pol_u.raw));
    pol = &pol_u.v;
    CHECK(bobcat_verify_policy_init(pol) == BOBCAT_OK);
    CHECK(pol->llr_scale_q16 == 65536u && pol->es_n0_q20 == 0u);
    CHECK(pol->fa_bits == 20u && pol->odds_bits == 0u && pol->looks == 1u);
    CHECK(check_all_bytes(pol_u.raw + sizeof(bobcat_verify_policy_t), sizeof(pol_u.raw) - sizeof(bobcat_verify_policy_t), 0x5Au));

    ch.sigma2_q20 = 524288u;

    /* 09: Exact M0 quantizer KAT fixtures */
    {
        const int16_t q12_in[6] = { 0, 256, 4096, -4096, 32767, -32768 };
        const int8_t exp_w8[6] = { 0, 3, 46, -46, 127, -127 };
        const int16_t exp_w16[6] = { 0, 92, 1477, -1477, 11818, -11819 };
        int8_t got_w8[8];
        int16_t got_w16[8];
        bobcat_ro_t s_ro;
        bobcat_rw_t l_rw;

        memset(got_w8, 0x7E, sizeof(got_w8));
        memset(got_w16, 0x7E, sizeof(got_w16));
        s_ro.data = q12_in;
        s_ro.bytes = sizeof(q12_in);

        l_rw.data = got_w8;
        l_rw.bytes = sizeof(got_w8);
        CHECK(bobcat_quantize(ctx, &ch, s_ro, 8u, l_rw) == BOBCAT_OK);
        CHECK(memcmp(got_w8, exp_w8, sizeof(exp_w8)) == 0);
        CHECK(got_w8[6] == 0x7E && got_w8[7] == 0x7E);

        l_rw.data = got_w16;
        l_rw.bytes = sizeof(got_w16);
        CHECK(bobcat_quantize(ctx, &ch, s_ro, 16u, l_rw) == BOBCAT_OK);
        CHECK(memcmp(got_w16, exp_w16, sizeof(exp_w16)) == 0);
        CHECK(got_w16[6] == 0x7E7E && got_w16[7] == 0x7E7E);
    }

    /* 12–13: Exact M0 bobcat_verify 4 boundary KAT fixtures */
    ws_addr = ((uintptr_t)raw_ws + 63u) & ~(uintptr_t)63u;
    ws64 = (uint8_t *)ws_addr;
    CHECK(bobcat_verify_workspace_bytes(2u, &ws_bytes) == BOBCAT_OK);
    CHECK(ws_bytes == 384u);

    {
        bobcat_candidate_t list[2];
        bobcat_evidence_t ev;
        bobcat_verify_result_t vr;
        bobcat_rw_t ws_span;

        memset(list, 0, sizeof(list));
        list[0].log_mass_lo = 0;
        list[0].log_mass_hi = 0;
        list[0].index = 0u;
        list[0].checked = 128u;
        list[0].failed = 0u;
        list[0].residual_rank = 0u;

        list[1].log_mass_lo = -1310720;
        list[1].log_mass_hi = -1310720;
        list[1].index = 1u;
        list[1].checked = 128u;
        list[1].failed = 0u;
        list[1].residual_rank = 0u;

        memset(&ev, 0, sizeof(ev));
        ev.flags = BOBCAT_V_COMPLETE;
        ev.omitted_hi = BOBCAT_LOG_ZERO;
        ev.reference_lo = 1310720;

        ws_span.data = ws64;
        ws_span.bytes = 384u;

        pol->odds_bits = 19u;
        pol->looks = 1u;
        CHECK(bobcat_verify(ctx, pol, &ev, list, 2u, ws_span, &vr) == BOBCAT_OK);
        CHECK(vr.log_post_ratio == 1245184);
        CHECK(vr.accepted == 1u);
        CHECK(vr.candidate_count == 2u);
        CHECK(vr.pfa_bound_log2 == -20);
        CHECK(vr.flags == 63u);
        CHECK(vr.winner == 0u);
        CHECK(vr.residual_rank == 0u);

        pol->odds_bits = 20u;
        CHECK(bobcat_verify(ctx, pol, &ev, list, 2u, ws_span, &vr) == BOBCAT_OK);
        CHECK(vr.log_post_ratio == 1245184);
        CHECK(vr.accepted == 0u);
        CHECK((vr.flags & BOBCAT_V_FORNEY_PASS) == 0u);
        CHECK(vr.flags == 59u);

        pol->odds_bits = 19u;
        pol->looks = 2u;
        CHECK(bobcat_verify(ctx, pol, &ev, list, 2u, ws_span, &vr) == BOBCAT_OK);
        CHECK(vr.accepted == 0u);
        CHECK((vr.flags & BOBCAT_V_NP_PASS) == 0u);
        CHECK(vr.flags == 61u);

        pol->looks = 1u;
        ev.flags = 0u;
        ev.omitted_hi = -1310720;
        CHECK(bobcat_verify(ctx, pol, &ev, list, 2u, ws_span, &vr) == BOBCAT_OK);
        CHECK(vr.log_post_ratio == 1206847);
        CHECK(vr.accepted == 0u);
        CHECK((vr.flags & BOBCAT_V_TAIL_BOUND) != 0u);
        CHECK((vr.flags & BOBCAT_V_COMPLETE) == 0u);
        CHECK((vr.flags & BOBCAT_V_FORNEY_PASS) == 0u);
    }

    /* 14–60: Link & VTC non-mutation smoke test across all remaining symbols */
    {
        uint8_t in_bytes[64];
        int8_t in_llrs[128];
        uint8_t out_bytes[128];
        bobcat_soft_result_t srep;
        bobcat_hard_result_t hrep;
        bobcat_geometry_t geom;
        const bobcat_plan_t *plan_out = NULL;
        size_t diag_cnt = 0xDEADBEEFu;
        size_t sz_out = 0xDEADBEEFu;
        bobcat_ro_t ro_in = { in_bytes, sizeof(in_bytes) };
        bobcat_ro_t ro_empty = { NULL, 0u };
        bobcat_rw_t rw_out = { out_bytes, sizeof(out_bytes) };
        bobcat_rw_t ws_span = { ws64, 512u };
        bobcat_rx_t rx;

        bobcat_rs1b_params_t p_rs;
        bobcat_golay_short_params_t p_gs;
        bobcat_viterbi_wava_params_t p_vw;
        bobcat_mlse_params_t p_ml;
        bobcat_osd_params_t p_osd;
        bobcat_ldpc_hf_params_t p_ld;
        bobcat_vara_hf_params_t p_vh;
        bobcat_qrn_params_t p_qrn;
        bobcat_round_t rnd;
        bobcat_vara_state_t *vstate = (bobcat_vara_state_t *)(void *)(ws64 + 512u);
        bobcat_adsb_params_t p_ad;
        bobcat_ble_params_t p_bl;
        bobcat_rfid_params_t p_rf;

        memset(in_bytes, 0x11, sizeof(in_bytes));
        memset(in_llrs, 7, sizeof(in_llrs));
        memset(out_bytes, 0xCC, sizeof(out_bytes));
        memset(&srep, 0xCC, sizeof(srep));
        memset(&hrep, 0xCC, sizeof(hrep));
        memset(&geom, 0xCC, sizeof(geom));

        memset(&rx, 0, sizeof(rx));
        rx.policy = pol;
        rx.data.data = in_llrs;
        rx.data.count = 64u;
        rx.data.width = 8u;

        memset(&p_rs, 0, sizeof(p_rs));
        memset(&p_gs, 0, sizeof(p_gs));
        memset(&p_vw, 0, sizeof(p_vw));
        memset(&p_ml, 0, sizeof(p_ml));
        memset(&p_osd, 0, sizeof(p_osd));
        memset(&p_ld, 0, sizeof(p_ld));
        memset(&p_vh, 0, sizeof(p_vh));
        memset(&p_qrn, 0, sizeof(p_qrn));
        memset(&p_ad, 0, sizeof(p_ad));
        memset(&p_bl, 0, sizeof(p_bl));
        memset(&p_rf, 0, sizeof(p_rf));
        memset(&rnd, 0, sizeof(rnd));

        CHECK(bobcat_rs1b_workspace_bytes(&p_rs, 1u, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rs1b_encode(ctx, &p_rs, 1u, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rs1b_decode(ctx, &p_rs, 1u, ro_in, ro_empty, ws_span, rw_out, &hrep, 1u) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rs1b_decode_soft(ctx, &p_rs, &rx, 1u, ro_empty, ws_span, rw_out, &srep, 1u) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        {
            int16_t acc16[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
            const int8_t frm8[8] = { 10, -20, 30, -40, 127, -127, 0, 5 };
            const uint8_t msk8[8] = { 0u, 1u, 0u, 0u, 0u, 0u, 0u, 1u };
            int8_t fin8[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
            bobcat_short_batch_result_t brep;
            bobcat_short_look_t lrep[2];
            memset(&brep, 0xCC, sizeof(brep));
            memset(lrep, 0xCC, sizeof(lrep));

            CHECK(bobcat_llr_accumulate(ctx, acc16, frm8, msk8, 8u, 100u) == BOBCAT_OK);
            CHECK(acc16[0] == 1000 && acc16[1] == 0 && acc16[4] == 12700 && acc16[7] == 0);
            CHECK(bobcat_llr_finalize_i8(ctx, acc16, fin8, 8u) == BOBCAT_OK);
            CHECK(fin8[4] == 127 && fin8[5] == -127 && fin8[1] == 0);

            CHECK(bobcat_short_decode_batch(ctx, &p_gs, &rx, 1u, ws_span, rw_out, &brep, lrep, 1u) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
            CHECK(check_all_bytes((const uint8_t *)&brep, sizeof(brep), 0xCCu));
            CHECK(check_all_bytes((const uint8_t *)lrep, sizeof(lrep), 0xCCu));
        }

        CHECK(bobcat_golay_short_workspace_bytes(&p_gs, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_golay_short_encode(ctx, &p_gs, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_golay_short_decode(ctx, &p_gs, ro_in, ws_span, rw_out, &hrep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_golay_short_decode_soft(ctx, &p_gs, &rx, ws_span, rw_out, &srep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_viterbi_wava_workspace_bytes(&p_vw, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_viterbi_wava_encode(ctx, &p_vw, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_viterbi_wava_decode(ctx, &p_vw, &rx, ws_span, rw_out, &srep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_mlse_workspace_bytes(&p_ml, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_mlse_decode(ctx, &p_ml, &rx, ws_span, rw_out, &srep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_osd_workspace_bytes(&p_osd, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_osd_encode(ctx, &p_osd, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_osd_decode(ctx, &p_osd, &rx, ws_span, rw_out, &srep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_ldpc_hf_workspace_bytes(&p_ld, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_ldpc_hf_encode(ctx, &p_ld, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_ldpc_hf_decode(ctx, &p_ld, &rx, ws_span, rw_out, &srep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_vara_hf_workspace_bytes(&p_vh, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_vara_hf_state_bytes(&p_vh, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        {
            bobcat_vara_state_t *st_out = vstate;
            CHECK(bobcat_vara_hf_init(ctx, &p_vh, pol, ws_span, &st_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
            CHECK(st_out == vstate);
        }
        {
            uint32_t var_buf[16];
            bobcat_rw_t rw_var = { var_buf, sizeof(var_buf) };
            memset(var_buf, 0xCC, sizeof(var_buf));
            CHECK(bobcat_vara_hf_qrn(ctx, &p_qrn, ro_in, ro_in, rw_var, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
            CHECK(check_all_bytes((const uint8_t *)var_buf, sizeof(var_buf), 0xCCu));
        }
        CHECK(bobcat_vara_hf_control_encode(ctx, &p_vh, &rnd, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        {
            bobcat_round_t rnd_out;
            memset(&rnd_out, 0xCC, sizeof(rnd_out));
            CHECK(bobcat_vara_hf_control_decode(ctx, &p_vh, &rx, ws_span, &rnd_out, &srep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
            CHECK(check_all_bytes((const uint8_t *)&rnd_out, sizeof(rnd_out), 0xCCu));
        }
        memset(vstate, 0xA5, 512u);
        CHECK(bobcat_vara_hf_encode(ctx, &p_vh, &rnd, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_vara_hf_combine(ctx, vstate, &rnd, &rx, ws_span) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(check_all_bytes((const uint8_t *)vstate, 512u, 0xA5u));
        {
            bobcat_round_t valid_rnd;
            memset(&valid_rnd, 0, sizeof(valid_rnd));
            valid_rnd.kind = BOBCAT_HF_DATA;
            valid_rnd.k = 128u;
            valid_rnd.rate = BOBCAT_RATE_1_2;
            CHECK(bobcat_vara_hf_combine(ctx, vstate, &valid_rnd, &rx, ws_span) == BOBCAT_ERR_BAD_STATE);
            CHECK(check_all_bytes((const uint8_t *)vstate, 512u, 0xA5u));
        }
        CHECK(bobcat_vara_hf_decode(ctx, vstate, ws_span, rw_out, &srep) == BOBCAT_ERR_BAD_STATE);
        CHECK(bobcat_vara_hf_ack(ctx, vstate, ro_in, ws_span, rw_out) == BOBCAT_ERR_BAD_STATE);
        CHECK(check_all_bytes((const uint8_t *)vstate, 512u, 0xA5u));

        CHECK(bobcat_adsb_workspace_bytes(&p_ad, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_adsb_encode(ctx, &p_ad, ro_in, ws_span, rw_out) == BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED);
        CHECK(bobcat_adsb_decode(ctx, &p_ad, &rx, ro_in, ws_span, rw_out, &srep) == BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED);

        CHECK(bobcat_ble_workspace_bytes(&p_bl, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_ble_encode(ctx, &p_bl, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_ble_decode(ctx, &p_bl, &rx, ws_span, rw_out, &srep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_rfid_workspace_bytes(&p_rf, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rfid_encode(ctx, &p_rf, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rfid_decode(ctx, &p_rf, &rx, ws_span, rw_out, &srep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        /* Plan & workspace diagnostics negative checks */
        {
            bobcat_plan_spec_t bad_spec = bobcat_plan_for_golay_short(&p_gs);
            bobcat_ro_t zero_ws_ro = { ws64, 512u };
            CHECK(bobcat_plan_storage_bytes(&bad_spec, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
            CHECK(bobcat_plan_init(ctx, &bad_spec, ws_span, &plan_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
            CHECK(bobcat_plan_geometry(NULL, &geom) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_plan_encode(NULL, ro_in, ws_span, rw_out) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_plan_decode(NULL, ro_in, ro_empty, ws_span, rw_out, &hrep, 1u) == BOBCAT_ERR_INVALID_ARG);
            CHECK(bobcat_plan_decode_soft(NULL, &rx, ro_empty, ws_span, rw_out, &srep, 1u) == BOBCAT_ERR_INVALID_ARG);
            memset(ws64, 0, 512u);
            CHECK(bobcat_workspace_soft_diag(zero_ws_ro, &srep) == BOBCAT_ERR_BAD_STATE);
            CHECK(bobcat_workspace_hard_diag(zero_ws_ro, &hrep, 1u, &diag_cnt) == BOBCAT_ERR_BAD_STATE);
        }

        /* Verify ZERO bytes mutated across all non-OK calls */
        CHECK(sz_out == 0xDEADBEEFu && diag_cnt == 0xDEADBEEFu);
        CHECK(plan_out == NULL);
        CHECK(check_all_bytes(out_bytes, sizeof(out_bytes), 0xCCu));
        CHECK(check_all_bytes((const uint8_t *)&srep, sizeof(srep), 0xCCu));
        CHECK(check_all_bytes((const uint8_t *)&hrep, sizeof(hrep), 0xCCu));
        CHECK(check_all_bytes((const uint8_t *)&geom, sizeof(geom), 0xCCu));
    }

    /* Positive C99 KATs & round-trips including Plan & Workspace Diagnostics */
    {
        static uint8_t pos_raw_ws[532480 + 64];
        static uint8_t plan_raw[16384 + 64];
        uint8_t *pos_ws64 = (uint8_t *)(((uintptr_t)pos_raw_ws + 63u) & ~(uintptr_t)63u);
        uint8_t *plan_mem64 = (uint8_t *)(((uintptr_t)plan_raw + 63u) & ~(uintptr_t)63u);
        bobcat_rw_t ws_span = { pos_ws64, 532480u };
        size_t req_ws = 0u, plan_bytes = 0u;
        int16_t acc[4] = { 100, -100, 50, -50 };
        const int8_t frm[4] = { 10, 20, -30, 40 };
        const uint8_t msk[4] = { 0u, 1u, 0u, 0u };
        int8_t fin[4] = { 0, 0, 0, 0 };
        bobcat_golay_short_params_t gsp;
        uint8_t qin_b = 0x00u;
        uint8_t qcw[2] = { 0u, 0u };
        bobcat_ro_t qin_ro = { &qin_b, 1u };
        bobcat_rw_t qout_rw = { qcw, sizeof(qcw) };
        const bobcat_plan_t *qr_plan = NULL;
        bobcat_geometry_t qr_geom;

        CHECK(bobcat_llr_accumulate(ctx, acc, frm, msk, 4u, 2u) == BOBCAT_OK);
        CHECK(acc[0] == 120 && acc[1] == -100 && acc[2] == -10 && acc[3] == 30);
        CHECK(bobcat_llr_finalize_i8(ctx, acc, fin, 4u) == BOBCAT_OK);
        CHECK(fin[0] == 120 && fin[1] == -100 && fin[2] == -10 && fin[3] == 30);

        memset(&gsp, 0, sizeof(gsp));
        gsp.profile = BOBCAT_SHORT_QR_FORMAT;
        gsp.algorithm = BOBCAT_SHORT_ML;
        gsp.copies = 1u;
        {
            bobcat_plan_spec_t qr_spec = bobcat_plan_for_golay_short(&gsp);
            bobcat_rw_t plan_rw;
            CHECK(bobcat_plan_storage_bytes(&qr_spec, &plan_bytes) == BOBCAT_OK && plan_bytes <= 16384u);
            plan_rw.data = plan_mem64;
            plan_rw.bytes = plan_bytes;
            CHECK(bobcat_plan_init(ctx, &qr_spec, plan_rw, &qr_plan) == BOBCAT_OK && qr_plan != NULL);
        }
        CHECK(bobcat_plan_geometry(qr_plan, &qr_geom) == BOBCAT_OK);
        CHECK(qr_geom.codec == (uint32_t)BOBCAT_CODEC_GOLAY_SHORT && qr_geom.wire_bits == 15u);
        CHECK(bobcat_plan_encode(qr_plan, qin_ro, ws_span, qout_rw) == BOBCAT_OK);
        CHECK(qcw[0] == 0xA8u && qcw[1] == 0x24u);

        {
            int16_t s_llr[15];
            int16_t s_ref[16];
            size_t bi;
            bobcat_verify_policy_t bpol;
            bobcat_rx_t brx;
            uint8_t s_out = 0xEEu;
            bobcat_rw_t sout_rw = { &s_out, 1u };
            bobcat_short_batch_result_t s_rep;
            bobcat_short_look_t s_lk;
            bobcat_soft_result_t p_rep;
            bobcat_ro_t empty_aux = { NULL, 0u };
            bobcat_ro_t ws_ro = { pos_ws64, 532480u };

            for (bi = 0u; bi < 15u; ++bi) {
                uint32_t bit = (qcw[bi >> 3u] >> (7u - (bi & 7u))) & 1u;
                s_llr[bi] = bit ? (int16_t)-3200 : (int16_t)3200;
            }
            for (bi = 0u; bi < 16u; ++bi) {
                s_ref[bi] = 3200;
            }
            CHECK(bobcat_verify_policy_init(&bpol) == BOBCAT_OK);
            bpol.fa_bits = 20u;
            bpol.odds_bits = 4u;
            memset(&brx, 0, sizeof(brx));
            brx.policy = &bpol;
            brx.data.data = s_llr;
            brx.data.count = 15u;
            brx.data.width = 16u;
            brx.reference.data = s_ref;
            brx.reference.count = 16u;
            brx.reference.width = 16u;
            memset(&s_rep, 0, sizeof(s_rep));
            memset(&s_lk, 0, sizeof(s_lk));
            CHECK(bobcat_golay_short_workspace_bytes(&gsp, &req_ws) == BOBCAT_OK && req_ws <= ws_span.bytes);
            CHECK(bobcat_short_decode_batch(ctx, &gsp, &brx, 1u, ws_span, sout_rw, &s_rep, &s_lk, 1u) == BOBCAT_OK);
            CHECK(s_out == 0x00u && s_rep.verify.accepted == 1u && s_lk.best_metric == 0);

            s_out = 0xEEu;
            CHECK(bobcat_plan_decode_soft(qr_plan, &brx, empty_aux, ws_span, sout_rw, &p_rep, 1u) == BOBCAT_OK);
            CHECK(s_out == 0x00u && p_rep.verify.accepted == 1u);

            /* Trigger Forney rejection (odds_bits = 30), verify caller report untouched, then read soft diag */
            {
                bobcat_soft_result_t s_diag;
                bpol.odds_bits = 30u;
                s_out = 0xEEu;
                memset(&p_rep, 0xCC, sizeof(p_rep));
                CHECK(bobcat_plan_decode_soft(qr_plan, &brx, empty_aux, ws_span, sout_rw, &p_rep, 1u) == BOBCAT_ERR_REJECTED_UNVERIFIED);
                CHECK(s_out == 0xEEu);
                CHECK(check_all_bytes((const uint8_t *)&p_rep, sizeof(p_rep), 0xCCu));
                memset(&s_diag, 0, sizeof(s_diag));
                CHECK(bobcat_workspace_soft_diag(ws_ro, &s_diag) == BOBCAT_OK);
                CHECK(s_diag.verify.accepted == 0u && (s_diag.verify.flags & BOBCAT_V_FORNEY_PASS) == 0u);
            }

            /* Trigger RS1B hard uncorrectable failure, verify caller output+report untouched, then read hard diag */
            {
                bobcat_rs1b_params_t prs;
                uint8_t rs_msg[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
                uint8_t rs_cw[16];
                uint8_t rs_out[16];
                bobcat_hard_result_t h_rep, h_diag;
                size_t h_cnt = 99u;
                bobcat_ro_t empty_er = { NULL, 0u };
                bobcat_ro_t rs_msg_ro = { rs_msg, 10u };
                bobcat_rw_t rs_cw_rw = { rs_cw, 16u };
                bobcat_ro_t rs_cw_ro = { rs_cw, 16u };
                bobcat_rw_t rs_out_rw = { rs_out, 16u };
                memset(&prs, 0, sizeof(prs));
                prs.n = 16u; prs.k = 10u; prs.polynomial = 0x11Du; prs.fcr = 0u; prs.prim = 1u; prs.basis = BOBCAT_BASIS_POLY;
                CHECK(bobcat_rs1b_encode(ctx, &prs, 1u, rs_msg_ro, ws_span, rs_cw_rw) == BOBCAT_OK);
                rs_cw[0] ^= 0xFFu; rs_cw[1] ^= 0xFFu; rs_cw[2] ^= 0xFFu; rs_cw[3] ^= 0xFFu;
                memset(rs_out, 0xEE, sizeof(rs_out));
                memset(&h_rep, 0xCC, sizeof(h_rep));
                CHECK(bobcat_rs1b_decode(ctx, &prs, 1u, rs_cw_ro, empty_er, ws_span,
                                         rs_out_rw, &h_rep, 1u) == BOBCAT_ERR_UNCORRECTABLE);
                CHECK(check_all_bytes(rs_out, sizeof(rs_out), 0xEEu));
                CHECK(check_all_bytes((const uint8_t *)&h_rep, sizeof(h_rep), 0xCCu));
                memset(&h_diag, 0, sizeof(h_diag));
                CHECK(bobcat_workspace_hard_diag(ws_ro, &h_diag, 1u, &h_cnt) == BOBCAT_OK);
                CHECK(h_cnt == 1u && h_diag.status == (int32_t)BOBCAT_ERR_UNCORRECTABLE && h_diag.failing_word_index == 0u);
            }
        }

        {
            bobcat_rfid_params_t rfp;
            const uint8_t rf_in[3] = { 0x80u, 0x00u, 0x00u };
            uint8_t rf_out[3] = { 0u, 0u, 0u };
            bobcat_ro_t rf_in_ro = { rf_in, 3u };
            bobcat_rw_t rf_out_rw = { rf_out, 3u };
            memset(&rfp, 0, sizeof(rfp));
            rfp.profile = BOBCAT_RFID_QUERY;
            CHECK(bobcat_rfid_encode(ctx, &rfp, rf_in_ro, ws_span, rf_out_rw) == BOBCAT_OK);
            CHECK(rf_out[0] == 0x80u && rf_out[1] == 0x00u && rf_out[2] == 0x40u);
        }

        {
            bobcat_context_t ctx_exp;
            bobcat_adsb_params_t adp;
            const uint8_t ad_in[11] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu };
            uint8_t ad_out[14];
            bobcat_ro_t ad_in_ro = { ad_in, 11u };
            bobcat_rw_t ad_out_rw = { ad_out, 14u };
            CHECK(bobcat_context_init(&ctx_exp, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
            memset(&adp, 0, sizeof(adp));
            adp.flags = BOBCAT_EXPERIMENTAL_ADSB;
            adp.known_address = BOBCAT_NO_INDEX;
            adp.burst_start = BOBCAT_NO_INDEX;
            memset(ad_out, 0, sizeof(ad_out));
            CHECK(bobcat_adsb_encode(&ctx_exp, &adp, ad_in_ro, ws_span, ad_out_rw) == BOBCAT_OK);
            CHECK(memcmp(ad_out, ad_in, sizeof(ad_in)) == 0);
            CHECK(ad_out[11] == 0x44u && ad_out[12] == 0x8Fu && ad_out[13] == 0xA7u);
        }
    }

        {
        bobcat_tpc_params_t tp;
        bobcat_qr_model2_params_t qp;
        bobcat_qr_model2_geometry_t qg;
        size_t tws = 0u;
        memset(&tp, 0, sizeof(tp));
        tp.profile = BOBCAT_TPC_128X128;
        CHECK(bobcat_tpc_workspace_bytes(&tp, &tws) == BOBCAT_OK && tws == 524288u);
        memset(&qp, 0, sizeof(qp));
        qp.version = 5u;
        qp.ec_level = BOBCAT_QR_EC_Q;
        CHECK(bobcat_qr_model2_geometry(&qp, &qg) == BOBCAT_OK);
        CHECK(qg.total_blocks == 4u && qg.group1_blocks == 2u && qg.group2_blocks == 2u);
        CHECK(qg.group1_n == 33u && qg.group1_k == 15u && qg.group2_n == 34u && qg.group2_k == 16u);
    }
    printf("PASS: test_c99_abi (67/67 BOBCAT_2.0 symbols, KAT fixtures, Plan, Diag & VTC non-mutation)\n");
    return 0;
}
