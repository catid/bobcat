# Chapter 4: Convolutional Viterbi, Tail-Biting WAVA, Concatenated CCSDS & Line MLSE

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Bobcat's trellis subsystem (`bobcat_viterbi_wava_*`, `bobcat_mlse_*`, and `BOBCAT_CODEC_VITERBI_WAVA` / `BOBCAT_CODEC_MLSE` in `bobcat_plan_*`) implements exact fixed-point Add-Compare-Select (`ACS`), duplicate-free serial list Viterbi, 4-pass circular tail-biting Wrap-Around Viterbi (`WAVA`), unified whole-frame concatenated CCSDS `K=7 + RS(255, 223)` decoding (`BOBCAT_TRELLIS_CCSDS_RS`), and half-symbol FM0/Miller line-code MLSE. Every engine is bit-identical across all seven concrete SIMD ISAs (`Auto` selects the highest host tier) and routes every soft decision through `bobcat_verify`.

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

Bit `0` of each mask multiplies the current input bit $`b`$; masks must have collective degree $`K - 1`$ and polynomial $`\gcd(g_0, g_1) = 1`$ (non-catastrophic). Puncturing applies a 64-bit mask `puncture` of `period` $`\in [1, 64]`$ serialized output bits starting at phase `0` (bit `0` emitted first; `1` keeps, `0` deletes). Three termination modes are supported:

- **`BOBCAT_ZERO_TAIL`:** Starts at state `0`, appends $`K - 1`$ forced zero flush bits to terminate at state `0` (puncturing spans both data and the $`K - 1`$ tail flush steps).
- **`BOBCAT_TRUNCATED`:** Starts at caller-supplied `start_state` $`\lt S`$, appends **no** flush bits (`T = data_bits` trellis steps), unconstrained end state.
- **`BOBCAT_TAIL_BITING`:** Requires `data_bits` $`\ge K - 1`$, initializes encoder state to the last $`K - 1`$ chronological data bits shifted into the register, and appends **no** flush bits (`T = data_bits` trellis steps, circular boundary `start == end`).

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

At every trellis step $`t`$, punctured coded outputs contribute exact zero branch cost, while kept bits add their canonical `Q8` disagreement weight:

```math
\mathrm{bm}_t(s \xrightarrow{b} s')
= \sum_{u \in \{0, 1\},\,\text{kept}} \lvert \ell_{t,u} \rvert \cdot \mathbf{1}\!\bigl[\mathrm{hard}(\ell_{t,u}) \ne y_{t,u}(s, b)\bigr].
```

For each destination state $`s'`$ with butterfly predecessors $`p_0 = (s' \gg 1)`$ and $`p_1 = (s' \gg 1) + S/2`$:

```math
\tilde{M}_{t+1}(s') = \min\!\Bigl(M_t(p_0) + \mathrm{bm}_t(p_0 \to s'),\; M_t(p_1) + \mathrm{bm}_t(p_1 \to s')\Bigr).
```

Bobcat guarantees exact cross-ISA determinism:

1. **Overflow-Free Normalization Across Scalar & SIMD:** The scalar kernel initializes unreachable states to `kInfMetric = 0x30000000` (strictly above any 16-step `Q8` branch accumulation $`16 \times 2 \times 32767 = 1{,}048{,}544`$) and normalizes by subtracting the minimum reachable metric every **16** steps (and at frame termination), accumulating subtracted offsets into a 64-bit baseline total. SIMD butterfly kernels subtract per-step or bounded-interval minima (with a guarded 16-state byte/halfword fast path when step spread fits without saturation).
2. **Exact Tie-Breaking & Conditional `delta_out` Materialization:** Ties break strictly toward lower predecessor state (`p_0` over `p_1`), then ascending terminal state on traceback. Runner-up branch differences `delta_out` ($`\Delta_t(s') = \lvert c_0 - c_1 \rvert`$) are materialized and stored **only when `list > 1`**; `list == 1` single-survivor paths skip `delta_out` writes completely.
3. **Deterministic Arena Footprint:** Workspace sizing follows $`V(T, S) = \mathrm{round}_{64}(262144 + 16 T S + 128 T)`$ bytes (plus $`1{,}048{,}576`$ bytes when `profile == BOBCAT_TRELLIS_CCSDS_RS`).

---

## 3. Disjoint-Partition Serial List Viterbi (Theorem `50`)

For `K <= 7` (acyclic `ZERO_TAIL` / `TRUNCATED`), `bobcat_viterbi_wava_decode` enumerates the top $`L \in \{1, 2, 4, 8, 16, 32\}`$ lowest-cost distinct paths without duplicate paths or $`O(L \cdot S)`$ parallel state replicas:

1. Run one forward ACS pass storing `prev[t, s]` and (when $`L \gt 1`$) `delta[t, s]`, seeding one optimal path per legal terminal state.
2. At extraction $`k = 1..L`$, pop minimum-cost path $`P_k`$ (fixed suffix $`[t_{\mathrm{split}}, T]`$) and partition all remaining paths sharing that suffix by their **unique last deviation step** $`t \lt t_{\mathrm{split}}`$ (`BobcatBounds.viterbi_list_partition`), pushing each child in $`O(1)`$ via `Cost(P_k) + delta[t, s_{t+1}]`.
3. **$`O(T L)`$ Bitmask Prefix-Group Omitted-Mass Fold:** To compute analytic `omitted_hi` without $`O(T L^2)`$ trajectory scans, prefix groups track active list trajectories in a 64-bit bitmask `gmask` and iterate set bits in ascending index order via `ctz64(gmask)`, preserving bit-exact `logadd_hi_q16` fold order.

---

## 4. Four-Pass Tail-Biting WAVA & Potential-Shift Shortcut (Theorems `51–52`)

For tail-biting convolutional codes (`BOBCAT_TAIL_BITING`, including $`K = 9`$, $`256`$-state `HF-CTRL WAVA`), optimal decoding minimizes cost over circular paths $`s_0 = s_T`$:

1. **Pass 1:** Initialize all $`S`$ state metrics to $`0`$ and origin labels $`\mathrm{orig}_0(s) = s`$; run $`T`$ ACS steps.
2. **Passes 2–4 & Verified 2-Pass Potential-Shift Shortcut:** Each pass $`p \in \{2..4\}`$ seeds $`M_0^{(p)}(s) = M_T^{(p-1)}(s)`$ and resets $`\mathrm{orig}_0(s) = s`$. On SIMD `K = 9` WAVA kernels (`circular_acs_wava4` and VARA control WAVA, returning an explicit convergence status struct), if Pass 2's normalized terminal vector matches Pass 1's normalized terminal vector across all 256 states ($`M_T^{(2)}(s) = M_T^{(1)}(s) + \lambda`$ for all $`s`$), translation invariance guarantees Passes 3 and 4 produce identical relative metrics and survivor tables, allowing Passes 3–4 to reuse Pass 2's survivor/origin table directly. If even a single state differs, Passes 3 and 4 execute in full.
3. **Closure Rescoring & Post-Pass Tie Check:** Closed survivors $`\mathrm{orig}_T(s) = s`$ across all four passes are traced back $`T`$ steps, re-encoded circularly, and rescored on the single pass's canonical `Q8` LLRs, followed by single-source tie and cross-state verification (`BobcatBounds.wava_trace_closed`, `wava_fixed_point_sound`, raising `BOBCAT_V_TIE` on ties).

```math
M_T^{(p)}(s) = M_0^{(p)}(s) + \lambda \quad \forall\, s \in \{0, \dots, S - 1\}
\;\Longrightarrow\;
C(\gamma) \ge \lambda \quad \forall\text{ circular paths }\gamma.
```

---

## 5. Unified Concatenated CCSDS `K=7 + RS(255, 223)` (`BOBCAT_TRELLIS_CCSDS_RS`)

Concatenated deep-space telemetry is decoded directly through **`bobcat_viterbi_wava_decode`** (and `bobcat_plan_decode_soft`) by setting `profile = BOBCAT_TRELLIS_CCSDS_RS` with `constraint = 7`, `g0 = 0x4F, g1 = 0x6D, invert = 2`, `list = 32`, `interleave` $`I \in \{1, 2, 3, 4, 5\}`$, and `data_bits = 2040 * I` (`223 * I` payload bytes):

1. Run `list = 32` serial list Viterbi on the inner `K = 7` trellis, deinterleave each path into $`I`$ dual-basis `RS(255, 223)` codewords, evaluate all 32 outer `0x187` syndromes in parallel SIMD vector registers (`VGF2P8AFFINEQB` / nibble-LUT Horner accumulators), and run hard RS BDD across all $`I`$ lanes.
2. On the top Viterbi path, run a constrained max-log byte-margin pass and evaluate 8 nested byte-erasure schedules $`e \in \{2, 4, \dots, 16\}`$ across the outer RS lanes.
3. Re-encode up to `40` **whole-frame** zero-syndrome candidates back through the `K = 7` encoder (never splicing independent lanes from unrelated paths), deduplicate, and gate on original channel LLRs ($`u = 1784 I`$) via `bobcat_verify`.

---

## 6. Half-Symbol Line-Code MLSE (`bobcat_mlse_decode`, Theorem `53`)

For `data_bits` $`\in [1, 2048]`$ (two chronological half-symbols per bit, level `0` mapped to `+LLR`), starting from post-preamble `(last_level, last_bit)`:

- **`BOBCAT_FM0` (`2` states, `m = 1`, `last_bit = 0`):** $`a = l \oplus 1`$, $`d = a \oplus (1 - b)`$, next state $`d`$.
- **`BOBCAT_MILLER` (`4` states, `m in {2, 4, 8}` subcarrier removed):** $`a = l \oplus ((1 - p)(1 - b))`$, $`d = a \oplus b`$, next state $`(d, b)`$.

`bobcat_mlse_decode` runs the bijective 2- or 4-state free-end ACS + disjoint-partition list engine (`list` $`\in \{1, 2, 4, 8, 16\}`$, `BobcatBounds.line_trellis_ml`) and gates candidates through `bobcat_verify`.
