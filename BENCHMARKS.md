# Bobcat 2.0.0 benchmarks

Choose a measurement that matches your receiver. A single packet arriving at a deadline, a queue of 8,192 frames and a word already resident in a decoder kernel have different costs.

| Question | Measurements |
| --- | --- |
| How strong must the signal be? | [Bit-frame sensitivity](#bit-frame-sensitivity) and [fixed-signal checks](#fixed-signal-checks) |
| Can one frame meet a deadline? | [CPU and WebAssembly latency](#cpu-and-webassembly-latency) |
| How quickly can I drain a queue? | [Batch and GPU throughput](#batch-and-gpu-throughput) |
| What does a standard codec cost? | [Standards latency](#standards-latency) and [integrity checks](#quality-and-integrity) |
| How do I repeat a run? | [Build and replay](#build-and-replay) |

## Reading the measurements

- `n/k` gives transmitted bits and message bits. In Sip40 runs, 40 of the message bits are check bits. A 1,024-bit message carries 984 application bits.
- BLER is the fraction of attempted frames lost. Count rejections and wrong deliveries as losses. Report wrong deliveries separately. A verifier can prevent delivery of a bad candidate while still costing one lost frame.
- Sensitivity is the Es/N₀ in dB at 1% BLER under BPSK with additive white Gaussian noise. Lower is better. At code rate `k/n`, convert to Eb/N₀ by adding `10 log₁₀(n/k)` dB for message bits.
- Throughput in decimal information Gbps is `batch × k / (1,000 × elapsed_us)`. For coded throughput substitute `n`. For delivered application throughput count only accepted correct payload bits. Include queueing delay separately in a latency budget.
- p50 is the median, p99 is the 99th percentile. A p99 from a few hundred frames has only a few observations in the upper tail. Keep the trial count, operating point, verification limit, scratch profile and effort with every result.

## Bit-frame sensitivity

The full build accepts **2,147,516,416** integer shapes. The [grid maps](README.md#how-much-signal-and-time-do-you-need) cover **3,295 measured shapes** from 2 to 65,536 transmitted bits. The 12,181 Zen 5 jobs varied shape, candidate cap and effort. We observed **zero hard failures** and no error floors. Dots mark measurements. Color between dots is interpolated.

At 1% BLER, the gap measures how much more Es/N₀ DEEP needed than the finite-length PPV bound for binary-input Gaussian noise. Each row uses the bound for its own list size. Smaller gaps are better.

| Candidate limit | Shapes | Median | p90 | p95 | Max | Within 1 dB | Within 1.5 dB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Single-shot (`cap = 1`) | 3,295 | 0.52 dB | 1.13 dB | 1.34 dB | 5.22 dB | 2,822 (85.6%) | 3,200 (97.1%) |
| Verified list (`cap = 64`, `k ≥ 12`) | 2,914 | 0.32 dB | 0.81 dB | 0.93 dB | 2.48 dB | 2,819 (96.7%) | 2,901 (99.6%) |

Eleven very low-rate shapes had single-shot gaps of at least 3.2 dB. No list-64 gap reached that level.

### Single-frame comparisons

The [open-source panel](docs/charts/bobcat_competitor_comparison.png) covers 25 shapes from `48/24` to `64,800/54,000`, plotting both **Bobcat DEEP Verified (`L = 64`)** and **Bobcat DEEP Unverified (`L = 1`, zero verifier)** against every single-candidate open-source decoder on its list-matched BI-AWGN PPV bound. Both modes won or tied **48/48** matched pairs on sensitivity — with a median PPV gap of **0.35 dB** (max **0.83 dB**) verified and **0.43 dB** (max **0.88 dB**) unverified. At `174/91`, the gap was **0.27 dB** verified and **0.39 dB** unverified, versus **1.75 dB** for FT8 LDPC.

Bobcat had lower p50 latency in **32/48** pairs on one isolated Zen 5 core. Each decoder ran at its own 1% BLER threshold, in the steep part of the loss curve known as the waterfall.

| Frame | DEEP p50 | Open-source decoder | Decoder p50 | Speedup |
| --- | ---: | --- | ---: | ---: |
| 1,944/972 | 9.7 µs | Wi-Fi LDPC | 2,171 µs | 224× |
| 2,048/1,024 | 8.1 µs | LTE Turbo | 108 µs | 13.3× |
| 8,192/4,096 | 37.5 µs | AFF3CT LDPC | 1,780 µs | 47× |
| 64,800/54,000 | 548.5 µs | DVB-S2 AVX2 | 8,172 µs | 14.9× |
| 64,800/32,400 | 831.6 µs | DVB-S2 AVX2 | 11,782 µs | 14.2× |

Liquid-DSP, libcorrect, KA9Q and srsRAN were faster on some short and mid-length frames but needed 0.5–3.2 dB more signal. With a reusable plan at +6 dB, Bobcat’s clean p50 ranged from 0.37 to 0.89 µs for `48/24` through `174/91`.

For a head-to-head result, match dimensions, effective payload, operating point, allowed verification work and hardware. A decoder timed at its own threshold answers a different question from two receivers at the same signal. [5G reference controls](research/5g_reference_comparison.md) preserve mother lengths and rate matching. The [extended controls](research/5g_extended_controls.csv) mark 66 of 75 rows as in-spec. All 25 rows with a verification cap of 129 use the same list-64 reference as the cap-64 rows.

The [channel samples](results/channel_samples.csv) cover 15 shape and memory profile combinations at three signal levels each. At `96/48`, Bobcat lost 19 of 2,000 trials at −1.72 dB (0.95%), 22 of 2,000 at −1.82 dB (1.10%) and 29 of 2,000 at −1.92 dB (1.45%). Each percentage is a sample estimate.

## Fixed-signal checks

The [verified sweep driver](tests/fec/verified_sweep.cpp) seals random messages with Sip40, adds Gaussian noise, quantizes to Q4 and calls the public DEEP decoder on AVX-512. It compares every accepted frame with the original packed message. Four warm-ups precede each row. Time covers the call including verification and rejected attempts. Message generation, sealing and channel simulation are outside the timer.

All three tables record both timing and loss counts measured directly on Bobcat 2.0.0 (`8e25e9c`, GCC 13, AVX-512) on isolated Zen 5 core 46.

| Measurement | Rows | Frames | Losses | Wrong deliveries |
| --- | ---: | ---: | ---: | ---: |
| [Near-threshold points](results/unified_sweep.csv) | 52 | 13,312 | 228 | 0 |
| [Sensitivity points](results/unified_sensitivity.csv) | 250 | 89,600 | 3,968 | 0 |
| [Paired budgets](results/unified_floors.csv) | 38 | 77,824 | 17 | 0 |

The paired run lost 16 of 38,912 frames at `cap = 1` and 1 of 38,912 at `cap = 64`. The two settings share dimensions, signal levels and message streams. These selected points cannot establish a whole-grid recovery rate.

For longer experiments, [one seed group](results/unified_verification.csv) and [four groups](results/verified_search.csv) supply 50,000-frame inputs per setting. The first group is included in the four-group panel. Reuse the input columns and keep the resulting counts separate.

## CPU and WebAssembly latency

We measured DEEP at the 1% BLER waterfall for each of the 3,295 shapes on isolated Zen 5 core 46 with SMT sibling 110 idle. The cap was 64 for `k ≥ 40` and 1 for `k < 40`. We computed p50 and p99 for each shape, then summarized each across the grid.

| Per-shape decode time | Grid median | p90 | p95 | Max |
| --- | ---: | ---: | ---: | ---: |
| p50 | 31.2 µs | 141.7 µs | 269.2 µs | 2,357 µs |
| p99 | 581.6 µs | 2,422 µs | 3,529 µs | 14,606 µs |

### Cross-platform timings

Bobcat 2.0.0 (`8e25e9c`) produced identical decisions and verification-call counts on Zen 5 core 46, physical Grace core 30 and Node V8 SIMD128 on core 46. No platform delivered a wrong message.

The [noisy replay](results/noisy_decode.csv) uses identical observations on Zen 5, NVIDIA Grace and Node V8. Its [driver](tests/fec/channel_latency.cpp) uses an exact-message callback. This measures proposal recovery with a known reference, separate from the Sip40 timings. The [frame log](results/noisy_frames.csv) records statuses, callbacks and timing. The [window log](results/noisy_windows.csv) records scheduling interruptions.

| Shape and scratch profile | Es/N₀ | Frames per host | Misses per host | Zen 5 AVX-512 p50 µs | Grace NEON p50 µs | V8 SIMD128 p50 µs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 96/48, default | −1.82 | 128 | 1 | 60.23 | 59.65 | 68.85 |
| 2,048/1,024, default | −1.98 | 128 | 5 | 8.02 | 31.54 | 34.23 |
| 8,192/4,096, default | −2.15 | 128 | 0 | 31.96 | 178.87 | 157.52 |
| 8,192/4,096, 32 KiB | −1.99 | 128 | 0 | 280.43 | 928.33 | 26,897.86 |

The two 8,192-bit rows use different signal levels. The [clean timings](results/clean_decode.csv) cover 83 shapes. The [verified platform timings](results/verified_platforms.csv) report DEEP p50 and p99 for 18 shapes, each with 256 Sip40 frames and `cap = 64`.

### Download size

Freestanding SIMD128, Clang and LLD 20, `-O3`, stripped WebAssembly with Brotli quality 11. Decimal kB use 1,000 bytes. KiB use 1,024. These sizes exclude host buffers and runtime linear memory.

| Profile | Maximum n | Raw bytes | Compressed bytes | KiB |
| --- | ---: | ---: | ---: | ---: |
| AirGap | 256 | 68,964 | 27,327 | 26.7 |
| Caracal | 2,048 | 333,873 | 109,686 | 107.1 |
| Full | 65,536 | 555,972 | 180,463 | 176.2 |

All six modules exported 26 core functions, used zero imports and completed 131,584 V8 round trips each across all 32,896 AirGap shapes. The resulting digests agreed. Compiler and linker choices affect compressed size. The [freestanding checker](scripts/check_freestanding.py) reports the actual module sizes, imports, instruction checks and round trips for scalar and SIMD128.

## Batch and GPU throughput

The [companion guide](docs/CUDA_AND_COMPANIONS.md) describes packing and verification. CPU times include SIMD packing, decoding and callback verification. CUDA end-to-end times include host transfers and the synchronous call on pinned buffers. PHI4 and FAST4 start with packed inputs. Timings exclude setup, channel generation and warm-up. We recorded **zero wrong deliveries** across all companion runs.

### CPU comparisons

Bobcat decoded 64 frames at a time on one core with retry disabled (`r = 0`). The AVX runs used isolated Zen 5 core 46 with its SMT sibling idle. NEON ran on NVIDIA Grace. AFF3CT interleaved 16 frames, xdsopl used 32 and srsRAN ran on one thread.

Rates are end-to-end information Gbps at each decoder’s own 1% BLER threshold plus 0.5 dB. Multipliers compare Bobcat AVX-512 with the external decoder. A dash means no measurement.

| Frame | AVX-512 | AVX2 | Grace NEON | External decoder | External Gbps |
| --- | ---: | ---: | ---: | --- | ---: |
| 648/540 | 0.500008 | 0.512270 | 0.192339 | AFF3CT Wi-Fi LDPC | 0.271416 (**1.84×**) |
| 648/540 | 0.500008 | 0.512270 | 0.192339 | srsRAN 5G NR | 0.062403 (**8.01×**) |
| 1,944/972 | 0.167329 | 0.134473 | 0.037728 | srsRAN 5G NR | 0.060653 |
| 2,048/1,024 | 0.199581 | 0.158354 | 0.041913 | AFF3CT LTE Turbo | 0.053693 (**3.72×**) |
| 4,096/2,048 | 0.172633 | 0.131431 | — | AFF3CT LTE Turbo | 0.052638 (**3.28×**) |
| 8,192/4,096 | 0.149724 | 0.124415 | — | srsRAN 5G NR | 0.067399 |
| 16,200/7,200 | 0.116534 | 0.093677 | — | xdsopl DVB-S2 AVX2 | 0.122391 |
| 16,200/14,400 | 0.352587 | 0.308289 | — | xdsopl DVB-S2 AVX2 | 0.727419 |
| 64,800/32,400 | 0.048349 | 0.051044 | — | AFF3CT DVB-S2 | 0.038724 (**1.25×**) |
| 64,800/54,000 | 0.274143 | 0.321193 | — | xdsopl DVB-S2 AVX2 | 0.371261 |

At `648/540`, decode alone reached 0.532 Gbps on AVX-512, 0.547 Gbps on AVX2 and 0.205 Gbps on Grace NEON. The xdsopl decoder was faster than both Zen 5 batch paths at `16,200/7,200`, `16,200/14,400` and `64,800/54,000`.

Enabling DEEP retry (`r = 1`) on AVX-512 improves sensitivity at a cost in throughput. Each rate below uses the corresponding threshold plus 0.5 dB.

| Frame | 1% BLER without retry | With retry | Gbps without retry | With retry |
| --- | ---: | ---: | ---: | ---: |
| 648/540 | 3.73 dB | 2.40 dB | 0.500 | 0.035 |
| 2,048/1,024 | −1.47 dB | −1.86 dB | 0.200 | 0.147 |

Two AFF3CT controls had no matching Bobcat batch in this panel. The 5G NR control at `4,352/1,408` measured 0.039650 Gbps and CCSDS at `10,240/4,096` measured 0.067429 Gbps.

### GPU comparisons

Bobcat processed 8,192 frames per batch. Decoding used up to 24 iterations, no CPU retry and a signal 0.5 dB above each method’s estimated 1% threshold. Rates are host-to-host information Gbps, with kernel-only Gbps in parentheses where available.

| Frame | Method | RTX PRO 6000 Blackwell | NVIDIA GB300 | RTX PRO 2000 Blackwell |
| --- | --- | ---: | ---: | ---: |
| 1,944/972 | PHI4 | 3.865 (4.011) | 3.734 (3.781) | 0.856 |
| 1,944/972 | FAST4 | **9.627** (10.517) | 6.786 (6.950) | 1.991 |
| 2,048/1,024 | PHI4 | 4.566 (4.738) | 3.896 (3.948) | 0.919 |
| 2,048/1,024 | FAST4 | **9.990** (**10.711**) | 7.004 (7.126) | **2.029** |
| 8,192/4,096 | PHI4 | 1.894 (1.918) | 2.212 (2.225) | 0.343 |
| 8,192/4,096 | FAST4 | **8.775** (9.239) | 7.815 (7.875) | 1.470 |
| 16,200/7,200 | PHI4 | 2.674 (2.728) | 2.975 (2.995) | 0.457 |
| 16,200/7,200 | FAST4 | 4.508 (4.648) | 5.080 (5.115) | 0.794 |
| 16,200/14,400 | ENCODE | **108.167** (**224.315**) | **142.441** (162.935) | 27.278 |
| 64,800/32,400 | PHI4 | 0.855 (0.860) | **4.396** (4.429) | 0.176 |
| 64,800/32,400 | FAST4 | 7.211 (7.525) | 6.993 (7.038) | 1.229 |
| 64,800/54,000 | ENCODE | 95.239 (174.185) | **146.825** (165.779) | 21.748 |
| 64,800/54,000 | PHI4 | 2.241 (2.261) | **5.044** (5.070) | 0.466 |
| 64,800/54,000 | FAST4 | **9.250** (9.556) | 9.156 (9.212) | 1.668 |

On the RTX PRO 6000, FAST4 decoded `2,048/1,024` in **839.664 µs** end to end for **9.990 Gbps**. The kernel took 783.168 µs. Of 8,192 frames, 5 were lost (BLER 0.00061) and 0 were delivered incorrectly.

The GB300 encoded `64,800/54,000` in **3,012.88 µs** per batch for **146.825 Gbps** end to end (2,668.42 µs in the kernel). The RTX PRO 6000 peaked at `16,200/14,400` with **108.167 Gbps** in 1,090.58 µs end to end (525.888 µs in the kernel).

On the RTX PRO 6000, FAST4 was faster than PHI4 but needed more signal to reach 1% BLER.

| Frame | PHI4 threshold | FAST4 threshold | Extra signal for FAST4 |
| --- | ---: | ---: | ---: |
| 8,192/4,096 | −1.973 dB | −1.287 dB | +0.69 dB |
| 16,200/7,200 | −2.615 dB | −1.251 dB | +1.36 dB |

At `16,200/7,200`, byte-input PHI reached 1% BLER at −2.659 dB, giving it a 0.04 dB advantage over PHI4.

### GPU controls

The open-source controls ran for 20 iterations. All rates are end-to-end information Gbps. The RTX PRO 6000 columns compare the same dimensions. Wire codes, precision, stopping rules and verification work vary.

| Control | Frame | Control batch | RTX PRO 6000 control | Bobcat PHI4 | Bobcat FAST4 | GB300 control |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| cuLDPC Wi-Fi | 1,944/972 | 8,192 | 0.330907 | 3.865 | 9.627 | 1.20776 |
| Sionna min-sum | 1,944/972 | 8,192 | 0.0178 | 3.865 | 9.627 | — |
| Sionna min-sum | 2,048/1,024 | 8,192 | 0.0179 | 4.566 | 9.990 | — |
| Sionna min-sum | 8,192/4,096 | 8,192 | 0.0102 | 1.894 | 8.775 | — |
| Sionna min-sum | 16,200/7,200 | 4,096 | 0.0083 | 2.674 | 4.508 | — |
| `nr5g_cuda_ldpc` layered NMS | 12,672/4,224 | 8,192 | 1.1096 | — | — | 2.2802 |
| `nr5g_cuda_ldpc` layered NMS | 25,344/8,448 | 8,192 | 1.0907 | — | — | 2.2322 |

NVIDIA Sionna 2.2.1 exceeded 95 GiB of GPU memory at `16,200/7,200` with 8,192 frames, so its batch was 4,096. Bobcat used 8,192 throughout. The layered controls used Eb/N₀ of 2.0 dB and had no matching Bobcat dimensions.

### Which run produced each chart?

The [52-row recording](results/bobcat_companions.csv) and the [companion charts](docs/CUDA_AND_COMPANIONS.md) use the same Zen 5 (`643b906`) and RTX PRO 6000 measurements. They agree at the displayed precision. Int4 at `648/540` took 69.1189 µs for 0.500008 Gbps. FAST4 at `2,048/1,024` took 839.664 µs for 9.990 Gbps. The [plotter](scripts/plot_companion_throughput.py) recomputes each rate from batch size and elapsed time.

### Symbol decoding and feedback

The outer KV-RS(64,32) decoder ran at cost 64, width 4 and bit Es/N₀ of 2.5 dB with zero wrong words. Each word carries 224 application bits and a 32-bit CRC.

| Device | Batch | Words/s | Net Mbps |
| --- | ---: | ---: | ---: |
| Zen 5, one thread | 1 | 23,198 | 5.20 |
| Grace NEON, one thread | 1 | 18,765 | 4.20 |
| RTX PRO 2000 Blackwell | 8,192 | 590,808 | 132.3 |
| NVIDIA GB300 | 8,192 | 1,997,130 | 447.4 |
| RTX PRO 6000 Blackwell | 8,192 | 2,799,890 | 627.2 |

At `8,192/4,096` and Es/N₀ of −2.0 dB, IR-HARQ recorded **0 losses at RV0** on isolated Zen 5 core 46. Stopping on acknowledgment would require 200 transmissions for 200 messages. The benchmark exercised every round to measure mean decode call times of 26.62, 26.98, 26.96 and 26.97 µs for RV0 through RV3, respectively. No round delivered a wrong message.

At −2.5 dB, RV0 lost 44.5% of messages. Combining RV0 and RV1 recovered 100% with zero wrong deliveries.

## Standards latency

The [33-job table](results/bobcat_soft_decision_latency.csv) reports matching output hashes across all three processors. Entries below are median ns per job, **per word** for RS batches. Both Threadrippers used AVX-512 with GFNI and Arm used NEON. A kernel excludes surrounding API work.

| Operation | 9980X | 9985WX | Arm |
| --- | ---: | ---: | ---: |
| M17 public soft decode | 1,381.63 | 1,549.02 | 2,563.13 |
| Turyn ML kernel | 19.33 | 22.36 | 81.11 |
| RS(155,125) clean, one word | 120.43 | 138.86 | 580.54 |
| RS(155,125) clean, batch 64 | 17.70 | 20.50 | 94.84 |
| RS(155,125) 15 errors, one word | 367.02 | 428.86 | 1,666.22 |
| RS(155,125) 15 errors, batch 64 | 72.28 | 82.67 | 658.73 |
| RS(155,125) soft | 6,072.22 | 6,831.15 | 33,168.73 |
| RS(44,28) soft | 2,479.90 | 2,824.78 | 11,027.38 |
| K = 9 WAVA, four passes | 2,146.03 | 2,467.31 | 29,916.80 |
| QR-H order-two kernel | 9,489.06 | 10,874.21 | 22,375.20 |

The [timing blocks](results/latency.csv) are a separate recording. Use the [ISA measurements](results/isa_scaling.csv) for selector details.

The [open-source study](results/oss_competitors.csv) contains 5,760 checked frames across 90 rows, with two rejections and zero wrong frames. Compare the same workload and batch size. The `decoded_sha256` column identifies decoded output. The CSV omits acceptance masks and separate timings for accepted frames.

For a comparison on the same accepted frames, rerun the adapters with the [driver](bench/scripts/run_oss_shootout.py#L640). It checks acceptance masks, sample counts and separate timings. With 64 verified frames, only single frames and fully accepted batches of 64 qualify.

## Quality and integrity

| Evidence | What was counted |
| --- | --- |
| [Paired signal sweeps](results/quality.csv) | 2,313,000 frames across both arms. Of 1,156,500 Bobcat trials, 114,969 were rejected. The 2,424 wrong results include 751 search-only M17 results and 1,673 incorrect deliveries by public decoders. The [harness](bench/bench_bobcat.cpp#L4758) sets the false ACK field to zero unconditionally. |
| [Golden vectors](results/golden.csv) | 43,008 cases in 84 rows. Zero mismatches, output stores on error or allocations. |
| [Noise-only receivers](results/alarms.csv) | 150,994,944 attempts in 18 cells. Zero accepts, false ACKs or unverified outputs. |

Noise-only evidence measures false acceptance in the absence of transmission. It cannot estimate the wrong-message rate in the presence of a signal. For zero events in `N` independent trials with constant probability, the one-sided 95% upper limit is `1 − 0.05^(1/N)`. This is about 9.52 × 10⁻⁷ for each of the 16 cells with 3,145,728 attempts and 5.95 × 10⁻⁸ for each of the two cells with 50,331,648. Keep different noise laws separate.

## Build and replay

Use a fresh build directory. Record the source revision, compiler, flags, CPU model, clock policy, selected ISA, operating system and memory profile. Isolate a logical core and leave its SMT sibling idle. For GPUs record device, driver, toolkit, power state, buffer placement and transfer boundary. Save all repeats including rejects.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBOBCAT_BUILD_BENCH=ON \
  -DBOBCAT_BUILD_SOFT_DECISION=ON -DBOBCAT_ENABLE_COMPANION_MODULES=ON \
  -DBOBCAT_ENABLE_PGO=OFF -DBOBCAT_TEST_HOOKS=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

### Replay a verified bit frame

On AVX-512 Linux use GCC 13 and libstdc++ for matching normal samples. The fixed-signal runs used isolated core 46. Substitute an available isolated CPU on your host. Each input line supplies `n k cap Es/N₀_dB frames seed_group`. Use `40 < k < n`. The driver emits a CSV header followed by one row per input line.

```sh
g++-13 -std=c++20 -O3 -Iinclude -fno-exceptions -fno-rtti -fno-lto \
  tests/fec/verified_sweep.cpp build/libbobcat_static.a -o build/verified_sweep
echo '1024 552 64 -1.39 256 183101' | taskset -c 46 build/verified_sweep
echo '1024 552 1 1 50000 183105' | taskset -c 46 build/verified_sweep --loss-only
python3 -B -W error::UserWarning scripts/plot_verified.py --output build/plots
```

The plotter reads the bundled tables in `results/`, including the recorded zero-loss floor rows. To reproduce the timed sweep, put the seed group after the frame count. Repeat with `unified_sensitivity.csv` and `unified_floors.csv` and distinct output filenames. Add `--loss-only` to skip timing.

```sh
tail -n +2 results/unified_sweep.csv | cut -d, -f1-6 | \
  python3 -c 'import csv,sys
for n,k,cap,db,seed,count in csv.reader(sys.stdin):
    print(n,k,cap,db,count,seed)' | taskset -c 46 build/verified_sweep > build/replay.csv
```

For cross-platform replay, use [build_channel_latency.sh](scripts/build_channel_latency.sh) in `native`, `neon` or `wasm` mode. Run `native` before `python3 -B scripts/channel_latency.py generate`. For `wasm`, first build the Full objects with `BOBCAT_MAX_BLOCK=65536 bash scripts/build_freestanding.sh build-wasm simd128`. Reuse the generated `build-channel/data` on all hosts. Check the CPU and sibling assignments in the [driver](scripts/channel_latency.py). Run its `Zen`, `Grace` and `V8` actions on the respective hosts. Collect their CSV and window files before invoking `compare` in a disposable checkout, as it writes result tables.

### Check WebAssembly

Use Clang and LLD 20, WABT and Node with Brotli support. Override `CXX_WASM` and `WASM_LD` when the tools have different names.

```sh
BOBCAT_MAX_BLOCK=256 bash scripts/build_freestanding.sh build/airgap simd128
python3 -B scripts/check_freestanding.py --build-dir build/modules > build/modules.csv
```

### Run standards and companion checks

The [standards harness](bench/bench_bobcat.cpp) supports `--smoke` and `--full`. Supply the correct processor label and core. Use `--certify-h0 --alarms-only` for dedicated noise trials. The plotting command below reads the bundled tables. To inspect a local run set its input directory to that run’s output.

```sh
build/bench/bench_bobcat --smoke --cpu 16 --host local --out-dir build/smoke
build/bench/bench_bobcat --full --cpu 16 --host local --out-dir build/full
python3 -B -W error::UserWarning bench/scripts/plot_bobcat_benchmarks.py \
  --input-dir results --out-dir build/standards-plots
python3 -B bench/scripts/run_oss_shootout.py --self-test
```

The [external comparison driver](bench/scripts/run_oss_shootout.py) needs its own adapter builds, vector banks and binary digests for live comparisons. Its self-test checks the driver only. Use the [companion build instructions](docs/CUDA_AND_COMPANIONS.md#build-and-link) for hardware tests. The in-tree runners do not recreate the external full-grid heatmaps or multi-device data.
