use purrfec_bobcat::{
    abi_version, boxplus_q4_array, boxplus_q4_i8, combine_xor_q4, decode_hard, decode_hard_with,
    decode_soft, decode_soft_with, detected_isa, encode, glare_filter_q4, isa_name, packed_bytes,
    params_valid, scratch_bytes, sip40_open, sip40_seal, sip40_verify, status_string,
    version_string, workspace_alignment, DecodeOpts, Effort, FecScratch, Isa, Sip40Params, Status,
    BOBCAT_ABI_VERSION, BOBCAT_MAX_N_BITS, BOBCAT_SIP40_TAG_BITS, BOBCAT_WORKSPACE_ALIGN,
};

fn assert_send<T: Send>() {}

fn lsb_cw_to_llr(cw: &[u8], n_bits: u32, mag: i8) -> Vec<i8> {
    (0..(n_bits as usize))
        .map(|i| {
            let bit = (cw[i >> 3] >> (i & 7)) & 1;
            if bit != 0 { -mag } else { mag }
        })
        .collect()
}

#[test]
fn metadata_bounds_and_scratch_sizing() {
    assert_send::<FecScratch>();
    assert_eq!(version_string(), env!("CARGO_PKG_VERSION"));
    assert_eq!(env!("CARGO_PKG_RUST_VERSION"), "1.77");
    assert_eq!(abi_version(), 0x0002_0000);
    assert_eq!(abi_version(), BOBCAT_ABI_VERSION);
    assert_eq!(workspace_alignment(), 64);
    assert_eq!(workspace_alignment(), BOBCAT_WORKSPACE_ALIGN);
    assert!(!isa_name(detected_isa()).is_empty());
    assert_eq!(status_string(0), "BOBCAT_OK");

    assert!(!params_valid(0, 0));
    assert!(!params_valid(128, 0));
    assert!(!params_valid(128, 129));
    assert!(!params_valid(BOBCAT_MAX_N_BITS + 1, 64));
    assert!(params_valid(1, 1));
    assert!(params_valid(512, 256));
    assert!(params_valid(BOBCAT_MAX_N_BITS, 32768));

    assert_eq!(packed_bytes(0), 0);
    assert_eq!(packed_bytes(1), 1);
    assert_eq!(packed_bytes(8), 1);
    assert_eq!(packed_bytes(9), 2);

    assert_eq!(Effort::UltraFast as u32, 0);
    assert_eq!(Effort::Fast as u32, 1);
    assert_eq!(Effort::Balanced as u32, 2);
    assert_eq!(Effort::Deep as u32, 3);
    assert_eq!(Effort::default(), Effort::Deep);
    assert_eq!(Effort::from_raw(4), None);
    assert_eq!(scratch_bytes(512, 256, Effort::UltraFast, 0).unwrap(), 524_288);
    assert_eq!(scratch_bytes(512, 256, Effort::Balanced, 0).unwrap(), 524_288);
    assert_eq!(
        scratch_bytes(512, 256, Effort::Balanced, purrfec_bobcat::BOBCAT_FLAG_LOW_RAM_32K).unwrap(),
        32_768
    );
    assert_eq!(
        scratch_bytes(0, 0, Effort::Fast, 0).unwrap_err().status(),
        Some(Status::InvalidArg)
    );
}

