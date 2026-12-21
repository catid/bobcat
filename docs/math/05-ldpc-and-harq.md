# Chapter 5: HF LDPC, QRN Robustness, VARA IR-HARQ & Gated Wireless Receivers

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Weak-signal HF digital modes, deep-fading incremental-redundancy links, and low-SNR wireless receivers combine sparse parity-check graphs with bursty atmospheric noise and strict framing rules. Bobcat addresses these regimes through three interoperable subsystems—all strictly governed by `bobcat_verify` and zero-allocation workspaces:

1. **`bobcat_ldpc_hf_*`** — Fused-syndrome integer layered normalized min-sum belief propagation (`BP`) with `.rodata`-precomputed systematic `OSD-1..3` rescue across 22 pinned Ham, CCSDS, Codec2, and FreeDV LDPC profiles.
2. **`bobcat_vara_hf_*`** — Impulse-noise (`QRN`) variance blanking, 5-lift rate-compatible quasi-cyclic LDPC (`BHF1`), policy-pinned transactional incremental-redundancy HARQ combining, 2-sweep stability early exit, 48-dimensional affine `k=128` OSD-2 rescue (`1,177` proposals), and session-bound trusted-reference ACK issuance.
3. **`bobcat_adsb_*` / `bobcat_ble_*` / `bobcat_rfid_*`** — Gated wireless adapters enforcing exact protocol syntax, framing, and residual-check constraints before commit.

These constructions are formalized by Lean 4 theorems **`25–30`**, **`48`**, **`54–61`**, and **`64`**.

---

## 1. Layered Normalized Min-Sum LDPC & Hybrid BP+OSD (`bobcat_ldpc_hf`)

### 1.1 Exact Integer Layered Min-Sum Schedule (Theorem `55`)

To maximize convergence speed while eliminating floating-point drift, Bobcat executes **row-layered normalized min-sum** entirely in integer arithmetic:

1. **Initialization:** Set all edge messages $`e_{c,v}^{(0)} = 0`$, and initialize variable totals from canonical `Q8` channel LLRs scaled down to 8-bit belief-propagation units:

```math
T_v^{(0)} = \mathrm{clamp}_{[-127,\, 127]}\!\left(\mathrm{RNE}\!\left(\frac{\ell_v}{32}\right)\right).
```

2. **Check-Node Sweep (Ascending Row Order):** For each parity-check row $`c`$ with neighborhood $`\mathcal{N}(c)`$, gather all incoming extrinsics simultaneously from the pre-row totals (treating exact $`0`$ as positive sign $`+1`$):

```math
x_v = \mathrm{clamp}_{[-127,\, 127]}\!\bigl(T_v - e_{c,v}^{\mathrm{old}}\bigr), \qquad
s_{\mathrm{all}} = \prod_{v \in \mathcal{N}(c)} \mathrm{sgn}(x_v).
```

Locate the smallest and second-smallest magnitudes **with multiplicity**, $`m_1 = \lvert x_{v^\star} \rvert \le m_2`$, and emit each new bounded edge message with graph-specific normalization factor $`\alpha \in \{7/8, 3/4\}`$:

```math
e_{c,v}^{\mathrm{new}}
= \bigl(s_{\mathrm{all}} \cdot \mathrm{sgn}(x_v)\bigr) \cdot \left\lfloor \alpha \cdot m_{\mathrm{other}}(v) \right\rfloor,
\qquad
m_{\mathrm{other}}(v) = \begin{cases} m_2, & v = v^\star, \\ m_1, & v \ne v^\star. \end{cases}
```

3. **Unclipped Total Update & Fused Syndrome Check:** Update every neighbor total in signed 16-bit integers via $`T_v \leftarrow T_v - e_{c,v}^{\mathrm{old}} + e_{c,v}^{\mathrm{new}}`$ while accumulating unsatisfied post-row check parity directly inside `bp_layered_sweep` (invoking outer CRC/syntax verification immediately on zero-syndrome sweeps). Across the 22 LDPC profiles sharing 16 parent graphs, maximum variable degree is $`54`$ (`H_1024_2048_4f`), keeping unshortened totals within $`[-6985, 6985]`$ and `-16384`-pinned shortened FreeDV variables within $`[-23242, 6985] \subset [-32768, 32767]`$ (`BobcatBounds.minsum_layer_bounded`). In C (`bobcat_ldpc_hf_params_t`), `iterations` **must** be explicitly set in $`[1, 32]`$ (`iterations == 0` fails closed with `BOBCAT_ERR_INVALID_ARG`; `25` is a convenience default in the high-level Python/C++20 wrappers only).

