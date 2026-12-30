/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — 18,000,000-trial H0 null-noise certification (L=1,2,64 x 2 models)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "verify/cell_registry.hpp"
#include "core/commit.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"
#include "prng_sha256.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace {

static constexpr uint64_t kTrialsPerCell = 3000000ULL;
static constexpr size_t kObsBits = 256u;
static constexpr size_t kObsBytes = kObsBits / 8u;
static constexpr size_t kRefDataBits = 128u;

struct GaussMagnitudeTable {
    uint16_t abs_q12[32768];

    void init(double sigma) noexcept {
        const double scale = sigma * std::sqrt(2.0);
        for (uint32_t u = 0u; u < 32768u; ++u) {
            const long double target = (static_cast<long double>(u) + 0.5L) / 32768.0L;
            long double lo = 0.0L;
            long double hi = 12.0L * static_cast<long double>(sigma);
            for (int iter = 0; iter < 64; ++iter) {
                const long double mid = 0.5L * (lo + hi);
                if (std::erfl(mid / static_cast<long double>(scale)) < target) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            const double val = static_cast<double>(0.5L * (lo + hi));
            const int16_t q12 = bobcat::test_util::round_q12_clamped(val);
            abs_q12[u] = static_cast<uint16_t>(q12 < 0 ? 0 : q12);
        }
    }
};

// Build 64 biorthogonal Reed-Muller RM(1, 5) codewords repeated to 256 bits (d_min = 128)
static void build_biorthogonal64_templates(uint8_t out_tmpls[64][kObsBytes]) noexcept {
    for (uint32_t c = 0u; c < 64u; ++c) {
        std::memset(out_tmpls[c], 0, kObsBytes);
        const uint32_t inv = c & 1u;
        const uint32_t mask = (c >> 1u) & 31u;
        for (uint32_t i = 0u; i < kObsBits; ++i) {
            const uint32_t coord = i & 31u;
            const uint32_t dot = static_cast<uint32_t>(__builtin_parity(coord & mask));
            const uint32_t bit = dot ^ inv;
            if (bit != 0u) {
                out_tmpls[c][i >> 3u] |= static_cast<uint8_t>(1u << (7u - (i & 7u)));
            }
        }
    }
}

static inline void draw_pure_noise_q12(
    bobcat::test_util::SplitMix64 &rng,
    const GaussMagnitudeTable &gtbl,
    int16_t *dst_q12,
    size_t count) noexcept {
    size_t i = 0u;
    while (i < count) {
        uint64_t r = rng.next();
        for (uint32_t k = 0u; k < 4u && i < count; ++k, ++i) {
            const uint16_t w = static_cast<uint16_t>(r & 0xFFFFu);
            r >>= 16u;
            const int32_t mag = static_cast<int32_t>(gtbl.abs_q12[w & 0x7FFFu]);
            const bool neg = ((w & 0x8000u) != 0u);
            dst_q12[i] = static_cast<int16_t>(neg ? -mag : mag);
        }
    }
}

struct CellSpec {
    const char *name;
    uint32_t model;
    uint32_t tail_mode;
    uint32_t calibration_id;
    uint32_t odds_bits;
    bobcat::verify::DecoderCellSpec decoder_spec;
    size_t l_cands;
    uint32_t log2_m;
};

static bool run_h1_positive_sanity(
    const bobcat_context_t *ctx,
    const bobcat::KernelTable &tbl,
    const uint8_t tmpls[64][kObsBytes],
    const CellSpec &spec) noexcept {
    bobcat_verify_policy_t pol{};
    if (bobcat_verify_policy_init(&pol) != BOBCAT_OK) {
        return false;
    }
    pol.model = spec.model;
    pol.tail_mode = spec.tail_mode;
    pol.calibration_id = spec.calibration_id;
    pol.fa_bits = 20u;
    pol.odds_bits = spec.odds_bits;
    pol.looks = 1u;
    if (spec.tail_mode == BOBCAT_TAIL_CELL && spec.decoder_spec.family != bobcat::verify::kFamilyStandalone) {
        (void)bobcat::verify::bind_calibrated_cell_at_floor(spec.decoder_spec, &pol);
    }

    size_t ws_req = 0u;
    if (bobcat_verify_workspace_bytes(spec.l_cands, &ws_req) != BOBCAT_OK) {
        return false;
    }
    alignas(64) uint8_t ws_buf[4608];
    uint8_t ref_zero[kObsBytes];
    std::memset(ref_zero, 0, sizeof(ref_zero));

    uint32_t accepted_ok = 0u;
    const uint32_t sig2_q20 = (spec.tail_mode == BOBCAT_TAIL_CELL && spec.decoder_spec.family != bobcat::verify::kFamilyStandalone)
        ? bobcat::verify::matched_sigma2_q20(pol.es_n0_q20)
        : 524288u;
    const bobcat_channel_model_t ch_sig{ sig2_q20 };
    const double sigma = std::sqrt(static_cast<double>(sig2_q20) / 1048576.0);

    for (uint64_t t = 0u; t < 64u; ++t) {
        const uint64_t seed = bobcat::test_util::b1_trial_seed("m0_h1_sanity", spec.name, 0, "train", t);
        bobcat::test_util::SplitMix64 rng(seed);
        const size_t tx_idx = static_cast<size_t>(t % spec.l_cands);

        alignas(64) int16_t data_q12[kObsBits];
        alignas(64) int16_t raw_q8[kObsBits];
        const size_t data_bits = (spec.model == BOBCAT_MODEL_SIGN) ? kObsBits : kRefDataBits;
        bobcat::test_util::sample_awgn_q12(rng, tmpls[tx_idx], data_bits, 1.0, sigma, data_q12);
        if (bobcat_quantize(
                ctx, &ch_sig,
                { data_q12, data_bits * sizeof(int16_t) },
                16u,
                { raw_q8, data_bits * sizeof(int16_t) }) != BOBCAT_OK) {
            return false;
        }

        int64_t ref_lo = 0;
        if (spec.model == BOBCAT_MODEL_REFERENCE) {
            alignas(64) int16_t ref_q12[kObsBits];
            alignas(64) int16_t ref_q8[kObsBits];
            bobcat::test_util::sample_awgn_q12(rng, ref_zero, kObsBits, 1.0, sigma, ref_q12);
            if (bobcat_quantize(
                    ctx, &ch_sig,
                    { ref_q12, kObsBits * sizeof(int16_t) },
                    16u,
                    { ref_q8, kObsBits * sizeof(int16_t) }) != BOBCAT_OK) {
                return false;
            }
            int64_t r_hi = 0, r_dis = 0;
            bobcat::verify::score_template_q8(tbl, ref_q8, ref_zero, kObsBits, 0u, &ref_lo, &r_hi, &r_dis);
        }

        struct Scored {
            int64_t lo;
            int64_t hi;
            size_t orig;
        };
        Scored sc[64];
        for (size_t c = 0u; c < spec.l_cands; ++c) {
            int64_t lo = 0, hi = 0, dis = 0;
            bobcat::verify::score_template_q8(tbl, raw_q8, tmpls[c], data_bits, spec.log2_m, &lo, &hi, &dis);
            if (spec.model == BOBCAT_MODEL_REFERENCE) {
                const int64_t rel = -dis * 256 - static_cast<int64_t>(spec.log2_m) * 65536;
                sc[c] = { rel, rel, c };
            } else {
                sc[c] = { lo, hi, c };
            }
        }
        std::stable_sort(sc, sc + spec.l_cands, [](const Scored &a, const Scored &b) {
            return a.hi > b.hi;
        });

        bobcat_candidate_t list[64]{};
        for (size_t c = 0u; c < spec.l_cands; ++c) {
            list[c].log_mass_lo = sc[c].lo;
            list[c].log_mass_hi = sc[c].hi;
            list[c].index = static_cast<uint32_t>(c);
            list[c].checked = BOBCAT_CHECK_REENCODE;
            list[c].failed = 0u;
            list[c].residual_rank = 0u;
        }

        bobcat_evidence_t ev{};
        ev.flags = (spec.tail_mode == BOBCAT_TAIL_ANALYTIC) ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u;
        ev.reference_lo = ref_lo;
        ev.omitted_hi = BOBCAT_LOG_ZERO;

        bobcat_verify_result_t res{};
        const bobcat_status_t vst = (spec.tail_mode == BOBCAT_TAIL_CELL && spec.decoder_spec.family != bobcat::verify::kFamilyStandalone)
            ? bobcat::verify::evaluate_candidates(tbl, pol, ev, list, spec.l_cands, { ws_buf, ws_req }, &res, spec.decoder_spec, static_cast<uint32_t>(kObsBits))
            : bobcat_verify(ctx, &pol, &ev, list, spec.l_cands, { ws_buf, ws_req }, &res);
        if (vst != BOBCAT_OK) {
            return false;
        }
        if (res.accepted == 1u && sc[res.winner].orig == tx_idx) {
            ++accepted_ok;
        }
    }
    return accepted_ok >= 60u;
}

} // namespace

