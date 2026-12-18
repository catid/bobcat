/*
 * Bobcat (BOBCAT_1.0) — Calibrated TAIL_CELL lookup & pure-integer Q16 log-odds
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "verify/internal.hpp"

namespace bobcat::verify {

namespace {


// Pure-integer upward-rounded Q64 enclosure of 2^(frac_q16 / 65536) for frac_q16 in 0..65535.
static uint64_t exp2_frac_ceil_q60(uint32_t frac_q16) noexcept {
    static constexpr uint64_t kOneQ60 = (uint64_t{1} << 60u);
    if (frac_q16 == 0u) {
        return kOneQ60;
    }
    // Precompute ceil(2^(2^-k) * 2^60) for k = 1..16 (verified via 100-digit Decimal)
    static constexpr uint64_t kPow2NegKCeilQ60[16] = {
        1630477228166597777ULL, // k=1: 2^(1/2)
        1371062456318104878ULL, // k=2: 2^(1/4)
        1257269815929830109ULL, // k=3: 2^(1/8)
        1203965700457697123ULL, // k=4: 2^(1/16)
        1178167198179750971ULL, // k=5: 2^(1/32)
        1165475996665667823ULL, // k=6: 2^(1/64)
        1159181754367685998ULL, // k=7: 2^(1/128)
        1156047391917129431ULL, // k=8: 2^(1/256)
        1154483390303177195ULL, // k=9: 2^(1/512)
        1153702183144312518ULL, // k=10: 2^(1/1024)
        1153311777820267003ULL, // k=11: 2^(1/2048)
        1153116624702523244ULL, // k=12: 2^(1/4096)
        1153019060527275927ULL, // k=13: 2^(1/8192)
        1152970281535252810ULL, // k=14: 2^(1/16384)
        1152945892813103189ULL, // k=15: 2^(1/32768)
        1152933698645489089ULL, // k=16: 2^(1/65536)
    };
    uint64_t acc = kOneQ60;
    for (uint32_t bit = 0u; bit < 16u; ++bit) {
        if (((frac_q16 >> (15u - bit)) & 1u) != 0u) {
            const __uint128_t prod =
                static_cast<__uint128_t>(acc) *
                static_cast<__uint128_t>(kPow2NegKCeilQ60[bit]);
            // Ceiling division by 2^60 so upper bound never under-approximates
            acc = static_cast<uint64_t>((prod + ((__uint128_t{1} << 60u) - 1u)) >> 60u);
        }
    }
    return acc;
}

static uint32_t bit_length_u128(__uint128_t v) noexcept {
    uint32_t n = 0u;
    while (v != 0u) {
        v >>= 1u;
        ++n;
    }
    return n;
}

// Downward-rounded Q16 floor(65536 * log2(num / den)) for num > 0, den > 0.
static int64_t log2_ratio_floor_q16(__uint128_t num, __uint128_t den) noexcept {
    // Normalize num and den into Q60 interval [1, 2) with downward rounding on num/den.
    const uint32_t bn = bit_length_u128(num);
    const uint32_t bd = bit_length_u128(den);
    int32_t k = static_cast<int32_t>(bn) - static_cast<int32_t>(bd);

    // Scale both near 2^60 conservatively: n_norm <= num * 2^s_n, d_norm >= den * 2^s_d
    auto scale_down_to_62 = [](__uint128_t x, int32_t *shift_applied) noexcept -> __uint128_t {
        const uint32_t bx = bit_length_u128(x);
        if (bx > 62u) {
            const uint32_t shr = bx - 62u;
            *shift_applied = -static_cast<int32_t>(shr);
            return x >> shr; // floor
        }
        const uint32_t shl = 62u - bx;
        *shift_applied = static_cast<int32_t>(shl);
        return x << shl;
    };
    auto scale_up_to_62 = [](__uint128_t x, int32_t *shift_applied) noexcept -> __uint128_t {
        const uint32_t bx = bit_length_u128(x);
        if (bx > 62u) {
            const uint32_t shr = bx - 62u;
            *shift_applied = -static_cast<int32_t>(shr);
            const __uint128_t mask = (__uint128_t{1} << shr) - 1u;
            return (x >> shr) + ((x & mask) != 0u ? 1u : 0u); // ceil
        }
        const uint32_t shl = 62u - bx;
        *shift_applied = static_cast<int32_t>(shl);
        return x << shl;
    };

    int32_t sn = 0;
    int32_t sd = 0;
    const __uint128_t n62 = scale_down_to_62(num, &sn);
    const __uint128_t d62 = scale_up_to_62(den, &sd);
    // num / den >= (n62 / d62) * 2^(sd - sn)
    k = sd - sn;

    static constexpr uint32_t kQ = 60u;
    __uint128_t ratio_q60 = (n62 << kQ) / d62; // floor((n62 / d62) * 2^60), in [2^59, 2^61]
    if (ratio_q60 == 0u) {
        return BOBCAT_LOG_ZERO;
    }
    while (ratio_q60 < (__uint128_t{1} << kQ)) {
        ratio_q60 <<= 1u;
        --k;
    }
    while (ratio_q60 >= (__uint128_t{2} << kQ)) {
        ratio_q60 >>= 1u;
        ++k;
    }

    uint32_t frac_bits = 0u;
    for (uint32_t b = 0u; b < 16u; ++b) {
        ratio_q60 = (ratio_q60 * ratio_q60) >> kQ; // floor squaring preserves lower bound
        frac_bits <<= 1u;
        if (ratio_q60 >= (__uint128_t{2} << kQ)) {
            frac_bits |= 1u;
            ratio_q60 >>= 1u;
        }
    }

    return (static_cast<int64_t>(k) * int64_t{65536}) + static_cast<int64_t>(frac_bits);
}

} // namespace

bool lookup_calibrated_cell(
    uint32_t calibration_id,
    uint32_t decoder_tag,
    const bobcat_verify_policy_t &policy,
    CalibratedCellInfo *out_cell) noexcept {
    if (calibration_id == 0u || out_cell == nullptr) {
        return false;
    }
    size_t lo = 0u;
    size_t hi = kCalibratedCellCount;
    while (lo < hi) {
        const size_t mid = lo + ((hi - lo) >> 1u);
        const CalibratedCellRecord &rec = kCalibratedCells[mid];
        if (rec.calibration_id < calibration_id) {
            lo = mid + 1u;
        } else if (rec.calibration_id > calibration_id) {
            hi = mid;
        } else {
            if (rec.decoder_tag != decoder_tag ||
                rec.model != policy.model ||
                rec.fa_bits != policy.fa_bits ||
                rec.odds_bits != policy.odds_bits ||
                rec.looks != policy.looks ||
                policy.llr_scale_q16 < rec.min_llr_scale_q16 ||
                policy.llr_scale_q16 > rec.max_llr_scale_q16) {
                return false;
            }
            out_cell->calibration_id = rec.calibration_id;
            out_cell->decoder_tag = rec.decoder_tag;
            out_cell->model = rec.model;
            out_cell->fa_bits = rec.fa_bits;
            out_cell->odds_bits = rec.odds_bits;
            out_cell->looks = rec.looks;
            out_cell->min_cands = rec.min_cands;
            out_cell->min_np_excess_q16 = rec.min_np_excess_q16;
            out_cell->l_lo_q48 = rec.l_lo_q48;
            out_cell->u_hi_q48 = rec.u_hi_q48;
            out_cell->es_n0_cdb = rec.es_n0_cdb;
            out_cell->cal_ref_bits = rec.cal_ref_bits;
            out_cell->min_ref_bits = rec.min_ref_bits;
            out_cell->min_llr_scale_q16 = rec.min_llr_scale_q16;
            out_cell->max_llr_scale_q16 = rec.max_llr_scale_q16;
            return true;
        }
    }
    return false;
}

bool compute_cell_posterior_q16(
    const CalibratedCellInfo &cell,
    const bobcat_verify_policy_t &policy,
    int64_t *out_q_cell_q16) noexcept {
    static constexpr uint64_t kOneQ48 = (uint64_t{1} << 48u);
    if (out_q_cell_q16 == nullptr || cell.l_lo_q48 == 0u || cell.l_lo_q48 > kOneQ48 ||
        cell.u_hi_q48 >= kOneQ48) {
        return false;
    }

    // Q_cell = log2( ((1 - u) * l) / (u * l + 2^(h - F)) )
    // Scale both numerator and denominator by 2^96:
    //   num96 = (2^48 - u_q48) * l_q48
    //   den96 = u_q48 * l_q48 + ceil(2^(96 + h_q16/65536 - F))
    const __uint128_t num96 =
        static_cast<__uint128_t>(kOneQ48 - cell.u_hi_q48) *
        static_cast<__uint128_t>(cell.l_lo_q48);
    if (num96 == 0u) {
        return false;
    }

    const __uint128_t ul96 =
        static_cast<__uint128_t>(cell.u_hi_q48) *
        static_cast<__uint128_t>(cell.l_lo_q48);

    if (policy.log_h0_h1_q16 < 0 || policy.fa_bits < 20u || policy.fa_bits > 60u) {
        return false;
    }
    const uint32_t h_u32 = static_cast<uint32_t>(policy.log_h0_h1_q16);
    const int32_t h_int = static_cast<int32_t>(h_u32 >> 16u);
    if (h_int > 32) {
        return false;
    }
    const uint32_t h_frac = h_u32 & 0xFFFFu;
    const uint64_t frac_q60 = exp2_frac_ceil_q60(h_frac); // in [2^60, 2^61]

    // Target exponent on 2^0 is E_shift = 96 + h_int - F, and frac_q60 already has 2^60:
    // So term96 = ceil(frac_q60 * 2^(96 + h_int - F - 60)) = ceil(frac_q60 * 2^(36 + h_int - F))
    // Since h_int in [0, 32] and F in [20, 60], (36 + h_int - F) is in [-24, +48]!
    const int32_t shift = 36 + h_int - static_cast<int32_t>(policy.fa_bits);
    __uint128_t noise_term96 = 0u;
    if (shift >= 0) {
        noise_term96 = static_cast<__uint128_t>(frac_q60) << static_cast<uint32_t>(shift);
    } else {
        const uint32_t rsh = static_cast<uint32_t>(-shift);
        const __uint128_t mask = (__uint128_t{1} << rsh) - 1u;
        const __uint128_t f128 = static_cast<__uint128_t>(frac_q60);
        noise_term96 = (f128 >> rsh) + ((f128 & mask) != 0u ? 1u : 0u);
    }

    const __uint128_t den96 = ul96 + noise_term96;
    if (den96 == 0u) {
        return false;
    }

    *out_q_cell_q16 = log2_ratio_floor_q16(num96, den96);
    return (*out_q_cell_q16 != BOBCAT_LOG_ZERO);
}

} // namespace bobcat::verify
