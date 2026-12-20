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

## Safety & Zero-Allocation Contract

- `Context` is immutable after initialization (`Send + Sync`) and safe to share across threads.
- `Workspace` owns a 64-byte-aligned reusable scratch arena (`Send`, `!Sync`) so steady-state encode, decode, multi-look short-block batch sweeps, LLR stacking, quantization, and verification calls perform zero heap allocations.
- All soft decoders preserve `bobcat_verify` verify-then-commit (VTC) non-mutation: on error, caller output buffers and reports remain untouched.
