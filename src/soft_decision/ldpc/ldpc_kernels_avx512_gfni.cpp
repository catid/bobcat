/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — AVX-512F/BW/VL + GFNI SIMD Kernel TU for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "ldpc/kernels_common.hpp"
#include <immintrin.h>

#define BOBCAT_LDPC_USE_ZMM_GAUSS 1

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl,gfni"))), apply_to=function)
#endif
namespace bobcat::ldpc {

namespace k_avx512_gfni {
namespace {

#include "ldpc/avx2_common.inl"
#include "ldpc/avx512_gauss.inl"
void pack_le64_to_msb(
    const uint64_t *src_le64,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const uint32_t total_bytes = (bit_count + 7u) >> 3u;
    const uint8_t *src8 = reinterpret_cast<const uint8_t *>(src_le64);
    const __m512i bitrev_mat512 = _mm512_set1_epi64(static_cast<int64_t>(0x8040201008040201ULL));
    const __m256i bitrev_mat256 = _mm256_set1_epi64x(static_cast<int64_t>(0x8040201008040201ULL));

    uint32_t B = 0u;
    for (; B + 64u <= total_bytes; B += 64u) {
        const __m512i v = _mm512_loadu_si512(reinterpret_cast<const void *>(src8 + B));
        _mm512_storeu_si512(
            reinterpret_cast<void *>(dst_msb + B),
            _mm512_gf2p8affine_epi64_epi8(v, bitrev_mat512, 0));
    }
    if (B + 32u <= total_bytes) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src8 + B));
        _mm256_storeu_si256(
            reinterpret_cast<__m256i *>(dst_msb + B),
            _mm256_gf2p8affine_epi64_epi8(v, bitrev_mat256, 0));
        B += 32u;
    }
    scalar_pack_le64_to_msb_range(src_le64, B, bit_count, dst_msb);
}

} // namespace
} // namespace k_avx512_gfni

extern const LdpcKernelTable kLdpcTableAvx512Gfni = {
    k_avx512_gfni::init_var_totals_q8,
    k_avx512_gfni::bp_layered_sweep,
    k_avx512_gfni::slice_and_check_syndrome,
    k_avx512_gfni::gauss_jordan_rref_256,
    k_avx512_gfni::tep_score_batch16,
    k_avx512_gfni::osd_prep_gnp_luts,
    k_avx512_gfni::osd_feed_prefix,
    k_avx512_gfni::pack_le64_to_msb,
};

} // namespace bobcat::ldpc
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_ldpc_kernels_avx512_gfni = int; }
