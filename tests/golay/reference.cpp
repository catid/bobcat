/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Independent brute-force oracles, 9.52M M17 BDD, 2.1M POCSAG32 & K/A timing
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "golay/internal.hpp"
#include "golay/kernels.hpp"
#include "verify/internal.hpp"
#include "../verify/prng_sha256.hpp"

#include <atomic>
#include <chrono>
#if defined(__linux__)
#include <sched.h>
#include <time.h>
#endif
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define BOBCAT_UNDER_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
#define BOBCAT_UNDER_SANITIZER 1
#endif
#endif

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace ref_inc {
#include "generated/short_codes.inc"
} // namespace ref_inc

namespace {

static uint64_t raw_rem_poly(uint64_t val, uint64_t g, uint32_t deg_g, uint32_t max_bit) noexcept {
    for (int b = static_cast<int>(max_bit); b >= static_cast<int>(deg_g); --b) {
        if (((val >> static_cast<uint32_t>(b)) & 1ULL) != 0ULL) {
            val ^= (g << static_cast<uint32_t>(b - static_cast<int>(deg_g)));
        }
    }
    return val & ((uint64_t{1} << deg_g) - 1ULL);
}

static uint64_t raw_cyc(uint64_t m, uint64_t g, uint32_t deg_g, uint32_t k_bits) noexcept {
    const uint64_t sh = m << deg_g;
    return sh ^ raw_rem_poly(sh, g, deg_g, k_bits + deg_g - 1u);
}

static uint32_t raw_popcnt64(uint64_t x) noexcept {
    uint32_t c = 0u;
    while (x != 0ULL) {
        x &= (x - 1ULL);
        ++c;
    }
    return c;
}

static uint64_t raw_ext(uint64_t x) noexcept {
    return (x << 1u) | static_cast<uint64_t>(raw_popcnt64(x) & 1u);
}

static uint8_t raw_bt_hec(uint8_t uap, uint32_t m10) noexcept {
    uint8_t reg = uap;
    for (uint32_t i = 0u; i < 10u; ++i) {
        const uint8_t b = static_cast<uint8_t>((m10 >> (9u - i)) & 1u);
        const uint8_t fb = static_cast<uint8_t>((b ^ ((reg >> 7u) & 1u)) & 1u);
        reg = static_cast<uint8_t>(((reg << 1u) & 0xFFu) ^ (fb != 0u ? 0xA7u : 0u));
    }
    return reg;
}

static bobcat_golay_short_params_t make_params(
    uint32_t profile, uint32_t alg = BOBCAT_SHORT_ML, uint32_t uap = 0u) noexcept {
    bobcat_golay_short_params_t p{};
    p.profile = profile;
    p.algorithm = alg;
    p.uap = uap;
    return p;
}

} // namespace


