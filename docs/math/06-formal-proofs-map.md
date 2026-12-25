# Chapter 6: Complete Formal Proofs Map (`71 / 71` Lean 4 Theorems)

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Proof Suite: [`proofs/bobcat_bounds/README.md`](../../proofs/bobcat_bounds/README.md)*

Seventy-one named algebraic, combinatorial, statistical, and transactional specification statements referenced in Chapters 1–5 and 7 are formalized and machine-checked in a self-contained, zero-Mathlib **Lean 4 (`leanprover/lean4:v4.35.0-rc2`)** proof suite under `proofs/bobcat_bounds/`. All **71 public theorems (`01–71`)** across **10 proof modules** close strictly inside Lean's trusted kernel with zero external packages, zero custom axioms, zero unfinished proofs, and zero compiler-trust reductions.

**Exact Formal Verification Scope:** Each theorem proves its stated conclusion under its explicit Lean premises for the pure specification models in `BobcatBounds/*.lean` (exact finite-field transport matrices, polynomial generators, syndrome-cut width sums, directed rational `Q16` log-sum-exp enclosures, and `VerifiedTicket` state-machine contracts). Bobcat does not perform machine-checked C++20/SIMD translation validation or compiled binary extraction; C++20/SIMD correspondence is validated via mechanical **`8,193`-entry integer-entry table equality** (`Fixtures.lean == src/generated/logadd.inc` enforced fail-closed by `scripts/verify_perf_gates.py --check-source`), pinned generator/trellis constants, per-TU ISA/spill auditing (`scripts/audit_isa.py`), and cross-ISA differential and KAT suites across all 9 `bobcat_isa_t` selectors (8 concrete ISA tiers plus `Auto`).

---

## 1. Zero-Mathlib Architecture & Six Fail-Closed Audit Invariants

Reproduce the full kernel verification and source-fixture parity audit:

```bash
cd proofs/bobcat_bounds && lake clean && lake build
lake env lean AxiomAudit.lean
lake env lean Solution.lean
cd ../.. && python3 -B scripts/verify_perf_gates.py --self-test --check-source .
```

`AxiomAudit.lean` runs automatically during `lake build` and fails closed unless all six kernel invariants hold simultaneously:

1. **Definition-Only Specification Isolation:** `Challenge.lean` imports strictly `Init`, `BobcatBounds.Defs`, and `BobcatBounds.Fixtures`—zero implementation proof modules—so theorem statements cannot hide proof tricks or degenerate definitions.
2. **Complete `71 / 71` Syntactically Non-Vacuous Ledger:** Every advertised `BobcatBounds.*` entry (`01..71`) exists, is unique, is a genuine `ConstantInfo.thmInfo`, and has a non-vacuous conclusion ($`\text{type} \ne \mathrm{True}`$).
3. **Kernel Definitional Equality (`isDefEq`):** Every `BobcatBounds.<thm>` type is kernel-checked definitionally equal to `Challenge.stmt_<id>_<thm>`, and `Solution.sol_<id>_<thm>` binds the exact proof term directly.
4. **Minimal Standard Foundations:** Transitive `Lean.collectAxioms` over all 71 public theorems, exported auxiliary lemmas, and semantic witnesses depends on at most `{propext, Quot.sound, Classical.choice}` (`0` custom axioms).
5. **Full-Project AST Scan (`16` Modules):** Every declaration across `BobcatBounds`, all 10 submodule files, `Defs`, `Fixtures`, `Challenge`, `Solution`, and `AxiomAudit` is inspected to reject any `axiomInfo`, `opaqueInfo`, `unsafe` declaration, vacuous `True` theorem, proof hole, or compiler-trust reduction (`Lean.ofReduceBool`, `Lean.trustCompiler`).
6. **Semantic Non-Vacuity & Constructive Premise-Satisfiability Audit:** `verifyAuxiliaryExports` and `verifyNonVacuousWitnesses` verify `BobcatBounds.validQ16RatLogAddScale_canonical` and `BobcatBounds.dual_check_reweighting_lb` alongside **37 unconditional ground witness theorems** (`09, 17, 24, 30, 31, 33–44, 46, 48, 50–52, 54–56, 60–71`). Every witness type is mechanically checked to reject `True`, uninstantiated quantifiers or implications (`Expr.forallE`), and syntactically reflexive `x = x` or `x <= x` tautologies while confirming its kernel proof term invokes the target `BobcatBounds.<thm>`.

