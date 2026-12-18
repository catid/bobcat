/*
 * Bobcat (BOBCAT_1.0) — OSD single-core latency smoke test (K kernel & A verified API)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "osd/kernels.hpp"

#include <algorithm>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vector>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

namespace {

static uint64_t now_ns() noexcept {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

static double measure_osd_kernel_us(
    uint32_t active_isa,
    uint32_t profile,
    uint32_t n,
    uint32_t k,
    uint32_t proposals,
    uint32_t iters_per_round) {
    using namespace bobcat::osd;
    const OsdKernelSet *ks = resolve_osd_kernels(active_isa);
    CHECK(ks != nullptr);

    alignas(64) static OsdNibbleWorkspace nw{};
    alignas(64) static uint64_t gu[kOsdMaxK][10];
    uint16_t scols[kOsdMaxN];
    uint16_t pcols[kOsdMaxK];
    uint8_t ispiv[kOsdMaxN];
    for (uint32_t j = 0u; j < n; ++j) {
        scols[j] = static_cast<uint16_t>(j);
    }

    const OsdPresetTables &pt = osd_preset_tables();
    const uint32_t m = n - k;
    const uint32_t p_bytes = (m + 7u) >> 3u;
    const uint32_t p_stride = ((m + 63u) >> 6u) * 8u;
    const uint32_t tiles = (proposals + 63u) >> 6u;

    auto init_gu = [&]() {
        const uint32_t u_off = (n <= 128u) ? 2u : 6u;
        for (uint32_t r = 0u; r < k; ++r) {
            if (profile == BOBCAT_OSD_QR1H) {
                for (uint32_t l = 0u; l < 4u; ++l) gu[r][l] = pt.qr1h_g[r][l];
                gu[r][4] = gu[r][5] = 0ULL;
            } else if (profile == BOBCAT_OSD_EBCH128) {
                gu[r][0] = pt.ebch128_g[r][0];
                gu[r][1] = pt.ebch128_g[r][1];
            }
            gu[r][u_off + 0u] = (r < 64u) ? (uint64_t{1} << r) : 0ULL;
            gu[r][u_off + 1u] = (r >= 64u) ? (uint64_t{1} << (r - 64u)) : 0ULL;
        }
    };

    uint32_t sink = 0u;
    for (uint32_t w = 0u; w < 16u; ++w) {
        init_gu();
        CHECK(ks->mrip_reduce(gu, n, k, scols, pcols, ispiv));
        for (uint32_t t = 0u; t < tiles; ++t) {
            sink ^= ks->tep_score_batch64(&nw, 64u, p_bytes, p_stride);
        }
    }

    std::vector<double> samples;
    samples.reserve(15u);
    for (uint32_t r = 0u; r < 15u; ++r) {
        const uint64_t t0 = now_ns();
        for (uint32_t it = 0u; it < iters_per_round; ++it) {
            init_gu();
            ks->mrip_reduce(gu, n, k, scols, pcols, ispiv);
            for (uint32_t t = 0u; t < tiles; ++t) {
                sink ^= ks->tep_score_batch64(&nw, 64u, p_bytes, p_stride);
            }
        }
        const uint64_t t1 = now_ns();
        samples.push_back(static_cast<double>(t1 - t0) / (1000.0 * static_cast<double>(iters_per_round)));
    }
    if (sink == 0xDEADBEEFu) printf("%u\n", sink);
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2u];
}

static double measure_osd_api_us(
    const bobcat_context_t *ctx,
    uint32_t profile,
    uint32_t n,
    uint32_t k,
    uint32_t order,
    uint32_t num_errs,
    uint32_t iters_per_round) {
    alignas(64) static uint8_t ws[131072];
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_CELL;
    pol.odds_bits = 6u;
    pol.calibration_id = bobcat::verify::find_calibrated_cell_id(
        bobcat::verify::make_osd_cell_tag(profile, n, k, order), pol);
    CHECK(pol.calibration_id != 0u);

    bobcat_osd_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version = BOBCAT_ABI_VERSION;
    p.profile = profile;
    p.order = order;
    p.n = n;
    p.k = k;

    uint8_t msg[16] = {};
    for (uint32_t b = 0u; b < k / 8u; ++b) {
        msg[b] = static_cast<uint8_t>(0x3Cu ^ (b * 29u));
    }
    uint8_t cw[64] = {};
    CHECK(bobcat_osd_encode(ctx, &p, { msg, k / 8u }, { ws, sizeof(ws) }, { cw, n / 8u }) == BOBCAT_OK);

    int16_t llrs[512];
    for (uint32_t j = 0u; j < n; ++j) {
        const uint32_t bit = (cw[j >> 3u] >> (7u - (j & 7u))) & 1u;
        const int16_t mag = static_cast<int16_t>(900 + ((j * 73u) % 900u));
        llrs[j] = bit ? static_cast<int16_t>(-mag) : mag;
    }
    for (uint32_t e = 0u; e < num_errs; ++e) {
        const uint32_t pos = (e * 19u + 5u) % n;
        llrs[pos] = (llrs[pos] > 0) ? static_cast<int16_t>(-110) : static_cast<int16_t>(110);
    }

    int16_t sync24[24];
    for (int si = 0; si < 24; ++si) {
        sync24[si] = 1024;
    }
    bobcat_rx_t rx = {
        &pol,
        { llrs, n, 16u, 0u },
        (n - k < 20u) ? bobcat_llr_t{ sync24, 24u, 16u, 0u } : bobcat_llr_t{ nullptr, 0u, 0u, 0u }
    };
    uint8_t dec[16] = {};
    bobcat_result_t rep{};

    for (uint32_t w = 0u; w < 16u; ++w) {
        CHECK(bobcat_osd_decode(ctx, &p, &rx, { ws, sizeof(ws) }, { dec, k / 8u }, &rep) == BOBCAT_OK);
    }
    CHECK(memcmp(dec, msg, k / 8u) == 0);

    std::vector<double> samples;
    samples.reserve(15u);
    for (uint32_t r = 0u; r < 15u; ++r) {
        const uint64_t t0 = now_ns();
        for (uint32_t it = 0u; it < iters_per_round; ++it) {
            CHECK(bobcat_osd_decode(ctx, &p, &rx, { ws, sizeof(ws) }, { dec, k / 8u }, &rep) == BOBCAT_OK);
        }
        const uint64_t t1 = now_ns();
        samples.push_back(static_cast<double>(t1 - t0) / (1000.0 * static_cast<double>(iters_per_round)));
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2u];
}

} // namespace

int main() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    printf("M2-B OSD Perf Smoke (Active ISA: %s)\n",
           bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)));

    const double k_qr1h  = measure_osd_kernel_us(ctx.active_isa, BOBCAT_OSD_QR1H,    208u, 72u,  2629u, 128u);
    const double k_ebch2 = measure_osd_kernel_us(ctx.active_isa, BOBCAT_OSD_EBCH128, 128u, 64u,  2081u, 128u);
    const double k_ebch3 = measure_osd_kernel_us(ctx.active_isa, BOBCAT_OSD_EBCH128, 128u, 64u, 43745u,  16u);

    const double a_qr1h  = measure_osd_api_us(&ctx, BOBCAT_OSD_QR1H,    208u,  72u, 2u, 14u, 64u);
    const double a_qr2h  = measure_osd_api_us(&ctx, BOBCAT_OSD_QR2H,    352u, 128u, 2u, 18u, 32u);
    const double a_il2p  = measure_osd_api_us(&ctx, BOBCAT_OSD_IL2P15,  120u, 104u, 2u,  2u, 64u);
    const double a_ebch2 = measure_osd_api_us(&ctx, BOBCAT_OSD_EBCH128, 128u,  64u, 2u, 10u, 64u);
    const double a_ebch3 = measure_osd_api_us(&ctx, BOBCAT_OSD_EBCH128, 128u,  64u, 3u, 11u,  8u);

    printf("  K QR1H (208,72)   OSD-2 : %6.2f us (Zen5 5.7GHz target   5.49 us)\n", k_qr1h);
    printf("  K eBCH (128,64)   OSD-2 : %6.2f us (Zen5 5.7GHz target   6.30 us)\n", k_ebch2);
    printf("  K eBCH (128,64)   OSD-3 : %6.2f us (Zen5 5.7GHz target  99.10 us)\n", k_ebch3);
    printf("  A QR1H (208,72)   OSD-2 : %6.2f us (Zen5 5.7GHz target   8.00 us)\n", a_qr1h);
    printf("  A QR2H (352,128)  OSD-2 : %6.2f us (Zen5 5.7GHz target  40.00 us)\n", a_qr2h);
    printf("  A IL2P15 (120,104)OSD-2 : %6.2f us (Zen5 5.7GHz target  20.00 us)\n", a_il2p);
    printf("  A eBCH (128,64)   OSD-2 : %6.2f us (Zen5 5.7GHz target   9.00 us)\n", a_ebch2);
    printf("  A eBCH (128,64)   OSD-3 : %6.2f us (Zen5 5.7GHz target 115.00 us)\n", a_ebch3);

    return 0;
}
