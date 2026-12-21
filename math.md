# Bobcat (`BOBCAT_1.0`) — Mathematical Overview

*Five-minute architectural overview · Full derivations: [`math_details.md`](math_details.md) · Implementation & Kernel Map: [`code_math.md`](code_math.md) · Formal proofs (`64 / 64` Lean 4 theorems): [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)*

**Bobcat** is a patent-free, BSD-3-Clause C++20 short-frame soft-decision forward error correction (FEC) library exposed through **60** C99 functions and **28** public types (`BOBCAT_1.0`, plus zero-exception C++20 `bobcat.hpp`) across **7** concrete bit-identical SIMD ISA tiers (`Scalar`, `SSSE3`, `AVX2`, `AVX2+GFNI`, `AVX-512`, `AVX-512+GFNI`, `ARMv8.0-A NEON`, plus `Auto` runtime dispatch). Every hot path runs with zero dynamic heap allocations inside caller-owned 64-byte-aligned workspaces and immutable precompiled `bobcat_plan_t` arenas.

Where conventional short-frame decoders return whichever candidate happens to clear a CRC or converge in belief propagation, Bobcat enforces a single mathematical safety invariant across every soft decoder: **Verify-Then-Commit (`VTC`)**. No syndrome zero, CRC pass, or iterative fixed point can authorize output on its own. Every soft candidate must be re-encoded into exact transmitted wire coordinates, scored in fixed-point integer arithmetic against both the no-signal hypothesis $`H_0`$ and all unsearched rival mass, and approved by `bobcat_verify` before a single byte is written to caller buffers.

```text
  Q12 Samples + ChannelModel ──► bobcat_quantize ──► Canonical Q8 LLRs (bit 0 > 0)
                                                             │
            ┌────────────────────────────────────────────────┴────────────────────────────────────────────────┐
            │            Patent-Free Proposal Engines (Precompiled bobcat_plan_t + 64B Scratch)               │
            │  • rs1b (GFNI 0x11B Transport, 49B RiBM, 64-Lane GMD/Chase & Gray-Chase2, Glare Bit-Erasures)   │
            │  • golay_short (Turyn 512-Triple Walsh ML, Syndrome Trellis, 448-FWHT P25, 1/2-Copy QR ML)      │
            │  • osd (Bit-Sliced MRIP Gauss-Jordan + Reflected-Gray OSD-0..3 + Opt-In DMIN_TAIL DP Bound)     │
            │  • viterbi_wava / mlse (ctz64 List Viterbi, 4-Pass WAVA, Unified CCSDS_RS, FM0/Miller MLSE)     │
            │  • ldpc_hf / vara_hf (Fused-Syndrome Layered BP, QRN, 5-Lift QC-LDPC HARQ, 48-D k=128 Rescue)   │
            └────────────────────────────────────────────────┬────────────────────────────────────────────────┘
                                                             ▼
                    Full Wire Re-Encoding + Structural Checks (SYNDROME/CRC/PARITY/SYNC/SYNTAX)
                                                             │
                                                             ▼
            ┌─────────────────────────────────────────────────────────────────────────────────────────────────┐
            │                     bobcat_verify (Integer Q16 Directed LSE + Tail Bounds)                      │
            │   1. Neyman-Pearson Null Gate:   E >= (F + ceil(log2(looks))) * 65536                           │
            │   2. Forney Bayes-Risk Gate:     Q >= odds_bits * 65536  (analytic or internal cell)            │
            │   3. Structural & Uniqueness:    all required checks pass, zero equal-metric ties               │
            └───────────────────────┬─────────────────────────────────────────────────┬───────────────────────┘
                           accepted == 0                                     accepted == 1
                                    │                                                 │
                                    ▼                                                 ▼
             ZERO writes to caller outputs/state;                        Single-Use VerifiedTicket
           stage post-rejection workspace_soft_diag                     Atomic Commit -> BOBCAT_OK
```

---

## 1. Integer Verification, Posterior Bounds & `VTC` ([Chapter 1](docs/math/01-verification-and-vtc.md))

All Bobcat soft engines share one wire sign convention (`+LLR` favors wire bit $`0`$, `-LLR` favors bit $`1`$, `0` is erasure) and convert `int8_t` (`Q3`) or `int16_t` (`Q8`) inputs up to `BOBCAT_MAX_OBSERVATIONS = 32,768` samples (on both `rx.data` and streamed `rx.reference`) via symmetric clamping and ties-to-even integer scaling into canonical `Q8` ($`1/256`$ bit).

Conditioned on the vector of observed LLR magnitudes $`m_i = \lvert \ell_i \rvert / 256`$, under $`H_0`$ of `BOBCAT_MODEL_SIGN` nonzero signs are **conditionally jointly independent fair coins**, while under $`H_1`$ a re-encoded template $`c`$ from an $`M`$-word codebook carries prior-weighted log-likelihood ratio $`A(c)`$ plus disjoint reference evidence $`R`$:

```math
A(c) = \sum_{i}\Bigl(1 - \log_2\bigl(1 + 2^{-m_i}\bigr)\Bigr) - D(c) - \log_2 M,
\qquad
R = A(\text{reference})\big|_{M = 1},
```

