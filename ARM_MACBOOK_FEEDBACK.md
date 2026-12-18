# Apple Silicon (`arm/macbook`) Improvements, Benchmarks & Handoff Feedback

This document records the Apple Silicon audit, Darwin/ARM64 fixes, ARMv8.0-A NEON kernel and algorithmic optimizations, dual-machine verification results, dead ends avoided, and prioritized next-stage roadmap for **Bobcat** (`arm/macbook`, branched from `main` @ `fbe4c9c`, Commit 1 `e81e0d0`).

---

## 1. Hardware, OS, Toolchain & Runtime SIMD/ISA Dispatch

### 1.1 Tested Machines

| Property | Local Machine (Apple M5 Max) | Remote `scenefit` (Apple M4 Max) |
|---|---|---|
| Hardware | MacBook Pro (`Mac17,6`), 18 cores (`6 Super + 12 Performance`), 128 GB RAM, 128 B cache line | Mac Studio (`Mac16,9`), 16 cores (`12P + 4E`), 64 GB RAM, 128 B cache line |
| OS / Kernel | macOS 27.2.1 (`26B131`), `Darwin 27.2.0 RELEASE_ARM64_T6050 arm64` | macOS 26.5.2 (`25F84`), `Darwin 25.5.0 RELEASE_ARM64_T6041 arm64` |
| Compiler / Build | Apple Clang 21.0.0 (`clang-2100.1.1.101`), CMake 4.2.3, Ninja 1.13.2 (`Release`, `-j4`) | Apple Clang 21.0.0 (`clang-2100.1.1.101`), CMake 4.5.1, Ninja 1.13.2 (`Release`, `-j4`) |
| Bindings Toolchain | Rust 1.95.0, Go 1.27.1 (`darwin/arm64`), Python 3.12.9 | Python 3.9.6 & Python 3.11.15 (`cargo`/`go` not installed on host) |
| Detected Hardware ISA (`sysctl hw.optional`) | `AdvSIMD`, `FEAT_PMULL`, `FEAT_AES`, `FEAT_SHA3` (`EOR3`/`BCAX`), `FEAT_DotProd`, `FEAT_I8MM`, `FEAT_FP16`, `FEAT_BF16`/`EBF16`, `FEAT_LSE`/`LSE2`, `FEAT_SME` + `FEAT_SME2` + `FEAT_SME2p1` (`sme_max_svl_b=64`) | `AdvSIMD`, `FEAT_PMULL`, `FEAT_AES`, `FEAT_SHA3` (`EOR3`/`BCAX`), `FEAT_DotProd`, `FEAT_I8MM`, `FEAT_FP16`, `FEAT_BF16`, `FEAT_LSE`/`LSE2`, `FEAT_SME` + `FEAT_SME2` |

### 1.2 Verified Runtime SIMD/ISA Dispatch & Object Isolation

- **Active Runtime Selector:** `BOBCAT_ISA_AUTO` resolves via `compute_isa_bitmask()` and `detect_best_isa()` (`src/core/dispatch.cpp`) to `BOBCAT_ISA_NEON` (`7`) on **both** Apple M5 Max and Apple M4 Max (`test_dispatch`: `best=NEON`; all `135` latency benchmark rows per run report `selector=Auto, active=NEON`).
- **Zero Scalar Fallback in Dispatch:** `tests/test_dispatch.cpp` now verifies all **`40 / 40`** function pointers in every active non-scalar `KernelTable` (`core/verify` 2, `rs1b` 9, `golay` 3, `viterbi` 7, `osd` 3, `ldpc` 8, `vara_hf` 4, `wireless` 4) resolve to dedicated NEON entry points rather than `Scalar`. *(Note: inside a few NEON entry points, specific irregular helpers or short tails still call scalar subroutines—see Section 5.1 for remaining vectorization targets.)*
- **Strict Per-TU ISA Isolation:**
  - `48` core/Scalar production objects compile with `-mcpu=generic -march=armv8-a+nosimd+nocrypto -mgeneral-regs-only -mno-outline-atomics`.
  - `8` NEON leaf objects compile with `-mcpu=generic -march=armv8-a+simd+nocrypto -mno-outline-atomics`.
  - `0` baseline SIMD leaks, `0` higher-tier instruction leaks (`ldapr`, `eor3`, `pmull.1q`, `sdot`, `smmla`, FP16), `0` Q-register stack spills, `0` imported heap/VM symbols in `libbobcat.dylib`, and `50 / 50` Mach-O public C99 exports verified on both machines.

---

## 2. Commit 1 (`e81e0d0`) Fixes, Optimizations & Verification Summary

