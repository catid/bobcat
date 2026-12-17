use bobcat::{
    abi_version, adsb_workspace_bytes, ble_workspace_bytes, detected_isa,
    golay_short_workspace_bytes, ldpc_hf_workspace_bytes, mlse_workspace_bytes,
    osd_workspace_bytes, qr_header_workspace_bytes, rfid_workspace_bytes, rs1b_workspace_bytes,
    vara_hf_state_bytes, vara_hf_workspace_bytes, verify_workspace_bytes, version_string,
    viterbi_wava_workspace_bytes, workspace_alignment, AdsbParams, BleParams, Candidate, Context, DecodeKind,
    DecodeResult, Evidence, GolayShortParams, Isa, LdpcGraph, LdpcHfParams, LineCode, LlrSlice,
    MlseParams, OsdParams, QrHeaderParams, QrHeaderProfile, QrnParams, RfidParams, RfidProfile,
    Round, Rs1bBasis, Rs1bParams, Rs1bSoftMode, Rx, ShortAlgorithm, ShortProfile, Status,
    VaraControl, VaraFrameKind, VaraHfParams, VaraRate, VaraState, VerifyPolicy,
    ViterbiWavaParams, Workspace, BOBCAT_ABI_VERSION, BOBCAT_CHECK_REENCODE, BOBCAT_CHECK_SYNDROME,
    BOBCAT_LOG_ZERO, BOBCAT_TAIL_CELL, BOBCAT_V_CALIBRATED, BOBCAT_V_COMPLETE,
    BOBCAT_V_FORNEY_PASS, BOBCAT_V_NP_PASS,
    BOBCAT_WORKSPACE_ALIGN,
};
use std::sync::Arc;

fn assert_send<T: Send>() {}
fn assert_sync<T: Sync>() {}

fn bit_msb(buf: &[u8], idx: usize) -> u8 {
    (buf[idx >> 3] >> (7 - (idx & 7))) & 1
}

fn bits_to_llrs_q8(buf: &[u8], bit_count: usize, mag: i16) -> Vec<i16> {
    (0..bit_count)
        .map(|i| if bit_msb(buf, i) == 0 { mag } else { -mag })
        .collect()
}

#[test]
fn diagnostics_bounds_and_all_isa_selectors() {
    assert_send::<Context>();
    assert_sync::<Context>();
    assert_send::<Workspace>();
    assert_send::<VaraState>();

    assert_eq!(version_string(), "1.0.0");
    assert_eq!(abi_version(), BOBCAT_ABI_VERSION);
    assert_eq!(workspace_alignment(), BOBCAT_WORKSPACE_ALIGN);

    let det = detected_isa();
    assert!(!det.name().is_empty());

    let ctx = Context::new(Isa::Auto).unwrap();
    assert_eq!(ctx.requested_isa(), Isa::Auto);
    assert_eq!(ctx.active_isa(), det);

    // Every ISA selector has a non-empty name
    for isa in [
        Isa::Auto,
        Isa::Scalar,
        Isa::Ssse3,
        Isa::Avx2,
        Isa::Avx2Gfni,
        Isa::Avx512,
        Isa::Avx512Gfni,
        Isa::Neon,
    ] {
        assert!(!isa.name().is_empty());
    }
}

