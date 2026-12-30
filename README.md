# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle"> Bobcat 1.0.0

*Part of the [PurrFEC](https://purrfec.com) collection of public-domain coding theory releases.*

A radio has room for 96 bits. Your message takes 48, and the receiver knows which readings were faint. **Bobcat** uses the spare bits and those confidence readings to recover the message, then asks your verifier before delivering it.

Choose any **1 ≤ k ≤ n ≤ 65,536**, where `k` is your message length in bits and `n` is the coded length in bits sent over the channel (with `n − k` redundancy bits). The same API handles one block up to 1,024 bits and interleaves longer frames internally. You can also pass hard bits when your receiver has no confidence measurements.

![Bobcat Bit-FEC animation: corrupt noise bursts are rejected by verify_cb, while noisy n-bit Q4 channel readings (k data + n−k parity) are recovered via trellis list search and verified before delivering the k message bits](docs/charts/bobcat_fec_demo.gif)

[Quick Start](#quick-start) · [Bit FEC guide](docs/USAGE.md) · [Radio and optical codes](docs/SOFT_DECISION.md) · [Benchmarks](BENCHMARKS.md) · [Math](math.md)

## Which library fits?

| Your application | Link | Input and acceptance |
| --- | --- | --- |
| You choose the frame size and redundancy | [`libbobcat`](include/bobcat/bobcat.h) · `BOBCAT_1.0` · 18 C99 exports | LSB-first bytes or signed Q4 readings. Supply a CRC, keyed tag or application check. |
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
- **Memory** belongs to the caller. Reserve up to 512 KiB per active decode, request `BOBCAT_FLAG_LOW_RAM_32K` for a 32 KiB limit, or pass `BOBCAT_FLAG_GREEDY_ONLY` for a clean-link pre-pass. That pre-pass needs 8 KiB for single-block frames (`97 ≤ n ≤ 1,024`, `k == 1` or `k == n`) and 32 KiB for `n ≤ 96` and `n > 1,024`, so always size scratch with `bobcat_scratch_bytes`. The primary `libbobcat` static archive emits `0 B` of `.bss`, makes no heap allocations, and support `-DBOBCAT_SLIM_ZT=ON` (`208.3 KiB` raw / `52.8 KiB` Brotli-11 freestanding WASM SIMD128 at `-Oz`).
- **Portability** comes from six bit-FEC implementations. Automatic dispatch selects scalar, SSSE3, AVX2, AVX-512BW, ARMv8.0-A NEON or freestanding WebAssembly SIMD128 as available, with bit-exact cross-target output parity.

## Measurements

Median soft decode time in **µs per frame** at +6 dB, with the default deep ceiling and verification enabled. The [single-core measurements](results/bobcat_fec_latency_3isa.csv) cover AMD Ryzen Threadripper 9980X, Arm Neoverse-V2 and WebAssembly SIMD128 in V8 on the same AMD processor, matching bit for bit across all 330 rows.

| n/k in bits | AVX-512 | NEON | SIMD128 |
| --- | ---: | ---: | ---: |
| 96/48 | 3.535 | 4.832 | 3.665 |
| 512/256 | 0.851 | 1.632 | 1.241 |
| 1024/512 | 2.564 | 2.272 | 2.073 |
| 4096/2048 | 64.205 | 70.624 | 61.432 |

Across [865,000 block-error trials](results/bobcat_fec_api_bler.csv), Bobcat delivered 832,155 correct messages and rejected 32,845 frames. The run recorded **zero wrong deliveries and zero hot allocations**. Across [20 shapes and five receiver modes](results/bobcat_fec_effort_scaling.csv), the median gap to the PPV-List64 finite-blocklength limit at 1% block error rate is +0.10 dB for `DEEP`, +0.13 dB for `BALANCED`, +0.21 dB for `FAST`, +0.30 dB for `LOW_RAM_32K`, and +0.33 dB for `ULTRA_FAST`.

Against an external [3GPP TS 38.212 5G NR control-channel list reference](research/5g_reference_comparison.md) across [33 shapes from `2/1` to `2048/1920`](research/5g_extended_controls.csv), `DEEP`, `BALANCED`, `FAST`, and `LOW_RAM_32K` (in 9.3× less memory, 32 KiB) all sweep all 22 in-spec 5G NR shapes (`64/48` to `1024/896`) at a matched 64-call Sip40 budget over `L = 32` (299 KiB), and `LOW_RAM_32K` also sweeps all 7 non-power-of-2 fractional shapes (`96/48` to `768/512`) against full-list `L = 128` (1.16 MiB). `DEEP` and `BALANCED` (512 KiB) sweep `L = 128` 22 of 22 at matched `B = 64` (20 of 22 for `DEEP` vs full-list `B = 129`), `DEEP` cuts 1024/512 waterfall p99 latency from 2,085 µs to 499 µs (`FAST` finishes `1024/512` in 175 µs and `96/48` in 72 µs), and the same API extends down to `2/1` (`0.03 µs` exact ML) and `32/16` (`0.67 µs` exact ML p99), up to rate `63/64` (`1024/1008`, +0.10 dB from PPV-List64 in 389 µs p99), and out to `n = 2,048` (`2048/1024` `FAST` 462 µs p99) beyond 5G NR's `R ≤ 7/8` and `N_max = 1,024` control-channel limits.

![Effort scaling across 33 code shapes from n = 2 to 2,048 (R = 1/8 to 63/64) against finite-blocklength PPV bounds, 3GPP 5G NR controls, and quiet single-core latency](docs/charts/bobcat_fec_effort_scaling.png)

![Bit-FEC latency across frame sizes and search settings](docs/charts/bobcat_fec_latency_3isa.png)

![Measured block error rates at different code rates and signal levels](docs/charts/bobcat_fec_api_bler.png)

[All measurements and methods](BENCHMARKS.md) · [How decoding works](codec_details.md) · [Memory layouts](code_math.md) · [SIMD kernels](simd_details.md)

## Integrate Bobcat

| Interface | Start here |
| --- | --- |
| C99 and C++20 | [Bit FEC](docs/USAGE.md) · [Companion](docs/SOFT_DECISION.md) |
| Python | [Install and decode a frame](bindings/python/README.md) |
| Rust | [Safe crate and raw bindings](bindings/rust/README.md) |
| Go | [Build the cgo archives](bindings/go/README.md) |
| WebAssembly | [Build script](scripts/build_wasm.sh) · [JavaScript module](bindings/wasm/bobcat.mjs) · [TypeScript declarations](bindings/wasm/bobcat.d.ts) |

The [equation index](math_details.md) connects each code family to its implementation. The [Lean project](proofs/bobcat_bounds/README.md) checks 71 public statements about companion algorithms and acceptance rules. Read the bit-FEC [technical paper](docs/papers/05_cleanroom_general_bit_fec.pdf) ([LaTeX](docs/papers/05_cleanroom_general_bit_fec.tex) · [Zenodo `10.5281/zenodo.25764168`](https://doi.org/10.5281/zenodo.25764168)), the companion wireless radio [paper](docs/papers/04_cleanroom_wireless_radio_fec.pdf) ([TDCommons #14144](https://www.tdcommons.org/dpubs_series/14144) · [Zenodo `10.5281/zenodo.25472467`](https://doi.org/10.5281/zenodo.25472467)), and the [December 2026 addendum](https://doi.org/10.5281/zenodo.25765389).

Christopher A. Taylor · [PurrFEC](https://purrfec.com) · [BSD-3-Clause](LICENSE) · [Patent grant](PATENTS.md)
