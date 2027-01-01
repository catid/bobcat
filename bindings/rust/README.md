# Bobcat 1.0.0 for Rust

Use [`purrfec-bobcat`](bobcat/README.md) for safe Rust calls with reusable storage. Allocate `FecScratch` and any `FecPlan` once, then decode into caller buffers without heap allocation in the decoder. It exposes the primary `BOBCAT_1.0` arbitrary-`(n, k)` Bit-FEC and Layer-2 helpers (`23` C99 symbols) at the crate root, plus the companion `BOBCAT_SOFT_DECISION_1.0` classical standards suite (`67` C99 symbols) via the default `soft-decision` Cargo feature. The [`purrfec-bobcat-sys` crate](bobcat-sys/README.md) provides the raw `repr(C)` FFI bindings.

| I want to… | Start here |
| --- | --- |
| Encode & soft-decode an arbitrary `(n, k)` bit frame | [Primary Bit-FEC quick start](bobcat/README.md#bit-frames) |
| Authenticate frames with `Sip40` or a Rust closure | [Authenticated soft decode](bobcat/README.md#authenticated-soft-decode-with-sip40-or-custom-verifier) |
| Use classical standards (`RS1B`, `Golay`, `WAVA`, `TPC`, `QR`) | [Companion `soft_decision` module](bobcat/README.md#companion-classical-standards-soft_decision) |
| Run both libraries in one program | [Runnable demo](bobcat/examples/demo.rs) |
| Build standalone `BOBCAT_1.0` without classical standards | `default-features = false` (`--no-default-features`) |

## Running the examples and tests

Run from the repository root with a recent stable Rust toolchain (the bindings use `offset_of!`) and C and C++20 compilers.

```sh
cd bindings/rust
cargo run --offline --release --example demo
cargo test --offline --workspace --release
cargo test --offline -p purrfec-bobcat --no-default-features --release
```

## Using from another crate

```toml
# Full BOBCAT_1.0 + companion classical standards (`soft-decision` enabled by default):
purrfec-bobcat = { path = "../bobcat/bindings/rust/bobcat" }
```

For just the bit API, use this dependency instead.

```toml
purrfec-bobcat = { path = "../bobcat/bindings/rust/bobcat", default-features = false }
```

In Rust source code, import `purrfec_bobcat`. Cargo compiles all per-TU SIMD kernels directly from `CMakeLists.txt`, `cmake/BobcatISA.cmake`, and `src/fec/simd.cmake` without requiring CMake at `cargo build` time.
