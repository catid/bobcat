use purrfec_bobcat::*;
use std::alloc::{GlobalAlloc, Layout, System};
use std::sync::atomic::{AtomicUsize, Ordering};

struct CountingAlloc;

static ALLOC_COUNT: AtomicUsize = AtomicUsize::new(0);
static ALLOC_BYTES: AtomicUsize = AtomicUsize::new(0);

unsafe impl GlobalAlloc for CountingAlloc {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        ALLOC_COUNT.fetch_add(1, Ordering::Relaxed);
        ALLOC_BYTES.fetch_add(layout.size(), Ordering::Relaxed);
        unsafe { System.alloc(layout) }
    }

    unsafe fn alloc_zeroed(&self, layout: Layout) -> *mut u8 {
        ALLOC_COUNT.fetch_add(1, Ordering::Relaxed);
        ALLOC_BYTES.fetch_add(layout.size(), Ordering::Relaxed);
        unsafe { System.alloc_zeroed(layout) }
    }

    unsafe fn dealloc(&self, ptr: *mut u8, layout: Layout) {
        unsafe { System.dealloc(ptr, layout) }
    }
}

#[global_allocator]
static GLOBAL: CountingAlloc = CountingAlloc;

static ZERO_ALLOC_LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());

fn reset_counters() {
    ALLOC_COUNT.store(0, Ordering::SeqCst);
    ALLOC_BYTES.store(0, Ordering::SeqCst);
}

