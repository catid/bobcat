#ifndef BOBCAT_VERIFY_KERNELS_AVX2_COMMON_HPP
#define BOBCAT_VERIFY_KERNELS_AVX2_COMMON_HPP

#include <immintrin.h>

namespace bobcat::BOBCAT_VERIFY_AVX2_NS {

[[maybe_unused]] static inline __m256i rne_shr_u64(__m256i prod, uint32_t shift) noexcept {
    const __m256i half_m1 = _mm256_set1_epi64x(static_cast<int64_t>((uint64_t{1} << (shift - 1u)) - 1u));
    const __m256i one64 = _mm256_set1_epi64x(1);
    const __m128i sh = _mm_cvtsi32_si128(static_cast<int>(shift));
    const __m256i odd = _mm256_and_si256(_mm256_srl_epi64(prod, sh), one64);
    const __m256i biased = _mm256_add_epi64(_mm256_add_epi64(prod, half_m1), odd);
    return _mm256_srl_epi64(biased, sh);
}

[[maybe_unused]] static inline __m256i scale16_u16_to_s16(
    __m256i abs_u16, __m256i sign_s16, uint32_t mult_u32, uint32_t shift,
    int32_t sat_lim, uint32_t *clamped) noexcept {
    const __m256i zero = _mm256_setzero_si256();
    const __m256i mult64 = _mm256_set1_epi64x(static_cast<int64_t>(mult_u32));
    const __m256i lim32 = _mm256_set1_epi32(sat_lim);
    const __m256i hi_mask = _mm256_set1_epi64x(static_cast<int64_t>(0xFFFFFFFFFFFF0000ULL));
    const __m256i shuf_pack32 = _mm256_setr_epi8(
        0, 1, 2, 3, 8, 9, 10, 11, -1, -1, -1, -1, -1, -1, -1, -1,
        0, 1, 2, 3, 8, 9, 10, 11, -1, -1, -1, -1, -1, -1, -1, -1);

    // Per 128-bit lane: unpacklo gives indices (0..3) and (8..11), unpackhi gives (4..7) and (12..15)
    const __m256i u32_lo = _mm256_unpacklo_epi16(abs_u16, zero);
    const __m256i u32_hi = _mm256_unpackhi_epi16(abs_u16, zero);

    (void)hi_mask;
    const __m256i cap64 = _mm256_set1_epi64x(65536);
    __m256i p_lo_ev = rne_shr_u64(_mm256_mul_epu32(u32_lo, mult64), shift);
    __m256i p_lo_od = rne_shr_u64(_mm256_mul_epu32(_mm256_srli_si256(u32_lo, 4), mult64), shift);
    __m256i p_hi_ev = rne_shr_u64(_mm256_mul_epu32(u32_hi, mult64), shift);
    __m256i p_hi_od = rne_shr_u64(_mm256_mul_epu32(_mm256_srli_si256(u32_hi, 4), mult64), shift);

    // Clamp each 64-bit lane independently to 65536 before 32-bit pack so an overflowing lane
    // never wraps modulo 2^32 and never corrupts neighboring lanes in the same vector.
    p_lo_ev = _mm256_blendv_epi8(p_lo_ev, cap64, _mm256_cmpgt_epi64(p_lo_ev, cap64));
    p_lo_od = _mm256_blendv_epi8(p_lo_od, cap64, _mm256_cmpgt_epi64(p_lo_od, cap64));
    p_hi_ev = _mm256_blendv_epi8(p_hi_ev, cap64, _mm256_cmpgt_epi64(p_hi_ev, cap64));
    p_hi_od = _mm256_blendv_epi8(p_hi_od, cap64, _mm256_cmpgt_epi64(p_hi_od, cap64));

    __m256i q_lo = _mm256_unpacklo_epi32(
        _mm256_shuffle_epi8(p_lo_ev, shuf_pack32),
        _mm256_shuffle_epi8(p_lo_od, shuf_pack32));
    __m256i q_hi = _mm256_unpacklo_epi32(
        _mm256_shuffle_epi8(p_hi_ev, shuf_pack32),
        _mm256_shuffle_epi8(p_hi_od, shuf_pack32));

    const __m256i gt_lo = _mm256_cmpgt_epi32(q_lo, lim32);
    const __m256i gt_hi = _mm256_cmpgt_epi32(q_hi, lim32);
    if ((_mm256_movemask_epi8(gt_lo) | _mm256_movemask_epi8(gt_hi)) != 0) {
        if (clamped != nullptr) {
            *clamped = 1u;
        }
        q_lo = _mm256_blendv_epi8(q_lo, lim32, gt_lo);
        q_hi = _mm256_blendv_epi8(q_hi, lim32, gt_hi);
    }

    const __m256i sat16 = _mm256_packs_epi32(q_lo, q_hi);
    return _mm256_sign_epi16(sat16, sign_s16);
}

[[maybe_unused]] static inline void normalize_avx2_core(
    const void *src, size_t count, uint32_t op_mode, uint32_t param_u32,
    void *dst, uint32_t *out_clamped) noexcept {
    uint32_t clamped = 0u;
    size_t i = 0u;

    if (op_mode == 0u) {
        const int8_t *in8 = static_cast<const int8_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const __m256i min8_16 = _mm256_set1_epi16(-128);
        for (; i + 16u <= count; i += 16u) {
            const __m128i raw8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in8 + i));
            __m256i v16 = _mm256_cvtepi8_epi16(raw8);
            const __m256i is_min = _mm256_cmpeq_epi16(v16, min8_16);
            if (_mm256_movemask_epi8(is_min) != 0) {
                clamped = 1u;
                v16 = _mm256_sub_epi16(v16, is_min);
            }
            const __m256i promoted = _mm256_slli_epi16(v16, 5);
            const __m256i abs16 = _mm256_abs_epi16(promoted);
            const __m256i res = scale16_u16_to_s16(abs16, promoted, param_u32, 16u, 32767, &clamped);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), res);
        }
    } else if (op_mode == 1u) {
        const int16_t *in16 = static_cast<const int16_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const __m256i min16 = _mm256_set1_epi16(-32768);
        if (param_u32 == 65536u) {
            for (; i + 16u <= count; i += 16u) {
                __m256i v16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in16 + i));
                const __m256i is_min = _mm256_cmpeq_epi16(v16, min16);
                if (_mm256_movemask_epi8(is_min) != 0) {
                    clamped = 1u;
                    v16 = _mm256_sub_epi16(v16, is_min);
                }
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), v16);
            }
            for (; i < count; ++i) {
                int16_t v = in16[i];
                if (v == static_cast<int16_t>(-32768)) {
                    v = static_cast<int16_t>(-32767);
                    clamped = 1u;
                }
                out16[i] = v;
            }
            *out_clamped = clamped;
            return;
        }
        for (; i + 16u <= count; i += 16u) {
            __m256i v16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in16 + i));
            const __m256i is_min = _mm256_cmpeq_epi16(v16, min16);
            if (_mm256_movemask_epi8(is_min) != 0) {
                clamped = 1u;
                v16 = _mm256_sub_epi16(v16, is_min);
            }
            const __m256i abs16 = _mm256_abs_epi16(v16);
            const __m256i res = scale16_u16_to_s16(abs16, v16, param_u32, 16u, 32767, &clamped);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), res);
        }
    } else if (op_mode == 2u || op_mode == 3u) {
        uint32_t k_log2 = 0u;
        if (bobcat::verify_kern::is_pow2_u32(param_u32, &k_log2)) {
            const int16_t *in16 = static_cast<const int16_t *>(src);
            const uint32_t shift = k_log2 + ((op_mode == 2u) ? 18u : 13u);
            const int32_t sat_lim = (op_mode == 2u) ? 127 : 32767;
            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 16u <= count; i += 16u) {
                    const __m256i v16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in16 + i));
                    const __m256i abs16 = _mm256_abs_epi16(v16);
                    const __m256i res = scale16_u16_to_s16(
                        abs16, v16, static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30),
                        shift, sat_lim, nullptr);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), res);
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 16u <= count; i += 16u) {
                    const __m256i v16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in16 + i));
                    const __m256i abs16 = _mm256_abs_epi16(v16);
                    const __m256i res16 = scale16_u16_to_s16(
                        abs16, v16, static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30),
                        shift, sat_lim, nullptr);
                    const __m128i lo128 = _mm256_castsi256_si128(res16);
                    const __m128i hi128 = _mm256_extracti128_si256(res16, 1);
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(out8 + i), _mm_packs_epi16(lo128, hi128));
                }
            }
        } else if (param_u32 != 0u) {
            const int16_t *in16 = static_cast<const int16_t *>(src);
            const uint32_t S = (op_mode == 2u) ? 18u : 13u;
            const int32_t sat_lim = (op_mode == 2u) ? 127 : 32767;
            const uint32_t cap_shift = (op_mode == 2u) ? 25u : 28u;
            const uint64_t C = bobcat::verify_kern::kInvLn2Q30;
            const uint64_t u_cap64 = ((static_cast<uint64_t>(param_u32) << cap_shift) / C) + 1ULL;
            const uint16_t u_clamp = (u_cap64 >= 32768ULL) ? 32768u : static_cast<uint16_t>(u_cap64);
            const uint64_t M = (C << 32u) / static_cast<uint64_t>(param_u32);
            const __m256i v_C = _mm256_set1_epi64x(static_cast<long long>(C));
            const __m256i v_M_hi = _mm256_set1_epi64x(static_cast<long long>(M >> 32u));
            const __m256i v_M_lo = _mm256_set1_epi64x(static_cast<long long>(M & 0xFFFFFFFFULL));
            const __m256i v_d = _mm256_set1_epi64x(static_cast<long long>(param_u32));
            const __m256i v_dm1 = _mm256_set1_epi64x(static_cast<long long>(param_u32) - 1LL);
            const __m256i v_one64 = _mm256_set1_epi64x(1LL);
            const __m256i z256 = _mm256_setzero_si256();
            const __m256i v_uclamp = _mm256_set1_epi16(static_cast<int16_t>(u_clamp));
            const __m256i v_half32 = _mm256_set1_epi32(static_cast<int32_t>(1u << (S - 1u)));
            const __m256i v_masks32 = _mm256_set1_epi32(static_cast<int32_t>((1u << S) - 1u));
            const __m256i v_one32 = _mm256_set1_epi32(1);
            const __m256i v_sat32 = _mm256_set1_epi32(sat_lim);
            const __m256i shuf_even32 = _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6);

            auto quant16_avx2 = [&](const __m256i v16) noexcept -> __m256i {
                const __m256i abs16 = _mm256_min_epu16(_mm256_abs_epi16(v16), v_uclamp);
                auto div4 = [&](__m128i a4, __m128i *out_rnz) noexcept -> __m128i {
                    const __m256i u64 = _mm256_cvtepu16_epi64(a4);
                    const __m256i N = _mm256_mul_epu32(u64, v_C);
                    const __m256i q_est = _mm256_add_epi64(
                        _mm256_mul_epu32(u64, v_M_hi),
                        _mm256_srli_epi64(_mm256_mul_epu32(u64, v_M_lo), 32));
                    __m256i rem = _mm256_sub_epi64(N, _mm256_mul_epu32(q_est, v_d));
                    const __m256i ge_d = _mm256_cmpgt_epi64(rem, v_dm1);
                    rem = _mm256_sub_epi64(rem, _mm256_and_si256(ge_d, v_d));
                    const __m256i q0 = _mm256_add_epi64(q_est, _mm256_and_si256(ge_d, v_one64));
                    const __m256i rnz64 = _mm256_cmpgt_epi64(rem, z256);
                    *out_rnz = _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(rnz64, shuf_even32));
                    return _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(q0, shuf_even32));
                };
                auto proc8 = [&](__m128i a8) noexcept -> __m256i {
                    __m128i rnz0, rnz1;
                    const __m128i q0 = div4(a8, &rnz0);
                    const __m128i q1 = div4(_mm_srli_si128(a8, 8), &rnz1);
                    const __m256i q0_8 = _mm256_inserti128_si256(_mm256_castsi128_si256(q0), q1, 1);
                    const __m256i rnz8 = _mm256_inserti128_si256(_mm256_castsi128_si256(rnz0), rnz1, 1);
                    const __m256i q = _mm256_srli_epi32(q0_8, static_cast<int>(S));
                    const __m256i rs = _mm256_and_si256(q0_8, v_masks32);
                    const __m256i gt_h = _mm256_cmpgt_epi32(rs, v_half32);
                    const __m256i eq_h = _mm256_cmpeq_epi32(rs, v_half32);
                    const __m256i q_odd = _mm256_cmpeq_epi32(_mm256_and_si256(q, v_one32), v_one32);
                    const __m256i inc_m = _mm256_or_si256(gt_h, _mm256_and_si256(eq_h, _mm256_or_si256(rnz8, q_odd)));
                    return _mm256_min_epi32(_mm256_sub_epi32(q, inc_m), v_sat32);
                };
                const __m256i qv_lo = proc8(_mm256_castsi256_si128(abs16));
                const __m256i qv_hi = proc8(_mm256_extracti128_si256(abs16, 1));
                const __m256i u16 = _mm256_permute4x64_epi64(_mm256_packs_epi32(qv_lo, qv_hi), 0xD8);
                return _mm256_sign_epi16(u16, v16);
            };

            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 16u <= count; i += 16u) {
                    const __m256i v16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in16 + i));
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), quant16_avx2(v16));
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 16u <= count; i += 16u) {
                    const __m256i v16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in16 + i));
                    const __m256i res16 = quant16_avx2(v16);
                    const __m128i lo128 = _mm256_castsi256_si128(res16);
                    const __m128i hi128 = _mm256_extracti128_si256(res16, 1);
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(out8 + i), _mm_packs_epi16(lo128, hi128));
                }
            }
        }
    }

    bobcat::verify_kern::scalar_normalize_range(src, i, count, op_mode, param_u32, dst, &clamped);
    *out_clamped = clamped;
}


