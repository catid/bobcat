# Bobcat (`BOBCAT_1.0`) — Certified Benchmarks & Verification Evidence

*Overview: [`README.md`](README.md) · Math Overview: [`math.md`](math.md) · Full Derivations: [`math_details.md`](math_details.md) · Lean 4 Proofs (`64 / 64`): [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)*

All numbers in this document are generated verbatim from the six certified CSV artifacts in `results/` (`0` hot-path heap allocations, `BOBCAT_TEST_HOOKS=OFF`, `PGO=OFF`): Sections 1, 2, and 4 report the pinned **AMD Ryzen Threadripper 9980X** (`Zen 5`, `GCC 13.3.0 -O3`, pinned `CPU 16`, `AVX512_GFNI`) baseline artifacts; Section 3 reports the **`147,849,216`**-trial `bench_bobcat --certify-h0` null-noise campaign (`0c94fe062da4`); and Section 5 reports the 20-workload out-of-tree OSS competitor shootout (`0c94fe062da4`, pinned `CPU 40`, `AVX512_GFNI`).

---

## 1. Single-Core Latency & Tail Profile (`results/latency.csv`)

Every Bobcat soft-decision call below measures the **full end-to-end verified API** (ingest, proposal search, wire re-encoding, `bobcat_verify` gating, and staged commit) against matched single-core scalar/float baselines (`690` rows across `27` cells, `15` timed blocks per cell, `0` heap allocations). *(Note: seven unrounded rows in this pinned 9980X baseline CSV — five visible after display rounding: Quantize 128, QR26 `B=64`, QR44 `B=1`/`B=64`, and DataMatrix60 `B=1`, plus WAVA `K=9` and `TC128` rounding to equality — reflect the legacy sub-batch-mean `p99` estimator `--legacy-v100-bench` pending Slot-4 9980X regeneration; `v1.0.1` `bench_bobcat` defaults to per-call `rdtscp` `p99` as shown in §5.)*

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
| M17 Golay `(24,12)` Soft ML (Analytic Gate, 64-ref) | **1.49 µs** | 1.49 µs | 4,773 | 210.6 µs | **141.0×** |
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
| RFID Gen2 EPC List-16 vs Pair Slicer | **7.44 dB** | 12.55 dB | **+5.11 dB** | 4,500 |
| WAVA `K=9` `(128,64)` Soft vs Hard Circular | **2.85 dB** | 7.36 dB | **+4.51 dB** | 4,500 |
| QR `1-H` `(208,72)` Bit OSD-2 vs Byte RS | **3.35 dB** | 7.85 dB | **+4.50 dB** | 4,500 |
| BLE Coded `S=2` List-16 vs Hard | **7.16 dB** | 10.53 dB | **+3.36 dB** | 4,500 |
| ADS-B DF17 Soft Repair vs Hard CRC-24 (opt-in) | **6.17 dB** | 9.51 dB | **+3.34 dB** | 4,500 |
| QR Format `(30,5)` 2-Copy ML vs Hard | **4.53 dB** | 7.69 dB | **+3.16 dB** | 4,500 |
| QR Version `(36,6)` 2-Copy ML vs Hard | **4.03 dB** | 7.16 dB | **+3.13 dB** | 4,500 |
| `eBCH(128,64)` OSD-3 vs Hard BDD (`t=10`) | **2.26 dB** | 5.04 dB | **+2.78 dB** | 4,500 |
| FM0 (`128b`) Trellis MLSE vs Pair Slicer | **9.64 dB** | 12.01 dB | **+2.37 dB** | 4,500 |
| HF Control `(128,64)` WAVA vs Hard | **2.13 dB** | 4.15 dB | **+2.02 dB** | 4,500 |
| Viterbi `K=7` (`144b`) Soft vs Hard-Input | **3.61 dB** | 5.35 dB | **+1.74 dB** | 4,500 |
| CCSDS `TC128` `(128,64)` OSD-3 vs BP-25 | **2.33 dB** | 3.56 dB | **+1.23 dB** | 4,500 |
| M17 Golay `(24,12)` Turyn ML vs Hard (`t=3`) | **3.90 dB** | 5.12 dB | **+1.22 dB** | 4,500 |
| MSK144 `(128,80)` BP+OSD-2 vs BP-25 | **2.44 dB** | 3.59 dB | **+1.15 dB** | 4,500 |
| FT8 `(174,91)` BP+OSD-3 vs 25-Sweep BP | **2.21 dB** | 3.11 dB | **+0.90 dB** | 4,500 |
| QR `RS(44,28)` 64-Lane GMD-Chase vs Hard (`t=8`) | **5.46 dB** | 6.12 dB | **+0.66 dB** | 4,500 |
| FreeDV `DATAC0` `(256,112)` OSD-2 vs BP-25 | **2.32 dB** | 2.78 dB | **+0.46 dB** | 4,500 |
| POCSAG `(32,21)` Soft ML vs Hard (`t=2`) | **5.60 dB** | 6.02 dB | **+0.42 dB** | 4,500 |

