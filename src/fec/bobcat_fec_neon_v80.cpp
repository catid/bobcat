/*
 * Bobcat (BOBCAT_1.0) — ARMv8.0-A AdvSIMD (`+simd+nocrypto`) isolated SIMD TU for `src/fec/`
 * (`0` Crypto / `0` DotProd / `0` SHA3 / `0` SVE / `0` FP / `0` Q-register stack spills)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS wire_neon_v80
#include "fec_wire_rc2.hpp"

#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

namespace bobcat::fec_detail {

#if defined(__aarch64__) || defined(_M_ARM64)

#define BOBCAT_FEC_TU_ISA 4
#define BOBCAT_FEC_TU_ISA_ENUM BOBCAT_ISA_NEON

namespace tu_neon_v80 {
namespace {
#include "detail/fec_tu_body.inl"
} // namespace
} // namespace tu_neon_v80

const FecKernelTable *fec_kernels_neon_v80() noexcept {
    return &tu_neon_v80::kTuKernelTable;
}

#else
using bobcat_fec_neon_v80_empty_tu_anchor_ = int;
#endif

} // namespace bobcat::fec_detail
