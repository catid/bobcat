# Bobcat C bindings for Rust

`purrfec-bobcat-sys` exposes the 67 functions of [Bobcat](https://github.com/catid/bobcat)'s [C interface](../../../include/bobcat/bobcat.h), together with constants and `repr(C)` records.

For owned buffers and checked slice lengths, use [`purrfec-bobcat`](https://crates.io/crates/purrfec-bobcat). The [safe Rust example](../bobcat/README.md) shows the difference.

## How do I initialize a context?

`bobcat_context_init` is a Rust helper. It calls the exported `bobcat_context_init_abi` with `BOBCAT_ABI_VERSION`. Check the status before using the selected instruction set.

```rust
use purrfec_bobcat_sys as sys;

fn main() {
    let mut ctx = sys::bobcat_context_t::default();
    // SAFETY: ctx is an exclusive, writable record for the duration of this call.
    let status = unsafe { sys::bobcat_context_init(&mut ctx, sys::BOBCAT_ISA_AUTO, 0) };
    assert_eq!(status, sys::BOBCAT_OK);
    assert_ne!(ctx.active_isa, sys::BOBCAT_ISA_AUTO);
}
```

The [raw declarations](src/lib.rs) check record layout at compile time. The caller must still provide valid pointers and counts, manage lifetimes and keep writable regions disjoint. A `Vec<u8>` alone offers no guarantee of 64-byte alignment.

## Where does the native code come from?

| Configuration | [Build script](build.rs) behavior |
| --- | --- |
| Source checkout | Reads the source and ISA lists from `CMakeLists.txt` and `cmake/BobcatISA.cmake`, then invokes a C++20 compiler and archiver directly. |
| Bundled source | Prefers the staged `_csrc` directory, then `csrc`, before looking for a repository root. |
| `BOBCAT_LIB_DIR` set | Looks for a target-specific shared library or import library in that directory. Set `BOBCAT_STATIC=1` as well to use the static archive. |

For example, from `bindings/rust` on Linux, with `libbobcat_static.a` in the root build directory, run

```sh
BOBCAT_LIB_DIR="$(cd ../../build && pwd)" BOBCAT_STATIC=1 \
  cargo test --offline --workspace --release
```

For shared linking, leave `BOBCAT_STATIC` unset and make `libbobcat.so` visible to the runtime loader. The build script links a C probe against `bobcat_context_init_abi`.

This checks that the chosen artifact provides the symbol. Use the matching header and library for the rest of the interface too.

MSVC targets require a prebuilt library. For cross-compilation, supply a compiler and archiver for the target, for example via `TARGET_CXX` and `TARGET_AR`. See the [workspace instructions](../README.md) for testing and packaging.

## What must stay alive during a call?

Keep input and reference arrays, policies, reports and native scratch valid until the function returns. Retain plan storage while using its opaque handle, and keep persistent HF state separate from scratch. Give concurrent calls independent mutable memory.

A failed decode leaves the normal outputs untouched. Only consume them after `BOBCAT_OK`.

When available, read rejection diagnostics from scratch before reusing it. The [usage guide](../../../docs/USAGE.md) gives exact packing, alignment and count rules.
