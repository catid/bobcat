/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Benchmark Adapter for kgoba/ft8_lib
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include <ft8/constants.h>
#include <ft8/crc.h>
#include <ft8/ldpc.h>

#define FT8_LIB_SHA "9fec6ca39886edbf96f4f5e71edc76da5074e871"

static int ft8_pack_and_verify_crc14(const uint8_t plain174[174], uint8_t out_msg10[10]) {
    uint8_t a91[FTX_LDPC_K_BYTES];
    memset(a91, 0, sizeof(a91));
    for (uint32_t b = 0; b < 91u; ++b) {
        if (plain174[b]) {
            bench_set_bit_msb(a91, b, 1u);
        }
    }
    const uint16_t rx_crc = ftx_extract_crc(a91);
    /* Clear CRC bits [77..90] before ftx_compute_crc(a91, 91 - 14) */
    uint8_t msg77[12];
    memset(msg77, 0, sizeof(msg77));
    memcpy(msg77, a91, 9u);
    msg77[9] = (uint8_t)(a91[9] & 0xF8u);
    const uint16_t calc_crc = ftx_compute_crc(msg77, 96 - 14);
    if (rx_crc != calc_crc) {
        return -1;
    }
    memcpy(out_msg10, msg77, 10u);
    return 0;
}

int main(int argc, char **argv) {
    const char *workload = NULL;
    const char *vec_path = NULL;
    const char *variant = "bp";
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) workload = argv[++i];
        else if (strcmp(argv[i], "--vec") == 0 && i + 1 < argc) vec_path = argv[++i];
        else if (strcmp(argv[i], "--variant") == 0 && i + 1 < argc) variant = argv[++i];
    }
    if (!workload || !vec_path) return 2;

    BobcatVecBank bank;
    if (bench_read_vec_bank(vec_path, &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    if (bank.hdr.in_elems != 174u || bank.hdr.msg_bytes != 10u) return 1;
    const double tsc_ghz = bench_measure_tsc_ghz();

    const int use_ldpc = (strcmp(variant, "ldpc") == 0);
    const char *impl_name = use_ldpc ? "ft8_lib_ldpc_decode" : "ft8_lib_bp_decode";

    /* Convert Q8 log2(P(0)/P(1)) to ft8_lib natural-log log(P(1)/P(0)) outside timed loop */
    float *llr_bank = (float *)aligned_alloc(64u, ((size_t)F * 174u * sizeof(float) + 63u) & ~63ULL);
    const int16_t *in_q8 = (const int16_t *)bank.inputs;
    const float scale = -(0.69314718056f / 256.0f);
    for (size_t i = 0; i < (size_t)F * 174u; ++i) {
        llr_bank[i] = (float)in_q8[i] * scale;
    }

    uint8_t *all_decoded = (uint8_t *)calloc((size_t)F * 10u, 1u);
    uint64_t *cycles = (uint64_t *)calloc(BOBCAT_BENCH_SAMPLES, sizeof(uint64_t));

    const int is_noisy = (strstr(workload, "_noisy") != NULL);
    uint32_t acc_frames = 0u, rej_frames = 0u, wrg_frames = 0u;
    uint8_t plain[174];
    uint8_t msg10[10];
    for (uint32_t f = 0; f < F; ++f) {
        int ok = 99;
        float *cw = llr_bank + (size_t)f * 174u;
        if (use_ldpc) ldpc_decode(cw, 25, plain, &ok);
        else bp_decode(cw, 25, plain, &ok);
        if (ok != 0 || ft8_pack_and_verify_crc14(plain, msg10) != 0) {
            if (!is_noisy) return 1;
            ++rej_frames;
        } else {
            memcpy(all_decoded + (size_t)f * 10u, msg10, 10u);
            if (memcmp(msg10, bank.expected_msgs + (size_t)f * 10u, 10u) == 0) ++acc_frames;
            else ++wrg_frames;
        }
    }
    if ((!is_noisy && (acc_frames != F || wrg_frames != 0u)) || acc_frames == 0u) return 1;

    for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
        int ok = 99;
        float *cw = llr_bank + (size_t)(i % F) * 174u;
        if (use_ldpc) ldpc_decode(cw, 25, plain, &ok);
        else bp_decode(cw, 25, plain, &ok);
        (void)ft8_pack_and_verify_crc14(plain, msg10);
    }
    for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
        int ok = 99;
        float *cw = llr_bank + (size_t)(s % F) * 174u;
        const uint64_t c0 = bench_tsc_start();
        if (use_ldpc) ldpc_decode(cw, 25, plain, &ok);
        else bp_decode(cw, 25, plain, &ok);
        const int crc_rc = ft8_pack_and_verify_crc14(plain, msg10);
        const uint64_t c1 = bench_tsc_stop();
        if (!is_noisy && (ok != 0 || crc_rc != 0)) return 1;
        cycles[s] = c1 - c0;
    }

    bench_emit_json_result_ex(
        workload, impl_name, "AVX-512-autovec", "MIT",
        "kgoba/ft8_lib", FT8_LIB_SHA, F, acc_frames, rej_frames, wrg_frames, 1u,
        cycles, BOBCAT_BENCH_SAMPLES, tsc_ghz,
        all_decoded, (size_t)F * 10u);

    free(llr_bank);
    free(all_decoded);
    free(cycles);
    bench_free_vec_bank(&bank);
    return 0;
}
