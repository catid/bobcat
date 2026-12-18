/*
 * Bobcat (BOBCAT_1.0) — Cross-ISA bit-exact parity & 64-thread TSan shared-context test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "core/dispatch.hpp"
#include "golay/internal.hpp"
#include "golay/kernels.hpp"
#include "../verify/prng_sha256.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

namespace diff_inc {
#include "generated/short_codes.inc"
} // namespace diff_inc

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

int main() {
    static const bobcat_isa_t kAllIsas[8] = {
        BOBCAT_ISA_AUTO,
        BOBCAT_ISA_SCALAR,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX512_GFNI,
        BOBCAT_ISA_NEON,
    };

    std::vector<bobcat_context_t> active_ctxs;
    bobcat_context_t scalar_ctx{};
    CHECK(bobcat_context_init(&scalar_ctx, sizeof(scalar_ctx), BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

    for (bobcat_isa_t isa : kAllIsas) {
        bobcat_context_t c{};
        const bobcat_status_t st = bobcat_context_init(&c, sizeof(c), isa, 0u);
        if (isa == BOBCAT_ISA_AUTO || bobcat::is_isa_supported(isa)) {
            CHECK(st == BOBCAT_OK);
            active_ctxs.push_back(c);
        } else {
            CHECK(st == BOBCAT_ERR_UNSUPPORTED_ISA);
        }
    }
    CHECK(active_ctxs.size() >= 2u);

    std::vector<uint8_t> ws_a(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
    std::vector<uint8_t> ws_b(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
    uint8_t *ws64_a = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_a.data()) + 63u) & ~uintptr_t{63u});
    uint8_t *ws64_b = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_b.data()) + 63u) & ~uintptr_t{63u});

    bobcat_verify_policy_t pol_base{};
    CHECK(bobcat_verify_policy_init(&pol_base, sizeof(pol_base)) == BOBCAT_OK);

    static const uint8_t kLegalDuids[7] = { 0, 3, 5, 7, 10, 12, 15 };

    // 1. Cross-ISA bit-for-bit identical output, status & report parity across all 8 profiles
    for (uint32_t prof = 1u; prof <= 8u; ++prof) {
        bobcat::golay::ProfileGeometry geom{};
        CHECK(bobcat::golay::get_profile_geometry(prof, &geom));

        for (uint32_t tc = 0u; tc < 512u; ++tc) {
            bobcat::test_util::SplitMix64 rng(
                bobcat::test_util::b1_trial_seed("m1_diff", "short", static_cast<int32_t>(prof), "release", tc));
            bobcat_golay_short_params_t p{};
            p.struct_bytes = sizeof(p);
            p.abi_version = BOBCAT_ABI_VERSION;
            p.profile = prof;
            p.algorithm = ((prof == BOBCAT_SHORT_POCSAG31 || prof == BOBCAT_SHORT_POCSAG32) && (tc & 1u) != 0u)
                ? BOBCAT_SHORT_CHASE : BOBCAT_SHORT_ML;
            p.uap = (prof == BOBCAT_SHORT_BT_HEC) ? (((tc & 4u) != 0u) ? 0x47u : static_cast<uint32_t>(rng.next() & 0xFFULL)) : 0u;

            uint8_t d_in[8]{};
            for (uint32_t b = 0u; b < geom.data_bytes; ++b) {
                d_in[b] = static_cast<uint8_t>(rng.next() & 0xFFULL);
            }
            const uint32_t rem = geom.data_bits & 7u;
            if (rem != 0u) {
                d_in[geom.data_bytes - 1u] &= static_cast<uint8_t>(~((1u << (8u - rem)) - 1u));
            }
            if (prof == BOBCAT_SHORT_P25_NID) {
                d_in[1] = static_cast<uint8_t>((d_in[1] & 0xF0u) | kLegalDuids[tc % 7u]);
            }

            uint8_t ref_cw[8]{};
            CHECK(bobcat_golay_short_encode(
                &scalar_ctx, &p, { d_in, geom.data_bytes },
                { ws64_a, 524288u }, { ref_cw, geom.obs_bytes }) == BOBCAT_OK);

            uint8_t rx_hard[8];
            std::memcpy(rx_hard, ref_cw, geom.obs_bytes);
            const uint32_t flips = tc % 5u;
            for (uint32_t f = 0u; f < flips; ++f) {
                const uint32_t pos = static_cast<uint32_t>(rng.next() % geom.obs_bits);
                rx_hard[pos >> 3u] ^= static_cast<uint8_t>(1u << (7u - (pos & 7u)));
            }

            alignas(16) int8_t llr8[64]{};
            alignas(16) int16_t llr16[64]{};
            alignas(16) int8_t ref8[48]{};
            alignas(16) int16_t ref16[48]{};
            const bool use_w16 = ((tc & 2u) != 0u);

            for (uint32_t i = 0u; i < geom.obs_bits; ++i) {
                if (tc % 31u == 0u) {
                    llr8[i] = 0;
                    llr16[i] = 0;
                } else if (tc % 17u == 0u) {
                    const int32_t raw = static_cast<int32_t>(rng.next() % 256ULL) - 128;
                    llr8[i] = static_cast<int8_t>(raw);
                    llr16[i] = static_cast<int16_t>((static_cast<int32_t>(rng.next() % 65536ULL)) - 32768);
                } else {
                    const uint32_t cb = (ref_cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    const int32_t noise = static_cast<int32_t>(rng.next() % 180ULL) - 60;
                    const int32_t v = (cb == 0u ? 80 : -80) + noise;
                    llr8[i] = static_cast<int8_t>(v < -128 ? -128 : (v > 127 ? 127 : v));
                    llr16[i] = static_cast<int16_t>(v * 32);
                }
            }
            for (uint32_t i = 0u; i < 48u; ++i) {
                const int32_t v = (tc % 11u == 0u) ? (static_cast<int32_t>(rng.next() % 200ULL) - 100) : 95;
                ref8[i] = static_cast<int8_t>(v);
                ref16[i] = static_cast<int16_t>(v * 32);
            }

            bobcat_verify_policy_t pol = pol_base;
            if ((tc & 4u) != 0u) {
                pol.tail_mode = BOBCAT_TAIL_CELL;
                pol.odds_bits = 8u;
                pol.calibration_id = bobcat::verify::find_calibrated_cell_id(
                    bobcat::verify::make_golay_short_cell_tag(p), pol);
                CHECK(pol.calibration_id != 0u);
            }
            if ((tc & 8u) != 0u) {
                pol.llr_scale_q16 = 49152u;
            }

            bobcat_rx_t rx{};
            rx.policy = &pol;
            if (use_w16) {
                rx.data = { llr16, geom.obs_bits, 16u, 0u };
                rx.reference = { ref16, 48u, 16u, 0u };
            } else {
                rx.data = { llr8, geom.obs_bits, 8u, 0u };
                rx.reference = { ref8, 48u, 8u, 0u };
            }

            uint8_t s_hard_out[8];
            std::memset(s_hard_out, 0xCC, sizeof(s_hard_out));
            bobcat_result_t s_hard_rep;
            std::memset(&s_hard_rep, 0xCC, sizeof(s_hard_rep));
            const bobcat_status_t st_h0 = bobcat_golay_short_decode(
                &scalar_ctx, &p, { rx_hard, geom.obs_bytes },
                { ws64_a, 524288u }, { s_hard_out, sizeof(s_hard_out) }, &s_hard_rep);

            uint8_t s_soft_out[8];
            std::memset(s_soft_out, 0xDD, sizeof(s_soft_out));
            bobcat_result_t s_soft_rep;
            std::memset(&s_soft_rep, 0xDD, sizeof(s_soft_rep));
            const bobcat_status_t st_s0 = bobcat_golay_short_decode_soft(
                &scalar_ctx, &p, &rx,
                { ws64_a, 524288u }, { s_soft_out, sizeof(s_soft_out) }, &s_soft_rep);

            for (const bobcat_context_t &c_isa : active_ctxs) {
                uint8_t cw_i[8]{};
                CHECK(bobcat_golay_short_encode(
                    &c_isa, &p, { d_in, geom.data_bytes },
                    { ws64_b, 524288u }, { cw_i, geom.obs_bytes }) == BOBCAT_OK);
                CHECK(std::memcmp(cw_i, ref_cw, geom.obs_bytes) == 0);

                uint8_t h_out[8];
                std::memset(h_out, 0xCC, sizeof(h_out));
                bobcat_result_t h_rep;
                std::memset(&h_rep, 0xCC, sizeof(h_rep));
                const bobcat_status_t st_hi = bobcat_golay_short_decode(
                    &c_isa, &p, { rx_hard, geom.obs_bytes },
                    { ws64_b, 524288u }, { h_out, sizeof(h_out) }, &h_rep);
                CHECK(st_hi == st_h0);
                CHECK(std::memcmp(h_out, s_hard_out, sizeof(h_out)) == 0);
                CHECK(std::memcmp(&h_rep, &s_hard_rep, sizeof(h_rep)) == 0);

                uint8_t s_out[8];
                std::memset(s_out, 0xDD, sizeof(s_out));
                bobcat_result_t s_rep;
                std::memset(&s_rep, 0xDD, sizeof(s_rep));
                const bobcat_status_t st_si = bobcat_golay_short_decode_soft(
                    &c_isa, &p, &rx,
                    { ws64_b, 524288u }, { s_out, sizeof(s_out) }, &s_rep);
                CHECK(st_si == st_s0);
                CHECK(std::memcmp(s_out, s_soft_out, sizeof(s_out)) == 0);
                CHECK(std::memcmp(&s_rep, &s_soft_rep, sizeof(s_rep)) == 0);
            }
        }
    }

    // 2. 64-thread concurrent shared immutable context stress test (TSan gate)
    {
        bobcat_context_t shared_ctx{};
        CHECK(bobcat_context_init(&shared_ctx, sizeof(shared_ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        std::atomic<uint64_t> failures{0ULL};
        std::vector<std::thread> workers;
        for (uint32_t tid = 0u; tid < 64u; ++tid) {
            workers.emplace_back([&, tid]() {
                std::vector<uint8_t> tws(bobcat::golay::kGolayShortWorkspaceBytes + 64u, 0u);
                uint8_t *tws64 = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(tws.data()) + 63u) & ~uintptr_t{63u});
                const bobcat_rw_t wspan = { tws64, 524288u };
                int8_t ref40[40];
                std::memset(ref40, 110, sizeof(ref40));

                for (uint32_t it = 0u; it < 256u; ++it) {
                    const uint32_t prof = ((tid + it) % 8u) + 1u;
                    bobcat::golay::ProfileGeometry g{};
                    bobcat::golay::get_profile_geometry(prof, &g);
                    bobcat_golay_short_params_t p{};
                    p.struct_bytes = sizeof(p);
                    p.abi_version = BOBCAT_ABI_VERSION;
                    p.profile = prof;
                    p.algorithm = BOBCAT_SHORT_ML;
                    p.uap = (prof == BOBCAT_SHORT_BT_HEC) ? 0x29u : 0u;

                    uint8_t d[8]{};
                    d[0] = static_cast<uint8_t>((tid * 17u + it) & 0xFEu);
                    if (prof == BOBCAT_SHORT_P25_NID) { d[1] = 0x55u; }

                    uint8_t cw[8]{};
                    if (bobcat_golay_short_encode(&shared_ctx, &p, { d, g.data_bytes }, wspan, { cw, g.obs_bytes }) != BOBCAT_OK) {
                        failures.fetch_add(1ULL, std::memory_order_relaxed);
                        return;
                    }
                    int8_t llr[64];
                    for (uint32_t b = 0u; b < g.obs_bits; ++b) {
                        const uint32_t bit = (cw[b >> 3u] >> (7u - (b & 7u))) & 1u;
                        llr[b] = (bit == 0u) ? int8_t{105} : int8_t{-105};
                    }
                    bobcat_rx_t rx = { &pol_base, { llr, g.obs_bits, 8u, 0u }, { ref40, 40u, 8u, 0u } };
                    uint8_t out_d[8]{};
                    bobcat_result_t rep{};
                    if (bobcat_golay_short_decode_soft(&shared_ctx, &p, &rx, wspan, { out_d, g.data_bytes }, &rep) != BOBCAT_OK ||
                        std::memcmp(out_d, d, g.data_bytes) != 0) {
                        failures.fetch_add(1ULL, std::memory_order_relaxed);
                        return;
                    }
                }
            });
        }
        for (auto &t : workers) {
            t.join();
        }
        CHECK(failures.load() == 0ULL);
    }

    // 3. Direct turyn_ml kernel bit-exact parity across all active ISAs (narrow <=170 & wide >170 + ties)
    {
        const bobcat::golay::GolayKernelTable *kt_scalar = bobcat::golay::select_golay_kernels(BOBCAT_ISA_SCALAR);
        CHECK(kt_scalar != nullptr);
        for (uint32_t tc = 0u; tc < 8192u; ++tc) {
            bobcat::test_util::SplitMix64 rng(bobcat::test_util::b1_trial_seed("m1_diff_k", "turyn", 0, "train", tc));
            alignas(64) int16_t llr24[24];
            for (uint32_t i = 0u; i < 24u; ++i) {
                if (tc == 0u) {
                    llr24[i] = 0;
                } else if (tc == 1u) {
                    llr24[i] = static_cast<int16_t>((i & 1u) != 0u ? 170 : -170);
                } else if (tc == 2u) {
                    llr24[i] = static_cast<int16_t>((i & 1u) != 0u ? 171 : -171);
                } else if (tc == 3u) {
                    llr24[i] = static_cast<int16_t>(-32768);
                } else if (tc < 1024u) {
                    llr24[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 5ULL) - 2);
                } else if (tc < 4096u) {
                    llr24[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 341ULL) - 170);
                } else {
                    llr24[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 65535ULL) - 32767);
                }
            }
            alignas(64) int32_t ref_w[192], got_w[192];
            uint32_t ref_sum[4]{}, got_sum[4]{};
            int32_t ref_met[2]{}, got_met[2]{};
            kt_scalar->turyn_ml(llr24, ref_w, ref_sum, ref_met);

            for (bobcat_isa_t isa : kAllIsas) {
                if (!bobcat::is_isa_supported(isa)) { continue; }
                const bobcat::golay::GolayKernelTable *kt = bobcat::golay::select_golay_kernels(static_cast<uint32_t>(isa));
                kt->turyn_ml(llr24, got_w, got_sum, got_met);
                if (got_sum[3] != 0u) {
                    int16_t tmp16[192];
                    std::memcpy(tmp16, got_w, sizeof(tmp16));
                    for (uint32_t k = 0u; k < 192u; ++k) {
                        got_w[k] = static_cast<int32_t>(tmp16[k]);
                    }
                }
                CHECK(std::memcmp(ref_w, got_w, sizeof(ref_w)) == 0);
                CHECK(ref_sum[0] == got_sum[0]);
                CHECK(ref_sum[1] == got_sum[1]);
                CHECK(ref_sum[2] == got_sum[2]);
                CHECK(ref_met[0] == got_met[0]);
                CHECK(ref_met[1] == got_met[1]);
            }
        }
    }

    // 4. Direct syndrome_acs kernel bit-exact parity across all active ISAs (fast u16, >65535 s32 fallback, ties, -32768)
    {
        const bobcat::golay::GolayKernelTable *kt_scalar = bobcat::golay::select_golay_kernels(BOBCAT_ISA_SCALAR);
        uint32_t poc_cut_offsets[33];
        uint32_t poc_off = 0u;
        for (uint32_t k = 0u; k <= 32u; ++k) {
            poc_cut_offsets[k] = poc_off;
            poc_off += ((static_cast<uint32_t>(diff_inc::kTrellisPocsag32CutSizes[k]) + 15u) & ~15u);
        }
        std::vector<int32_t> fwd_ref(poc_off + 32u, 0), fwd_got(poc_off + 32u, 0);
        std::vector<uint8_t> srv_ref(poc_off + 32u, 0u), srv_got(poc_off + 32u, 0u);
        int32_t *p_fwd_ref = reinterpret_cast<int32_t *>((reinterpret_cast<uintptr_t>(fwd_ref.data()) + 63u) & ~uintptr_t{63u});
        int32_t *p_fwd_got = reinterpret_cast<int32_t *>((reinterpret_cast<uintptr_t>(fwd_got.data()) + 63u) & ~uintptr_t{63u});
        uint8_t *p_srv_ref = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(srv_ref.data()) + 63u) & ~uintptr_t{63u});
        uint8_t *p_srv_got = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(srv_got.data()) + 63u) & ~uintptr_t{63u});

        for (uint32_t tc = 0u; tc < 8192u; ++tc) {
            bobcat::test_util::SplitMix64 rng(bobcat::test_util::b1_trial_seed("m1_diff_k", "pocsag32", 0, "train", tc));
            alignas(64) int16_t llr32[32];
            for (uint32_t i = 0u; i < 32u; ++i) {
                if (tc == 0u) {
                    llr32[i] = 0;
                } else if (tc == 1u) {
                    llr32[i] = static_cast<int16_t>(-32768);
                } else if (tc == 2u) {
                    llr32[i] = static_cast<int16_t>((i & 1u) != 0u ? 32767 : -32768);
                } else if (tc < 1024u) {
                    llr32[i] = static_cast<int16_t>((static_cast<int32_t>(rng.next() % 5ULL) - 2) * 256);
                } else if (tc < 4096u) {
                    llr32[i] = static_cast<int16_t>((static_cast<int32_t>(rng.next() % 256ULL) - 128) * 256);
                } else if (tc < 6144u) {
                    llr32[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 2001ULL) - 1000);
                } else {
                    llr32[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 65536ULL) - 32768);
                }
            }
            uint8_t ref_bits[32]{}, got_bits[32]{};
            int32_t ref_dis = 0, got_dis = 0;
            kt_scalar->syndrome_acs(
                32u, diff_inc::kTrellisPocsag32Order, diff_inc::kTrellisPocsag32StepOps,
                diff_inc::kTrellisPocsag32StepCurSz, diff_inc::kTrellisPocsag32StepNxtSz,
                diff_inc::kTrellisPocsag32StepDelta, diff_inc::kTrellisPocsag32BridgeSrc0,
                diff_inc::kTrellisPocsag32BridgeSrc1, poc_cut_offsets,
                llr32, p_fwd_ref, p_srv_ref, ref_bits, &ref_dis, nullptr, nullptr);

            for (bobcat_isa_t isa : kAllIsas) {
                if (!bobcat::is_isa_supported(isa)) { continue; }
                const bobcat::golay::GolayKernelTable *kt = bobcat::golay::select_golay_kernels(static_cast<uint32_t>(isa));
                kt->syndrome_acs(
                    32u, diff_inc::kTrellisPocsag32Order, diff_inc::kTrellisPocsag32StepOps,
                    diff_inc::kTrellisPocsag32StepCurSz, diff_inc::kTrellisPocsag32StepNxtSz,
                    diff_inc::kTrellisPocsag32StepDelta, diff_inc::kTrellisPocsag32BridgeSrc0,
                    diff_inc::kTrellisPocsag32BridgeSrc1, poc_cut_offsets,
                    llr32, p_fwd_got, p_srv_got, got_bits, &got_dis, nullptr, nullptr);
                CHECK(ref_dis == got_dis);
                CHECK(std::memcmp(ref_bits, got_bits, 32u) == 0);
            }
        }
    }

    std::printf("PASS: test_golay_differential (%zu active ISAs bit-exact across 4,096 cases + 64-thread shared context)\n",
                active_ctxs.size());
    return 0;
}
