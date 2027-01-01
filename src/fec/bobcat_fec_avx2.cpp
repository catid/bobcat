/*
 * Bobcat (BOBCAT_2.0) — x86-64 AVX2 isolated SIMD TU for `src/fec/` (`0` FMA / `0` GFNI / `0` EVEX)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS wire_avx2
#include "fec_short_wire.hpp"

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

#include "detail/fec_platform.hpp"

namespace bobcat::fec_detail {

#if defined(__x86_64__) || defined(_M_X64)

#define BOBCAT_FEC_TU_ISA 2
#define BOBCAT_FEC_TU_ISA_ENUM BOBCAT_ISA_AVX2

namespace tu_avx2 {
namespace {
#include "detail/fec_tu_body.inl"
} // namespace
} // namespace tu_avx2

const FecKernelTable *fec_kernels_avx2() noexcept {
    return &tu_avx2::kTuKernelTable;
}

#else
using bobcat_fec_avx2_empty_tu_anchor_ = int;
#endif

} // namespace bobcat::fec_detail
