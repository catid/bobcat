# Bobcat 2.0.0 · Equation and implementation index

For an arbitrary bit budget start with [chapter 08](docs/math/08-general-bit-fec-and-list-search.md). For an existing standard start with the [acceptance rule](docs/math/01-verification-and-vtc.md) and the chapter for that format.

[Five-minute overview](math.md) · [Exact dispatch](docs/DISPATCH_TABLE.md) · [Code and memory](code_math.md) · [Vector layouts](simd_details.md)

## 1. Which chapter do I need?

| Chapter | Question | Main calculation |
| --- | --- | --- |
| [01 · Verification and calibration](docs/math/01-verification-and-vtc.md) | Is there enough evidence to deliver a word? | Likelihood intervals, rival mass, no-signal test, erasure and calibration |
| [02 · Reed–Solomon and QR headers](docs/math/02-rs1b-and-qr-headers.md) | Which missing or damaged symbols are recoverable? | Field maps, syndromes, locator and evaluator, soft trials |
| [03 · Short codes and OSD](docs/math/03-short-block-and-osd.md) | Can we certify the best word without scoring every word? | Turyn comparison, syndrome states, pivot costs and omitted mass |
| [04 · Viterbi, WAVA and MLSE](docs/math/04-viterbi-wava-and-mlse.md) | Which state sequences fit the signal? | Branch metrics, closure and list traceback |
| [05 · LDPC and HARQ](docs/math/05-ldpc-and-harq.md) | How can checks and retransmissions share evidence? | Sparse updates, independent columns, HF combining and wireless adapters |
| [06 · Formal proofs](docs/math/06-formal-proofs-map.md) | Which premises does each claim require? | [95 public theorems in eleven modules](proofs/bobcat_bounds/README.md) |
| [07 · Product codes and QR Model 2](docs/math/07-tpc-and-qr-model2.md) | How does a two-dimensional input map to codewords? | Component decoding, extrinsic advice, block geometry and interleaving |
| [08 · General bit FEC](docs/math/08-general-bit-fec-and-list-search.md) | What does a particular bit budget put on the wire? | Boundaries, Walsh correlation, algebraic checks, trellis paths, Rates and High |

## 2. What do the numbers mean?

| Convention | [Bit FEC](include/bobcat/bobcat.h) | [Classical standards](include/bobcat/soft_decision.h) |
| --- | --- | --- |
| Packed chronological bit zero | Mask `0x01` | Mask `0x80` |
| Signed byte | Q4, $`8\ln(P_0/P_1)`$ | Q3, $`8\log_2(P_0/P_1)`$ |
| Signed 16-bit word | Q8, $`128\ln(P_0/P_1)`$ | Q8, $`256\log_2(P_0/P_1)`$ |
| Soft delivery | Application callback, with explicit exceptions | Built-in evidence and verification policy |

