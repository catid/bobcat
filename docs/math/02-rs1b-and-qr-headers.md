# Chapter 2: Cyclic Reed–Solomon (`rs1b`), `GFNI` Transport & QR Headers

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Short-frame optical, satellite, and packet-radio links all rely on 1-byte Reed–Solomon codes over $`\mathbb{F}_{2^8}`$, yet historical standards disagree on both the defining degree-8 irreducible polynomial (`0x11D`, `0x12D`, `0x187`) and the coordinate basis (conventional polynomial vs Berlekamp trace-dual). Bobcat unifies all four wire representations behind one hardware-accelerated algebraic engine (`bobcat_rs1b_*`) using single-instruction `GFNI` field-isomorphism transport into the AES modulus `0x11B`, division-free 49-byte RiBM decoding, 64-lane GMD/Chase-II and bit-erasure soft decoding, and exact ML optical header codecs (`bobcat_qr_header_encode`, `bobcat_qr_header_decode_soft`).

The core field, transport, and bounded-distance theorems are formally closed in Lean 4 theorems **`01–18`**.

---

## 1. The Four Wire Fields & `GFNI` Transport Groupoid

### 1.1 Supported $`\mathbb{F}_{2^8}`$ Representations (Theorems `01–02`)

Every allowed RS parameter set obeys $`1 \le k \lt n \le 255`$, parity width $`r = n - k`$, $`0 \le \mathrm{fcr} \lt 255`$, and $`1 \le \mathrm{prim} \lt 255`$ with $`\gcd(\mathrm{prim}, 255) = 1`$. Shortening prepends $`255 - n`$ virtual zero symbols. Defining $`\alpha = \texttt{0x02}`$ ($`x`$) and $`\beta = \alpha^{\mathrm{prim}}`$, systematic encoding appends the remainder of $`m(x) x^r`$ divided by the generator polynomial:

```math
g(x) = \prod_{i=0}^{r-1} \bigl(x + \beta^{\mathrm{fcr} + i}\bigr),
\qquad
\text{wire locator } X_j = \beta^{n - 1 - j}, \quad 0 \le j \lt n.
```

| Standard Profile | Modulus | `fcr`, `prim` | Basis | Notes |
|---|---:|---|---|---|
| QR Code, IL2P header | `0x11D` | `0, 1` | `POLY` | All 160 QR splits; IL2P `RS(15, 13)` on scrambled octets |
| libcimbar, FX.25 | `0x11D` | `1, 1` | `POLY` | `RS(155, 125)` and shortened parity $`r \in \{16, 32, 64\}`$ |
| ISO Data Matrix ECC 200, Aztec-8 | `0x12D` | `1, 1` | `POLY` | Includes `RS(243, 175)` and both 144-square parity layouts |
| CCSDS TM Space Data | `0x187` | `112, 11` (`r=32`) / `120, 11` (`r=16`) | `POLY` or `CCSDS_DUAL` | Dual conversion covers both data and parity octets |

All four moduli $`\{\texttt{0x11B}, \texttt{0x11D}, \texttt{0x12D}, \texttt{0x187}\}`$ are irreducible over $`\mathbb{F}_2[x]`$, and every nonzero byte satisfies $`x \cdot x^{254} = 1`$ (`BobcatBounds.gf8_moduli_irreducible`, `BobcatBounds.gf8_mul_inverse`).

### 1.2 Berlekamp Trace-Dual Basis for CCSDS `0x187` (Theorem `06`)

Under `BOBCAT_BASIS_CCSDS_DUAL`, a polynomial field element $`x \in \mathbb{F}_{2^8} = \mathbb{F}_2[\alpha]/(\texttt{0x187})`$ is transmitted in the Berlekamp trace-dual coordinates matching `libfec` `Taltab` ordering:

