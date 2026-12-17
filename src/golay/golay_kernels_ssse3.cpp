/*
 * Bobcat (BOBCAT_1.0) — SSSE3 kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define BOBCAT_GOLAY_KERN_NS golay_kern_ssse3
#include <tmmintrin.h>
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"

namespace bobcat::golay {
namespace {
namespace isa_ssse3 {
#include "golay/kernels/ssse3.inl"
} // namespace isa_ssse3
} // namespace

const GolayKernelTable kGolayKernelsSsse3 = {
    isa_ssse3::turyn_ml_impl,
    isa_ssse3::turyn_runner_up_impl,
    isa_ssse3::syndrome_acs_impl,
};

} // namespace bobcat::golay
