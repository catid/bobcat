/*
 * Bobcat 2.0.0 — Linker `--wrap=malloc/calloc/realloc/aligned_alloc/posix_memalign/free`
 * Zero-Heap-Allocation Verification Across Four Bit-FEC Regimes & Layer-2 Helpers
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <bobcat/bobcat.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(BOBCAT_HAS_LD_WRAP_ALLOC)
static volatile uint64_t g_wrap_armed = 0u;
static volatile uint64_t g_wrap_hits = 0u;

extern "C" {
void *__real_malloc(size_t sz);
void *__real_calloc(size_t n, size_t sz);
void *__real_realloc(void *p, size_t sz);
void *__real_aligned_alloc(size_t al, size_t sz);
int   __real_posix_memalign(void **memptr, size_t al, size_t sz);
void  __real_free(void *p);

void *__wrap_malloc(size_t sz) {
    if (__atomic_load_n(&g_wrap_armed, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&g_wrap_hits, 1u, __ATOMIC_RELAXED);
    }
    return __real_malloc(sz);
}
void *__wrap_calloc(size_t n, size_t sz) {
    if (__atomic_load_n(&g_wrap_armed, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&g_wrap_hits, 1u, __ATOMIC_RELAXED);
    }
    return __real_calloc(n, sz);
}
void *__wrap_realloc(void *p, size_t sz) {
    if (__atomic_load_n(&g_wrap_armed, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&g_wrap_hits, 1u, __ATOMIC_RELAXED);
    }
    return __real_realloc(p, sz);
}
void *__wrap_aligned_alloc(size_t al, size_t sz) {
    if (__atomic_load_n(&g_wrap_armed, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&g_wrap_hits, 1u, __ATOMIC_RELAXED);
    }
    return __real_aligned_alloc(al, sz);
}
int __wrap_posix_memalign(void **memptr, size_t al, size_t sz) {
    if (__atomic_load_n(&g_wrap_armed, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&g_wrap_hits, 1u, __ATOMIC_RELAXED);
    }
    return __real_posix_memalign(memptr, al, sz);
}
void __wrap_free(void *p) {
    if (p != nullptr && __atomic_load_n(&g_wrap_armed, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&g_wrap_hits, 1u, __ATOMIC_RELAXED);
    }
    __real_free(p);
}
} // extern "C"
#endif

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

namespace {

alignas(64) static uint8_t g_ws_l2[524288];
static uint8_t g_msg[8192];
static uint8_t g_cw[8192];
static uint8_t g_out[8192];
static int8_t  g_llr[65536];
static int16_t g_raw_q3[1024];
static int8_t  g_box_out[1024];

struct SipCtx {
    uint32_t n_bits;
    uint32_t frame_id;
    uint8_t  mk[16];
    uint8_t  wk[16];
};

static bool verify_sip_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const auto *c = static_cast<const SipCtx *>(opaque);
    return bobcat_sip40_open(c->n_bits, k_bits, c->frame_id, c->mk, c->wk, cand, nullptr) == BOBCAT_OK;
}

} // namespace

int main() {
    static int16_t q8[65536];
    alignas(64) static uint8_t plan[524288];
    SipCtx sctx{};
    sctx.frame_id = 77u;
    for (int i = 0; i < 16; ++i) {
        sctx.mk[i] = static_cast<uint8_t>(0x10 + i);
        sctx.wk[i] = static_cast<uint8_t>(0x90 + i);
    }
    for (int i = 0; i < 1024; ++i) {
        g_raw_q3[i] = static_cast<int16_t>((i - 512) / 2);
        g_msg[i] = static_cast<uint8_t>(i * 31 + 7);
    }

    (void)bobcat_detected_isa();

#if defined(BOBCAT_HAS_LD_WRAP_ALLOC)
    __atomic_store_n(&g_wrap_hits, 0u, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g_wrap_armed, 1u, __ATOMIC_SEQ_CST);
#endif

    static constexpr uint32_t kShapes[][2] = {
        {64u,    64u},
        {64u,    1u},
        {64u,    48u},
        {128u,   127u},
        {256u,   8u},
        {512u,   256u},
        {512u,   384u},
        {1024u,  960u},
        {4096u,  2048u},
        {65536u, 32768u},
    };

    for (size_t s = 0u; s < sizeof(kShapes) / sizeof(kShapes[0]); ++s) {
        const uint32_t n = kShapes[s][0];
        const uint32_t k = kShapes[s][1];

        if (k >= 48u) {
            sctx.n_bits = n;
            CHECK(bobcat_sip40_seal(n, k, sctx.frame_id, sctx.mk, sctx.wk, g_msg, g_out) == BOBCAT_OK);
            CHECK(bobcat_encode(n, k, g_out, g_cw) == BOBCAT_OK);
        } else {
            g_out[0] = 1u;
            CHECK(bobcat_encode(n, k, g_out, g_cw) == BOBCAT_OK);
        }

        for (uint32_t i = 0u; i < n; ++i) {
            const uint8_t bit = static_cast<uint8_t>((g_cw[i >> 3u] >> (i & 7u)) & 1u);
            g_llr[i] = (bit != 0u) ? static_cast<int8_t>(-22) : static_cast<int8_t>(22);
        }
        if (k < n) {
            g_llr[11u % n] = static_cast<int8_t>(-g_llr[11u % n]);
        }

        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        if (k >= 48u) {
            opts.verify_cb = &verify_sip_cb;
            opts.verify_ctx = &sctx;
        } else {
            opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
        }
        if (n > 4096u) {
            opts.flags |= BOBCAT_FLAG_LOW_RAM_32K;
        }
        const size_t req = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
        bobcat_diag_t diag{};
        CHECK(bobcat_decode_soft(n, k, g_llr, &opts, g_ws_l2, req, g_out, &diag) == BOBCAT_OK);
        for (uint32_t i = 0; i < n; ++i)
            q8[i] = int16_t(g_llr[i] * 16);
        const size_t bytes = bobcat_plan_bytes(n, k);
        CHECK(bytes <= sizeof(plan));
        CHECK(bobcat_fec_plan_init(n, k, plan, bytes) == BOBCAT_OK);
        CHECK(bobcat_decode_soft_q8(n, k, q8, &opts, g_ws_l2, req, g_out, &diag) == BOBCAT_OK);
        CHECK(bobcat_decode_soft_q8_with_plan(plan, q8, &opts, g_ws_l2, req, g_out, &diag) == BOBCAT_OK);
        CHECK(bobcat_decode_hard(n, k, g_cw, &opts, g_ws_l2, req, g_out, &diag) == BOBCAT_OK);
    }

    CHECK(bobcat_glare_filter_q4(g_raw_q3, nullptr, 1024u, g_llr) == BOBCAT_OK);
    CHECK(bobcat_glare_filter_q4(g_raw_q3, g_cw, 1024u, g_llr) == BOBCAT_OK);
    CHECK(bobcat_glare_filter_quads224_q4(g_raw_q3, nullptr, 224u, g_llr) == BOBCAT_OK);
    CHECK(bobcat_glare_filter_quads224_q4(g_raw_q3, g_cw, 144u, g_llr) == BOBCAT_OK);
    {
        bobcat_decode_opts_t gopts = bobcat_decode_opts_default();
        gopts.flags = BOBCAT_FLAG_GREEDY_ONLY | BOBCAT_FLAG_ALLOW_UNVERIFIED;
        const size_t greq = bobcat_scratch_bytes(512u, 256u, gopts.effort, gopts.flags);
        CHECK(greq == 8192u);
        bobcat_diag_t gdiag{};
        CHECK(bobcat_encode(512u, 256u, g_msg, g_cw) == BOBCAT_OK);
        CHECK(bobcat_decode_hard(512u, 256u, g_cw, &gopts, g_ws_l2, greq, g_out, &gdiag) == BOBCAT_OK);
    }
    CHECK(bobcat_boxplus_q4_array(g_llr, g_llr, 1024u, g_box_out) == BOBCAT_OK);
    CHECK(bobcat_combine_xor_q4(1024u, g_llr, g_box_out, g_cw, g_llr) == BOBCAT_OK);

#if defined(BOBCAT_HAS_LD_WRAP_ALLOC)
    __atomic_store_n(&g_wrap_armed, 0u, __ATOMIC_SEQ_CST);
    const uint64_t hits = __atomic_load_n(&g_wrap_hits, __ATOMIC_SEQ_CST);
    CHECK(hits == 0u);
    printf("PASS: test_fec_wrap_alloc (0 --wrap=malloc/calloc/realloc/aligned_alloc/posix_memalign/free calls)\n");
#else
    printf("PASS: test_fec_wrap_alloc (non-GNU-ld fallback mode)\n");
#endif
    return 0;
}
