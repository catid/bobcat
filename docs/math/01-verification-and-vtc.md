# Chapter 1: Integer Verification, Posterior Bounds & Verify-Then-Commit

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Every Bobcat soft decoder (`rs1b`, `golay_short` including `QR_FORMAT`/`QR_VERSION`, `viterbi_wava` including `CCSDS_RS`, `mlse`, `osd`, `ldpc_hf`, `vara_hf`, and wireless adapters, whether invoked directly or via precompiled `bobcat_plan_t`) gates output behind **`bobcat_verify`**. No syndrome zero, CRC match, or iterative fixed point authorizes output alone: every soft path re-encodes candidate wire coordinates, bounds null ($`H_0`$) and unsearched rival mass, passes Neyman–Pearson and Forney gates, and commits staged bytes via a single-use **Verify-Then-Commit (`VTC`)** ticket.

This chapter derives the exact fixed-point LLR arithmetic, null-hypothesis tail inequalities, analytic and calibrated-cell posterior bounds, directed `Q16` log-sum-exp enclosure, look-budget accounting, and transactional commit guarantees formalized by Lean 4 theorems **`31–42`** and **`62–64`**.

---

## 1. Sign Convention, Quantization & Overflow-Safe `Q8` Ingest

### 1.1 Canonical LLR Units and Symmetric Clamping

Bobcat enforces a single wire-bit sign convention across all **60** C99 exports (`7` concrete SIMD ISAs + `Auto` runtime dispatch):

- A **positive** log-likelihood ratio (`+LLR`) favors transmitted wire bit $`0`$; a **negative** LLR (`-LLR`) favors wire bit $`1`$; exact $`0`$ is an erasure (sliced deterministically to $`0`$ for tie ordering).
- Public `bobcat_llr_t` observations (`bobcat_llr_i8`, unaligned-safe `bobcat_llr_i16`) carry either `width = 8` (`int8_t` in `Q3`, units of $`1/8`$ bit of $`\log_2(P(0)/P(1))`$) or `width = 16` (`int16_t` in `Q8`, units of $`1/256`$ bit), up to `BOBCAT_MAX_OBSERVATIONS = 32768` samples on both `rx.data` and `rx.reference`.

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

### 1.2 Coherent BPSK Quantizer (`bobcat_quantize`, `bobcat_channel_model_t`)

Bobcat separates physical matched-filter quantization (`bobcat_channel_model_t`, `4 B` carrying only `sigma2_q20`) from posterior verification (`bobcat_verify_policy_t`, `40 B`, where `bobcat_verify_policy_init` defaults `es_n0_q20 = 0` unless an operating-point SNR floor is needed for `BOBCAT_TAIL_CELL`). For unit-amplitude coherent antipodal BPSK with real matched-filter samples $`y_{\mathrm{real}} = y / 4096`$ (`int16_t` Q12) and positive real noise variance $`\sigma^2 = s / 2^{20}`$ (`sigma2_q20 > 0`), the exact base-2 log-likelihood ratio is $`L = 2 y_{\mathrm{real}} / (\sigma^2 \ln 2)`$. Using $`C_{\ln 2} = 1549082005 = \mathrm{round}(2^{30}/\ln 2)`$ and fractional scale $`q \in \{8, 256\}`$ (`width` $`8`$ or $`16`$), `bobcat_quantize` computes:

```math
\ell_q = \mathrm{sat}_{q}\!\left(\mathrm{RNE}\!\left(\frac{512\, y\, q \cdot 1549082005}{s \cdot 2^{30}}\right)\right),
```

clamping to $`[-127, 127]`$ (`width = 8`) or $`[-32767, 32767]`$ (`width = 16`). At canonical `sigma2_q20 = 524288` ($`\sigma^2 = 0.5`$), Q12 samples $`\{0, 256, 4096, -4096, 32767, -32768\}`$ map bit-exactly to `Q3` $`\{0, 3, 46, -46, 127, -127\}`$ and `Q8` $`\{0, 92, 1477, -1477, 11818, -11819\}`$ (note `-32768` as a Q12 amplitude is a genuine sample producing `-11819`, whereas raw LLR `INT16_MIN` clamps symmetrically on ingest).

### 1.3 `Int64` Accumulation Headroom (Theorem `31`)

