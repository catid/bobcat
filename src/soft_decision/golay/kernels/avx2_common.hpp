#include <string.h>
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared AVX2 zero-spill helpers for golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_GOLAY_SHORT_KERNELS_AVX2_COMMON_HPP
#define BOBCAT_GOLAY_SHORT_KERNELS_AVX2_COMMON_HPP

#ifndef BOBCAT_GOLAY_AVX2_NS
#define BOBCAT_GOLAY_AVX2_NS golay_avx2_default
#endif
namespace BOBCAT_GOLAY_AVX2_NS {

[[maybe_unused]] static inline void turyn_avx2_fast16(
    __m256i raw_lo,
    __m128i raw_hi,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    using namespace golay_kern;
    alignas(32) static constexpr uint8_t kShuf0_7[32] = {
        0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80,
        0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80,    8,   9,   14,  15,
    };
    alignas(32) static constexpr uint8_t kShuf8_15[32] = {
           6,   7, 0x80,0x80, 0x80,0x80, 0x80,0x80,    8,   9, 0x80,0x80, 0x80,0x80, 0x80,0x80,
           4,   5,   14,  15, 0x80,0x80, 0x80,0x80,    2,   3,   12,  13, 0x80,0x80, 0x80,0x80,
    };
    alignas(32) static constexpr uint8_t kShuf16_23[32] = {
        0x80,0x80,    2,   3,    0,   1,   14,  15, 0x80,0x80,   12,  13,    8,   9,    4,   5,
        0x80,0x80, 0x80,0x80,    6,   7,   10,  11, 0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80,
    };
    alignas(16) static constexpr uint8_t kShuf2_0_7[16] = {
          10,  11, 0x80,0x80,    0,   1, 0x80,0x80,    2,   3,   12,  13,    6,   7,    4,   5,
    };
    alignas(16) static constexpr uint8_t kShuf2_8_15[16] = {
        0x80,0x80,    0,   1, 0x80,0x80,   10,  11, 0x80,0x80, 0x80,0x80, 0x80,0x80, 0x80,0x80,
    };
    alignas(32) static constexpr int16_t kSignY[7][16] = {
        { 1,-1, 1,-1, 1,-1, 1,-1,  1,-1, 1,-1, 1,-1, 1,-1 },
        { 1, 1,-1,-1, 1, 1,-1,-1,  1, 1,-1,-1, 1, 1,-1,-1 },
        { 1, 1,-1,-1,-1,-1, 1, 1,  1, 1,-1,-1,-1,-1, 1, 1 },
        { 1, 1, 1, 1,-1,-1,-1,-1,  1, 1, 1, 1,-1,-1,-1,-1 },
        { 1,-1,-1, 1,-1, 1, 1,-1,  1,-1,-1, 1,-1, 1, 1,-1 },
        { 1,-1, 1,-1,-1, 1,-1, 1,  1,-1, 1,-1,-1, 1,-1, 1 },
        { 1,-1,-1, 1, 1,-1,-1, 1,  1,-1,-1, 1, 1,-1,-1, 1 },
    };

    const __m256i lo_07 = _mm256_permute4x64_epi64(raw_lo, 0x44);
    const __m256i lo_815 = _mm256_permute4x64_epi64(raw_lo, 0xEE);
    const __m256i hi_1623 = _mm256_broadcastsi128_si256(raw_hi);

    const __m256i blk01 = _mm256_or_si256(
        _mm256_or_si256(
            _mm256_shuffle_epi8(lo_07, _mm256_load_si256(reinterpret_cast<const __m256i *>(kShuf0_7))),
            _mm256_shuffle_epi8(lo_815, _mm256_load_si256(reinterpret_cast<const __m256i *>(kShuf8_15)))),
        _mm256_shuffle_epi8(hi_1623, _mm256_load_si256(reinterpret_cast<const __m256i *>(kShuf16_23))));

    const __m128i blk2 = _mm_or_si128(
        _mm_shuffle_epi8(_mm256_castsi256_si128(raw_lo),
                         _mm_load_si128(reinterpret_cast<const __m128i *>(kShuf2_0_7))),
        _mm_shuffle_epi8(_mm256_extracti128_si256(raw_lo, 1),
                         _mm_load_si128(reinterpret_cast<const __m128i *>(kShuf2_8_15))));

    const __m256i r0 = _mm256_shuffle_epi8(blk01, _mm256_set1_epi16(0x0100));
    const __m256i r1 = _mm256_sign_epi16(_mm256_shuffle_epi8(blk01, _mm256_set1_epi16(0x0302)),
                                         _mm256_load_si256(reinterpret_cast<const __m256i *>(kSignY[0])));
    const __m256i r2 = _mm256_sign_epi16(_mm256_shuffle_epi8(blk01, _mm256_set1_epi16(0x0504)),
                                         _mm256_load_si256(reinterpret_cast<const __m256i *>(kSignY[1])));
    const __m256i r3 = _mm256_sign_epi16(_mm256_shuffle_epi8(blk01, _mm256_set1_epi16(0x0706)),
                                         _mm256_load_si256(reinterpret_cast<const __m256i *>(kSignY[2])));
    const __m256i r4 = _mm256_sign_epi16(_mm256_shuffle_epi8(blk01, _mm256_set1_epi16(0x0908)),
                                         _mm256_load_si256(reinterpret_cast<const __m256i *>(kSignY[3])));
    const __m256i r5 = _mm256_sign_epi16(_mm256_shuffle_epi8(blk01, _mm256_set1_epi16(0x0B0A)),
                                         _mm256_load_si256(reinterpret_cast<const __m256i *>(kSignY[4])));
    const __m256i r6 = _mm256_sign_epi16(_mm256_shuffle_epi8(blk01, _mm256_set1_epi16(0x0D0C)),
                                         _mm256_load_si256(reinterpret_cast<const __m256i *>(kSignY[5])));
    const __m256i r7 = _mm256_sign_epi16(_mm256_shuffle_epi8(blk01, _mm256_set1_epi16(0x0F0E)),
                                         _mm256_load_si256(reinterpret_cast<const __m256i *>(kSignY[6])));

    const __m256i s1_0 = _mm256_add_epi16(r0, r1), s1_1 = _mm256_sub_epi16(r0, r1);
    const __m256i s1_2 = _mm256_add_epi16(r2, r3), s1_3 = _mm256_sub_epi16(r2, r3);
    const __m256i s1_4 = _mm256_add_epi16(r4, r5), s1_5 = _mm256_sub_epi16(r4, r5);
    const __m256i s1_6 = _mm256_add_epi16(r6, r7), s1_7 = _mm256_sub_epi16(r6, r7);

    const __m256i s2_0 = _mm256_add_epi16(s1_0, s1_2), s2_1 = _mm256_add_epi16(s1_1, s1_3);
    const __m256i s2_2 = _mm256_sub_epi16(s1_0, s1_2), s2_3 = _mm256_sub_epi16(s1_1, s1_3);
    const __m256i s2_4 = _mm256_add_epi16(s1_4, s1_6), s2_5 = _mm256_add_epi16(s1_5, s1_7);
    const __m256i s2_6 = _mm256_sub_epi16(s1_4, s1_6), s2_7 = _mm256_sub_epi16(s1_5, s1_7);

    const __m256i w01_0 = _mm256_add_epi16(s2_0, s2_4), w01_1 = _mm256_add_epi16(s2_1, s2_5);
    const __m256i w01_2 = _mm256_add_epi16(s2_2, s2_6), w01_3 = _mm256_add_epi16(s2_3, s2_7);
    const __m256i w01_4 = _mm256_sub_epi16(s2_0, s2_4), w01_5 = _mm256_sub_epi16(s2_1, s2_5);
    const __m256i w01_6 = _mm256_sub_epi16(s2_2, s2_6), w01_7 = _mm256_sub_epi16(s2_3, s2_7);

    const __m256i z256 = _mm256_setzero_si256();
    const uint32_t nm01 = static_cast<uint32_t>(_mm256_movemask_epi8(
        _mm256_packs_epi16(_mm256_cmpgt_epi16(z256, w01_0), _mm256_cmpgt_epi16(z256, w01_1))));
    const uint32_t nm23 = static_cast<uint32_t>(_mm256_movemask_epi8(
        _mm256_packs_epi16(_mm256_cmpgt_epi16(z256, w01_2), _mm256_cmpgt_epi16(z256, w01_3))));
    const uint32_t nm45 = static_cast<uint32_t>(_mm256_movemask_epi8(
        _mm256_packs_epi16(_mm256_cmpgt_epi16(z256, w01_4), _mm256_cmpgt_epi16(z256, w01_5))));
    const uint32_t nm67 = static_cast<uint32_t>(_mm256_movemask_epi8(
        _mm256_packs_epi16(_mm256_cmpgt_epi16(z256, w01_6), _mm256_cmpgt_epi16(z256, w01_7))));
    const uint64_t neg0 = static_cast<uint64_t>(nm01 & 0xFFFFu) |
                          (static_cast<uint64_t>(nm23 & 0xFFFFu) << 16u) |
                          (static_cast<uint64_t>(nm45 & 0xFFFFu) << 32u) |
                          (static_cast<uint64_t>(nm67 & 0xFFFFu) << 48u);
    const uint64_t neg1 = static_cast<uint64_t>(nm01 >> 16u) |
                          (static_cast<uint64_t>(nm23 >> 16u) << 16u) |
                          (static_cast<uint64_t>(nm45 >> 16u) << 32u) |
                          (static_cast<uint64_t>(nm67 >> 16u) << 48u);

    const uint32_t zm01 = static_cast<uint32_t>(_mm256_movemask_epi8(
        _mm256_packs_epi16(_mm256_cmpeq_epi16(w01_0, z256), _mm256_cmpeq_epi16(w01_1, z256))));
    const uint32_t zm23 = static_cast<uint32_t>(_mm256_movemask_epi8(
        _mm256_packs_epi16(_mm256_cmpeq_epi16(w01_2, z256), _mm256_cmpeq_epi16(w01_3, z256))));
    const uint32_t zm45 = static_cast<uint32_t>(_mm256_movemask_epi8(
        _mm256_packs_epi16(_mm256_cmpeq_epi16(w01_4, z256), _mm256_cmpeq_epi16(w01_5, z256))));
    const uint32_t zm67 = static_cast<uint32_t>(_mm256_movemask_epi8(
        _mm256_packs_epi16(_mm256_cmpeq_epi16(w01_6, z256), _mm256_cmpeq_epi16(w01_7, z256))));
    const uint64_t zer0 = static_cast<uint64_t>(zm01 & 0xFFFFu) |
                          (static_cast<uint64_t>(zm23 & 0xFFFFu) << 16u) |
                          (static_cast<uint64_t>(zm45 & 0xFFFFu) << 32u) |
                          (static_cast<uint64_t>(zm67 & 0xFFFFu) << 48u);
    const uint64_t zer1 = static_cast<uint64_t>(zm01 >> 16u) |
                          (static_cast<uint64_t>(zm23 >> 16u) << 16u) |
                          (static_cast<uint64_t>(zm45 >> 16u) << 32u) |
                          (static_cast<uint64_t>(zm67 >> 16u) << 48u);

    int16_t *out_w16 = reinterpret_cast<int16_t *>(out_w3x64);
    const __m256i a01_s = _mm256_permute2x128_si256(w01_0, w01_1, 0x20);
    const __m256i a23_s = _mm256_permute2x128_si256(w01_2, w01_3, 0x20);
    const __m256i a45_s = _mm256_permute2x128_si256(w01_4, w01_5, 0x20);
    const __m256i a67_s = _mm256_permute2x128_si256(w01_6, w01_7, 0x20);
    const __m256i b01_s = _mm256_permute2x128_si256(w01_0, w01_1, 0x31);
    const __m256i b23_s = _mm256_permute2x128_si256(w01_2, w01_3, 0x31);
    const __m256i b45_s = _mm256_permute2x128_si256(w01_4, w01_5, 0x31);
    const __m256i b67_s = _mm256_permute2x128_si256(w01_6, w01_7, 0x31);

    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w16 +   0), a01_s);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w16 +  16), a23_s);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w16 +  32), a45_s);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w16 +  48), a67_s);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w16 +  64), b01_s);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w16 +  80), b23_s);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w16 +  96), b45_s);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w16 + 112), b67_s);

    const __m256i b01_u = _mm256_or_si256(_mm256_slli_epi16(_mm256_abs_epi16(b01_s), 4), _mm256_set1_epi16(1));
    const __m256i b23_u = _mm256_or_si256(_mm256_slli_epi16(_mm256_abs_epi16(b23_s), 4), _mm256_set1_epi16(1));
    const __m256i b45_u = _mm256_slli_epi16(_mm256_abs_epi16(b45_s), 4);
    const __m256i b67_u = _mm256_slli_epi16(_mm256_abs_epi16(b67_s), 4);

    const __m128i q0 = _mm_shuffle_epi8(blk2, _mm_set1_epi16(0x0100));
    const __m128i q1 = _mm_sign_epi16(_mm_shuffle_epi8(blk2, _mm_set1_epi16(0x0302)),
                                      _mm_load_si128(reinterpret_cast<const __m128i *>(kSignY[0])));
    const __m128i q2 = _mm_sign_epi16(_mm_shuffle_epi8(blk2, _mm_set1_epi16(0x0504)),
                                      _mm_load_si128(reinterpret_cast<const __m128i *>(kSignY[1])));
    const __m128i q3 = _mm_sign_epi16(_mm_shuffle_epi8(blk2, _mm_set1_epi16(0x0706)),
                                      _mm_load_si128(reinterpret_cast<const __m128i *>(kSignY[2])));
    const __m128i q4 = _mm_sign_epi16(_mm_shuffle_epi8(blk2, _mm_set1_epi16(0x0908)),
                                      _mm_load_si128(reinterpret_cast<const __m128i *>(kSignY[3])));
    const __m128i q5 = _mm_sign_epi16(_mm_shuffle_epi8(blk2, _mm_set1_epi16(0x0B0A)),
                                      _mm_load_si128(reinterpret_cast<const __m128i *>(kSignY[4])));
    const __m128i q6 = _mm_sign_epi16(_mm_shuffle_epi8(blk2, _mm_set1_epi16(0x0D0C)),
                                      _mm_load_si128(reinterpret_cast<const __m128i *>(kSignY[5])));
    const __m128i q7 = _mm_sign_epi16(_mm_shuffle_epi8(blk2, _mm_set1_epi16(0x0F0E)),
                                      _mm_load_si128(reinterpret_cast<const __m128i *>(kSignY[6])));

    const __m128i t1_0 = _mm_add_epi16(q0, q1), t1_1 = _mm_sub_epi16(q0, q1);
    const __m128i t1_2 = _mm_add_epi16(q2, q3), t1_3 = _mm_sub_epi16(q2, q3);
    const __m128i t1_4 = _mm_add_epi16(q4, q5), t1_5 = _mm_sub_epi16(q4, q5);
    const __m128i t1_6 = _mm_add_epi16(q6, q7), t1_7 = _mm_sub_epi16(q6, q7);

    const __m128i t2_0 = _mm_add_epi16(t1_0, t1_2), t2_1 = _mm_add_epi16(t1_1, t1_3);
    const __m128i t2_2 = _mm_sub_epi16(t1_0, t1_2), t2_3 = _mm_sub_epi16(t1_1, t1_3);
    const __m128i t2_4 = _mm_add_epi16(t1_4, t1_6), t2_5 = _mm_add_epi16(t1_5, t1_7);
    const __m128i t2_6 = _mm_sub_epi16(t1_4, t1_6), t2_7 = _mm_sub_epi16(t1_5, t1_7);

    const __m128i c0_x = _mm_add_epi16(t2_0, t2_4), c1_x = _mm_add_epi16(t2_1, t2_5);
    const __m128i c2_x = _mm_add_epi16(t2_2, t2_6), c3_x = _mm_add_epi16(t2_3, t2_7);
    const __m128i c4_x = _mm_sub_epi16(t2_0, t2_4), c5_x = _mm_sub_epi16(t2_1, t2_5);
    const __m128i c6_x = _mm_sub_epi16(t2_2, t2_6), c7_x = _mm_sub_epi16(t2_3, t2_7);

    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w16 + 128), c0_x);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w16 + 136), c1_x);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w16 + 144), c2_x);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w16 + 152), c3_x);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w16 + 160), c4_x);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w16 + 168), c5_x);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w16 + 176), c6_x);
    _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w16 + 184), c7_x);

    const __m128i z128 = _mm_setzero_si128();
    const uint64_t neg2 =
        static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpgt_epi16(z128, c0_x), _mm_cmpgt_epi16(z128, c1_x))))) |
        (static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpgt_epi16(z128, c2_x), _mm_cmpgt_epi16(z128, c3_x))))) << 16u) |
        (static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpgt_epi16(z128, c4_x), _mm_cmpgt_epi16(z128, c5_x))))) << 32u) |
        (static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpgt_epi16(z128, c6_x), _mm_cmpgt_epi16(z128, c7_x))))) << 48u);
    const uint64_t zer2 =
        static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpeq_epi16(c0_x, z128), _mm_cmpeq_epi16(c1_x, z128))))) |
        (static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpeq_epi16(c2_x, z128), _mm_cmpeq_epi16(c3_x, z128))))) << 16u) |
        (static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpeq_epi16(c4_x, z128), _mm_cmpeq_epi16(c5_x, z128))))) << 32u) |
        (static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpeq_epi16(c6_x, z128), _mm_cmpeq_epi16(c7_x, z128))))) << 48u);

    const __m256i c01_e4 = _mm256_slli_epi16(_mm256_abs_epi16(_mm256_inserti128_si256(_mm256_castsi128_si256(c0_x), c1_x, 1)), 4);
    const __m256i c23_e4 = _mm256_slli_epi16(_mm256_abs_epi16(_mm256_inserti128_si256(_mm256_castsi128_si256(c2_x), c3_x, 1)), 4);
    const __m256i c45_e4 = _mm256_slli_epi16(_mm256_abs_epi16(_mm256_inserti128_si256(_mm256_castsi128_si256(c4_x), c5_x, 1)), 4);
    const __m256i c67_e4 = _mm256_slli_epi16(_mm256_abs_epi16(_mm256_inserti128_si256(_mm256_castsi128_si256(c6_x), c7_x, 1)), 4);

    __m256i mf_lo = _mm256_setzero_si256();
    __m256i mf_hi = _mm256_setzero_si256();

    #define BOBCAT_AVX2_PAIR(APAIR_OFF, BIAS_E, BIAS_O, CE_LO, CE_HI, CO_LO, CO_HI)                         \
        do {                                                                                                \
            const __m256i ap = _mm256_abs_epi16(_mm256_loadu_si256(                                         \
                reinterpret_cast<const __m256i *>(out_w16 + (APAIR_OFF))));                                 \
            const __m256i ae = _mm256_or_si256(_mm256_slli_epi16(_mm256_permute4x64_epi64(ap, 0x44), 4),    \
                                               _mm256_set1_epi16(BIAS_E));                                  \
            mf_lo = _mm256_max_epu16(mf_lo, _mm256_add_epi16(_mm256_add_epi16(ae, b01_u), (CE_LO)));        \
            mf_hi = _mm256_max_epu16(mf_hi, _mm256_add_epi16(_mm256_add_epi16(ae, b23_u), (CE_HI)));        \
            mf_lo = _mm256_max_epu16(mf_lo, _mm256_add_epi16(_mm256_add_epi16(ae, b45_u), (CO_LO)));        \
            mf_hi = _mm256_max_epu16(mf_hi, _mm256_add_epi16(_mm256_add_epi16(ae, b67_u), (CO_HI)));        \
            const __m256i ao = _mm256_or_si256(_mm256_slli_epi16(_mm256_permute4x64_epi64(ap, 0xEE), 4),    \
                                               _mm256_set1_epi16(BIAS_O));                                  \
            mf_lo = _mm256_max_epu16(mf_lo, _mm256_add_epi16(_mm256_add_epi16(ao, b01_u),                   \
                                     _mm256_permute2x128_si256((CE_LO), (CE_LO), 0x01)));                   \
            mf_hi = _mm256_max_epu16(mf_hi, _mm256_add_epi16(_mm256_add_epi16(ao, b23_u),                   \
                                     _mm256_permute2x128_si256((CE_HI), (CE_HI), 0x01)));                   \
            mf_lo = _mm256_max_epu16(mf_lo, _mm256_add_epi16(_mm256_add_epi16(ao, b45_u),                   \
                                     _mm256_permute2x128_si256((CO_LO), (CO_LO), 0x01)));                   \
            mf_hi = _mm256_max_epu16(mf_hi, _mm256_add_epi16(_mm256_add_epi16(ao, b67_u),                   \
                                     _mm256_permute2x128_si256((CO_HI), (CO_HI), 0x01)));                   \
        } while (0)

    BOBCAT_AVX2_PAIR( 0, 14, 12, c01_e4, c23_e4, c45_e4, c67_e4);
    BOBCAT_AVX2_PAIR(16, 10,  8, c23_e4, c01_e4, c67_e4, c45_e4);
    BOBCAT_AVX2_PAIR(32,  6,  4, c45_e4, c67_e4, c01_e4, c23_e4);
    BOBCAT_AVX2_PAIR(48,  2,  0, c67_e4, c45_e4, c23_e4, c01_e4);
    #undef BOBCAT_AVX2_PAIR

    alignas(32) static constexpr int16_t kGrpLo[16] = { 3,3,3,3,3,3,3,3, 2,2,2,2,2,2,2,2 };
    alignas(32) static constexpr int16_t kGrpHi[16] = { 1,1,1,1,1,1,1,1, 0,0,0,0,0,0,0,0 };
    const __m256i mask_hi14 = _mm256_set1_epi16(-4);
    const __m256i cg_lo = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi16(mf_lo, 2), mask_hi14),
                                           _mm256_load_si256(reinterpret_cast<const __m256i *>(kGrpLo)));
    const __m256i cg_hi = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi16(mf_hi, 2), mask_hi14),
                                           _mm256_load_si256(reinterpret_cast<const __m256i *>(kGrpHi)));
    const __m256i cy = _mm256_max_epu16(cg_lo, cg_hi);
    const __m128i cx = _mm_max_epu16(_mm256_castsi256_si128(cy), _mm256_extracti128_si256(cy, 1));
    const uint32_t minp = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_minpos_epu16(_mm_xor_si128(cx, _mm_set1_epi16(-1)))));
    const uint32_t cg_win = 0xFFFFu ^ (minp & 0xFFFFu);
    const uint16_t best_c = static_cast<uint16_t>(cg_win >> 2u);
    const uint32_t l_first = ((3u - (cg_win & 3u)) << 3u) | ((minp >> 16u) & 7u);
    const __m256i mf_sel = ((l_first & 16u) == 0u) ? mf_lo : mf_hi;
    const uint32_t k_in_y = l_first & 15u;
    const __m128i half128 = ((k_in_y & 8u) != 0u)
        ? _mm256_extracti128_si256(mf_sel, 1)
        : _mm256_castsi256_si128(mf_sel);
    const uint32_t b_off = (k_in_y & 7u) * 2u;
    const __m128i shuf_lane = _mm_cvtsi32_si128(static_cast<int>(b_off | ((b_off + 1u) << 8u)));
    const uint32_t f_val = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi8(half128, shuf_lane))) & 0xFFFFu;
    const uint32_t m_first = 15u - (f_val & 15u);
    const uint32_t tr1 = ((m_first >> 1u) << 6u) | ((((m_first & 1u) << 2u) | (l_first >> 3u)) << 3u) | (l_first & 7u);

    const uint32_t a1 = (tr1 >> 6u) & 7u;
    const uint32_t b1i = (tr1 >> 3u) & 7u;
    const uint32_t g1 = a1 ^ b1i;
    const uint32_t t = tr1 & 7u;
    const uint32_t i0 = a1 * 8u + t;
    const uint32_t i1 = b1i * 8u + t;
    const uint32_t i2 = g1 * 8u + t;

    auto pick_b = [](uint32_t blk, uint32_t base_oct, uint64_t nm, uint64_t zm, uint32_t idx) noexcept -> uint32_t {
        const uint32_t mp = kTurynBlkCw24[blk * 256u + base_oct];
        const uint32_t mn = mp ^ kTurynBlkFullMask24[blk];
        const uint32_t lo = (mn < mp) ? mn : mp;
        const uint32_t sg = ((nm >> idx) & 1u) != 0u ? mn : mp;
        return ((zm >> idx) & 1u) != 0u ? lo : sg;
    };

    const uint32_t cw =
        pick_b(0u, static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[a1]),  neg0, zer0, i0) |
        pick_b(1u, static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[b1i]), neg1, zer1, i1) |
        pick_b(2u, static_cast<uint32_t>(kTurynTr8[t] ^ kTurynHr8[g1]),  neg2, zer2, i2);

    out_summary_u32[0] = cw;
    out_summary_u32[1] = tr1;
    out_summary_u32[2] = 0u;
    out_summary_u32[3] = 1u;
    out_metrics_s32[0] = static_cast<int32_t>(best_c);
    out_metrics_s32[1] = 0;
}