---

## 3. Null-Noise ($`H_0`$) False-Acceptance Gate (`results/alarms.csv`)

Pure random noise (`0` data signal across **`147,849,216`** independent trials in `17` canonical suites via `bench_bobcat --certify-h0`, with deterministic per-trial chunked SHA-256 input and 11-byte decision provenance) was fed into all 12 decoder families under their declared look budgets: `92,798,976` zero-mean reference exposures (`37,748,736` across the 12 single-law suites — `gaussian_q8_null`, `impulsive_5pct_12x_null`, and `3,145,728` `dc_biased_data_unbiased_ref_null` trials adding `+256` Q8 DC bias to data LLRs alongside unbiased zero-mean references — plus `55,050,240` even-indexed zero-mean trials in the 5 mixed VARA/ADS-B suites) plus `55,050,240` post-trigger constant-reference exposures on odd-indexed trials (`29,884,416` odd VARA trials with `+2800` Q8 post-sync references under `gaussian_q8_50pct_sync2800_ref_null` and `25,165,824` odd ADS-B trials with `+3200` Q8 preamble-trigger references under `gaussian_q8_50pct_trig3200_ref_null`, testing null-data false acceptance both before and after sync/preamble acquisition). Bobcat's Neyman–Pearson and Forney posterior gate produced **`0`** false packet accepts, **`0`** false ACKs, and **`0`** unverified commits.

| Null-Noise Certification Cell | Law | Trials | Looks | `fa_bits` | `calibration_id` | False Accepts | False ACKs | Unverified |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `H0_rs1b_soft_qr44` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `0x57e62290` | **0** | **0** | **0** |
| `H0_qr_header_format` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `analytic` | **0** | **0** | **0** |
| `H0_golay_m17_cell` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `0x177de961` | **0** | **0** | **0** |
| `H0_wava_k9_128` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `analytic` | **0** | **0** | **0** |
| `H0_mlse_fm0_128` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `analytic` | **0** | **0** | **0** |
| `H0_osd_ebch128_ord1` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `0x8459be5b` | **0** | **0** | **0** |
| `H0_ldpc_ft8_folded` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `analytic` | **0** | **0** | **0** |
| `H0_ldpc_datac0_bp` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `0x37310079` | **0** | **0** | **0** |
| `H0_ldpc_ft8_impulsive_qrn` | `impulsive_5pct_12x_null` | 3,145,728 | `2` | `20` | `analytic` | **0** | **0** | **0** |
| `H0_ldpc_ft8_ref_dcbias` | `dc_biased_data_unbiased_ref_null` | 3,145,728 | `2` | `20` | `0x52c6f17a` | **0** | **0** | **0** |
| `H0_vara_ctrl_wava` | `gaussian_q8_50pct_sync2800_ref_null` | 50,331,648 | `16` | `24` | `analytic` | **0** | **0** | **0** |
| `H0_vara_ctrl_ebch` | `gaussian_q8_50pct_sync2800_ref_null` | 3,145,728 | `16` | `24` | `analytic` | **0** | **0** | **0** |
| `H0_vara_bulk_combine_decode` | `gaussian_q8_50pct_sync2800_ref_null` | 3,145,728 | `40` | `24` | `analytic` | **0** | **0** | **0** |
| `H0_vara_ack` | `gaussian_q8_50pct_sync2800_ref_null` | 3,145,728 | `40` | `24` | `analytic` | **0** | **0** | **0** |
| `H0_adsb_df17_repair` | `gaussian_q8_50pct_trig3200_ref_null` | 50,331,648 | `1` | `24` | `analytic` | **0** | **0** | **0** |
| `H0_ble_s2_128` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `analytic` | **0** | **0** | **0** |
| `H0_rfid_epc_fm0` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `analytic` | **0** | **0** | **0** |

