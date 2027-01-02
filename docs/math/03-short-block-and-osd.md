# How do you search a short block?

[Bobcat 2.0.0](../../math.md) · [Companion API](../SOFT_DECISION.md) · [Code and storage](../../code_math.md) · [Reed–Solomon](02-rs1b-and-qr-headers.md) · [Next — Trellises](04-viterbi-wava-and-mlse.md)

A QR format strip has 32 possible messages. An M17 Golay word has 4,096. A POCSAG word has 2,097,152.

In the [standards API](../../include/bobcat/soft_decision.h), the first chronological bit occupies mask `0x80`. In the integer `coset_mask`, bit `i` selects chronological position `i`. For example, mask 1 selects the high bit of the first packed byte.

All three use the same objective. After undoing any fixed mask, choose a legal word $`c`$ with minimum disagreement cost

```math
D(c)=\sum_{i:\,c_i\ne\mathbf{1}\{\ell_i\lt0\}}\lvert\ell_i\rvert.
```

The search can return an exact maximum-likelihood (ML) word or a shortlist. The [delivery decision](01-verification-and-vtc.md) also accounts for ties, noise and omitted alternatives. A hard decoder answers a different question about the received bits and the code's correction rule.

## 1. Which profile matches the wire?

These are suffixes of `BOBCAT_SHORT_`. The bit counts exclude byte padding.

The hard column counts differences **from a legal word**. Outside the guaranteed radius around the sent word, a different word can fall inside the receiver's radius.

| Profile | Data → wire bits | Hard rule | Soft search |
| --- | ---: | --- | --- |
| `M17` | 12 → 24 | 3 | Turyn Golay |
| `POCSAG31` | 21 → 31 | 2 | Trellis or Chase |
| `POCSAG32` | 21 → 32 | 2 | Trellis or Chase |
| `BT15` | 10 → 15 | 1 | Trellis |
| `BT_HEC` | 10 → 54 | Majority per triple, then HEC | Score all 1,024 headers |
| `TC63` | 56 → 64 | 1 in the first 63, check filler | Trellis |
| `P25_NID` | 16 → 64 | 11 including the flag | All 28,672 legal words |
| `DMR_QR16` | 7 → 16 | 2 | All 128 words |
| `QR_FORMAT` | 5 → 15 or 30 | 3 or 6 | All 32 formats |
| `QR_VERSION` | 6 → 18 or 36 | 3 or 6 | Versions 7 through 40 |

`algorithm = 0` selects `BOBCAT_SHORT_ML`. Only the two POCSAG profiles accept `BOBCAT_SHORT_CHASE`.

For **soft POCSAG**, put the 32 sync observations first in `rx.reference`. After scaling, at least one must be nonzero and at most two may be negative. The verifier also checks the reference score.

<details>
<summary>Which generator, parity and syntax rules make these words?</summary>

[The table generator](../../tools/gen_short_codes.py) uses systematic polynomial division. For binary generator $`g`$ of degree $`r`$, form $`m(x)x^r`$, then XOR its remainder modulo $`g`$ into the low bits.

Transmit the high bit first. An even extension appends the XOR of the preceding bits.

| Profile | Generator | Additional rule |
| --- | --- | --- |
| M17 | `0xc75` | Even extension |
| POCSAG31 / 32 | `0x769` | Only the 32-bit profile extends the word |
| BT15 | `0x35` | Ten information bits |
| BT_HEC | `0xa7` feedback | Initialize with the 8-bit `uap`, append the eight check bits, repeat each bit three times |
| TC63 | `0xc5` | Complement the seven check bits and append a zero |
| P25 NID | `0xcd930bdd3b2b` | Append the DUID flag |
| DMR QR16 | `0x139` | Even extension |
| QR format | `0x537` | XOR `0x5412` after division |
| QR version | `0x1f25` | Reject values outside 7–40 |

`uap` must be zero outside BT_HEC.

TC63's bit 63 is part of the 64-bit input. A hard one there fails in the default configuration. `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER` excludes that position from decoding while preserving the wire length.

For P25 the upper 12 bits are the network access code (NAC). The low four select a data unit identifier (DUID) in `0, 3, 5, 7, 10, 12, 15`.

Only 5 and 10 append a one. The count is $`4096\cdot7`$.

The [P25 search](../../src/soft_decision/golay/syndrome.cpp) separates positions 12–15 and 63, which depend only on the DUID. It groups the other 59 positions into 15 nonempty bins using the four NAC directions `1751, 391, 1968, 3245`. Fourteen bins have four positions and one has three.

