# Bobcat for Rust

Use [`purrfec-bobcat`](bobcat/README.md) for normal Rust code. It gives you typed parameters, borrowed slices, aligned scratch and `Result`. The [`purrfec-bobcat-sys` crate](bobcat-sys/README.md) exposes the C records and functions for FFI users.

| I want to… | Start here |
| --- | --- |
| Correct a damaged byte | [Five-byte example](bobcat/README.md#how-do-i-correct-one-byte) |
| Handle a soft rejection | [M17 example](bobcat/README.md#what-can-i-learn-from-a-rejection) |
| See several codecs in one application | [Runnable demo](bobcat/examples/demo.rs) |
| Check dimensions, packing or required evidence | [Usage](../../docs/USAGE.md) and [codec guide](../../codec_details.md) |
| Supply a native library or cross-compile | [Native build options](bobcat-sys/README.md#where-does-the-native-code-come-from) |

## How do I run the examples and tests?

Start at the repository root with a Rust toolchain, a C++20 compiler and an archiver. The workspace uses Rust 2021. Its only crate dependency is the local `purrfec-bobcat-sys` package.

```sh
cd bindings/rust
cargo run --offline --release --example demo
BOBCAT_RUST_WERROR=1 cargo test --offline --workspace --release
cargo clippy --offline --workspace --all-targets -- -D warnings
```

The demo corrects eight bytes in a QR RS(26,9) word, then uses M17 Golay, a tail-biting trellis, extended BCH and standalone verification. The last test checks that a failed decision leaves the caller's bytes alone.

## How do I use the checkout from another crate?

For a project next to the Bobcat checkout, add this entry under your existing `[dependencies]` in `Cargo.toml`. Adjust the path relative to that manifest.

```toml
purrfec-bobcat = { path = "../bobcat/bindings/rust/bobcat" }
```

Use `purrfec_bobcat` with underscores in Rust code. The default native build reads the repository's source and ISA lists directly. Cargo invokes the compiler and archiver without running CMake.

<details>
<summary>How do I check that the raw crate contains its native sources?</summary>

From `bindings/rust`, run

```sh
bash stage_csrc.sh
cargo package --offline -p purrfec-bobcat-sys
```

[The staging script](stage_csrc.sh) recreates `bobcat-sys/_csrc` and copies the repository license into both crate directories. A staged tree takes precedence over the repository sources during a local build. Refresh the copy after native changes or use a clean checkout for development.

</details>
