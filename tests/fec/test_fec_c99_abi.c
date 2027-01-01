/*
 * Bobcat 2.0.0 — Pure C99 26-Export BOBCAT_2.0 ABI & Layout Verification
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Compiles strictly under `-std=c99 -Wall -Wextra -Wpedantic -Wpadded -fshort-enums -Werror`
 * against `libbobcat` (`bobcat/bobcat.h`) without `libbobcat_soft_decision`.
 */

#include <bobcat/bobcat.h>
#ifdef bobcat_plan_init
#error "Bit-FEC must leave the standards plan initializer available"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

struct sip_cb_ctx {
    uint32_t n_bits;
    uint32_t frame_id;
    uint8_t mac_key[16];
    uint8_t wht_key[16];
};

static bool verify_sip40_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const struct sip_cb_ctx *c = (const struct sip_cb_ctx *)opaque;
    return bobcat_sip40_open(
        c->n_bits, k_bits, c->frame_id, c->mac_key, c->wht_key, cand, NULL) == BOBCAT_OK;
}

static bool verify_exact_byte0_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    const uint8_t *expected = (const uint8_t *)opaque;
    return memcmp(cand, expected, bobcat_packed_bytes(k_bits)) == 0;
}

static bool verify_always_false_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    (void)cand;
    (void)k_bits;
    (void)opaque;
    return false;
}

struct dedup_log_ctx {
    uint32_t count;
    uint32_t dup_hits;
    uint8_t seen[16][128];
};

static bool verify_reject_check_dedup_cb(const uint8_t *cand, uint32_t k_bits, void *opaque) {
    struct dedup_log_ctx *log = (struct dedup_log_ctx *)opaque;
    const size_t kb = bobcat_packed_bytes(k_bits);
    uint32_t i;
    for (i = 0u; i < log->count && i < 16u; ++i) {
        if (memcmp(log->seen[i], cand, kb) == 0) {
            ++log->dup_hits;
        }
    }
    if (log->count < 16u) {
        memcpy(log->seen[log->count], cand, kb);
    }
    ++log->count;
    return false;
}

static bool reject_counted(const uint8_t *candidate, uint32_t k, void *ctx) {
    uint32_t *calls = (uint32_t *)ctx;
    (void)candidate;
    (void)k;
    ++*calls;
    return false;
}

static void verify_decode_limits(void *ws) {
    static const uint32_t pins[] = {64u, 1u, 63u};
    static const uint32_t shapes[][2] = {{64u, 32u}, {512u, 511u}};
    int8_t soft[512];
    int16_t wide[512];
    uint8_t mask[64] = {1}, bits[64] = {1}, out[64], saved[64];
    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
    bobcat_diag_t diag;
    uint32_t i, j;
    memset(out, 0xa5, sizeof(out));
    memcpy(saved, out, sizeof(saved));
    opts.known_mask = mask;
    opts.known_bits = bits;
    opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED | BOBCAT_FLAG_GREEDY_ONLY;
    for (i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i) {
        /* An erasure or contradiction at a required bit cannot pass a hard check. */
        for (j = 0; j < 64u; ++j) {
            soft[j] = 32;
            wide[j] = 512;
        }
        for (j = 0; j < 2; ++j) {
            /* The erasure agrees with the pinned zero on a sign-only
             * path. Only explicit erasure handling can reject it. */
            bits[0] = (uint8_t)(j == 0u);
            if (j) {
                soft[0] = 0;
                wide[0] = 0;
            }
            CHECK(bobcat_decode_soft(64, pins[i], soft, &opts, ws, 8192, out, &diag) ==
                  BOBCAT_ERR_UNCORRECTABLE);
            CHECK(!diag.verify_calls && !memcmp(out, saved, sizeof(out)));
            CHECK(bobcat_decode_soft_q8(64, pins[i], wide, &opts, ws, 8192, out, &diag) ==
                  BOBCAT_ERR_UNCORRECTABLE);
            CHECK(!diag.verify_calls && !memcmp(out, saved, sizeof(out)));
        }
    }
    memset(soft, 0, sizeof(soft));
    memset(wide, 0, sizeof(wide));
    opts = bobcat_decode_opts_default();
    opts.verify_cb = reject_counted;
    for (i = 0; i < sizeof(shapes) / sizeof(shapes[0]); ++i) {
        const uint32_t n = shapes[i][0], k = shapes[i][1];
        const size_t bytes = bobcat_scratch_bytes(n, k, opts.effort, opts.flags);
        uint32_t calls = 0;
        opts.verify_ctx = &calls;
        for (j = 64; j <= 65; ++j) {
            const bobcat_status_t expected =
                j == 64 ? BOBCAT_ERR_BUDGET_EXHAUSTED : BOBCAT_ERR_REJECTED_UNVERIFIED;
            int q8;
            opts.max_verify_calls = j;
            for (q8 = 0; q8 < 2; ++q8) {
                bobcat_status_t status;
                calls = 0;
                status = q8 ? bobcat_decode_soft_q8(n, k, wide, &opts, ws, bytes, out, &diag)
                            : bobcat_decode_soft(n, k, soft, &opts, ws, bytes, out, &diag);
                CHECK(status == expected && calls == 64 && diag.verify_calls == calls);
                CHECK(!!(diag.flags_out & BOBCAT_DIAG_FLAG_BUDGET_HIT) == (j == 64));
                CHECK(!memcmp(out, saved, sizeof(out)));
            }
        }
    }
}

