# Chapter 2: Cyclic Reed–Solomon (`rs1b`), `GFNI` Transport & Multi-Copy QR Headers

*Parent index: [`math_details.md`](../../math_details.md) · Overview: [`math.md`](../../math.md) · Header: [`include/bobcat/bobcat.h`](../../include/bobcat/bobcat.h)*

Short-frame optical, satellite, and packet-radio links rely on 1-byte Reed–Solomon codes over $`\mathbb{F}_{2^8}`$, yet standards disagree on both the defining degree-8 irreducible polynomial (`0x11D`, `0x12D`, `0x187`) and the coordinate basis (conventional polynomial vs Berlekamp trace-dual). Bobcat unifies all four wire representations behind one hardware-accelerated algebraic engine (`bobcat_rs1b_*` and `BOBCAT_CODEC_RS1B` in `bobcat_plan_*`) using single-instruction `GFNI` field-isomorphism transport into the AES modulus `0x11B`, division-free 49-byte RiBM decoding, 64-lane `RS_GMD_CHASE`, `RS_GRAY_CHASE2`, and `RS_BIT_ERASURES` soft decoding, alongside unified multi-copy QR Format and Version soft-ML headers (`BOBCAT_SHORT_QR_FORMAT`, `BOBCAT_SHORT_QR_VERSION` with `copies` $`\in \{1, 2\}`$).

The core field, transport, and bounded-distance theorems are formally closed in Lean 4 theorems **`01–18`** and **`48`**.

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

Mapping polynomial basis to dual basis takes unit columns `0x01, 0x02, ..., 0x80` to `7b, af, 99, fa, 86, ec, ef, 8d`. Dual multiplicative identity is `0x7b` and dual $`\alpha`$ (the dual-basis wire representation of polynomial `0x02`) is `0xaf`.

### 1.3 Single-Instruction `VGF2P8AFFINEQB` Transport Groupoid (Theorems `03–08`)

Because Intel `GFNI` (`VGF2P8MULB`) multiplies bytes natively modulo the AES polynomial `0x11B`, Bobcat's `map_basis` kernel transports any wire representation $`s \in \{\texttt{11D}, \texttt{12D}, \texttt{187-poly}, \texttt{187-dual}\}`$ into `0x11B` in a **single** `VGF2P8AFFINEQB` instruction using an $`8 \times 8`$ binary matrix packed into a 64-bit integer $`M`$:

```math
F_M(x)_i = \operatorname{parity}\!\Bigl(x \mathbin{\&} \bigl((M \mathbin{\gg} (56 - 8i)) \mathbin{\&} 255\bigr)\Bigr),
\qquad 0 \le i \lt 8.
```

The identity matrix is `0x0102040810204080` (used with `VGF2P8AFFINEINVQB` for single-instruction `0x11B` field inversion on `AVX2_GFNI` and `AVX512_GFNI`, while 64-codeword batch paths run separate `8x8` SIMD tile transposes via `transpose_rows_to_b64` / `transpose_b64_to_rows`). Matching `src/rs1b/field.cpp`, the verified 64-bit direct-operand transport tables map each source representation's primitive element $`\alpha`$ (`0x02` in polynomial bases, `0xaf` in `0x187` dual basis) as follows:

| Transport Map $`s \to t`$ | Source $`\alpha`$ Byte | Target $`\alpha`$ Byte in $`t`$ | Forward $`F : s \to t`$ | Inverse $`F^{-1} : t \to s`$ |
|---|---:|---:|---:|---:|
| `0x11D` poly $`\to`$ `0x11B` | `0x02` | `0x03` (`0x11B`) | `0xffaacc88f0a0c080` | `0xffaacc88f0a0c080` |
| `0x12D` poly $`\to`$ `0x11B` | `0x02` | `0x09` (`0x11B`) | `0xef18a8fa08980cf0` | `0x4b98501012368622` |
| `0x187` poly $`\to`$ `0x11B` | `0x02` | `0x27` (`0x11B`) | `0x9f829abc34466cb8` | `0x8dfe88e4e27a56fc` |
| `0x187` dual $`\to`$ `0x11B` | `0xaf` | `0x27` (`0x11B`) | `0xf7fbd03d910e678e` | `0x5123cccfe1bb45a0` |
| `0x187` poly $`\to`$ `0x187` dual | `0x02` | `0xaf` (`0x187` dual) | `0xc75bf2ef0d6b69fe` | `0x9460b3371c3edd9b` |