#[test]
fn verify_quantize_and_vtc_non_mutation() {
    let ctx = Context::new(Isa::Auto).unwrap();
    let ws_bytes = verify_workspace_bytes(2).unwrap();
    let mut ws = Workspace::new(ws_bytes).unwrap();
    assert_eq!(ws.alignment(), 64);

    // Quantize Q12 -> Q3 (i8) and Q8 (i16)
    let pol_q = VerifyPolicy::new().unwrap();
    let samples = [4096i16, -4096, 0, 2048, -2048, 1024, -1024, 512];
    let mut llrs8 = [0i8; 8];
    let mut llrs16 = [0i16; 8];
    ctx.quantize_i8(&pol_q, &samples, &mut llrs8).unwrap();
    ctx.quantize_i16(&pol_q, &samples, &mut llrs16).unwrap();
    assert!(llrs8[0] > 0 && llrs8[1] < 0 && llrs8[2] == 0);
    assert!(llrs16[0] > 0 && llrs16[1] < 0 && llrs16[2] == 0);

    // Exact Section 3.1 KAT acceptance & NP threshold +/-1 rejection
    let checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
    let cands = [
        Candidate::new(0, 0, 0, checks, 0, 0),
        Candidate::new(1, -1_310_720, -1_310_720, checks, 0, 0),
    ];
    let pol = VerifyPolicy::new().unwrap().with_odds_bits(19).with_looks(1);
    let ev = Evidence::new(BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1_310_720);
    let res = ctx.verify(&pol, &ev, &cands, &mut ws).unwrap();
    assert!(res.is_accepted());
    assert_eq!(res.log_post_ratio(), 1_245_184);
    assert_eq!(res.winner(), Some(0));
    assert_eq!(res.candidate_count(), 2);
    assert_eq!(res.pfa_bound_log2(), -20);
    assert_ne!(res.flags() & BOBCAT_V_NP_PASS, 0);
    assert_ne!(res.flags() & BOBCAT_V_FORNEY_PASS, 0);

    // Null-noise evidence must fail acceptance (accepted == false)
    let ev_null = Evidence::new(BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1_310_719);
    let res_null = ctx.verify(&pol, &ev_null, &cands, &mut ws).unwrap();
    assert!(!res_null.is_accepted());
    assert_eq!(res_null.flags() & BOBCAT_V_NP_PASS, 0);

    // Non-mutation on error: workspace 1 byte too small leaves VerifyResult sentinel untouched
    let mut small_ws = Workspace::new(ws_bytes.saturating_sub(1)).unwrap();
    let mut sentinel = res;
    let err = ctx
        .verify_into(&pol, &ev, &cands, &mut small_ws, &mut sentinel)
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::WorkspaceTooSmall));
    assert_eq!(sentinel, res);
}

