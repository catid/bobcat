/*
 * Bobcat (BOBCAT_1.0) — M3-A LDPC_HF Single-Core Latency Smoke Suite (Section 5.2 [K] & [A] Ceilings)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "ldpc/internal.hpp"
#include "ldpc/kernels.hpp"
#include "../verify/prng_sha256.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#if defined(__linux__)
#include <sched.h>
#elif defined(__APPLE__)
#include <pthread.h>
#endif
#include <vector>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::fflush(stdout); std::abort();                                                      \
        }                                                                      \
    } while (0)

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define BOBCAT_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
#define BOBCAT_SANITIZER_ACTIVE 1
#endif
#endif

namespace {

using namespace bobcat::ldpc;
using bobcat::test_util::SplitMix64;

static void pin_to_single_core() noexcept {
#if defined(__linux__)
    cpu_set_t cur;
    CPU_ZERO(&cur);
    if (::sched_getaffinity(0, sizeof(cur), &cur) != 0) {
        return;
    }
    int allowed_cnt = 0;
    int first_c = -1;
    for (int c = 0; c < CPU_SETSIZE; ++c) {
        if (CPU_ISSET(c, &cur)) {
            if (first_c < 0) first_c = c;
            ++allowed_cnt;
        }
    }
    if (first_c < 0) return;
    int best_c = first_c;
    if (allowed_cnt > 1) {
        auto read_busy = [](uint64_t busy_out[256], int &ncpu) {
            ncpu = 0;
            FILE *f = std::fopen("/proc/stat", "r");
            if (!f) return;
            char line[256];
            while (std::fgets(line, sizeof(line), f)) {
                int id = -1;
                unsigned long long u=0, n=0, sy=0, idl=0, io=0, irq=0, sirq=0;
                if (std::sscanf(line, "cpu%d %llu %llu %llu %llu %llu %llu %llu",
                                &id, &u, &n, &sy, &idl, &io, &irq, &sirq) >= 4 &&
                    id >= 0 && id < 256) {
                    busy_out[id] = u + n + sy + irq + sirq;
                    if (id + 1 > ncpu) ncpu = id + 1;
                }
            }
            std::fclose(f);
        };
        uint64_t b0[256] = {}, b1[256] = {};
        int n0 = 0, n1 = 0;
        read_busy(b0, n0);
        struct timespec req{0, 15000000L};
        ::nanosleep(&req, nullptr);
        read_busy(b1, n1);
        const int half = (n1 >= 2) ? (n1 / 2) : 1;
        uint64_t best_score = ~uint64_t{0};
        for (int c = 0; c < n1 && c < CPU_SETSIZE; ++c) {
            if (!CPU_ISSET(c, &cur)) continue;
            const int sib = (c + half) % n1;
            const uint64_t dc = (b1[c] >= b0[c]) ? (b1[c] - b0[c]) : 0ULL;
            const uint64_t ds = (b1[sib] >= b0[sib]) ? (b1[sib] - b0[sib]) : 0ULL;
            const uint64_t score = dc * 4ULL + ds * 2ULL;
            if (score < best_score) {
                best_score = score;
                best_c = c;
                if (score == 0ULL) break;
            }
        }
    }
    cpu_set_t mask;
    CPU_ZERO(&mask);
    CPU_SET(best_c, &mask);
    (void)::sched_setaffinity(0, sizeof(mask), &mask);
#elif defined(__APPLE__)
    // A scheduling preference only. Darwin offers no Linux-style core pin.
    (void)pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
}

static uint64_t now_ns() noexcept {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

static double measure_k_ft8_bp25_us(uint32_t active_isa) {
    const LdpcKernelTable *kt = resolve_ldpc_kernel_table(active_isa);
    ParentGraphInfo pg{};
    CHECK(kt != nullptr && get_parent_graph(1u, &pg));

    alignas(64) int16_t llrs[174];
    alignas(64) int16_t var_tot[174];
    alignas(64) uint64_t chan_hard[3];
    alignas(64) uint16_t chan_abs[174];
    alignas(64) int8_t edge_msg[538];
    alignas(64) int16_t row_scratch[64];

    SplitMix64 rng(0xF78B925ULL);
    for (uint32_t i = 0u; i < 174u; ++i) {
        llrs[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 401ULL) - 200);
    }

    auto run_once = [&]() {
        std::memset(edge_msg, 0, sizeof(edge_msg));
        kt->init_var_totals_q8(llrs, 174u, 91u, 91u, 174u, var_tot, chan_hard, chan_abs);
        for (uint32_t sw = 0u; sw < 25u; ++sw) {
            kt->bp_layered_sweep(pg.m, pg.row_offsets, pg.check_cols, pg.scale_num, var_tot, edge_msg, row_scratch);
        }
    };

#if defined(__APPLE__)
    // Allow the scheduler to ramp up before the first warm measurement.
    // The 32-call warmup can finish in less than one millisecond.
    const uint64_t warm_start = now_ns();
    do {
        for (int w = 0; w < 32; ++w) run_once();
    } while (now_ns() - warm_start < 20000000u);
#else
    for (int w = 0; w < 32; ++w) run_once();
#endif

    std::vector<double> samples;
    for (int r = 0; r < 15; ++r) {
        const uint64_t t0 = now_ns();
        for (int it = 0; it < 64; ++it) run_once();
        const uint64_t t1 = now_ns();
        samples.push_back(static_cast<double>(t1 - t0) / (1000.0 * 64.0));
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2u];
}

static double measure_k_ft8_osd2_us(uint32_t active_isa) {
    const LdpcKernelTable *kt = resolve_ldpc_kernel_table(active_isa);
    ParentGraphInfo pg{};
    CHECK(kt != nullptr && get_parent_graph(1u, &pg));

    alignas(64) uint64_t rows_4w[91u * 4u];
    uint16_t col_order[174];
    uint16_t piv_cols[91];
    uint16_t nonpiv_cols[174];
    for (uint32_t c = 0u; c < 174u; ++c) col_order[c] = static_cast<uint16_t>(c);

    alignas(64) uint8_t lut_lo[32u * 16u]  = {};
    alignas(64) uint8_t lut_mid[32u * 16u] = {};
    alignas(64) uint8_t lut_top[32u * 16u] = {};
    alignas(64) uint64_t batch_words[2u * 16u] = {};
    alignas(64) uint32_t batch_piv[16] = {};
    alignas(64) uint8_t xpose[128] = {};
    alignas(64) uint32_t out_dis[16] = {};

    // Full FT8 order-2 = 1 + 91 + C(91, 2) = 4187 proposals = 262 batches of 16
    uint32_t sink = 0u;
    auto run_once = [&]() {
        std::memset(rows_4w, 0, sizeof(rows_4w));
        for (uint32_t r = 0u; r < 91u; ++r) {
            rows_4w[4u * r + 0u] = pg.dense_gen_rows[3u * r + 0u];
            rows_4w[4u * r + 1u] = pg.dense_gen_rows[3u * r + 1u];
            rows_4w[4u * r + 2u] = pg.dense_gen_rows[3u * r + 2u];
        }
        CHECK(kt->gauss_jordan_rref_256(91u, 174u, col_order, rows_4w, piv_cols, nonpiv_cols) == 91u);
        for (uint32_t b = 0u; b < 262u; ++b) {
            kt->tep_score_batch16(batch_words, 2u, lut_lo, lut_mid, lut_top, batch_piv, xpose, out_dis);
            sink ^= out_dis[0];
        }
    };

    for (int w = 0; w < 16; ++w) run_once();

    std::vector<double> samples;
    for (int r = 0; r < 15; ++r) {
        const uint64_t t0 = now_ns();
        for (int it = 0; it < 32; ++it) run_once();
        const uint64_t t1 = now_ns();
        samples.push_back(static_cast<double>(t1 - t0) / (1000.0 * 32.0));
    }
    if (sink == 0xFFFFFFFFu) std::printf("sink\n");
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2u];
}

static double measure_api_decode_us(
    const bobcat_context_t *ctx,
    uint32_t graph_id,
    uint32_t order,
    bool force_osd_rescue,
    uint8_t *ws) {
    const LdpcProfileSpec *spec = get_profile_spec(graph_id);
    CHECK(spec != nullptr);
    const size_t u_bytes = (spec->u_bits + 7u) >> 3u;
    const size_t n_bytes = (spec->n_wire + 7u) >> 3u;

    std::vector<uint8_t> msg(u_bytes, 0u);
    for (size_t j = 0u; j < u_bytes; ++j) msg[j] = static_cast<uint8_t>((j * 37u + 13u) & 0xFFu);
    if ((spec->u_bits & 7u) != 0u) {
        msg.back() &= static_cast<uint8_t>(0xFFu << (8u - (spec->u_bits & 7u)));
    }

    bobcat_ldpc_hf_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version  = BOBCAT_ABI_VERSION;
    p.graph        = graph_id;
    p.iterations   = 25u;
    p.order        = order;

    std::vector<uint8_t> cw(n_bytes, 0u);
    CHECK(bobcat_ldpc_hf_encode(ctx, &p, { msg.data(), u_bytes }, { ws, kLdpcWorkspaceBytes }, { cw.data(), n_bytes }) == BOBCAT_OK);

    auto build_llrs = [&](std::vector<int16_t> &out_llrs, uint32_t flips) {
        out_llrs.resize(spec->n_wire);
        const int base_mag = force_osd_rescue ? 260 : 860;
        for (uint32_t i = 0u; i < spec->n_wire; ++i) {
            const uint32_t b = get_bit_msb(cw.data(), i);
            const int16_t mag = static_cast<int16_t>(base_mag + static_cast<int>((i * 29u + 7u) % 97u));
            out_llrs[i] = (b != 0u) ? static_cast<int16_t>(-mag) : mag;
        }
        if (force_osd_rescue) {
            for (uint32_t f = 0u; f < flips; ++f) {
                const uint32_t pos = (f * 7u + 3u) % spec->n_wire;
                const uint32_t b = get_bit_msb(cw.data(), pos);
                const int16_t wmag = static_cast<int16_t>(85 + static_cast<int>((f * 19u + 3u) % 41u));
                out_llrs[pos] = (b != 0u) ? wmag : static_cast<int16_t>(-wmag);
            }
        } else {
            for (uint32_t f = 0u; f < 3u; ++f) {
                const uint32_t pos = (f * 29u + 7u) % spec->n_wire;
                const uint32_t b = get_bit_msb(cw.data(), pos);
                out_llrs[pos] = (b != 0u) ? int16_t{110} : int16_t{-110};
            }
        }
    };

    std::vector<int16_t> llrs;
    build_llrs(llrs, 0u);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode      = BOBCAT_TAIL_CELL;
    pol.looks          = (order >= 1u) ? 2u : 1u;
    pol.odds_bits      = 4u;
    pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_ldpc_hf_cell_tag(p), &pol);
    CHECK(pol.calibration_id != 0u);

    int16_t ref_good[64];
    for (int i = 0; i < 64; ++i) ref_good[i] = 1024;

    bobcat_rx_t rx = {
        &pol,
        { llrs.data(), spec->n_wire, 16u, 0u },
        (spec->require_sync != 0u)
            ? bobcat_llr_t{ ref_good, 64u, 16u, 0u }
            : bobcat_llr_t{ nullptr, 0u, 0u, 0u }
    };

    std::vector<uint8_t> dec(u_bytes, 0u);
    bobcat_result_t rep{};

    if (force_osd_rescue) {
        bobcat_ldpc_hf_params_t p_bp = p;
        p_bp.order = 0u;
        bobcat_verify_policy_t pol_bp = pol;
        pol_bp.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_bp.calibration_id = 0u;
        bobcat_rx_t rx_bp = rx;
        rx_bp.policy = &pol_bp;
        uint32_t chosen_flips = spec->n_wire / 12u + 4u;
        for (uint32_t fl = chosen_flips; fl <= spec->n_wire / 2u; fl += 2u) {
            build_llrs(llrs, fl);
            rx_bp.data.data = llrs.data();
            bobcat_result_t rep_bp{};
            const bobcat_status_t st_bp = bobcat_ldpc_hf_decode(
                ctx, &p_bp, &rx_bp, { ws, kLdpcWorkspaceBytes }, { dec.data(), u_bytes }, &rep_bp);
            if (st_bp != BOBCAT_OK) {
                chosen_flips = fl;
                break;
            }
        }
        build_llrs(llrs, chosen_flips);
        rx.data.data = llrs.data();
    }

    for (int w = 0; w < 8; ++w) {
        (void)bobcat_ldpc_hf_decode(ctx, &p, &rx, { ws, kLdpcWorkspaceBytes }, { dec.data(), u_bytes }, &rep);
    }

    const int reps = (spec->n_wire >= 2048u) ? 8 : 24;
    std::vector<double> samples;
    for (int r = 0; r < 11; ++r) {
        const uint64_t t0 = now_ns();
        for (int it = 0; it < reps; ++it) {
            (void)bobcat_ldpc_hf_decode(ctx, &p, &rx, { ws, kLdpcWorkspaceBytes }, { dec.data(), u_bytes }, &rep);
        }
        const uint64_t t1 = now_ns();
        samples.push_back(static_cast<double>(t1 - t0) / (1000.0 * static_cast<double>(reps)));
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2u];
}

} // namespace

int main() {
    pin_to_single_core();

    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    alignas(64) static uint8_t ws[kLdpcWorkspaceBytes];

    std::printf("[test_ldpc_perf_smoke] Active ISA: %s\n", bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)));

    const double k_bp25 = measure_k_ft8_bp25_us(ctx.active_isa);
    const double k_osd2 = measure_k_ft8_osd2_us(ctx.active_isa);
    std::printf("  [K] FT8 BP 25 sweeps     : %7.2f us (ceiling <=  12.60 us)\n", k_bp25);
    std::printf("  [K] FT8 full order 2     : %7.2f us (ceiling <= 107.50 us)\n", k_osd2);

    struct ApiPerfCell {
        const char *label;
        uint32_t graph_id;
        uint32_t order;
        bool force_osd;
        double ceiling_us;
    };

    const ApiPerfCell cells[] = {
        { "FT8 BP (order 0)",           BOBCAT_LDPC_FT8,         0u, false,   16.0 },
        { "FT8 rescue order 2",         BOBCAT_LDPC_FT8,         2u, true,   130.0 },
        { "FT8 pruned order 3",         BOBCAT_LDPC_FT8,         3u, true,   260.0 },
        { "MSK80 rescue order 2",       BOBCAT_LDPC_MSK80,       2u, true,    40.0 },
        { "MSK90 rescue order 2",       BOBCAT_LDPC_MSK90,       2u, true,    40.0 },
        { "FST101 rescue order 2",      BOBCAT_LDPC_FST101,      2u, true,    65.0 },
        { "FST74 rescue order 2",       BOBCAT_LDPC_FST74,       2u, true,    65.0 },
        { "TC128 full order 3",         BOBCAT_LDPC_TC128,       3u, true,   135.0 },
        { "TC256 rescue order 2",       BOBCAT_LDPC_TC256,       2u, true,    65.0 },
        { "TC512 BP",                   BOBCAT_LDPC_TC512,       0u, false,   95.0 },
        { "HRA56 (9) rescue order 2",   BOBCAT_LDPC_HRA56,       2u, true,    75.0 },
        { "HRA112 (10) rescue order 2", BOBCAT_LDPC_HRA112,      2u, true,    75.0 },
        { "C2_128_256 (11) order 2",    BOBCAT_LDPC_C2_128_256,  2u, true,    75.0 },
        { "C2_256_512 (12) BP",         BOBCAT_LDPC_C2_256_512,  0u, false,  110.0 },
        { "HRAB396 (13) BP",            BOBCAT_LDPC_HRAB396,     0u, false,  110.0 },
        { "H2064_516 (14) BP",          BOBCAT_LDPC_H2064_516,   0u, false,  420.0 },
        { "C2_1024_2048 (15) BP",       BOBCAT_LDPC_C2_1024_2048,0u, false,  520.0 },
        { "C2_4096_8192 (16) BP",       BOBCAT_LDPC_C2_4096_8192,0u, false, 1450.0 },
        { "DATAC0 (17) rescue order 2", BOBCAT_LDPC_DATAC0,      2u, true,    80.0 },
        { "DATAC1 (18) BP",             BOBCAT_LDPC_DATAC1,      0u, false, 1450.0 },
        { "DATAC3 (19) BP",             BOBCAT_LDPC_DATAC3,      0u, false,  520.0 },
        { "DATAC4 (20) BP",             BOBCAT_LDPC_DATAC4,      0u, false,  520.0 },
        { "DATAC13 (21) BP",            BOBCAT_LDPC_DATAC13,     0u, false,  115.0 },
        { "C2_2020 (22) BP",            BOBCAT_LDPC_C2_2020,     0u, false,  115.0 },
    };

#if !defined(BOBCAT_SANITIZER_ACTIVE) && defined(__OPTIMIZE__)
    const bool enforce_perf = true;
    const bool strict_1x    = (std::getenv("BOBCAT_ENFORCE_PERF") != nullptr);
    const double slack      = strict_1x ? 1.0 : 1.5;
#else
    const bool enforce_perf = false;
    const double slack      = 1.0;
#endif

    if (enforce_perf) {
        CHECK(k_bp25 <= 12.60 * slack);
        CHECK(k_osd2 <= 107.50 * slack);
    }

    for (const ApiPerfCell &c : cells) {
        const double us = measure_api_decode_us(&ctx, c.graph_id, c.order, c.force_osd, ws);
        std::printf("  [A] %-27s : %7.2f us (ceiling <= %7.2f us)\n", c.label, us, c.ceiling_us);
        if (enforce_perf) {
            CHECK(us <= c.ceiling_us * slack);
        }
    }

    std::printf("[test_ldpc_perf_smoke] PASS\n");
    return 0;
}