#[test]
fn all_regimes_roundtrip_and_sip40_full_frame_max() {
    let mut scratch = FecScratch::l2_512k().unwrap();
    let mac_key = [0x31u8; 16];
    let wht_key = [0xA7u8; 16];

    // Bit-FEC shapes including non-byte-aligned bit lengths and 65,536 max cap
    let shapes: &[(u32, u32)] = &[
        (1, 1),
        (17, 17),
        (31, 1),
        (31, 16),
        (64, 32),
        (96, 84),
        (256, 255),
        (256, 16),
        (512, 256),
        (1024, 960),
        (2048, 1024),
        (65536, 32768),
    ];

    for &(n, k) in shapes {
        let kb = packed_bytes(k);
        let nb = packed_bytes(n);
        let mut msg = vec![0u8; kb];
        for (i, b) in msg.iter_mut().enumerate() {
            *b = ((i * 37 + 11) & 0xFF) as u8;
        }
        if (k & 7) != 0 {
            msg[kb - 1] &= (1u8 << (k & 7)) - 1;
        }
        let mut cw = vec![0u8; nb];
        encode(n, k, &msg, &mut cw).unwrap();

        let mut llr = lsb_cw_to_llr(&cw, n, 24);
        if n >= 64 && (n - k) >= 8 {
            llr[5] = -llr[5];
            llr[n as usize / 2] = 0; // erasure
        } else if (n - k) == 1 && n >= 64 {
            // Single-parity Wagner [n, n-1, 2]: flip weakest position
            llr[5] = if llr[5] > 0 { -4 } else { 4 };
        }

        let mut out = vec![0xEEu8; kb];
        let expected = msg.clone();
        let opts = if n == 65536 {
            DecodeOpts::new().low_ram_32k()
        } else {
            DecodeOpts::new()
        };
        let diag = if k == n {
            decode_soft(n, k, &llr, &opts, &mut scratch, &mut out).unwrap()
        } else {
            decode_soft_with(
                n,
                k,
                &llr,
                &opts,
                |cand, k_bits| k_bits == k && cand == expected.as_slice(),
                &mut scratch,
                &mut out,
            )
            .unwrap()
        };
        assert_eq!(out, msg, "roundtrip mismatch on ({n}, {k})");
        if n == 65536 {
            assert_eq!(diag.subblocks(), 1);
            assert_eq!(diag.subblocks_verified(), 1);
        }
    }

    // Native Sip40 end-to-end seal -> encode -> corrupt -> decode_soft -> open
    let n = 512u32;
    let k = 256u32;
    let p_bits = k - BOBCAT_SIP40_TAG_BITS;
    let payload = [0x5Cu8; 27];
    let mut framed = [0u8; 32];
    sip40_seal(n, k, 0xCAFE_BABE, &mac_key, &wht_key, &payload, &mut framed).unwrap();
    let mut cw = [0u8; 64];
    encode(n, k, &framed, &mut cw).unwrap();
    let mut llr = lsb_cw_to_llr(&cw, n, 22);
    for pos in [3usize, 29, 77, 145, 233, 399, 488] {
        llr[pos] = -llr[pos];
    }
    let mut dec_framed = [0x99u8; 32];
    let sip = Sip40Params::new(n, 0xCAFE_BABE, &mac_key, &wht_key);
    let diag = decode_soft(
        n,
        k,
        &llr,
        &DecodeOpts::new().with_sip40(sip),
        &mut scratch,
        &mut dec_framed,
    )
    .unwrap();
    assert!(diag.is_verified());
    assert_eq!(dec_framed, framed);
    let mut dec_payload = [0u8; 27];
    assert_eq!(dec_payload.len(), packed_bytes(p_bits));
    sip40_open(
        n,
        k,
        0xCAFE_BABE,
        &mac_key,
        &wht_key,
        &dec_framed,
        &mut dec_payload,
    )
    .unwrap();
    assert_eq!(dec_payload, payload);

    // Hard decode with native Sip40 and custom verifier
    let mut hard_sip_out = [0u8; 32];
    let hsip_diag = decode_hard(
        n,
        k,
        &cw,
        &DecodeOpts::new().low_ram_32k().with_sip40(sip),
        &mut scratch,
        &mut hard_sip_out,
    )
    .unwrap();
    assert!(hsip_diag.is_verified());
    assert_eq!(hard_sip_out, framed);

    let mut hard_out = [0u8; 32];
    let hdiag = decode_hard_with(
        n,
        k,
        &cw,
        &DecodeOpts::new().low_ram_32k(),
        |cand, _| sip40_verify(n, k, 0xCAFE_BABE, &mac_key, &wht_key, cand),
        &mut scratch,
        &mut hard_out,
    )
    .unwrap();
    assert!(hdiag.is_verified());
    assert_eq!(hard_out, framed);
}

