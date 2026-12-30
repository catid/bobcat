# Bobcat 1.0.0 · SIMD implementation

Bobcat isolates every vector backend into its own per-ISA translation unit ([`cmake/BobcatISA.cmake`](cmake/BobcatISA.cmake), `-fno-exceptions -fno-rtti -fno-lto`, `0 B` `.bss`, `0` baseline SIMD leaks, `0` `%zmm` or ARM64 `Q`-register hot-loop spills) behind **53 function-pointer slots across 10 dispatch tables** ([`code_math.md`](code_math.md#3-where-is-each-operation-implemented)), gated at runtime by `CPUID` + `XGETBV` on x86-64 and hardware capability bits on ARM64. In **[`libbobcat`](include/bobcat/bobcat.h)** (`5` slots across 6 ISAs: Scalar, SSSE3, AVX2, AVX-512BW, baseline `ARMv8.0-A` NEON `+simd+nocrypto`, freestanding WASM32 SIMD128), all targets execute bit-identical integer algebra: `0x80`-biased signed saturating byte subtraction (`vpsubsb` / `vqsubq_s8` / `i8x16.sub_sat`) for 64-lane `int8_t` trellis half-gaps, 64-bit lane-group permutations fused with in-lane byte XOR shuffles (`pshufb` / `vqtbl1q_u8` / `i8x16.swizzle`) for `32/64/128`-syndrome min-plus `IDA*` lower bounds, exact piecewise-constant Jacobian `boxplus_q4`, and `14×8` Batcher odd-even merge sort + Box–Tiao mixture conditioning in `glare_filter_quads224_q4`. In **[`libbobcat_soft_decision`](include/bobcat/soft_decision.h)** (`48` slots across 9 ISAs, adding `AVX2+GFNI` and `AVX-512+GFNI`), kernels switch between intra-word state parallelism (narrow `u8`/`u16` circular WAVA ACS, `3×8` Walsh-Hadamard Turyn correlation, 8-lane tournament-minimum LDPC min-sum) and 64-word/64-proposal transposed byte-plane parallelism (`VGF2P8AFFINEQB` `0x11d ↔ 0x11b` field isomorphism, Cantor additive FFT, 4-bit-grouped OSD cost LUTs, and widening Q8 disagreement scorers).

## Bit FEC kernels

In [`libbobcat`](include/bobcat/bobcat.h), `opts.isa` selects a [kernel table](src/fec/internal.hpp#L56-L82) per decode. `BOBCAT_ISA_AUTO` resolves a supported implementation. Read `diag.isa_used` after a decode to see which one ran. The two GFNI selectors in [the common header](include/bobcat/common.h) belong to the companion.

The same [trellis body](src/fec/detail/fec_tu_body.inl) is compiled separately for each of six targets. The widths below count byte lanes in the wide half-gap operation. Small state sets can use a narrower operation.

| Target | Lanes | How the kernel handles byte differences and lookups |
| --- | ---: | --- |
| [Scalar](src/fec/detail/fec_fast_u8.inl#L849-L905) | 1 | Widen to integers and clamp the signed difference explicitly. |
| [SSSE3](src/fec/detail/fec_fast_u8.inl#L1275-L1325) | 16 | Signed saturated subtraction on biased bytes and `pshufb` within a register. |
| [AVX2](src/fec/detail/fec_fast_u8.inl#L1101-L1150) | 32 | Two 16-byte shuffle domains. Permute 64-bit groups to exchange halves when needed. |
| [AVX-512BW](src/fec/detail/fec_fast_u8.inl#L927-L1015) | 64 | F, BW and VL. Combine 64-bit permutations with lane-local byte shuffles and mask comparisons. No VBMI or vector popcount is required. |
| [ARMv8.0-A NEON](src/fec/detail/fec_fast_u8.inl#L1495-L1545) | 16 | `vqsubq_s8` for signed saturation and `vqtbl1q_u8` for lookup on the `+simd+nocrypto` baseline. |
| [WASM32 SIMD128](src/fec/detail/fec_fast_u8.inl#L1460-L1494) | 16 | `wasm_i8x16_sub_sat` and `wasm_i8x16_swizzle` in a freestanding module. |

### Why bias the prefix bytes?

An unsigned prefix cost of 200 would become −56 under a plain signed reinterpretation. XORing its high bit first maps 200 to 72 and maps 100 to −28. The signed difference is now 100, exactly the unsigned costs' difference. A signed saturating subtraction also defines the answer at both limits.

The [forward butterfly](src/fec/detail/fec_fast_u8.inl#L1720-L1750) loads the two halves of a state row and interleaves successor minima. Saving one difference per pair takes half a row of bytes. The [backward pass](src/fec/detail/fec_fast_u8.inl#L2381-L2435) deinterleaves continuations, forms the two branch differences and packs one decision bit per state. Clamping, comparison direction and tie handling must agree across targets.

### How does a syndrome index become a shuffle?

The [min-plus recurrence](docs/math/08-general-bit-fec-and-list-search.md#projected-syndromes-and-ida) reads a competing row at index $`j\oplus x`$. Split $`x`$ into its low nibble and the remaining bits. XOR on the low nibble selects a byte within a 16-byte group. The high bits select the group.

For example, $`x=19=16+3`$ exchanges neighboring groups and XORs each in-group index with three. The [AVX-512 implementation](src/fec/detail/fec_fast_u8.inl#L1960-L1993) permutes pairs of 64-bit lanes, then shuffles bytes. This produces the same permutation as scalar indexing without a cross-register byte lookup. Saturating addition of the fork cost and an unsigned minimum complete the update.

The [main arena](code_math.md#bit-fec-scratch-layout) retains this table for `walk_prepared` after `build_graph_only`. Compact decoding trades storage for replay. The [short-code implementation](src/fec/detail/fec_ebch_bma.inl#L48-L66) uses arithmetic and byte operations to count bits on AVX-512BW.

### Which binary should I test?

The [WASM build](scripts/build_wasm.sh) produces scalar and SIMD128 modules for each library. The [Node test](bindings/wasm/test_node.mjs) checks imports, manifests and decoded results. A scalar selector inside a SIMD module still requires a runtime capable of loading that module.

```sh
bash scripts/build_wasm.sh build-wasm
node bindings/wasm/test_node.mjs build-wasm
```

Use the [ISA audit](code_math.md#6-how-can-i-check-a-build) on each native compiler and optimization level. Source-level intrinsics alone cannot establish spill counts. The [latency study](BENCHMARKS.md) covers three of the six bit-FEC targets.

> [!TIP]
> Readers familiar with the per-TU kernel tables and byte-shuffle algebra above can jump straight to [`code_math.md`](code_math.md) or [`BENCHMARKS.md`](BENCHMARKS.md); the sections below walk through companion SIMD kernels with small worked examples.

## Companion kernels

The following examples use `libbobcat_soft_decision`. Here the context selects the implementation and a compiled plan retains it.

A receiver hands Bobcat two readings, `+6, −2`. The next trellis step can emit four different pairs. What does each choice cost?

| Emitted bits | Disagreements | Added cost |
| --- | --- | ---: |
| `00` | Second bit | 2 |
| `01` | None | 0 |
| `10` | Both bits | 8 |
| `11` | First bit | 6 |

There can be **256 states**, yet every branch at this step uses one of those four numbers. Compute `[2, 0, 8, 6]` once. A vector instruction can then pick the cost for many branches at the same time.

**What can the lanes of a vector do independently?** Sometimes each lane follows a different path through one message. Sometimes it corrects the same byte position in a different message.

[Scalar algorithms](codec_details.md) · [Equations](math.md) · [Kernel and memory reference](code_math.md) · [Measurements](BENCHMARKS.md)

## 1. What fits in a register?

SIMD means **single instruction, multiple data**. An instruction can add two vectors lane by lane.

Four 32-bit lanes take the same space as sixteen byte lanes. Wider numbers leave room for a larger score, at the cost of fewer simultaneous additions.

| Backend | Register bits | Bytes | 16-bit lanes | 32-bit lanes |
| --- | ---: | ---: | ---: | ---: |
| SSSE3, ARM NEON, WebAssembly SIMD128 | 128 | 16 | 8 | 4 |
| AVX2 with or without GFNI | 256 | 32 | 16 | 8 |
| AVX-512 with or without GFNI | 512 | 64 | 32 | 16 |

These are capacities. For a short tail the kernel can use a smaller register, a mask or a scalar loop.

A 64-lane decoder may need several instructions even for one multiply. The ISA name alone says little about the speed of a complete call.

| Independent operations | Example | What must wait? |
| --- | --- | --- |
| Adjacent observations | Normalize LLRs or combine camera frames | A reduction such as maximum magnitude |
| States in one trellis column | Viterbi and WAVA | The next time step |
| Words at one symbol position | A batch of 64 RS words | The next syndrome update |
| Alternatives for one word | Golay, Chase or ordered statistics decoding | Selection and verification |
| Neighbors of a check | LDPC min-sum | The next check that uses the new total |
| Independent lines | Product codes | Changing from rows to columns |

## 2. How does one trellis step run?

For readings `a, b` the cost of `00` is `z = max(−a, 0) + max(−b, 0)`. Choosing one in either position adds its signed reading. That gives the four costs in order.

```text
00     01       10       11
z      z + b    z + a    z + a + b
2      0        8        6
```

[The NEON kernel](src/soft_decision/viterbi/viterbi_kernels_neon_v80.cpp) loads four unpunctured pairs with `vld2_s16`. It separates the first readings from the second, widens each to 32 bits, builds four vectors and stores them interleaved. Each step now has four adjacent costs.

The [engine](src/soft_decision/viterbi/engine.cpp) handles puncturing by walking the keep mask.

### How do two paths compete?

An **add–compare–select** (ACS) operation adds each branch cost to its predecessor metric, compares the totals and retains the cheaper one. Each new state has two possible predecessors.

With eight states, new states 0 and 1 both come from 0 or 4. States 2 and 3 come from 1 or 5.

Consider four destinations of a K = 4 encoder with masks `0x0f` and `0x0d`. The previous metrics are 1, 4, 5 and 0 for states 0, 1, 4 and 5.

| Destination | 0 | 1 | 2 | 3 |
| --- | ---: | ---: | ---: | ---: |
| Low predecessor | 0 | 0 | 1 | 1 |
| High predecessor | 4 | 4 | 5 | 5 |
| Low branch | `00` | `11` | `10` | `01` |
| High branch | `11` | `00` | `01` | `10` |
| Low total | 1 + 2 | 1 + 6 | 4 + 8 | 4 + 0 |
| High total | 5 + 6 | 5 + 2 | 0 + 0 | 0 + 8 |
| Minimum | **3** | **7** | **0** | **4** |

Destination 1 has a tie. Choosing a reproducible predecessor makes traceback deterministic.

The tie can still matter to verification. The forward pass stores survivor choices and tie information, and a list decoder also needs the cost differences to recover alternatives.

[The WebAssembly implementation](src/soft_decision/viterbi/viterbi_kernels_wasm_simd128.inl) duplicates predecessor pairs with `i32x4.shuffle` and selects costs with `i8x16.swizzle`. Two four-lane groups handle eight destinations.

A smaller line trellis can take a different route. Its Miller fast path requires a single survivor, and the general line path calls the scalar recurrence.

### When can Bobcat use fewer bits?

Subtracting the same number from every reachable metric preserves the winning branch and every tie. A decoder can periodically subtract the minimum and remember the offset.

It can also divide all branch costs by an exact common factor. A rounded division could create a tie.

For example, in a K = 9 shift register, any state can be reached from any other in eight steps. If the largest branch cost is `B`, a path starting from the best metric can reach any destination for at most `8B` extra cost. Four more steps before normalization need up to `12B`.

| [AVX-512 operation](src/soft_decision/viterbi/avx512_common.hpp) | Condition on largest branch cost | Representation |
| --- | --- | --- |
| K = 7 forward ACS, no list deltas | At most 6,550 | 64 unsigned 16-bit metrics in two registers |
| K = 9 circular WAVA | At most 20 | 256 unsigned bytes in four registers |
| K = 9 circular WAVA | 21–5,400 | 256 unsigned 16-bit metrics in eight registers |
| K = 9 circular WAVA | Above 5,400 | 32-bit metrics |

The K = 7 path needs six steps of spread plus four between normalizations. 10 × 6,550 = 65,500, leaving `0xffff` for infinity.

[AVX2](src/soft_decision/viterbi/avx2_common.hpp) can use **signed** 16-bit circular metrics for 256 states through 2,700. Here 12 × 2,700 = 32,400.

<details>
<summary>Why do 16 and 5,000 also appear in the source?</summary>

The trellis engine uses 16 and 5,000 as targets when deciding whether to search for a common divisor. The AVX-512 circular kernel chooses its lane width from the resulting costs, using 20 and 5,400. The separate K = 9 single-source forward check uses 16 and 5,000 for its own narrow paths.

The HF control decoder has [a separate 64-step kernel](src/soft_decision/vara_hf/kernels.hpp). Its packed paths also check the incoming metric range. The constants for one entry point do not describe all WAVA calls.

</details>

### Can a four-pass search finish after two?

Yes. The narrow AVX-512 circular kernels compare the normalized end metrics of the first two passes.

If every state matches, repeating the same inputs gives the same survivors. The caller can reuse the second pass for the remaining logical passes.

The [HF control path](src/soft_decision/vara_hf/engine.cpp) compares the unpacked vectors up to a common offset. Both paths still test that a proposed message closes the circle and evaluate evidence on the original Q8 readings. [The trellis chapter](docs/math/04-viterbi-wava-and-mlse.md) explains what an open or tied path can prove.

## 3. How can one register hold 64 Reed–Solomon words?

It holds **one byte from each word**. Start with three short words in the caller's buffer and look at the first four positions.

```text
Caller order                     Working order

A0 A1 A2 A3 …                    A0 B0 C0 …
B0 B1 B2 B3 …       →            A1 B1 C1 …
C0 C1 C2 C3 …                    A2 B2 C2 …
                                 A3 B3 C3 …
```

In the right-hand layout the next symbol from every word is adjacent in memory. Updating a syndrome means multiplying all the lanes by the same field element and XORing in one row.

One 512-bit load covers a row of 64 words. AVX2 needs two 256-bit loads. A 128-bit backend needs four.

[The RS engine](src/soft_decision/rs1b/engine.cpp) works in tiles of up to 64 words. It handles a lone word separately.

Its transpose uses 8 × 8 byte tiles for the interior and handles the edges separately. It translates between the wire and working fields as a separate operation.

<details>
<summary>What does the transpose buy in the cache?</summary>

Assume 64-byte cache lines and 64 tightly packed RS(155,125) words. Byte 10 of each word sits at offsets 10, 165, 320 and so on. Reading that column touches **64 different lines**.

The [working array](src/soft_decision/rs1b/kernels.hpp) `rx_T[256][64]` starts on a 64-byte boundary. Row 10 holds the same 64 bytes in **one line**. For this code, the 155 rows of received data occupy 9,920 bytes of the 16 KiB array.

The transpose itself costs reads and writes. Its benefit comes from reusing contiguous rows during the field operations. A cache line touched more than once can still be resident, so these counts alone predict neither misses nor runtime.

</details>

### Why does the field matter?

In the [RS(5,3) example](codec_details.md#4-how-do-you-correct-a-whole-byte), doubling `80` in hex gives `1d`. Hardware byte multiplication with GFNI uses polynomial `0x11b`. Doubling the same byte there gives `1b`.

Directly feeding wire bytes to that instruction would give the wrong parity.

Bobcat changes coordinates. For QR's `0x11d` field the wire element `02` maps to `03` in the working field.

Map the data and coefficients, perform arithmetic, then map the answer back. [The field table](docs/math/02-rs1b-and-qr-headers.md) gives all four transforms, including CCSDS dual basis.

| Kernel | How it multiplies or changes coordinates |
| --- | --- |
| [AVX2 with GFNI](src/soft_decision/rs1b/rs1b_kernels_avx2_gfni.cpp) and [AVX-512 with GFNI](src/soft_decision/rs1b/rs1b_kernels_avx512_gfni.cpp) | `VGF2P8AFFINEQB` applies a binary matrix to each byte. `VGF2P8MULB` multiplies bytes. `VGF2P8AFFINEINVQB` with an identity matrix inverts them. |
| [SSSE3](src/soft_decision/rs1b/rs1b_kernels_ssse3.cpp), [AVX2](src/soft_decision/rs1b/rs1b_kernels_avx2.cpp) and [AVX-512](src/soft_decision/rs1b/rs1b_kernels_avx512.cpp) | Shuffle low and high nibbles for a fixed multiplier. Use a [pair of GF(16) elements](src/soft_decision/rs1b/tower16_11b.hpp) for variable products and inverses. |
| [ARMv8 NEON](src/soft_decision/rs1b/rs1b_kernels_neon_v80.cpp) | Use nibble lookups for fixed multipliers. Widen polynomial byte products, combine them, then reduce. |
| [WebAssembly SIMD128](src/soft_decision/rs1b/rs1b_kernels_wasm_simd128.inl) | Swizzle bytes from two 16-entry tables for a fixed multiplier. Use the GF(16) representation for variable products. |

The GFNI field operations above are table-free once the matrix is loaded. The rest of RS still uses precomputed coefficients and lookup tables.

<details>
<summary>Why do two 16-entry tables suffice?</summary>

A fixed multiplier is linear over bits. For any byte such as `b6`, split it into `b0 ⊕ 06`. Then `c · b6 = c · b0 ⊕ c · 06`.

One table holds all sixteen high parts and the other holds all sixteen low parts.

An AVX2 byte shuffle looks within each 128-bit half. Duplicating each table in both halves lets 32 bytes use it in parallel. The same decomposition works for a linear basis map.

</details>

<details>
<summary>Why can ARM delay reduction?</summary>

`vmull_p8` and `vmull_high_p8` multiply two sets of eight polynomial bytes to produce 16-bit products. These byte operations are available on baseline NEON. They do not need the optional 64-bit polynomial multiply extension.

If a product has low byte `l` and high byte `h`, reduce it as `l ⊕ h · 1b` in the working field. Because reduction distributes over XOR, the kernel can combine several unreduced products first. The short-parity syndrome loop folds four Horner steps this way.

</details>

### When is a different layout better?

**One word.** Put different polynomial coefficients in adjacent lanes.

With up to 32 parity bytes, the inversion-free Berlekamp–Massey update has 32 evaluator bytes and up to 17 locator bytes. Its active 49 bytes fit in one AVX-512 register. A longer recurrence uses a different layout.

**One noisy word.** In a soft decode the lanes can represent 64 hypotheses about the same received word.

A trial may erase a byte or change a weak bit. The shared solver accepts modified syndromes, so the receiver can update the affected terms instead of rereading an entire word for every trial.

**Long batches.** A polynomial evaluated at many field points has shared arithmetic.

The [batch engine](src/soft_decision/rs1b/kernels/engine_common.inl) can use a [Cantor-basis additive transform](src/soft_decision/rs1b/cantor11b.hpp) for syndromes or locator roots. The setup pays off at different sizes for the two operations. The [implementation reference](code_math.md) lists the switch conditions.

## 4. How do you score many bits without losing precision?

Take four Q3 readings `+8, −3, 0, −5` and a candidate `0100`. The following rows show the unit-gain conversion and the values kept by a disagreement mask.

```text
Position             0      1      2      3
Q8 reading         256    −96      0   −160
Candidate bit        0      1      0      0
Cost retained        0      0      0    160
```

[AVX-512 scoring](src/soft_decision/verify/kernels/avx512.inl) loads 32 signed halfwords. It reverses the bits within four packed candidate bytes to put the first transmitted bit in mask bit zero.

Two sign comparisons pick out disagreements. The mask keeps those magnitudes and zeros the rest.

The kernel widens partial sums to 32 and then 64 bits. The bit mask has one bit per observation, while each real score needs far more room. A zero reading costs zero whichever bit the decoder chose.

The same separation helps camera stacking. [The accumulator](src/soft_decision/verify/kernels/avx512_common.hpp) widens signed bytes, applies confidence weights, skips masked glare and saturates the stored result.

Finalization first finds a **single** maximum magnitude for the frame. Scaling every vector independently would distort relative confidence.

### When is bit slicing useful?

Consider four candidate bytes. If just the third bit matters, a **bit slice** collects that bit from all four candidates.

A single XOR can update many binary decisions. For example, the [LDPC rescue code](src/soft_decision/ldpc/engine.cpp) can reconstruct many repeat-accumulate candidates in parallel using bits of the same integer.

Weighted scores need a different layout. In [standalone OSD](src/soft_decision/osd/kernels.hpp), `byte_T[b][p]` holds parity byte `b` of proposal `p`.

A vector sees the same parity positions in up to 64 proposals. Its lookup tables hold **costs** for four-bit patterns.

Suppose four bit magnitudes are 8, 4, 2 and 1. A disagreement pattern `1010` costs 10. There are only sixteen possible sums.

The kernel builds them once per group of four readings, looks up many candidates in parallel and adds each candidate's pivot cost. Larger values are split across multiple byte tables before accumulation.

The [four-bit scalar example](codec_details.md#5-which-bits-can-determine-an-entire-word) explains how the proposals are chosen. The vector scorer changes how many can be evaluated at once.

## 5. What if neighboring calculations depend on each other?

### Sparse LDPC rows

The [three-bit example](codec_details.md#7-can-checks-help-each-other) needs the smallest magnitude among everyone **except** the receiving bit. For eight lanes there is a useful shortcut. Lane zero can compare its neighbor, the minimum of lanes 2 and 3, and the minimum of lanes 4 through 7.

```text
Lane 0 needs     [1]    [2 3]    [4 5 6 7]
Lane 3 needs     [2]    [0 1]    [4 5 6 7]
Lane 6 needs     [7]    [4 5]    [0 1 2 3]
```

[The AVX2 kernel](src/soft_decision/ldpc/avx2_common.inl) does these shuffles and minima together. For six or seven neighbors it uses eight **16-bit** lanes in a 128-bit register.

An inactive lane contributes a positive sign and a magnitude too large to win. Equal minima still give the right result.

An entire sweep cannot freely reorder these rows. The next row needs the updated total.

The kernel stores a signed byte per edge and a signed 16-bit total per variable. It clips only the copy used in the minimum calculation.

### Cyclic checks and square codes

In [HF combining](src/soft_decision/vara_hf/engine.cpp) the checks have a regular cyclic structure. For a lift of 32, the same pattern of neighbors repeats 32 times with shifted indices.

The engine rotates three input blocks into adjacent scratch rows. The kernel sees three straight runs instead of loads that wrap around halfway through the vector.

In [product codes](src/soft_decision/tpc/engine.cpp), a row is contiguous but a column has a stride of 128 or 256 samples. Bobcat transposes the matrix so the same line kernel can handle both. It transposes packed hard bits separately from the 16-bit reliability arrays.

<details>
<summary>How big is the working set?</summary>

At 256 × 256, the packed square is 8 KiB. A single array of signed 16-bit readings takes 128 KiB. Five channel and feedback arrays take 640 KiB before counting the original Q8 readings or candidate storage.

Once the iterations finish, the engine can rewind that part of the caller's arena and use it for the more expensive rival bound. A 64-bit weight per position takes 512 KiB. The public scratch requirement remains 1 MiB.

</details>

### What about small blocks?

For M17 the three groups of eight positions give three sets of 64 correlation scores. Many of the 512 Turyn triples reuse the same scores.

A Walsh transform computes sums and differences in parallel. The kernel selects the best triple and finds a distinct runner-up.

[The AVX-512 entry](src/soft_decision/golay/golay_kernels_avx512.cpp) tests all 24 absolute Q8 readings before using its narrow search. If any exceeds 170, it uses wider arithmetic.

Even on that backend the runner-up uses a 256-bit implementation. The best width depends on the operation.

For many possible alignments, [the batch decoder](src/soft_decision/golay/api.cpp) reuses one buffer of at most 256 looks. For M17 that buffer holds 256 × 24 × 2 = **12 KiB** of normalized samples. Saving the leading look separately lets it overwrite the buffer with the next group.

## 6. How does Bobcat choose the instructions?

Initialize a companion context with `BOBCAT_ISA_AUTO` and read `ctx.active_isa`. Use `bobcat_sd_isa_name((bobcat_isa_t)ctx.active_isa)` for a display name.

An explicit unavailable selector gives `BOBCAT_ERR_UNSUPPORTED_ISA`. Do not change fields in an initialized context.

- **x86-64** [dispatch](src/soft_decision/core/dispatch.cpp) tests CPU features with CPUID and OS register support with XGETBV. The preference order is AVX512_GFNI, AVX512, AVX2_GFNI, AVX2, SSSE3, Scalar. The AVX-512 paths require F, BW and VL, with a separate feature bit for GFNI.
- **ARM64** exposes a single NEON selector. Bobcat checks Linux or Android hardware capabilities, Apple system queries or Windows processor features. Some operations can use polynomial multiplication, dot products or three-input XOR beyond the ARMv8-A Advanced SIMD baseline.
- **WebAssembly** engines check SIMD128 support when loading a module. For a runtime without SIMD, build a separate module with `-DBOBCAT_WASM_SIMD128=OFF`. Choosing Scalar inside a module cannot change the instructions its loader must validate.

### What keeps an unsupported instruction out of the caller?

[The build rules](cmake/BobcatISA.cmake) compile the baseline and the ISA-specific functions in separate translation units. Dispatch passes pointers and ordinary integer data. The baseline caller can pick a function before executing any of its vector instructions.

A global `-march=native` would make this boundary unreliable. Keep target flags local to the appropriate objects. The [implementation reference](code_math.md) lists the target flags, the nine function tables and the binary checks.

## 7. Does a wider register always win?

On FT8 the fastest column here is AVX2. The [benchmark harness](bench/bench_bobcat.cpp) calls the public decoders with identical inputs across each row. The [x86 scaling run](results/isa_scaling.csv) reports median nanoseconds per job.

| Operation | Scalar | AVX2 | AVX2 + GFNI | AVX-512 | AVX-512 + GFNI |
| --- | ---: | ---: | ---: | ---: | ---: |
| RS(44,28), eight errors, per word in a batch of 64 | 2,351.72 | 116.85 | 38.79 | 57.76 | **23.22** |
| K = 9 tail biting, 64 input bits | 103,314.03 | 8,905.19 | 8,846.69 | **2,507.80** | 2,521.24 |
| FT8 BP, up to 25 sweeps | 2,801.66 | **1,376.47** | 1,405.36 | 1,447.53 | 1,488.71 |

GFNI helps most visibly here when byte-field arithmetic dominates. A short sparse check has fewer neighbors than a wide register has lanes. Extra width may leave the same gathers, shuffles and reductions to do.

These measurements do not rank ARM or WebAssembly backends. Auto follows a feature order and runs no timing experiment. For a latency-sensitive receiver, compare the supported selectors on the actual frame size, batch size, error pattern and verification policy.

[Benchmark conditions and limits](BENCHMARKS.md) · [Companion API](docs/SOFT_DECISION.md) · [Scalar guide](codec_details.md) · [Math overview](math.md)
