# Bobcat (`BOBCAT_2.0`) — Certified Benchmarks & Verification Evidence

*Overview: [`README.md`](README.md) · Usage Guide: [`docs/USAGE.md`](docs/USAGE.md) · Math Overview: [`math.md`](math.md) · Full Derivations: [`math_details.md`](math_details.md) · SIMD & Kernel Notes: [`code_math.md`](code_math.md) · Lean 4 Proofs (`71 / 71`): [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)*

All numbers and embedded charts in Sections 1, 2, 3 (table), and 4 are computed directly from the certified **AMD Ryzen Threadripper 9980X** (`Zen 5`, `AVX512_GFNI`, `5.026 GHz` median settled single-core clock [`5,026,037 kHz` median across `latency.csv`, `4.971–5.045 GHz` range, `1.50%` spread, `0` core migrations], `0` hot-path heap allocations, `BOBCAT_TEST_HOOKS=OFF`, `PGO=OFF`; timed single-core runs pinned to `CPU 16`) verification bundle in `results/` (`latency.csv`, `quality.csv`, `alarms.csv`, `isa_scaling.csv`, `golden.csv`, built from `ca7a1754e6e1` and re-verified non-regressing on `BOBCAT_2.0`); Section 3.1 reports supplemental multi-hypothesis short-block & optical stacking runs executed directly by `test_golay_optical_batch`, and Section 3.2 reports single-core 9980X multi-ISA throughput and `221,184`-attempt $`H_0`$ null-noise verification (`0` false accepts) for the `BOBCAT_2.0` `BOBCAT_CODEC_TPC` and `BOBCAT_CODEC_QR_MODEL2` engines. Section 5 reports the 20-workload out-of-tree open-source competitor shootout (`results/oss_competitors.csv`, `c8f1606de4b0`, `AVX512_GFNI`). All `33 / 33` latency cells, `20 / 20` quality pairs, `18 / 18` H₀ null-noise suites (`0 / 150,994,944` false accepts), and `84 / 84` cross-ISA golden rows pass `scripts/verify_perf_gates.py`.

---

## 1. Single-Core Latency & Tail Profile (`latency.csv`)

Every Bobcat soft-decision decoder `A_*` call below measures the **full end-to-end verified API** (ingest, proposal search, wire re-encoding, `bobcat_verify` gating, and staged `VTC` commit)—with `A_quantize_128_q12_q8` measuring standalone BPSK quantization and `A_verify_64cand_analytic` measuring standalone `bobcat_verify` posterior/NP evaluation over 64 pre-scored candidates (excluding codec proposal search and wire re-encoding)—alongside two inner search-kernel benchmarks (`K_golay_turyn_ml` and `K_osd_qr1h_ord2`) against matched single-core scalar or floating-point reference implementations (`870` rows across `33` cells, `15` timed blocks per cell, `p50` as the median of per-block `ns/jobs` values, per-call timestamp-counter `p99` and `TSC ticks / job`, `0` heap allocations).

![Bobcat Single-Core Latency and Tail Profile](docs/charts/bobcat_latency_overview.png)