```math
u_j = \mathrm{Tr}_{\mathbb{F}_{2^8}/\mathbb{F}_2}\!\bigl(x\,\alpha^{117(7 - j)}\bigr)
= \sum_{s=0}^{7} \bigl(x\,\alpha^{117(7 - j)}\bigr)^{2^s},
\qquad 0 \le j \lt 8.
```

Mapping polynomial basis to dual basis takes unit columns `0x01, 0x02, ..., 0x80` to `7b, af, 99, fa, 86, ec, ef, 8d`. In particular, dual multiplicative identity is `0x7b` and dual $`\alpha`$ is `0xaf`.

### 1.3 Single-Instruction `VGF2P8AFFINEQB` Transport Groupoid (Theorems `03–08`)

Because Intel `GFNI` (`VGF2P8MULB`) multiplies bytes natively modulo the AES polynomial `0x11B`, Bobcat transports any wire representation $`s \in \{\texttt{11D}, \texttt{12D}, \texttt{187-poly}, \texttt{187-dual}\}`$ into `0x11B` in a **single** `VGF2P8AFFINEQB` instruction using an $`8 \times 8`$ binary matrix packed into a 64-bit integer $`M`$:

```math
F_M(x)_i = \operatorname{parity}\!\Bigl(x \mathbin{\&} \bigl((M \mathbin{\gg} (56 - 8i)) \mathbin{\&} 255\bigr)\Bigr),
\qquad 0 \le i \lt 8.
```

The identity matrix is `0x0102040810204080`. The exact verified 64-bit direct-operand transport tables are:

| Source Representation $`s`$ | Image of `0x02` in `0x11B` | Forward $`F_s : s \to \texttt{0x11B}`$ | Inverse $`F_s^{-1} : \texttt{0x11B} \to s`$ |
|---|---:|---:|---:|
| `0x11D` polynomial | `0x03` | `0xffaacc88f0a0c080` | `0xffaacc88f0a0c080` |
| `0x12D` polynomial | `0x09` | `0xef18a8fa08980cf0` | `0x4b98501012368622` |
| `0x187` polynomial | `0x27` | `0x9f829abc34466cb8` | `0x8dfe88e4e27a56fc` |
| `0x187` dual (`0xaf`) | `0x27` | `0xf7fbd03d910e678e` | `0x5123cccfe1bb45a0` |
| `0x187` poly $`\to`$ dual | `0xaf` | `0xc75bf2ef0d6b69fe` | `0x9460b3371c3edd9b` |

```text
       0x11D (poly) ◄── 0xffaacc88f0a0c080 ──►┐
       0x12D (poly) ◄── 0xef18a8fa08980cf0 ──►├──► AES 0x11B (VGF2P8MULB core)
       0x187 (poly) ◄── 0x9f829abc34466cb8 ──►┤
       0x187 (dual) ◄── 0xf7fbd03d910e678e ──►┘
```

Because each $`F_s`$ is a field isomorphism ($`F_s(a \oplus b) = F_s(a) \oplus F_s(b)`$ and $`F_s(a \cdot_s b) = F_s(a) \cdot_{\texttt{11B}} F_s(b)`$), composing $`\phi_{s,t} = F_t^{-1} \circ F_s`$ forms a coherent transport groupoid across all four wire representations. Notably, the direct map `0x187 -> 0x11D` (`0x9dc0f204a6fed4b8`) sends `0x02` to $`\texttt{0x34} = \texttt{0x02}^{106}`$ in `0x11D`, so CCSDS `prim = 11` transports cleanly to $`\mathrm{prim}' = 106 \cdot 11 \bmod 255 = 146`$ with unchanged `fcr` (`BobcatBounds.gf8_transport_groupoid`).

**Worked Wire Parity Fixtures:** Feeding $`k - 1`$ zero wire octets followed by a single final wire octet `0x01` yields the exact parity hex vectors:

| Parameters | Expected Parity Hex |
|---|---|
| `0x11D`, `fcr=0, prim=1, r=7` | `7f7a9aa40b4475` |
| `0x11D`, `fcr=0, prim=1, r=2` | `0302` |
| `0x11D`, `fcr=1, prim=1, r=30` | `b5ff52e4454a6eaed2697643ad678b15d241e9f2e9494b6f75b074994559` |
| `0x12D`, `fcr=1, prim=1, r=24` | `c13260b8b50c7cfeac05159bdffbc59b15b0276dcd58be34` |
| `0x187`, `fcr=112, prim=11, r=32` (poly) | `5b7f56101e0deb61a5082a3656ab207120ab56362a08a561eb0d1e10567f5b01` |
| `0x187`, `fcr=112, prim=11, r=32` (dual) | `660827f283411b8b28e61fad2759c879c85927ad1fe6288b1b4183f227086601` |

---

## 2. Algebraic Bounded-Distance Decoding & Division-Free 49-Byte RiBM

The [NEON syndrome loop](../../code_math.md) combines four Horner steps by linearity of polynomial reduction.

### 2.1 Syndromes, Erasure Convolution & Berlekamp–Massey (Theorems `09–12`)

Given received symbols $`y_0, \dots, y_{n-1}`$ and declared erasure set $`E \subseteq \{0, \dots, n-1\}`$ with $`e = \lvert E \rvert \le r`$:

1. **Horner Syndromes:** Compute $`S_i = \sum_{j=0}^{n-1} y_j X_j^{\mathrm{fcr} + i}`$ for $`0 \le i \lt r`$, where $`X_j = \beta^{n-1-j}`$ are nonzero and pairwise distinct (`BobcatBounds.rs_roots_distinct`). Short-circuit clean words only after verifying $`e \le r`$.
2. **Erasure Locator & Modified Syndromes:** Form $`\Gamma(z) = \prod_{j \in E} (1 + X_j z)`$ and convolve with $`S(z) = \sum_{i=0}^{r-1} S_i z^i`$:

```math
\widetilde{S}(z) = \frac{\bigl(S(z)\,\Gamma(z)\bigr) \bmod z^r}{z^e}
= \sum_{i=0}^{r - e - 1} \tilde{s}_i z^i.
```

Because $`S(z)\Gamma(z)`$ eliminates all pole residues at $`X_j^{-1}`$ for $`j \in E`$, the shifted coefficients $`\tilde{s}_0, \dots, \tilde{s}_{r-e-1}`$ depend solely on unknown errors outside $`E`$ (`BobcatBounds.rs_modified_syndromes`).

3. **Berlekamp–Massey Recurrence:** Initializing $`C(z) = B(z) = 1`$, $`L = 0`$, $`m = 1`$, $`b = 1`$, at step $`i = 0, \dots, r - e - 1`$ compute discrepancy $`d = \tilde{s}_i \oplus \sum_{j=1}^{L} C_j \tilde{s}_{i-j}`$. If $`d = 0`$, increment $`m`$; otherwise update $`C \leftarrow C \oplus (d / b)\, z^m B`$, and if $`2 L \le i`$, set $`L \leftarrow i + 1 - L`$, $`B \leftarrow C_{\mathrm{old}}`$, $`b \leftarrow d`$, $`m \leftarrow 1`$, else increment $`m`$.

### 2.2 Division-Free 49-Byte RiBM Single-Register Layout (Theorem `13`)

Field inversions inside the inner BM loop stall SIMD lanes. Bobcat's optimized $`r \le 32`$ single-word engine uses **Reformulated Inversionless Berlekamp–Massey (RiBM)**, keeping all $`32`$ syndrome/evaluator lanes and all $`17`$ locator coefficients packed inside **49 active bytes of a single 512-bit vector register** (with a separate backup vector $`\Theta`$). Instead of dividing by $`b`$, RiBM updates $`C \leftarrow b \cdot C \oplus d \cdot z^m B`$, preserving a nonzero common scalar factor $`\alpha = C_0 \ne 0`$ across $`(C, \Lambda, \Omega)`$ at every iteration (`BobcatBounds.ribm_scaled_equivalence`). Because both numerator and denominator of Forney's formula scale by $`\alpha`$, the ratio cancels identically without ever normalizing $`C(0)`$.