[[maybe_unused]] __attribute__((noinline)) static int32_t turyn_avx2_wide32_key(
    const int16_t *llr_q8_24,
    int32_t *out_w3x64) noexcept {
    using namespace golay_kern;

    for (uint32_t blk = 0u; blk < 3u; ++blk) {
        __m256i r[8];
        for (uint32_t u = 0u; u < 8u; ++u) {
            const __m256i v = _mm256_set1_epi32(
                static_cast<int32_t>(llr_q8_24[kTurynWireIdx24[blk * 8u + u]]));
            const __m256i m = _mm256_loadu_si256(
                reinterpret_cast<const __m256i *>(kTurynTNegMask64 + u * 8u));
            r[u] = _mm256_sub_epi32(_mm256_xor_si256(v, m), m);
        }

        const __m256i s1_0 = _mm256_add_epi32(r[0], r[1]), s1_1 = _mm256_sub_epi32(r[0], r[1]);
        const __m256i s1_2 = _mm256_add_epi32(r[2], r[3]), s1_3 = _mm256_sub_epi32(r[2], r[3]);
        const __m256i s1_4 = _mm256_add_epi32(r[4], r[5]), s1_5 = _mm256_sub_epi32(r[4], r[5]);
        const __m256i s1_6 = _mm256_add_epi32(r[6], r[7]), s1_7 = _mm256_sub_epi32(r[6], r[7]);

        const __m256i s2_0 = _mm256_add_epi32(s1_0, s1_2), s2_1 = _mm256_add_epi32(s1_1, s1_3);
        const __m256i s2_2 = _mm256_sub_epi32(s1_0, s1_2), s2_3 = _mm256_sub_epi32(s1_1, s1_3);
        const __m256i s2_4 = _mm256_add_epi32(s1_4, s1_6), s2_5 = _mm256_add_epi32(s1_5, s1_7);
        const __m256i s2_6 = _mm256_sub_epi32(s1_4, s1_6), s2_7 = _mm256_sub_epi32(s1_5, s1_7);

        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w3x64 + blk * 64u + 0u * 8u), _mm256_add_epi32(s2_0, s2_4));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w3x64 + blk * 64u + 1u * 8u), _mm256_add_epi32(s2_1, s2_5));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w3x64 + blk * 64u + 2u * 8u), _mm256_add_epi32(s2_2, s2_6));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w3x64 + blk * 64u + 3u * 8u), _mm256_add_epi32(s2_3, s2_7));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w3x64 + blk * 64u + 4u * 8u), _mm256_sub_epi32(s2_0, s2_4));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w3x64 + blk * 64u + 5u * 8u), _mm256_sub_epi32(s2_1, s2_5));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w3x64 + blk * 64u + 6u * 8u), _mm256_sub_epi32(s2_2, s2_6));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_w3x64 + blk * 64u + 7u * 8u), _mm256_sub_epi32(s2_3, s2_7));
    }

    const __m256i t_prio = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(kTurynTPrioBase));
    __m256i best1 = _mm256_set1_epi32(-1);
    for (uint32_t a = 0u; a < 8u; ++a) {
        const __m256i va = _mm256_add_epi32(
            _mm256_slli_epi32(_mm256_abs_epi32(_mm256_loadu_si256(
                reinterpret_cast<const __m256i *>(out_w3x64 + 0u * 64u + a * 8u))), 10),
            _mm256_sub_epi32(t_prio, _mm256_set1_epi32(static_cast<int32_t>(a << 1u))));
        for (uint32_t b = 0u; b < 8u; ++b) {
            const __m256i vb = _mm256_sub_epi32(
                _mm256_slli_epi32(_mm256_abs_epi32(_mm256_loadu_si256(
                    reinterpret_cast<const __m256i *>(out_w3x64 + 1u * 64u + b * 8u))), 10),
                _mm256_set1_epi32(kTurynBPrioSub[b]));
            const __m256i vc = _mm256_slli_epi32(_mm256_abs_epi32(_mm256_loadu_si256(
                reinterpret_cast<const __m256i *>(out_w3x64 + 2u * 64u + (a ^ b) * 8u))), 10);
            best1 = _mm256_max_epi32(best1, _mm256_add_epi32(_mm256_add_epi32(va, vb), vc));
        }
    }

    best1 = _mm256_max_epi32(best1, _mm256_permute2x128_si256(best1, best1, 0x01));
    best1 = _mm256_max_epi32(best1, _mm256_shuffle_epi32(best1, 0x4E));
    best1 = _mm256_max_epi32(best1, _mm256_shuffle_epi32(best1, 0xB1));
    return _mm256_cvtsi256_si32(best1);
}

