# `catid/bobcat` — Merged Astra + Carbon First-Principles Research, Verified Benchmarks & `BOBCAT_1.0` Architecture Blueprint

- **Synthesized Sources:** Independent blind investigations `RESEARCH_ASTRA.md` (`Astra-6.3-persistent`, `> 1,000` algebraic, Monte Carlo, OpenCV, and compiled Zen 5 `AVX-512+GFNI` hardware experiments on `ripper`) and `RESEARCH_CARBON.md` (`Carbon`, independent Monte Carlo, exact distance enumeration, microarchitecture & patent audit on `ripper`).
- **Target Repository:** `catid/bobcat` (`BSD-3-Clause OR Apache-2.0` dual-permissive license, strict zero-allocation C99 ABI + C++20 multi-ISA internals across `AVX-512+GFNI`, `AVX2+GFNI`, `AVX2`, `SSSE3`, `ARMv8.0-A NEON`, `WASM SIMD128`, and `Scalar`).
- **Evidence Tags Used Throughout:**
  - **`[Exact]`** — Algebraic proof, exhaustive codeword/syndrome enumeration, or exact numerical converse integration.
  - **`[HW-Measured]`** — Compiled native Zen 5 (`AMD Ryzen Threadripper PRO 9985WX`, `AVX-512+GFNI` / `AVX2`, `RDTSC` + `perf_counter_ns`) timings on `ripper`, benchmarked head-to-head against installed `libZXing.so.2.2.1` and compiled `quirc` C scalar routines.
  - **`[Sim]`** — Reproducible Python 3.12 / NumPy Monte Carlo simulations (`AWGN`, `BI-AWGN`, `8-FSK`/`4-FSK`/`GFSK`, Watterson 2-ray HF fading + `QRN` impulses, and `OpenCV` synthetic camera QR pipelines).
  - **`[Model]`** — Cycle and instruction-throughput models (including `ARMv8.0-A NEON` Raspberry Pi 4 @ `1.5 GHz` and Raspberry Pi 5 @ `2.4 GHz` projections).

---

## 1. Executive Synthesis: Portfolio Slot, Unifying Thesis & Discrepancy Reconciliation

### 1.1 Zero-Overlap Fit Within the `purrfec.com` Six-Cat Portfolio

Every existing `catid` library operates on **multi-byte packet/shard erasures (`S >= 64 B` to `GiB`) or set reconciliation**:

| Library | Domain & Wire Granularity | Core Algebraic Engine | Boundary vs. `catid/bobcat` |
| :--- | :--- | :--- | :--- |
| **`Cheetah`** | Block storage & checkpoint RS (`S = 64 B .. GiB`, `K` up to `16.7M`) | Subfield-Collapsed Tower-LCH FFT (`0x11D`), `2e + s <= R` shard healing | Requires multi-byte SIMD strips; non-cyclic wire format cannot decode `S = 1 B` ISO QR/DataMatrix/CCSDS codewords or bit-level soft `LLR`s |
| **`Wirehair V3`** | Rateless block fountain (`S >= 7 B`, `K <= 262,144`) | Sparse binary peeling + `M4RI` + `48`-row `GF(2^64)` matrix pencil | Hard packet erasures only; `S = 1 bit` collapses SIMD amortization |
| **`Serval`** | Causal sliding-window streaming packet FEC (`v1` + `v2`) | Subspace-Cauchy + `R4`/`R6` rolling DFT + `M2-DEC` `GF(2^32)` RREF + `T32` | Packet-layer erasure streaming; serves as an optional *outer* frame-erasure layer (`6 B` short absolute header) above `Bobcat` HF ARQ |
| **`Lynx`** | Repair-optimal distributed storage (`4 KiB` extents) | `Clay101` MSR, `Flat-T16`, `LRC300/301`, `r = 6` exact-MDS CLAY | Storage-cluster NVMe & network rebuild bandwidth |
| **`Ocelot`** | 1-RTT rateless set reconciliation (`4..32 B` keys) | `L1D` radix-slab `RIBLT` + `GF(2^64)` `PAIR3` + `Z/2^128Z` VTC | Unordered key-set diffing, not physical/optical symbol decoding |
| **`Bobcat`** | **Physical-layer & optical short-frame ECC (`n <= 256 B` / `<= 2,048` bits, `S = 1 bit .. 1 byte`)** | **Patent-free `OSD`, `Chase-II`, `GMD`, `List-Viterbi` / `WAVA`, Turyn `Golay` ML, Graph-Tuned `QC-LDPC`, `Pyndiah TPC`, `GFNI` `S = 1 B` Cyclic RS + `bobcat_verify` Posterior Gate** | **Owns the corrupted-symbol RF, ham radio, barcode, satellite, aviation, BLE & RFID physical layer** |

### 1.2 The Unifying Architectural Pillar: *"Recoverability Is NOT Trustworthy Acceptance"* (`bobcat_verify`)

Both independent reports converged on the same structural opportunity — **95% of deployed OSS receivers slice soft camera/radio samples hard to `{0, 1}` before FEC, leaving `+1.5 to +4.8 dB` of zero-transmitter-change link margin on the table** — while Astra's cross-vertical false-acceptance audit established the **#1 mandatory safety rule** of the library:

> [!IMPORTANT]
> **Raw list/soft recoverability without calibrated posterior verification silently fabricates valid-syndrome garbage across every vertical:**
> 1. **QR Codes (`0` outer CRC, `960`-scan OpenCV holdout `[Sim]`):** Unchecked best-metric soft RS emitted `114` wrong payloads; **`3` wrong payloads passed ALL ISO QR bitstream syntax checks (mode, char count, terminator, `0xEC/0x11` pad bytes) AND a `1,000:1` relative list likelihood margin**, caught *only* by an absolute LLR-evidence gate.
> 2. **FT8 `CRC-14` Folding (`LDPC(174,91)` `[Exact + Sim]`):** Order-3 bit-flip patterns cover **`11,503 / 16,384` (`70.2%`)** of all `CRC-14` syndromes (`Order-4`: `16,383 / 16,384 = 99.994%`). Even a `99:1` winner-to-runner-up likelihood ratio passed `414 / 32,768` (`1.26%`) pure-noise frames until an explicit **no-signal ($`H_0`$) likelihood prior** cut false accepts to **`0 / 32,768`**.
> 3. **CCSDS `K = 7` + `RS(255,223)` (`2.0 dB` `[Sim]`):** Blindly extending ranked byte erasures from `16` (`0` wrong, `172` clean erasures) to `32` produced **`138 / 1,536` (`9.0%`) silent corrupted telemetry frames** — cured `100%` (`0` wrong) only when re-encoding the RS candidate through the `K = 7` trellis and verifying Euclidean soft path metric.
> 4. **DMR `BPTC(196,96)` (`[Sim]`):** `100%` (`91 / 91`) of wrong soft-SISO decodes at `3.0 dB` satisfied every row and column Hamming parity check, and `32.6%` (`5,340 / 16,384`) of pure-noise inputs converged to valid product codewords.
> 5. **POCSAG `eBCH(32,21)` (`[Exact]`):** Exhaustive check of all $`\binom{32}{5} = 201{,}376`$ 5-bit sets proves `Chase-5` covers **`2,048 / 2,048` (`100%`)** of syndromes on random noise.
> 6. **ADS-B Mode S `CRC-24` (`[Exact + Sim]`):** Blind 2-bit correction inflates noise syndrome collisions **`55.5x`** over 1-bit (`3.705e-4` vs `6.676e-6`), and blind weight-4 search accepts **`27.69%`** of noise triggers.
> 7. **EPC Gen2 UHF RFID `CRC-16` (`[Sim]`):** Blind `L = 64` `FM0` List-Viterbi hallucinated **`5 / 30,000` (`167 ppm`)** false warehouse SKUs (`976 ppm` on pure noise).

