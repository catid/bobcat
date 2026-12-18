/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Benchmark Adapter for drowe67/codec2 LDPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include <ldpc_codes.h>
#include <mpdecode_core.h>

#define CODEC2_SHA "e04e2e5a5a2667c526904d8a29b6942f26e03f86"

static uint16_t datac_crc16(const uint8_t *bytes, size_t n) {
    uint32_t rem = 0xFFFFu;
    for (size_t i = 0; i < n; ++i) {
        rem ^= ((uint32_t)bytes[i] << 8u);
        for (uint32_t b = 0; b < 8u; ++b) {
            rem = (rem & 0x8000u) ? (((rem << 1u) ^ 0x1021u) & 0xFFFFu) : ((rem << 1u) & 0xFFFFu);
        }
    }
    return (uint16_t)rem;
}

int main(int argc, char **argv) {
    const char *workload = NULL;
    const char *vec_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) workload = argv[++i];
        else if (strcmp(argv[i], "--vec") == 0 && i + 1 < argc) vec_path = argv[++i];
    }
    if (!workload || !vec_path) return 2;

    char code_name[32];
    int check_crc16 = 0;
    if (strncmp(workload, "ldpc_datac0_", 12) == 0) {
        strcpy(code_name, "H_128_256_5");
        check_crc16 = 1;
    } else if (strncmp(workload, "ldpc_hra112_", 12) == 0) {
        strcpy(code_name, "HRA_112_112");
        check_crc16 = 0;
    } else {
        return 1;
    }

    struct LDPC ldpc;
    memset(&ldpc, 0, sizeof(ldpc));
    ldpc_codes_setup(&ldpc, code_name);
    ldpc.max_iter = 25; /* matched 25-iteration budget */

    BobcatVecBank bank;
    if (bench_read_vec_bank(vec_path, &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const uint32_t N = bank.hdr.in_elems;
    const uint32_t M_BYTES = bank.hdr.msg_bytes;
    if ((int)N != ldpc.CodeLength) return 1;
    const double tsc_ghz = bench_measure_tsc_ghz();

    float *llr_bank = (float *)aligned_alloc(64u, ((size_t)F * N * sizeof(float) + 63u) & ~63ULL);
    const int16_t *in_q8 = (const int16_t *)bank.inputs;
    float sd_tmp[512];
    for (uint32_t f = 0; f < F; ++f) {
        double mean_abs = 0.0;
        for (uint32_t b = 0; b < N; ++b) {
            int16_t v = in_q8[(size_t)f * N + b];
            mean_abs += (v < 0) ? -(double)v : (double)v;
        }
        mean_abs /= (double)N;
        if (mean_abs < 1.0) mean_abs = 1.0;
        for (uint32_t b = 0; b < N; ++b) {
            sd_tmp[b] = (float)((double)in_q8[(size_t)f * N + b] / mean_abs);
        }
        sd_to_llr(llr_bank + (size_t)f * N, sd_tmp, (int)N);
    }

    uint8_t *all_decoded = (uint8_t *)calloc((size_t)F * M_BYTES, 1u);
    uint64_t *cycles = (uint64_t *)calloc(BOBCAT_BENCH_SAMPLES, sizeof(uint64_t));
    uint8_t out_char[256];
    uint8_t sys_bytes[16];

    const int is_noisy = (strstr(workload, "_noisy") != NULL);
    uint32_t acc_frames = 0u, rej_frames = 0u, wrg_frames = 0u;
    for (uint32_t f = 0; f < F; ++f) {
        int pcc = 0;
        run_ldpc_decoder(&ldpc, out_char, llr_bank + (size_t)f * N, &pcc);
        memset(sys_bytes, 0, sizeof(sys_bytes));
        const uint32_t k_bits = (uint32_t)(ldpc.CodeLength - ldpc.NumberParityBits);
        for (uint32_t b = 0; b < k_bits; ++b) {
            if (out_char[b]) bench_set_bit_msb(sys_bytes, b, 1u);
        }
        int checks_ok = (pcc == ldpc.NumberParityBits);
        if (check_crc16) {
            const uint16_t rx_crc = ((uint16_t)sys_bytes[14] << 8u) | (uint16_t)sys_bytes[15];
            if (datac_crc16(sys_bytes, 14u) != rx_crc) checks_ok = 0;
        }
        if (!checks_ok) {
            if (!is_noisy) return 1;
            ++rej_frames;
        } else {
            memcpy(all_decoded + (size_t)f * M_BYTES, sys_bytes, M_BYTES);
            if (memcmp(sys_bytes, bank.expected_msgs + (size_t)f * M_BYTES, M_BYTES) == 0) ++acc_frames;
            else ++wrg_frames;
        }
    }
    if ((!is_noisy && (acc_frames != F || wrg_frames != 0u)) || acc_frames == 0u) return 1;

    for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
        int pcc = 0;
        run_ldpc_decoder(&ldpc, out_char, llr_bank + (size_t)(i % F) * N, &pcc);
    }
    for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
        int pcc = 0;
        float *in_f = llr_bank + (size_t)(s % F) * N;
        const uint64_t c0 = bench_tsc_start();
        run_ldpc_decoder(&ldpc, out_char, in_f, &pcc);
        memset(sys_bytes, 0, sizeof(sys_bytes));
        const uint32_t k_bits = (uint32_t)(ldpc.CodeLength - ldpc.NumberParityBits);
        for (uint32_t b = 0; b < k_bits; ++b) {
            if (out_char[b]) bench_set_bit_msb(sys_bytes, b, 1u);
        }
        if (check_crc16) {
            const uint16_t rx_crc = ((uint16_t)sys_bytes[14] << 8u) | (uint16_t)sys_bytes[15];
            const int crc_ok = (datac_crc16(sys_bytes, 14u) == rx_crc);
            if (!is_noisy && !crc_ok) return 1;
        }
        const uint64_t c1 = bench_tsc_stop();
        (void)pcc;
        cycles[s] = c1 - c0;
    }

    bench_emit_json_result_ex(
        workload, "codec2_mpdecode", "AVX-512-autovec", "LGPL-2.1",
        "drowe67/codec2", CODEC2_SHA, F, acc_frames, rej_frames, wrg_frames, 1u,
        cycles, BOBCAT_BENCH_SAMPLES, tsc_ghz,
        all_decoded, (size_t)F * M_BYTES);

    free(llr_bank);
    free(all_decoded);
    free(cycles);
    bench_free_vec_bank(&bank);
    return 0;
}
