# Chapter 1: Integer Verification, Posterior Bounds & Verify-Then-Commit

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Every Bobcat soft decoder (`rs1b`, `golay_short` including `QR_FORMAT`/`QR_VERSION`, `viterbi_wava` including `CCSDS_RS`, `mlse`, `osd`, `ldpc_hf`, `vara_hf`, and wireless adapters, direct or via `bobcat_plan_t`) gates output behind **`bobcat_verify`**. No syndrome zero, CRC match, or iterative fixed point authorizes output alone: every soft path re-encodes candidate wire coordinates, bounds null ($`H_0`$) and unsearched rival mass, passes Neyman–Pearson and Forney gates, and commits staged bytes via a single-use **Verify-Then-Commit (`VTC`)** ticket.

This chapter derives the fixed-point LLR arithmetic, null-hypothesis tail bounds, analytic and calibrated-cell posterior gates, directed `Q16` log-sum-exp enclosure, look-budget accounting, and transactional commit guarantees formalized by Lean 4 theorems **`31–42`** and **`62–64`**.

---

## 1. Sign Convention, Quantization & Overflow-Safe `Q8` Ingest

### 1.1 Canonical LLR Units and Symmetric Clamping

Bobcat enforces one wire-bit sign convention across all **60** C99 exports (`7` concrete backends — `Scalar` plus `6` SIMD tiers — and `Auto` dispatch):

- **Positive** LLR (`+LLR`) favors wire bit $`0`$; **negative** LLR (`-LLR`) favors wire bit $`1`$; exact $`0`$ is an erasure (sliced deterministically to $`0`$ for tie ordering).
- Public `bobcat_llr_t` views (`bobcat_llr_i8`, arbitrary-byte-alignment-safe `bobcat_llr_i16`) carry `width = 8` (`int8_t` in `Q3`, $`1/8`$ bit of $`\log_2(P(0)/P(1))`$) or `width = 16` (`int16_t` in `Q8`, $`1/256`$ bit), up to `BOBCAT_MAX_OBSERVATIONS = 32768` samples per observation/reference span (and per chunk strip on `bobcat_short_decode_batch`, whose aggregate batch span may be larger).

Before negation, scaling, or magnitude extraction, two's-complement minima are clamped symmetrically so $`\lvert x \rvert`$ never overflows:

```math
\tilde{x}_8 = \max(-127,\, x_8), \qquad
\tilde{x}_{16} = \max(-32767,\, x_{16}).
```

Every sample converts to canonical signed `Q8` (`int16_t` in $`[-32767, +32767]`$) via 64-bit integer multiplication, round-to-nearest ties-to-even (`RNE`), and explicit sign restoration (zero FP ops, zero implementation-defined signed shifts):

```math
\ell_i = \mathrm{sat}_{32767}\!\left(\mathrm{RNE}\!\left(\frac{s_{\mathrm{q16}} \cdot u_i}{2^{16}}\right)\right), \qquad
u_i = \begin{cases} 32\,\tilde{x}_{8,i}, & \text{width} = 8, \\ \tilde{x}_{16,i}, & \text{width} = 16, \end{cases}
```

where `llr_scale_q16` $`= s_{\mathrm{q16}} \in [1, 262144]`$ (default $`65536 = 1.0`$). Any modification from the minimum clamp or post-scale saturation sets `BOBCAT_V_CLAMPED`. Scaling applies **once on ingest**; final scoring runs on canonical `Q8`. For multi-frame optical stacking (`1 <= len <= 32768`), `bobcat_llr_accumulate` adds glare-unmasked weighted frames ($`\mathrm{sat}_{[-32767,32767]}(a_i + w \cdot \max(-127,f_i))`$) and `bobcat_llr_finalize_i8` rescales $`\tilde{a}_i = \max(-32767,a_i)`$ when $`M = \max_i \lvert \tilde{a}_i \rvert \gt 127`$ via sign-preserving `Q15` round-half-up ($`\mu = \lfloor(127 \cdot 2^{15} + \lfloor M/2 \rfloor)/M\rfloor`$, $`(\lvert \tilde{a}_i \rvert \mu + 2^{14}) \gg 15`$).

### 1.2 Coherent BPSK Quantizer (`bobcat_quantize`, `bobcat_channel_model_t`)