#[cfg(feature = "soft-decision")]
#[test]
fn steady_state_hot_paths_perform_zero_heap_allocations() {
    use purrfec_bobcat::soft_decision::*;
    let _guard = ZERO_ALLOC_LOCK.lock().unwrap();
    let ctx = Context::new(Isa::Auto).unwrap();
    let rs_p = Rs1bParams::qr(26, 9);
    let rs_soft_p = Rs1bParams::qr(26, 9).with_soft_mode(Rs1bSoftMode::GmdChase);
    let golay_p = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml);
    let qr_fmt2_p =
        GolayShortParams::new(ShortProfile::QrFormat, ShortAlgorithm::Ml).with_copies(2);
    let wava_p = ViterbiWavaParams::k9_wava_64();
    let osd_p = OsdParams::ebch128(2);

    let ctx_exp = Context::with_flags(Isa::Auto, BOBCAT_EXPERIMENTAL_ADSB).unwrap();
    let ldpc_p = LdpcHfParams::new(LdpcGraph::Datac0, 25, 2, 0);
    let vara_p = VaraHfParams::new(128, VaraRate::R7_8, VaraControl::Wava, 0x1234, 0x5678);
    let adsb_p = AdsbParams::new(
        BOBCAT_EXPERIMENTAL_ADSB,
        BOBCAT_NO_INDEX,
        0,
        BOBCAT_NO_INDEX,
        0,
    );
    let ble_p = BleParams::new(2, 88, 0x8E89_BED6, 0x555555, 38, 8);
    let rfid_p = RfidParams::query();

    let rs_plan = Plan::new(&ctx, &PlanSpec::rs1b(&rs_soft_p, 2)).unwrap();
    let osd_plan = Plan::new(&ctx, &PlanSpec::osd(&osd_p)).unwrap();

    let ws_bytes = [
        rs1b_workspace_bytes(&rs_p, 1).unwrap(),
        rs1b_workspace_bytes(&rs_soft_p, 128).unwrap(),
        golay_short_workspace_bytes(&golay_p).unwrap(),
        golay_short_workspace_bytes(&qr_fmt2_p).unwrap(),
        viterbi_wava_workspace_bytes(&wava_p).unwrap(),
        osd_workspace_bytes(&osd_p).unwrap(),
        ldpc_hf_workspace_bytes(&ldpc_p).unwrap(),
        vara_hf_workspace_bytes(&vara_p).unwrap(),
        adsb_workspace_bytes(&adsb_p).unwrap(),
        ble_workspace_bytes(&ble_p).unwrap(),
        rfid_workspace_bytes(&rfid_p).unwrap(),
        verify_workspace_bytes(4).unwrap(),
    ]
    .into_iter()
    .max()
    .unwrap();
    let mut ws = Workspace::new(ws_bytes).unwrap();
    assert!(
        !ws.has_rs1b_rx_scratch(),
        "Workspace::new must keep rx_scratch lazy until needed"
    );

    let channel = ChannelModel::default();
    let pol = VerifyPolicy::new().unwrap().with_odds_bits(8);
    let ref_llrs = [2048i16; 64];

    // Pre-encode inputs before resetting counters (also ensure single-word RS1B soft does NOT allocate rx_scratch!)
    let rs_msg = *b"ZEROALLOC";
    let mut rs_cw = [0u8; 26];
    ctx.rs1b_encode(&rs_p, 1, &rs_msg, &mut ws, &mut rs_cw)
        .unwrap();
    let mut rs_out = [0u8; 26];
    let mut rs_hrep = [HardResult::default()];

    let rs_batch_msg = [0x42u8; 128 * 9];
    let mut rs_batch_cw = vec![0u8; 128 * 26];
    ctx.rs1b_encode(&rs_soft_p, 128, &rs_batch_msg, &mut ws, &mut rs_batch_cw)
        .unwrap();
    let mut rs_batch_llrs = vec![0i16; 128 * 26 * 8];
    for (i, slot) in rs_batch_llrs.iter_mut().enumerate() {
        let b = (rs_batch_cw[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 4608 } else { -4608 };
    }
    let rs_pol1 = VerifyPolicy::new().unwrap().with_odds_bits(8).with_looks(1);
    let rs_pol2 = VerifyPolicy::new().unwrap().with_odds_bits(8).with_looks(2);
    let rs_pol64 = VerifyPolicy::new()
        .unwrap()
        .with_odds_bits(8)
        .with_looks(64);
    let rs_pol128 = VerifyPolicy::new()
        .unwrap()
        .with_odds_bits(8)
        .with_looks(128);
    let rs_rxs1: Vec<Rx<'_>> = (0..1)
        .map(|w| Rx::new(&rs_pol1, LlrSlice::I16(&rs_batch_llrs[w * 208..(w + 1) * 208])))
        .collect();
    let rs_rxs2: Vec<Rx<'_>> = (0..2)
        .map(|w| Rx::new(&rs_pol2, LlrSlice::I16(&rs_batch_llrs[w * 208..(w + 1) * 208])))
        .collect();
    let rs_rxs64: Vec<Rx<'_>> = (0..64)
        .map(|w| Rx::new(&rs_pol64, LlrSlice::I16(&rs_batch_llrs[w * 208..(w + 1) * 208])))
        .collect();
    let rs_rxs128: Vec<Rx<'_>> = (0..128)
        .map(|w| Rx::new(&rs_pol128, LlrSlice::I16(&rs_batch_llrs[w * 208..(w + 1) * 208])))
        .collect();
    let mut rs_batch_out = vec![0u8; 128 * 26];
    let mut rs_batch_rep = vec![SoftResult::default(); 128];
    let mut rs_plan_hrep = [HardResult::default(); 2];

    // Verify 1-word RS1B soft decode and single-frame Plan::decode_soft perform ZERO allocations
    // even on a fresh unreserved Workspace (leaving rx_scratch unallocated), then reserve for multi-word batch.
    let mut fresh_osd_out = [0u8; 8];
    let mut fresh_osd_cw = [0u8; 16];
    ctx.osd_encode(&osd_p, &[0x11; 8], &mut ws, &mut fresh_osd_cw).unwrap();
    let mut fresh_osd_llrs = [0i16; 128];
    for (i, slot) in fresh_osd_llrs.iter_mut().enumerate() {
        let b = (fresh_osd_cw[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 2560 } else { -2560 };
    }
    let fresh_osd_rx = [Rx::new(&pol, LlrSlice::I16(&fresh_osd_llrs))];
    let mut fresh_osd_reps = [SoftResult::default(); 2];
    reset_counters();
    ctx.rs1b_decode_soft(
        &rs_soft_p,
        &rs_rxs1,
        None,
        &mut ws,
        &mut rs_batch_out[..26],
        &mut rs_batch_rep[..1],
    )
    .unwrap();
    osd_plan
        .decode_soft(
            &fresh_osd_rx,
            None,
            &mut ws,
            &mut fresh_osd_out,
            &mut fresh_osd_reps,
        )
        .unwrap();
    assert_eq!(ALLOC_COUNT.load(Ordering::SeqCst), 0);
    assert_eq!(ALLOC_BYTES.load(Ordering::SeqCst), 0);
    assert!(!ws.has_rs1b_rx_scratch());
    ws.reserve_rs1b_rx().unwrap();
    assert!(ws.has_rs1b_rx_scratch());

    let g_msg = [0x00u8, 0x10u8];
    let mut g_cw = [0u8; 3];
    ctx.golay_short_encode(&golay_p, &g_msg, &mut ws, &mut g_cw)
        .unwrap();
    let mut g_llrs = [0i16; 24];
    for (i, slot) in g_llrs.iter_mut().enumerate() {
        let b = (g_cw[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 1600 } else { -1600 };
    }
    let g_rx = Rx::with_reference(&pol, LlrSlice::I16(&g_llrs), LlrSlice::I16(&ref_llrs));
    let mut g_out = [0u8; 2];
    let mut g_hrep = HardResult::default();
    let mut g_rep = SoftResult::default();

    let w_msg = [0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0];
    let mut w_coded = [0u8; 16];
    ctx.viterbi_wava_encode(&wava_p, &w_msg, &mut ws, &mut w_coded)
        .unwrap();
    let mut w_llrs = [0i16; 128];
    for (i, slot) in w_llrs.iter_mut().enumerate() {
        let b = (w_coded[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 3200 } else { -3200 };
    }
    let w_rx = Rx::with_reference(&pol, LlrSlice::I16(&w_llrs), LlrSlice::I16(&ref_llrs));
    let mut w_out = [0u8; 8];
    let mut w_rep = SoftResult::default();

    let o_msg = [0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6, 0x07, 0x18];
    let mut o_cw = [0u8; 16];
    ctx.osd_encode(&osd_p, &o_msg, &mut ws, &mut o_cw).unwrap();
    let mut o_llrs = [0i16; 128];
    for (i, slot) in o_llrs.iter_mut().enumerate() {
        let b = (o_cw[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 2560 } else { -2560 };
    }
    let o_rx = Rx::new(&pol, LlrSlice::I16(&o_llrs));
    let mut o_out = [0u8; 8];
    let mut o_rep = SoftResult::default();

    let checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
    let v_pol = VerifyPolicy::new().unwrap().with_odds_bits(19).with_looks(1);
    let cands = [
        Candidate::new(0, 0, 0, checks, 0, 0),
        Candidate::new(1, -1_310_720, -1_310_720, checks, 0, 0),
    ];
    let ev = Evidence::new(BOBCAT_V_COMPLETE, BOBCAT_LOG_ZERO, 1_310_720);
    let mut v_out = VerifyResult::default();

    let samples_q12 = [4096i16, -4096, 1024, -1024];
    let mut q8_out = [0i16; 4];

    let ldpc_msg = [0x11u8; 14];
    let mut ldpc_cw = [0u8; 32];
    ctx.ldpc_hf_encode(&ldpc_p, &ldpc_msg, &mut ws, &mut ldpc_cw)
        .unwrap();
    let mut ldpc_llrs = [0i16; 256];
    for (i, slot) in ldpc_llrs.iter_mut().enumerate() {
        let b = (ldpc_cw[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 1600 } else { -1600 };
    }
    let ldpc_pol = VerifyPolicy::new().unwrap().with_odds_bits(6).with_looks(2);
    let ldpc_rx = Rx::with_reference(
        &ldpc_pol,
        LlrSlice::I16(&ldpc_llrs),
        LlrSlice::I16(&ref_llrs),
    );
    let mut ldpc_out = [0u8; 14];
    let mut ldpc_rep = SoftResult::default();

    let qrn_p = QrnParams::new(16, 32, 9, 65_536, 16_777_216);
    let qrn_res = [120i16; 144];
    let qrn_mat = [2400i16; 512];
    let mut qrn_var = [0u32; 16];
    let mut qrn_llrs = [0i16; 512];

    let rnd0 = Round::new(VaraFrameKind::Data, 0, 0, 0x1234, 0x5678, 128, VaraRate::R7_8);
    let rnd1 = Round::new(VaraFrameKind::Data, 1, 0, 0x1234, 0x5678, 128, VaraRate::R7_8);
    let mut ctrl_cw = [0u8; 16];
    ctx.vara_hf_control_encode(&vara_p, &rnd0, &mut ws, &mut ctrl_cw)
        .unwrap();
    let mut ctrl_llrs = [0i16; 128];
    for (i, slot) in ctrl_llrs.iter_mut().enumerate() {
        let b = (ctrl_cw[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 2200 } else { -2200 };
    }
    let vara_ref = [2048i16; 128];
    let ctrl_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(24)
        .with_odds_bits(20)
        .with_looks(1);
    let ctrl_rx = Rx::with_reference(
        &ctrl_pol,
        LlrSlice::I16(&ctrl_llrs),
        LlrSlice::I16(&vara_ref),
    );
    let mut dec_rnd = Round::default();
    let mut ctrl_rep = SoftResult::default();

    let vara_pay = [0u8; 6];
    let mut rv0_tx = [0u8; 19];
    let mut rv1_tx = [0u8; 7];
    ctx.vara_hf_encode(&vara_p, &rnd0, &vara_pay, &mut ws, &mut rv0_tx)
        .unwrap();
    ctx.vara_hf_encode(&vara_p, &rnd1, &vara_pay, &mut ws, &mut rv1_tx)
        .unwrap();
    let vara_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(24)
        .with_odds_bits(20)
        .with_looks(40);
    let mut vara_st = VaraState::new(&ctx, &vara_p, &vara_pol).unwrap();
    let mut rv0_llrs = [0i16; 147];
    for (i, slot) in rv0_llrs.iter_mut().enumerate() {
        let b = (rv0_tx[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 2048 } else { -2048 };
    }
    let mut rv1_llrs = [0i16; 56];
    for (i, slot) in rv1_llrs.iter_mut().enumerate() {
        let b = (rv1_tx[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 2048 } else { -2048 };
    }
    ctx.vara_hf_combine(
        &mut vara_st,
        &rnd0,
        &Rx::with_reference(
            &vara_pol,
            LlrSlice::I16(&rv0_llrs),
            LlrSlice::I16(&vara_ref),
        ),
        &mut ws,
    )
    .unwrap();
    ctx.vara_hf_combine(
        &mut vara_st,
        &rnd1,
        &Rx::unpolicied_with_reference(LlrSlice::I16(&rv1_llrs), LlrSlice::I16(&vara_ref)),
        &mut ws,
    )
    .unwrap();
    let mut vara_out = [0u8; 6];
    let mut vara_rep = SoftResult::default();
    let mut vara_ack = [0u8; 16];

    let mut df17 = [
        0x8Du8, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0, 0, 0,
    ];
    let mut reg = 0u32;
    for i in 0..88usize {
        let b = ((df17[i >> 3] >> (7 - (i & 7))) & 1) as u32;
        let fb = ((reg >> 23) & 1) ^ b;
        reg = ((reg << 1) & 0xFF_FFFF) ^ if fb != 0 { 0xFF_F409 } else { 0 };
    }
    df17[11] = ((reg >> 16) & 0xFF) as u8;
    df17[12] = ((reg >> 8) & 0xFF) as u8;
    df17[13] = (reg & 0xFF) as u8;
    let mut adsb_llrs = [0i16; 112];
    for (i, slot) in adsb_llrs.iter_mut().enumerate() {
        let b = (df17[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 3200 } else { -3200 };
    }
    let adsb_sums = [4096i16; 112];
    let adsb_ref = [3200i16; 16];
    let adsb_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(24)
        .with_odds_bits(10)
        .with_looks(1);
    let adsb_rx = Rx::with_reference(
        &adsb_pol,
        LlrSlice::I16(&adsb_llrs),
        LlrSlice::I16(&adsb_ref),
    );
    let mut adsb_out = [0u8; 14];
    let mut adsb_rep = SoftResult::default();

    let ble_pdu = [
        0x42u8, 0x09, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 0x01, 0x02, 0x03,
    ];
    let mut ble_chips = [0u8; 66];
    ctx.ble_encode(&ble_p, &ble_pdu, &mut ws, &mut ble_chips)
        .unwrap();
    let mut ble_llrs = [0i16; 526];
    for (i, slot) in ble_llrs.iter_mut().enumerate() {
        let b = (ble_chips[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 1800 } else { -1800 };
    }
    let ble_ref = [2400i16; 32];
    let ble_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(20)
        .with_odds_bits(12)
        .with_looks(1);
    let ble_rx = Rx::with_reference(&ble_pol, LlrSlice::I16(&ble_llrs), LlrSlice::I16(&ble_ref));
    let mut ble_out = [0u8; 11];
    let mut ble_rep = SoftResult::default();

    let q22 = [0x80u8, 0x00, 0x40];
    let mut rfid_llrs = [0i16; 22];
    for (i, slot) in rfid_llrs.iter_mut().enumerate() {
        let b = (q22[i >> 3] >> (7 - (i & 7))) & 1;
        *slot = if b == 0 { 3200 } else { -3200 };
    }
    let rfid_ref = [3200i16; 16];
    let rfid_pol = VerifyPolicy::new()
        .unwrap()
        .with_fa_bits(20)
        .with_odds_bits(10)
        .with_looks(1);
    let rfid_rx = Rx::with_reference(
        &rfid_pol,
        LlrSlice::I16(&rfid_llrs),
        LlrSlice::I16(&rfid_ref),
    );
    let mut rfid_out = [0u8; 3];
    let mut rfid_rep = SoftResult::default();
    let mut rfid_enc_out = [0u8; 3];
    let mut adsb_enc_out = [0u8; 14];
    let mut qr_enc_out = [0u8; 4];
    let mut acc_i16 = [0i16; 32];
    let frm_i8 = [30i8; 32];
    let msk_u8 = [0u8; 32];
    let mut fin_i8 = [0i8; 32];
    let mut g_batch_llrs = [0i16; 4 * 24];
    g_batch_llrs[3 * 24..].copy_from_slice(&g_llrs);
    let g_batch_rx =
        Rx::with_reference(&pol, LlrSlice::I16(&g_batch_llrs), LlrSlice::I16(&ref_llrs));
    let mut g_batch_rep = ShortBatchResult::default();

    // Measure strictly 0 Rust heap allocations across all hot operations (incl. Plan)!
    reset_counters();
    for _ in 0..8 {
        ws.ensure_len(ws_bytes).unwrap();
        ctx.quantize_i16(&channel, &samples_q12, &mut q8_out)
            .unwrap();
        ctx.verify_into(&v_pol, &ev, &cands, &mut ws, &mut v_out)
            .unwrap();
        assert!(v_out.is_accepted());

        ctx.rs1b_encode(&rs_p, 1, &rs_msg, &mut ws, &mut rs_cw)
            .unwrap();
        ctx.rs1b_decode(&rs_p, 1, &rs_cw, None, &mut ws, &mut rs_out, &mut rs_hrep)
            .unwrap();
        ctx.rs1b_decode_soft(
            &rs_soft_p,
            &rs_rxs1,
            None,
            &mut ws,
            &mut rs_batch_out[..26],
            &mut rs_batch_rep[..1],
        )
        .unwrap();
        ctx.rs1b_decode_soft(
            &rs_soft_p,
            &rs_rxs2,
            None,
            &mut ws,
            &mut rs_batch_out[..2 * 26],
            &mut rs_batch_rep[..2],
        )
        .unwrap();
        ctx.rs1b_decode_soft(
            &rs_soft_p,
            &rs_rxs64,
            None,
            &mut ws,
            &mut rs_batch_out[..64 * 26],
            &mut rs_batch_rep[..64],
        )
        .unwrap();
        ctx.rs1b_decode_soft(
            &rs_soft_p,
            &rs_rxs128,
            None,
            &mut ws,
            &mut rs_batch_out[..128 * 26],
            &mut rs_batch_rep[..128],
        )
        .unwrap();

        rs_plan
            .encode(&rs_batch_msg[..18], &mut ws, &mut rs_batch_out[..52])
            .unwrap();
        rs_plan
            .decode(
                &rs_batch_cw[..52],
                None,
                &mut ws,
                &mut rs_batch_out[..52],
                &mut rs_plan_hrep,
            )
            .unwrap();
        rs_plan
            .decode_soft(
                &rs_rxs2,
                None,
                &mut ws,
                &mut rs_batch_out[..52],
                &mut rs_batch_rep[..2],
            )
            .unwrap();
        osd_plan.encode(&o_msg, &mut ws, &mut o_cw).unwrap();
        osd_plan
            .decode_soft_one(&o_rx, None, &mut ws, &mut o_out, &mut o_rep)
            .unwrap();

        ctx.golay_short_encode(&golay_p, &g_msg, &mut ws, &mut g_cw)
            .unwrap();
        ctx.golay_short_decode(&golay_p, &g_cw, &mut ws, &mut g_out, &mut g_hrep)
            .unwrap();
        ctx.golay_short_decode_soft(&golay_p, &g_rx, &mut ws, &mut g_out, &mut g_rep)
            .unwrap();

        ctx.viterbi_wava_encode(&wava_p, &w_msg, &mut ws, &mut w_coded)
            .unwrap();
        ctx.viterbi_wava_decode(&wava_p, &w_rx, &mut ws, &mut w_out, &mut w_rep)
            .unwrap();

        ctx.osd_encode(&osd_p, &o_msg, &mut ws, &mut o_cw).unwrap();
        ctx.osd_decode(&osd_p, &o_rx, &mut ws, &mut o_out, &mut o_rep)
            .unwrap();

        ctx.ldpc_hf_encode(&ldpc_p, &ldpc_msg, &mut ws, &mut ldpc_cw)
            .unwrap();
        ctx.ldpc_hf_decode(&ldpc_p, &ldpc_rx, &mut ws, &mut ldpc_out, &mut ldpc_rep)
            .unwrap();

        ctx.vara_hf_qrn(&qrn_p, &qrn_res, &qrn_mat, &mut qrn_var, &mut qrn_llrs)
            .unwrap();
        ctx.vara_hf_control_encode(&vara_p, &rnd0, &mut ws, &mut ctrl_cw)
            .unwrap();
        ctx.vara_hf_control_decode(&vara_p, &ctrl_rx, &mut ws, &mut dec_rnd, &mut ctrl_rep)
            .unwrap();
        ctx.vara_hf_encode(&vara_p, &rnd0, &vara_pay, &mut ws, &mut rv0_tx)
            .unwrap();
        ctx.vara_hf_decode(&vara_st, &mut ws, &mut vara_out, &mut vara_rep)
            .unwrap();
        ctx.vara_hf_ack(&vara_st, &vara_pay, &mut ws, &mut vara_ack)
            .unwrap();

        ctx_exp
            .adsb_decode(
                &adsb_p,
                &adsb_rx,
                &adsb_sums,
                &mut ws,
                &mut adsb_out,
                &mut adsb_rep,
            )
            .unwrap();
        ctx.ble_encode(&ble_p, &ble_pdu, &mut ws, &mut ble_chips)
            .unwrap();
        ctx.ble_decode(&ble_p, &ble_rx, &mut ws, &mut ble_out, &mut ble_rep)
            .unwrap();
        ctx.rfid_decode(&rfid_p, &rfid_rx, &mut ws, &mut rfid_out, &mut rfid_rep)
            .unwrap();
        ctx.llr_accumulate(&mut acc_i16, &frm_i8, Some(&msk_u8), 2)
            .unwrap();
        ctx.llr_finalize_i8(&acc_i16, &mut fin_i8).unwrap();
        ctx.golay_short_encode(&qr_fmt2_p, &[7u8 << 3], &mut ws, &mut qr_enc_out)
            .unwrap();
        ctx.short_decode_batch(
            &golay_p,
            &g_batch_rx,
            4,
            &mut ws,
            &mut g_out,
            &mut g_batch_rep,
            None,
        )
        .unwrap();
        ctx_exp
            .adsb_encode(
                &adsb_p,
                &[
                    0x8D, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC,
                ],
                &mut ws,
                &mut adsb_enc_out,
            )
            .unwrap();
        ctx.rfid_encode(&rfid_p, &[0x80, 0x00, 0x00], &mut ws, &mut rfid_enc_out)
            .unwrap();
    }
    assert_eq!(ALLOC_COUNT.load(Ordering::SeqCst), 0);
    assert_eq!(ALLOC_BYTES.load(Ordering::SeqCst), 0);
}

#[test]
fn fec_and_layer2_perform_zero_heap_allocations() {
    let _guard = ZERO_ALLOC_LOCK.lock().unwrap();
    let mut scratch = FecScratch::l2_512k().unwrap();
    let mac_key = [0x11u8; 16];
    let wht_key = [0x77u8; 16];
    let payload = [0xA5u8; 27];
    let mut framed = [0u8; 32];
    let mut cw = [0u8; 64];
    let mut llr = [0i8; 512];
    let mut msg_out = [0u8; 32];
    let mut pay_out = [0u8; 27];
    let mut raw_q3 = [64i16; 512];
    raw_q3[3] = 240;
    let mut glare_out = [0i8; 512];
    let mut bp_out = [0i8; 512];
    let mut comb_out = [0i8; 512];

    sip40_seal(512, 256, 42, &mac_key, &wht_key, &payload, &mut framed).unwrap();
    encode(512, 256, &framed, &mut cw).unwrap();
    for i in 0..512usize {
        let bit = (cw[i >> 3] >> (i & 7)) & 1;
        llr[i] = if bit != 0 { -22 } else { 22 };
    }
    let expected = framed;

    reset_counters();
    for _ in 0..16 {
        sip40_seal(512, 256, 42, &mac_key, &wht_key, &payload, &mut framed).unwrap();
        encode(512, 256, &framed, &mut cw).unwrap();
        let sip = Sip40Params::new(512, 42, &mac_key, &wht_key);
        let opts = DecodeOpts::new().with_sip40(sip);
        let diag = decode_soft(512, 256, &llr, &opts, &mut scratch, &mut msg_out).unwrap();
        assert!(diag.is_verified());
        let diag_cb = decode_soft_with(
            512,
            256,
            &llr,
            &DecodeOpts::new().low_ram_32k(),
            |cand, k_bits| k_bits == 256 && cand == expected,
            &mut scratch,
            &mut msg_out,
        )
        .unwrap();
        assert!(diag_cb.is_verified());
        let diag_h = decode_hard(512, 256, &cw, &opts, &mut scratch, &mut msg_out).unwrap();
        assert!(diag_h.is_verified());
        sip40_open(512, 256, 42, &mac_key, &wht_key, &msg_out, &mut pay_out).unwrap();
        assert!(sip40_verify(512, 256, 42, &mac_key, &wht_key, &msg_out));
        let _ = boxplus_q4_i8(24, -18);
        boxplus_q4_array(&llr, &llr, &mut bp_out).unwrap();
        combine_xor_q4(512, &llr, &llr, &cw, &mut comb_out).unwrap();
        glare_filter_q4(&raw_q3, None, &mut glare_out).unwrap();
    }
    assert_eq!(ALLOC_COUNT.load(Ordering::SeqCst), 0);
    assert_eq!(ALLOC_BYTES.load(Ordering::SeqCst), 0);
}
