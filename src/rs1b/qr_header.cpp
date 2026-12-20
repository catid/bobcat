/*
 * Bobcat (BOBCAT_1.0) — QR Format (15,5) & Version (18,6) 1/2-copy Soft-ML + VTC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "rs1b/internal.hpp"
#include "core/arena.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

namespace bobcat::rs1b {

namespace {

static constexpr size_t kQrHeaderNormativeWsBytes = 16384u;
// ceil(65536 * log2(34)) = 333410, floor(65536 * log2(34)) = 333409
static constexpr int64_t kLog2_32_Q16 = 5 * 65536;
static constexpr int64_t kLog2_34_CeilQ16 = 333410;
static constexpr int64_t kLog2_34_FloorQ16 = 333409;

struct QrCodebooks {
    uint16_t format15[32];  // a = 0..31 -> (a << 10) ^ rem(a << 10, 0x537) ^ 0x5412
    uint32_t version18[34]; // idx = 0..33 (v = 7..40) -> (v << 12) ^ rem(v << 12, 0x1f25)
};

consteval uint32_t ce_bch_rem(uint32_t shifted, uint32_t gen, uint32_t gen_deg) noexcept {
    uint32_t v = shifted;
    for (int bit = 31; bit >= static_cast<int>(gen_deg); --bit) {
        if (((v >> static_cast<uint32_t>(bit)) & 1u) != 0u) {
            v ^= (gen << (static_cast<uint32_t>(bit) - gen_deg));
        }
    }
    return v;
}

consteval QrCodebooks build_qr_codebooks() noexcept {
    QrCodebooks cb{};
    for (uint32_t a = 0u; a < 32u; ++a) {
        const uint32_t sh = a << 10u;
        cb.format15[a] = static_cast<uint16_t>((sh ^ ce_bch_rem(sh, 0x537u, 10u)) ^ 0x5412u);
    }
    for (uint32_t idx = 0u; idx < 34u; ++idx) {
        const uint32_t v = 7u + idx;
        const uint32_t sh = v << 12u;
        cb.version18[idx] = (sh ^ ce_bch_rem(sh, 0x1f25u, 12u));
    }
    return cb;
}

static constexpr QrCodebooks kQrCodebooks = build_qr_codebooks();
static_assert(kQrCodebooks.format15[0] == 0x5412u, "Section 3.2 format(0)=0x5412 mismatch");
static_assert(kQrCodebooks.version18[0] == 0x07c94u, "Section 3.2 version(7)=0x07c94 mismatch");

struct alignas(64) QrHeaderScratch {
    alignas(64) int16_t llrs_q8[64];
    alignas(64) int16_t ref_q8[256];
    int32_t sum_llr32[24];
    int64_t dis_q8[36];
    int64_t lo_q16[36];
    int64_t hi_q16[36];
    uint32_t word_bits[36];
    uint8_t sym_val[36];
    uint32_t order[36];
    bobcat_candidate_t cands[36];
    alignas(64) uint8_t verify_ws[4608];
};

static bobcat_status_t validate_qr_params(const bobcat_qr_header_params_t *p) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_qr_header_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->struct_bytes != sizeof(bobcat_qr_header_params_t)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if ((p->profile != BOBCAT_QR_FORMAT && p->profile != BOBCAT_QR_VERSION) ||
        (p->copies != 1u && p->copies != 2u)) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    return BOBCAT_OK;
}

} // namespace

bobcat_status_t qr_header_workspace_bytes_entry(
    const bobcat_qr_header_params_t *p,
    size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = validate_qr_params(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[2] = {
        { p, sizeof(*p), false },
        { bytes, sizeof(*bytes), true },
    };
    st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = kQrHeaderNormativeWsBytes;
    return BOBCAT_OK;
}

bobcat_status_t qr_header_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_qr_header_params_t *p,
    uint8_t value,
    bobcat_rw_t workspace,
    bobcat_rw_t codeword) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_qr_params(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.data == nullptr || codeword.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const SpanRef spans[4] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { workspace.data, workspace.bytes, true },
        { codeword.data, codeword.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 4u);
    if (st != BOBCAT_OK) {
        return st;
    }

    const bool is_fmt15 = (p->profile == BOBCAT_QR_FORMAT);
    if (is_fmt15) {
        if (value > 31u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (value < 7u || value > 40u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    const uint32_t word_len = is_fmt15 ? 15u : 18u;
    const uint32_t total_bits = p->copies * word_len;
    const size_t req_bytes = static_cast<size_t>((total_bits + 7u) >> 3u);
    if (codeword.bytes < req_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, kQrHeaderNormativeWsBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    uint8_t *staged = arena.alloc_array<uint8_t>(8u);
    if (staged == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    __builtin_memset(staged, 0, 8u);

    const uint32_t wbits = is_fmt15
        ? static_cast<uint32_t>(kQrCodebooks.format15[value])
        : kQrCodebooks.version18[value - 7u];

    for (uint32_t copy = 0u; copy < p->copies; ++copy) {
        for (uint32_t j = 0u; j < word_len; ++j) {
            if (((wbits >> (word_len - 1u - j)) & 1u) != 0u) {
                const uint32_t idx = copy * word_len + j;
                staged[idx >> 3u] = static_cast<uint8_t>(
                    staged[idx >> 3u] | (1u << (7u - (idx & 7u))));
            }
        }
    }

    commit_bytes_exact(codeword, staged, req_bytes);
    return BOBCAT_OK;
}

bobcat_status_t qr_header_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_qr_header_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    uint8_t *value,
    bobcat_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_qr_params(p);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx == nullptr || !is_aligned_ptr(rx, alignof(bobcat_rx_t)) ||
        value == nullptr || report == nullptr || !is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    st = validate_policy(rx->policy, /*require_positive_channel=*/false);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx->data.reserved != 0u || rx->reference.reserved != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }

    const uint32_t word_len = (p->profile == BOBCAT_QR_FORMAT) ? 15u : 18u;
    const size_t total_obs = static_cast<size_t>(p->copies) * static_cast<size_t>(word_len);
    if (rx->data.data == nullptr || rx->data.count != total_obs ||
        (rx->data.width != 8u && rx->data.width != 16u) ||
        (rx->data.width == 16u && !is_aligned_ptr(rx->data.data, alignof(int16_t)))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t data_bytes = rx->data.count * ((rx->data.width == 8u) ? 1u : 2u);
    if (!span_address_valid(rx->data.data, data_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }

    size_t ref_bytes = 0u;
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (rx->reference.count > 256u || rx->reference.data == nullptr ||
            (rx->reference.width != 8u && rx->reference.width != 16u) ||
            (rx->reference.width == 16u && !is_aligned_ptr(rx->reference.data, alignof(int16_t)))) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        ref_bytes = rx->reference.count * ((rx->reference.width == 8u) ? 1u : 2u);
        if (!span_address_valid(rx->reference.data, ref_bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
    }

    const SpanRef spans[9] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, data_bytes, false },
        { rx->reference.data, ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { value, 1u, true },
        { report, sizeof(*report), true },
    };
    st = check_no_writable_overlaps(spans, 9u);
    if (st != BOBCAT_OK) {
        return st;
    }
    st = validate_workspace_span(workspace, kQrHeaderNormativeWsBytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    QrHeaderScratch *qs = arena.alloc_array<QrHeaderScratch>(1u);
    if (qs == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const bobcat_verify_policy_t &pol = *rx->policy;
    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(core_tbl[0], rx->data, pol.llr_scale_q16, qs->llrs_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    if (rx->reference.count > 0u) {
        st = verify::ingest_llr_span_q8(core_tbl[0], rx->reference, pol.llr_scale_q16, qs->ref_q8, &clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
        for (size_t i = 0u; i < rx->reference.count; ++i) {
            if (qs->ref_q8[i] != 0) {
                has_nonzero_ref = true;
                break;
            }
        }
        int64_t ref_hi = 0, ref_dis = 0;
        verify::score_template_q8(
            core_tbl[0], qs->ref_q8, nullptr, rx->reference.count, 0u, &ref_lo, &ref_hi, &ref_dis);
    }

    // Compute exact common_lo / common_hi over all individual observations (no double-counting!)
    int64_t common_lo = 0;
    int64_t common_hi = 0;
    int64_t zero_dis = 0;
    verify::score_template_q8(
        core_tbl[0], qs->llrs_q8, nullptr, total_obs, 0u, &common_lo, &common_hi, &zero_dis);
    // Notice score_template_q8 with template_bits_msb == nullptr sets bit == 0 everywhere,
    // so `zero_dis` IS base_dis0_q8 = sum_{obs: ell < 0} |ell|, and common_lo = orig_common_lo - 256*zero_dis!
    const int64_t orig_common_lo = common_lo + zero_dis * int64_t{256};
    const int64_t orig_common_hi = common_hi + zero_dis * int64_t{256};

    // Sum copy LLRs in 32 bits (Section 3.2 item 8)
    for (uint32_t j = 0u; j < word_len; ++j) {
        int32_t s32 = static_cast<int32_t>(qs->llrs_q8[j]);
        if (p->copies == 2u) {
            s32 += static_cast<int32_t>(qs->llrs_q8[word_len + j]);
        }
        qs->sum_llr32[j] = s32;
    }

    const size_t m_count = (p->profile == BOBCAT_QR_FORMAT) ? 32u : 34u;
    const int64_t prior_lo_q16 = (p->profile == BOBCAT_QR_FORMAT) ? kLog2_32_Q16 : kLog2_34_CeilQ16;
    const int64_t prior_hi_q16 = (p->profile == BOBCAT_QR_FORMAT) ? kLog2_32_Q16 : kLog2_34_FloorQ16;
    const uint32_t res_rank = (p->profile == BOBCAT_QR_FORMAT) ? 10u : 12u;

    int32_t w_by_bit[20] = { 0 };
    for (uint32_t b = 0u; b < word_len; ++b) {
        w_by_bit[b] = qs->sum_llr32[word_len - 1u - b];
    }
    int32_t nib_lut[5][16];
    const uint32_t n_nib_groups = (word_len + 3u) >> 2u;
    for (uint32_t g = 0u; g < n_nib_groups; ++g) {
        const int32_t b0 = w_by_bit[4u * g + 0u];
        const int32_t b1 = w_by_bit[4u * g + 1u];
        const int32_t b2 = w_by_bit[4u * g + 2u];
        const int32_t b3 = w_by_bit[4u * g + 3u];
        int32_t *t = nib_lut[g];
        t[0] = 0;          t[1] = b0;          t[2] = b1;          t[3] = b0 + b1;
        t[4] = b2;         t[5] = b0 + b2;     t[6] = b1 + b2;     t[7] = t[3] + b2;
        t[8] = b3;         t[9] = b0 + b3;     t[10] = b1 + b3;    t[11] = t[3] + b3;
        t[12] = t[4] + b3; t[13] = t[5] + b3;  t[14] = t[6] + b3;  t[15] = t[7] + b3;
    }

    const bool is_fmt15 = (p->profile == BOBCAT_QR_FORMAT);
    for (size_t idx = 0u; idx < m_count; ++idx) {
        const uint32_t wbits = is_fmt15
            ? static_cast<uint32_t>(kQrCodebooks.format15[idx])
            : kQrCodebooks.version18[idx];
        const uint8_t sval = is_fmt15
            ? static_cast<uint8_t>(idx)
            : static_cast<uint8_t>(7u + idx);

        int32_t d32 = nib_lut[0][wbits & 15u] +
                      nib_lut[1][(wbits >> 4u) & 15u] +
                      nib_lut[2][(wbits >> 8u) & 15u] +
                      nib_lut[3][(wbits >> 12u) & 15u];
        if (!is_fmt15) {
            d32 += nib_lut[4][(wbits >> 16u) & 3u];
        }
        const int64_t delta_sum = static_cast<int64_t>(d32);
        const int64_t dis_q8 = zero_dis + delta_sum;
        qs->dis_q8[idx] = dis_q8;
        qs->word_bits[idx] = wbits;
        qs->sym_val[idx] = sval;
        qs->order[idx] = static_cast<uint32_t>(idx);

        if (pol.model == BOBCAT_MODEL_REFERENCE) {
            qs->lo_q16[idx] = -dis_q8 * int64_t{256} - prior_lo_q16;
            qs->hi_q16[idx] = -dis_q8 * int64_t{256} - prior_hi_q16;
        } else {
            qs->lo_q16[idx] = orig_common_lo - dis_q8 * int64_t{256} - prior_lo_q16;
            qs->hi_q16[idx] = orig_common_hi - dis_q8 * int64_t{256} - prior_hi_q16;
        }
    }

    // Sort candidates ascending by dis_q8 (descending likelihood), tie-break by packed wire bits
    for (size_t i = 1u; i < m_count; ++i) {
        const uint32_t key = qs->order[i];
        size_t pos = i;
        while (pos > 0u) {
            const uint32_t prv = qs->order[pos - 1u];
            if (qs->dis_q8[prv] < qs->dis_q8[key] ||
                (qs->dis_q8[prv] == qs->dis_q8[key] && qs->word_bits[prv] < qs->word_bits[key])) {
                break;
            }
            qs->order[pos] = prv;
            --pos;
        }
        qs->order[pos] = key;
    }

    uint32_t checked_mask = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_SYNTAX | BOBCAT_CHECK_REENCODE;
    uint32_t failed_mask = 0u;
    if ((pol.required_checks & BOBCAT_CHECK_SYNC) != 0u) {
        checked_mask |= BOBCAT_CHECK_SYNC;
        if (!has_nonzero_ref || ref_lo < 0) {
            failed_mask |= BOBCAT_CHECK_SYNC;
        }
    }

    for (size_t c = 0u; c < m_count; ++c) {
        const uint32_t orig = qs->order[c];
        qs->cands[c].log_mass_lo = qs->lo_q16[orig];
        qs->cands[c].log_mass_hi = qs->hi_q16[orig];
        qs->cands[c].index = static_cast<uint32_t>(c);
        qs->cands[c].checked = checked_mask;
        qs->cands[c].failed = failed_mask;
        qs->cands[c].residual_rank = res_rank;
    }

    const bool equal_best_tie = (qs->dis_q8[qs->order[0]] == qs->dis_q8[qs->order[1]]);

    bobcat_evidence_t ev{};
    ev.struct_bytes = static_cast<uint32_t>(sizeof(ev));
    ev.abi_version = BOBCAT_ABI_VERSION;
    ev.flags = (pol.tail_mode == BOBCAT_TAIL_ANALYTIC ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u) |
               (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (equal_best_tie ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    ev.reserved = 0u;
    ev.reference_lo = ref_lo;
    ev.omitted_hi = BOBCAT_LOG_ZERO;

    size_t req_vws = 0u;
    st = bobcat_verify_workspace_bytes(m_count, &req_vws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        core_tbl[0], pol, ev, qs->cands, m_count, { qs->verify_ws, req_vws }, &vr,
        verify::with_rx_widths(verify::make_qr_header_cell_tag(p->profile, p->copies), *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= m_count) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    const uint32_t win_orig = qs->order[vr.winner];
    const uint8_t staged_val = qs->sym_val[win_orig];
    const uint32_t win_wbits = qs->word_bits[win_orig];

    uint32_t changed_bits = 0u;
    for (uint32_t copy = 0u; copy < p->copies; ++copy) {
        for (uint32_t j = 0u; j < word_len; ++j) {
            const uint32_t hard_bit = (qs->llrs_q8[copy * word_len + j] < 0) ? 1u : 0u;
            const uint32_t cw_bit = (win_wbits >> (word_len - 1u - j)) & 1u;
            if (hard_bit != cw_bit) {
                ++changed_bits;
            }
        }
    }

    bobcat_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = qs->dis_q8[qs->order[0]];
    staged_rep.second_metric = qs->dis_q8[qs->order[1]];
    staged_rep.kind = BOBCAT_SOFT_ML_CONFIRMED;
    staged_rep.corrected = changed_bits;
    staged_rep.iterations = 0u;
    staged_rep.trials = static_cast<uint32_t>(m_count);

    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, &staged_val, 1u, kProfileTagQrHeader, 1u, vr)) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    return ticket.commit_soft({ value, 1u }, &staged_val, 1u, kProfileTagQrHeader, 1u, staged_rep, report);
}

} // namespace bobcat::rs1b