### 1.2 The 22 Pinned LDPC Profiles (16 Parent Graphs) & FreeDV Shortening (Theorem `54`)

Every native graph (`IDs 1..16`) satisfies $`\mathrm{rank}(H) = n - k`$, $`\mathrm{rank}(G) = k`$, and $`G H^{\mathsf{T}} = 0`$ over $`\mathbb{F}_2`$ (`BobcatBounds.ldpc_systematic_kernel`). OSD-capable profiles store precomputed systematic `G` matrices in `.rodata`, while large sparse graphs (`IDs 12–16`, up to `25,474` edges) reside in read-only CSR tables.

| IDs | Profile Family | $`(n, k, u)`$ | Edges | Scale $`\alpha`$ | Max OSD | Mandatory Outer Check & Framing |
|---|---|---|---:|---|---:|---|
| `1` | `FT8` / `FT4` | `(174, 91, 77)` | `522` | `7/8` | `3` | CRC-14 `0x2757` (5 zero pad) + **`SYNC`** |
| `2` | `MSK80` (legacy MSK144) | `(128, 80, 72)` | `384` | `7/8` | `3` | 8-bit WSJT-X `nhash` (`SYNTAX`, 0 extra credit) + **`SYNC`** |
| `3` | `MSK90` (modern MSK144) | `(128, 90, 77)` | `384` | `7/8` | `3` | CRC-13 `0x15D7` (6 zero pad) + **`SYNC`** |
| `4, 5` | `FST101` / `FST74` | `(240, 101, 77)` / `(240, 74, 50)` | `720` | `7/8` | `3` | CRC-24 `0x00065B` + **`SYNC`** |
| `6–8` | CCSDS `TC128 / 256 / 512` | `(128,64)`, `(256,128)`, `(512,256)` | `512`–`2048` | `3/4` | `3 / 2 / 0` | $`4 \times 8`$ circulant ($`z = n/8`$, systematic) |
| `9–16` | Codec2 `HRA56` .. `C2_4096_8192` | `(112,56)` .. `(8192,4096)` | `279`–`25474` | `7/8` | `2` (`9–11`), `0` (`12–16`) | Running-XOR parity accumulation |
| `17–21` | FreeDV `DATAC0/1/3/4/13` | `n = 256..8192`, `u = 112..4080` | parent | `7/8` | `2` (`17`), `0` (`18–21`) | CRC-16 `0x1021` (`0xFFFF` seed, fixed-`1` shorten) + **`SYNC`** |
| `22` | FreeDV `C2_2020` | `(420, 312, 312)` (`84` fixed `1`s) | parent `13` | `7/8` | `0` | Fixed-`1` shortened `HRAB396` (no outer CRC / `SYNC`) |

Profiles marked **`+ SYNC`** (`IDs 1–5` and `17–21`) require at least one nonzero post-scaled `Q8` reference LLR in `rx.reference` with `ref_lo >= 0`. Shortened FreeDV modes (`DATAC4`: `576` fixed ones; `DATAC13`: `128`; `C2_2020`: `84`) pin shortened variables to `-16384` during BP and score only transmitted wire coordinates under prior $`2^{-u}`$.

### 1.3 Hybrid BP + OSD Rescue & CRC Folding

When BP fails to converge or its candidate is rejected by `bobcat_verify` and rescue is enabled (`order >= 1`, requiring `policy.looks >= 2`), Bobcat orders MRIP columns and centers the order-0 pivot bit vector using the combined channel-plus-posterior reliability:

```math
r_j = \min\!\bigl(65535,\; \lvert \ell_j + 8\,T_j \rvert\bigr),
\qquad
\text{pivot center bit } \hat{b}_j = \mathbf{1}\bigl[(\ell_j + 8\,T_j) \lt 0\bigr]
```

