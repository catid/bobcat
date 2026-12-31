/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Outward-rounded integer Bayesian posterior & NP gate
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "verify/internal.hpp"
#include "core/arena.hpp"
#include "core/checked.hpp"
#include "core/metrics.hpp"
#include "core/private.hpp"
#include <string.h>

namespace bobcat::verify {

namespace {

#include "generated/logadd.inc"

static_assert([] {
    for (uint32_t j = kLogAddUnitBin; j <= 8192u; ++j) {
        if (kLogAddCeilQ16[j] != 1u) {
            return false;
        }
    }
    return kLogAddCeilQ16[kLogAddUnitBin - 1u] > 1u;
}(), "The OSD batch shortcut requires a unit suffix of the log-add ceiling table");

static constexpr uint32_t kAllowedEvidenceFlags =
    BOBCAT_V_CLAMPED | BOBCAT_V_FOLDED | BOBCAT_V_EXPERIMENTAL |
    BOBCAT_V_ERASURE | BOBCAT_V_COMPLETE | BOBCAT_V_TIE | BOBCAT_V_POLARITY_FLIPPED;

static constexpr uint32_t kExactMembershipChecks =
    BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_CRC | BOBCAT_CHECK_PARITY |
    BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_SESSION | BOBCAT_CHECK_REENCODE;

} // namespace

const uint32_t *logadd_floor_table() noexcept {
    return kLogAddFloorQ16;
}

const uint32_t *logadd_ceil_table() noexcept {
    return kLogAddCeilQ16;
}

// Sound directed upper bound on log2(2^(a/2^16) + 2^(b/2^16)) in Q16.
// Note: step-binning floor(|a - b| / 256) makes f(a, b) conservative everywhere and >= max(a, b),
// though non-monotone across 256-Q16 bin boundaries (e.g. f(255, 0) = 65791 > f(256, 0) = 65665);
// never assume componentwise monotonicity when pruning, only accumulator >= max(accumulator, term).
int64_t logadd_hi_q16(int64_t a, int64_t b) noexcept {
    if (a == BOBCAT_LOG_ZERO) {
        return b;
    }
    if (b == BOBCAT_LOG_ZERO) {
        return a;
    }
    const int64_t hi = (a >= b) ? a : b;
    const int64_t lo = (a >= b) ? b : a;
    const uint64_t gap = static_cast<uint64_t>(hi) - static_cast<uint64_t>(lo);
    const uint64_t j_floor = gap >> 8u;
    const int64_t corr = (j_floor <= 8192u)
        ? static_cast<int64_t>(kLogAddCeilQ16[j_floor])
        : int64_t{1};
    return (hi > INT64_MAX - corr) ? INT64_MAX : (hi + corr);
}

int64_t logadd_lo_q16(int64_t a, int64_t b) noexcept {
    if (a == BOBCAT_LOG_ZERO) {
        return b;
    }
    if (b == BOBCAT_LOG_ZERO) {
        return a;
    }
    const int64_t hi = (a >= b) ? a : b;
    const int64_t lo = (a >= b) ? b : a;
    const uint64_t gap = static_cast<uint64_t>(hi) - static_cast<uint64_t>(lo);
    const int64_t corr = (gap <= (8192ULL << 8u))
        ? static_cast<int64_t>(kLogAddFloorQ16[(gap + 255ULL) >> 8u])
        : int64_t{0};
    return (hi > INT64_MAX - corr) ? INT64_MAX : (hi + corr);
}

// Outward-rounded pure-integer ceiling of 65536 * log2(n) for n >= 1 (zero floats, portable U128).
int64_t ceil_log2_u64_q16(uint64_t n) noexcept {
    if (n <= 1ULL) {
        return 0;
    }
    const uint32_t k = 63u - clz64(n);
    if ((n & (n - 1ULL)) == 0ULL) {
        return static_cast<int64_t>(k) * int64_t{65536};
    }
    static constexpr U128 kRound62 = { (uint64_t{1} << 62u) - 1ULL, 0ULL };
    static constexpr uint64_t kTwoQ62 = uint64_t{1} << 63u;
    uint64_t m_q62 = (k <= 62u)
        ? (n << (62u - k))
        : ((n >> 1u) + (n & 1ULL));
    if (m_q62 >= kTwoQ62) {
        return static_cast<int64_t>(k + 1u) * int64_t{65536};
    }
    uint32_t frac = 0u;
    for (int bit = 15; bit >= 0; --bit) {
        const U128 prod = u128_mul64(m_q62, m_q62);
        const uint64_t sq_hi = u128_shr_to_u64(u128_add(prod, kRound62), 62u);
        if (sq_hi >= kTwoQ62) {
            frac |= (1u << static_cast<uint32_t>(bit));
            m_q62 = (sq_hi >> 1u) + (sq_hi & 1ULL);
        } else {
            m_q62 = sq_hi;
        }
    }
    return static_cast<int64_t>(k) * int64_t{65536} +
           static_cast<int64_t>(frac) +
           ((m_q62 > (uint64_t{1} << 62u)) ? int64_t{1} : int64_t{0});
}

bobcat_status_t ingest_llr_span_q8(
    const KernelTable &tbl,
    bobcat_llr_t span,
    uint32_t llr_scale_q16,
    int16_t *dst_q8,
    uint32_t *inout_clamped) noexcept {
    if (span.count == 0u) {
        if (span.data != nullptr || span.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        return BOBCAT_OK;
    }
    if (span.data == nullptr || dst_q8 == nullptr || inout_clamped == nullptr ||
        span.count > BOBCAT_MAX_OBSERVATIONS ||
        (span.width != 8u && span.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t op_mode = (span.width == 8u) ? 0u : 1u;
    uint32_t local_clamped = 0u;
    if (span.width == 8u || BOBCAT_LIKELY(is_aligned_ptr(span.data, alignof(int16_t)))) {
        tbl.normalize_llr(span.data, span.count, op_mode, llr_scale_q16, dst_q8, &local_clamped);
    } else {
        alignas(64) int16_t strip_i16[256];
        const uint8_t *src = static_cast<const uint8_t *>(span.data);
        for (size_t off = 0u; off < span.count; off += 256u) {
            const size_t cur = ((span.count - off) < 256u) ? (span.count - off) : 256u;
            memcpy(strip_i16, src + off * 2u, cur * 2u);
            uint32_t strip_cl = 0u;
            tbl.normalize_llr(strip_i16, cur, op_mode, llr_scale_q16, dst_q8 + off, &strip_cl);
            local_clamped |= strip_cl;
        }
    }
    if (local_clamped != 0u) {
        *inout_clamped = 1u;
    }
    return BOBCAT_OK;
}

bobcat_status_t stream_score_reference_q8(
    const KernelTable &tbl,
    bobcat_llr_t ref_span,
    uint32_t llr_scale_q16,
    uint32_t *inout_clamped,
    int64_t *out_ref_lo_q16,
    bool *out_has_nonzero_ref,
    int16_t *opt_first32_q8,
    uint32_t *opt_nonzero_ref_sat32) noexcept {
    if (inout_clamped == nullptr || out_ref_lo_q16 == nullptr || out_has_nonzero_ref == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    *out_ref_lo_q16 = 0;
    *out_has_nonzero_ref = false;
    if (opt_nonzero_ref_sat32 != nullptr) {
        *opt_nonzero_ref_sat32 = 0u;
    }
    if (ref_span.count == 0u) {
        if (ref_span.data != nullptr || ref_span.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        return BOBCAT_OK;
    }
    if (ref_span.data == nullptr || ref_span.count > BOBCAT_MAX_OBSERVATIONS ||
        (ref_span.width != 8u && ref_span.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t elem_bytes = (ref_span.width == 8u) ? 1u : 2u;
    size_t total_bytes = 0u;
    if (!checked_mul_size(ref_span.count, elem_bytes, &total_bytes) ||
        !span_address_valid(ref_span.data, total_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }

    alignas(64) int16_t strip_q8[256];
    const uint8_t *raw = static_cast<const uint8_t *>(ref_span.data);
    int64_t total_ref_lo = 0;
    const uint32_t nz_target = (opt_nonzero_ref_sat32 != nullptr) ? 32u : 1u;
    uint32_t nz_count_sat32 = 0u;
    for (size_t off = 0u; off < ref_span.count; off += 256u) {
        const size_t cur = ((ref_span.count - off) < 256u) ? (ref_span.count - off) : 256u;
        bobcat_llr_t sub{ raw + off * elem_bytes, cur, ref_span.width };
        bobcat_status_t st = ingest_llr_span_q8(tbl, sub, llr_scale_q16, strip_q8, inout_clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
        if (off == 0u && opt_first32_q8 != nullptr) {
            const size_t cpy = (cur < 32u) ? cur : 32u;
            memcpy(opt_first32_q8, strip_q8, cpy * sizeof(int16_t));
        }
        if (nz_count_sat32 < nz_target) {
            for (size_t i = 0u; i < cur; ++i) {
                if (strip_q8[i] != 0) {
                    ++nz_count_sat32;
                    if (nz_count_sat32 >= nz_target) {
                        break;
                    }
                }
            }
        }
        int64_t c_lo = 0, c_hi = 0, c_dis = 0;
        score_template_q8(tbl, strip_q8, nullptr, cur, 0u, &c_lo, &c_hi, &c_dis);
        total_ref_lo += c_lo;
    }
    *out_ref_lo_q16 = total_ref_lo;
    *out_has_nonzero_ref = (nz_count_sat32 != 0u);
    if (opt_nonzero_ref_sat32 != nullptr) {
        *opt_nonzero_ref_sat32 = nz_count_sat32;
    }
    return BOBCAT_OK;
}

void score_template_q8(
    const KernelTable &tbl,
    const int16_t *llrs_q8,
    const uint8_t *template_bits_msb,
    size_t bit_count,
    uint32_t log2_codebook_bits,
    int64_t *out_log_mass_lo_q16,
    int64_t *out_log_mass_hi_q16,
    int64_t *out_disagreement_q8) noexcept {
    int64_t common_lo = 0;
    int64_t common_hi = 0;
    int64_t disagree_q8 = 0;
    if (bit_count > 0u) {
        tbl.score_terms(
            llrs_q8,
            template_bits_msb,
            bit_count,
            kLogAddFloorQ16,
            kLogAddCeilQ16,
            nullptr,
            0u,
            0,
            &common_lo,
            &common_hi,
            &disagree_q8);
    }
    const int64_t prior_q16 = static_cast<int64_t>(log2_codebook_bits) * int64_t{65536};
    const int64_t dist_q16 = disagree_q8 * int64_t{256};
    *out_log_mass_lo_q16 = common_lo - dist_q16 - prior_q16;
    *out_log_mass_hi_q16 = common_hi - dist_q16 - prior_q16;
    *out_disagreement_q8 = disagree_q8;
}

void score_disagreement_q8(
    const KernelTable &tbl,
    const int16_t *llrs_q8,
    const uint8_t *template_bits_msb,
    size_t bit_count,
    int64_t *out_disagreement_q8) noexcept {
    int64_t dummy_lo = 0;
    int64_t dummy_hi = 0;
    int64_t disagree_q8 = 0;
    if (bit_count > 0u) {
        tbl.score_terms(
            llrs_q8,
            template_bits_msb,
            bit_count,
            kLogAddFloorQ16,
            kLogAddCeilQ16,
            nullptr,
            ~size_t{0},
            0,
            &dummy_lo,
            &dummy_hi,
            &disagree_q8);
    }
    *out_disagreement_q8 = disagree_q8;
}

bobcat_status_t evaluate_candidates(
    const KernelTable &tbl,
    const bobcat_verify_policy_t &policy,
    const bobcat_evidence_t &evidence,
    const bobcat_candidate_t *list,
    size_t count,
    bobcat_rw_t workspace,
    bobcat_verify_result_t *out_staged,
    const DecoderCellSpec &decoder_spec,
    uint32_t observed_ref_bits,
    int64_t extra_null_log_q16) noexcept {
    if (count < 1u || count > BOBCAT_MAX_CANDIDATES) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if ((evidence.flags & ~kAllowedEvidenceFlags) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (evidence.reference_lo < -kMaxFiniteLogQ16 || evidence.reference_lo > kMaxFiniteLogQ16) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    CalibratedCellInfo cell{};
    if (policy.tail_mode == BOBCAT_TAIL_CELL) {
        if ((evidence.flags & BOBCAT_V_COMPLETE) != 0u ||
            evidence.omitted_hi != BOBCAT_LOG_ZERO) {
            return BOBCAT_ERR_CALIBRATION;
        }
        if (!lookup_calibrated_cell(policy.calibration_id, decoder_spec, policy, &cell)) {
            return BOBCAT_ERR_CALIBRATION;
        }
    } else {
        if (evidence.omitted_hi != BOBCAT_LOG_ZERO &&
            (evidence.omitted_hi < -kMaxFiniteLogQ16 || evidence.omitted_hi > kMaxFiniteLogQ16)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    (void)tbl;
    size_t req_vws = 0u;
    const bool req_ok = (bobcat_verify_workspace_bytes(count, &req_vws) == BOBCAT_OK);
    ArenaCursor arena{};
    const bool arena_ok = req_ok && (workspace.bytes >= req_vws) && ArenaCursor::init(&arena, workspace);
    int64_t *rival_hi = arena_ok ? arena.alloc_array<int64_t>(count) : nullptr;
    const bool ws_ok = (rival_hi != nullptr);

    const uint32_t req_checks = policy.required_checks | BOBCAT_CHECK_REENCODE;
    const bool sync_ok = ((req_checks & BOBCAT_CHECK_SYNC) == 0u) || (evidence.reference_lo >= 0);

    size_t winner_idx = BOBCAT_NO_INDEX;
    bobcat_candidate_t win{};
    bool has_admissible_tie = false;
    int64_t prev_lo = 0;
    int64_t prev_hi = 0;

    // Single-pass register snapshot of list[0..count-1] (zero TOCTOU, zero 2 KiB staged_list copy)
    for (size_t i = 0u; i < count; ++i) {
        const bobcat_candidate_t c = list[i];
        if (c.index != static_cast<uint32_t>(i)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if ((c.checked & ~kAllCheckBitsMask) != 0u ||
            (c.failed & ~kAllCheckBitsMask) != 0u ||
            (c.failed & ~c.checked) != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (c.log_mass_lo < -kMaxFiniteLogQ16 || c.log_mass_lo > kMaxFiniteLogQ16 ||
            c.log_mass_hi < -kMaxFiniteLogQ16 || c.log_mass_hi > kMaxFiniteLogQ16 ||
            c.log_mass_lo > c.log_mass_hi) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (i > 0u && (prev_hi < c.log_mass_hi || prev_lo < c.log_mass_lo)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        prev_lo = c.log_mass_lo;
        prev_hi = c.log_mass_hi;

        const bool admissible =
            sync_ok &&
            ((c.checked & req_checks) == req_checks) &&
            (c.failed == 0u);
        if (admissible) {
            if (winner_idx == BOBCAT_NO_INDEX) {
                winner_idx = i;
                win = c;
            } else if (c.log_mass_hi >= win.log_mass_lo) {
                has_admissible_tie = true;
            }
        }
        if (ws_ok) {
            rival_hi[i] = ((c.failed & kExactMembershipChecks) != 0u)
                ? BOBCAT_LOG_ZERO
                : c.log_mass_hi;
        }
    }

    if (!arena_ok) {
        return BOBCAT_ERR_INTERNAL;
    }
    if (!ws_ok) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t flags = BOBCAT_V_H0 | (evidence.flags & kAllowedEvidenceFlags);
    const int32_t pfa_log2 = -static_cast<int32_t>(policy.fa_bits);

    bool tail_covered = false;
    if (policy.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        if ((evidence.flags & BOBCAT_V_COMPLETE) != 0u || evidence.omitted_hi != BOBCAT_LOG_ZERO) {
            tail_covered = true;
            flags |= BOBCAT_V_TAIL_BOUND;
        }
    }

    bobcat_verify_result_t res{};
    res.log_post_ratio = BOBCAT_LOG_ZERO;
    res.accepted = 0u;
    res.candidate_count = static_cast<uint32_t>(count);
    res.pfa_bound_log2 = pfa_log2;
    res.flags = flags;
    res.winner = BOBCAT_NO_INDEX;
    res.residual_rank = 0u;

    if (winner_idx == BOBCAT_NO_INDEX) {
        *out_staged = res;
        return BOBCAT_OK;
    }

    res.winner = static_cast<uint32_t>(winner_idx);
    res.residual_rank = win.residual_rank;
    flags |= BOBCAT_V_CHECKS_PASS;
    if (has_admissible_tie) {
        flags |= BOBCAT_V_TIE;
    }

    // Neyman-Pearson null hypothesis test: E >= (F + J) * 65536
    const uint32_t j_looks = ceil_log2_u32(policy.looks);
    const int64_t np_thresh_q16 =
        static_cast<int64_t>(policy.fa_bits + j_looks) * int64_t{65536};
    const int64_t e_np_q16 = (policy.model == BOBCAT_MODEL_SIGN)
        ? (evidence.reference_lo + win.log_mass_lo)
        : evidence.reference_lo;
    if (e_np_q16 >= np_thresh_q16) {
        flags |= BOBCAT_V_NP_PASS;
    }

    const int64_t odds_thresh_q16 = static_cast<int64_t>(policy.odds_bits) * int64_t{65536};

    if (policy.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        if (tail_covered) {
            // Fold in ascending candidate index, tails in canonical order, null first:
            //   acc = log2( 2^(h - R_lo) + sum_{j != w} 2^A_hi(j) + 2^U_hi )
            int64_t acc = static_cast<int64_t>(policy.log_h0_h1_q16) + extra_null_log_q16 - evidence.reference_lo;
            for (size_t j = 0u; j < count; ++j) {
                if (j == winner_idx || rival_hi[j] == BOBCAT_LOG_ZERO) {
                    continue;
                }
                acc = logadd_hi_q16(acc, rival_hi[j]);
            }
            if (evidence.omitted_hi != BOBCAT_LOG_ZERO) {
                acc = logadd_hi_q16(acc, evidence.omitted_hi);
            }
            const int64_t q_post_q16 = win.log_mass_lo - acc;
            res.log_post_ratio = q_post_q16;
            if (q_post_q16 >= odds_thresh_q16) {
                flags |= BOBCAT_V_FORNEY_PASS;
            }
        }
    } else {
        // BOBCAT_TAIL_CELL: event T requires CHECKS_PASS, NP_PASS, !TIE, and
        // truncated list log-odds A_lo(w) - LSE_hi(rivals) >= (b + 1) * 65536.
        int64_t rivals_lse = BOBCAT_LOG_ZERO;
        for (size_t j = 0u; j < count; ++j) {
            if (j == winner_idx || rival_hi[j] == BOBCAT_LOG_ZERO) {
                continue;
            }
            rivals_lse = logadd_hi_q16(rivals_lse, rival_hi[j]);
        }
        const int64_t list_margin_req =
            static_cast<int64_t>(policy.odds_bits + 1u) * int64_t{65536};
        const bool allow_empty_rivals =
            (decoder_spec.family != kFamilyStandalone);
        const bool list_margin_ok =
            (allow_empty_rivals && (rivals_lse == BOBCAT_LOG_ZERO)) ||
            ((rivals_lse != BOBCAT_LOG_ZERO) && ((win.log_mass_lo - rivals_lse) >= list_margin_req));

        const bool min_cands_ok = (count >= static_cast<size_t>(cell.min_cands));
        const bool ref_bits_ok =
            (observed_ref_bits >= cell.cal_ref_bits) &&
            (observed_ref_bits >= cell.min_ref_bits);
        const bool np_excess_ok =
            (e_np_q16 >= np_thresh_q16) &&
            ((e_np_q16 - np_thresh_q16) >= static_cast<int64_t>(cell.min_np_excess_q16));
        const bool event_t =
            ((flags & BOBCAT_V_CHECKS_PASS) != 0u) &&
            ((flags & BOBCAT_V_NP_PASS) != 0u) &&
            ((flags & BOBCAT_V_TIE) == 0u) &&
            min_cands_ok &&
            ref_bits_ok &&
            np_excess_ok &&
            list_margin_ok;

        if (event_t) {
            int64_t q_cell_q16 = BOBCAT_LOG_ZERO;
            bool cell_forney_pass = false;
            if (compute_cell_posterior_q16(cell, policy, &q_cell_q16, &cell_forney_pass)) {
                flags |= (BOBCAT_V_CALIBRATED | BOBCAT_V_TAIL_BOUND);
                res.log_post_ratio = q_cell_q16;
                if (cell_forney_pass) {
                    flags |= BOBCAT_V_FORNEY_PASS;
                }
            }
        }
    }

    static constexpr uint32_t kAcceptReq =
        BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
        BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND;

    res.flags = flags;
    if ((flags & kAcceptReq) == kAcceptReq && (flags & BOBCAT_V_TIE) == 0u) {
        res.accepted = 1u;
    } else {
        res.accepted = 0u;
    }

    *out_staged = res;
    return BOBCAT_OK;
}

} // namespace bobcat::verify
