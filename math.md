# Bobcat (`BOBCAT_2.0`) — Mathematical Overview

*Five-minute architectural overview · Full derivations: [`math_details.md`](math_details.md) · Implementation & Kernel Map: [`code_math.md`](code_math.md) · Formal proofs (`71 / 71` Lean 4 theorems): [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)*

**Bobcat** is a clean-room, BSD-3-Clause C++20 short-frame soft-decision forward error correction (FEC) library exposed through **67** C99 functions and **31** public C structs (`BOBCAT_2.0`, plus zero-exception C++20 `bobcat.hpp`) across **8** concrete bit-identical backends (`Scalar` plus 7 SIMD tiers: `SSSE3`, `AVX2`, `AVX2+GFNI`, `AVX-512`, `AVX-512+GFNI`, `ARM64 NEON`, `WASM SIMD128`, plus `Auto` runtime dispatch = `9` `bobcat_isa_t` selectors). Every hot path runs with zero dynamic heap allocations inside caller-owned 64-byte-aligned workspaces and immutable precompiled `bobcat_plan_t` arenas.

Where conventional short-frame decoders return whichever candidate happens to clear a CRC or converge in belief propagation, Bobcat enforces a single mathematical safety invariant across every soft decoder: **Verify-Then-Commit (`VTC`)**. No syndrome zero, CRC pass, or iterative fixed point can authorize output on its own. Every soft candidate must be re-encoded into exact transmitted wire coordinates, scored in fixed-point integer arithmetic against both the no-signal hypothesis $`H_0`$ and all unsearched rival mass, and approved by `bobcat_verify` before a single byte is written to caller buffers.

```text
  Q12 Samples + ChannelModel ──► bobcat_quantize ──► Canonical Q8 LLRs (bit 0 > 0)
                                                             │
            ┌────────────────────────────────────────────────┴────────────────────────────────────────────────┐
            │            Clean-Room Proposal Engines (Precompiled bobcat_plan_t + 64B Scratch)                │
            │  • rs1b (GFNI 0x11B Transport, 49B RiBM, GMD-Chase & 64-Lane Gray-Chase2  , Glare Bit-Erasures) │
            │  • golay_short (Turyn 512-Triple Walsh ML, Syndrome Trellis, Nested_8K P25, 1/2-Copy QR ML)     │
            │  • osd (Bit-Sliced MRIP Gauss-Jordan + Reflected-Gray OSD-0..3 + Opt-In DMIN_TAIL DP Bound)     │
            │  • viterbi_wava / mlse (u16 K=7 ACS, ctz64 List, 4-Pass WAVA, CCSDS_RS, FM0/Miller MLSE)        │
            │  • ldpc_hf / vara_hf (Layered Min-Sum BP, QRN, 5-Lift QC-LDPC HARQ, 48-D k=128 Affine Rescue)   │
            │  • tpc / qr_model2 (Chien-Free GFNI eBCH^2 Chase-Pyndiah d=36, V1..V40 Unpadded Multi-Block QR) │
            └────────────────────────────────────────────────┬────────────────────────────────────────────────┘
                                                             ▼
                    Full Wire Re-Encoding + Structural Checks (SYNDROME/CRC/PARITY/SYNC/SYNTAX)
                                                             │
                                                             ▼
            ┌─────────────────────────────────────────────────────────────────────────────────────────────────┐
            │                     bobcat_verify (Integer Q16 Directed LSE + Tail Bounds)                      │
            │   1. Neyman-Pearson Null Gate:   E_q16 >= (F + ceil(log2(looks))) * 65536                       │
            │   2. Forney Bayes-Risk Gate:     Q_q16 >= odds_bits * 65536  (analytic or internal cell)        │
            │   3. Structural & Uniqueness:    all required checks pass, zero equal-metric ties               │
            └───────────────────────┬─────────────────────────────────────────────────┬───────────────────────┘
                           accepted == 0                                     accepted == 1
                                    │                                                 │
                                    ▼                                                 ▼
             ZERO writes to caller outputs/state;                        Single-Use VerifiedTicket
          stage prefix workspace_soft_diag record                       Atomic Commit -> BOBCAT_OK
```

---

## 1. Integer Verification, Posterior Bounds & `VTC` ([Chapter 1](docs/math/01-verification-and-vtc.md))