Consequently, **`bobcat_verify`** is not an optional post-filter — it is **co-designed into every `Bobcat` decoder** via Forney's (1968) calibrated Bayesian posterior & omitted-mass bound plus an explicit $`H_0`$ no-signal hypothesis (§5.2).

### 1.3 Rigorous Reconciliation of All Astra vs. Carbon Discrepancies

| Technical Point | `RESEARCH_CARBON.md` | `RESEARCH_ASTRA.md` | Verified Reconciled Ground Truth |
| :--- | :--- | :--- | :--- |
| **1. `ADS-B Mode S` `112`-bit `CRC-24` (`0x1FFF409`) Minimum Distance** | Checked weights `1..4` (`wt3 = 0, wt4 = 0`), reporting lower bound `d_min = 5`. | Exhaustive dual weight enumerator: `A_0 = 1, A_6 = 224, A_8 = 57,405`, witness `{0, 1, 34, 57, 81, 107}` -> **`d_min = 6`**. | **`[Exact]` `d_min = 6` (`A_6 = 224`).** Re-verified on `ripper`: `popcount(0x1FFF409) = 16` is even, so $`(1 + x) \mid g(x)`$ forces **all** nonzero codewords to have even weight (`A_1 = A_3 = A_5 = 0`), and $`1 + x + x^{34} + x^{57} + x^{81} + x^{107} \equiv 0 \pmod{\mathtt{0x1FFF409}}`$. Under strict Forney + $`H_0`$ integrity gating, realistic ADS-B gain is **`+0.27 to +1.13 dB`** (plus `<= 12..16`-bit FRUIT burst erasure rescue). |
| **2. Pure-CRC Soft Repair vs. `GRAND` Patent Anti-Lookalike Boundary** | Used reliability-ordered `p = 10` bit-flip `CRC-24` syndrome search ("Soft-PPM Chase"). | Warned that ranking additive noise masks over a raw CRC is structurally a **`GRAND`/`ORBGRAND` patent lookalike** (`US 11,451,247` / `11,381,260` / `11,652,498`). | **Adopt Astra's strict anti-lookalike rule:** Never implement ranked additive noise-mask guessing. All short/CRC decoders use **code-structured systematic `GF(2)` `OSD` (1995)**, **restricted `GF(2)` linear erasure/coset elimination**, **reduced syndrome trellises (1978)**, or **state-space `List-Viterbi` (1994)**. |
| **3. `POCSAG eBCH(32,21)` & Classic BT `(15,10)` Exact Block ML** | Used `64`-trial `Chase(p = 6)` (`+2.0 dB` verified). | Proved `14,972`-branch (`POCSAG`) and `220`-branch (`BT`) **reduced syndrome trellises** give exact min-sum block ML (`+1.97 dB` / `+1.90 dB`), whereas FWHT computes sum-product bit-MAP. | **Ship Reduced Syndrome Trellis ML** (`~200 ns`, exact block ML, `0` suboptimal list misses) for `POCSAG`, `BT (15,10)`, `CCSDS BCH(63,56)` (16-coset), and `GPS [30,24,4]`, reserving `64`-pt SIMD `FWHT` strictly for **`Q65` `GF(64)` non-binary BP**. |
| **4. QR Binary-Image `OSD-2` Scope & Rate Cutoff** | Proved `+4.8 dB` vs Hard-BM (`+3.7 dB` vs Byte-GMD) on `QR V1-H RS(26,9) = [208,72]_2`; proposed as general Stage-2 fallback. | Independently proved **`+4.31 dB` @ 1% BLER** on `V1-H` in **`5.49 µs` (`[HW-Measured]` Zen 5)**, and measured `23.4–34.2 µs` blowup on high-rate `V1-L` / `RS(155,125)`. | **Gate Binary `OSD-2` strictly on low-rate blocks (`k_bits <= 128`, e.g. `QR-H/Q` & `IL2P` 15B header)**; use **`1.35–3.93 µs` 64-lane lockstep `GMD + Bit-Aware Chase-II`** (plus `GF(2)` bit-erasure solve on `libcimbar` glare) for medium/high-rate RS. |
| **5. `FT8 LDPC(174,91)` `OSD` Depth & Sensitivity Framing** | Proposed `OSD-3/4` for crowded HF & RPi (`+0.5–1.2 dB`). | Proved `OSD-4` costs **`23x` `OSD-3`** on RPi NEON; sensitivity gain is **`+0.5–1.5 dB` vs BP-only `ft8_lib`**, while vs `WSJT-X` deep mode the true win is **`20x–100x` speed**. | **Default to `SIMD BP (12.6 µs) -> BP-ordered OSD-2 (107 µs) -> pruned OSD-3`** (keeping pruned `OSD-4` opt-in for single EME/DX signals) and state both benchmarks transparently. |
| **6. UHF RFID `EPC Gen2` Range Scaling & `RN16`** | Proved `+3.0 dB` 2-state `FM0` Viterbi (`0x` `CRC-16` FA inflation); translated `+3 dB` via one-way $`r^{-2}`$ (`+41%`) and mentioned `RN16` gating. | Proved `+3.54 dB` `FM0` / `+1.16 dB` `Miller` MLSE + posterior-gated `L = 16` (`+1.55 dB` @ `10^-6`); noted monostatic $`r^{-4}`$ (`+18.9%`) vs bistatic $`r^{-2}`$ (`+41%`) and that `RN16` has no CRC / is per-round ephemeral. | **Report monostatic (`r^{-4}`, often forward-link wake-up limited) vs. bistatic/DRM (`r^{-2}`) physics explicitly**, forbid `RN16` identity/CRC assumptions, and cap `FM0/Miller` list size at **`L <= 16` under `bobcat_verify` posterior gating**. |

