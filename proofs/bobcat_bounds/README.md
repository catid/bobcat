# `bobcat_bounds` — Zero-Mathlib Lean 4 Proof Suite (`BOBCAT_2.0`, Complete `71 / 71` Closure)

This directory contains the self-contained, zero-dependency **Lean 4 (`leanprover/lean4:v4.35.0-rc2`)** formalization of the complete `BOBCAT_2.0` algebraic, combinatorial, statistical, and memory-safety specification ledger across **Milestones M0 through M4 and `BOBCAT_2.0`**.

All **71 closed public theorems (`IDs 01..71`)** across all **10 proof modules** (`GF8`, `CyclicRS`, `Golay`, `ADSB`, `Verify`, `OSD`, `Trellis`, `HF`, `Commit`, `TPC`) compile strictly inside Lean's trusted kernel (`0` external packages, `0` custom postulates, `0` unfinished proofs, and `0` compiler-trust tactics).

## 1. Build & Independent Audit Commands

Run from `proofs/bobcat_bounds/`:

```bash
lake clean && lake build -KleanArgs=-DwarningAsError=true
lake env lean AxiomAudit.lean
lake env lean Solution.lean
lake env leanchecker BobcatBounds
lake env leanchecker Solution
lake env leanchecker AxiomAudit
```

`AxiomAudit.lean` executes automatically during `lake build` and fails closed unless all six invariants hold:

1. **Definition-Only `Challenge` Isolation:** `Challenge.lean` imports `Init`, `BobcatBounds.Defs`, and `BobcatBounds.Fixtures` **only** (`0` implementation module imports).
2. **Complete `71 / 71` Theorem Ledger (`01..71`):** Every advertised `BobcatBounds.*` constant exists, is unique, is a genuine `ConstantInfo.thmInfo`, and has a non-vacuous conclusion ($`\text{type} \ne \mathrm{True}`$).
3. **Kernel Definitional Equality (`isDefEq`) & Structural Wrapper-Free Binding:** Every `BobcatBounds.<thm>` type is definitionally equal to its specification `Challenge.stmt_<id>_<thm>`, and `isDirectWrapperFreeBinding` verifies structurally that `Solution.sol_<id>_<thm>` binds the exact `BobcatBounds.<thm>` constant (or pure eta-spine) without intermediate wrappers such as `id`.
4. **Minimal Standard Foundations:** Transitive `Lean.collectAxioms` across all 71 theorems uses at most `{propext, Quot.sound, Classical.choice}`.
5. **Full-Project AST Scan (`16` Modules):** Scans every constant across `BobcatBounds`, `BobcatBounds.*`, `Challenge`, `Solution`, and `AxiomAudit` to reject any `axiomInfo`, `opaqueInfo`, `unsafe` declaration, vacuous `True` theorem, proof hole, or compiler-trust reduction (`Lean.ofReduceBool`, `Lean.trustCompiler`).
6. **Semantic Non-Vacuity & Constructive Premise-Satisfiability Audit:** Verifies exported `BobcatBounds.validQ16RatLogAddScale_canonical` and `BobcatBounds.dual_check_reweighting_lb` together with **37 unconditional ground witness theorems** (`09, 17, 24, 30, 31, 33..44, 46, 48, 50..52, 54..56, 60..71`) rejecting `True`, uninstantiated `∀`/`→`, and syntactically reflexive `x = x` / `x <= x` types, paired with mechanical 8,193-entry `Fixtures.lean == src/generated/logadd.inc` parity in `scripts/verify_perf_gates.py --check-source`.

## 2. Formalized Mathematical Models

### 2.1 $`\mathbb{F}_{2^8}`$ Field Arithmetic & Intel `GFNI` Transport Groupoid (`GF8.lean`, `01..08`)

Over $`\mathbb{F}_2[x]`$, byte multiplication modulo each irreducible degree-8 modulus $`m(x) \in \{\texttt{0x11B}, \texttt{0x11D}, \texttt{0x12D}, \texttt{0x187}\}`$ satisfies $`x \cdot x^{254} = 1`$ for all $`x \ne 0`$, and the Intel `VGF2P8AFFINEQB` qword-lane affine operator computes the eight inner-product parity rows:

```math
F_M(x)_i = \bigoplus_{k=0}^{7} x_k \cdot M_{8(7 - i) + k}, \qquad 0 \le i \lt 8.
```

Across the four `rs1b` wire representations $`\mathcal{R} = \{\texttt{poly11D}, \texttt{poly12D}, \texttt{poly187}, \texttt{dual187}\}`$ (including the CCSDS trace-dual basis $`u_j = \mathrm{Tr}_{\mathbb{F}_{2^8}/\mathbb{F}_2}(x\,\alpha^{117(7-j)})`$), the single-instruction maps $`F_s : s \to \texttt{0x11B}`$ and $`F_s^{-1} : \texttt{0x11B} \to s`$ form a coherent ring-isomorphism groupoid $`\phi_{s,t} = F_t^{-1} \circ F_s`$ with $`\phi_{\texttt{187},\texttt{11D}}(\beta_{\texttt{187}}(11)) = \beta_{\texttt{11D}}(146)`$.

