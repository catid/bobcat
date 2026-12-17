# `catid/bobcat` (`BOBCAT_1.0`) — Carbon Systems, C99 ABI & Zero-Spill Multi-ISA SIMD Engineering Roadmap

- **Architect:** `bobcat-carbon` (Independent Carbon Systems & SIMD Blueprint)
- **Target Repository:** `catid/bobcat` (`/home/catid/wave3/bobcat`)
- **License:** `BSD-3-Clause OR Apache-2.0` (dual-permissive: full `purrFEC` BSD compatibility + explicit Apache-2.0 patent grant)
- **ABI & Build Contract:** Frozen `50`-symbol `@@BOBCAT_1.0` C99 ABI (`include/bobcat.h`, `cmake/bobcat.map`), C++20 internal implementation (`-fno-exceptions -fno-rtti -fno-lto`, PGO `OFF` by default), `0` hot-path heap allocations, `64`-byte-aligned caller-owned workspaces, `8` isolated per-ISA translation units (`Scalar`, `SSSE3`, `AVX2`, `AVX2+GFNI`, `AVX-512`, `AVX-512+GFNI`, baseline `ARMv8.0-A NEON`, `WASM SIMD128`).

---

## 1. Architectural Charter & Machine-Checked Spec Anchor

### 1.1 Portfolio Role & Core Invariants

Within the `purrfec.com` six-library portfolio (`Cheetah`, `Wirehair V3`, `Serval`, `Lynx`, `Ocelot`, `Bobcat`), `catid/bobcat` owns **short-frame (`n <= 255 B` / `n <= 2,048` bits), corrupted-symbol physical-layer RF, amateur radio, satellite, wireless, and 2D optical error correction** where symbol granularity is `S = 1 bit .. 1 byte`.

Every module in `BOBCAT_1.0` obeys five non-negotiable systems invariants:

1. **Co-Designed Bayesian Posterior Verification (`bobcat_verify` + Verify-Then-Commit):**
   Recoverability is never equated with trustworthy acceptance. Every soft, list, erasure, or iterative decoder evaluates Forney's calibrated posterior error upper bound with an explicit omitted-mass term $`B_{\mathrm{unsearched}}(y)`$ and an explicit no-signal ($`H_0`$) likelihood prior:

```math
P_{\mathrm{err}}(\hat{c}_1 \mid y) \;\le\; \frac{\exp(-M(\hat{c}_1)) \cdot Z_{H_0} + \sum_{j=2}^{L} \exp(-\Delta_j) + B_{\mathrm{unsearched}}(y)}{1 + \exp(-M(\hat{c}_1)) \cdot Z_{H_0} + \sum_{j=2}^{L} \exp(-\Delta_j) + B_{\mathrm{unsearched}}(y)} \;\le\; \varepsilon_{\mathrm{target}}.
```

   Decoders follow strict **Verify-Then-Commit (`VTC`)** output semantics: when `bobcat_verify` rejects a candidate (`status >= BOBCAT_UNCONFIRMED_CANDIDATE`), the caller's decoded payload buffer is **never mutated** (`0` speculative writes).
2. **100% Patent-Free Classical Foundation (`verify_patent_clean.py` == 0):**
   Every algorithm in `Bobcat` rests strictly on public-domain and patent-expired classical literature (`1949–2006`): `Reed–Solomon` (`1960`), `riBM` (`Sarwate–Shanbhag 2001`), `Forney GMD` (`1966`) & Bayesian erasure rule (`1968`), `Chase-II` (`1972`), `Dorsch / Fossorier–Lin OSD` (`1974` / `1995`, `US 5,699,366` expired `2015`), `Turyn / Hexacode Golay(24,12)` (`1986`), `Wolf / Vardy–Be'ery` reduced syndrome trellises (`1978` / `1991`), `Viterbi` (`1967`), `Seshadri–Sundberg List-Viterbi` (`1994`), `Shao–Lin–Fossorier WAVA` (`2003`), `Gallager / Layered Min-Sum / CCSDS & WSJT-X LDPC` (`1962–2006`), `Pyndiah TPC` (`1998`), and `Koetter–Vardy` (`2003`, `US 7,134,072` expired `2021`, optional Phase-4 low-rate plugin). All active universal noise-guessing decoders (`US 11,451,247`, `11,381,260`, `11,870,459`, `11,652,498` — including renamed ranked additive noise-mask CRC guessers) and post-2009 channel-splitting / convolutionally-precoded sequential list codes are **permanently banned** across design, code, tests, bindings, and documentation.
3. **Zero Hot-Path Allocations & Deterministic `64 B` Arenas:**
   Zero `malloc`, `calloc`, `realloc`, `free`, `aligned_alloc`, `posix_memalign`, `new`, `delete`, `mmap`, or `std::vector` inside any library TU. Callers size arenas via `bobcat_*_workspace_bytes()` and pass `64`-byte-aligned memory.
4. **Strict Per-TU SIMD Isolation & Zero Vector Register Spills:**
   Core control, API validation, and scalar reference TUs compile with all SIMD/VEX/EVEX/BMI/Crypto extensions disabled (`-mno-mmx -mno-sse ...` on x86-64; `-march=armv8-a+nosimd+nocrypto -mgeneral-regs-only` on ARM64). Baseline `ARMv8.0-A NEON` TUs compile strictly with `-march=armv8-a+simd+nocrypto` (`0` SVE, `0` `pmull`/`pmull2`, `0` `aese`/`aesmc`, `0` `eor3`/`rax1` SHA3, `0` `udot`/`sdot` leaks). Every hot SIMD micro-kernel is register-budgeted so `-fstack-usage` and disassembled hot loops show **`0` `%zmm`, `%ymm`, or ARM64 `Q`-register stack spills**.
5. **Self-Contained Bindings (`0` Root Manifests):**
   All Rust (`bindings/rust/`), Go (`bindings/go/`), and Python (`bindings/python/`) package manifests live strictly under `bindings/`, keeping the C/C++ repository root 100% free of `Cargo.toml`, `go.mod`, `pyproject.toml`, or `setup.py`.

---

## 2. Concrete Repository Directory Layout & `CMakeLists.txt` Build Graph

### 2.1 Complete Repository Directory Layout

