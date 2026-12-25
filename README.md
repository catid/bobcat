# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle">&nbsp; Bobcat — Soft-Decision Wireless & Radio FEC

Weak radio links, CubeSat downlinks, warehouse RFID tags, battery-powered IoT sensors, aircraft transponders, and blurry or glare-hit QR codes all share the same problem: slicing noisy samples into hard `0` or `1` bits up front throws away which bits were clean and which were buried in static.

**Bobcat** keeps that per-bit receiver confidence all the way through error correction — pulling real packets **+0.25 to +5.16 dB** deeper out of noise across satellite (`CCSDS`), HF/VHF digital radio (`FT8`, `FreeDV`, `M17`, `P25`, `DMR`, `POCSAG`), short-range wireless (`BLE Coded PHY`, `UHF RFID`, `ADS-B`), and 2D optical codes (`QR`, `DataMatrix`, `Cimbar`) while rejecting pure static before it reaches your app. It is written in zero-allocation fixed-point C99/C++20 (`SIMD`-accelerated across x86-64, ARM64, and WebAssembly `SIMD128`) with Rust, Go, Python, and zero-import WASM bindings.

![Bobcat soft-decision FEC animation: noise burst rejected by H0 verification gate while weak corrupted signal is recovered via Soft-ML and verified](docs/charts/bobcat_soft_demo.gif)

---

## What Makes Bobcat Different

- **Up to +5.16 dB of extra link margin at microsecond speed:** Standard hard-decision readers give up as soon as a weak satellite pass, UHF RFID inventory scan, or HF digital radio signal drops near the noise floor. Bobcat runs narrow-width soft-ML, 4-pass tail-biting WAVA (`+4.76 dB` in `2.28 µs`, `55.4×` faster than scalar reference), and `BP+OSD` LDPC rescue in fixed-point SIMD — letting embedded radios, SDRs, and CubeSat ground stations hold lock over longer range or lower transmit power without burning CPU.
- **Lightning-spike blanking for real HF & urban interference:** Classical wireless decoders collapse when an impulsive burst or lightning strike hits a few OFDM pilots. Bobcat includes a branchless impulse-robust pilot normalizer (`195.8 ns` per `16×32` grid, zero `libm`) that keeps HF (`FT8`, `FreeDV`, `IR-HARQ`) and noisy ISM-band receivers decoding cleanly through static bursts.
- **586× faster optical Reed–Solomon plus soft glare recovery:** Camera-based decoders (`QR`, `DataMatrix`, `Cimbar`) can drop Bobcat in to sweep `64` codewords at once (`18.4 ns` per `Cimbar RS(155,125)` codeword) or recover scratched and glare-washed headers `+3.34 dB` deeper (`373 ns`) — even combining multiple noisy video frames before decoding.
- **False-accept rejection without a fat outer CRC:** Soft and list decoders normally emit false packets when fed pure radio noise, which breaks framing on short links (`M17`, `POCSAG`, `BLE Coded PHY`, `ADS-B`) with thin or missing outer checksums. Bobcat’s verify-then-commit gate re-checks every candidate against the raw channel signal and rival codewords under the selected sign or calibrated reference noise model (enforcing a formal `2^-F` model-conditional false-accept ceiling, with `0` false accepts across `150,994,944` pure-noise trials), leaving caller buffers untouched unless a real packet is actually there.

---

## Codecs Included

- **Short block & optical headers:** Extended `Golay(24,12)` (`M17`), `POCSAG`, `BCH`, `CCSDS TC63`, `P25 NID`, `DMR QR16`, 1/2-copy `QR Format` / `Version`, multi-hypothesis batch sweeps, and multi-frame optical LLR stacking.
- **Convolutional & line trellises:** Rate-1/2 `Viterbi` (`K = 4, 5, 7, 9`), 4-pass tail-biting `WAVA`, unified concatenated `CCSDS K=7 + RS(255,223)`, and `FM0` / `Miller` line MLSE.
- **LDPC & ordered statistics (`OSD`):** `FT8`, `MSK144`, `CCSDS TC128`, `FreeDV DATAC0`, and HF IR-HARQ QC-LDPC with hybrid `BP+OSD` rescue.
- **Byte-level Reed–Solomon & full-frame QR Model 2:** `QR`, `DataMatrix`, `Cimbar`, and `CCSDS` hard batching (`B = 1` / `B = 64`), soft `GMD-Chase`, `Gray-Chase2`, glare bit-erasure decoding, and an ISO/IEC `18004` `QR Model 2` (`Versions 1..40`, `L/M/Q/H`) masked-grid soft deinterleaver with atomic multi-block recovery (`542.1 µs` `V40-H` `81`-block glare decode, `18.8×` vs `Scalar`).
- **Rectangular Extended-BCH turbo product codes (`TPC`):** `128×128` (`2 KiB`) and `256×256` (`8 KiB`) 2D `t = 2` `eBCH` (`d_min = 36`) block turbo frames with optional `CRC-32C`, Chien-free `GFNI` algebraic root solving (`1,299.2 Mb/s` single-core encode; `1,044.9 Mb/s` with `CRC-32C`), and Gray-code Chase–Pyndiah soft decoding that rescues `3×3` stopping sets where hard ping-pong fails.
- **Wireless protocol adapters:** `BLE Coded PHY`, `UHF RFID Gen2`, and opt-in track-confirmed `ADS-B DF17` soft repair.