[[maybe_unused]] static inline void llr_accumulate_avx2_core(
    int16_t *accum,
    const int8_t *frame_llr,
    const uint8_t *glare_erasure_mask,
    size_t len,
    uint16_t confidence_weight) noexcept {
    const __m128i zero128 = _mm_setzero_si128();
    const __m128i floor8 = _mm_set1_epi8(-127);
    const __m256i floor16 = _mm256_set1_epi16(-32767);
    const __m256i w32 = _mm256_set1_epi32(static_cast<int32_t>(confidence_weight));
    const bool w_zero = (confidence_weight == 0u);
    size_t i = 0u;

    for (; i + 16u <= len; i += 16u) {
        const __m256i acc16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(accum + i));
        if (w_zero) {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(accum + i), _mm256_max_epi16(acc16, floor16));
            continue;
        }
        __m128i v8 = _mm_max_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i *>(frame_llr + i)), floor8);
        if (glare_erasure_mask != nullptr) {
            const __m128i m8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(glare_erasure_mask + i));
            v8 = _mm_and_si128(v8, _mm_cmpeq_epi8(m8, zero128));
        }
        const __m256i v32_lo = _mm256_cvtepi8_epi32(v8);
        const __m256i v32_hi = _mm256_cvtepi8_epi32(_mm_srli_si128(v8, 8));
        const __m256i acc32_lo = _mm256_cvtepi16_epi32(_mm256_castsi256_si128(acc16));
        const __m256i acc32_hi = _mm256_cvtepi16_epi32(_mm256_extracti128_si256(acc16, 1));
        const __m256i sum_lo = _mm256_add_epi32(acc32_lo, _mm256_mullo_epi32(v32_lo, w32));
        const __m256i sum_hi = _mm256_add_epi32(acc32_hi, _mm256_mullo_epi32(v32_hi, w32));
        const __m256i packed = _mm256_permute4x64_epi64(_mm256_packs_epi32(sum_lo, sum_hi), 0xD8);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(accum + i), _mm256_max_epi16(packed, floor16));
    }
    bobcat::verify_kern::scalar_llr_accumulate_range(
        accum, frame_llr, glare_erasure_mask, i, len, confidence_weight);
}

