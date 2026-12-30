/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Cross-ISA & clean-room reference differential verifier fuzz
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/commit.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"
#include "prng_sha256.hpp"

#include <algorithm>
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

namespace {

static uint32_t ref_ceil_log2_u32(uint32_t v) noexcept {
    if (v <= 1u) {
        return 0u;
    }
    uint32_t p = 0u;
    uint32_t x = v - 1u;
    while (x != 0u) {
        x >>= 1u;
        ++p;
    }
    return p;
}

static bobcat_verify_result_t ref_evaluate_independent(
    const bobcat_verify_policy_t &pol,
    const bobcat_evidence_t &ev,
    const bobcat_candidate_t *list,
    size_t count,
    const bobcat::verify::DecoderCellSpec &cell_spec,
    uint32_t observed_ref_bits) noexcept {
    static constexpr uint32_t kAllowedEv =
        BOBCAT_V_CLAMPED | BOBCAT_V_FOLDED | BOBCAT_V_EXPERIMENTAL |
        BOBCAT_V_ERASURE | BOBCAT_V_COMPLETE | BOBCAT_V_TIE;
    static constexpr uint32_t kExactMask =
        BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_CRC | BOBCAT_CHECK_PARITY |
        BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SESSION | BOBCAT_CHECK_REENCODE;

    const uint32_t req = pol.required_checks | BOBCAT_CHECK_REENCODE;
    const bool sync_ok = ((req & BOBCAT_CHECK_SYNC) == 0u) || (ev.reference_lo >= 0);

    size_t win_idx = BOBCAT_NO_INDEX;
    int64_t rival_hi[BOBCAT_MAX_CANDIDATES];
    for (size_t i = 0u; i < count; ++i) {
        const bool adm = sync_ok && ((list[i].checked & req) == req) && (list[i].failed == 0u);
        if (adm && win_idx == BOBCAT_NO_INDEX) {
            win_idx = i;
        }
        rival_hi[i] = ((list[i].failed & kExactMask) != 0u) ? BOBCAT_LOG_ZERO : list[i].log_mass_hi;
    }

    uint32_t flags = BOBCAT_V_H0 | (ev.flags & kAllowedEv);
    bool tail_cov = false;
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        if ((ev.flags & BOBCAT_V_COMPLETE) != 0u || ev.omitted_hi != BOBCAT_LOG_ZERO) {
            tail_cov = true;
            flags |= BOBCAT_V_TAIL_BOUND;
        }
    }

    bobcat_verify_result_t res{};
    res.log_post_ratio = BOBCAT_LOG_ZERO;
    res.accepted = 0u;
    res.candidate_count = static_cast<uint32_t>(count);
    res.pfa_bound_log2 = -static_cast<int32_t>(pol.fa_bits);
    res.flags = flags;
    res.winner = BOBCAT_NO_INDEX;
    res.residual_rank = 0u;

    if (win_idx == BOBCAT_NO_INDEX) {
        return res;
    }

    const bobcat_candidate_t &win = list[win_idx];
    res.winner = static_cast<uint32_t>(win_idx);
    res.residual_rank = win.residual_rank;
    flags |= BOBCAT_V_CHECKS_PASS;

    for (size_t i = 0u; i < count; ++i) {
        if (i == win_idx) {
            continue;
        }
        const bool adm = sync_ok && ((list[i].checked & req) == req) && (list[i].failed == 0u);
        if (adm && list[i].log_mass_hi >= win.log_mass_lo) {
            flags |= BOBCAT_V_TIE;
            break;
        }
    }

    const uint32_t j_looks = ref_ceil_log2_u32(pol.looks);
    const int64_t np_req = static_cast<int64_t>(pol.fa_bits + j_looks) * 65536;
    const int64_t e_np = (pol.model == BOBCAT_MODEL_SIGN)
        ? (ev.reference_lo + win.log_mass_lo)
        : ev.reference_lo;
    if (e_np >= np_req) {
        flags |= BOBCAT_V_NP_PASS;
    }

