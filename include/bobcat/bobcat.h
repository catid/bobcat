/*
 * Bobcat (BOBCAT_2.0) — Short-frame soft-decision FEC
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
 * BOBCAT_2.0 clean-slate caller contract
 * --------------------------------------------------------------------------
 * All pointers are borrowed. A context and a compiled plan are immutable after
 * successful init and safe to share concurrently across threads. Zero-init (`= {0}`)
 * or C99 designated initializers (`{ .graph = BOBCAT_LDPC_FT8, .iterations = 25u }`)
 * are the starting point for every configuration struct before populating any
 * required wire-format fields; zero-valued decoder-local effort fields (`soft_mode`,
 * `algorithm`, `iterations`, `list`, `half_iterations`, `chase_bits`) automatically
 * select calibrated defaults (`GMD_CHASE`, `ML`, `25`, `1` [`32` on `CCSDS_RS`], `8`, `4`).
 * ABI compatibility is checked once via `bobcat_context_init`. Arrays count records except ro/rw spans (bytes) and
 * llr spans (samples). A missing optional span is `{ NULL, 0 }`. Pack
 * chronological bits MSB first (`bit 0` -> mask `0x80`) with low pad bits zero.
 *
 * Sign convention: signed `log2(P(bit = 0) / P(bit = 1))` (+LLR favors bit 0,
 * -LLR favors bit 1). Width 8 is symmetric Q3 (`[-127, +127]`, `-128` clamped
 * to `-127`); width 16 is symmetric Q8 (`[-32767, +32767]`, `-32768` clamped
 * to `-32767`). Single-word `rx.data` and all `rx.reference` spans accept up to
 * `BOBCAT_MAX_OBSERVATIONS` (`65,536`) samples; `bobcat_short_decode_batch`
 * accepts aggregate `rx.data` of `looks * obs_bits` samples for `looks *
 * pol_mult <= 1,048,576` (`pol_mult = 2` with `BOBCAT_SHORT_FLAG_POLARITY_INVARIANT`,
 * capping `looks <= 524,288`; `effective_looks = max(rx.policy->looks, looks *
 * pol_mult)`, `rx.reference.count <= 65,536`). `bobcat_llr_i16` accepts
 * arbitrary byte alignment safely.
 *
 * Writable ranges do not overlap any other argument. On any decoder error or
 * rejection, caller decoder output buffers and decoder result structs remain
 * byte-identical; only disposable workspace may change, and post-rejection or
 * per-word batch failure diagnostics can be queried from workspace via
 * `bobcat_workspace_soft_diag` and `bobcat_workspace_hard_diag`. On `BOBCAT_OK`
 * every soft decoder has re-encoded and verified the exact bytes it commits.
 * Standalone `bobcat_verify` returns `BOBCAT_OK` and writes `out` whenever
 * posterior evaluation completes; always inspect `out->accepted != 0u` before
 * acting on `out->winner`.
 * -------------------------------------------------------------------------- */

#define BOBCAT_VERSION_MAJOR            2u
#define BOBCAT_VERSION_MINOR            0u
#define BOBCAT_VERSION_PATCH            1u
#define BOBCAT_ABI_VERSION              0x00020000u
#define BOBCAT_WORKSPACE_ALIGN          64u
#define BOBCAT_MAX_WORDS                4096u
#define BOBCAT_MAX_CANDIDATES           64u
#define BOBCAT_MAX_OBSERVATIONS         65536u
#define BOBCAT_LOG_ZERO                 INT64_MIN
#define BOBCAT_NO_INDEX                 UINT32_MAX
#define BOBCAT_EXPERIMENTAL_ADSB        0x00000001u
#define BOBCAT_GOLAY24_COSET_BALANCED   UINT64_C(0x0000000000208104)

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
    BOBCAT_ERR_OVERLAP                       = -10,
    BOBCAT_ERR_OVERFLOW                      = -11,
    BOBCAT_ERR_BAD_STATE                     = -12,
    BOBCAT_ERR_DUPLICATE                     = -13,
    BOBCAT_ERR_NEED_MORE                     = -14,
    BOBCAT_ERR_CALIBRATION                   = -15,
    BOBCAT_ERR_INTERNAL                      = -16,
    BOBCAT_ERR_ABI_MISMATCH                  = -17,
    BOBCAT_STATUS_PADDING                    = 0x7FFFFFFF
} bobcat_status_t;

/* 8 concrete ISA tiers + Auto runtime dispatch */
typedef enum bobcat_isa_t {
    BOBCAT_ISA_AUTO        = 0,
    BOBCAT_ISA_SCALAR      = 1,
    BOBCAT_ISA_SSSE3       = 2,
    BOBCAT_ISA_AVX2        = 3,
    BOBCAT_ISA_AVX2_GFNI   = 4,
    BOBCAT_ISA_AVX512      = 5,
    BOBCAT_ISA_AVX512_GFNI = 6,
    BOBCAT_ISA_NEON        = 7,
    BOBCAT_ISA_WASM_SIMD128 = 8,
    BOBCAT_ISA_PADDING     = 0x7FFFFFFF
} bobcat_isa_t;

