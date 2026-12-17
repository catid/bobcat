#include "core/deferred/common_deferred.hpp"

extern "C" {

bobcat_status_t bobcat_adsb_workspace_bytes(
    const bobcat_adsb_params_t *p, size_t *bytes) {
    if (bytes == nullptr || !bobcat::is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = bobcat::deferred::check_hdr_res1(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if ((p->flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const bobcat::SpanRef spans[2] = { { p, sizeof(*p), false }, { bytes, sizeof(*bytes), true } };
    st = bobcat::check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_adsb_decode(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    const bobcat_rx_t *rx, bobcat_ro_t sums_q12, bobcat_rw_t workspace,
    bobcat_rw_t frame, bobcat_result_t *report) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res1(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if ((p->flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (((ctx->flags & BOBCAT_EXPERIMENTAL_ADSB) == 0u) ||
        ((p->flags & BOBCAT_EXPERIMENTAL_ADSB) == 0u)) {
        return BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED;
    }
    st = bobcat::deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) { return st; }
    if (sums_q12.data == nullptr || frame.data == nullptr ||
        report == nullptr || !bobcat::is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[7] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false }, { rx, sizeof(*rx), false },
        { sums_q12.data, sums_q12.bytes, false },
        { workspace.data, workspace.bytes, true }, { frame.data, frame.bytes, true }, { report, sizeof(*report), true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 7u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

} // extern "C"
