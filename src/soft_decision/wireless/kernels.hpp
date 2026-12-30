/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Per-ISA Kernel Table for Gated Wireless Adapters
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_WIRELESS_KERNELS_HPP
#define BOBCAT_WIRELESS_KERNELS_HPP

#include <stddef.h>
#include <stdint.h>
#include "../core/simd_defaults.hpp"

namespace bobcat::wireless {

struct WirelessKernelTable {
    uint32_t (*adsb_count_valid_sums)(
        const int16_t *sums_q12,
        uint32_t burst_start,
        uint32_t burst_bits) noexcept;

    void (*ble_demap_p4_q8)(
        const int16_t *chip_llrs_q8,
        size_t coded_count,
        int32_t *out_coded_q8) noexcept;

    void (*ble_k4_forward_acs_8)(
        const int32_t *coded_llrs,
        uint32_t data_steps,
        uint32_t total_steps,
        int32_t *end_metrics_out,
        uint8_t *pred_states_out,
        int32_t *runner_up_delta) noexcept;

    void (*reverse_bytes_lsb_msb)(
        const uint8_t *src,
        uint8_t *dst,
        size_t byte_count) noexcept;
};

extern const WirelessKernelTable kWirelessTableScalar;
#if defined(BOBCAT_HAS_WIRELESS_SSSE3)
extern const WirelessKernelTable kWirelessTableSsse3;
#endif
#if defined(BOBCAT_HAS_WIRELESS_AVX2)
extern const WirelessKernelTable kWirelessTableAvx2;
#endif
#if defined(BOBCAT_HAS_WIRELESS_AVX2_GFNI)
extern const WirelessKernelTable kWirelessTableAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_WIRELESS_AVX512)
extern const WirelessKernelTable kWirelessTableAvx512;
#endif
#if defined(BOBCAT_HAS_WIRELESS_AVX512_GFNI)
extern const WirelessKernelTable kWirelessTableAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_WIRELESS_NEON_V80)
extern const WirelessKernelTable kWirelessTableNeonV80;
#endif
#if defined(BOBCAT_HAS_WIRELESS_NEON_DOTPROD)
extern const WirelessKernelTable kWirelessTableNeonDotprod;
#endif
#if defined(BOBCAT_HAS_WIRELESS_WASM_SIMD128)
extern const WirelessKernelTable kWirelessTableWasmSimd128;
#endif

const WirelessKernelTable *resolve_wireless_kernels(uint32_t active_isa) noexcept;

} // namespace bobcat::wireless

#endif // BOBCAT_WIRELESS_KERNELS_HPP
