# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle">&nbsp; Bobcat — Soft-Decision Wireless & Radio FEC

Weak radio links, CubeSat downlinks, warehouse RFID tags, battery-powered IoT sensors, aircraft transponders, and blurry or glare-hit QR codes all share the same problem: slicing noisy samples into hard `0` or `1` bits up front throws away which bits were rock-solid and which were buried in static.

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

### C99 Example — Soft-ML `M17` `Golay(24,12)` Recovery Beyond Hard Limit

Encode a 12-bit `M17` block with a reusable `bobcat_plan_t`, corrupt **4 weak bits** (`> t = 3`, where any hard Golay decoder fails), and recover + verify it in C99:

```c
#include <bobcat/bobcat.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
  const uint8_t tx[2] = { 0xA5u, 0x30u };
  uint8_t cw[3] = { 0u, 0u, 0u }, out[2] = { 0u, 0u };
  int16_t llr[24], sync[16];
  void *raw_plan = NULL, *raw_ws = NULL;
  size_t plan_bytes = 0u, i;
  bobcat_context_t ctx;
  bobcat_verify_policy_t pol;
  bobcat_golay_short_params_t gp = { .profile = BOBCAT_SHORT_M17, .algorithm = BOBCAT_SHORT_ML };
  bobcat_plan_spec_t spec = bobcat_plan_for_golay_short(&gp);
  const bobcat_plan_t *plan = NULL;
  bobcat_geometry_t geom;
  bobcat_rx_t rx;
  bobcat_soft_result_t rep;
  bobcat_ro_t tx_s = { tx, sizeof(tx) }, empty_s = { NULL, 0u };
  bobcat_rw_t cw_s = { cw, sizeof(cw) }, out_s = { out, sizeof(out) }, plan_s, ws_s;
  int rc = 1;

  if (bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK ||
      bobcat_verify_policy_init(&pol) != BOBCAT_OK ||
      bobcat_plan_storage_bytes(&spec, &plan_bytes) != BOBCAT_OK ||
      !(raw_plan = malloc(plan_bytes + 64u))) goto done;
  plan_s.data = (void *)(((uintptr_t)raw_plan + 63u) & ~(uintptr_t)63u);
  plan_s.bytes = plan_bytes;
  if (bobcat_plan_init(&ctx, &spec, plan_s, &plan) != BOBCAT_OK ||
      bobcat_plan_geometry(plan, &geom) != BOBCAT_OK ||
      !(raw_ws = malloc(geom.workspace_bytes + 64u))) goto done;
  ws_s.data = (void *)(((uintptr_t)raw_ws + 63u) & ~(uintptr_t)63u);
  ws_s.bytes = geom.workspace_bytes;
  pol.odds_bits = 6u;
  if (bobcat_plan_encode(plan, tx_s, ws_s, cw_s) != BOBCAT_OK) goto done;

  for (i = 0u; i < 24u; ++i) {
    const uint8_t b = (uint8_t)((cw[i / 8u] >> (7u - (i % 8u))) & 1u);
    const int16_t m = (i == 2u || i == 7u || i == 13u || i == 19u) ? (int16_t)-160 : (int16_t)1800;
    llr[i] = b ? (int16_t)-m : m; /* +LLR => bit 0, -LLR => bit 1 */
  }
  for (i = 0u; i < 16u; ++i) sync[i] = 1800;
  rx.policy = &pol;
  rx.data = bobcat_llr_i16(llr, 24u);
  rx.reference = bobcat_llr_i16(sync, 16u);
  if (bobcat_plan_decode_soft(plan, &rx, empty_s, ws_s, out_s, &rep, 1u) == BOBCAT_OK &&
      rep.verify.accepted == 1u && memcmp(tx, out, sizeof(tx)) == 0) {
    printf("Recovered M17 Golay (%.1f bits log-odds) via %s\n",
           (double)rep.verify.log_post_ratio / 65536.0, bobcat_isa_name((bobcat_isa_t)ctx.active_isa));
    rc = 0;
  }
done:
  free(raw_ws);
  free(raw_plan);
  return rc;
}
```

### C++20 Example (`-fno-exceptions -fno-rtti`)

