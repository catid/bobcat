# General bit FEC and list search

[Overview](../../math.md) · [API](../USAGE.md) · [Scratch layouts](../../code_math.md#bit-fec-scratch-layout) · [SIMD](../../simd_details.md#bit-fec-kernels) · [product codes and QR](07-tpc-and-qr-model2.md)

This chapter follows the 23-export `libbobcat` in Bobcat 1.0.0. The transmitter knows $`(n,k)`$ and the message. The receiver additionally knows a channel observation, optional message constraints and a rule for accepting a complete candidate.

## Likelihood and quantization

Assume the channel measurements are conditionally independent given the transmitted bits. For a fixed observation let $`L_i`$ be the natural log of the likelihood for zero divided by the likelihood for one. Let $`h_i=\mathbf1[L_i\lt0]`$. The log-likelihood lost when selecting $`c`$ instead of the best unconstrained word is

```math
\log\frac{p(y\mid h)}{p(y\mid c)}
=\sum_i\log\frac{p(y_i\mid h_i)}{p(y_i\mid c_i)}
=\sum_{i:h_i\ne c_i}\lvert L_i\rvert .
```

The [API](../../include/bobcat/bobcat.h#L19-L36) takes Q4 signed bytes $`q_i`$ in units of 1/8 nat. Use nearest rounding and symmetric clipping, treating −128 as −127. The [hard entry](../../src/fec/api.cpp#L872-L879) supplies ±32 for an ordinary single block. Equal strengths reduce the criterion to Hamming distance. For optical `2×2` sensor quads ($`4 \le m \le 224`$, $`m \equiv 0 \pmod 4`$), `bobcat_glare_filter_quads224_q4` estimates a local halo pedestal and semi-IQR contrast scale from signed 16-bit Q3 samples (zeroing positions flagged in the optional LSB-first packed saturation mask `sat_lsb`, with cyclic partial-tile padding) and rounds symmetrically to signed Q4 readings.

For two fixed words $`c,d`$, subtract their log-likelihoods before taking absolute values. The difference is $`\sum_i(d_i-c_i)L_i`$. Write $`L_{\max}=127/8`$. The triangle inequality gives

```math
\left|\sum_i(d_i-c_i)(L_i-q_i/8)\right|
\le \frac{d_H(c,d)}{16}
+\sum_{i:c_i\ne d_i}\max(0,\lvert L_i\rvert-L_{\max}).
```

A strict lead greater than this bound survives input quantization. The bound says nothing about a candidate discarded by a search limit. Subsequent normalization, scaling and clipping can change a metric again.

## Frame selection

| Dimensions in bits | Transmitted code |
| --- | --- |
| `k = n`, `k = 1` or `k = n − 1` at any length | Identity, repetition or single parity. Single parity uses short search through 32 bits and Wagner search above 32. |
| Other shapes through 96 | Algebraically generated extended BCH or a small simplex, balanced-check or systematic construction |
| 97–640 | Tail-biting convolutional code with memory 7, 9, 10, 11 or 12 |
| 641–2,048 with `k ≤ 256` and `3k ≤ n` | Memory-12 extended tail-biting code with four or eight outputs per step |
| 2,049–65,536 with `2 ≤ k ≤ 160` and `10k < n` | Folded linear code through 16 message bits, then a terminated memory-10 trellis |
| Mid-block routes and fixed profiles | Lift-32 low rate, shortened half rate, high rate or fixed short parity. 2,048/1,024 uses lift 64. |
| Remaining `ldpc::tight` shapes | Polynomial checks including BCH, or 16-layer high-rate QC-LDPC |
| Other 641–65,536 | Lifted QC-LDPC including five-hub girth-eight graphs, native nine-hub half rate and multi-rate graphs, with partitioning as fallback |

Read the rows in order. Native nine-hub half-rate frames never satisfy `ldpc::tight`. The [block selection rules](../../CODE_MANIFEST.md#block-selection) give the exceptions and exact high-rate tests.

## Constructing the short code

For $`2\le k\lt n\le96`$, let $`p=n-k`$. Both endpoints must agree on the wire fingerprint. Rebuild cached plans when switching builds. The [generator](../../src/fec/fec_short_wire.hpp) uses systematic coordinates in wire order for the following families, after handling single parity.

- For two bits at length 4 or at least 7, and three bits at length at least 8, repeat the nonzero generator columns in order. At length 4 the two rows have supports {0, 2} and {1, 2, 3}. The nonzero weights are 2, 3 and 3.
- With two through six check bits and length at least two to the power of the check count, distribute check columns evenly over all nonzero syndromes. Reserve one copy of the identity for the check positions. This minimizes the number of equal column pairs.
- For selected dimensions through length 32, the [selector and parity rows](../../src/fec/api.cpp) use 854 bytes plus 128 bytes of binary BCH check columns. Each nonzero entry selects the first k rows of a systematic parent and the low p parity columns. Removing information rows and their coordinates shortens the parent. Removing parity coordinates punctures it.

### BCH construction for the remaining dimensions

| Length | Field degree | Primitive polynomial mask |
| --- | ---: | --- |
| Through 8 | 3 | `0x0b` |
| 9–16 | 4 | `0x13` |
| 17–32 | 5 | `0x25` |
| 33–64 | 6 | `0x43` |
| 65–96 | 7 | `0x83` |

Let $`d`$ be the field degree above. Unless $`p=d`$ and $`n\lt 2^d`$ (an exact Hamming boundary such as $`(7,4)`$ or $`(15,11)`$), start with an all-ones parity row. Let $`a`$ be the field generator of order $`Q=2^d-1`$. Visit odd exponents $`e=1,3,5,\ldots,Q-2`$ in order, skipping any exponent already visited by repeated doubling modulo $`Q`$.

For each new orbit, expand the field entries $`a^{ej}`$ on the ordinary retained columns $`0\le j\lt\min(n,Q)`$. The extension column, if present, has zero in these power rows.

For an orbit of size $`c`$, try binary coordinates 0 through $`c-1`$ in order, starting at the low bit. Reduce each row against the independent rows in discovery order. The rightmost nonzero coordinate of each surviving row becomes its pivot.

It stops at rank $`p`$. If necessary it tries unit rows in increasing column order. These span the entire binary space. When included, the overall parity constraint persists under row operations.

Read nonpivot columns in ascending order, then the chosen pivot columns in descending column order. In these coordinates the matrix is $`H=[A\ I_p]`$. For a column message $`u`$,

```math
H\begin{pmatrix}u\\z\end{pmatrix}=Au+z=0
\quad\Longrightarrow\quad z=Au .
```

Thus XORing the precomputed contributions of set information bits generates all check bits. The coordinate permutation followed by the local stride puts each bit on the wire. The construction gives dimension $`k`$ without promising a particular designed distance for every truncation.

The [polynomial implementation](../../src/fec/fec_short_wire.hpp) handles the BCH case from nine bits up. It combines complete cyclotomic cosets into a generator polynomial, computes remainders of monomials and uses elimination for residual constraints. This avoids a table of generator matrices for every shape.

### Recovering a short word

Split $`u`$ into pinned and free positions. The fixed contribution $`A_Pu_P`$ shifts the parity observations by a known XOR, implemented by reversing the corresponding signs. The remaining decoder handles a linear code in the free positions. It restores the fixed bits before calling the verifier.

Through 32 bits, [exact ML](../../src/fec/detail/fec_short32_ml.inl) can use a four-octad Walsh trellis at (32, 16) with up to three pins. The general route scores the entire codebook with up to eight free bits. Above eight, a reliable independent basis provides a lower bound for every extension of a flip set. The decoder prunes an extension when the accumulated cost cannot improve the first word.

For $`33\le n\le 96`$, the [clean shortcut](../../src/fec/detail/fec_ebch_bma.inl#L1938-L1999) checks parity and requires unambiguous observations. With no free positions only the pinned message remains. For non-greedy calls the [specialized searches](../../src/fec/detail/fec_short_fast.inl) include a locator for 7, 13, 19 or 25 checks through length 64 and 8, 15, 22 or 29 checks above 64, plus an unmasked Walsh search at (96, 11). In the general search with at most 13 free positions a [Gray traversal](../../src/fec/detail/fec_ebch_bma.inl#L1889-L1933) changes one generator row per step, scoring the whole free codebook.

Otherwise the decoder picks reliable independent coordinates and expresses the rest as XORs of that basis. Suppose a tentative word has projected residual $`t`$ on $`s`$ extra coordinates. If changing basis position $`i`$ changes the projection by $`a_i`$, two partial choices $`I,J`$ satisfy this projection exactly when

```math
\bigoplus_{i\in I}a_i=t\oplus\bigoplus_{j\in J}a_j .
```

Box-and-Match indexes one side by that label and probes with the other. Two pairs can cover four changes. A projected match still needs full scoring. The [bounded implementation](../../src/fec/detail/fec_ebch_bma.inl) uses up to 11 label bits (`2,048` buckets) on the initial basis and ten on perturbed bases. The pool holds 1,816 entries if $`k_{\rm free}+p\le64`$ and 1,760 otherwise. The [pass schedule](../../src/fec/detail/fec_tu_body.inl) combines ordered statistics with Box-and-Match inside 32 KiB. Through length 64, DEEP can use the initial basis and seven perturbations with 72 list slots. Above 64 it can use nine perturbations with 64 slots. The callback budget remains at most 64.

For a single proposal, let $`b`$ be the initial discrepancy on the pivot coordinates alone and $`d_1\le d_2\le\cdots`$ the nonnegative costs of reversing its independent positions. After all choices through order $`r`$ have been scored, every unseen word reverses at least $`r+1`$ such positions. Its discrepancy is at least

```math
b+\sum_{j=1}^{r+1}d_j.
```

Use this bound on the initial unperturbed basis after order one or two. A unique minimum strictly below the bound is optimal for the quantized observations. Ties continue through the list search. The third order starts with a prefix of 18 or 24 slots; when the four cheapest pivot changes exceed the incumbent, every remaining triple contains a pivot beyond the prefix, and checking up to 256 qualifying triples on a single 64-bit parity word certifies optimality without changing the fallback list order.

## Tail biting

For lengths 97–640 the [memory selector](../../src/fec/detail/fec_tbcc_wire.hpp) first tests the redundancy `p = n − k`. It starts at 9 if `p ≤ 40`. Otherwise it uses 7 through length 112, 9 through 160, 10 through 256 when `3k ≤ n` or `3k ≥ 2n`, 11 for the other lengths through 384 and 12 above that. The anchored construction forces memory 12 for `p ≤ 24` or `n ≤ 160 and p ≤ 32`, and if the initial rank solve fails.

At each step the encoder shifts in one bit and takes binary inner products with generator masks. It starts from the last register contents so the path closes. A puncture accumulator and a coprime stride distribute the transmitted outputs. For low rates the wire repeats a prefix. The receiver solves linear equations for the entering state and checks closure, the extra legs and the outer constraints. The [soft decoder](../../src/fec/detail/fec_tbcc.inl) can rank circular paths using bidirectional wrap-around Viterbi search (WAVA). The high-rate parity-list branch instead solves for a reliable basis and tries ordered-statistics decoding (OSD).

When the [short trellis wire](../../src/fec/detail/fec_tbcc_wire.hpp) repeats at $`n \ge 224`$, the [branch metric](../../src/fec/detail/fec_tbcc.inl) accumulates the signed readings for each position before clipping. If the peak magnitude $`P`$ exceeds 61, a sum $`x`$ contributes the scaled value

```math
\mathrm{sgn}(x)\left\lfloor\frac{61\lvert x\rvert+\lfloor P/2\rfloor}{P}\right\rfloor .
```

The common scale preserves the sign symmetry of the quantizer and keeps branch costs bounded.

At lengths 641 through 2,048, the [extended trellis](../../src/fec/internal.hpp) requires both $`k \le 256`$ and $`3k \le n`$. Its memory-12 encoder uses four outputs per step or eight when the frame exceeds four times the number of steps, including outer check bits. Each half of the eight-output branch label addresses a 16-entry metric table. The small decoder traces one window at a time, replaying the 32-step circular warm prefix first and then evaluating endpoints across odd circular cuts while preserving each lower effort's proposal prefix.

## Folding long frames

For $`n \gt 2048`$, $`2 \le k \le 160`$ and $`10k \lt n`$, the [encoder](../../src/fec/detail/fec_rate_wire.hpp) cycles through nonzero columns up to ten payload bits and starts a 1,024-bit period with identity columns from eleven through sixteen, scored by Walsh correlation over folded observations. From 17 through 160 bits it appends six check bits through dimension 48 and eight thereafter, followed by ten zero-flush steps emitting eight bits per step.

Let $`L=8(k+r+10)`$ for the trellis with $`r`$ checks. When $`L\lt n\lt 2L-80`$, the partial second copy groups bits by output leg. The [receiver](../../src/fec/detail/fec_rate_decode.inl) adds each received copy to its original coordinate. Other lengths repeat the period in order.

The full backward pass stores each state's winning successor and merge excess directly. The 32 KiB pass stores 1-bit decisions across at most 168 steps (`21,504` bytes) and reuses the metric buffers for unsigned 16-bit branch-pair weights (bounded by $`2 \times 249 \times 127 = 63246`$) and a 256-entry cache (`31,972` bytes total). Following both children along stored decisions until they merge during the ten forced zeros recovers the exact merge excess, so both memory modes visit and rank the same prefixes.

## Shortened graphs and erasures

At 1,024/552 the lift has 35 positions per column. The 16 data columns contain 560 coordinates. Fix the eight unused data positions to zero and distribute the 472 transmitted parity bits over the 560 parity coordinates. The last two columns are auxiliary variables. Byte permutation scatters adjacent transmitted erasures across the graph.

For a binary parity matrix $`H`$, split the variables into observed positions $`O`$ and unknown positions $`U`$. The receiver solves $`H_U x_U=H_O x_O`$ over the binary field, including the punctures in $`U`$. Elimination keeps only the upper triangle in 64-column blocks. A contradictory row or missing pivot sends the original observations to the iterative decoder. A unique solution still needs the caller’s verification.

At 1,024/552 the decoder carries its 35 active lanes across effort boundaries in a 6,160-byte checkpoint. On a stalled strong reception, the 32 KiB decoder reuses its workspace for two 512-column projections ordered by absolute posterior, trying orders zero through two on up to twelve free coordinates and scoring candidates against the channel observations. For high-rate graphs with a verifier, cumulative stage limits are 2, 14, 32 and 64 calls.

At 2,048/1,024 the graph has lift 64, and both memory modes use the same iteration schedules. At low rates, multiple readings of a repeated parity position contribute their sum, clipped symmetrically to 127.

### Low rates through 2,048 bits

For $`k \gt 256`$ and $`n \le 2048`$, the low-rate branch applies if $`3k \le n`$ or if $`k = 257`$ and $`n \ge 768`$. The [encoder](../../src/fec/detail/low/graph.hpp) builds a single lifted graph with $`Z = 32`$, padding the last data column with fixed zeros and transmitting only the parity bits that fit. The accumulator closes through an auxiliary circulant of odd weight whose polynomial is invertible modulo $`x^{32}+1`$ (its 31st power supplies the inverse), with degree-3 and degree-4 extension rows for lower rates. The [layered decoder](../../src/fec/detail/low/light.hpp) counts physical received magnitudes once, uses column degree and belief magnitude for bounded restarts, and applies up to 128-column binary elimination scored on the transmitted coordinates.

## Sparse checks

At 2,048/1,024 the lift is 64. The fixed [half-rate graphs](../../src/fec/detail/fec_graphs.inl) include five-hub girth-eight designs at 4,096/2,048 and 8,192/4,096. The native [nine-hub graphs](../../src/fec/detail/fec_ldpc_native_graphs.inl) (`p9_s16`) have 64 information and 64 parity columns at lifts 128, 256 and 512. The [multi-rate selector](../../src/fec/detail/fec_rate_wire.hpp) considers lifts up to 1,536 and can separate residue classes for 32 KiB scratch. If no graph fits, the [partition](../../src/fec/detail/fec_ldpc_wire.hpp) divides a period into systematic stripes with at most 2,048 bits per side.

A lifted edge connects coordinate `a` in one check row to coordinate `(a + shift) mod Z` in a variable column. The encoder solves the auxiliary hub equations and sends a selected set of parity positions. The decoder removes the stored contribution from each belief before computing new signs and magnitudes. The output of a check depends on the other edges. One minimum suffices for most outputs and the second minimum determines the update to the least reliable input.

The [graph setup](../../src/fec/detail/fec_ldpc_wire.hpp) marks a lift as unshortened when all $`KZ`$ data positions carry message bits. For six-edge rows with damping parameter 2 and the gap rule enabled, the [layered decoder](../../src/fec/detail/fec_ldpc.inl) can keep all six extrinsic values through the minimum search and update without checking for fixed zeros.

For narrow lifted graphs the 32 KiB receiver uses signed 16-bit beliefs with signed byte or four-bit messages. A single-call decode checks parity before intermediate handoffs, and late high-rate convergence compares inverse-strength gain restarts by channel cost.

Short-parity profiles use either an algebraic column generator or small circulants. The full decoder stores one column per orbit and reconstructs rotations across grouped updates, parallel conditioning and re-encoding in one arena. In 32 KiB, small circulants run byte-extrinsic sweeps and hand off stalled frames to posterior-ordered column-regenerating elimination. On a single verifier call without known bits, costs above $`2p`$ trigger an extended rank or channel-ordered comparison before spending the call, and 64-check graphs pair their top 64 nonpivot choices against remaining positions after a stalled strong-channel retry.

For lifting sizes 4, 8 and 16, the [sum-product implementation](../../src/fec/detail/thin/bp.hpp) rotates each column into check order. It sums the integer table entries for the incoming magnitudes, subtracts the destination’s contribution and looks up the outgoing magnitude. The inverse rotation restores column order. SSSE3 processes a 16-lane lookup in two groups of eight 16-bit values.

## Long BCH words with short parity

Let $`p=n-k`$. After the fixed and mid-block routes, [`ldpc::tight`](../../src/fec/detail/fec_ldpc_wire.hpp) requires $`p\lt\max(65,\lfloor n/8\rfloor)`$ through 2,048 bits or $`16p\le n+7`$ above that. Within this band the [wire selector](../../src/fec/detail/fec_high_rate_wire.hpp) uses polynomial checks for $`p\le64`$ when $`n\le2048`$ and $`16p\gt n+7`$. In every other case the polynomial test is $`p\lt128`$ and either $`p\lt80`$ or $`n\gt64p+32`$. When the test fails, the high-rate QC-LDPC matrix has 16 layers of width $`\lfloor p/16\rfloor`$, with one extra position in each of the first $`p\bmod16`$ layers.

For polynomial checks put $`m=\max(12,\lceil\log_2 n\rceil)`$. This ranges from 12 to 16. When $`p\le m`$ the encoder uses a primitive register of degree $`p`$. Otherwise it multiplies the minimal polynomials of the first $`t=\lfloor(p-1)/m\rfloor`$ odd powers of a primitive field element. The cyclic part uses $`mt`$ check bits. One overall parity bit and $`p-mt-1`$ supplementary checks fill the word.

For $`n \gt 16384`$ and $`65 \le p \le 127`$, the [short-parity receiver](../../src/fec/detail/fec_high_rate.inl) can try an algebraic search with soft input, full workspace and no known-bit mask. It uses $`m=15`$ through 32,768 bits and $`m=16`$ above that, with $`t=\lfloor(p-1)/m\rfloor`$.

The [BCH search](../../src/fec/detail/fec_high_rate_gmd.inl) ranks the weakest coordinates in the cyclic part of length $`k+mt`$. Forney generalized minimum distance decoding erases prefixes of lengths $`0,2,\ldots,2t`$. Chase II also tests the 15 nonempty flip patterns on four weak coordinates. The decoder scores the entire word, including the extension and extra parity checks.

A Taipale–Pursley certificate uses the cyclic code’s minimum distance bound $`2t+1`$. If the best candidate differs from the hard decisions at $`w`$ cyclic positions, a competing word must differ from the hard decisions at least $`2t+1-w`$ times outside those positions. Summing a lower bound on those disagreement costs gives a threshold. A strictly smaller candidate cost certifies a unique maximum-likelihood word for the channel metric.

When only one verifier call remains, an uncertified candidate can be held for comparison with other proposals. The verifier still decides whether to accept a message.

The [implementation index](../../CODE_MANIFEST.md) gives the wire constants and quantitative checks.

## Optional batch and incremental decoders

The CPU packer counts the seven design thresholds crossed by the clipped magnitude. A negative input reflects bin `b` to `15 − b`. Zero alternates signs by bit index. The first sample occupies the low nibble. CUDA uses a separate sign bit and eight fixed magnitudes. A PHI4 check with six inputs can keep the old edge messages and extrinsic values in registers and subtract each input's own contribution from the row sum.

RV0 parity and the wider code protect the same message with different equations. After an unsuccessful wider decode, the [incremental decoder](../CUDA_AND_COMPANIONS.md) estimates punctured RV0 variables first. It subtracts each check's own contribution before folding the other inputs with Q4 boxplus. Only the shared information bits receive these corrections. Every attempt still needs verification.