static void verify_decode_aliasing(void *ws) {
    union storage {
        bobcat_diag_t diag;
        uint8_t pins[64];
        int8_t q4[512];
        int16_t q8[512];
    } mask, bits, frame;
    bobcat_decode_opts_t opts = bobcat_decode_opts_default();
    bobcat_diag_t diag;
    uint8_t out[64], ref_out[64], ref_diag[sizeof(diag)], ref_opts[sizeof(opts)];
    const size_t bytes = 32768;
    memset(&mask, 0, sizeof(mask));
    memset(&bits, 0, sizeof(bits));
    memset(&frame, 0, sizeof(frame));
    memset(&diag, 0xa5, sizeof(diag));
    memcpy(ref_diag, &diag, sizeof(diag));
    memset(out, 0x5a, sizeof(out));
    memcpy(ref_out, out, sizeof(out));
    opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED | BOBCAT_FLAG_LOW_RAM_32K;
    opts.known_mask = mask.pins;
    opts.known_bits = bits.pins;
    memcpy(ref_opts, &opts, sizeof(opts));
    CHECK(bobcat_decode_soft(0, 0, frame.q4, &opts, ws, bytes, out, &diag) == BOBCAT_ERR_INVALID_ARG);
    CHECK(!memcmp(ref_diag, &diag, sizeof(diag)));
    CHECK(bobcat_decode_soft(512, 256, frame.q4, &opts, ws, bytes, out, &frame.diag) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft_q8(512, 256, frame.q8, &opts, ws, bytes, out, &frame.diag) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_hard(512, 256, frame.pins, &opts, ws, bytes, out, &frame.diag) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft(512, 256, frame.q4, &opts, ws, bytes, out, &mask.diag) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft(512, 256, frame.q4, &opts, ws, bytes, out, &bits.diag) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft(512, 256, frame.q4, &opts, ws, bytes, out,
                             (bobcat_diag_t *)(void *)&opts) == BOBCAT_ERR_OVERLAP);
    CHECK(bobcat_decode_soft(512, 256, frame.q4, &opts, ws, bytes,
                             (uint8_t *)(void *)&opts, &diag) == BOBCAT_ERR_OVERLAP);
    memcpy(ws, &opts, sizeof(opts));
    CHECK(bobcat_decode_soft(512, 256, frame.q4, (const bobcat_decode_opts_t *)ws, ws, bytes, out,
                             &diag) == BOBCAT_ERR_OVERLAP);
    CHECK(!memcmp(ref_diag, &diag, sizeof(diag)) && !memcmp(out, ref_out, sizeof(out)));
    CHECK(!memcmp(&opts, ref_opts, sizeof(opts)) && !memcmp(ws, ref_opts, sizeof(opts)));
}

