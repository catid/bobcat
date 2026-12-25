# Bobcat — Detailed Mathematical Specification Index

*Short overview: [`math.md`](math.md) · Implementation & Kernel Map: [`code_math.md`](code_math.md) · Public C99/C++20 Headers: [`include/bobcat/bobcat.h`](include/bobcat/bobcat.h), [`include/bobcat/bobcat.hpp`](include/bobcat/bobcat.hpp) · Lean 4 Proofs (`71 / 71` Theorems): [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)*

This specification splits Bobcat's mathematical, algorithmic, wire-format, and formal-proof reference into seven compact chapters (`< 22 KiB` each for fast GitHub MathJax rendering), synchronized one-to-one with the clean-slate **67-symbol / 31-public-C-struct `BOBCAT_2.0` C99 ABI** and the **71 machine-checked Lean 4 specification theorems** in `proofs/bobcat_bounds/`.

---

## 1. Chapter Directory

| Chapter | Document | Primary Scope | Lean 4 Theorems |
|---:|---|---|---|
| **1** | [`docs/math/01-verification-and-vtc.md`](docs/math/01-verification-and-vtc.md) | Fixed-point `Q3`/`Q8` ingest (`65,536` cap per observation/reference span; `32,768` chunk strip on `short_decode_batch`), `bobcat_channel_model_t` + `bobcat_quantize`, integer LLR stacking, conditional *joint* sign/agreement independence under $`H_0`$ & $`H_1`$ (`MODEL_SIGN`, `MODEL_REFERENCE`), bit vs `Q16` (`65,536 = 1` bit) units, `N * pol_mult` multi-look penalty, Forney Bayes-risk rule, `TAIL_ANALYTIC` vs `161`-cell (`678M`-trial) internal `TAIL_CELL`, 8,193-entry `Q16` LSE tables, `bobcat_hard_result_t` vs `bobcat_soft_result_t`, workspace-prefix diagnostics, and `VTC` `VerifiedTicket` commit | `31–42`, `62–64` |
| **2** | [`docs/math/02-rs1b-and-qr-headers.md`](docs/math/02-rs1b-and-qr-headers.md) | Four $`\mathbb{F}_{2^8}`$ wire representations (`0x11D`, `0x12D`, `0x187` poly & trace-dual), single-instruction `VGF2P8AFFINEQB` transport groupoid to AES `0x11B`, floor-shifted erasure syndromes $`\lfloor((S\Gamma)\bmod z^r)/z^e\rfloor`$, division-free 49-byte RiBM, 1-pass $`O(r)`$ modified-syndrome recurrence, 64-lane `RS_GMD_CHASE` & `RS_GRAY_CHASE2` (`8` even GMD lanes $`m_i = \min(2i, 2\lfloor(r - e_{\mathrm{pre}})/2\rfloor)`$ + `56` weight-`1..4` lanes across `64` states (`63` reflected-Gray transitions on `min(6, n_avail)` bytes; distinct when `n_avail >= 6`)), `RS_BIT_ERASURES` glare solver, and unified 1/2-copy QR Format/Version ML | `01–18`, `48` |
| **3** | [`docs/math/03-short-block-and-osd.md`](docs/math/03-short-block-and-osd.md) | All 10 `bobcat_golay_short` profiles (`M17`, `POCSAG31/32`, `BT15`, `BT_HEC` with `SYNDROME \| CRC \| REENCODE`, `TC63` with `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER`, `P25_NID` `Nested_8K` 16-pt SIMD Walsh, `DMR_QR16`, `QR_FORMAT` & `QR_VERSION` with copy-dependent hard radii `3`/`6`), workspace-staged `bobcat_short_decode_batch`, Extended Golay $`(24,12,8)`$ Turyn 512-triple Walsh ML, reduced syndrome-cut trellises (`21,756` / `316` runtime directed edges; `12,926` / `190` cut states; `14,972` / `220` inclusive-rank cut sums), bit-sliced MRIP Gauss–Jordan, reflected-Gray `OSD-0..3`, and `>= 32`-nonzero-ref `BOBCAT_OSD_FLAG_DMIN_TAIL` (`EBCH128`/`QR1H`/`QR2H`) | `19–24`, `43–47`, `49`, `65` |
| **4** | [`docs/math/04-viterbi-wava-and-mlse.md`](docs/math/04-viterbi-wava-and-mlse.md) | Rate-1/2 convolutional presets & full 3-profile legality matrix ($`K \in \{4,5,7,9\}`$; `BOBCAT_TAIL_BITING` appends zero flush bits), overflow-free ACS (`1`-step scalar forward vs periodic `4`/`8`/`16`/`32`/`64`-step SIMD & circular WAVA normalization, 16-bit 2-ZMM `conv_acs_k7_u16_avx512` for `max_bm <= 6550`, `delta_out` only when `list > 1`), `ctz64` $`O(TL)`$ prefix-fold serial list Viterbi (`L <= 32`, $`O(1)`$ child cost + $`O(L)`$ sorted insert), 4-pass tail-biting WAVA, unified `BOBCAT_TRELLIS_CCSDS_RS` (`I = 1..5`), and 2-state `FM0` / 4-state `Miller` line MLSE | `49–53`, `66` |
| **5** | [`docs/math/05-ldpc-and-harq.md`](docs/math/05-ldpc-and-harq.md) | Integer row-layered normalized min-sum BP (`1 <= iterations <= 32`, `bp_layered_sweep` + `slice_and_check_syndrome`), 22 LDPC profiles (`16` parent graphs, `+ SYNC` on `FT8/MSK80/MSK90/FST*/DATAC*`), `.rodata` systematic-`G` hybrid BP+OSD rescue ($`\min(65535, \lvert \ell_j + 8 T_j \rvert)`$, pure channel reliability on full order-3 `TC128`), QRN winsorized tone scaling & `81 v_nom / 4` blanking, policy-pinned 5-lift `BHF1` QC-LDPC IR-HARQ (contiguous cyclic `rot_buf[3][256]` (active prefix `Z`), `>= 2`-sweep stability exit, 48-D affine `1,177`-proposal `k=128` rescue, trusted ACK), and separate encode vs decode wireless contracts (`ADS-B`, `BLE`, `RFID`) | `25–30`, `48`, `54–61`, `64` |
| **6** | [`docs/math/06-formal-proofs-map.md`](docs/math/06-formal-proofs-map.md) | Zero-Mathlib Lean 4 specification-model scope (plus `8,193`-entry `Fixtures.lean == logadd.inc` mechanical source binding), six fail-closed `AxiomAudit.lean` kernel invariants, 10-module subsystem breakdown, and complete 1:1 ledger of all **71 / 71** theorems (`01–71`) | `01–71` (complete) |
| **7** | [`docs/math/07-tpc-and-qr-model2.md`](docs/math/07-tpc-and-qr-model2.md) | Rectangular `t = 2` Extended-BCH `TPC` (`128x128` & `256x256` ± `CRC-32C`, 2D $`d_{\min} = 36`$, Chien-free `VGF2P8AFFINEQB` Artin–Schreier solver, Gray-code Chase–Pyndiah soft loop, exact 2D MRI + Steiner-4 `VTC` bound) and ISO/IEC 18004 `QR Model 2` (`Versions 1..40`, `L/M/Q/H`, `600 B` geometry generator, masked zig-zag deinterleaver, unpadded multi-block atomic `VTC` commit) | `67–71` |

