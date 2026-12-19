/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Process-Isolated Benchmark Adapter for dump1090
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include <crc.h>

#define DUMP1090_SHA "465e06330372ab0586a6a5063c66b60a8750f2b6"

int main(int argc, char **argv) {
    const char *workload = NULL;
    const char *vec_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) workload = argv[++i];
        else if (strcmp(argv[i], "--vec") == 0 && i + 1 < argc) vec_path = argv[++i];
    }
    if (!workload || !vec_path || strcmp(workload, "adsb_df17_112_2err") != 0) return 2;

    /* Precompute 1-bit & 2-bit DF17 syndrome hash table outside timed loop */
    modesChecksumInit(2);

    BobcatVecBank bank;
    if (bench_read_vec_bank(vec_path, &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    uint8_t *rx_bytes = (uint8_t *)calloc((size_t)F * 14u, 1u);
    const int16_t *in_q8 = (const int16_t *)bank.inputs;
    for (uint32_t f = 0; f < F; ++f) {
        for (uint32_t b = 0; b < 112u; ++b) {
            if (in_q8[(size_t)f * 112u + b] < 0) {
                bench_set_bit_msb(rx_bytes + (size_t)f * 14u, b, 1u);
            }
        }
    }

    uint8_t *all_decoded = (uint8_t *)calloc((size_t)F * 14u, 1u);
    uint64_t *cycles = (uint64_t *)calloc(BOBCAT_BENCH_SAMPLES, sizeof(uint64_t));
    uint8_t msg[14];

    for (uint32_t f = 0; f < F; ++f) {
        memcpy(msg, rx_bytes + (size_t)f * 14u, 14u);
        uint32_t syn = modesChecksum(msg, 112);
        if (syn != 0u) {
            struct errorinfo *ei = modesChecksumDiagnose(syn, 112);
            if (!ei) {
                fprintf(stderr, "dump1090 failed to diagnose frame %u\n", f);
                return 1;
            }
            modesChecksumFix(msg, ei);
        }
        memcpy(all_decoded + (size_t)f * 14u, msg, 14u);
    }
    if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * 14u) != 0) {
        fprintf(stderr, "dump1090 repaired message mismatch!\n");
        return 1;
    }

    for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
        memcpy(msg, rx_bytes + (size_t)(i % F) * 14u, 14u);
        uint32_t syn = modesChecksum(msg, 112);
        if (syn != 0u) {
            struct errorinfo *ei = modesChecksumDiagnose(syn, 112);
            if (ei) modesChecksumFix(msg, ei);
        }
    }
    for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
        const uint8_t *src = rx_bytes + (size_t)(s % F) * 14u;
        const uint64_t c0 = bench_tsc_start();
        memcpy(msg, src, 14u);
        uint32_t syn = modesChecksum(msg, 112);
        if (syn != 0u) {
            struct errorinfo *ei = modesChecksumDiagnose(syn, 112);
            if (!ei) return 1;
            modesChecksumFix(msg, ei);
        }
        const uint64_t c1 = bench_tsc_stop();
        cycles[s] = c1 - c0;
    }

    bench_emit_json_result(
        workload, "dump1090_crc24_fix2", "Scalar-LUT", "GPL-2.0+",
        "flightaware/dump1090", DUMP1090_SHA, F, 1u,
        cycles, BOBCAT_BENCH_SAMPLES, tsc_ghz,
        all_decoded, (size_t)F * 14u);

    free(rx_bytes);
    free(all_decoded);
    free(cycles);
    bench_free_vec_bank(&bank);
    return 0;
}
