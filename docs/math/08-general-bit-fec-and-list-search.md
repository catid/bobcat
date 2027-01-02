# General bit FEC and list search

[Bobcat 2.0.0](../../math.md) · [Exact dispatch](../DISPATCH_TABLE.md) · [Source map](../../code_math.md) · [SIMD kernels](../../simd_details.md) · [Chapter index](../../math_details.md)

A soft receiver asks which words fit the observations and which messages the application will accept. Fwht can score every message. Trellis and graph searches use bounded lists.

## Frame selection

Write $`p=n-k`$. Wire position $`j`$ is bit $`j\bmod8`$ of byte $`\lfloor j/8\rfloor`$. The unused high bits of the last byte are zero on output. Information order and transmitted position need not coincide.

[`classify`](../../src/fec/detail/fec_wire_v2.hpp) takes the first applicable case. After checking dimensions, take identity, repetition and single parity in that order. Apply the remaining tests in order.

1. Use Fwht if $`k\le16`$.
2. Use Algebraic if $`n\le96`$ or $`p\lt p_{\rm alg}(n)`$.
3. Use Trellis if $`n\le N_{\rm tr}=640`$ or if both $`k\le256`$ and $`3k\le n`$.
4. Use High through the inclusive parity limit and Rates above it.

```math
p_{\rm alg}(n)=
\begin{cases}
41\quad\text{if }n\le640,\\
65\quad\text{if }640\lt n\le3072,\\
80\quad\text{if }3072\lt n\le8192,\\
96\quad\text{if }8192\lt n\le32768,\\
112\quad\text{if }32768\lt n,
\end{cases}
\qquad
p_{\rm High,max}(n)=
\begin{cases}
\lceil n/5\rceil\quad\text{if }n\le1024,\\
\lfloor n/8\rfloor-1\quad\text{if }1024\lt n\le2048,\\
\lfloor(n+7)/16\rfloor\quad\text{if }n\gt2048.
\end{cases}
```

For example, at $`n=2048`$ the High interval is $`65\le p\le255`$. At $`n=2049`$ it is $`65\le p\le128`$. The long rule rounds an exact half down. The [interval oracle](../../tests/fec/test_v2_2billion_dispatch.cpp) checks the classifier independently by filling ranges in reverse priority.

## Likelihood and quantization

For independent readings define $`L_j=\ln(P_j(0)/P_j(1))`$. Up to constants independent of the candidate, the negative log likelihood equals the sum of the magnitudes at disagreements. A hard input gives $`+32`$ for zero and $`-32`$ for one. A Q4 byte represents $`8L_j`$, normalized to the symmetric range $`[-127,127]`$. For unit-amplitude BPSK with Gaussian variance $`\sigma^2`$, that gives $`16y_j/\sigma^2`$ before rounding.

A Q8 word represents $`128L_j`$. [`bf::select_scale`](../../src/fec/detail/fec_bf_rescale.inl) takes the largest absolute input $`M`$ using widened magnitudes. It compares against thresholds to implement a clipped base-two exponent. For $`1\le M\le30720`$ an equivalent integer expression uses the count of leading zeros in a 32-bit word.

```math
s=\mathrm{clamp}\!\left(31-\mathrm{clz}_{32}
 \left(\left\lfloor\frac{30720}{M}\right\rfloor\right),4,10\right).
```

At zero or above 30720 use 4. The code never needs to evaluate a leading-zero count on zero. The numerator is $`120\cdot256`$. A scale of 8 leaves the integer unchanged before clipping.

| Peak | 0 | 1–30 | 31–60 | 61–120 | 121–240 | 241–480 | 481–960 | 961–32768 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| $`s`$ | 4 | 10 | 9 | 8 | 7 | 6 | 5 | 4 |

