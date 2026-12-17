# `bobcat_bounds` — Zero-Mathlib Lean 4 Proof Suite (`BOBCAT_1.0`, Milestone M1)

This directory contains the self-contained, zero-dependency **Lean 4 (`leanprover/lean4:v4.35.0-rc2`)** formalization of the `BOBCAT_1.0` algebraic, statistical, and memory-safety invariants through **Milestone M1**.

All **27 closed public theorems** — **100% (`20 / 20`) of the mandatory M0 + M1 proof ledger** plus **7 early-closed M2–M4 theorems** covering Chien/Forney exactness, Extended Golay bounded-distance decoding, calibrated cell posterior bounds (`Q_cell`), and the Verify-Then-Commit (`VTC`) non-mutation contract — compile strictly inside Lean's trusted kernel (`0` external packages, `0` custom postulates, `0` unfinished proofs, and `0` compiler-trust tactics).

## 1. Build & Independent Audit Commands

Run from `proofs/bobcat_bounds/`:

```bash
lake build
lake env lean AxiomAudit.lean
lake env lean Solution.lean
```

`AxiomAudit.lean` executes automatically during `lake build` and fails closed unless all five invariants hold:

1. **Definition-Only `Challenge` Isolation:** `Challenge.lean` imports `Init`, `BobcatBounds.Defs`, and `BobcatBounds.Fixtures` **only** (`0` implementation module imports).
2. **Complete M0 + M1 + Early-Bonus Ledger (`27` Public Theorems):** Every advertised `BobcatBounds.*` constant exists, is unique, is a genuine `ConstantInfo.thmInfo`, and has a non-vacuous conclusion ($`\text{type} \ne \mathrm{True}`$).
3. **Kernel Definitional Equality (`isDefEq`):** Every `BobcatBounds.<thm>` type is definitionally equal to its specification `Challenge.stmt_<id>_<thm>`, and `Solution.sol_<id>_<thm>` binds the exact proof term without intermediate wrappers.
4. **Minimal Standard Foundations:** Transitive `Lean.collectAxioms` across all 27 theorems uses at most `{propext, Quot.sound, Classical.choice}`.
5. **Full-Project AST Scan (`14` Modules):** Scans every constant across `BobcatBounds`, `BobcatBounds.*`, `Challenge`, and `Solution` to reject any `axiomInfo`, `opaqueInfo`, `unsafe` declaration, vacuous `True` theorem, or compiler-trust reduction (`Lean.ofReduceBool`, `Lean.trustCompiler`).

## 2. Formalized Mathematical Models

### 2.1 $`\mathbb{F}_{2^8}`$ Field Arithmetic & Intel `GFNI` Four-Representation Groupoid (`BobcatBounds/GF8.lean`)

Over $`\mathbb{F}_2[x]`$, byte multiplication modulo each monic degree-8 polynomial $`m(x) \in \{\texttt{0x11B}, \texttt{0x11D}, \texttt{0x12D}, \texttt{0x187}\}`$ satisfies $`x \cdot x^{254} = 1`$ for all $`x \ne 0`$, and the Intel `VGF2P8AFFINEQB` qword-lane affine operator with immediate zero computes the eight inner-product parity rows:

```math
F_M(x)_i = \bigoplus_{k=0}^{7} x_k \cdot M_{8(7 - i) + k}, \qquad 0 \le i \lt 8.
```

Across the four `rs1b` wire representations $`\mathcal{R} = \{\texttt{poly11D}, \texttt{poly12D}, \texttt{poly187}, \texttt{dual187}\}`$ (including the CCSDS Berlekamp trace-dual basis $`u_j = \mathrm{Tr}_{\mathbb{F}_{2^8}/\mathbb{F}_2}(x\,\alpha^{117(7-j)})`$), the single-instruction maps $`F_s : s \to \texttt{0x11B}`$ and $`F_s^{-1} : \texttt{0x11B} \to s`$ generate a coherent ring-isomorphism groupoid:

```math
\phi_{s,t} = F_t^{-1} \circ F_s, \qquad \phi_{t,u} \circ \phi_{s,t} = \phi_{s,u}, \qquad \phi_{s,t}(x \otimes_s y) = \phi_{s,t}(x) \otimes_t \phi_{s,t}(y),
```

with direct CCSDS-to-`0x11D` matrix $`\phi_{\texttt{187},\texttt{11D}} = F_{\texttt{0x9dc0f204a6fed4b8}}`$ sending $`\texttt{0x02} \mapsto \texttt{0x34} = \texttt{0x02}^{106}`$ and $`\beta_{\texttt{187}}(11) \mapsto \beta_{\texttt{11D}}(146)`$.

