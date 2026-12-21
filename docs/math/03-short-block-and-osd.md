# Chapter 3: Short Block Codes, Turyn Golay ML & Ordered Statistics Decoding

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Short control headers, paging frames, digital-voice headers, and optical/satellite blocks ($`n \le 512`$, $`k \le 128`$) lose $`2\text{--}4\;\mathrm{dB}`$ under hard-decision bounded-distance decoding. Bobcat solves every short-block regime using three exact, patent-free mathematical engines:

1. **Turyn Quotient Walsh-Transform ML** for the M17 Extended Golay $`(24, 12, 8)`$ code (`bobcat_golay_short_*`).
2. **Reduced Syndrome-Cut Trellises & Subspace FWHT Enumerators** across the nine remaining short-block profiles (`POCSAG31/32`, `BT15`, `BT_HEC`, `TC63`, `P25_NID`, `DMR_QR16`, and 1- or 2-copy `QR_FORMAT` / `QR_VERSION`), plus single-pass coset-masked and polarity-aware multi-hypothesis batch sweeps (`bobcat_short_decode_batch`).
3. **Bit-Sliced MRIP + Reflected-Gray Ordered Statistics Decoding (`OSD-0..3`)** with optional distance-certified analytic tail tightening (`BOBCAT_OSD_FLAG_DMIN_TAIL`) for binary images of short RS codes (`QR1H`, `QR2H`, `IL2P15`), CCSDS `eBCH(128, 64)`, and arbitrary full-rank custom binary generators (`bobcat_osd_*`).

These constructions are formalized by Lean 4 theorems **`19–24`**, **`43–47`**, and **`49`**.

---

## 1. The Ten Short-Block Profiles (`bobcat_golay_short`, `bobcat_short_decode_batch`)

Define systematic cyclic encoding $`\mathrm{cyc}(m, g) = (m \ll \deg g) \oplus \mathrm{rem}(m \ll \deg g,\, g)`$ (highest degree transmitted first) and overall even-parity extension $`\mathrm{ext}(w)`$ appending the XOR of all bits in the LSB. Every hard decoder (`bobcat_golay_short_decode`, returning `bobcat_hard_result_t`) executes bounded-distance decoding (`BDD`) within radius $`t`$ or fails closed (`BOBCAT_ERR_UNCORRECTABLE`).

| Profile | $`k \to n`$ | Generator / Construction | Hard $`t`$ | Admissible $`M`$ | Soft-ML / Proposal Method | Mandatory Checks |
|---|---|---|---:|---:|---|---|
| `M17` | `12 -> 24` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0xC75}))`$ | `3` | `4096` | Turyn 512-triple Walsh ML | `SYNDROME \| PARITY \| REENCODE` |
| `POCSAG31` | `21 -> 31` | $`\mathrm{cyc}(m, \texttt{0x769})`$ | `2` | $`2^{21}`$ | Natural syndrome trellis / 64-Gray Chase | `SYNDROME \| SYNC \| REENCODE` |
| `POCSAG32` | `21 -> 32` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0x769}))`$ | `2` | $`2^{21}`$ | 21,756-edge single-bridge syndrome trellis / 64-Chase | `SYNDROME \| PARITY \| SYNC \| REENCODE` |
| `BT15` | `10 -> 15` | $`\mathrm{cyc}(m, \texttt{0x35})`$ | `1` | `1024` | 252-edge unimodal syndrome trellis | `SYNDROME \| REENCODE` |
| `BT_HEC` | `10 -> 54` | 8-bit `uap`-seeded HEC (`0xA7`) $`\times 3`$ repeat | maj+HEC | `1024` | Sum triples + exhaustive 1,024-word ML | `CRC \| REENCODE` |
| `TC63` | `56 -> 64` | $`\mathrm{cyc}(m, \texttt{0xC5})`$, inv 7 checks + 1b `0` fill | `1` | $`2^{56}`$ | 16-coset XOR-shuffle syndrome trellis | `SYNDROME \| PARITY \| REENCODE` |
| `P25_NID` | `16 -> 64` | $`\mathrm{cyc}(m, \texttt{0xCD930BDD3B2B})`$ + DUID parity | `11` | `28672` | `448` length-64 FWHTs over 7 legal DUIDs | `SYNDROME \| PARITY \| SYNTAX \| REENCODE` |
| `DMR_QR16` | `7 -> 16` | $`\mathrm{ext}(\mathrm{cyc}(m, \texttt{0x139}))`$ | `2` | `128` | Exhaustive 128-word ML | `SYNDROME \| PARITY \| REENCODE` |
| `QR_FORMAT` | `5 -> 15c` | $`\mathrm{cyc}(a, \texttt{0x537}) \oplus \texttt{0x5412}`$ (`c=1,2`) | `3` | `32` | Exhaustive 32-word ML (`copies in {1,2}`) | `SYNDROME \| SYNTAX \| REENCODE` |
| `QR_VERSION` | `6 -> 18c` | $`\mathrm{cyc}(v, \texttt{0x1F25})`$, $`7 \le v \le 40`$ (`c=1,2`) | `3` | `34` | Exhaustive 34-word ML (`{333412, 333411}` Q16) | `SYNDROME \| SYNTAX \| REENCODE` |