C++20 callers can use the zero-heap `std::span` header wrapper in [`include/bobcat/bobcat.hpp`](include/bobcat/bobcat.hpp):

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
- **[bindings/](bindings/)** — Zero-allocation **[Rust](bindings/rust/README.md)** (`bobcat` / `bobcat-sys`), **[Go](bindings/go/README.md)** (`cgo`), **[Python](bindings/python/README.md)** (`bobcat-fec`), and freestanding **[WebAssembly SIMD128](bindings/wasm/)** (`bobcat.mjs` / `bobcat.d.ts`, zero-import reactor build via [`scripts/build_wasm.sh`](scripts/build_wasm.sh)) bindings.
- **Mobile & Edge ARM64** — Runtime-dispatched ARM64 `NEON` subtiers (`NEON`, `PMULL`, `DotProd`, `SHA3`) for iOS/SwiftPM ([`Package.swift`](Package.swift), [`scripts/build_ios_xcframework.sh`](scripts/build_ios_xcframework.sh)), Android 16 KiB-page NDK ([`scripts/build_android.sh`](scripts/build_android.sh)), and Raspberry Pi (`64 KiB`-page safe).

---

## Credits, Prior Art & References

Created and maintained by **Christopher A. Taylor** (`catid/bobcat`, <mrcatid@gmail.com>) as a clean-room open-source BSD-3-Clause implementation ([`LICENSE`](LICENSE)).

