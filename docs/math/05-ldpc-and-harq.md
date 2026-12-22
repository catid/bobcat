# Chapter 5: HF LDPC, QRN Robustness, VARA IR-HARQ & Gated Wireless Receivers

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Weak-signal HF digital modes, deep-fading incremental-redundancy links, and low-SNR wireless receivers combine sparse parity-check graphs with bursty atmospheric noise and strict framing rules. Bobcat addresses these regimes through three interoperable subsystems—all strictly governed by `bobcat_verify` and zero-allocation workspaces:

1. **`bobcat_ldpc_hf_*`** — Integer row-layered normalized min-sum belief propagation (`bp_layered_sweep` + `slice_and_check_syndrome`) across 22 pinned Ham, CCSDS, Codec2, and FreeDV LDPC profiles, with `.rodata`-precomputed systematic `OSD-1..3` rescue on profile IDs `1–7`, `9–11`, and `17`.
2. **`bobcat_vara_hf_*`** — Impulse-noise (`QRN`) variance blanking and winsorized scaling, 5-lift rate-compatible quasi-cyclic LDPC (`BHF1`), policy-pinned transactional incremental-redundancy HARQ combining, `>= 2`-sweep fixed-point BP early exit, 48-dimensional affine `k=128` OSD-2 rescue (`1,177` proposals), and session-bound trusted-reference ACK issuance.
3. **`bobcat_adsb_*` / `bobcat_ble_*` / `bobcat_rfid_*`** — Gated wireless encoders and soft decoders enforcing exact protocol syntax, framing, and residual-check constraints before commit.

These constructions are formalized by Lean 4 theorems **`25–30`**, **`48`**, **`54–61`**, and **`64`**.

---

## 1. Layered Normalized Min-Sum LDPC & Hybrid BP+OSD (`bobcat_ldpc_hf`)

### 1.1 Exact Integer Layered Min-Sum Schedule (Theorem `55`)

To maximize convergence speed while eliminating floating-point drift, Bobcat executes **row-layered normalized min-sum** entirely in integer arithmetic:

1. **Initialization (`init_var_totals_q8`):** Set all edge messages $`e_{c,v}^{(0)} = 0`$, and initialize variable totals from canonical `Q8` channel LLRs scaled down to 8-bit belief-propagation units:

```math
T_v^{(0)} = \mathrm{clamp}_{[-127,\, 127]}\!\left(\mathrm{RNE}\!\left(\frac{\ell_v}{32}\right)\right).
```

2. **Check-Node Sweep (`bp_layered_sweep`, Ascending Row Order):** For each parity-check row $`c`$ with neighborhood $`\mathcal{N}(c)`$, gather all incoming extrinsics simultaneously from the pre-row totals (treating exact $`0`$ as positive sign $`+1`$):

```math
x_v = \mathrm{clamp}_{[-127,\, 127]}\!\bigl(T_v - e_{c,v}^{\mathrm{old}}\bigr), \qquad
s_{\mathrm{all}} = \prod_{v \in \mathcal{N}(c)} \mathrm{sgn}(x_v).
```

Locate the smallest and second-smallest magnitudes **with multiplicity**, $`m_1 = \lvert x_{v^\star} \rvert \le m_2`$, emit each new bounded edge message with graph-specific normalization factor $`\alpha \in \{7/8, 3/4\}`$, and update every neighbor total in signed 16-bit integers:

```math
e_{c,v}^{\mathrm{new}}
= \bigl(s_{\mathrm{all}} \cdot \mathrm{sgn}(x_v)\bigr) \cdot \left\lfloor \alpha \cdot m_{\mathrm{other}}(v) \right\rfloor,
\qquad
T_v \leftarrow T_v - e_{c,v}^{\mathrm{old}} + e_{c,v}^{\mathrm{new}},
```

where $`m_{\mathrm{other}}(v^\star) = m_2`$ and $`m_{\mathrm{other}}(v) = m_1`$ for $`v \ne v^\star`$.

3. **Separate Vectorized Hard Slice & Syndrome Check (`slice_and_check_syndrome`):** After each `bp_layered_sweep` pass completes, `slice_and_check_syndrome` slices hard variable bits from `var_tot` (`T_v < 0 => 1`, else `0`) and tests parity satisfaction across all $`m`$ check rows, invoking outer CRC/syntax verification and systematic wire re-encoding only when all parity checks pass. Across the 22 LDPC profiles sharing 16 parent graphs, maximum variable degree is $`54`$ (`H_1024_2048_4f`), keeping unshortened totals within $`[-6985, 6985]`$ and `-16384`-pinned shortened FreeDV variables within $`[-23242, 6985] \subset [-32768, 32767]`$ (`BobcatBounds.minsum_layer_bounded`). In C (`bobcat_ldpc_hf_params_t`), `iterations` **must** be explicitly set in $`[1, 32]`$ (`iterations == 0` fails closed with `BOBCAT_ERR_INVALID_ARG`).

