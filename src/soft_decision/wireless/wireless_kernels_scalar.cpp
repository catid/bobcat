/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Scalar Kernel Tier for Gated Wireless Adapters
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "wireless/kernels_common.hpp"

namespace bobcat::wireless {

namespace {

static uint32_t adsb_count_valid_sums_scalar(
    const int16_t *sums_q12, uint32_t burst_start, uint32_t burst_bits) noexcept {
    return adsb_count_valid_sums_scalar_impl(sums_q12, burst_start, burst_bits);
}

static void ble_demap_p4_q8_scalar(
    const int16_t *chip_llrs_q8, size_t coded_count, int32_t *out_coded_q8) noexcept {
    ble_demap_p4_q8_scalar_impl(chip_llrs_q8, coded_count, out_coded_q8);
}

static void ble_k4_forward_acs_8_scalar(
    const int32_t *coded_llrs, uint32_t data_steps, uint32_t total_steps,
    int32_t *end_metrics_out, uint8_t *pred_states_out, int32_t *runner_up_delta) noexcept {
    ble_k4_forward_acs_8_scalar_impl(
        coded_llrs, data_steps, total_steps, end_metrics_out, pred_states_out, runner_up_delta);
}

static void reverse_bytes_lsb_msb_scalar(
    const uint8_t *src, uint8_t *dst, size_t byte_count) noexcept {
    reverse_bytes_lsb_msb_scalar_impl(src, dst, byte_count);
}

} // namespace

extern const WirelessKernelTable kWirelessTableScalar = {
    &adsb_count_valid_sums_scalar,
    &ble_demap_p4_q8_scalar,
    &ble_k4_forward_acs_8_scalar,
    &reverse_bytes_lsb_msb_scalar,
};

} // namespace bobcat::wireless