[[maybe_unused]] static inline void syndrome_acs_avx2_core(
    uint32_t n_steps,
    const uint8_t *order,
    const uint8_t *step_ops,
    const uint16_t *step_cur_sz,
    const uint16_t *step_nxt_sz,
    const uint16_t *step_delta,
    const uint16_t *bridge_src0,
    const uint16_t *bridge_src1,
    const uint32_t *cut_offsets,
    const int16_t *llr_q8,
    int32_t *fwd_layers,
    uint8_t *survivors,
    uint8_t *out_bits_wire,
    int32_t *out_best_disagree_q8,
    uint8_t *out_second_bits_wire,
    int64_t *out_second_disagree_q8) noexcept {
    using namespace golay_kern;
    const __m256i iota8 = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    const __m256i one32 = _mm256_set1_epi32(1);
    fwd_layers[0] = 0;

    for (uint32_t t = 0u; t < n_steps; ++t) {
        const int32_t ell = static_cast<int32_t>(llr_q8[order[t]]);
        const int32_t c0 = (ell < 0) ? -ell : 0;
        const int32_t c1 = (ell > 0) ? ell : 0;
        const __m256i vc0 = _mm256_set1_epi32(c0);
        const __m256i vc1 = _mm256_set1_epi32(c1);
        const int32_t *cur = fwd_layers + cut_offsets[t];
        int32_t *nxt = fwd_layers + cut_offsets[t + 1u];
        uint8_t *surv = survivors + cut_offsets[t + 1u];
        const uint8_t op = step_ops[t];
        const uint32_t cur_sz = step_cur_sz[t];
        const uint32_t nxt_sz = step_nxt_sz[t];

        if (op == 0u) {
            uint32_t i = 0u;
            const uint64_t z8 = 0ULL;
            const uint64_t o8 = 0x0101010101010101ULL;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; i + 8u <= cur_sz; i += 8u) {
                const __m256i v = _mm256_load_si256(reinterpret_cast<const __m256i *>(cur + i));
                _mm256_store_si256(reinterpret_cast<__m256i *>(nxt + i), _mm256_add_epi32(v, vc0));
                memcpy(surv + i, &z8, 8u);
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(nxt + cur_sz + i), _mm256_add_epi32(v, vc1));
                memcpy(surv + cur_sz + i, &o8, 8u);
            }
            scalar_acs_expand_range(cur, nxt, surv, i, cur_sz, c0, c1);
        } else if (op == 1u) {
            const uint32_t delta = step_delta[t];
            if (nxt_sz < 8u) {
                scalar_acs_stay_range(cur, nxt, surv, 0u, nxt_sz, delta, c0, c1);
            } else {
                const uint32_t vec_xor = delta & ~7u;
                const __m256i perm = _mm256_xor_si256(iota8, _mm256_set1_epi32(static_cast<int32_t>(delta & 7u)));
                #if defined(__clang__)
                #pragma clang loop unroll(disable)
                #endif
                for (uint32_t i = 0u; i < nxt_sz; i += 8u) {
                    const __m256i v0 = _mm256_add_epi32(_mm256_load_si256(reinterpret_cast<const __m256i *>(cur + i)), vc0);
                    const __m256i raw1 = _mm256_load_si256(reinterpret_cast<const __m256i *>(cur + (i ^ vec_xor)));
                    const __m256i lane_word_1 = _mm256_add_epi32(_mm256_permutevar8x32_epi32(raw1, perm), vc1);
                    const __m256i gt = _mm256_cmpgt_epi32(v0, lane_word_1);
                    const __m256i mn = _mm256_min_epi32(v0, lane_word_1);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(nxt + i), mn);
                    const __m256i b32 = _mm256_and_si256(gt, one32);
                    const __m128i p16 = _mm_packs_epi32(_mm256_castsi256_si128(b32), _mm256_extracti128_si256(b32, 1));
                    const __m128i p8 = _mm_packus_epi16(p16, p16);
                    _mm_storel_epi64(reinterpret_cast<__m128i *>(surv + i), p8);
                }
            }
        } else if (op == 2u) {
            uint32_t i = 0u;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; i + 8u <= nxt_sz; i += 8u) {
                const __m256i v0 = _mm256_add_epi32(_mm256_load_si256(reinterpret_cast<const __m256i *>(cur + i)), vc0);
                const __m256i lane_word_1 = _mm256_add_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(cur + nxt_sz + i)), vc1);
                const __m256i gt = _mm256_cmpgt_epi32(v0, lane_word_1);
                const __m256i mn = _mm256_min_epi32(v0, lane_word_1);
                _mm256_store_si256(reinterpret_cast<__m256i *>(nxt + i), mn);
                const __m256i b32 = _mm256_and_si256(gt, one32);
                const __m128i p16 = _mm_packs_epi32(_mm256_castsi256_si128(b32), _mm256_extracti128_si256(b32, 1));
                const __m128i p8 = _mm_packus_epi16(p16, p16);
                _mm_storel_epi64(reinterpret_cast<__m128i *>(surv + i), p8);
            }
            scalar_acs_contract_range(cur, nxt, surv, i, nxt_sz, c0, c1);
        } else {
            scalar_acs_bridge(cur, nxt, surv, nxt_sz, bridge_src0, bridge_src1, c0, c1);
        }
    }

    traceback_syndrome_acs(
        n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
        bridge_src0, bridge_src1, cut_offsets, fwd_layers, survivors,
        out_bits_wire, out_best_disagree_q8);
    if (out_second_bits_wire != nullptr && out_second_disagree_q8 != nullptr) {
        find_trellis_runner_up_s32(
            n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
            bridge_src0, bridge_src1, cut_offsets, llr_q8, fwd_layers, survivors,
            out_bits_wire, *out_best_disagree_q8, out_second_bits_wire, out_second_disagree_q8);
    }
}