---

## 2. Track 1 — `S = 1 Byte` `AVX-512+GFNI` Batch Cyclic RS & Soft-Decision 2D Optical Engine (`QR`, `DataMatrix`, `Aztec`, `libcimbar`, `CCSDS`)

### 2.1 Verified 1-Instruction `VGF2P8AFFINEQB` Field & Dual-Basis Isomorphisms (`[Exact + HW-Measured]`)

Hardware `VGF2P8MULB` multiplies over AES `GF(256)` (`0x11B`). On Zen 5 (`ripper`), `vgf2p8mulb`, `vgf2p8affineqb`, and `vgf2p8affineinvqb` all measure **`2.05–2.11 cycles` latency** and **`0.51–0.53 cycles` reciprocal throughput** (`2` instructions/cycle). A **single `VGF2P8AFFINEQB`** instruction maps every standard barcode/comms `GF(256)` polynomial — **including CCSDS Berlekamp dual-basis!** — to `0x11B` on ingress and back on egress (verified exhaustively across all `65,536` byte pairs):

| Standard & Ecosystem | Field Polynomial & Basis | Verified `64-bit` `GF(2)` Matrix (`<-> 0x11B` AES) |
| :--- | :--- | :--- |
| **ISO QR / `libcimbar` / `FX.25` / `IL2P`** | `0x11D` (`fcr = 0` QR; `fcr = 1` `libcimbar`/`FX.25`) | Self-inverse (`0xff5533110f050301` row-MSB / `0xffaacc88f0a0c080` P1 bit-order) |
| **ISO DataMatrix ECC 200 & Aztec-8** | `0x12D` (`fcr = 1`, blocks up to `RS(243, 175)`) | `Fwd -> AES`: `0xf718155f1019300f` · `AES -> Inv`: `0xd2190a08486c6144` |
| **CCSDS 131.0-B Standard Basis** | `0x187` (`fcr = 112`, `prim = 11`) | `Fwd -> AES`: `0x9f829abc34466cb8` · `AES -> Inv`: `0x8dfe88e4e27a56fc` |
| **CCSDS 131.0-B Berlekamp Dual-Basis** | `0x187` (on-air dual basis, `RS(255, 223)`) | **Composed 1-op map:** `Dual -> AES`: `0xf7fbd03d910e678e` · `AES -> Dual`: `0x5123cccfe1bb45a0` |

**Core `bobcat_rs1b` Kernel Innovations:**
1. **Single-ZMM `49-Byte` Padded `riBM` with Free Forney Evaluator (`[HW-Measured]`):** Reformulated Inversionless Berlekamp–Massey (`riBM`) for `2t <= 32` fits its entire working state inside **`49` bytes (one `%zmm` register)**, performs **zero field inversions** during key-equation iteration, and leaves a **pre-scaled Forney error-evaluator polynomial** directly in its low byte lanes.
2. **64-Lane Lockstep Single-Codeword `GMD + Bit-Aware Chase-II` (`[HW-Measured]`):** Beyond throughput-batching `64` distinct `libcimbar`/telemetry codewords (`1` per ZMM lane), `Bobcat` can fan **64 soft bit-flip/erasure hypotheses of a SINGLE damaged QR codeword** across the `64` ZMM lanes in lockstep — sharing initial syndrome evaluation, collapsing duplicate converged codewords across lanes, and scoring survivors through `bobcat_verify` in **`1.35–3.93 µs` total**!
3. **GFNI-Free `AVX2`, `ARMv8.0-A NEON`, and `WASM SIMD128` Paths:** Uses `vpshufb` / `vtbl` / `i8x16.swizzle` nibble LUTs for fixed-root syndromes & Chien search paired with tower/bit-sliced cross-lane `riBM` multiplies (`0` baseline SIMD leaks).

### 2.2 Compiled Zen 5 Hardware Shootout vs. `libZXing 2.2.1` & `quirc` (`[HW-Measured]`)

Measured on `ripper` (`AMD Ryzen Threadripper PRO 9985WX`, `AVX-512+GFNI`, bit-exact across `126,096` verification slots including `58` equidistant ties):

| Codeword Profile `(n, k)` (`2t`) | `libZXing 2.2.1` Hard | `quirc` Scalar C Hard | **`bobcat` 1-Word Hard** | **`bobcat` Batch-64 (`/word`)** | **`bobcat` Nested GMD** | **`bobcat` Full 64-Trial Soft** | Verified Speedup vs. `libZXing` |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | :--- |
| **QR 1-L `(26, 19)` (`7`)** | — | `2,085 ns` | **`58.7 ns`** *(AVX2 `50.0 ns`)* | **`~3.1 ns`** | **`53.5 ns`** | — | **`35.5x`** 1W vs `quirc` |
| **QR 2-M `(44, 28)` (`16`)** | `5,559 ns` | `6,009 ns` | **`94.4 ns`** (`432 cyc`) | **`11.8 ns`** (`758 ns`/64) | **`140.5 ns`** | **`1,351 ns`** (`1.35 µs`) | **`59x` 1W · `471x` batch · `4.1x` FULL SOFT > hard!** |
| **QR 7-M `(49, 31)` (`18`)** | `6,312 ns` | `7,183 ns` | `~105 ns` | **`15.2 ns`** (`970 ns`/64) | **`157.8 ns`** | — | **`415x`** batch |
| **QR 10-L `(86, 68)` (`18`)** | `8,159 ns` | `10,905 ns` | `~145 ns` | **`21.8 ns`** (`1.40 µs`/64) | **`186.8 ns`** | — | **`374x`** batch |
| **DataMatrix `(60, 36)` (`24`)** | `9,817 ns` | — | **`124.2 ns`** (`574 cyc`) | **`28.7 ns`** (`1.84 µs`/64) | **`217.1 ns`** | — | **`79x` 1W · `342x` batch** |
| **DataMatrix `(98, 62)` (`36`)** | `20,859 ns` | — | **`196.0 ns`** (`915 cyc`) | `~48.0 ns` | **`374.6 ns`** | — | **`106x` 1W** |
| **DataMatrix `(243, 175)` (`68`)** | — | — | **`432.8 ns`** (`2,194 cyc`) | `~176.0 ns` | — | — | Max ECC200 block `< 0.44 µs` |
| **`libcimbar` `(155, 125)` (`30`)** | `22,184 ns` | `27,624 ns` | **`192.4 ns`** (`892 cyc`) | **`42.5 ns`** (`2.72 µs`/64) | **`368.2 ns`** | **`3,930 ns`** (`3.93 µs`) | **`115x` 1W · `522x` batch (`3.65 GB/s`) · `5.6x` SOFT > hard!** |
| **CCSDS `(255, 223)` (`32`, dual)** | `33,539 ns` | `28,834 ns` | **`225.9 ns`** (`1,052 cyc`) | **`106.7 ns`** (`6.83 µs`/64) | **`422.4 ns`** | **`10.81 µs`** | **`148x` 1W · `314x` batch (`2.39 GB/s`)** |

