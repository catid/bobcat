# Chapter 3: Short Block Codes, Turyn Golay ML & Ordered Statistics Decoding

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Hard-decision slicing sacrifices substantial link margin on short control headers, paging frames, digital-voice headers, and optical/satellite blocks ($`n \le 512`$, $`k \le 128`$): at `FER = 0.01`, Bobcat's verified soft decoders recover **`+0.36 dB`** on `POCSAG32`, **`+1.90 dB`** on matched-null `M17` `Golay(24,12)`, **`+2.66 dB`** on `eBCH(128,64)` `OSD-3`, **`+2.97` to `+3.34 dB`** on 2-copy QR Version/Format headers, and **`+4.42 dB`** on `QR 1-H (208,72)` bit-level `OSD-2` ([`BENCHMARKS.md`](../../BENCHMARKS.md)). Bobcat solves these short-block regimes using three clean-room mathematical engines (exact ML on Golay/trellis/FWHT profiles, and certified or completeness-qualified finite-order OSD):

1. **Turyn Quotient Walsh-Transform ML** for the M17 Extended Golay $`(24, 12, 8)`$ code (`bobcat_golay_short_*`).
2. **Reduced Syndrome-Cut Trellises & Subspace Radix-4 FWHT Enumerators** across the nine remaining short-block profiles (`POCSAG31/32`, `BT15`, `BT_HEC`, `TC63`, `P25_NID`, `DMR_QR16`, and 1- or 2-copy `QR_FORMAT` / `QR_VERSION`), plus coset-masked and polarity-aware multi-hypothesis batch sweeps (`bobcat_short_decode_batch`).
3. **Bit-Sliced MRIP + Reflected-Gray Ordered Statistics Decoding (`OSD-0..3`)** with optional distance-certified analytic tail tightening (`BOBCAT_OSD_FLAG_DMIN_TAIL`, restricted strictly to `EBCH128`, `QR1H`, and `QR2H`) for binary images of short RS codes (`QR1H`, `QR2H`, `IL2P15`), extended BCH `eBCH(128, 64)` (distinct from CCSDS `TC128` LDPC), and arbitrary full-rank custom binary generators (`bobcat_osd_*`).

These constructions are formalized by Lean 4 theorems **`19–24`**, **`43–47`**, and **`49`**.

---

## 1. The Ten Short-Block Profiles (`bobcat_golay_short`, `bobcat_short_decode_batch`)

Define systematic cyclic encoding $`\mathrm{cyc}(m, g) = (m \ll \deg g) \oplus \mathrm{rem}(m \ll \deg g,\, g)`$ (highest degree transmitted first) and overall even-parity extension $`\mathrm{ext}(w)`$ appending the XOR of all bits in the LSB. Every hard decoder (`bobcat_golay_short_decode`, returning `bobcat_hard_result_t`) executes bounded-distance decoding (`BDD`) within radius $`t`$ or fails closed (`BOBCAT_ERR_UNCORRECTABLE`).