| Workload (`cell`) | Bobcat Median (`p50`) | Bobcat `p99` | TSC ticks / job | Matched Reference | Speedup |
| :--- | ---: | ---: | ---: | ---: | ---: |
| Quantize 128 `Q12 -> Q8` (`A_quantize_128_q12_q8`) | **14.5 ns** | 41.0 ns | 46 | 110.7 ns | **7.6×** |
| Verify 64 Pre-Scored Candidates, standalone (`A_verify_64cand_analytic`) | **203.1 ns** | 221.0 ns | 649 | 12.63 µs | **62.2×** |
| QR `RS(26,19)` Hard `B=1` (`A_rs1b_qr_26_19_b1`) | **130.8 ns** | 251.0 ns | 418 | 699.8 ns | **5.4×** |
| QR `RS(26,19)` Hard `B=64`/word (`A_rs1b_qr_26_19_b64`) | **12.2 ns** | 20.0 ns | 39 | 743.8 ns | **61.0×** |
| QR `RS(44,28)` Hard `B=1` (`A_rs1b_qr_44_28_b1`) | **201.7 ns** | 341.0 ns | 645 | 3.14 µs | **15.6×** |
| QR `RS(44,28)` Hard `B=64`/word (`A_rs1b_qr_44_28_b64`) | **23.1 ns** | 38.0 ns | 74 | 3.24 µs | **140.3×** |
| DataMatrix `RS(60,36)` Hard `B=1` (`A_rs1b_dm_60_36_b1`) | **272.1 ns** | 441.0 ns | 869 | 7.29 µs | **26.8×** |
| DataMatrix `RS(60,36)` Hard `B=64`/word (`A_rs1b_dm_60_36_b64`) | **37.6 ns** | 61.0 ns | 120 | 7.45 µs | **198.2×** |
| Cimbar `RS(155,125)` Max-Radius `B=1` (`A_rs1b_cimbar_155_125_b1`) | **440.9 ns** | 722.0 ns | 1,409 | 26.40 µs | **59.9×** |
| Cimbar `RS(155,125)` Max-Radius `B=64`/word (`A_rs1b_cimbar_155_125_b64`) | **86.7 ns** | 139.0 ns | 277 | 26.75 µs | **308.5×** |
| Cimbar `RS(155,125)` Clean `B=1` (`A_rs1b_cimbar_155_125_clean_b1`) | **130.4 ns** | 221.0 ns | 417 | 10.60 µs | **81.3×** |
| Cimbar `RS(155,125)` Clean `B=64`/word (`A_rs1b_cimbar_155_125_clean_b64`) | **18.4 ns** | 30.0 ns | 59 | 10.78 µs | **586.3×** |
| Cimbar `RS(155,125)` 64-Lane GMD-Chase (`A_rs1b_soft_cimbar_155_125`) | **6.62 µs** | 10.51 µs | 21,159 | 1.59 ms | **240.7×** |
| QR `RS(44,28)` 64-Lane GMD-Chase (`A_rs1b_soft_qr_44_28`) | **2.66 µs** | 4.26 µs | 8,501 | 197.49 µs | **74.2×** |
| QR Format `(30,5)` 2-Copy ML (`A_qr_header_format_2copy`) | **373.1 ns** | 651.0 ns | 1,192 | 4.35 µs | **11.7×** |
| M17 Golay `(24,12)` Soft ML Analytic Gate (`A_golay_m17_soft_ml`) | **1.45 µs** | 1.48 µs | 4,619 | 230.94 µs | **159.8×** |
| M17 Golay `(24,12)` Turyn ML Kernel (`K_golay_turyn_ml`) | **20.78 ns** | 61.0 ns | 66 | 228.59 µs | **11,001.6×** |
| Viterbi `K=7` `1024b` Soft (`A_viterbi_k7_1024_l1`) | **6.13 µs** | 10.17 µs | 19,574 | 141.42 µs | **23.1×** |
| WAVA `K=9` `(128,64)` 4-Pass (`A_wava_k9_64_4pass`) | **2.28 µs** | 3.71 µs | 7,284 | 126.37 µs | **55.4×** |
| FM0 Trellis MLSE `128b` (`A_mlse_fm0_128`) | **1.00 µs** | 1.66 µs | 3,201 | 3.24 µs | **3.2×** |
| `eBCH(128,64)` MRB OSD-2 (`A_osd_ebch128_ord2`) | **12.79 µs** | 20.01 µs | 40,879 | 578.94 µs | **45.3×** |
| `eBCH(128,64)` MRB OSD-3 (`A_osd_ebch128_ord3`) | **66.77 µs** | 105.30 µs | 213,324 | — | — |
| QR `1-H` `(208,72)` Bit OSD-2 Kernel (`K_osd_qr1h_ord2`) | **10.22 µs** | 16.20 µs | 32,650 | 48.07 µs | **4.7×** |
| FT8 `(174,91)` Layered BP-25 (`A_ldpc_ft8_bp25`) | **1.48 µs** | 2.40 µs | 4,722 | 9.61 µs | **6.5×** |
| FT8 `(174,91)` Multi-Iter BP-25 (`A_ldpc_ft8_bp25_multi`) | **3.67 µs** | 7.26 µs | 11,739 | 97.56 µs | **26.6×** |
| FT8 `(174,91)` Hybrid BP+OSD-2 (`A_ldpc_ft8_osd2`) | **1.92 µs** | 3.14 µs | 6,134 | — | — |
| CCSDS `TC128` `(128,64)` BP+OSD-3 (`A_ldpc_tc128_osd3`) | **1.24 µs** | 2.00 µs | 3,960 | — | — |
| FreeDV `DATAC0` `(256,112)` OSD-2 (`A_ldpc_datac0_osd2`) | **2.81 µs** | 4.62 µs | 8,983 | — | — |
| HF QRN Blanking `16×32` (`A_vara_qrn_16x32`) | **195.8 ns** | 341.0 ns | 626 | 1.12 µs | **5.7×** |
| HF IR-HARQ `k=512` 2-RV (`A_vara_ir_k512_2rv`) | **27.04 µs** | 45.12 µs | 86,390 | — | — |
| BLE Coded `S=2` `128b` List-8 (`A_ble_s2_128_l8`) | **3.60 µs** | 5.78 µs | 11,500 | — | — |
| RFID Gen2 EPC FM0 List-16 (`A_rfid_epc_fm0_l16`) | **13.07 µs** | 21.16 µs | 41,774 | — | — |
| ADS-B DF17 14-Col Elimination, opt-in (`A_adsb_df17_repair`) | **4.95 µs** | 7.96 µs | 15,818 | — | — |

