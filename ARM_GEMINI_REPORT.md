# Bobcat (`BOBCAT_1.0`) — Consolidated ARM64 Handoff Report (`arm/gemini` + `arm/macbook`)

This document consolidates the unified ARM64 engineering, cross-platform portability fixes, mathematical invariants, head-to-head benchmarks, caveats/dead-ends, ARM64 roadmap, and Intel / `x86-64` cross-port findings across **both** the Linux Neoverse-V2 swarm (`gemini2` / `gemini1`) and the Apple Silicon M5 Max / M4 Max swarm (`origin/arm/macbook`).

Branch `arm/gemini` uses a clean **two-layer Git layout** directly on `origin/main` (`fbe4c9c8aa69b2ed3a1397b191fa8c9f14fee714`):
- **Layer 1 (`main..arm/gemini~1` == `arm64-opt` @ `f258533d4fae9d919ef0bef3293be5952b4fe705`):** `8` pure verified code, test, build/audit-script, and mathematical-documentation commits (`0` handoff markdown files — ready to fast-forward or cherry-pick directly onto `main` by dropping the tip commit).
- **Layer 2 (`arm/gemini` tip):** Single commit adding only [`ARM_GEMINI_REPORT.md`](ARM_GEMINI_REPORT.md).

---

## 1. Integration Checklist & Carbon Merge-Ready Verdict

### 1.1 Carbon Final-Call Verdict
- **Status for `main` Code Integration (`fbe4c9c8aa69..f258533d4fae`):** **MERGE-READY** (approved by `@bobcat` Carbon driver and `@verifier-g2` Carbon independent verifier, incorporating `astra-6.3` / `gpt-6.3-astra` engineering & 4-way benchmarking and `origin/arm/macbook` `e81e0d0` Apple Silicon engineering).
- **ABI, Spec-Anchor & Safety Invariants Preserved (`100%`):**
  - [`AGENTS.md`](AGENTS.md) Repo Spec Anchor SHA-256 (`scripts/anchor.json`) untouched.
  - Frozen `50 / 50` `@@BOBCAT_1.0` C99 exports (`include/bobcat/bobcat.h`, `src/bobcat.map`, `abi/exports.txt`) and `23 / 23` public struct layouts (`abi/layout.json`) unchanged.
  - Frozen `8` public `bobcat_isa_t` selectors (`AUTO..NEON`) and `40 / 40` live `KernelTable` slots across `8` tables (`scripts/reachability.json`) preserved with `0` scalar-pointer fallbacks in non-scalar tables (`tests/test_dispatch.cpp`).
  - `0` hot-path heap/VM allocations, `0` floating-point wire operations, `0` exceptions/RTTI/LTO, `0` Q-register stack spills across GCC 13.3 & Clang 18.1 (`-O2` and `-O3`), max NEON `.su` stack frame `<= 400 B` (`<= 12,288 B` ceiling), `0` unpinned patent/lookalike tokens across `328` source/doc files and `156` compiled binaries, and `0` bit mismatches between `BOBCAT_ISA_SCALAR` and `BOBCAT_ISA_NEON`.

### 1.2 Unified Code Commit Inventory (`main..arm/gemini~1`)

| # | Commit | Scope | Summary | Verdict |
| :---: | :--- | :--- | :--- | :--- |
| 1 | `0544ce80657e` | Linux AArch64 build, CTest & `scripts/audit_isa.py` | Guard 11 Clang-only `#pragma clang loop` directives under `#if defined(__clang__)` (fixing GCC 13 `-Werror=unknown-pragmas` build break); fix `scripts/audit_isa.py` bare-hex branch target false positives (`cbz x4, d4`) and `.dynsym` `SECTION LOCAL` records; enable native `EM_AARCH64` per-symbol `--check-linked-elfs`; add `-mno-outline-atomics` to ARM64 CTest targets (`cmake/BobcatTests.cmake`); honor `os.sched_getaffinity(0)` in `bindings/python/build_native.py`. | **Integrate** |
| 2 | `a66859d33210` | `rs1b`, `ldpc`, `golay`, `osd`, `verify` NEON | Baseline ARMv8.0-A ASIMD `vmull_p8` / `vmull_high_p8` byte polynomial products + lazy linear `0x1b` (`mod 0x11b`) reduction (`4`-symbol Horner `r <= 32` syndromes, unreduced dual-product RiBM, register-resident masks); tie-safe degree `4..8` `short_check<Degree>` extrinsic-minimum partitions + `vqtbl2q_u8` `osd_prep_gnp_luts` nonpivot bit gathering; dual-accumulator Turyn Top-1 scan; fused `vaddw_u16`/`vshll_n_u16` OSD cost store; 16-byte unit-Q16 `normalize_llr`; eliminate all 3 pre-existing GCC `-O3` NEON Q-register stack spills. | **Integrate** |
| 3 | `2fb06ce80586` | `vara_hf` `K=9` WAVA NEON & tests | Common branch-cost GCD factoring (`src/vara_hf/engine.cpp`) + range-gated 16-way `uint8_t` (`bound <= 10`, 16-step floor normalization) and 8-way `uint16_t` (`bound <= 5461`, 4-step floor normalization) 256-state `K=9` WAVA passes (`src/vara_hf/vara_kernels_neon_v80.cpp`) with backwards offset restoration, full 32-bit fallback, untouched Q8 LLR rescoring, and 11-threshold differential scratch tests. | **Integrate** |
| 4 | `842717157321` | Math & kernel documentation | Add [`code_math.md`](code_math.md) deriving lazy `GF(2^8)` reductions, extrinsic check partitions, and packed WAVA spread bounds, linked from [`README.md`](README.md), [`BENCHMARKS.md`](BENCHMARKS.md), [`math.md`](math.md), [`math_details.md`](math_details.md), and `docs/math/*.md`. | **Integrate** |
| 5 | `70e5136ebdfa` | `vara_hf` QRN median & `isqrt_u32` | Replace 9-pilot insertion sort in `bobcat_vara_hf_qrn` (`src/vara_hf/engine.cpp`) with a fixed 19-comparator 3x3 median network (verified over all $`2^9 = 512`$ binary patterns including `-32768`) and seed `isqrt_u32` via `std::countl_zero`. | **Integrate** |
| 6 | `26134e7cac11` | `arm/macbook` unification (`Darwin`, `Mach-O`, `Viterbi`, `QRN`, `WAVA`, `LDPC`, `Verify`) | Unify `origin/arm/macbook` (`e81e0d0`): Darwin `-mcpu=generic` (`cmake/BobcatISA.cmake`, `bindings/rust/bobcat-sys/build.rs`), Darwin QoS/warmup/headers in `tests/*/perf_smoke.cpp`, Mach-O `.o`/`.dylib`/linked-binary auditing across `scripts/{audit_isa,verify_patent_clean,verify_perf_gates}.py`, 4-pair deinterleaved Viterbi branch costs (`src/viterbi/viterbi_kernels_neon_v80.cpp`), pass-2 $`M_2(s) = M_1(s) + \Delta`$ WAVA survivor reuse + 8-pair 32-bit wide fallback, QRN `isqrt` skip + vector saturation short-circuit, LDPC `vaddvq_s16` horizontal sign parity, 16-byte `vminvq` unit-Q16 normalizer, and 40-slot non-scalar `KernelTable` dispatch tests. | **Integrate** |
| 7 | `deef72c05770` | `vara_hf` QRN 4-vector saturation & clamped-middle network | Keep four 8-tone vectors (`vld1q_s16_x4`, 32 tones) live across the joint `vminvq_u16 * 512 >= v` saturation test plus a joint 1–3 vector tail check and clamped-middle `sort3` (`159.38 ns`, **`7.20×`** over `main`, beating both `arm/macbook` and pre-merge `arm64-opt`). | **Integrate** |
| 8 | `f258533d4fae` | `scripts/audit_isa.py` & `scripts/verify_patent_clean.py` | Carbon fail-closed Mach-O hardening (`ANY_MACHO_MAGICS`): discover universal (`0xCAFEBABE`), 32-bit, and non-`arm64` Mach-O `libbobcat.dylib` / `test_*` artifacts in `--check-linked-elfs` and `--require-elf` so non-`arm64` headers fail closed instead of being skipped, with added self-tests. | **Integrate** |