Bobcat separates matched-filter quantization (`bobcat_channel_model_t`, `4 B` carrying only `sigma2_q20`) from verification (`bobcat_verify_policy_t`, `40 B`, where `bobcat_verify_policy_init` defaults `es_n0_q20 = 0` unless an SNR floor is needed for `BOBCAT_TAIL_CELL`). For unit-amplitude coherent BPSK with real samples $`y_{\mathrm{real}} = y / 4096`$ (`int16_t` Q12) and noise variance $`\sigma^2 = s / 2^{20}`$ (`sigma2_q20 > 0`), $`L = 2 y_{\mathrm{real}} / (\sigma^2 \ln 2)`$. Using $`C_{\ln 2} = 1549082005 = \mathrm{round}(2^{30}/\ln 2)`$ and scale $`q \in \{8, 256\}`$ (`width` $`8`$ or $`16`$), `bobcat_quantize` computes:

```math
\ell_q = \mathrm{sat}_{q}\!\left(\mathrm{RNE}\!\left(\frac{512\, y\, q \cdot 1549082005}{s \cdot 2^{30}}\right)\right),
```

clamping to $`[-127, 127]`$ (`width = 8`) or $`[-32767, 32767]`$ (`width = 16`). At `sigma2_q20 = 524288` ($`\sigma^2 = 0.5`$), Q12 inputs $`\{0, 256, 4096, -4096, 32767, -32768\}`$ map bit-exactly to `Q3` $`\{0, 3, 46, -46, 127, -127\}`$ and `Q8` $`\{0, 92, 1477, -1477, 11818, -11819\}`$ (Q12 `-32768` is a valid amplitude yielding `-11819`, whereas raw LLR `INT16_MIN` clamps symmetrically on ingest).

### 1.3 `Int64` Accumulation Headroom (Theorem `31`)

Up to `BOBCAT_MAX_OBSERVATIONS = 32768` samples enter one codeword or reference span (`bobcat_short_decode_batch` strip-ingests `looks * obs_bits` in bounded chunks), and in IR-HARQ a mother coordinate receives up to $`8`$ visits. Since $`8 \times 32767 = 262136`$ and $`32768 \times 32767 = 1{,}073{,}709{,}056 \lt 2^{30}`$, all summed magnitudes and `Q16` intermediates stay strictly inside signed 64-bit bounds (`BobcatBounds.llr_clamp_safe`).

---

## 2. Null-Hypothesis Model & Neyman–Pearson False-Acceptance Gate

### 2.1 Conditional Joint Sign Model (`BOBCAT_MODEL_SIGN`) & Bit vs `Q16` Units

Condition on the full vector of canonical LLR magnitudes $`\mathbf{m} = (m_1, \dots, m_N)`$ with $`m_i = \lvert \ell_i \rvert / 256 \ge 0`$ (in **bits**), and let $`S = \{i : m_i \gt 0\}`$:

- **Null hypothesis ($`H_0`$):** Conditioned on $`\mathbf{m}`$, signs across all $`i \in S`$ are **conditionally jointly independent fair coins** ($`P_0(\mathbf{s}_S \mid \mathbf{m}) = 2^{-\lvert S \rvert}`$).
- **Signal hypothesis ($`H_1`$ for wire template $`c \in \{0, 1\}^N`$):** Conditioned on $`(c, \mathbf{m})`$ for $`c`$ drawn from a predeclared codebook $`\mathcal{C}`$ of $`M`$ equiprobable messages, agreement indicators across $`i \in S`$ are **also conditionally jointly independent**, with per-coordinate probabilities:

```math
P_1(\text{agree}_i \mid c_i, \mathbf{m}) = \frac{1}{1 + 2^{-m_i}}, \qquad
P_1(\text{disagree}_i \mid c_i, \mathbf{m}) = \frac{2^{-m_i}}{1 + 2^{-m_i}}.
```

Because both $`H_0`$ and $`H_1`$ factorize over $`i \in S`$ given $`\mathbf{m}`$, dividing by $`P_0(\text{sign}_i \mid \mathbf{m}) = 1/2`$ yields the exact per-coordinate base-2 log-likelihood ratio (in **bits**):

