# How can a receiver use parity checks and repeat transmissions?

[Bobcat 2.0.0](../../math.md) · [Companion API](../SOFT_DECISION.md) · [Trellises](04-viterbi-wava-and-mlse.md) · [Next — Proofs](06-formal-proofs-map.md) · [Scalar guide](../../codec_details.md)

Take the check `a ⊕ b ⊕ c = 0`. The incoming scores in decoder units are `+10, −8, +2`. The first two bits look different, so the check tells the third bit to be **one**, with strength limited by the weaker of 10 and 8.

With normalization 7/8 the check sends `−7` to `c`. Its total becomes `+2 − 7 = −5`. The next check touching `c` can use the new sign immediately.

## 1. How does layered min-sum update a row?

A low-density parity-check (LDPC) code has a sparse binary check matrix.

A row specifies a parity check. A column specifies a bit. A one connects them with an edge.

The [HF decoder](../../src/soft_decision/ldpc/engine.cpp) keeps a total $`T_v`$ per bit and a message $`e_{cv}`$ per edge. Start messages at zero. For a transmitted bit, initialize the total from its signed Q8 LLR.

```math
T_v=\mathrm{clip}_{[-127,127]}
\left(\mathrm{RNE}(\ell_v/32)\right).
```

RNE rounds to nearest, ties to even. Start a shortened one at −16,384. These positions participate in the checks but contribute no observation to the likelihood.

### Why subtract the stored message?

A check needs to hear what the *other* checks and the receiver say. Before updating row $`c`$, remove its own stored contribution at each neighbor and clip a copy.

```math
d_v=T_v-e_{cv},\qquad x_v=\mathrm{clip}_{[-127,127]}(d_v).
```

Gather the whole row first. With $`s(0)=+1`$ and $`s(x)`$ otherwise the sign of $`x`$, send each bit the signed minimum over its **other** neighbors.

```math
e'_{cv}=\left(\prod_{j\in N(c)\setminus\{v\}}s(x_j)\right)
\left\lfloor\alpha\min_{j\in N(c)\setminus\{v\}}\lvert x_j\rvert\right\rfloor,
\qquad T'_v=d_v+e'_{cv}.
```

Use the **unclipped** difference for the new total. [The row kernel](../../src/soft_decision/ldpc/kernels_common.hpp) keeps the two smallest magnitudes with multiplicity. If two neighbors have magnitude 2, excluding either still leaves a minimum of 2.

Visit rows in ascending order. After each sweep slice negative totals to one and check the syndrome.

Stop the search at the first word that also passes the outer checks and reproduces its transmitted bits on re-encoding. Then evaluate its evidence.

<details>
<summary>How much room do the totals need?</summary>

The [16 parent graphs](../../src/soft_decision/ldpc/graphs_data.inc) have 4–14 bits per check and at most 54 checks per bit. A conservative bound for a transmitted bit is $`127+54\cdot127=6{,}985`$.

Even a shortened one stays between −23,242 and −9,526. Signed 16-bit totals suffice.

The check messages use signed bytes. The scale $`\alpha`$ is 3/4 on TC128, TC256 and TC512 and 7/8 elsewhere in this family. The largest graph has 8,192 bits and 25,474 edges.

</details>

## 2. Which length goes in the receiver?

Set `rx.data.count` to the **wire** column below. User bits exclude the outer check.

Parent dimensions include any shortened bits. `order` is the maximum permitted rescue order in the table, with zero meaning belief propagation (BP) alone.

