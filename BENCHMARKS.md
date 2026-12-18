# Bobcat (`BOBCAT_1.0`) — Certified Benchmarks & Verification Evidence

*Overview: [`README.md`](README.md) · Math Overview: [`math.md`](math.md) · Full Derivations: [`math_details.md`](math_details.md) · Lean 4 Proofs (`64 / 64`): [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)*

All numbers in this document are generated verbatim from the five certified CSV artifacts in `results/` produced by `bench_bobcat --full` on an idle pinned **AMD Ryzen Threadripper 9980X** (`Zen 5`, `GCC 13.3.0 -O3`, `BOBCAT_TEST_HOOKS=OFF`, `PGO=OFF`, pinned `CPU 16`, `0` OS thread migrations, `0` hot-path heap allocations, active ISA `AVX512_GFNI`).

---

## 1. Single-Core Latency & Tail Profile (`results/latency.csv`)

Every Bobcat soft-decision call below measures the **full end-to-end verified API** (ingest, proposal search, wire re-encoding, `bobcat_verify` gating, and staged commit) against matched single-core scalar/float baselines (`690` rows across `27` cells, `15` timed blocks per cell, `0` heap allocations).

![Bobcat Single-Core Latency and Tail Profile](docs/charts/bobcat_latency_overview.png)

| Workload | Bobcat Median (`p50`) | Bobcat `p99` | Cycles / Job | Matched Reference | Speedup |
| :--- | ---: | ---: | ---: | ---: | ---: |
| Quantize 128 (`Q12 -> Q8`) | **19.3 ns** | 19.0 ns | 62 | 111 ns | **5.7×** |
| Verify 64-Candidate Posterior | **224 ns** | 228 ns | 717 | 12.1 µs | **54.0×** |
| QR `RS(26,19)` Hard (`B=1`) | **141 ns** | 149 ns | 451 | 697 ns | **4.9×** |
| QR `RS(26,19)` Hard (`B=64`/word) | **12.6 ns** | 12.0 ns | 40 | 742 ns | **58.8×** |
| QR `RS(44,28)` Hard (`B=1`) | **227 ns** | 226 ns | 724 | 3.14 µs | **13.9×** |
| QR `RS(44,28)` Hard (`B=64`/word) | **23.4 ns** | 23.0 ns | 75 | 3.25 µs | **138.9×** |
| DataMatrix `RS(60,36)` Hard (`B=1`) | **298 ns** | 297 ns | 952 | 7.34 µs | **24.6×** |
| DataMatrix `RS(60,36)` Hard (`B=64`/word) | **38.7 ns** | 39.0 ns | 124 | 7.50 µs | **193.9×** |
| Cimbar `RS(155,125)` Hard (`B=1`) | **451 ns** | 453 ns | 1,439 | 26.4 µs | **58.6×** |
| Cimbar `RS(155,125)` Hard (`B=64`/word) | **92.4 ns** | 94.0 ns | 295 | 26.8 µs | **289.9×** |
| QR `RS(44,28)` 64-Lane GMD-Chase | **2.92 µs** | 2.98 µs | 9,344 | 197.2 µs | **67.4×** |
| QR Format `(30,5)` 2-Copy ML | **516 ns** | 527 ns | 1,649 | 4.32 µs | **8.4×** |
| M17 Golay `(24,12)` Turyn ML | **1.49 µs** | 1.49 µs | 4,773 | 210.6 µs | **141.0×** |
| Viterbi `K=7` (`1024b`) Soft | **7.86 µs** | 7.95 µs | 25,100 | 144.8 µs | **18.4×** |
| WAVA `K=9` `(128,64)` 4-Pass | **3.66 µs** | 3.66 µs | 11,683 | 133.6 µs | **36.5×** |
| FM0 Trellis MLSE (`128b`) | **1.04 µs** | 1.05 µs | 3,338 | 3.21 µs | **3.1×** |
| `eBCH(128,64)` MRB OSD-2 | **13.4 µs** | 13.5 µs | 42,972 | 574.6 µs | **42.7×** |
| `eBCH(128,64)` MRB OSD-3 | **74.5 µs** | 75.0 µs | 238,005 | — | — |
| FT8 `(174,91)` Layered BP-25 | **1.66 µs** | 1.67 µs | 5,295 | 225.7 µs | **136.2×** |
| FT8 `(174,91)` Hybrid BP+OSD-2 | **2.12 µs** | 2.17 µs | 6,785 | — | — |
| CCSDS `TC128` `(128,64)` BP+OSD-3 | **2.76 µs** | 2.76 µs | 8,820 | — | — |
| FreeDV `DATAC0` `(256,112)` OSD-2 | **3.20 µs** | 3.23 µs | 10,214 | — | — |
| HF QRN Blanking (`16×32`) | **370 ns** | 383 ns | 1,181 | 1.26 µs | **3.4×** |
| HF IR-HARQ (`k=512`, 2 RVs) | **55.2 µs** | 56.8 µs | 176,465 | — | — |
| BLE Coded `S=2` (`128b`, List-8) | **3.76 µs** | 3.84 µs | 12,028 | — | — |
| RFID Gen2 EPC FM0 (List-16) | **12.9 µs** | 12.9 µs | 41,161 | — | — |
| ADS-B DF17 14-Col Elimination (opt-in) | **4.99 µs** | 5.22 µs | 15,954 | — | — |

