/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared scalar tail & dyadic helpers for verify kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VERIFY_KERNELS_COMMON_HPP
#define BOBCAT_VERIFY_KERNELS_COMMON_HPP

#include "bobcat/soft_decision.h"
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
    } else if ((op_mode == 2u || op_mode == 3u) && param_u32 != 0u) {
        const int16_t *in_q12 = static_cast<const int16_t *>(src);
        const uint32_t S = (op_mode == 2u) ? 18u : 13u;
        const uint64_t sat_lim = (op_mode == 2u) ? 127ULL : 32767ULL;
        const uint64_t den = static_cast<uint64_t>(param_u32) << S;
        int8_t *out8 = static_cast<int8_t *>(dst);
        int16_t *out16 = static_cast<int16_t *>(dst);
        if constexpr (sizeof(void *) >= 8u) {
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (size_t i = start; i < count; ++i) {
            const int32_t y = static_cast<int32_t>(in_q12[i]);
            if (y == 0) {
                if (op_mode == 2u) out8[i] = 0; else out16[i] = 0;
                continue;
            }
            const bool neg = (y < 0);
            const uint64_t mag = static_cast<uint64_t>(neg ? -y : y);
            uint64_t qv = rne_div_u64(mag * kInvLn2Q30, den);
            if (qv > sat_lim) qv = sat_lim;
            const int32_t sv = neg ? -static_cast<int32_t>(qv) : static_cast<int32_t>(qv);
            if (op_mode == 2u) out8[i] = static_cast<int8_t>(sv); else out16[i] = static_cast<int16_t>(sv);
        }
        } else {
        const uint32_t cap_shift = (op_mode == 2u) ? 25u : 28u;
        const uint64_t u_cap64 = ((static_cast<uint64_t>(param_u32) << cap_shift) / kInvLn2Q30) + 1ULL;
        const uint32_t u_clamp = (u_cap64 >= 32768ULL) ? 32768u : static_cast<uint32_t>(u_cap64);
        const uint64_t M = (kInvLn2Q30 << 32u) / static_cast<uint64_t>(param_u32);
        const uint64_t M_hi = M >> 32u;
        const uint64_t M_lo = M & 0xFFFFFFFFULL;
        const uint64_t d = static_cast<uint64_t>(param_u32);
        const uint32_t half_s = 1u << (S - 1u);
        const uint32_t mask_s = (1u << S) - 1u;
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (size_t i = start; i < count; ++i) {
            const int32_t y = static_cast<int32_t>(in_q12[i]);
            if (y == 0) {
                if (op_mode == 2u) out8[i] = 0; else out16[i] = 0;
                continue;
            }
            const bool neg = (y < 0);
            uint32_t u = static_cast<uint32_t>(neg ? -y : y);
            if (u > u_clamp) u = u_clamp;
            const uint64_t N = static_cast<uint64_t>(u) * kInvLn2Q30;
            uint64_t q0 = static_cast<uint64_t>(u) * M_hi + ((static_cast<uint64_t>(u) * M_lo) >> 32u);
            uint64_t rem = N - q0 * d;
            if (rem >= d) {
                rem -= d;
                ++q0;
            }
            const uint32_t q32 = static_cast<uint32_t>(q0);
            uint32_t qv = q32 >> S;
            const uint32_t rs = q32 & mask_s;
            if (rs > half_s || (rs == half_s && (rem != 0ULL || (qv & 1u) != 0u))) {
                ++qv;
            }
            if (qv > sat_lim) qv = static_cast<uint32_t>(sat_lim);
            const int32_t sv = neg ? -static_cast<int32_t>(qv) : static_cast<int32_t>(qv);
            if (op_mode == 2u) out8[i] = static_cast<int8_t>(sv); else out16[i] = static_cast<int16_t>(sv);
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


[[maybe_unused]] static inline void scalar_llr_accumulate_range(
    int16_t *accum,
    const int8_t *frame_llr,
    const uint8_t *glare_erasure_mask,
    size_t start,
    size_t len,
    uint16_t confidence_weight) noexcept {
    const int32_t w = static_cast<int32_t>(confidence_weight);
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (size_t i = start; i < len; ++i) {
        int32_t delta = 0;
        if (w != 0 && (glare_erasure_mask == nullptr || glare_erasure_mask[i] == 0u)) {
            int32_t x = static_cast<int32_t>(frame_llr[i]);
            if (x < -127) {
                x = -127;
            }
            delta = x * w;
        }
        int32_t s = static_cast<int32_t>(accum[i]) + delta;
        if (s > 32767) {
            s = 32767;
        }
        if (s < -32767) {
            s = -32767;
        }
        accum[i] = static_cast<int16_t>(s);
    }
}

[[maybe_unused]] static inline uint32_t scalar_llr_max_abs_range(
    const int16_t *accum,
    size_t start,
    size_t len,
    uint32_t cur_max) noexcept {
    uint32_t m = cur_max;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (size_t i = start; i < len; ++i) {
        int32_t x = static_cast<int32_t>(accum[i]);
        if (x < -32767) {
            x = -32767;
        }
        const uint32_t a = static_cast<uint32_t>(x < 0 ? -x : x);
        if (a > m) {
            m = a;
        }
    }
    return m;
}

[[maybe_unused]] static inline void scalar_llr_finalize_range(
    const int16_t *accum,
    int8_t *out_llr,
    size_t start,
    size_t len,
    uint32_t max_abs,
    uint32_t mult_q15) noexcept {
    if (max_abs <= 127u) {
        #if defined(__clang__)
        #pragma clang loop vectorize(disable) unroll(disable)
        #endif
        for (size_t i = start; i < len; ++i) {
            int32_t x = static_cast<int32_t>(accum[i]);
            if (x < -127) {
                x = -127;
            } else if (x > 127) {
                x = 127;
            }
            out_llr[i] = static_cast<int8_t>(x);
        }
        return;
    }
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (size_t i = start; i < len; ++i) {
        int32_t x = static_cast<int32_t>(accum[i]);
        if (x < -32767) {
            x = -32767;
        }
        const uint32_t a = static_cast<uint32_t>(x < 0 ? -x : x);
        const int32_t sc = static_cast<int32_t>((a * mult_q15 + 16384u) >> 15u);
        out_llr[i] = static_cast<int8_t>(x < 0 ? -sc : sc);
    }
}

} // namespace bobcat::verify_kern

#endif // BOBCAT_VERIFY_KERNELS_COMMON_HPP
