# Bobcat 2.0.0 · Code, equations and storage

Use the [dimension table](docs/DISPATCH_TABLE.md) to identify a wire. Use this page to trace its construction, the receiver’s working representation and the write to the caller. [Chapter 08](docs/math/08-general-bit-fec-and-list-search.md) derives the equations. [SIMD details](simd_details.md) follows individual lanes.

## Bit FEC scratch layout

The [C99 core](include/bobcat/bobcat.h) exports [26 functions](src/fec/bobcat.map) and the [standards API](include/bobcat/soft_decision.h) exports [67](src/soft_decision/bobcat_soft_decision.map). The two sets are disjoint. Both libraries use [`BOBCAT_ABI_VERSION = 0x00020000`](include/bobcat/common.h), [`VERSION 2.0.0 SOVERSION 2`](CMakeLists.txt) and ELF symbol version `BOBCAT_2.0`.

[`decode_common_entry`](src/fec/api.cpp) validates dimensions, alignment, input type, options and disjoint writable buffers before decoding. Each bit array needs `(bits+7) >> 3` bytes. Read bit `i` with `(a[i >> 3] >> (i & 7)) & 1`. Input padding is ignored. Output padding is zero. A naturally aligned Q8 array holds `n` signed 16-bit elements.

| First matching scratch rule | Bytes from `bobcat_scratch_bytes` |
| --- | ---: |
| Invalid dimensions, effort or flags | 0 |
| Greedy, identity, repetition or single parity | 8192 |
| `LOW_RAM_32K` or `n ≤ 96` | 32768 |
| All other cases | 524288 |

The caller aligns each arena to 64 bytes. These counts exclude call frames, immutable plans, channel samples and output. Planned and direct calls have the same scratch requirements. Core encoding, decoding and channel conversion perform **zero hot-path heap allocations**.

[`PlanHeader`](src/fec/detail/fec_encoder.inl) reserves the first 64 bytes for the tag, dimensions, size and wire fingerprint. Round the payload size up to a multiple of 64. Fwht, short Algebraic and Trellis cache their wire plans. Rates caches `Layout` and `Offsets`. The other cases need only the header. Use `bobcat_plan_info` to read the family, engine, fingerprint and three scratch sizes. Share a plan read-only with separate scratch per call.

`fingerprint` feeds FNV-1a eight little-endian bytes per integer, starting with wire version, `n`, `k` and family, then the family-specific fields. It excludes pointers, padding, ISA and effort. A computed zero becomes one. Use it for wire agreement. It conveys no evidence of message authenticity.

## One frame through the decoder

[`fec_wire_v2.hpp`](src/fec/detail/fec_wire_v2.hpp) defines `classify`, `mode`, `use_short` and `engine_id`. The three boundary families have engine ID 0 and distinct wire IDs 1–3. Identity and repetition stay in `api.cpp`. All other cases enter the selected `FecKernelTable::decode_frame` and [`search_frame`](src/fec/detail/fec_unified.inl).

| Stage | Source operation | Representation |
| --- | --- | --- |
| Q4 or hard input | [`Channel::raw`](src/fec/detail/fec_channel.inl) | Clamp −128 to −127, or map packed zero/one to +32/−32 |
| Q8 input | `decode_q8` → `bf::select_scale` → `bf::convert` or `bf::narrow` | One exponent for the block, signed byte samples |
| Hard slice | `Channel::pack` | Pack the predicate `q < 0`, earliest sign in bit zero |
| Proposal | Family-specific search | Packed `k`-bit message with cleared high padding |
| Delivery | `Gate::offer` | Mask check, duplicate suppression, callback, then copy |