---

## 4. Multi-Tier Runtime SIMD Scaling & Bit-Exact Parity (`results/isa_scaling.csv`, `results/golden.csv`)

Each SIMD backend compiles as an isolated translation unit with strict ISA flags (`-fno-exceptions -fno-rtti -fno-lto`, `0` baseline SIMD leaks, `0` `%zmm` or ARM64 `Q` spills). Across all **`12`** profile families and **`7`** x86-64 selectors (`Auto`, `Scalar`, `SSSE3`, `AVX2`, `AVX2_GFNI`, `AVX512`, `AVX512_GFNI`), **`43,008`** golden test cases produced **`0` bit mismatches**, **`0` VTC `stores_on_error`**, and **`0` hot-path allocations** (`1` unique output hash per kernel across all `7` x86-64 selectors; baseline `ARMv8.0-A NEON` bit-exact equivalence across all `8` runtime selectors is verified on `aarch64` via `test_cross_isa` and the ARM64 CTest suite).

![Bobcat Multi-Tier SIMD Scaling and Bit-Exact Parity](docs/charts/bobcat_isa_scaling.png)

| Kernel | `Scalar` | `SSSE3` | `AVX2` | `AVX2+GFNI` | `AVX-512` | `AVX-512+GFNI` | Speedup |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| RS(44,28) B=64 Hard | 2.38 µs | 664 ns | 305 ns | 36.7 ns | 232 ns | **23.8 ns** | **100.21×** |
| K=9 (128,64) 4-Pass WAVA | 78.5 µs | 17.5 µs | 8.27 µs | 8.25 µs | 3.76 µs | **3.76 µs** | **20.86×** |
| HF IR-HARQ (k=512) 2-RV | 273.5 µs | 72.6 µs | 59.6 µs | 59.7 µs | 54.1 µs | **54.7 µs** | **5.00×** |
| M17 Golay (24,12) Soft ML (Cell Gate, 64-ref) | 1.48 µs | 1.17 µs | 453 ns | 460 ns | 461 ns | **436 ns** | **3.39×** |
| HF QRN Blanking (16x32) | 1.14 µs | 861 ns | 493 ns | 490 ns | 421 ns | **418 ns** | **2.73×** |
| eBCH(128,64) MRB OSD-2 | 29.2 µs | 17.5 µs | 14.6 µs | 14.5 µs | 14.0 µs | **13.9 µs** | **2.10×** |
| FT8 (174,91) Layered BP-25 | 2.88 µs | 3.17 µs | 1.59 µs | 1.60 µs | 1.64 µs | **1.67 µs** | **1.73×** |
| BLE Coded S=8 (128b, List-8) | 7.34 µs | 5.32 µs | 4.37 µs | 4.39 µs | 4.22 µs | **4.29 µs** | **1.71×** |
| Quantize + 64-Cand Verify | 547 ns | 406 ns | 382 ns | 382 ns | 346 ns | **346 ns** | **1.58×** |
| ADS-B DF17 14-Col Repair | 5.12 µs | 4.93 µs | 4.95 µs | 4.89 µs | 4.98 µs | **4.95 µs** | **1.03×** |

---

## 5. Out-of-Tree Real Open-Source Competitor Shootout (`results/oss_competitors.csv`)