**Profile Notes & Exact Wire Semantics:**
- **`P25_NID` (`28,672` Words via `448` FWHTs):** Only the seven legal DUIDs (`0, 3, 5, 7, 10, 12, 15`) are admissible ($`2^{12} \times 7 = 28{,}672`$ words), appending overall parity bit `63` (`1` for DUID `5` or `10`, `0` otherwise). Hard BDD tests all `7` legal DUIDs across the full 64-bit word within Hamming radius `11` (recovering single-bit flips at bit `63` identically to payload/BCH bits). Soft-ML exploits the 6-bit linear `kP25NacLo6` subspace to evaluate all `28,672` correlations via `7 * 64 = 448` length-64 `int32` Fast Walsh–Hadamard Transforms (`FWHT`).
- **`TC63` Trailing 1-Bit Zero Filler:** `TC63` encodes 56 payload bits into a 63-bit inverted-check BCH word followed by **1 zero filler bit** at wire bit `63` (matching the LSB of CCSDS `0x05` tail-octet padding). Setting `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER` (`4u`) in `bobcat_golay_short_params_t.flags` ignores received bit `63` on hard and soft decode per CCSDS 231.0-B-4 §3.2.
- **Single-Pass `bobcat_short_decode_batch`:** Stages `40 B/look` (`bobcat_short_look_t` plus competing `(cand_hi, mass_hi)` bounds) in workspace so multi-look LLR ingestion, rival-look log-mass folding, and `look_reports` complete in a single read pass over `rx.data` before `VTC` commit (`coset_mask` is a single `uint64_t`).

---

## 2. Extended Golay $`(24, 12, 8)`$ & Turyn 512-Triple Soft-ML (Theorems `19–24`)

The M17 Extended Golay code $`\mathcal{C}_{\mathrm{M17}} \subset \mathbb{F}_2^{24}`$ is doubly even and self-dual ($`\mathcal{C}_{\mathrm{M17}}^\perp = \mathcal{C}_{\mathrm{M17}}`$) with exact weight enumerator $`W_{\mathrm{M17}}(z) = 1 + 759 z^8 + 2576 z^{12} + 759 z^{16} + z^{24}`$ ($`d_{\min} = 8`$) and unique radius-3 syndrome coset leaders across all $`2325`$ weight-$`\le 3`$ patterns (`BobcatBounds.golay_bdd_exact`).

Turyn's construction partitions the 24 integer bit positions (LSB `0` to MSB `23`, wire index $`23 - i`$) into octets $`A_0 = (0,1,3,5,6,7,11,12)`$, $`A_1 = (2,9,19,16,8,4,14,13)`$, $`A_2 = (10,17,20,21,15,23,22,18)`$ and two $`(8, 4, 4)`$ subcodes $`H`$ (`0x1B, 0x2D, 0x4E, 0x87`) and $`T`$ (`0x1E, 0x2B, 0x47, 0x8D`) intersecting only in $`\{\texttt{0x00}, \texttt{0xFF}\}`$. Every codeword is uniquely $`(t \oplus a,\, t \oplus b,\, t \oplus a \oplus b)`$ (`BobcatBounds.turyn_partition_bijective`). Quotienting $`H`$ and $`T`$ by $`\mathbf{1} = \texttt{0xFF}`$ reduces exact 4,096-word soft-ML decoding to 24 length-8 Walsh transforms and **512** quotient triples (`BobcatBounds.turyn_ml_optimal`):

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

