/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Cross-ISA bit-exact parity & 64-thread TSan shared-context test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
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
    CHECK(bobcat_context_init(&scalar_ctx, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

    for (bobcat_isa_t isa : kAllIsas) {
        bobcat_context_t c{};
        const bobcat_status_t st = bobcat_context_init(&c, isa, 0u);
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
    CHECK(bobcat_verify_policy_init(&pol_base) == BOBCAT_OK);

    static const uint8_t kLegalDuids[7] = { 0, 3, 5, 7, 10, 12, 15 };

    // 1. Cross-ISA bit-for-bit identical output, status & report parity across all 8 profiles
    for (uint32_t prof = 1u; prof <= 8u; ++prof) {
        bobcat::golay::ProfileGeometry geom{};
        CHECK(bobcat::golay::get_profile_geometry(prof, &geom));

        for (uint32_t tc = 0u; tc < 512u; ++tc) {
            bobcat::test_util::SplitMix64 rng(
                bobcat::test_util::b1_trial_seed("m1_diff", "short", static_cast<int32_t>(prof), "release", tc));
            bobcat_golay_short_params_t p{};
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
                pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_golay_short_cell_tag(p), &pol);
                CHECK(pol.calibration_id != 0u);
            }
            if ((tc & 8u) != 0u) {
                pol.llr_scale_q16 = 49152u;
            }

            bobcat_rx_t rx{};
            rx.policy = &pol;
            if (use_w16) {
                rx.data = { llr16, geom.obs_bits, 16u };
                rx.reference = { ref16, 48u, 16u };
            } else {
                rx.data = { llr8, geom.obs_bits, 8u };
                rx.reference = { ref8, 48u, 8u };
            }

            uint8_t s_hard_out[8];
            std::memset(s_hard_out, 0xCC, sizeof(s_hard_out));
            bobcat_hard_result_t s_hard_rep;
            std::memset(&s_hard_rep, 0xCC, sizeof(s_hard_rep));
            const bobcat_status_t st_h0 = bobcat_golay_short_decode(
                &scalar_ctx, &p, { rx_hard, geom.obs_bytes },
                { ws64_a, 524288u }, { s_hard_out, sizeof(s_hard_out) }, &s_hard_rep);

            uint8_t s_soft_out[8];
            std::memset(s_soft_out, 0xDD, sizeof(s_soft_out));
            bobcat_soft_result_t s_soft_rep;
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
                bobcat_hard_result_t h_rep;
                std::memset(&h_rep, 0xCC, sizeof(h_rep));
                const bobcat_status_t st_hi = bobcat_golay_short_decode(
                    &c_isa, &p, { rx_hard, geom.obs_bytes },
                    { ws64_b, 524288u }, { h_out, sizeof(h_out) }, &h_rep);
                CHECK(st_hi == st_h0);
                CHECK(std::memcmp(h_out, s_hard_out, sizeof(h_out)) == 0);
                CHECK(std::memcmp(&h_rep, &s_hard_rep, sizeof(h_rep)) == 0);

                uint8_t s_out[8];
                std::memset(s_out, 0xDD, sizeof(s_out));
                bobcat_soft_result_t s_rep;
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
        CHECK(bobcat_context_init(&shared_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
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
                    bobcat_rx_t rx = { &pol_base, { llr, g.obs_bits, 8u }, { ref40, 40u, 8u } };
                    uint8_t out_d[8]{};
                    bobcat_soft_result_t rep{};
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

    // 5. P25_Nested8K_BitExact: All-28,672 score + bmax_256 + tie-order + 0-ULP TAIL_ANALYTIC parity
    //    across 0-LLR, single-look Q8 (sum_abs <= 32767), boundary 32767/32768, and stacked HARQ
    //    (sum_abs > 32767, LLR = +/-32767, -32768 clamp) across all active ISA backends.
    {
        std::vector<const bobcat::golay::GolayKernelTable *> p25_kts;
        for (bobcat_isa_t isa : kAllIsas) {
            if (isa == BOBCAT_ISA_AUTO || !bobcat::is_isa_supported(isa)) {
                continue;
            }
            const bobcat::golay::GolayKernelTable *kt =
                bobcat::golay::select_golay_kernels(static_cast<uint32_t>(isa));
            CHECK(kt != nullptr && kt->p25_nid_propose != nullptr);
            p25_kts.push_back(kt);
        }
#if (defined(__aarch64__) || defined(_M_ARM64)) && (!defined(BOBCAT_HAS_TU_TARGET_FLAGS) || defined(BOBCAT_HAS_GOLAY_KERNEL_NEON_V80))
        p25_kts.push_back(&bobcat::golay::kGolayKernelsNeonV80);
#if defined(BOBCAT_HAS_GOLAY_KERNEL_NEON_PMULL)
        if (bobcat::active_arm64_subtier() >= bobcat::Arm64Subtier::kNeonPmull) {
            p25_kts.push_back(&bobcat::golay::kGolayKernelsNeonPmull);
        }
#endif
#if defined(BOBCAT_HAS_GOLAY_KERNEL_NEON_SHA3)
        if (bobcat::active_arm64_subtier() >= bobcat::Arm64Subtier::kNeonSha3) {
            p25_kts.push_back(&bobcat::golay::kGolayKernelsNeonSha3);
        }
#endif
#endif

        alignas(64) int32_t tbin_ref[384]{}, tbin_got[384]{};
        std::vector<int32_t> sc_ref_v(28672u + 32u), sc_got_v(28672u + 32u);
        int32_t *sc_ref = reinterpret_cast<int32_t *>((reinterpret_cast<uintptr_t>(sc_ref_v.data()) + 63u) & ~uintptr_t{63u});
        int32_t *sc_got = reinterpret_cast<int32_t *>((reinterpret_cast<uintptr_t>(sc_got_v.data()) + 63u) & ~uintptr_t{63u});
        alignas(64) int32_t bmax_ref[256]{}, bmax_got[256]{};

        bobcat_golay_short_params_t p25_params{ BOBCAT_SHORT_P25_NID, BOBCAT_SHORT_ML, 0u, 0u, 1u, 0ULL };
        size_t ws_req = 0u;
        CHECK(bobcat_golay_short_workspace_bytes(&p25_params, &ws_req) == BOBCAT_OK);
        std::vector<uint8_t> ws_a(ws_req + 128u, 0u), ws_b(ws_req + 128u, 0u);
        uint8_t *wsp_a = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_a.data()) + 63u) & ~uintptr_t{63u});
        uint8_t *wsp_b = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_b.data()) + 63u) & ~uintptr_t{63u});
        alignas(64) int16_t ref32[32];
        for (uint32_t i = 0u; i < 32u; ++i) {
            ref32[i] = 2048;
        }

        bobcat_verify_policy_t pol_an{};
        CHECK(bobcat_verify_policy_init(&pol_an) == BOBCAT_OK);
        pol_an.fa_bits = 20u;
        pol_an.odds_bits = 8u;

        bobcat_verify_policy_t pol_cell{};
        CHECK(bobcat_verify_policy_init(&pol_cell) == BOBCAT_OK);
        pol_cell.fa_bits = 20u;
        pol_cell.odds_bits = 8u;
        CHECK(bobcat::verify::bind_calibrated_cell_at_floor(
                  bobcat::verify::make_golay_short_cell_tag(p25_params), &pol_cell) != 0u);

        for (uint32_t tc = 0u; tc < 96u; ++tc) {
            bobcat::test_util::SplitMix64 rng(bobcat::test_util::b1_trial_seed("w6_p25_nested8k", "p25", 0, "diff", tc));
            alignas(64) int16_t llr64[64]{};
            if (tc == 0u) {
                std::memset(llr64, 0, sizeof(llr64));
            } else if (tc == 1u) {
                for (uint32_t i = 0u; i < 63u; ++i) {
                    llr64[i] = ((i & 1u) != 0u) ? static_cast<int16_t>(-520) : static_cast<int16_t>(520);
                }
                llr64[63] = 7;
            } else if (tc == 2u) {
                for (uint32_t i = 0u; i < 63u; ++i) {
                    llr64[i] = ((i & 1u) != 0u) ? static_cast<int16_t>(-520) : static_cast<int16_t>(520);
                }
                llr64[63] = -8;
            } else if (tc == 3u) {
                for (uint32_t i = 0u; i < 64u; ++i) {
                    llr64[i] = ((rng.next() & 1ULL) != 0ULL) ? static_cast<int16_t>(32767) : static_cast<int16_t>(-32767);
                }
            } else if (tc == 4u) {
                for (uint32_t i = 0u; i < 64u; ++i) {
                    llr64[i] = ((i & 3u) == 0u) ? static_cast<int16_t>(-32768) : static_cast<int16_t>(32767);
                }
            } else if (tc < 48u) {
                for (uint32_t i = 0u; i < 64u; ++i) {
                    llr64[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 1001ULL) - 500);
                }
            } else {
                for (uint32_t i = 0u; i < 64u; ++i) {
                    llr64[i] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 65535ULL) - 32767);
                }
            }

            alignas(64) int16_t llr_clamped[64];
            int32_t exp_sum_abs = 0;
            for (uint32_t i = 0u; i < 64u; ++i) {
                int32_t v = static_cast<int32_t>(llr64[i]);
                if (v < -32767) v = -32767;
                llr_clamped[i] = static_cast<int16_t>(v);
                exp_sum_abs += (v < 0) ? -v : v;
            }

            for (uint32_t b = 0u; b < 256u; ++b) {
                bmax_ref[b] = -0x3fffffff;
            }
            for (uint32_t di = 0u; di < 7u; ++di) {
                const uint64_t dcw = diff_inc::kP25DuidCw64[diff_inc::kP25LegalDuids[di]];
                for (uint32_t so = 0u; so < 4096u; ++so) {
                    const uint32_t x = static_cast<uint32_t>(bobcat::golay::kP25Nested.nac_soa8k[so] >> 4u);
                    const uint64_t w64 =
                        diff_inc::kP25NacHi6[(x >> 6u) & 63u] ^
                        diff_inc::kP25NacLo6[x & 63u] ^
                        dcw;
                    int32_t corr = 0;
                    for (uint32_t i = 0u; i < 64u; ++i) {
                        const int32_t e = static_cast<int32_t>(llr_clamped[i]);
                        corr += (((w64 >> (63u - i)) & 1ULL) != 0ULL) ? -e : e;
                    }
                    sc_ref[di * 4096u + so] = corr;
                    const uint32_t b = so & 255u;
                    if (corr > bmax_ref[b]) {
                        bmax_ref[b] = corr;
                    }
                }
            }

            for (const bobcat::golay::GolayKernelTable *kt : p25_kts) {
                std::memset(sc_got, 0, 28672u * sizeof(int32_t));
                std::memset(bmax_got, 0, sizeof(bmax_got));
                const int32_t got_sum = kt->p25_nid_propose(llr_clamped, tbin_got, sc_got, bmax_got);
                CHECK(got_sum == exp_sum_abs);
                CHECK(std::memcmp(sc_ref, sc_got, 28672u * sizeof(int32_t)) == 0);
                CHECK(std::memcmp(bmax_ref, bmax_got, 256u * sizeof(int32_t)) == 0);

                std::memset(sc_got, 0, 28672u * sizeof(int32_t));
                const int32_t got_sum_an = kt->p25_nid_propose(llr_clamped, tbin_ref, sc_got, nullptr);
                CHECK(got_sum_an == exp_sum_abs);
                CHECK(std::memcmp(sc_ref, sc_got, 28672u * sizeof(int32_t)) == 0);
            }

            for (const bobcat_verify_policy_t *pol_p : { &pol_an, &pol_cell }) {
                bobcat_rx_t rx{ pol_p, bobcat_llr_i16(llr64, 64u), bobcat_llr_i16(ref32, 32u) };
                uint8_t out_sc[2]{ 0xA5u, 0x5Au };
                bobcat_soft_result_t rep_sc{};
                const bobcat_status_t st_sc = bobcat_golay_short_decode_soft(
                    &scalar_ctx, &p25_params, &rx, { wsp_a, ws_req }, { out_sc, 2u }, &rep_sc);
                bobcat_soft_result_t diag_sc{};
                if (st_sc != BOBCAT_OK) {
                    CHECK(bobcat_workspace_soft_diag({ wsp_a, ws_req }, &diag_sc) == BOBCAT_OK);
                }

                for (const bobcat_context_t &c : active_ctxs) {
                    uint8_t out_c[2]{ 0xA5u, 0x5Au };
                    bobcat_soft_result_t rep_c{};
                    const bobcat_status_t st_c = bobcat_golay_short_decode_soft(
                        &c, &p25_params, &rx, { wsp_b, ws_req }, { out_c, 2u }, &rep_c);
                    CHECK(st_c == st_sc);
                    CHECK(std::memcmp(out_c, out_sc, 2u) == 0);
                    if (st_c == BOBCAT_OK) {
                        CHECK(std::memcmp(&rep_c, &rep_sc, sizeof(rep_sc)) == 0);
                    } else {
                        bobcat_soft_result_t diag_c{};
                        CHECK(bobcat_workspace_soft_diag({ wsp_b, ws_req }, &diag_c) == BOBCAT_OK);
                        CHECK(diag_c.verify.log_post_ratio == diag_sc.verify.log_post_ratio);
                        CHECK(diag_c.best_metric == diag_sc.best_metric);
                        CHECK(diag_c.second_metric == diag_sc.second_metric);
                        CHECK(diag_c.verify.flags == diag_sc.verify.flags);
                    }
                }
            }
        }
    }

    // 6. P25_TailCell_Calibration: 10^5 pure-noise H0 gate (0 false accepts) + signal recovery on B8_L1 & B10_L1
    {
        bobcat_golay_short_params_t p25_params{ BOBCAT_SHORT_P25_NID, BOBCAT_SHORT_ML, 0u, 0u, 1u, 0ULL };
        size_t ws_req = 0u;
        CHECK(bobcat_golay_short_workspace_bytes(&p25_params, &ws_req) == BOBCAT_OK);
        std::vector<uint8_t> ws_v(ws_req + 128u, 0u);
        uint8_t *wsp = reinterpret_cast<uint8_t *>((reinterpret_cast<uintptr_t>(ws_v.data()) + 63u) & ~uintptr_t{63u});

        bobcat_verify_policy_t pol_b8{}, pol_b10{};
        CHECK(bobcat_verify_policy_init(&pol_b8) == BOBCAT_OK);
        CHECK(bobcat_verify_policy_init(&pol_b10) == BOBCAT_OK);
        pol_b8.fa_bits = 20u;
        pol_b8.odds_bits = 8u;
        pol_b10.fa_bits = 20u;
        pol_b10.odds_bits = 10u;
        const auto p25_tag = bobcat::verify::make_golay_short_cell_tag(p25_params);
        CHECK(bobcat::verify::bind_calibrated_cell_at_floor(p25_tag, &pol_b8) != 0u);
        CHECK(bobcat::verify::bind_calibrated_cell_at_floor(p25_tag, &pol_b10) != 0u);
        CHECK(pol_b8.tail_mode == BOBCAT_TAIL_CELL && pol_b10.tail_mode == BOBCAT_TAIL_CELL);

        bobcat_context_t auto_ctx{};
        CHECK(bobcat_context_init(&auto_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

        bobcat::test_util::SplitMix64 h0_rng(0x2026122350323548ULL);
        uint32_t false_accepts = 0u;
        alignas(64) int16_t h0_data[64];
        alignas(64) int16_t h0_ref[32];
        uint8_t h0_out[2]{};
        bobcat_soft_result_t h0_rep{};
        for (uint32_t f = 0u; f < 100000u; ++f) {
            for (uint32_t i = 0u; i < 64u; ++i) {
                const uint64_t r = h0_rng.next();
                const int32_t mag = static_cast<int32_t>((r >> 8u) % 1800ULL) + 1;
                h0_data[i] = static_cast<int16_t>(((r & 1ULL) != 0ULL) ? -mag : mag);
            }
            for (uint32_t i = 0u; i < 32u; ++i) {
                const uint64_t r = h0_rng.next();
                const int32_t mag = static_cast<int32_t>((r >> 8u) % 1800ULL) + 1;
                h0_ref[i] = static_cast<int16_t>(((r & 1ULL) != 0ULL) ? -mag : mag);
            }
            const bobcat_verify_policy_t *pol = ((f & 1u) == 0u) ? &pol_b8 : &pol_b10;
            bobcat_rx_t rx{ pol, bobcat_llr_i16(h0_data, 64u), bobcat_llr_i16(h0_ref, 32u) };
            if (bobcat_golay_short_decode_soft(&auto_ctx, &p25_params, &rx, { wsp, ws_req }, { h0_out, 2u }, &h0_rep) == BOBCAT_OK) {
                ++false_accepts;
            }
        }
        CHECK(false_accepts == 0u);

        uint8_t tx_msg[2] = { 0x29u, 0x35u };
        uint8_t tx_cw[8]{};
        CHECK(bobcat_golay_short_encode(&auto_ctx, &p25_params, { tx_msg, 2u }, { wsp, ws_req }, { tx_cw, 8u }) == BOBCAT_OK);
        for (uint32_t i = 0u; i < 32u; ++i) {
            h0_ref[i] = 1400;
        }
        uint32_t sig_ok = 0u;
        for (uint32_t f = 0u; f < 128u; ++f) {
            for (uint32_t i = 0u; i < 64u; ++i) {
                const uint32_t bit = (static_cast<uint32_t>(tx_cw[i >> 3u]) >> (7u - (i & 7u))) & 1u;
                const int32_t noise = static_cast<int32_t>(h0_rng.next() % 1101ULL) - 550;
                h0_data[i] = static_cast<int16_t>((bit != 0u ? -900 : 900) + noise);
            }
            bobcat_rx_t rx{ &pol_b10, bobcat_llr_i16(h0_data, 64u), bobcat_llr_i16(h0_ref, 32u) };
            uint8_t rx_msg[2]{};
            bobcat_soft_result_t srep{};
            if (bobcat_golay_short_decode_soft(&auto_ctx, &p25_params, &rx, { wsp, ws_req }, { rx_msg, 2u }, &srep) == BOBCAT_OK) {
                CHECK(std::memcmp(rx_msg, tx_msg, 2u) == 0);
                CHECK((srep.verify.flags & BOBCAT_V_CALIBRATED) != 0u);
                ++sig_ok;
            }
        }
        CHECK(sig_ok >= 120u);
    }

    std::printf("PASS: test_golay_differential (%zu active ISAs bit-exact across 4,096 cases + 64-thread shared context)\n",
                active_ctxs.size());
    return 0;
}
