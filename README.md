# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle"> Bobcat 1.0.0

*Part of the [PurrFEC](https://purrfec.com) collection of open-source forward error correction releases.*

Most soft-decision error correction libraries lock your protocol to a short table of fixed telecom, Wi-Fi, or satellite block sizes. **Bobcat** accepts **any bit-exact message length `k` and coded length `n` (`1 ≤ k ≤ n ≤ 65,536` — over 2.1 billion valid frame shapes, zero fixed tables)**, decodes soft bit confidences within a fraction of a decibel of the finite-blocklength theoretical limit, and verifies the winner with your CRC or MAC callback before delivering a single byte.

[Interactive Demos](https://purrfec.com/demo/) · [Acoustic Modem Demo](https://purrfec.com/modem/) · [Quick Start](#quick-start) · [Bit-FEC Guide](docs/USAGE.md) · [Benchmarks](BENCHMARKS.md) · [Math](math.md)

![Bobcat Bit-FEC animation: corrupt noise bursts are rejected by verify_cb, while noisy n-bit Q4 channel readings (k data + n−k parity) are recovered via soft list search and verified before delivering the k message bits](docs/charts/bobcat_fec_demo.gif)

## Why Bobcat?

- **Closer to capacity and faster than fixed-table codecs:** Wins or ties every 1% block-loss threshold across `n = 48..64,800` against open-source `Liquid-DSP`, `srsRAN`, `AFF3CT`, `turbofec`, `ft8_lib`, Wi-Fi `802.11n/ac` LDPC, and `DVB-S2` LDPC — while decoding single frames **5×–43× faster than `AFF3CT` 5G `CA-SCL-32`**, **7×–12× faster than LTE Turbo**, **45×–124× faster than Wi-Fi LDPC**, and **7.6×–12.7× faster than `DVB-S2` `AVX2`**.
- **Free to use and patent-clean:** Permissive [BSD-3-Clause](LICENSE) license with an explicit [patent grant](PATENTS.md), built strictly from pre-2006 prior art and original defensive disclosures — zero royalties, zero GPL taint, and zero 3GPP SEP traps.
- **Zero dependencies and zero steady-state allocations:** Freestanding C99/C++20 (`-fno-exceptions -fno-rtti`) operating entirely inside caller-owned 64-byte-aligned scratch (`8 KiB` greedy, `32 KiB` L1 low-RAM, or `≤ 512 KiB` default) with immutable reusable plans (`0.20–0.52 µs` clean short-frame fastpath).
- **Bit-exact SIMD across CPUs, browsers, and GPUs:** Automatic runtime dispatch across Scalar, SSSE3, AVX2, AVX-512BW, ARMv8.0-A NEON (plus opt-in Arm SVE2), and zero-import WebAssembly SIMD128 with bit-exact cross-ISA parity, bindings for C99, C++20, Python, Rust, Go, and WebAssembly, and opt-in CUDA / 64-frame Int4 batch modules.
- **Formally verified:** Backed by **95 machine-checked Lean 4 theorems** (`0` `sorry`) covering finite-blocklength bounds, candidate deduplication, and verifier admission rules.

## Performance vs. Open-Source Alternatives

Across 25 head-to-head `(n, k)` shapes spanning `n = 48` to `64,800` bits (code rates `1/8` to `8/9`) on identical BPSK Gaussian-noise frames and an isolated AMD Zen 5 core, Bobcat `DEEP` tracks within **0.12–0.72 dB** of the Polyanskiy–Poor–Verdú (PPV) finite-blocklength bound at 1% block error rate (`BLER`):

![Bobcat vs. open-source FEC competitors across n = 48 to 64,800 bits: 1% BLER gap to PPV finite-blocklength bound and single-core AMD Zen 5 decode latency](docs/charts/bobcat_competitor_comparison.png)

| Frame `n/k` `[Rate]` | Bobcat 1% BLER `Es/N₀` (PPV Gap) | Open-Source Competitor · 1% BLER `Es/N₀` (PPV Gap) | Single-Core Zen 5 `p50` (Bobcat vs. Competitor) | Shape Flexibility |
| :--- | :--- | :--- | :--- | :--- |
| **`48/24` `[1/2]`** | **`−2.02 dB`** (`+0.57 dB`) · unverified `−0.23 dB` | `Liquid-DSP` `Golay(24,12)×2`: `+2.44 dB` (`+3.55 dB`) | `0.22 µs` clean / `2.4 µs` noisy vs. `0.06 µs` | **Any `(n, k)`** vs. fixed `(24, 12)` |
| **`72/64` `[8/9]`** | **`+2.70 dB`** (`+0.43 dB`) · unverified `+4.35 dB` | `Liquid-DSP` `SECDED(72,64)`: `+6.18 dB` (`+2.68 dB`) | `0.28 µs` clean / `2.2 µs` noisy vs. `0.05 µs` | **Any `(n, k)`** vs. fixed `(72, 64)` |
| **`128/64` `[1/2]`** | **`−1.79 dB`** (`+0.24 dB`) | `AFF3CT` 5G NR `CA-SCL-32`: `−1.48 dB` (`+0.45 dB`)<br>1-line ranked-syndrome (`10⁵`): `+3.49 dB` (`+4.91 dB`) | **`5.2 µs` noisy** (`0.28 µs` clean) vs. `35.2 µs` (**6.8× faster**) | **Any `(n, k)`** vs. `2ᵐ` / short algebraic |
| **`174/91` `[0.52]`** | **`−1.50 dB`** (`+0.22 dB`) | `ft8_lib` `(174, 91)` BP-25 LDPC: `+0.49 dB` (`+2.19 dB`) | **`8.8 µs` noisy** (`0.40 µs` clean) vs. `11.2 µs` (`5.3×` tighter `BAL` vs. `p99`) | **Any `(n, k)`** vs. single `(174, 91)` table |
| **`1,024/512` `[1/2]`** | **`−1.67 dB`** (`+0.58 dB`) | `AFF3CT` 5G NR `CA-SCL-32`: `−1.62 dB` (`+0.62 dB`)<br>3GPP LTE Turbo (`turbofec`): `−0.95 dB` (`+1.30 dB`) | **`7.4 µs` noisy** (`6.3 µs` clean) vs. `211 µs` (**28.5×**) / `52.3 µs` (**7.1×**) | **Any `(n, k)`** vs. 3GPP tables |
| **`1,944/972` `[1/2]`** | **`−1.91 dB`** (`+0.46 dB`) | IEEE `802.11n/ac` Wi-Fi LDPC: `−0.92 dB` (`+1.45 dB`) | **`22.5 µs` noisy** (`20.8 µs` `BAL`) vs. `2,171 µs` (**96.5× faster**) | **Any `(n, k)`** vs. 3 Wi-Fi block lengths |
| **`8,192/4,096` `[1/2]`** | **`−2.28 dB`** (`+0.30 dB`) | `AFF3CT` CCSDS `AR4JA` LDPC (`B=1`): `−1.52 dB` (`+1.06 dB`) | **`39.6 µs` noisy** (`11.4 µs` clean = `360 Mb/s`) vs. `1,780 µs` (**44.9× faster**) | **Any `(n, k)`** vs. fixed CCSDS lifts |
| **`64,800/54,000` `[5/6]`** | **`+1.77 dB`** (`+0.12 dB`) | ETSI `DVB-S2` LDPC (`xdsopl` `AVX2 B=1`): `+2.13 dB` (`+0.48 dB`) | **`0.80 ms` noisy** (`0.30 ms` clean) vs. `8.17 ms` `AVX2` (**10.2×**) / `27.1 ms` scalar (**33.9×**) | **Any `(n, k)`** vs. `16,200` / `64,800` only |

Across the complete 2D `(n, k)` plane (`3,295` tested shapes from `n = 2` to `65,536` bits), verified List-64 `DEEP` achieves a **0.35 dB median gap** (`0.89 dB` 90th percentile, `0` cliffs across `2,914` cells) to the PPV List-64 bound and a **22.1 µs median `p50`** decode time:

![Bobcat 1.0 2D (n, k) code performance heatmap: Es/N0 gap to Finite-Length PPV Bound at 1% BLER across n = 2 to 65,536 bits](docs/charts/bobcat_1_0_heatmap_perf_kn.png)

![Bobcat 1.0 2D (n, k) single-core AMD Zen 5 decode latency heatmap (p50 and p99 microseconds at 1% BLER waterfall across n = 2 to 65,536 bits)](docs/charts/bobcat_1_0_heatmap_latency_kn.png)

Full multi-library tables, cross-platform ARM64 NEON & WebAssembly SIMD128 latencies, and reproduction commands live in [BENCHMARKS.md](BENCHMARKS.md).

## Automatic Code-Family Dispatch Across All `(n, k)`

Pass `(n, k)` (or an initialized plan) and Bobcat deterministically selects the wire code from the two integer lengths alone. Compare `bobcat_wire_fingerprint(n, k)` at both endpoints to confirm wire compatibility; pass soft signed Q4 confidences (`int8_t`, positive favors `0`, negative favors `1`, `0` = erasure) or packed hard bits.

| Coded length `n` | Message length `k` / parity `p = n − k` | Selected code family & soft decoder |
| :--- | :--- | :--- |
| `1 ≤ n ≤ 65,536` | `k = n`, `k = 1`, or `k = n − 1` (`n > 32`) | **Trivial edge fastpaths:** uncoded identity (`k = n`), soft-summed repetition (`k = 1`), and single-parity Wagner list-64 (`k = n − 1`, with SIMD bit-plane transpose for power-of-two `n ≥ 4,096`) |
| `2 ≤ n ≤ 96` | `2 ≤ k ≤ n − 2` (plus `k = n − 1` for `n ≤ 32`) | **Zero-table short algebraic codes:** exact maximum-likelihood search (`n ≤ 32`) and extended BCH / curated short linear codes with `t ≤ 4` algebraic fastpath + SIMD OSD / box-and-match list search (`33 ≤ n ≤ 96`) |
| `97 ≤ n ≤ 640` | `2 ≤ k ≤ n − 2` | **Compact tail-biting convolutional code (TBCC):** adaptive memory `v ∈ {7, 9, 10, 11, 12}` ring with bidirectional wrap-around Viterbi (WAVA) list search and reliability-ordered linear solve |
| `641 ≤ n ≤ 2,048` | `k ≤ 256` and `3k ≤ n` | **Extended low-rate TBCC:** memory-12 (`4,096`-state) rate-matched tail-biting trellis |
| `641 ≤ n ≤ 2,048` | Remaining shapes (`k > 256` or `3k > n`) | **Mid-block structured QC-LDPC & short-parity:** dedicated `Z = 64` half-rate QC-LDPC at `(2048, 1024)`, lift-32 sparse low-rate graphs, lifted half/high-rate QC-LDPC, dense short-parity (`n ∈ {1024, 2048}`), and algebraic BCH (`p ≤ 64`) |
| `2,049 ≤ n ≤ 65,536` | `2 ≤ k ≤ 160` and `10k < n` (outside `4,096` matched half-rate) | **Folded low-rate codes:** first-order linear / Walsh–Hadamard code (`2 ≤ k ≤ 16`) and memory-10 (`1,024`-state) rate-`1/8` terminated trellis folded across `n` (`17 ≤ k ≤ 160`) |
| `2,049 ≤ n ≤ 65,536` | `16p ≤ n + 7` (plus `4,096`-bit `p ∈ {64, 128, 256}` short-parity) | **Long ultra-high-rate codes:** dense `4,096`-bit short-parity, long algebraic BCH with Forney GMD + Chase-II list search (`p < 80`, or `p < 128` with `n > 64p + 32`), and 16-layer high-rate QC-LDPC (`p ≥ 80`) |
| `2,049 ≤ n ≤ 65,536` | All remaining `(n, k)` shapes | **Multi-rate structured QC-LDPC:** 5-hub girth-8 lifts (`2,049..8,192`), native 9-hub `p9_s16` lifts at `16,384/8,192`, `32,768/16,384` & `65,536/32,768` (`≤ 472 KiB` scratch), variable-rate lifted protographs (`1/8..10/11`), and systematic `≤ 4,096`-bit partitions |

## Quick Start

Try Bobcat directly in your browser via the [PurrFEC Interactive Benchmarks](https://purrfec.com/demo/) or [OFDM Acoustic Modem](https://purrfec.com/modem/), or build locally with CMake 3.22+ and a C++20 compiler (`-DBOBCAT_BUILD_SOFT_DECISION=OFF` builds only the core Bit-FEC archive):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Save this as `quick.cpp`. Four payload bytes travel with a 16-bit CRC inside a `(96, 48)` soft-decision frame:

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

Compile and run (`cat!`):

```sh
c++ -std=c++20 -Wall -Wextra -Werror -Iinclude quick.cpp build/libbobcat_static.a -o build/quick
./build/quick
```

For adversarial or high-list links, pair `verify_cb` with a cryptographic MAC or the built-in 40-bit [Sip40 helpers](docs/USAGE.md#framing-and-channel-helpers); rejected decodes leave `out` untouched.

## Receiver Budget, Bindings & Optional Extras

- **Effort & memory ceilings:** Start with `DEEP` (default) or bound tail latency with `BALANCED`, `FAST`, or `ULTRA_FAST`. `bobcat_scratch_bytes` selects `8 KiB` (greedy), `32 KiB` (`BOBCAT_FLAG_LOW_RAM_32K`), or `≤ 512 KiB` (default) of caller-owned workspace.

| Interface / Guide | Documentation |
| :--- | :--- |
| **C99 & C++20 Core Bit-FEC (`libbobcat`, 23 C99 exports)** | [Bit-FEC API & reusable plans](docs/USAGE.md) · [Decoder architecture](codec_details.md) · [SIMD kernels](simd_details.md) |
| **Python, Rust, Go & WebAssembly** | [Python](bindings/python/README.md) · [Rust](bindings/rust/README.md) · [Go](bindings/go/README.md) · [WebAssembly](docs/USAGE.md) |
| **Optional GPU, Batch & HARQ Modules (`OFF` by default)** | [CUDA, 64-frame Int4 batch LDPC, IR-HARQ & KV-RS](docs/CUDA_AND_COMPANIONS.md) |
| **Optional Standards Companion (`libbobcat_soft_decision`, extra)** | [Wire-compatible radio & optical codecs (RS, Golay, POCSAG, FT8, QR, BLE)](docs/SOFT_DECISION.md) · [Companion benchmarks](BENCHMARKS.md#companion-latency) |
| **Theory, Proofs & Publications** | [Math overview](math.md) · [95 Lean 4 theorems](proofs/bobcat_bounds/README.md) · [Bit-FEC paper PDF](docs/papers/05_cleanroom_general_bit_fec.pdf) ([TDCommons #14575](https://www.tdcommons.org/dpubs_series/14575) · [Zenodo](https://doi.org/10.5281/zenodo.25764168)) · [Companion wireless paper PDF](docs/papers/04_cleanroom_wireless_radio_fec.pdf) ([TDCommons #14144](https://www.tdcommons.org/dpubs_series/14144)) · [Portfolio addendum](https://www.tdcommons.org/dpubs_series/14576) |

Christopher A. Taylor · [PurrFEC](https://purrfec.com) · [BSD-3-Clause](LICENSE) · [Patent grant](PATENTS.md)