Map −32768 to −32767. For $`s\ge8`$ multiply by $`2^{s-8}`$. Otherwise divide by $`2^{8-s}`$ and round to nearest with exact halves away from zero. Finally clip symmetrically to 127. The implied unit is now $`2^{s-1}L_j`$. For example, at $`M=480`$ the divisor is four, so $`-6`$ maps to $`-2`$ and $`+1`$ to zero. Greedy Q8 forces $`s=8`$ so a small nonzero sign survives. The identity and repetition routines in [`api.cpp`](../../src/fec/api.cpp) consume the full symmetric samples directly.

Write $`h_j=[q_j\lt0]`$. For the working samples,

```math
D(c)=\sum_j \lvert q_j\rvert[c_j\ne h_j],\qquad
C(c)=\sum_j q_j(-1)^{c_j}=\sum_j\lvert q_j\rvert-2D(c).
```

Rounding can create ties. Exact ranking below refers to this integer metric. Repeated positions with the same transmitted bit contribute through their signed sum to $`C`$. The transform, trellis and rate matcher each define their own map from observations to positions.

## The three boundaries

**Identity.** Slice signs and insert known values. With a verifier and ordinary search, keep the six least reliable free positions or all free positions if fewer. Sort the resulting at most 64 assignments by added cost. This list covers a subcube of messages and need not contain every global runner-up.

**Repetition.** The only correlations are $`\sum_j q_j`$ and its negative. Accumulate in 64 bits. A tie tries zero first. A known message bit leaves one choice. Greedy requires nonzero, consistent readings.

**Fast 2-State SPC.** Let $`d`$ be the coprime stride defined by [`stride_n`](../../src/fec/detail/fec_v2_short.hpp). Place message bit $`i`$ at $`id\bmod n`$ and the XOR check at $`kd\bmod n`$. Correct known data signs before computing parity $`S`$. A free coordinate includes the check position and excludes pinned information.

Order the free costs $`w_i`$ by magnitude and then wire position. The first candidate keeps the slice if $`S=0`$ and changes the cheapest free coordinate otherwise. For a list of size $`L`$, keep only the first $`\min(L,U)`$ of the $`U`$ free coordinates. Why is this sufficient?

* If a choice of odd size contains rank $`r\ge L`$, each singleton of rank below $`L`$ costs at most $`w_r`$.
* For even size the choice costs at least $`w_0+w_r`$. The empty choice and the $`L-1`$ pairs joining rank zero to another retained rank cost no more.

This proves sufficiency up to ties. For unmasked Q8 above 2048 bits, vector builds merge up to $`L`$ keys per span of up to 2048 readings. A discarded key already has $`L`$ predecessors in its own span. Add the span offset before comparing wire indices. All spans use the frame exponent.

Let $`B_b`$ be a sorted list of partial choices with parity $`b`$, starting with cost zero in $`B_0`$ and an empty $`B_1`$. Update both lists simultaneously.

```math
B'_b=\mathrm{first}_L\!\left(
\mathrm{merge}\left(B_b,\ w_i+B_{1-b}\right)\right).
```

[`offer_list`](../../src/fec/detail/fec_v2_spc.inl) keeps the unchanged entry first on equal cost. A 64-bit mask identifies retained coordinates. The maximum cost is $`64\cdot127=8128`$. The first entry of $`B_S`$ was already tried. A change at the parity position alone leaves the payload unchanged.

## Walsh correlation

For each transmitted column $`g_j`$, bit $`c_j`$ is the parity of the intersection of that column with the message $`u`$. Thus

```math
A_g=\sum_{j:g_j=g}q_j,\qquad
C(u)=\sum_g A_g(-1)^{\langle u,g\rangle}.
```

The butterfly $`(a,b)\mapsto(a+b,a-b)`$ evaluates one binary dimension. [`ranker`](../../src/fec/detail/fec_v2_fwht.inl) fixes the high bits of $`u`$ and absorbs their contribution as a sign before indexing by the low $`\min(k,12)`$ column bits. At $`k=16`$ this gives 16 transforms of 4096 bins. The absolute correlation is at most $`65536\cdot127=8{,}323{,}072`$, within signed 32-bit range.