```text
catid/bobcat/
├── AGENTS.md                                  # Machine-checked Repo Spec Anchor & MathJax/gate rules
├── LICENSE                                    # Dual BSD-3-Clause OR Apache-2.0 text
├── CMakeLists.txt                             # Per-ISA OBJECT TU build graph (-fno-exceptions -fno-rtti -fno-lto)
├── README.md                                  # Crisp product-facing overview (< 28 KiB, 0 workflow jargon)
├── BENCHMARKS.md                              # Reproducible Zen 5 & ARM64 NEON shootout tables
├── math.md                                    # 5-minute mathematical overview (< 18 KiB)
├── math_details.md                            # Chapter index into docs/math/*.md
├── code_math.md                               # Bit/register layouts, GFNI matrices & VTC invariants
├── cmake/
│   └── bobcat.map                             # Frozen 50-symbol @@BOBCAT_1.0 ELF linker version script
├── include/
│   ├── bobcat.h                               # Single umbrella C99 public header (-std=c99 -Wpedantic clean)
│   └── bobcat/
│       ├── bobcat_types.h                     # Status codes, bobcat_result_t, ISA enum, common flags
│       ├── bobcat_verify.h                    # LLR quantizer, QRN preprocessor, Forney/H0 posterior gate
│       ├── bobcat_rs1b.h                      # S=1B cyclic RS (0x11D/0x12D/0x187/Dual), batch, GMD+Chase, QR hdr
│       ├── bobcat_golay_short.h               # 19.9 ns Turyn Golay(24,12) & reduced syndrome trellises
│       ├── bobcat_viterbi_wava.h              # K=4/5/7 Soft & List-Viterbi, K=9 4-pass WAVA, FM0/Miller MLSE
│       ├── bobcat_osd.h                       # Bit-packed GF(2) RREF, Gray-code OSD-1..3 (k<=128), bit-erasure
│       ├── bobcat_ldpc_hf.h                   # Per-graph-scaled int8 layered min-sum BP + BP-ordered OSD-2/3
│       └── bobcat_vara_hf.h                   # Open HF Type-II IR-HARQ session & gated BLE / EPC Gen2 / ADS-B
├── src/
│   ├── internal/
│   │   ├── bobcat_kernels.hpp                 # Internal C++20 kernel vtable (bobcat_kernel_vtable_t)
│   │   ├── bobcat_arena.hpp                   # Zero-alloc 64B-aligned sub-slab BumpCursor helper
│   │   ├── bobcat_gf256_iso.hpp               # Verified 64-bit GF(2) matrices & nibble LUT descriptors
│   │   └── bobcat_fixed_math.hpp              # Integer Q16.16 log-sum-exp / exp2 LUTs & saturating helpers
│   ├── core/                                  # Compiled STRICTLY with BOBCAT_BASELINE_ISA_FLAGS (0 SIMD!)
│   │   ├── bobcat_dispatch.cpp                # CPUID+XGETBV / AT_HWCAP latch + bobcat_select_isa() pin
│   │   ├── bobcat_api.cpp                     # All 50 @@BOBCAT_1.0 C99 entrypoints & VTC commit barrier
│   │   ├── bobcat_verify.cpp                  # Forney posterior + omitted-mass + H0 gate & scalar QRN reference
│   │   ├── bobcat_rs1b_tables.cpp             # Const .rodata generator roots, fcr maps & layout conventions
│   │   ├── bobcat_codes_rodata.cpp            # Const .rodata Golay/BCH/trellis/LDPC/QC-LDPC parity tables
│   │   ├── bobcat_vara_hf.cpp                 # Stateful zero-alloc HF Type-II IR-HARQ session state machine
│   │   └── bobcat_wireless.cpp                # Strictly gated BLE Coded PHY, EPC Gen2 RFID & ADS-B Mode S flows
│   └── kernels/                               # Isolated per-ISA OBJECT TUs (1 TU per hardware target)
│       ├── bobcat_kernels_generic_impl.hpp    # Shared lane-width-templated helpers included per TU
│       ├── bobcat_kernels_scalar.cpp          # Baseline portable C++20 reference (0 SIMD)
│       ├── bobcat_kernels_ssse3.cpp           # x86-64 SSSE3 (128b pshufb nibble LUTs, 1-XMM K=4/5 Viterbi)
│       ├── bobcat_kernels_avx2.cpp            # x86-64 AVX2+BMI2+POPCNT (256b vpshufb, 39.8ns Golay, 7.36us WAVA)
│       ├── bobcat_kernels_avx2_gfni.cpp       # x86-64 AVX2+GFNI (256b VEX vgf2p8affineqb/mulb for Alder/Raptor Lake)
│       ├── bobcat_kernels_avx512.cpp          # x86-64 AVX512F+BW+VL+DQ (Skylake-X safe, 512b vpshufb/WAVA/BP)
│       ├── bobcat_kernels_avx512_gfni.cpp     # x86-64 AVX512F+BW+VL+DQ+GFNI (Zen 4/5 & Ice Lake flagship)
│       ├── bobcat_kernels_neon_v80.cpp        # ARMv8.0-A ASIMD (+simd+nocrypto: 0 SVE/PMULL/AESE/SHA3/DotProd!)
│       └── bobcat_kernels_wasm_simd128.cpp    # WebAssembly SIMD128 (-msimd128 for browser libcimbar & WebSDR)
├── bindings/
│   ├── README.md
│   ├── rust/                                  # Cargo workspace: bobcat-sys (per-TU cc::Build) + safe bobcat crate
│   ├── go/                                    # go.mod + build_native.sh + 64B-aligned CGo wrapper
│   └── python/                                # pyproject.toml + setup.py (--version-script) + zero-copy ctypes
├── proofs/
│   └── bobcat_bounds/                         # Zero-Mathlib Lean 4 (v4.35.0-rc2) 28-theorem formalization
│       ├── lakefile.toml
│       ├── lean-toolchain
│       ├── AxiomAudit.lean
│       ├── BobcatBounds.lean
│       └── BobcatBounds/
│           ├── Gf256Iso.lean                  # 6 theorems: 0x11B/11D/12D/187/Dual field homomorphisms
│           ├── RibmForney.lean                # 4 theorems: 49B riBM key-eq & char-2 odd-derivative Forney
│           ├── GolayTuryn.lean                # 4 theorems: Golay(24,12) d_min=8 & Turyn 3-block ML bijection
│           ├── ShortDistances.lean            # 5 theorems: ADS-B d_min=6, POCSAG d_min=6, QR hdr d_min=7,8
│           ├── OsdMetric.lean                 # 4 theorems: LLR discrepancy ML eq, Dorsch omitted-mass, int32 bound
│           └── VerifyGate.lean                # 5 theorems: Forney+H0 posterior bound, erasure rank, VTC safety
├── tests/
│   ├── test_c99_abi.c                         # Pure C99 (-std=c99 -Wpedantic -Werror) 50-symbol ABI & VTC test
│   ├── test_gfni_isomorphisms.cpp             # Exhaustive 65,536-pair verification of all 4 GF(256) maps
│   ├── test_simd_kats.cpp                     # Forces every compiled ISA via bobcat_select_isa() for bit-exactness
│   ├── test_verify_false_accept.cpp           # Pure-noise H0 & corrupted holdout Monte Carlo P_FA gate
│   └── test_adversarial_fuzz.cpp              # Malformed sizes, unaligned arenas, saturated LLRs, tie-breakers
├── bench/
│   ├── common/                                # RDTSC + clock_gettime(CLOCK_MONOTONIC_RAW) + AWGN/Watterson/QRN gen
│   ├── competitors/                           # Head-to-head adapters (ZXing, quirc, libcorrect, libfec, libm17, ft8_lib, codec2)
│   └── scripts/
│       ├── fetch_and_build_competitors.sh     # Pinned SHA checkout & isolated build in /tmp/bobcat_competitors
│       ├── plot_benchmarks.py                 # Strict CSV -> docs/charts/*.png generator (-W error::UserWarning)
│       └── verify_github_math.py              # 3-stage live GitHub GFM + real MathJax v3 + local link verifier
├── scripts/
│   ├── audit_isa.py                           # Per-.o opcode audit, 50-export ELF check, -fstack-usage 0-spill gate
│   ├── verify_patent_clean.py                 # Fail-closed patent & lookalike token/AST scanner across entire repo
│   └── verify_perf_gates.py                   # --check-source Spec Anchor check + full-matrix CSV non-regression
├── docs/
│   ├── charts/                                # Verified benchmark PNG charts
│   ├── math/                                  # Split chapters (< 22 KiB each for instant GitHub MathJax render)
│   └── plans/
│       └── ROADMAP_CARBON.md
└── results/                                   # Quiet pinned-core benchmark CSVs
```

### 2.2 Per-ISA TU Compilation Flag Matrix & CPUID Safety Rules

`CMakeLists.txt` mirrors the proven `Ocelot` / `Serval` `OBJECT`-library graph (`CMAKE_C_STANDARD 99`, `CMAKE_CXX_STANDARD 20`, `CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF`, `BOBCAT_ENABLE_PGO OFF` by default):

| CMake Object Target | Source Files | Exact Compiler Flags (`GNU` / `Clang`) | Hardware Scope & Safety Invariant |
| :--- | :--- | :--- | :--- |
| **`bobcat_core_obj`** | `src/core/*.cpp`, `src/kernels/bobcat_kernels_scalar.cpp` | Common (`-Wall -Wextra -Wpedantic -Wvla -Werror -fno-exceptions -fno-rtti -fno-lto -fvisibility=hidden -fvisibility-inlines-hidden -fstack-usage`) + **x86-64:** `-mno-mmx -mno-sse -mno-sse2 -mno-ssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-pclmul -mno-aes -mno-gfni -mno-vpclmulqdq -mno-vaes -mno-bmi -mno-bmi2 -mno-lzcnt -mno-popcnt -mno-fma -mno-f16c -mno-movbe -mno-adx` · **ARM64:** `-march=armv8-a+nosimd+nocrypto -mgeneral-regs-only` | **0 SIMD / VEX / EVEX / BMI / Crypto instructions** anywhere in dispatch, API validation, or scalar reference code (`SIGILL`-impossible on any 64-bit CPU). |
| **`bobcat_k_ssse3`** | `src/kernels/bobcat_kernels_ssse3.cpp` | Common + `-mssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-aes -mno-pclmul -mno-gfni -mno-bmi -mno-bmi2` | Legacy x86-64 Atom / Core2 / virtualized VPS baseline (`pshufb` 16-lane LUTs). |
| **`bobcat_k_avx2`** | `src/kernels/bobcat_kernels_avx2.cpp` | Common + `-mavx2 -mbmi -mbmi2 -mlzcnt -mpopcnt -mno-avx512f -mno-gfni -mno-aes -mno-pclmul -mno-vaes -mno-vpclmulqdq` | Haswell through Zen 3 (`256`-bit `vpshufb`, `39.8 ns` Golay, `7.36 µs` WAVA). |
| **`bobcat_k_avx2_gfni`** | `src/kernels/bobcat_kernels_avx2_gfni.cpp` | Common + `-mavx2 -mgfni -mbmi -mbmi2 -mlzcnt -mpopcnt -mno-avx512f -mno-vaes -mno-vpclmulqdq` | **Critical real-world tier:** Intel Alder Lake, Raptor Lake, Arrow Lake & Twin Lake P/E-cores (where AVX-512 is fused off, yet VEX `256`-bit `vgf2p8affineqb` + `vgf2p8mulb` is hardware-enabled!). |
| **`bobcat_k_avx512`** | `src/kernels/bobcat_kernels_avx512.cpp` | Common + `-mavx512f -mavx512bw -mavx512vl -mavx512dq -mbmi -mbmi2 -mlzcnt -mpopcnt -mno-gfni -mno-vaes -mno-vpclmulqdq` | **Skylake-X / Cascade Lake safe:** intentionally omits `-mavx512bitalg -mavx512vpopcntdq` so Xeon Skylake-SP never traps on `vpopcntq` / `vpshufbitqmb`. |
| **`bobcat_k_avx512_gfni`** | `src/kernels/bobcat_kernels_avx512_gfni.cpp` | Common + `-mavx512f -mavx512bw -mavx512vl -mavx512dq -mgfni -mbmi -mbmi2 -mlzcnt -mpopcnt` | AMD Zen 4 / Zen 5 (`ripper`) & Intel Ice Lake / Sapphire Rapids (`512`-bit EVEX `GFNI` flagship). |
| **`bobcat_k_neon_v80`** | `src/kernels/bobcat_kernels_neon_v80.cpp` | Common + `-march=armv8-a+simd+nocrypto` | **100% baseline `ARMv8.0-A` NEON** (Raspberry Pi 4 `Cortex-A72`, Pi 5 `Cortex-A76`, Rockchip/Allwinner SDR SBCs, Android, Apple Silicon). **Zero** SVE, **zero** `PMULL64`, **zero** `AESE`, **zero** `SHA3`, **zero** `DotProd`! |
| **`bobcat_k_wasm_simd128`** | `src/kernels/bobcat_kernels_wasm_simd128.cpp` | Common + `-msimd128` | Browser `sz3/libcimbar` & `OpenWebRX` WebAssembly `i8x16.swizzle` SIMD. |

**Runtime Dispatch Hierarchy (`src/core/bobcat_dispatch.cpp`):**
- On `x86_64`, executes `__cpuid_count` **and** checks `OSXSAVE` (`ECX[27]`) + `_xgetbv(0)` (`(xcr0 & 0x6) == 0x6` for YMM; `(xcr0 & 0xE6) == 0xE6` for ZMM + `opmask` `k0..k7`!) before selecting, in descending priority:
  `AVX512_GFNI (6) -> AVX512 (5) -> AVX2_GFNI (4) -> AVX2 (3) -> SSSE3 (2) -> SCALAR (0)`.
