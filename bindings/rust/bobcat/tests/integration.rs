use purrfec_bobcat::*;
use purrfec_bobcat::{
    abi_version, adsb_workspace_bytes, ble_workspace_bytes, detected_isa,
    golay_short_workspace_bytes, ldpc_hf_workspace_bytes, mlse_workspace_bytes,
    osd_workspace_bytes, rfid_workspace_bytes, rs1b_workspace_bytes,
    vara_hf_state_bytes, vara_hf_workspace_bytes, verify_workspace_bytes, version_string,
    viterbi_wava_workspace_bytes, workspace_alignment, AdsbParams, BleParams, Candidate,
    ChannelModel, Codec, Context, DecodeKind, DecodeResult, Evidence, GolayShortParams,
    HardResult, Isa, LdpcGraph, LdpcHfParams, LineCode, LlrSlice, MlseParams, OsdParams,
    OsdProfile, Plan, PlanSpec, QrnParams, RfidParams, RfidProfile, Round, Rs1bBasis, Rs1bParams,
    Rs1bSoftMode, Rx, ShortAlgorithm, ShortProfile, SoftResult, Status, Termination, VaraControl,
    VaraFrameKind, VaraHfParams, VaraRate, VaraState, VerifyPolicy, ViterbiWavaParams, Workspace,
    BOBCAT_ABI_VERSION, BOBCAT_CHECK_REENCODE, BOBCAT_CHECK_SYNDROME, BOBCAT_LOG_ZERO,
    BOBCAT_OSD_FLAG_DMIN_TAIL, BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER, BOBCAT_TAIL_CELL,
    BOBCAT_V_CALIBRATED, BOBCAT_V_COMPLETE, BOBCAT_V_FORNEY_PASS, BOBCAT_V_NP_PASS,
    BOBCAT_V_TAIL_BOUND, BOBCAT_WORKSPACE_ALIGN,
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

#[derive(Clone, Debug, Default)]
struct CalCellRecord {
    calibration_id: u32,
    model: u32,
    fa_bits: u32,
    odds_bits: u32,
    looks: u32,
    min_cands: u32,
    llr_scale_q16: Option<u32>,
    min_llr_scale_q16: Option<u32>,
    max_llr_scale_q16: Option<u32>,
    es_n0_q20: Option<u32>,
    sigma2_q20: Option<u32>,
}

fn extract_json_u64(obj: &str, key: &str) -> Option<u64> {
    let needle = format!("\"{key}\"");
    let pos = obj.find(&needle)?;
    let after = &obj[pos + needle.len()..];
    let colon = after.find(':')?;
    let val_str = after[colon + 1..].trim_start();
    let end = val_str
        .find(|c: char| !c.is_ascii_digit())
        .unwrap_or(val_str.len());
    if end == 0 {
        return None;
    }
    val_str[..end].parse::<u64>().ok()
}

fn extract_json_str<'a>(obj: &'a str, key: &str) -> Option<&'a str> {
    let needle = format!("\"{key}\"");
    let pos = obj.find(&needle)?;
    let after = &obj[pos + needle.len()..];
    let colon = after.find(':')?;
    let val_str = after[colon + 1..].trim_start();
    let rest = val_str.strip_prefix('"')?;
    let mut escaped = false;
    for (idx, ch) in rest.char_indices() {
        if escaped {
            escaped = false;
            continue;
        }
        if ch == '\\' {
            escaped = true;
        } else if ch == '"' {
            return Some(&rest[..idx]);
        }
    }
    None
}

fn parse_calibration_cell_from_json(text: &str, profile_or_label: &str) -> Option<CalCellRecord> {
    let cells_pos = text.find("\"cells\"")?;
    let mut rest = &text[cells_pos..];
    while let Some(open) = rest.find('{') {
        let after_open = &rest[open + 1..];
        let mut depth: i32 = 1;
        let mut in_str = false;
        let mut escaped = false;
        let mut close_opt: Option<usize> = None;
        for (idx, ch) in after_open.char_indices() {
            if in_str {
                if escaped {
                    escaped = false;
                } else if ch == '\\' {
                    escaped = true;
                } else if ch == '"' {
                    in_str = false;
                }
                continue;
            }
            if ch == '"' {
                in_str = true;
            } else if ch == '{' {
                depth += 1;
            } else if ch == '}' {
                depth -= 1;
                if depth == 0 {
                    close_opt = Some(idx);
                    break;
                }
            }
        }
        let close = close_opt?;
        let obj = &after_open[..close];
        let prof = extract_json_str(obj, "profile")
            .or_else(|| extract_json_str(obj, "label"))
            .unwrap_or("");
        if prof == profile_or_label {
            let cal_id = extract_json_u64(obj, "calibration_id")? as u32;
            let model = extract_json_u64(obj, "model").unwrap_or(1) as u32;
            let fa_bits = extract_json_u64(obj, "fa_bits").unwrap_or(20) as u32;
            let odds_bits = extract_json_u64(obj, "odds_bits").unwrap_or(8) as u32;
            let looks = extract_json_u64(obj, "looks").unwrap_or(1) as u32;
            let min_cands = extract_json_u64(obj, "min_cands").unwrap_or(1) as u32;
            let llr_scale_q16 = extract_json_u64(obj, "llr_scale_q16").map(|v| v as u32);
            let min_llr_scale_q16 = extract_json_u64(obj, "min_llr_scale_q16").map(|v| v as u32);
            let max_llr_scale_q16 = extract_json_u64(obj, "max_llr_scale_q16").map(|v| v as u32);
            let es_n0_q20 = extract_json_u64(obj, "es_n0_q20")
                .or_else(|| extract_json_u64(obj, "min_es_n0_q20"))
                .map(|v| v as u32);
            let sigma2_q20 = extract_json_u64(obj, "sigma2_q20")
                .map(|v| v as u32)
                .or_else(|| {
                    es_n0_q20.and_then(|es| {
                        if es == 0 {
                            None
                        } else {
                            let q = ((1u64 << 39) + ((es as u64) >> 1)) / (es as u64);
                            Some(q.clamp(1, u32::MAX as u64) as u32)
                        }
                    })
                });
            return Some(CalCellRecord {
                calibration_id: cal_id,
                model,
                fa_bits,
                odds_bits,
                looks,
                min_cands,
                llr_scale_q16,
                min_llr_scale_q16,
                max_llr_scale_q16,
                es_n0_q20,
                sigma2_q20,
            });
        }
        rest = &after_open[close + 1..];
    }
    None
}

fn lookup_calibration_cell(profile_or_label: &str) -> Option<CalCellRecord> {
    let manifest = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR"));
    let json_path = manifest.join("../../../data/calibration.json");
    let text = std::fs::read_to_string(&json_path)
        .unwrap_or_else(|e| panic!("failed to read {}: {e}", json_path.display()));
    parse_calibration_cell_from_json(&text, profile_or_label)
}

fn apply_cell_policy(mut pol: VerifyPolicy, cell: &CalCellRecord) -> VerifyPolicy {
    pol = pol
        .with_model(cell.model)
        .with_fa_bits(cell.fa_bits)
        .with_odds_bits(cell.odds_bits)
        .with_looks(cell.looks)
        .with_tail_mode(BOBCAT_TAIL_CELL)
        .with_calibration_id(cell.calibration_id);
    let mut scale = cell.llr_scale_q16.unwrap_or(65_536);
    if let (Some(lo), Some(hi)) = (cell.min_llr_scale_q16, cell.max_llr_scale_q16) {
        if hi >= lo && lo > 0 {
            scale = scale.clamp(lo, hi);
        }
    }
    pol = pol.with_llr_scale_q16(scale);
    if let Some(es) = cell.es_n0_q20 {
        pol = pol.with_es_n0_q20(es);
    }

    pol
}

#[test]
fn diagnostics_bounds_and_all_isa_selectors() {
    assert_send::<Context>();
    assert_sync::<Context>();
    assert_send::<Plan>();
    assert_sync::<Plan>();
    assert_send::<Workspace>();
    assert_send::<VaraState>();

    assert_eq!(version_string(), "2.0.1");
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

    // Quantize Q12 -> Q3 (i8) and Q8 (i16) using ChannelModel
    let ch = ChannelModel::default();
    let samples = [4096i16, -4096, 0, 2048, -2048, 1024, -1024, 512];
    let mut llrs8 = [0i8; 8];
    let mut llrs16 = [0i16; 8];
    ctx.quantize_i8(&ch, &samples, &mut llrs8).unwrap();
    ctx.quantize_i16(&ch, &samples, &mut llrs16).unwrap();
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
    let mut rep = [HardResult::default()];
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
    let mut ccsds_rep = [HardResult::default()];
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

    // 3. QR Format header (copies=2 via GolayShort) soft-ML decode + equal-opposite tie VTC non-mutation
    let qp = GolayShortParams::new(ShortProfile::QrFormat, ShortAlgorithm::Ml).with_copies(2);
    ws.ensure_len(golay_short_workspace_bytes(&qp).unwrap())
        .unwrap();
    let pol = VerifyPolicy::new().unwrap().with_odds_bits(10);
    let mut tie_llrs = [0i16; 30];
    for i in 0..15 {
        tie_llrs[i] = 1024;
        tie_llrs[15 + i] = -1024;
    }
    let tie_rx = Rx::new(&pol, LlrSlice::I16(&tie_llrs));
    let mut val = [0x77u8; 1];
    let mut qrep = SoftResult::default();
    let err = ctx
        .golay_short_decode_soft(&qp, &tie_rx, &mut ws, &mut val, &mut qrep)
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::RejectedUnverified));
    assert_eq!(val, [0x77u8; 1]);
    assert_eq!(qrep, SoftResult::default());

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
        &[g_rx],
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
    let mut empty_reps: [HardResult; 0] = [];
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
        let st_unalign = purrfec_bobcat_sys::bobcat_rs1b_encode(
            ctx.as_raw(),
            rs_p.as_raw(),
            1,
            purrfec_bobcat_sys::bobcat_ro_t {
                data: msg.as_ptr().cast(),
                bytes: msg.len(),
            },
            purrfec_bobcat_sys::bobcat_rw_t {
                data: bad_ptr.cast(),
                bytes: ws_need,
            },
            purrfec_bobcat_sys::bobcat_rw_t {
                data: cw.as_mut_ptr().cast(),
                bytes: cw.len(),
            },
        );
        assert_eq!(st_unalign, purrfec_bobcat_sys::BOBCAT_ERR_UNALIGNED_WORKSPACE);

        let mut overlap_buf = [0u8; 26];
        overlap_buf[..9].copy_from_slice(&msg);
        let mut aligned_ws = vec![0u8; ws_need + 64];
        let align_off = (64 - (aligned_ws.as_ptr() as usize % 64)) % 64;
        let ws_ptr = aligned_ws.as_mut_ptr().add(align_off);
        let st_overlap = purrfec_bobcat_sys::bobcat_rs1b_encode(
            ctx.as_raw(),
            rs_p.as_raw(),
            1,
            purrfec_bobcat_sys::bobcat_ro_t {
                data: overlap_buf.as_ptr().cast(),
                bytes: 9,
            },
            purrfec_bobcat_sys::bobcat_rw_t {
                data: ws_ptr.cast(),
                bytes: ws_need,
            },
            purrfec_bobcat_sys::bobcat_rw_t {
                data: overlap_buf.as_mut_ptr().cast(),
                bytes: 26,
            },
        );
        assert_eq!(st_overlap, purrfec_bobcat_sys::BOBCAT_ERR_OVERLAP);
    }
}

