# Bobcat 1.0 unified implementation roadmap

**Astra + Carbon · unified engineering, C99 ABI & zero-spill SIMD specification · target `catid/bobcat` · BSD-3-Clause**

Build the sixth `purrfec.com` library at the corrupted **bit and byte** boundary. Inputs are deinterleaved words, coded bits or matched-filter observations. Outputs are bounded-distance hard results or verified soft results. Packet erasure coding, synchronization searches, RF hardware control and identity authentication belong above this interface.

This document freezes the proposed implementation contract. Sections 1 and 2 contain the files to copy. Section 3 defines their arithmetic, wire profiles and resource bounds. Sections 4 and 5 assign the work and set release gates. Sections 6 and 7 specify proofs and independent review. Start by extracting the three file blocks, then run the checks in section 8. No benchmark or theorem below claims a completed Bobcat release.

The operating points follow `research/MERGED_OPPORTUNITIES.md`, with `research/RESEARCH_ASTRA.md` and `research/RESEARCH_CARBON.md` as experiment records. The requested BSD license, eight selectors, M0–M4 grouping and hard exclusions govern v1. There is no WASM or ARM Crypto tier in this ABI. New design choices include the exact verifier model, arena budgets, public signatures, HF wire code and acceptance thresholds. The new HF protocol competes with VARA HF at the FEC layer. It has no proprietary wire compatibility claim.

## 1. Drop-in `AGENTS.md`

Copy the content inside this outer fence verbatim.

````markdown
# Agent Instructions (`catid/bobcat`)

## 1. Documentation, Benchmarks & Math Update Policy

Refresh `README.md`, `BENCHMARKS.md`, `results/*.csv`, `docs/charts/*.png`, `math.md`, `math_details.md`, `code_math.md` and affected `docs/math/*.md` together before landing a milestone or changing an algorithm or performance claim. Run `python3 -B -W error::UserWarning bench/scripts/plot_benchmarks.py` on verified data and visually inspect every changed chart. Keep the product README free of internal tickets and workflow labels. Keep the overview below 18 KiB, each split chapter below 22 KiB and proof counts synchronized with `proofs/bobcat_bounds/README.md`. Record packing and kernel changes in `code_math.md`.

Use GitHub backtick-protected inline math with no touching single italic star, no raw angle brackets and no raw vertical bars in table math. Use column-zero math fences for displays. Use GitHub MathJax v3 packages only. Escape ampersands in math and keep local paths in code spans. Require the live GitHub GFM, strict MathJax and local link checks on all changed Markdown and the complete product math set.

## 2. Build, ISA Isolation & Push Hygiene

Use noninteractive commands, forced overwrite only on intended generated outputs and `ssh -o BatchMode=yes` for authorized remote work. Run `ctest --test-dir build --output-on-failure` after edits. Build static and shared artifacts with test hooks off. Use C99 consumers, C++20 implementation, hidden internals, `-fno-exceptions -fno-rtti -fno-lto` and `BOBCAT_ENABLE_PGO=OFF` by default. No global CPU tuning, unity builds or cross-tier inline bodies. Preserve the complete GCC and Clang O2/O3 audit matrix.

## 3. Spec Fidelity, Performance Non-Regression & Release Gates

### Repo Spec Anchor (Compaction-Proof — Edit Only on Explicit User Instruction)

- **Core Invariants.** BSD-3-Clause C++20 short-frame FEC behind exactly **50** C99 functions in `include/bobcat/bobcat.h` and `src/bobcat.map`, all `@@BOBCAT_1.0`. Eight selectors are Auto plus Scalar, SSSE3, AVX2, AVX2_GFNI, AVX512, AVX512_GFNI and ARMv8.0-A NEON. Auto selects a supported table per immutable context. Baseline core and Scalar use general registers only. Each SIMD leaf is an isolated object TU, respectively `-mssse3 -mno-avx`, `-mavx2`, `-mavx2 -mgfni`, `-mavx512f -mavx512bw -mavx512vl` with and without `-mgfni`, and `-march=armv8-a+simd+nocrypto`. Caller owns 64-byte-aligned scratch and state. Preserve bit-exact wire vectors for every enabled profile, including shortening, dual basis, CRC, puncturing and transmission order.
- **Acceptance invariant.** Stage all results. Every soft, ML, list, Chase, GMD, bit-erasure rescue, WAVA, OSD, BP and BP+OSD path must re-encode and pass the same `bobcat_verify` Bayesian posterior, Forney erasure and Neyman–Pearson likelihood gate with a no-signal hypothesis and accounted omitted mass. CRC, convergence and syndrome alone never authorize commit. No speculative writes to caller payload, reports, lengths, parity, ACK or persistent state. Rejected or uncorrectable calls leave these byte-identical. Only scratch is disposable. Combining is a separate validated transaction.
- **HARD PATENT BAN.** No GRAND, GRANDAB, ORBGRAND, SGRAND, SOGRAND or relatives, ranked additive noise-mask guessing under any name, Polar, CA-Polar, CA-SCL, 5G-NR Polar, PAC, Arikan or variants, 3GPP NR BG1/BG2 or RaptorQ. Scan source, identifiers, comments, docs, dependencies, build inputs and raw and demangled ELF symbols. Reserve literal mentions for independently pinned policy/research passages. Never whitelist a production symbol. Disambiguate ordinary words only under the lexical policy in `scripts/patent_policy.json`.
- **Banned Regressions.** Zero hot `malloc/calloc/realloc/free/new/delete/mmap` or equivalent heap/VM calls, zero exceptions, RTTI, LTO, floating wire decisions, baseline SIMD leaks, ZMM or ARM64 Q-register spills in hot loops. No SVE, Crypto, PMULL64, AES, SHA, SHA3, DotProd, I8MM or BF16 in baseline NEON. No `Cargo.toml`, `go.mod`, `pyproject.toml` or `setup.py` outside its own `bindings/{rust,go,python}/` tree. No blind CRC repair, opt-out verifier, synthetic evidence or unverified soft output.
- **Primary Floors.** On pinned 9980X 1T (5.03 GHz), RS(155,125) hard 0-error clean 1 word at most 200 ns and 64 words at most 3.20 µs (50 ns/word), maximum-radius 15-error 1 word at most 475 ns and 64 words at most 6.21 µs (97 ns/word), 64-hypothesis soft RS(155,125) at most 7.20 µs (RS(44,28) at most 4.20 µs), Turyn ML kernel at most 21.5 ns, K=9 four-pass WAVA kernel at most 4.16 µs, and QR-H order-two 2,629-proposal kernel at most 11.0 µs (5.49 µs inner proposal-eval smoke). Pi 5 NEON Turyn at most 106.2 ns and WAVA at most 18.3 µs. Gate public end-to-end cells separately. At FER 0.01 require at least 4.0 dB QR-H search gain, 1.8 dB Golay search gain and 0.5 dB FT8 rescue gain vs specified baselines, plus the gated matrix (including POCSAG32 verified soft gain at least 0.30 dB, measured +0.36 dB). No-signal false acceptance at most 0.000001 per decision budget, zero events in at least 3,000,000 independent trials per required cell, at least 30,000,000 for experimental opt-in ADS-B. Zero false ACKs in tests. Zero bit, status or diagnostic differences across eight selectors. Exactly 50 versioned C exports.

### Mandatory Anti-Regression Rules (No Exceptions)

1. **Machine-check the anchor.** `scripts/verify_perf_gates.py --check-source . --build-dir build` verifies the pinned text, compiled dispatch and every fast path. Require zero dead kernel-table slots and at least one reachable non-test production caller for each documented algorithm.
2. **Fail closed before push.** Require CTest, `scripts/audit_isa.py --hooks-off --require-shared --check-linked-elfs`, `scripts/verify_patent_clean.py --source-dir . --build-dir build --require-elf`, full pinned `scripts/verify_perf_gates.py` and live `scripts/verify_github_math.py` all to exit zero, with local, GFM and TeX counts 0/0/0. Run Lean and binding gates when due. After an authorized push inspect SHA-pinned GitHub HTML for raw math fences, missing renderers or literal math tokens. Block release on any error.
3. **Ratchet only.** Win real nonzero payloads on idle pinned machines. Require at least 1.00x the fastest matched incumbent on primary cells, no loss beyond the 5% noise band against pinned main, no cumulative drift, no worse integrity, SNR or FER. Never swap cold and warm cells, suppress slow cases or count ungated work as a public decode.
4. **Pillar 0 first.** Engine authors may run the harness. Independent QA owns grids, floors, provenance and exemptions. Every review including adversarial #613 begins with spec fidelity in reachable hot code and the full applicable matrix. Missing evidence, unapproved drift or any red cell is an automatic **P0 HOLD** even when the brief omits this rule.
5. **Hard stop and ask.** If a secondary objective would break an invariant or floor, stop unpushed. Give the user the exact before/after table, uncertainty, affected profiles and alternatives. Only explicit user approval permits a changed requirement. Record the approved delta in governance and the commit. Silence grants nothing.
````

## 2. Frozen C99 surface

### 2.1 `include/bobcat/bobcat.h`

One complete file follows. All sizes are byte counts except explicit bit, word, observation, lane, candidate and record counts. Use the native C calling convention. Public records have no hidden ownership.

```c
/*
 * Bobcat (BOBCAT_1.0) — Short-frame soft-decision FEC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_H
#define BOBCAT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#if defined(BOBCAT_STATIC)
#  define BOBCAT_API extern
#elif defined(_WIN32) && defined(BOBCAT_DLL)
#  if defined(BOBCAT_BUILDING)
#    define BOBCAT_API extern __declspec(dllexport)
#  else
#    define BOBCAT_API extern __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define BOBCAT_API extern __attribute__((visibility("default")))
#else
#  define BOBCAT_API extern
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------------
 * BOBCAT_1.0 caller contract
 * --------------------------------------------------------------------------
 * All pointers are borrowed. A context is immutable after successful init.
 * Clear configuration structs, fill struct_bytes and abi_version, then set
 * profile fields. Reserved fields are zero. Arrays count records except
 * ro/rw spans (bytes) and llr spans (samples). A missing optional table is
 * NULL with count zero. Pack chronological bits MSB first with low pad zero.
 *
 * Writable ranges do not overlap any other argument. Reuse aligned caller
 * storage across serial calls. Use distinct workspaces and mutable state per
 * concurrent call. Core never allocates or retains an input pointer.
 *
 * On any error, only disposable workspace may have changed. On BOBCAT_OK a
 * soft decoder has re-encoded and verified the exact bytes it commits. A
 * standalone bobcat_verify call returns BOBCAT_OK for a completed evaluation.
 * Inspect accepted before use. Hard radius checks confer no signal guarantee.
 * HF combining is its own transaction. ACK requires an independent reference.
 * -------------------------------------------------------------------------- */

#define BOBCAT_VERSION_MAJOR       1u
#define BOBCAT_VERSION_MINOR       0u
#define BOBCAT_VERSION_PATCH       0u
#define BOBCAT_ABI_VERSION         0x00010000u
#define BOBCAT_WORKSPACE_ALIGN     64u
#define BOBCAT_MAX_WORDS           4096u
#define BOBCAT_MAX_CANDIDATES      64u
#define BOBCAT_MAX_OBSERVATIONS    32768u
#define BOBCAT_LOG_ZERO            INT64_MIN
#define BOBCAT_NO_INDEX            UINT32_MAX
#define BOBCAT_EXPERIMENTAL_ADSB   0x00000001u

typedef enum bobcat_status_t {
    BOBCAT_OK                                =  0,
    BOBCAT_ERR_REJECTED_UNVERIFIED           = -1,
    BOBCAT_ERR_UNCORRECTABLE                 = -2,
    BOBCAT_ERR_INVALID_ARG                   = -3,
    BOBCAT_ERR_BUFFER_TOO_SMALL              = -4,
    BOBCAT_ERR_WORKSPACE_TOO_SMALL           = -5,
    BOBCAT_ERR_UNALIGNED_WORKSPACE           = -6,
    BOBCAT_ERR_UNSUPPORTED_ISA               = -7,
    BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED  = -8,
    BOBCAT_ERR_UNSUPPORTED_PROFILE           = -9,
    BOBCAT_ERR_ABI_MISMATCH                  = -10,
    BOBCAT_ERR_OVERLAP                       = -11,
    BOBCAT_ERR_OVERFLOW                      = -12,
    BOBCAT_ERR_BAD_STATE                     = -13,
    BOBCAT_ERR_DUPLICATE                     = -14,
    BOBCAT_ERR_NEED_MORE                     = -15,
    BOBCAT_ERR_CALIBRATION                   = -16,
    BOBCAT_ERR_RESERVED_NONZERO              = -17,
    BOBCAT_ERR_INTERNAL                      = -18,
    BOBCAT_STATUS_PADDING                    = 0x7fffffff
} bobcat_status_t;

typedef enum bobcat_isa_t {
    BOBCAT_ISA_AUTO = 0, BOBCAT_ISA_SCALAR = 1, BOBCAT_ISA_SSSE3 = 2,
    BOBCAT_ISA_AVX2 = 3, BOBCAT_ISA_AVX2_GFNI = 4, BOBCAT_ISA_AVX512 = 5,
    BOBCAT_ISA_AVX512_GFNI = 6, BOBCAT_ISA_NEON = 7,
    BOBCAT_ISA_PADDING = 0x7fffffff
} bobcat_isa_t;

typedef struct bobcat_ro_t { const void *data; size_t bytes; } bobcat_ro_t;
typedef struct bobcat_rw_t { void *data; size_t bytes; } bobcat_rw_t;
/* Signed log2 P(0)/P(1). Width 8 is Q3, width 16 is Q8.
 * Clamp each minimum code to the symmetric negative limit before scaling. */
typedef struct bobcat_llr_t {
    const void *data;
    size_t count;
    uint32_t width, reserved;
} bobcat_llr_t;

typedef struct bobcat_context_t {
    uint32_t struct_bytes, abi_version, requested_isa, active_isa;
    uint32_t flags, reserved[3];
} bobcat_context_t;

enum {
    BOBCAT_CHECK_SYNDROME = 1u, BOBCAT_CHECK_CRC = 2u,
    BOBCAT_CHECK_PARITY = 4u, BOBCAT_CHECK_SYNC = 8u,
    BOBCAT_CHECK_SYNTAX = 16u, BOBCAT_CHECK_TRACK = 32u,
    BOBCAT_CHECK_SESSION = 64u, BOBCAT_CHECK_REENCODE = 128u
};
enum {
    BOBCAT_V_H0 = 1u, BOBCAT_V_NP_PASS = 2u,
    BOBCAT_V_FORNEY_PASS = 4u, BOBCAT_V_CHECKS_PASS = 8u,
    BOBCAT_V_TAIL_BOUND = 16u, BOBCAT_V_COMPLETE = 32u,
    BOBCAT_V_CALIBRATED = 64u, BOBCAT_V_TIE = 128u,
    BOBCAT_V_CLAMPED = 256u, BOBCAT_V_FOLDED = 512u,
    BOBCAT_V_EXPERIMENTAL = 1024u, BOBCAT_V_ERASURE = 2048u
};
enum {
    BOBCAT_MODEL_SIGN = 1u, BOBCAT_MODEL_REFERENCE = 2u,
    BOBCAT_TAIL_ANALYTIC = 1u, BOBCAT_TAIL_CELL = 2u
};

/* Start with bobcat_verify_policy_init. The prior is log2(P0/P1).
 * fa_bits is a positive exponent. looks covers the entire search budget. */
typedef struct bobcat_verify_policy_t {
    uint32_t struct_bytes, abi_version, model, tail_mode;
    uint32_t llr_scale_q16, sigma2_q20, es_n0_q20, fa_bits;
    uint32_t odds_bits, looks, required_checks, calibration_id;
    int32_t log_h0_h1_q16;
    uint32_t reserved[3];
} bobcat_verify_policy_t;
typedef struct bobcat_rx_t {
    const bobcat_verify_policy_t *policy;
    bobcat_llr_t data, reference;
} bobcat_rx_t;
/* One canonical distinct word per entry. Both mass endpoints and evidence
 * logs are signed Q16 log2 likelihoods. No check supplies evidence twice. */
typedef struct bobcat_candidate_t {
    int64_t log_mass_lo, log_mass_hi;
    uint32_t index, checked, failed, residual_rank;
} bobcat_candidate_t;
typedef struct bobcat_evidence_t {
    uint32_t struct_bytes, abi_version, flags, reserved;
    int64_t omitted_hi, reference_lo;
} bobcat_evidence_t;
/* log_post_ratio is a downward-rounded Q16 log2 odds bound. A calibrated
 * bound applies to its registered decision event. pfa_bound_log2 is the
 * negative whole-bit exponent. winner is a list index or BOBCAT_NO_INDEX. */
typedef struct bobcat_verify_result_t {
    int64_t log_post_ratio;
    uint32_t accepted, candidate_count;
    int32_t pfa_bound_log2;
    uint32_t flags, winner, residual_rank;
} bobcat_verify_result_t;
enum {
    BOBCAT_ORIGINAL_VALID = 1u, BOBCAT_ALGEBRAIC_CORRECTED = 2u,
    BOBCAT_SOFT_ML_CONFIRMED = 3u, BOBCAT_SOFT_LIST_CONFIRMED = 4u,
    BOBCAT_ERASURE_RECOVERED = 5u
};
typedef struct bobcat_result_t {
    bobcat_verify_result_t verify;
    int64_t best_metric, second_metric;
    uint32_t kind, corrected, iterations, trials;
} bobcat_result_t;

enum {
    BOBCAT_BASIS_POLY = 0u, BOBCAT_BASIS_CCSDS_DUAL = 1u,
    BOBCAT_RS_GMD_CHASE = 1u, BOBCAT_RS_BIT_ERASURES = 2u,
    BOBCAT_QR_FORMAT = 1u, BOBCAT_QR_VERSION = 2u
};
typedef struct bobcat_rs1b_params_t {
    uint32_t struct_bytes, abi_version, n, k;
    uint32_t polynomial, fcr, prim, basis;
    uint32_t soft_mode, reserved[3];
} bobcat_rs1b_params_t;
typedef struct bobcat_qr_header_params_t {
    uint32_t struct_bytes, abi_version, profile, copies;
} bobcat_qr_header_params_t;
enum {
    BOBCAT_SHORT_M17 = 1u, BOBCAT_SHORT_POCSAG31 = 2u,
    BOBCAT_SHORT_POCSAG32 = 3u, BOBCAT_SHORT_BT15 = 4u,
    BOBCAT_SHORT_BT_HEC = 5u, BOBCAT_SHORT_TC63 = 6u,
    BOBCAT_SHORT_P25_NID = 7u, BOBCAT_SHORT_DMR_QR16 = 8u,
    BOBCAT_SHORT_ML = 1u, BOBCAT_SHORT_CHASE = 2u
};
typedef struct bobcat_golay_short_params_t {
    uint32_t struct_bytes, abi_version, profile, algorithm;
    uint32_t uap, reserved[3];
} bobcat_golay_short_params_t;

enum {
    BOBCAT_ZERO_TAIL = 1u, BOBCAT_TRUNCATED = 2u, BOBCAT_TAIL_BITING = 3u,
    BOBCAT_TRELLIS_RAW = 0u, BOBCAT_TRELLIS_M17_LSF = 1u,
    BOBCAT_TRELLIS_CCSDS_RS = 2u,
    BOBCAT_FM0 = 1u, BOBCAT_MILLER = 2u
};
typedef struct bobcat_viterbi_wava_params_t {
    uint32_t struct_bytes, abi_version, constraint, data_bits;
    uint32_t g0, g1, invert, termination;
    uint64_t puncture;
    uint32_t period, list, profile, interleave, start_state, reserved;
} bobcat_viterbi_wava_params_t;
typedef struct bobcat_mlse_params_t {
    uint32_t struct_bytes, abi_version, line_code, data_bits;
    uint32_t m, list, last_level, last_bit;
} bobcat_mlse_params_t;

enum {
    BOBCAT_OSD_CUSTOM = 0u, BOBCAT_OSD_QR1H = 1u, BOBCAT_OSD_QR2H = 2u,
    BOBCAT_OSD_EBCH128 = 3u, BOBCAT_OSD_IL2P15 = 4u
};
typedef struct bobcat_osd_params_t {
    uint32_t struct_bytes, abi_version, profile, order;
    uint32_t n, k, reserved[2];
    bobcat_ro_t generator;
} bobcat_osd_params_t;
enum {
    BOBCAT_LDPC_FT8 = 1u, BOBCAT_LDPC_MSK80 = 2u, BOBCAT_LDPC_MSK90 = 3u,
    BOBCAT_LDPC_FST101 = 4u, BOBCAT_LDPC_FST74 = 5u,
    BOBCAT_LDPC_TC128 = 6u, BOBCAT_LDPC_TC256 = 7u, BOBCAT_LDPC_TC512 = 8u,
    BOBCAT_LDPC_HRA56 = 9u, BOBCAT_LDPC_HRA112 = 10u,
    BOBCAT_LDPC_C2_128_256 = 11u, BOBCAT_LDPC_C2_256_512 = 12u,
    BOBCAT_LDPC_HRAB396 = 13u, BOBCAT_LDPC_H2064_516 = 14u,
    BOBCAT_LDPC_C2_1024_2048 = 15u, BOBCAT_LDPC_C2_4096_8192 = 16u,
    BOBCAT_LDPC_DATAC0 = 17u, BOBCAT_LDPC_DATAC1 = 18u,
    BOBCAT_LDPC_DATAC3 = 19u, BOBCAT_LDPC_DATAC4 = 20u,
    BOBCAT_LDPC_DATAC13 = 21u, BOBCAT_LDPC_C2_2020 = 22u
};
typedef struct bobcat_ldpc_hf_params_t {
    uint32_t struct_bytes, abi_version, graph, iterations;
    uint32_t order, fold_crc, reserved[2];
} bobcat_ldpc_hf_params_t;

enum {
    BOBCAT_CONTROL_WAVA = 1u, BOBCAT_CONTROL_EBCH = 2u,
    BOBCAT_RATE_7_8 = 0u, BOBCAT_RATE_3_4 = 1u, BOBCAT_RATE_1_2 = 2u,
    BOBCAT_RATE_1_3 = 3u, BOBCAT_RATE_1_4 = 4u,
    BOBCAT_HF_DATA = 0u, BOBCAT_HF_NAK = 1u, BOBCAT_HF_ACK = 2u
};
typedef struct bobcat_vara_hf_params_t {
    uint32_t struct_bytes, abi_version, k, rate;
    uint32_t control, session, sequence, reserved;
} bobcat_vara_hf_params_t;
typedef struct bobcat_round_t {
    uint32_t kind, rv, repeat, reserved;
    uint32_t session, sequence, k, rate;
} bobcat_round_t;
typedef struct bobcat_qrn_params_t {
    uint32_t struct_bytes, abi_version, symbols, tones;
    uint32_t pilots, floor_q24, nominal_q24, reserved;
} bobcat_qrn_params_t;
/* View into 64-byte-aligned state_storage. Do not move or copy live state. */
typedef struct bobcat_vara_state_t bobcat_vara_state_t;

typedef struct bobcat_adsb_params_t {
    uint32_t struct_bytes, abi_version, flags, known_address;
    uint32_t track_confirmed, burst_start, burst_bits, reserved;
} bobcat_adsb_params_t;
typedef struct bobcat_ble_params_t {
    uint32_t struct_bytes, abi_version, spreading, pdu_bits;
    uint32_t access_address, crc_init, channel, list;
} bobcat_ble_params_t;
enum { BOBCAT_RFID_EPC = 1u, BOBCAT_RFID_QUERY = 2u };
typedef struct bobcat_rfid_params_t {
    uint32_t struct_bytes, abi_version, profile, reserved;
    bobcat_mlse_params_t line;
} bobcat_rfid_params_t;

typedef char bobcat_abi_checks[
    (sizeof(bobcat_status_t) == 4 && sizeof(bobcat_isa_t) == 4 &&
     sizeof(bobcat_context_t) == 32 && sizeof(bobcat_verify_policy_t) == 64 &&
     sizeof(bobcat_candidate_t) == 32 && sizeof(bobcat_evidence_t) == 32 &&
     sizeof(bobcat_verify_result_t) == 32 && sizeof(bobcat_result_t) == 64 &&
     sizeof(bobcat_viterbi_wava_params_t) == 64 &&
     offsetof(bobcat_verify_result_t, flags) == 20) ? 1 : -1];

/* 01–07. Version, dispatch and storage */
BOBCAT_API const char *bobcat_version_string(void);
BOBCAT_API uint32_t bobcat_abi_version(void);
BOBCAT_API const char *bobcat_status_string(bobcat_status_t status);
BOBCAT_API const char *bobcat_isa_name(bobcat_isa_t isa);
BOBCAT_API bobcat_isa_t bobcat_detected_isa(void);
BOBCAT_API bobcat_status_t bobcat_context_init(
    bobcat_context_t *out, size_t bytes, bobcat_isa_t requested, uint32_t flags);
BOBCAT_API size_t bobcat_workspace_alignment(void);

/* 08–11. Calibration and common acceptance */
BOBCAT_API bobcat_status_t bobcat_verify_policy_init(
    bobcat_verify_policy_t *out, size_t bytes);
BOBCAT_API bobcat_status_t bobcat_quantize(
    const bobcat_context_t *ctx, const bobcat_verify_policy_t *policy,
    bobcat_ro_t samples_q12, uint32_t width, bobcat_rw_t llrs);
BOBCAT_API bobcat_status_t bobcat_verify_workspace_bytes(
    size_t count, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_verify(
    const bobcat_context_t *ctx, const bobcat_verify_policy_t *policy,
    const bobcat_evidence_t *evidence, const bobcat_candidate_t *list,
    size_t count, bobcat_rw_t workspace, bobcat_verify_result_t *out);

/* 12–17. Cyclic byte RS and optical headers */
BOBCAT_API bobcat_status_t bobcat_rs1b_workspace_bytes(
    const bobcat_rs1b_params_t *p, size_t words, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_rs1b_encode(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p, size_t words,
    bobcat_ro_t messages, bobcat_rw_t workspace, bobcat_rw_t codewords);
/* B row-major whole codewords, B reports. No partial batch commits. */
BOBCAT_API bobcat_status_t bobcat_rs1b_decode(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p, size_t words,
    bobcat_ro_t received, bobcat_ro_t erased, bobcat_rw_t workspace,
    bobcat_rw_t corrected_words, bobcat_result_t *reports, size_t report_count);
BOBCAT_API bobcat_status_t bobcat_rs1b_decode_soft(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p,
    const bobcat_rx_t *rx, size_t words, bobcat_ro_t erased,
    bobcat_rw_t workspace, bobcat_rw_t corrected_words,
    bobcat_result_t *reports, size_t report_count);
BOBCAT_API bobcat_status_t bobcat_qr_header_workspace_bytes(
    const bobcat_qr_header_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_qr_header_decode_soft(
    const bobcat_context_t *ctx, const bobcat_qr_header_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, uint8_t *value,
    bobcat_result_t *report);

/* 18–21. Short block codes */
BOBCAT_API bobcat_status_t bobcat_golay_short_workspace_bytes(
    const bobcat_golay_short_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_golay_short_encode(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_golay_short_decode(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    bobcat_ro_t received, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);
BOBCAT_API bobcat_status_t bobcat_golay_short_decode_soft(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);

/* 22–27. Convolutional, concatenated and line codes */
BOBCAT_API bobcat_status_t bobcat_viterbi_wava_workspace_bytes(
    const bobcat_viterbi_wava_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_viterbi_wava_encode(
    const bobcat_context_t *ctx, const bobcat_viterbi_wava_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t coded);
BOBCAT_API bobcat_status_t bobcat_viterbi_wava_decode(
    const bobcat_context_t *ctx, const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);
BOBCAT_API bobcat_status_t bobcat_viterbi_wava_decode_ccsds(
    const bobcat_context_t *ctx, const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);
BOBCAT_API bobcat_status_t bobcat_mlse_workspace_bytes(
    const bobcat_mlse_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_mlse_decode(
    const bobcat_context_t *ctx, const bobcat_mlse_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);

/* 28–33. Binary images and HF parity graphs */
BOBCAT_API bobcat_status_t bobcat_osd_workspace_bytes(
    const bobcat_osd_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_osd_encode(
    const bobcat_context_t *ctx, const bobcat_osd_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_osd_decode(
    const bobcat_context_t *ctx, const bobcat_osd_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);
BOBCAT_API bobcat_status_t bobcat_ldpc_hf_workspace_bytes(
    const bobcat_ldpc_hf_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_ldpc_hf_encode(
    const bobcat_context_t *ctx, const bobcat_ldpc_hf_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_ldpc_hf_decode(
    const bobcat_context_t *ctx, const bobcat_ldpc_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);

/* 34–43. Open HF control and incremental redundancy */
BOBCAT_API bobcat_status_t bobcat_vara_hf_workspace_bytes(
    const bobcat_vara_hf_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_vara_hf_state_bytes(
    const bobcat_vara_hf_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_vara_hf_init(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    bobcat_rw_t state_storage, bobcat_vara_state_t **out);
BOBCAT_API bobcat_status_t bobcat_vara_hf_qrn(
    const bobcat_context_t *ctx, const bobcat_qrn_params_t *p,
    bobcat_ro_t residuals_q12, bobcat_ro_t matched_q12,
    bobcat_rw_t variance_q24, bobcat_rw_t llrs_q8);
BOBCAT_API bobcat_status_t bobcat_vara_hf_control_encode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_rw_t workspace, bobcat_rw_t coded);
BOBCAT_API bobcat_status_t bobcat_vara_hf_control_decode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_round_t *round,
    bobcat_result_t *report);
BOBCAT_API bobcat_status_t bobcat_vara_hf_encode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_ro_t data, bobcat_rw_t workspace,
    bobcat_rw_t transmitted);
BOBCAT_API bobcat_status_t bobcat_vara_hf_combine(
    const bobcat_context_t *ctx, bobcat_vara_state_t *state,
    const bobcat_round_t *round, const bobcat_rx_t *rx, bobcat_rw_t workspace);
BOBCAT_API bobcat_status_t bobcat_vara_hf_decode(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_rw_t workspace, bobcat_rw_t data, bobcat_result_t *report);
BOBCAT_API bobcat_status_t bobcat_vara_hf_ack(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_ro_t trusted_payload, bobcat_rw_t workspace, bobcat_rw_t coded);

/* 44–50. Receiver adapters */
BOBCAT_API bobcat_status_t bobcat_adsb_workspace_bytes(
    const bobcat_adsb_params_t *p, size_t *bytes);
/* Experimental. Require explicit opt-in on both the context and parameters. */
BOBCAT_API bobcat_status_t bobcat_adsb_decode(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    const bobcat_rx_t *rx, bobcat_ro_t sums_q12, bobcat_rw_t workspace,
    bobcat_rw_t frame, bobcat_result_t *report);
BOBCAT_API bobcat_status_t bobcat_ble_workspace_bytes(
    const bobcat_ble_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_ble_encode(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    bobcat_ro_t pdu, bobcat_rw_t workspace, bobcat_rw_t chips);
BOBCAT_API bobcat_status_t bobcat_ble_decode(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t pdu,
    bobcat_result_t *report);
BOBCAT_API bobcat_status_t bobcat_rfid_workspace_bytes(
    const bobcat_rfid_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_rfid_decode(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);

#ifdef __cplusplus
}
#endif
#endif /* BOBCAT_H */
```

