# Bobcat 2.0.0 Rust workspace

Choose [purrfec-bobcat](bobcat/README.md) for slice-based encoding and checked decoding. Use [purrfec-bobcat-sys](bobcat-sys/README.md) when you manage raw C buffers or build another wrapper.

| Cargo package | Rust import | Default features |
| --- | --- | --- |
| `purrfec-bobcat` | `purrfec_bobcat` | Bit frames and `soft_decision` |
| `purrfec-bobcat-sys` | `purrfec_bobcat_sys` | 26 core and 67 standards C functions |

## Build the checkout

Use a current stable Rust toolchain with `offset_of!`, Cargo and a C++20 compiler. The workspace uses the Rust 2021 edition. From the repository root run

```sh
cd bindings/rust
cargo run --offline --release -p purrfec-bobcat --example demo
cargo test --offline --workspace --release
cargo test --offline -p purrfec-bobcat --no-default-features --release
```

The sys crate compiles the native translation units directly, with separate flags for each instruction set. To reuse a native build, set `BOBCAT_LIB_DIR` and follow the [linking instructions](bobcat-sys/README.md#use-a-native-build).

## Choose the wire format

For arbitrary bit frames, call `FecPlan::new(n, k)` once and allocate `FecScratch` per active decode. The core uses low-bit-first bytes and signed Q4 or Q8 natural-log readings. A verifier decides whether a proposed message can be delivered.

For an existing standard, select a `soft_decision::Context` and a codec plan. Chronological bits are high bit first and soft inputs use base-two Q3 or Q8. See the [standards guide](../../docs/SOFT_DECISION.md).

For core-only builds, set `default-features = false` on the safe dependency. Cargo unifies features across dependencies. If another dependency enables `soft-decision` on the sys crate, the native standards library will also be linked.