- Notice `AVX2_GFNI` outranks `AVX2`, and `AVX512` outranks `AVX2_GFNI` for wide `int8`/`int16` trellis/BP kernels while `bobcat_kernel_vtable_t` binds **per-primitive function pointers** (so on a hypothetical Skylake-X without `GFNI`, RS uses `512`-bit `vpshufb`, whereas on Alder Lake with `AVX2+GFNI`, RS uses `256`-bit `vgf2p8affineqb`!).
- Shared library `libbobcat.so` links with `-fno-lto -Wl,--version-script=cmake/bobcat.map -Wl,--no-undefined-version -Wl,-z,defs`.

---

## 3. Frozen `50`-Symbol `BOBCAT_1.0` C99 ABI & Caller-Owned Workspace Sizing

### 3.1 Mandatory Result & Verification Types (`include/bobcat/bobcat_types.h`)

```c
#define BOBCAT_VERSION_MAJOR        1u
#define BOBCAT_VERSION_MINOR        0u
#define BOBCAT_VERSION_PATCH        0u
#define BOBCAT_API_VERSION          1u
#define BOBCAT_WORKSPACE_ALIGNMENT  64u

typedef enum bobcat_isa_t {
    BOBCAT_ISA_AUTO         = -1,
    BOBCAT_ISA_SCALAR       =  0,
    BOBCAT_ISA_SSSE3        =  1,
    BOBCAT_ISA_AVX2         =  2,
    BOBCAT_ISA_AVX2_GFNI    =  3,
    BOBCAT_ISA_AVX512       =  4,
    BOBCAT_ISA_AVX512_GFNI  =  5,
    BOBCAT_ISA_NEON_V80     =  6,
    BOBCAT_ISA_WASM_SIMD128 =  7
} bobcat_isa_t;

typedef enum bobcat_status_t {
    /* Committed / Verified Success States (caller output buffer written) */
    BOBCAT_ORIGINAL_VALID        = 0,  /* Zero edits, all checks & H0 gate passed */
    BOBCAT_ALGEBRAIC_CORRECTED   = 1,  /* Bounded-distance correction + gate passed */
    BOBCAT_SOFT_ML_CONFIRMED     = 2,  /* Exact Soft-ML / OSD confirmed by verify gate */
    BOBCAT_SOFT_LIST_CONFIRMED   = 3,  /* GMD / Chase-II / List-Viterbi confirmed by gate */
    BOBCAT_ERASURE_RECOVERED     = 4,  /* Linear erasure solve + residual rank + gate passed */

    /* Uncommitted / Rejected Decode States (caller output buffer NEVER mutated!) */
    BOBCAT_UNCONFIRMED_CANDIDATE = 5,  /* Candidate found, failed posterior/H0 gate */
    BOBCAT_AMBIGUOUS             = 6,  /* Competing rival within posterior margin */
    BOBCAT_INSUFFICIENT_EVIDENCE = 7,  /* Failed H0 no-signal prior / absolute LLR floor */
    BOBCAT_REJECTED              = 8,  /* Uncorrectable syndrome / trellis failure */
    BOBCAT_HARQ_NEED_MORE        = 9,  /* Valid IR-HARQ round ingested; request next round */

    /* API / Contract Error States (< 0 or >= 16) */
    BOBCAT_ERR_INVALID_ARG       = 16,
    BOBCAT_ERR_UNALIGNED_ARENA   = 17,
    BOBCAT_ERR_BUFFER_TOO_SMALL  = 18,
    BOBCAT_ERR_UNSUPPORTED_ISA   = 19,
    BOBCAT_ERR_RATE_CUTOFF       = 20, /* e.g., OSD requested on k_bits > 128 without override */
    BOBCAT_STATUS_PADDING        = 0x7fffffff
} bobcat_status_t;

typedef struct bobcat_result_t {
    bobcat_status_t status;
    uint16_t        decoded_len_bits;
    uint16_t        correction_count;
    uint16_t        erasure_count;
    uint16_t        erasure_rank;
    uint16_t        residual_check_rank;
    uint16_t        harq_round_index;
    uint32_t        candidates_evaluated;
    int32_t         best_metric;                 /* 32-bit LLR discrepancy (0 saturation!) */
    int32_t         second_metric;               /* Runner-up rival discrepancy */
    float           noise_log_likelihood;        /* Explicit H0 no-signal log-likelihood */
    float           posterior_error_upper_bound; /* Calibrated Forney + omitted-mass bound */
    float           unsearched_mass_upper_bound; /* Dorsch/Forney B_unsearched(y) */
    uint32_t        signal_quality_flags;        /* QRN blanked, FRUIT collision, saturation */
} bobcat_result_t;
```

### 3.2 Complete `50`-Symbol `cmake/bobcat.map` Export Table

Every exported symbol is `extern "C"`, prefixed `bobcat_`, and pinned under ELF version node `BOBCAT_1.0`:

| Module Group | Count | Exact Exported C99 Symbols (`@@BOBCAT_1.0`) |
| :--- | :---: | :--- |
| **1. Core & ISA Dispatch** | `6` | `bobcat_api_version`, `bobcat_status_string`, `bobcat_active_isa`, `bobcat_supported_isa_mask`, `bobcat_select_isa`, `bobcat_workspace_alignment` |
| **2. `bobcat_soft` & `bobcat_verify`** | `6` | `bobcat_verify_policy_init`, `bobcat_verify_evaluate`, `bobcat_soft_llr_from_f32`, `bobcat_soft_qrn_preprocess`, `bobcat_soft_combine_harq`, `bobcat_crc_compute` |
| **3. `bobcat_rs1b` (`S = 1 B` Cyclic RS & Optical)** | `8` | `bobcat_rs1b_profile_init`, `bobcat_rs1b_workspace_bytes`, `bobcat_rs1b_encode`, `bobcat_rs1b_encode_batch`, `bobcat_rs1b_decode_hard`, `bobcat_rs1b_decode_batch`, `bobcat_rs1b_decode_soft`, `bobcat_qr_header_decode_soft` |
| **4. `bobcat_golay_short`** | `5` | `bobcat_golay24_encode`, `bobcat_golay24_decode_soft`, `bobcat_golay24_decode_batch`, `bobcat_short_trellis_workspace_bytes`, `bobcat_short_trellis_decode_soft` |
| **5. `bobcat_viterbi_wava`** | `6` | `bobcat_viterbi_workspace_bytes`, `bobcat_conv_encode`, `bobcat_viterbi_decode_soft`, `bobcat_viterbi_list_decode_soft`, `bobcat_wava_tb_decode_soft`, `bobcat_linecode_mlse_decode_soft` |
| **6. `bobcat_osd` (`k <= 128`)** | `4` | `bobcat_osd_workspace_bytes`, `bobcat_osd_decode_soft`, `bobcat_gf2_erasure_solve`, `bobcat_rs1b_binary_image_osd` |
| **7. `bobcat_ldpc_hf`** | `5` | `bobcat_ldpc_workspace_bytes`, `bobcat_ldpc_encode`, `bobcat_ldpc_decode_bp`, `bobcat_ldpc_decode_bp_batch`, `bobcat_ldpc_decode_bp_osd` |
| **8. `bobcat_vara_hf` & Gated Wireless** | `10` | `bobcat_vara_hf_workspace_bytes`, `bobcat_vara_hf_session_init`, `bobcat_vara_hf_session_reset`, `bobcat_vara_hf_encode_control`, `bobcat_vara_hf_decode_control`, `bobcat_vara_hf_encode_round`, `bobcat_vara_hf_ingest_round`, `bobcat_ble_coded_decode_soft`, `bobcat_epc_gen2_decode_soft`, `bobcat_adsb_modes_decode_soft` |
| **Total Frozen Exports** | **`50`** | `local: *;` hides 100% of internal C++20 symbols and per-ISA kernel functions |

### 3.3 Deterministic Caller-Owned Arena Sizing (`0` Heap Allocations, `100%` L1D Resident)

Every workspace fits comfortably inside a single `32–48 KiB` L1 data cache, segmented into `64`-byte-aligned sub-slabs via `bobcat::ArenaCursor`:

