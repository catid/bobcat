/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — OSD AVX2+GFNI 32-lane nibble-LUT Gray-code kernel TU (zero EVEX leaks)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include <immintrin.h>
#include "osd/kernels.hpp"

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx2,gfni"))), apply_to=function)
#endif
namespace bobcat::osd {

namespace k_avx2_gfni {
namespace {

#include "osd/kernels/avx2_backend.inl"
#include "osd/kernels/osd_common.inl"

constexpr OsdKernelSet kSet = {
    BOBCAT_ISA_AVX2_GFNI,
    &mrip_reduce_impl,
    &encode_uG_impl,
    &tep_score_batch64_impl,
};

} // namespace
} // namespace k_avx2_gfni

const OsdKernelSet &osd_kernels_avx2_gfni() noexcept {
    return k_avx2_gfni::kSet;
}

} // namespace bobcat::osd
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_osd_kernels_avx2_gfni = int; }