---

## 2. AWGN Soft-Decision Coding Gains (`quality.csv`)

This suite evaluates **`19` verified public-API decoder comparisons plus `1` ungated search-only inner-kernel comparison** (`P_golay_m17_search`, which invokes the raw Turyn search and runner-up kernels directly without `bobcat_verify`) against matched hard-decision or `25`-sweep belief-propagation baselines across seeded coherent AWGN frames (`release_v2`, `N = 4,500` frames per SNR step, `514` rows; `P_adsb_df17` supplies a known `24`-bit address and confirmed-track flag in the offline evaluation fixture). Sensitivity gains at `FER = 0.01` subtract **unrounded** `log10(FER)` crossings after isotonic PAVA monotonicity smoothing (`bench/scripts/plot_bobcat_benchmarks.py`) before rounding each column independently to `0.01 dB`, so `Baseline - Bobcat` in the rounded columns may differ by `±0.01 dB` from the unrounded `Sensitivity Gain` column (for example, `12.53 - 7.36 = 5.17` vs `+5.16 dB`, `7.95 - 4.60 = 3.35` vs `+3.34 dB`, and `4.28 - 3.13 = 1.15` vs `+1.14 dB`).

![Bobcat Verified AWGN Coding Gains](docs/charts/bobcat_coding_gains.png)

| Profile & Baseline Comparison (`pair`) | Bobcat @ `FER=0.01` | Baseline @ `FER=0.01` | Sensitivity Gain | Wrong Decisions | Frames / Pt |
| :--- | ---: | ---: | ---: | ---: | ---: |
| RFID Gen2 EPC List-16 vs Pair Slicer (`P_rfid_epc_l16`) | **7.36 dB** | 12.53 dB | **+5.16 dB** | **0** | 4,500 |
| WAVA `K=9` `(128,64)` Soft vs Hard Circular (`P_wava_k9`) | **2.89 dB** | 7.65 dB | **+4.76 dB** | 18 | 4,500 |
| QR `1-H` `(208,72)` Bit OSD-2 vs Byte RS (`P_osd_qr1h`) | **3.44 dB** | 7.86 dB | **+4.42 dB** | 500 | 4,500 |
| BLE Coded `S=2` List-16 vs Hard (`P_ble_s2_l8`) | **7.12 dB** | 10.55 dB | **+3.43 dB** | **0** | 4,500 |
| QR Format `(30,5)` 2-Copy ML vs Hard (`P_qr_format_2copy`) | **4.60 dB** | 7.95 dB | **+3.34 dB** | 98 | 4,500 |
| ADS-B DF17 Soft Repair vs Hard CRC-24, opt-in (`P_adsb_df17`) | **6.21 dB** | 9.43 dB | **+3.22 dB** | **0** | 4,500 |
| QR Version `(36,6)` 2-Copy ML vs Hard (`P_qr_version_2copy`) | **4.15 dB** | 7.12 dB | **+2.97 dB** | 86 | 4,500 |
| `eBCH(128,64)` OSD-3 vs Hard BDD `t=10` (`P_osd_ebch128`) | **2.31 dB** | 4.97 dB | **+2.66 dB** | 34 | 4,500 |
| FM0 `(128b)` Trellis MLSE vs Pair Slicer (`P_mlse_fm0`) | **9.65 dB** | 11.86 dB | **+2.21 dB** | 192 | 4,500 |
| M17 Golay `(24,12)` Turyn Search vs Hard `t=3`, search-only (`P_golay_m17_search`) | **3.10 dB** | 5.07 dB | **+1.97 dB** | 751\* | 4,500 |
| M17 Golay `(24,12)` Public NP vs Matched-`H0` Hard `t=3` (`P_golay_m17_public_np`) | **3.15 dB** | 5.05 dB | **+1.90 dB** | 518 | 4,500 |
| Open HF Control `(128,64)` WAVA vs Hard (`P_vara_ctrl_wava`) | **2.16 dB** | 3.96 dB | **+1.80 dB** | **0** | 4,500 |
| Viterbi `K=7` `(144b)` Soft vs Hard-Input (`P_viterbi_k7`) | **3.63 dB** | 5.37 dB | **+1.74 dB** | 85 | 4,500 |
| M17 Golay `(24,12)` `16:1`-Odds vs Ungated Hard `t=3` (`P_golay_m17`) | **3.92 dB** | 5.17 dB | **+1.25 dB** | 60 | 4,500 |
| CCSDS `TC128` `(128,64)` OSD-3 vs BP-25 (`P_ldpc_tc128`) | **3.01 dB** | 4.20 dB | **+1.19 dB** | **0** | 4,500 |
| FreeDV `DATAC0` `(256,112)` OSD-2 vs BP-25 (`P_ldpc_datac0`) | **3.13 dB** | 4.28 dB | **+1.14 dB** | **0** | 4,500 |
| QR `RS(44,28)` 64-Lane GMD-Chase vs Hard `t=8` (`P_rs1b_qr44`) | **5.48 dB** | 6.19 dB | **+0.71 dB** | **0** | 4,500 |
| FT8 `(174,91)` BP+OSD-3 vs 25-Sweep BP (`P_ldpc_ft8`) | **2.69 dB** | 3.29 dB | **+0.60 dB** | **0** | 4,500 |
| POCSAG `(32,21)` Soft ML vs Hard `t=2` (`P_pocsag32`) | **5.66 dB** | 6.02 dB | **+0.36 dB** | 82 | 4,500 |
| MSK144 `(128,80)` BP+OSD-2 vs BP-25 (`P_ldpc_msk80`) | **3.58 dB** | 3.83 dB | **+0.25 dB** | **0** | 4,500 |