Up to `BOBCAT_MAX_OBSERVATIONS = 32768` observations enter a single codeword or streamed reference span (multi-look `bobcat_short_decode_batch` strip-ingests `looks * obs_bits` in `<= 32768`-sample chunks), and in incremental-redundancy HARQ a mother coordinate receives up to $`8`$ combined visits. Because $`8 \times 32767 = 262136`$ and $`32768 \times 32767 = 1{,}073{,}709{,}056 \lt 2^{30}`$, all summed magnitudes and `Q16` log-likelihood intermediates stay strictly inside signed 64-bit bounds without overflow (`BobcatBounds.llr_clamp_safe`).

---

## 2. Null-Hypothesis Model & Neyman–Pearson False-Acceptance Gate

### 2.1 Conditional Joint Sign Model (`BOBCAT_MODEL_SIGN`)

Condition on the full vector of observed canonical LLR magnitudes $`m_i = \lvert \ell_i \rvert / 256 \ge 0`$. Under the null (no-signal) hypothesis $`H_0`$ of `BOBCAT_MODEL_SIGN`, the signs of all nonzero coordinates are **conditionally jointly independent fair coins** given the magnitude vector $`\mathbf{m}`$ ($`P_0(\mathbf{s}_S \mid \mathbf{m}) = 2^{-\lvert S \rvert}`$ over $`S = \{i : m_i \gt 0\}`$). Under the signal hypothesis $`H_1`$ for a fixed wire template $`c \in \{0, 1\}^N`$ from a predeclared codebook $`\mathcal{C}`$ of $`M`$ equiprobable admissible messages, each nonzero observation obeys:

```math
P_1(\text{agree}_i \mid m_i) = \frac{1}{1 + 2^{-m_i}}, \qquad
P_1(\text{disagree}_i \mid m_i) = \frac{2^{-m_i}}{1 + 2^{-m_i}}.
```

Dividing by $`P_0(\text{sign}_i \mid \mathbf{m}) = 1/2`$ yields the exact per-coordinate base-2 log-likelihood ratio:

```math
\log_2 \frac{P_1(\ell_i \mid c_i, m_i)}{P_0(\ell_i \mid m_i)}
= 1 - \log_2\!\bigl(1 + 2^{-m_i}\bigr) - m_i \cdot \mathbf{1}\bigl[\mathrm{hard}(\ell_i) \ne c_i\bigr].
```

Zero observations ($`m_i = 0`$) and punctured positions contribute $`0`$. Defining the **disagreement cost** $`D(c) = \sum_{i : \mathrm{hard}(\ell_i) \ne c_i} m_i`$ against the **re-encoded transmitted** bit or chip template, the prior-weighted candidate evidence $`A(c)`$ and held-out reference evidence $`R`$ ($`M = 1`$, $`0`$-$`32{,}768`$ disjoint sign-aligned known symbols streamed across all soft decoders; profiles requiring `BOBCAT_CHECK_SYNC` require at least one nonzero post-scaled `Q8` reference LLR) are:

```math
A(c) = \sum_{i} \Bigl(1 - \log_2\bigl(1 + 2^{-m_i}\bigr)\Bigr) - D(c) - \log_2 M, \qquad
R = A(\text{reference})\big|_{M = 1}.
```

**Repeated Copies vs Pre-Stacked Frames:** When `copies = 2` on `BOBCAT_SHORT_QR_FORMAT` (`30` bits) or `BOBCAT_SHORT_QR_VERSION` (`36` bits), Bobcat sums the two physical placements in `int32` for candidate ranking while counting **all $`2n`$ individual observations separately** in the `MODEL_SIGN` common normalizer $`\sum_i (1 - \log_2(1 + 2^{-m_i}))`$ and against their original signs in $`D(c)`$. By contrast, pre-summing frames upstream via `bobcat_llr_accumulate` + `bobcat_llr_finalize_i8` with `copies = 1` presents an $`n`$-sample combined vector scored under a single $`n`$-observation normalizer. In `BOBCAT_MODEL_REFERENCE`, where data signs may be correlated, the null test uses only $`R`$ from independent held-out reference symbols and pairs with `BOBCAT_TAIL_CELL`.

**$`H_0`$ Joint-Independence Hypothesis & Zero-Seeded CRC Guard:** Notice that marginal zero-mean sign symmetry alone does *not* imply conditional joint sign independence (for example, multiplying a deterministic template by one shared random global sign $`S \in \{\pm 1\}`$ is marginally sign-symmetric yet completely correlated across coordinates). Conditional joint sign independence holds whenever distinct sample noise realizations have independent symmetric signs given their magnitudes—including per-sample/per-tone heavy-tailed impulsive HF noise (`QRN`) after pilot-median normalization. Correlated demappers, uncompensated DC bias, or tone jammers violate joint sign independence on data bits and must be DC-centered upstream or gated via `BOBCAT_MODEL_REFERENCE` on independent sync pilots. For zero-seeded outer CRCs (`FT8`, `MSK90`, `FST101`, `FST74`), Bobcat additionally rejects the trivial all-zero payload vector.

