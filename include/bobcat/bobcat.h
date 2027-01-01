/*
 * Bobcat (BOBCAT_2.0) — Arbitrary-(n, k) Bit-Level Soft/Hard FEC & Layer-2 Helpers
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_H
#define BOBCAT_H

#include "bobcat/common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --------------------------------------------------------------------------
 * BOBCAT_2.0 Bit-FEC Caller Contract
 * --------------------------------------------------------------------------
 * - One frame carries 1 <= k_bits <= n_bits <= 65536. The encoder selects
 *   the wire from the dimensions alone. The scratch profile and the receiver
 *   effort never change the bits on the wire.
 * - Bit arrays (`msg_bytes`, `codeword_bytes`, `msg_out`, `known_mask`, `known_bits`,
 *   and `candidate_msg_bytes` passed to `bobcat_verify_fn`) are packed LSB-first:
 *   bit `i` resides at `(bytes[i >> 3] >> (i & 7)) & 1u`. Unused high bits in the
 *   final byte (`(bits & 7) .. 7`) are ignored on input and zeroed on output.
 * - Soft channel input `llr_q4` holds `n_bits` signed `int8_t` Q4 log-likelihood
 *   ratios (`round(8 * ln(P(bit = 0) / P(bit = 1)))` clipped to `-127 .. +127`;
 *   for BPSK `y = (1 - 2*b) + z` with variance `sigma^2`, `llr_q4 = round(16 * y / sigma^2)`):
 *   `+` favors bit `0`, `-` favors bit `1`, and `0` denotes an erasure (`-128` is
 *   clamped safely to `-127`).
 * - The optional Q8 entry points take n_bits signed int16_t samples in the
 *   same order, scaled by 16 relative to Q4 (128 times the natural log ratio).
 *   Both signs use the same rounding rule. INT16_MIN maps to -32767.
 *   Supply a naturally aligned array. The decoder never writes to the input.
 * - Set max_verify_calls to bound verification attempts. Zero selects the
 *   default of 64. The search may finish before the requested limit and
 *   offers at most 64 distinct candidates. GREEDY_ONLY stops after checking
 *   the hard decision.
 * - Scratch is 8 KiB for GREEDY_ONLY, identity, repetition or single parity.
 *   Other shapes use at most 32 KiB with LOW_RAM_32K and at most 512 KiB
 *   otherwise. Query bobcat_scratch_bytes for the exact amount. Plans, Q4,
 *   Q8 and packed hard input all use the same scratch sizes.
 * - The caller provides all per-frame workspace. No heap allocation is needed.
 *   Scratch memory must be 64-byte aligned (`BOBCAT_WORKSPACE_ALIGN`) and sized
 *   to at least `bobcat_scratch_bytes(n_bits, k_bits, effort, flags)`.
 *   Keep scratch, msg_out, and diag_out mutually disjoint and separate
 *   from all input buffers and any immutable plan. Argument validation errors
 *   leave the message and diagnostics untouched. Once a search begins, the
 *   decoder reports its diagnostics even if the verifier rejects every result.
 *   The decoder writes the output message only on BOBCAT_OK.
 * - Fail-closed verification: unless `BOBCAT_FLAG_ALLOW_UNVERIFIED` is set in
 *   `opts->flags` (or `k_bits == n_bits` uncoded identity), `opts->verify_cb`
 *   must be non-NULL. On any error or rejection, `msg_out` is never modified.
 * -------------------------------------------------------------------------- */

#define BOBCAT_SCRATCH_MAX_GREEDY_BYTES        8192u
#define BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES  32768u
#define BOBCAT_SCRATCH_MAX_DEFAULT_BYTES     524288u

#define BOBCAT_WIRE_VERSION          2u
#define BOBCAT_MAX_N_BITS            65536u
#define BOBCAT_DEFAULT_VERIFY_CALLS  64u
#define BOBCAT_SIP40_TAG_BITS        40u
#define BOBCAT_SIP40_KEY_BYTES       16u

typedef enum bobcat_effort_t {
    BOBCAT_EFFORT_ULTRA_FAST = 0,
    BOBCAT_EFFORT_FAST       = 1,
    BOBCAT_EFFORT_BALANCED   = 2,
    BOBCAT_EFFORT_DEEP       = 3,
    BOBCAT_EFFORT_PADDING    = 0x7FFFFFFF
} bobcat_effort_t;

/* Option flags for `bobcat_scratch_bytes` and `bobcat_decode_opts_t::flags` */
#define BOBCAT_FLAG_LOW_RAM_32K      (1u << 0)
#define BOBCAT_FLAG_ALLOW_UNVERIFIED (1u << 1)
#define BOBCAT_FLAG_GREEDY_ONLY      (1u << 2)

/* Output flags written to `bobcat_diag_t::flags_out` */
#define BOBCAT_DIAG_FLAG_VERIFIED        (1u << 0)
#define BOBCAT_DIAG_FLAG_UNVERIFIED_BEST (1u << 1)
#define BOBCAT_DIAG_FLAG_LOW_RAM_32K     (1u << 2)
#define BOBCAT_DIAG_FLAG_BUDGET_HIT      (1u << 3)