---

## 2. Subsystem Coverage Across the 10 Proof Modules

| Proof Module | Theorem IDs | Count | Mathematical & Fixed-Point Model Domain | Corresponding C99 ABI Subsystem |
|---|---|---:|---|---|
| `GF8.lean` | `01–08` | `8` | $`\mathbb{F}_{2^8}`$ moduli, CCSDS trace-dual, `GFNI` transport groupoid | `bobcat_rs1b_*` (`0x11D`/`0x12D`/`0x187`) |
| `CyclicRS.lean` | `09–18` | `10` | Systematic RS, BM, division-free 49B RiBM, Chien/Forney, transport | `bobcat_rs1b_{encode,decode,decode_soft}` |
| `Golay.lean` | `19–24` | `6` | M17 `(24,12,8)` spectrum, self-duality, Turyn 512-triple ML, BDD | `bobcat_golay_short_*` (`M17`) |
| `ADSB.lean` | `25–30` | `6` | Mode S `[112,88,6]` weight structure, $`A_6 = 224`$, radius-3 BDD impossibility | `bobcat_adsb_decode` (experimental opt-in) |
| `Verify.lean` | `31–42` | `12` | Q8 ingest, 8193-entry rational `Q16` LSE, Forney, NP union, `Q_cell`, `VTC` | `bobcat_quantize`, `bobcat_verify` |
| `OSD.lean` | `43–48, 65` | `7` | MRIP Gauss–Jordan, matroid max, Gray shells, ML stop, `eBCH(128,64)`, RS wire-byte DP tail | `bobcat_osd_*`, `RS_BIT_ERASURES`, `adsb` |
| `Trellis.lean` | `49–53, 66` | `6` | Syndrome-cut trellises, list Viterbi, 4-pass WAVA fixed point & 2nd-path gap ML, FM0/Miller | `bobcat_golay_short_*`, `bobcat_viterbi_wava_*`, `bobcat_mlse_*` |
| `HF.lean` | `54–61` | `8` | Systematic LDPC, layered min-sum + CSR dual LB, QRN, 5-lift QC-LDPC, IR-HARQ | `bobcat_ldpc_hf_*`, `bobcat_vara_hf_*` |
| `Commit.lean` | `62–64` | `3` | Zero-store failure safety, atomic `B`-lane commit, trusted-ref ACK gate | All 67 `BOBCAT_2.0` exports & `bobcat_vara_hf_ack` |
| `TPC.lean` | `67–71` | `5` | Chien-free $`t = 2`$ `eBCH` quadratic locators, 2D $`d_{\min} = 36`$ product distance, reflected-Gray Chase–Pyndiah extrinsics, dual-tail `VTC`, and ISO/IEC 18004 `QR Model 2` multi-block atomic commit | `bobcat_tpc_*`, `bobcat_qr_model2_*` |

---

## 3. Complete `71 / 71` Theorem-to-Model-Invariant Ledger

### 3.1 $`\mathbb{F}_{2^8}`$ Arithmetic & Cyclic Reed–Solomon (`01–18`, Chapter 2)

