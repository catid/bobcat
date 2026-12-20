# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle">&nbsp; Bobcat — Soft-Decision Wireless & Radio FEC

**Bobcat is a clean-room, zero-allocation C99/C++20 soft-decision forward error correction and statistical frame-verification library (with Rust, Go, and Python bindings).** Decoding signed integer log-likelihood ratios (`LLRs`) instead of hard-sliced bits recovers weak-signal packets **`+0.25` to `+5.16 dB`** lower in $`E_b/N_0`$ than standard hard-decision or belief-propagation decoders at `FER = 0.01` under calibrated $`\le 2^{-20}`$ to $`\le 2^{-24}`$ false-accept guarantees.

## How It Works

Bobcat replaces floating-point trellis and iterative loops with deterministic fixed-point `SIMD` kernels for `15`–`8,192`-bit frames. **Unified soft-decision decoding** combines range-gated `uint8`/`uint16` GCD-factored `4`-pass `K=9` Wrap-Around Viterbi (`WAVA`, `2.25 µs`), short-degree tie-safe layered min-sum `LDPC` plus bit-sliced ordered-statistics decoding (`OSD`) across `22` `TC128`/`FT8`/`DATAC0` graphs (`1.27`–`2.87 µs`), `512`-triple Turyn Walsh `Golay(24,12)` `ML` (`20.8 ns` kernel), and isomorphic `Reed-Solomon` (`RS(44,28)` `24.1 ns/job`, `RS(155,125)` `85.9 ns/job`, `64`-lane `GMD-Chase`).

Lightning static (`QRN`) and ignition bursts inject amplitude outliers that corrupt Gaussian `LLR` scaling. Before decoding or `IR-HARQ` combining, a branchless `19`-comparator `9`-pilot median preprocessor (`212 ns` per `16×32` OFDM grid) normalizes symbol variance without `libm`, winsorizes spikes, and blanks burst-hit tones.

To stop list and `OSD` decoders from hallucinating valid CRCs out of static, every soft candidate is re-encoded to wire bits and gated by **`bobcat_verify`** (`208 ns` for `64` candidates) — a coset-invariant `Q16` Bayesian and Neyman–Pearson test against pure noise ($`H_0`$) and unsearched rival tail mass behind a zero-mutation Verify-Then-Commit (`VTC`) barrier (**`0 / 150,994,944`** empirical $`H_0`$ false accepts across `18` suites). Explore [`math.md`](math.md), [`math_details.md`](math_details.md), and [`proofs/`](proofs/bobcat_bounds/README.md) (`64` Lean 4 theorems).

## Where It's Useful

**HF digital radio & emergency messaging (`VARA HF`, `DATAC0`, `FT8`, `TC128`)** — Pull weak keyboard and telecommand frames through ionospheric fading without changing the air waveform. Bobcat gains **`+4.76 dB`** on `K=9` `WAVA` (`2.25 µs`), **`+1.80 dB`** on `VARA` HF control (`0` wrong), **`+1.19 dB`** on `TC128` (`1.27 µs`), **`+1.15 dB`** on `FreeDV DATAC0` vs `25`-sweep `BP` (`2.87 µs`, `0` wrong; `1.59×` vs `aff3ct`, `15.8×` vs `codec2`), and **`+0.60 dB`** on `FT8` (`1.48 µs` `BP-25`, `1.95 µs` `BP+OSD-2`).

**VHF/UHF digital voice & telemetry (`M17 Golay`, `POCSAG`, `Viterbi K=7`)** — Extend handheld and repeater fringe coverage where bounded-distance hard decoders drop headers. Bobcat gains **`+1.97 dB`** on `M17` `Golay(24,12)` Turyn `ML` (**`+1.90 dB`** matched-$`H_0`$ NP, **`+1.25 dB`** `16:1`-odds; `20.8 ns` kernel, `369 ns` cell-gated / `1.45 µs` analytic-gated), **`+1.74 dB`** on `Viterbi K=7` (`7.57 µs` for `1,024b`), and **`+0.36 dB`** on `POCSAG(32,21)`.

**Short-range IoT, BLE & aviation/RFID (`BLE Coded S=2`, `ADS-B DF17`, `UHF RFID EPC FM0`)** — Recover backscatter tags and long-range beacons from chip `LLRs` without ghost IDs. Bobcat gains **`+5.16 dB`** on `RFID Gen2 EPC` `FM0` list-`16` (`12.8 µs`, `0` wrong), **`+3.43 dB`** on `BLE S=2` (`3.62 µs` list-`8`, `0` wrong), and **`+3.22 dB`** on opt-in `ADS-B DF17` (`4.95 µs`, `0` wrong, **`0 / 50,331,648`** null false accepts; gated by `BOBCAT_EXPERIMENTAL_ADSB`).

