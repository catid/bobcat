# Bobcat (`BOBCAT_1.0`) — SIMD Kernel Tables, Arena Layout & Implementation Notes

*Overview: [`math.md`](math.md) · Chapter Index & 60-Symbol ABI Map: [`math_details.md`](math_details.md) · Public Headers: [`include/bobcat/bobcat.h`](include/bobcat/bobcat.h), [`include/bobcat/bobcat.hpp`](include/bobcat/bobcat.hpp)*

This document maps the equations in [`docs/math/`](docs/math/01-verification-and-vtc.md) onto Bobcat's runtime dispatch architecture, caller-owned 64-byte-aligned arenas (`bobcat_plan_t`, `bobcat_vara_state_t`, and disposable workspace diagnostic footers), and the **8 per-TU SIMD kernel tables (`43` live function slots across `7` concrete ISA tiers)** enforced mechanically by `scripts/audit_isa.py` and `scripts/verify_perf_gates.py --check-source`.

---

## 1. Per-TU SIMD Isolation, `bobcat_plan_t` & Workspace Diagnostics

### 1.1 Seven Concrete ISA Tiers & Compiler Isolation

Every non-kernel core translation unit compiles with baseline scalar flags (`-fno-exceptions -fno-rtti -fno-lto`; `-mno-sse3` on x86-64; `-mcpu=generic` before per-object `-march=armv8-a+simd` on Apple Clang/ARM64 so host CPU extensions such as SVE, SHA3, LSE, or 64-bit `PMULL` never leak into baseline objects). Each of the **8 subsystems** compiles 7 isolated kernel TUs corresponding to the 7 concrete `bobcat_isa_t` selectors (`BOBCAT_ISA_AUTO = 0` resolves at `bobcat_context_init` via CPUID/`XGETBV` or `HWCAP` to the highest supported tier):

| `bobcat_isa_t` | Tier Token | Target Per-TU Flags | Vector Width & Primary Arithmetic Primitives |
|---:|---|---|---|
| `1` (`SCALAR`) | `scalar` | Baseline GPR only (`0` `%xmm`/`%ymm`/`%zmm`) | Portable 32/64-bit SWAR, 2-limb `U128`, C++20 `<bit>` |
| `2` (`SSSE3`) | `ssse3` | `-mssse3` | 128-bit `PSHUFB` 4-bit nibble LUTs, saturating `int16` ACS |
| `3` (`AVX2`) | `avx2` | `-mavx2` | 256-bit `VPSHUFB` split-nibble GF(256), 16-lane `int16` min-sum |
| `4` (`AVX2_GFNI`) | `avx2_gfni` | `-mavx2 -mgfni` | 256-bit `VGF2P8AFFINEQB` transport + `VGF2P8MULB` modulo `0x11B` |
| `5` (`AVX512`) | `avx512` | `-mavx512f -mavx512bw -mavx512vl -mavx512dq` | 512-bit `VPTERNLOGQ`, `k`-mask predicates, 32-lane `int16` ACS/BP |
| `6` (`AVX512_GFNI`) | `avx512_gfni` | `AVX512` + `-mgfni` | 512-bit 64-lane `VGF2P8AFFINEQB` + `VGF2P8MULB`, 49-byte 1-ZMM RiBM |
| `7` (`NEON`) | `neon_v80` | Baseline `ARMv8.0-A` ASIMD (`0` crypto/SVE/LSE) | 128-bit `VMULL.P8` polynomial byte products + `VTBL` nibble reduction |

All 88 compiled objects obey `.su <= 12,288 B` per-function stack usage with `0` hot-loop `%zmm` or ARM64 `Q`-register spills.

### 1.2 Precompiled `bobcat_plan_t` & Workspace Diagnostic Footer