| Module & Arena Query Function | Sub-Slab Breakdown (`64 B`-Aligned Offsets) | Exact Arena Footprint | Stack Usage Cap (`-fstack-usage`) |
| :--- | :--- | ---: | ---: |
| **`bobcat_golay24_decode_soft`** | Stateless in-register kernel (`0 B` arena pointer required!) | **`0 B`** | `<= 256 B` |
| **`bobcat_short_trellis_workspace_bytes`** | `64`-state `int16_t` ping-pong (`256 B`) + `64`-stage survivor bitmasks (`512 B`) + `16`-candidate list scratch (`512 B`) | **`1,280 B` (`1.25 KiB`)** | `<= 384 B` |
| **`bobcat_rs1b_workspace_bytes` (1W Hard/GMD)** | Ingress AES-mapped buffer (`256 B`) + syndromes/erasures (`256 B`) + `208 B` large-`2t` DM `(243,175)` scratch + commit staging (`256 B`) | **`1,024 B` (`1.0 KiB`)** | `<= 512 B` |
| **`bobcat_rs1b_workspace_bytes` (64-Lane Batch / Soft Chase-II)** | `64 x 256 B` transposed codeword slab (`16,384 B`) + `49 x 64 B` L1D `riBM` polynomial tile (`3,136 B` -> `3,200 B`) + `64`-lane syndrome/locator/dedup hash & metric arrays (`2,432 B`) | **`22,016 B` (`21.5 KiB`)** | `<= 768 B` |
| **`bobcat_osd_workspace_bytes` (`k <= 128, n <= 256`)** | `128 x 32 B` bit-packed RREF `[I_k | P]` (`4,096 B`) + column permutation & sorted `|LLR|` (`1,024 B`) + `34 x 16 B` nibble parity cost LUT (`576 B`) + `64`-way Gray parity batch & VTC staging (`2,496 B`) | **`8,192 B` (`8.0 KiB`)** | `<= 640 B` |
| **`bobcat_viterbi_workspace_bytes` (`K <= 9, L <= 32`)** | `256`-state `int16_t` ping-pong (`1,024 B`) + `4`-pass `K=9` `WAVA` survivor ring (`256 stages x 32 B = 8,192 B`) or `L=32` serial list heap/trellis trace (`12,288 B`) + CCSDS RS re-encode buffer (`1,024 B`) | **`16,384 B` (`16.0 KiB`)** | `<= 768 B` |
| **`bobcat_ldpc_workspace_bytes` (`1T` + `OSD-3`)** | `int8_t` APP LLRs (`2,048 B`) + check-to-var compressed edges (`6,144 B`) + embedded `8,192 B` `OSD` slab for post-BP rescue (`k <= 128`) | **`16,384 B` (`16.0 KiB`)** | `<= 768 B` |
| **`bobcat_ldpc_workspace_bytes` (`64`-Cand FT8 Skimmer Batch)** | `174 x 64 B` transposed candidate APPs (`11,136 B` -> `11,200 B`) + `498 edges x 64 B` c2v messages (`31,872 B`) + `64`-lane syndrome & best-metric trackers (`1,984 B`) | **`45,056 B` (`44.0 KiB`)** | `<= 768 B` |
| **`bobcat_vara_hf_workspace_bytes` (Stateful `IR-HARQ`)** | Persistent `2,048 x int16_t` multi-round soft-LLR accumulator (`4,096 B`) + `QRN` symbol variance scratch (`2,048 B`) + session metadata (`256 B`) + `16,384 B` `LDPC/WAVA/OSD` decode slab | **`22,784 B` (`22.25 KiB`)** | `<= 768 B` |

---

## 4. Concrete Zero-Spill SIMD Micro-Kernel Register Plans

Every hot loop below has been explicitly allocated against the hardware vector register file (`32` `%zmm` + `7` `opmask` `k1..k7` on `AVX-512`; `16` `%ymm` on `AVX2`; `32` `128`-bit `v0..v31` `Q`-registers on `ARMv8.0-A NEON`). Peak live registers stay strictly below architectural limits to guarantee **`0` compiler spill slots**.

### 4.1 1-Instruction `VGF2P8AFFINEQB` Field & Dual-Basis Isomorphisms

Hardware `vgf2p8mulb` and `vgf2p8affineinvqb` hardcode the AES field $`\mathbb{F}_{2^8} \cong \mathbb{F}_2[x]/(x^8 + x^4 + x^3 + x + 1)`$ (`0x11B`). On Zen 5 (`ripper`), `vgf2p8mulb`, `vgf2p8affineqb`, and `vgf2p8affineinvqb` each execute at **`2.05–2.11 cycles` latency** and **`0.51–0.53 cycles` reciprocal throughput** (`2` instructions/cycle). A single `_mm512_gf2p8affine_epi64_epi8(v, M_vec, 0x00)` transforms `64` bytes simultaneously between any supported field/basis and `0x11B`:

| Field Profile Enum | Polynomial & On-Wire Basis | Ingress `M_fwd` (`-> 0x11B` AES) | Egress `M_inv` (`0x11B ->` Wire) | Target Standards |
| :--- | :--- | :--- | :--- | :--- |
| `BOBCAT_GF256_0X11D` | $`x^8 + x^4 + x^3 + x^2 + 1`$ (`0x11D`) | `0xff5533110f050301ULL` *(row-MSB)* | `0xff5533110f050301ULL` *(self-inverse)* | ISO QR (`fcr=0`), `libcimbar`, `FX.25`, `IL2P` (`fcr=1`) |
| `BOBCAT_GF256_0X12D` | $`x^8 + x^5 + x^3 + x^2 + 1`$ (`0x12D`) | `0xf718155f1019300fULL` | `0xd2190a08486c6144ULL` | ISO DataMatrix ECC 200 (up to `(243,175)`), Aztec-8 |
| `BOBCAT_GF256_0X187_STD` | $`x^8 + x^7 + x^2 + x + 1`$ (`0x187`, std) | `0x9f829abc34466cb8ULL` | `0x8dfe88e4e27a56fcULL` | `CCSDS 131.0-B` standard representation (`fcr=112, prim=11`) |
| `BOBCAT_GF256_0X187_DUAL` | `0x187` Berlekamp Dual-Basis | `0xf7fbd03d910e678eULL` | `0x5123cccfe1bb45a0ULL` | `CCSDS RS(255,223)` on-air telemetry (1-op composed map!) |

*(Bit-convention guard: `test_gfni_isomorphisms.cpp` exhaustively checks all $`65{,}536`$ byte pairs $`\phi(a \cdot_{\mathrm{poly}} b) = \phi(a) \cdot_{\mathtt{0x11B}} \phi(b)`$ and $`\phi^{-1}(\phi(a)) = a`$ on hardware `vgf2p8affineqb` during `ctest` so row-MSB `0xff5533110f050301` vs bit-reversed conventions can never drift. On `AVX2`/`SSSE3`/`NEON`/`WASM`, the same linear map executes via `2` `16`-byte nibble LUT registers `tbl_lo[x & 0x0F] ^ tbl_hi[x >> 4]`, using `3` vector registers and `0` spills.)*

### 4.2 `bobcat_rs1b` Single-Word & 64-Lane Lockstep `S = 1 B` RS (`riBM` + Chien + Free Forney)

1. **Single-Codeword `1-ZMM` `49-Byte` Padded `riBM` (`2t <= 32`, `94.4 ns` QR 2-M / `192.4 ns` `RS(155,125)` / `225.9 ns` CCSDS `(255,223)`):**
   - **Syndrome Ingress (`11 / 32` ZMMs live):** Map codeword bytes to `0x11B` once via `vgf2p8affineqb`. Evaluate `32` syndromes $`S_0 \dots S_{31}`$ in parallel across `32` byte lanes using stride-`2` / stride-`4` Horner power steps (`zmm0..zmm3` data blocks, `zmm4` syndrome accumulator, `zmm5..zmm8` precomputed $`\alpha_j^{64}`$ root multipliers, `zmm30..zmm31` iso constants).
   - **In-Register `49-Byte` `riBM` Key-Equation Loop (`7 / 32` ZMMs + `2` opmasks live, `0` memory touches!):**
     For $`2t \le 32`$ ($`t \le 16`$), the padded `riBM` polynomial width is $`3t + 1 \le 49 \le 64`$ bytes — fitting **entirely inside a single `%zmm` register**:
     * `zmm0`: $`\hat{\Delta}^{(r)}[0..48]`$ (initialized with $`S_0 \dots S_{2t-1}`$ in `[0..2t-1]` and $`1`$ at lane `3t`).
     * `zmm1`: $`\hat{\Theta}^{(r)}[0..48]`$ (auxiliary copy initialized identical to `zmm0`).
     * `zmm2`: `vpbroadcastb` of current discrepancy byte $`\delta_r = \hat{\Delta}^{(r)}[0]`$.
     * `zmm3`: `vpbroadcastb` of nonzero scale scalar $`\gamma_r`$ (initialized to `0x01`).
     * `zmm4`: Constant `1`-byte right-shift permutation index `[1, 2, ..., 48, 63, ...]`.
     * `k1`: Swap condition mask $`(\delta_r \ne 0) \land (k_r \ge 0)`$ computed purely in scalar GPRs and broadcast to `k1` (`kmovq`).
     * **Per-iteration body (`2t` unrolled steps, `0` branches, `0` field inversions):**
       `zmm5 = vgf2p8mulb(zmm3, vpermb(zmm4, zmm0))` ($`\gamma_r \cdot (\hat{\Delta}^{(r)} \gg 1)`$),
       `zmm6 = vgf2p8mulb(zmm2, zmm1)` ($`\delta_r \cdot \hat{\Theta}^{(r)}`$),
       `zmm1 = vpblendmb_k1(zmm1, vpermb(zmm4, zmm0))`,
       `zmm0 = vpxord(zmm5, zmm6)`, plus branchless GPR `cmov` update of $`(\gamma_{r+1}, k_{r+1})`$.
     * **Free Forney Property:** After `2t` steps, lanes `[0 .. t-1]` of `zmm0` already contain the pre-scaled Forney error evaluator $`\hat{\Omega}(x)`$, and lanes `[t .. 2t]` contain $`\hat{\Lambda}(x)`$! *(For DataMatrix `2t in {36, 68}`, dispatches to a `2-ZMM` / `4-ZMM` register-pair specialization keeping `<= 14 / 32` ZMMs live, `432.8 ns` at `(243,175)`.)*
   - **Chien + `vgf2p8affineinvqb` Forney (`16 / 32` ZMMs live):** Evaluate $`\hat{\Lambda}_{\mathrm{even}}(\alpha^{-i})`$ and $`\hat{\Lambda}_{\mathrm{odd}}(\alpha^{-i}) = \alpha^{-i}\hat{\Lambda}'(\alpha^{-i})`$ across `64` positions per ZMM sweep; roots satisfy `k1 = vpcmpub_eq(Lambda_even, Lambda_odd)`. Invert `Lambda_odd` in **one instruction** via `vgf2p8affineinvqb(Lambda_odd, I_8, 0)` (`2.11 cyc`), multiply by $`\hat{\Omega}(\alpha^{-i}) \cdot \alpha^{i(1-fcr)}`$, mask by `k1`, map egress via `vgf2p8affineqb`, and XOR onto the staged output codeword.