### 2.3 Multi-Regime Soft Optical Cascade (`QR`, `DataMatrix`, `libcimbar`)

1. **Dual-Copy Header Soft-ML (`QR Format BCH(15,5)` $`d_{\min} = 7`$ & `Version (18,6)` verified $`d_{\min} = 8`$ `[Exact + Sim]`):** Combining both printed header copies in soft LLR space before running RS recovers **`99,983 / 100,000`** noisy headers vs **`93,919 / 100,000`** for sequential hard fallback.
2. **Medium/High-Rate Blur + Glare (`QR-L/M`, `DataMatrix`, `1.35 µs` 64-Lane `GMD + Bit-Aware Chase-II` `[Sim + OpenCV]`):**
   - On `QR Ver 2-M RS(44,28)`, localized glare tolerance doubles from **`10.7% -> 23.5%` (`2.20x` damaged area)** and blur improves **`+0.72 dB`**.
   - **Real `OpenCV` (`cv::QRCodeDetector`) End-to-End Holdout (`960` degraded synthetic scans `[Sim]`):** Stock OpenCV decoded `286` images (`408` failed quads). Gated soft-RS rescued **`+151`** failed scans directly, and pairing finder/timing grid refinement + all-40-version soft search + `bobcat_verify` 24-bit evidence gate rescued **`+231` (`+80.8%` more total decoded QR codes, `0` false payloads!)**.
3. **Low-Rate QR Breakthrough (`QR-H/Q` `k_bits <= 128` — Packed-SIMD Binary-Image `OSD-2` `[Exact + Sim + HW-Measured]`):**
   - Expanding `QR Ver 1-H RS(26, 9)` (`0x11D`) into its exact `[208, 72]_2` binary linear image prevents scattered single-module camera blur flips from killing distinct `GF(256)` bytes:
     - **1% BLER crossing (`[Exact + Sim]`):** Hard `RS(26,9)` requires **`7.86 dB`**; gated **Binary `OSD-2`** crosses at **`3.55 dB` (`+4.31 dB` gain; `99.87%` recovery at `4.0 dB` where Hard-BM fails `98.88%`)**!
     - **Zen 5 Measured Latency (`[HW-Measured]`):** Packed-SIMD `72 x 208` `GF(2)` RREF + all `2,629` Order-2 candidates completes in **`5.49 µs` (`25,509 cycles`)**.
   - *(Optional Phase-4 plugin:* finite-multiplicity **Koetter–Vardy** on `QR Ver 2-H RS(44,16)` blur achieved **`68.0%` vs `45.7%`** for 6-byte Chase `[Sim]`.)
4. **`libcimbar` 4-Color Bit-Erasure Linear Glare Solver (`[Sim]`):**
   - Solving *only* the glare-saturated bit positions via `GF(2)` elimination on the `240`-bit parity-check matrix of `RS(155, 125)` expands recoverable screen glare area from **`5.5% -> 19.25%`** (**`15.57%`** while reserving `48` check bits for integrity verification), with `100%` backward wire compatibility!
5. **Upstream Hygiene Notes:** Flag vendored `quirc`'s Ver 10-L extra-data-byte indexing mismatch (`128/128` samples) and support both `ZXing` `144x144` DataMatrix parity-interleaving conventions via explicit layout descriptors. **Kill `PDF417` `GF(929)`** (prime field, zero `GFNI` synergy).

---

## 3. Track 2 — Flagship Ham Radio, Digital Voice, Open `VARA HF` Killer & AMSAT/CubeSat

### 3.1 Weak-Signal HF / VHF / EME (`WSJT-X`, `JS8Call`, `kgoba/ft8_lib`, `OpenWebRX` / `Red Pitaya` Skimmers)

- **`FT8 / FT4` `LDPC(174, 91)` (`77` msg + `14` CRC, `83` checks), `MSK144` `LDPC(128, 80)`, & `FST4` `LDPC(240, 101)/(240, 74)` (`[Exact + Sim + Model]`):**
  - The `91 x 174` binary matrix occupies **`2,184 B` (`< 2.2 KiB` L1D)**. Vectorized layered min-sum BP runs in **`12.57 µs` (`7.2 Mbps`)**; lockstep Gray-code `OSD-2` (`4,095` pairs on `83`-bit parity words + `int16` LLR delta) takes **`107.5 µs`** (`6.3 µs` on `(128,64)`, `8.4 µs` on `MSK144`-class `(128,90)`, `14.1–19.7 µs` on `FST4`).
  - **Honest Dual Benchmark Framing:**
    1. Against **`kgoba/ft8_lib`** (BP-only, zero OSD): `Bobcat` SIMD `BP + OSD-2/3` delivers **`+0.5 to +1.5 dB` genuine weak-signal sensitivity gain** on embedded/RPi/WebSDR receivers.
    2. Against **`WSJT-X` Fortran Deep Mode** (already near-ML on isolated AWGN signals; `~2.8 dB` remaining gap is non-coherent 8-FSK symbol phase loss): `Bobcat` delivers **`20x–100x` faster CPU execution**, allowing Raspberry Pi 4/5 field stations and 16-band contest skimmers to run **unthrottled multi-pass signal subtraction + deep `OSD-2/3`** inside the `15 s` / `7.5 s` turnaround deadline!
  - **`CRC-14` Folding (`k = 91 -> 77`) Rule:** Cuts `OSD-3` TEPs by **`39.4%`** (`125,672 -> 76,154`), **but** consumes `CRC-14` as an independent post-check (`Order-3` already spans `70.2%` of `CRC-14` syndromes) — permitted **only** behind `bobcat_verify`'s explicit $`H_0`$ no-signal gate + callsign/grid grammar validation. Keep full `OSD-4` (`23x` `OSD-3` NEON cycles) off by default on busy skimmers.
