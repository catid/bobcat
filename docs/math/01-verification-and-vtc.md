# Chapter 1: Integer Verification, Posterior Bounds & Verify-Then-Commit

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Every Bobcat soft decoder (`rs1b`, `qr_header`, `golay_short`, `viterbi_wava`, `mlse`, `osd`, `ldpc_hf`, `vara_hf`, and wireless adapters) gates output behind **`bobcat_verify`**. No syndrome zero, CRC match, or iterative fixed point authorizes output alone: every soft path re-encodes candidate wire coordinates, bounds null ($`H_0`$) and unsearched rival mass, passes Neyman–Pearson and Forney gates, and commits staged bytes via a single-use **Verify-Then-Commit (`VTC`)** ticket.

This chapter derives the exact fixed-point LLR arithmetic, null-hypothesis tail inequalities, analytic and calibrated-cell posterior bounds, directed `Q16` log-sum-exp enclosure, look-budget accounting, and transactional commit guarantees formalized by Lean 4 theorems **`31–42`** and **`62–64`**.

---

## 1. Sign Convention, Quantization & Overflow-Safe `Q8` Ingest

At unit gain the [NEON ingest path](../../code_math.md) clips the signed minimum before widening and detects clipping from the minimum input across vectors and any clipped tail sample.

### 1.1 Canonical LLR Units and Symmetric Clamping

Bobcat enforces a single wire-bit sign convention across all 56 C99 exports:

- A **positive** log-likelihood ratio favors transmitted wire bit $`0`$; a **negative** LLR favors wire bit $`1`$; exact $`0`$ is an erasure (sliced deterministically to $`0`$ for tie ordering).
- Public `bobcat_llr_t` observations carry either `width = 8` (`int8_t` in `Q3`, units of $`1/8`$ bit of $`\log_2(P(0)/P(1))`$) or `width = 16` (`int16_t` in `Q8`, units of $`1/256`$ bit).

Before any negation, scaling, or magnitude extraction, two's-complement minimum codes are widened and clamped symmetrically so $`\lvert x \rvert`$ never overflows:

```math
\tilde{x}_8 = \max(-127,\, x_8), \qquad
\tilde{x}_{16} = \max(-32767,\, x_{16}).
```

Every ingested sample is converted to canonical signed `Q8` (`int16_t` in $`[-32767, +32767]`$) using exact 64-bit integer multiplication, round-to-nearest ties-to-even (`RNE`), and explicit sign restoration (zero floating-point ops, zero implementation-defined signed shifts):

```math
\ell_i = \mathrm{sat}_{32767}\!\left(\mathrm{RNE}\!\left(\frac{s_{\mathrm{q16}} \cdot u_i}{2^{16}}\right)\right), \qquad
u_i = \begin{cases} 32\,\tilde{x}_{8,i}, & \text{width} = 8, \\ \tilde{x}_{16,i}, & \text{width} = 16, \end{cases}
```

where `llr_scale_q16` $`= s_{\mathrm{q16}} \in [1, 262144]`$ (default $`65536 = 1.0`$). Any modification caused by the initial asymmetric-minimum clamp or post-scale saturation sets `BOBCAT_V_CLAMPED` in the verification flags. Policy scaling is applied **once on ingest**; final scoring always runs on canonical `Q8`. For multi-frame optical stacking (`1 <= len <= 32768`), `bobcat_llr_accumulate` adds glare-unmasked weighted frames ($`\mathrm{sat}_{[-32767,32767]}(a_i + w \cdot \max(-127,f_i))`$) and `bobcat_llr_finalize_i8` rescales $`\tilde{a}_i = \max(-32767,a_i)`$ when $`M = \max_i \lvert \tilde{a}_i \rvert \gt 127`$ via sign-preserving `Q15` round-half-up ($`\mu = \lfloor(127 \cdot 2^{15} + \lfloor M/2 \rfloor)/M\rfloor`$, $`(\lvert \tilde{a}_i \rvert \mu + 2^{14}) \gg 15`$).