2. **64-Lane Transposed Batch & 64-Lane Lockstep Single-Codeword `GMD + Bit-Aware Chase-II` (`0`-Spill `8`-Coeff Register Tile):**
   - **Why Naive 64-Lane `riBM` Spills (and How Carbon Prevents It):** In 64-lane transposed layout (`1` codeword or Chase hypothesis per byte lane across `64` ZMM lanes), $`\hat{\Delta}[0..48]`$ and $`\hat{\Theta}[0..48]`$ span $`98`$ ZMM vectors (`6,272 B`). Attempting to hold all `49` polynomial indices in registers forces the compiler to spill `> 30` ZMMs onto the stack.
   - **Exact Zero-Spill L1D Register-Tiled Design (`20 / 32` ZMMs, `12 / 16` YMMs, `22 / 32` NEON Q-regs):**
     * Pin `Delta[0..48]` (`3,136 B`) and `Theta[0..48]` (`3,136 B`) inside the caller's `64 B`-aligned L1D arena (`6.2 KiB` total).
     * Hold `4` loop-invariant per-lane state vectors permanently in registers across each step `r`:
       `zmm0 = gamma_vec`, `zmm1 = delta_r_vec` (`Delta[0]`), `zmm2 = k_signed_vec`, and `k1 = swap_mask` (`(delta_r != 0) & (k_signed >= 0)`).
     * Sweep `j = 0 .. 3t` in **unrolled tiles of `8` coefficients** (`zmm4..zmm11` loading `Delta[j+1..j+8]`, `zmm12..zmm19` loading `Theta[j..j+7]`): **exact live count = `20 / 32` ZMMs (`0` spills!)**.
     * On **`AVX2`** (`16` YMMs): `4` control YMMs (`gamma`, `delta_r`, `k_vec`, `swap_blend_mask`) + **tile of `4` coefficients** (`4` `Delta` + `4` `Theta` + `2` mul scratch) = **`14 / 16` YMMs live (`0` spills!)**.
     * On **`ARMv8.0-A NEON`** (`32` Q-regs, non-GFNI tower/bit-matrix multiply): `4` control Q-regs + `4` log/tower `tbl` constant Q-regs + **tile of `6` coefficients** (`6` `Delta` + `6` `Theta` + `2` scratch) = **`22 / 32` Q-regs live (`0` spills!)**.
   - **Single-Codeword 64-Lane Lockstep Soft Mode (`1.35 µs` QR 2-M / `3.93 µs` `libcimbar`):** Compute base syndromes $`S_0 \dots S_{2t-1}`$ *once*, broadcast across `64` lanes, inject `64` Gray-ordered bit-flip / GMD erasure syndrome deltas in $`O(t)`$ XORs, run one 64-lane lockstep `riBM`+Chien+Forney pass, collapse duplicate converged lanes via 64-bit syndrome/edit hash dedup, and pass the unique top-2 survivors (`best_metric`, `second_metric`) to `bobcat_verify`.

### 4.3 `19.9 ns` Branchless Turyn `Golay(24, 12)` (`0xC75`) & Reduced Syndrome Trellises

- **Turyn 3-Block Decomposition (`bobcat_golay24_decode_soft`):**
  1. Load `24` `int8_t` LLRs and apply the verified `6 x 4` Turyn bit permutation `[2,3,1,0, 6,18,4,15, 12,13,19,9, 11,10,16,21, 7,22,20,8, 5,14,23,17]` via `1` `vpermb` (`AVX-512`) / `vpshufb` pair (`AVX2`) / `vtbl2` (`NEON`), partitioning the frame into three `8`-bit extended-Hamming blocks $`(A, B, C)`$.
  2. Within each `8`-bit block, evaluate the `16 x 16` (`t_1, t_2` coset index, internal parity `p`) `int16_t` correlation matrix via a 3-stage in-register butterfly and reduce over internal parity via `vpmaxsw` (packing `(score << 4) | best_code4` into `int16_t` so `vpmaxsw` tracks the winning `4`-bit sub-symbol **for free without `vpblendvb`!** — max block score $`8 \times 127 = 1{,}016 \lt 2{,}047`$, so `(score << 4) | idx4` fits cleanly in signed `int16_t`!).
  3. Combine the `64` coupled Turyn coset triples $`(t_1, t_2, t_1 \oplus t_2)`$ across blocks $`A, B, C`$ in `4` `%zmm` registers (`64 x int16_t` scores) via `vpaddsw` and reduce with a `6`-step horizontal `vpmaxsw` tree to extract both `best_metric` and the exact runner-up rival `second_metric` for `bobcat_verify`.
  4. **Register & Latency Audit:** `AVX-512`: **`14 / 32` ZMMs**, `~64` cycles (**`19.9 ns` @ `3.2 GHz`**); `AVX2`: **`13 / 16` YMMs** (**`39.8 ns`**); `ARMv8.0-A NEON`: **`24 / 32` Q-regs** (**`106.2 ns`** Pi 5 @ `2.4 GHz`, **`170.0 ns`** Pi 4 @ `1.5 GHz`), `0` branches, `0` spills.
- **Reduced Syndrome Trellises (`POCSAG eBCH(32,21)` `14,972` branches, `BT (15,10)` `220` branches, `CCSDS BCH(63,56)` `16`-coset, `GPS [30,24,4]` `1,052` branches):**
  Time-varying parity-check column transitions are precompiled into compact `.rodata` shuffle descriptors; active syndrome states (`<= 64` `int16_t` metrics = `2` ZMMs / `4` YMMs / `8` NEON Q-regs) execute branchless `add-compare-select` in `~120–220 ns` with `0` spills.

### 4.4 `4.16 µs` `K = 9` (`256`-State) 4-Pass `WAVA` & 1-Register `K = 4 / 5` Soft/List-Viterbi

1. **`K = 9` (`256`-State) 4-Pass Tail-Biting `WAVA` (`bobcat_wava_tb_decode_soft`):**
   - **`AVX-512` Full In-Register State Machine (`22 / 32` ZMMs + `4` opmasks live, `0` state-metric RAM traffic!):**
     * `zmm0..zmm7` (`8` ZMMs): All `256` trellis state metrics (`256 x int16_t = 512 B`) remain **100% resident in `zmm0..zmm7`** across all `4 x 64 = 256` trellis stages!
     * `zmm8..zmm15` (`8` ZMMs): Interleaved even/odd predecessor butterfly outputs (`vpermi2w` across pairs `(zmm0,zmm4)..(zmm3,zmm7)`).
     * `zmm16..zmm19` (`4` ZMMs): Constant generator polynomial branch-sign tables.
     * `zmm20..zmm21` (`2` ZMMs): Stage `t` broadcast branch metric $`(\pm L_{2t} \pm L_{2t+1})`$ and periodic bias floor vector (renormalizing every `16` stages so `int16_t` never saturates).
     * `k1..k4` (`4` `64`-bit opmasks): `vpcmpgtw` emits `256` survivor bits directly into `k1..k4`, written sequentially (`4 x kmovq` = `32 B`/stage) into the `8 KiB` L1D survivor ring!
     * Measured/modeled budget: **`4.16 µs`** (`AVX-512`), deterministic constant runtime.
   - **`AVX2` (`16` YMMs) & `ARMv8.0-A NEON` (`32` Q-regs) Zero-Spill Strategy:**
     * On **`AVX2`**, `256 x int16_t` = `16` YMMs, so holding all 256 states in `int16_t` at once would spill. Instead, we use a **2-half L1D ping-pong tile (`128` states = `4` predecessor YMMs -> `4` output YMMs + `2` branch-sign YMMs + `2` BM/bias YMMs = `12 / 16` YMMs live, `0` stack spills, `7.36 µs`)** over a `512 B` L1D-aligned state array.
     * On **`ARMv8.0-A NEON`**, the same `128`-state tile holds `8` predecessor Q-regs + `8` output Q-regs + `4` sign/BM Q-regs = **`20 / 32` Q-regs live (`0` spills, `18.3 µs` Pi 5 / `29.4 µs` Pi 4)**.
2. **1-Register `K = 4 / 5` (`BLE Coded PHY` / `M17`) & `FM0 / Miller-M` Trellis:**
   - All `16` states of `M17` `K = 5` (`031, 027`) live in **one `128`-bit register (`16 x int8_t`, `4`-bit quantized LLRs within `0.08 dB` of `fp32`)** using `7` registers total (`22 cyc/bit` = `145 Mbps` Zen 5 / `109 Mbps` Pi 5 / `68 Mbps` Pi 4).
   - When `L = 1` fails outer `CRC-16`/`CRC-24` (or `CCSDS` outer `RS(255,223)`), **Adaptive Serial List-Viterbi** extracts paths $`\ell = 2 \dots L_{\max}`$ lazily via trellis merge-detour min-heap in the caller's `16 KiB` arena, re-encoding `CCSDS` candidates to verify exact Euclidean path distance (`0` silent telemetry corruptions).

### 4.5 Per-Graph-Scaled `int8` Layered Min-Sum BP & Nibble-LUT Lockstep Gray-Code `OSD`

- **`bobcat_ldpc_hf` Layered Min-Sum BP (`9` Vector Registers Live, `0` Spills):**
  - Check-node loop (`d_c <= 7` for `FT8(174,91)`, `MSK144(128,80)`, `FST4`, `CCSDS TC-LDPC`, `codec2`) holds `zmm0 = min1`, `zmm1 = min2`, `zmm2 = min1_edge_idx`, `zmm3 = sign_xor`, `zmm4..zmm7` streaming extrinsic variable messages `APP[v] - c2v[e]`, and `zmm8` scale/offset constant (`9 / 32` ZMMs, `9 / 16` YMMs, `11 / 32` NEON Q-regs).
  - Applies **graph-specific fixed-point shift-subtract scaling** stored in `bobcat_ldpc_graph_t`: `m - (m >> 3)` (**`7/8`** for `codec2 HRA_112_112`) vs `m - (m >> 2)` (**`3/4`** for `CCSDS` & `FT8`).
