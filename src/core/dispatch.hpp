/*
 * Bobcat (BOBCAT_1.0) — Race-free runtime ISA capability & KernelTable resolver
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_DISPATCH_HPP
#define BOBCAT_CORE_DISPATCH_HPP

#include "bobcat/bobcat.h"
#include "kernels/table.hpp"

namespace bobcat {

uint32_t supported_isa_bitmask() noexcept;
bool is_isa_supported(bobcat_isa_t isa) noexcept;
bobcat_isa_t detect_best_isa() noexcept;
const KernelTable *resolve_kernel_table(uint32_t active_isa) noexcept;

} // namespace bobcat

#endif // BOBCAT_CORE_DISPATCH_HPP