/* External candidate authentication callback (CRC / MAC / application syntax).
 * `candidate_msg_bytes` points to `bobcat_packed_bytes(k_bits)` LSB-first bytes
 * with trailing unused high bits guaranteed zeroed. Return `true` to accept. */
typedef bool (*bobcat_verify_fn)(
    const uint8_t *candidate_msg_bytes,
    uint32_t k_bits,
    void *verify_ctx);

typedef struct bobcat_decode_opts_t {
    bobcat_effort_t effort;
    uint32_t flags;
    uint32_t max_verify_calls;
    bobcat_isa_t isa;
    bobcat_verify_fn verify_cb;
    void *verify_ctx;
    const uint8_t *known_mask;
    const uint8_t *known_bits;
} bobcat_decode_opts_t;

typedef struct bobcat_diag_t {
    uint32_t verify_calls;
    uint32_t subblocks;
    uint32_t subblocks_verified;
    bobcat_effort_t effort_used;
    bobcat_isa_t isa_used;
    uint32_t flags_out;
} bobcat_diag_t;

/* Stable wire families. Engine 0 comprises the three boundary codes.
 * Engines 1, 2 and 3 are the transform, algebraic and trellis decoders.
 * Engine 4 covers both rate-compatible and high-rate matrices. */
typedef enum bobcat_wire_t {
    BOBCAT_WIRE_INVALID    = 0,
    BOBCAT_WIRE_IDENTITY   = 1,
    BOBCAT_WIRE_REPETITION = 2,
    BOBCAT_WIRE_SPC        = 3,
    BOBCAT_WIRE_FWHT       = 4,
    BOBCAT_WIRE_ALGEBRAIC  = 5,
    BOBCAT_WIRE_TRELLIS    = 6,
    BOBCAT_WIRE_RATES      = 7,
    BOBCAT_WIRE_HIGH       = 8,
    BOBCAT_WIRE_PADDING    = 0x7FFFFFFF
} bobcat_wire_t;

typedef struct bobcat_plan_info_t {
    uint64_t wire_fingerprint_u64;
    uint32_t n_bits;
    uint32_t k_bits;
    bobcat_wire_t wire_id;
    uint32_t engine_id;
    uint32_t plan_bytes;
    uint32_t scratch_bytes;
    uint32_t scratch_bytes_low_ram;
    uint32_t scratch_bytes_greedy;
} bobcat_plan_info_t;

typedef char bobcat_fec_abi_guard_[
    (sizeof(bobcat_effort_t) == 4u &&
     sizeof(bobcat_decode_opts_t) == 16u + 4u * sizeof(void *) &&
     offsetof(bobcat_decode_opts_t, verify_cb) == 16u &&
     sizeof(bobcat_diag_t) == 24u &&
     sizeof(bobcat_wire_t) == 4u &&
     sizeof(bobcat_plan_info_t) == 40u &&
     offsetof(bobcat_plan_info_t, wire_id) == 16u &&
     offsetof(bobcat_plan_info_t, scratch_bytes) == 28u) ? 1 : -1];

/* Packed byte count `ceil(bits / 8)` for LSB-first bit buffers. */
static inline size_t bobcat_packed_bytes(uint32_t bits) {
    return ((size_t)bits + 7u) >> 3u;
}

/* Recommended default decode options (`DEEP` progressive max_effort, `max_verify_calls = 64`, `AUTO` ISA). */
static inline bobcat_decode_opts_t bobcat_decode_opts_default(void) {
    bobcat_decode_opts_t opts;
    opts.effort = BOBCAT_EFFORT_DEEP;
    opts.flags = 0u;
    opts.max_verify_calls = BOBCAT_DEFAULT_VERIFY_CALLS;
    opts.isa = BOBCAT_ISA_AUTO;
    opts.verify_cb = (bobcat_verify_fn)0;
    opts.verify_ctx = (void *)0;
    opts.known_mask = (const uint8_t *)0;
    opts.known_bits = (const uint8_t *)0;
    return opts;
}

/* 01–06. Version, ISA dispatch, status & workspace alignment */
BOBCAT_API uint32_t bobcat_abi_version(void);
BOBCAT_API const char *bobcat_version_string(void);
BOBCAT_API bobcat_isa_t bobcat_detected_isa(void);
BOBCAT_API const char *bobcat_isa_name(bobcat_isa_t isa);
BOBCAT_API const char *bobcat_status_string(bobcat_status_t status);
BOBCAT_API size_t bobcat_workspace_alignment(void);

/* 07–19. Layer-1 arbitrary-(n_bits, k_bits) Bit-FEC encode & decode */
BOBCAT_API bool bobcat_params_valid(uint32_t n_bits, uint32_t k_bits);

/* Nonzero wire identifier for enabled dimensions. This is not an
 * authentication tag. Invalid or disabled dimensions return zero. */
BOBCAT_API uint64_t bobcat_wire_fingerprint(uint32_t n_bits, uint32_t k_bits);