- **`bobcat_osd` Bit-Packed RREF + Cross-ISA Nibble-`vpshufb`/`vtbl` Discrepancy Sweep (`5.49 µs` `[208,72]_2` QR-H):**
  - **RREF:** Permutes `n <= 256` columns by descending `|LLR|` (or post-BP APP reliability!) into `128 x 256`-bit `[I_k | P]` rows and eliminates via `256`-bit `vpxor` (`~600–900 ns`).
  - **Portable Nibble-Shuffle Soft Discrepancy Kernel (Works on `AVX-512`, `AVX2`, `SSSE3`, `ARMv8.0-A NEON`, and `WASM SIMD128` Without Gather or `VPOPCNTDQ`!):**
    Partition the `m = n - k <= 136` parity columns into `C <= 34` `4`-bit nibbles. Precompute `C` `16`-byte half-LLR subset-sum tables `NibCost[c][0..15]` (`544 B` total — fits in registers or hot L1D!). Evaluating **16 (`NEON`/`SSSE3`/`WASM`), 32 (`AVX2`), or 64 (`AVX-512`)** Gray-code test error patterns in lockstep requires only **`1` `vpshufb` (`vtbl1q_u8` / `i8x16.swizzle`) + `1` widening `uint16_t` add per parity nibble** (`0` branches, `0` memory gathers, `18 / 32` ZMMs / `14 / 16` YMMs / `20 / 32` NEON Q-regs live!). Any lane beating `second_metric` is immediately finalized at exact `int32_t` precision, while Dorsch's sorted MRB prefix sum $`\sum_{i=1}^{p+1} \lvert L_{(i)} \rvert`$ supplies the exact analytic $`B_{\mathrm{unsearched}}(y)`$ term for `bobcat_verify`.

### 4.6 Fixed-Point Q15 Per-Symbol `QRN` Impulse-Noise Variance Preprocessor

- `bobcat_soft_qrn_preprocess` processes each OFDM/multicarrier symbol interval `t` across `8` vector registers (`0` spills, `0` floating-point divisions):
  1. Computes trimmed symbol residual energy / MAD proxy $`\hat{\sigma}_t^2`$ via saturating Q15 `vpmaddwd` / `vmull_s16` and compares against robust frame baseline $`\hat{\sigma}_{\mathrm{base}}^2`$.
  2. Scales symbol LLRs via Q15 rounding high-multiply (`vpmulhrsw` on x86 / `vqrdmulhq_s16` on `ARMv8.0-A NEON`) by $`w_t = \min(1, \hat{\sigma}_{\mathrm{base}}^2 / \hat{\sigma}_t^2)`$.
  3. Zeroes lightning/static outliers exceeding the Huber threshold ($`4.5 \hat{\sigma}_{\mathrm{base}}`$) directly to `LLR = 0` (`erasure`), setting `BOBCAT_QUAL_QRN_IMPULSE_BLANKED` in `signal_quality_flags` and cutting 2-round `3.0 dB` HF impulse failures by **`6.6x` (`414 -> 63 / 1,024`)**.

---

## 5. Self-Contained `bindings/{rust,go,python}/` Plan (`0` Root Manifests)

Following `catid/ocelot`'s exact packaging discipline (`audit_isa.py` fails immediately if any `Cargo.toml`, `go.mod`, `pyproject.toml`, `setup.py`, or `package.json` appears in the repo root):

1. **Rust (`bindings/rust/`):**
   - Workspace `Cargo.toml` (`members = ["bobcat-sys", "bobcat"]`), **`0` external `crates.io` dependencies**.
   - `bobcat-sys/build.rs` compiles `src/core/*.cpp` + `bobcat_kernels_scalar.cpp` in one `cc::Build` with `BOBCAT_BASELINE_ISA_FLAGS`, and compiles each `src/kernels/bobcat_kernels_<isa>.cpp` in its **own separate `cc::Build` invocation** with its exact ISA flag set — guaranteeing per-TU ISA isolation inside `cargo test`!
   - `bobcat` safe crate provides `AlignedArena` (`std::alloc::Layout::from_size_align(bytes, 64)` allocated *once* at arena creation, `0` decode allocs), `Rs1bCodec`, `Golay24`, `ShortTrellis`, `ViterbiWava`, `OsdDecoder`, `LdpcHf`, and `VaraHfSession`, returning strongly typed `Result<VerifiedDecode, UnconfirmedReason>`.
2. **Go (`bindings/go/`):**
   - `go.mod` (`module github.com/catid/bobcat/bindings/go`), `build_native.sh` compiling `libbobcat_cgo.a` with strict per-TU baseline/SIMD flags.
   - `bobcat.go` allocates `64`-byte-aligned C arenas via `posix_memalign` (freed deterministically via `Arena.Close()`) so Go's GC never relocates active arena pointers; verified under `go vet ./...`, `go test -race ./...`, and `GOEXPERIMENT=cgocheck2 go test ./...`.
3. **Python (`bindings/python/`):**
   - `pyproject.toml` + `setup.py` with a custom `PerIsaBuildExt` subclass that overrides per-file compiler flags on each `.cpp` TU and links `_libbobcat.so` with `-fvisibility=hidden -Wl,--version-script=../../cmake/bobcat.map` (exact `50/50` `@@BOBCAT_1.0` exports).
   - Pure-stdlib `ctypes` + buffer-protocol (`memoryview` / `bytearray` / zero-copy `numpy.ndarray` when passed) Python package `bobcat`, verified via `pytest -v`.

---

## 6. Milestone `M0 -> M4` Execution Plan, Parallel Swarm Topology & Competitor Shootouts

### 6.1 Milestone Schedule & Hard Exit Criteria

| Milestone | Scope & Core Deliverables | Parallel Swarm Workers (`workspace:"share"`, Disjoint Files!) | Hard Quantitative & Functional Exit Gates (`ripper`) |
| :---: | :--- | :--- | :--- |
| **`M0` — Scaffold, Gates, `BOBCAT_1.0` ABI & `bobcat_verify`** | `AGENTS.md`, `CMakeLists.txt` (8 TUs), `cmake/bobcat.map` (`50` exports), `include/bobcat*.h`, `bobcat_dispatch`, `bobcat_soft` (LLR + QRN), `bobcat_verify` (Forney + $`H_0`$), `audit_isa.py`, `verify_patent_clean.py`, `verify_perf_gates.py`, Lean 4 scaffold (`VerifyGate.lean`). | `w-build-core` (`CMakeLists.txt`, `include/`, `src/core/bobcat_{dispatch,api}.cpp`) · `w-soft-verify` (`bobcat_verify.cpp`, `bobcat_fixed_math.hpp`, QRN SIMD) · `w-qa-gates` (`scripts/*.py`, `bench/scripts/verify_github_math.py`, `tests/test_c99_abi.c`) · `w-lean-m0` (`proofs/bobcat_bounds/` scaffold + `VerifyGate.lean`) | `ctest` 100%, `audit_isa.py == 0` (`50` exports, `0` SIMD leaks, `0` spills), `verify_patent_clean.py == 0`, pure-noise $`H_0`$ test `0 / 100,000` false accepts at $`\varepsilon = 10^{-6}`$, VTC non-mutation test 100%. |
| **`M1` — `bobcat_rs1b` Multi-Poly `S = 1 B` Batch & Soft Optical Engine** | `0x11D`/`0x12D`/`0x187`/`CCSDS Dual` 1-op `GFNI` + `AVX2`/`SSSE3`/`NEON`/`WASM`/`Scalar`; `1W` (`49 B` `riBM`) & `64`-lane batch RS; `O(t^2)` GMD + `64`-lane lockstep Bit-Aware `Chase-II` + dedup; QR Format/Version dual-copy Soft-ML; `libcimbar` `GF(2)` bit-erasure glare solver (`bobcat_gf2_erasure_solve`). | `w-rs1b-tables` (`bobcat_rs1b_tables.cpp`, QR hdr Soft-ML, glare solver) · `w-rs1b-gfni` (`bobcat_kernels_{avx512_gfni,avx2_gfni}.cpp`) · `w-rs1b-portable` (`bobcat_kernels_{avx2,ssse3,neon_v80,wasm_simd128,scalar}.cpp`) · `w-bench-m1` (`bench/competitors/{zxing,quirc,libcorrect,libfec}`) · `w-lean-m1` (`Gf256Iso.lean`, `RibmForney.lean`) | Exhaustive `65,536`-pair GFNI KAT pass; cross-ISA bit-exact across `> 100,000` vectors; Zen 5 `RS(155,125)` 1W `<= 210 ns` (`>= 100x` `libZXing`), batch-64 `<= 50 ns/word` (`>= 440x` `libZXing`), 64-trial soft `<= 4.2 µs`; `CCSDS (255,223)` dual 1W `<= 250 ns`; OpenCV `960`-scan QR replay `0` false payloads. |
| **`M2` — `bobcat_golay_short`, `bobcat_viterbi_wava` & `bobcat_osd`** | `19.9 ns` Turyn `Golay(24,12)` (`0xC75`); `POCSAG`/`BT`/`CCSDS BCH`/`GPS` reduced syndrome trellises; 1-reg `K=4/5/7` Soft & Adaptive `List-Viterbi` (incl. `CCSDS` RS re-encode scorer); `4.16 µs` `K=9` 4-pass `WAVA`; `FM0/Miller` MLSE; bit-packed RREF + nibble-LUT Gray `OSD-1..3` (`k <= 128`: `eBCH(128,64)`, `(64,24)`, `QR-H/Q` `[208,72]_2`, `IL2P` 15B). | `w-golay-trellis` (`Golay` + 4 reduced syndrome trellises across all ISAs) · `w-viterbi-wava` (`K=4/5/7` List-Viterbi + `K=9` WAVA + `FM0/Miller` MLSE) · `w-osd-simd` (`bobcat_osd` RREF + nibble-LUT Gray `OSD-1..3` + `QR-H` binary image) · `w-bench-m2` (`bench/competitors/libm17`, `libfec` Viterbi) · `w-lean-m2` (`GolayTuryn.lean`, `ShortDistances.lean`, `OsdMetric.lean`) | `Golay(24,12)` exact ML match `4,096/4,096` words & `<= 25 ns` Zen 5 (`+1.9..2.2 dB` over `libm17` hard); `K=9` WAVA `<= 4.8 µs` Zen 5 (`<= 2.20 dB` @ 1% FER on `(128,64)`); `QR V1-H` `[208,72]_2` `OSD-2` `<= 6.5 µs` (`>= +4.0 dB` over Hard-BM); `CCSDS K=7 + RS` `0 / 1,536` silent wrong frames at `2.0 dB`. |
| **`M3` — `bobcat_ldpc_hf`, Open `VARA HF` `IR-HARQ` & Gated Wireless** | Per-graph-scaled `int8` layered min-sum BP (`1T` + `64`-cand skimmer batch) + BP-ordered `OSD-2/3` (`FT8`, `MSK144`, `FST4`, `CCSDS TC-LDPC`, `codec2`); stateful `bobcat_vara_hf` (`QRN` + `K=9` WAVA / `eBCH(128,64)` control + RC-`QC-LDPC` sys-repeat+parity `IR-HARQ` + optional `6 B` `Serval` framing); gated `BLE Coded PHY`, `EPC Gen2 RFID`, corroborated `ADS-B Mode S`. | `w-ldpc-simd` (`bobcat_ldpc_hf` `1T`/batch BP + BP-OSD across ISAs) · `w-vara-harq` (`bobcat_vara_hf.cpp` + RC-`QC-LDPC` tables) · `w-wireless-gated` (`bobcat_wireless.cpp`: `BLE`, `EPC Gen2`, corroborated `ADS-B`) · `w-bench-m3` (`bench/competitors/{ft8_lib,codec2}` + Watterson/`QRN` harness) | `FT8(174,91)` `1T` BP `<= 15 µs`, `BP+OSD-2` `+0.5..1.5 dB` vs `ft8_lib` (`0 / 32,768` noise false accepts); `codec2 HRA_112_112` `7/8` scale matches float BP; Watterson + `QRN` 2-round `IR-HARQ` `>= +6.0 dB` over hard RS & `>= 5x` impulse failure reduction; `EPC Gen2` `L=1` `0x` `CRC-16` FA inflation (`>= 10^6` noise trials). |
| **`M4` — Bindings, `28`-Theorem Lean 4 Suite, Pinned CSVs/Charts & `v1.0.0` Gate** | `bindings/{rust,go,python}/`, complete `28`-theorem `lake build`, idle pinned-core `results/*.csv`, `plot_benchmarks.py` PNG charts (visually inspected), `README.md` + `BENCHMARKS.md` + `math.md` + `math_details.md` + `code_math.md` + `docs/math/*.md`. | `w-bindings-rust-go` (`bindings/rust/`, `bindings/go/`) · `w-bindings-py` (`bindings/python/`) · `w-docs-charts` (`README.md`, `BENCHMARKS.md`, `math*.md`, `docs/math/`, `docs/charts/`) · `w-pillar0-qa` (final full-matrix `verify_perf_gates.py`, `audit_isa.py`, `verify_patent_clean.py`, `verify_github_math.py`) | `cargo test`, `GOEXPERIMENT=cgocheck2 go test -race`, `pytest`, `lake build` (`28` theorems, `0` `sorry`, `0` native eval axioms), `audit_isa.py == 0`, `verify_patent_clean.py == 0`, `verify_perf_gates.py == 0`, `verify_github_math.py == 0` (`0/0/0`). |