int main(void) {
    static uint8_t raw_ws[524288u + 128u];
    uintptr_t aligned = ((uintptr_t)raw_ws + 63u) & ~(uintptr_t)63u;
    void *ws64 = (void *)aligned;

    verify_decode_limits(ws64);
    verify_decode_aliasing(ws64);

    /* 01-06. ABI metadata, enums under -fshort-enums, and status/ISA strings */
    CHECK(sizeof(bobcat_wire_t) == 4u);
    CHECK(sizeof(bobcat_plan_info_t) == 40u);
    CHECK(offsetof(bobcat_plan_info_t, wire_fingerprint_u64) == 0u);
    CHECK(offsetof(bobcat_plan_info_t, wire_id) == 16u);
    CHECK(offsetof(bobcat_plan_info_t, scratch_bytes_greedy) == 36u);
    CHECK(sizeof(bobcat_status_t) == 4u);
    CHECK(sizeof(bobcat_isa_t) == 4u);
    CHECK(sizeof(bobcat_effort_t) == 4u);
    CHECK(sizeof(bobcat_diag_t) == 24u);
    CHECK(bobcat_abi_version() == 0x00020000u);
    CHECK(strcmp(bobcat_version_string(), "2.0.0") == 0);
    CHECK(bobcat_workspace_alignment() == 64u);
    CHECK(bobcat_detected_isa() >= BOBCAT_ISA_SCALAR &&
          bobcat_detected_isa() <= BOBCAT_ISA_WASM_SIMD128);
    CHECK(strcmp(bobcat_isa_name(BOBCAT_ISA_SCALAR), "Scalar") == 0);
    CHECK(strcmp(bobcat_status_string(BOBCAT_OK), "BOBCAT_OK") == 0);
    CHECK(strcmp(bobcat_status_string(BOBCAT_ERR_OVERLAP), "BOBCAT_ERR_OVERLAP") == 0);

    {
        static uint8_t storage[65536u + 64u];
        void *plan = (void *)(((uintptr_t)storage + 63u) & ~(uintptr_t)63u);
        bobcat_plan_info_t info;
        uint8_t msg[2] = {0xe3u, 0x03u}, bits[12], out[2];
        int16_t q8[96];
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        const size_t size = bobcat_plan_bytes(96u, 10u);
        size_t i;
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = verify_exact_byte0_cb;
        opts.verify_ctx = msg;
        CHECK(size != 0u && size <= 65536u);
        CHECK(bobcat_fec_plan_init(96u, 10u, plan, size) == BOBCAT_OK);
        CHECK(bobcat_plan_info(plan, &info) == BOBCAT_OK);
        CHECK(info.n_bits == 96u && info.k_bits == 10u && info.plan_bytes == size);
        CHECK(info.wire_fingerprint_u64 == bobcat_wire_fingerprint(96u, 10u));
        CHECK(info.wire_id == BOBCAT_WIRE_FWHT && info.engine_id == 1u);
        CHECK(info.scratch_bytes_low_ram == 32768u && info.scratch_bytes_greedy == 8192u);
        CHECK(bobcat_encode_with_plan(plan, msg, bits) == BOBCAT_OK);
        for (i = 0; i < 96u; ++i)
            q8[i] = (bits[i >> 3] >> (i & 7u)) & 1u ? -30 : 30;
        CHECK(bobcat_decode_soft_q8(96u, 10u, q8, &opts, ws64, 32768u, out, NULL) == BOBCAT_OK);
        CHECK(memcmp(msg, out, 2u) == 0);
        memset(out, 0, sizeof(out));
        CHECK(bobcat_decode_soft_q8_with_plan(plan, q8, &opts, ws64, 32768u, out, NULL) == BOBCAT_OK);
        CHECK(memcmp(msg, out, 2u) == 0);
    }

    /* By-value C arguments must reach the C++ boundary without an enum load there. */
    bobcat_effort_t invalid_effort;
    bobcat_isa_t invalid_isa;
    memset(&invalid_effort, 0xff, sizeof(invalid_effort));
    memset(&invalid_isa, 0xff, sizeof(invalid_isa));
    CHECK(bobcat_scratch_bytes(224u, 104u, invalid_effort, 0u) == 0u);
    CHECK(strcmp(bobcat_isa_name(invalid_isa), "UNKNOWN") == 0);

    /* 07-08. Parameter bounds & scratch sizing across 1 .. 65,536 bits */
    CHECK(!bobcat_params_valid(0u, 0u));
    CHECK(!bobcat_params_valid(32u, 0u));
    CHECK(!bobcat_params_valid(32u, 33u));
    CHECK(!bobcat_params_valid(BOBCAT_MAX_N_BITS + 1u, 32u));
    CHECK(bobcat_params_valid(1u, 1u));
    CHECK(bobcat_params_valid(64u, 32u));
    CHECK(bobcat_params_valid(512u, 384u));
    CHECK(bobcat_params_valid(BOBCAT_MAX_N_BITS, 32768u));

    CHECK(BOBCAT_EFFORT_ULTRA_FAST == 0 && BOBCAT_EFFORT_FAST == 1 &&
          BOBCAT_EFFORT_BALANCED == 2 && BOBCAT_EFFORT_DEEP == 3);
    CHECK(bobcat_decode_opts_default().effort == BOBCAT_EFFORT_DEEP);
    CHECK(bobcat_scratch_bytes(64u, 32u, (bobcat_effort_t)4, 0u) == 0u);
    CHECK(bobcat_scratch_bytes(64u, 32u, BOBCAT_EFFORT_ULTRA_FAST, 0u) == 32768u);
    CHECK(bobcat_scratch_bytes(64u, 32u, BOBCAT_EFFORT_DEEP, 0u) == 32768u);
    CHECK(bobcat_scratch_bytes(512u, 256u, BOBCAT_EFFORT_DEEP, 0u) == 524288u);
    CHECK(bobcat_scratch_bytes(512u, 256u, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_LOW_RAM_32K) == 32768u);
    CHECK(bobcat_scratch_bytes(4096u, 2048u, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_LOW_RAM_32K) == 32768u);
    CHECK(bobcat_scratch_bytes(512u, 256u, BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_FLAG_GREEDY_ONLY) == 8192u);
    CHECK(bobcat_scratch_bytes(4096u, 2048u, BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_FLAG_GREEDY_ONLY) == 8192u);

    /* 09-11. C99 round trips for five representative shapes
     * (a) k == n (19/19), (b) k == 1 (23/1), (c) Short eBCH (64/32),
     * (d) TBCC R=3/4 (512/384), (e) QC-LDPC (2048/1024 + Sip40). */
    {
        const uint32_t shapes[4][2] = {
            { 19u, 19u },
            { 23u, 1u },
            { 64u, 32u },
            { 512u, 384u }
        };
        size_t s;
        for (s = 0u; s < 4u; ++s) {
            const uint32_t n = shapes[s][0];
            const uint32_t k = shapes[s][1];
            const size_t kb = bobcat_packed_bytes(k);
            uint8_t msg[64];
            uint8_t cw[64];
            int8_t llr[512];
            uint8_t out[64];
            bobcat_decode_opts_t opts = bobcat_decode_opts_default();
            bobcat_diag_t diag;
            size_t i;

            for (i = 0u; i < kb; ++i) {
                msg[i] = (uint8_t)(0x53u ^ (uint8_t)(i * 29u + s * 11u));
            }
            if ((k & 7u) != 0u) {
                msg[kb - 1u] &= (uint8_t)((1u << (k & 7u)) - 1u);
            }

            CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
            for (i = 0u; i < (size_t)n; ++i) {
                const uint8_t bit = (uint8_t)((cw[i >> 3u] >> (i & 7u)) & 1u);
                llr[i] = (bit != 0u) ? (int8_t)-22 : (int8_t)22;
            }
            if (n > k) {
                llr[3u % n] = (int8_t)(-llr[3u % n]);
            }

            opts.verify_cb = &verify_exact_byte0_cb;
            opts.verify_ctx = msg;
            memset(out, 0xEE, sizeof(out));
            CHECK(bobcat_decode_soft(n, k, llr, &opts, ws64, 524288u, out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, kb) == 0);

            memset(out, 0xDD, sizeof(out));
            CHECK(bobcat_decode_hard(n, k, cw, &opts, ws64, 524288u, out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, kb) == 0);
        }
    }

    /* 12-18. QC-LDPC Sip40 (2048, 1024) + Layer-2 helpers */
    {
        const uint32_t n_bits = 2048u;
        const uint32_t k_bits = 1024u;
        struct sip_cb_ctx sctx;
        uint8_t payload[123];
        uint8_t framed[128];
        uint8_t cw[256];
        int8_t llr[2048];
        uint8_t dec_framed[128];
        uint8_t dec_payload[123];
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        bobcat_diag_t diag;
        size_t i;

        sctx.n_bits = n_bits;
        sctx.frame_id = 0xCAFE1234u;
        for (i = 0u; i < 16u; ++i) {
            sctx.mac_key[i] = (uint8_t)(0x40u + i);
            sctx.wht_key[i] = (uint8_t)(0xB0u + i);
        }
        for (i = 0u; i < sizeof(payload); ++i) {
            payload[i] = (uint8_t)(i * 17u + 3u);
        }

        CHECK(bobcat_sip40_seal(n_bits, k_bits, sctx.frame_id, sctx.mac_key, sctx.wht_key, payload, framed) == BOBCAT_OK);
        CHECK(bobcat_encode(n_bits, k_bits, framed, cw) == BOBCAT_OK);
        for (i = 0u; i < (size_t)n_bits; ++i) {
            const uint8_t bit = (uint8_t)((cw[i >> 3u] >> (i & 7u)) & 1u);
            llr[i] = (bit != 0u) ? (int8_t)-20 : (int8_t)20;
        }
        llr[17] = (int8_t)(-llr[17]);
        llr[1111] = (int8_t)(-llr[1111]);

        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        opts.verify_cb = &verify_sip40_cb;
        opts.verify_ctx = &sctx;
        CHECK(bobcat_decode_soft(n_bits, k_bits, llr, &opts, ws64, 32768u, dec_framed, &diag) == BOBCAT_OK);
        CHECK(diag.subblocks == 1u && diag.subblocks_verified == 1u);
        CHECK(bobcat_sip40_open(n_bits, k_bits, sctx.frame_id, sctx.mac_key, sctx.wht_key, dec_framed, dec_payload) == BOBCAT_OK);
        CHECK(memcmp(dec_payload, payload, sizeof(payload)) == 0);

        /* Reject tampered Sip40 frame without touching payload_out */
        dec_framed[0] ^= 0x01u;
        memset(dec_payload, 0x77, sizeof(dec_payload));
        CHECK(bobcat_sip40_open(n_bits, k_bits, sctx.frame_id, sctx.mac_key, sctx.wht_key, dec_framed, dec_payload) ==
              BOBCAT_ERR_REJECTED_UNVERIFIED);
        CHECK(dec_payload[0] == 0x77u);
    }

    /* 18. 4-tier max_effort progressive escalation & effort_used semantics */
    {
        const uint32_t n = 512u;
        const uint32_t k = 256u;
        uint8_t msg[32];
        uint8_t cw[64];
        int8_t llr[512];
        uint8_t out[32];
        bobcat_decode_opts_t opts;
        bobcat_diag_t diag;
        size_t i;

        for (i = 0u; i < sizeof(msg); ++i) {
            msg[i] = (uint8_t)(0xA5u ^ (uint8_t)(i * 13u));
        }
        CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
        for (i = 0u; i < (size_t)n; ++i) {
            const uint8_t bit = (uint8_t)((cw[i >> 3u] >> (i & 7u)) & 1u);
            llr[i] = (bit != 0u) ? (int8_t)-24 : (int8_t)24;
        }

        /* Clean frame under default DEEP max_effort verifies immediately at ULTRA_FAST */
        opts = bobcat_decode_opts_default();
        opts.verify_cb = &verify_exact_byte0_cb;
        opts.verify_ctx = msg;
        CHECK(bobcat_decode_soft(n, k, llr, &opts, ws64, 524288u, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, sizeof(msg)) == 0);
        CHECK(diag.verify_calls == 1u);
        CHECK(diag.effort_used == BOBCAT_EFFORT_ULTRA_FAST);

        /* Unverified direct mode skips early stages and reports target effort */
        opts = bobcat_decode_opts_default();
        opts.effort = BOBCAT_EFFORT_DEEP;
        opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
        CHECK(bobcat_decode_soft(n, k, llr, &opts, ws64, 524288u, out, &diag) == BOBCAT_OK);
        CHECK(memcmp(out, msg, sizeof(msg)) == 0);
        CHECK(diag.verify_calls == 0u);
        CHECK(diag.effort_used == BOBCAT_EFFORT_DEEP);

        /* Rejection / budget exhaustion escalates through max_effort and reports target effort */
        {
            const bobcat_effort_t tiers[4] = {
                BOBCAT_EFFORT_ULTRA_FAST,
                BOBCAT_EFFORT_FAST,
                BOBCAT_EFFORT_BALANCED,
                BOBCAT_EFFORT_DEEP
            };
            size_t t;
            for (t = 0u; t < 4u; ++t) {
                bobcat_status_t st;
                opts = bobcat_decode_opts_default();
                opts.effort = tiers[t];
                opts.max_verify_calls = 8u;
                opts.verify_cb = &verify_always_false_cb;
                memset(out, 0xCC, sizeof(out));
                st = bobcat_decode_soft(n, k, llr, &opts, ws64, 524288u, out, &diag);
                CHECK(st == BOBCAT_ERR_BUDGET_EXHAUSTED ||
                      st == BOBCAT_ERR_REJECTED_UNVERIFIED ||
                      st == BOBCAT_ERR_UNCORRECTABLE);
                CHECK(diag.effort_used == tiers[t]);
                CHECK(out[0] == 0xCCu);
            }
        }
    }

    /* 19. Clean-frame fast-paths (N <= 96 eBCH-BMA & QC-LDPC) + 0-duplicate verify_cb */
    {
        /* (a) Short eBCH (96, 48): clean verifies in 1 call at ULTRA_FAST; rejection has 0 duplicates */
        {
            const uint32_t n = 96u, k = 48u;
            uint8_t msg[6], cw[12], out[6];
            int8_t llr[96];
            bobcat_decode_opts_t opts;
            bobcat_diag_t diag;
            struct dedup_log_ctx dlog;
            size_t i;

            for (i = 0u; i < sizeof(msg); ++i) msg[i] = (uint8_t)(0x3Cu ^ (uint8_t)(i * 19u));
            CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
            for (i = 0u; i < (size_t)n; ++i) {
                const uint8_t bit = (uint8_t)((cw[i >> 3u] >> (i & 7u)) & 1u);
                llr[i] = (bit != 0u) ? (int8_t)-24 : (int8_t)24;
            }
            opts = bobcat_decode_opts_default();
            opts.verify_cb = &verify_exact_byte0_cb;
            opts.verify_ctx = msg;
            CHECK(bobcat_decode_soft(n, k, llr, &opts, ws64, 32768u, out, &diag) == BOBCAT_OK);
            CHECK(memcmp(out, msg, sizeof(msg)) == 0);
            CHECK(diag.verify_calls == 1u && diag.effort_used == BOBCAT_EFFORT_ULTRA_FAST);

            memset(&dlog, 0, sizeof(dlog));
            opts = bobcat_decode_opts_default();
            opts.max_verify_calls = 6u;
            opts.verify_cb = &verify_reject_check_dedup_cb;
            opts.verify_ctx = &dlog;
            CHECK(bobcat_decode_soft(n, k, llr, &opts, ws64, 32768u, out, &diag) != BOBCAT_OK);
            CHECK(dlog.count == diag.verify_calls && dlog.dup_hits == 0u);
            CHECK(diag.effort_used == BOBCAT_EFFORT_DEEP);
        }

        /* (b) QC-LDPC (2048, 1024) L2 & LOW_RAM_32K: clean 1-call ULTRA_FAST + 0-dup rejection */
        {
            const uint32_t n = 2048u, k = 1024u;
            uint8_t msg[128], cw[256], out[128];
            int8_t llr[2048];
            bobcat_decode_opts_t opts;
            bobcat_diag_t diag;
            struct dedup_log_ctx dlog;
            size_t i;

            for (i = 0u; i < sizeof(msg); ++i) msg[i] = (uint8_t)(0x91u ^ (uint8_t)(i * 23u));
            CHECK(bobcat_encode(n, k, msg, cw) == BOBCAT_OK);
            for (i = 0u; i < (size_t)n; ++i) {
                const uint8_t bit = (uint8_t)((cw[i >> 3u] >> (i & 7u)) & 1u);
                llr[i] = (bit != 0u) ? (int8_t)-24 : (int8_t)24;
            }
            for (i = 0u; i < 2u; ++i) {
                const uint32_t fl = (i == 0u) ? 0u : BOBCAT_FLAG_LOW_RAM_32K;
                const size_t sb_ws = (i == 0u) ? 524288u : 32768u;
                opts = bobcat_decode_opts_default();
                opts.flags = fl;
                opts.verify_cb = &verify_exact_byte0_cb;
                opts.verify_ctx = msg;
                CHECK(bobcat_decode_soft(n, k, llr, &opts, ws64, sb_ws, out, &diag) == BOBCAT_OK);
                CHECK(memcmp(out, msg, sizeof(msg)) == 0);
                CHECK(diag.verify_calls == 1u && diag.effort_used == BOBCAT_EFFORT_ULTRA_FAST);
                CHECK(diag.subblocks == 1u && diag.subblocks_verified == 1u);

                memset(&dlog, 0, sizeof(dlog));
                opts = bobcat_decode_opts_default();
                opts.flags = fl;
                opts.max_verify_calls = 8u;
                opts.verify_cb = &verify_reject_check_dedup_cb;
                opts.verify_ctx = &dlog;
                CHECK(bobcat_decode_soft(n, k, llr, &opts, ws64, sb_ws, out, &diag) != BOBCAT_OK);
                CHECK(dlog.count == diag.verify_calls && dlog.dup_hits == 0u);
                CHECK(diag.effort_used == BOBCAT_EFFORT_DEEP);
            }
        }
    }

    /* 20. Layer-2 spatial 2x2-quad glare filter + boxplus/combine_xor/glare_filter_q4 C99 exports */
    {
        int16_t raw_q3[8] = { 64, -64, 128, -128, 48, -48, 300, -32768 };
        uint8_t sat_mask[1] = { 0x40u };
        int8_t gl_out[8];
        int8_t q4_out[8];
        int8_t bx_out[8];
        uint8_t part_cw[1] = { 0x55u };

        CHECK(bobcat_glare_filter_q4(raw_q3, sat_mask, 8u, gl_out) == BOBCAT_OK);
        CHECK(gl_out[6] == 0 && gl_out[7] == 0);
        CHECK(bobcat_glare_filter_quads224_q4(raw_q3, sat_mask, 8u, q4_out) == BOBCAT_OK);
        CHECK(q4_out[6] == 0);
        CHECK(bobcat_glare_filter_quads224_q4(raw_q3, NULL, 6u, q4_out) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_boxplus_q4_i8(8, 8) == 3);
        CHECK(bobcat_boxplus_q4_array(gl_out, q4_out, 8u, bx_out) == BOBCAT_OK);
        CHECK(bobcat_combine_xor_q4(8u, gl_out, q4_out, part_cw, bx_out) == BOBCAT_OK);
    }

    {
        int8_t x[260], saved[260], y[129], ref[129];
        uint8_t packed[17] = {0x21, 1};
        int16_t raw[129] = {0};
        size_t i;
        for (i = 0; i < sizeof x; ++i) x[i] = (int8_t)((i % 109) - 50);
        for (i = 0; i < sizeof y; ++i) y[i] = (int8_t)((i % 101) - 40);
        memcpy(saved, x, sizeof x);
        /* Shifted aliases must fail in both directions, including a second
         * source that overlaps an exactly in-place first source. */
        CHECK(bobcat_boxplus_q4_array(x, y, 129, x + 1) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_boxplus_q4_array(y, x + 1, 129, x) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_boxplus_q4_array(x, x + 1, 129, x) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_combine_xor_q4(129, x, y, packed, x + 1) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_combine_xor_q4(129, NULL, x + 1, packed, x) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_combine_xor_q4(9, NULL, y, (uint8_t *)x, x + 1) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_glare_filter_q4(raw, (uint8_t *)x, 9, x + 1) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_glare_filter_q4(raw, NULL, 129, (int8_t *)(void *)raw) == BOBCAT_ERR_OVERLAP);
        CHECK(bobcat_glare_filter_q4(raw, NULL, SIZE_MAX, x) == BOBCAT_ERR_OVERFLOW);
        CHECK(bobcat_glare_filter_quads224_q4(raw, (uint8_t *)x, 12, x + 1) == BOBCAT_ERR_OVERLAP);
        CHECK(memcmp(saved, x, sizeof x) == 0);
        CHECK(bobcat_boxplus_q4_array(x, y, 129, x + 129) == BOBCAT_OK);
        CHECK(bobcat_boxplus_q4_array(x, y, 129, x) == BOBCAT_OK);
        CHECK(memcmp(x, x + 129, 129) == 0);
        CHECK(bobcat_boxplus_q4_array(x, x, 129, ref) == BOBCAT_OK);
        CHECK(bobcat_boxplus_q4_array(x, x, 129, x) == BOBCAT_OK);
        CHECK(memcmp(x, ref, 129) == 0);
        CHECK(bobcat_combine_xor_q4(129, x, y, packed, ref) == BOBCAT_OK);
        CHECK(bobcat_combine_xor_q4(129, x, y, packed, y) == BOBCAT_OK);
        CHECK(memcmp(y, ref, 129) == 0);
        CHECK(bobcat_glare_filter_q4(raw, (uint8_t *)x, 9, x + 2) == BOBCAT_OK);
    }

    {
        static uint8_t storage[16384 + BOBCAT_WORKSPACE_ALIGN];
        void *p = (void *)(((uintptr_t)storage + 63u) & ~(uintptr_t)63u);
        uint8_t m[13] = {42}, c[28], out[13];
        int8_t q[224];
        uint32_t i;
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        opts.flags = BOBCAT_FLAG_ALLOW_UNVERIFIED;
        CHECK(bobcat_wire_fingerprint(224, 104) != 0);
        CHECK(bobcat_plan_bytes(224, 104) <= 16384);
        CHECK(bobcat_fec_plan_init(224, 104, p, 16384) == BOBCAT_OK);
        CHECK(bobcat_encode_with_plan(p, m, c) == BOBCAT_OK);
        for (i = 0; i < 224; ++i) q[i] = ((c[i/8] >> (i%8)) & 1) ? -127 : 127;
        CHECK(bobcat_decode_soft_with_plan(p, q, &opts, NULL, 0, out, NULL) != BOBCAT_OK);
        CHECK(bobcat_decode_soft_with_plan(p, q, &opts, ws64, 524288, out, NULL) == BOBCAT_OK);
        CHECK(memcmp(out, m, sizeof m) == 0);
    }
    printf("PASS: test_fec_c99_abi (26/26 BOBCAT_2.0 C99 exports verified)\n");
    return 0;
}