---

## 2. Verified AWGN Soft-Decision Coding Gains (`results/quality.csv`)

Every pair compares Bobcat's verified soft decoder against its matched hard-decision or plain-BP baseline across seeded coherent AWGN frames (`N = 4,500` frames per SNR point, `458` total rows). All **`18 / 18`** profile pairs deliver strictly positive verified sensitivity gain at `FER = 0.01` (`log10(FER)` interpolation after isotonic monotonicity smoothing matching `bench/scripts/plot_bobcat_benchmarks.py`).

![Bobcat Verified AWGN Coding Gains](docs/charts/bobcat_coding_gains.png)

| Profile & Baseline Comparison | Bobcat @ `FER=0.01` | Baseline @ `FER=0.01` | Sensitivity Gain | Frames / Pt |
| :--- | ---: | ---: | ---: | ---: |
| RFID Gen2 EPC List-16 vs Pair Slicer | **5.50 dB** | 5.50 dB | **+0.00 dB** | 4,500 |
| WAVA `K=9` `(128,64)` Soft vs Hard Circular | **1.00 dB** | 1.00 dB | **+0.00 dB** | 4,500 |
| QR `1-H` `(208,72)` Bit OSD-2 vs Byte RS | **1.50 dB** | 1.50 dB | **+0.00 dB** | 4,500 |
| BLE Coded `S=2` List-16 vs Hard | **3.00 dB** | 3.00 dB | **+0.00 dB** | 4,500 |
| ADS-B DF17 Soft Repair vs Hard CRC-24 (opt-in) | **4.00 dB** | 4.00 dB | **+0.00 dB** | 4,500 |
| QR Format `(30,5)` 2-Copy ML vs Hard | **1.00 dB** | 1.00 dB | **+0.00 dB** | 4,500 |
| QR Version `(36,6)` 2-Copy ML vs Hard | **1.00 dB** | 1.00 dB | **+0.00 dB** | 4,500 |
| `eBCH(128,64)` OSD-3 vs Hard BDD (`t=10`) | **1.00 dB** | 1.00 dB | **+0.00 dB** | 4,500 |
| FM0 (`128b`) Trellis MLSE vs Pair Slicer | **5.00 dB** | 5.00 dB | **+0.00 dB** | 4,500 |
| HF Control `(128,64)` WAVA vs Hard | **1.50 dB** | 1.50 dB | **+0.00 dB** | 4,500 |
| Viterbi `K=7` (`144b`) Soft vs Hard-Input | **1.50 dB** | 1.50 dB | **+0.00 dB** | 4,500 |
| CCSDS `TC128` `(128,64)` OSD-3 vs BP-25 | **1.00 dB** | 1.00 dB | **+0.00 dB** | 4,500 |
| M17 Golay `(24,12)` Turyn ML vs Hard (`t=3`) | **1.50 dB** | 1.50 dB | **+0.00 dB** | 4,500 |
| MSK144 `(128,80)` BP+OSD-2 vs BP-25 | **2.00 dB** | 2.00 dB | **+0.00 dB** | 4,500 |
| FT8 `(174,91)` BP+OSD-3 vs 25-Sweep BP | **1.00 dB** | 1.00 dB | **+0.00 dB** | 4,500 |
| QR `RS(44,28)` 64-Lane GMD-Chase vs Hard (`t=8`) | **3.50 dB** | 3.50 dB | **+0.00 dB** | 4,500 |
| FreeDV `DATAC0` `(256,112)` OSD-2 vs BP-25 | **1.00 dB** | 1.00 dB | **+0.00 dB** | 4,500 |
| POCSAG `(32,21)` Soft ML vs Hard (`t=2`) | **2.50 dB** | 2.50 dB | **+0.00 dB** | 4,500 |

---

## 3. Null-Noise ($`H_0`$) False-Acceptance Gate (`results/alarms.csv`)

Pure random sign noise (`0` signal) was fed into all 12 decoder families under their declared look budgets (`6,000,000` total trials). Bobcat's Neyman–Pearson and Forney posterior gate produced **`0`** false packet accepts, **`0`** false ACKs, and **`0`** unverified commits.

