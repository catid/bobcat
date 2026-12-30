/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — RS1B workspace query, systematic encoder & atomic batch hard BDD
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "rs1b/internal.hpp"
#include "rs1b/kernels.hpp"
#include "core/arena.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/private.hpp"

#include <string.h>

namespace bobcat::rs1b {

namespace {

static bool compute_rs1b_normative_ws(uint32_t n, size_t words, size_t *out_bytes) noexcept {
    // R(words * (n + 64)) + 524288 for words = 1..4096
    size_t per_word = 0u;
    size_t region1_raw = 0u;
    size_t region1_aligned = 0u;
    size_t total = 0u;
    if (!checked_add_size(static_cast<size_t>(n), static_cast<size_t>(64u), &per_word) ||
        !checked_mul_size(words, per_word, &region1_raw) ||
        !round_up_64(region1_raw, &region1_aligned) ||
        !checked_add_size(region1_aligned, static_cast<size_t>(524288u), &total)) {
        return false;
    }
    *out_bytes = total;
    return true;
}

static inline void init_hard_result_record(
    bobcat_hard_result_t *rep,
    uint32_t kind,
    uint32_t corrected_syms,
    uint32_t erased_cnt) noexcept {
    rep->status = BOBCAT_OK;
    rep->kind = kind;
    rep->corrected = corrected_syms;
    rep->erased_used = erased_cnt;
    rep->failing_word_index = BOBCAT_NO_INDEX;
}

static inline void init_hard_uncorrectable_record(
    bobcat_hard_result_t *rep,
    uint32_t erased_cnt,
    uint32_t word_idx) noexcept {
    rep->status = BOBCAT_ERR_UNCORRECTABLE;
    rep->kind = 0u;
    rep->corrected = 0u;
    rep->erased_used = erased_cnt;
    rep->failing_word_index = word_idx;
}

static void populate_failed_tile_diag(
    const Rs1bKernelTable &kt,
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    uint32_t rep_id,
    size_t base,
    size_t tile,
    const uint8_t *rx_in,
    const uint8_t *er_in,
    const Rs1bBatch64Scratch *opt_b64,
    Rs1bSingleScratch *sc,
    bobcat_hard_result_t *staged_reps) noexcept {
    const uint32_t n = plan.n;
    for (size_t l = 0u; l < tile; ++l) {
        const size_t w = base + l;
        if (opt_b64 != nullptr && opt_b64->lane_ok[l] != 0u) {
            const uint32_t e_cnt = opt_b64->e_cnt[l];
            const uint32_t chg_out = opt_b64->chg_out_cnt[l];
            const uint32_t kind = (chg_out > 0u)
                ? BOBCAT_ALGEBRAIC_CORRECTED
                : ((e_cnt > 0u) ? BOBCAT_ERASURE_RECOVERED : BOBCAT_ORIGINAL_VALID);
            init_hard_result_record(&staged_reps[w], kind, opt_b64->tot_chg_cnt[l], e_cnt);
            continue;
        }
        const uint8_t *r_ptr = rx_in + w * n;
        const uint8_t *e_ptr = (er_in != nullptr) ? (er_in + w * n) : nullptr;
        kt.map_basis(gf, r_ptr, sc->rx_aes, n, rep_id, /*to_aes=*/true);
        uint32_t e_cnt = 0u;
        uint32_t chg_out = 0u;
        uint32_t total_changed = 0u;
        if (!kt.decode_1cw_aes(gf, plan, sc->rx_aes, e_ptr, sc->corr_aes, sc, &e_cnt, &chg_out, &total_changed)) {
            init_hard_uncorrectable_record(&staged_reps[w], e_cnt, static_cast<uint32_t>(w));
        } else {
            const uint32_t kind = (chg_out > 0u)
                ? BOBCAT_ALGEBRAIC_CORRECTED
                : ((e_cnt > 0u) ? BOBCAT_ERASURE_RECOVERED : BOBCAT_ORIGINAL_VALID);
            init_hard_result_record(&staged_reps[w], kind, total_changed, e_cnt);
        }
    }
}

} // namespace

bobcat_status_t rs1b_workspace_bytes_entry(
    const bobcat_rs1b_params_t *p,
    size_t words,
    size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    uint32_t rep_id = 0u;
    bobcat_status_t st = validate_rs1b_params(p, /*require_soft_mode=*/false, &rep_id);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (words < 1u || words > BOBCAT_MAX_WORDS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const SpanRef spans[2] = {
        { p, sizeof(*p), false },
        { bytes, sizeof(*bytes), true },
    };
    st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    size_t req = 0u;
    if (!compute_rs1b_normative_ws(p->n, words, &req)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    *bytes = req;
    return BOBCAT_OK;
}

bobcat_status_t rs1b_encode_planned(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const Rs1bPlan *cached_plan,
    size_t words,
    bobcat_ro_t messages,
    bobcat_rw_t workspace,
    bobcat_rw_t codewords) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    (void)core_tbl;

    uint32_t rep_id = 0u;
    if (cached_plan != nullptr) {
        rep_id = cached_plan->rep_id;
    } else {
        st = validate_rs1b_params(p, /*require_soft_mode=*/false, &rep_id);
        if (st != BOBCAT_OK) {
            return st;
        }
    }
    if (words < 1u || words > BOBCAT_MAX_WORDS ||
        messages.data == nullptr || codewords.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    size_t req_msg_bytes = 0u;
    size_t req_cw_bytes = 0u;
    size_t req_ws_bytes = 0u;
    if (!checked_mul_size(words, static_cast<size_t>(p->k), &req_msg_bytes) ||
        !checked_mul_size(words, static_cast<size_t>(p->n), &req_cw_bytes) ||
        !compute_rs1b_normative_ws(p->n, words, &req_ws_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (!span_address_valid(messages.data, messages.bytes) ||
        !span_address_valid(codewords.data, codewords.bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (messages.bytes != req_msg_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { messages.data, messages.bytes, false },
        { workspace.data, workspace.bytes, true },
        { codewords.data, codewords.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (codewords.bytes < req_cw_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, req_ws_bytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    const Rs1bKernelTable *kt = select_rs1b_kernels(ctx->active_isa);
    if (kt == nullptr) {
        return BOBCAT_ERR_INTERNAL;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    Rs1bPlan *scratch_plan = (cached_plan == nullptr) ? arena.alloc_array<Rs1bPlan>(1u) : nullptr;
    Rs1bSingleScratch *sc = arena.alloc_array<Rs1bSingleScratch>(1u);
    if ((cached_plan == nullptr && scratch_plan == nullptr) || sc == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const Gf8Tables &gf = gf8_tables();
    const Rs1bPlan *plan = (cached_plan != nullptr)
        ? cached_plan
        : resolve_rs1b_plan(*p, rep_id, scratch_plan);

    const uint32_t n = plan->n;
    const uint32_t k = plan->k;
    const uint32_t r = plan->r;
    const uint8_t *msg_in = static_cast<const uint8_t *>(messages.data);
    uint8_t *cw_out = static_cast<uint8_t *>(codewords.data);

    if (words == 1u) {
        memcpy(cw_out, msg_in, k);
        kt->map_basis(gf, msg_in, sc->rx_aes, k, rep_id, /*to_aes=*/true);
        kt->encode_1cw_aes(gf, *plan, sc->rx_aes, sc->regen_par_aes);
        kt->map_basis(gf, sc->regen_par_aes, cw_out + k, r, rep_id, /*to_aes=*/false);
        return BOBCAT_OK;
    }

    Rs1bBatch64Scratch *b64 = arena.alloc_array<Rs1bBatch64Scratch>(1u);
    uint8_t *tile_aes = arena.alloc_array<uint8_t>(64u * 256u);
    if (b64 == nullptr || tile_aes == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    size_t base = 0u;
    while (base < words) {
        const size_t rem_words = words - base;
        if (rem_words == 1u) {
            const uint8_t *m_ptr = msg_in + base * k;
            uint8_t *c_ptr = cw_out + base * n;
            memcpy(c_ptr, m_ptr, k);
            kt->map_basis(gf, m_ptr, sc->rx_aes, k, rep_id, /*to_aes=*/true);
            kt->encode_1cw_aes(gf, *plan, sc->rx_aes, sc->regen_par_aes);
            kt->map_basis(gf, sc->regen_par_aes, c_ptr + k, r, rep_id, /*to_aes=*/false);
            base += 1u;
            continue;
        }

        const size_t tile = (rem_words >= 64u) ? 64u : rem_words;
        for (size_t l = 0u; l < tile; ++l) {
            memcpy(cw_out + (base + l) * n, msg_in + (base + l) * k, k);
        }
        kt->map_basis(gf, msg_in + base * k, tile_aes, tile * k, rep_id, /*to_aes=*/true);
        kt->transpose_rows_to_b64(tile_aes, tile, k, b64->rx_T);

        kt->encode_batch64_aes(gf, *plan, tile, b64);

        kt->transpose_b64_to_rows(b64->par_T, tile, r, tile_aes);
        kt->map_basis(gf, tile_aes, tile_aes, tile * r, rep_id, /*to_aes=*/false);
        for (size_t l = 0u; l < tile; ++l) {
            memcpy(cw_out + (base + l) * n + k, tile_aes + l * r, r);
        }
        base += tile;
    }

    return BOBCAT_OK;
}

bobcat_status_t rs1b_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    size_t words,
    bobcat_ro_t messages,
    bobcat_rw_t workspace,
    bobcat_rw_t codewords) noexcept {
    return rs1b_encode_planned(ctx, p, nullptr, words, messages, workspace, codewords);
}

bobcat_status_t rs1b_decode_planned(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    const Rs1bPlan *cached_plan,
    size_t words,
    bobcat_ro_t received,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_hard_result_t *reports,
    size_t report_count) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    (void)core_tbl;

    uint32_t rep_id = 0u;
    if (cached_plan != nullptr) {
        rep_id = cached_plan->rep_id;
    } else {
        st = validate_rs1b_params(p, /*require_soft_mode=*/false, &rep_id);
        if (st != BOBCAT_OK) {
            return st;
        }
    }
    if (words < 1u || words > BOBCAT_MAX_WORDS ||
        received.data == nullptr || corrected_words.data == nullptr ||
        reports == nullptr || !is_aligned_ptr(reports, alignof(bobcat_hard_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((erased.bytes > 0u && erased.data == nullptr) ||
        (erased.bytes == 0u && erased.data != nullptr)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    size_t req_cw_bytes = 0u;
    size_t rep_span_bytes = 0u;
    size_t req_ws_bytes = 0u;
    if (!checked_mul_size(words, static_cast<size_t>(p->n), &req_cw_bytes) ||
        !checked_mul_size(report_count, sizeof(bobcat_hard_result_t), &rep_span_bytes) ||
        !compute_rs1b_normative_ws(p->n, words, &req_ws_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (!span_address_valid(received.data, received.bytes) ||
        !span_address_valid(corrected_words.data, corrected_words.bytes) ||
        !span_address_valid(reports, rep_span_bytes) ||
        (erased.data != nullptr && !span_address_valid(erased.data, erased.bytes))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (received.bytes != req_cw_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (erased.bytes != 0u && erased.bytes != req_cw_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const SpanRef spans[7] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { received.data, received.bytes, false },
        { erased.data, erased.bytes, false },
        { workspace.data, workspace.bytes, true },
        { corrected_words.data, corrected_words.bytes, true },
        { reports, rep_span_bytes, true },
    };
    st = check_no_writable_overlaps(spans, 7u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (corrected_words.bytes < req_cw_bytes || report_count < words) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, req_ws_bytes);
    if (st != BOBCAT_OK) {
        return st;
    }
    clear_workspace_diag(workspace);

    const uint8_t *er_in = static_cast<const uint8_t *>(erased.data);
    if (er_in != nullptr) {
        uint8_t bad_er = 0u;
        for (size_t idx = 0u; idx < req_cw_bytes; ++idx) {
            bad_er |= static_cast<uint8_t>((static_cast<uint32_t>(er_in[idx]) + 1u) & 0xFEu);
        }
        if (bad_er != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    const Rs1bKernelTable *kt = select_rs1b_kernels(ctx->active_isa);
    if (kt == nullptr) {
        return BOBCAT_ERR_INTERNAL;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    bobcat_hard_result_t *staged_reps = arena.alloc_array<bobcat_hard_result_t>(words);
    uint8_t *staged_cw = arena.alloc_array<uint8_t>(req_cw_bytes);
    Rs1bPlan *scratch_plan = (cached_plan == nullptr) ? arena.alloc_array<Rs1bPlan>(1u) : nullptr;
    Rs1bSingleScratch *sc = arena.alloc_array<Rs1bSingleScratch>(1u);
    if (staged_reps == nullptr || staged_cw == nullptr ||
        (cached_plan == nullptr && scratch_plan == nullptr) || sc == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const Gf8Tables &gf = gf8_tables();
    const Rs1bPlan *plan = (cached_plan != nullptr)
        ? cached_plan
        : resolve_rs1b_plan(*p, rep_id, scratch_plan);
    const uint32_t n = plan->n;
    const uint8_t *rx_in = static_cast<const uint8_t *>(received.data);

    if (words == 1u) {
        kt->map_basis(gf, rx_in, sc->rx_aes, n, rep_id, /*to_aes=*/true);
        uint32_t e_cnt = 0u;
        uint32_t chg_out = 0u;
        uint32_t total_changed = 0u;
        if (!kt->decode_1cw_aes(gf, *plan, sc->rx_aes, er_in, sc->corr_aes, sc, &e_cnt, &chg_out, &total_changed)) {
            bobcat_hard_result_t fail_rep{};
            init_hard_uncorrectable_record(&fail_rep, e_cnt, 0u);
            stage_workspace_hard_diag(workspace, &fail_rep, 1u);
            return BOBCAT_ERR_UNCORRECTABLE;
        }
        kt->map_basis(gf, sc->corr_aes, static_cast<uint8_t *>(corrected_words.data), n, rep_id, /*to_aes=*/false);
        const uint32_t kind = (chg_out > 0u)
            ? BOBCAT_ALGEBRAIC_CORRECTED
            : ((e_cnt > 0u) ? BOBCAT_ERASURE_RECOVERED : BOBCAT_ORIGINAL_VALID);
        init_hard_result_record(&reports[0], kind, total_changed, e_cnt);
        clear_workspace_diag(workspace);
        return BOBCAT_OK;
    }

    Rs1bBatch64Scratch *b64 = arena.alloc_array<Rs1bBatch64Scratch>(1u);
    uint8_t *tile_aes = arena.alloc_array<uint8_t>(64u * 256u);
    if (b64 == nullptr || tile_aes == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    if (words <= 64u) {
        kt->map_basis(gf, rx_in, tile_aes, req_cw_bytes, rep_id, /*to_aes=*/true);
        kt->transpose_rows_to_b64(tile_aes, words, n, b64->rx_T);
        if (er_in != nullptr) {
            kt->transpose_rows_to_b64(er_in, words, n, b64->er_T);
        }
        if (!kt->decode_batch64_aes(gf, *plan, words, (er_in != nullptr), b64)) {
            populate_failed_tile_diag(*kt, gf, *plan, rep_id, 0u, words, rx_in, er_in, b64, sc, staged_reps);
            stage_workspace_hard_diag(workspace, staged_reps, words);
            return BOBCAT_ERR_UNCORRECTABLE;
        }
        bool any_chg = false;
        for (size_t l = 0u; l < words; ++l) {
            if (b64->tot_chg_cnt[l] != 0u) {
                any_chg = true;
                break;
            }
        }
        if (!any_chg) {
            if (corrected_words.data != rx_in) {
                memmove(corrected_words.data, rx_in, req_cw_bytes);
            }
        } else {
            kt->transpose_b64_to_rows(b64->rx_T, words, n, tile_aes);
            kt->map_basis(gf, tile_aes, static_cast<uint8_t *>(corrected_words.data), req_cw_bytes, rep_id, /*to_aes=*/false);
        }
        for (size_t l = 0u; l < words; ++l) {
            const uint32_t e_cnt = b64->e_cnt[l];
            const uint32_t chg_out = b64->chg_out_cnt[l];
            const uint32_t kind = (chg_out > 0u)
                ? BOBCAT_ALGEBRAIC_CORRECTED
                : ((e_cnt > 0u) ? BOBCAT_ERASURE_RECOVERED : BOBCAT_ORIGINAL_VALID);
            init_hard_result_record(&reports[l], kind, b64->tot_chg_cnt[l], e_cnt);
        }
        clear_workspace_diag(workspace);
        return BOBCAT_OK;
    }

    size_t base = 0u;
    bool batch_had_failure = false;
    while (base < words) {
        const size_t rem_words = words - base;
        if (rem_words == 1u) {
            const uint8_t *r_ptr = rx_in + base * n;
            const uint8_t *e_ptr = (er_in != nullptr) ? (er_in + base * n) : nullptr;
            uint8_t *c_ptr = staged_cw + base * n;
            kt->map_basis(gf, r_ptr, sc->rx_aes, n, rep_id, /*to_aes=*/true);
            uint32_t e_cnt = 0u;
            uint32_t chg_out = 0u;
            uint32_t total_changed = 0u;
            if (!kt->decode_1cw_aes(gf, *plan, sc->rx_aes, e_ptr, sc->corr_aes, sc, &e_cnt, &chg_out, &total_changed)) {
                init_hard_uncorrectable_record(&staged_reps[base], e_cnt, static_cast<uint32_t>(base));
                batch_had_failure = true;
                base += 1u;
                continue;
            }
            if (!batch_had_failure) {
                kt->map_basis(gf, sc->corr_aes, c_ptr, n, rep_id, /*to_aes=*/false);
            }
            const uint32_t kind = (chg_out > 0u)
                ? BOBCAT_ALGEBRAIC_CORRECTED
                : ((e_cnt > 0u) ? BOBCAT_ERASURE_RECOVERED : BOBCAT_ORIGINAL_VALID);
            init_hard_result_record(&staged_reps[base], kind, total_changed, e_cnt);
            base += 1u;
            continue;
        }

        const size_t tile = (rem_words >= 64u) ? 64u : rem_words;
        kt->map_basis(gf, rx_in + base * n, tile_aes, tile * n, rep_id, /*to_aes=*/true);
        kt->transpose_rows_to_b64(tile_aes, tile, n, b64->rx_T);
        if (er_in != nullptr) {
            kt->transpose_rows_to_b64(er_in + base * n, tile, n, b64->er_T);
        }

        if (!kt->decode_batch64_aes(gf, *plan, tile, (er_in != nullptr), b64)) {
            populate_failed_tile_diag(*kt, gf, *plan, rep_id, base, tile, rx_in, er_in, b64, sc, staged_reps);
            batch_had_failure = true;
            base += tile;
            continue;
        }

        if (!batch_had_failure) {
            uint8_t *tile_out = staged_cw + base * n;
            bool tile_chg = false;
            for (size_t l = 0u; l < tile; ++l) {
                if (b64->tot_chg_cnt[l] != 0u) {
                    tile_chg = true;
                    break;
                }
            }
            if (!tile_chg) {
                memcpy(tile_out, rx_in + base * n, tile * n);
            } else {
                kt->transpose_b64_to_rows(b64->rx_T, tile, n, tile_aes);
                kt->map_basis(gf, tile_aes, tile_out, tile * n, rep_id, /*to_aes=*/false);
            }
        }

        for (size_t l = 0u; l < tile; ++l) {
            const uint32_t e_cnt = b64->e_cnt[l];
            const uint32_t chg_out = b64->chg_out_cnt[l];
            const uint32_t kind = (chg_out > 0u)
                ? BOBCAT_ALGEBRAIC_CORRECTED
                : ((e_cnt > 0u) ? BOBCAT_ERASURE_RECOVERED : BOBCAT_ORIGINAL_VALID);
            init_hard_result_record(&staged_reps[base + l], kind, b64->tot_chg_cnt[l], e_cnt);
        }
        base += tile;
    }

    if (batch_had_failure) {
        stage_workspace_hard_diag(workspace, staged_reps, words);
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    commit_bytes_exact(corrected_words, staged_cw, req_cw_bytes);
    memcpy(reports, staged_reps, words * sizeof(bobcat_hard_result_t));
    clear_workspace_diag(workspace);
    return BOBCAT_OK;
}

bobcat_status_t rs1b_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_rs1b_params_t *p,
    size_t words,
    bobcat_ro_t received,
    bobcat_ro_t erased,
    bobcat_rw_t workspace,
    bobcat_rw_t corrected_words,
    bobcat_hard_result_t *reports,
    size_t report_count) noexcept {
    return rs1b_decode_planned(
        ctx, p, nullptr, words, received, erased, workspace, corrected_words, reports, report_count);
}

} // namespace bobcat::rs1b
