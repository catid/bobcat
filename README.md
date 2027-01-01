# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle"> Bobcat 2.0.0

*Part of the [PurrFEC](https://purrfec.com/) collection of open-source forward error correction releases.*

**Choose any message and frame lengths from 1 to 65,536 bits.** Most soft-decision FEC libraries lock your protocol to a short table of fixed telecom, Wi-Fi, or satellite block sizes. **Bobcat** deterministically constructs and decodes any `(n, k)` shape (`1 ≤ k ≤ n ≤ 65,536` — over 2.1 billion frame shapes, zero fixed tables), reaching a **0.35 dB median gap** to the finite-blocklength reference across 2,914 verified grid cells at 1% block loss and checking every winner with your CRC or MAC callback before delivering a byte.

[Acoustic Modem Demo](https://purrfec.com/modem/) · [Browser Demos](https://purrfec.com/demo/) · [Quick Start](#quick-start) · [Integration Guide](docs/USAGE.md) · [Benchmarks](BENCHMARKS.md) · [Math & Proofs](math.md)

![Bobcat recovers a message from noisy readings and rejects a candidate that fails verification](docs/charts/bobcat_fec_demo.gif)

## Why Bobcat?

- **Closer to capacity and faster than fixed-table codecs:** Matches or beats the 1% block-loss threshold across all 26 tested shapes (`n = 48` to `64,800` bits) against open-source `Liquid-DSP`, `srsRAN`, `AFF3CT`, `turbofec`, `ft8_lib`, Wi-Fi `802.11n/ac` LDPC, and `DVB-S2` LDPC — while decoding single frames **2.2×–44.2× faster than `AFF3CT` 5G `CA-SCL-32`** (`n ≥ 128`), **3.8×–12.2× faster than LTE / `AFF3CT` Turbo** (`n ≥ 1,024`), **47.6×–123.5× faster than Wi-Fi LDPC**, and **12.9×–16.7× faster than `DVB-S2` `AVX2`**.
- **Free to use and patent-clean:** Permissive [BSD-3-Clause](LICENSE) license with an explicit [royalty-free patent grant and non-assertion pledge](PATENTS.md), built strictly from pre-2006 prior art and public defensive disclosures — zero royalties, zero GPL copyleft, and zero 3GPP SEP traps.
- **Zero dependencies and small footprint:** Freestanding C99/C++20 (`-fno-exceptions -fno-rtti`) fitting inside `8 KiB` greedy, `32 KiB` low-RAM, or `≤ 512 KiB` default scratch, with immutable reusable plans (`0.20–0.50 µs` clean short-frame fastpath).
- **Bit-exact SIMD across CPUs, browsers, and GPUs:** Automatic runtime dispatch across Scalar, SSSE3, AVX2, AVX-512BW, ARMv8.0-A NEON (plus opt-in ARMv9 SVE2), and zero-import WebAssembly SIMD128 (plus opt-in Relaxed SIMD; **38,746 bytes** at `-O3` or **32,495 bytes** at `-Oz` with Brotli quality 11 in the compact `AirGap` profile), with C99, C++20, [Python](bindings/python/README.md), [Rust](bindings/rust/README.md), [Go](bindings/go/README.md), and WebAssembly bindings plus opt-in [CUDA & batch modules](docs/CUDA_AND_COMPANIONS.md).
- **Uniquely flexible and formally verified:** Any `(n, k)` down to the single bit from two integers alone, backed by [95 machine-checked Lean 4 theorems](proofs/bobcat_bounds/README.md) (`0` `sorry`) covering mathematical bounds, candidate deduplication, and verifier admission rules.

## Performance vs. Open-Source Alternatives

![Signal required for 1% block loss and single-core decode times for 25 frame shapes](docs/charts/bobcat_competitor_comparison.png)

Each row below gives **Bobcat `DEEP` / comparison decoder** on single frames (`B = 1`) at each decoder's 1% block-loss threshold on an isolated AMD Threadripper 9980X (Zen 5) core. Lower `Es/N₀` and lower latency are better; check bits count toward `k`, so different checks leave different payload sizes (`0` = no added verifier).

| Shape `n/k` | Check bits | 1% loss `Es/N₀`, dB | Zen 5 `p50` decode, µs | Comparison decoder & shape flexibility |
| ---: | ---: | ---: | ---: | :--- |
| `48/24` | `11 / 0` | `−2.024 / +2.443` | `2.19 / 0.06` (`0.21` clean) | `Liquid-DSP` `Golay(24,12)×2` — **Any `(n, k)`** vs. fixed `(24, 12)` (`−0.230 dB` Bobcat at `0` check) |
| `72/64` | `16 / 0` | `+2.703 / +6.180` | `2.23 / 0.05` (`0.27` clean) | `Liquid-DSP` `SECDED(72,64)` — **Any `(n, k)`** vs. fixed `(72, 64)` (`+4.351 dB` Bobcat at `0` check) |
| `128/64` | `16 / 16` | `−1.786 / −1.483` | `4.68 / 35.24` (**7.5× faster**) | `AFF3CT` 5G NR `CA-SCL-32` (`+3.488 dB`, `3.52 µs` for 1-line ranked-syndrome `100k`) — **Any `(n, k)`** vs. `2ᵐ` / short tables |
| `174/91` | `14 / 14` | `−1.496 / +0.491` | `8.58 / 11.19` (`0.41` clean) | `ft8_lib` `(174, 91)` BP-25 (`+0.22 dB` vs. `+1.80 dB` list-matched PPV gap) — **Any `(n, k)`** vs. single `(174, 91)` graph |
| `1,024/512` | `16 / 16` | `−1.670 / −1.615` | `6.82 / 211.18` (**31.0× faster**) | `AFF3CT` 5G NR `CA-SCL-32` (`−1.028 dB`, `54.87 µs` for `AFF3CT` Turbo) — **Any `(n, k)`** vs. 3GPP tables |
| `1,944/972` | `16 / 0` | `−1.914 / −0.919` | `18.54 / 2,170.81` (**117.1× faster**) | IEEE `802.11n/ac` Wi-Fi LDPC — **Any `(n, k)`** vs. 3 Wi-Fi block lengths |
| `8,192/4,096` | `16 / 0` | `−2.275 / −1.521` | `39.71 / 1,779.64` (**44.8× faster**) | `AFF3CT` CCSDS `AR4JA` LDPC — **Any `(n, k)`** vs. fixed CCSDS lifts |
| `64,800/54,000` | `16 / 0` | `+1.774 / +2.130` | `538.57 / 8,171.52` (**15.2× faster**) | ETSI `DVB-S2` LDPC (`AVX2`) — **Any `(n, k)`** vs. `16,200` / `64,800` only |

The [benchmark report](BENCHMARKS.md#open-source-comparisons) covers all 52 head-to-head measurements across the 25 plotted shapes plus `174/91`, explains how list size affects the Polyanskiy–Poor–Verdú (PPV) reference, and notes `64/32` (`24.91 µs` DEEP vs. `20.56 µs` `CA-SCL-32` / `1.46 µs` `srsRAN` `SSC`). Across the wider **3,295-shape** 2D `(n, k)` grid below (`n = 2` to `65,536` bits), verified list-64 `DEEP` achieves a **0.35 dB median gap** (`0.89 dB` 90th percentile, `0` points `≥ 3.2 dB` across 2,914 cells with `k ≥ 12`) and a **17.6 µs median `p50`** decode latency:

![Single-candidate and verified decoding across message sizes and code rates](docs/charts/bobcat_1_0_heatmap_perf_kn.png)

![Median and 99th percentile decode latency on one Zen 5 core](docs/charts/bobcat_1_0_heatmap_latency_kn.png)

## Batch and GPU throughput

![Information throughput for 64-frame CPU batches and 8,192-frame GPU batches across nine LDPC shapes](docs/charts/bobcat_companions.png)

For a stream of independent frames, [enable the batch or CUDA library](docs/CUDA_AND_COMPANIONS.md). PHI4 and FAST4 use the same packed input. FAST4 favors speed and generally needs a stronger signal. The [timing data and method](BENCHMARKS.md#batch-and-gpu-throughput) include the signal level and block loss for each decoder.

## Which Code Does Bobcat Use?

Read the rows in order with `p = n − k`. Both peers select the identical wire code from `(n, k)` alone; the [math guide](math.md#one-api-several-codes) links to the exact graph and high-rate tests.

| Dimensions in bits | Wire code and search |
| --- | --- |
| `k = n`, `k = 1` or `p = 1` | Identity, repetition or single parity. Parity uses short search through 32 bits and Wagner search above that (with SIMD bit-plane transpose for power-of-two `n ≥ 4,096`). |
| `n ≤ 96` | Algebraic extended BCH or a small linear construction (zero per-shape generator tables). Exact ML through 32 bits, then ordered statistics and order-four Box-and-Match. |
| `97 ≤ n ≤ 640` | Tail-biting convolutional code (TBCC) with memory 7, 9, 10, 11 or 12. Bidirectional wrap-around Viterbi (WAVA) or high-rate ordered statistics. |
| `641 ≤ n ≤ 2,048`, `k ≤ 256` and `3k ≤ n` | Extended memory-12 TBCC with four or eight outputs per step. |
| `n > 2,048`, `2 ≤ k ≤ 160` and `10k < n` | Folded linear code and Walsh search through 16 message bits, then a terminated memory-10 trellis. |
| Selected shapes through 2,048 and fixed short-parity profiles through 4,096 | Mid-block QC-LDPC including lift 64 at `2,048/1,024`, lift-32 low rate, or fixed short parity. |
| Remaining `p < max(65, floor(n/8))` through 2,048 bits or `16p ≤ n + 7` above | Polynomial checks including BCH, or 16-layer QC-LDPC. Long unmasked soft BCH frames (`n > 16,384`, `65 ≤ p ≤ 127`) add Forney GMD, Chase II and an ML certificate. |
| Remaining frames | Lifted QC-LDPC including five-hub girth-eight designs, native nine-hub half rate at `16,384`, `32,768` and `65,536` bits, multi-rate graphs (`1/8` to `10/11`), and a systematic partition fallback. |

Compare nonzero `bobcat_wire_fingerprint(n, k)` values at both ends. Pass packed hard bits or signed Q4 readings (`int8_t`, where positive favors zero, negative favors one and zero marks an erasure).

## Quick Start

Build the core Bit-FEC library with CMake 3.22 or newer and C and C++20 compilers:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBOBCAT_BUILD_SOFT_DECISION=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Save this as `quick.cpp`. Four payload bytes travel with a 16-bit CRC inside a `(96, 48)` soft-decision frame. The example flips one weak reading:

```cpp
#include <bobcat/bobcat.hpp>
#include <array>
#include <cstdint>
#include <cstdio>

static uint16_t crc16(const uint8_t* p) {
    uint16_t r = 0xffff;
    for (int i = 0; i < 4; ++i) {
        r ^= uint16_t(p[i]) << 8;
        for (int j = 0; j < 8; ++j)
            r = uint16_t((r << 1) ^ ((r & 0x8000) ? 0x1021 : 0));
    }
    return r;
}

int main() {
    std::array<uint8_t, 6> msg{'c', 'a', 't', '!'};
    const auto crc = crc16(msg.data());
    msg[4] = uint8_t(crc);
    msg[5] = uint8_t(crc >> 8);
    std::array<uint8_t, 12> wire{};
    if (bobcat::encode(96, 48, msg, wire) != BOBCAT_OK) return 1;

    std::array<int8_t, 96> rx{};
    for (unsigned i = 0; i < rx.size(); ++i)
        rx[i] = ((wire[i / 8] >> (i % 8)) & 1) ? -32 : 32;
    rx[7] = rx[7] < 0 ? 1 : -1;

    auto check = [](const uint8_t* p, uint32_t k) noexcept {
        return k == 48 && crc16(p) == (p[4] | (p[5] << 8));
    };
    static bobcat::WorkspaceL1 scratch;
    std::array<uint8_t, 6> out{};
    auto result = bobcat::decode_soft(96, 48, rx, scratch.view(), out, check);
    if (!result.verified() || out != msg) return 2;
    return std::fwrite(out.data(), 1, 4, stdout) == 4 ? 0 : 3;
}
```

Compile and run the example (`cat!`):

```sh
c++ -std=c++20 -Wall -Wextra -Werror -Iinclude quick.cpp build/libbobcat_static.a -o build/quick
./build/quick
```

A CRC detects accidental corruption; for untrusted or adversarial links, pair `verify_cb` with a cryptographic MAC or the built-in 40-bit [Sip40 helpers](docs/USAGE.md#framing-and-channel-helpers). A rejected decode leaves `out` untouched. Reuse the 64-byte-aligned scratch buffer (and optional immutable plan from `bobcat_fec_plan_init`) across calls so encoding and decoding perform no heap allocations.

## Integration & Optional Modules

| Need | Documentation |
| --- | --- |
| **C99 & C++20 Bit-FEC (`libbobcat`, 23 C99 exports)** | [Integration guide & reusable plans](docs/USAGE.md) · [Decoder walkthrough](codec_details.md) · [SIMD kernels & WASM builds](simd_details.md) |
| **Language bindings** | [Python](bindings/python/README.md) · [Rust](bindings/rust/README.md) · [Go](bindings/go/README.md) · [WebAssembly](docs/USAGE.md#other-languages) |
| **Bounded scratch & SIMD tiers** | `8 KiB` greedy, `32 KiB` (`BOBCAT_FLAG_LOW_RAM_32K`), or `≤ 512 KiB` default (`bobcat_scratch_bytes`). Runtime Scalar, SSSE3, AVX2, AVX-512BW, ARMv8.0-A NEON, WASM SIMD128; opt-in `BOBCAT_SVE2` and `BOBCAT_WASM_RELAXED_SIMD`. |
| **Optional GPU, batch & HARQ modules (`OFF` by default)** | [CUDA, 64-frame Int4 batch LDPC, IR-HARQ & outer KV-RS](docs/CUDA_AND_COMPANIONS.md) |
| **Optional standards library (`libbobcat_soft_decision`, extra)** | Separate 67-export library when an external protocol mandates Golay, RS, POCSAG, FT8, QR or BLE (omit `-DBOBCAT_BUILD_SOFT_DECISION=OFF` to build): [Standards guide](docs/SOFT_DECISION.md) |
| **Benchmarks, math & formal proofs** | [Benchmarks](BENCHMARKS.md) · [Math overview](math.md) · [95 Lean 4 theorems](proofs/bobcat_bounds/README.md) |

Christopher A. Taylor · [PurrFEC](https://purrfec.com/) · [BSD-3-Clause](LICENSE) · [Patent grant](PATENTS.md)
