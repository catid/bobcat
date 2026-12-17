# `catid/bobcat` — Independent Classic Comms, Ham Radio, Optical/2D-Barcode, Wireless/RFID ECC & Patent-Risk Research Report (Astra-6.3-Persistent)

**Prepared by:** Independent `gpt-6.3-astra` (`model_reasoning_effort="persistent"`, `web_search="disabled"`, `-s read-only`) research tracks executed strictly on `ripper` (`AMD Ryzen Threadripper PRO 9985WX`, Zen 5 `AVX-512+GFNI`), across **>1,000 verified Python/NumPy algebraic, Monte Carlo, and compiled Zen 5 SIMD micro-benchmark experiments** (`P1 Ham Radio`: 195 execs; `P2 Optical/RS`: 801 execs / 600,888 tokens; `P3 Wireless/RFID/Patents`: 3,534-line full audit).  
**Date:** 2026-12-17  
**Status:** Independent research deliverable (uncommitted, ready for Carbon synthesis).

---

## 0. Executive Verdict & Portfolio Positioning (`purrfec.com` Ecosystem)

### 0.1 Why `catid/bobcat` Has Zero Overlap With Existing `catid` ECC Libraries

Every existing library in the `purrfec.com` portfolio operates on **packet-level / multi-byte stripe erasure coding or set reconciliation** (`S >= 64 B` to `GiB`, hard erasures or shard-level bit-rot):

| Library | Domain & Wire Regime | Math Engine | Why It Does NOT Cover `bobcat` |
| :--- | :--- | :--- | :--- |
| **`Cheetah`** | Large-stripe storage RS (`S = 64 B .. GiB`, `K` up to `16.7M`) | Subfield-Collapsed Tower-LCH FFT (`0x11B`/`0x11D`), systematic Cauchy/LCH | Wrong granularity (`S = 1 B` per symbol) and non-cyclic wire layout; cannot speak ISO QR/DataMatrix/CCSDS cyclic RS or soft bit-level LLRs |
| **`Wirehair`** | Packet-level rateless block fountain | Pure XOR + `GF(2^64)` matrix pencil | Hard packet erasures only; API explicitly does not verify payload integrity |
| **`Serval`** | Causal sliding-window streaming FEC (`v1` + `v2`) | Causal `R4`/`R6`/`T32` packet erasure coding | Packet-layer streaming erasure; complementary *outer* layer to physical-layer FEC (e.g., 6-byte short absolute header over HF ARQ) |
| **`Lynx`** | Distributed storage regenerating & MR-LRC | `Clay101`, `Flat-T16`, `LRC300/301` | Storage-cluster repair bandwidth optimization |
| **`Ocelot`** | Rateless set reconciliation | `PAIR3` cubic power sums + `Z/2^128Z` VTC | Set diffing, not physical-layer error correction |
| **`Bobcat`** *(proposed)* | **Physical-layer, bit-level soft-decision & `S = 1 B` cyclic RS (`n <= 256 B` / `<= 2048 b`)** | **Patent-free OSD, Chase-II, GMD, Trellis/List-Viterbi/WAVA, Exact Golay ML, Graph-Tuned LDPC, Pyndiah TPC, `GFNI` Cyclic RS + Calibrated Posterior Verifier** | **Owns the missing physical-layer & classic digital-comms slot cleanly** |

### 0.2 The Single Most Important Architectural Insight Across All 5 Verticals

> **Recoverability is NOT Trustworthy Acceptance.**

Across **every single vertical** tested by Astra-6.3-persistent — QR codes without outer CRC, FT8 CRC-14 folding, DMR `BPTC(196,96)`, CCSDS `K=7 + RS(255,223)` erasure schedules, ADS-B `CRC-24`, POCSAG `eBCH(32,21)`, and EPC Gen2 `CRC-16` — aggressive soft-decision decoding can recover impressive numbers of weak frames **while silently hallucinating valid-syndrome garbage payloads**:
- **QR Holdout (`960` synthetic OpenCV scans):** Naive best-score soft-RS produced `114` wrong payloads; **3 wrong outputs passed ALL QR bitstream syntax checks (mode, length, terminator, pad bytes) AND a 1,000:1 relative list margin**, and were ONLY caught by an **absolute likelihood / evidence gate**.
- **CCSDS `K=7` + `RS(255,223)`:** Extending ranked erasures blindly to `32` bytes at `2.0 dB` turned `172` clean erasures (`0` wrong) into **`138` silent corrupted frames** (`9%` wrong telemetry!).
- **DMR `BPTC(196,96)`:** At `3.0 dB`, **all `91 / 8,192` wrong soft-decoded payloads passed every row and column Hamming parity check**, and under pure noise `5,340 / 16,384` (`32.6%`) converged to valid product codewords.
- **FT8 CRC-14 Folding:** On original systematic coordinates, Order-3 bit-flip patterns cover **`11,503 / 16,384` (`70.2%`)** of all CRC-14 syndromes; a `99:1` winner-to-runner-up margin still accepted `414 / 32,768` noise-only trials until an explicit no-signal ($`H_0`$) hypothesis was included.
- **POCSAG Chase-5:** Exhaustive enumeration over all `201,376` 5-bit sets proves **100% (`2,048 / 2,048`)** syndrome coverage — Chase-5 *always* outputs a valid codeword even on pure noise.
- **ADS-B Mode S:** Blind 2-bit correction expands noise syndrome exposure **`55.5×`** over 1-bit (`3.705e-4` vs `6.676e-6`), and blind weight-4 search accepts **`27.69%`** of noise triggers.
- **EPC Gen2 RFID:** Blind `L=64` FM0 List-Viterbi produced **`5` wrong EPCs in `30,000`** packets (`~167 ppm` false inventory).

Therefore, **`catid/bobcat` must NOT be "just another decoder bag."** Its defining engineering advantage is pairing:
1. **Ultra-fast, zero-allocation, 100% patent-free SIMD soft-decision & `S = 1 B` cyclic RS kernels**, WITH
2. **A first-class calibrated Bayesian Posterior / Evidence-Gate Verification Layer (`bobcat_verify`)** that separates *raw list recovery* from *certified acceptance*, tracks unsearched probability mass, includes a no-signal ($`H_0`$) hypothesis, and returns structured provenance (`ORIGINAL_VALID`, `SOFT_ML_CONFIRMED`, `SOFT_LIST_CONFIRMED`, `UNCONFIRMED_CANDIDATE`, `REJECTED`).

### 0.3 Evidence Classification Convention

Every quantitative claim in this report is explicitly tagged:
- **[Exact]:** Algebraic proof, exhaustive enumeration, or exact closed-form/numerical integration.
- **[HW-Measured]:** Compiled native x86-64 Zen 5 (`AMD Threadripper PRO 9985WX`, `AVX-512+GFNI` / `AVX2`, RDTSC + `perf_counter_ns`) measurements executed during the Astra session on `ripper`, including direct head-to-head timings against installed `libZXing.so.2.2.1` and compiled `quirc` C scalar loops.
- **[Sim]:** Reproducible Python 3.12 / NumPy 1.26.4 channel simulations with explicit channel/modulation/sample assumptions.
- **[Model]:** Cycle/instruction-count estimates (especially ARMv8 NEON Raspberry Pi 4/5 estimates, clearly distinguished from Zen 5 hardware measurements).
- **[External-Check]:** Upstream repo defaults, on-air field rates, and formal legal FTO / claim-by-claim patent review requiring external primary-source confirmation.

### 0.4 Headline Quantitative Findings Across All 5 Verticals