Because each $`F_s : s \to \texttt{0x11B}`$ is a field isomorphism, composing $`\phi_{s,t} = F_t^{-1} \circ F_s`$ forms a coherent transport groupoid across all four wire representations. Notably, `0x187 -> 0x11D` (`0x9dc0f204a6fed4b8`) sends `0x02` to $`\texttt{0x34} = \texttt{0x02}^{106}`$ in `0x11D`, mapping CCSDS `prim = 11` to $`\mathrm{prim}' = 106 \cdot 11 \bmod 255 = 146`$ (`BobcatBounds.gf8_transport_groupoid`).

---

## 2. Algebraic Bounded-Distance Decoding & Division-Free 49-Byte RiBM

### 2.1 Syndromes, Erasure Convolution & Berlekamp–Massey (Theorems `09–12`)

Given received symbols $`y_0, \dots, y_{n-1}`$ and declared erasure set $`E \subseteq \{0, \dots, n-1\}`$ (`0x00`/`0xFF` byte mask) with $`e = \lvert E \rvert \le r`$:

1. **Horner Syndromes:** Compute $`S_i = \sum_{j=0}^{n-1} y_j X_j^{\mathrm{fcr} + i}`$ for $`0 \le i \lt r`$, where $`X_j = \beta^{n-1-j}`$ are nonzero and pairwise distinct (`BobcatBounds.rs_roots_distinct`).
2. **Erasure Locator & Floor-Shifted Modified Syndromes:** In the formal power series ring $`\mathbb{F}_{2^8}[[z]]`$, $`S(z) = \sum_{i=0}^{r-1} S_i z^i \equiv \sum_{m \in E \cup U} e_m X_m^{\mathrm{fcr}} (1 + X_m z)^{-1} \pmod{z^r}`$, where $`U`$ is the unknown error support outside $`E`$. Multiplying by the degree-$`e`$ erasure locator $`\Gamma(z) = \prod_{j \in E} (1 + X_j z)`$ clears every denominator $`(1 + X_m z)^{-1}`$ for $`m \in E`$ into a polynomial of degree **at most $`e - 1`$**. Consequently, while the low coefficients $`[z^0]\dots[z^{e-1}]`$ of $`T(z) = (S(z)\Gamma(z)) \bmod z^r`$ are generally nonzero (so $`T(z)`$ is *not* algebraically divisible by $`z^e`$), discarding the first $`e`$ coefficients via **floor polynomial division (coefficient right-shift by $`e`$)** isolates the $`r - e`$ modified syndromes:

```math
\widetilde{S}(z) = \left\lfloor \frac{\bigl(S(z)\,\Gamma(z)\bigr) \bmod z^r}{z^e} \right\rfloor
= \sum_{i=0}^{r - e - 1} T_{e + i}\, z^i
= \sum_{i=0}^{r - e - 1} \tilde{s}_i\, z^i.
```

Because every erased position $`m \in E`$ contributes zero to $`T_k`$ for all $`e \le k \lt r`$, $`\tilde{s}_0, \dots, \tilde{s}_{r-e-1}`$ depend solely on unknown errors outside $`E`$ (`BobcatBounds.rs_modified_syndromes`). Furthermore, modifying a non-erased byte $`j`$ by byte delta $`d_{\mathrm{aes}}`$ (scaled by $`a = d_{\mathrm{aes}} \cdot X_j^{\mathrm{fcr}}`$) updates $`T(z) = (S(z)\Gamma(z)) \bmod z^r`$ in **$`O(r)`$ work** (independent of $`e`$) via the 1-pass geometric-convolution recurrence $`B_0 = a \Gamma_0`$, $`B_i = X_j B_{i-1} \oplus a \Gamma_i`$ for $`1 \le i \lt r`$, followed by $`T'_i = T_i \oplus B_i`$.