A 16-point Walsh transform per coset covers 256 cosets per DUID. The analytic calculation restores canonical NAC and DUID order before summing masses.

See [QR headers](02-rs1b-and-qr-headers.md) for the concatenated copy layout. The hard decoder caps **both** two-copy profiles at six differences, including the version code whose distance would permit seven.

</details>

## 2. How do 512 triples cover all 4,096 Golay words?

The extended Golay weight enumerator is

```math
1+759z^8+2576z^{12}+759z^{16}+z^{24}.
```

The minimum nonzero weight is eight. Distinct error patterns of weight at most three have different syndromes since their difference weighs at most six. This gives the hard decoder $`1+24+\binom{24}{2}+\binom{24}{3}=2325`$ usable syndrome entries.

For soft search, permute the positions into three octets and write the word as

```math
(t\oplus a,\ t\oplus b,\ t\oplus a\oplus b),
\qquad t\in T,\quad a,b\in H.
```

Both length-eight subcodes have 16 elements and contain the all-ones octet. Choose one representative from each complement pair.

There are $`8^3=512`$ representative triples. Each permits eight independent choices of octet signs, so all $`512\cdot8=4096`$ words are covered.

Let $`S_j(u)=\sum_i(-1)^{u_i}\ell_{j,i}`$ be the correlation on octet $`j`$. Complementing an octet negates its correlation. For each triple take

```math
C=\lvert S_0(t\oplus a)\rvert+\lvert S_1(t\oplus b)\rvert+
  \lvert S_2(t\oplus a\oplus b)\rvert.
```

The best disagreement cost is $`(\sum_i\lvert\ell_i\rvert-\max C)/2`$. The [Turyn decoder](../../src/soft_decision/golay/turyn.cpp) checks the best two distinct words by syndrome and re-encoding.

In analytic mode it includes the other 4,094 words in the tail. The best sign choice alone would underestimate that tail.

<details>
<summary>How can I reconstruct the exact octets?</summary>

Index the packed 24-bit integer from the **least** significant bit. Entry $`i`$ corresponds to chronological wire position $`23-i`$. The lists give octet positions from low to high.

| Octet | Positions |
| --- | --- |
| 0 | `0, 1, 3, 5, 6, 7, 11, 12` |
| 1 | `2, 9, 19, 16, 8, 4, 14, 13` |
| 2 | `10, 17, 20, 21, 15, 23, 22, 18` |

Generate the eight representatives of $`H`$ by XOR combinations of `1b, 2d, 4e` in hex. Use `1e, 2b, 47` for $`T`$.

Add `ff` to each basis for the full subcodes. Their intersection consists of `00` and `ff`.

The complement choices on $`t,a,b`$ map bijectively to the three output complements. XOR all three output signs to recover the sign on $`t`$, then recover the other two. [Golay.lean](../../proofs/bobcat_bounds/BobcatBounds/Golay.lean) proves the partition and the ML identity.

</details>

## 3. Which partial messages can share a trellis state?

At a cut, the prefix of a valid binary word contributes a syndrome that the suffix must cancel. Since addition is XOR, the suffix must be able to produce **that same syndrome**.

Let $`H`$ have rank $`r`$ and order its columns as the trellis reads them. At cut $`t`$ keep just the intersection of the prefix and suffix spans.

```math
\mathcal S_t=\mathrm{span}(H_{\lt t})\cap\mathrm{span}(H_{\ge t}).
```

Together those spans cover the whole column space. The dimension formula gives the number of states at the cut.

```math
\lvert\mathcal S_t\rvert=2^{\mathrm{rank}(H_{\lt t})+
\mathrm{rank}(H_{\ge t})-r}.
```

For a **branch**, choose a prefix syndrome, the bit at $`t`$ and a suffix syndrome so their contributions sum to zero. There are $`r`$ independent constraints. Count the current bit exactly once.

```math
\lvert E_t\rvert=2^{\mathrm{rank}(H_{\lt t})+1+
                         \mathrm{rank}(H_{\gt t})-r}.
```

| Trellis | Largest cut | States summed over cuts | Directed branches |
| --- | ---: | ---: | ---: |
| POCSAG31 | 1,024 | 14,334 | 26,620 |
| POCSAG32 | 2,048 | 12,926 | 21,756 |
| BT15 | 32 | 190 | 316 |
| TC63 | 128 | 6,654 | 13,052 |

