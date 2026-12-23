# Chapter 4: Convolutional Viterbi, Tail-Biting WAVA, Concatenated CCSDS & Line MLSE

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Bobcat's trellis subsystem (`bobcat_viterbi_wava_*`, `bobcat_mlse_*`, and `BOBCAT_CODEC_VITERBI_WAVA` / `BOBCAT_CODEC_MLSE` in `bobcat_plan_*`) implements exact fixed-point Add-Compare-Select (`ACS`), duplicate-free serial list Viterbi, 4-pass circular tail-biting Wrap-Around Viterbi (`WAVA`), unified whole-frame concatenated CCSDS `K=7 + RS(255, 223)` decoding (`BOBCAT_TRELLIS_CCSDS_RS`), and half-symbol FM0/Miller line-code MLSE. Every engine is bit-identical across all seven concrete backends (`Scalar` plus six SIMD tiers; `Auto` selects the highest host tier) and routes every soft decision through `bobcat_verify`.

The trellis, list-partition, circular WAVA, and line-code optimality theorems are formally closed in Lean 4 theorems **`49–53`**.

---

## 1. Convolutional Encoder Conventions, Profile Legality & Presets

Bobcat supports rate-1/2 non-recursive convolutional codes of constraint length $`K \in \{4, 5, 7, 9\}`$ ($`S = 2^{K-1} \in \{8, 16, 64, 256\}`$ states) for $`1 \le \texttt{data\_bits} \le 10240`$. At step $`t`$ with state $`s \in \{0, \dots, S - 1\}`$ and input bit $`b \in \{0, 1\}`$:

```math
v = (s \ll 1) + b, \qquad
y_{t,0} = \operatorname{parity}(v \mathbin{\&} g_0) \oplus \mathrm{inv}_0, \qquad
y_{t,1} = \operatorname{parity}(v \mathbin{\&} g_1) \oplus \mathrm{inv}_1, \qquad
s' = v \mathbin{\&} (S - 1).
```

Bit `0` of each mask multiplies the current input bit $`b`$; masks must satisfy $`0 \lt g_0, g_1 \lt 2^K`$, collective degree $`K - 1`$ (`((g0 | g1) >> (K - 1)) == 1`), polynomial $`\gcd(g_0, g_1) = 1`$ over $`\mathbb{F}_2[x]`$ (non-catastrophic), and `invert` $`\in \{0, 1, 2, 3\}`$. Puncturing applies a 64-bit mask `puncture` of `period` $`\in [1, 64]`$ serialized output bits (`puncture != 0`, `(puncture >> period) == 0` when `period < 64`, bit `0` emitted first; `1` keeps, `0` deletes, requiring `1 <= coded_bits <= 32768`). Three termination modes are supported:

- **`BOBCAT_ZERO_TAIL` (`start_state == 0`):** Starts at state `0`, appends $`K - 1`$ forced zero flush bits (`T = data_bits + K - 1`) to terminate at state `0` (puncturing spans both data and the $`K - 1`$ tail flush steps).
- **`BOBCAT_TRUNCATED` (`start_state < S`):** Starts at caller-supplied `start_state`, appends **no** flush bits (`T = data_bits`), unconstrained end state.
- **`BOBCAT_TAIL_BITING` (`start_state == 0`, `data_bits >= K - 1`, `list == 1`):** Initializes encoder state to the last $`K - 1`$ chronological data bits shifted into the register, appends **no** flush bits (`T = data_bits`, circular boundary `start == end`).

### 1.1 Complete Trellis Profile Legality Matrix (`validate_viterbi_params`)

| Profile (`bobcat_trellis_profile_t`) | Legal $`K`$ & Termination | `data_bits` & `interleave` | Masks, Puncture & Legal `list` | User Payload $`u`$ & Mandatory Checks |
|---|---|---|---|---|
| `BOBCAT_TRELLIS_RAW` (`0`) | $`K \in \{4,5,7\}`$: any term; $`K = 9`$: `TAIL_BITING` only | `1..10240` (`>= K-1` if `TAIL_BITING`), `interleave == 0` | Any non-catastrophic `(g0, g1)`, `invert <= 3`, `period in 1..64`; `list in {1,2,4,8,16,32}` if acyclic $`K \le 7`$, else `list == 1` | $`u = \texttt{data\_bits}`$; `REENCODE` |
| `BOBCAT_TRELLIS_M17_LSF` (`1`) | `K == 5`, `ZERO_TAIL` (`start_state == 0`) | `data_bits == 240`, `interleave == 0` | `g0 = 0x19, g1 = 0x17, invert = 0`, `period = 61`, `puncture = 0x1BBBBBBBBBBBBBBB` (`368` coded bits), `list in {1,2,4,8,16,32}` | $`u = 224`$ (`28 B` + `CRC-16 0x5935`); `CRC \| REENCODE` |
| `BOBCAT_TRELLIS_CCSDS_RS` (`2`) | `K == 7`, `ZERO_TAIL` or `TRUNCATED` | `interleave` $`I \in \{1..5\}`$, `data_bits == 2040 * I` | `g0 = 0x4F, g1 = 0x6D, invert = 2`, unpunctured (`period = 1, puncture = 1`), `list == 32` | $`u = 1784 I`$ (`223 I` bytes); `SYNDROME \| REENCODE` |

