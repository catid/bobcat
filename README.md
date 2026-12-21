# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle">&nbsp; Bobcat — Soft-Decision Wireless & Radio FEC

**Bobcat is a clean-room, zero-allocation C99/C++20 soft-decision error-correction and frame-verification library (with Rust, Go, and Python bindings).** By preserving per-bit receiver confidence (`+LLR => bit 0`, `-LLR => bit 1`, `0 => erasure`) instead of slicing noisy samples into hard `0` or `1` bits early, Bobcat recovers weak radio, satellite, wireless, and 2D optical packets **`+0.25` to `+5.16 dB`** deeper into the noise than standard decoders while rejecting pure static.

![Bobcat soft-decision FEC animation: noise burst rejected by H0 verification gate while weak corrupted signal is recovered via Soft-ML and verified](docs/charts/bobcat_soft_demo.gif)

## How It Works

A receiver knows more than whether each bit looks like a zero or a one. It also knows how confident each measurement is. Bobcat keeps that signed integer confidence across **7 concrete bit-identical backends** (`Scalar` plus 6 SIMD tiers: `SSSE3`, `AVX2`, `AVX2+GFNI`, `AVX-512`, `AVX-512+GFNI`, and baseline `ARMv8.0-A NEON`, plus `Auto` runtime dispatch) so uncertain bits are corrected using stronger evidence elsewhere in the frame. Deterministic fixed-point codecs cover convolutional trellises (including unified concatenated `CCSDS K=7 + RS(255,223)`), LDPC codes (including `FT8`, `CCSDS TC128`, and `FreeDV DATAC0`, with ordered-statistics rescue), short Golay and BCH block codes (single-vector, 1/2-copy QR headers, and multi-hypothesis batch sweeps), integer multi-frame LLR combining, and byte-level Reed–Solomon (`GMD-Chase`, `Gray-Chase2`, and bit-erasure glare rescue).

Real radio channels also suffer lightning static (`QRN`) and ignition bursts that corrupt soft confidence scaling. Before decoding or incremental-redundancy HARQ combining, a branchless pilot-median filter (`214 ns` per `16×32` OFDM grid, zero `libm` calls) estimates per-symbol noise power, clips impulsive spikes, and blanks burst-hit tones.

Before any soft, list, or multi-hypothesis batch decoder returns a message, Bobcat re-encodes the candidate to wire bits and checks how well it explains the received signal (standalone `bobcat_verify` posterior evaluation runs in `208 ns` for 64 pre-scored candidates); hard-input bounded-distance decoders separately return `bobcat_hard_result_t` (`20 B`, carrying no soft posterior claim). If pure noise ($`H_0`$) or unsearched rival codewords explain the observation nearly as well, Bobcat rejects the frame without touching caller output buffers (staging post-rejection diagnostics at the disposable workspace prefix for `bobcat_workspace_soft_diag` / `bobcat_workspace_hard_diag`). Under the declared noise model, independent reference observations (up to `32,768` samples), and search look budget, acceptance thresholds enforce $`2^{-20}`$ to $`2^{-24}`$ false-accept bounds with zero empirical false accepts across null-noise verification. Dive deeper in [`math.md`](math.md), [`math_details.md`](math_details.md), [`code_math.md`](code_math.md), and [`proofs/`](proofs/bobcat_bounds/README.md).

## Where It's Useful

Every measurement below comes from the single-core `AMD Ryzen Threadripper 9980X` suite in **[BENCHMARKS.md](BENCHMARKS.md)**:
- **Coding gain (`dB` at `FER = 0.01`):** How much less signal-to-noise ratio ($`E_b/N_0`$) Bobcat needs to deliver 99% error-free verified frames (1% combined erasure and error rate) than the matched hard-decision or 25-sweep belief-propagation baseline (computed from unrounded isotonic PAVA `log10(FER)` crossings before `0.01 dB` display rounding).
- **Decode latency (`ns` or `µs` per job):** Median (`p50`) of per-block single-core `ns/jobs` values per codeword or frame; public soft-decode timings include wire re-encoding, `bobcat_verify` acceptance gating, and atomic output commit, whereas kernel figures measure inner search loops.
- **False-accept bound ($`H_0`$):** Statistical ceiling ($`2^{-20}`$ to $`2^{-24}`$) on accepting pure noise under conditional joint sign independence, independent reference observations, and declared search look budget.

**HF digital radio & emergency messaging**

Ionospheric fading and lightning static drop weak keyboard and digital-voice packets when standard 25-sweep belief propagation fails to converge. Over FreeDV `DATAC0` (256,112) frames, Bobcat's verified `BP+OSD-2` decoder gains **`+1.14 dB`** over 25-sweep belief propagation at a 1% frame error rate.

