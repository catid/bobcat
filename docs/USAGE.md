# Bobcat — Integration & Usage Guide

*Overview: [`README.md`](../README.md) · Benchmarks: [`BENCHMARKS.md`](../BENCHMARKS.md) · Math: [`math.md`](../math.md) · Bindings: [`Rust`](../bindings/rust/README.md) · [`Go`](../bindings/go/README.md) · [`Python`](../bindings/python/README.md) · [`WebAssembly`](../bindings/wasm/)*

This guide covers build integration, multi-threaded plan/workspace reuse, verification policy settings, and profile-specific flags for production receivers.

---

## 1. Building & Linking

Build and verify the native C99/C++20 library:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_BUILD_SHARED=ON -DBOBCAT_TEST_HOOKS=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Downstream CMake projects locate installed headers and libraries with `find_package(Bobcat REQUIRED)` (note the capital `B` in `BobcatConfig.cmake` on case-sensitive filesystems; imported targets use the lowercase `bobcat::` namespace):

```cmake
find_package(Bobcat REQUIRED)
target_link_libraries(my_receiver PRIVATE bobcat::bobcat) # or bobcat::bobcat_shared
```

An installed `pkg-config` package (`bobcat`) is also provided:

```bash
cc -std=c99 -O2 my_receiver.c `pkg-config --cflags --libs bobcat` -o my_receiver
```

All C++ translation units compile with `-fno-exceptions -fno-rtti -fno-lto`, and the public C++20 wrapper (`<bobcat/bobcat.hpp>`) works cleanly with exceptions and RTTI disabled.

### Mobile, Edge ARM64 & WebAssembly Targets

- **iOS / macOS (SwiftPM & XCFramework):** Add [`Package.swift`](../Package.swift) directly in SwiftPM, or run `scripts/build_ios_xcframework.sh` to produce an `XCFramework` exporting the 67-symbol `BOBCAT_2.0` C99 ABI with runtime ARM64 `NEON` / `PMULL` / `DotProd` / `SHA3` dispatch.
- **Android (NDK, 16 KiB pages) & Raspberry Pi:** Run `ANDROID_NDK_HOME=/path/to/ndk scripts/build_android.sh` for Android 15+ 16 KiB-aligned `PT_LOAD` builds. Native Linux `aarch64` builds align ELF segments to `64 KiB` (compatible with 4 KiB, 16 KiB Raspberry Pi 5, and 64 KiB kernels).
- **WebAssembly SIMD128 (zero-import reactor):** Run `WASI_SDK_PATH=/path/to/wasi-sdk scripts/build_wasm.sh` to build `bobcat_simd128.wasm` and `bobcat_scalar.wasm` (zero host imports, `256 KiB` `--stack-first` stack guard, zero floating-point opcodes) and run `node bindings/wasm/test_node.mjs build-wasm` to verify bit-exact parity.

---

## 2. Contexts, Immutable Plans & Per-Thread Workspaces

Bobcat separates one-time setup from hot-path decoding so real-time receivers never allocate on the packet path:

- **Share `bobcat_context_t` and `bobcat_plan_t` across threads:** Both objects are immutable after initialization (`bobcat_context_init`, `bobcat_plan_init`). Precompile one plan per codec profile at startup.
- **Keep one 64-byte-aligned workspace per worker thread:** Query exact storage sizes with `bobcat_plan_storage_bytes` and `bobcat_plan_geometry` (or per-family `*_workspace_bytes`). Caller-owned workspaces eliminate hot-path `malloc`, keep stack frames ≤ 12 KiB, and never share mutable state across threads.
- **Zero-mutation guarantees & post-failure diagnostics:** If a call fails validation or rejects a noisy frame, Bobcat leaves caller output buffers untouched. Soft and hard decoders stage structured diagnostics at the workspace prefix; inspect them after an error or rejection with `bobcat_workspace_soft_diag` or `bobcat_workspace_hard_diag`.
- **Distinct result structs:** Soft, list, and multi-hypothesis decoders return `bobcat_soft_result_t` (carrying `bobcat_verify_result_t` posterior odds and `H₀` gate metadata). Hard-input bounded-distance decoders return `bobcat_hard_result_t` (20 bytes, with no soft posterior claim).

---

## 3. LLR Convention & Reference Observations

Bobcat uses a single signed integer log-likelihood ratio (`LLR`) convention everywhere:

- **`+LLR → bit 0`**, **`-LLR → bit 1`**, **`0 → erasure`**.
- `bobcat_quantize` converts `Q12` receiver samples into `int8_t` (`Q3`, `width = 8`) or `int16_t` (`Q8`, `width = 16`) LLRs using a `bobcat_channel_model_t` noise variance.
- Individual data and reference spans accept up to `BOBCAT_MAX_OBSERVATIONS = 65,536` samples (covering full `256×256` `65,536`-bit `TPC` codewords).
- Whenever `BOBCAT_CHECK_SYNC` is enabled in `policy.required_checks`, pass ≥ 1 nonzero post-scale reference observation (with non-negative reference agreement `ref_lo >= 0`).
- **POCSAG (`BOBCAT_SHORT_POCSAG31` / `BOBCAT_SHORT_POCSAG32`):** Requires ≥ 32 reference samples with ≥ 1 nonzero observation in the first 32 sync positions.
- **Tightened `d_min` OSD tail (`BOBCAT_OSD_FLAG_DMIN_TAIL`):** Supported on `EBCH128`, `QR1H`, and `QR2H`, and requires ≥ 32 nonzero post-scale reference observations.

---

## 4. Verification Policy & `policy.looks` Minimums

