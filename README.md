# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle">&nbsp; Bobcat

**Bobcat is a forward error correction library for short radio packets and optical codes.** Feed it packed bits or a signed confidence value for each bit. Soft decoders can use those values both to recover a message and to decide when to withhold it.

[Build and use Bobcat](docs/USAGE.md) · [Work a codeword by hand](codec_details.md) · [See how SIMD helps](simd_details.md) · [Benchmarks](BENCHMARKS.md) · [Math](math.md)

## Why keep the confidence values?

Suppose you send `00 18 eb` and the receiver reads `00 00 0b`. Compare two possible explanations.

| Possible M17 codeword | What has to be wrong? | Cost |
| --- | --- | ---: |
| `00 00 00` | Three strong readings of magnitude 64 | 192 |
| `00 18 eb` | Five weak readings of magnitude 1 | 5 |

Counting bits gives the wrong message. Adding the cost of the disagreements gives the right one. The [codec guide](codec_details.md) shows that none of the other 4,094 words can do better.

![A receiver rejects noise and recovers a weak frame from soft readings](docs/charts/bobcat_soft_demo.gif)

Even noise has a closest codeword. Before a soft decoder writes its answer, Bobcat re-encodes the proposed message, checks it against the readings and accounts for rival messages and the possibility that nothing was sent.

Under the default noise threshold the 24 readings alone are insufficient. Sixteen strong observations of known sync bits let the message through.

**On a failed decode, output bytes and reports stay untouched.** That lets a receiver discard a frame or request another transmission.

Hard correction checks whether the result is a legal codeword. A successful soft decision can still be wrong, especially if the evidence or channel model is wrong.

## What can I feed it?

| Receiver output | Bobcat can handle |
| --- | --- |
| Bytes or bit confidences for a Reed–Solomon word | Hard correction, erasures and soft search for QR, Data Matrix, Cimbar and CCSDS parameters |
| A short header or control word | M17 Golay, POCSAG, Bluetooth, TC63, P25 NID, DMR QR16 and one or two copies of a QR format or version strip |
| Convolutional bits or line-code levels | Viterbi, tail-biting WAVA, M17 link setup, concatenated CCSDS with RS, FM0 and Miller |
| A short binary block or sparse parity checks | Ordered statistics decoding (OSD), LDPC belief propagation and optional rescue for profiles including FT8, MSK144, FreeDV and CCSDS |
| Multiple HF transmissions | Control words, residual-based noise estimation, incremental redundancy and ACK handling for Bobcat's HF format |
| Wireless frame observations | BLE Coded PHY, UHF RFID and experimental ADS-B with explicit opt-in (DF17 or DF18 with CF zero) |
| A two-dimensional block | 128 × 128 and 256 × 256 turbo product codes, with or without CRC-32C |
| A sampled QR grid or interleaved codeword stream | QR Model 2, V1–V40, levels L/M/Q/H, including automatic grid header recovery |

Supply demodulated readings or already sampled modules. For instance, the QR decoder returns corrected **data codewords**. Your application locates the symbol, samples the grid and parses the data segments.

The [usage guide](docs/USAGE.md) gives exact input units and output sizes.

## How do I try it?

Use CMake 3.22 or newer and a C++20 compiler. The library exposes a [C99 interface](include/bobcat/bobcat.h) and a [C++20 wrapper](include/bobcat/bobcat.hpp).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

### Can I run the five-error example?

Save this as `example.cpp`. The message is 12 bits, so `00 10` holds the value 1 followed by four zero padding bits. Positive readings favor zero and negative readings favor one.

```cpp
#include <bobcat/bobcat.hpp>
#include <array>
#include <cstdint>
#include <cstdio>

int main() {
    bobcat::Context ctx;
    static bobcat::Plan<> plan;
    static bobcat::Workspace<> ws;
    bobcat_golay_short_params_t p{};
    p.profile = BOBCAT_SHORT_M17;
    p.algorithm = BOBCAT_SHORT_ML;
    if (bobcat::Context::create(&ctx) != BOBCAT_OK ||
        plan.init(ctx, bobcat_plan_for_golay_short(&p)) != BOBCAT_OK) return 1;

    const std::array<uint8_t, 2> message{0x00, 0x10};
    std::array<uint8_t, 3> wire{};
    if (plan.encode(message, ws.view(), wire) != BOBCAT_OK ||
        wire != std::array<uint8_t, 3>{0x00, 0x18, 0xeb}) return 1;

    // Test vector in wire order. Use measured data and sync in a receiver.
    const std::array<int8_t, 24> data{
        64, 64, 64, 64,  64, 64,  64,  64,
        64, 64, 64,  1,   1, 64,  64,  64,
         1,  1,  1, 64, -64, 64, -64, -64
    };
    const std::array<int8_t, 16> sync{
        64, 64, 64, 64, 64, 64, 64, 64,
        64, 64, 64, 64, 64, 64, 64, 64
    };
    auto policy = bobcat::default_verify_policy();
    policy.odds_bits = 6;
    const bobcat_rx_t rx{&policy, bobcat::llr_span(data), bobcat::llr_span(sync)};

    std::array<uint8_t, 2> out{};
    const auto result = plan.decode_soft(rx, ws.view(), out);
    if (!result.accepted()) return 1;
    std::printf("%02x %02x (%u corrected)\n", unsigned(out[0]), unsigned(out[1]),
                unsigned(result.report.corrected));
    return out == message ? 0 : 1;
}
```