### 2.1 Darwin / ARM64 Bugs & Tooling Gaps Fixed

1. **High-Severity Apple Clang Host-CPU ISA Leak (`cmake/BobcatISA.cmake`, `bindings/rust/bobcat-sys/build.rs`):** Without `-mcpu=generic`, Apple Clang retained features from its default Apple CPU target even when `-march=armv8-a+...` was passed, silently emitting `ldapr` (LSE/RCPC), `eor3.16b` (`FEAT_SHA3`), and half-precision instructions into baseline and `neon_v80` objects. Prepending `-mcpu=generic` restores true portable ARMv8.0-A codegen.
2. **Darwin Thread QoS, Warmup & Headers (`tests/{ldpc,vara_hf,viterbi,wireless}/perf_smoke.cpp`, `tests/viterbi/reference.cpp`, `bindings/python/build_native.py`):** Guarded Linux `<sched.h>` / `cpu_set_t` affinity calls, added Darwin `QOS_CLASS_USER_INITIATED` plus a 20 ms steady-state frequency ramp warmup in `ldpc` and `vara_hf` smoke tests (without changing measured loops or pass ceilings), fixed missing `<climits>` and `getenv` declarations under Apple Clang 21, and taught `bindings/python/build_native.py` to honor `CMAKE_BUILD_PARALLEL_LEVEL`.
3. **Mach-O Verification Support (`scripts/{audit_isa,verify_patent_clean,verify_perf_gates}.py`):** Added thin `arm64` Mach-O object, `.dylib`, archive, 50-symbol export table, per-symbol linked-executable disassembly, and raw/demangled patent symbol+string auditing while preserving all Linux ELF code paths (verified with a negative scratch-dylib test injecting baseline SIMD and a Q-register stack spill).

### 2.2 ARMv8.0-A NEON & Algorithmic Optimizations Landed

1. **Reed–Solomon Base-AdvSIMD Byte Polynomial Multiply (`src/rs1b/rs1b_kernels_neon_v80.cpp`):** Replaced the 8-iteration shift-and-conditional-XOR loop in `mul_var` with `vmull_p8` and `vmull_high_p8` (16 parallel polynomial byte products in base ARMv8.0-A `+simd+nocrypto`), `vuzp1q_u8`/`vuzp2q_u8` low/high byte separation, and split-nibble LUT reduction modulo `0x11B` ($`x^8 = x^4 + x^3 + x + 1`$). Verified exhaustively across all `65,536` byte pairs (**2.60–3.26x** faster single-word RS, **1.51–2.49x** faster batch/soft RS).
2. **LDPC Degree-6 & Degree-7 Check-Node NEON Specialization (`src/ldpc/ldpc_kernels_neon_v80.cpp`):** Added `bp_short_row<6>` and `bp_short_row<7>` gathering exact variable totals and edge bytes into 8 lanes (padding unused lanes with `+0xFF`), computing extrinsics and exact exclusion minima via partner, opposite-pair, and opposite-half `vmin` reductions (preserving equal-minima multiplicity), and writing back without padded-row overreads (**3.01–3.19x** faster 25-sweep FT8 BP kernel; **1.53–1.84x** faster public FT8 BP25 & FT8 BP+OSD2; **1.41–1.47x** faster LDPC DATAC0 OSD2).
3. **VARA HF 8-Pair Spill-Free WAVA Butterfly & Exact Constant-Translation Survivor Reuse (`src/vara_hf/vara_kernels_neon_v80.cpp`, `src/vara_hf/engine.cpp`):** Vectorized `wava_k9_step_256_neon` to process 8 predecessor pairs per step with compile-time complementary branch permutations and zero Q-register spills. Added an exact invariant check after pass 2: when $`M_2(s) = M_1(s) + \Delta`$ holds for every state $`s \in \{0..255\}`$, uniform additive translation preserves every strict butterfly comparison and tie across the 64 steps, allowing passes 3 and 4 to reuse pass-2 survivor and origin arrays stored in mutually exclusive `ebch_byte_lut` scratch while still executing all 4 logical tracebacks, trial accounting, deduplication, wire re-encoding, and `bobcat_verify`. Verified byte-identical across `16,384` randomized/adversarial control cases (**2.89–2.93x** faster VARA control WAVA).
4. **VARA HF QRN 9-Pilot Sorting-Network Median & Saturation Short-Circuit (`src/vara_hf/engine.cpp`, `src/vara_hf/vara_kernels_neon_v80.cpp`):** Replaced general 9-element pilot median sorting with three sorted triples + exact 5th-order-statistic selection, and added a conservative Q24 vector inequality bypassing division/rounding when every lane in a full vector block provably saturates (**3.21–3.22x** faster NEON QRN, **1.24–1.28x** faster Scalar QRN).
5. **Viterbi 4-Pair Deinterleaved Branch Costs & Unit-Q16 LLR Normalizer (`src/viterbi/viterbi_kernels_neon_v80.cpp`, `src/verify/kernels/neon_v80.inl`):** Vectorized 4 LLR pairs per iteration via deinterleaved loads, widened negation $`z = \max(-a, 0) + \max(-b, 0)`$, and interleaved stores `(z, z+b, z+a, z+a+b)` (**1.72–2.10x** faster), plus an exact clamp-and-shift identity path for unit Q16 scale `65536` (**9.28–12.38x** faster isolated normalizer, **1.07–1.09x** faster public 64-candidate verify).