typedef enum bobcat_codec_t {
    BOBCAT_CODEC_RS1B         = 1u,
    BOBCAT_CODEC_GOLAY_SHORT  = 2u,
    BOBCAT_CODEC_VITERBI_WAVA = 3u,
    BOBCAT_CODEC_MLSE         = 4u,
    BOBCAT_CODEC_OSD          = 5u,
    BOBCAT_CODEC_LDPC_HF      = 6u,
    BOBCAT_CODEC_VARA_HF      = 7u,
    BOBCAT_CODEC_ADSB         = 8u,
    BOBCAT_CODEC_BLE          = 9u,
    BOBCAT_CODEC_RFID         = 10u,
    BOBCAT_CODEC_TPC          = 11u,
    BOBCAT_CODEC_QR_MODEL2    = 12u,
    BOBCAT_CODEC_PADDING      = 0x7FFFFFFFu
} bobcat_codec_t;

#if defined(__GNUC__) || defined(__clang__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wpadded"
#endif

typedef struct bobcat_ro_t {
    const void *data;
    size_t bytes;
} bobcat_ro_t;

typedef struct bobcat_rw_t {
    void *data;
    size_t bytes;
} bobcat_rw_t;

typedef struct bobcat_llr_t {
    const void *data;
    size_t count;
    uint32_t width;
} bobcat_llr_t;

static inline bobcat_llr_t bobcat_llr_empty(void) {
    bobcat_llr_t s;
    s.data = (const void *)0;
    s.count = 0u;
    s.width = 0u;
    return s;
}

static inline bobcat_llr_t bobcat_llr_i8(const int8_t *data, size_t count) {
    bobcat_llr_t s;
    s.data = (const void *)data;
    s.count = count;
    s.width = (count == 0u && data == (const int8_t *)0) ? 0u : 8u;
    return s;
}

static inline bobcat_llr_t bobcat_llr_i16(const void *data, size_t count) {
    bobcat_llr_t s;
    s.data = data;
    s.count = count;
    s.width = (count == 0u && data == (const void *)0) ? 0u : 16u;
    return s;
}

typedef struct bobcat_context_t {
    uint32_t abi_cookie, requested_isa, active_isa, flags;
} bobcat_context_t;

/* Channel variance model for matched-filter sample quantization (sigma^2 in Q20). */
typedef struct bobcat_channel_model_t {
    uint32_t sigma2_q20;
} bobcat_channel_model_t;

typedef enum bobcat_check_flag_t {
    BOBCAT_CHECK_SYNDROME = 1u,
    BOBCAT_CHECK_CRC      = 2u,
    BOBCAT_CHECK_PARITY   = 4u,
    BOBCAT_CHECK_SYNC     = 8u,
    BOBCAT_CHECK_SYNTAX   = 16u,
    BOBCAT_CHECK_TRACK    = 32u,
    BOBCAT_CHECK_SESSION  = 64u,
    BOBCAT_CHECK_REENCODE = 128u
} bobcat_check_flag_t;

typedef enum bobcat_verify_flag_t {
    BOBCAT_V_H0               = 1u,
    BOBCAT_V_NP_PASS          = 2u,
    BOBCAT_V_FORNEY_PASS      = 4u,
    BOBCAT_V_CHECKS_PASS      = 8u,
    BOBCAT_V_TAIL_BOUND       = 16u,
    BOBCAT_V_COMPLETE         = 32u,
    BOBCAT_V_CALIBRATED       = 64u,
    BOBCAT_V_TIE              = 128u,
    BOBCAT_V_CLAMPED          = 256u,
    BOBCAT_V_FOLDED           = 512u,
    BOBCAT_V_EXPERIMENTAL     = 1024u,
    BOBCAT_V_ERASURE          = 2048u,
    BOBCAT_V_POLARITY_FLIPPED = 4096u
} bobcat_verify_flag_t;

typedef enum bobcat_null_model_t {
    BOBCAT_MODEL_SIGN      = 1u,
    BOBCAT_MODEL_REFERENCE = 2u
} bobcat_null_model_t;

/* BOBCAT_TAIL_CELL is reserved for internal cell-registered codec gates and is
 * rejected on standalone external bobcat_verify() calls. */
typedef enum bobcat_tail_mode_t {
    BOBCAT_TAIL_ANALYTIC = 1u,
    BOBCAT_TAIL_CELL     = 2u
} bobcat_tail_mode_t;

/* Start with bobcat_verify_policy_init(&pol).
 * Minimum looks requirements:
 * - RS1B soft decode (`words` batch): `looks >= words`
 * - LDPC_HF soft decode with `order >= 1`: `looks >= 2`
 * - VARA_HF session decode: `fa_bits >= 24`, `odds_bits >= 20`,
 *   `looks >= (k == 128 ? 8 : 4) * (5 - rate)`
 * - Short batch decode (`N` looks): effective looks is `max(policy->looks, N * pol_mult)`. */
typedef struct bobcat_verify_policy_t {
    uint32_t model, tail_mode;
    uint32_t llr_scale_q16, es_n0_q20, fa_bits;
    uint32_t odds_bits, looks, required_checks, calibration_id;
    int32_t log_h0_h1_q16;
} bobcat_verify_policy_t;

typedef struct bobcat_rx_t {
    const bobcat_verify_policy_t *policy;
    bobcat_llr_t data, reference;
} bobcat_rx_t;

typedef struct bobcat_candidate_t {
    int64_t log_mass_lo, log_mass_hi;
    uint32_t index, checked, failed, residual_rank;
} bobcat_candidate_t;

typedef struct bobcat_evidence_t {
    uint32_t flags;
    int64_t omitted_hi, reference_lo;
} bobcat_evidence_t;

