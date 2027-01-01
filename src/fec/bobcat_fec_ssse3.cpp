/*
 * Bobcat (BOBCAT_2.0) — x86-64 SSSE3 isolated SIMD TU for `src/fec/` (`0` SSE4.1 / `0` VEX)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS wire_ssse3
#include "fec_short_wire.hpp"

#if defined(__x86_64__) || defined(_M_X64)
#include <tmmintrin.h>
#endif

#include "detail/fec_platform.hpp"

namespace bobcat::fec_detail {

#if defined(__x86_64__) || defined(_M_X64)

#define BOBCAT_FEC_TU_ISA 1
#define BOBCAT_FEC_TU_ISA_ENUM BOBCAT_ISA_SSSE3

namespace tu_ssse3 {
namespace {
#include "detail/fec_tu_body.inl"
} // namespace
} // namespace tu_ssse3

const FecKernelTable *fec_kernels_ssse3() noexcept {
    return &tu_ssse3::kTuKernelTable;
}

#else
using bobcat_fec_ssse3_empty_tu_anchor_ = int;
#endif

} // namespace bobcat::fec_detail