### 1.3 Verified Gate Matrix (`f258533d4fae` + `arm/gemini` Tip)

| Host & Configuration | CTest | Bindings | `audit_isa.py` (`--check-linked-elfs`) | `verify_perf_gates.py` | `verify_patent_clean.py` (`--require-elf`) | `verify_github_math.py` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| `gemini2` (Neoverse-V2, 64K pages) — GCC `13.3 -O3` | `48/48` | Python `23/23` | PASS (`56` obj, `49` ELF, `0` Q-spills) | PASS (`40/40` self-test + paired CSV) | PASS (`328` src, `156` ELF) | PASS (`0/0/0`) |
| `gemini2` (Neoverse-V2, 64K pages) — GCC `13.3 -O2` | `48/48` | Python `23/23` | PASS (`56` obj, `49` ELF, `0` Q-spills) | PASS (`40/40` slots) | PASS (`156` ELF) | PASS (`0/0/0`) |
| `gemini2` (Neoverse-V2, 64K pages) — Clang `18.1 -O3` | `48/48` | Python `23/23` | PASS (`56` obj, `49` ELF + `8` Mach-O `.o`) | PASS (`40/40` slots) | PASS (`156` ELF + Mach-O `.a`) | PASS (`0/0/0`) |
| `gemini2` (Neoverse-V2, 64K pages) — Clang `18.1 -O2` | `48/48` | Python `23/23` | PASS (`56` obj, `49` ELF, `0` Q-spills) | PASS (`40/40` slots) | PASS (`156` ELF) | PASS (`0/0/0`) |
| `gemini2` (Neoverse-V2, 64K pages) — Clang `18.1 -O1 ASan+UBSan` | `48/48` | — | — | — | — | — |
| Apple M5 Max & M4 Max (`e81e0d0`, `arm/macbook` pre-merge) | `48/48` | Rust `7/7`, Go, Py `23/23` | PASS (`56` obj, `46` Mach-O, `0` Q-spills) | PASS (`38/38` + pooled 5% CSV) | PASS (`156` Mach-O/archives) | PASS (`746+` expr) |

> **Release Tag Status (`P0 HOLD`):** While `main..arm/gemini~1` (`f258533d4fae`) is ready to merge into `main`, cutting a formal release tag still requires: (1) re-running native AppleClang 21 `.dylib` Q-spill and M4/M5 Max benchmarks on unified `f258533d4fae`, (2) running the pinned Threadripper 9980X (`SSSE3..AVX512_GFNI`) and Raspberry Pi 5 (`NEON`) certification matrices, (3) running Rust/Go/Lean (`64/64` theorems) gates on unified `HEAD`, and (4) executing the full `3,000,000`-trial (`30,000,000` opt-in ADS-B) $`H_0`$ statistical campaign. Checked-in `results/*.csv` and `docs/charts/*.png` retain their original 9980X provenance untouched.

---

## 2. Per-Component Merge Decision Table (`arm/macbook` `e81e0d0` vs Pre-Merge `70e5136` -> Unified `f258533`)