---

## Headline Performance (Single-Core 9980X, AVX-512+GFNI)

Every figure below comes directly from the verified `AMD Ryzen Threadripper 9980X` suite in **[BENCHMARKS.md](BENCHMARKS.md)** (`0` hot-path allocations, `0` false accepts across `150,994,944` `H₀` trials, `0` bit mismatches across `43,008` cross-ISA golden cases):

| Domain & Workload | Coding Gain @ 1% FER | Verified Latency (`p50`) | Speedup vs Matched Ref |
| :--- | :---: | ---: | ---: |
| **UHF RFID Gen2 EPC** (`FM0` List-16 vs pair slicer) | **+5.16 dB** | 13.07 µs | — |
| **Satellite / CubeSat** (`K=9` `(128,64)` 4-Pass `WAVA`) | **+4.76 dB** | 2.28 µs | **55.4×** |
| **2D Optical QR** (`Format (30,5)` 2-Copy Soft ML) | **+3.34 dB** | 373.1 ns | **11.7×** |
| **VHF/UHF Voice** (`M17` `Golay(24,12)` Soft ML) | **+1.90 dB** | 1.45 µs | **159.8×** |
| **Deep-Space Convolutional** (`K=7` `1024b` Soft Viterbi) | **+1.74 dB** | 6.13 µs | **23.1×** |
| **HF Digital Radio** (`FreeDV DATAC0` `(256,112)` `BP+OSD-2`) | **+1.14 dB** | 2.81 µs | — |
| **HF IR-HARQ** (`k=512` 2-RV QC-LDPC Combine + Decode) | — | 27.04 µs | — |
| **Optical Byte RS** (`Cimbar RS(155,125)` Clean `B=64`/word) | — | 18.4 ns | **586.3×** |

![Bobcat Verified AWGN Soft-Decision Coding Gains](docs/charts/bobcat_coding_gains.png)

See **[BENCHMARKS.md](BENCHMARKS.md)** for full latency tables, AWGN waterfall curves, `H₀` false-accept tables, 6-tier `SIMD` scaling (`101.3×` on `RS(44,28)` `B=64`), and the 10-library open-source competitor shootout.

---

## Quick Start

Build and run the test suite:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel && ctest --test-dir build --output-on-failure
```

Link from CMake (`pkg-config` `bobcat` is also installed — see [`docs/USAGE.md`](docs/USAGE.md)):

```cmake
find_package(Bobcat REQUIRED)
target_link_libraries(my_receiver PRIVATE bobcat::bobcat) # or bobcat::bobcat_shared
```

### C++20 Example (`<bobcat/bobcat.hpp>`)

Encode a 12-bit `M17` `Golay(24,12)` block with zero heap allocations, corrupt **4 weak bits** (`> t = 3`, beyond any hard Golay decoder's radius), and recover + verify it (see **[docs/USAGE.md](docs/USAGE.md)** for the standalone C99 caller-owned arena example):

```cpp
#include <bobcat/bobcat.hpp>
#include <array>
#include <cstdint>
#include <cstring>