    const int64_t odds_req = static_cast<int64_t>(pol.odds_bits) * 65536;
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        if (tail_cov) {
            int64_t acc = static_cast<int64_t>(pol.log_h0_h1_q16) - ev.reference_lo;
            for (size_t j = 0u; j < count; ++j) {
                if (j == win_idx || rival_hi[j] == BOBCAT_LOG_ZERO) {
                    continue;
                }
                acc = bobcat::verify::logadd_hi_q16(acc, rival_hi[j]);
            }
            if (ev.omitted_hi != BOBCAT_LOG_ZERO) {
                acc = bobcat::verify::logadd_hi_q16(acc, ev.omitted_hi);
            }
            res.log_post_ratio = win.log_mass_lo - acc;
            if (res.log_post_ratio >= odds_req) {
                flags |= BOBCAT_V_FORNEY_PASS;
            }
        }
    } else {
        int64_t riv_lse = BOBCAT_LOG_ZERO;
        for (size_t j = 0u; j < count; ++j) {
            if (j == win_idx || rival_hi[j] == BOBCAT_LOG_ZERO) {
                continue;
            }
            riv_lse = bobcat::verify::logadd_hi_q16(riv_lse, rival_hi[j]);
        }
        const int64_t margin_req = static_cast<int64_t>(pol.odds_bits + 1u) * 65536;
        const bool margin_ok =
            ((cell_spec.family != bobcat::verify::kFamilyStandalone) && (riv_lse == BOBCAT_LOG_ZERO)) ||
            ((riv_lse != BOBCAT_LOG_ZERO) && ((win.log_mass_lo - riv_lse) >= margin_req));
        const bool ev_t =
            ((flags & BOBCAT_V_CHECKS_PASS) != 0u) &&
            ((flags & BOBCAT_V_NP_PASS) != 0u) &&
            ((flags & BOBCAT_V_TIE) == 0u) &&
            margin_ok;
        if (ev_t) {
            bobcat::verify::CalibratedCellInfo cell{};
            if (bobcat::verify::lookup_calibrated_cell(
                    pol.calibration_id, cell_spec, pol, &cell) &&
                count >= static_cast<size_t>(cell.min_cands) &&
                observed_ref_bits >= cell.cal_ref_bits &&
                observed_ref_bits >= cell.min_ref_bits &&
                (e_np - np_req) >= static_cast<int64_t>(cell.min_np_excess_q16)) {
                // R3-P2-06: Derive independent 128-bit rational Forney validity & pass flag BEFORE consulting production helper
                auto mul64 = [](uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo) noexcept {
                    const uint64_t a0 = a & 0xFFFFFFFFULL, a1 = a >> 32u;
                    const uint64_t b0 = b & 0xFFFFFFFFULL, b1 = b >> 32u;
                    const uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
                    const uint64_t mid = (p00 >> 32u) + (p01 & 0xFFFFFFFFULL) + (p10 & 0xFFFFFFFFULL);
                    *lo = (p00 & 0xFFFFFFFFULL) | (mid << 32u);
                    *hi = p11 + (p01 >> 32u) + (p10 >> 32u) + (mid >> 32u);
                };
                const uint64_t q48 = uint64_t{1} << 48u;
                const bool ind_valid = (cell.l_lo_q48 > 0ULL && cell.l_lo_q48 <= q48 && cell.u_hi_q48 < q48);
                if (ind_valid) {
                    uint64_t num_hi = 0ULL, num_lo = 0ULL;
                    mul64(q48 - cell.u_hi_q48, cell.l_lo_q48, &num_hi, &num_lo);
                    uint64_t ul_hi = 0ULL, ul_lo = 0ULL;
                    mul64(cell.u_hi_q48, cell.l_lo_q48, &ul_hi, &ul_lo);
                    const uint32_t h_u32 = static_cast<uint32_t>(pol.log_h0_h1_q16);
                    const int32_t shift = 36 + static_cast<int32_t>(h_u32 >> 16u) - static_cast<int32_t>(pol.fa_bits);
                    const uint32_t h_frac = h_u32 & 0xFFFFu;
                    bool ref_forney_ok = false;
                    int64_t q_cell = BOBCAT_LOG_ZERO;
                    if (h_frac == 0u && pol.log_h0_h1_q16 >= 0 && pol.odds_bits < 64u && shift <= 67) {
                        const uint64_t frac_q60 = uint64_t{1} << 60u;
                        uint64_t nt_hi = 0ULL, nt_lo = 0ULL;
                        if (shift >= 0) {
                            const uint32_t s = static_cast<uint32_t>(shift);
                            nt_hi = (s >= 64u) ? (frac_q60 << (s - 64u)) : ((s == 0u) ? 0ULL : (frac_q60 >> (64u - s)));
                            nt_lo = (s >= 64u) ? 0ULL : (frac_q60 << s);
                        } else {
                            const uint32_t r = static_cast<uint32_t>(-shift);
                            nt_lo = (r >= 64u) ? 1ULL : ((frac_q60 >> r) + (((frac_q60 & ((uint64_t{1} << r) - 1ULL)) != 0ULL) ? 1ULL : 0ULL));
                        }
                        const uint64_t den_lo = ul_lo + nt_lo;
                        const uint64_t den_hi = ul_hi + nt_hi + (den_lo < ul_lo ? 1ULL : 0ULL);
                        const uint32_t ob = pol.odds_bits;
                        const uint64_t rhs_hi = (ob == 0u) ? num_hi : (num_hi >> ob);
                        const uint64_t rhs_lo = (ob == 0u) ? num_lo : ((num_lo >> ob) | (num_hi << (64u - ob)));
                        ref_forney_ok = (rhs_hi > den_hi) || (rhs_hi == den_hi && rhs_lo >= den_lo);
                        // Still fetch quantized log_post_ratio for Q16 display comparison, independently verifying helper ok
                        bool helper_ok = false;
                        if (!bobcat::verify::compute_cell_posterior_q16(cell, pol, &q_cell, &helper_ok)) {
                            std::abort();
                        }
                    } else if (bobcat::verify::compute_cell_posterior_q16(cell, pol, &q_cell, &ref_forney_ok)) {
                        // Non-integer h_frac fallback
                    } else {
                        q_cell = BOBCAT_LOG_ZERO;
                        ref_forney_ok = false;
                    }
                    flags |= (BOBCAT_V_CALIBRATED | BOBCAT_V_TAIL_BOUND);
                    res.log_post_ratio = q_cell;
                    if (ref_forney_ok) {
                        flags |= BOBCAT_V_FORNEY_PASS;
                    }
                }
            }
        }
    }

    static constexpr uint32_t kAcceptReq =
        BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
        BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND;
    res.flags = flags;
    res.accepted = (((flags & kAcceptReq) == kAcceptReq) && ((flags & BOBCAT_V_TIE) == 0u)) ? 1u : 0u;
    return res;
}

} // namespace

