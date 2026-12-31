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

## Frame selection

| Dimensions in bits | Transmitted code |
| --- | --- |
| Any length with `k = 1`, `k = n − 1` or `k = n` | Repetition, single parity or identity |
| Through 96 | Simplex, balanced checks, systematic submatrices or binary BCH |
| 97 through 640 | Tail-biting convolutional code with a dimension-dependent puncture pattern |
| 641 through 2,048 | Plotkin construction with length-32 constituent codes |
| 2,049 through 65,536 | Systematic quasi-cyclic parity checks with shortening, puncturing or repetition |

## Constructing the short code

For $`2\le k\lt n\le96`$, let $`p=n-k`$. Both endpoints must agree on the wire fingerprint. Rebuild cached plans when switching builds. The [generator](../../src/fec/fec_short_wire.hpp) uses systematic coordinates in wire order for the following families, after handling single parity.

- For two bits at length 4 or at least 7, and three bits at length at least 8, cycle through nonzero generator columns. At length 4 the two rows have supports {0, 2} and {1, 2, 3}. The nonzero weights are 2, 3 and 3.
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

For an orbit of size $`d`$, try binary coordinates 0 through $`d-1`$ in order, starting at the low bit. The encoder keeps independent rows and reduces against rightmost pivots in decreasing column order.

It stops at rank $`p`$. If necessary it tries unit rows in increasing column order. These span the entire binary space. When included, the overall parity constraint persists under row operations.

Read nonpivot columns in ascending order, then the chosen pivot columns in their reduction order. In these coordinates the matrix is $`H=[A\ I_p]`$. For a column message $`u`$,

```math
H\begin{pmatrix}u\\z\end{pmatrix}=Au+z=0
\quad\Longrightarrow\quad z=Au .
```

Thus XORing the precomputed contributions of set information bits generates all check bits. The coordinate permutation followed by the local stride puts each bit on the wire. The construction gives dimension $`k`$ without promising a particular designed distance for every truncation.

### Recovering a short word

Split $`u`$ into pinned and free positions. The fixed contribution $`A_Pu_P`$ shifts the parity observations by a known XOR, implemented by reversing the corresponding signs. The remaining decoder handles a linear code in the free positions. It restores the fixed bits before calling the verifier.

Through 32 bits, small free codebooks admit exhaustive scoring. With more than 16 free bits, a reliable independent basis provides a lower bound for every extension of a flip set. The decoder prunes an extension when the accumulated cost cannot improve the first word.

For $`33\le n\le 96`$, the [clean shortcut](../../src/fec/detail/fec_ebch_bma.inl#L1895-L1957) checks parity and requires unambiguous observations. With no free positions only the pinned message remains. With at most 13 free positions a [Gray traversal](../../src/fec/detail/fec_ebch_bma.inl#L1847-L1891) changes one generator row per step, scoring the whole free codebook.

Otherwise the decoder picks reliable independent coordinates and expresses the rest as XORs of that basis. Suppose a tentative word has projected residual $`t`$ on $`s`$ extra coordinates. If changing basis position $`i`$ changes the projection by $`a_i`$, two partial choices $`I,J`$ satisfy this projection exactly when

```math
\bigoplus_{i\in I}a_i=t\oplus\bigoplus_{j\in J}a_j .
```

Box-and-Match indexes one side by that label and probes with the other. Two pairs can cover four changes. A projected match still needs full scoring. The [bounded implementation](../../src/fec/detail/fec_ebch_bma.inl#L1424-L1772) has up to 11 label bits (`2,048` buckets) and `3,840` box entries inside `32 KiB`. The [pass schedule](../../src/fec/detail/fec_tu_body.inl#L490-L934) probes transposed OSD-2 and OSD-3 before Order-4 Box-and-Match across up to eight deterministically perturbed bases, retaining a sorted top-64 list.

## Tail biting

At each step the encoder shifts in one bit and takes binary inner products with generator masks. It starts from the last register contents so the path closes. A puncture accumulator and a coprime stride distribute the transmitted outputs. For low rates the wire repeats a prefix. The receiver solves linear equations for the entering state and checks closure, the extra legs and the outer constraints. If that check fails, the soft decoder ranks alternative circular paths.

## Plotkin construction

For two constituent words the transform sends `u` and `u XOR v`. Applying it twice recovers both inputs. The dimension allocator ranks increments by effective channel information and constituent score. A partial last word transmits independent pivot positions first, so its inverse is defined for every allowed dimension.

## Sparse checks

A lifted edge connects coordinate `a` in one check row to coordinate `(a + shift) mod Z` in a variable column. The encoder solves the auxiliary hub equations and sends a selected set of parity positions. The decoder removes the stored contribution from each belief before computing new signs and magnitudes. The output of a check depends on the other edges. One minimum suffices for most outputs and the second minimum determines the update to the least reliable input.

The [implementation index](../../CODE_MANIFEST.md) gives the wire constants and quantitative checks.
