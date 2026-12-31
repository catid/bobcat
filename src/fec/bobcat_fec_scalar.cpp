/*
 * Bobcat (BOBCAT_1.0) — Scalar baseline TU for `src/fec/` (`0` SIMD registers)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS wire_scalar
#include "fec_short_wire.hpp"

#include "detail/fec_platform.hpp"

namespace bobcat::fec_detail {

#define BOBCAT_FEC_TU_ISA 0
#define BOBCAT_FEC_TU_ISA_ENUM BOBCAT_ISA_SCALAR

namespace tu_scalar {
namespace {
#include "detail/fec_tu_body.inl"
} // namespace
} // namespace tu_scalar

const FecKernelTable *fec_kernels_scalar() noexcept {
    return &tu_scalar::kTuKernelTable;
}

} // namespace bobcat::fec_detail

#if defined(BOBCAT_WASM_ONLY) && !defined(BOBCAT_HAS_FEC_WASM_SIMD128)
#include "detail/fec_wasm_memory.inl"
#endif