- **`Q65` `GF(64)` `QRA64` Non-Binary BP (`[Exact]`):** Verified `64-bit` split-product affine maps (`0x41c2840810200000` / `0x8183061c2840000` across all `4,096` pairs) accelerate `64`-point SIMD `FWHT` check-node transforms (`O(q \log q)`) for EME/ionospheric-scatter Doppler flutter.

### 3.2 Digital Voice (`M17`, `FreeDV` / `codec2`, `DMR`, `P25`)

1. **`M17` & `AX100` Exact Branchless Soft-ML `Golay(24, 12)` (`0xC75`, $`d_{\min} = 8`$ `[Exact + Sim + Model]`):**
   - Verified `6 x 4` Hexacode/Turyn bit permutation across all `4,096 / 4,096` codewords and `1,024` random LLR trials:
     `[2, 3, 1, 0], [6, 18, 4, 15], [12, 13, 19, 9], [11, 10, 16, 21], [7, 22, 20, 8], [5, 14, 23, 17]`.
   - **Sensitivity:** **`+1.9 to +2.2 dB`** over hard 3-error decoding (`3.12 dB` vs `5.00 dB` at 1% WER; `4.0 dB` vs `6.2 dB` at `0.15%` WER).
   - **Latency (`[Model]`):** **`19.9 ns`** (`AVX-512` Turyn) / **`39.8 ns`** (`AVX2`) / **`106.2 ns`** (`Raspberry Pi 5 NEON`) / **`170.0 ns`** (`Raspberry Pi 4 NEON`), 100% branchless!
2. **`M17` `K = 5` 1-Register Soft-Viterbi + LSF `CRC-16` List-Viterbi (`[Sim + Model]`):**
   - All `16` trellis states fit in **one `128-bit` SIMD register (`16 x int8_t`)**; `4-bit` quantized LLRs match `fp32` within `0.08 dB` (`214` vs `206` fails vs `2,144` hard!) at `22 cyc/bit` (**`145 Mbps` Zen 5 / `109 Mbps` Pi 5 / `68 Mbps` Pi 4**).
   - `L = 8` adaptive List-Viterbi on Link Setup Frames cuts `3.75 dB` failures **`855 -> 52 / 8,192` (`+0.95 to +1.24 dB`)** behind posterior margin check.
3. **`FreeDV` / `drowe67/codec2` (`[Exact + Sim]`):**
   - Direct audit of installed `codec2 1.2.0` matrices found explicit low-weight codewords (`wt = 4` `[34,103,104,111]` in `HRA_56_56`; `3` `wt = 5` words in `HRA_112_112`) and graph-specific min-sum scaling (**`7/8` required for `HRA_112_112`** vs **`3/4` for CCSDS**). `BP + OSD-2` cuts `(256, 128)` `2.0 dB` failures by **`67%` (`369 -> 122`)** (cap `OSD` at `k <= 128`, skipping `(512, 256)` and `(504, 396)`). Target **`FreeDV DATAC0/1/3/4/13` & control headers** (neural `RADE` handles raw speech separately).
4. **`DMR BPTC(196, 96)` Pyndiah SISO TPC & `P25 NID BCH(63, 16)` (`[Exact + Sim]`):**
   - Pyndiah SISO on `(15,11) x (13,9)` gains **`+2.8 to +3.3 dB`** over hard row/col (`dsd-fme` / `MMDVM`), **strictly gated** by burst sync + outer DMR CRC/Color-Code + `bobcat_verify` (`32.6%` pure-noise product convergence otherwise!). `P25 NID BCH(63, 16)` (`0xCD930BDD3B2B`) has verified exact **`d_min = 23`**.

### 3.3 The Open-Source `VARA HF` Killer (`Rhizomatica/mercury`, `DJ2LS/FreeDATA`, `ARDOP-NG`, `wb2osz/direwolf`)

Proprietary Windows-only `VARA HF` dominates Winlink HF because legacy open modes (`ARDOP`, `AX.25`/`FX.25`) rely on hard-decision RS (`+3.23 dB` worse in AWGN and **`+6.7 to +7.6 dB` worse in 2-ray HF Watterson fading** `[Sim]`). `Bobcat` provides a **100% patent-free, Watterson- and `QRN`-hardened HF FEC + Type-II `IR-HARQ` stack**:

1. **#1 Practical HF Lever — Per-Symbol `QRN` Impulse-Noise Variance LLR Preprocessor (`[Sim]`):**
   Atmospheric lightning crashes (`QRN`) inject non-Gaussian outliers into OFDM symbol intervals that poison uniform-variance LDPC belief propagation. Estimating per-symbol noise variance + Huber/erasure clamping slashed 2-round `3.0 dB` HF impulse failures **`414 -> 63 / 1,024` (`6.6x` fewer failures!)**.
2. **Ultra-Short Control / ARQ ACK Tier (`(128, 64)` & `(64, 24)` vs. Exact `1.71 dB` PPV Metaconverse @ 1% FER `[Exact + Sim + Model]`):**
   - **`eBCH(128, 64)` (`0x89`) + `OSD-3` (GREEN):** **`2.05 dB`** (`0.34 dB` from PPV converse; `6.3 µs` `OSD-2` / `99.1 µs` `OSD-3` AVX-512; `(64, 24)` `eBCH + OSD-3` reaches **exact empirical ML**).
   - **CCSDS `TC-LDPC(128, 64)` `BP + OSD-3` (GREEN):** **`2.09 dB`** (statistically tied with `eBCH`, standard matrix).
   - **`K = 9` (`256`-state) 4-Pass Tail-Biting `WAVA` (GREEN):** **`2.14 dB`** in **deterministic bounded time: `4.16 µs` (`AVX-512`), `7.36 µs` (`AVX2`), `18.3 µs` (`Pi 5 NEON`), `29.4 µs` (`Pi 4 NEON`)**!
   - *(Physical floor note:* at `-14 dB` SNR in `2.3 kHz`, Shannon capacity is `~130 bit/s`, requiring `>= 1.12 s` raw waveform energy per `64`-bit control ping.)