*\*`P_golay_m17_search` classifies raw inner-kernel Turyn search separation without invoking `bobcat_verify`; its `751` wrong decisions are ungated kernel outcomes rather than public API releases (`P_golay_m17_public_np` and `P_golay_m17` measure the verified public decoder).*

---

## 3. Null-Noise ($`H_0`$) False-Acceptance Gate (`alarms.csv`)

Under conditional joint sign independence, independent reference observations, and declared search look budget, `bobcat_verify` enforces $`2^{-\texttt{fa\_bits}}`$ false-accept ceilings. Pure random noise (`0` data signal across **`150,994,944`** independent attempts in `18` canonical suites via `bench_bobcat --certify-h0`, which restores initial CPU affinity across up to `16` workers with deterministic chunked SHA-256 input and decision provenance) was fed into all decoder families: `95,944,704` zero-mean reference exposures (`40,894,464` across the 13 single-law suites — `gaussian_q8_null`, `impulsive_5pct_12x_null`, and `3,145,728` `dc_biased_data_unbiased_ref_null` trials adding `+256` Q8 DC bias to data LLRs alongside unbiased zero-mean references — plus `55,050,240` even-indexed zero-mean trials in the 5 mixed suites) and `55,050,240` post-trigger constant-reference exposures on odd-indexed trials (`29,884,416` odd HF trials with `+2800` Q8 post-sync references and `25,165,824` odd known-address, confirmed-track ADS-B fixture trials with `+3200` Q8 preamble-trigger references). All `18` suites recorded **`0`** false packet accepts and **`0`** unverified commits, and the dedicated `H0_vara_ack` suite recorded **`0`** false ACKs across `3,145,728` attempts (`ack_accepts = 0` across all rows).

| Null-Noise Certification Cell | Law | Trials | Looks | `fa_bits` | `calibration_id` | False Accepts | False ACKs | Unverified |
| :--- | :--- | ---: | ---: | ---: | :--- | ---: | ---: | ---: |
| `H0_rs1b_soft_qr44` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `0x57e62290` | **0** | **0** | **0** |
| `H0_qr_header_format` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `analytic` | **0** | **0** | **0** |
| `H0_golay_m17_cell` | `gaussian_q8_null` | 3,145,728 | `2` | `20` | `0x177de961` | **0** | **0** | **0** |
| `H0_golay_m17_public_np` | `gaussian_q8_null` | 3,145,728 | `1` | `20` | `analytic` | **0** | **0** | **0** |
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

### 3.1 Multi-Hypothesis Short-Block & Optical Stacking Certification (`test_golay_optical_batch --cert`)

In addition to the 18 canonical `results/alarms.csv` suites above, the standalone `test_golay_optical_batch --cert` harness (reported separately from `results/*.csv`) certifies multi-hypothesis `M17` `bobcat_short_decode_batch` (`BOBCAT_SHORT_ML`, balanced competing-look partition folding + Bonferroni `effective_looks` NP gating at `fa_bits = 24`, `odds_bits = 6`, zero-mean Gaussian `Q3` `width = 8` observations at $`\sigma = \sqrt{0.5}`$ paired with `128` independently sampled zero-mean Gaussian `Q3` reference observations) across **`12,000,000`** independent multi-look null-noise decisions (`3,000,000` decisions per cell, **`2,310,000,000`** raw hypothesis looks / **`3,465,000,000`** effective polarity looks, thread-count-independent full-tensor provenance digests over all `looks * 24` data bytes, all `128` reference bytes, trial index, and status, one-sided 95% empirical ceiling $`1 - 0.05^{1/3{,}000{,}000} = 9.986 \times 10^{-7} \lt 10^{-6}`$ per cell) with **`0`** false accepts and **`0`** caller-buffer/report mutations:

| Multi-Hypothesis `H0` Cell | Law (`Gaussian Q3`, $`\sigma = \sqrt{0.5}`$, `128` `Q3` noise refs) | Coset & Flags | Decisions | Raw Looks (`eff`) | `fa` / `odds` | Full-Tensor Digest | False Accepts | Mutations |
| :--- | :--- | :--- | ---: | ---: | :---: | :--- | ---: | ---: |
| `batch_L129_plain` | `gaussian_q3_null` (`width = 8`) | `coset = 0`, `flags = 0` | 3,000,000 | `129` (`129`) | `24` / `6` | `8ce382984e8f5c96` | **0** | **0** |
| `batch_L129_pol_inv` | `gaussian_q3_null` (`width = 8`) | `0x208104`, `POLARITY_INVARIANT \| ANTIPODAL_HALF_SPACE` | 3,000,000 | `129` (`258`) | `24` / `6` | `27793ab41c0abc31` | **0** | **0** |
| `batch_L256_plain` | `gaussian_q3_null` (`width = 8`) | `coset = 0`, `flags = 0` | 3,000,000 | `256` (`256`) | `24` / `6` | `e47025d57ff6b26f` | **0** | **0** |
| `batch_L256_pol_inv` | `gaussian_q3_null` (`width = 8`) | `0x208104`, `POLARITY_INVARIANT \| ANTIPODAL_HALF_SPACE` | 3,000,000 | `256` (`512`) | `24` / `6` | `c5ef45986053155e` | **0** | **0** |

Supplemental single-core pinned `AVX512_GFNI` microbenchmark (`9980X`, status-checked on every call via `taskset -c 16 ./build/test_golay_optical_batch --smoke --bench`, separate from `results/latency.csv`):
- **`bobcat_short_decode_batch` (`M17` `Golay(24,12)`, `coset = 0x208104`, `POLARITY_INVARIANT | ANTIPODAL_HALF_SPACE`, `Q3`, `fa_bits = 24`, `odds_bits = 8`, median of `501` eight-call block averages, payload & acceptance verified, competing-look partition fold + `bobcat_verify`):** `L = 129` (`258` effective looks) **`131.83 µs`** (`1.022 µs`/look); `L = 256` (`512` effective looks) **`260.06 µs`** (`1.016 µs`/look).
- **`bobcat_llr_accumulate` & `bobcat_llr_finalize_i8` (amortized per-call `p50`, computed as the median of `1,001` 8-call block averages across 8-frame bursts with `12.5%` glare-masked pixels, unsaturated `w = 4` vs saturated `w = 64`):** `N = 3,096` accumulate **`120.1 ns`** unsaturated / **`120.1 ns`** saturated, finalize **`111.4 ns`**; `N = 6,144` accumulate **`221.6 ns`** unsaturated / **`219.1 ns`** saturated, finalize **`172.8 ns`**.

### 3.2 `BOBCAT_2.0` Rectangular `eBCH` Turbo Product Codes (`TPC`) & `QR Model 2` (`V1..V40`)

Single-core **AMD Ryzen Threadripper 9980X** (`CPU 2` Gold core `5.421 GHz`; settled `CPU 16` throughput in brackets where noted, `0` hot-path heap allocations, `100%` cross-ISA bit-exact across all `6` `x86-64` tiers, `4` `ARM64 NEON` subtiers, and freestanding `WASM_SIMD128`) plus a `16`-thread **`221,184`-attempt** `fa_bits = 20` $`H_0`$ pure-noise gate across all four `TPC` profiles and `QR_Model2` `V1-L` / `V5-Q` / `V7-H` / `V40-H` (**`0` false accepts, `0` canary mutations, `0` allocations, `8 / 8 PASS`**):

| `BOBCAT_CODEC_TPC` Profile | Payload | `AVX-512+GFNI` Encode (`CPU 16`) | Hard Decode (`0` err / `(1,1)`) | Soft `3×3` (`8` half-iters, `p = 4`) | `AVX2` Enc / Soft | `Scalar` Enc / Soft |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| `BOBCAT_TPC_128X128` (`2 KiB` frame) | 1,597 B | **9.83 µs** (**1,299.2 Mb/s** [1,203.8 Mb/s]) | 19.10 / 20.65 µs | **4,878.4 µs** | 9.84 / 4,846.1 µs | 9.23 / 5,051.6 µs |
| `BOBCAT_TPC_128X128_CRC32C` (`2 KiB` frame) | 1,593 B | **12.19 µs** (**1,044.9 Mb/s** [969.5 Mb/s]) | 24.51 / 26.19 µs | **4,884.6 µs** | — | — |
| `BOBCAT_TPC_256X256` (`8 KiB` frame) | 7,141 B | **145.67 µs** (**392.1 Mb/s** [365.0 Mb/s]) | 357.4 / 375.3 µs | **27.01 ms** | — | 346.4 Mb/s (`CPU 16`) |
| `BOBCAT_TPC_256X256_CRC32C` (`8 KiB` frame) | 7,137 B | **155.68 µs** (**366.7 Mb/s** [339.3 Mb/s]) | 381.6 / 400.4 µs | **27.25 ms** | — | 324.5 Mb/s (`CPU 16`) |