typedef struct bobcat_verify_result_t {
    int64_t log_post_ratio;
    uint32_t accepted, candidate_count;
    int32_t pfa_bound_log2;
    uint32_t flags, winner, residual_rank;
} bobcat_verify_result_t;

typedef enum bobcat_result_kind_t {
    BOBCAT_ORIGINAL_VALID      = 1u,
    BOBCAT_ALGEBRAIC_CORRECTED = 2u,
    BOBCAT_SOFT_ML_CONFIRMED   = 3u,
    BOBCAT_SOFT_LIST_CONFIRMED = 4u,
    BOBCAT_ERASURE_RECOVERED   = 5u
} bobcat_result_kind_t;

/* Hard bounded-distance / erasure result (carries no soft posterior claim). */
typedef struct bobcat_hard_result_t {
    int32_t status;
    uint32_t kind, corrected, erased_used, failing_word_index;
} bobcat_hard_result_t;

/* Verified soft-decision result. */
typedef struct bobcat_soft_result_t {
    bobcat_verify_result_t verify;
    int64_t best_metric, second_metric;
    uint32_t kind, corrected, iterations, trials;
} bobcat_soft_result_t;

typedef enum bobcat_rs_basis_t {
    BOBCAT_BASIS_POLY       = 0u,
    BOBCAT_BASIS_CCSDS_DUAL = 1u
} bobcat_rs_basis_t;

/* `soft_mode == 0` selects `BOBCAT_RS_GMD_CHASE` during soft decoding and is
 * ignored by `bobcat_rs1b_encode` / `bobcat_rs1b_decode`. `BOBCAT_RS_BIT_ERASURES`
 * is supported exclusively on the Cimbar RS(155, 125) profile (`n = 155, k = 125,
 * polynomial = 0x11D, fcr = 1, prim = 1, basis = BOBCAT_BASIS_POLY`) and returns
 * `BOBCAT_ERR_UNSUPPORTED_PROFILE` on all other RS configurations. */
typedef enum bobcat_rs_soft_mode_t {
    BOBCAT_RS_GMD_CHASE    = 1u,
    BOBCAT_RS_BIT_ERASURES = 2u,
    BOBCAT_RS_GRAY_CHASE2  = 3u
} bobcat_rs_soft_mode_t;

typedef struct bobcat_rs1b_params_t {
    uint32_t n, k, polynomial, fcr, prim, basis, soft_mode;
} bobcat_rs1b_params_t;

typedef enum bobcat_short_profile_t {
    BOBCAT_SHORT_M17        = 1u,
    BOBCAT_SHORT_POCSAG31   = 2u,
    BOBCAT_SHORT_POCSAG32   = 3u,
    BOBCAT_SHORT_BT15       = 4u,
    BOBCAT_SHORT_BT_HEC     = 5u,
    BOBCAT_SHORT_TC63       = 6u,
    BOBCAT_SHORT_P25_NID    = 7u,
    BOBCAT_SHORT_DMR_QR16   = 8u,
    BOBCAT_SHORT_QR_FORMAT  = 9u,
    BOBCAT_SHORT_QR_VERSION = 10u
} bobcat_short_profile_t;

typedef enum bobcat_short_alg_t {
    BOBCAT_SHORT_ML    = 1u,
    BOBCAT_SHORT_CHASE = 2u
} bobcat_short_alg_t;

typedef enum bobcat_short_flag_t {
    BOBCAT_SHORT_FLAG_POLARITY_INVARIANT   = 1u,
    BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE = 2u,
    BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER   = 4u
} bobcat_short_flag_t;

/* - `algorithm == 0` defaults to `BOBCAT_SHORT_ML`.
 * - `uap` selects the 8-bit Bluetooth UAP on `BT_HEC` and must be `0` elsewhere.
 * - `BOBCAT_SHORT_TC63` encodes a 56-bit payload into a (63,56) BCH word followed
 *   by 1 zero filler bit (bit 63 = 0, matching the LSB of CCSDS `0x05` tail
 *   octet convention); set `BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER` in `flags`
 *   to ignore received wire bit 63.
 * - `copies` (`0` or `1` -> 1 copy; `2` -> 2 physical copies on
 *   `BOBCAT_SHORT_QR_FORMAT` / `BOBCAT_SHORT_QR_VERSION`): `copies = 2` scores
 *   the Bayesian `MODEL_SIGN` normalizer across all 30 or 36 individual
 *   observations before 32-bit LLR combining, whereas pre-summing via
 *   `bobcat_llr_accumulate` with `copies = 1` scores a 15- or 18-observation
 *   combined channel. */
typedef struct bobcat_golay_short_params_t {
    uint32_t profile, algorithm, uap, flags, copies;
    uint64_t coset_mask;
} bobcat_golay_short_params_t;

typedef struct bobcat_short_look_t {
    int64_t best_metric, second_metric;
    uint32_t corrected;
    uint8_t polarity_flipped;
} bobcat_short_look_t;

typedef struct bobcat_short_batch_result_t {
    bobcat_verify_result_t verify;
    int64_t best_metric, second_metric, llr_margin;
    uint32_t hypothesis_index, kind, corrected, effective_looks;
    uint8_t polarity_flipped;
} bobcat_short_batch_result_t;

typedef enum bobcat_termination_t {
    BOBCAT_ZERO_TAIL   = 1u,
    BOBCAT_TRUNCATED   = 2u,
    BOBCAT_TAIL_BITING = 3u
} bobcat_termination_t;