### 1.2 Coherent BPSK Quantizer (`bobcat_quantize`)

For unit-amplitude coherent antipodal BPSK with real matched-filter samples $`y_{\mathrm{real}} = y / 4096`$ (`int16_t` Q12) and real noise variance $`\sigma^2 = s / 2^{20}`$ (`sigma2_q20`), the exact base-2 log-likelihood ratio is $`L = 2 y_{\mathrm{real}} / (\sigma^2 \ln 2)`$. Both `sigma2_q20` ($`s`$) and `es_n0_q20` ($`\gamma`$) must be positive and satisfy the propagated half-LSB consistency check around $`2 \sigma^2 (E_s / N_0) = 1`$:

```math
\bigl\lvert 2\, s\, \gamma - 2^{40} \bigr\rvert \le s + \gamma + 1.
```

(Setting both `sigma2_q20 = 0` and `es_n0_q20 = 0` is permitted only for externally calibrated LLRs, never for `bobcat_quantize`.) Using the integer constant $`C_{\ln 2} = 1549082005 = \mathrm{round}(2^{30}/\ln 2)`$ and target fractional scale $`q \in \{8, 256\}`$ (`width` $`8`$ or $`16`$), `bobcat_quantize` computes:

```math
\ell_q = \mathrm{sat}_{q}\!\left(\mathrm{RNE}\!\left(\frac{512\, y\, q \cdot 1549082005}{s \cdot 2^{30}}\right)\right),
```

clamping to $`[-127, 127]`$ for `width = 8` and $`[-32767, 32767]`$ for `width = 16`.

**Worked Numerical Example (Default Policy Fixture):** Under `bobcat_verify_policy_init` defaults (`sigma2_q20 = 524288` $`= 0.5`$, `es_n0_q20 = 1048576` $`= 1.0`$), the six Q12 inputs $`y \in \{0, 256, 4096, -4096, 32767, -32768\}`$ map bit-exactly to:

| Raw Q12 sample $`y`$ | Real amplitude $`y / 4096`$ | Exact $`L`$ (bits) | `width = 8` (`Q3`) | `width = 16` (`Q8`) |
|---:|---:|---:|---:|---:|
| `0` | `0.0000` | `0.000` | `0` | `0` |
| `256` | `+0.0625` | `+0.361` | `3` | `92` |
| `4096` | `+1.0000` | `+5.771` | `46` | `1477` |
| `-4096` | `-1.0000` | `-5.771` | `-46` | `-1477` |
| `32767` | `+7.9998` | `+46.165` | `127` | `11818` |
| `-32768` | `-8.0000` | `-46.166` | `-127` | `-11819` |

Notice that `-32768` as a **Q12 amplitude** is a genuine input value producing `-11819` in Q8; symmetric replacement applies only when interpreting raw **LLR** minimum codes (`INT8_MIN`, `INT16_MIN`).

### 1.3 `Int64` Accumulation Headroom (Theorem `31`)

Up to `BOBCAT_MAX_OBSERVATIONS = 32768` observations can enter a frame, and in incremental-redundancy HARQ a single mother coordinate can receive up to $`8`$ combined visits. Because $`8 \times 32767 = 262136`$ and $`32768 \times 32767 = 1{,}073{,}709{,}056 \lt 2^{30}`$, all summed magnitudes and `Q16` log-likelihood intermediates stay strictly inside signed 64-bit bounds without overflow (`BobcatBounds.llr_clamp_safe`).

---

## 2. Null-Hypothesis Model & Neyman–Pearson False-Acceptance Gate

### 2.1 Conditional Sign Model (`BOBCAT_MODEL_SIGN`)

