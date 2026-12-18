/*
 * Bobcat (BOBCAT_1.0) — Calibrated TAIL_CELL lookup & pure-integer Q16 log-odds
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "verify/internal.hpp"

namespace bobcat::verify {

namespace detail {

[[maybe_unused]] static constexpr uint32_t rotr32(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

// Pure-integer FIPS 180-4 SHA-256 over (tag_a_le32 || tag_b_le32 || data[0..len-1])
// returning 4 big-endian 64-bit digest words (256 bits, zero lossy folding).
void sha256_tagged_words4(
    uint32_t tag_a,
    uint32_t tag_b,
    const uint8_t *data,
    size_t len,
    uint64_t out_digest[4]) noexcept {
    constexpr uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };

    uint32_t h0 = 0x6a09e667u, h1 = 0xbb67ae85u, h2 = 0x3c6ef372u, h3 = 0xa54ff53au;
    uint32_t h4 = 0x510e527fu, h5 = 0x9b05688cu, h6 = 0x1f83d9abu, h7 = 0x5be0cd19u;

    const size_t total_msg = 8u + len;
    const uint64_t total_bits = static_cast<uint64_t>(total_msg) * 8ULL;
    const size_t rem = (total_msg + 9u) % 64u;
    const size_t pad_zeros = (rem == 0u) ? 0u : (64u - rem);
    const size_t total_padded = total_msg + 1u + pad_zeros + 8u;

    auto get_byte = [&](size_t idx) constexpr noexcept -> uint8_t {
        if (idx < 4u) {
            return static_cast<uint8_t>((tag_a >> (8u * idx)) & 0xFFu);
        }
        if (idx < 8u) {
            return static_cast<uint8_t>((tag_b >> (8u * (idx - 4u))) & 0xFFu);
        }
        if (idx < total_msg) {
            return data[idx - 8u];
        }
        if (idx == total_msg) {
            return 0x80u;
        }
        if (idx >= total_padded - 8u) {
            const size_t sh = 8u * (total_padded - 1u - idx);
            return static_cast<uint8_t>((total_bits >> sh) & 0xFFULL);
        }
        return 0u;
    };

    for (size_t blk = 0u; blk < total_padded; blk += 64u) {
        uint32_t w[64]{};
        for (size_t i = 0u; i < 16u; ++i) {
            const size_t b = blk + 4u * i;
            w[i] = (static_cast<uint32_t>(get_byte(b)) << 24u) |
                   (static_cast<uint32_t>(get_byte(b + 1u)) << 16u) |
                   (static_cast<uint32_t>(get_byte(b + 2u)) << 8u) |
                   static_cast<uint32_t>(get_byte(b + 3u));
        }
        for (size_t i = 16u; i < 64u; ++i) {
            const uint32_t s0 = rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const uint32_t s1 = rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }
        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4, f = h5, g = h6, h = h7;
        for (size_t i = 0u; i < 64u; ++i) {
            const uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = h + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;
            h = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h0 += a; h1 += b; h2 += c; h3 += d;
        h4 += e; h5 += f; h6 += g; h7 += h;
    }

    out_digest[0] = (static_cast<uint64_t>(h0) << 32u) | h1;
    out_digest[1] = (static_cast<uint64_t>(h2) << 32u) | h3;
    out_digest[2] = (static_cast<uint64_t>(h4) << 32u) | h5;
    out_digest[3] = (static_cast<uint64_t>(h6) << 32u) | h7;
}

} // namespace detail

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
    const DecoderCellSpec &decoder_spec,
    const bobcat_verify_policy_t &policy,
    CalibratedCellInfo *out_cell) noexcept {
    if (calibration_id == 0u || out_cell == nullptr || decoder_spec.family == kFamilyStandalone) {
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
            if (rec.spec.family == kFamilyStandalone ||
                !rec.spec.equals(decoder_spec) ||
                rec.model != policy.model ||
                rec.fa_bits != policy.fa_bits ||
                rec.odds_bits != policy.odds_bits ||
                rec.looks != policy.looks ||
                rec.cal_ref_bits != rec.min_ref_bits ||
                rec.min_np_excess_q16 == 0u ||
                policy.llr_scale_q16 < rec.min_llr_scale_q16 ||
                policy.llr_scale_q16 > rec.max_llr_scale_q16) {
                return false;
            }
            // Enforce calibrated SNR floor whenever caller specifies an explicit channel es_n0_q20
            // (1048576u == 1.0 in Q20 is bobcat_verify_policy_init's default placeholder).
            if (policy.es_n0_q20 != 0u && policy.es_n0_q20 != 1048576u &&
                policy.es_n0_q20 < rec.min_es_n0_q20) {
                return false;
            }
            out_cell->calibration_id = rec.calibration_id;
            out_cell->spec = rec.spec;
            out_cell->model = rec.model;
            out_cell->fa_bits = rec.fa_bits;
            out_cell->odds_bits = rec.odds_bits;
            out_cell->looks = rec.looks;
            out_cell->min_cands = rec.min_cands;
            out_cell->min_np_excess_q16 = rec.min_np_excess_q16;
            out_cell->l_lo_q48 = rec.l_lo_q48;
            out_cell->u_hi_q48 = rec.u_hi_q48;
            out_cell->es_n0_cdb = rec.es_n0_cdb;
            out_cell->min_es_n0_q20 = rec.min_es_n0_q20;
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
