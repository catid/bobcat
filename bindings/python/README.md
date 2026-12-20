# Bobcat Python Bindings (`bobcat-fec`)

Self-contained, zero-hot-allocation Python bindings for `catid/bobcat` (`BOBCAT_1.0`, all 56 C99 ABI exports).

## Architecture

- **`_libbobcat.so`:** Built directly from the root `CMakeLists.txt` object graph via `build_native.py` with per-TU SIMD isolation (`-fno-exceptions -fno-rtti -fno-lto`) and the exact 56-symbol `BOBCAT_1.0` ELF version script.
- **`_libbobcat_ext`:** Pure-C11 general-register baseline CPython extension (`0` XMM/YMM/ZMM instructions) providing `METH_FASTCALL` zero-heap-allocation hot-path trampolines (`0 B` current / `0 B` peak in `tracemalloc`), GIL release around native calls, `pthread_rwlock_t` shared `Context` concurrency against `close()`, and 64-byte-aligned mutex-serialized `Workspace` arenas.
- **`bobcat` package:** Safe Pythonic wrappers for `Context` (including `llr_accumulate` and `llr_finalize_i8`), `Workspace`, `VerifyPolicy`, `VerifyResult`, `Result`, `ShortLook`, `ShortBatchResult`, `Rs1b`, `QrHeader` (`encode` & `decode_soft`), `GolayShort` (all 10 profiles, single-frame & multi-look `decode_batch`), `ViterbiWava`, `Mlse`, `Osd`, and M3 surfaces (`LdpcHf`, `VaraHf`, `Adsb`, `Ble`, `Rfid`). Both `bobcat.codec` and `bobcat._ffi` require the compiled `_libbobcat_ext` CPython extension (`bobcat._ffi` additionally binds direct `ctypes` prototypes for all 56 `BOBCAT_1.0` symbols on `_libbobcat.so` for FFI parity testing).

## Build & Verify

```bash
cd bindings/python
python3 -B setup.py build_ext --inplace
python3 -B -m pytest -v
python3 -B demo.py
```
