/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Process-Isolated OSS Competitor Bench Harness
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_BENCH_COMMON_H
#define BOBCAT_BENCH_COMMON_H

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../bench_alloc.h"

#if defined(__x86_64__) || defined(_M_X64)
#include <x86intrin.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define BOBCAT_VEC_MAGIC 0x42435631u /* "BCV1" */
#define BOBCAT_BENCH_WARMUP 64u
#define BOBCAT_BENCH_SAMPLES 512u

typedef struct BobcatVecHeader {
    uint32_t magic;
    uint32_t num_frames;
    uint32_t in_elems;
    uint32_t elem_bytes;
    uint32_t msg_bytes;
    uint32_t meta0;
    uint32_t meta1;
    uint32_t reserved;
} BobcatVecHeader;

typedef struct BobcatVecBank {
    BobcatVecHeader hdr;
    uint8_t *inputs;
    uint8_t *expected_msgs;
} BobcatVecBank;

static inline uint64_t bench_monotonic_ns(void) {
    struct timespec ts;
#if defined(CLOCK_MONOTONIC_RAW)
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
#else
    clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static inline uint64_t bench_tsc_start(void) {
#if defined(__x86_64__) || defined(_M_X64)
    uint32_t lo = 0, hi = 0;
    __asm__ __volatile__("lfence\n\trdtsc" : "=a"(lo), "=d"(hi) : : "memory");
    return ((uint64_t)hi << 32) | (uint64_t)lo;
#else
    return bench_monotonic_ns();
#endif
}

static inline uint64_t bench_tsc_stop(void) {
#if defined(__x86_64__) || defined(_M_X64)
    uint32_t lo = 0, hi = 0, aux = 0;
    __asm__ __volatile__("rdtscp\n\tlfence" : "=a"(lo), "=d"(hi), "=c"(aux) : : "memory");
    (void)aux;
    return ((uint64_t)hi << 32) | (uint64_t)lo;
#else
    return bench_monotonic_ns();
#endif
}

static inline double bench_measure_tsc_ghz(void) {
#if defined(__x86_64__) || defined(_M_X64)
    const uint64_t t0_ns = bench_monotonic_ns();
    const uint64_t c0 = bench_tsc_start();
    /* Active 12 ms calibration spin warms pinned core to steady P0 clock before timing */
    volatile uint64_t spin_acc = 0x9E3779B97F4A7C15ULL;
    while ((bench_monotonic_ns() - t0_ns) < 12000000ULL) {
        for (uint32_t k = 0; k < 256u; ++k) {
            spin_acc = (spin_acc * 6364136223846793005ULL) + 1442695040888963407ULL;
        }
    }
    (void)spin_acc;
    const uint64_t c1 = bench_tsc_stop();
    const uint64_t t1_ns = bench_monotonic_ns();
    if (t1_ns <= t0_ns || c1 <= c0) {
        return 1.0;
    }
    return (double)(c1 - c0) / (double)(t1_ns - t0_ns);
#else
    return 1.0;
#endif
}

/* Clean-room freestanding SHA-256 for decoded payload cross-verification */
static inline uint32_t bench_rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

static inline void bench_sha256_hex(const uint8_t *data, size_t len, char out_hex[65]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffaU, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    size_t padded_len = ((len + 9u + 63u) / 64u) * 64u;
    uint8_t *buf = (uint8_t *)calloc(padded_len, 1u);
    if (!buf) {
        fprintf(stderr, "OOM in bench_sha256_hex\n");
        exit(2);
    }
    if (len > 0u) {
        memcpy(buf, data, len);
    }
    buf[len] = 0x80u;
    uint64_t bit_len = (uint64_t)len * 8ULL;
    for (int i = 0; i < 8; ++i) {
        buf[padded_len - 1u - (size_t)i] = (uint8_t)((bit_len >> (i * 8)) & 0xFFu);
    }

    for (size_t off = 0; off < padded_len; off += 64u) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            const uint8_t *p = buf + off + (size_t)i * 4u;
            w[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = bench_rotr32(w[i - 15], 7u) ^ bench_rotr32(w[i - 15], 18u) ^ (w[i - 15] >> 3u);
            uint32_t s1 = bench_rotr32(w[i - 2], 17u) ^ bench_rotr32(w[i - 2], 19u) ^ (w[i - 2] >> 10u);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = bench_rotr32(e, 6u) ^ bench_rotr32(e, 11u) ^ bench_rotr32(e, 25u);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t temp1 = hh + S1 + ch + k[i] + w[i];
            uint32_t S0 = bench_rotr32(a, 2u) ^ bench_rotr32(a, 13u) ^ bench_rotr32(a, 22u);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t temp2 = S0 + maj;
            hh = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    free(buf);
    for (int i = 0; i < 8; ++i) {
        snprintf(out_hex + i * 8, 9u, "%08x", h[i]);
    }
    out_hex[64] = 0;
}

static inline int bench_write_vec_bank(
    const char *path,
    uint32_t num_frames,
    uint32_t in_elems,
    uint32_t elem_bytes,
    uint32_t msg_bytes,
    uint32_t meta0,
    uint32_t meta1,
    const void *inputs,
    const void *expected_msgs) {
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "Failed to open %s for writing\n", path);
        return -1;
    }
    BobcatVecHeader hdr;
    hdr.magic = BOBCAT_VEC_MAGIC;
    hdr.num_frames = num_frames;
    hdr.in_elems = in_elems;
    hdr.elem_bytes = elem_bytes;
    hdr.msg_bytes = msg_bytes;
    hdr.meta0 = meta0;
    hdr.meta1 = meta1;
    hdr.reserved = 0u;
    const size_t in_total = (size_t)num_frames * (size_t)in_elems * (size_t)elem_bytes;
    const size_t msg_total = (size_t)num_frames * (size_t)msg_bytes;
    if (fwrite(&hdr, sizeof(hdr), 1u, fp) != 1u ||
        fwrite(inputs, 1u, in_total, fp) != in_total ||
        fwrite(expected_msgs, 1u, msg_total, fp) != msg_total) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    return 0;
}

