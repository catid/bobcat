# How much evidence does Bobcat need?

A message beats its nearest rival by a factor of more than ten million. Why would a receiver throw it away?

**The comparison left out noise.** Even a receiver listening to an empty channel can find a closest message. To decide whether to deliver it, Bobcat asks how well the readings support that message against *all* the alternatives, including no transmission.

[Work the bits by hand](codec_details.md) · [Equation and API index](math_details.md) · [SIMD guide](simd_details.md) · [Source map](code_math.md) · [Proofs](proofs/bobcat_bounds/README.md)

## 1. What do the readings say?

Take the [M17 example](codec_details.md#1-which-bits-would-you-change). The transmitted word was `00 18 eb`. Slicing each reading at zero gives `00 00 0b`.

There are 19 strong readings of magnitude 8 and five weak readings of magnitude ⅛, in bits of log-likelihood.

A log-likelihood ratio (LLR) compares the two possible wire bits. Write $`\ell_i`$ for the LLR in bits. Its sign picks the favored bit and its magnitude $`m_i`$ measures the cost of disagreeing.

```math
\ell_i=\log_2\frac{P(y_i\mid c_i=0)}{P(y_i\mid c_i=1)},\qquad
h_i=\mathbf{1}\{\ell_i\lt0\},\qquad m_i=\lvert\ell_i\rvert.
```

For a proposed word $`c`$, add the magnitudes where it disagrees with the signs.

```math
D(c)=\sum_{i:\,c_i\ne h_i}m_i.
```

| Word | Differences | Cost in bits | Cost in Q8 |
| --- | --- | ---: | ---: |
| `00 18 eb` | Five weak positions | 0.625 | 160 |
| `00 00 00` | Three strong positions | 24 | 6,144 |

Their difference is 23.375 bits. With equal priors and independent readings under the signal model, the first word is $`2^{23.375}`$ times as likely as the second. Counting just the differences would choose the second word.

<details>
<summary>Why is that the nearest rival?</summary>

The extended Golay code has minimum distance eight. A different word must change at least eight positions of `00 18 eb`.

Even if it changes all five weak positions to agree with the receiver, it must change at least three strong ones. Those cost 24 bits.

The all-zero word attains that bound. The [Turyn calculation](docs/math/03-short-block-and-osd.md#2-how-do-512-triples-cover-all-4096-golay-words) finds the best word and a distinct runner-up without building a table of all 4,096 words.

</details>

## 2. Could these readings be noise?

In the default sign model, condition on the **entire vector of magnitudes**. In noise alone, the nonzero signs must be independent fair coins. With a transmitted word, the agreements are independent given the word and magnitudes, with probability $`1/(1+2^{-m_i})`$.

A sign that agrees with the proposed bit therefore contributes $`g(m_i)`$ bits against noise. A disagreement contributes $`g(m_i)-m_i`$.

```math
g(m)=\log_2\frac{1/(1+2^{-m})}{1/2}
    =1-\log_2(1+2^{-m}).
```

When $`m=0`$, the contribution is zero. As $`m`$ grows, even a perfect match can supply at most **one bit** against a fair coin. Its advantage against a particular wrong bit can be much larger.

For $`M`$ equally likely messages, a particular message starts with weight $`1/M`$. Its log-weight against noise is

```math
A(c)=\sum_i g(m_i)-D(c)-\log_2 M.
```

For the M17 winner, the 19 strong and five weak readings give

```math
A(w)=19g(8)+5g(1/8)-0.625-12\approx6.574.
```

Even an ideal set of 24 signs could give at most $`24-12=12`$ bits. The default noise threshold is **20**.

### What can a known sync pattern add?

Suppose the receiver measured 16 other bits at known positions. After sign alignment to the known sequence, all 16 agree at magnitude 8.

Only one sync pattern was expected, so there is no codebook penalty. The separate reference score is $`R=16g(8)\approx15.910`$ bits.

| Observations used | Winner against noise | One-look threshold | Result |
| --- | ---: | ---: | --- |
| Codeword alone | 6.574 | 20 | Below |
| Codeword and sync | 22.484 | 20 | Pass |
| Same evidence in a search budgeted for eight looks | 22.484 | 23 | Below |

The sync readings help decide whether a transmission occurred. They do not change the 23.375-bit margin between messages. The [receiver example](docs/USAGE.md) shows how to pass them separately.

### Why do eight looks cost three bits?

A **look** is an opportunity to accept. A receiver trying multiple alignments has more chances to find a convincing noise pattern. For $`L`$ looks and `fa_bits` equal to $`F`$, the Neyman–Pearson test in the sign model requires

```math
R_{\rm lo}+A_{\rm lo}(w)\ge F+\lceil\log_2 L\rceil.
```

The subscripts mark lower bounds. Under the model, a union bound limits the probability of accepting noise anywhere in the budget to $`2^{-F}`$.

At 20 bits this is about 0.000000954. It is a bound on **noise-only decisions**, conditional on the assumptions in [Chapter 1](docs/math/01-verification-and-vtc.md).

Trying 4,096 messages within a single Golay comparison already pays the 12-bit prior cost. It does not create 4,096 independent decoder calls. Set `looks` for the actual search and respect the [minimum for the selected profile](docs/USAGE.md).

## 3. Could the answer still be wrong?

Yes. A second test compares the winner with the **sum** of the alternatives. If each of 1,024 other messages has one millionth of the winner's weight, together they cost about ten bits of the margin over a single rival.

For one look, let $`h`$ be the prior log-odds of no transmission versus a signal. Let $`U`$ be an upper log-bound on the combined weight outside the list. In the analytic model the lower bound on posterior log-odds is

```math
Q=A_{\rm lo}(w)-
\log_2\left(
  2^{h-R_{\rm lo}}+
  \sum_{j\ne w}2^{A_{\rm hi}(j)}+
  2^U
\right).
```

The terms inside the logarithm represent noise, the remaining possible listed words and the unseen words. Forney's erasure rule requires $`Q\ge b`$ for `odds_bits` equal to $`b`$. With valid bounds and model, that limits the posterior probability of an alternative to $`1/(1+2^b)`$.

**Back to M17.** With equal prior odds, all 4,095 rivals and the 16 sync readings, the reported lower bound is `1430294 / 65536 ≈ 21.825` bits. It passes the example's six-bit requirement.

With no reference the bound is about 6.574 bits. That still passes six, but fails the noise test.

### What changes in the integer calculation?

A signed byte supplies Q3 units and a signed halfword supplies Q8 units. Bobcat clamps the asymmetric negative limit, applies the configured gain with round-to-nearest-even and keeps normalized Q8 observations. The likelihood calculation uses signed Q16 logarithms.

Adding two positive weights in log coordinates means adding a small correction to the larger logarithm.

```math
\log_2(2^a+2^b)=\max(a,b)+\log_2(1+2^{-\lvert a-b\rvert}).
```

[Two tables](src/generated/logadd.inc) enclose the correction. The verifier rounds conservatively and uses a fixed order.

For the example, summing the real weights directly gives about 21.82517 bits. The integer result is 21.82455 bits.

Multi-look prior shifts, structural exclusions and registration for calibrated decisions are specified in [the verification chapter](docs/math/01-verification-and-vtc.md). A registered cell bounds error over a specified **event** under its calibration assumptions. The analytic formula above concerns an individual observation.

## 4. Where do the alternatives come from?

The receiver can sometimes score a whole codebook. For longer messages it must exploit structure or bound what it has left out.

A more thorough search costs time. A loose bound can make the decoder withhold a correct message.

| Family | What reduces the search? | Limit to remember |
| --- | --- | --- |
| [RS-1B](docs/math/02-rs1b-and-qr-headers.md) | Syndrome equations locate errors. Soft trials erase unreliable bytes or change weak bits. | Algebraic recovery is guaranteed for $`2t+e\le n-k`$ with $`t`$ errors outside $`e`$ erasures. |
| [Short codes](docs/math/03-short-block-and-osd.md) | A Golay search reuses octet scores. A syndrome trellis shares equivalent prefixes. | The exact best score can be tied or too weak. |
| [Ordered statistics](docs/math/03-short-block-and-osd.md#5-which-positions-can-determine-the-whole-word) | Independent pivot columns determine the rest of a codeword. | Order two on 72 pivots covers 2,629 proposals, a fraction of the codebook. |
| [Viterbi and MLSE](docs/math/04-viterbi-wava-and-mlse.md) | Paths reaching the same state share their possible futures. | A bounded list can leave valid alternatives off the list. |
| [Tail biting](docs/math/04-viterbi-wava-and-mlse.md#3-how-does-tail-biting-work-without-a-known-start) | WAVA passes end metrics around the circle. | A reported path must close. Four passes alone do not certify an optimum. |
| [LDPC and HF sessions](docs/math/05-ldpc-and-harq.md) | Local checks exchange reliability. A second search or a retransmission can supply more information. | Messages computed from a reading cannot be counted again as independent evidence. |
| [Product codes](docs/math/07-tpc-and-qr-model2.md) | Each row and column constrains the same bit. A nonzero product difference has at least 36 bits. | A valid line alone says little about the full square. |
| [QR Model 2](docs/math/07-tpc-and-qr-model2.md#7-when-do-the-bytes-become-visible) | Undo the mask and interleaver, then decode each actual RS block. | Individual successes still need a combined error bound. |

## 5. When do bytes reach the application?

A soft decoder reconstructs what the receiver should have observed, in transmission order. That means retaining puncture patterns, bit ordering, masks and any repeated observations.

Checks such as syntax, parity and CRC restrict the possible messages. They do not establish the likelihood on their own.

```text
Q12 samples → quantize ┐
                       ├→ Q8 readings → search → re-encode and check
Q3 or Q8 LLRs ─────────┘                               │
                                                       ▼
Known reference ──────────→ noise test and posterior comparison
Alternatives and bounds ──→              │
                          ┌──────────────┴──────────────┐
                     Rejected                       Accepted
                          │                             │
                 Keep caller outputs             Commit staged data
                 Inspect scratch                 and the report
```

The [shared evaluator](src/verify/posterior.cpp) also serves the standalone `bobcat_verify` function.

For that function `BOBCAT_OK` means evaluation completed. Check `accepted`. A soft decoder returns `BOBCAT_OK` only when it delivers verified output.

A hard decoder has a separate correction contract. It can return a valid word without evidence of a signal. The [opening example](codec_details.md) shows exactly when that distinction matters.

## 6. What has been proved or measured?

The [71 Lean statements](docs/math/06-formal-proofs-map.md) cover specified field operations, decoding arguments, integer bounds and models of output behavior. Each statement has premises. The proofs do not establish that a radio supplies independent signs or that every compiled instruction implements the model.

[Benchmarks](BENCHMARKS.md) report latency, search quality, verified delivery and finite noise trials separately. Use the [equation index](math_details.md) for units and the [implementation guide](code_math.md) to trace a particular path.
