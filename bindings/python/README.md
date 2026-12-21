# Bobcat Python Bindings (`bobcat-fec`)

Self-contained Python bindings for `catid/bobcat` (`BOBCAT_1.0`, all 60 C99 ABI exports, 28 public record structures, two opaque handles, and eight ISA selectors) with steady-state zero-heap-allocation `*_into` / `try_*_into` hot-path trampolines.

## Architecture

- **`_libbobcat.so` / `_libbobcat.dylib` / `_libbobcat.dll`:** Built directly from the root `CMakeLists.txt` object graph via `build_native.py` with per-TU SIMD isolation (`-fno-exceptions -fno-rtti -fno-lto`) and the exact 60-symbol `BOBCAT_1.0` ELF version script.
- **`_libbobcat_ext`:** Pure-C11 general-register baseline CPython extension (`0` XMM/YMM/ZMM instructions) providing `METH_FASTCALL` steady-state zero-heap-allocation `*_into` / `try_*_into` hot-path trampolines when called with a preallocated `Workspace` and caller-supplied buffers/result records (`0 B` current / `0 B` peak in `tracemalloc`, `0` C heap allocations; convenience methods such as `encode` / `decode` / `decode_soft` allocate returned Python `bytes` and temporary workspaces when omitted), GIL release around native calls, `os.fork()` child-side lock recovery and cross-PID handle invalidation, cross-platform reader-writer locks for shared `Context` and `Plan` concurrency against `close()`, and 64-byte-aligned mutex-serialized `Workspace` arenas (including `soft_diag` / `hard_diag` inspection).
- **`bobcat` package:** Safe Pythonic wrappers for `Context` (`quantize`, `verify`, `llr_accumulate`, `llr_finalize_i8`), `Plan` & `Geometry` (immutable precompiled codec plans), `Workspace`, `ChannelModel`, `VerifyPolicy` (defensively snapshotted on codec/plan construction), `VerifyResult`, `HardResult`, `SoftResult` (`Result`), `ShortLook`, `ShortBatchResult`, `Rs1b` (incl. `GRAY_CHASE2`), `GolayShort` (all 10 profiles incl. 1- or 2-copy QR headers, `TC63_IGNORE_FILLER`, single-frame & multi-look `decode_batch`), `QrHeader`, `ViterbiWava` (unified incl. `CCSDS_RS`), `Mlse`, `Osd` (incl. `OsdFlag.DMIN_TAIL`), `LdpcHf`, `VaraHf` (session-pinned policy & mode-aware eBCH/WAVA control defaults), `Adsb`, `Ble`, and `Rfid`.

## Build & Verify

From the repository root:

```bash
cd bindings/python
python3 -B setup.py build_ext --inplace
python3 -B -m pytest -v
python3 -B demo.py
```
