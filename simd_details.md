# Bobcat 2.0.0 · SIMD implementation

[Engine selection](docs/DISPATCH_TABLE.md) · [Core memory](code_math.md) · [Function tables](math_details.md#6-where-is-each-operation-implemented) · [Worked examples](codec_details.md) · [Mathematics](math.md)

A vector lane can represent one observation, one state, one lane of a cyclic lift or an independent frame. The wire always comes from the [dimension selector](src/fec/detail/fec_wire_v2.hpp). Runtime dispatch chooses which instructions implement that wire.

## Bit FEC kernels

[`api.cpp`](src/fec/api.cpp) intersects compiled tiers with CPU and operating-system support. [Each tier](src/fec/detail/fec_tu_body.inl) instantiates five function pointers for frame search, array box-plus, known-partner combining and the two glare filters. The nine standards tables contribute another 48, for **53 slots across ten tables**.

| Core tier | Byte / 16-bit / 32-bit lanes at full width | Selection and isolation |
| --- | --- | --- |
| [Scalar](src/fec/bobcat_fec_scalar.cpp) | 1 / 1 / 1 | Baseline integer operations |
| [SSSE3](src/fec/bobcat_fec_ssse3.cpp) | 16 / 8 / 4 | CPUID through SSSE3. No SSE4 or AVX requirement for this tier. |
| [AVX2](src/fec/bobcat_fec_avx2.cpp) | 32 / 16 / 8 | SSE4.2 chain, AVX, OSXSAVE, XCR0 mask `0x06` and AVX2 |
| [AVX-512 (F+BW+VL)](src/fec/bobcat_fec_avx512.cpp) | 64 / 32 / 16 | AVX2 checks, XCR0 mask `0xe6`, F, BW and VL. No VPOPCNTDQ requirement. |
| [ARMv8.0-A NEON (+simd+nocrypto)](src/fec/bobcat_fec_neon_v80.cpp) | 16 / 8 / 4 | Advanced SIMD. The hosted Linux check reads HWCAP ASIMD. |
| [WASM_SIMD128](src/fec/bobcat_fec_wasm_simd128.inl) | 16 / 8 / 4 | The module loader validates SIMD128. The freestanding SIMD build has zero imports. |

The two GFNI selectors in [`common.h`](include/bobcat/common.h) belong to the standards implementation. The core auto selector uses ordinary AVX-512 or AVX2 on such x86 machines. An explicit unsupported tier fails. Keep ISA flags on their own translation units. Core hot paths use caller scratch and bounded local storage with zero heap allocations.

### From samples to sign bits

On vector builds above the 256-bit cap, [`bf::select_scale`](src/fec/detail/fec_bf_rescale.inl) keeps separate signed maxima and minima. Negate the minimum only after widening. This makes the most negative 16-bit value safe to include in the peak. In profiles above 256 bits the vector conversion handles 32 samples at once on AVX-512, 16 on AVX2 and eight on the 128-bit tiers.

For a right shift of `r`, clip to `±(127 << r)` before adding `(1 << (r−1)) + (v >> 15)` and shifting arithmetically. The sign term subtracts one on negative lanes so both signs round halves away from zero. Greedy uses the original Q8 signs. [The exponent table](docs/math/08-general-bit-fec-and-list-search.md#likelihood-and-quantization) covers the all-zero frame and saturation.

For contiguous signed bytes, [`Channel::pack`](src/fec/detail/fec_channel.inl) extracts a 64-bit mask with AVX-512, a 32-bit mask with AVX2, or a 16-bit mask with SSSE3 or WASM SIMD128. NEON compares 64 bytes in four vectors, masks each eight-lane group with weights `1,2,4,8,16,32,64,128` and reduces by pairwise addition. The result is eight packed bytes, earliest sign in the low bit. A partial final byte starts at zero.

For unmasked SPC above 2048 bits, [`select_top_weak_q8`](src/fec/detail/fec_v2_spc.inl) narrows at most 2048 samples at once on vector builds. It adds each span’s starting index to its local keys before merging. When the heap’s largest magnitude is zero, later spans cannot win a tie.

At power-of-two lengths, the non-greedy plane packer can read Q8 signs directly. For `s < 8` the test is `x < 1 − 2^(7−s)`. For `s ≥ 8` it is `x < 0`. Thus at `s = 4` a reading of −8 sets the bit and −7 rounds to zero.

### What a lane represents

| Search | Independent work | How the results meet |
| --- | --- | --- |
| [Fast 2-State SPC](src/fec/detail/fec_v2_spc.inl) | Compare magnitudes and collect weak wire positions. For unmasked contiguous soft input at power-of-two lengths from 512, supported vector builds can pack planes directly outside greedy mode. | The key uses magnitude above the 16-bit wire index. Two parity lists merge by cost. |
| [1 · Fwht](src/fec/detail/fec_v2_fwht.inl) | One signed 32-bit sum per bin. For at least 16 bins AVX-512 starts with four in-register butterfly levels. Smaller AVX-512 transforms use the common loop. NEON and WASM start with two levels over four. | Larger butterflies join groups at doubling distances. With 4096 bins the high message bits select the pass. |
| [2 · Algebraic](src/fec/detail/fec_v2_alg.inl) | A short check column is a bit set. Elimination uses XOR on whole sets and a lookup per group of eight pivot decisions. | Bucket order and pivot dependencies are serial. The receiver sums the selected costs and materializes a message only for a list entry. |
| [3 · Trellis](src/fec/detail/fec_v2_trellis.inl) | A lane holds one unsigned byte path metric. AVX-512 uses 64 lanes, NEON and WASM use 16 in the explicit butterfly loops. | Zip the two survivor streams for the next tick. Record predecessor bits or replay between checkpoints. |
| [4 · Rates](src/fec/detail/fec_rate_decode.inl) | A lane holds a lifted check at a fixed row. A cyclic shift changes the source address. | Each updated variable must be visible to the next row touching it. |
| [4 · High](src/fec/detail/fec_high_rate.inl) | Lanes follow a layer’s cyclic positions. [Batched refinement](src/fec/detail/fec_high_rate_search.inl) can instead assign lanes to conditioned evaluations. | Re-encode and compare candidates using channel costs. The frame has one verifier budget. |

Register capacity is an upper bound. For example, [`fold_channel`](src/fec/detail/fec_v2_short.inl) widens 16, eight or four signed bytes into 32-bit lanes on AVX-512, AVX2 or NEON/WASM respectively in builds above 256. The transform itself has explicit vector butterflies on AVX-512, NEON and WASM. SSSE3 and AVX2 use the common butterfly loop.

### State order in the trellis

For `S = 2^v` states the forward butterfly reads `j` and `j+S/2`. The backward sweep reads even and odd successors `2j` and `2j+1`. The output label selects a byte from a 16-entry table, with a second table for the upper four legs when needed. The complementary label costs the total branch magnitude minus the first cost. Saturating add and unsigned minimum pick the survivor. Normalization subtracts a common minimum.

In [the 32 KiB dual-cut routine](src/fec/detail/fec_v2_dualcut.inl), one plane for memory 12 holds 4096 predecessor bits. The plane index is `(state >> 1) + (state & 1)·2048`. Three metric checkpoints let the decoder replay a small window of planes. Both cuts reuse the same arena.

### Byte rows and word rows

In [`BP<T>::row()`](src/fec/detail/fec_ldpc.inl), `L = width / sizeof(T)` on vector builds. A byte row on baseline NEON holds 16 checks. `vqsubq_s8` removes the old contribution and `vqaddq_s8` adds the new one. A lower bound of −127 protects the reserved shortened value −128. With shortening active the row saves that sentinel, contributes a strong positive value to the check, and restores the sentinel on writeback.

The row computes the XOR of signs and the three smallest magnitudes. Outgoing magnitudes exclude the destination and apply the [gap correction](docs/math/08-general-bit-fec-and-list-search.md#layered-messages). A saturated byte belief records its actual delta. The 16-bit path has eight lanes on NEON. A rolling column keeps two copies, so an unaligned load across a cyclic boundary still sees consecutive elements.

[Rates sweeps](src/fec/detail/fec_rate_sweeps.inl) include dedicated AVX-512 and NEON schedules. In 32 KiB, [packet reconstruction](code_math.md#low-memory-check-storage) can recover signs from packed bit planes or expand four-bit edge codes with a 16-entry table. High uses its own levels and can store the hub half-sums in wider lanes. For Q8 the [packed Rates path](code_math.md#low-memory-check-storage) can select residues after narrowing a column. The ordinary byte decoder also [reuses a work strip](src/fec/detail/fec_rate_sweeps.inl) for full half-rate frames with `n ≥ 32768`, `z ≥ 64`, exponent 4, no mask and no repeats.

### Channel helpers

The [array kernels](src/fec/detail/fec_layer2_kernels.inl) implement the same integer box-plus reduction as the scalar helper. The 128-bit lookup uses six threshold rows. The known-partner combiner needs a frame-wide maximum before rescaling. The 224-symbol filter uses a sorting network for order statistics and handles shorter complete quads by cyclic extension.

## WebAssembly builds

The [freestanding builder](scripts/build_freestanding.sh) compiles the API separately from the SIMD implementation and links [local memory routines](src/fec/detail/fec_wasm_memory.inl). It accepts `BOBCAT_MAX_BLOCK` values 256, 2048 and 65536. The full build and [probe](tests/fec/freestanding_probe.js) run as follows.

```sh
BOBCAT_MAX_BLOCK=65536 bash scripts/build_freestanding.sh build-wasm simd128
node tests/fec/freestanding_probe.js build-wasm/bobcat.wasm simd128 1111
```

The probe requires **0 imports** and the [26 function exports](abi/exports.txt). It checks ABI, ISA, alignment, round trips and guards. A separate scalar module can run on a host without SIMD128.

### Checking the machine code

The [ISA audit](scripts/audit_isa.py) inspects objects and linked symbols. The hot-loop requirement is **0 ZMM/Q spills**. Check the corresponding x86 and AArch64 binaries separately. The baseline NEON tier excludes cryptographic extensions, 64-bit polynomial multiply, dot product, I8MM, BF16 and SVE. The [build checks](code_math.md#how-can-i-check-a-build) also cover hidden internals and disabled exceptions, RTTI and LTO.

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

Consider four destinations of a K = 4 encoder with masks `0x0f` and `0x0d`. The incoming metrics are 1, 4, 5 and 0 for states 0, 1, 4 and 5.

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

The [working array](src/soft_decision/rs1b/kernels.hpp) `rx_T[256][64]` starts on a 64-byte boundary. Row 10 holds the 64 symbols at offset 10 in **one line**, after [conversion to the working basis](src/soft_decision/rs1b/engine.cpp#L424) modulo `0x11b`. For this code, the 155 rows of received data occupy 9,920 bytes of the 16 KiB array.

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

The [batch engine](src/soft_decision/rs1b/kernels/engine_common.inl) can use a [Cantor-basis additive transform](src/soft_decision/rs1b/cantor11b.hpp) for syndromes or locator roots. The setup pays off at different sizes for the two operations. The [layout reference](#reedsolomon) lists the switch conditions.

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

A global `-march=native` would make this boundary unreliable. Keep target flags local to the appropriate objects. See the [function tables](math_details.md#6-where-is-each-operation-implemented) and [binary checks](code_math.md#how-can-i-check-a-build).

[Benchmark conditions](BENCHMARKS.md) · [Companion API](docs/SOFT_DECISION.md) · [Scalar examples](codec_details.md) · [Math overview](math.md)

## 7. Which instructions are allowed?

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

**ARM64.** The core uses `-march=armv8-a+nosimd+nocrypto -mgeneral-regs-only`. Advanced SIMD enables the base NEON functions. On Linux AArch64, [`BOBCAT_SVE2=ON`](CMakeLists.txt#L503) adds an object to `libbobcat` only. The standards library uses its own [NEON dispatch](src/soft_decision/core/dispatch.cpp).

The next implementation requires both AES and PMULL support. The next also requires DotProd and the highest also requires SHA3.

Each subsystem selects from the implementations it builds. Baseline polynomial **byte** multiplication works without the 64-bit PMULL extension.

**WebAssembly.** The core uses `-mno-simd128`. Building SIMD functions makes SIMD128 a requirement for loading the module.

`BOBCAT_WASM_SIMD128=OFF` gives a scalar module. `BOBCAT_WASM_RELAXED_SIMD` is a separate opt-in build option.

</details>

## 8. Which layout does each kernel expect?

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

Expanding the last line gives `ad ⊕ bc ⊕ bd`, exactly the coefficient after reducing `u²`. The tables include coordinate transforms and four-bit logarithms. [The field example](#why-does-the-field-matter) covers direct GFNI arithmetic and NEON byte products.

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
