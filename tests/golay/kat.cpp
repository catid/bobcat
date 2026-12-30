/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Section 3.3 smoke KATs, 45,056 golden cases, PROT_READ traps & Section 5.4 dB gains
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "verify/cell_registry.hpp"
#include "core/dispatch.hpp"
#include "golay/internal.hpp"
#include "golay/kernels.hpp"
#include "../verify/prng_sha256.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace {

static bobcat_golay_short_params_t make_params(
    uint32_t profile, uint32_t alg = BOBCAT_SHORT_ML, uint32_t uap = 0u, uint32_t flags = 0u) noexcept {
    bobcat_golay_short_params_t p{};
    p.profile = profile;
    p.algorithm = alg;
    p.uap = uap;
    p.flags = flags;
    return p;
}

static void make_consistent_policy(double sigma2, bobcat_verify_policy_t *pol, bobcat_channel_model_t *ch) noexcept {
    bobcat_verify_policy_init(pol);
    uint64_t s_q20 = static_cast<uint64_t>(std::llround(sigma2 * static_cast<double>(1ULL << 20u)));
    if (s_q20 < 1ULL) { s_q20 = 1ULL; }
    if (s_q20 > 0x7FFFFFFFULL) { s_q20 = 0x7FFFFFFFULL; }
    const uint64_t num = (1ULL << 40u);
    const uint64_t den = 2ULL * s_q20;
    uint64_t e_q20 = (num + (den >> 1u)) / den;
    if (e_q20 < 1ULL) { e_q20 = 1ULL; }
    if (ch != nullptr) { ch->sigma2_q20 = static_cast<uint32_t>(s_q20); }
    pol->es_n0_q20 = static_cast<uint32_t>(e_q20);
}