[[maybe_unused]] static inline void llr_finalize_i8_avx2_core(
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) noexcept {
    const __m256i floor16 = _mm256_set1_epi16(-32767);
    __m256i max_v = _mm256_setzero_si256();
    size_t i = 0u;
    for (; i + 16u <= len; i += 16u) {
        const __m256i x16 = _mm256_max_epi16(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(accum + i)), floor16);
        max_v = _mm256_max_epi16(max_v, _mm256_abs_epi16(x16));
    }
    __m128i m128 = _mm_max_epi16(_mm256_castsi256_si128(max_v), _mm256_extracti128_si256(max_v, 1));
    m128 = _mm_max_epi16(m128, _mm_srli_si128(m128, 8));
    m128 = _mm_max_epi16(m128, _mm_srli_si128(m128, 4));
    m128 = _mm_max_epi16(m128, _mm_srli_si128(m128, 2));
    uint32_t max_abs = static_cast<uint32_t>(_mm_cvtsi128_si32(m128) & 0xFFFF);
    max_abs = bobcat::verify_kern::scalar_llr_max_abs_range(accum, i, len, max_abs);

    const uint32_t mult_q15 = (max_abs > 127u)
        ? ((uint32_t{127} * uint32_t{32768} + (max_abs >> 1u)) / max_abs)
        : 32768u;

    size_t j = 0u;
    if (max_abs <= 127u) {
        for (; j + 16u <= len; j += 16u) {
            const __m256i x16 = _mm256_max_epi16(
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(accum + j)), floor16);
            const __m128i lo = _mm256_castsi256_si128(x16);
            const __m128i hi = _mm256_extracti128_si256(x16, 1);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_llr + j), _mm_packs_epi16(lo, hi));
        }
    } else {
        const __m256i mult16 = _mm256_set1_epi16(static_cast<int16_t>(mult_q15));
        for (; j + 16u <= len; j += 16u) {
            const __m256i x16 = _mm256_max_epi16(
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(accum + j)), floor16);
            const __m256i s16 = _mm256_sign_epi16(_mm256_mulhrs_epi16(_mm256_abs_epi16(x16), mult16), x16);
            const __m128i lo = _mm256_castsi256_si128(s16);
            const __m128i hi = _mm256_extracti128_si256(s16, 1);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_llr + j), _mm_packs_epi16(lo, hi));
        }
    }
    bobcat::verify_kern::scalar_llr_finalize_range(accum, out_llr, j, len, max_abs, mult_q15);
}

} // namespace bobcat::BOBCAT_VERIFY_AVX2_NS

#endif // BOBCAT_VERIFY_KERNELS_AVX2_COMMON_HPP
