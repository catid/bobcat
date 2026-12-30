/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Race-free runtime ISA capability & KernelTable resolver
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_CORE_DISPATCH_HPP
#define BOBCAT_CORE_DISPATCH_HPP

#include "bobcat/soft_decision.h"
#include "simd_defaults.hpp"
#include "kernels/table.hpp"

namespace bobcat {

enum class Arm64Subtier : uint32_t {
    kNeonV80     = 0u,
    kNeonPmull   = 1u,
    kNeonDotprod = 2u,
    kNeonSha3    = 3u,
};

static constexpr uint32_t kArm64FeatAsimd   = (1u << 0u);
static constexpr uint32_t kArm64FeatPmull   = (1u << 1u);
static constexpr uint32_t kArm64FeatAes     = (1u << 2u);
static constexpr uint32_t kArm64FeatSha256  = (1u << 3u);
static constexpr uint32_t kArm64FeatDotprod = (1u << 4u);
static constexpr uint32_t kArm64FeatSha3    = (1u << 5u);
static constexpr uint32_t kArm64FeatI8mm    = (1u << 6u);
static constexpr uint32_t kArm64FeatSve2    = (1u << 7u);

uint32_t supported_isa_bitmask() noexcept;
bool is_isa_supported(bobcat_isa_t isa) noexcept;
bobcat_isa_t detect_best_isa() noexcept;
const KernelTable *resolve_kernel_table(uint32_t active_isa) noexcept;

uint32_t arm64_feature_bitmask() noexcept;
bool is_arm64_subtier_supported(Arm64Subtier sub) noexcept;
Arm64Subtier detected_arm64_subtier() noexcept;
Arm64Subtier active_arm64_subtier() noexcept;
bool set_arm64_subtier_override(Arm64Subtier sub) noexcept;
void clear_arm64_subtier_override() noexcept;
const char *arm64_subtier_name(Arm64Subtier sub) noexcept;

} // namespace bobcat

#endif // BOBCAT_CORE_DISPATCH_HPP