typedef enum bobcat_trellis_profile_t {
    BOBCAT_TRELLIS_RAW      = 0u,
    BOBCAT_TRELLIS_M17_LSF  = 1u,
    BOBCAT_TRELLIS_CCSDS_RS = 2u
} bobcat_trellis_profile_t;

typedef enum bobcat_line_code_t {
    BOBCAT_FM0    = 1u,
    BOBCAT_MILLER = 2u
} bobcat_line_code_t;

typedef struct bobcat_viterbi_wava_params_t {
    uint32_t constraint, data_bits, g0, g1, invert, termination;
    uint64_t puncture;
    uint32_t period, list, profile, interleave, start_state;
} bobcat_viterbi_wava_params_t;

typedef struct bobcat_mlse_params_t {
    uint32_t line_code, data_bits, m, list, last_level, last_bit;
} bobcat_mlse_params_t;

typedef enum bobcat_osd_profile_t {
    BOBCAT_OSD_CUSTOM  = 0u,
    BOBCAT_OSD_QR1H    = 1u,
    BOBCAT_OSD_QR2H    = 2u,
    BOBCAT_OSD_EBCH128 = 3u,
    BOBCAT_OSD_IL2P15  = 4u
} bobcat_osd_profile_t;

/* Opt-in sync-gated (`>= 32` nonzero post-scale reference observations) d_min analytic tail bound under
 * `BOBCAT_MODEL_SIGN` + `BOBCAT_TAIL_ANALYTIC`. Requires conditionally
 * independent post-sync payload noise signs (whitened/randomized payloads). */
typedef enum bobcat_osd_flag_t {
    BOBCAT_OSD_FLAG_DMIN_TAIL = 1u
} bobcat_osd_flag_t;

/* For preset profiles (`QR1H`, `QR2H`, `EBCH128`, `IL2P15`), `n` and `k` may be
 * left `0` (inferred from the preset) or set to the preset's exact `(n, k)`. */
typedef struct bobcat_osd_params_t {
    uint32_t profile, order, n, k, flags;
    bobcat_ro_t generator;
} bobcat_osd_params_t;

typedef enum bobcat_ldpc_graph_t {
    BOBCAT_LDPC_FT8          = 1u,
    BOBCAT_LDPC_MSK80        = 2u,
    BOBCAT_LDPC_MSK90        = 3u,
    BOBCAT_LDPC_FST101       = 4u,
    BOBCAT_LDPC_FST74        = 5u,
    BOBCAT_LDPC_TC128        = 6u,
    BOBCAT_LDPC_TC256        = 7u,
    BOBCAT_LDPC_TC512        = 8u,
    BOBCAT_LDPC_HRA56        = 9u,
    BOBCAT_LDPC_HRA112       = 10u,
    BOBCAT_LDPC_C2_128_256   = 11u,
    BOBCAT_LDPC_C2_256_512   = 12u,
    BOBCAT_LDPC_HRAB396      = 13u,
    BOBCAT_LDPC_H2064_516    = 14u,
    BOBCAT_LDPC_C2_1024_2048 = 15u,
    BOBCAT_LDPC_C2_4096_8192 = 16u,
    BOBCAT_LDPC_DATAC0       = 17u,
    BOBCAT_LDPC_DATAC1       = 18u,
    BOBCAT_LDPC_DATAC3       = 19u,
    BOBCAT_LDPC_DATAC4       = 20u,
    BOBCAT_LDPC_DATAC13      = 21u,
    BOBCAT_LDPC_C2_2020      = 22u
} bobcat_ldpc_graph_t;

/* `1 <= iterations <= 32` (or `0u` for default `25u`). */
typedef struct bobcat_ldpc_hf_params_t {
    uint32_t graph, iterations, order, fold_crc;
} bobcat_ldpc_hf_params_t;

typedef enum bobcat_vara_control_t {
    BOBCAT_CONTROL_WAVA = 1u,
    BOBCAT_CONTROL_EBCH = 2u
} bobcat_vara_control_t;

typedef enum bobcat_vara_rate_t {
    BOBCAT_RATE_7_8 = 0u,
    BOBCAT_RATE_3_4 = 1u,
    BOBCAT_RATE_1_2 = 2u,
    BOBCAT_RATE_1_3 = 3u,
    BOBCAT_RATE_1_4 = 4u
} bobcat_vara_rate_t;

typedef enum bobcat_hf_round_kind_t {
    BOBCAT_HF_DATA = 0u,
    BOBCAT_HF_NAK  = 1u,
    BOBCAT_HF_ACK  = 2u
} bobcat_hf_round_kind_t;

typedef struct bobcat_vara_hf_params_t {
    uint32_t k, rate, control, session, sequence;
} bobcat_vara_hf_params_t;

typedef struct bobcat_round_t {
    uint32_t kind, rv, repeat, session, sequence, k, rate;
} bobcat_round_t;

typedef struct bobcat_qrn_params_t {
    uint32_t symbols, tones, pilots, floor_q24, nominal_q24;
} bobcat_qrn_params_t;

/* Immovable 64-byte-aligned session state view. */
typedef struct bobcat_vara_state_t bobcat_vara_state_t;

/* Experimental Mode S / ADS-B requires two-key opt-in: `BOBCAT_EXPERIMENTAL_ADSB`
 * must be set in BOTH `bobcat_context_init(..., flags)` AND `bobcat_adsb_params_t.flags`
 * (otherwise encode/decode/plan_init return `BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED`). */
