#ifndef BOBCAT_VERIFY_KERNELS_AVX512_COMMON_HPP
#define BOBCAT_VERIFY_KERNELS_AVX512_COMMON_HPP

#include <immintrin.h>

namespace bobcat::BOBCAT_VERIFY_AVX512_NS {

[[maybe_unused]] static inline __m512i rne_shr_u64(__m512i prod, uint32_t shift) noexcept {
    const __m512i half_m1 = _mm512_set1_epi64(static_cast<int64_t>((uint64_t{1} << (shift - 1u)) - 1u));
    const __m512i one64 = _mm512_set1_epi64(1);
    const __m128i sh = _mm_cvtsi32_si128(static_cast<int>(shift));
    const __m512i odd = _mm512_and_si512(_mm512_srl_epi64(prod, sh), one64);
    const __m512i biased = _mm512_add_epi64(_mm512_add_epi64(prod, half_m1), odd);
    return _mm512_srl_epi64(biased, sh);
}

[[maybe_unused]] static inline bool zmm_any_nonzero_no_kortest(__m512i v) noexcept {
    __m256i v256 = _mm256_or_si256(_mm512_castsi512_si256(v), _mm512_extracti64x4_epi64(v, 1));
    __asm__ volatile("" : "+x"(v256));
    return _mm256_testz_si256(v256, v256) == 0;
}

[[maybe_unused]] static inline bool ymm_any_nonzero_no_kortest(__m256i v256) noexcept {
    __asm__ volatile("" : "+x"(v256));
    return _mm256_testz_si256(v256, v256) == 0;
}

[[maybe_unused]] static inline bool xmm_any_nonzero_no_kortest(__m128i v128) noexcept {
    __asm__ volatile("" : "+x"(v128));
    return _mm_testz_si128(v128, v128) == 0;
}

// Scales 16 uint16 magnitudes (in __m256i) -> 16 signed int16 (in __m256i) with exact RNE.
[[maybe_unused]] static inline __m256i scale16_zmm_u16_to_s16(
    __m256i abs_u16, __mmask16 neg_mask, uint32_t mult_u32, uint32_t shift,
    uint32_t sat_lim, __m512i *diff_acc) noexcept {
    const __m512i u32 = _mm512_cvtepu16_epi32(abs_u16); // lanes 0..15 in 32-bit
    const __m512i mult64 = _mm512_set1_epi64(static_cast<int64_t>(mult_u32));
    const __m512i lim64 = _mm512_set1_epi64(static_cast<int64_t>(sat_lim));

    // Even lanes (0, 2, ..., 14) and odd lanes (1, 3, ..., 15)
    const __m512i p_ev = rne_shr_u64(_mm512_mul_epu32(u32, mult64), shift);
    const __m512i u32_od = _mm512_srli_epi64(u32, 32);
    const __m512i p_od = rne_shr_u64(_mm512_mul_epu32(u32_od, mult64), shift);

    const __m512i c_ev = _mm512_min_epu64(p_ev, lim64);
    const __m512i c_od = _mm512_min_epu64(p_od, lim64);
    if (diff_acc != nullptr) {
        *diff_acc = _mm512_or_si512(
            *diff_acc,
            _mm512_or_si512(_mm512_xor_si512(p_ev, c_ev), _mm512_xor_si512(p_od, c_od)));
    }
    const __m512i merged32 = _mm512_or_si512(c_ev, _mm512_slli_epi64(c_od, 32));
    const __m256i mag16 = _mm512_cvtepi32_epi16(merged32);
    const __m256i zero16 = _mm256_setzero_si256();
    return _mm256_mask_sub_epi16(mag16, neg_mask, zero16, mag16);
}

[[maybe_unused]] static inline __attribute__((always_inline)) __m256i div8_inv_ln2_zmm(
    __m128i a8, uint64_t M, uint32_t param_u32, __mmask8 *out_rnz) noexcept {
    const uint64_t C = bobcat::verify_kern::kInvLn2Q30;
    const __m512i u64 = _mm512_cvtepu16_epi64(a8);
    const __m512i N = _mm512_mul_epu32(u64, _mm512_set1_epi64(static_cast<long long>(C)));
    const __m512i q_est = _mm512_add_epi64(
        _mm512_mul_epu32(u64, _mm512_set1_epi64(static_cast<long long>(M >> 32u))),
        _mm512_srli_epi64(
            _mm512_mul_epu32(u64, _mm512_set1_epi64(static_cast<long long>(M & 0xFFFFFFFFULL))),
            32u));
    const __m512i v_d = _mm512_set1_epi64(static_cast<long long>(param_u32));
    __m512i rem = _mm512_sub_epi64(N, _mm512_mul_epu32(q_est, v_d));
    const __mmask8 ge_d = _mm512_cmpge_epu64_mask(rem, v_d);
    rem = _mm512_mask_sub_epi64(rem, ge_d, rem, v_d);
    const __m512i q0 = _mm512_mask_add_epi64(q_est, ge_d, q_est, _mm512_set1_epi64(1));
    *out_rnz = _mm512_cmpneq_epi64_mask(rem, _mm512_setzero_si512());
    return _mm512_cvtepi64_epi32(q0);
}

[[maybe_unused]] static inline __attribute__((always_inline)) __m256i quant16_inv_ln2_zmm(
    __m256i abs16_half, __mmask16 neg_half,
    uint64_t M, uint32_t param_u32, uint32_t S, uint32_t sat_lim) noexcept {
    __mmask8 rnz_lo = 0u, rnz_hi = 0u;
    const __m256i q0_lo = div8_inv_ln2_zmm(_mm256_castsi256_si128(abs16_half), M, param_u32, &rnz_lo);
    const __m256i q0_hi = div8_inv_ln2_zmm(_mm256_extracti128_si256(abs16_half, 1), M, param_u32, &rnz_hi);
    const __m512i q0_16 = _mm512_inserti64x4(_mm512_castsi256_si512(q0_lo), q0_hi, 1);
    const __mmask16 rnz16 = static_cast<__mmask16>(rnz_lo) | (static_cast<__mmask16>(rnz_hi) << 8u);
    const __m512i q = _mm512_srli_epi32(q0_16, S);
    const __m512i rs = _mm512_and_si512(q0_16, _mm512_set1_epi32(static_cast<int32_t>((1u << S) - 1u)));
    const __m512i v_half32 = _mm512_set1_epi32(static_cast<int32_t>(1u << (S - 1u)));
    const __mmask16 gt_h = _mm512_cmpgt_epu32_mask(rs, v_half32);
    const __mmask16 eq_h = _mm512_cmpeq_epi32_mask(rs, v_half32);
    const __m512i v_one32 = _mm512_set1_epi32(1);
    const __mmask16 q_odd = _mm512_test_epi32_mask(q, v_one32);
    const __mmask16 inc_m = gt_h | (eq_h & (rnz16 | q_odd));
    const __m512i qv = _mm512_min_epu32(
        _mm512_mask_add_epi32(q, inc_m, q, v_one32),
        _mm512_set1_epi32(static_cast<int32_t>(sat_lim)));
    const __m512i sv = _mm512_mask_sub_epi32(qv, neg_half, _mm512_setzero_si512(), qv);
    return _mm512_cvtepi32_epi16(sv);
}

[[maybe_unused]] static inline void normalize_avx512_core(
    const void *src, size_t count, uint32_t op_mode, uint32_t param_u32,
    void *dst, uint32_t *out_clamped) noexcept {
    uint32_t clamped = 0u;
    size_t i = 0u;

    if (op_mode == 0u) {
        const int8_t *in8 = static_cast<const int8_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const __m512i min_rep = _mm512_set1_epi16(-127);
        if (param_u32 == 65536u) {
            __m512i diff512 = _mm512_setzero_si512();
            for (; i + 32u <= count; i += 32u) {
                const __m256i raw8 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in8 + i));
                const __m512i v16 = _mm512_cvtepi8_epi16(raw8);
                const __m512i cv16 = _mm512_max_epi16(v16, min_rep);
                diff512 = _mm512_or_si512(diff512, _mm512_xor_si512(v16, cv16));
                _mm512_storeu_si512(reinterpret_cast<__m512i *>(out16 + i), _mm512_slli_epi16(cv16, 5));
            }
            __m256i diff256 = _mm256_or_si256(
                _mm512_castsi512_si256(diff512), _mm512_extracti64x4_epi64(diff512, 1));
            if (i + 16u <= count) {
                const __m128i raw8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in8 + i));
                const __m256i v16 = _mm256_cvtepi8_epi16(raw8);
                const __m256i cv16 = _mm256_max_epi16(v16, _mm256_set1_epi16(-127));
                diff256 = _mm256_or_si256(diff256, _mm256_xor_si256(v16, cv16));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), _mm256_slli_epi16(cv16, 5));
                i += 16u;
            }
            if (ymm_any_nonzero_no_kortest(diff256)) {
                clamped = 1u;
            }
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
            for (; i < count; ++i) {
                int32_t v = static_cast<int32_t>(in8[i]);
                if (v <= -128) {
                    v = -127;
                    clamped = 1u;
                }
                out16[i] = static_cast<int16_t>(v * 32);
            }
            *out_clamped = clamped;
            return;
        }
        const __m512i zero = _mm512_setzero_si512();
        __m512i diff512 = _mm512_setzero_si512();
        for (; i + 32u <= count; i += 32u) {
            const __m256i raw8 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in8 + i));
            const __m512i raw16 = _mm512_cvtepi8_epi16(raw8);
            const __m512i v16 = _mm512_max_epi16(raw16, min_rep);
            diff512 = _mm512_or_si512(diff512, _mm512_xor_si512(raw16, v16));
            const __m512i promoted = _mm512_slli_epi16(v16, 5);
            const __mmask32 neg_all = _mm512_cmpgt_epi16_mask(zero, promoted);
            const __m512i abs16 = _mm512_abs_epi16(promoted);
            const __m256i lo_res = scale16_zmm_u16_to_s16(
                _mm512_castsi512_si256(abs16), static_cast<__mmask16>(neg_all & 0xFFFFu),
                param_u32, 16u, 32767u, &diff512);
            const __m256i hi_res = scale16_zmm_u16_to_s16(
                _mm512_extracti64x4_epi64(abs16, 1), static_cast<__mmask16>(neg_all >> 16u),
                param_u32, 16u, 32767u, &diff512);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), lo_res);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i + 16u), hi_res);
        }
        if (zmm_any_nonzero_no_kortest(diff512)) {
            clamped = 1u;
        }
    } else if (op_mode == 1u) {
        const int16_t *in16 = static_cast<const int16_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const __m512i min_rep = _mm512_set1_epi16(-32767);
        if (param_u32 == 65536u) {
            __m512i diff512 = _mm512_setzero_si512();
            for (; i + 32u <= count; i += 32u) {
                const __m512i v16 = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(in16 + i));
                const __m512i cv16 = _mm512_max_epi16(v16, min_rep);
                diff512 = _mm512_or_si512(diff512, _mm512_xor_si512(v16, cv16));
                _mm512_storeu_si512(reinterpret_cast<__m512i *>(out16 + i), cv16);
            }
            __m256i diff256 = _mm256_or_si256(
                _mm512_castsi512_si256(diff512), _mm512_extracti64x4_epi64(diff512, 1));
            if (i + 16u <= count) {
                const __m256i v16 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(in16 + i));
                const __m256i cv16 = _mm256_max_epi16(v16, _mm256_set1_epi16(-32767));
                diff256 = _mm256_or_si256(diff256, _mm256_xor_si256(v16, cv16));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), cv16);
                i += 16u;
            }
            __m128i diff128 = _mm_or_si128(
                _mm256_castsi256_si128(diff256), _mm256_extracti128_si256(diff256, 1));
            if (i + 8u <= count) {
                const __m128i v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in16 + i));
                const __m128i cv16 = _mm_max_epi16(v16, _mm_set1_epi16(-32767));
                diff128 = _mm_or_si128(diff128, _mm_xor_si128(v16, cv16));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(out16 + i), cv16);
                i += 8u;
            }
            if (xmm_any_nonzero_no_kortest(diff128)) {
                clamped = 1u;
            }
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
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
        const __m512i zero = _mm512_setzero_si512();
        __m512i diff512 = _mm512_setzero_si512();
        for (; i + 32u <= count; i += 32u) {
            const __m512i raw16 = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(in16 + i));
            const __m512i v16 = _mm512_max_epi16(raw16, min_rep);
            diff512 = _mm512_or_si512(diff512, _mm512_xor_si512(raw16, v16));
            const __mmask32 neg_all = _mm512_cmpgt_epi16_mask(zero, v16);
            const __m512i abs16 = _mm512_abs_epi16(v16);
            const __m256i lo_res = scale16_zmm_u16_to_s16(
                _mm512_castsi512_si256(abs16), static_cast<__mmask16>(neg_all & 0xFFFFu),
                param_u32, 16u, 32767u, &diff512);
            const __m256i hi_res = scale16_zmm_u16_to_s16(
                _mm512_extracti64x4_epi64(abs16, 1), static_cast<__mmask16>(neg_all >> 16u),
                param_u32, 16u, 32767u, &diff512);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), lo_res);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i + 16u), hi_res);
        }
        if (zmm_any_nonzero_no_kortest(diff512)) {
            clamped = 1u;
        }
    } else if (op_mode == 2u || op_mode == 3u) {
        uint32_t k_log2 = 0u;
        if (bobcat::verify_kern::is_pow2_u32(param_u32, &k_log2)) {
            const int16_t *in16 = static_cast<const int16_t *>(src);
            const uint32_t shift = k_log2 + ((op_mode == 2u) ? 18u : 13u);
            const uint32_t sat_lim = (op_mode == 2u) ? 127u : 32767u;
            const __m512i zero = _mm512_setzero_si512();
            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 32u <= count; i += 32u) {
                    const __m512i v16 = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(in16 + i));
                    const __mmask32 neg_all = _mm512_cmpgt_epi16_mask(zero, v16);
                    const __m512i abs16 = _mm512_abs_epi16(v16);
                    const __m256i lo_res = scale16_zmm_u16_to_s16(
                        _mm512_castsi512_si256(abs16), static_cast<__mmask16>(neg_all & 0xFFFFu),
                        static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30), shift, sat_lim, nullptr);
                    const __m256i hi_res = scale16_zmm_u16_to_s16(
                        _mm512_extracti64x4_epi64(abs16, 1), static_cast<__mmask16>(neg_all >> 16u),
                        static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30), shift, sat_lim, nullptr);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), lo_res);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i + 16u), hi_res);
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 32u <= count; i += 32u) {
                    const __m512i v16 = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(in16 + i));
                    const __mmask32 neg_all = _mm512_cmpgt_epi16_mask(zero, v16);
                    const __m512i abs16 = _mm512_abs_epi16(v16);
                    const __m256i lo_res = scale16_zmm_u16_to_s16(
                        _mm512_castsi512_si256(abs16), static_cast<__mmask16>(neg_all & 0xFFFFu),
                        static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30), shift, sat_lim, nullptr);
                    const __m256i hi_res = scale16_zmm_u16_to_s16(
                        _mm512_extracti64x4_epi64(abs16, 1), static_cast<__mmask16>(neg_all >> 16u),
                        static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30), shift, sat_lim, nullptr);
                    const __m512i full16 = _mm512_inserti64x4(_mm512_castsi256_si512(lo_res), hi_res, 1);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out8 + i), _mm512_cvtepi16_epi8(full16));
                }
            }
        } else if (param_u32 != 0u) {
            const int16_t *in16 = static_cast<const int16_t *>(src);
            const uint32_t S = (op_mode == 2u) ? 18u : 13u;
            const uint32_t sat_lim = (op_mode == 2u) ? 127u : 32767u;
            const uint32_t cap_shift = (op_mode == 2u) ? 25u : 28u;
            const uint64_t C = bobcat::verify_kern::kInvLn2Q30;
            const uint64_t u_cap64 = ((static_cast<uint64_t>(param_u32) << cap_shift) / C) + 1ULL;
            const uint16_t u_clamp = (u_cap64 >= 32768ULL) ? 32768u : static_cast<uint16_t>(u_cap64);
            const uint64_t M = (C << 32u) / static_cast<uint64_t>(param_u32);
            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 32u <= count; i += 32u) {
                    const __m512i v16 = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(in16 + i));
                    const __mmask32 neg_all = _mm512_cmpgt_epi16_mask(_mm512_setzero_si512(), v16);
                    const __m512i abs16 = _mm512_min_epu16(
                        _mm512_abs_epi16(v16), _mm512_set1_epi16(static_cast<int16_t>(u_clamp)));
                    const __m256i lo_res = quant16_inv_ln2_zmm(
                        _mm512_castsi512_si256(abs16), static_cast<__mmask16>(neg_all & 0xFFFFu),
                        M, param_u32, S, sat_lim);
                    const __m256i hi_res = quant16_inv_ln2_zmm(
                        _mm512_extracti64x4_epi64(abs16, 1), static_cast<__mmask16>(neg_all >> 16u),
                        M, param_u32, S, sat_lim);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i), lo_res);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out16 + i + 16u), hi_res);
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 32u <= count; i += 32u) {
                    const __m512i v16 = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(in16 + i));
                    const __mmask32 neg_all = _mm512_cmpgt_epi16_mask(_mm512_setzero_si512(), v16);
                    const __m512i abs16 = _mm512_min_epu16(
                        _mm512_abs_epi16(v16), _mm512_set1_epi16(static_cast<int16_t>(u_clamp)));
                    const __m256i lo_res = quant16_inv_ln2_zmm(
                        _mm512_castsi512_si256(abs16), static_cast<__mmask16>(neg_all & 0xFFFFu),
                        M, param_u32, S, sat_lim);
                    const __m256i hi_res = quant16_inv_ln2_zmm(
                        _mm512_extracti64x4_epi64(abs16, 1), static_cast<__mmask16>(neg_all >> 16u),
                        M, param_u32, S, sat_lim);
                    const __m512i full16 = _mm512_inserti64x4(_mm512_castsi256_si512(lo_res), hi_res, 1);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out8 + i), _mm512_cvtepi16_epi8(full16));
                }
            }
        }
    }

    bobcat::verify_kern::scalar_normalize_range(src, i, count, op_mode, param_u32, dst, &clamped);
    *out_clamped = clamped;
}