| `BOBCAT_CODEC_QR_MODEL2` (`160 / 160` `V1..V40` Verified) | Payload & Blocks | Grid `AVX-512+GFNI` Encode | Grid `AVX-512+GFNI` Soft Decode | Grid `AVX2` Soft Decode | Grid `Scalar` Soft Decode | `AVX-512+GFNI` vs `Scalar` |
| :--- | :--- | ---: | ---: | ---: | ---: | ---: |
| `V1-L` (`21×21` grid; `CW` Enc `0.08 µs`, Dec `3.50 µs`) | 19 B (`1` blk) | **0.43 µs** (357.5 Mb/s) | **3.70 µs** (41.1 Mb/s) | 4.81 µs | 14.45 µs | **3.91×** |
| `V5-Q` (`37×37` grid, glare + flips) | 62 B (`4` unequal blks) | **2.28 µs** (`7.34×` vs `Scalar`) | **19.01 µs** | 40.16 µs | 215.16 µs | **11.32×** |
| `V7-H` (`45×45` grid, glare + flips) | 66 B (`5` unequal blks) | **3.07 µs** | **28.82 µs** | 80.43 µs | 482.20 µs | **16.73×** |
| `V20-M` (`97×97` grid, glare + flips) | 669 B (`16` blks) | **12.10 µs** (442.3 Mb/s) | **162.82 µs** | 327.9 µs | 2,000.7 µs | **12.29×** |
| `V40-H` (`177×177` + `16×16` glare; `CW` Enc `6.52 µs`, Dec `519.57 µs`) | 1,276 B (`81` unequal blks) | **38.91 µs** (262.3 Mb/s) | **542.13 µs** | 1,630.0 µs (`3.01×`) | 10,208.2 µs | **18.83×** |

---

## 4. Multi-Tier Runtime SIMD Scaling & Bit-Exact Parity (`isa_scaling.csv`, `golden.csv`)

Bobcat ships **`8` concrete ISA backends** (`Scalar` plus `7` SIMD backends: `SSSE3`, `AVX2`, `AVX2_GFNI`, `AVX512`, `AVX512_GFNI`, `ARMv8.0-A NEON` [with runtime-dispatched `PMULL` / `DotProd` / `SHA3` subtiers], and freestanding `WASM_SIMD128`) plus the `Auto` runtime selector (`9` `bobcat_isa_t` values total), each compiled as an isolated translation unit (`-fno-exceptions -fno-rtti -fno-lto`, `0` baseline SIMD leaks, `0` hot-loop `ZMM` or `ARM64 Q`-register stack spills audited by `scripts/audit_isa.py`, $`\le 12\text{ KiB}`$ stack frames). On **`x86-64`**, across all **`12`** profile fixture sets and **`7`** `x86-64`-exercised selectors (`Auto`, `Scalar`, `SSSE3`, `AVX2`, `AVX2_GFNI`, `AVX512`, `AVX512_GFNI`; `84` rows × `512` cases in `golden.csv`), **`43,008`** `x86-64` golden test cases produced **`0` bit mismatches**, **`0` VTC `stores_on_error`**, and **`0` hot-path allocations** (`1` unique output hash per kernel across all `x86-64` selectors). Separately on **`aarch64`**, `test_cross_isa` verifies bit-exact equivalence across `Auto`, `Scalar`, and all four `NEON` hardware subtiers (`NEON_V80`, `NEON_PMULL`, `NEON_DOTPROD`, `NEON_SHA3`), and on **`wasm32`**, `bindings/wasm/test_node.mjs` verifies bit-exact equivalence between `WASM_SIMD128` and `Scalar` across all ten codec families.

![Bobcat Multi-Tier SIMD Scaling and Bit-Exact Parity](docs/charts/bobcat_isa_scaling.png)

