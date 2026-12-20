# Chapter 3: Short Block Codes, Turyn Golay ML & Ordered Statistics Decoding

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Short control headers, paging frames, digital-voice headers, and optical/satellite blocks ($`n \le 512`$, $`k \le 128`$) lose $`2\text{--}4\;\mathrm{dB}`$ under hard-decision bounded-distance decoding. Bobcat solves every short-block regime using three exact, patent-free mathematical engines:

1. **Turyn Quotient Walsh-Transform ML** for the M17 Extended Golay $`(24, 12, 8)`$ code (`bobcat_golay_short_*`).
2. **Minimum-Span Reduced Syndrome-Cut Trellises** and exact exhaustive enumerators for the nine remaining short-block profiles (`POCSAG31/32`, `BT15`, `BT_HEC`, `TC63`, `P25_NID`, `DMR_QR16`, `QR_FORMAT`, `QR_VERSION`), plus coset-masked and polarity-aware multi-hypothesis batch sweeps (`bobcat_short_decode_batch`).
3. **Bit-Sliced MRIP + Reflected-Gray Ordered Statistics Decoding (`OSD-0..3`)** for binary images of short RS codes (`QR1H`, `QR2H`, `IL2P15`), CCSDS `eBCH(128, 64)`, and arbitrary full-rank custom binary generators (`bobcat_osd_*`).

These constructions are formalized by Lean 4 theorems **`19–24`**, **`43–47`**, and **`49`**.

---

## 1. The Ten Short-Block Profiles (`bobcat_golay_short`, `bobcat_short_decode_batch`)

Define systematic cyclic encoding $`\mathrm{cyc}(m, g) = (m \ll \deg g) \oplus \mathrm{rem}(m \ll \deg g,\, g)`$ (highest degree transmitted first) and overall even-parity extension $`\mathrm{ext}(w)`$ appending the XOR of all bits in the LSB. Every hard decoder implements bounded-distance decoding (`BDD`) returning the unique codeword within radius $`t`$ or erasing; hard APIs never fall through to soft decoding on fabricated LLRs.