```math
\log_2 \frac{P_1(\ell_i \mid c_i, \mathbf{m})}{P_0(\ell_i \mid \mathbf{m})}
= 1 - \log_2\!\bigl(1 + 2^{-m_i}\bigr) - m_i \cdot \mathbf{1}\bigl[\mathrm{hard}(\ell_i) \ne c_i\bigr].
```

Zero observations ($`m_i = 0`$) and punctured positions contribute $`0`$. Defining disagreement cost $`D(c) = \sum_{i : \mathrm{hard}(\ell_i) \ne c_i} m_i`$ (in bits; $`D_{\mathrm{q8}}(c) = 256\,D(c)`$ in `Q8`) against the **re-encoded transmitted** template, the bit-valued prior-weighted candidate evidence $`A(c)`$ and held-out reference evidence $`R`$ ($`M = 1`$, $`0`$–$`32{,}768`$ disjoint sign-aligned known symbols streamed across all soft decoders) are:

```math
A(c) = \sum_{i} \Bigl(1 - \log_2\bigl(1 + 2^{-m_i}\bigr)\Bigr) - D(c) - \log_2 M, \qquad
R = A(\text{reference})\big|_{M = 1}.
```

**Unit Convention (`bits` vs `Q16`, `65,536 = 1` bit):** In all C99 structs (`bobcat_candidate_t`, `bobcat_evidence_t`, `bobcat_verify_result_t`), base-2 log-masses and log-odds are signed 64-bit **`Q16` integers** (`65,536 = 2^{16} = 1` bit). Outward table rounding produces `Q16` brackets $`A_{\mathrm{lo,q16}}(c) \le 65536\,A(c) \le A_{\mathrm{hi,q16}}(c)`$ and $`R_{\mathrm{lo,q16}} \le 65536\,R`$ (converting any $`X_{\mathrm{q16}}`$ to bits divides by $`65536`$). Profiles with `BOBCAT_CHECK_SYNC` require $`\ge 1`$ nonzero post-scaled `Q8` reference sample with $`R_{\mathrm{lo,q16}} \ge 0`$; `POCSAG31/32` requires $`\ge 32`$ reference samples with $`\ge 1`$ nonzero post-scaled sample within the first `32` sync positions (`<= 2` negative sync samples); and **`BOBCAT_OSD_FLAG_DMIN_TAIL` requires `>= 32` nonzero post-scaled reference samples** with $`R_{\mathrm{lo,q16}} \ge 0`$.

**Repeated Copies vs Pre-Stacked Frames:** When `copies = 2` on `BOBCAT_SHORT_QR_FORMAT` (`30` bits) or `BOBCAT_SHORT_QR_VERSION` (`36` bits), Bobcat sums the two placements in `int32` for candidate ranking while counting **all $`2n`$ observations separately** in the `MODEL_SIGN` normalizer and $`D(c)`$. Pre-summing frames via `bobcat_llr_accumulate` + `bobcat_llr_finalize_i8` with `copies = 1` instead scores one $`n`$-sample vector under an $`n`$-observation normalizer. In `BOBCAT_MODEL_REFERENCE`, where data signs may correlate, the null test uses only $`R_{\mathrm{lo,q16}}`$ from independent pilots and pairs with `BOBCAT_TAIL_CELL`.

**Within-Hypothesis Coordinate Independence & Zero-Seeded CRC Guard:** Marginal zero-mean sign symmetry alone does *not* imply coordinate independence (e.g., multiplying a fixed template by one shared random sign $`S \in \{\pm 1\}`$ is marginally symmetric yet fully correlated across coordinates). The factorization requires coordinate signs to be mutually independent *within* $`H_0`$ given $`\mathbf{m}`$, and coordinate agreement indicators to be mutually independent *within* $`H_1`$ conditioned on the fixed template $`c`$ and $`\mathbf{m}`$—including per-sample/per-tone impulsive HF noise (`QRN`) after pilot-median normalization. Correlated demappers, residual DC bias, or tone jammers violate coordinate independence on data bits (DC centering removes mean offset but alone cannot establish joint independence), so correlated channels must gate via `BOBCAT_MODEL_REFERENCE` on independent pilots. For zero-seeded outer CRCs (`FT8`, `MSK90`, `FST101`, `FST74`), Bobcat also rejects the all-zero payload vector.