Condition on the observed canonical LLR magnitudes $`m_i = \lvert \ell_i \rvert / 256 \ge 0`$. Under the null (no-signal) hypothesis $`H_0`$, nonzero signs are independent fair coins ($`P_0(\mathrm{sgn}(\ell_i) = +1) = P_0(\mathrm{sgn}(\ell_i) = -1) = 1/2`$). Under the signal hypothesis $`H_1`$ for a fixed wire template $`c \in \{0, 1\}^N`$ from a predeclared codebook $`\mathcal{C}`$ of $`M`$ equiprobable admissible messages (typically $`M = 2^u`$ for $`u`$ unrestricted information bits), each nonzero observation obeys the symmetric log-odds law:

```math
P_1(\text{agree}_i \mid m_i) = \frac{1}{1 + 2^{-m_i}}, \qquad
P_1(\text{disagree}_i \mid m_i) = \frac{2^{-m_i}}{1 + 2^{-m_i}}.
```

Dividing by $`P_0(\text{sign}_i \mid m_i) = 1/2`$ yields the exact per-coordinate base-2 log-likelihood ratio:

```math
\log_2 \frac{P_1(\ell_i \mid c_i, m_i)}{P_0(\ell_i \mid m_i)}
= 1 - \log_2\!\bigl(1 + 2^{-m_i}\bigr) - m_i \cdot \mathbf{1}\bigl[\mathrm{hard}(\ell_i) \ne c_i\bigr].
```

Zero observations ($`m_i = 0`$) and punctured positions contribute $`0`$. Defining the **disagreement cost** $`D(c) = \sum_{i : \mathrm{hard}(\ell_i) \ne c_i} m_i`$ against the **re-encoded transmitted** bit or chip template, the prior-weighted candidate evidence $`A(c)`$ and held-out reference evidence $`R`$ ($`M = 1`$, $`0`$-$`256`$ disjoint sign-aligned known symbols) are:

```math
A(c) = \sum_{i} \Bigl(1 - \log_2\bigl(1 + 2^{-m_i}\bigr)\Bigr) - D(c) - \log_2 M, \qquad
R = A(\text{reference})\big|_{M = 1}.
```

Repeated observations are counted **individually** in the common normalizer $`\sum_i (1 - \log_2(1 + 2^{-m_i}))`$ and against their original signs in $`D(c)`$, even when combined LLRs generate proposals. In `BOBCAT_MODEL_REFERENCE`, where data signs may be correlated (e.g., noncoherent or correlated demappers), the null test uses only $`R`$ from independent held-out reference symbols and pairs with `BOBCAT_TAIL_CELL`.

**$`H_0`$ Model Scope & Zero-Seeded CRC Guard:** Conditional sign fairness under `BOBCAT_MODEL_SIGN` holds for any zero-mean sign-symmetric noise law—including heavy-tailed impulsive HF atmospheric noise (`QRN`) after pilot-median normalization—because conditioning on $`m_i`$ isolates the fair-coin signs. Uncompensated DC bias, tone jammers, or sign-skewed demappers violate sign fairness unless DC-centered upstream or gated via `BOBCAT_MODEL_REFERENCE` on known sync pilots. For zero-seeded outer CRCs (`FT8`, `MSK90`, `FST101`, `FST74`), Bobcat additionally rejects the trivial all-zero payload vector so degenerate all-`+` saturation cannot pass as a synthetic valid CRC.

### 2.2 Fair-Coin Mixture Mean & Multi-Look Union Bound (Theorems `37–39`)

Let $`F = \texttt{fa\_bits} \in [20, 60]`$ and $`J = \lceil \log_2(\texttt{looks}) \rceil`$ where `looks` $`\in [1, 1048576]`$ is the caller's predeclared total hypothesis budget across all timing, frequency, address, version, and retry trials sharing one decision. The Neyman–Pearson gate requires the winning candidate $`w`$ to satisfy:

```math
E = \begin{cases} R + A_{\mathrm{lo}}(w), & \texttt{BOBCAT\_MODEL\_SIGN}, \\ R_{\mathrm{lo}}, & \texttt{BOBCAT\_MODEL\_REFERENCE}, \end{cases}
\qquad
E \ge F + J.
```