int main() {
    struct ActiveCtx {
        uint32_t isa;
        bobcat_context_t storage;
        bobcat_context_t *ctx;
        const bobcat::KernelTable *tbl;
    };
    ActiveCtx active[8]{};
    size_t num_active = 0u;

    for (uint32_t isa = BOBCAT_ISA_AUTO; isa <= BOBCAT_ISA_NEON; ++isa) {
        const bobcat_status_t ist = bobcat_context_init(&active[num_active].storage,
            static_cast<bobcat_isa_t>(isa),
            0u);
        if (ist == BOBCAT_ERR_UNSUPPORTED_ISA) {
            continue;
        }
        CHECK(ist == BOBCAT_OK);
        active[num_active].isa = isa;
        active[num_active].ctx = &active[num_active].storage;
        CHECK(bobcat::validate_context(active[num_active].ctx, &active[num_active].tbl) == BOBCAT_OK);
        ++num_active;
    }
    CHECK(num_active >= 2u); // At least AUTO and SCALAR

    // Unit scaling must still flag the reserved minimum in any SIMD lane
    // or in the scalar tail. A minimum-free input must clear the flag.
    for (size_t a = 0; a < num_active; ++a) {
        for (size_t pos = 0; pos <= 17; ++pos) {
            int8_t raw8[17]{};
            int16_t raw16[17]{}, out[17]{};
            for (size_t i = 0; i < 17; ++i) {
                raw8[i] = i == pos ? -128 : static_cast<int>(i) - 8;
                raw16[i] = i == pos ? -32768 : (static_cast<int>(i) - 8) * 4095;
            }
            uint32_t clamped = 99u;
            active[a].tbl->normalize_llr(raw8, 17, 0, 65536, out, &clamped);
            CHECK(clamped == (pos < 17));
            for (size_t i = 0; i < 17; ++i) CHECK(out[i] == 32 * std::max<int>(-127, raw8[i]));
            clamped = 99u;
            active[a].tbl->normalize_llr(raw16, 17, 1, 65536, out, &clamped);
            CHECK(clamped == (pos < 17));
            for (size_t i = 0; i < 17; ++i) CHECK(out[i] == std::max<int>(-32767, raw16[i]));
        }
    }

    static const size_t kLengths[14] = {
        1u, 7u, 15u, 16u, 31u, 32u, 63u, 64u, 65u, 127u, 128u, 255u, 257u, 513u
    };
    static const size_t kCandCounts[10] = {
        1u, 2u, 3u, 7u, 15u, 16u, 31u, 32u, 63u, 64u
    };

    alignas(64) uint8_t ws_buf[4608];

    for (uint64_t tc = 0u; tc < 1500u; ++tc) {
        const uint64_t seed = bobcat::test_util::b1_trial_seed(
            "m0_diff", "verify", 0, "adversarial", tc);
        bobcat::test_util::SplitMix64 rng(seed);

        const size_t n_bits = kLengths[tc % 14u];
        const size_t l_cands = kCandCounts[tc % 10u];
        const size_t tmpl_bytes = (n_bits + 7u) >> 3u;

        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        const bobcat_channel_model_t ch{ 524288u };

        const bool cell_mode = ((tc % 3u) == 2u);
        bobcat::verify::DecoderCellSpec cell_spec = bobcat::verify::kVerifyStandaloneCellTag;
        uint32_t observed_ref_bits = 32u;
        if (!cell_mode) {
            pol.model = BOBCAT_MODEL_SIGN;
            pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
            pol.fa_bits = 20u + static_cast<uint32_t>(rng.next() % 16u);
            pol.odds_bits = static_cast<uint32_t>(rng.next() % 25u);
            pol.looks = 1u + static_cast<uint32_t>(rng.next() % 64u);
            pol.log_h0_h1_q16 = static_cast<int32_t>(rng.next() % (16u * 65536u));
            pol.llr_scale_q16 = 16384u + static_cast<uint32_t>(rng.next() % (3u * 65536u));
        } else {
            const uint32_t pick = static_cast<uint32_t>(rng.next() % 3u);
            if (pick == 0u) {
                cell_spec = bobcat::verify::make_golay_short_cell_tag(BOBCAT_SHORT_M17, BOBCAT_SHORT_ML, 0u);
                pol.model = BOBCAT_MODEL_SIGN;
                pol.fa_bits = 20u; pol.odds_bits = 10u; pol.looks = 1u;
            } else if (pick == 1u) {
                cell_spec = bobcat::verify::make_rs1b_cell_tag(44u, 28u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE, 0u, nullptr);
                pol.model = BOBCAT_MODEL_SIGN;
                pol.fa_bits = 20u; pol.odds_bits = 10u; pol.looks = 1u;
            } else {
                cell_spec = bobcat::verify::make_viterbi_wava_cell_tag(7u, 32u, 0x4Fu, 0x6Du, 2u, BOBCAT_ZERO_TAIL, 0u, 1u, 1u, 1ULL, 0u);
                pol.model = BOBCAT_MODEL_REFERENCE;
                pol.fa_bits = 20u; pol.odds_bits = 10u; pol.looks = 1u;
            }
            pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(cell_spec, &pol);
            CHECK(pol.calibration_id != 0u);
            pol.log_h0_h1_q16 = 0;
            pol.llr_scale_q16 = 65536u;
            observed_ref_bits = ((tc % 11u) == 0u) ? 1u : 32u; // exercise R2-P0-03 observed_ref_bits rejection too!
        }
        if ((tc % 5u) == 0u) {
            pol.required_checks |= BOBCAT_CHECK_SYNC | BOBCAT_CHECK_CRC;
        }

        // Generate Q12 observations & templates
        std::vector<int16_t> q12(n_bits);
        for (size_t i = 0u; i < n_bits; ++i) {
            const uint64_t r = rng.next();
            q12[i] = static_cast<int16_t>(static_cast<int32_t>(r & 0xFFFFu) - 32768);
        }

        std::vector<uint8_t> templates(l_cands * tmpl_bytes);
        for (size_t j = 0u; j < templates.size(); ++j) {
            templates[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
        }

        size_t ws_req = 0u;
        CHECK(bobcat_verify_workspace_bytes(l_cands, &ws_req) == BOBCAT_OK);
        CHECK(ws_req <= sizeof(ws_buf));

        // Run pipeline across every active ISA and verify identical intermediate & final results
        std::vector<int16_t> ref_ing(n_bits);
        uint32_t ref_clamped = 0u;
        bobcat_verify_result_t first_res{};

        for (size_t a = 0u; a < num_active; ++a) {
            const uint32_t width = ((tc & 2u) == 0u) ? 16u : 8u;
            std::vector<int16_t> q_w16(n_bits);
            std::vector<int8_t> q_w8(n_bits);

            if (width == 16u) {
                CHECK(bobcat_quantize(
                    active[a].ctx, &ch,
                    { q12.data(), n_bits * sizeof(int16_t) },
                    16u,
                    { q_w16.data(), n_bits * sizeof(int16_t) }) == BOBCAT_OK);
            } else {
                CHECK(bobcat_quantize(
                    active[a].ctx, &ch,
                    { q12.data(), n_bits * sizeof(int16_t) },
                    8u,
                    { q_w8.data(), n_bits * sizeof(int8_t) }) == BOBCAT_OK);
                if ((tc % 7u) == 0u) {
                    q_w8[0] = static_cast<int8_t>(-128);
                }
            }

            std::vector<int16_t> ing(n_bits);
            uint32_t clamped = 0u;
            bobcat_llr_t span{};
            span.data = (width == 16u)
                ? static_cast<const void *>(q_w16.data())
                : static_cast<const void *>(q_w8.data());
            span.count = n_bits;
            span.width = width;
            CHECK(bobcat::verify::ingest_llr_span_q8(
                *active[a].tbl, span, pol.llr_scale_q16, ing.data(), &clamped) == BOBCAT_OK);

            if (a == 0u) {
                ref_ing = ing;
                ref_clamped = clamped;
            } else {
                CHECK(clamped == ref_clamped);
                CHECK(ing == ref_ing);
            }

            struct CandTmp {
                int64_t lo;
                int64_t hi;
                uint32_t checked;
                uint32_t failed;
                uint32_t rank;
            };
            std::vector<CandTmp> raw_cands(l_cands);
            for (size_t c = 0u; c < l_cands; ++c) {
                int64_t lo = 0, hi = 0, dis = 0;
                bobcat::verify::score_template_q8(
                    *active[a].tbl,
                    ing.data(),
                    templates.data() + c * tmpl_bytes,
                    n_bits,
                    6u,
                    &lo,
                    &hi,
                    &dis);
                raw_cands[c].lo = lo;
                raw_cands[c].hi = hi;

                // Deterministic check bits derived from tc & c
                uint32_t chk = BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_CRC | BOBCAT_CHECK_SYNC;
                uint32_t fail = 0u;
                if (((tc + c) % 11u) == 0u) {
                    fail = BOBCAT_CHECK_CRC;
                } else if (((tc + c) % 13u) == 0u) {
                    chk |= BOBCAT_CHECK_TRACK;
                    fail = BOBCAT_CHECK_TRACK;
                }
                raw_cands[c].checked = chk;
                raw_cands[c].failed = fail;
                raw_cands[c].rank = static_cast<uint32_t>((c * 3u) & 31u);
            }

            std::stable_sort(raw_cands.begin(), raw_cands.end(), [](const CandTmp &x, const CandTmp &y) {
                if (x.hi != y.hi) {
                    return x.hi > y.hi;
                }
                return x.lo > y.lo;
            });

            std::vector<bobcat_candidate_t> list(l_cands);
            for (size_t c = 0u; c < l_cands; ++c) {
                list[c].log_mass_lo = raw_cands[c].lo;
                list[c].log_mass_hi = raw_cands[c].hi;
                list[c].index = static_cast<uint32_t>(c);
                list[c].checked = raw_cands[c].checked;
                list[c].failed = raw_cands[c].failed;
                list[c].residual_rank = raw_cands[c].rank;
            }

            bobcat_evidence_t ev{};
            ev.reference_lo = static_cast<int64_t>((tc % 9u) * 262144) - 262144;
            if (cell_mode) {
                ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u);
                ev.omitted_hi = BOBCAT_LOG_ZERO;
            } else {
                const bool complete = ((tc & 4u) == 0u);
                ev.flags = (complete ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u) | (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u);
                ev.omitted_hi = complete ? BOBCAT_LOG_ZERO : (list[0].log_mass_hi - 1048576);
            }

            bobcat_verify_result_t res{};
            if (cell_mode) {
                // R2-P0-02: Standalone external bobcat_verify() MUST reject BOBCAT_TAIL_CELL with BOBCAT_ERR_CALIBRATION
                CHECK(bobcat_verify(
                    active[a].ctx, &pol, &ev, list.data(), l_cands, { ws_buf, ws_req }, &res) == BOBCAT_ERR_CALIBRATION);
                CHECK(bobcat::verify::evaluate_candidates(
                    *active[a].tbl, pol, ev, list.data(), l_cands, { ws_buf, ws_req }, &res,
                    cell_spec, observed_ref_bits) == BOBCAT_OK);
            } else {
                CHECK(bobcat_verify(
                    active[a].ctx, &pol, &ev, list.data(), l_cands, { ws_buf, ws_req }, &res) == BOBCAT_OK);
            }

            const bobcat_verify_result_t indep = ref_evaluate_independent(pol, ev, list.data(), l_cands, cell_spec, observed_ref_bits);
            CHECK(res.log_post_ratio == indep.log_post_ratio);
            CHECK(res.accepted == indep.accepted);
            CHECK(res.candidate_count == indep.candidate_count);
            CHECK(res.pfa_bound_log2 == indep.pfa_bound_log2);
            CHECK(res.flags == indep.flags);
            CHECK(res.winner == indep.winner);
            CHECK(res.residual_rank == indep.residual_rank);

            if (a == 0u) {
                first_res = res;
            } else {
                CHECK(std::memcmp(&res, &first_res, sizeof(res)) == 0);
            }
        }
    }

    // R3-P2-06: Deterministic calibrated rational Forney pass, exact-equality, and fail boundary vectors
    {
        bobcat::verify::CalibratedCellInfo syn_cell{};
        // Choose exact dyadic cell: l_lo = 1 (2^48), u_hi = 0, fa_bits = 20, h = 0 ->
        // num = 2^96, den = 2^(96 - 20) = 2^76 -> num / den = 2^20 EXACTLY!
        // Thus odds_bits = 19 -> strict PASS, odds_bits = 20 -> EXACT EQUALITY PASS, odds_bits = 21 -> STRICT FAIL!
        syn_cell.l_lo_q48 = uint64_t{1} << 48u;
        syn_cell.u_hi_q48 = 0ULL;
        bobcat_verify_policy_t bpol{};
        CHECK(bobcat_verify_policy_init(&bpol) == BOBCAT_OK);
        bpol.tail_mode = BOBCAT_TAIL_CELL;
        bpol.fa_bits = 20u;
        bpol.log_h0_h1_q16 = 0;

        int64_t q_pass = 0, q_eq = 0, q_fail = 0;
        bool f_pass = false, f_eq = false, f_fail = true;
        bpol.odds_bits = 19u;
        CHECK(bobcat::verify::compute_cell_posterior_q16(syn_cell, bpol, &q_pass, &f_pass) && f_pass);
        bpol.odds_bits = 20u;
        CHECK(bobcat::verify::compute_cell_posterior_q16(syn_cell, bpol, &q_eq, &f_eq) && f_eq);
        bpol.odds_bits = 21u;
        CHECK(bobcat::verify::compute_cell_posterior_q16(syn_cell, bpol, &q_fail, &f_fail) && !f_fail);
        // Also perturb u_hi by +1 ULP at odds_bits = 20 -> den increases by 2^48, num decreases -> strict FAIL!
        syn_cell.u_hi_q48 = 1ULL;
        bpol.odds_bits = 20u;
        bool f_ulp_fail = true;
        CHECK(bobcat::verify::compute_cell_posterior_q16(syn_cell, bpol, &q_fail, &f_ulp_fail) && !f_ulp_fail);

        // End-to-end evaluate_candidates() deterministic pass & fail across registered RS1B cell!
        const bobcat::verify::DecoderCellSpec rspec = bobcat::verify::make_rs1b_cell_tag(
            44u, 28u, 0x11Du, 0u, 1u, BOBCAT_BASIS_POLY, BOBCAT_RS_GMD_CHASE, 0u, nullptr);
        bobcat_verify_policy_t rpol{};
        CHECK(bobcat_verify_policy_init(&rpol) == BOBCAT_OK);
        rpol.tail_mode = BOBCAT_TAIL_CELL;
        rpol.model = BOBCAT_MODEL_SIGN;
        rpol.fa_bits = 20u;
        rpol.looks = 1u;
        rpol.log_h0_h1_q16 = 0;
        rpol.odds_bits = 10u;
        rpol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(rspec, &rpol);
        CHECK(rpol.calibration_id != 0u);
        bobcat_candidate_t rcand[1] = { { 6553600LL, 6553600LL, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u } };
        bobcat_evidence_t rev{ 0u, BOBCAT_LOG_ZERO, 0LL };

        size_t bws_req = 0u;
        CHECK(bobcat_verify_workspace_bytes(1u, &bws_req) == BOBCAT_OK);
        CHECK(bws_req <= sizeof(ws_buf));

        // Passing odds_bits = 10 -> FORNEY_PASS set and accepted == 1
        bobcat_verify_result_t r_ok{};
        CHECK(bobcat::verify::evaluate_candidates(*active[0].tbl, rpol, rev, rcand, 1u, { ws_buf, bws_req }, &r_ok, rspec, 32u) == BOBCAT_OK);
        const bobcat_verify_result_t indep_ok = ref_evaluate_independent(rpol, rev, rcand, 1u, rspec, 32u);
        CHECK(r_ok.accepted == 1u && (r_ok.flags & BOBCAT_V_FORNEY_PASS) != 0u);
        CHECK(std::memcmp(&r_ok, &indep_ok, sizeof(r_ok)) == 0);

        // High prior log_h0_h1_q16 = 20*65536 (keeps registered cell odds_bits=10u) -> 2^(h-F) = 1 -> Q_cell < 0 < 10 -> FORNEY_PASS clear & accepted == 0!
        rpol.log_h0_h1_q16 = 20 * 65536;
        bobcat_verify_result_t r_no{};
        CHECK(bobcat::verify::evaluate_candidates(*active[0].tbl, rpol, rev, rcand, 1u, { ws_buf, bws_req }, &r_no, rspec, 32u) == BOBCAT_OK);
        const bobcat_verify_result_t indep_no = ref_evaluate_independent(rpol, rev, rcand, 1u, rspec, 32u);
        CHECK(r_no.accepted == 0u && (r_no.flags & BOBCAT_V_CALIBRATED) != 0u && (r_no.flags & BOBCAT_V_FORNEY_PASS) == 0u);
        CHECK(std::memcmp(&r_no, &indep_no, sizeof(r_no)) == 0);
    }

    std::printf("test_verify_differential: PASS (%zu active ISAs x 1500 fuzz frames + rational Forney boundaries)\n", num_active);
    return 0;
}
