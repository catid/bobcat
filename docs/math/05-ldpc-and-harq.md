# Chapter 5: HF LDPC, QRN Robustness, VARA IR-HARQ & Gated Wireless Receivers

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Weak-signal HF digital modes, deep-fading incremental-redundancy links, and low-SNR wireless receivers combine sparse parity-check graphs with bursty atmospheric noise and strict framing rules. Bobcat addresses these regimes through three interoperable subsystems—all strictly governed by `bobcat_verify` and zero-allocation workspaces:

1. **`bobcat_ldpc_hf_*`** — Layered normalized min-sum belief propagation (`BP`) with optional `OSD-1..3` rescue across 22 pinned Ham, CCSDS, Codec2, and FreeDV LDPC profiles.
2. **`bobcat_vara_hf_*`** — Impulse-noise (`QRN`) variance blanking, 5-lift rate-compatible quasi-cyclic LDPC (`BHF1`), transactional incremental-redundancy HARQ combining, and session-bound trusted-reference ACK issuance.
3. **`bobcat_adsb_*` / `bobcat_ble_*` / `bobcat_rfid_*`** — Gated wireless adapters enforcing exact protocol syntax, framing, and residual-check constraints before commit.

These constructions are formalized by Lean 4 theorems **`25–30`**, **`48`**, **`54–61`**, and **`64`**.

---

## 1. Layered Normalized Min-Sum LDPC & Hybrid BP+OSD (`bobcat_ldpc_hf`)

The [NEON short-check update](../../code_math.md) computes each extrinsic minimum by partitioning the other lanes. It keeps the layered row order even when several magnitudes tie.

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

3. **Unclipped Total Update:** Update every neighbor total in signed 16-bit integers using the unclipped delta $`T_v \leftarrow T_v - e_{c,v}^{\mathrm{old}} + e_{c,v}^{\mathrm{new}}`$. Across the 22 LDPC profiles sharing 16 parent graphs, the maximum variable degree is $`54`$ (in `H_1024_2048_4f`), so unshortened totals satisfy $`\lvert T_v \rvert \le 127 + 54 \cdot 127 = 6985`$ and `-16384`-pinned shortened FreeDV variables stay inside $`[-16384 - 54 \cdot 127,\; 6985] = [-23242,\; 6985] \subset [-32768,\; 32767]`$ without `int16_t` overflow (`BobcatBounds.minsum_layer_bounded`). Full syndrome and outer CRC/syntax checks run after every iteration (`iterations` $`\in [1, 32]`$, default `25`).

### 1.2 The 22 Pinned LDPC Profiles (16 Parent Graphs) & FreeDV Shortening (Theorem `54`)

Every native graph (`IDs 1..16`) satisfies $`\mathrm{rank}(H) = n - k`$, $`\mathrm{rank}(G) = k`$, and $`G H^{\mathsf{T}} = 0`$ over $`\mathbb{F}_2`$ (`BobcatBounds.ldpc_systematic_kernel`). Large sparse matrices (`IDs 12–16`, up to `25,474` check edges) reside strictly in read-only CSR tables without expanding dense generators into caller workspaces.

| IDs | Profile Family | $`(n, k, u)`$ | Edges | Scale $`\alpha`$ | Max OSD | Outer Check / Framing |
|---|---|---|---:|---|---:|---|
| `1` | `FT8` / `FT4` | `(174, 91, 77)` | `522` | `7/8` | `3` | CRC-14 `0x2757` (5 zero pad) + `SYNC` |
| `2` | `MSK80` (legacy MSK144) | `(128, 80, 72)` | `384` | `7/8` | `3` | 8-bit WSJT-X Jenkins `nhash` (`genmsk144.f90`, `SYNTAX`, 0 extra credit; no `CRC-12` profile) |
| `3` | `MSK90` (modern MSK144) | `(128, 90, 77)` | `384` | `7/8` | `3` | CRC-13 `0x15D7` (6 zero pad) + `SYNC` |
| `4, 5` | `FST101` / `FST74` | `(240, 101, 77)` / `(240, 74, 50)` | `720` | `7/8` | `3` | CRC-24 `0x00065B` + `SYNC` |
| `6–8` | CCSDS `TC128 / 256 / 512` | `(128,64)`, `(256,128)`, `(512,256)` | `512`–`2048` | `3/4` | `3 / 2 / 0` | $`4 \times 8`$ circulant ($`z = n/8`$, systematic) |
| `9–16` | Codec2 `HRA56` .. `C2_4096_8192` | `(112,56)` .. `(8192,4096)` | `279`–`25474` | `7/8` | `2` (`9–11`), `0` (`12–16`) | Running-XOR parity accumulation |
| `17–21` | FreeDV `DATAC0/1/3/4/13` | `n = 256..8192`, `u = 112..4080` | parent | `7/8` | `2` (`17`), `0` (`18–21`) | CRC-16 `0x1021` (seed `0xFFFF`), fixed-`1` shortening |
| `22` | FreeDV `C2_2020` | `(420, 312, 312)` (`84` fixed `1`s) | parent `13` | `7/8` | `0` | Fixed-`1` shortened `HRAB396` (no outer CRC) |