#[test]
fn multithreaded_shared_context_and_m3_surface_link_cleanly() {
    let osd_cell = lookup_calibration_cell("OSD_EBCH128_O2_B8_L1")
        .expect("OSD_EBCH128_O2_B8_L1 cell in data/calibration.json");
    let rs26_cell = lookup_calibration_cell("RS1B_26_9_POLY_GMD_B8_L1")
        .expect("RS1B_26_9_POLY_GMD_B8_L1 cell in data/calibration.json");
    let ctx = Arc::new(Context::new(Isa::Auto).unwrap());
    let mut handles = Vec::new();
    for tid in 0..8usize {
        let c = Arc::clone(&ctx);
        let osd_cell_t = osd_cell.clone();
        handles.push(std::thread::spawn(move || {
            let osd_p = OsdParams::ebch128(2);
            let mut ws = Workspace::new(osd_workspace_bytes(&osd_p).unwrap()).unwrap();
            let pol = apply_cell_policy(
                VerifyPolicy::new().unwrap().with_odds_bits(8),
                &osd_cell_t,
            );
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

    // Negative check: RS(26,9) calibration_id must fail closed on eBCH(128,64) OSD-2
    {
        let osd_p = OsdParams::ebch128(2);
        let mut ws = Workspace::new(osd_workspace_bytes(&osd_p).unwrap()).unwrap();
        let mut cw = [0u8; 16];
        ctx.osd_encode(&osd_p, &[1, 2, 3, 4, 5, 6, 7, 8], &mut ws, &mut cw).unwrap();
        let llrs = bits_to_llrs_q8(&cw, 128, 1280);
        let wrong_pol = apply_cell_policy(
            VerifyPolicy::new().unwrap().with_odds_bits(8),
            &rs26_cell,
        );
        let rx = Rx::new(&wrong_pol, LlrSlice::I16(&llrs));
        let mut out = [0xEEu8; 8];
        let mut rep = DecodeResult::default();
        let err = ctx.osd_decode(&osd_p, &rx, &mut ws, &mut out, &mut rep).unwrap_err();
        assert_eq!(err.code(), purrfec_bobcat_sys::BOBCAT_ERR_CALIBRATION);
        assert_eq!(out, [0xEEu8; 8]);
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

    // Exercise live M3-B VARA-HF (QRN + BHF1 control + 2-RV IR-HARQ combine -> decode -> verified ACK)
    let qrn_p = QrnParams::new(16, 32, 9, 65_536, 16_777_216);
    let mut qrn_res = [0i16; 16 * 9];
    for (i, slot) in qrn_res.iter_mut().enumerate() {
        *slot = ((i * 173) % 900) as i16 - 450;
    }
    let mut qrn_mat = [0i16; 16 * 32];
    for (i, slot) in qrn_mat.iter_mut().enumerate() {
        *slot = if (i & 1) != 0 { -3800 } else { 3800 };
    }
    let mut var_q24 = [0u32; 16];
    let mut llrs_q8 = [0i16; 16 * 32];
    ctx.vara_hf_qrn(&qrn_p, &qrn_res, &qrn_mat, &mut var_q24, &mut llrs_q8)
        .unwrap();
    assert!(var_q24.iter().all(|&v| v >= 65_536));
    assert!(llrs_q8[0] > 0 && llrs_q8[1] < 0);

    let vara_p = VaraHfParams::new(128, VaraRate::R7_8, VaraControl::Wava, 0x1234, 0x5678);
    let vara_ws_bytes = vara_hf_workspace_bytes(&vara_p).unwrap();
    assert_eq!(vara_ws_bytes, 2_097_152);
    assert_eq!(vara_hf_state_bytes(&vara_p).unwrap(), 512 + 32 * 128);
    let mut vara_ws = Workspace::new(vara_ws_bytes).unwrap();

    let rnd0 = Round::new(VaraFrameKind::Data, 0, 0, 0x1234, 0x5678, 128, VaraRate::R7_8);
    let rnd1 = Round::new(VaraFrameKind::Data, 1, 0, 0x1234, 0x5678, 128, VaraRate::R7_8);
    let mut ctrl_cw = [0u8; 16];
    ctx.vara_hf_control_encode(&vara_p, &rnd0, &mut vara_ws, &mut ctrl_cw)
        .unwrap();
    assert_eq!(
        ctrl_cw,
        [0x96, 0xab, 0x03, 0x70, 0x5c, 0x47, 0xe0, 0x23, 0xe0, 0x75, 0xc0, 0x00, 0x03, 0xbd, 0xbd, 0x47]
    );
    let mut ctrl_llrs = bits_to_llrs_q8(&ctrl_cw, 128, 2200);
    ctrl_llrs[13] = -ctrl_llrs[13] / 2;
    ctrl_llrs[71] = -ctrl_llrs[71] / 2;
    let vara_ref = [2048i16; 128];
    let ctrl_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(24)
        .with_odds_bits(20)
        .with_looks(1);
    let ctrl_rx = Rx::with_reference(&ctrl_pol, LlrSlice::I16(&ctrl_llrs), LlrSlice::I16(&vara_ref));
    let mut dec_rnd = Round::default();
    let mut ctrl_rep = DecodeResult::default();
    ctx.vara_hf_control_decode(&vara_p, &ctrl_rx, &mut vara_ws, &mut dec_rnd, &mut ctrl_rep)
        .unwrap();
    assert_eq!(dec_rnd, rnd0);
    assert!(ctrl_rep.is_accepted());

    let vara_payload = [0u8; 6];
    let mut rv0_tx = [0u8; 19];
    let mut rv1_tx = [0u8; 7];
    ctx.vara_hf_encode(&vara_p, &rnd0, &vara_payload, &mut vara_ws, &mut rv0_tx)
        .unwrap();
    ctx.vara_hf_encode(&vara_p, &rnd1, &vara_payload, &mut vara_ws, &mut rv1_tx)
        .unwrap();
    let vara_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(24)
        .with_odds_bits(20)
        .with_looks(40);
    let mut st = VaraState::new(&ctx, &vara_p, &vara_pol).unwrap();
    let rv0_llrs = bits_to_llrs_q8(&rv0_tx, 147, 2048);
    let rv1_llrs = bits_to_llrs_q8(&rv1_tx, 56, 2048);
    let rx0 = Rx::with_reference(&vara_pol, LlrSlice::I16(&rv0_llrs), LlrSlice::I16(&vara_ref));
    let rx1 = Rx::unpolicied_with_reference(LlrSlice::I16(&rv1_llrs), LlrSlice::I16(&vara_ref));
    ctx.vara_hf_combine(&mut st, &rnd0, &rx0, &mut vara_ws)
        .unwrap();
    ctx.vara_hf_combine(&mut st, &rnd1, &rx1, &mut vara_ws)
        .unwrap();
    let mut dec_pay = [0xAAu8; 6];
    let mut vara_rep = DecodeResult::default();
    ctx.vara_hf_decode(&st, &mut vara_ws, &mut dec_pay, &mut vara_rep)
        .unwrap();
    assert_eq!(dec_pay, vara_payload);
    assert!(vara_rep.is_accepted());

    let mut ack_sentinel = [0xCCu8; 16];
    assert_eq!(
        ctx.vara_hf_ack(&st, &[0, 0, 0, 0, 0, 1], &mut vara_ws, &mut ack_sentinel)
            .unwrap_err()
            .status(),
        Some(Status::RejectedUnverified)
    );
    assert_eq!(ack_sentinel, [0xCCu8; 16]);
    let mut ack16 = [0u8; 16];
    ctx.vara_hf_ack(&st, &vara_payload, &mut vara_ws, &mut ack16)
        .unwrap();
    assert_eq!(
        ack16,
        [0x98, 0x5d, 0x2f, 0x70, 0x5c, 0x47, 0xe0, 0x23, 0xe0, 0x75, 0xc0, 0xef, 0x83, 0x6f, 0x02, 0xf7]
    );

    // Exercise live M3-B ADS-B (dual BOBCAT_EXPERIMENTAL_ADSB gate + Mode-S DF17 1-bit repair)
    let mut df17 = [0x8Du8, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0, 0, 0];
    let mut reg = 0u32;
    for i in 0..88usize {
        let b = ((df17[i >> 3] >> (7 - (i & 7))) & 1) as u32;
        let fb = ((reg >> 23) & 1) ^ b;
        reg = ((reg << 1) & 0xFF_FFFF) ^ if fb != 0 { 0xFF_F409 } else { 0 };
    }
    df17[11] = ((reg >> 16) & 0xFF) as u8;
    df17[12] = ((reg >> 8) & 0xFF) as u8;
    df17[13] = (reg & 0xFF) as u8;

    let adsb_p_opt = AdsbParams::new(BOBCAT_EXPERIMENTAL_ADSB, BOBCAT_NO_INDEX, 0, BOBCAT_NO_INDEX, 0);
    let adsb_p_no = AdsbParams::new(0, BOBCAT_NO_INDEX, 0, BOBCAT_NO_INDEX, 0);
    let adsb_ws_bytes = adsb_workspace_bytes(&adsb_p_opt).unwrap();
    let mut adsb_ws = Workspace::new(adsb_ws_bytes).unwrap();
    let adsb_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(24)
        .with_odds_bits(10)
        .with_looks(1);
    let mut adsb_llrs = bits_to_llrs_q8(&df17, 112, 3200);
    adsb_llrs[53] = -adsb_llrs[53] / 18;
    let adsb_sums = [4096i16; 112];
    let adsb_ref = [3200i16; 16];
    let adsb_rx = Rx::with_reference(&adsb_pol, LlrSlice::I16(&adsb_llrs), LlrSlice::I16(&adsb_ref));
    let mut adsb_out = [0xEEu8; 14];
    let mut adsb_rep = DecodeResult::default();
    assert_eq!(
        ctx.adsb_decode(&adsb_p_opt, &adsb_rx, &adsb_sums, &mut adsb_ws, &mut adsb_out, &mut adsb_rep)
            .unwrap_err()
            .status(),
        Some(Status::ExperimentalOptInRequired)
    );
    assert_eq!(adsb_out, [0xEEu8; 14]);
    let ctx_exp = Context::with_flags(Isa::Auto, BOBCAT_EXPERIMENTAL_ADSB).unwrap();
    assert_eq!(
        ctx_exp
            .adsb_decode(&adsb_p_no, &adsb_rx, &adsb_sums, &mut adsb_ws, &mut adsb_out, &mut adsb_rep)
            .unwrap_err()
            .status(),
        Some(Status::ExperimentalOptInRequired)
    );
    assert_eq!(adsb_out, [0xEEu8; 14]);
    ctx_exp
        .adsb_decode(&adsb_p_opt, &adsb_rx, &adsb_sums, &mut adsb_ws, &mut adsb_out, &mut adsb_rep)
        .unwrap();
    assert_eq!(adsb_out, df17);
    assert!(adsb_rep.is_accepted());
    assert_eq!(adsb_rep.corrected(), 1);
    assert_ne!(adsb_rep.verify().flags() & BOBCAT_V_EXPERIMENTAL, 0);

    // Exercise live M3-B BLE Coded PHY S=2 (88-bit PDU encode -> soft-decode round-trip)
    let ble_pdu = [0x42u8, 0x09, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 0x01, 0x02, 0x03];
    let ble_p = BleParams::new(2, 88, 0x8E89_BED6, 0x555555, 38, 32);
    let mut ble_ws = Workspace::new(ble_workspace_bytes(&ble_p).unwrap()).unwrap();
    let mut ble_chips = [0u8; 66]; // 526 chips
    ctx.ble_encode(&ble_p, &ble_pdu, &mut ble_ws, &mut ble_chips)
        .unwrap();
    let ble_llrs = bits_to_llrs_q8(&ble_chips, 526, 1800);
    let ble_ref = [2400i16; 32];
    let ble_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(20)
        .with_odds_bits(12)
        .with_looks(1);
    let ble_rx = Rx::with_reference(&ble_pol, LlrSlice::I16(&ble_llrs), LlrSlice::I16(&ble_ref));
    let mut ble_out = [0u8; 11];
    let mut ble_rep = DecodeResult::default();
    ctx.ble_decode(&ble_p, &ble_rx, &mut ble_ws, &mut ble_out, &mut ble_rep)
        .unwrap();
    assert_eq!(ble_out, ble_pdu);
    assert!(ble_rep.is_accepted());

    // Exercise live M3-B RFID Gen2 (22b Reader Query + 128b Tag EPC FM0 decode)
    let rfid_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(20)
        .with_odds_bits(10)
        .with_looks(1);
    let rfid_q_p = RfidParams::query();
    let mut rfid_ws = Workspace::new(rfid_workspace_bytes(&rfid_q_p).unwrap()).unwrap();
    let q22 = [0x80u8, 0x00, 0x40];
    let q_llrs = bits_to_llrs_q8(&q22, 22, 3200);
    let q_ref = [3200i16; 16];
    let q_rx = Rx::with_reference(&rfid_pol, LlrSlice::I16(&q_llrs), LlrSlice::I16(&q_ref));
    let mut q_out = [0xFFu8; 3];
    let mut q_rep = DecodeResult::default();
    ctx.rfid_decode(&rfid_q_p, &q_rx, &mut rfid_ws, &mut q_out, &mut q_rep)
        .unwrap();
    assert_eq!(q_out, [0x80, 0x00, 0x00]);
    assert!(q_rep.is_accepted());

    let pkt16 = [
        0x30u8, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05,
        0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0xff, 0x27,
    ];
    let mut half_fm0 = [0u8; 32];
    let mut lvl = 0u8;
    for i in 0..128usize {
        let b = (pkt16[i >> 3] >> (7 - (i & 7))) & 1;
        let a = lvl ^ 1;
        let d = a ^ (1 - b);
        lvl = d;
        if a != 0 {
            half_fm0[(2 * i) >> 3] |= 1u8 << (7 - ((2 * i) & 7));
        }
        if d != 0 {
            half_fm0[(2 * i + 1) >> 3] |= 1u8 << (7 - ((2 * i + 1) & 7));
        }
    }
    let rfid_epc_p = RfidParams::new(
        RfidProfile::Epc,
        MlseParams::new(LineCode::Fm0, 128, 1, 16, 0, 0),
    );
    rfid_ws.ensure_len(rfid_workspace_bytes(&rfid_epc_p).unwrap()).unwrap();
    let epc_llrs = bits_to_llrs_q8(&half_fm0, 256, 3200);
    let epc_ref = [2800i16; 16];
    let epc_rx = Rx::with_reference(&rfid_pol, LlrSlice::I16(&epc_llrs), LlrSlice::I16(&epc_ref));
    let mut epc_out = [0u8; 14];
    let mut epc_rep = DecodeResult::default();
    ctx.rfid_decode(&rfid_epc_p, &epc_rx, &mut rfid_ws, &mut epc_out, &mut epc_rep)
        .unwrap();
    assert_eq!(epc_out, pkt16[..14]);
    assert!(epc_rep.is_accepted());
}


#[test]
fn rs1b_decode_soft_multiword_and_mismatch_guards() {
    let ctx = Context::new(Isa::Auto).unwrap();
    let qr_p = Rs1bParams::qr(26, 9).with_soft_mode(Rs1bSoftMode::GmdChase);
    let mut ws = Workspace::new(rs1b_workspace_bytes(&qr_p, 64).unwrap()).unwrap();

    // Multi-word RS1B soft GMD/Chase decode across words = 2 and words = 64
    for &words in &[2usize, 64usize] {
        let mut msgs = vec![0u8; words * 9];
        for (i, b) in msgs.iter_mut().enumerate() {
            *b = ((i * 41 + 17) & 0xFF) as u8;
        }
        let mut cws = vec![0u8; words * 26];
        ctx.rs1b_encode(&qr_p, words, &msgs, &mut ws, &mut cws)
            .unwrap();

        let mut all_llrs = Vec::with_capacity(words * 26 * 8);
        for w in 0..words {
            let mut w_llrs = bits_to_llrs_q8(&cws[w * 26..(w + 1) * 26], 26 * 8, 4096);
            // 9 weak bit flips across 9 distinct bytes (> hard radius t = 8)
            for e in 0..9usize {
                let bit_pos = (e * 2 + 1) * 8 + (w % 7);
                let weak = (16 + e * 4) as i16;
                w_llrs[bit_pos] = if w_llrs[bit_pos] > 0 { -weak } else { weak };
            }
            all_llrs.extend_from_slice(&w_llrs);
        }

        let pol = VerifyPolicy::new()
            .unwrap()
            .with_odds_bits(8)
            .with_looks(words as u32);
        let rxs: Vec<Rx<'_>> = (0..words)
            .map(|w| Rx::new(&pol, LlrSlice::I16(&all_llrs[w * 208..(w + 1) * 208])))
            .collect();
        let mut out = vec![0xEEu8; words * 26];
        let mut reps = vec![DecodeResult::default(); words];
        ctx.rs1b_decode_soft(&qr_p, &rxs, None, &mut ws, &mut out, &mut reps)
            .unwrap();
        assert_eq!(out, cws);
        for (w, rep) in reps.iter().enumerate() {
            assert!(rep.is_accepted(), "word {w}/{words} not accepted");
            assert_eq!(rep.corrected(), 9);
        }
    }

    // Mismatch & empty slice rejection without mutating output/report sentinels
    let pol2 = VerifyPolicy::new().unwrap().with_odds_bits(8).with_looks(2);
    let dummy_llrs = [3200i16; 2 * 208];
    let rxs2 = [
        Rx::new(&pol2, LlrSlice::I16(&dummy_llrs[..208])),
        Rx::new(&pol2, LlrSlice::I16(&dummy_llrs[208..])),
    ];
    let empty_rxs: [Rx<'_>; 0] = [];
    let mut sentinel_out = [0xA5u8; 2 * 26];
    let mut rep1 = [DecodeResult::default(); 1];
    let mut rep2 = [DecodeResult::default(); 2];
    let mut rep3 = [DecodeResult::default(); 3];
    let mut rep0: [DecodeResult; 0] = [];

    assert_eq!(
        ctx.rs1b_decode_soft(&qr_p, &empty_rxs, None, &mut ws, &mut sentinel_out, &mut rep2)
            .unwrap_err()
            .status(),
        Some(Status::InvalidArg)
    );
    assert_eq!(sentinel_out, [0xA5u8; 2 * 26]);

    assert_eq!(
        ctx.rs1b_decode_soft(&qr_p, &rxs2, None, &mut ws, &mut sentinel_out, &mut rep0)
            .unwrap_err()
            .status(),
        Some(Status::InvalidArg)
    );
    assert_eq!(sentinel_out, [0xA5u8; 2 * 26]);

    assert_eq!(
        ctx.rs1b_decode_soft(&qr_p, &rxs2, None, &mut ws, &mut sentinel_out, &mut rep1)
            .unwrap_err()
            .status(),
        Some(Status::BufferTooSmall)
    );
    assert_eq!(sentinel_out, [0xA5u8; 2 * 26]);

    // B-11: reports.len() > words (3 >= 2) is accepted; trailing element rep3[2] stays untouched!
    let mut ok_out2 = [0u8; 2 * 26];
    let untouched_tail = SoftResult::default();
    rep3[2] = untouched_tail;
    let cw_zero2 = {
        let mut z = [0u8; 2 * 26];
        ctx.rs1b_encode(&qr_p, 2, &[0x42u8; 2 * 9], &mut ws, &mut z).unwrap();
        z
    };
    let clean_llrs2 = bits_to_llrs_q8(&cw_zero2, 2 * 208, 4608);
    let clean_rxs2 = [
        Rx::new(&pol2, LlrSlice::I16(&clean_llrs2[..208])),
        Rx::new(&pol2, LlrSlice::I16(&clean_llrs2[208..])),
    ];
    ctx.rs1b_decode_soft(&qr_p, &clean_rxs2, None, &mut ws, &mut ok_out2, &mut rep3)
        .unwrap();
    assert_eq!(ok_out2, cw_zero2);
    assert!(rep3[0].is_accepted() && rep3[1].is_accepted());
    assert_eq!(rep3[2], untouched_tail);

    assert_eq!(
        ctx.rs1b_decode_soft(&qr_p, &rxs2, None, &mut ws, &mut sentinel_out[..51], &mut rep2)
            .unwrap_err()
            .status(),
        Some(Status::BufferTooSmall)
    );
    assert_eq!(sentinel_out, [0xA5u8; 2 * 26]);
}

#[test]
fn tc63_strict_vs_ignore_filler_parity_and_singleton_tail_cell_guard() {
    assert_eq!(BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER, 4);

    let ctx = Context::new(Isa::Auto).unwrap();
    let strict_p = GolayShortParams::new(ShortProfile::Tc63, ShortAlgorithm::Ml);
    let ignore_p = GolayShortParams::new(ShortProfile::Tc63, ShortAlgorithm::Ml)
        .with_flags(BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER);

    let mut ws = Workspace::new(golay_short_workspace_bytes(&strict_p).unwrap()).unwrap();
    let msg = [0x01u8, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD];
    let mut cw = [0u8; 8];
    ctx.golay_short_encode(&strict_p, &msg, &mut ws, &mut cw)
        .unwrap();
    assert_eq!(cw[7] & 1, 0, "encoded TC63 filler bit must be zero");

    // Hard decode: flip filler bit (bit 63) + 1 data bit (bit 0)
    let mut rx_hard = cw;
    rx_hard[0] ^= 0x80;
    rx_hard[7] |= 0x01;

    let mut strict_out = [0xEEu8; 7];
    let mut strict_rep = HardResult::default();
    assert_eq!(
        ctx.golay_short_decode(&strict_p, &rx_hard, &mut ws, &mut strict_out, &mut strict_rep)
            .unwrap_err()
            .status(),
        Some(Status::Uncorrectable)
    );
    assert_eq!(strict_out, [0xEEu8; 7]);

    let mut ignore_out = [0u8; 7];
    let mut ignore_rep = HardResult::default();
    ctx.golay_short_decode(&ignore_p, &rx_hard, &mut ws, &mut ignore_out, &mut ignore_rep)
        .unwrap();
    assert_eq!(ignore_out, msg);
    assert_eq!(ignore_rep.corrected(), 1);

    // Soft decode: 32 reference bits + 63 TC63 bits = 39 bits clean NP evidence (>= fa_bits=20),
    // while strict uap=0 includes nonzero filler llrs[63] = -8000 (-31.25 bits -> 8.75 < 20 -> rejected!)
    let mut soft_llrs = bits_to_llrs_q8(&cw, 64, 1800);
    soft_llrs[63] = -8000;
    let ref_llrs = [1800i16; 32];
    let pol = VerifyPolicy::new().unwrap().with_odds_bits(6);
    let rx_soft = Rx::with_reference(&pol, LlrSlice::I16(&soft_llrs), LlrSlice::I16(&ref_llrs));

    let mut soft_sentinel = [0xDDu8; 7];
    let mut soft_strict_rep = DecodeResult::default();
    assert_eq!(
        ctx.golay_short_decode_soft(
            &strict_p,
            &rx_soft,
            &mut ws,
            &mut soft_sentinel,
            &mut soft_strict_rep,
        )
        .unwrap_err()
        .status(),
        Some(Status::RejectedUnverified)
    );
    assert_eq!(soft_sentinel, [0xDDu8; 7]);

    let mut soft_ok_out = [0u8; 7];
    let mut soft_ok_rep = DecodeResult::default();
    ctx.golay_short_decode_soft(&ignore_p, &rx_soft, &mut ws, &mut soft_ok_out, &mut soft_ok_rep)
        .unwrap();
    assert_eq!(soft_ok_out, msg);
    assert!(soft_ok_rep.is_accepted());

    // Standalone bobcat_verify singleton TAIL_CELL fail-closed guard
    ws.ensure_len(verify_workspace_bytes(2).unwrap()).unwrap();
    let checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
    let singleton = [Candidate::new(0, 32 << 16, 32 << 16, checks, 0, 24)];
    let ev = Evidence::new(BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 40 << 16);

    let rs26_cell = lookup_calibration_cell("RS1B_26_9_POLY_GMD_B8_L1")
        .expect("RS1B_26_9_POLY_GMD_B8_L1 cell");
    let bad_cell_pol = apply_cell_policy(VerifyPolicy::new().unwrap().with_odds_bits(8), &rs26_cell);
    assert!(matches!(
        ctx.verify(&bad_cell_pol, &ev, &singleton, &mut ws)
            .unwrap_err()
            .status(),
        Some(Status::Calibration | Status::InvalidArg)
    ));

    // R3-NIT-03: String-literal-aware JSON brace parser handles embedded '{', '}', and '\"' inside strings
    let synthetic_json = r#"{"cells":[{"note":"braces { } and \"escaped } {\" inside string","profile":"SYN_TEST","calibration_id":12345,"model":1,"fa_bits":20,"odds_bits":8,"looks":1,"es_n0_q20":2097152,"sigma2_q20":262144}]}"#;
    let syn_rec = parse_calibration_cell_from_json(synthetic_json, "SYN_TEST").expect("parsed synthetic record");
    assert_eq!(syn_rec.calibration_id, 12345);
    assert_eq!(syn_rec.es_n0_q20, Some(2_097_152));
    assert_eq!(syn_rec.sigma2_q20, Some(262_144));

    // R3-P0-01: Default 0 dB (es_n0_q20 = 1_048_576, sigma2_q20 = 524_288) MUST fail closed under BOBCAT_TAIL_CELL
    let m17_cell = lookup_calibration_cell("SHORT_M17_ML_B8_L1").expect("SHORT_M17_ML_B8_L1 cell");
    let m17_p = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml);
    let m17_msg = [0xA5u8, 0x70u8];
    let mut m17_cw = [0u8; 3];
    ws.ensure_len(golay_short_workspace_bytes(&m17_p).unwrap()).unwrap();
    ctx.golay_short_encode(&m17_p, &m17_msg, &mut ws, &mut m17_cw).unwrap();
    let mut m17_q8 = [0i16; 24];
    for i in 0..24 {
        let bit = (m17_cw[i >> 3] >> (7 - (i & 7))) & 1;
        m17_q8[i] = if bit != 0 { -2048 } else { 2048 };
    }
    let m17_ref = [2048i16; 32];
    let pol_m17_ok = apply_cell_policy(VerifyPolicy::new().unwrap(), &m17_cell);
    let rx_m17_ok = Rx::with_reference(&pol_m17_ok, LlrSlice::I16(&m17_q8), LlrSlice::I16(&m17_ref));
    let mut m17_out = [0u8; 2];
    let mut m17_rep = DecodeResult::default();
    ctx.golay_short_decode_soft(&m17_p, &rx_m17_ok, &mut ws, &mut m17_out, &mut m17_rep).unwrap();
    assert_eq!(m17_out, m17_msg);

    let pol_m17_0db = pol_m17_ok.with_es_n0_q20(1_048_576);
    let rx_m17_0db = Rx::with_reference(&pol_m17_0db, LlrSlice::I16(&m17_q8), LlrSlice::I16(&m17_ref));
    assert_eq!(
        ctx.golay_short_decode_soft(&m17_p, &rx_m17_0db, &mut ws, &mut m17_out, &mut m17_rep)
            .unwrap_err()
            .status(),
        Some(Status::Calibration)
    );

    if let Some(vcell) = lookup_calibration_cell("VERIFY_SIGN_F20_B10_L1") {
        if vcell.min_cands >= 2 || vcell.calibration_id != 3_402_200_036 {
            let vpol = apply_cell_policy(
                VerifyPolicy::new().unwrap().with_odds_bits(10).with_looks(1),
                &vcell,
            );
            if let Ok(vr) = ctx.verify(&vpol, &ev, &singleton, &mut ws) {
                assert!(
                    !vr.is_accepted(),
                    "singleton count == 1 standalone TAIL_CELL must fail closed"
                );
            }
        }
    }
}


#[test]
fn optical_short_batch_llr_stacker_and_symmetry_encoders() {
    let ctx = Context::new(Isa::Auto).unwrap();
    let ctx_scal = Context::new(Isa::Scalar).unwrap();
    let ctx_exp = Context::with_flags(Isa::Auto, BOBCAT_EXPERIMENTAL_ADSB).unwrap();

    // 1. LLR stacker + finalizer cross-ISA bit-exactness
    let mut f0 = [0i8; 131];
    let mut glare = [0u8; 131];
    for i in 0..131 {
        f0[i] = (((i * 41) % 255) as i16 - 127) as i8;
        glare[i] = if i % 9 == 0 { 1 } else { 0 };
    }
    let mut acc_a = [0i16; 131];
    let mut acc_s = [0i16; 131];
    ctx.llr_accumulate(&mut acc_a, &f0, Some(&glare), 310).unwrap();
    ctx_scal.llr_accumulate(&mut acc_s, &f0, Some(&glare), 310).unwrap();
    assert_eq!(acc_a, acc_s);
    ctx.llr_accumulate(&mut acc_a, &f0, None, 310).unwrap();
    ctx_scal.llr_accumulate(&mut acc_s, &f0, None, 310).unwrap();
    assert_eq!(acc_a, acc_s);
    let mut fin_a = [0i8; 131];
    let mut fin_s = [0i8; 131];
    ctx.llr_finalize_i8(&acc_a, &mut fin_a).unwrap();
    ctx_scal.llr_finalize_i8(&acc_s, &mut fin_s).unwrap();
    assert_eq!(fin_a, fin_s);

    // 2. Balanced coset + POLARITY_INVARIANT 64-look Golay(24,12) batch sweep
    let gp = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml)
        .with_flags(BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE)
        .with_coset_mask(BOBCAT_GOLAY24_COSET_BALANCED);
    let mut ws = Workspace::new(golay_short_workspace_bytes(&gp).unwrap()).unwrap();
    let msg = [0x17u8, 0xF0u8]; // tile ID 383 < 2048
    let mut cw = [0u8; 3];
    ctx.golay_short_encode(&gp, &msg, &mut ws, &mut cw).unwrap();

    let mut sweep = [0i8; 64 * 24];
    let win = 41usize;
    for s in 0..64 {
        for j in 0..24 {
            if s == win {
                let bit = (cw[j >> 3] >> (7 - (j & 7))) & 1;
                let mut v: i8 = if bit != 0 { 96 } else { -96 }; // inverted (-LLR) polarity!
                if j == 4 || j == 19 {
                    v = -v / 4;
                }
                sweep[s * 24 + j] = v;
            } else {
                let mut bg = cw;
                bg[0] ^= 0xE0;
                let f3 = 3 + (s % 21);
                bg[f3 >> 3] ^= 1u8 << (7 - (f3 & 7));
                let bit = (bg[j >> 3] >> (7 - (j & 7))) & 1;
                sweep[s * 24 + j] = if bit != 0 { -88 } else { 88 };
            }
        }
    }
    let ref8 = [96i8; 32];
    let pol = VerifyPolicy::new().unwrap().with_fa_bits(24).with_odds_bits(8).with_looks(1);
    let rx = Rx::with_reference(&pol, LlrSlice::I8(&sweep), LlrSlice::I8(&ref8));
    let mut out = [0u8; 2];
    let mut brep = ShortBatchResult::default();
    let mut looks_out = [ShortLook::default(); 64];
    ctx.short_decode_batch(&gp, &rx, 64, &mut ws, &mut out, &mut brep, Some(&mut looks_out)).unwrap();
    assert!(brep.is_accepted());
    assert_eq!(out, msg);
    assert_eq!(brep.hypothesis_index(), win as u32);
    assert_eq!(brep.polarity_flipped(), 1);
    assert_eq!(brep.effective_looks(), 128);
    assert!(brep.llr_margin() > 0);
    assert!(brep.posterior_q() > 0);
    assert_eq!(looks_out[win].corrected(), 2);
    assert_eq!(looks_out[win].polarity_flipped(), 1);

    // 3. QR Version (copies=2 via GolayShort), Adsb, and Rfid symmetry encoders
    let qp = GolayShortParams::new(ShortProfile::QrVersion, ShortAlgorithm::Ml).with_copies(2);
    ws.ensure_len(golay_short_workspace_bytes(&qp).unwrap()).unwrap();
    let mut qcw = [0u8; 5];
    ctx.golay_short_encode(&qp, &[25u8 << 2], &mut ws, &mut qcw).unwrap();
    let qllrs = bits_to_llrs_q8(&qcw, 36, 2200);
    let ref16 = [2200i16; 32];
    let qpol = pol.with_fa_bits(20).with_odds_bits(6);
    let qrx = Rx::with_reference(&qpol, LlrSlice::I16(&qllrs), LlrSlice::I16(&ref16));
    let mut qval = [0u8; 1];
    let mut qrep = SoftResult::default();
    ctx.golay_short_decode_soft(&qp, &qrx, &mut ws, &mut qval, &mut qrep).unwrap();
    assert_eq!(qval[0] >> 2, 25);
    assert!(qrep.is_accepted());

    let ap = AdsbParams::new(BOBCAT_EXPERIMENTAL_ADSB, BOBCAT_NO_INDEX, 0, BOBCAT_NO_INDEX, 0);
    ws.ensure_len(adsb_workspace_bytes(&ap).unwrap()).unwrap();
    let apay = [0x8Du8, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC];
    let mut afrm = [0u8; 14];
    ctx_exp.adsb_encode(&ap, &apay, &mut ws, &mut afrm).unwrap();
    assert_eq!(afrm, [0x8D, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0x44, 0x8F, 0xA7]);

    let df18_pay = [0x90u8, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC];
    let mut df18_frm = [0u8; 14];
    ctx_exp.adsb_encode(&ap, &df18_pay, &mut ws, &mut df18_frm).unwrap();
    assert_eq!(df18_frm, [0x90, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0x39, 0x83, 0x52]);

    let mut df11_frm = [0u8; 7];
    assert_eq!(
        ctx_exp.adsb_encode(&ap, &[0x59, 0xAB, 0xCD, 0xEF], &mut ws, &mut df11_frm).unwrap_err().status(),
        Some(Status::InvalidArg)
    );

    let rp = RfidParams::query();
    ws.ensure_len(rfid_workspace_bytes(&rp).unwrap()).unwrap();
    let mut rcw = [0u8; 3];
    ctx.rfid_encode(&rp, &[0x80, 0x00, 0x00], &mut ws, &mut rcw).unwrap();
    assert_eq!(rcw, [0x80, 0x00, 0x40]);

    // 4. Short profiles 9 & 10 wire KATs, 2-look tied rejection, Class B margin 24576 & Bonferroni boundary
    let p_fmt = GolayShortParams::new(ShortProfile::QrFormat, ShortAlgorithm::Ml);
    ws.ensure_len(golay_short_workspace_bytes(&p_fmt).unwrap()).unwrap();
    let mut cw_f0 = [0u8; 2];
    let mut cw_f1 = [0u8; 2];
    ctx.golay_short_encode(&p_fmt, &[0x00], &mut ws, &mut cw_f0).unwrap();
    ctx.golay_short_encode(&p_fmt, &[1u8 << 3], &mut ws, &mut cw_f1).unwrap();
    assert_eq!(cw_f0, [0xA8, 0x24]);
    let mut tied2 = Vec::with_capacity(30);
    tied2.extend_from_slice(&bits_to_llrs_q8(&cw_f0, 15, 4096));
    tied2.extend_from_slice(&bits_to_llrs_q8(&cw_f1, 15, 4096));
    let t_pol = pol.with_fa_bits(20).with_odds_bits(1);
    let t_rx = Rx::with_reference(&t_pol, LlrSlice::I16(&tied2), LlrSlice::I16(&ref16));
    let mut f_out = [0xEEu8; 1];
    assert_eq!(
        ctx.short_decode_batch(&p_fmt, &t_rx, 2, &mut ws, &mut f_out, &mut brep, None).unwrap_err().status(),
        Some(Status::RejectedUnverified)
    );
    assert_eq!(f_out, [0xEEu8]);

    let p_ver = GolayShortParams::new(ShortProfile::QrVersion, ShortAlgorithm::Ml)
        .with_flags(BOBCAT_SHORT_FLAG_POLARITY_INVARIANT);
    let mut cw_v7 = [0u8; 3];
    ctx.golay_short_encode(&p_ver, &[7u8 << 2], &mut ws, &mut cw_v7).unwrap();
    assert_eq!(cw_v7, [0x1F, 0x25, 0x00]);
    assert_eq!(
        ctx.golay_short_encode(&p_ver, &[6u8 << 2], &mut ws, &mut cw_v7).unwrap_err().status(),
        Some(Status::InvalidArg)
    );
    let llr_v7 = bits_to_llrs_q8(&cw_v7, 18, 4096);
    let ref10 = [4096i16; 10];
    let v_pol_hi = pol.with_fa_bits(20).with_odds_bits(22);
    let v_rx_hi = Rx::with_reference(&v_pol_hi, LlrSlice::I16(&llr_v7), LlrSlice::I16(&ref10));
    let mut v_out = [0xEEu8; 1];
    assert_eq!(
        ctx.short_decode_batch(&p_ver, &v_rx_hi, 1, &mut ws, &mut v_out, &mut brep, None).unwrap_err().status(),
        Some(Status::RejectedUnverified)
    );
    let v_pol_ok = pol.with_fa_bits(20).with_odds_bits(21);
    let v_rx_ok = Rx::with_reference(&v_pol_ok, LlrSlice::I16(&llr_v7), LlrSlice::I16(&ref10));
    ctx.short_decode_batch(&p_ver, &v_rx_ok, 1, &mut ws, &mut v_out, &mut brep, None).unwrap();
    assert!(brep.is_accepted());
    assert_eq!(v_out, [7u8 << 2]);
    assert_eq!(brep.second_metric(), 24576);
    assert_eq!(brep.llr_margin(), 24576);

    // R2 P1-2: 1-bit Bonferroni boundary (F=20 accepts vs F=21 rejects at eff=128 -> J=7,
    // plus non-power-of-two looks=32 -> J=5 accepts vs looks=33 -> J=6 rejects at F=20)
    let p_m17_pol = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml)
        .with_flags(BOBCAT_SHORT_FLAG_POLARITY_INVARIANT);
    let mut cw_m17 = [0u8; 3];
    ctx.golay_short_encode(&p_m17_pol, &[0x02, 0xA0], &mut ws, &mut cw_m17).unwrap();
    let mut win24 = [0i16; 24];
    for b in 0..24usize {
        let bit = (cw_m17[b >> 3] >> (7 - (b & 7))) & 1;
        win24[b] = if bit != 0 { -4096 } else { 4096 };
    }
    let mut sweep64 = vec![0i16; 64 * 24];
    sweep64[9 * 24..10 * 24].copy_from_slice(&win24);
    let ref16_4096 = [4096i16; 16];
    let mut m17_out = [0u8; 2];
    let pol_f20 = pol.with_fa_bits(20).with_odds_bits(4).with_looks(1);
    let rx_f20 = Rx::with_reference(&pol_f20, LlrSlice::I16(&sweep64), LlrSlice::I16(&ref16_4096));
    ctx.short_decode_batch(&p_m17_pol, &rx_f20, 64, &mut ws, &mut m17_out, &mut brep, None).unwrap();
    assert!(brep.is_accepted() && brep.effective_looks() == 128);
    let pol_f21 = pol.with_fa_bits(21).with_odds_bits(4).with_looks(1);
    let rx_f21 = Rx::with_reference(&pol_f21, LlrSlice::I16(&sweep64), LlrSlice::I16(&ref16_4096));
    assert_eq!(
        ctx.short_decode_batch(&p_m17_pol, &rx_f21, 64, &mut ws, &mut m17_out, &mut brep, None).unwrap_err().status(),
        Some(Status::RejectedUnverified)
    );

    let p_m17_plain = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml);
    let mut sweep33 = vec![0i16; 33 * 24];
    sweep33[5 * 24..6 * 24].copy_from_slice(&win24);
    let ref14_4096 = [4096i16; 14];
    let rx_np32 = Rx::with_reference(&pol_f20, LlrSlice::I16(&sweep33[..32 * 24]), LlrSlice::I16(&ref14_4096));
    ctx.short_decode_batch(&p_m17_plain, &rx_np32, 32, &mut ws, &mut m17_out, &mut brep, None).unwrap();
    assert!(brep.is_accepted() && brep.effective_looks() == 32);
    let rx_np33 = Rx::with_reference(&pol_f20, LlrSlice::I16(&sweep33), LlrSlice::I16(&ref14_4096));
    assert_eq!(
        ctx.short_decode_batch(&p_m17_plain, &rx_np33, 33, &mut ws, &mut m17_out, &mut brep, None).unwrap_err().status(),
        Some(Status::RejectedUnverified)
    );
}


#[test]
fn wave4_plan_diag_lazy_ws_gray_chase2_ccsds_and_dmin_tail() {
    let ctx = Context::with_flags(Isa::Auto, BOBCAT_EXPERIMENTAL_ADSB).unwrap();

    // 1. B-19 + B-31: Lazy Workspace rx_scratch & multithreaded shared Plan (`Send + Sync`)
    let osd_auto = OsdParams::preset_auto(OsdProfile::Ebch128, 2)
        .with_flags(BOBCAT_OSD_FLAG_DMIN_TAIL);
    let osd_plan = Arc::new(Plan::new(&ctx, &PlanSpec::osd(&osd_auto)).unwrap());
    let g = osd_plan.geometry();
    assert_eq!(g.codec(), Some(Codec::Osd));
    assert_eq!(g.data_bits(), 64);
    assert_eq!(g.wire_bits(), 128);
    assert!(g.plan_bytes() >= 64);

    let mut handles = Vec::new();
    for tid in 0..4usize {
        let pl = Arc::clone(&osd_plan);
        handles.push(std::thread::spawn(move || {
            let mut ws = pl.new_workspace().unwrap();
            assert!(!ws.has_rs1b_rx_scratch());
            let pol = VerifyPolicy::new().unwrap().with_odds_bits(8);
            let ref32 = [2400i16; 32];
            let msg = [0x10u8 + (tid as u8), 2, 3, 4, 5, 6, 7, 8];
            let mut cw = [0u8; 16];
            pl.encode(&msg, &mut ws, &mut cw).unwrap();
            let mut llrs = bits_to_llrs_q8(&cw, 128, 2600);
            llrs[tid] = -(llrs[tid] / 8);
            llrs[64 + tid] = -(llrs[64 + tid] / 8);
            let rx = Rx::with_reference(&pol, LlrSlice::I16(&llrs), LlrSlice::I16(&ref32));
            let mut dec = [0u8; 8];
            let mut rep = SoftResult::default();
            pl.decode_soft_one(&rx, None, &mut ws, &mut dec, &mut rep).unwrap();
            assert_eq!(dec, msg);
            assert!(rep.is_accepted());
            assert_ne!(rep.flags() & BOBCAT_V_TAIL_BOUND, 0);
            assert_eq!(ws.soft_diag().unwrap_err().status(), Some(Status::BadState));

            // Rejected soft decode stages workspace soft_diag without mutating caller buffer
            let weak_ref = [8i16; 32];
            let zero_llrs = [0i16; 128];
            let bad_rx = Rx::with_reference(&pol, LlrSlice::I16(&zero_llrs), LlrSlice::I16(&weak_ref));
            let mut sentinel = [0xEEu8; 8];
            let mut keep_rep = SoftResult::default();
            assert_eq!(
                pl.decode_soft_one(&bad_rx, None, &mut ws, &mut sentinel, &mut keep_rep)
                    .unwrap_err()
                    .status(),
                Some(Status::RejectedUnverified)
            );
            assert_eq!(sentinel, [0xEEu8; 8]);
            let diag = ws.soft_diag().unwrap();
            assert!(!diag.is_accepted() && diag.trials() >= 1);
            assert!(!ws.has_rs1b_rx_scratch());
        }));
    }
    for h in handles {
        h.join().unwrap();
    }

    // 2. B-34: RS1B batch hard_diag with erased_used & failing_word_index
    let rs_p = Rs1bParams::qr(26, 9);
    let rs_plan3 = Plan::new(&ctx, &PlanSpec::rs1b(&rs_p, 3)).unwrap();
    let mut ws3 = rs_plan3.new_workspace().unwrap();
    assert!(ws3.has_rs1b_rx_scratch());
    let msgs3 = *b"WORD-0001WORD-0002WORD-0003";
    let mut cw3 = [0u8; 3 * 26];
    rs_plan3.encode(&msgs3, &mut ws3, &mut cw3).unwrap();
    let mut rx_er3 = cw3;
    let mut er_m3 = [0u8; 3 * 26];
    for w in 0..3 {
        rx_er3[w * 26] ^= 0xFF;
        rx_er3[w * 26 + 1] ^= 0xFF;
        er_m3[w * 26] = 0xFF;
        er_m3[w * 26 + 1] = 0xFF;
    }
    let mut out_er3 = [0u8; 3 * 26];
    let mut hrep3 = [HardResult::default(); 3];
    rs_plan3
        .decode(&rx_er3, Some(&er_m3), &mut ws3, &mut out_er3, &mut hrep3)
        .unwrap();
    assert_eq!(out_er3, cw3);
    assert!(hrep3.iter().all(|r| r.erased_used() == 2));

    // Corrupt word 1 beyond bounded distance while words 0 & 2 have 1 error
    let mut bad3 = cw3;
    bad3[0] ^= 0x11;
    for j in 0..12 {
        bad3[26 + j] ^= 0xFF;
    }
    bad3[52 + 3] ^= 0x22;
    let mut sent3 = [0xAAu8; 3 * 26];
    assert_eq!(
        rs_plan3
            .decode(&bad3, None, &mut ws3, &mut sent3, &mut hrep3)
            .unwrap_err()
            .status(),
        Some(Status::Uncorrectable)
    );
    assert_eq!(sent3, [0xAAu8; 3 * 26]);
    let mut diag_h = [HardResult::default(); 3];
    assert_eq!(ws3.hard_diag(&mut diag_h).unwrap(), 3);
    assert_eq!(diag_h[0].status(), Some(Status::Ok));
    assert_eq!(diag_h[0].corrected(), 1);
    assert_eq!(diag_h[1].status(), Some(Status::Uncorrectable));
    assert_eq!(diag_h[1].failing_word_index(), Some(1));

    // 3. Unified ViterbiWava CCSDS-RS decode via bobcat_viterbi_wava_decode
    let ccsds_p = ViterbiWavaParams::ccsds_rs(1, Termination::ZeroTail);
    let ccsds_plan = Plan::new(&ctx, &PlanSpec::viterbi_wava(&ccsds_p)).unwrap();
    let mut ccsds_ws = ccsds_plan.new_workspace().unwrap();
    let ccsds_msg: [u8; 223] = core::array::from_fn(|i| ((i * 19 + 5) & 0xFF) as u8);
    let mut ccsds_coded = vec![0u8; ccsds_plan.geometry().wire_bytes()];
    ccsds_plan.encode(&ccsds_msg, &mut ccsds_ws, &mut ccsds_coded).unwrap();
    let ccsds_llrs = bits_to_llrs_q8(&ccsds_coded, ccsds_plan.geometry().wire_bits(), 2200);
    let ccsds_pol = VerifyPolicy::new().unwrap().with_odds_bits(8);
    let ccsds_rx = Rx::new(&ccsds_pol, LlrSlice::I16(&ccsds_llrs));
    let mut ccsds_dec = [0u8; 223];
    let mut ccsds_rep = SoftResult::default();
    ccsds_plan
        .decode_soft_one(&ccsds_rx, None, &mut ccsds_ws, &mut ccsds_dec, &mut ccsds_rep)
        .unwrap();
    assert_eq!(ccsds_dec, ccsds_msg);
    assert!(ccsds_rep.is_accepted());

    // 4. B-21b: RS(160, 64) 52 = t + 4 byte errors recovered by GrayChase2 where hard BDD & GmdChase fail
    let rs_gmd = Rs1bParams::new(160, 64, 0x11D, 120, 1, Rs1bBasis::Poly)
        .with_soft_mode(Rs1bSoftMode::GmdChase);
    let rs_gray = Rs1bParams::new(160, 64, 0x11D, 120, 1, Rs1bBasis::Poly)
        .with_soft_mode(Rs1bSoftMode::GrayChase2);
    let mut ws160 = Workspace::new(rs1b_workspace_bytes(&rs_gray, 1).unwrap()).unwrap();
    let msg64: [u8; 64] = core::array::from_fn(|i| ((0x37 ^ (i * 29)) & 0xFF) as u8);
    let mut cw160 = [0u8; 160];
    ctx.rs1b_encode(&rs_gray, 1, &msg64, &mut ws160, &mut cw160).unwrap();
    let mut rx_hard160 = cw160;
    let mut llrs160 = bits_to_llrs_q8(&cw160, 160 * 8, 16000);
    let mut set_weak_lsb = |sym_idx: usize, mag_val: i16, flip: bool| {
        if flip {
            rx_hard160[sym_idx] ^= 0x01;
        }
        let orig = llrs160[sym_idx * 8 + 7];
        let target = if orig > 0 { mag_val } else { -mag_val };
        llrs160[sym_idx * 8 + 7] = if flip { -target } else { target };
    };
    set_weak_lsb(0, 18, false);
    set_weak_lsb(1, 18, false);
    for s in 2..6 {
        set_weak_lsb(s, 20, true);
    }
    for s in 6..30 {
        set_weak_lsb(s, 150, false);
    }
    for s in 30..78 {
        set_weak_lsb(s, 200, true);
    }
    let mut out160 = [0u8; 160];
    let mut hrep160 = [HardResult::default()];
    assert_eq!(
        ctx.rs1b_decode(&rs_gray, 1, &rx_hard160, None, &mut ws160, &mut out160, &mut hrep160)
            .unwrap_err()
            .status(),
        Some(Status::Uncorrectable)
    );
    let pol160 = VerifyPolicy::new().unwrap().with_odds_bits(8);
    let ref64 = [3200i16; 64];
    let rx160 = [Rx::with_reference(&pol160, LlrSlice::I16(&llrs160), LlrSlice::I16(&ref64))];
    let mut srep160 = [SoftResult::default()];
    assert_eq!(
        ctx.rs1b_decode_soft(&rs_gmd, &rx160, None, &mut ws160, &mut out160, &mut srep160)
            .unwrap_err()
            .status(),
        Some(Status::Uncorrectable)
    );
    ctx.rs1b_decode_soft(&rs_gray, &rx160, None, &mut ws160, &mut out160, &mut srep160)
        .unwrap();
    assert_eq!(out160, cw160);
    assert!(srep160[0].is_accepted() && srep160[0].corrected() == 52);
}


#[test]
fn wave4_r2_dmin_tail_31v32_adsb_plan_diag_invalidation_and_edge_guards() {
    let ctx = Context::with_flags(Isa::Auto, BOBCAT_EXPERIMENTAL_ADSB).unwrap();

    // 1. R1-P0-01 + R1-P1-04: DMIN_TAIL 31-vs-32 nonzero post-scale reference gate & geometry metadata
    let osd_stock = OsdParams::ebch128(2);
    let osd_dmin = OsdParams::ebch128(2).with_flags(BOBCAT_OSD_FLAG_DMIN_TAIL);
    let dmin_plan = Plan::new(&ctx, &PlanSpec::osd(&osd_dmin)).unwrap();
    let dmin_geom = dmin_plan.geometry();
    assert_eq!(dmin_geom.min_looks(), 1);
    assert_ne!(
        dmin_geom.mandatory_checks() & BOBCAT_CHECK_SYNC,
        0,
        "DMIN_TAIL geometry must advertise mandatory BOBCAT_CHECK_SYNC"
    );

    let mut ws = dmin_plan.new_workspace().unwrap();
    let msg = [0x5Au8, 0xC3, 0x19, 0xE7, 0x42, 0x8B, 0xD0, 0x6F];
    let mut cw = [0u8; 16];
    dmin_plan.encode(&msg, &mut ws, &mut cw).unwrap();
    let mut llrs = bits_to_llrs_q8(&cw, 128, 2400);
    for pos in [2usize, 19, 47, 91] {
        llrs[pos] = -(llrs[pos] / 8);
    }

    let pol_from_geom = VerifyPolicy::new()
        .unwrap()
        .with_looks(dmin_geom.min_looks())
        .with_required_checks(dmin_geom.mandatory_checks())
        .with_odds_bits(8);

    // 31 zeros + 1 positive reference observation -> MUST be rejected (both direct and Plan)
    let mut ref_1nz = [0i16; 32];
    ref_1nz[0] = 2600;
    let rx_1nz = Rx::with_reference(&pol_from_geom, LlrSlice::I16(&llrs), LlrSlice::I16(&ref_1nz));
    let mut sentinel = [0xCCu8; 8];
    let mut rep = SoftResult::default();
    assert_eq!(
        ctx.osd_decode(&osd_dmin, &rx_1nz, &mut ws, &mut sentinel, &mut rep)
            .unwrap_err()
            .status(),
        Some(Status::RejectedUnverified)
    );
    assert_eq!(sentinel, [0xCCu8; 8]);
    assert_eq!(
        dmin_plan
            .decode_soft_one(&rx_1nz, None, &mut ws, &mut sentinel, &mut rep)
            .unwrap_err()
            .status(),
        Some(Status::RejectedUnverified)
    );
    assert_eq!(sentinel, [0xCCu8; 8]);

    // 31 positive + 1 zero reference observation -> MUST also be rejected (< 32 nonzero)
    let mut ref_31nz = [2600i16; 32];
    ref_31nz[31] = 0;
    let rx_31nz = Rx::with_reference(&pol_from_geom, LlrSlice::I16(&llrs), LlrSlice::I16(&ref_31nz));
    assert_eq!(
        ctx.osd_decode(&osd_dmin, &rx_31nz, &mut ws, &mut sentinel, &mut rep)
            .unwrap_err()
            .status(),
        Some(Status::RejectedUnverified)
    );
    assert_eq!(
        dmin_plan
            .decode_soft_one(&rx_31nz, None, &mut ws, &mut sentinel, &mut rep)
            .unwrap_err()
            .status(),
        Some(Status::RejectedUnverified)
    );
    assert_eq!(sentinel, [0xCCu8; 8]);

    // 32 positive reference observations -> MUST be accepted with BOBCAT_V_EXPERIMENTAL
    let ref_32nz = [2600i16; 32];
    let rx_32nz = Rx::with_reference(&pol_from_geom, LlrSlice::I16(&llrs), LlrSlice::I16(&ref_32nz));
    let mut out_dmin = [0u8; 8];
    let mut rep_dmin = SoftResult::default();
    dmin_plan
        .decode_soft_one(&rx_32nz, None, &mut ws, &mut out_dmin, &mut rep_dmin)
        .unwrap();
    assert_eq!(out_dmin, msg);
    assert!(rep_dmin.is_accepted());
    assert_ne!(rep_dmin.flags() & BOBCAT_V_EXPERIMENTAL, 0);
    assert_ne!(rep_dmin.flags() & BOBCAT_V_TAIL_BOUND, 0);

    let mut out_stock = [0u8; 8];
    let mut rep_stock = SoftResult::default();
    ctx.osd_decode(&osd_stock, &rx_32nz, &mut ws, &mut out_stock, &mut rep_stock)
        .unwrap();
    assert_eq!(out_stock, msg);
    assert_eq!(rep_stock.flags() & BOBCAT_V_EXPERIMENTAL, 0);
    assert!(rep_dmin.log_post_ratio() >= rep_stock.log_post_ratio());

    // 2. R1-P1-04: Multi-word RS1B Plan geometry advertises min_looks == batch
    let rs_p = Rs1bParams::qr(26, 9).with_soft_mode(Rs1bSoftMode::GmdChase);
    let rs_plan4 = Plan::new(&ctx, &PlanSpec::rs1b(&rs_p, 4)).unwrap();
    assert_eq!(rs_plan4.geometry().min_looks(), 4);
    let rs_pol_from_geom = VerifyPolicy::new()
        .unwrap()
        .with_looks(rs_plan4.geometry().min_looks())
        .with_required_checks(rs_plan4.geometry().mandatory_checks())
        .with_odds_bits(8);
    let mut ws_rs4 = rs_plan4.new_workspace().unwrap();
    let msg4 = [0x33u8; 4 * 9];
    let mut cw4 = [0u8; 4 * 26];
    rs_plan4.encode(&msg4, &mut ws_rs4, &mut cw4).unwrap();
    let llrs4 = bits_to_llrs_q8(&cw4, 4 * 26 * 8, 4608);
    let rxs4: Vec<Rx<'_>> = (0..4)
        .map(|w| Rx::with_reference(&rs_pol_from_geom, LlrSlice::I16(&llrs4[w * 208..(w + 1) * 208]), LlrSlice::I16(&ref_32nz)))
        .collect();
    let mut dec4 = vec![0u8; rs_plan4.geometry().decoded_bytes()];
    let mut srep4 = [SoftResult::default(); 4];
    rs_plan4
        .decode_soft(&rxs4, None, &mut ws_rs4, &mut dec4, &mut srep4)
        .unwrap();
    assert_eq!(&dec4[..], &cw4[..]);

    // 3. R1-P1-01 + R1-P1-14: Compiled ADS-B Plan decoded_bytes() == 14 round-trip & wrong-codec rejection
    let adsb_p = AdsbParams::new(
        BOBCAT_EXPERIMENTAL_ADSB,
        BOBCAT_NO_INDEX,
        0,
        BOBCAT_NO_INDEX,
        0,
    );
    let adsb_plan = Plan::new(&ctx, &PlanSpec::adsb(&adsb_p)).unwrap();
    assert_eq!(adsb_plan.codec(), Some(Codec::Adsb));
    assert_eq!(adsb_plan.geometry().data_bytes(), 11);
    assert_eq!(adsb_plan.geometry().wire_bytes(), 14);
    assert_eq!(adsb_plan.geometry().decoded_bytes(), 14);

    let mut adsb_ws = adsb_plan.new_workspace().unwrap();
    let adsb_pay = [0x8Du8, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC];
    let mut adsb_wire = vec![0u8; adsb_plan.geometry().wire_bytes()];
    adsb_plan
        .encode(&adsb_pay, &mut adsb_ws, &mut adsb_wire)
        .unwrap();
    let adsb_llrs = bits_to_llrs_q8(&adsb_wire, 112, 3200);
    let adsb_sums = [3200i16; 112];
    let adsb_ref = [3200i16; 32];
    let adsb_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(24)
        .with_looks(adsb_plan.geometry().min_looks())
        .with_required_checks(adsb_plan.geometry().mandatory_checks())
        .with_odds_bits(10);
    let adsb_rx = Rx::with_reference(
        &adsb_pol,
        LlrSlice::I16(&adsb_llrs),
        LlrSlice::I16(&adsb_ref),
    );
    let mut adsb_dec = vec![0u8; adsb_plan.geometry().decoded_bytes()];
    let mut adsb_rep = SoftResult::default();
    adsb_plan
        .decode_adsb(&adsb_rx, &adsb_sums, &mut adsb_ws, &mut adsb_dec, &mut adsb_rep)
        .unwrap();
    assert_eq!(adsb_dec, adsb_wire);
    assert!(adsb_rep.is_accepted());

    // Wrong-codec Plan::decode_adsb MUST return Status::InvalidArg before FFI
    let mut wrong_out = [0xAAu8; 26];
    let mut wrong_rep = SoftResult::default();
    assert_eq!(
        rs_plan4
            .decode_adsb(&adsb_rx, &adsb_sums, &mut adsb_ws, &mut wrong_out, &mut wrong_rep)
            .unwrap_err()
            .status(),
        Some(Status::InvalidArg)
    );
    assert_eq!(wrong_out, [0xAAu8; 26]);

    // 4. R1-P1-08: Stale workspace soft_diag invalidated by standalone verify AND early validation failure
    ws.ensure_len(verify_workspace_bytes(4).unwrap()).unwrap();
    assert_eq!(
        dmin_plan
            .decode_soft_one(&rx_31nz, None, &mut ws, &mut sentinel, &mut rep)
            .unwrap_err()
            .status(),
        Some(Status::RejectedUnverified)
    );
    assert!(ws.soft_diag().is_ok());
    let checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
    let cands = [
        Candidate::new(0, 0, 0, checks, 0, 0),
        Candidate::new(1, -1_310_720, -1_310_720, checks, 0, 0),
    ];
    let ev_ok = Evidence::new(BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1_310_720);
    let v_pol = VerifyPolicy::new().unwrap().with_odds_bits(19).with_looks(1);
    let v_res = ctx.verify(&v_pol, &ev_ok, &cands, &mut ws).unwrap();
    assert!(v_res.is_accepted());
    assert_eq!(
        ws.soft_diag().unwrap_err().status(),
        Some(Status::BadState),
        "successful standalone verify must clear prior soft_diag"
    );

    assert_eq!(
        dmin_plan
            .decode_soft_one(&rx_31nz, None, &mut ws, &mut sentinel, &mut rep)
            .unwrap_err()
            .status(),
        Some(Status::RejectedUnverified)
    );
    assert!(ws.soft_diag().is_ok());
    assert_eq!(
        dmin_plan
            .decode_adsb(&rx_32nz, &adsb_sums, &mut ws, &mut sentinel, &mut rep)
            .unwrap_err()
            .status(),
        Some(Status::InvalidArg)
    );
    assert_eq!(
        ws.soft_diag().unwrap_err().status(),
        Some(Status::BadState),
        "early validation failure on Workspace must clear prior soft_diag"
    );

    // 5. R1-P2-16 + R1-P2-17 + R1-P2-19: Empty LLR slice width=0, oversized single-frame reports, checked ccsds_rs
    let gp = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml);
    let g_plan = Plan::new(&ctx, &PlanSpec::golay_short(&gp)).unwrap();
    let mut g_ws = g_plan.new_workspace().unwrap();
    let g_msg = [0x12u8, 0x30u8];
    let mut g_cw = [0u8; 3];
    g_plan.encode(&g_msg, &mut g_ws, &mut g_cw).unwrap();

    // Oversized HardResult slice on single-frame non-RS Plan::decode preserves trailing slots
    let mut g_dec_h = [0u8; 2];
    let tail_h = HardResult::default();
    let mut h_reps = [HardResult::default(); 3];
    g_plan
        .decode(&g_cw, None, &mut g_ws, &mut g_dec_h, &mut h_reps)
        .unwrap();
    assert_eq!(g_dec_h, g_msg);
    assert_eq!(h_reps[0].status(), Some(Status::Ok));
    assert_eq!(h_reps[1], tail_h);
    assert_eq!(h_reps[2], tail_h);

    // Empty LlrSlice::I8(&[]) and LlrSlice::I16(&[]) as optional reference + oversized SoftResult slice
    let o_llrs = bits_to_llrs_q8(&cw, 128, 2800);
    let o_pol = VerifyPolicy::new().unwrap().with_odds_bits(8);
    let o_plan = Plan::new(&ctx, &PlanSpec::osd(&osd_stock)).unwrap();
    let mut o_ws = o_plan.new_workspace().unwrap();
    let empty_i8: [i8; 0] = [];
    let empty_i16: [i16; 0] = [];
    for rx_empty_ref in [
        Rx::with_reference(&o_pol, LlrSlice::I16(&o_llrs), LlrSlice::I8(&empty_i8)),
        Rx::with_reference(&o_pol, LlrSlice::I16(&o_llrs), LlrSlice::I16(&empty_i16)),
    ] {
        let mut o_dec = [0u8; 8];
        let tail_s = SoftResult::default();
        let mut s_reps = [SoftResult::default(); 3];
        o_plan
            .decode_soft(&[rx_empty_ref], None, &mut o_ws, &mut o_dec, &mut s_reps)
            .unwrap();
        assert_eq!(o_dec, msg);
        assert!(s_reps[0].is_accepted());
        assert_eq!(s_reps[1], tail_s);
        assert_eq!(s_reps[2], tail_s);
    }

    // Overflowing interleave in ViterbiWavaParams::ccsds_rs does not panic or wrap to valid 2040*k
    for bad_interleave in [0u32, 6, 0x0100_0000, u32::MAX] {
        let bad_ccsds = ViterbiWavaParams::ccsds_rs(bad_interleave, Termination::ZeroTail);
        assert_eq!(
            viterbi_wava_workspace_bytes(&bad_ccsds).unwrap_err().status(),
            Some(Status::InvalidArg)
        );
    }
}

#[test]
fn osd_encode_magic_collision_and_zero_ws_status() {
    let ctx = Context::new(Isa::Auto).unwrap();

    // 1. eBCH128 direct and compiled-plan encode with soft-diag magic prefix 0x4243534F46544447
    let ebch = OsdParams::ebch128(2);
    let ebch_ws_bytes = osd_workspace_bytes(&ebch).unwrap();
    let mut ws = Workspace::new(ebch_ws_bytes).unwrap();
    let soft_magic_payload = 0x4243_534F_4654_4447u64.to_ne_bytes();
    let mut ebch_cw = [0u8; 16];
    ctx.osd_encode(&ebch, &soft_magic_payload, &mut ws, &mut ebch_cw)
        .unwrap();
    assert_eq!(ws.soft_diag().unwrap_err().status(), Some(Status::BadState));
    assert_eq!(
        ws.hard_diag_count().unwrap_err().status(),
        Some(Status::BadState)
    );

    let ebch_plan = Plan::new(&ctx, &PlanSpec::osd(&ebch)).unwrap();
    ebch_plan
        .encode(&soft_magic_payload, &mut ws, &mut ebch_cw)
        .unwrap();
    assert_eq!(ws.soft_diag().unwrap_err().status(), Some(Status::BadState));

    // 2. QR2H encode with hard-diag magic prefix (0x4243484152444447, 1)
    let qr2h = OsdParams::qr2h(2);
    let qr2h_ws_bytes = osd_workspace_bytes(&qr2h).unwrap();
    ws.ensure_len(qr2h_ws_bytes).unwrap();
    let mut qr2h_payload = [0u8; 16];
    qr2h_payload[..8].copy_from_slice(&0x4243_4841_5244_4447u64.to_ne_bytes());
    qr2h_payload[8..16].copy_from_slice(&1u64.to_ne_bytes());
    let mut qr2h_cw = [0u8; 44];
    ctx.osd_encode(&qr2h, &qr2h_payload, &mut ws, &mut qr2h_cw)
        .unwrap();
    assert_eq!(ws.soft_diag().unwrap_err().status(), Some(Status::BadState));
    assert_eq!(
        ws.hard_diag_count().unwrap_err().status(),
        Some(Status::BadState)
    );
    let mut hbuf = [HardResult::default(); 2];
    assert_eq!(
        ws.hard_diag(&mut hbuf).unwrap_err().status(),
        Some(Status::BadState)
    );

    // 3. Zero-capacity workspace preserves aligned non-null pointer -> BadState on diag, WorkspaceTooSmall on encode
    let mut zero_ws = Workspace::new(0).unwrap();
    assert_eq!(
        zero_ws.soft_diag().unwrap_err().status(),
        Some(Status::BadState)
    );
    assert_eq!(
        zero_ws.hard_diag_count().unwrap_err().status(),
        Some(Status::BadState)
    );
    assert_eq!(
        ctx.osd_encode(&ebch, &soft_magic_payload, &mut zero_ws, &mut ebch_cw)
            .unwrap_err()
            .status(),
        Some(Status::WorkspaceTooSmall)
    );
}


#[test]
fn c_header_enum_and_67_export_parity() {
    use purrfec_bobcat::{
        abi_version, QrEcLevel, QrInputKind, TpcProfile,
    };
    let manifest_dir = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR"));
    let repo_root = manifest_dir.join("../../..");
    let exports_txt = std::fs::read_to_string(repo_root.join("abi/exports.txt")).unwrap();
    let exports: Vec<&str> = exports_txt
        .lines()
        .map(str::trim)
        .filter(|l| !l.is_empty() && !l.starts_with('#'))
        .collect();
    assert_eq!(exports.len(), 67, "BOBCAT_2.0 must export exact 67 C99 symbols");
    assert!(exports.contains(&"bobcat_tpc_decode_soft"));
    assert!(exports.contains(&"bobcat_qr_model2_decode_soft"));

    let hdr = std::fs::read_to_string(repo_root.join("include/bobcat/bobcat.h")).unwrap();
    assert_eq!(abi_version(), 0x0002_0000);
    assert!(hdr.contains("BOBCAT_CODEC_TPC          = 11u"));
    assert!(hdr.contains("BOBCAT_CODEC_QR_MODEL2    = 12u"));
    assert_eq!(Codec::Tpc as u32, 11);
    assert_eq!(Codec::QrModel2 as u32, 12);
    assert_eq!(TpcProfile::Tpc128x128 as u32, 1);
    assert_eq!(TpcProfile::Tpc256x256Crc32c as u32, 4);
    assert_eq!(QrEcLevel::L as u32, 0);
    assert_eq!(QrEcLevel::H as u32, 3);
    assert_eq!(QrInputKind::CodewordLlrs as u32, 0);
    assert_eq!(QrInputKind::GridLlrs as u32, 1);
}

#[test]
fn plan_decode_soft_one_rejects_multiword_batch_b2_02() {
    let ctx = Context::new(Isa::Auto).unwrap();
    let rs_params = Rs1bParams::new(15, 9, 0x11d, 1, 1, Rs1bBasis::Poly).with_soft_mode(Rs1bSoftMode::GmdChase);
    // Multi-word RS1B plan (batch = 2): decode_soft_one MUST reject with Status::InvalidArg
    // instead of reading a second bobcat_rx_t out-of-bounds off the stack!
    let plan2 = Plan::new(&ctx, &PlanSpec::rs1b(&rs_params, 2)).unwrap();
    let mut ws = plan2.new_workspace().unwrap();
    let pol = VerifyPolicy::new().unwrap().with_looks(2);
    let llrs = vec![1600i16; 15 * 8];
    let rx = Rx::new(&pol, LlrSlice::I16(&llrs));
    let mut decoded = vec![0u8; 30];
    let mut rep = SoftResult::default();
    let err = plan2
        .decode_soft_one(&rx, None, &mut ws, &mut decoded, &mut rep)
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::InvalidArg));
    assert_eq!(ws.soft_diag().unwrap_err().status(), Some(Status::BadState));
}