where $`D(c) = \sum_{i : \mathrm{hard}(\ell_i) \ne c_i} m_i`$. Two coupled gates control acceptance:

1. **Neyman–Pearson Multi-Look False-Acceptance Gate:** Requiring $`E \ge (F + \lceil \log_2(\texttt{looks}) \rceil) \cdot 65536`$ guarantees $`P_0(\text{any accept}) \le 2^{-F}`$ across all declared looks without assuming independence between looks.
2. **Forney Bayes-Risk Posterior Gate:** Folding every retained rival's upper log-mass $`A_{\mathrm{hi}}(j)`$, null prior $`h`$, and unsearched upper bound $`U`$ (`omitted_hi`) yields:

```math
B = \log_2\!\left(2^{h - R_{\mathrm{lo}}} + 2^{U} + \sum_{j \ne w} 2^{A_{\mathrm{hi}}(j)}\right),
\qquad
Q = A_{\mathrm{lo}}(w) - B \ge \texttt{odds\_bits}
\;\Longrightarrow\;
P(\text{wrong} \mid y) \le \frac{1}{1 + 2^{Q}}.
```

Hard decoders return `bobcat_hard_result_t` (`20 B`, carrying no soft posterior claim), while soft decoders return `bobcat_soft_result_t` (`64 B`). Failed or rejected calls leave caller outputs untouched and stage diagnostics queryable via `bobcat_workspace_soft_diag` / `bobcat_workspace_hard_diag`.

---

## 2. Unified $`\mathbb{F}_{2^8}`$ `GFNI` Transport & Cyclic RS ([Chapter 2](docs/math/02-rs1b-and-qr-headers.md))

Bobcat maps all four 1-byte $`\mathbb{F}_{2^8}`$ wire representations (`0x11D`, `0x12D`, and `0x187` polynomial and Berlekamp trace-dual) into AES `0x11B` in a **single** `VGF2P8AFFINEQB` instruction (fused with $`8 \times 8`$ batch transposition on `AVX-512+GFNI`):

- **Division-Free 49-Byte RiBM & $`O(r)`$ Incremental Syndromes:** Packs 32 syndrome/evaluator lanes and 17 locator lanes into 49 bytes of one ZMM register with zero field inversions, updating modified syndromes $`S(z)\Gamma(z) \bmod z^r`$ in 1-pass $`O(r)`$ work per byte flip.
- **64-Lane Structured Soft RS (`RS_GMD_CHASE` & `RS_GRAY_CHASE2`):** `RS_GMD_CHASE` tiles 16 GMD schedules, 32 five-byte Gray flips, and 16 hybrid lanes; `RS_GRAY_CHASE2` pairs 8 even GMD erasures with all $`\sum_{w=1}^{4} \binom{6}{w} = 56`$ weight-`1..4` reflected-Gray flips across the 6 weakest bytes.
- **Bit-Level Glare Rescue (`RS_BIT_ERASURES`):** Solves up to 192 glare-erased bits on `RS(155, 125)` over $`\mathbb{F}_2^{240 \times 1240}`$ while preserving $`\ge 48`$ residual binary checks.

---

## 3. Turyn Golay ML, Syndrome Trellises & Bit-Sliced OSD ([Chapter 3](docs/math/03-short-block-and-osd.md))

- **Turyn 512-Triple Extended Golay ML (`M17`):** Partitions the $`(24, 12, 8)`$ code into three octets $`(A_0, A_1, A_2)`$ under $`T \times H \times H`$ mod $`\mathbf{1}`$, evaluating exact 4,096-word soft-ML in **512** quotient triples, retaining top-2 candidates, and block-folding the remaining `4,094` codewords across 64 eight-term groups:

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

- **Unified Short Profiles, Subspace FWHT & Single-Pass Batch Sweeps:** Covers `POCSAG32` (`21,756`-edge single-bridge SIMD trellis; `14,972` unconstrained minimum), `BT15` (`252`-edge unimodal trellis; `220` unconstrained minimum), `POCSAG31`, `TC63` (16-coset XOR trellis, `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER`), `P25_NID` (`448` length-64 FWHTs over 7 legal DUIDs), `BT_HEC` (`1,024`), `DMR_QR16` (`128`), and 1- or 2-copy `QR_FORMAT` (`32`) / `QR_VERSION` (`34`), plus single-pass `bobcat_short_decode_batch` sweeps.
- **Bit-Sliced MRIP + Reflected-Gray OSD (`bobcat_osd`):** Greedy 64-bit-limb Gauss–Jordan selects a maximum-reliability basis $`I`$ (`QR1H`, `QR2H`, `eBCH(128, 64)` $`d_{\min} = 22`$, `IL2P15` with `n=0, k=0` preset inference, or cached custom $`n \le 512, k \le 128`$), advancing Gray shells in **two** SIMD row XORs with opt-in sync-gated `BOBCAT_OSD_FLAG_DMIN_TAIL` `Q64` DP shell bounds on `EBCH128`/`QR1H`/`QR2H`.

