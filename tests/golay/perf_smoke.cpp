/*
 * Bobcat (BOBCAT_1.0) — M1-B Short Block & Turyn Golay §5.2 Speed-Matrix Smoke Gate
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "core/dispatch.hpp"
#include "golay/internal.hpp"
#include "golay/kernels.hpp"
#include "../verify/prng_sha256.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#if defined(__linux__)
#include <sched.h>
#include <time.h>
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define BOBCAT_UNDER_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define BOBCAT_UNDER_SANITIZER 1
#endif
#endif

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace perf_inc {
#include "generated/short_codes.inc"
} // namespace perf_inc

namespace {

static bobcat_golay_short_params_t make_params(
    uint32_t profile, uint32_t algorithm = BOBCAT_SHORT_ML, uint32_t uap = 0u) noexcept {
    bobcat_golay_short_params_t p{};
    p.struct_bytes = static_cast<uint32_t>(sizeof(p));
    p.abi_version = BOBCAT_ABI_VERSION;
    p.profile = profile;
    p.algorithm = algorithm;
    p.uap = uap;
    return p;
}

#if defined(__linux__)
static void pin_to_quiet_single_core() noexcept {
    cpu_set_t mask;
    CPU_ZERO(&mask);
    if (sched_getaffinity(0, sizeof(mask), &mask) != 0) {
        return;
    }
    int n_cpus = 0;
    for (int c = 0; c < 256 && c < CPU_SETSIZE; ++c) {
        if (CPU_ISSET(c, &mask)) { n_cpus = c + 1; }
    }
    auto read_busy = [](uint64_t *busy, int max_c) noexcept {
        for (int i = 0; i < max_c; ++i) { busy[i] = 0ULL; }
        FILE *fp = std::fopen("/proc/stat", "r");
        if (fp == nullptr) { return; }
        char line[256];
        while (std::fgets(line, sizeof(line), fp) != nullptr) {
            int cid = -1;
            unsigned long long u = 0, n = 0, s = 0, idl = 0, io = 0, irq = 0, sirq = 0, stl = 0;
            if (std::sscanf(line, "cpu%d %llu %llu %llu %llu %llu %llu %llu %llu",
                            &cid, &u, &n, &s, &idl, &io, &irq, &sirq, &stl) >= 5) {
                if (cid >= 0 && cid < max_c) {
                    busy[cid] = static_cast<uint64_t>(u + n + s + irq + sirq + stl);
                }
            }
        }
        std::fclose(fp);
    };
    uint64_t b0[256], b1[256];
    read_busy(b0, 256);
    struct timespec ts = { 0, 15000000L };
    (void)nanosleep(&ts, nullptr);
    read_busy(b1, 256);

    const int half = (n_cpus >= 8 && (n_cpus & 1) == 0) ? (n_cpus / 2) : n_cpus;
    int best_cpu = -1;
    uint64_t best_delta = ~uint64_t{0};
    for (int c = 2; c < half && c < CPU_SETSIZE; ++c) {
        if (!CPU_ISSET(c, &mask)) { continue; }
        uint64_t d = (b1[c] >= b0[c]) ? (b1[c] - b0[c]) : 0ULL;
        if (half < n_cpus && (c + half) < 256) {
            const uint64_t ds = (b1[c + half] >= b0[c + half]) ? (b1[c + half] - b0[c + half]) : 0ULL;
            d += ds;
        }
        if (d < best_delta) {
            best_delta = d;
            best_cpu = c;
            if (d == 0ULL) { break; }
        }
    }
    if (best_cpu >= 0) {
        cpu_set_t pin;
        CPU_ZERO(&pin);
        CPU_SET(best_cpu, &pin);
        (void)sched_setaffinity(0, sizeof(pin), &pin);
        // Ramp core out of idle P-state before timing
        volatile uint64_t spin = 0x9E3779B97F4A7C15ULL;
        const auto t_end = std::chrono::steady_clock::now() + std::chrono::milliseconds(12);
        while (std::chrono::steady_clock::now() < t_end) {
            for (int k = 0; k < 4096; ++k) { spin = spin * 6364136223846793005ULL + 1ULL; }
        }
    }
}
#else
static void pin_to_quiet_single_core() noexcept {}
#endif

} // namespace

int main() {
    pin_to_quiet_single_core();

    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    std::vector<uint8_t> ws_vec(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
    uint8_t *ws64 = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});
    const bobcat_rw_t ws = { ws64, bobcat::golay::kGolayShortWorkspaceBytes };

    alignas(64) int16_t corpus_turyn[64][24];
    for (uint32_t j = 0u; j < 64u; ++j) {
        bobcat::test_util::SplitMix64 rng(0x123456789ABCDEF0ULL + j);
        for (uint32_t i = 0u; i < 24u; ++i) {
            corpus_turyn[j][i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 255ULL) - 127);
        }
    }
    alignas(64) int32_t w3x64[192];
    uint32_t sum_u32[4]{};
    int32_t met_s32[2]{};
    volatile uint64_t sink = 0ULL;

#if defined(BOBCAT_UNDER_SANITIZER)
    static constexpr uint32_t kTurynWarm = 1024u;
    static constexpr uint32_t kTurynBurst = 512u;
    static constexpr uint32_t kPocWarm = 512u;
    static constexpr uint32_t kPocBurst = 256u;
    static constexpr uint32_t kHardBurst = 256u;
    static constexpr uint32_t kSoftScale = 16u;
#else
    static constexpr uint32_t kTurynWarm = 262144u;
    static constexpr uint32_t kTurynBurst = 16384u;
    static constexpr uint32_t kPocWarm = 16384u;
    static constexpr uint32_t kPocBurst = 2048u;
    static constexpr uint32_t kHardBurst = 4096u;
    static constexpr uint32_t kSoftScale = 1u;
#endif

    auto bench_turyn = [&](bobcat_isa_t isa) -> double {
        if (!bobcat::is_isa_supported(isa)) {
            return -1.0;
        }
        const bobcat::golay::GolayKernelTable *kt = bobcat::golay::select_golay_kernels(static_cast<uint32_t>(isa));
        CHECK(kt != nullptr);
        for (uint32_t w = 0u; w < kTurynWarm; ++w) {
            kt->turyn_ml(corpus_turyn[w & 63u], w3x64, sum_u32, met_s32);
            sink ^= sum_u32[0];
        }
        double best_ns = 1.0e18;
        for (uint32_t rep = 0u; rep < 15u; ++rep) {
            const auto t0 = std::chrono::steady_clock::now();
            for (uint32_t it = 0u; it < kTurynBurst; ++it) {
                kt->turyn_ml(corpus_turyn[it & 63u], w3x64, sum_u32, met_s32);
                sink += sum_u32[0];
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(kTurynBurst);
            if (ns < best_ns) {
                best_ns = ns;
            }
        }
        return best_ns;
    };

    const double ns_auto = bench_turyn(bobcat_detected_isa());
    const double ns_avx2 = bench_turyn(BOBCAT_ISA_AVX2);
    const double ns_scal = bench_turyn(BOBCAT_ISA_SCALAR);

    uint32_t poc_cut_offsets[33];
    uint32_t poc_off = 0u;
    for (uint32_t k = 0u; k <= 32u; ++k) {
        poc_cut_offsets[k] = poc_off;
        poc_off += ((static_cast<uint32_t>(perf_inc::kTrellisPocsag32CutSizes[k]) + 15u) & ~15u);
    }
    std::vector<int32_t> poc_fwd_vec(poc_off + 32u, 0);
    std::vector<uint8_t> poc_surv_vec(poc_off + 32u, 0u);
    int32_t *poc_fwd = reinterpret_cast<int32_t *>((reinterpret_cast<uintptr_t>(poc_fwd_vec.data()) + 63u) & ~uintptr_t{63u});
    uint8_t *poc_surv = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(poc_surv_vec.data()) + 63u) & ~uintptr_t{63u});
    alignas(64) int16_t corpus_poc32_k[64][32];
    for (uint32_t j = 0u; j < 64u; ++j) {
        bobcat::test_util::SplitMix64 rng(0x9E3779B97F4A7C15ULL + j);
        for (uint32_t i = 0u; i < 32u; ++i) {
            corpus_poc32_k[j][i] = static_cast<int16_t>((static_cast<int32_t>(rng.next() % 201ULL) - 100) * 256);
        }
    }
    uint8_t poc_bits_out[32]{};
    int32_t poc_dis_out = 0;
    const bobcat::golay::GolayKernelTable *kt_best =
        bobcat::golay::select_golay_kernels(static_cast<uint32_t>(bobcat_detected_isa()));
    for (uint32_t w = 0u; w < kPocWarm; ++w) {
        kt_best->syndrome_acs(
            32u, perf_inc::kTrellisPocsag32Order, perf_inc::kTrellisPocsag32StepOps,
            perf_inc::kTrellisPocsag32StepCurSz, perf_inc::kTrellisPocsag32StepNxtSz,
            perf_inc::kTrellisPocsag32StepDelta, perf_inc::kTrellisPocsag32BridgeSrc0,
            perf_inc::kTrellisPocsag32BridgeSrc1, poc_cut_offsets,
            corpus_poc32_k[w & 63u], poc_fwd, poc_surv, poc_bits_out, &poc_dis_out, nullptr, nullptr);
        sink ^= static_cast<uint32_t>(poc_dis_out);
    }
    double ns_k_poc32 = 1.0e18;
    for (uint32_t rep = 0u; rep < 13u; ++rep) {
        const auto t0 = std::chrono::steady_clock::now();
        for (uint32_t it = 0u; it < kPocBurst; ++it) {
            kt_best->syndrome_acs(
                32u, perf_inc::kTrellisPocsag32Order, perf_inc::kTrellisPocsag32StepOps,
                perf_inc::kTrellisPocsag32StepCurSz, perf_inc::kTrellisPocsag32StepNxtSz,
                perf_inc::kTrellisPocsag32StepDelta, perf_inc::kTrellisPocsag32BridgeSrc0,
                perf_inc::kTrellisPocsag32BridgeSrc1, poc_cut_offsets,
                corpus_poc32_k[it & 63u], poc_fwd, poc_surv, poc_bits_out, &poc_dis_out, nullptr, nullptr);
            sink += static_cast<uint32_t>(poc_dis_out);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(kPocBurst);
        if (ns < ns_k_poc32) { ns_k_poc32 = ns; }
    }

    const bobcat_golay_short_params_t p_m17 = make_params(BOBCAT_SHORT_M17);
    uint8_t m17_hard_rx[64][3]{};
    for (uint32_t j = 0u; j < 64u; ++j) {
        const uint32_t m12 = ((j * 73u + 19u) & 0xFFEu) | 1u;
        const uint8_t d2[2] = { static_cast<uint8_t>((m12 >> 4u) & 0xFFu), static_cast<uint8_t>((m12 & 0x0Fu) << 4u) };
        CHECK(bobcat_golay_short_encode(&ctx, &p_m17, { d2, 2u }, ws, { m17_hard_rx[j], 3u }) == BOBCAT_OK);
        const uint32_t b0 = (j * 5u) % 24u;
        const uint32_t b1 = (b0 + 7u) % 24u;
        const uint32_t b2 = (b0 + 15u) % 24u;
        m17_hard_rx[j][b0 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (b0 & 7u)));
        m17_hard_rx[j][b1 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (b1 & 7u)));
        m17_hard_rx[j][b2 >> 3u] ^= static_cast<uint8_t>(1u << (7u - (b2 & 7u)));
    }
    uint8_t a_out[8]{};
    bobcat_result_t a_rep{};
    for (uint32_t w = 0u; w < kHardBurst * 2u; ++w) {
        CHECK(bobcat_golay_short_decode(&ctx, &p_m17, { m17_hard_rx[w & 63u], 3u }, ws, { a_out, 2u }, &a_rep) == BOBCAT_OK);
        sink ^= a_out[0];
    }
    double ns_a_m17_hard = 1.0e18;
    for (uint32_t rep = 0u; rep < 11u; ++rep) {
        const auto t0 = std::chrono::steady_clock::now();
        for (uint32_t it = 0u; it < kHardBurst; ++it) {
            (void)bobcat_golay_short_decode(&ctx, &p_m17, { m17_hard_rx[it & 63u], 3u }, ws, { a_out, 2u }, &a_rep);
            sink += a_rep.corrected;
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(kHardBurst);
        if (ns < ns_a_m17_hard) { ns_a_m17_hard = ns; }
    }

    bobcat_verify_policy_t pol_a{};
    CHECK(bobcat_verify_policy_init(&pol_a, sizeof(pol_a)) == BOBCAT_OK);
    pol_a.tail_mode = BOBCAT_TAIL_CELL;
    pol_a.odds_bits = 10u;
    int16_t held_ref[48];
    for (int i = 0; i < 48; ++i) held_ref[i] = 2800;
    static const uint8_t kLegalDuids[7] = { 0, 3, 5, 7, 10, 12, 15 };

    auto bench_a_soft = [&](uint32_t prof, uint32_t raw_burst) -> double {
        const uint32_t burst = (raw_burst / kSoftScale > 8u) ? (raw_burst / kSoftScale) : 8u;
        bobcat::golay::ProfileGeometry g{};
        bobcat::golay::get_profile_geometry(prof, &g);
        const bobcat_golay_short_params_t pp = make_params(
            prof, BOBCAT_SHORT_ML, (prof == BOBCAT_SHORT_BT_HEC) ? 0x47u : 0u);
        bobcat_verify_policy_t pol_prof = pol_a;
        pol_prof.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
            bobcat::verify::make_golay_short_cell_tag(pp), &pol_prof);
        CHECK(pol_prof.calibration_id != 0u);
        int16_t llr_jobs[64][64]{};
        for (uint32_t j = 0u; j < 64u; ++j) {
            uint8_t din[8]{};
            if (prof == BOBCAT_SHORT_M17) {
                const uint32_t m12 = ((j * 97u + 1u) & 0xFFFu) | 1u;
                din[0] = static_cast<uint8_t>((m12 >> 4u) & 0xFFu);
                din[1] = static_cast<uint8_t>((m12 & 0x0Fu) << 4u);
            } else if (prof == BOBCAT_SHORT_POCSAG32 || prof == BOBCAT_SHORT_POCSAG31) {
                const uint32_t m21 = ((j * 13107u + 1u) & 0x1FFFFFu) | 1u;
                din[0] = static_cast<uint8_t>((m21 >> 13u) & 0xFFu);
                din[1] = static_cast<uint8_t>((m21 >> 5u) & 0xFFu);
                din[2] = static_cast<uint8_t>((m21 & 0x1Fu) << 3u);
            } else if (prof == BOBCAT_SHORT_BT15 || prof == BOBCAT_SHORT_BT_HEC) {
                const uint32_t m10 = ((j * 41u + 1u) & 0x3FFu) | 1u;
                din[0] = static_cast<uint8_t>((m10 >> 2u) & 0xFFu);
                din[1] = static_cast<uint8_t>((m10 & 3u) << 6u);
            } else if (prof == BOBCAT_SHORT_TC63) {
                for (uint32_t b = 0u; b < 7u; ++b) { din[b] = static_cast<uint8_t>((j * 29u + b * 17u) | 1u); }
            } else if (prof == BOBCAT_SHORT_DMR_QR16) {
                const uint32_t m7 = ((j * 11u + 1u) & 0x7Fu) | 1u;
                din[0] = static_cast<uint8_t>(m7 << 1u);
            } else if (prof == BOBCAT_SHORT_P25_NID) {
                const uint32_t nac12 = ((j * 53u + 1u) & 0xFFFu) | 1u;
                const uint8_t duid = kLegalDuids[j % 7u];
                din[0] = static_cast<uint8_t>((nac12 >> 4u) & 0xFFu);
                din[1] = static_cast<uint8_t>(((nac12 & 0x0Fu) << 4u) | duid);
            }
            uint8_t cw[8]{};
            CHECK(bobcat_golay_short_encode(&ctx, &pp, { din, g.data_bytes }, ws, { cw, g.obs_bytes }) == BOBCAT_OK);
            for (uint32_t b = 0u; b < g.obs_bits; ++b) {
                const uint32_t bit = (cw[b >> 3u] >> (7u - (b & 7u))) & 1u;
                llr_jobs[j][b] = (bit == 0u) ? int16_t{2400} : int16_t{-2400};
            }
            llr_jobs[j][j % g.obs_bits] = static_cast<int16_t>(-(llr_jobs[j][j % g.obs_bits] / 8));
        }

        for (uint32_t w = 0u; w < burst * 2u; ++w) {
            bobcat_rx_t rx = { &pol_prof, { llr_jobs[w & 63u], g.obs_bits, 16u, 0u }, { held_ref, 40u, 16u, 0u } };
            CHECK(bobcat_golay_short_decode_soft(&ctx, &pp, &rx, ws, { a_out, g.data_bytes }, &a_rep) == BOBCAT_OK);
            sink ^= a_out[0];
        }
        double best = 1.0e18;
        for (uint32_t rep = 0u; rep < 9u; ++rep) {
            const auto t0 = std::chrono::steady_clock::now();
            for (uint32_t it = 0u; it < burst; ++it) {
                bobcat_rx_t rx = { &pol_prof, { llr_jobs[it & 63u], g.obs_bits, 16u, 0u }, { held_ref, 40u, 16u, 0u } };
                (void)bobcat_golay_short_decode_soft(&ctx, &pp, &rx, ws, { a_out, g.data_bytes }, &a_rep);
                sink += a_rep.verify.accepted;
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(burst);
            if (ns < best) { best = ns; }
        }
        return best;
    };

    const double ns_a_m17_soft = bench_a_soft(BOBCAT_SHORT_M17, 1024u);
    const double ns_a_poc32    = bench_a_soft(BOBCAT_SHORT_POCSAG32, 512u);
    const double ns_a_bt15     = bench_a_soft(BOBCAT_SHORT_BT15, 1024u);
    const double ns_a_hec      = bench_a_soft(BOBCAT_SHORT_BT_HEC, 1024u);
    const double ns_a_tc63     = bench_a_soft(BOBCAT_SHORT_TC63, 1024u);
    const double ns_a_dmr16    = bench_a_soft(BOBCAT_SHORT_DMR_QR16, 1024u);
    const double ns_a_p25      = bench_a_soft(BOBCAT_SHORT_P25_NID, 64u);

    std::printf("M1-B Golay & Short-Code Perf Smoke (Active ISA: %s, sink=%llu)\n",
                bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)),
                static_cast<unsigned long long>(sink));
    std::printf("  [K] Turyn 8b (Best / AVX2 / Scalar): %.2f / %.2f / %.2f ns (targets <= 19.9 / <= 39.8 ns)\n",
                ns_auto, ns_avx2, ns_scal);
    std::printf("  [K] Reduced POCSAG32 ACS           : %.1f ns (target <= 200.0 ns)\n", ns_k_poc32);
    std::printf("  [A] Hard M17                       : %.1f ns (target <= 80.0 ns)\n", ns_a_m17_hard);
    std::printf("  [A] Verified M17 ML (TAIL_CELL)    : %.1f ns (target <= 1000.0 ns)\n", ns_a_m17_soft);
    std::printf("  [A] Verified POCSAG32 (TAIL_CELL)  : %.1f ns (target <= 3000.0 ns)\n", ns_a_poc32);
    std::printf("  [A] Verified BT15 / BT_HEC         : %.1f / %.1f ns (targets <= 5000.0 ns)\n", ns_a_bt15, ns_a_hec);
    std::printf("  [A] Verified TC63 / DMR_QR16       : %.1f / %.1f ns (targets <= 5000.0 ns)\n", ns_a_tc63, ns_a_dmr16);
    std::printf("  [A] Verified P25_NID (TAIL_CELL)   : %.1f ns (target <= 250000.0 ns)\n", ns_a_p25);

#if !defined(BOBCAT_UNDER_SANITIZER) && (defined(__x86_64__) || defined(_M_X64))
    const bool strict_zen5 = (std::getenv("BOBCAT_ENFORCE_PERF") != nullptr);
    const double slack = strict_zen5 ? 1.0 : 2.0;
    if (bobcat::is_isa_supported(BOBCAT_ISA_AVX512)) {
        CHECK(ns_auto <= 19.9 * slack);
        CHECK(ns_k_poc32 <= 200.0 * slack);
        CHECK(ns_a_m17_hard <= 80.0 * slack);
        CHECK(ns_a_m17_soft <= 1000.0 * slack);
        CHECK(ns_a_poc32 <= 3000.0 * slack);
        CHECK(ns_a_bt15 <= 5000.0 * slack);
        CHECK(ns_a_hec <= 5000.0 * slack);
        CHECK(ns_a_tc63 <= 5000.0 * slack);
        CHECK(ns_a_dmr16 <= 5000.0 * slack);
        CHECK(ns_a_p25 <= 250000.0 * slack);
    }
    if (ns_avx2 > 0.0) {
        CHECK(ns_avx2 <= 39.8 * slack);
    }
#endif
    return 0;
}