static inline int bench_read_vec_bank(const char *path, BobcatVecBank *out) {
    memset(out, 0, sizeof(*out));
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "Failed to open vector bank %s\n", path);
        return -1;
    }
    if (fread(&out->hdr, sizeof(out->hdr), 1u, fp) != 1u || out->hdr.magic != BOBCAT_VEC_MAGIC) {
        fprintf(stderr, "Invalid vector bank header in %s\n", path);
        fclose(fp);
        return -1;
    }
    const size_t in_total = (size_t)out->hdr.num_frames * (size_t)out->hdr.in_elems * (size_t)out->hdr.elem_bytes;
    const size_t msg_total = (size_t)out->hdr.num_frames * (size_t)out->hdr.msg_bytes;
    out->inputs = (uint8_t *)bench_alloc64(in_total);
    out->expected_msgs = (uint8_t *)bench_alloc64(msg_total);
    if (!out->inputs || !out->expected_msgs) {
        fclose(fp);
        return -1;
    }
    if (fread(out->inputs, 1u, in_total, fp) != in_total ||
        fread(out->expected_msgs, 1u, msg_total, fp) != msg_total) {
        fprintf(stderr, "Truncated vector bank %s\n", path);
        fclose(fp);
        return -1;
    }
    fclose(fp);
    return 0;
}

static inline void bench_free_vec_bank(BobcatVecBank *bank) {
    free(bank->inputs);
    free(bank->expected_msgs);
    memset(bank, 0, sizeof(*bank));
}

static inline int bench_cmp_double(const void *a, const void *b) {
    const double da = *(const double *)a;
    const double db = *(const double *)b;
    return (da < db) ? -1 : ((da > db) ? 1 : 0);
}

