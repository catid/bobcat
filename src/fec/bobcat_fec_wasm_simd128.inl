/*
 * Bobcat (BOBCAT_1.0) — WebAssembly Fixed-Width SIMD128 isolated SIMD TU for `src/fec/`
 * (`0` WASM imports / `0` floating-point opcodes / `0` Relaxed-SIMD opcodes in strict builds)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS wire_wasm128
#include "fec_short_wire.hpp"

#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

#include "detail/fec_platform.hpp"

namespace bobcat::fec_detail {

#if defined(__wasm_simd128__)

#define BOBCAT_FEC_TU_ISA 5
#define BOBCAT_FEC_TU_ISA_ENUM BOBCAT_ISA_WASM_SIMD128

namespace tu_wasm128 {
namespace {
// Only use these for four-bit symbols and complete byte predicates.
// Out-of-table sentinels and partial bit masks retain strict semantics.
#if defined(__wasm_relaxed_simd__)
inline v128_t nibble_lookup(v128_t table, v128_t symbol) {
    return wasm_i8x16_relaxed_swizzle(table, symbol);
}
inline v128_t byte_select(v128_t a, v128_t b, v128_t mask) {
    return wasm_i8x16_relaxed_laneselect(a, b, mask);
}
#else
#define nibble_lookup wasm_i8x16_swizzle
#define byte_select wasm_v128_bitselect
#endif
#include "detail/fec_tu_body.inl"
#undef nibble_lookup
#undef byte_select
} // namespace
} // namespace tu_wasm128

const FecKernelTable *fec_kernels_wasm_simd128() noexcept {
    return &tu_wasm128::kTuKernelTable;
}

#else
using bobcat_fec_wasm_simd128_empty_tu_anchor_ = int;
#endif

} // namespace bobcat::fec_detail

#if defined(BOBCAT_WASM_ONLY)
#include "detail/fec_wasm_memory.inl"
#endif