### 2.2 Fair-Coin Mixture Mean & Multi-Look Union Bound (Theorems `37–39`)

Let $`F = \texttt{fa\_bits} \in [20, 60]`$ (bits) and $`J = \lceil \log_2(\texttt{looks}) \rceil \in \{0, \dots, 20\}`$ be the **whole-bit** Bonferroni penalty for `looks` $`\in [1, 1048576]`$. In **`Q16` units**, the Neyman–Pearson gate requires winner $`w`$ to satisfy:

```math
E_{\mathrm{q16}} = \begin{cases} R_{\mathrm{lo,q16}} + A_{\mathrm{lo,q16}}(w), & \texttt{BOBCAT\_MODEL\_SIGN}, \\ R_{\mathrm{lo,q16}}, & \texttt{BOBCAT\_MODEL\_REFERENCE}, \end{cases}
\qquad
E_{\mathrm{q16}} \ge (F + J) \cdot 65536.
```

**Theorem (Dependency-Free Multi-Look False-Acceptance Bound).** Under conditional coordinate independence within $`H_0`$ given $`\mathbf{m}`$ and within $`H_1`$ given $`(c, \mathbf{m})`$, for any fixed codebook $`\mathcal{C}`$ of size $`M`$ and independent reference sequence, since $`R_{\mathrm{lo,q16}} + A_{\mathrm{lo,q16}}(w) \le 65536\,(R + A(w))`$:

```math
2^{(R_{\mathrm{lo,q16}} + A_{\mathrm{lo,q16}}(w))/65536} \le 2^{R + A(w)} \le \sum_{c \in \mathcal{C}} \frac{1}{M}\frac{P_1(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}} \mid c, \mathbf{m})}{P_0(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}} \mid \mathbf{m})}, \qquad
\mathbb{E}_0\!\left[\sum_{c \in \mathcal{C}} \frac{1}{M}\frac{P_1(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}} \mid c, \mathbf{m})}{P_0(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}} \mid \mathbf{m})}\right] \le 1.
```

By Markov's inequality on each look and a union bound across all $`\texttt{looks}`$ trials (requiring **no independence** between looks, and immune to list pruning or CRC folding):

```math
P_0(\text{any accept})
\le \texttt{looks} \cdot 2^{-(F + J)}
\le 2^{-F}.
```

At default `fa_bits = 20`, $`P_0(\text{any accept}) \le 2^{-20} \approx 9.5367 \times 10^{-7}`$. Structurally, an **extended Golay $`(24, 12, 8)`$** word (`M17`) alone yields at most $`24 - 12 = 12`$ bits in `MODEL_SIGN`, so meeting `fa_bits >= 20` requires genuine held-out reference symbols (`rx.reference`) rather than lowering $`F`$.

---

## 3. Forney Bayes-Risk Rule, Omitted Mass & Calibrated Cells

### 3.1 Analytic Posterior Bound & Multi-Look Polarity Penalties (Theorems `34–36`)

Passing the null test blocks false alarms on pure noise, not wrong-codeword delivery when signal is present. Let $`h_{\mathrm{q16}} \in [0, 32 \cdot 65536]`$ (`log_h0_h1_q16`, `Q16`), $`b = \texttt{odds\_bits} \in [0, 30]`$ (bits), and $`U_{\mathrm{q16}} = \texttt{omitted\_hi}`$ upper-bound the prior-weighted `Q16` log-mass of all valid codewords **not** retained in the deduplicated candidate list (`<= 64`), prior to multiplying by $`2^{R_{\mathrm{lo,q16}}/65536}`$.

With winner lower bound $`A_{\mathrm{lo,q16}}(w)`$, surviving non-winning rival upper bounds $`A_{\mathrm{hi,q16}}(j)`$, reference bound $`R_{\mathrm{lo,q16}}`$, and null shift $`\Delta_{\mathrm{null,q16}} \ge 0`$ (`0` except on multi-look batches and polarity-invariant Class B calls, including 1-look Class B calls where $`\Delta_{\mathrm{null,q16}} = 65536`$), `bobcat_verify` folds alternative `Q16` log-mass $`B_{\mathrm{q16}}`$ in exact executable order—null term first, surviving rivals (excluding exact-membership failures) in strict ascending index order, then `omitted_hi` ($`U_{\mathrm{q16}}`$) last—because outward-rounded `Q16` `logadd_hi` is non-associative at the ULP level:

```math
B_{\mathrm{q16}} = \mathrm{LSE}_{\mathrm{hi}}\!\Bigl(h_{\mathrm{q16}} + \Delta_{\mathrm{null,q16}} - R_{\mathrm{lo,q16}},\; \bigl\{A_{\mathrm{hi,q16}}(j)\bigr\}_{j \ne w,\,\text{valid}},\; U_{\mathrm{q16}}\Bigr),
\qquad
Q_{\mathrm{q16}} = A_{\mathrm{lo,q16}}(w) - B_{\mathrm{q16}}.
```

**Exact Multi-Look & Polarity Penalties (`N * pol_mult` in `src/golay/api.cpp`):** For any $`N`$-look short-block call (`N = 1` on `bobcat_golay_short_decode_soft` or `N >= 1` on `bobcat_short_decode_batch`), let `pol_mult` $`= 2`$ when `BOBCAT_SHORT_FLAG_POLARITY_INVARIANT` is set and $`1`$ otherwise ($`N \cdot \mathrm{pol\_mult} \le 1{,}048{,}576`$):
- **Neyman–Pearson Gate:** Automatically raises `effective_looks = max(policy.looks, N * pol_mult)` with whole-bit penalty $`J = \lceil \log_2(\texttt{effective\_looks}) \rceil`$.
- **Forney Posterior Gate:** On **non-antipodal (Class B)** profiles, `POLARITY_INVARIANT` merges $`+\ell`$ and $`-\ell`$ lists ($`2M`$ templates/look), adding $`\Delta_{\mathrm{null,q16}} = \lceil 65536 \log_2(N \cdot \mathrm{pol\_mult}) \rceil`$ (`+65,536` even when $`N = 1`$). On **antipodal (Class A)** profiles ($`\mathbf{1} \in \mathcal{C}`$, where `msb == 0` half-space $`M/2`$ across $`2`$ polarities equals the $`M`$-codeword prior), $`\Delta_{\mathrm{null,q16}} = \lceil 65536 \log_2(N) \rceil`$, while `ANTIPODAL_HALF_SPACE` *without* `POLARITY_INVARIANT` halves the codebook to $`M/2`$ (`prior_q16 -= 65536`).

Under **Forney's erasure rule** (`BobcatBounds.forney_erasure_optimal`), accepting iff $`Q_{\mathrm{q16}} \ge b \cdot 65536`$ ensures $`P(\text{wrong} \mid y) \le 1 / (1 + 2^{Q_{\mathrm{q16}}/65536}) \le 1 / (1 + 2^b)`$. `omitted_hi = BOBCAT_LOG_ZERO` is valid in analytic mode **only** when `BOBCAT_V_COMPLETE` is set.

**Three Analytic Tail Constructions:**

1. **Exhaustive & Block-Folded Enumeration:** Small codes (`QR_FORMAT`, `QR_VERSION`, `BT_HEC`, `P25_NID`, `DMR_QR16`, VARA control) fold all non-retained codewords directly into `omitted_hi`. `M17` Turyn Golay soft-ML retains the **top 2** distinct codewords and block-folds the remaining **4,094** across 64 eight-term quotient groups (skipping any 8-term group $`\gt 32`$ octaves below the running accumulator via `acc_rel - group_max >= 8193 * 256`, which is 100% bit-exact).
2. **Sum-Product Trellis Dual Pass:** Syndrome-cut and convolutional trellises run outward-rounded sum-product partition accumulation alongside min-sum list search, or bound discarded frontier partitions via `ctz64`-indexed disjoint prefix groups.
3. **Sorted-Pivot, `d_min` DP-Shell & Dual Check Reweighting Bounds:** Incomplete linear decoders (`OSD`, `LDPC_HF`) combine sorted-pivot shells (tightened on `EBCH128`/`QR1H`/`QR2H` when `BOBCAT_OSD_FLAG_DMIN_TAIL` is enabled with $`\ge 32`$ nonzero reference samples) with CSR 1-row and 2-row XOR parity-check dual reweighting (`BobcatBounds.dual_check_reweighting_lb`).