### 2.2 Cyclic Reed–Solomon Encoding, Modified Syndromes, Chien & Forney (`BobcatBounds/CyclicRS.lean`)

For valid RS parameters $`(n, k, \mathrm{fcr}, \mathrm{prim})`$ with $`1 \le k \lt n \le 255`$, $`r = n - k`$, $`\gcd(\mathrm{prim}, 255) = 1`$, step $`\beta = \texttt{0x02}^{\mathrm{prim}}`$, wire locators $`X_j = \beta^{n - 1 - j}`$ ($`0 \le j \lt n`$), and generator roots $`\rho_i = \beta^{\mathrm{fcr} + i}`$ ($`0 \le i \lt r`$):

- All $`n`$ wire locators $`X_j`$ and all $`r`$ generator roots $`\rho_i`$ are nonzero and pairwise distinct.
- Systematic LFSR division encoding commutes with leading virtual zero-padding of arbitrary length $`p \ge 0`$ and produces zero syndromes $`S_i(c) = \bigoplus_{j=0}^{n-1} c_j X_j^{\mathrm{fcr}+i} = 0`$ for all $`0 \le i \lt r`$.
- Multiplying $`S(z)`$ by the erasure locator $`\Gamma(z) = \prod_{u \in E} (1 \oplus X_u z)`$ ($`e = \lvert E \rvert \le r`$) annihilates every declared erasure position:

```math
\widetilde{S}_i = [z^{e+i}]\bigl(S(z)\,\Gamma(z)\bigr) = \bigoplus_{\substack{0 \le j \lt n \\ j \notin E}} \Delta_j\,X_j^{\mathrm{fcr} + e + i}\,\Gamma(X_j^{-1}), \qquad 0 \le i \lt r - e.
```

- For any duplicate-free active support $`L \subseteq \{0, \dots, n-1\}`$ ($`\lvert L \rvert \le r`$) containing $`\mathrm{supp}(\Delta)`$ and any nonzero scale $`\kappa \ne 0`$, the scaled locator $`\Lambda(z) = \kappa \prod_{u \in L} (1 \oplus X_u z)`$ and evaluator $`\Omega(z) = S(z)\Lambda(z) \bmod z^r`$ satisfy $`\Lambda(X_j^{-1}) = 0 \iff j \in L`$, $`\Lambda'(X_j^{-1}) \ne 0`$, and exact Forney recovery (including $`\Delta_j = 0`$ on clean erasures):

```math
X_j \cdot (X_j^{\mathrm{fcr}})^{-1} \cdot \Omega(X_j^{-1}) \cdot \bigl(\Lambda'(X_j^{-1})\bigr)^{-1} = \Delta_j, \qquad \forall j \in L.
```

### 2.3 M17 Extended Golay $`(24, 12, 8)`$ & Turyn $`512`$-Triple Soft-ML (`BobcatBounds/Golay.lean`)

For the frozen M17 Extended Golay encoder $`G_{\mathrm{M17}} : \mathbb{F}_2^{12} \to \mathbb{F}_2^{24}`$ defined by cyclic division modulo $`\texttt{0xc75}`$ plus overall parity:

- $`G_{\mathrm{M17}}`$ is an injective $`\mathbb{F}_2`$-linear systematic code matching all 12 pinned `libm17` unit parity rows, with exact weight enumerator $`A_0 = 1`$, $`A_8 = 759`$, $`A_{12} = 2576`$, $`A_{16} = 759`$, $`A_{24} = 1`$ (all other $`A_w = 0`$), minimum distance $`d_{\min} = 8`$, doubly-even weights ($`4 \mid \mathrm{wt}(c)`$), self-duality ($`\mathcal{C}^\perp = \mathcal{C}`$), and unique weight-$`\le 3`$ syndrome leaders.
- Depositing $`(t \oplus a,\, t \oplus b,\, t \oplus a \oplus b)`$ for $`(t, a, b) \in T \times H \times H`$ onto the three disjoint octet coordinate sets $`(A_0, A_1, A_2)`$ bijects onto $`\mathrm{Im}(G_{\mathrm{M17}})`$. Factoring out $`\{\texttt{0x00}, \texttt{0xff}\}`$ yields $`8^3 = 512`$ quotient triples $`(\bar{t}, \bar{a}, \bar{b})`$ with three independent output-octet complement bits $`(u_0, u_1, u_2) \in \{0, 1\}^3`$, attaining exact global soft-ML optimality over all $`4096`$ codewords:

```math
2 \min_{c \in \mathcal{C}} D(\ell, c) = \sum_{i=0}^{23} \lvert \ell_i \rvert - \max_{(\bar{t}, \bar{a}, \bar{b}) \in (T/\mathbf{1}) \times (H/\mathbf{1})^2} \Bigl(\lvert S_{A_0}(\bar{t} \oplus \bar{a}) \rvert + \lvert S_{A_1}(\bar{t} \oplus \bar{b}) \rvert + \lvert S_{A_2}(\bar{t} \oplus \bar{a} \oplus \bar{b}) \rvert\Bigr).
```