| Kernel (`isa_scaling.csv`) | `Scalar` | `SSSE3` | `AVX2` | `AVX2+GFNI` | `AVX-512` | `AVX-512+GFNI` | `AVX-512+GFNI` vs `Scalar` |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| RS(44,28) `B=64` Hard (`rs1b_qr_44_28_b64`) | 2.35 µs | 271.9 ns | 116.8 ns | 38.8 ns | 57.8 ns | **23.2 ns** | **101.27×** |
| `K=9` `(128,64)` 4-Pass WAVA (`wava_k9_64`) | 103.31 µs | 27.14 µs | 8.91 µs | 8.85 µs | **2.51 µs** | 2.52 µs | **40.98×** |
| HF QRN Blanking `16×32` (`vara_qrn_16x32`) | 1.03 µs | 706.4 ns | 270.5 ns | 261.0 ns | **201.8 ns** | 201.9 ns | **5.10×** |
| M17 Golay `(24,12)` Cell-Gated ML (`golay_m17_turyn`) | 1.48 µs | 1.15 µs | 398.8 ns | 400.2 ns | 364.4 ns | **343.2 ns** | **4.32×** |
| HF IR-HARQ `k=512` 2-RV (`vara_ir_k512_dec`) | 95.72 µs | 32.00 µs | 28.35 µs | 28.25 µs | **26.79 µs** | 26.94 µs | **3.55×** |
| `eBCH(128,64)` MRB OSD-2 (`osd_ebch128_ord2`) | 28.24 µs | 15.81 µs | 13.48 µs | 13.51 µs | 12.86 µs | **12.84 µs** | **2.20×** |
| FT8 `(174,91)` Layered BP-25 (`ldpc_ft8_bp25`) | 2.80 µs | 3.15 µs | **1.38 µs** | 1.41 µs | 1.45 µs | 1.49 µs | **1.88×** |
| Quantize + 64-Cand Verify (`verify_quant_post`) | 383.0 ns | 291.5 ns | 222.8 ns | 224.3 ns | 209.2 ns | **207.1 ns** | **1.85×** |
| BLE Coded `S=8` `128b` List-8 (`ble_s8_128_l8`) | 7.34 µs | 5.87 µs | 4.11 µs | 4.12 µs | 4.06 µs | **4.03 µs** | **1.82×** |
| ADS-B DF17 14-Col Repair (`adsb_df17_repair`) | 5.18 µs | 5.02 µs | 4.96 µs | **4.93 µs** | 4.96 µs | 4.95 µs | **1.05×** |

---

## 5. Out-of-Tree Open-Source Competitor Shootout (`results/oss_competitors.csv`)

