# Bobcat 1.0.0 code manifest

## C99 interfaces

[Bit-FEC](include/bobcat/bobcat.h) has 23 entries under `BOBCAT_1.0`. The optional [standards library](include/bobcat/soft_decision.h) has 67 under `BOBCAT_SOFT_DECISION_1.0`. The [Bit-FEC inventory](abi/exports.txt) and [standards inventory](abi/soft_decision_exports.txt) list every linker name. Both libraries use the [common types](include/bobcat/common.h). Applications can link both archives into a single C99 or C++20 executable.

The default build accepts every integer pair with `1 <= k <= n <= 65536`. Pack messages and codewords least significant bit first. A positive Q4 observation favors zero, a negative observation favors one and zero denotes an erasure. The decoder treats −128 and −127 identically. Identity, repetition and single parity have specialized paths.

### Storage and verification

The caller owns plan storage and decode scratch. Both require `BOBCAT_WORKSPACE_ALIGN` alignment. Use `bobcat_scratch_bytes` for a particular call or the following limits for fixed arrays.

| Mode | Macro | Bytes |
| --- | --- | ---: |
| Greedy | `BOBCAT_SCRATCH_MAX_GREEDY_BYTES` | 8,192 |
| Low memory | `BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES` | 32,768 |
| Default | `BOBCAT_SCRATCH_MAX_DEFAULT_BYTES` | 524,288 |

A verifier accepts a whole message. The decoder checks pinned bits before calling it, suppresses duplicate proposals, and commits the output only after acceptance. Rejected frames leave the output untouched. Unverified decoding requires explicit opt-in except for uncoded identity. The maximum verification budget is 64 proposals per frame. See the [entry points](src/fec/api.cpp) and [candidate admission logic](src/fec/detail/fec_unified.inl).

### Wire identity and reusable plans

1. Check `bobcat_params_valid`. Invalid or disabled shapes return zero from both `bobcat_wire_fingerprint` and `bobcat_plan_bytes`. The fingerprint identifies the wire format and provides no authentication.
2. Reserve the returned plan size and call `bobcat_fec_plan_init(n, k, storage, bytes)`. Bit-FEC-only callers can also spell this `bobcat_plan_init`. The standards library owns the linker symbol `bobcat_plan_init` with a different signature. Use the explicit Bit-FEC name in translation units that include both headers.
3. Pass the initialized storage to `bobcat_encode_with_plan` or `bobcat_decode_soft_with_plan`. Keep its contents immutable and disjoint from writable arguments. Concurrent readers each provide separate scratch and outputs. Treat the plan as local to the build that initialized it.

The [plan implementation](src/fec/detail/fec_encoder.inl) caches generator or schedule data. The [plan tests](tests/fec/test_fec_plans.cpp) cover alignment, capacity, corruption of the header, concurrent access, disabled regimes, wire vectors, erasure completion and single-attempt verification. The [downstream regressions](tests/fec/test_fec_downstream_regressions.cpp) replay AirGap noise and Caracal camera occlusions, compare candidate sequences and diagnostics, and exercise rejection, scratch reuse and shared plans.

## Coding regimes