(except on `TC128` full-order `OSD-3`, which orders and centers pivots directly from pure channel `Q8` LLRs $`\ell_j`$), while wire re-encoding, disagreement costs, and `bobcat_verify` scoring always run strictly on the **original channel `Q8` LLRs** $`\ell_j`$. Rescue evaluates complete `OSD-2`, followed when `order == 3` by a pruned 32-pivot triple shell ($`\binom{32}{3} = 4{,}960`$ triples, totaling `9,147` unfolded or `7,964` CRC-folded proposals on `FT8`; complete `43,745`-proposal `OSD-3` on `TC128`). On `FT8`, `fold_crc = 1` composes CRC-14 with the 91-row generator into a 77-row subcode (`BOBCAT_V_FOLDED`, `residual_rank = 0`, zero double credit per Theorem `40`).

---

## 2. QRN Impulse-Noise Robust Transform (`bobcat_vara_hf_qrn`, Theorem `56`)

For each OFDM symbol (`symbols` $`\in [1, 512]`$, `tones` $`\in [1, 256]`$, `pilots` $`\in [5, 64]`$), let $`r`$ be the lower median of widened absolute Q12 pilot residuals (computed via a branchless 9-input sorting network when `pilots == 9`). With $`1 \le v_{\mathrm{floor}} \le v_{\mathrm{nom}} \le 2^{28}`$ in Q24 variance units, `bobcat_vara_hf_qrn` computes:

```math
v = \min\!\Bigl(2^{32} - 1,\; \max\!\bigl(v_{\mathrm{floor}},\, \mathrm{RNE}(s_{\mathrm{Q20}}(P)\, r^2 / 2^{20})\bigr)\Bigr),
\qquad
a = 4096 + 3\,\lfloor \sqrt{v} \rfloor,
```

where $`s_{\mathrm{Q20}}(P) = \mathrm{round}(2^{20} / \mathbb{E}[\lvert Z \rvert_{(k:P)}^2])`$ (`1910338` at $`P = 9`$). If $`4 v \gt 81 v_{\mathrm{nom}}`$ ($`4.5\sigma`$), the entire symbol is blanked to `0` LLR; otherwise each Q12 tone $`y`$ is winsorized to $`[-a, a]`$ and mapped via odd, non-decreasing integer rounding to $`\ell \in [-4096, +4096]`$ in `Q8` (`BobcatBounds.qrn_bounded_odd_monotone`).

---

## 3. Open HF Profile (`BHF1`): 5-Lift QC-LDPC, Policy-Pinned IR-HARQ & Trusted ACK

### 3.1 Five-Lift Lower-Bidiagonal Rate-Compatible QC-LDPC (Theorems `57–59`)

`bobcat_vara_hf` defines a rate-compatible mother code family $`(4k, k)`$ across five lifts $`k \in \{128, 256, 512, 1024, 2048\}`$ with circulant size $`Z = k / 8 \in \{16, 32, 64, 128, 256\}`$:

```math
p_{r, t} = p_{r - 1, t} \oplus \bigoplus_{j = 0}^{2} u_{(r + d_j) \bmod 8,\; (t + s_{r, j}) \bmod Z},
\qquad 0 \le r \lt 24, \quad 0 \le t \lt Z,
```

(`p_{-1,t} = 0`). Across all five lifts, every Tanner graph is **4-cycle-free** with punctured RV0 minimum distance $`d_{\min} \ge 4`$ (`BobcatBounds.qc_systematic_unique`, `qc_lifts_no_four_cycles`). Parity blocks serialize in involutive order `7, 3, 5, 1, 6, 2, 4, 0, 8..23` across cumulative counts $`D = [\lceil k/7 \rceil, \lceil k/3 \rceil, k, 2k, 3k]`$ (`rates 7/8..1/4`, nested contiguous RV slices per `BobcatBounds.ir_prefix_nested`). Control frames encode `C64 = H48 || CRC16(0x1021)` into `128` bits via `CONTROL_WAVA` (`K = 9`) or `CONTROL_EBCH` (`eBCH(128, 64)` `OSD-2` then `OSD-3`).