### 1.2 The 22 Pinned LDPC Profiles (16 Parent Graphs) & FreeDV Shortening (Theorem `54`)

Every native graph (`IDs 1..16`) has full-rank $`H`$ and orthogonal generator $`G H^{\mathsf{T}} = 0`$ over $`\mathbb{F}_2`$ (`tests/ldpc/reference.cpp:170-199` validates exact GF(2) rank & orthogonality on IDs `1..15` and structural/diagonal/SHA-256 table digests on ID `16`; `BobcatBounds.ldpc_systematic_kernel` proves the generic systematic-generator kernel theorem under inverse/permutation premises and concretely certifies `TC128`). OSD-capable profiles store precomputed systematic `G` matrices in `.rodata`, while large sparse graphs (`IDs 12–16`, up to `25,474` edges) reside in read-only CSR tables.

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

Profiles marked **`+ SYNC`** (`IDs 1–5` and `17–21`) require at least one nonzero post-scaled `Q8` reference LLR in `rx.reference` with `ref_lo >= 0`. Of the six FreeDV profiles (`IDs 17–22`), three use nonzero shortening (`DATAC4`: `576` fixed ones; `DATAC13`: `128`; `C2_2020`: `84`), initializing shortened variable totals to `-16384` (they still receive check-node message updates within `[-23242, 6985]` while their hard decisions remain fixed to bit `1`) and scoring only transmitted wire coordinates under prior $`2^{-u}`$.

### 1.3 Hybrid BP + OSD Rescue & CRC Folding

When BP fails to converge or its candidate is rejected by `bobcat_verify` and rescue is enabled on a supported profile (`IDs 1–7, 9–11, 17`, `order >= 1`, requiring `policy.looks >= 2`), Bobcat orders MRIP columns and centers the order-0 pivot bit vector using the combined channel-plus-posterior reliability:

```math
r_j = \min\!\bigl(65535,\; \lvert \ell_j + 8\,T_j \rvert\bigr),
\qquad
\text{pivot center bit } \hat{b}_j = \mathbf{1}\bigl[(\ell_j + 8\,T_j) \lt 0\bigr]
```

(except on `TC128` full-order `OSD-3`, which orders and centers pivots directly from pure channel `Q8` LLRs $`\ell_j`$), while wire re-encoding, disagreement costs, and `bobcat_verify` scoring always run strictly on the **original channel `Q8` LLRs** $`\ell_j`$. Rescue evaluates shells `0..min(order, 2)` (`order == 1` stops after shell 1, before shell 2), followed when `order == 3` by a pruned 32-pivot triple shell ($`\binom{32}{3} = 4{,}960`$ triples, totaling `9,147` unfolded or `7,964` CRC-folded proposals on `FT8`; complete `43,745`-proposal `OSD-3` on `TC128`). On `FT8`, `fold_crc = 1` composes CRC-14 with the 91-row generator into a 77-row subcode (`BOBCAT_V_FOLDED`, `residual_rank = 0`, zero double credit per Theorem `40`) and requires Type-1 syntax during both encoding and decoding.

---

## 2. QRN Impulse-Noise Robust Transform (`bobcat_vara_hf_qrn`, Theorem `56`)

For each OFDM symbol (`symbols` $`\in [1, 512]`$, `tones` $`\in [1, 256]`$, `symbols * tones <= 32768`, `pilots` $`\in [5, 64]`$), let $`r \in [0, 32768]`$ be the lower median ($`\lfloor(P-1)/2\rfloor`$-th order statistic) of widened absolute Q12 pilot residuals $`\lvert \hat{y}_p - y_p^{\mathrm{ref}} \rvert`$ (computed via a branchless 9-input sorting network when `pilots == 9`, handling `INT16_MIN = -32768` without overflow). With $`1 \le v_{\mathrm{floor}} \le v_{\mathrm{nom}} \le 2^{28}`$ in Q24 variance units and $`s_{\mathrm{Q20}}(P) = \mathrm{round}(2^{20} / \mathbb{E}[\lvert Z \rvert_{(k:P)}^2])`$ (`1910338` at $`P = 9`$), `bobcat_vara_hf_qrn` computes the symbol variance $`v`$ and winsorization cap $`a`$:

```math
v = \min\!\Bigl(2^{32} - 1,\; \max\!\bigl(v_{\mathrm{floor}},\, \mathrm{RNE}(s_{\mathrm{Q20}}(P)\, r^2 / 2^{20})\bigr)\Bigr),
\qquad
a = 4096 + 3\,\lfloor \sqrt{v} \rfloor.
```

If $`4 v \gt 81 v_{\mathrm{nom}}`$ ($`4.5\sigma`$), the entire symbol is blanked (`v_eff = 0`). Otherwise, each Q12 tone $`y \in [-32768, 32767]`$ is winsorized to $`y_w = \mathrm{clamp}_{[-a,\, a]}(y)`$ and mapped via exact odd, non-decreasing ties-to-even integer scaling (`qrn_scale_one_scalar` in `src/vara_hf/kernels_common.hpp`):

```math
\ell = \begin{cases}
0, & y_w = 0 \;\text{or}\; 4v \gt 81 v_{\mathrm{nom}}, \\
\mathrm{sgn}(y_w) \cdot \min\!\left(4096,\; \mathrm{RNE}\!\left(\dfrac{1549082005 \cdot \lvert y_w \rvert}{512\, v}\right)\right), & \text{otherwise,}
\end{cases}
```

staying strictly in $`[-4096, +4096]`$ in `Q8` (`BobcatBounds.qrn_bounded_odd_monotone`). Notice the exact SIMD saturation boundary: whenever $`1 \le v \le 738`$, even the minimum nonzero magnitude $`\lvert y_w \rvert = 1`$ satisfies $`1549082005 / (512 \cdot 738) \approx 4099.66 \ge 4096`$ (whereas at $`v = 739`$ and $`\lvert y_w \rvert = 1`$, $`\mathrm{RNE}(1549082005 / (512 \cdot 739)) = 4094 \lt 4096`$), so x86 SIMD kernels take the direct `0 -> 0, nonzero -> ±4096` fast path strictly for `v <= 738` (while `ARMv8.0-A NEON` additionally permits a guarded group saturation fast path above `v = 738` when every lane in the group saturates).

---

## 3. Open HF Profile (`BHF1`): 5-Lift QC-LDPC, Policy-Pinned IR-HARQ & Trusted ACK

### 3.1 Five-Lift Lower-Bidiagonal Rate-Compatible QC-LDPC & RV Slices (Theorems `57–59`)

`bobcat_vara_hf` defines a rate-compatible mother code family $`(4k, k)`$ across five lifts $`k \in \{128, 256, 512, 1024, 2048\}`$ (`payload` $`= k - 80`$ bits after `H48` + `CRC-32C 0x1EDC6F41`) with circulant size $`Z = k / 8 \in \{16, 32, 64, 128, 256\}`$. Partitioning systematic bits into 8 blocks $`u_{b, t}`$ ($`0 \le b \lt 8`$, $`0 \le t \lt Z`$), parity block $`r \in \{0, \dots, 23\}`$ obeys (`p_{-1, t} = 0`):

```math
p_{r, t} = p_{r - 1, t} \oplus \bigoplus_{j = 0}^{2} u_{(r + d_{\lfloor r / 8 \rfloor,\, j}) \bmod 8,\; (t + (S_{r, j} \bmod Z)) \bmod Z},
\qquad 0 \le r \lt 24, \quad 0 \le t \lt Z,
```

using row-group systematic block offsets $`d_0 = (0, 1, 3)`$ ($`r = 0..7`$), $`d_1 = (0, 2, 5)`$ ($`r = 8..15`$), and $`d_2 = (0, 3, 7)`$ ($`r = 16..23`$) (`kQcSysOffsets[r >> 3]`) and the pinned $`24 \times 3`$ base shift matrix $`S_{r, j} = \texttt{kQcShifts}[r][j]`$ reduced modulo $`Z`$. Across all five lifts, every Tanner graph is **4-cycle-free** with punctured RV0 minimum distance $`d_{\min} \ge 4`$ (`BobcatBounds.qc_systematic_unique`, `qc_lifts_no_four_cycles`).