### 2.2 Cyclic Reed–Solomon, Berlekamp–Massey / RiBM & Field Transport (`CyclicRS.lean`, `09..18`)

For valid RS parameters $`(n, k, \mathrm{fcr}, \mathrm{prim})`$ with $`1 \le k \lt n \le 255`$, $`r = n - k`$, $`\gcd(\mathrm{prim}, 255) = 1`$, wire locators $`X_j = \beta^{n - 1 - j}`$, and generator roots $`\rho_i = \beta^{\mathrm{fcr} + i}`$:

- Systematic LFSR encoding commutes with arbitrary leading zero-shortening, and erasure-modified syndromes $`\widetilde{S}(z) = (S(z)\Gamma(z) \bmod z^r) \div z^e`$ cancel all $`e = \lvert E \rvert \le r`$ declared erasures.
- Normalized Berlekamp–Massey achieves minimal LFSR span at every prefix (`12`), unconditional division-free RiBM (updating $`C`$ even when $`d = 0`$) maintains a nonzero common scale $`\alpha = C_0 \ne 0`$ across $`(C, \Lambda, \Omega)`$ and packs pre-$`\Gamma`$ $`C_{\mathrm{uf}}`$ ($`L \le 16`$) inside the 49-byte active layout before $`\Gamma`$ post-multiplication (`13`), and whenever $`2t + e \le r`$ the BM/Chien/Forney decoder uniquely recovers the transmitted codeword (`14..17`) and commutes exactly with `GFNI` field transport (`18`).

### 2.3 Extended Golay $`(24, 12, 8)`$, Turyn Soft-ML & Mode S `[112, 88, 6]` (`Golay.lean`, `19..24`; `ADSB.lean`, `25..30`)

- **M17 Extended Golay (`19..24`):** $`G_{\mathrm{M17}}`$ is a doubly-even self-dual $`(24, 12, 8)`$ code ($`A_0 = A_{24} = 1`$, $`A_8 = A_{16} = 759`$, $`A_{12} = 2576`$) with unique weight-$`\le 3`$ syndrome leaders; the $`8^3 = 512`$-triple Turyn quotient decomposition attains global soft-ML optimality:

```math
2 \min_{c \in \mathcal{C}} D(\ell, c) = \sum_{i=0}^{23} \lvert \ell_i \rvert - \max_{(\bar{t}, \bar{a}, \bar{b}) \in (T/\mathbf{1}) \times (H/\mathbf{1})^2} \Bigl(\lvert S_{A_0}(\bar{t} \oplus \bar{a}) \rvert + \lvert S_{A_1}(\bar{t} \oplus \bar{b}) \rvert + \lvert S_{A_2}(\bar{t} \oplus \bar{a} \oplus \bar{b}) \rvert\Bigr).
```

- **Mode S CRC-24 (`25..30`):** Every divisible support has even weight; all $`112`$ singletons and all $`\binom{112}{2} = 6216`$ pairs have distinct nonzero syndromes; weights $`1..5`$ are excluded; exact minimum distance is $`d_{\min} = 6`$ with $`A_6 = 224`$ weight-6 codewords, $`2240`$ unordered triple collisions, $`225685`$ occupied triple residues out of $`\binom{112}{3} = 227920`$, and provable blind single-word 3-error ambiguity plus universal radius-3 unique-BDD impossibility (`30`).

### 2.4 `bobcat_verify` Q16 Enclosure, Statistical Calibration & `VTC` (`Verify.lean`, `31..42`; `Commit.lean`, `62..64`)

- **Q8 Ingest & Q16 Log-Sum-Exp Enclosure (`31..35`):** Clamped ties-to-even ingest bounds the 64-bit intermediate product $`\lvert x \rvert \cdot 256 \cdot \mathrm{scale}_{\mathrm{Q16}} + 32768 \le 2^{63} - 1`$ across 8-bit and 16-bit inputs and prevents `Int64` overflow up to $`65536`$ observations and $`8`$ HARQ visits; the 8193-entry `logadd` table encloses $`65536 \log_2(1 + 2^{-j/256})`$ (bound byte-for-byte to `src/generated/logadd.inc` by `verify_perf_gates.py`), and constructive positive-rational `Q16RatScale` (`canonicalQ16RatScale`, `validQ16RatLogAddScale_canonical`) certifies non-vacuous directed LSE folds and conservative alternative-mass bounds $`D_{\mathrm{exact}}`$.
- **Forney, Neyman–Pearson, No-Double-Credit & `Q_cell` (`36..41`):** Threshold $`W \ge 2^b D`$ minimizes posterior Bayes risk; finite LR tests maximize detection power; fair-coin sign mixtures satisfy $`\mathbb{E}_0[\mathrm{LR}] \le 1`$, multi-look union bounds yield $`2^F P_0(\text{any accept}) \le 1`$, deterministic CRC folding is idempotent (`0` extra credit), and calibrated cell masses satisfy both rational-prior $`p_{\mathrm{num}}/p_{\mathrm{den}}`$ bounds and exact fractional-octave Q48/Q16/Q60/Q96 `cellForneyPassQ96` certification via the 16-entry $`\lceil 2^{60 - 2^{-(k+1)}} \rceil`$ root table (`kPow2NegKCeilQ60`):

