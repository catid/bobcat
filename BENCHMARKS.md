# Bobcat 1.0.0 benchmarks

A receiver needs to know how quickly clean frames finish, how long difficult frames can take, and how often a frame is actually recovered. The tables below keep those questions separate. Each table links to the recorded inputs and results.

[Open-source FEC comparison](#open-source-fec-comparison) · [2D (n, k) coverage](#full-plane-2d-n-k-coverage) · [Bit FEC](#bit-fec) · [Companion](#companion-latency) · [Noise trials](#noise-and-integrity) · [Reproduction](#reproduce-the-checks)

## Open-source FEC comparison

An independent head-to-head shootout evaluated `libbobcat` (`DEEP` and `BALANCED` reusable plans, single-frame $`B = 1`$) against compiled open-source soft-decision decoders across 25 frame shapes from $`n = 48`$ to $`n = 64{,}800`$ bits (rates $`1/8`$ through $`8/9`$): `jgaeddert/liquid-dsp` (`Golay(24,12)x2`, `SECDED(72,64)`, `K=7` Viterbi), a 1-line ranked-syndrome decoder ($`10^5\text{--}10^6`$ queries), 3GPP 5G NR `srsRAN` `SSC` and `AFF3CT` `CA-SCL-8` / `CA-SCL-32`, `kgoba/ft8_lib` (`(174, 91)` BP-25 LDPC), 3GPP LTE / `AFF3CT` Turbo (`ttsou/turbofec` and `AFF3CT`), IEEE `802.11n/ac` Wi-Fi LDPC (`tavildar/LDPC`), `AFF3CT` layered/BP LDPC (`10GBASE-T` `(2048, 1723)` and CCSDS `AR4JA` `(8192, 4096)`), and ETSI `DVB-S2` LDPC (`xdsopl/LDPC` single-frame `AVX2` and scalar $`B = 1`$).

All libraries processed identical BPSK additive white Gaussian noise (AWGN) frames and signed Q4 log-likelihood ratios. Every single-core latency row was timed on an isolated AMD Zen 5 core with its simultaneous-multithreading (SMT) sibling verified at `0` busy ticks across both clean ($`\ge +6\text{ dB}`$) and $`1\%`$ block error rate (`BLER`) waterfall signal levels. Gaps in dB are measured relative to each decoder's list-matched BI-AWGN Polyanskiy–Poor–Verdú (PPV) finite-blocklength bound ($`L = 64`$ for verified Bobcat list-64, $`L = 32`$ / $`8`$ for `CA-SCL-32` / `CA-SCL-8`, and $`L = 1`$ for single-candidate decoders).

![Bobcat vs. open-source FEC competitors across n = 48 to 64,800 bits: 1% BLER gap to PPV finite-blocklength bound and single-core AMD Zen 5 decode latency](docs/charts/bobcat_competitor_comparison.png)

| Shape `n/k` | Rate | Bobcat `DEEP` `1%` $`E_s/N_0`$ (PPV Gap) | Bobcat `BAL` `1%` $`E_s/N_0`$ (PPV Gap) | Bobcat Clean / WF `p50` (`BAL p99`, µs) | Best Open-Source Competitor · `1%` $`E_s/N_0`$ (PPV Gap) | Competitor WF `p50` (µs) |
| :--- | :---: | ---: | ---: | ---: | :--- | ---: |
| `48/24` | `1/2` | `−2.02 dB` (`+0.57`) | `−1.85 dB` (`+0.74`) | `0.22` / `2.4` (`80`) | `Liquid-DSP` `Golay(24,12)x2` (`tag=0`): `+2.44 dB` (`+3.55`) | `0.06` |
| `64/32` | `1/2` | `−1.93 dB` (`+0.39`) | `−1.82 dB` (`+0.49`) | `0.20` / `28.3` (`120`) | `AFF3CT` 5G NR `CA-SCL-32`: `−1.66 dB` (`+0.46`) · `srsRAN` `SSC`: `+0.80 dB` (`+1.73`) | `20.6` / `1.5` |
| `72/64` | `8/9` | `+2.70 dB` (`+0.43`) | `+2.83 dB` (`+0.55`) | `0.28` / `2.2` (`90`) | `Liquid-DSP` `SECDED(72,64)` (`tag=0`): `+6.18 dB` (`+2.68`) | `0.05` |
| `96/48` | `1/2` | `−1.89 dB` (`+0.20`) | `−1.74 dB` (`+0.36`) | `0.25` / `39.3` (`172`) | `turbofec` LTE Turbo: `+0.70 dB` (`+2.05`) · ranked-syndrome `10^6`: `+2.47 dB` (`+4.56`) | `4.9` / `3.2` |
| `128/64` | `1/2` | `−1.79 dB` (`+0.24`) | `−1.73 dB` (`+0.29`) | `0.28` / `5.2` (`70`) | `AFF3CT` 5G NR `CA-SCL-32`: `−1.48 dB` (`+0.45`) · `CA-SCL-8`: `−1.10 dB` (`+0.68`) | `35.2` / `8.9` |
| `128/104` | `13/16` | `+1.97 dB` (`+0.33`) | `+2.06 dB` (`+0.42`) | `0.33` / `5.7` (`62`) | `AFF3CT` 5G NR `CA-SCL-32`: `+2.13 dB` (`+0.39`) · ranked-syndrome `10^6`: `+3.04 dB` (`+1.39`) | `28.7` / `4.0` |
| `174/91` | `0.52` | `−1.50 dB` (`+0.22`) | `−1.46 dB` (`+0.26`) | `0.40` / `8.8` (`111`) | `ft8_lib` `(174, 91)` BP-25 LDPC: `+0.49 dB` (`+2.19`) | `11.2` |
| `256/128` | `1/2` | `−1.78 dB` (`+0.23`) | `−1.74 dB` (`+0.27`) | `0.52` / `10.7` (`122`) | `AFF3CT` 5G NR `CA-SCL-32`: `−1.51 dB` (`+0.46`) | `67.2` |
| `512/256` | `1/2` | `−1.83 dB` (`+0.29`) | `−1.80 dB` (`+0.32`) | `28.7` / `23.0` (`348`) | `AFF3CT` 5G NR `CA-SCL-32`: `−1.54 dB` (`+0.55`) · LTE Turbo: `−0.61 dB` (`+1.37`) | `117.0` / `25.4` |
| `512/448` | `7/8` | `+2.91 dB` (`+0.18`) | `+2.93 dB` (`+0.20`) | `49.7` / `45.0` (`732`) | `AFF3CT` 5G NR `CA-SCL-32`: `+3.19 dB` (`+0.42`) · LTE Turbo: `+5.04 dB` (`+2.11`) | `95.5` / `44.3` |
| `648/324` | `1/2` | `−1.44 dB` (`+0.72`) | `−1.37 dB` (`+0.79`) | `8.0` / `7.4` (`180`) | `802.11n/ac` Wi-Fi LDPC: `−0.55 dB` (`+1.49`) | `517.3` |
| `648/540` | `5/6` | `+2.71 dB` (`+0.65`) | `+2.95 dB` (`+0.89`) | `12.8` / `13.9` (`201`) | `AFF3CT` Wi-Fi LDPC (`B=1`): `+3.12 dB` (`+0.92`) · `tavildar` Wi-Fi: `+3.40 dB` (`+1.19`) | `24.7` / `632.7` |
| `1,024/128` | `1/8` | `−8.96 dB` (`+0.27`) | `−8.93 dB` (`+0.31`) | `36.0` / `19.7` (`353`) | `AFF3CT` 5G NR `CA-SCL-32`: `−8.55 dB` (`+0.65`) · `srsRAN` `SSC`: `−6.83 dB` (`+2.20`) | `134.9` / `13.5` |
| `1,024/512` | `1/2` | `−1.67 dB` (`+0.58`) | `−1.62 dB` (`+0.63`) | `6.3` / `7.4` (`166`) | `AFF3CT` 5G NR `CA-SCL-32`: `−1.62 dB` (`+0.62`) · `AFF3CT` Turbo: `−1.03 dB` (`+1.15`) | `211.2` / `54.9` |
| `1,024/896` | `7/8` | `+3.15 dB` (`+0.46`) | `+3.21 dB` (`+0.51`) | `16.5` / `25.8` (`463`) | `AFF3CT` 5G NR `CA-SCL-32`: `+3.16 dB` (`+0.45`) · LTE Turbo: `+4.50 dB` (`+1.70`) | `162.3` / `92.1` |
| `1,296/648` | `1/2` | `−1.72 dB` (`+0.58`) | `−1.66 dB` (`+0.64`) | `14.0` / `14.1` (`128`) | `802.11n/ac` Wi-Fi LDPC: `−0.79 dB` (`+1.45`) | `1,215.0` |
| `1,944/972` | `1/2` | `−1.91 dB` (`+0.46`) | `−1.85 dB` (`+0.53`) | `21.3` / `22.5` (`104`) | `802.11n/ac` Wi-Fi LDPC: `−0.92 dB` (`+1.41`) | `2,170.8` |
| `1,944/1,620` | `5/6` | `+2.59 dB` (`+0.65`) | `+2.73 dB` (`+0.79`) | `34.1` / `22.2` (`116`) | `802.11n/ac` Wi-Fi LDPC: `+2.98 dB` (`+0.99`) | `2,766.2` |
| `2,048/1,024` | `1/2` | `−1.92 dB` (`+0.46`) | `−1.86 dB` (`+0.52`) | `2.16` / `9.1` (`73`) | `AFF3CT` 5G NR `CA-SCL-32`: `−1.77 dB` (`+0.61`) · `AFF3CT` Turbo: `−1.24 dB` (`+1.11`) | `391.4` / `108.3` |
| `2,048/1,723` | `0.84` | `+2.69 dB` (`+0.63`) | `+2.82 dB` (`+0.77`) | `33.0` / `25.2` (`161`) | `AFF3CT` `10GBASE-T` LDPC (`B=1`): `+3.07 dB` (`+0.96`) | `119.4` |
| `4,096/2,048` | `1/2` | `−2.13 dB` (`+0.36`) | `−2.11 dB` (`+0.38`) | `9.6` / `22.4` (`196`) | `turbofec` LTE Turbo: `−1.32 dB` (`+1.15`) | `201.1` |
| `8,192/4,096` | `1/2` | `−2.28 dB` (`+0.30`) | `−2.20 dB` (`+0.38`) | `11.4` / `39.6` (`100`) | `AFF3CT` CCSDS `AR4JA` LDPC (`B=1`): `−1.52 dB` (`+1.05`) | `1,779.6` |
| `16,200/7,200` | `4/9` | `−2.88 dB` (`+0.50`) | `−2.88 dB` (`+0.51`) | `96.2` / `193.4` (`1,001`) | `xdsopl` `DVB-S2` LDPC (`AVX2 B=1` / Scalar `B=1`): `−2.31 dB` (`+1.07`) | `2,458` / `6,814` |
| `16,200/14,400` | `8/9` | `+2.93 dB` (`+0.25`) | `+2.93 dB` (`+0.25`) | `74.2` / `125.4` (`1,516`) | `xdsopl` `DVB-S2` LDPC (`AVX2 B=1` / Scalar `B=1`): `+3.26 dB` (`+0.57`) | `954` / `2,762` |
| `64,800/32,400` | `1/2` | `−2.52 dB` (`+0.21`) | `−2.51 dB` (`+0.22`) | `383.8` / `1,201` (`7,591`) | `xdsopl` `DVB-S2` LDPC (`AVX2 B=1` / Scalar `B=1`): `−1.94 dB` (`+0.79`) | `11,782` / `35,531` |
| `64,800/54,000` | `5/6` | `+1.77 dB` (`+0.12`) | `+1.80 dB` (`+0.14`) | `303.5` / `801` (`3,986`) | `xdsopl` `DVB-S2` LDPC (`AVX2 B=1` / Scalar `B=1`): `+2.13 dB` (`+0.48`) | `8,172` / `27,121` |

*Notes on tradeoffs:* On unverified ultra-short blocks (`48/24`, `72/64`), `Liquid-DSP`'s fixed table lookups run in `0.05–0.06 µs` at a `1.83–2.67 dB` sensitivity cost (`−0.23` vs. `+2.44 dB` on `48/24` and `+4.35` vs. `+6.18 dB` on `72/64` when both run unverified at `cap = 1`). When 16–32 independent frames are queued simultaneously for multi-frame batch decoding (`B = 16..32`), `xdsopl` `DVB-S2` `AVX2 B=32` (`450–898 Mb/s`, `2.1–10.4 MiB` batch workspace) and Bobcat's opt-in 64-frame Int4 batch LDPC module (`BOBCAT_ENABLE_BATCH=ON`, [details](docs/CUDA_AND_COMPANIONS.md)) trade multi-millisecond batch queuing delay for higher aggregate throughput than single-frame (`B = 1`) turnaround.

### Full-plane 2D `(n, k)` coverage

Across `3,295` `(n, k)` pairs spanning $`2 \le n \le 65{,}536`$ bits, verified List-64 `DEEP` ($`k \ge 12`$, `2,914` cells) records a **`0.35 dB` median gap** (`0.89 dB` 90th percentile, `0` hard failures, `0` cliffs $`\ge 3.2\text{ dB}`$) to the PPV List-64 bound, while unassisted single-shot `cap = 1 DEEP` records a **`0.55 dB` median gap** (`1.15 dB` 90th percentile) to the PPV $`L = 1`$ bound. Across the same `3,295`-shape grid on an isolated Zen 5 core, waterfall median latency `p50` has a grid median of **`22.1 µs`** (`398.5 µs` grid median `p99`):

![Bobcat 1.0 2D (n, k) code performance heatmap: Es/N0 gap to Finite-Length PPV Bound at 1% BLER across n = 2 to 65,536 bits](docs/charts/bobcat_1_0_heatmap_perf_kn.png)

![Bobcat 1.0 2D (n, k) single-core AMD Zen 5 decode latency heatmap (p50 and p99 microseconds at 1% BLER waterfall across n = 2 to 65,536 bits)](docs/charts/bobcat_1_0_heatmap_latency_kn.png)

## Bit FEC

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

The [verified driver](tests/fec/verified_sweep.cpp) reads one row per line in the order shown below. The fields are wire bits, data bits, call budget, Es/N₀ in dB, measured frames and random bank. Use GCC 13 and libstdc++ for the same normal samples. The driver seals random messages, adds independent Gaussian noise to BPSK symbols and quantizes signed Q4 readings. Four warm-ups precede each row. Timing includes all public soft decode calls, including rejections. Run the timing command on an isolated AVX-512 core with its sibling idle.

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