Read the dataflow `Q8_WRAP → BF_RESCALE` as [`decode_q8`](src/fec/detail/fec_unified.inl) calling the [`bf` routines](src/fec/detail/fec_bf_rescale.inl). For peak `M` in 1…30720, the integer rule is `s = clamp(31 − clz32(floor(30720/M)), 4, 10)`. Use 4 for the other peaks. [The threshold table](docs/math/08-general-bit-fec-and-list-search.md#likelihood-and-quantization) avoids division. Narrow `x·2^(s−8)` with symmetric rounding and clipping. Greedy fixes `s = 8`. Identity and repetition bypass narrowing.

Through `min(2048, BOBCAT_MAX_BLOCK)` samples, conversion uses a local byte array. A longer non-greedy default Fwht frame can start the converted array at scratch offset 32768. Other long cases convert on demand. `Channel::to_q4` rounds a value down in precision by `s−4` bits. Rates can instead rescale a repeated sum with its gain in [`scale_observation`](src/fec/detail/fec_rate_basis.inl).

A non-greedy fully known message can go straight to `offer`. Otherwise pins constrain the search, and the gate checks `((candidate ^ known_bits) & known_mask) == 0` over valid bits. With verification, two 64-bit digest components per rejection persist across effort levels. A true return from `offer` can also mean stop at the call limit. `accepted` distinguishes a committed result. Missing verification requires uncoded identity or explicit `BOBCAT_FLAG_ALLOW_UNVERIFIED`.

## Boundary codes and the short builder

The [wire builder](src/fec/detail/fec_v2_short_wire.inl) covers Spc, Fwht, short Algebraic and **all** Trellis lengths. The [short entry](src/fec/detail/fec_v2_short.inl) dispatches them by family.

* Identity keeps the six weakest unpinned positions for optional verified alternatives. Repetition accumulates a signed 64-bit sum, tries its sign first and may try the complement.
* [Fast 2-State SPC](src/fec/detail/fec_v2_spc.inl) uses the coprime stride to separate logical and physical order. After the first offer, collect up to 64 weakest free positions by `(magnitude << 16) + wire_index`. The direct path maps back by the modular inverse. For unmasked Q8 above 2048 bits, vector builds merge the local lists of [2048-sample spans](simd_details.md#from-samples-to-sign-bits) in wire order. Scalar and masked searches read individual positions. Two alternating buffers each hold even and odd lists of `{uint16_t cost, uint64_t mask}`. A parity-only change has no payload bit to toggle.
* **Engine 1.** [`fwht::ranker`](src/fec/detail/fec_v2_fwht.inl) sums repeats into `acc[2048]`. For high message offset `hi`, negate the sum when `parity(hi & column)` is one. Add it to bin `column & (b−1)` with `b = min(4096,2^k)`. The butterfly on `v[4096]` produces signed 32-bit correlations. Use minus the correlation as cost. Insert messages in increasing cost order, honoring pins. The generator at `(24,12)` comes from the Golay parent. Short BCH parents use the same transposition.
* **Engine 2.** [`AlgPlan`](src/fec/detail/fec_v2_short.hpp) holds the low 64 check bits per coordinate and another 16 for the first 96. Only lengths through 96 need more than 40 short check bits. Table parents, balanced columns and BCH or eBCH rows all expose `sys_perm`. [`DualOsd`](src/fec/detail/fec_v2_alg.inl) builds weak pivots, transforms the syndrome and prices the forced pivot bits using `value[10][256]`. It undoes each provisional change before the next proposal.
* **Long Algebraic.** Above 640, `high::BCH` writes parity after the systematic prefix. [`direct` and `small`](src/fec/detail/fec_high_rate.inl) use the polynomial checks, including supplementary rows. For `p > 64` and `n ≥ 12288`, `long_parity` processes bytes from the end, upper nibble first. This is an evaluation order within the register. Output parity still starts at bit `k` with the low coefficient.

## Trellis

**Engine 3.** [`build_trellis_plan`](src/fec/detail/fec_v2_short_wire.inl) constructs `col` for extra checks, `legs` for surviving outputs, `base` for tick offsets and `seam` for circular inversion. Use `v = 12` for `k ≥ 80`. Smaller payloads use `v = 10` with termination only above length 256. The [tap and puncture rules](docs/DISPATCH_TABLE.md#state-and-output) apply to cached and direct calls.

[`trellis::sweep`](src/fec/detail/fec_v2_trellis.inl) processes two halves of the `2^v` states. Forward, pair indices `j` and `j + 2^(v−1)`. Backward, pair `2j` and `2j+1`. `Branch::tab` and `upper` hold 16 costs each for low and high label nibbles. Survivor planes use one bit per state. Alternative events carry the gap, tick, check change and path links. The full graph’s nominal verified list limits are 8, 20, 40 and 64 in effort order.

In 32 KiB, memory 10 uses reduced graph storage. Circular memory 12 through length 256 uses `compact_run`. For longer memory-12 rings, the receiver calls [`trellis::dualcut`](src/fec/detail/fec_v2_dualcut.inl). First scatter the signed 16-bit sums into `m·t` leg slots, zeroing punctures. `fast_wava_survivor` reserves two 4096-byte metric rows and three checkpoint rows at ticks 0, `floor(t/3)` and `floor(2t/3)`. Each remaining traceback plane consumes 512 bytes. Replay from the nearest checkpoint. `BiSplitEngine::run_single_cut` shifts the seam search window by zero and, when eligible, `floor(t/2)` with work limits 96000 and 64000.

## Rates

**Engine 4.** [`rates::select`](src/fec/detail/fec_rate_wire.hpp) chooses the base and lift. [`prepare`](src/fec/detail/fec_rate_wire.hpp) sets rotations and root exponents. `encode_into` solves the cyclic root, parity chain and extension. [`Input`](src/fec/detail/fec_rate_decode.inl) maps available observations back into this geometry. The half-rate choices illustrate what the base counts mean.

| Base | Data K | Parity P | Auxiliary H | Base lift Z | Total columns |
| --- | ---: | ---: | ---: | ---: | ---: |
| `half_16` | 16 | 16 | 2 | 64 | 34 |
| `half` | 64 | 64 | 9 | 128 | 137 |
| `half_kplus2` | 66 | 64 | 9 | 128 | 139 |

Let `C` count all columns and `S` count sockets. Reserve the first `ceil(k/8)` bytes rounded up to 64 for a message. A byte belief column is duplicated at pitch `2z`. For a rolling update, the source address is `2cz + (rotation + z − cut[c]) mod z`, the destination `2cz`. Update the cut after each socket and refresh the second copy after the row. A nonrotating 16-bit belief column has pitch `z+32` elements. Rotating word columns use `2z`. Edge messages occupy `Sz` bytes and the fit test adds 2048 work bytes.

[`BP::row`](src/fec/detail/fec_ldpc.inl) processes one check lane per element. Subtract the old contribution, track the three minima and XOR signs, then damp and write back. Byte state stores the actual change after saturation. The shortened sentinel is −128. [Specialized sweeps](src/fec/detail/fec_rate_sweeps.inl) and [basis completion](src/fec/detail/fec_rate_basis.inl) share the prepared graph.

### Low-memory check storage

The [fit tests](docs/DISPATCH_TABLE.md#decoder-and-workspace) decide whether ordinary state fits first. [`packed::decode_rows`](src/fec/detail/fec_rate_packed.inl) chooses the following forms when it does not.

| Form | Header or address | Remaining state |
| --- | --- | --- |
| `CheckPackets::P2_16B` | Two byte planes per check. First holds two four-bit levels. Second holds a five-bit minimum index and signs 0–2. | One bit plane per additional sign |
| `CheckPackets::P1_8B_D8` | One byte. Bits 0–2 index the minimum, 3–4 encode the base, 5–6 the increment and 7 the first sign. | One bit plane per additional sign, maximum degree eight |
| `Nibbles` | Socket `e` at lane `l` uses byte `(e >> 1)·span + l`. Even sockets take the low half. | Magnitudes `0,5,10,17,28,44,72,144` and a sign bit |

Packets cover a full lift through 384 lanes when eligible. The nibble path holds one residue class of `span = z/parts` lanes plus shared-column contributions and any hard-decision tail beyond 8512 local bytes. Rates and High use different four-bit levels.

For long Q8 input, [`stream_column`](src/fec/detail/fec_rate_packed.inl) stages one complete, directly mapped column of `z ≤ 1536` bytes at exponent 4. It requires a null known mask and no repeated period. A data column must lie wholly inside the message. A parity column requires `p = Pz`. Packet decoding uses the whole tile. For split nibbles, select lanes `g·l + rc` for residue `rc`, rotating by one lane when the edge wraps. Other cases use the general observation map.

## High

[`high::Matrix`](src/fec/detail/fec_high_rate_wire.hpp) and [the PEG arc tables](src/fec/detail/fec_high_rate_tables.inl) implement the other engine-4 family. The `L=12, z=16` tables at 5120, 6144 and 65535 use 192 checks. The `z=8` tables use 14, 24 and 16 layers at 3584, 8192 and 16384. These apply only at the [listed parity counts](docs/DISPATCH_TABLE.md#high-matrices). Generated graphs use 16 layers, with `four=0` forced for `n > 32768` and `p < 128`.

[`Beliefs::init`](src/fec/detail/fec_high_rate.inl) stores a pair of 16-bit indices per arc, a signed 16-bit belief per variable, a signed byte per actual edge and four working vectors of the widest layer. `Packed::run` can keep an exact compressed schedule or store signed four-bit levels with magnitudes `0,2,4,8,12,20,32,56`. The precise layout stores 16-bit beliefs throughout. Only the nibble layout uses 16-bit half-sums for hub data and bytes elsewhere. The reduced-state path recomputes contributions when ordinary layers cannot fit.

`layered` can pass accumulated beliefs to `refine`. [Search paths](src/fec/detail/fec_high_rate_search.inl) condition variable assignments. For graph calls with nonzero `pass` through length 6144, `Reencode::dominated` prunes a basis using the best possible pivot cost and four largest information savings. High takes the hard signs before rounding costs to Q4. With a verifier and cap above one, an unpinned data match costing strictly more than the two weakest unpinned Q4 magnitudes combined can wait until all graph trials fail. Parity positions count toward that sum. The DEEP retry rebuilds the hard slice, changes the remembered coordinate, clears padding and reuses the same gate history.

## Layer 2

[Public wrappers](src/fec/api.cpp) check overlaps before calling the [channel kernels](src/fec/detail/fec_layer2_kernels.inl). These helpers are opt-in. No helper modifies the classifier.

* **Box-plus.** For `x = min(abs(a),abs(b))` and `d = abs(abs(a)−abs(b))`, subtract [`exact_boxplus_reduction_q4(x,d)`](src/fec/internal.hpp) from `x`, then negate if the signs differ. The six threshold tests give no reduction for `x = 0` or `d ≥ 22`. Examples include `(8,8) → 3` and `(−128,−128) → 122`.
* **Known partner.** `combine_xor_q4` clamps both inputs to ±127 and adds the XOR observation with sign chosen by the partner bit. A null target contributes zero. For peak `P > 60` return each sum scaled by `60/P` and rounded to nearest, halves away from zero. Otherwise keep the sums. Exact in-place output with either sample array is supported here and for array box-plus. Partial overlap and overlap with the packed partner are rejected.
* **Glare.** `glare_filter_q4` erases a flagged sample or magnitude above 192. Through 96 keep the signed value. Otherwise use magnitude `96 − floor((abs(raw)−96)/2)` with the original sign. `glare_filter_quads224_q4` takes multiples of four from 4 through 224, cyclically filling a 224-symbol tile including mask bits. The 14-by-8 order statistics set the scale and thresholds. Nine tail readings, four extreme readings or any saturation activate glare handling. Return the valid prefix only. Both filters require disjoint output.
* **Sip40.** For `k > 40` clear padding on the first `k−40` payload bits. [`sip40_compute_tag40`](src/fec/api.cpp#L475) takes the low 40 bits of SipHash-2-4 over the following prefix and padded payload bytes. Append tag bits from low to high without a byte gap.

| Prefix offsets | Contents |
| --- | --- |
| 0–3 | ASCII `AG4M` |
| 4–7 | Hex `10 04 00 00` |
| 8, 9 | Bits 16–23 of `n` and `k` |
| 10–11 | Low 16 bits of `n`, little-endian |
| 12–15 | Low byte of `k`, two zeros, then bits 8–15 of `k` |
| 16–19 | Little-endian frame identifier |

[Whitening](src/fec/api.cpp#L406) uses a second 16-byte key. Its input is `AG4W`, the low 16 bits each of `n` and `k`, the 32-bit frame identifier and a zero-based counter. Use little-endian fields and a one-byte counter below 256, four bytes thereafter. XOR each eight-byte result into the frame and clear padding. `bobcat_sip40_open` verifies before writing. A null payload pointer requests verification alone.

## Optional modules

The [optional build targets](companions/CMakeLists.txt) have separate storage contracts. [`Wire`](companions/wire.cpp) translates the core descriptors for the batch, GPU and incremental paths. Their plans own storage. The core’s no-allocation guarantee applies to its own calls.

| Module | Dataflow and acceptance |
| --- | --- |
| [CPU batch](companions/batch.cpp) | One plan per thread, exactly 64 frames. Design Es/N0 selects a four-bit quantizer. [The kernel](companions/batch_kernel.inl) unpacks low nibble first and transposes to position-major groups of 16, 32 or 64 frames within a 5 MiB BP workspace cap. Accepted status 1 means batch success, 2 a CPU DEEP retry and 0 an unchanged payload slot. |
| [CUDA](companions/cuda/engine.cu) | [Host API](companions/include/bobcat/bobcat_cuda.h) uses synchronous calls and capacity up to 8192. The sealed path with `k > 40` checks Sip40 before commit. Short messages use a callback. List methods 8–10 use four-lap trellis search on trellis frames. Packed methods 9–11 disable CPU retry. Method 11 requires a nontrellis wire. |
| [KVRS](companions/kvrs/kv.hpp) | With `5 ≤ k ≤ n−5` and `n ≤ 512`, use a byte field through 256 and a 16-bit tower thereafter, subject to the field fit test. A row holds 1–16 distinct hypotheses. Assign multiplicity by maximum `probability/(m+1)`, charging `m+1` to increment `m`. Interpolate and extract roots. [The host call](companions/kvrs/codec.cpp) commits a verified `n`-symbol word. [CUDA KVRS](companions/include/bobcat/bobcat_kvrs_cuda.h) specializes RS(64,32) at cost 64 with a CRC in bytes 28–31. |
| [IR-HARQ](companions/ir_harq.cpp) | Require byte-aligned `648 ≤ n ≤ 21840`, `256 < k < n−1`, supported `k+3n` and a systematic mother with accessible base information. RV0 calls `bobcat_encode`. For RV 1–3 transmit mother bit `k+3j+rv−1` at position `j`. On a multi-round call, try the base first, then the punctured mother, then a retry if base check feedback changed the observations. Every verifier call receives the original `k` bits. |

## Standards plans and kernels

In a batch of 64 RS(155,125) words, byte 10 of the first two words occurs at offsets 10 and 165. The [RS engine](src/soft_decision/rs1b/engine.cpp) maps those symbols to the working field and places them side by side at `rx_T[10][0]` and `rx_T[10][1]`. A kernel can update the same syndrome across the row. The decoder returns corrected words in their original order only after the whole batch succeeds.

Follow a call through the [plan and workspace](math_details.md#5-where-does-a-standards-plan-store-its-data), [instruction selection](simd_details.md#7-which-instructions-are-allowed), [function tables](math_details.md#6-where-is-each-operation-implemented) and [working layouts](simd_details.md#8-which-layout-does-each-kernel-expect).

## What stops a partial write?

The soft decoder stages the bytes and the report privately. A [`VerifiedTicket`](src/soft_decision/core/commit.cpp) binds a successful decision to the staged address, byte count, winner, profile tag and generation. Issuing one requires a valid winner, no tie, a `log_post_ratio` other than `BOBCAT_LOG_ZERO` and all five required flags.

| Flag | Condition recorded |
| --- | --- |
| `BOBCAT_V_H0` | The no-signal hypothesis was included |
| `BOBCAT_V_NP_PASS` | The signal evidence passed its threshold |
| `BOBCAT_V_FORNEY_PASS` | The posterior odds passed the erasure threshold |
| `BOBCAT_V_CHECKS_PASS` | The required checks passed |
| `BOBCAT_V_TAIL_BOUND` | Omitted mass was accounted for |

The [soft RS batch](src/soft_decision/rs1b/soft.cpp) validates every ticket before the first payload copy. The [hard batch](src/soft_decision/rs1b/engine.cpp) checks all words before publishing any result. Through 64 words it writes the corrected words and builds reports directly in caller storage after success. Larger batches stage both across tiles.

This is an all-or-nothing **call result**. Applications still need synchronization around shared mutable memory.

<details>
<summary>What remains after a failed decode?</summary>

The [diagnostic helpers](src/soft_decision/core/private.hpp) can reuse offset zero of the workspace after the search finishes. A soft record contains a tag and one `bobcat_soft_result_t`. A hard record starts with a tag and count followed by `bobcat_hard_result_t` entries.

Use [the accessors](src/soft_decision/core/api.cpp) immediately after a rejected or uncorrectable decode. For hard reports, `out = NULL` and `capacity = 0` queries the count. A missing or mismatched record gives `BOBCAT_ERR_BAD_STATE`.

An early argument or workspace error can leave a stale tag intact. The presence of a record alone cannot associate it with a call. Scratch is disposable, and these internal headers are unsuitable for serialization.

</details>

## How can I check a build?

Build [both libraries in Release mode](docs/USAGE.md#build-and-link) with test hooks disabled. Run these commands at the repository root.

```sh
ctest --test-dir build --output-on-failure
python3 -B scripts/verify_perf_gates.py --check-source . --build-dir build
python3 -B scripts/audit_isa.py --build-dir build --hooks-off --require-shared --check-linked-elfs
```

The [reachability description](scripts/reachability.json) connects table slots to internal callers and public functions. Its named tiers cover Scalar, the five x86 implementations and baseline NEON. A source check alone cannot show which instructions an optimizing compiler emitted.

The [binary audit](scripts/audit_isa.py) inspects target flags, instructions, symbols and available stack-usage records. Its default per-function stack limit is 12,288 bytes. The linked-library check also examines the ELF export set.

Use the corresponding target binaries to check ARM or WebAssembly. A native x86 run cannot validate them.

[Public API map](math_details.md) · [Measured workloads](BENCHMARKS.md) · [Verification equations](docs/math/01-verification-and-vtc.md)
