# Bobcat Python Bindings (`bobcat-fec`)

Self-contained, zero-hot-allocation Python bindings for `catid/bobcat` (`BOBCAT_1.0`, all 50 C99 ABI exports).

## Architecture

- **`_libbobcat.so`:** Built directly from the root `CMakeLists.txt` object graph via `build_native.py` with per-TU SIMD isolation (`-fno-exceptions -fno-rtti -fno-lto`) and the exact 50-symbol `BOBCAT_1.0` ELF version script.
- **`_libbobcat_ext`:** Pure-C11 general-register baseline CPython extension (`0` XMM/YMM/ZMM instructions) providing `METH_FASTCALL` zero-heap-allocation hot-path trampolines (`0 B` current / `0 B` peak in `tracemalloc`), GIL release around native calls, `pthread_rwlock_t` shared `Context` concurrency against `close()`, and 64-byte-aligned mutex-serialized `Workspace` arenas.
- **`bobcat` package:** Safe Pythonic wrappers for `Context`, `Workspace`, `VerifyPolicy`, `VerifyResult`, `Result`, `Rs1b`, `QrHeader`, `GolayShort`, `ViterbiWava`, `Mlse`, `Osd`, and M3 surfaces (`LdpcHf`, `VaraHf`, `Adsb`, `Ble`, `Rfid`).

## Build & Verify

```bash
cd bindings/python
python3 -B setup.py build_ext --inplace
python3 -B -m pytest -v
python3 -B demo.py
```