---

## 4. List Viterbi, 4-Pass Tail-Biting WAVA & Line MLSE ([Chapter 4](docs/math/04-viterbi-wava-and-mlse.md))

- **Overflow-Free ACS & `ctz64` Disjoint List Viterbi (`L <= 32`):** Supports $`K \in \{4, 5, 7, 9\}`$, skips `delta_out` when `list == 1`, splits child paths by unique last deviation in $`O(1)`$, and folds prefix-group omitted mass in $`O(TL)`$ via `ctz64(gmask)`.
- **4-Pass Tail-Biting WAVA (`BOBCAT_TAIL_BITING`, zero flush bits):** Runs four circular passes ($`4T`$ steps) with a verified 2-pass potential-shift shortcut when Pass 2's normalized terminal vector matches Pass 1's across all 256 states.
- **Unified `BOBCAT_TRELLIS_CCSDS_RS` & Half-Symbol Line MLSE:** Decodes $`I`$-way (`I = 1..5`) interleaved dual `RS(255, 223)` + `K = 7` frames via `bobcat_viterbi_wava_decode` using SIMD `0x187` 32-root syndromes and up to 40 whole-frame re-encoded proposals, alongside bijective 2-state `FM0` and 4-state `Miller` MLSE.

---

## 5. HF LDPC, QRN Blanking, 5-Lift QC-LDPC HARQ & Wireless Adapters ([Chapter 5](docs/math/05-ldpc-and-harq.md))

- **Fused-Syndrome Layered Min-Sum & BP+OSD (`bobcat_ldpc_hf`):** Covers 22 LDPC profiles (`16` parent graphs; explicit `1 <= iterations <= 32`), accumulating row-parity syndrome checks inside `bp_layered_sweep` and ordering `.rodata`-backed OSD rescue pivots by $`\min(65535, \lvert \ell_j + 8 T_j \rvert)`$.
- **QRN Blanking & Policy-Pinned 5-Lift VARA QC-LDPC (`bobcat_vara_hf`):** Blanks OFDM symbols at $`4v \gt 81 v_{\mathrm{nom}}`$, pins session `VerifyPolicy` at `bobcat_vara_hf_init`, exits BP early on 2-sweep zero-syndrome stability, rescues `k = 128` via a **48-D affine `H48+CRC32` basis (`1,177` proposals)** on both `UNCORRECTABLE` and `REJECTED_UNVERIFIED`, and enforces trusted-reference byte equality on `bobcat_vara_hf_ack`.
- **Gated Wireless (`adsb`, `ble`, `rfid`):** Dual opt-in + track confirmation on Mode S `[112, 88, 6]` ($`d_{\min} = 6, A_6 = 224`$), chip-coordinate BLE Coded PHY (`S = 2, 8`), and UHF RFID Gen2 (`EPC`, `Query`).

---

## 6. Complexity & Formal Proof Coverage ([Chapter 6](docs/math/06-formal-proofs-map.md))

| Subsystem | Core Mathematical Method | Structural Budget / Exact Scope | Lean 4 Modules & Theorems |
|---|---|---|---|
| Verification & `VTC` | Directed `Q16` LSE, Forney, NP union, `Q_cell` | 8,193-entry table, $`\le 64`$ candidates, atomic commit | `Verify`, `Commit` (`31–42`, `62–64`) |
| `rs1b` & QR Headers | `GFNI` `0x11B` groupoid, 49B RiBM, 64-lane soft | 4 wire fields, $`O(r)`$ $`S\Gamma`$ delta, `32/34` QR ML | `GF8`, `CyclicRS`, `OSD` (`01–18`, `48`) |
| `golay_short` & `osd` | Turyn Walsh ML, syndrome trellis, MRIP Gray OSD | `512` triples, `21,756`/`252` edges, `448` FWHT, `DMIN_TAIL` | `Golay`, `OSD`, `Trellis` (`19–24`, `43–47`, `49`) |
| `viterbi_wava` & `mlse` | Min-sub ACS, `ctz64` list, 4-pass WAVA, `CCSDS_RS` | $`K \in \{4,5,7,9\}`$, $`L \le 32`$, $`4T`$ WAVA, 2/4-state line | `Trellis` (`50–53`) |
| `ldpc_hf` & `vara_hf` | Layered min-sum, QRN blanking, 5-lift QC-LDPC | `22` profiles, $`Z \in \{16..256\}`$, `1,177`-prop `k=128`, ACK | `HF`, `Commit` (`54–61`, `64`) |
| Gated Wireless | Mode S affine erasure, BLE `K=4`, Gen2 FM0/Miller | Mode S $`d_{\min}=6, A_6=224`$, dual opt-in + track | `ADSB`, `OSD`, `Trellis` (`25–30`, `48`, `53`) |

All **64 / 64** Lean 4 theorems compile with zero external packages and zero custom axioms (`AxiomAudit.lean`). Proceed to [`math_details.md`](math_details.md) and [`code_math.md`](code_math.md) for the complete chapter index, 60-symbol ABI map, and 8-table SIMD kernel architecture.