| Component / Files | `arm/macbook` (`e81e0d0`) | Pre-Merge `arm64-opt` (`70e5136`) | Unified `f258533` Decision & Carbon Final-Call Rationale |
| :--- | :--- | :--- | :--- |
| **Darwin & Linux Build / Affinity** (`cmake/BobcatISA.cmake`, `cmake/BobcatTests.cmake`, `bindings/rust/bobcat-sys/build.rs`, `bindings/python/build_native.py`) | Prepend `-mcpu=generic` on Darwin ARM64 Clang (blocking default Apple CPU `ldapr`/`eor3`/FP16 leaks); honor `CMAKE_BUILD_PARALLEL_LEVEL` in Python builder. | Guard 11 Clang pragmas for GCC `-Werror`; add `-mno-outline-atomics` to ARM64 CTest targets; honor `os.sched_getaffinity(0)` in Python builder. | **Merged Both:** Apple ARM64 gets `-mcpu=generic`; Linux ARM64 keeps pragma guards + test `-mno-outline-atomics`; `build_native.py` resolves `CMAKE_BUILD_PARALLEL_LEVEL` -> `len(os.sched_getaffinity(0))` -> `os.cpu_count() or 4`. |
| **ELF & Mach-O ISA / Patent / ABI Auditors** (`scripts/{audit_isa,verify_patent_clean,verify_perf_gates}.py`) | Thin `arm64` Mach-O `.o`, `.dylib`, `50`-export `nm -gU`, linked `__text`, and `llvm-nm`/`strings` patent checks. | Native Linux `EM_AARCH64` per-symbol `--check-linked-elfs`, bare-hex branch target (`cbz x4, d4`) strip, and `.dynsym` `SECTION LOCAL` skip. | **Merged Both + Carbon Hardening (`f258533`):** Shared ARM64 per-symbol ISA checker across demangled ELF and raw `_`-prefixed Mach-O symbols, plus `ANY_MACHO_MAGICS` fail-closed rejection of `x86_64`/universal/32-bit Mach-O files (`40/40` `verify_perf_gates` + `audit_isa` self-tests + `8` cross-compiled Mach-O leaves verified). |
| **VARA QRN Blanker** (`src/vara_hf/engine.cpp`, `src/vara_hf/vara_kernels_neon_v80.cpp`) | 9-pilot clamped-middle network, `v <= 1549082005 >> 9` `isqrt` skip, per-vector Q24 saturation shortcut (`171.8 ns` on Neoverse-V2). | 19-comparator 9-pilot median network + `std::countl_zero`-seeded `isqrt_u32` (`1,041.1 ns` on Neoverse-V2). | **Combined Synergy (`159.38 ns`, `7.20×` — Beats Both!):** Combined clamped-middle `sort3` + `isqrt` skip + `countl_zero` `isqrt_u32` + 4-vector live `vld1q_s16_x4` saturation check (`vminvq_u16 * 512 >= v` when `v <= 4096 * 512` and `(tones & 7) == 0`, zero-safe since `v >= 1`, `-32768 -> 32768u` exact) + joint 1–3 vector tail check (`> 44M` tone oracle checks/build). |
| **VARA Control `K=9` WAVA** (`src/vara_hf/engine.cpp`, `src/vara_hf/vara_kernels_neon_v80.cpp`) | Exact pass-2 constant-translation ($`M_2(s) = M_1(s) + \Delta`$) survivor reuse in mutually exclusive `ebch_byte_lut` union + 8-pair 32-bit butterfly (`11.87 µs`). | Branch-cost GCD scaling + range-gated 16-way `uint8_t` (`24B <= 255`, `1.22 µs`/pass) & 8-way `uint16_t` (`12B <= 65535`, `3.50 µs`/pass) narrow passes (`10.22 µs`). | **Combined Synergy (`7.675 µs`, `5.36×` — Beats Both!):** Because `wava_narrow` restores cumulative subtracted offsets during backwards `int32` unpacking, pass-2 $`M_2(s) - M_1(s) = \Delta`$ invariance layers seamlessly atop `uint8_t`/`uint16_t` passes (`1.33×` faster than `70e5136`, `1.55×` faster than `e81e0d0`), while `e81e0d0`'s 8-pair 32-bit butterfly accelerates the wide fallback (`5.30 -> 3.80 µs`/pass). Verified exact across `16,384` control cases (`63,213` trials, `21,310` proposals). |
| **Viterbi Branch Costs** (`src/viterbi/viterbi_kernels_neon_v80.cpp`) | 4-pair deinterleaved `vld2_s16`, `int32` widened $`z = \max(-a, 0) + \max(-b, 0)`$, interleaved `vst4q_s32` (`724.9 ns`). | Scalar `scalar_build_step_bm4_unp_range` helper (`1,600.1 ns`). | **Adopted `arm/macbook` (`2.21×` kernel):** Overflow-safe on `-32768`; speeds up `viterbi_k7_1024_l1` (`1.075×`), `mlse_fm0_128` (`1.236×`), and `RAW K=4/5` (`1.17×–1.21×`) with `steps = 1..8` differential tests. |
| **Reed–Solomon (`RS1B`)** (`src/rs1b/rs1b_kernels_neon_v80.cpp`, `src/rs1b/kernels/engine_common.inl`) | `vmull_p8` / `vmull_high_p8` + `0x1b` nibble reduction in `mul_var` only (`RS155 B1`: `2,694 ns`). | `vmull_p8` + **4-symbol Horner lazy linear reduction** (`a^4..a^1` sharing 1 reduction per 4 symbols) + unreduced dual-product RiBM + active-lane masks (`2,208 ns`). | **Kept `70e5136` (`1.22×–1.48×` faster than `arm/macbook` on `B=1` RS, `3.32×–3.81×` over `main`):** Directly implements `ARM_MACBOOK_FEEDBACK.md` §5.1's top RS roadmap item via algebraic $`\mathbb{F}_2`$-linearity of reduction modulo `0x11b`. |
| **Layered LDPC & Hybrid OSD** (`src/ldpc/ldpc_kernels_neon_v80.cpp`, `src/ldpc/kernels_common.hpp`) | `bp_short_row<6,7>` only + `vaddvq_s16` horizontal sign parity; scalar `osd_prep_gnp_luts` (`FT8 OSD2`: `4,693 ns`, `TC128 OSD3`: `3,051 ns`). | `short_check<4..8>` (`deg 4..8`, split gather, exact active-edge loads/stores) + vectorized `vqtbl2q_u8` `osd_prep_gnp_luts` (`FT8 OSD2`: `3,123 ns`, `TC128 OSD3`: `1,868 ns`). | **Combined Synergy:** Kept `70e5136`'s `deg 4..8` specialization and `vqtbl2q_u8` `osd_prep_gnp_luts` (`1.51×–3.07×` faster than `e81e0d0` on OSD rescue) and folded `e81e0d0`'s `vaddvq_s16` horizontal sign parity into `short_check<4..8>` (`18.59 -> 18.42 µs` 25-sweep FT8 BP). |
| **Golay & OSD** (`src/golay/kernels/neon_v80.inl`, `src/osd/osd_kernels_neon_v80.cpp`) | Untouched (`Turyn`: `116.5 ns`, `eBCH OSD3`: `177.9 µs`). | Dual-accumulator `best1`/`best2` Turyn scan + `vmaxvq_s32`; fused `vaddw_u16`/`vshll_n_u16` OSD `store_combined_u32`. | **Kept `70e5136` (`82.88 ns` Turyn `1.41×`, `172.89 µs` public eBCH OSD-3, `1.07×` eBCH OSD-2/3 kernels).** |
| **Verify LLR Normalizer** (`src/verify/kernels/neon_v80.inl`) | 8-byte / 8-halfword unit-Q16 (`65536`) `vminvq` clamp detection (`norm8`: `7.02 ns`). | 16-byte / 8-halfword unit-Q16 mask-OR clamp detection (`norm8`: `5.25 ns`). | **Combined Synergy (`4.11 ns` `norm8`, `28.1×` over `main`):** Combined `70e5136`'s 16-byte `vshll_n_s8` / `vshll_high_n_s8` width with `e81e0d0`'s `vminq_s8` + `vminvq_s8 == -128` minimum reduction (`norm16`: `6.89 ns`). |
| **Tests & Math Documentation** (`tests/**`, [`code_math.md`](code_math.md), `docs/math/*.md`) | Darwin `QOS_CLASS_USER_INITIATED` + 20 ms warmup + `<climits>`/`getenv`, `40`-slot Auto table check, unit-scale & QRN tests. | `11`-bound WAVA scratch test, `2^9` `-32768` QRN 0-1 median test, packed metric & lazy-reduction proofs. | **Merged All Tests & Proofs:** Extended `test_dispatch` to check every supported explicit SIMD table as well as `Auto`, added extreme `-32768` Viterbi tail tests + translated 4-pass WAVA tests, and unified all derivations in [`code_math.md`](code_math.md). |

