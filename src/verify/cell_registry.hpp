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

namespace detail {

[[maybe_unused]] static constexpr uint64_t mix64_step(uint64_t h, uint64_t x) noexcept {
    h ^= x + 0x9E3779B97F4A7C15ULL;
    h = (h ^ (h >> 30u)) * 0xBF58476D1CE4E5B9ULL;
    h = (h ^ (h >> 27u)) * 0x94D049BB133111EBULL;
    return h ^ (h >> 31u);
}

[[maybe_unused]] static constexpr uint32_t finish_family_tag(uint32_t family_nibble, uint64_t h) noexcept {
    uint32_t body = static_cast<uint32_t>((h ^ (h >> 28u)) & 0x0FFFFFFFULL);
    if (body == 0u) {
        body = 1u;
    }
    return ((family_nibble & 0xFu) << 28u) | body;
}

} // namespace detail

static constexpr uint32_t kVerifyStandaloneCellTag = 0x00000000u;

[[maybe_unused]] static constexpr uint32_t make_verify_cell_tag() noexcept {
    return kVerifyStandaloneCellTag;
}

[[maybe_unused]] static constexpr uint32_t make_rs1b_cell_tag(
    uint32_t n,
    uint32_t k,
    uint32_t poly,
    uint32_t fcr,
    uint32_t prim,
    uint32_t basis,
    uint32_t soft_mode) noexcept {
    uint64_t h = 1ULL;
    h = detail::mix64_step(h, n);
    h = detail::mix64_step(h, k);
    h = detail::mix64_step(h, poly);
    h = detail::mix64_step(h, fcr);
    h = detail::mix64_step(h, prim);
    h = detail::mix64_step(h, basis);
    h = detail::mix64_step(h, soft_mode);
    return detail::finish_family_tag(1u, h);
}

[[maybe_unused]] static constexpr uint32_t make_rs1b_cell_tag(const bobcat_rs1b_params_t &p) noexcept {
    return make_rs1b_cell_tag(p.n, p.k, p.polynomial, p.fcr, p.prim, p.basis, p.soft_mode);
}

[[maybe_unused]] static constexpr uint32_t make_qr_header_cell_tag(
    uint32_t profile,
    uint32_t copies) noexcept {
    uint64_t h = 2ULL;
    h = detail::mix64_step(h, profile);
    h = detail::mix64_step(h, copies);
    return detail::finish_family_tag(2u, h);
}

[[maybe_unused]] static constexpr uint32_t make_golay_short_cell_tag(
    uint32_t profile,
    uint32_t algorithm,
    uint32_t tc63_ignore_filler = 0u) noexcept {
    uint64_t h = 3ULL;
    h = detail::mix64_step(h, profile);
    h = detail::mix64_step(h, algorithm);
    h = detail::mix64_step(h, (tc63_ignore_filler != 0u) ? 1ULL : 0ULL);
    return detail::finish_family_tag(3u, h);
}

[[maybe_unused]] static constexpr uint32_t make_golay_short_cell_tag(const bobcat_golay_short_params_t &p) noexcept {
    const uint32_t ign =
        (p.profile == BOBCAT_SHORT_TC63 && (p.uap & BOBCAT_TC63_IGNORE_FILLER) != 0u) ? 1u : 0u;
    return make_golay_short_cell_tag(p.profile, p.algorithm, ign);
}

[[maybe_unused]] static constexpr uint32_t make_viterbi_wava_cell_tag(
    uint32_t constraint,
    uint32_t data_bits,
    uint32_t g0,
    uint32_t g1,
    uint32_t invert,
    uint32_t termination,
    uint32_t profile,
    uint32_t list,
    uint32_t period,
    uint64_t puncture,
    uint32_t start_state = 0u) noexcept {
    uint64_t h = 4ULL;
    h = detail::mix64_step(h, constraint);
    h = detail::mix64_step(h, data_bits);
    h = detail::mix64_step(h, g0);
    h = detail::mix64_step(h, g1);
    h = detail::mix64_step(h, invert);
    h = detail::mix64_step(h, termination);
    h = detail::mix64_step(h, profile);
    h = detail::mix64_step(h, list);
    h = detail::mix64_step(h, period);
    h = detail::mix64_step(h, puncture);
    h = detail::mix64_step(h, start_state);
    return detail::finish_family_tag(4u, h);
}