The [generated tables](../../src/soft_decision/generated/short_codes.inc) use natural order for POCSAG31 and TC63 and specific permutations for the other two. [`syndrome_cut_ml`](../../proofs/bobcat_bounds/BobcatBounds/Trellis.lean) proves the executed branch formula and the POCSAG32 and BT15 totals.

The separate inclusive-rank sums 14,972 and 220 count a different quantity. The theorem makes no claim that those permutations are optimal.

For the cheapest path, minimize at each merge. To bound competing probability, add path weights with outward rounding.

POCSAG Chase instead tries 64 assignments to six unreliable positions, runs hard correction and deduplicates the results. It can still use the trellis for omitted mass.

## 4. What if polarity or alignment is unknown?

`coset_mask` bit $`i`$ flips chronological wire bit $`i`$. A mask of 1 flips the **first** bit. Leave bits beyond the observed word clear, including bit 63 for TC63 with ignored filler.

For example, `BOBCAT_GOLAY24_COSET_BALANCED` is `0x208104`. Its set bits are 2, 8, 15 and 21, so it XORs the packed M17 word with `20 81 04`. A fixed mask preserves distances and adds no hypotheses.

M17, POCSAG31, POCSAG32 and QR format contain the complement of every word. For these profiles, either `BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE` or `BOBCAT_SHORT_FLAG_POLARITY_INVARIANT` requires a zero leading payload bit on encode.

The half-space alone restricts the soft search to that half of the codebook. With polarity invariance the decoder identifies the complement pair and returns its zero-leading representative. The soft report marks an inverted winner with `BOBCAT_V_POLARITY_FLIPPED`.