All Bobcat soft engines share one wire sign convention (`+LLR` favors wire bit $`0`$, `-LLR` favors bit $`1`$, `0` is erasure) and convert `int8_t` (`Q3`) or `int16_t` (`Q8`) inputs up to `BOBCAT_MAX_OBSERVATIONS = 65,536` samples per observation/reference span (or per chunk strip on `bobcat_short_decode_batch`, whose aggregate `looks * obs_bits` span may be larger) via symmetric clamping and ties-to-even integer scaling into canonical `Q8` ($`1/256`$ bit).

Conditioned on the full vector of observed LLR magnitudes $`\mathbf{m}`$ ($`m_i = \lvert \ell_i \rvert / 256`$), under `BOBCAT_MODEL_SIGN` the nonzero coordinate signs are **conditionally jointly independent fair coins** under $`H_0`$, and the coordinate agreement indicators are **conditionally jointly independent** with $`P_1(\text{agree}_i \mid c_i, \mathbf{m}) = 1/(1 + 2^{-m_i})`$ under $`H_1`$ for a fixed re-encoded wire template $`c`$ from an $`M`$-word equiprobable codebook. In **bit** units, candidate $`c`$ carries prior-weighted log-likelihood ratio $`A(c)`$ plus disjoint reference evidence $`R`$:

```math
A(c) = \sum_{i}\Bigl(1 - \log_2\bigl(1 + 2^{-m_i}\bigr)\Bigr) - D(c) - \log_2 M,
\qquad
R = A(\text{reference})\big|_{M = 1},
```

where $`D(c) = \sum_{i : \mathrm{hard}(\ell_i) \ne c_i} m_i`$. `bobcat_verify` represents all base-2 log-masses as outward-rounded signed **`Q16` fixed-point integers (`65,536 = 1` bit)**: $`A_{\mathrm{lo,q16}}(c) \le 65536\,A(c) \le A_{\mathrm{hi,q16}}(c)`$ and $`R_{\mathrm{lo,q16}} \le 65536\,R`$. Two coupled gates control acceptance:

1. **Neyman–Pearson Multi-Look False-Acceptance Gate:** Requiring $`E_{\mathrm{q16}} \ge (F + \lceil \log_2(\texttt{looks}) \rceil) \cdot 65536`$ guarantees $`P_0(\text{any accept}) \le 2^{-F}`$ across all declared looks without assuming independence between looks (in `POLARITY_INVARIANT` $`N`$-look short-block batches, `effective_looks = max(policy.looks, 2 * N)`).
2. **Forney Bayes-Risk Posterior Gate:** Folding the shifted `Q16` null term $`h_{\mathrm{q16}} + \Delta_{\mathrm{null,q16}} - R_{\mathrm{lo,q16}}`$ (`Delta_null_q16 = ceil_log2_u64_q16(N * pol_mult)` on Class B profiles — including `+65,536` on 1-look polarity-invariant Class B calls — and `ceil_log2_u64_q16(N)` on Class A), then every surviving non-winning rival's $`A_{\mathrm{hi,q16}}(j)`$ in ascending index order (excluding exact-membership failures), then `omitted_hi` ($`U_{\mathrm{q16}}`$) via outward-rounded `Q16` log-sum-exp $`\mathrm{LSE}_{\mathrm{hi}}`$ yields:

```math
B_{\mathrm{q16}} = \mathrm{LSE}_{\mathrm{hi}}\!\Bigl(h_{\mathrm{q16}} + \Delta_{\mathrm{null,q16}} - R_{\mathrm{lo,q16}},\; \bigl\{A_{\mathrm{hi,q16}}(j)\bigr\}_{j \ne w},\; U_{\mathrm{q16}}\Bigr),
\qquad
Q_{\mathrm{q16}} = A_{\mathrm{lo,q16}}(w) - B_{\mathrm{q16}} \ge \texttt{odds\_bits} \cdot 65536,
```