| ID | `BOBCAT_LDPC_` suffix | Parent (n, k) | Wire | User | Fixed ones | Max order |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | `FT8` | 174, 91 | 174 | 77 | 0 | 3 |
| 2 | `MSK80` | 128, 80 | 128 | 72 | 0 | 3 |
| 3 | `MSK90` | 128, 90 | 128 | 77 | 0 | 3 |
| 4 | `FST101` | 240, 101 | 240 | 77 | 0 | 3 |
| 5 | `FST74` | 240, 74 | 240 | 50 | 0 | 3 |
| 6 | `TC128` | 128, 64 | 128 | 64 | 0 | 3 |
| 7 | `TC256` | 256, 128 | 256 | 128 | 0 | 2 |
| 8 | `TC512` | 512, 256 | 512 | 256 | 0 | 0 |
| 9 | `HRA56` | 112, 56 | 112 | 56 | 0 | 2 |
| 10 | `HRA112` | 224, 112 | 224 | 112 | 0 | 2 |
| 11 | `C2_128_256` | 256, 128 | 256 | 128 | 0 | 2 |
| 12 | `C2_256_512` | 512, 256 | 512 | 256 | 0 | 0 |
| 13 | `HRAB396` | 504, 396 | 504 | 396 | 0 | 0 |
| 14 | `H2064_516` | 2,580, 2,064 | 2,580 | 2,064 | 0 | 0 |
| 15 | `C2_1024_2048` | 2,048, 1,024 | 2,048 | 1,024 | 0 | 0 |
| 16 | `C2_4096_8192` | 8,192, 4,096 | 8,192 | 4,096 | 0 | 0 |
| 17 | `DATAC0` | 256, 128 | 256 | 112 | 0 | 2 |
| 18 | `DATAC1` | 8,192, 4,096 | 8,192 | 4,080 | 0 | 0 |
| 19 | `DATAC3` | 2,048, 1,024 | 2,048 | 1,008 | 0 | 0 |
| 20 | `DATAC4` | 2,048, 1,024 | 1,472 | 432 | 576 | 0 |
| 21 | `DATAC13` | 512, 256 | 384 | 112 | 128 | 0 |
| 22 | `C2_2020` | 504, 396 | 420 | 312 | 84 | 0 |

For example, DATAC4 forms 432 payload bits, 16 CRC bits and 576 fixed ones. It sends the first 448 bits and all 1,024 parity bits.

The decoder inserts the ones between them. Do not supply LLRs for those positions.

[Graph definitions](../../src/soft_decision/ldpc/graphs.cpp) map IDs 17–22 to parents 11, 16, 15, 15, 12 and 13. The first eight parents use dense generator rows. The Codec2 parents use running XORs of the systematic neighbors to form parity.

### Which frames need sync or a CRC?

IDs 1–5 and 17–21 require a nonzero reference observation after scaling and a nonnegative lower reference score. The same applies when a caller requests `BOBCAT_CHECK_SYNC` on another graph.

| Profile | [Outer check](../../src/soft_decision/ldpc/crc.cpp) | Additional constraint |
| --- | --- | --- |
| FT8 / FT4 LDPC | CRC-14 `0x2757` after 5 zero bits | Nonzero payload |
| WSJT-X MSK144 `MSK80` | Twice the low seven bits of `nhash` on nine payload bytes | `BOBCAT_CHECK_SYNTAX`, residual rank zero, permuted systematic columns |
| WSJT-X MSK144 `MSK90` | CRC-13 `0x15d7` after 6 zero bits | Nonzero payload |
| FST101 and FST74 | CRC-24 `0x00065b` | Nonzero payload |
| FreeDV DATAC profiles | CRC-16 `0x1021`, seed `0xffff` | CRC precedes fixed ones |
| IDs 6–16 and 22 | None | Syndrome and re-encoding still required |

These are coding profiles. The caller handles waveform processing, scrambling and framing outside the indicated bits.

## 3. What happens when BP cannot deliver a frame?

Choose `iterations = 1..32` or zero for **25**. A positive `order` reserves a second look even when the first one succeeds. With `looks` below two the call returns `BOBCAT_ERR_CALIBRATION`.

If BP has no usable candidate or verification rejects it, rescue selects a most reliable independent set of columns. It ranks by the magnitude of $`z_j=\ell_j+8T_j`$ capped at 65,535 and uses the sign of $`z_j`$ as the pivot decision. Equal magnitudes favor larger original channel magnitude, then the lower column index. TC128 at order three uses $`z_j=\ell_j`$.

**Only the original channel observations score the resulting words.** The BP totals help choose where to look. Counting them again as independent measurements would inflate the evidence.

| Pivot search | Logical proposals through order three |
| --- | ---: |
| FT8 with 91 pivots | 1 + 91 + 4,095 + 4,960 = 9,147 |
| FT8 with CRC folded into 77 pivots | 1 + 77 + 2,926 + 4,960 = 7,964 |
| TC128 with 64 pivots | 1 + 64 + 2,016 + 41,664 = 43,745 |