static double find_fer01_crossing_db(
    const bobcat_context_t &ctx,
    const bobcat_golay_short_params_t &p,
    const bobcat::golay::ProfileGeometry &geom,
    bobcat_rw_t ws,
    bool soft_mode,
    bool k_proposal_only) {
    const double rate = static_cast<double>(geom.data_bits) / static_cast<double>(geom.obs_bits);
    const double es_n0_ref = std::pow(10.0, 6.0 / 10.0); // +6 dB clean acquisition reference
    const double sigma_ref = std::sqrt(0.5 / es_n0_ref);
    bobcat_verify_policy_t pol_ref{};
    bobcat_channel_model_t ch_ref{};
    make_consistent_policy(0.5 / es_n0_ref, &pol_ref, &ch_ref);

    uint8_t d_in[8]{};
    if (p.profile == BOBCAT_SHORT_P25_NID) {
        d_in[0] = 0x29u; d_in[1] = 0x35u; // NAC=0x293, DUID=5 (legal)
    } else {
        for (uint32_t b = 0u; b < geom.data_bytes; ++b) {
            d_in[b] = static_cast<uint8_t>(0xA5u ^ (b * 0x3Cu));
        }
        const uint32_t rem = geom.data_bits & 7u;
        if (rem != 0u) {
            d_in[geom.data_bytes - 1u] &= static_cast<uint8_t>(~((1u << (8u - rem)) - 1u));
        }
    }
    uint8_t cw[8]{};
    if (bobcat_golay_short_encode(&ctx, &p, { d_in, geom.data_bytes }, ws, { cw, geom.obs_bytes }) != BOBCAT_OK) {
        return 999.0;
    }

    uint8_t zero_ref_bits[16]{};
    static constexpr uint32_t kFrames = 2500u;
    double prev_db = -2.0;
    double prev_fer = 1.0;

    for (int step = 0; step <= 56; ++step) {
        const double eb_n0_db = -2.0 + 0.25 * static_cast<double>(step);
        const double es_n0 = rate * std::pow(10.0, eb_n0_db / 10.0);
        const double sigma2 = 0.5 / es_n0;
        const double sigma = std::sqrt(sigma2);

        bobcat_verify_policy_t pol{};
        bobcat_channel_model_t ch{};
        make_consistent_policy(sigma2, &pol, &ch);
        pol.fa_bits = 20u;
        pol.odds_bits = 0u;

        uint32_t errs = 0u;
        for (uint32_t f = 0u; f < kFrames; ++f) {
            bobcat::test_util::SplitMix64 rng(
                bobcat::test_util::b1_trial_seed("m1_snr", "short", static_cast<int32_t>(p.profile * 1000u + step), "calibrate", f));
            alignas(64) int16_t q12_data[64];
            alignas(64) int16_t q8_data[64];
            alignas(64) int16_t q12_ref[128];
            alignas(64) int16_t q8_ref[128];

            bobcat::test_util::sample_awgn_q12(rng, cw, geom.obs_bits, 1.0, sigma, q12_data);
            bobcat_quantize(&ctx, &ch, { q12_data, geom.obs_bits * 2u }, 16u, { q8_data, geom.obs_bits * 2u });

            bobcat::test_util::sample_awgn_q12(rng, zero_ref_bits, 128u, 1.0, sigma_ref, q12_ref);
            bobcat_quantize(&ctx, &ch_ref, { q12_ref, 256u }, 16u, { q8_ref, 256u });

            bool sync_ok = true;
            if (p.profile == BOBCAT_SHORT_POCSAG31 || p.profile == BOBCAT_SHORT_POCSAG32) {
                uint32_t negs = 0u;
                for (uint32_t i = 0u; i < 32u; ++i) {
                    if (q8_ref[i] < 0) { ++negs; }
                }
                sync_ok = (negs <= 2u);
            }

            if (!soft_mode) {
                if (!sync_ok) {
                    ++errs;
                    continue;
                }
                uint8_t rx_hard[8]{};
                for (uint32_t i = 0u; i < geom.obs_bits; ++i) {
                    if (q8_data[i] < 0) {
                        rx_hard[i >> 3u] = static_cast<uint8_t>(rx_hard[i >> 3u] | (1u << (7u - (i & 7u))));
                    }
                }
                uint8_t out_d[8]{};
                bobcat_hard_result_t rep{};
                if (bobcat_golay_short_decode(&ctx, &p, { rx_hard, geom.obs_bytes }, ws, { out_d, geom.data_bytes }, &rep) != BOBCAT_OK ||
                    std::memcmp(out_d, d_in, geom.data_bytes) != 0) {
                    ++errs;
                }
            } else if (k_proposal_only) {
                const bobcat::golay::GolayKernelTable *tbl = bobcat::golay::select_golay_kernels(ctx.active_isa);
                bobcat::ArenaCursor arena{};
                bobcat::ArenaCursor::init(&arena, ws);
                bobcat_candidate_t cands[64]{};
                bobcat::golay::SoftProposalOutput prop{};
                bobcat_verify_policy_t kpol = pol;
                kpol.tail_mode = BOBCAT_TAIL_CELL; // proposal-only skip tail cost
                if (bobcat::golay::short_propose_soft_profile(
                        *tbl, p, kpol, geom, q8_data, 0, 0, geom.mandatory_checks, 0u, arena, cands, &prop) != BOBCAT_OK ||
                    prop.best_disagree_q8 == prop.second_disagree_q8 ||
                    std::memcmp(prop.best_data_msb, d_in, geom.data_bytes) != 0) {
                    ++errs;
                }
            } else {
                bobcat_rx_t rx{};
                rx.policy = &pol;
                rx.data = { q8_data, geom.obs_bits, 16u };
                rx.reference = { q8_ref, 128u, 16u };
                uint8_t out_d[8]{};
                bobcat_soft_result_t rep{};
                if (bobcat_golay_short_decode_soft(&ctx, &p, &rx, ws, { out_d, geom.data_bytes }, &rep) != BOBCAT_OK ||
                    std::memcmp(out_d, d_in, geom.data_bytes) != 0) {
                    ++errs;
                }
            }
        }

        const double fer = static_cast<double>(errs) / static_cast<double>(kFrames);
        if (fer <= 0.01) {
            if (step == 0 || prev_fer <= 0.01) {
                return eb_n0_db;
            }
            const double l_prev = std::log10(std::max(prev_fer, 1.0e-5));
            const double l_cur = std::log10(std::max(fer, 1.0e-5));
            const double frac = (l_prev - (-2.0)) / (l_prev - l_cur);
            return prev_db + frac * (eb_n0_db - prev_db);
        }
        prev_db = eb_n0_db;
        prev_fer = fer;
    }
    return 99.0;
}

} // namespace