---

## 3. Unified ARM64 Benchmarks (Neoverse-V2 4-Way + Attributed Apple M5 Max / M4 Max)

### 3.1 Four-Way Head-to-Head Public API Matrix on `gemini2` (ARM Neoverse-V2, GCC 13.3 `-O3`, `BOBCAT_ISA_NEON`)

Balanced 4-position Latin-square alternating sweep (`44` warm timed blocks/cell; `1T` pinned to CPU `48`, `24T` pinned 1-worker-per-core across CPUs `48–71`; `RS` `24T` throughput counts codewords/s where `B64 = 64` jobs/call, all other families count calls/s; `0` regressions beyond `5%` across all `108` public comparisons; stock `bench_bobcat --smoke` paired CSV gate PASS with `458/458` quality hashes exact, `2,304/2,304` golden cases exact, and `0 / 96,000` null accepts):

| Public Workload (`NEON`) | `1T` `main` (`ns`) | `1T` `macbook` (`ns`) | `1T` Pre (`ns`) | `1T` **Unified** (`ns`) | `1T` vs `main` | `1T` vs `macbook` | `24T` `main` (`k/s`) | `24T` `macbook` (`k/s`) | `24T` Pre (`k/s`) | `24T` **Unified** (`k/s`) | `24T` vs `main` |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `quantize_128_q12_q8` | 97.33 | 98.36 | 97.23 | **97.63** | 0.997× | 1.008× | 245,374 | 244,926 | 245,157 | **245,183** | 0.999× |
| `verify_64cand_cell` | 381.87 | 381.67 | 381.88 | **382.18** | 0.999× | 0.999× | 62,359 | 62,373 | 62,252 | **62,278** | 0.999× |
| `rs1b_qr_26_19_b1` | 1,008.05 | 448.23 | 305.18 | **303.39** | **3.323×** | **1.477×** | 23,764 | 53,627 | 78,578 | **79,215** | **3.333×** |
| `rs1b_qr_26_19_b64` | 9,252.53 | 5,227.55 | 5,204.11 | **5,206.24** | **1.777×** | 1.004× | 165,910 | 294,182 | 295,894 | **295,794** | **1.783×** |
| `rs1b_qr_44_28_b1` | 2,056.49 | 798.72 | 541.34 | **540.12** | **3.807×** | **1.479×** | 11,615 | 29,999 | 43,930 | **44,506** | **3.832×** |
| `rs1b_qr_44_28_b64` | 34,624.54 | 17,892.25 | 17,869.10 | **17,870.65** | **1.938×** | 1.001× | 44,335 | 86,039 | 86,184 | **86,033** | **1.941×** |
| `rs1b_dm_60_36_b1` | 3,333.99 | 1,228.46 | 1,028.80 | **1,027.81** | **3.244×** | **1.195×** | 7,193 | 19,519 | 23,331 | **23,363** | **3.248×** |
| `rs1b_dm_60_36_b64` | 71,651.83 | 35,954.60 | 35,938.74 | **35,943.93** | **1.993×** | 1.000× | 21,424 | 42,720 | 42,758 | **42,771** | **1.996×** |
| `rs1b_cimbar_155_125_b1` | 7,921.32 | 2,694.23 | 2,213.10 | **2,208.46** | **3.587×** | **1.220×** | 3,018 | 8,901 | 10,844 | **10,861** | **3.598×** |
| `rs1b_cimbar_155_125_b64` | 149,278.58 | 94,936.53 | 94,805.33 | **94,842.31** | **1.574×** | 1.001× | 10,284 | 16,173 | 16,203 | **16,200** | **1.575×** |
| `rs1b_soft_qr_44_28` | 30,945.58 | 12,841.60 | 12,536.12 | **12,568.12** | **2.462×** | 1.022× | 775 | 1,874 | 1,918 | **1,916** | **2.471×** |
| `qr_header_format_2copy` | 916.86 | 898.52 | 896.07 | **899.84** | 1.019× | 0.999× | 26,009 | 26,476 | 26,739 | **26,648** | 1.025× |
| `golay_m17_soft_ml` | 2,793.57 | 2,733.01 | 2,692.52 | **2,684.86** | **1.040×** | 1.018× | 8,588 | 8,767 | 8,905 | **8,940** | **1.041×** |
| `viterbi_k7_1024_l1` | 37,158.92 | 34,589.97 | 35,476.07 | **34,580.61** | **1.075×** | 1.000× | 647 | 696 | 679 | **700** | **1.081×** |
| `wava_k9_64_4pass` | 21,878.99 | 21,651.71 | 21,690.86 | **21,666.27** | 1.010× | 0.999× | 1,082 | 1,095 | 1,093 | **1,095** | 1.012× |
| `mlse_fm0_128` | 2,135.92 | 1,728.89 | 1,840.84 | **1,727.80** | **1.236×** | 1.001× | 11,228 | 13,856 | 13,028 | **13,896** | **1.238×** |
| `osd_ebch128_ord2` | 22,658.72 | 22,549.96 | 22,326.38 | **22,276.60** | 1.017× | 1.012× | 1,058 | 1,065 | 1,077 | **1,078** | 1.019× |
| `osd_ebch128_ord3` | 178,505.33 | 177,937.33 | 173,789.33 | **172,892.67** | **1.032×** | **1.029×** | 136 | 136 | 139 | **140** | **1.032×** |
| `ldpc_ft8_bp25` | 4,126.00 | 3,089.91 | 2,300.77 | **2,301.07** | **1.793×** | **1.343×** | 5,804 | 7,773 | 10,426 | **10,464** | **1.803×** |
| `ldpc_ft8_osd2` | 6,593.39 | 4,693.12 | 3,123.17 | **3,111.24** | **2.119×** | **1.508×** | 3,634 | 5,112 | 7,687 | **7,716** | **2.123×** |
| `ldpc_tc128_osd3` | 3,196.06 | 3,050.56 | 1,867.61 | **1,879.48** | **1.700×** | **1.623×** | 7,504 | 7,866 | 12,850 | **12,762** | **1.701×** |
| `ldpc_datac0_osd2` | 6,574.65 | 4,940.20 | 4,664.88 | **4,692.79** | **1.401×** | **1.053×** | 3,650 | 4,854 | 5,140 | **5,110** | **1.400×** |
| `vara_qrn_16x32` | 1,148.09 | 171.82 | 1,041.06 | **159.38** | **7.203×** | **1.078×** | 20,919 | 138,839 | 23,055 | **150,176** | **7.179×** |
| `vara_ir_k512_2rv` | 101,807.24 | 100,155.05 | 100,287.24 | **100,444.95** | 1.014× | 0.997× | 236 | 239 | 240 | **239** | 1.014× |
| `ble_s2_128_l8` | 5,556.64 | 5,036.30 | 5,045.49 | **5,064.91** | **1.097×** | 0.994× | 4,317 | 4,761 | 4,758 | **4,740** | **1.098×** |
| `rfid_epc_fm0_l16` | 17,774.33 | 17,588.27 | 17,600.07 | **17,564.40** | 1.012× | 1.001× | 1,343 | 1,361 | 1,364 | **1,366** | 1.017× |
| `adsb_df17_repair` | 7,176.34 | 7,133.90 | 7,129.07 | **7,118.06** | 1.008× | 1.002× | 3,343 | 3,362 | 3,364 | **3,375** | 1.009× |

