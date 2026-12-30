/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — M3-A LDPC_HF >= 3,000,000 Independent H0 Null-Noise Certification (0 False Accepts)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "verify/cell_registry.hpp"
#include "ldpc/internal.hpp"
#include "../verify/prng_sha256.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                      \
        }                                                                      \
    } while (0)

namespace {

using namespace bobcat::ldpc;
using bobcat::test_util::SplitMix64;

static constexpr uint32_t kNumThreads      = 32u;
static constexpr uint32_t kTrialsPerThread = 94000u;
static constexpr uint64_t kTotalTrials     = static_cast<uint64_t>(kNumThreads) * kTrialsPerThread; // 3,008,000

struct GaussQ8Lut {
    int16_t signed_q8[65536];

    void init(double sigma_llr_q8) noexcept {
        const double scale = sigma_llr_q8 * std::sqrt(2.0);
        for (uint32_t u = 0u; u < 32768u; ++u) {
            const long double target = (static_cast<long double>(u) + 0.5L) / 32768.0L;
            long double lo = 0.0L;
            long double hi = 10.0L * static_cast<long double>(sigma_llr_q8);
            for (int it = 0; it < 52; ++it) {
                const long double mid = 0.5L * (lo + hi);
                if (std::erfl(mid / static_cast<long double>(scale)) < target) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            double v = std::nearbyint(static_cast<double>(0.5L * (lo + hi)));
            if (v > 32767.0) v = 32767.0;
            const int16_t mag = static_cast<int16_t>(v);
            signed_q8[u]          = mag;
            signed_q8[32768u + u] = static_cast<int16_t>(-mag);
        }
    }
};

struct NullProfileCfg {
    uint32_t graph_id;
    uint32_t iterations;
    uint32_t order;
    uint32_t fold_crc;
    uint32_t n_wire;
    uint32_t u_bytes;
    bool     need_ref;
};

} // namespace

int main() {
    std::printf("[test_ldpc_noise] Initializing Gaussian H0 LLR table & launching %llu independent null trials (%u threads)...\n",
                static_cast<unsigned long long>(kTotalTrials), kNumThreads);

    static GaussQ8Lut glut;
    // Calibrated H0 zero-mean Gaussian LLR distribution: under BPSK LLR = (2/sigma^2 / ln 2)*Y,
    // when Y ~ N(0, sigma^2), Var(LLR_bits) = (2 / ln 2) * E[|LLR_bits|]; at sigma = 1.0 (Es/N0 = -3 dB),
    // LLR_bits = (2 / ln 2) * Y ~ N(0, (2 / ln 2)^2), so sigma_q8 = (2.0 / ln(2)) * 256 = 738.66!
    // Note under MODEL_SIGN, independent equiprobable signs P(sign) = 1/2 hold for ANY symmetric 0-mean law!
    glut.init((2.0 / std::log(2.0)) * 256.0);

    bobcat_context_t shared_ctx{};
    CHECK(bobcat_context_init(&shared_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    const NullProfileCfg cfgs[9] = {
        { BOBCAT_LDPC_FT8,       12u, 2u, 0u, 174u, 10u, true  },
        { BOBCAT_LDPC_FT8,       12u, 2u, 1u, 174u, 10u, true  },
        { BOBCAT_LDPC_MSK80,     12u, 2u, 0u, 128u,  9u, true  },
        { BOBCAT_LDPC_MSK90,     12u, 2u, 0u, 128u, 10u, true  },
        { BOBCAT_LDPC_FST101,    12u, 2u, 0u, 240u, 10u, true  },
        { BOBCAT_LDPC_TC128,     12u, 2u, 0u, 128u,  8u, false },
        { BOBCAT_LDPC_HRA112,    12u, 2u, 0u, 224u, 14u, false },
        { BOBCAT_LDPC_DATAC0,    12u, 2u, 0u, 256u, 14u, true  },
        { BOBCAT_LDPC_DATAC13,   16u, 0u, 0u, 384u, 14u, true  },
    };

    std::atomic<uint64_t> completed{0ULL};
    std::atomic<uint64_t> done_cell[9][3]{};
    std::atomic<uint64_t> false_accepts{0ULL};
    std::atomic<uint64_t> mutations{0ULL};

    std::vector<std::thread> threads;
    threads.reserve(kNumThreads);

    for (uint32_t tid = 0u; tid < kNumThreads; ++tid) {
        threads.emplace_back([&, tid]() {
            std::vector<uint8_t> raw_ws(kLdpcWorkspaceBytes + 64u);
            const uintptr_t addr = (reinterpret_cast<uintptr_t>(raw_ws.data()) + 63u) & ~uintptr_t{63u};
            uint8_t *ws = reinterpret_cast<uint8_t *>(addr);

            bobcat_verify_policy_t pol_analytic{};
            CHECK(bobcat_verify_policy_init(&pol_analytic) == BOBCAT_OK);
            pol_analytic.tail_mode      = BOBCAT_TAIL_ANALYTIC;
            pol_analytic.calibration_id = 0u;
            pol_analytic.fa_bits        = 20u;
            pol_analytic.odds_bits      = 8u;
            pol_analytic.looks          = 2u;

            bobcat_verify_policy_t pol_cells[9]{};
            bobcat_verify_policy_t pol_refs[9]{};
            for (uint32_t ci = 0u; ci < 9u; ++ci) {
                const bobcat::verify::DecoderCellSpec ltag = bobcat::verify::make_ldpc_hf_cell_tag(
                    cfgs[ci].graph_id, cfgs[ci].iterations, cfgs[ci].order, cfgs[ci].fold_crc);
                pol_cells[ci] = pol_analytic;
                pol_cells[ci].tail_mode = BOBCAT_TAIL_CELL;
                pol_cells[ci].calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(ltag, &pol_cells[ci]);
                CHECK(pol_cells[ci].calibration_id != 0u);
                pol_refs[ci] = pol_cells[ci];
                pol_refs[ci].model = BOBCAT_MODEL_REFERENCE;
                pol_refs[ci].calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(ltag, &pol_refs[ci]);
                CHECK(pol_refs[ci].calibration_id != 0u);
            }

            SplitMix64 rng(0x48304C4450430000ULL ^ (static_cast<uint64_t>(tid + 1u) * 0x9e3779b97f4a7c15ULL));

            int16_t llrs[384];
            int16_t ref_llrs[32];
            uint8_t out_buf[16];
            uint8_t exp_out[16];
            bobcat_soft_result_t rep_buf;
            bobcat_soft_result_t exp_rep;
            std::memset(out_buf, 0xA7, sizeof(out_buf));
            std::memset(exp_out, 0xA7, sizeof(exp_out));
            std::memset(&rep_buf, 0x5C, sizeof(rep_buf));
            std::memset(&exp_rep, 0x5C, sizeof(exp_rep));

            uint64_t l_done[9][3]{};
            for (uint32_t tr = 0u; tr < kTrialsPerThread; ++tr) {
                const NullProfileCfg &c = cfgs[(tid + tr) % 9u];

                uint32_t idx = 0u;
                while (idx + 4u <= c.n_wire) {
                    const uint64_t r64 = rng.next();
                    llrs[idx + 0u] = glut.signed_q8[(r64 >>  0u) & 0xFFFFULL];
                    llrs[idx + 1u] = glut.signed_q8[(r64 >> 16u) & 0xFFFFULL];
                    llrs[idx + 2u] = glut.signed_q8[(r64 >> 32u) & 0xFFFFULL];
                    llrs[idx + 3u] = glut.signed_q8[(r64 >> 48u) & 0xFFFFULL];
                    idx += 4u;
                }
                if (idx < c.n_wire) {
                    uint64_t r64 = rng.next();
                    for (; idx < c.n_wire; ++idx) {
                        llrs[idx] = glut.signed_q8[r64 & 0xFFFFULL];
                        r64 >>= 16u;
                    }
                }

                const uint32_t cfg_idx = (tid + tr) % 9u;
                const uint32_t pol_sel = tr % 3u;
                const bobcat_verify_policy_t *use_pol =
                    (pol_sel == 0u) ? &pol_cells[cfg_idx] : ((pol_sel == 1u) ? &pol_analytic : &pol_refs[cfg_idx]);

                const bool gen_ref = c.need_ref || (pol_sel == 2u);
                if (gen_ref) {
                    for (uint32_t r = 0u; r < 32u; r += 4u) {
                        const uint64_t r64 = rng.next();
                        ref_llrs[r + 0u] = glut.signed_q8[(r64 >>  0u) & 0xFFFFULL];
                        ref_llrs[r + 1u] = glut.signed_q8[(r64 >> 16u) & 0xFFFFULL];
                        ref_llrs[r + 2u] = glut.signed_q8[(r64 >> 32u) & 0xFFFFULL];
                        ref_llrs[r + 3u] = glut.signed_q8[(r64 >> 48u) & 0xFFFFULL];
                    }
                }

                bobcat_ldpc_hf_params_t p{};
                p.graph        = c.graph_id;
                p.iterations   = c.iterations;
                p.order        = c.order;
                p.fold_crc     = c.fold_crc;

                bobcat_rx_t rx = {
                    use_pol,
                    { llrs, c.n_wire, 16u },
                    gen_ref ? bobcat_llr_t{ ref_llrs, 32u, 16u }
                            : bobcat_llr_t{ nullptr, 0u, 0u }
                };

                const bobcat_status_t st = bobcat_ldpc_hf_decode(
                    &shared_ctx, &p, &rx, { ws, kLdpcWorkspaceBytes }, { out_buf, c.u_bytes }, &rep_buf);

                ++l_done[cfg_idx][pol_sel];
                if (st == BOBCAT_OK) {
                    false_accepts.fetch_add(1ULL, std::memory_order_relaxed);
                    std::memset(out_buf, 0xA7, sizeof(out_buf));
                    std::memset(&rep_buf, 0x5C, sizeof(rep_buf));
                } else {
                    if ((st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) ||
                        std::memcmp(out_buf, exp_out, sizeof(out_buf)) != 0 ||
                        std::memcmp(&rep_buf, &exp_rep, sizeof(rep_buf)) != 0) {
                        mutations.fetch_add(1ULL, std::memory_order_relaxed);
                        std::memset(out_buf, 0xA7, sizeof(out_buf));
                        std::memset(&rep_buf, 0x5C, sizeof(rep_buf));
                    }
                }
            }
            uint64_t l_total = 0ULL;
            for (uint32_t ci = 0u; ci < 9u; ++ci) {
                for (uint32_t pi = 0u; pi < 3u; ++pi) {
                    done_cell[ci][pi].fetch_add(l_done[ci][pi], std::memory_order_relaxed);
                    l_total += l_done[ci][pi];
                }
            }
            completed.fetch_add(l_total, std::memory_order_relaxed);
        });
    }

    for (auto &t : threads) {
        t.join();
    }

    uint64_t exp_cell[9][3]{};
    for (uint32_t tid = 0u; tid < kNumThreads; ++tid) {
        for (uint32_t tr = 0u; tr < kTrialsPerThread; ++tr) {
            ++exp_cell[(tid + tr) % 9u][tr % 3u];
        }
    }
    uint64_t sum_cells = 0ULL;
    for (uint32_t ci = 0u; ci < 9u; ++ci) {
        for (uint32_t pi = 0u; pi < 3u; ++pi) {
            const uint64_t got = done_cell[ci][pi].load();
            CHECK(exp_cell[ci][pi] > 0ULL);
            CHECK(got == exp_cell[ci][pi]);
            sum_cells += got;
        }
    }
    CHECK(sum_cells == kTotalTrials);

    const uint64_t fa  = false_accepts.load();
    const uint64_t mut = mutations.load();
    std::printf("[test_ldpc_noise] Completed %llu H0 null trials across 27 (graph x policy) cells: false_accepts = %llu, mutations = %llu\n",
                static_cast<unsigned long long>(kTotalTrials),
                static_cast<unsigned long long>(fa),
                static_cast<unsigned long long>(mut));
    CHECK(completed.load() == kTotalTrials);
    CHECK(fa == 0ULL);
    CHECK(mut == 0ULL);
    std::printf("[test_ldpc_noise] PASS\n");
    return 0;
}