3. **Bulk HF OFDM Data Tier (`k = 128 .. 2,048`, rates `1/4 .. 7/8` `[Exact + Sim]`):**
   - **Binary Rate-Compatible Protograph `QC-LDPC` Type-II `IR-HARQ` with Systematic-Repeat + Fresh Parity:** On 2-ray frequency-selective fading, sending *both* repeated systematic bits and fresh parity on HARQ round 2 beat parity-only retransmission (`91` vs `130` fails at `2 dB`; `57` vs `74` at `3 dB`). On Gray-mapped `16/64-QAM`, binary BICM trails full `GF(64)` symbol metrics by only **`0.02 dB` (AWGN) / `0.16 dB` (Rayleigh)** while saving **`10x–30x` CPU**!
   - **Optional Multi-Frame Outer Erasure Layer:** Compose cleanly with **`catid/serval`'s `6 B` short absolute causal header** to ride through multi-second `QSB` fade blackouts without ARQ stalls.
4. **Drop-In `wb2osz/direwolf` Packet Radio Upgrades (`[Sim]`):**
   - **`IL2P` `15-Byte` Header Binary `OSD-2`:** **`+2.3 to +2.5 dB`** (`3.40–3.61 dB` vs `5.93 dB` hard at 10% WER; pin exact `fcr` conformance vectors since `fcr = 0` vs `1` shifts $`A_4`$ `2,360 <-> 320`).
   - **`FX.25` / `IL2P` Payload RS + `QRN` Impulse Erasure Flagging** (plus gated soft-NRZI repair on legacy `16-bit` CRC `AX.25`).

### 3.4 AMSAT & CubeSats (`daniestevez/gr-satellites`, `SatDump`, Replacing `libfec` / `libcorrect`)

- **`CCSDS RS(255, 223)` (`0x187` dual-basis, `225.9 ns` 1W / `106.7 ns/W` batch-64) + `K = 7` `32`-Path List-Viterbi (`[HW-Measured + Sim]`):** Delivers **`+0.3 to +0.7 dB`** free concatenated downlink margin **paired with mandatory `K = 7` re-encoded Euclidean path verification** (`0 / 1,536` silent wrong telemetry frames vs `138` on blind 32-erasure RS!).
- **`CCSDS` Uplink Telecommand (`[Exact + Sim]`):** **`TC-LDPC(128, 64)` `BP + OSD-2/3`** gains **`> 1.0 dB`** over flooding BP (`2.09 dB` @ 1% FER); **`TC-LDPC(256, 128)`** uses **BP-reliability-ordered `OSD-2`** (`172 -> 30 / 768` misses without Order-3 explosion); **`BCH(63, 56)` 16-coset Soft-ML** gains **`+1.62 dB`** (`4.90` vs `6.52 dB`).

---

## 4. Track 3 — Aviation `ADS-B`, `POCSAG`, `BLE` / Bluetooth & `RFID / NFC` Receiver Upgrades

| Protocol & Target OSS | Verified Code Geometry | `Bobcat` Zero-TX-Change Receiver Architecture | Verified Gain & Mandatory Safety Gate |
| :--- | :--- | :--- | :--- |
| **ADS-B Mode S `112-bit` DF17/18** (`wiedehopf/readsb`, `dump1090`) | `[112, 88]` `CRC-24` (`0x1FFF409`), **`d_min = 6` (`A_6 = 224`)** `[Exact]` | Dual PPM half-chip filters: difference $`D_i`$ -> bit LLR, sum $`S_i`$ -> pulse-presence & FRUIT collision detector; restricted `GF(2)` coset/OSD solver (`<= 1,470` masks, `< 1 µs`) + `<= 12..16`-bit FRUIT burst erasure solver. | **`+0.27 to +1.13 dB`** under strict Forney + $`H_0`$ posterior gate (`+1.51 dB` raw); **require known-ICAO cache / track corroboration** before emitting multi-bit repaired states. |
| **POCSAG Pagers** (`EliasOenal/multimon-ng`) | `eBCH(32, 21)` (`0x769`), **`d_min = 6` (`A_6 = 992`)** `[Exact]` | **Exact `14,972`-branch reduced syndrome trellis** (`~200 ns`) after `0x7CD215D8` batch sync + FSK energy gate. | **`+1.97 dB` coherent / `+1.46 dB` noncoherent FSK** (`[Sim]`); replaces hard 2-err (`41.38%` 4-err miscorrection). |
| **BLE Coded PHY (`S=2` / `S=8`) & Classic BT** (`gr-ble`, `ice9-bluetooth`, raw-IQ SDRs) | `K = 4` (`017/015`), `S = 8` `4-chip` mapper, `CRC-24` (`0x100065B`); **`d_min,out = 20` (`128b`) -> `16` (`2,080b`, witness `0xCB*x^1224+0xB`)** `[Exact]` | Soft `S = 8` combiner ($`L_0 + L_1 - L_2 - L_3`$) + **Adaptive Serial List-Viterbi** (`L = 1` fast path -> expand `L = 8..32` only on `CRC-24` failure); Classic BT `(15,10)` `220`-branch trellis. | **`+2.07 dB` soft + `+1.02–1.37 dB` list (`+3.1–3.4 dB` total `[Sim]`)**; Classic BT `(15,10)` **`+1.90 dB`**; length-aware posterior gate. |
| **UHF RFID `EPC Gen2`** (`gr-gen2-rfid`, bistatic/DRM portals) | `128-bit` (`PC + 96b EPC + CRC-16` `0x11021`) over `FM0` / `Miller-M` `[Exact]` | **2-state `FM0` / 4-state `Miller` Trellis MLSE (`L = 1`, `~200 ns`, `0x` `CRC-16` FA inflation!)** + opt-in **`bobcat_verify` posterior-gated `L <= 16` List-Viterbi** (`6,329` `FM0` / `574` `Miller` wt-4 rivals scored). | **`+3.0–3.54 dB` (`FM0` MLSE) / `+1.16 dB` (`Miller` MLSE)** + **`+1.55 dB` (`10^-6`) / `+0.60 dB` (`10^-10`)** gated `L = 16` (`0` ghost SKUs; `+25%–58%` bistatic / `+19%` monostatic range). |
| **NFC `ISO 14443-A` & `GPS L1 C/A`** (`proxmark3`, `gnss-sdr`) | `14443-A`: byte odd-parity + `CRC_A` -> **`d_min = 6`**; `GPS`: `D30*` affine `[30, 24, 4]` `[Exact]` | Joint parity+`CRC_A` soft solver (without conditioning on 2 failed byte parities!); `GPS` `1,052`-branch 32-state trellis. | `ISO 14443-A`: **`+2.08–2.61 dB`** (`P_FA = 8.6e-9`, specialist `proxmark3` tool); `GPS`: **`+0.72 dB`** at `10^-6` ephemeris integrity. |

---

## 5. Unanimous Patent-Clean Boundary, `BOBCAT_1.0` C99 Architecture & Master Kill List