| Profile | $`k \to n`$ | Generator / Construction | Hard Radius $`t`$ | Admissible $`M`$ | Soft-ML / Proposal Method | Mandatory Checks |
|---|---|---|---:|---:|---|---|
| `M17` | `12 -> 24` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0xC75}))`$ | `3` | `4096` | Turyn 512-triple Walsh ML | `SYNDROME \| PARITY \| REENCODE` |
| `POCSAG31` | `21 -> 31` | $`\mathrm{cyc}(m, \texttt{0x769})`$ | `2` | $`2^{21}`$ | Natural syndrome trellis / 64-Gray Chase | `SYNDROME \| SYNC \| REENCODE` |
| `POCSAG32` | `21 -> 32` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0x769}))`$ | `2` | $`2^{21}`$ | 14,972-edge syndrome trellis / 64-Gray Chase | `SYNDROME \| PARITY \| SYNC \| REENCODE` |
| `BT15` | `10 -> 15` | $`\mathrm{cyc}(m, \texttt{0x35})`$ | `1` | `1024` | 220-edge reduced syndrome trellis | `SYNDROME \| REENCODE` |
| `BT_HEC` | `10 -> 54` | 8-bit UAP-seeded HEC (`0xA7`) $`\times 3`$ repeat | maj+HEC | `1024` | Sum triples + exhaustive 1,024-word ML | `CRC \| REENCODE` |
| `TC63` | `56 -> 64` | $`\mathrm{cyc}(m, \texttt{0xC5})`$, inv 7 check bits + `0` fill | `1` | $`2^{56}`$ | 16-coset XOR-shuffle syndrome trellis | `SYNDROME \| PARITY \| REENCODE` |
| `P25_NID` | `16 -> 64` | $`\mathrm{cyc}(m, \texttt{0xCD930BDD3B2B})`$ + DUID parity | `11` | `28672` | Exhaustive 28,672 valid-DUID ML | `SYNDROME \| PARITY \| SYNTAX \| REENCODE` |
| `DMR_QR16` | `7 -> 16` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0x139}))`$ | `2` | `128` | Exhaustive 128-word ML | `SYNDROME \| PARITY \| REENCODE` |
| `QR_FORMAT` | `5 -> 15` | $`\mathrm{cyc}(a, \texttt{0x537}) \oplus \texttt{0x5412}`$ | `3` | `32` | Exhaustive 32-word ML (1-copy pre-combined) | `SYNDROME \| REENCODE` |
| `QR_VERSION` | `6 -> 18` | $`\mathrm{cyc}(v, \texttt{0x1F25})`$, $`7 \le v \le 40`$ | `3` | `34` | Exhaustive 34-word ML (prior $`\log_2 34`$: `{333412, 333411}` Q16) | `SYNDROME \| SYNTAX \| REENCODE` |

Pinned unit-vector smoke fixtures include `M17` $`m = 1 \mapsto \texttt{0x0018EB}`$ (low 12 parity bits for $`m = 2^j`$, $`j = 0..11`$: `8eb, 93e, a97, dc6, 367, 6cd, d99, 3da, 7b4, f68, 63b, c75`), `BT15` $`m = 2^9 \mapsto`$ check bits `11010`, and `DMR_QR16` $`m = 1 \mapsto \texttt{0x0273}`$. For `P25_NID`, only the seven legal DUIDs (`0, 3, 5, 7, 10, 12, 15`) are admissible ($`2^{12} \times 7 = 28672`$ words), appending parity flag `1` for DUID `5` or `10` and `0` for `0, 3, 7, 12, 15`. For `POCSAG31/32` soft paging, the first 32 sign-aligned reference observations serve as the batch sync word `0x7CD215D8` (requiring $`\le 2`$ hard disagreements). Every short profile supports an optional chronological MSB-first `coset_mask` (e.g., M17 balanced coset `0x208104` bounding weights to `4..20` and run lengths to `<= 14`); in `bobcat_short_decode_batch`, Class A complement-closed codebooks ($`c \in \mathcal{C} \iff c \oplus \mathbf{1} \in \mathcal{C}`$, i.e. $`\mathbf{1}`$ lies in the underlying linear difference code: `M17`, `POCSAG31/32`, and ISO-masked `QR_FORMAT`) support `ANTIPODAL_HALF_SPACE` ($`\mathrm{MSB} = 0`$ canonical quotient under exact $`M/2`$ prior), while Class B non-complement-closed codes ($`\mathcal{C} \oplus \mathbf{1} \ne \mathcal{C}`$, e.g. `QR_VERSION`) support `POLARITY_INVARIANT` dual-$`\pm\ell`$ search under joint $`1/(2M)`$ prior and cross-polarity runner-up margin $`d_2 = \min(d_{\mathrm{win},2}, d_{\mathrm{lose},1})`$, folding competing-look likelihood bounds across all $`L`$ looks before `bobcat_verify`.

---

## 2. Extended Golay $`(24, 12, 8)`$ & Turyn 512-Triple Soft-ML

The [NEON scan](../../code_math.md) partitions the same packed keys into two streams and combines their maxima, preserving the tie rule.

### 2.1 Algebraic Invariants (Theorems `19–21`, `24`)

The M17 Extended Golay code $`\mathcal{C}_{\mathrm{M17}} \subset \mathbb{F}_2^{24}`$ has dimension $`12`$, exact minimum distance $`d_{\min} = 8`$, and exact Hamming weight enumerator:

```math
W_{\mathrm{M17}}(z) = 1 + 759\,z^8 + 2576\,z^{12} + 759\,z^{16} + z^{24}.
```

Every codeword weight is divisible by $`4`$ (doubly even), and $`\mathcal{C}_{\mathrm{M17}}^\perp = \mathcal{C}_{\mathrm{M17}}`$ (self-dual). For hard decoding, all $`\sum_{w=0}^3 \binom{24}{w} = 2325`$ weight-$`\le 3`$ error patterns map injectively to distinct 12-bit syndromes (`BobcatBounds.golay_bdd_exact`), implemented via a single 4096-entry syndrome-to-leader lookup table.

### 2.2 Turyn $`T \times H \times H`$ Decomposition in M17 Wire Coordinates (Theorems `22–23`)

Naive soft-ML decoding correlates all $`4096`$ codewords against $`\ell \in \mathbb{Z}^{24}`$. Turyn's construction partitions the 24 integer bit positions (LSB `0` to MSB `23`, wire index $`23 - i`$) into three 8-bit octets $`A_0, A_1, A_2`$ and two 4-dimensional $`(8, 4, 4)`$ extended Hamming subcodes $`H, T \subset \mathbb{F}_2^8`$:

```text
Octet A0 (j=0..7):   0   1   3   5   6   7  11  12
Octet A1 (j=0..7):   2   9  19  16   8   4  14  13
Octet A2 (j=0..7):  10  17  20  21  15  23  22  18