**Theorem (Dependency-Free Multi-Look False-Acceptance Bound).** Under conditional sign fairness of $`H_0`$, for any fixed codebook $`\mathcal{C}`$ of size $`M`$ and any independent reference sequence:

```math
2^{R + A(w)} \le \sum_{c \in \mathcal{C}} 2^{R + A(c)}, \qquad
\mathbb{E}_0\!\left[\sum_{c \in \mathcal{C}} 2^{R + A(c)}\right]
= \frac{1}{M}\sum_{c \in \mathcal{C}} \mathbb{E}_0\!\left[\frac{P_1(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}} \mid c)}{P_0(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}})}\right]
\le 1.
```

By Markov's inequality on each look and a union bound across all $`\texttt{looks}`$ trials (requiring **no independence** between looks, and immune to candidate selection, list pruning, or CRC folding):

```math
P_0(\text{any accept})
\le \texttt{looks} \cdot 2^{-(F + J)}
\le 2^{-F}.
```

With the default `fa_bits = 20`, $`P_0(\text{any accept}) \le 2^{-20} \approx 9.5367 \times 10^{-7}`$. Notice a direct structural consequence: an unextended $`(24, 12)`$ Golay word alone can contribute at most $`24 - 12 = 12`$ bits of evidence in `MODEL_SIGN`, so satisfying `fa_bits >= 20` requires genuine held-out reference symbols (`rx.reference`) rather than lowering $`F`$.

---

## 3. Forney Bayes-Risk Rule, Omitted Mass & Calibrated Cells

### 3.1 Analytic Posterior Bound (Theorems `34–36`)

Passing the null test prevents false alarms on pure noise, but does **not** by itself prevent delivering the wrong codeword when a signal is present. Let $`h = \log_2(\pi_0 / \pi_1) \in [0, 32]`$ (`log_h0_h1_q16` in `Q16`), let $`b = \texttt{odds\_bits} \in [0, 30]`$, and let $`U = \texttt{omitted\_hi}`$ upper-bound the prior-weighted likelihood mass of all valid codewords **not** retained in the deduplicated candidate list (up to `BOBCAT_MAX_CANDIDATES = 64`), prior to multiplying by $`2^R`$.

Using the winner's **lower** log-mass $`A_{\mathrm{lo}}(w)`$, every retained rival's **upper** log-mass $`A_{\mathrm{hi}}(j)`$, and the lower reference bound $`R_{\mathrm{lo}}`$, define the conservative alternative mass and posterior log-odds lower bound:

```math
B = \log_2\!\left(2^{h - R_{\mathrm{lo}}} + 2^{U} + \sum_{j \ne w} 2^{A_{\mathrm{hi}}(j)}\right),
\qquad
Q = A_{\mathrm{lo}}(w) - B.
```

Canceling $`2^R`$ leaves $`2^{h - R_{\mathrm{lo}}}`$ for $`H_0`$ (in multi-look `bobcat_short_decode_batch` over $`L`$ mutually exclusive looks and polarity factor $`\alpha \in \{1,2\}`$, the joint $`1/(\alpha L M)`$ prior shifts the null exponent by $`+\lceil \log_2(\alpha L) \rceil`$ while $`U`$ folds all competing looks $`\ell \ne \ell^\star`$). Then the posterior wrong-decision probability satisfies:

```math
P(\text{wrong} \mid y) \le \frac{1}{1 + 2^Q}.
```

Under **Forney's erasure rule** charging loss $`1`$ for an incorrect delivery and loss $`1 / (1 + 2^b)`$ for an erasure (`BobcatBounds.forney_erasure_optimal`), the Bayes-optimal decision accepts the unique winner $`w`$ if and only if $`W \ge 2^b D`$, i.e., $`Q \ge b`$. Unknown unsearched tails are never treated as zero: `omitted_hi = BOBCAT_LOG_ZERO` is accepted in analytic mode **only** when `BOBCAT_V_COMPLETE` certifies exhaustive coverage.

