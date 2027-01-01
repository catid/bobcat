# Bobcat 1.0 code manifest

## C99 interfaces

[Bit-FEC](include/bobcat/bobcat.h) has 23 entries under `BOBCAT_1.0`. The [standards library](include/bobcat/soft_decision.h) has 67 under `BOBCAT_SOFT_DECISION_1.0`. The [Bit-FEC inventory](abi/exports.txt) and [standards inventory](abi/soft_decision_exports.txt) list every linker name. Both libraries use the [common types](include/bobcat/common.h). Applications can link both archives into a single C99 or C++20 executable.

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

Each CMake switch defaults to `ON`. Link the Bit-FEC static target `bobcat::bobcat_fec`. The optional standards library has its own switch, `BOBCAT_BUILD_SOFT_DECISION`.

| Length in bits | CMake switch | Construction and decoder |
| --- | --- | --- |
| 1–96 | `BOBCAT_ENABLE_REGIME_SHORT` | [Short generator construction](src/fec/fec_short_wire.hpp), [short maximum-likelihood decoding](src/fec/detail/fec_short32_ml.inl) and [algebraic decoding](src/fec/detail/fec_ebch_bma.inl) |
| 97–640 | `BOBCAT_ENABLE_REGIME_TBCC` | [Tail-biting convolutional wire](src/fec/detail/fec_tbcc_wire.hpp) and [bidirectional wrap-around Viterbi search](src/fec/detail/fec_tbcc.inl) |
| 641–2,048 with `k ≤ 256` and `3k ≤ n` | `BOBCAT_ENABLE_REGIME_TBCC` | [Extended wire](src/fec/detail/fec_tbcc_long_wire.hpp) and [tail-biting search](src/fec/detail/fec_tbcc_long.inl) |
| 641–2,048 with `k > 256` or `3k > n` | `BOBCAT_ENABLE_REGIME_LDPC` | [Rate selection](src/fec/detail/fec_block_wire.hpp), [low-rate lift-32 graphs](src/fec/detail/low/graph.hpp), [short-parity and sparse decoding](src/fec/detail/fec_block.inl) and [lift 64](src/fec/detail/fec_half_z64.inl) |
| 2,049–65,536 | `BOBCAT_ENABLE_REGIME_LDPC` | [Folded short and terminated-trellis codes](src/fec/detail/fec_rate_wire.hpp) (`2 ≤ k ≤ 160`), [quasi-cyclic graphs](src/fec/detail/fec_graphs.inl), [rate matching](src/fec/detail/fec_ldpc_wire.hpp) and [paired-perturbation belief propagation](src/fec/detail/fec_ldpc.inl) |

The short encoder builds its generator from polynomial parameters. The convolutional decoder checks the hard slice before preparing branch labels. In low memory, it tries a reliability-ordered linear solve before the trellis search. Standard traceback uses eight-tick checkpoints. When observations saturate the byte metric, the decoder rescales them and normalizes at four-tick intervals.

For shortened half-rate graphs, the [erasure solver](src/fec/detail/half/erasures.hpp) includes punctured and auxiliary positions. It stores one triangular system in scratch. At 1,024/552 the receiver can pass a unique solution to the verifier before applying iterative updates. At 4,096/3,840, 4,096/3,968 and 4,096/4,032 the [short-parity decoder](src/fec/detail/thin/decoder.hpp) shares workspace between grouped check updates, parallel hypotheses and the final projection table.

The LDPC graph bank includes five-hub girth-eight designs. Hub counts and circulant widths vary by rate. The accelerated profiles cover half-rate lengths through 8,192 bits plus quarter- and three-quarter-rate configurations at 3,072 and 4,096 bits. Additional lengths use systematic partitions with at most 2,048 information and 2,048 parity bits per partition. Rates with very few check bits use sparse systematic columns. From 2,049 through 4,096 bits, half-rate FAST and BALANCED resume a shared 16-bit primary search after the byte stage. At the two smallest profiles, BALANCED tries four paired perturbations. DEEP continues these branches and queues the additional candidates until all BALANCED proposals have been offered. The 32 KiB path uses the 16-bit primary through 2,112 bits, byte beliefs for larger lifts that fit and packed extrinsics when the byte workspace exceeds the limit. Verification sees only the assembled frame.

## Verification

The release build uses isolated scalar, SSSE3, AVX2, AVX-512, ARMv8-A NEON and WebAssembly SIMD128 kernels. A scalar WebAssembly build exercises independent baseline dispatch. [ISA and export checks](scripts/audit_isa.py) inspect generated objects and final binaries. [Source checks](scripts/verify_perf_gates.py) validate the ABI inventories and production dispatch paths.

The matched cross-platform test compares 4,831 ordered transcripts, including all 4,656 short dimensions. The table gives the signal level in dB at one percent frame loss. Each column uses a separate 25,000-frame panel with log-linear interpolation between two signal levels. For the 17 listed configurations, every message passed verification at 0 dB, with zero wrong deliveries in the signal tests and zero false opens in 850,000 noise trials.

| Bits | Effort | Panel A | Panel B |
| --- | --- | ---: | ---: |
| 2052/1026 | FAST | −1.86959 | −1.86808 |
| 2052/1026 | BALANCED | −1.90191 | −1.90407 |
| 2052/1026 | 32 KiB | −1.88465 | −1.89256 |
| 2560/1280 | FAST | −1.95544 | −1.96768 |
| 2560/1280 | BALANCED | −1.98048 | −1.99125 |
| 2560/1280 | 32 KiB | −1.84828 | −1.86120 |
| 3072/1536 | FAST | −2.01349 | −2.00994 |
| 3072/1536 | BALANCED | −2.03593 | −2.02692 |
| 3072/1536 | 32 KiB | −1.93940 | −1.93991 |
| 3584/1792 | FAST | −2.04482 | −2.03796 |
| 3584/1792 | BALANCED | −2.07137 | −2.06250 |
| 3584/1792 | 32 KiB | −1.96124 | −1.96333 |
| 4096/2048 | FAST | −2.07624 | −2.07632 |
| 4096/2048 | BALANCED | −2.11177 | −2.10861 |
| 4096/2048 | 32 KiB | −2.05597 | −2.05120 |
| 8192/4096 | FAST | −2.17364 | −2.17559 |
| 8192/4096 | BALANCED | −2.20685 | −2.21116 |

The 8,192/4,096 profile with 32 KiB uses the packed decoder. In a separate 25,000-frame test at 0 dB, it rejected 9,989 messages. Applications that need the sensitivity listed for this length should use the standard workspace. These measurements apply to the listed dimensions and effort settings.
