# CUDA and optional decoders

The four module switches below default to `OFF`. They are independent of the optional [standards library](SOFT_DECISION.md), which builds by default. The core CPU targets and their wire formats
stay unchanged. Each library below has a C99 header named
`bobcat/<library>.h`. Use separate plans for concurrent calls.

| Option | Library | Function |
| --- | --- | --- |
| `BOBCAT_ENABLE_BATCH` | `bobcat_batch` | Decode 64 LDPC frames together |
| `BOBCAT_ENABLE_IR_HARQ` | `bobcat_ir_harq` | Send up to three additional parity rounds |
| `BOBCAT_ENABLE_KVRS` | `bobcat_kvrs` | Decode an outer Reed–Solomon word from symbol probabilities |
| `BOBCAT_ENABLE_CUDA` | `bobcat_cuda` | Batch encoding and verified decoding on a GPU |
| CUDA and KVRS | `bobcat_kvrs_cuda` | GPU soft decoding of 64/32 outer words |

## Building and linking

Enable individual CPU modules or use `BOBCAT_ENABLE_COMPANION_MODULES` to
build all three. That switch leaves CUDA off. For a native build including
the GPU use NVIDIA CUDA 12 or newer and select architectures your compiler
supports. For example, with CUDA 13.5 run

```sh
cmake -S . -B build-gpu -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_ENABLE_COMPANION_MODULES=ON -DBOBCAT_ENABLE_CUDA=ON \
  -DCMAKE_CUDA_ARCHITECTURES="89;90;103;120" \
  -DBOBCAT_CUDA_SANITIZER_TESTS=ON
cmake --build build-gpu
ctest --test-dir build-gpu -R 'bobcat_(batch|ir_harq|cuda|kvrs)' --output-on-failure
cmake --install build-gpu --prefix ./stage
```

The sanitizer option registers memcheck and racecheck tests. GPU tests
need a device. Request only the installed components you use. For example,
a CPU application can link these targets without CUDA discovery even from
an installation that includes GPU libraries.

```cmake
find_package(Bobcat REQUIRED COMPONENTS batch ir_harq kvrs)
target_link_libraries(client PRIVATE bobcat::bobcat_batch
    bobcat::bobcat_ir_harq bobcat::bobcat_kvrs)
```

For GPU use request `cuda` or `kvrs_cuda` and link `bobcat::bobcat_cuda`
or `bobcat::bobcat_kvrs_cuda`, respectively.

## Batch and GPU throughput

![Throughput for CPU Int4 batches and GPU PHI4, FAST4 and encode calls](charts/bobcat_companions.png)

The [benchmark notes](../BENCHMARKS.md#batch-and-gpu-throughput) identify the batch sizes, channel conditions and timed work. Use the [CSV](../results/bobcat_companions.csv) to compare block loss and throughput together.

## Choosing a decoder

- **CPU batches.** Plan creation requires `648 ≤ n ≤ BOBCAT_MAX_BLOCK`,
  `256 < k < n − 1` and a design signal-to-noise ratio from −15 to +15 dB.
  Unsupported graph profiles return `BOBCAT_ERR_UNSUPPORTED_PROFILE`. Pack each signed Q4 frame with `bobcat_batch_pack` using
  the same design signal-to-noise ratio as the decoder. Negative values use
  the reflected nibble. The CUDA packing is different. The workspace query
  counts the compact belief propagation arrays. Graph metadata, candidate
  staging and the optional DEEP retry workspace are separate. The plan
  selects 16, 32 or 64 lanes according to the CPU and memory budget. For
  repeated coordinates the compact pass uses the last sample. A retry
  uses all observations. A fully observed tile with zero syndrome skips iterative updates.
  The decoder checks the syndrome after each sweep, including the first.
  Every delivered message must pass the callback, including on this path.
- **Incremental redundancy.** Use byte-aligned `n` and `k` with `648 ≤ n ≤ 21840`,
  `256 < k < n − 1` and `k + 3n ≤ BOBCAT_MAX_BLOCK`. The minimum aligned
  mother has 2,208 bits, so this API requires the full build. Plan creation checks that each
  information bit is transmitted in RV0 and the mother is systematic. RV0 is the normal Bobcat codeword. RV1 through RV3 take
  every third parity bit from the wider code. Supply consecutive frames
  beginning with RV0. For later rounds a short decode first checks the entire
  RV0 word. On failure, the decoder tries the wider code with its received
  parity and the shared information bits. If needed, a further attempt
  adds evidence from RV0 parity checks to those bits. Missing columns
  start at zero reliability. The verifier sees each distinct proposal once
  per call. Recovery can take longer on a weak channel.
- **CUDA.** Keep the creation device current. Calls are synchronous.
  Plans support `97 ≤ n ≤ BOBCAT_MAX_BLOCK` and batches of up to 8,192 frames.
  For `k > 40`, `bobcat_cuda_decode_batch` checks Sip40 and returns sealed
  messages. For `1 ≤ k ≤ 40`, `bobcat_cuda_decode_short_batch` takes a
  callback. Packed modes require `cpu_retry = 0`.
  Use PHI for byte Q4 or PHI4 for packed input. FAST4 requires mapped
  pinned output. The [CUDA header](../companions/include/bobcat/bobcat_cuda.h) specifies the eight magnitude levels. Very long
  frames may require SM 90 or newer for thread block clusters. Creation
  fails if the device lacks the required shared memory or cluster support.
  A rejected frame leaves its message unchanged. Check each status byte.
  Requesting statistics records timing events on the original streams.
  The shortest supported frame is 97 bits. Use the core CPU decoder for
  shorter algebraic codes.
- **Outer code.** Koetter–Vardy decoding uses a sparse probability matrix
  with the most likely symbol first. The exact sum of the binary64 values
  in each row must be positive and at most one. The CPU version allocates temporary
  memory and requires a verifier. The CUDA version handles 64 symbols
  carrying 28 data bytes and a little-endian IEEE CRC-32, at cost 64.
  The GPU validates the input rows, assigns multiplicities in double
  precision, interpolates the word and checks its CRC. Invalid input
  anywhere in a batch leaves both output arrays unchanged.
  Both versions take host buffers. CRC detects accidental errors and does
  not authenticate a sender.

For binary audits that inspect printable strings, add
`-DCMAKE_CUDA_FLAGS=--no-compress` with NVIDIA nvcc. This keeps device
images inspectable at the cost of larger CUDA archives. It has no effect
on CPU libraries. The 16-bit soft decoder selects GFNI with AVX-512 at
runtime on supported x86 CPUs and uses NEON on little-endian AArch64.