The SIMD kernel returns `(sum_abs_q8, hard_mask24)` directly (`dis = (sum_abs - corr) >> 1`), retains the top-2 distinct codewords, and block-folds the remaining `4,094` codewords into `omitted_hi` across 64 eight-term groups (short-circuiting groups $`\gt 32`$ octaves below the running total).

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

Let $`p_t = \mathrm{rank}\{h_{\pi(0)}, \dots, h_{\pi(t-1)}\}`$ be the **strict prefix rank** before step $`t`$ and $`s_t = \mathrm{rank}\{h_{\pi(t+1)}, \dots, h_{\pi(n-1)}\}`$ be the **strict suffix rank** after step $`t`$. Then transition section $`t`$ (`column` $`\pi(t)`$) contains exactly

```math
\lvert E_t \rvert = 2^{\,p_t + 1 + s_t - r}
```

active directed transitions $`s \to s \oplus b\, h_{\pi(t)}`$ ($`b \in \{0, 1\}`$). (Note: replacing $`p_t + 1 + s_t`$ by inclusive ranks $`\mathrm{rank}(H_{\le t}) + \mathrm{rank}(H_{\ge t})`$ omits the $`+1`$ on bridge columns lying in both spans; `Trellis.lean` `syndrome_cut_ml` additionally verifies those inclusive-rank / unconstrained subset-DP sums `14,972` and `220` alongside general reduced-trellis ML equivalence.) For single-bridge SIMD execution (requiring at most one state-basis bridge permutation across the entire word so all expand/stay/contract steps map directly to contiguous SIMD butterfly lanes), Bobcat pins:

- **`POCSAG32` (`21,756` directed edges, `12,926` total cut states vs `65,536` naive; unconstrained multi-bridge minimum `14,972`):**
  `7, 31, 16, 30, 26, 11, 18, 28, 3, 17, 12, 2, 24, 23, 8, 13, 21, 5, 10, 20, 27, 15, 25, 9, 4, 1, 22, 29, 19, 14, 6, 0`.
- **`BT15` (`252` directed edges, `158` total cut states vs `960` naive; unconstrained multi-bridge minimum `220`):**
  `14, 12, 10, 9, 13, 6, 11, 4, 8, 5, 3, 7, 2, 1, 0`.

`POCSAG31` and `TC63` run in natural order (`TC63` partitions its `128` states into 16 cosets of 8 states via SIMD XOR shuffles). Outward-rounded sum-product runs on the exact same reduced trellis to certify analytic `omitted_hi`.

---

## 4. Ordered Statistics Decoding (`bobcat_osd`) & `BOBCAT_OSD_FLAG_DMIN_TAIL`

### 4.1 Presets, `eBCH(128, 64)` & Distance-Certified Analytic Tails (Theorem `47`)

`bobcat_osd` accepts custom full-row-rank generators (`BOBCAT_OSD_CUSTOM`, $`1 \le k \lt n \le 512`$, $`k \le 128`$, pre-validated and cached in `bobcat_plan_t`) plus four presets (`n = 0, k = 0` inferred automatically):

