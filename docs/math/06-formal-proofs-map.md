# Chapter 6: Complete Formal Proofs Map (`64 / 64` Lean 4 Theorems)

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Proof Suite: [`proofs/bobcat_bounds/README.md`](../../proofs/bobcat_bounds/README.md)*

Every core algebraic, combinatorial, statistical, and transactional safety guarantee documented in Chapters 1–5 is machine-checked in a self-contained, zero-Mathlib **Lean 4 (`leanprover/lean4:v4.35.0-rc2`)** proof suite under `proofs/bobcat_bounds/`. All **64 public theorems (`01–64`)** across **9 proof modules** close strictly inside Lean's trusted kernel with zero external packages, zero custom axioms, zero unfinished proofs, and zero compiler-trust reductions.

---

## 1. Zero-Mathlib Architecture & Five Fail-Closed Audit Invariants

Reproduce the full kernel verification from `proofs/bobcat_bounds/`:

```bash
lake clean && lake build
lake env lean AxiomAudit.lean
lake env lean Solution.lean
```

`AxiomAudit.lean` runs automatically during `lake build` and fails closed unless all five kernel invariants hold simultaneously:

1. **Definition-Only Specification Isolation:** `Challenge.lean` imports strictly `Init`, `BobcatBounds.Defs`, and `BobcatBounds.Fixtures`—zero implementation proof modules—so theorem statements cannot hide proof tricks or degenerate definitions.
2. **Complete `64 / 64` Non-Vacuous Ledger:** Every advertised `BobcatBounds.*` entry (`01..64`) exists, is unique, is a genuine `ConstantInfo.thmInfo`, and has a non-vacuous type ($`\text{type} \ne \mathrm{True}`$).
3. **Kernel Definitional Equality (`isDefEq`):** Every `BobcatBounds.<thm>` type is kernel-checked definitionally equal to `Challenge.stmt_<id>_<thm>`, and `Solution.sol_<id>_<thm>` binds the exact proof term directly.
4. **Minimal Standard Foundations:** Transitive `Lean.collectAxioms` over all 64 theorems depends on at most `{propext, Quot.sound, Classical.choice}` (`0` custom axioms).
5. **14-Module Full AST Scan:** Every declaration across `BobcatBounds`, all 9 submodule files, `Defs`, `Fixtures`, `Challenge`, and `Solution` is inspected to reject any `axiomInfo`, `opaqueInfo`, `unsafe` declaration, vacuous `True` theorem, or compiler-trust reduction (`Lean.ofReduceBool`, `Lean.trustCompiler`).

---

## 2. Subsystem Coverage Across the 9 Proof Modules

| Proof Module | Theorem IDs | Count | Mathematical Domain | C99 ABI Subsystem Certified |
|---|---|---:|---|---|
| `GF8.lean` | `01–08` | `8` | $`\mathbb{F}_{2^8}`$ moduli, CCSDS trace-dual, `GFNI` transport groupoid | `bobcat_rs1b_*` (`0x11D`/`0x12D`/`0x187`) |
| `CyclicRS.lean` | `09–18` | `10` | Systematic RS, BM, division-free 49B RiBM, Chien/Forney, transport | `bobcat_rs1b_{encode,decode,decode_soft}` |
| `Golay.lean` | `19–24` | `6` | M17 `(24,12,8)` spectrum, self-duality, Turyn 512-triple ML, BDD | `bobcat_golay_short_*` (`M17`) |
| `ADSB.lean` | `25–30` | `6` | Mode S `[112,88,6]` weight structure, $`A_6 = 224`$, 3-error ambiguity | `bobcat_adsb_decode` (experimental opt-in) |
| `Verify.lean` | `31–42` | `12` | Q8 ingest, 8193-entry Q16 LSE, Forney, NP union, `Q_cell`, `VTC` | `bobcat_quantize`, `bobcat_verify` |
| `OSD.lean` | `43–48` | `6` | MRIP Gauss–Jordan, matroid max, Gray shells, ML stop, `eBCH(128,64)` | `bobcat_osd_*`, `RS_BIT_ERASURES`, `adsb` |
| `Trellis.lean` | `49–53` | `5` | Syndrome-cut trellises, list Viterbi, 4-pass WAVA fixed point, FM0/Miller | `bobcat_golay_short_*`, `bobcat_viterbi_wava_*`, `bobcat_mlse_*` |
| `HF.lean` | `54–61` | `8` | Systematic LDPC, layered min-sum, QRN blanking, 5-lift QC-LDPC, IR-HARQ | `bobcat_ldpc_hf_*`, `bobcat_vara_hf_*` |
| `Commit.lean` | `62–64` | `3` | Zero-store failure safety, atomic `B`-lane commit, trusted ACK gate | All 50 `BOBCAT_1.0` exports & `bobcat_vara_hf_ack` |

