/*
 * Bobcat (BOBCAT_1.0) — Arbitrary-(n, k) Bit-Level Soft/Hard FEC & Layer-2 Helpers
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
 * BOBCAT_1.0 Bit-FEC Caller Contract
 * --------------------------------------------------------------------------
 * - Units are bits: `n_bits >= 1`, `1 <= k_bits <= n_bits` (up to `BOBCAT_MAX_N_BITS`),
 *   covering `1 .. 1,024` bits directly and `> 1,024` bits via deterministic
 *   interleaved sub-blocks within bounded constant workspace.
 * - Bit arrays (`msg_bytes`, `codeword_bytes`, `msg_out`, `known_mask`, `known_bits`,
 *   and `candidate_msg_bytes` passed to `bobcat_verify_fn`) are packed LSB-first:
 *   bit `i` resides at `(bytes[i >> 3] >> (i & 7)) & 1u`. Unused high bits in the
 *   final byte (`(bits & 7) .. 7`) are ignored on input and zeroed on output.
 * - Soft channel input `llr_q4` holds `n_bits` signed `int8_t` Q4 log-likelihood
 *   ratios (`round(8 * ln(P(bit = 0) / P(bit = 1)))` clipped to `-127 .. +127`;
 *   for BPSK `y = (1 - 2*b) + z` with variance `sigma^2`, `llr_q4 = round(16 * y / sigma^2)`):
 *   `+` favors bit `0`, `-` favors bit `1`, and `0` denotes an erasure (`-128` is
 *   clamped safely to `-127`). Clean frames with mean `|llr_q4| >= 42` (e.g. `+/-64`
 *   hard-mapped inputs) unlock the single-pass exact zero-error greedy fast-path.
 * - Single-attempt & progressive effort caps: for minimum single-shot latency use
 *   `BOBCAT_EFFORT_ULTRA_FAST` with `max_verify_calls = 1` (exact zero-error greedy
 *   on clean frames, exact Viterbi ML on noisy frames; `max_verify_calls >= 2` adds
 *   a fast high-SNR sequential pre-check before Viterbi ML). `BOBCAT_EFFORT_DEEP`
 *   reserves `8` checks for the final deep search (`uf_cap = 0` and `bal_cap = 0`
 *   when `max_verify_calls <= 8`) while preserving the clean zero-error shortcut.
 *   Setting `BOBCAT_FLAG_GREEDY_ONLY` in `opts->flags` runs only the O(N) strict
 *   zero-disagreement clean-frame pass and rejects noisy frames immediately without
 *   trellis search. It needs 8 KiB of scratch for single-block `97 <= n_bits <= 1,024`,
 *   `k_bits == 1` or `k_bits == n_bits`, and 32 KiB for `2 <= k_bits < n_bits <= 96`
 *   and `n_bits > 1,024`; always size scratch with `bobcat_scratch_bytes`.
 * - Stateless & thread-safe: zero global mutable state, zero heap allocations.
 *   Scratch memory must be 64-byte aligned (`BOBCAT_WORKSPACE_ALIGN`) and sized
 *   to at least `bobcat_scratch_bytes(n_bits, k_bits, effort, flags)`.
 * - Fail-closed verification: unless `BOBCAT_FLAG_ALLOW_UNVERIFIED` is set in
 *   `opts->flags` (or `k_bits == n_bits` uncoded identity), `opts->verify_cb`
 *   must be non-NULL. On any error or rejection, `msg_out` is never modified.
 * -------------------------------------------------------------------------- */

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

typedef char bobcat_fec_abi_guard_[
    (sizeof(bobcat_effort_t) == 4u &&
     sizeof(bobcat_decode_opts_t) == 16u + 4u * sizeof(void *) &&
     offsetof(bobcat_decode_opts_t, verify_cb) == 16u &&
     sizeof(bobcat_diag_t) == 24u) ? 1 : -1];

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

/* 07–11. Layer-1 arbitrary-(n_bits, k_bits) Bit-FEC encode & decode */
BOBCAT_API bool bobcat_params_valid(uint32_t n_bits, uint32_t k_bits);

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

BOBCAT_API bobcat_status_t bobcat_decode_hard(
    uint32_t n_bits,
    uint32_t k_bits,
    const uint8_t *codeword_bytes,
    const bobcat_decode_opts_t *opts,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out,
    bobcat_diag_t *diag_out);

/* 12–18. Opt-in Layer-2 channel & framing helpers (zero Layer-1 wire coupling) */
BOBCAT_API int8_t bobcat_boxplus_q4_i8(int8_t a_q4, int8_t b_q4);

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
