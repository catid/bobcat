# Chapter 7 — Rectangular Extended-BCH Turbo Product Codes & QR Model 2 Soft Deinterleaving

*Back to Index: [`math_details.md`](../../math_details.md) · Previous: [Chapter 6 — Formal Proofs Map](06-formal-proofs-map.md) · Implementation & Kernel Map: [`code_math.md`](../../code_math.md)*

This chapter specifies the two `BOBCAT_2.0` multidimensional block-code additions (`exports 61–67`):

1. **Rectangular `t = 2` Extended-BCH Turbo Product Codes (`BOBCAT_CODEC_TPC`, `src/tpc/`):** Chien-free Artin–Schreier quadratic root solving over $`\mathbb{F}_{2^7}`$ and $`\mathbb{F}_{2^8}`$, reflected-Gray $`O(1)`$ incremental syndrome Chase–Pyndiah soft decoding, and an exact 2D $`d_{\min} = 36`$ MRI + Steiner-4 analytic `VTC` tail bound (`BobcatBounds` theorems `67–70`).
2. **ISO/IEC 18004 `QR Model 2` (`Versions 1..40`, `L/M/Q/H`, `BOBCAT_CODEC_QR_MODEL2`, `src/qr_model2/`):** Exact `160`-geometry masked module-grid deinterleaving into unpadded `0x11D` Reed–Solomon blocks with 2-phase atomic multi-block `VerifiedTicket` commit (`BobcatBounds` theorem `71`).

---

## 1. Rectangular `t = 2` Extended-BCH Product Codes (`BOBCAT_TPC_*`)

### 1.1 2D Tensor Product Geometry & Optional `CRC-32C` Outer Check (`68`)

Each 2D codeword $`C \in \mathbb{F}_2^{n \times n}`$ is a matrix whose every row and every column belongs to the narrow-sense $`t = 2`$ extended primitive BCH code $`\mathcal{C}_{\mathrm{1D}} = \mathrm{eBCH}(n, k, 6)`$:

| `bobcat_tpc_profile_t` | Component $`(n, k, d_{\mathrm{1D}})`$ | Primitive Field Polynomial | 2D Wire Bits / Bytes | Payload Bits / Bytes | Mandatory `VTC` Checks |
|---|---|---|---|---|---|
| `BOBCAT_TPC_128X128` (`1`) | $`(128, 113, 6)`$ ($`m = 7`$) | $`x^7 + x + 1`$ (`0x83`) | $`16{,}384`$ / $`2{,}048\text{ B}`$ | $`12{,}769`$ / $`1{,}597\text{ B}`$ | `SYNDROME \| PARITY \| REENCODE` |
| `BOBCAT_TPC_128X128_CRC32C` (`2`) | $`(128, 113, 6)`$ ($`m = 7`$) | $`x^7 + x + 1`$ (`0x83`) | $`16{,}384`$ / $`2{,}048\text{ B}`$ | $`12{,}737`$ / $`1{,}593\text{ B}`$ | `SYNDROME \| PARITY \| CRC \| REENCODE` |
| `BOBCAT_TPC_256X256` (`3`) | $`(256, 239, 6)`$ ($`m = 8`$) | $`x^8 + x^4 + x^3 + x + 1`$ (`0x11B`) | $`65{,}536`$ / $`8{,}192\text{ B}`$ | $`57{,}121`$ / $`7{,}141\text{ B}`$ | `SYNDROME \| PARITY \| REENCODE` |
| `BOBCAT_TPC_256X256_CRC32C` (`4`) | $`(256, 239, 6)`$ ($`m = 8`$) | $`x^8 + x^4 + x^3 + x + 1`$ (`0x11B`) | $`65{,}536`$ / $`8{,}192\text{ B}`$ | $`57{,}089`$ / $`7{,}137\text{ B}`$ | `SYNDROME \| PARITY \| CRC \| REENCODE` |