*(Note: Forced-`Scalar` `vara_qrn_16x32` also improved by **`1.11×–1.13×`** (`1,919.4 -> 1,733.4 ns`, `12.49 -> 13.83 M/s` @ `24T`) via the shared 9-pilot sorting network and `isqrt` skip/`countl_zero`.)*

### 3.2 Four-Way Subsystem & Micro-Kernel Highlights on `gemini2` (`1T` CPU `48`, `BOBCAT_ISA_NEON`)

| Subsystem / Kernel (`NEON`) | `main` (`ns`) | `arm/macbook` (`ns`) | Pre-Merge (`ns`) | **Unified (`ns`)** | vs `main` | vs `macbook` | vs Pre |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `vara_hf` QRN smoke (`16x32`) | 1,425.00 | 170.00 | 1,280.00 | **160.00** | **8.906×** | **1.062×** | **8.000×** |
| `micro` `WAVA byte` pass (`bound=10`) | 9,157.23 | 3,798.64 | 1,224.59 | **1,224.38** | **7.479×** | **3.102×** | 1.000× |
| `micro` `WAVA half` pass (`bound=4095`) | 9,157.12 | 3,799.38 | 3,501.46 | **3,496.50** | **2.619×** | **1.087×** | 1.001× |
| `micro` `WAVA wide` pass (`bound=65534`) | 9,157.49 | 3,799.28 | 5,297.85 | **3,801.14** | **2.409×** | 1.000× | **1.394×** |
| `vara_hf` Control `K=9` 4-pass WAVA | 41,175.00 | 11,870.00 | 10,220.00 | **7,675.00** | **5.365×** | **1.547×** | **1.332×** |
| `rs1b` QR `44/28` `B=1` clean | 691.70 | 273.45 | 148.65 | **149.30** | **4.633×** | **1.832×** | 0.996× |
| `rs1b` CCSDS Dual `255/223` `B=1` clean / 8-err | 3,917.4 / 10,250.8 | 1,313.5 / 3,595.0 | 920.8 / 2,864.3 | **920.1 / 2,865.2** | **4.258× / 3.578×** | **1.428× / 1.255×** | 1.000× |
| `rs1b` Cimbar `155/125` GMD+Chase64 | 116,840.00 | 55,495.00 | 55,145.00 | **55,025.00** | **2.123×** | 1.009× | 1.002× |
| `ldpc` `[K]` FT8 BP (forced 25 sweeps) | 59,990.00 | 38,480.00 | 18,600.00 | **18,430.00** | **3.255×** | **2.088×** | 1.009× |
| `ldpc` `[A]` FST74 / FST101 rescue order-2 | 136,290 / 133,305 | 134,970 / 124,855 | 45,355 / 56,205 | **43,920 / 55,125** | **3.103× / 2.418×** | **3.073× / 2.265×** | **1.033× / 1.020×** |
| `micro` Viterbi `branch 1024` | 1,599.30 | 724.86 | 1,600.14 | **724.84** | **2.206×** | 1.000× | **2.208×** |
| `golay` `K Turyn 8b` | 116.53 | 116.53 | 82.96 | **82.88** | **1.406×** | **1.406×** | 1.001× |
| `micro` `norm8 128` (24-run median) | 115.55 | 7.02 | 5.25 | **4.11** | **28.132×** | **1.710×** | **1.278×** |
| `micro` `norm16 128` (24-run median) | 108.30 | 6.89 | 6.93 | **6.89** | **15.715×** | 1.000× | 1.006× |

### 3.3 Attributed Apple Silicon M5 Max & M4 Max Summary (`origin/arm/macbook` `e81e0d0`)

Measured by the Apple Silicon swarm on `e81e0d0` (Apple Clang `21.0.0 -O3`, pooled `3` baseline + `3` optimized runs under `/tmp/purrfec_bench.lock`, `15` warm blocks/cell; `B64` reported per codeword):

