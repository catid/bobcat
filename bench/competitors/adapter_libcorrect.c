/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Benchmark Adapter for quiet/libcorrect
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include <correct-sse.h>
#include <correct.h>

#define LIBCORRECT_SHA "ee82e6673a806dfdf0a969b975ab36596ecc5401"

static uint8_t q8_to_correct_soft(int16_t llr_q8) {
    /* libcorrect: 0 -> bit 0, 255 -> bit 1, 128 -> erasure */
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

    BobcatVecBank bank;
    if (bench_read_vec_bank(vec_path, &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    uint8_t *all_decoded = (uint8_t *)calloc((size_t)F * bank.hdr.msg_bytes, 1u);
    uint64_t *cycles = (uint64_t *)calloc(BOBCAT_BENCH_SAMPLES, sizeof(uint64_t));
    if (!all_decoded || !cycles) return 2;

    const char *simd_isa = "Scalar";
    const char *impl_name = "libcorrect";

    if (strcmp(workload, "viterbi_k7_1024_soft") == 0) {
        simd_isa = "SSE4.1";
        impl_name = "libcorrect_viterbi_sse41";
        const correct_convolutional_polynomial_t poly[2] = { 0x6du, 0x4fu };
        correct_convolutional_sse *conv = correct_convolutional_sse_create(2u, 7u, poly);
        if (!conv) return 1;

        /* libcorrect flushes order+1 = 8 zero bits => 2*(1024+8) = 2064 soft symbols */
        uint8_t *syms_bank = (uint8_t *)calloc((size_t)F * 2064u, 1u);
        const int16_t *in_llrs = (const int16_t *)bank.inputs;
        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *dst = syms_bank + (size_t)f * 2064u;
            const int16_t *src = in_llrs + (size_t)f * 2060u;
            for (uint32_t b = 0; b < 2060u; ++b) {
                dst[b] = q8_to_correct_soft(src[b]);
            }
            /* Trailing 4 zero-flush symbols stay 0 (bit 0 from terminal state 0) */
        }

        uint8_t dec[136];
        for (uint32_t f = 0; f < F; ++f) {
            ssize_t got = correct_convolutional_sse_decode_soft(
                conv, syms_bank + (size_t)f * 2064u, 2064u, dec);
            if (got < 128) return 1;
            memcpy(all_decoded + (size_t)f * 128u, dec, 128u);
        }
        if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * 128u) != 0) {
            fprintf(stderr, "libcorrect viterbi K=7 decoded message mismatch!\n");
            return 1;
        }
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            (void)correct_convolutional_sse_decode_soft(
                conv, syms_bank + (size_t)(i % F) * 2064u, 2064u, dec);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint8_t *syms = syms_bank + (size_t)(s % F) * 2064u;
            const uint64_t c0 = bench_tsc_start();
            const ssize_t got = correct_convolutional_sse_decode_soft(conv, syms, 2064u, dec);
            const uint64_t c1 = bench_tsc_stop();
            if (got < 128) return 1;
            cycles[s] = c1 - c0;
        }
        correct_convolutional_sse_destroy(conv);
        free(syms_bank);
    } else if (strcmp(workload, "wava_k9_64_soft") == 0) {
        simd_isa = "SSE4.1";
        impl_name = "libcorrect_viterbi_k9_sse41";
        const correct_convolutional_polynomial_t poly[2] = { 0x1afu, 0x11du };
        correct_convolutional_sse *conv = correct_convolutional_sse_create(2u, 9u, poly);
        if (!conv) return 1;
        /* 3-pass wrap: 24 bytes (192 bits) => 2*(192 + 9 + 1) = 404 soft symbols; trailing 20 = 128 (erasure) */
        const size_t enc_bits = correct_convolutional_sse_encode_len(conv, 24u);
        uint8_t *syms_bank = (uint8_t *)malloc((size_t)F * enc_bits);
        memset(syms_bank, 128, (size_t)F * enc_bits);
        const int16_t *in_llrs = (const int16_t *)bank.inputs;
        for (uint32_t f = 0; f < F; ++f) {
            uint8_t *dst = syms_bank + (size_t)f * enc_bits;
            const int16_t *src = in_llrs + (size_t)f * 128u;
            for (uint32_t k = 0; k < 384u; ++k) {
                dst[k] = q8_to_correct_soft(src[k % 128u]);
            }
        }

        uint8_t dec[32];
        for (uint32_t f = 0; f < F; ++f) {
            ssize_t got = correct_convolutional_sse_decode_soft(
                conv, syms_bank + (size_t)f * enc_bits, enc_bits, dec);
            if (got < 24) return 1;
            memcpy(all_decoded + (size_t)f * 8u, dec + 8u, 8u);
        }
        if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * 8u) != 0) {
            fprintf(stderr, "libcorrect viterbi K=9 decoded message mismatch!\n");
            return 1;
        }
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            (void)correct_convolutional_sse_decode_soft(
                conv, syms_bank + (size_t)(i % F) * enc_bits, enc_bits, dec);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint8_t *syms = syms_bank + (size_t)(s % F) * enc_bits;
            const uint64_t c0 = bench_tsc_start();
            const ssize_t got = correct_convolutional_sse_decode_soft(conv, syms, enc_bits, dec);
            const uint64_t c1 = bench_tsc_stop();
            if (got < 24) return 1;
            cycles[s] = c1 - c0;
        }
        correct_convolutional_sse_destroy(conv);
        free(syms_bank);
    } else {
        uint16_t poly = 0x11du;
        uint8_t fcr = 0u, prim = 1u;
        size_t n = 0u, k = 0u;
        int is_soft_slice = 0;
        if (strcmp(workload, "rs_qr_26_19_hard") == 0) { poly = 0x11du; fcr = 0u; n = 26u; k = 19u; }
        else if (strcmp(workload, "rs_qr_44_28_hard") == 0) { poly = 0x11du; fcr = 0u; n = 44u; k = 28u; }
        else if (strcmp(workload, "rs_qr_44_28_soft") == 0) { poly = 0x11du; fcr = 0u; n = 44u; k = 28u; is_soft_slice = 1; }
        else if (strcmp(workload, "rs_dm_60_36_hard") == 0) { poly = 0x12du; fcr = 1u; n = 60u; k = 36u; }
        else if (strcmp(workload, "rs_cimbar_155_125_hard") == 0) { poly = 0x11du; fcr = 1u; n = 155u; k = 125u; }
        else return 1;

        simd_isa = "AVX2-autovec";
        impl_name = "libcorrect_rs";
        correct_reed_solomon *rs = correct_reed_solomon_create(poly, fcr, prim, n - k);
        if (!rs) return 1;

        uint8_t *rx_bank = bank.inputs;
        uint8_t *sliced = NULL;
        if (is_soft_slice) {
            sliced = (uint8_t *)calloc((size_t)F * n, 1u);
            const int16_t *llrs = (const int16_t *)bank.inputs;
            for (uint32_t f = 0; f < F; ++f) {
                for (size_t b = 0; b < n * 8u; ++b) {
                    if (llrs[(size_t)f * n * 8u + b] < 0) {
                        bench_set_bit_msb(sliced + (size_t)f * n, (uint32_t)b, 1u);
                    }
                }
            }
            rx_bank = sliced;
        }

        uint8_t dec[255];
        for (uint32_t f = 0; f < F; ++f) {
            if (correct_reed_solomon_decode(rs, rx_bank + (size_t)f * n, n, dec) != (ssize_t)k) return 1;
            memcpy(all_decoded + (size_t)f * k, dec, k);
        }
        if (memcmp(all_decoded, bank.expected_msgs, (size_t)F * k) != 0) return 1;
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            (void)correct_reed_solomon_decode(rs, rx_bank + (size_t)(i % F) * n, n, dec);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint8_t *rx = rx_bank + (size_t)(s % F) * n;
            const uint64_t c0 = bench_tsc_start();
            const ssize_t got = correct_reed_solomon_decode(rs, rx, n, dec);
            const uint64_t c1 = bench_tsc_stop();
            if (got != (ssize_t)k) return 1;
            cycles[s] = c1 - c0;
        }
        free(sliced);
        correct_reed_solomon_destroy(rs);
    }

    bench_emit_json_result(
        workload, impl_name, simd_isa, "BSD-3-Clause",
        "quiet/libcorrect", LIBCORRECT_SHA, F, 1u,
        cycles, BOBCAT_BENCH_SAMPLES, tsc_ghz,
        all_decoded, (size_t)F * bank.hdr.msg_bytes);

    free(all_decoded);
    free(cycles);
    bench_free_vec_bank(&bank);
    return 0;
}