- **Immutable Precompiled Plans (`src/core/plan.cpp`, exports `10–15`):** `bobcat_plan_init` validates parameters once into a caller-supplied 64-byte-aligned `bobcat_plan_t` arena, caching `bobcat_geometry_t` (`data_bits`, `wire_bits`, `workspace_bytes`, `min_looks`, `mandatory_checks`), precomputed `Rs1bPlan` root/generator/locator tables (`BOBCAT_CODEC_RS1B`), and pre-validated bit-sliced custom generator limbs `uint64_t[128][8]` plus certified row rank (`BOBCAT_CODEC_OSD`, eliminating per-call rank reduction on `BOBCAT_OSD_CUSTOM`). Plans are 100% read-only after init and safe to share across threads without locks.
- **Zero-Store `VTC` & Staged Workspace Diagnostics (`src/core/commit.cpp`, exports `08–09`):** On any status other than `BOBCAT_OK`, caller output buffers, result pointers, and `bobcat_vara_state_t` remain byte-identical (`VerifiedTicket` required for soft commits). Decoders stage post-rejection `bobcat_soft_result_t` (`stage_workspace_soft_diag`) or per-word batch `bobcat_hard_result_t` (`stage_workspace_hard_diag`, recording exact `erased_used` and `failing_word_index`) in an aligned footer inside the disposable workspace, read back via `bobcat_workspace_soft_diag` / `bobcat_workspace_hard_diag` and cleared (`clear_workspace_diag`) on every `BOBCAT_OK` call.

---

## 2. Complete 8-Table, 43-Slot SIMD Kernel Map (`scripts/reachability.json`)

Every slot in every table is populated for all 7 concrete tiers and mechanically verified to have $`\ge 1`$ production caller reachable from the 60 C99 exports (`0` dead slots):

| Table Struct (`header`) | Slots | Slot Names & Primary Mathematical Roles |
|---|---:|---|
| **`KernelTable`** (`src/kernels/table.hpp`) | `4` | `normalize_llr` (symmetric clamp + RNE `Q16` scale / reciprocal `bobcat_quantize`), `score_terms` (`MODEL_SIGN` common normalizer + template disagreement), `llr_accumulate` (glare-masked `int16` saturating stacker), `llr_finalize_i8` (`Q15` max-abs dynamic-range rescale) |
| **`Rs1bKernelTable`** (`src/rs1b/kernels.hpp`) | `9` | `map_basis` (`0x11D`/`0x12D`/`0x187` poly/dual $`\leftrightarrow`$ `0x11B`), `transpose_rows_to_b64`, `transpose_b64_to_rows` (fused in-register with `map_basis` on `AVX-512+GFNI`), `encode_1cw_aes`, `syndromes_1cw_aes`, `decode_1cw_aes` (49-byte RiBM), `encode_batch64_aes`, `decode_batch64_aes`, `decode_gmd64_from_sgamma_aes` (`RS_GMD_CHASE` & `RS_GRAY_CHASE2` 64-lane soft BDD) |
| **`GolayKernelTable`** (`src/golay/kernels.hpp`) | `4` | `turyn_ml` (24 length-8 Walsh transforms + 512-triple max returning `(sum_abs_q8, hard_mask24)`), `turyn_runner_up`, `syndrome_acs` (`POCSAG31/32`, `BT15`, `TC63` reduced-trellis min-sum + sum-product), `turyn_batch_scan` (multi-look `M17` `bobcat_short_decode_batch`) |
| **`ViterbiKernelTable`** (`src/viterbi/kernels.hpp`) | `7` | `conv_encode_bytes`, `conv_acs_forward` (`K=4..9`, conditional `delta_out` when `list > 1`), `circular_acs_wava4` (4-pass WAVA with explicit convergence status), `line_acs_forward` (`FM0`/`Miller`), `ccsds_dual_xform`, `wava_closed_origins`, `build_step_bm4_unp` |
| **`OsdKernelSet`** (`src/osd/kernels.hpp`) | `3` | `mrip_reduce` (64-bit-limb Gauss–Jordan pivoting $`G' = U G`$), `encode_uG` ($`m = v U`$ & systematic re-encode), `tep_score_batch64` (64-candidate bit-sliced reflected-Gray shell scorer) |
| **`LdpcKernelTable`** (`src/ldpc/kernels.hpp`) | `8` | `init_var_totals_q8`, `bp_layered_sweep` (row-layered normalized min-sum with fused unsatisfied-check parity OR), `slice_and_check_syndrome`, `gauss_jordan_rref_256`, `tep_score_batch16`, `osd_prep_gnp_luts`, `osd_feed_prefix`, `pack_le64_to_msb` |
| **`VaraKernelTable`** (`src/vara_hf/kernels.hpp`) | `4` | `qrn_scale_tones` (winsorized `Q24` pilot-median tone scaler + blanking), `wava_k9_pass_64` (byte/halfword/32-bit 256-state control WAVA), `qc_ldpc_row_minsum` (2-interval unaligned circular SIMD QC-LDPC row sweep), `dot_codeword_llr_q8` |
| **`WirelessKernelTable`** (`src/wireless/kernels.hpp`) | `4` | `adsb_count_valid_sums` (PPM `[2048, 6144]` sum-band check), `ble_demap_p4_q8` (`L0 + L1 - L2 - L3` `S=8` chip combiner), `ble_k4_forward_acs_8` (`K=4` 8-state Viterbi), `reverse_bytes_lsb_msb` |