```math
M_{\mathrm{wrong}}(T) \cdot \bigl(2^F p_{\mathrm{den}}(Q - u)\,l\bigr) \le M_{\mathrm{correct}}(T) \cdot \bigl(2^F p_{\mathrm{den}} u\,l + p_{\mathrm{num}} Q^2\bigr).
```

- **Verify-Then-Commit & Trusted ACK (`42, 62..64`):** Soft commits require a valid single-use `VerifiedTicket`; `VerifiedTicketSlot.issue` and `rs1bPrepareBatchCommits` enforce full acceptance predicates ($`w \lt \text{candidateCount}`$, finite `logPostRatio`, mandatory flags, no tie) and non-null/distinct output buffers at token issuance (`src/core/commit.cpp:17-45`, `src/rs1b/soft.cpp:1407-1618`), whereas `validateSoft` checks active unconsumed lifecycle plus staged pointer, length, profile-cookie, and generation-epoch identity at commit validation (`src/core/commit.cpp:47-69`, `src/rs1b/soft.cpp:1620-1648`) so `rs1bSoftBatchExec` performs **zero** caller stores on any non-`OK` return, marks committed tokens `consumed = true`, and refines `runAtomicBatch`; in trusted-reference mode (`bobcat_vara_hf_ack` / `src/vara_hf/engine.cpp:ack_entry`), `varaAckStep` emits a 16-byte ACK only when `VerifiedTicket` passes and `stagedPayload` matches `trusted_payload` byte-for-byte.

### 2.5 MRIP / OSD, `eBCH(128, 64)` & Trellis / WAVA Decoding (`OSD.lean`, `43..48, 65`; `Trellis.lean`, `49..53, 66`)

