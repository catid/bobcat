#include "core/deferred/common_deferred.hpp"

extern "C" {

bobcat_status_t bobcat_golay_short_workspace_bytes(
    const bobcat_golay_short_params_t *p, size_t *bytes) {
    if (bytes == nullptr || !bobcat::is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = bobcat::deferred::check_hdr_res_arr(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = bobcat::check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_golay_short_encode(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t codeword) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res_arr(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (data.data == nullptr || data.bytes == 0u || codeword.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false }, { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true }, { codeword.data, codeword.bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_golay_short_decode(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    bobcat_ro_t received, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res_arr(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (received.data == nullptr || received.bytes == 0u || data.data == nullptr ||
        report == nullptr || !bobcat::is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false }, { received.data, received.bytes, false },
        { workspace.data, workspace.bytes, true }, { data.data, data.bytes, true }, { report, sizeof(*report), true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_golay_short_decode_soft(
    const bobcat_context_t *ctx, const bobcat_golay_short_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res_arr(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) { return st; }
    if (data.data == nullptr || report == nullptr || !bobcat::is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false }, { rx, sizeof(*rx), false },
        { workspace.data, workspace.bytes, true }, { data.data, data.bytes, true }, { report, sizeof(*report), true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

} // extern "C"
