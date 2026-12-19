/*
 * Bobcat (BOBCAT_1.0) — Convolutional, WAVA, Concatenated CCSDS & MLSE Engine
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "viterbi/internal.hpp"
#include "viterbi/kernels_common.hpp"
#include "core/arena.hpp"
#include "core/bitspan.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/metrics.hpp"
#include "core/private.hpp"
#include "verify/internal.hpp"

namespace bobcat::viterbi {

namespace {

static constexpr uint32_t kProfileTagViterbiRaw   = 0x56545241u; // 'VTRA'
static constexpr uint32_t kProfileTagViterbiM17   = 0x56544D31u; // 'VTM1'
static constexpr uint32_t kProfileTagViterbiCcsds = 0x56544343u; // 'VTCC'
static constexpr uint32_t kProfileTagMlse         = 0x4D4C5345u; // 'MLSE'

static constexpr uint64_t kM17LsfPuncture = 0x1bbbbbbbbbbbbbbbULL;

static inline uint32_t msb_pos_u32(uint32_t v) noexcept {
    uint32_t r = 0u;
    while ((v >> 1u) != 0u) {
        v >>= 1u;
        ++r;
    }
    return r;
}

static inline uint32_t popcount_u64_portable(uint64_t x) noexcept {
    x = x - ((x >> 1u) & 0x5555555555555555ULL);
    x = (x & 0x3333333333333333ULL) + ((x >> 2u) & 0x3333333333333333ULL);
    x = (x + (x >> 4u)) & 0x0F0F0F0F0F0F0F0FULL;
    return static_cast<uint32_t>((x * 0x0101010101010101ULL) >> 56u);
}

static constexpr uint32_t parity_u32_portable(uint32_t x) noexcept {
    x ^= (x >> 16u);
    x ^= (x >> 8u);
    x ^= (x >> 4u);
    x ^= (x >> 2u);
    x ^= (x >> 1u);
    return x & 1u;
}

static inline uint32_t gf2_poly_gcd(uint32_t a, uint32_t b) noexcept {
    while (a != 0u && b != 0u) {
        const uint32_t da = msb_pos_u32(a);
        const uint32_t db = msb_pos_u32(b);
        if (da >= db) {
            a ^= (b << (da - db));
        } else {
            b ^= (a << (db - da));
        }
    }
    return a | b;
}

static inline bool is_valid_list_k7(uint32_t list) noexcept {
    return list == 1u || list == 2u || list == 4u ||
           list == 8u || list == 16u || list == 32u;
}

static inline bool compute_trellis_arena_bytes(
    uint32_t total_steps, uint32_t num_states, bool add_concat_mib, size_t *out_bytes) noexcept {
    // Normative §2.5: V(T, S) = R(262144 + 16 * T * S + 128 * T) (+ 1048576 for CCSDS_RS)
    size_t ts = 0u;
    size_t term_ts = 0u;
    size_t term_t = 0u;
    size_t sum1 = 0u;
    size_t sum2 = 0u;
    size_t rounded = 0u;
    if (!checked_mul_size(static_cast<size_t>(total_steps), static_cast<size_t>(num_states), &ts) ||
        !checked_mul_size(ts, 16u, &term_ts) ||
        !checked_mul_size(static_cast<size_t>(total_steps), 128u, &term_t) ||
        !checked_add_size(262144u, term_ts, &sum1) ||
        !checked_add_size(sum1, term_t, &sum2) ||
        !round_up_64(sum2, &rounded)) {
        return false;
    }
    if (add_concat_mib) {
        if (!checked_add_size(rounded, 1048576u, &rounded)) {
            return false;
        }
    }
    *out_bytes = rounded;
    return true;
}

static inline uint32_t count_kept_coded_bits(
    uint32_t total_steps, uint32_t period, uint64_t puncture) noexcept {
    const uint32_t raw_bits = 2u * total_steps;
    const uint32_t full_periods = raw_bits / period;
    const uint32_t rem_bits = raw_bits % period;
    const uint32_t ones_per = static_cast<uint32_t>(popcount_u64_portable(puncture));
    const uint64_t rem_mask = (rem_bits == 0u)
        ? 0ULL
        : (puncture & ((uint64_t{1} << rem_bits) - 1ULL));
    const uint32_t rem_ones = static_cast<uint32_t>(popcount_u64_portable(rem_mask));
    return full_periods * ones_per + rem_ones;
}

struct ViterbiGeometry {
    uint32_t K;
    uint32_t S;
    uint32_t T;
    uint32_t data_steps;
    uint32_t user_data_bits;
    size_t user_data_bytes;
    uint32_t u_prior_bits;
    uint32_t coded_bits;
    size_t coded_bytes;
    size_t req_ws_bytes;
};

// entry_mode: 0 = workspace_bytes, 1 = encode, 2 = decode, 3 = decode_ccsds
static bobcat_status_t validate_viterbi_params(
    const bobcat_viterbi_wava_params_t *p,
    uint32_t entry_mode,
    ViterbiGeometry *out) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_viterbi_wava_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->struct_bytes != sizeof(bobcat_viterbi_wava_params_t)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if (p->reserved != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    if (p->profile > BOBCAT_TRELLIS_CCSDS_RS) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    const uint32_t K = p->constraint;
    if (K != 4u && K != 5u && K != 7u && K != 9u) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (entry_mode == 2u && p->profile == BOBCAT_TRELLIS_CCSDS_RS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (entry_mode == 3u && p->profile != BOBCAT_TRELLIS_CCSDS_RS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->data_bits < 1u || p->data_bits > 10240u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->g0 == 0u || p->g1 == 0u || (p->g0 >> K) != 0u || (p->g1 >> K) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (((p->g0 | p->g1) >> (K - 1u)) != 1u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (gf2_poly_gcd(p->g0, p->g1) != 1u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->invert > 3u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->termination != BOBCAT_ZERO_TAIL &&
        p->termination != BOBCAT_TRUNCATED &&
        p->termination != BOBCAT_TAIL_BITING) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t S = 1u << (K - 1u);
    if (p->termination == BOBCAT_TRUNCATED) {
        if (p->start_state >= S) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (p->start_state != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }
    if (p->termination == BOBCAT_TAIL_BITING && p->data_bits < (K - 1u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->period < 1u || p->period > 64u || p->puncture == 0ULL) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->period < 64u && (p->puncture >> p->period) != 0ULL) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if (K == 9u) {
        if (p->termination != BOBCAT_TAIL_BITING || p->list != 1u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else if (p->termination == BOBCAT_TAIL_BITING) {
        if (p->list != 1u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (!is_valid_list_k7(p->list)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    uint32_t user_bits = 0u;
    size_t user_bytes = 0u;
    uint32_t u_prior = 0u;

    if (p->profile == BOBCAT_TRELLIS_RAW) {
        if (p->interleave != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        user_bits = p->data_bits;
        user_bytes = packed_bit_bytes(p->data_bits);
        u_prior = p->data_bits;
    } else if (p->profile == BOBCAT_TRELLIS_M17_LSF) {
        if (K != 5u || p->data_bits != 240u ||
            p->g0 != 0x19u || p->g1 != 0x17u || p->invert != 0u ||
            p->termination != BOBCAT_ZERO_TAIL ||
            p->period != 61u || p->puncture != kM17LsfPuncture ||
            p->interleave != 0u || p->start_state != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        user_bits = 224u;
        user_bytes = 28u;
        u_prior = 224u;
    } else {
        // BOBCAT_TRELLIS_CCSDS_RS
        if (K != 7u || p->interleave < 1u || p->interleave > 5u ||
            p->data_bits != 2040u * p->interleave ||
            p->g0 != 0x4fu || p->g1 != 0x6du || p->invert != 2u ||
            (p->termination != BOBCAT_ZERO_TAIL && p->termination != BOBCAT_TRUNCATED) ||
            p->period != 1u || p->puncture != 1ULL || p->list != 32u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        user_bits = 1784u * p->interleave;
        user_bytes = static_cast<size_t>(223u * p->interleave);
        u_prior = 1784u * p->interleave;
    }

    const uint32_t T = (p->termination == BOBCAT_ZERO_TAIL)
        ? (p->data_bits + (K - 1u))
        : p->data_bits;
    const uint32_t coded_bits = count_kept_coded_bits(T, p->period, p->puncture);
    if (coded_bits == 0u || coded_bits > BOBCAT_MAX_OBSERVATIONS) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    size_t req_ws = 0u;
    if (!compute_trellis_arena_bytes(T, S, p->profile == BOBCAT_TRELLIS_CCSDS_RS, &req_ws)) {
        return BOBCAT_ERR_OVERFLOW;
    }

    out->K = K;
    out->S = S;
    out->T = T;
    out->data_steps = p->data_bits;
    out->user_data_bits = user_bits;
    out->user_data_bytes = user_bytes;
    out->u_prior_bits = u_prior;
    out->coded_bits = coded_bits;
    out->coded_bytes = packed_bit_bytes(coded_bits);
    out->req_ws_bytes = req_ws;
    return BOBCAT_OK;
}

struct MlseGeometry {
    uint32_t S;
    uint32_t T;
    uint32_t start_state;
    uint32_t coded_obs;
    size_t data_bytes;
    size_t req_ws_bytes;
};

static bobcat_status_t validate_mlse_params(
    const bobcat_mlse_params_t *p,
    MlseGeometry *out) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_mlse_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->struct_bytes != sizeof(bobcat_mlse_params_t)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if (p->line_code != BOBCAT_FM0 && p->line_code != BOBCAT_MILLER) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->data_bits < 1u || p->data_bits > 2048u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->last_level > 1u || p->last_bit > 1u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->list != 1u && p->list != 2u && p->list != 4u && p->list != 8u && p->list != 16u) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    uint32_t S = 0u;
    uint32_t start_state = 0u;
    if (p->line_code == BOBCAT_FM0) {
        if (p->m != 1u || p->last_bit != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        S = 2u;
        start_state = p->last_level;
    } else {
        if (p->m != 2u && p->m != 4u && p->m != 8u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        S = 4u;
        start_state = (p->last_level << 1u) | p->last_bit;
    }

    size_t req_ws = 0u;
    if (!compute_trellis_arena_bytes(p->data_bits, S, false, &req_ws)) {
        return BOBCAT_ERR_OVERFLOW;
    }

    out->S = S;
    out->T = p->data_bits;
    out->start_state = start_state;
    out->coded_obs = 2u * p->data_bits;
    out->data_bytes = packed_bit_bytes(p->data_bits);
    out->req_ws_bytes = req_ws;
    return BOBCAT_OK;
}

// M17 CRC-16: poly = 0x5935, init = 0xFFFF, MSB-first, no reflect, no final XOR
static uint16_t m17_crc16(const uint8_t *bytes, size_t len) noexcept {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0u; i < len; ++i) {
        crc ^= static_cast<uint16_t>(static_cast<uint16_t>(bytes[i]) << 8u);
        for (uint32_t b = 0u; b < 8u; ++b) {
            if ((crc & 0x8000u) != 0u) {
                crc = static_cast<uint16_t>((crc << 1u) ^ 0x5935u);
            } else {
                crc = static_cast<uint16_t>(crc << 1u);
            }
        }
    }
    return crc;
}

static inline void bit_set_msb(uint8_t *buf, size_t bit_idx, uint32_t bit_val) noexcept {
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(bit_idx & 7u)));
    if ((bit_val & 1u) != 0u) {
        buf[bit_idx >> 3u] |= mask;
    } else {
        buf[bit_idx >> 3u] &= static_cast<uint8_t>(~mask);
    }
}

static constexpr void build_conv_byte_plan(
    uint32_t K, uint32_t g0, uint32_t g1, uint32_t invert, ConvBytePlan *plan) noexcept {
    *plan = ConvBytePlan{};
    uint64_t mat_prev_hi = 0ULL;
    uint64_t mat_cur_hi = 0ULL;
    uint64_t mat_prev_lo = 0ULL;
    uint64_t mat_cur_lo = 0ULL;

    for (uint32_t k = 0u; k < 8u; ++k) {
        for (uint32_t g_idx = 0u; g_idx < 2u; ++g_idx) {
            const uint32_t g = (g_idx == 0u) ? g0 : g1;
            uint32_t row_prev = 0u;
            uint32_t row_cur = 0u;
            for (uint32_t d = 0u; d < K; ++d) {
                if (((g >> d) & 1u) == 0u) {
                    continue;
                }
                if (k >= d) {
                    row_cur |= (1u << (7u - (k - d)));
                } else {
                    row_prev |= (1u << (d - k - 1u));
                }
            }
            if (k < 4u) {
                const uint32_t out_bit = 7u - (2u * k + g_idx);
                const uint32_t shift = 56u - 8u * out_bit;
                mat_prev_hi |= (static_cast<uint64_t>(row_prev) << shift);
                mat_cur_hi |= (static_cast<uint64_t>(row_cur) << shift);
            } else {
                const uint32_t out_bit = 7u - (2u * (k - 4u) + g_idx);
                const uint32_t shift = 56u - 8u * out_bit;
                mat_prev_lo |= (static_cast<uint64_t>(row_prev) << shift);
                mat_cur_lo |= (static_cast<uint64_t>(row_cur) << shift);
            }
        }
    }

    plan->mat_prev_hi = mat_prev_hi;
    plan->mat_cur_hi = mat_cur_hi;
    plan->mat_prev_lo = mat_prev_lo;
    plan->mat_cur_lo = mat_cur_lo;
    plan->inv_byte = static_cast<uint8_t>(
        (((invert & 1u) != 0u) ? 0xAAu : 0x00u) |
        (((invert & 2u) != 0u) ? 0x55u : 0x00u));

    for (uint32_t n = 0u; n < 16u; ++n) {
        const uint8_t lo = static_cast<uint8_t>(n);
        const uint8_t hi = static_cast<uint8_t>(n << 4u);
        plan->nib_prev_hi_lo[n] = kern::ce_gf2_affine_byte(lo, mat_prev_hi);
        plan->nib_prev_hi_hi[n] = kern::ce_gf2_affine_byte(hi, mat_prev_hi);
        plan->nib_cur_hi_lo[n]  = kern::ce_gf2_affine_byte(lo, mat_cur_hi);
        plan->nib_cur_hi_hi[n]  = kern::ce_gf2_affine_byte(hi, mat_cur_hi);
        plan->nib_prev_lo_lo[n] = kern::ce_gf2_affine_byte(lo, mat_prev_lo);
        plan->nib_prev_lo_hi[n] = kern::ce_gf2_affine_byte(hi, mat_prev_lo);
        plan->nib_cur_lo_lo[n]  = kern::ce_gf2_affine_byte(lo, mat_cur_lo);
        plan->nib_cur_lo_hi[n]  = kern::ce_gf2_affine_byte(hi, mat_cur_lo);
    }
}

static constexpr void build_conv_acs_plan(
    uint32_t K, uint32_t g0, uint32_t g1, uint32_t invert, ConvAcsPlan *plan) noexcept {
    *plan = ConvAcsPlan{};
    const uint32_t S = 1u << (K - 1u);
    const uint32_t inv0 = invert & 1u;
    const uint32_t inv1 = (invert >> 1u) & 1u;

    for (uint32_t s = 0u; s < S; ++s) {
        const uint32_t v0 = s;
        const uint32_t v1 = s | S;
        const uint32_t y0_0 = (parity_u32_portable(v0 & g0) ^ inv0) & 1u;
        const uint32_t y0_1 = (parity_u32_portable(v0 & g1) ^ inv1) & 1u;
        const uint32_t br0 = (y0_0 << 1u) | y0_1;

        const uint32_t y1_0 = (parity_u32_portable(v1 & g0) ^ inv0) & 1u;
        const uint32_t y1_1 = (parity_u32_portable(v1 & g1) ^ inv1) & 1u;
        const uint32_t br1 = (y1_0 << 1u) | y1_1;

        plan->br_p0[s] = static_cast<uint8_t>(br0);
        plan->br_p1[s] = static_cast<uint8_t>(br1);
        plan->sel32_p0[s] = static_cast<int32_t>(br0);
        plan->sel32_p1[s] = static_cast<int32_t>(br1);
        plan->sel16_p0[s] = static_cast<uint16_t>(br0);
        plan->sel16_p1[s] = static_cast<uint16_t>(br1);
        plan->shuf16x16_p0[2u * s]      = static_cast<uint8_t>(2u * br0);
        plan->shuf16x16_p0[2u * s + 1u] = static_cast<uint8_t>(2u * br0 + 1u);
        plan->shuf16x16_p1[2u * s]      = static_cast<uint8_t>(2u * br1);
        plan->shuf16x16_p1[2u * s + 1u] = static_cast<uint8_t>(2u * br1 + 1u);
        for (uint32_t k = 0u; k < 4u; ++k) {
            plan->shuf16_p0[4u * s + k] = static_cast<uint8_t>(4u * br0 + k);
            plan->shuf16_p1[4u * s + k] = static_cast<uint8_t>(4u * br1 + k);
        }
    }
}


struct PresetConvPair {
    uint32_t K;
    uint32_t g0;
    uint32_t g1;
    uint32_t invert;
    ConvBytePlan byte_plan;
    ConvAcsPlan acs_plan;
};

struct PresetConvTable {
    PresetConvPair entries[7];
};

static consteval PresetConvTable build_preset_conv_table() noexcept {
    PresetConvTable t{};
    const uint32_t specs[7][4] = {
        { 4u, 0x0fu,  0x0du,  0u },
        { 5u, 0x19u,  0x17u,  0u },
        { 7u, 0x4fu,  0x6du,  2u },
        { 7u, 0x6du,  0x4fu,  1u },
        { 7u, 0x6du,  0x4fu,  0u },
        { 7u, 0x4fu,  0x6du,  0u },
        { 9u, 0x1afu, 0x11du, 0u },
    };
    for (uint32_t i = 0u; i < 7u; ++i) {
        t.entries[i].K = specs[i][0];
        t.entries[i].g0 = specs[i][1];
        t.entries[i].g1 = specs[i][2];
        t.entries[i].invert = specs[i][3];
        build_conv_byte_plan(specs[i][0], specs[i][1], specs[i][2], specs[i][3], &t.entries[i].byte_plan);
        build_conv_acs_plan(specs[i][0], specs[i][1], specs[i][2], specs[i][3], &t.entries[i].acs_plan);
    }
    return t;
}

inline constexpr PresetConvTable kPresetConvPlans = build_preset_conv_table();

static inline void resolve_conv_plans(
    uint32_t K, uint32_t g0, uint32_t g1, uint32_t invert,
    ConvBytePlan *scratch_bp, ConvAcsPlan *scratch_ap,
    const ConvBytePlan **out_bp, const ConvAcsPlan **out_ap) noexcept {
    for (uint32_t i = 0u; i < 7u; ++i) {
        const PresetConvPair &e = kPresetConvPlans.entries[i];
        if (e.K == K && e.g0 == g0 && e.g1 == g1 && e.invert == invert) {
            if (out_bp != nullptr) *out_bp = &e.byte_plan;
            if (out_ap != nullptr) *out_ap = &e.acs_plan;
            return;
        }
    }
    if (out_bp != nullptr) {
        build_conv_byte_plan(K, g0, g1, invert, scratch_bp);
        *out_bp = scratch_bp;
    }
    if (out_ap != nullptr) {
        build_conv_acs_plan(K, g0, g1, invert, scratch_ap);
        *out_ap = scratch_ap;
    }
}

static uint32_t compute_tail_biting_start_state(
    const uint8_t *in_msb, uint32_t data_bits, uint32_t K) noexcept {
    const uint32_t m = K - 1u;
    uint32_t st = 0u;
    for (uint32_t i = data_bits - m; i < data_bits; ++i) {
        st = ((st << 1u) | bit_get_msb(in_msb, i)) & ((1u << m) - 1u);
    }
    return st;
}

// Encodes T chronological bits from `trellis_in_msb` (where tail bits T > data_steps are 0)
// starting from `init_state` into `out_coded_msb` (exact `coded_bytes`, zero low pad).
static void encode_conv_stream(
    const ViterbiKernelTable &vtbl,
    const ConvBytePlan &byte_plan,
    const bobcat_viterbi_wava_params_t &p,
    const ViterbiGeometry &geom,
    uint32_t init_state,
    const uint8_t *trellis_in_msb,
    uint8_t *raw_unpunctured_scratch,
    uint8_t *out_coded_msb) noexcept {
    const uint32_t T = geom.T;
    const size_t full_in_bytes = static_cast<size_t>(T >> 3u);
    const uint32_t rem_in_bits = T & 7u;
    const bool unpunctured = (p.period == 1u && p.puncture == 1ULL);

    uint8_t *unp_dst = (unpunctured && rem_in_bits == 0u) ? out_coded_msb : raw_unpunctured_scratch;
    if (full_in_bytes > 0u) {
        vtbl.conv_encode_bytes(
            trellis_in_msb,
            full_in_bytes,
            static_cast<uint8_t>(init_state),
            &byte_plan,
            unp_dst);
    }

    if (rem_in_bits > 0u) {
        // Recover shift-register state after `full_in_bytes` bytes
        uint32_t state = init_state;
        const size_t start_bit = (full_in_bytes * 8u >= (geom.K - 1u))
            ? (full_in_bytes * 8u - (geom.K - 1u))
            : 0u;
        if (start_bit == 0u) {
            state = init_state;
            for (size_t bi = 0u; bi < full_in_bytes * 8u; ++bi) {
                state = ((state << 1u) | bit_get_msb(trellis_in_msb, bi)) & (geom.S - 1u);
            }
        } else {
            state = 0u;
            for (size_t bi = start_bit; bi < full_in_bytes * 8u; ++bi) {
                state = ((state << 1u) | bit_get_msb(trellis_in_msb, bi)) & (geom.S - 1u);
            }
        }

        const size_t rem_coded_bytes = packed_bit_bytes(2u * T);
        for (size_t z = 2u * full_in_bytes; z < rem_coded_bytes; ++z) {
            unp_dst[z] = 0u;
        }
        const uint32_t inv0 = p.invert & 1u;
        const uint32_t inv1 = (p.invert >> 1u) & 1u;
        for (uint32_t r = 0u; r < rem_in_bits; ++r) {
            const uint32_t t = static_cast<uint32_t>(full_in_bytes * 8u) + r;
            const uint32_t b = bit_get_msb(trellis_in_msb, t);
            const uint32_t v = (state << 1u) | b;
            const uint32_t y0 = (parity_u32_portable(v & p.g0) ^ inv0) & 1u;
            const uint32_t y1 = (parity_u32_portable(v & p.g1) ^ inv1) & 1u;
            bit_set_msb(unp_dst, static_cast<size_t>(2u * t), y0);
            bit_set_msb(unp_dst, static_cast<size_t>(2u * t + 1u), y1);
            state = v & (geom.S - 1u);
        }
        if (unpunctured) {
            __builtin_memcpy(out_coded_msb, unp_dst, geom.coded_bytes);
            return;
        }
    } else if (unpunctured) {
        return;
    }

    // Apply puncture mask across `2 * T` serialized output bits -> `geom.coded_bits` packed MSB-first
    __builtin_memset(out_coded_msb, 0, geom.coded_bytes);
    const uint32_t raw_bits = 2u * T;
    const uint32_t period = p.period;
    const uint64_t pmask = p.puncture;
    uint32_t phase = 0u;
    size_t out_bit_idx = 0u;
    for (uint32_t rb = 0u; rb < raw_bits; ++rb) {
        if (((pmask >> phase) & 1ULL) != 0ULL) {
            if (bit_get_msb(unp_dst, rb) != 0u) {
                out_coded_msb[out_bit_idx >> 3u] |=
                    static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(out_bit_idx & 7u)));
            }
            ++out_bit_idx;
        }
        ++phase;
        if (phase == period) {
            phase = 0u;
        }
    }
}

static void encode_mlse_stream(
    const bobcat_mlse_params_t &p,
    const uint8_t *data_msb,
    uint8_t *out_wire_msb) noexcept {
    const size_t wire_bytes = packed_bit_bytes(static_cast<size_t>(2u * p.data_bits));
    __builtin_memset(out_wire_msb, 0, wire_bytes);
    uint32_t l = p.last_level;
    uint32_t prev_b = p.last_bit;
    for (uint32_t t = 0u; t < p.data_bits; ++t) {
        const uint32_t b = bit_get_msb(data_msb, t);
        uint32_t a = 0u;
        uint32_t d = 0u;
        if (p.line_code == BOBCAT_FM0) {
            a = l ^ 1u;
            d = a ^ (1u - b);
            l = d;
        } else {
            a = l ^ ((1u - prev_b) & (1u - b));
            d = a ^ b;
            l = d;
            prev_b = b;
        }
        bit_set_msb(out_wire_msb, static_cast<size_t>(2u * t), a);
        bit_set_msb(out_wire_msb, static_cast<size_t>(2u * t + 1u), d);
    }
}

static void build_step_bm4(
    const ViterbiKernelTable &vtbl,
    const int16_t *llrs_q8,
    uint32_t total_steps,
    uint32_t period,
    uint64_t puncture,
    int32_t *step_bm4) noexcept {
    if (period == 1u && puncture == 1ULL) {
        vtbl.build_step_bm4_unp(llrs_q8, total_steps, step_bm4);
        return;
    }
    if (false) {
        for (uint32_t t = 0u; t < total_steps; ++t) {
            const int32_t e0 = static_cast<int32_t>(llrs_q8[2u * t]);
            const int32_t e1 = static_cast<int32_t>(llrs_q8[2u * t + 1u]);
            const int32_t c0_0 = (e0 < 0) ? -e0 : 0;
            const int32_t c0_1 = (e0 > 0) ?  e0 : 0;
            const int32_t c1_0 = (e1 < 0) ? -e1 : 0;
            const int32_t c1_1 = (e1 > 0) ?  e1 : 0;
            int32_t *dst = step_bm4 + static_cast<size_t>(t) * 4u;
            dst[0] = c0_0 + c1_0;
            dst[1] = c0_0 + c1_1;
            dst[2] = c0_1 + c1_0;
            dst[3] = c0_1 + c1_1;
        }
        return;
    }

    size_t obs_idx = 0u;
    uint32_t phase = 0u;
    for (uint32_t t = 0u; t < total_steps; ++t) {
        int32_t c0_0 = 0, c0_1 = 0;
        if (((puncture >> phase) & 1ULL) != 0ULL) {
            const int32_t e0 = static_cast<int32_t>(llrs_q8[obs_idx++]);
            c0_0 = (e0 < 0) ? -e0 : 0;
            c0_1 = (e0 > 0) ?  e0 : 0;
        }
        if (++phase == period) {
            phase = 0u;
        }

        int32_t c1_0 = 0, c1_1 = 0;
        if (((puncture >> phase) & 1ULL) != 0ULL) {
            const int32_t e1 = static_cast<int32_t>(llrs_q8[obs_idx++]);
            c1_0 = (e1 < 0) ? -e1 : 0;
            c1_1 = (e1 > 0) ?  e1 : 0;
        }
        if (++phase == period) {
            phase = 0u;
        }

        int32_t *dst = step_bm4 + static_cast<size_t>(t) * 4u;
        dst[0] = c0_0 + c1_0;
        dst[1] = c0_0 + c1_1;
        dst[2] = c0_1 + c1_0;
        dst[3] = c0_1 + c1_1;
    }
}

// Validates `rx` and checks all read/write span overlaps before touching `workspace`.
static bobcat_status_t validate_decode_rx_and_spans(
    const bobcat_context_t *ctx,
    const void *params_ptr,
    size_t params_bytes,
    const bobcat_rx_t *rx,
    size_t expected_obs_count,
    bobcat_rw_t workspace,
    size_t req_ws_bytes,
    bobcat_rw_t out_data,
    size_t req_out_bytes,
    bobcat_result_t *report) noexcept {
    if (rx == nullptr || !is_aligned_ptr(rx, alignof(bobcat_rx_t)) || report == nullptr ||
        !is_aligned_ptr(report, alignof(bobcat_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (out_data.data == nullptr && req_out_bytes > 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_status_t st = validate_policy(rx->policy, false);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx->data.reserved != 0u || rx->reference.reserved != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }
    if (rx->data.data == nullptr || rx->data.count != expected_obs_count ||
        (rx->data.width != 8u && rx->data.width != 16u) ||
        (rx->data.width == 16u && !is_aligned_ptr(rx->data.data, alignof(int16_t)))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    size_t rx_data_bytes = 0u;
    if (!checked_mul_size(rx->data.count, (rx->data.width == 8u) ? 1u : 2u, &rx_data_bytes) ||
        !span_address_valid(rx->data.data, rx_data_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }

    size_t rx_ref_bytes = 0u;
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (rx->reference.data == nullptr ||
            rx->reference.count > BOBCAT_MAX_OBSERVATIONS ||
            (rx->reference.width != 8u && rx->reference.width != 16u) ||
            (rx->reference.width == 16u && !is_aligned_ptr(rx->reference.data, alignof(int16_t)))) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (!checked_mul_size(rx->reference.count, (rx->reference.width == 8u) ? 1u : 2u, &rx_ref_bytes) ||
            !span_address_valid(rx->reference.data, rx_ref_bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
    }

    const SpanRef spans[9] = {
        { ctx, sizeof(*ctx), false },
        { params_ptr, params_bytes, false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, rx_data_bytes, false },
        { rx->reference.data, rx_ref_bytes, false },
        { workspace.data, workspace.bytes, true },
        { out_data.data, out_data.bytes, true },
        { report, sizeof(*report), true },
    };
    st = check_no_writable_overlaps(spans, 9u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (out_data.bytes < req_out_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    return validate_workspace_span(workspace, req_ws_bytes);
}

// Predecessor & forward transition helpers for trellis_kind:
// 0 = Convolutional, 1 = FM0, 2 = Miller
static inline uint32_t trellis_pred_state(
    uint32_t trellis_kind, uint32_t num_states, uint32_t s, uint32_t win) noexcept {
    if (trellis_kind == 0u) {
        const uint32_t p0 = s >> 1u;
        return (win == 0u) ? p0 : (p0 + (num_states >> 1u));
    }
    if (trellis_kind == 1u) {
        return win; // FM0: p0 = 0, p1 = 1 for both s = 0, 1
    }
    static constexpr uint8_t kMillerP0[4] = { 1u, 2u, 0u, 0u };
    static constexpr uint8_t kMillerP1[4] = { 2u, 3u, 3u, 1u };
    return (win == 0u) ? kMillerP0[s & 3u] : kMillerP1[s & 3u];
}

static inline uint32_t trellis_step_input_bit(
    uint32_t trellis_kind, uint32_t prev_s, uint32_t next_s) noexcept {
    if (trellis_kind == 1u) {
        return (prev_s ^ next_s) & 1u; // FM0: transition repeats level on 0, flips on 1
    }
    return next_s & 1u; // Convolutional & Miller: LSB of next state is input bit b
}

static inline void trellis_forward_edge(
    uint32_t trellis_kind,
    uint32_t num_states,
    const ConvAcsPlan *conv_plan,
    uint32_t s,
    uint32_t b,
    uint32_t *out_next_s,
    uint32_t *out_br) noexcept {
    if (trellis_kind == 0u) {
        const uint32_t ns = ((s << 1u) | b) & (num_states - 1u);
        const uint32_t br = (s < (num_states >> 1u)) ? conv_plan->br_p0[ns] : conv_plan->br_p1[ns];
        *out_next_s = ns;
        *out_br = br;
        return;
    }
    if (trellis_kind == 1u) {
        const uint32_t a = (s & 1u) ^ 1u;
        const uint32_t d = a ^ (1u - b);
        *out_next_s = d;
        *out_br = (a << 1u) | d;
        return;
    }
    const uint32_t l = (s >> 1u) & 1u;
    const uint32_t p = s & 1u;
    const uint32_t a = l ^ ((1u - p) & (1u - b));
    const uint32_t d = a ^ b;
    *out_next_s = (d << 1u) | b;
    *out_br = (a << 1u) | d;
}

struct ListFrontierEntry {
    int64_t cost;
    uint32_t split_t;
    uint32_t alt_pred;
    uint32_t parent_ord;
    uint32_t end_state;
    uint8_t is_root;
};

static inline bool frontier_less(const ListFrontierEntry &a, const ListFrontierEntry &b) noexcept {
    if (a.cost != b.cost) {
        return a.cost < b.cost;
    }
    if (a.split_t != b.split_t) {
        return a.split_t > b.split_t; // split time descending (roots have split_t == T)
    }
    if (a.alt_pred != b.alt_pred) {
        return a.alt_pred < b.alt_pred; // predecessor (or terminal state for roots) ascending
    }
    return a.parent_ord < b.parent_ord; // parent ordinal ascending
}

static void frontier_insert(
    ListFrontierEntry *arr,
    uint32_t *inout_len,
    uint32_t cap,
    const ListFrontierEntry &item) noexcept {
    if (cap == 0u) {
        return;
    }
    const uint32_t len = *inout_len;
    if (len == cap && !frontier_less(item, arr[len - 1u])) {
        return;
    }
    uint32_t pos = (len < cap) ? len : (cap - 1u);
    if (len < cap) {
        *inout_len = len + 1u;
    }
    while (pos > 0u && frontier_less(item, arr[pos - 1u])) {
        arr[pos] = arr[pos - 1u];
        --pos;
    }
    arr[pos] = item;
}

// Extracts up to `max_list` (1..32) cheapest distinct state trajectories `traj_states[ord * (T+1) + t]`
// and detects any exact equal-best tie before list truncation (`*out_preprune_tie`).
static uint32_t extract_serial_list_paths(
    uint32_t trellis_kind,
    uint32_t total_steps,
    uint32_t num_states,
    bool zero_tail_end0,
    int64_t total_norm,
    const int32_t *end_metrics,
    const uint8_t *win_out,
    const uint32_t *delta_out,
    uint32_t max_list,
    ListFrontierEntry *frontier_buf, // capacity >= 34
    uint8_t *traj_states,            // max_list * (total_steps + 1)
    int64_t *popped_costs,
    bool *out_preprune_tie) noexcept {
    *out_preprune_tie = false;
    if (max_list == 1u) {
        const uint32_t end_limit = zero_tail_end0 ? 1u : num_states;
        int32_t best_end_m = kInfMetric;
        uint32_t best_end_s = 0u;
        bool end_tie = false;
        for (uint32_t s = 0u; s < end_limit; ++s) {
            const int32_t em = end_metrics[s];
            if (em < best_end_m) {
                best_end_m = em;
                best_end_s = s;
                end_tie = false;
            } else if (em == best_end_m && em < kInfMetric) {
                end_tie = true;
            }
        }
        if (best_end_m >= kInfMetric) {
            return 0u;
        }
        popped_costs[0] = total_norm + static_cast<int64_t>(best_end_m);
        traj_states[total_steps] = static_cast<uint8_t>(best_end_s);
        bool edge_tie = false;
        for (uint32_t t = total_steps; t > 0u; --t) {
            const uint32_t s_next = traj_states[t];
            const size_t idx = static_cast<size_t>(t - 1u) * num_states + s_next;
            const uint8_t wb = win_out[idx];
            if ((wb & 2u) != 0u) {
                edge_tie = true;
            }
            traj_states[t - 1u] = static_cast<uint8_t>(
                trellis_pred_state(trellis_kind, num_states, s_next, wb & 1u));
        }
        *out_preprune_tie = (end_tie || edge_tie);
        return 1u;
    }

    const uint32_t keep_cap = max_list + 1u; // +1 detects pre-pruning ties even when max_list == 1
    uint32_t f_len = 0u;

    const uint32_t end_limit = zero_tail_end0 ? 1u : num_states;
    for (uint32_t s = 0u; s < end_limit; ++s) {
        if (end_metrics[s] >= kInfMetric) {
            continue;
        }
        ListFrontierEntry root{};
        root.cost = total_norm + static_cast<int64_t>(end_metrics[s]);
        root.split_t = total_steps;
        root.alt_pred = s;
        root.parent_ord = s;
        root.end_state = s;
        root.is_root = 1u;
        frontier_insert(frontier_buf, &f_len, keep_cap, root);
    }

    const size_t stride = static_cast<size_t>(total_steps) + 1u;
    uint32_t num_popped = 0u;

    while (num_popped < max_list && f_len > 0u) {
        const ListFrontierEntry cur = frontier_buf[0];
        for (uint32_t i = 1u; i < f_len; ++i) {
            frontier_buf[i - 1u] = frontier_buf[i];
        }
        --f_len;

        const uint32_t ord = num_popped++;
        popped_costs[ord] = cur.cost;
        uint8_t *dst_traj = traj_states + static_cast<size_t>(ord) * stride;

        if (cur.is_root != 0u) {
            dst_traj[total_steps] = static_cast<uint8_t>(cur.end_state);
            for (uint32_t t = cur.split_t; t > 0u; --t) {
                const uint32_t s_next = dst_traj[t];
                const uint32_t w = win_out[static_cast<size_t>(t - 1u) * num_states + s_next] & 1u;
                dst_traj[t - 1u] = static_cast<uint8_t>(
                    trellis_pred_state(trellis_kind, num_states, s_next, w));
            }
        } else {
            const uint8_t *par_traj = traj_states + static_cast<size_t>(cur.parent_ord) * stride;
            __builtin_memcpy(
                dst_traj + cur.split_t + 1u,
                par_traj + cur.split_t + 1u,
                static_cast<size_t>(total_steps - cur.split_t));
            dst_traj[cur.split_t] = static_cast<uint8_t>(cur.alt_pred);
            for (uint32_t t = cur.split_t; t > 0u; --t) {
                const uint32_t s_next = dst_traj[t];
                const uint32_t w = win_out[static_cast<size_t>(t - 1u) * num_states + s_next] & 1u;
                const uint8_t prev_s = static_cast<uint8_t>(
                    trellis_pred_state(trellis_kind, num_states, s_next, w));
                if (prev_s == par_traj[t - 1u]) {
                    __builtin_memcpy(dst_traj, par_traj, t);
                    break;
                }
                dst_traj[t - 1u] = prev_s;
            }
        }

        const uint32_t rem_cap = (max_list - num_popped) + 1u;
        if (f_len > rem_cap) {
            f_len = rem_cap;
        }

        uint32_t t = cur.split_t;
        while (t > 0u) {
            --t;
            const uint32_t s_next = dst_traj[t + 1u];
            const uint32_t d = delta_out[static_cast<size_t>(t) * num_states + s_next];
            if (d == kNoAltDelta) {
                continue;
            }
            const int64_t child_cost = cur.cost + static_cast<int64_t>(d);
            if (f_len == rem_cap && child_cost > frontier_buf[rem_cap - 1u].cost) {
                continue;
            }
            const uint32_t w = win_out[static_cast<size_t>(t) * num_states + s_next] & 1u;
            const uint32_t alt_p = trellis_pred_state(trellis_kind, num_states, s_next, w ^ 1u);
            ListFrontierEntry child{};
            child.cost = child_cost;
            child.split_t = t;
            child.alt_pred = alt_p;
            child.parent_ord = ord;
            child.end_state = 0u;
            child.is_root = 0u;
            frontier_insert(frontier_buf, &f_len, rem_cap, child);
        }
    }

    if (num_popped >= 2u && popped_costs[0] == popped_costs[1]) {
        *out_preprune_tie = true;
    } else if (num_popped == 1u && f_len > 0u && frontier_buf[0].cost == popped_costs[0]) {
        *out_preprune_tie = true;
    }

    return num_popped;
}

static void unpack_trajectory_bits_msb(
    uint32_t trellis_kind,
    const uint8_t *traj,
    uint32_t data_bits,
    uint8_t *out_bits_msb) noexcept {
    const uint32_t full_bytes = data_bits >> 3u;
    if (trellis_kind != 1u) {
        for (uint32_t j = 0u; j < full_bytes; ++j) {
            const uint8_t *p = traj + static_cast<size_t>(j) * 8u + 1u;
            out_bits_msb[j] = static_cast<uint8_t>(
                ((p[0] & 1u) << 7u) | ((p[1] & 1u) << 6u) | ((p[2] & 1u) << 5u) | ((p[3] & 1u) << 4u) |
                ((p[4] & 1u) << 3u) | ((p[5] & 1u) << 2u) | ((p[6] & 1u) << 1u) |  (p[7] & 1u));
        }
    } else {
        for (uint32_t j = 0u; j < full_bytes; ++j) {
            const uint8_t *p = traj + static_cast<size_t>(j) * 8u;
            out_bits_msb[j] = static_cast<uint8_t>(
                (((p[0] ^ p[1]) & 1u) << 7u) | (((p[1] ^ p[2]) & 1u) << 6u) |
                (((p[2] ^ p[3]) & 1u) << 5u) | (((p[3] ^ p[4]) & 1u) << 4u) |
                (((p[4] ^ p[5]) & 1u) << 3u) | (((p[5] ^ p[6]) & 1u) << 2u) |
                (((p[6] ^ p[7]) & 1u) << 1u) |  ((p[7] ^ p[8]) & 1u));
        }
    }
    if ((data_bits & 7u) != 0u) {
        uint8_t tail_b = 0u;
        for (uint32_t t = full_bytes * 8u; t < data_bits; ++t) {
            const uint32_t b = trellis_step_input_bit(trellis_kind, traj[t], traj[t + 1u]);
            tail_b |= static_cast<uint8_t>(b << (7u - (t & 7u)));
        }
        out_bits_msb[full_bytes] = tail_b;
    }
}

struct PrefixGroup {
    uint64_t mask;
    int64_t alpha_q16;
    uint32_t state;
};

// Outward-rounded Q16 analytic omitted_hi over an acyclic trellis excluding `num_excl` (1..64)
// trajectories in `traj_states` (selected by `excl_indices[0..num_excl-1]`).
static int64_t compute_acyclic_omitted_hi_q16(
    uint32_t trellis_kind,
    uint32_t total_steps,
    uint32_t data_steps,
    uint32_t num_states,
    uint32_t start_state,
    bool fixed_end_only,
    uint32_t fixed_end_state,
    const ConvAcsPlan *conv_plan,
    const int32_t *step_bm4,
    int64_t c0_hi_q16,
    const uint8_t *traj_states,
    size_t traj_stride,
    const uint32_t *excl_indices,
    uint32_t num_excl,
    int64_t *beta_buf) noexcept { // size (total_steps + 1) * num_states
    for (uint32_t s = 0u; s < num_states; ++s) {
        const bool ok_end = fixed_end_only ? (s == fixed_end_state) : true;
        beta_buf[static_cast<size_t>(total_steps) * num_states + s] =
            ok_end ? c0_hi_q16 : BOBCAT_LOG_ZERO;
    }

    for (uint32_t t = total_steps; t > 0u; ) {
        --t;
        const bool is_tail = (t >= data_steps);
        const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
        const int64_t *b_nxt = beta_buf + static_cast<size_t>(t + 1u) * num_states;
        int64_t *b_cur = beta_buf + static_cast<size_t>(t) * num_states;

        for (uint32_t s = 0u; s < num_states; ++s) {
            int64_t acc = BOBCAT_LOG_ZERO;
            const uint32_t b_lim = is_tail ? 1u : 2u;
            for (uint32_t b = 0u; b < b_lim; ++b) {
                uint32_t ns = 0u;
                uint32_t br = 0u;
                trellis_forward_edge(trellis_kind, num_states, conv_plan, s, b, &ns, &br);
                const int64_t v_nxt = b_nxt[ns];
                if (v_nxt != BOBCAT_LOG_ZERO) {
                    acc = verify::logadd_hi_q16(
                        acc, v_nxt - int64_t{256} * static_cast<int64_t>(bm[br]));
                }
            }
            b_cur[s] = acc;
        }
    }

    if (num_excl == 0u) {
        return beta_buf[start_state];
    }

    PrefixGroup groups[64];
    PrefixGroup next_groups[64];
    uint32_t num_groups = 1u;
    groups[0].mask = (num_excl == 64u) ? ~uint64_t{0} : ((uint64_t{1} << num_excl) - 1ULL);
    groups[0].alpha_q16 = 0;
    groups[0].state = start_state;

    int64_t omitted_hi = BOBCAT_LOG_ZERO;

    for (uint32_t t = 0u; t < total_steps; ++t) {
        const bool is_tail = (t >= data_steps);
        const uint32_t b_lim = is_tail ? 1u : 2u;
        const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
        const int64_t *b_nxt = beta_buf + static_cast<size_t>(t + 1u) * num_states;
        uint32_t next_cnt = 0u;

        for (uint32_t g = 0u; g < num_groups; ++g) {
            const uint64_t gmask = groups[g].mask;
            const uint32_t s = groups[g].state;
            const int64_t alpha = groups[g].alpha_q16;

            for (uint32_t b = 0u; b < b_lim; ++b) {
                uint32_t ns = 0u;
                uint32_t br = 0u;
                trellis_forward_edge(trellis_kind, num_states, conv_plan, s, b, &ns, &br);
                const int64_t edge_q16 = -int64_t{256} * static_cast<int64_t>(bm[br]);

                uint64_t sub_mask = 0ULL;
                for (uint32_t k = 0u; k < num_excl; ++k) {
                    if (((gmask >> k) & 1ULL) == 0ULL) {
                        continue;
                    }
                    const uint32_t idx = excl_indices[k];
                    if (traj_states[static_cast<size_t>(idx) * traj_stride + t + 1u] == ns) {
                        sub_mask |= (uint64_t{1} << k);
                    }
                }

                if (sub_mask == 0ULL) {
                    const int64_t vn = b_nxt[ns];
                    if (vn != BOBCAT_LOG_ZERO) {
                        omitted_hi = verify::logadd_hi_q16(omitted_hi, alpha + edge_q16 + vn);
                    }
                } else {
                    next_groups[next_cnt].mask = sub_mask;
                    next_groups[next_cnt].alpha_q16 = alpha + edge_q16;
                    next_groups[next_cnt].state = ns;
                    ++next_cnt;
                }
            }
        }

        num_groups = next_cnt;
        for (uint32_t i = 0u; i < num_groups; ++i) {
            groups[i] = next_groups[i];
        }
    }

    return omitted_hi;
}

// Fast exact Q16 logadd_hi helper using the normative ceiling table directly.
static inline int64_t fast_logadd_hi_tbl(
    int64_t a, int64_t b, const uint32_t *ceil_tbl) noexcept {
    if (a == BOBCAT_LOG_ZERO) {
        return b;
    }
    if (b == BOBCAT_LOG_ZERO) {
        return a;
    }
    const int64_t hi = (a >= b) ? a : b;
    const int64_t lo = (a >= b) ? b : a;
    const uint64_t j = static_cast<uint64_t>(hi - lo) >> 8u;
    return hi + static_cast<int64_t>((j <= 8192u) ? ceil_tbl[j] : 1u);
}

// Exact outward-rounded Q16 analytic omitted_hi for 240-bit M17 LSF over the 96-state
// product trellis (w in 0..5 differing input bits from w*, s in 0..15):
// excludes ALL `num_excl` retained trajectories AND requires terminal w_T == 5 (d_min(CRC16 0x5935) == 5).
static int64_t compute_m17_lsf_omitted_hi_q16(
    const ConvAcsPlan &conv_plan,
    const int32_t *step_bm4,
    const uint8_t *w_trellis_in_msb,
    int64_t c0_hi_q16,
    const uint8_t *traj_states,
    size_t traj_stride,
    uint32_t num_excl,
    int64_t *beta96) noexcept { // size 245 * 96
    const uint32_t *ceil_tbl = verify::logadd_ceil_table();
    static constexpr uint32_t kS = 16u;
    static constexpr uint32_t kAugS = 6u * kS; // 96 states

    for (uint32_t as = 0u; as < kAugS; ++as) {
        beta96[244u * kAugS + as] = (as == (5u * kS + 0u)) ? c0_hi_q16 : BOBCAT_LOG_ZERO;
    }

    for (uint32_t t = 244u; t > 0u; ) {
        --t;
        const bool is_tail = (t >= 240u);
        const uint32_t b_lim = is_tail ? 1u : 2u;
        const uint32_t b_star = is_tail ? 0u : bit_get_msb(w_trellis_in_msb, t);
        const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
        const int64_t *b_nxt = beta96 + static_cast<size_t>(t + 1u) * kAugS;
        int64_t *b_cur = beta96 + static_cast<size_t>(t) * kAugS;

        for (uint32_t w = 0u; w < 6u; ++w) {
            for (uint32_t s = 0u; s < kS; ++s) {
                int64_t acc = BOBCAT_LOG_ZERO;
                for (uint32_t b = 0u; b < b_lim; ++b) {
                    uint32_t ns = 0u, br = 0u;
                    trellis_forward_edge(0u, kS, &conv_plan, s, b, &ns, &br);
                    const uint32_t nw = (b == b_star) ? w : ((w < 5u) ? (w + 1u) : 5u);
                    const int64_t vn = b_nxt[nw * kS + ns];
                    if (vn != BOBCAT_LOG_ZERO) {
                        acc = fast_logadd_hi_tbl(acc, vn - int64_t{256} * static_cast<int64_t>(bm[br]), ceil_tbl);
                    }
                }
                b_cur[w * kS + s] = acc;
            }
        }
    }

    // Build augmented trajectory state index (w_t * 16 + s_t) for each retained path k in 0..num_excl-1
    uint8_t aug_w[32];
    for (uint32_t k = 0u; k < num_excl; ++k) {
        aug_w[k] = 0u;
    }

    PrefixGroup groups[32];
    PrefixGroup next_groups[32];
    uint32_t num_groups = 1u;
    groups[0].mask = (uint64_t{1} << num_excl) - 1ULL;
    groups[0].alpha_q16 = 0;
    groups[0].state = 0u; // (w=0, s=0)

    int64_t omitted_hi = BOBCAT_LOG_ZERO;

    for (uint32_t t = 0u; t < 244u; ++t) {
        const bool is_tail = (t >= 240u);
        const uint32_t b_lim = is_tail ? 1u : 2u;
        const uint32_t b_star = is_tail ? 0u : bit_get_msb(w_trellis_in_msb, t);
        const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
        const int64_t *b_nxt = beta96 + static_cast<size_t>(t + 1u) * kAugS;

        uint8_t next_aug_state[32];
        for (uint32_t k = 0u; k < num_excl; ++k) {
            const uint8_t *tr = traj_states + static_cast<size_t>(k) * traj_stride;
            const uint32_t bk = tr[t + 1u] & 1u;
            const uint32_t nw = (bk == b_star) ? aug_w[k] : ((aug_w[k] < 5u) ? (aug_w[k] + 1u) : 5u);
            aug_w[k] = static_cast<uint8_t>(nw);
            next_aug_state[k] = static_cast<uint8_t>(nw * kS + tr[t + 1u]);
        }

        uint32_t next_cnt = 0u;
        for (uint32_t g = 0u; g < num_groups; ++g) {
            const uint64_t gmask = groups[g].mask;
            const uint32_t w = groups[g].state >> 4u;
            const uint32_t s = groups[g].state & 15u;
            const int64_t alpha = groups[g].alpha_q16;

            for (uint32_t b = 0u; b < b_lim; ++b) {
                uint32_t ns = 0u, br = 0u;
                trellis_forward_edge(0u, kS, &conv_plan, s, b, &ns, &br);
                const uint32_t nw = (b == b_star) ? w : ((w < 5u) ? (w + 1u) : 5u);
                const uint32_t nas = nw * kS + ns;
                const int64_t edge_q16 = -int64_t{256} * static_cast<int64_t>(bm[br]);

                uint64_t sub_mask = 0ULL;
                for (uint32_t k = 0u; k < num_excl; ++k) {
                    if (((gmask >> k) & 1ULL) != 0ULL && next_aug_state[k] == nas) {
                        sub_mask |= (uint64_t{1} << k);
                    }
                }

                if (sub_mask == 0ULL) {
                    const int64_t vn = b_nxt[nas];
                    if (vn != BOBCAT_LOG_ZERO) {
                        omitted_hi = fast_logadd_hi_tbl(omitted_hi, alpha + edge_q16 + vn, ceil_tbl);
                    }
                } else {
                    next_groups[next_cnt].mask = sub_mask;
                    next_groups[next_cnt].alpha_q16 = alpha + edge_q16;
                    next_groups[next_cnt].state = nas;
                    ++next_cnt;
                }
            }
        }
        num_groups = next_cnt;
        for (uint32_t i = 0u; i < num_groups; ++i) {
            groups[i] = next_groups[i];
        }
    }

    return omitted_hi;
}

// Outward-rounded Q16 analytic omitted_hi for circular TAIL_BITING (K = 4, 5, 7, 9).
// Sets `*out_is_complete = true` iff T <= 10 (exact exhaustive enumeration).
static int64_t compute_circular_omitted_hi_q16(
    uint32_t K,
    uint32_t T,
    uint32_t S,
    const ConvAcsPlan &conv_plan,
    const int32_t *step_bm4,
    int64_t c0_hi_q16,
    const uint8_t *circ_trajs, // num_circ * (T + 1)
    const uint32_t *circ_order,
    uint32_t num_circ,
    int64_t *beta_buf,         // (T + 1) * S
    bool *out_is_complete) noexcept {
    *out_is_complete = false;
    const size_t stride = static_cast<size_t>(T) + 1u;
    const uint32_t *ceil_tbl = verify::logadd_ceil_table();

    if (T <= 10u) {
        // Exact exhaustive enumeration over all 2^T circular tail-biting codewords
        *out_is_complete = true;
        const uint32_t total_words = 1u << T;
        const uint32_t m_bits = K - 1u;
        int64_t omitted_hi = BOBCAT_LOG_ZERO;

        for (uint32_t msg = 0u; msg < total_words; ++msg) {
            // Chronological bit t in 0..T-1 is ((msg >> (T - 1 - t)) & 1)
            uint32_t s0 = msg & ((1u << m_bits) - 1u); // last K-1 chronological bits!
            uint8_t cur_traj[12];
            cur_traj[0] = static_cast<uint8_t>(s0);
            uint32_t s = s0;
            int64_t dis = 0;
            for (uint32_t t = 0u; t < T; ++t) {
                const uint32_t b = (msg >> (T - 1u - t)) & 1u;
                uint32_t ns = 0u;
                uint32_t br = 0u;
                trellis_forward_edge(0u, S, &conv_plan, s, b, &ns, &br);
                dis += static_cast<int64_t>(step_bm4[4u * t + br]);
                s = ns;
                cur_traj[t + 1u] = static_cast<uint8_t>(s);
            }

            bool in_retained = false;
            for (uint32_t k = 0u; k < num_circ; ++k) {
                const uint8_t *rt = circ_trajs + static_cast<size_t>(circ_order[k]) * stride;
                if (__builtin_memcmp(rt, cur_traj, stride) == 0) {
                    in_retained = true;
                    break;
                }
            }
            if (!in_retained) {
                omitted_hi = fast_logadd_hi_tbl(omitted_hi, c0_hi_q16 - int64_t{256} * dis, ceil_tbl);
            }
        }
        return omitted_hi;
    }

    // T > 10: 3-class covering partition anchored on best circular trajectory w* = circ_order[0]
    const uint8_t *w_traj = circ_trajs + static_cast<size_t>(circ_order[0]) * stride;
    const uint32_t s0_star = w_traj[0];
    const uint32_t m_cut = T >> 1u;
    const uint32_t sm_star = w_traj[m_cut];

    // Class A: s_0 = s_T = s0_star, excluding all retained circular paths with s_0 == s0_star
    uint32_t excl_a[64];
    uint32_t num_excl_a = 0u;
    for (uint32_t k = 0u; k < num_circ; ++k) {
        const uint32_t orig_idx = circ_order[k];
        if (circ_trajs[static_cast<size_t>(orig_idx) * stride] == s0_star) {
            excl_a[num_excl_a++] = orig_idx;
        }
    }
    const int64_t ub_a = compute_acyclic_omitted_hi_q16(
        0u, T, T, S, s0_star, true, s0_star, &conv_plan, step_bm4, c0_hi_q16,
        circ_trajs, stride, excl_a, num_excl_a, beta_buf);

    // Class B: circular paths cut at m_cut (s_m = s_{m+T} = sm_star) with s_0 != s0_star
    int64_t dp_cur[256];
    int64_t dp_nxt[256];
    const uint32_t half = S >> 1u;

    for (uint32_t s = 0u; s < S; ++s) {
        dp_cur[s] = (s == sm_star) ? c0_hi_q16 : BOBCAT_LOG_ZERO;
    }
    for (uint32_t u = 0u; u < T; ++u) {
        const uint32_t t = (m_cut + u < T) ? (m_cut + u) : (m_cut + u - T);
        if (t == 0u) {
            dp_cur[s0_star] = BOBCAT_LOG_ZERO;
        }
        const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
        for (uint32_t s = 0u; s < S; ++s) {
            const uint32_t p0 = s >> 1u;
            const uint32_t p1 = p0 + half;
            const int64_t v0 = dp_cur[p0];
            const int64_t v1 = dp_cur[p1];
            const int64_t c0 = (v0 == BOBCAT_LOG_ZERO)
                ? BOBCAT_LOG_ZERO
                : (v0 - int64_t{256} * static_cast<int64_t>(bm[conv_plan.br_p0[s]]));
            const int64_t c1 = (v1 == BOBCAT_LOG_ZERO)
                ? BOBCAT_LOG_ZERO
                : (v1 - int64_t{256} * static_cast<int64_t>(bm[conv_plan.br_p1[s]]));
            dp_nxt[s] = fast_logadd_hi_tbl(c0, c1, ceil_tbl);
        }
        for (uint32_t s = 0u; s < S; ++s) {
            dp_cur[s] = dp_nxt[s];
        }
    }
    const int64_t ub_b = dp_cur[sm_star];

    // Class C: s_0 != s0_star, s_{m_cut} != sm_star, s_T != s0_star
    for (uint32_t s = 0u; s < S; ++s) {
        dp_cur[s] = (s == s0_star) ? BOBCAT_LOG_ZERO : c0_hi_q16;
    }
    for (uint32_t t = 0u; t < T; ++t) {
        if (t == m_cut) {
            dp_cur[sm_star] = BOBCAT_LOG_ZERO;
        }
        const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
        for (uint32_t s = 0u; s < S; ++s) {
            const uint32_t p0 = s >> 1u;
            const uint32_t p1 = p0 + half;
            const int64_t v0 = dp_cur[p0];
            const int64_t v1 = dp_cur[p1];
            const int64_t c0 = (v0 == BOBCAT_LOG_ZERO)
                ? BOBCAT_LOG_ZERO
                : (v0 - int64_t{256} * static_cast<int64_t>(bm[conv_plan.br_p0[s]]));
            const int64_t c1 = (v1 == BOBCAT_LOG_ZERO)
                ? BOBCAT_LOG_ZERO
                : (v1 - int64_t{256} * static_cast<int64_t>(bm[conv_plan.br_p1[s]]));
            dp_nxt[s] = fast_logadd_hi_tbl(c0, c1, ceil_tbl);
        }
        for (uint32_t s = 0u; s < S; ++s) {
            dp_cur[s] = dp_nxt[s];
        }
    }
    int64_t ub_c = BOBCAT_LOG_ZERO;
    for (uint32_t s = 0u; s < S; ++s) {
        if (s != s0_star && dp_cur[s] != BOBCAT_LOG_ZERO) {
            ub_c = fast_logadd_hi_tbl(ub_c, dp_cur[s], ceil_tbl);
        }
    }

    return fast_logadd_hi_tbl(fast_logadd_hi_tbl(ub_a, ub_b, ceil_tbl), ub_c, ceil_tbl);
}

// Two-stage outward-rounded Q16 analytic omitted_hi for Concatenated CCSDS (d_min >= 33 outer rows).
static int64_t compute_ccsds_omitted_hi_q16(
    uint32_t interleave,
    bool is_zero_tail,
    uint32_t start_state,
    const ConvAcsPlan &conv_plan,
    const int32_t *step_bm4,
    const uint8_t *w_interleaved_msb, // 255 * interleave bytes
    int64_t c0_hi_q16,
    int64_t win_lo_q16,
    int64_t null_plus_rivals_q16,
    int64_t odds_thresh_q16,
    bool np_can_pass,
    ArenaCursor *arena) noexcept {
    const uint32_t *ceil_tbl = verify::logadd_ceil_table();
    static constexpr uint32_t kS = 64u;
    static constexpr int64_t kLambdaQ16 = 2 * int64_t{65536}; // 2.0 bits per differing row
    const uint32_t row_bits = 8u * interleave;

    // Stage 1: Fast 1-pass row-tilted Chernoff upper bound
    int64_t tilted_nz[kS];
    for (uint32_t s = 0u; s < kS; ++s) {
        tilted_nz[s] = BOBCAT_LOG_ZERO;
    }
    uint32_t cur_w_s = start_state;
    int64_t cur_w_acc = 0;

    int64_t same_nz[kS];
    int64_t diff_all[kS];
    int64_t nxt_same[kS];
    int64_t nxt_diff[kS];
    const uint8_t *br0 = conv_plan.br_p0;
    const uint8_t *br1 = conv_plan.br_p1;

    auto add_edge = [](int64_t v, int64_t neg_bm_q16) noexcept -> int64_t {
        return (v == BOBCAT_LOG_ZERO) ? BOBCAT_LOG_ZERO : (v + neg_bm_q16);
    };

    for (uint32_t row = 0u; row < 255u; ++row) {
        int64_t *same_p = same_nz;
        int64_t *diff_p = diff_all;
        int64_t *nxt_same_p = nxt_same;
        int64_t *nxt_diff_p = nxt_diff;
        for (uint32_t s = 0u; s < kS; ++s) {
            same_p[s] = tilted_nz[s];
            diff_p[s] = BOBCAT_LOG_ZERO;
        }
        const uint32_t t_base = row * row_bits;
        for (uint32_t rb = 0u; rb < row_bits; ++rb) {
            const uint32_t t = t_base + rb;
            const uint32_t b_star = bit_get_msb(w_interleaved_msb, t);
            const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
            const int64_t neg_bm[4] = {
                -int64_t{256} * static_cast<int64_t>(bm[0]),
                -int64_t{256} * static_cast<int64_t>(bm[1]),
                -int64_t{256} * static_cast<int64_t>(bm[2]),
                -int64_t{256} * static_cast<int64_t>(bm[3]),
            };

            if (b_star == 0u) {
                for (uint32_t u = 0u; u < 32u; ++u) {
                    const uint32_t ns0 = 2u * u;
                    const uint32_t ns1 = ns0 + 1u;
                    const int64_t du0 = diff_p[u];
                    const int64_t du1 = diff_p[u + 32u];
                    const int64_t su0 = same_p[u];
                    const int64_t su1 = same_p[u + 32u];

                    nxt_diff_p[ns0] = fast_logadd_hi_tbl(
                        add_edge(du0, neg_bm[br0[ns0]]), add_edge(du1, neg_bm[br1[ns0]]), ceil_tbl);
                    nxt_same_p[ns0] = fast_logadd_hi_tbl(
                        add_edge(su0, neg_bm[br0[ns0]]), add_edge(su1, neg_bm[br1[ns0]]), ceil_tbl);

                    nxt_same_p[ns1] = BOBCAT_LOG_ZERO;
                    const int64_t m0 = add_edge(fast_logadd_hi_tbl(du0, su0, ceil_tbl), neg_bm[br0[ns1]]);
                    const int64_t m1 = add_edge(fast_logadd_hi_tbl(du1, su1, ceil_tbl), neg_bm[br1[ns1]]);
                    nxt_diff_p[ns1] = fast_logadd_hi_tbl(m0, m1, ceil_tbl);
                }
            } else {
                for (uint32_t u = 0u; u < 32u; ++u) {
                    const uint32_t ns0 = 2u * u;
                    const uint32_t ns1 = ns0 + 1u;
                    const int64_t du0 = diff_p[u];
                    const int64_t du1 = diff_p[u + 32u];
                    const int64_t su0 = same_p[u];
                    const int64_t su1 = same_p[u + 32u];

                    nxt_same_p[ns0] = BOBCAT_LOG_ZERO;
                    const int64_t m0 = add_edge(fast_logadd_hi_tbl(du0, su0, ceil_tbl), neg_bm[br0[ns0]]);
                    const int64_t m1 = add_edge(fast_logadd_hi_tbl(du1, su1, ceil_tbl), neg_bm[br1[ns0]]);
                    nxt_diff_p[ns0] = fast_logadd_hi_tbl(m0, m1, ceil_tbl);

                    nxt_diff_p[ns1] = fast_logadd_hi_tbl(
                        add_edge(du0, neg_bm[br0[ns1]]), add_edge(du1, neg_bm[br1[ns1]]), ceil_tbl);
                    nxt_same_p[ns1] = fast_logadd_hi_tbl(
                        add_edge(su0, neg_bm[br0[ns1]]), add_edge(su1, neg_bm[br1[ns1]]), ceil_tbl);
                }
            }

            // Branch from the single zero-difference path w*
            {
                const uint32_t ns_alt = ((cur_w_s << 1u) | (b_star ^ 1u)) & 63u;
                const uint32_t br_alt = (cur_w_s < 32u) ? br0[ns_alt] : br1[ns_alt];
                nxt_diff_p[ns_alt] = fast_logadd_hi_tbl(nxt_diff_p[ns_alt], cur_w_acc + neg_bm[br_alt], ceil_tbl);

                const uint32_t ns_w = ((cur_w_s << 1u) | b_star) & 63u;
                const uint32_t br_w = (cur_w_s < 32u) ? br0[ns_w] : br1[ns_w];
                cur_w_acc += neg_bm[br_w];
                cur_w_s = ns_w;
            }

            int64_t *ts = same_p; same_p = nxt_same_p; nxt_same_p = ts;
            int64_t *td = diff_p; diff_p = nxt_diff_p; nxt_diff_p = td;
        }

        for (uint32_t s = 0u; s < kS; ++s) {
            const int64_t tilted_d = (diff_p[s] == BOBCAT_LOG_ZERO)
                ? BOBCAT_LOG_ZERO
                : (diff_p[s] + kLambdaQ16);
            tilted_nz[s] = fast_logadd_hi_tbl(same_p[s], tilted_d, ceil_tbl);
        }
    }

    if (is_zero_tail) {
        const uint32_t t_tail_base = 255u * row_bits;
        for (uint32_t r = 0u; r < 6u; ++r) {
            const int32_t *bm = step_bm4 + static_cast<size_t>(t_tail_base + r) * 4u;
            const int64_t neg_bm[4] = {
                -int64_t{256} * static_cast<int64_t>(bm[0]),
                -int64_t{256} * static_cast<int64_t>(bm[1]),
                -int64_t{256} * static_cast<int64_t>(bm[2]),
                -int64_t{256} * static_cast<int64_t>(bm[3]),
            };
            for (uint32_t u = 0u; u < 32u; ++u) {
                const uint32_t ns0 = 2u * u;
                nxt_same[ns0] = fast_logadd_hi_tbl(
                    add_edge(tilted_nz[u], neg_bm[br0[ns0]]),
                    add_edge(tilted_nz[u + 32u], neg_bm[br1[ns0]]),
                    ceil_tbl);
                nxt_same[ns0 + 1u] = BOBCAT_LOG_ZERO;
            }
            for (uint32_t s = 0u; s < kS; ++s) {
                tilted_nz[s] = nxt_same[s];
            }
        }
    }

    int64_t stage1_end = BOBCAT_LOG_ZERO;
    if (is_zero_tail) {
        stage1_end = tilted_nz[0];
    } else {
        for (uint32_t s = 0u; s < kS; ++s) {
            stage1_end = fast_logadd_hi_tbl(stage1_end, tilted_nz[s], ceil_tbl);
        }
    }
    const int64_t ub_stage1 = (stage1_end == BOBCAT_LOG_ZERO)
        ? BOBCAT_LOG_ZERO
        : (c0_hi_q16 + stage1_end - int64_t{33} * kLambdaQ16);

    // Fast exit if NP cannot pass or Stage 1 already clears Forney odds threshold
    if (!np_can_pass || ub_stage1 == BOBCAT_LOG_ZERO) {
        return ub_stage1;
    }
    const int64_t denom1 = fast_logadd_hi_tbl(null_plus_rivals_q16, ub_stage1, ceil_tbl);
    if ((win_lo_q16 - denom1) >= odds_thresh_q16) {
        return ub_stage1;
    }

    // Stage 2: Exact 34-bucket (w = 0..33 differing rows) DP refinement near waterfall threshold
    const size_t saved_mark = arena->mark();
    int64_t *dp_w = arena->alloc_array<int64_t>(34u * kS);
    int64_t *bs_cur = arena->alloc_array<int64_t>(34u * kS);
    int64_t *bd_cur = arena->alloc_array<int64_t>(34u * kS);
    int64_t *bs_nxt = arena->alloc_array<int64_t>(34u * kS);
    int64_t *bd_nxt = arena->alloc_array<int64_t>(34u * kS);
    if (dp_w == nullptr || bs_cur == nullptr || bd_cur == nullptr ||
        bs_nxt == nullptr || bd_nxt == nullptr) {
        arena->rewind(saved_mark);
        return ub_stage1;
    }

    for (size_t i = 0u; i < 34u * kS; ++i) {
        dp_w[i] = BOBCAT_LOG_ZERO;
    }
    dp_w[start_state] = 0;

    for (uint32_t row = 0u; row < 255u; ++row) {
        for (size_t i = 0u; i < 34u * kS; ++i) {
            bs_cur[i] = dp_w[i];
            bd_cur[i] = BOBCAT_LOG_ZERO;
        }
        const uint32_t t_base = row * row_bits;
        for (uint32_t rb = 0u; rb < row_bits; ++rb) {
            const uint32_t t = t_base + rb;
            const uint32_t b_star = bit_get_msb(w_interleaved_msb, t);
            const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;

            for (size_t i = 0u; i < 34u * kS; ++i) {
                bs_nxt[i] = BOBCAT_LOG_ZERO;
                bd_nxt[i] = BOBCAT_LOG_ZERO;
            }

            for (uint32_t w = 0u; w <= 33u; ++w) {
                const int64_t *s_row = bs_cur + w * kS;
                const int64_t *d_row = bd_cur + w * kS;
                int64_t *ns_row = bs_nxt + w * kS;
                int64_t *nd_row = bd_nxt + w * kS;

                for (uint32_t s = 0u; s < kS; ++s) {
                    const int64_t vd = d_row[s];
                    if (vd != BOBCAT_LOG_ZERO) {
                        for (uint32_t b = 0u; b < 2u; ++b) {
                            uint32_t ns = 0u, br = 0u;
                            trellis_forward_edge(0u, kS, &conv_plan, s, b, &ns, &br);
                            const int64_t cand = vd - int64_t{256} * static_cast<int64_t>(bm[br]);
                            nd_row[ns] = fast_logadd_hi_tbl(nd_row[ns], cand, ceil_tbl);
                        }
                    }
                    const int64_t vs = s_row[s];
                    if (vs != BOBCAT_LOG_ZERO) {
                        for (uint32_t b = 0u; b < 2u; ++b) {
                            uint32_t ns = 0u, br = 0u;
                            trellis_forward_edge(0u, kS, &conv_plan, s, b, &ns, &br);
                            const int64_t cand = vs - int64_t{256} * static_cast<int64_t>(bm[br]);
                            if (b == b_star) {
                                ns_row[ns] = fast_logadd_hi_tbl(ns_row[ns], cand, ceil_tbl);
                            } else {
                                nd_row[ns] = fast_logadd_hi_tbl(nd_row[ns], cand, ceil_tbl);
                            }
                        }
                    }
                }
            }

            int64_t *ts = bs_cur; bs_cur = bs_nxt; bs_nxt = ts;
            int64_t *td = bd_cur; bd_cur = bd_nxt; bd_nxt = td;
        }

        for (size_t i = 0u; i < 34u * kS; ++i) {
            dp_w[i] = bs_cur[i];
        }
        for (uint32_t w = 0u; w <= 33u; ++w) {
            const uint32_t nw = (w < 33u) ? (w + 1u) : 33u;
            int64_t *dst_row = dp_w + nw * kS;
            const int64_t *src_row = bd_cur + w * kS;
            for (uint32_t s = 0u; s < kS; ++s) {
                dst_row[s] = fast_logadd_hi_tbl(dst_row[s], src_row[s], ceil_tbl);
            }
        }
    }

    int64_t bucket33[kS];
    for (uint32_t s = 0u; s < kS; ++s) {
        bucket33[s] = dp_w[33u * kS + s];
    }
    if (is_zero_tail) {
        const uint32_t t_tail_base = 255u * row_bits;
        for (uint32_t r = 0u; r < 6u; ++r) {
            const int32_t *bm = step_bm4 + static_cast<size_t>(t_tail_base + r) * 4u;
            for (uint32_t s = 0u; s < kS; ++s) {
                nxt_same[s] = BOBCAT_LOG_ZERO;
            }
            for (uint32_t s = 0u; s < kS; ++s) {
                if (bucket33[s] != BOBCAT_LOG_ZERO) {
                    uint32_t ns = 0u, br = 0u;
                    trellis_forward_edge(0u, kS, &conv_plan, s, 0u, &ns, &br);
                    const int64_t cand = bucket33[s] - int64_t{256} * static_cast<int64_t>(bm[br]);
                    nxt_same[ns] = fast_logadd_hi_tbl(nxt_same[ns], cand, ceil_tbl);
                }
            }
            for (uint32_t s = 0u; s < kS; ++s) {
                bucket33[s] = nxt_same[s];
            }
        }
    }

    int64_t stage2_end = BOBCAT_LOG_ZERO;
    if (is_zero_tail) {
        stage2_end = bucket33[0];
    } else {
        for (uint32_t s = 0u; s < kS; ++s) {
            stage2_end = fast_logadd_hi_tbl(stage2_end, bucket33[s], ceil_tbl);
        }
    }
    arena->rewind(saved_mark);

    if (stage2_end == BOBCAT_LOG_ZERO) {
        return BOBCAT_LOG_ZERO;
    }
    const int64_t ub_stage2 = c0_hi_q16 + stage2_end;
    return (ub_stage2 < ub_stage1) ? ub_stage2 : ub_stage1;
}

static uint32_t count_changed_wire_bits(
    const int16_t *llrs_q8, const uint8_t *coded_msb, uint32_t coded_bits) noexcept {
    uint32_t diff = 0u;
    const uint32_t full_bytes = coded_bits >> 3u;
    for (uint32_t j = 0u; j < full_bytes; ++j) {
        const int16_t *e = llrs_q8 + static_cast<size_t>(j) * 8u;
        const uint8_t hard8 = static_cast<uint8_t>(
            ((static_cast<uint16_t>(e[0]) >> 15u) << 7u) |
            ((static_cast<uint16_t>(e[1]) >> 15u) << 6u) |
            ((static_cast<uint16_t>(e[2]) >> 15u) << 5u) |
            ((static_cast<uint16_t>(e[3]) >> 15u) << 4u) |
            ((static_cast<uint16_t>(e[4]) >> 15u) << 3u) |
            ((static_cast<uint16_t>(e[5]) >> 15u) << 2u) |
            ((static_cast<uint16_t>(e[6]) >> 15u) << 1u) |
             (static_cast<uint16_t>(e[7]) >> 15u));
        diff += popcount_u64_portable(static_cast<uint64_t>(hard8 ^ coded_msb[j]));
    }
    for (uint32_t i = full_bytes * 8u; i < coded_bits; ++i) {
        const uint32_t hard_b = (llrs_q8[i] < 0) ? 1u : 0u;
        if (hard_b != bit_get_msb(coded_msb, i)) {
            ++diff;
        }
    }
    return diff;
}

static void sort_candidates_canonical(
    uint32_t count,
    const int64_t *dis_q8,
    const uint8_t *coded_flat,
    size_t coded_bytes,
    uint32_t *order) noexcept {
    for (uint32_t i = 0u; i < count; ++i) {
        order[i] = i;
    }
    for (uint32_t i = 1u; i < count; ++i) {
        const uint32_t key = order[i];
        uint32_t pos = i;
        while (pos > 0u) {
            const uint32_t prv = order[pos - 1u];
            if (dis_q8[prv] < dis_q8[key]) {
                break;
            }
            if (dis_q8[prv] == dis_q8[key]) {
                const int cmp = __builtin_memcmp(
                    coded_flat + static_cast<size_t>(prv) * coded_bytes,
                    coded_flat + static_cast<size_t>(key) * coded_bytes,
                    coded_bytes);
                if (cmp < 0 || (cmp == 0 && prv < key)) {
                    break;
                }
            }
            order[pos] = prv;
            --pos;
        }
        order[pos] = key;
    }
}

struct HeaderScratch {
    ConvBytePlan byte_plan;
    ConvAcsPlan acs_plan;
    alignas(64) int32_t metric_a[256];
    alignas(64) int32_t metric_b[256];
    alignas(64) int32_t pass1_end[256];
    ListFrontierEntry frontier[36];
    int64_t popped_costs[64];
    int64_t cand_lo_q16[64];
    int64_t cand_hi_q16[64];
    int64_t cand_dis_q8[64];
    uint32_t cand_failed[64];
    uint32_t cand_res_rank[64];
    uint32_t cand_order[64];
    bobcat_candidate_t cand_list[64];
    alignas(64) uint8_t verify_ws[4608];
};

} // namespace

bobcat_status_t viterbi_wava_workspace_bytes_entry(
    const bobcat_viterbi_wava_params_t *p,
    size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const SpanRef spans[2] = {
        { p, sizeof(*p), false },
        { bytes, sizeof(*bytes), true },
    };
    bobcat_status_t st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    ViterbiGeometry geom{};
    st = validate_viterbi_params(p, 0u, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = geom.req_ws_bytes;
    return BOBCAT_OK;
}

bobcat_status_t viterbi_wava_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_viterbi_wava_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t coded) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const ViterbiKernelTable *vtbl = resolve_viterbi_kernels(ctx->active_isa);
    if (vtbl == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }

    ViterbiGeometry geom{};
    st = validate_viterbi_params(p, 1u, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.data == nullptr || data.bytes != geom.user_data_bytes || coded.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { coded.data, coded.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (coded.bytes < geom.coded_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, geom.req_ws_bytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    const uint8_t *in_bytes = static_cast<const uint8_t *>(data.data);
    if (has_dirty_low_pad(in_bytes, geom.user_data_bits)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    ConvBytePlan *bplan = arena.alloc_array<ConvBytePlan>(1u);
    const size_t trellis_in_bytes = packed_bit_bytes(geom.T);
    const size_t raw_unp_bytes = packed_bit_bytes(2u * geom.T);
    uint8_t *trellis_in = arena.alloc_array<uint8_t>(trellis_in_bytes);
    uint8_t *raw_unp = arena.alloc_array<uint8_t>(raw_unp_bytes);
    uint8_t *staged_coded = arena.alloc_array<uint8_t>(geom.coded_bytes);
    if (bplan == nullptr || trellis_in == nullptr || raw_unp == nullptr || staged_coded == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    __builtin_memset(trellis_in, 0, trellis_in_bytes);
    const ConvBytePlan *active_bplan = nullptr;
    resolve_conv_plans(geom.K, p->g0, p->g1, p->invert, bplan, nullptr, &active_bplan, nullptr);

    if (p->profile == BOBCAT_TRELLIS_RAW) {
        __builtin_memcpy(trellis_in, in_bytes, geom.user_data_bytes);
    } else if (p->profile == BOBCAT_TRELLIS_M17_LSF) {
        __builtin_memcpy(trellis_in, in_bytes, 28u);
        const uint16_t crc = m17_crc16(in_bytes, 28u);
        trellis_in[28] = static_cast<uint8_t>((crc >> 8u) & 0xFFu);
        trellis_in[29] = static_cast<uint8_t>(crc & 0xFFu);
    } else {
        // BOBCAT_TRELLIS_CCSDS_RS: deinterleave 223*I -> I dual RS(255,223) lanes -> reinterleave 255*I
        const uint32_t I = p->interleave;
        uint8_t lane_msg[223];
        uint8_t lane_cw[255];
        for (uint32_t lane = 0u; lane < I; ++lane) {
            for (uint32_t j = 0u; j < 223u; ++j) {
                lane_msg[j] = in_bytes[j * I + lane];
            }
            ccsds_rs255_223_encode_dual(*vtbl, ctx->active_isa, lane_msg, lane_cw);
            for (uint32_t j = 0u; j < 255u; ++j) {
                trellis_in[j * I + lane] = lane_cw[j];
            }
        }
    }

    uint32_t init_state = p->start_state;
    if (p->termination == BOBCAT_TAIL_BITING) {
        init_state = compute_tail_biting_start_state(trellis_in, geom.data_steps, geom.K);
    }

    encode_conv_stream(*vtbl, *active_bplan, *p, geom, init_state, trellis_in, raw_unp, staged_coded);
    commit_bytes_exact(coded, staged_coded, geom.coded_bytes);
    return BOBCAT_OK;
}

bobcat_status_t viterbi_wava_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const ViterbiKernelTable *vtbl = resolve_viterbi_kernels(ctx->active_isa);
    if (vtbl == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }

    ViterbiGeometry geom{};
    st = validate_viterbi_params(p, 2u, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }

    st = validate_decode_rx_and_spans(
        ctx, p, sizeof(*p), rx, geom.coded_bits,
        workspace, geom.req_ws_bytes, data, geom.user_data_bytes, report);
    if (st != BOBCAT_OK) {
        return st;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    HeaderScratch *hs = arena.alloc_array<HeaderScratch>(1u);
    int16_t *llrs_q8 = arena.alloc_array<int16_t>(geom.coded_bits);
    int32_t *step_bm4 = arena.alloc_array<int32_t>(static_cast<size_t>(geom.T) * 4u);
    if (hs == nullptr || llrs_q8 == nullptr || step_bm4 == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const bobcat_verify_policy_t &pol = *rx->policy;
    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, pol.llr_scale_q16, llrs_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    if (rx->reference.count > 0u) {
        const size_t ref_mark = arena.mark();
        int16_t *ref_q8 = arena.alloc_array<int16_t>(rx->reference.count);
        if (ref_q8 == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        st = verify::ingest_llr_span_q8(*core_tbl, rx->reference, pol.llr_scale_q16, ref_q8, &clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
        for (size_t i = 0u; i < rx->reference.count; ++i) {
            if (ref_q8[i] != 0) {
                has_nonzero_ref = true;
                break;
            }
        }
        int64_t ref_hi = 0, ref_dis = 0;
        verify::score_template_q8(*core_tbl, ref_q8, nullptr, rx->reference.count, 0u, &ref_lo, &ref_hi, &ref_dis);
        arena.rewind(ref_mark);
    }

    const ConvBytePlan *active_bplan = nullptr;
    const ConvAcsPlan *active_aplan = nullptr;
    resolve_conv_plans(geom.K, p->g0, p->g1, p->invert, &hs->byte_plan, &hs->acs_plan, &active_bplan, &active_aplan);
    build_step_bm4(*vtbl, llrs_q8, geom.T, p->period, p->puncture, step_bm4);

    const int64_t prior_q16 = static_cast<int64_t>(geom.u_prior_bits) * int64_t{65536};
    int64_t orig_common_lo = 0;
    int64_t orig_common_hi = 0;
    int64_t c0_lo_q16 = -prior_q16;
    int64_t c0_hi_q16 = -prior_q16;
    bool common_ready = false;

    const uint32_t max_cands = (p->termination == BOBCAT_TAIL_BITING) ? 64u : p->list;
    const size_t traj_stride = static_cast<size_t>(geom.T) + 1u;
    const size_t trellis_in_bytes = packed_bit_bytes(geom.T);
    const size_t raw_unp_bytes = packed_bit_bytes(2u * geom.T);

    uint8_t *traj_states = arena.alloc_array<uint8_t>(static_cast<size_t>(max_cands) * traj_stride);
    uint8_t *cand_trellis_in = arena.alloc_array<uint8_t>(static_cast<size_t>(max_cands) * trellis_in_bytes);
    uint8_t *cand_coded = arena.alloc_array<uint8_t>(static_cast<size_t>(max_cands) * geom.coded_bytes);
    uint8_t *raw_unp = arena.alloc_array<uint8_t>(raw_unp_bytes);
    if (traj_states == nullptr || cand_trellis_in == nullptr || cand_coded == nullptr || raw_unp == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    uint32_t num_distinct = 0u;
    uint32_t trials_done = 0u;
    uint32_t iterations_done = 1u;
    bool preprune_tie = false;
    bool circular_ml_certified = false;
    uint8_t cand_closed_tiefree[64]{};
    int64_t pass0_norm = 0;
    uint32_t tb_bm_unit = 1u;

    if (p->termination != BOBCAT_TAIL_BITING) {
        const size_t acs_mark = arena.mark();
        uint8_t *win_out = arena.alloc_array<uint8_t>(static_cast<size_t>(geom.T) * geom.S);
        uint32_t *delta_out = (p->list > 1u)
            ? arena.alloc_array<uint32_t>(static_cast<size_t>(geom.T) * geom.S)
            : nullptr;
        if (win_out == nullptr || (p->list > 1u && delta_out == nullptr)) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }

        const int64_t total_norm = vtbl->conv_acs_forward(
            step_bm4, geom.T, geom.data_steps, geom.S, p->start_state,
            active_aplan, hs->metric_a, hs->metric_b, win_out, delta_out);

        const uint32_t num_popped = extract_serial_list_paths(
            0u, geom.T, geom.S, p->termination == BOBCAT_ZERO_TAIL,
            total_norm, hs->metric_a, win_out, delta_out, p->list,
            hs->frontier, traj_states, hs->popped_costs, &preprune_tie);
        arena.rewind(acs_mark);

        if (num_popped == 0u) {
            return BOBCAT_ERR_UNCORRECTABLE;
        }
        trials_done = num_popped;
        num_distinct = num_popped;

        for (uint32_t c = 0u; c < num_distinct; ++c) {
            const uint8_t *tr = traj_states + static_cast<size_t>(c) * traj_stride;
            uint8_t *tin = cand_trellis_in + static_cast<size_t>(c) * trellis_in_bytes;
            uint8_t *ccw = cand_coded + static_cast<size_t>(c) * geom.coded_bytes;
            __builtin_memset(tin, 0, trellis_in_bytes);
            unpack_trajectory_bits_msb(0u, tr, geom.data_steps, tin);
            encode_conv_stream(*vtbl, (*active_bplan), *p, geom, p->start_state, tin, raw_unp, ccw);

            int64_t dis = 0;
            if (!common_ready) {
                if (pol.model == BOBCAT_MODEL_REFERENCE && pol.tail_mode != BOBCAT_TAIL_ANALYTIC) {
                    verify::score_disagreement_q8(*core_tbl, llrs_q8, ccw, geom.coded_bits, &dis);
                    c0_lo_q16 = -prior_q16;
                    c0_hi_q16 = -prior_q16;
                } else {
                    int64_t lo = 0, hi = 0;
                    verify::score_template_q8(*core_tbl, llrs_q8, ccw, geom.coded_bits, geom.u_prior_bits, &lo, &hi, &dis);
                    orig_common_lo = lo + dis * int64_t{256} + prior_q16;
                    orig_common_hi = hi + dis * int64_t{256} + prior_q16;
                    c0_lo_q16 = (pol.model == BOBCAT_MODEL_REFERENCE) ? -prior_q16 : (orig_common_lo - prior_q16);
                    c0_hi_q16 = (pol.model == BOBCAT_MODEL_REFERENCE) ? -prior_q16 : (orig_common_hi - prior_q16);
                }
                common_ready = true;
            } else {
                verify::score_disagreement_q8(*core_tbl, llrs_q8, ccw, geom.coded_bits, &dis);
            }
            hs->cand_dis_q8[c] = dis;
            hs->cand_lo_q16[c] = c0_lo_q16 - dis * int64_t{256};
            hs->cand_hi_q16[c] = c0_hi_q16 - dis * int64_t{256};

            uint32_t failed = 0u;
            if (p->profile == BOBCAT_TRELLIS_M17_LSF) {
                const uint16_t calc_crc = m17_crc16(tin, 28u);
                const uint16_t rx_crc = static_cast<uint16_t>(
                    (static_cast<uint16_t>(tin[28]) << 8u) | static_cast<uint16_t>(tin[29]));
                if (calc_crc != rx_crc) {
                    failed |= BOBCAT_CHECK_CRC;
                }
            }
            hs->cand_failed[c] = failed;
            hs->cand_res_rank[c] = (geom.coded_bits > geom.u_prior_bits)
                ? (geom.coded_bits - geom.u_prior_bits)
                : 0u;
        }
        if (p->profile == BOBCAT_TRELLIS_M17_LSF) {
            // In M17_LSF, an invalid-CRC path does not create an admissible best-tie
            preprune_tie = false;
        }
    } else {
        // 4-pass tail-biting WAVA
        iterations_done = 4u;
        const size_t wava_mark = arena.mark();
        uint8_t *pass_win = arena.alloc_array<uint8_t>(4u * static_cast<size_t>(geom.T) * geom.S);
        uint8_t *orig_scratch = arena.alloc_array<uint8_t>(2u * static_cast<size_t>(geom.S));
        uint8_t *closed_flags = arena.alloc_array<uint8_t>(4u * static_cast<size_t>(geom.S));
        uint8_t *temp_traj = arena.alloc_array<uint8_t>(traj_stride);
        uint8_t *temp_tin = arena.alloc_array<uint8_t>(trellis_in_bytes);
        uint8_t *temp_ccw = arena.alloc_array<uint8_t>(geom.coded_bytes);
        if (pass_win == nullptr || orig_scratch == nullptr || closed_flags == nullptr ||
            temp_traj == nullptr || temp_tin == nullptr || temp_ccw == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }

        {
            // Only compute/apply GCD factoring when dividing can actually upgrade SIMD lane width
            // (int32 -> u16 at <= 5000, or u16 -> u8 at <= 16); zero div/idiv on normal frames!
            uint32_t max_bm = 0u;
            uint32_t min_nz = ~uint32_t{0};
            const uint32_t n_bm = 4u * geom.T;
            for (uint32_t i = 0u; i < n_bm; ++i) {
                const uint32_t v = static_cast<uint32_t>(step_bm4[i]);
                if (v > max_bm) {
                    max_bm = v;
                }
                if (v != 0u && v < min_nz) {
                    min_nz = v;
                }
            }
            const uint64_t target_cap = (max_bm > 5000u) ? 5000ULL : 16ULL;
            if (max_bm > 16u && min_nz != ~uint32_t{0} &&
                static_cast<uint64_t>(min_nz) * target_cap >= static_cast<uint64_t>(max_bm)) {
                uint32_t unit = min_nz;
                for (uint32_t i = 0u; i < n_bm; ++i) {
                    uint32_t v = static_cast<uint32_t>(step_bm4[i]);
                    while (v != 0u) {
                        const uint32_t rem = unit % v;
                        unit = v;
                        v = rem;
                    }
                    if (static_cast<uint64_t>(unit) * target_cap < static_cast<uint64_t>(max_bm)) {
                        unit = 1u;
                        break;
                    }
                }
                if (unit > 1u) {
                    tb_bm_unit = unit;
                    const uint64_t recip = ((uint64_t{1} << 32u) + unit - 1u) / unit;
                    for (uint32_t i = 0u; i < n_bm; ++i) {
                        step_bm4[i] = static_cast<int32_t>(
                            (static_cast<uint64_t>(static_cast<uint32_t>(step_bm4[i])) * recip) >> 32u);
                    }
                }
            }
        }
        hs->metric_b[0] = 0;
        pass_win[2u * static_cast<size_t>(geom.T) * geom.S] = 0u;
        vtbl->circular_acs_wava4(
            step_bm4, geom.T, geom.S, active_aplan,
            hs->metric_a, hs->metric_b, pass_win, hs->pass1_end);
        const bool wava_has_tie_bits = (hs->metric_b[0] < 0);
        const bool wava_converged_p1 = (hs->metric_b[0] == -1);
        {
            uint32_t p0_cur = 0u;
            for (uint32_t s = 0u; s < geom.S; ++s) {
                if (hs->pass1_end[s] == 0) {
                    p0_cur = s;
                    break;
                }
            }
            const int32_t p0_end_rel = hs->pass1_end[p0_cur];
            int64_t p0_unnorm = 0;
            for (uint32_t t = geom.T; t > 0u; --t) {
                const uint32_t w = pass_win[static_cast<size_t>(t - 1u) * geom.S + p0_cur] & 1u;
                const uint32_t br = (w == 0u) ? active_aplan->br_p0[p0_cur] : active_aplan->br_p1[p0_cur];
                p0_unnorm += static_cast<int64_t>(step_bm4[static_cast<size_t>(t - 1u) * 4u + br]);
                p0_cur = trellis_pred_state(0u, geom.S, p0_cur, w);
            }
            pass0_norm = p0_unnorm - static_cast<int64_t>(p0_end_rel);
        }
        vtbl->wava_closed_origins(pass_win, geom.T, geom.S, orig_scratch, closed_flags);

        // Pass 1 unconstrained minimum check for circular ML certification (§3.4 WAVA)
        bool pass1_min_closed = false;
        int64_t pass1_closed_dis = INT64_MAX;

        const uint32_t active_passes = wava_converged_p1 ? 2u : 4u;
        uint32_t pass1_closed_traces = 0u;
        for (uint32_t pass = 0u; pass < active_passes; ++pass) {
            const uint8_t *pw = pass_win + static_cast<size_t>(pass) * geom.T * geom.S;
            const uint8_t *pclosed = closed_flags + static_cast<size_t>(pass) * geom.S;
            for (uint32_t s_end = 0u; s_end < geom.S; ++s_end) {
                if (pclosed[s_end] == 0u) {
                    continue;
                }
                temp_traj[geom.T] = static_cast<uint8_t>(s_end);
                uint32_t cur_s = s_end;
                uint8_t tie_acc = 0u;
                for (uint32_t t = geom.T; t > 0u; --t) {
                    const uint8_t raw_w = pw[static_cast<size_t>(t - 1u) * geom.S + cur_s];
                    tie_acc |= static_cast<uint8_t>(raw_w & 2u);
                    cur_s = trellis_pred_state(0u, geom.S, cur_s, static_cast<uint32_t>(raw_w & 1u));
                    temp_traj[t - 1u] = static_cast<uint8_t>(cur_s);
                }
                if (cur_s != s_end) {
                    continue;
                }

                ++trials_done;
                if (pass == 1u) {
                    ++pass1_closed_traces;
                }

                // Fast trajectory deduplication before re-encoding & rescoring identical passes!
                bool dup_traj = false;
                for (uint32_t k = 0u; k < num_distinct; ++k) {
                    if (__builtin_memcmp(
                            traj_states + static_cast<size_t>(k) * traj_stride,
                            temp_traj,
                            traj_stride) == 0) {
                        if (pass == 0u && hs->pass1_end[s_end] == 0) {
                            pass1_min_closed = true;
                            if (hs->cand_dis_q8[k] < pass1_closed_dis) {
                                pass1_closed_dis = hs->cand_dis_q8[k];
                            }
                        }
                        if (wava_has_tie_bits && tie_acc == 0u) {
                            cand_closed_tiefree[k] = 1u;
                        }
                        dup_traj = true;
                        break;
                    }
                }
                if (dup_traj) {
                    continue;
                }

                __builtin_memset(temp_tin, 0, trellis_in_bytes);
                unpack_trajectory_bits_msb(0u, temp_traj, geom.data_steps, temp_tin);
                const uint32_t tb_st = compute_tail_biting_start_state(temp_tin, geom.data_steps, geom.K);
                if (tb_st != s_end) {
                    continue;
                }
                encode_conv_stream(*vtbl, (*active_bplan), *p, geom, s_end, temp_tin, raw_unp, temp_ccw);

                int64_t dis = 0;
                if (!common_ready) {
                    if (pol.model == BOBCAT_MODEL_REFERENCE && pol.tail_mode != BOBCAT_TAIL_ANALYTIC) {
                        verify::score_disagreement_q8(*core_tbl, llrs_q8, temp_ccw, geom.coded_bits, &dis);
                        c0_lo_q16 = -prior_q16;
                        c0_hi_q16 = -prior_q16;
                    } else {
                        int64_t lo = 0, hi = 0;
                        verify::score_template_q8(*core_tbl, llrs_q8, temp_ccw, geom.coded_bits, geom.u_prior_bits, &lo, &hi, &dis);
                        orig_common_lo = lo + dis * int64_t{256} + prior_q16;
                        orig_common_hi = hi + dis * int64_t{256} + prior_q16;
                        c0_lo_q16 = (pol.model == BOBCAT_MODEL_REFERENCE) ? -prior_q16 : (orig_common_lo - prior_q16);
                        c0_hi_q16 = (pol.model == BOBCAT_MODEL_REFERENCE) ? -prior_q16 : (orig_common_hi - prior_q16);
                    }
                    common_ready = true;
                } else {
                    verify::score_disagreement_q8(*core_tbl, llrs_q8, temp_ccw, geom.coded_bits, &dis);
                }

                if (pass == 0u && hs->pass1_end[s_end] == 0) {
                    pass1_min_closed = true;
                    if (dis < pass1_closed_dis) {
                        pass1_closed_dis = dis;
                    }
                }

                uint32_t slot = num_distinct;
                if (num_distinct < 64u) {
                    ++num_distinct;
                } else {
                    // Replace worst if strictly better
                    uint32_t worst_idx = 0u;
                    for (uint32_t k = 1u; k < 64u; ++k) {
                        if (hs->cand_dis_q8[k] > hs->cand_dis_q8[worst_idx]) {
                            worst_idx = k;
                        }
                    }
                    if (dis >= hs->cand_dis_q8[worst_idx]) {
                        continue;
                    }
                    slot = worst_idx;
                }

                __builtin_memcpy(traj_states + static_cast<size_t>(slot) * traj_stride, temp_traj, traj_stride);
                __builtin_memcpy(cand_trellis_in + static_cast<size_t>(slot) * trellis_in_bytes, temp_tin, trellis_in_bytes);
                __builtin_memcpy(cand_coded + static_cast<size_t>(slot) * geom.coded_bytes, temp_ccw, geom.coded_bytes);
                hs->cand_dis_q8[slot] = dis;
                hs->cand_lo_q16[slot] = c0_lo_q16 - dis * int64_t{256};
                hs->cand_hi_q16[slot] = c0_hi_q16 - dis * int64_t{256};
                hs->cand_failed[slot] = 0u;
                hs->cand_res_rank[slot] = (geom.coded_bits > geom.u_prior_bits)
                    ? (geom.coded_bits - geom.u_prior_bits)
                    : 0u;
                cand_closed_tiefree[slot] = (wava_has_tie_bits && tie_acc == 0u) ? 1u : 0u;
            }
        }
        if (wava_converged_p1) {
            trials_done += 2u * pass1_closed_traces;
        }
        arena.rewind(wava_mark);

        if (num_distinct == 0u) {
            return BOBCAT_ERR_UNCORRECTABLE;
        }
        if (pass1_min_closed) {
            circular_ml_certified = true;
            for (uint32_t k = 0u; k < num_distinct; ++k) {
                if (hs->cand_dis_q8[k] < pass1_closed_dis) {
                    circular_ml_certified = false;
                    break;
                }
            }
        }
    }

    sort_candidates_canonical(num_distinct, hs->cand_dis_q8, cand_coded, geom.coded_bytes, hs->cand_order);

    uint32_t checked_mask = BOBCAT_CHECK_REENCODE;
    if (p->profile == BOBCAT_TRELLIS_M17_LSF) {
        checked_mask |= BOBCAT_CHECK_CRC;
    }
    uint32_t sync_fail = 0u;
    if ((pol.required_checks & BOBCAT_CHECK_SYNC) != 0u) {
        checked_mask |= BOBCAT_CHECK_SYNC;
        if (!has_nonzero_ref || ref_lo < 0) {
            sync_fail = BOBCAT_CHECK_SYNC;
        }
    }

    for (uint32_t c = 0u; c < num_distinct; ++c) {
        const uint32_t orig = hs->cand_order[c];
        hs->cand_list[c].log_mass_lo = hs->cand_lo_q16[orig];
        hs->cand_list[c].log_mass_hi = hs->cand_hi_q16[orig];
        hs->cand_list[c].index = c;
        hs->cand_list[c].checked = checked_mask;
        hs->cand_list[c].failed = hs->cand_failed[orig] | sync_fail;
        hs->cand_list[c].residual_rank = hs->cand_res_rank[orig];
    }

    if (num_distinct >= 2u &&
        hs->cand_failed[hs->cand_order[0]] == 0u &&
        hs->cand_failed[hs->cand_order[1]] == 0u &&
        hs->cand_dis_q8[hs->cand_order[0]] == hs->cand_dis_q8[hs->cand_order[1]]) {
        preprune_tie = true;
        circular_ml_certified = false;
    }

    // P2-02: WAVA single-survivor-per-state ACS can silently drop an equal-cost closed tail-biting
    // twin sharing the winning end-state (or an unextracted Pass-0 minimum state). Run a single-source
    // SIMD forward ACS lap from top_s_end (recording bit-1 edge ties) to detect same-state twins!
    if (p->termination == BOBCAT_TAIL_BITING && !preprune_tie && num_distinct >= 1u &&
        hs->cand_failed[hs->cand_order[0]] == 0u) {
        const size_t tie_mark = arena.mark();
        uint8_t *single_win = arena.alloc_array<uint8_t>(static_cast<size_t>(geom.T) * geom.S);
        if (single_win != nullptr) {
            const uint32_t top_orig = hs->cand_order[0];
            const int64_t top_dis = hs->cand_dis_q8[top_orig];
            const uint32_t top_s_end = traj_states[static_cast<size_t>(top_orig) * traj_stride + geom.T];

            // Exact arbitrary-pass tie-free closed-trajectory lemma: if top_orig closed on any
            // WAVA pass p (from top_s_end back to top_s_end) with zero c0 == c1 edge ties along
            // its trajectory, then every closed rival trajectory gamma' from top_s_end to
            // top_s_end shares the same pass-p initial state metric E[top_s_end], so forward DP
            // optimality yields M_p^unnorm(t, gamma'(t)) <= E[top_s_end] + cost(gamma'[0..t])
            // while M_p^unnorm(T, top_s_end) = E[top_s_end] + top_dis; any distinct closed twin
            // with cost <= top_dis would force c_other <= c_win at its final re-merge step.
            if (cand_closed_tiefree[top_orig] == 0u) {
                const int64_t norm_top = vtbl->conv_acs_forward(
                    step_bm4, geom.T, geom.data_steps, geom.S, top_s_end,
                    active_aplan, hs->metric_a, hs->metric_b, single_win, nullptr);
                const int64_t closed_top = (hs->metric_a[top_s_end] >= kInfMetric)
                    ? (int64_t{1} << 60)
                    : ((norm_top + static_cast<int64_t>(hs->metric_a[top_s_end])) * static_cast<int64_t>(tb_bm_unit));
                if (closed_top < top_dis) {
                    circular_ml_certified = false;
                } else if (closed_top == top_dis) {
                    uint32_t cur_s = top_s_end;
                    for (uint32_t t = geom.T; t > 0u; --t) {
                        const uint8_t wb = single_win[static_cast<size_t>(t - 1u) * geom.S + cur_s];
                        if ((wb & 2u) != 0u) {
                            preprune_tie = true;
                            circular_ml_certified = false;
                            break;
                        }
                        cur_s = trellis_pred_state(0u, geom.S, cur_s, wb & 1u);
                    }
                }
            }

            // Verify every circular state s_other != top_s_end whose unconstrained Pass-0 lower bound
            // (pass0_norm + pass1_end[s_other]) permits a closed cost <= top_dis.
            if (!preprune_tie) {
                for (uint32_t s_other = 0u; s_other < geom.S; ++s_other) {
                    if (s_other == top_s_end) {
                        continue;
                    }
                    if ((pass0_norm + static_cast<int64_t>(hs->pass1_end[s_other])) * static_cast<int64_t>(tb_bm_unit) > top_dis) {
                        continue;
                    }
                    const int64_t norm_o = vtbl->conv_acs_forward(
                        step_bm4, geom.T, geom.data_steps, geom.S, s_other,
                        active_aplan, hs->metric_a, hs->metric_b, single_win, nullptr);
                    const int64_t closed_o = (hs->metric_a[s_other] >= kInfMetric)
                        ? (int64_t{1} << 60)
                        : ((norm_o + static_cast<int64_t>(hs->metric_a[s_other])) * static_cast<int64_t>(tb_bm_unit));
                    if (closed_o <= top_dis) {
                        preprune_tie = true;
                        circular_ml_certified = false;
                        break;
                    }
                }
            }
        }
        arena.rewind(tie_mark);
    }

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    bool is_complete = false;
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        const size_t tail_mark = arena.mark();
        const size_t beta_states = (p->profile == BOBCAT_TRELLIS_M17_LSF) ? 96u : geom.S;
        int64_t *beta_buf = arena.alloc_array<int64_t>(traj_stride * beta_states);
        if (beta_buf == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        if (p->termination != BOBCAT_TAIL_BITING) {
            uint32_t excl_all[32];
            for (uint32_t k = 0u; k < num_distinct; ++k) {
                excl_all[k] = k;
            }
            omitted_hi = compute_acyclic_omitted_hi_q16(
                0u, geom.T, geom.data_steps, geom.S, p->start_state,
                p->termination == BOBCAT_ZERO_TAIL, 0u,
                active_aplan, step_bm4, orig_common_hi - prior_q16,
                traj_states, traj_stride, excl_all, num_distinct, beta_buf);
            if (p->profile == BOBCAT_TRELLIS_RAW) {
                is_complete = true;
            } else {
                // M17_LSF: run 96-state d_min = 5 CRC-16 refinement only if fast 16-state bound needs tightening
                for (uint32_t c = 0u; c < num_distinct; ++c) {
                    const uint32_t orig = hs->cand_order[c];
                    if (hs->cand_failed[orig] == 0u) {
                        const int64_t null_term = static_cast<int64_t>(pol.log_h0_h1_q16) - ref_lo;
                        const int64_t fast_den = (omitted_hi == BOBCAT_LOG_ZERO)
                            ? null_term
                            : verify::logadd_hi_q16(null_term, omitted_hi);
                        if ((hs->cand_lo_q16[orig] - fast_den) < static_cast<int64_t>(pol.odds_bits) * int64_t{65536}) {
                            const uint8_t *w_tin = cand_trellis_in + static_cast<size_t>(orig) * trellis_in_bytes;
                            const int64_t m17_ub = compute_m17_lsf_omitted_hi_q16(
                                (*active_aplan), step_bm4, w_tin, orig_common_hi - prior_q16,
                                traj_states, traj_stride, num_distinct, beta_buf);
                            if (m17_ub == BOBCAT_LOG_ZERO || (omitted_hi != BOBCAT_LOG_ZERO && m17_ub < omitted_hi)) {
                                omitted_hi = m17_ub;
                            }
                        }
                        break;
                    }
                }
                if (omitted_hi == BOBCAT_LOG_ZERO) {
                    is_complete = true;
                }
            }
        } else {
            if (tb_bm_unit > 1u) {
                for (uint32_t i = 0u; i < 4u * geom.T; ++i) {
                    step_bm4[i] *= static_cast<int32_t>(tb_bm_unit);
                }
            }
            omitted_hi = compute_circular_omitted_hi_q16(
                geom.K, geom.T, geom.S, (*active_aplan), step_bm4,
                orig_common_hi - prior_q16, traj_states, hs->cand_order, num_distinct,
                beta_buf, &is_complete);
        }
        arena.rewind(tail_mark);
    }

    bobcat_evidence_t ev{};
    ev.struct_bytes = static_cast<uint32_t>(sizeof(ev));
    ev.abi_version = BOBCAT_ABI_VERSION;
    ev.flags = (is_complete ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u) |
               (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (preprune_tie ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    ev.reserved = 0u;
    ev.omitted_hi = omitted_hi;
    ev.reference_lo = ref_lo;

    size_t req_vws = 0u;
    st = bobcat_verify_workspace_bytes(num_distinct, &req_vws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        *core_tbl, pol, ev, hs->cand_list, num_distinct, { hs->verify_ws, req_vws }, &vr,
        verify::with_rx_widths(verify::make_viterbi_wava_cell_tag(*p), *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= num_distinct) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    const uint32_t win_orig = hs->cand_order[vr.winner];
    const uint8_t *staged_payload = cand_trellis_in + static_cast<size_t>(win_orig) * trellis_in_bytes;
    const uint8_t *win_coded = cand_coded + static_cast<size_t>(win_orig) * geom.coded_bytes;

    // Report smallest two distinct admissible codeword disagreements in Q8
    int64_t best_m = hs->cand_dis_q8[win_orig];
    int64_t second_m = INT64_MAX;
    for (uint32_t c = 0u; c < num_distinct; ++c) {
        if (c == vr.winner) {
            continue;
        }
        const uint32_t idx = hs->cand_order[c];
        if (hs->cand_failed[idx] == 0u) {
            second_m = hs->cand_dis_q8[idx];
            break;
        }
    }

    const bool is_ml = (p->termination != BOBCAT_TAIL_BITING && p->profile == BOBCAT_TRELLIS_RAW && p->list == 1u) ||
                       (p->termination == BOBCAT_TAIL_BITING && circular_ml_certified);

    bobcat_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = best_m;
    staged_rep.second_metric = second_m;
    staged_rep.kind = is_ml ? BOBCAT_SOFT_ML_CONFIRMED : BOBCAT_SOFT_LIST_CONFIRMED;
    staged_rep.corrected = count_changed_wire_bits(llrs_q8, win_coded, geom.coded_bits);
    staged_rep.iterations = iterations_done;
    staged_rep.trials = trials_done;

    const uint32_t ptag = (p->profile == BOBCAT_TRELLIS_M17_LSF)
        ? kProfileTagViterbiM17
        : kProfileTagViterbiRaw;

    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, staged_payload, geom.user_data_bytes, ptag, 1u, vr)) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    return ticket.commit_soft(data, staged_payload, geom.user_data_bytes, ptag, 1u, staged_rep, report);
}

bobcat_status_t viterbi_wava_decode_ccsds_entry(
    const bobcat_context_t *ctx,
    const bobcat_viterbi_wava_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const ViterbiKernelTable *vtbl = resolve_viterbi_kernels(ctx->active_isa);
    if (vtbl == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }

    ViterbiGeometry geom{};
    st = validate_viterbi_params(p, 3u, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }

    st = validate_decode_rx_and_spans(
        ctx, p, sizeof(*p), rx, geom.coded_bits,
        workspace, geom.req_ws_bytes, data, geom.user_data_bytes, report);
    if (st != BOBCAT_OK) {
        return st;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    HeaderScratch *hs = arena.alloc_array<HeaderScratch>(1u);
    int16_t *llrs_q8 = arena.alloc_array<int16_t>(geom.coded_bits);
    int32_t *step_bm4 = arena.alloc_array<int32_t>(static_cast<size_t>(geom.T) * 4u);
    if (hs == nullptr || llrs_q8 == nullptr || step_bm4 == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const bobcat_verify_policy_t &pol = *rx->policy;
    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, pol.llr_scale_q16, llrs_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    if (rx->reference.count > 0u) {
        const size_t ref_mark = arena.mark();
        int16_t *ref_q8 = arena.alloc_array<int16_t>(rx->reference.count);
        if (ref_q8 == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        st = verify::ingest_llr_span_q8(*core_tbl, rx->reference, pol.llr_scale_q16, ref_q8, &clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
        for (size_t i = 0u; i < rx->reference.count; ++i) {
            if (ref_q8[i] != 0) {
                has_nonzero_ref = true;
                break;
            }
        }
        int64_t ref_hi = 0, ref_dis = 0;
        verify::score_template_q8(*core_tbl, ref_q8, nullptr, rx->reference.count, 0u, &ref_lo, &ref_hi, &ref_dis);
        arena.rewind(ref_mark);
    }

    const ConvBytePlan *active_bplan = nullptr;
    const ConvAcsPlan *active_aplan = nullptr;
    resolve_conv_plans(geom.K, p->g0, p->g1, p->invert, &hs->byte_plan, &hs->acs_plan, &active_bplan, &active_aplan);
    build_step_bm4(*vtbl, llrs_q8, geom.T, p->period, p->puncture, step_bm4);

    const uint32_t I = p->interleave;
    const size_t ilv_bytes = static_cast<size_t>(255u * I);
    const size_t trellis_in_bytes = packed_bit_bytes(geom.T);
    const size_t raw_unp_bytes = packed_bit_bytes(2u * geom.T);

    uint8_t *vit_ilv = arena.alloc_array<uint8_t>(32u * ilv_bytes);
    int32_t *byte_margin = arena.alloc_array<int32_t>(ilv_bytes);
    uint8_t *surv_ilv = arena.alloc_array<uint8_t>(40u * ilv_bytes);
    uint8_t *surv_user = arena.alloc_array<uint8_t>(40u * geom.user_data_bytes);
    uint8_t *surv_coded = arena.alloc_array<uint8_t>(40u * geom.coded_bytes);
    uint8_t *temp_tin = arena.alloc_array<uint8_t>(trellis_in_bytes);
    uint8_t *raw_unp = arena.alloc_array<uint8_t>(raw_unp_bytes);
    if (vit_ilv == nullptr || byte_margin == nullptr || surv_ilv == nullptr ||
        surv_user == nullptr || surv_coded == nullptr || temp_tin == nullptr || raw_unp == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    // Step 1: Run inner K=7 list-32 Viterbi
    uint32_t num_popped = 0u;
    const size_t traj_stride = static_cast<size_t>(geom.T) + 1u;
    {
        const size_t trel_mark = arena.mark();
        uint8_t *win_out = arena.alloc_array<uint8_t>(static_cast<size_t>(geom.T) * 64u);
        uint32_t *delta_out = arena.alloc_array<uint32_t>(static_cast<size_t>(geom.T) * 64u);
        uint8_t *traj_states = arena.alloc_array<uint8_t>(32u * traj_stride);
        int32_t *fwd_probe = arena.alloc_array<int32_t>(traj_stride * 64u);
        if (win_out == nullptr || delta_out == nullptr || traj_states == nullptr || fwd_probe == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        (void)fwd_probe;

        const int64_t total_norm = vtbl->conv_acs_forward(
            step_bm4, geom.T, geom.data_steps, 64u, p->start_state,
            active_aplan, hs->metric_a, hs->metric_b, win_out, delta_out);

        bool unused_tie = false;
        num_popped = extract_serial_list_paths(
            0u, geom.T, 64u, p->termination == BOBCAT_ZERO_TAIL,
            total_norm, hs->metric_a, win_out, delta_out, 32u,
            hs->frontier, traj_states, hs->popped_costs, &unused_tie);

        for (uint32_t k = 0u; k < num_popped; ++k) {
            unpack_trajectory_bits_msb(
                0u,
                traj_states + static_cast<size_t>(k) * traj_stride,
                geom.data_steps,
                vit_ilv + static_cast<size_t>(k) * ilv_bytes);
        }
        arena.rewind(trel_mark);
    }

    if (num_popped == 0u) {
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    // Channel common offsets with outer codebook prior u = 1784 * I
    int64_t zero_lo = 0, zero_hi = 0, zero_dis = 0;
    verify::score_template_q8(*core_tbl, llrs_q8, nullptr, geom.coded_bits, 0u, &zero_lo, &zero_hi, &zero_dis);
    const int64_t orig_common_lo = zero_lo + zero_dis * int64_t{256};
    const int64_t orig_common_hi = zero_hi + zero_dis * int64_t{256};
    const int64_t prior_q16 = static_cast<int64_t>(geom.u_prior_bits) * int64_t{65536};
    const int64_t c0_lo_q16 = (pol.model == BOBCAT_MODEL_REFERENCE) ? -prior_q16 : (orig_common_lo - prior_q16);
    const int64_t c0_hi_q16 = (pol.model == BOBCAT_MODEL_REFERENCE) ? -prior_q16 : (orig_common_hi - prior_q16);

    uint32_t num_surv = 0u;
    uint32_t trials_done = 0u;

    {
        const size_t rs_cache_mark = arena.mark();
        CcsdsLaneGmdState *lane_st = arena.alloc_array<CcsdsLaneGmdState>(I);
        if (lane_st == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        for (uint32_t lane = 0u; lane < I; ++lane) {
            lane_st[lane].inited = 0u;
        }
        bool path0_surv_slot0 = false;

        auto ensure_path0_lane = [&](uint32_t lane) noexcept {
            if (lane_st[lane].inited == 0u) {
                uint8_t lane0_in[255];
                for (uint32_t j = 0u; j < 255u; ++j) {
                    lane0_in[j] = vit_ilv[j * I + lane];
                }
                ccsds_rs_init_path0_lane(*vtbl, lane0_in, &lane_st[lane]);
            }
        };

        auto commit_whole_frame_proposal = [&](
            const uint8_t *const corr_ptrs[5],
            uint32_t total_res_bits,
            bool all_reused_path0) noexcept {
            if (all_reused_path0 && path0_surv_slot0) {
                if (total_res_bits > hs->cand_res_rank[0]) {
                    hs->cand_res_rank[0] = total_res_bits;
                }
                return;
            }

            // Reassemble whole-frame corrected interleave (never splicing across trials!)
            __builtin_memset(temp_tin, 0, trellis_in_bytes);
            for (uint32_t lane = 0u; lane < I; ++lane) {
                const uint8_t *src_lane = corr_ptrs[lane];
                for (uint32_t j = 0u; j < 255u; ++j) {
                    temp_tin[j * I + lane] = src_lane[j];
                }
            }

            // Deduplicate whole-frame proposal before K=7 re-encoding
            for (uint32_t s = 0u; s < num_surv; ++s) {
                if (__builtin_memcmp(surv_ilv + static_cast<size_t>(s) * ilv_bytes, temp_tin, ilv_bytes) == 0) {
                    if (total_res_bits > hs->cand_res_rank[s]) {
                        hs->cand_res_rank[s] = total_res_bits;
                    }
                    return;
                }
            }
            if (num_surv >= 40u) {
                return;
            }

            const uint32_t slot = num_surv++;
            __builtin_memcpy(surv_ilv + static_cast<size_t>(slot) * ilv_bytes, temp_tin, ilv_bytes);

            uint8_t *dst_user = surv_user + static_cast<size_t>(slot) * geom.user_data_bytes;
            for (uint32_t j = 0u; j < 223u; ++j) {
                for (uint32_t lane = 0u; lane < I; ++lane) {
                    dst_user[j * I + lane] = corr_ptrs[lane][j];
                }
            }

            uint8_t *dst_coded = surv_coded + static_cast<size_t>(slot) * geom.coded_bytes;
            encode_conv_stream(*vtbl, (*active_bplan), *p, geom, p->start_state, temp_tin, raw_unp, dst_coded);

            int64_t dis = 0;
            verify::score_disagreement_q8(*core_tbl, llrs_q8, dst_coded, geom.coded_bits, &dis);
            hs->cand_dis_q8[slot] = dis;
            hs->cand_lo_q16[slot] = c0_lo_q16 - dis * int64_t{256};
            hs->cand_hi_q16[slot] = c0_hi_q16 - dis * int64_t{256};
            hs->cand_failed[slot] = 0u;
            hs->cand_res_rank[slot] = total_res_bits;
        };

        // 1a. Path-0 (k = 0) hard dual-basis RS(255, 223) per lane + syndrome/ball cache seed
        {
            ++trials_done;
            const uint8_t *corr_ptrs[5];
            uint32_t total_res_bits = 0u;
            bool ok_all = true;
            for (uint32_t lane = 0u; lane < I; ++lane) {
                ensure_path0_lane(lane);
                if (lane_st[lane].ok0 == 0u) {
                    ok_all = false;
                    break;
                }
                corr_ptrs[lane] = lane_st[lane].corr0_dual;
                total_res_bits += 8u * static_cast<uint32_t>(lane_st[lane].rank0);
            }
            if (ok_all) {
                commit_whole_frame_proposal(corr_ptrs, total_res_bits, false);
                path0_surv_slot0 = (num_surv == 1u);
            }
        }

        // 1b. List members k = 1 .. num_popped - 1 with 8-byte whole-frame ball & sparse Delta-S
        for (uint32_t k = 1u; k < num_popped; ++k) {
            const uint8_t *rx_ilv = vit_ilv + static_cast<size_t>(k) * ilv_bytes;
            ++trials_done;

            bool covered_by_surv = false;
            for (uint32_t s_idx = 0u; s_idx < num_surv; ++s_idx) {
                const uint8_t *sv = surv_ilv + static_cast<size_t>(s_idx) * ilv_bytes;
                uint32_t w_lane[5] = { 0u, 0u, 0u, 0u, 0u };
                size_t pos = 0u;
                for (; pos + 8u <= ilv_bytes; pos += 8u) {
                    uint64_t a64 = 0u;
                    uint64_t b64 = 0u;
                    __builtin_memcpy(&a64, rx_ilv + pos, 8u);
                    __builtin_memcpy(&b64, sv + pos, 8u);
                    if (a64 != b64) {
                        for (size_t b = 0u; b < 8u; ++b) {
                            if (rx_ilv[pos + b] != sv[pos + b]) {
                                const uint32_t lane = (I == 1u) ? 0u : static_cast<uint32_t>((pos + b) % I);
                                ++w_lane[lane];
                            }
                        }
                    }
                }
                for (; pos < ilv_bytes; ++pos) {
                    if (rx_ilv[pos] != sv[pos]) {
                        const uint32_t lane = (I == 1u) ? 0u : static_cast<uint32_t>(pos % I);
                        ++w_lane[lane];
                    }
                }
                bool all_le16 = true;
                for (uint32_t lane = 0u; lane < I; ++lane) {
                    if (w_lane[lane] > 16u) {
                        all_le16 = false;
                        break;
                    }
                }
                if (all_le16) {
                    uint32_t total_res_bits = 0u;
                    for (uint32_t lane = 0u; lane < I; ++lane) {
                        total_res_bits += 8u * (32u - 2u * w_lane[lane]);
                    }
                    if (total_res_bits > hs->cand_res_rank[s_idx]) {
                        hs->cand_res_rank[s_idx] = total_res_bits;
                    }
                    covered_by_surv = true;
                    break;
                }
            }
            if (covered_by_surv) {
                continue;
            }

            const uint8_t *corr_ptrs[5];
            uint32_t total_res_bits = 0u;
            bool ok_all = true;
            bool all_reused_path0 = true;
            for (uint32_t lane = 0u; lane < I; ++lane) {
                ensure_path0_lane(lane);
                uint8_t lane_in[255];
                for (uint32_t j = 0u; j < 255u; ++j) {
                    lane_in[j] = rx_ilv[j * I + lane];
                }
                uint32_t lane_byte_rank = 0u;
                if (!ccsds_rs_decode_list_lane(*vtbl, ctx->active_isa, lane_in, &lane_st[lane], &corr_ptrs[lane], &lane_byte_rank)) {
                    ok_all = false;
                    break;
                }
                if (corr_ptrs[lane] != lane_st[lane].corr0_dual) {
                    all_reused_path0 = false;
                }
                total_res_bits += 8u * lane_byte_rank;
            }
            if (ok_all) {
                commit_whole_frame_proposal(corr_ptrs, total_res_bits, all_reused_path0);
            }
        }

        // 2. Path-0 GMD erasure trials e = 2, 4, 6, 8, 10, 12, 14, 16:
        bool path0_exact_rs = path0_surv_slot0;
        if (path0_exact_rs) {
            for (uint32_t lane = 0u; lane < I; ++lane) {
                if (lane_st[lane].err0_cnt != 0u) {
                    path0_exact_rs = false;
                    break;
                }
            }
        }
        if (path0_exact_rs) {
            trials_done += 8u;
        } else {
            const size_t gmd_mark = arena.mark();
            int32_t *fwd_alpha = arena.alloc_array<int32_t>(traj_stride * 64u);
            if (fwd_alpha == nullptr) {
                return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
            }
            const uint8_t *br0 = (*active_aplan).br_p0;
            const uint8_t *br1 = (*active_aplan).br_p1;

            for (uint32_t s = 0u; s < 64u; ++s) {
                fwd_alpha[s] = (s == p->start_state) ? 0 : kInfMetric;
            }
            // Data steps (is_tail == false): paired predecessor loads over u = 0..31
            for (uint32_t t = 0u; t < geom.data_steps; ++t) {
                const int32_t *cur = fwd_alpha + static_cast<size_t>(t) * 64u;
                int32_t *nxt = fwd_alpha + static_cast<size_t>(t + 1u) * 64u;
                const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
                int32_t smin = kInfMetric;
                for (uint32_t u = 0u; u < 32u; ++u) {
                    const int32_t a0 = cur[u];
                    const int32_t a1 = cur[u + 32u];
                    const uint32_t s0 = 2u * u;
                    const uint32_t s1 = s0 + 1u;

                    const int32_t c00 = (a0 >= kInfMetric) ? kInfMetric : (a0 + bm[br0[s0]]);
                    const int32_t c10 = (a1 >= kInfMetric) ? kInfMetric : (a1 + bm[br1[s0]]);
                    int32_t best0 = (c00 <= c10) ? c00 : c10;
                    if (best0 > kInfMetric) best0 = kInfMetric;
                    nxt[s0] = best0;
                    if (best0 < smin) smin = best0;

                    const int32_t c01 = (a0 >= kInfMetric) ? kInfMetric : (a0 + bm[br0[s1]]);
                    const int32_t c11 = (a1 >= kInfMetric) ? kInfMetric : (a1 + bm[br1[s1]]);
                    int32_t best1 = (c01 <= c11) ? c01 : c11;
                    if (best1 > kInfMetric) best1 = kInfMetric;
                    nxt[s1] = best1;
                    if (best1 < smin) smin = best1;
                }
                if ((((t + 1u) & 7u) == 0u || (t + 1u) == geom.T) && smin > 0 && smin < kInfMetric) {
                    for (uint32_t s = 0u; s < 64u; ++s) {
                        if (nxt[s] < kInfMetric) {
                            nxt[s] -= smin;
                        }
                    }
                }
            }
            // Tail steps (t >= geom.data_steps)
            for (uint32_t t = geom.data_steps; t < geom.T; ++t) {
                const int32_t *cur = fwd_alpha + static_cast<size_t>(t) * 64u;
                int32_t *nxt = fwd_alpha + static_cast<size_t>(t + 1u) * 64u;
                const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
                int32_t smin = kInfMetric;
                for (uint32_t u = 0u; u < 32u; ++u) {
                    const uint32_t s0 = 2u * u;
                    const int32_t c0 = (cur[u] >= kInfMetric) ? kInfMetric : (cur[u] + bm[br0[s0]]);
                    const int32_t c1 = (cur[u + 32u] >= kInfMetric) ? kInfMetric : (cur[u + 32u] + bm[br1[s0]]);
                    int32_t best = (c0 <= c1) ? c0 : c1;
                    if (best > kInfMetric) best = kInfMetric;
                    nxt[s0] = best;
                    nxt[s0 + 1u] = kInfMetric;
                    if (best < smin) smin = best;
                }
                if (smin > 0 && smin < kInfMetric) {
                    for (uint32_t s = 0u; s < 64u; s += 2u) {
                        if (nxt[s] < kInfMetric) {
                            nxt[s] -= smin;
                        }
                    }
                }
            }

            for (size_t bi = 0u; bi < ilv_bytes; ++bi) {
                byte_margin[bi] = kInfMetric;
            }

            int32_t beta_buf_a[64];
            int32_t beta_buf_b[64];
            int32_t *b_cur = beta_buf_a;
            int32_t *b_nxt = beta_buf_b;
            for (uint32_t s = 0u; s < 64u; ++s) {
                b_cur[s] = ((p->termination == BOBCAT_ZERO_TAIL) && (s != 0u)) ? kInfMetric : 0;
            }

            // Tail backward steps
            for (uint32_t t = geom.T; t > geom.data_steps; ) {
                --t;
                const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
                int32_t smin = kInfMetric;
                for (uint32_t u = 0u; u < 32u; ++u) {
                    const uint32_t ns0 = 2u * u;
                    const int32_t bv0 = b_cur[ns0];
                    const int32_t best0 = (bv0 < kInfMetric) ? (bv0 + bm[br0[ns0]]) : kInfMetric;
                    const int32_t best1 = (bv0 < kInfMetric) ? (bv0 + bm[br1[ns0]]) : kInfMetric;
                    b_nxt[u] = best0;
                    b_nxt[u + 32u] = best1;
                    if (best0 < smin) smin = best0;
                    if (best1 < smin) smin = best1;
                }
                if (smin > 0 && smin < kInfMetric) {
                    for (uint32_t s = 0u; s < 64u; ++s) {
                        if (b_nxt[s] < kInfMetric) {
                            b_nxt[s] -= smin;
                        }
                    }
                }
                int32_t *tmp_b = b_cur;
                b_cur = b_nxt;
                b_nxt = tmp_b;
            }

            // Data backward steps: fused single-pass margin + beta update with pointer ping-pong
            for (uint32_t t = geom.data_steps; t > 0u; ) {
                --t;
                const int32_t *bm = step_bm4 + static_cast<size_t>(t) * 4u;
                const int32_t *a_row = fwd_alpha + static_cast<size_t>(t) * 64u;
                int32_t min_b0 = kInfMetric;
                int32_t min_b1 = kInfMetric;
                int32_t smin = kInfMetric;

                for (uint32_t u = 0u; u < 32u; ++u) {
                    const uint32_t ns0 = 2u * u;
                    const uint32_t ns1 = ns0 + 1u;
                    const int32_t au0 = a_row[u];
                    const int32_t au1 = a_row[u + 32u];
                    const int32_t bv0 = b_cur[ns0];
                    const int32_t bv1 = b_cur[ns1];

                    int32_t best0 = kInfMetric;
                    int32_t best1 = kInfMetric;
                    if (bv0 < kInfMetric) {
                        const int32_t e00 = bv0 + bm[br0[ns0]];
                        const int32_t e10 = bv0 + bm[br1[ns0]];
                        best0 = e00;
                        best1 = e10;
                        if (au0 < kInfMetric) {
                            const int32_t c = au0 + e00;
                            if (c < min_b0) min_b0 = c;
                        }
                        if (au1 < kInfMetric) {
                            const int32_t c = au1 + e10;
                            if (c < min_b0) min_b0 = c;
                        }
                    }
                    if (bv1 < kInfMetric) {
                        const int32_t e01 = bv1 + bm[br0[ns1]];
                        const int32_t e11 = bv1 + bm[br1[ns1]];
                        if (e01 < best0) best0 = e01;
                        if (e11 < best1) best1 = e11;
                        if (au0 < kInfMetric) {
                            const int32_t c = au0 + e01;
                            if (c < min_b1) min_b1 = c;
                        }
                        if (au1 < kInfMetric) {
                            const int32_t c = au1 + e11;
                            if (c < min_b1) min_b1 = c;
                        }
                    }
                    b_nxt[u] = best0;
                    b_nxt[u + 32u] = best1;
                    if (best0 < smin) smin = best0;
                    if (best1 < smin) smin = best1;
                }

                const int32_t margin = (min_b0 >= kInfMetric || min_b1 >= kInfMetric)
                    ? kInfMetric
                    : ((min_b0 >= min_b1) ? (min_b0 - min_b1) : (min_b1 - min_b0));
                const size_t byte_idx = static_cast<size_t>(t >> 3u);
                if (margin < byte_margin[byte_idx]) {
                    byte_margin[byte_idx] = margin;
                }

                if (((t & 7u) == 0u || t == 0u) && smin > 0 && smin < kInfMetric) {
                    for (uint32_t s = 0u; s < 64u; ++s) {
                        if (b_nxt[s] < kInfMetric) {
                            b_nxt[s] -= smin;
                        }
                    }
                }
                int32_t *tmp_b = b_cur;
                b_cur = b_nxt;
                b_nxt = tmp_b;
            }
            arena.rewind(gmd_mark);

            // Palomar PALOMAR-2026-12-09-000054 v1: CayleyTopL.avx512_2x16_exact_optimal
            // Palomar PALOMAR-2026-12-11-000011 v1: CornerstoneSort.exists_sort16_60
            // Top-16 partial selection per lane (exact lexicographic (margin, index) tie-breaking)
            uint8_t lane_eras16[5][16];
            for (uint32_t lane = 0u; lane < I; ++lane) {
                int32_t l_margin[255];
                for (uint32_t j = 0u; j < 255u; ++j) {
                    l_margin[j] = byte_margin[j * I + lane];
                }
                uint8_t top16[16];
                for (uint32_t j = 0u; j < 16u; ++j) {
                    top16[j] = static_cast<uint8_t>(j);
                    uint32_t pos = j;
                    while (pos > 0u) {
                        const uint8_t prv = top16[pos - 1u];
                        if (l_margin[prv] <= l_margin[j]) {
                            break;
                        }
                        top16[pos] = prv;
                        --pos;
                    }
                    top16[pos] = static_cast<uint8_t>(j);
                }
                int32_t kth_margin = l_margin[top16[15]];
                for (uint32_t j = 16u; j < 255u; ++j) {
                    const int32_t mj = l_margin[j];
                    if (mj >= kth_margin) {
                        continue; // j > top16[15], so (mj, j) is strictly after top16[15]
                    }
                    uint32_t pos = 15u;
                    while (pos > 0u && l_margin[top16[pos - 1u]] > mj) {
                        top16[pos] = top16[pos - 1u];
                        --pos;
                    }
                    top16[pos] = static_cast<uint8_t>(j);
                    kth_margin = l_margin[top16[15]];
                }
                for (uint32_t e = 0u; e < 16u; ++e) {
                    lane_eras16[lane][e] = top16[e];
                }
            }

            for (uint32_t e = 2u; e <= 16u; e += 2u) {
                ++trials_done;
                const uint8_t *corr_ptrs[5];
                uint32_t total_res_bits = 0u;
                bool ok_all = true;
                bool all_reused_path0 = true;
                for (uint32_t lane = 0u; lane < I; ++lane) {
                    ensure_path0_lane(lane);
                    uint32_t lane_byte_rank = 0u;
                    if (!ccsds_rs_decode_path0_gmd_step(
                            *vtbl, &lane_st[lane], lane_eras16[lane], e, &corr_ptrs[lane], &lane_byte_rank)) {
                        ok_all = false;
                        break;
                    }
                    if (corr_ptrs[lane] != lane_st[lane].corr0_dual) {
                        all_reused_path0 = false;
                    }
                    total_res_bits += 8u * lane_byte_rank;
                }
                if (ok_all) {
                    commit_whole_frame_proposal(corr_ptrs, total_res_bits, all_reused_path0);
                }
            }
        }

        arena.rewind(rs_cache_mark);
    }

    if (num_surv == 0u) {
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    sort_candidates_canonical(num_surv, hs->cand_dis_q8, surv_coded, geom.coded_bytes, hs->cand_order);

    uint32_t checked_mask = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
    uint32_t sync_fail = 0u;
    if ((pol.required_checks & BOBCAT_CHECK_SYNC) != 0u) {
        checked_mask |= BOBCAT_CHECK_SYNC;
        if (!has_nonzero_ref || ref_lo < 0) {
            sync_fail = BOBCAT_CHECK_SYNC;
        }
    }

    for (uint32_t c = 0u; c < num_surv; ++c) {
        const uint32_t orig = hs->cand_order[c];
        hs->cand_list[c].log_mass_lo = hs->cand_lo_q16[orig];
        hs->cand_list[c].log_mass_hi = hs->cand_hi_q16[orig];
        hs->cand_list[c].index = c;
        hs->cand_list[c].checked = checked_mask;
        hs->cand_list[c].failed = sync_fail;
        hs->cand_list[c].residual_rank = hs->cand_res_rank[orig];
    }

    const bool equal_best_tie =
        (num_surv >= 2u) &&
        (hs->cand_dis_q8[hs->cand_order[0]] == hs->cand_dis_q8[hs->cand_order[1]]);

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        const uint32_t win0 = hs->cand_order[0];
        const uint8_t *w_ilv = surv_ilv + static_cast<size_t>(win0) * ilv_bytes;
        int64_t null_plus_rivals = static_cast<int64_t>(pol.log_h0_h1_q16) - ref_lo;
        for (uint32_t c = 1u; c < num_surv; ++c) {
            null_plus_rivals = verify::logadd_hi_q16(null_plus_rivals, hs->cand_list[c].log_mass_hi);
        }
        uint32_t j_looks = 0u;
        uint32_t lv = pol.looks - 1u;
        while (lv != 0u) {
            lv >>= 1u;
            ++j_looks;
        }
        const int64_t np_thresh_q16 = static_cast<int64_t>(pol.fa_bits + j_looks) * int64_t{65536};
        const bool np_can_pass = ((ref_lo + hs->cand_list[0].log_mass_lo) >= np_thresh_q16);
        const int64_t odds_thresh_q16 = static_cast<int64_t>(pol.odds_bits) * int64_t{65536};

        omitted_hi = compute_ccsds_omitted_hi_q16(
            I, p->termination == BOBCAT_ZERO_TAIL, p->start_state,
            (*active_aplan), step_bm4, w_ilv, orig_common_hi - prior_q16,
            hs->cand_list[0].log_mass_lo, null_plus_rivals, odds_thresh_q16,
            np_can_pass, &arena);
    }

    bobcat_evidence_t ev{};
    ev.struct_bytes = static_cast<uint32_t>(sizeof(ev));
    ev.abi_version = BOBCAT_ABI_VERSION;
    ev.flags = (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (equal_best_tie ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    ev.reserved = 0u;
    ev.omitted_hi = omitted_hi;
    ev.reference_lo = ref_lo;

    size_t req_vws = 0u;
    st = bobcat_verify_workspace_bytes(num_surv, &req_vws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        *core_tbl, pol, ev, hs->cand_list, num_surv, { hs->verify_ws, req_vws }, &vr,
        verify::with_rx_widths(verify::make_viterbi_ccsds_cell_tag(*p), *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= num_surv) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    const uint32_t win_orig = hs->cand_order[vr.winner];
    const uint8_t *staged_payload = surv_user + static_cast<size_t>(win_orig) * geom.user_data_bytes;
    const uint8_t *win_coded = surv_coded + static_cast<size_t>(win_orig) * geom.coded_bytes;

    bobcat_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = hs->cand_dis_q8[hs->cand_order[0]];
    staged_rep.second_metric = (num_surv >= 2u) ? hs->cand_dis_q8[hs->cand_order[1]] : INT64_MAX;
    staged_rep.kind = BOBCAT_SOFT_LIST_CONFIRMED;
    staged_rep.corrected = count_changed_wire_bits(llrs_q8, win_coded, geom.coded_bits);
    staged_rep.iterations = 2u;
    staged_rep.trials = trials_done;

    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, staged_payload, geom.user_data_bytes, kProfileTagViterbiCcsds, 1u, vr)) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    return ticket.commit_soft(data, staged_payload, geom.user_data_bytes, kProfileTagViterbiCcsds, 1u, staged_rep, report);
}

bobcat_status_t mlse_workspace_bytes_entry(
    const bobcat_mlse_params_t *p,
    size_t *bytes) noexcept {
    if (bytes == nullptr || !is_aligned_ptr(bytes, alignof(size_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const SpanRef spans[2] = {
        { p, sizeof(*p), false },
        { bytes, sizeof(*bytes), true },
    };
    bobcat_status_t st = check_no_writable_overlaps(spans, 2u);
    if (st != BOBCAT_OK) {
        return st;
    }
    MlseGeometry geom{};
    st = validate_mlse_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }
    *bytes = geom.req_ws_bytes;
    return BOBCAT_OK;
}

bobcat_status_t mlse_decode_entry(
    const bobcat_context_t *ctx,
    const bobcat_mlse_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_result_t *report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    const ViterbiKernelTable *vtbl = resolve_viterbi_kernels(ctx->active_isa);
    if (vtbl == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }

    MlseGeometry geom{};
    st = validate_mlse_params(p, &geom);
    if (st != BOBCAT_OK) {
        return st;
    }

    st = validate_decode_rx_and_spans(
        ctx, p, sizeof(*p), rx, geom.coded_obs,
        workspace, geom.req_ws_bytes, data, geom.data_bytes, report);
    if (st != BOBCAT_OK) {
        return st;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    HeaderScratch *hs = arena.alloc_array<HeaderScratch>(1u);
    int16_t *llrs_q8 = arena.alloc_array<int16_t>(geom.coded_obs);
    int32_t *step_bm4 = arena.alloc_array<int32_t>(static_cast<size_t>(geom.T) * 4u);
    if (hs == nullptr || llrs_q8 == nullptr || step_bm4 == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const bobcat_verify_policy_t &pol = *rx->policy;
    uint32_t clamped = 0u;
    st = verify::ingest_llr_span_q8(*core_tbl, rx->data, pol.llr_scale_q16, llrs_q8, &clamped);
    if (st != BOBCAT_OK) {
        return st;
    }

    int64_t ref_lo = 0;
    bool has_nonzero_ref = false;
    if (rx->reference.count > 0u) {
        const size_t ref_mark = arena.mark();
        int16_t *ref_q8 = arena.alloc_array<int16_t>(rx->reference.count);
        if (ref_q8 == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        st = verify::ingest_llr_span_q8(*core_tbl, rx->reference, pol.llr_scale_q16, ref_q8, &clamped);
        if (st != BOBCAT_OK) {
            return st;
        }
        for (size_t i = 0u; i < rx->reference.count; ++i) {
            if (ref_q8[i] != 0) {
                has_nonzero_ref = true;
                break;
            }
        }
        int64_t ref_hi = 0, ref_dis = 0;
        verify::score_template_q8(*core_tbl, ref_q8, nullptr, rx->reference.count, 0u, &ref_lo, &ref_hi, &ref_dis);
        arena.rewind(ref_mark);
    }

    build_step_bm4(*vtbl, llrs_q8, geom.T, 1u, 1ULL, step_bm4);

    const uint32_t trellis_kind = (p->line_code == BOBCAT_FM0) ? 1u : 2u;
    const size_t traj_stride = static_cast<size_t>(geom.T) + 1u;
    const size_t wire_bytes = packed_bit_bytes(geom.coded_obs);

    uint8_t *traj_states = arena.alloc_array<uint8_t>(static_cast<size_t>(p->list) * traj_stride);
    uint8_t *cand_data = arena.alloc_array<uint8_t>(static_cast<size_t>(p->list) * geom.data_bytes);
    uint8_t *cand_wire = arena.alloc_array<uint8_t>(static_cast<size_t>(p->list) * wire_bytes);
    if (traj_states == nullptr || cand_data == nullptr || cand_wire == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    bool preprune_tie = false;
    uint32_t num_popped = 0u;
    {
        const size_t acs_mark = arena.mark();
        uint8_t *win_out = arena.alloc_array<uint8_t>(static_cast<size_t>(geom.T) * geom.S);
        uint32_t *delta_out = (p->list > 1u)
            ? arena.alloc_array<uint32_t>(static_cast<size_t>(geom.T) * geom.S)
            : nullptr;
        if (win_out == nullptr || (p->list > 1u && delta_out == nullptr)) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }

        const int64_t total_norm = vtbl->line_acs_forward(
            step_bm4, geom.T, p->line_code, geom.start_state,
            hs->metric_a, win_out, delta_out);

        num_popped = extract_serial_list_paths(
            trellis_kind, geom.T, geom.S, false,
            total_norm, hs->metric_a, win_out, delta_out, p->list,
            hs->frontier, traj_states, hs->popped_costs, &preprune_tie);
        arena.rewind(acs_mark);
    }

    if (num_popped == 0u) {
        return BOBCAT_ERR_UNCORRECTABLE;
    }

    const int64_t prior_q16 = static_cast<int64_t>(geom.T) * int64_t{65536};
    int64_t orig_common_lo = 0;
    int64_t orig_common_hi = 0;
    int64_t c0_lo_q16 = -prior_q16;
    int64_t c0_hi_q16 = -prior_q16;
    bool common_ready = false;

    for (uint32_t c = 0u; c < num_popped; ++c) {
        const uint8_t *tr = traj_states + static_cast<size_t>(c) * traj_stride;
        uint8_t *cd = cand_data + static_cast<size_t>(c) * geom.data_bytes;
        uint8_t *cw = cand_wire + static_cast<size_t>(c) * wire_bytes;
        unpack_trajectory_bits_msb(trellis_kind, tr, geom.T, cd);
        encode_mlse_stream(*p, cd, cw);

        int64_t dis = 0;
        if (!common_ready) {
            if (pol.model == BOBCAT_MODEL_REFERENCE && pol.tail_mode != BOBCAT_TAIL_ANALYTIC) {
                verify::score_disagreement_q8(*core_tbl, llrs_q8, cw, geom.coded_obs, &dis);
                c0_lo_q16 = -prior_q16;
                c0_hi_q16 = -prior_q16;
            } else {
                int64_t lo = 0, hi = 0;
                verify::score_template_q8(*core_tbl, llrs_q8, cw, geom.coded_obs, geom.T, &lo, &hi, &dis);
                orig_common_lo = lo + dis * int64_t{256} + prior_q16;
                orig_common_hi = hi + dis * int64_t{256} + prior_q16;
                c0_lo_q16 = (pol.model == BOBCAT_MODEL_REFERENCE) ? -prior_q16 : (orig_common_lo - prior_q16);
                c0_hi_q16 = (pol.model == BOBCAT_MODEL_REFERENCE) ? -prior_q16 : (orig_common_hi - prior_q16);
            }
            common_ready = true;
        } else {
            verify::score_disagreement_q8(*core_tbl, llrs_q8, cw, geom.coded_obs, &dis);
        }
        hs->cand_dis_q8[c] = dis;
        hs->cand_lo_q16[c] = c0_lo_q16 - dis * int64_t{256};
        hs->cand_hi_q16[c] = c0_hi_q16 - dis * int64_t{256};
        hs->cand_failed[c] = 0u;
        hs->cand_res_rank[c] = geom.T; // 2*data_bits half-symbols for data_bits inputs -> data_bits binary checks
    }

    sort_candidates_canonical(num_popped, hs->cand_dis_q8, cand_wire, wire_bytes, hs->cand_order);

    uint32_t checked_mask = BOBCAT_CHECK_REENCODE;
    uint32_t sync_fail = 0u;
    if ((pol.required_checks & BOBCAT_CHECK_SYNC) != 0u) {
        checked_mask |= BOBCAT_CHECK_SYNC;
        if (!has_nonzero_ref || ref_lo < 0) {
            sync_fail = BOBCAT_CHECK_SYNC;
        }
    }

    for (uint32_t c = 0u; c < num_popped; ++c) {
        const uint32_t orig = hs->cand_order[c];
        hs->cand_list[c].log_mass_lo = hs->cand_lo_q16[orig];
        hs->cand_list[c].log_mass_hi = hs->cand_hi_q16[orig];
        hs->cand_list[c].index = c;
        hs->cand_list[c].checked = checked_mask;
        hs->cand_list[c].failed = sync_fail;
        hs->cand_list[c].residual_rank = hs->cand_res_rank[orig];
    }

    if (num_popped >= 2u &&
        hs->cand_dis_q8[hs->cand_order[0]] == hs->cand_dis_q8[hs->cand_order[1]]) {
        preprune_tie = true;
    }

    int64_t omitted_hi = BOBCAT_LOG_ZERO;
    bool is_complete = false;
    if (pol.tail_mode == BOBCAT_TAIL_ANALYTIC) {
        const size_t tail_mark = arena.mark();
        int64_t *beta_buf = arena.alloc_array<int64_t>(traj_stride * geom.S);
        if (beta_buf == nullptr) {
            return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
        }
        uint32_t excl_all[16];
        for (uint32_t k = 0u; k < num_popped; ++k) {
            excl_all[k] = k;
        }
        omitted_hi = compute_acyclic_omitted_hi_q16(
            trellis_kind, geom.T, geom.T, geom.S, geom.start_state,
            false, 0u, nullptr, step_bm4, orig_common_hi - prior_q16,
            traj_states, traj_stride, excl_all, num_popped, beta_buf);
        is_complete = true;
        arena.rewind(tail_mark);
    }

    bobcat_evidence_t ev{};
    ev.struct_bytes = static_cast<uint32_t>(sizeof(ev));
    ev.abi_version = BOBCAT_ABI_VERSION;
    ev.flags = (is_complete ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u) |
               (clamped != 0u ? static_cast<uint32_t>(BOBCAT_V_CLAMPED) : 0u) |
               (preprune_tie ? static_cast<uint32_t>(BOBCAT_V_TIE) : 0u);
    ev.reserved = 0u;
    ev.omitted_hi = omitted_hi;
    ev.reference_lo = ref_lo;

    size_t req_vws = 0u;
    st = bobcat_verify_workspace_bytes(num_popped, &req_vws);
    if (st != BOBCAT_OK) {
        return st;
    }
    bobcat_verify_result_t vr{};
    st = verify::evaluate_candidates(
        *core_tbl, pol, ev, hs->cand_list, num_popped, { hs->verify_ws, req_vws }, &vr,
        verify::with_rx_widths(verify::make_mlse_cell_tag(*p), *rx),
        static_cast<uint32_t>(rx->reference.count));
    if (st != BOBCAT_OK) {
        return st;
    }
    if (vr.accepted != 1u || vr.winner >= num_popped) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    const uint32_t win_orig = hs->cand_order[vr.winner];
    const uint8_t *staged_payload = cand_data + static_cast<size_t>(win_orig) * geom.data_bytes;
    const uint8_t *win_wire = cand_wire + static_cast<size_t>(win_orig) * wire_bytes;

    bobcat_result_t staged_rep{};
    staged_rep.verify = vr;
    staged_rep.best_metric = hs->cand_dis_q8[hs->cand_order[0]];
    staged_rep.second_metric = (num_popped >= 2u) ? hs->cand_dis_q8[hs->cand_order[1]] : INT64_MAX;
    staged_rep.kind = (p->list == 1u) ? BOBCAT_SOFT_ML_CONFIRMED : BOBCAT_SOFT_LIST_CONFIRMED;
    staged_rep.corrected = count_changed_wire_bits(llrs_q8, win_wire, geom.coded_obs);
    staged_rep.iterations = 1u;
    staged_rep.trials = num_popped;

    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, staged_payload, geom.data_bytes, kProfileTagMlse, 1u, vr)) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    return ticket.commit_soft(data, staged_payload, geom.data_bytes, kProfileTagMlse, 1u, staged_rep, report);
}

} // namespace bobcat::viterbi
