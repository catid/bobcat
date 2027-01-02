# When should a decoder stay silent?

[Bobcat 2.0.0](../../math.md) · [Companion API](../SOFT_DECISION.md) · [Notation and API](../../math_details.md) · [Worked example](../../codec_details.md) · [Next — Reed–Solomon](02-rs1b-and-qr-headers.md)

A receiver has a best word, a runner-up with one millionth of its weight, and a plausible explanation involving noise alone. Is the best word safe to deliver?

## 1. Add the alternatives by hand

Take [this exact verifier test](../../tests/verify/kat.cpp). Set the winner's log-mass to 0 bits, the runner-up's to −20, the known reference evidence to +20 and the prior log-odds of noise to 0.

Both candidates pass re-encoding. The list is complete.

Relative to the winner, the runner-up has weight $`2^{-20}`$. So does noise after crediting the reference.

Together they weigh $`2^{-19}`$. The winner has **19 bits of posterior log-odds**, even though it leads the runner-up by 20.

| `fa_bits` | `odds_bits` | `looks` | Noise test | Posterior test | `accepted` |
| ---: | ---: | ---: | --- | --- | ---: |
| 20 | 19 | 1 | 20 ≥ 20 | 19 ≥ 19 | 1 |
| 20 | 20 | 1 | 20 ≥ 20 | 19 < 20 | 0 |
| 20 | 19 | 2 | 20 < 21 | 19 ≥ 19 | 0 |

All three standalone `bobcat_verify` calls return `BOBCAT_OK`. It means the calculation finished.

Only the first result authorizes using `winner`. A soft **decoder** with a rejected proposal withholds its output and reports failure.

## 2. What numbers enter the calculation?

The companion uses base-two log-likelihood ratios (LLRs). Positive favors wire bit 0, negative favors 1.

Zero contributes no evidence to either. A hard slice based on `ell < 0` breaks a zero tie toward 0.

| Quantity | Representation | Units per bit |
| --- | --- | ---: |
| `bobcat_llr_i8` input | Signed Q3 | 8 |
| `bobcat_llr_i16` input and normalized samples | Signed Q8 | 256 |
| `log_mass_lo`, `log_mass_hi`, `reference_lo`, `omitted_hi`, `log_post_ratio` | Signed Q16 | 65,536 |
| `fa_bits`, `odds_bits`, `pfa_bound_log2` | Whole bits | 1 |

For sample $`x`$, first remove the asymmetric minimum, then scale once. Here $`s`$ is `llr_scale_q16`, from 1 to 262,144, with default 65,536. RNE rounds to nearest with ties to even.

```math
u_8=32\max(x,-127),\qquad u_{16}=\max(x,-32767).
```

```math
\ell=\mathrm{clip}_{[-32767,32767]}
  \left(\mathrm{RNE}\left(\frac{s\,u_{\mathrm{width}}}{65536}\right)\right).
```

[Normalization](../../src/soft_decision/core/metrics.hpp) multiplies unsigned magnitudes in 64 bits and restores the sign. Clamping a minimum or saturating a scaled value sets the clamp indicator.

For one pass, even 65,536 magnitudes of 32,767 sum to 2,147,418,112. The [Lean bound](../../proofs/bobcat_bounds/BobcatBounds/Verify.lean) covers the wider Q16 distance and up to eight visits per coordinate.

### How does the sample quantizer get a log-likelihood?

For unit-amplitude coherent BPSK with samples $`y/4096`$ and positive noise variance $`v/2^{20}`$, the real-valued LLR is $`2(y/4096)/((v/2^{20})\ln 2)`$. Pass `sigma2_q20 = v` and `2N` input bytes for `N` signed 16-bit Q12 samples to [`bobcat_quantize`](../../src/soft_decision/verify/api.cpp).

The `width` argument selects the storage size in bits. The formula uses $`q`$ for the number of stored units per bit of log-likelihood.

| Output | API argument | Formula scale | Minimum output space |
| --- | --- | --- | --- |
| Signed Q3 | `width = 8` | $`q=8`$ | `N` bytes |
| Signed Q8 | `width = 16` | $`q=256`$ | `2N` bytes |