---

## 3. Complete `64 / 64` Theorem-to-Invariant Ledger

### 3.1 $`\mathbb{F}_{2^8}`$ Arithmetic & Cyclic Reed–Solomon (`01–18`, Chapter 2)

| ID | Lean Theorem (`BobcatBounds.*`) | Module | Certified Library Invariant |
|---:|---|---|---|
| `01` | `gf8_moduli_irreducible` | `GF8.lean` | Degree-8 irreducibility of `0x11B`, `0x11D`, `0x12D`, `0x187` over $`\mathbb{F}_2`$ |
| `02` | `gf8_mul_inverse` | `GF8.lean` | Commutative field axioms and $`x \cdot x^{254} = 1`$ for every $`x \ne 0`$ |
| `03` | `gfni_affine_rows` | `GF8.lean` | `VGF2P8AFFINEQB` bit-row parity semantics and $`\mathbb{F}_2`$-linearity |
| `04` | `gf8_forward_maps` | `GF8.lean` | Forward `GFNI` field isomorphisms from wire fields into AES `0x11B` |
| `05` | `gf8_inverse_maps` | `GF8.lean` | Two-sided inverse `GFNI` matrix pairs and `0x0102040810204080` identity |
| `06` | `ccsds_trace_dual` | `GF8.lean` | CCSDS `0x187` Berlekamp trace-dual formula and `Taltab` bijection (`1 = 0x7b`) |
| `07` | `ccsds_dual_gfni` | `GF8.lean` | Single-instruction direct CCSDS dual $`\leftrightarrow`$ AES `0x11B` maps |
| `08` | `gf8_transport_groupoid` | `GF8.lean` | 4-representation coherent groupoid and `0x187 -> 0x11D` `prim = 11 -> 146` map |
| `09` | `rs_roots_distinct` | `CyclicRS.lean` | Nonzero pairwise-distinct wire locators $`X_j = \beta^{n-1-j}`$ and roots $`\rho_i`$ |
| `10` | `rs_systematic_shortening` | `CyclicRS.lean` | Systematic LFSR encoding, zero syndrome, and virtual zero-shortening commutation |
| `11` | `rs_modified_syndromes` | `CyclicRS.lean` | Erasure convolution $`\widetilde{S}(z)`$ cancels all $`e \le r`$ declared erasures |
| `12` | `bm_prefix_minimal` | `CyclicRS.lean` | Normalized Berlekamp–Massey achieves minimal LFSR span on every prefix |
| `13` | `ribm_scaled_equivalence` | `CyclicRS.lean` | Division-free 49-byte RiBM preserves common nonzero scale $`\alpha = C_0 \ne 0`$ |
| `14` | `bm_locator_exact` | `CyclicRS.lean` | Exact monic unknown-error locator recovery whenever $`2t + e \le n - k`$ |
| `15` | `chien_simple_roots` | `CyclicRS.lean` | Reciprocal Chien roots match exact error positions with $`\Lambda'(X_j^{-1}) \ne 0`$ |
| `16` | `forney_magnitude_exact` | `CyclicRS.lean` | Forney formula recovers exact error and clean-erasure magnitudes |
| `17` | `rs_decode_radius` | `CyclicRS.lean` | Unique mixed error-erasure bounded-distance recovery within $`2t + e \le r`$ |
| `18` | `rs_decode_transport` | `CyclicRS.lean` | Exact commutation of `rsEncode` and `rsDecodeHard` across `GFNI` field transport |

### 3.2 Extended Golay $`(24, 12, 8)`$ & Mode S `[112, 88, 6]` (`19–30`, Chapters 3 & 5)