Order one stops after singles and order two after pairs. At order three, IDs 1–5 propose triples only among the weakest 32 pivots. TC128 proposes all triples.

The `trials` count includes one for a BP word that passed the outer checks and re-encoding, plus any OSD proposals. Early CRC or syntax filters can avoid scoring many proposals.

Analytic verification bounds the weight of words that could be missing. For a close decision, [the engine](../../src/soft_decision/ldpc/engine.cpp) can examine additional combinations just to tighten that bound. These calculations never add a new winner to the shortlist.

<details>
<summary>Can the same hard bits lead to three different outcomes?</summary>

With `BOBCAT_LDPC_TC128`, encode `01 23 45 67 89 ab cd ef`. The encoder appends `57 b9 3e e3 c0 84 ba 54`.

Try `iterations = 25`, `order = 3`, the default policy with `looks = 2` and an empty reference. Give all 128 Q3 samples the correct sign and the same magnitude.

| Magnitude | Sweeps | Trials | Result |
| ---: | ---: | ---: | --- |
| 16 | 1 | 43,746 | Withheld. The posterior bound falls short. |
| 32 | 1 | 43,746 | Delivered after rescue |
| 64 | 1 | 1 | Delivered from BP |

All three hard slices already satisfy the parity checks. The first two cases need the OSD calculation to account more closely for rival words. On rejection, read `trials` from the scratch diagnostic.

</details>

`fold_crc = 1` is specific to FT8. It composes the CRC with the generator and restricts both encode and decode to the supported WSJT-X Type 1 syntax.

The verifier sees `BOBCAT_V_FOLDED`, the syntax check and zero residual CRC rank. The code already used those 14 equations.

## 4. How does Bobcat handle an impulse across many tones?

`bobcat_vara_hf_qrn` processes 1–512 symbols, each with 1–256 tones and 5–64 pilot residuals. The product of symbols and tones must be at most 32,768.

Supply signed Q12 arrays in symbol order. Set $`1\le v_{\rm floor}\le v_{\rm nom}\le 2^{28}`$ in Q24.

The [QRN transform](../../src/soft_decision/vara_hf/engine.cpp) takes the **lower median** $`r`$ of the widened absolute pilot residuals. With nine pilots this is the fifth smallest magnitude. A single large spike has little influence.

```math
v=\min\left(2^{32}-1,\max\left(v_{\rm floor},
  \mathrm{RNE}(s_P r^2/2^{20})\right)\right).
```

The Q20 factors `kQrnPilotScaleQ20` normalize the squared order statistic under a Gaussian model. For nine pilots $`s_9=1{,}910{,}338`$. Bobcat reports $`v`$ in the variance array **even when it blanks the symbol**.

If $`4v\gt81v_{\rm nom}`$, every tone gets LLR zero. Equality still passes. Otherwise limit the magnitude of the matched value $`y`$ to $`a=4096+3\lfloor\sqrt v\rfloor`$ and compute a signed Q8 reading.

```math
\ell=s(y)\min\left(4096,\mathrm{RNE}\left(
\frac{1549082005\min(\lvert y\rvert,a)}{512v}
\right)\right).
```

When the multiplier is at least one the output already saturates by magnitude 4,096. The implementation can use that smaller input cap.

At variance 738 even magnitude one saturates. At 739 it rounds to 4,094.

## 5. Which bits does each retransmission carry?

The `bobcat_vara_hf_*` functions implement **BHF1**, Bobcat's open HF profile. Both peers need this wire format. The function prefix makes no compatibility promise for a proprietary modem.

Pick $`k`$ from 128, 256, 512, 1,024 or 2,048. The mother word has $`4k`$ bits.

Its systematic part holds a fixed 48-bit DATA header, $`k-80`$ payload bits and CRC-32C. The header uses `rv = repeat = 0` throughout the data session so every round observes the same codeword.

| Field in transmission order | Bits | Value |
| --- | ---: | --- |
| Prefix, kind | 2 + 2 | `01`, then DATA, NAK or ACK as 0, 1 or 2 |
| Session, sequence | 16 + 16 | Caller-selected, each 0–65,535 |
| Lift, rate | 3 + 3 | Indices 0–4 |
| Redundancy version, repeat | 3 + 3 | `rv = 0..4−rate` and `repeat = 0..3` |

