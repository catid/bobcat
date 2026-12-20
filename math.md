# Bobcat (`BOBCAT_1.0`) — Mathematical Overview

*Five-minute architectural overview · Full derivations: [`math_details.md`](math_details.md) · Formal proofs (`64 / 64` Lean 4 theorems): [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)*

**Bobcat** is a patent-free, BSD-3-Clause C++20 short-frame soft-decision forward error correction (FEC) library exposed through exactly **56** C99 functions (`BOBCAT_1.0`) across **8** bit-identical ISA tiers (`Auto`, `Scalar`, `SSSE3`, `AVX2`, `AVX2+GFNI`, `AVX-512`, `AVX-512+GFNI`, `ARMv8.0-A NEON`). Every hot path runs with zero dynamic heap allocations inside caller-owned 64-byte-aligned workspaces.

Where conventional short-frame decoders return whichever candidate happens to clear a CRC or converge in belief propagation, Bobcat enforces a single mathematical safety invariant across every soft decoder: **Verify-Then-Commit (`VTC`)**. No syndrome zero, CRC pass, or iterative fixed point can authorize output on its own. Every candidate must be re-encoded into exact transmitted wire coordinates, scored in fixed-point integer arithmetic against both the no-signal hypothesis $`H_0`$ and all unsearched rival mass, and approved by `bobcat_verify` before a single byte is written to caller buffers.

```text
  Q12 Samples ──► bobcat_quantize ──► Canonical Q8 LLRs ([-32767, +32767], bit 0 > 0)
                                               │
            ┌──────────────────────────────────┴──────────────────────────────────┐
            │   Patent-Free Proposal Engines (All Staged in 64B Caller Scratch)   │
            │  • rs1b (GFNI 0x11B Transport, 49B RiBM, 64-Lane GMD/Chase, Glare)  │
            │  • golay_short (Turyn 512-Triple Walsh ML, Reduced Syndrome Trellis)│
            │  • osd (Bit-Sliced MRIP Gauss-Jordan + Reflected-Gray OSD-0..3)     │
            │  • viterbi_wava / mlse (List Viterbi, 4-Pass WAVA, CCSDS, FM0/Mill) │
            │  • ldpc_hf / vara_hf (Integer Layered BP, QRN, 5-Lift QC-LDPC HARQ) │
            └──────────────────────────────────┬──────────────────────────────────┘
                                               ▼
              Full Wire Re-Encoding + Structural Checks (SYNDROME/CRC/PARITY/SYNC)
                                               │
                                               ▼
            ┌─────────────────────────────────────────────────────────────────────┐
            │        bobcat_verify (Integer Q16 Directed LSE + Tail Bounds)       │
            │   1. Neyman-Pearson Null Gate:   E >= F + ceil(log2(looks))         │
            │   2. Forney Bayes-Risk Gate:     Q >= odds_bits  (analytic or cell) │
            │   3. Structural & Uniqueness:    all checks pass, zero ties         │
            └───────────────┬─────────────────────────────────────┬───────────────┘
                   accepted == 0                         accepted == 1
                            │                                     │
                            ▼                                     ▼
              ZERO writes to caller                     Single-Use VerifiedTicket
               buffers or HARQ state                     Atomic Commit -> BOBCAT_OK
```

---

## 1. Integer Verification, Posterior Bounds & `VTC` ([Chapter 1](docs/math/01-verification-and-vtc.md))

All Bobcat soft engines share one wire sign convention (positive LLR favors wire bit $`0`$; zero is an erasure) and convert `int8_t` (`Q3`) or `int16_t` (`Q8`) inputs via symmetric clamping (`INT8_MIN -> -127`, `INT16_MIN -> -32767`) and ties-to-even integer scaling into canonical `Q8` ($`1/256`$ bit of $`\log_2(P(0)/P(1))`$).

Conditioned on observed LLR magnitudes $`m_i = \lvert \ell_i \rvert / 256`$, under the null hypothesis $`H_0`$ nonzero signs are independent fair coins, while under $`H_1`$ a re-encoded template $`c`$ from an $`M`$-word codebook carries prior-weighted log-likelihood ratio $`A(c)`$ plus held-out disjoint reference evidence $`R`$:

```math
A(c) = \sum_{i}\Bigl(1 - \log_2\bigl(1 + 2^{-m_i}\bigr)\Bigr) - D(c) - \log_2 M,
\qquad
R = A(\text{reference})\big|_{M = 1},
```

where $`D(c) = \sum_{i : \mathrm{hard}(\ell_i) \ne c_i} m_i`$. Two coupled gates control acceptance:

1. **Neyman–Pearson Multi-Look False-Acceptance Gate:** Requiring winning evidence $`E \ge F + \lceil \log_2(\texttt{looks}) \rceil`$ guarantees $`P_0(\text{any accept}) \le 2^{-F}`$ across all declared timing, address, and retry looks without assuming independence between looks ($`F \ge 20 \implies P_0 \le 9.54 \times 10^{-7}`$).
2. **Forney Bayes-Risk Posterior Gate:** Folding every retained rival's upper log-mass $`A_{\mathrm{hi}}(j)`$, the null prior $`h = \log_2(\pi_0/\pi_1)`$, and a certified upper bound $`U`$ on all unsearched codewords (`omitted_hi`) yields the exact conservative posterior log-odds lower bound:

```math
B = \log_2\!\left(2^{h - R_{\mathrm{lo}}} + 2^{U} + \sum_{j \ne w} 2^{A_{\mathrm{hi}}(j)}\right),
\qquad
Q = A_{\mathrm{lo}}(w) - B \ge \texttt{odds\_bits}
\;\Longrightarrow\;
P(\text{wrong} \mid y) \le \frac{1}{1 + 2^{Q}}.
```

For large incomplete decoders (LDPC BP, hybrid BP+OSD, concatenated CCSDS), `BOBCAT_TAIL_CELL` replaces $`U`$ with a holdout-certified Clopper–Pearson cell bound $`Q_{\mathrm{cell}} = \log_2\bigl((1 - u)l / (u l + 2^{h - F})\bigr)`$. All base-2 log-sum-exp folds use an 8,193-entry directed `Q16` floor/ceil table with zero `libm` calls, ensuring bit-exact decisions across every compiler and CPU.

---

## 2. Unified $`\mathbb{F}_{2^8}`$ `GFNI` Transport & Cyclic RS ([Chapter 2](docs/math/02-rs1b-and-qr-headers.md))

Optical, packet-radio, and space-telemetry standards use four incompatible 1-byte $`\mathbb{F}_{2^8}`$ representations (`0x11D` QR/IL2P/libcimbar/FX.25, `0x12D` Data Matrix/Aztec-8, and `0x187` conventional and Berlekamp trace-dual CCSDS). Rather than maintaining four duplicated SIMD codepaths, Bobcat maps every representation into the AES polynomial `0x11B` in a **single** `VGF2P8AFFINEQB` instruction, executes hardware `VGF2P8MULB` arithmetic, and maps back via the inverse affine matrix:

- **Division-Free 49-Byte RiBM:** For $`r = n - k \le 32`$, all 32 syndrome/evaluator lanes and 17 locator lanes pack into 49 active bytes of a single 512-bit register, maintaining a nonzero common scalar factor across $`(C, \Lambda, \Omega)`$ that cancels in Forney's ratio with zero finite-field inversions.
- **64-Lane Structured Soft RS (`RS_GMD_CHASE`):** Runs 16 GMD erasure schedules, 32 five-bit reflected-Gray Chase-II flips, and 16 hybrid GMD+Chase lanes through exact bounded-distance RS decoding in one 64-lane SIMD batch.
- **Bit-Level Glare Rescue (`RS_BIT_ERASURES`):** Expands `RS(155, 125)` into its exact binary parity matrix $`H \in \mathbb{F}_2^{240 \times 1240}`$ and solves up to 192 glare-erased bits via Gauss–Jordan elimination while preserving $`\ge 48`$ residual binary checks.
- **Exhaustive QR Header ML:** Enumerates all 32 format words (`BCH(15, 5)`, `0x537`, mask `0x5412`) or 34 version words (`(18, 6)`, `0x1F25`) with exact zero-omitted-mass analytic verification.

---

## 3. Turyn Golay ML, Syndrome Trellises & Bit-Sliced OSD ([Chapter 3](docs/math/03-short-block-and-osd.md))

