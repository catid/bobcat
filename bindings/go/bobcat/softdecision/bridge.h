#ifndef BOBCAT_GO_BRIDGE_H
#define BOBCAT_GO_BRIDGE_H

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200112L
#endif

#include <bobcat/soft_decision.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <malloc.h>
#endif

static atomic_uint_fast64_t g_bobcat_go_native_alloc_count = 0;

static inline uint64_t bobcat_go_native_alloc_count(void) {
    return (uint64_t)atomic_load_explicit(&g_bobcat_go_native_alloc_count, memory_order_relaxed);
}

typedef struct {
    bobcat_status_t status;
    bobcat_soft_result_t result;
} bobcat_go_soft_res_t;

typedef struct {
    bobcat_status_t status;
    bobcat_hard_result_t result;
} bobcat_go_hard_res_t;

typedef struct {
    bobcat_status_t status;
    bobcat_verify_result_t result;
} bobcat_go_vres_t;

typedef struct {
    bobcat_status_t status;
    bobcat_round_t round;
    bobcat_soft_result_t result;
} bobcat_go_round_res_t;

typedef struct {
    bobcat_status_t status;
    size_t bytes;
} bobcat_go_size_res_t;

typedef struct {
    bobcat_status_t status;
    bobcat_short_batch_result_t result;
} bobcat_go_short_batch_res_t;