Let $`g(x) = \mathrm{lcm}(m_1(x), m_3(x))`$ have degree $`2m`$ over $`\mathbb{F}_2`$ (degree $`14`$ for $`m = 7`$, degree $`16`$ for $`m = 8`$). Systematic 1D encoding places message bits in coordinates $`0 \dots k - 1`$, remainders mod $`g(x)`$ in $`k \dots n - 2`$, and an overall even-parity check bit in coordinate $`n - 1`$ (which sits at $`0 \in \mathbb{F}_{2^m}`$, while coordinates $`j \in \{0, \dots, n - 2\}`$ carry distinct nonzero locators $`X_j = \alpha^j \in \mathbb{F}_{2^m}^\times`$).

Because every nonzero $`v \in \mathcal{C}_{\mathrm{1D}}`$ has even weight and BCH distance $`\ge 5`$, $`d_{\min}(\mathcal{C}_{\mathrm{1D}}) = 6`$. In any nonzero 2D codeword $`C \in \mathcal{C}_{\mathrm{1D}} \otimes \mathcal{C}_{\mathrm{1D}}`$, at least one row is nonzero and therefore contains at least $`6`$ nonzero column indices; each of those $`\ge 6`$ columns is itself a nonzero codeword of $`\mathcal{C}_{\mathrm{1D}}`$ of weight $`\ge 6`$, establishing exact 2D minimum distance $`d_{\min}(\mathcal{C}_{\mathrm{2D}}) = 36`$ (`BobcatBounds.tpc_product_distance_36`, witnessed constructively by $`u v^\top`$ for any weight-$`6`$ $`u, v \in \mathcal{C}_{\mathrm{1D}}`$). On `_CRC32C` profiles, a big-endian `CRC-32C` (Castagnoli polynomial `0x1EDC6F41`) is appended across bits $`k^2 - 32 \dots k^2 - 1`$ before 2D systematic encoding (`TpcKernelTable::encode_rows` + `transpose_bits`), rejecting valid-2D-codeword masquerades at $`2^{-32}`$ structural rate on top of `bobcat_verify`.

---

### 1.2 Chien-Free Artin–Schreier `t = 2` Algebraic Solver (`67`)

For a received $`n`$-bit word $`y \in \mathbb{F}_2^n`$, define overall parity $`p = \bigoplus_{j=0}^{n-1} y_j \in \{0, 1\}`$ and odd-power syndromes over $`\mathbb{F}_{2^m}`$:

```math
S_1 = \sum_{j=0}^{n-2} y_j X_j,
\qquad
S_3 = \sum_{j=0}^{n-2} y_j X_j^3,
\qquad
X_j = \alpha^j \in \mathbb{F}_{2^m}^\times.
```

Instead of scanning all $`n`$ coordinates via Chien search on every Chase trial, Bobcat solves all weight-$`\le 2`$ error patterns algebraically in **$O(1)$ operations** (`BobcatBounds.ebch_t2_quadratic_locator_iff`):

1. **Zero errors ($`p = 0, S_1 = 0, S_3 = 0`$):** $`y \in \mathcal{C}_{\mathrm{1D}}`$ immediately ($`0`$ flips).
2. **Single error ($`p = 1`$):**
   - If $`S_1 = 0`$ and $`S_3 = 0`$, the unique single-bit flip is the overall parity coordinate $`j_1 = n - 1`$ ($`X_{n-1} = 0`$).
   - If $`S_1 \ne 0`$ and $`S_3 = S_1^3`$, the unique single-bit flip is $`j_1 = \log_\alpha(S_1) \in \{0, \dots, n - 2\}`$; if $`S_3 \ne S_1^3`$, $`\mathrm{wt}(e) \ge 3`$ (algebraically uncorrectable).