/* Plans are opaque, immutable after initialization, and local to this
 * build. Supply BOBCAT_WORKSPACE_ALIGN-aligned storage. The query returns
 * zero for unavailable shapes. Keep the buffer alive and disjoint from all
 * writable arguments. Threads sharing a plan need independent scratch. */
BOBCAT_API size_t bobcat_plan_bytes(uint32_t n_bits, uint32_t k_bits);
BOBCAT_API bobcat_status_t bobcat_fec_plan_init(
    uint32_t n_bits, uint32_t k_bits, void *plan_buf, size_t plan_bytes);
/* Query an initialized plan. The output stays untouched on error.
 * The fingerprint equals bobcat_wire_fingerprint(n_bits, k_bits). */
BOBCAT_API bobcat_status_t bobcat_plan_info(
    const void *plan_buf, bobcat_plan_info_t *info_out);

/* The standards library owns the C symbol bobcat_plan_init. Bit-FEC-only
 * translation units may use the short spelling. With both headers use
 * bobcat_fec_plan_init for Bit-FEC, independent of include order. */
#ifndef BOBCAT_SOFT_DECISION_H
#define bobcat_plan_init bobcat_fec_plan_init
#endif
BOBCAT_API bobcat_status_t bobcat_encode_with_plan(
    const void *plan_buf, const uint8_t *msg_bytes, uint8_t *codeword_bytes);
BOBCAT_API bobcat_status_t bobcat_decode_soft_with_plan(
    const void *plan_buf, const int8_t *llr_q4, const bobcat_decode_opts_t *opts,
    void *scratch, size_t scratch_bytes, uint8_t *msg_out, bobcat_diag_t *diag_out);

BOBCAT_API bobcat_status_t bobcat_decode_soft_q8_with_plan(
    const void *plan_buf, const int16_t *llr_q8, const bobcat_decode_opts_t *opts,
    void *scratch, size_t scratch_bytes, uint8_t *msg_out, bobcat_diag_t *diag_out);

BOBCAT_API size_t bobcat_scratch_bytes(
    uint32_t n_bits,
    uint32_t k_bits,
    bobcat_effort_t effort,
    uint32_t flags);

BOBCAT_API bobcat_status_t bobcat_encode(
    uint32_t n_bits,
    uint32_t k_bits,
    const uint8_t *msg_bytes,
    uint8_t *codeword_bytes);

BOBCAT_API bobcat_status_t bobcat_decode_soft(
    uint32_t n_bits,
    uint32_t k_bits,
    const int8_t *llr_q4,
    const bobcat_decode_opts_t *opts,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out,
    bobcat_diag_t *diag_out);

BOBCAT_API bobcat_status_t bobcat_decode_soft_q8(
    uint32_t n_bits,
    uint32_t k_bits,
    const int16_t *llr_q8,
    const bobcat_decode_opts_t *opts,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out,
    bobcat_diag_t *diag_out);

BOBCAT_API bobcat_status_t bobcat_decode_hard(
    uint32_t n_bits,
    uint32_t k_bits,
    const uint8_t *codeword_bytes,
    const bobcat_decode_opts_t *opts,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out,
    bobcat_diag_t *diag_out);

/* 20–26. Opt-in Layer-2 channel & framing helpers (zero Layer-1 wire coupling) */
BOBCAT_API int8_t bobcat_boxplus_q4_i8(int8_t a_q4, int8_t b_q4);

/* Boxplus and XOR may overwrite either Q4 input at the same address.
 * Partial overlap with either input or any overlap with the packed
 * partner returns BOBCAT_ERR_OVERLAP before output is written. */
BOBCAT_API bobcat_status_t bobcat_boxplus_q4_array(
    const int8_t *a_q4,
    const int8_t *b_q4,
    size_t count,
    int8_t *out_q4);

BOBCAT_API bobcat_status_t bobcat_combine_xor_q4(
    uint32_t n_bits,
    const int8_t *rx_target_llr_q4,
    const int8_t *rx_xor_llr_q4,
    const uint8_t *partner_codeword_bytes,
    int8_t *out_llr_q4);

/* Both glare filters require output disjoint from the raw samples
 * and optional packed mask. Overlap returns BOBCAT_ERR_OVERLAP. */
BOBCAT_API bobcat_status_t bobcat_glare_filter_q4(
    const int16_t *raw_samples_q3,
    const uint8_t *sat_mask_bytes,
    size_t count,
    int8_t *out_llr_q4);

BOBCAT_API bobcat_status_t bobcat_glare_filter_quads224_q4(
    const int16_t *raw_q3,
    const uint8_t *sat_lsb,
    uint32_t valid_symbols,
    int8_t *out_q4);

BOBCAT_API bobcat_status_t bobcat_sip40_seal(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    const uint8_t mac_key[16],
    const uint8_t whiten_key[16],
    const uint8_t *payload_bytes,
    uint8_t *framed_msg_out);

BOBCAT_API bobcat_status_t bobcat_sip40_open(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    const uint8_t mac_key[16],
    const uint8_t whiten_key[16],
    const uint8_t *framed_msg_bytes,
    uint8_t *payload_out);

#ifdef __cplusplus
}
#endif

#endif /* BOBCAT_H */
