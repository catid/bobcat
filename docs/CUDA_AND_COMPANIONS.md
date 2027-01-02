# Batch decoding, CUDA and retransmissions in Bobcat 2.0.0

Start with the [single-frame API](USAGE.md) for low queueing delay. If many packets share dimensions, a batch plan can spread work across CPU lanes or GPU threads. If the receiver can request more parity, incremental redundancy lets it reuse what it already heard.

| Input or use case | CMake switch | Library and C99 header |
| --- | --- | --- |
| Exactly 64 frames, CPU | `BOBCAT_ENABLE_BATCH` | [bobcat_batch](../companions/include/bobcat/bobcat_batch.h) |
| Independent GPU frames | `BOBCAT_ENABLE_CUDA` | [bobcat_cuda](../companions/include/bobcat/bobcat_cuda.h) |
| Up to four transmissions | `BOBCAT_ENABLE_IR_HARQ` | [bobcat_ir_harq](../companions/include/bobcat/bobcat_ir_harq.h) |
| Outer Reed–Solomon symbol probabilities | `BOBCAT_ENABLE_KVRS` | [bobcat_kvrs](../companions/include/bobcat/bobcat_kvrs.h) |
| GPU outer RS(64,32) | Both CUDA and KVRS | [bobcat_kvrs_cuda](../companions/include/bobcat/bobcat_kvrs_cuda.h) |

All four switches default to off. `BOBCAT_ENABLE_COMPANION_MODULES=ON` enables the three CPU modules. These are separate from the optional [standards codecs](SOFT_DECISION.md).

## Build and link

For CPU only, omit the two CUDA settings. GPU builds require the CUDA toolkit (12 or newer). Choose architectures supported by your compiler and device. Here the target is SM 89.

```sh
cmake -S . -B build-batch -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_ENABLE_COMPANION_MODULES=ON \
  -DBOBCAT_ENABLE_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=89
cmake --build build-batch
ctest --test-dir build-batch -R 'bobcat_(batch|ir_harq|cuda|kvrs)' --output-on-failure
cmake --install build-batch --prefix ./stage
```

Enable `BOBCAT_CUDA_SANITIZER_TESTS` to register Compute Sanitizer memory and race checks. GPU tests require a device. The installed package discovers the toolkit for consumers requesting GPU components.

```cmake
find_package(Bobcat CONFIG REQUIRED COMPONENTS batch ir_harq kvrs)
target_link_libraries(receiver PRIVATE bobcat::bobcat_batch
    bobcat::bobcat_ir_harq bobcat::bobcat_kvrs)
```

GPU components are `cuda` and `kvrs_cuda`, with targets `bobcat::bobcat_cuda` and `bobcat::bobcat_kvrs_cuda`. Include headers as `<bobcat/bobcat_batch.h>` and so on. Create one plan per worker, check creation status and destroy successful plans after use. Keep GPU plans on their creation device.

## CPU batch in three steps

1. Call `bobcat_batch_create(&plan, n, k, design_db)`. Use `648 ≤ n ≤ 65,536`, `256 < k < n − 1`, a shape enabled by the core and a design Es/N₀ from −15 to +15 dB. Check for `BOBCAT_ERR_UNSUPPORTED_PROFILE`. The plan chooses a quantizer and SIMD grouping.
2. For each frame `i`, call `bobcat_batch_pack(plan, llr, packed + i * stride)` with `n` Q4 readings and `stride = (n + 1) / 2` bytes. Pack with the receiving plan. CPU and CUDA nibble encodings differ.
3. Call `bobcat_batch_decode(plan, packed, verify, ctx, retry, messages, accepted)`. Supply separate buffers for 64 packed frames, 64 output slots of `ceil(k/8)` bytes and 64 status bytes. The callback receives the candidate, `k`, zero-based frame number and context. Release with `bobcat_batch_destroy`.

A fully observed tile with zero syndrome skips iterative updates. The decoder checks the syndrome after every sweep, including the first. Every delivered message must pass the callback, even when the initial syndrome is zero.

`retry = 0` runs the batch decoder alone. With `retry = 1`, rejected frames can reach CPU DEEP. For repeated coordinates the batch pass uses the last reading and retry can use every observation. `bobcat_batch_scratch_bytes` counts the compact belief-propagation workspace. The plan also owns graph data, staging and retry resources.

| `accepted[i]` after a successful call | CPU batch | CUDA long-message batch |
| ---: | --- | --- |
| 0 | Slot unchanged | Slot unchanged |
| 1 | Batch verifier passed | GPU check passed |
| 2 | DEEP retry passed | CPU retry passed |

![CPU packing, decode throughput and the signal cost of disabling retry](charts/bobcat_batch_cpu_vs_competitors.png)

## CUDA frame layout

`bobcat_cuda_create(&plan, n, k, capacity)` takes `97 ≤ n ≤ 65,536`, `1 ≤ k ≤ n` and `1 ≤ capacity ≤ 8,192`. The device must also support the selected graph, shared memory and any required block clusters. A valid core shape can fail GPU plan creation. Use the CPU for shorter frames.

Calls are synchronous. Pass disjoint, tightly packed buffers for `1 ≤ batch ≤ capacity`. A return of 0 means the call succeeded, −1 indicates invalid arguments and −2 indicates a plan or runtime failure. Inspect individual status bytes before reading results.

| Call | Data contract |
| --- | --- |
| `bobcat_cuda_encode_batch` | `ceil(k/8)` bytes per message to `ceil(n/8)` bytes per wire word, low bit first. Seal messages separately if required. |
| `bobcat_cuda_decode_batch` | For `k > 40`, supply `bobcat_cuda_keys` and `bobcat_cuda_opts`. The checked output still contains the sealed `k` bits. |
| `bobcat_cuda_decode_short_batch` | For `1 ≤ k ≤ 40`, pass byte Q4 and a callback returning a positive integer to accept. It receives the message, bit count, frame index and context. |
| `bobcat_cuda_ring_sizes` | Query after a successful trellis list call with PHI, PHI4 or MIN4. Request 1 through the last batch size. Lengths describe the final attempted seam. |