**Three Analytic Tail Constructions Used by Bobcat Engines:**

1. **Exhaustive Enumeration:** Small codes (`QR_FORMAT`, `QR_VERSION`, `BT_HEC`, `P25_NID`, `DMR_QR16`, `M17` Golay Turyn, VARA control frames) fold every remaining valid codeword beyond the top 64 directly into `omitted_hi`.
2. **Sum-Product Trellis Dual Pass:** Syndrome-cut and convolutional trellises run outward-rounded sum-product partition accumulation in parallel with min-sum list enumeration, subtracting retained lower masses from the total upper partition mass (or bounding via disjoint prefix tries).
3. **Disjoint Prefix-Tree, Distance-Shell & Dual Check Reweighting Bounds:** Incomplete linear decoders (`OSD`, `LDPC_HF`) combine prefix-tree / sorted-pivot distance shells with CSR single-row and 2-row XOR parity-check dual reweighting (`BobcatBounds.dual_check_reweighting_lb`), charging unavoidable check-neighborhood conflict penalties onto unvisited cosets without double counting.

### 3.2 Calibrated Observation-Cell Bound (`BOBCAT_TAIL_CELL`, Theorem `41`)

For incomplete decoders or correlated demappers where empirical cell certification is selected, Bobcat certifies the posterior **conditional on a lossless structural preregistered cell tuple** $`(\texttt{calibration\_id}, \texttt{DecoderCellSpec}, \texttt{model}, F, b, \texttt{looks})`$ plus strict operating-regime equalities (`min_cands`, calibrated `1.0x` scale `min_llr_scale_q16 == max_llr_scale_q16 == 65536`, exact reference floor `cal_ref_bits == min_ref_bits`, calibrated SNR floor `min_es_n0_q20`, and `min_np_excess_q16 > 0`) committed inside `calibration_id` (`calibration_id != 0`, big-endian top 32 bits of SHA-256 over the canonical cell record in `data/calibration.json`). Each internal decoder binds its complete specification inside `DecoderCellSpec` (`family`, six 64-bit structural parameters, and 256-bit SHA-256 digests of RS erasure masks and custom-OSD generators; multi-look `looks > 1` batch sweeps reject `BOBCAT_TAIL_CELL` fail-closed). External `bobcat_verify` calls reject `BOBCAT_TAIL_CELL` (`BOBCAT_ERR_CALIBRATION`), and internal decoders pass exact `observed_ref_bits`. Event $`T`$ freezes all structural checks, the null gate $`E \ge F + J`$, unique winner status, reference-length (`observed_ref_bits >= cal_ref_bits`) and NP-excess floors, and list margin $`A(w) - \mathrm{LSE}(\text{rivals}) \ge b + 1`$.

Across all $`C = 153`$ registered decoder cells (`534,000,000` independent noisy holdout $`H_1`$ trials sampled with untruncated IEEE-754 double-precision Box–Muller AWGN reaching $`\pm 8.65\sigma`$, reporting natural AWGN bit flips and forced erasure-mask inversions `n_forced_erasures` separately: `N = 3,000,000` per cell for $`F = 20, b \le 10`$, and `N = 18,000,000` for $`F = 24, b = 20`$), 100-digit outward-rounded `Q48` Bonferroni Clopper–Pearson confidence limits at familywise $`\alpha_{\mathrm{total}} = 10^{-3}`$ ($`\alpha_{\mathrm{side}} = \alpha_{\mathrm{total}} / (2 C)`$) certify a lower bound $`l \le P(T \mid H_1)`$ and an upper conditional error bound $`u \ge P(\text{wrong} \mid H_1, T)`$. Dividing Bayes's rule by $`P(T \mid H_1)`$ and substituting $`P(T \mid H_0) \le 2^{-F}`$ yields the exact cell posterior lower bound:

```math
Q_{\mathrm{cell}} = \log_2 \frac{(1 - u)\, l}{u\, l + 2^{h - F}},
```