### 2.2 Fair-Coin Mixture Mean & Multi-Look Union Bound (Theorems `37–39`)

Let $`F = \texttt{fa\_bits} \in [20, 60]`$ and let $`J = \lceil \log_2(\texttt{looks}) \rceil \in \{0, \dots, 20\}`$ be the **integer whole-bit** Bonferroni union-bound penalty for `looks` $`\in [1, 1048576]`$. In `Q16`, the Neyman–Pearson gate requires the winning candidate $`w`$ to satisfy:

```math
E = \begin{cases} R_{\mathrm{lo}} + A_{\mathrm{lo}}(w), & \texttt{BOBCAT\_MODEL\_SIGN}, \\ R_{\mathrm{lo}}, & \texttt{BOBCAT\_MODEL\_REFERENCE}, \end{cases}
\qquad
E \ge (F + J) \cdot 65536.
```

**Theorem (Dependency-Free Multi-Look False-Acceptance Bound).** Under conditional joint sign independence of $`H_0`$, for any fixed codebook $`\mathcal{C}`$ of size $`M`$ and any independent reference sequence:

```math
2^{(R + A(w))/65536} \le \sum_{c \in \mathcal{C}} \frac{1}{M}\frac{P_1(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}} \mid c)}{P_0(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}})}, \qquad
\mathbb{E}_0\!\left[\sum_{c \in \mathcal{C}} \frac{1}{M}\frac{P_1(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}} \mid c)}{P_0(\ell_{\mathrm{ref}}, \ell_{\mathrm{data}})}\right] \le 1.
```

By Markov's inequality on each look and a union bound across all $`\texttt{looks}`$ trials (requiring **no independence** between looks, and immune to candidate selection, list pruning, or CRC folding):

```math
P_0(\text{any accept})
\le \texttt{looks} \cdot 2^{-(F + J)}
\le 2^{-F}.
```

With the default `fa_bits = 20`, $`P_0(\text{any accept}) \le 2^{-20} \approx 9.5367 \times 10^{-7}`$. Notice a direct structural consequence: an **extended Golay $`(24, 12, 8)`$** word (`M17`) alone can contribute at most $`24 - 12 = 12`$ bits of evidence in `MODEL_SIGN`, so satisfying `fa_bits >= 20` requires genuine held-out reference symbols (`rx.reference`) rather than lowering $`F`$.

---

## 3. Forney Bayes-Risk Rule, Omitted Mass & Calibrated Cells

### 3.1 Analytic Posterior Bound (Theorems `34–36`)

Passing the null test prevents false alarms on pure noise, but does **not** by itself prevent delivering the wrong codeword when a signal is present. Let $`h_{\mathrm{q16}} \in [0, 32 \cdot 65536]`$ (`log_h0_h1_q16`), $`b = \texttt{odds\_bits} \in [0, 30]`$, and $`U = \texttt{omitted\_hi}`$ upper-bound the prior-weighted `Q16` log-mass of all valid codewords **not** retained in the deduplicated candidate list (up to `BOBCAT_MAX_CANDIDATES = 64`), prior to multiplying by $`2^{R/65536}`$.

Using the winner's lower log-mass $`A_{\mathrm{lo}}(w)`$, every retained rival's upper log-mass $`A_{\mathrm{hi}}(j)`$, and lower reference bound $`R_{\mathrm{lo}}`$, `bobcat_verify` folds the `Q16` alternative log-mass $`B`$ and posterior log-odds lower bound $`Q`$:

```math
B = \mathrm{LSE}_{\mathrm{hi}}\!\Bigl(h_{\mathrm{q16}} - R_{\mathrm{lo}},\; U,\; \{A_{\mathrm{hi}}(j)\}_{j \ne w}\Bigr),
\qquad
Q = A_{\mathrm{lo}}(w) - B.
```