[[maybe_unused]] static constexpr uint32_t make_viterbi_wava_cell_tag(const bobcat_viterbi_wava_params_t &p) noexcept {
    return make_viterbi_wava_cell_tag(
        p.constraint, p.data_bits, p.g0, p.g1, p.invert,
        p.termination, p.profile, p.list, p.period, p.puncture, p.start_state);
}

[[maybe_unused]] static constexpr uint32_t make_viterbi_ccsds_cell_tag(
    uint32_t constraint,
    uint32_t data_bits,
    uint32_t g0,
    uint32_t g1,
    uint32_t invert,
    uint32_t termination,
    uint32_t interleave,
    uint32_t list,
    uint32_t period,
    uint64_t puncture,
    uint32_t start_state = 0u) noexcept {
    uint64_t h = 5ULL;
    h = detail::mix64_step(h, constraint);
    h = detail::mix64_step(h, data_bits);
    h = detail::mix64_step(h, g0);
    h = detail::mix64_step(h, g1);
    h = detail::mix64_step(h, invert);
    h = detail::mix64_step(h, termination);
    h = detail::mix64_step(h, interleave);
    h = detail::mix64_step(h, list);
    h = detail::mix64_step(h, period);
    h = detail::mix64_step(h, puncture);
    h = detail::mix64_step(h, start_state);
    return detail::finish_family_tag(5u, h);
}

[[maybe_unused]] static constexpr uint32_t make_viterbi_ccsds_cell_tag(const bobcat_viterbi_wava_params_t &p) noexcept {
    return make_viterbi_ccsds_cell_tag(
        p.constraint, p.data_bits, p.g0, p.g1, p.invert,
        p.termination, p.interleave, p.list, p.period, p.puncture, p.start_state);
}

[[maybe_unused]] static constexpr uint32_t make_mlse_cell_tag(
    uint32_t line_code,
    uint32_t data_bits,
    uint32_t m,
    uint32_t list) noexcept {
    uint64_t h = 6ULL;
    h = detail::mix64_step(h, line_code);
    h = detail::mix64_step(h, data_bits);
    h = detail::mix64_step(h, m);
    h = detail::mix64_step(h, list);
    return detail::finish_family_tag(6u, h);
}

[[maybe_unused]] static constexpr uint64_t hash_osd_generator(const uint8_t *bytes, size_t len) noexcept {
    if (bytes == nullptr || len == 0u) {
        return 0ULL;
    }
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0u; i < len; ++i) {
        h ^= static_cast<uint64_t>(bytes[i]);
        h *= 0x100000001B3ULL;
    }
    h = detail::mix64_step(h, static_cast<uint64_t>(len));
    return (h == 0ULL) ? 1ULL : h;
}

[[maybe_unused]] static constexpr uint32_t make_osd_cell_tag(
    uint32_t profile,
    uint32_t n,
    uint32_t k,
    uint32_t order,
    uint64_t custom_gen_hash = 0ULL) noexcept {
    uint64_t h = 7ULL;
    h = detail::mix64_step(h, profile);
    h = detail::mix64_step(h, n);
    h = detail::mix64_step(h, k);
    h = detail::mix64_step(h, order);
    h = detail::mix64_step(h, (profile == BOBCAT_OSD_CUSTOM) ? custom_gen_hash : 0ULL);
    return detail::finish_family_tag(7u, h);
}

[[maybe_unused]] static inline uint32_t make_osd_cell_tag(const bobcat_osd_params_t &p) noexcept {
    const uint64_t gh = (p.profile == BOBCAT_OSD_CUSTOM)
        ? hash_osd_generator(static_cast<const uint8_t *>(p.generator.data), p.generator.bytes)
        : 0ULL;
    return make_osd_cell_tag(p.profile, p.n, p.k, p.order, gh);
}

