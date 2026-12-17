#include "core/deferred/common_deferred.hpp"

extern "C" {

bobcat_status_t bobcat_rs1b_workspace_bytes(
    const bobcat_rs1b_params_t *p, size_t words, size_t *bytes) {
    if (bytes == nullptr || !bobcat::is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = bobcat::deferred::check_hdr_res_arr(p, p->reserved);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (words < 1u || words > BOBCAT_MAX_WORDS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const bobcat::SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = bobcat::check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_rs1b_encode(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p, size_t words,
    bobcat_ro_t messages, bobcat_rw_t workspace, bobcat_rw_t codewords) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res_arr(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (words < 1u || words > BOBCAT_MAX_WORDS || messages.data == nullptr || codewords.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false },
        { messages.data, messages.bytes, false },
        { workspace.data, workspace.bytes, true },
        { codewords.data, codewords.bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_rs1b_decode(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p, size_t words,
    bobcat_ro_t received, bobcat_ro_t erased, bobcat_rw_t workspace,
    bobcat_rw_t corrected_words, bobcat_result_t *reports, size_t report_count) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res_arr(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (words < 1u || words > BOBCAT_MAX_WORDS || received.data == nullptr ||
        corrected_words.data == nullptr || reports == nullptr ||
        !bobcat::is_aligned_ptr(reports, alignof(bobcat_result_t)) ||
        (erased.bytes == 0u && erased.data != nullptr) ||
        (erased.bytes > 0u && erased.data == nullptr)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (report_count < words) { return BOBCAT_ERR_BUFFER_TOO_SMALL; }
    size_t rep_bytes = 0u;
    if (!bobcat::checked_mul_size(report_count, sizeof(bobcat_result_t), &rep_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[7] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false },
        { received.data, received.bytes, false },
        { erased.data, erased.bytes, false },
        { workspace.data, workspace.bytes, true },
        { corrected_words.data, corrected_words.bytes, true },
        { reports, rep_bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 7u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_rs1b_decode_soft(
    const bobcat_context_t *ctx, const bobcat_rs1b_params_t *p,
    const bobcat_rx_t *rx, size_t words, bobcat_ro_t erased,
    bobcat_rw_t workspace, bobcat_rw_t corrected_words,
    bobcat_result_t *reports, size_t report_count) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res_arr(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (words < 1u || words > BOBCAT_MAX_WORDS || rx == nullptr ||
        corrected_words.data == nullptr || reports == nullptr ||
        !bobcat::is_aligned_ptr(reports, alignof(bobcat_result_t)) ||
        (erased.bytes == 0u && erased.data != nullptr) ||
        (erased.bytes > 0u && erased.data == nullptr)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) { return st; }
    if (report_count < words) { return BOBCAT_ERR_BUFFER_TOO_SMALL; }
    size_t rx_arr_bytes = 0u;
    size_t rep_bytes = 0u;
    if (!bobcat::checked_mul_size(words, sizeof(bobcat_rx_t), &rx_arr_bytes) ||
        !bobcat::checked_mul_size(report_count, sizeof(bobcat_result_t), &rep_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[7] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false },
        { rx, rx_arr_bytes, false }, { erased.data, erased.bytes, false },
        { workspace.data, workspace.bytes, true },
        { corrected_words.data, corrected_words.bytes, true },
        { reports, rep_bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 7u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

} // extern "C"
