#include "core/deferred/common_deferred.hpp"

struct bobcat_vara_state_t {
    uint64_t magic;
};

extern "C" {

bobcat_status_t bobcat_vara_hf_workspace_bytes(
    const bobcat_vara_hf_params_t *p, size_t *bytes) {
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

bobcat_status_t bobcat_vara_hf_state_bytes(
    const bobcat_vara_hf_params_t *p, size_t *bytes) {
    return bobcat_vara_hf_workspace_bytes(p, bytes);
}

bobcat_status_t bobcat_vara_hf_init(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    bobcat_rw_t state_storage, bobcat_vara_state_t **out) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res1(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (out == nullptr || !bobcat::is_aligned_ptr(out, alignof(bobcat_vara_state_t *))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::validate_workspace_span(state_storage, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[4] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false },
        { state_storage.data, state_storage.bytes, true }, { out, sizeof(*out), true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 4u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_vara_hf_qrn(
    const bobcat_context_t *ctx, const bobcat_qrn_params_t *p,
    bobcat_ro_t residuals_q12, bobcat_ro_t matched_q12,
    bobcat_rw_t variance_q24, bobcat_rw_t llrs_q8) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res1(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (residuals_q12.data == nullptr || matched_q12.data == nullptr ||
        variance_q24.data == nullptr || llrs_q8.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false },
        { residuals_q12.data, residuals_q12.bytes, false },
        { matched_q12.data, matched_q12.bytes, false },
        { variance_q24.data, variance_q24.bytes, true },
        { llrs_q8.data, llrs_q8.bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_vara_hf_control_encode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_rw_t workspace, bobcat_rw_t coded) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res1(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (round == nullptr || !bobcat::is_aligned_ptr(round, alignof(bobcat_round_t)) || coded.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (round->reserved != 0u) { return BOBCAT_ERR_RESERVED_NONZERO; }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false }, { round, sizeof(*round), false },
        { workspace.data, workspace.bytes, true }, { coded.data, coded.bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_vara_hf_control_decode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_round_t *round,
    bobcat_result_t *report) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res1(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) { return st; }
    if (round == nullptr || report == nullptr ||
        !bobcat::is_aligned_ptr(round, alignof(bobcat_round_t)) ||
        !bobcat::is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false }, { rx, sizeof(*rx), false },
        { workspace.data, workspace.bytes, true }, { round, sizeof(*round), true }, { report, sizeof(*report), true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_vara_hf_encode(
    const bobcat_context_t *ctx, const bobcat_vara_hf_params_t *p,
    const bobcat_round_t *round, bobcat_ro_t data, bobcat_rw_t workspace,
    bobcat_rw_t transmitted) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::deferred::check_hdr_res1(p, p->reserved);
    if (st != BOBCAT_OK) { return st; }
    if (round == nullptr || !bobcat::is_aligned_ptr(round, alignof(bobcat_round_t)) ||
        data.data == nullptr || transmitted.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (round->reserved != 0u) { return BOBCAT_ERR_RESERVED_NONZERO; }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[6] = {
        { ctx, sizeof(*ctx), false }, { p, sizeof(*p), false }, { round, sizeof(*round), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true }, { transmitted.data, transmitted.bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 6u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_vara_hf_combine(
    const bobcat_context_t *ctx, bobcat_vara_state_t *state,
    const bobcat_round_t *round, const bobcat_rx_t *rx, bobcat_rw_t workspace) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    if (state == nullptr || round == nullptr || !bobcat::is_aligned_ptr(round, alignof(bobcat_round_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::is_aligned_ptr(state, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    if (round->reserved != 0u) { return BOBCAT_ERR_RESERVED_NONZERO; }
    st = bobcat::deferred::check_rx_ptr(rx);
    if (st != BOBCAT_OK) { return st; }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false }, { round, sizeof(*round), false }, { rx, sizeof(*rx), false },
        { state, sizeof(*state), true }, { workspace.data, workspace.bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_vara_hf_decode(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_rw_t workspace, bobcat_rw_t data, bobcat_result_t *report) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    if (state == nullptr || data.data == nullptr || report == nullptr ||
        !bobcat::is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::is_aligned_ptr(state, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false }, { state, sizeof(*state), false },
        { workspace.data, workspace.bytes, true }, { data.data, data.bytes, true }, { report, sizeof(*report), true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

bobcat_status_t bobcat_vara_hf_ack(
    const bobcat_context_t *ctx, const bobcat_vara_state_t *state,
    bobcat_ro_t trusted_payload, bobcat_rw_t workspace, bobcat_rw_t coded) {
    bobcat_status_t st = bobcat::validate_context(ctx);
    if (st != BOBCAT_OK) { return st; }
    if (state == nullptr || trusted_payload.data == nullptr || coded.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::is_aligned_ptr(state, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    st = bobcat::validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) { return st; }
    const bobcat::SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false }, { state, sizeof(*state), false },
        { trusted_payload.data, trusted_payload.bytes, false },
        { workspace.data, workspace.bytes, true }, { coded.data, coded.bytes, true }
    };
    st = bobcat::check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) { return st; }
    return BOBCAT_ERR_UNSUPPORTED_PROFILE;
}

} // extern "C"
