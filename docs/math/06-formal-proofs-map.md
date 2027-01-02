# Which claims can I check in Lean?

[Bobcat 2.0.0](../../math.md) · [Companion API](../SOFT_DECISION.md) · [LDPC and HARQ](05-ldpc-and-harq.md) · [Next — TPC and QR](07-tpc-and-qr-model2.md) · [All 95 statements and proofs](../../proofs/bobcat_bounds/README.md)

A hard M17 decoder can correct any three errors. In the [worked example](../../codec_details.md), it changes three bits and delivers the wrong message. Is that a contradiction?

**Count from the word that was sent.** The observation differs from the sent word in five places. It lies within three bits of a *different* legal word.

The hypothesis in [`golay_bdd_exact`](../../proofs/bobcat_bounds/Challenge.lean#L322) fails for the sent word.

Lean checks 95 statements across eleven proof modules. Each applies to the definitions and premises in [Challenge.lean](../../proofs/bobcat_bounds/Challenge.lean). The [proof README](../../proofs/bobcat_bounds/README.md) links each statement to the corresponding theorem and gives the commands for replaying them.

## 1. Where should I start?

| Engineering question | Proof module and IDs | Implementation guide |
| --- | --- | --- |
| Can I change the byte representation and preserve products? | [GF8](../../proofs/bobcat_bounds/BobcatBounds/GF8.lean) 01–08 | [Field maps](../../simd_details.md) |
| When is error and erasure recovery unique? | [CyclicRS](../../proofs/bobcat_bounds/BobcatBounds/CyclicRS.lean) 09–18 | [RS-1B](02-rs1b-and-qr-headers.md) |
| Does the Turyn search miss any message? | [Golay](../../proofs/bobcat_bounds/BobcatBounds/Golay.lean) 19–24 | [Short codes](03-short-block-and-osd.md) |
| Can the CRC identify every triple of errors? | [ADSB](../../proofs/bobcat_bounds/BobcatBounds/ADSB.lean) 25–30 | [Mode S](05-ldpc-and-harq.md) |
| Which assumptions justify a decision? | [Verify](../../proofs/bobcat_bounds/BobcatBounds/Verify.lean) 31–42 | [Verification](01-verification-and-vtc.md) |
| When do the pivots prove optimality? | [OSD](../../proofs/bobcat_bounds/BobcatBounds/OSD.lean) 43–48, 65 | [OSD](03-short-block-and-osd.md) |
| How can a tied circular path be recognized? | [Trellis](../../proofs/bobcat_bounds/BobcatBounds/Trellis.lean) 49–53, 66 | [WAVA](04-viterbi-wava-and-mlse.md) |
| Can repeated readings be combined exactly? | [HF](../../proofs/bobcat_bounds/BobcatBounds/HF.lean) 54–61 | [HARQ](05-ldpc-and-harq.md) |
| When may the receiver write data or an ACK? | [Commit](../../proofs/bobcat_bounds/BobcatBounds/Commit.lean) 62–64 | [Output contract](../SOFT_DECISION.md) |
| What does product distance imply? How do QR blocks interleave? | [TPC](../../proofs/bobcat_bounds/BobcatBounds/TPC.lean) 67–71 | [TPC and QR](07-tpc-and-qr-model2.md) |
| How do dispatch, workspace limits, cyclic parity, fixed-point tables and whitening work? | [Unified](../../proofs/bobcat_bounds/BobcatBounds/Unified.lean) 72–95 | [Model and scope](../../proofs/bobcat_bounds/README.md#which-unified-codec-properties-are-checked) |

Statement 72 relates `wireFamily` and `wireRegion` **inside the Lean model**. For example, `(700,250)` belongs to model region 5, but fails `3k ≤ n` and takes Rates in [C++](../../src/fec/detail/fec_wire_v2.hpp). At `(4096,256)` the compiled family is Trellis. Statements 76–77 bound the model’s `scratchRequest`. Use [`bobcat_scratch_bytes`](../../src/fec/api.cpp) for actual storage and the [dispatch table](../DISPATCH_TABLE.md) for the compiled cases.

The [audit](../../proofs/bobcat_bounds/AxiomAudit.lean) also checks 61 concrete witnesses. They instantiate selected propositions and contribute no additional public theorems.

## 2. What does a decoding theorem establish?

### Reed–Solomon

Statement 17 starts with a codeword, errors and specified erasures. Its guarantee needs $`2t+e\le n-k`$, where $`t`$ counts unknown errors **outside** the $`e`$ erased positions. A syndrome of zero outside this radius gives no guarantee about the sent message.

Statement 13 tracks the common nonzero scale in the inversion-free recurrence. Its 49-byte packing result has extra bounds. There are at most 32 parity coefficients and the unknown-error locator has degree at most 16 before multiplication by the erasure locator.

Statement 18 specializes transport to polynomial fields `0x187` and `0x11d` with steps 11 and 146. Copying step 11 unchanged across the field map would give different roots.

### Golay and Mode S

Statement 23 minimizes the signed-reading disagreement cost for M17. It also characterizes cost ties.

It does not test for a signal. That question uses the likelihood model in statements 31–41.

Statement 28 exhibits a Mode S word with support `0, 1, 34, 57, 81, 107`. Split the positions into two triples.

An observation with ones on just the first triple is distance three from both zero and the weight-six word. Statement 30 proves that no single-word hard decoder can recover every such case.

Statement 48 proves independence of contiguous Mode S erasure columns through length 24. The [experimental receiver](../../src/soft_decision/wireless/engine.cpp) accepts declared bursts through **16**. It also needs at least eight residual check dimensions.

### Ordered statistics and trellises

Statement 46 uses the sum of the weakest $`q+1`$ pivot magnitudes. A word outside a complete order-$`q`$ search must pay at least that much.

A visited minimum at or below that bound is globally optimal. The [OSD decoder](../../src/soft_decision/osd/engine.cpp#L1502) requires a strict inequality and no visited tie to certify uniqueness before exhausting the search.

Statement 65 concerns an upper bound on the **mass** of unvisited alternatives. That is a different question.

Statement 49 distinguishes two counts for the syndrome-cut trellises. The executed branch count includes the emitted bit. The inclusive rank sum uses a different cut.

| Code | Executed branches | Inclusive rank sum |
| --- | ---: | ---: |
| POCSAG32 | 21,756 | 14,972 |
| BT15 | 316 | 220 |

Statement 51 covers the constant-offset shortcut for WAVA. Statement 52 separates an equal-cost path from a cheaper path that invalidates the proposed optimum.

Statement 66 gives a sufficient test for unique circular optimality using second-path gaps. A closed trace alone is weaker.

## 3. What connects an integer score to a probability?

A comparison near a threshold depends on the direction of every rounding step. For example, if the decoder underestimates the sum of rival weights it may overstate the winner's odds. Statements 32–35 address table entries, repeated sums, monotonicity and omitted mass.

### How can Lean check log sums with rational arithmetic?

Write the Q16 integer as $`q=65536k+r`$, with $`0\le r\lt65536`$. For each set bit of $`r`$, take the corresponding Q60 factor $`R_b`$ from `kQ16DyadicRootQ60`. For every other bit take $`2^{60}`$.

```math
M(r)=\prod_{b=0}^{15}
\begin{cases}
R_b\quad\text{if bit } b \text{ is set},\\
2^{60}\quad\text{otherwise},
\end{cases}
\qquad
S(q)=2^k\frac{M(r)}{2^{960}}.
```

The numerator and denominator are positive integers after moving any negative power of two to the denominator. [`validQ16RatLogAddScale_canonical`](../../proofs/bobcat_bounds/BobcatBounds/Verify.lean#L3300) supplies an explicit scale satisfying the fold premises. Statement 32 separately uses integer power inequalities to enclose log addition at all 8,193 table positions and beyond the tabulated range.

Statement 38 assumes a specified joint distribution of noise signs. Statement 39 combines the per-look bounds without requiring the looks to be independent.

These are separate conditions. Correlated noise within one observation vector can violate the first even when the number of looks is correct.

Statement 41 assumes bounds on signal and noise masses in a decision cell. It covers the rational-prior inequality and integer test with fractional log priors. Qualifying a receiver for that cell requires evidence about the receiver.

## 4. Which details of the radio and image decoders are covered?

| Result | Scope of the proof | Check separately |
| --- | --- | --- |
| Systematic LDPC, 54 | The generator spans the check kernel given inverse and permutation premises, with concrete TC128 identities | Rank and wiring for the other native graphs |
| Layered min-sum, 55 | Bounded messages and totals under degree constraints | Convergence and accepted frame rate |
| HF, 56–61 | Tone transform, parity uniqueness, five lifts, slices, exact sums and replay behavior | Demodulator calibration and the identity of the received frame |
| Product codes, 67–68 | Algebraic two-error locator and distance **at least** 36 for the two products | Attainment of 36 and the behavior of an iterative decoder |
| Soft TPC, 69–70 | Four-bit Gray walk, bounds for modeled feedback, distance-shell enclosure and decision implications | The precise Q5 schedule, binary-rank constants and optimized two-dimensional bound |
| QR, 71 | Two-sided byte interleaving and all-or-nothing block commit under the model's checks | Module placement, masking, automatic header recovery and the C++ joint posterior calculation |

### Why can dual reweighting bound an LDPC rival?

For reference word $`\hat c`$ and rival $`c'`$, let $`d=c'\oplus\hat c`$. Model a fixed cost $`F`$ and two residual costs per bit. The potential starts at the exact disagreement.

```math
\Phi(d)=F+\sum_{j:d_j=0}\mathrm{err}_j+
            \sum_{j:d_j=1}\mathrm{clean}_j.
```

Under the parity and budget premises, the [auxiliary bound](../../proofs/bobcat_bounds/BobcatBounds/HF.lean#L1156) allows cost to move into the fixed part without increasing the potential above the rival's actual cost. It covers combined checks and the constraints on shortened bits. A higher certified fixed cost reduces the maximum possible rival likelihood.

## 5. What protects the caller's memory?

Statements 42, 62 and 63 model ticket issuance, matching the staged result and consuming the ticket. A failed batch leaves the protected caller values intact. Scratch is disposable.

Statement 61 treats a validated combine as its own operation.

Statement 64 assumes the trusted reference for the session and sequence really is the sender's payload. Under that premise the modeled ACK can only follow a matching verified decode. The theorem cannot establish the authenticity of an arbitrary caller buffer.

## 6. How do the proofs meet the implementation?

[Source checks](../../scripts/verify_perf_gates.py) compare the log-add entries in [Fixtures.lean](../../proofs/bobcat_bounds/BobcatBounds/Fixtures.lean) with [the generated table](../../src/soft_decision/generated/logadd.inc). They also compare all 65 QRN scale entries in [Defs.lean](../../proofs/bobcat_bounds/BobcatBounds/Defs.lean) with [the HF engine](../../src/soft_decision/vara_hf/engine.cpp).

Run from the repository root after building the library.

```sh
python3 -B scripts/verify_perf_gates.py --check-source . --build-dir build
ctest --test-dir build --output-on-failure
```

The [C99 interface test](../../tests/test_c99_abi.c), [cross-ISA tests](../../tests/test_cross_isa.cpp) and [ISA audit](../../scripts/audit_isa.py) exercise different properties. Lean does not translate or verify the compiled C++ and SIMD instructions.

[Build and replay the proofs](../../proofs/bobcat_bounds/README.md) · [Continue to TPC and QR](07-tpc-and-qr-model2.md)