Notice the clean separation between the two look penalties: single-look `bobcat_verify` uses the exact `Q16` null exponent $`h_{\mathrm{q16}} - R_{\mathrm{lo}}`$ while the NP gate charges the integer whole-bit ceiling $`J = \lceil \log_2(\texttt{looks}) \rceil \cdot 65536`$. In multi-look `bobcat_short_decode_batch` over $`L`$ mutually exclusive hypotheses and polarity factor $`\alpha \in \{1, 2\}`$, the joint $`1/(\alpha L M)`$ signal prior shifts every candidate and competing-look mass by exact `Q16` $`-\lceil 65536 \log_2(\alpha L) \rceil`$ (`ceil_log2_u64_q16`) relative to $`H_0`$, while the NP gate still charges whole-bit $`J = \lceil \log_2(\texttt{effective\_looks}) \rceil`$. Under **Forney's erasure rule** (`BobcatBounds.forney_erasure_optimal`), accepting iff $`Q \ge b \cdot 65536`$ guarantees $`P(\text{wrong} \mid y) \le 1 / (1 + 2^{Q/65536}) \le 1 / (1 + 2^b)`$. `omitted_hi = BOBCAT_LOG_ZERO` is permitted in analytic mode **only** when `BOBCAT_V_COMPLETE` is set.

**Three Analytic Tail Constructions Used by Bobcat Engines:**

1. **Exhaustive & Block-Folded Enumeration:** Small codes (`QR_FORMAT`, `QR_VERSION`, `BT_HEC`, `P25_NID`, `DMR_QR16`, VARA control frames) fold every non-retained valid codeword directly into `omitted_hi`. In particular, `M17` Turyn Golay soft-ML retains the **top 2** distinct codewords (winner and exact runner-up) in the candidate list and block-folds the remaining **4,094** codewords across 64 eight-term quotient groups (skipping any 8-term group proved $`\gt 32`$ octaves below the running accumulator via `acc_rel - group_max >= 8193 * 256`, which is 100% bit-exact).
2. **Sum-Product Trellis Dual Pass:** Syndrome-cut and convolutional trellises run outward-rounded sum-product partition accumulation alongside min-sum list enumeration, or bound discarded frontier partitions via `ctz64`-indexed disjoint prefix groups.
3. **Sorted-Pivot, `d_min` DP-Shell & Dual Check Reweighting Bounds:** Incomplete linear decoders (`OSD`, `LDPC_HF`) combine sorted-pivot shells (tightened on `EBCH128`/`QR1H`/`QR2H` when `BOBCAT_OSD_FLAG_DMIN_TAIL` is opted in) with CSR single-row and 2-row XOR parity-check dual reweighting (`BobcatBounds.dual_check_reweighting_lb`).

### 3.2 Calibrated Observation-Cell Bound (`BOBCAT_TAIL_CELL`, Theorem `41`)

Standalone external `bobcat_verify` calls reject `BOBCAT_TAIL_CELL` fail-closed (`BOBCAT_ERR_CALIBRATION`); `BOBCAT_TAIL_CELL` is reserved exclusively for internal single-look decoders matching one of the $`C = 153`$ preregistered holdout-certified tuples in `data/calibration.json` (`534,000,000` noisy $`H_1`$ trials, 100-digit outward-rounded `Q48` Bonferroni Clopper–Pearson bounds $`l \le P(T \mid H_1)`$ and $`u \ge P(\text{wrong} \mid H_1, T)`$ at familywise $`\alpha_{\mathrm{total}} = 10^{-3}`$). Substituting $`P(T \mid H_0) \le 2^{-F}`$ into Bayes's rule yields:

```math
Q_{\mathrm{cell}} = \log_2 \frac{(1 - u)\, l}{u\, l + 2^{h - F}},
\qquad
M_{\mathrm{wrong}}(T) \cdot 2^F (Q_{\mathrm{dom}} - u)\, l
\le M_{\mathrm{correct}}(T) \cdot \bigl(2^F u\, l + 2^h Q_{\mathrm{dom}}^2\bigr)
```

(`BobcatBounds.decision_cell_posterior`). Mismatched parameters, scale $`\ne 65536`$, or `looks > 1` batch sweeps fail closed with `BOBCAT_ERR_CALIBRATION`.

### 3.3 No Double Credit & Hard vs Soft Result Separation (Theorem `40`)

A deterministic CRC or parity check enforced during candidate generation (such as CRC-folded FT8 OSD or 48-D affine VARA `k=128` rescue) renormalizes over valid messages once and yields **zero** extra evidence bits (`BobcatBounds.joint_check_no_double_credit`). Surviving unconsumed linear check rank is reported in `bobcat_verify_result_t.residual_rank` strictly on **soft** results (`bobcat_soft_result_t`, `64 B`). By contrast, **hard** bounded-distance decoders (`bobcat_rs1b_decode`, `bobcat_golay_short_decode`, `bobcat_plan_decode`) return `bobcat_hard_result_t` (`20 B`: `{status, kind, corrected, erased_used, failing_word_index}`), which carries **no** `bobcat_verify_result_t`, no `residual_rank`, and no soft posterior claim.