which rearranges into the cleared-denominator integer certificate verified in Lean (`BobcatBounds.decision_cell_posterior`):

```math
M_{\mathrm{wrong}}(T) \cdot 2^F (Q_{\mathrm{dom}} - u)\, l
\le M_{\mathrm{correct}}(T) \cdot \bigl(2^F u\, l + 2^h Q_{\mathrm{dom}}^2\bigr).
```

If $`l = 0`$ or $`u = 1`$, the gate erases unconditionally; unsupported or mismatched calibration IDs fail closed with `BOBCAT_ERR_CALIBRATION`.

### 3.3 No Double Credit for Deterministic Checks (Theorem `40`)

A CRC or parity check enforced during candidate generation (such as CRC-folded FT8 OSD) multiplies the prior by its indicator once and renormalizes over valid messages; it yields **zero** extra evidence bits (`BobcatBounds.joint_check_no_double_credit`). Residual linear check rank is reported separately in `residual_rank` as the binary row-reduced rank of remaining unconsumed linear checks over transmitted coordinates (or $`8 \times`$ surviving field rank for hard byte-level RS).

---

## 4. Exact `Q16` Directed Log-Sum-Exp Arithmetic (Theorems `32–33`)

To eliminate all platform `libm` divergence across x86-64 and ARM64 compilers, `bobcat_verify` evaluates every base-2 log-sum-exp strictly in signed `Q16` fixed point (`1 bit = 65536`) using a precomputed 8193-entry table bracketing:

```math
f(j) = 65536 \log_2\!\bigl(1 + 2^{-j / 256}\bigr), \qquad 0 \le j \le 8192, \qquad f(0) = 65536.
```

Both `floor` and `ceil` tables are stored (1-ULP outward enclosure proven across all 8193 indices by `BobcatBounds.logadd_table_encloses`). For two `Q16` log-masses $`a, b`$ with difference $`\delta = \lvert a - b \rvert`$:

- **Upper fold (`logadd_hi`):** $`\max(a, b) + \mathrm{ceil\_tab}[\lfloor \delta / 256 \rfloor]`$ for $`\lfloor \delta / 256 \rfloor \le 8192`$, else $`\max(a, b) + 1`$.
- **Lower fold (`logadd_lo`):** $`\max(a, b) + \mathrm{floor\_tab}[\lceil \delta / 256 \rceil]`$ for $`\lceil \delta / 256 \rceil \le 8192`$, else $`\max(a, b)`$.

`BOBCAT_LOG_ZERO` (`INT64_MIN`) acts as an exact additive-identity sentinel handled before arithmetic. Folding denominator rivals in ascending canonical index order (descending likelihood, then packed wire bytes) with null term first guarantees a sound upper bound on exact alternative mass (`BobcatBounds.lse_fold_sound`, `BobcatBounds.posterior_tail_conservative`).

**Worked Numerical Example (Standalone `bobcat_verify` Boundary Fixture):** Start from default policy (`fa_bits = 20`, `looks = 1`, `log_h0_h1_q16 = 0`) with `odds_bits = 19`. Supply two candidates at indices `0` and `1` with exact Q16 `(log_mass_lo, log_mass_hi)` pairs `(0, 0)` and `(-1310720, -1310720)` (i.e., $`0`$ and $`-20`$ bits), `checked = 128`, `failed = 0`, `reference_lo = 1310720` ($`+20`$ bits), `omitted_hi = BOBCAT_LOG_ZERO`, and `flags = BOBCAT_V_COMPLETE` (workspace `384` bytes):