| Profile | $`(n, k)`$ | Underlying Construction | Certified Binary $`d_{\min}`$ | Max Order |
|---|---|---|---:|---:|
| `BOBCAT_OSD_QR1H` | `(208, 72)` | Binary image of `0x11D, fcr=0, prim=1` `RS(26, 9)` (`d_byte = 18`) | $`\ge 18`$ (`DMIN_TAIL`) | `3` |
| `BOBCAT_OSD_QR2H` | `(352, 128)` | Binary image of `0x11D, fcr=0, prim=1` `RS(44, 16)` (`d_byte = 29`) | $`\ge 29`$ (`DMIN_TAIL`) | `2` |
| `BOBCAT_OSD_EBCH128` | `(128, 64)` | Extended narrow-sense BCH over $`\mathbb{F}_{2^7}`$ (`0x89`, `0xA1AB815BC7EC8025`) | `22` (exact, Thm `47`) | `3` |
| `BOBCAT_OSD_IL2P15` | `(120, 104)` | Binary image of `0x11D, fcr=0, prim=1` `RS(15, 13)` (`d_byte = 3`) | `>= 3` (no `DMIN_TAIL`) | `2` |

### 4.2 MRIP Gauss–Jordan, Reflected-Gray Shells & Proposal Counts (Theorems `43–46`)

Greedy reliability-sorted 64-bit-limb Gauss–Jordan elimination selects a globally maximum-weight basis $`I`$ ($`G' = U G`$, $`G'[:, I] = I_k`$, `BobcatBounds.mrip_transform_invertible`, `mrip_weight_maximal`). Within each weight shell $`w = 1..q`$, reflected-Gray recursion $`\mathcal{G}(k, w) = \mathcal{G}(k-1, w) \mathbin{\Vert} (\mathrm{rev}(\mathcal{G}(k-1, w-1)) \oplus \{k-1\})`$ updates candidates in **two** SIMD row XORs (`BobcatBounds.osd_shell_complete`), scored in 64-candidate SIMD batches:

| OSD Profile / Configuration | Order 2 Proposals | Order 3 Proposals |
|---|---:|---:|
| `QR1H` `(208, 72)` | `2,629` | **`62,269`** ($`1 + 72 + \binom{72}{2} + \binom{72}{3}`$) |
| `QR2H` `(352, 128)` or `TC256` `(256, 128)` | `8,257` | — |
| `IL2P15` `(120, 104)` | `5,461` | — |
| `eBCH(128, 64)` | `2,081` | `43,745` |
| `FT8` hybrid rescue (`k = 91` unfolded / `k = 77` CRC-folded) | `4,187` / `3,004` | **`9,147` / `7,964`** (32-pivot $`\binom{32}{3} = 4{,}960`$ shell; full $`\sum_{w=0}^3 \binom{k}{w}`$ is `129,859` / `76,154`) |

Let $`a_1 \le \dots \le a_k`$ be the sorted channel LLR magnitudes on $`I`$. Whenever the best visited codeword $`c^\star`$ satisfies $`D(c^\star) \lt B_q = \sum_{i=1}^{q+1} a_i`$ strictly, $`c^\star`$ is the unique global ML codeword (`BobcatBounds.osd_ml_stop_sufficient`).

**`BOBCAT_OSD_FLAG_DMIN_TAIL` (`flags = 1u`) Preconditions & Tightened Shell Bound:** On `EBCH128` ($`d = 22`$), `QR1H` ($`d = 18`$), and `QR2H` ($`d = 29`$), every unvisited codeword in pivot-flip shell $`w \ge q + 1`$ differs from the reference codeword of parity-disagreement count $`h`$ in at least $`\max(0, d - h - w)`$ agreeing non-pivot positions, adding the sum of the $`\max(0, d - h - w)`$ smallest agreeing non-pivot magnitudes to a `Q64` elementary-symmetric-polynomial DP upper bound on `omitted_hi`. Opting into `BOBCAT_OSD_FLAG_DMIN_TAIL` enforces three strict fail-closed preconditions: (1) `policy.tail_mode == BOBCAT_TAIL_ANALYTIC` (else `BOBCAT_ERR_INVALID_ARG`), (2) `policy.model == BOBCAT_MODEL_SIGN` (else `BOBCAT_ERR_CALIBRATION`), and (3) mandatory frame-sync confirmation `policy.required_checks |= BOBCAT_CHECK_SYNC` (requiring at least one nonzero `rx.reference` LLR with `ref_lo >= 0`, else `BOBCAT_ERR_REJECTED_UNVERIFIED`).