typedef struct bobcat_adsb_params_t {
    uint32_t flags, known_address, track_confirmed, burst_start, burst_bits;
} bobcat_adsb_params_t;

typedef struct bobcat_ble_params_t {
    uint32_t spreading, pdu_bits, access_address, crc_init, channel, list;
} bobcat_ble_params_t;

typedef enum bobcat_rfid_profile_t {
    BOBCAT_RFID_EPC   = 1u,
    BOBCAT_RFID_QUERY = 2u
} bobcat_rfid_profile_t;

typedef struct bobcat_rfid_params_t {
    uint32_t profile;
    bobcat_mlse_params_t line;
} bobcat_rfid_params_t;

typedef enum bobcat_tpc_profile_t {
    BOBCAT_TPC_128X128        = 1u,
    BOBCAT_TPC_128X128_CRC32C = 2u,
    BOBCAT_TPC_256X256        = 3u,
    BOBCAT_TPC_256X256_CRC32C = 4u
} bobcat_tpc_profile_t;

typedef struct bobcat_tpc_params_t {
    uint32_t profile, half_iterations, chase_bits, flags;
} bobcat_tpc_params_t;

typedef enum bobcat_qr_ec_level_t {
    BOBCAT_QR_EC_L = 0u,
    BOBCAT_QR_EC_M = 1u,
    BOBCAT_QR_EC_Q = 2u,
    BOBCAT_QR_EC_H = 3u
} bobcat_qr_ec_level_t;

typedef enum bobcat_qr_input_kind_t {
    BOBCAT_QR_INPUT_CODEWORD_LLRS = 0u,
    BOBCAT_QR_INPUT_GRID_LLRS     = 1u
} bobcat_qr_input_kind_t;

/* Self-describing `BOBCAT_QR_INPUT_GRID_LLRS` flags & upper bounds for `bobcat_qr_model2_decode_soft`:
 * - `version == 0` infers `1 <= version <= 40` from `rx->data.count == (17 + 4*version)^2`
 *   and, for `version >= 7`, soft-verifies both ISO/IEC 18004 `BCH(18,6)` version blocks.
 * - `BOBCAT_QR_FLAG_AUTO_FORMAT` soft-ML decodes both `BCH(15,5)` format strips to recover
 *   `(ec_level, mask_pattern)` and folds header posterior error bounds into the atomic
 *   multi-block union bound. Allocate `BOBCAT_QR_MAX_WORKSPACE_BYTES` (`704 KiB`) and up to
 *   `BOBCAT_QR_MAX_DATA_BYTES` (`2,956 B`, V40-L) when version/format are unknown ahead of time. */
#define BOBCAT_QR_FLAG_AUTO_FORMAT      0x00000001u
#define BOBCAT_QR_MAX_DATA_BYTES        2956u
#define BOBCAT_QR_MAX_WORKSPACE_BYTES   720896u

/* When `version == 0` or `BOBCAT_QR_FLAG_AUTO_FORMAT` is active on `bobcat_qr_model2_decode_soft`,
 * `report->verify.candidate_count == 1280u` and `report->verify.winner` packs the verified
 * `(version, ec_level, mask_pattern)` header hypothesis (`((version - 1) << 5) | (ec << 3) | mask`). */
static inline int bobcat_qr_unpack_winner(
    uint32_t winner,
    uint32_t *out_version,
    uint32_t *out_ec_level,
    uint32_t *out_mask_pattern) {
    if (winner >= 1280u) {
        return 0;
    }
    if (out_version) *out_version = (winner >> 5u) + 1u;
    if (out_ec_level) *out_ec_level = (winner >> 3u) & 3u;
    if (out_mask_pattern) *out_mask_pattern = winner & 7u;
    return 1;
}

typedef struct bobcat_qr_model2_params_t {
    uint32_t version, ec_level, mask_pattern, input_kind, soft_mode, flags;
} bobcat_qr_model2_params_t;

typedef struct bobcat_qr_model2_geometry_t {
    uint32_t dimension, total_blocks, group1_blocks, group2_blocks;
    uint32_t group1_n, group1_k, group2_n, group2_k, parity_bytes, remainder_bits;
    size_t total_codewords, data_bytes, expected_llr_count, workspace_bytes;
} bobcat_qr_model2_geometry_t;

/* Immutable precompiled codec plan handle stored in 64-byte-aligned caller arena. */
typedef struct bobcat_plan_t bobcat_plan_t;

typedef struct bobcat_plan_spec_t {
    uint32_t codec, flags;
    size_t batch;
    const void *params;
} bobcat_plan_spec_t;

/* Note: `bobcat_plan_init` deep-copies `*ctx` and `bobcat_osd_params_t.generator`
 * into `plan_storage`, so temporary parameter/generator buffers need not outlive
 * `bobcat_plan_init`. `bobcat_plan_decode` / `bobcat_plan_decode_soft` writes
 * `wire_bytes` for `BOBCAT_CODEC_RS1B` (`batch * n` corrected codeword bytes) and
 * `BOBCAT_CODEC_ADSB` (`14`-byte CRC-24 verified frame), and `data_bytes` for
 * all other codecs; use `bobcat_decoded_bytes(&geom)` to size generic Plan outputs. */
typedef struct bobcat_geometry_t {
    uint32_t codec, min_looks, mandatory_checks, max_batch;
    size_t data_bits, wire_bits, data_bytes, wire_bytes;
    size_t workspace_bytes, plan_bytes;
} bobcat_geometry_t;

