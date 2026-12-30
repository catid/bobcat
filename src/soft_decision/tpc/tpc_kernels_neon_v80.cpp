/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — ARM64 KernelTable TU (neon_v80) for Rectangular TPC
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

namespace bobcat {}

#if defined(__aarch64__) || defined(_M_ARM64)

#define BOBCAT_TPC_NEON_DETAIL_NS neon_v80_detail
#include "tpc/neon_common.hpp"

namespace bobcat::tpc {

namespace {

static BOBCAT_TPC_NOINLINE void neon_rank_excess3_pass(
    size_t total_bytes,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    uint16_t sub0,
    uint16_t sub1,
    uint16_t sub2,
    int64_t *o0,
    int64_t *o1,
    int64_t *o2) noexcept {
    static constexpr uint16_t kBitSelArr[8] = {
        0x0080u, 0x0040u, 0x0020u, 0x0010u, 0x0008u, 0x0004u, 0x0002u, 0x0001u
    };
    const uint16x8_t zero16 = vdupq_n_u16(0u);
    const int16x8_t vmin = vdupq_n_s16(-32767);
    const uint16x8_t bias = vdupq_n_u16(0x8000u);
    const uint16x8_t bsel = vld1q_u16(kBitSelArr);
    const uint16x8_t th0 = vdupq_n_u16(sub0);
    const uint16x8_t th1 = vdupq_n_u16(sub1);
    const uint16x8_t th2 = vdupq_n_u16(sub2);
    uint32x4_t acc0 = vdupq_n_u32(0u);
    uint32x4_t acc1 = vdupq_n_u32(0u);
    uint32x4_t acc2 = vdupq_n_u32(0u);
    for (size_t bi = 0u; bi < total_bytes; ++bi) {
        const uint16x8_t vb = vdupq_n_u16(lead_cw_msb[bi]);
        const int16x8_t mneg = vreinterpretq_s16_u16(vceqq_u16(vandq_u16(vb, bsel), zero16));
        const int16x8_t raw = vmaxq_s16(vld1q_s16(llr_q8 + (bi << 3u)), vmin);
        const int16x8_t d = vsubq_s16(veorq_s16(raw, mneg), mneg);
        const uint16x8_t u = veorq_u16(vreinterpretq_u16_s16(d), bias);
        acc0 = vpadalq_u16(acc0, vqsubq_u16(u, th0));
        acc1 = vpadalq_u16(acc1, vqsubq_u16(u, th1));
        acc2 = vpadalq_u16(acc2, vqsubq_u16(u, th2));
    }
    *o0 = static_cast<int64_t>(vaddlvq_u32(acc0));
    *o1 = static_cast<int64_t>(vaddlvq_u32(acc1));
    *o2 = static_cast<int64_t>(vaddlvq_u32(acc2));
}

} // namespace

void tpc_rank_excess6_neon_v80(
    uint32_t n_dim,
    const int16_t *llr_q8,
    const uint8_t *lead_cw_msb,
    const int16_t thresh_q8[6],
    int64_t out_sm_q8[6]) noexcept {
    const size_t total_bytes = (static_cast<size_t>(n_dim) * n_dim) >> 3u;
    neon_rank_excess3_pass(
        total_bytes, llr_q8, lead_cw_msb,
        static_cast<uint16_t>(32768 - thresh_q8[0]),
        static_cast<uint16_t>(32768 - thresh_q8[1]),
        static_cast<uint16_t>(32768 - thresh_q8[2]),
        &out_sm_q8[0], &out_sm_q8[1], &out_sm_q8[2]);
    neon_rank_excess3_pass(
        total_bytes, llr_q8, lead_cw_msb,
        static_cast<uint16_t>(32768 - thresh_q8[3]),
        static_cast<uint16_t>(32768 - thresh_q8[4]),
        static_cast<uint16_t>(32768 - thresh_q8[5]),
        &out_sm_q8[3], &out_sm_q8[4], &out_sm_q8[5]);
}

extern const TpcKernelTable kTpcTableNeonV80 = {
    &neon_detail::encode_rows_neon_base,
    &neon_detail::transpose_bits_neon_shared,
    &neon_detail::transpose_i16_neon_shared,
    &neon_detail::chase_pyndiah_half_iter_neon_shared,
};

} // namespace bobcat::tpc

#endif
namespace bobcat { using bobcat_tu_anchor_tpc_kernels_neon_v80 = int; }