| Profile | $`k \to n`$ | Generator / Construction | Hard $`t`$ | Admissible $`M`$ | Soft-ML / Proposal Method | Mandatory Checks |
|---|---|---|---:|---:|---|---|
| `M17` | `12 -> 24` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0xC75}))`$ | `3` | `4096` | Turyn 512-triple Walsh ML | `SYNDROME \| PARITY \| REENCODE` |
| `POCSAG31` | `21 -> 31` | $`\mathrm{cyc}(m, \texttt{0x769})`$ | `2` | $`2^{21}`$ | Natural syndrome trellis / 64-Gray Chase | `SYNDROME \| SYNC \| REENCODE` |
| `POCSAG32` | `21 -> 32` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0x769}))`$ | `2` | $`2^{21}`$ | 21,756-edge single-bridge syndrome trellis / 64-Chase | `SYNDROME \| PARITY \| SYNC \| REENCODE` |
| `BT15` | `10 -> 15` | $`\mathrm{cyc}(m, \texttt{0x35})`$ | `1` | `1024` | 316-edge reduced syndrome trellis (`190` states) | `SYNDROME \| REENCODE` |
| `BT_HEC` | `10 -> 54` | 8-bit `uap`-seeded HEC (`0xA7`) $`\times 3`$ repeat | maj+HEC | `1024` | Sum triples + exhaustive 1,024-word ML | `SYNDROME \| CRC \| REENCODE` |
| `TC63` | `56 -> 64` | $`\mathrm{cyc}(m, \texttt{0xC5})`$, inv 7 checks + 1b `0` fill | `1` | $`2^{56}`$ | 16-coset XOR-shuffle syndrome trellis | `SYNDROME \| PARITY \| REENCODE` |
| `P25_NID` | `16 -> 64` | $`\mathrm{cyc}(m, \texttt{0xCD930BDD3B2B})`$ + DUID parity | `11` | `28672` | `Nested_8K` 16-pt SIMD Walsh (`256 x 7` coset/DUID blocks) | `SYNDROME \| PARITY \| SYNTAX \| REENCODE` |
| `DMR_QR16` | `7 -> 16` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0x139}))`$ | `2` | `128` | Exhaustive 128-word ML | `SYNDROME \| PARITY \| REENCODE` |
| `QR_FORMAT` | `5 -> 15c` | $`\mathrm{cyc}(a, \texttt{0x537}) \oplus \texttt{0x5412}`$ (`c=1,2`) | `3` / `6` | `32` | Exhaustive 32-word ML (`copies in {1,2}`) | `SYNDROME \| SYNTAX \| REENCODE` |
| `QR_VERSION` | `6 -> 18c` | $`\mathrm{cyc}(v, \texttt{0x1F25})`$, $`7 \le v \le 40`$ (`c=1,2`) | `3` / `6` | `34` | Exhaustive 34-word ML (`{333412, 333411}` Q16) | `SYNDROME \| SYNTAX \| REENCODE` |

**Profile Notes & Exact Wire Semantics:**
- **`P25_NID` (`28,672` Words via `Nested_8K` 16-Point SIMD Walsh):** Only the seven legal DUIDs (`0, 3, 5, 7, 10, 12, 15`) are admissible ($`2^{12} \times 7 = 28{,}672`$ words), appending overall parity bit `63` (`1` for DUID `5` or `10`, `0` otherwise). Hard BDD tests all `7` legal DUIDs across the full 64-bit word within Hamming radius `11` (recovering single-bit flips at bit `63` identically to payload/BCH bits). Soft-ML (`src/golay/syndrome.cpp`, `GolayKernelTable::p25_nid_propose`) quotients the 12-bit NAC subspace by the 4-D subcode $`U = \mathrm{span}(1751,\, 391,\, 1968,\, 3245)`$ whose 16 codewords occupy **16 pairwise-disjoint 4-bit nibbles** across wire bits `0..63`, folding each frame into 16 16-entry nibble correlation tables and executing 16-point radix-4 SIMD Walsh transforms over `8 KiB` `kP25Nested.nac_soa8k[4096]` (`TAIL_CELL` selects the top-2 words via a Shell-sort `bmax_256[192]` floor; `TAIL_ANALYTIC` scatters into canonical `(nac * 7 + di)` order for `0`-ULP parity).
- **Copy-Dependent QR Hard Radii (`3` vs `6`):** On `QR_FORMAT` ($`d_{\min} = 7`$ for `copies = 1`, $`d_{\min} = 14`$ for `copies = 2`) and `QR_VERSION` ($`d_{\min} = 8`$ for `copies = 1`, $`d_{\min} = 16`$ for `copies = 2`), hard decoding accepts up to **`3` bit errors** when `copies == 1` and up to **`6` bit errors** across the concatenated `30`- or `36`-bit double placement when `copies == 2` (strictly within unique-decoding radius $`\lfloor(d_{\min} - 1)/2\rfloor \in \{6, 7\}`$).
- **`TC63` Trailing 1-Bit Zero Filler:** `TC63` encodes 56 payload bits into a 63-bit inverted-check BCH word followed by **1 zero filler bit** at wire bit `63` (matching the LSB of CCSDS `0x05` tail-octet padding). Setting `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER` (`4u`) in `bobcat_golay_short_params_t.flags` ignores received bit `63` on hard and soft decode per CCSDS 231.0-B-4 §3.2.
- **Workspace-Staged `bobcat_short_decode_batch` (`src/golay/api.cpp`):** Accepts aggregate `rx.data.count = looks * obs_bits` spans (`looks * pol_mult <= 1,048,576`, ingesting bounded chunk strips `<= 32,768` samples; `coset_mask` is a single `uint64_t`). When `look_reports == NULL`, batches of any legal size stream strictly single-pass in `O(1)` memory inside the default `512 KiB` workspace over 256-look chunks using dual canonical ascending `logadd_hi_q16` prefix trees (`full_tree` + `excl_tree`, bit-exact with staged mode even when provisional winners are displaced). When `look_reports != NULL`, staging capacity for all `looks * 24 B` (`bobcat_short_look_t`) reports plus chunk scratch and `160 KiB` headroom is verified **before** clearing disposable workspace diagnostics (failing closed with `BOBCAT_ERR_WORKSPACE_TOO_SMALL` without mutating caller memory or workspace diagnostics if insufficient) and reports are published to caller memory only after `commit_soft()` succeeds. On `M17` Turyn batches (excluding strict `ANTIPODAL_HALF_SPACE`-only mode), when headroom fits all `looks * 24` canonical `Q8` samples, Pass 1 stages them in-arena and Pass 2 folds all `looks - 1` rivals in ascending order via `excl_tree`, while streaming mode maintains dual `full_tree` + `excl_tree` prefix trees in Pass 1; both modes always finalize competing mass and tie detection regardless of NP outcome, preserving bit-exact committed results and bit-exact rejected workspace diagnostics (caller outputs remain untouched; rejected diagnostics stage at `ws.data` offset `0`).

---

## 2. Extended Golay $`(24, 12, 8)`$ & Turyn 512-Triple Soft-ML (Theorems `19–24`)

The M17 Extended Golay code $`\mathcal{C}_{\mathrm{M17}} \subset \mathbb{F}_2^{24}`$ is doubly even and self-dual ($`\mathcal{C}_{\mathrm{M17}}^\perp = \mathcal{C}_{\mathrm{M17}}`$) with exact weight enumerator $`W_{\mathrm{M17}}(z) = 1 + 759 z^8 + 2576 z^{12} + 759 z^{16} + z^{24}`$ ($`d_{\min} = 8`$) and unique radius-3 syndrome coset leaders across all $`2325`$ weight-$`\le 3`$ patterns (`BobcatBounds.golay_bdd_exact`).

Turyn's construction partitions the 24 integer bit positions (LSB `0` to MSB `23`, wire index $`23 - i`$) into octets $`A_0 = (0,1,3,5,6,7,11,12)`$, $`A_1 = (2,9,19,16,8,4,14,13)`$, $`A_2 = (10,17,20,21,15,23,22,18)`$ and two $`(8, 4, 4)`$ subcodes $`H`$ (`0x1B, 0x2D, 0x4E, 0x87`) and $`T`$ (`0x1E, 0x2B, 0x47, 0x8D`) intersecting only in $`\{\texttt{0x00}, \texttt{0xFF}\}`$. Every codeword is uniquely $`(t \oplus a,\, t \oplus b,\, t \oplus a \oplus b)`$ (`BobcatBounds.turyn_partition_bijective`). Quotienting $`H`$ and $`T`$ by $`\mathbf{1} = \texttt{0xFF}`$ reduces exact 4,096-word soft-ML decoding to 24 length-8 Walsh transforms and **512** quotient triples (`BobcatBounds.turyn_ml_optimal`):

```math
2 \min_{c \in \mathcal{C}_{\mathrm{M17}}} D_{\mathrm{q8}}(\ell, c)
= \sum_{i=0}^{23} \lvert \ell_i \rvert
- \max_{(\bar{t}, \bar{a}, \bar{b}) \in (T/\mathbf{1}) \times (H/\mathbf{1})^2}
\Bigl(
  \lvert S_{A_0}(\bar{t} \oplus \bar{a}) \rvert
+ \lvert S_{A_1}(\bar{t} \oplus \bar{b}) \rvert
+ \lvert S_{A_2}(\bar{t} \oplus \bar{a} \oplus \bar{b}) \rvert
\Bigr).
```

The per-ISA `turyn_ml` kernel writes the three 64-entry octet Walsh blocks (`out_w3x64[192]`), the winning 24-bit codeword and 9-bit triple index (`out_summary_u32`), and the winning triple correlation (`out_metrics_s32[0]`, with `golay_kernels_avx512.cpp` selecting a narrow packed-key fast path when magnitude bounds fit); `turyn_runner_up` then extracts the distinct runner-up (`dis_q8 = (sum_abs_q8 - corr) >> 1` in `src/golay/turyn.cpp`), retaining the top-2 distinct codewords and folding the remaining `4,094` codewords into `omitted_hi` across 64 unrolled groups of eight quotient triples and their sign combinations via `fast_lse_hi_nz` (while `m17_look_competing_bounds` retains the bit-exact 8-term group skip for multi-look batching).

---

## 3. Reduced Syndrome-Cut Trellises (Theorem `49`)

Let $`h_0, \dots, h_{n-1} \in \mathbb{F}_2^r`$ be the columns of the binary parity-check matrix $`H`$. Under a column permutation $`\pi`$, the reachable partial-syndrome state space at cut $`t \in \{0, \dots, n\}`$ is the span intersection:

```math
\mathcal{S}_t = \mathrm{span}\!\bigl\{h_{\pi(0)}, \dots, h_{\pi(t-1)}\bigr\}
\;\cap\;
\mathrm{span}\!\bigl\{h_{\pi(t)}, \dots, h_{\pi(n-1)}\bigr\},
\qquad
\lvert \mathcal{S}_t \rvert = 2^{\,\mathrm{rank}(H_{\lt t}) + \mathrm{rank}(H_{\ge t}) - r}.
```

Let $`p_t = \mathrm{rank}\{h_{\pi(0)}, \dots, h_{\pi(t-1)}\}`$ be the **strict prefix rank** before step $`t`$ and $`s_t = \mathrm{rank}\{h_{\pi(t+1)}, \dots, h_{\pi(n-1)}\}`$ be the **strict suffix rank** after step $`t`$. Then transition section $`t`$ (`column` $`\pi(t)`$) contains

```math
\lvert E_t \rvert = 2^{\,p_t + 1 + s_t - r}
```

active directed transitions $`s \to s \oplus b\, h_{\pi(t)}`$ ($`b \in \{0, 1\}`$). Note the exact scope of Lean theorem `49` (`Trellis.lean` `syndrome_cut_ml`): Lean proves that for *any* column order `cols`, reduced syndrome-cut path acceptance is logically equivalent to full-word zero syndrome (`directColsSyndrome cols bits = 0`), a minimum-cost path exists over the reduced trellis matching all zero-syndrome words, and the inclusive-rank cut-width formula $`\sum_t 2^{\mathrm{rank}(H_{\le t}) + \mathrm{rank}(H_{\ge t}) - r}`$ (`syndromeCutSectionEdges`, which omits the `+1` on bridge columns lying in both spans) evaluates to `14,972` and `220` on the two pinned column orders below (without claiming a proof of global optimality over all $`n!`$ column permutations). For single-bridge SIMD execution (at most one state-basis bridge permutation per word so expand/stay/contract steps map to contiguous SIMD butterfly lanes), Bobcat pins:

- **`POCSAG32` (`21,756` runtime directed edges, `12,926` total cut states vs `65,536` naive; inclusive-rank cut sum `14,972`):**
  `7, 31, 16, 30, 26, 11, 18, 28, 3, 17, 12, 2, 24, 23, 8, 13, 21, 5, 10, 20, 27, 15, 25, 9, 4, 1, 22, 29, 19, 14, 6, 0`.
- **`BT15` (`316` runtime directed edges vs `960` naive directed transitions; `190` total cut states vs `512` unrestricted state slots over `16` cuts; inclusive-rank cut sum `220`):**
  `13, 14, 5, 0, 10, 1, 8, 7, 11, 6, 12, 9, 3, 2, 4`.

`POCSAG31` and `TC63` run in natural order (`TC63` partitions its `128` states into 16 cosets of 8 states via SIMD XOR shuffles). Outward-rounded sum-product runs on the exact same reduced trellis to certify analytic `omitted_hi`.

---

## 4. Ordered Statistics Decoding (`bobcat_osd`) & `BOBCAT_OSD_FLAG_DMIN_TAIL`

### 4.1 Presets, `eBCH(128, 64)` & Distance-Certified Analytic Tails (Theorems `47`, `65`)

`bobcat_osd` accepts custom full-row-rank generators (`BOBCAT_OSD_CUSTOM`, $`1 \le k \lt n \le 512`$, $`k \le 128`$, pre-validated and cached with its calibration digest in `bobcat_plan_t`) plus four presets (`n = 0, k = 0` inferred automatically):

| Profile | $`(n, k)`$ | Underlying Construction | Certified Binary $`d_{\min}`$ | Max Order |
|---|---|---|---:|---:|
| `BOBCAT_OSD_QR1H` | `(208, 72)` | Binary image of `0x11D, fcr=0, prim=1` `RS(26, 9)` (`d_byte = 18`) | $`\ge 18`$ (`DMIN_TAIL`) | `3` |
| `BOBCAT_OSD_QR2H` | `(352, 128)` | Binary image of `0x11D, fcr=0, prim=1` `RS(44, 16)` (`d_byte = 29`) | $`\ge 29`$ (`DMIN_TAIL`) | `2` |
| `BOBCAT_OSD_EBCH128` | `(128, 64)` | Extended narrow-sense BCH over $`\mathbb{F}_{2^7}`$ (`0x89`, `0xA1AB815BC7EC8025`) | `22` (exact, Thm `47`) | `3` |
| `BOBCAT_OSD_IL2P15` | `(120, 104)` | Binary image of `0x11D, fcr=0, prim=1` `RS(15, 13)` (`d_byte = 3`) | `>= 3` (no `DMIN_TAIL`) | `2` |

### 4.2 MRIP Gauss–Jordan, Reflected-Gray Shells & Stopping Rules (Theorems `43–46`)

Greedy reliability-sorted 64-bit-limb Gauss–Jordan elimination selects a globally maximum-weight basis $`I`$ ($`G' = U G`$, $`G'[:, I] = I_k`$, `BobcatBounds.mrip_transform_invertible`, `mrip_weight_maximal`). Within each weight shell $`w = 1..q`$, reflected-Gray recursion $`\mathcal{G}(k, w) = \mathcal{G}(k-1, w) \mathbin{\Vert} (\mathrm{rev}(\mathcal{G}(k-1, w-1)) \oplus \{k-1\})`$ updates candidates in **two** SIMD row XORs (`BobcatBounds.osd_shell_complete`), scored in 64-candidate SIMD batches:

| OSD Profile / Configuration | Order 2 Proposals | Order 3 Proposals |
|---|---:|---:|
| `QR1H` `(208, 72)` | `2,629` | **`62,269`** ($`1 + 72 + \binom{72}{2} + \binom{72}{3}`$) |
| `QR2H` `(352, 128)` or `TC256` `(256, 128)` | `8,257` | — |
| `IL2P15` `(120, 104)` | `5,461` | — |
| `eBCH(128, 64)` | `2,081` | `43,745` |
| `FT8` hybrid rescue (`k = 91` unfolded / `k = 77` CRC-folded) | `4,187` / `3,004` | **`9,147` / `7,964`** (32-pivot $`\binom{32}{3} = 4{,}960`$ shell; full $`\sum_{w=0}^3 \binom{k}{w}`$ is **`125,672`** / **`76,154`**) |

**ML Optimality & Analytic Early-Stopping Qualification (`BobcatBounds.osd_ml_stop_sufficient`, `src/osd/engine.cpp`):** Let $`a_1 \le \dots \le a_k`$ be the sorted channel LLR magnitudes on $`I`$, and let $`B_w = \sum_{t=1}^{w+1} a_t`$ after completing shell $`w \lt k`$. Every unvisited codeword in shells $`\ge w + 1`$ has disagreement cost $`\ge B_w`$, so $`D(c^\star) \le B_w`$ guarantees $`c^\star`$ is **a** global ML codeword; **`c^\star` is the unique global ML codeword** (`BOBCAT_SOFT_ML_CONFIRMED`) whenever $`c^\star`$ is **both** strictly better than every other visited codeword in shells $`\le w`$ (`second_dis_q8 > best_dis_q8`, no visited tie) **and** strictly below the unvisited threshold ($`D(c^\star) \lt B_w`$, or $`w \ge k`$ with `second_dis_q8 > best_dis_q8`). At runtime in `BOBCAT_TAIL_ANALYTIC` mode, OSD has **two distinct early-stopping branches** at shell $`w \lt \texttt{order}`$: (1) the ordinary ML-certified branch (`BOBCAT_SOFT_ML_CONFIRMED`), requiring both unique ML optimality (`second_dis_q8 > best_dis_q8` and $`D(c^\star) \lt B_w`$) and `analytic_early_stop_ready` clearing both NP and Forney gates; and (2) the separate `BOBCAT_OSD_FLAG_DMIN_TAIL` branch (`odds_bits < 30`), which permits early verified termination **without requiring an ML certificate** whenever a unique visited winner passes the NP gate and clears the stricter `odds_bits + 1` posterior margin under the distance-certified unvisited bound (preserving `BOBCAT_SOFT_ML_CONFIRMED` when ML optimality is independently established, so this exit can return either `BOBCAT_SOFT_ML_CONFIRMED` or `BOBCAT_SOFT_LIST_CONFIRMED`).

**`BOBCAT_OSD_FLAG_DMIN_TAIL` (`flags = 1u`) Bit-Distance & `Cheap Byte Bound U` DP (`compute_dmin_unvisited_hi_q16`):** Let $`c_{\mathrm{win}}`$ be the reference/provisional winning codeword with **pivot** hard-decision disagreement count $`w_p = \lvert \{i \in I : (c_{\mathrm{win}})_i \ne \mathrm{hard}(\ell_i)\} \rvert \le q`$. On binary **`EBCH128`** ($`d_{\min} = 22`$), let $`h_{\mathrm{bit}}`$ be its non-pivot bit-disagreement count and $`0 \le g_1 \le \dots \le g_{n_{\mathrm{avail}}}`$ be the sorted `Q8` magnitudes of the $`n_{\mathrm{avail}} = m - h_{\mathrm{bit}}`$ agreeing non-pivot bits ($`d_{\mathrm{rem}} = 22 - w_p - h_{\mathrm{bit}}`$). On byte-MDS **`QR1H`** ($`d_{\mathrm{byte}} = 18`$) and **`QR2H`** ($`d_{\mathrm{byte}} = 29`$, `BobcatBounds.osd_byte_dp_tail_conservative`), every nonzero codeword difference touches $`\ge d_{\mathrm{byte}}`$ distinct 8-bit wire symbols `b = col >> 3`: let $`B_{\ne}`$ be the number of wire bytes where $`c_{\mathrm{win}}`$ already disagrees with $`\mathrm{hard}(\ell)`$ on at least one bit (pivot or non-pivot), and let $`0 \le g_1 \le \dots \le g_{n_{\mathrm{avail}}}`$ be the sorted per-byte minimum non-pivot `Q8` magnitudes $`\min_{j \in \mathrm{byte}(b) \setminus I} \lvert \ell_j \rvert`$ across agreeing wire bytes $`b`$ that contain at least one non-pivot bit (pure-pivot agreeing bytes are excluded since flipping one requires a pivot flip already counted in $`w`$, giving $`d_{\mathrm{rem}} = d_{\mathrm{byte}} - B_{\ne}`$). Because each pivot disagreement flips at most one bit (and thus at most one agreeing wire byte), any unvisited codeword in pivot-disagreement shell $`w \ge q + 1`$ must flip at least

```math
\mathrm{req}(w) = \max\!\bigl(0,\; d_{\mathrm{rem}} - w\bigr)
```

available agreeing units (bits on `EBCH128`, non-pivot-bearing wire bytes on `QR1H`/`QR2H`, skipping pigeonhole-empty shells where $`w \lt \mathrm{cap}`$ and $`\mathrm{req}(w) \gt n_{\mathrm{avail}}`$), incurring extra `Q8` cost $`\mathrm{need}(w) = \sum_{t=1}^{\mathrm{req}(w)} g_t`$. Setting `cap` $`= \max(d_{\mathrm{rem}},\, q + 1)`$, `compute_dmin_unvisited_hi_q16` keeps **`Q60` DP accumulators** (`dp[0] = 2^60`) multiplied outward by **`Q64` exponential factors** $`f(c) = \lceil 2^{64 - c / 256} \rceil`$ (`0` sentinel for unit $`2^{64}`$, `upmul_q64(x, f) = ceil(x * f / 2^64)`), summing $`\sum_{w = q + 1}^{\mathrm{cap}} \mathrm{upmul}_{\mathrm{q64}}\bigl(\mathrm{dp}[w],\, f(\mathrm{need}(w))\bigr)`$ in `U128` (`orig_common_hi_q16 - (k + 60) * 65536 + ceil_log2_u128_q16(total)`), switching to a subtraction-free `Q16` `verify::logadd_hi_q16` DP if zero-LLR pivot erasures overflow `Q60`, and returning `min(stock_hi_q16, upper_q16)`. Opting into `BOBCAT_OSD_FLAG_DMIN_TAIL` requires: (1) `policy.tail_mode == BOBCAT_TAIL_ANALYTIC` (else `BOBCAT_ERR_INVALID_ARG`), (2) `policy.model == BOBCAT_MODEL_SIGN` (else `BOBCAT_ERR_CALIBRATION`), and (3) `policy.required_checks |= BOBCAT_CHECK_SYNC` with **`>= 32` nonzero post-scale `rx.reference` observations** and `ref_lo >= 0` (else `BOBCAT_ERR_REJECTED_UNVERIFIED`).