### 2.3 Verification Summary (Both Machines)

| Gate / Suite | M5 Max | `scenefit` M4 Max | Details |
|---|---|---|---|
| `ctest --test-dir build --output-on-failure -j4` | **48 / 48 PASS** | **48 / 48 PASS** | Resolved baseline FT8 BP (`23.05/38.34 us -> 7.73/8.06 us <= 18.90 us`) & VARA WAVA (`18.27/19.81 us -> 6.47/6.47 us <= 10.50 us`) failures |
| ASan + UBSan test subset | **12 / 12 PASS** | — | Zero memory-safety or UB findings |
| `scripts/audit_isa.py --build-dir build --hooks-off --require-shared --check-linked-elfs` | **PASS** | **PASS** | `56` objects, `0` leaks, `0` Q spills, `.su <= 12,288 B`, `50/50` Mach-O exports, `46` linked binaries |
| `scripts/verify_patent_clean.py --source-dir . --build-dir build --require-elf` | **PASS** | **PASS** | `327+` source/doc files, `156` binaries/archives, `0` leaks |
| `scripts/verify_perf_gates.py --check-source . --build-dir build --self-test` | **PASS** | **PASS** | `38/38` self-tests, Spec Anchor verbatim, `40/40` `KernelTable` slots, pooled 5% CSV gate PASS |
| `scripts/verify_github_math.py` | **PASS** | — | `746+` expressions, `local=0, gfm=0, mathjax_tex=0` |
| Rust (`cargo test --offline -j4`) | **PASS** | N/A | `6/6` integration + `1/1` zero-alloc |
| Go (`go test -count=1 -p 4 ./...`) | **PASS** | N/A | Full CGO wrapper suite |
| Python (`bindings/python`, packaged + `BOBCAT_LIB_PATH`) | **23 / 23 PASS** | **23 / 23 PASS** | Verified against both `_libbobcat.dylib` and `build/libbobcat.dylib` |

---

## 3. Before vs. After Locked Benchmark Results (M5 Max & M4 Max)

All benchmarks ran under `/tmp/purrfec_bench.lock` (`./build/bench/bench_bobcat --smoke --host m5|m4`), pooling **3 baseline runs + 3 optimized runs** (`15` warm timed blocks per public API cell; `B64` reported in `ns/word`; quality `103,050` frames, `96,000` no-signal trials with `0` false accepts, and `2,304` golden cases matched byte-for-byte).

### 3.1 Complete 27-Cell Public API Latency Matrix (`ns/job`, `Auto` = `NEON`)

