/*
 * Bobcat (BOBCAT_1.0) — Public C99 functions 01–07 (Version, Dispatch, Storage)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "core/checked.hpp"
#include "core/dispatch.hpp"

extern "C" {

const char *bobcat_version_string(void) {
    return "1.0.0";
}

uint32_t bobcat_abi_version(void) {
    return BOBCAT_ABI_VERSION;
}

const char *bobcat_status_string(bobcat_status_t status) {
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
        case BOBCAT_ERR_ABI_MISMATCH:                  return "BOBCAT_ERR_ABI_MISMATCH";
        case BOBCAT_ERR_OVERLAP:                       return "BOBCAT_ERR_OVERLAP";
        case BOBCAT_ERR_OVERFLOW:                      return "BOBCAT_ERR_OVERFLOW";
        case BOBCAT_ERR_BAD_STATE:                     return "BOBCAT_ERR_BAD_STATE";
        case BOBCAT_ERR_DUPLICATE:                     return "BOBCAT_ERR_DUPLICATE";
        case BOBCAT_ERR_NEED_MORE:                     return "BOBCAT_ERR_NEED_MORE";
        case BOBCAT_ERR_CALIBRATION:                   return "BOBCAT_ERR_CALIBRATION";
        case BOBCAT_ERR_RESERVED_NONZERO:              return "BOBCAT_ERR_RESERVED_NONZERO";
        case BOBCAT_ERR_INTERNAL:                      return "BOBCAT_ERR_INTERNAL";
        default:                                       return "UNKNOWN";
    }
}

const char *bobcat_isa_name(bobcat_isa_t isa) {
    switch (isa) {
        case BOBCAT_ISA_AUTO:         return "Auto";
        case BOBCAT_ISA_SCALAR:       return "Scalar";
        case BOBCAT_ISA_SSSE3:        return "SSSE3";
        case BOBCAT_ISA_AVX2:         return "AVX2";
        case BOBCAT_ISA_AVX2_GFNI:    return "AVX2_GFNI";
        case BOBCAT_ISA_AVX512:       return "AVX512";
        case BOBCAT_ISA_AVX512_GFNI:  return "AVX512_GFNI";
        case BOBCAT_ISA_NEON:         return "NEON";
        default:                      return "UNKNOWN";
    }
}

bobcat_isa_t bobcat_detected_isa(void) {
    return bobcat::detect_best_isa();
}

bobcat_status_t bobcat_context_init(
    bobcat_context_t *out, size_t bytes, bobcat_isa_t requested, uint32_t flags) {
    if (out == nullptr || !bobcat::is_aligned_ptr(out, alignof(bobcat_context_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!bobcat::span_address_valid(out, bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (bytes < sizeof(bobcat_context_t)) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    if ((flags & ~BOBCAT_EXPERIMENTAL_ADSB) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const int32_t req_i = static_cast<int32_t>(requested);
    if (req_i < static_cast<int32_t>(BOBCAT_ISA_AUTO) ||
        req_i > static_cast<int32_t>(BOBCAT_ISA_NEON)) {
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
    staged.struct_bytes = static_cast<uint32_t>(sizeof(bobcat_context_t));
    staged.abi_version = BOBCAT_ABI_VERSION;
    staged.requested_isa = static_cast<uint32_t>(requested);
    staged.active_isa = static_cast<uint32_t>(resolved);
    staged.flags = flags;
    staged.reserved[0] = 0u;
    staged.reserved[1] = 0u;
    staged.reserved[2] = 0u;

    __builtin_memcpy(out, &staged, sizeof(bobcat_context_t));
    return BOBCAT_OK;
}

size_t bobcat_workspace_alignment(void) {
    return BOBCAT_WORKSPACE_ALIGN;
}

} // extern "C"