[[maybe_unused]] static constexpr uint32_t make_ldpc_hf_cell_tag(
    uint32_t graph,
    uint32_t iterations,
    uint32_t order,
    uint32_t fold_crc) noexcept {
    uint64_t h = 8ULL;
    h = detail::mix64_step(h, graph);
    h = detail::mix64_step(h, iterations);
    h = detail::mix64_step(h, order);
    h = detail::mix64_step(h, (fold_crc != 0u) ? 1ULL : 0ULL);
    return detail::finish_family_tag(8u, h);
}

[[maybe_unused]] static constexpr uint32_t make_ldpc_hf_cell_tag(const bobcat_ldpc_hf_params_t &p) noexcept {
    return make_ldpc_hf_cell_tag(p.graph, p.iterations, p.order, p.fold_crc);
}

[[maybe_unused]] static constexpr uint32_t make_vara_hf_bulk_cell_tag(
    uint32_t k,
    uint32_t rate) noexcept {
    uint64_t h = 9ULL;
    h = detail::mix64_step(h, 0ULL);
    h = detail::mix64_step(h, k);
    h = detail::mix64_step(h, rate);
    return detail::finish_family_tag(9u, h);
}

[[maybe_unused]] static constexpr uint32_t make_vara_hf_ctrl_cell_tag(
    uint32_t control) noexcept {
    uint64_t h = 9ULL;
    h = detail::mix64_step(h, 1ULL);
    h = detail::mix64_step(h, control);
    return detail::finish_family_tag(9u, h);
}

[[maybe_unused]] static constexpr uint32_t make_adsb_cell_tag(
    uint32_t track_confirmed,
    bool has_known_addr,
    bool has_burst) noexcept {
    uint64_t h = 10ULL;
    h = detail::mix64_step(h, 1ULL);
    h = detail::mix64_step(h, (track_confirmed != 0u) ? 1ULL : 0ULL);
    h = detail::mix64_step(h, has_known_addr ? 1ULL : 0ULL);
    h = detail::mix64_step(h, has_burst ? 1ULL : 0ULL);
    return detail::finish_family_tag(10u, h);
}

[[maybe_unused]] static constexpr uint32_t make_ble_cell_tag(
    uint32_t spreading,
    uint32_t pdu_bits,
    uint32_t list) noexcept {
    uint64_t h = 10ULL;
    h = detail::mix64_step(h, 2ULL);
    h = detail::mix64_step(h, spreading);
    h = detail::mix64_step(h, pdu_bits);
    h = detail::mix64_step(h, list);
    return detail::finish_family_tag(10u, h);
}

[[maybe_unused]] static constexpr uint32_t make_rfid_cell_tag(
    uint32_t profile,
    uint32_t line_code,
    uint32_t data_bits,
    uint32_t m,
    uint32_t list) noexcept {
    uint64_t h = 10ULL;
    h = detail::mix64_step(h, 3ULL);
    h = detail::mix64_step(h, profile);
    h = detail::mix64_step(h, line_code);
    h = detail::mix64_step(h, data_bits);
    h = detail::mix64_step(h, m);
    h = detail::mix64_step(h, list);
    return detail::finish_family_tag(10u, h);
}

#include "../generated/cell_bounds.inc"

[[maybe_unused]] static constexpr uint32_t find_calibrated_cell_id(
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

[[maybe_unused]] static inline uint32_t find_calibrated_cell_id(
    uint32_t decoder_tag,
    const bobcat_verify_policy_t &pol) noexcept {
    return find_calibrated_cell_id(
        decoder_tag, pol.model, pol.fa_bits, pol.odds_bits, pol.looks);
}

} // namespace bobcat::verify

#endif // BOBCAT_VERIFY_CELL_REGISTRY_HPP