which guarantees $`P(\text{wrong} \mid y) \le 1 / \bigl(1 + 2^{Q_{\mathrm{q16}} / 65536}\bigr) \le 1 / (1 + 2^{\texttt{odds\_bits}})`$ per observation under `BOBCAT_TAIL_ANALYTIC` (whereas internal `BOBCAT_TAIL_CELL` bounds the event-conditional posterior $`P(\text{wrong} \mid T)`$ over `161` holdout-certified cells via `Q48` Clopper–Pearson bounds). Hard decoders return `bobcat_hard_result_t` (`20 B`, no soft posterior claim), while soft decoders return `bobcat_soft_result_t` (`64 B`). Rejected or uncorrectable calls leave caller outputs untouched and stage diagnostics at the 64-byte-aligned **workspace prefix** queryable via `bobcat_workspace_soft_diag` / `bobcat_workspace_hard_diag` (invalidated on validated decoder entry and `BOBCAT_OK`).

---

## 2. Unified $`\mathbb{F}_{2^8}`$ `GFNI` Transport & Cyclic RS ([Chapter 2](docs/math/02-rs1b-and-qr-headers.md))

Bobcat maps all four 1-byte $`\mathbb{F}_{2^8}`$ wire representations (`0x11D`, `0x12D`, and `0x187` polynomial and Berlekamp trace-dual) into AES `0x11B` in a **single** `VGF2P8AFFINEQB` instruction:

- **Division-Free 49-Byte RiBM & $`O(r)`$ Incremental Syndromes:** Packs 32 syndrome/evaluator lanes and 17 locator lanes into 49 bytes of one ZMM register with zero field inversions (`2`-ZMM `ribm_r128_fast` for $`r \le 128`$), updating modified syndromes $`\lfloor ((S(z)\Gamma(z)) \bmod z^r) / z^e \rfloor`$ in 1-pass $`O(r)`$ work per byte flip.
- **Structured Soft RS (`RS_GMD_CHASE` & `RS_GRAY_CHASE2`):** `RS_GMD_CHASE` evaluates 64 lanes (`16` GMD schedules, `32` five-byte Gray flips, and `16` hybrid lanes). `RS_GRAY_CHASE2` packs 64 algebraic trials per word: the 8-lane even GMD erasure ladder $`m_i = \min\bigl(2i,\, 2\lfloor(r - e_{\mathrm{pre}})/2\rfloor\bigr)`$ ($`i \in \{0,\dots,7\}`$) plus `56` weight-`1..4` lanes emitted across the 64 states (63 single-bit reflected-Gray transitions) on the $`\min(6, n_{\mathrm{avail}})`$ weakest non-erased bytes (distinct subsets when $`n_{\mathrm{avail}} \ge 6`$; inactive dims repeat physical proposals when $`n_{\mathrm{avail}} \lt 6`$) via 1-pass $`O(r)`$ incremental syndrome recurrence (each 2-erasure step trades one unknown-error slot for two erasures, yielding net gain when the erased bytes are erroneous).
- **Bit-Level Glare Rescue (`RS_BIT_ERASURES`) & `QR Model 2` (`Versions 1..40`, [Ch. 7](docs/math/07-tpc-and-qr-model2.md)):** Solves up to 192 glare-erased bits on `RS(155, 125)` over $`\mathbb{F}_2^{240 \times 1240}`$ ($`\ge 48`$ residual checks), while `bobcat_qr_model2_*` unmasks and zig-zag-deinterleaves all `160` ISO/IEC 18004 `V1..V40` (`L/M/Q/H`) grids into unpadded `0x11D` soft `RS1B` blocks (`looks >= total_blocks`, atomic 2-phase `VTC` commit).

---

## 3. Turyn Golay ML, Syndrome Trellises & Bit-Sliced OSD ([Chapter 3](docs/math/03-short-block-and-osd.md))

- **Turyn 512-Triple Extended Golay ML (`M17`):** Partitions the $`(24, 12, 8)`$ code into three octets $`(A_0, A_1, A_2)`$ under $`T \times H \times H`$ mod $`\mathbf{1}`$, evaluating exact 4,096-word soft-ML in **512** quotient triples (in `Q8` disagreement $`D_{\mathrm{q8}}`$), retaining top-2 candidates, and block-folding the remaining `4,094` codewords across 64 groups of eight quotient triples (each with its own sign combinations):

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

