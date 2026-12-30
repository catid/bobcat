/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Binary OSD (1995 Fossorier-Lin) presets & matrix validation
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_OSD_PRESETS_HPP
#define BOBCAT_OSD_PRESETS_HPP

#include "bobcat/soft_decision.h"
#include "core/bitspan.hpp"

namespace bobcat::osd {

static constexpr size_t kOsdNormativeWorkspaceBytes = 131072u;
static constexpr uint32_t kOsdMaxN = 512u;
static constexpr uint32_t kOsdMaxK = 128u;
static constexpr uint32_t kOsdMaxLimbs = 8u; // 512 / 64

struct alignas(64) OsdPresetTables {
    // Internal bitset convention (Section 3.5): word j/64, bit j%64 = wire column j.
    alignas(64) uint64_t qr1h_g[72][4];     // (208, 72) RS(26, 9) over 0x11D, fcr=0, prim=1
    alignas(64) uint64_t qr2h_g[128][6];    // (352, 128) RS(44, 16) over 0x11D, fcr=0, prim=1
    alignas(64) uint64_t ebch128_g[64][2];  // (128, 64) ext(cyc(m, 0xa1ab815bc7ec8025))
    alignas(64) uint64_t il2p15_g[104][2];  // (120, 104) RS(15, 13) over 0x11D, fcr=0, prim=1
};

const OsdPresetTables &osd_preset_tables() noexcept;

static inline void unpack_msb_bytes_to_limbs(
    const uint8_t *src_msb,
    uint32_t bit_count,
    uint64_t *dst_limbs,
    uint32_t max_limbs) noexcept {
    for (uint32_t w = 0u; w < max_limbs; ++w) {
        dst_limbs[w] = 0ULL;
    }
    for (uint32_t j = 0u; j < bit_count; ++j) {
        const uint64_t b = static_cast<uint64_t>(bit_get_msb(src_msb, j));
        dst_limbs[j >> 6u] |= (b << (j & 63u));
    }
}

static inline void pack_limbs_to_msb_bytes(
    const uint64_t *src_limbs,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const size_t out_bytes = packed_bit_bytes(bit_count);
    for (size_t B = 0u; B < out_bytes; ++B) {
        dst_msb[B] = 0u;
    }
    for (uint32_t j = 0u; j < bit_count; ++j) {
        const uint64_t bit = (src_limbs[j >> 6u] >> (j & 63u)) & 1ULL;
        dst_msb[j >> 3u] |= static_cast<uint8_t>(bit << (7u - (j & 7u)));
    }
}

// Validates bobcat_osd_params_t (including CUSTOM rank deficiency check) without caller workspace.
bobcat_status_t validate_osd_params(
    const bobcat_osd_params_t *p,
    bobcat_osd_params_t *out_normalized = nullptr) noexcept;

// Copies the validated k x 8 uint64_t generator rows into dst_g[0..k-1][0..7] (unused high limbs zeroed).
void load_validated_osd_generator(
    const bobcat_osd_params_t *p,
    uint64_t (*dst_g)[kOsdMaxLimbs]) noexcept;

} // namespace bobcat::osd

#endif // BOBCAT_OSD_PRESETS_HPP