#[test]
fn rs1b_qr_ccsds_qr_header_and_glare_bit_erasures() {
    let ctx = Context::new(Isa::Auto).unwrap();

    // 1. QR RS(26, 9) hard + soft decode
    let qr_p = Rs1bParams::qr(26, 9).with_soft_mode(Rs1bSoftMode::GmdChase);
    let ws_bytes = rs1b_workspace_bytes(&qr_p, 1).unwrap();
    let mut ws = Workspace::new(ws_bytes).unwrap();
    let msg = *b"123456789";
    let mut cw = [0u8; 26];
    ctx.rs1b_encode(&qr_p, 1, &msg, &mut ws, &mut cw).unwrap();

    // 8 byte errors (exact hard t=8 radius)
    let mut rx_hard = cw;
    for b in rx_hard.iter_mut().take(8) {
        *b ^= 0xFF;
    }
    let mut out = [0u8; 26];
    let mut rep = [DecodeResult::default()];
    ctx.rs1b_decode(&qr_p, 1, &rx_hard, None, &mut ws, &mut out, &mut rep)
        .unwrap();
    assert_eq!(out, cw);
    assert_eq!(rep[0].corrected(), 8);

    // 9 byte errors (uncorrectable hard) -> output & report sentinel must remain untouched!
    let mut rx_bad = cw;
    for b in rx_bad.iter_mut().take(9) {
        *b ^= 0xAA;
    }
    let mut sentinel_out = [0xCCu8; 26];
    let mut sentinel_rep = [rep[0]];
    let err = ctx
        .rs1b_decode(
            &qr_p,
            1,
            &rx_bad,
            None,
            &mut ws,
            &mut sentinel_out,
            &mut sentinel_rep,
        )
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::Uncorrectable));
    assert_eq!(sentinel_out, [0xCCu8; 26]);
    assert_eq!(sentinel_rep[0], rep[0]);

    // 2. CCSDS RS(255, 223) dual-basis encode/decode roundtrip
    let ccsds_p = Rs1bParams::ccsds_dual();
    ws.ensure_len(rs1b_workspace_bytes(&ccsds_p, 1).unwrap())
        .unwrap();
    let mut ccsds_msg = [0u8; 223];
    for (i, b) in ccsds_msg.iter_mut().enumerate() {
        *b = ((i * 29 + 7) & 0xFF) as u8;
    }
    let mut ccsds_cw = [0u8; 255];
    ctx.rs1b_encode(&ccsds_p, 1, &ccsds_msg, &mut ws, &mut ccsds_cw)
        .unwrap();
    let mut ccsds_rx = ccsds_cw;
    for i in 0..16 {
        ccsds_rx[i * 15] ^= 0x77;
    }
    let mut ccsds_out = [0u8; 255];
    let mut ccsds_rep = [DecodeResult::default()];
    ctx.rs1b_decode(
        &ccsds_p,
        1,
        &ccsds_rx,
        None,
        &mut ws,
        &mut ccsds_out,
        &mut ccsds_rep,
    )
    .unwrap();
    assert_eq!(ccsds_out, ccsds_cw);
    assert_eq!(ccsds_rep[0].corrected(), 16);

    // 3. QR Format header soft-ML decode + equal-opposite tie VTC non-mutation
    let qp = QrHeaderParams::new(QrHeaderProfile::Format, 2);
    ws.ensure_len(qr_header_workspace_bytes(&qp).unwrap())
        .unwrap();
    let pol = VerifyPolicy::new().unwrap().with_odds_bits(10);
    // Equal opposite LLRs across two 15-bit copies -> tie must reject without mutating output!
    let mut tie_llrs = [0i16; 30];
    for i in 0..15 {
        tie_llrs[i] = 1024;
        tie_llrs[15 + i] = -1024;
    }
    let tie_rx = Rx::new(&pol, LlrSlice::I16(&tie_llrs));
    let mut val = 0x77u8;
    let mut qrep = DecodeResult::default();
    let err = ctx
        .qr_header_decode_soft(&qp, &tie_rx, &mut ws, &mut val, &mut qrep)
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::RejectedUnverified));
    assert_eq!(val, 0x77u8);
    assert_eq!(qrep, DecodeResult::default());

    // 4. RS(155, 125) RS_BIT_ERASURES soft glare recovery (160 flipped erased bits!)
    let glare_p = Rs1bParams::new(155, 125, 0x11D, 1, 1, Rs1bBasis::Poly)
        .with_soft_mode(Rs1bSoftMode::BitErasures);
    ws.ensure_len(rs1b_workspace_bytes(&glare_p, 1).unwrap())
        .unwrap();
    let mut g_msg = [0u8; 125];
    for (i, slot) in g_msg.iter_mut().enumerate() {
        *slot = ((i * 37 + 19) & 0xFF) as u8;
    }
    let mut g_cw = [0u8; 155];
    ctx.rs1b_encode(&glare_p, 1, &g_msg, &mut ws, &mut g_cw)
        .unwrap();
    let mut g_llrs = bits_to_llrs_q8(&g_cw, 155 * 8, 5632);
    let mut er_mask = [0u8; 155];
    for u in 0..160usize {
        let bit_pos = (u * 5 + 11) % (155 * 8);
        er_mask[bit_pos >> 3] |= 1u8 << (7 - (bit_pos & 7));
        g_llrs[bit_pos] = -g_llrs[bit_pos];
    }
    let g_rx = Rx::new(&pol, LlrSlice::I16(&g_llrs));
    let mut g_out = [0u8; 155];
    let mut g_rep = [DecodeResult::default()];
    ctx.rs1b_decode_soft(
        &glare_p,
        &g_rx,
        1,
        Some(&er_mask),
        &mut ws,
        &mut g_out,
        &mut g_rep,
    )
    .unwrap();
    assert_eq!(g_out, g_cw);
    assert!(g_rep[0].is_accepted());
    assert_eq!(g_rep[0].kind(), Some(DecodeKind::ErasureRecovered));
}