| ID | Lean Theorem (`BobcatBounds.*`) | Module | Certified Specification Invariant |
|---:|---|---|---|
| `01` | `gf8_moduli_irreducible` | `GF8.lean` | Degree-8 irreducibility of `0x11B`, `0x11D`, `0x12D`, `0x187` over $`\mathbb{F}_2`$ |
| `02` | `gf8_mul_inverse` | `GF8.lean` | Commutative field axioms and $`x \cdot x^{254} = 1`$ for every $`x \ne 0`$ |
| `03` | `gfni_affine_rows` | `GF8.lean` | `VGF2P8AFFINEQB` bit-row parity semantics and $`\mathbb{F}_2`$-linearity |
| `04` | `gf8_forward_maps` | `GF8.lean` | Forward `GFNI` field isomorphisms from wire fields into AES `0x11B` |
| `05` | `gf8_inverse_maps` | `GF8.lean` | Two-sided inverse `GFNI` matrix pairs and `0x0102040810204080` identity |
| `06` | `ccsds_trace_dual` | `GF8.lean` | CCSDS `0x187` Berlekamp trace-dual formula and `Taltab` bijection (`1 = 0x7b`, $`\alpha = \texttt{0xaf}`$) |
| `07` | `ccsds_dual_gfni` | `GF8.lean` | Single-instruction direct CCSDS dual $`\leftrightarrow`$ AES `0x11B` maps |
| `08` | `gf8_transport_groupoid` | `GF8.lean` | 4-representation coherent groupoid and `0x187 -> 0x11D` `prim = 11 -> 146` map |
| `09` | `rs_roots_distinct` | `CyclicRS.lean` | Nonzero pairwise-distinct wire locators $`X_j = \beta^{n-1-j}`$ and roots $`\rho_i`$ |
| `10` | `rs_systematic_shortening` | `CyclicRS.lean` | Systematic LFSR encoding, zero syndrome, and virtual zero-shortening commutation |
| `11` | `rs_modified_syndromes` | `CyclicRS.lean` | Floor-shifted erasure convolution $`\widetilde{S}(z)`$ cancels all $`e \le r`$ declared erasures |
| `12` | `bm_prefix_minimal` | `CyclicRS.lean` | Normalized Berlekamp–Massey achieves minimal LFSR span on every prefix |
| `13` | `ribm_scaled_equivalence` | `CyclicRS.lean` | Division-free 49-byte RiBM preserves common nonzero scale $`\alpha = C_0 \ne 0`$ |
| `14` | `bm_locator_exact` | `CyclicRS.lean` | Exact monic unknown-error locator recovery whenever $`2t + e \le n - k`$ |
| `15` | `chien_simple_roots` | `CyclicRS.lean` | Reciprocal Chien roots match exact error positions with $`\Lambda'(X_j^{-1}) \ne 0`$ |
| `16` | `forney_magnitude_exact` | `CyclicRS.lean` | Forney formula recovers exact error and clean-erasure magnitudes |
| `17` | `rs_decode_radius` | `CyclicRS.lean` | Unique mixed error-erasure bounded-distance recovery within $`2t + e \le r`$ |
| `18` | `rs_decode_transport` | `CyclicRS.lean` | Exact commutation of `rsEncode` and `rsDecodeHard` across `GFNI` field transport |

### 3.2 Extended Golay $`(24, 12, 8)`$ & Mode S `[112, 88, 6]` (`19–30`, Chapters 3 & 5)

| ID | Lean Theorem (`BobcatBounds.*`) | Module | Certified Specification Invariant |
|---:|---|---|---|
| `19` | `golay_systematic_bijection` | `Golay.lean` | M17 $`(24, 12)`$ linearity, injectivity, and 12 pinned generator parity rows |
| `20` | `golay_spectrum_distance` | `Golay.lean` | Exact weight enumerator `1, 759, 2576, 759, 1` and exact $`d_{\min} = 8`$ |
| `21` | `golay_doubly_even_self_dual` | `Golay.lean` | Doubly-even weights ($`4 \mid \mathrm{wt}(c)`$) and self-duality ($`\mathcal{C}^\perp = \mathcal{C}`$) |
| `22` | `turyn_partition_bijective` | `Golay.lean` | Turyn $`T \times H \times H`$ coordinate bijection and 3 independent complement signs |
| `23` | `turyn_ml_optimal` | `Golay.lean` | 512-triple absolute-correlation exact soft-ML optimality and tie preservation |
| `24` | `golay_bdd_exact` | `Golay.lean` | Unique weight $`\le 3`$ syndrome coset leaders and exact hard radius-3 recovery |
| `25` | `mode_s_even_weight` | `ADSB.lean` | Even Hamming weight invariant on every zero-syndrome 112-bit Mode S word |
| `26` | `mode_s_pair_injective` | `ADSB.lean` | Distinct nonzero CRC-24 syndromes across all `112` singletons and `6216` pairs |
| `27` | `mode_s_no_weight_one_to_five` | `ADSB.lean` | Zero codewords of Hamming weight `1..5` in Mode S `[112, 88, 6]` |
| `28` | `mode_s_weight_six` | `ADSB.lean` | Explicit weight-6 zero-syndrome Mode S witness `[0, 1, 34, 57, 81, 107]` |
| `29` | `mode_s_dmin_six` | `ADSB.lean` | Exact $`d_{\min} = 6`$, $`A_6 = 224`$, `2240` triple collisions, `225685` residues |
| `30` | `mode_s_three_error_ambiguity` | `ADSB.lean` | Equidistant weight-3 witness and universal impossibility of blind radius-3 unique BDD |

