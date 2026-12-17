//! Runnable showcase of `catid/bobcat` (`BOBCAT_1.0`) Rust bindings:
//!   1. QR RS(26, 9) hard algebraic & soft-decision decode
//!   2. M17 Turyn Golay(24, 12) soft-ML decode
//!   3. HF-control K=9 4-pass tail-biting WAVA decode
//!   4. eBCH(128, 64) OSD-2 soft decode
//!   5. Standalone `bobcat_verify` acceptance + null-noise rejection & VTC non-mutation

use bobcat::{
    abi_version, golay_short_workspace_bytes, osd_workspace_bytes, rs1b_workspace_bytes,
    verify_workspace_bytes, version_string, viterbi_wava_workspace_bytes, Candidate, Context,
    DecodeResult, Evidence, GolayShortParams, Isa, LlrSlice, OsdParams, Rs1bParams, Rs1bSoftMode,
    Rx, ShortAlgorithm, ShortProfile, Status, VerifyPolicy, ViterbiWavaParams, Workspace,
    BOBCAT_CHECK_REENCODE, BOBCAT_CHECK_SYNDROME, BOBCAT_LOG_ZERO, BOBCAT_V_COMPLETE,
};

fn bit_msb(buf: &[u8], idx: usize) -> u8 {
    (buf[idx >> 3] >> (7 - (idx & 7))) & 1
}