#[test]
fn golay_viterbi_mlse_osd_and_cross_isa_parity() {
    let golay_p = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml);
    let wava_p = ViterbiWavaParams::k9_wava_64();
    let osd_p = OsdParams::ebch128(2);
    let mlse_p = MlseParams::new(LineCode::Fm0, 64, 1, 1, 1, 0);

    let ws_need = [
        golay_short_workspace_bytes(&golay_p).unwrap(),
        viterbi_wava_workspace_bytes(&wava_p).unwrap(),
        osd_workspace_bytes(&osd_p).unwrap(),
        mlse_workspace_bytes(&mlse_p).unwrap(),
    ]
    .into_iter()
    .max()
    .unwrap();
    let mut ws = Workspace::new(ws_need).unwrap();
    let pol = VerifyPolicy::new().unwrap().with_odds_bits(8);
    let ref_llrs = [2048i16; 64];

    // Golden reference from Scalar ISA
    let scalar_ctx = Context::new(Isa::Scalar).unwrap();

    // Golay M17 golden vector: m = 1 -> 00 18 EB
    let g_msg = [0x00u8, 0x10u8];
    let mut g_cw_ref = [0u8; 3];
    scalar_ctx
        .golay_short_encode(&golay_p, &g_msg, &mut ws, &mut g_cw_ref)
        .unwrap();
    assert_eq!(g_cw_ref, [0x00, 0x18, 0xEB]);
    let mut g_llrs = bits_to_llrs_q8(&g_cw_ref, 24, 1600);
    g_llrs[3] = -200;
    g_llrs[11] = -200;
    let g_rx = Rx::with_reference(&pol, LlrSlice::I16(&g_llrs), LlrSlice::I16(&ref_llrs));

    // K=9 WAVA
    let w_msg = [0x37, 0x4A, 0x5D, 0x70, 0x83, 0x96, 0xA9, 0xBC];
    let mut w_coded_ref = [0u8; 16];
    scalar_ctx
        .viterbi_wava_encode(&wava_p, &w_msg, &mut ws, &mut w_coded_ref)
        .unwrap();
    let mut w_llrs = bits_to_llrs_q8(&w_coded_ref, 128, 3200);
    w_llrs[7] = -w_llrs[7];
    w_llrs[64] = -w_llrs[64];
    let w_rx = Rx::with_reference(&pol, LlrSlice::I16(&w_llrs), LlrSlice::I16(&ref_llrs));

    // OSD eBCH(128, 64)
    let o_msg = [0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0xBA, 0xBE];
    let mut o_cw_ref = [0u8; 16];
    scalar_ctx
        .osd_encode(&osd_p, &o_msg, &mut ws, &mut o_cw_ref)
        .unwrap();
    let mut o_llrs = bits_to_llrs_q8(&o_cw_ref, 128, 2560);
    for pos in [2usize, 19, 41, 67, 91, 120] {
        o_llrs[pos] = if o_llrs[pos] > 0 { -200 } else { 200 };
    }
    let o_rx = Rx::new(&pol, LlrSlice::I16(&o_llrs));

    // Verify bit-exact parity across ALL host-supported ISA selectors
    let mut tested_isas = 0usize;
    for isa in [
        Isa::Auto,
        Isa::Scalar,
        Isa::Ssse3,
        Isa::Avx2,
        Isa::Avx2Gfni,
        Isa::Avx512,
        Isa::Avx512Gfni,
        Isa::Neon,
    ] {
        let Ok(ctx) = Context::new(isa) else {
            continue;
        };
        tested_isas += 1;

        let mut g_cw = [0u8; 3];
        ctx.golay_short_encode(&golay_p, &g_msg, &mut ws, &mut g_cw)
            .unwrap();
        assert_eq!(g_cw, g_cw_ref);
        let mut g_out = [0u8; 2];
        let mut g_rep = DecodeResult::default();
        ctx.golay_short_decode_soft(&golay_p, &g_rx, &mut ws, &mut g_out, &mut g_rep)
            .unwrap();
        assert_eq!(g_out, g_msg);
        assert!(g_rep.is_accepted());
        assert_eq!(g_rep.kind(), Some(DecodeKind::SoftMlConfirmed));

        let mut w_coded = [0u8; 16];
        ctx.viterbi_wava_encode(&wava_p, &w_msg, &mut ws, &mut w_coded)
            .unwrap();
        assert_eq!(w_coded, w_coded_ref);
        let mut w_out = [0u8; 8];
        let mut w_rep = DecodeResult::default();
        ctx.viterbi_wava_decode(&wava_p, &w_rx, &mut ws, &mut w_out, &mut w_rep)
            .unwrap();
        assert_eq!(w_out, w_msg);
        assert!(w_rep.is_accepted());

        let mut o_cw = [0u8; 16];
        ctx.osd_encode(&osd_p, &o_msg, &mut ws, &mut o_cw).unwrap();
        assert_eq!(o_cw, o_cw_ref);
        let mut o_out = [0u8; 8];
        let mut o_rep = DecodeResult::default();
        ctx.osd_decode(&osd_p, &o_rx, &mut ws, &mut o_out, &mut o_rep)
            .unwrap();
        assert_eq!(o_out, o_msg);
        assert!(o_rep.is_accepted());
    }
    assert!(tested_isas >= 2, "expected at least Auto + Scalar ISAs");

    // FM0 MLSE smoke test
    let epc = [0xAA, 0x55, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC];
    let mut fm0_llrs = [0i16; 128];
    let mut level = 1u8;
    for t in 0..64usize {
        let b = bit_msb(&epc, t);
        let a = level ^ 1;
        let d = a ^ (1 - b);
        level = d;
        fm0_llrs[2 * t] = if a == 0 { 3800 } else { -3800 };
        fm0_llrs[2 * t + 1] = if d == 0 { 3800 } else { -3800 };
    }
    let mlse_rx = Rx::new(&pol, LlrSlice::I16(&fm0_llrs));
    let mut mlse_out = [0u8; 8];
    let mut mlse_rep = DecodeResult::default();
    scalar_ctx
        .mlse_decode(&mlse_p, &mlse_rx, &mut ws, &mut mlse_out, &mut mlse_rep)
        .unwrap();
    assert_eq!(mlse_out, epc);
    assert!(mlse_rep.is_accepted());
}