static inline void bench_emit_json_result_split_masked(
    const char *workload,
    const char *impl,
    const char *simd_isa,
    const char *license,
    const char *repo,
    const char *sha,
    uint32_t frames_verified,
    uint32_t accepted_frames,
    uint32_t rejected_frames,
    uint32_t wrong_frames,
    uint32_t batch_frames,
    const uint64_t *raw_cycles,
    size_t num_samples,
    const uint64_t *accepted_cycles,
    size_t num_accepted_samples,
    const uint8_t *accepted_frame_mask,
    size_t accepted_frame_mask_len,
    double tsc_ghz,
    const uint8_t *all_decoded_msgs,
    size_t all_decoded_bytes) {
    if (num_samples == 0u || batch_frames == 0u) {
        fprintf(stderr, "Invalid sample/batch count\n");
        exit(2);
    }
    double *ns_arr = (double *)malloc(num_samples * sizeof(double));
    double *cyc_arr = (double *)malloc(num_samples * sizeof(double));
    if (!ns_arr || !cyc_arr) {
        fprintf(stderr, "OOM in bench_emit_json_result\n");
        exit(2);
    }
    for (size_t i = 0; i < num_samples; ++i) {
        const double cyc_per_frame = (double)raw_cycles[i] / (double)batch_frames;
        cyc_arr[i] = cyc_per_frame;
        ns_arr[i] = cyc_per_frame / tsc_ghz;
    }
    qsort(ns_arr, num_samples, sizeof(double), bench_cmp_double);
    qsort(cyc_arr, num_samples, sizeof(double), bench_cmp_double);

    const size_t idx50 = num_samples / 2u;
    size_t idx99 = (size_t)ceil(0.99 * (double)num_samples);
    if (idx99 > 0u) {
        idx99 -= 1u;
    }
    if (idx99 >= num_samples) {
        idx99 = num_samples - 1u;
    }
    if (idx99 < idx50) {
        idx99 = idx50;
    }

    const double p50_ns = ns_arr[idx50];
    double p99_ns = ns_arr[idx99];
    if (p99_ns < p50_ns) {
        p99_ns = p50_ns;
    }
    /* Format to 0.1 ns resolution and ensure rounded p99 >= rounded p50 */
    const double r_p50 = floor(p50_ns * 10.0 + 0.5) / 10.0;
    double r_p99 = floor(p99_ns * 10.0 + 0.5) / 10.0;
    if (r_p99 < r_p50) {
        r_p99 = r_p50;
    }
    const double cyc_p50 = cyc_arr[idx50];

    char sha256_hex[65];
    bench_sha256_hex(all_decoded_msgs, all_decoded_bytes, sha256_hex);

    int have_acc = 0;
    double acc_p50 = 0.0;
    double acc_p99 = 0.0;
    size_t acc_cnt = 0u;
    if (accepted_cycles != NULL && num_accepted_samples > 0u) {
        double *acc_ns = (double *)malloc(num_accepted_samples * sizeof(double));
        if (!acc_ns) {
            fprintf(stderr, "OOM in bench_emit_json_result_split\n");
            exit(2);
        }
        for (size_t i = 0; i < num_accepted_samples; ++i) {
            acc_ns[i] = ((double)accepted_cycles[i] / (double)batch_frames) / tsc_ghz;
        }
        qsort(acc_ns, num_accepted_samples, sizeof(double), bench_cmp_double);
        const size_t a50 = num_accepted_samples / 2u;
        size_t a99 = (size_t)ceil(0.99 * (double)num_accepted_samples);
        if (a99 > 0u) a99 -= 1u;
        if (a99 >= num_accepted_samples) a99 = num_accepted_samples - 1u;
        if (a99 < a50) a99 = a50;
        acc_p50 = floor(acc_ns[a50] * 10.0 + 0.5) / 10.0;
        acc_p99 = floor(acc_ns[a99] * 10.0 + 0.5) / 10.0;
        if (acc_p99 < acc_p50) acc_p99 = acc_p50;
        acc_cnt = num_accepted_samples;
        have_acc = 1;
        free(acc_ns);
    }

    char acc_p50_buf[32], acc_p99_buf[32];
    if (have_acc) {
        snprintf(acc_p50_buf, sizeof(acc_p50_buf), "%.1f", acc_p50);
        snprintf(acc_p99_buf, sizeof(acc_p99_buf), "%.1f", acc_p99);
    } else {
        snprintf(acc_p50_buf, sizeof(acc_p50_buf), "null");
        snprintf(acc_p99_buf, sizeof(acc_p99_buf), "null");
    }

    char mask_json[272];
    if (accepted_frame_mask != NULL && accepted_frame_mask_len == (size_t)frames_verified && frames_verified > 0u && frames_verified <= 1024u) {
        const size_t nbytes = ((size_t)frames_verified + 7u) / 8u;
        size_t pos = 0u;
        mask_json[pos++] = '"';
        static const char kHex[] = "0123456789abcdef";
        for (size_t bi = 0u; bi < nbytes; ++bi) {
            uint8_t byte_val = 0u;
            for (size_t bit = 0u; bit < 8u; ++bit) {
                const size_t fi = bi * 8u + bit;
                if (fi < (size_t)frames_verified && accepted_frame_mask[fi] != 0u) {
                    byte_val |= (uint8_t)(1u << bit);
                }
            }
            mask_json[pos++] = kHex[byte_val >> 4u];
            mask_json[pos++] = kHex[byte_val & 0x0Fu];
        }
        mask_json[pos++] = '"';
        mask_json[pos] = '\0';
    } else {
        snprintf(mask_json, sizeof(mask_json), "null");
    }

    printf("{\"workload\":\"%s\",\"impl\":\"%s\",\"simd_isa\":\"%s\",\"license\":\"%s\","
           "\"repo\":\"%s\",\"sha\":\"%s\",\"frames_verified\":%u,"
           "\"accepted_frames\":%u,\"rejected_frames\":%u,\"wrong_frames\":%u,"
           "\"samples\":%zu,\"accepted_samples\":%zu,\"accepted_mask\":%s,\"batch\":%u,"
           "\"median_ns\":%.1f,\"p99_ns\":%.1f,\"accepted_median_ns\":%s,\"accepted_p99_ns\":%s,"
           "\"cycles_p50\":%.1f,\"tsc_ghz\":%.4f,"
           "\"decoded_sha256\":\"%s\"}\n",
           workload, impl, simd_isa, license, repo, sha,
           frames_verified, accepted_frames, rejected_frames, wrong_frames,
           num_samples, acc_cnt, mask_json, batch_frames,
           r_p50, r_p99, acc_p50_buf, acc_p99_buf, cyc_p50, tsc_ghz, sha256_hex);

    free(ns_arr);
    free(cyc_arr);
}