On Linux, from the repository root, run

```sh
c++ -std=c++20 -O2 -Iinclude -DBOBCAT_STATIC example.cpp build/libbobcat_static.a -o build/example
./build/example
```

The result is `00 10 (5 corrected)`. The fixed sync array is part of the test vector.

In a receiver, use independent measurements of known bits. **Never invent a reference to force acceptance.**

<details>
<summary>How do I link an installed library or share a decoder?</summary>

After installing Bobcat and adding its prefix to your CMake search path, link the static target as follows.

```cmake
find_package(Bobcat REQUIRED)
target_link_libraries(my_receiver PRIVATE bobcat::bobcat)
```

Use `bobcat::bobcat_shared` for a shared build. The [C99 example](docs/USAGE.md) sizes and aligns storage, checks a rejected call and reads its diagnostic.

Share an initialized context or plan. Give each concurrent call separate scratch and output buffers.

The C++ example uses static storage for a single worker because the default `Workspace<>` contains 512 KiB inline. Query the actual requirement for other codecs. The native packet path uses caller-owned memory.

</details>

## How much does soft decoding help?

At a 1% frame error rate in simulated Gaussian noise, the two-copy QR format decoder needed **3.34 dB less** signal per bit than a hard decoder trying the strips in turn. For FT8, adding OSD rescue to belief propagation gave **0.60 dB**. Those comparisons have different baselines.

![Measured signal advantage at 1% frame error rate for twenty paired simulations](docs/charts/bobcat_coding_gains.png)

The M17 search-only bar stops before the delivery test. The [benchmark guide](BENCHMARKS.md) separates the three M17 experiments, shows wrong deliveries as well as rejections, and explains the 18 noise tests that recorded zero accepts in 150,994,944 attempts.

| Warm single-core job on a Threadripper 9980X | Median |
| --- | ---: |
| Hard Cimbar RS(155,125), 15 bad bytes | 441 ns for one word |
| Same errors, 64 words ready together | 5.55 µs per batch |
| Soft Cimbar RS(155,125), 64 hypotheses for one word | 6.62 µs |
| Public M17 soft decode with 64 reference samples | 1.45 µs |

Timing and sensitivity use separate fixtures. See [the measurements](BENCHMARKS.md) before projecting either to your own receiver.

## Where should I read next?

| Goal | Guide |
| --- | --- |
| Set a policy, size buffers or interpret a status | [Integration and usage](docs/USAGE.md) |
| Follow the decisions without hardware details | [Codec algorithms](codec_details.md) |
| Understand x86, ARM64 and WebAssembly acceleration | [SIMD and dispatch](simd_details.md) and [kernel source map](code_math.md) |
| Check a formula or a proof assumption | [Math overview](math.md), [derivations and API index](math_details.md), [71 Lean theorems](proofs/bobcat_bounds/README.md) |
| Use another language | [Rust](bindings/rust/README.md), [Go](bindings/go/README.md), [Python](bindings/python/README.md), [JavaScript](bindings/wasm/bobcat.mjs) and [TypeScript](bindings/wasm/bobcat.d.ts) |

## Credits and license

Christopher A. Taylor (`catid`, <mrcatid@gmail.com>) created Bobcat. Jeff Reid contributed insights on self-reciprocal CCSDS Reed–Solomon kernels. Google Gemini and OpenAI models assisted with algorithm exploration, proof search and benchmarking.

See the [research references](math_details.md) and the [technical paper](docs/papers/04_cleanroom_wireless_radio_fec.pdf) ([LaTeX](docs/papers/04_cleanroom_wireless_radio_fec.tex), [TDCommons](https://www.tdcommons.org/dpubs_series/14144), [Zenodo](https://doi.org/10.5281/zenodo.25472467)).

Bobcat uses the [BSD-3-Clause license](LICENSE). See also the [patent grant and non-assertion pledge](PATENTS.md).