### 3.3 Integer Verification, Posterior Bounds & `VTC` (`31–42`, Chapter 1)

| ID | Lean Theorem (`BobcatBounds.*`) | Module | Certified Specification Invariant |
|---:|---|---|---|
| `31` | `llr_clamp_safe` | `Verify.lean` | Q8 LLR promotion, `RNE` scaling, `±32767` clamp, and `Int64` overflow safety |
| `32` | `logadd_table_encloses` | `Verify.lean` | Outward 1-ULP `Q16` enclosure across all 8,193 `logadd` table entries |
| `33` | `lse_fold_sound` | `Verify.lean` | Constructive positive-rational `Q16RatScale` witness and directed `Q16` LSE fold soundness |
| `34` | `posterior_odds_monotone` | `Verify.lean` | Monotonicity of $`W / (W + D)`$ and $`P(\text{wrong}) \le 1 / (1 + 2^b)`$ |
| `35` | `posterior_tail_conservative` | `Verify.lean` | Non-vacuous positive-mass `Q16RatScale` witness and conservative `Q16` alternative-mass fold |
| `36` | `forney_erasure_optimal` | `Verify.lean` | Posterior Bayes-risk optimality of Forney's threshold $`W \ge 2^b D`$ |
| `37` | `np_likelihood_optimal` | `Verify.lean` | Finite Neyman–Pearson likelihood-ratio test detection-power optimality |
| `38` | `sign_mixture_null_mean` | `Verify.lean` | Conditional joint fair-coin sign mixture satisfies $`\mathbb{E}_0[\mathrm{LR}] \le 1`$ |
| `39` | `np_pfa_bound_log2` | `Verify.lean` | Dependency-free multi-look union bound $`P_0(\text{any accept}) \le 2^{-F}`$ |
| `40` | `joint_check_no_double_credit` | `Verify.lean` | Deterministic CRC check conditioning idempotence (`0` extra evidence bits) |
| `41` | `decision_cell_posterior` | `Verify.lean` | Calibrated observation-cell posterior odds inequality (`Q_cell`) |
| `42` | `verified_commit_required` | `Verify.lean` | Single-use `VerifiedTicket` mandatory gate soundness for every `OK` soft commit |

### 3.4 MRIP / OSD, Trellises, WAVA, HF LDPC, HARQ, TPC, QR Model 2 & Commit Safety (`43–71`, Chapters 3–5 & 7)