Parity blocks serialize into $`p_{\mathrm{ser}}[0 .. 3k - 1]`$ in involutive row order `7, 3, 5, 1, 6, 2, 4, 0, 8..23` (`kQcRowOrder`). Defining cumulative parity counts $`D = [\lceil k/7 \rceil, \lceil k/3 \rceil, k, 2k, 3k]`$ for `rate` $`q \in \{0, 1, 2, 3, 4\}`$ (`rates 7/8, 3/4, 1/2, 1/3, 1/4`), redundancy version $`\mathrm{rv} \in \{0, \dots, 4 - q\}`$ transmits (`rv_transmitted_bits` in `src/vara_hf/engine.cpp`):

```math
L_{\mathrm{tx}}(k, q, \mathrm{rv}) = \begin{cases}
k + D_q, & \mathrm{rv} = 0, \\
\dfrac{k}{4} + \bigl(D_{q + \mathrm{rv}} - D_{q + \mathrm{rv} - 1}\bigr), & 1 \le \mathrm{rv} \le 4 - q,
\end{cases}
```

where `rv = 0` emits all $`k`$ systematic bits $`u[0 .. k-1]`$ followed by $`p_{\mathrm{ser}}[0 .. D_q - 1]`$, and `rv >= 1` emits systematic quarter $`u[(\mathrm{rv} - 1)\tfrac{k}{4} .. \mathrm{rv}\tfrac{k}{4} - 1]`$ followed by the disjoint incremental parity slice $`p_{\mathrm{ser}}[D_{q + \mathrm{rv} - 1} .. D_{q + \mathrm{rv}} - 1]`$ (`BobcatBounds.ir_prefix_nested`). Control frames encode `C64 = H48 || CRC16(0x1021)` into `128` bits via `CONTROL_WAVA` (`K = 9`) or `CONTROL_EBCH` (`eBCH(128, 64)` `OSD-2` then `OSD-3`).

### 3.2 Policy-Pinned Combining, `>= 2`-Sweep BP Exit, 48-D `k=128` Rescue & Trusted ACK (Theorems `60–61`, `64`)

1. **Session Policy Pinning & Exact Observation Fold (`BobcatBounds.harq_merge_likelihood`):** `bobcat_vara_hf_init` pins the session `bobcat_verify_policy_t` (`fa_bits >= 24`, `odds_bits >= 20`, `looks >= (k == 128 ? 8 : 4) * (5 - rate)`). `bobcat_vara_hf_combine` accepts `rx->policy == NULL` to inherit the pinned policy (or checks exact byte equality against it), enforces monotonic `(rv, repeat)` progression (`BobcatBounds.harq_replay_no_change`), and accumulates unclipped `int32_t` `Q8` sums (`<= 8` systematic / `<= 4` parity visits):

```math
D_{\mathrm{merged}}(b)
= \frac{1}{2}\!\left(\sum_{i} \lvert x_i \rvert - (1 - 2b)\sum_{i} x_i\right).
```

2. **Full-Width Cyclic SIMD Rows, `>= 2`-Sweep BP Fixed-Point Exit & 48-D Affine `k = 128` Rescue (`1,177` Proposals):** Each check row cyclically rotates its three systematic sub-blocks into an L1-resident contiguous buffer `rot_buf[3][256]` (with the first `Z` lanes active per row) (using power-of-two mask `& (Z - 1)`) so `qc_ldpc_row_minsum` executes a single full-width SIMD pass over all $`Z`$ lanes without segment fragmentation. Early BP termination requires **`>= 2` completed sweeps (`sweep >= 2`)** in which two consecutive completed sweeps both validate `H48 + CRC-32C`, satisfy zero QC parity-check syndrome across all active rows, and reach an exact fixed point across hard systematic decisions, BP variable totals, and check-to-variable edge messages (never stopping after 1 sweep against pre-sweep channel hard decisions, preserving exact posterior reliability ordering for MRIP/rescue). Candidates are deduplicated by 64-bit FNV-1a hashing + `memcmp` over the **decoded `(k - 80) / 8` payload bytes** (and analytic MRIP neighbor checks compare complete `k / 8` systematic bytes). At `k = 128`, whenever BP returns `BOBCAT_ERR_UNCORRECTABLE` or `BOBCAT_ERR_REJECTED_UNVERIFIED`, rescue folds `H48 + CRC-32C` into `.rodata`-precomputed difference rows, searching an exact **48-dimensional affine code** ($`1 + 48 + \binom{48}{2} = \mathbf{1{,}177}`$ 100% header+CRC-valid order-2 proposals under the $`2^{-48}`$ prior, zero double CRC credit).
3. **Zero-False-ACK Safety (`BobcatBounds.ack_reference_sound`):** `bobcat_vara_hf_ack` re-executes the verified decode and checks byte-for-byte equality against an independent `trusted_payload` reference before emitting the 128-bit ACK.

