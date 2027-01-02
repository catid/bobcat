# Bobcat 2.0.0 · Forward error correction for any bit length

Have 173 bits of airtime and 91 bits to send? Give Bobcat those two numbers. It adds 82 bits of redundancy and uses the receiver’s confidence in each bit to recover the message.

**One wire format covers every pair `1 ≤ k ≤ n ≤ 65,536`.** A zero-import WebAssembly receiver can talk to a GPU server wherever their supported sizes overlap. The two endpoints agree on the frame length `n` and message length `k`. Each receiver chooses how hard to search.

At `648/540`, Bobcat decoded batches at **0.500 Gbps** on one Zen 5 core with AVX-512, **1.84×** as fast as AFF3CT Wi-Fi LDPC and **8.01×** as fast as srsRAN 5G NR. The same C99 API fits in a **26.7 KiB** WebAssembly download.

The C++20 implementation is open source under [BSD-3-Clause](LICENSE). Its clean-room design uses pre-2006 coding techniques and comes with a [royalty-free patent grant from the author](PATENTS.md).

## From a browser to a GPU

| Where | What fits |
| --- | --- |
| AirGap · 26.7 KiB (27,327 B) | All 32,896 shapes through 256 bits, tested in V8 |
| Caracal · 107.1 KiB (109,686 B) | Every length through 2,048 bits |
| Full · 176.2 KiB (180,463 B) | Up to 65,536 bits on the same wire |
| One Zen 5 core | **0.500 Gbps** decoding 64 frames of `648/540` together |
| RTX PRO 6000 Blackwell | **9.99 Gbps** end-to-end FAST4 decode at `2,048/1,024` |
| NVIDIA GB300 | **146.8 Gbps** end-to-end encode at `64,800/54,000` |

WebAssembly sizes use SIMD128 and Brotli quality 11. CPU rates include packing and verification. GPU rates include transfers for 8,192 frames, with FAST4 starting from packed samples and checking each result.

![Single-core CPU batches and GPU throughput at representative frame sizes](docs/charts/bobcat_batch_gpu_readme.png)

On the RTX PRO 6000, FAST4 reached **9.63 Gbps** at `1,944/972` versus cuLDPC’s 0.331 Gbps. At `8,192/4,096`, PHI4 reached **1.89 Gbps** and FAST4 **8.78 Gbps** versus Sionna min-sum’s 0.0102 Gbps.