| Public Workload | M5 Before | M5 After | M5 Speedup | M4 Before | M4 After | M4 Speedup |
|---|---:|---:|---:|---:|---:|---:|
| Quantize 128 Q12->Q8 | 45.16 | 44.06 | 1.025x | 48.70 | 47.81 | 1.019x |
| Verify 64 candidates | 236.88 | 220.90 | 1.072x | 288.33 | 264.44 | 1.090x |
| RS QR(26,19) B1 | 692.33 | 259.50 | **2.668x** | 716.33 | 275.50 | **2.600x** |
| RS QR(26,19) B64 | 82.44 | 43.24 | **1.907x** | 80.61 | 46.57 | **1.731x** |
| RS QR(44,28) B1 | 1,348.17 | 455.00 | **2.963x** | 1,289.25 | 440.33 | **2.928x** |
| RS QR(44,28) B64 | 321.21 | 152.98 | **2.100x** | 306.79 | 161.40 | **1.901x** |
| RS DM(60,36) B1 | 2,308.17 | 716.92 | **3.220x** | 2,064.58 | 690.17 | **2.991x** |
| RS DM(60,36) B64 | 652.63 | 315.98 | **2.065x** | 644.72 | 328.68 | **1.962x** |
| RS CimbAR(155,125) B1 | 5,322.17 | 1,634.58 | **3.256x** | 4,996.50 | 1,616.08 | **3.092x** |
| RS CimbAR(155,125) B64 | 1,397.01 | 874.52 | **1.597x** | 1,372.02 | 907.77 | **1.511x** |
| RS soft QR(44,28) | 17,929.87 | 7,210.07 | **2.487x** | 17,594.79 | 8,025.69 | **2.192x** |
| QR header format, two copies | 606.81 | 598.05 | 1.015x | 579.10 | 595.21 | 0.973x |
| Golay M17 soft ML | 1,800.00 | 1,750.16 | 1.028x | 1,842.60 | 1,894.22 | 0.973x |
| Viterbi K7 1024 L1 | 27,026.56 | 24,901.04 | 1.085x | 26,404.69 | 26,820.83 | 0.984x |
| WAVA K9 64 four-pass | 13,133.67 | 13,102.43 | 1.002x | 14,144.09 | 14,294.79 | 0.989x |
| MLSE FM0 128 | 1,490.00 | 1,199.44 | **1.242x** | 1,398.06 | 1,261.80 | **1.108x** |
| OSD eBCH128 order 2 | 13,864.17 | 13,792.08 | 1.005x | 14,684.59 | 15,055.83 | 0.975x |
| OSD eBCH128 order 3 | 113,236.08 | 114,284.67 | 0.991x | 118,132.00 | 121,434.00 | 0.973x |
| FT8 BP25 | 1,889.06 | 1,186.97 | **1.591x** | 1,997.92 | 1,305.21 | **1.531x** |
| FT8 OSD2 | 2,879.17 | 1,563.90 | **1.841x** | 3,025.00 | 1,693.03 | **1.787x** |
| LDPC TC128 OSD3 | 1,843.75 | 1,729.17 | 1.066x | 1,972.17 | 1,930.58 | 1.022x |
| LDPC DATAC0 OSD2 | 4,406.25 | 2,993.75 | **1.472x** | 4,618.75 | 3,268.75 | **1.413x** |
| VARA QRN 16x32 | 422.78 | 131.39 | **3.218x** | 454.03 | 141.39 | **3.211x** |
| VARA IR K512 2RV | 65,181.25 | 62,164.60 | 1.049x | 64,400.00 | 66,395.80 | 0.970x |
| BLE S2 128 L8 | 3,766.68 | 3,390.62 | 1.111x | 3,752.10 | 3,654.18 | 1.027x |
| RFID EPC FM0 L16 | 8,705.20 | 8,673.98 | 1.004x | 9,208.33 | 9,467.73 | 0.973x |
| ADS-B DF17 repair | 4,442.37 | 4,369.43 | 1.017x | 4,509.72 | 4,678.47 | 0.964x |

### 3.2 Explicit NEON Scaling Cells (`ns/job` — 10/10 Improved on Both Machines)

| Explicit NEON Workload | M5 Before | M5 After | M5 Speedup | M4 Before | M4 After | M4 Speedup |
|---|---:|---:|---:|---:|---:|---:|
| Quantize + verify | 323.68 | 313.68 | 1.032x | 339.24 | 337.92 | 1.004x |
| RS QR(44,28) B64 | 309.21 | 160.47 | **1.927x** | 305.79 | 158.22 | **1.933x** |
| Golay M17 Turyn | 691.17 | 674.83 | 1.024x | 722.08 | 696.33 | 1.037x |
| WAVA K9 64 | 13,465.62 | 13,198.95 | 1.020x | 14,149.48 | 13,938.01 | 1.015x |
| OSD eBCH128 order 2 | 14,027.78 | 13,900.00 | 1.009x | 14,711.80 | 14,668.75 | 1.003x |
| FT8 BP25 | 1,900.34 | 1,282.98 | **1.481x** | 1,944.44 | 1,273.27 | **1.527x** |
| VARA QRN | 423.89 | 130.83 | **3.240x** | 447.50 | 138.33 | **3.235x** |
| VARA IR K512 decode | 63,610.00 | 62,638.36 | 1.016x | 64,713.32 | 64,126.68 | 1.009x |
| BLE S8 128 L8 | 4,233.75 | 3,648.33 | **1.160x** | 4,342.08 | 3,796.25 | **1.144x** |
| ADS-B DF17 repair | 4,408.75 | 4,360.00 | 1.011x | 4,650.42 | 4,619.58 | 1.007x |

### 3.3 Explicit Scalar Control Cells (`ns/job`)