*(Separation-of-Powers Rule: `w-qa-gates` / `w-pillar0-qa` exclusively owns floor thresholds in `scripts/verify_perf_gates.py` and `bench/`; kernel authors may run benchmarks on `ripper` but never loosen floors or delete matrix rows.)*

### 6.2 Exact Head-to-Head Competitor Benchmark Harnesses (`bench/competitors/`)

`bench/scripts/fetch_and_build_competitors.sh` links against system libraries already installed on `ripper` and builds lightweight pinned-commit C/C++ sources in `/tmp/bobcat_competitors` (never polluting the `catid/bobcat` git tree):

1. **`libZXing` (`/lib/x86_64-linux-gnu/libZXing.so.3` installed on `ripper`):** Linked directly against `ZXing::ReedSolomonDecode` over `GF(256)` (`0x11D` QR & `0x12D` DataMatrix) across all `9` canonical barcode/telemetry profiles (`QR 1-L` through `CCSDS (255,223)`).
2. **`dlbeer/quirc` (pinned commit, scalar C `quirc` RS):** Built isolated as `libquirc_bench.a` to benchmark `QR 1-L .. 10-L` hard Berlekamp–Massey (with explicit documentation of `quirc`'s Ver 10-L layout quirk) and end-to-end `960`-image synthetic degraded QR corpus recovery.
3. **`quiet/libcorrect` & `ka9q/libfec` (pinned commits):** Built isolated in `/tmp/bobcat_competitors` to benchmark `RS(155,125)` (`sz3/libcimbar` workload), `CCSDS RS(255,223)` dual-basis, `K=7` (`(255,223)` inner) & `K=9` Viterbi, and hard `Golay(24,12)` throughput & `Eb/N0` waterfalls.
4. **`M17-Project/libm17` (pinned commit):** Benchmarks `M17` `LICH` `Golay(24,12)` hard LUT vs `Bobcat` `19.9 ns` branchless Turyn Soft-ML (`+1.9..2.2 dB`) and `M17` `LSF` `K=5` Viterbi vs `Bobcat` 1-register `4`-bit Soft-Viterbi + posterior-gated `L=8` `CRC-16` List-Viterbi (`+0.95..1.24 dB`).
5. **`kgoba/ft8_lib` (pinned commit):** Benchmarks `ft8_lib` scalar min-sum `bp_decode` on `LDPC(174,91)` over simulated `8-FSK` AWGN & multi-signal crowded-band windows against `Bobcat` `12.6 µs` SIMD layered min-sum BP + `BP-ordered OSD-2/3` (`1T` latency, `64`-peak skimmer throughput, weak-signal sensitivity `+0.5..1.5 dB`, and `32,768`-frame pure-noise false-accept audit).
6. **`drowe67/codec2` (`/lib/x86_64-linux-gnu/libcodec2.so.1.2` installed on `ripper`):** Benchmarks `mpdecode_core` sum-product BP on `HRA_56_56` `(112,56)`, `HRA_112_112` `(224,112)`, and `DATAC` `(256,128)` over `AWGN`, CCIR `Watterson` 2-ray HF fading (`0.5–2.5 ms` delay, `0.2–2.0 Hz` Doppler), and `QRN` atmospheric impulse channels against `Bobcat` `7/8`-scaled SIMD BP + `OSD-2` + `QRN` preprocessor.

---

## 7. Fail-Closed Verification Gates & `28`-Theorem Lean 4 Proof Plan

### 7.1 Three Mechanical Pre-Commit / Pre-Push Python Gates (`exit != 0` Blocks Landing)

1. **`python3 -B scripts/audit_isa.py --hooks-off --require-shared --check-linked-elfs`:**
   - Disassembles every `.o` under `build/` via `objdump -d`: asserts **`0`** XMM/YMM/ZMM/BMI/POPCNT/LZCNT/AES/PCLMUL/GFNI opcodes in `bobcat_core_obj` and `bobcat_kernels_scalar.cpp.o`, **`0`** EVEX (`%zmm`/`{k1}`) in `ssse3`/`avx2`/`avx2_gfni`, **`0`** `vgf2p8*` in `avx2`/`avx512`, and **`0`** SVE (`z0..z31`/`p0..p15`), `pmull`/`pmull2`, `aese`/`aesmc`, `eor3`/`rax1`/`xar`, or `udot`/`sdot` in `bobcat_kernels_neon_v80.cpp.o`.
   - Parses compiler `.su` (`-fstack-usage`) files + hot-loop disassembly to enforce **`0` vector register stack spills** (`vmovdqa*`/`vmovups`/`stp q` to `%rsp`/`%rbp`/`sp` inside inner kernel loops) and per-function stack `< 1,024 B`.
   - Audits `nm -D --defined-only libbobcat.so`: asserts **exact `50` `@@BOBCAT_1.0` exported symbols** matching `cmake/bobcat.map`, `0` dynamic allocation symbol imports (`malloc`, `free`, `operator new`, `__cxa_throw`), `-fno-lto`, and **`0` root package manifests** outside `bindings/{rust,go,python}/`.
2. **`python3 -B scripts/verify_patent_clean.py`:**
   - Fail-closed full-tree scanner across `include/`, `src/`, `tests/`, `bench/`, `bindings/`, `proofs/`, `scripts/`, `docs/`, and `*.md` (`0` exceptions, `0` allowlists for banned algorithms).
   - Rejects any match (`exit 1`) against character-escaped patent-encumbered token patterns:
     * Universal noise-guessing family: `r"\b(?:ORB|S|SR)?\x47\x52\x41\x4e\x44(?:AB)?\b"` and structural lookalikes (`noise_mask_guess`, `ranked_noise_mask`, `crc_noise_guess`).
     * Post-2009 channel-splitting / precoded sequential list family: `r"\b\x50\x6f\x6c\x61\x72(?:Code|Decode|SCL|CASCL)?\b"` (case-insensitive `\x50\x6f\x6c\x61\x72` word match) and `r"\b\x50\x41\x43\b"`.
     * Cellular/fountain SEP identifiers (`3GPP_BG1`, `3GPP_BG2`).
3. **`python3 -B scripts/verify_perf_gates.py --check-source` & CSV Matrix Mode:**
   - `--check-source` verifies `AGENTS.md` Spec Anchor synchronization, `0` dead `bobcat_kernel_vtable_t` slots, `>= 1` non-test production caller for every documented kernel, and mandatory `bobcat_verify_evaluate()` invocation on every soft/list/erasure decode return path.
   - CSV mode enforces `>= 1.00x` speedup over incumbents (`libZXing`, `quirc`, `libcorrect`, `libfec`, `libm17`, `ft8_lib`, `codec2`), `<= 5%` variance band vs pinned `results/*.csv` floors, and empirical false-acceptance rate $`P_{\mathrm{FA}} \le 10^{-6}`$ on pure-noise and out-of-vocabulary holdout suites.
4. **`python3 -B bench/scripts/verify_github_math.py README.md BENCHMARKS.md math.md math_details.md code_math.md docs/math docs/plans/ROADMAP_CARBON.md`:**
   - Requires `exit == 0` (`local_errs=0, gfm_errs=0, mathjax_tex_errs=0`) across live GitHub GFM API, real `mathjax-full` v3 SVG compilation, and local syntax/link checks.

### 7.2 Zero-Mathlib Lean 4 Formalization Plan (`proofs/bobcat_bounds/`, `28` Pure-Kernel Theorems)

Built with `leanprover/lean4:v4.35.0-rc2` (`~/.elan/bin/lake build` on `ripper`), zero Mathlib dependencies, `0` `sorry`, and `AxiomAudit.lean` mechanically rejecting `Lean.ofReduceBool` / `Lean.trustCompiler`:

1. **`BobcatBounds/Gf256Iso.lean` (`6` theorems):**
   - `irreducible_gf256_polys`: Polynomial irreducibility over $`\mathbb{F}_2[x]`$ of `0x11B`, `0x11D`, `0x12D`, and `0x187`.
   - `gfni_iso_0x11d_hom_involutive`: Certifies `0xff5533110f050301` is a self-inverse ($`M^2 = I_8`$) field isomorphism $`\mathbb{F}_2[x]/(\mathtt{0x11D}) \xrightarrow{\sim} \mathbb{F}_2[x]/(\mathtt{0x11B})`$.
   - `gfni_iso_0x12d_hom_bijective`: Certifies `0xf718155f1019300f` / `0xd2190a08486c6144` two-sided inverse and multiplication preservation $`\phi(a \cdot_{\mathtt{0x12D}} b) = \phi(a) \cdot_{\mathtt{0x11B}} \phi(b)`$.
   - `gfni_iso_0x187_std_hom_bijective`: Certifies `0x9f829abc34466cb8` / `0x8dfe88e4e27a56fc` for `CCSDS` standard basis.
   - `gfni_iso_0x187_dual_composed_exact`: Certifies the single-instruction composed Berlekamp dual-basis matrix pair `0xf7fbd03d910e678e` / `0x5123cccfe1bb45a0` maps on-air `CCSDS` dual-basis directly to `0x11B` multiplication.
   - `nibble_lut_decomp_exact`: Certifies `tbl_lo[x & 0x0F] ^ tbl_hi[x >> 4] = M * x` over $`\mathbb{F}_2^8`$ for all `AVX2`/`NEON`/`WASM` non-GFNI kernels.
2. **`BobcatBounds/RibmForney.lean` (`4` theorems):**
   - `ribm_gamma_nonzero_invariant`: Starting from $`\gamma_0 = 1 \ne 0`$, branchless `riBM` transition rules preserve $`\gamma_r \in \mathbb{F}_{2^8}^\times`$ across all $`2t`$ steps with zero inversions.
   - `ribm_49byte_window_no_truncation`: For $`2t \le 32`$ ($`t \le 16`$), active coefficients of $`\hat{\Delta}^{(r)}`$ and $`\hat{\Theta}^{(r)}`$ lie strictly within indices $`[0, 3t] \subseteq [0, 48]`$ (one `64`-byte `%zmm`).
   - `ribm_solves_scaled_key_equation`: If $`\deg \Lambda \le t`$ and $`\deg \Omega \lt t`$, output lanes satisfy $`\hat{\Lambda}(x) S(x) \equiv \hat{\Omega}(x) \pmod{x^{2t}}`$ with $`\hat{\Lambda}(x) = c \cdot \Lambda(x)`$ and $`\hat{\Omega}(x) = c \cdot \Omega(x)`$ ($`c \ne 0`$).
   - `char2_forney_odd_derivative_cancel`: In characteristic `2`, $`x \hat{\Lambda}'(x) = \hat{\Lambda}_{\mathrm{odd}}(x)`$ and common scale factor $`c \in \mathbb{F}_{2^8}^\times`$ cancels identically in $`\hat{\Omega}(\alpha^{-i}) / \hat{\Lambda}_{\mathrm{odd}}(\alpha^{-i})`$.
3. **`BobcatBounds/GolayTuryn.lean` (`4` theorems):**
   - `golay24_0xc75_self_dual`: Systematic generator matrix $`G = [I_{12} \mid P_{\mathtt{0xC75}}]`$ satisfies $`G G^T = 0`$ over $`\mathbb{F}_2`$.
   - `golay24_doubly_even_dmin_8`: Every codeword weight in $`G_{24}`$ is divisible by `4`, and $`\min_{c \ne 0} \mathrm{wt}(c) = 8`$.
   - `turyn_perm_3block_bijection`: Certifies the `24`-element permutation `[2,3,1,0, ..., 5,14,23,17]` maps $`G_{24}`$ bijectively onto the `64` coupled Turyn coset triples of $`[8,4,4]`$.
   - `turyn_packed_max_plus_exact_ml`: Certifies `int16_t` `(score << 4) | idx4` max-plus reduction never overflows for $`\lvert L_i \rvert \le 127`$ and returns the exact maximum-correlation codeword over all $`4{,}096`$ codewords.
4. **`BobcatBounds/ShortDistances.lean` (`5` theorems):**
   - `adsb_crc24_0x1fff409_even_weights`: Even polynomial weight (`popcount(0x1FFF409) = 16`) implies $`(1 + x) \mid g(x)`$, forcing $`A_{2m+1} = 0`$ for all odd weights.
   - `adsb_112_exact_dmin_6`: Certifies zero nonzero codewords of weight $`2`$ or $`4`$ at $`n = 112`$ and verifies weight-`6` witness $`1 + x + x^{34} + x^{57} + x^{81} + x^{107} \equiv 0 \pmod{g(x)}`$.
   - `pocsag_ebch_32_21_dmin_6`: Certifies `eBCH(32, 21)` (`0x769` + overall parity) has exact minimum distance $`d_{\min} = 6`$.
   - `qr_format_15_5_dmin_7_version_18_6_dmin_8`: Certifies exact minimum distances $`d_{\min} = 7`$ (`Format`) and $`d_{\min} = 8`$ (`Version`) for dual-copy soft header ML.
   - `ble_coded_phy_witness_d16`: Certifies the `K = 4` (`017, 015`) + `CRC-24` (`0x100065B`) witness $`\mathtt{0xCB} \cdot x^{1224} + \mathtt{0x0B}`$ produces exact coded weight `16`.
5. **`BobcatBounds/OsdMetric.lean` (`4` theorems):**
   - `discrepancy_min_iff_correlation_max`: For any $`y \in \mathbb{Z}^n`$ with hard slice $`h_i = [L_i \lt 0]`$, minimizing $`D(c) = \sum_{i : c_i \ne h_i} \lvert L_i \rvert`$ is algebraically equivalent to maximizing $`\sum_{i=1}^n (-1)^{c_i} L_i`$.
   - `dorsch_unsearched_order_lower_bound`: For sorted MRB reliabilities $`0 \le \lvert L_{(1)} \rvert \le \dots \le \lvert L_{(k)} \rvert`$, every unsearched test error pattern of Hamming weight $`w \gt p`$ has discrepancy at least $`\sum_{i=1}^{p+1} \lvert L_{(i)} \rvert`$.
   - `gray_code_single_row_xor_step`: Consecutive binary reflected Gray-code steps differ in exactly `1` MRB bit, updating parity $`P^T e`$ by a single row XOR.
   - `metric_int32_no_saturation`: For $`n \le 2{,}048`$ and `16`-round `IR-HARQ` accumulation ($`\lvert L_i \rvert \le 16 \times 127 = 2{,}032`$), $`D(c) \le 4{,}161{,}536 \lt 2^{31} - 1`$.
6. **`BobcatBounds/VerifyGate.lean` (`5` theorems):**
   - `forney_h0_upper_bound_monotone`: Fractional bound $`U(x) = x / (1 + x)`$ is strictly increasing on $`x \ge 0`$, so replacing true unsearched likelihood mass by an upper bound $`B_{\mathrm{unsearched}}(y)`$ preserves soundness.
   - `posterior_error_bounded_by_target`: Whenever $`U_{\mathrm{verify}}(y) \le \varepsilon_{\mathrm{target}}`$, exact Bayesian posterior error $`\Pr(C \ne \hat{c}_1 \text{ or } H_0 \mid y) \le \varepsilon_{\mathrm{target}}`$.
   - `pure_noise_h0_rejection_bound`: Under $`H_0`$, acceptance requires $`\exp(-M(\hat{c}_1)) \cdot Z_{H_0} \le \varepsilon_{\mathrm{target}} / (1 - \varepsilon_{\mathrm{target}})`$ regardless of relative rival margin $`\Delta_2`$.
   - `gf2_erasure_unique_and_residual_checks`: Full column rank $`\mathrm{rank}(H_E) = \lvert E \rvert`$ guarantees uniqueness of the recovered erasure vector and preserves $`m - \lvert E \rvert`$ independent parity checks.
   - `vtc_rejected_preserves_output_buffer`: Formal specification of `Bobcat`'s Verify-Then-Commit contract guaranteeing `out_after = out_before` for every `status >= BOBCAT_UNCONFIRMED_CANDIDATE`.