Let $`q`$ be the rate index for 7/8, 3/4, 1/2, 1/3 or 1/4 in that order. Define the cumulative parity lengths

```math
D=(\lceil k/7\rceil,\lceil k/3\rceil,k,2k,3k).
```

Round zero sends all $`k`$ systematic bits, then the first $`D_q`$ parity bits. Round $`i\ge1`$ sends systematic quarter $`i-1`$, then parity in the half-open interval $`[D_{q+i-1},D_{q+i})`$. Repeating a round sends identical bits.

For $`k=128`$ at rate 7/8 this gives **147, 56, 117, 160, 160 bits**. The first two rounds observe 128 + 43 distinct positions. The extra 32 observations in the second round strengthen the first quarter.

### How are the parity blocks built?

Use $`Z=k/8`$. Split the input into eight blocks $`u_b`$.

Starting with $`p_{-1,t}=0`$, compute 24 blocks of length $`Z`$. Each adds three cyclic shifts to its predecessor.

```math
p_{r,t}=p_{r-1,t}\oplus
\bigoplus_{j=0}^{2}
u_{(r+d_{\lfloor r/8\rfloor,j})\bmod8,\ (t+S_{r,j})\bmod Z}.
```

The offsets are (0, 1, 3), (0, 2, 5), (0, 3, 7). See `kQcShifts` for $`S`$ and `kQcRowOrder` for serialization in [the encoder](../../src/soft_decision/vara_hf/engine.cpp). The order is 7, 3, 5, 1, 6, 2, 4, 0, then 8 through 23.

The data CRC uses `0x1edc6f41` with all-one initial and final XOR values, MSB first. A control word instead protects the actual round header with CRC-16 `0x1021`, seed `0xffff`, then encodes the resulting 64 bits into 128.

### How much evidence does a session require?

Both control and bulk require `fa_bits ≥ 24` and `odds_bits ≥ 20`. Control needs a nonzero reference after scaling and a nonnegative reference score.

| Operation | Minimum `looks` | Further restriction |
| --- | ---: | --- |
| `BOBCAT_CONTROL_WAVA` | 1 | Winner must occur among the K = 9 wrap-around proposals |
| `BOBCAT_CONTROL_EBCH` | 2 | Winner must rank in the first 64 OSD proposals by cost and tie order at the applicable order |
| Bulk, `k = 128` | 8 × (5 − rate) | BP and order-two rescue available |
| Other bulk sizes | 4 × (5 − rate) | BP only |

Control verification scores **every legal round** for the specified session, sequence, lift and rate. There are $`3\cdot4\cdot(5-q)`$ choices.

The eBCH check tests membership through order two for at most two pivot changes and through order three for three. More changes fail.

### What must survive between rounds?

1. Initialize a separate, immovable, 64-byte-aligned state. For `k` information bits, `bobcat_vara_hf_state_bytes` reserves `512 + 32k` bytes. `bobcat_vara_hf_init` pins the policy. On combine, use `rx.policy = NULL` to inherit it or supply byte-identical contents.
2. Start with DATA `(rv, repeat) = (0, 0)`. Increment the repeat by one or advance one redundancy version and reset the repeat to zero. Duplicate and out-of-order calls leave state intact.
3. Supply real sync observations **on every combine**. A round with no nonzero scaled reference can be stored but prevents verified delivery for that state. The accumulated reference lower bound must be nonnegative.
4. Decode without consuming the state. A successful combine stands even when decoding subsequently fails. `bobcat_vara_hf_ack` decodes again and requires an exact match to the caller's independent trusted payload before writing the 16-byte ACK.

Each mother coordinate accumulates signed 32-bit Q8 sums with at most eight systematic or four parity visits. Bobcat also retains the total absolute input and the likelihood constants. For a proposed bit $`b`$ the combined disagreement is

```math
D(b)=\frac{\sum_i\lvert x_i\rvert-(1-2b)\sum_i x_i}{2}.
```

The decoder tests the initial hard systematic bits and up to 25 BP sweeps. Early exit requires two successive valid sweeps with all active checks satisfied and identical hard data, totals and edge messages. Each distinct candidate is re-encoded and scored.

