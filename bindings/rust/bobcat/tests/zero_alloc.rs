use purrfec_bobcat::*;
include!("support/allocation_counter.rs");

#[test]
fn fec_and_layer2_perform_zero_heap_allocations() {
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
