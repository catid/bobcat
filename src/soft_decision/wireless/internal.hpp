/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Gated Wireless Adapters (ADS-B, BLE Coded PHY, RFID Gen2)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_WIRELESS_INTERNAL_HPP
#define BOBCAT_WIRELESS_INTERNAL_HPP

#include "bobcat/soft_decision.h"

#include <stddef.h>
#include <stdint.h>

namespace bobcat::wireless {

bobcat_status_t adsb_workspace_bytes_entry(const bobcat_adsb_params_t *p, size_t *bytes) noexcept;
bobcat_status_t adsb_encode_entry(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    bobcat_ro_t payload, bobcat_rw_t workspace, bobcat_rw_t frame) noexcept;
bobcat_status_t adsb_decode_entry(
    const bobcat_context_t *ctx, const bobcat_adsb_params_t *p,
    const bobcat_rx_t *rx, bobcat_ro_t sums_q12, bobcat_rw_t workspace,
    bobcat_rw_t frame, bobcat_soft_result_t *report) noexcept;

bobcat_status_t ble_workspace_bytes_entry(const bobcat_ble_params_t *p, size_t *bytes) noexcept;
bobcat_status_t ble_encode_entry(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    bobcat_ro_t pdu, bobcat_rw_t workspace, bobcat_rw_t chips) noexcept;
bobcat_status_t ble_decode_entry(
    const bobcat_context_t *ctx, const bobcat_ble_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t pdu,
    bobcat_soft_result_t *report) noexcept;

bobcat_status_t rfid_workspace_bytes_entry(const bobcat_rfid_params_t *p, size_t *bytes) noexcept;
bobcat_status_t rfid_encode_entry(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    bobcat_ro_t data, bobcat_rw_t workspace, bobcat_rw_t encoded) noexcept;
bobcat_status_t rfid_decode_entry(
    const bobcat_context_t *ctx, const bobcat_rfid_params_t *p,
    const bobcat_rx_t *rx, bobcat_rw_t workspace, bobcat_rw_t data,
    bobcat_soft_result_t *report) noexcept;

} // namespace bobcat::wireless

#endif // BOBCAT_WIRELESS_INTERNAL_HPP
