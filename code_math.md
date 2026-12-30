# Bobcat 1.0.0 · Memory and kernel map

## Bit FEC scratch layout

A bit-FEC call has no compiled plan. [`bobcat_scratch_bytes`](src/fec/api.cpp#L1627-L1661) gives the allocation contract (524,288 B default, 32,768 B for `BOBCAT_FLAG_LOW_RAM_32K`, `n ≤ 96` or `-DBOBCAT_SLIM_ZT=ON`, and 8,192 B for single-block Zero-Tail (`97 ≤ n ≤ 1,024`), identity or repetition with `BOBCAT_FLAG_GREEDY_ONLY`; other shapes with that flag use 32,768 B, which uses a 4,352 B `CleanGreedyOnlyScratch` slice). [`decode_common_entry`](src/fec/api.cpp#L1318-L1484) validates options, disjoint buffers and alignment before decoding. Both larger and smaller allocations start on a 64-byte boundary. The primary `libbobcat` static archive emits `0 B` of `.bss` across x86-64, ARM64 and WebAssembly (the `libbobcat_soft_decision` companion keeps an `8 B` dispatch cache).

The tables give byte offsets and `sizeof` values from a native LP64 build of the scalar translation unit. These private layouts describe the implementation. Allocate the full queried size even when the active solver uses less.

### Main trellis solver

The [`C1WorkspaceT` fields](src/fec/detail/fec_fast_u8.inl#L2286-L2296) occupy **518,784 B** with padding in this build. That fits the 519,296 B design budget. The [compile-time ceiling](src/fec/detail/fec_tu_body.inl#L88-L108) is 520,192 B, and callers reserve 524,288 B for this mode.

| Offset | Bytes | Contents |
| ---: | ---: | --- |
| 0 | 438,272 | Arena shared by graph construction, bound tables and packed decisions |
| 438,272 | 4,736 | Branch patterns and physical observation positions |
| 443,008 | 69,644 | Event graph with up to 8,703 eight-byte events plus sentinel and metadata |
| 512,656 | 3,592 | Already tested messages |
| 516,248 | 2,088 | Base traceback states |
| 518,336 | 384 | Three 128-byte messages, `u_ml`, `u_base` and `u_cand` |
| 518,720 | 1 | `base_ready`, then final alignment padding |

The [builder](src/fec/detail/fec_fast_u8.inl#L2551-L2569) uses 108,480 B at the start of the arena and a 329,792 B bank above it. At full width one signed gap per state pair takes 1,024 B per tick. Packed decisions take 256 B per tick. Replaying windows lets the builder retain the decisions as it releases the gaps.

During search, the last `256 × k` bytes of the arena hold message decision rows. The lower region holds a bound table and an explicit search stack. [Selection](src/fec/detail/fec_fast_u8.inl#L3647-L3675) considers message length, graph size, policy and syndrome width so the two regions fit.

### Compact trellis solver

The [`C2L1WorkspaceT` layout](src/fec/detail/fec_fast_u8.inl#L3790-L3800) occupies **31,744 B**. Its last three members share one address. Taking their maximum instead of their sum is what makes this layout fit a 32 KiB request.

| Offset | Bytes | Contents |
| ---: | ---: | --- |
| 0 | 4,736 | Trellis map |
| 4,736 | 1,828 | Compact two-leg observations |
| 6,564 | 3,084 | Six-byte event nodes and graph metadata |
| 9,648 | 904 | Seen candidates |
| 10,560 | 19,320 / 21,184 / 20,800 | Fano scratch, checkpoint builder or candidate search |

[Long frames](src/fec/api.cpp#L1060-L1070) reuse a smaller per-block slice. The 32 KiB layout reserves 23,808 B for a solver, 8,192 B for the assembled message and 768 B for six alternatives. The 512 KiB layout reserves 521,216 B for a solver and 3,072 B for eight sets of three alternatives. In that mode the 8,192-byte message buffer is on the stack.

### From the caller to a verified message

The [five bit-FEC slots](src/fec/internal.hpp#L56-L82) are `decode_single_block`, `boxplus_q4_array`, `combine_xor_q4`, `glare_filter_q4` and `glare_filter_quads224_q4`. Encoding, single-value box-plus and Sip40 framing enter through [`api.cpp`](src/fec/api.cpp). Cold single-block identity and cycled low-rate paths are factored into `noinline` helpers so bit-FEC kernel translation units stay within a 5,456 B per-function stack frame with GCC 13 `-O3` (11,488 B repository-wide maximum in `decode_multi_subblocks`, strictly within the 12,288 B gate). The bit decoder uses the caller's callback. Its list graph and scratch are private to this call.

[The effort schedule](src/fec/detail/fec_tu_body.inl#L1699-L1830) selects the policy before building the target graph. On this path, `FAST` builds once and walks the target directly if needed. For `BALANCED` and `DEEP`, frames up to 512 bits at rate 1/2 or below also go straight to the target graph.

Other shapes can use a preliminary ultra-fast probe. Later walks share the prepared target graph. See [the equations](docs/math/08-general-bit-fec-and-list-search.md#projected-syndromes-and-ida) for the bound used by each walk.

## Companion plans and kernels

Suppose the input is 64 Reed–Solomon words, each 155 bytes long. At byte position 10, the first two words contribute bytes at offsets 10 and 165. The decoder wants those two bytes **next to each other**.

The [RS engine](src/soft_decision/rs1b/engine.cpp) transposes the words into scratch. Now `rx_T[10][0]` and `rx_T[10][1]` are neighbors.

A kernel can update the same syndrome for the whole row. Only after all the words succeed does the caller get 64 corrected words, each in the original order.

This is a guide to following one call through the source. For the reason behind each algorithm, start with the [scalar examples](codec_details.md) or [equations](math.md). For an introduction to vector arithmetic, see [How Bobcat uses SIMD](simd_details.md).

[Memory](#1-what-lives-where) · [Dispatch](#2-which-instructions-are-allowed) · [Function tables](#3-where-is-each-operation-implemented) · [Working layouts](#4-which-layout-does-each-kernel-expect) · [Commit](#5-what-stops-a-partial-write) · [Checks](#6-how-can-i-check-a-build)

## 1. What lives where?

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

In the opening example `k = 125` would give 8,000 input bytes and 9,920 corrected bytes.

For QR grid input, `wire_bits` counts modules and `wire_bytes` also counts modules, one byte per encoded module. The receive span has that many **LLR elements**. A Q8 grid uses twice as many bytes as a Q3 grid.

The [API guide](docs/USAGE.md) covers other length and packing rules.

</details>

## 2. Which instructions are allowed?

The [baseline build](cmake/BobcatISA.cmake) compiles the core and scalar code separately from each vector implementation. The C++20 objects use hidden internals, no exceptions, no RTTI and no link-time optimization. The public header also works in a C99 translation unit.

These are the distinguishing GCC and Clang options. See [an example set of object rules](src/soft_decision/rs1b/simd.cmake) for the complete exclusions.

| Selector | Value | Target or selection rule |
| --- | ---: | --- |
| `BOBCAT_ISA_AUTO` | 0 | Resolve a supported implementation at context initialization |
| `BOBCAT_ISA_SCALAR` | 1 | General registers on native targets, no SIMD on wasm32 |
| `BOBCAT_ISA_SSSE3` | 2 | `-mssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx` |
| `BOBCAT_ISA_AVX2` | 3 | `-mavx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c` |
| `BOBCAT_ISA_AVX2_GFNI` | 4 | Same AVX2 restrictions with `-mgfni` in place of `-mno-gfni` |
| `BOBCAT_ISA_AVX512` | 5 | `-mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mno-gfni` |
| `BOBCAT_ISA_AVX512_GFNI` | 6 | Same AVX-512 restrictions with `-mgfni` in place of `-mno-gfni` |
| `BOBCAT_ISA_NEON` | 7 | `-march=armv8-a+simd+nocrypto` for the base implementation |
| `BOBCAT_ISA_WASM_SIMD128` | 8 | `-msimd128 -mno-relaxed-simd` by default |

[Dispatch](src/soft_decision/core/dispatch.cpp) intersects compiled code with available features. Explicit selection of an unavailable instruction set fails. Auto can always fall back to Scalar.

<details>
<summary>What does the runtime test?</summary>

**x86-64.** The baseline disables MMX, SSE and AVX. The SSSE3 test includes the preceding SSE features.

To enable AVX2 the code checks through SSE4.2, CPU AVX support, OS support for saving the registers and the AVX2 feature bit. XCR0 must contain mask `0x06`.

AVX-512 also requires mask `0xe6` and the F, BW and VL features. GFNI has a separate feature bit.

**ARM64.** The core uses `-march=armv8-a+nosimd+nocrypto -mgeneral-regs-only`. Advanced SIMD enables the base NEON functions.

The next implementation requires both AES and PMULL support. The next also requires DotProd and the highest also requires SHA3.

Each subsystem selects from the implementations it builds. Baseline polynomial **byte** multiplication works without the 64-bit PMULL extension.

**WebAssembly.** The core uses `-mno-simd128`. Building SIMD functions makes SIMD128 a requirement for loading the module.

`BOBCAT_WASM_SIMD128=OFF` gives a scalar module. `BOBCAT_WASM_RELAXED_SIMD` is a separate opt-in build option.

</details>

## 3. Where is each operation implemented?

The companion’s nine tables contain **48 function pointers**. Together with the five bit-FEC slots this gives **53 slots across ten tables**. Their types describe the boundary between the engine and a kernel. The companion API has [67 functions](math_details.md) and exposes none of these table layouts.

| Table | Slots | Start reading here |
| --- | ---: | --- |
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

## 4. Which layout does each kernel expect?

### Reed–Solomon

The `_aes` suffix is a field convention. Bytes represent elements modulo `0x11b`.

A wire polynomial or dual-basis conversion changes the coordinates. A transpose changes the addresses. They are separate operations.

For a **single word** with up to 32 parity symbols, the vector backends put the evaluator at offset 0 of `v_ribm` and the locator at offset 32. At most 17 locator coefficients survive the radius test.

With 33–128 parity symbols, the [AVX-512 GFNI recurrence](src/soft_decision/rs1b/rs1b_kernels_avx512_gfni.cpp) uses two 64-byte vectors for the evaluator, a separate vector for the locator and a byte for coefficient 64.

For **64 lanes**, `rx_T`, `syn_T` and `sgam_T` each reserve 256 rows of 64 bytes. `active_mask` marks the lanes in use.

A lane can represent a different received word, or a different modified syndrome in a soft search. See [how the trials are constructed](docs/math/02-rs1b-and-qr-headers.md).

<details>
<summary>When does the batch solver use a Cantor transform?</summary>

In [`compute_batch64_syndromes` and `chien_forney_batch64_phase`](src/soft_decision/rs1b/kernels/engine_common.inl), let `n` be the word length, `r = n − k` and `d` the maximum locator degree for the batch. These tests select the [additive transform](src/soft_decision/rs1b/cantor11b.hpp) independently. Below the thresholds the code uses direct evaluation.

| Vector width and field instructions | Syndromes | Chien search |
| --- | --- | --- |
| 32 or 64 bytes with GFNI | r ≥ 20 and n ≥ 128 | d ≥ 15 and dn ≥ 2,200 |
| 16 or 32 bytes without GFNI | rn ≥ 3,600 | d ≥ 8 and dn ≥ 1,500 |
| 64 bytes without GFNI | rn ≥ 3,600 | d ≥ 15 and dn ≥ 2,200 |
| Scalar | Direct | Direct |

For RS(155,125), rn = 4,650. All vector paths qualify for the syndrome transform.

At degree 10, dn = 1,550, so only the 16- and 32-byte non-GFNI paths qualify for the Chien transform. A clean batch can finish before any root search.

</details>

<details>
<summary>How can a variable product use four-bit tables?</summary>

The [composite field](src/soft_decision/rs1b/tower16_11b.hpp) uses GF(16) with `t⁴ + t + 1 = 0`. Represent a byte as `a + bu` where `u² = u + t³`. For a second byte `c + du` form three products in GF(16).

```text
p = ac       q = bd       s = (a ⊕ b)(c ⊕ d)
constant part = p ⊕ t³q
coefficient of u = s ⊕ p
```

Expanding the last line gives `ad ⊕ bc ⊕ bd`, exactly the coefficient after reducing `u²`. The tables include coordinate transforms and four-bit logarithms. [The SIMD guide](simd_details.md) covers direct GFNI arithmetic and NEON byte products.

</details>

### Short words and ordered statistics

`turyn_ml` writes three 64-entry Walsh arrays. The winner and its triple index go in `out_summary_u32` and the best correlation in `out_metrics_s32`. A separate runner-up scan lets the verifier distinguish equal scores.

For a [batch of looks](docs/math/03-short-block-and-osd.md), the M17 scan can accumulate competing weights without keeping the readings from every look.

Standalone OSD reduces rows of **ten 64-bit limbs**. Eight hold the generator row and two hold the row operation applied to the identity. This keeps the transformation back to message coordinates available when a proposal wins.

`tile_bytes` holds proposal rows. `byte_T` holds the same parity bytes transposed.

Three tables `b0`, `b1` and `b2` hold successive bytes of the cost of each four-bit pattern. Four maximum magnitudes sum to 131,068, so two bytes would sometimes truncate the cost. `has_b2` tells the scorer whether the high byte is needed.

### Trellises, sparse checks and wireless adapters

| Search | What stays together? | What must survive for verification? |
| --- | --- | --- |
| [Viterbi and WAVA](docs/math/04-viterbi-wava-and-mlse.md) | Four possible branch costs per step, state metrics, survivor and tie bits, optional list deltas | Original Q8 readings, recovered paths and evidence for unseen paths |
| [HF LDPC](docs/math/05-ldpc-and-harq.md) | Signed 16-bit variable totals and a signed byte per edge | Original channel values for rescoring, including transmitted positions only |
| HF combining | Three rotated blocks for a cyclic check, each with room for 256 entries | Combined values, the reference evidence and round metadata |
| BLE | Four chips per coded bit in the eight-chip mode, combined as `L₀ + L₁ − L₂ − L₃` | The original chips for the final score |
| ADS-B | Q12 pair sums for the signal check | A separate set of 112 soft bit readings plus reference evidence |

An implementation can compress the search metrics without changing the verification scale. See [the metric width examples](simd_details.md#when-can-bobcat-use-fewer-bits) for the exact thresholds.

### Product codes

The [half-iteration](src/soft_decision/tpc/kernels_common.hpp) generates 16 lanes of syndrome data in Gray order. With three Chase bits only the first eight trials participate. With four, all 16 participate.

[`as_solve16`](src/soft_decision/tpc/tpc_kernels_avx512_gfni.cpp) uses one binary affine map on those 16 inputs. The low result bit is the trace test.

For a solvable input, the other bits give the root whose low bit is zero. The second root differs by one.

| Line length | [Field polynomial](src/soft_decision/tpc/tables.hpp) | GFNI matrix |
| ---: | --- | --- |
| 128 | `0x89` | `0x015c586016684800` |
| 256 | `0x11d` | `0x2015591e815e9717` |

This uses GFNI as a **binary matrix** operation. The polynomial implicit in the byte multiply instruction has no role here. See [the derivation](docs/math/07-tpc-and-qr-model2.md).

## 5. What stops a partial write?

The decoder stages the bytes and the report privately. A [`VerifiedTicket`](src/soft_decision/core/commit.cpp) binds a successful decision to the staged address, byte count, winner, profile tag and generation. Issuing one requires a valid winner, no tie, a `log_post_ratio` other than `BOBCAT_LOG_ZERO` and all five required flags.

| Flag | Condition recorded |
| --- | --- |
| `BOBCAT_V_H0` | The no-signal hypothesis was included |
| `BOBCAT_V_NP_PASS` | The signal evidence passed its threshold |
| `BOBCAT_V_FORNEY_PASS` | The posterior odds passed the erasure threshold |
| `BOBCAT_V_CHECKS_PASS` | The required checks passed |
| `BOBCAT_V_TAIL_BOUND` | Omitted mass was accounted for |

The [soft RS batch](src/soft_decision/rs1b/soft.cpp) validates every ticket before the first payload copy. The [hard batch](src/soft_decision/rs1b/engine.cpp) stages corrected words and reports until every word has passed the algebraic checks.

This is an all-or-nothing **call result**. Applications still need synchronization around shared mutable memory.

<details>
<summary>What remains after a failed decode?</summary>

The [diagnostic helpers](src/soft_decision/core/private.hpp) can reuse offset zero of the workspace after the search finishes. A soft record contains a tag and one `bobcat_soft_result_t`. A hard record starts with a tag and count followed by `bobcat_hard_result_t` entries.

Use [the accessors](src/soft_decision/core/api.cpp) immediately after a rejected or uncorrectable decode. For hard reports, `out = NULL` and `capacity = 0` queries the count. A missing or mismatched record gives `BOBCAT_ERR_BAD_STATE`.

An early argument or workspace error can leave an old tag intact. The presence of a record alone cannot associate it with a call. Scratch is disposable, and these internal headers are unsuitable for serialization.

</details>

## 6. How can I check a build?

Build [both libraries in Release mode](README.md) with test hooks disabled. Run these commands at the repository root.

```sh
ctest --test-dir build --output-on-failure
python3 -B scripts/verify_perf_gates.py --check-source . --build-dir build
python3 -B scripts/audit_isa.py --build-dir build --hooks-off --require-shared --check-linked-elfs
```

The [reachability description](scripts/reachability.json) connects table slots to internal callers and public functions. Its named tiers cover Scalar, the five x86 implementations and baseline NEON. A source check alone cannot show which instructions an optimizing compiler emitted.

The [binary audit](scripts/audit_isa.py) inspects target flags, instructions, symbols and available stack-usage records. Its default per-function stack limit is 12,288 bytes. The linked-library check also examines the ELF export set.

Use the corresponding target binaries to check ARM or WebAssembly. A native x86 run cannot validate them.

[Public API map](math_details.md) · [Measured workloads](BENCHMARKS.md) · [Verification equations](docs/math/01-verification-and-vtc.md)
