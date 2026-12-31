/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Directed log mass for strictly excluded OSD tiles
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_OSD_OMITTED_HPP
#define BOBCAT_OSD_OMITTED_HPP

#include "verify/internal.hpp"

namespace bobcat::osd {

// The largest term is base_hi minus the smallest disagreement. If the
// accumulator exceeds it by the unit bin gap, each directed addition adds
// exactly one Q16 unit, increasing that gap. This needs no monotonicity of
// the rounded table at smaller gaps. Finite OSD terms have magnitude below
// 2^33 and at most 349,633 proposals each add a correction of at most 65,536.
static inline int64_t accumulate_omitted_tile(
    int64_t acc, int64_t base_hi, uint32_t minimum,
    const uint32_t *costs, uint32_t count, const uint32_t *ceil_tbl) noexcept {
    const int64_t peak = base_hi - static_cast<int64_t>(minimum) * 256;
    if (acc > peak &&
        ((static_cast<uint64_t>(acc) - static_cast<uint64_t>(peak)) >> 8u) >= verify::kLogAddUnitBin) {
        return acc + count;
    }

    // Keep the exact proposal order, including initialization from log zero.
    for (uint32_t i = 0u; i < count; ++i) {
        const int64_t hi = base_hi - static_cast<int64_t>(costs[i]) * 256;
        if (acc == BOBCAT_LOG_ZERO) {
            acc = hi;
        } else {
            const int64_t mx = (acc >= hi) ? acc : hi;
            const int64_t mn = (acc >= hi) ? hi : acc;
            const uint64_t j = (static_cast<uint64_t>(mx) - static_cast<uint64_t>(mn)) >> 8u;
            acc = mx + static_cast<int64_t>(j <= 8192u ? ceil_tbl[j] : 1u);
        }
    }
    return acc;
}

} // namespace bobcat::osd

#endif // BOBCAT_OSD_OMITTED_HPP