#[test]
fn fail_closed_non_mutation_budget_cap_and_panic_safety() {
    let mut scratch = FecScratch::l1_32k().unwrap();
    let msg = [0x12u8, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0];
    let mut cw = [0u8; 16];
    encode(128, 64, &msg, &mut cw).unwrap();
    let mut llr = lsb_cw_to_llr(&cw, 128, 20);

    // 1. Fail-closed when no verifier and allow_unverified is unset
    let mut out = [0xEEu8; 8];
    let err = decode_soft(128, 64, &llr, &DecodeOpts::new().low_ram_32k(), &mut scratch, &mut out)
        .unwrap_err();
    assert_eq!(err.status(), Some(Status::InvalidArg));
    assert_eq!(out, [0xEEu8; 8]);

    // 2. Budget exhausted leaves msg_out untouched
    for slot in llr.iter_mut().take(64) {
        *slot = 0;
    }
    let err_budget = decode_soft_with(
        128,
        64,
        &llr,
        &DecodeOpts::new().low_ram_32k().with_max_verify_calls(2),
        |_, _| false,
        &mut scratch,
        &mut out,
    )
    .unwrap_err();
    assert_eq!(err_budget.status(), Some(Status::BudgetExhausted));
    assert_eq!(out, [0xEEu8; 8]);

    // 3. Panic inside Rust closure is caught across extern "C" and resumed cleanly
    let caught = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let _ = decode_soft_with(
            128,
            64,
            &llr,
            &DecodeOpts::new().low_ram_32k(),
            |_, _| panic!("verifier boom"),
            &mut scratch,
            &mut out,
        );
    }));
    assert!(caught.is_err());
    assert_eq!(out, [0xEEu8; 8]);
}

#[test]
fn layer2_boxplus_truth_digest_combine_xor_and_glare_filter() {
    // Exhaustive 65,536-pair boxplus_q4 FNV-1a truth digest (0x836152349828b74b)
    let mut a = vec![0i8; 65536];
    let mut b = vec![0i8; 65536];
    let mut out = vec![0i8; 65536];
    let mut idx = 0usize;
    for av in -128i16..128 {
        for bv in -128i16..128 {
            a[idx] = av as i8;
            b[idx] = bv as i8;
            idx += 1;
        }
    }
    boxplus_q4_array(&a, &b, &mut out).unwrap();
    let mut fnv: u64 = 14695981039346656037;
    for i in 0..65536usize {
        assert_eq!(out[i], boxplus_q4_i8(a[i], b[i]));
        fnv ^= out[i] as u8 as u64;
        fnv = fnv.wrapping_mul(1099511628211);
    }
    assert_eq!(fnv, 0x8361_5234_9828_b74b);

    // Glare filter saturation mask & impulse blanking
    let raw_q3 = [-32768i16, -200, -96, 0, 64, 140, 250, 32767];
    let mut gl_out = [0i8; 8];
    glare_filter_q4(&raw_q3, Some(&[0b0001_0000u8]), &mut gl_out).unwrap();
    assert_eq!(gl_out[0], 0);
    assert_eq!(gl_out[1], 0);
    assert_eq!(gl_out[2], -96);
    assert_eq!(gl_out[4], 0); // masked by sat_mask bit 4
    assert_eq!(gl_out[5], 74); // 96 - ((140 - 96) >> 1) = 74
    assert_eq!(gl_out[6], 0);
    assert_eq!(gl_out[7], 0);

    // Spatial 2x2-quad Bayesian glare filter + GREEDY_ONLY 8 KiB scratch
    let mut quad_out = [0i8; 8];
    purrfec_bobcat::glare_filter_quads224_q4(&raw_q3, Some(&[0b0001_0000u8]), 8, &mut quad_out).unwrap();
    assert_eq!(quad_out[4], 0);
    assert!(purrfec_bobcat::glare_filter_quads224_q4(&raw_q3, None, 6, &mut quad_out).is_err());
    assert_eq!(
        purrfec_bobcat::scratch_bytes(512, 256, Effort::UltraFast, purrfec_bobcat::BOBCAT_FLAG_GREEDY_ONLY).unwrap(),
        8_192
    );

    // Combine XOR Q4 improves target soft magnitude when partner bit is known
    let rx_target = [4i8; 16];
    let rx_xor = [-20i8; 16];
    let partner_cw = [0xFFu8, 0x00u8]; // bits 0..7 = 1, bits 8..15 = 0
    let mut combined = [0i8; 16];
    combine_xor_q4(16, &rx_target, &rx_xor, &partner_cw, &mut combined).unwrap();
    assert!(combined[0] > rx_target[0]); // partner=1 flips rx_xor=-20 -> +20, reinforcing +4 -> +24
    assert!(combined[8] < 0); // partner=0 keeps rx_xor=-20 -> +4 + -20 = -16

    // Force Scalar ISA explicitly for cross-check
    let mut scratch = FecScratch::l1_32k().unwrap();
    let msg = [0x5Au8; 4];
    let mut cw = [0u8; 8];
    encode(64, 32, &msg, &mut cw).unwrap();
    let llr = lsb_cw_to_llr(&cw, 64, 18);
    let mut dec = [0u8; 4];
    let diag = decode_soft_with(
        64,
        32,
        &llr,
        &DecodeOpts::new().low_ram_32k().with_isa(Isa::Scalar),
        |cand, _| cand == msg,
        &mut scratch,
        &mut dec,
    )
    .unwrap();
    assert_eq!(diag.isa_used(), Isa::Scalar);
    assert_eq!(dec, msg);
}