Initialize every `bobcat_verify_policy_t` via `bobcat_verify_policy_init` (C99) or `bobcat::default_verify_policy()` (C++20). Set `fa_bits` (default `20`, enforcing a `2⁻²⁰` false-accept ceiling under the declared null model) and `odds_bits` (Bayesian posterior odds threshold) to match your protocol's false-accept budget.

Declare honest search look counts so Bonferroni `H₀` gating accounts for every trial:

| Decoder Mode | Minimum `policy.looks` / Configuration Requirement |
| :--- | :--- |
| LDPC with OSD rescue (`order >= 1`) | `policy.looks >= 2`, with explicit `1 <= iterations <= 32` in C |
| Reed–Solomon soft batches (`bobcat_rs1b_decode_soft`) | `policy.looks >= words` |
| QR Model 2 multi-block soft RS (`bobcat_qr_model2_decode_soft`) | `policy.looks >= geom.total_blocks` (`1..81` across `Versions 1..40`) |
| Rectangular `eBCH` turbo product codes (`bobcat_tpc_decode_soft`) | `policy.looks >= 1`, even `half_iterations` in `2..16` (`0 => 8`), `chase_bits` in `{3, 4}` (`0 => 4`) |
| HF IR-HARQ (`bobcat_vara_hf_*`) | `policy.looks >= (k == 128 ? 8 : 4) * (5 - rate)`, `fa_bits >= 24`, `odds_bits >= 20` |
| Short-code multi-hypothesis batch (`bobcat_short_decode_batch`) | Aggregate `looks * obs_bits` input span with `looks * pol_mult <= 1,048,576` |

---

## 5. Profile Flags, Multi-Frame Stacking & Opt-In Modes

- **Short-code batch memory mode (`bobcat_short_decode_batch`):** Streams single-pass in `O(1)` memory inside a 512 KiB workspace when `look_reports == NULL`. When `look_reports != NULL`, Bobcat stages all `looks * 24 B` reports privately inside the workspace before atomic commit.
- **CCSDS `TC63` filler bit:** Wire bit 63 is a 1-bit zero filler; set `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER` to ignore it on decode.
- **QR Format & Version headers (`BOBCAT_SHORT_QR_FORMAT`, `BOBCAT_SHORT_QR_VERSION`):** Set `copies = 2` to score both 15-bit or 18-bit copies jointly under the exact 30/36-sample `MODEL_SIGN` normalizer.
- **Multi-frame optical LLR stacking:** For animated barcodes or burst cameras, combine arbitrary frame counts with `bobcat_llr_accumulate` (glare-masked integer accumulation) and finalize with `bobcat_llr_finalize_i8`.
- **Rectangular `eBCH` turbo product codes (`bobcat_tpc_*`):** Profiles `BOBCAT_TPC_128X128` (`12,769` bits / `1,597 B` -> `2,048 B`), `BOBCAT_TPC_128X128_CRC32C` (`12,737` bits / `1,593 B` -> `2,048 B`), `BOBCAT_TPC_256X256` (`57,121` bits / `7,141 B` -> `8,192 B`), and `BOBCAT_TPC_256X256_CRC32C` (`57,089` bits / `7,137 B` -> `8,192 B`) pack chronological bits MSB-first with trailing low pad bits set to `0`.
- **Full-frame `QR Model 2` (`Versions 1..40`, `L/M/Q/H`, `bobcat_qr_model2_*`):** Query exact block counts, data capacity, and workspace bytes via `bobcat_qr_model2_geometry`. Pass `BOBCAT_QR_INPUT_GRID_LLRS` (`dimension * dimension` row-major masked module LLRs, `+LLR -> white 0`, `-LLR -> dark 1`) or `BOBCAT_QR_INPUT_CODEWORD_LLRS` (unmasked interleaved codeword stream); Bobcat unmasks, deinterleaves into true unpadded `0x11D` blocks, and commits atomically only when every block passes verification.
- **Experimental ADS-B Mode S soft repair (`bobcat_adsb_*`):** Disabled by default because Mode S `[112, 88, 6]` has minimum distance `d_min = 6` (`A₆ = 224`), making blind 3-bit repair ambiguous without track confirmation. Requires dual `BOBCAT_EXPERIMENTAL_ADSB` opt-in on both `ctx->flags` and `params->flags`: passing a confirmed 24-bit ICAO track (`known_address <= 0xFFFFFFu`) enables 1-bit soft syndromic repair and restricted erasure rescue while enforcing ICAO address equality (`BOBCAT_CHECK_TRACK`), whereas `known_address = BOBCAT_NO_INDEX` accepts zero-syndrome candidates only under `bobcat_verify`.

---

## 6. Language Bindings

Zero-allocation language bindings wrap the versioned 67-symbol `BOBCAT_2.0` C99 ABI:

- **Rust:** [`bindings/rust/README.md`](../bindings/rust/README.md) (`bobcat` safe crate + `bobcat-sys` FFI)
- **Go:** [`bindings/go/README.md`](../bindings/go/README.md) (`cgo` wrapper, verified with `GOEXPERIMENT=cgocheck2` and `-race`)
- **Python:** [`bindings/python/README.md`](../bindings/python/README.md) (`bobcat-fec` native C extension with `os.fork()` safety)
- **WebAssembly (ESM / TypeScript):** [`bindings/wasm/`](../bindings/wasm/) (`bobcat.mjs` and `bobcat.d.ts`, freestanding zero-import reactor wrapper with `SIMD128` and scalar builds for browsers, Web Workers, Deno, Cloudflare Workers, and Node V8 without Emscripten or `SharedArrayBuffer`)