### 5.1 Unanimous Patent Screening Matrix & `(128, 64)` Proof That Zero Compromises Are Required

*(Conservative engineering IP screen; license under **`BSD-3-Clause OR Apache-2.0`** so downstream users get both `purrFEC` BSD compatibility and Apache-2.0's explicit patent grant.)*

- **`RED — HARD BAN (Exclude Completely)`:**
  - **`GRAND` / `ORBGRAND` / `SGRAND` / `GRANDAB`:** Active MIT & Maynooth University patents (`US 11,451,247`, `US 11,381,260`, `US 11,870,459`, `US 11,652,498`, ~2038–2043 expiry) — **including any renamed ranked additive noise-mask CRC guesser**.
  - **3GPP `5G NR` `BG1/BG2` LDPC & `RFC 6330` `RaptorQ`.**
- **`YELLOW/RED — EXCLUDE FROM CORE (Zero Performance Penalty Proven Below!)`:**
  - **`Polar` (`CA-SCL`) & `PAC` (`Arıkan 2019` + Huawei/telecom precoded-polar filings):** Controlled `11,000–18,500`-block `(128, 64)` AWGN shootout `[Sim]` proves 100% public-domain classics **tie or beat `PAC` and `Polar`**:
    - **`eBCH(128, 64)` (`0x89`) + `OSD-2` / `OSD-3` (GREEN, 1960 + 1995):** **`1.54 / 2.71 dB`** (`OSD-2` @ 10% / 1% BLER), **`2.05 dB`** (`OSD-3` @ 1% BLER).
    - **CCSDS `TC-LDPC(128, 64)` + `OSD-2` / `BP+OSD-3` (GREEN, public std):** **`1.56 / 2.72 dB`** (`OSD-2`), **`2.09 dB`** (`BP+OSD-3`).
    - **`K = 7` / `K = 9` Tail-Biting `WAVA` (GREEN, 1967 + 2003):** **`1.53 / 2.66 dB`** (`K = 7`), **`2.14 dB`** (`K = 9` 4-pass in **`4.16 µs`**!).
    - *`PAC(128, 64)` + `OSD-2` (YELLOW/RED):* *`1.57 / 2.70 dB`* — **0.00 dB advantage over patent-expired `eBCH`!**
    - *`Polar(128, 64)` + `CRC-11` `SCL-8 / SCL-32` (YELLOW/RED):* *`2.93 / ~2.55 dB`* @ 1% BLER — **worse AND encumbered!**
- **`GREEN — 100% Public-Domain / Patent-Expired Core (`> 20–77` Years Old)`:**
  `OSD` (Dorsch 1974; Fossorier–Lin 1995, `US 5,699,366` expired 2015), `Chase-II` (1972), `Forney GMD` (1966) & Bayesian erasure rule (1968), `Viterbi` (1967), `List-Viterbi` (Seshadri–Sundberg 1994), `WAVA` (Shao–Lin–Fossorier 2003), `Turyn/Hexacode Golay` (1986) & `Wolf/Vardy–Be'ery` syndrome trellises (1978/1991), `Gallager / Layered Min-Sum / CCSDS QC-LDPC` (1962/1999/2005), `Pyndiah TPC` (1998), `riBM` (2001), `Koetter–Vardy` (`US 7,134,072` expired 2021), and `QRA64` (2016 open ham spec).

### 5.2 `BOBCAT_1.0` Modular C99 Architecture & Mandatory `bobcat_verify` Contract

Six clean baseline-ISA modules dispatching into isolated per-TU SIMD leaves (`0` heap allocs, caller-owned `64 B` arenas, `-fno-exceptions -fno-rtti -fno-lto`):
1. **`bobcat_verify` & `bobcat_soft`:** Fixed-point LLR quantizer, `QRN` per-symbol impulse variance estimator, and Forney calibrated posterior + omitted-mass + $`H_0`$ verifier:

```math
P_{\mathrm{err}}(\hat{c}_1 \mid y) \;\le\; \frac{\exp(-M(\hat{c}_1)) \cdot Z_{H_0} + \sum_{j=2}^{L} \exp(-\Delta_j) + B_{\mathrm{unsearched}}(y)}{1 + \exp(-M(\hat{c}_1)) \cdot Z_{H_0} + \sum_{j=2}^{L} \exp(-\Delta_j) + B_{\mathrm{unsearched}}(y)} \;\le\; \varepsilon_{\mathrm{target}}.
```

   Every decode returns `bobcat_result_t` (`status` in `{ORIGINAL_VALID, ALGEBRAIC_CORRECTED, SOFT_ML_CONFIRMED, SOFT_LIST_CONFIRMED, ERASURE_RECOVERED, UNCONFIRMED_CANDIDATE, AMBIGUOUS, INSUFFICIENT_EVIDENCE, REJECTED}`, `int32_t best_metric / second_metric` preventing `int8`/`int16` saturation, `residual_check_rank`, `noise_log_likelihood`, and `posterior_error_upper_bound`).
2. **`bobcat_rs1b`:** 1-op `GFNI` field/dual-basis isomorphisms (`0x11D`, `0x12D`, `0x187`, CCSDS Dual), 1W & 64-lane batch `riBM`/Chien/Forney, `O(t^2)` incremental `GMD`, 64-lane lockstep Bit-Aware `Chase-II` with cross-lane dedup, and QR Format/Version Soft-ML.
3. **`bobcat_osd`:** L1D bit-packed `GF(2)` RREF + lockstep Gray-code `OSD-1..3` (`eBCH(128,64)`, `(64,24)`, low-rate `QR-H/Q`, `IL2P` 15B header) + `GF(2)` bit-erasure solver (`libcimbar` glare & `<= 12..16`b ADS-B FRUIT).
4. **`bobcat_viterbi_wava`:** 1-register `K = 4 / 5 / 7` Soft & Adaptive Serial `List-Viterbi` (`BLE Coded PHY`, `M17`, `CCSDS` with re-encode RS scorer), **`K = 9` 4-pass Tail-Biting `WAVA` (`4.16 µs`)**, and `FM0` / `Miller-M` baseband MLSE + gated `L <= 16` list.
5. **`bobcat_golay_short`:** `19.9 ns` branchless Turyn/Hexacode `Golay(24,12)` (`0xC75`) + exact reduced syndrome trellises (`POCSAG eBCH(32,21)`, `BT (15,10)`, `CCSDS BCH(63,56)`, `GPS [30,24,4]`).
6. **`bobcat_ldpc_hf`:** Per-graph-scaled `int8` layered min-sum BP + BP-ordered `OSD-2/3` (`FT8`, `MSK144`, `FST4`, `CCSDS TC-LDPC`, `codec2 DATAC*`) + binary rate-compatible `QC-LDPC` Type-II `IR-HARQ` (systematic-repeat + fresh parity).

### 5.3 Condensed Master Kill List (20 Traps Explicitly Excluded)
1. **Patents (`3` kills):** `GRAND`/`ORBGRAND` core; renamed ranked noise-mask CRC guessers; `Polar`/`PAC` core dependencies.
2. **Optical (`4` kills):** `PDF417 GF(929)`; ungated soft QR without `bobcat_verify` (`3` OpenCV syntax+1000:1 slips); Binary `OSD` on high-rate `QR-L/M` or `RS(155,125)` (`> 23 µs`); `KV` on high-rate RS.
3. **Ham Radio (`6` kills):** Busy-skimmer default `FT8 OSD-4` (`23x` `OSD-3`); ungated `CRC-14`-folded `FT8 OSD`; `GF(64)` LDPC for HF QAM (`0.02–0.16 dB` for `10x–30x` CPU); blind 32-erasure CCSDS RS (`138` wrong frames); `OSD` on `k >= 256`; ungated DMR `BPTC` SISO (`32.6%` noise convergence); FEC on neural `FreeDV RADE`.
4. **Wireless & RFID (`7` kills):** Blind multi-bit or `24`-erasure ADS-B; FWHT for min-sum block ML on `POCSAG`/`BT`; `POCSAG Chase-5` as signal detector (`100%` syndrome cover); `rtl_433 CRC-8` (`d_min = 2`) & `EPC CRC-5` (`3.1%`) repair; blind `L = 64` EPC List-Viterbi (`167 ppm` ghost SKUs) or `RN16` CRC/identity misuse; claiming 2-read LLR combining squares CRC `P_FA` or `+41%` monostatic $`r^{-4}`$ range.

---

## 6. Phased Execution Roadmap & User Go/No-Go Decision Options

| Phase | Horizon | Deliverables & Hard Exit Gates | Target Upstream OSS PRs / Benchmarks |
| :---: | :---: | :--- | :--- |
| **Phase 1** | Weeks `1–3` | Scaffold `BOBCAT_1.0` (`audit_isa.py == 0`, `0` hot allocs) + **`bobcat_soft`/`bobcat_verify`** + **`bobcat_rs1b`** (`0x11D`/`0x12D`/`0x187`/Dual, 1W `<= 200 ns` & batch-64 `<= 3.2 µs` `RS(155,125)`, 64-lane soft `GMD+Chase <= 4.2 µs`, QR Format/Version Soft-ML, `> 100k` fuzz vectors). | **`sz3/libcimbar`** (`> 115x–522x` over `libcorrect` + `15.6%–19.3%` bit-erasure glare rescue), `libcorrect`/`libfec` C shim. |
| **Phase 2** | Weeks `4–7` | **`bobcat_golay_short`** (`19.9 ns` `M17` Golay + `POCSAG`/`BT`/`CCSDS` syndrome trellises) + **`bobcat_viterbi_wava`** (`K=4/5/7`, `K=9` `4.16 µs` WAVA, `FM0/Miller` MLSE) + **`bobcat_osd`** (`QR-H`, `eBCH(128,64)`, `IL2P` 15B) + **`bobcat_ldpc_hf`** (`FT8`, `MSK144`, `CCSDS TC-LDPC`, `codec2`), all gated at `P_FA <= 10^-6` on Zen 5 + RPi 4/5 NEON. | **`M17-Project/libm17`**, **`kgoba/ft8_lib`**, **`daniestevez/gr-satellites`**, **`EliasOenal/multimon-ng`**, **`zxing-cpp`** / **`quirc`** soft-QR plugin. |
| **Phase 3** | Weeks `8–11` | **Open `VARA HF` Killer Profile** (`QRN` variance preprocessor + `K=9` WAVA / `eBCH(128,64)` control + binary RC-`QC-LDPC` sys+parity `IR-HARQ` + optional `Serval` `6 B` outer header over CCIR Watterson + `QRN` suites) + **`Direwolf` `IL2P`/`FX.25`** + raw-IQ **`BLE Coded PHY`** & **`gr-gen2-rfid`** demos (with opt-in `>= 3e7`-trial gated `readsb` ADS-B experiment). | **`DJ2LS/FreeDATA`**, **`Rhizomatica/mercury`**, **`la3hm/ardopcf`**, **`wb2osz/direwolf`**, **`gr-gen2-rfid`**, **`wiedehopf/readsb`** *(experimental)*. |
| **Phase 4** | Post-`v1.0` | Gated `DMR BPTC(196,96)` Pyndiah TPC, `P25 NID BCH(63,16)`, `Q65` `GF(64)` SIMD FWHT, optional low-rate `KV` (`QR-2H`/`JT65`), Aztec `GF(2^6..2^12)`, and `ISO 14443-A` `proxmark3` solver. | **`dsd-fme`**, **`WSJT-X` (`Q65`)**, **`RfidResearchGroup/proxmark3`**. |

### Recommended Decision Options for the User
1. **Option A — `FULL GO` on Phased `catid/bobcat` (`Phase 1 -> Phase 2 -> Phase 3`, Recommended):** Start immediately with **Phase 1 (`bobcat_verify` + `bobcat_rs1b` + `libcimbar`/QR soft engine)** and **Phase 2 (`M17` Golay/Viterbi + `FT8/CCSDS` `BP+OSD` + `K=9` WAVA)** — `~3,500–4,500 LOC` of 100% patent-free C99/SIMD with verified `59x–522x` speedups and `+1.5 to +4.3 dB` gated receiver wins, unlocking the Phase 3 **`FreeDATA`/`Mercury` open `VARA HF` killer**.
2. **Option B — `SURGICAL PILOT` (`Phase 1 + Ham Fast-Track` Only, `2–3 Weeks`):** Ship `bobcat_verify` + `bobcat_rs1b` (`libcimbar` + `zxing-cpp` soft-QR PoC) + `19.9 ns` `M17` Soft-ML Golay + `FT8` SIMD `BP+OSD-2` first, gating Phase 3 HF HARQ & wireless adapters on initial community PR traction.
3. **Option C — `SEQUENCE AFTER PORTFOLIO P0 UNLOCKS`:** Freeze this merged blueprint in `catid/bobcat/research/` while landing `Ocelot v1.0`, `Lynx r = 6`, and `Wirehair V3` `WASM/crates.io` releases, then kick off `Bobcat` Phase 1 cleanly with dedicated `ripper` benchmark slots.