For long messages seal each `k − 40` bit payload using `bobcat_sip40_seal` before encoding. Use the same MAC and whitening keys throughout the batch. Frame `i` has ID `keys.frame_id + i` modulo 2³². Open accepted slots with `bobcat_sip40_open` and the matching ID.

### Pick a method

For `bobcat_cuda_decode_batch`, set `iterations` to 1–512. Start with PHI for byte input. To save transfer bandwidth use PHI4. Try FAST4 on strong links and compare rejection rates at the **same** signal level.

| `BOBCAT_CUDA_` method | Input and constraints |
| --- | --- |
| `H1`, `H2`, `H3` | Byte Q4. H1 uses wrap-around Viterbi for trellises. H2 requires a non-trellis plan. |
| `MAPPED`, `MANAGED` | Allocate input, message and status buffers with `cudaHostAllocMapped` via `cudaHostAlloc` or with `cudaMallocManaged` respectively. |
| `DEEP`, `FAST` | DEEP requires one non-trellis frame and 512–2,048 branches. FAST first tests systematic decisions on block codes. |
| `PHI`, `PHI4`, `MIN4` | Byte Q4 for PHI, packed for the other two. All three use four-lap list decoding on trellises. PHI and PHI4 accept 0–32 branches, as does MIN4 on trellises. Values 0 and 1 make one attempt. Larger values select alternate row orders or trellis seams. |
| `FAST4` | Packed non-trellis frames and mapped pinned message output. Checks systematic decisions before min-sum. |

Packed input takes `ceil(n/2)` bytes per frame, low nibble first. Bit 3 marks a negative reading. Bits 0–2 index the Q4 magnitudes `1, 4, 8, 13, 19, 26, 36, 52`. For example, +8 followed by −19 gives byte `0xc2`. Set `cpu_retry = 0` for every packed method.

Pass an optional `bobcat_cuda_stats` to record wall time, kernel span, accepted count, CPU calls and shared bytes. Kernel timing covers the original streams including gaps. Time the host call separately if comparing transfers. Release with `bobcat_cuda_destroy`.

![End-to-end GPU rates by frame shape and the effect of batch size](charts/bobcat_cuda_gpu_throughput.png)

## Incremental redundancy with feedback

Create a `bobcat_ir_plan` with `bobcat_ir_create`. Both lengths must be multiples of eight, with `648 ≤ n ≤ 21,840`, `256 < k < n − 1` and `k + 3n ≤ BOBCAT_MAX_BLOCK`. The smallest byte-aligned mother code has 2,208 bits, so this API requires the full build. Creation also checks the information positions of the base code and the systematic layout of the wider mother code.

For example, `8,192/4,096` uses an 8,192-bit transmission and a 28,672-bit mother word. Four transmissions occupy 32,768 channel bits. The first transmission carries its own parity.

1. Call `bobcat_ir_encode(plan, 0, msg, wire)` for the ordinary Bobcat frame. Retain the signed Q4 readings in the receiver.
2. Call `bobcat_ir_decode(plan, 1, llr, verify, ctx, out)`. Stop on a verified message.
3. On a retry send the same message with `rv` equal to 1, 2 or 3 in sequence. Each selects every third parity bit of the mother word. Append `n` samples to the receiver buffer, then pass the **total round count**, from 2 through 4.
4. Release with `bobcat_ir_destroy`. Only a verified `k`-bit message can change the output.

Later attempts can check RV0 first, then use the shared information and available mother parity. Unobserved positions have zero reliability. Keep the rounds separate so unrelated parity positions never add together.

## Soft outer Reed–Solomon decoding

KVRS consumes alternative **symbols** and their probabilities. For each row list 1–16 distinct hypotheses with the highest probability first. Store symbols as `uint16_t` and probabilities as `double` in row-major order. Require positive total probability per row of at most one.

| Operation | CPU | CUDA |
| --- | --- | --- |
| Create | `bobcat_kvrs_create` with `5 ≤ k ≤ n − 5` and `n ≤ 512` | `bobcat_kvrs_cuda_create` with capacity 1–8,192 |
| Encode | `bobcat_kvrs_encode` on `k` symbols | Prepare RS(64,32) on the host |
| Decode | `bobcat_kvrs_decode`, cost `k` through 8,192, positive callback result accepts the full `n`-symbol word | `bobcat_kvrs_cuda_decode`, 64 rows per frame, cost 64, 32-byte message slots |
| Destroy | `bobcat_kvrs_destroy` | `bobcat_kvrs_cuda_destroy` |

The CPU uses byte-valued symbols through `n = 256` and 16-bit tower elements above that. The larger of `k` and `n − k` plus the smaller rounded up to a power of two must fit the field. Temporary memory is allocated during CPU decoding. Return 1 means no accepted word, 0 means success, −1 means bad input and −2 indicates a resource or arithmetic error.

The GPU checks an IEEE CRC-32 stored little-endian in bytes 28–31 after 28 data bytes. A successful call writes `accepted[i] = 1` and copies the message only for passing frames. Invalid batch input leaves both output arrays unchanged. GPU return codes follow the CUDA convention above.

![Signal sensitivity, outer code word loss and useful bits per transmission with feedback](charts/bobcat_cuda_sensitivity_and_companions.png)

See [benchmark conditions](../BENCHMARKS.md#batch-and-gpu-throughput) for the timing boundaries and [companion tests](../companions/tests) for complete callers.