#[test]
fn negative_truncation_unaligned_and_overlap_guards() {
    let ctx = Context::new(Isa::Auto).unwrap();
    let rs_p = Rs1bParams::qr(26, 9);
    let ws_need = rs1b_workspace_bytes(&rs_p, 1).unwrap();
    let mut ws = Workspace::new(ws_need).unwrap();

    // Truncated output buffer must fail without mutating sentinel bytes
    let msg = *b"123456789";
    let mut short_cw = [0xE1u8; 25];
    let err = ctx
        .rs1b_encode(&rs_p, 1, &msg, &mut ws, &mut short_cw)
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::BufferTooSmall));
    assert_eq!(short_cw, [0xE1u8; 25]);

    // Truncated workspace (1 byte short) must fail without mutating sentinel bytes
    let mut short_ws = Workspace::new(ws_need - 1).unwrap();
    let mut cw = [0xD2u8; 26];
    let err = ctx
        .rs1b_encode(&rs_p, 1, &msg, &mut short_ws, &mut cw)
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::WorkspaceTooSmall));
    assert_eq!(cw, [0xD2u8; 26]);

    // Truncated report slice on RS1B batch decode must fail closed
    ctx.rs1b_encode(&rs_p, 1, &msg, &mut ws, &mut cw).unwrap();
    let mut out = [0xB3u8; 26];
    let mut empty_reps: [DecodeResult; 0] = [];
    let err = ctx
        .rs1b_decode(&rs_p, 1, &cw, None, &mut ws, &mut out, &mut empty_reps)
        .unwrap_err();
    assert!(matches!(
        err.status(),
        Some(Status::InvalidArg | Status::BufferTooSmall)
    ));
    assert_eq!(out, [0xB3u8; 26]);

    // Raw FFI negative checks: unaligned workspace & overlapping input/output spans
    unsafe {
        let mut unaligned = vec![0u8; ws_need + 64];
        let base = unaligned.as_mut_ptr() as usize;
        let bad_ptr = if (base & 63) == 0 {
            unaligned.as_mut_ptr().add(1)
        } else {
            unaligned.as_mut_ptr()
        };
        let st_unalign = bobcat_sys::bobcat_rs1b_encode(
            ctx.as_raw(),
            rs_p.as_raw(),
            1,
            bobcat_sys::bobcat_ro_t {
                data: msg.as_ptr().cast(),
                bytes: msg.len(),
            },
            bobcat_sys::bobcat_rw_t {
                data: bad_ptr.cast(),
                bytes: ws_need,
            },
            bobcat_sys::bobcat_rw_t {
                data: cw.as_mut_ptr().cast(),
                bytes: cw.len(),
            },
        );
        assert_eq!(st_unalign, bobcat_sys::BOBCAT_ERR_UNALIGNED_WORKSPACE);

        let mut overlap_buf = [0u8; 26];
        overlap_buf[..9].copy_from_slice(&msg);
        let mut aligned_ws = vec![0u8; ws_need + 64];
        let align_off = (64 - (aligned_ws.as_ptr() as usize % 64)) % 64;
        let ws_ptr = aligned_ws.as_mut_ptr().add(align_off);
        let st_overlap = bobcat_sys::bobcat_rs1b_encode(
            ctx.as_raw(),
            rs_p.as_raw(),
            1,
            bobcat_sys::bobcat_ro_t {
                data: overlap_buf.as_ptr().cast(),
                bytes: 9,
            },
            bobcat_sys::bobcat_rw_t {
                data: ws_ptr.cast(),
                bytes: ws_need,
            },
            bobcat_sys::bobcat_rw_t {
                data: overlap_buf.as_mut_ptr().cast(),
                bytes: 26,
            },
        );
        assert_eq!(st_overlap, bobcat_sys::BOBCAT_ERR_OVERLAP);
    }
}

