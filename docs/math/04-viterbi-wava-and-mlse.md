# Chapter 4: Convolutional Viterbi, Tail-Biting WAVA, Concatenated CCSDS & Line MLSE

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Bobcat's trellis subsystem (`bobcat_viterbi_wava_*`, `bobcat_mlse_*`) implements exact fixed-point Add-Compare-Select (`ACS`), duplicate-free serial list Viterbi, 4-pass circular tail-biting Wrap-Around Viterbi (`WAVA`), whole-frame concatenated CCSDS `K=7 + RS(255, 223)` decoding, and half-symbol FM0/Miller line-code MLSE. Every engine is bit-identical across all eight ISA selectors and routes every soft decision through `bobcat_verify`.

The trellis, list-partition, circular WAVA, and line-code optimality theorems are formally closed in Lean 4 theorems **`49–53`**.

---

## 1. Convolutional Encoder Conventions & Presets

Bobcat supports rate-1/2 non-recursive convolutional codes of constraint length $`K \in \{4, 5, 7, 9\}`$ ($`S = 2^{K-1} \in \{8, 16, 64, 256\}`$ states) for $`1 \le \texttt{data\_bits} \le 10240`$. At step $`t`$ with state $`s \in \{0, \dots, S - 1\}`$ and input bit $`b \in \{0, 1\}`$:

```math
v = (s \ll 1) + b, \qquad
y_{t,0} = \operatorname{parity}(v \mathbin{\&} g_0) \oplus \mathrm{inv}_0, \qquad
y_{t,1} = \operatorname{parity}(v \mathbin{\&} g_1) \oplus \mathrm{inv}_1, \qquad
s' = v \mathbin{\&} (S - 1).
```

Bit `0` of each mask multiplies the current input bit $`b`$; masks must have collective degree $`K - 1`$ and polynomial $`\gcd(g_0, g_1) = 1`$ (non-catastrophic). Puncturing applies a 64-bit mask `puncture` of `period` $`\in [1, 64]`$ serialized output bits starting at phase `0` (bit `0` emitted first; `1` keeps, `0` deletes; spans tail bits). Three termination modes are supported:

- **`BOBCAT_ZERO_TAIL`:** Starts at state `0`, appends $`K - 1`$ forced zero flush bits to terminate at state `0`.
- **`BOBCAT_TRUNCATED`:** Starts at caller-supplied `start_state` $`\lt S`$, no flush bits, unconstrained end state.
- **`BOBCAT_TAIL_BITING`:** Requires `data_bits` $`\ge K - 1`$, initializes state to the last $`K - 1`$ chronological data bits shifted into the register, and appends zero flush bits (`start == end`).

| Standard Preset | $`K`$ | `g0, g1, invert` (hex) | Termination & Puncture / Outer Framing |
|---|---:|---|---|
| BLE Coded PHY | `4` | `0x0F, 0x0D, 0` | `ZERO_TAIL`, unpunctured (two separate FEC blocks) |
| M17 LSF (`M17_LSF`) | `5` | `0x19, 0x17, 0` | `ZERO_TAIL`, `(1101)x15 + 1` (period `61`), `224b + CRC-16 0x5935` $`\to 368`$ bits, `list=8` |
| M17 Stream / Packet | `5` | `0x19, 0x17, 0` | `ZERO_TAIL`, `RAW` `144b` (`11x1 + 0` $`\to 272`$b) / `206b` (`7x1 + 0` $`\to 368`$b) |
| CCSDS TM / Voyager DSN | `7` | `0x4F, 0x6D, 2` / `0x6D, 0x4F, 1` | Unpunctured (`171,133` / `133,171` octal connection vectors, input-first) |
| IEEE 802.11 BCC | `7` | `0x6D, 0x4F, 0` | `RAW`, rates `1/2, 2/3, 3/4, 5/6` (`X/Y` interleaved in time) |
| DVB-S (ETSI EN 300 421) | `7` | `0x4F, 0x6D, 0` | `RAW`, rates `1/2, 2/3, 3/4, 5/6, 7/8` |
| VARA HF Control (`WAVA`) | `9` | `0x1AF, 0x11D, 0` | `TAIL_BITING`, unpunctured, `64b` $`\to 128`$ outputs, `256` states |