#[test]
fn tpc_128x128_crc32c_hard_soft_and_plan_roundtrip() {
    use purrfec_bobcat::{tpc_workspace_bytes, TpcParams, TpcProfile};

    let ctx = Context::new(Isa::Auto).unwrap();
    let p = TpcParams::default_for(TpcProfile::Tpc128x128Crc32c);
    let mut ws = Workspace::new(tpc_workspace_bytes(&p).unwrap()).unwrap();

    let mut msg = vec![0u8; 1593];
    for (i, b) in msg.iter_mut().enumerate() {
        *b = ((i * 73 + 19) & 0xff) as u8;
    }
    msg[1592] &= 0x80; // 12,737 bits = 1,592 full bytes + 1 MSB bit
    let mut cw = vec![0u8; 2048];
    ctx.tpc_encode(&p, &msg, &mut ws, &mut cw).unwrap();

    // Hard decode with 1 flipped bit
    let mut rx_hard = cw.clone();
    rx_hard[17] ^= 0x40;
    let mut dec = vec![0u8; 1593];
    let mut hrep = HardResult::default();
    ctx.tpc_decode(&p, &rx_hard, &mut ws, &mut dec, &mut hrep).unwrap();
    assert_eq!(dec, msg);
    assert_eq!(hrep.corrected(), 1);

    // Soft Chase-Pyndiah recovery over a 3x3 erased stopping set (uncorrectable by hard ping-pong!)
    let mut llrs = vec![0i16; 16384];
    for bit in 0..16384usize {
        let b = (cw[bit >> 3] >> (7 - (bit & 7))) & 1;
        llrs[bit] = if b != 0 { -2048 } else { 2048 };
    }
    for r in [5usize, 19, 44] {
        for c in [7usize, 33, 91] {
            llrs[r * 128 + c] = 0; // erased!
        }
    }
    let pol = VerifyPolicy::new().unwrap().with_fa_bits(24).with_odds_bits(8).with_looks(1);
    dec.fill(0);
    let mut srep = SoftResult::default();
    ctx.tpc_decode_soft(&p, &Rx::new(&pol, LlrSlice::I16(&llrs)), &mut ws, &mut dec, &mut srep)
        .unwrap();
    assert!(srep.verify().is_accepted());
    assert_eq!(dec, msg);

    // Compiled PlanSpec::tpc parity
    let plan = Plan::new(&ctx, &PlanSpec::tpc(&p)).unwrap();
    assert_eq!(plan.codec(), Some(Codec::Tpc));
    let mut pws = plan.new_workspace().unwrap();
    let mut cw2 = vec![0u8; 2048];
    plan.encode(&msg, &mut pws, &mut cw2).unwrap();
    assert_eq!(cw2, cw);
    dec.fill(0);
    let mut srep2 = SoftResult::default();
    plan.decode_soft_one(&Rx::new(&pol, LlrSlice::I16(&llrs)), None, &mut pws, &mut dec, &mut srep2)
        .unwrap();
    assert_eq!(dec, msg);
}

