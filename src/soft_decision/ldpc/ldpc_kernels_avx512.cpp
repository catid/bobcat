/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — AVX-512F/BW/VL SIMD Kernel TU for M3-A LDPC_HF
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__x86_64__) || defined(_M_X64)

#include "ldpc/kernels_common.hpp"
#include <immintrin.h>

#define BOBCAT_LDPC_USE_ZMM_GAUSS 1

#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute push(__attribute__((target("avx512f,avx512bw,avx512vl"))), apply_to=function)
#endif
namespace bobcat::ldpc {

namespace k_avx512 {
namespace {

#include "ldpc/avx2_common.inl"
#include "ldpc/avx512_gauss.inl"
alignas(32) static constexpr uint8_t kNibRevLo32[32] = {
    0x00u, 0x80u, 0x40u, 0xC0u, 0x20u, 0xA0u, 0x60u, 0xE0u,
    0x10u, 0x90u, 0x50u, 0xD0u, 0x30u, 0xB0u, 0x70u, 0xF0u,
    0x00u, 0x80u, 0x40u, 0xC0u, 0x20u, 0xA0u, 0x60u, 0xE0u,
    0x10u, 0x90u, 0x50u, 0xD0u, 0x30u, 0xB0u, 0x70u, 0xF0u
};
alignas(32) static constexpr uint8_t kNibRevHi32[32] = {
    0x00u, 0x08u, 0x04u, 0x0Cu, 0x02u, 0x0Au, 0x06u, 0x0Eu,
    0x01u, 0x09u, 0x05u, 0x0Du, 0x03u, 0x0Bu, 0x07u, 0x0Fu,
    0x00u, 0x08u, 0x04u, 0x0Cu, 0x02u, 0x0Au, 0x06u, 0x0Eu,
    0x01u, 0x09u, 0x05u, 0x0Du, 0x03u, 0x0Bu, 0x07u, 0x0Fu
};

void pack_le64_to_msb(
    const uint64_t *src_le64,
    uint32_t bit_count,
    uint8_t *dst_msb) noexcept {
    const uint32_t total_bytes = (bit_count + 7u) >> 3u;
    const uint8_t *src8 = reinterpret_cast<const uint8_t *>(src_le64);
    const __m256i mask0f = _mm256_set1_epi8(0x0F);
    const __m256i lut_lo = _mm256_load_si256(reinterpret_cast<const __m256i *>(kNibRevLo32));
    const __m256i lut_hi = _mm256_load_si256(reinterpret_cast<const __m256i *>(kNibRevHi32));

    uint32_t B = 0u;
    for (; B + 32u <= total_bytes; B += 32u) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src8 + B));
        const __m256i lo = _mm256_and_si256(v, mask0f);
        const __m256i hi = _mm256_and_si256(_mm256_srli_epi16(v, 4), mask0f);
        const __m256i rev = _mm256_or_si256(_mm256_shuffle_epi8(lut_lo, lo), _mm256_shuffle_epi8(lut_hi, hi));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst_msb + B), rev);
    }
    scalar_pack_le64_to_msb_range(src_le64, B, bit_count, dst_msb);
}

} // namespace
} // namespace k_avx512

extern const LdpcKernelTable kLdpcTableAvx512 = {
    k_avx512::init_var_totals_q8,
    k_avx512::bp_layered_sweep,
    k_avx512::slice_and_check_syndrome,
    k_avx512::gauss_jordan_rref_256,
    k_avx512::tep_score_batch16,
    k_avx512::osd_prep_gnp_luts,
    k_avx512::osd_feed_prefix,
    k_avx512::pack_le64_to_msb,
};

} // namespace bobcat::ldpc
#if defined(__clang__) && !defined(BOBCAT_HAS_TU_TARGET_FLAGS)
#pragma clang attribute pop
#endif
#endif
namespace bobcat { using bobcat_tu_anchor_ldpc_kernels_avx512 = int; }