- **Turyn 512-Triple Extended Golay ML (`M17`):** Partitions the 24 bits of the doubly-even self-dual $`(24, 12, 8)`$ code ($`W(z) = 1 + 759 z^8 + 2576 z^{12} + 759 z^{16} + z^{24}`$) into three octets $`(A_0, A_1, A_2)`$ under $`(t \oplus a, t \oplus b, t \oplus a \oplus b)`$ for $`t \in T`$, $`a, b \in H`$. Quotienting out the all-ones complement vector reduces exact 4,096-word soft-ML decoding to 24 length-8 Walsh transforms and **512** absolute-correlation sums:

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

- **Reduced Syndrome-Cut Trellises, Optical Short Profiles & Multi-Look Sweeps:** Pinned column permutations shrink the intersection-of-spans syndrome graph on `POCSAG32` (`14,972` edges) and `BT15` (`220` edges), paired with the natural-order syndrome trellis on `POCSAG31`, 16-coset XOR shuffles on `TC63`, and exhaustive exact ML on `BT_HEC` (`1,024`), `P25_NID` (`28,672`), `DMR_QR16` (`128`), `QR_FORMAT` (`32`), and `QR_VERSION` (`34`), plus coset-masked (`coset_mask`) and polarity-aware (`POLARITY_INVARIANT` / `ANTIPODAL_HALF_SPACE`) multi-hypothesis `bobcat_short_decode_batch` sweeps and glare-masked integer LLR stacking (`bobcat_llr_accumulate`, `bobcat_llr_finalize_i8`).
- **Bit-Sliced MRIP + Reflected-Gray OSD (`bobcat_osd`):** Greedy bit-sliced Gauss–Jordan elimination selects a provably maximum-reliability independent basis $`I`$ ($`G' = U G`$, $`G'[:, I] = I_k`$) over any full-rank binary code (`QR1H`, `QR2H`, `eBCH(128, 64)` with exact $`d_{\min} = 22`$, `IL2P15`, or custom $`n \le 512, k \le 128`$). Fixed-weight reflected-Gray shells advance each candidate with **two** SIMD row XORs, and the sorted-pivot threshold $`B_q = \sum_{i=1}^{q+1} a_i`$ certifies global ML early stop whenever $`D(c^\star) \lt B_q`$.

---

## 4. List Viterbi, 4-Pass Tail-Biting WAVA & Line MLSE ([Chapter 4](docs/math/04-viterbi-wava-and-mlse.md))

- **Overflow-Free Minimum-Subtracted ACS:** Supports rate-1/2 convolutional codes with $`K \in \{4, 5, 7, 9\}`$ (`8..256` states) across BLE, M17 LSF/Stream/Packet, CCSDS/DSN, 802.11 BCC, DVB-S, and VARA control presets. Subtracting the finite minimum across reachable states every step prevents overflow while preserving exact runner-up margins $`\Delta_t(s')`$.
- **Disjoint Serial List Viterbi (`L <= 32`):** Splits the remaining path space by the **last deviation transition** before each path's fixed suffix, enumerating the top $`L`$ distinct paths with zero duplicates and exact $`O(1)`$ child cost updates.
- **4-Pass Tail-Biting WAVA & Fixed-Point Optimality:** Runs four circular passes ($`4T`$ steps) carrying normalized terminal metrics across boundaries, verifying circular closure ($`s_0 = s_T`$) and single-pass rescoring. Whenever $`M_T^{(p)}(s) = M_0^{(p)}(s) + \lambda`$ across all states, the potential cancels along every closed cycle, certifying global circular ML optimality.
- **Concatenated `CCSDS_RS` & Half-Symbol Line MLSE:** Decodes $`I`$-way byte-interleaved dual `RS(255, 223)` + `K = 7` frames as up to 40 whole-frame re-encoded proposals (never splicing unrelated paths), and decodes 2-state `FM0` and 4-state `Miller` half-symbol observations via exact bijective trellises.

---

## 5. HF LDPC, QRN Blanking, 5-Lift QC-LDPC HARQ & Wireless Adapters ([Chapter 5](docs/math/05-ldpc-and-harq.md))