**Satellite & CubeSat telecommand links**

Short spacecraft uplink blocks lose several decibels of link margin when receivers slice noisy BPSK symbols into hard bits before decoding. On `(128,64)` tail-biting frames, Bobcat's verified 4-pass `K=9 WAVA` decoder gains **`+4.76 dB`** over hard circular decoding, decoding shootout frames in `6.83 µs` (**`1.18×` as fast** as [libcorrect](https://github.com/quiet/libcorrect)).

**VHF/UHF digital voice & paging**

Handheld radios at repeater fringe drop link-setup headers whenever burst noise flips more than three bits in extended `Golay(24,12)`. On `M17` headers, Bobcat's verified soft maximum-likelihood decoder gains **`+1.90 dB`** over matched-null hard `t=3` decoding (`+1.25 dB` against ungated hard `t=3`), and its single-frame analytic-gate decode runs in `1.45 µs`.

**Short-range IoT, BLE, UHF RFID & Mode S**

Backscatter readers and wireless gateways lose weak tags when half-symbol confidence is discarded before trellis decoding. `UHF RFID Gen2 EPC` list-16 soft decoding gains **`+5.16 dB`** over hard pair slicing at 1% FER. In an offline known-address, confirmed-track `ADS-B DF17` fixture, experimental soft repair gains **`+3.22 dB`** over hard CRC-24 (default-disabled; requires explicit `BOBCAT_EXPERIMENTAL_ADSB` dual opt-in and independent track confirmation).

**2D barcodes & animated optical links**

