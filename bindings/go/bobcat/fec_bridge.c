#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200112L
#endif

#include "fec_bridge.h"

#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <malloc.h>
#endif

extern int bobcatGoFecVerifyTrampoline(
    uintptr_t handle,
    uint8_t *cand_ptr,
    size_t cand_bytes,
    uint32_t k_bits);

typedef struct {
    uint32_t       n_bits;
    uint32_t       frame_id;
    const uint8_t *mac_key;
    const uint8_t *wht_key;
} bobcat_go_sip40_ctx_t;

static bool bobcat_go_native_sip40_cb(
    const uint8_t *candidate_msg_bytes,
    uint32_t k_bits,
    void *verify_ctx) {
    const bobcat_go_sip40_ctx_t *ctx = (const bobcat_go_sip40_ctx_t *)verify_ctx;
    return bobcat_sip40_open(
               ctx->n_bits,
               k_bits,
               ctx->frame_id,
               ctx->mac_key,
               ctx->wht_key,
               candidate_msg_bytes,
               NULL) == BOBCAT_OK;
}

static bool bobcat_go_handle_verify_cb(
    const uint8_t *candidate_msg_bytes,
    uint32_t k_bits,
    void *verify_ctx) {
    const uintptr_t handle = *(const uintptr_t *)verify_ctx;
    const size_t kb = bobcat_packed_bytes(k_bits);
    return bobcatGoFecVerifyTrampoline(
               handle,
               (uint8_t *)(uintptr_t)candidate_msg_bytes,
               kb,
               k_bits) != 0;
}

void *bobcat_go_fec_alloc_aligned(size_t align, size_t bytes) {
    void *ptr = NULL;
    if (align < sizeof(void *)) {
        align = sizeof(void *);
    }
    if (bytes < align) {
        bytes = align;
    }
#if defined(_WIN32)
    ptr = _aligned_malloc(bytes, align);
    if (ptr == NULL) {
        return NULL;
    }
#else
    if (posix_memalign(&ptr, align, bytes) != 0) {
        return NULL;
    }
#endif
    memset(ptr, 0, bytes);
    return ptr;
}

void bobcat_go_fec_free_aligned(void *ptr) {
    if (ptr == NULL) {
        return;
    }
#if defined(_WIN32)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

bobcat_status_t bobcat_go_fec_sip40_seal(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    bobcat_go_key16_t mac_key,
    bobcat_go_key16_t wht_key,
    const uint8_t *payload_bytes,
    uint8_t *framed_msg_out) {
    return bobcat_sip40_seal(
        n_bits, k_bits, frame_id, mac_key.b, wht_key.b, payload_bytes, framed_msg_out);
}

bobcat_status_t bobcat_go_fec_sip40_open(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    bobcat_go_key16_t mac_key,
    bobcat_go_key16_t wht_key,
    const uint8_t *framed_msg_bytes,
    uint8_t *payload_out) {
    return bobcat_sip40_open(
        n_bits, k_bits, frame_id, mac_key.b, wht_key.b, framed_msg_bytes, payload_out);
}

bobcat_go_fec_res_t bobcat_go_fec_decode_soft(
    const void *plan,
    uint32_t n_bits,
    uint32_t k_bits,
    const void *samples,
    size_t sample_bytes,
    uint32_t effort,
    uint32_t flags,
    uint32_t max_verify_calls,
    uint32_t isa,
    int verify_mode,
    uint32_t sip_n_bits,
    uint32_t sip_frame_id,
    bobcat_go_key16_t sip_mac_key,
    bobcat_go_key16_t sip_wht_key,
    uintptr_t go_handle,
    int has_known,
    const uint8_t *known_mask,
    const uint8_t *known_bits,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out) {
    bobcat_go_fec_res_t res;
    memset(&res, 0, sizeof(res));

    bobcat_go_sip40_ctx_t sip_ctx;
    uintptr_t handle_slot = go_handle;

    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
    opts.effort = (bobcat_effort_t)effort;
    opts.flags = flags;
    opts.max_verify_calls = max_verify_calls;
    opts.isa = (bobcat_isa_t)isa;
    if (verify_mode == 1) {
        sip_ctx.n_bits = sip_n_bits;
        sip_ctx.frame_id = sip_frame_id;
        sip_ctx.mac_key = sip_mac_key.b;
        sip_ctx.wht_key = sip_wht_key.b;
        opts.verify_cb = &bobcat_go_native_sip40_cb;
        opts.verify_ctx = &sip_ctx;
    } else if (verify_mode == 2) {
        opts.verify_cb = &bobcat_go_handle_verify_cb;
        opts.verify_ctx = &handle_slot;
    }
    if (has_known) {
        opts.known_mask = known_mask;
        opts.known_bits = known_bits;
    }

    if (sample_bytes == sizeof(int16_t)) {
        const int16_t *q8 = (const int16_t *)samples;
        res.status = plan
            ? bobcat_decode_soft_q8_with_plan(plan, q8, &opts, scratch, scratch_bytes, msg_out, &res.diag)
            : bobcat_decode_soft_q8(n_bits, k_bits, q8, &opts, scratch, scratch_bytes, msg_out, &res.diag);
    } else {
        const int8_t *q4 = (const int8_t *)samples;
        res.status = plan
            ? bobcat_decode_soft_with_plan(plan, q4, &opts, scratch, scratch_bytes, msg_out, &res.diag)
            : bobcat_decode_soft(n_bits, k_bits, q4, &opts, scratch, scratch_bytes, msg_out, &res.diag);
    }
    return res;
}

bobcat_go_fec_res_t bobcat_go_fec_decode_hard(
    uint32_t n_bits,
    uint32_t k_bits,
    const uint8_t *codeword_bytes,
    uint32_t effort,
    uint32_t flags,
    uint32_t max_verify_calls,
    uint32_t isa,
    int verify_mode,
    uint32_t sip_n_bits,
    uint32_t sip_frame_id,
    bobcat_go_key16_t sip_mac_key,
    bobcat_go_key16_t sip_wht_key,
    uintptr_t go_handle,
    int has_known,
    const uint8_t *known_mask,
    const uint8_t *known_bits,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out) {
    bobcat_go_fec_res_t res;
    memset(&res, 0, sizeof(res));

    bobcat_go_sip40_ctx_t sip_ctx;
    uintptr_t handle_slot = go_handle;

    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
    opts.effort = (bobcat_effort_t)effort;
    opts.flags = flags;
    opts.max_verify_calls = max_verify_calls;
    opts.isa = (bobcat_isa_t)isa;
    if (verify_mode == 1) {
        sip_ctx.n_bits = sip_n_bits;
        sip_ctx.frame_id = sip_frame_id;
        sip_ctx.mac_key = sip_mac_key.b;
        sip_ctx.wht_key = sip_wht_key.b;
        opts.verify_cb = &bobcat_go_native_sip40_cb;
        opts.verify_ctx = &sip_ctx;
    } else if (verify_mode == 2) {
        opts.verify_cb = &bobcat_go_handle_verify_cb;
        opts.verify_ctx = &handle_slot;
    }
    if (has_known) {
        opts.known_mask = known_mask;
        opts.known_bits = known_bits;
    }

    res.status = bobcat_decode_hard(
        n_bits, k_bits, codeword_bytes, &opts, scratch, scratch_bytes, msg_out, &res.diag);
    return res;
}