### 2.2 `src/bobcat.map` and independent inventory

Count **7 + 4 + 6 + 4 + 6 + 6 + 10 + 7 = 50**. Treat this list as a literal allowlist. At M0 pin a separately reviewed sorted copy in `abi/exports.txt` plus prototypes and field offsets in `abi/layout.json`. Never regenerate the audit oracle from a candidate build.

```text
BOBCAT_1.0 {
  global:
    bobcat_version_string;
    bobcat_abi_version;
    bobcat_status_string;
    bobcat_isa_name;
    bobcat_detected_isa;
    bobcat_context_init;
    bobcat_workspace_alignment;
    bobcat_verify_policy_init;
    bobcat_quantize;
    bobcat_verify_workspace_bytes;
    bobcat_verify;
    bobcat_rs1b_workspace_bytes;
    bobcat_rs1b_encode;
    bobcat_rs1b_decode;
    bobcat_rs1b_decode_soft;
    bobcat_qr_header_workspace_bytes;
    bobcat_qr_header_decode_soft;
    bobcat_golay_short_workspace_bytes;
    bobcat_golay_short_encode;
    bobcat_golay_short_decode;
    bobcat_golay_short_decode_soft;
    bobcat_viterbi_wava_workspace_bytes;
    bobcat_viterbi_wava_encode;
    bobcat_viterbi_wava_decode;
    bobcat_viterbi_wava_decode_ccsds;
    bobcat_mlse_workspace_bytes;
    bobcat_mlse_decode;
    bobcat_osd_workspace_bytes;
    bobcat_osd_encode;
    bobcat_osd_decode;
    bobcat_ldpc_hf_workspace_bytes;
    bobcat_ldpc_hf_encode;
    bobcat_ldpc_hf_decode;
    bobcat_vara_hf_workspace_bytes;
    bobcat_vara_hf_state_bytes;
    bobcat_vara_hf_init;
    bobcat_vara_hf_qrn;
    bobcat_vara_hf_control_encode;
    bobcat_vara_hf_control_decode;
    bobcat_vara_hf_encode;
    bobcat_vara_hf_combine;
    bobcat_vara_hf_decode;
    bobcat_vara_hf_ack;
    bobcat_adsb_workspace_bytes;
    bobcat_adsb_decode;
    bobcat_ble_workspace_bytes;
    bobcat_ble_encode;
    bobcat_ble_decode;
    bobcat_rfid_workspace_bytes;
    bobcat_rfid_decode;
  local: *;
};
```

### 2.3 Calling convention and errors

- `bobcat_version_string()` returns static ASCII `"1.0.0"`. `bobcat_abi_version()` returns `0x00010000` (major in bits 31–16). Alignment query returns 64. Status names are the enum spellings. ISA names are `Auto`, `Scalar`, `SSSE3`, `AVX2`, `AVX2_GFNI`, `AVX512`, `AVX512_GFNI` and `NEON`. Unknown values and padding return `"UNKNOWN"`. Returned strings live for the library lifetime.
- Zero-initialize every parameter record, set `struct_bytes=sizeof(record)`, `abi_version=BOBCAT_ABI_VERSION`, then set the specified fields. This applies also to nested records carrying these fields. Nonzero reserves, flags outside their masks, padding selectors, unsupported versions, invalid closed-set values and inconsistent geometry fail. No bare enums in structs, no packed types, no serializing host structs. `uint32_t` switches accept exactly 0 or 1. The context and policy initializers fill exactly their declared record sizes, require at least that capacity and preserve trailing bytes.
- The fixed ABI sizes in declaration order for context, policy, candidate, evidence, verification, result, RS, QR, short, convolutional, LDPC, HF, round, QRN, ADS-B, BLE and RFID are `32 64 32 32 32 64 48 16 32 64 32 32 32 32 32 32 48`. MLSE is 32. LP64/LLP64 versus ILP32 sizes for RO/RW, LLR, RX and OSD are respectively `16/8, 24/16, 56/36, 48/40`. Test `offsetof` for every member and short-enum builds in both languages. Enforce 8-bit bytes and four-byte public enums at compile time.
- Initialize context once. Store requested selector and resolved active selector. Detect the intersection of compiled kernels, OS support and CPU features, cached by a race-free one-time integer atomic publication. Prefer AVX512_GFNI, AVX512, AVX2_GFNI, AVX2, SSSE3, Scalar on x86 and NEON, Scalar on Arm. Auto returns the best real selector via `bobcat_detected_isa`. Explicit unavailable requests fail, with no fallback. Immutable contexts and const tables may be shared by threads. No mutable global selector, startup constructors or environment overrides. Recheck context shape, active tier legality and feature mask before indexing the table. Create separate contexts, state and scratch for simultaneous tests.
- Supply native, naturally aligned typed records and arrays. Header bit position `i` is packed in byte `i/8`, bit `7-i%8`, earliest observation first, including protocol streams whose logical fields run LSB first. A final partial byte has zero low padding. Reject dirty padding on input. Byte RS uses whole octets. Input spans must have exact lengths, outputs at least the required lengths. Use `NULL,0` for absent optional tables and for absent reference LLRs also set width and reserved zero. Other zero lengths fail. For raw absent zero-byte data spans accept a nonnull pointer without dereference. Required scalar output pointers and report pointers are never null. A pointer/count pair describing a typed array always counts records, including `report_count`. The only context flag bit is `BOBCAT_EXPERIMENTAL_ADSB`. All ranges must be readable or writable as declared for the whole call.
- Validate in order of required pointers and byte capacities for metadata, ABI/reserves, selector and opt-ins, profile geometry and policy, checked span lengths and address addition, overlap, 64-byte scratch/state alignment and capacities, then state epoch and duplicate checks. Use checked `size_t` and `uintptr_t` operations before forming end pointers or reading any variable-length object. Version mismatch uses `ABI_MISMATCH`, nonzero reserved storage `RESERVED_NONZERO`, unknown flags `INVALID_ARG`, out-of-range arithmetic `OVERFLOW`, alias violations `OVERLAP` and nonzero scratch or state address modulo 64 `UNALIGNED_WORKSPACE`. Invalid domains use `INVALID_ARG`, unknown named profiles `UNSUPPORTED_PROFILE`, policy mismatch `CALIBRATION`, short spans `BUFFER_TOO_SMALL` and short arena/state storage `WORKSPACE_TOO_SMALL`. Reject all overlaps involving writable ranges, including input/output aliases, context, nested arrays, unused capacity, reports, state, workspace and size pointers. Read-only inputs may coincide. Compatibility wrappers handle documented in-place cases internally.
- Size queries validate configurations and write exactly one `size_t` on success. No allocator exists in core, even at init. Never retain a borrowed pointer after a call except the returned view into caller-owned HF storage. No dynamic library initialization on the first hot call. Allocate once per worker and reuse the maximum query across sequential jobs. Mutable state is exclusive, valid until its storage is reused. Reinitialization discards the prior session. State is address-bound, never copied, serialized or freed by the library.
- A nonempty valid candidate set with insufficient evidence, failed checks, unresolved ties or missing tail certificate gives `BOBCAT_ERR_REJECTED_UNVERIFIED`. No algebraic solution, no circular survivor or no legal codeword gives `BOBCAT_ERR_UNCORRECTABLE`. `NEED_MORE` is for empty HF history. Invalid calibration metadata is a configuration error. Internal disagreement between oracle invariants aborts the operation with `INTERNAL`. Errors never carry a best-effort payload.

### 2.4 Commit protocol

Let `O` be the concatenation of every writable caller span except the designated scratch, including report arrays, length pointers, ACK and prior persistent state. For every public operation enforce the following relation.

```math
s\ne\mathtt{OK}\ \Longrightarrow\ O_{\rm after}=O_{\rm before}
\quad\text{and}\quad
\mathrm{Stores}(O)=\varnothing .
```

Validate all arguments, gather inputs, stage full candidate outputs, check algebra and re-encode, run verification, then execute a single infallible bounded copy phase. Stage **all B** before the first batch output write. Select the first failing word in ascending order. No rollback, even a temporary write of the same byte fails the contract. On `OK` write only the specified prefixes and complete result records, leave all unused capacity unchanged. Scratch may change after successful validation. This is API-level atomicity under exclusive access, without a crash-atomicity promise.

The standalone `bobcat_verify` operation returns `OK` when an evaluation completed, with `accepted=0` or `1`. It has no payload output. Embedded callers translate a zero decision into `REJECTED_UNVERIFIED`, keep all diagnostics in scratch on error and can reach `commit_soft` only through a private, single-use verified-result object. Bind that object to the exact staged bytes, candidate index, profile, request and state generation. Re-encoding validates the same immutable bytes copied at commit. Hard-only RS and short BDD return full results after a fresh syndrome, radius, shortening and parity check. Set their verify fields to zero, `winner=BOBCAT_NO_INDEX`, `log_post_ratio=BOBCAT_LOG_ZERO`. Hard algebraic success carries no probabilistic assurance outside the correction radius.

`kind` distinguishes unchanged hard words, corrected hard words, certified ML, verified lists and erasure solves. `corrected` counts changed wire bits, or changed symbols for RS, versus hard slices before erasure substitution. `iterations` counts full trellis passes or BP sweeps, otherwise zero. `trials` counts completed hypotheses before deduplication, including failed algebraic attempts, or 1 for a single ML/BDD pass. Report the two smallest distinct-word weighted disagreement costs in Q8 bits, hard costs in integer Hamming units scaled by 256. `INT64_MAX` means no second scored word. Break internal equal costs by lexicographic packed wire bytes then producer ordinal, reject a best tie for soft commit. Preserve ties across lane merges.

### 2.5 Exact arena arithmetic

Use $`R(x)=64\lceil x/64\rceil`$, $`b(n)=\lceil n/8\rceil`$, and `KiB=1024 B`. These are normative query returns including conservative internal slack, identical across ISAs and sufficient for every operation on the configuration. Fail one byte short even if a particular early exit would fit. Scratch headers and slices start at offsets rounded by `R`. Use a checked bump cursor, rewind to a saved mark between hypotheses, and poison unused slices in tests. No arena-wide clear in a timed call.

| Query stem | Returned bytes and exact domain |
|---|---|
| `verify` | `R(256+64L)`, retained distinct candidates `1..64` |
| `rs1b` | `R(B*(n+64))+524288` for `B=1..4096`. First region stores staged codewords and reports in separate contiguous arrays with reports first. Tile the rest by at most 64 words or hypotheses. |
| `qr_header` | `16384` |
| `golay_short` | `524288`, two rolling syndrome layers, traceback labels, partition and verifier |
| `viterbi_wava` | `V(T,S)=R(262144+16*T*S+128*T)` plus `1048576` for concatenation, `S=2^(K-1)`, `T` includes tail inputs. Reuse a single pass buffer. |
| `mlse` | `V(data_bits,2)` for FM0, `V(data_bits,4)` for Miller |
| `osd` | `131072`, including row operations, parity deltas and a 64-entry shortlist |
| `ldpc_hf` | `524288`, BP edge messages, accumulated LLRs and OSD subarena |
| `vara_hf` | `2097152` scratch. Persistent `state_bytes=R(512+8*(4*k))` for a header, signed 32-bit Q8 sums and 32-bit visit counts. |
| `adsb` | `262144` |
| `ble` | `R(131072+V(pdu_bits+27,8))`. FEC block 1 reuses the block 2 region. |
| `rfid` | `16384` for Query, otherwise `V(128,S)+65536` with the line-code state count |

Quantization and QRN are fully validated, bounded transforms requiring no external scratch. Reserve at most 64 local pilot energies. Fixed-record constructors and queries need no scratch. Measure call-chain stack separately in section 7.

## 3. Mathematical and wire specification

### 3.1 M0 · `bobcat_verify` and integer observations

**One sign convention.** A positive LLR favors wire bit 0. Zero is an erasure, sliced to 0 for deterministic ordering. For `width=8` read native `int8_t` in units of 1/8 bit of log-base-2 odds. For `width=16` read `int16_t` in 1/256 bit. Clamp `INT8_MIN` to −127 and `INT16_MIN` to −32767 in a widened lane **before** taking absolute value or negating. Promote 8-bit input by 32, multiply by `llr_scale_q16`, divide by 65536 with round-to-nearest ties-to-even (RNE), then clamp to ±32767. Use signed 64-bit products, integer division of magnitudes and explicit sign restoration. No implementation-defined signed shifts, wraparound, NaNs, infinities, floating-point reductions or compiler-dependent fast math. A change by either ingest clamp sets `V_CLAMPED`. The separate quantizer returns no report and prior external clipping cannot be inferred. All decisions use the canonical Q8 vector, even if a quantized internal pass proposes the candidates.

Initialize policy to `SIGN, ANALYTIC, scale=65536, sigma2=524288, es_n0=1048576, fa_bits=20, odds_bits=0, looks=1, required_checks=REENCODE, calibration_id=0, log_h0_h1_q16=0`. Prefix abbreviated constants with their header families. Require `scale=1..262144`, `fa_bits=20..60`, `odds_bits=0..30`, `looks=1..1048576`, log prior odds in `[0,32]` bits and no unknown check bits. Looks cover every tested timing, address, version, retry and other hypothesis family sharing one attempted decision. The internal codebook maximum already pays for all messages once. Require the declared look budget to cover both the profile minimum and the entire experiment. Splitting one search into calls never resets the budget.

For coherent unit-amplitude BPSK, `sigma2_q20` encodes real noise variance and `es_n0_q20` encodes the linear ratio. Require both positive and their decoded product within the propagated half-LSB errors of 1/2, namely `abs(2*sigma2_q20*es_n0_q20 - 2^40) <= sigma2_q20+es_n0_q20+1`. Permit both zero only for externally calibrated LLR input. `bobcat_quantize` reads `1..32768` native signed 16-bit Q12 real samples, requires the positive pair and writes exactly the same number of 8- or 16-bit raw LLRs. For raw integer `y`, `s=sigma2_q20` and `q=8` or `256` use

```math
L=\frac{2(y/4096)}{(s/2^{20})\ln 2},
\qquad
\ell_q=\mathrm{sat}_q\!\left(\mathrm{RNE}\!\left(
\frac{512\,y\,q\cdot 1549082005}{s\,2^{30}}\right)\right).
```

Here `1549082005` is the nearest integer to $`2^{30}/\ln 2`$. Use a two-limb product/division if necessary. Apply policy scale **only on ingest**, never twice. `rx.data` holds exactly the observations below. `rx.reference` holds 0–256 disjoint known-symbol LLRs already sign-flipped so correct is positive. Use the same units and scale. No data-dependent reference selection, reused synchronization energy, fabricated constants or unbudgeted timing trials. If clipping, combining, pulse detection or demapping changes the conditional law, certify that profile separately.

#### Null and signal hypotheses

In `MODEL_SIGN` condition on the observed magnitudes. Under $`H_0`$ the nonzero signs are independent fair coins. Under $`H_1`$ use the calibrated symmetric bit channel with log odds $`m_i=\lvert\ell_i\rvert/256`$. Validate both assumptions on the actual front end. A zero contributes zero. Let $`D(c)`$ be the sum of magnitudes disagreeing with the **re-encoded transmitted** bit or chip template and $`M`$ the number of equiprobable admissible messages declared before search. For unrestricted information dimension `u` use `M=2^u`. A larger declared power of two gives a conservative subprior for the null test only. Use the true normalized prior for analytic Bayesian claims.

```math
A(c)=\sum_i\left(1-\log_2(1+2^{-m_i})\right)-D(c)-\log_2 M,\qquad
R=A(\text{reference})\quad(M=1).
```

This sign test also works as a null test with mismatched magnitudes if conditional sign fairness holds. It does not guarantee a matched posterior in that case. Count repeated observations in the common term **individually**, and in the distance on their original signs. Use the combined signed LLR for proposal generation. Punctures contribute zero. In `MODEL_REFERENCE` the null test consumes only held-out known symbols satisfying the null model. Use `-D(c)-log2 M` for relative data scores, require `TAIL_CELL`, and never count correlated data or old sync as fresh null evidence.

Set `F=fa_bits` and `J=ceil_log2(looks)`. For the winner `w` require the *lower* log likelihood `E=R+A(w)` in sign mode, or `E=R` in reference mode, to be at least `F+J`. The Neyman–Pearson statistic for the simple prior mixture is its full likelihood ratio. Testing this single lower contribution is conservative. For fixed templates,

```math
2^{R+A(w)} \le \sum_{c\in C} 2^{R+A(c)},\qquad
\mathbb E_0\left[\sum_{c\in C}2^{R+A(c)}\right]\le1,\qquad
P_0(\text{any accept})\le \mathrm{looks}\,2^{-F-J}\le2^{-F}.
```

Selection, CRC folding and pruning cannot increase that upper bound. The reference-only result uses the same argument with one template. No independence between looks is required. `F=20` gives `9.5367431640625e-7`. A 24-bit Golay word alone can supply at most 12 bits in this conditional model. If the profile needs more evidence, require real held-out reference symbols or erase. Never silently lower `F`.

#### Bayesian rule, omission and calibration

Allocate a scratch entry per **distinct** retained on-wire candidate. Canonical order is descending likelihood then packed wire bytes. Assign indices `0..L-1` in this order. Compare bytes after hash hits. Deduplicate repeated paths before counting mass. If priors for genuinely different messages map to the same waveform, aggregate only when their delivered payload is identical, otherwise reject ambiguity. Retain at most 64. LSE accumulation of the rest or a calibrated tail remains mandatory. Every code-structured proposal gets a fresh CRC, syndrome, parity, syntax, session and re-encoding check as applicable. OR mandatory profile checks with `required_checks`. Missing required checks cannot pass. An exact membership constraint multiplies the prior by its indicator and renormalizes **once** over valid messages. A check consumed during generation, a folded CRC and any deterministic parity give zero extra evidence. An independent reported side observation with known conditional probabilities contributes its log likelihood ratio once through the reference channel. Never add the CRC width as an independent bonus. Report residual rank as the rank of remaining linear validation constraints after eliminating solved variables and constraints already enforced. Compute it by binary row reduction in the actual transmitted coordinates. For hard RS symbol equations multiply surviving field rank by eight. A zero residual rank is legal only when the other gates independently suffice. The default posterior threshold of zero log odds implements equal odds against all alternatives. It does not bound undetected errors on a real transmission by one part per million. For a matched analytic wrong-delivery bound below one part per million require `odds_bits>=20` as well as `fa_bits>=20`. For a cell certificate the analogous credibility bound applies only to the registered event.

In analytic mode let $`h=\log_2(\pi_0/\pi_1)`$ and let $`U`$ upper-bound the **absolute prior-weighted omitted signal mass relative to the null**, before adding the common reference. Use the complete candidate set or a proved finite bound. For a winner with lower score and all rivals with upper scores, compute

```math
B=\log_2\left(2^h+2^{R+U}+
              \sum_{j\ne w}2^{R+A(j)}\right),\qquad
Q=R+A(w)-B,\qquad
P(\text{wrong}\mid y)\le \frac{1}{1+2^Q}.
```

Use `h-R` inside the denominator and cancel `R` algebraically, using its lower bound. Treat absent mass as zero. Include every valid rival. If a failed check is not an exact membership exclusion, keep its mass in the denominator. Forney's rule charges unit loss for a wrong decision and $`1/(1+2^b)`$ for erasure, with `b=odds_bits`. Choose the unique MAP word if `Q>=b`, subject to the separate null and mandatory checks. The MAP and optimality statements apply to complete posterior scores. With bounds the decision is a conservative subset. Never interpret a runner-up margin as a tail certificate.

Use these two implementable paths for unsearched mass.

1. **Analytic.** For a complete enumerator accumulate all other valid scores, including discarded entries, into `omitted_hi`. Trellises use sum-product over legal transitions in parallel with min-sum, tagging paths differing from each retained template via a prefix trie or subtracting retained lower masses from a total upper mass with outward rounding. For an incomplete linear code use a disjoint prefix tree on an invertible information set. At a node with `d` free binary coordinates, maximize all unresolved channel factors independently, charge all known disagreements and multiply the resulting prior-weighted maximum by `2^d`. Split in increasing information-set order along retained leaves and visit at most `1+2*L*k` nodes, summing untouched siblings once. Equivalently use a looser bound `(M-L)*max_unseen_mass` when certified. Outside a proved search bound, reject. A trellis that drops CRC restrictions may upper-bound the unnormalized rival sum with the valid-message prior, never divide by the larger relaxed codebook. Unknown tails are never zero.
2. **Calibrated observation cell.** For expensive incomplete searches and correlated demappers, certify the posterior **conditional on a fixed decision event**, without claiming a pointwise full-observation bound. Freeze the event `T` before holdout testing. It requires all structural gates, the null test, a unique winner and truncated list log odds `A(w)-LSE(rivals) >= b+1`. Empty rivals give an unbounded list margin. Include all additional filters and the actual retry/selection policy in `T`. A calibration record binds exactly one such event to the algorithm, channel law, SNR or certified range, priors, reference acquisition procedure, attempts, code, quantizer, cap and configuration hash. With independent labeled `H1` data certify a lower bound `l` on `P(T|H1)` and upper bounds `u_m,u_w` on respectively `P(true omitted|H1,T)` and `P(true listed but lost|H1,T)`. Count each failure once. Put `u=min(1,u_m+u_w)`. On `T` use the following **cell** lower bound, else reject.

```math
Q_{\rm cell}=\log_2\frac{(1-u)l}{ul+2^{h-F}} .
```

This follows by dividing numerator and denominator by $`P(T\mid H_1)`$. If `l=0` or `u=1`, erase. The table uses exact one-sided Clopper–Pearson limits rounded outward to Q48, with each tail allocated `0.01/(3*C)` for `C` preregistered cells. Use at least 1,000,000 independent signal trials per cell, at least 100,000 events `T` and enough additional **predeclared** trials to certify the requested odds. Test a disjoint release set. Never tune on either holdout, stop adaptively on a clean prefix, pool SNR bins after seeing failures or condition further on a hidden score. Unsupported cells fail closed. If a stratum is unidentifiable at runtime use the worst certified limits over the family. Cell credibility is statistical under its declared law. The separate null-test proof still requires its null assumptions.


#### Standalone and embedded arithmetic

- All public `log_*`, `omitted_hi` and `reference_lo` values except `pfa_bound_log2` are signed Q16 base-2 log units. `log_mass_lo/hi` enclose `A` before reference. `omitted_hi` is `U` or `LOG_ZERO` for a certified empty remainder. In cell mode set `omitted_hi=LOG_ZERO` as an unused slot, require `calibration_id!=0` and obtain the omitted risk from the pinned certificate. Analytic mode requires ID zero. A nonzero ID is the first 32 SHA-256 bits, big-endian, of the canonical profile record without ID. Reject zero, collisions, stale or unregistered IDs at build or load. Match all bound metadata before use. The caller of the standalone primitive supplies certified sufficient statistics and assumes responsibility for those inputs. Embedded decoders **construct** evidence, enforce the profile checks, and never trust public `accepted`, rank, omission or pass bits from a caller.
- `checked` lists performed checks, `failed` is a subset. Require `REENCODE` plus exact membership checks. `residual_rank` is in binary dimensions. `index` must equal the array position. Check count, ordering, interval direction and finite range ±$`2^{29}`$ bits. `evidence.flags` may supply only `CLAMPED, FOLDED, EXPERIMENTAL, ERASURE, COMPLETE` and `TIE`. Analytic `omitted_hi=LOG_ZERO` requires `COMPLETE`. With neither a finite analytic bound nor this certificate, finish the evaluation with `accepted=0` and `TAIL_BOUND` clear. Cell mode forbids `COMPLETE`. `TIE` is mandatory when equal best distinct costs occurred before pruning. Use identical common offsets for all entries and subtract only exact Q8 cost differences. All winners must be admissible. No eligible winner sets `winner=NO_INDEX`. Diagnostics never override failed structural checks.
- Precompute $`f(j)=65536\log_2(1+2^{-j/256})`$ for `j=0..8192`. Store floor and ceiling, with exact `f(0)=65536`. Generate using rational interval bisection, repeated squaring or an independently checked MPFR generator, and prove the outward enclosures in section 6. For `logadd(a,b)` take `max(a,b)` plus the upper correction indexed by `floor(abs(a-b)/256)` or lower indexed by the ceiling. Beyond 8192 use `[0,1]`. Apply the same table for the channel normalizer. Fold in ascending candidate index, tails in canonical traversal order, null first. Handle integer `LOG_ZERO` as a sentinel without arithmetic on it. For logs of positive counts, priors and cell rationals use precomputed directed Q16 enclosures per profile, or compare to powers of two with exact integer interval refinement. Exact powers use shifts. No platform `libm`. Round all winning evidence down and denominators up. Any overflow or non-certifiable interval fails closed.
- `log_post_ratio` is the lower Q16 bound on correct versus all other odds. Positive favors acceptance. Use `LOG_ZERO` for no valid bound. `accepted` is exactly 0 or 1, `candidate_count` is the retained distinct count, `winner` the selected index, `pfa_bound_log2=-F` in **whole** bits for a valid test, otherwise 0. `flags` records evaluation of H0, passing NP, Forney and checks, tail covered, exhaustive search, cell certificate used, tie, clamp, folded check, experimental mode and erasure solve in header bit order. `COMPLETE` requires exhaustive coverage, including any streamed remainder. Require `H0, NP_PASS, FORNEY_PASS, CHECKS_PASS, TAIL_BOUND` and no `TIE`. On insufficient evidence `accepted=0`. Rejecting a real signal counts toward FER.
- The profile checks below are mandatory in addition to `REENCODE`. Apply `SYNC` to every adapter, paged POCSAG and FT8 family, with a disjoint, predeclared known-symbol test requiring `reference_lo>=0` and at least one nonzero reference bit. Additional detection and grammar filters are frozen in calibration. Reference-only data always need `R>=F+J`. Caller must budget each mode, address, search window and interleaver tried. One ACK session counts all permitted rounds. A legal foreign transmission or an adversary reproducing a valid codeword is outside the fair-noise model.

#### Budget accounting and first fixtures

For calibration, each release profile fixes the exact schedule below before examining data. One **look** is one opportunity to deliver. Multiple candidates merged before a single test of the same observed frame and signal prior count once. Trying another decoder after a failed test counts again. A common algebraic mixture bound can be tighter. Use the explicit conservative schedule here to simplify audit. For independent external timing or address searches multiply by their maximum count. Fail on arithmetic overflow, a smaller declared `looks` or an unsupported budget.

