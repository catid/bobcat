/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Process-Isolated Benchmark Adapter for libm17
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include <m17.h>

#define LIBM17_SHA "c749bb409c624baf3c189156c1c930630e981db1"

static uint16_t q8_to_m17_soft(int16_t llr_q8) {
    /* libm17: 0x0000 => strong bit 0, 0xFFFF => strong bit 1; Bobcat LLR > 0 => bit 0 */
    int v = 32767 - ((int)llr_q8 * 12);
    if (v < 0) v = 0;
    if (v > 65535) v = 65535;
    return (uint16_t)v;
}

int main(int argc, char **argv) {
    const char *workload = NULL;
    const char *vec_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) workload = argv[++i];
        else if (strcmp(argv[i], "--vec") == 0 && i + 1 < argc) vec_path = argv[++i];
    }
    if (!workload || !vec_path || strcmp(workload, "golay_m17_24_12_soft") != 0) return 2;

    BobcatVecBank bank;
    if (bench_read_vec_bank(vec_path, &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    uint16_t *soft_bank = (uint16_t *)aligned_alloc(64u, ((size_t)F * 24u * sizeof(uint16_t) + 63u) & ~63ULL);
    const int16_t *in_q8 = (const int16_t *)bank.inputs;
    for (size_t i = 0; i < (size_t)F * 24u; ++i) {
        soft_bank[i] = q8_to_m17_soft(in_q8[i]);
    }

    uint8_t *all_decoded = (uint8_t *)calloc((size_t)F * 2u, 1u);
    uint64_t *cycles = (uint64_t *)calloc(BOBCAT_BENCH_SAMPLES, sizeof(uint64_t));

    for (uint32_t f = 0; f < F; ++f) {
        const uint16_t m12 = golay24_sdecode(soft_bank + (size_t)f * 24u);
        if (m12 == M17_GOLAY_UNCORRECTABLE) {
            fprintf(stderr, "libm17 golay24_sdecode rejected frame %u\n", f);
            return 1;
        }
        all_decoded[f * 2u + 0u] = (uint8_t)((m12 >> 4u) & 0xFFu);
        all_decoded[f * 2u + 1u] = (uint8_t)((m12 & 0x0Fu) << 4u);
    }
    if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * 2u) != 0) {
        fprintf(stderr, "libm17 golay24_sdecode message mismatch!\n");
        return 1;
    }

    volatile uint16_t sink = 0u;
    for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
        sink ^= golay24_sdecode(soft_bank + (size_t)(i % F) * 24u);
    }
    for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
        const uint16_t *cw = soft_bank + (size_t)(s % F) * 24u;
        const uint64_t c0 = bench_tsc_start();
        const uint16_t m12 = golay24_sdecode(cw);
        const uint64_t c1 = bench_tsc_stop();
        if (m12 == M17_GOLAY_UNCORRECTABLE) return 1;
        sink ^= m12;
        cycles[s] = c1 - c0;
    }
    (void)sink;

    bench_emit_json_result(
        workload, "libm17_golay24_sdecode", "POPCNT-SWAR", "GPL-2.0",
        "M17-Project/libm17", LIBM17_SHA, F, 1u,
        cycles, BOBCAT_BENCH_SAMPLES, tsc_ghz,
        all_decoded, (size_t)F * 2u);

    free(soft_bank);
    free(all_decoded);
    free(cycles);
    bench_free_vec_bank(&bank);
    return 0;
}
