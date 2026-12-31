/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared Zero-Float Scalar Primitives for bobcat_vara_hf
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VARA_HF_KERNELS_COMMON_HPP
#define BOBCAT_VARA_HF_KERNELS_COMMON_HPP

#include "core/checked.hpp"
#include <string.h>
#include "core/metrics.hpp"
#include "vara_hf/kernels.hpp"

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

namespace bobcat::vara_hf {

// For h in 0..127: branch output (y0<<1)|y1 of v = 2*h under K=9 (g0=0x1af, g1=0x11d).
alignas(64) static constexpr uint8_t kWavaK9Br0[128] = {
    0,2,3,1,3,1,0,2,1,3,2,0,2,0,1,3,
    2,0,1,3,1,3,2,0,3,1,0,2,0,2,3,1,
    0,2,3,1,3,1,0,2,1,3,2,0,2,0,1,3,
    2,0,1,3,1,3,2,0,3,1,0,2,0,2,3,1,
    2,0,1,3,1,3,2,0,3,1,0,2,0,2,3,1,
    0,2,3,1,3,1,0,2,1,3,2,0,2,0,1,3,
    2,0,1,3,1,3,2,0,3,1,0,2,0,2,3,1,
    0,2,3,1,3,1,0,2,1,3,2,0,2,0,1,3
};

[[maybe_unused]] static inline int16_t qrn_scale_one_scalar(
    int16_t y_raw, int32_t winsor_a, uint32_t variance_q24) noexcept {
    if (variance_q24 == 0u) {
        return 0;
    }
    int32_t yw = static_cast<int32_t>(y_raw);
    if (yw < -winsor_a) {
        yw = -winsor_a;
    } else if (yw > winsor_a) {
        yw = winsor_a;
    }
    if (yw == 0) {
        return 0;
    }
    const bool neg = (yw < 0);
    const uint64_t mag = static_cast<uint64_t>(neg ? -yw : yw);
    const uint64_t den = static_cast<uint64_t>(variance_q24) << 9u;
    uint64_t q = bobcat::rne_div_u64(mag * uint64_t{1549082005}, den);
    if (q > 4096u) {
        q = 4096u;
    }
    return static_cast<int16_t>(neg ? -static_cast<int32_t>(q) : static_cast<int32_t>(q));
}

[[maybe_unused]] static inline void qrn_scale_tones_scalar_impl(
    const int16_t *matched_q12,
    size_t tones,
    int32_t winsor_a,
    uint32_t variance_q24,
    int16_t *out_llrs_q8) noexcept {
    if (variance_q24 == 0u) {
        for (size_t i = 0u; i < tones; ++i) {
            out_llrs_q8[i] = 0;
        }
        return;
    }
    for (size_t i = 0u; i < tones; ++i) {
        out_llrs_q8[i] = qrn_scale_one_scalar(matched_q12[i], winsor_a, variance_q24);
    }
}

[[maybe_unused]] static inline void wava_k9_step_256_scalar_impl(
    const int32_t *prev_metric,
    const uint8_t *prev_origin,
    const int32_t *bm4,
    int32_t *next_metric,
    uint8_t *next_origin,
    uint8_t *pred_state_out) noexcept {
    // Max accumulated metric across 4 passes (256 steps) is 256 * 8192 = 2,097,152 << INT32_MAX.
    for (uint32_t h = 0u; h < 128u; ++h) {
        const uint32_t br = kWavaK9Br0[h];
        const int32_t c_even = bm4[br];
        const int32_t c_comp = bm4[br ^ 3u];
        const int32_t m0 = prev_metric[h];
        const int32_t m1 = prev_metric[h + 128u];
        const uint8_t o0 = prev_origin[h];
        const uint8_t o1 = prev_origin[h + 128u];

        const int32_t e0 = m0 + c_even;
        const int32_t e1 = m1 + c_comp;
        const bool pick1_e = (e1 < e0);
        next_metric[2u * h] = pick1_e ? e1 : e0;
        next_origin[2u * h] = pick1_e ? o1 : o0;
        pred_state_out[2u * h] = static_cast<uint8_t>(pick1_e ? (h + 128u) : h);

        const int32_t d0 = m0 + c_comp;
        const int32_t d1 = m1 + c_even;
        const bool pick1_o = (d1 < d0);
        next_metric[2u * h + 1u] = pick1_o ? d1 : d0;
        next_origin[2u * h + 1u] = pick1_o ? o1 : o0;
        pred_state_out[2u * h + 1u] = static_cast<uint8_t>(pick1_o ? (h + 128u) : h);
    }
}

[[maybe_unused]] static inline void qc_ldpc_row_minsum_scalar_impl(
    int16_t * const *var_ptrs,
    int8_t * const *msg_ptrs,
    uint32_t deg,
    uint32_t Z,
    uint32_t t_start = 0u) noexcept {
#if defined(__clang__)
#pragma clang loop vectorize(disable) unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
    for (uint32_t t = t_start; t < Z; ++t) {
        uint16_t mag0 = 0u, mag1 = 0u, mag2 = 0u, mag3 = 0u, mag4 = 0u;
        uint32_t neg_mask = 0u;
        uint16_t min1 = 32767u;
        uint16_t min2 = 32767u;
        uint32_t sign_xor = 0u;

#if defined(__clang__)
#pragma clang loop vectorize(disable) unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
        for (uint32_t e = 0u; e < deg; ++e) {
            int32_t ext = static_cast<int32_t>(var_ptrs[e][t]) - static_cast<int32_t>(msg_ptrs[e][t]);
            if (ext < -127) {
                ext = -127;
            } else if (ext > 127) {
                ext = 127;
            }
            const uint32_t is_neg = (ext < 0) ? 1u : 0u;
            neg_mask |= (is_neg << e);
            sign_xor ^= is_neg;
            const uint16_t m = static_cast<uint16_t>(ext < 0 ? -ext : ext);
            if (e == 0u) mag0 = m;
            else if (e == 1u) mag1 = m;
            else if (e == 2u) mag2 = m;
            else if (e == 3u) mag3 = m;
            else mag4 = m;
            if (m <= min1) {
                min2 = min1;
                min1 = m;
            } else if (m < min2) {
                min2 = m;
            }
        }

#if defined(__clang__)
#pragma clang loop vectorize(disable) unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
        for (uint32_t e = 0u; e < deg; ++e) {
            const uint16_t me = (e == 0u) ? mag0 : ((e == 1u) ? mag1 : ((e == 2u) ? mag2 : ((e == 3u) ? mag3 : mag4)));
            const uint16_t m_other = (me == min1) ? min2 : min1;
            const int16_t scaled = static_cast<int16_t>((m_other * 7u) >> 3u);
            const uint32_t out_neg = sign_xor ^ ((neg_mask >> e) & 1u);
            const int16_t new_msg = out_neg ? static_cast<int16_t>(-scaled) : scaled;
            const int16_t prev_msg = static_cast<int16_t>(msg_ptrs[e][t]);
            msg_ptrs[e][t] = static_cast<int8_t>(new_msg);
            var_ptrs[e][t] = static_cast<int16_t>(var_ptrs[e][t] - prev_msg + new_msg);
        }
    }
}

[[maybe_unused]] static inline int64_t dot_codeword_llr_q8_scalar_impl(
    const uint8_t *codeword_msb,
    const int32_t *llr_sums_q8,
    size_t bit_count) noexcept {
    int64_t acc = 0;
    const size_t full_bytes = bit_count >> 3u;
    for (size_t bi = 0u; bi < full_bytes; ++bi) {
        const uint8_t byte = codeword_msb[bi];
        const int32_t *p = llr_sums_q8 + (bi << 3u);
        for (uint32_t b = 0u; b < 8u; ++b) {
            const int32_t v = p[b];
            acc += (((byte >> (7u - b)) & 1u) != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
        }
    }
    for (size_t i = (full_bytes << 3u); i < bit_count; ++i) {
        const uint32_t bit = (static_cast<uint32_t>(codeword_msb[i >> 3u]) >> (7u - static_cast<uint32_t>(i & 7u))) & 1u;
        const int32_t v = llr_sums_q8[i];
        acc += (bit != 0u) ? -static_cast<int64_t>(v) : static_cast<int64_t>(v);
    }
    return acc;
}


[[maybe_unused]] static inline void wava_k9_pass_64_scalar_impl(
    int32_t *m_buf0, int32_t *m_buf1, uint8_t *o_buf0, uint8_t *o_buf1,
    const int32_t (*bm4_64)[4], uint8_t (*pred_64)[256]) noexcept {
    int32_t *cm = m_buf0;
    int32_t *nm = m_buf1;
    uint8_t *co = o_buf0;
    uint8_t *no = o_buf1;
    for (uint32_t t = 0u; t < 64u; ++t) {
        wava_k9_step_256_scalar_impl(cm, co, bm4_64[t], nm, no, pred_64[t]);
        int32_t *tm = cm; cm = nm; nm = tm;
        uint8_t *to = co; co = no; no = to;
    }
}

} // namespace bobcat::vara_hf

#endif // BOBCAT_VARA_HF_KERNELS_COMMON_HPP