---

## 3. Subsystem Register-Level Mathematical Transformations

### 3.1 Verification, Quantization & LLR Stacking (`KernelTable`)

- **Unit-Gain & Scaled Ingest (`normalize_llr`):** At unit `Q16` gain (`65536`), signed minima clip symmetrically to `-127` (`width = 8`, widened and shifted left 5 bits into `Q8`) or `-32767` (`width = 16`). Vector minimum reductions across full vectors plus scalar tail checks set `BOBCAT_V_CLAMPED` without branches. Non-dyadic `bobcat_quantize` (`bobcat_channel_model_t.sigma2_q20`) vectorizes exact `RNE` division on `AVX2`/`AVX-512` via precomputed 64-bit reciprocal multiplication plus exact remainder tie-to-even correction.
- **Strip-Chunked Multi-Look Ingest:** Single-frame decoders and `stream_score_reference_q8` (`256`-sample stack strips) enforce `BOBCAT_MAX_OBSERVATIONS = 32,768` per span, while `bobcat_short_decode_batch` (`src/golay/api.cpp`) strip-ingests `looks * obs_bits` in `<= 32,768`-sample slices and stages `40 B/look` in workspace so multi-look sweeps execute in a single pass over `rx.data`.

### 3.2 Cyclic Reed–Solomon (`Rs1bKernelTable`)

- **x86-64 `GFNI` Fused Basis-Map Transpose & `VPTERNLOGQ`:** On `AVX2_GFNI` and `AVX512_GFNI`, `VGF2P8AFFINEQB` transports all four wire fields (`0x11D`, `0x12D`, `0x187` poly/dual) into AES `0x11B` in 1 instruction (`VGF2P8MULB` for field products), fusing basis mapping directly into $`8 \times 8`$ register transposition on 64-codeword batches and combining 3-way parity XORs via `VPTERNLOGQ` + `VPTESTMQ` clean-syndrome masks.
- **ARMv8.0-A NEON Delayed Polynomial Reduction:** In `0x11B` ($`x^8 \equiv \texttt{0x1B}`$), two widening polynomial **byte** multiplies (`vmull_p8` / `vmull_high_p8`, baseline ASIMD with zero 64-bit crypto `PMULL` instructions) produce 16 unreduced 16-bit products; unzipping low/high bytes and XORing low bytes with two `VTBL` nibble lookups for `high * 0x1B` reduces 16 lanes simultaneously. By $`\mathbb{F}_2`$-linearity, the single-word syndrome loop (`r <= 32`) combines 4 Horner steps (`acc * a^4 ^ b0 * a^3 ^ b1 * a^2 ^ b2 * a`, reduced once, then `^ b3`), and RiBM combines its two products $`b \cdot C \oplus d \cdot z^m B`$ before a single reduction.
- **1-Pass $`O(r)`$ Soft Syndrome Delta & `RS_GRAY_CHASE2`:** `src/rs1b/soft.cpp` updates modified syndromes $`S(z)\Gamma(z) \bmod z^r`$ for each Chase byte flip in $`O(r)`$ work via $`B_0 = a\Gamma_0`$, $`B_i = X_j B_{i-1} \oplus a\Gamma_i`$ (`0` `ds[256]` scratch arrays). `BOBCAT_RS_GRAY_CHASE2` pairs 8 even GMD erasures (`0..14`) with all $`56`$ weight-`1..4` reflected-Gray single-bit flips across the $`p = 6`$ lowest-margin non-erased bytes into one 64-lane `decode_gmd64_from_sgamma_aes` SIMD call.