Passing `width = 256` returns `BOBCAT_ERR_INVALID_ARG`. For either valid width the stored value is

```math
x=\mathrm{clip}\left(\mathrm{RNE}
  \left(\frac{512\,y\,q\cdot1549082005}{v\cdot 2^{30}}\right)\right).
```

The [scalar implementation](../../src/soft_decision/verify/kernels/common.hpp) cancels powers of two before the multiply. At `sigma2_q20 = 524288` the [test vector](../../tests/verify/kat.cpp) is

| Q12 sample | 0 | 256 | 4,096 | −4,096 | 32,767 | −32,768 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Q3 output | 0 | 3 | 46 | −46 | 127 | −127 |
| Q8 output | 0 | 92 | 1,477 | −1,477 | 11,818 | −11,819 |

The minimum Q12 **amplitude** is valid. The symmetric input clamp applies to **LLRs**.

### How does camera stacking affect the scale?

For 1–65,536 coordinates, `bobcat_llr_accumulate` adds $`w\max(-127,f_i)`$ to each signed 16-bit accumulator, saturating to ±32,767. The unsigned 16-bit weight applies to the frame. A nonzero glare byte suppresses that contribution.

Let $`M`$ be the largest magnitude after clamping −32,768 to −32,767. `bobcat_llr_finalize_i8` copies values when $`M\le127`$. Otherwise it restores signs after rounding the scaled magnitudes with

```math
\mu=\left\lfloor\frac{127\cdot 2^{15}+\lfloor M/2\rfloor}{M}\right\rfloor,\qquad
r_i=\left\lfloor\frac{\lvert a_i\rvert\mu+2^{14}}{2^{15}}\right\rfloor.
```

This conversion uses half-up magnitude rounding. It cannot undo saturation. Calibrate the combined observations on the scale you actually feed to the decoder.

## 3. How much evidence does a sign supply?

Write $`m_i=\lvert\ell_i\rvert/256`$ in bits. Under `BOBCAT_MODEL_SIGN`, condition on the **entire** magnitude vector.

Under the null hypothesis $`H_0`$ (noise), the nonzero signs must be mutually independent fair coins. A shared random sign can be individually fair at every position and still violate this assumption.

For a transmitted word $`c`$ under $`H_1`$, model independent agreements given the word and magnitudes. The probabilities of agreement and disagreement are proportional to $`1`$ and $`2^{-m_i}`$. Dividing by the fair-coin probability gives the contribution

```math
a_i(c_i)=1-\log_2(1+2^{-m_i})
          -m_i\,\mathbf{1}\{\mathrm{hard}(\ell_i)\ne c_i\}.
```

At zero this is zero. A strong match approaches **one bit** against noise. A strong mismatch costs almost the full magnitude.

This explains why a word can beat a rival by dozens of bits and still fail the noise test.

For $`M`$ equiprobable messages, score the candidate codeword in transmission order. Let $`A(c)`$ include its prior.

Sign-align each independently observed reference against the known sequence, so agreement is positive. The reference has just one possible template.

```math
A(c)=\sum_i a_i(c_i)-\log_2 M,\qquad R=\sum_{i\in\mathrm{ref}}a_i(0).
```

Data and reference samples must be disjoint. Do not reuse a sync observation or count a CRC twice.

A check already built into the codebook changes the prior once. Passing that check supplies no additional independent likelihood.

### How many reference signs are enough?

A normal M17 word can supply at most $`24-12=12`$ bits on its own. `fa_bits` starts at 20. Even perfect ranking cannot make up that shortfall.

There is no fixed sufficient sync length independent of signal quality.

- For a requested `BOBCAT_CHECK_SYNC`, supply genuine nonzero post-scale evidence with a nonnegative lower reference score. Profiles can require more.
- Both POCSAG profiles inspect the first 32 reference samples. At least one must be nonzero and at most two may be negative.
- The optional [distance bound for OSD](03-short-block-and-osd.md) needs at least 32 nonzero samples after scaling.

The reference span limit is 65,536 samples. [Reference scoring](../../src/soft_decision/verify/posterior.cpp) streams 256 samples at a time.

A standalone verifier receives a bound and check flags from its caller. It has no raw reference to inspect.

