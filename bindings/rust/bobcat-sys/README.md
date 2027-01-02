# purrfec-bobcat-sys · C99 bindings for Bobcat 2.0.0

This crate exposes native records, constants, callbacks and unsafe functions. For checked Rust slices and owned workspace use [purrfec-bobcat](../bobcat/README.md).

| C header | Rust feature | Native functions |
| --- | --- | ---: |
| [bobcat.h](../../../include/bobcat/bobcat.h) | Always built | [26](../../../abi/exports.txt) |
| [soft_decision.h](../../../include/bobcat/soft_decision.h) | `soft-decision`, enabled by default | [67](../../../abi/soft_decision_exports.txt) |

## Check the core at startup

```rust
use purrfec_bobcat_sys as ffi;

fn main() {
    // These queries take no pointers and retain no caller state.
    unsafe {
        assert_eq!(ffi::bobcat_abi_version(), ffi::BOBCAT_ABI_VERSION);
        assert_eq!(ffi::bobcat_workspace_alignment(), 64);
        assert!(ffi::bobcat_params_valid(24, 12));
        assert_ne!(ffi::bobcat_wire_fingerprint(24, 12), 0);
    }
}
```

The two libraries share the ABI constant `0x00020000`. With the standards feature enabled, `bobcat_sd_abi_version()` also returns this value. Use `bobcat_fec_plan_init` to prepare bit frames. The `bobcat_plan_init` symbol prepares a standards plan.

## Use a native build

[build.rs](build.rs) can compile from the checkout or the package’s `_csrc` directory. It reads the CMake source lists and per-ISA settings directly. Use a C++20 compiler and a Rust toolchain supporting `offset_of!`.

Set `BOBCAT_LIB_DIR` to the directory containing matching prebuilt libraries to skip native compilation. This path is required for MSVC. Set `BOBCAT_STATIC=1` to select static archives. For example, from `bindings/rust` substitute your absolute Linux CMake build path and run

```sh
BOBCAT_LIB_DIR=/absolute/path/to/build BOBCAT_STATIC=1 \
  cargo test --offline -p purrfec-bobcat-sys
```

The default feature set needs both `libbobcat_static.a` and `libbobcat_soft_decision_static.a` for this example. Use `--no-default-features` for just the core. For dynamic linking ensure the system loader finds the same libraries the build script checked.

## Maintain the C contracts

- Size and align storage using the native queries. A byte vector alone does not guarantee 64-byte alignment. Keep plan and session storage at a fixed address until all borrows end.
- Keep writable ranges disjoint and supply one scratch region per active call. Callbacks must return normally across the C boundary. Copy a candidate before retaining it.
- [Bit frames](../../../docs/USAGE.md) use low-bit-first packing. `bobcat_decode_soft_q8_with_plan` requires naturally aligned `i16` input. A failed decode leaves the message untouched.
- [Standard formats](../../../docs/SOFT_DECISION.md) use high-bit-first chronological bits and base-two likelihoods. Pass record counts, byte counts and sample counts in their declared units. Check `accepted` separately after a successful standalone `bobcat_verify`.
