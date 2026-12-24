/*
 * Bobcat (BOBCAT_2.0) — ARM64 KernelTable TU (neon_v80) for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)

#include "tpc/neon_common.hpp"

namespace bobcat::tpc {

extern const TpcKernelTable kTpcTableNeonV80 = {
    &neon_detail::encode_rows_neon_base,
    &neon_detail::transpose_bits_neon_shared,
    &neon_detail::transpose_i16_neon_shared,
    &neon_detail::chase_pyndiah_half_iter_neon_shared,
};

} // namespace bobcat::tpc

#endif
namespace bobcat { using bobcat_tu_anchor_tpc_kernels_neon_v80 = int; }
