# Bobcat 1.0.0 benchmarks

A receiver needs to know how quickly clean frames finish, how long difficult frames can take, and how often a frame is actually recovered. The tables below keep those questions separate. Each table links to the recorded inputs and results.

[Latency](#bit-fec-latency) · [Effort scaling](#effort-scaling-across-20-shapes) · [Search cost](#cost-of-more-search) · [Block errors](#block-error-rate) · [Companion](#companion-latency) · [Noise trials](#noise-and-integrity) · [Reproduction](#reproduce-the-checks)

## Bit FEC latency

The [single-core CSV](results/bobcat_fec_latency_3isa.csv) contains 330 rows per target. For each of 28 shapes it records one encode and five soft-decode configurations on two channels. Another 22 rows cover six channel and framing helpers across all 18 `BOBCAT_1.0` exports, including `bobcat_glare_filter_quads224_q4` with and without a packed saturation mask. This gives 990 rows in total.

| Target | Processor and runtime | Logical CPU |
| --- | --- | ---: |
| AVX-512 | AMD Ryzen Threadripper 9980X (Zen 5), GCC 13.3 | 18 |
| NEON | Arm Neoverse-V2, ARMv8.0-A SIMD baseline, GCC 13.3 | 28 |
| SIMD128 | Node.js V8 on AMD Ryzen Threadripper 9980X, freestanding WASM32 | 18 |

Each target ran on one pinned core. The native builds used `-O3 -fno-lto` with `0 B` of `.bss` across static archives. The WebAssembly benchmark module had zero imports (`1,838,397` bytes full; opt-in `-DBOBCAT_SLIM_ZT=ON` compiles a zero-import Zero-Tail WASM SIMD128 module to `212,894` bytes / `207.9 KiB` raw and `53,947` bytes / `52.7 KiB` Brotli-11 at `-Oz`). The native x86 run reported `0.000%` sibling busy time on CPU 82. The three targets agree on **330 of 330** rows of `output_fnv1a` and `ok_pct`, and the six-target parity test records `FNV-1a = 0x949339d9f890ff41` (`0x4154ca99fe667c0b` for the spatial `2×2`-quad and masked glare corpus) across Scalar, SSSE3, AVX2, AVX-512, ARMv8.0-A NEON and WASM32 SIMD128. The CSV has no scalar timing column; independent native replays under forced `BOBCAT_ISA_SCALAR`, `BOBCAT_ISA_SSSE3` and `BOBCAT_ISA_AVX2` selectors also match all **330 of 330** rows bit for bit on `output_fnv1a`, `ok_pct` and `avg_verify_calls` with zero allocations, and `16/8` uses the zero-table degree-4 `0x13` extended BCH generator (`0x128be9c6999dc547` across all six targets).

The harness creates deterministic nonconstant test frames, encodes them and generates quantized BPSK observations with additive white Gaussian noise (AWGN). A decoder receives one signed Q4 value per coded bit. The timer covers the public decode including verification. Input preparation and checking the returned bytes are outside the timed interval.

For k above 40 the test uses Sip40 and spends 40 message bits on the tag. Smaller messages use the harness's external 64-bit check. Each decode has a 64-call limit. Success requires byte equality, and the harness checks that rejected calls preserve a sentinel buffer. The decode digest includes status, check count, effort used, flags and successful output bytes. The recorded allocation counters are zero.

### Half-rate frames

All entries are **microseconds per call**. Encoding is noiseless. The three decoder medians use `DEEP` at +6 dB. The last column is the 99th percentile for that same clean channel on the 9980X. For the more difficult channel see the following section.

| n/k | Encode 9980X | Decode 9980X | NEON | SIMD128 | 9980X p99 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 16/8 | 0.181 | 0.691 | 0.896 | 0.941 | 6.309 |
| 32/16 | 0.499 | 1.011 | 1.440 | 1.352 | 1.292 |
| 64/32 | 1.600 | 1.823 | 2.496 | 2.003 | 4.637 |
| 96/48 | 3.194 | 3.526 | 5.248 | 3.846 | 7.571 |
| 128/64 | 0.390 | 0.560 | 0.768 | 0.701 | 3.025 |
| 256/128 | 0.754 | 0.661 | 1.056 | 0.862 | 5.077 |
| 512/256 | 1.403 | 0.822 | 1.632 | 1.262 | 9.124 |
| 1024/512 | 2.862 | 2.704 | 2.240 | 2.033 | 14.011 |
| 2048/1024 | 6.838 | 31.487 | 34.273 | 29.424 | 35.283 |
| 4096/2048 | 14.140 | 64.025 | 70.273 | 61.602 | 68.783 |
| 12000/6000 | 49.825 | 204.415 | 229.377 | 198.066 | 217.865 |
| 65536/32768 | 365.325 | 986.572 | 1093.255 | 963.578 | 1032.510 |

The latency run uses 100 to 1,000 timed samples per configuration. Native shape runs discard between 5 and 24 warmups. For sorted samples indexed from zero, the native harness takes the median at $`\lfloor N/2\rfloor`$ and p99 at $`\lfloor0.99(N-1)\rfloor`$. Treat tail estimates from short runs as approximate.

The CSV computes `info_mbps` and `coded_mbps` from k and n divided by **mean** microseconds. The former counts the entire message including any tag. Goodput also depends on payload length and delivered frames.

![Half-rate latency across three targets and the cost of five decoder settings at 512 bits](docs/charts/bobcat_fec_latency_3isa.png)

## Effort scaling across 20 shapes

All five receiver modes (`ULTRA_FAST`, `FAST`, `LOW_RAM_32K`, `BALANCED` and `DEEP`) decode the exact same wire codeword. The [effort-scaling CSV](results/bobcat_fec_effort_scaling.csv) evaluates 100 rows across 20 canonical shapes at 25,000 matched frames per $`0.10\text{ dB}`$ bracket point ($`B = 64`$, zero wrong deliveries, zero hot allocations) against the Polyanskiy–Poor–Verdú (`PPV-List64`) finite-blocklength bound, combined with quiet single-core Zen 5 AVX-512 (`cpu18`, sibling `cpu82 == 0.000%` busy) clean `+6 dB` `p50` and own $`1\% - 0.50\text{ dB}`$ waterfall `p99`. Across all 20 shapes, the median gap to `PPV-List64` at 1% block error rate is **`+0.10 dB`** for `DEEP`, **`+0.13 dB`** for `BALANCED`, **`+0.21 dB`** for `FAST`, **`+0.30 dB`** for `LOW_RAM_32K`, and **`+0.33 dB`** for `ULTRA_FAST`.

![Effort-tier scaling across 33 shapes from n = 2 to 2,048 against finite-blocklength PPV bounds, 3GPP 5G NR controls, and quiet single-core Zen 5 latency](docs/charts/bobcat_fec_effort_scaling.png)

| n/k | PPV-List64 (dB) | Ultra Fast 1% / gap (p99) | Fast 1% / gap (p99) | 32 KiB 1% / gap (p99) | Balanced 1% / gap (p99) | Deep 1% / gap (p99) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 128/48 | -3.536 | -3.318 / +0.218 (86 µs) | -3.421 / +0.115 (172 µs) | -3.166 / +0.371 (141 µs) | -3.451 / +0.085 (250 µs) | -3.453 / +0.084 (406 µs) |
| 128/64 | -1.869 | -1.749 / +0.120 (94 µs) | -1.778 / +0.091 (118 µs) | -1.694 / +0.175 (165 µs) | -1.785 / +0.084 (234 µs) | -1.795 / +0.074 (393 µs) |
| 128/96 | +1.085 | +1.229 / +0.144 (121 µs) | +1.218 / +0.133 (151 µs) | +1.281 / +0.196 (217 µs) | +1.134 / +0.049 (287 µs) | +1.127 / +0.042 (466 µs) |
| 128/112 | +2.734 | +2.827 / +0.093 (42 µs) | +2.810 / +0.076 (52 µs) | +2.807 / +0.073 (175 µs) | +2.806 / +0.072 (140 µs) | +2.806 / +0.072 (236 µs) |
| 256/64 | -5.671 | -5.443 / +0.228 (69 µs) | -5.559 / +0.113 (126 µs) | -5.454 / +0.217 (178 µs) | -5.578 / +0.093 (186 µs) | -5.591 / +0.080 (321 µs) |
| 256/128 | -1.929 | -1.601 / +0.329 (83 µs) | -1.722 / +0.208 (167 µs) | -1.604 / +0.325 (287 µs) | -1.799 / +0.130 (258 µs) | -1.822 / +0.108 (446 µs) |
| 256/192 | +1.091 | +1.423 / +0.332 (78 µs) | +1.321 / +0.230 (187 µs) | +1.395 / +0.304 (405 µs) | +1.188 / +0.097 (394 µs) | +1.146 / +0.055 (643 µs) |
| 256/224 | +2.851 | +3.112 / +0.261 (85 µs) | +2.987 / +0.136 (195 µs) | +3.064 / +0.213 (449 µs) | +2.916 / +0.064 (377 µs) | +2.906 / +0.055 (592 µs) |
| 512/128 | -5.829 | -5.332 / +0.496 (79 µs) | -5.478 / +0.351 (179 µs) | -5.353 / +0.476 (320 µs) | -5.545 / +0.283 (247 µs) | -5.565 / +0.264 (450 µs) |
| 512/256 | -2.072 | -1.555 / +0.518 (62 µs) | -1.736 / +0.336 (207 µs) | -1.762 / +0.310 (654 µs) | -1.808 / +0.265 (283 µs) | -1.832 / +0.240 (822 µs) |
| 512/384 | +1.000 | +1.486 / +0.485 (56 µs) | +1.286 / +0.286 (207 µs) | +1.342 / +0.342 (875 µs) | +1.228 / +0.228 (381 µs) | +1.165 / +0.165 (738 µs) |
| 512/448 | +2.828 | +3.224 / +0.397 (68 µs) | +3.015 / +0.188 (226 µs) | +3.075 / +0.248 (974 µs) | +2.954 / +0.126 (421 µs) | +2.927 / +0.099 (753 µs) |
| 1024/512 | -2.228 | -1.549 / +0.679 (56 µs) | -1.628 / +0.600 (178 µs) | -1.601 / +0.627 (800 µs) | -1.717 / +0.511 (386 µs) | -1.719 / +0.509 (431 µs) |
| 1024/896 | +2.744 | +3.101 / +0.356 (182 µs) | +3.059 / +0.314 (256 µs) | +3.067 / +0.322 (2357 µs) | +2.960 / +0.216 (729 µs) | +2.953 / +0.208 (1046 µs) |

### Matched 3GPP TS 38.212 5G NR reference comparison (33 shapes, `n = 2..2,048`, `R = 1/8..63/64`)

Figure `bobcat_fec_effort_scaling.png` extends the matched comparison across **33 shapes** ([methodology and full 33-shape table](research/5g_reference_comparison.md), [240-row extended CSV](research/5g_extended_controls.csv), [60-row 20-shape anchor CSV](research/5g_reference_controls.csv)):

1. **Ultra-short regime (`2/1`, `8/4`, `16/8`, `32/16`, outside 5G NR's minimum blocklength):** Evaluated at $`B = 1`$ unverified maximum-likelihood (`BOBCAT_FLAG_ALLOW_UNVERIFIED`) against the exact composite `PPV-L1` / Shannon-1959 sphere-packing converse (`2/1` repetition hits `+1.314 dB` vs. `+1.313 dB` exact ML in `0.03 µs` clean `p50`; `8/4` Extended Hamming `[8, 4, 4]` reaches `+0.825 dB` in `0.74 µs` `p99`; `16/8` zero-table eBCH reaches `+0.600 dB` in `1.21 µs` `p99`; `32/16` reaches `+0.120 dB` in `0.95 µs` clean `p50` and `1.25 µs` waterfall `p99`).
2. **In-spec 5G NR & non-power-of-2 fractional regime (`64/48` to `1024/896`, 22 shapes including 7 `★` fractional shapes):** Evaluated with 40-bit `Sip40` at matched $`B = 64`$ (25,000 matched frames/pt, zero wrong deliveries) and quiet single-core Threadripper 9980X timing (`0.000%` SMT sibling busy). `DEEP`, `BALANCED`, `FAST`, and `LOW_RAM_32K` (`32 KiB`, $`9.34\times`$ less RAM) all win **22 of 22** shapes against `5G NR L = 32` (`299 KiB`, median gap `+0.51 dB`), and both `DEEP` and `BALANCED` (`512 KiB`) sweep `5G NR L = 128` (`1.16 MiB` = $`2.32\times`$ RAM) **22 of 22** at matched $`B = 64`$ (**20 of 22** for `DEEP` and **19 of 22** for `BALANCED` vs. full-list $`B = 129`$). Across the 7 non-power-of-2 `★` shapes (`96/48`, `160/64`, `192/80`, `300/125`, `384/256`, `600/350`, `768/512`) where 5G NR suffers $`N_{\mathrm{mom}} = 2^m`$ puncturing/shortening cliffs and $`2\times`$ mother-block latency, `DEEP` leads `L = 32` by a median **`+0.43 dB`** (`+0.23 dB` vs. `L = 128`) and even `LOW_RAM_32K` (`32 KiB`) beats full-list `L = 128` (`1.16 MiB`) **7 of 7**.
3. **Ultra-high-rate regime (`1024/960` `15/16`, `1024/992` `31/32`, `1024/1008` `63/64`, above 5G NR's `R <= 7/8` control ceiling):** Tight-parity `1024/992` and `1024/1008` dispatch to stateless on-the-fly OSD + Box-and-Match (`<= 32 KiB` L1), reaching `+0.10..+0.19 dB` from `PPV-List64` (`1024/1008` `DEEP` `397 µs`, `FAST` `158 µs`; `1024/960` `HighRate256` `+0.31 dB`).
4. **Multi-subblock regime (`2048/512`, `2048/1024`, `2048/1536`, `2048/1920`, above 5G NR's `N_max = 1,024` single-block control limit):** Coprime-interleaved `S = 2` balanced subblocks with whole-frame substitution Chase (`<= 512 KiB` L2 or `32 KiB` L1, `Sip40 B = 64`) decode `2048/1024` in `31.5 µs` clean `p50` and `501 µs` `FAST` waterfall `p99`.

| n/k | Bobcat Fast 1% (p99) | Bobcat Balanced 1% (p99) | Bobcat Deep 1% (p99) | 5G NR L=32 B=64 1% (p99) | 5G NR L=128 B=64 1% (p99) | 5G NR L=128 B=129 1% (p99) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2/1 (B=1 ML) | +1.314 dB (0.04 µs) | +1.314 dB (0.03 µs) | +1.314 dB (0.03 µs) | — (below 5G min) | — (below 5G min) | — (below 5G min) |
| 32/16 (B=1 ML) | +0.120 dB (1.25 µs) | +0.120 dB (1.25 µs) | +0.120 dB (1.25 µs) | — (below 5G min) | — (below 5G min) | — (below 5G min) |
| 96/48 ★ | -1.698 dB (72 µs) | -1.751 dB (116 µs) | -1.820 dB (343 µs) | -1.402 dB (59 µs) | -1.658 dB (279 µs) | -1.732 dB (278 µs) |
| 160/64 ★ | -3.059 dB (127 µs) | -3.067 dB (186 µs) | -3.083 dB (325 µs) | -2.576 dB (84 µs) | -2.853 dB (422 µs) | -2.906 dB (438 µs) |
| 300/125 ★ | -2.781 dB (154 µs) | -2.852 dB (250 µs) | -2.868 dB (447 µs) | -2.309 dB (154 µs) | -2.567 dB (742 µs) | -2.575 dB (730 µs) |
| 512/256 | -1.736 dB (207 µs) | -1.808 dB (283 µs) | -1.832 dB (822 µs) | -1.522 dB (227 µs) | -1.650 dB (1116 µs) | -1.679 dB (1092 µs) |
| 600/350 ★ | -0.696 dB (275 µs) | -0.753 dB (512 µs) | -0.754 dB (690 µs) | -0.325 dB (330 µs) | -0.476 dB (1603 µs) | -0.476 dB (1585 µs) |
| 768/512 ★ | +0.313 dB (220 µs) | +0.232 dB (600 µs) | +0.233 dB (696 µs) | +0.520 dB (362 µs) | +0.390 dB (1740 µs) | +0.389 dB (1743 µs) |
| 1024/128 | -8.750 dB (172 µs) | -8.840 dB (341 µs) | -8.837 dB (485 µs) | -8.567 dB (183 µs) | -8.748 dB (972 µs) | -8.775 dB (922 µs) |
| 1024/512 | -1.628 dB (178 µs) | -1.717 dB (386 µs) | -1.719 dB (431 µs) | -1.588 dB (425 µs) | -1.716 dB (2085 µs) | -1.721 dB (1995 µs) |
| 1024/896 | +3.059 dB (256 µs) | +2.960 dB (729 µs) | +2.953 dB (1046 µs) | +3.163 dB (354 µs) | +3.072 dB (1666 µs) | +3.072 dB (1613 µs) |
| 1024/1008 | +5.979 dB (158 µs) | +5.936 dB (301 µs) | +5.936 dB (397 µs) | — (above R≤7/8) | — (above R≤7/8) | — (above R≤7/8) |
| 2048/512 (S=2) | -5.018 dB (471 µs) | -5.125 dB (566 µs) | -5.137 dB (1223 µs) | — (above N≤1024) | — (above N≤1024) | — (above N≤1024) |
| 2048/1024 (S=2) | -1.355 dB (501 µs) | -1.436 dB (920 µs) | -1.438 dB (1814 µs) | — (above N≤1024) | — (above N≤1024) | — (above N≤1024) |
| 2048/1536 (S=2) | +1.532 dB (746 µs) | +1.480 dB (1047 µs) | +1.470 dB (2230 µs) | — (above N≤1024) | — (above N≤1024) | — (above N≤1024) |
| 2048/1920 (S=2) | +4.837 dB (1013 µs) | +4.735 dB (1099 µs) | +4.719 dB (1714 µs) | — (above N≤1024) | — (above N≤1024) | — (above N≤1024) |

## Cost of more search

The `hard_waterfall` rows still use **soft input**. They place each shape near a challenging signal level. Compare settings within a row. A quick rejection can lower latency, so each entry shows **p50 in µs / successful percentage** on the 9980X. The last column uses the compact deep solver.

| n/k | dB | Ultra Fast | Fast | Balanced | Deep | Deep 32 KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 96/48 | -1.30 | 7.862 / 99.60% | 7.862 / 99.70% | 7.862 / 99.70% | 7.872 / 99.80% | 7.862 / 99.80% |
| 512/256 | -2.51 | 40.691 / 68.17% | 114.791 / 76.83% | 42.905 / 79.00% | 43.044 / 80.67% | 124.105 / 77.50% |
| 1024/512 | -2.55 | 49.053 / 50.33% | 127.000 / 54.83% | 263.513 / 59.00% | 280.498 / 59.17% | 334.920 / 54.17% |
| 4096/2048 | -1.95 | 365.896 / 60.00% | 372.326 / 62.40% | 374.910 / 68.80% | 374.929 / 68.80% | 2336.727 / 60.40% |
| 65536/32768 | -1.25 | 4596.097 / 84.00% | 4591.981 / 86.00% | 4597.520 / 95.00% | 4589.057 / 95.00% | 36824.074 / 83.00% |
| 128/48 | -3.35 | 3.756 / 99.00% | 3.745 / 99.20% | 3.765 / 99.20% | 3.756 / 99.20% | 19.189 / 98.60% |
| 512/128 | -5.20 | 8.713 / 99.33% | 8.703 / 99.50% | 8.753 / 99.83% | 8.863 / 99.83% | 54.892 / 99.17% |
| 512/384 | 0.85 | 17.917 / 85.50% | 18.017 / 91.33% | 17.856 / 93.00% | 17.897 / 93.83% | 33.009 / 90.33% |
| 512/448 | 2.95 | 20.611 / 97.00% | 20.741 / 98.33% | 20.480 / 98.67% | 20.481 / 99.17% | 181.411 / 98.00% |
| 1024/256 | -5.30 | 16.074 / 99.17% | 16.094 / 99.67% | 15.944 / 99.67% | 15.944 / 99.67% | 120.259 / 99.17% |
| 1024/768 | 0.75 | 127.029 / 72.33% | 194.761 / 76.17% | 128.792 / 80.83% | 128.862 / 81.67% | 440.597 / 77.83% |
| 1024/896 | 2.65 | 119.518 / 88.00% | 136.484 / 90.50% | 121.401 / 94.00% | 121.972 / 94.33% | 442.701 / 90.33% |

The four effort values are increasing search ceilings. Across all 28 difficult-channel shapes in the latency CSV, measured recovery percentages are monotonically non-decreasing from `ULTRA_FAST` through `FAST`, `BALANCED` and `DEEP`, identically on all three targets. The larger block-error study below samples a finer five-point waterfall grid per configuration.

### Channel and framing helpers

Median µs per operation on the 9980X, from `category = layer2_helper`. The first three columns process the displayed number of readings (the 1D glare column includes a non-null packed saturation mask). Sip40 operates on a message half as long as the displayed coded length. At `n = 224`, the spatial `2×2`-quad filter `bobcat_glare_filter_quads224_q4` measures **`0.114 µs`** (`1,969.4 Mbps` on 9980X, `0.143 µs` on NEON, `0.138 µs` on WASM SIMD128) with `sat_lsb == NULL` and **`0.182 µs`** (`1,231.7 Mbps` on 9980X, `0.299 µs` on NEON, `0.264 µs` on WASM SIMD128) with a non-null packed saturation mask.

| n | Box-plus | XOR | Glare | Seal | Open |
| --- | ---: | ---: | ---: | ---: | ---: |
| 256 | 0.033 | 0.749 | 0.011 | — | — |
| 512 | — | — | — | 0.078 | 0.060 |
| 1024 | 0.124 | 2.948 | 0.035 | 0.110 | 0.091 |
| 4096 | 0.488 | 11.735 | 0.132 | 0.299 | 3.682 |
| 65536 | 7.777 | 187.575 | 2.088 | 4.437 | 64.216 |

## Block error rate

The [end-to-end CSV](results/bobcat_fec_api_bler.csv) records **865,000 frames** in 24 configurations at five signal levels each. Each trial runs through the public shared library. The harness compares an accepted message against the transmitted bytes and counts a rejection as a block error.

| Frames | Correct | Rejected | Wrong | Overruns | Allocations |
| --- | ---: | ---: | ---: | ---: | ---: |
| 865,000 | 832,150 | 32,850 | 0 | 0 | 0 |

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
| 64/32 | 6000 | — | — | — | -1.962 | — |
| 128/48 | 10000 | -3.332 | -3.443 | — | -3.479 | — |
| 128/64 | 6000 | — | — | — | -1.824 | — |
| 128/96 | 6000 | — | — | — | 1.151 | — |
| 256/192 | 6000 | 1.411 | 1.326 | — | 1.137 | — |
| 256/224 | 6000 | 3.096 | 2.964 | — | 2.873 | — |
| 512/256 | 10000 | -1.559 | -1.734 | -1.813 | -1.835 | -1.759 |
| 512/384 | 6000 | — | — | — | 1.153 | — |
| 1024/512 | 6000 | -1.542 | -1.626 | -1.706 | -1.721 | — |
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

That plotter reads the matched companion data. The three cross-platform tables above can be checked directly against the supplied CSVs by matching the shape, mode, channel and ISA or the companion cell ID. The separate cross-platform measurement harness is outside this repository.

[Bit API](docs/USAGE.md) · [Companion API](docs/SOFT_DECISION.md) · [SIMD design](simd_details.md) · [Decision math](docs/math/01-verification-and-vtc.md)