- **MRIP, OSD, Wire-Byte Capped Q16 DP & `eBCH(128, 64)` (`43..48, 65`):** Greedy MRIP Gauss–Jordan elimination selects a maximum-reliability $`k`$-column basis (`43, 44`); reflected-Gray shells enumerate all $`\binom{k}{q}`$ pivot flips without duplicates (`45`) with sorted-pivot threshold $`\sum_{s=0}^{q} \lvert \ell_{\pi_s} \rvert`$ guaranteeing global ML optimality (`46`); `eBCH(128, 64)` has exact minimum distance $`d_{\min} = 22`$ over $`\mathbb{F}_{2^7}`$ (`47`), and restricted erasures preserve residual check rank $`\mathrm{rank}(H) - \mathrm{rank}(H_E)`$ including every $`\le 24`$-bit contiguous Mode S burst (`48`); and RS physical wire-byte grouping (`byte_idx = col >> 3`, pure-pivot wire bytes $`= +\infty`$) dominates bit-distance parameters ($`h_{\mathrm{byte}} \le h_{\mathrm{bit}}`$ and sorted clean-byte prefix sums $`A_{\mathrm{byte}}(r) \ge A_{\mathrm{bit}}(r)`$), excludes impossible unvisited shells with $`(d_{\mathrm{byte}} - h_{\mathrm{byte}}) - w \gt n_{\mathrm{avail}}`$, and feeds a subtraction-free capped $`(\mathrm{cap} + 1)`$-state ($`\mathrm{cap} = \max(d_{\mathrm{rem}}, q + 1)`$, i.e. $`\max(d_{\mathrm{rem}}, q + 1) + 1`$ states versus $`q + 2`$ in the stock bit-level tail DP) `Q16RatScale` `logaddHiWith` dynamic program (`osdLogDpRunHiWith`, `osdByteTailFoldHiWith`) that resists $`2^{65} \gt 2^{64}`$ linear-DP `uint64` overflow on heavy erasure frames while clamping `min(upper_q16, stock_hi_q16)` conservatively into `posterior_tail_conservative` (`65`).
- **Syndrome-Cut, List-Viterbi, WAVA Second-Path Gap & Line Trellises (`49..53, 66`):** Intersection-of-spans syndrome cuts characterize zero-syndrome codewords with universal rank-nullity executed branch totals `21756` (`POCSAG32`) and `316` (`BT15`) alongside inclusive-rank cut sums `14972` and `220` (`49`); last-deviation splits form pairwise-disjoint subspace partitions while bounded sorted `listFrontierInsert` and `listFrontierPopStep` preserve capacity and `Pairwise` cost ordering (`50`); tail-biting closed survivors re-encode circularly under both 4-pass unwrapped WAVA (`wavaRun4Passes`, $`4T`$ steps) and the 2-pass constant-offset early-exit shortcut (`wavaRun2PassShortcut`, $`2T`$ or $`4T`$ steps, exact Pass-4 survivor equivalence) with uniform shift invariance and periodic Bellman fixed-point preservation (`51`); native 2-bit forward ACS plus backward survivor traceback (`convNativeForwardWin`, `convNativeTraceback`) scanning `(wb & 2u) != 0u` in the post-pass single-source lap matches `trellisSingleSourceRunTie`, separates `circular_ml_certified` drop on suboptimal same-state or cross-state survivors ($`c_O \lt d_{\mathrm{top}}`$, `wavaPostPassCertified = false`, `wavaDetectCircularTie = false`) from genuine equal-metric ties ($`c_O = d_{\mathrm{top}}`$, `wavaDetectCircularTie = true`), and witnesses distinct equal-distance competing codewords ($`p_1 \ne p_2`$ at cost $`d_{\mathrm{top}}`$) under same-state or cross-state ($`\text{pass0\_norm} + \text{pass1\_end}[s] \le d_{\mathrm{top}}`$) ties to force `BOBCAT_V_TIE` rejection (`accepted = false`) (`52`); 2-state FM0 / 4-state Miller trellises achieve exact half-symbol ML (`53`); and path-distinct $`1T`$-pass WAVA binary-merge second-path gap tracking (`wavaPassRunGap`) commutes identically with `wavaPassRunTie` and `trellisSingleSourceRunTie`, maintains $`\mathrm{cost}(p) \ge \mathrm{best}[u] + \mathrm{gap}[u]`$ with exact second-path attainment across every non-winning trajectory $`p \to u`$, yields forced-start diagonal lower bounds $`\mathrm{best}[u] - \phi[u] + \mathrm{gap}[u]`$ on open survivors ($`\mathrm{orig}[u] \ne u`$), and certifies unique global circular-ML codewords across all $`S`$ states (`wavaGapCertifiesUniqueCircularMl`) with native `wavaDetectCircularTie = false` and `wavaPostPassCertified = true` (`66`).

### 2.6 HF LDPC, Min-Sum, QRN, VARA QC-LDPC & Incremental HARQ (`HF.lean`, `54..61`)

- **Systematic LDPC, Min-Sum & QRN (`54..56`):** Invertible parity submatrices yield $`\mathrm{Im}(G) = \ker(H)`$ across permuted systematic layouts (certified on `TC128` row `0x0e69166bef4c0bc2` and 6 shortened FreeDV profiles); clamp-for-min-only two-minimum layered scans emit $`[-127, 127]`$ extrinsics for arbitrary unclamped inputs while $`-16384`$-pinned shortened and $`[-127, 127]`$ active variable accumulators preserve exact unclamped totals without signed `int16` overflow across column degrees $`\mathrm{deg} \le 16`$ ($`[-18416, 2159]`$ / $`[-18416, 18416]`$), $`\mathrm{deg} \le 54`$ ($`[-23242, 6985]`$, maximum DATAC parent column degree), and $`\mathrm{deg} \le 129`$ ($`[-32768, 32767]`$), paired with finite 1/2/3/list-row $`\mathbb{F}_2`$ dual parity closure in `BobcatBounds.dual_check_reweighting_lb`; QRN tone LLRs blank above $`81 v_{\mathrm{nom}} / 4`$ and are odd, monotone, and bounded in $`[-4096, 4096]`$.
- **VARA QC-LDPC & IR-HARQ (`57..61`):** Lower-bidiagonal parity encoding is the unique zero-syndrome solution (`57`); across all five lifts $`Z \in \{16, 32, 64, 128, 256\}`$, the Tanner graph is 4-cycle-free and punctured RV0 achieves distance $`\ge 4`$ via distinct weight-3 `p[7]` columns (`58`); IR parity/systematic RV slices form nested contiguous partitions (`59`), incremental HARQ (`motherLen = 4k`, `varaValidK`, exact `varaRvExpectedCoords`) keeps Q8 accumulators within $`[-262136, 262136]`$ while preserving exact observation-fold mismatch likelihood (`60`), and validate-before-write enforces `errCalibration` look budgets and 16-bit `seenMask` duplicate-vs-out-of-order rejection with zero state mutation (`61`).

