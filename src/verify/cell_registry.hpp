/*
 * Bobcat (BOBCAT_1.0) — Internal injective DecoderCellTag & calibrated cell registry
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VERIFY_CELL_REGISTRY_HPP
#define BOBCAT_VERIFY_CELL_REGISTRY_HPP

#include "bobcat/bobcat.h"

#include <stddef.h>
#include <stdint.h>

namespace bobcat::verify {

static constexpr uint32_t kVerifyStandaloneCellTag = 0x00000000u;

constexpr uint32_t make_verify_cell_tag() noexcept {
    return kVerifyStandaloneCellTag;
}

constexpr uint32_t make_rs1b_cell_tag(
    uint32_t n,
    uint32_t k,
    uint32_t poly,
    uint32_t basis,
    uint32_t soft_mode) noexcept {
    return (uint32_t{1} << 28u) |
           ((n & 0xFFu) << 20u) |
           ((k & 0xFFu) << 12u) |
           ((poly & 0xFFu) << 4u) |
           ((basis & 0x3u) << 2u) |
           (soft_mode & 0x3u);
}

constexpr uint32_t make_qr_header_cell_tag(
    uint32_t profile,
    uint32_t copies) noexcept {
    return (uint32_t{2} << 28u) |
           ((profile & 0xFu) << 4u) |
           (copies & 0xFu);
}

constexpr uint32_t make_golay_short_cell_tag(
    uint32_t profile,
    uint32_t algorithm) noexcept {
    return (uint32_t{3} << 28u) |
           ((profile & 0xFu) << 4u) |
           (algorithm & 0xFu);
}

constexpr uint32_t make_viterbi_wava_cell_tag(
    uint32_t constraint,
    uint32_t data_bits,
    uint32_t termination,
    uint32_t profile,
    uint32_t list,
    uint32_t punctured) noexcept {
    return (uint32_t{4} << 28u) |
           ((constraint & 0xFu) << 24u) |
           ((data_bits & 0x1FFFu) << 11u) |
           ((termination & 0x3u) << 9u) |
           ((profile & 0x3u) << 7u) |
           ((punctured != 0u ? 1u : 0u) << 6u) |
           (((list > 0u ? (list - 1u) : 0u) & 0x3Fu));
}

constexpr uint32_t make_viterbi_ccsds_cell_tag(
    uint32_t constraint,
    uint32_t data_bits,
    uint32_t interleave,
    uint32_t list,
    uint32_t punctured) noexcept {
    return (uint32_t{5} << 28u) |
           ((constraint & 0xFu) << 24u) |
           ((data_bits & 0x3FFFu) << 10u) |
           ((interleave & 0x7u) << 7u) |
           ((punctured != 0u ? 1u : 0u) << 6u) |
           (((list > 0u ? (list - 1u) : 0u) & 0x3Fu));
}

constexpr uint32_t make_mlse_cell_tag(
    uint32_t line_code,
    uint32_t data_bits,
    uint32_t m,
    uint32_t list) noexcept {
    return (uint32_t{6} << 28u) |
           ((line_code & 0x7u) << 25u) |
           ((data_bits & 0x1FFFu) << 12u) |
           ((m & 0xFu) << 8u) |
           (list & 0xFFu);
}

constexpr uint32_t make_osd_cell_tag(
    uint32_t profile,
    uint32_t n,
    uint32_t k,
    uint32_t order) noexcept {
    return (uint32_t{7} << 28u) |
           ((profile & 0x7u) << 25u) |
           ((n & 0x3FFu) << 15u) |
           ((k & 0x3FFu) << 5u) |
           (order & 0x1Fu);
}

constexpr uint32_t make_ldpc_hf_cell_tag(
    uint32_t graph,
    uint32_t order,
    uint32_t fold_crc) noexcept {
    return (uint32_t{8} << 28u) |
           ((graph & 0xFFu) << 8u) |
           ((order & 0xFu) << 1u) |
           (fold_crc != 0u ? 1u : 0u);
}

constexpr uint32_t make_vara_hf_bulk_cell_tag(
    uint32_t k,
    uint32_t rate) noexcept {
    return (uint32_t{9} << 28u) |
           ((k & 0x1FFFu) << 4u) |
           (rate & 0xFu);
}

constexpr uint32_t make_vara_hf_ctrl_cell_tag(
    uint32_t control) noexcept {
    return (uint32_t{9} << 28u) |
           (uint32_t{1} << 27u) |
           (control & 0xFu);
}

constexpr uint32_t make_adsb_cell_tag(
    uint32_t track_confirmed,
    bool has_known_addr,
    bool has_burst) noexcept {
    return (uint32_t{10} << 28u) |
           (uint32_t{1} << 25u) |
           ((track_confirmed != 0u ? 1u : 0u) << 2u) |
           ((has_known_addr ? 1u : 0u) << 1u) |
           (has_burst ? 1u : 0u);
}

constexpr uint32_t make_ble_cell_tag(
    uint32_t spreading,
    uint32_t pdu_bits,
    uint32_t list) noexcept {
    return (uint32_t{10} << 28u) |
           (uint32_t{2} << 25u) |
           ((spreading & 0xFu) << 21u) |
           ((pdu_bits & 0x1FFFu) << 8u) |
           (list & 0xFFu);
}

constexpr uint32_t make_rfid_cell_tag(
    uint32_t profile,
    uint32_t line_code,
    uint32_t data_bits,
    uint32_t m,
    uint32_t list) noexcept {
    return (uint32_t{10} << 28u) |
           (uint32_t{3} << 25u) |
           ((profile & 0x3u) << 23u) |
           ((line_code & 0x3u) << 21u) |
           ((data_bits & 0x7FFu) << 10u) |
           ((m & 0xFu) << 6u) |
           (((list > 0u ? (list - 1u) : 0u) & 0x3Fu));
}

#include "../generated/cell_bounds.inc"

constexpr uint32_t find_calibrated_cell_id(
    uint32_t decoder_tag,
    uint32_t model,
    uint32_t fa_bits,
    uint32_t odds_bits,
    uint32_t looks) noexcept {
    for (size_t i = 0u; i < kCalibratedCellCount; ++i) {
        const CalibratedCellRecord &rec = kCalibratedCells[i];
        if (rec.decoder_tag == decoder_tag &&
            rec.model == model &&
            rec.fa_bits == fa_bits &&
            rec.odds_bits == odds_bits &&
            rec.looks == looks) {
            return rec.calibration_id;
        }
    }
    return 0u;
}

inline uint32_t find_calibrated_cell_id(
    uint32_t decoder_tag,
    const bobcat_verify_policy_t &pol) noexcept {
    return find_calibrated_cell_id(
        decoder_tag, pol.model, pol.fa_bits, pol.odds_bits, pol.looks);
}

} // namespace bobcat::verify

#endif // BOBCAT_VERIFY_CELL_REGISTRY_HPP