struct TurynPrioTable512 {
    alignas(32) int32_t prio[512];
};

static consteval TurynPrioTable512 make_turyn_prio512() noexcept {
    TurynPrioTable512 tbl{};
    for (uint32_t a = 0u; a < 8u; ++a) {
        for (uint32_t b = 0u; b < 8u; ++b) {
            for (uint32_t t = 0u; t < 8u; ++t) {
                const uint32_t l = ((b & 3u) << 3u) | t;
                const uint32_t m = (a << 1u) | (b >> 2u);
                tbl.prio[(a << 6u) | (b << 3u) | t] =
                    static_cast<int32_t>(((31u - l) << 4u) | (15u - m));
            }
        }
    }
    return tbl;
}

alignas(32) static constexpr TurynPrioTable512 kTurynPrio512 = make_turyn_prio512();

[[maybe_unused]] static inline void turyn_runner_up_ymm(
    int32_t *w3x64,
    uint32_t summary_flag16,
    uint32_t cw0_in,
    uint32_t tr_win,
    int32_t corr0,
    uint32_t *out_cw0,
    uint32_t *out_cw1,
    int32_t *out_corr1) noexcept {
    using namespace golay_kern;
    if (summary_flag16 != 0u) {
        const int16_t *w16 = reinterpret_cast<const int16_t *>(w3x64);
        for (int k = 23; k >= 0; --k) {
            const __m128i s16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + k * 8));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(w3x64 + k * 8), _mm256_cvtepi16_epi32(s16));
        }
    }

    alignas(32) int32_t ab_rows[64];
    alignas(32) int32_t ac_rows[64];
    for (uint32_t r = 0u; r < 8u; ++r) {
        _mm256_store_si256(reinterpret_cast<__m256i *>(ab_rows + r * 8u),
                           _mm256_abs_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(w3x64 + 64u + r * 8u))));
        _mm256_store_si256(reinterpret_cast<__m256i *>(ac_rows + r * 8u),
                           _mm256_abs_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(w3x64 + 128u + r * 8u))));
    }

    alignas(32) int32_t keys[512];
    for (uint32_t a = 0u; a < 8u; ++a) {
        const __m256i va = _mm256_abs_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(w3x64 + a * 8u)));
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t off = (a << 6u) | (b << 3u);
            const __m256i vb = _mm256_load_si256(reinterpret_cast<const __m256i *>(ab_rows + b * 8u));
            const __m256i vc = _mm256_load_si256(reinterpret_cast<const __m256i *>(ac_rows + ((a ^ b) * 8u)));
            const __m256i c_sum = _mm256_add_epi32(_mm256_add_epi32(va, vb), vc);
            const __m256i pr = _mm256_load_si256(reinterpret_cast<const __m256i *>(kTurynPrio512.prio + off));
            _mm256_store_si256(reinterpret_cast<__m256i *>(keys + off),
                               _mm256_or_si256(_mm256_slli_epi32(c_sum, 10), pr));
        }
    }

    tr_win &= 511u;
    keys[tr_win] = -1;

    __m256i best_vec = _mm256_set1_epi32(-1);
    for (uint32_t i = 0u; i < 512u; i += 8u) {
        best_vec = _mm256_max_epi32(best_vec, _mm256_load_si256(reinterpret_cast<const __m256i *>(keys + i)));
    }
    __m128i h = _mm_max_epi32(_mm256_castsi256_si128(best_vec), _mm256_extracti128_si256(best_vec, 1));
    h = _mm_max_epi32(h, _mm_shuffle_epi32(h, 0x4E));
    h = _mm_max_epi32(h, _mm_shuffle_epi32(h, 0xB1));
    const int32_t best_other_key = _mm_cvtsi128_si32(h);
    const int32_t max_other_c = static_cast<int32_t>(static_cast<uint32_t>(best_other_key) >> 10u);

    if (max_other_c == corr0) {
        const uint64_t pair = resolve_turyn_tie_scan(w3x64, corr0);
        *out_cw0 = static_cast<uint32_t>(pair & 0xFFFFFFFFULL);
        *out_cw1 = static_cast<uint32_t>(pair >> 32u);
        *out_corr1 = corr0;
        return;
    }

    *out_cw0 = cw0_in;
    const uint32_t a1 = (tr_win >> 6u) & 7u;
    const uint32_t b1 = (tr_win >> 3u) & 7u;
    const uint32_t g1 = a1 ^ b1;
    const uint32_t t1 = tr_win & 7u;
    const int32_t w0 = w3x64[0u * 64u + a1 * 8u + t1];
    const int32_t abs0 = (w0 < 0) ? -w0 : w0;
    const int32_t abs1 = ab_rows[b1 * 8u + t1];
    const int32_t abs2 = ac_rows[g1 * 8u + t1];
    int32_t min_abs = (abs0 < abs1) ? abs0 : abs1;
    if (abs2 < min_abs) {
        min_abs = abs2;
    }
    const int32_t intra_c2 = corr0 - 2 * min_abs;
    const uint32_t ca0 = (abs0 == min_abs) ? (cw0_in ^ kTurynBlkFullMask24[0]) : 0xFFFFFFFFu;
    const uint32_t ca1 = (abs1 == min_abs) ? (cw0_in ^ kTurynBlkFullMask24[1]) : 0xFFFFFFFFu;
    const uint32_t ca2 = (abs2 == min_abs) ? (cw0_in ^ kTurynBlkFullMask24[2]) : 0xFFFFFFFFu;
    uint32_t intra_cw = (ca0 < ca1) ? ca0 : ca1;
    intra_cw = (ca2 < intra_cw) ? ca2 : intra_cw;

    if (intra_c2 > max_other_c) {
        *out_corr1 = intra_c2;
        *out_cw1 = intra_cw;
        return;
    }

    const uint32_t tr_other = turyn_tr_from_prio9(static_cast<uint32_t>(best_other_key) & 511u);
    const uint32_t best_other_cw = best_cw_for_triple_scalar(w3x64, tr_other);
    if (max_other_c > intra_c2) {
        *out_corr1 = max_other_c;
        *out_cw1 = best_other_cw;
    } else {
        *out_corr1 = intra_c2;
        *out_cw1 = (best_other_cw < intra_cw) ? best_other_cw : intra_cw;
    }
}