---

## 4. Exact `Q16` Directed Log-Sum-Exp Arithmetic (Theorems `32–33`)

To eliminate all platform `libm` divergence across x86-64 and ARM64 compilers, `bobcat_verify` evaluates every base-2 log-sum-exp strictly in signed `Q16` fixed point (`1 bit = 65536`) using an 8,193-entry table bracketing:

```math
f(j) = 65536 \log_2\!\bigl(1 + 2^{-j / 256}\bigr), \qquad 0 \le j \le 8192, \qquad f(0) = 65536.
```

Both `floor` and `ceil` tables are stored (`BobcatBounds.logadd_table_encloses`). For two `Q16` log-masses $`a, b`$ with difference $`\delta = \lvert a - b \rvert`$:

- **Upper fold (`logadd_hi`):** $`\max(a, b) + \mathrm{ceil\_tab}[\lfloor \delta / 256 \rfloor]`$ for $`\lfloor \delta / 256 \rfloor \le 8192`$, else $`\max(a, b) + 1`$.
- **Lower fold (`logadd_lo`):** $`\max(a, b) + \mathrm{floor\_tab}[\lceil \delta / 256 \rceil]`$ for $`\lceil \delta / 256 \rceil \le 8192`$, else $`\max(a, b)`$.

`BOBCAT_LOG_ZERO` (`INT64_MIN`) is the exact additive identity. In the standalone boundary fixture (`fa_bits = 20`, `odds_bits = 19`, `looks = 1`, candidates `(0, 0)` and `(-1310720, -1310720)`, `reference_lo = 1310720`, `COMPLETE`), null term $`2^{-20}`$ plus runner-up $`2^{-20}`$ gives $`B = -1245184`$ and $`Q = +1245184`$ (`accepted = 1`, `flags = 63`); raising `odds_bits` to `20` clears `FORNEY_PASS`, and raising `looks` to `2` lifts the NP threshold to `21` bits, clearing `NP_PASS`.

---

## 5. Look Budgets, Workspace Diagnostics & `VTC` Safety (Theorems `42`, `62–64`)

| Decision Path | Minimum Predeclared `looks` |
|---|---|
| Single proposal family + one gate (1-word RS 64 lanes, QR `copies=1..2`, trellis list, 4-pass WAVA, 1 OSD order) | `1` (`2 * L` for $`L`$-look `POLARITY_INVARIANT` short batch) |
| Jointly accepted `words`-codeword `bobcat_rs1b_decode_soft` batch | `words` (`policy.looks >= words`) |
| `bobcat_ldpc_hf_decode` with OSD rescue (`order >= 1`) | `2` (`1` when `order == 0`) |
| VARA HF `eBCH` control (`OSD-2` then `OSD-3`) / bulk IR-HARQ (`rate = q in 0..4`) | `2` (control) / `(k == 128 ? 8 : 4) * (5 - q)` (bulk) |
| BLE Coded PHY (`1 -> 8 -> 16 -> 32` CRC list) / experimental ADS-B | `1` per preselected window and mode |

Every soft and batch decoder stages candidate outputs exclusively inside the caller's 64-byte-aligned disposable workspace:

1. **Mandatory Gate (`BobcatBounds.verified_commit_required`):** Commit helpers require a single-use `VerifiedTicket` issued only when `H0 | NP_PASS | FORNEY_PASS | CHECKS_PASS | TAIL_BOUND` are all set and `TIE` is clear.
2. **Zero Speculative Stores & Workspace Diagnostics (`BobcatBounds.failure_no_store`):** On any status other than `BOBCAT_OK`, caller output buffers, result pointers, and HARQ state remain **byte-for-byte identical**. Post-rejection soft metrics or per-word hard batch failure records are staged inside the workspace footer and queried via `bobcat_workspace_soft_diag` / `bobcat_workspace_hard_diag` (and cleared automatically on every `BOBCAT_OK` decode).
3. **Atomic Batch Commit (`BobcatBounds.batch_commit_atomic`):** Multi-word `rs1b` calls verify all `words` lanes before copying any lane (`report_count >= words` writes strictly the first `words` report records).