### 3.3 Short Block Codes & OSD (`GolayKernelTable`, `OsdKernelSet`)

- **Turyn Golay Top-2 + 8-Term LSE Skip (`src/golay/turyn.cpp`):** `turyn_ml` partitions packed `(score, index)` keys across two independent vector max streams (preserving exact tie order) and returns `(sum_abs_q8, hard_mask24)` directly (`dis = (sum_abs_q8 - best_corr) >> 1`). Analytic tail folding groups the `4,094` non-retained codewords into 64 eight-term quotient blocks; whenever `acc_rel - group_max >= 8193 * 256`, all 8 terms lie $`\gt 32`$ octaves below the running accumulator, advancing `acc_rel += 8` (`+1` ULP per term in `logadd_hi_q16`) bit-exactly in $`O(1)`$.
- **Subspace `FWHT` for `P25_NID` & Single-Bridge Syndrome Trellises (`src/golay/syndrome.cpp`):** `P25_NID` evaluates all `28,672` legal words via `7 * 64 = 448` length-64 `int32` Fast Walsh–Hadamard Transforms over the 6-bit linear `kP25NacLo6` subspace. `BT15` uses the unimodal single-bridge column order (`252` directed edges, `158` cut states) and `POCSAG32` uses the single-bridge $`32 \times 32`$ SIMD-transpose order (`21,756` directed edges, `12,926` cut states).
- **Bit-Sliced OSD & `BOBCAT_OSD_FLAG_DMIN_TAIL` (`src/osd/engine.cpp`):** `tep_score_batch64` evaluates 64 reflected-Gray error patterns in parallel by accumulating widened cost bytes directly in vector registers (`0` spills). When `BOBCAT_OSD_FLAG_DMIN_TAIL` is set on `EBCH128` ($`d = 22`$), `QR1H` ($`d = 18`$), or `QR2H` ($`d = 29`$) under `MODEL_SIGN` + `TAIL_ANALYTIC` + nonzero `rx.reference`, a `Q64` elementary-symmetric-polynomial DP bounds unvisited pivot shells $`w \ge q + 1`$ by charging the $`\max(0, d - h - w)`$ smallest agreeing non-pivot magnitudes.

### 3.4 Convolutional Viterbi, WAVA, CCSDS-RS & MLSE (`ViterbiKernelTable`)

- **Deinterleaved Branch Costs & Conditional `delta_out`:** For unpunctured pairs $`(a, b)`$, `build_step_bm4_unp` (and NEON `vld2`) widens signed `Q8` inputs and forms $`z = \max(-a, 0) + \max(-b, 0)`$, emitting $`(z,\, z+b,\, z+a,\, z+a+b)`$ in wire order. `conv_acs_forward` skips `delta_out` stores whenever `list == 1`.
- **`ctz64` List Prefix Fold & SIMD `0x187` `CCSDS_RS` Syndromes:** `compute_acyclic_omitted_hi_q16` iterates active trajectories in each prefix group via `ctz64(gmask)` in $`O(T L)`$ time. For `BOBCAT_TRELLIS_CCSDS_RS` (`I = 1..5`), `src/viterbi/ccsds_rs.cpp` evaluates all 32 outer `RS(255, 223)` syndromes over `0x187` in parallel vector registers (`4` hoisted `VGF2P8AFFINEQB` root matrices on `GFNI`, split-nibble `VPSHUFB`/`VTBL` LUTs on `AVX2`/`NEON`).