For $`r \gt 32`$ or locator degree above $`16`$, Bobcat switches cleanly to striped multi-register / arena rows. On non-GFNI SIMD targets (`AVX-512`, `AVX2`, `SSSE3`, `ARMv8.0-A NEON`), fixed multiplications split into low/high nibble table shuffles (`VPSHUFB` / `VTBL`), while variable multiplications use eight carry-reduced masked shifts on x86 and widening polynomial byte products on NEON. Multi-word batches (`B` homogeneous codewords) store one column per SIMD lane across tiled widths `64 / 32 / 16 / 1` with masked inactive lanes and zero out-of-bounds loads.

### 2.3 Chien Search, Forney Magnitudes & Exact Transport Commutation (Theorems `14–18`)

Form the combined locator $`\Lambda(z) = \Gamma(z)\, C(z)`$ and evaluator $`\Omega(z) = (S(z)\Lambda(z)) \bmod z^r`$. Chien search evaluates $`\Lambda(X_j^{-1})`$ strictly over the $`n`$ transmitted wire positions (rejecting pad roots, duplicate roots, or root count $`\ne L + e`$). At every simple root $`X_j^{-1}`$, the formal derivative $`\Lambda'(X_j^{-1})`$ is nonzero in characteristic $`2`$ (dropping even-degree terms), and Forney's formula recovers the exact error magnitude:

```math
\Delta_j = X_j^{1 - \mathrm{fcr}} \frac{\Omega(X_j^{-1})}{\Lambda'(X_j^{-1})},
\qquad
y'_j = y_j \oplus \Delta_j.
```

Post-correction checks require zero recomputed syndromes, exact parity regeneration, zero non-erasure magnitude on uncorrupted symbols, and $`2 \cdot \lvert \text{changed outside } E \rvert + e \le r`$. Whenever the true channel error count $`t`$ and erasure count $`e`$ satisfy $`2t + e \le r`$, recovery is unique (`BobcatBounds.rs_decode_radius`) and commutes identically with `GFNI` field transport (`BobcatBounds.rs_decode_transport`):

```math
\mathrm{rsDecode}_{t}\!\bigl(\phi_{s,t}(y),\, E\bigr)
= \phi_{s,t}\!\bigl(\mathrm{rsDecode}_{s}(y,\, E)\bigr).
```

---

## 3. Soft Reed–Solomon Modes (`RS_GMD_CHASE` & `RS_BIT_ERASURES`)

### 3.1 64-Lane Structured GMD + Chase-II (`BOBCAT_RS_GMD_CHASE`)

Each codeword supplies $`8n`$ canonical wire-bit LLRs (pre-erased octets zeroed before scoring). Non-erased symbols are ranked by their minimum absolute bit LLR (breaking ties by wire index); bits inside each symbol are ranked by magnitude then wire index. Bobcat executes **64 deterministic algebraic proposals** tiled in parallel across a single 64-lane SIMD batch:

| Lanes | Count | Algebraic Proposal Family |
|---|---:|---|
| `0..15` | `16` | **GMD Erasure Schedule:** Lane $`i`$ adds the $`\lfloor i \cdot \min(30, r - e) / 15 \rfloor`$ weakest available octets to $`E`$, incrementally extending $`\Gamma(z)`$ and updating syndrome convolution. |
| `16..47` | `32` | **Chase-II (5 Weakest Bytes):** Flips the single weakest bit in each of the 5 weakest distinct available symbols following reflected Gray code $`g(t) = t \oplus (t \gg 1)`$ for $`t = \text{lane} - 16`$, applying sparse $`O(r)`$ syndrome deltas to shared hard syndromes. |
| `48..63` | `16` | **Hybrid GMD + Chase-II:** Erases the $`\min(4, r - e)`$ weakest extra symbols and runs 4-bit reflected-Gray Chase-II on the next 4 weakest symbols. |

