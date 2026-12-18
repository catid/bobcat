/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Benchmark Adapter for dlbeer/quirc
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include "decode.c"

#define QUIRC_SHA "92ebeb5430247769c13c7836e6855fd75b75c850"

int main(int argc, char **argv) {
    const char *workload = NULL;
    const char *vec_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) workload = argv[++i];
        else if (strcmp(argv[i], "--vec") == 0 && i + 1 < argc) vec_path = argv[++i];
    }
    if (!workload || !vec_path) return 2;

    BobcatVecBank bank;
    if (bench_read_vec_bank(vec_path, &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    uint8_t *all_decoded = (uint8_t *)calloc((size_t)F * bank.hdr.msg_bytes, 1u);
    uint64_t *cycles = (uint64_t *)calloc(BOBCAT_BENCH_SAMPLES, sizeof(uint64_t));
    const char *impl_name = "quirc_rs";

    if (strcmp(workload, "qr_format_30_5") == 0) {
        impl_name = "quirc_qr_format";
        uint16_t *c0_arr = (uint16_t *)calloc(F, sizeof(uint16_t));
        uint16_t *c1_arr = (uint16_t *)calloc(F, sizeof(uint16_t));
        const int16_t *llrs = (const int16_t *)bank.inputs;
        for (uint32_t f = 0; f < F; ++f) {
            uint16_t w0 = 0u, w1 = 0u;
            for (uint32_t b = 0; b < 15u; ++b) {
                if (llrs[f * 30u + b] < 0) w0 |= (uint16_t)(1u << (14u - b));
                if (llrs[f * 30u + 15u + b] < 0) w1 |= (uint16_t)(1u << (14u - b));
            }
            c0_arr[f] = (uint16_t)(w0 ^ 0x5412u);
            c1_arr[f] = (uint16_t)(w1 ^ 0x5412u);

            uint16_t u = c0_arr[f];
            if (correct_format(&u) != QUIRC_SUCCESS) {
                u = c1_arr[f];
                if (correct_format(&u) != QUIRC_SUCCESS) return 1;
            }
            all_decoded[f] = (uint8_t)((u >> 10u) & 0x1Fu);
        }
        if (memcmp(all_decoded, bank.expected_msgs, F) != 0) {
            fprintf(stderr, "quirc correct_format mismatch!\n");
            return 1;
        }
        volatile uint16_t sink = 0u;
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            uint16_t u = c0_arr[i % F];
            if (correct_format(&u) != QUIRC_SUCCESS) { u = c1_arr[i % F]; (void)correct_format(&u); }
            sink ^= u;
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint32_t idx = s % F;
            const uint64_t t0 = bench_tsc_start();
            uint16_t u = c0_arr[idx];
            quirc_decode_error_t err = correct_format(&u);
            if (err != QUIRC_SUCCESS) {
                u = c1_arr[idx];
                err = correct_format(&u);
            }
            const uint64_t t1 = bench_tsc_stop();
            if (err != QUIRC_SUCCESS) return 1;
            sink ^= u;
            cycles[s] = t1 - t0;
        }
        (void)sink;
        free(c0_arr);
        free(c1_arr);
    } else {
        struct quirc_rs_params ecc;
        memset(&ecc, 0, sizeof(ecc));
        int is_soft = 0;
        if (strcmp(workload, "rs_qr_26_19_hard") == 0) { ecc.bs = 26; ecc.dw = 19; ecc.ns = 1; }
        else if (strcmp(workload, "rs_qr_44_28_hard") == 0) { ecc.bs = 44; ecc.dw = 28; ecc.ns = 1; }
        else if (strcmp(workload, "rs_qr_44_28_soft") == 0) { ecc.bs = 44; ecc.dw = 28; ecc.ns = 1; is_soft = 1; }
        else return 1;

        const size_t n = (size_t)ecc.bs;
        const size_t k = (size_t)ecc.dw;
        uint8_t *sliced = NULL;
        const uint8_t *rx_bank = bank.inputs;
        if (is_soft) {
            sliced = (uint8_t *)calloc((size_t)F * n, 1u);
            const int16_t *llrs = (const int16_t *)bank.inputs;
            for (uint32_t f = 0; f < F; ++f) {
                for (size_t b = 0; b < n * 8u; ++b) {
                    if (llrs[f * n * 8u + b] < 0) bench_set_bit_msb(sliced + f * n, (uint32_t)b, 1u);
                }
            }
            rx_bank = sliced;
        }

        uint8_t work[64];
        for (uint32_t f = 0; f < F; ++f) {
            memcpy(work, rx_bank + f * n, n);
            if (correct_block(work, &ecc) != QUIRC_SUCCESS) return 1;
            memcpy(all_decoded + f * k, work, k);
        }
        if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * k) != 0) return 1;
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            memcpy(work, rx_bank + (i % F) * n, n);
            (void)correct_block(work, &ecc);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint8_t *rx = rx_bank + (s % F) * n;
            const uint64_t t0 = bench_tsc_start();
            memcpy(work, rx, n);
            const quirc_decode_error_t err = correct_block(work, &ecc);
            const uint64_t t1 = bench_tsc_stop();
            if (err != QUIRC_SUCCESS) return 1;
            cycles[s] = t1 - t0;
        }
        free(sliced);
    }

    bench_emit_json_result(
        workload, impl_name, "Scalar-LUT", "ISC",
        "dlbeer/quirc", QUIRC_SHA, F, 1u,
        cycles, BOBCAT_BENCH_SAMPLES, tsc_ghz,
        all_decoded, (size_t)F * bank.hdr.msg_bytes);

    free(all_decoded);
    free(cycles);
    bench_free_vec_bank(&bank);
    return 0;
}