### 3.5 Layered LDPC (`LdpcKernelTable`)

- **Fused-Syndrome Layered Min-Sum (`bp_layered_sweep`):** For check degrees `4..8`, SIMD kernels partition neighbor lanes into sibling, opposite pair, and opposite half to compute exact two-minimum extrinsics (`m1 <= m2` with multiplicity, neutral `+1` sign and `0xFF` magnitude on inactive lanes) while OR-accumulating post-row hard syndrome parity in-register—eliminating a separate full-graph syndrome pass on non-converged sweeps.
- **`.rodata` Systematic Generators & Byte-Pair Rescue LUTs:** OSD-capable profiles read precomputed systematic `G` limbs directly from `.rodata`, ordering rescue pivots by $`\min(65535, \lvert \ell_j + 8 T_j \rvert)`$ and reconstructing 16 non-pivot columns at a time via disjoint bit-weight byte-pair `VPSHUFB`/`VTBL` tables (`osd_prep_gnp_luts`, `osd_feed_prefix`).

### 3.6 VARA-HF QRN, Control WAVA & IR-HARQ (`VaraKernelTable`)

- **9-Pilot Sorting Network & Group Saturation Skip (`qrn_scale_tones`):** For `pilots == 9`, three triples of widened residual magnitudes sort their minima, middles, and maxima separately; the median of `(max_min, med_mid, min_max)` yields the exact 5th order statistic branchlessly. When $`1549082005 / (512 v) \ge 1`$ (i.e., $`v \le 512 m`$ and $`v \le 512 \cdot 4096`$ for the group's smallest unsigned magnitude $`m`$), `qrn_scale_tones` emits `±4096` directly with the input sign, skipping integer square-root and 2-limb division across saturated tone groups.
- **Bounded-Spread Byte/Halfword Control WAVA (`wava_k9_pass_64`):** Dividing nonnegative branch costs by any common divisor $`\gt 1`$ preserves all comparisons and ties. Because any of the 256 states is reachable in 8 steps, metric spread after 8 steps is $`\le 8 B`$ ($`B = \max \mathrm{bm}`$): byte metrics run safely when $`24 B \le 255`$, halfword metrics when $`12 B \le 65535`$, and 32-bit metrics otherwise. If Pass 2's unpacked terminal vector satisfies $`M_2(s) = M_1(s) + \Delta`$ for all 256 states, Passes 3 and 4 reuse Pass 2's survivor/origin table directly before rescoring on original `Q8` LLRs.
- **2-Interval Circular Sweeps, 2-Sweep Stability Exit & 48-D `k=128` Rescue (`src/vara_hf/engine.cpp`):** `qc_ldpc_row_minsum` reads cyclic circulant shifts via 2 contiguous unaligned SIMD intervals (`0` `rot_buf` `memcpy`s), exiting early when two consecutive sweeps match at zero syndrome. At `k = 128`, `.rodata` bit-sliced `H48 + CRC-32C` difference rows (`< 5 KiB` stack) reduce OSD-2 rescue from `8,257` to `1,177` affine proposals, deduplicated via 64-bit FNV-1a tags over packed `uint64_t` mother words.

### 3.7 Wireless Adapters (`WirelessKernelTable`)

`adsb_count_valid_sums` vectorizes coherent PPM `[2048, 6144]` sum-band validation outside declared bursts; `ble_demap_p4_q8` widens and combines `L0 + L1 - L2 - L3` in `int32` for `S = 8` chip proposals while `ble_k4_forward_acs_8` runs 8-state `K = 4` butterfly ACS in a single vector register and `reverse_bytes_lsb_msb` converts BLE PDU byte bit-ordering via nibble shuffles.