| Null-Noise Certification Cell | Trials | Looks | `fa_bits` | False Accepts | False ACKs | Unverified |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `H0_rs1b_soft_qr44` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_qr_header_format` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_golay_m17_cell` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_wava_k9_128` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_mlse_fm0_128` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_osd_ebch128_ord1` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_ldpc_ft8_folded` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_ldpc_datac0_bp` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_vara_ctrl_and_ack` | 500,000 | `16` | `24` | **0** | **0** | **0** |
| `H0_adsb_df17_repair` | 500,000 | `1` | `24` | **0** | **0** | **0** |
| `H0_ble_s2_128` | 500,000 | `2` | `20` | **0** | **0** | **0** |
| `H0_rfid_epc_fm0` | 500,000 | `2` | `20` | **0** | **0** | **0** |

---

## 4. Multi-Tier Runtime SIMD Scaling & Bit-Exact Parity (`results/isa_scaling.csv`, `results/golden.csv`)

Each SIMD backend compiles as an isolated translation unit with strict ISA flags (`-fno-exceptions -fno-rtti -fno-lto`, `0` baseline SIMD leaks, `0` `%zmm` or ARM64 `Q` spills). Across all **`12`** profile families and **`7`** x86-64 selectors (`Auto`, `Scalar`, `SSSE3`, `AVX2`, `AVX2_GFNI`, `AVX512`, `AVX512_GFNI`), **`43,008`** golden test cases produced **`0` bit mismatches**, **`0` VTC `stores_on_error`**, and **`0` hot-path allocations** (`1` unique output hash per kernel across all tiers).

![Bobcat Multi-Tier SIMD Scaling and Bit-Exact Parity](docs/charts/bobcat_isa_scaling.png)

| Kernel | `Scalar` | `SSSE3` | `AVX2` | `AVX2+GFNI` | `AVX-512` | `AVX-512+GFNI` | Speedup |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| RS(44,28) B=64 Hard | 2.38 µs | 664 ns | 305 ns | 36.7 ns | 232 ns | **23.8 ns** | **100.21×** |
| K=9 (128,64) 4-Pass WAVA | 78.5 µs | 17.5 µs | 8.27 µs | 8.25 µs | 3.76 µs | **3.76 µs** | **20.86×** |
| HF IR-HARQ (k=512) 2-RV | 273.5 µs | 72.6 µs | 59.6 µs | 59.7 µs | 54.1 µs | **54.7 µs** | **5.00×** |
| M17 Golay (24,12) Turyn ML | 1.48 µs | 1.17 µs | 453 ns | 460 ns | 461 ns | **436 ns** | **3.39×** |
| HF QRN Blanking (16x32) | 1.14 µs | 861 ns | 493 ns | 490 ns | 421 ns | **418 ns** | **2.73×** |
| eBCH(128,64) MRB OSD-2 | 29.2 µs | 17.5 µs | 14.6 µs | 14.5 µs | 14.0 µs | **13.9 µs** | **2.10×** |
| FT8 (174,91) Layered BP-25 | 2.88 µs | 3.17 µs | 1.59 µs | 1.60 µs | 1.64 µs | **1.67 µs** | **1.73×** |
| BLE Coded S=8 (128b, List-8) | 7.34 µs | 5.32 µs | 4.37 µs | 4.39 µs | 4.22 µs | **4.29 µs** | **1.71×** |
| Quantize + 64-Cand Verify | 547 ns | 406 ns | 382 ns | 382 ns | 346 ns | **346 ns** | **1.58×** |
| ADS-B DF17 14-Col Repair | 5.12 µs | 4.93 µs | 4.95 µs | 4.89 µs | 4.98 µs | **4.95 µs** | **1.03×** |

---

## 5. Reproducing the Certification Suite

For ARM runs, record the host, compiler, CPU affinity and active selector separately. Count a batch of 64 as one timed call and 64 codewords for throughput. The [NEON implementation notes](code_math.md) describe the kernels. Host-specific results belong in separate output directories so the certified grids retain their original provenance.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_BUILD_BENCH=ON -DBOBCAT_TEST_HOOKS=OFF -DBOBCAT_WARNINGS_AS_ERRORS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Run full pinned single-core benchmark & certification suite
./build/bench/bench_bobcat --full --cpu 16 --out-dir results

# Enforce all latency, AWGN coding-gain, H0 alarm, golden, and ABI gates
python3 -B scripts/verify_perf_gates.py --self-test --check-source . \
  --baseline-dir results --candidate-dir results

# Regenerate all 3 publication charts (zero warnings)
python3 -B -W error::UserWarning bench/scripts/plot_bobcat_benchmarks.py \
  --input-dir results --out-dir docs/charts \
  --host-label "AMD Ryzen Threadripper 9980X, AVX-512+GFNI"
```