3. **Division-Free 49-Byte RiBM (Theorem `13`):** For $`r \le 32`$, all $`32`$ syndrome/evaluator lanes and $`17`$ locator coefficients pack inside **49 active bytes of a single 512-bit vector register** (with a 2-ZMM `ribm_r128_fast` path for $`32 \lt r \le 128`$ on AVX-512). Updating $`C \leftarrow b \cdot C \oplus d \cdot z^m B`$ preserves a nonzero common scalar $`\alpha = C_0 \ne 0`$ across $`(C, \Lambda, \Omega)`$ that cancels identically in Forney's ratio (`BobcatBounds.ribm_scaled_equivalence`). Precompiled `bobcat_plan_t` (`BOBCAT_CODEC_RS1B`) caches the non-preset `Rs1bPlan` root/locator tables upfront across calls.

### 2.2 Chien Search, Forney Magnitudes & Hard Diagnostics (Theorems `14–18`)

Form $`\Lambda(z) = \Gamma(z) C(z)`$ and $`\Omega(z) = (S(z)\Lambda(z)) \bmod z^r`$. At every simple reciprocal root $`X_j^{-1}`$ over the $`n`$ transmitted wire positions (requiring root count $`= L + e`$), Forney's formula recovers:

```math
\Delta_j = X_j^{1 - \mathrm{fcr}} \frac{\Omega(X_j^{-1})}{\Lambda'(X_j^{-1})},
\qquad
y'_j = y_j \oplus \Delta_j.
```

Whenever $`2t + e \le r`$, recovery is unique (`BobcatBounds.rs_decode_radius`) and commutes with `GFNI` transport (`BobcatBounds.rs_decode_transport`). On `BOBCAT_OK`, `bobcat_rs1b_decode` writes `words` `bobcat_hard_result_t` records (`report_count >= words`, populating exact `corrected` and `erased_used`). If any word in a batch is uncorrectable, zero caller bytes are mutated and per-word failure records (`failing_word_index = w` with validated `erased_used`) are staged at the workspace prefix for `bobcat_workspace_hard_diag`.

---

## 3. Soft Reed–Solomon Modes (`RS_GMD_CHASE`, `RS_GRAY_CHASE2` & `RS_BIT_ERASURES`)

### 3.1 64-Lane Structured GMD + Chase-II (`BOBCAT_RS_GMD_CHASE` & `BOBCAT_RS_GRAY_CHASE2`)

Each codeword supplies $`8n`$ canonical wire-bit LLRs (requiring `policy.looks >= words`) and $`e_{\mathrm{pre}} = \lvert E \rvert \le r`$ pre-declared byte erasures. Non-erased symbols are ranked by weakest bit magnitude $`\Delta_j = \min_b \lvert \ell_{j,b} \rvert`$, and each `64`-lane SIMD batch (`decode_gmd64_from_sgamma_aes`) executes **64 deterministic algebraic BDD proposals** using the 1-pass $`O(r)`$ incremental $`S\Gamma`$ recurrence:

| Mode | Lanes | Count | Algebraic Proposal Family (`src/rs1b/soft.cpp`) |
|---|---|---:|---|
| **`RS_GMD_CHASE`** (`1`) | `0..15` | `16` | **GMD Erasures:** Adds $`\lfloor i \cdot \min(30, r - e_{\mathrm{pre}}) / 15 \rfloor`$ weakest bytes to $`E`$ ($`i \in \{0,\dots,15\}`$). |
| | `16..47` | `32` | **5-Byte Gray Chase-II:** All $`2^5 = 32`$ reflected-Gray flips of the weakest bit in the 5 weakest bytes. |
| | `48..63` | `16` | **Hybrid GMD + Chase-II:** Erases $`\min(4, r - e_{\mathrm{pre}})`$ weakest bytes + 4-bit Gray flips on the next 4 weakest bytes. |
| **`RS_GRAY_CHASE2`** (`3`) | `0..7` | `8` | **Even GMD Ladder:** Adds $`m_i = \min\bigl(2i,\, 2\lfloor(r - e_{\mathrm{pre}})/2\rfloor\bigr)`$ weakest bytes to $`E`$ for $`i \in \{0,\dots,7\}`$ (even counts $`0, 2, \dots, \le 14`$; erasing 2 symbols consumes 1 unknown-error slot, yielding net radius gain when both erased symbols are actual errors). |
| | `8..63` | `56` | **6-Byte Weight-`1..4` Gray Chase-II:** Visits all $`2^6 = 64`$ states across `63` reflected-Gray transitions over the weakest bit of the $`p = \min(6, n_{\mathrm{avail}})`$ weakest non-erased bytes via $`O(r)`$ incremental syndrome recurrence, emitting `56` weight-`1..4` lanes (all $`\sum_{w=1}^{4} \binom{6}{w} = 6 + 15 + 20 + 15 = 56`$ distinct subsets when $`n_{\mathrm{avail}} \ge 6`$; inactive dimensions repeat physical proposals when $`n_{\mathrm{avail}} \lt 6`$). |