static inline size_t bobcat_decoded_bytes(const bobcat_geometry_t *g) {
    if (g == (const bobcat_geometry_t *)0) {
        return 0u;
    }
    return (g->codec == (uint32_t)BOBCAT_CODEC_RS1B ||
            g->codec == (uint32_t)BOBCAT_CODEC_ADSB)
        ? g->wire_bytes
        : g->data_bytes;
}

static inline bobcat_plan_spec_t bobcat_plan_for_rs1b(
    const bobcat_rs1b_params_t *p, size_t words) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_RS1B, 0u, words, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_golay_short(
    const bobcat_golay_short_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_GOLAY_SHORT, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_viterbi_wava(
    const bobcat_viterbi_wava_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_VITERBI_WAVA, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_mlse(
    const bobcat_mlse_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_MLSE, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_osd(
    const bobcat_osd_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_OSD, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_ldpc_hf(
    const bobcat_ldpc_hf_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_LDPC_HF, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_vara_hf(
    const bobcat_vara_hf_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_VARA_HF, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_adsb(
    const bobcat_adsb_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_ADSB, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_ble(
    const bobcat_ble_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_BLE, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_rfid(
    const bobcat_rfid_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_RFID, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_tpc(
    const bobcat_tpc_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_TPC, 0u, 1u, (const void *)p };
    return s;
}
static inline bobcat_plan_spec_t bobcat_plan_for_qr_model2(
    const bobcat_qr_model2_params_t *p) {
    bobcat_plan_spec_t s = { BOBCAT_CODEC_QR_MODEL2, 0u, 1u, (const void *)p };
    return s;
}

#if defined(__GNUC__) || defined(__clang__)
#  pragma GCC diagnostic pop
#endif

typedef char bobcat_abi_checks[
    (sizeof(bobcat_status_t) == 4u && sizeof(bobcat_isa_t) == 4u &&
     sizeof(bobcat_codec_t) == 4u &&
     (sizeof(void *) == 4u || sizeof(void *) == 8u) &&
     sizeof(size_t) == sizeof(void *) &&
     sizeof(bobcat_ro_t) == 2u * sizeof(void *) &&
     sizeof(bobcat_rw_t) == 2u * sizeof(void *) &&
     sizeof(bobcat_llr_t) == 3u * sizeof(void *) &&
     sizeof(bobcat_rx_t) == 7u * sizeof(void *) &&
     offsetof(bobcat_rx_t, data) == sizeof(void *) &&
     offsetof(bobcat_rx_t, reference) == 4u * sizeof(void *) &&
     sizeof(bobcat_osd_params_t) == 16u + 3u * sizeof(void *) &&
     offsetof(bobcat_osd_params_t, generator) == 16u + sizeof(void *) &&
     sizeof(bobcat_plan_spec_t) == 8u + 2u * sizeof(void *) &&
     sizeof(bobcat_geometry_t) == 16u + 6u * sizeof(void *) &&
     sizeof(bobcat_context_t) == 16u && sizeof(bobcat_channel_model_t) == 4u &&
     sizeof(bobcat_verify_policy_t) == 40u &&
     sizeof(bobcat_candidate_t) == 32u &&
     (offsetof(bobcat_evidence_t, omitted_hi) == 8u ||
      (sizeof(void *) == 4u &&
       offsetof(bobcat_evidence_t, omitted_hi) == 4u)) &&
     sizeof(bobcat_evidence_t) == 16u + offsetof(bobcat_evidence_t, omitted_hi) &&
     sizeof(bobcat_verify_result_t) == 32u &&
     sizeof(bobcat_hard_result_t) == 20u && sizeof(bobcat_soft_result_t) == 64u &&
     sizeof(bobcat_golay_short_params_t) == 24u + offsetof(bobcat_evidence_t, omitted_hi) &&
     sizeof(bobcat_short_look_t) == 24u &&
     sizeof(bobcat_short_batch_result_t) == 72u + offsetof(bobcat_evidence_t, omitted_hi) &&
     sizeof(bobcat_viterbi_wava_params_t) == 48u + offsetof(bobcat_evidence_t, omitted_hi) &&
     sizeof(bobcat_tpc_params_t) == 16u &&
     sizeof(bobcat_qr_model2_params_t) == 24u &&
     sizeof(bobcat_qr_model2_geometry_t) == 40u + 4u * sizeof(void *) &&
     offsetof(bobcat_verify_result_t, flags) == 20u) ? 1 : -1];

/* 01–09. Version, dispatch, storage and workspace diagnostics */
BOBCAT_API const char *bobcat_version_string(void);
BOBCAT_API uint32_t bobcat_abi_version(void);
BOBCAT_API const char *bobcat_status_string(bobcat_status_t status);
BOBCAT_API const char *bobcat_isa_name(bobcat_isa_t isa);
BOBCAT_API bobcat_isa_t bobcat_detected_isa(void);
BOBCAT_API bobcat_status_t bobcat_context_init_abi(
    bobcat_context_t *out, bobcat_isa_t requested, uint32_t flags, uint32_t abi_version);
static inline bobcat_status_t bobcat_context_init(
    bobcat_context_t *out, bobcat_isa_t requested, uint32_t flags) {
    return bobcat_context_init_abi(out, requested, flags, BOBCAT_ABI_VERSION);
}
BOBCAT_API size_t bobcat_workspace_alignment(void);
BOBCAT_API bobcat_status_t bobcat_workspace_soft_diag(
    bobcat_ro_t workspace, bobcat_soft_result_t *out);
BOBCAT_API bobcat_status_t bobcat_workspace_hard_diag(
    bobcat_ro_t workspace, bobcat_hard_result_t *out, size_t capacity, size_t *out_count);

/* 10–15. Compiled immutable codec plan API */
BOBCAT_API bobcat_status_t bobcat_plan_storage_bytes(
    const bobcat_plan_spec_t *spec, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_plan_init(
    const bobcat_context_t *ctx, const bobcat_plan_spec_t *spec,
    bobcat_rw_t plan_storage, const bobcat_plan_t **out);
BOBCAT_API bobcat_status_t bobcat_plan_geometry(
    const bobcat_plan_t *plan, bobcat_geometry_t *out);
BOBCAT_API bobcat_status_t bobcat_plan_encode(
    const bobcat_plan_t *plan, bobcat_ro_t data,
    bobcat_rw_t workspace, bobcat_rw_t coded);
BOBCAT_API bobcat_status_t bobcat_plan_decode(
    const bobcat_plan_t *plan, bobcat_ro_t received, bobcat_ro_t erased,
    bobcat_rw_t workspace, bobcat_rw_t decoded,
    bobcat_hard_result_t *reports, size_t report_count);
BOBCAT_API bobcat_status_t bobcat_plan_decode_soft(
    const bobcat_plan_t *plan, const bobcat_rx_t *rx, bobcat_ro_t aux,
    bobcat_rw_t workspace, bobcat_rw_t decoded,
    bobcat_soft_result_t *reports, size_t report_count);

/* 16–21. Calibration, LLR stacking and common acceptance */
BOBCAT_API bobcat_status_t bobcat_verify_policy_init(
    bobcat_verify_policy_t *out);
BOBCAT_API bobcat_status_t bobcat_quantize(
    const bobcat_context_t *ctx, const bobcat_channel_model_t *channel,
    bobcat_ro_t samples_q12, uint32_t width, bobcat_rw_t llrs);
BOBCAT_API bobcat_status_t bobcat_llr_accumulate(
    const bobcat_context_t *ctx, int16_t *accum, const int8_t *frame_llr,
    const uint8_t *glare_erasure_mask, size_t len, uint16_t confidence_weight);
BOBCAT_API bobcat_status_t bobcat_llr_finalize_i8(
    const bobcat_context_t *ctx, const int16_t *accum, int8_t *out_llr,
    size_t len);
BOBCAT_API bobcat_status_t bobcat_verify_workspace_bytes(
    size_t count, size_t *bytes);
/* Standalone posterior evaluation: returns `BOBCAT_OK` and populates `*out`
 * whenever evaluation completes (including rejections); callers MUST inspect
 * `out->accepted != 0u` before using `out->winner`. */
BOBCAT_API bobcat_status_t bobcat_verify(
    const bobcat_context_t *ctx, const bobcat_verify_policy_t *policy,
    const bobcat_evidence_t *evidence, const bobcat_candidate_t *list,
    size_t count, bobcat_rw_t workspace, bobcat_verify_result_t *out);

/* 22–25. Cyclic byte RS */
BOBCAT_API bobcat_status_t bobcat_rs1b_workspace_bytes(
    const bobcat_rs1b_params_t *p, size_t words, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_rs1b_encode(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p, size_t words,
    bobcat_ro_t messages, bobcat_rw_t workspace, bobcat_rw_t codewords);
BOBCAT_API bobcat_status_t bobcat_rs1b_decode(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p, size_t words,
    bobcat_ro_t received, bobcat_ro_t erased, bobcat_rw_t workspace,
    bobcat_rw_t corrected_words, bobcat_hard_result_t *reports, size_t report_count);
BOBCAT_API bobcat_status_t bobcat_rs1b_decode_soft(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p,
    const bobcat_rx_t *rx, size_t words, bobcat_ro_t erased,
    bobcat_rw_t workspace, bobcat_rw_t corrected_words,
    bobcat_soft_result_t *reports, size_t report_count);

/* 26–30. Short block and QR header codes */
BOBCAT_API bobcat_status_t bobcat_golay_short_workspace_bytes(
    const bobcat_golay_short_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_golay_short_encode(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_golay_short_decode(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    bobcat_ro_t received, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_hard_result_t *report);
BOBCAT_API bobcat_status_t bobcat_golay_short_decode_soft(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report);
/* `looks >= 1` with `looks * pol_mult <= 1048576` (`pol_mult = 2` when
 * `BOBCAT_SHORT_FLAG_POLARITY_INVARIANT` is set -> `looks <= 524288`, else `1`;
 * `rx->data.count == looks * obs_bits`, `effective_looks = max(rx->policy->looks, looks * pol_mult)`).
 * When `look_reports == NULL`, `look_report_count` must be 0 and the base
 * `bobcat_golay_short_workspace_bytes` (`512 KiB`) suffices for any legal `looks`.
 * When `look_reports != NULL`, `look_report_count` must equal `looks`, and a
 * conservative sufficient workspace is `base_bytes + align64(looks * sizeof(bobcat_short_look_t))`. */
BOBCAT_API bobcat_status_t bobcat_short_decode_batch(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx, size_t looks, bobcat_rw_t workspace,
    bobcat_rw_t data, bobcat_short_batch_result_t *report,
    bobcat_short_look_t *look_reports, size_t look_report_count);

/* 31–35. Convolutional, concatenated CCSDS-RS and line codes */
BOBCAT_API bobcat_status_t bobcat_viterbi_wava_workspace_bytes(
    const bobcat_viterbi_wava_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_viterbi_wava_encode(
    const bobcat_context_t *ctx, const bobcat_viterbi_wava_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t coded);
BOBCAT_API bobcat_status_t bobcat_viterbi_wava_decode(
    const bobcat_context_t *ctx, const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report);
BOBCAT_API bobcat_status_t bobcat_mlse_workspace_bytes(
    const bobcat_mlse_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_mlse_decode(
    const bobcat_context_t *ctx, const bobcat_mlse_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report);

/* 36–41. Binary images and HF parity graphs */
BOBCAT_API bobcat_status_t bobcat_osd_workspace_bytes(
    const bobcat_osd_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_osd_encode(
    const bobcat_context_t *ctx, const bobcat_osd_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_osd_decode(
    const bobcat_context_t *ctx, const bobcat_osd_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report);
BOBCAT_API bobcat_status_t bobcat_ldpc_hf_workspace_bytes(
    const bobcat_ldpc_hf_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_ldpc_hf_encode(
    const bobcat_context_t *ctx, const bobcat_ldpc_hf_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_ldpc_hf_decode(
    const bobcat_context_t *ctx, const bobcat_ldpc_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report);

/* 42–51. Open HF control and incremental redundancy */
BOBCAT_API bobcat_status_t bobcat_vara_hf_workspace_bytes(
    const bobcat_vara_hf_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_vara_hf_state_bytes(
    const bobcat_vara_hf_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_vara_hf_init(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_verify_policy_t *policy, bobcat_rw_t state_storage,
    bobcat_vara_state_t **out);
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
    bobcat_soft_result_t *report);
BOBCAT_API bobcat_status_t bobcat_vara_hf_encode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_ro_t data, bobcat_rw_t workspace,
    bobcat_rw_t transmitted);
BOBCAT_API bobcat_status_t bobcat_vara_hf_combine(
    const bobcat_context_t *ctx, bobcat_vara_state_t *state,
    const bobcat_round_t *round, const bobcat_rx_t *rx, bobcat_rw_t workspace);
BOBCAT_API bobcat_status_t bobcat_vara_hf_decode(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_rw_t workspace, bobcat_rw_t data, bobcat_soft_result_t *report);
BOBCAT_API bobcat_status_t bobcat_vara_hf_ack(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_ro_t trusted_payload, bobcat_rw_t workspace, bobcat_rw_t coded);

/* 52–60. Receiver adapters */
BOBCAT_API bobcat_status_t bobcat_adsb_workspace_bytes(
    const bobcat_adsb_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_adsb_encode(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    bobcat_ro_t payload, bobcat_rw_t workspace, bobcat_rw_t frame);
BOBCAT_API bobcat_status_t bobcat_adsb_decode(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    const bobcat_rx_t *rx, bobcat_ro_t sums_q12, bobcat_rw_t workspace,
    bobcat_rw_t frame, bobcat_soft_result_t *report);
BOBCAT_API bobcat_status_t bobcat_ble_workspace_bytes(
    const bobcat_ble_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_ble_encode(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    bobcat_ro_t pdu, bobcat_rw_t workspace, bobcat_rw_t chips);
BOBCAT_API bobcat_status_t bobcat_ble_decode(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t pdu,
    bobcat_soft_result_t *report);
BOBCAT_API bobcat_status_t bobcat_rfid_workspace_bytes(
    const bobcat_rfid_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_rfid_encode(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t encoded);
BOBCAT_API bobcat_status_t bobcat_rfid_decode(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report);

/* 61–64. Rectangular Extended-BCH Turbo Product Codes (TPC) */
BOBCAT_API bobcat_status_t bobcat_tpc_workspace_bytes(
    const bobcat_tpc_params_t *p, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_tpc_encode(
    const bobcat_context_t *ctx, const bobcat_tpc_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_tpc_decode(
    const bobcat_context_t *ctx, const bobcat_tpc_params_t *p,
    bobcat_ro_t received, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_hard_result_t *report);
BOBCAT_API bobcat_status_t bobcat_tpc_decode_soft(
    const bobcat_context_t *ctx, const bobcat_tpc_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report);

/* 65–67. ISO/IEC 18004 QR Model 2 (Versions 1..40, L/M/Q/H) Soft Deinterleaver & Multi-Block RS Helper
 * In BOBCAT_QR_INPUT_CODEWORD_LLRS mode, bobcat_qr_model2_encode writes total_codewords interleaved RS bytes;
 * in BOBCAT_QR_INPUT_GRID_LLRS mode, it writes dimension*dimension module bytes (0 = light, 1 = dark) with
 * complete ISO/IEC 18004 finders, timing, alignment, dark module, dual BCH(15,5) format, and V7..V40 version bits. */
BOBCAT_API bobcat_status_t bobcat_qr_model2_geometry(
    const bobcat_qr_model2_params_t *p, bobcat_qr_model2_geometry_t *out);
BOBCAT_API bobcat_status_t bobcat_qr_model2_encode(
    const bobcat_context_t *ctx, const bobcat_qr_model2_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t output);
BOBCAT_API bobcat_status_t bobcat_qr_model2_decode_soft(
    const bobcat_context_t *ctx, const bobcat_qr_model2_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *aggregate_report);

#ifdef __cplusplus
}
#endif
#endif /* BOBCAT_H */