- **Unified Short Profiles, Radix-4 `FWHT` & Multi-Hypothesis Batch Sweeps:** Covers `POCSAG32` (`21,756`-edge single-bridge SIMD trellis; `14,972` inclusive-rank cut sum), `BT15` (`316`-edge reduced trellis; `190` cut states; `220` inclusive-rank cut sum), `POCSAG31`, `TC63` (16-coset XOR trellis, `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER`), `P25_NID` (`Nested_8K` 16-pt SIMD Walsh across `256 x 7` NAC-coset/DUID blocks), `BT_HEC` (`1,024`), `DMR_QR16` (`128`), and 1- or 2-copy `QR_FORMAT` (`32`, hard radii `3`/`6`) / `QR_VERSION` (`34`, hard radii `3`/`6`), plus workspace-staged `bobcat_short_decode_batch` sweeps.
- **Bit-Sliced MRIP + Reflected-Gray OSD (`bobcat_osd`):** Greedy 64-bit-limb Gauss–Jordan selects a maximum-reliability basis $`I`$ (`QR1H`, `QR2H`, `eBCH(128, 64)` $`d_{\min} = 22`$, `IL2P15`, or cached custom $`n \le 512, k \le 128`$), advancing Gray shells in **two** SIMD row XORs with opt-in sync-gated `BOBCAT_OSD_FLAG_DMIN_TAIL` (`>= 32` nonzero post-scale reference observations) bit/`Cheap Byte` DP shell bounds on `EBCH128`/`QR1H`/`QR2H`.

---

## 4. List Viterbi, 4-Pass Tail-Biting WAVA & Line MLSE ([Chapter 4](docs/math/04-viterbi-wava-and-mlse.md))

- **Overflow-Free ACS (`conv_acs_k7_u16_avx512`) & `ctz64` List Viterbi (`L <= 32`):** Supports $`K \in \{4, 5, 7, 9\}`$, skips `delta_out` when `list == 1`, runs a zero-spill 16-bit 2-ZMM `K = 7, list = 1` fast path when `max_bm <= 6550` ($`(6 + 4) \cdot 6550 = 65{,}500 \lt 65{,}535`$), evaluates child path costs in $`O(1)`$ via `delta` with $`O(L)`$ bounded sorted-frontier insertion, and folds prefix-group omitted mass in $`O(TL)`$ via `ctz64(gmask)`.
- **4-Pass Tail-Biting WAVA (`BOBCAT_TAIL_BITING`, zero flush bits):** Runs four circular passes ($`4T`$ steps) with a verified 2-pass potential-shift shortcut on implementing `AVX-512` `circular_acs_wava4` and VARA `wava_k9_pass_64` paths when Pass 2's normalized terminal vector matches Pass 1's across all 256 states (plus `K = 9` single-source forward ACS during tie verification).
- **Unified `BOBCAT_TRELLIS_CCSDS_RS` & Half-Symbol Line MLSE:** Decodes $`I`$-way (`I = 1..5`) interleaved dual `RS(255, 223)` + `K = 7` frames via `bobcat_viterbi_wava_decode` by delegating outer `0x187 -> 0x11B` syndromes/BDD to `Rs1bKernelTable` plus sparse `0x187` log/antilog GMD deltas across up to 40 whole-frame re-encoded proposals, alongside bijective 2-state `FM0` and 4-state `Miller` MLSE.

---

## 5. HF LDPC, QRN Blanking, 5-Lift QC-LDPC HARQ & Wireless Adapters ([Chapter 5](docs/math/05-ldpc-and-harq.md))