static inline void bench_emit_json_result_split(
    const char *workload,
    const char *impl,
    const char *simd_isa,
    const char *license,
    const char *repo,
    const char *sha,
    uint32_t frames_verified,
    uint32_t accepted_frames,
    uint32_t rejected_frames,
    uint32_t wrong_frames,
    uint32_t batch_frames,
    const uint64_t *raw_cycles,
    size_t num_samples,
    const uint64_t *accepted_cycles,
    size_t num_accepted_samples,
    double tsc_ghz,
    const uint8_t *all_decoded_msgs,
    size_t all_decoded_bytes) {
    bench_emit_json_result_split_masked(
        workload, impl, simd_isa, license, repo, sha,
        frames_verified, accepted_frames, rejected_frames, wrong_frames,
        batch_frames, raw_cycles, num_samples, accepted_cycles, num_accepted_samples,
        NULL, 0u, tsc_ghz, all_decoded_msgs, all_decoded_bytes);
}

static inline void bench_emit_json_result_ex(
    const char *workload,
    const char *impl,
    const char *simd_isa,
    const char *license,
    const char *repo,
    const char *sha,
    uint32_t frames_verified,
    uint32_t accepted_frames,
    uint32_t rejected_frames,
    uint32_t wrong_frames,
    uint32_t batch_frames,
    const uint64_t *raw_cycles,
    size_t num_samples,
    double tsc_ghz,
    const uint8_t *all_decoded_msgs,
    size_t all_decoded_bytes) {
    bench_emit_json_result_split(
        workload, impl, simd_isa, license, repo, sha,
        frames_verified, accepted_frames, rejected_frames, wrong_frames,
        batch_frames, raw_cycles, num_samples, NULL, 0u, tsc_ghz,
        all_decoded_msgs, all_decoded_bytes);
}

static inline void bench_emit_json_result(
    const char *workload,
    const char *impl,
    const char *simd_isa,
    const char *license,
    const char *repo,
    const char *sha,
    uint32_t frames_verified,
    uint32_t batch_frames,
    const uint64_t *raw_cycles,
    size_t num_samples,
    double tsc_ghz,
    const uint8_t *all_decoded_msgs,
    size_t all_decoded_bytes) {
    bench_emit_json_result_ex(
        workload, impl, simd_isa, license, repo, sha,
        frames_verified, frames_verified, 0u, 0u, batch_frames,
        raw_cycles, num_samples, tsc_ghz, all_decoded_msgs, all_decoded_bytes);
}

static inline uint32_t bench_get_bit_msb(const uint8_t *buf, uint32_t bit_idx) {
    return (buf[bit_idx >> 3u] >> (7u - (bit_idx & 7u))) & 1u;
}

static inline void bench_set_bit_msb(uint8_t *buf, uint32_t bit_idx, uint32_t val) {
    const uint8_t mask = (uint8_t)(1u << (7u - (bit_idx & 7u)));
    if (val) {
        buf[bit_idx >> 3u] |= mask;
    } else {
        buf[bit_idx >> 3u] &= (uint8_t)(~mask);
    }
}

#ifdef __cplusplus
}
#endif

#endif /* BOBCAT_BENCH_COMMON_H */