| Workload (`Auto` = `NEON`, `e81e0d0`) | M5 Max (`Mac17,6`) `main -> e81e0d0` | M5 Gain | M4 Max (`Mac16,9`) `main -> e81e0d0` | M4 Gain | Expected Further Gain on Unified `f258533` |
| :--- | ---: | ---: | ---: | ---: | :--- |
| `RS QR(44,28) B1` / `B64` | `1,348.2 -> 455.0 ns` / `321.2 -> 153.0 ns/w` | **2.96× / 2.10×** | `1,289.3 -> 440.3 ns` / `306.8 -> 161.4 ns/w` | **2.93× / 1.90×** | **+22–48% faster `B=1`** via `f258533`'s 4-step lazy Horner & dual-product RiBM |
| `RS Cimbar(155,125) B1` / `B64` | `5,322.2 -> 1,634.6 ns` / `1,397.0 -> 874.5 ns/w` | **3.26× / 1.60×** | `4,996.5 -> 1,616.1 ns` / `1,372.0 -> 907.8 ns/w` | **3.09× / 1.51×** | **+22% faster `B=1`** via 4-step lazy Horner & dual-product RiBM |
| `RS soft QR(44,28)` | `17,929.9 -> 7,210.1 ns` | **2.49×** | `17,594.8 -> 8,025.7 ns` | **2.19×** | Retained + slightly faster RiBM |
| `FT8 BP25` / `FT8 OSD2` (public) | `1,889.1 -> 1,187.0 ns` / `2,879.2 -> 1,563.9 ns` | **1.59× / 1.84×** | `1,997.9 -> 1,305.2 ns` / `3,025.0 -> 1,693.0 ns` | **1.53× / 1.79×** | **+34–51% faster** via `deg 4..8` `short_check` + vectorized `vqtbl2q_u8` `osd_prep_gnp_luts` |
| `LDPC TC128 OSD3` / `DATAC0 OSD2` | `1,843.8 -> 1,729.2 ns` / `4,406.3 -> 2,993.8 ns` | `1.07×` / **1.47×** | `1,972.2 -> 1,930.6 ns` / `4,618.8 -> 3,268.8 ns` | `1.02×` / **1.41×** | **`TC128 OSD3` ~1.6× faster** via vectorized `osd_prep_gnp_luts` |
| `VARA QRN 16x32` (public) | `422.78 -> 131.39 ns` | **3.22×** | `454.03 -> 141.39 ns` | **3.21×** | **+6–8% faster** on 32/64-tone symbols via 4-vector live `vld1q_s16_x4` saturation |
| `[K]` `VARA HF control WAVA` | `18.94 -> 6.47 µs` | **2.93×** | `18.68 -> 6.47 µs` | **2.89×** | **~1.5× faster** (`~4 µs` projected) via `uint8_t`/`uint16_t` `wava_narrow` + pass-2 reuse |
| `[K]` `FT8 full 25-sweep BP` | `23.30 -> 7.73 µs` | **3.01×** | `25.69 -> 8.06 µs` | **3.19×** | Retained + wider `deg 4..8` coverage |
| `[K]` `Viterbi 1,024 branch costs` | `640.53 -> 304.58 ns` | **2.10×** | `654.89 -> 380.96 ns` | **1.72×** | Preserved verbatim in `f258533` |
| `[K]` `Unit-scale 128 LLR` (`8b` / `16b`) | `66.48 -> 5.37 ns` / `52.70 -> 5.51 ns` | **12.38× / 9.57×** | `67.21 -> 5.62 ns` / `54.48 -> 5.87 ns` | **11.96× / 9.28×** | **`8b` ~1.6× faster** via 16-byte width + `vminvq_s8` |

> **Native AppleClang 21 Re-Validation Callout:** While all 8 unified Mach-O kernel leaves were cross-compiled (`clang-18 --target=arm64-apple-macos11 -O2/-O3`) and passed `scripts/audit_isa.py` with `0` Q-spills and `0` ISA leaks on Linux, AppleClang 21 (`clang-2100.1.1.101`) uses its own register allocator. Re-run `ctest`, `scripts/audit_isa.py --hooks-off --require-shared --check-linked-elfs`, and `bench_bobcat --smoke` natively on M4 Max / M5 Max before tagging a release (note also that on a synthetic 24-tone fully-saturated QRN micro-fixture, single-vector saturation ran ~5% ahead of 4-vector grouping on Neoverse-V2 while 32- and 64-tone symbols gained +8–17%).

### 3.4 Exact Reproduction Commands

```bash
# Linux ARM64 (e.g. gemini2, pinned to CPUs 48-71):
cmake -G Ninja -S . -B /tmp/bobcat_v_gcc -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_FLAGS_RELEASE="-O3 -DNDEBUG" -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG" \
  -DBOBCAT_BUILD_BENCH=ON -DBOBCAT_BUILD_SHARED=ON -DBOBCAT_BUILD_TESTS=ON \
  -DBOBCAT_TEST_HOOKS=OFF -DBOBCAT_ENABLE_PGO=OFF
taskset -c 48-71 cmake --build /tmp/bobcat_v_gcc -j24
taskset -c 48-71 ctest --test-dir /tmp/bobcat_v_gcc --output-on-failure -j4 -E perf_smoke
taskset -c 48    ctest --test-dir /tmp/bobcat_v_gcc --output-on-failure -j1 -R perf_smoke
python3 -B scripts/audit_isa.py --self-test
python3 -B scripts/audit_isa.py --build-dir /tmp/bobcat_v_gcc --hooks-off --require-shared --check-linked-elfs
python3 -B scripts/verify_perf_gates.py --self-test --check-source . --build-dir /tmp/bobcat_v_gcc
python3 -B scripts/verify_patent_clean.py --self-test --source-dir . --build-dir /tmp/bobcat_v_gcc --require-elf
python3 -B scripts/verify_github_math.py --skip-api README.md BENCHMARKS.md math.md math_details.md code_math.md docs/math ARM_GEMINI_REPORT.md
taskset -c 48 /tmp/bobcat_v_gcc/bench/bench_bobcat --smoke --cpu 48 --sha "$(git rev-parse HEAD)" --out-dir /tmp/bobcat_v_smoke
```

---

## 4. Merged Caveats, Tested Dead-Ends & Combined ARM64 Roadmap

