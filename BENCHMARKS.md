# Bobcat 1.0.0 benchmarks

A receiver needs to know how quickly clean frames finish, how long difficult frames can take, and how often a frame is actually recovered. The tables below keep those questions separate. Each table links to the recorded inputs and results.

[Bit FEC](#bit-fec) · [Companion](#companion-latency) · [Noise trials](#noise-and-integrity) · [Reproduction](#reproduce-the-checks)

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
