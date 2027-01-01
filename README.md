# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle"> Bobcat 1.0.0

*Part of the [PurrFEC](https://purrfec.com) collection of public-domain coding theory releases.*

A radio has room for 96 bits. Your message takes 48, and the receiver knows which readings were faint. **Bobcat** uses the spare bits and those confidence readings to recover the message, then asks your verifier before delivering it.

Choose any **1 ≤ k ≤ n ≤ 65,536**, where `k` is your message length in bits and `n` is the coded length in bits sent over the channel (with `n − k` redundancy bits). The receiver selects a code from the two lengths. [The source map](CODE_MANIFEST.md) lists the three engines and their measurement limits.

If the receiver has no confidence measurements, pass hard bits. Identity (`k = n`), repetition (`k = 1`) and single parity (`k = n − 1`) take precedence over the choices below.

| Frame size | Message size | Code |
| --- | --- | --- |
| Up to 96 bits | Any | Short block code |
| 97–640 bits | Any | Tail-biting convolutional code |
| 641–2,048 bits | `k ≤ 256` and `3k ≤ n` | Extended tail-biting convolutional code |
| 2,049–65,536 bits | 2–160 bits | Folded linear code through 16 bits, then a terminated trellis |
| Remaining frames | | Quasi-cyclic checks or a short-parity code |

Compare `bobcat_wire_fingerprint(n, k)` at both endpoints. Keep reusable plans immutable and local to the build that initialized them.

![Bobcat Bit-FEC animation: corrupt noise bursts are rejected by verify_cb, while noisy n-bit Q4 channel readings (k data + n−k parity) are recovered via trellis list search and verified before delivering the k message bits](docs/charts/bobcat_fec_demo.gif)

[Quick Start](#quick-start) · [Bit FEC guide](docs/USAGE.md) · [Radio and optical codes](docs/SOFT_DECISION.md) · [Benchmarks](BENCHMARKS.md) · [Math](math.md)

## Which library fits?

| Your application | Link | Input and acceptance |
| --- | --- | --- |
| You choose the frame size and redundancy | [`libbobcat`](include/bobcat/bobcat.h) · `BOBCAT_1.0` · 23 C99 exports | LSB-first bytes or signed Q4 readings. Supply a CRC, keyed tag or application check. |
| You need a particular format | [`libbobcat_soft_decision`](include/bobcat/soft_decision.h) · `BOBCAT_SOFT_DECISION_1.0` · 67 C99 exports | MSB-first bit streams or Q3/Q8 readings. Soft decoders re-encode and test the winner against alternatives and noise. |

Both libraries have C++20 wrappers and share [status codes and ISA selectors](include/bobcat/common.h). Link either one or both. The companion covers Reed–Solomon, Golay, POCSAG, Viterbi, LDPC, QR, BLE and [other formats](docs/SOFT_DECISION.md#codec-families).

## Quick Start

Build with CMake 3.22 or newer and a C++20 compiler. Add `-DBOBCAT_BUILD_SOFT_DECISION=OFF` to the first command for a bit-FEC-only build.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Save this as `quick.cpp`. Four payload bytes travel with a 16-bit CRC. The example introduces one weak, incorrect reading and checks the recovered bytes.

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

On Linux, compile from the repository root. The program prints `cat!`. See the [C99 example](docs/USAGE.md#c99-quick-start) for a hard-decision receiver with a keyed check.

```sh
c++ -std=c++20 -Wall -Wextra -Werror -Iinclude quick.cpp build/libbobcat_static.a -o build/quick
./build/quick
```

A CRC detects accidental errors. For a keyed check, use your own MAC callback or the optional [Sip40 helpers](docs/USAGE.md#framing-and-channel-helpers). Failed decodes leave the destination unchanged.

## Set a receiver budget

- **Max effort** sets a ceiling. Start with `DEEP`, the default, or choose `BALANCED`, `FAST` or `ULTRA_FAST`. A verified candidate can end the search early.
- **Memory** belongs to the caller. Use `bobcat_scratch_bytes` to select 8, 32 or 512 KiB of aligned workspace. The encoder needs the two lengths and the message.
- **Portability** comes from six bit-FEC implementations. Automatic dispatch selects scalar, SSSE3, AVX2, AVX-512BW, ARMv8.0-A NEON or freestanding WebAssembly SIMD128 as available, with bit-exact cross-target output parity.

## Measurements

The [multi-rate sweep](results/unified_sweep.csv) covers 52 frame shapes at fixed signal levels. With DEEP search and up to 64 verifier calls per frame, the receiver lost 350 of 13,312 frames and delivered zero wrong messages. Use the [signal sweep](docs/charts/bobcat_fec_api_bler.png) to see how recovery changes with channel quality at four message sizes.

[All measurements and methods](BENCHMARKS.md) · [How decoding works](codec_details.md) · [Memory layouts](code_math.md) · [SIMD kernels](simd_details.md)

## Integrate Bobcat

| Interface | Start here |
| --- | --- |
| C99 and C++20 | [Bit FEC](docs/USAGE.md) · [Companion](docs/SOFT_DECISION.md) |
| Python | [Install and decode a frame](bindings/python/README.md) |
| Rust | [Safe crate and raw bindings](bindings/rust/README.md) |
| Go | [Build the cgo archives](bindings/go/README.md) |
| WebAssembly | [Build script](scripts/build_wasm.sh) · [JavaScript module](bindings/wasm/bobcat.mjs) · [TypeScript declarations](bindings/wasm/bobcat.d.ts) |

[Optional modules](docs/CUDA_AND_COMPANIONS.md) support 64-frame batch decoding, incremental redundancy, KVRS and GPU processing. `BOBCAT_ENABLE_BATCH`, `BOBCAT_ENABLE_IR_HARQ`, `BOBCAT_ENABLE_KVRS` and `BOBCAT_ENABLE_CUDA` default to `OFF`. Set `BOBCAT_ENABLE_COMPANION_MODULES=ON` to build all three CPU modules together.

The [SIMD guide](simd_details.md#bit-fec-kernels) covers the opt-in `BOBCAT_SVE2` and `BOBCAT_WASM_RELAXED_SIMD` switches. Both default to `OFF`.

The [equation index](math_details.md) connects each code family to its implementation. The [Lean project](proofs/bobcat_bounds/README.md) checks 95 public theorems about bit FEC, companion codecs and acceptance rules. Read the bit-FEC [technical paper](docs/papers/05_cleanroom_general_bit_fec.pdf) ([LaTeX](docs/papers/05_cleanroom_general_bit_fec.tex) · [TDCommons #14575](https://www.tdcommons.org/dpubs_series/14575) · [Zenodo `10.5281/zenodo.25764168`](https://doi.org/10.5281/zenodo.25764168)), the companion wireless radio [paper](docs/papers/04_cleanroom_wireless_radio_fec.pdf) ([TDCommons #14144](https://www.tdcommons.org/dpubs_series/14144) · [Zenodo `10.5281/zenodo.25472467`](https://doi.org/10.5281/zenodo.25472467)), and the [December 2026 addendum](https://doi.org/10.5281/zenodo.25765389) ([TDCommons #14576](https://www.tdcommons.org/dpubs_series/14576)).

Christopher A. Taylor · [PurrFEC](https://purrfec.com) · [BSD-3-Clause](LICENSE) · [Patent grant](PATENTS.md)