---

## 2. Notation & Fixed-Point Conventions

| Symbol / Type | Fixed-Point Scale | Meaning & Range |
|---|---|---|
| `width = 8` (`int8_t`, `bobcat_llr_i8`) | `Q3` ($`1/8`$ bit) | Public raw LLR $`\log_2(P(0)/P(1))`$; `-128` clamped to `-127` on ingest |
| `width = 16` (`int16_t`, `bobcat_llr_i16`) | `Q8` ($`1/256`$ bit) | Canonical signed LLR in $`[-32767, +32767]`$ (`+LLR => bit 0`, unaligned-safe) |
| `samples_q12` (`int16_t`) | `Q12` ($`1/4096`$) | Matched-filter real BPSK/PPM amplitude (`+4096 = +1.0`) |
| `log_*`, `omitted_hi`, `reference_lo` (`int64_t`) | `Q16` ($`1/65536`$ bit) | Signed base-2 log-likelihood / log-odds (`BOBCAT_LOG_ZERO = INT64_MIN` sentinel) |
| `sigma2_q20` (`bobcat_channel_model_t`), `es_n0_q20` | `Q20` ($`2^{-20}`$) | Channel noise variance (`524288 = 0.5`) and optional cell $`E_s / N_0`$ floor |
| `variance_q24`, `floor_q24`, `nominal_q24` | `Q24` ($`2^{-24}`$) | QRN robust per-OFDM-symbol variance estimates |
| Clopper–Pearson cell limits (`l_lo_q48`, `u_hi_q48`) | `Q48` ($`2^{-48}`$) | Outward-rounded holdout statistical bounds for internal `BOBCAT_TAIL_CELL` |
| Bit packing (`bobcat_ro_t` / `bobcat_rw_t`) | MSB-first | Chronological wire bits packed MSB-first with trailing low pad bits strictly `0` |
| `BOBCAT_WORKSPACE_ALIGN` | `64` bytes | Mandatory caller alignment for workspaces, `bobcat_plan_t`, and `bobcat_vara_state_t` |
| `BOBCAT_MAX_WORDS` / `CANDIDATES` / `OBSERVATIONS` | `4096` / `64` / `65536` | Compile-time hard upper bounds on per-call word/candidate counts and individual observation/reference spans (chunk strips on `short_decode_batch`) |

