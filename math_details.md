# Bobcat 1.0.0 equations and API index

For a custom frame length, start with [general bit FEC](docs/math/08-general-bit-fec-and-list-search.md). Chapters 1–7 cover the companion. Chapter 8 follows the frame encoder, soft observations and verifier.

The [optional batch kernels](docs/math/08-general-bit-fec-and-list-search.md#optional-batch-and-incremental-decoders) use SIMD comparisons to pack CPU inputs. On the GPU, a six-input check reuses its extrinsic values in registers. Both paths preserve the corresponding scalar message representation.

A QR symbol can lead you to three different decoders. Choose by the part of the symbol you have in hand.

For **15 format bits**, start with [the header code](docs/math/02-rs1b-and-qr-headers.md#5-how-are-the-qr-headers-packed). For **one RS block**, start with [the field and roots](docs/math/02-rs1b-and-qr-headers.md#1-which-field-and-roots-should-i-use). For **a sampled grid**, start with [the interleaver](docs/math/07-tpc-and-qr-model2.md#5-how-many-bytes-fit-in-a-qr-symbol).

Use this page to go from a quantity, a wire format or a C function to its definition.

[Chapters](#1-which-chapter-do-i-need) · [Units](#2-what-do-the-numbers-mean) · [Packing](#3-how-are-bits-counted) · [C functions](#4-which-function-implements-it) · [References](#5-where-do-the-methods-come-from)

## 1. Which chapter do I need?

| Question | Detailed chapter |
| --- | --- |
| How can the most likely message still be unsafe to deliver? | [1. Likelihoods, noise, posterior odds and output](docs/math/01-verification-and-vtc.md) |
| How do I locate a bad byte or solve for erased bits? | [2. Reed–Solomon and QR headers](docs/math/02-rs1b-and-qr-headers.md) |
| Can I cover a whole codebook, or use its most reliable independent bits? | [3. Short codes and ordered statistics](docs/math/03-short-block-and-osd.md) |
| Which paths share a state, and which must close a circle? | [4. Viterbi, WAVA and line codes](docs/math/04-viterbi-wava-and-mlse.md) |
| How do parity checks, pilots and repeat transmissions help? | [5. LDPC, HF combining and wireless adapters](docs/math/05-ldpc-and-harq.md) |
| Which conclusions depend on a model or an explicit premise? | [6. Scope of the 95 Lean statements](docs/math/06-formal-proofs-map.md) |
| How do row and column decisions or several RS blocks give one result? | [7. Turbo product codes and QR Model 2](docs/math/07-tpc-and-qr-model2.md) |
| How do I choose any message and wire sizes? | [8. Bit FEC, tail biting, erasures and sparse checks](docs/math/08-general-bit-fec-and-list-search.md) |

For an introduction, read [a noisy word by hand](codec_details.md) and the [mathematical overview](math.md). For the implementation, follow the [SIMD examples](simd_details.md) and [kernel table map](code_math.md).

For `n > 2048`, `17 ≤ k ≤ 160` and `10k < n` the compact [folded decoder](src/fec/detail/fec_rate_decode.inl) packs 1,024 decisions into 128 bytes per trellis step and reuses the two metric rows for pairs of branch weights and a 256-entry cache, matching the full decoder's merge-excess ordering. The [short receiver](src/fec/detail/fec_tu_body.inl) can certify a single winner after either of its first two complete orders or a bounded check of the remaining triples ([Chapter 8](docs/math/08-general-bit-fec-and-list-search.md)).

The [wire selector](src/fec/detail/fec_block_wire.hpp) uses both frame length and dimension. The memory-12 extended trellis for `641 ≤ n ≤ 2048`, `k ≤ 256` and `3k ≤ n` packs its eight-output branch labels as two nibbles and its four-output labels as one. The low-rate [graph](src/fec/detail/low/graph.hpp) through 2,048 bits uses 32-bit circulants and packs parity immediately after the last message bit. Its [layered updates](src/fec/detail/low/light.hpp) store signed byte contributions and rotate 16-bit beliefs. The half-rate decoder works in permuted byte order and expands punctures before iteration. The short-parity receiver stores one column per circulant orbit in full memory and regenerates columns in small memory. The [decoder](src/fec/detail/fec_block.inl) submits only complete messages to the common verifier.

For soft input above 16,384 bits with 65–127 parity bits, full memory and no known-bit mask, [Chapter 8](docs/math/08-general-bit-fec-and-list-search.md#long-bch-words-with-short-parity) follows the Forney GMD and Chase II trials. It explains when the distance bound certifies the lowest-cost BCH word and how that affects the verifier budget.

## 2. What do the numbers mean?

The bit API uses Q4 bytes in units of one eighth of a natural log unit. An input of +8 means odds of about 2.72 to 1 for zero. To convert a natural-log reading to bits, divide by the natural logarithm of two before quantizing.

The companion uses base-two logarithms. In a Q-format number with $`q`$ fractional bits, divide the stored integer by $`2^q`$.

For example, a Q3 LLR of −8 and a Q8 LLR of −256 both favor one by 2 to 1. A **positive** LLR favors zero.

| Quantity | Unit | Where it appears |
| --- | --- | --- |
| Signed 8-bit LLR | Q3 | `bobcat_llr_i8`, `bobcat_llr_finalize_i8` |
| Signed 16-bit LLR | Q8 | `bobcat_llr_i16` and normalized observations |
| Signed 16-bit amplitude | Q12 | `samples_q12`, `matched_q12` and pilot residuals |
| Relative LLR gain | Q16 | `llr_scale_q16 = 65536` means unity |
| Log mass or log-odds | Q16 bits | `log_mass_lo`, `log_mass_hi`, `omitted_hi`, `reference_lo`, `log_h0_h1_q16`, `log_post_ratio` |
| Noise variance or signal-to-noise ratio | Q20 | `sigma2_q20` or `es_n0_q20` respectively |
| HF variance | Q24 | `variance_q24`, `floor_q24`, `nominal_q24` |
| Internal cell probability bounds | Q48 | [Calibration](src/soft_decision/verify/calibration.cpp) |
| Decision threshold or reported noise exponent | Whole bits | `fa_bits`, `odds_bits`, `pfa_bound_log2` |

**Zero has two meanings.**

An LLR of zero is an uninformative bit. A log-mass of zero is unit weight. Use `BOBCAT_LOG_ZERO` for zero mass and `BOBCAT_NO_INDEX` for a missing index.

The lower and upper subscripts describe the direction of rounding. Giving the winner a lower bound and its alternatives upper bounds makes a marginal comparison more likely to withhold the result. [Chapter 1](docs/math/01-verification-and-vtc.md) gives the exact integer rules.

## 3. How are bits counted?

**General bit FEC** uses the least significant bit first in each byte. Clear unused high bits. The [source map](CODE_MANIFEST.md) gives the length boundaries and public entry points.

**Companion.** For a packed string with $`n`$ bits, use $`\lceil n/8\rceil`$ bytes. Store chronological bit $`i`$ in byte $`\lfloor i/8\rfloor`$, at shift $`7-(i\bmod 8)`$. Clear unused low bits in the last byte.

LLRs have one element per observation, with no byte padding.

| Format | Detail that changes the length or order |
| --- | --- |
| RS-1B | Each symbol is a full byte. The first transmitted byte has the highest polynomial degree. |
| QR headers | Two copies are consecutive **bits**. Two 15-bit fields use 30 readings and two final pad bits. |
| Custom OSD | Each generator row starts on its own byte boundary. Reduction uses a private limb layout. |
| Convolutional | Count the retained outputs after puncturing. The low bit of the puncture mask acts first. |
| HF LDPC | Fixed shortened bits participate in decoding. Only transmitted positions have input LLRs. |
| BLE | Serialize each PDU octet low bit first. The caller still supplies ordinary PDU bytes. |
| Product codes | Pack a square in row order. The payload CRC, when enabled, is inside the information square. |
| QR Model 2 | A grid uses one byte per encoded module or one reading per received module. The other mode uses interleaved codewords. |

<details>
<summary>Which counts are bounded by the common constants?</summary>

- `BOBCAT_MAX_WORDS = 4096` bounds an RS batch. One word has at most 255 symbols.
- `BOBCAT_MAX_CANDIDATES = 64` bounds the common verifier list. A search can evaluate far more proposals, including all 4,096 M17 words.
- `BOBCAT_MAX_OBSERVATIONS = 65536` bounds an individual ordinary observation or reference span. The short batch API streams a longer concatenation of looks in chunks.
- `BOBCAT_WORKSPACE_ALIGN = 64` is in **bytes**. It applies to workspace, plan storage and HF state.

For array sizes and the minimum number of looks, see [the companion guide](docs/SOFT_DECISION.md).

</details>

## 4. Which function implements it?

For the primary arbitrary-$`(n, k)`$ LSB-first Bit-FEC and Layer-2 API (**23** exported functions under `@@BOBCAT_1.0`), see [`include/bobcat/bobcat.h`](include/bobcat/bobcat.h), [`include/bobcat/bobcat.hpp`](include/bobcat/bobcat.hpp), [`abi/exports.txt`](abi/exports.txt), [`src/fec/bobcat.map`](src/fec/bobcat.map), and [`docs/USAGE.md`](docs/USAGE.md).

| Bit API group | C functions after `bobcat_` |
| --- | --- |
| Runtime and layout | `abi_version`, `version_string`, `detected_isa`, `isa_name`, `status_string`, `workspace_alignment` |
| Block coding | `params_valid`, `scratch_bytes`, `encode`, `decode_soft`, `decode_hard` |
| Planning and wire format | `wire_fingerprint`, `plan_bytes`, `fec_plan_init`, `encode_with_plan`, `decode_soft_with_plan` |
| Channel operations | `boxplus_q4_i8`, `boxplus_q4_array`, `combine_xor_q4`, `glare_filter_q4`, `glare_filter_quads224_q4` |
| Framing | `sip40_seal`, `sip40_open` |

The [shortened graph decoder](docs/math/08-general-bit-fec-and-list-search.md#shortened-graphs-and-erasures) packs 16 table indices at a time on SSSE3, AVX2, NEON and WebAssembly SIMD, combining the low and high bytes of each lookup before accumulating 16-bit costs. The 35-position decoder saves one copy of each active column and edge across progressive retries and restores the mirrored column suffixes to keep rotations contiguous.

For high-rate checks with 4, 8 or 16 lanes, the [sum-product kernel](src/fec/detail/thin/bp.hpp) rotates beliefs into check order and packs the outgoing signs. The [array XOR kernel](src/fec/detail/fec_layer2_kernels.inl) uses six 16-byte threshold rows on 128-bit SIMD targets. The trellis-only AirGap build uses the same scalar rule without the rows.

For the optional companion classical standards suite, the [C99 header](include/bobcat/soft_decision.h), [export list](abi/soft_decision_exports.txt) and [ELF symbol map](src/soft_decision/bobcat_soft_decision.map) describe **67 exported functions** ([`docs/SOFT_DECISION.md`](docs/SOFT_DECISION.md)). The default ELF symbol suffix is `@@BOBCAT_SOFT_DECISION_1.0`.

[The layout file](abi/layout.json) lists 31 public structures on LP64. Plans and HF states use opaque handles.

`bobcat_context_init` is a static inline function that supplies `BOBCAT_ABI_VERSION` to `bobcat_context_init_abi`. It has no extra export. The same applies to helpers such as `bobcat_decoded_bytes` and the [C++20 wrappers](include/bobcat/soft_decision.hpp).

### Setup, plans and shared arithmetic

| Header order | Purpose | Functions |
| --- | --- | --- |
| 01–03 | Identify the library and interpret errors | `bobcat_sd_version_string`, `bobcat_sd_abi_version`, `bobcat_sd_status_string` |
| 04–06 | [Select an implementation](src/soft_decision/core/dispatch.cpp) | `bobcat_sd_isa_name`, `bobcat_sd_detected_isa`, `bobcat_context_init_abi` |
| 07–09 | [Query alignment and read diagnostics](src/soft_decision/core/api.cpp) | `bobcat_sd_workspace_alignment`, `bobcat_workspace_soft_diag`, `bobcat_workspace_hard_diag` |
| 10–12 | [Prepare a plan](src/soft_decision/core/plan.cpp) | `bobcat_plan_storage_bytes`, `bobcat_plan_init`, `bobcat_plan_geometry` |
| 13–15 | Apply a plan | `bobcat_plan_encode`, `bobcat_plan_decode`, `bobcat_plan_decode_soft` |
| 16–17 | [Set a policy and quantize](src/soft_decision/verify/api.cpp) | `bobcat_verify_policy_init`, `bobcat_quantize` |
| 18–19 | Combine camera readings | `bobcat_llr_accumulate`, `bobcat_llr_finalize_i8` |
| 20–21 | [Evaluate supplied evidence](src/soft_decision/verify/posterior.cpp) | `bobcat_verify_workspace_bytes`, `bobcat_verify` |

### Block, path and graph decoders

| Header order | Family | Functions |
| --- | --- | --- |
| 22–25 | [RS-1B](docs/math/02-rs1b-and-qr-headers.md) | `bobcat_rs1b_workspace_bytes`, `bobcat_rs1b_encode`, `bobcat_rs1b_decode`, `bobcat_rs1b_decode_soft` |
| 26–29 | [Short words](docs/math/03-short-block-and-osd.md) | `bobcat_golay_short_workspace_bytes`, `bobcat_golay_short_encode`, `bobcat_golay_short_decode`, `bobcat_golay_short_decode_soft` |
| 30 | [Alternative alignments](docs/math/03-short-block-and-osd.md#4-what-if-polarity-or-alignment-is-unknown) | `bobcat_short_decode_batch` |
| 31–33 | [Convolutional and concatenated](docs/math/04-viterbi-wava-and-mlse.md) | `bobcat_viterbi_wava_workspace_bytes`, `bobcat_viterbi_wava_encode`, `bobcat_viterbi_wava_decode` |
| 34–35 | [Line observations](docs/math/04-viterbi-wava-and-mlse.md#5-how-do-fm0-and-miller-fit-the-same-decoder) | `bobcat_mlse_workspace_bytes`, `bobcat_mlse_decode` |
| 36–38 | [Ordered statistics](docs/math/03-short-block-and-osd.md#5-which-positions-can-determine-the-whole-word) | `bobcat_osd_workspace_bytes`, `bobcat_osd_encode`, `bobcat_osd_decode` |
| 39–41 | [HF LDPC](docs/math/05-ldpc-and-harq.md) | `bobcat_ldpc_hf_workspace_bytes`, `bobcat_ldpc_hf_encode`, `bobcat_ldpc_hf_decode` |

### HF sessions, wireless and two-dimensional codes

| Header order | Family | Functions |
| --- | --- | --- |
| 42–44 | [BHF1 session](docs/math/05-ldpc-and-harq.md#5-which-bits-does-each-retransmission-carry) | `bobcat_vara_hf_workspace_bytes`, `bobcat_vara_hf_state_bytes`, `bobcat_vara_hf_init` |
| 45–47 | Tones and control | `bobcat_vara_hf_qrn`, `bobcat_vara_hf_control_encode`, `bobcat_vara_hf_control_decode` |
| 48–51 | Data and acknowledgment | `bobcat_vara_hf_encode`, `bobcat_vara_hf_combine`, `bobcat_vara_hf_decode`, `bobcat_vara_hf_ack` |
| 52–54 | [Experimental ADS-B](docs/math/05-ldpc-and-harq.md#experimental-ads-b) | `bobcat_adsb_workspace_bytes`, `bobcat_adsb_encode`, `bobcat_adsb_decode` |
| 55–57 | [BLE](docs/math/05-ldpc-and-harq.md#ble-coded-phy) | `bobcat_ble_workspace_bytes`, `bobcat_ble_encode`, `bobcat_ble_decode` |
| 58–60 | [RFID](docs/math/05-ldpc-and-harq.md#uhf-rfid-gen2) | `bobcat_rfid_workspace_bytes`, `bobcat_rfid_encode`, `bobcat_rfid_decode` |
| 61–64 | [Product codes](docs/math/07-tpc-and-qr-model2.md) | `bobcat_tpc_workspace_bytes`, `bobcat_tpc_encode`, `bobcat_tpc_decode`, `bobcat_tpc_decode_soft` |
| 65–67 | [QR Model 2](docs/math/07-tpc-and-qr-model2.md#5-how-many-bytes-fit-in-a-qr-symbol) | `bobcat_qr_model2_geometry`, `bobcat_qr_model2_encode`, `bobcat_qr_model2_decode_soft` |

The suffix `decode` alone does not identify a hard decoder. Look for `bobcat_hard_result_t` or `bobcat_soft_result_t` in the signature. For standalone `bobcat_verify` inspect `accepted` after `BOBCAT_OK`.

## 5. Where do the methods come from?

The [proof ledger](proofs/bobcat_bounds/README.md) gives the exact Lean statements, the [general bit-FEC technical paper](docs/papers/05_cleanroom_general_bit_fec.pdf) ([TDCommons #14575](https://www.tdcommons.org/dpubs_series/14575) · [Zenodo `10.5281/zenodo.25764168`](https://doi.org/10.5281/zenodo.25764168)) documents `libbobcat`, and the [wireless radio technical paper](docs/papers/04_cleanroom_wireless_radio_fec.pdf) ([Zenodo `10.5281/zenodo.25472467`](https://doi.org/10.5281/zenodo.25472467)) documents `libbobcat_soft_decision`. The December 2026 portfolio addendum ([TDCommons #14576](https://www.tdcommons.org/dpubs_series/14576)) covers rectangular product codes. Jeff Reid shared insights on self-reciprocal CCSDS Reed–Solomon kernels, including constant sharing and register layouts.

<details>
<summary>Hypothesis tests, erasure decisions and confidence intervals</summary>

- J. Neyman and E. S. Pearson, “On the Problem of the Most Efficient Tests of Statistical Hypotheses,” *Philosophical Transactions of the Royal Society A* 231, 289–337 (1933).
- C. J. Clopper and E. S. Pearson, “The Use of Confidence or Fiducial Limits Illustrated in the Case of the Binomial,” *Biometrika* 26(4), 404–413 (1934).
- G. D. Forney, Jr., “Exponential Error Bounds for Erasure, List, and Decision Feedback Schemes,” *IEEE Transactions on Information Theory* 14(2), 206–220 (1968).

</details>

<details>
<summary>Reed–Solomon, short blocks, ordered statistics and product codes</summary>

- I. S. Reed and G. Solomon, *Journal of the Society for Industrial and Applied Mathematics* 8(2), 300–304 (1960).
- G. D. Forney, Jr., *IEEE Transactions on Information Theory* 11(4), 549–557 (1965).
- E. R. Berlekamp, *Algebraic Coding Theory* (McGraw-Hill, 1968) and *IEEE Transactions on Information Theory* 28(6), 869–874 (1982).
- J. L. Massey, *IEEE Transactions on Information Theory* 15(1), 122–127 (1969).
- D. V. Sarwate and N. R. Shanbhag, *IEEE Transactions on VLSI Systems* 9(5), 641–655 (2001).
- M. J. E. Golay, *Proceedings of the IRE* 37, 657 (1949).
- R. J. Turyn, AFCRL-67-0365 (1967).
- D. Chase, *IEEE Transactions on Information Theory* 18(1), 170–182 (1972).
- B. G. Dorsch, *IEEE Transactions on Information Theory* 20(3), 391–394 (1974).
- M. P. C. Fossorier and S. Lin, *IEEE Transactions on Information Theory* 41(5), 1379–1396 (1995).
- P. Elias, *IRE Transactions on Information Theory* 4(4), 29–37 (1954).
- R. M. Pyndiah, *IEEE Transactions on Communications* 46(8), 1003–1010 (1998).

</details>

<details>
<summary>Trellis search, LDPC and robust estimation</summary>

- A. J. Viterbi, [“Error bounds for convolutional codes and an asymptotically optimum decoding algorithm,”](https://doi.org/10.1109/TIT.1967.1054010) *IEEE Transactions on Information Theory* 13(2), 260–269 (1967).
- L. R. Bahl, J. Cocke, F. Jelinek and J. Raviv, *IEEE Transactions on Information Theory* 20(2), 284–287 (1974).
- J. K. Wolf, *IEEE Transactions on Information Theory* 24(1), 76–80 (1978).
- A. Vardy and Y. Be'ery, *IEEE Transactions on Information Theory* 37(3), 667–672 (1991).
- N. Seshadri and C.-E. W. Sundberg, *IEEE Transactions on Communications* 42(2/3/4), 313–323 (1994).
- R. Y. Shao, S. Lin and M. P. C. Fossorier, [“Two decoding algorithms for tailbiting codes,”](https://doi.org/10.1109/TCOMM.2003.818084) *IEEE Transactions on Communications* 51(10), 1658–1665 (2003).
- R. G. Gallager, *IRE Transactions on Information Theory* 8(1), 21–28 (1962).
- J. Chen and M. P. C. Fossorier, *IEEE Transactions on Communications* 50(3), 406–414 (2002).
- D. E. Hocevar, *IEEE SiPS*, 107–112 (2004).
- P. J. Huber, *Annals of Mathematical Statistics* 35(1), 73–101 (1964).
- K. E. Batcher, *AFIPS Spring Joint Computer Conference* 32, 307–314 (1968).

</details>