### 2.4 `bobcat_verify` Statistical Calibration & `VTC` Non-Mutation (`BobcatBounds/Verify.lean`, `BobcatBounds/Commit.lean`)

- **Integer Q8 Ingest (`31`):** Widened signed promotion (`-128 -> -127`, `-32768 -> -32767`), ties-to-even `rneShr16`, and saturation keep every normalized LLR inside $`[-32767, 32767]`$, preserve zero and sign monotonicity, and keep $`256 \cdot D_{\mathrm{Q8}}`$ strictly within signed 64-bit bounds across up to $`32768`$ observations and $`8`$ HARQ visits.
- **Bayesian Odds, Forney Erasure & Multi-Look NP (`34, 36, 39`):** Denominator-cleared acceptance $`W \ge 2^b D`$ is monotone in $`(W, -D)`$, minimizes posterior Bayes risk under wrong-delivery cost $`1`$ and erasure cost $`(1 + 2^b)^{-1}`$, and satisfies the dependency-free $`L \le 2^J`$ multi-look union bound $`2^F P_0(\text{any accept}) \le 1`$ ($`\texttt{pfa\_bound\_log2} = -F`$).
- **Cell Posterior `Q_cell` (`41`):** Under signal-event lower bound $`P(T \mid H_1) \ge l/Q`$, conditional list-omission and list-loss upper bounds $`u_m/Q`$ and $`u_w/Q`$ ($`u = u_m + u_w \lt Q`$), null bound $`P_0(T) \le 2^{-F}`$, and prior ratio $`\pi_0 / \pi_1 \le 2^h`$, cleared joint posterior masses satisfy:

```math
M_{\mathrm{wrong}}(T) \cdot 2^F (Q - u)\,l \le M_{\mathrm{correct}}(T) \cdot \bigl(2^F u\,l + 2^h Q^2\bigr).
```

- **Verify-Then-Commit (`42, 62, 63`):** Soft-decoded outputs require a private single-use `VerifiedTicket` witnessing `accepted`, in-range winner, finite posterior ratio, `H0`, `NP`, `Forney`, `Checks`, `TailBound`, and `!hasTie`; any non-`OK` operation or any failing lane in a $`B`$-word batch performs **zero** stores to protected caller output buffers or reports.

## 3. Public Theorem Ledger (`27` Closed Theorems)