**Pinned Impulse Fixtures:** Encoding the unpunctured zero-tail 1-bit impulse `1` produces the 14 coded bits packed MSB-first as `0xBA48` (CCSDS), `0x7584` (DSN), `0xDF2C` (802.11), and `0xEF1C` (DVB-S). Encoding M17 LSF payload bytes `0x00..0x1B` gives CRC-16 `0xF305` and punctured 46-octet SHA-256 prefix `c94fb1fc175140fb`.

---

## 2. Overflow-Free Minimum-Subtracted ACS & SIMD Butterflies

For unpunctured pairs the [NEON branch kernel](../../code_math.md#viterbi-branch-costs) computes four records at once and preserves the scalar wire order.

At every trellis step $`t`$, punctured coded outputs contribute exact zero branch cost, while kept bits add their canonical `Q8` disagreement weight:

```math
\mathrm{bm}_t(s \xrightarrow{b} s')
= \sum_{u \in \{0, 1\},\,\text{kept}} \lvert \ell_{t,u} \rvert \cdot \mathbf{1}\!\bigl[\mathrm{hard}(\ell_{t,u}) \ne y_{t,u}(s, b)\bigr].
```

For each destination state $`s'`$ with the two butterfly predecessors $`p_0 = (s' \gg 1)`$ and $`p_1 = (s' \gg 1) + S/2`$:

```math
\tilde{M}_{t+1}(s') = \min\!\Bigl(M_t(p_0) + \mathrm{bm}_t(p_0 \to s'),\; M_t(p_1) + \mathrm{bm}_t(p_1 \to s')\Bigr).
```

Bobcat enforces exact arithmetic determinism across all eight ISAs:

1. **Zero-Overflow Normalization:** Unreachable states are tracked via a dedicated reachability bitmask rather than magic sentinel integers. After each step, the finite minimum $`m_{\min} = \min_{s' \text{ reachable}} \tilde{M}_{t+1}(s')`$ is subtracted from every reachable state (`M_{t+1}(s') = tilde_M_{t+1}(s') - m_min`), while `m_min` accumulates into a 64-bit baseline total. Normalized state metrics stay in 32 bits (with a guarded 16-state narrow byte kernel for M17 that checks spread + next branch before each add and widens before any possible overflow).
2. **Exact Tie-Breaking & Differential Storage:** Ties break strictly by lower predecessor state, then lower input bit (and ascending terminal state on traceback). At every step and state, the engine stores the exact non-negative runner-up metric difference $`\Delta_t(s') = \lvert c_0 - c_1 \rvert`$, selected predecessor bit, and start-state origin label.
3. **Deterministic Arena Footprint:** Workspace sizing follows the exact closed-form bound $`V(T, S) = \mathrm{round}_{64}(262144 + 16 T S + 128 T)`$ bytes (plus $`1{,}048{,}576`$ bytes for `BOBCAT_TRELLIS_CCSDS_RS`).

---

## 3. Disjoint-Partition Serial List Viterbi (Theorem `50`)

For `K <= 7` (excluding circular WAVA), `bobcat_viterbi_wava_decode` enumerates the top $`L \in \{1, 2, 4, 8, 16, 32\}`$ lowest-cost distinct paths without ever producing duplicate paths or enumerating $`O(L \cdot S)`$ parallel state replicas:

```text
  Forward ACS Pass (once) ──► Store survivor prev[t,s] & runner-up delta[t,s]
                                            │
  Seed Frontier: 1 cheapest-prefix path per legal end state
                                            │
  Loop k = 1..L:
     1. Pop minimum-cost path P_k (fixed suffix from split time t_split..T)
     2. For each t in [0 .. t_split - 1] along P_k with reachable alternate pred p_alt:
           Create child fixing edge (t: p_alt -> s_{t+1}) + identical suffix (t+1..T)
           Cost(child) = Cost(P_k) + delta[t, s_{t+1}]   (exact, O(1)!)
           Push into bounded L-slot sorted frontier (discarding beyond remaining budget)
```

**Theorem (Disjoint Last-Deviation Partition, `BobcatBounds.viterbi_list_partition`).** Every path in the trellis other than $`P_k`$ that shares $`P_k`$'s fixed suffix $`[t_{\mathrm{split}}, T]`$ has a **unique last transition** $`t \lt t_{\mathrm{split}}`$ at which it enters $`P_k`$ via the alternate predecessor. Partitioning the remaining subspace by that last-deviation time $`t`$ produces pairwise-disjoint subsets whose union is the exact complement of $`\{P_1, \dots, P_k\}`$, and each child's optimal representative is immediately given by splicing the already-computed optimal prefix ending at $`p_{\mathrm{alt}}`$ with the fixed suffix!

Ties in the frontier order by descending split time, ascending predecessor state, then ascending parent ordinal. Every discarded frontier partition (and the full sum-product partition function on the legal trellis) is accounted for in `omitted_hi` before calling `bobcat_verify`. For `M17_LSF`, candidates must pass CRC-16 `0x5935` (`CRC | REENCODE`), with prior $`M = 2^{224}`$; `RAW` profiles use $`M = 2^{\texttt{data\_bits}}`$.

---

## 4. Four-Pass Tail-Biting WAVA & Fixed-Point ML Optimality (Theorems `51–52`)

The separate VARA control decoder uses [bounded metric packing](../../code_math.md) for its 64-step passes. It retains the original observations for verification.

For tail-biting convolutional codes (including $`K = 9`$, $`256`$-state `HF-CTRL WAVA`), optimal decoding requires minimizing cost over the subset of **circular** paths starting and ending at the same state $`s_0 = s_T`$. Exhaustive all-start-state Viterbi would cost $`S = 256`$ full trellis passes.

Bobcat runs **exactly four full circulations** ($`4T`$ trellis steps) of **Wrap-Around Viterbi (`WAVA`)**:

1. **Pass 1:** Initialize all $`S`$ state metrics to $`0`$ and set every state's origin label to itself: $`\mathrm{orig}_0(s) = s`$. Run $`T`$ ACS steps.
2. **Passes 2–4:** Copy the previous pass's normalized terminal vector $`M_T^{(p-1)}(s)`$ directly as the starting metric vector $`M_0^{(p)}(s)`$, reset origin labels to $`\mathrm{orig}_0(s) = s`$, and run $`T`$ steps.
3. **Unconditional 4-Pass Closure Extraction & Post-Pass 2-Bit Tie Verification:** All four unwrapped passes ($`4T`$ sections, invariant under uniform per-step `step_min` subtraction) always execute (`BobcatBounds.wava_trace_closed`): after each pass $`p \in \{1..4\}`$, every closed state $`\mathrm{orig}_T(s) = s`$ is traced back $`T`$ steps via 1-bit survivor decisions, re-encoded circularly, and rescored on the single pass's LLRs. After Pass 4, a separate single-source ACS lap from $`s_{\mathrm{top}}`$ checks $`c_{\mathrm{top}} \lt d_{\mathrm{top}}`$ (clearing circular-ML certification), scans 2-bit tie flags `(wb & 2) != 0`, and checks cross-state terminals $`\text{pass0\_norm} + \text{pass1\_end}[s] \le d_{\mathrm{top}}`$ (`BobcatBounds.wava_fixed_point_sound`, raising `BOBCAT_V_TIE` on ties).

**Theorem (WAVA Potential-Shift Fixed-Point ML Optimality, `BobcatBounds.wava_fixed_point_sound`).** A repeated normalized state vector across passes does *not* by itself certify optimality. However, suppose two consecutive passes converge to a potential-shift fixed point:

```math
M_T^{(p)}(s) = M_0^{(p)}(s) + \lambda \qquad \forall\, s \in \{0, \dots, S - 1\}
```

(a distinct sufficient condition is that the unconstrained minimum cost over all paths starting from the common equal-cost initialization in Pass 1 is attained by a closed path $`s_0 = s_T`$, which `wava_fixed_point_sound` certifies alongside cross-state elimination). Because any circular path $`\gamma`$ of cost $`C(\gamma)`$ from state $`s`$ back to $`s`$ satisfies $`M_0^{(p)}(s) + C(\gamma) \ge M_T^{(p)}(s) = M_0^{(p)}(s) + \lambda`$, canceling the potential $`M_0^{(p)}(s)`$ proves $`C(\gamma) \ge \lambda`$ for **every** circular path in the entire codebook. Any closed survivor attaining cost $`\lambda`$ is therefore **provably globally circular ML**!

---

## 5. Concatenated CCSDS `K=7 + RS(255, 223)` (`bobcat_viterbi_wava_decode_ccsds`)

Deep-space telemetry concatenates an outer $`I`$-way byte-interleaved dual-basis `RS(255, 223)` code ($`I \in \{1, 2, 3, 4, 5\}`$, $`223 I`$ message bytes, $`2040 I`$ coded information bits) with the inner rate-1/2 `K = 7` CCSDS convolutional code (`0x4F, 0x6D`, `invert = 2`, unpunctured). Bobcat decodes the concatenated frame strictly as a **whole-frame joint proposal generator** (never splicing independent lanes from unrelated Viterbi paths):

1. Run `list = 32` serial list Viterbi on the inner `K = 7` trellis. For each of the 32 inner paths, deinterleave into $`I`$ `RS(255, 223)` codewords and attempt hard RS decoding across all $`I`$ lanes.
2. On the top Viterbi path, additionally run a forward–backward constrained max-log pass to score every byte by its minimum absolute bit margin (ties by byte index), and execute 8 nested byte-erasure counts $`e \in \{2, 4, 6, 8, 10, 12, 14, 16\}`$ across the outer RS lanes.
3. Merge up to `40` **whole-frame** candidates whose $`I`$ outer RS syndromes are all zero, **re-encode the entire corrected $`I`$-lane frame back through the `K = 7` convolutional encoder**, deduplicate, and score every candidate against the original channel LLRs with $`u = 1784 I`$ inside `bobcat_verify`.

---

## 6. Half-Symbol Line-Code MLSE (`bobcat_mlse_decode`, Theorem `53`)

Short-range RFID and contactless physical layers encode binary streams via memory-carrying phase transitions across two chronological half-symbols per data bit (`data_bits` $`\in [1, 2048]`$, level `0` mapped to positive sign). Starting from the known post-preamble state $`(l, p)`$ (`last_level`, `last_bit`), each input bit $`b \in \{0, 1\}`$ emits two half-symbol levels $`(a, d)`$ and transitions deterministically:

| Line Code | States | Constraint | First Half-Symbol $`a`$ | Second Half-Symbol $`d`$ | Next State |
|---|---:|---|---|---|---|
| **`BOBCAT_FM0`** | `2` ($`l \in \{0, 1\}`$) | `m = 1`, `last_bit = 0` | $`l \oplus 1`$ | $`a \oplus (1 - b)`$ | $`d`$ |
| **`BOBCAT_MILLER`** | `4` ($`(l, p) \in \{0, 1\}^2`$) | `m in {2, 4, 8}` (subcarrier removed) | $`l \oplus ((1 - p)(1 - b))`$ | $`a \oplus b`$ | $`(d, b)`$ |

Because each input bit induces a unique branch from every state, the sequence-to-half-symbol map is a bijection onto the set of valid paths on the 2-state (FM0) or 4-state (Miller) free-end trellis (`BobcatBounds.line_trellis_ml`). `bobcat_mlse_decode` runs the same minimum-subtracted ACS and disjoint-partition list engine (`list` $`\in \{1, 2, 4, 8, 16\}`$), scoring both half-symbol LLRs per bit and gating candidates through `bobcat_verify` (or supplying private proposals to the RFID Gen2 adapter in Chapter 5).