If BP gives `BOBCAT_ERR_UNCORRECTABLE` or `BOBCAT_ERR_REJECTED_UNVERIFIED` at $`k=128`$, the fixed header and CRC leave 48 free bits. The order-two rescue has $`1+48+\binom{48}{2}=1{,}177`$ proposals. Verification uses a payload prior of $`2^{-48}`$.

## 6. What do the wireless adapters accept?

The [wireless engine](../../src/soft_decision/wireless/engine.cpp) requires sync evidence in addition to the frame checks below. Supply at least one nonzero post-scale reference and a nonnegative reference lower bound. ADS-B and RFID Query use a zero CRC residue for both the CRC and re-encoding flags. ADS-B has extra requirements.

### Experimental ADS-B

Set `BOBCAT_EXPERIMENTAL_ADSB` in **both** context and parameters. The encoder accepts 11 bytes with DF 17 or DF 18 and CF zero for DF 18. It checks any configured 24-bit address and appends Mode S parity (`0xfff409`).

Decoding returns all 14 bytes.

- Use `BOBCAT_NO_INDEX` for an unknown address and for `burst_start` when `burst_bits = 0`.
- Supply 112 LLRs and a naturally aligned `int16_t sums[112]` of signed Q12 pulse-pair sums. Pass `{ sums, sizeof sums }` (exactly 224 bytes) as `sums_q12` for direct decoding or `aux` for a plan. At least 96 sums outside a declared burst must lie in [2,048, 6,144].
- Supply at least 16 reference samples. Set `fa_bits ≥ 24`, `odds_bits ≥ 10` and `looks ≥ 1`.
- The solver uses the weakest 14 positions or a declared contiguous burst of 1–16 positions with zeroed LLRs. It requires consistency, nullity at most six and at least eight residual check dimensions.
- Two or more changes from the original hard slice, including burst changes, require `track_confirmed = 1` and a matching known address. Explicit `BOBCAT_CHECK_TRACK` imposes this even for zero or one change.
- An equal best and second raw cost vetoes delivery. A winner with over four changes outside the burst also fails. That limit does not remove rivals from the likelihood sum.

The full binary Mode S code has distance six. A received word can sit three changes from two codewords. [The ambiguity proof](06-formal-proofs-map.md) explains why syndrome alone cannot choose one.

### BLE Coded PHY

Pass 16–2,056 PDU bits in whole octets, channel 0–39, a 24-bit `crc_init` and spreading $`S`$ of 2 or 8. The chip count is $`296+S(\mathrm{pdu\_bits}+27)`$.

The first block carries the access address least-significant bit first, coding indicator (`10` for 2, `00` for 8) and three zeros. It always uses eight chips per input bit. Block two serializes each PDU octet least-significant bit first, appends CRC-24 `0x00065b`, whitens the body and CRC, then adds three zero tail bits.

Both blocks use K = 4 with masks `0x0f, 0x0d`. The eight-chip mode maps each coded bit to `0011` or `1100`.

The decoder checks block one and grows the second list through 1, 8, 16 and 32 up to the chosen cap. Zero selects one.

The length octet must equal PDU bytes minus two. For access address `0x8e89bed6` or channel 37–39, the low nibble of the first octet must be at most eight. Otherwise the low two bits must be nonzero.

A CRC and syntax pass can stop expansion if the frontier is empty or its next cost exceeds or equals the best fully valid cost plus $`256(\mathrm{odds\_bits}+6)`$. The final decision scores the original chip observations in a single look.

### UHF RFID Gen2

| Profile | Encode | Decode |
| --- | --- | --- |
| `BOBCAT_RFID_EPC` | 14 bytes of PC and EPC, PC length six words and XPC bit clear, complemented CRC-16 `0x1021` | 256 half-symbol LLRs, [FM0 or Miller](04-viterbi-wava-and-mlse.md) with `data_bits = 128` and list 1, 2, 4, 8 or 16, residue `0x1d0f` |
| `BOBCAT_RFID_QUERY` | 17 bits starting `1000`, zero low padding, CRC-5 `0x09` | 22 PIE LLRs, all `line` fields zero, hard slice and check only |

Query delivers 17 bits in three bytes. It makes no attempt to repair a failed CRC.

Its prior counts 13 freely chosen bits. EPC uses 106.