---

## 3. Complete `BOBCAT_2.0` C99 ABI Map (`67` Versioned Exports, `31` Public C Structs)

All **67** symbols in [`include/bobcat/bobcat.h`](include/bobcat/bobcat.h), `src/bobcat.map`, and `abi/exports.txt` export under `@@BOBCAT_2.0` alongside **31** fixed-layout public C structs (`abi/layout.json`) with hidden C++20 internals, zero `struct_bytes`/`reserved[]` boilerplate, and zero hot-path allocations:

| ABI Slots | Exported C99 Functions | Mathematical & Implementation Reference | Lean 4 IDs |
|---:|---|---|---|
| `01–09` | `bobcat_version_string`, `bobcat_abi_version`, `bobcat_status_string`, `bobcat_isa_name`, `bobcat_detected_isa`, `bobcat_context_init_abi` (`bobcat_context_init` macro), `bobcat_workspace_alignment`, `bobcat_workspace_soft_diag`, `bobcat_workspace_hard_diag` | Dispatch (`8` concrete ISAs + `Auto` = `9` `bobcat_isa_t` selectors), zero-alloc workspace contract & staged workspace-prefix diagnostics ([Ch. 1](docs/math/01-verification-and-vtc.md), [`code_math.md`](code_math.md)) | `62` |
| `10–15` | `bobcat_plan_{storage_bytes,init,geometry,encode,decode,decode_soft}` | Immutable caller-arena precompiled codec plans across all 12 `bobcat_codec_t` families ([`code_math.md`](code_math.md)) | `62–63` |
| `16–21` | `bobcat_verify_policy_init`, `bobcat_quantize`, `bobcat_llr_{accumulate,finalize_i8}`, `bobcat_verify_workspace_bytes`, `bobcat_verify` | [Chapter 1](docs/math/01-verification-and-vtc.md) | `31–42`, `62` |
| `22–25` | `bobcat_rs1b_{workspace_bytes,encode,decode,decode_soft}` | [Chapter 2](docs/math/02-rs1b-and-qr-headers.md) (`RS_GMD_CHASE`, `RS_BIT_ERASURES`, `RS_GRAY_CHASE2`) | `01–18`, `48`, `63` |
| `26–30` | `bobcat_golay_short_{workspace_bytes,encode,decode,decode_soft}`, `bobcat_short_decode_batch` | [Chapter 2](docs/math/02-rs1b-and-qr-headers.md), [Chapter 3](docs/math/03-short-block-and-osd.md) (all 10 profiles incl. `copies=1..2` QR headers) | `19–24`, `49` |
| `31–35` | `bobcat_viterbi_wava_{workspace_bytes,encode,decode}`, `bobcat_mlse_{workspace_bytes,decode}` | [Chapter 4](docs/math/04-viterbi-wava-and-mlse.md) (incl. unified `BOBCAT_TRELLIS_CCSDS_RS`) | `49–53`, `66` |
| `36–41` | `bobcat_osd_{workspace_bytes,encode,decode}`, `bobcat_ldpc_hf_{workspace_bytes,encode,decode}` | [Chapter 3](docs/math/03-short-block-and-osd.md), [Chapter 5](docs/math/05-ldpc-and-harq.md) | `43–47`, `54–55`, `65` |
| `42–51` | `bobcat_vara_hf_{workspace_bytes,state_bytes,init,qrn,control_encode,control_decode,encode,combine,decode,ack}` | [Chapter 5](docs/math/05-ldpc-and-harq.md) | `56–61`, `64` |
| `52–60` | `bobcat_adsb_{workspace_bytes,encode,decode}`, `bobcat_ble_{workspace_bytes,encode,decode}`, `bobcat_rfid_{workspace_bytes,encode,decode}` | [Chapter 5](docs/math/05-ldpc-and-harq.md) | `25–30`, `48`, `53` |
| `61–64` | `bobcat_tpc_{workspace_bytes,encode,decode,decode_soft}` | [Chapter 7](docs/math/07-tpc-and-qr-model2.md) (`128x128` & `256x256` ± `CRC-32C` Rectangular `eBCH` TPC) | `67–70` |
| `65–67` | `bobcat_qr_model2_{geometry,encode,decode_soft}` | [Chapter 7](docs/math/07-tpc-and-qr-model2.md) (`Versions 1..40`, `L/M/Q/H` unpadded multi-block soft RS) | `71`, `62–63` |

