/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Benchmark Adapter for dmtx/libdmtx
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#ifndef VERSION
#define VERSION "0.7.7"
#endif
#include "dmtx.c"

#define LIBDMTX_SHA "55720382c55ebe0f6d5a2dacb31ab0faa94c1acc"

int main(int argc, char **argv) {
    const char *workload = NULL;
    const char *vec_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) workload = argv[++i];
        else if (strcmp(argv[i], "--vec") == 0 && i + 1 < argc) vec_path = argv[++i];
    }
    if (!workload || !vec_path || strcmp(workload, "rs_dm_60_36_hard") != 0) return 2;

    BobcatVecBank bank;
    if (bench_read_vec_bank(vec_path, &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    uint8_t *all_decoded = (uint8_t *)calloc((size_t)F * 36u, 1u);
    uint64_t *cycles = (uint64_t *)calloc(BOBCAT_BENCH_SAMPLES, sizeof(uint64_t));
    unsigned char work[60];

    for (uint32_t f = 0; f < F; ++f) {
        memcpy(work, bank.inputs + (size_t)f * 60u, 60u);
        if (RsDecode(work, DmtxSymbol24x24, DmtxUndefined) != DmtxPass) {
            fprintf(stderr, "libdmtx RsDecode failed on frame %u\n", f);
            return 1;
        }
        memcpy(all_decoded + (size_t)f * 36u, work, 36u);
    }
    if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * 36u) != 0) {
        fprintf(stderr, "libdmtx RsDecode message mismatch!\n");
        return 1;
    }

    for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
        memcpy(work, bank.inputs + (size_t)(i % F) * 60u, 60u);
        (void)RsDecode(work, DmtxSymbol24x24, DmtxUndefined);
    }
    for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
        const uint8_t *rx = bank.inputs + (size_t)(s % F) * 60u;
        const uint64_t t0 = bench_tsc_start();
        memcpy(work, rx, 60u);
        const DmtxPassFail rc = RsDecode(work, DmtxSymbol24x24, DmtxUndefined);
        const uint64_t t1 = bench_tsc_stop();
        if (rc != DmtxPass) return 1;
        cycles[s] = t1 - t0;
    }

    bench_emit_json_result(
        workload, "libdmtx_rs_decode", "Scalar-LUT", "BSD-2-Clause",
        "dmtx/libdmtx", LIBDMTX_SHA, F, 1u,
        cycles, BOBCAT_BENCH_SAMPLES, tsc_ghz,
        all_decoded, (size_t)F * 36u);

    free(all_decoded);
    free(cycles);
    bench_free_vec_bank(&bank);
    return 0;
}