### 3.2 Policy-Pinned Combining, 48-D Affine `k=128` Rescue & Zero-False-ACK (Theorems `60–61`, `64`)

1. **Session Policy Pinning & Exact Observation Fold (`BobcatBounds.harq_merge_likelihood`):** `bobcat_vara_hf_init` pins the session `bobcat_verify_policy_t` (`fa_bits >= 24`, `odds_bits >= 20`, `looks >= (k == 128 ? 8 : 4) * (5 - rate)`). `bobcat_vara_hf_combine` accepts `rx->policy == NULL` to inherit the pinned policy (or validates exact policy compatibility), enforces monotonic `(rv, repeat)` progression (`BobcatBounds.harq_replay_no_change`), and accumulates unclipped `int32_t` `Q8` sums (`<= 8` sys / `<= 4` parity visits, $`\Sigma_{\mathrm{abs}} = \sum_i \lvert x_i \rvert`$):

```math
D_{\mathrm{merged}}(b)
= \frac{1}{2}\!\left(\sum_{i} \lvert x_i \rvert - (1 - 2b)\sum_{i} x_i\right).
```

2. **2-Sweep BP Stability Exit & 48-D Affine `k = 128` OSD-2 Rescue (`1,177` Proposals):** `bobcat_vara_hf_decode` runs 2-interval circular SIMD min-sum sweeps and exits early as soon as two consecutive sweeps produce identical zero-syndrome hard systematic decisions (since analytic `omitted_hi` depends solely on `state->sums`). At `k = 128`, whenever BP returns **either** `BOBCAT_ERR_UNCORRECTABLE` **or** `BOBCAT_ERR_REJECTED_UNVERIFIED`, rescue folds the known 48-bit `H48` header and linear 32-bit `CRC-32C` directly into `.rodata`-precomputed difference rows, reducing the search space from `128` dimensions (`8,257` proposals) to an exact **48-dimensional affine code** ($`1 + 48 + \binom{48}{2} = \mathbf{1{,}177}`$ 100% header+CRC-valid order-2 proposals under the true $`2^{-48}`$ prior, zero double CRC credit).
3. **Zero-False-ACK Safety (`BobcatBounds.ack_reference_sound`):** `bobcat_vara_hf_ack` re-executes the verified decode and checks byte-for-byte equality against an independent `trusted_payload` reference before emitting the 128-bit ACK.

---

## 4. Gated Wireless Adapters (`adsb`, `ble`, `rfid`)

- **Experimental Mode S ADS-B `[112, 88, 6]` (`bobcat_adsb_*`, Theorems `25–30`, `48`):** Exact $`d_{\min} = 6`$ with $`A_6 = 224`$ weight-6 codewords proves blind 3-error hard repair is ill-posed (`BobcatBounds.mode_s_three_error_ambiguity`). Both encode and decode require `BOBCAT_EXPERIMENTAL_ADSB` on **both** context and params, plus `fa_bits >= 24`, `odds_bits >= 10`, `looks >= 1`, `TRACK` confirmation when $`\ge 2`$ bits change, PPM sum-band checks, and $`\le 14`$-column / $`\le 16`$-bit-burst affine erasure elimination (nullity $`\le 6`$).
- **BLE Coded PHY (`bobcat_ble_*`, `S = 2, 8`):** Two zero-tail `K = 4` (`0x0F, 0x0D`) FEC blocks (`296 + S * (pdu_bits + 27)` chips), expanding list size `1 -> 8 -> 16 -> 32` on CRC-24 `0x00065B` failure under one look budget and scoring in original chip coordinates (`CRC | SYNTAX | SYNC | REENCODE`).
- **RFID Gen2 (`bobcat_rfid_*`, `EPC` & `Query`):** `EPC` decodes `128` bits (`u = 106`, complemented CRC-16 `0x1021` residue `0x1D0F`) from `256` FM0/Miller half-symbol LLRs (`list <= 16`, `CRC | SYNTAX | SYNC | REENCODE`); `QUERY` slices `22` PIE LLRs (`u = 13`, CRC-5 `0x09`) with zero CRC-5 repair.
