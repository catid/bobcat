/*
 * Bobcat (BOBCAT_1.0) — Out-of-Tree Benchmark Adapter for zxing-cpp/zxing-cpp
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bench_common.h"
#include "ReedSolomon.h"
#include "qrcode/QRFormatInformation.h"

#include <cstring>
#include <span>
#include <string>
#include <vector>

#define ZXING_SHA "e6498184238c94bb3b1a2bb84b564315148b47d5"

int main(int argc, char **argv) {
    std::string workload;
    std::string vec_path;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--workload" && i + 1 < argc) workload = argv[++i];
        else if (a == "--vec" && i + 1 < argc) vec_path = argv[++i];
    }
    if (workload.empty() || vec_path.empty()) return 2;

    BobcatVecBank bank{};
    if (bench_read_vec_bank(vec_path.c_str(), &bank) != 0) return 1;
    const uint32_t F = bank.hdr.num_frames;
    const double tsc_ghz = bench_measure_tsc_ghz();

    std::vector<uint8_t> all_decoded(static_cast<size_t>(F) * bank.hdr.msg_bytes);
    std::vector<uint64_t> cycles(BOBCAT_BENCH_SAMPLES);
    const char *impl_name = "zxing_rs";

    if (workload == "qr_format_30_5") {
        impl_name = "zxing_qr_format";
        std::vector<uint32_t> copy0(F, 0u), copy1(F, 0u);
        const int16_t *llrs = reinterpret_cast<const int16_t *>(bank.inputs);
        for (uint32_t f = 0; f < F; ++f) {
            uint32_t w0 = 0u, w1 = 0u;
            for (uint32_t b = 0; b < 15u; ++b) {
                if (llrs[f * 30u + b] < 0) w0 |= (1u << (14u - b));
                if (llrs[f * 30u + 15u + b] < 0) w1 |= (1u << (14u - b));
            }
            /* DecodeQR expects copy 2 as 16-bit grid slice with ISO 18004 Figure 25 Dark Module at bit 8 */
            const uint32_t w1_16 = ((w1 & 0x7F00u) << 1u) | 0x100u | (w1 & 0x00FFu);
            copy0[f] = w0;
            copy1[f] = w1_16;
            auto fi = ZXing::QRCode::FormatInformation::DecodeQR(w0, w1_16);
            if (!fi.isValid()) return 1;
            all_decoded[f] = fi.data;
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, F) != 0) {
            std::fprintf(stderr, "zxing QRFormatInformation mismatch!\n");
            return 1;
        }
        volatile uint8_t sink = 0u;
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            auto fi = ZXing::QRCode::FormatInformation::DecodeQR(copy0[i % F], copy1[i % F]);
            sink ^= fi.data;
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint32_t w0 = copy0[s % F], w1 = copy1[s % F];
            const uint64_t c0 = bench_tsc_start();
            auto fi = ZXing::QRCode::FormatInformation::DecodeQR(w0, w1);
            const uint64_t c1 = bench_tsc_stop();
            if (!fi.isValid()) return 1;
            sink ^= fi.data;
            cycles[s] = c1 - c0;
        }
        (void)sink;
    } else {
        ZXing::RSField field = ZXing::RSField::QRCode;
        size_t n = 0u, k = 0u;
        bool is_soft = false;
        if (workload == "rs_qr_26_19_hard") { field = ZXing::RSField::QRCode; n = 26u; k = 19u; }
        else if (workload == "rs_qr_44_28_hard") { field = ZXing::RSField::QRCode; n = 44u; k = 28u; }
        else if (workload == "rs_qr_44_28_soft") { field = ZXing::RSField::QRCode; n = 44u; k = 28u; is_soft = true; }
        else if (workload == "rs_dm_60_36_hard") { field = ZXing::RSField::DataMatrix; n = 60u; k = 36u; }
        else return 1;

        std::vector<uint8_t> sliced;
        const uint8_t *rx_bank = bank.inputs;
        if (is_soft) {
            sliced.assign(static_cast<size_t>(F) * n, 0u);
            const int16_t *llrs = reinterpret_cast<const int16_t *>(bank.inputs);
            for (uint32_t f = 0; f < F; ++f) {
                for (size_t b = 0; b < n * 8u; ++b) {
                    if (llrs[f * n * 8u + b] < 0) bench_set_bit_msb(sliced.data() + f * n, static_cast<uint32_t>(b), 1u);
                }
            }
            rx_bank = sliced.data();
        }

        uint8_t work[255];
        const int num_ecc = static_cast<int>(n - k);
        for (uint32_t f = 0; f < F; ++f) {
            std::memcpy(work, rx_bank + f * n, n);
            if (!ZXing::ReedSolomonDecode(field, std::span<uint8_t>(work, n), num_ecc)) return 1;
            std::memcpy(all_decoded.data() + f * k, work, k);
        }
        if (std::memcmp(all_decoded.data(), bank.expected_msgs, F * k) != 0) return 1;
        for (uint32_t i = 0; i < BOBCAT_BENCH_WARMUP; ++i) {
            std::memcpy(work, rx_bank + (i % F) * n, n);
            (void)ZXing::ReedSolomonDecode(field, std::span<uint8_t>(work, n), num_ecc);
        }
        for (uint32_t s = 0; s < BOBCAT_BENCH_SAMPLES; ++s) {
            const uint8_t *rx = rx_bank + (s % F) * n;
            const uint64_t c0 = bench_tsc_start();
            std::memcpy(work, rx, n);
            auto ok = ZXing::ReedSolomonDecode(field, std::span<uint8_t>(work, n), num_ecc);
            const uint64_t c1 = bench_tsc_stop();
            if (!ok) return 1;
            cycles[s] = c1 - c0;
        }
    }

    bench_emit_json_result(
        workload.c_str(), impl_name, "AVX2-autovec", "Apache-2.0",
        "zxing-cpp/zxing-cpp", ZXING_SHA, F, 1u,
        cycles.data(), cycles.size(), tsc_ghz,
        all_decoded.data(), all_decoded.size());
    bench_free_vec_bank(&bank);
    return 0;
}