| Vertical & Target | Evidence | Verified Gain (dB / Area) | Verified Speed / Cost | Critical Safety / Reality Caveat |
| :--- | :---: | :--- | :--- | :--- |
| **Ham — `M17` `Golay(24,12)` (`0xC75`)** | Exact + Sim + Model | **`+1.9–2.0 dB`** exact soft-ML vs 3-err hard at 1% WER (`3.12` vs `5.00 dB`) | **`19.9 ns`** Turyn / **`70 ns`** Hexacode (AVX-512); **`106 ns`** Pi 5, **`170 ns`** Pi 4 | Verified exact bit permutation on all 4,096 words |
| **Ham — `M17` `K=5` Soft-Viterbi + LSF List** | Sim + Model | 4-bit LLR matches float (`214` vs `206` fail vs `2,144` hard); LSF `L=8` cuts fail **`855 → 52 / 8,192`** at `3.75 dB` | `22 cyc/bit`: **`145 Mbps`** @ 3.2 GHz, **`68 Mbps`** Pi 4, **`109 Mbps`** Pi 5 | LSF CRC-16 can still false-match at very low SNR |
| **Ham — `DMR` `BPTC(196,96)` SISO TPC** | Sim | **`+2.8–3.2 dB`** AWGN (`2.0` vs `4.8–5.2 dB` hard at 10% payload err) | 8 half-iterations of tiny `(15,11)×(13,9)` soft Hamming | **100% of wrong decodes pass component parity**; needs burst sync + outer gate |
| **Ham — `FT8/FT4` `LDPC(174,91)` BP+OSD** | Exact + Sim + Model | Huge **`+0.5–1.5 dB`** vs `ft8_lib` (no OSD); vs `WSJT-X` deep, real win is **speed** (`20×–100×` faster) | BP **`12.6 µs`**, OSD-2 **`107 µs`**; Order-4 is `23×` Order-3 (avoid as skimmer default) | Phase-loss shifts 8-FSK converse **`~2.8 dB`**; CRC-14 folding eats CRC independence (`11,503/16,384` covered at Order-3) |
| **Ham — HF `VARA` Killer (`Mercury`/`FreeDATA`)** | Exact + Sim | QRN noise-variance estimator cuts 2-round fail **`414 → 63 / 1,024`**; `(128,64)` control: `eBCH` OSD-3 **`2.05 dB`**, CCSDS BP+OSD-3 **`2.09 dB`**, `K=9` WAVA **`2.14 dB`** (PPV `1.71 dB`) | `K=9` WAVA **`4.16 µs`** AVX-512 / **`18.3 µs`** Pi 5 / **`29.4 µs`** Pi 4; binary QC-LDPC wins over `GF(64)` (`0.02–0.16 dB` QAM diff) | At `-14 dB` in 2.3 kHz, capacity is `130 bit/s` (`>= 1.12 s` airtime per 64-bit control frame) |
| **Ham — `Direwolf` `IL2P` 15B Header OSD** | Sim | **`+2.3–2.5 dB`** (`3.4–3.6 dB` vs `5.93 dB` hard at 10% WER) | Microsecond bit-level OSD | `fcr=0` vs `fcr=1` changes `A_4` (`2,360` vs `320`) — must pin exact wire vector |
| **Ham — `CCSDS` `RS(255,223)` + `K=7` / TC-LDPC** | Exact + HW + Sim | TC `LDPC(128,64)` BP+OSD-3 **`>1.0 dB`** over flooding BP; `BCH(63,56)` soft-ML **`+1.62 dB`** (`4.90` vs `6.52 dB`) | `RS(255,223)`: **`225.9 ns`** 1W (**`148×`** vs `libZXing`), **`106.7 ns/W`** batch-64 | Blind 32-erasure RS caused `138/1,536` silent wrong frames; re-encode Viterbi scoring rejected all |
| **Optical — Soft QR (`2M`/`1H`/`2H`) + OpenCV Replay** | Exact + HW + Sim | Ver 2-M blur **`+0.72 dB`**; glare area **`10.7% → 23.5%` (`2.2×`)**; Ver 1-H Binary OSD **`+4.31 dB`** (`3.55` vs `7.86 dB`); Ver 2-H KV **`68.0%` vs `45.7%`**; `960`-scan OpenCV holdout **`+151..+231`** gated rescues | Full 64-trial soft QR `RS(44,28)` **`1.35 µs`** (**`4.1×` faster than `libZXing` hard `5.56 µs`!**); Ver 1-H OSD **`5.49 µs`** | **3 wrong decodes** passed QR syntax + 1,000:1 margin -> absolute evidence gate mandatory |
| **Optical — `S=1 B` SIMD Cyclic RS (`libcimbar` `RS(155,125)`)** | HW-Measured (Zen 5) | Backward-compat 4-color bit-erasure glare **`19.25%`** (`15.57%` with 48 check reserve) vs `5.5%` byte hybrid | **`192.4 ns`** 1W (**`115×`** `libZXing`, **`144×`** `quirc`); **`42.5 ns/W`** batch-64 (**`522×`** `libZXing`, `3.65 GB/s`); full 64-trial soft **`3.93 µs`** (**`5.6×`** faster than `libZXing` hard!) | `GF(929)` PDF417 deferred/killed; `quirc` Ver 10-L indexing bug flagged |
| **Wireless — `POCSAG` `eBCH(32,21)` (`multimon-ng`)** | Exact + Sim | **`+1.97 dB`** coherent / **`~1.46 dB`** noncoherent exact ML vs 2-err hard | Reduced syndrome trellis (`14,972` branches; NOT 2,048-pt FWHT!) | Chase-5 covers `100%` of syndromes; hard 2-err has `41.38%` 4-err miscorrection |
| **Wireless — `BLE Coded PHY` (`S=2/S=8`, `K=4`, `CRC-24`)** | Exact + Sim | **`+2.07 dB`** soft vs hard Viterbi + **`+1.02–1.37 dB`** CRC List-Viterbi (`L=8..32`); GFSK cross-checked | Adaptive serial list (`L=1` fast path; ~16 branches/bit) | Concatenated `d_min,out=20` at 128b PDU drops to **`16`** at 2,080b PDU |
| **Wireless — `ADS-B Mode S` (`dump1090`/`readsb`)** | Exact + Sim | `1.51 dB` raw -> **`0.27–1.13 dB`** under stringent integrity gate; FRUIT burst erasure rescue | `<= 1,470` masks at `p=14` (`< 1 µs` target) | Proved **`d_min = 6`** (`A_6=224`, corrects Carbon's `d_min=5`); keep multi-bit repairs behind strict $`H_0`$+posterior gate |
| **RFID/NFC — `EPC Gen2` FM0/Miller & `ISO 14443-A`** | Exact + Sim | FM0 MLSE **`+3.54 dB`**, Miller **`+1.16 dB`**; posterior-gated FM0 List-16 **`+1.55 dB`** (`10^-6`) / **`+0.60 dB`** (`10^-10`); ISO 14443-A **`d_min = 6`** (`+2.08–2.61 dB`) | FM0 2-state / Miller 4-state trellis (`~200 ns` target) | Forward-link power often limits monostatic UHF; 2-read combining does NOT square CRC `P_FA`; `CRC-5` & `CRC-8` KILLED |
| **Patents — `GRAND`/`ORBGRAND` & `Polar`/`PAC`** | Screening + Sim | `(128,64)` OSD-2: `eBCH` **`1.54/2.71 dB`**, `TC-LDPC` **`1.56/2.72 dB`** vs `PAC` **`1.57/2.70 dB`** | Zero patent license drag on historical classics | **`GRAND`/`ORBGRAND` = RED (Exclude)**; **`Polar`/`PAC` = YELLOW/RED (Defer)**; Apache-2.0 recommended |

---

## 1. Flagship Deep Dive: Ham Radio, Weak-Signal HF/VHF/EME, Digital Voice, Open-Source `VARA HF` Killer & AMSAT/CubeSat

Amateur radio is **the single best natural community and technical proving ground for `catid/bobcat`**: operators actively run software-defined receivers on x86 desktops and Raspberry Pi 4/5 ARMv8 SBCs, care intensely about every `0.5 dB` of weak-signal sensitivity, run open-source C/C++/Fortran stacks (`WSJT-X`, `ft8_lib`, `libm17`, `codec2`/`FreeDV`, `Direwolf`, `Project Mercury`, `FreeDATA`, `ARDOP`, `gr-satellites`), and have an acute, unmet need for **patent-free** high-performance FEC (especially to break proprietary `VARA HF`'s dominance on Winlink HF).

### 1.1 Weak-Signal HF/VHF/EME (`WSJT-X`, `JS8Call`, `kgoba/ft8_lib`)

#### Exact Codes & Open-Source Status
- **FT8 / FT4:** Binary `LDPC(174, 91)` (`77`-bit message + `14`-bit CRC, `83` LDPC parity bits, rate `0.523`). `WSJT-X` runs scalar Fortran BP (`bpdecode174_91.f90`) followed by scalar OSD (`osd174_91.f90`, depths 1–4 + AP passes). Lightweight C libraries like `kgoba/ft8_lib` implement min-sum BP **without OSD**, leaving substantial weak-signal margin on the table.
- **MSK144:** `LDPC(128, 80)` (`72` msg + `8` CRC, `48` parity) and shorthand `LDPC(32, 16)`.
- **FST4 / FST4W:** `LDPC(240, 101)` (`77` msg + `24` CRC) and `LDPC(240, 74)` (`50` msg + `24` CRC), 4-GFSK.
- **JT65:** `RS(63, 12)` over `GF(64)` with Koetter–Vardy soft list decoding (`kvasd` / Franke–Taylor).
- **Q65 / QRA64:** Non-binary Q-ary Repeat-Accumulate over `GF(64)` (65-tone FSK for VHF/UHF/EME Doppler & fast fading).

#### 1.1.1 SIMD Layered Min-Sum BP + Bit-Sliced GFNI OSD Architecture & Cycle Budgets [Exact + Model]
- **L1D-Resident Bit-RREF:** For `LDPC(174, 91)`, the `91 × 174` generator matrix occupies only `91 × 3 × 8 B = 2,184 B` (`< 2.2 KiB` — fits completely inside L1D!). Using packed 64-bit / 256-bit SIMD row XORs, systematic MRB reduction executes in `< 2–5 µs`.
- **Order-0..4 TEP Candidate Explosion [Exact]:**
  - Standard `k = 91`: Order-1 = `91`, Order-2 = `4,095`, Order-3 = `121,485` (cumulative `125,672`), Order-4 = `2,672,670` (cumulative `2,798,342`).
  - CRC-folded `k_eff = 77`: Order-1 = `77`, Order-2 = `2,926` (cumulative `3,004`, **`-28.3%`**), Order-3 = `73,150` (cumulative `76,154`, **`-39.4%`**), Order-4 = `1,353,275` (cumulative `1,429,429`, **`-48.9%`**).
- **Wide-Vector Utilization Caveat [Model]:** Astra explicitly analyzed lane-occupancy in wide OSD sweeps (`Exec #121`, `#136`): early-termination/pruning and small parity widths (`83` bits = `2× uint64_t`) leave parts of 512-bit ZMM vectors underutilized unless **TEPs are scored in lockstep batches of 16/32/64** via Gray-code incremental XOR on the `83`-bit parity vector + 16-bit signed LLR discrepancy accumulation.
- **Modeled Cycle & Latency Budgets (`Exec #136`, `#169`) [Model]:**
  - **FT8 `LDPC(174,91)`:** Vectorized BP ≈ **`12.57 µs`** (`7.2 Mbps`), BP + 10% OSD-2 trigger rate ≈ **`3.9 Mbps`**, full OSD-2 ≈ **`107.5 µs`**.
  - **AVX-512 (`3.2 GHz`) OSD-2 / OSD-3 Budgets (`Exec #169`):**
    - `(128, 64)`: OSD-2 **`6.3 µs`**, OSD-3 **`99.1 µs`**.
    - `(128, 90)` (MSK144-class): OSD-2 **`8.4 µs`**, OSD-3 **`145.4 µs`**.
    - `(240, 101)` (FST4): OSD-2 **`19.7 µs`**, OSD-3 **`563.8 µs`**.
    - `(240, 74)` (FST4W): OSD-2 **`14.1 µs`**, OSD-3 **`313.8 µs`**.
    - `(256, 128)`: OSD-2 **`24.8 µs`**, OSD-3 **`895.8 µs`**.
  - **Order-4 Verdict:** Even with optimistic SIMD instruction costs, **full Order-4 OSD requires `~23×` the work of Order-3** on a Raspberry Pi NEON layout (`~39.7M` cycles on `k=91` / `24.6M` on `k=77` for `16`-byte NEON vs `1.71M` / `1.24M` for Order-3). **Full Order-4 is a poor default for crowded 20m skimmers** — use **BP → BP-ordered OSD-2 → pruned OSD-3**, reserving pruned Order-4 strictly for top-SNR residual candidates or single-signal EME/DX slots.

#### 1.1.2 The CRC-14 Folding Hypothesis: Breakthrough or False-Decode Trap? [Exact + Sim]
In FT8, the `14`-bit CRC is a linear `GF(2)` check on the `77` message bits. Folding those 14 linear equations directly into the LDPC parity-check matrix creates an effective `(174, 77)` linear code (`k_eff = 77`, `97` checks):
- **The Good (List Coverage):** Tested with both independent BPSK and **correlated bit LLRs from ideal 8-FSK (FT8) and 4-FSK (FT4) tone detectors** (`Exec #187–#188`), folding `k=91 → 77` genuinely reduces the probability that the transmitted codeword has `> d` errors inside the `k_eff` MRB positions (cutting both Order-3 work by `39.4%` and Order-4 work by `48.9%`).
- **The Critical False-Alarm Pitfall [Exact, `Exec #28–#29`, `#190`]:**
  - Even on standard `k = 91` OSD with original systematic coordinates, **Order-3 patterns cover `11,503` of the `16,384` possible CRC-14 syndromes (`70.2%`)**, Order-4 covers **`16,383 / 16,384` (`99.994%`)**, and Order-5 covers all `16,384`!
  - Treating `125,672` Order-3 trials as independent CRC-14 checks fails catastrophically: `1 - (1 - 2^{-14})^{125672} = 99.95%`!
  - If you fold CRC-14 into the MRB (`k_eff = 77`), **every single candidate satisfies CRC-14 by construction**, completely consuming the CRC as an independent error detector!
  - **Tested Posterior Gate (`Exec #190`):** On a small code permitting exact full-codebook posterior summation, a **`99:1` winner-to-runner-up likelihood margin still accepted `414 / 32,768` (`1.26%`) noise-only trials**! Adding an explicit **no-signal ($`H_0`$) likelihood hypothesis** cut noise-only false accepts to **`0 / 32,768`**, at a measurable cost in weak-signal miss rate!
- **Engineering Verdict:** CRC-14 folding is **viable ONLY as an accelerated candidate generator paired with a mandatory calibrated $`H_0`$ + absolute LLR-evidence gate + protocol/callsign syntax check** — NEVER as an ungated replacement for post-decode CRC verification!

#### 1.1.3 Honest FT8 Sensitivity Reality Check: Speed vs Deeper dB [Exact + Sim]
- **Phase-Coherence Dominates Beyond OSD-3 (`Exec #101`):** On an idealized FT8 8-FSK tone channel, knowing carrier phase coherently versus losing phase independently each symbol shifts the 10% frame-error converse by **`~2.8 dB`**.
- **Honest Verdict:**
  - Against **`kgoba/ft8_lib`** (which runs min-sum BP only, zero OSD): adding Bobcat's SIMD BP + Order-2/3 OSD genuinely buys **`+0.5 to +1.5 dB`** of real sensitivity on Raspberry Pi / embedded / WebSDR receivers!
  - Against **`WSJT-X` Deep Mode** (which already runs BP + Order-3/4 OSD + AP passes): Bobcat will **NOT** magically add `+1.0 dB` on an isolated AWGN signal (the code is already within tenths of a dB of ML!). Instead, Bobcat delivers **`20×–100×` faster decoding**, allowing Raspberry Pi 4/5, `KiwiSDR`, `OpenWebRX`, and busy contest stations on crowded 20m bands to run **full deep OSD + more iterative signal-subtraction passes** inside the tight `15 s` FT8 / `7.5 s` FT4 slot deadline (which *does* yield more real-world crowded-band decodes!).

#### 1.1.4 `JT65` (`RS(63,12)`) & `Q65` (`GF(64)` QRA64) [Exact + Sim]
- **`JT65` Tone-Model KV Check (`Exec #149`):** On a 64-FSK tone model, hard `RS(63,12)` needed **`7.53 dB`** per data symbol for 10% BLER, whereas the Koetter–Vardy algebraic list-inclusion condition reached 90% coverage at **`5.44–6.00 dB`** depending on interpolation multiplicity workload (**`+1.53 to +2.09 dB`** list guarantee — matching why K1JT's `kvasd`/Franke–Taylor decoder is famous, NOT an extra dB over `WSJT-X`'s existing soft decoder).
- **Verified `GF(64)` Split-Product SIMD Matrices (`Exec #120–#121`):** Astra verified exact `GF(64)` split-product affine maps (`0x41c2840810200000` / `0x8183061c2840000`) across **all `4,096` input pairs**, enabling branchless `GFNI`/`vpshufb`/`NEON vtbl` acceleration for both `JT65` KV interpolation and **`Q65`'s `64`-point Fast Walsh–Hadamard Transform (`FWHT`)** non-binary check nodes (`O(q log q)` vs `O(q^2)`).
- **Adoption Reality:** `JT65` is largely superseded by `FT8` on HF and **`Q65`** on VHF/UHF/EME. Prioritize **`Q65` `GF(64)` FWHT non-binary BP** over building a heavy `JT65`-only KV engine.

---

### 1.2 Digital Voice (`M17`, `FreeDV`/`codec2`/`RADE`, `DMR`, `P25`, `D-STAR`)

#### 1.2.1 `M17` Exact Branchless SIMD Soft-ML `Golay(24,12)` (`0xC75`) [Exact + Sim + Model]
- **Verified Code Spectrum (`Exec #23`, `#190`):** Extended Golay `(24, 12)` with `M17` generator `0xC75` has exact weight enumerator `A_0=1, A_8=759, A_12=2576, A_16=759, A_24=1` (`d_min = 8`, `4,096` codewords).
- **Verified Soft-ML Sensitivity Gain (`Exec #23–#26`):**
  - Hard 3-error bounded-distance decoding reaches 10% / 1% / 0.1% WER at **`3.03 dB` / `5.00 dB` / `6.27 dB`** (Golay-23) and `3.18 / 5.10 dB` (Golay-24).
  - Exhaustive **Exact Soft-ML** hits 10% / 1% / 0.1% WER at **`1.31 dB` / `3.12 dB` / `4.26 dB`** — a clean **`+1.9–2.0 dB` gain** over hard 3-error decoding!
  - Chase-II landed within `~0.1 dB` of ML (`1.40 / 3.22 / 4.35 dB`), making exact ML strictly superior since exact ML is faster and branchless!
- **Concrete Verified `0xC75` Hexacode Bit Permutation (`Exec #191–#193`) [Exact]:**
  Astra explicitly derived and verified a `6 × 4` bit permutation for M17's exact `0xC75` generator:
  ```text
  Columns (6 blocks of 4 bit indices into the 24-bit 0xC75 codeword):
  [2, 3, 1, 0], [6, 18, 4, 15], [12, 13, 19, 9],
  [11, 10, 16, 21], [7, 22, 20, 8], [5, 14, 23, 17]
  ```
  All **`4,096 / 4,096`** codewords satisfy the mapped Hexacode/Turyn parity constraints, and the resulting exact decoder matched exhaustive 4,096-word search on **`1,024 / 1,024`** random integer LLR vectors!
- **Modeled Exact Soft-ML Latency (`Exec #193`) [Model]:**
  - **Turyn 3-Block Decomposition:** **`19.9 ns`** (`AVX-512` @ 3.2 GHz), **`39.8 ns`** (`AVX2` @ 3.2 GHz), **`106.2 ns`** (Raspberry Pi 5 NEON @ 2.4 GHz), **`170.0 ns`** (Raspberry Pi 4 NEON @ 1.5 GHz).
  - **Hexacode 64-Coset Decoder:** **`70.0 ns`** (`AVX-512`), **`108.8 ns`** (`AVX2`), **`248.3 ns`** (Pi 5), **`397.3 ns`** (Pi 4).
  - Both are **100% branchless, zero-allocation**, and trivially drop into `M17-Project/libm17`, `P25`, and CubeSat `AX100`/`CSP`!

#### 1.2.2 `M17` `K=5` Soft-Viterbi & Link-Setup List-Viterbi (`libm17`) [Sim + Model]
- **4-Bit Quantization Verification (`Exec #181–#186`):** All `16` states of `M17`'s `K=5` code (`G1=1+D^3+D^4`, `G2=1+D+D^2+D^4`) fit inside **ONE 128-bit SIMD register** (`16 × int8_t`). In `3,072` frames at `4.0 dB`:
  - Floating-point soft Viterbi: `206` failures.
  - **4-bit quantized reliability magnitudes:** **`214` failures** (within `~0.05–0.08 dB` of float!).
  - Hard-sliced Viterbi: `2,144` failures (`+2.4–2.5 dB` loss!).
- **Throughput (`Exec #193`, `#195`) [Model]:** At `22 cycles/bit` (`K=3/5/7` on AVX-512; `K=5` on AVX2 & NEON), one core sustains **`145 Mbps`** @ 3.2 GHz, **`109 Mbps`** on Pi 5, and **`68 Mbps`** on Pi 4!
- **M17 Link Setup Frame (LSF) CRC-16 List-Viterbi (`Exec #104–#106`) [Sim]:** M17 LSF carries a `16`-bit CRC. At `3.75 dB` (binary AWGN, `8,192` frames):
  - Single-path Soft-Viterbi: `855` failures (`3.77 dB` at 10% FER, `4.87 dB` at 1% FER).
  - **8-Path List-Viterbi:** **`52` failures** (`2.82 dB` at 10% FER, `3.63 dB` at 1% FER — **`+0.95 to +1.24 dB` free OTA gain**!).
  - **Caveat:** A wrong CRC-16-valid candidate appeared at `3.15 dB` (`1 / 8,192`), confirming LSF list decoding needs a calibrated posterior margin check at very low SNR.

#### 1.2.3 `FreeDV` / `codec2` (`drowe67/codec2`, `drowe67/radae`) [Exact + Sim]
Astra directly inspected the installed `codec2 1.2.0` binary/matrices (`Exec #5`, `#91`, `#96`, `#164`, `#169`):
- **Verified Installed Matrices & Minimum-Weight Limits (`Exec #91`, `#164`):**
  - `HRA_56_56` `(112, 56)` contains an explicit **weight-4 codeword** (`[34, 103, 104, 111]`), and `HRA_112_112` `(224, 112)` contains **3 weight-5 codewords** (verified by re-encoding!). That directly explains both their error floor and why OSD rescues BP trapping sets while still hitting ML distance limits.
  - Note matrix correction vs prompt assumptions: the installed `codec2 1.2.0` 504-bit code carries **`396` info bits** (`(504, 396)`), while its data codes are `(256, 128)` and `(512, 256)` (distinct from CCSDS matrices of the same lengths!).
- **Graph-Dependent Fixed-Point Min-Sum Scaling (`Exec #96`):** One universal min-sum scale factor is **wrong**: at `2.5 dB` on `HRA_112_112` (`3,072` trials), a **`7/8` scale** matched floating-point BP (`218` failures), whereas **`3/4` degraded to `360` failures**! Conversely, CCSDS graphs preferred `3/4`. Bobcat's SIMD layered min-sum engine must carry a **per-code scale/offset descriptor**.
- **Empirical Block-Length Cutoff for OSD (`Exec #169`):** On `codec2` `(256, 128)` at `2.0 dB`, Order-2 OSD cut failures from `369 → 122 / 3,072` (`-67%`). On `(512, 256)`, Order-2 cut failures only from `92 → 77 / 1,536` at massive candidate cost (`32,897` vs `8,257`). **Practical OSD ceiling is `k <= 128` (`n <= 256`).**
- **`RADE` Context:** `drowe67/radae` (neural Radio AutoEncoder) bypasses classical FEC for voice speech. Bobcat's highest-impact `FreeDV` integration is therefore **FreeDV DATA modes (`DATAC0/1/3/4/13`), control/sync headers, and legacy `700D/700E`**, NOT trying to bolt FEC back onto `RADE` voice frames!

#### 1.2.4 `DMR` `BPTC(196,96)` SISO Turbo Product Decoding & `P25` NID [Exact + Sim]
- **Hidden Gem (`DMR` `BPTC(196,96)`, `Exec #8–#22`, `#176–#178`):** `BPTC(196,96)` is a `15 × 13` product of `Hamming(15,11)` and `Hamming(13,9)` (excluding 1 reserved bit). Most open-source decoders (`dsd-fme`, `MMDVM`) run hard-decision row/column decoding.
  - **Verified AWGN Gain:** Iterative **Pyndiah (1998, patent-free!) SISO Turbo Product Decoding** (exact soft-MAP over all `2,048` row / `512` col codewords or fast Chase-Pyndiah) hits 10% payload error at **`1.96–2.01 dB`** vs **`4.81–5.17 dB`** for two hard-decoding schedules (**`+2.8 to +3.2 dB`!**), and 1% payload error at **`3.09 dB`** vs **`6.01–6.40 dB`** (**`+2.9 to +3.3 dB`!**).
  - **4-Level FSK & Correlated Fading Stress (`Exec #17–#22`):** Gain remains large but channel-dependent (`4.33 dB` vs `8.04–8.50 dB` on 4-level discriminator test; `6.71 dB` vs `12.46–13.18 dB` under fading stress!).
  - **CRITICAL FALSE-ACCEPT AUDIT (`Exec #176–#178`):** At `3.0 dB` (`8,192` frames), **all `91` wrong soft-decoded payloads satisfied EVERY row and column Hamming check**! Under pure noise (`16,384` trials), hard single-pass accepted `1`, iterated hard accepted `1,031` (`6.3%`), and soft SISO converged to a valid product word **`5,340` times (`32.6%`)**! **Mandatory Rule:** Never trust component parity checks alone — gate DMR soft-BPTC behind burst sync + DMR outer CRC/Color-Code/evidence threshold!
- **`P25` NID `BCH(63, 16)` (`Exec #153`) [Exact]:** Exhaustively enumerated all `65,536` codewords of generator `0xCD930BDD3B2B`: verified exact **`d_min = 23`**! Soft-ML hits 10% / 1% WER at **`0.62 dB` / `2.14 dB`** (huge gain over hard `11`-error decoding, requiring an acceptance gate after frame sync).

---

### 1.3 HF Data & Packet Radio — The Open-Source `VARA HF` Killer (`Rhizomatica/mercury`, `DJ2LS/FreeDATA`, `ARDOP`, `Direwolf`)

`VARA HF` (proprietary, paid, Windows-only) dominates Winlink HF because legacy open-source modes (`ARDOP`, `Direwolf` `AX.25`/`FX.25`/`IL2P`) use hard-decision Reed–Solomon without soft IR-HARQ or impulse-noise resilience. Modern open-source contenders — **`Rhizomatica/mercury`** (GPL-3.0, VARA-compatible TCP TNC API, FreeDV OFDM + ARQ carousel) and **`DJ2LS/FreeDATA`** — urgently need a **100% patent-free, Watterson-channel-hardened FEC core**.

#### 1.3.1 Exact Matched HF Fading & QRN Impulse Channel Results (`Exec #107–#119`) [Sim]
Astra benchmarked matched `112`-info-bit / `224`-channel-bit frames (installed `HRA_112_112` LDPC vs shortened RS) across AWGN, Watterson 2-ray poor/moderate/slow fading, and QRN atmospheric static crashes:
1. **Hard RS vs Soft LDPC Gap (`Exec #108–#109`):** In AWGN, hard RS needs `5.57 dB` vs `2.34 dB` for soft LDPC (**`+3.23 dB`**); in 2-ray HF fading, the gap explodes to **`+6.7–7.6 dB`** (`14.20–15.07 dB` hard RS vs `7.49 dB` soft LDPC at matched BLER!).
2. **#1 Practical HF Lever — Per-Symbol QRN Impulse-Noise LLR Estimator (`Exec #114–#119`):**
   - Atmospheric QRN impulse crashes inject huge-amplitude outliers into OFDM symbols. Feeding unclipped/unweighted LLRs poisons LDPC belief propagation!
   - In a severe impulse model at `3.0 dB` (`1,024` frames, 2 HARQ rounds), uniform-variance LLRs left **`414 / 1,024` (`40.4%`)** unrecovered. Adding a **per-symbol noise-variance / impulse estimator** slashed failures to **`63 / 1,024` (`6.2%`)**!
   - Even under a subtle **`3×` noise-variance burst** (where the estimator missed/falsely flagged `273 / 12,288` symbol intervals), it still reduced 2-round failures from `64 → 47 / 768` (almost matching genie knowledge at `45 / 768`!).
   - **Actionable Design Rule:** `bobcat_soft` MUST provide a **QRN-hardened robust LLR preprocessor** (Huber/Student-t / per-OFDM-symbol variance estimation + erasure clamping) as a first-class HF primitive!
3. **IR-HARQ Retransmission Policy on 2-Ray HF Fading (`Exec #111–#113`):**
   - Sending *only* new parity on round 2 roughly tied simple Chase repetition of round 1 (`130` vs `131` fails at 2 dB; `74` vs `74` at 3 dB), because deep selective fades erase systematic bits on round 1!
   - **Repeating systematic bits + fresh parity** decisively won across 2-ray and slow-fading tests (`91` fails at 2 dB, `57` at 3 dB; down to `10` / `4` with full combining!).
4. **Why Binary Rate-Compatible QC-LDPC Beats Non-Binary `GF(16)/GF(64)` LDPC for `bobcat` v1 (`Exec #137–#138`):**
   - For Gray-mapped `64-QAM` at rate `3/4`, Astra measured the exact capacity/BICM gap between full symbol-level metrics and ideal binary bit-interleaved metrics: only **`0.02 dB`** in AWGN (`9.288` vs `9.292 dB` for 16-QAM; `~0.02 dB` for 64-QAM) and **`0.16 dB`** in independent Rayleigh fading (`17.13` vs `17.29 dB`)!
   - Because `GF(64)` BP costs `~10×–30×` more CPU than quantized binary layered min-sum, **binary rate-compatible protograph / Raptor-like QC-LDPC (AR4JA / public-domain Type-II IR-HARQ)** is the overwhelming engineering winner for HF OFDM data rungs (`k = 128..2048`, rates `1/6` to `7/8`)!

#### 1.3.2 Ultra-Short HF Control / ARQ ACK Shortlist (`(128, 64)` & `(64, 24)`) [Exact + Sim + Model]
Every HF ARQ modem lives or dies by **ultra-reliable, short control / ACK / link-setup frames** (`k = 24..64`, `n = 64..128`):
- **Exact Finite-Blocklength Benchmark (`(128, 64)`, 1% FER, `Exec #57, #67, #144, #173`):**
  - Exact PPV Metaconverse lower bound: **`1.71 dB`** (`[1.705, 1.716] dB`).
  - Exact RCU random-coding achievability upper bound: **`2.57 dB`** (`[2.566, 2.577] dB`).
  - **`eBCH(128, 64)` + Order-3 OSD (100% patent-free):** **`2.05 dB`** (`0.34 dB` from converse; `99.1 µs` AVX-512).
  - **CCSDS `LDPC(128, 64)` BP + Order-3 OSD (public domain):** **`2.09 dB`** (statistically indistinguishable from `eBCH`!).
  - **`K=9` 4-Pass Tail-Biting Convolutional WAVA (`256` states, 100% patent-free):** **`2.14 dB`** (`1.18 dB` at 10% FER; **bounded deterministic runtime: `4.16 µs` AVX-512, `7.36 µs` AVX2, `18.3 µs` Pi 5, `29.4 µs` Pi 4!**).
  - **`K=7` Tail-Biting ML:** **`2.61 dB`** (`2.69 dB` 4-pass).
  - **Ultra-short `(64, 24)` control pings (`Exec #142`):** `eBCH(64, 24)` + Order-3 OSD reaches **exact ML** at 1% FER (`~2.4–2.6 dB` vs PPV converse `1.815 dB`, RCU `3.511 dB` — every simulated failure had a better-metric competing codeword!).
- **HF Airtime Reality Check (`Exec #126`):** At `-14 dB` SNR in a `2.3 kHz` SSB passband, ideal Shannon AWGN capacity is only **`~130 bit/s`**. A `64`-bit control block requires at least **`1.12 seconds`** of raw signal energy at its 1% operating point *before* pilot overhead, timing acquisition, or fading loss. Any realistic open HF modem must budget 1.5–2.5 s for `-14 dB` link pings!
- **Recommended Patent-Free `VARA HF`-Killing Stack (`Project Mercury` / `FreeDATA` / `ARDOP-NG`):**
  1. **Control / ARQ ACK Tier (`k = 24..64`):** `K=9` 4-pass WAVA (bounded µs latency on Pi 4!) OR `eBCH(128,64)` + BP/OSD-2..3 (`2.05–2.14 dB`, zero Polar/PAC patents!).
  2. **Data Tier (`k = 128..2048`, rates `1/4..7/8`):** Binary Rate-Compatible QC-LDPC with **systematic-repeat + incremental parity IR-HARQ** + **QRN per-symbol variance LLR estimator**.
  3. **Optional Outer Packet-Erasure Layer (`Exec #155`):** For multi-frame file transfers (Winlink email), **`catid/serval`'s 6-byte short absolute header** (not the smaller relative header, which requires an authenticated enclosing transport) provides a zero-overhead causal sliding-window outer HARQ layer across deep 5–10 s ionospheric QSB fades!
  4. **Packet Radio Backward-Compatible Upgrade (`wb2osz/direwolf` `FX.25` & `IL2P`):**
     - `IL2P`'s **15-byte RS header** (`Exec #159`) is a phenomenal target for bit-level OSD: **`3.40–3.61 dB`** vs **`5.93 dB`** hard at 10% WER (**`+2.3–2.5 dB` free OTA gain**!). *Implementation warning:* `fcr=0` vs `fcr=1` shifts `A_4` from `2,360` to `320` — pin exact IL2P conformance vectors!
     - For `FX.25` / `IL2P` payload `RS(255,223)`/`(255,239)` over `0x11D`, direct ranked erasures buy only `~0.1 dB` in AWGN (`Exec #131`) unless paired with **QRN impulse erasure flagging** (where burst erasure marking shines!) and **byte interleaving** (warning: fixed-delay echo-tuned interleaving fails when echo delay shifts by even `0.2 ms`!).

---

### 1.4 AMSAT / Amateur CubeSat (`daniestevez/gr-satellites`, `CCSDS`, `quiet/libfec`)

1. **Modern Drop-In Replacement for 20-Year-Old `quiet/libfec`:**
   - **CCSDS `RS(255, 223)` (`0x187`, `fcr=112`, dual-basis, `I=1..5`):** Using Astra's verified `VGF2P8AFFINEQB` composed dual-basis isomorphism (`CCSDS dual -> AES`: `0xf7fbd03d910e678e`, `AES -> CCSDS dual`: `0x5123cccfe1bb45a0`, passed all `65,536` pairs!), Zen 5 decodes single codewords in **`225.9 ns`** (**`148×` faster than `libZXing`**, **`128×` faster than `quirc`**) and 64-lane batches in **`106.7 ns/word`** (`6.83 µs` for 64 codewords, `2.39 GB/s` coded!).
   - **`K=7` (`171, 133` octal) Soft-Viterbi:** `22 cyc/bit` AVX-512 (`145 Mbps` @ 3.2 GHz), `32 cyc/bit` AVX2 (`100 Mbps`), `52 cyc/bit` NEON (`28.8 Mbps` Pi 4, `46.2 Mbps` Pi 5).
2. **FREE dB Gain on Existing CCSDS Concatenated Satellites — WITH Mandatory Hazard Guard (`Exec #68–#87`) [Sim]:**
   - **Why Naive Soft-Viterbi → Erasure-RS Is Tricky:** One wrong Viterbi path makes an entire burst of bytes look equally unreliable, and exact bitwise BCJR did **not** consistently beat max-log byte ranking (`Exec #75`).
   - **List-Viterbi + Ranked-Erasure Rescue:** At `2.2 dB` (`1,536` frames), hard RS failed on **`101`** frames; ranked erasure lists contained the true codeword in all but **`25`**, and **32-path whole-Viterbi lists** (preserving burst structure!) dropped misses to **`21 / 1,536`** (approx. **`+0.3 to +0.7 dB`** realistic OTA gain depending on interleaving `I=1..5`).
   - **THE RECEPTION HAZARD (`Exec #83`, `#87`):** At `2.0 dB`, stopping at `16` erasures gave `172` clean erasures and **`0` wrong frames** (`P_misc(16) = 1.23e-5`), whereas blindly extending to `32` erasures gave **`138` silent wrong frames** (`0` erasures)! **Verified Fix:** Re-encoding each candidate RS codeword through the `K=7` encoder and scoring its soft Euclidean likelihood against the best Viterbi path rejected **`100%`** of wrong outputs in the `1,536`-frame validation run!
3. **CCSDS Short TC / CubeSat LDPC `(128, 64)` & `(256, 128)` (`Exec #32–#53`) [Exact + Sim]:**
   - Reconstructed exact CCSDS parity matrices (`Exec #32`, first generator rows verified!).
   - On **`CCSDS (128, 64)`**, plain flooding BP leaves **`> 1.0 dB`** on the table (1.0–1.5 dB gap to ML due to short-cycle trapping sets!); adding Bobcat's **BP + OSD-2/3** hits **`2.09 dB`** at 1% FER (within `0.38 dB` of PPV converse!).
   - On **`CCSDS (256, 128)`**, channel-ordered OSD-2 weakens (`172 / 1,536` misses at 2.0 dB), but **BP-reliability-ordered OSD-2** recovers most of the gap (`30 / 768` misses at 2.0 dB) without paying for `349,633` Order-3 candidates!
4. **CCSDS Telecommand `BCH(63, 56)` (`Exec #122–#124`) [Exact + Sim]:**
   - Exact 16-coset soft-ML hits 1% WER at **`4.90 dB`** vs **`6.52 dB`** hard 1-error correction (**`+1.62 dB`** free OTA gain!). Must be paired with an explicit acceptance/rejection threshold since nearest-codeword ML always outputs a codeword.

---

### 1.5 Ham Radio Ranked Impact Matrix & Honest Kill List

| Rank | Opportunity | OTA Compat | Verified dB Gain | Speed / Pi 4 Budget | Target OSS Repos | Verdict |
| :---: | :--- | :---: | :--- | :--- | :--- | :--- |
| **1** | **HF `VARA` Killer FEC Core** (Binary RC-QC-LDPC IR-HARQ + QRN LLR estimator + `K=9` WAVA / `eBCH(128,64)` control) | Next-Gen HF | **`+3.2 dB`** AWGN, **`+6.7–7.6 dB`** fading vs RS; QRN cuts fail **`414→63`** | `< 30 µs` control, real-time Pi 4 | `Rhizomatica/mercury`, `DJ2LS/FreeDATA`, `ARDOP-NG` | **BUILD (Flagship Track C)** |
| **2** | **`M17` / `AX100` Exact Soft-ML `Golay(24,12)` + `K=5` Soft/List-Viterbi** | 100% OTA | **`+1.9–2.0 dB`** Golay; **`+0.95–1.24 dB`** LSF List-8 | `19.9 ns` AVX-512 / `170 ns` Pi 4; `68 Mbps` Pi 4 Viterbi | `M17-Project/libm17`, `gr-satellites` | **BUILD (Phase 1)** |
| **3** | **CCSDS `RS(255,223)` + `K=7` Viterbi + TC-LDPC `(128,64)/(256,128)` BP+OSD** | 100% OTA | **`>1.0 dB`** TC-LDPC; **`+1.62 dB`** `BCH(63,56)`; **`+0.3–0.7 dB`** guarded RS+Viterbi | `226 ns` 1W / `107 ns` batch (`148×` vs `libZXing`) | `daniestevez/gr-satellites`, replaces `libfec` | **BUILD (Phase 1–2)** |
| **4** | **`FT8/FT4/MSK144/FST4` SIMD BP + OSD-2/3** | 100% OTA | **`+0.5–1.5 dB`** vs `ft8_lib`; `20×–100×` faster vs `WSJT-X` Fortran | BP `12.6 µs`, OSD-2 `107 µs` | `kgoba/ft8_lib`, `WSJT-X`, `JS8Call`, `OpenWebRX` | **BUILD (Phase 2)** |
| **5** | **`DMR` `BPTC(196,96)` SISO TPC & `P25` NID `BCH(63,16)`** | 100% OTA | **`+2.8–3.2 dB`** AWGN (strictly gated!) | Sub-10 µs | `dsd-fme`, `MMDVM` | **BUILD (Gated)** |
| **6** | **`Direwolf` `IL2P` 15B Header Bit-OSD & `FX.25` QRN Erasure RS** | 100% OTA | **`+2.3–2.5 dB`** IL2P header | Microseconds | `wb2osz/direwolf` | **BUILD (Phase 2)** |
| **7** | **`Q65` `GF(64)` FWHT Non-Binary BP** | 100% OTA | Speedup on EME/VHF skimmers | `GF(64)` split-product SIMD | `WSJT-X` | **PHASE 3** |

**Ham Radio Kill List:**
- **KILL:** Full Order-4 OSD as a default skimmer mode (`23×` Order-3 cost on Pi; use BP + Order-2/3 + pruned fallback).
- **KILL:** Ungated CRC-14-folded FT8 OSD (destroys independent CRC check; `70.2%` syndrome coverage at Order-3!).
- **KILL:** Non-binary `GF(64)` LDPC for HF QAM data modems (`0.02 dB` AWGN / `0.16 dB` Rayleigh gain over binary BICM for `10×–30×` CPU penalty!).
- **KILL:** Blind 32-erasure CCSDS `RS(255,223)` without re-encoded Viterbi likelihood scoring (`138 / 1,536` silent wrong frames at 2.0 dB!).
- **KILL:** OSD on `k >= 256` (`codec2` `(512,256)` — minimal rescue for huge candidate count).
- **KILL:** Ungated DMR `BPTC(196,96)` SISO output (`32.6%` pure-noise convergence to valid product words!).
- **KILL:** Bolting classical FEC onto `FreeDV RADE` neural voice payloads (target DATA/control/legacy 700D/E instead).
- **KILL:** Fixed-delay multipath-tuned byte interleaving on HF (breaks on `0.2 ms` echo shift!).

---

## 2. 2D Optical Codes (QR, DataMatrix, Aztec, PDF417, `libcimbar`) & `S = 1 Byte` SIMD Cyclic RS Engine

### 2.1 Exact Standards Verification & Real OSS Integration Bugs [Exact]

Astra cross-checked all **160 QR Version × Error-Correction combinations** against three local sources (`libZXing.so.2.2.1`, `ZBar`, and vendored `quirc`'s `version_db.c`, `Exec #13`, `#390`):
1. **QR Code (ISO/IEC 18004):** `GF(256)` primitive polynomial `0x11D`, `fcr = 0`, `gen = 2`. Actual RS block lengths span **`25–153` bytes** (correcting the common `19–146` approximation; e.g., Ver 7-M has four identical `(49, 31)` blocks; Ver 40-H has 81 interleaved blocks).
   - **Format Info `BCH(15, 5)` (`d_min = 7`, 32 codewords, 2 copies) & Version Info `(18, 6)` (verified `d_min = 8`, NOT 7!, 34 valid codewords, 2 copies):** In a **`100,000`-header noise test** (`Exec #23`), combining both Format Info copies by soft likelihood recovered **`99,983 / 100,000`**, versus **`93,919 / 100,000`** for sequential hard fallback — an instant, zero-cost soft-ML win before RS even runs!
2. **DataMatrix ECC 200 (ISO/IEC 16022):** `GF(256)` `0x12D`, `fcr = 1`, `gen = 2`, block sizes up to `RS(243, 175)` (`2t = 68` parity bytes!) and `10` interleaved blocks in `144×144`.
3. **Aztec (ISO/IEC 24778):** Variable field widths `GF(2^6)` (`0x43`), `GF(2^8)` (`0x12D`), `GF(2^10)` (`0x409`), `GF(2^12)` (`0x1069`), `fcr = 1`, plus mode-message `RS(7,2)`/`RS(10,4)` over `GF(16)` (`0x13`).
4. **PDF417 (ISO/IEC 15438):** Prime field `GF(929)` — incompatible with `GF(2^m)` / `GFNI` kernels; **DEFER / KILL** from core `bobcat`.
5. **`sz3/libcimbar`:** `RS(155, 125)` (`2t = 30`) over `0x11D`, `fcr = 1`, stacked under Wirehair fountain + zstd; currently uses scalar `quiet/libcorrect`.
6. **Real Upstream Bugs Caught Offline (`Exec #499`):**
   - Vendored `quirc`'s long-block indexing **disagrees with the QR encoder on the extra data byte** in `128 / 128` Version 10-L samples tested!
   - `ZXing` supports **two distinct parity orders** for `144×144` DataMatrix. Bobcat's API must accept caller-deinterleaved or explicit layout descriptors so confidence metadata propagates cleanly through both conventions.

---

### 2.2 Backward-Compatible Soft-Decision Optical RS Decoding [Exact + Sim + OpenCV Replay]

#### 2.2.1 Optical Channel Split: Why Glare Needs GMD While Blur Needs Bit-Aware Chase-II (`Exec #31`, `#142`, `#669`)
Astra modeled realistic 2D QR grids under three optical regimes: **Model A** (defocus/motion blur + sensor noise), **Model B** (localized specular glare / physical occlusion patch), and **Model C** (mixed glare + blur):

| Profile & Channel | Hard BM (`e <= t`) | Incremental GMD (`O(t^2)`) | 6-Byte Bit-Aware Chase + GMD Hybrid | Key Takeaway |
| :--- | :---: | :---: | :---: | :--- |
| **QR Ver 2-M (`RS(44,28)`), Blur (50% list recovery)** | `10.86 dB` | `10.53 dB` (`+0.33 dB`) | **`10.14 dB`** (**`+0.72 dB`** vs hard; `+0.39 dB` vs GMD, 95% CI `[0.37, 0.42]`) | Blur creates multi-byte weak boundary bits -> Bit-Aware Chase wins |
| **QR Ver 2-M, Localized Glare Patch Area (50%)** | `10.7%` | `20.9%` (**`1.95×`**) | **`23.5%`** (**`2.20×`** damaged area!) | Glare creates localized erasures -> GMD captures most gain in `140 ns` |
| **QR Ver 2-M, Mixed Glare + Blur** | — | Baseline | **`+3.87` pp** covered area over GMD | Hybrid handles both regimes seamlessly |

- **Empirical Refinement to the "95% Top-2 Mass" Heuristic (`Exec #31`):** Under heavy blur, the weakest QR bytes often retain *significantly less* than 95% probability in their top-2 single-bit-flip choices (because 2–3 modules in a 2×4 glyph blur simultaneously). Bit-Aware Chase-II still dominates because testing 64 bit-flip hypotheses across 64 AVX-512 lanes costs only **`1.35–3.93 µs`**!

#### 2.2.2 Real Computer-Vision Bottleneck Replay (`OpenCV` + `quirc`, `Exec #352`, `#468`, `#560`, `#574`, `#586`)
To avoid "spherical-cow" claims ignoring camera geometry failures, Astra rendered synthetic degraded QR images and ran them through **installed OpenCV (`cv::QRCodeDetector`)**:
1. **Batch 1 (`1,728` rendered QR images, `Exec #352`, `#468`):**
   - OpenCV missed corner detection completely on `403` images (pure CV bottleneck — RS cannot help without corners!).
   - OpenCV **found quadrilateral corners on `507` failed decodes**. Re-sampling with known grid size put `111` within hard RS range; the soft 6-byte hybrid included the true codeword in **`228`** cases, and **`188` passed the 24-bit evidence gate** (**`+77` net verified rescues beyond clean hard-RS resampling**!).
   - None (`0 / 28`) of the `28` confidently wrong soft-headers survived the downstream 24-bit evidence gate!
2. **Batch 2 — Blind-Version Holdout (`960` new synthetic scans, `Exec #560`):**
   - OpenCV decoded `286` payloads directly and returned `408` failed quadrilaterals.
   - Gated soft-RS alone added **`+151` verified rescues**; combining all-40-version search + corner refinement against fixed finder/timing patterns + gated soft-RS raised additional verified recoveries to **`+231`** (**`+80.8%` more total scanned QR codes than stock OpenCV!**).

#### 2.2.3 Low-Rate QR Breakthroughs: Packed-SIMD Binary OSD & Koetter–Vardy [Exact + HW + Sim]
- **Binary OSD on Low-Rate QR-H (`Exec #496`, `#721`, `#770`, `#773`):**
  - On **QR Ver 1-H (`RS(26, 9)` = `(208, 72)` binary linear code!)** under independent Gaussian noise at 1% BLER:
    - Hard `RS(26,9)` crosses at **`7.86 dB`** [Exact].
    - **Order-2 Binary OSD + evidence gate** crosses at **`3.55 dB`** — a staggering **`+4.31 dB` gain** on unmodified printed QR codes! (At `3.0 dB`, full Order-2 OSD recovered `2,992 / 3,072` blocks!)
    - **Measured Zen 5 Runtime (`B770`, `B773`):** Packed-SIMD elimination takes `1.65 µs` (`G`) / `4.12 µs` (`H`), and full `2,629`-candidate Order-2 search takes **`5.49 µs`** (`25,509 cycles`)!
    - **Rate Cutoff:** On high-rate Ver 1-L (`(208, 152)` bits), Order-2 explodes to `11,629` candidates (`23.44 µs`) and on `RS(155, 125)` (`(1240, 1000)` bits) elimination alone costs `34.2 µs`. **Deploy Binary OSD strictly as a narrow fallback on low-rate QR-H/Q (`k_bits <= 128`).**
- **Koetter–Vardy (KV) Honest Exception (`Exec #214`, `#273`, `#296`, `#777–#801`):**
  - On high-rate QR-L/M and `libcimbar` `RS(155,125)`, the Johnson radius barely exceeds `t = (n-k)/2` -> KV is overkill vs 64-lane GMD+Bit-Chase.
  - **HOWEVER, on low-rate QR Ver 2-H (`RS(44, 16)`) blur**, Astra ran **actual finite-multiplicity KV bivariate interpolation & factorization** (`Exec #214`, `#801`): KV certified the true codeword in **`68.0%`** of trials versus **`45.7%`** for 6-byte Chase hybrid (**`+22.3` percentage points**!). Include KV as an **optional Phase 3 low-rate plugin**, not the v1 hot path.

#### 2.2.4 `libcimbar` Optical Interleaving & Bit-Erasure Breakthrough (`Exec #192`, `#223`, `#704`)
- **Backward-Compatible Bit-Erasure Linear Solve (`Exec #223`):** When a visual glare patch hits a `libcimbar`-style 4-color-per-byte screen layout, erasing whole bytes destroys 4× as many RS symbols as needed. Solving **only the erased bit positions** directly via `GF(2)` linear elimination on the binary parity-check matrix of `RS(155, 125)` (`240` bit checks!) boosted median recoverable glare patch area to **`19.25%`** of the screen (**`15.57%`** while holding back `48` parity checks for verification!) versus `~5.5%` for byte-level Chase!
- **Next-Gen Screen-Link Profile Insight (`Exec #704`):** For upgradable optical links (`cimbar vNext`), keeping all visual cells of a byte **spatially adjacent** while striping whole bytes across `64` RS blocks bounded a `12%` square glare hotspot to **`<= 25` erased bytes per block** (`<= 30` parity budget -> `100%` recovery!).

#### 2.2.5 Critical Optical Miscorrection Audit (QR Has NO Outer CRC!) [Exact + Sim]
- **Exact Algebraic Trap (`Exec #13`, `#710`):**
  - Erasing all `2t` parity positions **always produces a valid RS codeword**, even on pure random noise!
  - Exhaustive enumeration on **QR Ver 1-L (`208` code bits, `t = 3` bytes)** proves that out of all `C(208, 5) = 3,091,033,296` exact 5-bit error patterns, **`670`** land within 3 bytes of a *different* valid RS codeword!
- **Empirical Failure of Relative-Margin + Syntax Checks (`Exec #296`, `#574`, `#586`):**
  - In full KV factorization on Ver 2-M mixed glare+blur, `53 / 128` top candidates were right and **`9 / 128` were wrong valid-syndrome codewords**.
  - In the `960`-scan OpenCV holdout, choosing the highest-scoring soft candidate without a gate emitted **`114` wrong payloads**. Even after strict QR bitstream validation (byte-mode, character count, terminator, `0xEC 0x11` pad bytes) **AND a `1,000:1` relative likelihood margin over all other list candidates**, **`3` wrong payloads still slipped through**!
  - **Only an absolute LLR-evidence gate (`bobcat_verify`) rejected all 3!** (In `libcimbar`, the outer Wirehair/zstd/frame-CRC provides independent rejection, making aggressive soft-RS far safer than in bare QR.)

---

### 2.3 Measured Zen 5 `S = 1 Byte` SIMD Cyclic RS Microarchitecture [HW-Measured]

#### 2.3.1 Verified 1-Instruction `VGF2P8AFFINEQB` Field Isomorphisms [Exact + HW-Measured]
x86 `VGF2P8MULB` hardcodes the AES polynomial `0x11B`. On Zen 5 (`P2 B355`), `vgf2p8mulb`, `vgf2p8affineqb`, and `vgf2p8affineinvqb` ALL measure **`2.05–2.11 cycles` latency** and **`0.51–0.53 cycles` reciprocal throughput** (2 instructions/cycle!). A single `VGF2P8AFFINEQB` maps any standard comms/barcode `GF(256)` representation into `0x11B` on ingress and back on egress — verified across **all `65,536` pairs** (`P1 B120`, `P2 B356`, `B376`):

| Standard & Field | Polynomial & Basis | Verified `GF(2)` Isomorphism (`<-> 0x11B` AES) |
| :--- | :--- | :--- |
| **QR / `libcimbar` / `FX.25` / `IL2P`** | `0x11D` (std basis) | Self-inverse (`root = 0x03`, `0xffaacc88f0a0c080` in P1 bit-order; `0xff5533110f050301` row-MSB) |
| **DataMatrix / Aztec `GF(256)`** | `0x12D` (std basis) | Verified bijection (`root = 0x09`, fwd `0xf718155f1019300f`, inv `0xd2190a08486c6144`) |
| **CCSDS Standard Basis** | `0x187` (std basis) | Verified bijection (`root = 0x27`, `0x9f829abc34466cb8` / `0x8dfe88e4e27a56fc`) |
| **CCSDS Berlekamp Dual-Basis** | `0x187` (dual basis) | **Composed 1-instruction map!** `Dual -> AES`: `0xf7fbd03d910e678e`, `AES -> Dual`: `0x5123cccfe1bb45a0` |

- **Padded `riBM` Free-Forney Trick (`P2 B356`):** A padded 32-syndrome Reformulated Inversionless Berlekamp–Massey (`riBM`) solver fits in **`49` working bytes** (ONE ZMM register!), uses **zero Galois inversions** during BM, and leaves a **scaled Forney error evaluator directly in its low lanes**!
- **64-Lane Lockstep Chase-II Innovation (`P2 B372`, `B505`, `B749–B766`):** Running **64 GMD/Chase hypotheses of ONE codeword across the 64 ZMM lanes in lockstep** (sharing the initial syndrome computation and deduplicating converged codewords across lanes!) executes 64 soft trials in almost the same time as a single scalar decode!
- **GFNI-Free AVX2 & ARMv8 NEON Fallbacks (`P2 B376`, `B386`):** Nibble `vpshufb`/`vtbl` for fixed-multiplier syndromes & Chien search, plus dynamic bit-serial/tower multiply for cross-lane variable-by-variable `riBM` (passed all mixed-lane tests!).

#### 2.3.2 Head-to-Head Compiled Zen 5 Hardware Benchmarks (`ripper`, Threadripper PRO 9985WX) [HW-Measured]

| Profile `(n, k)` (`2t`) | `libZXing 2.2.1` Hard Max-Err | `quirc` C Scalar Hard Max-Err | **`bobcat` 1-Word AVX-512+GFNI** | **`bobcat` 64-Lane Batch (per word)** | **`bobcat` Nested GMD (all `t+1`)** | **`bobcat` Full 64-Trial Soft Pipeline** | Headline Speedup vs `libZXing` |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | :--- |
| **QR 1-L `(26, 19)` (`7`)** | — | `2,085 ns` | **`58.7 ns`** *(AVX2: `50.0 ns`)* | `~3.1 ns`* | **`53.5 ns`** | — | **`35.5×`** 1W vs `quirc` |
| **QR 2-M `(44, 28)` (`16`)** | `5,559 ns` | `6,009 ns` | **`94.4 ns`** (`432 cyc`) | **`11.8 ns`** (`758 ns`/64) | **`140.5 ns`** | **`1,351 ns`** (`1.35 µs`) | **`59×` 1W · `471×` batch · `4.1×` FULL SOFT > hard!** |
| **QR 7-M `(49, 31)` (`18`)** | `6,312 ns` | `7,183 ns` | `~105 ns` | **`15.2 ns`** (`970 ns`/64) | **`157.8 ns`** | — | **`415×`** batch |
| **QR 10-L `(86, 68)` (`18`)** | `8,159 ns` | `10,905 ns` | `~145 ns` | **`21.8 ns`** (`1.40 µs`/64) | **`186.8 ns`** | — | **`374×`** batch |
| **DM `(60, 36)` (`24`)** | `9,817 ns` | — | **`124.2 ns`** (`574 cyc`) | **`28.7 ns`** (`1.84 µs`/64) | **`217.1 ns`** | — | **`79×` 1W · `342×` batch** |
| **DM `(98, 62)` (`36`)** | `20,859 ns` | — | **`196.0 ns`** (`915 cyc`) | `~48 ns` | **`374.6 ns`** | — | **`106×` 1W** |
| **DM `(243, 175)` (`68`)** | — | — | **`432.8 ns`** (`2,194 cyc`) | `~176 ns` | — | — | Largest DataMatrix `< 0.44 µs`! |
| **`libcimbar` `(155, 125)` (`30`)** | `22,184 ns` | `27,624 ns` | **`192.4 ns`** (`892 cyc`) | **`42.5 ns`** (`2.72 µs`/64 + `0.39 µs` xpose) | **`368.2 ns`** | **`3,930 ns`** (`3.93 µs`, `19.7k cyc`) | **`115×` 1W · `522×` batch (`3.65 GB/s`) · `5.6×` FULL SOFT > hard!** |
| **CCSDS `(255, 223)` (`32`, dual)** | `33,539 ns` | `28,834 ns` | **`225.9 ns`** (`1,052 cyc`) | **`106.7 ns`** (`6.83 µs`/64) | **`422.4 ns`** | **`10.81 µs`** *(pre-dedup)* | **`148×` 1W · `314×` batch (`2.39 GB/s`)** |

*(Notes: Full soft pipeline timings include quantized LLR prep, weakest-bit selection, incremental GMD, 64-lane Chase-II, cross-lane duplicate collapsing, and final syndrome verification, bit-exact against independent reference across `126,096` trial slots including 58 ties!)*

### 2.4 Optical / Cyclic RS Kill List
- **KILL / DEFER:** `PDF417` prime-field `GF(929)` (breaks `GF(2^m)` SIMD uniformity; low demand).
- **KILL:** Ungated soft-QR decoding without an absolute LLR-evidence gate (syntax checks + 1,000:1 relative margin still passed 3 wrong payloads!).
- **KILL:** Binary OSD on high-rate QR-L/M or `libcimbar` `RS(155,125)` (`23–34+ µs` for minimal gain; restrict Binary OSD strictly to low-rate QR-H/Q!).
- **KILL:** Koetter–Vardy as the primary high-rate optical decoder (keep strictly as an optional Phase 3 plugin for low-rate QR-H / JT65!).

---

## 3. Bluetooth/BLE, Aviation (ADS-B), Pagers (POCSAG), Sub-GHz ISM, GNSS & RFID/NFC

### 3.1 Aviation — ADS-B Mode S (`112`-Bit DF17/18, `CRC-24` `0x1FFF409`, `dump1090` / `readsb`) [Exact + Sim]

- **Exact Algebraic Structure (Correcting `RESEARCH_CARBON.md`):** Exhaustive dual enumeration proves the 112-bit DF17/18 code has initial weight enumerator `A_0 = 1, A_6 = 224, A_8 = 57,405, A_10 = 6,732,491, A_12 = 526,624,510`, establishing **`d_min = 6`** (explicit weight-6 witness support: `{0, 1, 34, 57, 81, 107}`, proving Carbon's claimed `d_min = 5` is false!).
- **Exact Blind-Correction False-Alarm Exposure:**
  - Weight-1 (`112` unique syndromes): `6.676e-6` (`0.067/s` at `10^4` noise triggers/s).
  - Weight-2 (`6,216` unique syndromes): **`3.705e-4`** (`3.71/s` — **`55.5×` worse** than 1-bit!).
  - Weight-3 (`227,920` masks → `225,685` distinct) & Weight-4 (`6,210,820` → `4,415,793` distinct): union of weights `0..4` covers `4,645,173` syndromes (**`27.69%`** blind noise acceptance!).
  - Even on genuine packets at `BER = 0.01`, blind 2-error correction raises silent wrong-packet rate from `4.76e-8` (1-err) to `1.20e-5` (`3,360` weight-4 patterns miscorrect to weight-6 rivals!).
- **Patent-Free Soft Receiver Architecture (NO ORBGRAND!):**
  1. Preserve both Manchester PPM half-bit matched filters (`y_0, y_1`): difference `D_i = (y_0 - y_1)/sqrt(2)` yields bit LLR (`log I_0` for noncoherent magnitude!), while sum `S_i = (y_0 + y_1)/sqrt(2)` supplies an **independent pulse-energy / signal-presence gate** AND dual-slot FRUIT collision indicator!
  2. Solve the restricted code-structured syndrome equation `H_W e_W = s` over the `p = 14` weakest bits (up to weight 4 -> `1,470` masks, `< 1 µs`), giving **`+1.51 dB`** raw search gain before gating.
  3. Apply **Forney (1968) calibrated Bayesian posterior verification** including unsearched mass and $`H_0`$ no-signal prior: realistic demonstrated gain under stringent integrity gates contracts to **`+0.27 to +1.13 dB`** (`+3%–14%` free-space range, NOT blind `+40%–100%` hype!).
  4. **FRUIT Contiguous Burst Erasure Recovery:** Because `CRC-24` has degree 24, any contiguous erased burst of length `k_e <= 24` is linearly independent and uniquely solvable via `k_e × 24` `GF(2)` elimination — **BUT** solving `k_e = 24` leaves `0` residual checks! Always hold back `>= 8–12` residual parity checks (`k_e <= 12..16`), verify outside-burst bit confidence, and require known-ICAO / track corroboration before emitting multi-bit repaired aircraft states!

### 3.2 POCSAG Pagers (`eBCH(32, 21)`, `0x769`, `d_min = 6`, `EliasOenal/multimon-ng`) [Exact + Sim]

- **Exact Spectrum & Miscorrection Reality:** Dual weights `1, 496, 1054, 496, 1`; primal `A_6 = 992, A_8 = 10,540`. Even hard 2-error correction accepts `529 / 2,048` (**`25.83%`**) of random inputs and silently miscorrects **`41.38%`** of 4-error words!
- **Exhaustive Chase-5/6 Discovery:** Testing all `201,376` choices of 5 weak positions proves Chase-5 covers **`2,048 / 2,048` (`100%`)** of syndromes for EVERY 5-bit subset — **POCSAG soft decoders MUST sit behind independent batch sync (`0x7CD215D8`) and signal-presence detection!**
- **Mathematical Correction — NO 2,048-Point FWHT for Block ML:** A `2,048`-point FWHT evaluates sum-product marginals (Hartmann–Rudolph bitwise MAP), **NOT** min-sum block ML! Instead, Bobcat should implement an **exact reduced syndrome trellis** (`14,972` branches, `~200 ns` target) OR Chase-4/5 with an exact ML sufficient-condition certificate.
- **Verified Sensitivity Gain:** Exact Soft-ML delivers **`+1.97 dB`** coherent (`~1.46 dB` noncoherent FSK) at 90% word recovery vs hard 2-error decoding!

### 3.3 Bluetooth Low Energy (`BLE Coded PHY S=2 / S=8`) & Classic Bluetooth [Exact + Sim]

- **BLE Coded PHY (`K=4`, 8-state, `017`/`015` octal, `S=8` pattern `{0->0011, 1->1100}`, `CRC-24` `0x100065B`):**
  - **Soft `S=8` Pattern Combining:** `L_coded = L_0 + L_1 - L_2 - L_3` feeds directly into the terminated 8-state Soft-Viterbi decoder.
  - **Verified `45,056`-Block Sensitivity (`128`-bit PDU):**
    - Hard Viterbi: `5.08 dB` (90%) / `6.48 dB` (99%).
    - **Soft Viterbi:** **`3.01 dB`** (90%, **`+2.07 dB`**) / **`4.22 dB`** (99%, **`+2.26 dB`**).
    - **CRC-24 List-Viterbi (`L = 8 / 16 / 32`):** **`1.99 / 1.80 / 1.64 dB`** at 90% (**`+1.02 to +1.37 dB` ADDITIONAL gain**!) and **`2.84 / 2.62 / 2.44 dB`** at 99%! (Short 16-bit PDUs gain `+1.7–1.9 dB` from `L=32`; max 2,056-bit PDUs gain `~1.0 dB`.)
    - **Continuous-Phase GFSK (`BT=0.5, h=0.5`) Cross-Check:** Confirmed **`+1.71 dB` (`S=2`) / `+1.44 dB` (`S=8`)** soft-over-hard PLUS **`+1.14–1.53 dB` (`S=2`) / `+0.73–0.99 dB` (`S=8`)** from `L=8..32`! *(Note: `S=8`'s `6.02 dB` spreading energy is transmit airtime, not receiver algorithm gain.)*
  - **Exact Concatenated Minimum Distance Proof:** Unconstrained `K=4` has `d_free = 6`. With `CRC-24` on a 128-bit PDU, **`d_min,output = 20`** (`A_20 = 128`). On a max-length 2,080-bit PDU, **`d_min,output` drops to `16`** (explicit witness `e(x) = 0xCB * x^1224 + 0xB`, `849` translations!) — proving integrity bounds must be packet-length-aware!
  - **Recommended Implementation:** **Adaptive Serial List-Viterbi** (run ordinary 8-state soft Viterbi first -> verify CRC-24 -> expand `L=8..32` ONLY on CRC failure!). Targets raw-IQ SDR sniffers (BladeRF/PlutoSDR/USRP/HackRF), since hardware-packet-engine dongles hide raw soft symbols.
- **Bluetooth Classic (`BR/EDR`):**
  - **`(15, 10)` Shortened Payload Code (`0x35`):** Exact **32-syndrome reduced trellis** (`220` branches, NOT a 32-point FWHT!) gains **`+1.90 dB`** over hard 1-error correction!
  - **`1/3` Repetition HEC/HV1:** Soft LLR sum gains **`+1.33–1.38 dB`** over hard majority vote.
  - **`BCH(64, 30)` Access Code:** Known-LAP correlation is standard; OSD helps blind LAP discovery only behind a strong signal-presence gate.

### 3.4 IEEE 802.15.4, GPS L1 C/A (`gnss-sdr`) & `rtl_433` Sub-GHz ISM [Exact + Sim]

- **IEEE 802.15.4 (2.4 GHz O-QPSK):** Soft 32-chip correlation (`16` dot products) gains **`+2.10–2.19 dB`** over hard chip correlation (`180,000`-vector sim) — trivial demodulator helper (`512` MACs/symbol), NOT a deep FEC project.
- **GPS L1 C/A (`Hamming(32, 26)` -> affine `[30, 24, 4]`):**
  - *Implementation Bug Warning:* You MUST apply the previous-word `D30*` data-inversion transform before evaluating the parity matrix (otherwise a duplicated column creates a fake weight-2 codeword!).
  - Exact reordered **32-state, `1,052`-branch trellis** gains **`+3.75 dB`** raw over hard parity (`4.87` vs `8.62 dB` at 90%), **BUT** under a stringent `10^-6` integrity gate (needed so corrupted ephemerides never poison navigation fixes!) the realistic usable gain shrinks to **`~0.72 dB`** (`7.90 dB`, `P_UE ≈ 3.25e-8`) — and indoor carrier/bit tracking often fails first!
- **`merbanan/rtl_433` Sub-GHz ISM:**
  - Soft OOK-Manchester matched difference buys `3.01 dB` vs single-half slicing (if not already matched-filtered).
  - **CRITICAL `CRC-8` WARNING:** Common `CRC-8` (`0x107`, `0x131`) collapses to **`d_min = 2`** at `128` bits (`127` distinct single-bit syndromes!), and a 4-weak-bit search turns `CRC-8` into a `6.25%` random pass filter (`25%` at 64 trials!). **Restrict soft-CRC repair in `rtl_433` strictly to `>= 16`-bit CRCs + multi-repeat packet soft combining!**

### 3.5 RFID / NFC (`EPC Gen2` ISO 18000-63, `ISO 14443-A/B`, `ISO 15693`) [Exact + Sim]

#### 3.5.1 Physics First: Forward-Link vs Reverse-Link Reality
- Standard monostatic UHF `EPC Gen2` readers are frequently **forward-link (tag DC wake-up at `-18..-24 dBm`) limited**, NOT reverse-link SNR limited. Moreover, monostatic backscatter power scales as `r^{-4}` (`+3 dB` = `+18.9%` range, NOT `+41%`!).
- Reverse-link soft decoding delivers **genuine `+2 to +4 dB` (`+25%–58%` bistatic range)** specifically in **bistatic / distributed-illuminator portals**, **Dense Reader Mode (DRM)** interference, metallic multipath warehouses, and SDR backscatter research (`gr-gen2-rfid`).

#### 3.5.2 Exact FM0 / Miller Trellis MLSE + Posterior-Gated `CRC-16` List-Viterbi
- **Line-Code Sequence MLSE Gains (ZERO Tag Changes, ZERO Patents!):**
  - **FM0 (2-state polarity trellis):** Exact MLSE gains **`+3.54 dB`** (`6.95 dB` vs `10.49 dB` at 90% packet recovery) over independent half-symbol slicing!
  - **Miller-$`M`$ (4-state trellis):** Exact MLSE gains **`+1.16 dB`** (`9.33 dB` vs `10.49 dB`) at fixed energy per information bit!
- **`CRC-16` (`0x11021`, `n = 128` bits) False-EPC Audit:**
  - Verified on actual FM0 list geometry (`32,000` trials): blind `L = 8 / 16 / 32 / 64` hits random false-pass rates of **`1.22e-4` / `2.44e-4` / `4.88e-4` / `9.76e-4`** (`~122` to `976` false EPCs per million noise slots!).
  - At `4.42 dB`, blind FM0 `L=64` produced **`5` wrong accepted EPCs in `30,000`** (`167 ppm` — unacceptable for trusted inventory!).
  - **Posterior-Gated FM0 List-Viterbi (6,329 systematic rivals + higher-order bound + `pi = 0.01` $`H_0`$ prior):**
    - Raw `L=64` gain (`+2.53 dB`) contracts to **`+1.55 dB`** at posterior error target `10^-6` (`L=16`: `92.15%` yield at `5.40 dB`) and **`+0.60 dB`** at `10^-10` (`L=16` & `L=64` tie at `92.21%` at `6.35 dB` — proving `L > 16` wastes CPU under strict integrity!).
  - **Miller Explicit Weight-4 Verifier:** Scoring all `574` valid weight-4 CRC rivals explicitly recovered **`+1.05 dB`** (`8.25` vs `9.30 dB` at `10^-6`) over a naive distance-only bound!
- **Multi-Read Soft Combining — Three Pitfalls Exposed:**
  1. Ideal `2`-read combining adds **`+3.01 dB`**, but at noise correlation `rho = 0.8` (persistent multipath null / reader leakage) gain collapses to **`+0.46 dB`**.
  2. **RN16 is random per round and carries NO CRC** — never use RN16 as a durable tag identity or attempt RN16 CRC correction!
  3. **Combining 2 reads into ONE list decode does NOT square CRC `P_FA`** (it stays `~L / 65,536`!). Only *independent* multi-read confirmation squares false-accept probability, and circular identity association must be forbidden!
- **`CRC-5` (`Query`):** `1 / 32` (`3.125%`) per test — **INSTANT KILL** for any correction.

#### 3.5.3 NFC (`ISO 14443-A/B`, `ISO 15693`)
- **`ISO 14443-A` Hidden Joint Linear Code [Exact]:** Combining 1 odd parity bit per byte (`B` checks) with `CRC_A` (`16` checks) produces a genuine **`d_min = 6`** 2-error-correcting code (`431` weight-6 words at 144 bits / 16 bytes; `634` at 162 bits!), yielding **`+2.08–2.61 dB`** (restricted 8-weak-bit search `P_FA = 8.6e-9`) — **beware the parity-conditioning trap** (conditioning on 2 failed byte parities reduces residual CRC protection to `81 / 65,536 = 0.124%`!).
- **Commercial Reality:** Near-field magnetic-dipole power drops as `r^{-6}` (`+3 dB` = only **`+12.2%` range**), and consumer 4 cm taps already have huge link margin. Keep `ISO 14443-A` as a neat specialist/Proxmark3 research primitive, NOT a mass-market headline.

---

## 4. Patent & Intellectual-Property Clearance Matrix (Brutally Rigorous)

> **Scope Note:** Under offline research constraints, exact granted claim text, continuations, and territorial maintenance were not retrieved from patent offices; this section provides a **conservative engineering risk-screening boundary**, NOT a formal legal Freedom-to-Operate (FTO) opinion. Before shipping commercial builds, obtain claim-by-claim counsel review on any borderline routine, and license `catid/bobcat` under **Apache-2.0** (or dual MIT/Apache-2.0) for its explicit patent-grant clause.

### 4.1 RED — EXCLUDE FROM `bobcat` CORE

| Algorithm Family | Screening Leads | Structural Risk Boundary & Anti-Lookalike Rule |
| :--- | :--- | :--- |
| **`GRAND` / `ORBGRAND` / `SGRAND` / `GRANDAB`** | `US 11,451,247`, `US 11,381,260`, `US 11,652,498` + WO/EP filings (MIT / Maynooth, Duffy & Médard, ~2038–2043 horizon) | **DO NOT IMPLEMENT.** Exclude noise-guessing architectures that rank additive noise masks by reliability/logistic weight, subtract from `y`, and test codebook/syndrome membership until first hit. **CRITICAL ANTI-LOOKALIKE WARNING:** *Renaming ranked bit-mask CRC guessing as "soft CRC Chase" does NOT clear the architectural or legal risk!* For pure-CRC/short codes, use **code-structured systematic `GF(2)` OSD (1995)**, **syndrome coset equations**, or **trellis List-Viterbi (1994)**! |

### 4.2 YELLOW/RED — DEFER AS CORE DEPENDENCY (`Polar` & `PAC` Shootout)

5G `Polar` codes carry dense telecom patent portfolios (CA-SCL, rate matching, reliability sequences, hardware pruning), and post-2019 `PAC` codes have active optimization filings (Huawei, ZTE, UC). Astra ran a **controlled 6-code `(128, 64)` shootout** (`P3 §3.4`, `11,000–18,500` AWGN blocks/point, importance-weighted) to test whether `bobcat` loses anything by skipping Polar/PAC:

| `(128, 64)` Code & Decoder | 10% BLER (`E_b/N_0`) | 1% BLER (`E_b/N_0`) | Patent Risk | Engineering Verdict |
| :--- | ---: | ---: | :---: | :--- |
| **`eBCH(128, 64)` (`0x89`) + OSD-2** | **`1.54 dB`** | **`2.71 dB`** *(OSD-3: **`2.05 dB`**)* | **GREEN** | **Primary control-frame winner** |
| **CCSDS Short `TC-LDPC(128, 64)` + OSD-2** | **`1.56 dB`** | **`2.72 dB`** *(BP+OSD-3: **`2.09 dB`**)* | **GREEN** | **Tied with eBCH; also CCSDS standard!** |
| **`K=7` Tail-Biting Conv (3-wrap WAVA)** | **`1.53 dB`** | **`2.66 dB`** *(`K=9` 4-pass WAVA: **`2.14 dB`**)* | **GREEN** | **Deterministic microsecond trellis winner!** |
| **`RM(3, 7)` + OSD-2** | `1.63 dB` | `2.74 dB` | **GREEN** | Clean algebra, ~0.03 dB behind eBCH |
| *`PAC(128, 64)` (`0133` pretransform) + OSD-2* | *`1.57 dB`* | *`2.70 dB`* | **YELLOW/RED** | **Statistically tied with `eBCH` — zero reason to take patent risk!** |
| *`Polar(128, 64)` + CRC-11, SCL-8 / SCL-32* | *`2.02 / 1.71 dB`* | *`2.93 / ~2.55 dB`* | **YELLOW/RED** | Worse than OSD-3 / `K=9` WAVA and heavily encumbered |

*(Also confirmed: plain 20-iter normalized min-sum on `TC-LDPC(128,64)` sits at `2.91 / 3.80 dB` -> OSD-2 buys **`+1.08–1.35 dB`** over native BP alone!)*

### 4.3 GREEN — 100% Historical Classical Algorithms (Clean Foundation for `bobcat`)

| Algorithm | Historical Lineage | Core Structural Operation (Distinct From GRAND) |
| :--- | :--- | :--- |
| **Ordered Statistics Decoding (`OSD`)** | Dorsch (1974); Fossorier & Lin (1995) | MRB column pivot + `GF(2)` RREF + systematic re-encoding (every candidate is a codeword by construction) |
| **Chase-II & Forney GMD** | Forney (1966); Chase (1972) | Algebraic bounded-distance / error-and-erasure inner RS/BCH decoder |
| **Bayesian Posterior / Erasure Rule** | Forney (1968) | Calibrated likelihood-ratio / omitted-mass / $`H_0`$ acceptance gate |
| **Viterbi, SOVA, BCJR, List-Viterbi, WAVA** | Viterbi (1967); BCJR (1974); SOVA (1989); Seshadri–Sundberg (1994); Shao–Lin–Fossorier (2003) | Trellis state-space dynamic programming & ranked path enumeration |
| **Exact Soft-ML `Golay(24,12)` & Syndrome Trellises** | Conway–Sloane (1986); Vardy–Be'ery (1991); Wolf (1978) | Hexacode/Turyn coset projection & minimal parity-check trellis |
| **Min-Sum / Layered LDPC & CCSDS AR4JA** | Gallager (1962); Fossorier et al. (1999); CCSDS public std | Sparse bipartite Tanner-graph message passing |
| **Pyndiah Turbo Product Decoding** | Pyndiah (1998) | Iterative row/column SISO extrinsic-LLR exchange |
| **Cyclic RS (`riBM` / Chien / Forney / KV)** | Berlekamp–Massey (1968); Sarwate–Shanbhag (2001); Guruswami–Sudan (1999); Koetter–Vardy (2003) | Algebraic syndrome key-equation & bivariate interpolation |

---

## 5. Unified `catid/bobcat` Architecture, API Contract, Master Kill List & Roadmap

### 5.1 Three-Track Coherent Architecture

`catid/bobcat` should ship as a **zero-dependency, zero-hot-allocation C99/C++20 library** (`-fno-exceptions -fno-rtti`, 7-ISA runtime dispatch: `AVX-512+GFNI`, `AVX2+GFNI`, `AVX2`, `SSSE3`, `ARMv8.0-A NEON`, `WASM SIMD`, `Scalar`, Apache-2.0 license) organized into **three tightly coupled tracks sharing one soft-LLR & verification core**:

```text
                        ┌──────────────────────────────────────────────┐
                        │   Shared Core: bobcat_soft + bobcat_verify   │
                        │ (Quantized LLR, QRN Estimator, Forney H0/ML  │
                        │  Posterior Gate, Explicit Provenance Output) │
                        └──────────────────────┬───────────────────────┘
          ┌────────────────────────────────────┼────────────────────────────────────┐
          ▼                                    ▼                                    ▼
┌───────────────────────────┐    ┌───────────────────────────┐    ┌───────────────────────────┐
│ Track A: Small-Block Soft │    │ Track B: S=1 B SIMD &     │    │ Track C: Next-Gen Open    │
│ & Trellis Engine          │    │ Soft Cyclic RS Engine     │    │ Ham / HF-Fading Core      │
├───────────────────────────┤    ├───────────────────────────┤    ├───────────────────────────┤
│ • bobcat_gf2 (RREF/erasure│    │ • GFNI 1-op isomorphisms  │    │ • VARA-Killer HF Ladder:  │
│ • bobcat_osd (Ord 1-3)    │    │   0x11D/0x12D/0x187/Dual  │    │   - Control: K=9 WAVA &   │
│ • bobcat_golay (Turyn ML) │    │ • 1W + 64-lane batch riBM │    │     eBCH(128,64)/TC-LDPC  │
│ • bobcat_trellis (K=4/5/  │    │ • O(t^2) incremental GMD  │    │   - Data: Binary RC-LDPC  │
│   7/9, List-Vit, WAVA,    │    │ • 64-lane Bit-Aware Chase │    │     IR-HARQ (sys+parity!) │
│   POCSAG/BT/GPS reduced)  │    │ • QR Format/Ver Soft-ML   │    │   - QRN robust LLR clip   │
│ • bobcat_ldpc (per-graph  │    │ • Low-rate QR Binary OSD  │    │   - Optional Serval 6B    │
│   quantized MS + BP-OSD)  │    │ • Modern drop-in for      │    │     causal outer header   │
│ • bobcat_tpc (DMR Pyndiah)│    │   libcorrect & libfec     │    │ • Plugs into Mercury,     │
│ • bobcat_linecode (FM0/   │    │ • Plugs into zxing-cpp,   │    │   FreeDATA, ARDOP, WSJT-X,│
│   Miller/Manchester MLSE) │    │   quirc, libdmtx, cimbar  │    │   ft8_lib, gr-satellites  │
└───────────────────────────┘    └───────────────────────────┘    └───────────────────────────┘
```

### 5.2 Mandatory Decoder Output Contract (`bobcat_result_t`)

Every Bobcat decoder MUST return structured diagnostic & integrity metadata — **never just a boolean `decoded == true`!**

```c
typedef enum {
    BOBCAT_ORIGINAL_VALID       = 0,  // Passed checks with zero edits
    BOBCAT_ALGEBRAIC_CORRECTED  = 1,  // Standard bounded-distance correction
    BOBCAT_SOFT_ML_CONFIRMED    = 2,  // Exact ML / OSD confirmed by evidence gate
    BOBCAT_SOFT_LIST_CONFIRMED  = 3,  // List/Chase/GMD candidate confirmed by evidence gate
    BOBCAT_ERASURE_RECOVERED    = 4,  // Erasure solve with residual parity + evidence gate
    BOBCAT_UNCONFIRMED_CANDIDATE= 5,  // Best candidate found, FAILED strict gate (research only!)
    BOBCAT_AMBIGUOUS            = 6,  // Competing rivals within posterior margin
    BOBCAT_INSUFFICIENT_EVIDENCE= 7,  // Failed H0 signal-presence / absolute LLR floor
    BOBCAT_REJECTED             = 8   // No valid codeword / hard failure
} bobcat_status_t;

typedef struct {
    bobcat_status_t status;
    uint16_t decoded_len_bits;
    uint16_t correction_count;
    uint16_t erasure_count;
    uint16_t erasure_rank;
    uint16_t residual_check_rank;
    uint32_t candidates_evaluated;
    int32_t  best_metric;                // Signed 32-bit LLR discrepancy (no 8-bit saturation!)
    int32_t  second_metric;
    float    noise_log_likelihood;       // Explicit H0 no-signal log-likelihood
    float    posterior_error_upper_bound;
    float    unsearched_mass_upper_bound;
    uint32_t signal_quality_flags;       // QRN impulse / collision / clipping flags
} bobcat_result_t;
```

*(Note on fixed-point accumulation: for 8-bit signed LLRs capped at `+-127`, a 128-bit discrepancy fits in `int16_t` (`<= 16,256`), while multi-read combining and longer frames require `int32_t` accumulation to prevent silent metric saturation from breaking candidate ranking and posterior calibration!)*

### 5.3 Master Cross-Vertical Honest Kill List (Do NOT Build / Do NOT Ship as Defaults)

| Category | Rejected / Killed Proposal | Verified Mathematical or Engineering Reason |
| :--- | :--- | :--- |
| **Patents** | `GRAND` / `ORBGRAND` / `SGRAND` core | Active MIT/Maynooth patent family (`US 11,451,247`, `11,381,260`, `11,652,498`); classical OSD/Chase/Trellis match dB & speed cleanly |
| **Patents** | Renamed ranked bit-mask CRC guessing | Structural lookalike to GRAND claims; use systematic OSD / syndrome coset / trellis List-Viterbi instead |
| **Patents** | `Polar` / `PAC` as mandatory short-code engine | Telecom/PAC patent risk for `<= 0.03 dB` difference vs `eBCH(128,64)` OSD / CCSDS `TC-LDPC` / `K=9` WAVA |
| **Ham Radio** | Full Order-4 FT8 OSD as busy-skimmer default | `23×` Order-3 cost on Raspberry Pi; use BP + Order-2/3 + pruned fallback |
| **Ham Radio** | Ungated CRC-14-folded FT8 OSD | Order-3 covers `70.2%` of CRC-14 syndromes; requires explicit $`H_0`$ + evidence gate |
| **Ham Radio** | Non-binary `GF(64)` LDPC for HF QAM data | Only `0.02 dB` AWGN / `0.16 dB` Rayleigh gain over binary BICM for `10×–30×` CPU cost |
| **Ham Radio** | Blind 32-erasure CCSDS `RS(255,223)` | Caused `138 / 1,536` silent wrong frames at 2.0 dB; must cap erasures or score re-encoded Viterbi path |
| **Ham Radio** | OSD on `k >= 256` (`codec2` `(512,256)`) | Negligible rescue (`92→77`) at massive candidate explosion |
| **Ham Radio** | Ungated DMR `BPTC(196,96)` SISO | `100%` of wrong decodes pass parity; `32.6%` pure-noise valid convergence |
| **Optical** | `PDF417` prime-field `GF(929)` | Breaks `GF(2^m)` SIMD uniformity; low ROI |
| **Optical** | Ungated soft QR decoding (syntax + 1000:1 margin only) | `3` wrong payloads passed QR syntax + 1000:1 list margin in 960-scan OpenCV holdout |
| **Optical** | Binary OSD on high-rate QR-L/M or `libcimbar` `RS(155,125)` | `23–34+ µs` for small gain; restrict Binary OSD strictly to low-rate QR-H/Q |
| **Optical** | Koetter–Vardy as primary high-rate RS decoder | Johnson radius barely beats `t` at high rate; keep strictly as optional low-rate QR-H plugin |
| **Wireless** | Blind 2-bit / ungated 4-bit ADS-B Mode S | `55.5×` false-alarm jump (2-bit) / `27.69%` noise accept (blind weight-4); never emit unconfirmed new ICAO tracks |
| **Wireless** | Unconditional 24-bit ADS-B erasure solve | Leaves `0` residual checks; cap burst erasures at `<= 12..16` with corroboration |
| **Wireless** | `2,048`-pt FWHT for POCSAG ML / `32`-pt FWHT for BT ML | Wrong mathematical operation (sum-product vs min-sum!); use reduced syndrome trellis |
| **Wireless** | POCSAG Chase-5 as a signal detector | Exhaustively proved `100%` (`2,048/2,048`) syndrome coverage on random noise |
| **Wireless** | Generic `rtl_433` `CRC-8` / RFID `CRC-5` repair | `CRC-8` drops to `d_min=2` at 128b (`6.25%` 4-bit search false pass); `CRC-5` is `3.1%` per guess |
| **RFID** | Blind EPC `L=16/64` List-Viterbi or RN16 CRC repair | `167 ppm` wrong EPCs at `L=64`; ordinary RN16 has NO CRC and is not a durable identity |
| **RFID** | Claiming 2-read LLR combining squares CRC `P_FA` | False — single combined list test still has `~L/65536` `P_FA`; also never advertise `+41%` monostatic range from `+3 dB` (`r^{-4}` = `+18.9%`!) |

---

### 5.4 Executable 4-Phase PoC & Milestone Roadmap

#### Phase 1 — Core Mathematical, `S=1 B` Cyclic RS & Verification Foundation (Weeks 1–4)
1. **Scaffold `catid/bobcat`** (Apache-2.0, C99 public ABI + C++20 internal multi-ISA TU isolation matching `Cheetah`/`Serval` discipline: `0` baseline SIMD leaks, `0` hot allocations, `0` exceptions/RTTI/LTO).
2. **Ship `bobcat_soft` + `bobcat_verify`:** Fixed-point LLR scaling, QRN impulse-noise estimator, Forney Bayesian posterior + omitted-mass + $`H_0`$ acceptance gate, and `bobcat_result_t` contract.
3. **Ship Track B `S = 1 B` Cyclic RS Engine (`0x11D`, `0x12D`, `0x187` + CCSDS Dual-Basis):**
   - Scalar bit-exact reference + `AVX-512+GFNI`, `AVX2+GFNI`, `AVX2`, and `ARMv8.0-A NEON` kernels (`1W` + `64`-lane batch `riBM`/Chien/Forney + incremental `O(t^2)` GMD + 64-lane Bit-Aware Chase-II with cross-lane dedup + QR Format/Version soft-ML).
   - **Exit Gate:** Bit-exact parity against independent reference on `> 100k` fuzz vectors (including odd parity & beyond-radius inputs); match Astra's Zen 5 prototype targets (`<= 200 ns` 1W `RS(155,125)`, `<= 3.2 µs` batch-64, `<= 4.2 µs` full soft-Chase); clean C drop-in shim for `libcorrect`/`libfec` + `libcimbar` PoC benchmark.

#### Phase 2 — Small-Block Soft-ML, Trellis & Ham Radio Flagship Primitives (Weeks 5–9)
1. **Exact Branchless `Golay(24,12)` (`0xC75` Turyn/Hexacode ML)** + **Reduced Syndrome Trellises** (`POCSAG eBCH(32,21)`, `BT (15,10)`, `CCSDS BCH(63,56)`, `GPS [30,24,4]`).
2. **SIMD Convolutional Trellis Engine (`bobcat_trellis`):** `K=4` (BLE Coded PHY + `S=8` combiner), `K=5` (`M17` 4-bit 1-register ACS + LSF `L=8` adaptive serial List-Viterbi), `K=7` (CCSDS + re-encode-scored `RS(255,223)` wrapper), **`K=9` 4-pass Tail-Biting WAVA**, plus **FM0 & Miller-$`M`$ MLSE**.
3. **Packed-SIMD `GF(2)` RREF & OSD (`bobcat_gf2` + `bobcat_osd`, Orders 1–3):** `eBCH(128,64)` / `(64,24)`, QR Ver 1-H/2-H low-rate Binary OSD, `IL2P` 15B header OSD, `libcimbar` bit-erasure solver.
4. **Graph-Tuned Quantized Layered Min-Sum LDPC (`bobcat_ldpc`):** `FT8/FT4 (174,91)`, `MSK144 (128,80)`, `FST4 (240,101)/(240,74)`, `CCSDS (128,64)/(256,128)` (with BP-ordered OSD-2/3!), and `codec2` `HRA_56_56`/`HRA_112_112`/`(256,128)`.
5. **Exit Gate:** Verify every dB curve (at **fixed wrong-accept rate `P_FA <= 10^-6`**!) and real Zen 5 + Raspberry Pi 4/5 ARMv8 NEON cycle benchmarks.

#### Phase 3 — High-Impact Upstream Integration Demos & Open `VARA HF` Killer Profile (Weeks 10–14)
1. **Ham Radio Flagship Demos:**
   - **`Project Mercury` / `FreeDATA` HF FEC Core:** Patent-free rate-compatible binary QC-LDPC IR-HARQ (systematic-repeat + fresh parity) + QRN symbol-noise LLR estimator + `K=9` WAVA / `eBCH(128,64)` control frames, benchmarked over standardized Watterson CCIR Good/Moderate/Poor + QRN test suites!
   - **`kgoba/ft8_lib` & `WSJT-X` Drop-In Benchmark:** Demonstrate `20×–100×` faster BP+OSD-2/3 on real recorded crowded 20m WAV captures on x86 and Raspberry Pi 4/5.
   - **`M17-Project/libm17`, `daniestevez/gr-satellites`, & `wb2osz/direwolf` (`IL2P`/`FX.25`)** clean PRs / adapters.
2. **Optical Flagship Demos:**
   - **`sz3/libcimbar` PR:** Drop-in `bobcat` batch-64 + bit-erasure RS replacing scalar `libcorrect` (`> 100×` RS speedup + glare rescue!).
   - **`zxing-cpp` / `quirc` Soft-QR Plugin Demo:** End-to-end camera-blur & glare benchmark showing verified gated recovery gains with `0` false QR payloads!
3. **Wireless SDR Demos:** `multimon-ng` soft POCSAG discriminator adapter, raw-IQ BLE Coded PHY adaptive List-Viterbi receiver, and `gr-gen2-rfid` FM0/Miller MLSE (keeping ADS-B multi-bit & EPC list reconstruction strictly in opt-in experimental channels until `>= 3×10^7`-trial / real-capture integrity gates pass!).

#### Phase 4 — Optional Specialist Extensions (Post-v1.0)
- `DMR` `BPTC(196,96)` gated Pyndiah SISO TPC & `P25` NID `BCH(63,16)`.
- `Q65` `GF(64)` FWHT non-binary BP.
- Optional finite-multiplicity Koetter–Vardy plugin for low-rate QR-H (`RS(44,16)`) and `JT65` (`RS(63,12)`), plus Aztec `GF(2^6..2^12)` and `ISO 14443-A` product-code research primitive.
