# Bobcat Rust Bindings (`bobcat` / `bobcat-sys`)

Self-contained, zero-external-dependency Rust bindings for `catid/bobcat` (`BOBCAT_1.0`, all 56 C99 ABI functions).

## Build & Test

Run from `bindings/rust/` (no crates.io network access required):

```bash
cd bindings/rust
cargo clippy --workspace --all-targets -- -D warnings
cargo test --workspace --release
cargo run --release --example demo
```

`bobcat-sys/build.rs` compiles `libbobcat` from source with exact per-TU ISA isolation matching `CMakeLists.txt` (`-fno-exceptions -fno-rtti -fno-lto`, baseline/scalar general-register isolation, and isolated x86_64/ARM64 SIMD object TUs). Set `BOBCAT_LIB_DIR` to link against a pre-built CMake library instead.

## Codec Surfaces

- **Verification & LLR Stacking:** `Context` (`quantize_i8`, `quantize_i16`, `llr_accumulate`, `llr_finalize_i8`, `verify`), `Workspace`, `VerifyPolicy`, `VerifyResult`
- **Reed–Solomon & Optical Headers:** `Rs1b` (hard, 64-lane soft GMD/Chase, bit-erasure), `QrHeader` (`encode` & `decode_soft`)
- **Short Block Codes (`GolayShort` & `short_decode_batch`):** All 10 profiles (`M17`, `POCSAG31`, `POCSAG32`, `BT15`, `BT_HEC`, `TC63`, `P25_NID`, `DMR_QR16`, `QR_FORMAT`, `QR_VERSION`)
- **Trellis, OSD, HF LDPC & Wireless:** `ViterbiWava`, `Mlse`, `Osd`, `LdpcHf`, `VaraHf`, `Adsb` (explicit dual opt-in), `Ble`, `Rfid`

## Safety & Zero-Allocation Contract

- `Context` is immutable after initialization (`Send + Sync`) and safe to share across threads.
- `Workspace` owns a 64-byte-aligned reusable scratch arena (`Send`, `!Sync`) so steady-state encode, decode, multi-look short-block batch sweeps, LLR stacking, quantization, and verification calls perform zero heap allocations.
- All soft decoders preserve `bobcat_verify` verify-then-commit (VTC) non-mutation: on error, caller output buffers and reports remain untouched.