| Decision | Minimum looks before external search factors |
|---|---:|
| One hard/soft proposal family followed by one gate, including RS 64 lanes, QR copies, a fixed trellis list, four WAVA passes or one OSD order | 1 per decoded word with its own budget |
| One jointly accepted RS batch under a common alarm claim | B, same policy and cap on every word |
| BP then one merged OSD rescue list | 2, or 1 for BP alone |
| BLE list growth on failed CRC only with one final gate | 1 per preselected S and address, no test between stages |
| HF eBCH control order 2 then order 3 | 2 per control reception |
| HF data per transaction | `4*(5-q)`, doubled for k=128 rescue |
| ADS-B | 1 per preselected window and repair mode. Unknown-location and declared-burst experiments have separate budgets |

Reserve looks **before** the call. For any OSD shell stop that consults the verifier at multiple weights, reserve one per weight tested including zero. The default profiles make a single call at the cap or at a strict ML stop with certified usable evidence. Before that call, a failed sufficient-condition or tail check only continues the search. Any retry requires a new reserved look. A deterministic recheck of exactly the same committed evidence for ACK consumes no fresh observations and cannot change a decision. Account for any wider protocol-level retries in the link ledger.

The first M0 fixture quantizes Q12 samples `0,256,4096,-4096,32767,-32768` under the default policy to `0,3,46,-46,127,-127` at width 8 and `0,92,1477,-1477,11818,-11819` at width 16. Sample minima here are genuine Q12 amplitudes. Only minimum **LLR** codes receive the special symmetric replacement.

For a standalone boundary test start with policy defaults, set `odds_bits=19` and give two entries with exact lower/upper pairs `(0,0)` and `(-1310720,-1310720)`, indices 0 and 1, both `checked=128, failed=0, residual_rank=0`. Set `reference_lo=1310720, omitted_hi=LOG_ZERO, flags=COMPLETE`. The required arena is 384 bytes. The null and runner-up terms are equal, each exactly one part in `2^20` of the winner. The result in struct order must be `1245184,1,2,-20,63,0,0`. Changing only `odds_bits` to 20 clears `FORNEY_PASS` and acceptance. Changing only `looks` to 2 clears `NP_PASS` and acceptance. Returning to the original policy and replacing `COMPLETE` by zero with `omitted_hi=-1310720` gives lower log odds `1206847`, also rejected. All four completed evaluations return `OK`. Apply the corresponding reject fixtures to the embedded transaction and require no writes there.

### 3.2 M1 · `bobcat_rs1b`

#### Wire registry and instruction operands

Use `1<=k<n<=255`, `r=n-k`, `0<=fcr<255`, `1<=prim<255` relatively prime to 255. The three allowed fields use polynomial bit `i` for $`x^i`$ and primitive element `02`. Dual basis requires `0x187`. Shortening prepends `255-n` virtual **zero** symbols. `alpha=02`, `beta=alpha^prim`. Message first, descending degree, followed by the remainder of `m(x)*x^r` divided by

```math
g(x)=\prod_{i=0}^{r-1}\left(x+\beta^{\mathrm{fcr}+i}\right).
```

| Profile | Polynomial | fcr, prim | Contract |
|---|---|---|---|
| QR, IL2P | `11D` | `0,1` | All 160 QR version/ECC splits. IL2P shortened `15/13` header on **scrambled** octets. |
| libcimbar, FX.25 | `11D` | `1,1` | `155/125` and shortened parity 16, 32, 64. |
| ECC 200 DataMatrix, Aztec-8 | `12D` | `1,1` | Include `243/175` and both ECC 200 144-square parity layouts. |
| Explicit legacy variants | `11D` or `12D` | specified by caller | Permit the requested legacy field. Never silently substitute it for ISO DataMatrix or Aztec-8. |
| CCSDS TM | `187` | `112,11` for 32 checks, `120,11` for 16 | Conventional or Berlekamp dual according to selector. Dual conversion covers data **and** parity. |

