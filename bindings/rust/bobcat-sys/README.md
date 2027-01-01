# `purrfec-bobcat-sys` — Raw C99 FFI Bindings for Bobcat 1.0.0

Use this crate to call the two C99 interfaces of [Bobcat 1.0.0](https://github.com/catid/bobcat) from Rust. It declares the native records, constants and functions.

| Header | Availability | C99 symbols | Entry points |
| --- | --- | ---: | --- |
| `bobcat/bobcat.h` | Always enabled | 23 · `BOBCAT_1.0` | `bobcat_encode`, `bobcat_decode_soft`, `bobcat_decode_hard`, scratch sizing and framing |
| `bobcat/soft_decision.h` | Default feature `soft-decision` | 67 · `BOBCAT_SOFT_DECISION_1.0` | Contexts, plans, standard codecs and `bobcat_verify` |

For safe borrowed slices, 64-byte-aligned `FecScratch` / `Workspace`, and `Result` wrappers, use [`purrfec-bobcat`](../bobcat/README.md).

## Native build modes (`build.rs`)

| Configuration | Behavior |
| --- | --- |
| Source checkout / bundled `_csrc` | Parses `CMakeLists.txt`, `cmake/BobcatISA.cmake`, `src/fec/simd.cmake`, and `src/soft_decision/*/simd.cmake` to compile each SIMD translation unit with strict ISA isolation (`-fno-exceptions -fno-rtti -fno-lto`). |
| `BOBCAT_LIB_DIR` set | Links against prebuilt `libbobcat` (and `libbobcat_soft_decision` when `soft-decision` is enabled) in `BOBCAT_LIB_DIR`. Set `BOBCAT_STATIC=1` to require static archives (`libbobcat_static.a` / `libbobcat_soft_decision_static.a`). |

## Calling the C ABI

Use 64-byte-aligned storage for scratch, plans and session state. Keep borrowed buffers alive and disjoint throughout each call. A callback must return normally across the C boundary.

The bit API packs the low bit first and uses signed Q4 readings. The companion packs chronological bits high bit first and uses base-two Q3 or Q8 readings. Check decoder status before reading outputs and inspect `accepted` separately for standalone `bobcat_verify`.