---

## 4. Recommended Reading Paths

- **Modem & PHY Integrators:** Start with [`math.md`](math.md) and [`include/bobcat/bobcat.hpp`](include/bobcat/bobcat.hpp), then read [Chapter 1](docs/math/01-verification-and-vtc.md) (LLR sign/scale, `looks` minimums, and `rx.reference` rules) followed by your target PHY chapter.
- **SIMD & Kernel Engineers:** Read [`code_math.md`](code_math.md) for the complete 9-table / 48-slot SIMD dispatch map, `bobcat_plan_t` arena layout, and x86-64 `AVX-512+GFNI` / `ARMv8.0-A NEON` register transformations.
- **Formal Verification & Security Auditors:** Read [Chapter 1](docs/math/01-verification-and-vtc.md), [Chapter 6](docs/math/06-formal-proofs-map.md), and [`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md).

---

## 5. Foundational References & Prior Art

- **Self-Reciprocal CCSDS Reed–Solomon Kernels:** Constant-sharing palindromic LFSR schedules and register-resident ring layouts — Correspondence with **Jeff Reid**.
- **Bayesian Erasure Rules & Hypothesis Testing:** G. D. Forney, Jr., *"Exponential Error Bounds for Erasure, List, and Decision Feedback Schemes,"* *IEEE Trans. Inf. Theory*, 14(2):206–220, 1968; J. Neyman and E. S. Pearson, *"On the Problem of the Most Efficient Tests of Statistical Hypotheses,"* *Phil. Trans. R. Soc. London A*, 231:289–337, 1933; C. J. Clopper and E. S. Pearson, *"The Use of Confidence or Fiducial Limits Illustrated in the Case of the Binomial,"* *Biometrika*, 26(4):404–413, 1934.
- **Reed–Solomon, RiBM & Soft GMD-Chase Decoding:** I. S. Reed and G. Solomon, *J. SIAM*, 8(2):300–304, 1960; G. D. Forney, Jr., *IEEE Trans. Inf. Theory*, 11(4):549–557, 1965; E. R. Berlekamp, *Algebraic Coding Theory*, McGraw-Hill, 1968, and *IEEE Trans. Inf. Theory*, 28(6):869–874, 1982; J. L. Massey, *IEEE Trans. Inf. Theory*, 15(1):122–127, 1969; D. Chase, *IEEE Trans. Inf. Theory*, 18(1):170–182, 1972; D. V. Sarwate and N. R. Shanbhag, *IEEE Trans. VLSI Syst.*, 9(5):641–655, 2001.
- **Extended Golay, Turyn Decomposition & Trellises:** M. J. E. Golay, *Proc. IRE*, 37:657, 1949; R. J. Turyn, AFCRL-67-0365, 1967; L. R. Bahl, J. Cocke, F. Jelinek, and J. Raviv, *IEEE Trans. Inf. Theory*, 20(2):284–287, 1974; J. K. Wolf, *IEEE Trans. Inf. Theory*, 24(1):76–80, 1978; A. Vardy and Y. Be'ery, *IEEE Trans. Inf. Theory*, 37(3):667–672, 1991.
- **Turbo Product Codes & Chase–Pyndiah Extrinsic Scaling:** P. Elias, *IRE Trans. Inf. Theory*, 4(4):29–37, 1954; R. M. Pyndiah, *IEEE Trans. Commun.*, 46(8):1003–1010, 1998.
- **Ordered Statistics Decoding (OSD):** B. G. Dorsch, *IEEE Trans. Inf. Theory*, 20(3):391–394, 1974; M. P. C. Fossorier and S. Lin, *IEEE Trans. Inf. Theory*, 41(5):1379–1396, 1995.
- **Convolutional Viterbi, List Viterbi & WAVA:** A. J. Viterbi, *IEEE Trans. Inf. Theory*, 13(2):260–269, 1967; N. Seshadri and C.-E. W. Sundberg, *IEEE Trans. Commun.*, 42(2/3/4):313–323, 1994; R. Y. Shao, S. Lin, and M. P. C. Fossorier, *IEEE Trans. Commun.*, 51(10):1658–1665, 2003.
- **LDPC, Layered Min-Sum & Robust Pilot Filtering:** R. G. Gallager, *IRE Trans. Inf. Theory*, 8(1):21–28, 1962; J. Chen and M. P. C. Fossorier, *IEEE Trans. Commun.*, 50(3):406–414, 2002; D. E. Hocevar, *IEEE SiPS*, pp. 107–112, 2004; P. J. Huber, *Ann. Math. Statist.*, 35(1):73–101, 1964; K. E. Batcher, *AFIPS SJCC*, 32:307–314, 1968.