3. **Double error ($`p = 0, (S_1, S_3) \ne (0, 0)`$):**
   - **One cyclic + overall parity ($`S_1 \ne 0, S_3 = S_1^3`$):** Flips $`j_1 = \log_\alpha(S_1)`$ and $`j_2 = n - 1`$.
   - **Two distinct cyclic errors ($`S_1 \ne 0, S_3 \ne S_1^3`$):** Let $`x_1 = X_{j_1}, x_2 = X_{j_2}`$ with $`x_1 \ne x_2 \in \mathbb{F}_{2^m}^\times`$. Then $`x_1 + x_2 = S_1`$ and $`x_1^3 + x_2^3 = S_3`$. Expanding $`S_1^3 = x_1^3 + x_2^3 + x_1 x_2 (x_1 + x_2) = S_3 + \sigma_2 S_1`$ gives $`\sigma_2 = x_1 x_2 = (S_1^3 \oplus S_3) / S_1`$. Substituting $`x_i = S_1 u_i`$ yields the normalized Artin–Schreier quadratic:

```math
u^2 + u = D,
\qquad
D = \frac{S_3}{S_1^3} \oplus 1 \in \mathbb{F}_{2^m}^\times.
```

Because $`L : \mathbb{F}_{2^m} \to \mathbb{F}_{2^m}`$, $`L(u) = u^2 + u`$, is an **$`\mathbb{F}_2`$-linear operator** with $`\ker(L) = \mathbb{F}_2 = \{0, 1\}`$, $`u^2 + u = D`$ admits roots in $`\mathbb{F}_{2^m}`$ if and only if $`\mathrm{Tr}_{\mathbb{F}_{2^m}/\mathbb{F}_2}(D) = 0`$ (and $`D \ne 0`$ ensures distinct nonzero roots $`u_1 \in \mathbb{F}_{2^m} \setminus \{0, 1\}`$ and $`u_2 = u_1 \oplus 1`$). Choosing a fixed right-inverse matrix $`M_{\mathrm{AS}} \in \mathbb{F}_2^{8 \times 8}`$ on the trace-zero hyperplane recovers $`u_1 = M_{\mathrm{AS}} D`$ in a **single** x86-64 `VGF2P8AFFINEQB` instruction (`0x015C586016684800` for $`m = 7`$, `0x2015591E815E9717` for $`m = 8`$, or a 256-byte table lookup on non-GFNI tiers), followed by $`x_1 = S_1 u_1`$, $`x_2 = x_1 \oplus S_1`$, and $`j_i = \log_\alpha(x_i)`$.

---

### 1.3 Reflected-Gray Chase–Pyndiah Soft Half-Iterations (`69`)

During soft half-iteration $`h \in \{0, \dots, H - 1\}`$ (`half_iterations` $`H \in \{2, 4, \dots, 16\}`$, default $`8`$), each row (even $`h`$) or transposed column (odd $`h`$) receives composite soft input $`L_j = \mathrm{sat}_{[-30000, 30000]}\bigl(\ell_{\mathrm{ch}, j} + (\alpha_h \cdot W_{\mathrm{in}, j} \gg 3)\bigr)`$ in `Q8`, with integer `Q3` damping schedule $`\alpha_h \in \{4, 5, 6, 7\}`$ ($`0.50, 0.625, 0.75, 0.875`$) and fallback reliability weight $`\beta_h`$ (`0` `float`/`double`).

For each row/column, `TpcKernelTable::chase_pyndiah_half_iter` identifies the $`p \in \{3, 4\}`$ (default $`4`$) least-reliable coordinates $`i_0, \dots, i_{p-1}`$ ($`\lvert L_{i_0} \rvert \le \dots \le \lvert L_{i_{p-1}} \rvert`$, staged via 64-byte-aligned `TpcRowScratch::min4_stage` with `0` vector stack spills) and steps through all $`2^p \in \{8, 16\}`$ test patterns in reflected-Gray order $`g(t) = t \oplus (t \gg 1)`$:

- Transition $`t - 1 \to t`$ flips bit $`r = \mathrm{ctz}(t) \in \{0, \dots, p - 1\}`$ at coordinate $`q = i_r`$, updating $`(S_1, S_3, p)`$ and base pattern cost in **$O(1)$**:

```math
S_1^{(t)} = S_1^{(t-1)} \oplus X_q,
\qquad
S_3^{(t)} = S_3^{(t-1)} \oplus X_q^3,
\qquad
p^{(t)} = p^{(t-1)} \oplus 1.
```

- Each Gray state invokes the $`O(1)`$ Artin–Schreier solver; every valid decoded codeword $`c^{(t)} \in \mathcal{C}_{\mathrm{1D}}`$ (differing from hard slice $`\hat{y}`$ on $`\Delta^{(t)}`$ of size $`\le p + 2 \le 6`$) is scored by exact Euclidean/correlation disagreement $`M(c^{(t)}) = \sum_{j \in \Delta^{(t)}} \lvert L_j \rvert`$ (`BobcatBounds.tpc_gray_syndrome_extrinsic_sound`).
- Tracking global best metric $`M_{\min}`$, winning codeword $`\hat{c}`$, and per-bit best competing metric $`M_{\mathrm{comp}, j}`$ across all valid Chase competitors updates extrinsic `Q8` information $`W_{\mathrm{out}, j} = (1 - 2\hat{c}_j)(M_{\mathrm{comp}, j} - M_{\min}) - L_j`$ (or $`(1 - 2\hat{c}_j)\beta_h`$ when no competitor differs at bit $`j`$). After each column half-iteration whose hard decisions satisfy all row and column syndromes (and `CRC-32C` when configured), the distinct 2D codeword is added to the candidate list ($`\le 8`$ proposals).

---

### 1.4 Exact 2D `d_min = 36` Dual / MRI + Steiner-4 Analytic `VTC` Bound (`70`)

Naively scoring `BOBCAT_TAIL_ANALYTIC` omitted mass over an unconstrained $`k^2`$-bit systematic basis ignores all $`n^2 - k^2`$ row/column parity checks and leaves $`\gt 150`$ bits of posterior slack at moderate SNR. Conversely, any distinct rival 2D codeword $`C' \ne \hat{C}`$ differs from $`\hat{C}`$ by a nonzero 2D codeword $`E = C' \oplus \hat{C} \in \mathcal{C}_{\mathrm{2D}} \setminus \{0\}`$ of total Hamming weight $`\mathrm{wt}(E) \ge 36`$, where every nonzero row and every nonzero column of $`E`$ belongs to $`\mathcal{C}_{\mathrm{1D}} \setminus \{0\}`$ (weight $`\ge 6`$).

For each row $`r`$ (and symmetrically each column $`c`$) with agreeing magnitudes ($`\mathrm{hard}(\ell_{r,j}) = \hat{C}_{r,j}`$) and disagreeing magnitudes ($`\mathrm{hard}(\ell_{r,j}) \ne \hat{C}_{r,j}`$), `compute_tpc_2d_bound_q16` (`src/tpc/engine.cpp`) constructs an outward-rounded `Q16` upper bound $`U_{\mathrm{row}}(r)`$ on the relative log-mass of all nonzero 1D row differences $`v \in \mathcal{C}_{\mathrm{1D}} \setminus \{0\}`$ (`BobcatBounds.tpc_dual_tail_vtc_sound`):