### 3.2 Calibrated Observation-Cell Bound (`BOBCAT_TAIL_CELL`, Theorem `41`)

External `bobcat_verify` calls reject `BOBCAT_TAIL_CELL` fail-closed (`BOBCAT_ERR_CALIBRATION`); it is reserved strictly for internal single-decision decoders matching one of **`C = 161` preregistered holdout-certified structural cells** in `data/calibration.json` (**`678,000,000` noisy $`H_1`$ trials** across policy look budgets `looks = 1` [`79` cells], `2` [`68`], `12` [`12`], and `16` [`2`]; multi-look `bobcat_short_decode_batch` with `looks > 1` is rejected with `BOBCAT_ERR_CALIBRATION`). Letting $`Q_{\mathrm{dom}} = 2^{48}`$, each cell pins 100-digit outward-rounded `Q48` integer Clopper–Pearson bounds $`l_{\mathrm{q48}} = \lfloor Q_{\mathrm{dom}} l \rfloor`$ ($`l \le P(T \mid H_1)`$) and $`u_{\mathrm{q48}} = \lceil Q_{\mathrm{dom}} u \rceil`$ ($`u \ge P(\text{wrong} \mid H_1, T)`$, accounting for both omitted and listed-lost errors) at familywise $`\alpha_{\mathrm{total}} = 10^{-3}`$. Substituting $`P(T \mid H_0) \le 2^{-F}`$ into Bayes's rule yields (with $`h = h_{\mathrm{q16}} / 65536`$):

```math
Q_{\mathrm{cell}} = \log_2 \frac{(Q_{\mathrm{dom}} - u_{\mathrm{q48}})\, l_{\mathrm{q48}}}{u_{\mathrm{q48}}\, l_{\mathrm{q48}} + 2^{h - F} Q_{\mathrm{dom}}^2},
\qquad
M_{\mathrm{wrong}}(T) \cdot 2^F (Q_{\mathrm{dom}} - u_{\mathrm{q48}})\, l_{\mathrm{q48}}
\le M_{\mathrm{correct}}(T) \cdot \bigl(2^F u_{\mathrm{q48}}\, l_{\mathrm{q48}} + 2^h Q_{\mathrm{dom}}^2\bigr)
```

(`BobcatBounds.decision_cell_posterior`). Runtime eligibility (`src/verify/calibration.cpp`, `posterior.cpp`) requires matching cell tag, `es_n0_q20` SNR floor, LLR scale in `[min_llr_scale_q16, max_llr_scale_q16]`, minimum candidate and reference counts, excess NP evidence, and truncated-list margin; `BOBCAT_V_FORNEY_PASS` tests exact 128-bit integer comparison $`\mathrm{den}_{96} \le (\mathrm{num}_{96} \gg b)`$ alongside `log_post_ratio = floor(65536 * Q_cell)`.

### 3.3 No Double Credit & Hard vs Soft Result Separation (Theorem `40`)

A deterministic CRC or parity check enforced during proposal search (CRC-folded FT8 OSD or 48-D affine VARA `k=128` rescue) renormalizes over valid messages once and yields **zero** extra evidence bits (`BobcatBounds.joint_check_no_double_credit`). Surviving unconsumed check rank is reported in `bobcat_verify_result_t.residual_rank` strictly on **soft** results (`bobcat_soft_result_t`, `64 B`). By contrast, **hard** BDD decoders (`bobcat_rs1b_decode`, `bobcat_golay_short_decode`, `bobcat_plan_decode`) return `bobcat_hard_result_t` (`20 B`: `{status, kind, corrected, erased_used, failing_word_index}`), carrying **no** `bobcat_verify_result_t`, no `residual_rank`, and no posterior claim.

---

## 4. Exact `Q16` Directed Log-Sum-Exp Arithmetic (Theorems `32–33`)

To eliminate `libm` divergence across x86-64 and ARM64, `bobcat_verify` evaluates base-2 log-sum-exp strictly in signed `Q16` (`1 bit = 65536`) using an 8,193-entry table:

```math
f(j) = 65536 \log_2\!\bigl(1 + 2^{-j / 256}\bigr), \qquad 0 \le j \le 8192, \qquad f(0) = 65536.
```

