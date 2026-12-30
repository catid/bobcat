/*
 * Bobcat (BOBCAT_1.0) — x86-64 Skylake-X AVX-512F+BW+VL isolated SIMD TU for `src/fec/`
 * (`0` AVX-512DQ / `0` AVX-512VBMI / `0` VPOPCNTDQ / `0` GFNI / `0` BMI2 / `0` %zmm spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS wire_avx512
#include "fec_wire_rc2.hpp"

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

namespace bobcat::fec_detail {

#if defined(__x86_64__) || defined(_M_X64)

#define BOBCAT_FEC_TU_ISA 3
#define BOBCAT_FEC_TU_ISA_ENUM BOBCAT_ISA_AVX512

namespace tu_avx512 {
namespace {
#include "detail/fec_tu_body.inl"
} // namespace
} // namespace tu_avx512

const FecKernelTable *fec_kernels_avx512() noexcept {
    return &tu_avx512::kTuKernelTable;
}

#else
using bobcat_fec_avx512_empty_tu_anchor_ = int;
#endif

} // namespace bobcat::fec_detail
