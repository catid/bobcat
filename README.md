# <img src="docs/logo.svg" alt="Bobcat logo" width="64" height="64" align="absmiddle">&nbsp; Bobcat (`BOBCAT_1.0`)

**Patent-free, zero-allocation soft-decision error correction for radio, wireless, and 2D optical links (`BSD-3-Clause`).**

Most decoders throw away signal-strength measurements by slicing every received symbol into a hard `0` or `1` before decoding. **Bobcat** keeps that per-bit confidence (signed integer log-likelihood ratios) and runs SIMD-accelerated soft-decision decoding behind a clean **50-function C99 ABI** (`include/bobcat/bobcat.h`) — delivering **`+0.4` to `+5.1 dB`** better weak-signal sensitivity, **`3×` to `290×`** faster execution than matched scalar/float baselines, **`0`** false accepts across **`147,849,216`** null-data trials, **`0`** hot-path heap allocations, and **`0`** floating-point or `libm` calls.

---

## Why Soft Decoding — and Why Bobcat Never Hallucinates Packets

- **Recover weaker signals without changing the transmitter:** Using per-bit confidence instead of hard bit slicing recovers QR codes under glare, weak-signal FT8/FreeDV/HF radio frames, satellite telemetry, and noisy BLE/RFID frames at **`+0.4` to `+5.1 dB`** lower SNR while staying 100% wire-compatible with existing standards.
- **No ghost packets from noise (`bobcat_verify`):** Aggressive soft decoders can easily invent a passing CRC out of pure static. Every soft decoder in Bobcat re-encodes its candidate back into exact wire bits and passes a pure-integer Bayesian posterior and no-signal ($`H_0`$) likelihood gate (`bobcat_verify`) accounting for both declared search looks and unsearched rival codewords.
- **Safe on failure (Verify-Then-Commit):** All work happens inside a caller-supplied 64-byte-aligned scratch buffer. If a frame is uncorrectable, ambiguous, or fails verification, **zero bytes** are written to caller output buffers, reports, ACKs, or persistent HARQ state.
- **Bit-identical across 8 CPU tiers & formally checked:** Auto-dispatches at runtime across `Scalar`, `SSSE3`, `AVX2`, `AVX2+GFNI`, `AVX-512`, `AVX-512+GFNI`, and baseline `ARMv8.0-A NEON` with **`0`** bit mismatches (`43,008` x86-64 golden cases + `ARMv8.0-A NEON` CTest parity) and **`64 / 64`** machine-checked zero-Mathlib Lean 4 theorems ([`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)).

---

## What Can Bobcat Decode?

Measured on an idle pinned **AMD Ryzen Threadripper 9980X** (`GCC 13.3 -O3`, `AVX-512+GFNI`, `0` heap allocations; full evidence in [`BENCHMARKS.md`](BENCHMARKS.md)):

| Real-World Link / Standard | C99 Family | AWGN Gain @ `FER = 0.01` | 9980X Single-Core Latency |
| :--- | :--- | :---: | :---: |
| **QR Codes, DataMatrix, Aztec-8, Cimbar, FX.25** | `bobcat_rs1b`, `bobcat_qr_header`, `bobcat_osd` | **`+3.16 dB`** QR Format ML<br>**`+4.50 dB`** QR `1-H` OSD-2<br>**`+0.66 dB`** `RS(44,28)` Chase | **`23.4 ns`** `RS(44,28)` (`B=64`/word)<br>**`92.4 ns`** Cimbar `RS(155,125)` (`290×`)<br>**`2.92 µs`** 64-lane soft RS (`67×`) |
| **Ham Radio (`FT8`, `MSK144`, `FST4`, `FreeDV`)** | `bobcat_ldpc_hf` (`22` profiles) | **`+0.90 dB`** FT8 BP+OSD-3<br>**`+1.15 dB`** MSK144 BP+OSD-2<br>**`+0.46 dB`** FreeDV DATAC0 | **`1.66 µs`** FT8 25-sweep BP (`136×`)<br>**`2.12 µs`** FT8 hybrid BP+OSD-2<br>**`3.20 µs`** FreeDV DATAC0 OSD-2 |
| **HF Fading & Impulse Noise (`QRN`, `IR-HARQ`)** | `bobcat_vara_hf` (`5` lifts, rates `7/8..1/4`) | **`+2.02 dB`** HF Control WAVA<br>QRN blanking + 2-RV IR-HARQ | **`0.37 µs`** QRN blanker (`16×32`)<br>**`55.2 µs`** 2-RV `k=512` IR-HARQ<br>Trusted-ref zero-false-ACK gate |
| **Satellite & Space Telemetry (`CCSDS`, `eBCH`)** | `bobcat_viterbi_wava`, `bobcat_osd`, `bobcat_ldpc_hf` | **`+4.51 dB`** `K=9` 4-pass WAVA<br>**`+2.78 dB`** `eBCH(128,64)` OSD-3<br>**`+1.74 dB`** `K=7` Viterbi · **`+1.23 dB`** TC128 | **`3.66 µs`** `K=9` 4-pass WAVA (`37×`)<br>**`7.86 µs`** `K=7` `1024b` Viterbi (`18×`)<br>**`13.4 µs`** `eBCH128` OSD-2 (`43×`) |
| **Digital Voice & Pagers (`M17`, `POCSAG`, `P25`, `DMR`, `BT`)** | `bobcat_golay_short` (`8` profiles) | **`+1.22 dB`** M17 Golay Turyn ML<br>**`+0.42 dB`** POCSAG `(32,21)` ML | **`1.49 µs`** M17 Turyn ML (`141×`)<br>Reduced syndrome trellises (`220` / `14,972` edges) |
| **Wireless & IoT (`BLE Coded PHY`, `RFID Gen2`, Opt-In `ADS-B`)** | `bobcat_ble`, `bobcat_rfid`, `bobcat_mlse`, `bobcat_adsb` | **`+5.11 dB`** RFID EPC List-16<br>**`+3.36 dB`** BLE `S=2` List-16<br>**`+3.34 dB`** ADS-B DF17 (opt-in) | **`3.76 µs`** BLE `S=2` `128b` List-8<br>**`12.9 µs`** RFID EPC FM0 List-16<br>**`4.99 µs`** ADS-B DF17 (`1.04 µs` FM0) |

*Standards & OSS Shootout Highlights:* Against 10 pinned open-source implementations in [`BENCHMARKS.md` §5](BENCHMARKS.md#5-out-of-tree-real-open-source-competitor-shootout-resultsoss_competitorscsv) (`aff3ct`, `ka9q-fec`, `libcorrect`, `ft8_lib`, `codec2`, `libm17`, `zxing-cpp`, `quirc`, `libdmtx`, `dump1090`), Bobcat delivers **`5.00×–14.8×`** (`B=1`) and **`70.5×–121.3×`** (`B=64`) faster hard-decision Reed–Solomon decoding (while 64-hypothesis soft GMD-Chase `RS(44,28)` adds `+0.66 dB` sensitivity at `0.56×` vs unverified hard-only `t=8` BDD), **`1.17×–1.59×`** faster noisy single-frame HF/CCSDS LDPC than `aff3ct` (**`1.92×–15.8×`** vs `ft8_lib` / `codec2`), **`478.5×`** faster M17 Golay soft ML and **`2.21×`** faster `eBCH(128,64)` soft decoding than `aff3ct`, and **`1.18×–33.9×`** faster `K=9` tail-biting WAVA than `libcorrect` / `ka9q-fec` / `aff3ct`—while adding full `bobcat_verify` $`H_0`$ false-acceptance gating. Wire profiles preserve exact upstream WSJT-X `MSK144` (`MSK80` Jenkins `nhash` and `MSK90` `CRC-13`) and CCSDS 231.0-B-4 `TC63` CLTU decoding (set `uap = BOBCAT_TC63_IGNORE_FILLER` to accept arbitrary trailing filler bit `63`). Mode S `ADS-B` (`bobcat_adsb_decode`) is **default-disabled** and requires explicit opt-in (`BOBCAT_EXPERIMENTAL_ADSB`) plus independent track confirmation for offline evaluation.

---

## Benchmarks at a Glance

![Bobcat Single-Core Latency and Tail Profile](docs/charts/bobcat_latency_overview.png)

![Bobcat Verified AWGN Coding Gains](docs/charts/bobcat_coding_gains.png)

![Bobcat Multi-Tier SIMD Scaling and Bit-Exact Parity](docs/charts/bobcat_isa_scaling.png)

Every latency, coding-gain, $`H_0`$ false-acceptance, cross-ISA golden, and SIMD-scaling table lives in **[`BENCHMARKS.md`](BENCHMARKS.md)** (sourced verbatim from `results/*.csv`).

---

## Quick Start (C99 & CMake)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

```c
#include "bobcat/bobcat.h"
#include <assert.h>
#include <stdint.h>

int main(void) {
    bobcat_context_t ctx;
    bobcat_verify_policy_t policy;
    _Alignas(64) uint8_t scratch[512];

    // 1. Auto-detect fastest safe SIMD tier (0 heap allocations)
    assert(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    assert(bobcat_verify_policy_init(&policy, sizeof(policy)) == BOBCAT_OK);
    policy.odds_bits = 19u;

    // 2. Convert Q12 matched-filter samples into signed integer LLRs (+ favors bit 0)
    const int16_t samples_q12[4] = { 4096, -4096, 256, 0 };
    int8_t llrs_q3[4] = { 0 };
    bobcat_ro_t rx_in = { samples_q12, sizeof(samples_q12) };
    bobcat_rw_t llr_out = { llrs_q3, sizeof(llrs_q3) };
    assert(bobcat_quantize(&ctx, &policy, rx_in, 8u, llr_out) == BOBCAT_OK);

    // 3. Gate candidate log-likelihoods through bobcat_verify before committing output
    const bobcat_candidate_t list[2] = {
        { 0, 0, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u },
        { -1310720, -1310720, 1u, BOBCAT_CHECK_REENCODE, 0u, 0u }
    };
    const bobcat_evidence_t ev = {
        sizeof(ev), BOBCAT_ABI_VERSION, BOBCAT_V_COMPLETE, 0u,
        BOBCAT_LOG_ZERO, 1310720
    };
    bobcat_verify_result_t res;
    bobcat_rw_t ws = { scratch, 384u };
    assert(bobcat_verify(&ctx, &policy, &ev, list, 2u, ws, &res) == BOBCAT_OK);
    assert(res.accepted == 1u && res.winner == 0u);
    return 0;
}
```

### Language Bindings (Self-Contained, Zero Hot-Path Allocations)

- **Rust (`bobcat-ec` / `bobcat-sys`):** [`bindings/rust/README.md`](bindings/rust/README.md) — safe zero-alloc `Context` & `Workspace` wrappers across all 50 C99 exports.
- **Go (`cgo`, `cgocheck2` & `-race` verified):** [`bindings/go/README.md`](bindings/go/README.md) — `0 allocs/op` steady-state decoding wrappers.
- **Python (`bobcat-fec`, PEP 3118 zero-copy):** [`bindings/python/README.md`](bindings/python/README.md) — `0 B / 0 B` `tracemalloc` steady-state `*_into` hot paths.

---

## Documentation & Formal Proofs

[ARMv8.0-A implementation notes](code_math.md) explain field arithmetic, metric packing and tie handling.

- **[`BENCHMARKS.md`](BENCHMARKS.md)** — Full certified 9980X latency, AWGN coding-gain, 147,849,216-trial $`H_0`$ false-accept, 43K golden parity, and 6-tier SIMD scaling tables.
- **[`math.md`](math.md)** — 5-minute mathematical overview of Bobcat's integer verification gate and five patent-free decoder families.
- **[`math_details.md`](math_details.md)** & **[`docs/math/`](docs/math/01-verification-and-vtc.md)** — Six split specification chapters covering `bobcat_verify`/`VTC`, `GFNI` RS transport, Turyn Golay & MRIP OSD, List Viterbi/WAVA/MLSE, HF LDPC/QRN/IR-HARQ/Wireless, and the full 64-theorem proof map ([`06-formal-proofs-map.md`](docs/math/06-formal-proofs-map.md)).
- **[`proofs/bobcat_bounds/README.md`](proofs/bobcat_bounds/README.md)** — Self-contained zero-Mathlib **Lean 4** suite closing all **`64 / 64`** public theorems (`0` custom axioms, automated `AxiomAudit.lean` kernel verification).
- **[`include/bobcat/bobcat.h`](include/bobcat/bobcat.h)** — Frozen 50-symbol `BOBCAT_1.0` C99 public API header.

## Acknowledgments

- **Self-Reciprocal CCSDS Reed-Solomon Kernels:** Constant-sharing palindromic LFSR schedules and register-resident ring layouts — Correspondence with Jeff Reid <jeffareid@jeffareid.net>.

## License

`BSD-3-Clause` — see [`LICENSE`](LICENSE).