| Explicit Scalar Workload | M5 Before | M5 After | M5 Speedup | M4 Before | M4 After | M4 Speedup |
|---|---:|---:|---:|---:|---:|---:|
| Quantize + verify | 377.15 | 384.93 | 0.980x | 395.97 | 391.18 | 1.012x |
| RS QR(44,28) B64 | 2,209.05 | 2,220.35 | 0.995x | 2,211.46 | 2,209.29 | 1.001x |
| Golay M17 Turyn | 974.42 | 977.50 | 0.997x | 998.83 | 998.33 | 1.001x |
| WAVA K9 64 | 51,934.38 | 52,191.15 | 0.995x | 53,769.28 | 53,691.15 | 1.001x |
| OSD eBCH128 order 2 | 24,934.02 | 25,216.67 | 0.989x | 26,114.58 | 26,123.62 | 1.000x |
| FT8 BP25 | 2,271.53 | 2,202.08 | 1.032x | 2,276.73 | 2,251.73 | 1.011x |
| VARA QRN | 831.67 | 670.27 | **1.241x** | 868.61 | 676.95 | **1.283x** |
| VARA IR K512 decode | 239,958.36 | 241,250.00 | 0.995x | 245,401.64 | 244,980.00 | 1.002x |
| BLE S8 128 L8 | 6,245.42 | 6,274.17 | 0.995x | 6,564.17 | 6,488.75 | 1.012x |
| ADS-B DF17 repair | 4,608.34 | 4,529.58 | 1.017x | 4,803.75 | 4,858.75 | 0.989x |

### 3.4 Isolated Kernel Measurements (Alternating Pre/Post Static Libraries)

| Isolated Kernel | M5 Before | M5 After | M5 Speedup | M4 Before | M4 After | M4 Speedup |
|---|---:|---:|---:|---:|---:|---:|
| Unit-scale 128 signed 8-bit LLRs | 66.482 ns | 5.370 ns | **12.380x** | 67.208 ns | 5.620 ns | **11.959x** |
| Unit-scale 128 signed 16-bit LLRs | 52.696 ns | 5.509 ns | **9.565x** | 54.478 ns | 5.868 ns | **9.284x** |
| FT8 full 25-sweep BP kernel | 23.30 us | 7.73 us | **3.014x** | 25.69 us | 8.06 us | **3.187x** |
| VARA HF control WAVA | 18.94 us | 6.47 us | **2.927x** | 18.68 us | 6.47 us | **2.887x** |
| Viterbi 1,024 branch-cost steps | 640.528 ns | 304.583 ns | **2.103x** | 654.889 ns | 380.958 ns | **1.719x** |

---

## 4. What Was Tested & Reverted / Pitfalls for the Next Swarm to Avoid

1. **Butterfly-Only VARA HF Control WAVA Optimization Was Insufficient:** Vectorizing `wava_k9_step_256_neon` alone reduced VARA control WAVA from `~18.3 us` to `10.60 us`, which still missed the `7.0 * 1.5 = 10.50 us` smoke ceiling (`10.60 > 10.50 us`). Only combining the 8-pair spill-free butterfly with the exact pass-2 constant-translation survivor reuse ($`M_2(s) = M_1(s) + \Delta`$ across all 256 states) brought it down to **`6.47 us`** (below even the `7.0 us` nominal ceiling on both M5 Max and M4 Max).
2. **Q-Register Live-Range Spill Trap in WAVA & LDPC Hot Loops:** Wider unrolling in `vara_kernels_neon_v80.cpp` and `ldpc_kernels_neon_v80.cpp` easily exceeds 32 live 128-bit registers under Apple Clang 21 `-O3`, causing `stp/ldp qN, qM, [sp, ...]` spills that fail `scripts/audit_isa.py`. Keep inner-loop live ranges compact (8 predecessor pairs in WAVA, 8-lane short-row register blocking in LDPC) and always run `audit_isa.py --build-dir build --check-linked-elfs` immediately after any kernel edit.
3. **Never Omit `-mcpu=generic` or Add Higher-Tier Flags to `neon_v80` TUs:** Adding `+crypto`, `+sha3`, `+dotprod`, or `+i8mm` directly to `neon_v80` objects—or dropping `-mcpu=generic` on Darwin Clang—breaks portable ARMv8.0-A (`Raspberry Pi 5` / generic `aarch64`) guarantees and fails `audit_isa.py`. Similarly, do **not** add a 9th public `bobcat_isa_t` enum value: `AGENTS.md` and `scripts/verify_perf_gates.py` hard-pin the 8 public selectors and 50 C99 exports. Any higher-tier Apple Silicon kernels must sub-dispatch *internally* within the `BOBCAT_ISA_NEON` context!
4. **Darwin Single-Run Microbenchmark Jitter (`< 300 ns` cells):** On macOS (no hard `sched_setaffinity` core pinning; hybrid Super/P + E topologies on M5 Max and P + E on M4 Max), single-run 5-block medians of sub-300 ns cells such as `A_verify_64cand_cell` can swing by `~5–8%` if scheduled before P-core frequency ramp or across core clusters (`277.01 -> 296.74 ns` in one single M4 pass, then `288.33 -> 264.44 ns` across pooled 15-block runs). Always request `QOS_CLASS_USER_INITIATED` (or `USER_INTERACTIVE`), run `>= 20 ms` warmup, and pool `>= 3` interleaved runs before judging sub-microsecond regressions.
5. **Do Not Overwrite `results/*.csv` or `docs/charts/*.png` with Darwin Runs:** Those certified artifacts are pinned to an idle core-pinned AMD Ryzen Threadripper 9980X (`AVX512_GFNI`), and Darwin `bench_bobcat` reports Mach timer ticks rather than true CPU cycles with placeholder CPU/temp/migration columns.
6. **GitHub Backtick Math Escaping (`$`...`$`):** Inside GitHub backtick-protected math spans `` $`...`$ ``, write single backslashes (`\max`, `\cdot`), never double backslashes (`\\max`), which MathJax interprets as a line break `\\` followed by literal text even though TeX syntax checks pass.