Distinct valid codewords are scored on the original $`8n`$ canonical `Q8` LLRs ($`u = 8k`$, `SYNDROME | REENCODE`) and gated atomically through `bobcat_verify`.

### 3.2 Bit-Level Glare Erasure Rescue (`BOBCAT_RS_BIT_ERASURES`, Theorem `48`)

For optical `RS(155, 125)` (`0x11D, fcr=1, prim=1`), scattered specular glare erases bits across $`\gt 30`$ bytes while erasing $`\le 192`$ bits total. Expanding the systematic RS parity check matrix $`H \in \mathbb{F}_2^{240 \times 1240}`$, Bobcat solves $`H_{E_{\mathrm{bit}}} x_{E_{\mathrm{bit}}} = H_{\overline{E_{\mathrm{bit}}}} y_{\overline{E_{\mathrm{bit}}}}`$ via bit-sliced Gauss–Jordan elimination, requiring unique full column rank $`\lvert E_{\mathrm{bit}} \rvert`$, `residual_rank >= 48` (`BobcatBounds.restricted_erasure_exact`), zero re-encoded RS syndrome, and `bobcat_verify` acceptance.

---

## 4. Unified Multi-Copy QR Headers (`BOBCAT_SHORT_QR_FORMAT`, `BOBCAT_SHORT_QR_VERSION`)

QR Code Format and Version headers are unified directly into `bobcat_golay_short_*` (and `BOBCAT_CODEC_GOLAY_SHORT` plans) via `bobcat_golay_short_params_t.copies` $`\in \{1, 2\}`$ (`0` defaults to `1`), with copy-dependent hard BDD radii (`3` bit errors for `copies = 1`, `6` bit errors across the concatenated double placement for `copies = 2`) and exhaustive zero-omitted-mass analytic soft-ML verification (`BOBCAT_V_COMPLETE`, `omitted_hi = BOBCAT_LOG_ZERO`):

- **Format (`BOBCAT_SHORT_QR_FORMAT`, `copies = 1 -> 15b` $`d_{\min} = 7`$, `copies = 2 -> 30b` $`d_{\min} = 14`$):** 15-bit BCH$`(15, 5)`$ code ($`M = 32`$, $`0 \le a \le 31`$ packed in MSB bits `7..3` of byte `0`), generator `0x537`, ISO mask `0x5412` ($`\mathrm{format}(0) = \texttt{0x5412}`$, packed 1-copy `0xA824`, 2-copy `0xA8255048`), mandatory checks `SYNDROME | SYNTAX | REENCODE`.
- **Version (`BOBCAT_SHORT_QR_VERSION`, `copies = 1 -> 18b` $`d_{\min} = 8`$, `copies = 2 -> 36b` $`d_{\min} = 16`$):** 18-bit $`(18, 6)`$ code over the $`M = 34`$ valid versions $`7 \le v \le 40`$ (packed in MSB bits `7..2` of byte `0`, exact `Q16` prior $`65536 \log_2 34 \in [333411, 333412]`$), generator `0x1F25` ($`\mathrm{version}(7) = \texttt{0x07C94}`$, packed 1-copy `0x1F2500`, 2-copy `0x1F2507C940`), mandatory checks `SYNDROME | SYNTAX | REENCODE`.