---

## 4. Gated Wireless Adapters (`adsb`, `ble`, `rfid`): Encode vs Decode Contracts

- **Experimental Mode S ADS-B `[112, 88, 6]` (`bobcat_adsb_*`, Theorems `25–30`, `48`):** Exact $`d_{\min} = 6`$ with $`A_6 = 224`$ weight-6 codewords proves blind 3-error hard repair is ill-posed (`BobcatBounds.mode_s_three_error_ambiguity`). Both encode and decode require dual `BOBCAT_EXPERIMENTAL_ADSB` opt-in on `ctx->flags` and `params->flags`:
  - **Encode (`bobcat_adsb_encode`):** Validates an 11-byte (`88`-bit) payload with `DF == 17` or `(DF == 18 && CF == 0)` (matching `known_address` if supplied) and appends 24-bit Mode S parity (`0xFFF409`) into a 14-byte (`112`-bit) frame.
  - **Decode (`bobcat_adsb_decode`):** Requires `fa_bits >= 24`, `odds_bits >= 10`, `looks >= 1`, $`\ge 16`$ reference observations with $`\ge 1`$ nonzero post-scale reference and `ref_lo >= 0`, 112 `Q12` PPM sum samples with $`\ge 96`$ valid sums in `[2048, 6144]` outside declared `<= 16`-bit bursts, valid `DF == 17` or `(DF == 18 && CF == 0)` syntax, exact match to any supplied `known_address` (`!= BOBCAT_NO_INDEX`), `track_confirmed == 1` with `known_address` whenever `BOBCAT_CHECK_TRACK` is explicitly requested (including 0- and 1-bit corrections) or whenever $`\ge 2`$ bits change (winner eligibility requires $`\le 4`$ non-burst bit changes while all valid codewords remain in the posterior denominator; equal raw disagreement cost between the top two sorted candidates sets `BOBCAT_V_TIE` and vetoes acceptance), $`\le 14`$-column / $`\le 16`$-bit-burst affine elimination (nullity $`\le 6`$), and `bobcat_verify` acceptance, committing the full 14-byte verified frame.
- **BLE Coded PHY (`bobcat_ble_*`, `spreading` $`S \in \{2, 8\}`$):**
  - **Encode (`bobcat_ble_encode`):** Encodes byte-aligned `pdu_bits` (`16..2056`) + `CRC-24 0x00065B` through two zero-tail `K = 4` (`0x0F, 0x0D`) FEC blocks and `S = 2` or `S = 8` pattern mapping into `296 + S * (pdu_bits + 27)` wire chips.
  - **Decode (`bobcat_ble_decode`):** Demaps chip LLRs, requires Block 1 to recover the configured `access_address` and matching coding indicator `CI` (`S = 2` vs `8`), requires sync evidence ($`\ge 1`$ nonzero post-scale reference observation and `ref_lo >= 0`), and expands Block-2 list Viterbi (`1 -> 8 -> 16 -> 32`) under a single look budget—stopping once the configured list cap is reached, OR after a candidate passes both CRC-24 and PDU syntax (including decoded PDU length byte `== pdu_bits / 8 - 2`) whenever either the search frontier is empty or the best fully valid candidate clears the `(odds_bits + 6) * 256` cost gap—then re-encodes and scores candidates in **original chip coordinates** (`CRC | SYNTAX | SYNC | REENCODE`, setting raw-cost `BOBCAT_V_TIE` when the top two sorted candidates tie on disagreement cost) through `bobcat_verify`.
- **UHF RFID Gen2 (`bobcat_rfid_*`, `EPC` & `QUERY`):**
  - **Encode (`bobcat_rfid_encode`):** `EPC` validates a 14-byte `PC + EPC` payload (`PC` length field `0x06`, `XPC` bit clear), appends complemented `CRC-16 0x1021`, and line-encodes `128` bits into `256` `FM0` or `Miller` (`m in {2, 4, 8}`) half-symbols (`32 B`); `QUERY` validates 17-bit prefix `1000` (`3 B` with zero pad) and appends `CRC-5 0x09` into `22` bits.
  - **Decode (`bobcat_rfid_decode`):** `EPC` runs list-`<= 16` half-symbol MLSE (`u = 106`, residue `0x1D0F`, `CRC | SYNTAX | SYNC | REENCODE`) gated by `bobcat_verify`; `QUERY` hard-slices `22` PIE LLRs (`u = 13`) with **zero CRC-5 bit repair** and gates acceptance via `bobcat_verify`.