1. **MRI $(2m+1)$-Pivot Parity-Basis Bound (`pick_ebch_parity_basis`):** Selects $`n - k = 2m + 1`$ linearly independent columns of $`H_{\mathrm{1D}}`$ maximizing agreeing `Q8` reliability (`greedy matroid basis`), partitions the remaining $`k`$ free columns into agreeing and disagreeing factors, runs an outward-rounded `Q16` elementary-symmetric-polynomial DP over shells $`s \in \{0, \dots, 6\}`$, and adds the least-cost $`\max(0, 6 - s)`$ pivot flips required by $`d_{\min}(\mathcal{C}_{\mathrm{1D}}) = 6`$.
2. **Steiner 2-Element Removal Bound:** Because $`d_{\min}(\mathcal{C}_{\mathrm{1D}}) = 6 \gt 4`$, removing the two largest-index support elements from every $`v \in \mathcal{C}_{\mathrm{1D}} \setminus \{0\}`$ defines an **injective** map $`\pi : \mathcal{C}_{\mathrm{1D}} \setminus \{0\} \hookrightarrow \{S \subseteq \{0, \dots, n-1\} : \lvert S \rvert \ge 4\}`$ (if $`\pi(v_1) = \pi(v_2)`$, then $`\mathrm{wt}(v_1 \oplus v_2) \le 4 \lt 6 \implies v_1 = v_2`$), while dropping two non-negative agreeing penalties (`or` loosening at most two disagreeing rewards, already bounded via the top-2 disagreeing bits) upper-bounds every codeword's relative mass by the shell-$`\ge 4`$ subset DP!
3. **$`d_{\min} = 6`$ Integer Smoothing & 2D Row/Column Combination:** Taking $`U_0(r) = \min(U_{\mathrm{MRI}}(r), U_{\mathrm{Steiner4}}(r))`$ and applying one non-decreasing integer $`(-5a, +a)`$ dual shift across coordinates (`any weight->=6 vector has >=6 ones, so subtracting 5a from one bit and adding +a to the other n-1 bits adds >= 0 to every valid 1D codeword weight`), any nonzero 2D difference $`E \in \mathcal{C}_{\mathrm{2D}} \setminus \{0\}`$ has $`\ge 6`$ nonzero rows (each paying $`U_{\mathrm{row}}(r)`$) AND $`\ge 6`$ nonzero columns (each paying $`U_{\mathrm{col}}(c)`$). Thus `omitted_hi` takes the minimum of the row-factored and column-factored $`\ge 6`$-active-line `Q16` subset DPs (`0.000` bits slack on pure erasures, `+34..+52` bits posterior margin on AWGN + `3x3` fading waterfalls, with `+0 B` extra workspace via rewound Chase–Pyndiah arena reuse).

> **Note on Excluded `RM-Plotkin` (`BOBCAT_2.0` Phase-0 Shootout):** Before freezing the `67`-symbol `BOBCAT_2.0` ABI, a clean-room recursive Plotkin `RM(3, 7)` ($`(128, 64, d_{\min} = 16)`$ + `CRC-16`) Dumer–Shabunov list-16 decoder (`12.2 us`) was benchmarked head-to-head against Bobcat's existing `OSD-2` on `eBCH(128, 64, 22)` (`3.1 us`). Because `eBCH(128, 64)` has strictly larger minimum distance ($`22 \gt 16`$), `RM(3, 7)` lost by **`> 1.5 dB` at `1%` FER** while running **`3.9x` slower** (`0.0%` vs `37.5%` acceptance under `BOBCAT_TAIL_ANALYTIC` at `3.0 dB` $`E_b/N_0`$), so `bobcat_rm_*` was excluded to preserve zero ABI bloat.

---

## 2. ISO/IEC 18004 `QR Model 2` Soft Deinterleaver (`BOBCAT_CODEC_QR_MODEL2`, `71`)

### 2.1 Compact `160`-Configuration Table 9 + Table E.1 Geometry (`Versions 1..40`, `L/M/Q/H`)

A QR Model 2 symbol of version $`V \in \{1, \dots, 40\}`$ has grid dimension $`D = 4V + 17 \in \{21, \dots, 177\}`$ ($`D^2 \le 31{,}329 \le \texttt{BOBCAT\_MAX\_OBSERVATIONS}`$). Storing total data codewords, parity bytes per block $`r`$, and block counts $`(B_1, B_2)`$ across all $`40 \times 4 = 160`$ `(version, ec_level)` pairs in a compact `600 B` `.rodata` table uniquely determines (`bobcat_qr_model2_geometry`):

