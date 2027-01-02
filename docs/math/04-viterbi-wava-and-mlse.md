# Which path through the encoder fits the readings?

[Bobcat 2.0.0](../../math.md) · [Companion API](../SOFT_DECISION.md) · [Short codes](03-short-block-and-osd.md) · [Next — LDPC and HARQ](05-ldpc-and-harq.md) · [Vector implementation](../../simd_details.md)

The standards parameter `constraint` counts the current bit as well as the memory bits. A constraint length of four therefore gives eight states. The [general bit trellis](08-general-bit-fec-and-list-search.md#trellis) specifies memory directly.

Suppose the last two output readings are `+6, −2` in the same units. The hard pair is `01`. A branch emitting `00` costs 2, `01` costs 0, `10` costs 8 and `11` costs 6.

The [one-bit example](../../codec_details.md#6-what-if-the-encoder-has-memory) ends with two paths into state zero. The one from state four has spent 5 and emits `01`. The one from state zero has spent 1 and emits `00`.

**Keep the second path**, with cost 3. Every legal continuation is available to both, and the first will always cost two more.

<details>
<summary>Can I reproduce the scores at the API?</summary>

Use `BOBCAT_TRELLIS_RAW`, `constraint = 4`, `data_bits = 1`, `g0 = 3`, `g1 = 13`, `BOBCAT_ZERO_TAIL`, `period = puncture = 1` and `list = 2`. Leave other fields zero. Input bytes `00` and `80` encode to `00` and `e5` respectively.

Pass the Q8 array `256, 256, 256, −256, 256, 256, 1536, −512`. The report costs are 768 and 1,280. Dividing by 256 gives 3 and 5.

The default policy with no reference withholds the answer. In a test with 24 independent known-bit readings of +2,048 Q8, the decoder delivers `00` with `verify.log_post_ratio = 131063`. That is just under two bits of odds after accounting for the alternative and noise.

</details>

## 1. What does a state remember?

A rate-½ convolutional encoder remembers the last $`K-1`$ input bits. There are $`S=2^{K-1}`$ states.

In state $`s`$ with new bit $`b`$, form $`v=2s+b`$. Bit zero of each generator mask selects the current bit.

```math
y_i=\mathrm{parity}(v\mathbin{\&}g_i)\oplus\mathrm{inv}_i
\quad(i=0,1),\qquad
s'=v\mathbin{\&}(S-1).
```

Emit $`y_0`$ then $`y_1`$. The low two bits of `invert` select the outputs to complement. Both generators must be nonzero and fit in $`K`$ bits, at least one must use the highest bit, and their polynomial gcd over GF(2) must be one.

**Puncturing** deletes selected outputs. Read the low bit of `puncture` first, then repeat the pattern of `period` bits. A one keeps an output.

The period is 1–64, the mask is nonzero and unused high bits must be zero. Set both fields to one for an unpunctured stream.

Count the set bits over the first $`2T`$ mask positions, including flush steps. Pass exactly that many LLRs with no placeholders. A missing branch coordinate contributes zero cost.

[Validation](../../src/soft_decision/viterbi/engine.cpp) requires a positive count within `BOBCAT_MAX_OBSERVATIONS`.

### Where does the path start and end?

| Termination | `start_state` field | Steps $`T`$ | Allowed end |
| --- | --- | --- | --- |
| `BOBCAT_ZERO_TAIL` | 0 | `data_bits + K − 1` | 0 after forced zero inputs |
| `BOBCAT_TRUNCATED` | Any state below $`S`$ | `data_bits` | Any state |
| `BOBCAT_TAIL_BITING` | 0 | `data_bits` | Same as the actual start |

For tail biting the encoder loads the last $`K-1`$ chronological message bits as its initial state. The zero in the parameter field is required even when that state is nonzero. The message must contain at least $`K-1`$ bits.

### Which combinations are legal?

`data_bits` counts input to the convolutional code. It includes any outer check bits. Use 1–10,240.

A zero `list` means one except for concatenated CCSDS, where it means 32.

| `BOBCAT_TRELLIS_` profile | Constraint and termination | `data_bits` | Effective list |
| --- | --- | --- | --- |
| `RAW` | K = 4, 5 or 7, zero tail or truncated | Caller chooses | 1, 2, 4, 8, 16, 32 |
| `RAW` | K = 4, 5, 7 or 9, tail biting | At least K − 1 | 1 |
| `M17_LSF` | K = 5, zero tail | 240 | 1, 2, 4, 8, 16, 32 |
| `CCSDS_RS` | K = 7, zero tail or truncated | 2,040 × interleave | 32 |

Only `CCSDS_RS` uses nonzero `interleave`. Set it to 1–5.

For `RAW` choose the generators and puncture pattern. The two framed profiles have fixed settings given below.

<details>
<summary>Check generator order with a one-bit impulse</summary>

Encode the single input bit `1` (packed byte `80`), K = 7, zero tail, `RAW`, `period = puncture = 1`. The seven steps produce 14 bits. Two low pad bits complete the last byte.

| Convention in the [tests](../../tests/viterbi/kat.cpp) | `g0` | `g1` | `invert` | Packed output |
| --- | --- | --- | ---: | --- |
| CCSDS | `0x4f` | `0x6d` | 2 | `ba 48` |
| DSN | `0x6d` | `0x4f` | 1 | `75 84` |
| WLAN | `0x6d` | `0x4f` | 0 | `df 2c` |
| DVB-S | `0x4f` | `0x6d` | 0 | `ef 1c` |

The same test covers M17 stream and packet examples with K = 5, generators `0x19, 0x17`, no inversion and zero tail. For 144 bits, period 12 with mask `0x7ff` gives 272 outputs. For 206 bits, period 8 with mask `0x7f` gives 368.

</details>

## 2. Why can a decoder forget a losing prefix?

Let $`M_t(p)`$ be the best cost to reach state $`p`$. For each possible pair compute the branch metric $`d_t`$ once, by summing the absolute Q8 readings that disagree with kept output bits. The two predecessors of $`s'`$ are $`p_0=\lfloor s'/2\rfloor`$ and $`p_1=p_0+S/2`$.

```math
c_i=M_t(p_i)+d_t(p_i,s'),\qquad M_{t+1}(s')=\min(c_0,c_1).
```

This is **add, compare, select** (ACS). Keep the chosen predecessor for traceback.

The lower predecessor wins an equal-cost comparison for reproducibility. The tie still matters at verification.

Subtracting the same minimum from every reachable state leaves all future comparisons unchanged. The [scalar forward pass](../../src/soft_decision/viterbi/kernels_common.hpp) does this after every step and saves the accumulated offset in 64 bits. The wider implementations can delay subtraction when the metric range permits it.

### What changes when I request a list?

The [serial list decoder](../../src/soft_decision/viterbi/engine.cpp) stores the extra price $`\lvert c_0-c_1\rvert`$ of taking the losing incoming branch at each reachable merge with two choices. When `list = 1` it skips the array and tracks edge and terminal ties.

1. Start with the best path for each legal reachable end state, keeping the cheapest entries.
2. Remove the cheapest entry. In the unfixed prefix, group the remaining paths by the **last** step at which they differ from this path.
3. For each group, add that step's extra price to obtain its cheapest member. Retain the fixed suffix and insert the new choice in cost order.

Each alternative has exactly one last deviation. The groups are disjoint.

The queue retains at most $`L+1`$ entries for list length $`L`$. Equal costs prefer a later split, then a lower alternative predecessor and a lower parent ordinal.

The analytic calculation separately adds the weight of paths outside the retained trajectories. A backward sum over suffixes and a bit mask of matching listed prefixes avoid counting the same path twice.

## 3. How does tail biting handle an unknown start?

The wrap-around Viterbi algorithm (WAVA) makes four logical passes over the same readings. Start all state metrics at zero on the first pass.

Each subsequent pass starts with the preceding terminal metrics. Track which state each survivor came from at the start of **that pass**.

A survivor is usable only if its origin equals its destination. Trace back, check that its final input bits imply the same initial state, deduplicate, re-encode and score on the original channel. The decoder retains up to 64 distinct proposals even though the API requires `list = 1` for tail biting.

**Four passes alone do not certify ML.** A first-pass unconstrained minimum that closes attains a lower bound on every circular path.

The decoder checks for a same-state tie unless the survivor already carries a tie-free witness. It also checks other start states whose first-pass lower bound can match or beat the best cost.

A tied best path blocks acceptance. If a check finds a cheaper unextracted closed path, the engine rejects the selected proposal.

Without a closed survivor it returns `BOBCAT_ERR_UNCORRECTABLE`. The report distinguishes a certified ML result from a verified list result.

### When can two passes stand in for four?

Call the one-pass metric map $`F`$. Adding a constant to every starting metric adds that constant to every terminal metric and preserves predecessor comparisons.

```math
F(M+\lambda\mathbf{1})=F(M)+\lambda\mathbf{1}.
```

If pass two ends with the same relative metrics it started with, passes three and four repeat its choices. Implementations that detect this can reuse the survivors.

The general decoder still reports four logical iterations and accounts for repeated closed traces. The [HF control decoder](../../src/soft_decision/vara_hf/engine.cpp) compares the full vector up to a common shift in its caller.

If $`F(M)=M+\lambda\mathbf{1}`$ before normalization, any circular path starting at $`s`$ has $`M(s)+\mathrm{cost}\ge M(s)+\lambda`$. Thus $`\lambda`$ is a lower bound. A convergence flag on its own cannot authorize a write.

[The trellis proofs](../../proofs/bobcat_bounds/BobcatBounds/Trellis.lean) distinguish closed traceback, fixed points and sufficient second-path gap conditions.

<details>
<summary>What bounds the unlisted circular paths?</summary>

For at most ten steps the analytic calculation enumerates all $`2^T`$ circular inputs and sums the ones absent from the list. For longer frames it uses two cuts, at the beginning and halfway through.

Relative to the best trajectory, a path can agree at the first cut, differ there and agree halfway, or differ at both cuts. The [circular bound](../../src/soft_decision/viterbi/engine.cpp) covers those three cases separately. Relaxing closure in a bound can include extra weight and make acceptance harder.

</details>

## 4. Where do the outer check bits go?

### M17 link setup frame

Pass **28 bytes** to `BOBCAT_TRELLIS_M17_LSF`. Bobcat appends a big-endian CRC-16, polynomial `0x5935`, initial value `0xffff`, MSB first with no final XOR. This gives 240 input bits.

Set `g0 = 0x19`, `g1 = 0x17`, `invert = 0`, `period = 61` and `puncture = 0x1bbbbbbbbbbbbbbb`.

Four flush bits give 244 steps. The puncture pattern keeps 368 bits (46 bytes). For input bytes `00` through `1b` the CRC is `f3 05` and the [encoded fixture](../../tests/viterbi/kat.cpp) has SHA-256 prefix `c94fb1fc175140fb`.

A path that fails the CRC cannot win. The prior uses 224 bits. The analytic tail can refine the 16-state bound by tracking up to five input differences from a valid winner, giving $`16\times6=96`$ states.

### Concatenated CCSDS

Set `g0 = 0x4f`, `g1 = 0x6d`, `invert = 2`, `period = puncture = 1`. For interleave $`I`$, supply $`223I`$ bytes.

Lane $`j`$ takes bytes $`j,j+I,j+2I,\ldots`$. Each lane becomes one [dual-basis RS(255,223) word](02-rs1b-and-qr-headers.md). Interleave the results in the same order before the K = 7 encoder.

At $`I=2`$ that means 446 user bytes, 510 RS bytes, 4,080 trellis input bits and 8,160 transmitted bits with truncated termination. Zero termination adds 12 more transmitted bits.

The decoder tries up to 32 inner paths. It also ranks bytes by constrained path margins on the best path and schedules eight erasure counts, 2, 4, …, 16 per lane. When the best path already has exact RS words in every lane, the implementation counts the eight trials and skips those calculations.

The [RS helper](../../src/soft_decision/viterbi/ccsds_rs.cpp) can reuse results and update syndromes as bytes change. A trial must recover **all** lanes.

The engine never splices lanes from unrelated trials. It deduplicates up to 40 whole-frame proposals, re-encodes them and verifies them against the original LLRs with a $`1784I`$-bit prior.

For an analytic tail, a rival differs in at least 33 symbol rows in a changed RS lane. The implementation first bounds weight by tilting the row costs. Near the threshold it can use 34 counters for 0 through 32 differing rows and a final bucket for 33 or more.

## 5. How do FM0 and Miller fit the same decoder?

Line-code maximum-likelihood sequence estimation (MLSE) receives **two half-symbol readings per data bit**. Level zero corresponds to a positive LLR. The input is already timed, and Miller's subcarrier has been removed.

Let $`l`$ be the preceding level, $`p`$ the preceding data bit and $`b`$ the current bit. Emit half-levels $`a,d`$ in that order.

| Code | First half $`a`$ | Second half $`d`$ | New state |
| --- | --- | --- | --- |
| FM0 | $`l\oplus1`$ | $`a\oplus(1-b)`$ | $`d`$ |
| Miller | $`l\oplus((1-p)(1-b))`$ | $`a\oplus b`$ | $`(d,b)`$ |

FM0 requires `m = 1` and `last_bit = 0`. Miller accepts `m` of 2, 4 or 8.

Both history fields are bits. Use 1–2,048 data bits and list length 1, 2, 4, 8 or 16 (zero selects one).

The decoder starts in the supplied state and allows any terminal state. A two- or four-state ACS pass and the list calculation above produce candidates.

The standalone MLSE API is decode-only. The [RFID adapter](05-ldpc-and-harq.md) also supplies framing and encoding.

[Memory sizing](../../code_math.md) · [Next — LDPC and HARQ](05-ldpc-and-harq.md)
