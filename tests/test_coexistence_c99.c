/*
 * Bobcat 2.0.0 — C99 Dual-Library Header & Symbol Coexistence Verification
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Includes BOTH <bobcat/bobcat.h> and <bobcat/soft_decision.h> under strict
 * `-std=c99 -Wall -Wextra -Wpedantic -Wpadded -fshort-enums -Werror` and links
 * BOTH `libbobcat` and `libbobcat_soft_decision` (shared and static).
 */

#include <bobcat/bobcat.h>
#include <bobcat/soft_decision.h>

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

struct sip_verify_ctx {
    uint32_t n_bits;
    uint32_t k_bits;
    uint32_t frame_id;
    uint8_t mac_key[16];
    uint8_t wht_key[16];
};

static bool verify_sip40_cb(const uint8_t *cand_bytes, uint32_t k_bits, void *opaque) {
    const struct sip_verify_ctx *v = (const struct sip_verify_ctx *)opaque;
    return bobcat_sip40_open(
        v->n_bits, k_bits, v->frame_id, v->mac_key, v->wht_key, cand_bytes, NULL) == BOBCAT_OK;
}

int main(void) {
    static uint8_t raw_scratch[524288u + 128u];
    uintptr_t aligned_addr = ((uintptr_t)raw_scratch + 63u) & ~(uintptr_t)63u;
    void *scratch64 = (void *)aligned_addr;

    /* 1. Verify zero collisions across all 6 utility symbols on BOTH libraries */
    CHECK(bobcat_abi_version() == 0x00020000u);
    CHECK(bobcat_abi_version() == BOBCAT_ABI_VERSION);
    CHECK(bobcat_sd_abi_version() == bobcat_abi_version());
    CHECK(strcmp(bobcat_version_string(), "2.0.0") == 0);
    CHECK(strcmp(bobcat_version_string(), BOBCAT_VERSION_STRING) == 0);
    CHECK(strcmp(bobcat_sd_version_string(), bobcat_version_string()) == 0);
    CHECK(bobcat_workspace_alignment() == 64u);
    CHECK(bobcat_sd_workspace_alignment() == 64u);
    CHECK(bobcat_detected_isa() >= BOBCAT_ISA_SCALAR &&
          bobcat_detected_isa() <= BOBCAT_ISA_WASM_SIMD128);
    CHECK(bobcat_sd_detected_isa() >= BOBCAT_ISA_SCALAR &&
          bobcat_sd_detected_isa() <= BOBCAT_ISA_WASM_SIMD128);
    CHECK(strcmp(bobcat_isa_name(BOBCAT_ISA_AUTO), "Auto") == 0);
    CHECK(strcmp(bobcat_sd_isa_name(BOBCAT_ISA_AUTO), "Auto") == 0);
    CHECK(strcmp(bobcat_status_string(BOBCAT_OK), "BOBCAT_OK") == 0);
    CHECK(strcmp(bobcat_sd_status_string(BOBCAT_OK), "BOBCAT_OK") == 0);
    CHECK(strcmp(bobcat_status_string(BOBCAT_ERR_BUDGET_EXHAUSTED), "BOBCAT_ERR_BUDGET_EXHAUSTED") == 0);
    CHECK(strcmp(bobcat_sd_status_string(BOBCAT_ERR_BUDGET_EXHAUSTED), "BOBCAT_ERR_BUDGET_EXHAUSTED") == 0);

    /* 2. Exercise primary Bit-FEC (`libbobcat`) + Sip40 + Layer-2 helpers */
    CHECK(!bobcat_params_valid(0u, 0u));
    CHECK(!bobcat_params_valid(64u, 0u));
    CHECK(!bobcat_params_valid(64u, 65u));
    CHECK(!bobcat_params_valid(BOBCAT_MAX_N_BITS + 1u, 64u));
    CHECK(bobcat_params_valid(1u, 1u));
    CHECK(bobcat_params_valid(256u, 128u));
    CHECK(bobcat_params_valid(BOBCAT_MAX_N_BITS, 1024u));

    {
        const uint32_t n_bits = 256u;
        const uint32_t k_bits = 104u; /* 64-bit payload + 40-bit Sip40 tag */
        const size_t req = bobcat_scratch_bytes(
            n_bits, k_bits, BOBCAT_EFFORT_DEEP, BOBCAT_FLAG_LOW_RAM_32K);
        CHECK(req > 0u && req <= 32768u);

        struct sip_verify_ctx vctx;
        uint8_t payload[8] = { 0x12u, 0x34u, 0x56u, 0x78u, 0x9Au, 0xBCu, 0xDEu, 0xF0u };
        uint8_t framed[13];
        uint8_t codeword[32];
        int8_t llr[256];
        uint8_t msg_out[13];
        uint8_t recovered_payload[8];
        bobcat_decode_opts_t opts = bobcat_decode_opts_default();
        bobcat_diag_t diag;
        uint32_t i;

        vctx.n_bits = n_bits;
        vctx.k_bits = k_bits;
        vctx.frame_id = 42u;
        for (i = 0u; i < 16u; ++i) {
            vctx.mac_key[i] = (uint8_t)(0x10u + i);
            vctx.wht_key[i] = (uint8_t)(0x80u + i);
        }

        CHECK(bobcat_sip40_seal(
            n_bits, k_bits, vctx.frame_id, vctx.mac_key, vctx.wht_key, payload, framed) == BOBCAT_OK);
        CHECK(bobcat_encode(n_bits, k_bits, framed, codeword) == BOBCAT_OK);

        for (i = 0u; i < n_bits; ++i) {
            const uint8_t bit = (uint8_t)((codeword[i >> 3u] >> (i & 7u)) & 1u);
            llr[i] = (bit != 0u) ? (int8_t)-24 : (int8_t)24;
        }

        /* Fail-closed without verify_cb when ALLOW_UNVERIFIED is unset */
        memset(msg_out, 0xA5, sizeof(msg_out));
        opts.flags = BOBCAT_FLAG_LOW_RAM_32K;
        CHECK(bobcat_decode_soft(
            n_bits, k_bits, llr, &opts, scratch64, req, msg_out, &diag) == BOBCAT_ERR_INVALID_ARG);
        CHECK(msg_out[0] == 0xA5u);

        opts.verify_cb = &verify_sip40_cb;
        opts.verify_ctx = &vctx;
        CHECK(bobcat_decode_soft(
            n_bits, k_bits, llr, &opts, scratch64, req, msg_out, &diag) == BOBCAT_OK);
        CHECK((diag.flags_out & BOBCAT_DIAG_FLAG_VERIFIED) != 0u);
        CHECK(memcmp(msg_out, framed, sizeof(framed)) == 0);

        memset(recovered_payload, 0, sizeof(recovered_payload));
        CHECK(bobcat_sip40_open(
            n_bits, k_bits, vctx.frame_id, vctx.mac_key, vctx.wht_key, msg_out, recovered_payload) == BOBCAT_OK);
        CHECK(memcmp(recovered_payload, payload, sizeof(payload)) == 0);

        memset(msg_out, 0, sizeof(msg_out));
        CHECK(bobcat_decode_hard(
            n_bits, k_bits, codeword, &opts, scratch64, req, msg_out, &diag) == BOBCAT_OK);
        CHECK(memcmp(msg_out, framed, sizeof(framed)) == 0);
    }

    /* 3. Verify exact 65,536-pair FNV-1a truth digest of bobcat_boxplus_q4_i8 + Layer-2 helpers */
    {
        uint64_t fnv = 14695981039346656037ULL;
        int a, b;
        int8_t va[4] = { 8, -8, 16, -128 };
        int8_t vb[4] = { 8, 8, 16, -128 };
        int8_t vout[4] = { 0, 0, 0, 0 };
        int16_t raw_q3[4] = { 40, -40, 220, -120 };
        uint8_t sat_mask[1] = { 0x04u };
        int8_t glare_out[4] = { 0, 0, 0, 0 };
        int8_t rx_p[8] = { 20, -20, 20, -20, 20, -20, 20, -20 };
        uint8_t cw_b[1] = { 0xAAu };
        int8_t xor_out[8];

        for (a = -128; a < 128; ++a) {
            for (b = -128; b < 128; ++b) {
                const uint8_t r = (uint8_t)bobcat_boxplus_q4_i8((int8_t)a, (int8_t)b);
                fnv ^= (uint64_t)r;
                fnv *= 1099511628211ULL;
            }
        }
        CHECK(fnv == 0x836152349828b74bULL);
        CHECK(bobcat_boxplus_q4_array(va, vb, 4u, vout) == BOBCAT_OK);
        CHECK(vout[0] == 3 && vout[1] == -3 && vout[2] == 11 && vout[3] == 122);

        CHECK(bobcat_glare_filter_q4(raw_q3, sat_mask, 4u, glare_out) == BOBCAT_OK);
        CHECK(glare_out[0] == 40 && glare_out[1] == -40 && glare_out[2] == 0);
        CHECK(bobcat_glare_filter_quads224_q4(raw_q3, sat_mask, 4u, glare_out) == BOBCAT_OK);
        CHECK(glare_out[2] == 0);
        CHECK(bobcat_scratch_bytes(256u, 104u, BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_FLAG_GREEDY_ONLY) == 8192u);

        CHECK(bobcat_combine_xor_q4(8u, NULL, rx_p, cw_b, xor_out) == BOBCAT_OK);
        CHECK(xor_out[0] == 20 && xor_out[1] == 20);
    }

    /* 4. Simultaneously exercise Soft-Decision Standards Suite (`libbobcat_soft_decision`) */
    {
        bobcat_context_t sd_ctx;
        bobcat_golay_short_params_t gp;
        bobcat_ro_t data_ro;
        bobcat_rw_t ws_rw;
        bobcat_rw_t cw_rw;
        bobcat_rw_t dec_rw;
        bobcat_hard_result_t hrep;
        uint8_t g_in[2] = { 0xABu, 0xC0u };
        uint8_t g_cw[3] = { 0u, 0u, 0u };
        uint8_t g_dec[2] = { 0u, 0u };
        size_t g_ws_bytes = 0u;

        CHECK(bobcat_context_init(&sd_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        memset(&gp, 0, sizeof(gp));
        gp.profile = BOBCAT_SHORT_M17;
        CHECK(bobcat_golay_short_workspace_bytes(&gp, &g_ws_bytes) == BOBCAT_OK);
        CHECK(g_ws_bytes <= 524288u);

        data_ro.data = g_in;
        data_ro.bytes = 2u;
        ws_rw.data = scratch64;
        ws_rw.bytes = g_ws_bytes;
        cw_rw.data = g_cw;
        cw_rw.bytes = 3u;
        CHECK(bobcat_golay_short_encode(&sd_ctx, &gp, data_ro, ws_rw, cw_rw) == BOBCAT_OK);

        g_cw[0] ^= 0x80u; /* flip 1 bit */
        data_ro.data = g_cw;
        data_ro.bytes = 3u;
        dec_rw.data = g_dec;
        dec_rw.bytes = 2u;
        CHECK(bobcat_golay_short_decode(&sd_ctx, &gp, data_ro, ws_rw, dec_rw, &hrep) == BOBCAT_OK);
        CHECK((g_dec[0] == g_in[0]) && ((g_dec[1] & 0xF0u) == (g_in[1] & 0xF0u)));
    }

    printf("PASS: test_coexistence_c99 (BOBCAT_2.0 dual C99 ABI)\n");
    return 0;
}
