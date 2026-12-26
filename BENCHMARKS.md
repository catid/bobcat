# What did Bobcat measure?

A receiver waiting for **one** damaged Cimbar RS(155,125) word spent about **441 ns** correcting 15 bad bytes. With **64** words already in memory, one call took **5.55 µs**, or **86.73 ns per word**. A caller that waits to fill the batch also pays for that wait.

These are warm, single-core measurements on a Threadripper 9980X. Pick the experiment that answers your question.

| Question | Data | What to compare |
| --- | --- | --- |
| [How long does a call take?](#how-long-does-a-call-take) | [latency.csv](results/latency.csv) | Same batch, errors and processing steps |
| [How much signal do I need?](#how-much-signal-do-i-need) | [quality.csv](results/quality.csv) | Two decoders on paired noisy frames |
| [Can noise pass the checks?](#can-noise-pass-the-checks) | [alarms.csv](results/alarms.csv) | One noise law and decision budget at a time |
| [What does SIMD buy?](#what-does-simd-buy) | [isa_scaling.csv](results/isa_scaling.csv) and [golden.csv](results/golden.csv) | Same job on different instruction sets |
| [How do other libraries compare?](#how-do-other-libraries-compare) | [oss_competitors.csv](results/oss_competitors.csv) | Same input bank, potentially different output guarantees |

The [benchmark program](bench/bench_bobcat.cpp) defines the jobs. The CSVs identify the measurements.

Latency, quality, alarms and golden rows carry the source ID beginning `ca7a1754`, the external comparison records `c8f1606d` for Bobcat, and the scaling file carries no source ID. Rerun on your target before budgeting real-time work.

## How long does a call take?

| Warm job | Single call | Per word in a 64-word call |
| --- | ---: | ---: |
| Hard RS(155,125), clean | 130.39 ns | 18.38 ns |
| Hard RS(155,125), 15 bad bytes | 440.86 ns | 86.73 ns |
| Soft RS(155,125), 64 hypotheses | 6.62 µs | — |
| Soft RS(44,28), 64 hypotheses | 2.66 µs | — |

A hypothesis is one attempt to recover the **same** word. A batch supplies **different** words.

The hard calls use algebraic decoding. The soft times include the decision to deliver.

![Warm single-core time per job with tail estimates and internal reference comparisons](docs/charts/bobcat_latency_overview.png)

Read both panels by job. `A_` can mean a public decoder, a hard correction, quantization, a standalone verification or a residual estimator. `K_` measures search work alone.

* The M17 Turyn kernel finds the best score in **20.78 ns**. The public M17 job with 64 reference samples and six bits of required odds takes **1.45 µs**. [Why a winner can still fail](codec_details.md).
* The QR V1-H order-two job takes **10.22 µs** for basis construction and evaluation of 1 + 72 + 2,556 proposals. It stops before the public acceptance test.
* The K=9, 64-bit WAVA row is a **public** call with four logical passes. Convergence can shorten the actual work.

<details>
<summary>All 33 jobs, in nanoseconds per job</summary>

The reference is the matching implementation inside the benchmark, usually a direct scalar algorithm. “Ratio” divides its median by Bobcat's.

A large ratio against exhaustive enumeration includes algorithm choice as well as vectorization. A dash means there is no paired timing.

| CSV cell | Median | p99 | Reference | Ratio |
| --- | ---: | ---: | ---: | ---: |
| `A_quantize_128_q12_q8` | 14.54 | 41 | 110.74 | 7.62× |
| `A_verify_64cand_analytic` | 203.13 | 221 | 12,634.95 | 62.20× |
| `A_rs1b_qr_26_19_b1` | 130.77 | 251 | 699.84 | 5.35× |
| `A_rs1b_qr_26_19_b64` | 12.19 | 20 | 743.82 | 61.04× |
| `A_rs1b_qr_44_28_b1` | 201.72 | 341 | 3,137.88 | 15.56× |
| `A_rs1b_qr_44_28_b64` | 23.08 | 38 | 3,238.82 | 140.33× |
| `A_rs1b_dm_60_36_b1` | 272.14 | 441 | 7,293.96 | 26.80× |
| `A_rs1b_dm_60_36_b64` | 37.61 | 61 | 7,454.54 | 198.19× |
| `A_rs1b_cimbar_155_125_b1` | 440.86 | 722 | 26,398.84 | 59.88× |
| `A_rs1b_cimbar_155_125_b64` | 86.73 | 139 | 26,752.02 | 308.46× |
| `A_rs1b_cimbar_155_125_clean_b1` | 130.39 | 221 | 10,600.14 | 81.29× |
| `A_rs1b_cimbar_155_125_clean_b64` | 18.38 | 30 | 10,778.81 | 586.29× |
| `A_rs1b_soft_cimbar_155_125` | 6,622.25 | 10,506 | 1,594,150.12 | 240.73× |
| `A_rs1b_soft_qr_44_28` | 2,660.57 | 4,257 | 197,494.85 | 74.23× |
| `A_qr_header_format_2copy` | 373.07 | 651 | 4,351.63 | 11.66× |
| `A_golay_m17_soft_ml` | 1,445.55 | 1,483 | 230,938.83 | 159.76× |
| `K_golay_turyn_ml` | 20.78 | 61 | 228,585.71 | 11,001.62× |
| `A_viterbi_k7_1024_l1` | 6,126.25 | 10,166 | 141,424.42 | 23.08× |
| `A_wava_k9_64_4pass` | 2,279.87 | 3,706 | 126,371.90 | 55.43× |
| `A_mlse_fm0_128` | 1,001.75 | 1,663 | 3,237.86 | 3.23× |
| `A_osd_ebch128_ord2` | 12,793.88 | 20,011 | 578,942.38 | 45.25× |
| `A_osd_ebch128_ord3` | 66,765.18 | 105,299 | — | — |
| `K_osd_qr1h_ord2` | 10,218.69 | 16,195 | 48,065.17 | 4.70× |
| `A_ldpc_ft8_bp25` | 1,478.07 | 2,395 | 9,614.97 | 6.51× |
| `A_ldpc_ft8_bp25_multi` | 3,674.21 | 7,262 | 97,559.69 | 26.55× |
| `A_ldpc_ft8_osd2` | 1,920.27 | 3,136 | — | — |
| `A_ldpc_tc128_osd3` | 1,239.78 | 2,004 | — | — |
| `A_ldpc_datac0_osd2` | 2,811.80 | 4,618 | — | — |
| `A_vara_qrn_16x32` | 195.83 | 341 | 1,119.95 | 5.72× |
| `A_vara_ir_k512_2rv` | 27,037.73 | 45,119 | — | — |
| `A_ble_s2_128_l8` | 3,599.36 | 5,779 | — | — |
| `A_rfid_epc_fm0_l16` | 13,074.20 | 21,163 | — | — |
| `A_adsb_df17_repair` | 4,950.68 | 7,963 | — | — |

The hard QR(26,19), QR(44,28) and Data Matrix (60,36) fixtures have 3, 8 and 12 damaged bytes respectively. The soft Cimbar and QR fixtures invert 12 and 9 weak bits in separate bytes and exercise all 64 trials.

`bp25` caps iterations at 25. The multi-iteration FT8 fixture needs at least two. Enabling OSD leaves the fast exit after successful belief propagation available.

The HF incremental-redundancy job initializes the receiver, combines two transmissions and decodes.

</details>

<details>
<summary>How are the median and tail computed?</summary>

There are 870 rows, with 15 timed blocks for each of 33 Bobcat and 25 reference jobs. Take the median of `ns / jobs` across blocks.

In a batch, `jobs` counts words. Multiply the result by the batch size for time per call.

Before the blocks, the harness times 512 individual calls, subtracts timer overhead and normalizes by batch. It takes sorted index 506 (zero-based) and converts timestamp-counter ticks to nanoseconds using total block time and ticks, rounding up.

Each `p99_ns` entry is the largest of that estimate, the row's integer average and the median integer average across blocks. The table uses the median of those entries. This estimates a warm tail from a short sample.

The rows report GCC 13.3 on CPU 16, Auto selecting AVX512_GFNI for Bobcat, a median sampled clock near 5.03 GHz and zero migrations. There are 23 rows with context switches. The `cycles` column counts timestamp-counter ticks, whose frequency can differ from the sampled core clock.

</details>

## How much signal do I need?

At 3.00 dB in `P_golay_m17`, Bobcat returned 4,311 correct words, rejected 184 and delivered 5 wrong words. The frame error rate (FER) was **(184 + 5) / 4,500 = 4.2%**. A receiver that retries on rejection will also want those last two counts separately.

The chart asks where each curve reaches **1% FER**. A gain of +0.71 dB for RS(44,28) means that the reference needed about 6.19 dB and Bobcat needed 5.48 dB under the same channel model. The gain is the difference before rounding.

![Difference in Eb/N0 at 1% frame errors for twenty paired AWGN sweeps, including one search-only comparison](docs/charts/bobcat_coding_gains.png)

### Why are there three M17 numbers?

| Experiment | Bobcat | Reference | Gain |
| --- | --- | --- | ---: |
| `P_golay_m17` | Public call, four bits of odds | Hard radius three | +1.25 dB |
| `P_golay_m17_public_np` | Public call, zero bits of odds and a no-signal test | Hard radius three with at least 94 positive signs out of 128 references | +1.90 dB |
| `P_golay_m17_search` | Best Golay word, reject on a tie, **no verification** | Hard radius three | +1.97 dB |

The search row alone gave 751 wrong words and one tie in 58,500 trials across its sweep. Each pair has its own seed. The rows illustrate different tradeoffs and cannot be subtracted to isolate the cost of one check.

Across the **19 public** sweeps, Bobcat delivered 981,359 correct and 1,673 wrong frames and rejected 114,968 out of 1,098,000 trials. Those counts span *all* sampled SNRs, including very weak signals. The noise-only experiment below answers a different question.

<details>
<summary>All 20 crossings and Bobcat outcomes across each sweep</summary>

The first three numeric columns are in dB. “Frames” counts one side of a pair.

Both sides see the same transmitted frames and channel draws. The file has 257 paired points, 4,500 frames per side at each point.

| CSV pair | Bobcat | Reference | Gain | Frames | Rejected | Wrong |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `P_rs1b_qr44` | 5.48 | 6.19 | +0.71 | 54,000 | 8,157 | 0 |
| `P_qr_format_2copy` | 4.60 | 7.95 | +3.34 | 72,000 | 4,490 | 98 |
| `P_qr_version_2copy` | 4.15 | 7.12 | +2.97 | 63,000 | 3,048 | 86 |
| `P_golay_m17` | 3.92 | 5.17 | +1.25 | 58,500 | 2,582 | 60 |
| `P_golay_m17_search` | 3.10 | 5.07 | +1.97 | 58,500 | 1 | 751 |
| `P_golay_m17_public_np` | 3.15 | 5.05 | +1.90 | 58,500 | 457 | 518 |
| `P_pocsag32` | 5.66 | 6.02 | +0.36 | 54,000 | 4,708 | 82 |
| `P_viterbi_k7` | 3.63 | 5.37 | +1.74 | 58,500 | 5,385 | 85 |
| `P_wava_k9` | 2.89 | 7.65 | +4.76 | 67,500 | 4,698 | 18 |
| `P_mlse_fm0` | 9.65 | 11.86 | +2.21 | 72,000 | 19,502 | 192 |
| `P_osd_qr1h` | 3.44 | 7.86 | +4.42 | 67,500 | 1,728 | 500 |
| `P_osd_ebch128` | 2.31 | 4.97 | +2.66 | 49,500 | 1,626 | 34 |
| `P_ldpc_ft8` | 2.69 | 3.29 | +0.60 | 40,500 | 5,296 | 0 |
| `P_ldpc_msk80` | 3.58 | 3.83 | +0.25 | 40,500 | 4,826 | 0 |
| `P_ldpc_tc128` | 3.01 | 4.20 | +1.19 | 45,000 | 6,883 | 0 |
| `P_ldpc_datac0` | 3.13 | 4.28 | +1.14 | 45,000 | 11,027 | 0 |
| `P_vara_ctrl_wava` | 2.16 | 3.96 | +1.80 | 67,500 | 295 | 0 |
| `P_ble_s2_l8` | 7.12 | 10.55 | +3.43 | 58,500 | 18,611 | 0 |
| `P_rfid_epc_l16` | 7.36 | 12.53 | +5.16 | 54,000 | 4,797 | 0 |
| `P_adsb_df17` | 6.21 | 9.43 | +3.22 | 72,000 | 6,852 | 0 |

The CSV's `acks` column tracks correct frames here. For an actual ACK decision under noise, see `H0_vara_ack`.

</details>

<details>
<summary>What was the reference decoder in each comparison?</summary>

| Pair | Reference and limits |
| --- | --- |
| RS(44,28) | Hard byte decoder, radius eight. The soft job supplies no separate sync samples. |
| QR format and version | Try the first strip at radius three, then the second if necessary. Bobcat scores the two copies jointly. |
| POCSAG32 | Radius two after at most two negative signs in 32 sync samples. Bobcat gets 128 reference samples including those 32 and requires two bits of odds. |
| K=7 and K=9 | Hard branch metrics for 144 zero-terminated and 64 tail-biting data bits respectively. Both references always deliver a path. |
| FM0 | Slice pairs of half-bits independently. The soft decoder accounts for the boundary between pairs. |
| QR V1-H | Hard RS(26,9) at radius eight versus order-two binary OSD over 208 bits. The grid and headers are outside this test. |
| Extended BCH(128,64) | Count whether the hard slice is within ten bits of the **known transmitted word**. This idealized test cannot miscorrect. Bobcat runs order three. |
| LDPC | Both arms run Bobcat with up to 25 BP iterations and 64 references. The reference has one look. The second look allows OSD of order 3, 2, 3 or 2 for FT8, MSK80, TC128 or DATAC0 respectively. |
| HF control | Compare soft WAVA with fixed-magnitude signed inputs. The success counter checks the returned sequence. |
| BLE S=2 | Hard-input list one versus soft list **16** despite the CSV key `P_ble_s2_l8`. The latency test uses S=2, list eight. |
| RFID | FM0 slicing and a check on the EPC frame versus a list of 16. |
| ADS-B | Hard DF17 with CRC versus repair given a known address, confirmed track and fixed pulse sums. |

For the public M17, QR header, POCSAG, trellis, FM0 and standalone OSD jobs, Bobcat gets 128 noisy references at the data channel's symbol SNR. The LDPC jobs use 64. RS(44,28) gets none.

The HF control, BLE, RFID and DF17 sweeps supply 128, 64, 64 and 16 reference values respectively, all +3200 in Q8. Their curves are conditional on strong acquisition evidence. A real receiver must supply measured evidence.

</details>

### How can I reproduce a point on the chart?

The channel sends a zero as +1 and a one as −1 with additive white Gaussian noise (AWGN). For rate $`R`$ and $`E_b/N_0`$ in dB, the harness uses

```math
s=R\,10^{(E_b/N_0)_{\mathrm{dB}}/10},\qquad
\sigma^2=\frac{1}{2s},\qquad
L(y)=\frac{2y}{\sigma^2\ln 2}.
```

It rounds $`256L(y)`$ and clips to ±4096. The rate excludes reference samples.

For example, the LDPC numerators include check bits where applicable. FT8, MSK80, TC128 and DATAC0 use 91/174, 80/128, 64/128 and 128/256, even though they carry 77, 72, 64 and 112 user bits.

The encoder rate in the simulation also depends on what the harness counts. HF control uses 64/128, BLE uses 128/606, RFID uses 112/256 and DF17 uses 88/112.

Three jobs use the known simulated SNR to choose a [calibrated decision](docs/math/01-verification-and-vtc.md#6-what-does-calibration-certify). The harness computes $`\lfloor 2^{20}s\rfloor`$ and falls back to analytic verification below the registered minimum. Even the lowest SNRs in the CSV clear the corresponding minima with the [supplied cells](data/calibration.json).

| Job | Cell ID | Minimum Q20 | First point in dB | Q20 at that point |
| --- | --- | ---: | ---: | ---: |
| RS(44,28) | `0xf2b6ff54` | 1,481,152 | 3.50 | 1,493,844 |
| QR V1-H OSD order 2 | `0x9d420302` | 511,210 | 1.50 | 512,706 |
| Extended BCH OSD order 3 | `0x5a1ac431` | 654,033 | 1.00 | 660,039 |

For each decoder, sort by `snr_cdb / 100`. Estimate each FER as $`(e+0.5)/(N+1)`$ with $`e`$ equal to rejections plus wrong deliveries.

The [plotter](bench/scripts/plot_bobcat_benchmarks.py) pools adjacent points that violate a nonincreasing fit, weighting by frame count. It interpolates linearly in log₁₀ FER around 0.01.

These are estimates on a discrete grid. Two decimal places let you reproduce the plot. They give no confidence interval on a difference between curves.

## Can noise pass the checks?

The 18 rows in [alarms.csv](results/alarms.csv) record **0 accepts and 0 unverified deliveries in 150,994,944 attempts**. The dedicated HF ACK test records **0 false ACKs in 3,145,728 attempts**. A single total cannot establish the rate for each decoder.

Of those attempts, 95,944,704 used zero-mean references. In the other 55,050,240 the harness simulated a trigger by giving noise data a strong, constant reference. This stresses a receiver that has already decided it sees sync.

<details>
<summary>Which profiles and budgets were tested?</summary>

All rows have zero in `accepts`, `ack_accepts` and `unverified`. “ID” is `calibration_id` in hexadecimal. Zero selects the analytic policy in these rows.

| CSV cell | Law | Attempts | Looks | `fa_bits` | ID |
| --- | --- | ---: | ---: | ---: | --- |
| `H0_rs1b_soft_qr44` | Gaussian | 3,145,728 | 2 | 20 | `0x57e62290` |
| `H0_qr_header_format` | Gaussian | 3,145,728 | 2 | 20 | `0x00000000` |
| `H0_golay_m17_cell` | Gaussian | 3,145,728 | 2 | 20 | `0x177de961` |
| `H0_golay_m17_public_np` | Gaussian | 3,145,728 | 1 | 20 | `0x00000000` |
| `H0_wava_k9_128` | Gaussian | 3,145,728 | 2 | 20 | `0x00000000` |
| `H0_mlse_fm0_128` | Gaussian | 3,145,728 | 2 | 20 | `0x00000000` |
| `H0_osd_ebch128_ord1` | Gaussian | 3,145,728 | 2 | 20 | `0x8459be5b` |
| `H0_ldpc_ft8_folded` | Gaussian | 3,145,728 | 2 | 20 | `0x00000000` |
| `H0_ldpc_datac0_bp` | Gaussian | 3,145,728 | 2 | 20 | `0x37310079` |
| `H0_ldpc_ft8_impulsive_qrn` | Impulses | 3,145,728 | 2 | 20 | `0x00000000` |
| `H0_ldpc_ft8_ref_dcbias` | DC bias | 3,145,728 | 2 | 20 | `0x52c6f17a` |
| `H0_vara_ctrl_wava` | HF mix | 50,331,648 | 16 | 24 | `0x00000000` |
| `H0_vara_ctrl_ebch` | HF mix | 3,145,728 | 16 | 24 | `0x00000000` |
| `H0_vara_bulk_combine_decode` | HF mix | 3,145,728 | 40 | 24 | `0x00000000` |
| `H0_vara_ack` | HF mix | 3,145,728 | 40 | 24 | `0x00000000` |
| `H0_adsb_df17_repair` | DF17 mix | 50,331,648 | 1 | 24 | `0x00000000` |
| `H0_ble_s2_128` | Gaussian | 3,145,728 | 2 | 20 | `0x00000000` |
| `H0_rfid_epc_fm0` | Gaussian | 3,145,728 | 2 | 20 | `0x00000000` |

* Gaussian rows use Q8 noise. The impulse test amplifies 5% of draws by 12. The DC test adds +256 Q8 to data and leaves references unbiased.
* In mixed rows, even attempts use zero-mean references. Odd attempts get +2800 Q8 for HF or +3200 for DF17. The DF17 scenario includes a known address and a confirmed track.

</details>

With zero events in $`N`$ independent trials at the same probability, a one-sided 95% upper confidence limit is $`1-0.05^{1/N}`$. That gives approximately 9.52 × 10⁻⁷ at 3,145,728 trials and 5.95 × 10⁻⁸ at 50,331,648 trials. Use a separate denominator if you condition on just one half of a mixed row.

The [decision rule](docs/math/01-verification-and-vtc.md) has its own hypotheses about the noise, independent evidence and the number of opportunities to accept. Simulations cannot establish those assumptions on your channel.

### Where are the optical and product-code tests?

The CSVs cover neither full QR Model 2 grids nor turbo product codes (TPC) nor the optical batch experiment. Run those tests separately.

* [Optical batches](tests/golay/optical_batch.cpp) test 129 and 256 positions with and without a second polarity. `--smoke` uses 25,000 decisions per setting, `--cert` uses 3,000,000.
* [TPC noise tests](tests/tpc/noise.cpp) and [QR grid tests](tests/qr_model2/kat.cpp) exercise their own fixtures. A byte-RS result or a format-strip result alone says little about an entire grid.

## What does SIMD buy?

The 64-word RS(44,28) job falls from **2,351.72 ns/word** with Scalar to **23.22 ns/word** with AVX512_GFNI. FT8 goes from 2,801.66 to 1,488.71 ns, with AVX2 faster still at 1,376.47 ns. The [data layout and operations](simd_details.md) help explain the difference.

![Speed relative to the scalar implementation for ten jobs on six x86 instruction sets](docs/charts/bobcat_isa_scaling.png)

<details>
<summary>Median nanoseconds per job, by forced selector</summary>

| Job | Scalar | SSSE3 | AVX2 | AVX2_GFNI | AVX512 | AVX512_GFNI |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `verify_quant_post` | 383.01 | 291.52 | 222.76 | 224.31 | 209.15 | 207.11 |
| `rs1b_qr_44_28_b64` | 2,351.72 | 271.90 | 116.85 | 38.79 | 57.76 | 23.22 |
| `golay_m17_turyn` | 1,482.73 | 1,147.30 | 398.77 | 400.17 | 364.43 | 343.19 |
| `wava_k9_64` | 103,314.03 | 27,144.71 | 8,905.19 | 8,846.69 | 2,507.80 | 2,521.24 |
| `osd_ebch128_ord2` | 28,237.48 | 15,806.38 | 13,476.66 | 13,505.32 | 12,861.46 | 12,842.88 |
| `ldpc_ft8_bp25` | 2,801.66 | 3,154.70 | 1,376.47 | 1,405.36 | 1,447.53 | 1,488.71 |
| `vara_qrn_16x32` | 1,028.60 | 706.40 | 270.54 | 261.02 | 201.85 | 201.86 |
| `vara_ir_k512_dec` | 95,723.22 | 31,998.88 | 28,352.61 | 28,248.12 | 26,785.45 | 26,940.35 |
| `ble_s8_128_l8` | 7,337.91 | 5,865.90 | 4,108.40 | 4,117.28 | 4,061.59 | 4,029.31 |
| `adsb_df17_repair` | 5,182.69 | 5,021.22 | 4,957.56 | 4,933.87 | 4,957.20 | 4,951.55 |

These are independent fixtures. In particular, `golay_m17_turyn` calls the **public** decoder with a calibrated policy. The latency experiment times both an isolated kernel and a public call with a different policy.

The BLE scaling job uses S=8, list eight.

</details>

Each job has one output hash across all six selectors. A separate check adds Auto and runs 512 cases × 12 fixture sets × 7 selectors.

Of those 43,008 executions, 37,170 succeeded, 3,619 rejected and 2,219 returned errors. The recorded counts of mismatches, stores on error and allocations are all zero.

These two files cover x86. To evaluate NEON or WebAssembly SIMD128, run on the corresponding target and keep the results separate.

## How do other libraries compare?

The [comparison runner](bench/scripts/run_oss_shootout.py) uses separate executables for Bobcat and ten external libraries. Each of the 90 rows checks 64 frames and measures 512 samples.

Two Codec2 rows, noisy DATAC0 and noisy HRA112, accepted 63/64. All others accepted 64/64. There were no recorded wrong frames.

Even with identical inputs, the work can differ. The QR(44,28) soft comparison gives Bobcat reliability values and times a hard RS call in the other library.

For DF17, the external adapter uses a CRC lookup to fix two errors. Bobcat runs a verified soft repair. Neither ratio measures the cost of interchangeable receivers.

<details>
<summary>All 20 workloads, one frame per call</summary>

Each row shows the primary Bobcat configuration and the fastest external batch-one median in nanoseconds. The ratio is external time divided by Bobcat time. Below 1×, the external call was faster.

| Workload | Bobcat | External implementation | External | Ratio |
| --- | ---: | --- | ---: | ---: |
| `viterbi_k7_1024_soft` | 11,858.0 | `aff3ct_viterbi_intra_mipp` | 8,613.1 | 0.73× |
| `wava_k9_64_soft` | 6,830.3 | `libcorrect_viterbi_k9_sse41` | 8,042.2 | 1.18× |
| `ldpc_ft8_174_91_clean` | 1,772.7 | `ft8_lib_bp_decode` | 240.4 | 0.14× |
| `ldpc_ft8_174_91_noisy` | 1,782.7 | `aff3ct_ldpc_layered_nms_b1` | 2,403.6 | 1.35× |
| `ldpc_datac0_256_112_clean` | 3,305.0 | `aff3ct_ldpc_layered_nms_b1` | 3,755.7 | 1.14× |
| `ldpc_datac0_256_112_noisy` | 3,315.0 | `aff3ct_ldpc_layered_nms_b1` | 5,278.0 | 1.59× |
| `ldpc_hra112_224_112_clean` | 2,804.3 | `aff3ct_ldpc_layered_nms_b1` | 2,543.9 | 0.91× |
| `ldpc_hra112_224_112_noisy` | 2,804.2 | `aff3ct_ldpc_layered_nms_b1` | 3,275.0 | 1.17× |
| `ldpc_tc128_128_64_clean` | 1,482.2 | `aff3ct_ldpc_layered_nms_b1` | 1,973.0 | 1.33× |
| `ldpc_tc128_128_64_noisy` | 1,482.2 | `aff3ct_ldpc_layered_nms_b1` | 2,073.1 | 1.40× |
| `golay_m17_24_12_soft` | 550.8 | `libm17_golay24_sdecode` | 190.3 | 0.35× |
| `ebch_128_64_soft` | 22,644.4 | `aff3ct_chase_fast_p4` | 50,076.0 | 2.21× |
| `qr_format_30_5` | 781.2 | `zxing_qr_format` | 200.3 | 0.26× |
| `rs_qr_26_19_hard` | 180.3 | `ka9q_decode_rs_char` | 901.4 | 5.00× |
| `rs_qr_44_28_hard` | 260.4 | `ka9q_decode_rs_char` | 2,473.8 | 9.50× |
| `rs_qr_44_28_soft` | 3,525.3 | `ka9q_decode_rs_char` | 1,983.0 | 0.56× |
| `rs_dm_60_36_hard` | 330.5 | `libcorrect_rs` | 4,877.4 | 14.76× |
| `rs_cimbar_155_125_hard` | 570.9 | `libcorrect_rs` | 7,281.0 | 12.75× |
| `rs_ccsds_255_223_hard` | 861.3 | `ka9q_decode_rs_ccsds` | 11,848.0 | 13.76× |
| `adsb_df17_112_2err` | 8,242.5 | `dump1090_crc24_fix2` | 40.1 | 0.005× |

The primary LDPC row uses BP, and extended BCH uses OSD order two. The [CSV](results/oss_competitors.csv) also lists the alternative decoders, AFF3CT batches of 16 and Bobcat batches of 64, with repository, source and binary identifiers. A batch time per word measures throughput once that many words are available.

</details>

## How can I repeat the measurements?

Build from the repository root. Use an idle, allowed CPU in place of `16`. Choose a fresh output directory for each run.

A smoke run checks the harness with fewer samples.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_BUILD_TESTS=ON -DBOBCAT_BUILD_BENCH=ON \
  -DBOBCAT_BUILD_SHARED=ON -DBOBCAT_ENABLE_PGO=OFF -DBOBCAT_TEST_HOOKS=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/bench/bench_bobcat --smoke --cpu 16 --out-dir build/smoke
```

For the full data set, allow time for the noise experiments. The timed work runs on the selected CPU. The noise trials can use additional workers.

```sh
./build/bench/bench_bobcat --full --certify-h0 --cpu 16 --out-dir build/measured
python3 -B -W error::UserWarning bench/scripts/plot_bobcat_benchmarks.py \
  --input-dir build/measured --out-dir build/plots
```

To redraw the published plots using only the included measurements, supply the recorded host label.

```sh
python3 -B -W error::UserWarning bench/scripts/plot_bobcat_benchmarks.py \
  --input-dir results --out-dir build/published-plots \
  --host-label "AMD Ryzen Threadripper 9980X, AVX-512+GFNI"
```

<details>
<summary>Optional optical and external runs</summary>

```sh
./build/test_golay_optical_batch --cert
taskset -c 16 ./build/test_golay_optical_batch --smoke --bench
```

The external run downloads and builds pinned third-party sources in a separate directory. Use a dedicated sandbox and an absolute path to the shared library. Keep the runner's full output, including any additional timing fields.

```sh
bash bench/scripts/fetch_and_build_competitors.sh \
  --sandbox /tmp/bobcat_competitors --libbobcat "$(pwd)/build/libbobcat.so"
python3 -B bench/scripts/run_oss_shootout.py \
  --libbobcat "$(pwd)/build/libbobcat.so" --competitors-dir /tmp/bobcat_competitors \
  --cpu 16 --out build/oss_competitors.csv
```

</details>

Before comparing runs, match the host, compiler, enabled profiles, input hashes, scope, cache state, batch size, reference model and decision budget. The [comparison script](scripts/verify_perf_gates.py) accepts separate `--baseline-dir` and `--candidate-dir` inputs for paired runs.
