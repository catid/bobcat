/*
 * Bobcat (BOBCAT_1.0) — M1-A RS1B & QR-Header steady-state latency smoke benchmark
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

template <typename Fn>
static double median_ns(size_t rounds, size_t iters_per_round, Fn &&fn) {
    // Warmup
    for (size_t i = 0u; i < 64u; ++i) {
        fn();
    }
    std::vector<double> samples(rounds);
    for (size_t r = 0u; r < rounds; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        for (size_t i = 0u; i < iters_per_round; ++i) {
            fn();
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
        samples[r] = ns / static_cast<double>(iters_per_round);
    }
    std::sort(samples.begin(), samples.end());
    return samples[rounds / 2u];
}

int main() {
    volatile uint64_t spin_up = 0u;
    for (uint64_t i = 0u; i < 120000000ULL; ++i) { spin_up += i; }
    (void)spin_up;
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    std::printf("M1-A Perf Smoke (Active ISA: %s)\n", bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)));

    std::vector<uint8_t> ws_vec(1536 * 1024);
    uint8_t *ws64 = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});

    struct HardBench {
        const char *label;
        uint32_t poly;
        uint32_t basis;
        uint32_t fcr;
        uint32_t prim;
        uint32_t n;
        uint32_t k;
        uint32_t n_errs;
        double target_b1_ns;
        double target_b64_us;
    };
    static const HardBench kHard[6] = {
        { "QR 26/19",          0x11Du, BOBCAT_BASIS_POLY,       0u,   1u,  26u,  19u,  2u, 65.0,  0.35 },
        { "QR 44/28",          0x11Du, BOBCAT_BASIS_POLY,       0u,   1u,  44u,  28u,  4u, 100.0, 1.00 },
        { "ECC 200 60/36",     0x12Du, BOBCAT_BASIS_POLY,       1u,   1u,  60u,  36u,  6u, 130.0, 2.20 },
        { "ECC 200 243/175",   0x12Du, BOBCAT_BASIS_POLY,       1u,   1u,  243u, 175u, 8u, 440.0, 13.0 },
        { "libcimbar 155/125", 0x11Du, BOBCAT_BASIS_POLY,       1u,   1u,  155u, 125u, 8u, 200.0, 3.20 },
        { "CCSDS Dual 255/223",0x187u, BOBCAT_BASIS_CCSDS_DUAL, 112u, 11u, 255u, 223u, 8u, 230.0, 7.50 },
    };

    for (size_t i = 0u; i < 6u; ++i) {
        const HardBench &hb = kHard[i];
        bobcat_rs1b_params_t p{};
        p.struct_bytes = static_cast<uint32_t>(sizeof(p));
        p.abi_version = BOBCAT_ABI_VERSION;
        p.n = hb.n;
        p.k = hb.k;
        p.polynomial = hb.poly;
        p.fcr = hb.fcr;
        p.prim = hb.prim;
        p.basis = hb.basis;
        p.soft_mode = 0u;

        size_t ws1 = 0u, ws64_req = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &ws1) == BOBCAT_OK);
        CHECK(bobcat_rs1b_workspace_bytes(&p, 64u, &ws64_req) == BOBCAT_OK);

        std::vector<uint8_t> m64(64u * hb.k);
        for (size_t j = 0u; j < m64.size(); ++j) m64[j] = static_cast<uint8_t>((j * 29u + 3u) & 0xFFu);
        std::vector<uint8_t> cw64(64u * hb.n);
        CHECK(bobcat_rs1b_encode(&ctx, &p, 64u, { m64.data(), m64.size() }, { ws64, ws64_req }, { cw64.data(), cw64.size() }) == BOBCAT_OK);

        std::vector<uint8_t> rx64 = cw64;
        for (size_t w = 0u; w < 64u; ++w) {
            for (uint32_t e = 0u; e < hb.n_errs; ++e) {
                rx64[w * hb.n + (e * 3u) % hb.n] ^= static_cast<uint8_t>(0x31u + e);
            }
        }
        std::vector<uint8_t> out64(64u * hb.n);
        std::vector<bobcat_result_t> rep64(64u);

        const double b1_clean_ns = median_ns(9u, 1000u, [&]() {
            (void)bobcat_rs1b_decode(&ctx, &p, 1u, { cw64.data(), hb.n }, { nullptr, 0u }, { ws64, ws1 }, { out64.data(), hb.n }, rep64.data(), 1u);
        });
        const double b1_err_ns = median_ns(9u, 1000u, [&]() {
            (void)bobcat_rs1b_decode(&ctx, &p, 1u, { rx64.data(), hb.n }, { nullptr, 0u }, { ws64, ws1 }, { out64.data(), hb.n }, rep64.data(), 1u);
        });
        const double b64_err_us = median_ns(9u, 200u, [&]() {
            (void)bobcat_rs1b_decode(&ctx, &p, 64u, { rx64.data(), rx64.size() }, { nullptr, 0u }, { ws64, ws64_req }, { out64.data(), out64.size() }, rep64.data(), 64u);
        }) / 1000.0;

        std::printf("  %-18s | B=1 clean: %6.1f ns | B=1 (%u err): %6.1f ns (target %5.1f) | B=64 (%u err): %6.2f us (target %5.2f)\n",
            hb.label, b1_clean_ns, hb.n_errs, b1_err_ns, hb.target_b1_ns, hb.n_errs, b64_err_us, hb.target_b64_us);
    }

    // Soft RS_GMD_CHASE 64-lane + Glare 160-bit + QR Header 2-copy
    {
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
        pol.tail_mode = BOBCAT_TAIL_CELL;
        pol.odds_bits = 10u;
        pol.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_rs1b_cell_tag(155u, 125u, 0x11Du, 1u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE), pol);
        CHECK(pol.calibration_id != 0u);

        // 155/125 GMD+Chase 64-lane
        bobcat_rs1b_params_t p{};
        p.struct_bytes = static_cast<uint32_t>(sizeof(p));
        p.abi_version = BOBCAT_ABI_VERSION;
        p.n = 155u;
        p.k = 125u;
        p.polynomial = 0x11Du;
        p.fcr = 1u;
        p.prim = 1u;
        p.basis = BOBCAT_BASIS_POLY;
        p.soft_mode = BOBCAT_RS_GMD_CHASE;

        size_t req_ws = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &req_ws) == BOBCAT_OK);
        uint8_t msg[125] = {};
        uint8_t cw[155] = {};
        CHECK(bobcat_rs1b_encode(&ctx, &p, 1u, { msg, 125u }, { ws64, req_ws }, { cw, 155u }) == BOBCAT_OK);

        const double enc1_ns = median_ns(9u, 1000u, [&]() {
            (void)bobcat_rs1b_encode(&ctx, &p, 1u, { msg, 125u }, { ws64, req_ws }, { cw, 155u });
        });

        alignas(64) int16_t llrs[155 * 8];
        for (size_t i = 0u; i < 155u * 8u; ++i) llrs[i] = 1024;
        for (size_t e = 0u; e < 12u; ++e) llrs[e * 80u] = -180; // 12 corrupted bytes
        bobcat_rx_t rx{};
        rx.policy = &pol;
        rx.data = { llrs, 155u * 8u, 16u, 0u };
        uint8_t out_cw[155] = {};
        bobcat_result_t rep{};
        CHECK(bobcat_rs1b_decode_soft(&ctx, &p, &rx, 1u, { nullptr, 0u }, { ws64, req_ws }, { out_cw, 155u }, &rep, 1u) == BOBCAT_OK);

        const double gmd155_us = median_ns(9u, 200u, [&]() {
            (void)bobcat_rs1b_decode_soft(&ctx, &p, &rx, 1u, { nullptr, 0u }, { ws64, req_ws }, { out_cw, 155u }, &rep, 1u);
        }) / 1000.0;

        // 155/125 Glare 160 erasures (bound to exact 160-bit mask SHA-256, R2-P0-01)
        uint8_t er160[155] = {};
        for (uint32_t b = 0u; b < 20u; ++b) er160[b] = 0xFFu;
        p.soft_mode = BOBCAT_RS_BIT_ERASURES;
        pol.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_rs1b_cell_tag(155u, 125u, 0x11Du, 1u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_BIT_ERASURES, 160u, er160), pol);
        CHECK(pol.calibration_id != 0u);
        const double glare160_us = median_ns(9u, 100u, [&]() {
            (void)bobcat_rs1b_decode_soft(&ctx, &p, &rx, 1u, { er160, 155u }, { ws64, req_ws }, { out_cw, 155u }, &rep, 1u);
        }) / 1000.0;

        // QR Header 2-copy Format
        bobcat_qr_header_params_t qp{};
        qp.struct_bytes = static_cast<uint32_t>(sizeof(qp));
        qp.abi_version = BOBCAT_ABI_VERSION;
        qp.profile = BOBCAT_QR_FORMAT;
        qp.copies = 2u;
        bobcat_verify_policy_t qpol{};
        CHECK(bobcat_verify_policy_init(&qpol, sizeof(qpol)) == BOBCAT_OK);
        alignas(64) int16_t qllrs[30];
        for (size_t i = 0u; i < 30u; ++i) qllrs[i] = (((0x5412u >> (14u - (i % 15u))) & 1u) == 0u) ? 1536 : -1536;
        bobcat_rx_t qrx{};
        qrx.policy = &qpol;
        qrx.data = { qllrs, 30u, 16u, 0u };
        uint8_t qval = 0u;
        CHECK(bobcat_qr_header_decode_soft(&ctx, &qp, &qrx, { ws64, 16384u }, &qval, &rep) == BOBCAT_OK);
        const double qr_hdr_us = median_ns(9u, 1000u, [&]() {
            (void)bobcat_qr_header_decode_soft(&ctx, &qp, &qrx, { ws64, 16384u }, &qval, &rep);
        }) / 1000.0;

        std::printf("  155/125 B=1 encode : %6.1f ns (target 250.0 ns)\n", enc1_ns);
        std::printf("  155/125 GMD+Chase64: %6.2f us (target   4.20 us)\n", gmd155_us);
        std::printf("  155/125 Glare 160b : %6.2f us (target  40.00 us)\n", glare160_us);
        std::printf("  QR Format 2-copy ML: %6.2f us (target   1.50 us)\n", qr_hdr_us);
    }

    return 0;
}