#[test]
fn qr_model2_v5_q_masked_grid_soft_and_plan_roundtrip() {
    use purrfec_bobcat::{qr_model2_geometry, QrEcLevel, QrModel2Params};

    let ctx = Context::new(Isa::Auto).unwrap();
    let p = QrModel2Params::masked_grid(5, QrEcLevel::Q, 3);
    let geom = qr_model2_geometry(&p).unwrap();
    assert_eq!(geom.dimension(), 37);
    assert_eq!(geom.total_blocks(), 4);
    assert_eq!(geom.data_bytes(), 62);
    assert_eq!(geom.expected_llr_count(), 37 * 37);

    let mut ws = Workspace::new(geom.workspace_bytes()).unwrap();
    let mut msg = vec![0u8; 62];
    for (i, b) in msg.iter_mut().enumerate() {
        *b = ((i * 53 + 11) & 0xff) as u8;
    }
    let mut grid = vec![0u8; 37 * 37];
    ctx.qr_model2_encode(&p, &msg, &mut ws, &mut grid).unwrap();

    let mut llrs = vec![0i16; 37 * 37];
    for i in 0..(37 * 37) {
        llrs[i] = if grid[i] != 0 { -6400 } else { 6400 };
    }
    // 4x4 specular glare erasure patch in the center of the QR symbol
    for r in 14..18usize {
        for c in 14..18usize {
            llrs[r * 37 + c] = 0;
        }
    }

    // looks < total_blocks -> Status::Calibration
    let bad_pol = VerifyPolicy::new().unwrap().with_looks(3);
    let mut dec = vec![0xA5u8; 62];
    let mut rep = SoftResult::default();
    let cal_err = ctx
        .qr_model2_decode_soft(&p, &Rx::new(&bad_pol, LlrSlice::I16(&llrs)), &mut ws, &mut dec, &mut rep)
        .unwrap_err();
    assert_eq!(cal_err.status(), Some(Status::Calibration));
    assert!(dec.iter().all(|&b| b == 0xA5), "atomic VTC must not mutate output on error");

    let pol = VerifyPolicy::new().unwrap().with_fa_bits(24).with_odds_bits(8).with_looks(geom.total_blocks());
    ctx.qr_model2_decode_soft(&p, &Rx::new(&pol, LlrSlice::I16(&llrs)), &mut ws, &mut dec, &mut rep)
        .unwrap();
    assert!(rep.verify().is_accepted());
    assert_eq!(dec, msg);

    // Compiled PlanSpec::qr_model2 parity
    let plan = Plan::new(&ctx, &PlanSpec::qr_model2(&p)).unwrap();
    assert_eq!(plan.codec(), Some(Codec::QrModel2));
    let mut pws = plan.new_workspace().unwrap();
    dec.fill(0);
    let mut rep2 = SoftResult::default();
    plan.decode_soft_one(&Rx::new(&pol, LlrSlice::I16(&llrs)), None, &mut pws, &mut dec, &mut rep2)
        .unwrap();
    assert_eq!(dec, msg);

    // Self-describing QrModel2Params::auto_grid() + default Rs1bParams::qr() soft decode
    let mut auto_ws = Workspace::new(BOBCAT_QR_MAX_WORKSPACE_BYTES).unwrap();
    let mut auto_dec = vec![0xA5u8; BOBCAT_QR_MAX_DATA_BYTES];
    let auto_pol = VerifyPolicy::new().unwrap();
    let mut auto_rep = SoftResult::default();
    ctx.qr_model2_decode_soft(
        &QrModel2Params::auto_grid(),
        &Rx::new(&auto_pol, LlrSlice::I16(&llrs)),
        &mut auto_ws,
        &mut auto_dec,
        &mut auto_rep,
    )
    .unwrap();
    assert!(auto_rep.verify().is_accepted());
    assert_eq!(&auto_dec[..msg.len()], msg.as_slice());

    // Rs1bParams::qr(26, 19) defaults to GmdChase without needing .with_soft_mode(...)
    let rs_def = Rs1bParams::qr(26, 19);
    let rs_pl = Plan::new(&ctx, &PlanSpec::rs1b(&rs_def, 1)).unwrap();
    assert_eq!(rs_pl.geometry().decoded_bytes(), 26);
    let mut rws = rs_pl.new_workspace().unwrap();
    let rmsg = [0x42u8; 19];
    let mut rcw = [0u8; 26];
    rs_pl.encode(&rmsg, &mut rws, &mut rcw).unwrap();
    let rllrs = bits_to_llrs_q8(&rcw, 26 * 8, 3200);
    let rref = [1600i16; 32];
    let mut rdec = [0u8; 26];
    let mut rrep = SoftResult::default();
    rs_pl
        .decode_soft_one(
            &Rx::with_reference(&auto_pol, LlrSlice::I16(&rllrs), LlrSlice::I16(&rref)),
            None,
            &mut rws,
            &mut rdec,
            &mut rrep,
        )
        .unwrap();
    assert_eq!(&rdec[..19], &rmsg);
}