---

## 5. Prioritized Algorithmic & Apple Silicon Roadmap

### Priority 1 — Remaining Base ARMv8.0-A NEON Vectorization (Zero New ISA Requirements)

Several `BOBCAT_ISA_NEON` kernel-table entries still call scalar subroutines internally and offer immediate portable wins on Apple Silicon and Raspberry Pi 5 alike:

- **Reed–Solomon (`src/rs1b/`):** Single-word RS(155,125) is now `1.63 us` on M5 / `1.62 us` on M4 (down from `5.32 / 5.00 us`), leaving ~8x headroom toward the `200 ns` GFNI x86 floor. Interleave 2–4 syndrome accumulators to break serial Horner dependency chains, vectorize Chien evaluation and Forney magnitude denominator products with the new `vmull_p8` kernel, and test `vqtbl2q_u8`/`vqtbl4q_u8` 32B/64B register LUTs for basis conversions and small-table reciprocals.
- **Viterbi / Line-Code & General WAVA (`src/viterbi/viterbi_kernels_neon_v80.cpp:317,377`):** Vectorize the remaining scalar line-code ACS helper, bit-pack survivor decisions to cut memory traffic during 1,024-step K=7 traceback, and evaluate whether the exact pass-2 constant-translation survivor reuse theorem ($`M_2(s) = M_1(s) + \Delta`$) also triggers frequently in general `WAVA K9 64` profiles (`src/viterbi/`).
- **LDPC Higher-Degree Rows & OSD Preprocessing (`src/ldpc/ldpc_kernels_neon_v80.cpp:541`):** Extend `bp_short_row` register-blocked exclusion-minimum kernels to the next most frequent check degrees in `TC128`, `DATAC0`, and `VARA IR K512`, fuse hard-decision syndrome checks into the variable writeback pass, and vectorize the remaining scalar OSD bit-packing / preprocessing helpers.
- **Golay ACS Bridge (`src/golay/kernels/neon_v80.inl:222`):** Vectorize the scalar ACS bridge path in Turyn Golay soft ML decoding (`1.75 us` M5 / `1.89 us` M4).

### Priority 2 — Internal Apple Silicon Feature Sub-Dispatch TUs (Preserving 8 Public Selectors)

Keep `BOBCAT_ISA_NEON` (`7`) as the public selector, and allow `src/core/dispatch.cpp` to overlay optional isolated ARM64 leaf TUs when `sysctlbyname` confirms hardware support (updating `cmake/BobcatISA.cmake`, `bindings/rust/bobcat-sys/build.rs`, `scripts/audit_isa.py` per-TU tier rules, and `test_cross_isa` sub-tier testing):