[[maybe_unused]] static inline void scan_rivals_avx512(
    const int64_t *cand_hi_q16, size_t count, size_t skip_idx, int64_t tie_floor_q16,
    int64_t *out_max_hi_q16, int64_t *out_tie_hits) noexcept {
    __m512i vmax = _mm512_set1_epi64(BOBCAT_LOG_ZERO);
    const __m512i vzero_sent = _mm512_set1_epi64(BOBCAT_LOG_ZERO);
    const __m512i vtie = _mm512_set1_epi64(tie_floor_q16);
    const __m512i vskip = _mm512_set1_epi64(static_cast<int64_t>(skip_idx));
    __m512i vidx = _mm512_setr_epi64(0, 1, 2, 3, 4, 5, 6, 7);
    const __m512i vstep = _mm512_set1_epi64(8);

    int64_t ties = 0;
    size_t i = 0u;
    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; i + 8u <= count; i += 8u) {
        const __m512i v = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(cand_hi_q16 + i));
        const __mmask8 valid = _mm512_cmpneq_epi64_mask(v, vzero_sent) &
                               _mm512_cmpneq_epi64_mask(vidx, vskip);
        vmax = _mm512_mask_max_epi64(vmax, valid, vmax, v);
        const __mmask8 tie_m = valid & _mm512_cmpge_epi64_mask(v, vtie);
        uint32_t m_u32 = static_cast<uint32_t>(tie_m);
        while (m_u32 != 0u) {
            ties += static_cast<int64_t>(m_u32 & 1u);
            m_u32 >>= 1u;
        }
        vidx = _mm512_add_epi64(vidx, vstep);
    }

    const __m256i m256 = _mm256_max_epi64(
        _mm512_castsi512_si256(vmax), _mm512_extracti64x4_epi64(vmax, 1));
    const __m128i m128 = _mm_max_epi64(
        _mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
    const int64_t best_a = _mm_cvtsi128_si64(m128);
    const int64_t best_b = _mm_extract_epi64(m128, 1);
    int64_t best = (best_a > best_b) ? best_a : best_b;
    #if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
    #endif
    for (; i < count; ++i) {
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


[[maybe_unused]] static inline int64_t hsum_epi64_avx512(__m512i v) noexcept {
    const __m256i s256 = _mm256_add_epi64(
        _mm512_castsi512_si256(v), _mm512_extracti64x4_epi64(v, 1));
    const __m128i s128 = _mm_add_epi64(
        _mm256_castsi256_si128(s256), _mm256_extracti128_si256(s256, 1));
    return _mm_cvtsi128_si64(s128) + _mm_extract_epi64(s128, 1);
}

[[maybe_unused]] static inline void accum_logadd16_avx512(
    __m256i half_mag16,
    const uint32_t *logadd_floor_q16,
    const uint32_t *logadd_ceil_q16,
    __m512i *lo_acc64,
    __m512i *hi_acc64) noexcept {
    const __m512i zero32 = _mm512_setzero_si512();
    const __m512i v8192 = _mm512_set1_epi32(8192);
    const __m512i vone32 = _mm512_set1_epi32(1);
    const __m512i v65536 = _mm512_set1_epi32(65536);

    const __m512i mag32 = _mm512_cvtepu16_epi32(half_mag16);
    const __mmask16 nz_m = _mm512_cmpneq_epi32_mask(mag32, zero32);
    const __mmask16 tbl_m = nz_m & _mm512_cmple_epu32_mask(mag32, v8192);

    const __m512i fc = _mm512_mask_i32gather_epi32(
        vone32, tbl_m, mag32, reinterpret_cast<const int *>(logadd_ceil_q16), 4);
    const __m512i ff = _mm512_mask_i32gather_epi32(zero32, 
        tbl_m, mag32, reinterpret_cast<const int *>(logadd_floor_q16), 4);

    const __m512i tlo32 = _mm512_maskz_sub_epi32(nz_m, v65536, fc);
    const __m512i thi32 = _mm512_maskz_sub_epi32(nz_m, v65536, ff);

    *lo_acc64 = _mm512_add_epi64(*lo_acc64, _mm512_cvtepu32_epi64(_mm512_castsi512_si256(tlo32)));
    *lo_acc64 = _mm512_add_epi64(*lo_acc64, _mm512_cvtepu32_epi64(_mm512_extracti64x4_epi64(tlo32, 1)));
    *hi_acc64 = _mm512_add_epi64(*hi_acc64, _mm512_cvtepu32_epi64(_mm512_castsi512_si256(thi32)));
    *hi_acc64 = _mm512_add_epi64(*hi_acc64, _mm512_cvtepu32_epi64(_mm512_extracti64x4_epi64(thi32, 1)));
}


[[maybe_unused]] static inline void llr_accumulate_avx512_core(
    int16_t *accum,
    const int8_t *frame_llr,
    const uint8_t *glare_erasure_mask,
    size_t len,
    uint16_t confidence_weight) noexcept {
    const __m128i zero128 = _mm_setzero_si128();
    const __m512i floor8_32 = _mm512_set1_epi32(-127);
    const __m512i floor32 = _mm512_set1_epi32(-32767);
    const __m512i ceil32 = _mm512_set1_epi32(32767);
    const __m512i w32 = _mm512_set1_epi32(static_cast<int32_t>(confidence_weight));
    const bool w_zero = (confidence_weight == 0u);
    size_t i = 0u;

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; i + 16u <= len; i += 16u) {
        const __m512i acc32 = _mm512_cvtepi16_epi32(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(accum + i)));
        __m512i sum32 = acc32;
        if (!w_zero) {
            __m512i v32 = _mm512_max_epi32(
                _mm512_cvtepi8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(frame_llr + i))),
                floor8_32);
            if (glare_erasure_mask != nullptr) {
                const __mmask16 keep = _mm_cmpeq_epi8_mask(
                    _mm_loadu_si128(reinterpret_cast<const __m128i *>(glare_erasure_mask + i)), zero128);
                v32 = _mm512_maskz_mov_epi32(keep, v32);
            }
            sum32 = _mm512_add_epi32(acc32, _mm512_mullo_epi32(v32, w32));
        }
        sum32 = _mm512_min_epi32(_mm512_max_epi32(sum32, floor32), ceil32);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(accum + i), _mm512_cvtepi32_epi16(sum32));
    }
    bobcat::verify_kern::scalar_llr_accumulate_range(
        accum, frame_llr, glare_erasure_mask, i, len, confidence_weight);
}

