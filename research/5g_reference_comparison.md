# Extended 29-Shape 3GPP TS 38.212 5G NR Polar Reference Comparison (`Bobcat 1.0.0`)

This research note documents the paired finite-blocklength sensitivity and single-core AMD Ryzen Threadripper 9980X (Zen 5 AVX-512) latency comparison between **`Bobcat 1.0.0`** and an external benchmark-only **3GPP TS 38.212 5G NR Polar** Fast-SSC / Fast-SSCL reference suite across **29 code shapes** spanning blocklengths $`n \in [2, 1024]`$ and code rates $`R \in [1/8, 63/64]`$ ([`5g_extended_controls.csv`](5g_extended_controls.csv), complementing the 20-shape anchor sweeps [`../results/bobcat_fec_effort_scaling.csv`](../results/bobcat_fec_effort_scaling.csv) and [`5g_reference_controls.csv`](5g_reference_controls.csv)).

> [!IMPORTANT]
> **Strict Clean-Room Isolation:** All 3GPP TS 38.212 5G NR Polar decoders referenced here are external benchmark-only scientific controls maintained outside the `Bobcat` repository. Zero lines of polar, successive-cancellation, or standards-essential code exist anywhere in `libbobcat` or `libbobcat_soft_decision`.

## 1. Three-Regime Paired Protocol

