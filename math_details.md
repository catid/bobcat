# Bobcat (`BOBCAT_1.0`) — Detailed Mathematical Specification Index

*Short overview: [`math.md`](math.md) · Public C99 Header: [`include/bobcat/bobcat.h`](include/bobcat/bobcat.h) · Lean 4 Proof Suite (`64 / 64` Theorems): [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md) · Project README: [`README.md`](README.md)*

This specification splits Bobcat's complete mathematical, algorithmic, wire-format, and formal-proof reference into six focused chapters. Every chapter stays compact for fast browser rendering and matches the `BOBCAT_1.0` C99 ABI and the 64 machine-checked Lean 4 theorems in `proofs/bobcat_bounds/` one-to-one.

---

## 1. Chapter Directory

| Chapter | Document | Primary Scope | Lean 4 Theorems |
|---:|---|---|---|
| **1** | [`docs/math/01-verification-and-vtc.md`](docs/math/01-verification-and-vtc.md) | Fixed-point `Q3`/`Q8` ingest, `bobcat_quantize`, integer LLR stacking (`bobcat_llr_accumulate`, `bobcat_llr_finalize_i8`), `MODEL_SIGN` & `MODEL_REFERENCE`, Neyman–Pearson multi-look union bound, Forney Bayes-risk rule, `TAIL_ANALYTIC` vs `TAIL_CELL` (`Q_cell`), 8,193-entry `Q16` LSE tables, look schedule, and `VTC` `VerifiedTicket` commit | `31–42`, `62–64` |
| **2** | [`docs/math/02-rs1b-and-qr-headers.md`](docs/math/02-rs1b-and-qr-headers.md) | Four $`\mathbb{F}_{2^8}`$ wire representations (`0x11D`, `0x12D`, `0x187` poly & Berlekamp trace-dual), single-instruction `VGF2P8AFFINEQB` transport groupoid to AES `0x11B`, division-free 49-byte RiBM, Chien/Forney, 64-lane `RS_GMD_CHASE`, `RS_BIT_ERASURES` glare solver, and exhaustive QR Format/Version ML | `01–18`, `48` |
| **3** | [`docs/math/03-short-block-and-osd.md`](docs/math/03-short-block-and-osd.md) | All 10 `bobcat_golay_short` profiles (`M17`, `POCSAG31/32`, `BT15`, `BT_HEC`, `TC63`, `P25_NID`, `DMR_QR16`, `QR_FORMAT`, `QR_VERSION`) and multi-look `bobcat_short_decode_batch`, Extended Golay $`(24,12,8)`$ Turyn 512-triple Walsh ML, reduced syndrome-cut trellises (`14,972` / `220` edges), bit-sliced MRIP Gauss–Jordan, reflected-Gray `OSD-0..3`, ML early-stop theorem, and `eBCH(128, 64)` ($`d_{\min} = 22`$) | `19–24`, `43–47`, `49` |
| **4** | [`docs/math/04-viterbi-wava-and-mlse.md`](docs/math/04-viterbi-wava-and-mlse.md) | Rate-1/2 convolutional presets ($`K \in \{4,5,7,9\}`$), minimum-subtracted overflow-free ACS, disjoint last-deviation serial list Viterbi (`L <= 32`), 4-pass tail-biting WAVA & potential-shift ML fixed-point theorem, whole-frame concatenated `CCSDS_RS`, and 2-state `FM0` / 4-state `Miller` line MLSE | `49–53` |
| **5** | [`docs/math/05-ldpc-and-harq.md`](docs/math/05-ldpc-and-harq.md) | Integer layered normalized min-sum BP (`[-127, 127]`), 22 LDPC profiles sharing 16 parent graphs (Ham/CCSDS/Codec2/FreeDV), hybrid BP+OSD rescue & FT8 CRC folding, QRN impulse variance blanking (`81 v_nom / 4`, `[-4096, 4096]`), 5-lift `BHF1` QC-LDPC & nested IR-HARQ + trusted ACK, and gated wireless (`ADS-B` Mode S `[112,88,6]`, `BLE` Coded PHY, `RFID` Gen2) | `25–30`, `48`, `54–61`, `64` |
| **6** | [`docs/math/06-formal-proofs-map.md`](docs/math/06-formal-proofs-map.md) | Zero-Mathlib Lean 4 architecture, six fail-closed `AxiomAudit.lean` kernel invariants (30 constructive ground witnesses), 9-module subsystem breakdown, and complete 1:1 ledger mapping all **64 / 64** theorems (`01–64`) to C99 runtime invariants | `01–64` (complete) |

---

## 2. Notation & Fixed-Point Conventions

Every chapter and C99 API adheres to a single set of exact integer conventions (zero floating-point decisions on any wire path):

