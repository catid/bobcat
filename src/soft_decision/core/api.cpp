/*
 * Bobcat Soft-Decision Standards Suite (BOBCAT_SOFT_DECISION_1.0) — Public C99 functions 01–09
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/checked.hpp"
#include "core/dispatch.hpp"
#include "core/private.hpp"

#include <string.h>

extern "C" {

const char *bobcat_sd_version_string(void) {
    return "1.0.0";
}

uint32_t bobcat_sd_abi_version(void) {
    return BOBCAT_SD_ABI_VERSION;
}

const char *bobcat_sd_status_string(bobcat_status_t status) {
    switch (status) {
        case BOBCAT_OK:                                return "BOBCAT_OK";
        case BOBCAT_ERR_REJECTED_UNVERIFIED:           return "BOBCAT_ERR_REJECTED_UNVERIFIED";
        case BOBCAT_ERR_UNCORRECTABLE:                 return "BOBCAT_ERR_UNCORRECTABLE";
        case BOBCAT_ERR_INVALID_ARG:                   return "BOBCAT_ERR_INVALID_ARG";
        case BOBCAT_ERR_BUFFER_TOO_SMALL:              return "BOBCAT_ERR_BUFFER_TOO_SMALL";
        case BOBCAT_ERR_WORKSPACE_TOO_SMALL:           return "BOBCAT_ERR_WORKSPACE_TOO_SMALL";
        case BOBCAT_ERR_UNALIGNED_WORKSPACE:           return "BOBCAT_ERR_UNALIGNED_WORKSPACE";
        case BOBCAT_ERR_UNSUPPORTED_ISA:               return "BOBCAT_ERR_UNSUPPORTED_ISA";
        case BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED:  return "BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED";
        case BOBCAT_ERR_UNSUPPORTED_PROFILE:           return "BOBCAT_ERR_UNSUPPORTED_PROFILE";
        case BOBCAT_ERR_OVERLAP:                       return "BOBCAT_ERR_OVERLAP";
        case BOBCAT_ERR_OVERFLOW:                      return "BOBCAT_ERR_OVERFLOW";
        case BOBCAT_ERR_BAD_STATE:                     return "BOBCAT_ERR_BAD_STATE";
        case BOBCAT_ERR_DUPLICATE:                     return "BOBCAT_ERR_DUPLICATE";
        case BOBCAT_ERR_NEED_MORE:                     return "BOBCAT_ERR_NEED_MORE";
        case BOBCAT_ERR_CALIBRATION:                   return "BOBCAT_ERR_CALIBRATION";
        case BOBCAT_ERR_INTERNAL:                      return "BOBCAT_ERR_INTERNAL";
        case BOBCAT_ERR_ABI_MISMATCH:                  return "BOBCAT_ERR_ABI_MISMATCH";
        case BOBCAT_ERR_BUDGET_EXHAUSTED:              return "BOBCAT_ERR_BUDGET_EXHAUSTED";
        default:                                       return "UNKNOWN";
    }
}

const char *bobcat_sd_isa_name(bobcat_isa_t isa) {
    switch (isa) {
        case BOBCAT_ISA_AUTO:         return "Auto";
        case BOBCAT_ISA_SCALAR:       return "Scalar";
        case BOBCAT_ISA_SSSE3:        return "SSSE3";
        case BOBCAT_ISA_AVX2:         return "AVX2";
        case BOBCAT_ISA_AVX2_GFNI:    return "AVX2_GFNI";
        case BOBCAT_ISA_AVX512:       return "AVX512";
        case BOBCAT_ISA_AVX512_GFNI:  return "AVX512_GFNI";
        case BOBCAT_ISA_NEON:         return "NEON";
        case BOBCAT_ISA_WASM_SIMD128: return "WASM_SIMD128";
        default:                      return "UNKNOWN";
    }
}

bobcat_isa_t bobcat_sd_detected_isa(void) {
    return bobcat::detect_best_isa();
}

bobcat_status_t bobcat_context_init_abi(
    bobcat_context_t *out, bobcat_isa_t requested, uint32_t flags, uint32_t abi_version) {
    if (out == nullptr || !bobcat::is_aligned_ptr(out, alignof(bobcat_context_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(out, sizeof(*out))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (abi_version != BOBCAT_SD_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if ((flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const int32_t req_i = static_cast<int32_t>(requested);
    if (req_i < static_cast<int32_t>(BOBCAT_ISA_AUTO) ||
        req_i > static_cast<int32_t>(BOBCAT_ISA_WASM_SIMD128)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    bobcat_isa_t resolved = BOBCAT_ISA_SCALAR;
    if (requested == BOBCAT_ISA_AUTO) {
        resolved = bobcat::detect_best_isa();
    } else {
        if (!bobcat::is_isa_supported(requested)) {
            return BOBCAT_ERR_UNSUPPORTED_ISA;
        }
        resolved = requested;
    }

    bobcat_context_t staged{};
    staged.abi_cookie = BOBCAT_SD_ABI_VERSION;
    staged.requested_isa = static_cast<uint32_t>(requested);
    staged.active_isa = static_cast<uint32_t>(resolved);
    staged.flags = flags;

    memcpy(out, &staged, sizeof(bobcat_context_t));
    return BOBCAT_OK;
}

size_t bobcat_sd_workspace_alignment(void) {
    return BOBCAT_WORKSPACE_ALIGN;
}

bobcat_status_t bobcat_workspace_soft_diag(
    bobcat_ro_t workspace, bobcat_soft_result_t *out) {
    if (workspace.data == nullptr || out == nullptr ||
        !bobcat::is_aligned_ptr(out, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::is_aligned_ptr(workspace.data, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    const bobcat::SpanRef spans[2] = {
        { workspace.data, workspace.bytes, false },
        { out, sizeof(*out), true },
    };
    bobcat_status_t st = bobcat::check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < sizeof(bobcat::WsSoftDiagBlock)) {
        return BOBCAT_ERR_BAD_STATE;
    }
    bobcat::WsSoftDiagBlock blk{};
    memcpy(&blk, workspace.data, sizeof(blk));
    if (blk.magic != bobcat::kWsSoftDiagMagic) {
        return BOBCAT_ERR_BAD_STATE;
    }
    memcpy(out, &blk.result, sizeof(*out));
    return BOBCAT_OK;
}

bobcat_status_t bobcat_workspace_hard_diag(
    bobcat_ro_t workspace, bobcat_hard_result_t *out, size_t capacity, size_t *out_count) {
    if (workspace.data == nullptr || out_count == nullptr ||
        !bobcat::is_aligned_ptr(out_count, alignof(size_t)) ||
        (capacity > 0u && (out == nullptr || !bobcat::is_aligned_ptr(out, alignof(bobcat_hard_result_t)))) ||
        (capacity == 0u && out != nullptr)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::is_aligned_ptr(workspace.data, BOBCAT_WORKSPACE_ALIGN)) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }
    size_t out_bytes = 0u;
    if (!bobcat::checked_mul_size(capacity, sizeof(bobcat_hard_result_t), &out_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const bobcat::SpanRef spans[3] = {
        { workspace.data, workspace.bytes, false },
        { out, out_bytes, true },
        { out_count, sizeof(*out_count), true },
    };
    bobcat_status_t st = bobcat::check_no_writable_overlaps(spans, 3u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < sizeof(bobcat::WsHardDiagHeader)) {
        return BOBCAT_ERR_BAD_STATE;
    }
    bobcat::WsHardDiagHeader hdr{};
    memcpy(&hdr, workspace.data, sizeof(hdr));
    if (hdr.magic != bobcat::kWsHardDiagMagic || hdr.count == 0ULL ||
        hdr.count > static_cast<uint64_t>(BOBCAT_MAX_WORDS)) {
        return BOBCAT_ERR_BAD_STATE;
    }
    const size_t total_cnt = static_cast<size_t>(hdr.count);
    size_t stored_bytes = 0u;
    size_t req_ws = 0u;
    if (!bobcat::checked_mul_size(total_cnt, sizeof(bobcat_hard_result_t), &stored_bytes) ||
        !bobcat::checked_add_size(sizeof(hdr), stored_bytes, &req_ws) ||
        workspace.bytes < req_ws) {
        return BOBCAT_ERR_BAD_STATE;
    }
    if (capacity > 0u) {
        if (capacity < total_cnt) {
            return BOBCAT_ERR_BUFFER_TOO_SMALL;
        }
        memcpy(out, static_cast<const uint8_t *>(workspace.data) + sizeof(hdr), stored_bytes);
    }
    *out_count = total_cnt;
    return BOBCAT_OK;
}

} // extern "C"