All 29 shapes share the same signed 4-bit (`Q4` `int8_t`) BPSK-over-AWGN channel ($`E_s / N_0`$ in dB), 25,000 paired common-random-number frames per $`0.10\text{ dB}`$ bracket step, and quiet single-core Zen 5 AVX-512 timing (`-O3 -fno-lto`, `0.000%` SMT sibling busy time verified via `/proc/stat`, 2,000 warm clean trials and 2,500 warm trials at each decoder's own $`1\%\text{ BLER} - 0.50\text{ dB}`$ waterfall operating point):

1. **Zone 1 — Ultra-Short Regime ($`n \in \{2, 8, 16, 32\}`$, $`R = 1/2`$, Outside 5G NR Polar Spec):**
   - 3GPP TS 38.212 mandates minimum mother length $`N_{\min} = 32`$ and switches ultra-short UCI payloads below $`A = 12`$ information bits to small block / Reed–Muller codes, while $`k \lt 48`$ cannot embed a 40-bit `Sip40` tag.
   - `Bobcat 1.0.0` natively supports every $`1 \le k \le n`$ and is evaluated here at $`B = 1`$ unverified maximum-likelihood (`BOBCAT_FLAG_ALLOW_UNVERIFIED`, `verify_cb == NULL`) against the exact composite finite-blocklength converse $`\max(\mathrm{PPV\text{-}MC}_{L=1},\, \mathrm{SPB}_{1959})`$, combining the Polyanskiy–Poor–Verdú BI-AWGN Meta-Converse and Shannon's 1959 equal-energy sphere-packing bound (both strictly valid for every binary BPSK code in $`\{\pm\sqrt{E_s}\}^n \subset S^{n-1}(\sqrt{n E_s})`$). At `2/1`, `Bobcat`'s exact repetition ML achieves `+1.3138 dB` vs. the exact `+1.3129 dB` antipodal limit (`+0.0009 dB` Q4 quantization delta) in **`0.03 µs` (`30 ns`)** clean `p50` (`0.03–0.04 µs` waterfall `p99`); at `8/4`, exact `[8, 4, 4]` Extended Hamming (`0x0B` field degree 3) reaches **`+0.8246 dB`** (`0.74 µs` `p99`); at `16/8` (`0x13` field degree 4) `Bobcat` reaches **`+0.6000 dB`** (`1.21 µs` `p99`); and at `32/16` `Bobcat` reaches **`+0.1197 dB`** (`0.95 µs` clean `p50`, `1.25 µs` waterfall `p99`).
2. **Zone 2 — In-Spec 5G NR & Non-Power-of-2 Fractional Regime ($`n \in [64, 1024]`$, $`R \in [1/8, 7/8]`$, `22` Shapes incl. `7` `★` Fractional Shapes):**
   - Every frame embeds $`k - 40`$ payload bits plus a 40-bit `SipHash-2-4` integrity tag (`Sip40`, **`0` wrong deliveries** across all rows), compared against the exact $`2^{18}`$-bin log-sum-exp FFT `PPV-List64` finite-blocklength bound:

```math
\Delta_{\mathrm{PPV}} = \left(\frac{E_s}{N_0}\right)_{1\%} - \left(\frac{E_s}{N_0}\right)_{\mathrm{PPV}} \quad (\text{dB}).
```

   - For coded length $`E = n`$ and $`K = k`$, the external 5G NR reference implements TS 38.212 Section 5.3.1.1 mother selection ($`N_{\mathrm{mom}} = 2^m \in [64, 1024]`$), Table 5.3.1.2-1 reliability sequence $`Q_0^{N_{\max}-1}`$, Table 5.4.1.1-1 sub-block interleaving, Section 5.4.1.2 shortening / puncturing / MRC repetition, and Section 5.4.1.3 triangular channel interleaving (`I_BIL = 1`), evaluated at `5G_NR_L32_B64` ($`L = 32`$, matched $`B = 64`$, `299 KiB`), `5G_NR_L128_B64` ($`L = 128`$, matched $`B = 64`$, `1.16 MiB`), and `5G_NR_L128_B129` ($`L = 128`$, full list $`B = 129`$, `1.16 MiB`).
   - Seven non-power-of-2 fractional shapes (`96/48 ★`, `160/64 ★`, `192/80 ★`, `300/125 ★`, `384/256 ★`, `600/350 ★`, `768/512 ★`) probe `N_mother = 2^m` rate-matching cliffs where 5G NR Polar must puncture or shorten $`25\%\text{–}41.4\%`$ of a larger $`2^m`$ mother block — paying both a polarization-loss spike and the full $`2^m`$ mother-tree traversal latency.
3. **Zone 3 — Ultra-High Code Rates Above 5G NR Polar's $`R \le 7/8`$ Spec Ceiling (`1024/960` `15/16`, `1024/992` `31/32`, `1024/1008` `63/64`):**
   - 3GPP TS 38.212 / TS 38.331 cap UCI Polar code rates (`PUCCH-MaxCodeRate` $`r_{\max} = 0.80`$; downlink `DCI` $`K \le 164, N \le 512`$) and assign high-rate transport blocks to LDPC.
   - `Bobcat 1.0.0` (`HighRate256` algebraic Chase-BMA in `<= 32 KiB` L1 scratch, `Sip40 B = 64`, `8.10–8.21 µs` clean `p50` via the zero-disagreement clean shortcut) extends smoothly to `15/16`, `31/32`, and `63/64` within `+0.20..+0.31 dB` of `PPV-List64`. For completeness, `5g_extended_controls.csv` (`in_5g_spec = 0`) and Table 3 below also record an out-of-spec custom extrapolation of the $`N = 1024`$ TS 38.212 sequence (`K = 960..1008`, italicized in Table 3 and excluded from in-spec chart curves because compliant 3GPP NR Polar encoders reject unsegmented $`R \gt 7/8`$ configurations).

## 2. Aggregate Scorecards (22 In-Spec Shapes & 7 Fractional `★` Shapes)

| Decoder configuration | Check budget $`B`$ | Workspace RAM | 22-shape in-spec median gap | 7-fractional `★` median gap | In-spec wins vs. `5G L=32 (B=64)` | In-spec wins vs. `5G L=128 (B=64)` | In-spec wins vs. `5G L=128 (B=129)` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **`Bobcat 1.0.0 DEEP`** | `64` | `512 KiB` (`524,288 B`) | **`+0.15 dB`** | **`+0.17 dB`** | **`22 / 22`** (`7/7 ★`, med `+0.43 dB`) | **`22 / 22`** (`7/7 ★`, med `+0.23 dB`) | **`20 / 22`** (`7/7 ★`, med `+0.22 dB`) |
| **`Bobcat 1.0.0 BALANCED`** | `64` | `512 KiB` (`524,288 B`) | **`+0.17 dB`** | **`+0.19 dB`** | **`22 / 22`** (`7/7 ★`, med `+0.43 dB`) | **`22 / 22`** (`7/7 ★`, med `+0.21 dB`) | **`19 / 22`** (`7/7 ★`, med `+0.19 dB`) |
| **`Bobcat 1.0.0 FAST`** | `64` | `512 KiB` (`524,288 B`) | **`+0.23 dB`** | **`+0.26 dB`** | **`22 / 22`** (`7/7 ★`, med `+0.37 dB`) | **`19 / 22`** (`7/7 ★`, med `+0.21 dB`) | **`14 / 22`** (`6/7 ★`, med `+0.15 dB`) |
| **`Bobcat 1.0.0 LOW_RAM_32K`** | `64` | **`32 KiB`** (`32,768 B`) | **`+0.32 dB`** | **`+0.34 dB`** | **`22 / 22`** (`7/7 ★`, med `+0.35 dB`) | **`14 / 22`** (**`7/7 ★`**, med `+0.09 dB`) | **`11 / 22`** (**`7/7 ★`**, med `+0.09 dB`) |
| **`Bobcat 1.0.0 ULTRA_FAST`** | `64` | `512 KiB` (`524,288 B`) | **`+0.38 dB`** | **`+0.45 dB`** | **`18 / 22`** (`7/7 ★`, med `+0.27 dB`) | `11 / 22` (`5/7 ★`, med `+0.03 dB`) | `6 / 22` (`5/7 ★`, med `+0.02 dB`) |
| `5G NR Polar L=32` | `64` | `299 KiB` (`306,176 B`) | `+0.51 dB` | `+0.64 dB` | — | — | — |
| `5G NR Polar L=128 (matched)` | `64` | `1.16 MiB` (`1,215,488 B`) | `+0.39 dB` | `+0.43 dB` | — | — | — |
| `5G NR Polar L=128 (full list)` | `129` | `1.16 MiB` (`1,215,488 B`) | `+0.35 dB` | `+0.40 dB` | — | — | — |

Key highlights from the extended 29-shape sweep:

- **22/22 Full In-Spec Sweep at Matched $`B = 64`$:** `Bobcat 1.0.0 DEEP` sweeps **both** `5G NR Polar L=32 (B=64)` (**22 / 22**) and `5G NR Polar L=128 (matched B=64)` (**22 / 22**, in `2.32×` less RAM), while `BALANCED` also sweeps `L=32` **22 / 22** and wins **21 / 22** against `L=128 (matched B=64)`.
- **Non-Power-of-2 Mother-Block Cliffs (`7 / 7 ★` Sweep Even at `32 KiB` L1):** When $`n \notin \{2^m\}`$, 5G NR Polar must decode a $`2\times`$-tier mother block (`N_mom = 256` for `160/64 ★` and `192/80 ★`; `N_mom = 512` for `300/125 ★` and `384/256 ★`; `N_mom = 1024` for `600/350 ★` and `768/512 ★`). On `300/125 ★`, `5G NR L=32` degrades to `+0.731 dB` from `PPV-List64` vs. `+0.172 dB` for `Bobcat DEEP` (**`+0.56 dB` gain**), while on `600/350 ★` `Bobcat FAST` (`281 µs` waterfall `p99`) is **`+0.22 dB` more sensitive and `5.7×` faster** than `5G NR L=128` (`1,603 µs`). Even `Bobcat LOW_RAM_32K` (`32 KiB`) defeats unconstrained `5G NR L=128 (B=129, 1.16 MiB)` on **all 7 out of 7** fractional shapes in **`37.1×` less RAM**.

## 3. Full 33-Shape Sensitivity & Waterfall `p99` Table (`n = 2..2,048`)

Each cell reports **1% BLER $`E_s/N_0`$ in dB (own $`1\% - 0.50\text{ dB}`$ waterfall `p99` in µs)** on a single quiet Zen 5 AVX-512 physical core (`0.000%` SMT sibling busy). Italicized 5G entries (`R > 7/8`) denote out-of-spec custom `Q_1024` extrapolations (`in_5g_spec = 0`); the final four `n = 2,048` rows extend into Zone 4 (`S = 2` coprime-interleaved balanced multi-subblock Chase above 3GPP TS 38.212's `N_max = 1,024` single-block control limit).

| Shape (`N/K`) | 3GPP Mother (`mode`) | Theoretical Bound (dB) | `Bobcat Fast` | `Bobcat 32 KiB` | `Bobcat Balanced` | `Bobcat Deep` | `5G L=32` `B=64` | `5G L=128` `B=64` | `5G L=128` `B=129` |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `2/1` | Outside 5G (`B=1` ML) | `+1.313` | `+1.314` (`0.04`) | `+1.314` (`0.03`) | `+1.314` (`0.03`) | `+1.314` (`0.03`) | — | — | — |
| `8/4` | Outside 5G (`B=1` ML) | `+0.538` | `+0.825` (`0.70`) | `+0.825` (`0.70`) | `+0.825` (`0.75`) | `+0.825` (`0.74`) | — | — | — |
| `16/8` | Outside 5G (`B=1` ML) | `+0.060` | `+0.600` (`1.20`) | `+0.600` (`1.21`) | `+0.600` (`1.21`) | `+0.600` (`1.21`) | — | — | — |
| `32/16` | Outside 5G (`B=1` ML) | `-0.460` | `+0.120` (`1.25`) | `+0.120` (`1.25`) | `+0.120` (`1.25`) | `+0.120` (`1.25`) | — | — | — |
| `64/48` | `64` (`exact_or_rep`) | `+0.852` | `+0.960` (`52`) | `+0.960` (`267`) | `+0.960` (`87`) | `+0.960` (`267`) | `+1.172` (`41`) | `+0.974` (`182`) | `+0.785` (`181`) |
| `96/48` ★ | `128` (`shorten`) | `-1.899` | `-1.698` (`72`) | `-1.820` (`343`) | `-1.751` (`116`) | `-1.820` (`343`) | `-1.402` (`59`) | `-1.658` (`279`) | `-1.732` (`278`) |
| `128/48` | `128` (`exact_or_rep`) | `-3.536` | `-3.421` (`172`) | `-3.166` (`141`) | `-3.451` (`250`) | `-3.453` (`406`) | `-3.088` (`58`) | `-3.247` (`272`) | `-3.396` (`270`) |
| `128/64` | `128` (`exact_or_rep`) | `-1.869` | `-1.778` (`118`) | `-1.694` (`165`) | `-1.785` (`234`) | `-1.795` (`393`) | `-1.526` (`76`) | `-1.692` (`354`) | `-1.791` (`375`) |
| `128/112` | `128` (`exact_or_rep`) | `+2.734` | `+2.810` (`52`) | `+2.807` (`175`) | `+2.806` (`140`) | `+2.806` (`236`) | `+3.196` (`46`) | `+3.144` (`162`) | `+3.111` (`162`) |
| `160/64` ★ | `256` (`puncture`) | `-3.179` | `-3.059` (`127`) | `-2.931` (`177`) | `-3.067` (`186`) | `-3.083` (`325`) | `-2.576` (`84`) | `-2.853` (`422`) | `-2.906` (`438`) |
| `192/80` ★ | `256` (`puncture`) | `-2.966` | `-2.812` (`142`) | `-2.700` (`208`) | `-2.829` (`215`) | `-2.832` (`351`) | `-2.314` (`93`) | `-2.539` (`436`) | `-2.571` (`465`) |
| `256/64` | `256` (`exact_or_rep`) | `-5.671` | `-5.559` (`126`) | `-5.454` (`178`) | `-5.578` (`186`) | `-5.591` (`321`) | `-5.239` (`84`) | `-5.434` (`404`) | `-5.517` (`419`) |
| `256/128` | `256` (`exact_or_rep`) | `-1.929` | `-1.722` (`167`) | `-1.604` (`287`) | `-1.799` (`258`) | `-1.822` (`446`) | `-1.449` (`123`) | `-1.557` (`597`) | `-1.601` (`611`) |
| `256/224` | `256` (`exact_or_rep`) | `+2.851` | `+2.987` (`195`) | `+3.064` (`449`) | `+2.916` (`377`) | `+2.906` (`592`) | `+3.111` (`108`) | `+2.981` (`493`) | `+2.930` (`495`) |
| `300/125` ★ | `512` (`puncture`) | `-3.040` | `-2.781` (`154`) | `-2.660` (`299`) | `-2.852` (`250`) | `-2.868` (`447`) | `-2.309` (`154`) | `-2.567` (`742`) | `-2.575` (`730`) |
| `384/256` ★ | `512` (`shorten`) | `+0.011` | `+0.282` (`178`) | `+0.350` (`560`) | `+0.219` (`313`) | `+0.181` (`594`) | `+0.560` (`209`) | `+0.416` (`1069`) | `+0.406` (`1026`) |
| `512/128` | `512` (`exact_or_rep`) | `-5.829` | `-5.478` (`179`) | `-5.353` (`320`) | `-5.545` (`247`) | `-5.565` (`450`) | `-5.215` (`162`) | `-5.410` (`783`) | `-5.428` (`805`) |
| `512/256` | `512` (`exact_or_rep`) | `-2.072` | `-1.736` (`207`) | `-1.762` (`654`) | `-1.808` (`283`) | `-1.832` (`822`) | `-1.522` (`227`) | `-1.650` (`1116`) | `-1.679` (`1092`) |
| `512/384` | `512` (`exact_or_rep`) | `+1.000` | `+1.286` (`207`) | `+1.342` (`875`) | `+1.228` (`381`) | `+1.165` (`738`) | `+1.417` (`234`) | `+1.299` (`1118`) | `+1.284` (`1129`) |
| `512/448` | `512` (`exact_or_rep`) | `+2.828` | `+3.015` (`226`) | `+3.075` (`974`) | `+2.954` (`421`) | `+2.927` (`753`) | `+3.187` (`201`) | `+3.051` (`921`) | `+3.050` (`921`) |
| `600/350` ★ | `1024` (`shorten`) | `-1.081` | `-0.696` (`275`) | `-0.606` (`802`) | `-0.753` (`512`) | `-0.754` (`690`) | `-0.325` (`330`) | `-0.476` (`1603`) | `-0.476` (`1585`) |
| `768/512` ★ | `1024` (`shorten`) | `-0.119` | `+0.313` (`220`) | `+0.347` (`1218`) | `+0.232` (`600`) | `+0.233` (`696`) | `+0.520` (`362`) | `+0.390` (`1740`) | `+0.389` (`1743`) |
| `1024/128` | `1024` (`exact_or_rep`) | `-9.212` | `-8.750` (`172`) | `-8.636` (`375`) | `-8.840` (`341`) | `-8.837` (`485`) | `-8.567` (`183`) | `-8.748` (`972`) | `-8.775` (`922`) |
| `1024/512` | `1024` (`exact_or_rep`) | `-2.228` | `-1.628` (`178`) | `-1.601` (`800`) | `-1.717` (`386`) | `-1.719` (`431`) | `-1.588` (`425`) | `-1.716` (`2085`) | `-1.721` (`1995`) |
| `1024/768` | `1024` (`exact_or_rep`) | `+0.881` | `+1.314` (`275`) | `+1.359` (`2023`) | `+1.225` (`708`) | `+1.212` (`938`) | `+1.410` (`432`) | `+1.293` (`2093`) | `+1.292` (`2073`) |
| `1024/896` | `1024` (`exact_or_rep`) | `+2.744` | `+3.059` (`256`) | `+3.067` (`2357`) | `+2.960` (`729`) | `+2.953` (`1046`) | `+3.163` (`354`) | `+3.072` (`1666`) | `+3.072` (`1613`) |
| `1024/960` | Above 5G `R≤7/8` | `+4.070` | `+4.501` (`598`) | `+4.376` (`912`) | `+4.402` (`627`) | `+4.376` (`913`) | *`+4.350` (`300`)* | *`+4.243` (`1347`)* | *`+4.236` (`1372`)* |
| `1024/992` | Above 5G `R≤7/8` | `+5.074` | `+5.367` (`220`) | `+5.281` (`537`) | `+5.297` (`460`) | `+5.267` (`801`) | *`+5.296` (`244`)* | *`+5.202` (`982`)* | *`+5.181` (`968`)* |
| `1024/1008` | Above 5G `R≤7/8` | `+5.837` | `+5.979` (`158`) | `+5.937` (`333`) | `+5.936` (`301`) | `+5.936` (`397`) | *`+6.059` (`175`)* | *`+6.019` (`627`)* | *`+5.996` (`631`)* |
| `2048/512` | Above 5G `N≤1024` (`S=2`) | `-6.202` | `-5.018` (`471`) | `-4.992` (`1502`) | `-5.125` (`566`) | `-5.137` (`1223`) | — | — | — |
| `2048/1024` | Above 5G `N≤1024` (`S=2`) | `-2.369` | `-1.355` (`501`) | `-1.310` (`3587`) | `-1.436` (`920`) | `-1.438` (`1814`) | — | — | — |
| `2048/1536` | Above 5G `N≤1024` (`S=2`) | `+0.767` | `+1.532` (`746`) | `+1.561` (`6640`) | `+1.480` (`1047`) | `+1.470` (`2230`) | — | — | — |
| `2048/1920` | Above 5G `N≤1024` (`S=2`) | `+3.996` | `+4.837` (`1013`) | `+4.776` (`1616`) | `+4.735` (`1099`) | `+4.719` (`1714`) | — | — | — |