## 4. How do several chances to accept affect the noise test?

Let $`F`$ be `fa_bits` (20–60), $`L`$ the effective `looks` (1–1,048,576), and $`J=\lceil\log_2 L\rceil`$. In bits, the Neyman–Pearson test is

```math
E\ge F+J,\qquad
E=\begin{cases}
R_{\rm lo}+A_{\rm lo}(w)\quad\text{sign model},\\
R_{\rm lo}\quad\text{reference model}.
\end{cases}
```

`BOBCAT_MODEL_REFERENCE` requires a matching calibrated cell. Its noise test rests on independent reference evidence. The option alone cannot validate biased or correlated receiver data.

### Why does the bound hold even if the search prunes candidates?

Fix the codebook and the observation model before looking at the data. For any selected winner $`w`$, its weighted likelihood ratio is at most the full mixture

```math
2^{R_{\rm lo}+A_{\rm lo}(w)}
\le \sum_{c\in\mathcal C}\frac{1}{M}
   \frac{P_1(y_{\rm ref},y_{\rm data}\mid c,\mathbf m)}
        {P_0(y_{\rm ref},y_{\rm data}\mid\mathbf m)}.
```

The mixture has null expectation at most one under the stated model. Markov's inequality bounds a single opportunity by $`2^{-(F+J)}`$. A union bound over the opportunities gives

```math
P_0(\text{any acceptance})\le L\,2^{-(F+J)}\le 2^{-F}.
```

The looks can be dependent. The assumptions **within** a look still matter.

The default bound of about 0.000000954 concerns pure noise under this model. It does not bound every wrong delivery when a signal is present.

An RS batch needs at least one look per word, even though each soft word can try many hypotheses. Short codes take the larger of the declared count and the number of alignments times the polarity count. This includes a single word with two polarities. See [the policy table](../SOFT_DECISION.md) for LDPC, HF sessions and QR symbols.

## 5. When is erasure cheaper than choosing?

Let $`h`$ be `log_h0_h1_q16` divided by 65,536 (0–32), $`b`$ be `odds_bits` (0–30), and $`U`$ an upper log-bound on the total prior-weighted mass outside the retained list. Let $`\Delta`$ be the shift for competing alignments, zero for a single fixed orientation. In bits the log-weight of all alternatives is

```math
B=\log_2\left(2^{h+\Delta-R_{\rm lo}}+
      \sum_{j\ne w,\;\mathrm{possible}}2^{A_{\rm hi}(j)}+2^U\right).
```

Forney's erasure decision requires $`Q=A_{\rm lo}(w)-B\ge b`$. With valid bounds and model, the alternative posterior probability is at most $`1/(1+2^b)`$ on acceptance. Increasing `odds_bits` can turn a plausible decode into an erasure without changing the winner.

For short codes with $`N`$ alignments (one for a direct call), the null shift $`\Delta`$ is $`\log_2 N`$, rounded upward in Q16. If both polarities are searched on a code whose complements are **not** already in its codebook, use $`\log_2(2N)`$. This prior adjustment is separate from the whole-bit noise penalty.

### What belongs in a standalone candidate list?

[`evaluate_candidates`](../../src/soft_decision/verify/posterior.cpp) reads 1–64 entries. Supply indices `0..count−1` in order. Both lower and upper log-mass sequences must be nonincreasing.

Each interval must be ordered, with finite endpoints in ±2⁴⁵ Q16 units. The same finite range applies to the reference and finite tail.

1. The first candidate passing all required checks, including `BOBCAT_CHECK_REENCODE`, with no failed check is the provisional winner. Failed checks must have been performed.
2. A later admissible upper bound reaching the winner's lower bound sets `BOBCAT_V_TIE`. A tie blocks delivery even if a deterministic ordering picked a winner. The same veto applies when the supplied evidence already carries `BOBCAT_V_TIE`.
3. Failed syndrome, CRC, parity, syntax, session or re-encoding checks exclude a rival from the sum. Failing just sync or track keeps its weight in the denominator.
4. In analytic mode supply a finite `omitted_hi` unless the list is complete. With `BOBCAT_LOG_ZERO` and no `BOBCAT_V_COMPLETE`, the verifier withholds tail coverage. It cannot infer completeness from the list length.