- **Self-Reciprocal CCSDS Reed–Solomon Kernels:** Constant-sharing palindromic LFSR schedules and register-resident ring layouts — Correspondence with **Jeff Reid**.
- **Bayesian Erasure Rules & Hypothesis Testing:** G. D. Forney, Jr., *"Exponential Error Bounds for Erasure, List, and Decision Feedback Schemes,"* *IEEE Transactions on Information Theory*, vol. 14, no. 2, pp. 206–220, 1968; J. Neyman and E. S. Pearson, *"On the Problem of the Most Efficient Tests of Statistical Hypotheses,"* *Philosophical Transactions of the Royal Society of London A*, vol. 231, pp. 289–337, 1933; C. J. Clopper and E. S. Pearson, *"The Use of Confidence or Fiducial Limits Illustrated in the Case of the Binomial,"* *Biometrika*, vol. 26, no. 4, pp. 404–413, 1934.
- **Reed–Solomon, RiBM & Soft GMD-Chase Decoding:** I. S. Reed and G. Solomon, *"Polynomial Codes over Certain Finite Fields,"* *Journal of the Society for Industrial and Applied Mathematics*, vol. 8, no. 2, pp. 300–304, 1960; G. D. Forney, Jr., *"On Decoding BCH Codes,"* *IEEE Transactions on Information Theory*, vol. 11, no. 4, pp. 549–557, 1965; E. R. Berlekamp, *Algebraic Coding Theory*, McGraw-Hill, 1968, and *"Bit-Serial Reed-Solomon Encoders,"* *IEEE Transactions on Information Theory*, vol. 28, no. 6, pp. 869–874, 1982; J. L. Massey, *"Shift-Register Synthesis and BCH Decoding,"* *IEEE Transactions on Information Theory*, vol. 15, no. 1, pp. 122–127, 1969; D. Chase, *"A Class of Algorithms for Decoding Block Codes with Channel Measurement Information,"* *IEEE Transactions on Information Theory*, vol. 18, no. 1, pp. 170–182, 1972; D. V. Sarwate and N. R. Shanbhag, *"High-Speed Architectures for Reed-Solomon Decoders,"* *IEEE Transactions on Very Large Scale Integration (VLSI) Systems*, vol. 9, no. 5, pp. 641–655, 2001.
- **Extended Golay, Turyn Decomposition & Trellises:** M. J. E. Golay, *"Notes on Digital Coding,"* *Proceedings of the IRE*, vol. 37, p. 657, 1949; R. J. Turyn, in E. F. Assmus, Jr. and H. F. Mattson, Jr., AFCRL-67-0365, 1967; L. R. Bahl, J. Cocke, F. Jelinek, and J. Raviv, *"Optimal Decoding of Linear Codes for Minimizing Symbol Error Rate,"* *IEEE Transactions on Information Theory*, vol. 20, no. 2, pp. 284–287, 1974; J. K. Wolf, *"Efficient Maximum Likelihood Decoding of Linear Block Codes Using a Trellis,"* *IEEE Transactions on Information Theory*, vol. 24, no. 1, pp. 76–80, 1978; A. Vardy and Y. Be'ery, *"More Efficient Soft Decoding of the Golay Codes,"* *IEEE Transactions on Information Theory*, vol. 37, no. 3, pp. 667–672, 1991.
- **Turbo Product Codes & Chase–Pyndiah Extrinsic Scaling:** P. Elias, *"Error-Free Coding,"* *IRE Transactions on Information Theory*, vol. 4, no. 4, pp. 29–37, 1954; R. M. Pyndiah, *"Near-Optimum Decoding of Product Codes: Block Turbo Codes,"* *IEEE Transactions on Communications*, vol. 46, no. 8, pp. 1003–1010, 1998.
- **Ordered Statistics Decoding (OSD):** B. G. Dorsch, *"A Decoding Algorithm for Binary Block Codes and J-ary Output Channels,"* *IEEE Transactions on Information Theory*, vol. 20, no. 3, pp. 391–394, 1974; M. P. C. Fossorier and S. Lin, *"Soft-Decision Decoding of Linear Block Codes Based on Ordered Statistics,"* *IEEE Transactions on Information Theory*, vol. 41, no. 5, pp. 1379–1396, 1995.
- **Convolutional Viterbi, List Viterbi & WAVA:** A. J. Viterbi, *"Error Bounds for Convolutional Codes and an Asymptotically Optimum Decoding Algorithm,"* *IEEE Transactions on Information Theory*, vol. 13, no. 2, pp. 260–269, 1967; N. Seshadri and C.-E. W. Sundberg, *"List Viterbi Decoding Algorithms with Applications,"* *IEEE Transactions on Communications*, vol. 42, no. 2/3/4, pp. 313–323, 1994; R. Y. Shao, S. Lin, and M. P. C. Fossorier, *"Two Decoding Algorithms for Tailbiting Codes,"* *IEEE Transactions on Communications*, vol. 51, no. 10, pp. 1658–1665, 2003.
- **LDPC, Layered Min-Sum & Robust Pilot Filtering:** R. G. Gallager, *"Low-Density Parity-Check Codes,"* *IRE Transactions on Information Theory*, vol. 8, no. 1, pp. 21–28, 1962; J. Chen and M. P. C. Fossorier, *"Near Optimum Universal Belief Propagation Based Decoding of Low-Density Parity Check Codes,"* *IEEE Transactions on Communications*, vol. 50, no. 3, pp. 406–414, 2002; D. E. Hocevar, *"A Reduced Complexity Decoder Architecture via Layered Decoding of LDPC Codes,"* *IEEE Workshop on Signal Processing Systems (SiPS)*, pp. 107–112, 2004; P. J. Huber, *"Robust Estimation of a Location Parameter,"* *The Annals of Mathematical Statistics*, vol. 35, no. 1, pp. 73–101, 1964; K. E. Batcher, *"Sorting Networks and Their Applications,"* *AFIPS Spring Joint Computer Conference*, vol. 32, pp. 307–14, 1968.
- **Standards & Open-Source Benchmarks:** CCSDS `131.0-B` & `231.0-B`, ISO/IEC `18004` & `16022`, Bluetooth `v5.4`, EPCglobal Gen-2, ICAO Annex 10 Mode S, M17, WSJT-X, and FreeDV; benchmarked against [`aff3ct/aff3ct`](https://github.com/aff3ct/aff3ct), [`Opendigitalradio/ka9q-fec`](https://github.com/Opendigitalradio/ka9q-fec), [`quiet/libcorrect`](https://github.com/quiet/libcorrect), [`kgoba/ft8_lib`](https://github.com/kgoba/ft8_lib), [`drowe67/codec2`](https://github.com/drowe67/codec2), [`M17-Project/libm17`](https://github.com/M17-Project/libm17), [`zxing-cpp/zxing-cpp`](https://github.com/zxing-cpp/zxing-cpp), [`dlbeer/quirc`](https://github.com/dlbeer/quirc), [`dmtx/libdmtx`](https://github.com/dmtx/libdmtx), and [`flightaware/dump1090`](https://github.com/flightaware/dump1090).

*Note: AI research tools (including Google Gemini and OpenAI models) assisted with algorithm exploration, proof search, and benchmarking; all formal theorems are machine-checked in Lean 4 and all implementations are independently tested and verified.*

---

## License

BSD-3-Clause — see **[LICENSE](LICENSE)** and **[PATENTS.md](PATENTS.md)** (irrevocable patent grant & non-assertion pledge).