To complement the matched internal scalar/float baselines above, `bench/scripts/run_oss_shootout.py` benchmarks **`libbobcat.so`** (`c8f1606de4b0`) out-of-process against **10 pinned open-source FEC and domain libraries** compiled in an isolated `/tmp/bobcat_competitors` sandbox (zero GPL/LGPL linkage into Bobcat): `aff3ct/aff3ct` (`MIT`, `89800611`), `Opendigitalradio/ka9q-fec` (`LGPL-2.1+`, `8b843ea0`), `quiet/libcorrect` (`BSD-3-Clause`, `ee82e667`), `kgoba/ft8_lib` (`MIT`, `9fec6ca3`), `drowe67/codec2` (`LGPL-2.1`, `e04e2e5a`), `M17-Project/libm17` (`GPL-2.0`, `c749bb40`), `zxing-cpp/zxing-cpp` (`Apache-2.0`, `e6498184`), `dlbeer/quirc` (`ISC`, `92ebeb54`), `dmtx/libdmtx` (`BSD-2-Clause`, `55720382`), and `flightaware/dump1090` (`GPL-2.0+`, `465e0633`). Each 64-frame vector bank uses deterministic decoder-independent seeded synthesis matched to the workload class, measured over `512` single-call timestamp-counter samples (`AVX512_GFNI`) with `0` wrong frames across all Bobcat rows and bit-exact `decoded_sha256` parity across all `64/64`-accepted rows.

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
| `ldpc_tc128_128_64_clean` | `bobcat_bp25` | **1.48 µs** (1.56 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 1.97 µs (2.23 µs) | **`1.33×`** vs `aff3ct` `B=1` + `bobcat_verify` (`64/64`; `OSD` disabled here, `bobcat_bp_osd3` measured separately at `1.49 µs`) |
| `ldpc_tc128_128_64_noisy` | `bobcat_bp25` | **1.48 µs** (2.13 µs) | `aff3ct_ldpc_layered_nms_b1` (`aff3ct`, `AVX-512-autovec`) | 2.07 µs (4.56 µs) | **`1.40×`** vs `aff3ct` `B=1` (`64/64` verified; `OSD` disabled here, `bobcat_bp_osd3` measured separately at `1.48 µs`) |
| `golay_m17_24_12_soft` | `bobcat` | **550.8 ns** (580.9 ns) | `libm17_golay24_sdecode` (`libm17`, `POPCNT-SWAR`) | 190.3 ns (490.7 ns) | **`478.5×`** vs `aff3ct` soft ML (`libm17` `190.3 ns` runs without an $`H_0`$ acceptance gate; `0.35×`) |
| `ebch_128_64_soft` | `bobcat_osd2` | **22.64 µs** (25.60 µs) | `aff3ct_chase_fast_p4` (`aff3ct`, `AVX-512-MIPP`) | 50.08 µs (55.70 µs) | **`2.21×`** vs `aff3ct` Chase-`p=4` (full MRB OSD-2 + `bobcat_verify`, `64/64`) |
| `qr_format_30_5` | `bobcat` | **781.2 ns** (841.3 ns) | `zxing_qr_format` (`zxing-cpp`, `AVX2-autovec`) | 200.3 ns (220.3 ns) | Soft 2-copy ML + `bobcat_verify` (`zxing-cpp` and `quirc` decode hard-sliced bits without $`H_0`$ gating; `0.26×`) |
| `rs_qr_26_19_hard` | `bobcat` (`B=64`: `12.7 ns`/w) | **180.3 ns** (190.3 ns) | `ka9q_decode_rs_char` (`ka9q-fec`, `Scalar`) | 901.4 ns (941.4 ns) | **`5.00×`** `B=1` (**`71.0×`** at `B=64` vs `ka9q_decode_rs_char`) |
| `rs_qr_44_28_hard` | `bobcat` (`B=64`: `24.1 ns`/w) | **260.4 ns** (270.4 ns) | `ka9q_decode_rs_char` (`ka9q-fec`, `Scalar`) | 2.47 µs (3.10 µs) | **`9.50×`** `B=1` (**`102.6×`** at `B=64` vs `ka9q_decode_rs_char`) |
| `rs_qr_44_28_soft` | `bobcat_chase64` | **3.53 µs** (4.00 µs) | `ka9q_decode_rs_char` (`ka9q-fec`, `Scalar`) | 1.98 µs (2.40 µs) | 64-hypothesis soft GMD-Chase + `bobcat_verify` (`+0.71 dB` in §2 AWGN; OSS rows are hard-only `t=8` RS; `0.56×`) |
| `rs_dm_60_36_hard` | `bobcat` (`B=64`: `40.2 ns`/w) | **330.5 ns** (350.5 ns) | `libcorrect_rs` (`libcorrect`, `AVX2-autovec`) | 4.88 µs (5.62 µs) | **`14.8×`** `B=1` (**`121.3×`** at `B=64` vs `libcorrect_rs`; `17.2×` `B=1` / `141.3×` `B=64` vs `libdmtx`) |
| `rs_cimbar_155_125_hard` | `bobcat` (`B=64`: `103.3 ns`/w) | **570.9 ns** (600.9 ns) | `libcorrect_rs` (`libcorrect`, `AVX2-autovec`) | 7.28 µs (7.93 µs) | **`12.8×`** `B=1` (**`70.5×`** at `B=64` vs `libcorrect_rs`) |
| `rs_ccsds_255_223_hard` | `bobcat` (`B=64`: `158.7 ns`/w) | **861.3 ns** (911.4 ns) | `ka9q_decode_rs_ccsds` (`ka9q-fec`, `Scalar`) | 11.85 µs (13.56 µs) | **`13.8×`** `B=1` (**`74.7×`** at `B=64` vs `ka9q-fec`) |
| `adsb_df17_112_2err` | `bobcat` | **8.24 µs** (9.20 µs) | `dump1090_crc24_fix2` (`dump1090`, `Scalar-LUT`) | 40.1 ns (90.1 ns) | Full 14-col soft elimination + `F=24` `bobcat_verify` (`+3.22 dB` vs hard-decision CRC-24 in §2 AWGN; timed here against `dump1090` hard 2-bit fix) |

*Architectural scope note:* Every Bobcat soft-decision call above executes full wire re-encoding, `bobcat_verify` Neyman–Pearson $`H_0`$ false-acceptance and Bayesian posterior gating, and staged `VTC` commit, whereas OSS decoders emit raw unverified codeword decisions (`aff3ct` additionally offers a 16-frame inter-frame SIMD batch mode `aff3ct_ldpc_onms_inter_b16` recorded in `results/oss_competitors.csv` at `137.7–433.2 ns`/frame when 16 independent LDPC frames are buffered simultaneously).

---

## 6. Reproducing the Certification Suite

For ARM64 runs, record the host, compiler, CPU affinity, and active selector in a separate output directory so certified grids retain exact provenance. Count a batch of 64 as one timed call and 64 codewords for per-word latency. The [SIMD & kernel implementation notes](code_math.md) describe the per-TU x86-64 and baseline ARMv8.0-A NEON vector transformations.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_BUILD_SHARED=ON -DBOBCAT_BUILD_BENCH=ON \
  -DBOBCAT_TEST_HOOKS=OFF -DBOBCAT_WARNINGS_AS_ERRORS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Run 12,000,000-decision (3,000,000/cell, 2.31B-look) multi-hypothesis H0 certification & pinned 1-core bench
./build/test_golay_optical_batch --cert && taskset -c 16 ./build/test_golay_optical_batch --smoke --bench

# Supply an independently certified, protocol-compatible release_v2 main bundle in results_pinned_main:
# ./build_main/bench/bench_bobcat --full --certify-h0 --cpu 16 --out-dir results_pinned_main

# Run single-core timed benchmarks pinned to CPU 16 + 18-suite (150,994,944-attempt) H0 certification
./build/bench/bench_bobcat --full --certify-h0 --cpu 16 --out-dir results

# Enforce non-regression & source invariants against the immutable pinned baseline directory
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
