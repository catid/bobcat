/*
 * Bobcat — Shared C99 ABI types, status codes, and ISA selectors
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_COMMON_H
#define BOBCAT_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(BOBCAT_STATIC)
#  define BOBCAT_API extern
#elif defined(_WIN32) && defined(BOBCAT_DLL)
#  if defined(BOBCAT_BUILDING)
#    define BOBCAT_API extern __declspec(dllexport)
#  else
#    define BOBCAT_API extern __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define BOBCAT_API extern __attribute__((visibility("default")))
#else
#  define BOBCAT_API extern
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define BOBCAT_VERSION_MAJOR   2u
#define BOBCAT_VERSION_MINOR   0u
#define BOBCAT_VERSION_PATCH   0u
#define BOBCAT_ABI_VERSION     0x00020000u
#define BOBCAT_SD_VERSION_MAJOR 1u
#define BOBCAT_SD_VERSION_MINOR 0u
#define BOBCAT_SD_VERSION_PATCH 0u
#define BOBCAT_SD_ABI_VERSION  0x00010000u
#define BOBCAT_WORKSPACE_ALIGN 64u

typedef enum bobcat_status_t {
    BOBCAT_OK                                =   0,
    BOBCAT_ERR_REJECTED_UNVERIFIED           =  -1,
    BOBCAT_ERR_UNCORRECTABLE                 =  -2,
    BOBCAT_ERR_INVALID_ARG                   =  -3,
    BOBCAT_ERR_BUFFER_TOO_SMALL              =  -4,
    BOBCAT_ERR_WORKSPACE_TOO_SMALL           =  -5,
    BOBCAT_ERR_UNALIGNED_WORKSPACE           =  -6,
    BOBCAT_ERR_UNSUPPORTED_ISA               =  -7,
    BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED  =  -8,
    BOBCAT_ERR_UNSUPPORTED_PROFILE           =  -9,
    BOBCAT_ERR_OVERLAP                       = -10,
    BOBCAT_ERR_OVERFLOW                      = -11,
    BOBCAT_ERR_BAD_STATE                     = -12,
    BOBCAT_ERR_DUPLICATE                     = -13,
    BOBCAT_ERR_NEED_MORE                     = -14,
    BOBCAT_ERR_CALIBRATION                   = -15,
    BOBCAT_ERR_INTERNAL                      = -16,
    BOBCAT_ERR_ABI_MISMATCH                  = -17,
    BOBCAT_ERR_BUDGET_EXHAUSTED              = -18,
    BOBCAT_STATUS_PADDING                    = 0x7FFFFFFF
} bobcat_status_t;

/* Concrete ISA tiers + Auto runtime dispatch */
typedef enum bobcat_isa_t {
    BOBCAT_ISA_AUTO         = 0,
    BOBCAT_ISA_SCALAR       = 1,
    BOBCAT_ISA_SSSE3        = 2,
    BOBCAT_ISA_AVX2         = 3,
    BOBCAT_ISA_AVX2_GFNI    = 4,
    BOBCAT_ISA_AVX512       = 5,
    BOBCAT_ISA_AVX512_GFNI  = 6,
    BOBCAT_ISA_NEON         = 7,
    BOBCAT_ISA_WASM_SIMD128 = 8,
    BOBCAT_ISA_PADDING      = 0x7FFFFFFF
} bobcat_isa_t;

typedef char bobcat_common_abi_guard_[
    (sizeof(bobcat_status_t) == 4u &&
     sizeof(bobcat_isa_t) == 4u) ? 1 : -1];

#ifdef __cplusplus
}
#endif

#endif /* BOBCAT_COMMON_H */