Both `floor` and `ceil` tables are stored (`BobcatBounds.logadd_table_encloses`). For `Q16` log-masses $`a, b`$ with $`\delta = \lvert a - b \rvert`$:

- **Upper fold (`logadd_hi`):** $`\max(a, b) + \mathrm{ceil\_tab}[\lfloor \delta / 256 \rfloor]`$ for $`\lfloor \delta / 256 \rfloor \le 8192`$, else $`\max(a, b) + 1`$.
- **Lower fold (`logadd_lo`):** $`\max(a, b) + \mathrm{floor\_tab}[\lceil \delta / 256 \rceil]`$ for $`\lceil \delta / 256 \rceil \le 8192`$, else $`\max(a, b)`$.

`BOBCAT_LOG_ZERO` (`INT64_MIN`) is the additive identity. In the standalone boundary fixture (`fa_bits = 20`, `odds_bits = 19`, `looks = 1`, candidates `(0, 0)` and `(-1310720, -1310720)`, `reference_lo = 1310720`, `COMPLETE`), null term $`2^{-20}`$ plus runner-up $`2^{-20}`$ gives $`B_{\mathrm{q16}} = -1245184`$ and $`Q_{\mathrm{q16}} = +1245184`$ (`accepted = 1`, `flags = 63`); raising `odds_bits` to `20` clears `FORNEY_PASS`, and raising `looks` to `2` lifts the NP threshold to `21` bits, clearing `NP_PASS`.

---

## 5. Look Budgets, Workspace-Prefix Diagnostics & `VTC` Safety (Theorems `42`, `62–64`)

| Decision Path | Minimum Predeclared `looks` |
|---|---|
| Single proposal family + one gate (1-word RS 64 lanes, QR `copies=1..2`, trellis list, 4-pass WAVA, 1 OSD order) | `1` (effective `max(policy.looks, N * pol_mult)` on short-block calls, `pol_mult = 2` if `POLARITY_INVARIANT` else `1`) |
| Jointly accepted `words`-codeword `bobcat_rs1b_decode_soft` batch | `words` (`policy.looks >= words`) |
| `bobcat_ldpc_hf_decode` with OSD rescue (`order >= 1`) | `2` (`1` when `order == 0`) |
| VARA HF `eBCH` control (`OSD-2` then `OSD-3`) / bulk IR-HARQ (`rate = q in 0..4`) | `2` (control) / `(k == 128 ? 8 : 4) * (5 - q)` (bulk) |
| BLE Coded PHY (`1 -> 8 -> 16 -> 32` CRC list) / experimental ADS-B | `1` per preselected window and mode |

Every soft and batch decoder stages candidates strictly inside the caller's 64-byte-aligned workspace:

1. **Mandatory Gate (`BobcatBounds.verified_commit_required`):** Decoder commit helpers require a single-use `VerifiedTicket` issued only when `H0 | NP_PASS | FORNEY_PASS | CHECKS_PASS | TAIL_BOUND` are all set and `TIE` is clear. (Standalone `bobcat_verify` returns `BOBCAT_OK` whenever posterior evaluation completes; callers must check `out->accepted != 0` before using `out->winner`.)
2. **Zero Speculative Stores & Workspace-Prefix Diagnostics (`BobcatBounds.failure_no_store`):** On any non-`BOBCAT_OK` decoder status, caller output buffers, result pointers, and HARQ state remain **byte-for-byte identical**. Post-rejection soft metrics (`WsSoftDiagBlock`) or per-word hard batch failure records (`WsHardDiagHeader` + records) are staged at the **64-byte-aligned workspace prefix (`ws.data` offset `0`)** before returning `BOBCAT_ERR_REJECTED_UNVERIFIED` or `BOBCAT_ERR_UNCORRECTABLE`, queried via `bobcat_workspace_soft_diag` / `bobcat_workspace_hard_diag`. The magic header at `ws.data` is cleared on workspace-validated decoder entry, on every `BOBCAT_OK`, and on `bobcat_verify` entry (early pre-workspace argument/alignment errors return without touching workspace memory).
3. **Atomic Batch Commit (`BobcatBounds.batch_commit_atomic`):** Multi-word `rs1b` calls verify all `words` lanes before copying any lane (`report_count >= words` writes strictly the first `words` records).