Batch sizes, signal levels and verification work vary by decoder. On one core, xdsopl DVB-S2 was faster at `16,200/7,200`. See the [batch benchmarks](BENCHMARKS.md#batch-and-gpu-throughput) for the full comparison.

## Quick start in C99

Build the core with CMake 3.22 or newer and a C++20 compiler. Save the example as `hello.c` in the repository root.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBOBCAT_BUILD_SOFT_DECISION=OFF
cmake --build build --target bobcat
cc -std=c99 -Iinclude hello.c build/libbobcat_static.a -lstdc++ -lm -o build/hello
./build/hello
```

This loopback sends 12 bits in 24. It erases one reading, then decodes the same frame using both sample widths. The receiver supplies 64-byte-aligned scratch and a check for proposed messages, so decoding needs no heap allocation.

```c
#include <bobcat/bobcat.h>
#include <stdio.h>
#include <string.h>

static bool matches(const uint8_t *candidate, uint32_t k, void *expected) {
    return k == 12 && memcmp(candidate, expected, 2) == 0;
}

int main(void) {
    uint8_t msg[2] = {0x65, 0x0b}, wire[3], out[2];
    int8_t q4[24];
    int16_t q8[24];
    static uint8_t storage[32768 + 63];
    void *scratch = storage + ((64u - ((uintptr_t)storage & 63u)) & 63u);
    bobcat_decode_opts_t opt = bobcat_decode_opts_default();
    opt.verify_cb = matches;
    opt.verify_ctx = msg;
    size_t bytes = bobcat_scratch_bytes(24, 12, opt.effort, opt.flags);
    if (!bytes || bytes > 32768 || bobcat_encode(24, 12, msg, wire) != BOBCAT_OK)
        return 1;

    for (unsigned i = 0; i < 24; ++i) {
        unsigned bit = (wire[i >> 3] >> (i & 7)) & 1u;
        q4[i] = i == 7 ? 0 : (bit ? -24 : 24);
        q8[i] = (int16_t)(16 * q4[i]);
    }
    if (bobcat_decode_soft(24, 12, q4, &opt, scratch, bytes, out, NULL) != BOBCAT_OK)
        return 2;
    if (bobcat_decode_soft_q8(24, 12, q8, &opt, scratch, bytes, out, NULL) != BOBCAT_OK)
        return 3;
    printf("Recovered %02x %02x\n", (unsigned)out[0], (unsigned)out[1]);
    return 0;
}
```

Expect `Recovered 65 0b`. Bytes go low bit first. Positive samples favor zero, negative samples favor one, and zero means unknown.

A real receiver uses a packet check such as a CRC or a keyed tag in place of `matches`. Rejection leaves `out` unchanged. The [C99 and C++20 guide](docs/USAGE.md) shows how to verify frames, reuse plans and set a search budget.

## Which code goes on the wire?

Let `p = n − k`. Check the boundaries in order. Equal lengths give an uncoded copy, `k = 1` repeats a bit, and `p = 1` adds single parity. For everything else, take the first matching row.

| Engine | Rule | How it recovers a message |
| --- | --- | --- |
| 1 · Walsh transform | `k ≤ 16` | Score small message spaces by correlation |
| 2 · Algebraic | `n ≤ 96` or `p < p_alg(n)` | Use parity constraints and the most reliable readings |
| 3 · Trellis | `n ≤ 640` or (`k ≤ 256` and `3k ≤ n`) | Trace likely paths through a convolutional code |
| 4 · QC-LDPC | All remaining pairs | Exchange evidence along sparse parity checks |

`p_alg(n)` is 41, 65, 80, 96 or 112 for lengths through 640, 3,072, 8,192, 32,768 or 65,536 respectively. Engine 4 selects High when `5p ≤ n + 4` for `n ≤ 1,024`, `p < floor(n/8)` for `1,025 ≤ n ≤ 2,048`, or `16p ≤ n + 7` for `n > 2,048`. Otherwise it selects Rates.

The [dispatch table](docs/DISPATCH_TABLE.md) covers the submodes. The receiver can change effort from ULTRA_FAST through FAST and BALANCED to DEEP without changing a transmitted bit.

## How much signal and time do you need?

We measured **3,295 frame shapes** across **12,181 jobs** with zero hard failures. Each dot shows a measured shape. At 1% block loss, DEEP needed a median of **0.52 dB** above the finite-length bound in a single attempt and **0.32 dB** with a verified list of up to 64 candidates (`k ≥ 12`).

![Signal gap across frame lengths, message lengths and rates](docs/charts/bobcat_heatmap_perf_kn.png)

On one isolated Zen 5 core, we timed each shape at 1% block loss. Across shapes, the median p50 was **31.2 µs** and the median p99 was **581.6 µs**.

![Median and tail latency on a pinned Zen 5 core](docs/charts/bobcat_heatmap_latency_kn.png)

We compared DEEP with open-source decoders across 25 shapes — both **verified (`L = 64`)** and **unverified (`L = 1`, zero verifier, exact apples-to-apples)**. Both won or tied **48/48** matched pairs on sensitivity (median PPV gap **0.35 dB** verified / **0.43 dB** unverified), with lower single-core p50 latency in **32/48** at the 1% loss threshold. Some short-frame decoders were faster but needed 0.5–3.2 dB more signal. See the [single-frame comparisons](BENCHMARKS.md#single-frame-comparisons).

![Single-frame sensitivity and latency for open-source decoders](docs/charts/bobcat_competitor_comparison.png)

## Integrate Bobcat

The [26-function C99 API](include/bobcat/bobcat.h) also powers [Python](bindings/python/README.md), [Go](bindings/go/README.md) and [Rust](bindings/rust/README.md). For a full queue or a feedback channel, see [CPU batches, CUDA and retransmissions](docs/CUDA_AND_COMPANIONS.md).

The [math guide](math.md) explains the coding decisions, backed by [95 Lean 4 theorems](proofs/bobcat_bounds/README.md). If the sender already uses a standard such as M17 or QR, the optional [soft-decision library](docs/SOFT_DECISION.md) handles those layouts.

## Credits

Christopher A. Taylor created Bobcat as part of [PurrFEC](https://purrfec.com/). AI research tools (including Google Gemini and OpenAI models) assisted with algorithm exploration, proof search and benchmarking; all formal theorems are machine-checked in Lean 4 and all implementations are independently tested and verified.

Main references:

- **Viterbi (1967), Forney (1968), and Shao, Lin & Fossorier (2003)** — Convolutional trellis decoding, list/erasure bounds, and wrap-around tail-biting Viterbi (WAVA).
- **Fossorier & Lin (1995) and Valembois & Fossorier (2004)** — Ordered-statistics decoding (OSD) and box-and-match soft-decision list search.
- **Gallager (1962), MacKay (1999), and Chen & Fossorier (2002)** — Low-density parity-check graphs and normalized/offset min-sum belief propagation.
- **Polyanskiy, Poor & Verdú (2010)** — Finite-blocklength coding-rate bounds used as our evaluation baseline.

Technical disclosures: [general bit-FEC paper](docs/papers/05_cleanroom_general_bit_fec.pdf) ([LaTeX](docs/papers/05_cleanroom_general_bit_fec.tex) · [TDCommons #14575](https://www.tdcommons.org/dpubs_series/14575) · [Zenodo](https://doi.org/10.5281/zenodo.25764168)), [wireless radio companion paper](docs/papers/04_cleanroom_wireless_radio_fec.pdf) ([LaTeX](docs/papers/04_cleanroom_wireless_radio_fec.tex) · [TDCommons #14144](https://www.tdcommons.org/dpubs_series/14144) · [Zenodo](https://doi.org/10.5281/zenodo.25472467)), and the [December 2026 addendum](https://doi.org/10.5281/zenodo.25765389) ([TDCommons #14576](https://www.tdcommons.org/dpubs_series/14576)).

## License

Bobcat is released under the [BSD-3-Clause license](LICENSE) with an irrevocable [patent grant and non-assertion pledge](PATENTS.md).
