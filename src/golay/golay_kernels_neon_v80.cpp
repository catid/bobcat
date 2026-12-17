/*
 * Bobcat (BOBCAT_1.0) — ARMv8.0-A NEON kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#define BOBCAT_GOLAY_KERN_NS golay_kern_neon_v80
#include <arm_neon.h>
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"

namespace bobcat::golay {
namespace {
namespace isa_neon_v80 {
#include "golay/kernels/neon_v80.inl"
} // namespace isa_neon_v80
} // namespace

const GolayKernelTable kGolayKernelsNeonV80 = {
    isa_neon_v80::turyn_ml_impl,
    isa_neon_v80::turyn_runner_up_impl,
    isa_neon_v80::syndrome_acs_impl,
};

} // namespace bobcat::golay