#[test]
fn reusable_bit_plan() {
    let plan = purrfec_bobcat::FecPlan::new(512, 256).unwrap();
    assert_ne!(purrfec_bobcat::wire_fingerprint(512, 256), 0);
    let mut scratch = FecScratch::l2_512k().unwrap();
    let mut cw = [0; 64];
    let mut out = [0; 32];
    for byte in [0x2au8, 0x57] {
        plan.encode(&[byte; 32], &mut cw).unwrap();
        let llr = lsb_cw_to_llr(&cw, 512, 48);
        plan.decode_soft(&llr, &DecodeOpts::new().allow_unverified(), &mut scratch, &mut out).unwrap();
        assert_eq!(out, [byte; 32]);
    }
}

#[test]
fn q8_plan_and_direct_low_ram() {
    use purrfec_bobcat::{decode_soft_q8, decode_soft_q8_with, FecPlan, BOBCAT_WIRE_RATES};
    let (n, k) = (65_536, 32_769);
    let plan = FecPlan::new(n, k).unwrap();
    let info = plan.info().unwrap();
    assert_eq!((info.n_bits, info.k_bits, info.wire_id, info.engine_id), (n, k, BOBCAT_WIRE_RATES, 4));
    assert_eq!(info.wire_fingerprint_u64, purrfec_bobcat::wire_fingerprint(n, k));
    assert_eq!(info.scratch_bytes_low_ram, 32_768);
    let mut msg = vec![0x53; packed_bytes(k)];
    *msg.last_mut().unwrap() = 1;
    let mut cw = vec![0; packed_bytes(n)];
    plan.encode(&msg, &mut cw).unwrap();
    let q8: Vec<_> = lsb_cw_to_llr(&cw, n, 1)
        .iter()
        .map(|x| if *x < 0 { i16::MIN } else { i16::MAX })
        .collect();
    let mut scratch = FecScratch::l1_32k().unwrap();
    let opts = DecodeOpts::new().low_ram_32k();
    let mut out = vec![0; msg.len()];
    let check = |m: &[u8], bits| m == msg && bits == k;
    let q4 = lsb_cw_to_llr(&cw, n, 48);
    let diag = plan.decode_soft_with(&q4, &opts, check, &mut scratch, &mut out).unwrap();
    assert!(diag.is_verified() && diag.is_low_ram_32k());
    assert_eq!(out, msg);
    out.fill(0);
    let diag = decode_soft_q8_with(n, k, &q8, &opts, check, &mut scratch, &mut out).unwrap();
    assert!(diag.is_verified() && diag.is_low_ram_32k());
    assert_eq!(out, msg);
    out.fill(0);
    plan.decode_soft_q8_with(&q8, &opts, check, &mut scratch, &mut out).unwrap();
    assert_eq!(out, msg);
    let raw = opts.allow_unverified();
    for planned in [false, true] {
        out.fill(0);
        let diag = if planned {
            plan.decode_soft_q8(&q8, &raw, &mut scratch, &mut out)
        } else {
            decode_soft_q8(n, k, &q8, &raw, &mut scratch, &mut out)
        }.unwrap();
        assert!(diag.is_unverified_best());
        assert_eq!(out, msg);
    }
    out.fill(0xa5);
    let err = plan.decode_soft_q8(&q8[1..], &raw, &mut scratch, &mut out).unwrap_err();
    assert_eq!(err.status(), Some(Status::BufferTooSmall));
    assert!(out.iter().all(|b| *b == 0xa5));
}