#[test]
fn multithreaded_shared_context_and_m3_surface_link_cleanly() {
    let ctx = Arc::new(Context::new(Isa::Auto).unwrap());
    let mut handles = Vec::new();
    for tid in 0..8usize {
        let c = Arc::clone(&ctx);
        handles.push(std::thread::spawn(move || {
            let osd_p = OsdParams::ebch128(2);
            let mut ws = Workspace::new(osd_workspace_bytes(&osd_p).unwrap()).unwrap();
            let pol = VerifyPolicy::new()
                .unwrap()
                .with_tail_mode(BOBCAT_TAIL_CELL)
                .with_calibration_id(0xe565_5cb4)
                .with_odds_bits(8);
            for iter in 0..8usize {
                let mut msg = [0u8; 8];
                for (b, slot) in msg.iter_mut().enumerate() {
                    *slot = ((tid * 37) ^ (iter * 13) ^ (b * 29)) as u8;
                }
                let mut cw = [0u8; 16];
                c.osd_encode(&osd_p, &msg, &mut ws, &mut cw).unwrap();
                let mut llrs = bits_to_llrs_q8(&cw, 128, 1280);
                let idx = (tid + iter) % 128;
                llrs[idx] = -(llrs[idx] / 8);
                let rx = Rx::new(&pol, LlrSlice::I16(&llrs));
                let mut out = [0u8; 8];
                let mut rep = DecodeResult::default();
                c.osd_decode(&osd_p, &rx, &mut ws, &mut out, &mut rep)
                    .unwrap();
                assert_eq!(out, msg);
                assert!(rep.is_accepted());
                assert_ne!(rep.verify().flags() & BOBCAT_V_CALIBRATED, 0);
            }
        }));
    }
    for h in handles {
        h.join().unwrap();
    }

    // Exercise live M3-A HF LDPC (FreeDV DATAC0 256-bit / 112-bit round-trip)
    let ldpc_p = LdpcHfParams::new(LdpcGraph::Datac0, 25, 2, 0);
    let ldpc_ws_bytes = ldpc_hf_workspace_bytes(&ldpc_p).unwrap();
    assert!(ldpc_ws_bytes >= 64);
    let mut ldpc_ws = Workspace::new(ldpc_ws_bytes).unwrap();
    let ldpc_msg: [u8; 14] = core::array::from_fn(|i| i as u8);
    let mut ldpc_cw = [0u8; 32];
    ctx.ldpc_hf_encode(&ldpc_p, &ldpc_msg, &mut ldpc_ws, &mut ldpc_cw)
        .unwrap();
    let mut ldpc_llrs = bits_to_llrs_q8(&ldpc_cw, 256, 1600);
    for idx in [5usize, 22, 39, 56] {
        ldpc_llrs[idx] = -ldpc_llrs[idx] / 12;
    }
    let ldpc_ref = [1024i16; 64];
    let ldpc_pol = VerifyPolicy::new().unwrap().with_odds_bits(6).with_looks(2);
    let ldpc_rx = Rx::with_reference(
        &ldpc_pol,
        LlrSlice::I16(&ldpc_llrs),
        LlrSlice::I16(&ldpc_ref),
    );
    let mut ldpc_dec = [0u8; 14];
    let mut ldpc_rep = DecodeResult::default();
    ctx.ldpc_hf_decode(&ldpc_p, &ldpc_rx, &mut ldpc_ws, &mut ldpc_dec, &mut ldpc_rep)
        .unwrap();
    assert_eq!(ldpc_dec, ldpc_msg);
    assert!(ldpc_rep.is_accepted());

    // Exercise remaining M3 deferred API wrappers to prove all 50 BOBCAT_1.0 symbols link & fail cleanly

    let vara_p = VaraHfParams::new(128, VaraRate::R1_2, VaraControl::Wava, 1, 0);
    assert!(vara_hf_workspace_bytes(&vara_p).is_err());
    assert!(vara_hf_state_bytes(&vara_p).is_err());
    assert!(VaraState::new(&ctx, &vara_p).is_err());
    let qrn_p = QrnParams::new(4, 16, 4, 1024, 4096);
    let mut var_q24 = [0u32; 64];
    let mut llrs_q8 = [0i16; 64];
    assert!(ctx
        .vara_hf_qrn(&qrn_p, &[0i16; 64], &[0i16; 64], &mut var_q24, &mut llrs_q8)
        .is_err());
    let round = Round::new(VaraFrameKind::Data, 0, 0, 1, 0, 128, VaraRate::R1_2);
    let mut ws = Workspace::new(4096).unwrap();
    let mut tmp = [0u8; 32];
    assert!(ctx
        .vara_hf_control_encode(&vara_p, &round, &mut ws, &mut tmp)
        .is_err());

    let adsb_p = AdsbParams::new(0, 0, 0, 0, 112);
    assert!(adsb_workspace_bytes(&adsb_p).is_err());
    let ble_p = BleParams::new(2, 64, 0x8E89_BED6, 0x555555, 37, 1);
    assert!(ble_workspace_bytes(&ble_p).is_err());
    let rfid_p = RfidParams::new(
        RfidProfile::Epc,
        MlseParams::new(LineCode::Fm0, 96, 1, 1, 1, 0),
    );
    assert!(rfid_workspace_bytes(&rfid_p).is_err());
}
