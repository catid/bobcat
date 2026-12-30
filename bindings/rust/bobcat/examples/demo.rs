//! Runnable showcase of `catid/bobcat` (`BOBCAT_1.0` + companion `soft_decision`) Rust bindings:
//!   1. Arbitrary-`(n = 512, k = 256)` Bit-FEC + `Sip40` authenticated soft-decision rescue
//!   2. Multi-sub-block `(n = 2048, k = 1024)` inside `32 KiB` L1 scratch + Layer-2 `glare_filter_q4`
//!   3. Companion `BOBCAT_SOFT_DECISION_1.0` QR RS(26, 9) + M17 Golay(24, 12) (when `soft-decision` enabled)

use purrfec_bobcat::{
    abi_version, decode_soft, decode_soft_with, detected_isa, encode, glare_filter_q4,
    packed_bytes, sip40_open, sip40_seal, version_string, DecodeOpts, FecScratch, Sip40Params,
    BOBCAT_SIP40_TAG_BITS,
};

fn main() -> Result<(), Box<dyn std::error::Error>> {
    println!(
        "Bobcat Rust demo (v{}, ABI {:#010x}, detected FEC ISA={})",
        version_string(),
        abi_version(),
        detected_isa().name()
    );

    // 1. Primary BOBCAT_1.0 (512, 256) Bit-FEC + Sip40 authentication
    {
        let n_bits = 512u32;
        let k_bits = 256u32;
        let mac_key = [0x21u8; 16];
        let wht_key = [0x9Bu8; 16];
        let payload = *b"Bobcat-1.0-Arbitrary-BitFEC"; // 27 bytes = 216 bits (256 - 40)
        let mut framed = [0u8; 32];
        sip40_seal(
            n_bits,
            k_bits,
            0x0001_0001,
            &mac_key,
            &wht_key,
            &payload,
            &mut framed,
        )?;

        let mut cw = [0u8; 64];
        encode(n_bits, k_bits, &framed, &mut cw)?;

        let mut llr = [0i8; 512];
        for i in 0..512usize {
            let bit = (cw[i >> 3] >> (i & 7)) & 1;
            llr[i] = if bit != 0 { -22 } else { 22 };
        }
        // Corrupt 10 bit signs and erase 6 bit positions
        for pos in [3usize, 19, 55, 108, 177, 240, 311, 389, 444, 501] {
            llr[pos] = -llr[pos];
        }
        for pos in [12usize, 88, 199, 277, 355, 490] {
            llr[pos] = 0;
        }

        let mut scratch = FecScratch::l2_512k()?;
        let mut dec_framed = [0u8; 32];
        let sip = Sip40Params::new(n_bits, 0x0001_0001, &mac_key, &wht_key);
        let diag = decode_soft(
            n_bits,
            k_bits,
            &llr,
            &DecodeOpts::new().with_sip40(sip),
            &mut scratch,
            &mut dec_framed,
        )?;
        let mut dec_payload = [0u8; 27];
        assert_eq!(dec_payload.len(), packed_bytes(k_bits - BOBCAT_SIP40_TAG_BITS));
        sip40_open(
            n_bits,
            k_bits,
            0x0001_0001,
            &mac_key,
            &wht_key,
            &dec_framed,
            &mut dec_payload,
        )?;
        assert_eq!(dec_payload, payload);
        println!(
            "  [1/3 BOBCAT_1.0 (512,256)+Sip40] verified={}, effort={:?}, isa={}, calls={}, text={:?}",
            diag.is_verified(),
            diag.effort_used(),
            diag.isa_used().name(),
            diag.verify_calls(),
            core::str::from_utf8(&dec_payload)?
        );
    }

    // 2. Multi-sub-block (2048, 1024) inside 32 KiB L1 scratch + Layer-2 glare_filter_q4
    {
        let n_bits = 2048u32;
        let k_bits = 1024u32;
        let mut msg = [0u8; 128];
        for (i, b) in msg.iter_mut().enumerate() {
            *b = (i as u8).wrapping_mul(29).wrapping_add(7);
        }
        let mut cw = [0u8; 256];
        encode(n_bits, k_bits, &msg, &mut cw)?;

        let mut raw_q3 = [0i16; 2048];
        for i in 0..2048usize {
            let bit = (cw[i >> 3] >> (i & 7)) & 1;
            raw_q3[i] = if bit != 0 { -24 } else { 24 };
        }
        // Inject high-amplitude impulse spikes (> 192 -> blanked to 0 erasure by glare_filter_q4)
        for pos in [17usize, 333, 901, 1444, 1987] {
            raw_q3[pos] = 420;
        }
        let mut llr = [0i8; 2048];
        glare_filter_q4(&raw_q3, None, &mut llr)?;

        let mut scratch = FecScratch::l1_32k()?;
        let mut dec = [0u8; 128];
        let expected = msg;
        let diag = decode_soft_with(
            n_bits,
            k_bits,
            &llr,
            &DecodeOpts::new().low_ram_32k(),
            |cand, kb| kb == k_bits && cand == expected,
            &mut scratch,
            &mut dec,
        )?;
        assert_eq!(dec, msg);
        println!(
            "  [2/3 BOBCAT_1.0 (2048,1024) 32K] subblocks={}/{}, low_ram_32k={}, calls={}",
            diag.subblocks_verified(),
            diag.subblocks(),
            diag.is_low_ram_32k(),
            diag.verify_calls()
        );
    }

    // 3. Companion BOBCAT_SOFT_DECISION_1.0 classical standards (default `soft-decision` feature)
    #[cfg(feature = "soft-decision")]
    {
        use purrfec_bobcat::soft_decision::{
            sd_detected_isa, Context, HardResult, Isa, Plan, PlanSpec, Rs1bParams, Rs1bSoftMode,
        };
        let ctx = Context::new(Isa::Auto)?;
        let rs_params = Rs1bParams::qr(26, 9).with_soft_mode(Rs1bSoftMode::GmdChase);
        let rs_plan = Plan::new(&ctx, &PlanSpec::rs1b(&rs_params, 1))?;
        let mut ws = rs_plan.new_workspace()?;
        let msg = *b"BOBCAT-QR";
        let mut cw = [0u8; 26];
        rs_plan.encode(&msg, &mut ws, &mut cw)?;
        for b in cw.iter_mut().take(8) {
            *b ^= 0x5A;
        }
        let mut out = [0u8; 26];
        let mut rep = [HardResult::default()];
        rs_plan.decode(&cw, None, &mut ws, &mut out, &mut rep)?;
        assert_eq!(&out[..9], &msg);
        println!(
            "  [3/3 soft_decision QR RS(26,9)]  ISA={}, corrected={} bytes, decoded={:?}",
            sd_detected_isa().name(),
            rep[0].corrected(),
            core::str::from_utf8(&out[..9])?
        );
    }

    Ok(())
}