**Optical & barcode error correction (`QR Format/Version`, `QR RS(44,28)`, `Cimbar RS(155,125)`)** — Decode glare-washed `2D` codes beyond byte-symbol limits. Bobcat gains **`+4.42 dB`** on `QR 1-H` `OSD-2` (`10.4 µs` kernel), **`+3.35 dB`** on `QR Format` `ML` (`431 ns`), **`+2.97 dB`** on `QR Version` `ML`, **`+2.66 dB`** on `eBCH(128,64)` `OSD-3` (`12.7 µs` `OSD-2`), and **`+0.71 dB`** on `RS(44,28)` `GMD-Chase` (`2.89 µs`), plus `24.1 ns/job` batched `RS(44,28)` and `85.9 ns/job` `RS(155,125)` (`23.1 ns/job` clean).

**Embedded & multi-platform SDR receivers (`x86-64` & `ARM64`)** — Run one `50`-symbol `BOBCAT_1.0` C99 ABI inside real-time IQ callbacks without heap jitter or `libm`. Runtime `SIMD` dispatch (`AVX-512+GFNI`..`SSSE3`, baseline `ARMv8.0-A NEON`, `Scalar`) guarantees bit-exact parity (`43,008` golden cases, `0` mismatches), `0` hot-path allocations, and $`\le 12\text{ KiB}`$ worker stack frames.

## Verified AWGN Coding Gains

![Bobcat Verified AWGN Soft-Decision Coding Gains](docs/charts/bobcat_coding_gains.png)

Full `20`-pair `9980X` waterfalls, `33` latency cells, `SIMD` scaling, and the `10`-library OSS shootout live in **[BENCHMARKS.md](BENCHMARKS.md)**:

- **Coding Gain (`dB` at `FER = 0.01`):** $`E_b/N_0`$ reduction at `1%` verified frame error rate (`1 - P_correct`) vs. matched hard or `25`-sweep `BP` decoding.
- **Decode Latency (`ns/job`):** Median (`p50`) single-core time per codeword/frame on an idle pinned core, including wire re-encode, `bobcat_verify`, and `VTC` commit.
- **False-Accept Bound ($`H_0`$):** Certified ceiling $`2^{-\texttt{fa\_bits}}`$ ($`2^{-20}`$ to $`2^{-24}`$) on accepting pure noise across declared looks (`0 / 150,994,944` empirical false accepts).

## Quick Start

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel && ctest --test-dir build --output-on-failure
```

Encode a `12`-bit `M17` `Golay(24,12)` block, flip `4` weak bits ($`\gt t = 3`$ hard limit), and verify soft `ML` recovery:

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
  void *raw = NULL;
  size_t ws = 0u, i;
  bobcat_context_t ctx;
  bobcat_verify_policy_t pol;
  bobcat_golay_short_params_t gp;
  bobcat_rx_t rx;
  bobcat_result_t rep;
  bobcat_ro_t tx_s = { tx, sizeof(tx) };
  bobcat_rw_t cw_s = { cw, sizeof(cw) }, out_s = { out, sizeof(out) }, ws_s = { NULL, 0u };
  int rc = 1;

  memset(&gp, 0, sizeof(gp));
  gp.struct_bytes = (uint32_t)sizeof(gp);
  gp.abi_version = BOBCAT_ABI_VERSION;
  gp.profile = BOBCAT_SHORT_M17;
  gp.algorithm = BOBCAT_SHORT_ML;
  if (bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK ||
      bobcat_verify_policy_init(&pol, sizeof(pol)) != BOBCAT_OK ||
      bobcat_golay_short_workspace_bytes(&gp, &ws) != BOBCAT_OK ||
      !(raw = malloc(ws + 64u))) goto done;
  pol.odds_bits = 6u;
  ws_s.data = (void *)(((uintptr_t)raw + 63u) & ~(uintptr_t)63u);
  ws_s.bytes = ws;
  if (bobcat_golay_short_encode(&ctx, &gp, tx_s, ws_s, cw_s) != BOBCAT_OK) goto done;

  for (i = 0u; i < 24u; ++i) {
    const uint8_t b = (uint8_t)((cw[i / 8u] >> (7u - (i % 8u))) & 1u);
    const int16_t m = (i == 2u || i == 7u || i == 13u || i == 19u) ? (int16_t)-160 : (int16_t)1800;
    llr[i] = b ? (int16_t)-m : m;
  }
  for (i = 0u; i < 16u; ++i) sync[i] = 1800;
  memset(&rx, 0, sizeof(rx));
  rx.policy = &pol;
  rx.data.data = llr;       rx.data.count = 24u;      rx.data.width = 16u;
  rx.reference.data = sync; rx.reference.count = 16u; rx.reference.width = 16u;
  if (bobcat_golay_short_decode_soft(&ctx, &gp, &rx, ws_s, out_s, &rep) == BOBCAT_OK &&
      rep.verify.accepted == 1u && memcmp(tx, out, sizeof(tx)) == 0) {
    printf("Recovered M17 Golay (%.1f bits log-odds) via %s\n",
           (double)rep.verify.log_post_ratio / 65536.0, bobcat_isa_name((bobcat_isa_t)ctx.active_isa));
    rc = 0;
  }
done:
  free(raw);
  return rc;
}
```