| ID | Lean Theorem (`BobcatBounds.*`) | Module | Certified Library Invariant |
|---:|---|---|---|
| `19` | `golay_systematic_bijection` | `Golay.lean` | M17 $`(24, 12)`$ linearity, injectivity, and 12 pinned generator parity rows |
| `20` | `golay_spectrum_distance` | `Golay.lean` | Exact weight enumerator `1, 759, 2576, 759, 1` and exact $`d_{\min} = 8`$ |
| `21` | `golay_doubly_even_self_dual` | `Golay.lean` | Doubly-even weights ($`4 \mid \mathrm{wt}(c)`$) and self-duality ($`\mathcal{C}^\perp = \mathcal{C}`$) |
| `22` | `turyn_partition_bijective` | `Golay.lean` | Turyn $`T \times H \times H`$ coordinate bijection and 3 independent complement signs |
| `23` | `turyn_ml_optimal` | `Golay.lean` | 512-triple absolute-correlation exact soft-ML optimality and tie preservation |
| `24` | `golay_bdd_exact` | `Golay.lean` | Unique weight-$`\le 3`$ syndrome coset leaders and exact hard radius-3 recovery |
| `25` | `mode_s_even_weight` | `ADSB.lean` | Even Hamming weight invariant on every zero-syndrome 112-bit Mode S word |
| `26` | `mode_s_pair_injective` | `ADSB.lean` | Distinct nonzero CRC-24 syndromes across all `112` singletons and `6216` pairs |
| `27` | `mode_s_no_weight_one_to_five` | `ADSB.lean` | Zero codewords of Hamming weight `1..5` in Mode S `[112, 88, 6]` |
| `28` | `mode_s_weight_six` | `ADSB.lean` | Explicit weight-6 zero-syndrome Mode S witness `[0, 1, 34, 57, 81, 107]` |
| `29` | `mode_s_dmin_six` | `ADSB.lean` | Exact $`d_{\min} = 6`$, $`A_6 = 224`$, `2240` triple collisions, `225685` residues |
| `30` | `mode_s_three_error_ambiguity` | `ADSB.lean` | Equidistant weight-3 blind ambiguity proving opt-in/track policy necessity |

### 3.3 Integer Verification, Posterior Bounds & `VTC` (`31–42`, Chapter 1)

| ID | Lean Theorem (`BobcatBounds.*`) | Module | Certified Library Invariant |
|---:|---|---|---|
| `31` | `llr_clamp_safe` | `Verify.lean` | Q8 LLR promotion, `RNE` scaling, `±32767` clamp, and `Int64` overflow safety |
| `32` | `logadd_table_encloses` | `Verify.lean` | Outward 1-ULP `Q16` enclosure across all 8,193 `logadd` table entries |
| `33` | `lse_fold_sound` | `Verify.lean` | Directed `Q16` log-sum-exp left-fold lower/upper mass soundness |
| `34` | `posterior_odds_monotone` | `Verify.lean` | Monotonicity of $`W / (W + D)`$ and $`P(\text{wrong}) \le 1 / (1 + 2^b)`$ |
| `35` | `posterior_tail_conservative` | `Verify.lean` | Conservative `Q16` rival + omitted-tail fold upper-bounds exact alternative mass |
| `36` | `forney_erasure_optimal` | `Verify.lean` | Posterior Bayes-risk optimality of Forney's threshold $`W \ge 2^b D`$ |
| `37` | `np_likelihood_optimal` | `Verify.lean` | Finite Neyman–Pearson likelihood-ratio test detection-power optimality |
| `38` | `sign_mixture_null_mean` | `Verify.lean` | Conditional fair-coin sign mixture satisfies $`\mathbb{E}_0[\mathrm{LR}] \le 1`$ |
| `39` | `np_pfa_bound_log2` | `Verify.lean` | Dependency-free multi-look union bound $`P_0(\text{any accept}) \le 2^{-F}`$ |
| `40` | `joint_check_no_double_credit` | `Verify.lean` | Deterministic CRC check conditioning idempotence (`0` extra evidence bits) |
| `41` | `decision_cell_posterior` | `Verify.lean` | Calibrated observation-cell posterior odds inequality (`Q_cell`) |
| `42` | `verified_commit_required` | `Verify.lean` | Single-use `VerifiedTicket` mandatory gate soundness for every `OK` soft commit |

