# General bit FEC and list search

[Overview](../../math.md) · [API](../USAGE.md) · [Scratch layouts](../../code_math.md#bit-fec-scratch-layout) · [SIMD](../../simd_details.md#bit-fec-kernels) · [Previous — product codes and QR](07-tpc-and-qr-model2.md)

This chapter follows the 18-export `libbobcat` in Bobcat 1.0.0. The transmitter knows $`(n,k)`$ and the message. The receiver additionally knows a channel observation, optional message constraints and a rule for accepting a complete candidate.

## Likelihood and quantization

Assume the channel measurements are conditionally independent given the transmitted bits. For a fixed observation let $`L_i`$ be the natural log of the likelihood for zero divided by the likelihood for one. Let $`h_i=\mathbf1[L_i\lt0]`$. The log-likelihood lost when selecting $`c`$ instead of the best unconstrained word is

```math
\log\frac{p(y\mid h)}{p(y\mid c)}
=\sum_i\log\frac{p(y_i\mid h_i)}{p(y_i\mid c_i)}
=\sum_{i:h_i\ne c_i}\lvert L_i\rvert .
```

The [API](../../include/bobcat/bobcat.h#L19-L36) takes Q4 signed bytes $`q_i`$ in units of 1/8 nat. Use nearest rounding and symmetric clipping, treating −128 as −127. The [hard entry](../../src/fec/api.cpp#L1696-L1710) supplies ±32 for an ordinary single block. Equal strengths reduce the criterion to Hamming distance. For optical `2×2` sensor quads ($`4 \le m \le 224`$, $`m \equiv 0 \pmod 4`$), `bobcat_glare_filter_quads224_q4` estimates a local halo pedestal and semi-IQR contrast scale from signed 16-bit Q3 samples (zeroing positions flagged in the optional LSB-first packed saturation mask `sat_lsb`, with cyclic partial-tile padding) and rounds symmetrically to signed Q4 readings.

For two fixed words $`c,d`$, subtract their log-likelihoods before taking absolute values. The difference is $`\sum_i(d_i-c_i)L_i`$. Write $`L_{\max}=127/8`$. The triangle inequality gives

```math
\left|\sum_i(d_i-c_i)(L_i-q_i/8)\right|
\le \frac{d_H(c,d)}{16}
+\sum_{i:c_i\ne d_i}\max(0,\lvert L_i\rvert-L_{\max}).
```

A strict lead greater than this bound survives input quantization. The bound says nothing about a candidate discarded by a search limit. Subsequent normalization, scaling and clipping can change a metric again.

## Partition and permutation

Identity and repetition cover the entire length directly. Otherwise let $`S=\lceil n/1024\rceil`$ and for $`0\le b\le S`$ define $`N_b=\lfloor bn/S\rfloor`$ and the preliminary message cut $`K_b^{(0)}=\lfloor bk/S\rfloor`$. When $`K_{b+1}^{(0)}-K_b^{(0)}\le N_{b+1}-N_b`$ holds for every $`0\le b\lt S`$, set $`K_b=K_b^{(0)}`$. Whenever at least one block would satisfy $`K_{b+1}^{(0)}-K_b^{(0)}\gt N_{b+1}-N_b`$ (the $`645{,}544`$ high-rate long shapes beginning at $`(4098,4097)`$), partition the total redundancy $`P=n-k`$ via $`P_b=\lfloor bP/S\rfloor`$ and define ([`PartitionGeometry`](../../src/fec/fec_wire_rc2.hpp#L950-L1006))

```math
N_b=\lfloor bn/S\rfloor,\qquad
K_b=\begin{cases}
\lfloor bk/S\rfloor & \text{if }\max_{0\le j\lt S}\bigl(\lfloor(j+1)k/S\rfloor-\lfloor jk/S\rfloor-(N_{j+1}-N_j)\bigr)\le 0,\\
N_b-\lfloor b(n-k)/S\rfloor & \text{otherwise.}
\end{cases}
```

Since $`0\le P\le n`$ implies $`0\le P_{b+1}-P_b\le N_{b+1}-N_b`$, block $`b`$ always has coded length $`N_{b+1}-N_b\le 1024`$ and carries $`0\le K_{b+1}-K_b\le N_{b+1}-N_b`$ message bits starting at $`K_b`$, preserving every previously valid wire vector byte for byte. Differences telescope to the requested totals. A block with no information bits sends zeros.

For length $`m\gt1`$, start with the odd number obtained by setting the low bit of $`\lfloor618034m/10^6\rfloor`$. Advance by two until coprime to $`m`$, wrapping to one on reaching $`m`$. Call the result $`s(m)`$, with $`s(1)=1`$.

The map $`j\mapsto s(m)j\bmod m`$ is one-to-one because the stride has a multiplicative inverse modulo $`m`$. Apply the code's local placement first. If $`S\gt1`$, apply the length-n map to $`N_b+j`$ for local physical index $`j`$. The [receiver](../../src/fec/api.cpp#L1042-L1308) gathers those positions in the same order.

In the following sections $`n,k`$ refer to **one block**. Identity copies meaningful bits. Repetition compares the two constant words, whose cost difference is the sum of signed readings. After the short-code case below, a block with one check bit appends the XOR of the message bits and permutes. Any change between even and odd parity requires at least one flip. The least expensive eligible flip attains the lower bound.

## Constructing the short code

For $`2\le k\lt n\le96`$, let $`p=n-k`$. The generator is synthesized for the requested dimensions. There is no catalog of generator matrices.

| Length | Field degree | Primitive polynomial mask |
| --- | ---: | --- |
| Through 8 | 3 | `0x0b` |
| 9–16 | 4 | `0x13` |
| 17–32 | 5 | `0x25` |
| 33–64 | 6 | `0x43` |
| 65–96 | 7 | `0x83` |

Let $`d`$ be the field degree above. Unless $`p=d`$ and $`n\lt 2^d`$ (an exact Hamming boundary such as $`(7,4)`$ or $`(15,11)`$), start with an all-ones parity row. Let $`a`$ be the field generator of order $`Q=2^d-1`$. Visit odd exponents $`e=1,3,5,\ldots,Q-2`$ in order, skipping any exponent already visited by repeated doubling modulo $`Q`$.

For each new orbit, expand the field entries $`a^{ej}`$ on the ordinary retained columns $`0\le j\lt\min(n,Q)`$. The extension column, if present, has zero in these power rows.

For an orbit of size $`d`$, try binary coordinates 0 through $`d-1`$ in order, starting at the low bit. The encoder keeps independent rows and reduces against rightmost pivots in decreasing column order.

It stops at rank $`p`$. If necessary it tries unit rows in increasing column order. These span the entire binary space. The overall parity constraint persists under row operations.

Read nonpivot columns in ascending order, then the chosen pivot columns in their reduction order. In these coordinates the matrix is $`H=[A\ I_p]`$. For a column message $`u`$,

```math
H\begin{pmatrix}u\\z\end{pmatrix}=Au+z=0
\quad\Longrightarrow\quad z=Au .
```

Thus XORing the precomputed contributions of set information bits generates all check bits. The coordinate permutation followed by the local stride puts each bit on the wire. The construction gives dimension $`k`$ without promising a particular designed distance for every truncation.

### Recovering a short word

Split $`u`$ into pinned and free positions. The fixed contribution $`A_Pu_P`$ shifts the parity observations by a known XOR, implemented by reversing the corresponding signs. The remaining decoder handles a linear code in the free positions. It restores the fixed bits before calling the verifier.

Through $`n=32`$, the [ultra-short ML and list solver](../../src/fec/detail/fec_short32_ml.inl) synthesizes the exact parity check rows on the fly (`0` bytes of static `.rodata` code catalogs), clears zero-syndrome hard slices immediately, evaluates free codebooks using transposed 4-bit nibble lookup tables (with an on-the-fly 4-octad Walsh–Hadamard RM(2,5) decomposition at $`(32,16)`$), and uses reliability-ordered OSD through order three on high-rate $`k\gt 16`$ shapes inside `4 KiB` of workspace.

For $`33\le n\le 96`$, the [clean shortcut](../../src/fec/detail/fec_ebch_bma.inl#L1823-L1884) checks parity and requires unambiguous observations. With no free positions only the pinned message remains. With at most 13 free positions a [Gray traversal](../../src/fec/detail/fec_tu_body.inl#L490-L865) changes one generator row per step, scoring the whole free codebook.

Otherwise the decoder picks reliable independent coordinates and expresses the rest as XORs of that basis. Suppose a tentative word has projected residual $`t`$ on $`s`$ extra coordinates. If changing basis position $`i`$ changes the projection by $`a_i`$, two partial choices $`I,J`$ satisfy this projection exactly when

```math
\bigoplus_{i\in I}a_i=t\oplus\bigoplus_{j\in J}a_j .
```

Box-and-Match indexes one side by that label and probes with the other. Two pairs can cover four changes. A projected match still needs full scoring. The [bounded implementation](../../src/fec/detail/fec_ebch_bma.inl#L1424-L1772) has up to 11 label bits (`2,048` buckets) and `3,840` box entries inside `32 KiB`. The [pass schedule](../../src/fec/detail/fec_tu_body.inl#L490-L865) probes transposed OSD-2 and OSD-3 before Order-4 Box-and-Match across up to eight deterministically perturbed bases, retaining a sorted top-64 list.

## Zero-tail wire format

For $`97\le n\le1024`$ after the boundary cases, define $`v=\min(n-k,11)`$ through $`k=896`$ and $`v=\min(n-k,8)`$ above that. The shift register starts at zero and takes $`k`$ information bits, $`r`$ check bits, then $`v`$ zeros. This makes $`T=k+r+v`$ steps with a known final state.

### How many internal checks?

Set $`s=n-k-v`$. With no slack use zero checks. Otherwise choose the tentative count from the first applicable row.

| Slack | Count |
| --- | --- |
| 1–3, 4–8, 9–14, 15–19, 20–26 | 1, 2, 3, 4, 5 respectively |
| 27–60 | 6 if $`k\ge160`$, otherwise 5 |
| Above 60 | 6 if $`s\le80`$, $`2k\gt n`$ or $`k\le160`$, otherwise 7 |

Apply the first matching cap. Use 5 for $`k\le56`$ with $`56\le s\le96`$, 3 for $`k\le72`$ with $`s\le60`$, or 4 for remaining $`k\le96`$. Let the result be $`r_0`$, $`T_0=k+r_0+v`$ and $`D_0=2T_0-n`$.

The scoped middle-band CRC adjustment increments $`r_0`$ by one, capped at seven, precisely when

```math
10k\ge7n,\qquad 3T_0\lt5D_0\lt4T_0 .
```

Finally cap the count at $`s`$ for $`8k\le7n`$. At higher rates use zero for $`s\le3`$, otherwise cap at $`\lfloor s/2\rfloor`$ and additionally at four for $`k\gt896`$.

For $`r=1,\ldots,7`$ the full binary polynomial masks in decimal are `3, 5, 9, 29, 53, 111, 197`. Start register $`a`$ at zero. XOR the next message bit with its high bit to form $`f`$. The update with polynomial mask $`P_r`$ is

```math
a\leftarrow ((2a)\mathbin{\oplus}fP_r)\bmod 2^r .
```

Append the remainder high bit first. Thus the message followed by the check bits has zero remainder. The syndrome column of body position $`i`$ is $`x^{k+r-1-i}\bmod P_r(x)`$, with zero columns for the tail. With $`r=0`$ skip the register entirely. These checks are linear constraints, separate from the caller's verifier.

### Generator and puncturing schedule

Choose the first $`m`$ in `2, 3, 4, 6` with $`n\lt mT`$, otherwise choose 8. The strict inequality matters at an exact multiple. For $`n\gt8T`$, form the length-$`8T`$ unpermuted base word, repeat it to length $`n`$ and apply the stride. The receiver sums repeated observations before rescaling their peak to at most 60.

Each tick shifts the new bit into the low end. Leg $`j`$ emits the parity of the register masked by $`g_j`$. These are the memory-11 ODP masks, written in octal.

| Legs | Ordered masks |
| ---: | --- |
| 2 | `04325 06747` |
| 3 | `04767 05723 06265` |
| 4 | `04767 05723 06265 07455` |
| 6 | The four-leg set followed by the pair |
| 8 | The four-leg set followed by the 12-bit reversal of each mask in order |

For shorter memories, the two-leg sets for $`v=2,\ldots,10`$ in order are `05/07`, `015/017`, `023/035`, `053/075`, `0133/0171`, `0247/0371`, `0561/0753`, `01131/01537` and `02473/03217`.

For $`n\le8T`$, delete $`D=mT-n`$ outputs. Serialize retained legs in increasing order and place output $`j`$ at $`s(n)j\bmod n`$.

**Two legs.** Define $`C=\min(2v+6,\lfloor T/5\rfloor)`$ and $`E=\min(\lfloor(v+1)/2\rfloor,\lfloor T/16\rfloor)`$. Start with cap and extra $`(v,0)`$ for $`5D\lt4T`$ and $`(C,E)`$ otherwise. When $`10k\ge7n`$, replace that pair by

```math
z=\min(T,\max(0,5D-3T)),\quad
c=v+\mathrm{trunc}((C-v)z/T),\quad e=\lfloor Ez/T\rfloor .
```

Drop one output on the last $`R=\min(\lfloor D/2\rfloor,c)`$ ticks and first $`L=R+\min(D-2R,e)`$ ticks. In the middle add $`D-L-R`$ to an initially zero accumulator each tick. On reaching $`T-L-R`$, subtract that denominator and drop once. After one denominator's worth of ticks this gives exactly the remaining deletions.

Alternate dropped legs starting at zero for $`5D\le T`$. Otherwise drop leg zero, retaining the second generator throughout.

**Three or more legs.** Spend deletions alternately at the two endpoints, up to $`m-1`$ per endpoint. Visit symmetric interior pairs at distances starting at one and strictly below the width of each pass $`p=1,\ldots,m-1`$.

```math
w_p=\min\left(\lfloor T/3\rfloor,
\begin{cases}
v+4 & p=1,\\
\lfloor(m-p)(v+1)/(m-1)\rfloor & p\gt1 .
\end{cases}\right)
```

Stop when the budget is spent. Otherwise, for each level 1 through $`m-1`$, count positions below that level and distribute up to that many remaining deletions evenly among them, starting the accumulator at half the count rounded down. A single rotating cursor assigns omitted legs in descending order modulo $`m`$. This leaves at least one output per step.

## Prefix costs and the half-gap

For a branch, sum the magnitudes of the retained readings that disagree with its outputs. The [byte metric](../../src/fec/detail/fec_fast_u8.inl#L355-L465) uses $`\min(C,\lfloor(a\lvert q\rvert+4)/8\rfloor)`$ for policy scale $`a`$. Two-leg weights cap at 60 each. Wider steps use $`C=\lfloor124/m\rfloor`$ in the main builder and $`\lfloor120/m\rfloor`$ in the compact builder.

Let $`a,b`$ now denote normalized prefix costs for states $`j`$ and $`j+2^{v-1}`$. The generator masks include the incoming and outgoing endpoints. Changing either complements all emitted bits. With branch cost $`q`$ and total magnitude $`W`$, the complementary cost is $`W-q`$. The next two prefix minima are

```math
z=\min(a+q,b+W-q),\qquad o=\min(a+W-q,b+q).
```

Subtracting the first competitor from the second in each minimum gives $`(b-a)+(W-2q)`$ and $`(b-a)-(W-2q)`$. One difference thus serves two successor states, and removing a common row minimum changes neither comparison.

The [forward step](../../src/fec/detail/fec_fast_u8.inl#L1784-L1873) stores $`g=\mathrm{sat}_{[-128,127]}(b-a)`$. The [backward step](../../src/fec/detail/fec_fast_u8.inl#L3239-L3399) forms signed saturated $`g\pm(W-2q)`$, taking positive and negative parts to charge the two predecessors. It keeps the better continuation and tests how much slack the other branch retains.

This is an exact description of the byte operations. Saturation can change the magnitude of a large gap. Since $`\lvert W-2q\rvert\le124`$, clipping a difference outside the signed range cannot reverse the local comparison. The clipped magnitude need not reproduce an unbounded path penalty.

The windowed path requires no active pins and $`k+r\ge v`$. Otherwise [checkpointed construction](../../src/fec/detail/fec_fast_u8.inl#L3403-L3634) handles the constraints. A pinned step permits only its required message bit.

## Projected syndromes and IDA*

A fork records two child links, a bit time, an extra cost $`\delta_i\ge0`$ and the XOR difference $`d_i`$ of their check syndromes. The path follows the winning link for no change or takes the losing link and pays the extra cost. Since the CRC is linear, differences accumulate by XOR. Reconverging continuations can share a suffix.

Let $`\pi`$ retain the low bits of a syndrome. On the retained acyclic graph define $`B_i(s)`$ as the least additional cost for a **nonempty** set of deviations with projected difference $`s`$. With winner $`w`$, loser $`l`$ and $`x=\pi(d_i)`$, the alternatives are

```math
B_0(s)=\infty,\qquad
B_i(s)=\min\left\{B_w(s),\ 
\delta_i+B_l(s\oplus x),\
\begin{cases}\delta_i & s=x,\\ \infty & s\ne x.\end{cases}\right\}.
```

The last term permits a single deviation followed by the default continuation. This explains the separate update of entry $`x`$ in [`prepare`](../../src/fec/detail/fec_fast_u8.inl#L2126-L2369). The byte table saturates at 255, above the active search radii.

Every path satisfying a full residual syndrome also satisfies its projection. Minimizing over the larger projected set therefore gives a lower bound **on this graph**. The main search uses 32, 64 or 128 entries per row. A full seven-bit check fits a 128-entry row.

The [IDA* walk](../../src/fec/detail/fec_fast_u8.inl#L2372-L2413) offers a zero-syndrome base path first. For each increasing cost band it prunes a branch when its lower bound exceeds the remaining allowance. Taking a deviation XORs the **full** residual. Only a zero residual in the current band permits emission. Visit, stack, event and callback limits can stop the search.

### Tight-parity deconvolution and backward-adjoint OSD

On two-leg Zero-Tail blocks ($`m=2`$) where $`2\le n-k\le 20`$ ($`k\le 896`$) or $`2\le n-k\le 34`$ ($`897\le k\le 1022`$) and total parity plus pinned equations satisfy $`(n-k)+p_{\mathrm{known}}\le 64`$, the unpunctured second generator leg $`g_1`$ defines a unit lower-triangular Toeplitz map over $`\mathbb{F}_2`$ whose exact inverse recovers $`(u, \mathrm{CRC}, 0^v)`$ in $`O(n)`$ carryless bit operations ([`fec_deconvolution.inl`](../../src/fec/detail/fec_deconvolution.inl)). Running the adjoint recurrence backward extracts the exact $`p\times n`$ parity-check equations on the fly (`0` static matrices, `<= 32 KiB` L1 workspace in [`fec_frozen_osd.inl`](../../src/fec/detail/fec_frozen_osd.inl)), enabling an $`O(n)`$ clean/1-bit/weakest-pair syndrome pre-check followed by reliability-ordered Gaussian elimination, Kaneko early-exit Order-1/Order-2 probes, and multi-basis Order-4 Box-and-Match.

### Reuse and replay

The [progressive caller](../../src/fec/detail/fec_tu_body.inl#L1659-L1747) runs an early probe before `build_graph_only` prepares one target graph. When $`\sum_i \lvert q_i \rvert \ge 42n`$, an $`O(n)`$ direct greedy check spans all Zero-Tail rates, requiring exact zero soft-decision disagreement ($`\min(c_0, c_1) = 0`$ with $`c_0 \ne c_1`$ at every tick and terminal state zero) whenever $`3k \gt 2n`$, at most one verification call remains, or `BOBCAT_FLAG_GREEDY_ONLY` is set. Sequential Fano pre-search at $`\sum_i \lvert q_i \rvert \ge 72n`$ runs only when at least two verification calls remain. `walk_prepared` reuses the graph and bound table, while [`BlockJudge`](../../src/fec/detail/fec_tu_body.inl#L176-L438) records 128-bit candidate fingerprints across all 128 verification slots so clean probes and progressive escalation never submit a duplicate candidate to `verify_cb`. Fixed `(1024, 512)` frames without pins dispatch to dedicated radix-8 Dial (`ULTRA_FAST`), split-ID `Cap = 8,703` half-gap `IDA*`, and `Quick32_1024` + `Cap = 1,023` L1 solvers ([`fec_fixed_1024.inl`](../../src/fec/detail/fec_fixed_1024.inl)).

In the [main arena](../../code_math.md#bit-fec-scratch-layout) a decision row for 2,048 states occupies 256 bytes, while one signed gap per pair needs 1,024 bytes. Up to 15 saved forward rows delimit slices. Replaying a slice from its boundary recreates its intermediate rows with the same integer operations, after which those bytes can be reused.

The [32 KiB solver](../../src/fec/detail/fec_fast_u8.inl#L3998-L4538) uses short checkpoints and compact event links. Recomputing an interval exchanges arithmetic for memory. Its list limits can differ from those in the larger arena.

## Assembling and checking a long frame

Let $`u_b`$ be the selected local message and $`u_{b,j}`$ an alternative. Re-encoding on the original block readings gives an increment $`\Delta_{b,j}=D(c_{b,j})-D(c_b)`$. Blocks occupy disjoint coordinates, so a combined candidate adds the increments for its changed blocks. Its bytes can be updated and restored by XOR with $`u_b\oplus u_{b,j}`$ at offset $`K_b`$.

The [weak-block pool](../../src/fec/api.cpp#L927-L1039) retains up to eight blocks with three alternatives each in the large mode, or six with one each in the compact mode, deduplicating 128-bit whole-frame fingerprints across all escalation stages. Only a whole-frame candidate reaches the callback. One check budget covers the entire call.

On success the staged bytes are copied out with high padding cleared. A rejected or exhausted decode preserves the caller's buffer. A successful check is only as strong as the verifier the receiver supplied.

[Application examples](../USAGE.md) · [Benchmark evidence](../../BENCHMARKS.md) · [Companion decision theory](01-verification-and-vtc.md)