Camera glare and motion blur corrupt bit patches that overwhelm hard byte-level decoders in [zxing-cpp](https://github.com/zxing-cpp/zxing-cpp), [quirc](https://github.com/dlbeer/quirc), and [libdmtx](https://github.com/dmtx/libdmtx). Bobcat's verified 2-copy `QR Format (30,5)` soft maximum-likelihood decoder (`BOBCAT_SHORT_QR_FORMAT` with `copies = 2`) gains **`+3.34 dB`** over hard decoding at 1% FER, and 64-word `Cimbar RS(155,125)` hard batching runs at `103.3 ns/word` (**`70.5×`** vs [libcorrect](https://github.com/quiet/libcorrect)). For multi-frame optical receivers, Bobcat also provides pure-integer glare-masked LLR stacking (`bobcat_llr_accumulate` / `bobcat_llr_finalize_i8`) and polarity-aware SIMD multi-hypothesis short-code sweeps (`bobcat_short_decode_batch`).

## Verified AWGN Coding Gains

![Bobcat Verified AWGN Soft-Decision Coding Gains](docs/charts/bobcat_coding_gains.png)

Full `9980X` waterfall curves, single-core latency breakdowns, `SIMD` scaling, and the `10`-library open-source shootout are tabulated in **[BENCHMARKS.md](BENCHMARKS.md)**.

## Quick Start

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel && ctest --test-dir build --output-on-failure
```

Downstream CMake projects locate installed headers and libraries via `find_package(Bobcat REQUIRED)` (note the capital `B` in `BobcatConfig.cmake` on case-sensitive filesystems; imported targets use the lowercase `bobcat::` namespace, and a `pkg-config` `bobcat` package is also installed):

```cmake
find_package(Bobcat REQUIRED)
target_link_libraries(my_receiver PRIVATE bobcat::bobcat) # or bobcat::bobcat_shared
```

Encode a `12`-bit `M17` `Golay(24,12)` block via an immutable precompiled `bobcat_plan_t`, flip `4` weak bits ($`\gt t = 3`$ hard limit), and verify soft `ML` recovery in C99:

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

C++20 applications (`-fno-exceptions -fno-rtti`) can use the zero-heap `std::span` wrapper in [`include/bobcat/bobcat.hpp`](include/bobcat/bobcat.hpp):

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

> **Production integration contract:**
> - **Reuse one `bobcat_plan_t` across threads & one 64B-aligned workspace per thread:** Plans and contexts are immutable after init; per-thread scratch eliminates hot-path `malloc`, keeps stack frames $`\le 12\text{ KiB}`$, and stages post-rejection or batch-failure diagnostics at the workspace prefix (`bobcat_workspace_soft_diag`, `bobcat_workspace_hard_diag`).
> - **Reference spans, `looks` minimums & framing flags:** Individual observation/reference spans accept up to `BOBCAT_MAX_OBSERVATIONS = 32,768` samples (pass $`\ge 1`$ nonzero post-scale reference observation with `ref_lo >= 0` whenever `BOBCAT_CHECK_SYNC` is required; `POCSAG31/32` requires $`\ge 32`$ reference samples with $`\ge 1`$ nonzero observation in the first `32` sync positions, and **`BOBCAT_OSD_FLAG_DMIN_TAIL` requires `>= 32` nonzero post-scale reference observations**). Declare `policy.looks >= 2` when enabling LDPC OSD rescue (`order >= 1`, with explicit `1 <= iterations <= 32` in C), `policy.looks >= words` on `rs1b` soft batches, and `looks >= (k == 128 ? 8 : 4) * (5 - rate)` on VARA-HF sessions. `bobcat_short_decode_batch` accepts aggregate `looks * obs_bits` spans (up to `looks * pol_mult <= 1,048,576`), streaming single-pass in `O(1)` memory inside `512 KiB` when `look_reports == NULL` and privately staging all `looks * 24 B` reports inside workspace before commit whenever `look_reports != NULL`. For CCSDS `TC63`, wire bit `63` is a 1-bit zero filler (`BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER` ignores it on decode); on QR headers, `copies = 2` evaluates the 30/36-sample two-copy `MODEL_SIGN` normalizer directly, whereas `bobcat_llr_accumulate` stacks arbitrary multi-frame bursts into a single combined vector.

- **[BENCHMARKS.md](BENCHMARKS.md)** — `9980X` latency, AWGN coding gains, $`H_0`$ null-noise verification, `SIMD` scaling, and `10`-library OSS shootout.
- **[math.md](math.md)**, **[math_details.md](math_details.md)**, **[code_math.md](code_math.md)** & **[proofs/](proofs/bobcat_bounds/README.md)** — `5`-minute overview, [`docs/math/`](docs/math/01-verification-and-vtc.md) chapters, 8-table SIMD kernel notes, and `64 / 64` Lean 4 formal proofs.
- **[Whitepaper / Defensive Prior Art](docs/papers/04_cleanroom_wireless_radio_fec.pdf)** ([Zenodo DOI 10.5281/zenodo.25472467](https://doi.org/10.5281/zenodo.25472467), [Markdown](docs/papers/04_cleanroom_wireless_radio_fec.md), [LaTeX](docs/papers/04_cleanroom_wireless_radio_fec.tex)) — `42`-page clean-room wireless & optical short-block FEC technical whitepaper and open defensive publication (`INV-B1..B6`).
- **[bindings/](bindings/)** — Zero-allocation **[Rust](bindings/rust/README.md)** (`bobcat` / `bobcat-sys`), **[Go](bindings/go/README.md)** (`cgo`), and **[Python](bindings/python/README.md)** (`bobcat-fec`) bindings.

## Credits, Prior Art & References

Created and maintained by **Christopher A. Taylor** (`catid/bobcat`, <mrcatid@gmail.com>) as a clean-room open-source BSD-3-Clause implementation ([`LICENSE`](LICENSE)).

- **Self-Reciprocal CCSDS Reed–Solomon Kernels:** Constant-sharing palindromic LFSR schedules and register-resident ring layouts — Correspondence with **Jeff Reid** <jeffareid@jeffareid.net>.
- **Bayesian Erasure Rules & Hypothesis Testing:** G. D. Forney, Jr., *"Exponential Error Bounds for Erasure, List, and Decision Feedback Schemes,"* *IEEE Transactions on Information Theory*, vol. 14, no. 2, pp. 206–220, 1968; J. Neyman and E. S. Pearson, *"On the Problem of the Most Efficient Tests of Statistical Hypotheses,"* *Philosophical Transactions of the Royal Society of London A*, vol. 231, pp. 289–337, 1933; C. J. Clopper and E. S. Pearson, *"The Use of Confidence or Fiducial Limits Illustrated in the Case of the Binomial,"* *Biometrika*, vol. 26, no. 4, pp. 404–413, 1934.
- **Reed–Solomon, RiBM & Soft GMD-Chase Decoding:** I. S. Reed and G. Solomon, *"Polynomial Codes over Certain Finite Fields,"* *Journal of the Society for Industrial and Applied Mathematics*, vol. 8, no. 2, pp. 300–304, 1960; G. D. Forney, Jr., *"On Decoding BCH Codes,"* *IEEE Transactions on Information Theory*, vol. 11, no. 4, pp. 549–557, 1965; E. R. Berlekamp, *Algebraic Coding Theory*, McGraw-Hill, 1968, and *"Bit-Serial Reed-Solomon Encoders,"* *IEEE Transactions on Information Theory*, vol. 28, no. 6, pp. 869–874, 1982; J. L. Massey, *"Shift-Register Synthesis and BCH Decoding,"* *IEEE Transactions on Information Theory*, vol. 15, no. 1, pp. 122–127, 1969; D. Chase, *"A Class of Algorithms for Decoding Block Codes with Channel Measurement Information,"* *IEEE Transactions on Information Theory*, vol. 18, no. 1, pp. 170–182, 1972; D. V. Sarwate and N. R. Shanbhag, *"High-Speed Architectures for Reed-Solomon Decoders,"* *IEEE Transactions on Very Large Scale Integration (VLSI) Systems*, vol. 9, no. 5, pp. 641–655, 2001.
- **Extended Golay, Turyn Decomposition & Trellises:** M. J. E. Golay, *"Notes on Digital Coding,"* *Proceedings of the IRE*, vol. 37, p. 657, 1949; R. J. Turyn, in E. F. Assmus, Jr. and H. F. Mattson, Jr., AFCRL-67-0365, 1967; L. R. Bahl, J. Cocke, F. Jelinek, and J. Raviv, *"Optimal Decoding of Linear Codes for Minimizing Symbol Error Rate,"* *IEEE Transactions on Information Theory*, vol. 20, no. 2, pp. 284–287, 1974; J. K. Wolf, *"Efficient Maximum Likelihood Decoding of Linear Block Codes Using a Trellis,"* *IEEE Transactions on Information Theory*, vol. 24, no. 1, pp. 76–80, 1978; A. Vardy and Y. Be'ery, *"More Efficient Soft Decoding of the Golay Codes,"* *IEEE Transactions on Information Theory*, vol. 37, no. 3, pp. 667–672, 1991.
- **Ordered Statistics Decoding (OSD):** B. G. Dorsch, *"A Decoding Algorithm for Binary Block Codes and J-ary Output Channels,"* *IEEE Transactions on Information Theory*, vol. 20, no. 3, pp. 391–394, 1974; M. P. C. Fossorier and S. Lin, *"Soft-Decision Decoding of Linear Block Codes Based on Ordered Statistics,"* *IEEE Transactions on Information Theory*, vol. 41, no. 5, pp. 1379–1396, 1995.
- **Convolutional Viterbi, List Viterbi & WAVA:** A. J. Viterbi, *"Error Bounds for Convolutional Codes and an Asymptotically Optimum Decoding Algorithm,"* *IEEE Transactions on Information Theory*, vol. 13, no. 2, pp. 260–269, 1967; N. Seshadri and C.-E. W. Sundberg, *"List Viterbi Decoding Algorithms with Applications,"* *IEEE Transactions on Communications*, vol. 42, no. 2/3/4, pp. 313–323, 1994; R. Y. Shao, S. Lin, and M. P. C. Fossorier, *"Two Decoding Algorithms for Tailbiting Codes,"* *IEEE Transactions on Communications*, vol. 51, no. 10, pp. 1658–1665, 2003.
- **LDPC, Layered Min-Sum & Robust Pilot Filtering:** R. G. Gallager, *"Low-Density Parity-Check Codes,"* *IRE Transactions on Information Theory*, vol. 8, no. 1, pp. 21–28, 1962; J. Chen and M. P. C. Fossorier, *"Near Optimum Universal Belief Propagation Based Decoding of Low-Density Parity Check Codes,"* *IEEE Transactions on Communications*, vol. 50, no. 3, pp. 406–414, 2002; D. E. Hocevar, *"A Reduced Complexity Decoder Architecture via Layered Decoding of LDPC Codes,"* *IEEE Workshop on Signal Processing Systems (SiPS)*, pp. 107–112, 2004; P. J. Huber, *"Robust Estimation of a Location Parameter,"* *The Annals of Mathematical Statistics*, vol. 35, no. 1, pp. 73–101, 1964; K. E. Batcher, *"Sorting Networks and Their Applications,"* *AFIPS Spring Joint Computer Conference*, vol. 32, pp. 307–14, 1968.
- **Standards & Open-Source Benchmarks:** CCSDS `131.0-B` & `231.0-B`, ISO/IEC `18004` & `16022`, Bluetooth `v5.4`, EPCglobal Gen-2, ICAO Annex 10 Mode S, M17, WSJT-X, and FreeDV; benchmarked against [`aff3ct/aff3ct`](https://github.com/aff3ct/aff3ct), [`Opendigitalradio/ka9q-fec`](https://github.com/Opendigitalradio/ka9q-fec), [`quiet/libcorrect`](https://github.com/quiet/libcorrect), [`kgoba/ft8_lib`](https://github.com/kgoba/ft8_lib), [`drowe67/codec2`](https://github.com/drowe67/codec2), [`M17-Project/libm17`](https://github.com/M17-Project/libm17), [`zxing-cpp/zxing-cpp`](https://github.com/zxing-cpp/zxing-cpp), [`dlbeer/quirc`](https://github.com/dlbeer/quirc), [`dmtx/libdmtx`](https://github.com/dmtx/libdmtx), and [`flightaware/dump1090`](https://github.com/flightaware/dump1090).