| Symbol / Type | Fixed-Point Scale | Meaning & Range |
|---|---|---|
| `width = 8` (`int8_t`) | `Q3` ($`1/8`$ bit) | Public raw LLR $`\log_2(P(0)/P(1))`$; `INT8_MIN` clamped to `-127` before scaling |
| `width = 16` (`int16_t`) | `Q8` ($`1/256`$ bit) | Canonical signed LLR in $`[-32767, +32767]`$; positive favors wire bit `0`, `0` is erasure |
| `samples_q12` (`int16_t`) | `Q12` ($`1/4096`$) | Matched-filter real BPSK/PPM amplitude (`+4096 = +1.0`) |
| `log_*`, `omitted_hi`, `reference_lo` (`int64_t`) | `Q16` ($`1/65536`$ bit) | Signed base-2 log-likelihood / log-odds (`BOBCAT_LOG_ZERO = INT64_MIN` sentinel) |
| `sigma2_q20`, `es_n0_q20` (`uint32_t`) | `Q20` ($`2^{-20}`$) | Coherent BPSK noise variance and linear $`E_s / N_0`$ obeying $`\lvert 2 s \gamma - 2^{40} \rvert \le s + \gamma + 1`$ |
| `variance_q24`, `floor_q24`, `nominal_q24` | `Q24` ($`2^{-24}`$) | QRN robust per-OFDM-symbol variance estimates |
| Clopper–Pearson cell limits (`l`, `u_m`, `u_w`) | `Q48` ($`2^{-48}`$) | Outward-rounded holdout statistical bounds for `BOBCAT_TAIL_CELL` |
| Bit packing (`bobcat_ro_t` / `bobcat_rw_t`) | MSB-first | Chronological wire bits packed MSB-first with trailing low pad bits strictly `0` |
| `BOBCAT_WORKSPACE_ALIGN` | `64` bytes | Mandatory caller alignment for all disposable workspaces and `bobcat_vara_state_t` |
| `BOBCAT_MAX_WORDS` / `CANDIDATES` / `OBSERVATIONS` | `4096` / `64` / `32768` | Compile-time hard upper bounds enforced across all sizing and execution calls |

---

## 3. Complete `BOBCAT_1.0` C99 ABI Map (`56` Versioned Exports)

All 56 symbols in [`include/bobcat/bobcat.h`](include/bobcat/bobcat.h) and `src/bobcat.map` export under `@@BOBCAT_1.0` with hidden C++20 internals and zero hot-path allocations (`64` established Lean 4 theorems cover the core M0–M3 mathematical invariants; new LLR-stacking, short-batch, and encoder-symmetry surfaces are additionally verified by cross-ISA KATs, scalar reference oracles, and 12M-decision `M17` `bobcat_short_decode_batch` $`H_0`$ certification):

| ABI Slots | Exported C99 Functions | Mathematical Reference | Lean 4 IDs |
|---:|---|---|---|
| `01–07` | `bobcat_version_string`, `bobcat_abi_version`, `bobcat_status_string`, `bobcat_isa_name`, `bobcat_detected_isa`, `bobcat_context_init`, `bobcat_workspace_alignment` | Dispatch & zero-alloc workspace contract ([Overview](math.md), [Ch. 1](docs/math/01-verification-and-vtc.md)) | `62` |
| `08–13` | `bobcat_verify_policy_init`, `bobcat_quantize`, `bobcat_llr_{accumulate,finalize_i8}`, `bobcat_verify_workspace_bytes`, `bobcat_verify` | [Chapter 1](docs/math/01-verification-and-vtc.md) | `31–42`, `62` |
| `14–20` | `bobcat_rs1b_{workspace_bytes,encode,decode,decode_soft}`, `bobcat_qr_header_{workspace_bytes,encode,decode_soft}` | [Chapter 2](docs/math/02-rs1b-and-qr-headers.md) | `01–18`, `48`, `63` |
| `21–25` | `bobcat_golay_short_{workspace_bytes,encode,decode,decode_soft}`, `bobcat_short_decode_batch` | [Chapter 3](docs/math/03-short-block-and-osd.md) | `19–24`, `49` |
| `26–31` | `bobcat_viterbi_wava_{workspace_bytes,encode,decode,decode_ccsds}`, `bobcat_mlse_{workspace_bytes,decode}` | [Chapter 4](docs/math/04-viterbi-wava-and-mlse.md) | `49–53` |
| `32–37` | `bobcat_osd_{workspace_bytes,encode,decode}`, `bobcat_ldpc_hf_{workspace_bytes,encode,decode}` | [Chapter 3](docs/math/03-short-block-and-osd.md), [Chapter 5](docs/math/05-ldpc-and-harq.md) | `43–47`, `54–55` |
| `38–47` | `bobcat_vara_hf_{workspace_bytes,state_bytes,init,qrn,control_encode,control_decode,encode,combine,decode,ack}` | [Chapter 5](docs/math/05-ldpc-and-harq.md) | `56–61`, `64` |
| `48–56` | `bobcat_adsb_{workspace_bytes,encode,decode}`, `bobcat_ble_{workspace_bytes,encode,decode}`, `bobcat_rfid_{workspace_bytes,encode,decode}` | [Chapter 5](docs/math/05-ldpc-and-harq.md) | `25–30`, `48`, `53` |

---

## 4. Recommended Reading Paths

For the mapping from equations to ARMv8.0-A vector lanes, see the [implementation notes](code_math.md).

- **Modem & PHY Integrators:** Start with [`math.md`](math.md), then read [Chapter 1](docs/math/01-verification-and-vtc.md) (LLR scaling, look budgets, and `rx.reference` rules) followed by your target PHY chapter ([Chapter 2](docs/math/02-rs1b-and-qr-headers.md) optical/CCSDS RS, [Chapter 3](docs/math/03-short-block-and-osd.md) M17/POCSAG/BT/OSD, [Chapter 4](docs/math/04-viterbi-wava-and-mlse.md) Viterbi/WAVA/MLSE, or [Chapter 5](docs/math/05-ldpc-and-harq.md) HF LDPC/VARA/wireless).
- **Security & Protocol Auditors:** Read [Chapter 1](docs/math/01-verification-and-vtc.md) (null false-acceptance bounds, no double credit, and `VTC` zero-store non-mutation) together with [Chapter 5](docs/math/05-ldpc-and-harq.md) (Mode S 3-error ambiguity and deterministic VARA zero-false-ACK theorem).
- **Formal Verification Reviewers:** Read [Chapter 6](docs/math/06-formal-proofs-map.md) and [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md), then execute `lake clean && lake build && lake env lean AxiomAudit.lean` under `proofs/bobcat_bounds/`.