For shortened FreeDV modes (`DATAC4`: `576` fixed ones; `DATAC13`: `128`; `C2_2020`: `84`), the encoder appends $`k - s`$ constant `1` bits before parity generation and transmits only the $`s`$ sent systematic bits plus parity. During BP, shortened variables are pinned to `-16384` in `int16_t` (clamped to `-127` when forming check-row two-minimum extrinsics) with forced hard bit `1`, while `bobcat_verify` scores **only transmitted wire coordinates** under prior $`2^{-u}`$.

### 1.3 Hybrid BP + OSD Rescue & CRC Folding

When BP fails to converge or its candidate is rejected by `bobcat_verify` and rescue is enabled (`order > 0`, reserving `looks >= 2`), Bobcat passes the final BP posterior magnitudes $`\lvert T_v \rvert`$ to MRIP column ordering (Chapter 3) while keeping **original channel `Q8` LLRs** for hard decisions and scoring. Rescue runs complete `OSD-2`, followed optionally by a pruned order-3 pass over all $`\binom{32}{3} = 4960`$ triples among the 32 weakest pivots (or complete `OSD-3` on `TC128`). On `FT8`, `fold_crc = 1` composes the CRC-14 encoder with the 91-row LDPC generator into a 77-row subcode (`BOBCAT_V_FOLDED`, zero CRC residual rank, zero double credit per Theorem `40`), restricted to standard type-1 callsign/grid messages.

---

## 2. QRN Impulse-Noise Robust Transform (`bobcat_vara_hf_qrn`, Theorem `56`)

For nine pilots the [median network](../../code_math.md) finds the same order statistic using fixed comparisons. Each group of full vectors can use signed saturation if its smallest clipped magnitude guarantees saturation in every lane.

Atmospheric HF lightning impulses (`QRN`) inject extreme amplitude spikes that corrupt Gaussian LLR scaling if left unmitigated. For each OFDM symbol (`symbols` $`\in [1, 512]`$, `tones` $`\in [1, 256]`$, `pilots` $`\in [5, 64]`$), let $`r`$ be the lower median of widened absolute Q12 pilot residuals (after subtracting known pilots). With caller bounds $`1 \le v_{\mathrm{floor}} \le v_{\mathrm{nom}} \le 2^{28}`$ in Q24 variance units, `bobcat_vara_hf_qrn` computes:

```math
v = \min\!\Bigl(2^{32} - 1,\; \max\!\bigl(v_{\mathrm{floor}},\, \mathrm{RNE}(s_{\mathrm{Q20}}(P)\, r^2 / 2^{20})\bigr)\Bigr),
\qquad
a = 4096 + 3\,\lfloor \sqrt{v} \rfloor.
```

Here $`s_{\mathrm{Q20}}(P) = \mathrm{round}\!\bigl(2^{20} / \mathbb{E}[\lvert Z \rvert_{(k:P)}^2]\bigr)`$ for $`k = \lfloor (P - 1) / 2 \rfloor + 1`$ (`kQrnPilotScaleQ20[P]`, e.g., $`s_{\mathrm{Q20}}(9) = 1910338`$, approaching $`2304885`$ in Q20 units—so the normalized factor $`s_{\mathrm{Q20}}(P) / 2^{20}`$ approaches $`2304885 / 2^{20} \approx (1 / \Phi^{-1}(3/4))^2 \approx 2.198109`$—as $`P \to \infty`$) scales the zero-centered Gaussian sample median squared so the ideal continuous estimator $`r^2 / \mathbb{E}[\lvert Z \rvert_{(k:P)}^2]`$ is finite-sample unbiased for each pilot count $`P \in [5, 64]`$ prior to Q20/RNE integer rounding and $`[v_{\mathrm{floor}},\, 2^{32} - 1]`$ clamping. Two nonlinear safeguards then bound impulse influence:

