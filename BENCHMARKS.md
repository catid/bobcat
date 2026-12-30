# Bobcat 1.0.0 benchmarks

A receiver needs to know how quickly clean frames finish, how long difficult frames can take, and how often a frame is actually recovered. The tables below keep those questions separate. Each table links to the recorded inputs and results.

[Latency](#bit-fec-latency) · [Effort scaling](#effort-scaling-across-20-shapes) · [Search cost](#cost-of-more-search) · [Block errors](#block-error-rate) · [Companion](#companion-latency) · [Noise trials](#noise-and-integrity) · [Reproduction](#reproduce-the-checks)

## Bit FEC latency

The [single-core CSV](results/bobcat_fec_latency_3isa.csv) contains 330 rows per target. For each of 28 shapes it records one encode and five soft-decode configurations on two channels. Another 22 rows cover six channel and framing helpers across all 18 `BOBCAT_1.0` exports, including `bobcat_glare_filter_quads224_q4` with and without a packed saturation mask. This gives 990 rows in total.

| Target | Processor and runtime | Logical CPU |
| --- | --- | ---: |
| AVX-512 | AMD Ryzen Threadripper 9980X (Zen 5), GCC 13.3 | 28 |
| NEON | Arm Neoverse-V2, ARMv8.0-A SIMD baseline, GCC 13.3 | 1 |
| SIMD128 | Node.js V8 on AMD Ryzen Threadripper 9980X, freestanding WASM32 | 8 |

Each target ran on one pinned core. The native builds used `-O3 -fno-lto` with `0 B` of `.bss` across static archives. The WebAssembly benchmark module had zero imports (`1,347,785` bytes full; opt-in `-DBOBCAT_SLIM_ZT=ON` compiles a zero-import Zero-Tail WASM SIMD128 module to `139,121` bytes / `135.9 KiB` raw and `37,588` bytes / `36.7 KiB` Brotli-11 at `-Oz`). The native x86 run reported `0.000%` sibling busy time on CPU 92. The three targets agree on **330 of 330** pairs of `output_fnv1a` and `ok_pct`, and the six-target parity test records `FNV-1a = 0x5da32dbc2599c826` (`0x4154ca99fe667c0b` for the spatial `2×2`-quad and masked glare corpus) across Scalar, SSSE3, AVX2, AVX-512, ARMv8.0-A NEON and WASM32 SIMD128. The CSV has no scalar timing column.

The harness creates deterministic nonconstant test frames, encodes them and generates quantized BPSK observations with additive white Gaussian noise (AWGN). A decoder receives one signed Q4 value per coded bit. The timer covers the public decode including verification. Input preparation and checking the returned bytes are outside the timed interval.

For k above 40 the test uses Sip40 and spends 40 message bits on the tag. Smaller messages use the harness's external 64-bit check. Each decode has a 64-call limit. Success requires byte equality, and the harness checks that rejected calls preserve a sentinel buffer. The decode digest includes status, check count, effort used, flags and successful output bytes. The recorded allocation counters are zero.

### Half-rate frames

All entries are **microseconds per call**. Encoding is noiseless. The three decoder medians use `DEEP` at +6 dB. The last column is the 99th percentile for that same clean channel on the 9980X. For the more difficult channel see the following section.

| n/k | Encode 9980X | Decode 9980X | NEON | SIMD128 | 9980X p99 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 16/8 | 0.238 | 0.531 | 0.672 | 1.362 | 9.233 |
| 32/16 | 0.478 | 0.822 | 1.088 | 1.742 | 13.350 |
| 64/32 | 1.539 | 1.983 | 2.752 | 3.205 | 34.872 |
| 96/48 | 3.063 | 3.666 | 5.280 | 5.728 | 44.446 |
| 128/64 | 0.390 | 1.052 | 1.312 | 1.743 | 3.104 |
| 256/128 | 0.757 | 1.893 | 2.080 | 2.754 | 5.569 |
| 512/256 | 1.423 | 2.864 | 3.552 | 4.767 | 9.113 |
| 1024/512 | 2.897 | 5.188 | 6.496 | 8.723 | 17.436 |
| 2048/1024 | 6.998 | 33.299 | 37.312 | 32.730 | 36.745 |
| 4096/2048 | 14.223 | 68.813 | 78.048 | 68.833 | 74.521 |
| 12000/6000 | 52.699 | 216.983 | 252.321 | 206.020 | 231.375 |
| 65536/32768 | 382.661 | 1070.054 | 1218.408 | 1091.791 | 1106.840 |

The latency run uses 100 to 1,000 timed samples per configuration. Native shape runs discard between 5 and 24 warmups. For sorted samples indexed from zero, the native harness takes the median at $`\lfloor N/2\rfloor`$ and p99 at $`\lfloor0.99(N-1)\rfloor`$. Treat tail estimates from short runs as approximate.

The CSV computes `info_mbps` and `coded_mbps` from k and n divided by **mean** microseconds. The former counts the entire message including any tag. Goodput also depends on payload length and delivered frames.

![Half-rate latency across three targets and the cost of five decoder settings at 512 bits](docs/charts/bobcat_fec_latency_3isa.png)

## Effort scaling across 20 shapes

All five receiver modes (`ULTRA_FAST`, `FAST`, `LOW_RAM_32K`, `BALANCED` and `DEEP`) decode the exact same wire codeword. The [effort-scaling CSV](results/bobcat_fec_effort_scaling.csv) evaluates 100 rows across 20 canonical shapes at 25,000 paired frames per $`0.10\text{ dB}`$ bracket point ($`B = 64`$, zero wrong deliveries, zero hot allocations) against the Polyanskiy–Poor–Verdú (`PPV-List64`) finite-blocklength bound, paired with quiet single-core Zen 5 AVX-512 (`cpu28`, sibling `cpu92 == 0.000%` busy) clean `+6 dB` `p50` and own $`1\% - 0.50\text{ dB}`$ waterfall `p99`. Across all 20 shapes, the median gap to `PPV-List64` at 1% block error rate is **`+0.11 dB`** for `DEEP`, **`+0.13 dB`** for `BALANCED`, **`+0.21 dB`** for `FAST`, **`+0.30 dB`** for `LOW_RAM_32K`, and **`+0.33 dB`** for `ULTRA_FAST`.

![Effort-tier scaling across 29 shapes from n = 2 to 1,024 against finite-blocklength PPV bounds, 3GPP 5G NR controls, and quiet single-core Zen 5 latency](docs/charts/bobcat_fec_effort_scaling.png)

| n/k | PPV-List64 (dB) | Ultra Fast 1% / gap (p99) | Fast 1% / gap (p99) | 32 KiB 1% / gap (p99) | Balanced 1% / gap (p99) | Deep 1% / gap (p99) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 128/48 | -3.536 | -3.318 / +0.218 (94 µs) | -3.404 / +0.132 (136 µs) | -3.166 / +0.371 (156 µs) | -3.451 / +0.086 (251 µs) | -3.453 / +0.084 (423 µs) |
| 128/64 | -1.869 | -1.749 / +0.120 (105 µs) | -1.778 / +0.091 (135 µs) | -1.694 / +0.175 (177 µs) | -1.785 / +0.084 (240 µs) | -1.795 / +0.074 (399 µs) |
| 128/96 | +1.085 | +1.229 / +0.144 (132 µs) | +1.218 / +0.133 (167 µs) | +1.281 / +0.196 (235 µs) | +1.134 / +0.049 (296 µs) | +1.128 / +0.043 (479 µs) |
| 128/112 | +2.734 | +2.898 / +0.164 (127 µs) | +2.892 / +0.157 (159 µs) | +2.889 / +0.155 (261 µs) | +2.835 / +0.101 (276 µs) | +2.844 / +0.110 (449 µs) |
| 256/64 | -5.671 | -5.443 / +0.228 (65 µs) | -5.559 / +0.113 (139 µs) | -5.454 / +0.217 (198 µs) | -5.578 / +0.093 (213 µs) | -5.591 / +0.080 (389 µs) |
| 256/128 | -1.929 | -1.601 / +0.329 (75 µs) | -1.722 / +0.208 (174 µs) | -1.604 / +0.325 (315 µs) | -1.799 / +0.130 (283 µs) | -1.822 / +0.108 (535 µs) |
| 256/192 | +1.091 | +1.423 / +0.332 (73 µs) | +1.321 / +0.230 (193 µs) | +1.395 / +0.304 (452 µs) | +1.188 / +0.097 (419 µs) | +1.146 / +0.055 (741 µs) |
| 256/224 | +2.851 | +3.112 / +0.261 (85 µs) | +2.987 / +0.136 (212 µs) | +3.064 / +0.213 (510 µs) | +2.916 / +0.064 (412 µs) | +2.906 / +0.055 (680 µs) |
| 512/128 | -5.829 | -5.332 / +0.496 (71 µs) | -5.478 / +0.351 (188 µs) | -5.353 / +0.476 (367 µs) | -5.545 / +0.283 (271 µs) | -5.565 / +0.264 (533 µs) |
| 512/256 | -2.072 | -1.555 / +0.518 (60 µs) | -1.736 / +0.336 (206 µs) | -1.762 / +0.310 (670 µs) | -1.808 / +0.265 (283 µs) | -1.832 / +0.240 (817 µs) |
| 512/384 | +1.000 | +1.486 / +0.485 (63 µs) | +1.286 / +0.286 (209 µs) | +1.342 / +0.342 (995 µs) | +1.228 / +0.228 (401 µs) | +1.165 / +0.165 (831 µs) |
| 512/448 | +2.828 | +3.224 / +0.397 (78 µs) | +3.015 / +0.188 (241 µs) | +3.075 / +0.248 (1157 µs) | +2.954 / +0.126 (453 µs) | +2.927 / +0.099 (849 µs) |
| 1024/512 | -2.228 | -1.539 / +0.689 (125 µs) | -1.611 / +0.617 (201 µs) | -1.548 / +0.680 (1438 µs) | -1.716 / +0.513 (615 µs) | -1.718 / +0.510 (734 µs) |
| 1024/896 | +2.744 | +3.101 / +0.356 (197 µs) | +3.059 / +0.314 (279 µs) | +3.067 / +0.322 (2946 µs) | +2.960 / +0.216 (771 µs) | +2.953 / +0.208 (1116 µs) |

### Paired 3GPP TS 38.212 5G NR reference comparison (29 shapes, `n = 2..1,024`, `R = 1/8..63/64`)

Figure `bobcat_fec_effort_scaling.png` extends the paired comparison across **29 shapes** ([methodology and full 29-shape table](research/5g_reference_comparison.md), [220-row extended CSV](research/5g_extended_controls.csv), [60-row 20-shape anchor CSV](research/5g_reference_controls.csv)):

1. **Ultra-short regime (`2/1`, `8/4`, `16/8`, `32/16`, outside 5G NR's minimum blocklength):** Evaluated at $`B = 1`$ unverified maximum-likelihood (`BOBCAT_FLAG_ALLOW_UNVERIFIED`) against the exact composite `PPV-L1` / Shannon-1959 sphere-packing converse (`2/1` repetition hits `+1.314 dB` vs. `+1.313 dB` exact ML, `+0.001 dB` Q4 gap, `0.03 µs` clean `p50`; `8/4` Extended Hamming `[8, 4, 4]` reaches `+0.825 dB`, `+0.29 dB` from SPB in `0.71 µs` clean `p50`).
2. **In-spec 5G NR & non-power-of-2 fractional regime (`64/48` to `1024/896`, 22 shapes including 7 `★` fractional shapes):** Evaluated with 40-bit `Sip40` at matched $`B = 64`$ (25,000 paired frames/pt, zero wrong deliveries) and quiet single-core Threadripper 9980X timing (`0.000%` SMT sibling busy). `DEEP` and `BALANCED` win **22 of 22** shapes against `5G NR L = 32` (`299 KiB`, median gap `+0.51 dB`), `FAST` and `LOW_RAM_32K` (`32 KiB`, $`9.34\times`$ less RAM) win **21 of 22**, and `DEEP` (`512 KiB`) sweeps `5G NR L = 128` (`1.16 MiB` = $`2.32\times`$ RAM) **22 of 22** at matched $`B = 64`$ (**20 of 22** vs. full-list $`B = 129`$). Across the 7 non-power-of-2 `★` shapes (`96/48`, `160/64`, `192/80`, `300/125`, `384/256`, `600/350`, `768/512`) where 5G NR suffers $`N_{\mathrm{mom}} = 2^m`$ puncturing/shortening cliffs and $`2\times`$ mother-block latency, `DEEP` leads `L = 32` by a median **`+0.43 dB`** (`+0.23 dB` vs. `L = 128`) and even `LOW_RAM_32K` (`32 KiB`) beats full-list `L = 128` (`1.16 MiB`) **7 of 7**.
3. **Ultra-high-rate regime (`1024/960` `15/16`, `1024/992` `31/32`, `1024/1008` `63/64`, above 5G NR's `R <= 7/8` control ceiling):** `Bobcat` dispatches to `HighRate256` (`<= 32 KiB` scratch), clearing clean frames in `8.1–8.2 µs` `p50` via the exact zero-disagreement shortcut and staying within `+0.20..+0.31 dB` of `PPV-List64`.

| n/k | Bobcat Fast 1% (p99) | Bobcat Balanced 1% (p99) | Bobcat Deep 1% (p99) | 5G NR L=32 B=64 1% (p99) | 5G NR L=128 B=64 1% (p99) | 5G NR L=128 B=129 1% (p99) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2/1 (B=1 ML) | +1.314 dB (0.04 µs) | +1.314 dB (0.04 µs) | +1.314 dB (0.04 µs) | — (below 5G min) | — (below 5G min) | — (below 5G min) |
| 8/4 (B=1 ML) | +0.825 dB (0.78 µs) | +0.825 dB (0.79 µs) | +0.825 dB (0.78 µs) | — (below 5G min) | — (below 5G min) | — (below 5G min) |
| 96/48 ★ | -1.284 dB (85 µs) | -1.668 dB (148 µs) | -1.819 dB (452 µs) | -1.402 dB (59 µs) | -1.658 dB (279 µs) | -1.732 dB (278 µs) |
| 160/64 ★ | -3.059 dB (139 µs) | -3.067 dB (214 µs) | -3.083 dB (394 µs) | -2.576 dB (84 µs) | -2.853 dB (422 µs) | -2.906 dB (438 µs) |
| 300/125 ★ | -2.781 dB (156 µs) | -2.852 dB (271 µs) | -2.868 dB (537 µs) | -2.309 dB (154 µs) | -2.567 dB (742 µs) | -2.575 dB (730 µs) |
| 512/256 | -1.736 dB (206 µs) | -1.808 dB (283 µs) | -1.832 dB (817 µs) | -1.522 dB (227 µs) | -1.650 dB (1116 µs) | -1.679 dB (1092 µs) |
| 600/350 ★ | -0.696 dB (281 µs) | -0.753 dB (561 µs) | -0.754 dB (745 µs) | -0.325 dB (330 µs) | -0.476 dB (1603 µs) | -0.476 dB (1585 µs) |
| 768/512 ★ | +0.313 dB (216 µs) | +0.232 dB (627 µs) | +0.233 dB (748 µs) | +0.520 dB (362 µs) | +0.390 dB (1740 µs) | +0.389 dB (1743 µs) |
| 1024/128 | -8.750 dB (195 µs) | -8.840 dB (407 µs) | -8.837 dB (577 µs) | -8.567 dB (183 µs) | -8.748 dB (972 µs) | -8.775 dB (922 µs) |
| 1024/512 | -1.611 dB (201 µs) | -1.716 dB (615 µs) | -1.718 dB (734 µs) | -1.588 dB (425 µs) | -1.716 dB (2085 µs) | -1.721 dB (1995 µs) |
| 1024/896 | +3.059 dB (279 µs) | +2.960 dB (771 µs) | +2.953 dB (1116 µs) | +3.163 dB (354 µs) | +3.072 dB (1666 µs) | +3.072 dB (1613 µs) |
| 1024/1008 | +6.117 dB (768 µs) | +6.039 dB (807 µs) | +6.047 dB (1184 µs) | — (above R≤7/8) | — (above R≤7/8) | — (above R≤7/8) |

## Cost of more search

The `hard_waterfall` rows still use **soft input**. They place each shape near a challenging signal level. Compare settings within a row. A quick rejection can lower latency, so each entry shows **p50 in µs / successful percentage** on the 9980X. The last column uses the compact deep solver.

| n/k | dB | Ultra Fast | Fast | Balanced | Deep | Deep 32 KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 96/48 | -1.30 | 40.340 / 96.60% | 40.330 / 99.20% | 40.270 / 99.50% | 40.320 / 99.70% | 40.390 / 99.70% |
| 512/256 | -2.51 | 43.675 / 68.17% | 105.788 / 76.83% | 44.436 / 79.00% | 44.136 / 80.67% | 134.301 / 77.50% |
| 1024/512 | -2.55 | 103.234 / 50.00% | 152.277 / 54.67% | 407.067 / 59.00% | 487.546 / 59.00% | 967.902 / 53.33% |
| 4096/2048 | -1.95 | 386.586 / 60.00% | 387.007 / 62.40% | 389.090 / 68.80% | 389.090 / 68.80% | 2656.179 / 60.40% |
| 65536/32768 | -1.25 | 5147.622 / 84.00% | 5149.063 / 86.00% | 5149.204 / 95.00% | 5163.946 / 95.00% | 42125.271 / 83.00% |
| 128/48 | -3.35 | 4.056 / 99.00% | 4.046 / 98.90% | 4.006 / 99.20% | 3.996 / 99.20% | 20.631 / 98.60% |
| 512/128 | -5.20 | 9.524 / 99.33% | 9.445 / 99.50% | 9.454 / 99.83% | 9.454 / 99.83% | 61.081 / 99.17% |
| 512/384 | 0.85 | 19.449 / 85.50% | 19.499 / 91.33% | 19.419 / 93.00% | 19.399 / 93.83% | 218.165 / 90.33% |
| 512/448 | 2.95 | 22.543 / 97.00% | 22.574 / 98.33% | 22.343 / 98.67% | 22.343 / 99.17% | 267.278 / 98.00% |
| 1024/256 | -5.30 | 17.656 / 99.17% | 17.566 / 99.67% | 17.536 / 99.67% | 17.536 / 99.67% | 141.441 / 99.17% |
| 1024/768 | 0.75 | 134.571 / 72.33% | 192.176 / 76.17% | 135.201 / 80.83% | 135.252 / 81.67% | 619.634 / 77.83% |
| 1024/896 | 2.65 | 136.363 / 88.00% | 148.181 / 90.50% | 135.442 / 94.00% | 135.442 / 94.33% | 776.637 / 90.33% |

The four effort values are increasing ceilings. The measured success percentages do not increase at every step. Across the 28 difficult-channel shapes the following four have a decrease, identical on all three targets.

| n/k | dB | Trials | Ultra Fast | Fast | Balanced | Deep |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 12000/6000 | -1.65 | 120 | 72.50% | 75.83% | 78.33% | 77.50% |
| 128/48 | -3.35 | 1000 | 99.00% | 98.90% | 99.20% | 99.20% |
| 128/96 | 0.85 | 1000 | 96.80% | 96.80% | 97.60% | 97.50% |
| 128/112 | 2.45 | 1000 | 97.00% | 96.70% | 97.10% | 97.60% |

At these sample sizes one frame moves the result by 0.10 or about 0.83 percentage points. These differences amount to one to three net frames. The aggregates cannot identify which individual trials changed. The larger block-error study below samples a different grid.

### Channel and framing helpers

Median µs per operation on the 9980X, from `category = layer2_helper`. The first three columns process the displayed number of readings (the 1D glare column includes a non-null packed saturation mask). Sip40 operates on a message half as long as the displayed coded length. At `n = 224`, the spatial `2×2`-quad filter `bobcat_glare_filter_quads224_q4` measures **`0.113 µs`** (`1,976.0 Mbps` on 9980X, `0.147 µs` on NEON, `0.152 µs` on WASM SIMD128) with `sat_lsb == NULL` and **`0.182 µs`** (`1,234.6 Mbps` on 9980X, `0.305 µs` on NEON, `0.270 µs` on WASM SIMD128) with a non-null packed saturation mask.

| n | Box-plus | XOR | Glare | Seal | Open |
| --- | ---: | ---: | ---: | ---: | ---: |
| 256 | 0.033 | 0.745 | 0.011 | — | — |
| 512 | — | — | — | 0.100 | 0.087 |
| 1024 | 0.124 | 2.933 | 0.034 | 0.164 | 0.146 |
| 4096 | 0.486 | 11.686 | 0.131 | 0.482 | 6.030 |
| 65536 | 7.742 | 186.788 | 2.079 | 7.381 | 100.850 |

## Block error rate

The [end-to-end CSV](results/bobcat_fec_api_bler.csv) records **865,000 frames** in 24 configurations at five signal levels each. Each trial runs through the public shared library. The harness compares an accepted message against the transmitted bytes and counts a rejection as a block error.

| Frames | Correct | Rejected | Wrong | Overruns | Allocations |
| --- | ---: | ---: | ---: | ---: | ---: |
| 865,000 | 832,073 | 32,927 | 0 | 0 | 0 |

There were **zero wrong deliveries, zero check-budget overruns and zero recorded hot allocations**. A rejected frame still costs time and lowers throughput. Zero wrong deliveries in this experiment gives no guarantee for a different channel or verifier.

![Measured block error rates at five signal levels per configuration with a horizontal one percent target](docs/charts/bobcat_fec_api_bler.png)

### Signal level at one percent block errors

Here $`x`$ is $`E_s/N_0`$ in dB and $`p=1-\mathrm{decoded\_ok}/\mathrm{frames}`$. For adjacent observations bracketing 1%, the harness interpolates in log probability. It uses a floor of $`10^{-7}`$ inside the logarithm and the first abscissa for a flat crossing.

```math
y_i=\log_{10}\max(p_i,10^{-7}),\qquad
x_* = x_0 + (x_1-x_0)\frac{-2-y_0}{y_1-y_0}.
```

Smaller dB values indicate recovery at a weaker signal under the same model. These are interpolated estimates. The displayed precision follows the CSV and does not express measurement uncertainty. A dash means that combination was outside the sweep.

| n/k | Frames per point | Ultra Fast | Fast | Balanced | Deep | Deep 32 KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 64/32 | 6000 | — | — | — | -1.968 | — |
| 128/48 | 10000 | -3.332 | -3.427 | — | -3.479 | — |
| 128/64 | 6000 | — | — | — | -1.824 | — |
| 128/96 | 6000 | — | — | — | 1.149 | — |
| 256/192 | 6000 | 1.411 | 1.326 | — | 1.137 | — |
| 256/224 | 6000 | 3.096 | 2.964 | — | 2.873 | — |
| 512/256 | 10000 | -1.559 | -1.734 | -1.813 | -1.835 | -1.759 |
| 512/384 | 6000 | — | — | — | 1.153 | — |
| 1024/512 | 6000 | -1.524 | -1.603 | -1.703 | -1.725 | — |
| 1024/896 | 6000 | — | — | — | 2.963 | — |
| 4096/2048 | 3000 | — | — | — | -1.317 | — |

The 64/32 shape uses the external check and carries 32 payload bits. All other rows use Sip40. For example, 128/48 carries eight payload bits and 512/256 carries 216.

## Companion latency

The [companion CSV](results/bobcat_soft_decision_latency.csv) covers **33 jobs** across the Threadripper 9980X and Threadripper PRO 9985WX (Zen 5, AVX-512 with GFNI), and Arm Neoverse-V2 (NEON). All 33 output hashes agree across processors. Every row reports `PASS`. Only rows with a numeric target have a timing ceiling.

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

### Paired reference measurements

The [paired timing study](results/latency.csv) and [selector study](results/isa_scaling.csv) are independent runs on a Threadripper 9980X. The three figures below use those runs and their companion quality and integrity data. Their title identifies the benchmark bundle. The measured codec functions belong to `libbobcat_soft_decision`.

![Single-core median and p99 latency for matched public calls and named kernels](docs/charts/bobcat_latency_overview.png)

The [paired AWGN study](results/quality.csv) uses $`E_b/N_0`$ per information bit. At rate $`R`$, the corresponding coded-symbol ratio in dB is $`(E_b/N_0)_{\rm dB}+10\log_{10}R`$. Match energy conventions before comparing these results with the bit-FEC sweep.

The plotter fits a nonincreasing frame error rate using weighted adjacent pooling and interpolates the 1% crossing on a log scale. Both rejections and wrong frames count against recovery. The 514 rows cover 20 paired profiles and 2,313,000 frames across both arms. The Bobcat rows record 2,424 wrong frames across these mixed tests, which include a search-only experiment. Keep this count separate from the verified bit-FEC run and the no-signal test.

![Difference in signal required at one percent frame errors and selected paired curves](docs/charts/bobcat_coding_gains.png)

For RS(44,28) in batches of 64, the selector run measured 2,351.72 ns per word on scalar and 23.22 ns with AVX-512 and GFNI. For FT8 with up to 25 sweeps, AVX2 measured 1,376.47 ns and AVX-512 with GFNI measured 1,488.71 ns. The best selector depends on the operation.

![Ten jobs across six x86 selectors, including speed relative to scalar and absolute latency](docs/charts/bobcat_isa_scaling.png)

The [external comparison](results/oss_competitors.csv) lists 90 measurements across 20 tasks, with source revisions, binary digests and accepted, rejected and wrong counts. Across 5,760 checked frames there were two rejections and no wrong frames. Compare the same batch size, contract and input before interpreting a timing ratio. The [driver](bench/scripts/run_oss_shootout.py) identifies the adapters.

## Noise and integrity

The [no-signal trials](results/alarms.csv) recorded 0 accepts, 0 false ACKs and 0 unverified outputs in 150,994,944 attempts across 18 cells. Sixteen cells had 3,145,728 attempts each, and two had 50,331,648 each. The models include Gaussian noise, impulses, a DC offset and mixed reference conditions.

With zero observations of an event in $`N`$ independent trials at fixed probability, the one-sided 95% upper limit is $`1-0.05^{1/N}`$. This gives about $`9.52\times10^{-7}`$ and $`5.95\times10^{-8}`$ respectively **per cell**. Pooling different laws would answer a different question.

The [golden fixtures](results/golden.csv) count 43,008 cases across 84 rows. Every observed digest matches its oracle. The mismatch, store-on-error and allocation counts are all zero.

## Reproduce the checks

The [companion harness](bench/bench_bobcat.cpp) can generate a local smoke bundle. Choose an idle logical CPU and keep its sibling idle. Replace the example CPU number and processor label with your own.

The smoke run uses fewer samples than the tables. It still runs the paired LDPC sweeps, so allow time for difficult frames. The program writes the CSV files when the run finishes.

```sh
cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_BUILD_BENCH=ON -DBOBCAT_ENABLE_PGO=OFF -DBOBCAT_TEST_HOOKS=OFF
cmake --build build-bench --parallel
./build-bench/bench/bench_bobcat --smoke --cpu 16 --host AMD_Ryzen_Threadripper_9980X_Zen5 --out-dir build-bench/smoke
python3 -B -W error::UserWarning bench/scripts/plot_bobcat_benchmarks.py \
  --input-dir results --out-dir build-bench/plots \
  --host-label "AMD Ryzen Threadripper 9980X, AVX-512+GFNI"
```

That plotter reads the paired companion data. The three cross-platform tables above can be checked directly against the supplied CSVs by matching the shape, mode, channel and ISA or the companion cell ID. The separate cross-platform measurement harness is outside this repository.

[Bit API](docs/USAGE.md) · [Companion API](docs/SOFT_DECISION.md) · [SIMD design](simd_details.md) · [Decision math](docs/math/01-verification-and-vtc.md)