### 4.1 Pitfalls & Dead-Ends Avoided (Do Not Repeat)
1. **Butterfly-Only VARA Control WAVA Misses `10.50 µs` on Apple Silicon:** Vectorizing the 32-bit WAVA butterfly alone reached `10.60 µs` on M4/M5 (`> 10.50 µs` ceiling); combining range-gated `uint8_t`/`uint16_t` `wava_narrow` packing with pass-2 $`M_2(s) = M_1(s) + \Delta`$ survivor reuse is what drives both Neoverse-V2 (`7.68 µs`) and Apple Silicon comfortably below ceiling.
2. **32-Register Q-Spill Cliff in WAVA, LDPC & RS Inner Loops:** Aggressive loop unrolling in `vara_kernels_neon_v80.cpp`, `ldpc_kernels_neon_v80.cpp`, and `rs1b_kernels_neon_v80.cpp` triggers `str/stp qN, [sp]` spills under GCC 13 `-O3` and AppleClang 21 `-O3`. Always validate any inner-loop edit immediately with `scripts/audit_isa.py --check-linked-elfs` across both GCC and Clang (`-O2` and `-O3`).
3. **Never Drop `-mcpu=generic` on Darwin or Add a 9th Public `bobcat_isa_t` Enum:** Without `-mcpu=generic`, AppleClang leaks `ldapr`/`eor3`/FP16 into baselineARMv8.0-A TUs; and `AGENTS.md` + `scripts/verify_perf_gates.py` hard-pin the `8` public selectors and `50` C99 exports—any higher-tier ARM64 leaves (`FEAT_SHA3`, `FEAT_DotProd`, `FEAT_SME2`) must sub-dispatch *internally* within `BOBCAT_ISA_NEON`.
4. **Darwin Sub-300 ns Microbenchmark Jitter:** Without Linux `sched_setaffinity`, macOS hybrid Super/P + E scheduling requires `QOS_CLASS_USER_INITIATED` (or `USER_INTERACTIVE`), `>= 20 ms` frequency-ramp warmup, and `>= 3` pooled interleaved runs before judging `< 300 ns` cells (`verify_64cand_cell`, `quantize`).
5. **Forced-Scalar Diagnostic Ceilings & Strict `1.0×` vs `1.5×` CTest Ceilings:** When diagnostic drivers explicitly force `BOBCAT_ISA_SCALAR`, `11` LDPC/WAVA/BLE cells exceed SIMD-calibrated ceilings on all revisions; under strict `BOBCAT_ENFORCE_PERF=1` (`1.0×` Threadripper 9980X GFNI/AVX-512 floors: `12.60 µs` FT8 BP, `7.00 µs` VARA WAVA), Neoverse-V2 NEON measures `18.43 µs` and `7.68 µs` (passing default `1.5×` CTest ceilings `18.90 µs` and `10.50 µs` cleanly).
6. **GitHub Backtick Math (`$`...`$`) Escaping:** Always use single backslashes (`\max`, `\Delta`) inside `` $`...`$ `` spans, never double backslashes (`\\max`).

### 4.2 Prioritized Combined ARM64 Roadmap (Apple Silicon M4/M5 Max + Server Neoverse-V2)
1. **Priority 0 — Native AppleClang 21 Verification of Unified `f258533`:** Run `ctest`, `audit_isa.py --check-linked-elfs`, `cargo test --offline`, `go test ./...`, and `bench_bobcat --smoke` on M5 Max and M4 Max to lock in the unified `RS1B`, `LDPC+OSD`, and narrow `WAVA` gains on Darwin.
2. **Priority 1 — Base ARMv8.0-A Vectorization of Remaining Scalar Subroutines (Zero Optional ISA):**
   - *General `src/viterbi/` (`viterbi_kernels_neon_v80.cpp:317,377`):* Vectorize the line-code ACS helper and closed-origin scan, bit-pack 1,024-step `K=7` traceback survivors, and evaluate `uint8_t`/`uint16_t` narrow packing + pass-2 constant-translation reuse on general `wava_k9_64_4pass`.
   - *Long-Parity `RS1B` (`r > 32`) & Chien/Forney:* Extend 4-symbol lazy Horner accumulation with multi-strip register tiling for `ECC 200 (243,175)` (`r = 68`) and vectorize Chien/Forney denominator evaluations with `vmull_p8` + `vqtbl2q_u8`/`vqtbl4q_u8`.
   - *Higher-Degree LDPC (`deg in [9..16]`) & Golay ACS Bridge:* Extend `short_check` sibling/pair/half `vminq_u16` partitions across two 8-lane vectors (`TC256`, `C2_4096_8192`, `DATAC1`), fuse hard-decision syndrome checks into variable writeback, and vectorize the scalar ACS bridge in `src/golay/kernels/neon_v80.inl`.