### 2.7 Turbo Product Codes (`eBCH` Chase–Pyndiah + Dual-Tail `VTC`) & QR Model 2 Multi-Block Commit (`TPC.lean`, `67..71`)

- **Algebraic $`t = 2`$ `eBCH` Locators & $`d_{\mathrm{prod}} = 36`$ Product Distance (`67, 68`):** Component polynomials `kEbch128T2Gen15` (`0x49E7` over $`\mathbb{F}_{2^7}`$, modulus `0x89`) and `kEbch256T2Gen17` (`0x1685B` over $`\mathbb{F}_{2^8}`$, modulus `0x11D`) vanish at $`\alpha, \alpha^3`$; explicit $`\mathbb{F}_2`$-linear Artin–Schreier basis tables solve $`z^2 + z = c`$ iff $`\mathrm{Tr}(c) = 0`$, establishing that $`x^2 + S_1 x + (S_1^2 + S_3 / S_1) = 0`$ admits two distinct roots iff $`S_1 \ne 0`$, $`S_1^3 \ne S_3`$, and $`\mathrm{Tr}(1 + S_3 / S_1^3) = 0`$ (`67`); and even-parity `eBCH(128, 113, 6)` and `eBCH(256, 239, 6)` rows/columns have minimum weight $`\ge 6`$, yielding 2D product minimum distance $`d_{\mathrm{prod}} \ge 6 \times 6 = 36`$ across distinct product codewords (`68`).
- **16-Step Reflected-Gray Chase Syndrome Walk, Two-Polarity Pyndiah Extrinsics & Dual-Tail `VTC` (`69, 70`):** The 4-bit reflected Gray sequence `tpcGray4` surjects onto all $`16`$ Chase test patterns via single-bit steps `tpcGrayStepBit`, so incremental `tpcGrayWalkSyndrome` matches full-word `ebchSyndrome` at all $`16`$ states while clamped two-polarity integer Pyndiah extrinsics (`Int.tdiv` exact when $`m_{\mathrm{win}} \le m_{\mathrm{comp}}`$ and $`\alpha_{\mathrm{Q3}} \ge 0`$) keep single-axis and dual-axis updates with $`e_{\max} \le 4096`$ and Q8 channel LLRs in $`[-2048, 2048]`$ inside $`[-10240, 10240] \subset [-32767, 32767]`$ (`69`); and $`d_{\mathrm{prod}} \ge 36`$ competing product codewords are enclosed by the $`d \ge 36`$ shell and `osdLogDpRunHiWith 36` `Q16RatScale` bound, pairing multi-look Neyman–Pearson false-alarm control ($`2^F P_0 \le 1`$) with `acceptOddsBits` posterior odds and mandatory single-use `VerifiedTicket` issuance (`70`).
- **ISO/IEC 18004 QR Model 2 De-Interleaving Bijection & Multi-Block Atomic Commit (`71`):** For any two-group QR Model 2 schedule ($`g_1 \ge 1`$, $`g_2 = 0`$ or $`k_2 = k_1 + 1`$), `qrModel2Interleave` and `qrModel2Deinterleave` form an exact two-sided bijection across column-major short data ($`0..k_1 - 1`$), Group-2 extra data column $`k_1`$, and column-major EC bytes ($`0..\mathrm{ec} - 1`$), and two-phase `qrModel2AtomicCommit` validates $`g_1 + g_2 \le \mathrm{looks}`$ and all $`g_1 + g_2`$ block `VerifiedTicketSlot` checks before committing the $`g_1 k_1 + g_2 k_2`$ payload bytes (`0` caller mutation and unconsumed slots on any failure).

## 3. Public Theorem Ledger (`71 / 71` Closed Theorems)