H basis bytes:  0x1B, 0x2D, 0x4E, 0x87    (dim 4, contains 0xFF)
T basis bytes:  0x1E, 0x2B, 0x47, 0x8D    (dim 4, contains 0xFF)
```

Because $`H \cap T = \{\texttt{0x00}, \texttt{0xFF}\}`$, every M17 Golay codeword has a **unique** representation as the triple $`(t \oplus a,\, t \oplus b,\, t \oplus a \oplus b)`$ placed in $`(A_0, A_1, A_2)`$ for $`t \in T`$ and $`a, b \in H`$ (`BobcatBounds.turyn_partition_bijective`).

Critically, because the all-ones vector $`\mathbf{1} = \texttt{0xFF}`$ lies in both $`H`$ and $`T`$, quotienting each 4-dimensional space by $`\{\mathbf{0}, \mathbf{1}\}`$ leaves three 3-dimensional quotients $`\bar{t} \in T/\mathbf{1}`$ and $`\bar{a}, \bar{b} \in H/\mathbf{1}`$ ($`8`$ elements each), while the three discarded complement bits act **independently** as sign flips on octets $`A_0, A_1, A_2`$! For any fixed octet correlation $`S_{A_r}(v) = \sum_{j=0}^{7} (-1)^{v_j} \ell_{A_r[j]}`$, maximizing over the two complements $`\{v, v \oplus \mathbf{1}\}`$ simply takes $`\lvert S_{A_r}(v) \rvert`$ and records the sign!

```text
  24 Q8 LLRs ──► Permute into 3 octets (A0, A1, A2)
                       │
                       ▼ (8 signed Walsh transforms of length 8 per octet)
        S_A0(t^a),  S_A1(t^b),  S_A2(t^a^b)   [ 3 x 64 values ]
                       │
                       ▼ (512 triples: t in T/1, a,b in H/1)
     Maximize  |S_A0(t^a)| + |S_A1(t^b)| + |S_A2(t^a^b)|
                       │
                       ▼ (Restore 3 complement signs, fold analytic tail)
           Global ML Winner + Exact Runner-Ups ──► bobcat_verify
