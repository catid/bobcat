# How do product codes and QR symbols use two dimensions?

[Bobcat 2.0.0](../../math.md) · [Companion API](../SOFT_DECISION.md) · [Proofs](06-formal-proofs-map.md) · [Implementation](../../code_math.md) · [Next — general bit FEC](08-general-bit-fec-and-list-search.md)

In a turbo product code (TPC), a bit belongs to **two codes**, its row and its column. In a QR Model 2 symbol, a data module belongs to **one RS block**. The geometry tells you where to send its reading.

[Product layout](#1-how-many-bits-fit-in-a-product-code) · [Two-error solver](#2-how-can-two-syndromes-locate-two-errors) · [Soft iterations](#3-what-does-a-row-pass-to-a-column) · [Verification](#4-how-much-weight-can-unseen-squares-have) · [QR layout](#5-how-many-bytes-fit-in-a-qr-symbol) · [Automatic headers](#6-what-can-the-grid-tell-us) · [Joint decision](#7-when-do-the-bytes-become-visible)

## 1. How many bits fit in a product code?

The [TPC encoder](../../src/soft_decision/tpc/engine.cpp) fills the upper-left $`k\times k`$ square in row order. Encode those rows to length $`n`$, then encode all $`n`$ columns. The result is a packed, MSB-first $`n\times n`$ square.

| `BOBCAT_TPC_` profile | Payload bits | Input bytes | Wire bytes | Scratch |
| --- | ---: | ---: | ---: | ---: |
| `128X128` | 12,769 | 1,597 | 2,048 | 512 KiB |
| `128X128_CRC32C` | 12,737 | 1,593 | 2,048 | 512 KiB |
| `256X256` | 57,121 | 7,141 | 8,192 | 1 MiB |
| `256X256_CRC32C` | 57,089 | 7,137 | 8,192 | 1 MiB |

All four payloads end one bit into the last byte. **Zero the seven low bits.**

The CRC profiles run reflected CRC-32C (`0x82f63b78`, all-one seed and final XOR) over all input bytes, including that padded byte. Insert the 32 result bits MSB first immediately after the payload bits, without a gap.

### Which component code is on the wire?

Each line is a systematic extended BCH code. The first $`k`$ bits carry the message, followed by $`2m`$ remainder bits and one overall even-parity bit.

| n | k | Field | Field polynomial | Binary generator |
| ---: | ---: | --- | --- | --- |
| 128 | 113 | GF(2⁷) | `0x89` | `0x4377` |
| 256 | 239 | GF(2⁸) | `0x11d` | `0x16f63` |

[The tables](../../src/soft_decision/tpc/tables.hpp) use $`\alpha=x`$ modulo the field polynomial. Coordinate zero has the **highest** exponent. Coordinate $`n-2`$ has locator one and the last bit has locator zero.

```math
X_j=\alpha^{n-2-j}\quad(0\le j\le n-2),\qquad X_{n-1}=0.
```

Each component has distance six. A nonzero square has a nonzero row, so at least six columns are nonzero and each has weight at least six. An outer product of two weight-six lines attains 36.

This is the distance of the product code before restricting the data by a CRC.

**Distance 36 does not promise that the iterative decoder corrects every 17-error pattern.** For example, nine flips in a 3 × 3 square give every affected line three errors. A two-error component decoder can stall immediately.

## 2. How can two syndromes locate two errors?

Compute the parity $`p`$ and the first and third power sums for the received line $`y`$.

```math
p=\bigoplus_j y_j,\qquad
S_1=\sum_j y_j X_j,\qquad S_3=\sum_j y_j X_j^3.
```

On the 128-bit line, flip positions 125 and 126 of a valid word. The locators are 2 and 1.

So $`S_1=2\oplus1=3`$, $`S_3=8\oplus1=9`$ and parity stays even. We need a pair whose sum is 3 and whose cubes sum to 9.

| Parity | Syndromes | Correction within radius two |
| --- | --- | --- |
| Even | Both zero | None needed |
| Odd | Both zero | Last bit |
| Odd | $`S_1\ne0,\ S_3=S_1^3`$ | Locator $`S_1`$ |
| Even | $`S_1\ne0,\ S_3=S_1^3`$ | Locator $`S_1`$ and last bit |
| Even | $`S_1\ne0,\ S_3\ne S_1^3`$ | Solve for two nonzero locators |
| Other | Any remaining combination | No solution |

### How does the quadratic solver avoid a scan?

Write the locators as $`x_1,x_2`$. Expanding their sum cubed in characteristic two gives

```math
S_1^3=S_3+x_1x_2 S_1,\qquad
x_1x_2=(S_1^3+S_3)/S_1.
```

Put $`x_1=S_1z`$ and $`x_2=S_1(z+1)`$. This gives the Artin–Schreier equation

```math
z^2+z=D,\qquad D=1+S_3/S_1^3.
```

The binary linear map $`z\mapsto z^2+z`$ has kernel $`\{0,1\}`$. Its image consists of the trace-zero field elements.

A trace test and a fixed linear map give a root when one exists. The other root differs by one.

Multiply back by $`S_1`$ and look up each coordinate in `pos_of`. For the example, $`3^3=15`$ in the field, so the product is $`(15\oplus9)/3=2`$. The roots in locator coordinates are 1 and 2.

The hard decoder checks the original square, then alternates row and column correction. It stops on full validity, a column pass with no flips or the iteration limit. It checks the optional CRC and re-encodes the entire square before returning data.

## 3. What does a row pass to a column?

`half_iterations` is even from 2 to 16. Zero selects 8. `chase_bits` is 3 or 4, with zero selecting 4.

Keep `flags = 0`. One half-iteration processes every line in one direction, starting with rows.

The soft decoder first tries the original hard slice. A valid square with all required checks can go straight to verification. Otherwise [Chase–Pyndiah](../../src/soft_decision/tpc/kernels_common.hpp) works in **Q5** while the original Q8 readings remain available for scoring complete squares.

For Q8 input $`\ell`$, let $`C`$ be the Q5 channel value and $`W`$ the other direction's advice, initially zero.

```math
C=\mathrm{sgn}(\ell)\min\left(511,
\left\lfloor\frac{\lvert\ell\rvert+4}{8}\right\rfloor\right).
```

Add the advice to form $`L=\mathrm{clip}_{[-1022,1022]}(C+W)`$. Pick the $`b`$ smallest values of $`\lvert L\rvert`$, breaking ties by position. Try all $`2^b`$ subsets in reflected Gray order.

For three bits the order is `000 001 011 010 110 111 101 100`. Each step toggles one position $`q`$.

```math
S_1\gets S_1\oplus X_q,\quad
S_3\gets S_3\oplus X_q^3,\quad p\gets p\oplus1.
```

Correct the resulting line algebraically. Score each successful word by summing $`\lvert L_j\rvert`$ where it differs from the original line slice.

At most $`b+2`$ positions differ. A trial flip and a correction at the same position cancel.

### How much confidence does a competitor contribute?

Let $`M`$ be the winning cost and $`M_j`$ the cheapest cost with bit $`j`$ opposite to the winner. Write $`s_j=1-2\hat c_j`$. [The scalar update](../../src/soft_decision/tpc/tpc_kernels_scalar.cpp) subtracts the input when a competitor exists.

```math
d_j=
\begin{cases}
s_j\min(1022,M_j-M)-L_j\quad\text{with a competitor},\\
s_j\beta_h\quad\text{otherwise}.
\end{cases}
```

Damp the new advice before the next direction uses it.

```math
W'_j=\mathrm{clip}_{[-511,511]}
\left(\left\lfloor\frac{\alpha_h d_j+4}{8}\right\rfloor\right).
```

For the [row example](../../codec_details.md#8-why-decode-both-rows-and-columns), $`\hat c_9=0`$, $`L_9=4`$ and $`M_9-M=17-5=12`$. On the first pass $`d_9=12-4=8`$ gives $`W'_9=\lfloor(2\cdot8+4)/8\rfloor=2`$.

If no trial produces a valid line, keep the line slice and send zero advice. The schedules start at half-iteration zero.

| Parameter | First eight passes | Next eight passes |
| --- | --- | --- |
| $`\alpha_h`$, numerator over 8 | 2, 3, 4, 4, 5, 5, 6, 6 | 6, 6, 7, 7, 7, 7, 7, 7 |
| $`\beta_h`$, Q5 units | 12, 16, 20, 24, 28, 32, 36, 40 | 44, 48, 52, 56, 60, 64, 64, 64 |

After rows, test the hard square and the signs of $`C+W'`$. After columns, a valid hard square passing the systematic and CRC checks can stop the iterations immediately. Otherwise test the composite signs and, if needed, try up to two algebraic row-and-column sweeps. It retains at most eight distinct valid squares, preferring CRC success, then lower channel cost, then byte order when the list fills.

A CRC failure can stay on the list but cannot win. The reported trial count is $`1+Hn2^b`$ for $`H`$ completed half-iterations. That counts line trials, including repeated outcomes.

## 4. How much weight can unseen squares have?

The decoder re-encodes each retained square and flags any CRC failure. Only a square that passes all required checks can win. Both analytic bounds use the lowest-cost passing square, even if a cheaper square failed CRC. The score uses the original Q8 readings and prior $`2^{-k^2}`$ even with a CRC. The reported residual rank is zero.

The analytic path first tries a **binary-rank bound**. For the first passing square $`w`$, define the Q8 log-weight change on flipping position $`i`$ by $`d_i=(2w_i-1)\ell_i`$. For each of six thresholds $`t`$ with precomputed Q16 constant $`K_t`$, bound relative rival log-mass by

```math
U=\min_t\left(K_t+256\sum_i\max(0,d_i+t)\right).
```

The thresholds in log-likelihood bits are 4, 5, 7, 9, 11, 13 at size 128 and 5, 6, 8, 10, 12, 14 at size 256. Multiply by 256 for Q8. Add $`U`$ to the leader's upper log-mass.

If verification still rejects, the engine reuses iteration scratch for a two-dimensional bound. It retries the same decision only if the bound improves.

<details>
<summary>How do the two-dimensional bounds exploit distance six?</summary>

Use Q16 flip weights $`256d_i`$. For each line compute two upper bounds and keep the smaller.

**Independent parity positions.** Visit the columns of the check matrix in descending flip weight and choose $`n-k`$ independent columns. The other $`k`$ bits determine the parity bits.

Group subsets of free bits by size 1 through 5 and 6 or more. For size $`s`$, include the best possible contributions from at least $`\max(0,6-s)`$ parity flips.

**Remove two positions.** Order coordinates by weight and remove the two highest-ranked members of each nonzero support. At least four positions remain.

If two remainders matched, the original words would differ in at most four positions, contradicting distance six. Sum over subsets of size at least four among the lowest $`n-2`$ coordinates, then allow the two largest weights for the removed pair.

Apply the independent-position argument again to whole lines. At least six must be active. Use a maximum single-line weight for each dependent line and a sum over alternatives for each free line.

Compute the bound along both axes. Repeat after smoothing rows then columns.

Subtracting $`5a`$ from one log weight and adding $`a\ge0`$ to every other cannot decrease the weight of a valid nonzero support. If it contains the first position, at least five other positions compensate.

Take the least of the four upper bounds. See `eval_tpc_axis_mri_q16` and `compute_tpc_2d_bound_q16` in [the engine](../../src/soft_decision/tpc/engine.cpp).

</details>

## 5. How many bytes fit in a QR symbol?

[QR Model 2](../../src/soft_decision/qr_model2/engine.cpp) supports versions 1–40 and error-correction levels L, M, Q and H. These give **160 geometries**.

The side length is $`D=17+4V`$ modules without a quiet zone. The caller supplies the data codewords, including segment framing and padding.

| Symbol | Side | Total codewords | Blocks | Data per block | Parity per block | Data bytes |
| --- | ---: | ---: | ---: | --- | ---: | ---: |
| 1-L | 21 | 26 | 1 | 19 | 7 | 19 |
| 1-H | 21 | 26 | 1 | 9 | 17 | 9 |
| V5-Q | 37 | 134 | 4 | 2 × 15 and 2 × 16 | 18 | 62 |
| V40-L | 177 | 3,706 | 25 | 19 × 118 and 6 × 119 | 30 | 2,956 |
| V40-H | 177 | 3,706 | 81 | 20 × 15 and 61 × 16 | 30 | 1,276 |

Call `bobcat_qr_model2_geometry` with a specified version, level, `mask_pattern = 0..7` and `flags = 0`. Encoding and plan creation also need fixed geometry. `soft_mode` accepts `BOBCAT_RS_GMD_CHASE` (default when zero) and `BOBCAT_RS_GRAY_CHASE2`.

| `input_kind` | Encoder writes | Soft decoder reads |
| --- | --- | --- |
| `BOBCAT_QR_INPUT_CODEWORD_LLRS` | Interleaved, unmasked RS bytes | Eight LLRs per codeword, MSB first |
| `BOBCAT_QR_INPUT_GRID_LLRS` | One **byte** per module, 0 light and 1 dark | One LLR per module in row order, positive for light |

### How do unequal blocks interleave?

Let $`W`$ be `total_codewords`, $`B`$ the block count and $`r`$ parity bytes per block. The total data length is $`K=W-Br`$. Split by quotient and remainder.

```math
k_1=\lfloor K/B\rfloor,\quad B_2=K\bmod B,\quad B_1=B-B_2.
```

The first $`B_1`$ blocks have $`k_1`$ data bytes each. The last $`B_2`$ have one more. If $`B_2=0`$, the returned `group2_k` and `group2_n` are both zero.

Interleave the first $`k_1`$ bytes across all blocks, then one more byte from each longer block, then $`r`$ parity rounds across all blocks. Every data or parity byte appears exactly once. Each [RS-1B](02-rs1b-and-qr-headers.md) call uses the actual block length, polynomial basis, `0x11d`, `fcr = 0` and `prim = 1`.

## 6. What can the grid tell us?

Only direct `bobcat_qr_model2_decode_soft` on a grid supports the following two options. They operate independently.

| Option | How Bobcat resolves the missing information |
| --- | --- |
| `version = 0` | Match `rx.data.count` to $`(17+4V)^2`$. For V7–V40 score both version strips jointly. The winner must match the inferred size. |
| `BOBCAT_QR_FLAG_AUTO_FORMAT` | Score both format strips together to recover the level and mask. |

When resolving a header, the decoder uses `rx.reference` if supplied. Otherwise it takes 64 sign-adjusted samples from the top-left 8 × 8 finder and separator.

Those samples serve the header checks only. RS blocks use the caller's reference span.

Reserve `BOBCAT_QR_MAX_WORKSPACE_BYTES` (720,896 bytes) for decoding and up to `BOBCAT_QR_MAX_DATA_BYTES` (2,956 bytes) for unknown capacity. On success with either option, `verify.candidate_count` is 1,280, the size of the header index space.

Pass `verify.winner` to [`bobcat_qr_unpack_winner`](../../include/bobcat/soft_decision.h) for the version, level and mask. Query geometry with those values and cleared flags to get the actual byte count.

The packed index is $`32(V-1)+8e+m`$, where $`m`$ is the mask number. The API uses $`e=0,1,2,3`$ for L, M, Q, H. The [format strip](02-rs1b-and-qr-headers.md#5-how-are-the-qr-headers-packed) uses the bit pairs `01`, `00`, `11`, `10` respectively.

<details>
<summary>How does the placement walk undo a mask?</summary>

Reserve the finder and separator areas, timing lines, alignment patterns, dark module, format copies and any version copies.

Start at the bottom right. In each two-column band read the right module first and alternate the vertical direction between bands. Skip timing column 6.

For zero-based row $`i`$ and column $`j`$, let $`a=(ij)\bmod2`$ and $`b=(ij)\bmod3`$. Invert a data bit when the indicated expression is zero.

| Mask | Expression | Mask | Expression |
| ---: | --- | ---: | --- |
| 0 | $`(i+j)\bmod2`$ | 4 | $`(\lfloor i/2\rfloor+\lfloor j/3\rfloor)\bmod2`$ |
| 1 | $`i\bmod2`$ | 5 | $`a+b`$ |
| 2 | $`j\bmod3`$ | 6 | $`(a+b)\bmod2`$ |
| 3 | $`(i+j)\bmod3`$ | 7 | $`((i+j)\bmod2+b)\bmod2`$ |

On input, negate the LLR at each inverted position. Saturate −128 or −32,768 on negation and flag clamping.

The first $`8W`$ positions feed RS. The last 0, 3, 4 or 7 positions carry masked remainder zeros and are ignored on decode.

</details>

## 7. When do the bytes become visible?

With fixed parameters, `policy.looks` must cover all $`B`$ RS blocks. A smaller value gives `BOBCAT_ERR_CALIBRATION`. With either automatic option, Bobcat raises a local copy to at least the selected block budget plus one for each decoded header.

For automatic format the implementation uses the **H** block count for that version when setting this minimum. Some levels have more blocks. For example V7-Q has six and V7-H has five.

Budget for the largest applicable count yourself. **83 looks** covers 81 blocks and two headers for one unknown symbol. Include additional hypotheses if the receiver searches multiple grids.

### Why can apparently good blocks still fail together?

Suppose two blocks each have an error bound of 1%. The chance of at least one error can be as high as 2%. Taking the worse individual bound would still say 1%.

Each accepted component contributes a lower log₂ odds bound $`q_i`$ in bits. For several components, the decoder bounds the probability of any error by adding upper bounds, including the decoded headers.

```math
E=\sum_i\frac{1}{1+2^{q_i}},\qquad
q_{\rm joint}=\log_2(1/E-1)\quad(0\lt E\lt1).
```

The integer calculation rounds error upward and odds downward. If $`E\ge1`$ or the joint odds fall below the policy threshold, the entire symbol fails. This union bound requires no independence between components.

For $`N`$ components, false-accept budget $`F`$ and effective looks $`L`$, the multi-component report gives the conservative base-two exponent

```math
-F-\lceil\log_2 L\rceil+\lceil\log_2 N\rceil.
```

A single component retains its own odds and false-accept bound. The aggregate best metric sums component costs. The second adds the smallest available rival gap, or is `INT64_MAX` if none is available.

Fixed geometry reports one candidate with winner zero. The `corrected` field adds changed RS **bytes** and any changed header **bits**.

<details>
<summary>Why do three bad modules give two corrections?</summary>

Use the [V5-Q example](../../codec_details.md#9-how-does-a-qr-grid-become-bytes) with mask 3. Encode 62 data bytes `00 01 … 3d` into a grid. Assign Q3 samples +96 to light modules and −96 to dark ones, except at these zero-based coordinates.

| Row, column | Sent | Sample | What changes? |
| --- | --- | ---: | --- |
| 8, 0 | Light | −1 | One format bit |
| 36, 36 | Dark | +1 | First bit of the first RS byte |
| 36, 35 | Light | −1 | Second bit of the same byte |

Use the default policy with `looks = 83`, an empty reference, `version = 0` and `BOBCAT_QR_FLAG_AUTO_FORMAT`. The decoder restores the 62 bytes and reports `winner = 147`, since 4 × 32 + 2 × 8 + 3 = 147.

All three weak sign disagreements contribute to `best_metric = 96` in Q8. The two RS differences count as **one byte**, so `corrected = 2`. Four blocks and one header give `pfa_bound_log2 = −24` from −20 − 7 + 3.

</details>

**No partial payload is returned.** Only after all checks pass does the decoder concatenate the systematic prefixes in block order and commit the data and report together.

[Back to the equation index](../../math_details.md) · [Worked example](../../codec_details.md#9-how-does-a-qr-grid-become-bytes)
