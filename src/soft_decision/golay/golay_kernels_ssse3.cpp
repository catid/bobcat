/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — SSSE3 kernels for bobcat_golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#define BOBCAT_GOLAY_KERN_NS golay_kern_ssse3
#include <tmmintrin.h>
#include "golay/kernels.hpp"
#include "golay/kernels/common.hpp"

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("ssse3"))), apply_to=function)
#endif
namespace bobcat::golay {
namespace {
namespace isa_ssse3 {
#include "golay/kernels/ssse3.inl"

static inline void ssse3_prep_look24(
    const int16_t *src24,
    uint32_t coset_mask24,
    bool sign_model,
    const uint32_t *logadd_ceil_q16,
    int16_t *dst_adj32,
    int64_t *out_sum_abs_q8,
    int64_t *out_common_lo) noexcept {
    auto mask8_to_sign16 = [](uint32_t m8) noexcept -> __m128i {
        return _mm_setr_epi16(
            (m8 & 1u) ? -1 : 1, (m8 & 2u) ? -1 : 1, (m8 & 4u) ? -1 : 1, (m8 & 8u) ? -1 : 1,
            (m8 & 16u) ? -1 : 1, (m8 & 32u) ? -1 : 1, (m8 & 64u) ? -1 : 1, (m8 & 128u) ? -1 : 1);
    };
    const __m128i s0 = mask8_to_sign16(coset_mask24 & 0xFFu);
    const __m128i s1 = mask8_to_sign16((coset_mask24 >> 8u) & 0xFFu);
    const __m128i s2 = mask8_to_sign16((coset_mask24 >> 16u) & 0xFFu);

    const __m128i v0 = _mm_sign_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src24 + 0)), s0);
    const __m128i lane_word_1 = _mm_sign_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src24 + 8)), s1);
    const __m128i lane_word_2 = _mm_sign_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src24 + 16)), s2);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst_adj32 + 0), v0);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst_adj32 + 8), lane_word_1);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst_adj32 + 16), lane_word_2);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst_adj32 + 24), _mm_setzero_si128());

    int64_t sum_abs = 0;
    int64_t common_lo = 0;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (uint32_t i = 0u; i < 24u; ++i) {
        const int32_t v = static_cast<int32_t>(dst_adj32[i]);
        const uint32_t m = static_cast<uint32_t>(v < 0 ? -v : v);
        sum_abs += static_cast<int64_t>(m);
        if (sign_model && m != 0u) {
            const int64_t fc = (m <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m]) : int64_t{1};
            common_lo += (int64_t{65536} - fc);
        }
    }
    *out_sum_abs_q8 = sum_abs;
    *out_common_lo = common_lo;
}

static void turyn_batch_scan_impl(
    const int16_t *looks_q8,
    size_t looks,
    uint32_t coset_mask24,
    uint32_t flags,
    uint32_t model,
    const uint32_t *logadd_ceil_q16,
    int16_t *scratch_adj32,
    int32_t *scratch_w3x64,
    bobcat_short_look_t *out_looks,
    size_t *out_best_idx,
    M17BatchPartAccum *opt_part_acc) noexcept {
    golay_kern::run_turyn_batch_scan_generic(
        looks_q8, looks, coset_mask24, flags, model, logadd_ceil_q16,
        scratch_adj32, scratch_w3x64, out_looks, out_best_idx, opt_part_acc,
        turyn_ml_impl, turyn_runner_up_impl, ssse3_prep_look24, ssse3_turyn_part512);
}
} // namespace isa_ssse3
} // namespace

const GolayKernelTable kGolayKernelsSsse3 = {
    isa_ssse3::turyn_ml_impl,
    isa_ssse3::turyn_runner_up_impl,
    isa_ssse3::syndrome_acs_impl,
    isa_ssse3::turyn_batch_scan_impl,
    isa_ssse3::p25_nid_propose_impl,
};

} // namespace bobcat::golay
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_golay_kernels_ssse3 = int; }
