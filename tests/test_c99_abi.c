/*
 * Bobcat (BOBCAT_1.0) — Pure C99 (-std=c99 -Wpadded -fshort-enums) 56-symbol ABI & KAT test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"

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
    uint8_t ctx_buf[64];
    uint8_t pol_buf[128];
    bobcat_context_t *ctx;
    bobcat_verify_policy_t *pol;
    uint8_t raw_ws[1024 + 64];
    uintptr_t ws_addr;
    uint8_t *ws64;
    size_t ws_bytes = 0u;

    /* 01–07: Version, status, ISA & context */
    CHECK(strcmp(bobcat_version_string(), "1.0.0") == 0);
    CHECK(bobcat_abi_version() == BOBCAT_ABI_VERSION);
    CHECK(bobcat_workspace_alignment() == 64u);
    CHECK(strcmp(bobcat_status_string(BOBCAT_OK), "BOBCAT_OK") == 0);
    CHECK(strcmp(bobcat_status_string(BOBCAT_ERR_REJECTED_UNVERIFIED), "BOBCAT_ERR_REJECTED_UNVERIFIED") == 0);
    CHECK(strcmp(bobcat_status_string(BOBCAT_ERR_INTERNAL), "BOBCAT_ERR_INTERNAL") == 0);
    CHECK(strcmp(bobcat_status_string(BOBCAT_STATUS_PADDING), "UNKNOWN") == 0);
    CHECK(strcmp(bobcat_isa_name(BOBCAT_ISA_AUTO), "Auto") == 0);
    CHECK(strcmp(bobcat_isa_name(BOBCAT_ISA_SCALAR), "Scalar") == 0);
    CHECK(strcmp(bobcat_isa_name(BOBCAT_ISA_AVX512_GFNI), "AVX512_GFNI") == 0);
    CHECK(strcmp(bobcat_isa_name(BOBCAT_ISA_NEON), "NEON") == 0);
    CHECK(strcmp(bobcat_isa_name(BOBCAT_ISA_PADDING), "UNKNOWN") == 0);

    CHECK(bobcat_detected_isa() >= BOBCAT_ISA_SCALAR && bobcat_detected_isa() <= BOBCAT_ISA_NEON);

    /* Context & policy trailing-byte preservation */
    memset(ctx_buf, 0xA5, sizeof(ctx_buf));
    ctx = (bobcat_context_t *)(void *)ctx_buf;
    CHECK(bobcat_context_init(ctx, sizeof(ctx_buf), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(ctx->struct_bytes == sizeof(bobcat_context_t));
    CHECK(ctx->abi_version == BOBCAT_ABI_VERSION);
    CHECK(ctx->active_isa == (uint32_t)bobcat_detected_isa());
    CHECK(check_all_bytes(ctx_buf + sizeof(bobcat_context_t), sizeof(ctx_buf) - sizeof(bobcat_context_t), 0xA5u));

    memset(pol_buf, 0x5A, sizeof(pol_buf));
    pol = (bobcat_verify_policy_t *)(void *)pol_buf;
    CHECK(bobcat_verify_policy_init(pol, sizeof(pol_buf)) == BOBCAT_OK);
    CHECK(pol->struct_bytes == sizeof(bobcat_verify_policy_t));
    CHECK(pol->abi_version == BOBCAT_ABI_VERSION);
    CHECK(pol->llr_scale_q16 == 65536u && pol->sigma2_q20 == 524288u && pol->es_n0_q20 == 1048576u);
    CHECK(pol->fa_bits == 20u && pol->odds_bits == 0u && pol->looks == 1u);
    CHECK(check_all_bytes(pol_buf + sizeof(bobcat_verify_policy_t), sizeof(pol_buf) - sizeof(bobcat_verify_policy_t), 0x5Au));

    /* 09: Exact M0 quantizer KAT fixtures (Section 3.1) */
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
        CHECK(bobcat_quantize(ctx, pol, s_ro, 8u, l_rw) == BOBCAT_OK);
        CHECK(memcmp(got_w8, exp_w8, sizeof(exp_w8)) == 0);
        CHECK(got_w8[6] == 0x7E && got_w8[7] == 0x7E);

        l_rw.data = got_w16;
        l_rw.bytes = sizeof(got_w16);
        CHECK(bobcat_quantize(ctx, pol, s_ro, 16u, l_rw) == BOBCAT_OK);
        CHECK(memcmp(got_w16, exp_w16, sizeof(exp_w16)) == 0);
        CHECK(got_w16[6] == 0x7E7E && got_w16[7] == 0x7E7E);
    }

    /* 12–13: Exact M0 bobcat_verify 4 boundary KAT fixtures (Section 3.1) */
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
        ev.struct_bytes = sizeof(ev);
        ev.abi_version = BOBCAT_ABI_VERSION;
        ev.flags = BOBCAT_V_COMPLETE;
        ev.omitted_hi = BOBCAT_LOG_ZERO;
        ev.reference_lo = 1310720;

        ws_span.data = ws64;
        ws_span.bytes = 384u;

        /* Fixture 1: odds_bits = 19 -> 1245184, 1, 2, -20, 63, 0, 0 */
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

        /* Fixture 2: odds_bits = 20 -> clears FORNEY_PASS (4) and accepted */
        pol->odds_bits = 20u;
        CHECK(bobcat_verify(ctx, pol, &ev, list, 2u, ws_span, &vr) == BOBCAT_OK);
        CHECK(vr.log_post_ratio == 1245184);
        CHECK(vr.accepted == 0u);
        CHECK((vr.flags & BOBCAT_V_FORNEY_PASS) == 0u);
        CHECK(vr.flags == 59u);

        /* Fixture 3: odds_bits = 19, looks = 2 -> clears NP_PASS (2) and accepted */
        pol->odds_bits = 19u;
        pol->looks = 2u;
        CHECK(bobcat_verify(ctx, pol, &ev, list, 2u, ws_span, &vr) == BOBCAT_OK);
        CHECK(vr.accepted == 0u);
        CHECK((vr.flags & BOBCAT_V_NP_PASS) == 0u);
        CHECK(vr.flags == 61u);

        /* Fixture 4: looks = 1, COMPLETE = 0, omitted_hi = -1310720 -> 1206847, rejected */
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

    /* 14–56: Link & VTC non-mutation smoke test across all remaining symbols */
    {
        uint8_t in_bytes[64];
        int8_t in_llrs[128];
        uint8_t out_bytes[128];
        bobcat_result_t rep;
        size_t sz_out = 0xDEADBEEFu;
        bobcat_ro_t ro_in = { in_bytes, sizeof(in_bytes) };
        bobcat_ro_t ro_empty = { NULL, 0u };
        bobcat_rw_t rw_out = { out_bytes, sizeof(out_bytes) };
        bobcat_rw_t ws_span = { ws64, 512u };
        bobcat_rx_t rx;

        bobcat_rs1b_params_t p_rs;
        bobcat_qr_header_params_t p_qr;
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
        uint8_t qr_val = 0xCCu;

        memset(in_bytes, 0x11, sizeof(in_bytes));
        memset(in_llrs, 7, sizeof(in_llrs));
        memset(out_bytes, 0xCC, sizeof(out_bytes));
        memset(&rep, 0xCC, sizeof(rep));

        memset(&rx, 0, sizeof(rx));
        rx.policy = pol;
        rx.data.data = in_llrs;
        rx.data.count = 64u;
        rx.data.width = 8u;

        #define INIT_HDR(rec) do { memset(&(rec), 0, sizeof(rec)); (rec).struct_bytes = sizeof(rec); (rec).abi_version = BOBCAT_ABI_VERSION; } while (0)
        INIT_HDR(p_rs); INIT_HDR(p_qr); INIT_HDR(p_gs); INIT_HDR(p_vw);
        INIT_HDR(p_ml); INIT_HDR(p_osd); INIT_HDR(p_ld); INIT_HDR(p_vh);
        INIT_HDR(p_qrn); INIT_HDR(p_ad); INIT_HDR(p_bl); INIT_HDR(p_rf);
        memset(&rnd, 0, sizeof(rnd));

        CHECK(bobcat_rs1b_workspace_bytes(&p_rs, 1u, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rs1b_encode(ctx, &p_rs, 1u, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rs1b_decode(ctx, &p_rs, 1u, ro_in, ro_empty, ws_span, rw_out, &rep, 1u) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rs1b_decode_soft(ctx, &p_rs, &rx, 1u, ro_empty, ws_span, rw_out, &rep, 1u) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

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

        CHECK(bobcat_qr_header_workspace_bytes(&p_qr, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_qr_header_encode(ctx, &p_qr, 0u, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_qr_header_decode_soft(ctx, &p_qr, &rx, ws_span, &qr_val, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_golay_short_workspace_bytes(&p_gs, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_golay_short_encode(ctx, &p_gs, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_golay_short_decode(ctx, &p_gs, ro_in, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_golay_short_decode_soft(ctx, &p_gs, &rx, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_viterbi_wava_workspace_bytes(&p_vw, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_viterbi_wava_encode(ctx, &p_vw, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_viterbi_wava_decode(ctx, &p_vw, &rx, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_viterbi_wava_decode_ccsds(ctx, &p_vw, &rx, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_mlse_workspace_bytes(&p_ml, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_mlse_decode(ctx, &p_ml, &rx, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_osd_workspace_bytes(&p_osd, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_osd_encode(ctx, &p_osd, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_osd_decode(ctx, &p_osd, &rx, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_ldpc_hf_workspace_bytes(&p_ld, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_ldpc_hf_encode(ctx, &p_ld, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_ldpc_hf_decode(ctx, &p_ld, &rx, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_vara_hf_workspace_bytes(&p_vh, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_vara_hf_state_bytes(&p_vh, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        {
            bobcat_vara_state_t *st_out = vstate;
            CHECK(bobcat_vara_hf_init(ctx, &p_vh, ws_span, &st_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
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
            CHECK(bobcat_vara_hf_control_decode(ctx, &p_vh, &rx, ws_span, &rnd_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
            CHECK(check_all_bytes((const uint8_t *)&rnd_out, sizeof(rnd_out), 0xCCu));
        }
        CHECK(bobcat_vara_hf_encode(ctx, &p_vh, &rnd, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_vara_hf_combine(ctx, vstate, &rnd, &rx, ws_span) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_vara_hf_decode(ctx, vstate, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_vara_hf_ack(ctx, vstate, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_adsb_workspace_bytes(&p_ad, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_adsb_encode(ctx, &p_ad, ro_in, ws_span, rw_out) == BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED);
        CHECK(bobcat_adsb_decode(ctx, &p_ad, &rx, ro_in, ws_span, rw_out, &rep) == BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED);

        CHECK(bobcat_ble_workspace_bytes(&p_bl, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_ble_encode(ctx, &p_bl, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_ble_decode(ctx, &p_bl, &rx, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        CHECK(bobcat_rfid_workspace_bytes(&p_rf, &sz_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rfid_encode(ctx, &p_rf, ro_in, ws_span, rw_out) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        CHECK(bobcat_rfid_decode(ctx, &p_rf, &rx, ws_span, rw_out, &rep) == BOBCAT_ERR_UNSUPPORTED_PROFILE);

        /* Verify ZERO bytes mutated across all non-OK calls */
        CHECK(sz_out == 0xDEADBEEFu);
        CHECK(qr_val == 0xCCu);
        CHECK(check_all_bytes(out_bytes, sizeof(out_bytes), 0xCCu));
        CHECK(check_all_bytes((const uint8_t *)&rep, sizeof(rep), 0xCCu));
    }


    /* Positive C99 KATs & round-trips for the 6 optical/symmetry exports */
    {
        static uint8_t pos_raw_ws[524288 + 64];
        uint8_t *pos_ws64 = (uint8_t *)(((uintptr_t)pos_raw_ws + 63u) & ~(uintptr_t)63u);
        bobcat_rw_t ws_span = { pos_ws64, 524288u };
        size_t req_ws = 0u;
        int16_t acc[4] = { 100, -100, 50, -50 };
        const int8_t frm[4] = { 10, 20, -30, 40 };
        const uint8_t msk[4] = { 0u, 1u, 0u, 0u };
        int8_t fin[4] = { 0, 0, 0, 0 };
        CHECK(bobcat_llr_accumulate(ctx, acc, frm, msk, 4u, 2u) == BOBCAT_OK);
        CHECK(acc[0] == 120 && acc[1] == -100 && acc[2] == -10 && acc[3] == 30);
        CHECK(bobcat_llr_finalize_i8(ctx, acc, fin, 4u) == BOBCAT_OK);
        CHECK(fin[0] == 120 && fin[1] == -100 && fin[2] == -10 && fin[3] == 30);

        bobcat_qr_header_params_t qp;
        memset(&qp, 0, sizeof(qp));
        qp.struct_bytes = (uint32_t)sizeof(qp);
        qp.abi_version = BOBCAT_ABI_VERSION;
        qp.profile = BOBCAT_QR_FORMAT;
        qp.copies = 1u;
        uint8_t qcw[2] = { 0u, 0u };
        bobcat_rw_t qout_rw = { qcw, sizeof(qcw) };
        CHECK(bobcat_qr_header_workspace_bytes(&qp, &req_ws) == BOBCAT_OK && req_ws <= ws_span.bytes);
        CHECK(bobcat_qr_header_encode(ctx, &qp, 0u, ws_span, qout_rw) == BOBCAT_OK);
        CHECK(qcw[0] == 0xA8u && qcw[1] == 0x24u);

        bobcat_golay_short_params_t gsp;
        memset(&gsp, 0, sizeof(gsp));
        gsp.struct_bytes = (uint32_t)sizeof(gsp);
        gsp.abi_version = BOBCAT_ABI_VERSION;
        gsp.profile = BOBCAT_SHORT_QR_FORMAT;
        gsp.algorithm = BOBCAT_SHORT_ML;
        bobcat_golay_short_set_coset_mask(&gsp, UINT64_C(0x55));
        CHECK(bobcat_golay_short_get_coset_mask(&gsp) == UINT64_C(0x55));
        bobcat_golay_short_set_coset_mask(&gsp, UINT64_C(0));

        int16_t s_llr[15];
        int16_t s_ref[16];
        size_t bi;
        for (bi = 0u; bi < 15u; ++bi) {
            uint32_t bit = (qcw[bi >> 3u] >> (7u - (bi & 7u))) & 1u;
            s_llr[bi] = bit ? (int16_t)-3200 : (int16_t)3200;
        }
        for (bi = 0u; bi < 16u; ++bi) {
            s_ref[bi] = 3200;
        }
        bobcat_verify_policy_t bpol;
        CHECK(bobcat_verify_policy_init(&bpol, sizeof(bpol)) == BOBCAT_OK);
        bpol.fa_bits = 20u;
        bpol.odds_bits = 4u;
        bobcat_rx_t brx;
        memset(&brx, 0, sizeof(brx));
        brx.policy = &bpol;
        brx.data.data = s_llr;
        brx.data.count = 15u;
        brx.data.width = 16u;
        brx.reference.data = s_ref;
        brx.reference.count = 16u;
        brx.reference.width = 16u;
        uint8_t s_out = 0xEEu;
        bobcat_rw_t sout_rw = { &s_out, 1u };
        bobcat_short_batch_result_t s_rep;
        bobcat_short_look_t s_lk;
        memset(&s_rep, 0, sizeof(s_rep));
        memset(&s_lk, 0, sizeof(s_lk));
        CHECK(bobcat_golay_short_workspace_bytes(&gsp, &req_ws) == BOBCAT_OK && req_ws <= ws_span.bytes);
        CHECK(bobcat_short_decode_batch(ctx, &gsp, &brx, 1u, ws_span, sout_rw, &s_rep, &s_lk, 1u) == BOBCAT_OK);
        CHECK(s_out == 0x00u && s_rep.verify.accepted == 1u && s_lk.best_metric == 0);

        bobcat_rfid_params_t rfp;
        memset(&rfp, 0, sizeof(rfp));
        rfp.struct_bytes = (uint32_t)sizeof(rfp);
        rfp.abi_version = BOBCAT_ABI_VERSION;
        rfp.profile = BOBCAT_RFID_QUERY;
        rfp.line.struct_bytes = (uint32_t)sizeof(rfp.line);
        rfp.line.abi_version = BOBCAT_ABI_VERSION;
        const uint8_t rf_in[3] = { 0x80u, 0x00u, 0x00u };
        uint8_t rf_out[3] = { 0u, 0u, 0u };
        bobcat_ro_t rf_in_ro = { rf_in, 3u };
        bobcat_rw_t rf_out_rw = { rf_out, 3u };
        CHECK(bobcat_rfid_encode(ctx, &rfp, rf_in_ro, ws_span, rf_out_rw) == BOBCAT_OK);
        CHECK(rf_out[0] == 0x80u && rf_out[1] == 0x00u && rf_out[2] == 0x40u);

        bobcat_context_t ctx_exp;
        CHECK(bobcat_context_init(&ctx_exp, sizeof(ctx_exp), BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
        bobcat_adsb_params_t adp;
        memset(&adp, 0, sizeof(adp));
        adp.struct_bytes = (uint32_t)sizeof(adp);
        adp.abi_version = BOBCAT_ABI_VERSION;
        adp.flags = BOBCAT_EXPERIMENTAL_ADSB;
        adp.known_address = BOBCAT_NO_INDEX;
        adp.burst_start = BOBCAT_NO_INDEX;
        const uint8_t ad_in[11] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0xC3u, 0x82u, 0xD6u, 0x90u, 0xC8u, 0xACu };
        uint8_t ad_out[14];
        memset(ad_out, 0, sizeof(ad_out));
        bobcat_ro_t ad_in_ro = { ad_in, 11u };
        bobcat_rw_t ad_out_rw = { ad_out, 14u };
        CHECK(bobcat_adsb_encode(&ctx_exp, &adp, ad_in_ro, ws_span, ad_out_rw) == BOBCAT_OK);
        CHECK(memcmp(ad_out, ad_in, sizeof(ad_in)) == 0);
        CHECK(ad_out[11] == 0x44u && ad_out[12] == 0x8Fu && ad_out[13] == 0xA7u);
    }

    printf("PASS: test_c99_abi (56/56 BOBCAT_1.0 symbols, KAT fixtures & VTC non-mutation)\n");
    return 0;
}
