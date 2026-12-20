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
#define BOBCAT_GOLAY24_COSET_BALANCED UINT64_C(0x0000000000208104)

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
    BOBCAT_V_EXPERIMENTAL = 1024u, BOBCAT_V_ERASURE = 2048u,
    BOBCAT_V_POLARITY_FLIPPED = 4096u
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
    BOBCAT_SHORT_QR_FORMAT = 9u, BOBCAT_SHORT_QR_VERSION = 10u,
    BOBCAT_SHORT_ML = 1u, BOBCAT_SHORT_CHASE = 2u,
    BOBCAT_TC63_IGNORE_FILLER = 1u,
    BOBCAT_SHORT_FLAG_POLARITY_INVARIANT = 1u,
    BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE = 2u
};
/* uap selects the 8-bit session UAP on BT_HEC, BOBCAT_TC63_IGNORE_FILLER on
 * TC63 (0 enforces strict 0x05 filler), and must be 0 on all other profiles.
 * Split 32-bit coset_mask_{lo,hi} preserves 4-byte BOBCAT_1.0 struct alignment;
 * bit i (((coset_mask >> i) & 1) != 0) flips chronological wire bit i.
 * BOBCAT_SHORT_QR_{FORMAT,VERSION} consume 15 or 18 pre-combined per-bit LLRs
 * (sum repeated physical QR copies via bobcat_llr_accumulate before decoding),
 * and rx.reference observations must already be sign-aligned / polarity-normalized. */
typedef struct bobcat_golay_short_params_t {
    uint32_t struct_bytes, abi_version, profile, algorithm;
    uint32_t uap, flags, coset_mask_lo, coset_mask_hi;
} bobcat_golay_short_params_t;

static inline void bobcat_golay_short_set_coset_mask(
    bobcat_golay_short_params_t *p, uint64_t mask) {
    if (p != (bobcat_golay_short_params_t *)0) {
        p->coset_mask_lo = (uint32_t)(mask & UINT64_C(0xFFFFFFFF));
        p->coset_mask_hi = (uint32_t)(mask >> 32u);
    }
}

static inline uint64_t bobcat_golay_short_get_coset_mask(
    const bobcat_golay_short_params_t *p) {
    return (p != (const bobcat_golay_short_params_t *)0)
        ? ((uint64_t)p->coset_mask_lo | ((uint64_t)p->coset_mask_hi << 32u))
        : UINT64_C(0);
}
typedef struct bobcat_short_look_t {
    int64_t best_metric, second_metric;
    uint32_t corrected;
    uint8_t polarity_flipped, reserved[3];
} bobcat_short_look_t;
typedef struct bobcat_short_batch_result_t {
    bobcat_verify_result_t verify;
    int64_t best_metric, second_metric, llr_margin;
    uint32_t hypothesis_index, kind, corrected, effective_looks;
    uint8_t polarity_flipped, reserved[7];
} bobcat_short_batch_result_t;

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
    BOBCAT_OSD_EBCH128 = 3u, BOBCAT_OSD_IL2P15 = 4u,
    /* Opt-in sync-gated (>= 32 ref bits) eBCH(128,64) d_min=22 analytic tail bound under MODEL_SIGN:
     * improves p50 while raising worst-case p99; requires conditionally independent post-sync noise
     * signs (e.g. whitened/randomized payload — unwhitened stuck-rail payloads after sync violate MODEL_SIGN). */
    BOBCAT_OSD_EBCH128_D22_OPTIN = 0x8003u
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
     sizeof(bobcat_golay_short_params_t) == 32 &&
     sizeof(bobcat_short_look_t) == 24 &&
     sizeof(bobcat_short_batch_result_t) == 80 &&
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

/* 08–13. Calibration, LLR stacking and common acceptance */
BOBCAT_API bobcat_status_t bobcat_verify_policy_init(
    bobcat_verify_policy_t *out, size_t bytes);
BOBCAT_API bobcat_status_t bobcat_quantize(
    const bobcat_context_t *ctx, const bobcat_verify_policy_t *policy,
    bobcat_ro_t samples_q12, uint32_t width, bobcat_rw_t llrs);
BOBCAT_API bobcat_status_t bobcat_llr_accumulate(
    const bobcat_context_t *ctx, int16_t *accum, const int8_t *frame_llr,
    const uint8_t *glare_erasure_mask, size_t len, uint16_t confidence_weight);
BOBCAT_API bobcat_status_t bobcat_llr_finalize_i8(
    const bobcat_context_t *ctx, const int16_t *accum, int8_t *out_llr,
    size_t len);
BOBCAT_API bobcat_status_t bobcat_verify_workspace_bytes(
    size_t count, size_t *bytes);
BOBCAT_API bobcat_status_t bobcat_verify(
    const bobcat_context_t *ctx, const bobcat_verify_policy_t *policy,
    const bobcat_evidence_t *evidence, const bobcat_candidate_t *list,
    size_t count, bobcat_rw_t workspace, bobcat_verify_result_t *out);

/* 14–20. Cyclic byte RS and optical headers */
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
BOBCAT_API bobcat_status_t bobcat_qr_header_encode(
    const bobcat_context_t *ctx, const bobcat_qr_header_params_t *p,
    uint8_t value, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_qr_header_decode_soft(
    const bobcat_context_t *ctx, const bobcat_qr_header_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, uint8_t *value,
    bobcat_result_t *report);

/* 21–25. Short block codes */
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
BOBCAT_API bobcat_status_t bobcat_short_decode_batch(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx, size_t looks, bobcat_rw_t workspace,
    bobcat_rw_t data, bobcat_short_batch_result_t *report,
    bobcat_short_look_t *look_reports, size_t look_report_count);

/* 26–31. Convolutional, concatenated and line codes */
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

/* 32–37. Binary images and HF parity graphs */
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
/* Zero-seeded outer-CRC profiles (FT8, MSK90, FST101, FST74) reject all-zero
 * payloads cleanly with BOBCAT_ERR_INVALID_ARG, matching decode semantics. */
BOBCAT_API bobcat_status_t bobcat_ldpc_hf_encode(
    const bobcat_context_t *ctx, const bobcat_ldpc_hf_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword);
BOBCAT_API bobcat_status_t bobcat_ldpc_hf_decode(
    const bobcat_context_t *ctx, const bobcat_ldpc_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);

/* 38–47. Open HF control and incremental redundancy */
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

/* 48–56. Receiver adapters */
BOBCAT_API bobcat_status_t bobcat_adsb_workspace_bytes(
    const bobcat_adsb_params_t *p, size_t *bytes);
/* Experimental 112-bit extended squitter (11-byte DF17 / DF18 CF=0 -> 14-byte CRC-24 frame;
 * requires explicit BOBCAT_EXPERIMENTAL_ADSB opt-in on both context and parameters). */
BOBCAT_API bobcat_status_t bobcat_adsb_encode(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    bobcat_ro_t payload, bobcat_rw_t workspace, bobcat_rw_t frame);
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
BOBCAT_API bobcat_status_t bobcat_rfid_encode(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t encoded);
BOBCAT_API bobcat_status_t bobcat_rfid_decode(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report);

#ifdef __cplusplus
}
#endif
#endif /* BOBCAT_H */