> **For production:** Reuse one `64`-byte-aligned workspace per thread (`0` steady-state allocations), pass disjoint sync/pilot observations in `rx.reference` for scale-robust $`H_0`$ gating, and keep `BOBCAT_EXPERIMENTAL_ADSB` off without multi-frame track confirmation. See [`bobcat.h`](include/bobcat/bobcat.h).

- **[BENCHMARKS.md](BENCHMARKS.md)** — `9980X` latency, AWGN coding gains, `150,994,944`-trial $`H_0`$ null suite, `SIMD` scaling, and `10`-library OSS shootout.
- **[math.md](math.md)**, **[math_details.md](math_details.md)**, **[code_math.md](code_math.md)** & **[proofs/](proofs/bobcat_bounds/README.md)** — `5`-minute overview, [`docs/math/`](docs/math/01-verification-and-vtc.md) chapters, `ARMv8.0-A` notes, and `64 / 64` Lean 4 proofs.
- **[bindings/](bindings/)** — Zero-allocation **[Rust](bindings/rust/README.md)** (`bobcat-ec`), **[Go](bindings/go/README.md)** (`cgo`), and **[Python](bindings/python/README.md)** (`bobcat-fec`) bindings.

## Credits, Prior Art & References

Created and maintained by **Christopher A. Taylor** (`catid/bobcat`, `<mrcatid@gmail.com>`) as a clean-room open-source BSD-3-Clause implementation ([`LICENSE`](LICENSE)).