### 3.4 MRIP / OSD, Trellises, WAVA, HF LDPC, HARQ & Commit Safety (`43–64`, Chapters 3–5)

| ID | Lean Theorem (`BobcatBounds.*`) | Module | Certified Library Invariant |
|---:|---|---|---|
| `43` | `mrip_transform_invertible` | `OSD.lean` | MRIP Gauss–Jordan invertibility ($`G' = U G`$, $`G'[:, I] = I_k`$, same row space) |
| `44` | `mrip_weight_maximal` | `OSD.lean` | Matroid greedy global optimality of MRIP reliability-sum pivot basis |
| `45` | `osd_shell_complete` | `OSD.lean` | Duplicate-free $`\binom{k}{q}`$ reflected-Gray shells and 2-row incremental linearity |
| `46` | `osd_ml_stop_sufficient` | `OSD.lean` | Sorted-pivot threshold $`B_q = \sum_{i=1}^{q+1} a_i`$ guarantees unique global ML |
| `47` | `ebch128_distance_22` | `OSD.lean` | `eBCH(128, 64)` $`\mathbb{F}_{2^7}`$ cyclotomic closure and exact $`d_{\min} = 22`$ |
| `48` | `restricted_erasure_exact` | `OSD.lean` | Restricted erasure uniqueness, residual rank, and Mode S / glare burst bounds |
| `49` | `syndrome_cut_ml` | `Trellis.lean` | Reduced syndrome-cut trellis ML equivalence (`14,972` `POCSAG32`, `220` `BT15` edges) |
| `50` | `viterbi_list_partition` | `Trellis.lean` | Acyclic ACS optimality and disjoint last-deviation serial list-Viterbi split |
| `51` | `wava_trace_closed` | `Trellis.lean` | Circular tail-biting re-encoding closure and $`\le 4T`$ bounded pass cap |
| `52` | `wava_fixed_point_sound` | `Trellis.lean` | WAVA potential-shift fixed point $`V'(s) = V(s) + \lambda`$ certifies global circular ML |
| `53` | `line_trellis_ml` | `Trellis.lean` | 2-state FM0 and 4-state Miller half-symbol bijection and exact trellis ML |
| `54` | `ldpc_systematic_kernel` | `HF.lean` | Permuted systematic $`\mathrm{Im}(G) = \ker(H)`$, `TC128`, and 6 shortened FreeDV profiles |
| `55` | `minsum_layer_bounded` | `HF.lean` | Two-minimum layered min-sum exactness and $`[-127, 127]`$ / `int16` safety bounds |
| `56` | `qrn_bounded_odd_monotone` | `HF.lean` | QRN $`81 v_{\mathrm{nom}} / 4`$ blanking, oddness, monotonicity, and `[-4096, 4096]` cap |
| `57` | `qc_systematic_unique` | `HF.lean` | Lower-bidiagonal VARA QC-LDPC recurrence yields unique zero-syndrome parity |
| `58` | `qc_lifts_no_four_cycles` | `HF.lean` | 4-cycle freedom and punctured RV0 distance $`\ge 4`$ across all 5 lifts $`Z = 16..256`$ |
| `59` | `ir_prefix_nested` | `HF.lean` | Involutive row serialization and nested contiguous IR-HARQ RV intervals |
| `60` | `harq_merge_likelihood` | `HF.lean` | HARQ `8`/`4` visit caps, `±262136` Q8 bounds, and exact observation-fold mismatch |
| `61` | `harq_replay_no_change` | `HF.lean` | Validate-before-write non-mutation and replay / out-of-order round rejection |
| `62` | `failure_no_store` | `Commit.lean` | Zero protected caller stores and byte-for-byte preservation on any non-`OK` status |
| `63` | `batch_commit_atomic` | `Commit.lean` | All-or-nothing $`B`$-lane atomic batch commit and declared-prefix bounds |
| `64` | `ack_reference_sound` | `Commit.lean` | Session-bound trusted-reference VARA ACK gate and deterministic zero false ACKs |
