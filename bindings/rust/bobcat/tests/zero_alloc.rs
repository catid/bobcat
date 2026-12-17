use bobcat::{
    golay_short_workspace_bytes, osd_workspace_bytes, rs1b_workspace_bytes,
    verify_workspace_bytes, viterbi_wava_workspace_bytes, Candidate, Context, DecodeResult,
    Evidence, GolayShortParams, Isa, LlrSlice, OsdParams, Rs1bParams, Rx, ShortAlgorithm,
    ShortProfile, VerifyPolicy, VerifyResult, ViterbiWavaParams, Workspace, BOBCAT_CHECK_REENCODE,
    BOBCAT_CHECK_SYNDROME, BOBCAT_LOG_ZERO, BOBCAT_V_COMPLETE,
};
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

fn reset_counters() {
    ALLOC_COUNT.store(0, Ordering::SeqCst);
    ALLOC_BYTES.store(0, Ordering::SeqCst);
}

#[test]
fn steady_state_hot_paths_perform_zero_heap_allocations() {
    let ctx = Context::new(Isa::Auto).unwrap();
    let rs_p = Rs1bParams::qr(26, 9);
    let golay_p = GolayShortParams::new(ShortProfile::M17, ShortAlgorithm::Ml);
    let wava_p = ViterbiWavaParams::k9_wava_64();
    let osd_p = OsdParams::ebch128(2);

    let ws_bytes = [
        rs1b_workspace_bytes(&rs_p, 1).unwrap(),
        golay_short_workspace_bytes(&golay_p).unwrap(),
        viterbi_wava_workspace_bytes(&wava_p).unwrap(),
        osd_workspace_bytes(&osd_p).unwrap(),
        verify_workspace_bytes(4).unwrap(),
    ]
    .into_iter()
    .max()
    .unwrap();
    let mut ws = Workspace::new(ws_bytes).unwrap();

    let pol = VerifyPolicy::new().unwrap().with_odds_bits(8);
    let ref_llrs = [2048i16; 64];

    // Pre-encode inputs before resetting counters
    let rs_msg = *b"ZEROALLOC";
    let mut rs_cw = [0u8; 26];
    ctx.rs1b_encode(&rs_p, 1, &rs_msg, &mut ws, &mut rs_cw)
        .unwrap();
    let mut rs_out = [0u8; 26];
    let mut rs_rep = [DecodeResult::default()];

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
    let mut g_rep = DecodeResult::default();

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
    let mut w_rep = DecodeResult::default();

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
    let mut o_rep = DecodeResult::default();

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

    // Measure strictly 0 Rust heap allocations across all hot operations!
    reset_counters();
    for _ in 0..8 {
        ws.ensure_len(ws_bytes).unwrap();
        ctx.quantize_i16(&pol, &samples_q12, &mut q8_out).unwrap();
        ctx.verify_into(&v_pol, &ev, &cands, &mut ws, &mut v_out)
            .unwrap();
        assert!(v_out.is_accepted());

        ctx.rs1b_encode(&rs_p, 1, &rs_msg, &mut ws, &mut rs_cw)
            .unwrap();
        ctx.rs1b_decode(&rs_p, 1, &rs_cw, None, &mut ws, &mut rs_out, &mut rs_rep)
            .unwrap();

        ctx.golay_short_encode(&golay_p, &g_msg, &mut ws, &mut g_cw)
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
    }
    assert_eq!(ALLOC_COUNT.load(Ordering::SeqCst), 0);
    assert_eq!(ALLOC_BYTES.load(Ordering::SeqCst), 0);
}