static inline void *bobcat_go_alloc_aligned(size_t align, size_t bytes) {
    void *ptr = NULL;
    if (align < sizeof(void *)) {
        align = sizeof(void *);
    }
    if (bytes < align) {
        bytes = align;
    }
    atomic_fetch_add_explicit(&g_bobcat_go_native_alloc_count, 1u, memory_order_relaxed);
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

static inline void bobcat_go_free_aligned(void *ptr) {
    if (ptr == NULL) {
        return;
    }
#if defined(_WIN32)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

static inline bobcat_ro_t bobcat_go_ro(const void *ptr, size_t bytes) {
    bobcat_ro_t s;
    s.data = (bytes == 0u) ? NULL : ptr;
    s.bytes = bytes;
    return s;
}

static inline bobcat_rw_t bobcat_go_rw(void *ptr, size_t bytes) {
    bobcat_rw_t s;
    s.data = (bytes == 0u) ? NULL : ptr;
    s.bytes = bytes;
    return s;
}

static inline bobcat_ro_t bobcat_go_ws_ro(const void *ptr, size_t bytes) {
    bobcat_ro_t s;
    s.data = ptr;
    s.bytes = bytes;
    return s;
}

static inline bobcat_rw_t bobcat_go_ws_rw(void *ptr, size_t bytes) {
    bobcat_rw_t s;
    s.data = ptr;
    s.bytes = bytes;
    return s;
}

static inline bobcat_rx_t bobcat_go_make_rx(
    const bobcat_verify_policy_t *policy,
    const void *data_ptr, size_t data_count, uint32_t data_width,
    const void *ref_ptr, size_t ref_count, uint32_t ref_width
) {
    bobcat_rx_t rx;
    rx.policy = policy;
    rx.data.data = (data_count == 0u) ? NULL : data_ptr;
    rx.data.count = data_count;
    rx.data.width = (data_count == 0u) ? 0u : data_width;
    rx.reference.data = (ref_count == 0u) ? NULL : ref_ptr;
    rx.reference.count = ref_count;
    rx.reference.width = (ref_count == 0u) ? 0u : ref_width;
    return rx;
}

static inline bobcat_status_t bobcat_go_context_init(
    bobcat_context_t *out,
    bobcat_isa_t requested,
    uint32_t flags
) {
    return bobcat_context_init_abi(out, requested, flags, BOBCAT_SD_ABI_VERSION);
}

static inline bobcat_go_soft_res_t bobcat_go_workspace_soft_diag(
    const void *ws_ptr, size_t ws_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_ro_t ws = bobcat_go_ws_ro(ws_ptr, ws_bytes);
    out.status = bobcat_workspace_soft_diag(ws, &out.result);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_workspace_hard_diag(
    const void *ws_ptr, size_t ws_bytes,
    bobcat_hard_result_t *dst, size_t capacity
) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    bobcat_ro_t ws = bobcat_go_ws_ro(ws_ptr, ws_bytes);
    out.status = bobcat_workspace_hard_diag(ws, dst, capacity, &out.bytes);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_plan_storage_bytes(
    uint32_t codec, size_t batch, const void *params_ptr
) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    bobcat_plan_spec_t spec = { codec, 0u, batch, params_ptr };
    out.status = bobcat_plan_storage_bytes(&spec, &out.bytes);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_plan_osd_storage_bytes(
    bobcat_osd_params_t p, const void *gen_ptr, size_t gen_bytes
) {
    p.generator = bobcat_go_ro(gen_ptr, gen_bytes);
    return bobcat_go_plan_storage_bytes(BOBCAT_CODEC_OSD, 1u, &p);
}

static inline bobcat_status_t bobcat_go_plan_init(
    const bobcat_context_t *ctx,
    uint32_t codec, size_t batch, const void *params_ptr,
    void *storage_ptr, size_t storage_bytes,
    const bobcat_plan_t **out_plan,
    bobcat_geometry_t *out_geom
) {
    bobcat_plan_spec_t spec = { codec, 0u, batch, params_ptr };
    bobcat_rw_t st_rw = bobcat_go_rw(storage_ptr, storage_bytes);
    bobcat_status_t st = bobcat_plan_init(ctx, &spec, st_rw, out_plan);
    if (st != BOBCAT_OK) {
        return st;
    }
    return bobcat_plan_geometry(*out_plan, out_geom);
}

static inline bobcat_status_t bobcat_go_plan_osd_init(
    const bobcat_context_t *ctx,
    bobcat_osd_params_t p, const void *gen_ptr, size_t gen_bytes,
    void *storage_ptr, size_t storage_bytes,
    const bobcat_plan_t **out_plan,
    bobcat_geometry_t *out_geom
) {
    p.generator = bobcat_go_ro(gen_ptr, gen_bytes);
    return bobcat_go_plan_init(
        ctx, BOBCAT_CODEC_OSD, 1u, &p, storage_ptr, storage_bytes, out_plan, out_geom);
}

static inline bobcat_status_t bobcat_go_plan_encode(
    const bobcat_plan_t *plan,
    const void *data_ptr, size_t data_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *coded_ptr, size_t coded_bytes
) {
    bobcat_ro_t data = bobcat_go_ro(data_ptr, data_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t coded = bobcat_go_rw(coded_ptr, coded_bytes);
    return bobcat_plan_encode(plan, data, ws, coded);
}

static inline bobcat_status_t bobcat_go_plan_decode(
    const bobcat_plan_t *plan,
    const void *rx_ptr, size_t rx_bytes,
    const void *er_ptr, size_t er_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *dec_ptr, size_t dec_bytes,
    bobcat_hard_result_t *reports, size_t report_count
) {
    bobcat_ro_t rx = bobcat_go_ro(rx_ptr, rx_bytes);
    bobcat_ro_t er = bobcat_go_ro(er_ptr, er_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t dec = bobcat_go_rw(dec_ptr, dec_bytes);
    return bobcat_plan_decode(plan, rx, er, ws, dec, reports, report_count);
}

static inline bobcat_go_soft_res_t bobcat_go_plan_decode_soft_one(
    const bobcat_plan_t *plan,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    const void *aux_ptr, size_t aux_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *dec_ptr, size_t dec_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_ro_t aux = bobcat_go_ro(aux_ptr, aux_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t dec = bobcat_go_rw(dec_ptr, dec_bytes);
    out.status = bobcat_plan_decode_soft(plan, &rx, aux, ws, dec, &out.result, 1u);
    return out;
}

static inline bobcat_status_t bobcat_go_plan_decode_soft_batch(
    const bobcat_plan_t *plan,
    size_t word_bits,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    size_t words,
    const void *aux_ptr, size_t aux_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *dec_ptr, size_t dec_bytes,
    bobcat_rx_t *rxs_scratch,
    bobcat_soft_result_t *reports, size_t report_count
) {
    const size_t elem_bytes = (rx_data_width == 8u) ? 1u : 2u;
    const uint8_t *base_data = (const uint8_t *)rx_data_ptr;
    for (size_t w = 0u; w < words; ++w) {
        rxs_scratch[w] = bobcat_go_make_rx(
            &policy,
            (const void *)(base_data + w * word_bits * elem_bytes),
            word_bits,
            rx_data_width,
            rx_ref_ptr,
            rx_ref_count,
            rx_ref_width);
    }
    bobcat_ro_t aux = bobcat_go_ro(aux_ptr, aux_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t dec = bobcat_go_rw(dec_ptr, dec_bytes);
    bobcat_status_t st = bobcat_plan_decode_soft(plan, rxs_scratch, aux, ws, dec, reports, report_count);
    memset(rxs_scratch, 0, words * sizeof(bobcat_rx_t));
    return st;
}

static inline bobcat_go_size_res_t bobcat_go_verify_workspace_bytes(size_t count) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_verify_workspace_bytes(count, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_quantize(
    const bobcat_context_t *ctx,
    bobcat_channel_model_t channel,
    const int16_t *samples_ptr, size_t samples_bytes,
    uint32_t width,
    void *llrs_ptr, size_t llrs_bytes
) {
    bobcat_ro_t in = bobcat_go_ro(samples_ptr, samples_bytes);
    bobcat_rw_t out = bobcat_go_rw(llrs_ptr, llrs_bytes);
    return bobcat_quantize(ctx, &channel, in, width, out);
}

static inline bobcat_status_t bobcat_go_llr_accumulate(
    const bobcat_context_t *ctx,
    int16_t *accum_ptr,
    const int8_t *frame_ptr,
    const uint8_t *mask_ptr,
    size_t mask_bytes,
    size_t len,
    uint16_t confidence_weight
) {
    const uint8_t *m = (mask_bytes == 0u) ? NULL : mask_ptr;
    return bobcat_llr_accumulate(
        ctx,
        accum_ptr,
        frame_ptr,
        m,
        len,
        confidence_weight);
}

static inline bobcat_status_t bobcat_go_llr_finalize_i8(
    const bobcat_context_t *ctx,
    const int16_t *accum_ptr,
    int8_t *out_ptr,
    size_t len
) {
    return bobcat_llr_finalize_i8(ctx, accum_ptr, out_ptr, len);
}

static inline bobcat_go_vres_t bobcat_go_verify(
    const bobcat_context_t *ctx,
    bobcat_verify_policy_t policy,
    bobcat_evidence_t evidence,
    const bobcat_candidate_t *list, size_t count,
    void *ws_ptr, size_t ws_bytes
) {
    bobcat_go_vres_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    out.status = bobcat_verify(ctx, &policy, &evidence, list, count, ws, &out.result);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_rs1b_workspace_bytes(
    bobcat_rs1b_params_t p, size_t words
) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_rs1b_workspace_bytes(&p, words, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_rs1b_encode(
    const bobcat_context_t *ctx,
    bobcat_rs1b_params_t p,
    size_t words,
    const void *msg_ptr, size_t msg_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *cw_ptr, size_t cw_bytes
) {
    bobcat_ro_t msg = bobcat_go_ro(msg_ptr, msg_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t cw = bobcat_go_rw(cw_ptr, cw_bytes);
    return bobcat_rs1b_encode(ctx, &p, words, msg, ws, cw);
}

static inline bobcat_status_t bobcat_go_rs1b_decode(
    const bobcat_context_t *ctx,
    bobcat_rs1b_params_t p,
    size_t words,
    const void *rx_ptr, size_t rx_bytes,
    const void *er_ptr, size_t er_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes,
    bobcat_hard_result_t *reports, size_t report_count
) {
    bobcat_ro_t rx = bobcat_go_ro(rx_ptr, rx_bytes);
    bobcat_ro_t er = bobcat_go_ro(er_ptr, er_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t out = bobcat_go_rw(out_ptr, out_bytes);
    return bobcat_rs1b_decode(ctx, &p, words, rx, er, ws, out, reports, report_count);
}

static inline bobcat_status_t bobcat_go_rs1b_decode_soft(
    const bobcat_context_t *ctx,
    bobcat_rs1b_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    size_t words,
    const void *er_ptr, size_t er_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes,
    bobcat_rx_t *rxs_scratch,
    bobcat_soft_result_t *reports, size_t report_count
) {
    if (p.n == 0u || p.n > 255u || p.k == 0u || p.k >= p.n ||
        words == 0u || words > BOBCAT_MAX_WORDS ||
        (rx_data_width != 8u && rx_data_width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t word_bits = (size_t)p.n * 8u;
    const size_t elem_bytes = (rx_data_width == 8u) ? 1u : 2u;
    if (words > (SIZE_MAX / word_bits) || rx_data_count != words * word_bits ||
        rx_data_count > (SIZE_MAX / elem_bytes)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint8_t *base_data = (const uint8_t *)rx_data_ptr;
    for (size_t w = 0u; w < words; ++w) {
        rxs_scratch[w] = bobcat_go_make_rx(
            &policy,
            (const void *)(base_data + w * word_bits * elem_bytes),
            word_bits,
            rx_data_width,
            rx_ref_ptr,
            rx_ref_count,
            rx_ref_width);
    }
    bobcat_ro_t er = bobcat_go_ro(er_ptr, er_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t out = bobcat_go_rw(out_ptr, out_bytes);
    bobcat_status_t st = bobcat_rs1b_decode_soft(
        ctx, &p, rxs_scratch, words, er, ws, out, reports, report_count);
    memset(rxs_scratch, 0, words * sizeof(bobcat_rx_t));
    return st;
}

static inline bobcat_go_size_res_t bobcat_go_golay_short_workspace_bytes(bobcat_golay_short_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_golay_short_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_golay_short_encode(
    const bobcat_context_t *ctx,
    bobcat_golay_short_params_t p,
    const void *data_ptr, size_t data_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *cw_ptr, size_t cw_bytes
) {
    bobcat_ro_t data = bobcat_go_ro(data_ptr, data_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t cw = bobcat_go_rw(cw_ptr, cw_bytes);
    return bobcat_golay_short_encode(ctx, &p, data, ws, cw);
}

static inline bobcat_go_hard_res_t bobcat_go_golay_short_decode(
    const bobcat_context_t *ctx,
    bobcat_golay_short_params_t p,
    const void *rx_ptr, size_t rx_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_hard_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_ro_t rx = bobcat_go_ro(rx_ptr, rx_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_golay_short_decode(ctx, &p, rx, ws, data, &out.result);
    return out;
}

static inline bobcat_go_soft_res_t bobcat_go_golay_short_decode_soft(
    const bobcat_context_t *ctx,
    bobcat_golay_short_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_golay_short_decode_soft(ctx, &p, &rx, ws, data, &out.result);
    return out;
}

static inline bobcat_go_short_batch_res_t bobcat_go_short_decode_batch(
    const bobcat_context_t *ctx,
    bobcat_golay_short_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    size_t looks,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes,
    bobcat_short_look_t *look_reports, size_t look_report_count
) {
    bobcat_go_short_batch_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_short_decode_batch(
        ctx, &p, &rx, looks, ws, data, &out.result, look_reports, look_report_count);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_viterbi_wava_workspace_bytes(bobcat_viterbi_wava_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_viterbi_wava_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_viterbi_wava_encode(
    const bobcat_context_t *ctx,
    bobcat_viterbi_wava_params_t p,
    const void *data_ptr, size_t data_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *coded_ptr, size_t coded_bytes
) {
    bobcat_ro_t data = bobcat_go_ro(data_ptr, data_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t coded = bobcat_go_rw(coded_ptr, coded_bytes);
    return bobcat_viterbi_wava_encode(ctx, &p, data, ws, coded);
}

static inline bobcat_go_soft_res_t bobcat_go_viterbi_wava_decode(
    const bobcat_context_t *ctx,
    bobcat_viterbi_wava_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_viterbi_wava_decode(ctx, &p, &rx, ws, data, &out.result);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_mlse_workspace_bytes(bobcat_mlse_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_mlse_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_go_soft_res_t bobcat_go_mlse_decode(
    const bobcat_context_t *ctx,
    bobcat_mlse_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_mlse_decode(ctx, &p, &rx, ws, data, &out.result);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_osd_workspace_bytes(
    bobcat_osd_params_t p,
    const void *gen_ptr, size_t gen_bytes
) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    p.generator = bobcat_go_ro(gen_ptr, gen_bytes);
    out.status = bobcat_osd_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_osd_encode(
    const bobcat_context_t *ctx,
    bobcat_osd_params_t p,
    const void *gen_ptr, size_t gen_bytes,
    const void *data_ptr, size_t data_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *cw_ptr, size_t cw_bytes
) {
    p.generator = bobcat_go_ro(gen_ptr, gen_bytes);
    bobcat_ro_t data = bobcat_go_ro(data_ptr, data_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t cw = bobcat_go_rw(cw_ptr, cw_bytes);
    return bobcat_osd_encode(ctx, &p, data, ws, cw);
}

static inline bobcat_go_soft_res_t bobcat_go_osd_decode(
    const bobcat_context_t *ctx,
    bobcat_osd_params_t p,
    const void *gen_ptr, size_t gen_bytes,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    p.generator = bobcat_go_ro(gen_ptr, gen_bytes);
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_osd_decode(ctx, &p, &rx, ws, data, &out.result);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_ldpc_hf_workspace_bytes(bobcat_ldpc_hf_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_ldpc_hf_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_ldpc_hf_encode(
    const bobcat_context_t *ctx,
    bobcat_ldpc_hf_params_t p,
    const void *data_ptr, size_t data_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *cw_ptr, size_t cw_bytes
) {
    bobcat_ro_t data = bobcat_go_ro(data_ptr, data_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t cw = bobcat_go_rw(cw_ptr, cw_bytes);
    return bobcat_ldpc_hf_encode(ctx, &p, data, ws, cw);
}

static inline bobcat_go_soft_res_t bobcat_go_ldpc_hf_decode(
    const bobcat_context_t *ctx,
    bobcat_ldpc_hf_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_ldpc_hf_decode(ctx, &p, &rx, ws, data, &out.result);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_vara_hf_workspace_bytes(bobcat_vara_hf_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_vara_hf_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_vara_hf_state_bytes(bobcat_vara_hf_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_vara_hf_state_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_vara_hf_init(
    const bobcat_context_t *ctx,
    bobcat_vara_hf_params_t p,
    bobcat_verify_policy_t policy,
    void *storage_ptr, size_t storage_bytes,
    bobcat_vara_state_t **out
) {
    bobcat_rw_t storage = bobcat_go_rw(storage_ptr, storage_bytes);
    return bobcat_vara_hf_init(ctx, &p, &policy, storage, out);
}

static inline bobcat_status_t bobcat_go_vara_hf_qrn(
    const bobcat_context_t *ctx,
    bobcat_qrn_params_t p,
    const int16_t *res_ptr, size_t res_bytes,
    const int16_t *mat_ptr, size_t mat_bytes,
    uint32_t *var_ptr, size_t var_bytes,
    int16_t *llrs_ptr, size_t llrs_bytes
) {
    bobcat_ro_t res = bobcat_go_ro(res_ptr, res_bytes);
    bobcat_ro_t mat = bobcat_go_ro(mat_ptr, mat_bytes);
    bobcat_rw_t var = bobcat_go_rw(var_ptr, var_bytes);
    bobcat_rw_t llrs = bobcat_go_rw(llrs_ptr, llrs_bytes);
    return bobcat_vara_hf_qrn(ctx, &p, res, mat, var, llrs);
}

static inline bobcat_status_t bobcat_go_vara_hf_control_encode(
    const bobcat_context_t *ctx,
    bobcat_vara_hf_params_t p,
    bobcat_round_t round,
    void *ws_ptr, size_t ws_bytes,
    void *coded_ptr, size_t coded_bytes
) {
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t coded = bobcat_go_rw(coded_ptr, coded_bytes);
    return bobcat_vara_hf_control_encode(ctx, &p, &round, ws, coded);
}

static inline bobcat_go_round_res_t bobcat_go_vara_hf_control_decode(
    const bobcat_context_t *ctx,
    bobcat_vara_hf_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes
) {
    bobcat_go_round_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    out.status = bobcat_vara_hf_control_decode(ctx, &p, &rx, ws, &out.round, &out.result);
    return out;
}

static inline bobcat_status_t bobcat_go_vara_hf_encode(
    const bobcat_context_t *ctx,
    bobcat_vara_hf_params_t p,
    bobcat_round_t round,
    const void *data_ptr, size_t data_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *tx_ptr, size_t tx_bytes
) {
    bobcat_ro_t data = bobcat_go_ro(data_ptr, data_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t tx = bobcat_go_rw(tx_ptr, tx_bytes);
    return bobcat_vara_hf_encode(ctx, &p, &round, data, ws, tx);
}

static inline bobcat_status_t bobcat_go_vara_hf_combine(
    const bobcat_context_t *ctx,
    bobcat_vara_state_t *state,
    bobcat_round_t round,
    int omit_policy,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes
) {
    const bobcat_verify_policy_t *pol_ptr = omit_policy ? NULL : &policy;
    bobcat_rx_t rx = bobcat_go_make_rx(
        pol_ptr, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    return bobcat_vara_hf_combine(ctx, state, &round, &rx, ws);
}

static inline bobcat_go_soft_res_t bobcat_go_vara_hf_decode(
    const bobcat_context_t *ctx,
    const bobcat_vara_state_t *state,
    void *ws_ptr, size_t ws_bytes,
    void *data_ptr, size_t data_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(data_ptr, data_bytes);
    out.status = bobcat_vara_hf_decode(ctx, state, ws, data, &out.result);
    return out;
}

static inline bobcat_status_t bobcat_go_vara_hf_ack(
    const bobcat_context_t *ctx,
    const bobcat_vara_state_t *state,
    const void *trusted_ptr, size_t trusted_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *coded_ptr, size_t coded_bytes
) {
    bobcat_ro_t trusted = bobcat_go_ro(trusted_ptr, trusted_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t coded = bobcat_go_rw(coded_ptr, coded_bytes);
    return bobcat_vara_hf_ack(ctx, state, trusted, ws, coded);
}

static inline bobcat_go_size_res_t bobcat_go_adsb_workspace_bytes(bobcat_adsb_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_adsb_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_adsb_encode(
    const bobcat_context_t *ctx,
    bobcat_adsb_params_t p,
    const void *payload_ptr, size_t payload_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *frame_ptr, size_t frame_bytes
) {
    bobcat_ro_t payload = bobcat_go_ro(payload_ptr, payload_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t frame = bobcat_go_rw(frame_ptr, frame_bytes);
    return bobcat_adsb_encode(ctx, &p, payload, ws, frame);
}

static inline bobcat_go_soft_res_t bobcat_go_adsb_decode(
    const bobcat_context_t *ctx,
    bobcat_adsb_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    const int16_t *sums_ptr, size_t sums_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *frame_ptr, size_t frame_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_ro_t sums = bobcat_go_ro(sums_ptr, sums_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t frame = bobcat_go_rw(frame_ptr, frame_bytes);
    out.status = bobcat_adsb_decode(ctx, &p, &rx, sums, ws, frame, &out.result);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_ble_workspace_bytes(bobcat_ble_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_ble_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_ble_encode(
    const bobcat_context_t *ctx,
    bobcat_ble_params_t p,
    const void *pdu_ptr, size_t pdu_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *chips_ptr, size_t chips_bytes
) {
    bobcat_ro_t pdu = bobcat_go_ro(pdu_ptr, pdu_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t chips = bobcat_go_rw(chips_ptr, chips_bytes);
    return bobcat_ble_encode(ctx, &p, pdu, ws, chips);
}

static inline bobcat_go_soft_res_t bobcat_go_ble_decode(
    const bobcat_context_t *ctx,
    bobcat_ble_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *pdu_ptr, size_t pdu_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t pdu = bobcat_go_rw(pdu_ptr, pdu_bytes);
    out.status = bobcat_ble_decode(ctx, &p, &rx, ws, pdu, &out.result);
    return out;
}

static inline bobcat_go_size_res_t bobcat_go_rfid_workspace_bytes(bobcat_rfid_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_rfid_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_rfid_encode(
    const bobcat_context_t *ctx,
    bobcat_rfid_params_t p,
    const void *payload_ptr, size_t payload_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *coded_ptr, size_t coded_bytes
) {
    bobcat_ro_t payload = bobcat_go_ro(payload_ptr, payload_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t coded = bobcat_go_rw(coded_ptr, coded_bytes);
    return bobcat_rfid_encode(ctx, &p, payload, ws, coded);
}

static inline bobcat_go_soft_res_t bobcat_go_rfid_decode(
    const bobcat_context_t *ctx,
    bobcat_rfid_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_rfid_decode(ctx, &p, &rx, ws, data, &out.result);
    return out;
}


typedef struct {
    bobcat_status_t status;
    bobcat_qr_model2_geometry_t geom;
} bobcat_go_qr_geom_res_t;

static inline bobcat_go_size_res_t bobcat_go_tpc_workspace_bytes(bobcat_tpc_params_t p) {
    bobcat_go_size_res_t out = { BOBCAT_OK, 0u };
    out.status = bobcat_tpc_workspace_bytes(&p, &out.bytes);
    return out;
}

static inline bobcat_status_t bobcat_go_tpc_encode(
    const bobcat_context_t *ctx,
    bobcat_tpc_params_t p,
    const void *data_ptr, size_t data_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *cw_ptr, size_t cw_bytes
) {
    bobcat_ro_t data = bobcat_go_ro(data_ptr, data_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t cw = bobcat_go_rw(cw_ptr, cw_bytes);
    return bobcat_tpc_encode(ctx, &p, data, ws, cw);
}

static inline bobcat_go_hard_res_t bobcat_go_tpc_decode(
    const bobcat_context_t *ctx,
    bobcat_tpc_params_t p,
    const void *rx_ptr, size_t rx_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_hard_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_ro_t rx = bobcat_go_ro(rx_ptr, rx_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_tpc_decode(ctx, &p, rx, ws, data, &out.result);
    return out;
}

static inline bobcat_go_soft_res_t bobcat_go_tpc_decode_soft(
    const bobcat_context_t *ctx,
    bobcat_tpc_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_tpc_decode_soft(ctx, &p, &rx, ws, data, &out.result);
    return out;
}

static inline bobcat_go_qr_geom_res_t bobcat_go_qr_model2_geometry(bobcat_qr_model2_params_t p) {
    bobcat_go_qr_geom_res_t out;
    memset(&out, 0, sizeof(out));
    out.status = bobcat_qr_model2_geometry(&p, &out.geom);
    return out;
}

static inline bobcat_status_t bobcat_go_qr_model2_encode(
    const bobcat_context_t *ctx,
    bobcat_qr_model2_params_t p,
    const void *data_ptr, size_t data_bytes,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_ro_t data = bobcat_go_ro(data_ptr, data_bytes);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t out = bobcat_go_rw(out_ptr, out_bytes);
    return bobcat_qr_model2_encode(ctx, &p, data, ws, out);
}

static inline bobcat_go_soft_res_t bobcat_go_qr_model2_decode_soft(
    const bobcat_context_t *ctx,
    bobcat_qr_model2_params_t p,
    bobcat_verify_policy_t policy,
    const void *rx_data_ptr, size_t rx_data_count, uint32_t rx_data_width,
    const void *rx_ref_ptr, size_t rx_ref_count, uint32_t rx_ref_width,
    void *ws_ptr, size_t ws_bytes,
    void *out_ptr, size_t out_bytes
) {
    bobcat_go_soft_res_t out;
    memset(&out, 0, sizeof(out));
    bobcat_rx_t rx = bobcat_go_make_rx(
        &policy, rx_data_ptr, rx_data_count, rx_data_width,
        rx_ref_ptr, rx_ref_count, rx_ref_width);
    bobcat_rw_t ws = bobcat_go_ws_rw(ws_ptr, ws_bytes);
    bobcat_rw_t data = bobcat_go_rw(out_ptr, out_bytes);
    out.status = bobcat_qr_model2_decode_soft(ctx, &p, &rx, ws, data, &out.result);
    return out;
}

#endif /* BOBCAT_GO_BRIDGE_H */