| ID | Qualified Theorem | Module | Milestone | Summary |
|---:|---|---|---|---|
| `01` | `BobcatBounds.gf8_moduli_irreducible` | `BobcatBounds/GF8.lean` | `M1` | Degree-8 irreducibility of `0x11B`, `0x11D`, `0x12D`, `0x187` over $`\mathbb{F}_2`$ |
| `02` | `BobcatBounds.gf8_mul_inverse` | `BobcatBounds/GF8.lean` | `M1` | Commutative ring axioms and $`x \cdot x^{254} = 1`$ for all $`x \ne 0`$ |
| `03` | `BobcatBounds.gfni_affine_rows` | `BobcatBounds/GF8.lean` | `M1` | `VGF2P8AFFINEQB` parity-row equivalence and XOR linearity |
| `04` | `BobcatBounds.gf8_forward_maps` | `BobcatBounds/GF8.lean` | `M1` | Forward `GFNI` field homomorphisms into AES `0x11B` (`03`, `09`, `27`) |
| `05` | `BobcatBounds.gf8_inverse_maps` | `BobcatBounds/GF8.lean` | `M1` | Two-sided inverse `GFNI` pairs and `0x0102040810204080` identity |
| `06` | `BobcatBounds.ccsds_trace_dual` | `BobcatBounds/GF8.lean` | `M1` | CCSDS `0x187` Berlekamp trace-dual formula and Tal bijection |
| `07` | `BobcatBounds.ccsds_dual_gfni` | `BobcatBounds/GF8.lean` | `M1` | Direct single-instruction CCSDS dual $`\leftrightarrow`$ AES `0x11B` maps |
| `08` | `BobcatBounds.gf8_transport_groupoid` | `BobcatBounds/GF8.lean` | `M1` | 4-representation transport groupoid and `prim = 11 -> 146` root map |
| `09` | `BobcatBounds.rs_roots_distinct` | `BobcatBounds/CyclicRS.lean` | `M1` | Nonzero pairwise-distinct wire locators $`X_j`$ and generator roots $`\rho_i`$ |
| `10` | `BobcatBounds.rs_systematic_shortening` | `BobcatBounds/CyclicRS.lean` | `M1` | Systematic LFSR prefix, zero syndromes, and virtual zero-shortening |
| `11` | `BobcatBounds.rs_modified_syndromes` | `BobcatBounds/CyclicRS.lean` | `M1` | Erasure-modified syndrome convolution cancelling declared erasures |
| `15` | `BobcatBounds.chien_simple_roots` | `BobcatBounds/CyclicRS.lean` | Early `M2` | Reciprocal Chien root exactness and nonzero formal derivative |
| `16` | `BobcatBounds.forney_magnitude_exact` | `BobcatBounds/CyclicRS.lean` | Early `M2` | Exact Forney error magnitudes across errors and clean erasures |
| `19` | `BobcatBounds.golay_systematic_bijection` | `BobcatBounds/Golay.lean` | `M1` | M17 Extended Golay $`(24,12)`$ linearity, injection, and 12 pinned rows |
| `20` | `BobcatBounds.golay_spectrum_distance` | `BobcatBounds/Golay.lean` | `M1` | Exact weight counts `1, 759, 2576, 759, 1` and minimum distance `8` |
| `21` | `BobcatBounds.golay_doubly_even_self_dual` | `BobcatBounds/Golay.lean` | `M1` | Doubly-even weights ($`4 \mid \mathrm{wt}(c)`$) and self-duality ($`\mathcal{C}^\perp = \mathcal{C}`$) |
| `22` | `BobcatBounds.turyn_partition_bijective` | `BobcatBounds/Golay.lean` | `M1` | Turyn $`T \times H \times H`$ bijection and 3 independent complement bits |
| `23` | `BobcatBounds.turyn_ml_optimal` | `BobcatBounds/Golay.lean` | `M1` | `512`-triple absolute-correlation soft-ML optimality & tie preservation |
| `24` | `BobcatBounds.golay_bdd_exact` | `BobcatBounds/Golay.lean` | Early `M2` | Unique weight-$`\le 3`$ syndrome leaders and exact hard recovery |
| `31` | `BobcatBounds.llr_clamp_safe` | `BobcatBounds/Verify.lean` | `M0` | Q8 LLR promotion, ties-to-even `rneShr16`, `±32767` clamp & `Int64` bounds |
| `34` | `BobcatBounds.posterior_odds_monotone` | `BobcatBounds/Verify.lean` | `M0` | Monotonicity of $`W / (W + D)`$ and $`(1 + 2^b) D \le W + D`$ error bound |
| `36` | `BobcatBounds.forney_erasure_optimal` | `BobcatBounds/Verify.lean` | `M0` | Posterior Bayes risk optimality of MAP-or-erase threshold $`W \ge 2^b D`$ |
| `39` | `BobcatBounds.np_pfa_bound_log2` | `BobcatBounds/Verify.lean` | `M0` | Dependency-free multi-look Neyman–Pearson bound $`P_0 \le 2^{-F}`$ |
| `41` | `BobcatBounds.decision_cell_posterior` | `BobcatBounds/Verify.lean` | Early `M3` | Calibrated observation-cell posterior odds lower bound (`Q_cell`) |
| `42` | `BobcatBounds.verified_commit_required` | `BobcatBounds/Verify.lean` | Early `M3` | Single-use `VerifiedTicket` mandatory gate soundness on `OK` soft commit |
| `62` | `BobcatBounds.failure_no_store` | `BobcatBounds/Commit.lean` | Early `M4` | Zero protected caller stores and byte preservation on any non-`OK` status |
| `63` | `BobcatBounds.batch_commit_atomic` | `BobcatBounds/Commit.lean` | Early `M4` | All-or-nothing $`B`$-lane atomic batch commit and declared-prefix bounds |

## 4. Module Layout

- `BobcatBounds/Defs.lean` & `BobcatBounds/Fixtures.lean` — Core definitions and pinned `BOBCAT_1.0` constants (sole imports of `Challenge.lean`).
- `BobcatBounds/GF8.lean`, `BobcatBounds/CyclicRS.lean`, `BobcatBounds/Golay.lean`, `BobcatBounds/Verify.lean`, `BobcatBounds/Commit.lean` — Closed proof modules (`27` public theorems).
- `BobcatBounds/ADSB.lean`, `BobcatBounds/OSD.lean`, `BobcatBounds/Trellis.lean`, `BobcatBounds/HF.lean` — Clean zero-hole module scaffolds for upcoming `M2..M4` tracks.
- `Challenge.lean`, `Solution.lean`, `AxiomAudit.lean`, `comparator.json`, `formalization.yaml` — Specification ledger, definitional proof bindings, compile-time AST/foundation audit, and multi-kernel verification metadata.