- **Integer Layered Min-Sum & BP+OSD (`bobcat_ldpc_hf`):** Covers 22 LDPC profiles (`16` parent graphs; explicit `1 <= iterations <= 32`), running row-layered min-sum (`bp_layered_sweep`) followed by vectorized `slice_and_check_syndrome`, with `.rodata`-backed OSD rescue on profile IDs `1–7`, `9–11`, and `17` (ordered by $`\min(65535, \lvert \ell_j + 8 T_j \rvert)`$, except full-order `TC128` order-3 which uses pure channel reliability for MRIP pivot ordering and centering; `order == 1` stops after shell 1, folded `FT8` requires Type-1 syntax).
- **QRN Blanking & Policy-Pinned 5-Lift VARA QC-LDPC (`bobcat_vara_hf`):** Blanks OFDM symbols at $`4v \gt 81 v_{\mathrm{nom}}`$, pins session `VerifyPolicy` at `bobcat_vara_hf_init`, cyclically rotates each QC-LDPC row into an L1-resident contiguous buffer `rot_buf[3][256]` (active prefix `Z`, `& (Z - 1)` mask), exits BP early only after **`>= 2` completed sweeps** at zero QC parity syndrome with exact consecutive hard-decision and BP message/total fixed-point stability, rescues `k = 128` via a **48-D affine `H48+CRC32` basis (`1,177` proposals, FNV-1a payload-deduped)**, and enforces trusted-reference byte equality on `bobcat_vara_hf_ack`.
- **Gated Wireless (`adsb`, `ble`, `rfid`):** Dual opt-in Mode S `[112, 88, 6]` ($`d_{\min} = 6, A_6 = 224`$, track-confirmed soft decode), chip-coordinate BLE Coded PHY (`S = 2, 8`), and UHF RFID Gen2 (`EPC`, `Query`).
- **Rectangular `t = 2` `eBCH` Turbo Product Codes (`bobcat_tpc_*`, [Chapter 7](docs/math/07-tpc-and-qr-model2.md)):** `128x128` (`eBCH(128,113,6)^2`) and `256x256` (`eBCH(256,239,6)^2`) ± `CRC-32C` ($`d_{\min} = 36`$) solve weight-$`\le 2`$ locators Chien-free via $`u^2 + u = (S_3 / S_1^3) \oplus 1`$ (`VGF2P8AFFINEQB`), step $`2^p`$ Gray Chase–Pyndiah patterns in $`O(1)`$, and certify `TAIL_ANALYTIC` via a 2D MRI + injective Steiner-4 (`d_min = 6 > 4`) `Q16` bound.

---

## 6. Complexity & Formal Proof Coverage ([Chapter 6](docs/math/06-formal-proofs-map.md))

| Subsystem | Core Mathematical Method | Structural Budget / Exact Scope | Lean 4 Modules & Theorems |
|---|---|---|---|
| Verification & `VTC` | Directed `Q16` LSE, Forney, NP union, `Q_cell` | 8,193-entry table, `161` cells, $`\le 64`$ cands, atomic commit | `Verify`, `Commit` (`31–42`, `62–64`) |
| `rs1b` & QR Headers | `GFNI` `0x11B` groupoid, 49B RiBM, 64-lane soft RS | 4 wire fields, $`O(r)`$ $`S\Gamma`$ delta, `32/34` QR ML | `GF8`, `CyclicRS`, `OSD` (`01–18`, `48`) |
| `golay_short` & `osd` | Turyn Walsh ML, syndrome trellis, MRIP Gray OSD | `512` triples, `21,756`/`316` edges, `Nested_8K` Walsh, `DMIN_TAIL` | `Golay`, `OSD`, `Trellis` (`19–24`, `43–47`, `49`, `65`) |
| `viterbi_wava` & `mlse` | Min-sub ACS, `ctz64` list, 4-pass WAVA, `CCSDS_RS` | $`K \in \{4,5,7,9\}`$, $`L \le 32`$, $`4T`$ WAVA, 2/4-state line | `Trellis` (`50–53`, `66`) |
| `ldpc_hf` & `vara_hf` | Layered min-sum, QRN blanking, 5-lift QC-LDPC | `22` profiles, $`Z \in \{16..256\}`$, `1,177`-prop `k=128`, ACK | `HF`, `Commit` (`54–61`, `64`) |
| Gated Wireless | Mode S affine erasure, BLE `K=4`, Gen2 FM0/Miller | Mode S $`d_{\min}=6, A_6=224`$, dual opt-in + track | `ADSB`, `OSD`, `Trellis` (`25–30`, `48`, `53`) |
| `tpc` & `qr_model2` | Chien-free `eBCH^2` Chase–Pyndiah, `V1..V40` QR | 2D $`d_{\min}=36`$, MRI+Steiner-4 `Q16`, `160` QR grids | `TPC`, `Commit` (`67–71`, `62–63`) |

All **71 / 71** Lean 4 theorems compile with zero external packages and zero custom axioms (`AxiomAudit.lean`), proving the 71 named specification statements for the mathematical and fixed-point models in `proofs/bobcat_bounds/` (coupled to C++ via integer-entry `8,193`-entry `Fixtures.lean == logadd.inc` parity and differential test suites). Proceed to [`math_details.md`](math_details.md) and [`code_math.md`](code_math.md) for the complete chapter index, 67-symbol ABI map, and 9-table SIMD kernel architecture.
