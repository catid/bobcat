# Bobcat 1.0.0 benchmarks

A receiver needs to know how quickly clean frames finish, how long difficult frames can take, and how often a frame is actually recovered. The tables below keep those questions separate. The comparison below gives the fitted thresholds. The fixed-signal sweeps and companion tables link to their recorded inputs.

[Bit FEC](#bit-fec) · [Open-source comparisons](#open-source-comparisons) · [Heatmaps](#coverage-by-frame-shape) · [Companion](#companion-latency) · [Noise trials](#noise-and-integrity) · [Reproduction](#reproduce-the-checks)

## Bit FEC

### Open-source comparisons

At **128/64**, Bobcat DEEP reached 1% block loss at **−1.786 dB** with a **5.167 µs** median decode. AFF3CT SCL-32 reached it at −1.483 dB with a 35.243 µs median. Both reserve 16 of the 64 message bits for a check. At **64/32**, srsRAN SSC finishes faster and needs a stronger signal. The choice depends on the time and signal budgets.

![Required signal relative to a list-size reference and latency for 25 frame shapes](docs/charts/bobcat_competitor_comparison.png)

**Reading the figure.** The upper panel subtracts an estimated Polyanskiy–Poor–Verdú (PPV) finite-blocklength reference from each fitted threshold. The calculation uses the binary-input AWGN information-density mean and variance, a Gaussian approximation to the total information density over `n` symbols and a hypothesis-test target of `L / 2^k`. The figure uses `L = 64` for Bobcat with CRC and for the searches at 96/48 and 128/104 with one million queries and a 64-candidate budget. It uses `L = 32` or `8` for the respective AFF3CT SCL decoders and `L = 1` for single-candidate decoders, including those that check the result.

Across the **25** plotted shapes, DEEP’s median gap is **0.39 dB**. Each shape has equal weight. At 1,024/896 the SCL-32 gap is about 0.01 dB smaller even though DEEP needs less signal. Different list sizes shift the reference.

The speed ratios highlighted in the chart apply to selected examples. At 64/32, SCL-32 takes 20.561 µs versus 28.342 µs for DEEP. At 512/448 it takes 95.542 µs versus 45.027 µs. The ability to choose arbitrary dimensions comes from combining algebraic construction with a bank of reusable graphs.

**Reading the table.** Each pair in the head-to-head table gives **Bobcat DEEP / comparison decoder**. Signal is coded-symbol Es/N₀ in dB for BPSK with additive white Gaussian noise. Lower is better. The table gives the actual fitted thresholds, before subtracting any reference. A lost block means a rejection or incorrect message. The single-frame, single-thread timings on a Threadripper 9980X use each decoder’s own 1% crossing. They measure different signal levels.

- `n/k` gives transmitted bits and message bits. A check of `t` bits leaves `k − t` payload bits. Zero means no added verifier. Matching dimensions alone does not imply equal payloads, verification strength or interoperable codewords.
- Bobcat reuses an initialized plan and permits up to 64 verifier calls. The receiver uses signed Q4 observations. Each signal point uses 800–5,000 frames depending on length. The fit takes a running minimum in ascending signal order and interpolates log block loss between adjacent points bracketing 1%. Small differences can reflect sampling noise.
- Wi-Fi uses 802.11n/ac LDPC. DVB-S2 uses AVX2 and one frame per call. The bounded-search rows give the query limit from the figure. For several limits at one shape the figure uses the lowest threshold. It also takes the lower of the two Turbo thresholds where both exist. The table retains both Turbo measurements.

<details>
<summary>All 52 head-to-head measurements across the plotted shapes</summary>

| n/k | Comparison decoder | Check bits | 1% loss, dB | Median decode, µs |
| ---: | --- | ---: | ---: | ---: |
| 48/24 | Liquid-DSP Golay | 11 / 0 | −2.024 / +2.443 | 2.373 / 0.060 |
| 64/32 | AFF3CT SCL-32 | 11 / 11 | −1.928 / −1.658 | 28.342 / 20.561 |
| 64/32 | AFF3CT SCL-8 | 11 / 11 | −1.928 / −1.084 | 28.342 / 5.438 |
| 64/32 | srsRAN 5G NR SSC | 11 / 11 | −1.928 / +0.798 | 28.342 / 1.463 |
| 64/32 | Bounded search, 100k | 11 / 0 | −1.928 / +1.999 | 28.342 / 1.772 |
| 72/64 | Liquid-DSP SECDED | 16 / 0 | +2.703 / +6.180 | 2.203 / 0.050 |
| 96/48 | srsRAN 5G NR SSC | 16 / 16 | −1.894 / +0.874 | 39.299 / 2.854 |
| 96/48 | LTE Turbo | 16 / 16 | −1.894 / +0.699 | 39.299 / 4.917 |
| 96/48 | Bounded search, 1M | 16 / 16 | −1.894 / +2.467 | 39.299 / 3.205 |
| 128/64 | AFF3CT SCL-32 | 16 / 16 | −1.786 / −1.483 | 5.167 / 35.243 |
| 128/64 | AFF3CT SCL-8 | 16 / 16 | −1.786 / −1.100 | 5.167 / 8.943 |
| 128/64 | srsRAN 5G NR SSC | 16 / 16 | −1.786 / +0.344 | 5.167 / 3.015 |
| 128/64 | LTE Turbo | 16 / 16 | −1.786 / +0.391 | 5.167 / 6.870 |
| 128/64 | AFF3CT LDPC | 16 / 0 | −1.786 / +0.599 | 5.167 / 5.849 |
| 128/64 | Bounded search, 100k | 16 / 0 | −1.786 / +3.488 | 5.167 / 3.515 |
| 128/104 | AFF3CT SCL-32 | 16 / 16 | +1.973 / +2.131 | 5.728 / 28.693 |
| 128/104 | AFF3CT SCL-8 | 16 / 16 | +1.973 / +2.465 | 5.728 / 7.511 |
| 128/104 | srsRAN 5G NR SSC | 16 / 16 | +1.973 / +3.808 | 5.728 / 2.944 |
| 128/104 | Bounded search, 1M | 16 / 16 | +1.973 / +3.036 | 5.728 / 4.006 |
| 256/128 | AFF3CT SCL-32 | 16 / 16 | −1.782 / −1.511 | 10.726 / 67.161 |
| 512/256 | AFF3CT SCL-32 | 16 / 16 | −1.826 / −1.541 | 22.965 / 116.965 |
| 512/256 | AFF3CT SCL-8 | 16 / 16 | −1.826 / −1.260 | 22.965 / 29.214 |
| 512/256 | srsRAN 5G NR SSC | 16 / 16 | −1.826 / −0.125 | 22.965 / 14.872 |
| 512/256 | LTE Turbo | 16 / 16 | −1.826 / −0.610 | 22.965 / 25.417 |
| 512/448 | AFF3CT SCL-32 | 16 / 16 | +2.909 / +3.189 | 45.027 / 95.542 |
| 512/448 | AFF3CT SCL-8 | 16 / 16 | +2.909 / +3.434 | 45.027 / 25.718 |
| 512/448 | LTE Turbo | 16 / 16 | +2.909 / +5.038 | 45.027 / 44.306 |
| 648/324 | Wi-Fi LDPC | 16 / 0 | −1.440 / −0.552 | 7.431 / 517.322 |
| 648/540 | Wi-Fi LDPC | 16 / 0 | +2.705 / +3.395 | 13.911 / 632.654 |
| 648/540 | AFF3CT LDPC | 16 / 0 | +2.705 / +3.122 | 13.911 / 24.737 |
| 1,024/128 | AFF3CT SCL-32 | 16 / 16 | −8.964 / −8.548 | 19.680 / 134.942 |
| 1,024/128 | srsRAN 5G NR SSC | 16 / 16 | −8.964 / −6.832 | 19.680 / 13.510 |
| 1,024/512 | AFF3CT SCL-32 | 16 / 16 | −1.670 / −1.615 | 7.421 / 211.176 |
| 1,024/512 | AFF3CT SCL-8 | 16 / 16 | −1.670 / −1.403 | 7.421 / 56.434 |
| 1,024/512 | srsRAN 5G NR SSC | 16 / 16 | −1.670 / −0.439 | 7.421 / 26.299 |
| 1,024/512 | AFF3CT Turbo | 16 / 16 | −1.670 / −1.028 | 7.421 / 54.872 |
| 1,024/512 | LTE Turbo | 16 / 16 | −1.670 / −0.950 | 7.421 / 52.258 |
| 1,024/896 | AFF3CT SCL-32 | 16 / 16 | +3.150 / +3.158 | 25.819 / 162.323 |
| 1,024/896 | LTE Turbo | 16 / 16 | +3.150 / +4.498 | 25.819 / 92.077 |
| 1,296/648 | Wi-Fi LDPC | 16 / 0 | −1.718 / −0.788 | 14.081 / 1,215.004 |
| 1,944/972 | Wi-Fi LDPC | 16 / 0 | −1.914 / −0.919 | 22.453 / 2,170.809 |
| 1,944/1,620 | Wi-Fi LDPC | 16 / 0 | +2.592 / +2.979 | 22.233 / 2,766.188 |
| 2,048/1,024 | AFF3CT SCL-32 | 16 / 16 | −1.916 / −1.768 | 9.083 / 391.444 |
| 2,048/1,024 | AFF3CT Turbo | 16 / 16 | −1.916 / −1.237 | 9.083 / 108.262 |
| 2,048/1,024 | LTE Turbo | 16 / 16 | −1.916 / −1.154 | 9.083 / 105.407 |
| 2,048/1,723 | AFF3CT LDPC | 16 / 0 | +2.685 / +3.067 | 25.218 / 119.448 |
| 4,096/2,048 | LTE Turbo | 16 / 16 | −2.127 / −1.321 | 22.424 / 201.110 |
| 8,192/4,096 | AFF3CT LDPC | 16 / 0 | −2.275 / −1.521 | 39.620 / 1,779.636 |
| 16,200/7,200 | DVB-S2 AVX2 | 16 / 0 | −2.883 / −2.308 | 193.351 / 2,458.278 |
| 16,200/14,400 | DVB-S2 AVX2 | 16 / 0 | +2.931 / +3.261 | 125.428 / 953.614 |
| 64,800/32,400 | DVB-S2 AVX2 | 16 / 0 | −2.517 / −1.941 | 1,201.495 / 11,782.052 |
| 64,800/54,000 | DVB-S2 AVX2 | 16 / 0 | +1.774 / +2.130 | 801.093 / 8,171.515 |

</details>

The **26th shape**, 174/91, is outside the horizontal axis. This run uses 14 check bits on both sides. Bobcat DEEP measured **−1.496 dB** and **8.753 µs** versus **+0.491 dB** and **11.187 µs** for FT8 belief propagation. Using the chart’s list-size convention, the references are −1.718 dB for Bobcat and −1.307 dB for FT8. That gives **0.22 dB** and **1.80 dB**, respectively. The 2.19 dB FT8 callout in the image does not match the list-size calculation. Even using a common 64-candidate reference would give 2.21 dB for FT8.

For equal payloads without verification, the 48/24 and 72/64 Bobcat thresholds are −0.230 and +4.351 dB at cap one. The corresponding Liquid-DSP thresholds are +2.443 and +6.180 dB. Liquid-DSP has the lower median latency at both shapes. See the [batch guide](docs/CUDA_AND_COMPANIONS.md) for a different workload with 64 queued frames.

<details>
<summary>DEEP and BALANCED measurements for each of the 25 plotted shapes</summary>

Each pair gives **DEEP / BALANCED**. The clean run uses the larger of +6 dB and the fitted crossing plus 3 dB. The final two columns are percentiles at the crossing. The comparison uses 11 or 16 check bits and up to 64 verifier calls for both modes.

| n/k | Check bits | 1% loss, dB | Gap, dB | Clean p50, µs | p50, µs | p99, µs |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 48/24 | 11 | −2.024 / −1.854 | 0.566 / 0.736 | 0.220 / 0.220 | 2.373 / 2.203 | 184.056 / 79.550 |
| 64/32 | 11 | −1.928 / −1.824 | 0.386 / 0.490 | 0.200 / 0.210 | 28.342 / 28.092 | 298.959 / 120.321 |
| 72/64 | 16 | 2.703 / 2.828 | 0.428 / 0.553 | 0.281 / 0.261 | 2.203 / 2.163 | 261.643 / 89.815 |
| 96/48 | 16 | −1.894 / −1.740 | 0.202 / 0.356 | 0.251 / 0.250 | 39.299 / 39.409 | 485.680 / 172.068 |
| 128/64 | 16 | −1.786 / −1.731 | 0.239 / 0.294 | 0.281 / 0.290 | 5.167 / 4.687 | 98.788 / 70.396 |
| 128/104 | 16 | 1.973 / 2.064 | 0.329 / 0.420 | 0.331 / 0.351 | 5.728 / 5.809 | 108.103 / 61.963 |
| 256/128 | 16 | −1.782 / −1.742 | 0.232 / 0.272 | 0.521 / 0.531 | 10.726 / 10.706 | 127.061 / 122.324 |
| 512/256 | 16 | −1.826 / −1.795 | 0.291 / 0.322 | 28.703 / 28.693 | 22.965 / 22.604 | 423.105 / 347.502 |
| 512/448 | 16 | 2.909 / 2.927 | 0.177 / 0.195 | 49.745 / 49.745 | 45.027 / 44.017 | 953.231 / 731.639 |
| 648/324 | 16 | −1.440 / −1.372 | 0.722 / 0.790 | 7.972 / 8.502 | 7.431 / 7.281 | 315.294 / 180.441 |
| 648/540 | 16 | 2.705 / 2.948 | 0.645 / 0.888 | 12.799 / 13.481 | 13.911 / 13.140 | 526.631 / 201.223 |
| 1,024/128 | 16 | −8.964 / −8.925 | 0.267 / 0.306 | 36.004 / 33.731 | 19.680 / 20.081 | 397.497 / 353.291 |
| 1,024/512 | 16 | −1.670 / −1.624 | 0.581 / 0.627 | 6.310 / 6.449 | 7.421 / 7.311 | 232.460 / 165.689 |
| 1,024/896 | 16 | 3.150 / 3.206 | 0.458 / 0.514 | 16.505 / 15.182 | 25.819 / 23.726 | 983.537 / 463.316 |
| 1,296/648 | 16 | −1.718 / −1.655 | 0.579 / 0.642 | 14.021 / 14.031 | 14.081 / 13.630 | 259.490 / 127.932 |
| 1,944/972 | 16 | −1.914 / −1.846 | 0.457 / 0.525 | 21.262 / 21.432 | 22.453 / 20.831 | 939.361 / 103.546 |
| 1,944/1,620 | 16 | 2.592 / 2.725 | 0.654 / 0.787 | 34.101 / 32.499 | 22.233 / 21.282 | 516.065 / 116.215 |
| 2,048/1,024 | 16 | −1.916 / −1.862 | 0.464 / 0.518 | 2.163 / 2.324 | 9.083 / 8.433 | 859.100 / 72.589 |
| 2,048/1,723 | 16 | 2.685 / 2.822 | 0.629 / 0.766 | 32.989 / 35.744 | 25.218 / 22.674 | 1,192.892 / 161.492 |
| 4,096/2,048 | 16 | −2.127 / −2.107 | 0.362 / 0.382 | 9.564 / 9.565 | 22.424 / 22.614 | 455.054 / 195.774 |
| 8,192/4,096 | 16 | −2.275 / −2.196 | 0.301 / 0.380 | 11.377 / 11.317 | 39.620 / 35.964 | 512.690 / 99.539 |
| 16,200/7,200 | 16 | −2.883 / −2.879 | 0.504 / 0.508 | 96.154 / 97.577 | 193.351 / 191.037 | 1,260.924 / 1,000.983 |
| 16,200/14,400 | 16 | 2.931 / 2.933 | 0.249 / 0.251 | 74.151 / 74.442 | 125.428 / 125.458 | 1,893.575 / 1,515.958 |
| 64,800/32,400 | 16 | −2.517 / −2.514 | 0.212 / 0.215 | 383.766 / 384.187 | 1,201.495 / 1,211.900 | 8,873.100 / 7,590.513 |
| 64,800/54,000 | 16 | 1.774 / 1.796 | 0.121 / 0.143 | 303.526 / 305.118 | 801.093 / 724.027 | 6,592.544 / 3,985.857 |

</details>

### Coverage by frame shape

The heatmaps sample **3,295** shapes with lengths from 2 to 65,536 bits. Dots mark measurements. The colors between them interpolate. The panels exclude the uncoded identity diagonal even though the API accepts it.

| DEEP search at 1% block loss | Median gap | 90th percentile | Points at least 3.2 dB above reference |
| --- | ---: | ---: | ---: |
| One candidate | 0.55 dB | 1.15 dB | 12 |
| Verified list of up to 64, 2,914 points with k ≥ 12 | 0.35 dB | 0.89 dB | 0 |

![Gap to the finite-blocklength reference by message length and code rate for single-candidate and verified decoding](docs/charts/bobcat_1_0_heatmap_perf_kn.png)

Across the Zen 5 latency grid, the median of the per-shape p50 values is **22.1 µs**. The median of the per-shape p99 values is **398.5 µs**. The largest p99 is **25,427 µs**. Size a deadline using the point nearest the actual frame and check it with the intended channel and verifier.

![Per-shape median and 99th percentile decode latency on one Zen 5 core](docs/charts/bobcat_1_0_heatmap_latency_kn.png)

### Fixed-signal checks

The [multi-rate sweep](results/unified_sweep.csv) measures public DEEP decoding with a 64-call verifier across 52 `(n, k)` shapes on an isolated Zen 5 core. Each point uses 256 frames after warm-up. The samples give a latency check and a count of losses at a fixed signal level. They are too small to establish a 1% crossing or certify a floor. The [driver](tests/fec/verified_sweep.cpp) counts rejections and incorrect deliveries as losses.

![Multi-rate decode times and losses at twelve selected frame shapes](docs/charts/unified_sweep.png)

The [signal sweep](results/unified_sensitivity.csv) covers 50 shapes. Each has four signal levels at cap 64 with 384 frames per point and a separate single-call probe of 256 frames. The figure shows four payload sizes in a 1,024-bit frame.

![Measured block loss as signal quality changes at a fixed verifier budget](docs/charts/bobcat_fec_api_bler.png)

The [paired checks](results/unified_floors.csv) use the same signal and random bank for both budgets at each of 19 shapes. Each of the 38 settings recorded zero losses and zero wrong payloads in 2,048 frames. The largest p99 was 151.5 µs.

![99th percentile decode time for one and 64 allowed verifier calls at matched channel settings](docs/charts/bobcat_fec_verifier_budget.png)

The [50,000-frame checks](results/unified_verification.csv) cover 19 shapes at both budgets. On bank 183105 the receiver rejected 0 of 950,000 frames at cap 64 and 2 of 950,000 at cap one. Across [four banks](results/verified_search.csv), it rejected 0 of 3,800,000 at cap 64 and 5 of 3,800,000 at cap one, with zero wrong payloads.

The signal differs between budgets for 12 of those 19 shapes. Use the paired checks above for a comparison at equal signal quality.

At 1,024/552 and −1.39 dB the sweep measured a 13.2 µs median and 461.5 µs p99 with 10 rejections in 256 frames. At 2,048/1,024 and −1.902 dB it measured 8.3 µs median and 168.2 µs p99 with 1 rejection. At 4,096/3,840 (+4.09 dB) and 4,096/3,968 (+5.05 dB) it measured 42.2 / 2,196.0 µs and 51.5 / 2,196.5 µs (both under 2.20 ms p99), and at 6,144/5,952 (+5.10 dB) it measured 185.5 µs median and 8.45 ms p99.

The [folded-trellis checks](results/folded_search.csv) use 50,000 frames per setting at lengths 4,096, 8,192 and 65,536. The 32 KiB and full-memory decoders match on loss digests across all eight settings. See the [manifest](CODE_MANIFEST.md#verification) for verification methods and limits.

### Bit FEC across platforms

The [cross-platform records](results/verified_platforms.csv) cover 18 frame shapes with one thread per target. All three receivers use DEEP search with a budget of 64 calls. The channel is BPSK with additive white Gaussian noise at the estimated 1% block loss point for each shape.

Each row pairs Zen 5 AVX-512 and Grace NEON with WebAssembly SIMD128 on Node.js 22.18.0 on Zen 5. The CSV preserves the signal levels and timing percentiles for these runs. Match signal levels as well as frame sizes when comparing with other sweeps.

![Median and p99 decode times in microseconds on Zen 5, Grace and Node V8 for 18 matched signal settings](docs/charts/bobcat_fec_latency_3isa.png)

## Companion latency

The [companion CSV](results/bobcat_soft_decision_latency.csv) covers **33 jobs** across the Threadripper 9980X and Threadripper PRO 9985WX (Zen 5, AVX-512 with GFNI), and Arm Neoverse (NEON). All 33 output hashes agree across processors. Every row reports `PASS`. Only rows with a numeric target have a timing ceiling.

Values are **median nanoseconds per job**. The reducer divides elapsed nanoseconds by jobs in each timing block, then takes the median across blocks. The p99 columns in the CSV are medians of block p99 values. Batch RS values are per word. Kernel timings exclude the surrounding public decode.

| Job | 9980X | 9985WX | Arm | 9980X target | Arm target |
| --- | ---: | ---: | ---: | ---: | ---: |
| M17 public soft decode | 1381.63 | 1549.02 | 2563.13 | — | — |
| Turyn ML kernel | 19.33 | 22.36 | 81.11 | 21.5 | 106.2 |
| RS(155,125), clean × 1 | 120.43 | 138.86 | 580.54 | 200.0 | — |
| RS(155,125), clean × 64 | 17.70 | 20.50 | 94.84 | 50.0 | — |
| RS(155,125), 15 errors × 1 | 367.02 | 428.86 | 1666.22 | 475.0 | — |
| RS(155,125), 15 errors × 64 | 72.28 | 82.67 | 658.73 | 97.0 | — |
| RS(155,125), soft | 6072.22 | 6831.15 | 33168.73 | 7200.0 | — |
| RS(44,28), soft | 2479.90 | 2824.78 | 11027.38 | 4200.0 | — |
| K = 9 WAVA, four passes | 2146.03 | 2467.31 | 29916.80 | 4160.0 | — |
| QR-H order-two kernel | 9489.06 | 10874.21 | 22375.20 | 11000.0 | — |

The remaining jobs, including BLE, RFID, ADS-B, LDPC, MLSE, HF combining and quantization, are in the [full table](results/bobcat_soft_decision_latency.csv). Compare the public M17 decoder with the Turyn kernel to see how much of the call lies outside the minimum-distance search.

![Companion latency on the 9980X and Arm, with measured ratios to applicable timing ceilings](docs/charts/bobcat_soft_decision_latency.png)

### Matched reference measurements

The [matched timing study](results/latency.csv) and [selector study](results/isa_scaling.csv) are independent runs on a Threadripper 9980X. The three figures below use those runs and their companion quality and integrity data. Their title identifies the benchmark bundle. The measured codec functions belong to `libbobcat_soft_decision`.

![Single-core median and p99 latency for matched public calls and named kernels](docs/charts/bobcat_latency_overview.png)

The [matched AWGN study](results/quality.csv) uses $`E_b/N_0`$ per information bit. At rate $`R`$, the corresponding coded-symbol ratio in dB is $`(E_b/N_0)_{\rm dB}+10\log_{10}R`$. Match energy conventions before comparing these results with the bit-FEC sweep.

The plotter fits a nonincreasing frame error rate using weighted adjacent pooling and interpolates the 1% crossing on a log scale. Both rejections and wrong frames count against recovery. The 514 rows cover 20 matched profiles and 2,313,000 frames across both arms. The Bobcat rows record 2,424 wrong frames across these mixed tests, which include a search-only experiment. Keep this count separate from the verified bit-FEC run and the no-signal test.

![Difference in signal required at one percent frame errors and selected matched curves](docs/charts/bobcat_coding_gains.png)

For RS(44,28) in batches of 64, the selector run measured 2,351.72 ns per word on scalar and 23.22 ns with AVX-512 and GFNI. For FT8 with up to 25 sweeps, AVX2 measured 1,376.47 ns and AVX-512 with GFNI measured 1,488.71 ns. The best selector depends on the operation.

![Ten jobs across six x86 selectors, including speed relative to scalar and absolute latency](docs/charts/bobcat_isa_scaling.png)

The [external comparison](results/oss_competitors.csv) lists 90 measurements across 20 tasks, with source revisions, binary digests and accepted, rejected and wrong counts. Across 5,760 checked frames there were two rejections and no wrong frames. Compare the same batch size, contract and input before interpreting a timing ratio. The [driver](bench/scripts/run_oss_shootout.py) identifies the adapters.

## Noise and integrity

The [no-signal trials](results/alarms.csv) recorded 0 accepts, 0 false ACKs and 0 unverified outputs in 150,994,944 attempts across 18 cells. Sixteen cells had 3,145,728 attempts each, and two had 50,331,648 each. The models include Gaussian noise, impulses, a DC offset and mixed reference conditions.

With zero observations of an event in $`N`$ independent trials at fixed probability, the one-sided 95% upper limit is $`1-0.05^{1/N}`$. This gives about $`9.52\times10^{-7}`$ and $`5.95\times10^{-8}`$ respectively **per cell**. Pooling different laws would answer a different question.

The [golden fixtures](results/golden.csv) count 43,008 cases across 84 rows. Every observed digest matches its oracle. The mismatch, store-on-error and allocation counts are all zero.

## Reproduce the checks

The commands here cover the fixed-signal checks and the optional standards library. The repository includes figures and summaries for the head-to-head study and the heatmaps. It does not include their raw signal sweeps.

The [verified driver](tests/fec/verified_sweep.cpp) reads one row per line in the order shown below. The fields are wire bits, data bits, call budget, Es/N₀ in dB, measured frames and random bank. Use GCC 13 and libstdc++ for the same normal samples. At both verification budgets the driver reserves 40 of the message bits for Sip40. It seals random messages, adds independent Gaussian noise to BPSK symbols and quantizes signed Q4 readings. Four warm-ups precede each row. Timing includes all public soft decode calls, including rejections. Run the timing command on an isolated AVX-512 core with its sibling idle.

```sh
g++-13 -std=c++20 -O3 -Iinclude -fno-exceptions -fno-rtti -fno-lto \
  tests/fec/verified_sweep.cpp build/libbobcat_static.a -o build/verified_sweep
echo '1024 552 64 -1.39 256 183101' | build/verified_sweep
echo '1024 552 1 1.0 50000 183105' | build/verified_sweep --loss-only
python3 -B -W error::UserWarning scripts/plot_verified.py --output build/plots
```

The [companion harness](bench/bench_bobcat.cpp) can generate a local smoke bundle. Choose an idle logical CPU and keep its sibling idle. Replace the example CPU number and processor label with your own.

The smoke run uses fewer samples than the tables. It still runs the matched LDPC sweeps, so allow time for difficult frames. The program writes the CSV files when the run finishes.

```sh
cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_BUILD_BENCH=ON -DBOBCAT_ENABLE_PGO=OFF -DBOBCAT_TEST_HOOKS=OFF
cmake --build build-bench --parallel
./build-bench/bench/bench_bobcat --smoke --cpu 16 --host AMD_Ryzen_Threadripper_9980X_Zen5 --out-dir build-bench/smoke
python3 -B -W error::UserWarning bench/scripts/plot_bobcat_benchmarks.py \
  --input-dir results --out-dir build-bench/plots \
  --host-label "AMD Ryzen Threadripper 9980X, AVX-512+GFNI"
```

The plotting commands read the bundled CSVs in `results`. To inspect a local companion run, pass its output directory to `--input-dir`.

[Bit API](docs/USAGE.md) · [Companion API](docs/SOFT_DECISION.md) · [SIMD design](simd_details.md) · [Decision math](docs/math/01-verification-and-vtc.md)