Every lane invokes exact bounded-distance RS decoding (never testing ranked noise masks against a raw CRC). Distinct valid codewords are scored on the original $`8n`$ canonical `Q8` LLRs with $`u = 8k`$, checked with `SYNDROME | REENCODE`, and gated through `bobcat_verify` under a single look budget per word (or `B` looks for a jointly accepted batch).

### 3.2 Bit-Level Glare Erasure Rescue (`BOBCAT_RS_BIT_ERASURES`, Theorem `48`)

Optical barcodes (such as libcimbar `RS(155, 125)` over `0x11D`, `fcr=1, prim=1`) suffer specular glare that saturates scattered **bits** across many bytes while leaving neighboring bits intact—exceeding byte-symbol erasure capacity $`r = 30`$ even when total erased bits are far below $`8r = 240`$.

Expanding the systematic RS encoder over binary unit vectors yields the exact binary parity-check matrix $`H \in \mathbb{F}_2^{240 \times 1240}`$. Given an erasure mask of $`1 \le \lvert E_{\mathrm{bit}} \rvert \le 192`$ erased bits, Bobcat solves the linear system over $`\mathbb{F}_2`$ via bit-sliced Gauss–Jordan elimination:

```math
H_{E_{\mathrm{bit}}}\, x_{E_{\mathrm{bit}}} = H_{\overline{E_{\mathrm{bit}}}}\, y_{\overline{E_{\mathrm{bit}}}}.
```

Acceptance requires:
1. Consistency and **unique** solution ($`\mathrm{rank}(H_{E_{\mathrm{bit}}}) = \lvert E_{\mathrm{bit}} \rvert`$).
2. At least $`240 - 192 = 48`$ surviving residual binary parity checks (`residual_rank >= 48`, formalized by `BobcatBounds.restricted_erasure_exact`).
3. Zero full re-encoded RS syndrome and full `bobcat_verify` passage on untouched coordinates (erased bits contribute zero LLR evidence).

---

## 4. Exact Maximum-Likelihood QR Headers (`bobcat_qr_header_encode`, `bobcat_qr_header_decode_soft`)

QR Code metadata headers are small enough for **exhaustive analytic soft-ML** decoding with zero omitted mass (`BOBCAT_V_COMPLETE`, `omitted_hi = BOBCAT_LOG_ZERO`):

- **Format Information (`BOBCAT_QR_FORMAT`):** 15-bit BCH$`(15, 5)`$ code with $`32`$ legal codewords ($`0 \le a \le 31`$), generator `0x537`, and ISO XOR mask `0x5412`:

```math
\mathrm{format}(a) = \bigl((a \ll 10) \oplus \mathrm{rem}(a \ll 10,\, \texttt{0x537})\bigr) \oplus \texttt{0x5412},
\qquad \mathrm{format}(0) = \texttt{0x5412}.
```

- **Version Information (`BOBCAT_QR_VERSION`):** 18-bit Golay-derived $`(18, 6)`$ code over the $`34`$ valid versions $`7 \le v \le 40`$ with generator `0x1F25`:

```math
\mathrm{version}(v) = (v \ll 12) \oplus \mathrm{rem}(v \ll 12,\, \texttt{0x1F25}),
\qquad \mathrm{version}(7) = \texttt{0x07C94}.
```

When `copies = 2` (combining both redundant header placements on a QR symbol), Bobcat sums corresponding LLRs in 32-bit integers to rank all $`32`$ or $`34`$ words while keeping **every individual copy observation** separate in the `MODEL_SIGN` common normalizer $`\sum_i (1 - \log_2(1 + 2^{-m_i}))`$—never double-counting likelihood. Because all $`32`$ or $`34`$ valid hypotheses are enumerated completely, `bobcat_verify` computes the exact analytic posterior over the entire codebook with `SYNDROME | SYNTAX | REENCODE` and commits the unshifted integer value only upon passing both NP and Forney gates.