1. **Whole-Symbol Blanking:** If $`4 v \gt 81 v_{\mathrm{nom}}`$ (i.e., $`\sqrt{v} \gt 4.5 \sqrt{v_{\mathrm{nom}}}`$), every tone in the symbol is blanked to exact `0` LLR (while still returning $`v`$ in `variance_q24`).
2. **Winsorized Integer LLR Clipping:** Otherwise, each equalized Q12 tone sample $`y`$ is winsorized to $`[-a, a]`$ and mapped via exact two-limb integer rounding to:

```math
\ell = \mathrm{clip}_{[-4096,\, 4096]}\!\left(\mathrm{RNE}\!\left(\frac{2^{21}\,\mathrm{clip}_{[-a,\, a]}(y) \cdot 1549082005}{2^{30}\, v}\right)\right).
```

For any fixed pilot vector, the tone map is **odd**, **non-decreasing**, and **strictly bounded** to $`[-4096, +4096]`$ in `Q8`—capping any single tone's evidence at $`16`$ bits (`BobcatBounds.qrn_bounded_odd_monotone`).

---

## 3. Open HF Profile (`BHF1`): 5-Lift QC-LDPC, Nested IR-HARQ & Trusted ACK

### 3.1 Five-Lift Lower-Bidiagonal Rate-Compatible QC-LDPC (Theorems `57–58`)

`bobcat_vara_hf` defines an open rate-compatible mother code family $`(4k, k)`$ across five lifts $`k \in \{128, 256, 512, 1024, 2048\}`$ with circulant size $`Z = k / 8 \in \{16, 32, 64, 128, 256\}`$ (`8` systematic blocks, `24` parity blocks, `24` check-block rows). Initializing $`p_{-1, t} = 0`$, each parity bit is computed by a single-pass lower-bidiagonal recurrence (`BobcatBounds.qc_systematic_unique`):

```math
p_{r, t} = p_{r - 1, t} \oplus \bigoplus_{j = 0}^{2} u_{(r + d_j) \bmod 8,\; (t + s_{r, j}) \bmod Z},
\qquad 0 \le r \lt 24, \quad 0 \le t \lt Z,
```

with block-column offsets $`(d_0, d_1, d_2) = (0, 1, 3)`$ for $`r \in [0, 7]`$, $`(0, 2, 5)`$ for $`r \in [8, 15]`$, and $`(0, 3, 7)`$ for $`r \in [16, 23]`$, using 24 pinned shift triples $`(s_{r,0}, s_{r,1}, s_{r,2})`$.

Across **all five lifts**, the parity submatrix is lower-bidiagonal of full rank $`3k`$, every lifted Tanner graph is **4-cycle-free**, simple 6-cycle counts drop monotonically as `18, 8, 2, 1, 0` with increasing $`Z`$, and the weight-3 columns of $`p_7`$ are pairwise distinct across all $`k`$ systematic unit vectors, proving punctured RV0 minimum distance $`d_{\min} \ge 4`$ (`BobcatBounds.qc_lifts_no_four_cycles`).

### 3.2 Nested IR-HARQ Slicing & Control Framing (Theorem `59`)