fn bits_to_llrs_q8(buf: &[u8], bit_count: usize, mag: i16) -> Vec<i16> {
    (0..bit_count)
        .map(|i| if bit_msb(buf, i) == 0 { mag } else { -mag })
        .collect()
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let ctx = Context::new(Isa::Auto)?;
    println!(
        "Bobcat Rust demo (v{}, ABI {:#010x}, active ISA={})",
        version_string(),
        abi_version(),
        ctx.active_isa().name()
    );

    // Pre-allocate a single reusable 64B-aligned workspace sized for all demos
    let rs_params = Rs1bParams::qr(26, 9).with_soft_mode(Rs1bSoftMode::GmdChase);
    let golay_params = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml);
    let wava_params = ViterbiWavaParams::k9_wava_64();
    let osd_params = OsdParams::ebch128(2);

    let ws_bytes = [
        rs1b_workspace_bytes(&rs_params, 1)?,
        golay_short_workspace_bytes(&golay_params)?,
        viterbi_wava_workspace_bytes(&wava_params)?,
        osd_workspace_bytes(&osd_params)?,
        verify_workspace_bytes(4)?,
    ]
    .into_iter()
    .max()
    .unwrap_or(65536);
    let mut ws = Workspace::new(ws_bytes)?;

    let policy = VerifyPolicy::new()?.with_odds_bits(8);
    let ref_llrs = [2048i16; 64];

    // 1. QR RS(26, 9): hard 8-byte error correction + soft GMD/Chase
    {
        let msg = *b"BOBCAT-QR";
        let mut cw = [0u8; 26];
        ctx.rs1b_encode(&rs_params, 1, &msg, &mut ws, &mut cw)?;

        let mut rx_hard = cw;
        for b in rx_hard.iter_mut().take(8) {
            *b ^= 0x5A;
        }
        let mut out_hard = [0u8; 26];
        let mut rep_hard = [DecodeResult::default()];
        ctx.rs1b_decode(
            &rs_params,
            1,
            &rx_hard,
            None,
            &mut ws,
            &mut out_hard,
            &mut rep_hard,
        )?;
        assert_eq!(&out_hard[..9], &msg);
        println!(
            "  [1/5 QR RS(26,9)]     hard corrected={} bytes, decoded={:?}",
            rep_hard[0].corrected(),
            core::str::from_utf8(&out_hard[..9])?
        );
    }

    // 2. M17 Turyn Golay(24, 12): encode + soft-ML rescue of 4 hard bit flips
    {
        let msg = [0x00u8, 0x10u8]; // 12-bit value 0x001 packed MSB-first
        let mut cw = [0u8; 3];
        ctx.golay_short_encode(&golay_params, &msg, &mut ws, &mut cw)?;
        assert_eq!(cw, [0x00, 0x18, 0xEB]);

        let mut llrs = bits_to_llrs_q8(&cw, 24, 1600);
        // Flip 4 bits (beyond hard d_min=8 radius t=3!) with weaker reliability
        for pos in [1usize, 7, 13, 19] {
            llrs[pos] = if llrs[pos] > 0 { -256 } else { 256 };
        }
        let rx = Rx::with_reference(&policy, LlrSlice::I16(&llrs), LlrSlice::I16(&ref_llrs));
        let mut dec = [0u8; 2];
        let mut rep = DecodeResult::default();
        ctx.golay_short_decode_soft(&golay_params, &rx, &mut ws, &mut dec, &mut rep)?;
        assert_eq!(dec, msg);
        println!(
            "  [2/5 M17 Golay(24,12)] cw={:02x}{:02x}{:02x}, soft-ML rescued={} bits, accepted={}",
            cw[0],
            cw[1],
            cw[2],
            rep.corrected(),
            rep.is_accepted()
        );
    }

    // 3. K=9 4-pass Tail-Biting WAVA (64-bit HF control)
    {
        let msg = [0xB0, 0xBC, 0xA7, 0x10, 0x20, 0x30, 0x40, 0x55];
        let mut coded = [0u8; 16];
        ctx.viterbi_wava_encode(&wava_params, &msg, &mut ws, &mut coded)?;

        let mut llrs = bits_to_llrs_q8(&coded, 128, 3200);
        llrs[7] = -llrs[7];
        llrs[64] = -llrs[64];
        let rx = Rx::with_reference(&policy, LlrSlice::I16(&llrs), LlrSlice::I16(&ref_llrs));
        let mut dec = [0u8; 8];
        let mut rep = DecodeResult::default();
        ctx.viterbi_wava_decode(&wava_params, &rx, &mut ws, &mut dec, &mut rep)?;
        assert_eq!(dec, msg);
        println!(
            "  [3/5 K=9 WAVA(128,64)] soft WAVA rescued={} bits, accepted={}",
            rep.corrected(),
            rep.is_accepted()
        );
    }

    // 4. eBCH(128, 64) OSD-2
    {
        let msg = [0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88];
        let mut cw = [0u8; 16];
        ctx.osd_encode(&osd_params, &msg, &mut ws, &mut cw)?;

        let mut llrs = bits_to_llrs_q8(&cw, 128, 2560);
        for pos in [3usize, 17, 35, 59, 83, 111] {
            llrs[pos] = if llrs[pos] > 0 { -180 } else { 180 };
        }
        let rx = Rx::new(&policy, LlrSlice::I16(&llrs));
        let mut dec = [0u8; 8];
        let mut rep = DecodeResult::default();
        ctx.osd_decode(&osd_params, &rx, &mut ws, &mut dec, &mut rep)?;
        assert_eq!(dec, msg);
        println!(
            "  [4/5 eBCH(128,64) OSD] OSD-2 rescued={} bits, accepted={}",
            rep.corrected(),
            rep.is_accepted()
        );
    }

    // 5. Standalone bobcat_verify acceptance + null rejection & VTC non-mutation
    {
        let checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
        let v_policy = VerifyPolicy::new()?.with_odds_bits(19).with_looks(1);
        let cands = [
            Candidate::new(0, 0, 0, checks, 0, 0),
            Candidate::new(1, -1_310_720, -1_310_720, checks, 0, 0),
        ];

        // Strong evidence -> accepted
        let ev_accept = Evidence::new(BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1_310_720);
        let res_accept = ctx.verify(&v_policy, &ev_accept, &cands, &mut ws)?;
        assert!(res_accept.is_accepted());

        // Null-noise evidence (reference_lo = 0 < NP threshold) -> rejected
        let ev_null = Evidence::new(BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 0);
        let res_null = ctx.verify(&v_policy, &ev_null, &cands, &mut ws)?;
        assert!(!res_null.is_accepted());

        // Soft decoder fed pure zero-LLR noise must reject AND preserve caller sentinel bytes!
        let zero_llrs = [0i16; 128];
        let null_rx = Rx::new(&policy, LlrSlice::I16(&zero_llrs));
        let mut sentinel_out = [0xA5u8; 8];
        let mut sentinel_rep = DecodeResult::default();
        let err = ctx
            .osd_decode(
                &osd_params,
                &null_rx,
                &mut ws,
                &mut sentinel_out,
                &mut sentinel_rep,
            )
            .unwrap_err();
        assert_eq!(err.status(), Some(Status::RejectedUnverified));
        assert_eq!(sentinel_out, [0xA5u8; 8]);
        println!(
            "  [5/5 bobcat_verify]   signal accepted={} (odds={}), null accepted={}, VTC non-mutation=OK",
            res_accept.is_accepted(),
            res_accept.log_post_ratio(),
            res_null.is_accepted()
        );
    }

    Ok(())
}