int main() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    std::vector<uint8_t> ws_vec(bobcat::golay::kGolayShortWorkspaceBytes + 128u, 0u);
    uint8_t *ws64 = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});
    const bobcat_rw_t ws = { ws64, bobcat::golay::kGolayShortWorkspaceBytes };

    // 1. Exact Section 3.3 Smoke Vectors
    {
        // M17: m = 1 -> 0018eb
        const bobcat_golay_short_params_t p = make_params(BOBCAT_SHORT_M17);
        size_t qbytes = 0u;
        CHECK(bobcat_golay_short_workspace_bytes(&p, &qbytes) == BOBCAT_OK);
        CHECK(qbytes == 524288u);

        const uint8_t d[2] = { 0x00u, 0x10u };
        uint8_t cw[4] = { 0xEEu, 0xEEu, 0xEEu, 0xEEu };
        CHECK(bobcat_golay_short_encode(&ctx, &p, { d, 2u }, ws, { cw, 4u }) == BOBCAT_OK);
        CHECK(cw[0] == 0x00u && cw[1] == 0x18u && cw[2] == 0xEBu && cw[3] == 0xEEu); // trailing byte untouched!

        // BT15: first unit bit followed by 9 zero bits -> check bits 11010 (1000000000_11010_0 = 0x8034)
        const bobcat_golay_short_params_t p_bt = make_params(BOBCAT_SHORT_BT15);
        const uint8_t d_bt[2] = { 0x80u, 0x00u };
        uint8_t cw_bt[2]{};
        CHECK(bobcat_golay_short_encode(&ctx, &p_bt, { d_bt, 2u }, ws, { cw_bt, 2u }) == BOBCAT_OK);
        CHECK(cw_bt[0] == 0x80u && cw_bt[1] == 0x34u);

        // DMR_QR16: m = 1 -> 0273 (7-bit m=1 MSB-packed in 1 byte is 0x02)
        const bobcat_golay_short_params_t p_dmr = make_params(BOBCAT_SHORT_DMR_QR16);
        const uint8_t d_dmr[1] = { 0x02u };
        uint8_t cw_dmr[2]{};
        CHECK(bobcat_golay_short_encode(&ctx, &p_dmr, { d_dmr, 1u }, ws, { cw_dmr, 2u }) == BOBCAT_OK);
        CHECK(cw_dmr[0] == 0x02u && cw_dmr[1] == 0x73u);
    }

    // 2. Hardware mprotect(PROT_READ) VTC write-trap & Section 7.5 adversarial negative matrix
    {
        const size_t page_sz = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        void *ro_page = mmap(nullptr, page_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(ro_page != MAP_FAILED);
        std::memset(ro_page, 0x77, page_sz);
        CHECK(mprotect(ro_page, page_sz, PROT_READ) == 0);
        auto *ro_rep = reinterpret_cast<bobcat_soft_result_t *>(static_cast<uint8_t *>(ro_page) + 64u);
        auto *ro_hrep = reinterpret_cast<bobcat_hard_result_t *>(static_cast<uint8_t *>(ro_page) + 64u);

        bobcat_golay_short_params_t p = make_params(BOBCAT_SHORT_M17);
        const uint8_t d_valid[2] = { 0x12u, 0x30u };
        uint8_t cw_valid[3]{};
        CHECK(bobcat_golay_short_encode(&ctx, &p, { d_valid, 2u }, ws, { cw_valid, 3u }) == BOBCAT_OK);

        // Workspace 1 byte short (524287) and unaligned (offsets 1..63) pointing outputs at PROT_READ
        CHECK(bobcat_golay_short_encode(&ctx, &p, { d_valid, 2u }, { ws64, 524287u }, { ro_page, 16u }) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
        CHECK(bobcat_golay_short_decode(&ctx, &p, { cw_valid, 3u }, { ws64, 524287u }, { ro_page, 16u },
                                        ro_hrep) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
        for (size_t off = 1u; off < 64u; ++off) {
            CHECK(bobcat_golay_short_encode(&ctx, &p, { d_valid, 2u }, { ws64 + off, 524288u }, { ro_page, 16u }) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
        }

        // Dirty trailing bits on M17 encode (low 4 bits of byte 1 nonzero) & POCSAG31 decode (low bit nonzero)
        const uint8_t d_dirty[2] = { 0x12u, 0x31u };
        CHECK(bobcat_golay_short_encode(&ctx, &p, { d_dirty, 2u }, ws, { ro_page, 16u }) == BOBCAT_ERR_INVALID_ARG);

        const bobcat_golay_short_params_t p_poc31 = make_params(BOBCAT_SHORT_POCSAG31);
        const uint8_t rx_poc31_dirty[4] = { 0u, 0u, 0u, 1u };
        CHECK(bobcat_golay_short_decode(&ctx, &p_poc31, { rx_poc31_dirty, 4u }, ws, { ro_page, 16u },
                                        ro_hrep) == BOBCAT_ERR_INVALID_ARG);

        // TC63 dirty fill bit (LSB 1) & swapped parity complement must fail without writing to PROT_READ
        const bobcat_golay_short_params_t p_tc = make_params(BOBCAT_SHORT_TC63);
        const uint8_t d_tc[7] = { 0, 0, 0, 0, 0, 0, 0 };
        uint8_t cw_tc[8]{};
        CHECK(bobcat_golay_short_encode(&ctx, &p_tc, { d_tc, 7u }, ws, { cw_tc, 8u }) == BOBCAT_OK);
        CHECK(cw_tc[7] == 0xFEu); // 7 complemented zero check bits (0x7F << 1) + 0 fill
        uint8_t bad_tc_fill[8];
        std::memcpy(bad_tc_fill, cw_tc, 8u);
        bad_tc_fill[7] |= 1u; // dirty hard fill bit
        CHECK(bobcat_golay_short_decode(&ctx, &p_tc, { bad_tc_fill, 8u }, ws, { ro_page, 16u },
                                        ro_hrep) == BOBCAT_ERR_UNCORRECTABLE);
        uint8_t bad_tc_wt2[8];
        std::memcpy(bad_tc_wt2, cw_tc, 8u);
        bad_tc_wt2[0] ^= 0xC0u; // 2-bit error (syndrome 0x03) -> uncorrectable
        CHECK(bobcat_golay_short_decode(&ctx, &p_tc, { bad_tc_wt2, 8u }, ws, { ro_page, 16u },
                                        ro_hrep) == BOBCAT_ERR_UNCORRECTABLE);

        // P25_NID reserved DUIDs {1,2,4,6,8,9,11,13,14} & inconsistent hard flag
        const bobcat_golay_short_params_t p_p25 = make_params(BOBCAT_SHORT_P25_NID);
        static const uint8_t kBadDuids[9] = { 1, 2, 4, 6, 8, 9, 11, 13, 14 };
        for (uint8_t bd : kBadDuids) {
            const uint8_t d_bad[2] = { 0x29u, static_cast<uint8_t>(0x30u | bd) };
            CHECK(bobcat_golay_short_encode(&ctx, &p_p25, { d_bad, 2u }, ws, { ro_page, 16u }) == BOBCAT_ERR_INVALID_ARG);
        }
        const uint8_t d_p25_ok[2] = { 0x29u, 0x35u }; // DUID 5 -> flag 1
        uint8_t cw_p25[8]{};
        CHECK(bobcat_golay_short_encode(&ctx, &p_p25, { d_p25_ok, 2u }, ws, { cw_p25, 8u }) == BOBCAT_OK);
        CHECK((cw_p25[7] & 1u) == 1u);
        // B-4: Bit 63 is part of the 64-bit P25_NID codeword (d_min >= 23, radius 11): 1-bit flip recovers cleanly!
        cw_p25[7] ^= 1u;
        {
            uint8_t p25_rec[2]{};
            bobcat_hard_result_t p25_hrep{};
            CHECK(bobcat_golay_short_decode(&ctx, &p_p25, { cw_p25, 8u }, ws, { p25_rec, 2u }, &p25_hrep) == BOBCAT_OK);
            CHECK(p25_rec[0] == d_p25_ok[0] && p25_rec[1] == d_p25_ok[1] && p25_hrep.corrected == 1u);
        }
        // Weight-12 error exceeds radius-11 BDD and rejects without touching PROT_READ:
        cw_p25[0] ^= 0xFFu;
        cw_p25[1] ^= 0x70u;
        CHECK(bobcat_golay_short_decode(&ctx, &p_p25, { cw_p25, 8u }, ws, { ro_page, 16u },
                                        ro_hrep) == BOBCAT_ERR_UNCORRECTABLE);

        // BT_HEC wrong UAP rejection & UAP domain checks
        const bobcat_golay_short_params_t p_hec_47 = make_params(BOBCAT_SHORT_BT_HEC, BOBCAT_SHORT_ML, 0x47u);
        const bobcat_golay_short_params_t p_hec_48 = make_params(BOBCAT_SHORT_BT_HEC, BOBCAT_SHORT_ML, 0x48u);
        uint8_t cw_hec[7]{};
        const uint8_t d_hec[2] = { 0x12u, 0x40u };
        CHECK(bobcat_golay_short_encode(&ctx, &p_hec_47, { d_hec, 2u }, ws, { cw_hec, 7u }) == BOBCAT_OK);
        CHECK(bobcat_golay_short_decode(&ctx, &p_hec_48, { cw_hec, 7u }, ws, { ro_page, 16u },
                                        ro_hrep) == BOBCAT_ERR_UNCORRECTABLE);
        bobcat_golay_short_params_t p_bad_uap = make_params(BOBCAT_SHORT_M17, BOBCAT_SHORT_ML, 1u);
        CHECK(bobcat_golay_short_workspace_bytes(&p_bad_uap, static_cast<size_t *>(ro_page)) == BOBCAT_ERR_INVALID_ARG);
        p_bad_uap = make_params(BOBCAT_SHORT_BT_HEC, BOBCAT_SHORT_ML, 256u);
        CHECK(bobcat_golay_short_workspace_bytes(&p_bad_uap, static_cast<size_t *>(ro_page)) == BOBCAT_ERR_INVALID_ARG);

        // Soft rejection tests pointing data & report at PROT_READ page:
        // (a) All-zero tie on M17 with strong reference
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        int8_t zero_llrs[32]{};
        int8_t strong_ref[64];
        std::memset(strong_ref, 127, sizeof(strong_ref));
        bobcat_rx_t rx{};
        rx.policy = &pol;
        rx.data = { zero_llrs, 24u, 8u };
        rx.reference = { strong_ref, 64u, 8u };
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p, &rx, ws, { ro_page, 16u },
                                             ro_rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);

        // (b) POCSAG32 near-sync rejection (3 negative disagreements in first 32 reference symbols)
        const bobcat_golay_short_params_t p_poc32 = make_params(BOBCAT_SHORT_POCSAG32);
        int8_t clean_poc32[32];
        std::memset(clean_poc32, 127, sizeof(clean_poc32)); // all-zero codeword is valid!
        int8_t near_sync_ref[64];
        std::memset(near_sync_ref, 127, sizeof(near_sync_ref));
        near_sync_ref[3] = -10;
        near_sync_ref[11] = -10;
        near_sync_ref[27] = -10; // 3 hard disagreements -> must fail SYNC!
        rx.data = { clean_poc32, 32u, 8u };
        rx.reference = { near_sync_ref, 64u, 8u };
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p_poc32, &rx, ws, { ro_page, 16u },
                                             ro_rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);

        // With 2 hard disagreements, POCSAG32 sync MUST pass!
        near_sync_ref[27] = 10;
        uint8_t dec_poc[3]{ 0xFF, 0xFF, 0xFF };
        bobcat_soft_result_t rep_poc{};
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p_poc32, &rx, ws, { dec_poc, 3u }, &rep_poc) == BOBCAT_OK);
        CHECK(dec_poc[0] == 0u && dec_poc[1] == 0u && dec_poc[2] == 0u && rep_poc.verify.accepted == 1u);

        // (c) Missing required check (BOBCAT_CHECK_TRACK) must reject without writing to PROT_READ
        bobcat_verify_policy_t pol_trk = pol;
        pol_trk.required_checks |= BOBCAT_CHECK_TRACK;
        rx.policy = &pol_trk;
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p_poc32, &rx, ws, { ro_page, 16u },
                                             ro_rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);

        // (d) Valid M17 TAIL_CELL calibration ID succeeds on M17 and rejects on POCSAG32
        bobcat_verify_policy_t pol_cell = pol;
        pol_cell.model = BOBCAT_MODEL_SIGN;
        pol_cell.tail_mode = BOBCAT_TAIL_CELL;
        pol_cell.fa_bits = 20u;
        pol_cell.odds_bits = 10u;
        pol_cell.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
            bobcat::verify::make_golay_short_cell_tag(p.profile, p.algorithm), &pol_cell);
        CHECK(pol_cell.calibration_id != 0u);
        int16_t clean_m17[24];
        int8_t clean_m17_q3[24];
        int16_t strong_ref16[32];
        for (uint32_t i = 0u; i < 24u; ++i) {
            const bool one = (((cw_valid[i >> 3u] >> (7u - (i & 7u))) & 1u) != 0u);
            clean_m17[i] = one ? int16_t{-2400} : int16_t{2400};
            clean_m17_q3[i] = one ? int8_t{-100} : int8_t{100};
        }
        for (uint32_t i = 0u; i < 32u; ++i) strong_ref16[i] = 2800;
        rx.policy = &pol_cell;
        // R3-P0-03: 8-bit Q3 LLRs MUST fail closed with BOBCAT_ERR_CALIBRATION under BOBCAT_TAIL_CELL!
        rx.data = { clean_m17_q3, 24u, 8u };
        rx.reference = { strong_ref16, 32u, 16u };
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p, &rx, ws, { ro_page, 16u },
                                             ro_rep) == BOBCAT_ERR_CALIBRATION);
        rx.data = { clean_m17, 24u, 16u };
        rx.reference = { strong_ref, 32u, 8u };
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p, &rx, ws, { ro_page, 16u },
                                             ro_rep) == BOBCAT_ERR_CALIBRATION);
        // Calibrated 16-bit Q8 data + 16-bit Q8 reference at >= min_es_n0_q20 succeeds:
        rx.data = { clean_m17, 24u, 16u };
        rx.reference = { strong_ref16, 32u, 16u };
        uint8_t dec_m17[2]{};
        bobcat_soft_result_t rep_m17{};
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p, &rx, ws, { dec_m17, 2u }, &rep_m17) == BOBCAT_OK);
        CHECK(dec_m17[0] == d_valid[0] && dec_m17[1] == d_valid[1]);
        CHECK((rep_m17.verify.flags & BOBCAT_V_CALIBRATED) != 0u);
        int16_t clean_poc32_neg[32]{};
        rx.data = { clean_poc32_neg, 32u, 16u };
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p_poc32, &rx, ws, { ro_page, 16u },
                                             ro_rep) == BOBCAT_ERR_CALIBRATION);
        // R2-P0-01: BT_HEC calibrated at uap=0x47 MUST reject uap=0x48 under BOBCAT_TAIL_CELL!
        bobcat_golay_short_params_t p_bt47{ BOBCAT_SHORT_BT_HEC, BOBCAT_SHORT_ML, 0x47u, 0u, 0u, 0ULL };
        bobcat_golay_short_params_t p_bt48 = p_bt47;
        p_bt48.uap = 0x48u;
        bobcat_verify_policy_t pol_bt = pol_cell;
        pol_bt.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
            bobcat::verify::make_golay_short_cell_tag(p_bt47), &pol_bt);
        CHECK(pol_bt.calibration_id != 0u);
        int16_t clean_bt[54];
        for (int i = 0; i < 54; ++i) clean_bt[i] = 2400;
        rx.policy = &pol_bt;
        rx.data = { clean_bt, 54u, 16u };
        CHECK(bobcat_golay_short_decode_soft(&ctx, &p_bt48, &rx, ws, { ro_page, 16u },
                                             ro_rep) == BOBCAT_ERR_CALIBRATION);

        // (e) Rank 11: BOBCAT_SHORT_TC63 dirty 64th filler bit ignored iff p.uap == BOBCAT_TC63_IGNORE_FILLER
        {
            const uint8_t tc_msg[7] = { 0xDEu, 0xADu, 0xBEu, 0xEFu, 0xCAu, 0xFEu, 0x42u };
            uint8_t tc_cw[8] = {};
            const bobcat_golay_short_params_t p_tc_strict = make_params(BOBCAT_SHORT_TC63, BOBCAT_SHORT_ML, 0u, 0u);
            const bobcat_golay_short_params_t p_tc_ignore = make_params(BOBCAT_SHORT_TC63, BOBCAT_SHORT_ML, 0u, BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER);
            CHECK(bobcat_golay_short_encode(&ctx, &p_tc_strict, { tc_msg, 7u }, ws, { tc_cw, 8u }) == BOBCAT_OK);
            CHECK((tc_cw[7] & 0x01u) == 0u);

            // Corrupt 64th filler bit (bit 63 = LSB of byte 7)
            uint8_t tc_dirty[8];
            std::memcpy(tc_dirty, tc_cw, 8u);
            tc_dirty[7] |= 0x01u;

            uint8_t tc_dec[7] = {};
            bobcat_hard_result_t tc_hrep{};
            bobcat_soft_result_t tc_rep{};
            // Strict mode rejects dirty 64th filler bit on hard decode!
            CHECK(bobcat_golay_short_decode(&ctx, &p_tc_strict, { tc_dirty, 8u }, ws, { tc_dec, 7u }, &tc_hrep) == BOBCAT_ERR_UNCORRECTABLE);
            // BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER accepts cleanly with corrected == 0!
            CHECK(bobcat_golay_short_decode(&ctx, &p_tc_ignore, { tc_dirty, 8u }, ws, { tc_dec, 7u }, &tc_hrep) == BOBCAT_OK);
            CHECK(std::memcmp(tc_dec, tc_msg, 7u) == 0 && tc_hrep.corrected == 0u);

            // Soft decode with extreme adversarial LLR (-32000) on 64th filler bit under TAIL_ANALYTIC:
            int16_t tc_llrs[64];
            for (uint32_t i = 0u; i < 63u; ++i) {
                const uint32_t b = (tc_cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                tc_llrs[i] = (b != 0u) ? int16_t{-1600} : int16_t{1600};
            }
            tc_llrs[63] = int16_t{-32000}; // dirty bit-63 filler strongly asserting '1'
            bobcat_verify_policy_t tc_pol{};
            CHECK(bobcat_verify_policy_init(&tc_pol) == BOBCAT_OK);
            tc_pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
            tc_pol.odds_bits = 8u;
            bobcat_rx_t tc_rx = { &tc_pol, { tc_llrs, 64u, 16u }, { strong_ref, 32u, 8u } };

            // Strict uap = 0 rejects because bit 63 contributes 125 bits of disagreement against '0'
            CHECK(bobcat_golay_short_decode_soft(&ctx, &p_tc_strict, &tc_rx, ws, { ro_page, 7u }, ro_rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            // uap = BOBCAT_TC63_IGNORE_FILLER ignores bit 63 and recovers tc_msg with 0 corrected bits!
            std::memset(tc_dec, 0, sizeof(tc_dec));
            CHECK(bobcat_golay_short_decode_soft(&ctx, &p_tc_ignore, &tc_rx, ws, { tc_dec, 7u }, &tc_rep) == BOBCAT_OK);
            CHECK(std::memcmp(tc_dec, tc_msg, 7u) == 0 && tc_rep.corrected == 0u);

            // Invalid uap == 2 on TC63 fails closed with BOBCAT_ERR_INVALID_ARG
            const bobcat_golay_short_params_t p_tc_bad = make_params(BOBCAT_SHORT_TC63, BOBCAT_SHORT_ML, 2u);
            CHECK(bobcat_golay_short_decode(&ctx, &p_tc_bad, { tc_cw, 8u }, ws, { ro_page, 7u }, ro_hrep) == BOBCAT_ERR_INVALID_ARG);
        }

        CHECK(munmap(ro_page, page_sz) == 0);
    }

    // 3. 45,056 Golden Vectors (8,192 M17 + 4,096 each for the 9 other profiles)
    {
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        int8_t ref48[48];
        std::memset(ref48, 120, sizeof(ref48));

        static const uint8_t kLegalP25Duids[7] = { 0, 3, 5, 7, 10, 12, 15 };
        uint64_t total_golden = 0ULL;

        for (uint32_t prof = 1u; prof <= 10u; ++prof) {
            bobcat::golay::ProfileGeometry geom{};
            CHECK(bobcat::golay::get_profile_geometry(prof, &geom));
            const uint32_t count = (prof == BOBCAT_SHORT_M17) ? 8192u : 4096u;
            const uint32_t radius =
                (prof == BOBCAT_SHORT_M17 || prof == BOBCAT_SHORT_QR_FORMAT || prof == BOBCAT_SHORT_QR_VERSION) ? 3u :
                (prof == BOBCAT_SHORT_POCSAG31 || prof == BOBCAT_SHORT_POCSAG32 || prof == BOBCAT_SHORT_DMR_QR16) ? 2u :
                (prof == BOBCAT_SHORT_BT15 || prof == BOBCAT_SHORT_TC63) ? 1u :
                (prof == BOBCAT_SHORT_P25_NID) ? 11u : 18u;

            for (uint32_t tc = 0u; tc < count; ++tc) {
                ++total_golden;
                bobcat::test_util::SplitMix64 rng(
                    bobcat::test_util::b1_trial_seed("m1_golden", "short", static_cast<int32_t>(prof), "release", tc));
                const uint32_t alg = ((prof == BOBCAT_SHORT_POCSAG31 || prof == BOBCAT_SHORT_POCSAG32) && (tc & 1u) != 0u)
                    ? BOBCAT_SHORT_CHASE : BOBCAT_SHORT_ML;
                const uint32_t uap = (prof == BOBCAT_SHORT_BT_HEC) ? static_cast<uint32_t>(rng.next() & 0xFFULL) : 0u;
                const bobcat_golay_short_params_t p = make_params(prof, alg, uap);

                uint8_t d_in[8]{};
                for (uint32_t b = 0u; b < geom.data_bytes; ++b) {
                    d_in[b] = static_cast<uint8_t>(rng.next() & 0xFFULL);
                }
                const uint32_t rem = geom.data_bits & 7u;
                if (rem != 0u) {
                    d_in[geom.data_bytes - 1u] &= static_cast<uint8_t>(~((1u << (8u - rem)) - 1u));
                }
                if (prof == BOBCAT_SHORT_P25_NID) {
                    d_in[1] = static_cast<uint8_t>((d_in[1] & 0xF0u) | kLegalP25Duids[tc % 7u]);
                } else if (prof == BOBCAT_SHORT_QR_VERSION) {
                    d_in[0] = static_cast<uint8_t>((7u + (tc % 34u)) << 2u);
                }

                uint8_t cw[8]{};
                CHECK(bobcat_golay_short_encode(&ctx, &p, { d_in, geom.data_bytes }, ws, { cw, geom.obs_bytes }) == BOBCAT_OK);

                // Inject hard error within radius
                uint8_t rx_hard[8];
                std::memcpy(rx_hard, cw, geom.obs_bytes);
                uint32_t n_flip = static_cast<uint32_t>(tc % (radius + 1u));
                if (prof == BOBCAT_SHORT_BT_HEC) {
                    // Flip at most 1 bit per triple (up to 18 bits total!) so majority always recovers
                    for (uint32_t j = 0u; j < n_flip && j < 18u; ++j) {
                        const uint32_t pos = j * 3u + static_cast<uint32_t>(rng.next() % 3ULL);
                        rx_hard[pos >> 3u] ^= static_cast<uint8_t>(1u << (7u - (pos & 7u)));
                    }
                } else {
                    const uint32_t max_pos = (prof == BOBCAT_SHORT_TC63 || prof == BOBCAT_SHORT_P25_NID)
                        ? 63u : geom.obs_bits;
                    bool used[64]{};
                    for (uint32_t e = 0u; e < n_flip; ++e) {
                        uint32_t pos = static_cast<uint32_t>(rng.next() % max_pos);
                        while (used[pos]) { pos = (pos + 1u) % max_pos; }
                        used[pos] = true;
                        rx_hard[pos >> 3u] ^= static_cast<uint8_t>(1u << (7u - (pos & 7u)));
                    }
                }

                uint8_t d_hard[8]{};
                bobcat_hard_result_t rep_h{};
                CHECK(bobcat_golay_short_decode(&ctx, &p, { rx_hard, geom.obs_bytes }, ws, { d_hard, geom.data_bytes }, &rep_h) == BOBCAT_OK);
                CHECK(std::memcmp(d_hard, d_in, geom.data_bytes) == 0);
                CHECK(rep_h.corrected == n_flip);

                // Soft decode with moderate noise + 1..radius bit sign inversions
                int8_t llr8[64]{};
                for (uint32_t i = 0u; i < geom.obs_bits; ++i) {
                    const uint32_t cb = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    const uint32_t hb = (rx_hard[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    if (cb != hb) {
                        // Weak wrong-sign observation (recoverable by soft ML / Chase!)
                        llr8[i] = (cb == 0u) ? int8_t{-12} : int8_t{12};
                    } else {
                        llr8[i] = (cb == 0u) ? int8_t{96} : int8_t{-96};
                    }
                }
                if (tc == 3u) {
                    llr8[0] = (llr8[0] >= 0) ? int8_t{127} : int8_t{-128}; // test INT8_MIN clamp flag!
                }

                bobcat_rx_t rx{};
                rx.policy = &pol;
                rx.data = { llr8, geom.obs_bits, 8u };
                rx.reference = { ref48, 48u, 8u };
                uint8_t d_soft[8]{};
                bobcat_soft_result_t rep_s{};
                CHECK(bobcat_golay_short_decode_soft(&ctx, &p, &rx, ws, { d_soft, geom.data_bytes }, &rep_s) == BOBCAT_OK);
                CHECK(std::memcmp(d_soft, d_in, geom.data_bytes) == 0);
                CHECK(rep_s.verify.accepted == 1u);
                CHECK(rep_s.kind == (alg == BOBCAT_SHORT_ML ? BOBCAT_SOFT_ML_CONFIRMED : BOBCAT_SOFT_LIST_CONFIRMED));
                CHECK(rep_s.trials == (alg == BOBCAT_SHORT_ML ? 1u : 64u));
                if (tc == 3u && llr8[0] == -128) {
                    CHECK((rep_s.verify.flags & BOBCAT_V_CLAMPED) != 0u);
                }
            }
        }
        CHECK(total_golden == 45056ULL);
    }

    // 4. Section 5.4 AWGN Sensitivity dB Gain Verification at FER = 0.01
    {
        struct GainRow {
            uint32_t profile;
            const char *name;
            double min_k_db;
            double min_a_db;
        };
        static const GainRow kRows[7] = {
            { BOBCAT_SHORT_M17,      "M17",      1.80, 1.50 },
            { BOBCAT_SHORT_POCSAG32, "POCSAG32", 1.40, 1.00 },
            { BOBCAT_SHORT_BT15,     "BT15",     1.40, 1.00 },
            { BOBCAT_SHORT_TC63,     "TC63",     1.40, 1.00 },
            { BOBCAT_SHORT_BT_HEC,   "BT_HEC",   0.70, 0.50 },
            { BOBCAT_SHORT_DMR_QR16, "DMR_QR16", 0.70, 0.50 },
            { BOBCAT_SHORT_P25_NID,  "P25_NID",  0.70, 0.50 },
        };

        for (const auto &row : kRows) {
            bobcat::golay::ProfileGeometry geom{};
            CHECK(bobcat::golay::get_profile_geometry(row.profile, &geom));
            const bobcat_golay_short_params_t p = make_params(
                row.profile, BOBCAT_SHORT_ML, row.profile == BOBCAT_SHORT_BT_HEC ? 0x47u : 0u);
            const double hard_db = find_fer01_crossing_db(ctx, p, geom, ws, false, false);
            const double soft_k_db = find_fer01_crossing_db(ctx, p, geom, ws, true, true);
            const double soft_a_db = find_fer01_crossing_db(ctx, p, geom, ws, true, false);
            const double gain_k = hard_db - soft_k_db;
            const double gain_a = hard_db - soft_a_db;
            std::printf("  %-8s FER=0.01 Eb/N0: hard=%.2f dB, K=%.2f dB (gain +%.2f dB >= %.2f), A=%.2f dB (gain +%.2f dB >= %.2f)\n",
                        row.name, hard_db, soft_k_db, gain_k, row.min_k_db, soft_a_db, gain_a, row.min_a_db);
            CHECK(gain_k >= row.min_k_db);
            CHECK(gain_a >= row.min_a_db);
        }
    }

    std::printf("PASS: test_golay_kat (45,056 golden vectors, PROT_READ write traps & Section 5.4 dB gains)\n");
    return 0;
}