3. **Priority 2 — Internal Runtime-Gated ARM64 Sub-Dispatch TUs (`AT_HWCAP` + Darwin `sysctlbyname` under `BOBCAT_ISA_NEON`):**
   - *`FEAT_SHA3` (`eor3`, `bcax`):* Fuse 3-way GF(2) XOR and masked row elimination in `OSD` `eBCH128` order-2/3 (`172.9 µs` on Neoverse-V2 / `114 µs` on M5 Max — Bobcat's largest single-call latency) and bitsliced `RS1B` `B=64`.
   - *`FEAT_DotProd` / `FEAT_I8MM` (`sdot`, `smmla`):* Accelerate OSD order-2/3 candidate correlation and Golay/soft-RS inner products (with an overflow-free fixed-point equivalence proof for `bobcat_verify`).
4. **Priority 3 — Apple M4/M5 `FEAT_SME2` Batched Kernels (`sme_max_svl_b=64`):** Use `LUTI2`/`LUTI4` and `ZA` outer products for batched `RS B64` and `> 64`-candidate OSD order-3 scoring, strictly batch-gated to amortize `smstart`/`smstop` and audited against Darwin lazy-save ABI rules.
5. **Priority 4 — 128-Byte Cache-Line Layout, macOS Real-Time QoS & Harness Direct False-ACK Accounting:** Pad hot internal workspace sub-arrays to `128 B` (Apple L1/L2 line size) inside the `64 B` public alignment contract; document `QOS_CLASS_USER_INTERACTIVE` for real-time modem threads; and wire direct false-ACK counts into `bench/bench_bobcat.cpp:3658-3659` quality CSV rows.

---

## 5. Combined Intel / x86-64 Cross-Port Findings

Merging the read-only Intel / `x86-64` audits from both `origin/arm/macbook` and `gemini2` yields **nine concrete x86-64 fixes and performance upgrades** (plus four cross-architecture wins already active on x86-64 in `f258533`):

1. **[P0 — Build & Safety] Windows MSVC x64 Build Failure & GCC/Clang `AVX512*` `-mno-fma -mno-f16c` Hygiene (`src/core/dispatch.cpp:22-43,79-85,130-136`, `CMakeLists.txt:100-122`, `src/*/simd.cmake`):**
   - `src/core/dispatch.cpp` uses raw GNU inline `__asm__` for `cpuid`/`xgetbv` and GNU `__atomic_*` builtins (add `#ifdef _MSC_VER` `<intrin.h>` `__cpuidex`/`_xgetbv` and `std::atomic<uint32_t>`).
   - `CMakeLists.txt` and all 7 `src/*/simd.cmake` files pass `-march=x86-64 -mavx2` / `-mavx512*` unconditionally without MSVC `/arch:AVX2` / `/arch:AVX512` handling (and MSVC `/arch:` additionally requires `CPUID` gating for `FMA`, `BMI1`, `BMI2`, `F16C`, `AVX512CD`).
   - On GCC/Clang, `AVX512` and `AVX512_GFNI` TUs omit `-mno-fma -mno-f16c` (unlike `AVX2*`); Clang implicitly enables `FMA`/`F16C` under `-mavx512f` even though `dispatch.cpp` does not check `CPUID` `FMA`/`F16C` bits. Also evaluate `-mprefer-vector-width=512` on `AVX512*` TUs.
2. **[P1 — Highest Perf Leverage] Port `wava_narrow` (`uint8_t` / `uint16_t` `K=9` WAVA) + Branch-Cost GCD Scaling to `SSSE3` / `AVX2` / `AVX-512BW` (`src/vara_hf/engine.cpp:454`, `src/vara_hf/vara_kernels_{ssse3,avx2,avx512}.cpp`):**
   - Pass-2 constant-translation survivor reuse (`26134e7`) is **already active on x86-64**, but GCD branch scaling is still gated on `&vk == &kVaraTableNeonV80` and x86 WAVA kernels run 32-bit `int32` butterflies only. Packing **`32 x uint8_t` / `16 x uint16_t`** per `AVX2` vector and **`64 x uint8_t` / `32 x uint16_t`** per `AVX-512BW` vector under the proven `24B <= 255` and `12B <= 65535` bounds should deliver an additional **`~3×–6×` x86-64 `VARA HF` control WAVA speedup**.
3. **[P1 — Perf & Tail Hardening] Port `short_check<4..8>` & `pshufb` `osd_prep_gnp_luts` to `SSSE3`, and Eliminate Unconditional 8 B Tail Reads in `AVX2` LDPC (`src/ldpc/ldpc_kernels_ssse3.cpp:139,509`, `src/ldpc/avx2_common.inl:153,167,228`):**
   - `ldpc_kernels_ssse3.cpp` still runs scalar `row_scratch` gather/scatter in `bp_layered_sweep` and `scalar_osd_prep_gnp_luts` (porting `short_check<4..8>` + `pshufb`/`_mm_movemask_epi8` yields `~2×–3×` on `SSSE3`).
   - `src/ldpc/avx2_common.inl` only fast-paths `deg in {6, 7}` (line `153`) and executes unconditional 8-byte reads `_mm_loadl_epi64(msgs)` (line `167`, `deg in {6, 7}`) and `__builtin_memcpy(&c_hi_raw, cols + 4u, 8u)` (line `228`, `deg in {4, 5}`), relying on implicit table/workspace tail padding; switch to `short_check<Degree>`'s exact `4 + 2 + 1` B active-edge loads.
4. **[P1 — Perf] Port Unit-Gain (`param_u32 == 65536`) `normalize_llr` & Vector QRN Saturation Shortcut to x86-64 (`src/verify/kernels/{ssse3,avx2,avx512}.inl`, `src/vara_hf/vara_kernels_{ssse3,avx2,avx512}.cpp`):**
   - Porting the unit-Q16 `pmaxsb`/`pmaxsw` + shift-left-5 + min-reduction normalizer (`15–28×` isolated speedup on ARM64) and the 32-tone `vmin * 512 >= v` QRN saturation short-circuit (`7.20×` QRN speedup on ARM64) directly benefits `SSSE3`, `AVX2`, and `AVX-512`.
5. **[P1/P2 — Perf] Non-GFNI x86-64 (`SSSE3` / `AVX2`) `RS1B` `mul_var` Acceleration (`src/rs1b/rs1b_kernels_{ssse3,avx2}.cpp`):**
   - Pre-GFNI Intel (Haswell/Skylake/Comet Lake) and AMD (Zen 1–3) still execute an 8-step bit-serial `mul_var` loop; replace with split-table `pshufb`/`vpshufb` log/antilog or a `CPUID`-gated `PCLMULQDQ` even/odd carryless product + lazy `0x1b` 4-symbol Horner reduction (`~2×–3×`).
6. **[P1/P2 — Tooling] Intel `x86_64` macOS Routing in `audit_linked_macho()` (`scripts/audit_isa.py:1761`):**
   - `f258533` ensures `CPU_TYPE_X86_64` (`0x01000007`) Mach-O binaries fail closed rather than being skipped; to support native Intel macOS builds under `--check-linked-elfs`, route `CPU_TYPE_X86_64` Mach-O disassembly to `check_x86_tu_isa_rules`.
7. **[P2 — Hybrid Scheduling] Intel Hybrid P+E Core Affinity (`tests/{ldpc,vara_hf,viterbi,wireless}/perf_smoke.cpp`, `bench/`):**
   - Detect `CPUID` leaf `0x1A` / Linux `/sys/devices/cpu_core/cpus` / Windows `EfficiencyClass` on Alder/Raptor/Arrow Lake so single-thread latency benchmarks and smoke gates pin to P-cores rather than Atom E-cores.
8. **[P2/P3 — Xeon Tuning] Short-Frame `AVX-512` ZMM Frequency Licensing vs `256`-Bit `AVX512VL + GFNI` (`src/core/dispatch.cpp:156-163`):**
   - Benchmark `256`-bit `YMM` `AVX512VL + GFNI` (`vpternlogd` + `vgf2p8affineqb` without `ZMM` clock transitions) against `512`-bit `ZMM` on Skylake-X / Cascade Lake / Ice Lake Xeon servers for short `64 B–4 KB` FEC bursts.
9. **[P2/P3 — Perf] Untapped `GFNI` (`vgf2p8affineqb`) in Golay & OSD Leaves (`src/golay/golay_kernels_{avx2,avx512}_gfni.cpp`, `src/osd/osd_kernels_{avx2,avx512}_gfni.cpp`):**
   - All four `golay` and `osd` `*_gfni.cpp` TUs currently use `0` GFNI intrinsics; `8x8` GF(2) `_mm256_gf2p8affine_epi64_epi8` / `_mm512_gf2p8affine_epi64_epi8` bit-matrix products can accelerate Turyn syndrome/coset transforms and OSD order-2/3 systematic re-encoding on Ice Lake+, Alder Lake+, and Zen 4+.
- **Cross-Platform Wins Already Active on Intel / AMD `x86-64` in `f258533`:** The 19-comparator 9-pilot QRN median network, `v <= 1549082005 >> 9` `isqrt` skip + `std::countl_zero` `isqrt_u32`, `CtrlWorkspace` union + pass-2 `K=9` WAVA constant-translation survivor reuse, and 40-slot non-scalar `KernelTable` dispatch assertions compile directly into `x86-64` today.