- **Self-Reciprocal CCSDS Reed–Solomon Kernels:** Constant-sharing palindromic LFSR schedules and register-resident ring layouts — Correspondence with **Jeff Reid** (`<jeffareid@jeffareid.net>`).
- **Bayesian Erasure Rules & Hypothesis Testing:** G. D. Forney, Jr., *"Exponential Error Bounds for Erasure, List, and Decision Feedback Schemes,"* *IEEE Transactions on Information Theory*, vol. 14, no. 2, pp. 206–220, 1968; J. Neyman and E. S. Pearson, *"On the Problem of the Most Efficient Tests of Statistical Hypotheses,"* *Philosophical Transactions of the Royal Society of London A*, vol. 231, pp. 289–337, 1933; C. J. Clopper and E. S. Pearson, *"The Use of Confidence or Fiducial Limits Illustrated in the Case of the Binomial,"* *Biometrika*, vol. 26, no. 4, pp. 404–413, 1934.
- **Reed–Solomon, RiBM & Soft GMD-Chase Decoding:** I. S. Reed and G. Solomon, *"Polynomial Codes over Certain Finite Fields,"* *Journal of the Society for Industrial and Applied Mathematics*, vol. 8, no. 2, pp. 300–304, 1960; G. D. Forney, Jr., *"On Decoding BCH Codes,"* *IEEE Transactions on Information Theory*, vol. 11, no. 4, pp. 549–557, 1965; E. R. Berlekamp, *Algebraic Coding Theory*, McGraw-Hill, 1968, and *"Bit-Serial Reed-Solomon Encoders,"* *IEEE Transactions on Information Theory*, vol. 28, no. 6, pp. 869–874, 1982; J. L. Massey, *"Shift-Register Synthesis and BCH Decoding,"* *IEEE Transactions on Information Theory*, vol. 15, no. 1, pp. 122–127, 1969; D. Chase, *"A Class of Algorithms for Decoding Block Codes with Channel Measurement Information,"* *IEEE Transactions on Information Theory*, vol. 18, no. 1, pp. 170–182, 1972; D. V. Sarwate and N. R. Shanbhag, *"High-Speed Architectures for Reed-Solomon Decoders,"* *IEEE Transactions on Very Large Scale Integration (VLSI) Systems*, vol. 9, no. 5, pp. 641–655, 2001.
- **Extended Golay, Turyn Decomposition & Trellises:** M. J. E. Golay, *"Notes on Digital Coding,"* *Proceedings of the IRE*, vol. 37, p. 657, 1949; R. J. Turyn, in E. F. Assmus, Jr. and H. F. Mattson, Jr., AFCRL-67-0365, 1967; L. R. Bahl, J. Cocke, F. Jelinek, and J. Raviv, *"Optimal Decoding of Linear Codes for Minimizing Symbol Error Rate,"* *IEEE Transactions on Information Theory*, vol. 20, no. 2, pp. 284–287, 1974; J. K. Wolf, *"Efficient Maximum Likelihood Decoding of Linear Block Codes Using a Trellis,"* *IEEE Transactions on Information Theory*, vol. 24, no. 1, pp. 76–80, 1978; A. Vardy and Y. Be'ery, *"More Efficient Soft Decoding of the Golay Codes,"* *IEEE Transactions on Information Theory*, vol. 37, no. 3, pp. 667–672, 1991.
- **Ordered Statistics Decoding (OSD):** B. G. Dorsch, *"A Decoding Algorithm for Binary Block Codes and J-ary Output Channels,"* *IEEE Transactions on Information Theory*, vol. 20, no. 3, pp. 391–394, 1974; M. P. C. Fossorier and S. Lin, *"Soft-Decision Decoding of Linear Block Codes Based on Ordered Statistics,"* *IEEE Transactions on Information Theory*, vol. 41, no. 5, pp. 1379–1396, 1995.
- **Convolutional Viterbi, List Viterbi & WAVA:** A. J. Viterbi, *"Error Bounds for Convolutional Codes and an Asymptotically Optimum Decoding Algorithm,"* *IEEE Transactions on Information Theory*, vol. 13, no. 2, pp. 260–269, 1967; N. Seshadri and C.-E. W. Sundberg, *"List Viterbi Decoding Algorithms with Applications,"* *IEEE Transactions on Communications*, vol. 42, no. 2/3/4, pp. 313–323, 1994; R. Y. Shao, S. Lin, and M. P. C. Fossorier, *"Two Decoding Algorithms for Tailbiting Codes,"* *IEEE Transactions on Communications*, vol. 51, no. 10, pp. 1658–1665, 2003.
- **LDPC, Layered Min-Sum & Robust Pilot Filtering:** R. G. Gallager, *"Low-Density Parity-Check Codes,"* *IRE Transactions on Information Theory*, vol. 8, no. 1, pp. 21–28, 1962; J. Chen and M. P. C. Fossorier, *"Near Optimum Universal Belief Propagation Based Decoding of Low-Density Parity Check Codes,"* *IEEE Transactions on Communications*, vol. 50, no. 3, pp. 406–414, 2002; D. E. Hocevar, *"A Reduced Complexity Decoder Architecture via Layered Decoding of LDPC Codes,"* *IEEE Workshop on Signal Processing Systems (SiPS)*, pp. 107–112, 2004; P. J. Huber, *"Robust Estimation of a Location Parameter,"* *The Annals of Mathematical Statistics*, vol. 35, no. 1, pp. 73–101, 1964; K. E. Batcher, *"Sorting Networks and Their Applications,"* *AFIPS Spring Joint Computer Conference*, vol. 32, pp. 307–314, 1968.
- **Standards & Open-Source Benchmarks:** CCSDS `131.0-B` & `231.0-B`, ISO/IEC `18004` & `16022`, Bluetooth `v5.4`, EPCglobal Gen-2, ICAO Annex 10 Mode S, M17, WSJT-X, and FreeDV; benchmarked against [`aff3ct/aff3ct`](https://github.com/aff3ct/aff3ct), [`Opendigitalradio/ka9q-fec`](https://github.com/Opendigitalradio/ka9q-fec), [`quiet/libcorrect`](https://github.com/quiet/libcorrect), [`kgoba/ft8_lib`](https://github.com/kgoba/ft8_lib), [`drowe67/codec2`](https://github.com/drowe67/codec2), [`M17-Project/libm17`](https://github.com/M17-Project/libm17), [`zxing-cpp/zxing-cpp`](https://github.com/zxing-cpp/zxing-cpp), [`dlbeer/quirc`](https://github.com/dlbeer/quirc), [`dmtx/libdmtx`](https://github.com/dmtx/libdmtx), and [`flightaware/dump1090`](https://github.com/flightaware/dump1090).