To complement the matched internal scalar/float baselines above, `bench/scripts/run_oss_shootout.py` benchmarks **`libbobcat.so`** (`c8f1606de4b0`) out-of-process against **10 pinned open-source FEC and domain libraries** compiled at `-O3 -march=native` in an isolated `/tmp/bobcat_competitors` sandbox (zero GPL/LGPL linkage into Bobcat; strictly classic patent-clean codes only): `aff3ct/aff3ct` (`MIT`, `89800611`), `Opendigitalradio/ka9q-fec` (`LGPL-2.1+`, `8b843ea0`), `quiet/libcorrect` (`BSD-3-Clause`, `ee82e667`), `kgoba/ft8_lib` (`MIT`, `9fec6ca3`), `drowe67/codec2` (`LGPL-2.1`, `e04e2e5a`), `M17-Project/libm17` (`GPL-2.0`, `c749bb40`), `zxing-cpp/zxing-cpp` (`Apache-2.0`, `e6498184`), `dlbeer/quirc` (`ISC`, `92ebeb54`), `dmtx/libdmtx` (`BSD-2-Clause`, `55720382`), and `flightaware/dump1090` (`GPL-2.0+`, `465e0633`). Each 64-frame vector bank uses deterministic decoder-independent seeded synthesis matched to the workload class (single-draw Box–Muller AWGN on noisy LDPC and Viterbi/WAVA banks; controlled two-error perturbation on QR Format (Gaussian magnitude perturbation plus one forced bit flip per 15-bit copy); uniform $`t`$-symbol / bounded soft-reliability perturbations on hard RS, soft RS/Golay/eBCH, and clean LDPC banks; and `dump1090`-compatible 2-bit error pairs on ADS-B DF17), measured over `512` single-call `rdtscp` samples on pinned Threadripper core `40` (`AVX512_GFNI`) with build-time `build_manifest.json` binary-to-checkout SHA verification, lossless preregistered `DecoderCellSpec` policies, `0` wrong frames across all Bobcat rows, and bit-exact `decoded_sha256` parity across all `64/64`-accepted rows.

