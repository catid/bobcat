#include "core/deferred/common_deferred.hpp"

extern "C" {

bobcat_status_t bobcat_rfid_workspace_bytes(
    const bobcat_rfid_params_t *p, size_t *bytes) {
    if (bytes == nullptr || !bobcat::is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = bobcat::deferred::check_hdr_res1(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = bobcat::check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_rfid_decode(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_result_t *report) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res1(p, p->reserved);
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
