# `purrfec-bobcat` — Safe Rust Bindings for Bobcat 1.0.0

Add `purrfec-bobcat` to your `Cargo.toml` and import `purrfec_bobcat` in Rust code.

## Bit frames

Choose 1 ≤ k_bits ≤ n_bits ≤ 65,536 and pack the message low bit first. Give the decoder one Q4 `i8` reading per wire bit. Positive favors zero, negative favors one and zero means erasure.

The `BOBCAT_1.0` decoder reuses 64-byte-aligned `FecScratch` storage. Choose 32 KiB (`DecodeOpts::new().low_ram_32k()`), 8 KiB clean-link pre-pass (`DecodeOpts::new().greedy_only()`), or 512 KiB and keep one scratch area per active call.

For a fixed shape, check `wire_fingerprint(n_bits, k_bits)` and create a reusable `FecPlan::new(n_bits, k_bits)?`. The plan and scratch allocate aligned storage when constructed. The plan’s `encode` and `decode_soft` methods reuse that storage and write into caller buffers.

### Authenticated soft decode with `Sip40` or custom verifier

The fixed keys below are for testing. The 27 payload bytes and five tag bytes fill the 256 message bits.

```rust
use purrfec_bobcat::{
    decode_soft, encode, sip40_open, sip40_seal, DecodeOpts, FecScratch, Sip40Params,
};

fn main() -> purrfec_bobcat::Result<()> {
    let (n_bits, k_bits) = (512, 256);
    let mac_key = [0x11u8; 16];
    let wht_key = [0x77u8; 16];
    let payload = [0xA5u8; 27]; // 216 payload bits = 256 - 40-bit Sip40 tag

    let mut framed = [0u8; 32];
    sip40_seal(n_bits, k_bits, 1, &mac_key, &wht_key, &payload, &mut framed)?;

    let mut codeword = [0u8; 64];
    encode(n_bits, k_bits, &framed, &mut codeword)?;

    let mut llr = [0i8; 512];
    for i in 0..512 {
        let bit = (codeword[i >> 3] >> (i & 7)) & 1;
        llr[i] = if bit != 0 { -22 } else { 22 };
    }
    llr[7] = -llr[7];
    llr[129] = 0; // erasure

    let mut scratch = FecScratch::l2_512k()?;
    let mut dec_framed = [0u8; 32];
    let sip = Sip40Params::new(n_bits, 1, &mac_key, &wht_key);
    let diag = decode_soft(
        n_bits,
        k_bits,
        &llr,
        &DecodeOpts::new().with_sip40(sip),
        &mut scratch,
        &mut dec_framed,
    )?;
    assert!(diag.is_verified());

    let mut dec_payload = [0u8; 27];
    sip40_open(n_bits, k_bits, 1, &mac_key, &wht_key, &dec_framed, &mut dec_payload)?;
    assert_eq!(dec_payload, payload);
    Ok(())
}
```

For application-defined CRC, MAC, or header checks, pass a Rust closure to `decode_soft_with` or `decode_hard_with` and leave Sip40 unset. On any rejection or error, `msg_out` is guaranteed untouched.

### Layer-2 channel helpers

| Function | Purpose |
| --- | --- |
| `boxplus_q4_i8`, `boxplus_q4_array` | Combine two readings into evidence about their XOR |
| `combine_xor_q4` | Combine direct readings with an XOR relay and a known partner word |
| `glare_filter_q4` | Convert Q3 `i16` samples to Q4 `i8` readings and suppress saturated observations |
| `glare_filter_quads224_q4` | Spatial `2×2`-quad Bayesian Q3 `i16` → Q4 `i8` glare filter over `4..=224` symbols in complete groups of four |
| `sip40_seal`, `sip40_open`, `sip40_verify` | Whiten a frame and generate or check its 40-bit SipHash-2-4 tag |

## Companion classical standards (`soft_decision`)

The default `soft-decision` feature exposes the 67-export `BOBCAT_SOFT_DECISION_1.0` library through `purrfec_bobcat::soft_decision`. Use `Context`, `Plan` and `Workspace` for standard formats including Reed–Solomon, Golay, Viterbi, LDPC, BLE, RFID and QR.

Set `default-features = false` to compile and link only the standalone `23`-symbol `BOBCAT_1.0` core.