At `(4,2)`, columns `1,2,3,2` give outputs $`u_0,u_1,u_0\oplus u_1,u_1`$. Short parents transpose a systematic parity map to get the generator columns. A complete simplex period lists all nonzero columns. The hashed mode begins with unit columns, and the prefix mode walks successive field powers in stride order. See the [exact mode tests](../DISPATCH_TABLE.md#generator-columns). The list admits only messages matching the known coordinates.

## Algebraic checks

Let $`H`$ have $`p`$ binary rows. A codeword has zero syndrome. A systematic form $`[A\ I_p]`$ therefore encodes $`u`$ as $`(u,Au)`$ up to a wire permutation. The [short builder](../../src/fec/detail/fec_v2_short_wire.inl) first checks for a tabulated parent, including Golay at `(24,12)`. That pair reaches the builder through Fwht. With few checks the builder can distribute columns over the nonzero vectors. If value $`a`$ occurs $`m_a`$ times, then

```math
A_1=0,\qquad A_2=\sum_{a\ne0}\binom{m_a}{2}.
```

Here $`A_i`$ counts words of weight $`i`$. Moving a column from a class of size $`b`$ to one of size $`a\le b-2`$ reduces the sum by $`b-a-1`$. This explains balancing when repeats are unavoidable.

For the BCH construction, take $`d=\max(3,\lceil\log_2 n\rceil)`$ and a primitive element $`\alpha`$ from the degree-specific polynomial. For each odd exponent $`e`$ outside the doubling orbits already visited, expand $`\alpha^{ej}`$ into $`d`$ binary rows for $`0\le j\lt\min(n,2^d-1)`$. The extra coordinate, when present, has zero in those rows. Include overall parity first except at $`p=d`$ with $`n\lt2^d`$. Reduce independent rows to rank $`p`$, completing with unit rows if needed. The [dispatch table](../DISPATCH_TABLE.md#algebraic-parity) gives the pivot and position order.

### Solving on weak positions

[`DualOsd`](../../src/fec/detail/fec_v2_alg.inl) takes independent columns in order of increasing magnitude, with pins last. Write the resulting basis as $`B`$. If $`F`$ is a choice of free positions to change from the pinned slice $`h`$, the forced pivot change is

```math
z=B^{-1}Hh\ \oplus\ \bigoplus_{j\in F}B^{-1}H_j.
```

Reject a change at a pinned pivot. The incremental cost adds the free magnitudes and the magnitudes at set bits of $`z`$. Eight-pivot tables price a byte at a time. The search includes the empty choice, singles, and bounded groups up to size four. Nonnegative costs let a full list discard branches already too expensive.

| Effort | ULTRA_FAST | FAST | BALANCED | DEEP |
| --- | ---: | ---: | ---: | ---: |
| Nominal pair span | 68 | 80 | 88 | 96 |
| Nominal fourth-index sum bound | 0 | 0 | 52 | 68 |
| Verified budget for $`p\gt12`$ before caller cap | 24 | 32 | 48 | 64 |

For $`p\le4`$ pairs can span all free positions. ULTRA_FAST skips triples for $`p\le24`$. For $`p\le12`$ verified budgets are 16, 32, 64, 64. At $`p\gt24`$, DEEP or verifier-free search uses index-sum bounds 144 and 80 for triples and quadruples. The bounds are exclusive. Pinning can reduce the number of available choices.

### Long BCH words with short parity

Beyond length 640, Algebraic shares the [High receiver](../../src/fec/detail/fec_high_rate.inl). Let $`m=\max(12,\lceil\log_2 n\rceil)`$. When $`p\le m`$, [`BCH`](../../src/fec/detail/fec_high_rate_wire.hpp) uses a degree-$`p`$ register. Its period may be shorter than the word. Otherwise set $`t=\lfloor(p-1)/m\rfloor`$, multiply the tabulated minimal polynomials for the first $`t`$ odd powers, and call the result $`G`$ of degree $`D=mt`$.

The low $`D`$ bits of information column $`i`$ are $`x^{D+i}\bmod G`$. Use $`D=p`$ in the register case. If there is room, append the complement of the remainder parity, then supplementary rows from `mix(i+1)`. Overall parity covers the cyclic portion. The other rows have their own parity coordinates.

For $`p\gt64`$ and $`n\ge12288`$ the encoder can consume four bits per remainder step. Direct syndrome matching precedes bounded elimination. The [field search](../../src/fec/detail/fec_high_rate_gmd.inl) can also run on long unpinned soft frames with the full arena. Its trials check the complete cyclic residual and account for the supplementary checks.

## Trellis

Let $`v`$ denote memory. The encoder appends $`r`$ linear checks to the information bits, then $`v`$ zeros only for termination. For $`k\ge80`$ the ring has memory 12. Below 80 use memory 10, circular through length 256 and terminated thereafter. The check count is four above 256, otherwise two when $`3k\ge2n`$ and zero elsewhere.

With input $`u_i`$, state $`s_i`$ and tap masks $`g_l`$, form

```math
x_i=2s_i+u_i,\qquad s_{i+1}=x_i\bmod 2^v,\qquad
b_{il}=\mathrm{parity}(x_i\mathbin{\&}g_l).
```

The initial state is zero for termination and the last $`v`$ inputs in chronological shift order for a ring. The retained legs, in ascending order, form a period $`P=\min(n,mt)`$ for $`t`$ ticks and $`m`$ legs. [Puncturing and tail placement](../DISPATCH_TABLE.md#state-and-output) matter even when the number of observations is the same.

At `(512,256)`, $`t=260`$, $`m=2`$ and eight second-leg outputs are absent. At `(4096,256)`, $`t=260`$, $`m=8`$, $`P=2080`$. The 2016 remaining readings visit a leg across ticks before moving to the next leg. A receiver that simply adds these readings to the first 2016 positions would combine different bits.

[`trellis_inverse`](../../src/fec/detail/fec_v2_short_wire.inl) can reconstruct a clean word. The circular seam is a linear function of received bits obtained by elimination. Recover each input from the first surviving leg, check the other legs and verify the check residue and final state. Repetitions must agree too.

For noisy frames, sum observations by mother slot and give punctures zero cost. The forward recurrence for branch cost $`d_i`$ is

```math
F_{i+1}(s')=\min_{(s,u):\, (2s+u)\bmod 2^v=s'}
\left(F_i(s)+d_i(s,u)\right).
```

Subtracting a common minimum preserves order. The [integer implementation](../../src/fec/detail/fec_v2_trellis.inl) shifts folded sums by the least $`b\ge0`$ with $`\lfloor\max_j\lvert S_j\rvert/2^b\rfloor\le32766`$, rounding magnitudes half up. Here $`S_j`$ sums the readings for slot $`j`$. Quantization, saturation and limits on alternative paths make the full decoder a bounded search. Closure and the appended checks still matter.

With at most six free information bits and a known mask, score the allowed messages directly. The ordinary graph search stores competing path events and their extra costs. In 32 KiB, memory-12 rings through 256 use fixed-start replay alone after the initial checks. Only in 32 KiB, verified memory-10 rings with no appended checks skip the graph at BALANCED and DEEP, retaining replay. The 32 KiB memory-12 path above 256 uses [`dualcut`](../../src/fec/detail/fec_v2_dualcut.inl). It checks a circular survivor using checkpoints, then joins forward and backward searches at a cut. Verified BALANCED and DEEP can shift the seam search window by $`\lfloor t/2\rfloor`$ for a second pass. Each window selects its own cut.

## Rates and cyclic lifts

A base with $`K`$ information columns, $`P`$ parity columns and $`H`$ auxiliary columns has $`P+H`$ check rows. A socket with shift $`a`$ connects check lane $`j`$ to variable lane $`(j+a)\bmod z`$. The lift therefore replaces a scalar edge with a cyclic permutation of $`z`$ lanes. [Base selection](../DISPATCH_TABLE.md#rates-base-and-lift) accounts for shortening, missing parity, lift size and storage. Its 16, 64 and 66 information-column choices around half rate all use this convention.

### Why the root equation has a solution

Work in the binary cyclic ring $`\mathbb F_2[X]/(X^z-1)`$ with $`X`$ acting as the lane shift. [`encode_into`](../../src/fec/detail/fec_rate_wire.hpp) solves auxiliary columns above the root and walks the staircase once with a zero root. Eliminating the chain leaves $`T(X)u=b`$ for the root column $`u`$. Here $`T`$ is a sum of an odd number of monomials.

Write $`z=2^a d`$ with $`d`$ odd. The rotation plan makes each exponent a multiple of $`d`$. Squaring in characteristic two eliminates cross terms, so

```math
T(X)^{2^a}=\sum_i X^{2^a d e_i}=1,\qquad
u=T(X)^{2^a-1}b.
```

Multiply successively by $`T,T^2,T^4,\ldots,T^{2^{a-1}}`$. Walk the chain again with the solved root, then solve the extension rows. This uses rotations and XORs without building a dense inverse.

### Shortening, missing checks and repetition

A shortened information position is fixed to zero. A missing parity observation starts without evidence. Auxiliary variables participate in checks but have no transmitted slot. These three situations have different consequences for a parity equation.

For $`g`$ parts and $`h=\min(p,Pz)`$ parity observations, group $`a`$ keeps $`h_a=\lceil(h-a)/g\rceil`$ positions. For $`i=gj+a\lt h`$, transmit parity offset

```math
g\left\lfloor\frac{j(Pz/g)}{h_a}\right\rfloor+a.
```

This samples each residue class separately. If $`n\gt k+Pz`$, repeat from the start of the systematic word. The receiver sums copies separated by $`k+h`$. For example, `(16384,8192)` uses `half` with $`K=P=64`$ and $`z=128`$. It sends all 8192 parity bits. At the same length `k = 8193` uses `half_kplus2` with 66 information columns at lift 128. It sends 8191 parity bits and shortens 255 data positions.

### Layered messages

Let $`x_i`$ be a variable belief and $`m_{ri}`$ the stored contribution from check $`r`$. The input to that check is $`v_i=x_i-m_{ri}`$. Its outgoing sign to $`i`$ is the product of all other input signs. The min-sum magnitude before correction is the smallest other magnitude. Update $`x_i`$ immediately so the next row sees the result.

The generic [`BP::row`](../../src/fec/detail/fec_ldpc.inl) tracks the three smallest magnitudes $`a\le b\le c`$ in each lane. For gap parameter $`G`$ use

```math
f(u,v)=\max\left(0,u-\left\lfloor
\frac{\max(0,G-(v-u))}{4}\right\rfloor\right).
```

Use $`f(b,c)`$ at a minimum, $`f(a,c)`$ at the second minimum and $`f(a,b)`$ elsewhere, testing the minimum first. For nonrolling rows or degree above three, further reduce the last case by $`\lfloor\max(0,J-(c-a))/8\rfloor`$, flooring the result at zero. Use $`J=13`$ for bytes and 40 for words. Damping, clipping and the stored update depend on the kernel. [Byte, word and packed layouts](../../code_math.md#rates) describe the resulting traffic. In 32 KiB, [packed Rates](../../code_math.md#low-memory-check-storage) can convert a directly mapped Q8 column of $`z`$ readings at $`s=4`$ before taking every $`g`$th lane for a residue class. The tile changes neither the exponent nor the parity map.

## High and the staircase

[`Matrix`](../../src/fec/detail/fec_high_rate_wire.hpp) divides $`p`$ checks among $`L`$ layers with base width $`z=\lfloor p/L\rfloor`$. Give one extra row to each of the first $`p\bmod L`$ layers. Information blocks have $`z`$ lanes except possibly the last. A data bit in lane $`j`$ contributes at the selected layer’s start plus $`(j+\mathrm{turn})\bmod\mathrm{width}`$.

Generated matrices use 16 layers. Six [QC-PEG tables](../DISPATCH_TABLE.md#high-matrices) specify exact arcs. For example, 5120/4928 uses 12 layers of width 16, while 8192/8000 uses 24 of width 8. Each has 192 checks. The generated rule sets `four = 0` for $`n\gt32768`$ and $`p\lt128`$, limiting edge storage.

Let $`s`$ be the data contribution in row order. The index $`i(t)`$ visits the layers round-robin with lane $`\lfloor t/L\rfloor`$. With $`\lambda`$ the lag flag and negative times zero, parity is

```math
a_t=s_{i(t)}\oplus a_{t-1}\oplus\lambda a_{t-7},
\qquad c_{k+i(t)}=a_t.
```

This triangular recurrence determines every parity bit. A single bad sign has syndrome equal to its column. Inverting the first occupied layer gives a proposed data lane, then `locate` checks the entire support. The earliest check time identifies a possible parity column.

**Distance check.** Nonzero columns rule out weight one and distinct columns rule out weight two. Project each column onto layer parities. If no two projected masks XOR to a third, there is no weight-three dependency. Under these conditions $`A_1=A_2=A_3=0`$. The [distance checker](../../tests/fec/high_rate_distance.cpp) tests physical columns and masks for its selected graphs. A weight-four word requires two disjoint pairs with the same column sum. This reasoning is specific to the checked construction. For example, a single parity code permits weight two.

### When does a syndrome match wait?

The [receiver](../../src/fec/detail/fec_high_rate.inl) can test the systematic signs first when multiple verifier calls are available. For a one-column syndrome match, compare its Q4 magnitude with the sum of the two smallest unpinned Q4 magnitudes, including parity positions. Pins have magnitude 2048. A match above this sum can be costlier than a competing explanation. For High, retain its index for unpinned data with a verifier and cap above one. Continue through the graph. Only at DEEP, with no acceptance and a call remaining, rebuild the hard word and offer the deferred one-bit correction. This handles a strong impulse outside the reliability window.

The ordinary layered path uses cumulative sweep limits 6, 14, 32, 32 through 256 checks and 6, 14, 24, 32 above that. Refinement uses accumulated beliefs when available. For graph OSD with a nonzero `pass` and length at most 6144, `Reencode::dominated` applies this bound. Grant the pivots their best signs and subtract the four largest possible information savings. Even that optimistic cost must beat the current insertion bound. This prunes a whole basis when no allowed trial can enter the list. Surviving words are priced against channel readings.

## From proposal to delivery

[`Gate::offer`](../../src/fec/detail/fec_unified.inl) compares the masked payload with the supplied known bits, ignoring padding. A mismatch consumes no callback. With verification enabled, a pair of 64-bit digests identifies rejected payloads for this frame. The first successful proposal needs no digest. A matching history entry skips a call. The comparison is a bounded duplicate filter, with the possibility of a digest collision.

Zero `max_verify_calls` requests 64. A larger request cannot extend the internal 64-entry list. A search can run out of proposals before the caller’s limit. Stop after acceptance or budget exhaustion. Only acceptance copies the staged payload to `msg_out`. The identity and repetition routines enforce the same output discipline with their own finite lists. For coded frames, verifier-free output requires `BOBCAT_FLAG_ALLOW_UNVERIFIED`.

## Optional batch and incremental decoders

The [CPU batch, CUDA, KVRS and IR-HARQ interfaces](../../code_math.md#optional-modules) have separate plans and acceptance rules. In the incremental decoder the first transmission is the ordinary $`(n,k)`$ word. Subsequent rounds $`r=1,2,3`$ send positions $`k+3j+r-1`$ of a systematic $`(k+3n,k)`$ word for $`0\le j\lt n`$. Missing observations are zero. The first word’s parity has different coordinates, so the receiver can use it to revise shared information evidence on a retry.

[Dispatch for every dimension](../DISPATCH_TABLE.md) · [Return to the index](../../math_details.md)