### Why does addition order matter in fixed point?

For Q16 log-masses $`a,b`$, add to their maximum a correction depending on $`d=\lvert a-b\rvert`$. [The tables](../../src/soft_decision/generated/logadd.inc) enclose

```math
f(j)=65536\log_2(1+2^{-j/256}),\qquad 0\le j\le8192.
```

| Fold | Table index | Correction | Beyond the table |
| --- | --- | --- | ---: |
| Upper | $`\lfloor d/256\rfloor`$ | Ceiling entry | 1 |
| Lower | $`\lceil d/256\rceil`$ | Floor entry | 0 |

`BOBCAT_LOG_ZERO` represents zero weight. The upper fold is conservative but can decrease across a bin boundary as an input rises. It is also nonassociative.

The analytic verifier starts with the null term, adds surviving rivals by increasing index and adds the omitted bound last.

In the opening test the result is `19 × 65536 = 1245184`. Add one more unlisted alternative of weight $`2^{-20}`$ and the reported lower bound falls to `1206847`. A 19-bit policy now rejects.

## 6. What does calibration certify?

`BOBCAT_TAIL_CELL` uses an empirical bound for a specific decision event. It is available only inside matching codec paths. Standalone verification and short batches with more than one alignment reject it with `BOBCAT_ERR_CALIBRATION`.

The [holdout data](../../data/calibration.json) record **161 cells and 678,000,000 signal trials**. Of those cells, 146 use the sign model and 15 use the reference model. [The generator](../../tools/gen_cells.py) computes outward Clopper–Pearson intervals with familywise error budget 0.001 split across two sides per cell.

[Lookup](../../src/soft_decision/verify/calibration.cpp) matches the nonzero ID, decoder specification, model, thresholds, look count and scale interval. `es_n0_q20` must be nonzero and reach the cell's floor. An ID from a similar codec is insufficient.

### Which event and which odds does the table bound?

Event $`T`$ needs passed checks, a passed noise test with the registered excess, no tie, enough candidates and enough reference observations. With surviving rivals, the listed-only log-odds must reach $`b+1`$. The decoder supplies no analytic completeness claim or finite omitted term in this mode.

Let $`l`$ lower-bound $`P(T\mid H_1)`$ and $`u`$ upper-bound $`P(\text{wrong}\mid T,H_1)`$ including omitted and listed losses. The calibrated log-odds bound is

```math
Q_{\rm cell}=\log_2\frac{(1-u)l}{ul+2^{h-F}}.
```

For Q48 integers $`l_q,u_q`$, the numerator becomes $`(2^{48}-u_q)l_q`$. The denominator is $`u_q l_q`$ plus an upper bound on $`2^{96+h-F}`$ built with upward-rounded Q60 factors. The pass test compares that denominator with the numerator shifted right by $`b`$ in 128-bit arithmetic.

`decision_cell_posterior` in [Verify.lean](../../proofs/bobcat_bounds/BobcatBounds/Verify.lean) covers the rational inequality, fractional factors and integer decision under stated premises. It does not establish that a given receiver matches the holdout distribution.

## 7. Which bytes can change?

A [verification ticket](../../src/soft_decision/core/commit.cpp) binds the staged storage, length, profile, generation and winner. It requires acceptance, a valid winner, finite reported odds, the `H0`, `NP_PASS`, `FORNEY_PASS`, `CHECKS_PASS` and `TAIL_BOUND` flags and no tie. A successful soft commit consumes the ticket.

The decoder publishes the staged bytes and report only on success. RS batches validate every word first. [QR Model 2](07-tpc-and-qr-model2.md) also checks the combined bound.

[HF combining](05-ldpc-and-harq.md) is an explicit state update, separate from decoding.

A rejection can leave diagnostics in scratch. Read them before reusing the workspace. Early argument errors can leave a stale diagnostic intact.

Hard decoders return `bobcat_hard_result_t` with correction information and no posterior claim.

[Implementation map](../../code_math.md) · [Proof scope](06-formal-proofs-map.md) · [Next — Reed–Solomon](02-rs1b-and-qr-headers.md)