int main() {
  static bobcat::Plan<> plan;
  static bobcat::Workspace<> ws;
  bobcat::Context ctx;
  const bobcat_golay_short_params_t gp{ BOBCAT_SHORT_M17, BOBCAT_SHORT_ML, 0u, 0u, 0u, 0ULL };
  if (bobcat::Context::create(&ctx) != BOBCAT_OK ||
      plan.init(ctx, bobcat_plan_for_golay_short(&gp)) != BOBCAT_OK) return 1;

  const std::array<uint8_t, 2> tx{ 0xA5u, 0x30u };
  std::array<uint8_t, 3> cw{};
  std::array<uint8_t, 2> out{};
  if (plan.encode(tx, ws.view(), cw) != BOBCAT_OK) return 1;

  std::array<int16_t, 24> llr{};
  std::array<int16_t, 16> sync{};
  sync.fill(1800);
  for (size_t i = 0u; i < 24u; ++i) {
    const uint8_t b = static_cast<uint8_t>((cw[i / 8u] >> (7u - (i % 8u))) & 1u);
    const int16_t m = (i == 2u || i == 7u || i == 13u || i == 19u) ? -160 : 1800;
    llr[i] = b ? static_cast<int16_t>(-m) : m;
  }
  bobcat_verify_policy_t pol = bobcat::default_verify_policy();
  pol.odds_bits = 6u;
  const bobcat_rx_t rx{ &pol, bobcat::llr_span(llr), bobcat::llr_span(sync) };
  const bobcat::SoftOutcome res = plan.decode_soft(rx, ws.view(), out);
  return (res.accepted() && std::memcmp(tx.data(), out.data(), tx.size()) == 0) ? 0 : 1;
}
```

For multi-threaded plan/workspace reuse, `policy.looks` minimums, post-rejection diagnostics, and profile flags, see **[`docs/USAGE.md`](docs/USAGE.md)**.

---

## Documentation, Proofs & Bindings

- **[docs/USAGE.md](docs/USAGE.md)** — CMake/`pkg-config`, multi-threaded plans & workspaces, verification policy rules, and profile flags.
- **[BENCHMARKS.md](BENCHMARKS.md)** — Full `9980X` latency tables, AWGN coding gains, `H₀` null-noise certification, `SIMD` scaling, and the 10-library OSS shootout.
- **[math.md](math.md)**, **[math_details.md](math_details.md)**, **[code_math.md](code_math.md)** & **[proofs/](proofs/bobcat_bounds/README.md)** — 5-minute mathematical overview, chapter derivations in [`docs/math/`](docs/math/01-verification-and-vtc.md), SIMD kernel notes, and **71 / 71** Lean 4 formal proofs.
- **[Whitepaper / Defensive Prior Art](docs/papers/04_cleanroom_wireless_radio_fec.pdf)** ([TDCommons #14144](https://www.tdcommons.org/dpubs_series/14144), [Zenodo DOI 10.5281/zenodo.25472467](https://doi.org/10.5281/zenodo.25472467), [LaTeX](docs/papers/04_cleanroom_wireless_radio_fec.tex)) — 42-page clean-room wireless and optical short-block FEC technical whitepaper and open defensive publication.
- **[bindings/](bindings/)** — Zero-allocation **[Rust](bindings/rust/README.md)** (`purrfec-bobcat` / `purrfec-bobcat-sys`, `use bobcat::*`), **[Go](bindings/go/README.md)** (`cgo`), **[Python](bindings/python/README.md)** (`pip install purrfec-bobcat`, `import bobcat`), and freestanding **[WebAssembly SIMD128](bindings/wasm/)** (`bobcat.mjs` / `bobcat.d.ts`, zero-import reactor build via [`scripts/build_wasm.sh`](scripts/build_wasm.sh)) bindings.
- **Mobile & Edge ARM64** — Runtime-dispatched ARM64 `NEON` subtiers (`NEON`, `PMULL`, `DotProd`, `SHA3`) for iOS/SwiftPM ([`Package.swift`](Package.swift), [`scripts/build_ios_xcframework.sh`](scripts/build_ios_xcframework.sh)), Android 16 KiB-page NDK ([`scripts/build_android.sh`](scripts/build_android.sh)), and Raspberry Pi (`64 KiB`-page safe).

---

## Credits, Prior Art & References

Created and maintained by **Christopher A. Taylor** (`catid/bobcat`, `<mrcatid@gmail.com>`) under the BSD-3-Clause License ([`LICENSE`](LICENSE)), with self-reciprocal CCSDS Reed–Solomon kernel insights from correspondence with **Jeff Reid**. Bobcat builds on foundational work in Bayesian hypothesis testing and erasure decoding (Neyman & Pearson; Clopper & Pearson; Forney), algebraic block and product codes (Golay; Elias; Reed & Solomon; Berlekamp; Massey; Turyn; Chase; Dorsch; Fossorier & Lin; Pyndiah; Sarwate & Shanbhag), trellises and WAVA (Viterbi; Wolf; Vardy & Be'ery; Seshadri & Sundberg; Shao, Lin & Fossorier), and layered LDPC & robust estimation (Gallager; Huber; Batcher; Chen & Fossorier; Hocevar) — full citations appear in **[math_details.md](math_details.md)**.

*Note: AI research tools (including Google Gemini and OpenAI models) assisted with algorithm exploration, proof search, and benchmarking; all formal theorems are machine-checked in Lean 4 and all implementations are independently tested and verified.*

---

## License

BSD-3-Clause — see **[LICENSE](LICENSE)** and **[PATENTS.md](PATENTS.md)** (irrevocable patent grant & non-assertion pledge).