[[maybe_unused]] static inline int32_t p25_nid_propose_avx2_core(
    const int16_t *llr_q8_64,
    int32_t *scratch_tbin384,
    int32_t *out_nested_scores,
    int32_t *out_bmax_256) noexcept {
    const int32_t sum_abs = golay_kern::prep_p25_tbin(llr_q8_64, scratch_tbin384, true);
    if (__builtin_expect(sum_abs > 32767, 0)) {
        const int32_t (*tbin)[16] = reinterpret_cast<const int32_t (*)[16]>(scratch_tbin384);
        int32_t c0_s32[7];
        for (uint32_t di = 0u; di < 7u; ++di) {
            c0_s32[di] = golay_kern::p25_duid_zero_bias(llr_q8_64, di);
        }
        auto load_bin8_s32 = [&](uint32_t g, uint8_t dm_g, uint32_t b) noexcept -> __m256i {
            const __m256i idx8 = _mm256_xor_si256(
                _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(bobcat::golay::kP25Nested.v_mask_u8[g] + b))),
                _mm256_set1_epi32(static_cast<int32_t>(dm_g)));
            return _mm256_i32gather_epi32(tbin[g], idx8, 4);
        };
        auto fwht4_32 = [](__m256i &x0, __m256i &x1, __m256i &x2, __m256i &x3) noexcept {
            const __m256i s0 = _mm256_add_epi32(x0, x1), d0 = _mm256_sub_epi32(x0, x1);
            const __m256i s1 = _mm256_add_epi32(x2, x3), d1 = _mm256_sub_epi32(x2, x3);
            x0 = _mm256_add_epi32(s0, s1); x1 = _mm256_add_epi32(d0, d1);
            x2 = _mm256_sub_epi32(s0, s1); x3 = _mm256_sub_epi32(d0, d1);
        };
        for (uint32_t b = 0u; b < 256u; b += 8u) {
            __m256i bmax_v = _mm256_set1_epi32(-0x3fffffff);
            for (uint32_t di = 0u; di < 7u; ++di) {
                const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];
                int32_t *dst_di = out_nested_scores + di * 4096u + b;
                {
                    __m256i x0 = _mm256_set1_epi32(c0_s32[di]);
                    __m256i x1 = load_bin8_s32(1u, dm[1], b);
                    __m256i x2 = load_bin8_s32(2u, dm[2], b);
                    __m256i x3 = load_bin8_s32(3u, dm[3], b);
                    fwht4_32(x0, x1, x2, x3);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 0u * 256u), x0);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 1u * 256u), x1);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 2u * 256u), x2);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 3u * 256u), x3);
                }
                {
                    __m256i x0 = load_bin8_s32(4u, dm[4], b);
                    __m256i x1 = load_bin8_s32(5u, dm[5], b);
                    __m256i x2 = load_bin8_s32(6u, dm[6], b);
                    __m256i x3 = load_bin8_s32(7u, dm[7], b);
                    fwht4_32(x0, x1, x2, x3);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 4u * 256u), x0);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 5u * 256u), x1);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 6u * 256u), x2);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 7u * 256u), x3);
                }
                {
                    __m256i x0 = load_bin8_s32(8u, dm[8], b);
                    __m256i x1 = load_bin8_s32(9u, dm[9], b);
                    __m256i x2 = load_bin8_s32(10u, dm[10], b);
                    __m256i x3 = load_bin8_s32(11u, dm[11], b);
                    fwht4_32(x0, x1, x2, x3);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 8u * 256u), x0);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 9u * 256u), x1);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 10u * 256u), x2);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + 11u * 256u), x3);
                }
                __m256i q3_0 = load_bin8_s32(12u, dm[12], b);
                __m256i q3_1 = load_bin8_s32(13u, dm[13], b);
                __m256i q3_2 = load_bin8_s32(14u, dm[14], b);
                __m256i q3_3 = load_bin8_s32(15u, dm[15], b);
                fwht4_32(q3_0, q3_1, q3_2, q3_3);
                #define AVX2_S32_COL(R, Q3R) do {                     __m256i c0_ = _mm256_load_si256(reinterpret_cast<const __m256i *>(dst_di + (0u + (R)) * 256u));                     __m256i c1_ = _mm256_load_si256(reinterpret_cast<const __m256i *>(dst_di + (4u + (R)) * 256u));                     __m256i c2_ = _mm256_load_si256(reinterpret_cast<const __m256i *>(dst_di + (8u + (R)) * 256u));                     __m256i c3_ = (Q3R);                     fwht4_32(c0_, c1_, c2_, c3_);                     _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + (0u + (R)) * 256u), c0_);                     _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + (4u + (R)) * 256u), c1_);                     _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + (8u + (R)) * 256u), c2_);                     _mm256_store_si256(reinterpret_cast<__m256i *>(dst_di + (12u + (R)) * 256u), c3_);                     if (out_bmax_256 != nullptr) {                         bmax_v = _mm256_max_epi32(bmax_v, _mm256_max_epi32(_mm256_max_epi32(c0_, c1_), _mm256_max_epi32(c2_, c3_)));                     }                 } while (0)
                AVX2_S32_COL(0u, q3_0); AVX2_S32_COL(1u, q3_1); AVX2_S32_COL(2u, q3_2); AVX2_S32_COL(3u, q3_3);
                #undef AVX2_S32_COL
            }
            if (out_bmax_256 != nullptr) {
                _mm256_store_si256(reinterpret_cast<__m256i *>(out_bmax_256 + b), bmax_v);
            }
        }
        return sum_abs;
    }

    int16_t c0_di[7];
    for (uint32_t di = 0u; di < 7u; ++di) {
        c0_di[di] = static_cast<int16_t>(golay_kern::p25_duid_zero_bias(llr_q8_64, di));
    }

    const uint8_t (*lohi)[32] = reinterpret_cast<const uint8_t (*)[32]>(scratch_tbin384 + 256);
    __m256i *s1_buf = reinterpret_cast<__m256i *>(scratch_tbin384);

    auto load_bin16 = [&](uint32_t g, uint8_t dm_g, uint32_t b) noexcept -> __m256i {
        const __m128i raw16 = _mm_xor_si128(
            _mm_load_si128(reinterpret_cast<const __m128i *>(bobcat::golay::kP25Nested.v_mask_u8[g] + b)),
            _mm_set1_epi8(static_cast<char>(dm_g)));
        const __m256i idx256 = _mm256_permute4x64_epi64(_mm256_castsi128_si256(raw16), 0x50);
        const __m256i t_lo = _mm256_broadcastsi128_si256(
            _mm_load_si128(reinterpret_cast<const __m128i *>(lohi[g] + 0)));
        const __m256i t_hi = _mm256_broadcastsi128_si256(
            _mm_load_si128(reinterpret_cast<const __m128i *>(lohi[g] + 16)));
        const __m256i lo = _mm256_shuffle_epi8(t_lo, idx256);
        const __m256i hi = _mm256_shuffle_epi8(t_hi, idx256);
        return _mm256_unpacklo_epi8(lo, hi);
    };

    auto fwht4_16 = [](__m256i &x0, __m256i &x1, __m256i &x2, __m256i &x3) noexcept {
        const __m256i s0 = _mm256_add_epi16(x0, x1);
        const __m256i d0 = _mm256_sub_epi16(x0, x1);
        const __m256i s1 = _mm256_add_epi16(x2, x3);
        const __m256i d1 = _mm256_sub_epi16(x2, x3);
        x0 = _mm256_add_epi16(s0, s1);
        x1 = _mm256_add_epi16(d0, d1);
        x2 = _mm256_sub_epi16(s0, s1);
        x3 = _mm256_sub_epi16(d0, d1);
    };

    auto store_widen16 = [](int32_t *dst, __m256i v) noexcept {
        const __m256i lo32 = _mm256_cvtepi16_epi32(_mm256_castsi256_si128(v));
        const __m256i hi32 = _mm256_cvtepi16_epi32(_mm256_extracti128_si256(v, 1));
        _mm256_store_si256(reinterpret_cast<__m256i *>(dst + 0), lo32);
        _mm256_store_si256(reinterpret_cast<__m256i *>(dst + 8), hi32);
    };

    for (uint32_t b = 0u; b < 256u; b += 16u) {
        __m256i bmax_v = _mm256_set1_epi16(-32768);
        for (uint32_t di = 0u; di < 7u; ++di) {
            const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];
            int32_t *dst_di = out_nested_scores + di * 4096u + b;

            {
                __m256i x0 = _mm256_set1_epi16(c0_di[di]);
                __m256i x1 = load_bin16(1u, dm[1], b);
                __m256i x2 = load_bin16(2u, dm[2], b);
                __m256i x3 = load_bin16(3u, dm[3], b);
                fwht4_16(x0, x1, x2, x3);
                _mm256_store_si256(s1_buf + 0, x0);
                _mm256_store_si256(s1_buf + 1, x1);
                _mm256_store_si256(s1_buf + 2, x2);
                _mm256_store_si256(s1_buf + 3, x3);
            }
            {
                __m256i x0 = load_bin16(4u, dm[4], b);
                __m256i x1 = load_bin16(5u, dm[5], b);
                __m256i x2 = load_bin16(6u, dm[6], b);
                __m256i x3 = load_bin16(7u, dm[7], b);
                fwht4_16(x0, x1, x2, x3);
                _mm256_store_si256(s1_buf + 4, x0);
                _mm256_store_si256(s1_buf + 5, x1);
                _mm256_store_si256(s1_buf + 6, x2);
                _mm256_store_si256(s1_buf + 7, x3);
            }
            {
                __m256i x0 = load_bin16(8u, dm[8], b);
                __m256i x1 = load_bin16(9u, dm[9], b);
                __m256i x2 = load_bin16(10u, dm[10], b);
                __m256i x3 = load_bin16(11u, dm[11], b);
                fwht4_16(x0, x1, x2, x3);
                _mm256_store_si256(s1_buf + 8, x0);
                _mm256_store_si256(s1_buf + 9, x1);
                _mm256_store_si256(s1_buf + 10, x2);
                _mm256_store_si256(s1_buf + 11, x3);
            }

            __m256i q3_0 = load_bin16(12u, dm[12], b);
            __m256i q3_1 = load_bin16(13u, dm[13], b);
            __m256i q3_2 = load_bin16(14u, dm[14], b);
            __m256i q3_3 = load_bin16(15u, dm[15], b);
            fwht4_16(q3_0, q3_1, q3_2, q3_3);

            #define AVX2_STAGE2_COL(R, Q3R) do {                 __m256i c0_ = _mm256_load_si256(s1_buf + 0 + (R));                 __m256i c1_ = _mm256_load_si256(s1_buf + 4 + (R));                 __m256i c2_ = _mm256_load_si256(s1_buf + 8 + (R));                 __m256i c3_ = (Q3R);                 fwht4_16(c0_, c1_, c2_, c3_);                 store_widen16(dst_di + (0u + (R)) * 256u, c0_);                 store_widen16(dst_di + (4u + (R)) * 256u, c1_);                 store_widen16(dst_di + (8u + (R)) * 256u, c2_);                 store_widen16(dst_di + (12u + (R)) * 256u, c3_);                 if (out_bmax_256 != nullptr) {                     const __m256i m01_ = _mm256_max_epi16(c0_, c1_);                     const __m256i m23_ = _mm256_max_epi16(c2_, c3_);                     bmax_v = _mm256_max_epi16(bmax_v, _mm256_max_epi16(m01_, m23_));                 }             } while (0)
            AVX2_STAGE2_COL(0u, q3_0);
            AVX2_STAGE2_COL(1u, q3_1);
            AVX2_STAGE2_COL(2u, q3_2);
            AVX2_STAGE2_COL(3u, q3_3);
            #undef AVX2_STAGE2_COL
        }
        if (out_bmax_256 != nullptr) {
            store_widen16(out_bmax_256 + b, bmax_v);
        }
    }
    return sum_abs;
}