Link `bobcat::bobcat` for Bit FEC. Each regime switch below defaults to `ON`. [`bobcat_params_valid`](src/fec/api.cpp) checks the length cap and the regime switch even for boundary shapes. At valid lengths, `k = n` copies the message, `k = 1` repeats its bit and `k = n − 1` adds a single parity check. For single parity the [public decoder](src/fec/api.cpp) uses the short search through 32 bits and Wagner search above 32. The Wagner decoder can use the [bit-plane shortcut](simd_details.md#bit-fec-kernels) for its first proposal on unmasked, non-greedy soft input at power-of-two lengths of 4,096 or more.

| Wire length and message size in bits | CMake switch | Code and search |
| --- | --- | --- |
| 1–96 | `BOBCAT_ENABLE_REGIME_SHORT` | [Algebraic eBCH synthesis](src/fec/fec_short_wire.hpp) without a table of per-shape generators, plus small special constructions. [Exact ML](src/fec/detail/fec_short32_ml.inl), [ordered statistics and order-four Box-and-Match](src/fec/detail/fec_ebch_bma.inl) depend on the number of free bits. |
| 97–640 | `BOBCAT_ENABLE_REGIME_TBCC` | [Tail-biting convolutional code](src/fec/detail/fec_tbcc_wire.hpp) with memory 7, 9, 10, 11 or 12 and [bidirectional wrap-around Viterbi list search or reliability-ordered OSD on high-rate parity-list shapes](src/fec/detail/fec_tbcc.inl) |
| 641–2,048 with `k ≤ 256` and `3k ≤ n` | `BOBCAT_ENABLE_REGIME_TBCC` | [Memory-12 extended trellis](src/fec/detail/fec_tbcc_long_wire.hpp) with four or eight outputs per step and [circular search](src/fec/detail/fec_tbcc_long.inl) |
| Other 641–2,048 | `BOBCAT_ENABLE_REGIME_LDPC` | [Mid-block graphs and short parity](src/fec/detail/fec_block_wire.hpp), including [lift 64 at 2,048/1,024](src/fec/detail/fec_half_z64.inl), or the general routes below |
| 2,049–65,536 with `2 ≤ k ≤ 160` and `10k < n` | `BOBCAT_ENABLE_REGIME_LDPC` | [Folded linear code](src/fec/detail/fec_rate_wire.hpp) through 16 message bits, then a terminated memory-10 trellis with [folded observations](src/fec/detail/fec_rate_decode.inl) |
| Other 2,049–65,536 | `BOBCAT_ENABLE_REGIME_LDPC` | Short parity, high-rate algebraic or sparse checks, fixed or multi-rate lifted QC-LDPC, or systematic partitions |

### Block selection

Let `p = n − k`. Follow the [decoder](src/fec/detail/fec_unified.inl) and [encoder](src/fec/detail/fec_encoder.inl) after the boundary and trellis cases. The folded shapes above are disjoint from the fixed graphs and high-rate tests.

1. **Mid-block and fixed short parity.** The 2,048/1,024 wire has its own graph. The [nine short-parity profiles](src/fec/detail/thin/design.inc) use `p = 16, 32, 64` at 1,024 bits, `32, 64, 128` at 2,048 and `64, 128, 256` at 4,096. These profiles take precedence over the rate tests.
2. **Other lengths through 2,048.** The [lift-32 graph](src/fec/detail/low/graph.hpp) requires `k > 256` and either `3k ≤ n` or `k = 257 and n ≥ 768`. Next comes the high-rate graph for `floor(2n/3) ≤ k ≤ min(1792, ceil(9n/10))` and `p > 64`. Then the shortened half-rate family accepts `max(k, p) ≤ 1024` and `3k < 2n`. The 1,024/552 case has lift 35. Its [erasure solver](src/fec/detail/half/erasures.hpp) includes punctures and auxiliary positions.
3. **Native half rate.** The [nine-hub design](src/fec/detail/fec_ldpc_native_graphs.inl) (`p9_s16`) uses 64 information and 64 parity columns at lifts 128, 256 and 512 for exactly 16,384/8,192, 32,768/16,384 and 65,536/32,768.
4. **Very high rates.** [`ldpc::tight`](src/fec/detail/fec_ldpc_wire.hpp) tests `p < max(65, floor(n/8))` through 2,048 bits and `16p ≤ n + 7` above that. Within this route, [`high::algebraic`](src/fec/detail/fec_high_rate_wire.hpp) selects polynomial checks for `p ≤ 64` if `n ≤ 2048 and 16p > n + 7`. Otherwise it requires `p < 128` and either `p < 80` or `n > 64p + 32`. The remaining tight shapes use 16-layer high-rate QC-LDPC. For example, at 1,536/1,466 the 70 check bits satisfy `16p ≤ n + 7` and `p < 80`, so the algebraic route applies. For `n > 16384` and `65 ≤ p ≤ 127`, full-memory soft decoding without a known-bit mask can use [Forney GMD, Chase II and an ML certificate](docs/math/08-general-bit-fec-and-list-search.md#long-bch-words-with-short-parity). Verification still controls delivery.
5. **Other lifted graphs.** [`half_length`](src/fec/detail/fec_ldpc_wire.hpp) uses `n` for `k = floor(n/2)` through 8,192 bits. Nearby rates require `8k > 3n`, `16k ≤ 9n` and `2 max(k, p) ≤ 8192`. The [graph bank](src/fec/detail/fec_graphs.inl) includes five-hub, girth-eight graphs at 4,096/2,048 and 8,192/4,096. The [multi-rate selector](src/fec/detail/fec_rate_wire.hpp) uses base rates 1/8, 1/6, 1/4, 1/2, 5/8, 3/4, 5/6, 7/8 and 10/11, with lifts through 1,536. Residue classes can split the work for 32 KiB scratch. The [decoder](src/fec/detail/fec_rate_sweeps.inl) updates the lifted checks. If no graph fits, [partition decoding](src/fec/detail/fec_ldpc.inl) uses `bank[4]` with at most 2,048 bits per side of a stripe and assembles a complete message for verification.

For memory choices see the [scratch layouts](code_math.md#bit-fec-scratch-layout). The optional standards library builds by default. Set `BOBCAT_BUILD_SOFT_DECISION=OFF` to omit it. The following [CMake switches](CMakeLists.txt) default to `OFF`.

| Switch | Enables |
| --- | --- |
| `BOBCAT_SVE2` | Selected ARMv9 SVE2 operations on Linux AArch64 |
| `BOBCAT_WASM_RELAXED_SIMD` | WebAssembly Relaxed SIMD kernels |
| `BOBCAT_ENABLE_BATCH` | Batch operations |
| `BOBCAT_ENABLE_IR_HARQ` | Incremental redundancy |
| `BOBCAT_ENABLE_KVRS` | Outer Reed–Solomon coding |
| `BOBCAT_ENABLE_CUDA` | CUDA support |
| `BOBCAT_ENABLE_COMPANION_MODULES` | The three CPU companions together |

See the [module guide](docs/CUDA_AND_COMPANIONS.md) for dependencies. The [AirGap SIMD128 WebAssembly profile](simd_details.md#webassembly-builds) limits the trellis to 256 bits and omits the short and LDPC regimes. With Clang/LLD 20.1.8, Brotli quality 11 gives **38,746 bytes** at `-O3` or **32,495 bytes** at `-Oz`. Both modules have zero imports.

## Verification

The release build uses isolated scalar, SSSE3, AVX2, AVX-512F+BW+VL, ARMv8.0-A NEON and WebAssembly SIMD128 kernels. A scalar WebAssembly build exercises independent baseline dispatch. [ISA and export checks](scripts/audit_isa.py) inspect generated objects and final binaries. [Source checks](scripts/verify_perf_gates.py) validate the ABI inventories and production dispatch paths.

The [platform results](results/verified_platforms.csv) record median and p99 public decode times for 18 shapes using DEEP with 64 verifier calls on Zen 5, Grace and WebAssembly SIMD128. The [benchmark guide](BENCHMARKS.md#bit-fec-across-platforms) explains the channel settings. The [folded search results](results/folded_search.csv) compare 32 KiB and full memory on eight sets of 50,000 frames each. The two modes have identical loss counts and loss digests in each set. This comparison covers the folded trellis only.

[Optional SVE2 and WebAssembly Relaxed SIMD](simd_details.md#bit-fec-kernels) extend selected kernels. The [proof ledger](proofs/bobcat_bounds/README.md) describes the scope of the 95 public Lean theorems.