| ID | Lean Theorem (`BobcatBounds.*`) | Module | Certified Specification Invariant |
|---:|---|---|---|
| `43` | `mrip_transform_invertible` | `OSD.lean` | MRIP Gauss–Jordan invertibility ($`G' = U G`$, $`G'[:, I] = I_k`$, same row space) |
| `44` | `mrip_weight_maximal` | `OSD.lean` | Matroid greedy global optimality of MRIP reliability-sum pivot basis |
| `45` | `osd_shell_complete` | `OSD.lean` | Duplicate-free $`\binom{k}{q}`$ reflected-Gray shells and 2-row incremental linearity |
| `46` | `osd_ml_stop_sufficient` | `OSD.lean` | Sorted-pivot $`B_q = \sum_{i=1}^{q+1} a_i`$: global ML under $`\le B_q`$, unique global ML when strictly best among visited $`\le q`$ and $`\lt B_q`$ |
| `47` | `ebch128_distance_22` | `OSD.lean` | `eBCH(128, 64)` $`\mathbb{F}_{2^7}`$ cyclotomic closure and exact $`d_{\min} = 22`$ |
| `48` | `restricted_erasure_exact` | `OSD.lean` | Restricted erasure uniqueness, residual rank, and Mode S / glare burst bounds |
| `49` | `syndrome_cut_ml` | `Trellis.lean` | Reduced syndrome-cut zero-syndrome equivalence & ML path existence for any column order, plus inclusive-rank cut sums `14,972` (`POCSAG32`) and `220` (`BT15`) |
| `50` | `viterbi_list_partition` | `Trellis.lean` | Acyclic ACS optimality, disjoint last-deviation split, and sorted frontier step invariants |
| `51` | `wava_trace_closed` | `Trellis.lean` | Circular tail-biting re-encoding, 4-pass ($`4T`$) WAVA closure, and periodic fixed-point preservation |
| `52` | `wava_fixed_point_sound` | `Trellis.lean` | Native survivor traceback tie-bit correspondence, equal-distance witness, `BOBCAT_V_TIE` rejection & circular ML |
| `53` | `line_trellis_ml` | `Trellis.lean` | 2-state FM0 and 4-state Miller half-symbol bijection and exact trellis ML |
| `54` | `ldpc_systematic_kernel` | `HF.lean` | Permuted systematic $`\mathrm{Im}(G) = \ker(H)`$, `TC128`, and 6 FreeDV profiles (`3` with nonzero shortening) |
| `55` | `minsum_layer_bounded` | `HF.lean` | Clamp-for-min-only min-sum, `-16384`-pinned `[-23242, 6985]` `int16` bounds, and 2/3/list-row dual parity LB |
| `56` | `qrn_bounded_odd_monotone` | `HF.lean` | QRN $`81 v_{\mathrm{nom}} / 4`$ blanking, oddness, monotonicity, and `[-4096, 4096]` cap |
| `57` | `qc_systematic_unique` | `HF.lean` | Lower-bidiagonal VARA QC-LDPC recurrence yields unique zero-syndrome parity |
| `58` | `qc_lifts_no_four_cycles` | `HF.lean` | 4-cycle freedom and punctured RV0 distance $`\ge 4`$ across all 5 lifts $`Z = 16..256`$ |
| `59` | `ir_prefix_nested` | `HF.lean` | Involutive row serialization and nested contiguous IR-HARQ RV intervals |
| `60` | `harq_merge_likelihood` | `HF.lean` | HARQ `8`/`4` visit caps, `(k == 128 ? 8 : 4) * (5 - rate)` budget, `±262136` Q8 & mismatch identity |
| `61` | `harq_replay_no_change` | `HF.lean` | Validate-before-write non-mutation, `k = 128` vs `k != 128` look budget, and replay rejection |
| `62` | `failure_no_store` | `Commit.lean` | Zero protected caller stores and unconsumed tokens on any non-`OK` public, `commitSoft`, or RS1B batch status |
| `63` | `batch_commit_atomic` | `Commit.lean` | Issuance vs pointer/cookie/epoch validation split and atomic $`B`$-lane RS1B sequential commit-loop refinement |
| `64` | `ack_reference_sound` | `Commit.lean` | Trusted-reference `bobcat_vara_hf_ack` (`ack_entry`) VTC gate and zero false-ACK writes |
| `65` | `osd_byte_dp_tail_conservative` | `OSD.lean` | RS physical wire-byte grouping (`col >> 3`, pure-pivot $`+\infty`$), subtraction-free `Q16RatScale` capped DP & conservative tail clamp |
| `66` | `wava_second_path_gap_ml` | `Trellis.lean` | Path-distinct $`1T`$-pass WAVA second-path gap invariant ($`\mathrm{cost}(p) \ge \mathrm{best}[u] + \mathrm{gap}[u]`$) & global circular-ML optimality certificate |
| `67` | `ebch_t2_quadratic_locator_iff` | `TPC.lean` | Chien-free Artin–Schreier $`u^2 + u = (S_3 / S_1^3) \oplus 1`$ (`trace == 0`) characterization of all weight $`\le 2`$ `eBCH(128,113,6)` & `eBCH(256,239,6)` errors |
| `68` | `tpc_product_distance_36` | `TPC.lean` | Tensor-product subcode characterization $`\mathcal{C}_{\mathrm{row}} \otimes \mathcal{C}_{\mathrm{col}}`$ and exact 2D minimum distance $`d_{\min} = 36`$ with constructive weight-36 witness |
| `69` | `tpc_gray_syndrome_extrinsic_sound` | `TPC.lean` | Reflected-Gray $`O(1)`$ incremental $`(S_1, S_3, p)`$ recurrence and exact Euclidean/correlation disagreement equivalence $`M(c) = \sum_{j \in \Delta} \lvert L_j \rvert`$ |
| `70` | `tpc_dual_tail_vtc_sound` | `TPC.lean` | 2D $`d_{\min} = 36`$ row/column dual & injective Steiner-4 (`d_min = 6 > 4`) `Q16` analytic `omitted_hi` enclosure soundness for `bobcat_verify` |
| `71` | `qr_model2_deinterleave_bijection_atomic` | `TPC.lean` | Bijectivity of ISO/IEC 18004 `QR Model 2` masked zig-zag module traversal + Group-1/Group-2 block deinterleaving and 2-phase atomic multi-block `VerifiedTicket` commit (`looks >= total_blocks`) |