int main() {
    GaussMagnitudeTable gtbl{};
    gtbl.init(std::sqrt(0.5));

    uint8_t tmpls[64][kObsBytes];
    build_biorthogonal64_templates(tmpls);
    uint8_t ref_zero[kObsBytes];
    std::memset(ref_zero, 0, sizeof(ref_zero));

    bobcat_context_t ctx_val{};
    CHECK(bobcat_context_init(&ctx_val, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    const bobcat_context_t *ctx = &ctx_val;

    const bobcat::KernelTable *tbl = nullptr;
    CHECK(bobcat::validate_context(ctx, &tbl) == BOBCAT_OK);

    const bobcat::verify::DecoderCellSpec ref_vit_spec =
        bobcat::verify::make_viterbi_wava_cell_tag(7u, 32u, 0x4Fu, 0x6Du, 2u, BOBCAT_ZERO_TAIL, 0u, 1u, 1u, 1ULL, 0u);
    const uint32_t ref_vit_cid = bobcat::verify::find_calibrated_cell_id(
        ref_vit_spec, BOBCAT_MODEL_REFERENCE, 20u, 10u, 1u);
    CHECK(ref_vit_cid != 0u);

    // Verify R2-P0-02: standalone external bobcat_verify() strictly rejects BOBCAT_TAIL_CELL (for any list size 1..64)
    {
        const CellSpec ext_cell_l1{ "ext_cell_L1_rejected", BOBCAT_MODEL_SIGN, BOBCAT_TAIL_CELL, ref_vit_cid, 10u, bobcat::verify::kVerifyStandaloneCellTag, 1u, 0u };
        const CellSpec ext_cell_l64{ "ext_cell_L64_rejected", BOBCAT_MODEL_REFERENCE, BOBCAT_TAIL_CELL, ref_vit_cid, 10u, bobcat::verify::kVerifyStandaloneCellTag, 64u, 6u };
        CHECK(!run_h1_positive_sanity(ctx, *tbl, tmpls, ext_cell_l1));
        CHECK(!run_h1_positive_sanity(ctx, *tbl, tmpls, ext_cell_l64));
    }

    const CellSpec kCells[6] = {
        { "sign_L1",  BOBCAT_MODEL_SIGN,      BOBCAT_TAIL_ANALYTIC, 0u,          18u, bobcat::verify::kVerifyStandaloneCellTag, 1u,  0u },
        { "sign_L2",  BOBCAT_MODEL_SIGN,      BOBCAT_TAIL_ANALYTIC, 0u,          18u, bobcat::verify::kVerifyStandaloneCellTag, 2u,  1u },
        { "sign_L64", BOBCAT_MODEL_SIGN,      BOBCAT_TAIL_ANALYTIC, 0u,          18u, bobcat::verify::kVerifyStandaloneCellTag, 64u, 6u },
        { "ref_L2",   BOBCAT_MODEL_REFERENCE, BOBCAT_TAIL_CELL,     ref_vit_cid, 10u, ref_vit_spec,                             2u,  1u },
        { "ref_L4",   BOBCAT_MODEL_REFERENCE, BOBCAT_TAIL_CELL,     ref_vit_cid, 10u, ref_vit_spec,                             4u,  2u },
        { "ref_L64",  BOBCAT_MODEL_REFERENCE, BOBCAT_TAIL_CELL,     ref_vit_cid, 10u, ref_vit_spec,                             64u, 6u },
    };

    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned nthreads = (hw == 0u) ? 8u : (hw > 64u ? 64u : hw);

    for (size_t ci = 0u; ci < 6u; ++ci) {
        const CellSpec &spec = kCells[ci];
        // First confirm real H1 signals accept cleanly (>93% at Es/N0 = 0 dB over 256 bits)
        CHECK(run_h1_positive_sanity(ctx, *tbl, tmpls, spec));

        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.model = spec.model;
        pol.tail_mode = spec.tail_mode;
        pol.calibration_id = spec.calibration_id;
        pol.fa_bits = 20u;
        pol.odds_bits = spec.odds_bits;
        pol.looks = 1u;
        if (spec.tail_mode == BOBCAT_TAIL_CELL) {
            pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(spec.decoder_spec, &pol);
            CHECK(pol.calibration_id != 0u);
        }

        size_t ws_req = 0u;
        CHECK(bobcat_verify_workspace_bytes(spec.l_cands, &ws_req) == BOBCAT_OK);

        std::atomic<uint64_t> false_accepts{0ULL};
        std::atomic<uint64_t> status_errors{0ULL};
        std::atomic<uint64_t> unverified_mutations{0ULL};

        std::vector<std::thread> workers;
        workers.reserve(nthreads);

        for (unsigned tid = 0u; tid < nthreads; ++tid) {
            const uint64_t t_begin = (kTrialsPerCell * static_cast<uint64_t>(tid)) / static_cast<uint64_t>(nthreads);
            const uint64_t t_end = (kTrialsPerCell * static_cast<uint64_t>(tid + 1u)) / static_cast<uint64_t>(nthreads);

            workers.emplace_back([&, t_begin, t_end]() {
                alignas(64) uint8_t ws_buf[4608];
                alignas(64) int16_t data_q12[kObsBits];
                alignas(64) int16_t raw_q8[kObsBits];
                alignas(64) int16_t ref_q12[kObsBits];
                alignas(64) int16_t ref_q8[kObsBits];

                uint8_t sink_sentinel[16];
                std::memset(sink_sentinel, 0xA5, sizeof(sink_sentinel));
                const uint8_t staged_payload[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };

                const size_t data_bits = (spec.model == BOBCAT_MODEL_SIGN) ? kObsBits : kRefDataBits;

                uint64_t local_fa = 0ULL;
                uint64_t local_err = 0ULL;
                uint64_t local_mut = 0ULL;

                for (uint64_t trial = t_begin; trial < t_end; ++trial) {
                    const uint64_t seed = bobcat::test_util::b1_trial_seed(
                        "m0_null", spec.name, -9999, "release", trial);
                    bobcat::test_util::SplitMix64 rng(seed);

                    const bobcat_channel_model_t ch_h0{ (spec.tail_mode == BOBCAT_TAIL_CELL && spec.decoder_spec.family != bobcat::verify::kFamilyStandalone) ? bobcat::verify::matched_sigma2_q20(pol.es_n0_q20) : 524288u };
                    draw_pure_noise_q12(rng, gtbl, data_q12, data_bits);
                    if (bobcat_quantize(
                            ctx, &ch_h0,
                            { data_q12, data_bits * sizeof(int16_t) },
                            16u,
                            { raw_q8, data_bits * sizeof(int16_t) }) != BOBCAT_OK) {
                        ++local_err;
                        continue;
                    }

                    int64_t ref_lo = 0;
                    if (spec.model == BOBCAT_MODEL_REFERENCE) {
                        draw_pure_noise_q12(rng, gtbl, ref_q12, kObsBits);
                        if (bobcat_quantize(
                                ctx, &ch_h0,
                                { ref_q12, kObsBits * sizeof(int16_t) },
                                16u,
                                { ref_q8, kObsBits * sizeof(int16_t) }) != BOBCAT_OK) {
                            ++local_err;
                            continue;
                        }
                        int64_t r_hi = 0, r_dis = 0;
                        bobcat::verify::score_template_q8(
                            *tbl, ref_q8, ref_zero, kObsBits, 0u, &ref_lo, &r_hi, &r_dis);
                    }

                    int64_t scores_lo[64];
                    int64_t scores_hi[64];
                    for (size_t c = 0u; c < spec.l_cands; ++c) {
                        int64_t lo = 0, hi = 0, dis = 0;
                        bobcat::verify::score_template_q8(
                            *tbl, raw_q8, tmpls[c], data_bits, spec.log2_m, &lo, &hi, &dis);
                        if (spec.model == BOBCAT_MODEL_REFERENCE) {
                            const int64_t rel = -dis * 256 - static_cast<int64_t>(spec.log2_m) * 65536;
                            scores_lo[c] = rel;
                            scores_hi[c] = rel;
                        } else {
                            scores_lo[c] = lo;
                            scores_hi[c] = hi;
                        }
                    }

                    // Sort descending (note hi - lo is constant across c for fixed observations)
                    uint32_t order[64];
                    for (uint32_t c = 0u; c < spec.l_cands; ++c) {
                        order[c] = c;
                    }
                    if (spec.l_cands == 2u) {
                        if (scores_hi[1] > scores_hi[0]) {
                            order[0] = 1u;
                            order[1] = 0u;
                        }
                    } else if (spec.l_cands > 2u) {
                        std::sort(order, order + spec.l_cands, [&](uint32_t a, uint32_t b) {
                            return scores_hi[a] > scores_hi[b];
                        });
                    }

                    bobcat_candidate_t list[64]{};
                    for (size_t c = 0u; c < spec.l_cands; ++c) {
                        const uint32_t idx = order[c];
                        list[c].log_mass_lo = scores_lo[idx];
                        list[c].log_mass_hi = scores_hi[idx];
                        list[c].index = static_cast<uint32_t>(c);
                        list[c].checked = BOBCAT_CHECK_REENCODE;
                        list[c].failed = 0u;
                        list[c].residual_rank = 0u;
                    }

                    bobcat_evidence_t ev{};
                    ev.flags = (spec.tail_mode == BOBCAT_TAIL_ANALYTIC) ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u;
                    ev.reference_lo = ref_lo;
                    ev.omitted_hi = BOBCAT_LOG_ZERO;

                    bobcat_verify_result_t res{};
                    const bobcat_status_t vst = (spec.tail_mode == BOBCAT_TAIL_CELL)
                        ? bobcat::verify::evaluate_candidates(
                              *tbl, pol, ev, list, spec.l_cands, { ws_buf, ws_req }, &res,
                              spec.decoder_spec, static_cast<uint32_t>(kObsBits))
                        : bobcat_verify(ctx, &pol, &ev, list, spec.l_cands, { ws_buf, ws_req }, &res);
                    if (vst != BOBCAT_OK) {
                        ++local_err;
                        continue;
                    }

                    if (res.accepted != 0u) {
                        ++local_fa;
                    } else {
                        // Also verify VerifiedTicket minting refuses rejected results and sink stays untouched
                        bobcat::VerifiedTicket ticket{};
                        if (bobcat::VerifiedTicket::issue(
                                &ticket, staged_payload, sizeof(staged_payload), 1u, 1u, res)) {
                            ++local_mut;
                        }
                        bobcat_soft_result_t staged_rep{};
                        staged_rep.verify = res;
                        bobcat_soft_result_t dst_rep{};
                        if (ticket.commit_soft(
                                { sink_sentinel, sizeof(sink_sentinel) },
                                staged_payload, sizeof(staged_payload),
                                1u, 1u, staged_rep, &dst_rep) == BOBCAT_OK) {
                            ++local_mut;
                        }
                        for (size_t b = 0u; b < sizeof(sink_sentinel); ++b) {
                            if (sink_sentinel[b] != 0xA5u) {
                                ++local_mut;
                                break;
                            }
                        }
                    }
                }

                false_accepts.fetch_add(local_fa, std::memory_order_relaxed);
                status_errors.fetch_add(local_err, std::memory_order_relaxed);
                unverified_mutations.fetch_add(local_mut, std::memory_order_relaxed);
            });
        }

        for (auto &th : workers) {
            th.join();
        }

        CHECK(status_errors.load() == 0ULL);
        CHECK(unverified_mutations.load() == 0ULL);
        CHECK(false_accepts.load() == 0ULL);
        std::printf("  cell %-8s: 3,000,000 H0 trials -> 0 false accepts, 0 unverified commits\n", spec.name);
    }

    std::printf("test_verify_noise: PASS (18,000,000 independent H0 trials across 6 cells, 0 false accepts)\n");
    return 0;
}