1. Null term is $`2^{h - R_{\mathrm{lo}}} = 2^{-20}`$; runner-up term is $`2^{-20}`$. Their sum is $`2^{-19}`$, so $`B = -19 \times 65536 = -1245184`$ and $`Q = 0 - (-1245184) = +1245184`$ ($`+19.0`$ bits).
2. Output struct fields are exact: `log_post_ratio = 1245184`, `accepted = 1`, `candidate_count = 2`, `pfa_bound_log2 = -20`, `flags = 63` (`H0 | NP_PASS | FORNEY_PASS | CHECKS_PASS | TAIL_BOUND | COMPLETE`), `winner = 0`, `residual_rank = 0`.
3. **Boundary flips:** Raising `odds_bits` from `19` to `20` clears `FORNEY_PASS` (`accepted = 0`). Raising `looks` from `1` to `2` lifts the NP threshold to $`20 + 1 = 21`$ bits, clearing `NP_PASS` (`accepted = 0`). Clearing `COMPLETE` and adding `omitted_hi = -1310720` makes denominator $`3 \cdot 2^{-20}`$, giving $`Q = \lfloor (20 - \log_2 3) \cdot 65536 \rfloor = 1206847 \lt 19 \cdot 65536`$ (`accepted = 0`).

---

## 5. Look Budgets & Verify-Then-Commit (`VTC`) Transactional Safety

### 5.1 Predeclared Minimum Look Schedule

A **look** is one opportunity to emit a decision. Merging multiple proposals before a single `bobcat_verify` gate consumes one look; running a fallback decoder after a failed gate consumes an additional look. Splitting a search across API calls never resets the budget.

| Decision Path | Minimum Predeclared `looks` (Before External Search Factors) |
|---|---|
| Single proposal family + one gate (RS 64 lanes, QR copies, fixed trellis list, 4 WAVA passes, or 1 OSD order) | `1` per decoded word (`2 * L` for $`L`$-look `POLARITY_INVARIANT` short batch) |
| Jointly accepted `B`-word RS batch under one common alarm claim | `B` (identical policy and cap per word) |
| Layered BP followed by one merged OSD rescue list | `2` (`1` for BP alone) |
| BLE Coded PHY list growth on CRC failure (`1 -> 8 -> 16 -> 32`) with one final gate | `1` per preselected $`S`$ and Access Address |
| VARA HF `eBCH` control order 2 then order 3 | `2` per control reception |
| VARA HF bulk transaction (starting rate index $`q \in \{0..4\}`$) | `4 * (5 - q)` (`8 * (5 - q)` when $`k = 128`$ OSD-2 rescue enabled) |
| Experimental ADS-B | `1` per preselected window and repair mode |

### 5.2 Staged Commit & `VerifiedTicket` (Theorems `42`, `62–64`)

```text
  Caller Inputs (ro) ─► [ Disposable 64B-Aligned Workspace ]
                                 │
                   Proposal Gen ─┼─► Full Re-Encode + Checks
                                 ▼
                       bobcat_verify (Q16 Gate)
                         │                  │
              accepted == 0                 accepted == 1
                         │                  │
                         ▼                  ▼
         ZERO writes to caller       Single-Use VerifiedTicket
          output / reports /                │
         state (byte-identical)             ▼
          return ERR_REJECTED      Atomic Commit to Caller Buffer
                                         return BOBCAT_OK
```

Every soft decoder stages candidate outputs and reports exclusively inside the caller-supplied 64-byte-aligned disposable workspace:

1. **Mandatory Gate (`BobcatBounds.verified_commit_required`):** Internal commit helpers require an unforgeable single-use `VerifiedTicket` constructed only when `H0`, `NP_PASS`, `FORNEY_PASS`, `CHECKS_PASS`, `TAIL_BOUND` are all set and `TIE` is clear.
2. **Zero Speculative Stores (`BobcatBounds.failure_no_store`):** On any status other than `BOBCAT_OK` (including `BOBCAT_ERR_REJECTED_UNVERIFIED`, `BOBCAT_ERR_UNCORRECTABLE`, or argument/overlap errors), caller payload buffers, report structs, and persistent HARQ state remain **byte-for-byte identical**.
3. **Atomic Batch Commit (`BobcatBounds.batch_commit_atomic`):** Multi-word `rs1b` calls verify all `B` lanes before copying any lane to caller buffers—either all `B` lanes commit together or zero bytes are written.
