# How do the check bytes locate an error?

[Bobcat 2.0.0](../../math.md) · [Companion API](../SOFT_DECISION.md) · [Verification](01-verification-and-vtc.md) · [Next — Short codes](03-short-block-and-osd.md) · [QR grids](07-tpc-and-qr-model2.md)

Take the [five-byte example](../../codec_details.md#4-how-do-you-correct-a-whole-byte). At the two check points 1 and 2, `01 02 03 04 04` evaluates to zero.

Change `03` to `07`. The two evaluations, or **syndromes**, become `04` and `10` in hex.

Their ratio in the byte field is `04`. This identifies the coefficient of $`x^2`$, two positions from the right. XOR the first syndrome into that position to recover `03`.

With several errors we need a polynomial to locate them all.

## 1. Which field and roots should I use?

RS-1B uses one byte per symbol. Choose $`1\le k\lt n\le255`$ and write $`r=n-k`$ for the parity count.

Shortening omits $`255-n`$ leading zeros. The first transmitted symbol is the coefficient of $`x^{n-1}`$.

Use `fcr` from 0 to 254 and `prim` from 1 to 254 coprime to 255. In the polynomial basis let $`\alpha`$ be `02`, $`\beta=\alpha^{\mathrm{prim}}`$ and $`f=\mathrm{fcr}`$. The [field setup](../../src/soft_decision/rs1b/field.cpp) uses

```math
g(x)=\prod_{i=0}^{r-1}(x+\beta^{f+i}),\qquad X_j=\beta^{n-1-j}.
```

Append the remainder of $`m(x)x^r`$ modulo $`g`$ to the $`k`$ message bytes. In characteristic two, adding the remainder cancels it. Both RS decoders return the **entire corrected word**, including these parity bytes.

| Example | Modulus | `fcr` | `prim` | Basis |
| --- | --- | ---: | ---: | --- |
| QR blocks, IL2P RS(15,13) | `0x11d` | 0 | 1 | Polynomial |
| Cimbar RS(155,125) | `0x11d` | 1 | 1 | Polynomial |
| Data Matrix ECC 200, including RS(243,175) | `0x12d` | 1 | 1 | Polynomial |
| CCSDS RS(255,223) | `0x187` | 112 | 11 | Polynomial or CCSDS dual |
| CCSDS RS(255,239) | `0x187` | 120 | 11 | Polynomial or CCSDS dual |

Other lengths are possible within the size limits. Use `BOBCAT_BASIS_POLY` for polynomial coordinates. Only `0x187` supports `BOBCAT_BASIS_CCSDS_DUAL`.

The basis choice affects both data and parity. Framing, scrambling and interleaving outside this word belong to the enclosing protocol.

### Why does the CCSDS dual representation of one look like 7b?

For a polynomial-basis element $`x`$ modulo `0x187`, bit $`j`$ of the dual byte, numbered from the least significant end, is

```math
u_j=\mathrm{Tr}\bigl(x\alpha^{117(7-j)}\bigr),\qquad
\mathrm{Tr}(v)=\sum_{s=0}^7 v^{2^s}.
```

The unit columns `01 02 04 08 10 20 40 80` map to `7b af 99 fa 86 ec ef 8d`. Thus `7b` and `af` represent one and $`\alpha`$.

For example, polynomial `03` maps to `7b ⊕ af = d4`. XOR addition is unchanged.

### How do the four wire representations share one multiplication?

Internally Bobcat can compute in the field defined by `0x11b`. Choose a supported wire polynomial from the table above.

A binary linear map $`F_s`$ changes representation, preserving both addition and multiplication. The map from representation $`s`$ to $`t`$ is $`F_t^{-1}\circ F_s`$.

| Wire representation | Image of $`\alpha`$ | To `0x11b` | From `0x11b` |
| --- | --- | --- | --- |
| `0x11d` | `03` | `ffaacc88f0a0c080` | `ffaacc88f0a0c080` |
| `0x12d` | `09` | `ef18a8fa08980cf0` | `4b98501012368622` |
| `0x187` polynomial | `27` | `9f829abc34466cb8` | `8dfe88e4e27a56fc` |
| `0x187` dual | `27` | `f7fbd03d910e678e` | `5123cccfe1bb45a0` |

Each matrix is written as a hexadecimal 64-bit operand. For output bit $`i`$ take the parity of the input byte AND the corresponding row, starting with the high byte of $`M`$.

```math
F_M(x)_i=\mathrm{parity}
  \bigl(x\mathbin{\&}((M\gg(56-8i))\mathbin{\&}255)\bigr).
```

The identity is `0102040810204080`. The direct polynomial-to-dual map is `c75bf2ef0d6b69fe` and its inverse is `9460b3371c3edd9b`.

Converting `0x187` polynomial to `0x11d` sends `02` to `34`, the 106th power of `02` in that field. The exponent step 11 becomes $`106\cdot11\bmod255=146`$.

[Lean fixtures](../../proofs/bobcat_bounds/BobcatBounds/Fixtures.lean) · [Field proofs](../../proofs/bobcat_bounds/BobcatBounds/GF8.lean) · [Machine implementation](../../simd_details.md)

## 2. Why does an erasure cost one parity byte?

Let $`E`$ be the known erasure positions, $`e=\lvert E\rvert`$, and $`t`$ the number of wrong symbols **outside** those positions. The guarantee is

```math
2t+e\le r.
```

An RS code has minimum symbol distance $`r+1`$. Two different explanations within the budget could differ in at most $`2t+e`$ places, which is too few. Beyond that limit an algebraic decoder can fail or find a different valid word.

### How can known positions be removed?

For received bytes $`y_j`$, compute $`S_i=\sum_j y_j X_j^{f+i}`$ for $`0\le i\lt r`$. A single error of size $`d`$ at $`j`$ contributes $`d X_j^f`$ times the geometric sequence $`1,X_j,X_j^2,\ldots`$.

Form the syndrome polynomial $`S(z)=\sum_i S_i z^i`$ and the erasure locator

```math
\Gamma(z)=\prod_{j\in E}(1+X_jz),\qquad T(z)=S(z)\Gamma(z)\bmod z^r.
```

Multiplication cancels the geometric denominator of each known erasure. Its remaining contribution has degree at most $`e-1`$.

Discard the first $`e`$ coefficients and give $`T_e,\ldots,T_{r-1}`$ to the unknown-error locator. This is a coefficient shift. The discarded coefficients need not be zero.

### How do locations become corrections?

Berlekamp–Massey finds a recurrence for the remaining syndromes. Write its locator as $`C`$.

The inversionless update $`C\gets bC+d z^m B`$ scales by a nonzero backup discrepancy $`b`$ instead of dividing by it. A common nonzero factor in locator and evaluator cancels in the final quotient.

```math
\Lambda=\Gamma C,\qquad \Omega=S\Lambda\bmod z^r,\qquad
d_j=X_j^{1-f}\frac{\Omega(X_j^{-1})}{\Lambda'(X_j^{-1})}.
```

A Chien search tests reciprocal locations in the transmitted range. Forney's formula above applies at simple roots. XOR $`d_j`$ into $`y_j`$.

The [implementation](../../src/soft_decision/rs1b/kernels/engine_common.inl) also checks the root count, coverage of declared erasures and correction budget.

The stored Forney prefactor is $`X_j^{-f}`$. The denominator computed from odd coefficients is $`z\Lambda'(z)`$ at $`z=X_j^{-1}`$. Together they give the factor $`X_j^{1-f}`$ in the formula.

[Algebraic proofs](../../proofs/bobcat_bounds/BobcatBounds/CyclicRS.lean) · [Hard decoder](../../src/soft_decision/rs1b/engine.cpp)

## 3. When does soft RS need 64 trials?

Each word supplies $`8n`$ LLRs in wire order. Use one `bobcat_rx_t` per word. For a batch of 1–4,096 words, `looks` must cover the batch.

Use a common verification policy. The [batch comparison](../../src/soft_decision/rs1b/soft.cpp) permits per-word `llr_scale_q16` and `es_n0_q20` subject to individual validation.

For ordinary RS, pass an empty erasure span or one byte per wire symbol, `00` for known or `ff` for erased. Soft decoding zeros the evidence for caller-erased bytes.

A trial's *additional* erasures only affect its algebraic search. They do not erase inconvenient evidence from final scoring.

Both Chase modes can take an [analytic shortcut](../../src/soft_decision/rs1b/soft.cpp#L793). With no declared erasures and zero syndromes, the hard word already belongs to the code. The decoder credits `BOBCAT_CHECK_REENCODE` without regenerating parity. Otherwise it tries algebraic decoding with the declared erasures. In either case it must bound the mass of competing words before accepting.

If the single candidate passes verification, the report has `trials = 1`, `kind = BOBCAT_SOFT_LIST_CONFIRMED` and `second_metric = INT64_MAX`. The sentinel means no explicit runner-up was scored.

Otherwise the decoder retains up to 30 available bytes in order of increasing weakest-bit magnitude. Equal byte scores favor the earlier wire byte. Within a byte, the first bit attaining the minimum wins. Write $`a=r-e`$ for the remaining erasure budget.

One **trial** means one algebraic input. Several trials can yield the same corrected word.

| `BOBCAT_RS_` mode | Trial indices | Change to the hard input |
| --- | --- | --- |
| `GMD_CHASE` (default) | 0–15 | Erase $`\lfloor i\min(30,a)/15\rfloor`$ weakest available bytes for trial $`i`$ |
| | 16–47 | Try the weakest bit in each of five weakest bytes in all 32 combinations |
| | 48–63 | Erase $`\min(4,a)`$ bytes, then try 16 combinations on the next four |
| `GRAY_CHASE2` | 0–7 | Erase $`2\min(i,\lfloor a/2\rfloor)`$ weakest available bytes |
| | 8–63 | Change one to four of six weak bits in distinct bytes |

There are $`6+15+20+15=56`$ subsets in the last row. Missing dimensions on small words repeat inputs.

The verifier compares distinct valid survivors with an $`8k`$-bit message prior. A word with no surviving proposal is uncorrectable.

### How can the decoder update a trial without rescanning the word?

With $`\Gamma`$ fixed, change one byte by $`d`$. Set $`a_j=dX_j^f`$ and take $`\Gamma_i=0`$ above its degree. The change in $`T`$ obeys

```math
B_0=a_j\Gamma_0,\qquad B_i=X_j B_{i-1}+a_j\Gamma_i,\qquad T'_i=T_i+B_i.
```

One change costs $`O(r)`$ field operations. Consecutive states in a reflected Gray traversal differ in one choice. The decoder can XOR the corresponding precomputed update even when only a subset of traversal states becomes trials.

### How can one proposal bound every other word?

The **support** of a difference is the set of bytes where a rival differs from the proposed word. Its size $`s`$ is at least $`r+1`$.

Fix the support. Any $`s-r`$ of those bytes plus the $`n-s`$ unchanged bytes specify $`k`$ coordinates and therefore at most one RS word. This is the maximum distance separable (MDS) property.

Let $`\delta_{jb}`$ be the log-likelihood gain in bits for changing bit $`b`$ of byte $`j`$ relative to the proposal. Write $`B_j`$ for the largest relative weight of a **different** byte and $`T_j`$ for the sum over its 255 alternatives.

```math
T_j=\prod_{b=0}^{7}(1+2^{\delta_{jb}})-1.
```

For a given support, sum over $`s-r`$ free bytes with factors $`T_j`$. Charge at most $`B_j`$ for each of the remaining $`r`$ determined bytes.

Choosing the largest $`T_j/B_j`$ ratios for the determined positions makes this product smallest. `compute_rs_mds_support_dp_rel_q16` sorts by that ratio and sums over supports by dynamic programming.

A cheaper first bound uses $`m\in\{4,6,8,10,12\}`$. For each flipped bit, cap its baseline log-weight at $`-m`$ and pay the positive excess once across the entire word.

Define $`P_m=\sum_{j,b}\max(0,\delta_{jb}+m)`$. For each $`m`$ the total rival weight relative to the proposal is at most

```math
2^{P_m}\sum_{s=r+1}^{n}\binom ns\,2^{-mr}
   \bigl((1+2^{-m})^8-1\bigr)^{s-r}.
```

`compute_rs_mds_linear_fast_cert_rel_q16` takes the tightest of the five bounds. After the noise test passes, the decoder can refine a weak margin with the support calculation.

After the 64 trials it can also tighten a rejected multi-candidate result by partitioning prefixes of a reliable information set. These bounds affect whether Bobcat delivers the word.

## 4. What if glare affects more bytes than there are check symbols?

`BOBCAT_RS_BIT_ERASURES` applies only to Cimbar RS(155,125) with the exact parameters in section 1. Its soft mask is mandatory.

Use 155 bytes per word, **one bit per wire bit**, MSB first. A one marks an unknown bit. Mark 1–192 bits per word.

Expand the 30 check bytes into a binary matrix $`H`$ with 240 rows and 1,240 columns. For unknown positions $`E`$ and known hard slice $`y_{\bar E}`$, solve

```math
H_E x_E=H_{\bar E} y_{\bar E}.
```

The erased columns must be independent and the remaining equations consistent. After elimination $`240-\lvert E\rvert\ge48`$ check dimensions remain.

Forty missing bits in forty different bytes might therefore be recoverable. The count alone cannot establish rank or protect against arbitrary errors in the known part.

Bobcat verifies regenerated parity and syndrome, then scores with zero weight on erased bits. In analytic mode it completes the erased columns to an independent 240-column set for bounding omitted mass. On success `corrected` counts changed **bytes** relative to the original hard slice.

## 5. How are the QR headers packed?

Use [the short-code API](../../src/soft_decision/golay/syndrome.cpp) for the headers. Set `copies` to 0 or 1 for a single strip, 2 for both.

For a pair, concatenate the two bit strings before padding the last byte. The two fields below are separate examples.

| Field and input byte | Code bits per copy | One copy | Two copies |
| --- | ---: | --- | --- |
| Format 0, `00` | 15 | `a8 24` | `a8 25 50 48` |
| Version 7, `1c` | 18 | `1f 25 00` | `1f 25 07 c9 40` |

Format uses the high five input bits, generator `0x537` and mask `0x5412`. Version uses the high six bits, generator `0x1f25` and values 7–40.

The uniform prior costs five bits for format and $`\log_2 34`$ for version. The latter lies between 333,411 and 333,412 in Q16.

The single-strip distances are seven and eight. Repetition doubles them. The hard decoder tests at most three errors for one copy or six across two.

The ordinary soft ML search includes all legal headers. It can sum corresponding LLRs in 32 bits for ranking while retaining all 30 or 36 observations for the sign normalizer.

For an entire sampled symbol, use [QR Model 2](07-tpc-and-qr-model2.md). Its header extraction, module unmasking, interleaving and joint decision sit above the individual block decoders.

[Scalar examples](../../codec_details.md) · [Next — Short codes](03-short-block-and-osd.md)