| Common `RAW` / Preset Operating Point | $`K`$ | `g0, g1, invert` (hex) | Termination & Puncture / Outer Framing |
|---|---:|---|---|
| BLE Coded PHY | `4` | `0x0F, 0x0D, 0` | `ZERO_TAIL`, unpunctured (two separate FEC blocks) |
| M17 Stream / Packet (`RAW`) | `5` | `0x19, 0x17, 0` | `ZERO_TAIL`, `144b` (`11x1 + 0` $`\to 272`$b) / `206b` (`7x1 + 0` $`\to 368`$b) |
| CCSDS TM / Voyager DSN (`RAW`) | `7` | `0x4F, 0x6D, 2` / `0x6D, 0x4F, 1` | Unpunctured (`171,133` / `133,171` octal connection vectors, input-first) |
| IEEE 802.11 BCC / DVB-S (`RAW`) | `7` | `0x6D, 0x4F, 0` / `0x4F, 0x6D, 0` | Rates `1/2, 2/3, 3/4, 5/6` (plus `7/8` on DVB-S) |
| VARA HF Control (`WAVA`) | `9` | `0x1AF, 0x11D, 0` | `TAIL_BITING`, unpunctured, `64b` $`\to 128`$ outputs, `256` states |

**Pinned Impulse Fixtures:** Encoding the unpunctured zero-tail 1-bit impulse `1` produces the 14 coded bits packed MSB-first as `0xBA48` (CCSDS), `0x7584` (DSN), `0xDF2C` (802.11), and `0xEF1C` (DVB-S). Encoding M17 LSF payload bytes `0x00..0x1B` gives CRC-16 `0xF305` and punctured 46-octet SHA-256 prefix `c94fb1fc175140fb`.

---

## 2. Overflow-Free Minimum-Subtracted ACS, `conv_acs_k7_u16_avx512` & SIMD Butterflies

At every trellis step $`t`$, punctured coded outputs contribute exact zero branch cost, while kept bits add their canonical `Q8` disagreement weight:

```math
\mathrm{bm}_t(s \xrightarrow{b} s')
= \sum_{u \in \{0, 1\},\,\text{kept}} \lvert \ell_{t,u} \rvert \cdot \mathbf{1}\!\bigl[\mathrm{hard}(\ell_{t,u}) \ne y_{t,u}(s, b)\bigr].
```

For each destination state $`s'`$ with butterfly predecessors $`p_0 = (s' \gg 1)`$ and $`p_1 = (s' \gg 1) + S/2`$:

```math
\tilde{M}_{t+1}(s') = \min\!\Bigl(M_t(p_0) + \mathrm{bm}_t(p_0 \to s'),\; M_t(p_1) + \mathrm{bm}_t(p_1 \to s')\Bigr).
```

Bobcat guarantees exact cross-ISA determinism across all normalization schedules:

1. **1-Step vs Periodic 16-Step Metric Normalization (`src/viterbi/`):** Forward acyclic `scalar_conv_acs_forward` and general tiled `int32` SIMD forward loops (`SSSE3`, `AVX2`, `AVX512`, `NEON`) initialize unreachable states to `kInfMetric = 0x30000000` and subtract the minimum reachable metric **at every step (`1-step` normalization)**, whereas register-resident `int32` SIMD forward specializations normalize periodically (`8` steps on `K = 4` AVX2 and `K = 5` AVX-512, `32` or `64` steps on `K = 7` AVX-512, all strictly below `kInfMetric`). By contrast, circular tail-biting WAVA (`scalar_circular_acs_wava4`, `SSSE3`, `int32` `AVX2`/`AVX-512`, and generic `NEON` `viterbi_kernels_neon_v80.cpp`, which runs 32-bit metrics for all 4 passes and returns `0`) normalizes every **`16` steps** (`16 * 2 * 32767 = 1,048,544 << kInfMetric`, plus pass termination), whereas narrow-packed WAVA paths (`AVX2` signed-halfword and `AVX-512` `u8`/`u16` WAVA) normalize every **`4` steps** (guarded narrow NEON packing belongs specifically to VARA's `wava_k9_pass_64`). Subtracted forward offsets accumulate into `int64_t total_norm` so terminal path costs are bit-exact across all 8 concrete ISA tiers (9 `bobcat_isa_t` selectors including `Auto`).
2. **Zero-Spill 16-Bit 2-ZMM `K = 7, list = 1` Fast Path (`conv_acs_k7_u16_avx512`):** On `AVX512` and `AVX512_GFNI`, whenever `K = 7` (`64` states), `list == 1`, and maximum per-step branch metric satisfies `0 <= max_bm <= 6550`, `conv_acs_forward` dispatches to `conv_acs_k7_u16_avx512`, keeping all 64 unsigned `uint16_t` state metrics (`kInf16 = 0xFFFF`) inside **two ZMM registers** (`0` vector stack operations) with `_mm512_adds_epu16` + `_mm512_min_epu16` and subtracting the minimum reachable metric every **`4` steps** (and at frame end). Because any state in a `K = 7` trellis is reachable from `start_state` within `K - 1 = 6` steps (spread $`\le 6 \cdot \mathrm{max\_bm}`$) and at most `4` steps elapse between normalizations, every reachable metric stays bounded by $`(6 + 4) \cdot 6550 = 65{,}500 \lt 65{,}535 = \texttt{kInf16}`$, preventing unsigned saturation or sentinel collision (`K = 9` tail-biting AVX-512 similarly dispatches guarded 4-ZMM `u8` and 8-ZMM `u16` paths when step spread fits).
3. **Exact Tie-Breaking & Conditional `delta_out` Materialization:** Ties break strictly toward lower predecessor state (`p_0` over `p_1`), then ascending terminal state on traceback. Runner-up branch differences `delta_out` ($`\Delta_t(s') = \lvert c_0 - c_1 \rvert`$) are materialized and stored **only when `list > 1`**; `list == 1` single-survivor paths skip `delta_out` writes completely.
4. **Deterministic Arena Footprint:** Workspace sizing follows $`V(T, S) = \mathrm{round}_{64}(262144 + 16 T S + 128 T)`$ bytes (plus $`1{,}048{,}576`$ bytes when `profile == BOBCAT_TRELLIS_CCSDS_RS`).

---

## 3. Disjoint-Partition Serial List Viterbi (Theorem `50`)

For `K <= 7` (acyclic `ZERO_TAIL` / `TRUNCATED`), `bobcat_viterbi_wava_decode` enumerates the top $`L \in \{1, 2, 4, 8, 16, 32\}`$ lowest-cost distinct paths without duplicate paths or $`O(L \cdot S)`$ parallel state replicas:

1. Run one forward ACS pass storing `win_out[t, s]` and (when $`L \gt 1`$) `delta_out[t, s]`, seeding one optimal root path per reachable legal terminal state into a bounded sorted frontier array (`capacity <= L + 1 <= 33`).
2. At extraction $`k = 1..L`$, pop minimum-cost path $`P_k`$ (fixed suffix $`[t_{\mathrm{split}}, T]`$) and partition all remaining paths sharing that suffix by their **unique last deviation step** $`t \lt t_{\mathrm{split}}`$ (`BobcatBounds.viterbi_list_partition`), evaluating each child's exact path cost in $`O(1)`$ via `Cost(P_k) + delta_out[t, s_{t+1}]` and inserting qualifying children into the sorted frontier of capacity $`\le L + 1`$ in $`O(L)`$ time (`frontier_insert`).
3. **$`O(T L)`$ Bitmask Prefix-Group Omitted-Mass Fold:** To compute analytic `omitted_hi` without $`O(T L^2)`$ trajectory scans, prefix groups track active list trajectories in a 64-bit bitmask `gmask` and iterate set bits in ascending index order via `ctz64(gmask)`, preserving bit-exact `logadd_hi_q16` fold order.

---

## 4. Four-Pass Tail-Biting WAVA & Potential-Shift Shortcut (Theorems `51–52`, `66`)

For tail-biting convolutional codes (`BOBCAT_TAIL_BITING`, including $`K = 9`$, $`256`$-state `HF-CTRL WAVA`), optimal decoding minimizes cost over circular paths $`s_0 = s_T`$:

1. **Pass 1:** Initialize all $`S`$ state metrics to $`0`$ and origin labels $`\mathrm{orig}_0(s) = s`$; run $`T`$ ACS steps.
2. **Passes 2–4 & Verified 2-Pass Potential-Shift Shortcut:** Each pass $`p \in \{2..4\}`$ seeds $`M_0^{(p)}(s) = M_T^{(p-1)}(s)`$ and resets $`\mathrm{orig}_0(s) = s`$. On `K = 9` WAVA, the `AVX-512` `u8`/`u16` `circular_acs_wava4` paths return an explicit convergence status (`u32` fallback and `scalar`/`SSSE3`/`AVX2`/`NEON` execute all 4 passes and return `0`), whereas VARA's `wava_k9_pass_64` returns `void` and its caller (`src/vara_hf/engine.cpp`) checks convergence: if Pass 2's normalized terminal vector matches Pass 1's across all 256 states ($`M_T^{(2)}(s) = M_T^{(1)}(s) + \lambda`$), translation invariance guarantees Passes 3–4 produce identical relative metrics and survivor tables, reusing Pass 2 directly; otherwise Passes 3–4 execute in full.
3. **Closure Rescoring & Post-Pass Tie Check:** Closed survivors $`\mathrm{orig}_T(s) = s`$ across all four passes are traced back $`T`$ steps, re-encoded circularly, and rescored on canonical `Q8` LLRs, followed by single-source forward ACS tie verification (including `K = 9` via `conv_acs_forward`) and cross-state verification (`BobcatBounds.wava_trace_closed`, `wava_fixed_point_sound`, `wava_second_path_gap_ml`, raising `BOBCAT_V_TIE` on ties).

```math
M_T^{(p)}(s) = M_0^{(p)}(s) + \lambda \quad \forall\, s \in \{0, \dots, S - 1\}
\;\Longrightarrow\;
C(\gamma) \ge \lambda \quad \forall\text{ circular paths }\gamma.
```

---

## 5. Unified Concatenated CCSDS `K=7 + RS(255, 223)` (`BOBCAT_TRELLIS_CCSDS_RS`)

Concatenated deep-space telemetry is decoded directly through **`bobcat_viterbi_wava_decode`** (and `bobcat_plan_decode_soft`) by setting `profile = BOBCAT_TRELLIS_CCSDS_RS` with `constraint = 7`, `g0 = 0x4F, g1 = 0x6D, invert = 2`, `list = 32`, `interleave` $`I \in \{1, 2, 3, 4, 5\}`$, and `data_bits = 2040 * I` (`223 * I` payload bytes):

1. Run `list = 32` serial list Viterbi on the inner `K = 7` trellis, deinterleave each path into $`I`$ dual-basis `RS(255, 223)` codewords, map dual-basis bytes to `0x187` polynomial basis via `ViterbiKernelTable::ccsds_dual_xform`, and delegate baseline syndromes and single-codeword algebraic BDD across all $`I`$ lanes to `Rs1bKernelTable` (`0x187` poly $`\leftrightarrow`$ AES `0x11B` `map_basis`, `syndromes_1cw_aes`, and `decode_1cw_aes` in `src/viterbi/ccsds_rs.cpp`).
2. On the top Viterbi path, run a constrained max-log byte-margin pass and evaluate 8 nested byte-erasure schedules $`e \in \{2, 4, \dots, 16\}`$ across the outer RS lanes using sparse `0x187` log/antilog syndrome updates (`xor_sparse_syndrome_delta`) and `solve_ccsds_rs_from_xi`.
3. Re-encode up to `40` **whole-frame** zero-syndrome candidates back through the `K = 7` encoder (never splicing independent lanes from unrelated paths), deduplicate, and gate on original channel LLRs ($`u = 1784 I`$) via `bobcat_verify`.

---

## 6. Half-Symbol Line-Code MLSE (`bobcat_mlse_decode`, Theorem `53`)

For `data_bits` $`\in [1, 2048]`$ (`list` $`\in \{1, 2, 4, 8, 16\}`$, `last_level` $`\in \{0, 1\}`$, two chronological half-symbols per bit, level `0` mapped to `+LLR`):

- **`BOBCAT_FM0` (`2` states, requires `m == 1`, `last_bit == 0`):** $`a = l \oplus 1`$, $`d = a \oplus (1 - b)`$, next state $`d`$.
- **`BOBCAT_MILLER` (`4` states, requires `m in {2, 4, 8}` subcarrier removed, `last_bit in {0, 1}`):** $`a = l \oplus ((1 - p)(1 - b))`$, $`d = a \oplus b`$, next state $`(d, b)`$.

`bobcat_mlse_decode` runs the bijective 2- or 4-state free-end ACS + disjoint-partition list engine (`BobcatBounds.line_trellis_ml`) and gates candidates through `bobcat_verify`.