Upstream splits are [Dire Wolf IL2P](https://github.com/wb2osz/direwolf/blob/eda1383f5fa9d8ba3cb27f99db1d2c79494404c9/src/il2p_init.c), [FX.25](https://github.com/wb2osz/direwolf/blob/eda1383f5fa9d8ba3cb27f99db1d2c79494404c9/src/fx25_init.c) and [libfec RS conventions](https://github.com/quiet/libfec/blob/9750ca0a6d0a786b506e44692776b541f90daa91/rs.3). Pass caller-deinterleaved homogeneous blocks to core. Keep matching LLR and erasure permutations. For ECC 200 at 144 square, split data bytes round-robin over 10 blocks, first 8 carry 156 data, last 2 carry 155. Assign each of 62 parity rows in order `0..9` or `8,9,0..7` by explicit adapter parameter. Preserve the QR long-block extra byte before the interleaved checks. Other Aztec symbol widths stay outside `rs1b`.

For the direct instruction, broadcast the 64-bit number to every qword. Apply `_mm512_gf2p8affine_epi64_epi8(bytes,M,0)` or its AVX2 form. The high numeric byte is output row 0, and input bit 0 is the least significant **coefficient**. Identity is `0102040810204080`. In equations,

```math
F_M(x)_i=\operatorname{parity}\!\left(x\mathbin{\&}
  ((M\mathbin{\gg}(56-8i))\mathbin{\&}255)\right),\qquad 0\le i\lt8 .
```

| Source | Image of polynomial `02` | To AES `11B` | From AES `11B` |
|---|---|---|---|
| `11D` | `03` | `ffaacc88f0a0c080` | `ffaacc88f0a0c080` |
| `12D` | `09` | `ef18a8fa08980cf0` | `4b98501012368622` |
| `187` polynomial | `27` | `9f829abc34466cb8` | `8dfe88e4e27a56fc` |
| `187` dual | `27` for dual byte `af` | `f7fbd03d910e678e` | `5123cccfe1bb45a0` |

**Packing correction.** The research display rows `ff5533110f050301`, `f718155f1019300f` and `d2190a08486c6144` require reversing bits **within each byte** to give the first two direct-operand rows. Passing them unchanged sends polynomial 1 to `ff` or `ad`. Leave the two CCSDS rows unchanged. I tested the direct operands with native `VGF2P8AFFINEQB` and `VGF2P8MULB` for 65,536 ordered products per representation at **both** 256-bit and 512-bit widths. All 524,288 comparisons to carryless scalar reduction passed. This checks matrix semantics, independent of production kernel timing. Regenerate by transposing columns `root^j` in AES, then invert by binary elimination. For dual, map conventional to dual by `c75bf2ef0d6b69fe` and back by `9460b3371c3edd9b`. The conventional unit columns produce `7b af 99 fa 86 ec ef 8d`, in [libfec Tal order](https://github.com/quiet/libfec/blob/9750ca0a6d0a786b506e44692776b541f90daa91/gen_ccsds_tal.c). Equivalently dual bit `j` equals $`\operatorname{Tr}(x\alpha^{117(7-j)})`$. Dual multiplicative one is `7b`. Compose **offline** so each ingress/egress takes one affine instruction. Between any representations `s,t` use `inverse[t] composed with forward[s]`. The `187 -> 11D` map is `9dc0f204a6fed4b8`, taking `02` to `34 = 02^106` in `11D`. Thus CCSDS transports to `prim=146` with unchanged `fcr`, never to default QR roots.

Concrete smoke vectors use `k-1` zero wire octets and a final **wire** byte `01`. Expected parity hex follows.

```text
11D 0   1  r=7   7f7a9aa40b4475
11D 0   1  r=2   0302
11D 1   1  r=30  b5ff52e4454a6eaed2697643ad678b15d241e9f2e9494b6f75b074994559
12D 1   1  r=24  c13260b8b50c7cfeac05159bdffbc59b15b0276dcd58be34
187 112 11 r=32  5b7f56101e0deb61a5082a3656ab207120ab56362a08a561eb0d1e10567f5b01
dual       r=32  660827f283411b8b28e61fad2759c879c85927ad1fe6288b1b4183f227086601
```


#### Hard, soft and batch execution

1. `B` homogeneous row-major messages of `k` bytes become `B*n` bytes. Both decoders output **full corrected words**, plus exactly `B` reports. Hard `received` is `B*n`, soft `rx` is `B` records each with `8*n` wire-bit samples. `erased` is absent or `B*n` bytes, per-octet `00/ff` for whole-symbol modes and bitwise masks for the bit solver. Apply erasure masks before scoring, setting the corresponding evidence to zero. Require `soft_mode=0` for hard-only configuration or an enumerated soft mode for soft decode. Encoding and hard decode also accept a soft-enabled configuration. `B=1` and `B=64` are the same ABI and use direct fast paths. Tile general `B` by `64/32/16/1` lanes and zero inactive lanes. Never load the next row past the supplied span.
2. Encode with systematic LFSR division or an equivalent transposed parity matrix. Decode in the chosen arithmetic basis. For wire index `j` define $`X_j=\beta^{n-1-j}`$. Compute `r` Horner syndromes $`S_i=\sum_j y_j X_j^{\mathrm{fcr}+i}`$, starting at `i=0`. Short-circuit clean words only after validating erasure count. For erasure set `E` of size `e<=r` form $`\Gamma(z)=\prod_{j\in E}(1+X_j z)`$. Multiply $`S(z)=\sum_{i=0}^{r-1}S_i z^i`$ by `Gamma` modulo $`z^r`$, discard its first `e` coefficients, and run BM on the remaining `r-e` samples.
3. Scalar BM oracle starts `C=B=1, L=0, m=1, b=1`. At sample `i` compute discrepancy `d=s[i]+sum(C[j]*s[i-j],j=1..L)`. If zero, increment `m`. Else save `old=C`, update `C += (d/b)*z^m*B`. If `2L<=i` set `L=i+1-L, B=old, b=d, m=1`. Otherwise increment `m`. Require `2L+e<=r`. SIMD may keep `C` unnormalized, computing the full scaled discrepancy including `C[0]` and updating `C=b*C+d*z^m*B` with the old scaled `B,b`. Preserve common scale until the magnitude ratio.
4. Set $`\Lambda=\Gamma C`$, $`\Omega=(S\Lambda)\bmod z^r`$. Chien evaluates at each $`X_j^{-1}`$ in transmitted positions. Require exactly `L+e` distinct simple roots, including every erasure. No pad root, non-erasure zero magnitude or missed root. At a root use

```math
\Delta_j=X_j^{1-\mathrm{fcr}}
\frac{\Omega(X_j^{-1})}{\Lambda'(X_j^{-1})},
\qquad y'_j=y_j+\Delta_j .
```

Recompute every syndrome, compare regenerated parity and enforce `2*changed_outside_E+e<=r`. Allow zero magnitude on a declared erasure. More than `r` erasures or inconsistent recurrence yields uncorrectable. The radius theorem makes no assertion beyond this domain.

5. The optimized `r<=32` one-word path targets reformulated inversionless BM with 49 active bytes per vector (32 recurrence/evaluator positions plus 17 locator positions). Keep the backup vector separately. Require an iteration-by-iteration normalized locator/evaluator comparison to the oracle, including odd `r`, all-zero discrepancies and erasures. Do not append fake syndrome samples to change BM length. Use striped multi-register or arena rows for larger `r` or locator degree above 16. GFNI-free tiers split fixed multiplication into low/high nibble shuffles, variable multiplication into eight carry-reduced masked shifts. Keep one column per vector for independent-word batching. Freeze inactive lanes with masks and test dirty inactive lanes.
6. **`RS_GMD_CHASE`** runs exactly 64 proposals unless no feasible radius exists. Rank symbols by minimum absolute bit LLR then index, ignoring pre-erased symbols. Rank bits within each by magnitude then wire index. Lanes `0..15` add the first `floor(i*min(30,r-e)/15)` weakest available octets to `E` for lane `i`. Lanes `16..47` perform Chase-II over the weakest bit of the five weakest distinct available bytes, using reflected Gray index `g(t)=t xor (t>>1)` at `t=lane-16` and the original erasures. Lanes `48..63` erase the weakest `min(4,r-e)` extra symbols and apply the same construction to the next four symbols. Missing variables are fixed zero. For each GMD step extend the erasure product and update the syndrome convolution, share hard syndromes and apply sparse syndrome deltas for Chase. Each trial calls the **RS BDD**. Rank survivors by the original observation, deduplicate, require `SYNDROME` and common verification with `u=8k`. Never use ranked raw CRC masks.
7. **`RS_BIT_ERASURES`** expands parity by encoding binary unit messages, then solves `H_E*x=H_known*y` with packed elimination. Require a unique consistent solution, zero re-encoded syndrome and at least 48 residual binary checks. Limit to `n=155,k=125,11D,1,1` and 1–192 erased bits. Treat saturated glare pixels as erasures, retain all untouched bits. Even a unique solve goes through the verifier.
8. **QR header ML.** For `copies=1,2` feed consecutive complete copies in descending polynomial order. A format word is `(a<<10) xor rem(a<<10,0x537) xor 0x5412` for `a=0..31`. Version uses `(v<<12) xor rem(v<<12,0x1f25)` for `v=7..40`. Include `format(0)=5412` and `version(7)=07c94`. Enumerate 32 or 34, sum copy LLRs in 32 bits, keep original common likelihood factors, enforce `SYNDROME|SYNTAX` and full posterior. Return the unshifted integer in one byte. Do not add likelihood twice for copied samples.

#### Shim boundary

Implement two opt-in side libraries and include-directory overlays in `compat/`. Never link a legacy symbol into either core target. Compile an inline source mode with prefixed `static inline` wrappers selected by typed macros, and a separate shared-library ABI mode using the same private, hidden single-word implementation and audited ISA objects. No FFI, virtual dispatch, secondary codec, duplicate GF conversion or extra hot allocation. The input/output adapters and required commit copy still cost instructions. Check disassembly for a direct call or tail jump and test matched throughput separately.

- Match [quiet/libcorrect declarations](https://github.com/quiet/libcorrect/blob/ee82e6673a806dfdf0a969b975ab36596ecc5401/include/correct.h). Export only `correct_reed_solomon_{create,destroy,encode,decode,decode_with_erasures}` from `libbobcat_correct.so`, using the opaque tag `struct correct_reed_solomon`, native `ssize_t` and exact constness. Create takes `(uint16_t polynomial,uint8_t fcr,uint8_t prim,size_t r)`, destroy the handle, encode/decode `(handle,const uint8_t *input,size_t length,uint8_t *output)`. Insert `const uint8_t *locations,size_t count` before output for the erasure variant. Offsets are shortened word indices. Permit the documented encode alias. Return `-1` on failure, `n-r` on decode and **255** on successful encode even when writing only `length+r` bytes, matching the [pinned encoder](https://github.com/quiet/libcorrect/blob/ee82e6673a806dfdf0a969b975ab36596ecc5401/src/reed-solomon/encode.c). Core has no legacy length convention.
- Match [quiet/libfec declarations](https://github.com/quiet/libfec/blob/9750ca0a6d0a786b506e44692776b541f90daa91/fec.h) for `void *init_rs_char(int symsize,int gfpoly,int fcr,int prim,int nroots,int pad)`, `void free_rs_char(void *)`, `void encode_rs_char(void *,unsigned char *,unsigned char *)` and `int decode_rs_char(void *,unsigned char *,int *,int)`. For `{encode,decode}_rs_{8,ccsds}` remove the first argument and append `int pad`. The `8` variant is conventional `187`, `ccsds` is dual. Provide `unsigned char Taltab[256],Tal1tab[256]` in this DSO alone. Require `symsize=8`, supported fields and `n=255-pad`. Encode writes parity only. Decode commits in place, translates mother positions by subtracting pad on entry and adding pad on return, and writes located indices in [libfec Chien order](https://github.com/quiet/libfec/blob/9750ca0a6d0a786b506e44692776b541f90daa91/decode_rs.h) (ascending scan exponent `1..255` for `alpha^i`). Return locator count including declared erasures on a nonzero syndrome, 0 for clean input and −1 on failure. Reject duplicate, pad and out-of-range positions. Require location capacity `r` if nonnull. Invalid void calls leave buffers unchanged.
- Only the standalone legacy create/free lifecycle may own a cold allocation in the separate DSO. Provide direct arena-backed constructors for source users. Handleless `_8`/`_ccsds` use a bounded single-word hard scratch specialization on the stack, within the stack cap, with immutable tables. Test compatibility by recompiling identical unchanged RS clients with each overlay and by relinking prebuilt clients against matching legacy SONAME aliases in a private test directory. No system replacement or unrelated convolutional symbol claim.

### 3.3 M1 · `bobcat_golay_short`

Define `cyc(m,g)` as `(m<<deg(g)) xor rem(m<<deg(g),g)`, highest coefficient first. `ext` appends the XOR of all bits at the low end. Use `algorithm=ML` except POCSAG also accepts `CHASE`. `uap=0` outside BT_HEC. All decoders return the systematically recovered data bits, packed MSB first, after `SYNDROME` and applicable parity or CRC validation. BDD returns the unique word within the stated radius and otherwise erases. Never fall through from hard to a soft path on fabricated LLRs.

| Profile | Data → observations | Frozen map and hard rule |
|---|---|---|
| M17 | 12 → 24 | `ext(cyc(m,0xc75))`, `m=1 -> 0018eb`, radius 3. For inputs `1<<j` with `j=0..11` the low 12 bits are `8eb 93e a97 dc6 367 6cd d99 3da 7b4 f68 63b c75`. All 4096 words must match [libm17](https://github.com/M17-Project/libm17/blob/c749bb409c624baf3c189156c1c930630e981db1/math/golay.c). |
| POCSAG31, POCSAG32 | 21 → 31 or 32 | `cyc(m,0x769)`, append even parity only for 32. Radius 2. For pages require batch sync `7cd215d8` and independent FSK energy. Hard block API assumes caller framing. Soft API consumes the first 32 sign-aligned reference observations as sync with at most two hard disagreements. Further independent reference symbols are permitted under the common test. |
| BT15 | 10 → 15 | `cyc(m,0x35)` in chronological dewhitened data order, radius 1. First unit bit followed by nine zero bits produces check bits `11010`. |
| BT_HEC | 10 → 54 | Append 8-bit HEC from the UAP loaded as unsigned byte, MSB-feedback shift, `0xA7` low taps, no final XOR, output bit 7 first. Repeat each of 18 bits three times. Input is dewhitened per replica. Hard majority then require valid HEC, soft sum triples then score all 1024 legal headers. Require `CRC`. See [Bluetooth BR/EDR sections 7.1–7.5](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v7.0/out/en/br-edr-controller/baseband--bb--specification.html). |
| TC63 | 56 → 64 | `cyc(m,0xc5)`, complement seven check bits, append zero fill. Strip the fill and undo complement before the 63-bit syndrome. Require hard fill zero, correct one error in 63 bits. Include known fill in soft scoring. [CCSDS 231.0-B-4 section 3](https://ccsds.org/Pubs/231x0b4e1.pdf#page=24). |
| P25_NID | 16 → 64 | 12-bit NAC then DUID. `cyc(m,0xcd930bdd3b2b)` on 63 bits, distance 23, radius 11. Append 1 for DUID 5 or 10, 0 for 0, 3, 7, 12, 15. Reject other DUIDs or inconsistent hard flag. Strip external status symbols. Enumerate 28,672 valid NIDs on soft input. [P25 flag construction](https://github.com/g4klx/MMDVMHost/blob/master/P25NID.cpp). |
| DMR_QR16 | 7 → 16 | `ext(cyc(m,0x139))`, radius 2, enumerate 128 for soft ML. `m=1 -> 0273`. [DMR QR encoder](https://github.com/g4klx/MMDVMHost/blob/master/QR1676.cpp). Full BPTC product decoding stays outside v1. |

For binary CRC-style register updates in this document, absent an explicit exception, XOR incoming bit with old MSB, shift left by one masking to width, then XOR the low polynomial when feedback is one. Run once over the stated inputs. A polynomial remainder of data followed by width zeros is equivalent for a zero seed. Never append those zeros twice. For BT_HEC require the UAP byte and chronological first bit exactly as in the [Bluetooth sample data](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core_v6.3/out/en/br-edr-controller/sample-data.html). `PARITY` is mandatory on extended words and flags. `SYNTAX` additionally covers reserved DUIDs.

**Turyn construction in actual M17 coordinates.** Number bits from integer LSB 0, so wire index is `23-i`. Within each octet map bit `j=0..7` to the following positions.

```text
A0     0  1  3  5  6  7 11 12
A1     2  9 19 16  8  4 14 13
A2    10 17 20 21 15 23 22 18
H generators   1b 2d 4e 87
T generators   1e 2b 47 8d
```

For $`t\in T`$ and $`a,b\in H`$ deposit $`(t+a,t+b,t+a+b)`$ in those three blocks over $`\mathbb F_2`$. I checked the resulting set equals all 4096 systematic words. Each span contains `ff` and their intersection is `{00,ff}`. Quotient each by complements, using the first three generators. The three complement controls map bijectively to independent output complements. Compute eight signed length-8 Walsh transforms per block, one per `t` representative, in the column order determined by the three H row bits. Compare 512 triples by adding absolute correlations for `a,b,a xor b`, restore the three signs and preserve equal-cost alternatives. Compute octet correlations only in this transform. Use a separate posterior calculation for probabilistic acceptance. Use 32-bit final correlations. Hard decoding uses a 4096-entry syndrome-to-leader table, filling only weights 0–3. Exhaustively compare ML costs, ties and spectrum `1,759,2576,759,1` at weights `0,8,12,16,24`. The 19.9 ns target measures the vector ML proposal, with a separate verified API cell.

**Reduced syndrome trellis.** Columns `h[i]` are binary remainders `x^(n-1-i) mod g` of the unextended word. For POCSAG32 replace each by `2*h[i]+1` and append column 1. At cut `i` keep prefix syndromes in the intersection of processed and remaining spans. Start and finish at zero, add edge `s -> s xor b*h[i]` with the observation's disagreement cost. Backtrack through original indices. If prefix including the current column has rank `a`, suffix including it has rank `b` and total rank is `r`, the section has `2^(a+b-r)` edges. Generate and pin these zero-based orders.

```text
POCSAG32  7 31 16 30 26 11 18 28 3 17 12 2 24 23 8 13
          21 5 10 20 27 15 25 9 4 1 22 29 19 14 6 0     14972 edges
BT15     13 14 5 0 10 1 8 7 11 6 12 9 3 2 4               220 edges
```

Use natural order on POCSAG31 and TC63. For TC63 partition the 128 syndrome labels by the high four bits into 16 cosets of eight, with low-three-bit XOR shuffles. For optional POCSAG Chase-II, choose six least reliable coordinates, enumerate 64 Gray subsets, invoke radius-two BDD, deduplicate and gate the list. Never use success of Chase or parity as a signal detector. Compute exact soft MAP competitors by sum-product on the same reduced graph when certifying analytic omitted mass. Use full-message counts `4096,2^21,1024,1024,2^56,28672,128` in profile order, sharing the POCSAG count.


### 3.4 M2 · `bobcat_viterbi_wava` and MLSE

Use `data_bits=1..10240` and `K` in 4, 5, 7, 9. For input bit `b` put `v=(state<<1)+b`, emit `parity(v & g0) xor invert[0]` then `parity(v & g1) xor invert[1]` and keep the low `K-1` bits. Bit 0 of each mask multiplies the current bit. Require masks of width at most K, nonzero, collective degree K−1, polynomial gcd 1, `invert<=3`. `period=1..64` counts serialized output bits, bit 0 of `puncture` is first, 1 keeps, higher unused bits zero. Reject empty masks or an empty transmitted frame. The phase starts at zero and spans tail bits. Encode writes the kept bit count packed, decode inserts zero-cost punctures. Maximum likelihood always scores only transmitted bits.

`ZERO_TAIL` starts at zero and appends `K-1` zero inputs. `TRUNCATED` uses `start_state<S`, no forced end and no extra bits. `TAIL_BITING` uses at least `K-1` data bits, initial state equal to the last `K-1` chronological bits shifted into the register and no extra bits. Set `start_state=0` outside truncated mode. `RAW` uses no outer check, `interleave=0`. For `K<=7` use `list=1,2,4,8,16,32`, except circular mode uses 1. `K=9` requires tail biting and 1. Encoding/decoding includes/excludes check bits as specified here.

| Preset | `g0,g1,invert` in hex | Puncture and payload |
|---|---|---|
| BLE | `0f,0d,0` | `1`, zero tail. The adapter supplies the two separate blocks. |
| M17 LSF | `19,17,0` | `(1101)×15` then `1`, period 61. `data_bits=240`, 224 input bits plus CRC-16 `5935`, seed `ffff`, no final XOR, 4 flush bits, 368 output bits. `M17_LSF`, `list=8`, `interleave=0`. |
| M17 stream, packet | `19,17,0` | RAW 144 bits, eleven ones then zero, gives 272 bits. RAW 206 bits, seven ones then zero, gives 368. Both zero tail. |
| CCSDS TM, Voyager/DSN | `4f,6d,2` or `6d,4f,1` | Unpunctured, respectively `171,133` or `133,171` octal **connection vectors** read input-first. Explicitly configure inversion. RAW supports continuous segments with externally known start state. |
| 802.11 BCC | `6d,4f,0` | RAW `X/Y=1/1, 11/10, 110/101, 11010/10101` for rates 1/2, 2/3, 3/4, 5/6. Scrambling, tail placement and pad bits belong to the PHY framer. |
| DVB-S | `4f,6d,0` | RAW `X/Y=1/1, 10/11, 101/110, 10101/11010, 1000101/1111010` in increasing rate through 7/8. |
| HF-CTRL WAVA | `1af,11d,0` | RAW 64 bits, 128 outputs, period 1, mask 1, 256 states. The HF wrapper adds its checks before encoding. |

Interleave X,Y mask pairs in time before packing. The unpunctured, zero-tail, one-bit message `1` gives 14 coded bits packed `ba48,7584,df2c,ef1c` for CCSDS, DSN, WLAN and DVB respectively. For M17 LSF feed data bytes `00..1b` in order. CRC is `f305` and SHA-256 of the 46 punctured octets before external interleaving starts `c94fb1fc175140fb`. Freeze external per-rate impulse vectors. Reference [M17 convolutional encoding](https://github.com/M17-Project/libm17/blob/c749bb409c624baf3c189156c1c930630e981db1/encode/convol.c), [libfec polynomial conventions](https://github.com/quiet/libfec/blob/9750ca0a6d0a786b506e44692776b541f90daa91/fec.h) and [ETSI EN 300 421 Table 2](https://www.etsi.org/deliver/etsi_en/300400_300499/300421/01.01.02_60/en_300421v010102p.pdf#page=12). IL2P proper uses scrambled RS. If a transport adds a convolutional envelope, explicitly compose RAW with `IL2P15` at that boundary.

**Survivors and lists.** At each bit, add weighted disagreement of the two nonpunctured outputs to each predecessor cost. Pick the cheaper path, then lower predecessor state, then input bit. Store exact runner-up differences, selected predecessor and path origin. Normalize by subtracting the finite minimum each step. Unreachable states have a separate mask. Use 32-bit normalized metrics and 64-bit totals. A narrow 16-state M17 byte kernel is eligible only when a proved spread plus next branch fits before each add. Otherwise widen **before** the first overflowing step. Compare tied terminal states in ascending order. Trace the entire block to the legal start and remove forced input bits. Re-encode with exactly the same state and mask.

For serial list output retain at most `L` cheapest disjoint suffix partitions in a sorted fixed array. Start with one cheapest-prefix traceback per legal final state. On popping a path with a fixed suffix starting at `t`, split the remaining paths by the **last** transition before `t` at which they differ. For each reachable alternate predecessor, fix that edge and all later edges, reuse its best prefix metric, and store parent ordinal, split time and predecessor. Use split time descending then predecessor ascending then parent ordinal for equal costs. Only free earlier prefix edges in children. This enumerates without duplicate paths. A full frontier may discard entries beyond the remaining output budget. Keep discarded probability accounted for. A CRC failure can expand a list. A CRC pass still needs the verifier. In RAW return the best path after gating, in LSF require `CRC` and return 28 bytes. For no-CRC profiles use all `2^data_bits` messages, for LSF use `2^224`.

**WAVA.** Run exactly four full circulations for tail biting, including K=9. Start pass 1 with all state metrics zero. Subsequent passes reuse the previous normalized end vector. Reset origins to each start label at every boundary. For each end whose surviving origin equals that end, traceback exactly `T` steps, require start equals end, re-encode all branches and rescore using only that pass's channel observations. Keep the best 64 distinct circular words over the four passes with a tail certificate. Reject on no circular survivor. A repeated normalized vector alone proves neither closure of the chosen path nor global ML. For a stronger test, if the minimum over all unconstrained paths from a common equal-cost initialization is attained by a closed path, it certifies circular ML. Always verify. Compare to all-start-state closed Viterbi for short frames.

**Concatenated CCSDS.** `TRELLIS_CCSDS_RS`, `I=interleave=1..5`, `data_bits=2040*I`, K=7 CCSDS ordering, period 1, mask 1, `list=32`, start zero. Freeze a terminated laboratory fixture and a truncated known-start flight-segment fixture. Transmit `223*I` bytes split as `data[j*I+i]` into dual RS(255,223) lanes, reinterleave all 255 rows, serialize MSB first, then convolutionally encode. No randomizer in this fixture. The external receiver must supply derandomized-equivalent metrics for a randomized link, including the convolution of the known scrambling sequence where appropriate. Decode only through `decode_ccsds`. Test each Viterbi list member through hard RS per lane. For the first path additionally rank bytes by minimum absolute max-log bit margin (forward/backward constrained costs), then index, and try common nested counts 2,4,…,16. Merge at most 40 **whole-frame** proposals. Require all outer syndromes, re-encode every corrected interleave through K=7, and score the original received soft path, with `u=1784*I`. Never independently splice the winning lanes from unrelated paths. Return `223*I` bytes in source order.

**FM0/Miller.** `data_bits=1..2048`, `last_level,last_bit` are known binary state at end of preamble. Input is two chronological half-symbol LLRs per bit after phase correction. Level 0 maps to positive polarity. Let `l` be the previous final level and `p` the previous bit. FM0 requires `m=1,last_bit=0` at entry. First level `a=l xor 1`, second `d=a xor (1-b)`, next state `d`. Miller requires `m=2,4,8` and signed matched integration against the known subcarrier over each half-symbol. First level `a=l xor ((1-p)*(1-b))`, second `d=a xor b`, next state `(d,b)`. Score both half levels. Use the same traceback with two or four states, free end, `list=1,2,4,8,16`, no RN16-derived prior. Return `data_bits` verified bits. `mlse_decode` uses the unrestricted line-code prior. RFID calls the private proposal kernel and verifies the legal protocol word once.


### 3.5 M2 · `bobcat_osd`

- `CUSTOM` accepts a full-row-rank binary `G` of exactly `k*b(n)` bytes, `1<=k<n<=512`, `k<=128`. Each row is separately MSB packed with zero tail. Encoding is `uG`. Reject rank deficiency during sizing and execution. Named profiles require absent generator and matching `n,k`. `order=0,1,2` or 3 for `k<=101`. No order four or high-rate RS image fallback. Embedded LDPC follows its tighter table. Require `SYNDROME` by comparison with the full regenerated codeword.
- `QR1H=(208,72)` and `QR2H=(352,128)` are `11D,0,1` RS `26/9` and `44/16`. `IL2P15=(120,104)` is `11D,0,1` RS `15/13`. Build each row by feeding a **wire MSB first** unit data vector through `rs1b`. The IL2P boundary is exactly 13 scrambled input bytes and two RS bytes. The [Dire Wolf scrambler](https://github.com/wb2osz/direwolf/blob/eda1383f5fa9d8ba3cb27f99db1d2c79494404c9/src/il2p_scramble.c) is outside this matrix. Descramble only the verified header. For the RX integration test start `s=0x1f0` and for each on-air scrambled data bit `x` produce `x xor (s & 1)` then `s=((s>>1)+(x<<8)) xor (x<<3)`. Do not descramble parity.
- `EBCH128=(128,64)` uses primitive field `0x89`, element `02`, narrow-sense zeros 1 through 20 and their doubling closure modulo 127. The resulting degree-63 binary generator is `0xa1ab815bc7ec8025`. Use `ext(cyc(m,g))`. Input `0080000000000050` gives `008000000000005040090154300cb42b` of weight 22. Twenty consecutive roots give at least 21 before even extension, proving equality after extension.

**MRIP algorithm.** Internal bitset word `j/64`, bit `j%64` represents column `j`. Clear unused high limbs. Sort indices by declining absolute proposal reliability, stable ascending original index. Scan in that order for a pivot in rows `r..k-1`. Choose the first nonzero, exchange it into row `r` and XOR it out of every other row using SIMD on full limbs and a masked tail. Apply the same operations to `I_k` to obtain `U`. Skip dependent columns, record selected indices `I`. At completion `G'=UG` satisfies `G'[:,I]=I_k`. This greedy independent set maximizes total reliability. Keep wire columns in place. Recover data by `vU` where `v` is the chosen pivot assignment.

Start from **channel** hard decisions on `I`. BP may reorder pivots, never replace the channel metric. Enumerate information-coordinate changes in increasing weight using fixed-weight reflected Gray order, recursively `G(n,w)=G(n-1,w)` followed by reversed `G(n-1,w-1)` with index `n-1` included. Weight zero is the empty set, weight n the full set, infeasible weights empty. Recompute the first of each shell. Within a shell XOR exactly the two changed generator rows. Score groups of 16/32/64 proposals with widened integer sums, cap at 64 distinct retained words, and stream analytic omitted mass or use the calibrated rule. An information-set trial always constructs a codeword. No decoder tests ranked channel-noise masks against a raw CRC.

After all weights through `q`, let $`a_1\le\cdots\le a_k`$ be the **channel** magnitudes on `I`. Any unvisited word has cost at least $`B_q=\sum_{i=1}^{q+1}a_i`$. If best cost is strictly lower, the unique best among visited words is ML provided membership is exact and no earlier tied minimum exists. If a shell was pruned, use the minimum valid lower bound across **all** skipped subtrees. Equality cannot certify a unique optimum. Use `number_unseen * 2^(common_score-Bq)` as a conservative tail bound in consistent log units. Early stop requires both the certificate and sufficient verifier evidence, otherwise continue to the cap. An order cap alone is never an ML certificate.

| Search | Exact cumulative proposals without pruning |
|---|---:|
| QR1H order 2 | 2,629 |
| QR2H or TC256 order 2 | 8,257 |
| IL2P15 order 2 | 5,461 |
| eBCH order 2 / 3 | 2,081 / 43,745 |
| FT8 unfolded order 2 / 3 | 4,187 / 125,672 |
| FT8 folded order 2 / 3 | 3,004 / 76,154 |

OSD corrections against a CRC-constrained subcode use only eligible words as winners. The bound still holds because removing words cannot reduce the minimum outside the visited set.

### 3.6 M3 · `bobcat_ldpc_hf`

The table fixes the graph ID order. `u` is user data bits, `k` includes the outer check and `n` counts LDPC bits only. Encoding accepts `b(u)` bytes and returns `b(n)`. Decoding consumes `n` channel LLRs and returns `b(u)`. BP uses `iterations=1..32`, default test setting 25, with a full syndrome check after each sweep. `order` is zero for BP-only or 1 through the table maximum, never larger. Set `fold_crc=0` except the FT8 option. Graph names remain distinct even at equal dimensions.

| ID and profile | n / k / u | H edges | scale | max order | additional validation |
|---|---|---:|---|---:|---|
| 1 FT8 / FT4 LDPC layer | 174 / 91 / 77 | 522 | 7/8 | 3 | CRC-14 over 77 bits plus five zeros, low taps `2757` |
| 2 legacy MSK144 | 128 / 80 / 72 | 384 | 7/8 | 3 | historical check octet below |
| 3 MSK144 | 128 / 90 / 77 | 384 | 7/8 | 3 | CRC-13 over 77 bits plus six zeros, low taps `15d7` |
| 4 FST4 | 240 / 101 / 77 | 720 | 7/8 | 3 | CRC-24 low taps `00065b` |
| 5 FST4W | 240 / 74 / 50 | 720 | 7/8 | 3 | same CRC-24 |
| 6 TC128 | 128 / 64 / 64 | 512 | 3/4 | 3 | transmitted LDPC block |
| 7 TC256 | 256 / 128 / 128 | 1024 | 3/4 | 2 | Orange Book profile |
| 8 TC512 | 512 / 256 / 256 | 2048 | 3/4 | 0 | transmitted LDPC block |
| 9 `HRA_56_56` | 112 / 56 / 56 | 279 | 7/8 | 2 | low-weight replay |
| 10 `HRA_112_112` | 224 / 112 / 112 | 559 | 7/8 | 2 | graph-specific scale locked |
| 11 `H_128_256_5` | 256 / 128 / 128 | 894 | 7/8 | 2 | codec2 data |
| 12 `H_256_512_4` | 512 / 256 / 256 | 1535 | 7/8 | 0 | codec2 data |
| 13 `HRAb_396_504` | 504 / 396 / 396 | 1406 | 7/8 | 0 | legacy data |
| 14 `H_2064_516_sparse` | 2580 / 2064 / 2064 | 7223 | 7/8 | 0 | BP only |
| 15 `H_1024_2048_4f` | 2048 / 1024 / 1024 | 8923 | 7/8 | 0 | DATAC3 and DATAC4 parent |
| 16 `H_4096_8192_3d` | 8192 / 4096 / 4096 | 25474 | 7/8 | 0 | DATAC1 parent |

**Graph serialization oracle.** For each matrix, concatenate dense rows in native check or input order, wire columns from 0 up. Pack MSB first and append zero low bits to the next octet on **each** row. Hash `H` and `G` independently using SHA-256. Each `G` row encodes one unit of the full `k`-bit input including check positions. The following are the first 16 hex digits of each digest. Require all 16 matrix pairs regenerated by independent QA with full digests in `data/graphs.lock`, zero mismatch on every bit of every unit vector, `rank(H)=n-k`, `rank(G)=k` and `G*H^T=0`. Do not depend on source-tree ordering of generated CSR edges.

```text
ID H-prefix          G-prefix
 1 a3023baaa8ce5de8  bcbbe78d70536d99
 2 e76ab5ebf7ec5d88  0d10b9a784671b77
 3 590386769ee65367  8ea399098e01c8af
 4 37377a1cf340cdcc  39fc41713692763d
 5 89c915784003c14e  46b1528c4e2f976b
 6 b5e530b206707f8c  d29f3d131c9bcf54
 7 6143ea9c862adc71  4c15e8eac5bc38f2
 8 b2cfa117f6be3bee  0c6aa6efe0282bca
 9 607410061618911d  b04ae8aa0aba0e3e
10 c77baf694d5171ff  85f20bc72f6e6db5
11 b76f3bbcc438f50c  dd1fe56cfb0abc4f
12 bf07ea3c9ccaadfc  6b0f9ada34ead042
13 88cf598f4383d7bb  935f08a3c020c71c
14 80d458f8145c1eaf  0d44e4df3ebe7430
15 83e9873074971147  88b244c7636472cf
16 7a639af1e4d460b7  a2c50515c9b4e1da
```

**Reconstruction recipes.** Generate numeric tables independently from published parameters and wire tests. Use separately built, license-reviewed upstreams as oracles. Do not import their decoder implementations into the BSD core.

- ID 1 uses [ft8_lib constants](https://github.com/kgoba/ft8_lib/blob/9fec6ca39886edbf96f4f5e71edc76da5074e871/ft8/constants.c). For each column take its three one-based `Mn` check numbers minus one. The 83 parity masks are MSB-first, discard five trailing unused bits per 12-byte mask. `G=[I|P]`. Check [CRC padding](https://github.com/kgoba/ft8_lib/blob/9fec6ca39886edbf96f4f5e71edc76da5074e871/ft8/crc.c). FT4 scrambling belongs to the caller before this layer.
- ID 2 uses [WSJT-X legacy encoder and column permutation](https://github.com/WSJTX/wsjtx/blob/f2c90ec111a8fd8964fdd21f36e5768b0fd34398/lib/encode_msk144.f90) and `lib/bpdecode144.f90` at that revision. Place 48 parity bits then 80 systematic bits into `tmp`, then `wire[colorder[i]]=tmp[i]`. Match the actual [legacy message packer](https://github.com/WSJTX/wsjtx/blob/f2c90ec111a8fd8964fdd21f36e5768b0fd34398/lib/genmsk144.f90). Its 8-bit field is a hash, **not a generic CRC-8**. For nine packed bytes initialize `a=b=c=0xdeadbeef+9+146` modulo 32 bits. Add LE32 of bytes 0–3 to `a`, LE32 of bytes 4–7 to `b` and byte 8 to `c`. On target/source pairs `cb,ac,ba,cb,ac,ba,cb` apply `target=(target xor source)-rotl32(source,r)` with `r=14,11,25,16,4,14,24`. Append low byte of `2*(c & 32767)`. Require `SYNTAX` for this field. Never credit eight independent check bits.
- ID 3 uses [WSJT-X modern encoder](https://github.com/WSJTX/wsjtx/blob/967c85a6119110788b0df3782cf796485b2cee14/lib/encode_128_90.f90), `lib/ldpc_128_90_{generator,reordered_parity}.f90`. IDs 4 and 5 use the same revision's `lib/fst4/ldpc_240_{101,74}_{generator,parity}.f90` and [24-bit division](https://github.com/WSJTX/wsjtx/blob/967c85a6119110788b0df3782cf796485b2cee14/lib/fst4/get_crc24.f90). Read `Mn` as column triples in Fortran storage order, subtract one. Use the first k bits of each hex parity mask in print order. Zero CRC seed and final XOR for IDs 1,3–5. Require `CRC`. All five require `SYNC`, taken from separate alignment evidence.
- IDs 6–8 use `z=n/8` with four check-block rows and eight variable blocks. Cell `s` connects check `r*z+t` to variable `c*z+(t+s)%z`. Dot is empty, `a+b` inserts both shifts. Solve the last four blocks systematically once. The first parity rows must be `0E69166BEF4C0BC2`, `73F5E8390220CE5136ED68E9F39EB162` and the 256-bit row beginning `1D21794A22761FAE`. The [Blue Book](https://ccsds.org/Pubs/231x0b4e1.pdf#page=28) specifies 128 and 512. Source the 256 profile from the [Orange Book](https://ccsds.org/Pubs/231x1o1s.pdf#page=21). Frame randomization and CLTU tails are external.

```text
z=16
0+7   2    14    6     .   0  13  0
6     0+15 0     1     0   .  0   7
4     1    0+15  14    11  0  .   3
0     1    9     0+13  14  1  0   .
z=32
0+31  15   25    0     .   20 12  0
28    0+30 29    24    0   .  1   20
8     0    0+28  1     29  0  .   21
18    30   0     0+30  25  26 0   .
z=64
0+63  30   50    25    .   43 62  0
56    0+61 50    23    0   .  37  26
16    0    0+55  27    56  0  .   43
35    56   62    0+11  58  3  0   .
```

IDs 9–16 use [codec2 1.2.0](https://github.com/drowe67/codec2/tree/1.2.0/src). In order take row widths `3,3,5,4,12,12,12,9`. For `m=n-k` use `H_rows[t+j*m]`, ignoring zeros and subtracting one from nonzero entries. Append check variables `k+t` and, if `t>0`, `k+t-1`. Encode by running XOR accumulation. Verify the `HRA_56_56` codeword supported on `34,103,104,111`. IDs 9 and 10 are also the full FEC words for 700E and 700D respectively. The raw graphs have no implicit FEC-external CRC. For IDs 12–16 keep sparse tables in read-only storage. Never expand a large dense generator into the caller's arena. The largest check graph takes 25,474 signed byte edge messages and 8192 int16 totals. The largest variable degree is 54 in graph 15, so the absolute total is at most 6985 in the layered pass.

**FreeDV wire profiles.** Additional `graph` selectors 17–22 reuse these matrices through the same three exports. Use [codec2 mode assignments](https://github.com/drowe67/codec2/blob/1.2.0/src/ofdm_mode.c), [shortening and encoding](https://github.com/drowe67/codec2/blob/1.2.0/src/interldpc.c) and [CRC and bit packing](https://github.com/drowe67/codec2/blob/1.2.0/src/freedv_api.c). The modem handles pilot/UW acquisition and symbol interleaving. The API receives original chronological LDPC coordinates after deinterleaving. For smoke fixtures feed payload bytes `j mod 256` starting at `j=0`. Digest the packed transmitted bits with zero low padding as above. I checked every generator unit vector for the five distinct parents in this table and these six fixtures against codec2 1.2.0.

| ID and mode | Parent | User bits u | Sent systematic s | Fixed ones | Wire n | Fixture CRC | SHA-256 prefix |
|---|---:|---:|---:|---:|---:|---|---|
| 17 DATAC0 | 11 | 112 | 128 | 0 | 256 | `78cb` | `a1fc1b61b898197f` |
| 18 DATAC1 | 16 | 4080 | 4096 | 0 | 8192 | `20f9` | `715f23fc32198f1a` |
| 19 DATAC3 | 15 | 1008 | 1024 | 0 | 2048 | `67fc` | `a2b82b88ac17edf2` |
| 20 DATAC4 | 15 | 432 | 448 | 576 | 1472 | `58e1` | `10bf340d428c89eb` |
| 21 DATAC13 | 12 | 112 | 128 | 128 | 384 | `78cb` | `d29a79d78cc43d17` |
| 22 legacy 2020 | 13 | 312 | 312 | 84 | 420 | absent | `0dcbc538f997882b` |

For each DATAC mode append CRC-16 `1021`, seed `ffff`, no final XOR, high byte first. Require `CRC|SYNC` in addition to parity checks. For all six, append `k-s` one bits to the systematic field, generate all parent parity, then transmit the first s bits and all parity. The encoder reads `b(u)` bytes. The decoder consumes n LLRs and returns `b(u)` bytes. Freeze shortened variables to one during BP by supplying constant −127 extrinsics and overriding hard decisions there. Never count the artificial bits as received evidence. Score only sent coordinates with prior `2^-u`. Require exact parent syndrome, re-encoding and declared checks. Only ID 17 permits order 1 or 2 rescue, using parent 11 and filtering CRC. Other five profiles require order zero. The distinct 2020B unequal-protection mapping and neural speech mode are outside this profile set.

**Layered normalized min-sum.** Start edge messages at zero and variable totals at Q8 inputs divided by 32 with RNE, clamped to ±127. Visit checks in ascending order. Gather every extrinsic `x_i=total_i-old_i` from the old row first, clamp to ±127, sign zero positive. Find first and second magnitude minima **with multiplicity** and XOR all signs. Emit to each edge the sign excluding that edge times `floor(scale*min_other)`. Update totals in signed 16 bits using the unclipped difference `total_i-old_i+new_i`. A check sees one simultaneous row update, the next check sees the new totals. Parallelize lanes across frames or disjoint checks only. Verify bounds from maximum graph degree and compare to a widened scalar oracle at every layer.

Check full parity and outer checks after each completed iteration. Stop on the first valid candidate or the cap. If BP yields no valid candidate or its gate rejects and a separately budgeted rescue is enabled, order MRIP by final absolute totals. Use complete OSD-2, then optional order-3 triples among the 32 weakest pivot reliabilities (`4960` triples) in the same deterministic order. Keep full order three for TC128 and eBCH benchmark cells. Verify the union, retaining the BP candidate only once. The default FT8 rescue uses two decision looks, unfolded `k=91`, order 2 followed by that pruned third shell if configured. Never use posterior BP magnitudes to rescore the channel. Folding computes the 77-row generator by composing the CRC encoder with the 91-row matrix. Require a session restricted to standard type-1 messages, `i3=1` in the final three message bits, two valid standard callsign fields and a valid grid/report under the pinned WSJT-X pack/unpack round trip. Set `V_FOLDED`, `SYNTAX`, CRC residual rank zero. Use the same prior dimension 77 folded or unfolded. Treat the type-1 grammar as an additional acceptance filter, keeping the full 77-bit denominator for the signal model. Keep the general 77-bit profile unfolded. No full order four in v1.

### 3.7 M3 · `bobcat_vara_hf`

#### QRN robust transform

Supply `symbols=1..512`, `tones=1..256` with product at most 32768, `pilots=5..64` per symbol. Inputs are signed `int16_t` Q12 arrays, symbol-major, `symbols*pilots` independent real pilot residuals after known-symbol subtraction and `symbols*tones` real equalized data observations in units of unit BPSK amplitude. For QAM use separately normalized bit projections from the demapper and the reference-only calibrated model. Do not estimate noise from tentative data. `1<=floor_q24<=nominal_q24<=2^28` in normalized sample-squared units. Output one `uint32_t` Q24 variance per symbol and one `int16_t` Q8 LLR per tone.

For each symbol let `r` be the lower median of widened absolute pilot residual integers, `v0=nominal_q24`. Compute exactly

```math
v=\min(2^{32}-1,\max(v_{\rm floor},\mathrm{RNE}(2304885\,r^2/2^{20}))),
\qquad
a=4096+3\lfloor\sqrt v\rfloor .
```

The factor approximates inverse squared Gaussian median absolute deviation for **known zero-centered residuals**. If `4*v>81*v0` blank the whole symbol to zero LLR (4.5 times nominal standard deviation). Otherwise winsorize `y` to ±`a` and compute

```math
\ell=\mathrm{clip}_{[-4096,4096]}
\left(\mathrm{RNE}\left(\frac{2^{21}\,\mathrm{clip}_{[-a,a]}(y)\,1549082005}{2^{30}v}\right)\right).
```

Use widened unsigned magnitudes, integer square root and two-limb intermediates. Never negate a narrow minimum. Return `v` even on blanking. For fixed pilot samples the map is odd, nondecreasing and bounded by 16 bits of evidence **per observation**. Test a pilot burst separately from a single extreme data sample. The OFDM integration must propagate a per-tone gain change into the equalizer's normalization or split symbols by gain class. No overconfident reuse of a single variance in a spectral null.

#### Control and bulk bits

This is a proposed open profile `BHF1`. Fields concatenate MSB first. `k=128,256,512,1024,2048` gives lift index `i=0..4` in that order. `rate=q` is a starting level `0..4`. `session` and `sequence` are unsigned 16-bit values. Do not reuse a live tuple across senders or after wraparound. The caller owns the link epoch and replay window.

For the interoperable link fixture prepend 128 known BPSK reference symbols separately to **each** control and each data burst, outside the coded buffers. The packed reference bits are `f4cd460eabe509fe178d011c4b81926e` for control (including ACK/NAK) and `914a9dd9efd335183aaf9427f85e3404` for data. Generate by starting an octet at `ff` or `79` respectively, emitting the low bit and updating `s=(s>>1) xor ((s & 1)*0xb8)`. Map consecutive groups of 32 bits to increasing tone index, bit 0 positive. Zero-fill unused tones in the last group with **zero amplitude**, omit them from scoring. Supply sign-aligned observations as `rx.reference`. Keep timing search, QRN residuals and held-out references disjoint or condition the null law on the actual selection. Charge the references, residual pilots and unused tones in link airtime and energy. The laboratory FEC-only curves report their conditioning separately.

```text
H48 = version(2)=01, kind(2), session(16), sequence(16),
      lift_index(3), starting_rate(3), rv(3), repeat(3)
C64 = H48 || CRC16(H48)
U_k = H48(DATA,rv=0,repeat=0) || payload(k-80) || CRC32(all preceding bits)
```

Use CRC16 low taps `1021`, seed `ffff`, no final XOR. CRC32 uses low taps `1edc6f41`, all-one seed and final XOR, chronological MSB first, no reflection. Both append MSB first. `kind=DATA,NAK,ACK` is 0,1,2. Disallow 3. `control` selects `CONTROL_WAVA` (`1af,11d`, K=9) or `CONTROL_EBCH` (order 2 then full order 3 on insufficient evidence). Both produce 128 bits. Control encode accepts DATA/NAK only. Control decode returns the round after matching version, configured session, sequence, lift, rate, allowed kind, tuple ranges, `CRC|SESSION|SYNTAX|SYNC` and the common gate. Prior over control messages is uniform over the set of legal H48 values for the **preconfigured** tuple, with actual count `3*4*(5-q)`. In analytic mode enumerate this entire set for the posterior, including every rival missed by the proposal kernel. Erase when the proposed word is absent, tied or loses to the complete set. Bulk has `u=k-80`. Decoded ACK is a correlated protocol observation. The application still checks the open transaction and authenticated peer before retiring data.

#### Rate-compatible systematic QC-LDPC

Use `Z=k/8`, 8 systematic blocks, 24 parity blocks, 24 check-block rows, mother `(4k,k)`. A pair `(r,t)` with `r=0..23,t=0..Z-1` specifies one check. Set `p[-1,t]=0`. For group `floor(r/8)` choose systematic offsets `(0,1,3)`, `(0,2,5)` or `(0,3,7)` respectively. Given the row's shift triple below, compute

```math
p_{r,t}=p_{r-1,t}\oplus
\bigoplus_{j=0}^{2} u_{(r+d_j)\bmod8,\,(t+s_{r,j})\bmod Z}.
```

```text
 r    s0  s1  s2       r    s0  s1  s2       r    s0  s1  s2
 0   206 194 102       8   206  48 171      16   153 207  28
 1   204  88 135       9    11 145 250      17   165 167 192
 2   171 253  96      10    99 176 120      18    64 216 102
 3    12 111 152      11    72  80  59      19    97  27 104
 4   246 163  90      12   185 108 149      20    89  71 247
 5   132 126 161      13   216  26   6      21   174 168 100
 6    82 124 145      14    74 252  28      22   128 122 192
 7   125  27 146      15   226 111 217      23   155 237 172
```

These shifts define an original experimental family. The bidiagonal parity submatrix has identity diagonal and rank `3k`. For every Z, reject any pair of block rows with equal shift differences on two shared columns. As a second generation check, count simple six-cycles through three distinct block rows and three distinct block columns up to simultaneous cyclic shift. The counts in lift order are `18,8,2,1,0`. The first check excludes lifted four-cycles. For `p[7]` the `k` systematic unit vectors yield `k` distinct columns of weight three for every lift. These are testable construction properties, with no implied measured fading advantage.

Serialize parity stream `P` by rows `7,3,5,1,6,2,4,0,8,9,...,23` and increasing `t`. Define the cumulative **distinct** parity lengths `D=[ceil(k/7),ceil(k/3),k,2k,3k]`. Nominal levels are `7/8,3/4,1/2,1/3,1/4`. Use the actual rate `k/(k+D[level])` for one-shot performance and count all repeats for goodput.

| k | 7/8 | 3/4 | 1/2 | 1/3 | 1/4 |
|---:|---:|---:|---:|---:|---:|
| 128 | 19 | 43 | 128 | 256 | 384 |
| 256 | 37 | 86 | 256 | 512 | 768 |
| 512 | 74 | 171 | 512 | 1024 | 1536 |
| 1024 | 147 | 342 | 1024 | 2048 | 3072 |
| 2048 | 293 | 683 | 2048 | 4096 | 6144 |


#### HARQ state machine and ACK contract

1. `init` placement-constructs empty state in caller storage. Pin `k,rate,session,sequence,control`, context and generation. Every round descriptor repeats `session,sequence,k,rate` from a verified control. Compare all four before combining. The link must hand off the correct coded interval with the verified control. Reject cross-session, stale, replayed or missing control associations. `rv=0..4-q`, `repeat=0..3`. Start at `(0,0)`. Accept only `(rv,repeat+1)` or `(rv+1,0)` thereafter. A seen pair gives `DUPLICATE`, a gap or reversal `BAD_STATE`. Only DATA can carry coded inputs. Require fresh sequence or explicit reinitialization after success.
2. RV0 transmits `U_k` then `P[0:D[q]]`. RV `j>0` transmits the systematic quarter starting at `(j-1)*k/4` then `P[D[q+j-1]:D[q+j]]`. Intervals are half-open. A higher repeat retransmits the entire same RV. No padding except zero low bits in the API's last byte. The receiver assigns one LLR to each **real** transmitted bit. A framing layer may interleave these observations but must invert its permutation first.
3. `combine` is a separate transaction. On first success copy policy by value. Enforce the identical policy and input scale thereafter, with `looks>=4*(5-q)`. Store one int32 signed sum and visit count per mother coordinate, unobserved positions zero. At most eight visits per systematic bit, four per parity bit. Sum unclipped canonical contributions, quantize to BP range only on read. Preserve the evidence offset per observation in the state header. For `x_i` in Q8, the mismatch cost in Q8 for candidate bit `b` is $`(\sum_i \lvert x_i\rvert-(1-2b)\sum_i x_i)/2`$. A single global sum of absolute values suffices. Accumulate the channel normalizer and **independent** reference terms once per reception. Use `MODEL_REFERENCE` with a separately certified cell when data signs are correlated. Never count a duplicated pilot twice. Validate counters, arithmetic, shape and entire transition in scratch before any storage write. A later failed decode leaves the successfully combined state intact.
4. `decode` is read-only. Use 25 normalized 7/8 sweeps on the smallest of the first 8, 16 or 24 check-block rows covering the current parity prefix. Insert neutral observations for punctures. At initialization and after each sweep, test hard systematic bytes against H48 and CRC32. Re-encode every passing candidate, extend through the full mother, require `SYNDROME|CRC|SESSION|SYNTAX|SYNC`, deduplicate and score **all received samples**. A converged parity vector with the wrong header fails. A valid systematic reconstruction may recover even if BP's tentative parity disagrees. When `k=128` and this decision fails, run one separately budgeted OSD-2 pass on the 256-bit systematic-plus-first-128-parity generator, treating missing coordinates as erasures and rescoring all rounds. Require `looks>=8*(5-q)` at this lift. Higher lifts use BP only. Deliver only the `k-80` payload bits. No state mutation during decode.
5. Require `fa_bits>=24` and `odds_bits>=20` on data, ACK and control decisions, with a held-out confidence certificate or a valid analytic bound. Control decoding uses at least two looks when a second search is tested. `ack` reruns the same verified data decision, then compares **every recovered payload byte** to an exact, independent, trusted reference for this session and sequence. Only on equality may it write the 128-bit ACK for the most recent tuple. Reject absent, mismatched or untrusted association without an ACK. No automatic ACK from a CRC match, no public bypass through `control_encode`, no NAK-to-ACK reinterpretation.
6. **Scope of zero false ACKs.** With a truthful independent reference and correct transaction binding, a wrong payload cannot pass that final equality. This is the deterministic safety theorem. Without such a reference the FEC layer delivers at most verified data, and ACK issuance stays disabled. In deployment obtain independent integrity confirmation from the enclosing protocol. A finite CRC, posterior or zero observed errors cannot prove unconditional absence of a forged or wrong ACK, or the authenticity of a received control. Require zero false ACKs in the independent suite in addition to the statistical bounds.

For `session=1234`, `sequence=5678` in hex, `k=128,q=0`, zero six-byte payload, first DATA control before FEC is `412345678000107c`, its WAVA encoding `96ab03705c47e023e075c00003bdbd47`. RV0 has 147 bits packed as `412345678000000000000000e224644af02480`. RV1 has 56 bits `412345678f0815`. The ACK for `rv=1,repeat=0` is `612345678008a47c`, encoded as `985d2f705c47e023e075c0ef836f02f7`. SHA-256 of `U_k` followed by **all** serialized `P` for the five lifts, using the matching zero payload lengths, begins respectively `78f7afbed9d5ca6a, c60a479a160db404, c4309790faf89e2a, bb541dabce2460bd` and `64ea88f2241c2014`.


### 3.8 M3 · gated wireless adapters

All three adapters own the final gate. Inner kernels emit private proposals only. Every outer adapter budget includes the hypotheses it tries. Reference acquisition, CRC and packet format checks apply even when the first path is clean.

**ADS-B experimental.** Build the decoder but default-disable it. Require `BOBCAT_EXPERIMENTAL_ADSB` in both context and `p.flags` or return `EXPERIMENTAL_OPT_IN_REQUIRED` before signal processing. Set `V_EXPERIMENTAL`. Accept only 112-bit plain-parity DF17 and DF18 with CF=0 in the initial ICAO profile. Return the full 14-byte observation corrected only after `CRC|SYNTAX|SYNC` and, on two or more changed bits, `TRACK`. The profile is for offline evaluation and carries no flight-safety or identity assurance.

- Use the MSB-first `0x1fff409` generator, zero seed and no XOR. The first transmitted bit is coefficient 111. The unconstrained linear code is `[112,88,6]`. Use uniform over the two disjoint format sets with 83 and 80 free bits respectively by assigning equal mass **per legal word**, `M=2^83+2^80`. Do not give the ICAO cache credit as extra evidence. `known_address` is a zero-extended 24-bit address or `NO_INDEX`, `track_confirmed` may be true only for a pre-existing independent match. Test the address at air bits 8..31. Exclude parity overlays.
- For coherent unit PPM, samples `a,b` denote the early and late half pulses. Early encodes **one**. Feed the sign-correct log ratio $`(b-a)/(\sigma^2\ln 2)`$ in `rx.data`, and 112 signed `int16_t` normalized sums `a+b` Q12 in `sums_q12`. Require at least 96 sums in `[2048,6144]` outside any declared burst, plus the aligned 16-half-slot preamble `1010000101000000` as held-out reference or stronger independent, calibrated acquisition. Do not add sum likelihood without a joint model. For magnitude-only reception supply calibrated noncoherent LLRs and independent reference evidence.
- `burst_bits=0` requires `burst_start=NO_INDEX`. Take 14 least reliable bit columns, breaking ties by air index. For a declared contiguous collision, use exactly that interval of 1–16 bits in range, erase its LLRs and preserve the remaining 8 or more binary checks. Solve `H_W*x=H_outside*y` by elimination using `h_i=x^(111-i) mod g`. If inconsistent or nullity above six, erase. Enumerate the affine solution basis only, at most 64 words, and limit nonburst changes to four. No reliability-ranked raw CRC guesses. Require `fa_bits>=24` and `odds_bits>=10`, independent track for multiple changes, no retries with widened windows under the same look. The full 24-column solve is prohibited. `A6=224` and the ambiguity proof in section 6 are mandatory. Keep opt-in even after the trial gate.

**BLE Coded PHY.** Scope is the two FEC blocks after preamble, excluding optional CTE. `spreading=2,8`, `pdu_bits=16..2056` in multiples of eight, `channel=0..39`, `crc_init<2^24` and `list=1,8,16,32`. The adapter takes and returns PDU octets in **normal octet order**, serializing each octet LSB first internally. Chips follow the common chronological packed convention. The Access Address is numerical, sent bit 0 first. Require the configured address, CI, `PDU[1]=pdu_bits/8-2`, both terminal states, `CRC|SYNTAX|SYNC` and a verified candidate.

1. Start each block at zero. Block 1 is 32-bit AA, CI bits `00` for S=8 or `10` in transmission order for S=2, then `000` TERM1. Always encode `0f,0d`, then map zero to `0011` and one to `1100`. This gives 296 chips. Decode unrestricted terminated block 1 and compare the recovered AA and CI, never force the expected address during search and then report a match.
2. For block 2, run `0x00065b` feedback over the chronological PDU starting from `crc_init` (`555555` for ordinary advertising), append bits 23..0, whiten PDU and CRC only. Start `w=0x40+channel`. XOR `w & 1` into each successive bit then set `w=(w>>1) xor ((w & 1)*0x44)`. Append `000` TERM2. Encode with the same trellis and use identity mapping for S=2, four-chip mapping for S=8. Total `rx.data.count = 296+spreading*(pdu_bits+27)`. Re-encode and score a legal candidate in **original chip coordinates** with `u=pdu_bits`.
3. Accumulate `L0+L1-L2-L3` in int32 for four-chip proposals. Undo whitening after traceback, check CRC and release the PDU only. Expand on CRC failure through 1,8,16,32 up to cap. Include skipped paths in the omitted bound. Calibrate separately by length and S. Regression fixture for channel 38 and seed `555555` uses PDU octets `42 09 a6 a5 a4 a3 a2 c1 01 02 03`. Packed chronological CRC is `b52dd7` and whitened PDU+CRC is `293347a1bfbec27258e535f7f3a5`. With address `8e89bed6` the two blocks total 526 chips for S=2 and 1216 for S=8. SHA-256 of the combined MSB-packed chips begins `75167b6249ed4674` and `5b29239314e3089a` respectively. Match the [Bluetooth link-layer rules](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-61/out/en/low-energy-controller/link-layer-specification.html) and [sample vectors](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-61/out/en/low-energy-controller/sample-data.html).

**RFID Gen2.** Use [GS1 Gen2 v3 Tables 6-11 and 6-12](https://ref.gs1.org/standards/gen2/3.0.0/#page=48). Require `CRC|SYNTAX|SYNC`. EPC uses `line.data_bits=128`, 256 half-symbol observations, known preamble state, `list<=16`. PC is 16 bits with high five bits `00110` for six EPC words, XI zero (bit 9 of the numeric PC), no XPC. Append 96-bit EPC and complemented CRC-16 `1021`, seed `ffff`, raw residue `1d0f` over all 128 bits. Return 14 bytes PC+EPC. The fixed six PC bits leave `u=106`. Score candidates in the original FM0/Miller template, including the CRC. Never merge independent tag identities or treat RN16 as an identity, check or CRC-bearing packet. For reader Query require a zeroed unused `line` struct, 22 already PIE-demodulated LLRs, first four command bits `1000`, 17 data bits plus CRC-5 taps `09`, seed `09`, raw residue zero. Slice once, verify the word and evidence and return 17 packed bits. The Query codebook has 13 free bits before optional syntax filters. No CRC-5 repair or list. Budget every read. Combining correlated repetitions does not multiply the CRC strength. The 17-bit Query `800000` with zero low padding gives packed 22-bit `800040`. PC `3000` and EPC bytes `00..0b` give CRC `ff27`. Starting with `last_level=last_bit=0`, SHA-256 of the 256 packed half levels starts `9973782c9a172e57` for FM0 and `db312163ae7374d7` for Miller after removing the subcarrier.


## 4. Build, ownership and integration

### 4.1 Exact source manifest

Brace expansion denotes one file per value, not a source glob. The module set `m` in order is `verify,rs1b,qr_header,golay_short,viterbi_wava,mlse,osd,ldpc_hf,vara_hf,adsb,ble,rfid`. The tier set `i` is `scalar,ssse3,avx2,avx2_gfni,avx512,avx512_gfni,neon_v80`. Each `m` is a physical directory. The owner of an interface supplies a deterministic scalar oracle before the first dependent integration. No engineer edits a second owner's registration file.

```text
AGENTS.md  CMakeLists.txt  LICENSE  README.md  BENCHMARKS.md
math.md  math_details.md  code_math.md  .gitignore
.github/workflows/{build,review,release}.yml
cmake/{BobcatISA.cmake,BobcatTests.cmake,BobcatConfig.cmake.in}
include/bobcat/bobcat.h
abi/{exports.txt,layout.json}
src/bobcat.map
src/core/{api,dispatch,commit}.cpp
src/core/{arena,checked,dispatch,commit,bitspan,metrics,private}.hpp
src/core/deferred/{m}.cpp
src/kernels/table.hpp
src/kernels/bobcat_kernels_{i}.cpp
src/{m}/{api.cpp,internal.hpp,slots.inc}
src/{m}/kernels/{i}.inl
src/rs1b/{bm,forney,batch,chase}.cpp
src/golay_short/{turyn,syndrome}.cpp
src/viterbi_wava/{trace,list,wava,ccsds}.cpp
src/osd/{mrip,enumerate}.cpp
src/ldpc_hf/{bp,graphs,crc}.cpp
src/vara_hf/{qc,qrn,control,harq}.cpp
src/verify/{posterior,calibration}.cpp
src/generated/{gf8,short_codes,graphs,logadd,cell_bounds,hf_shifts}.inc
data/{profiles.json,graphs.lock,calibration.json,oracles.lock}
tools/{gen_gf8,gen_short_codes,gen_graphs,gen_logadd,gen_cells,gen_hf_shifts}.py
compat/{correct,fec}/{CMakeLists.txt,shim.cpp,exports.map,test_client.c}
compat/correct/include/correct.h  compat/fec/include/fec.h
tests/{test_c99_abi.c,test_layout.cpp,test_dispatch.cpp,test_guard.cpp}
tests/{test_adversarial.cpp,test_cross_isa.cpp,test_alloc.cpp,test_threads.cpp}
tests/{m}/{reference.cpp,kat.cpp,differential.cpp,noise.cpp,fuzz.cpp}
tests/vectors/{m}/{manifest.json,wire.bin}
examples/{barcode,m17,ft8,hf_link,receiver}.c
bench/{CMakeLists.txt,grid.json,floors.json,competitors.lock}
bench/common/{pin,timing,csv,channel}.hpp
bench/adapters/{bobcat,zxing,quirc,correct,fec,m17,ft8,codec2,wsjtx}.cpp
bench/scripts/{run_pinned,run_channels,plot_benchmarks}.py
results/{latency,quality,alarms,golden}.csv  results/provenance.json
docs/charts/{latency,batch,snr,harq,integrity}.png
docs/math/{verify,gf8,rs,short,trellis,osd,ldpc,hf,wireless}.md
scripts/{audit_isa,verify_perf_gates,verify_patent_clean,verify_github_math}.py
scripts/{audit_proofs,verify_bindings,verify_live_html,pre_push}.py
scripts/{patent_policy,anchor,reachability}.json
scripts/tests/{audit,perf,patent,math,proofs}.py
proofs/bobcat_bounds/    (section 6 manifest)
bindings/                (section 4.4 manifest)
```

The three support files under `cmake/` are `cmake/BobcatISA.cmake`, `cmake/BobcatTests.cmake` and `cmake/BobcatConfig.cmake.in`. The generated includes are deterministic source artifacts. Release builds require their lock hashes, never network access. Each active `api.cpp` owns the C symbols assigned by `2.1`. Exceptions are the seven core functions in `src/core/api.cpp` and the two optical header functions in `qr_header`. `src/core/deferred/{m}.cpp` provides the exact same signatures only for unreleased groups, returning `UNSUPPORTED_PROFILE` without touching outputs. The build selects exactly one owner per signature. Do not create deferred slots in the kernel table. M3 and M4 require zero linked stubs. Only M4 artifacts may be packaged.

### 4.2 CMake and dispatch

Use CMake 3.22, `project(bobcat VERSION 1.0.0 LANGUAGES C CXX)`, strict required C99 and C++20, no extensions, PIC ON, IPO and unity OFF, compile commands ON. Defaults `BOBCAT_BUILD_SHARED=ON`, `BOBCAT_BUILD_TESTS=ON`, `BOBCAT_WARNINGS_AS_ERRORS=ON`, `BOBCAT_BUILD_BENCH=OFF`, `BOBCAT_BUILD_COMPAT=OFF`, `BOBCAT_ENABLE_PGO=OFF` and `BOBCAT_TEST_HOOKS=OFF`. Compile one baseline `bobcat_core_obj` and one `OBJECT` library `bobcat_k_<i>` per architecture-legal aggregator. Baseline compiles **all** production .cpp except named SIMD aggregators. Static and shared consume the identical PIC objects on ELF. No attributes that introduce hidden target clones. On Windows compile the shared objects with `BOBCAT_BUILDING BOBCAT_DLL` and the static set with `BOBCAT_STATIC`.

Common GNU/Clang C++ flags are `-Wall -Wextra -Wpedantic -Werror -Wvla -fno-exceptions -fno-rtti -fno-lto -fvisibility=hidden -fvisibility-inlines-hidden -fstack-usage`. Apply `-fno-lto` on links too. Use `-march=x86-64` before x86 tier flags, followed by `-mno-aes -mno-pclmul -mno-vaes -mno-vpclmulqdq -mno-bmi -mno-bmi2 -mno-lzcnt -mno-popcnt -mno-movbe -mno-adx` on **all** x86 tiers. No global flags enabling optional extensions. Table rows are the complete additional flags.

| Object or suffix | GNU / Clang ISA flags |
|---|---|
| x86 core, scalar, compatibility wrappers | `-mno-mmx -mno-sse -mno-sse2 -mno-ssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c` |
| `ssse3` | `-mssse3 -mno-sse4.1 -mno-sse4.2 -mno-avx -mno-avx2 -mno-avx512f -mno-gfni` |
| `avx2` | `-mavx2 -mno-avx512f -mno-gfni -mno-fma -mno-f16c` |
| `avx2_gfni` | `-mavx2 -mgfni -mno-avx512f -mno-fma -mno-f16c` |
| `avx512` | `-mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mno-gfni` |
| `avx512_gfni` | `-mavx512f -mavx512bw -mavx512vl -mno-avx512dq -mgfni` |
| AArch64 core, scalar, compatibility wrappers | `-march=armv8-a+nosimd+nocrypto -mgeneral-regs-only -mno-outline-atomics` |
| `neon_v80` | `-march=armv8-a+simd+nocrypto -mno-outline-atomics` |

Append the common x86 disables last so AVX2 does not implicitly re-enable POPCNT. Clang can disable AVX-512 when `-mno-fma -mno-f16c` are appended to its AVX-512 flags. Require the intended feature macros in compile probes and ban floating instructions in disassembly. No DQ, CD, VBMI, VNNI or BITALG dependency. Gate SSSE3 on CPUID.1 ECX 9 plus predecessor SSE features. AVX2 additionally needs SSE4.1/4.2, AVX and OSXSAVE, XCR0 mask `0x6` and leaf 7.0 EBX 5. Only execute XGETBV after OSXSAVE. AVX-512 adds EBX bits 16,30,31 and XCR0 mask `0xe6`. GFNI adds leaf 7.0 ECX 8. Check maximum available leaf first. AArch64 Linux requires `AT_HWCAP & HWCAP_ASIMD`. An unknown OS capability falls back to Scalar. Other architectures build Scalar only with an independently approved general-register audit before release.

Define `BOBCAT_HAS_KERNEL_<UPPER_SUFFIX>=1` only for linked tier objects. Each aggregator includes active modules' tier bodies in a unique internal namespace. `slots.inc` lists typed function pointers, in this order by module.

```text
verify        normalize_llr, score_terms
rs1b          rs_encode, rs_syndromes, rs_bm, rs_chien_forney, rs_chase64
qr_header     qr_score
golay_short   turyn_ml, syndrome_acs
viterbi_wava  conv_acs, circular_acs
mlse          line_acs
osd           row_xor, tep_score
ldpc_hf       check_row
vara_hf       combine_llr, qrn_clip
adsb          ppm_filter
ble           chip_combine
rfid          line_score
```

Freeze all slot signatures at M0. Each M0–M2 build instantiates the exact active prefix only. The final 21-pointer `KernelTable` is immutable, has no optional nulls, and is reached through `resolve(ctx.active_isa)`. Each module's generic oracle and SIMD leaves share the same value-level contract. A reused lower-tier primitive must be explicit in reachability metadata and tested on a host satisfying its prerequisites. Do not market a forwarding wrapper as an acceleration. Core calls SIMD through POD scalars and pointers only.

Use `bobcat` STATIC, output `libbobcat_static.a`, alias `bobcat::bobcat` with PUBLIC `BOBCAT_STATIC`. Build `bobcat_shared` SHARED, alias `bobcat::bobcat_shared`, `OUTPUT_NAME bobcat VERSION 1.0.0 SOVERSION 1`, hidden by default. On Linux pass `LINKER:--version-script=<absolute-src>/bobcat.map`, `LINKER:--no-undefined-version` and `LINKER:-z,defs` and register `LINK_DEPENDS`. Install both includes and target exports with `GNUInstallDirs`. Set link language C++ for the libraries and actually link C99 consumers against both. Repeat the same metadata and auditing for packaged shared objects.



#### Zero-spill SIMD micro-kernel register budgets and freestanding TU hygiene

Every SIMD leaf in `bobcat_k_<i>` is explicitly register-allocated below architectural vector limits (`32` `%zmm` + `k1..k7` on `AVX512`/`AVX512_GFNI`, `16` `%ymm` on `AVX2`/`AVX2_GFNI`, `16` `%xmm` on `SSSE3`, and `32` `128`-bit `v0..v31` `Q`-registers on `ARMv8.0-A NEON`) so hot inner loops emit **zero stack vector spills or fills** under both GCC and Clang at `-O2` and `-O3`:

| Module & Kernel Slots | Peak Live Vector Registers (`AVX-512` / `AVX2` / `NEON`) | Zero-Spill Microarchitectural Strategy |
|---|---|---|
| `verify`: `normalize_llr`, `score_terms` | `10/32` ZMM · `10/16` YMM · `12/32` Q | Widened symmetric ingest clamp (`-128 -> -127`, `-32768 -> -32767`), integer RNE `llr_scale_q16` multiply, Q8 discrepancy dot-product and outward Q16 `logadd` lookup (`0` `libm`, `0` float ops). |
| `rs1b`: `rs_encode`, `rs_syndromes`, `rs_bm`, `rs_chien_forney`, `rs_chase64` | `7..20/32` ZMM · `14/16` YMM · `22/32` Q | 1-op `VGF2P8AFFINEQB` ingress/egress (`3`-reg low/high nibble `pshufb`/`tbl` on GFNI-free tiers). Single-word `r <= 32` `riBM` keeps all `49` active bytes in `1` ZMM (`7/32` ZMMs + `2` opmasks, `0` memory touches; `2..4`-ZMM stripes `<= 14/32` ZMMs for `r > 32`). `64`-lane batch and `64`-lane single-word `RS_GMD_CHASE` pin the `49 x 64 B` (`3.1 KiB`) recurrence slab in L1D scratch and stream **unrolled `8`-coeff (`AVX-512`), `4`-coeff (`AVX2`), or `6`-coeff (`NEON`) register tiles** alongside `4` invariant control vectors (`gamma`, `delta_r`, `k_vec`, `swap_mask`), eliminating the `> 30`-ZMM spill cliff of monolithic unrolling. |
| `qr_header` & `golay_short`: `qr_score`, `turyn_ml`, `syndrome_acs` | `14/32` ZMM · `13/16` YMM · `24/32` Q | `turyn_ml` permutes the `24` M17 coordinates into `(A0, A1, A2)`, runs eight signed `8`-point Walsh transforms per block in registers and evaluates `512` complement-quotient triples (`19.9 ns` target, `0` branches, `0` spills). `syndrome_acs` streams pre-ordered section shuffles (`POCSAG32` `14,972` edges, `BT15` `220` edges, `TC63` `16` cosets) in `<= 12` vector registers. |
| `viterbi_wava` & `mlse`: `conv_acs`, `circular_acs`, `line_acs` | `22..24/32` ZMM · `12/16` YMM · `20/32` Q | `K=4/5` fits `8/16` states in a single vector register (`<= 8` live regs, widening before spread overflow). `K=9` (`256`-state) `4`-pass `WAVA` (`4.16 µs` target) uses all-in-register `zmm0..zmm7` (`16`-bit bounded) or `2`-half `128`-state L1D ping-pong tiles (`32`-bit normalized metrics) with `k1..k4` survivor opmask writes on `AVX-512`, and `128`-state L1D ping-pong tiles on `AVX2` (`12/16` YMMs) and `NEON` (`20/32` Q-regs). |
| `osd` & `ldpc_hf`: `row_xor`, `tep_score`, `check_row` | `18/32` ZMM · `14/16` YMM · `20/32` Q | `check_row` holds `(min1, min2, min1_idx, sign_xor)` plus `4` streaming extrinsics and the per-graph `7/8` or `3/4` shift-subtract constant (`9` live regs). `tep_score` evaluates `16/32/64` reflected-Gray proposals in lockstep via `4`-bit nibble `pshufb`/`tbl` parity-discrepancy tables (`0` gathers, `0` `VPOPCNTDQ`/`BITALG` instructions, preserving strict `AVX512F+BW+VL` portability). |
| `vara_hf` & wireless: `combine_llr`, `qrn_clip`, `ppm_filter`, `chip_combine`, `line_score` | `10/32` ZMM · `10/16` YMM · `12/32` Q | Widened integer median/winsorize `qrn_clip`, checked `int32` HARQ accumulation, PPM sum/diff checks and `S=8` `4`-chip combining with `0` floating-point instructions and `0` spills. |

**Freestanding C++20 TU Portability Rule.** Production `src/` headers and kernel TUs restrict standard includes to freestanding C headers (`<stdint.h>`, `<stddef.h>`, `<stdbool.h>`, `<limits.h>`), ISA intrinsic headers (`<immintrin.h>`, `<arm_neon.h>`) and compiler builtins (`__builtin_memcpy`, `__builtin_memset`, `__builtin_memcmp`, `__atomic_load_n`, `__atomic_store_n`), guarding `<sys/auxv.h>` in `src/core/dispatch.cpp` behind `#if defined(__linux__) && defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)`. This guarantees clean cross-compilation of `ARMv8.0-A` baseline and NEON `.o` artifacts via `clang++ --target=aarch64-linux-gnu -ffreestanding` on x86-64 CI hosts without host-header leakage, while compiling identically on native hosted `aarch64-linux-gnu` toolchains.

### 4.3 Parallel lanes and dependency DAG

```mermaid
flowchart TD
    A["M0 ABI, arena, dispatch and verifier"] --> R["M1 cyclic RS and optical headers"]
    A --> G["M1 Golay and short trellises"]
    A --> V["M2 Viterbi, WAVA and MLSE"]
    A --> O["M2 MRIP and binary OSD"]
    A --> D["M3 LDPC graph and BP"]
    A --> H["M3 HF control, QRN and HARQ"]
    A --> W["M3 wireless adapters"]
    R --> C["M2 concatenated CCSDS"]
    V --> C
    R --> I["M2 QR and IL2P images"]
    O --> I
    O --> F["M3 BP and OSD rescue"]
    D --> F
    V --> H
    O --> H
    D --> H
    V --> W
    O --> W
    R --> M1["M1 gate"]
    G --> M1
    M1 --> M2["M2 gate"]
    I --> M2
    C --> M2
    M2 --> M3["M3 gate"]
    F --> M3
    H --> M3
    W --> M3
    A --> P["Lean statements and bindings"]
    P --> Z["M4 release review"]
    M3 --> Z
```

Freeze the C interface, checked spans, internal cost units, slot signatures, proposal/commit boundary and vector schema at M0. M1–M3 lanes can then develop on fixture adapters. Dependency arrows gate integration. Only the ordered M0 → M1 → M2 → M3 → M4 sequence can authorize a release. Never ship a fixture or include a substitute in a release number.

| Sole writer | Owned paths | Hand-off |
|---|---|---|
| Integrator | root build, `cmake`, `include`, `src/core`, `src/kernels`, `src/bobcat.map`, CI, root `AGENTS.md, README.md, BENCHMARKS.md, LICENSE, .gitignore` | M0 header, immutable table layout, version nodes, active module manifest and link switches |
| Acceptance | `verify`, generators `logadd,cells`, `logadd,cell_bounds` includes | Verified ticket constructor, deterministic scoring oracle, fixed calibration record consumer |
| Optical | `rs1b,qr_header`, `compat`, `gf8` generator/include, `barcode.c` | Unit images, shortened-word fixtures, RS proposal builder |
| Voice | `golay_short`, short generator/include, `m17.c` | Turyn and syndrome differential suites |
| Trellis | `viterbi_wava,mlse` | Convolution and line-code private paths with absolute re-encoder |
| Binary | `osd` | MRIP, restricted affine elimination and original-coordinate scoring |
| HF graphs | `ldpc_hf`, graphs generator/include, `ft8.c` | CSR graph, layered update and candidate list |
| Link | `vara_hf`, HF shifts generator/include, `hf_link.c` | Versioned control, checked combining, ACK witness fixtures |
| Adapters | `adsb,ble,rfid`, `receiver.c` | Legal packet filters and adversarial vectors |
| QA | `abi`, `data`, `bench`, `results`, `scripts`, top-level test files, `tests/vectors`, `docs/charts`, governance anchor | Independent oracle, signed grid, locks and review record |
| Proof | `proofs/bobcat_bounds`, `docs/math`, root three math files | Statements first, then proofs, theorem inventory and audited axiom closure |
| Bindings | `bindings` split by language, coordinator owns `bindings/README.md` | Native parity and packaging reports |

An assigned module name means precisely `src/{m}/` and `tests/{m}/`. Each named generator owns the corresponding `tools/gen_*.py` and `src/generated/*.inc`. QA imports proposed vectors into its own binary fixtures. QA approves `AGENTS.md`, which only the integrator writes under the anchor rule. Use no shared append-only registry. Handoffs exchange versioned fixtures by digest.

### 4.4 Bindings

```text
bindings/README.md
bindings/rust/Cargo.toml
bindings/rust/bobcat-sys/{Cargo.toml,build.rs,src/lib.rs}
bindings/rust/bobcat/{Cargo.toml,src/lib.rs,tests/integration.rs,tests/zero_alloc.rs,examples/demo.rs}
bindings/go/{go.mod,build_native.sh,bobcat.go,bobcat_test.go,bobcat_internal_test.go,cmd/demo/main.go}
bindings/python/{pyproject.toml,setup.py,build_native.py,demo.py}
bindings/python/bobcat/{__init__.py,_ffi.py,codec.py}
bindings/python/tests/test_bobcat.py
```

Use the same CMake object graph everywhere. Reject aggregate host flags from Cargo, cgo and setuptools. Query `bobcat_abi_version` and assert layout before the first call. Generate and diff exact raw declarations for all 50 functions, including constness, sizes and error widths. The safe layer must expose every operation, preserve opt-in and gate semantics, and distinguish rejected, uncorrectable and invalid input. Require disjoint writable buffers and test sentinels on every failure. One arena per concurrent call. No copies or allocations proportional to the message in the wrapper hot path.

- Rust uses a dependency-free workspace. `bobcat-sys/build.rs` invokes CMake, links the static library and exports `repr(C)` records with four-byte discriminants. The safe crate borrows slices, owns an aligned allocation or borrows an aligned subslice of `len+63` bytes, ties state to its storage and requires exclusive mutable workspace. No safe raw accepted-bit injection. Mark immutable context shareable only after the race tests. Use `cargo clippy --all-targets -- -D warnings`, `cargo test --release` and `cargo run --release --example demo`.
- Go uses cgo with `build_native.sh` and a native aligned allocation at construction, explicit `Close` and a checked closed state. Pass eligible flat slices for a synchronous call with `runtime.KeepAlive`. Construct nested pointer records in C or pin every Go object for that call, retain no Go pointers in native state. Run `go vet ./...`, `go test -race -v ./...`, `GOEXPERIMENT=cgocheck2 go test -v ./...` and `go run ./cmd/demo`.
- Python uses a setuptools-built private shared library loaded by `ctypes` with hidden internals and the same ELF map. Pin contiguous buffers via the buffer protocol for the call lifetime, including readonly input buffers. Require writable C-contiguous destination and arena views, reject negative strides, wrong dtype, misalignment or implicit conversion. Hold strong references through calls, serialize shared workspace access when the GIL is released and expose context-managed state. Run `python3 setup.py build_ext --inplace`, `python3 -B -m pytest -q` and `python3 -B demo.py` from the package. Audit the packaged ELF independently. Runtime object bookkeeping is measured separately from the no-allocation native guarantee.


## 5. Milestones and numerical release gates

### 5.1 Definition of done

All rows below are **proposed hard pass criteria**. A row marked K is an isolated algorithm benchmark and A includes the checked public API. Each K has an A companion. The experiments in the research files include a **9985WX** prototype, simulations and cycle models. In particular 19.9 ns and 4.16 µs are targets. Only new pinned **9980X** and physical ARM runs can close these gates. A red target is a hold, never a retrospective reclassification.

| Exit | Required integration and review | Active C functions / slots | New golden cases | Minimum closed public Lean theorems |
|---|---|---:|---:|---:|
| M0 | Scaffold, anchor, ABI, calibration and verification, allocation traps, synthetic null suite, CI, all four scripts, Lean project, frozen statement inventory and fail-closed checks | 11 / 2 | 70,656 | 4 |
| M1 | All RS fields, shortening, B=1,64,general, optical header ML, GMD+Chase, glare solve, both shims, M17, POCSAG, BT, TC and short DMR/P25 | 21 / 10 | 263,568 | 20 |
| M2 | K=4/5/7, K=9 WAVA, serial lists, CCSDS concatenation, FM0/Miller, MRIP, OSD, QR-H and IL2P | 30 / 15 | 91,136 | 32 |
| M3 | 16 named graphs plus 6 FreeDV wire profiles, BP+OSD, QRN, both control codes, all QC lifts, IR and Chase state, guarded ACK and all three wireless adapters | 50 / 21 | 164,864 | 48 |
| M4 | No stubs, all proofs, bindings, full compiler/host grid, published CSV and charts, math 0/0/0, independent #613 review and packaging | 50 / 21 | replay 590,224 per binding | 64 |

All five milestones link **50** function symbols. The active count excludes only explicitly deferred groups. Exit requires the cumulative K, A, relative speed, quality, alarm, wire, parity and audit grids through that milestone. M0 has no external codec contest. Compare its quantizer and likelihood gates to independent integer and high-precision oracles. M4 repeats every earlier gate on the release build. There is no placeholder baseline or synthetic timing waiver.

### 5.2 Pinned speed matrix

All entries are **maximum median microseconds per single 1T job** on Zen 5 9980X (best legal Auto), Raspberry Pi 5 NEON at 2.4 GHz and Raspberry Pi 4 NEON at 1.5 GHz, in that order. `/` separates machines. The B64 column uses **total** microseconds for 64 independent nonidentical jobs. `x64` specifies exactly 64 times each preceding limit, using a 64-job hot loop of the API if it has no batch entry point. Intraword search width is never throughput batching. The RS B64 API includes both transposes. Run each cell on nonzero data. Use maximum-radius hard errors, no early stop in K full-search cells, and every required public validation step in A. A soft acceptance cell uses a certified profile and nonempty held-out evidence, late proposals where applicable. Reject-only paths have their own rows and cannot substitute for success.

| Exit | Timed operation | 1T one job | B64 |
|---|---|---|---|
| M0 | A quantize 128 Q12 → Q8 | 0.80 / 3.2 / 5.2 | x64 |
| M0 | A verify 2 candidates, complete | 0.30 / 1.2 / 2.0 | x64 |
| M0 | A verify 64 candidates, finite tail | 2.0 / 8 / 13 | x64 |
| M1 | A hard QR 26/19 | 0.065 / 0.50 / 0.80 | 0.35 / 8 / 13 |
| M1 | A hard QR 44/28 | 0.100 / 0.90 / 1.45 | 1.00 / 18 / 29 |
| M1 | A hard QR 49/31 and 86/68, each | 0.150 / 1.5 / 2.4 | 1.80 / 30 / 48 |
| M1 | A hard ECC 200 60/36 | 0.130 / 1.6 / 2.6 | 2.20 / 36 / 58 |
| M1 | A hard ECC 200 98/62 | 0.200 / 2.8 / 4.5 | 3.80 / 72 / 116 |
| M1 | A hard ECC 200 243/175 | 0.440 / 8 / 13 | 13 / 260 / 420 |
| M1 | A hard libcimbar 155/125 (0-err clean; t=15 max-radius 0.475 B1, 6.21 B64 = 0.097/job @ 5.03 GHz) | 0.200 (0.475 t=15) / 3.2 / 5.2 | 3.20 (6.21 t=15) / 80 / 128 |
| M1 | A hard dual CCSDS 255/223 | 0.230 / 5.0 / 8.0 | 7.5 / 150 / 240 |
| M1 | A encode 155/125 | 0.25 / 3 / 5 | 3.2 / 72 / 116 |
| M1 | K RS 64 proposals 44/28, 155/125, 255/223 respectively | 1.40 / 25 / 40, 3.93 / 65 / 104, 10.81 / 155 / 248 | x64 |
| M1 | A verified RS same three profiles (64-hyp 44/28 max 4.20, 155/125 max 7.20 @ 5.03 GHz) | 4.20 / 40 / 64, 7.20 / 90 / 144, 15 / 210 / 336 | x64 |
| M1 | A 155/125 glare solve 160 erasures | 40 / 300 / 480 | x64 |
| M1 | A QR format or version, two copies | 1.5 / 8 / 13 | x64 |
| M1 | K Turyn, 8-bit input | 0.0215 / 0.1062 / 0.1700 | x64 |
| M1 | A hard M17 / A verified M17 ML (two cells) | 0.08 / 0.35 / 0.56, 1.0 / 5 / 8 | x64 |
| M1 | K reduced POCSAG32 / A verified | 0.20 / 2.5 / 4, 3 / 20 / 32 | x64 |
| M1 | A BT15, HEC, TC63 and DMR16 each / A P25 | 5 / 32 / 52, 250 / 1600 / 2560 | x64 |
| M2 | A RAW K4 and K5, 144 bits, unpunctured list 1 | 2 / 5 / 8 | x64 |
| M2 | A M17 LSF list 8 | 15 / 60 / 96 | x64 |
| M2 | A RAW K7, 1024 bits, list 1 | 12 / 45 / 72 | x64 |
| M2 | K four-pass K9 / A verified | 4.16 / 18.3 / 29.4, 6 / 25 / 40 | x64 |
| M2 | K FM0 or Miller 128 bits, list 1 / A verified | 0.20 / 1.5 / 2.4, 2 / 12 / 20 | x64 |
| M2 | A concatenated CCSDS I=1, list 32 | 550 / 3500 / 5600 | x64 |
| M2 | K QR1H OSD-2 (full 2,629-proposal kernel max 11.0; 5.49 inner proposal smoke) / A verified | 11.0 (5.49 smoke) / 44 / 71, 11.5 / 64 / 103 | x64 |
| M2 | A QR2H OSD-2 / A IL2P OSD-2 | 40 / 300 / 480, 20 / 150 / 240 | x64 |
| M2 | K eBCH OSD-2 / K OSD-3 | 6.30 / 50 / 80, 99.1 / 780 / 1250 | x64 |
| M2 | A eBCH OSD-2 / A OSD-3 | 9 / 72 / 116, 115 / 900 / 1440 | x64 |
| M3 | K FT8 BP 25 sweeps / K full order 2 | 12.6 / 75 / 120, 107.5 / 750 / 1200 | x64 |
| M3 | A FT8 BP / A rescue through order 2 / A pruned order 3 | 16 / 96 / 154, 130 / 900 / 1440, 260 / 1800 / 2880 | x64 |
| M3 | A MSK80/90 order 2 each, FST101/74 order 2 each | 40 / 280 / 448, 65 / 460 / 736 | x64 |
| M3 | A TC128 order 3 / TC256 order 2 / TC512 BP | 135 / 980 / 1570, 65 / 450 / 720, 95 / 630 / 1010 | x64 |
| M3 | A codec2 IDs 9–11 order 2 each, 12–13 BP each, 14 BP | 75 / 520 / 832, 110 / 770 / 1232, 420 / 2900 / 4640 | x64 |
| M3 | A codec2 IDs 15 and 19–20 BP each / IDs 16 and 18 BP each | 520 / 3640 / 5824, 1450 / 10150 / 16240 | x64 |
| M3 | A DATAC0 order 2 / DATAC13 and 2020 BP each | 80 / 560 / 896, 115 / 805 / 1288 | x64 |
| M3 | A QRN 16 symbols × 32 tones, 9 pilots | 6 / 36 / 58 | x64 |
| M3 | A WAVA control / eBCH control | 7 / 32 / 52, 128 / 990 / 1584 | x64 |
| M3 | A HF k=512 half-rate encode+combine / decode after two RVs | 30 / 180 / 288, 300 / 2000 / 3200 | x64 |
| M3 | K ADS-B elimination / A gated repair | 1 / 8 / 13, 6 / 42 / 68 | x64 |
| M3 | A BLE 128-bit PDU either S, list 1 / list 32 | 5 / 32 / 52, 48 / 330 / 528 | x64 |
| M3 | A EPC 128 list 16, either line code / Query | 24 / 160 / 256, 1 / 6 / 10 | x64 |
| M4 | A replay and native 64-word RS calls via Rust, Go, Python | native limits above | native B64 plus 0.10, 1.50, 15.0 respectively on Zen and 0.50, 5.0, 50.0 on either Pi |

Additionally gate K Turyn AVX2 at 39.8 ns and K WAVA AVX2 at 7.36 µs. For K5 and K7 full-rate list-1 ACS kernels the minimum useful Mbit/s (input bits excluding flush) are respectively `145/109/68` and `145/46.2/28.8` on Zen/Pi5/Pi4, plus K7 AVX2 at 100. Count a full `B=64` batch as 64 frames when deriving goodput, and one 64-lane hypothesis search as one. Timed correction cannot skip the control or parity work that the API promises.


### 5.3 Matched incumbents and provenance

Each triple below is **minimum speedup** `T_incumbent/T_bobcat` on Zen/Pi5/Pi4, for matched nonzero payloads, rate, layout, correction load and scope. Compare hard to hard, BP to BP, verified to an incumbent wrapped with the identical verifier when measuring the acceptance path. Capture raw incumbents separately. A native API comparison includes packing, safety checks and required output copies on both sides. If the upstream lacks batches, time 64 independent calls including transposes required by each side. Unsupported comparisons get no invented score. Use the pure oracle to establish wire correctness where an upstream has no profile.

| First due | Rival and primary workload | One | B64 |
|---|---|---|---|
| M0 | independent scalar integer verifier, 64 candidates | 1 / 1 / 1 | 1 / 1 / 1 |
| M1 | libZXing 2.2.1 QR 44/28 | 50 / 3 / 3 | 300 / 10 / 10 |
| M1 | libZXing 2.2.1 DataMatrix 60/36 | 65 / 3 / 3 | 250 / 10 / 10 |
| M1 | quirc QR 26/19 and 44/28 | 30 / 3 / 3 | 150 / 10 / 10 |
| M1 | libcorrect libcimbar 155/125 | 10 / 2 / 2 | 35 / 4 / 4 |
| M1 | libfec dual CCSDS 255/223 | 5 / 1.2 / 1.2 | 10 / 2 / 2 |
| M1 | libm17 Golay hard and matched soft candidate workload | 1 / 1 / 1 | 1 / 1 / 1 |
| M2 | libm17 LSF K5 single-path ACS+trace, libfec K7 single-path ACS+trace | 1.1 / 1 / 1 | 1.1 / 1 / 1 |
| M2 | libcorrect matched K7 terminated convolutional | 2 / 1 / 1 | 2 / 1 / 1 |
| M3 | ft8_lib BP only, same cap and CRC | 2 / 1.25 / 1.25 | 2 / 1.25 / 1.25 |
| M3 | codec2 IDs 9–22 BP at equal sweep count, each | 1.25 / 1 / 1 | 1.25 / 1 / 1 |
| M4 | best of all matched incumbents and surviving internal contenders, every primary cell | 1 / 1 / 1 or stronger prior row | same |

New engines must also beat or tie the **fastest** existing equivalent internal implementation on every designated primary cell. For variants with a different correction region publish the sensitivity and CPU curves side by side. Do not derive a deep-mode speed ratio from BP-only latency or transfer a ZXing figure to libcorrect. Include a WSJT-X order-2 report with identical AP settings and a separate multi-pass wall-clock comparison. The 20x deep-mode aspiration is not a substitute for the ft8_lib gate.

Use the following source locks. Resolve version tags to the actual commit plus content SHA-256 at M0. Freeze source, build options, dependencies, patches, licenses and adapter digest before any comparison. Treat a moved tag or unavailable checkout as missing evidence.

```text
zxing-cpp/zxing-cpp      v2.2.1
dlbeer/quirc             92ebeb5430247769c13c7836e6855fd75b75c850
quiet/libcorrect         ee82e6673a806dfdf0a969b975ab36596ecc5401
quiet/libfec             9750ca0a6d0a786b506e44692776b541f90daa91
M17-Project/libm17       c749bb409c624baf3c189156c1c930630e981db1
kgoba/ft8_lib            9fec6ca39886edbf96f4f5e71edc76da5074e871
drowe67/codec2           1.2.0
WSJTX/wsjtx              967c85a6119110788b0df3782cf796485b2cee14
WSJTX/wsjtx legacy       f2c90ec111a8fd8964fdd21f36e5768b0fd34398
wb2osz/direwolf          eda1383f5fa9d8ba3cb27f99db1d2c79494404c9
adamgreig/labrador-ldpc  61be8c0794a62ea24b8dd8df426b8d5550dfde3b
```

### 5.4 Sensitivity, false acceptance and reproducibility

Entries give **minimum dB improvement** at **FER 0.01 / 0.001** against the named reference, in the same order throughout. Gain is reference crossing minus candidate crossing. K compares proposal recoverability, A includes every rejection and wrong delivery. Count a tie or no path as failure. Use independent hard decoder oracles on the *same* input. Give the reference the same framing, independent acquisition evidence, energy and decision budget. For A compare under the same null ceiling. A baseline with no valid operating point fails the comparison. No error-free extrapolation or extra transmit energy.

| First due | Candidate and reference | K gain | A gain |
|---|---|---|---|
| M0 | integer verifier versus exact directed fixed-point oracle on two-word 128-bit antipodal code | 0.00 / 0.00 | 0.00 / 0.00 |
| M1 | dual QR format / version ML vs sequential hard two-copy fallback, each | 1.0 / 0.8 | 0.8 / 0.6 |
| M1 | QR 44/28 64 lanes vs hard BDD | 0.50 / 0.40 | 0.35 / 0.25 |
| M1 | 155/125, ECC 200 60/36 and dual 255/223 vs hard BDD | 0.05 / 0.05 | 0.00 / 0.00 |
| M1 | M17 Golay vs hard radius three | 1.80 / 1.80 | 1.50 / 1.50 |
| M1 | POCSAG32 (A floor 0.30 dB, measured +0.36 dB w/ odds_bits=2 + 32b sync); BT15, TC63 (A 1.00 / 0.90) vs hard BDD | 1.40 / 1.20 | 0.30 (1.00 BT15/TC63) / 0.25 |
| M1 | BT_HEC vs majority, DMR16 and P25 vs BDD | 0.70 / 0.60 | 0.50 / 0.40 |
| M2 | QR1H OSD-2 vs byte BDD | 4.00 / 3.60 | 3.70 / 3.30 |
| M2 | QR2H and IL2P15 vs byte BDD | 1.70 / 1.50 | 1.40 / 1.20 |
| M2 | M17 LSF list 8 vs single soft path | 0.90 / 0.70 | 0.70 / 0.50 |
| M2 | RAW K4/5/7 vs hard-input Viterbi | 1.40 / 1.20 | 1.10 / 1.00 |
| M2 | K9 WAVA vs K7 four-pass circular, 64 bits | 0.30 / 0.25 | 0.20 / 0.15 |
| M2 | eBCH order 3 vs order 2 | 0.40 / 0.30 | 0.30 / 0.20 |
| M2 | CCSDS I=1 list + outer verification vs one path + hard RS | 0.20 / 0.15 | 0.15 / 0.10 |
| M2 | FM0 and Miller MLSE vs independent half-symbol pair detection | 2.5 / 2.2 and 0.7 / 0.6 | 2.0 / 1.8 and 0.5 / 0.4 |
| M3 | FT8 rescue vs ft8_lib BP | 0.50 / 0.30 | 0.50 / 0.25 |
| M3 | MSK80/90, FST101/74 and TC256 vs matched BP | 0.30 / 0.20 | 0.20 / 0.10 |
| M3 | TC128 BP+OSD-3 vs flooding BP | 1.00 / 0.60 | 0.70 / 0.40 |
| M3 | codec2 IDs 9–11 and 17 (DATAC0 release_v2 baseline: 0 wrong releases, +1.14 dB vs BP25; A floor 0.25 dB) vs BP, each | 0.15 / 0.05 | 0.10 (0.25 ID 17) / 0.00 |
| M3 | TC512 and codec2 IDs 12–16 and 18–22 BP vs frozen same-graph scalar | 0 / 0 | 0 / 0 |
| M3 | HF control, either code vs matched hard-input decoding | 1.0 / 0.8 | 0.5 / 0.4 |
| M3 | HF bulk k=512 R=1/2 vs hard RS(128,64) carrying the same `U_k` bytes, AWGN | 1.5 / 1.2 | 1.0 / 0.8 |
| M3 | HF QRN vs uniform variance, two rounds under burst model | 1.0 / 0.5 | 0.7 / 0.3 |
| M3 | ADS-B restricted repair vs CRC-only, known track and same PPM | 0.40 / 0.30 | 0.27 / 0.20 |
| M3 | BLE S=2 and S=8, list 8, vs hard Viterbi | 2.50 / 2.20 | 2.00 / 1.80 |
| M3 | EPC list 16 vs list 1, either line / Query detect-only vs exact oracle | 0.60 / 0.40 and 0 / 0 | 0.30 / 0.20 and 0 / 0 |
| M4 | native rerun and each binding vs same pinned native algorithm | 0 / 0 | 0 / 0 |

Additional K absolute ceilings at the two crossings are QR1H `3.80/5.00` dB, eBCH order 3 `2.25/3.50`, K9 `2.30/3.40` and TC128 BP+OSD-3 `2.35/3.60`. Gate both gain and ceiling. A small independent Q8 K9 AWGN check during planning found 175/15000 failed circular decisions at 2.14 dB and 114/15000 at 2.30 dB. The planning probe used the all-zero message of a linear code, unit BPSK, `std::mt19937(617)` reset per SNR, libstdc++ standard normal samples and direct Q8 rounding before the circular search. These are feasibility observations with no public posterior filter. Do not publish them as release curves.


#### Channel grids

1. QA serializes inputs once, then every implementation replays the same bytes. Seed each trial stream by the first 64 bits of SHA-256 of ASCII `B1/<suite>/<profile>/<snr_cdb>/<split>/<trial>` interpreted big-endian. Use SplitMix64 (add `9e3779b97f4a7c15`, xor right shifts 30,27,31 with multipliers `bf58476d1ce4e5b9` and `94d049bb133111eb` after the first two shifts). Uniforms are `((next>>11)+0.5)/2^53`. Use Box–Muller cosine then sine, round generated channel samples to Q12 before replay. Pin generator runtime, high-precision reference and SHA-256 of every input shard. Separate `train,calibrate,release,adversarial` seeds. No reuse across splits.
2. Reference BPSK is unit ±1, bit zero positive. Use $`\sigma^2=(2R\,10^{\gamma/10})^{-1}`$, `gamma=Eb/N0` in dB, `R=k/N_tx` with transmitted information-field dimension k **including** systematic CRC, excluding tail and punctures, and transmitted chip count `N_tx` including copies and repeats. Use the uncoded message dimension for optical headers. For fixed profile comparisons use identical numerator on both sides. For PPM normalize the difference to a unit bipolar variable. Report symbol SNR and payload goodput separately. The conditional decoder benchmark supplies both sides the same independent 128 known-symbol acquisition observations at +3 dB Es/N0, simulated afresh, including their actual failures. This isolates decoder quality. Also run a native framing grid with only real on-wire references at channel SNR, accounting for acquisition airtime and misses. Never claim the laboratory preamble exists on a target standard. On-wire comparisons must at least tie the matched pinned implementation under the same false-alarm ceiling.
3. Sweep −4 to +16 dB in 0.25 dB increments, extend by complete 4 dB panels to −12 or +32 as needed. Use 100,000 paired frames per point for a coarse bracket. Predeclare a disjoint 0.05 dB grid covering both bracket endpoints and ±0.25 dB around each. Use 1,000,000 frames per refined point and 5,000,000 if the target is 0.001. For release fit nonincreasing FER by weighted pool-adjacent-violators, interpolate linearly in log10 FER between adjacent positive bracketing points. Use `(errors+0.5)/(frames+1)` only to fit finite log values. Require raw bracketing with at least 100 errors on each bracketing side. Estimate paired gain uncertainty by 2000 resamples of 1000-frame paired blocks, seeded separately. Require the fifth percentile of gain to reach its floor and the 95th percentile of the candidate crossing to meet its ceiling. Identical zero-delta replays require exactly the same per-frame decisions. No missing crossings, removed tails or acceptance-conditioned FER.
4. Add noncoherent FSK POCSAG, FT8 8-FSK, FT4/FST4 4-FSK, BLE Gaussian FSK `BT=h=0.5`, PPM collisions, FM0 and each Miller M. For coherent line comparison independently slice the two half-symbol signs. Output 1 on equal signs for FM0 and on different signs for Miller. Keep energy per payload bit fixed. Fix the PPM amplitude, individual noise variances and GFSK sampling phase in the fixture manifest. Preserve a scalar log-sum-exp symbol-likelihood oracle. The BPSK table is the common gate. Each additional channel must match or improve its pinned scalar FER with zero status differences at identical quantized observations.
5. HF comparison uses 32 tones spaced 62.5 Hz centered on zero, 20 ms symbols with 4 ms prefix, nine pilot residuals per symbol and round start spacing 1 s. Use a two-path Watterson fixture with delays 0 and 2 ms, independent equal-power zero-mean circular Gaussian taps and correlation $`\rho(\Delta t)=\exp(-2\pi^2 f_d^2\Delta t^2)`$ for `fd=0.2,1,2` Hz. Draw in symbol time order by Cholesky, normalize expected combined power to 1, and apply the delayed subcarrier phase. Perfect channel knowledge for the reference, then pilot-estimated equalization for stress. Use a two-state burst chain starting clean with clean-to-burst 0.04 and burst-to-clean 0.5, independent variance multipliers 3 and 100 in separate grids, common to a symbol's pilots and data. Also test Student-t with three degrees of freedom scaled to unit variance. Compare equal airtime RV1 repeat-plus-parity, parity-only (replace systematic repeats by the same count of next unseen parity bits) and Chase repetition (repeat the same length of RV0 cyclically). At `q=2,k=512` and 3 dB require at least 10% relative FER reduction against parity-only on the 1 Hz grid and at least 2x against uniform variance on the severe QRN grid. Record latency, miss, false ACK and useful bytes per full round-trip including control. Report the 1/4 rate by actual transmitted cost.
6. Optical replay includes 960 held-out synthetic scans, both 144-square layouts and all 40 QR versions. Require zero wrong accepted payloads and at least 100 additional successes over frozen hard scanning on the same located quadrilaterals. On `155/125` require at least 15% localized erased area recovery with 48 independent residual bits retained on the locked four-color interleave. On QR 44/28 require a 1.8x gain in occluded area at 90% success. Lock exact scene, camera, source message, seeds, blur PSF and clipping grid digests before tuning. These tests cannot replace AWGN or null trials.

#### False acceptance and discrete parity

Define a trial as one complete decision budget, starting **before** any search, including every enabled CRC/list expansion, retry, acquisition and look. Also test post-trigger noise and collisions with an independent unused reference. Do not count correlated search windows as independent trials. Report both rates. A false alarm is any payload or ACK accepted with no intended signal. A wrong accepted message given an intended signal is a separate undetected-error counter, also counted in FER. Every claimed conditional bound names its law and exposure. Require no unverified commits under any input, including debug and error paths.

| Due | New independent null trials **per profile, noise law, length bucket and enabled budget** | Maximum false accepts | One-sided 95% per-cell ceiling |
|---|---:|---:|---:|
| M0 | 3,000,000 each for L=1,2,64 and both supported null models | 0 | 0.000001 |
| M1 | 3,000,000 for each optical, RS soft mode and short decoder | 0 | 0.000001 |
| M2 | 3,000,000 for each convolution, line, concatenated and OSD profile | 0 | 0.000001 |
| M3 | 3,000,000 per LDPC, BLE and RFID cell | 0 | 0.000001 |
| M3 elevated | 60,000,000 per ADS-B repair family and HF data/control/ACK cell, including pure noise and independently triggered interference | 0 | $`2^{-24}`$ |
| M4 | Fresh release seeds at the same or larger counts for every preceding cell | 0 | same or tighter |

For zero events use $`p_{95}=1-0.05^{1/N}`$. At three million this is about $`9.986\cdot10^{-7}`$. The ADS-B absolute minimum of 30,000,000 is insufficient by itself for the chosen 24-bit empirical ceiling. Hence 60,000,000, giving about $`4.993\cdot10^{-8}`$. When the report claims simultaneous 95% coverage over `G` cells, raise counts to at least $`\lceil\ln(0.05/G)/\ln(1-p_{\rm target})\rceil`$ per cell before running. Never certify from zero errors alone without the count and model checks. Use separate ACK validation with a truthful reference and intentionally mismatched payloads. The test requirement there is **zero wrong ACKs**, even on actual signals.

#### Exact golden corpus

All counts below are **distinct fixture IDs**, including explicit negative results, separate from the statistical runs. Capture raw input, expected packed output or unchanged sentinel, status, every report field and reference SHA. Compare codewords before comparing recovered data. The following additions sum to **590,224**.

| Exit | Additions and external comparisons | Cumulative |
|---|---|---:|
| M0 | 65,536 signed 16-bit quantizer cases, 4096 posterior cases with rational oracle, 1024 dispatch/ABI/error cases | 70,656 |
| M1 | 20,480 QR cases (160×128) checked with both ZXing and quirc, 4096 ECC 200 and 2048 Aztec-8 with ZXing, 32,768 libcorrect, 32,768 libfec, 126,096 RS soft slots including 58 deliberate ties, 8192 libm17 (4096 encodes and 4096 ML comparisons to enumeration), 4096 each for seven other short IDs, 8448 dual headers (66×128) | 334,224 |
| M2 | 4096 each for BLE K4, M17 LSF, M17 stream, CCSDS K7, DSN K7, WLAN and DVB-S. Check M17 with libm17 and K7 with libfec/libcorrect after exact mask mapping. Add 5120 concatenated (1024 per I), 8192 WAVA (half K7), 8192 per four named OSD profiles and 4096 each for FM0, M2, M4, M8 | 425,360 |
| M3 | 4096 per LDPC selector (ft8_lib ID 1, WSJT-X IDs 1–5, Labrador IDs 6–8, codec2 IDs 9–22), 1024 per 25 QC cells, 4096 per control, 4096 ADS-B, 4096 per BLE S × short/max length, 4096 per EPC line variant and Query | 590,224 |
| M4 | All 590,224 replayed by native plus Rust, Go and Python on both architectures, against the same golden manifest | 590,224 |

For quirc compare deinterleaved RS blocks and independently reassemble the extra data octet. Preserve 128 separate version-10-L regression fixtures of the reported indexing discrepancy. No upstream bug silently changes expected wire bytes. For libm17 compare all **wire** encodes and in-radius hard corrections, use exhaustive ML where a heuristic upstream differs. Test the full 9,523,200 M17 message/error pairs through weight 3, all 65,536 products per field, every POCSAG32 message, every P25 base word and at least 100,000 extra randomized RS fuzz cases outside the ledger.

Require **0 mismatches across all eight selectors**, including Auto on both machines. Compare supported explicit tiers to Scalar in-process and compare canonical, address-free result streams across hosts. Exclude only context-local ISA metadata from cross-machine byte streams. Negative tests must observe the correct unsupported error where a tier cannot execute. A skipped, emulated-only or silently downgraded tier fails. No x86 host is expected to execute NEON and no Arm host to execute AVX.


## 6. Lean 4 proof contract

### 6.1 Project and trusted boundary

Create `proofs/bobcat_bounds/` with `lean-toolchain` fixed to `leanprover/lean4:v4.35.0-rc2`, `lakefile.toml` for `bobcat_bounds` version `1.0.0`, empty-dependency `lake-manifest.json`, `BobcatBounds.lean`, `Challenge.lean`, `Solution.lean`, `AxiomAudit.lean`, `comparator.json`, `formalization.yaml`, `README.md`, `BobcatBounds/Defs.lean`, `BobcatBounds/Fixtures.lean` and the nine named modules below. Lake default targets are `BobcatBounds`, `Challenge`, `Solution` and `AxiomAudit`. No Mathlib, external packages or generated native proof shortcuts. Use Lean core and Std, import Lean metaprogramming only for auditing. Keep proof terms within kernel reduction budgets by small explicit certificates and compositional induction.

`Challenge.lean` imports definitions only. Store statements as named propositions, with no axioms, declarations awaiting proof or implementation imports. `Solution.lean` binds the exact named proof constants to these propositions and checks definitional equality. `comparator.json` enumerates **64** public theorems exactly once, fully qualified by `BobcatBounds.`. Public count excludes internal helper lemmas, definitions, aliases, tactics and audit markers. QA signs the statement digest before implementation. `AxiomAudit` checks presence, unique names, `ConstantInfo.thmInfo`, exact types and transitive `Lean.collectAxioms` against only `propext, Quot.sound, Classical.choice`. Scan **all** modules, including challenge, fixtures and helper dependencies, for holes, extra axioms, unsafe declarations, `sorryAx`, `admit`, `native_decide`, `Lean.ofReduceBool`, `Lean.trustCompiler`, unreviewed macros, opaque stand-ins and vacuous statements. Require zero warnings and zero `sorry`. No theorem asserting only `True` counts. Permit proof-producing reflection and `by decide` with kernel reduction.

Use `BitVec 8` and finite vectors `Fin n -> α`, low-first binary polynomials as `Nat` bitsets, explicit carryless multiplication, long remainder and XOR, and finite sets as duplicate-free lists with membership proofs. Define an ordered probability mass by nonnegative naturals with a common positive denominator. Clear denominators before comparison. Encode signed log thresholds by shifting the appropriate side of integer inequalities. For outward Q16 score relations use positive rational lower/upper certificates, with `x^65536` compared to `2^q` after clearing negative exponents. Bound dyadic roots by rational brackets certified through repeated squaring with directed truncation. State the probability model explicitly. Lean proves the decision rule given those masses and bounds. It does not prove a physical channel model, independence of captures, a compiler or the machine code. Tie each literal to a checked fixture generated independently from the C++ bytes, not a second hand-maintained proof-only constant.

Run `lake build`, `lake env lean AxiomAudit.lean`, `lake env lean Solution.lean` and `python3 -B ../../scripts/audit_proofs.py --require-count 64 --zero-sorry` from the project. The source audit rejects a skipped or empty build log and matches theorem names against this ledger. During M0–M3 audit explicit cumulative subsets with no admitted unfinished proofs. The following numbers are permanent IDs and the exact unqualified theorem names.

### 6.2 `BobcatBounds/GF8.lean` · 8

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 01 `gf8_moduli_irreducible` | For each `11B,11D,12D,187` the degree-eight polynomial has no nontrivial divisor over F2. | Rule out every monic divisor of degrees 1–4, then use degree additivity. |
| 02 `gf8_mul_inverse` | For each listed modulus, byte multiplication is associative, commutative and distributive with unit 1, and every nonzero `x` has `x*x^254=1`. | Polynomial quotient reduction, Frobenius identity and repeated squaring. |
| 03 `gfni_affine_rows` | For every 64-bit M and byte x, the qword lane affine instruction with immediate zero equals the eight parity rows of section 3.2 and preserves XOR. | Expand the bit-index definition and prove parity linearity. |
| 04 `gf8_forward_maps` | For each polynomial source and all x,y, its listed forward literal sends 1 to 1, 2 to the specified root and `xy` to the AES product of the images. | Check the polynomial at the root, then lift eight basis columns by bilinearity. |
| 05 `gf8_inverse_maps` | Both compositions of each listed forward/inverse pair are identity on all bytes. | Compute eight unit columns in each direction. |
| 06 `ccsds_trace_dual` | For every conventional byte x, bit j of `F_c75bf2ef0d6b69fe(x)` is the trace in section 3.2, and `F_9460b3371c3edd9b` is its two-sided inverse. | Expand eight Frobenius powers on unit vectors and extend linearly. |
| 07 `ccsds_dual_gfni` | For all dual bytes, direct dual-to-AES and AES-to-dual equal the two compositions, carry dual one `7b` to 1 and preserve multiplication defined through the Tal inverse. | Compose 04–06, check eight columns of the two literals. |
| 08 `gf8_transport_groupoid` | For any of the four representations, `phi_st=F_t_inv∘F_s` is an additive and multiplicative bijection, `phi_tu∘phi_st=phi_su`, and `phi_187_11d(2)=2^106` in `11D`. | Cancel inverse pairs and certify the finite exponent. |

### 6.3 `BobcatBounds/CyclicRS.lean` · 10

Quantify over valid `n,k,fcr,prim`, message, error vector and supplied erasures. Let `t` be the number of nonzero errors off the erasure set, `e` its cardinality. The correction domain is $`2t+e\le n-k`$. Include clean declared erasures, odd parity counts and shortening.

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 09 `rs_roots_distinct` | The powers `X_j` are nonzero and pairwise distinct on wire coordinates and the r generator roots are distinct. | Primitive order 255, coprime step and bounded exponent differences. |
| 10 `rs_systematic_shortening` | Division encoding preserves the message prefix, has zero syndromes, and leading virtual zero extension commutes with encoding and truncation. | Polynomial long-division invariant and evaluation at each generator root. |
| 11 `rs_modified_syndromes` | After multiplying by Gamma and dropping e entries, sample i equals the sum over unknown errors of $`\Delta_j X_j^{\mathrm{fcr}+e+i}\Gamma(X_j^{-1})`$. | Expand the convolution and cancel declared positions. |
| 12 `bm_prefix_minimal` | After each BM sample the connection has constant one, annihilates the processed prefix from its span L, and no smaller span does. | Induct on discrepancy, maintaining backup span, last jump and the two-recurrence lower bound. |
| 13 `ribm_scaled_equivalence` | Every division-free update has a nonzero common scale, same span as normalized BM and identically scaled locator and evaluator. | Homogeneous recurrence, nonzero backup discrepancy, then linear convolution. Include the 49-byte fast layout projection under its capacity guard. |
| 14 `bm_locator_exact` | With at least `2t` modified samples, the normalized solution is the product of the t unknown root factors. | Vandermonde determinant for distinct nodes and nonzero coefficients gives Hankel rank t, then uniqueness. |
| 15 `chien_simple_roots` | Transmitted reciprocal positions at which the total locator vanishes are exactly the union of erasures and other errors, all with nonzero derivative. | Factor evaluation and product differentiation, including empty product. |
| 16 `forney_magnitude_exact` | The formula in section 3.2 returns the actual additive error at each located position, including zero on clean erasures. | Expand the evaluator as a partial-fraction numerator, cancel the derivative and common BM scale. |
| 17 `rs_decode_radius` | In the correction domain, the specified BM/Chien/Forney decoder returns the transmitted codeword and no other codeword lies within the same mixed radius. | Compose 09–16 and use Vandermonde independence on the union of at most r positions. |
| 18 `rs_decode_transport` | Transporting input, generator, roots, unit and magnitudes commutes with encode and decode, including erasure coordinates and status. In particular `decode187 = phi_inv ∘ decode11D ∘ phi` for `prim=11 -> 146` and equal fcr. | Induct through each arithmetic step and zero test. Use 08. A default QR generator does not meet the hypotheses. |

### 6.4 `BobcatBounds/Golay.lean` · 6

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 19 `golay_systematic_bijection` | M17 encoding is linear, extracts to its 12 input bits, and its twelve parity rows equal the pinned matrix. | Binary division on unit rows and linear extension. |
| 20 `golay_spectrum_distance` | Weight counts on 4096 inputs are `1,759,2576,759,1` at `0,8,12,16,24` and zero elsewhere. Minimum nonzero weight is 8. | Split the 12-bit domain into 64 disjoint intervals and combine certified histograms. |
| 21 `golay_doubly_even_self_dual` | All code weights are divisible by four. The 24-bit vectors orthogonal to every codeword are exactly the code. | Orthogonality of generator rows, systematic rank 12, dimension of the orthogonal complement. |
| 22 `turyn_partition_bijective` | The stated deposits of `(t+a,t+b,t+a+b)` are a bijection from `T×H×H` onto the M17 image, including independent complement controls. | Check the permutation and 12 basis images, solve `t=x+y+z`, `a=x+t`, `b=y+t` over F2. |
| 23 `turyn_ml_optimal` | For every signed integer 24-vector the complement-reduced 512 comparisons attain the minimum weighted disagreement over all 4096 words and preserve optimal ties. | Decompose octet costs, maximize each sign independently, use 22. |
| 24 `golay_bdd_exact` | Every error of weight at most 3 has a unique syndrome leader and decoding it recovers the input. | A conflicting leader would produce a nonzero word of weight at most 6. |

### 6.5 `BobcatBounds/ADSB.lean` · 6

Let `S(i)` be `x^i mod 0x1fff409` for `i=0..111`. Theorems concern the parent linear CRC code. Restricting DF or address can only remove pairs.

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 25 `mode_s_even_weight` | Every divisible word has even weight. In particular weights 1, 3 and 5 are impossible. | Evaluate the generator at one, its popcount is 16. |
| 26 `mode_s_pair_injective` | The 112 singleton residues are distinct and nonzero. All 6216 unordered pairs have distinct nonzero XORs. | Check an ordered permutation certificate for the pair table, then prove sorting implies uniqueness. |
| 27 `mode_s_no_weight_one_to_five` | Every support of size 1..5 has nonzero XOR syndrome. | 25 handles odds, 26 excludes size two and a split four-set. |
| 28 `mode_s_weight_six` | The six distinct exponents `0,1,34,57,81,107` have XOR syndrome zero. | Six explicit modular power reductions. |
| 29 `mode_s_dmin_six` | Exact minimum distance is 6 and the number of weight-six words is 224. | Combine 27–28. Bucket the 227,920 triples by residue, certify 225,685 occupied values and 2240 unordered collisions. Each collision is disjoint by 27, each six-set counted ten times. |
| 30 `mode_s_three_error_ambiguity` | There exist two codewords and a common received word at Hamming distance three from each, so no blind decoder corrects all triples. | Split 28 after exponent 34, compare zero and the witness. |


### 6.6 `BobcatBounds/Verify.lean` · 12

For a finite observation space, nonnegative masses `W` (winner), `D` (all alternatives including the null) and positive total, define `accept_b` by `W >= 2^b D`. Structural gates can only remove decisions. Statistical calibration hypotheses remain explicit assumptions on masses, never axioms about real radios.

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 31 `llr_clamp_safe` | Promotion, widened minimum handling, RNE and saturation give values in ±32767, preserve sign or zero, and every allowed Q8 distance fits signed 64 bits. | Integer division inequalities and maximum count/visit bounds. |
| 32 `logadd_table_encloses` | Every correction interval at grid index j encloses the base-2 log of `1+2^(-j/256)`. Rounding distance indices outward and the tail bound preserve enclosure. | Certified root brackets and monotonicity. For the far tail use `(1+2^-32)^65536 < 2` by a geometric majorant. |
| 33 `lse_fold_sound` | For any finite list of enclosed nonnegative weights, the directed left fold encloses their sum in log coordinates, including an empty tail. | Induct using 32 and the zero-mass sentinel. |
| 34 `posterior_odds_monotone` | For `W' >= W`, `D' <= D` with nonnegative masses and positive totals, `W'/(W'+D') >= W/(W+D)`. Acceptance is monotone. | Cross-multiply, including zero competitors. |
| 35 `posterior_tail_conservative` | If the winner is lower-bounded, each rival upper-bounded and the tail covers the omitted mass, the reported odds lower-bound the exact odds. Acceptance implies error at most `1/(1+2^b)`. | Partition by retained indices, apply 33–34 and clear denominators. |
| 36 `forney_erasure_optimal` | Among every action delivering a word or erasing, a MAP word if `W>=2^b D` and erasure otherwise minimizes posterior loss with wrong cost 1 and erasure cost `1/(1+2^b)`. | Pairwise compare actions and include equality. Tie rejection is an additional policy constraint. |
| 37 `np_likelihood_optimal` | For two normalized masses `p0,p1` and threshold `c>=0`, test `p1>=c*p0` has power at least that of any test of no larger size. | Sum nonnegative signed differences over the symmetric difference, then use the size hypothesis. |
| 38 `sign_mixture_null_mean` | For fair independent signs at fixed magnitudes and nonnegative template priors summing to at most one, the mean mixture likelihood ratio under H0 is at most one. | Factor the two sign weights per coordinate, then distribute the finite mixture. |
| 39 `np_pfa_bound_log2` | For each look with nonnegative statistic of null mean at most one and a lower-score acceptance threshold `2^(F+J)`, any accept over at most `2^J` looks has probability at most `2^(-F)=2^pfa_bound_log2`. | Multiply indicators by threshold, sum and union-bound. No independence across looks. |
| 40 `joint_check_no_double_credit` | Conditioning on a deterministic membership check twice equals conditioning once. Folding a valid CRC into an injective generator adds no independent evidence. | Idempotence of binary indicators and finite reindexing of valid masses. |
| 41 `decision_cell_posterior` | Under the stated `l,u_m,u_w` hypotheses for T, `P0(T)<=2^-F` and prior odds `2^h`, correct-to-incorrect odds on T are at least the ratio inside the cell formula. | Partition failures by list membership, divide by positive signal-event mass and apply the lower bound l. |
| 42 `verified_commit_required` | For every legal soft finish transition, `OK` implies the same candidate index, profile and generation passed checks, tail, Forney and NP with no tie. | Case split on the only verified-ticket constructor and eliminate the reject branches. |

### 6.7 `BobcatBounds/OSD.lean` · 6

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 43 `mrip_transform_invertible` | Every accepted full-rank k-row input produces invertible U and k selected columns with `(UG)_I=I_k`, preserving the image. | Each row swap/XOR is invertible. Induct over the pivot loop. |
| 44 `mrip_weight_maximal` | Selected independent columns maximize the sum of proposal reliabilities among size-k bases. | Exchange the earliest missing greedy column on the dependency circuit. |
| 45 `osd_shell_complete` | Shell q enumerates every size-q pivot change exactly once, cardinality `choose(k,q)`, generating its correct wire image. | Reflected recursion, disjoint last-coordinate split and linear delta updates. |
| 46 `osd_ml_stop_sufficient` | With all changes through q visited, any unseen word costs at least the sum of the `q+1` smallest channel pivot magnitudes. Strictly smaller unique best certifies ML. | Projection on systematic pivots, nonnegative cost outside the basis. |
| 47 `ebch128_distance_22` | The specified generator has degree 63, roots 1..20, dimension 64 after extension and exact distance 22. | Verify the 63-element cyclotomic union and polynomial product over `89`. Use Vandermonde independence on supports of size at most 20, even extension and the explicit witness. |
| 48 `restricted_erasure_exact` | For full-column-rank restricted H a consistent right-hand side has exactly one solution. Residual check dimension is `rank(H)-rank(H_E)`. Any contiguous Mode S erasure of length at most 24 gives independent columns. | Elimination and invertibility of x modulo the odd CRC polynomial. A polynomial of degree below 24 cannot be a nonzero multiple. |

### 6.8 `BobcatBounds/Trellis.lean` · 5

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 49 `syndrome_cut_ml` | The intersection-of-spans trellis contains exactly zero-syndrome paths, attains their minimum cost and has the section counts in section 3.3. | Bijection of extendible prefixes and rank-nullity for incident branches. |
| 50 `viterbi_list_partition` | On a finite acyclic trellis, ACS returns the optimal prefix for every reachable state. Splitting at the last deviation gives disjoint exhaustive children and the first L popped paths are the L cheapest. | Dynamic programming induction followed by a frontier invariant. |
| 51 `wava_trace_closed` | A survivor traced to the same state that ends it re-encodes to a legal circular word. Every K9 result comes from at most four passes of exactly T steps each. | Induct on predecessor chain and bounded pass counter. |
| 52 `wava_fixed_point_sound` | If one full recurrence maps initial potential `v` to `v+lambda` componentwise and a minimizing predecessor chain closes, its cost is `lambda` and no circular path costs less. | Telescope the dynamic programming inequalities along any circular path and equality along the survivor. No convergence assumption for arbitrary inputs. |
| 53 `line_trellis_ml` | For fixed prior state the FM0/Miller recurrence bijects inputs with legal transitions and exact min-sum yields optimal weighted half-symbol cost. | Determine each input from the mid-symbol transition, then use 50. |

### 6.9 `BobcatBounds/HF.lean` · 8

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 54 `ldpc_systematic_kernel` | For each of the 16 parent graphs the pinned full-rank generator spans precisely `ker H`. Restoring fixed ones to the received systematic and parity coordinates is inverse to the six profile projections on their valid images. | Check compressed binary row certificates, rank of parity subsystem after the declared permutation and `GH^T=0`. Use unique extension for shortened coordinates. |
| 55 `minsum_layer_bounded` | Two-minimum update equals the explicit minimum excluding each edge, including ties. Messages stay within ±127 and variable totals within `127*(degree+1)`. | Multiset split on unique minimum, induction on old-to-new replacement. |
| 56 `qrn_bounded_odd_monotone` | For fixed pilot samples QRN is odd on the symmetric widened domain, nondecreasing, bounded by 4096 in magnitude and identically zero under the blank condition. | Median independent of data, clipping composition and monotone symmetric RNE. |
| 57 `qc_systematic_unique` | All lifts and messages have exactly one parity sequence satisfying the 24 block rows. Each check syndrome of the recurrence vanishes. | Induct over the lower bidiagonal parity blocks. |
| 58 `qc_lifts_no_four_cycles` | On all five lifts no two checks share two variables. The first transmitted check block gives distinct weight-three systematic columns and punctured distance at least four. | Check shift differences modulo 16 and first-block support orbits at all lifts. For weights one through three use column weight, pair inequality and odd triple parity. |
| 59 `ir_prefix_nested` | New parity prefixes are nested, transmitted suffixes disjoint, and repeated systematic quarters and full repetitions index only in-range coordinates. | Intervals, permutation bijection and the five exact length rows. |
| 60 `harq_merge_likelihood` | After each accepted schedule the sum, visit counters, absolute-value offset and mismatch identity equal direct scoring of all received observations, without int32 sum overflow. | Induction on successful combines, bound visits by eight. |
| 61 `harq_replay_no_change` | An invalid tuple, replay, missing round or failed state check leaves every stored component unchanged. | Validate-before-write case analysis on the transition relation. |

### 6.10 `BobcatBounds/Commit.lean` · 3

| ID and theorem | Quantified conclusion | Proof route |
|---|---|---|
| 62 `failure_no_store` | For every completed public operation with status other than OK, the trace of stores to protected caller ranges is empty and final bytes equal the input. | Model validation, staging, ticket and commit as separate transitions. Use disjointness to frame scratch writes. |
| 63 `batch_commit_atomic` | Any failing lane leaves all B outputs and reports unchanged. Successful batch writes exactly the declared prefixes, each satisfying its hard radius checks or 42. | Induct over staged lanes before the single commit phase. |
| 64 `ack_reference_sound` | Whenever ACK bytes are written the staged payload equals the trusted payload for the same transaction and passed 42. If the trusted payload is the sender's true data, no incorrect payload is acknowledged. | Compose 42, 60–62 and bytewise equality. Make the trusted-reference assumption visible in the theorem type. |

Close IDs `31,34,36,39` for M0. Add `01–08,09,10,11,19–23` by M1. Add `12–18,24,43–46` by M2. Add `25–30,32,33,35,37,38,40–42,47,48` by M3. Finish `49–64` at M4. Private lemmas may land earlier. Public counts are cumulative minima.


## 7. Independent gates and adversarial #613 review

### 7.1 Entry points and evidence

All commands below run from the future repository root with `python3 -B`. Pin scripts, compiler versions and independently approved manifests by digest. Use exit 0 for complete success, 1 for any policy or test failure and 2 for bad invocation, unsupported tools, unreadable artifacts or missing evidence. Every nonzero code blocks push. Treat crashes, timeouts, truncated parsing, dry runs, an empty expected set and disabled stages as failures. Self-tests use in-memory or isolated temporary negative fixtures and run before real work. They never issue a release pass.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBOBCAT_BUILD_SHARED=ON \
  -DBOBCAT_BUILD_TESTS=ON -DBOBCAT_BUILD_BENCH=ON -DBOBCAT_BUILD_COMPAT=ON \
  -DBOBCAT_ENABLE_PGO=OFF -DBOBCAT_TEST_HOOKS=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
python3 -B scripts/audit_isa.py --build-dir build --hooks-off --require-shared --check-linked-elfs
python3 -B scripts/verify_patent_clean.py --source-dir . --build-dir build --require-elf
python3 -B scripts/verify_perf_gates.py --check-source . --build-dir build
python3 -B scripts/verify_perf_gates.py --baseline-dir audit/pinned-main/results \
  --candidate-dir results --grid bench/grid.json --floors bench/floors.json \
  --milestone M4 --max-regression-pct 5
python3 -B scripts/verify_github_math.py README.md BENCHMARKS.md math.md \
  math_details.md code_math.md docs/math
python3 -B scripts/verify_bindings.py --build-dir build --all
python3 -B scripts/pre_push.py --build-dir build --milestone M4 --require-full
```

`pre_push.py` derives the required milestone from the protected branch manifest, forbids a lower user override and runs all commands plus the section 6 gates and changed-document checks. For earlier integrations use the cumulative rows through the signed milestone, no omission of already active profiles. M0 bootstraps from independent absolute floors and matched integer oracles with no fabricated main comparison. Before M1 pin the accepted M0 tree. Thereafter require a detached read-only signed baseline bundle under `audit/pinned-main` whose commit and harness digest match the remote-approved baseline. Require evidence from every host before advancing. Recheck after an authorized push with `scripts/verify_live_html.py --repo catid/bobcat --sha <40hex> --manifest results/provenance.json`. Inspect exact SHA HTML, renderer count, raw math tokens and local links. A rendering regression stops distribution.

### 7.2 `scripts/audit_isa.py`

Support positional build directory or `--build-dir` (default `build`), `--source-dir`, `--shared-lib`, `--hooks-off`, `--require-shared`, `--check-linked-elfs`, repeatable `--linked-elf` (implies linked checking), `--arm64-obj` (NEON), `--arm64-baseline-obj` (general registers), `--max-stack-bytes` (default and maximum 12288), `--self-test` and `--selftest-only`. Disallow conflicting paths, path escapes and release relaxations. Run on GCC and Clang, O2 and O3 on both architectures. Cross objects supplement native results.

1. **Compile provenance.** Parse `compile_commands.json` as argv and shell-escaped command forms. Recursively expand response files relative to the compilation directory with cycle, depth and size guards. Verify actual object, canonical source, expected tier, build macro and one compiler invocation per required TU. Check final effective target options and reject contradictory flags anywhere, including `-march=native`, target attributes, hidden plugins, host-wide intrinsics, re-enabled exceptions/RTTI, LTO objects, linker plugin IR, unity amalgamations and PGO evidence in a default build. Inspect link command and archive members, including duplicate basenames, COMDATs and generated binding TUs. Reject missing `.su`, unbounded dynamic frames or audited hot call-chain total over 12,288 bytes including directly called helpers. Bound indirect calls by the worst legal table target. No recursive hot paths.
2. **Object and linked disassembly.** Use `readelf -hW -SW -sW -rW -V`, `readelf --dyn-syms -W`, `nm -a` with and without demangling, `ar t` and GNU or LLVM objdump on all executable sections, with raw instruction bytes and relocations. Require nonempty decoded functions. Classify by TU then bind unstripped linked symbols to tiers by address, link map, section, normalized clone suffix and object provenance. Audit static archives, shared library, test and demo ELFs, actual binding libraries and explicit extras. Distinguish external adapter code by exact object provenance. Reject missing owners, ambiguous tier merging, uncovered executable ranges, bad/unknown instructions, byte directives in instruction streams, unverified aliases, silent stripping, merged cross-tier thunks and sections whose decode coverage disagrees with ELF sizes. Keep a digest-pinned narrow list for linker/CRT scaffolding only. Recheck shipped stripped artifacts against audited text bytes.
3. **x86 allowlists.** Core/Scalar allow baseline x86-64 integer, control flow and checked CPUID/XGETBV dispatcher bodies only. Forbid MMX, x87 math, XMM/YMM/ZMM, masks, legacy SIMD, VEX/EVEX, SSE4, BMI, POPCNT, LZCNT and crypto. SSSE3 allows legacy integer XMM through SSSE3, no SSE4, VEX or EVEX. AVX2 permits integer YMM and lower dispatch prerequisites, no EVEX, k-registers, mask decorators, 512-bit or AVX512VL operations of any width. AVX512 adds only F/BW/VL. Detect EVEX by decoded encoding including 128-bit operations, not mnemonic prefix alone. GFNI byte affine, affine-inverse and multiply are legal only in GFNI TUs. Forbid undeclared AES, PCLMUL, VAES, VPCLMUL, SHA, FMA, FP conversions, VNNI and extra AVX-512 extensions. Require actual expected SIMD in each advertised tier and executed GFNI affine/multiply instructions in the two RS GFNI paths.
4. **ARM allowlists.** General-register objects forbid vector, floating point, SVE and SME operands, aliases and encodings. NEON allows only ARMv8.0-A integer and AdvSIMD integer operations. Deny `zN,pN,za`, SVE/SME instructions without explicit vector operands, AESE/D/MC/IMC, SHA1/2/3/512, EOR3, RAX1, XAR, BCAX, SM3/4, PMULL64, CRC extensions, FP16 arithmetic, LSE, DotProd (`sdot,udot,usdot,sudot`), I8MM (`smmla,ummla,usmmla`), BF16 and post-v8.0 instructions. If encountered, only exact byte-polynomial `pmull vD.8h,vN.8b,vM.8b` or `pmull2 vD.8h,vN.16b,vM.16b` shapes are baseline. Reject `.1q/.1d/.2d` forms and undecidable aliases.
5. **Spills.** Construct CFGs, find strongly connected loops, nested loops including calls and named unrolled hot regions from the reachability manifest. Track stack-derived addresses from SP/RSP, frame pointers, LEA/ADD copies, aliases, pre/post-indexed accesses and red zones. Zero ZMM stores, reloads or folded stack operands and zero Q-register/equivalent 128-bit vector stack spills or fills within these regions. Include paired loads/stores and structured NEON accesses. Distinguish a proven caller arena base from a stack alias. Fail if classification is uncertain.
6. **Allocation and runtime.** Inspect imports, relocations, inline calls and actual resolved call targets. Reject `malloc,calloc,realloc,free,aligned_alloc,posix_memalign,new[],delete[],mmap,mmap64,munmap,mremap,brk,sbrk,VirtualAlloc,VirtualFree` and allocator aliases including mangled `_Zn*,_Zd*`, direct allocation syscalls, exception/unwind and RTTI symbols. Nonallocating placement construction must inline. Forbid initialization guards and waiting atomics. Distinguish linker-provided `__cxa_finalize` only by provenance. Cold legacy creation/free and binding-owned setup must be in separate artifacts outside every hot call chain. Link-wrap the allocators in dedicated tests, arm counters **after** caller setup and before the first operation, force errors and concurrency, and require zero calls. Hooks-off artifacts contain no fault or injection symbol, flag or branch.
7. **ABI and packaging.** Require equality of the 50-name signed inventory, parsed C declarations with types, literal map, linked dynamic definitions and every packaged copy. For each, require one defined GLOBAL DEFAULT FUNC with visible default `@@BOBCAT_1.0` and matching nonhidden GNU versym index into the unique version definition. Reject weak, IFUNC, OBJECT, aliases, unversioned, single-@ and additional/default-version nodes. Exclude only the exact ABS version label and standard base definition, never count undefined imports. Audit each compat DSO against its separate inventory. Walk tracked, generated and packaged files, including untracked source inputs. `Cargo.toml` belongs only below `bindings/rust/`, `go.mod` below `bindings/go/`, `pyproject.toml` and `setup.py` below `bindings/python/`. Check normalized case, realpaths and symlinks. No exception for demos or benchmarks.


### 7.3 `scripts/verify_perf_gates.py`

Support the two invocation forms in 7.1, `--self-test` and `--selftest-only`. Require both results directories for a comparison. `--max-regression-pct` takes an exact decimal in `[0,5]`. The signed main bundle supplies the default grid and floors. Explicit files must be identical or approved stricter successors. Reject duplicate options, environment overrides and partial or mixed modes. Source-only success is insufficient for release.

#### Source, build and reachability

- Require exactly one literal column-zero anchor heading and rules heading in `AGENTS.md`. Pin bytes, order, exact bullets, numeric fields and boundaries against `scripts/anchor.json` plus the independently signed copy. Search raw and rendered text for hidden or duplicate headings. Compare the C AST, layout probes, maps, manifest paths, effective CMake targets, flags and archive members against sections 2 and 4. Reject unbuilt production files and conditional build omissions on either host. Instantiate every expected source × legal tier pair exactly once.
- Generate `scripts/reachability.json` entries `(public_root,profile,feature,slot,byte_offset,type,tier,callee,positive_fixture)`. Check the ordered table against the **2, 10, 15, 21, 21** live slots by milestone. At M3+ require 21/21 per each of seven concrete tables, plus exercised Auto dispatch. Require populated, type-exact, live definitions and **at least one non-test production caller per documented fast path**. Exhaust the list of tier variants and wrappers, not only the slot names.
- Use the actual preprocessed production graph, compiler IR with debug types at the release optimization level, typed table offsets through SSA loads/PHIs, relocation targets and final linked call sites. Follow direct calls and all feasible indirect targets from the public entry points. Check header, object and linked addresses agree with the layout. Match release branches to positive fixtures by a separate trace run against the hooks-off ELF. A registration, address taken, benchmark invocation, dead function, constant-false branch or debug-only path counts zero. Reject unproved dynamic offsets and unmatched clones. Test a signal that reaches each claimed branch and a negative neighbor. Classify every forwarding path.
- Track stores through aliases to all public outputs. Require successful validation on all paths to any output store. For soft decode require immutable staging and dominating bound evidence for the exact copied bytes, all profile checks, successful `bobcat_verify` and `accepted==1`. Check batch completion dominates the first output store. A wrapper or indirect store with unresolved effects fails. Pair this structural audit with the write traps in 7.5. Require actual use of every threshold and policy bit. Inject a failing verification into the test build and confirm zero writes. Compare hot object bytes against the ISA audit manifest in 7.2.

#### Canonical result records

`bench/grid.json` is an **enumeration**. Expand section 5 through the exit milestone before collecting data. Pin one record per legal combination, including scope K/A, primitive, profile ID and variant, exact geometry, mode, decoder budget, trial/load class, noise law, reference, candidate, host, compiler, tier, cache state, batch and specific fixture set. Represent each as sorted-key UTF-8 JSON with integer numbers, no whitespace, no duplicate keys and closed vocabularies. `cell` is the lowercase SHA-256 of this record **excluding** the implementation, revision, seed split and repetition. Use distinct cells for different ISA selectors. `pair` names the approved rival or longitudinal pairing with the same semantic workload. Resolve the actual dispatched tier separately. The grid fixes every allowed implementation and repetition per cell. No result controls its own eligibility.

Use RFC 4180 CSV with these exact headers, comma delimiter, UTF-8 without BOM and one LF per record. Text fields use ASCII alphanumerics and `._+-` only. No embedded line breaks, whitespace, blanks, comments, exponents, NaN, Inf, signed zero, formulas or locale formats. Count fields are unsigned decimal integers, signed fields explicit decimal integers, digests 64 lowercase hex. Use `none` for an inapplicable text field and zero only where the schema registers it. `sha` is a full source revision from the lock. Every row is raw evidence, never a precomputed pass bit or a claimed speedup.

```text
latency.csv
cell,pair,impl,sha,host,compiler,selector,active,scope,profile,batch,cache,block,position,jobs,ns,cycles,input_bits,bytes_out,p99_ns,cpu,migrations,switches,irq_ns,temp_mc,clock_khz,input_hash,output_hash,trace_hash
quality.csv
cell,pair,impl,sha,split,seed_hash,snr_cdb,shard,frames,correct,rejected,wrong,acks,false_acks,tx_bits,rounds,input_hash,decisions_hash
alarms.csv
cell,impl,sha,split,law,seed_hash,shard,attempts,looks,accepts,ack_accepts,unverified,fa_bits,calibration_id,input_hash,decisions_hash
golden.csv
cell,impl,sha,selector,active,binding,fixture_set,cases,ok,rejected,errors,mismatches,stores_on_error,allocations,input_hash,oracle_hash,observed_hash
```

`block,position` are zero-based. `jobs` counts complete invocations of the specified batch, `ns,cycles,input_bits,bytes_out` are positive interval totals for successful jobs. Reject-only traces have zero bytes out. `p99_ns` is the nearest-rank job time from the paired raw trace. `snr_cdb` is signed hundredths of a dB. For quality require `correct+rejected+wrong=frames` and `false_acks<=acks<=frames`. For alarms `attempts` counts independent full decision budgets, `looks` is the frozen cap per attempt and `accepts` counts attempts with any acceptance. For goldens `ok+rejected+errors=cases` partitions actual statuses, including expected negative fixtures. Compare full canonical streams to signed oracles, including unchanged sentinels.

`results/provenance.json` binds all CSV hashes, individual trace and decision shards, grid, floors, profile/calibration and competitor locks, seed ranges, split, tree, dirty state, toolchain, flags, binary digests, host serial, CPU model, microcode, firmware, kernel, scheduler, IRQ placement, NUMA node, cache geometry, clocks, idle log and signed reviewer identity. Require a clean candidate build and a detached QA signature over the canonical manifest. Verify every digest by reading the referenced bytes. Require exact equality to expected key sets in **both directions**, including unique shard ranges. Detect duplicate input trials across cells unless explicitly paired. Reject unknown implementations, missing rivals, wrong configurations, mixed revisions, stale profiles, zero-length measurements, impossible counts and counterfeit or untraceable priors. Recompute counts, medians, FER, gains, confidence limits, quantiles and ratios from the raw records.

#### Pinned collection and ratchet

1. Use Linux, a single worker and fixed affinity. On 9980X choose the lowest physical core number on the second L3 domain in increasing kernel cache-ID order. Reserve its SMT sibling idle or offline. Pin the process and first-touch pages on the local NUMA node. On both Pis pin CPU 3, leave CPUs 0–2 for housekeeping. Move IRQs off the target. Fix clocks (Zen 3.2 GHz all-core reference, boost disabled, Pis as in 5.2), use the performance governor, active cooling and no throttling. Record actual effective frequency within 1%, pin topology, memory configuration and BIOS per host. Approve any host change via a side-by-side baseline rerun.
2. Require 10 consecutive seconds below 1% non-idle on the target and sibling and below 5% aggregate background utilization. Pre-fault storage. Check affinity, page faults, interrupts, wall and thread CPU time, scheduler switches and hardware frequency per block. Require no migrations, competing work, faults, throttling or involuntary switches and at most 0.1% IRQ time. Invalidate the **whole paired block** for a logged infrastructure violation, retain its trace and replace at most twice per cell. More violations block the run. A slow valid run stays in the data.
3. Use the same pinned random nonzero corpus on both sides. For hard RS distribute distinct symbol errors at the radius, plus separate clean, one-error, all-erasure and mixed boundary cases. Include `B=1,2,7,8,15,16,31,32,63,64,65,127,128,4096` where legal. Repeat acceptance, uncorrectable and unverified paths independently. Record cold and warm cells separately. Warm means scratch and data primed and a rotating corpus of at least 64 distinct jobs after 1 s warm-up. Cold means first use of a prepared instance and disjoint inputs after touching a buffer twice last-level cache size, eviction outside the timed interval. Attribute construction, setup and marshaling to distinct registered cells. Time public calls from entry through output commit. Consume outputs after timing via a checksum and compiler barriers. No hoisting, constant fixtures, zero-codeword shortcuts or timer subtraction.
4. For each pair use 15 blocks, each with four runs in ABBA order on even blocks and BAAB on odd blocks. A is the signed baseline or named incumbent. B is the candidate. Fix iteration counts from a separate pilot to at least 100 ms accumulated timed work per run and at least 1024 jobs, same counts for the pair. Use `CLOCK_MONOTONIC_RAW` with serialized cycle counters and an independent per-job tail trace of at least 10,000 jobs per side. Never substitute cycles for elapsed time. For each side take total ns divided by total jobs for its two runs in a block, then the median over blocks. Compare paired ratios by their median too. Require median absolute deviation divided by median at most 2% for each warm side. Cold and p99 comparisons have their own noise gate against the same pinned cell.
5. Check absolute 5.2 limits on the stated warm cells, all section 5.3 ratios and minimum **1.00x** versus every fastest matched primary incumbent. Require both ratio of medians and median paired ratio to pass. No averaging over lengths, ISAs, CPUs or successes. Require candidate latency and p99 at most 1.05 times both pinned main and the retained approved best for each comparable cell, throughput at least 0.95 times both. Compute from unrounded integer totals by cross multiplication. The 5% noise allowance never relaxes absolute floors or the incumbent win. Record colder cases and size tails against their own ratchet. M4 includes all binding crossings, including return conversions.
6. Reuse paired release fixtures against pinned main for non-regression, then run fresh independent release seeds. Gate A and K separately. Require no increase in paired FER at any registered point, no worse fitted crossing, undetected-error count or confidence ceiling, all section 5.4 gains and absolute limits, zero forbidden alarms, zero cross-ISA deltas. A quality improvement cannot buy slower latency or a weaker null model. Advance the retained baseline only for independently reproduced improvements, elementwise toward stricter limits. A harness, platform, model or competitor change requires signed dual runs and preserved historical cells.


### 7.4 `scripts/verify_patent_clean.py`

The **HARD PATENT BAN** is a project exclusion rule. A clean scan certifies the specified policy checks. It gives no legal clearance or guarantee about unnamed claims.

Support `--source-dir . --build-dir build --require-elf`, repeated `--elf PATH` for additional objects, `--self-test` and `--selftest-only`. A source-only developer scan may diagnose a change, never satisfy pre-push. No generic exclusion regex, ignore-file switch, inline waiver, optional scanner failure, path traversal or warning-only exit.

1. **Inventory.** Take the union of tracked files, untracked inputs, generated code and tables, actual compiler/file dependencies, packaged contents, dependency names and lock entries, CMake commands and response files, scripts, headers, imports, bindings and documentation. Include comments, tests, examples, strings, filenames and build configuration. Traverse the actual source tree without following links out of the approved tree. Inspect archives member-by-member. Use the signed toolchain inventory for system headers and runtimes. Apply the scanner to third-party code linked or distributed with the product. Benchmark-only upstream source stays external, content-locked and unlinked to Bobcat. The adapter, command lines, names and final comparison ELFs remain in scope. Reject unknown file types or binary blobs lacking a pinned format parser and digest.
2. **Normalization.** Preserve source byte offsets. Decode strict UTF-8, normalize NFKD, strip combining marks, map dotless `ı` to `i`, case-fold and test ASCII and confusable skeletons. Reject hidden direction changes and invisible separators. Also inspect original ASCII case and identifier boundaries before folding. Split punctuation, digits, camel transitions, acronyms and underscores. Check individual tokens and concatenations of up to eight adjacent tokens across separators. Reassemble escaped identifiers, continued lines, adjacent string literals and macro-pasted identifiers. Scan preprocessed outputs and parsed AST linkage names as well. Apply strict code rules to examples inside Markdown, including nested fences and inline code.
3. **Denied families.** In compact identifiers, expanded names and algorithm phrases reject `grand`, `orbgrand`, `sgrand`, `sogrand`, `grandab`, `grandmo`, `grandsoft`, `grandmarkov`, `landslidegrand`, `polar`, `capolar`, `5gnrpolar`, `nrpolar`, `arikan`, `cascl`, `raptorq` and derivatives. Include `Guessing Random Additive Noise Decoding`, `ordered reliability bits` combined with noise guessing and `polarization adjusted convolutional`. Reject standalone `PAC` case-insensitively as a source word, path or identifier component, spelled-out `P-A-C`, and compact `pac` joined to `code,coder,codec,decode,decoder,encode,encoder,list,conv,fec,search,trellis,simd` or a number on either side. Reject NR base graph labels `BG1,BG2,BaseGraph1,BaseGraph2` and 3GPP/NR LDPC table imports. Prefixes such as `CA-` and suffixes such as `_experimental` never sanitize a hit.
4. **Disambiguation.** `pac` is a component test, not an unrestricted three-letter substring. `pack,packed,packet,packing,capacity,space,workspace` are ordinary complete words. `pack_pac_decode` still fails. Ordinary unfenced prose alone may use the exact words `bipolar,polarization,polarisation` when the surrounding sentence contains none of `code,decoder,encoder,construction,channel,transform,adjusted,convolutional,5g,nr` after folding. A technical phrase matching rule 3 always wins. Production names with `polar` anywhere, even `bipolar`, fail. A policy example which documents a forbidden token must be pinned as in rule 5. Never use a substring exemption or an entire-directory allowlist.
5. **Pinned text.** Only denylist definitions, negative scanner inputs and individual historical research, governance or design passages describing exclusions may carry literal hits. Bind every permitted occurrence in `scripts/patent_policy.json` to exact repo-relative path, byte start and length, matched token, lexical class, SHA-256 of the full enclosing passage, rationale and external QA approval digest. Restrict scanner self-data to declarative negative strings, no executable implementation. Validate this manifest against the external approved digest, require every entry consumed exactly once and reject stale or shifted matches. No allowance in production code, generated kernels, link inputs, installed headers, tests implementing algorithms or compiled names. Generate negative ELF fixtures only in the isolated self-test, which must reject them.
6. **Compiled check.** Parse `.symtab` and `.dynsym` including defined, undefined, local, hidden, weak, imported, aliased, mangled, versioned and clone names of every object, archive member, DSO and linked ELF from 7.2. Test raw names and demangled forms, before and after normalization. Also inspect section names, string tables, printable constant strings, DWARF source names, dependency names and final packaged modules. Resolve archive and debug provenance. Stripping before audit, an empty parse, missing object, disassembler failure or unresolved name is a hard failure.
7. **Semantic check.** QA traces every search generator. Permit algebraic error/erasure solves, the declared symbol/bit Chase variants, information-set test patterns with re-encoding, and trellis paths. Reject a renamed reliability-ordered additive-noise search against an unconstrained whole-word membership oracle, blind CRC-only flip enumeration or any excluded code construction. Require the registered algorithm, graph provenance and bit-level oracle, even if no lexical hit occurs. Emit file, offset, normalized family, artifact hash and disposition for each finding. Any uncovered finding, unresolved semantic review, policy drift or failed negative test gives a nonzero exit.

Minimum scanner fixtures include mixed-case identifiers, dash/underscore variants, accented names, ASCII escapes, macros, split tokens, nested Markdown, a misleading benign prefix, one local ELF label, a weak alias, a mangled template, a duplicate archive member and a stripped object. Positive controls include ordinary packet packing, workspace capacities, the two optical words in benign prose and an intact pinned ban paragraph. Moving that paragraph, extending it with code or changing one byte of its match record must turn the control red.


### 7.5 Adversarial #613 test and review matrix

Independent QA first freezes `grid`, model assumptions, harness, negative controls and the proposed diff's scope, then reproduces from a clean checkout. **Pillar 0 is spec fidelity and non-regression.** Begin every review with the anchor, compiled reachability, before/after tables for every applicable gate and a direct attempt to falsify the strongest claim. A patch-local green unit test cannot close that review.

For error paths seed every buffer with independently reproducible nonzero bytes. Place its first and last legal byte next to separate guard pages in two runs. For inputs that must fail, protect output pages read-only before calling, including reports, state, sizes and ACKs. For success cases instrument and bound all writes and test complete unused suffixes. Set read watchpoints or use poisoned shadow memory on inaccessible padding. Test-only setup may allocate and protect memory **outside** the hot interval. Re-run with exact-length allocations under sanitizers. Compare before/after bytes and the store trace, including single-byte speculative writes later undone.

| Due / surface | Fixed adversarial families | Required observation |
|---|---|---|
| M0 ABI and arenas | Every pointer null in turn, ABI ±1, struct size ±1, padding selectors, nonzero reserves, bad flags, lengths `0,1,max-1,max,max+1,SIZE_MAX`, checked product overflow, every offset 1..63, exact arena and one byte short, 1-byte overlaps at either end and nested metadata aliases | First validation status from 2.3, exact capacity honored, no cross-range read, allocation or output store on failure |
| M0 arithmetic | Exhaust int8 and int16, min negative repeated, alternating extrema, all zero, both signs of every RNE half-case, scale 1 and 262144, Q20 inconsistent pair, largest eligible count, LSE gap 0, 1 and the last table boundary ±1 | Exact high-precision enclosures, same tie and clamp flags in each lane, no signed overflow, invalid scale fails |
| M0 gate | `L=0,1,2,63,64,65`, one absent candidate, unordered index, inverted interval, duplicate word, all-invalid list, hidden equal-cost winner, omitted mass one unit above and below decision, each required check missing singly, stale calibration, mismatched cap or prior | Invalid structure fails, repeated paths deduplicated before scoring, equality cannot conceal a tie, no omitted competitor dropped |
| M0 thresholds | Inject exact fixed-point sufficient statistics at `F+J` and `b` and ±1 Q16 unit, vary looks through powers of two, set `R=0`, double-count one reference or CRC in a negative harness | Equality follows section 3.1, no unearned evidence, every embedded reject leaves reports unchanged |
| All soft paths | Full null grids from 5.4, random and triggered noise, zero data with strong pilots, genuine pilots with inconsistent payload, a CRC-valid near-codeword with a stronger competitor and exactly equal midpoint likelihoods | Zero unverified deliveries. Reject missing evidence and ties. Report wrong accepts on signal separately. A deliberately transmitted legal alternative can pass FEC and must never be labeled authenticated |
| M1 RS | Every field and both CCSDS bases, odd and even parity, shortening extremes, `2t+e=r-1,r,r+1`, clean declared erasures, root in discarded pad, duplicate shim offsets, last lane fails in `B=4096`, identical candidates in 64 lanes | Within radius recover exactly, out of radius never promise recovery, any success passes all required checks. No partial batch commit |
| M1 optical | Flip ECC 200 parity order, long QR block boundary, swapped header bit order, masked versus unmasked format, legal versus reserved versions, two copies with equal opposite signs, glare masks 0,1,160,192,193, singular erasure matrix | Reject invalid geometry, ambiguous solve or unresolved header. No partial output from a failing block |
| M1 short | Golay exhaustive leaders plus all weight-four patterns on the zero word, wrong POCSAG extension and near sync, BT HEC wrong UAP, dirty fill, invalid DUID, swapped TC parity complement | Radius-four Golay input cannot be hard corrected, soft matches independent ML with tie policy, no invented profile fallback |
| M2 trellis | Empty puncture, period 64, missing tail, maximal valid block, byte-lane overflow, all-equal paths, circular origin mismatch, fixed vector with open survivor, best path on fourth pass, CRC-valid later path, interleave mismatch | Full traceback matches legal oracle, no early circular assertion, no spliced CCSDS output or CRC-only delivery |
| M2 OSD and lines | Repeated matrix rows, dependent first columns, nonzero padding, tied pivot reliabilities, equality at every stopping bound, Gray-shell boundary, bad FM0 phase, all Miller states and both initial levels | Full-rank inverse and re-encode identities, no false ML certificate, unpruned small-code exhaustive agreement, valid list order |
| M3 LDPC | Valid syndrome with bad outer check, wrong MSK permutation, all-zero signs, unique and repeated check minima, full saturation, CRC folding twice, order out of range, truncated adjacency, 2580-bit final limb, 8192-bit DATAC1, wrong DATAC4 fill | Match signed tables after every scalar sweep. Reject structural errors. BP convergence alone never commits |
| M3 QRN | Zero residuals, all minima, 4/9 and 5/9 corrupted pilots, center-only impulses, blank threshold ±1, common-mode sign changes, heavy tails, two-state bursts, spectral nulls and correlated repeats | Bounded monotone output at fixed pilots, exact integer variance and erasure decision, honest null-model selection and section 5.4 gains |
| M3 IR and ACK | Each lift/rate, all legal repeats, empty history, skipped RV, stale/wrapped tuple, duplicate accepted RV, forged descriptor, wrong policy, mid-combine failure, wrong trusted byte at every position, NAK passed as ACK, valid wrong payload with matching CRC | No duplicate evidence or failed-state writes, exactly one permitted combine transition, **zero wrong ACKs**, no ACK through control encoder |
| M3 ADS-B | No opt-in, one opt-in, parity overlay, wrong DF, unconfirmed track, forged valid ICAO, disturbed preamble, interference plus aligned pulse train, intervals at both ends of width 16 and 17, weight-six ambiguity split into two triples | Opt-in at both sites, reject underspecified repairs. No blind triple correction. At least 30 million trials, actually 60 million per elevated cell with zero accepted under its null law |
| M3 BLE / RFID | Flip AA, CI, S, channel index, whitening phase, TERM1/2, seed or one final chip. EPC wrong PC length, XI, residual, Query opcode, overlapping tag bursts, naked RN16 | Only supported framing and original-coordinate verified words pass. Noise-damaged valid fields may recover. No forced AA, CRC-5 rescue or acceptance without independent acquisition |
| M4 distribution | Vary endianness in fixtures, shared/static consumers, downlevel CPU masks, immutable context contention, undersized foreign buffers, moving collectors, noncontiguous and read-only Python spans, stripped packaged binaries | All supported bindings reproduce the C result bytes, no borrowed pointer escapes, no unsupported instruction or implicit payload copy |


#### Dynamic gates and sign-off

- Run GCC and Clang debug and optimized CTest on both hosts, GCC and Clang ASan+UBSan at `-O1 -g -fno-omit-frame-pointer -fno-sanitize-recover=all`, and separate Clang TSan builds. Require no leaks, races or suppressed reports. Run 64 synchronized workers × 10,000 operations alternating independent contexts and a shared **immutable** context, distinct arenas and exclusive HF state. Include first dispatch races. The production ISA and timing audits always use normal hooks-off release binaries.
- Build one `LLVMFuzzerTestOneInput` per module directory from `tests/{m}/fuzz.cpp` with `-fsanitize=fuzzer,address,undefined`. Decode a bounded wire description into owned aligned buffers. Keep invalid spans representable without undefined test code. Seed all branch-specific fixtures and valid and failing transactions. At each milestone require 100,000 executions per active target and at M4 at least 1,000,000 per target on each architecture, plus a separate 100,000 stateful sequences of 1–64 operations for HARQ. Cover every documented status and every decision branch in validation, verification, combine and commit. Timeouts, OOM, nondeterminism, crashes and unreplayed minimized cases block. Preserve each finding as a regression fixture.
- Mutate the harness inputs in isolation. Add an unused slot, move a call into an inactive branch, lower a floor, reverse a comparison, delete the slowest batch, duplicate a trial shard, change an incumbent, forge a SHA, add one false alarm, relax preprocessor flags, insert one forbidden symbol, spill a vector, hide a version export, break a link and admit a proof. Every mutation must independently force nonzero exit. Test one valid release bundle first so an always-failing script cannot pass.
- Independent QA records `review=613, milestone, candidate_sha, main_sha, anchor_sha256, grids_sha256, artifact_sha256, build_ids, host_ids, seed_ranges, before_after, confidence_limits, reachability, proof_count, math_counts, findings, approved_deltas, reviewer, utc, verdict, signature` in the signed evidence bundle. Each field points to immutable data. Require a reproduced clean build, a numerical assessment for each primary cell and a reviewer distinct from the patch and benchmark authors.
- **Automatic P0 HOLD** on missing evidence, tool failure, weakened guard, unreviewed drift, dead fast path, unaccounted search, unverified commit, forbidden symbol or algorithm, API discrepancy, instruction leak, spill, heap access, false ACK, observed gate failure, parity delta, quality regression, speed loss, incomplete proof obligation or math rendering error. Block the release and unpushed change. Supply a minimal reproducer, affected cells, raw ranges and a corrective proposal. Re-run the entire affected grid and the cumulative milestone after repair. Never edit the baseline to erase a failure. Only an explicit user-approved specification change can change a requirement.

### 7.6 GitHub and proof hygiene

Port the portfolio `verify_github_math.py` behavior. Accept one or more files or product directories, `--mathjax-dir DIR` and local diagnostic `--skip-api`. Check links, delimiters and raw source first. Compare a source inventory of protected inline and display equations to live GitHub GFM renderer bodies, including count, order and display class. Reject lost equations, nested tags, plain code leaks, raw math tokens, missing API markers, truncated HTML or API errors. Compile every recovered expression under the strict portfolio MathJax v3 package set with error masking disabled. Require **0 local / 0 GFM / 0 TeX errors** and all stages executed. The source inventory distinguishes literal code examples. A skip or a renderer count of zero for a mathematical document is no release pass.

Require `README.md` to name the supported inputs, exact version, licensing, limitations and a real minimal C99 example. `BENCHMARKS.md` identifies each CPU, actual flags, clocks, corpus, competitor commits, scope, units, uncertainty and provenance. `math.md` gives the model and maps the chapters. `math_details.md` connects definitions, bounds and counterexamples to the 64 theorem IDs. `code_math.md` records integer domains, maps, instruction conventions, saturation and gate-to-source correspondence. Each `docs/math/*.md` chapter has a worked wire example, a failure case and its test identifiers. Charts derive only from verified CSVs and show K, A and uncertainty separately. Reconcile counts against `comparator.json` and the independent Lean audit before publishing.


## 8. First implementation check

Run this from the repository root with Python 3, GCC, Clang and GNU binutils. It reads only the named plan. It stages the proposed files under a temporary directory, checks both language modes, links inert probe definitions through the **literal** map and verifies the ledger. Probe functions are deliberately unusable as decoders. Delete no project files and never install the probe. For the actual M0 change take the contents of the three fences in sections 1, 2.1 and 2.2, keeping the terminal newline.

```bash
python3 -B - <<'PY'
from pathlib import Path
from tempfile import TemporaryDirectory
import re
import subprocess as sp

doc = Path("docs/plans/BOBCAT_ROADMAP.md").read_text(encoding="utf-8")

def extract(tag, width=3):
    fence = chr(96) * width
    start = "\n" + fence + tag + "\n"
    assert doc.count(start) == 1
    return doc.split(start, 1)[1].split("\n" + fence + "\n", 1)[0] + "\n"

agents = extract("markdown", 4)
header = extract("c")
script = "BOBCAT_1.0 {" + doc.split("\nBOBCAT_1.0 {", 1)[1].split("\n" + chr(96)*3, 1)[0] + "\n"
declarations = re.findall(r"^BOBCAT_API [^;]+;", header, re.M)
names = [re.search(r"(bobcat_\w+)\(", d)[1] for d in declarations]
assert len(names) == len(set(names)) == 50
assert names == re.findall(r"^    (bobcat_\w+);", script, re.M)
assert agents.count("### Repo Spec Anchor") == 1
ids = re.findall(r"^\| (\d\d) \x60([a-z0-9_]+)\x60 \|", doc, re.M)
assert [int(i) for i, _ in ids] == list(range(1, 65))
assert len({n for _, n in ids}) == 64

with TemporaryDirectory(prefix="bobcat-spec-") as d:
    root = Path(d)
    for name, data in [("AGENTS.md", agents), ("include/bobcat/bobcat.h", header),
                       ("src/bobcat.map", script)]:
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(data, encoding="utf-8")
    for cc, lang, std in [("gcc","c","c99"), ("clang","c","c99"),
                          ("g++","c++","c++20"), ("clang++","c++","c++20")]:
        sp.run([cc, "-x", lang, "-std=" + std, "-pedantic", "-Wall", "-Wextra",
                "-Werror", "-Wpadded", "-fshort-enums", "-fsyntax-only",
                "include/bobcat/bobcat.h"], cwd=d, check=True)
    probe = '#include "include/bobcat/bobcat.h"\n'
    for decl in declarations:
        ret = ("nullptr" if "char *" in decl else
               "BOBCAT_ERR_INTERNAL" if "bobcat_status_t bobcat_" in decl else
               "BOBCAT_ISA_SCALAR" if "bobcat_isa_t bobcat_" in decl else "0")
        probe += decl[:-1] + " { return " + ret + "; }\n"
    (root / "probe.cpp").write_text(probe, encoding="utf-8")
    sp.run(["g++", "-std=c++20", "-fPIC", "-shared", "-fvisibility=hidden",
            "-fno-rtti", "-fno-exceptions", "-fno-lto", "probe.cpp",
            "-Wl,--version-script=src/bobcat.map,--no-undefined-version,-z,defs",
            "-o", "probe.so"], cwd=d, check=True)
    dyn = sp.check_output(["readelf", "--dyn-syms", "-W", "probe.so"], cwd=d, text=True)
    found = re.findall(r"FUNC\s+GLOBAL\s+DEFAULT\s+\d+\s+(\S+)", dyn)
    assert sorted(found) == sorted(n + "@@BOBCAT_1.0" for n in names)
print("C99 and C++20 OK, 50 versioned functions, 64 distinct theorem IDs")
PY
```

Then run the local and full document checks.

```bash
python3 -B /home/catid/wave3/serval/bench/scripts/verify_github_math.py --skip-api /home/catid/wave3/bobcat/docs/plans/BOBCAT_ROADMAP.md
python3 -B /home/catid/wave3/serval/bench/scripts/verify_github_math.py /home/catid/wave3/bobcat/docs/plans/BOBCAT_ROADMAP.md
```

The first executable milestone ends only after independent verifier-oracle agreement, the M0 alarm and speed cells, real hooks-off dispatch, the four initial proofs and the negative harness tests. Record every later change against the same frozen interface and evidence definitions.

