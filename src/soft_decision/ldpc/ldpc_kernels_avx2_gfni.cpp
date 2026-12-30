/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — AVX2 + GFNI 256-bit SIMD Kernel TU for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "ldpc/kernels_common.hpp"
#include <immintrin.h>

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx2,gfni"))), apply_to=function)
#endif
namespace bobcat::ldpc {

namespace k_avx2_gfni {
namespace {

#include "ldpc/avx2_common.inl"
void pack_le64_to_msb(
    const uint64_t *src_le64,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const uint32_t total_bytes = (bit_count + 7u) >> 3u;
    const uint8_t *src8 = reinterpret_cast<const uint8_t *>(src_le64);
    const __m256i bitrev_mat = _mm256_set1_epi64x(static_cast<int64_t>(0x8040201008040201ULL));

    uint32_t B = 0u;
    for (; B + 32u <= total_bytes; B += 32u) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src8 + B));
        _mm256_storeu_si256(
            reinterpret_cast<__m256i *>(dst_msb + B),
            _mm256_gf2p8affine_epi64_epi8(v, bitrev_mat, 0));
    }
    scalar_pack_le64_to_msb_range(src_le64, B, bit_count, dst_msb);
}

} // namespace
} // namespace k_avx2_gfni

extern const LdpcKernelTable kLdpcTableAvx2Gfni = {
    k_avx2_gfni::init_var_totals_q8,
    k_avx2_gfni::bp_layered_sweep,
    k_avx2_gfni::slice_and_check_syndrome,
    k_avx2_gfni::gauss_jordan_rref_256,
    k_avx2_gfni::tep_score_batch16,
    k_avx2_gfni::osd_prep_gnp_luts,
    k_avx2_gfni::osd_feed_prefix,
    k_avx2_gfni::pack_le64_to_msb,
};

} // namespace bobcat::ldpc
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_ldpc_kernels_avx2_gfni = int; }