| Workload (`64` Seeded Frames) | Bobcat (`B=1` / `B=64`) | Bobcat `p50` (`p99`) | Fastest `B=1` OSS Competitor (Repo & ISA) | OSS `p50` (`p99`) | `B=1` Speedup, Acceptance & Scope Note |
| :--- | :--- | ---: | :--- | :--- | :--- |
| `viterbi_k7_1024_soft` | `bobcat` | **11.86 µs** (14.23 µs) | `aff3ct_viterbi_intra_mipp` (`aff3ct`, `AVX-512-MIPP`) | 8.61 µs (8.68 µs) | Verified `bobcat_verify` gate (`64/64`; `2.10×` vs `libcorrect`, `4.62×` vs `ka9q-fec`; unverified MIPP `0.73×`) |
| `wava_k9_64_soft` | `bobcat` | **6.83 µs** (7.10 µs) | `libcorrect_viterbi_k9_sse41` (`libcorrect`, `SSE4.1`) | 8.04 µs (8.22 µs) | **`1.18×`** vs `libcorrect` (`14.9×` vs `ka9q-fec`, `33.9×` vs `aff3ct`; `64/64` verified) |
| `ldpc_ft8_174_91_clean` | `bobcat_bp25` | **1.77 µs** (1.83 µs) | `ft8_lib_bp_decode` (`ft8_lib`, `AVX-512-autovec`) | 240.4 ns (310.5 ns) | Full `bobcat_verify` + sync gate (`2.66×` vs `ft8_lib_ldpc`, `1.13×` vs `aff3ct` `B=1`; unverified early-exit `ft8_lib_bp` `0.14×`) |
| `ldpc_ft8_174_91_noisy` | `bobcat_bp25` | **1.78 µs** (2.33 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 2.40 µs (4.67 µs) | **`1.35×`** vs `aff3ct` `B=1` (**`1.92×`** vs `ft8_lib_bp`, **`3.02×`** vs `ft8_lib_ldpc`; `64/64` verified) |
| `ldpc_datac0_256_112_clean` | `bobcat_bp25` | **3.31 µs** (3.37 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 3.76 µs (4.35 µs) | **`1.14×`** vs `aff3ct` `B=1` (**`4.16×`** vs `codec2_mpdecode`) |
| `ldpc_datac0_256_112_noisy` | `bobcat_bp25` | **3.31 µs** (4.85 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 5.28 µs (10.96 µs) | **`1.59×`** vs `aff3ct` `B=1` (**`15.8×`** vs `codec2_mpdecode`; Bobcat `64/64` vs `codec2` `63/64`) |
| `ldpc_hra112_224_112_clean` | `bobcat_bp25` | **2.80 µs** (2.86 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 2.54 µs (2.93 µs) | Verified `bobcat_verify` gate (**`3.06×`** vs `codec2_mpdecode`; unverified `aff3ct` `B=1` `0.91×`) |
| `ldpc_hra112_224_112_noisy` | `bobcat_bp25` | **2.80 µs** (4.26 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 3.27 µs (6.49 µs) | **`1.17×`** vs `aff3ct` `B=1` (**`11.7×`** vs `codec2_mpdecode`; Bobcat `64/64` vs `codec2` `63/64`) |
| `ldpc_tc128_128_64_clean` | `bobcat_bp25` | **1.48 µs** (1.56 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 1.97 µs (2.23 µs) | **`1.33×`** vs `aff3ct` `B=1` + `bobcat_verify` gate (`64/64`) |
| `ldpc_tc128_128_64_noisy` | `bobcat_bp25` | **1.48 µs** (2.13 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 2.07 µs (4.56 µs) | **`1.40×`** vs `aff3ct` `B=1` (`64/64` verified; OSD-3 rescue ready) |
| `golay_m17_24_12_soft` | `bobcat` | **550.8 ns** (580.9 ns) | `libm17_golay24_sdecode` (`libm17`, `POPCNT-SWAR`) | 190.3 ns (490.7 ns) | **`478.5×`** vs `aff3ct` soft ML (`libm17` `190.3 ns` is unverified 4-bit LUT without `H0` gate; `0.35×`) |
| `ebch_128_64_soft` | `bobcat_osd2` | **22.64 µs** (25.60 µs) | `aff3ct_chase_fast_p4` (`aff3ct`, `AVX-512-MIPP`) | 50.08 µs (55.70 µs) | **`2.21×`** vs `aff3ct` Chase-`p=4` (full MRB OSD-2 + `bobcat_verify`, `64/64`) |
| `qr_format_30_5` | `bobcat` | **781.2 ns** (841.3 ns) | `zxing_qr_format` (`zxing-cpp`, `AVX2-autovec`) | 200.3 ns (220.3 ns) | Soft 2-copy ML + `bobcat_verify` (`zxing`/`quirc` are hard-sliced 32-entry syndrome LUTs; `0.26×`) |
| `rs_qr_26_19_hard` | `bobcat` (`B=64`: `12.7 ns`/w) | **180.3 ns** (190.3 ns) | `ka9q_decode_rs_char` (`ka9q-fec`, `Scalar`) | 901.4 ns (941.4 ns) | **`5.00×`** `B=1` (**`71.0×`** at `B=64` vs `ka9q_decode_rs_char`) |
| `rs_qr_44_28_hard` | `bobcat` (`B=64`: `24.1 ns`/w) | **260.4 ns** (270.4 ns) | `ka9q_decode_rs_char` (`ka9q-fec`, `Scalar`) | 2.47 µs (3.10 µs) | **`9.50×`** `B=1` (**`102.6×`** at `B=64` vs `ka9q_decode_rs_char`) |
| `rs_qr_44_28_soft` | `bobcat_chase64` | **3.53 µs** (4.00 µs) | `ka9q_decode_rs_char` (`ka9q-fec`, `Scalar`) | 1.98 µs (2.40 µs) | 64-hypothesis soft GMD-Chase + `bobcat_verify` (`+0.66 dB` gain; OSS rows are hard-only `t=8` BDD; `0.56×`) |
| `rs_dm_60_36_hard` | `bobcat` (`B=64`: `40.2 ns`/w) | **330.5 ns** (350.5 ns) | `libcorrect_rs` (`libcorrect`, `AVX2-autovec`) | 4.88 µs (5.62 µs) | **`14.8×`** `B=1` (**`121.3×`** at `B=64` vs `libcorrect_rs`; `17.2×` `B=1` / `141.3×` `B=64` vs `libdmtx`) |
| `rs_cimbar_155_125_hard` | `bobcat` (`B=64`: `103.3 ns`/w) | **570.9 ns** (600.9 ns) | `libcorrect_rs` (`libcorrect`, `AVX2-autovec`) | 7.28 µs (7.93 µs) | **`12.8×`** `B=1` (**`70.5×`** at `B=64` vs `libcorrect_rs`) |
| `rs_ccsds_255_223_hard` | `bobcat` (`B=64`: `158.7 ns`/w) | **861.3 ns** (911.4 ns) | `ka9q_decode_rs_ccsds` (`ka9q-fec`, `Scalar`) | 11.85 µs (13.56 µs) | **`13.8×`** `B=1` (**`74.7×`** at `B=64` vs `ka9q_decode_rs_ccsds`) |
| `adsb_df17_112_2err` | `bobcat` | **8.24 µs** (9.20 µs) | `dump1090_crc24_fix2` (`dump1090`, `Scalar-LUT`) | 40.1 ns (90.1 ns) | Full 14-col soft elimination + `F=24` `bobcat_verify` (`+3.34 dB` gain; `dump1090` is hard 2-bit CRC LUT) |

*Architectural scope note:* Every Bobcat soft-decision call above executes full wire re-encoding, `bobcat_verify` Neyman–Pearson $`H_0`$ false-acceptance and Bayesian posterior gating, and staged `VTC` commit, whereas OSS decoders emit raw unverified codeword or hard-LUT decisions (`aff3ct` additionally offers a 16-frame inter-frame SIMD batch mode `aff3ct_ldpc_onms_inter_b16` recorded in `results/oss_competitors.csv` at `137.7–433.2 ns`/frame when 16 independent LDPC frames are buffered simultaneously).

---

## 6. Reproducing the Certification Suite

For ARM runs, record the host, compiler, CPU affinity and active selector separately. Count a batch of 64 as one timed call and 64 codewords for throughput. The [NEON implementation notes](code_math.md) describe the kernels. Host-specific results belong in separate output directories so the certified grids retain their original provenance.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_BUILD_SHARED=ON -DBOBCAT_BUILD_BENCH=ON \
  -DBOBCAT_TEST_HOOKS=OFF -DBOBCAT_WARNINGS_AS_ERRORS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Run full pinned single-core benchmark + >= 3M/30M H0 null-noise certification suite
# (pass --alarms-only to refresh results/alarms.csv alone, or --legacy-v100-bench for v1.0.0 parity mode)
./build/bench/bench_bobcat --full --certify-h0 --cpu 16 --out-dir results

# Enforce non-regression against an immutable pinned baseline directory on Slot-4 hardware
# (passing --baseline-dir results --candidate-dir results in CI performs artifact schema,
# mandatory 17-suite H0 floor/inventory, and internal self-consistency validation)
python3 -B scripts/verify_perf_gates.py --self-test --check-source . --build-dir build \
  --baseline-dir results_pinned_main --candidate-dir results

# Regenerate all 3 publication charts (zero warnings)
python3 -B -W error::UserWarning bench/scripts/plot_bobcat_benchmarks.py \
  --input-dir results --out-dir docs/charts \
  --host-label "AMD Ryzen Threadripper 9980X, AVX-512+GFNI"

# Build out-of-tree OSS competitors in /tmp/bobcat_competitors & run 20-workload shootout on pinned core 40
bash bench/scripts/fetch_and_build_competitors.sh --sandbox /tmp/bobcat_competitors --skip-bobcat --libbobcat build/libbobcat.so
python3 -B bench/scripts/run_oss_shootout.py --libbobcat build/libbobcat.so \
  --competitors-dir /tmp/bobcat_competitors --cpu 40 --out results/oss_competitors.csv
```