---

## 4. Constructive Non-Vacuity, Dual Check Reweighting & Source-Fixture Binding

### 4.1 Positive-Rational `Q16RatScale` & 16-Factor Q60 Dyadic Witness (`33, 35`)

`Defs.lean` models the `Q16` base-2 scale via strictly positive rationals `Q16RatScale` ($`\mathrm{num}(q) \gt 0`$, $`\mathrm{den}(q) \gt 0`$). Writing $`q = 65536 k + r`$ ($`r \in \{0, \dots, 65535\}`$), `Verify.lean` constructs `canonicalQ16RatScale` from 16 pinned Q60 dyadic roots $`R_b = \mathrm{round}(2^{60} \cdot 2^{2^b / 65536})`$ over denominator $`2^{960}`$:

```math
M(r) = \prod_{b=0}^{15} \begin{cases} R_b & \text{if } (r \gg b) \mathbin{\&} 1 = 1, \\ 2^{60} & \text{otherwise,} \end{cases} \qquad \frac{\mathrm{num}(q)}{\mathrm{den}(q)} = \frac{M(r)}{2^{960}} \cdot 2^k.
```

`BobcatBounds.validQ16RatLogAddScale_canonical` proves monotonicity, exact octave scaling, and outward floor/ceil addition enclosures across all 8,193 `kLogAddFloorQ16`/`kLogAddCeilQ16` entries and the $`\gt 32`$-octave tail.

### 4.2 CSR Single/2-Row & Shortened Dual Check Reweighting (`55`)

`BobcatBounds.dual_check_reweighting_lb` proves that the dual potential mirrored by `compute_ldpc_dual_reweight_q8` starts at exact equality with $`D(\ell, c')`$ (`HF.lean:1161–1163`) and preserves an assumed lower-bound invariant across single rows, 2-row XOR sums, and FreeDV shortened masks for any $`c'`$ and reference $`\hat{c}`$ ($`d = c' \oplus \hat{c}`$) satisfying parity-compatible difference, shortening-consistency, and residual-budget premises (`HF.lean:1201–1214`):

```math
\Phi(F, \mathrm{err}, \mathrm{clean}; d) = F + \sum_{j : d_j = 0} \mathrm{err}_j + \sum_{j : d_j = 1} \mathrm{clean}_j \le D(\ell, c'),
\qquad F + \alpha \le \Phi' \le \Phi.
```

(Similarly, theorem `54`, `BobcatBounds.ldpc_systematic_kernel`, proves the generic systematic-generator kernel property under inverse/permutation premises and concretely certifies `TC128` rather than individually proving matrix rank for all 16 native graphs.)

### 4.3 Mode S Radius-3 Impossibility, HARQ Budget, Trusted ACK & Mechanical Table Parity (`30, 60, 61, 64`)

- **Mode S Universal Radius-3 Impossibility (`30`):** Proves no single-word decoder $`\{0, 1\}^{112} \to \mathrm{Option}(\{0, 1\}^{112})`$ uniquely recovers all zero-syndrome Mode S codewords under arbitrary weight $`\le 3`$ errors.
- **HARQ Look Budget & Trusted ACK (`60, 61, 64`):** Enforces $`L_{\min}(k, \mathrm{rate}) = (\text{if } k = 128 \text{ then } 8 \text{ else } 4) \cdot (5 - \mathrm{rate})`$ and requires both `VerifiedTicket` acceptance and `stagedPayload = trustedRef.payloadBytes` in `bobcat_vara_hf_ack`.
- **Mechanical 8,193-Entry Table Binding (`scripts/verify_perf_gates.py`):** `--check-source` verifies exact integer equality across all `8,193` entries between `Fixtures.lean` and `src/generated/logadd.inc`.
