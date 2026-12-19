/*
 * Bobcat (BOBCAT_1.0) — Shared scalar tail & dyadic helpers for verify kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VERIFY_KERNELS_COMMON_HPP
#define BOBCAT_VERIFY_KERNELS_COMMON_HPP

#include "bobcat/bobcat.h"
#include "core/bitspan.hpp"
#include "core/metrics.hpp"

namespace bobcat::verify_kern {

static constexpr uint64_t kInvLn2Q30 = 1549082005ULL;

[[maybe_unused]] static inline bool is_pow2_u32(uint32_t v, uint32_t *out_log2) noexcept {
    if (v == 0u || (v & (v - 1u)) != 0u) {
        return false;
    }
    uint32_t k = 0u;
    uint32_t t = v;
    while ((t & 1u) == 0u) {
        t >>= 1u;
        ++k;
    }
    *out_log2 = k;
    return true;
}

[[maybe_unused]] static inline void scalar_normalize_range(
    const void *src,
    size_t start,
    size_t count,
    uint32_t op_mode,
    uint32_t param_u32,
    void *dst,
    uint32_t *inout_clamped) noexcept {
    if (op_mode == 0u) {
        const int8_t *in8 = static_cast<const int8_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (size_t i = start; i < count; ++i) {
            out16[i] = normalize_one_llr_q8(static_cast<int32_t>(in8[i]), 8u, param_u32, inout_clamped);
        }
    } else if (op_mode == 1u) {
        const int16_t *in16 = static_cast<const int16_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (size_t i = start; i < count; ++i) {
            out16[i] = normalize_one_llr_q8(static_cast<int32_t>(in16[i]), 16u, param_u32, inout_clamped);
        }
    } else if (op_mode == 2u || op_mode == 3u) {
        const int16_t *in_q12 = static_cast<const int16_t *>(src);
        const uint64_t q_mult = (op_mode == 2u) ? (512ULL * 8ULL * kInvLn2Q30) : (512ULL * 256ULL * kInvLn2Q30);
        const uint64_t den = static_cast<uint64_t>(param_u32) << 30u;
        const uint64_t sat_lim = (op_mode == 2u) ? 127ULL : 32767ULL;
        int8_t *out8 = static_cast<int8_t *>(dst);
        int16_t *out16 = static_cast<int16_t *>(dst);
        #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (size_t i = start; i < count; ++i) {
            const int32_t y = static_cast<int32_t>(in_q12[i]);
            if (y == 0) {
                if (op_mode == 2u) {
                    out8[i] = 0;
                } else {
                    out16[i] = 0;
                }
                continue;
            }
            const bool neg = (y < 0);
            const uint64_t abs_y = static_cast<uint64_t>(neg ? -y : y);
            uint64_t qv = rne_div_u64(abs_y * q_mult, den);
            if (qv > sat_lim) {
                qv = sat_lim;
            }
            const int32_t sv = neg ? -static_cast<int32_t>(qv) : static_cast<int32_t>(qv);
            if (op_mode == 2u) {
                out8[i] = static_cast<int8_t>(sv);
            } else {
                out16[i] = static_cast<int16_t>(sv);
            }
        }
    }
}

[[maybe_unused]] static inline void scalar_score_obs_range(
    const int16_t *llrs_q8,
    const uint8_t *template_bits_msb,
    size_t start,
    size_t count,
    const uint32_t *logadd_floor_q16,
    const uint32_t *logadd_ceil_q16,
    int64_t *acc_lo_q16,
    int64_t *acc_hi_q16,
    int64_t *acc_disagree_q8,
    bool need_common = true) noexcept {
    int64_t lo = *acc_lo_q16;
    int64_t hi = *acc_hi_q16;
    int64_t dis = *acc_disagree_q8;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (size_t i = start; i < count; ++i) {
        const int32_t ell = static_cast<int32_t>(llrs_q8[i]);
        if (ell == 0) {
            continue;
        }
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
        if (need_common) {
            const int64_t f_ceil = (mag <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[mag]) : int64_t{1};
            const int64_t f_floor = (mag <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[mag]) : int64_t{0};
            lo += (int64_t{65536} - f_ceil);
            hi += (int64_t{65536} - f_floor);
        }
        const uint32_t bit = (template_bits_msb != nullptr) ? bit_get_msb(template_bits_msb, i) : 0u;
        if ((bit == 0u && ell < 0) || (bit != 0u && ell > 0)) {
            dis += static_cast<int64_t>(mag);
        }
    }
    *acc_lo_q16 = lo;
    *acc_hi_q16 = hi;
    *acc_disagree_q8 = dis;
}

[[maybe_unused]] static inline void scalar_scan_rivals(
    const int64_t *cand_hi_q16,
    size_t count,
    size_t skip_idx,
    int64_t tie_floor_q16,
    int64_t *out_max_hi_q16,
    int64_t *out_tie_hits) noexcept {
    int64_t best = BOBCAT_LOG_ZERO;
    int64_t ties = 0;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (size_t i = 0u; i < count; ++i) {
        if (i == skip_idx) {
            continue;
        }
        const int64_t v = cand_hi_q16[i];
        if (v == BOBCAT_LOG_ZERO) {
            continue;
        }
        if (v > best) {
            best = v;
        }
        if (v >= tie_floor_q16) {
            ++ties;
        }
    }
    *out_max_hi_q16 = best;
    *out_tie_hits = ties;
}

} // namespace bobcat::verify_kern

#endif // BOBCAT_VERIFY_KERNELS_COMMON_HPP