The [control decoder](../../code_math.md#vara-control-wava) reuses pass-two survivors only if every state metric changes by the same amount. It still traces all four passes and verifies the complete legal set.

Parity blocks serialize in the involutive row order `7, 3, 5, 1, 6, 2, 4, 0, 8, 9, ..., 23` (maximizing early-prefix check coverage). Cumulative distinct parity counts $`D = [\lceil k/7 \rceil, \lceil k/3 \rceil, k, 2k, 3k]`$ define five nominal rates (`7/8, 3/4, 1/2, 1/3, 1/4`):

| Lift $`k`$ | $`Z`$ | Rate `7/8` $`D[0]`$ | Rate `3/4` $`D[1]`$ | Rate `1/2` $`D[2]`$ | Rate `1/3` $`D[3]`$ | Rate `1/4` $`D[4]`$ |
|---:|---:|---:|---:|---:|---:|---:|
| `128` | `16` | `19` | `43` | `128` | `256` | `384` |
| `256` | `32` | `37` | `86` | `256` | `512` | `768` |
| `512` | `64` | `74` | `171` | `512` | `1024` | `1536` |
| `1024` | `128` | `147` | `342` | `1024` | `2048` | `3072` |
| `2048` | `256` | `293` | `683` | `2048` | `4096` | `6144` |

Starting from rate index $`q \in \{0..4\}`$, redundancy version `rv = 0` sends the full systematic block $`U_k = \texttt{H48(DATA,0,0)} \mathbin{\Vert} \texttt{payload}(k - 80) \mathbin{\Vert} \texttt{CRC32}`$ (`0x1EDC6F41`) followed by $`P[0 : D[q]]`$. Each subsequent `rv` $`= j \in \{1 .. 4 - q\}`$ sends the systematic quarter $`U_k[(j-1)k/4 : j k / 4]`$ followed by the next disjoint parity increment $`P[D[q + j - 1] : D[q + j]]`$, forming nested contiguous partitions (`BobcatBounds.ir_prefix_nested`). Control frames encode `C64 = H48 || CRC16(0x1021)` into `128` bits via either `CONTROL_WAVA` (`K = 9`, `0x1AF, 0x11D`) or `CONTROL_EBCH` (`eBCH(128, 64)` order 2 then order 3), with exact analytic enumeration over all $`3 \cdot 4 \cdot (5 - q)`$ legal tuples.

### 3.3 Transactional HARQ Combining & Deterministic Zero-False-ACK (Theorems `60–61`, `64`)

```text
  Verified Control Round (session, seq, k, rate, rv, repeat)
           │
           ▼  [validate tuple, monotonic (rv, repeat), visit caps in scratch]
  bobcat_vara_hf_combine  ──(invalid / replay)──► ERR_DUPLICATE / BAD_STATE (0 writes!)
           │ (valid)
           ▼  [atomic state update: int32 Q8 sum, visit count, abs-sum & ref offset]
  bobcat_vara_hf_decode   ──► 25-sweep BP (+ OSD-2 at k=128) ──► bobcat_verify (fa>=24, odds>=20)
           │ (accepted == 1)
           ▼  [bobcat_vara_hf_ack: rerun verified decision + exact byte compare]
  Compare recovered payload == trusted_payload ──(match)──► Emit 128-bit ACK
```

1. **Exact Observation-Fold Identity (`BobcatBounds.harq_merge_likelihood`):** `combine` stores unclipped `int32_t` canonical `Q8` sums and per-coordinate visit counts (capped at `8` per systematic bit and `4` per parity bit, bounding every accumulator within $`[-262136, +262136]`$). Tracking a single global sum of observation magnitudes $`\Sigma_{\mathrm{abs}} = \sum_i \lvert x_i \rvert`$ recovers the exact multi-round disagreement cost of any candidate bit $`b \in \{0, 1\}`$ without storing individual historical rounds:

```math
D_{\mathrm{merged}}(b)
= \frac{1}{2}\!\left(\sum_{i} \lvert x_i \rvert - (1 - 2b)\sum_{i} x_i\right).
```

2. **Validate-Before-Write Non-Mutation (`BobcatBounds.harq_replay_no_change`):** Allowed round progressions from `(rv, repeat)` are strictly `(rv, repeat + 1)` or `(rv + 1, 0)` (starting at `(0, 0)`). Replays return `BOBCAT_ERR_DUPLICATE` and gaps/reversals return `BOBCAT_ERR_BAD_STATE` with **zero mutation** to persistent state.
3. **Zero-False-ACK Safety (`BobcatBounds.ack_reference_sound`):** `bobcat_vara_hf_ack` never emits an ACK from a CRC match alone. It re-executes the verified decode (`fa_bits >= 24`, `odds_bits >= 20`) and checks **byte-for-byte equality** between the recovered payload and an independent, session-bound `trusted_payload` reference—making wrong-payload ACK issuance deterministically impossible under a truthful reference. (For `session = 0x1234`, `sequence = 0x5678`, `k = 128`, `q = 0`, zero 6-byte payload: `C64 = 412345678000107c`, WAVA control `96ab03705c47e023e075c00003bdbd47`, RV0 `147` bits `412345678000000000000000e224644af02480`, ACK at `rv=1, rep=0` is `612345678008a47c` $`\mapsto`$ `985d2f705c47e023e075c0ef836f02f7`.)

---

## 4. Gated Wireless Adapters (`adsb`, `ble`, `rfid`)

### 4.1 Experimental Mode S ADS-B `[112, 88, 6]` & 3-Error Ambiguity (Theorems `25–30`, `48`)

1090 MHz Mode S extended squitter (`DF17` and `DF18` with `CF = 0`) protects 88 payload bits with CRC-24 polynomial `0x1FFF409` (zero seed, MSB-first, $`M = 2^{83} + 2^{80}`$ legal messages). Because a CRC-24 over 112 bits is a **weak short linear code**, Bobcat proves its exact combinatorial limits in Lean 4 (`ADSB.lean`, `25–30`):

- Every zero-syndrome 112-bit word has **even Hamming weight** (`25`).
- All $`112`$ single-bit and all $`\binom{112}{2} = 6216`$ two-bit error patterns produce distinct nonzero syndromes (`26`), ruling out weights $`1..5`$ (`27`).
- **Exact $`d_{\min} = 6`$ (`28–29`):** Explicit zero-syndrome witness support `[0, 1, 34, 57, 81, 107]` has weight `6`; exhaustively there are $`A_6 = 224`$ weight-6 codewords, generating $`2240`$ unordered triple collisions and leaving only $`225{,}685`$ occupied syndrome residues out of $`\binom{112}{3} = 227{,}920`$ triples.
- **Provable 3-Error Ambiguity (`30`):** Splitting any weight-6 codeword into two disjoint triples yields a received vector equidistant (Hamming distance `3`) from `0` and that codeword—proving blind 3-error hard repair is mathematically ill-posed.

Accordingly, both `bobcat_adsb_encode` (11-byte `DF17` or `DF18` `CF = 0` payload -> 14-byte CRC-24 wire frame) and `bobcat_adsb_decode` are **default-disabled**, requiring `BOBCAT_EXPERIMENTAL_ADSB` on **both** context and params. On reception, `bobcat_adsb_decode` additionally sets `BOBCAT_V_EXPERIMENTAL`, enforces `fa_bits >= 24`, `odds_bits >= 10`, independent `TRACK` confirmation whenever $`\ge 2`$ bits change, coherent PPM sum-band validation ($`\ge 96`$ of `112` Q12 sums $`a + b \in [2048, 6144]`$ outside bursts + 16-half-slot preamble `1010000101000000`), and restricted affine elimination over either the 14 least reliable columns or a declared contiguous 1–16 bit burst (nullity $`\le 6`$, $`\le 64`$ affine words, $`\le 4`$ non-burst flips, full 24-column solve prohibited).

### 4.2 BLE Coded PHY (`S = 2, 8`) & RFID Gen2 (`EPC`, `Query`)

- **BLE Coded PHY (`bobcat_ble_*`):** Encodes two zero-tail `K = 4` (`0x0F, 0x0D`) FEC blocks after the preamble: Block 1 carries 32-bit Access Address + 2-bit CI (`00` for $`S = 8`$, `10` for $`S = 2`$) + 3-bit `TERM1` mapped via `0 -> 0011, 1 -> 1100` (`296` chips), decoded **unrestricted** before verifying AA and CI. Block 2 computes CRC-24 `0x00065B` over LSB-first PDU octets (`16..2056` bits), whitens PDU+CRC with `w = 0x40 + channel` (`0x44` feedback), appends `TERM2`, and applies identity ($`S = 2`$) or 4-chip mapping ($`S = 8`$), totaling `296 + S * (pdu_bits + 27)` chips. Soft decoding accumulates `L0 + L1 - L2 - L3` in `int32` for 4-chip proposals, expands list size `1 -> 8 -> 16 -> 32` only on CRC failure under one look budget, and re-encodes/scores candidates in **original chip coordinates** (`u = pdu_bits`, `CRC | SYNTAX | SYNC | REENCODE`).
- **RFID Gen2 (`bobcat_rfid_*`):** `BOBCAT_RFID_EPC` decodes `128` bits (`16`-bit PC with fixed 6 bits `00110` + `XI = 0`, `96`-bit EPC, complemented CRC-16 `0x1021` seed `0xFFFF`, raw residue `0x1D0F`, $`u = 106`$) from `256` half-symbol LLRs via private FM0/Miller MLSE (`list <= 16`), scoring in original half-symbol coordinates with `CRC | SYNTAX | SYNC | REENCODE`. `BOBCAT_RFID_QUERY` slices `22` PIE-demodulated LLRs (`1000` command + `13` free bits + CRC-5 `0x09`, seed `0x09`, zero residue) once with zero CRC-5 repair and gates via `bobcat_verify`.