Both conventions favor zero for positive samples. The same integer can carry different evidence across the two APIs. Use the specified logarithm and scale when generating a channel. In particular, a core Q8 frame has sixteen times the nominal Q4 scale before [block conversion](docs/math/08-general-bit-fec-and-list-search.md#likelihood-and-quantization).

## 3. How are bits counted?

For general bit FEC, $`n`$ counts transmitted bits, $`k`$ counts input bits and $`p=n-k`$. A Sip40 payload has $`k-40`$ bits. Each array needs $`\lceil b/8\rceil`$ bytes for $`b`$ packed bits. Soft input has one sample per transmitted bit. For RS-1B, $`n`$ and $`k`$ count **bytes**. A batch of $`w`$ full received words has $`8nw`$ bit observations.

Follow the [packing map](code_math.md#bit-fec-scratch-layout) from input to scratch. The transform splits on high message bits. Trellis lanes hold states. Sparse lanes hold cyclic positions in a lift. The 32 KiB profile can store two four-bit edge messages per byte or reconstruct messages from check packets. For long frames, the [Q8 converter](src/fec/detail/fec_bf_rescale.inl) uses one exponent throughout. The [SPC kernel](src/fec/detail/fec_v2_spc.inl) can merge lists from 2048-sample spans. The [32 KiB Rates kernel](src/fec/detail/fec_rate_packed.inl) can narrow a column before selecting a cyclic residue. These choices leave the [wire](docs/DISPATCH_TABLE.md) unchanged.

## 4. Which function implements it?

Both [shared libraries](CMakeLists.txt) use `VERSION 2.0.0 SOVERSION 2`, [`BOBCAT_ABI_VERSION = 0x00020000`](include/bobcat/common.h) and ELF version `BOBCAT_2.0`. The [core map](src/fec/bobcat.map) lists **26 C99 exports**. Read each entry below with the `bobcat_` prefix.

| Count | Purpose | Functions |
| ---: | --- | --- |
| 6 | Runtime | `abi_version`, `version_string`, `detected_isa`, `isa_name`, `status_string`, `workspace_alignment` |
| 6 | Direct calls | `params_valid`, `scratch_bytes`, `encode`, `decode_soft`, `decode_soft_q8`, `decode_hard` |
| 7 | Wire and plans | `wire_fingerprint`, `plan_bytes`, `fec_plan_init`, `plan_info`, `encode_with_plan`, `decode_soft_with_plan`, `decode_soft_q8_with_plan` |
| 5 | Channel | `boxplus_q4_i8`, `boxplus_q4_array`, `combine_xor_q4`, `glare_filter_q4`, `glare_filter_quads224_q4` |
| 2 | Framing | `sip40_seal`, `sip40_open` |

Use `bobcat_fec_plan_init` for the bit library when including both headers. The [standards map](src/soft_decision/bobcat_soft_decision.map) lists **67 C99 exports** in the groups below. The inline `bobcat_context_init` calls `bobcat_context_init_abi`. [Optional modules](code_math.md#optional-modules) have separate entry points.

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

## 5. Where does a standards plan store its data?

A receiver that decodes the same profile repeatedly can keep the context and plan. It needs a separate workspace for every call in flight.

| Object | Contents | Lifetime |
| --- | --- | --- |
| `bobcat_context_t` | ABI marker, selected instruction set and flags | Initialize once. Read only. |
| `bobcat_plan_t` | Copy of the context, codec parameters, sizes and any cached tables | Keep the backing storage at its original address. Share read-only. |
| `bobcat_vara_state_t` | Per-session combining state, observations and protocol bookkeeping | Keep in place. Serialize updates. |
| Workspace | Normalized readings, search state, staged results and optional failure diagnostics | Reuse after the call and any diagnostic read. |
| Caller output | Committed data and reports | Read after success. |

Use the public size queries in [`soft_decision.h`](include/bobcat/soft_decision.h) (and [`bobcat_scratch_bytes`](include/bobcat/bobcat.h) for `libbobcat`). **Plan storage, combining state and workspace each start at a 64-byte boundary.**

An aligned base does not align an arbitrary offset. If using one allocation, round each area's size up to a multiple of 64 and pass disjoint spans.

### What does a plan save?

[`bobcat_plan_init`](src/soft_decision/core/plan.cpp) validates the description and saves a normalized copy. The handle records its own address, an ABI cookie, the codec and the expected storage size. Copying the raw bytes to another address gives an invalid handle.

- **RS-1B** uses `PlanWithRs1b` to reserve an aligned `Rs1bPlan`. The resolved pointer can also refer to a precomputed plan. The tables include generator coefficients, syndrome roots and position values.
- **OSD** uses `PlanWithOsd` to store up to 128 rows of eight 64-bit limbs, plus the verification cell description. Initialization checks a custom generator, loads the rows and clears the saved input span. The original generator bytes need only survive initialization.
- **Other families.** The base plan stores a tagged parameter union and geometry. For instance a zero HF LDPC iteration count becomes 25.

The three plan sizes have compile-time upper bounds of 16 KiB. Query the actual size with `bobcat_plan_storage_bytes`. Workspace is additional.

<details>
<summary>Why do geometry and the decoded length sometimes disagree?</summary>

`data_bytes` is the encoder's input size. The decoder returns the **whole corrected word** for RS-1B and the **whole frame** for ADS-B. Use `bobcat_decoded_bytes(&geometry)`.

For 64 RS(155,125) words this gives 8,000 input bytes and 9,920 corrected bytes.

For QR grid input, `wire_bits` counts modules and `wire_bytes` also counts modules, one byte per encoded module. The receive span has that many **LLR elements**. A Q8 grid uses twice as many bytes as a Q3 grid.

The [companion API guide](docs/SOFT_DECISION.md) covers other length and packing rules.

</details>

## 6. Where is each operation implemented?

The companion’s nine tables contain **48 function pointers**. Together with the five bit-FEC slots this gives **53 slots across ten tables**. Their types describe the boundary between the engine and a kernel. The companion API has [67 functions](#4-which-function-implements-it) and exposes none of these table layouts.

| Table | Slots | Start reading here |
| --- | ---: | --- |
| [`FecKernelTable`](src/fec/internal.hpp) | 5 | `decode_frame`, `boxplus_q4_array`, `combine_xor_q4`, `glare_filter_q4` and `glare_filter_quads224_q4` |
| [`KernelTable`](src/soft_decision/kernels/table.hpp) | 4 | [Slot declarations](src/soft_decision/verify/slots.inc), [LLR tools](src/soft_decision/verify/api.cpp) and [posterior scoring](src/soft_decision/verify/posterior.cpp) |
| [`Rs1bKernelTable`](src/soft_decision/rs1b/kernels.hpp) | 9 | [Block operations](src/soft_decision/rs1b/engine.cpp) and [soft trials](src/soft_decision/rs1b/soft.cpp) |
| [`GolayKernelTable`](src/soft_decision/golay/kernels.hpp) | 5 | [Turyn](src/soft_decision/golay/turyn.cpp), [syndrome trellises and P25](src/soft_decision/golay/syndrome.cpp), [batch search](src/soft_decision/golay/api.cpp) |
| [`ViterbiKernelTable`](src/soft_decision/viterbi/kernels.hpp) | 7 | [Trellises](src/soft_decision/viterbi/engine.cpp) and [concatenated RS](src/soft_decision/viterbi/ccsds_rs.cpp) |
| [`OsdKernelSet`](src/soft_decision/osd/kernels.hpp) | 3 | [Pivoting and proposal scoring](src/soft_decision/osd/engine.cpp) |
| [`LdpcKernelTable`](src/soft_decision/ldpc/kernels.hpp) | 8 | [Sparse checks and rescue](src/soft_decision/ldpc/engine.cpp) |
| [`VaraKernelTable`](src/soft_decision/vara_hf/kernels.hpp) | 4 | [HF front end, control and combining](src/soft_decision/vara_hf/engine.cpp) |
| [`WirelessKernelTable`](src/soft_decision/wireless/kernels.hpp) | 4 | [Wireless adapters](src/soft_decision/wireless/engine.cpp) |
| [`TpcKernelTable`](src/soft_decision/tpc/kernels.hpp) | 4 | [Product code engine](src/soft_decision/tpc/engine.cpp) |

`OsdKernelSet` starts with a data field, `isa_id`. The count excludes that field and separately dispatched functions such as [`dispatch_tpc_rank_excess6`](src/soft_decision/tpc/dispatch.cpp). [QR Model 2](src/soft_decision/qr_model2/engine.cpp) delegates its blocks to RS-1B.

<details>
<summary>Which slot should I follow for a particular calculation?</summary>

| Operation | Function pointers |
| --- | --- |
| LLR conversion and scoring | `normalize_llr`, `score_terms` |
| Frame stacking | `llr_accumulate`, `llr_finalize_i8` |
| RS coordinates and layout | `map_basis`, `transpose_rows_to_b64`, `transpose_b64_to_rows` |
| One RS word | `encode_1cw_aes`, `syndromes_1cw_aes`, `decode_1cw_aes` |
| RS word batches or soft trials | `encode_batch64_aes`, `decode_batch64_aes`, `decode_gmd64_from_sgamma_aes` |
| M17 | `turyn_ml`, `turyn_runner_up`, `turyn_batch_scan` |
| Other short codes | `syndrome_acs`, `p25_nid_propose` |
| Trellis input and forward pass | `conv_encode_bytes`, `build_step_bm4_unp`, `conv_acs_forward` |
| Circular paths | `circular_acs_wava4`, `wava_closed_origins` |
| Line codes and CCSDS coordinates | `line_acs_forward`, `ccsds_dual_xform` |
| Standalone OSD | `mrip_reduce`, `encode_uG`, `tep_score_batch64` |
| LDPC iterations | `init_var_totals_q8`, `bp_layered_sweep`, `slice_and_check_syndrome` |
| LDPC rescue | `gauss_jordan_rref_256`, `tep_score_batch16`, `osd_prep_gnp_luts`, `osd_feed_prefix`, `pack_le64_to_msb` |
| HF tones and control | `qrn_scale_tones`, `wava_k9_pass_64` |
| HF bulk data | `qc_ldpc_row_minsum`, `dot_codeword_llr_q8` |
| ADS-B and BLE | `adsb_count_valid_sums`, `ble_demap_p4_q8`, `ble_k4_forward_acs_8`, `reverse_bytes_lsb_msb` |
| Product codes | `encode_rows`, `transpose_bits`, `transpose_i16`, `chase_pyndiah_half_iter` |

</details>

Follow [the working layouts](simd_details.md#8-which-layout-does-each-kernel-expect) from the selected function to the [output checks](code_math.md#what-stops-a-partial-write).