```math
W_{\mathrm{tot}} = \text{available data/ECC bytes}(V),
\qquad
k_1 = \left\lfloor \frac{W_{\mathrm{tot}}}{B_1 + B_2} \right\rfloor - r,
\qquad
k_2 = k_1 + 1,
\qquad
n_1 = k_1 + r,
\qquad
n_2 = k_2 + r,
```

with total payload capacity $`K_{\mathrm{tot}} = B_1 k_1 + B_2 k_2`$ bytes (`19 B` on `V1-L` up to `2,956 B` across `81` blocks on `V40-H`) and $`R_{\mathrm{rem}} \in \{0, 3, 4, 7\}`$ trailing remainder bits.

### 2.2 Function-Module Reserve Map, Mask Inversion & Unpadded Multi-Block Atomic `VTC` (`71`)

When `input_kind == BOBCAT_QR_INPUT_GRID_LLRS` (`expected_llr_count == D^2`), `src/qr_model2/engine.cpp` constructs the exact ISO/IEC 18004 function-module reserve bitmap (three $`8 \times 8`$ finder + separator corners, row-6 and col-6 timing lines, dark module $`(4V + 9, 8)`$, dual 15-bit format strips, dual $`3 \times 6`$ version blocks for $`V \ge 7`$, and Table E.1 $`5 \times 5`$ alignment rings excluding finder overlaps). Sweeping two-column vertical bands right-to-left (skipping col `6`) in alternating upward/downward zig-zag order visits exactly $`8 W_{\mathrm{tot}} + R_{\mathrm{rem}}`$ non-reserved modules, inverting the data-mask sign `(mask_eval(mask_pattern, row, col) ? -llr : +llr)` across all 8 ISO/IEC 18004 mask formulas `0..7` (`+LLR -> white 0`, `-LLR -> dark 1`).

Bytewise deinterleaving routes the first $`B_1 k_1 + B_2 k_2`$ interleaved data bytes (emitting $`k_1`$ full rounds across all $`B = B_1 + B_2`$ blocks, then one final data byte into each Group-2 block $`B_1 \dots B - 1`$) followed by $`r`$ interleaved parity rounds into $`B`$ true unpadded `0x11D` (`fcr = 0, prim = 1, BOBCAT_BASIS_POLY`) soft `RS1B` blocks (`BobcatBounds.qr_model2_deinterleave_bijection_atomic`):

1. **Multi-Block Bonferroni Budget:** Requires `policy.looks >= B` (`BOBCAT_ERR_CALIBRATION` otherwise), so the aggregate false-accept probability across all $`B`$ blocks satisfies $`P_0(\text{any block false-accepts}) \le B \cdot 2^{-(F + \lceil \log_2(\texttt{looks}) \rceil)} \le 2^{-F}`$.
2. **2-Phase Atomic `VerifiedTicket` Commit:** Every block $`b \in \{0, \dots, B - 1\}`$ is decoded into private workspace staging (`staged_data[0..K_tot-1]`), tracking the minimum (worst-case) posterior log-odds $`Q_{\min,\mathrm{q16}} = \min_b Q_{\mathrm{q16}}(b)`$ and maximum $`P_{\mathrm{FA}}`$ exponent across all $`B`$ blocks. If **any** block fails or rejects (`accepted == 0`), `bobcat_qr_model2_decode_soft` stages diagnostics at the workspace prefix and returns the failure status with **zero bytes mutated** in `data`; only when all $`B`$ blocks pass does a freshly issued aggregate `VerifiedTicket` commit the $`K_{\mathrm{tot}}`$-byte concatenated payload atomically.