| ID | Qualified Theorem | Module | Milestone | Summary |
|---:|---|---|---|---|
| `01` | `BobcatBounds.gf8_moduli_irreducible` | `GF8.lean` | `M1` | Degree-8 irreducibility of `0x11B`, `0x11D`, `0x12D`, `0x187` over $`\mathbb{F}_2`$ |
| `02` | `BobcatBounds.gf8_mul_inverse` | `GF8.lean` | `M1` | Commutative ring axioms and $`x \cdot x^{254} = 1`$ for all $`x \ne 0`$ |
| `03` | `BobcatBounds.gfni_affine_rows` | `GF8.lean` | `M1` | `VGF2P8AFFINEQB` parity-row equivalence and XOR linearity |
| `04` | `BobcatBounds.gf8_forward_maps` | `GF8.lean` | `M1` | Forward `GFNI` field homomorphisms into AES `0x11B` |
| `05` | `BobcatBounds.gf8_inverse_maps` | `GF8.lean` | `M1` | Two-sided inverse `GFNI` pairs and `0x0102040810204080` identity |
| `06` | `BobcatBounds.ccsds_trace_dual` | `GF8.lean` | `M1` | CCSDS `0x187` Berlekamp trace-dual formula and Tal bijection |
| `07` | `BobcatBounds.ccsds_dual_gfni` | `GF8.lean` | `M1` | Direct single-instruction CCSDS dual $`\leftrightarrow`$ AES `0x11B` maps |
| `08` | `BobcatBounds.gf8_transport_groupoid` | `GF8.lean` | `M1` | 4-representation transport groupoid and `prim = 11 -> 146` root map |
| `09` | `BobcatBounds.rs_roots_distinct` | `CyclicRS.lean` | `M1` | Nonzero pairwise-distinct wire locators $`X_j`$ and generator roots $`\rho_i`$ |
| `10` | `BobcatBounds.rs_systematic_shortening` | `CyclicRS.lean` | `M1` | Systematic LFSR prefix, zero syndromes, and virtual zero-shortening |
| `11` | `BobcatBounds.rs_modified_syndromes` | `CyclicRS.lean` | `M1` | Erasure-modified syndrome convolution cancelling declared erasures |
| `12` | `BobcatBounds.bm_prefix_minimal` | `CyclicRS.lean` | `M2` | Normalized Berlekamp–Massey prefix LFSR generation and minimal span |
| `13` | `BobcatBounds.ribm_scaled_equivalence` | `CyclicRS.lean` | `M2` | Unconditional division-free RiBM nonzero scale and pre-$`\Gamma`$ 49-byte layout |
| `14` | `BobcatBounds.bm_locator_exact` | `CyclicRS.lean` | `M2` | Exact monic unknown-error locator synthesis for $`2t + e \le n - k`$ |
| `15` | `BobcatBounds.chien_simple_roots` | `CyclicRS.lean` | `M2` | Reciprocal Chien root exactness and nonzero formal derivative |
| `16` | `BobcatBounds.forney_magnitude_exact` | `CyclicRS.lean` | `M2` | Exact Forney error magnitudes across errors and clean erasures |
| `17` | `BobcatBounds.rs_decode_radius` | `CyclicRS.lean` | `M2` | Unique mixed error-erasure RS recovery within $`2t + e \le n - k`$ |
| `18` | `BobcatBounds.rs_decode_transport` | `CyclicRS.lean` | `M2` | Exact commutation of `rsEncode` and `rsDecodeHard` with `GFNI` transport |
| `19` | `BobcatBounds.golay_systematic_bijection` | `Golay.lean` | `M1` | M17 Extended Golay $`(24,12)`$ linearity, injection, and 12 pinned rows |
| `20` | `BobcatBounds.golay_spectrum_distance` | `Golay.lean` | `M1` | Exact weight counts `1, 759, 2576, 759, 1` and minimum distance `8` |
| `21` | `BobcatBounds.golay_doubly_even_self_dual` | `Golay.lean` | `M1` | Doubly-even weights ($`4 \mid \mathrm{wt}(c)`$) and self-duality ($`\mathcal{C}^\perp = \mathcal{C}`$) |
| `22` | `BobcatBounds.turyn_partition_bijective` | `Golay.lean` | `M1` | Turyn $`T \times H \times H`$ bijection and 3 independent complement bits |
| `23` | `BobcatBounds.turyn_ml_optimal` | `Golay.lean` | `M1` | `512`-triple absolute-correlation soft-ML optimality and tie preservation |
| `24` | `BobcatBounds.golay_bdd_exact` | `Golay.lean` | `M2` | Unique weight-$`\le 3`$ syndrome leaders and exact hard recovery |
| `25` | `BobcatBounds.mode_s_even_weight` | `ADSB.lean` | `M3` | Even Hamming weight invariant on all zero-syndrome Mode S words |
| `26` | `BobcatBounds.mode_s_pair_injective` | `ADSB.lean` | `M3` | Distinct nonzero syndromes across 112 singletons and 6216 pairs |
| `27` | `BobcatBounds.mode_s_no_weight_one_to_five` | `ADSB.lean` | `M3` | Nonzero Mode S CRC-24 syndrome for all words of weight `1..5` |
| `28` | `BobcatBounds.mode_s_weight_six` | `ADSB.lean` | `M3` | Explicit weight-6 zero-syndrome Mode S witness `[0, 1, 34, 57, 81, 107]` |
| `29` | `BobcatBounds.mode_s_dmin_six` | `ADSB.lean` | `M3` | Exact $`d_{\min} = 6`$, $`A_6 = 224`$, `2240` collisions, and `225685` triple residues |
| `30` | `BobcatBounds.mode_s_three_error_ambiguity` | `ADSB.lean` | `M3` | Equidistant weight-3 ambiguity and universal radius-3 unique-BDD impossibility |
| `31` | `BobcatBounds.llr_clamp_safe` | `Verify.lean` | `M0` | Q8 LLR promotion, 64-bit intermediate product bound, `rneShr16`, and `Int64` safety |
| `32` | `BobcatBounds.logadd_table_encloses` | `Verify.lean` | `M3` | Outward 1-ULP Q16 enclosure across all 8193 `logadd` table entries |
| `33` | `BobcatBounds.lse_fold_sound` | `Verify.lean` | `M3` | Constructive `Q16RatScale` witness and directed Q16 LSE left-fold mass enclosure |
| `34` | `BobcatBounds.posterior_odds_monotone` | `Verify.lean` | `M0` | Monotonicity of $`W / (W + D)`$ and $`(1 + 2^b) D \le W + D`$ error bound |
| `35` | `BobcatBounds.posterior_tail_conservative` | `Verify.lean` | `M3` | Non-vacuous positive-mass `Q16RatScale` witness and conservative Q16 tail fold |
| `36` | `BobcatBounds.forney_erasure_optimal` | `Verify.lean` | `M0` | Posterior Bayes risk optimality of MAP-or-erase threshold $`W \ge 2^b D`$ |
| `37` | `BobcatBounds.np_likelihood_optimal` | `Verify.lean` | `M3` | Finite Neyman–Pearson likelihood-ratio test power optimality |
| `38` | `BobcatBounds.sign_mixture_null_mean` | `Verify.lean` | `M3` | Fair-coin sign-mixture null mean likelihood ratio $`\le 1`$ |
| `39` | `BobcatBounds.np_pfa_bound_log2` | `Verify.lean` | `M0` | Dependency-free multi-look Neyman–Pearson bound $`P_0 \le 2^{-F}`$ |
| `40` | `BobcatBounds.joint_check_no_double_credit` | `Verify.lean` | `M3` | Deterministic CRC conditioning idempotence and folded-generator parity |
| `41` | `BobcatBounds.decision_cell_posterior` | `Verify.lean` | `M3` | Rational-prior & fractional Q48/Q16/Q60/Q96 `cellForneyPassQ96` `Q_cell` bounds |
| `42` | `BobcatBounds.verified_commit_required` | `Verify.lean` | `M3` | Single-use `VerifiedTicket` mandatory gate soundness on `OK` soft commit |
| `43` | `BobcatBounds.mrip_transform_invertible` | `OSD.lean` | `M2` | MRIP Gauss–Jordan invertibility, systematic pivots, and row-space equality |
| `44` | `BobcatBounds.mrip_weight_maximal` | `OSD.lean` | `M2` | Matroid greedy reliability-sum maximality of MRIP pivot selection |
| `45` | `BobcatBounds.osd_shell_complete` | `OSD.lean` | `M2` | Duplicate-free $`\binom{k}{q}`$ reflected-Gray OSD shells and row-flip linearity |
| `46` | `BobcatBounds.osd_ml_stop_sufficient` | `OSD.lean` | `M2` | Sorted-pivot OSD early-stop global ML optimality and uniqueness |
| `47` | `BobcatBounds.ebch128_distance_22` | `OSD.lean` | `M3` | CCSDS `eBCH(128, 64)` $`\mathbb{F}_{2^7}`$ cyclotomic roots and exact $`d_{\min} = 22`$ |
| `48` | `BobcatBounds.restricted_erasure_exact` | `OSD.lean` | `M3` | Restricted erasure uniqueness, residual rank, and 24-bit Mode S window |
| `49` | `BobcatBounds.syndrome_cut_ml` | `Trellis.lean` | `M4` | Syndrome-cut ML, rank-nullity executed branches `21756`/`316`, and cut sums `14972`/`220` |
| `50` | `BobcatBounds.viterbi_list_partition` | `Trellis.lean` | `M4` | Acyclic ACS optimality, last-deviation split, and sorted frontier step invariants |
| `51` | `BobcatBounds.wava_trace_closed` | `Trellis.lean` | `M4` | Tail-biting circular re-encoding, 4-pass ($`4T`$) + 2-pass shortcut WAVA equivalence & fixed point |
| `52` | `BobcatBounds.wava_fixed_point_sound` | `Trellis.lean` | `M4` | Native survivor traceback tie-bit correspondence, equal-distance witness, `BOBCAT_V_TIE` rejection & circular ML |
| `53` | `BobcatBounds.line_trellis_ml` | `Trellis.lean` | `M4` | FM0 (2-state) and Miller (4-state) half-symbol bijection and trellis ML |
| `54` | `BobcatBounds.ldpc_systematic_kernel` | `HF.lean` | `M4` | Permuted systematic $`\mathrm{Im}(G) = \ker(H)`$, `TC128`, and FreeDV shortening |
| `55` | `BobcatBounds.minsum_layer_bounded` | `HF.lean` | `M4` | Clamp-for-min-only min-sum, $`-16384`$-pinned `int16` bounds, and 2/3/list-row dual parity closure |
| `56` | `BobcatBounds.qrn_bounded_odd_monotone` | `HF.lean` | `M4` | QRN variance blanking, $`[-4096, 4096]`$ clamp, oddness, and monotonicity |
| `57` | `BobcatBounds.qc_systematic_unique` | `HF.lean` | `M4` | Lower-bidiagonal VARA QC-LDPC zero-syndrome parity uniqueness |
| `58` | `BobcatBounds.qc_lifts_no_four_cycles` | `HF.lean` | `M4` | 4-cycle freedom and punctured RV0 distance $`\ge 4`$ across all 5 lifts |
| `59` | `BobcatBounds.ir_prefix_nested` | `HF.lean` | `M4` | Row-order involution and nested contiguous IR-HARQ parity/sys intervals |
| `60` | `BobcatBounds.harq_merge_likelihood` | `HF.lean` | `M4` | VARA `motherLen = 4k` HARQ `8`/`4` visit caps, `±262136` Q8 bounds & observation-fold identity |
| `61` | `BobcatBounds.harq_replay_no_change` | `HF.lean` | `M4` | Validate-before-write non-mutation, `errCalibration`, exact RV coords & 16-bit `seenMask` replay guard |
| `62` | `BobcatBounds.failure_no_store` | `Commit.lean` | `M4` | Zero protected caller stores and unconsumed tokens on any non-`OK` public, `commitSoft`, or RS1B batch status |
| `63` | `BobcatBounds.batch_commit_atomic` | `Commit.lean` | `M4` | Issuance vs pointer/cookie/epoch validation split and atomic $`B`$-lane RS1B sequential commit-loop refinement |
| `64` | `BobcatBounds.ack_reference_sound` | `Commit.lean` | `M4` | Trusted-reference `bobcat_vara_hf_ack` (`ack_entry`) VTC gate and zero false-ACK writes |
| `65` | `BobcatBounds.osd_byte_dp_tail_conservative` | `OSD.lean` | `M4` | RS wire-byte grouping (`col >> 3`, pure-pivot $`+\infty`$), $`(\max(d_{\mathrm{rem}}, q+1)+1)`$-state `Q16RatScale` DP & tail clamp |
| `66` | `BobcatBounds.wava_second_path_gap_ml` | `Trellis.lean` | `M4` | Path-distinct $`1T`$-pass WAVA second-path gap invariant ($`\mathrm{cost}(p) \ge \mathrm{best}[u] + \mathrm{gap}[u]`$) & global circular-ML optimality certificate |
| `67` | `BobcatBounds.ebch_t2_quadratic_locator_iff` | `TPC.lean` | `V2` | Algebraic $`t = 2`$ `eBCH` ($`\mathbb{F}_{2^7}`$ `0x89`, $`\mathbb{F}_{2^8}`$ `0x11D`) Artin–Schreier trace-zero quadratic locator iff |
| `68` | `BobcatBounds.tpc_product_distance_36` | `TPC.lean` | `V2` | 2D product minimum distance $`d_{\mathrm{prod}} \ge d_r d_c`$ and $`d_{\mathrm{prod}} = 36`$ for `eBCH(128,113,6)^2` & `eBCH(256,239,6)^2` |
| `69` | `BobcatBounds.tpc_gray_syndrome_extrinsic_sound` | `TPC.lean` | `V2` | 16-step 4-bit reflected-Gray Chase syndrome walk & clamped two-polarity Pyndiah `int16` extrinsics |
| `70` | `BobcatBounds.tpc_dual_tail_vtc_sound` | `TPC.lean` | `V2` | Dual-gate $`d \ge 36`$ TPC omitted-shell `Q16RatScale` enclosure, multi-look NP $`2^{-F}`$ & `VerifiedTicket` soundness |
| `71` | `BobcatBounds.qr_model2_deinterleave_bijection_atomic` | `TPC.lean` | `V2` | ISO/IEC 18004 QR Model 2 two-group interleave/de-interleave bijection & all-or-nothing multi-block `VTC` commit |

## 4. Module Layout

- `BobcatBounds/Defs.lean` & `BobcatBounds/Fixtures.lean` — Core definitions and pinned `BOBCAT_2.0` constants (sole imports of `Challenge.lean`).
- `BobcatBounds/{GF8,CyclicRS,Golay,ADSB,Verify,OSD,Trellis,HF,Commit,TPC}.lean` — All 10 closed zero-Mathlib proof modules (`71 / 71` public theorems).
- `Challenge.lean`, `Solution.lean`, `AxiomAudit.lean`, `comparator.json`, `formalization.yaml` — Specification ledger, wrapper-free direct proof bindings, compile-time AST/foundation/witness audit (`37` mandatory ground witnesses), and multi-kernel verification metadata.
