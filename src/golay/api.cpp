/*
 * Bobcat (BOBCAT_1.0) — Short block encode, hard/soft decode & multi-hypothesis batch decode
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "core/arena.hpp"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/private.hpp"
#include "golay/internal.hpp"
#include "verify/internal.hpp"

#include <string.h>

namespace bobcat::golay {
namespace {

static constexpr uint32_t kAllowedShortFlags =
    BOBCAT_SHORT_FLAG_POLARITY_INVARIANT |
    BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE |
    BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER;

static inline void apply_coset_mask_wire_msb(
    uint8_t *wire_msb, uint32_t obs_bits, uint64_t coset_mask) noexcept {
    if (coset_mask == 0ULL) {
        return;
    }
    for (uint32_t i = 0u; i < obs_bits; ++i) {
        if (((coset_mask >> i) & 1ULL) != 0ULL) {
            wire_msb[i >> 3u] = static_cast<uint8_t>(
                wire_msb[i >> 3u] ^ (1u << (7u - (i & 7u))));
        }
    }
}

static inline void complement_bits_msb(uint8_t *buf_msb, uint32_t bit_count) noexcept {
    if (bit_count > 64u) {
        bit_count = 64u;
    }
    const uint32_t full_bytes = bit_count >> 3u;
    for (uint32_t b = 0u; b < full_bytes; ++b) {
        buf_msb[b] = static_cast<uint8_t>(buf_msb[b] ^ 0xFFu);
    }
    const uint32_t rem = bit_count & 7u;
    if (rem != 0u && full_bytes < 8u) {
        const uint8_t mask = static_cast<uint8_t>(0xFFu << (8u - rem));
        buf_msb[full_bytes] = static_cast<uint8_t>(buf_msb[full_bytes] ^ mask);
    }
}

static inline uint32_t count_hard_changes_msb_local(
    const int16_t *llr_q8, const uint8_t *wire_msb, uint32_t bits) noexcept {
    uint32_t chg = 0u;
    for (uint32_t i = 0u; i < bits; ++i) {
        const uint32_t hard_b = (llr_q8[i] < 0) ? 1u : 0u;
        if (bobcat::bit_get_msb(wire_msb, i) != hard_b) {
            ++chg;
        }
    }
    return chg;
}

static inline int64_t disagree_msb_local_q8(
    const int16_t *llr_q8, const uint8_t *wire_msb, uint32_t bits) noexcept {
    int64_t dis = 0;
    for (uint32_t i = 0u; i < bits; ++i) {
        const int32_t ell = static_cast<int32_t>(llr_q8[i]);
        const uint32_t b = bobcat::bit_get_msb(wire_msb, i);
        if (b == 0u && ell < 0) {
            dis += static_cast<int64_t>(-ell);
        } else if (b == 1u && ell > 0) {
            dis += static_cast<int64_t>(ell);
        }
    }
    return dis;
}

static inline bobcat_golay_short_params_t normalize_short_params(
    const bobcat_golay_short_params_t &p) noexcept {
    bobcat_golay_short_params_t np = p;
    if (np.algorithm == 0u) {
        np.algorithm = BOBCAT_SHORT_ML;
    }
    if (np.copies == 0u) {
        np.copies = 1u;
    }
    return np;
}

static bobcat_status_t score_reference_span_once(
    const bobcat::KernelTable &tbl,
    const bobcat_rx_t &rx,
    uint32_t *inout_clamped,
    int64_t *out_ref_lo,
    uint32_t *out_cand_checked,
    uint32_t *out_cand_failed,
    uint32_t profile,
    uint32_t mandatory_checks) noexcept {
    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    int16_t sync32_q8[32]{};
    bobcat_status_t st = bobcat::verify::stream_score_reference_q8(
        tbl, rx.reference, rx.policy->llr_scale_q16, inout_clamped,
        &ref_lo, &has_nonzero_ref, sync32_q8);
    if (st != BOBCAT_OK) {
        return st;
    }

    uint32_t cand_checked = mandatory_checks;
    uint32_t cand_failed = 0u;
    if (profile == BOBCAT_SHORT_POCSAG31 || profile == BOBCAT_SHORT_POCSAG32) {
        if (rx.reference.count < 32u) {
            cand_failed |= BOBCAT_CHECK_SYNC;
        } else {
            uint32_t neg_sync = 0u;
            uint32_t nz_sync = 0u;
            for (uint32_t i = 0u; i < 32u; ++i) {
                if (sync32_q8[i] != 0) {
                    ++nz_sync;
                }
                if (sync32_q8[i] < 0) {
                    ++neg_sync;
                }
            }
            if (nz_sync == 0u || neg_sync > 2u) {
                cand_failed |= BOBCAT_CHECK_SYNC;
            }
        }
    } else if (has_nonzero_ref && ref_lo >= 0) {
        cand_checked |= BOBCAT_CHECK_SYNC;
    }

    *out_ref_lo = ref_lo;
    *out_cand_checked = cand_checked;
    *out_cand_failed = cand_failed;
    return BOBCAT_OK;
}

static void merge_class_b_polarity_lists(
    uint32_t tail_mode,
    bobcat_candidate_t *win_list,
    SoftProposalOutput *win_prop,
    const bobcat_candidate_t *lose_list,
    const SoftProposalOutput &lose_prop,
    bobcat_candidate_t *scratch_merged64) noexcept {
    if (lose_prop.best_disagree_q8 < win_prop->second_disagree_q8) {
        win_prop->second_disagree_q8 = lose_prop.best_disagree_q8;
    }

    int64_t omitted_hi = win_prop->omitted_hi_q16;
    if (tail_mode == BOBCAT_TAIL_ANALYTIC && lose_prop.omitted_hi_q16 != BOBCAT_LOG_ZERO) {
        omitted_hi = bobcat::verify::logadd_hi_q16(omitted_hi, lose_prop.omitted_hi_q16);
    }

    uint32_t iw = 0u;
    uint32_t il = 0u;
    uint32_t out_cnt = 0u;
    while (iw < win_prop->cand_count || il < lose_prop.cand_count) {
        bool pick_win = false;
        if (iw == 0u && iw < win_prop->cand_count) {
            pick_win = true;
        } else if (il >= lose_prop.cand_count) {
            pick_win = true;
        } else if (iw >= win_prop->cand_count) {
            pick_win = false;
        } else if (win_list[iw].log_mass_hi != lose_list[il].log_mass_hi) {
            pick_win = (win_list[iw].log_mass_hi > lose_list[il].log_mass_hi);
        } else {
            pick_win = (win_list[iw].log_mass_lo >= lose_list[il].log_mass_lo);
        }

        bobcat_candidate_t chosen = pick_win ? win_list[iw++] : lose_list[il++];
        if (out_cnt < 64u) {
            chosen.index = out_cnt;
            scratch_merged64[out_cnt++] = chosen;
        } else if (tail_mode == BOBCAT_TAIL_ANALYTIC) {
            omitted_hi = bobcat::verify::logadd_hi_q16(omitted_hi, chosen.log_mass_hi);
        }
    }

    memcpy(win_list, scratch_merged64, out_cnt * sizeof(bobcat_candidate_t));
    win_prop->cand_count = out_cnt;
    win_prop->omitted_hi_q16 = omitted_hi;
    win_prop->is_complete =
        win_prop->is_complete &&
        lose_prop.is_complete &&
        ((iw + il) <= 64u);
}

static bobcat_status_t evaluate_single_look_soft(
    const bobcat::KernelTable &tbl,
    const GolayKernelTable &gk,
    const bobcat_golay_short_params_t &p,
    const ProfileGeometry &geom,
    const bobcat_rx_t &rx,
    const int16_t *raw_look_q8,
    uint32_t clamped,
    int64_t ref_lo,
    uint32_t cand_checked,
    uint32_t cand_failed,
    uint32_t effective_looks,
    bobcat::ArenaCursor &arena,
    uint8_t *staged_payload,
    SoftProposalOutput *out_prop,
    bobcat_verify_result_t *out_vr,
    uint8_t *out_polarity_flipped,
    bobcat::VerifiedTicket *out_ticket,
    bobcat_soft_result_t *out_fail_diag,
    size_t num_looks = 1u,
    int64_t comp_best_cand_hi = BOBCAT_LOG_ZERO,
    int64_t comp_total_mass_hi = BOBCAT_LOG_ZERO) noexcept {
    const size_t saved = arena.mark();
    int16_t *llr_pos_q8 = arena.alloc_array<int16_t>(64u);
    int16_t *llr_neg_q8 = arena.alloc_array<int16_t>(64u);
    bobcat_candidate_t *cand_list = arena.alloc_array<bobcat_candidate_t>(64u);
    bobcat_candidate_t *cand_list_neg = arena.alloc_array<bobcat_candidate_t>(64u);
    bobcat_candidate_t *cand_merged = arena.alloc_array<bobcat_candidate_t>(64u);
    SoftProposalOutput *prop_neg = arena.alloc_array<SoftProposalOutput>(1u);
    uint8_t *verify_ws = arena.alloc_array<uint8_t>(4608u);
    if (llr_pos_q8 == nullptr || llr_neg_q8 == nullptr || cand_list == nullptr ||
        cand_list_neg == nullptr || cand_merged == nullptr || prop_neg == nullptr || verify_ws == nullptr) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const bool ignore_tc63_filler =
        (p.profile == BOBCAT_SHORT_TC63) && ((p.flags & BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) != 0u);
    const uint32_t eff_obs_bits = ignore_tc63_filler ? 63u : geom.obs_bits;

    memset(llr_pos_q8, 0, 64u * sizeof(int16_t));
    for (uint32_t i = 0u; i < geom.obs_bits; ++i) {
        int32_t v = static_cast<int32_t>(raw_look_q8[i]);
        if (((p.coset_mask >> i) & 1ULL) != 0ULL) {
            v = -v;
        }
        llr_pos_q8[i] = static_cast<int16_t>(v);
    }
    if (ignore_tc63_filler) {
        llr_pos_q8[63] = 0;
    }

    bool saw_erasure = false;
    for (uint32_t i = 0u; i < eff_obs_bits; ++i) {
        if (llr_pos_q8[i] == 0) {
            saw_erasure = true;
            break;
        }
    }

    int64_t z_lo = 0;
    int64_t z_hi = 0;
    int64_t z_dis = 0;
    bobcat::verify::score_template_q8(
        tbl, llr_pos_q8, nullptr, eff_obs_bits, 0u, &z_lo, &z_hi, &z_dis);
    const int64_t common_lo = z_lo + z_dis * int64_t{256};
    const int64_t common_hi = z_hi + z_dis * int64_t{256};

    memset(out_prop, 0, sizeof(*out_prop));
    bobcat_status_t st = short_propose_soft_profile(
        gk, p, *rx.policy, geom, llr_pos_q8, common_lo, common_hi,
        cand_checked, cand_failed, arena, cand_list, out_prop);
    if (st != BOBCAT_OK) {
        (void)arena.rewind(saved);
        return st;
    }

    const bool pol_inv = ((p.flags & BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) != 0u);
    const bool half_flag = ((p.flags & BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE) != 0u);
    const bool class_a = is_antipodal_short_profile(p.profile);
    uint8_t polarity_flipped = 0u;
    bool extra_tie = false;

    if (class_a) {
        const bool msb1 = ((out_prop->best_data_msb[0] & 0x80u) != 0u);
        if (pol_inv) {
            if (msb1) {
                polarity_flipped = 1u;
                complement_bits_msb(out_prop->best_data_msb, geom.data_bits);
                complement_bits_msb(out_prop->best_wire_msb, geom.obs_bits);
            }
        } else if (half_flag && msb1) {
            if (out_fail_diag != nullptr) {
                memset(out_fail_diag, 0, sizeof(*out_fail_diag));
                out_fail_diag->verify.log_post_ratio = BOBCAT_LOG_ZERO;
                out_fail_diag->verify.winner = BOBCAT_NO_INDEX;
                out_fail_diag->best_metric = out_prop->best_disagree_q8;
                out_fail_diag->second_metric = out_prop->second_disagree_q8;
                out_fail_diag->kind = 0u;
                out_fail_diag->trials = (num_looks > 1u) ? static_cast<uint32_t>(num_looks) : out_prop->trials;
            }
            (void)arena.rewind(saved);
            return BOBCAT_ERR_REJECTED_UNVERIFIED;
        }
    } else if (pol_inv) {
        memset(llr_neg_q8, 0, 64u * sizeof(int16_t));
        for (uint32_t i = 0u; i < eff_obs_bits; ++i) {
            llr_neg_q8[i] = static_cast<int16_t>(-static_cast<int32_t>(llr_pos_q8[i]));
        }
        memset(prop_neg, 0, sizeof(*prop_neg));
        st = short_propose_soft_profile(
            gk, p, *rx.policy, geom, llr_neg_q8, common_lo, common_hi,
            cand_checked, cand_failed, arena, cand_list_neg, prop_neg);
        if (st != BOBCAT_OK) {
            (void)arena.rewind(saved);
            return st;
        }

        if (prop_neg->best_disagree_q8 == out_prop->best_disagree_q8) {
            extra_tie = true;
        }
        if (prop_neg->best_disagree_q8 < out_prop->best_disagree_q8) {
            SoftProposalOutput pos_copy = *out_prop;
            memcpy(cand_merged, cand_list, pos_copy.cand_count * sizeof(bobcat_candidate_t));
            memcpy(cand_list, cand_list_neg, prop_neg->cand_count * sizeof(bobcat_candidate_t));
            *out_prop = *prop_neg;
            polarity_flipped = 1u;
            memcpy(cand_list_neg, cand_merged, pos_copy.cand_count * sizeof(bobcat_candidate_t));
            merge_class_b_polarity_lists(
                rx.policy->tail_mode, cand_list, out_prop, cand_list_neg, pos_copy, cand_merged);
        } else {
            merge_class_b_polarity_lists(
                rx.policy->tail_mode, cand_list, out_prop, cand_list_neg, *prop_neg, cand_merged);
        }
    }

    memcpy(staged_payload, out_prop->best_data_msb, geom.data_bytes);

    if (class_a && (pol_inv || half_flag) && ((staged_payload[0] & 0x80u) != 0u)) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }

    uint8_t re_wire[8]{};
    if (short_encode_profile(p, staged_payload, re_wire) != BOBCAT_OK ||
        memcmp(re_wire, out_prop->best_wire_msb, geom.obs_bytes) != 0) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }
    apply_coset_mask_wire_msb(re_wire, geom.obs_bits, p.coset_mask);
    if (polarity_flipped != 0u) {
        complement_bits_msb(re_wire, eff_obs_bits);
    }
    if (disagree_msb_local_q8(raw_look_q8, re_wire, eff_obs_bits) != out_prop->best_disagree_q8) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }
    out_prop->corrected_bits = count_hard_changes_msb_local(raw_look_q8, re_wire, eff_obs_bits);

    bobcat_verify_policy_t pol_eff = *rx.policy;
    pol_eff.required_checks |= geom.mandatory_checks;
    pol_eff.looks = effective_looks;

    if (num_looks > 1u) {
        out_prop->is_complete = false;
        if (comp_best_cand_hi != BOBCAT_LOG_ZERO && comp_best_cand_hi >= cand_list[0].log_mass_lo) {
            extra_tie = true;
        }
        if (pol_eff.tail_mode == BOBCAT_TAIL_ANALYTIC && comp_total_mass_hi != BOBCAT_LOG_ZERO) {
            out_prop->omitted_hi_q16 =
                bobcat::verify::logadd_hi_q16(out_prop->omitted_hi_q16, comp_total_mass_hi);
        }
    }

    const uint64_t class_b_pol_mult = (!class_a && pol_inv) ? uint64_t{2} : uint64_t{1};
    const int64_t extra_null_log_q16 = bobcat::verify::ceil_log2_u64_q16(
        static_cast<uint64_t>(num_looks) * class_b_pol_mult);

    bobcat_evidence_t ev{};
    ev.omitted_hi = out_prop->omitted_hi_q16;
    ev.reference_lo = ref_lo;
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (saw_erasure ? static_cast<uint32_t>(BOBCAT_V_ERASURE) : 0u) |
               (extra_tie ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u) |
               (polarity_flipped != 0u ? static_cast<uint32_t>(BOBCAT_V_POLARITY_FLIPPED) : 0u) |
               ((pol_eff.tail_mode == BOBCAT_TAIL_ANALYTIC && out_prop->is_complete)
                    ? static_cast<uint32_t>(BOBCAT_V_COMPLETE)
                    : 0u);

    bobcat_verify_result_t vr{};
    st = bobcat::verify::evaluate_candidates(
        tbl, pol_eff, ev, cand_list, out_prop->cand_count, { verify_ws, 4608u }, &vr,
        bobcat::verify::with_rx_widths(bobcat::verify::make_golay_short_cell_tag(p), rx),
        static_cast<uint32_t>(rx.reference.count),
        extra_null_log_q16);
    if (st != BOBCAT_OK) {
        (void)arena.rewind(saved);
        return st;
    }
    if (vr.accepted != 1u) {
        if (out_fail_diag != nullptr) {
            memset(out_fail_diag, 0, sizeof(*out_fail_diag));
            out_fail_diag->verify = vr;
            out_fail_diag->best_metric = out_prop->best_disagree_q8;
            out_fail_diag->second_metric = out_prop->second_disagree_q8;
            out_fail_diag->kind = 0u;
            out_fail_diag->corrected = out_prop->corrected_bits;
            out_fail_diag->iterations = out_prop->iterations;
            out_fail_diag->trials = (num_looks > 1u) ? static_cast<uint32_t>(num_looks) : out_prop->trials;
        }
        (void)arena.rewind(saved);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    if (vr.winner != 0u) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_INTERNAL;
    }

    if (!bobcat::VerifiedTicket::issue(
            out_ticket, staged_payload, geom.data_bytes, p.profile, 1u, vr)) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    *out_vr = vr;
    *out_polarity_flipped = polarity_flipped;
    (void)arena.rewind(saved);
    return BOBCAT_OK;
}

static bobcat_status_t summarize_look_generic(
    const bobcat::KernelTable &tbl,
    const GolayKernelTable &gk,
    const bobcat_golay_short_params_t &p,
    const ProfileGeometry &geom,
    const bobcat_verify_policy_t &policy,
    const int16_t *raw_look_q8,
    uint32_t cand_checked,
    uint32_t cand_failed,
    bobcat::ArenaCursor &arena,
    bool *out_adm,
    int64_t *out_score_lo,
    int64_t *out_margin,
    bobcat_short_look_t *out_look_summary,
    int64_t *out_best_cand_hi = nullptr,
    int64_t *out_total_mass_hi = nullptr) noexcept {
    const size_t saved = arena.mark();
    int16_t *llr_pos_q8 = arena.alloc_array<int16_t>(64u);
    int16_t *llr_neg_q8 = arena.alloc_array<int16_t>(64u);
    bobcat_candidate_t *cand_pos = arena.alloc_array<bobcat_candidate_t>(64u);
    bobcat_candidate_t *cand_neg = arena.alloc_array<bobcat_candidate_t>(64u);
    SoftProposalOutput *prop_pos = arena.alloc_array<SoftProposalOutput>(1u);
    SoftProposalOutput *prop_neg = arena.alloc_array<SoftProposalOutput>(1u);
    if (llr_pos_q8 == nullptr || llr_neg_q8 == nullptr || cand_pos == nullptr ||
        cand_neg == nullptr || prop_pos == nullptr || prop_neg == nullptr) {
        (void)arena.rewind(saved);
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const bool ignore_tc63_filler =
        (p.profile == BOBCAT_SHORT_TC63) && ((p.flags & BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) != 0u);
    const uint32_t eff_obs_bits = ignore_tc63_filler ? 63u : geom.obs_bits;

    memset(llr_pos_q8, 0, 64u * sizeof(int16_t));
    for (uint32_t i = 0u; i < geom.obs_bits; ++i) {
        int32_t v = static_cast<int32_t>(raw_look_q8[i]);
        if (((p.coset_mask >> i) & 1ULL) != 0ULL) {
            v = -v;
        }
        llr_pos_q8[i] = static_cast<int16_t>(v);
    }
    if (ignore_tc63_filler) {
        llr_pos_q8[63] = 0;
    }

    int64_t z_lo = 0;
    int64_t z_hi = 0;
    int64_t z_dis = 0;
    bobcat::verify::score_template_q8(
        tbl, llr_pos_q8, nullptr, eff_obs_bits, 0u, &z_lo, &z_hi, &z_dis);
    const int64_t common_lo = z_lo + z_dis * int64_t{256};
    const int64_t common_hi = z_hi + z_dis * int64_t{256};

    memset(prop_pos, 0, sizeof(*prop_pos));
    bobcat_status_t st = short_propose_soft_profile(
        gk, p, policy, geom, llr_pos_q8, common_lo, common_hi,
        cand_checked, cand_failed, arena, cand_pos, prop_pos);
    if (st != BOBCAT_OK) {
        (void)arena.rewind(saved);
        return st;
    }

    const bool pol_inv = ((p.flags & BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) != 0u);
    const bool strict_half_only =
        ((p.flags & BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE) != 0u) && !pol_inv;
    const bool class_a = is_antipodal_short_profile(p.profile);

    int64_t dis0 = prop_pos->best_disagree_q8;
    int64_t dis1 = prop_pos->second_disagree_q8;
    uint8_t win_unmasked_wire[8];
    memcpy(win_unmasked_wire, prop_pos->best_wire_msb, 8u);
    uint8_t flipped = 0u;
    bool adm = true;

    if (class_a) {
        const bool msb1 = ((prop_pos->best_data_msb[0] & 0x80u) != 0u);
        if (pol_inv && msb1) {
            flipped = 1u;
            complement_bits_msb(win_unmasked_wire, geom.obs_bits);
        } else if (strict_half_only && msb1) {
            adm = false;
        }
    } else if (pol_inv) {
        memset(llr_neg_q8, 0, 64u * sizeof(int16_t));
        for (uint32_t i = 0u; i < eff_obs_bits; ++i) {
            llr_neg_q8[i] = static_cast<int16_t>(-static_cast<int32_t>(llr_pos_q8[i]));
        }
        memset(prop_neg, 0, sizeof(*prop_neg));
        st = short_propose_soft_profile(
            gk, p, policy, geom, llr_neg_q8, common_lo, common_hi,
            cand_checked, cand_failed, arena, cand_neg, prop_neg);
        if (st != BOBCAT_OK) {
            (void)arena.rewind(saved);
            return st;
        }
        if (prop_neg->best_disagree_q8 < dis0) {
            const int64_t prev_best = dis0;
            dis0 = prop_neg->best_disagree_q8;
            dis1 = (prop_neg->second_disagree_q8 < prev_best)
                ? prop_neg->second_disagree_q8
                : prev_best;
            memcpy(win_unmasked_wire, prop_neg->best_wire_msb, 8u);
            flipped = 1u;
        } else if (prop_neg->best_disagree_q8 < dis1) {
            dis1 = prop_neg->best_disagree_q8;
        }
    }

    apply_coset_mask_wire_msb(win_unmasked_wire, geom.obs_bits, p.coset_mask);
    if (flipped != 0u) {
        complement_bits_msb(win_unmasked_wire, eff_obs_bits);
    }
    const uint32_t corrected = count_hard_changes_msb_local(raw_look_q8, win_unmasked_wire, eff_obs_bits);

    if (out_best_cand_hi != nullptr || out_total_mass_hi != nullptr) {
        auto total_pol_hi = [](const bobcat_candidate_t *cl, const SoftProposalOutput &pr) noexcept -> int64_t {
            int64_t acc = pr.omitted_hi_q16;
            for (uint32_t c = 0u; c < pr.cand_count; ++c) {
                acc = bobcat::verify::logadd_hi_q16(acc, cl[c].log_mass_hi);
            }
            return acc;
        };
        int64_t best_hi = cand_pos[0].log_mass_hi;
        int64_t tot_hi = (policy.tail_mode == BOBCAT_TAIL_ANALYTIC)
            ? total_pol_hi(cand_pos, *prop_pos)
            : BOBCAT_LOG_ZERO;
        if (!class_a && pol_inv) {
            if (cand_neg[0].log_mass_hi > best_hi) {
                best_hi = cand_neg[0].log_mass_hi;
            }
            if (policy.tail_mode == BOBCAT_TAIL_ANALYTIC) {
                tot_hi = bobcat::verify::logadd_hi_q16(tot_hi, total_pol_hi(cand_neg, *prop_neg));
            }
        }
        if (out_best_cand_hi != nullptr) {
            *out_best_cand_hi = best_hi;
        }
        if (out_total_mass_hi != nullptr) {
            *out_total_mass_hi = tot_hi;
        }
    }

    *out_adm = adm;
    *out_score_lo = (policy.model == BOBCAT_MODEL_SIGN ? common_lo : int64_t{0}) - dis0 * int64_t{256};
    *out_margin = (dis1 == INT64_MAX) ? INT64_MAX : (dis1 - dis0);
    if (out_look_summary != nullptr) {
        bobcat_short_look_t lk{};
        lk.best_metric = dis0;
        lk.second_metric = dis1;
        lk.corrected = corrected;
        lk.polarity_flipped = flipped;
        *out_look_summary = lk;
    }

    (void)arena.rewind(saved);
    return BOBCAT_OK;
}

} // namespace

bobcat_status_t validate_golay_short_params(
    const bobcat_golay_short_params_t *p,
    ProfileGeometry *out_geom) noexcept {
    if (p == nullptr || !bobcat::is_aligned_ptr(p, alignof(bobcat_golay_short_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(p, sizeof(*p))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const bool is_qr =
        (p->profile == BOBCAT_SHORT_QR_FORMAT) || (p->profile == BOBCAT_SHORT_QR_VERSION);
    if (is_qr) {
        if (p->copies > 2u) {
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        }
    } else if (p->copies > 1u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!get_profile_geometry(p->profile, out_geom, p->copies)) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    const uint32_t eff_alg = (p->algorithm == 0u) ? static_cast<uint32_t>(BOBCAT_SHORT_ML) : p->algorithm;
    const bool allow_chase =
        (p->profile == BOBCAT_SHORT_POCSAG31) || (p->profile == BOBCAT_SHORT_POCSAG32);
    if (eff_alg != BOBCAT_SHORT_ML &&
        !(allow_chase && eff_alg == BOBCAT_SHORT_CHASE)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->profile == BOBCAT_SHORT_BT_HEC) {
        if (p->uap > 0xFFu) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else if (p->uap != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((p->flags & ~kAllowedShortFlags) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((p->flags & BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) != 0u &&
        p->profile != BOBCAT_SHORT_TC63) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((p->flags & BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE) != 0u &&
        !is_antipodal_short_profile(p->profile)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t mask_bits =
        (p->profile == BOBCAT_SHORT_TC63 && ((p->flags & BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) != 0u))
            ? 63u
            : out_geom->obs_bits;
    if (mask_bits < 64u && (p->coset_mask >> mask_bits) != 0ULL) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    return BOBCAT_OK;
}

bobcat_status_t golay_short_workspace_bytes_entry(
    const bobcat_golay_short_params_t *p, size_t *bytes) noexcept {
    if (bytes == nullptr || !bobcat::is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(bytes, sizeof(*bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    ProfileGeometry geom{};
    bobcat_status_t st = validate_golay_short_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat::SpanRef spans[2] = {
        { p, sizeof(*p), false },
        { bytes, sizeof(*bytes), true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = kGolayShortWorkspaceBytes;
    return BOBCAT_OK;
}

bobcat_status_t golay_short_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.data == nullptr || codeword.data == nullptr || workspace.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    ProfileGeometry geom{};
    st = validate_golay_short_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat_golay_short_params_t np = normalize_short_params(*p);
    const bobcat::SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { codeword.data, codeword.bytes, true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.bytes != geom.data_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (codeword.bytes < geom.obs_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = bobcat::validate_workspace_span(workspace, kGolayShortWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    const uint8_t *in_ptr = static_cast<const uint8_t *>(data.data);
    if (bobcat::has_dirty_low_pad(in_ptr, geom.data_bits)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (is_antipodal_short_profile(np.profile) &&
        ((np.flags & (BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE)) != 0u) &&
        ((in_ptr[0] & 0x80u) != 0u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    bobcat::ArenaCursor arena{};
    if (!bobcat::ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *staged_cw = arena.alloc_array<uint8_t>(8u);
    if (staged_cw == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    memset(staged_cw, 0, 8u);

    st = short_encode_profile(np, in_ptr, staged_cw);
    if (st != BOBCAT_OK) {
        return st;
    }
    apply_coset_mask_wire_msb(staged_cw, geom.obs_bits, np.coset_mask);

    bobcat::commit_bytes_exact(codeword, staged_cw, geom.obs_bytes);
    return BOBCAT_OK;
}

bobcat_status_t golay_short_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    bobcat_ro_t received,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_hard_result_t *report) noexcept {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (received.data == nullptr || workspace.data == nullptr || data.data == nullptr ||
        report == nullptr || !bobcat::is_aligned_ptr(report, alignof(bobcat_hard_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    ProfileGeometry geom{};
    st = validate_golay_short_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat_golay_short_params_t np = normalize_short_params(*p);
    const bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { received.data, received.bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (received.bytes != geom.obs_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (data.bytes < geom.data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = bobcat::validate_workspace_span(workspace, kGolayShortWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat::clear_workspace_diag(workspace);

    const uint8_t *rx_ptr = static_cast<const uint8_t *>(received.data);
    if (bobcat::has_dirty_low_pad(rx_ptr, geom.obs_bits)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    bobcat::ArenaCursor arena{};
    if (!bobcat::ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *unmasked_rx = arena.alloc_array<uint8_t>(8u);
    uint8_t *inv_rx = arena.alloc_array<uint8_t>(8u);
    uint8_t *staged_data = arena.alloc_array<uint8_t>(8u);
    uint8_t *staged_neg = arena.alloc_array<uint8_t>(8u);
    if (unmasked_rx == nullptr || inv_rx == nullptr ||
        staged_data == nullptr || staged_neg == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    memset(unmasked_rx, 0, 8u);
    memcpy(unmasked_rx, rx_ptr, geom.obs_bytes);
    apply_coset_mask_wire_msb(unmasked_rx, geom.obs_bits, np.coset_mask);
    memset(staged_data, 0, 8u);

    auto stage_hard_fail = [&]() noexcept -> bobcat_status_t {
        bobcat_hard_result_t fail_rep{};
        fail_rep.status = BOBCAT_ERR_UNCORRECTABLE;
        fail_rep.failing_word_index = 0u;
        bobcat::stage_workspace_hard_diag(workspace, &fail_rep, 1u);
        return BOBCAT_ERR_UNCORRECTABLE;
    };

    const bool pol_inv = ((np.flags & BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) != 0u);
    const bool half_flag = ((np.flags & BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE) != 0u);
    uint32_t corrected = 0u;

    if (is_antipodal_short_profile(np.profile)) {
        st = short_decode_hard_profile(np, unmasked_rx, arena, staged_data, &corrected);
        if (st != BOBCAT_OK) {
            return (st == BOBCAT_ERR_UNCORRECTABLE) ? stage_hard_fail() : st;
        }
        if ((staged_data[0] & 0x80u) != 0u) {
            if (pol_inv) {
                complement_bits_msb(staged_data, geom.data_bits);
            } else if (half_flag) {
                return stage_hard_fail();
            }
        }
    } else if (pol_inv) {
        const bobcat_status_t st_pos =
            short_decode_hard_profile(np, unmasked_rx, arena, staged_data, &corrected);
        memcpy(inv_rx, unmasked_rx, 8u);
        const uint32_t eff_obs_bits =
            (np.profile == BOBCAT_SHORT_TC63 && ((np.flags & BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) != 0u))
                ? 63u
                : geom.obs_bits;
        complement_bits_msb(inv_rx, eff_obs_bits);
        memset(staged_neg, 0, 8u);
        uint32_t corr_neg = 0u;
        const bobcat_status_t st_neg =
            short_decode_hard_profile(np, inv_rx, arena, staged_neg, &corr_neg);
        if (st_pos == BOBCAT_OK && st_neg != BOBCAT_OK) {
            st = BOBCAT_OK;
        } else if (st_pos != BOBCAT_OK && st_neg == BOBCAT_OK) {
            memcpy(staged_data, staged_neg, 8u);
            corrected = corr_neg;
            st = BOBCAT_OK;
        } else if (st_pos == BOBCAT_OK && st_neg == BOBCAT_OK) {
            if (corr_neg < corrected) {
                memcpy(staged_data, staged_neg, 8u);
                corrected = corr_neg;
                st = BOBCAT_OK;
            } else if (corrected < corr_neg) {
                st = BOBCAT_OK;
            } else {
                return stage_hard_fail();
            }
        } else {
            return (st_pos == BOBCAT_ERR_UNCORRECTABLE) ? stage_hard_fail() : st_pos;
        }
    } else {
        st = short_decode_hard_profile(np, unmasked_rx, arena, staged_data, &corrected);
        if (st != BOBCAT_OK) {
            return (st == BOBCAT_ERR_UNCORRECTABLE) ? stage_hard_fail() : st;
        }
    }

    bobcat_hard_result_t staged_rep{};
    staged_rep.status = BOBCAT_OK;
    staged_rep.kind = (corrected == 0u) ? BOBCAT_ORIGINAL_VALID : BOBCAT_ALGEBRAIC_CORRECTED;
    staged_rep.corrected = corrected;
    staged_rep.erased_used = 0u;
    staged_rep.failing_word_index = BOBCAT_NO_INDEX;

    bobcat::commit_bytes_exact(data, staged_data, geom.data_bytes);
    *report = staged_rep;
    bobcat::clear_workspace_diag(workspace);
    return BOBCAT_OK;
}

bobcat_status_t golay_short_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept {
    const bobcat::KernelTable *tbl = nullptr;
    bobcat_status_t st = bobcat::validate_context(ctx, &tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const GolayKernelTable *gk = select_golay_kernels(ctx->active_isa);
    if (gk == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }
    if (rx == nullptr || !bobcat::is_aligned_ptr(rx, alignof(bobcat_rx_t)) ||
        workspace.data == nullptr || data.data == nullptr ||
        report == nullptr || !bobcat::is_aligned_ptr(report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(rx, sizeof(*rx))) {
        return BOBCAT_ERR_OVERFLOW;
    }

    ProfileGeometry geom{};
    st = validate_golay_short_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat_golay_short_params_t np = normalize_short_params(*p);

    st = bobcat::validate_policy(rx->policy);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx->data.data == nullptr || rx->data.count != geom.obs_bits ||
        (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if (rx->reference.count > BOBCAT_MAX_OBSERVATIONS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else if (rx->reference.data == nullptr ||
               (rx->reference.width != 8u && rx->reference.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const size_t rx_data_bytes = rx->data.count * ((rx->data.width == 8u) ? 1u : 2u);
    size_t rx_ref_bytes = 0u;
    if (rx->reference.count > 0u &&
        (!bobcat::checked_mul_size(rx->reference.count, (rx->reference.width == 8u) ? 1u : 2u, &rx_ref_bytes) ||
         !bobcat::span_address_valid(rx->reference.data, rx_ref_bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (!bobcat::span_address_valid(rx->data.data, rx_data_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }

    const bobcat::SpanRef spans[9] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 9u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.bytes < geom.data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = bobcat::validate_workspace_span(workspace, kGolayShortWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat::clear_workspace_diag(workspace);

    const uint32_t pol_mult = ((np.flags & BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) != 0u) ? 2u : 1u;
    const uint32_t eff_looks = (rx->policy->looks > pol_mult) ? rx->policy->looks : pol_mult;

    bobcat::ArenaCursor arena{};
    if (!bobcat::ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    int16_t *llr_data_q8 = arena.alloc_array<int16_t>(64u);
    uint8_t *staged_payload = arena.alloc_array<uint8_t>(8u);
    SoftProposalOutput *prop = arena.alloc_array<SoftProposalOutput>(1u);
    if (llr_data_q8 == nullptr || staged_payload == nullptr || prop == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    st = bobcat::verify::ingest_llr_span_q8(
        *tbl, rx->data, rx->policy->llr_scale_q16, llr_data_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    uint32_t cand_checked = 0u;
    uint32_t cand_failed = 0u;
    st = score_reference_span_once(
        *tbl, *rx, &clamped, &ref_lo, &cand_checked, &cand_failed,
        np.profile, geom.mandatory_checks);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat_verify_result_t vr{};
    uint8_t polarity_flipped = 0u;
    bobcat::VerifiedTicket ticket{};
    bobcat_soft_result_t fail_diag{};
    st = evaluate_single_look_soft(
        *tbl, *gk, np, geom, *rx, llr_data_q8, clamped, ref_lo, cand_checked, cand_failed,
        eff_looks, arena, staged_payload, prop, &vr, &polarity_flipped, &ticket, &fail_diag);
    if (st != BOBCAT_OK) {
        if (st == BOBCAT_ERR_REJECTED_UNVERIFIED || st == BOBCAT_ERR_UNCORRECTABLE) {
            bobcat::stage_workspace_soft_diag(workspace, fail_diag);
        }
        return st;
    }

    bobcat_soft_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = prop->best_disagree_q8;
    staged_rep.second_metric = prop->second_disagree_q8;
    staged_rep.kind = (np.algorithm == BOBCAT_SHORT_ML)
        ? BOBCAT_SOFT_ML_CONFIRMED
        : BOBCAT_SOFT_LIST_CONFIRMED;
    staged_rep.corrected = prop->corrected_bits;
    staged_rep.iterations = prop->iterations;
    staged_rep.trials = prop->trials;

    st = ticket.commit_soft(
        data, staged_payload, geom.data_bytes, np.profile, 1u, staged_rep, report);
    if (st == BOBCAT_OK) {
        bobcat::clear_workspace_diag(workspace);
    }
    return st;
}

static bobcat_status_t ingest_batch_llr_q8(
    const bobcat::KernelTable &tbl,
    bobcat_llr_t span,
    uint32_t llr_scale_q16,
    int16_t *dst_q8,
    uint32_t *inout_clamped) noexcept {
    const size_t elem_bytes = (span.width == 8u) ? 1u : 2u;
    const uint8_t *raw = static_cast<const uint8_t *>(span.data);
    for (size_t off = 0u; off < span.count; off += BOBCAT_MAX_OBSERVATIONS) {
        const size_t cur = ((span.count - off) < BOBCAT_MAX_OBSERVATIONS)
            ? (span.count - off)
            : static_cast<size_t>(BOBCAT_MAX_OBSERVATIONS);
        bobcat_llr_t sub{ raw + off * elem_bytes, cur, span.width };
        bobcat_status_t st = bobcat::verify::ingest_llr_span_q8(
            tbl, sub, llr_scale_q16, dst_q8 + off, inout_clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
    }
    return BOBCAT_OK;
}

bobcat_status_t short_decode_batch_entry(
    const bobcat_context_t *ctx,
    const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx,
    size_t looks,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_short_batch_result_t *report,
    bobcat_short_look_t *look_reports,
    size_t look_report_count) noexcept {
    const bobcat::KernelTable *tbl = nullptr;
    bobcat_status_t st = bobcat::validate_context(ctx, &tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const GolayKernelTable *gk = select_golay_kernels(ctx->active_isa);
    if (gk == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }
    if (rx == nullptr || !bobcat::is_aligned_ptr(rx, alignof(bobcat_rx_t)) ||
        workspace.data == nullptr || data.data == nullptr ||
        report == nullptr || !bobcat::is_aligned_ptr(report, alignof(bobcat_short_batch_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(rx, sizeof(*rx))) {
        return BOBCAT_ERR_OVERFLOW;
    }

    if (looks < 1u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (look_reports == nullptr) {
        if (look_report_count != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (!bobcat::is_aligned_ptr(look_reports, alignof(bobcat_short_look_t))) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (look_report_count < looks) {
            return BOBCAT_ERR_BUFFER_TOO_SMALL;
        }
        if (look_report_count != looks) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    ProfileGeometry geom{};
    st = validate_golay_short_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    const bobcat_golay_short_params_t np = normalize_short_params(*p);

    st = bobcat::validate_policy(rx->policy);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (looks > 1u && rx->policy->tail_mode == BOBCAT_TAIL_CELL) {
        return BOBCAT_ERR_CALIBRATION;
    }

    const size_t pol_mult = ((np.flags & BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) != 0u)
        ? size_t{2}
        : size_t{1};
    size_t min_decl_looks = 0u;
    if (!bobcat::checked_mul_size(looks, pol_mult, &min_decl_looks)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (min_decl_looks > 1048576u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t eff_looks = (rx->policy->looks > static_cast<uint32_t>(min_decl_looks))
        ? rx->policy->looks
        : static_cast<uint32_t>(min_decl_looks);

    size_t expected_samples = 0u;
    if (!bobcat::checked_mul_size(looks, static_cast<size_t>(geom.obs_bits), &expected_samples)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (rx->data.data == nullptr || rx->data.count != expected_samples ||
        (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if (rx->reference.count > BOBCAT_MAX_OBSERVATIONS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else if (rx->reference.data == nullptr ||
               (rx->reference.width != 8u && rx->reference.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const size_t elem_bytes = (rx->data.width == 8u) ? 1u : 2u;
    size_t rx_data_bytes = 0u;
    if (!bobcat::checked_mul_size(rx->data.count, elem_bytes, &rx_data_bytes) ||
        !bobcat::span_address_valid(rx->data.data, rx_data_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    size_t rx_ref_bytes = 0u;
    if (rx->reference.count > 0u &&
        (!bobcat::checked_mul_size(rx->reference.count, (rx->reference.width == 8u) ? 1u : 2u, &rx_ref_bytes) ||
         !bobcat::span_address_valid(rx->reference.data, rx_ref_bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    size_t look_rep_bytes = 0u;
    if (look_reports != nullptr &&
        (!bobcat::checked_mul_size(looks, sizeof(bobcat_short_look_t), &look_rep_bytes) ||
         !bobcat::span_address_valid(look_reports, look_rep_bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }

    const bobcat::SpanRef spans[10] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
        { report, sizeof(*report), true },
        { look_reports, look_rep_bytes, true },
    };
    st = bobcat::check_no_writable_overlaps(spans, 10u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.bytes < geom.data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = bobcat::validate_workspace_span(workspace, kGolayShortWorkspaceBytes);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat::clear_workspace_diag(workspace);

    bobcat::ArenaCursor arena{};
    if (!bobcat::ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }

    int16_t *best_raw_q8 = arena.alloc_array<int16_t>(64u);
    int16_t *turyn_adj32 = arena.alloc_array<int16_t>(32u);
    int32_t *turyn_w3x64 = arena.alloc_array<int32_t>(192u);
    int32_t *turyn_lblk = arena.alloc_array<int32_t>(192u);
    uint8_t *staged_payload = arena.alloc_array<uint8_t>(8u);
    SoftProposalOutput *prop = arena.alloc_array<SoftProposalOutput>(1u);
    if (best_raw_q8 == nullptr || turyn_adj32 == nullptr || turyn_w3x64 == nullptr ||
        turyn_lblk == nullptr || staged_payload == nullptr || prop == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const uint64_t coset_mask = np.coset_mask;
    const bool strict_half_only =
        ((np.flags & BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE) != 0u) &&
        ((np.flags & BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) == 0u);
    const bool use_m17_turyn_fast = (np.profile == BOBCAT_SHORT_M17) && !strict_half_only;

    static constexpr size_t kMinSubroutineHeadroom = 163840u;
    static constexpr size_t kChunkLooks = 256u;

    // Stage all requested look_reports in Pass 1 whenever they fit with subroutine headroom
    // (fits up to ~13,600 looks single-pass inside the 512 KiB normative workspace).
    // For giant batches where looks*24B exceeds workspace, stream chunk_looks only after
    // ticket.validate_soft() succeeds and check every status before commit_soft().
    bool staged_all_looks = false;
    bobcat_short_look_t *all_looks = nullptr;
    if (look_reports != nullptr) {
        const size_t saved_lk = arena.mark();
        const size_t min_chunk_looks = (looks < kChunkLooks) ? looks : kChunkLooks;
        size_t need_lk_bytes = 0u;
        size_t min_chunk_bytes = 0u;
        size_t need_min = 0u;
        if (bobcat::checked_mul_size(looks, sizeof(bobcat_short_look_t), &need_lk_bytes) &&
            bobcat::checked_mul_size(min_chunk_looks * static_cast<size_t>(geom.obs_bits), sizeof(int16_t), &min_chunk_bytes) &&
            bobcat::checked_add_size(need_lk_bytes, min_chunk_bytes, &need_min) &&
            bobcat::checked_add_size(need_min, kMinSubroutineHeadroom, &need_min) &&
            saved_lk < workspace.bytes &&
            (workspace.bytes - saved_lk) >= need_min) {
            all_looks = arena.alloc_array<bobcat_short_look_t>(looks);
            if (all_looks != nullptr) {
                memset(all_looks, 0, look_rep_bytes);
                staged_all_looks = true;
            } else {
                (void)arena.rewind(saved_lk);
            }
        }
    }

    // For M17 Turyn fast path, stage all canonical Q8 looks when workspace permits so H0 rejects skip competing-mass work
    // without ever rereading raw caller memory. For all other profiles (or huge M17 batches), run strictly single-pass
    // over 256-look chunks using O(1) top-2 + deferred-best competing-mass tree.
    bool staged_all_q8 = false;
    int16_t *all_q8 = nullptr;
    if (use_m17_turyn_fast) {
        const size_t saved_try = arena.mark();
        size_t need_q8_bytes = 0u;
        size_t need_tot = 0u;
        if (bobcat::checked_mul_size(expected_samples, sizeof(int16_t), &need_q8_bytes) &&
            bobcat::checked_add_size(need_q8_bytes, kMinSubroutineHeadroom, &need_tot) &&
            (workspace.bytes > saved_try) &&
            ((workspace.bytes - saved_try) >= need_tot)) {
            all_q8 = arena.alloc_array<int16_t>(expected_samples);
            if (all_q8 != nullptr) {
                staged_all_q8 = true;
            } else {
                (void)arena.rewind(saved_try);
            }
        }
    }

    const size_t chunk_cap_looks = staged_all_q8 ? looks : ((looks < kChunkLooks) ? looks : kChunkLooks);
    int16_t *chunk_q8 = staged_all_q8
        ? all_q8
        : arena.alloc_array<int16_t>(chunk_cap_looks * static_cast<size_t>(geom.obs_bits));
    bobcat_short_look_t *chunk_looks =
        (look_reports != nullptr && !staged_all_looks)
            ? arena.alloc_array<bobcat_short_look_t>(chunk_cap_looks)
            : nullptr;
    if (chunk_q8 == nullptr || (look_reports != nullptr && !staged_all_looks && chunk_looks == nullptr)) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t clamped = 0u;
    int64_t ref_lo = 0;
    uint32_t cand_checked = 0u;
    uint32_t cand_failed = 0u;
    st = score_reference_span_once(
        *tbl, *rx, &clamped, &ref_lo, &cand_checked, &cand_failed,
        np.profile, geom.mandatory_checks);
    if (st != BOBCAT_OK) {
        return st;
    }

    const uint8_t *raw_bytes = static_cast<const uint8_t *>(rx->data.data);
    const uint32_t *ceil_tbl = bobcat::verify::logadd_ceil_table();

    bool have_best = false;
    bool best_adm = false;
    int64_t best_score_lo = INT64_MIN;
    int64_t best_margin = INT64_MIN;
    size_t best_s = 0u;

    // Single-pass O(1) competing-look tracker (used when !staged_all_q8).
    const bool track_comp_pass1 = (!staged_all_q8) && (looks > 1u) && (cand_failed == 0u);
    int64_t comp_tree[21]{};
    uint32_t comp_tree_mask = 0u;
    auto push_comp_tot = [&](int64_t val) noexcept {
        if (val == BOBCAT_LOG_ZERO) {
            return;
        }
        int64_t acc_v = val;
        uint32_t lvl = 0u;
        while (((comp_tree_mask >> lvl) & 1u) != 0u) {
            acc_v = bobcat::verify::logadd_hi_q16(comp_tree[lvl], acc_v);
            comp_tree_mask &= ~(1u << lvl);
            ++lvl;
        }
        comp_tree[lvl] = acc_v;
        comp_tree_mask |= (1u << lvl);
    };
    int64_t top0_hi = BOBCAT_LOG_ZERO;
    size_t top0_idx = SIZE_MAX;
    int64_t top1_hi = BOBCAT_LOG_ZERO;
    size_t top1_idx = SIZE_MAX;
    auto push_comp_best = [&](size_t idx, int64_t val) noexcept {
        if (val == BOBCAT_LOG_ZERO) {
            return;
        }
        if (top0_idx == SIZE_MAX || val > top0_hi) {
            top1_hi = top0_hi;
            top1_idx = top0_idx;
            top0_hi = val;
            top0_idx = idx;
        } else if (top1_idx == SIZE_MAX || val > top1_hi) {
            top1_hi = val;
            top1_idx = idx;
        }
    };
    bool have_deferred_best_tot = false;
    int64_t deferred_best_tot = BOBCAT_LOG_ZERO;

    auto compute_m17_comp = [&](const int16_t *cand_q8, int64_t *out_b, int64_t *out_t) noexcept {
        memset(turyn_adj32, 0, 32u * sizeof(int16_t));
        int64_t sum_abs = 0;
        for (uint32_t i = 0u; i < 24u; ++i) {
            int32_t v = static_cast<int32_t>(cand_q8[i]);
            if (((coset_mask >> i) & 1ULL) != 0ULL) {
                v = -v;
            }
            turyn_adj32[i] = static_cast<int16_t>(v);
            sum_abs += static_cast<int64_t>(v < 0 ? -v : v);
        }
        int64_t z_lo = 0;
        int64_t z_hi = 0;
        int64_t z_dis = 0;
        bobcat::verify::score_template_q8(
            *tbl, turyn_adj32, nullptr, 24u, 0u, &z_lo, &z_hi, &z_dis);
        const int64_t common_hi = z_hi + z_dis * int64_t{256};
        m17_look_competing_bounds(
            *gk, *rx->policy, turyn_adj32, sum_abs, common_hi,
            turyn_w3x64, turyn_lblk, out_b, out_t);
    };

    for (size_t base_s = 0u; base_s < looks; base_s += chunk_cap_looks) {
        const size_t cur_looks = ((looks - base_s) < chunk_cap_looks) ? (looks - base_s) : chunk_cap_looks;
        const size_t cur_samples = cur_looks * static_cast<size_t>(geom.obs_bits);
        bobcat_llr_t sub_span{};
        sub_span.data = raw_bytes + base_s * static_cast<size_t>(geom.obs_bits) * elem_bytes;
        sub_span.count = cur_samples;
        sub_span.width = rx->data.width;

        st = ingest_batch_llr_q8(
            *tbl, sub_span, rx->policy->llr_scale_q16, chunk_q8, &clamped);
        if (st != BOBCAT_OK) {
            return st;
        }

        if (use_m17_turyn_fast) {
            size_t chunk_best = 0u;
            gk->turyn_batch_scan(
                chunk_q8,
                cur_looks,
                static_cast<uint32_t>(coset_mask & 0xFFFFFFULL),
                np.flags,
                rx->policy->model,
                ceil_tbl,
                turyn_adj32,
                turyn_w3x64,
                (all_looks != nullptr) ? (all_looks + base_s) : nullptr,
                &chunk_best);

            const int16_t *cand_q8 = chunk_q8 + chunk_best * 24u;
            bool became_new_best = false;
            if (!have_best && staged_all_q8) {
                have_best = true;
                best_s = base_s + chunk_best;
                memcpy(best_raw_q8, cand_q8, 24u * sizeof(int16_t));
                became_new_best = true;
            } else {
                bool c_adm = false;
                int64_t c_score = 0;
                int64_t c_margin = 0;
                st = summarize_look_generic(
                    *tbl, *gk, np, geom, *rx->policy, cand_q8, cand_checked, cand_failed,
                    arena, &c_adm, &c_score, &c_margin, nullptr);
                if (st != BOBCAT_OK) {
                    return st;
                }
                const bool better =
                    !have_best ||
                    (c_adm && !best_adm) ||
                    (c_adm == best_adm &&
                     (c_score > best_score_lo || (c_score == best_score_lo && c_margin > best_margin)));
                if (better) {
                    have_best = true;
                    best_adm = c_adm;
                    best_score_lo = c_score;
                    best_margin = c_margin;
                    best_s = base_s + chunk_best;
                    memcpy(best_raw_q8, cand_q8, 24u * sizeof(int16_t));
                    became_new_best = true;
                }
            }
            if (track_comp_pass1) {
                for (size_t ls = 0u; ls < cur_looks; ++ls) {
                    const size_t cur_s = base_s + ls;
                    int64_t lk_best_hi = BOBCAT_LOG_ZERO;
                    int64_t lk_tot_hi = BOBCAT_LOG_ZERO;
                    compute_m17_comp(chunk_q8 + ls * 24u, &lk_best_hi, &lk_tot_hi);
                    push_comp_best(cur_s, lk_best_hi);
                    if (became_new_best && cur_s == best_s) {
                        if (have_deferred_best_tot) {
                            push_comp_tot(deferred_best_tot);
                        }
                        deferred_best_tot = lk_tot_hi;
                        have_deferred_best_tot = true;
                    } else {
                        push_comp_tot(lk_tot_hi);
                    }
                }
            }
        } else {
            for (size_t ls = 0u; ls < cur_looks; ++ls) {
                const size_t cur_s = base_s + ls;
                const int16_t *cand_q8 = chunk_q8 + ls * static_cast<size_t>(geom.obs_bits);
                bool c_adm = false;
                int64_t c_score = 0;
                int64_t c_margin = 0;
                int64_t lk_best_hi = BOBCAT_LOG_ZERO;
                int64_t lk_tot_hi = BOBCAT_LOG_ZERO;
                st = summarize_look_generic(
                    *tbl, *gk, np, geom, *rx->policy, cand_q8, cand_checked, cand_failed,
                    arena, &c_adm, &c_score, &c_margin,
                    (all_looks != nullptr) ? &all_looks[cur_s] : nullptr,
                    track_comp_pass1 ? &lk_best_hi : nullptr,
                    track_comp_pass1 ? &lk_tot_hi : nullptr);
                if (st != BOBCAT_OK) {
                    return st;
                }
                const bool better =
                    !have_best ||
                    (c_adm && !best_adm) ||
                    (c_adm == best_adm &&
                     (c_score > best_score_lo || (c_score == best_score_lo && c_margin > best_margin)));
                if (better) {
                    if (track_comp_pass1 && have_deferred_best_tot) {
                        push_comp_tot(deferred_best_tot);
                    }
                    have_best = true;
                    best_adm = c_adm;
                    best_score_lo = c_score;
                    best_margin = c_margin;
                    best_s = cur_s;
                    memcpy(best_raw_q8, cand_q8, geom.obs_bits * sizeof(int16_t));
                    if (track_comp_pass1) {
                        push_comp_best(cur_s, lk_best_hi);
                        deferred_best_tot = lk_tot_hi;
                        have_deferred_best_tot = true;
                    }
                } else if (track_comp_pass1) {
                    push_comp_best(cur_s, lk_best_hi);
                    push_comp_tot(lk_tot_hi);
                }
            }
        }
    }

    int64_t comp_best_cand_hi = BOBCAT_LOG_ZERO;
    int64_t comp_total_mass_hi = BOBCAT_LOG_ZERO;
    if (looks > 1u && cand_failed == 0u) {
        if (track_comp_pass1) {
            comp_best_cand_hi = (top0_idx != best_s) ? top0_hi : top1_hi;
            for (uint32_t lvl = 0u; lvl < 21u; ++lvl) {
                if (((comp_tree_mask >> lvl) & 1u) != 0u) {
                    comp_total_mass_hi = bobcat::verify::logadd_hi_q16(comp_total_mass_hi, comp_tree[lvl]);
                }
            }
        } else {
            // staged_all_q8 == true (M17 Turyn fast path): all canonical Q8 looks are already in workspace;
            // skip competing-mass work entirely on H0 NP failures without ever rereading raw caller memory.
            int64_t win_score_lo = best_score_lo;
            bool win_adm = best_adm;
            int64_t dummy_margin = 0;
            st = summarize_look_generic(
                *tbl, *gk, np, geom, *rx->policy, best_raw_q8, cand_checked, cand_failed,
                arena, &win_adm, &win_score_lo, &dummy_margin, nullptr);
            if (st != BOBCAT_OK) {
                return st;
            }
            const int64_t eff_prior_lo =
                (strict_half_only && is_antipodal_short_profile(np.profile))
                    ? (geom.prior_lo_q16 - int64_t{65536})
                    : geom.prior_lo_q16;
            const int64_t win_e_np_q16 = (rx->policy->model == BOBCAT_MODEL_SIGN)
                ? (ref_lo + win_score_lo - eff_prior_lo)
                : ref_lo;
            const uint32_t j_looks = bobcat::ceil_log2_u32(eff_looks);
            const int64_t np_thresh_q16 =
                static_cast<int64_t>(rx->policy->fa_bits + j_looks) * int64_t{65536};

            if (win_adm && win_e_np_q16 >= np_thresh_q16) {
                for (size_t s = 0u; s < looks; ++s) {
                    if (s == best_s) {
                        continue;
                    }
                    int64_t lk_best_hi = BOBCAT_LOG_ZERO;
                    int64_t lk_tot_hi = BOBCAT_LOG_ZERO;
                    compute_m17_comp(all_q8 + s * 24u, &lk_best_hi, &lk_tot_hi);
                    if (comp_best_cand_hi == BOBCAT_LOG_ZERO || lk_best_hi > comp_best_cand_hi) {
                        comp_best_cand_hi = lk_best_hi;
                    }
                    push_comp_tot(lk_tot_hi);
                }
                for (uint32_t lvl = 0u; lvl < 21u; ++lvl) {
                    if (((comp_tree_mask >> lvl) & 1u) != 0u) {
                        comp_total_mass_hi = bobcat::verify::logadd_hi_q16(comp_total_mass_hi, comp_tree[lvl]);
                    }
                }
            }
        }
    }

    bobcat_verify_result_t vr{};
    uint8_t polarity_flipped = 0u;
    bobcat::VerifiedTicket ticket{};
    bobcat_soft_result_t fail_diag{};
    st = evaluate_single_look_soft(
        *tbl, *gk, np, geom, *rx, best_raw_q8, clamped, ref_lo, cand_checked, cand_failed,
        eff_looks, arena, staged_payload, prop, &vr, &polarity_flipped, &ticket, &fail_diag,
        looks, comp_best_cand_hi, comp_total_mass_hi);
    if (st != BOBCAT_OK) {
        if (st == BOBCAT_ERR_REJECTED_UNVERIFIED || st == BOBCAT_ERR_UNCORRECTABLE) {
            bobcat::stage_workspace_soft_diag(workspace, fail_diag);
        }
        return st;
    }

    bobcat_soft_result_t staged_vtc_rep{};
    staged_vtc_rep.verify = vr;
    staged_vtc_rep.best_metric = prop->best_disagree_q8;
    staged_vtc_rep.second_metric = prop->second_disagree_q8;
    staged_vtc_rep.kind = (np.algorithm == BOBCAT_SHORT_ML)
        ? BOBCAT_SOFT_ML_CONFIRMED
        : BOBCAT_SOFT_LIST_CONFIRMED;
    staged_vtc_rep.corrected = prop->corrected_bits;
    staged_vtc_rep.iterations = prop->iterations;
    staged_vtc_rep.trials = static_cast<uint32_t>(looks);

    st = ticket.validate_soft(
        data, staged_payload, geom.data_bytes, np.profile, 1u, staged_vtc_rep, &staged_vtc_rep);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat_short_batch_result_t staged_batch_rep{};
    staged_batch_rep.verify = vr;
    staged_batch_rep.best_metric = prop->best_disagree_q8;
    staged_batch_rep.second_metric = prop->second_disagree_q8;
    staged_batch_rep.llr_margin = (prop->second_disagree_q8 == INT64_MAX)
        ? INT64_MAX
        : (prop->second_disagree_q8 - prop->best_disagree_q8);
    staged_batch_rep.hypothesis_index = static_cast<uint32_t>(best_s);
    staged_batch_rep.kind = staged_vtc_rep.kind;
    staged_batch_rep.corrected = prop->corrected_bits;
    staged_batch_rep.effective_looks = eff_looks;
    staged_batch_rep.polarity_flipped = polarity_flipped;

    if (look_reports != nullptr && !staged_all_looks) {
        // Verification & ticket.validate_soft() already succeeded; stream per-look reports
        // with full status checking before commit_soft() publishes data and *report.
        for (size_t base_s = 0u; base_s < looks; base_s += chunk_cap_looks) {
            const size_t cur_looks = ((looks - base_s) < chunk_cap_looks) ? (looks - base_s) : chunk_cap_looks;
            memset(chunk_looks, 0, cur_looks * sizeof(bobcat_short_look_t));
            uint32_t dummy_clamp = 0u;
            bobcat_llr_t sub_span{};
            sub_span.data = raw_bytes + base_s * static_cast<size_t>(geom.obs_bits) * elem_bytes;
            sub_span.count = cur_looks * static_cast<size_t>(geom.obs_bits);
            sub_span.width = rx->data.width;
            st = ingest_batch_llr_q8(
                *tbl, sub_span, rx->policy->llr_scale_q16, chunk_q8, &dummy_clamp);
            if (st != BOBCAT_OK) {
                return st;
            }
            if (use_m17_turyn_fast) {
                size_t dummy_best = 0u;
                gk->turyn_batch_scan(
                    chunk_q8,
                    cur_looks,
                    static_cast<uint32_t>(coset_mask & 0xFFFFFFULL),
                    np.flags,
                    rx->policy->model,
                    ceil_tbl,
                    turyn_adj32,
                    turyn_w3x64,
                    chunk_looks,
                    &dummy_best);
            } else {
                for (size_t ls = 0u; ls < cur_looks; ++ls) {
                    bool d_adm = false;
                    int64_t d_score = 0;
                    int64_t d_margin = 0;
                    st = summarize_look_generic(
                        *tbl, *gk, np, geom, *rx->policy,
                        chunk_q8 + ls * static_cast<size_t>(geom.obs_bits),
                        cand_checked, cand_failed, arena,
                        &d_adm, &d_score, &d_margin, &chunk_looks[ls]);
                    if (st != BOBCAT_OK) {
                        return st;
                    }
                }
            }
            memcpy(
                look_reports + base_s,
                chunk_looks,
                cur_looks * sizeof(bobcat_short_look_t));
        }
    }

    bobcat_soft_result_t commit_sink{};
    st = ticket.commit_soft(
        data, staged_payload, geom.data_bytes, np.profile, 1u, staged_vtc_rep, &commit_sink);
    if (st != BOBCAT_OK) {
        return st;
    }
    *report = staged_batch_rep;
    if (look_reports != nullptr && staged_all_looks) {
        memcpy(look_reports, all_looks, look_rep_bytes);
    }
    bobcat::clear_workspace_diag(workspace);
    return BOBCAT_OK;
}

} // namespace bobcat::golay