int main() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    const bobcat::golay::GolayKernelTable *tbl = bobcat::golay::select_golay_kernels(ctx.active_isa);
    CHECK(tbl != nullptr);

    std::vector<uint8_t> ws_vec(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
    uint8_t *ws64 = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});
    const bobcat_rw_t ws = { ws64, bobcat::golay::kGolayShortWorkspaceBytes };

    // 1. Exhaustive M17 (4,096 codewords) polynomial & weight-spectrum check
    std::vector<uint32_t> m17_oracle(4096u);
    uint32_t spec_cnt[25]{};
    static const uint16_t kExpLow12[12] = {
        0x8eb, 0x93e, 0xa97, 0xdc6, 0x367, 0x6cd, 0xd99, 0x3da, 0x7b4, 0xf68, 0x63b, 0xc75
    };
    const bobcat_golay_short_params_t p_m17 = make_params(BOBCAT_SHORT_M17);

    for (uint32_t m = 0u; m < 4096u; ++m) {
        const uint32_t exp_cw = static_cast<uint32_t>(raw_ext(raw_cyc(m, 0xC75ULL, 11u, 12u)));
        m17_oracle[m] = exp_cw;
        ++spec_cnt[raw_popcnt64(exp_cw)];

        uint8_t d2[2] = {
            static_cast<uint8_t>((m >> 4u) & 0xFFu),
            static_cast<uint8_t>((m & 0x0Fu) << 4u)
        };
        uint8_t cw3[3]{};
        CHECK(bobcat_golay_short_encode(&ctx, &p_m17, { d2, 2u }, ws, { cw3, 3u }) == BOBCAT_OK);
        const uint32_t got_cw =
            (static_cast<uint32_t>(cw3[0]) << 16u) |
            (static_cast<uint32_t>(cw3[1]) << 8u) |
            static_cast<uint32_t>(cw3[2]);
        CHECK(got_cw == exp_cw);
    }
    CHECK(m17_oracle[1] == 0x0018ebu);
    for (uint32_t j = 0u; j < 12u; ++j) {
        CHECK((m17_oracle[1u << j] & 0xFFFu) == kExpLow12[j]);
    }
    CHECK(spec_cnt[0] == 1u && spec_cnt[8] == 759u && spec_cnt[12] == 2576u &&
          spec_cnt[16] == 759u && spec_cnt[24] == 1u);

    // 2. Exhaustive 9,523,200 M17 message x error pairs (weights 0..3) + all 10,626 weight-4 errors
    std::vector<uint32_t> err_le3;
    err_le3.reserve(2325u);
    err_le3.push_back(0u);
    for (uint32_t i = 0u; i < 24u; ++i) {
        err_le3.push_back(1u << i);
        for (uint32_t j = i + 1u; j < 24u; ++j) {
            err_le3.push_back((1u << i) | (1u << j));
            for (uint32_t k = j + 1u; k < 24u; ++k) {
                err_le3.push_back((1u << i) | (1u << j) | (1u << k));
            }
        }
    }
    CHECK(err_le3.size() == 2325u);

    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned nth = (hw == 0u) ? 8u : (hw > 64u ? 64u : hw);
    {
        std::atomic<uint64_t> bad_bdd{0ULL};
        std::vector<std::thread> pool;
        for (unsigned tid = 0u; tid < nth; ++tid) {
            pool.emplace_back([&, tid]() {
                std::vector<uint8_t> tws(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
                uint8_t *tws64 = reinterpret_cast<uint8_t *>(
                    (reinterpret_cast<uintptr_t>(tws.data()) + 63u) & ~uintptr_t{63u});
                const bobcat_rw_t wspan = { tws64, bobcat::golay::kGolayShortWorkspaceBytes };

                for (uint32_t m = tid; m < 4096u; m += nth) {
                    const uint32_t cw = m17_oracle[m];
                    const uint8_t exp_d0 = static_cast<uint8_t>((m >> 4u) & 0xFFu);
                    const uint8_t exp_d1 = static_cast<uint8_t>((m & 0x0Fu) << 4u);
                    for (uint32_t e : err_le3) {
                        const uint32_t rx24 = cw ^ e;
                        const uint32_t wt = raw_popcnt64(e);
                        const uint8_t rx3[3] = {
                            static_cast<uint8_t>((rx24 >> 16u) & 0xFFu),
                            static_cast<uint8_t>((rx24 >> 8u) & 0xFFu),
                            static_cast<uint8_t>(rx24 & 0xFFu)
                        };
                        uint8_t out2[2] = { 0xAAu, 0xAAu };
                        bobcat_hard_result_t rep{};
                        if (bobcat_golay_short_decode(&ctx, &p_m17, { rx3, 3u }, wspan, { out2, 2u }, &rep) != BOBCAT_OK ||
                            out2[0] != exp_d0 || out2[1] != exp_d1 ||
                            rep.corrected != wt ||
                            rep.kind != (wt == 0u ? BOBCAT_ORIGINAL_VALID : BOBCAT_ALGEBRAIC_CORRECTED)) {
                            bad_bdd.fetch_add(1ULL, std::memory_order_relaxed);
                            return;
                        }
                    }
                }
            });
        }
        for (auto &t : pool) {
            t.join();
        }
        CHECK(bad_bdd.load() == 0ULL);
    }

    // All 10,626 weight-4 error patterns on zero word MUST reject with UNCORRECTABLE & zero writes
    uint32_t wt4_count = 0u;
    for (uint32_t a = 0u; a < 24u; ++a) {
        for (uint32_t b = a + 1u; b < 24u; ++b) {
            for (uint32_t c = b + 1u; c < 24u; ++c) {
                for (uint32_t d = c + 1u; d < 24u; ++d) {
                    ++wt4_count;
                    const uint32_t e = (1u << a) | (1u << b) | (1u << c) | (1u << d);
                    const uint8_t rx3[3] = {
                        static_cast<uint8_t>((e >> 16u) & 0xFFu),
                        static_cast<uint8_t>((e >> 8u) & 0xFFu),
                        static_cast<uint8_t>(e & 0xFFu)
                    };
                    uint8_t out2[2] = { 0x5Au, 0xA5u };
                    bobcat_hard_result_t rep;
                    std::memset(&rep, 0xCC, sizeof(rep));
                    CHECK(bobcat_golay_short_decode(&ctx, &p_m17, { rx3, 3u }, ws, { out2, 2u }, &rep) == BOBCAT_ERR_UNCORRECTABLE);
                    CHECK(out2[0] == 0x5Au && out2[1] == 0xA5u);
                }
            }
        }
    }
    CHECK(wt4_count == 10626u);

    // 3. 4,096 M17 Soft-ML + Factored Posterior comparisons vs 4,096-word brute-force oracle
    {
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        const uint32_t *fl_tbl = bobcat::verify::logadd_floor_table();
        const uint32_t *ce_tbl = bobcat::verify::logadd_ceil_table();

        for (uint32_t tc = 0u; tc < 4096u; ++tc) {
            const uint64_t seed = bobcat::test_util::b1_trial_seed("m1_ref", "m17_ml", 0, "train", tc);
            bobcat::test_util::SplitMix64 rng(seed);
            int16_t llr24[24];

            if (tc == 0u) {
                std::memset(llr24, 0, sizeof(llr24)); // exact all-zero tie
            } else if (tc == 1u) {
                // Intra-triple zero-block tie
                for (uint32_t i = 0u; i < 24u; ++i) { llr24[i] = 0; }
                llr24[0] = 512; llr24[1] = -512;
            } else if (tc == 2u) {
                // Extrema clamp stress
                for (uint32_t i = 0u; i < 24u; ++i) { llr24[i] = (i & 1u) ? -32767 : 32767; }
            } else if (tc < 64u) {
                // Coarse quantized integer values forcing frequent inter-triple ties
                for (uint32_t i = 0u; i < 24u; ++i) {
                    llr24[i] = static_cast<int16_t>((static_cast<int32_t>(rng.next() % 5ULL) - 2) * 256);
                }
            } else {
                for (uint32_t i = 0u; i < 24u; ++i) {
                    llr24[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 8193ULL) - 4096);
                }
            }

            int64_t common_lo = 0, common_hi = 0;
            for (uint32_t i = 0u; i < 24u; ++i) {
                const int32_t ell = llr24[i];
                if (ell != 0) {
                    const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
                    common_lo += 65536 - (mag <= 8192u ? static_cast<int64_t>(ce_tbl[mag]) : int64_t{1});
                    common_hi += 65536 - (mag <= 8192u ? static_cast<int64_t>(fl_tbl[mag]) : int64_t{0});
                }
            }

            // Brute-force 4,096 codewords
            int64_t bf_best1 = INT64_MAX;
            uint32_t bf_cw1 = 0xFFFFFFFFu;
            int64_t bf_best2 = INT64_MAX;
            uint32_t bf_cw2 = 0xFFFFFFFFu;

            std::vector<int64_t> all_dis(4096u);
            for (uint32_t m = 0u; m < 4096u; ++m) {
                const uint32_t cw = m17_oracle[m];
                int64_t d = 0;
                for (uint32_t b = 0u; b < 24u; ++b) {
                    const int32_t ell = llr24[b];
                    const uint32_t bit = (cw >> (23u - b)) & 1u;
                    if (bit == 0u && ell < 0) { d += -ell; }
                    else if (bit == 1u && ell > 0) { d += ell; }
                }
                all_dis[m] = d;
                if (d < bf_best1 || (d == bf_best1 && cw < bf_cw1)) {
                    bf_best2 = bf_best1;
                    bf_cw2 = bf_cw1;
                    bf_best1 = d;
                    bf_cw1 = cw;
                } else if (cw != bf_cw1 && (d < bf_best2 || (d == bf_best2 && cw < bf_cw2))) {
                    bf_best2 = d;
                    bf_cw2 = cw;
                }
            }

            bobcat::ArenaCursor arena{};
            CHECK(bobcat::ArenaCursor::init(&arena, ws));
            bobcat_candidate_t cands[2]{};
            bobcat::golay::SoftProposalOutput prop{};
            CHECK(bobcat::golay::m17_propose_soft_turyn(
                *tbl, pol, llr24, common_lo, common_hi,
                BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_PARITY | BOBCAT_CHECK_REENCODE,
                arena, cands, &prop) == BOBCAT_OK);

            const uint32_t got_cw1 =
                (static_cast<uint32_t>(prop.best_wire_msb[0]) << 16u) |
                (static_cast<uint32_t>(prop.best_wire_msb[1]) << 8u) |
                static_cast<uint32_t>(prop.best_wire_msb[2]);

            CHECK(prop.best_disagree_q8 == bf_best1);
            CHECK(prop.second_disagree_q8 == bf_best2);
            CHECK(got_cw1 == bf_cw1);

            // Verify outward-rounded omitted_hi against high-precision 4,094-codeword sum
            int64_t max_omitted_hi = BOBCAT_LOG_ZERO;
            for (uint32_t m = 0u; m < 4096u; ++m) {
                if (m17_oracle[m] == bf_cw1 || m17_oracle[m] == bf_cw2) {
                    continue;
                }
                const int64_t hi_m = common_hi - 12 * 65536 - all_dis[m] * 256;
                if (hi_m > max_omitted_hi) {
                    max_omitted_hi = hi_m;
                }
            }
            long double sum_pow = 0.0L;
            for (uint32_t m = 0u; m < 4096u; ++m) {
                if (m17_oracle[m] == bf_cw1 || m17_oracle[m] == bf_cw2) {
                    continue;
                }
                const int64_t hi_m = common_hi - 12 * 65536 - all_dis[m] * 256;
                sum_pow += std::exp2l(static_cast<long double>(hi_m - max_omitted_hi) / 65536.0L);
            }
            const long double exact_omitted_q16 =
                static_cast<long double>(max_omitted_hi) + 65536.0L * std::log2l(sum_pow);
            CHECK(static_cast<long double>(prop.omitted_hi_q16) + 1.0e-8L >= exact_omitted_q16);
            CHECK(static_cast<long double>(prop.omitted_hi_q16) - exact_omitted_q16 <= 2048.0L);
        }
    }

    // 4. Exhaustive 2,097,152 POCSAG32 messages & all 28,672 valid P25_NID words round-trip
    {
        const bobcat_golay_short_params_t p_poc32 = make_params(BOBCAT_SHORT_POCSAG32);
        std::atomic<uint64_t> bad_poc{0ULL};
        std::vector<std::thread> pool;
        for (unsigned tid = 0u; tid < nth; ++tid) {
            pool.emplace_back([&, tid]() {
                std::vector<uint8_t> tws(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
                uint8_t *tws64 = reinterpret_cast<uint8_t *>(
                    (reinterpret_cast<uintptr_t>(tws.data()) + 63u) & ~uintptr_t{63u});
                const bobcat_rw_t wspan = { tws64, bobcat::golay::kGolayShortWorkspaceBytes };
                for (uint32_t m = tid; m < (1u << 21u); m += nth) {
                    const uint8_t d3[3] = {
                        static_cast<uint8_t>((m >> 13u) & 0xFFu),
                        static_cast<uint8_t>((m >> 5u) & 0xFFu),
                        static_cast<uint8_t>((m & 0x1Fu) << 3u)
                    };
                    uint8_t cw4[4]{};
                    uint8_t out3[3]{};
                    bobcat_hard_result_t rep{};
                    if (bobcat_golay_short_encode(&ctx, &p_poc32, { d3, 3u }, wspan, { cw4, 4u }) != BOBCAT_OK ||
                        bobcat_golay_short_decode(&ctx, &p_poc32, { cw4, 4u }, wspan, { out3, 3u }, &rep) != BOBCAT_OK ||
                        std::memcmp(d3, out3, 3u) != 0 || rep.corrected != 0u) {
                        bad_poc.fetch_add(1ULL, std::memory_order_relaxed);
                        return;
                    }
                }
            });
        }
        for (auto &t : pool) {
            t.join();
        }
        CHECK(bad_poc.load() == 0ULL);

        const bobcat_golay_short_params_t p_p25 = make_params(BOBCAT_SHORT_P25_NID);
        static const uint8_t kDuids[7] = { 0, 3, 5, 7, 10, 12, 15 };
        uint32_t p25_checked = 0u;
        for (uint32_t nac = 0u; nac < 4096u; ++nac) {
            for (uint8_t duid : kDuids) {
                ++p25_checked;
                const uint16_t m16 = static_cast<uint16_t>((nac << 4u) | duid);
                const uint8_t d2[2] = { static_cast<uint8_t>(m16 >> 8u), static_cast<uint8_t>(m16 & 0xFFu) };
                uint8_t cw8[8]{};
                uint8_t out2[2]{};
                bobcat_hard_result_t rep{};
                CHECK(bobcat_golay_short_encode(&ctx, &p_p25, { d2, 2u }, ws, { cw8, 8u }) == BOBCAT_OK);
                const uint64_t exp_c63 = raw_cyc(m16, 0xCD930BDD3B2BULL, 47u, 16u);
                const uint64_t exp_flg = (duid == 5u || duid == 10u) ? 1ULL : 0ULL;
                const uint64_t exp_w64 = (exp_c63 << 1u) | exp_flg;
                uint64_t got_w64 = 0ULL;
                for (uint32_t b = 0u; b < 8u; ++b) {
                    got_w64 = (got_w64 << 8u) | cw8[b];
                }
                CHECK(got_w64 == exp_w64);
                CHECK(bobcat_golay_short_decode(&ctx, &p_p25, { cw8, 8u }, ws, { out2, 2u }, &rep) == BOBCAT_OK);
                CHECK(out2[0] == d2[0] && out2[1] == d2[1] && rep.corrected == 0u);
            }
        }
        CHECK(p25_checked == 28672u);
    }

    // 5. Brute-force soft ML + omitted_hi comparison for BT15 (220-edge trellis), BT_HEC, DMR_QR16
    {
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        const uint32_t *fl_tbl = bobcat::verify::logadd_floor_table();
        const uint32_t *ce_tbl = bobcat::verify::logadd_ceil_table();

        // BT15 1,024-codeword oracle vs reduced 220-edge syndrome trellis
        const bobcat_golay_short_params_t p_bt15 = make_params(BOBCAT_SHORT_BT15);
        bobcat::golay::ProfileGeometry g_bt15{};
        CHECK(bobcat::golay::get_profile_geometry(BOBCAT_SHORT_BT15, &g_bt15));

        for (uint32_t tc = 0u; tc < 256u; ++tc) {
            bobcat::test_util::SplitMix64 rng(bobcat::test_util::b1_trial_seed("m1_ref", "bt15", 0, "train", tc));
            int16_t llr15[15];
            int64_t c_lo = 0, c_hi = 0;
            for (uint32_t i = 0u; i < 15u; ++i) {
                llr15[i] = (tc == 0u) ? int16_t{0} : static_cast<int16_t>(static_cast<int32_t>(rng.next() % 4097ULL) - 2048);
                if (llr15[i] != 0) {
                    const uint32_t mag = static_cast<uint32_t>(llr15[i] < 0 ? -llr15[i] : llr15[i]);
                    c_lo += 65536 - ce_tbl[mag];
                    c_hi += 65536 - fl_tbl[mag];
                }
            }

            int64_t bf1 = INT64_MAX, bf2 = INT64_MAX;
            uint16_t cw1 = 0xFFFFu, cw2 = 0xFFFFu;
            std::vector<int64_t> dis_all(1024u);
            for (uint32_t m = 0u; m < 1024u; ++m) {
                const uint16_t cw = static_cast<uint16_t>(raw_cyc(m, 0x35ULL, 5u, 10u) << 1u);
                int64_t d = 0;
                for (uint32_t b = 0u; b < 15u; ++b) {
                    const uint32_t bit = (cw >> (15u - b)) & 1u;
                    if (bit == 0u && llr15[b] < 0) { d += -llr15[b]; }
                    else if (bit == 1u && llr15[b] > 0) { d += llr15[b]; }
                }
                dis_all[m] = d;
                if (d < bf1 || (d == bf1 && cw < cw1)) {
                    bf2 = bf1; cw2 = cw1;
                    bf1 = d; cw1 = cw;
                } else if (cw != cw1 && (d < bf2 || (d == bf2 && cw < cw2))) {
                    bf2 = d; cw2 = cw;
                }
            }

            bobcat::ArenaCursor arena{};
            CHECK(bobcat::ArenaCursor::init(&arena, ws));
            bobcat_candidate_t cands[64]{};
            bobcat::golay::SoftProposalOutput prop{};
            CHECK(bobcat::golay::short_propose_soft_profile(
                *tbl, p_bt15, pol, g_bt15, llr15, c_lo, c_hi,
                g_bt15.mandatory_checks, 0u, arena, cands, &prop) == BOBCAT_OK);

            CHECK(prop.best_disagree_q8 == bf1);
            CHECK(prop.second_disagree_q8 == bf2);
            if (bf1 < bf2) {
                const uint16_t got_cw = static_cast<uint16_t>((uint16_t(prop.best_wire_msb[0]) << 8u) | prop.best_wire_msb[1]);
                CHECK(got_cw == cw1);
            }

            int64_t max_hi = BOBCAT_LOG_ZERO;
            uint32_t skipped = 0u;
            for (uint32_t m = 0u; m < 1024u; ++m) {
                const uint16_t cw = static_cast<uint16_t>(raw_cyc(m, 0x35ULL, 5u, 10u) << 1u);
                const uint16_t got_cw = static_cast<uint16_t>((uint16_t(prop.best_wire_msb[0]) << 8u) | prop.best_wire_msb[1]);
                if (cw == got_cw) { ++skipped; continue; }
                const int64_t hm = c_hi - 10 * 65536 - dis_all[m] * 256;
                if (hm > max_hi) { max_hi = hm; }
            }
            CHECK(skipped == 1u);
            // prop.omitted_hi_q16 omits 2 retained codewords; compare against 1,022-word exact sum
            long double sp = 0.0L;
            bool drop_second_done = false;
            const uint16_t got_cw = static_cast<uint16_t>((uint16_t(prop.best_wire_msb[0]) << 8u) | prop.best_wire_msb[1]);
            for (uint32_t m = 0u; m < 1024u; ++m) {
                const uint16_t cw = static_cast<uint16_t>(raw_cyc(m, 0x35ULL, 5u, 10u) << 1u);
                if (cw == got_cw) { continue; }
                if (!drop_second_done && dis_all[m] == bf2) {
                    drop_second_done = true;
                    continue;
                }
                const int64_t hm = c_hi - 10 * 65536 - dis_all[m] * 256;
                sp += std::exp2l(static_cast<long double>(hm - max_hi) / 65536.0L);
            }
            const long double ex_q16 = static_cast<long double>(max_hi) + 65536.0L * std::log2l(sp);
            CHECK(static_cast<long double>(prop.omitted_hi_q16) + 1.0e-7L >= ex_q16);

            // Also verify BT_HEC raw LFSR match
            const uint8_t uap = static_cast<uint8_t>((tc * 37u) & 0xFFu);
            const bobcat_golay_short_params_t p_hec = make_params(BOBCAT_SHORT_BT_HEC, BOBCAT_SHORT_ML, uap);
            const uint32_t m10 = (tc * 13u) & 0x3FFu;
            const uint8_t d2[2] = { static_cast<uint8_t>((m10 >> 2u) & 0xFFu), static_cast<uint8_t>((m10 & 3u) << 6u) };
            uint8_t cw7[7]{};
            CHECK(bobcat_golay_short_encode(&ctx, &p_hec, { d2, 2u }, ws, { cw7, 7u }) == BOBCAT_OK);
            const uint32_t exp_h18 = (m10 << 8u) | raw_bt_hec(uap, m10);
            for (uint32_t j = 0u; j < 18u; ++j) {
                const uint32_t eb = (exp_h18 >> (17u - j)) & 1u;
                for (uint32_t r = 0u; r < 3u; ++r) {
                    const uint32_t w = j * 3u + r;
                    const uint32_t gb = (cw7[w >> 3u] >> (7u - (w & 7u))) & 1u;
                    CHECK(gb == eb);
                }
            }
        }

        // S4-P1-12 (B-3): Deterministic BT-HEC odd-bin carry regression (18 reps of [910, -910, 0] -> disagree=16380, cutoff=16384, sub-bin 255)
        {
            const bobcat_golay_short_params_t p_hec = make_params(BOBCAT_SHORT_BT_HEC, BOBCAT_SHORT_ML, 0x5Au);
            bobcat::golay::ProfileGeometry g_hec{};
            CHECK(bobcat::golay::get_profile_geometry(BOBCAT_SHORT_BT_HEC, &g_hec));
            int16_t llr54[54];
            for (uint32_t j = 0u; j < 18u; ++j) {
                llr54[j * 3u + 0u] = 910;
                llr54[j * 3u + 1u] = -910;
                llr54[j * 3u + 2u] = 0;
            }
            int64_t c_lo = 0, c_hi = 0;
            for (uint32_t j = 0u; j < 54u; ++j) {
                if (llr54[j] != 0) {
                    const uint32_t a = static_cast<uint32_t>(llr54[j] < 0 ? -llr54[j] : llr54[j]);
                    c_lo += 65536 - ce_tbl[a];
                    c_hi += 65536 - fl_tbl[a];
                }
            }
            bobcat::ArenaCursor arena{};
            CHECK(bobcat::ArenaCursor::init(&arena, ws));
            bobcat_candidate_t cands[64]{};
            bobcat::golay::SoftProposalOutput prop{};
            CHECK(bobcat::golay::short_propose_soft_profile(
                *tbl, p_hec, pol, g_hec, llr54, c_lo, c_hi,
                g_hec.mandatory_checks, 0u, arena, cands, &prop) == BOBCAT_OK);
            CHECK(prop.best_disagree_q8 == 16380 && prop.second_disagree_q8 == 16380);
            CHECK(prop.cand_count == 64u);
            // Exhaustive 1024-codeword omitted mass check (all 1024 words have identical disagree = 16380)
            const long double exact_omitted_q16 = static_cast<long double>(c_hi - 10 * 65536 - 16380LL * 256LL)
                + std::log2(static_cast<long double>(1024u - prop.cand_count)) * 65536.0L;
            CHECK(static_cast<long double>(prop.omitted_hi_q16) + 1.0e-6L >= exact_omitted_q16);
        }
    }

    // 6. K & A Warm Microbenchmark Verification (64 rotating nonzero jobs)
    // 6. Explicit POCSAG31 & POCSAG32 BOBCAT_SHORT_CHASE low-5-bit regression check (all 32 values of m21 & 0x1F)
    {
        bobcat_verify_policy_t pol_ch{};
        CHECK(bobcat_verify_policy_init(&pol_ch) == BOBCAT_OK);
        int8_t ref48[48];
        std::memset(ref48, 120, sizeof(ref48));
        for (uint32_t prof : { static_cast<uint32_t>(BOBCAT_SHORT_POCSAG31), static_cast<uint32_t>(BOBCAT_SHORT_POCSAG32) }) {
            bobcat::golay::ProfileGeometry g{};
            CHECK(bobcat::golay::get_profile_geometry(prof, &g));
            const bobcat_golay_short_params_t pch = make_params(prof, BOBCAT_SHORT_CHASE);
            for (uint32_t low5 = 0u; low5 < 32u; ++low5) {
                const uint32_t m21 = ((0xA5A5u ^ (low5 * 257u)) << 5u) | low5;
                const uint8_t d_in[3] = {
                    static_cast<uint8_t>((m21 >> 13u) & 0xFFu),
                    static_cast<uint8_t>((m21 >> 5u) & 0xFFu),
                    static_cast<uint8_t>((m21 & 0x1Fu) << 3u),
                };
                uint8_t cw[4]{};
                CHECK(bobcat_golay_short_encode(&ctx, &pch, { d_in, 3u }, ws, { cw, 4u }) == BOBCAT_OK);
                int8_t llr[32];
                for (uint32_t b = 0u; b < g.obs_bits; ++b) {
                    const uint32_t bit = (cw[b >> 3u] >> (7u - (b & 7u))) & 1u;
                    llr[b] = (bit == 0u) ? int8_t{95} : int8_t{-95};
                }
                llr[3] = static_cast<int8_t>(-(llr[3] / 8));
                llr[19] = static_cast<int8_t>(-(llr[19] / 8));
                bobcat_rx_t rx = { &pol_ch, { llr, g.obs_bits, 8u }, { ref48, 48u, 8u } };
                uint8_t d_out[3]{};
                bobcat_soft_result_t rep{};
                CHECK(bobcat_golay_short_decode_soft(&ctx, &pch, &rx, ws, { d_out, 3u }, &rep) == BOBCAT_OK);
                CHECK(std::memcmp(d_out, d_in, 3u) == 0);
            }
        }
    }

    std::printf("PASS: test_golay_reference (4,096 M17 ML + 9.52M M17 BDD + 10,626 wt4 + 2.10M POCSAG32 + 28,672 P25_NID)\n");
    return 0;
}