| Apple Silicon Feature (`sysctlbyname`) | Target TUs / Workloads | Expected Mechanism & Guardrail |
|---|---|---|
| `hw.optional.arm.FEAT_SHA3` (`EOR3`, `BCAX`) | OSD eBCH128 order-2/3 (`13.8 / 114 us`), Golay, QR-H GF(2) elimination & syndrome XOR | `veor3q_u64` fuses 2-instruction 3-way XOR chains into 1 instruction; `vbslq`/`bcax` accelerates masked row elimination in order-3 OSD (`114 us` is currently Bobcat's largest single-call latency) |
| `hw.optional.arm.FEAT_PMULL` (`pmull_p64`) | Wide polynomial syndromes, CRC folding, batched GF reductions | Benchmark packing + 64-bit carryless multiply + fold overhead directly against the existing 16-way `vmull_p8` kernel |
| `hw.optional.arm.FEAT_DotProd` / `FEAT_I8MM` (`sdot`, `smmla`) | Golay candidate correlation, OSD order-2/3 candidate scoring, soft RS correlation | Requires an exact fixed-point proof showing bounded Q8 candidate inner products never overflow or alter `bobcat_verify` scores vs Scalar |

### Priority 3 — `FEAT_SME2` Batched Kernels (M4 Max & M5 Max)

Both M4 Max and M5 Max support `FEAT_SME2` (`sme_max_svl_b=64`, 512-bit streaming SVE vectors + `ZA` matrix array):

- Use `LUTI2` / `LUTI4` multi-vector table lookups for batched `RS B64` GF(256) matrix-vector products and `ZA` outer products for tiled OSD order-3 candidate batch scoring (`> 64` candidates) and multi-frame LDPC batches.
- Gate strictly on batch size so `smstart` / `smstop` streaming-mode entry/exit latency never penalizes single-frame (`B1`) calls, and audit Darwin ABI lazy-save rules around streaming state.

### Priority 4 — 128-Byte Cache-Line Layout & Hybrid Core Awareness

- **Internal 128B Alignment Inside 64B Public Workspaces:** Preserve the public 64-byte caller alignment contract, but internally pad/align hot repeatedly scanned rows (OSD generator matrices, LDPC edge/total arrays, WAVA ping-pong metric buffers) to 128-byte boundaries to avoid split-line loads and false sharing across multi-threaded contexts on Apple Silicon's 128B L1/L2 cache lines.
- **Hybrid Core Pinning / QoS Guidance:** Document `pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0)` for real-time audio/HF modem threads on macOS so short-frame decoders stay on M5 Super/P cores or M4 P cores rather than migrating to E cores.

### Priority 5 — Bayesian `bobcat_verify` & Open Release-Gate (`P0 HOLD`) Items

1. **Invariant-Preserving `bobcat_verify` Acceleration:** Precompute candidate-independent likelihood terms per call, share exact evidence normalization across multi-proposal searches (OSD order-2/3, WAVA, RS soft search), and add conservative mathematical upper-bound pruning that skips full posterior evaluation only when acceptance is provably impossible—preserving bit-exact diagnostics, omitted-mass accounting, and $`H_0`$ commit semantics.
2. **Benchmark Harness Direct False-ACK Accounting (`bench/bench_bobcat.cpp:3658–3659`):** Audit finding—the quality CSV currently derives ACK columns from correct-frame counts and a constant zero; wire direct false-ACK tracking into the quality CSV alongside the dedicated no-signal and VARA HF ACK tests.
3. **Remaining Cross-Platform Release Gates (`P0 HOLD`):** Before cutting a release tag, run the complete Linux GCC/Clang `-O2`/`-O3` matrix, verify ELF `@@BOBCAT_1.0` symbol versioning, run all 6 x86 SIMD tiers (`SSSE3` through `AVX512_GFNI`) on pinned 9980X + NEON on pinned Raspberry Pi 5, execute the full `3,000,000`-trial (`30,000,000` opt-in ADS-B) $`H_0`$ statistical budgets, and run the Lean 4 (`64 / 64` theorem) proof gate.

---

## 6. Intel / x86_64 Follow-Up Findings

A read-only Intel / `x86_64` port audit across Bobcat surfaced the following prioritized items for the next swarm:

1. **P0 — Windows MSVC x64 Build Failure & AVX-512 Flag Hygiene (`src/core/dispatch.cpp:22-43,79-85,133`, `CMakeLists.txt:100-122`, and all 7 `src/*/simd.cmake`):**
   - `src/core/dispatch.cpp:22-43` uses raw GNU inline `__asm__` for `cpuid` and `xgetbv` (needs `#ifdef _MSC_VER` `<intrin.h>` `__cpuidex` / `_xgetbv`) and GNU `__atomic_load_n` / `__atomic_store_n` builtins at `src/core/dispatch.cpp:130-136` (replace with `std::atomic<uint32_t>` or MSVC `<intrin.h>` fences).
   - `CMakeLists.txt:100-122` and `src/{rs1b,golay,viterbi,osd,ldpc,vara_hf,wireless}/simd.cmake` pass GCC/Clang flags (`-march=x86-64 -mavx2`, `-mavx512f -mavx512bw -mavx512vl`, etc.) unconditionally with no MSVC `/arch:AVX2` / `/arch:AVX512` branch (and before enabling MSVC `/arch:AVX2` or `/arch:AVX512`, `src/core/dispatch.cpp:75-85` must also gate `FMA`, `BMI1`, `BMI2`, `F16C`, and `AVX512CD`).
   - On GCC/Clang, the `AVX512` and `AVX512_GFNI` TUs in `CMakeLists.txt:115-122` and `src/*/simd.cmake` omit `-mno-fma -mno-f16c` (unlike `AVX2`/`AVX2_GFNI` at `CMakeLists.txt:105-113`); Clang enables `FMA` and `F16C` implicitly under `-mavx512f` even though `src/core/dispatch.cpp:79-85` does not check `CPUID` `FMA`/`F16C` bits. Also evaluate adding `-mprefer-vector-width=512` on GCC/Clang `AVX512*` TUs so auto-vectorized loops do not default to 256-bit `YMM`.
2. **P1/P2 — Intel `x86_64` macOS Gap in `audit_linked_macho()` (`scripts/audit_isa.py:1624-1653`):**
   - Linux `x86_64` ELF builds are unaffected (`verify_x86_64_linked_elf` at `scripts/audit_isa.py:1656`), and `arm64` macOS Mach-O works cleanly, but `audit_linked_macho()` currently requires `CPU_TYPE_ARM64` (`0x0100000c`) and runs `check_arm64_disassembly_rules`. On an Intel `x86_64` macOS runner (`CPU_TYPE_X86_64 = 0x01000007`), `--check-linked-elfs` would reject the Mach-O header unless `audit_linked_macho()` dispatches `CPU_TYPE_X86_64` to the existing `x86_64` per-symbol ISA rules.
3. **Cross-Platform `arm/macbook` Wins Already Active on Intel `x86_64` (`src/vara_hf/engine.cpp:251-280,393-398,484-542`, `tests/test_dispatch.cpp`):**
   - Both the 9-pilot sorting-network median (`pilot_median` at `src/vara_hf/engine.cpp:251-280`), the `CtrlWorkspace` mutually exclusive union + WAVA pass-2 constant-translation survivor reuse (`src/vara_hf/engine.cpp:393-398,484-542`), and the 40-slot non-scalar `KernelTable` fallback check (`tests/test_dispatch.cpp`) are architecture-independent and directly benefit Intel `x86_64` builds without modification.
4. **P2 — Intel Hybrid P+E Core Scheduling (Alder / Raptor / Arrow Lake on Linux & Windows):**
   - `tests/{ldpc,vara_hf,viterbi,wireless}/perf_smoke.cpp` pin to an arbitrary lower-numbered core on Linux and have no Windows affinity path. On hybrid Intel client CPUs, add `CPUID` leaf `0x1A` / Linux `/sys/devices/cpu_core/cpus` / Windows `GetLogicalProcessorInformationEx` (`EfficiencyClass`) detection so single-core smoke gates and latency harnesses prefer P-cores over Atom E-cores.
5. **P2/P3 — Intel AVX-512 Frequency Licensing vs. `AVX2_GFNI` on Short Frames (`src/core/dispatch.cpp:156-163`):**
   - `detect_best_isa()` currently ranks `BOBCAT_ISA_AVX512` ahead of `BOBCAT_ISA_AVX2_GFNI` (`kOrder` at `src/core/dispatch.cpp:156-163`). While current commercial CPUs with `GFNI` either have `AVX512_GFNI` (Ice Lake+, Zen 4+) or `AVX2_GFNI` only (Alder/Raptor/Arrow Lake), on older Intel Skylake-X / Cascade Lake / Ice Lake servers short `ZMM` bursts on `64 B–4 KB` FEC frames can incur AVX-512 L2 license frequency downclocking—benchmark 256-bit `AVX512VL + GFNI` (`YMM` `vpternlogd` + `vgf2p8affineqb` without `ZMM` transitions) vs full `ZMM` on Intel Xeon servers.
6. **P2/P3 — Untapped `GFNI` (`vgf2p8affineqb`) in Golay & OSD Kernels (`src/golay/golay_kernels_{avx2,avx512}_gfni.cpp`, `src/osd/osd_kernels_{avx2,avx512}_gfni.cpp`):**
   - All four Golay and OSD `*_gfni.cpp` TUs currently use `0` GFNI intrinsics (unlike `rs1b`, `ldpc`, `viterbi`, `vara_hf`, `wireless`, and `verify`). Using `vgf2p8affineqb` (`_mm256_gf2p8affine_epi64_epi8` / `_mm512_gf2p8affine_epi64_epi8`) for 8x8 GF(2) bit-matrix multiplication can directly accelerate Turyn Golay syndrome/coset transforms and OSD order-2/3 systematic generator evaluations on Intel Ice Lake+ / Alder Lake+ and AMD Zen 4+.