- **Integer Layered Min-Sum & BP+OSD (`bobcat_ldpc_hf`):** Covers 22 LDPC profiles sharing 16 parent graphs across Ham, CCSDS, Codec2, and shortened FreeDV modes (`FT8`, `MSK144`, `FST4/4W`, `TC128..512`, `HRA56..C2_4096_8192`, `DATAC0..13`, `C2_2020`). Two-minimum row updates stay strictly inside $`[-127, 127]`$ (and `int16_t` variable totals in $`[-23242, 6985]`$, including `-16384`-pinned shortened FreeDV bits), handing final BP magnitudes to MRIP OSD-2/3 rescue while always rescoring on original channel `Q8` LLRs.
- **QRN Impulse Blanking & 5-Lift VARA QC-LDPC (`bobcat_vara_hf`):** Estimates per-symbol variance from lower-median pilot residuals, blanks entire OFDM symbols when $`4v \gt 81 v_{\mathrm{nom}}`$ ($`4.5\sigma`$), and clips tone LLRs to $`[-4096, 4096]`$. Five lower-bidiagonal QC-LDPC lifts ($`k = 128..2048`$, $`Z = 16..256`$) are 4-cycle-free with punctured RV0 distance $`\ge 4`$, nested IR-HARQ slices across rates `7/8..1/4`, validate-before-write replay rejection, and a deterministic zero-false-ACK gate requiring exact byte equality against a session-bound trusted reference.
- **Gated Wireless Adapters (`adsb`, `ble`, `rfid`):** Enforces opt-in gating and track confirmation on Mode S `[112, 88, 6]` (where exact $`d_{\min} = 6`$, $`A_6 = 224`$ proves blind 3-error ambiguity), two-block chip-coordinate verification on BLE Coded PHY (`S = 2, 8`), and FM0/Miller/PIE framing checks on GS1 RFID Gen2 (`EPC`, `Query`).

---

## 6. Mathematical Complexity & Formal Proof Coverage ([Chapter 6](docs/math/06-formal-proofs-map.md))

The [NEON implementation notes](code_math.md) derive the bounds used for packed metrics and explain where binary-field reductions can be shared.

Measured cross-ISA throughput and SNR/FER curves are published separately in `BENCHMARKS.md`; the table below summarizes the deterministic mathematical structure and exact formal-verification closure across Bobcat's **64 zero-Mathlib Lean 4 theorems** (`proofs/bobcat_bounds/`):

| Subsystem | Core Mathematical Method | Structural Budget / Exact Scope | Lean 4 Modules & Theorems |
|---|---|---|---|
| Verification & `VTC` | Directed `Q16` LSE, Forney, NP union, `Q_cell` | 8,193-entry table, $`\le 64`$ candidates, atomic commit | `Verify`, `Commit` (`31–42`, `62–64`) |
| `rs1b` & QR Headers | `GFNI` `0x11B` groupoid, 49B RiBM, 64-lane soft | 4 wire fields, $`r \le 32`$ 1-ZMM, `32/34` QR ML | `GF8`, `CyclicRS`, `OSD` (`01–18`, `48`) |
| `golay_short` & `osd` | Turyn Walsh ML, syndrome trellis, MRIP Gray OSD | `512` triples, `14,972`/`220` edges, `eBCH` $`d_{\min}=22`$ | `Golay`, `OSD`, `Trellis` (`19–24`, `43–47`, `49`) |
| `viterbi_wava` & `mlse` | Min-sub ACS, last-deviation list, 4-pass WAVA | $`K \in \{4,5,7,9\}`$, $`L \le 32`$, $`4T`$ WAVA, 2/4-state line | `Trellis` (`50–53`) |
| `ldpc_hf` & `vara_hf` | Layered min-sum, QRN blanking, 5-lift QC-LDPC | `22` LDPC profiles (`16` parent graphs), $`Z \in \{16..256\}`$, trusted ACK | `HF`, `Commit` (`54–61`, `64`) |
| Gated Wireless | Mode S affine erasure, BLE `K=4`, Gen2 FM0/Miller | Mode S $`d_{\min}=6, A_6=224`$, dual opt-in + track | `ADSB`, `OSD`, `Trellis` (`25–30`, `48`, `53`) |

All **64 / 64** theorems compile inside Lean 4's kernel with zero external packages, zero custom axioms (`{propext, Quot.sound, Classical.choice}` only), and automated AST/definitional-equality verification via `AxiomAudit.lean`. Proceed to [`math_details.md`](math_details.md) for the complete chapter index and C99 ABI map.