```

**Theorem (Turyn Exact Soft-ML Optimality, `BobcatBounds.turyn_ml_optimal`).** Across all $`4096`$ codewords $`c \in \mathcal{C}_{\mathrm{M17}}`$, minimizing the disagreement cost $`D(\ell, c)`$ is algebraically identical to maximizing the sum of three absolute octet correlations across only $`8^3 = 512`$ quotient triples:

```math
2 \min_{c \in \mathcal{C}_{\mathrm{M17}}} D(\ell, c)
= \sum_{i=0}^{23} \lvert \ell_i \rvert
- \max_{(\bar{t}, \bar{a}, \bar{b}) \in (T/\mathbf{1}) \times (H/\mathbf{1})^2}
\Bigl(
  \lvert S_{A_0}(\bar{t} \oplus \bar{a}) \rvert
+ \lvert S_{A_1}(\bar{t} \oplus \bar{b}) \rvert
+ \lvert S_{A_2}(\bar{t} \oplus \bar{a} \oplus \bar{b}) \rvert
\Bigr).
```

Evaluating the three blocks takes only 24 length-8 butterfly Walsh transforms (fitting entirely inside SIMD vector registers with zero register spills), preserves exact equal-cost ties (`BOBCAT_V_TIE`), and accumulates every non-retained codeword into `omitted_hi` for an exact `COMPLETE` analytic posterior.

---

## 3. Minimum-Span Reduced Syndrome-Cut Trellises (Theorem `49`)

For linear block codes whose parity dimension $`r = n - k`$ is smaller than $`k`$ (such as `POCSAG32` with $`r = 11`$, `BT15` with $`r = 5`$, and `TC63` with $`r = 7`$), Wolf's syndrome trellis achieves exact soft-ML decoding in $`O(n \cdot 2^r)`$ work. Permuting the column processing order dramatically compresses the active state space.

Let $`h_0, \dots, h_{n-1} \in \mathbb{F}_2^r`$ be the columns of the binary parity-check matrix $`H`$ (for cyclic codes, $`h_i = x^{n - 1 - i} \bmod g(x)`$; for extended `POCSAG32`, replace each $`h_i`$ by $`2 h_i + 1`$ and append column $`1`$ for the overall parity bit). Under a column permutation $`\pi`$, a partial prefix syndrome at cut $`i`$ can reach zero at termination if and only if it lies in the intersection of the processed prefix span and the remaining suffix span:

```math
\mathcal{S}_i = \mathrm{span}\!\bigl\{h_{\pi(0)}, \dots, h_{\pi(i-1)}\bigr\}
\;\cap\;
\mathrm{span}\!\bigl\{h_{\pi(i)}, \dots, h_{\pi(n-1)}\bigr\}.
```

If the prefix including column $`\pi(i)`$ has rank $`a_i`$ and the suffix including column $`\pi(i)`$ has rank $`b_i`$, then section $`i`$ contains exactly $`2^{a_i + b_i - r}`$ active directed transitions $`s \to s \oplus b\, h_{\pi(i)}`$ ($`b \in \{0, 1\}`$). Bobcat pins two optimized zero-based permutations verified in Lean (`BobcatBounds.syndrome_cut_ml`):

- **`POCSAG32` (`14,972` total edges vs `65,536` naive):**
  `7, 31, 16, 30, 26, 11, 18, 28, 3, 17, 12, 2, 24, 23, 8, 13, 21, 5, 10, 20, 27, 15, 25, 9, 4, 1, 22, 29, 19, 14, 6, 0`.
- **`BT15` (`220` total edges vs `960` naive):**
  `13, 14, 5, 0, 10, 1, 8, 7, 11, 6, 12, 9, 3, 2, 4`.

`POCSAG31` and `TC63` run in natural order; `TC63` partitions its $`128`$ syndrome states by the high 4 bits into 16 cosets of 8 states using low-3-bit SIMD XOR shuffles (when `uap = BOBCAT_TC63_IGNORE_FILLER`, ignoring trailing CLTU filler bit `63` on decode per CCSDS 231.0-B-4 §3.2 so both `0`- and `1`-filled codeblocks verify identically). Running outward-rounded sum-product on the exact same reduced graph alongside min-sum traceback produces the exact total partition function for analytic omitted-mass certification. For latency-constrained POCSAG links, `BOBCAT_SHORT_CHASE` alternatively flips the 6 least reliable coordinates via 64 reflected-Gray subsets, runs radius-2 BDD, deduplicates, and passes the list through `bobcat_verify`.

---

## 4. Ordered Statistics Decoding (`bobcat_osd`) & CCSDS `eBCH(128, 64)`

### 4.1 Supported Binary Linear Codes & `eBCH(128, 64)` (Theorem `47`)

`bobcat_osd` accepts any full-row-rank binary generator matrix $`G \in \mathbb{F}_2^{k \times n}`$ (`BOBCAT_OSD_CUSTOM`, $`1 \le k \lt n \le 512`$, $`k \le 128`$, zero-padded MSB-first rows) plus four built-in presets:

| Profile | $`(n, k)`$ | Underlying Construction | Exact $`d_{\min}`$ | Max Order |
|---|---|---|---:|---:|
| `BOBCAT_OSD_QR1H` | `(208, 72)` | Binary image of `0x11D, fcr=0, prim=1` `RS(26, 9)` | `18` (byte) | `3` |
| `BOBCAT_OSD_QR2H` | `(352, 128)` | Binary image of `0x11D, fcr=0, prim=1` `RS(44, 16)` | `29` (byte) | `2` |
| `BOBCAT_OSD_EBCH128` | `(128, 64)` | Extended narrow-sense BCH over $`\mathbb{F}_{2^7}`$ (`0x89`) | `22` | `3` |
| `BOBCAT_OSD_IL2P15` | `(120, 104)` | Binary image of `0x11D, fcr=0, prim=1` `RS(15, 13)` | `3` (byte) | `2` |

**`eBCH(128, 64)` Exact Minimum Distance (`BobcatBounds.ebch128_distance_22`):** Over $`\mathbb{F}_{2^7} = \mathbb{F}_2[\alpha]/(\texttt{0x89})`$, taking the cyclotomic closure of narrow-sense consecutive zeros $`\{\alpha^1, \dots, \alpha^{20}\}`$ modulo $`127`$ yields the exact degree-63 generator polynomial `0xA1AB815BC7EC8025` (`ext(cyc(m, g))`). By the BCH bound, 20 consecutive roots guarantee $`d_{\min} \ge 21`$ prior to extension, hence $`d_{\min} \ge 22`$ after even-parity extension. The explicit 64-bit message `0x0080000000000050` encodes to the 128-bit codeword `0x008000000000005040090154300cb42b` of exact Hamming weight `22`, proving $`d_{\min} = 22`$.

### 4.2 Bit-Sliced MRIP Gauss–Jordan Elimination (Theorems `43–44`)

Given proposal reliabilities $`r_0, \dots, r_{n-1} \ge 0`$ (channel $`\lvert \ell_j \rvert`$ for standalone OSD, or final BP posterior totals for hybrid LDPC rescue—never replacing the channel vector used for scoring):

1. Sort column indices $`0..n-1`$ by descending $`r_j`$ (stable ascending wire index on ties).
2. Represent each row of $`G`$ in 64-bit limbs (`word = j / 64`, `bit = j % 64`, unused high bits masked zero) and initialize an accompanying $`k \times k`$ basis-inverse matrix $`U = I_k`$.
3. Scan columns in reliability order. For the next column $`c`$, locate the first row $`p \ge \mathrm{rank}`$ with $`G[p, c] = 1`$. If none exists, column $`c`$ is linearly dependent and skipped; otherwise swap row $`p`$ into row $`\mathrm{rank}`$, record $`I[\mathrm{rank}] = c`$, and XOR row $`\mathrm{rank}`$ out of **every** other row $`q \ne \mathrm{rank}`$ (applying the exact same row ops to $`U`$) using SIMD full-limb XORs plus masked tail limbs.

Upon completing $`k`$ pivots, $`G' = U G`$ satisfies $`G'[:, I] = I_k`$ (`BobcatBounds.mrip_transform_invertible`), wire coordinates stay unpermuted in place, and any candidate pivot assignment $`v \in \mathbb{F}_2^k`$ recovers its original message directly as $`m = v U`$. Because linear independence of columns of $`G`$ forms a vector matroid over $`\mathbb{F}_2`$, the greedy reliability scan is **provably globally optimal**, maximizing $`\sum_{c \in I} r_c`$ over all $`\binom{n}{k}`$ bases (`BobcatBounds.mrip_weight_maximal`).

### 4.3 Reflected-Gray Shells & Sorted-Pivot ML Early Stop (Theorems `45–46`)

Let $`v_0 \in \mathbb{F}_2^k`$ be the **channel** hard decisions on the MRIP set $`I`$, producing the order-0 codeword $`c_0 = v_0 G'`$. For each Hamming weight shell $`w = 1, \dots, q`$ (`order` $`q \in \{0, 1, 2, 3\}`$), Bobcat enumerates all $`\binom{k}{w}`$ information-set error patterns $`e \in \mathbb{F}_2^k`$ in **fixed-weight reflected-Gray order** defined recursively by:

```math
\mathcal{G}(k, w) = \mathcal{G}(k - 1, w) \;\mathbin{\Vert}\; \Bigl(\mathrm{rev}\bigl(\mathcal{G}(k - 1, w - 1)\bigr) \oplus \{k - 1\}\Bigr).
```

Every consecutive pattern within shell $`w`$ differs in **exactly two** pivot coordinates (`BobcatBounds.osd_shell_complete`), so updating the full $`n`$-bit candidate codeword requires only **two SIMD row XORs** (`c_next = c_prev ^ G'[i_out] ^ G'[i_in]`) instead of $`w`$ row XORs! Candidates are scored in SIMD groups of `16 / 32 / 64` against the original canonical `Q8` LLRs, never testing raw noise masks against an uncoded CRC.

| OSD Profile / Configuration | Order 2 Proposals | Order 3 Proposals |
|---|---:|---:|
| `QR1H` `(208, 72)` | `2,629` | `62,273` |
| `QR2H` `(352, 128)` or `TC256` `(256, 128)` | `8,257` | — |
| `IL2P15` `(120, 104)` | `5,461` | — |
| `eBCH(128, 64)` | `2,081` | `43,745` |
| `FT8` unfolded (`k = 91`) | `4,187` | `125,672` |
| `FT8` CRC-folded (`k = 77`) | `3,004` | `76,154` |

**Theorem (Sorted-Pivot ML Early-Stop Sufficiency, `BobcatBounds.osd_ml_stop_sufficient`).** Let $`a_1 \le a_2 \le \dots \le a_k`$ denote the sorted **channel** LLR magnitudes $`\lvert \ell_c \rvert`$ on the MRIP coordinates $`I`$. After exhaustively evaluating all shells of weight $`0, 1, \dots, q`$, every unvisited codeword differs from $`v_0`$ in at least $`q + 1`$ coordinates of $`I`$, so its channel disagreement cost obeys:

```math
D_{\mathrm{unseen}} \ge B_q = \sum_{i=1}^{q+1} a_i.
```

Consequently, if the best visited admissible codeword $`c^\star`$ satisfies $`D(c^\star) \lt B_q`$ strictly (with no earlier tied minimum), then $`c^\star`$ is the **unique global maximum-likelihood codeword** across the entire $`2^k`$-word codebook (including any CRC-constrained subcode, since removing ineligible words cannot reduce the unseen minimum). Moreover, $`(M - L) \cdot 2^{\mathrm{common} - B_q}`$ provides a sound conservative analytic upper bound on all unvisited mass. Early termination requires **both** this ML certificate and `bobcat_verify` acceptance—reaching an order cap alone never certifies optimality.
