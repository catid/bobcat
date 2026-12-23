# Bobcat Rust Bindings (`purrfec-bobcat` / `purrfec-bobcat-sys`)

Self-contained, zero-external-dependency Rust bindings for `catid/bobcat` (`BOBCAT_2.0`, all 67 C99 ABI functions across 31 public record structures, two opaque handles, and nine ISA selectors including `Auto` and eight concrete backends).

## Build & Test

From the repository root (no crates.io network access required):

```bash
cd bindings/rust
cargo clippy --workspace --all-targets -- -D warnings
BOBCAT_RUST_WERROR=1 cargo test --workspace --release
cargo run --release --example demo
```

`purrfec-bobcat-sys` (`build.rs`) compiles `libbobcat` from source with exact per-TU ISA isolation matching `CMakeLists.txt` (`-fno-exceptions -fno-rtti -fno-lto`, baseline/scalar general-register isolation, and isolated x86_64/ARM64 SIMD object TUs across 7 concrete backends + `Auto`). Set `BOBCAT_LIB_DIR` to link against a pre-built CMake library instead.

## Codec Surfaces

- **Compiled Immutable Plans & Diagnostics:** `Plan` (`Send + Sync`, steady-state zero-allocation `encode`, `decode`, `decode_soft`, `decode_adsb`), `PlanSpec` (borrowed construction descriptor; intentionally `!Send + !Sync`), `Geometry`, `Workspace::soft_diag`, `Workspace::hard_diag`
- **Verification, Channel Model & LLR Stacking:** `Context` (`quantize_i8`, `quantize_i16` via `ChannelModel`, `llr_accumulate`, `llr_finalize_i8`, `verify`), `Workspace` (lazy RS1B descriptor staging + `reserve_rs1b_rx`), `VerifyPolicy`, `VerifyResult`, `HardResult`, `SoftResult`
- **Reed–Solomon (`Rs1b`):** Hard bounded-distance/erasure, 64-lane soft `GmdChase`, reflected-Gray `GrayChase2`, and `BitErasures`
- **Short Block & QR Header Codes (`GolayShort` & `short_decode_batch`):** All 10 profiles (`M17`, `POCSAG31`, `POCSAG32`, `BT15`, `BT_HEC`, `TC63` with `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER`, `P25_NID`, `DMR_QR16`, `QR_FORMAT` & `QR_VERSION` with `copies = 1` or `2`)
- **Trellis, OSD, HF LDPC & Wireless:** Unified `ViterbiWava` (including `TrellisProfile::CcsdsRs`), `Mlse`, `Osd` (preset dimension inference + `BOBCAT_OSD_FLAG_DMIN_TAIL`), `LdpcHf`, `VaraHf` (session-pinned `VerifyPolicy`), `Adsb` (explicit dual opt-in), `Ble`, `Rfid`

## Safety & Zero-Allocation Contract

- `Context` and compiled `Plan` are immutable after initialization (`Send + Sync`) and safe to share across threads; `PlanSpec` borrows its parameter pointer for the lifetime of the `PlanSpec` descriptor (used for `plan_storage_bytes` and `Plan::new`) and is `!Send + !Sync`, while the compiled `Plan` owns an independent snapshot with no borrow of `PlanSpec`.
- `Workspace` owns a 64-byte-aligned reusable scratch arena (`Send`, `!Sync`). Single-frame operations perform zero heap allocations on a sized `Workspace`, and multi-word RS1B soft batch calls (`Context::rs1b_decode_soft`, `Plan::decode_soft`) perform zero heap allocations in steady state when using `Plan::new_workspace()` or pre-reserving descriptors once via `Workspace::reserve_rs1b_rx()`.
- Hard decoders return `HardResult` (`20 B`, no soft posterior claim); soft decoders return `SoftResult` (`64 B`, verified posterior log-odds & false-alarm bound) and preserve `bobcat_verify` verify-then-commit (VTC) non-mutation on any error or rejection.
