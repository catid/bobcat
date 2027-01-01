/*
 * Bobcat (BOBCAT_2.0) — Out-of-Tree Process-Isolated Benchmark Adapter for ka9q-fec
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include <fec.h>

#define KA9Q_SHA "8b843ea04acc26d159ef052da812290877ba8479"

/* Mirror v29 metric layout from viterbi29_sse2.c for circular tail-biting wrap */
typedef union { unsigned int w[256]; } ka9q_m29_t;
typedef union { unsigned long w[8]; unsigned char c[32]; } ka9q_d29_t;
struct ka9q_v29_view {
    ka9q_m29_t metrics1;
    ka9q_m29_t metrics2;
    ka9q_d29_t *dp;
    ka9q_m29_t *read_metrics, *new_metrics;
    ka9q_d29_t *decisions;
};

static uint8_t q8_to_ka9q_sym(int16_t llr_q8) {
    /* Bobcat LLR > 0 => bit 0; ka9q symbol 0 => bit 0, 255 => bit 1 */
    int v = 128 - ((int)llr_q8 >> 4);
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    return (uint8_t)v;
}

int main(int argc, char **argv) {
    const char *workload = NULL;
    const char *vec_path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) workload = argv[++i];
        else if (strcmp(argv[i], "--vec") == 0 && i + 1 < argc) vec_path = argv[++i];
    }
    if (!workload || !vec_path) return 2;

    /* Set Cpu_mode = SSE2 directly without stderr chatter from find_cpu_mode() */
    Cpu_mode = SSE2;

    BobcatVecBank bank;
    if (bench_read_vec_bank(vec_path, &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    uint8_t *all_decoded = (uint8_t *)calloc((size_t)F * bank.hdr.msg_bytes, 1u);
    uint64_t *cycles = (uint64_t *)calloc(BOBCAT_BENCH_SAMPLES, sizeof(uint64_t));
    if (!all_decoded || !cycles) return 2;

    const char *simd_isa = "Scalar";
    const char *impl_name = "ka9q_fec";

    if (strcmp(workload, "viterbi_k7_1024_soft") == 0) {
        simd_isa = "AVX-512-autovec";
        impl_name = "ka9q_viterbi27";
        int polys[2] = { 0x6d, 0x4f };
        set_viterbi27_polynomial(polys);
        void *vp = create_viterbi27(1024);
        if (!vp) return 1;

        uint8_t *syms_bank = (uint8_t *)malloc((size_t)F * 2060u);
        const int16_t *in_llrs = (const int16_t *)bank.inputs;
        for (size_t i = 0; i < (size_t)F * 2060u; ++i) {
            syms_bank[i] = q8_to_ka9q_sym(in_llrs[i]);
        }

        uint8_t dec[128];
        for (uint32_t f = 0; f < F; ++f) {
            init_viterbi27(vp, 0);
            update_viterbi27_blk(vp, syms_bank + (size_t)f * 2060u, 1030);
            chainback_viterbi27(vp, dec, 1024u, 0u);
            memcpy(all_decoded + (size_t)f * 128u, dec, 128u);
        }
        if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * 128u) != 0) {
            fprintf(stderr, "ka9q viterbi27 decoded message mismatch!\n");
            return 1;
        }
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            init_viterbi27(vp, 0);
            update_viterbi27_blk(vp, syms_bank + (size_t)(i % F) * 2060u, 1030);
            chainback_viterbi27(vp, dec, 1024u, 0u);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            uint8_t *syms = syms_bank + (size_t)(s % F) * 2060u;
            const uint64_t c0 = bench_tsc_start();
            init_viterbi27(vp, 0);
            update_viterbi27_blk(vp, syms, 1030);
            chainback_viterbi27(vp, dec, 1024u, 0u);
            const uint64_t c1 = bench_tsc_stop();
            cycles[s] = c1 - c0;
        }
        delete_viterbi27(vp);
        free(syms_bank);
    } else if (strcmp(workload, "wava_k9_64_soft") == 0) {
        simd_isa = "AVX-512-autovec";
        impl_name = "ka9q_viterbi29_tb";
        int polys[2] = { 0x1af, 0x11d };
        set_viterbi29_polynomial(polys);
        /* 3 circular passes (192 steps) + 8 wrap lookahead steps = 200 pairs */
        void *vp = create_viterbi29(192);
        if (!vp) return 1;

        uint8_t *syms_bank = (uint8_t *)malloc((size_t)F * 400u);
        const int16_t *in_llrs = (const int16_t *)bank.inputs;
        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *dst = syms_bank + (size_t)f * 400u;
            const int16_t *src = in_llrs + (size_t)f * 128u;
            for (uint32_t k = 0; k < 400u; ++k) {
                dst[k] = q8_to_ka9q_sym(src[k % 128u]);
            }
        }

        uint8_t dec24[24];
        struct ka9q_v29_view *vw = (struct ka9q_v29_view *)vp;
        for (uint32_t f = 0; f < F; ++f) {
            init_viterbi29(vp, 0);
            memset(vw->metrics1.w, 0, sizeof(vw->metrics1.w));
            update_viterbi29_blk(vp, syms_bank + (size_t)f * 400u, 200);
            unsigned int best_s = 0u;
            for (unsigned int st = 1u; st < 256u; ++st) {
                if (vw->read_metrics->w[st] < vw->read_metrics->w[best_s]) {
                    best_s = st;
                }
            }
            chainback_viterbi29(vp, dec24, 192u, best_s);
            memcpy(all_decoded + (size_t)f * 8u, dec24 + 16u, 8u);
        }
        if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * 8u) != 0) {
            fprintf(stderr, "ka9q viterbi29 tail-biting message mismatch!\n");
            return 1;
        }
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            init_viterbi29(vp, 0);
            memset(vw->metrics1.w, 0, sizeof(vw->metrics1.w));
            update_viterbi29_blk(vp, syms_bank + (size_t)(i % F) * 400u, 200);
            unsigned int best_s = 0u;
            for (unsigned int st = 1u; st < 256u; ++st) {
                if (vw->read_metrics->w[st] < vw->read_metrics->w[best_s]) best_s = st;
            }
            chainback_viterbi29(vp, dec24, 192u, best_s);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            uint8_t *syms = syms_bank + (size_t)(s % F) * 400u;
            const uint64_t c0 = bench_tsc_start();
            init_viterbi29(vp, 0);
            memset(vw->metrics1.w, 0, sizeof(vw->metrics1.w));
            update_viterbi29_blk(vp, syms, 200);
            unsigned int best_s = 0u;
            for (unsigned int st = 1u; st < 256u; ++st) {
                if (vw->read_metrics->w[st] < vw->read_metrics->w[best_s]) best_s = st;
            }
            chainback_viterbi29(vp, dec24, 192u, best_s);
            const uint64_t c1 = bench_tsc_stop();
            cycles[s] = c1 - c0;
        }
        delete_viterbi29(vp);
        free(syms_bank);
    } else if (strcmp(workload, "rs_ccsds_255_223_hard") == 0) {
        simd_isa = "Scalar";
        impl_name = "ka9q_decode_rs_ccsds";
        uint8_t work[255];
        for (uint32_t f = 0; f < F; ++f) {
            memcpy(work, bank.inputs + (size_t)f * 255u, 255u);
            if (decode_rs_ccsds(work, NULL, 0, 0) < 0) return 1;
            memcpy(all_decoded + (size_t)f * 223u, work, 223u);
        }
        if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * 223u) != 0) return 1;
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            memcpy(work, bank.inputs + (size_t)(i % F) * 255u, 255u);
            (void)decode_rs_ccsds(work, NULL, 0, 0);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint8_t *rx = bank.inputs + (size_t)(s % F) * 255u;
            const uint64_t c0 = bench_tsc_start();
            memcpy(work, rx, 255u);
            const int rc = decode_rs_ccsds(work, NULL, 0, 0);
            const uint64_t c1 = bench_tsc_stop();
            if (rc < 0) return 1;
            cycles[s] = c1 - c0;
        }
    } else {
        int poly = 0x11d, fcr = 0, prim = 1, n = 0, k = 0;
        int is_soft_slice = 0;
        if (strcmp(workload, "rs_qr_26_19_hard") == 0) { poly = 0x11d; fcr = 0; n = 26; k = 19; }
        else if (strcmp(workload, "rs_qr_44_28_hard") == 0) { poly = 0x11d; fcr = 0; n = 44; k = 28; }
        else if (strcmp(workload, "rs_qr_44_28_soft") == 0) { poly = 0x11d; fcr = 0; n = 44; k = 28; is_soft_slice = 1; }
        else if (strcmp(workload, "rs_dm_60_36_hard") == 0) { poly = 0x12d; fcr = 1; n = 60; k = 36; }
        else if (strcmp(workload, "rs_cimbar_155_125_hard") == 0) { poly = 0x11d; fcr = 1; n = 155; k = 125; }
        else return 1;

        simd_isa = "Scalar";
        impl_name = "ka9q_decode_rs_char";
        void *rs = init_rs_char(8, poly, fcr, prim, n - k, 255 - n);
        if (!rs) return 1;

        uint8_t *rx_bank = bank.inputs;
        uint8_t *sliced = NULL;
        if (is_soft_slice) {
            sliced = (uint8_t *)calloc((size_t)F * (size_t)n, 1u);
            const int16_t *llrs = (const int16_t *)bank.inputs;
            for (uint32_t f = 0; f < F; ++f) {
                for (int b = 0; b < n * 8; ++b) {
                    if (llrs[(size_t)f * (size_t)(n * 8) + (size_t)b] < 0) {
                        bench_set_bit_msb(sliced + (size_t)f * (size_t)n, (uint32_t)b, 1u);
                    }
                }
            }
            rx_bank = sliced;
        }

        uint8_t work[255];
        for (uint32_t f = 0; f < F; ++f) {
            memcpy(work, rx_bank + (size_t)f * (size_t)n, (size_t)n);
            if (decode_rs_char(rs, work, NULL, 0) < 0) return 1;
            memcpy(all_decoded + (size_t)f * (size_t)k, work, (size_t)k);
        }
        if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * (size_t)k) != 0) return 1;
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            memcpy(work, rx_bank + (size_t)(i % F) * (size_t)n, (size_t)n);
            (void)decode_rs_char(rs, work, NULL, 0);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint8_t *rx = rx_bank + (size_t)(s % F) * (size_t)n;
            const uint64_t c0 = bench_tsc_start();
            memcpy(work, rx, (size_t)n);
            const int rc = decode_rs_char(rs, work, NULL, 0);
            const uint64_t c1 = bench_tsc_stop();
            if (rc < 0) return 1;
            cycles[s] = c1 - c0;
        }
        free(sliced);
        free_rs_char(rs);
    }

    bench_emit_json_result(
        workload, impl_name, simd_isa, "LGPL-2.1+",
        "Opendigitalradio/ka9q-fec", KA9Q_SHA, F, 1u,
        cycles, BOBCAT_BENCH_SAMPLES, tsc_ghz,
        all_decoded, (size_t)F * bank.hdr.msg_bytes);

    free(all_decoded);
    free(cycles);
    bench_free_vec_bank(&bank);
    return 0;
}