[[maybe_unused]] static inline uint64_t avx2_turyn_part512(
    const int32_t *lblk,
    int32_t h_anchor) noexcept {
    const __m256i vh = _mm256_set1_epi32(h_anchor);
    const __m256i m15 = _mm256_set1_epi32(15);
    const __m256i mask_hi24 = _mm256_set1_epi32(static_cast<int32_t>(0xFFFFFF00u));
    const __m256i m4095 = _mm256_set1_epi32(4095);
    const __m256i v2778 = _mm256_set1_epi32(2778);
    const __m256i v65536 = _mm256_set1_epi32(65536);
    const __m256i v7 = _mm256_set1_epi32(7);
    const __m256i lut_lo = _mm256_broadcastsi128_si256(
        _mm_load_si128(reinterpret_cast<const __m128i *>(golay_kern::kTurynBlockExpCLo)));
    const __m256i lut_hi = _mm256_broadcastsi128_si256(
        _mm_load_si128(reinterpret_cast<const __m128i *>(golay_kern::kTurynBlockExpCHi)));

    __m256i acc = _mm256_setzero_si256();
    for (uint32_t a = 0u; a < 8u; ++a) {
        const __m256i la_v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lblk + a * 8u));
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t c = a ^ b;
            const __m256i lb_v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lblk + 64u + b * 8u));
            const __m256i lc_v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lblk + 128u + c * 8u));

            const __m256i t_sum = _mm256_add_epi32(_mm256_add_epi32(la_v, lb_v), lc_v);
            const __m256i d = _mm256_sub_epi32(vh, t_sum);
            const __m256i q = _mm256_srli_epi32(d, 16);
            const __m256i idx_a = _mm256_or_si256(_mm256_and_si256(_mm256_srli_epi32(d, 12), m15), mask_hi24);
            const __m256i r = _mm256_and_si256(d, m4095);
            const __m256i f_r = _mm256_sub_epi32(v65536, _mm256_srli_epi32(_mm256_mullo_epi32(r, v2778), 12));
            const __m256i c_lo = _mm256_shuffle_epi8(lut_lo, idx_a);
            const __m256i c_hi = _mm256_slli_epi32(_mm256_shuffle_epi8(lut_hi, idx_a), 8);
            const __m256i p_d = _mm256_mullo_epi32(_mm256_or_si256(c_lo, c_hi), f_r);
            const __m256i term = _mm256_srlv_epi32(p_d, _mm256_add_epi32(q, v7));
            acc = _mm256_add_epi32(acc, term);
        }
    }
    uint32_t lanes[8];
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(lanes), acc);
    uint64_t sum_y = 512ULL;
    for (uint32_t i = 0u; i < 8u; ++i) {
        sum_y += lanes[i];
    }
    return sum_y;
}

} // namespace BOBCAT_GOLAY_AVX2_NS
namespace golay_avx2 = BOBCAT_GOLAY_AVX2_NS;

#endif // BOBCAT_GOLAY_SHORT_KERNELS_AVX2_COMMON_HPP