[[maybe_unused]] static inline void llr_finalize_i8_avx512_core(
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) noexcept {
    const __m512i zero512 = _mm512_setzero_si512();
    const __m512i floor16 = _mm512_set1_epi16(-32767);
    __m512i max_v = zero512;
    size_t i = 0u;

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; i + 32u <= len; i += 32u) {
        const __m512i x16 = _mm512_max_epi16(
            _mm512_loadu_si512(reinterpret_cast<const __m512i *>(accum + i)), floor16);
        max_v = _mm512_max_epi16(max_v, _mm512_abs_epi16(x16));
    }
    const __m256i m256 = _mm256_max_epi16(
        _mm512_castsi512_si256(max_v), _mm512_extracti64x4_epi64(max_v, 1));
    __m128i m128 = _mm_max_epi16(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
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
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (; j + 32u <= len; j += 32u) {
            const __m512i x16 = _mm512_max_epi16(
                _mm512_loadu_si512(reinterpret_cast<const __m512i *>(accum + j)), floor16);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_llr + j), _mm512_cvtepi16_epi8(x16));
        }
    } else {
        const __m512i mult16 = _mm512_set1_epi16(static_cast<int16_t>(mult_q15));
        #if defined(__clang__)
        #pragma clang loop unroll(disable)
        #endif
        for (; j + 32u <= len; j += 32u) {
            const __m512i x16 = _mm512_max_epi16(
                _mm512_loadu_si512(reinterpret_cast<const __m512i *>(accum + j)), floor16);
            const __m512i sc16 = _mm512_mulhrs_epi16(_mm512_abs_epi16(x16), mult16);
            const __mmask32 neg_m = _mm512_cmpgt_epi16_mask(zero512, x16);
            const __m512i s16 = _mm512_mask_sub_epi16(sc16, neg_m, zero512, sc16);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_llr + j), _mm512_cvtepi16_epi8(s16));
        }
    }
    bobcat::verify_kern::scalar_llr_finalize_range(accum, out_llr, j, len, max_abs, mult_q15);
}

} // namespace bobcat::BOBCAT_VERIFY_AVX512_NS

#endif // BOBCAT_VERIFY_KERNELS_AVX512_COMMON_HPP