Searching both polarities counts as two looks per alignment, including a single call. The [null prior adjustment](01-verification-and-vtc.md#5-when-is-erasure-cheaper-than-choosing) depends on complement symmetry.

Profiles without complement symmetry can search both signs explicitly. The soft decoder merges the lists and includes excess entries in the analytic tail. The half-space flag is illegal for these profiles.

The hard decoder has no orientation flag. For profiles without complement symmetry it tries both orientations when requested, preferring fewer corrections and rejecting equal counts.

[`bobcat_short_decode_batch`](../../src/soft_decision/golay/api.cpp) compares alternative alignments, with one shared reference. It streams chunks of up to 256 looks. The final decision includes the other looks' mass and checks their best competing upper bound for a tie.

<details>
<summary>Does reporting each look require a second search?</summary>

The receiver reads the batch once and re-evaluates the saved winning look. The ordinary path keeps two reductions, one for all looks so far and one excluding the current winner. When a new winner arrives, the full reduction up to that point excludes the new winner.

The M17 Turyn path accumulates upward-bounded weights in 52 base-2³² limbs and subtracts the selected look's contribution at the end. Neither path stores all input LLRs.

Optional 24-byte `bobcat_short_look_t` records are staged privately. The [workspace rules](../SOFT_DECISION.md) cover both modes.

</details>

## 5. Which positions can determine the whole word?

Ordered statistics decoding (OSD) starts with a full-rank binary generator $`G`$ of size $`k\times n`$. Sort the columns by decreasing reliability, accepting each column that increases rank. The resulting **most reliable independent positions** (MRIP) have maximum total weight among bases.

Two strong readings of the same equation still supply only one independent position. After Gauss–Jordan elimination, the selected columns of $`G'=UG`$ form the identity.

Every choice of the $`k`$ pivot bits now specifies exactly one codeword. The recorded row transformation recovers the original message.

### Try a four-bit custom generator

Take rows `1011` and `0111`, packed as bytes `b0 70`. They encode $`(x,y)`$ into $`(x,y,x\oplus y,x\oplus y)`$.

Use Q3 readings `+64 +56 −48 −40`. The most reliable independent pair is the first two positions.

| Pivot bits | Word | Cost in input units | First searched at order |
| --- | --- | ---: | ---: |
| `00` | `0000` | 48 + 40 = 88 | 0 |
| `10` | `1011` | 64 | 1 |
| `01` | `0111` | **56** | 1 |
| `11` | `1100` | 64 + 56 + 48 + 40 = 208 | 2 |

After order one the unseen word must already pay 120 at the pivots. The 56-cost word is uniquely best. With `n = 4`, `k = 2`, `order = 1`, the default policy and 32 known sync readings of `+64`, the decoder returns `40` (the bits `01`), `trials = 3` and `best_metric = 1792` in Q8.

### How large can the search get?

Order $`q`$ visits at most $`\sum_{w=0}^{\min(q,k)}\binom{k}{w}`$ words. A **shell** consists of the choices changing exactly $`w`$ hard pivot bits.

Within a fixed-weight reflected Gray ordering, adjacent choices drop one row and add another. Two row XORs therefore update the running word.

| `BOBCAT_OSD_` preset | Bits (n, k) | Construction | Through order 2 | Through order 3 |
| --- | --- | --- | ---: | ---: |
| `QR1H` | 208, 72 | RS(26,9) | 2,629 | 62,269 |
| `QR2H` | 352, 128 | RS(44,16) | 8,257 | Unavailable |
| `EBCH128` | 128, 64 | eBCH | 2,081 | 43,745 |
| `IL2P15` | 120, 104 | RS(15,13) | 5,461 | Unavailable |

The three RS images use `0x11d`, `fcr = 0` and `prim = 1`.

The BCH generator is `0xa1ab815bc7ec8025` with even extension. Its binary distance is exactly 22. [The preset source](../../src/soft_decision/osd/presets.cpp) checks a weight-22 witness at compile time.

For a preset leave **both** dimensions zero or give the exact pair, and leave `generator` empty. For `CUSTOM` supply $`1\le k\lt n\le512`$, $`k\le128`$ and exactly $`k\lceil n/8\rceil`$ bytes of full-row-rank data. Pack each row separately, MSB first with zero low padding.

The maximum order is three through $`k=101`$, two above it. Order zero is a real one-proposal search.

### When can OSD stop early?

Let $`a_1\le\cdots\le a_k`$ be the pivot magnitudes. After shell $`w\lt k`$, every unvisited word costs at least

```math
B_w=\sum_{i=1}^{w+1}a_i.
```

Equality can certify an ML word but cannot exclude a tie. A unique visited winner strictly below $`B_w`$ is uniquely ML.

Exhausting all shells with a unique winner also suffices. Even a unique ML word needs verification.

[The engine](../../src/soft_decision/osd/engine.cpp) combines the upper mass of visited proposals discarded from the shortlist with an upper mass for unvisited shells. For the latter it takes the tighter of a count-times-maximum bound and a dynamic program that sums pivot choices while giving non-pivots the benefit of perfect agreement.

In ordinary analytic mode, early exit requires both the ML certificate and sufficient evidence. The optional distance bound can also stop a uniquely best **visited** proposal with one extra bit of posterior margin when `odds_bits < 30`. Without a separate ML certificate its result kind is `BOBCAT_SOFT_LIST_CONFIRMED`.

#### How does the optional distance bound charge for non-pivot changes?

`BOBCAT_OSD_FLAG_DMIN_TAIL` applies only to `EBCH128`, `QR1H` and `QR2H`. It requires the analytic sign model, at least 32 nonzero post-scale reference samples, nonnegative reference evidence and the stated conditional independence of payload signs after sync. The decoder adds the sync requirement itself and marks the result experimental.

For BCH count bits. For QR count physical **bytes**, whose symbol distance is 18 or 29.

Suppose the provisional winner already disagrees with the hard input in $`h`$ units. An unseen competitor in shell $`w`$ can cover at most $`w`$ more units with pivot changes. It owes at least

```math
r(w)=\max(0,d_{\min}-h-w)
```

changes in agreeing units using non-pivots.

For BCH take the cheapest $`r(w)`$ agreeing non-pivot bits. For QR take the cheapest such bytes, charging the smallest non-pivot magnitude in each. An all-pivot byte cannot help here.

For pivot magnitudes in bits, the coefficient of $`z^w`$ in $`\prod_i(1+z\,2^{-a_i})`$ sums the relative weights of assignments in shell $`w`$. Multiply by the weight penalty for the extra required changes. Merge weights at or above $`\max(d_{\min}-h,q+1)`$, where the extra charge vanishes.

`compute_dmin_unvisited_hi_q16` uses Q60 accumulators and upward-rounded Q64 multipliers. On overflow it uses a subtraction-free Q16 log-domain calculation. It keeps the tighter of this result and the ordinary upper bound.

[OSD.lean](../../proofs/bobcat_bounds/BobcatBounds/OSD.lean) describes the certificates and byte bound.

[Scalar examples](../../codec_details.md) · [Parallel scoring](../../simd_details.md) · [Next — Trellises](04-viterbi-wava-and-mlse.md)
