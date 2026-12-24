
static inline __m128i ssse3_rne_shr_u64(__m128i prod, uint32_t shift) noexcept {
    const __m128i half_m1 = _mm_set1_epi64x(static_cast<int64_t>((uint64_t{1} << (shift - 1u)) - 1u));
    const __m128i one64 = _mm_set1_epi64x(1);
    const __m128i odd = _mm_and_si128(_mm_srl_epi64(prod, _mm_cvtsi32_si128(static_cast<int>(shift))), one64);
    const __m128i biased = _mm_add_epi64(_mm_add_epi64(prod, half_m1), odd);
    return _mm_srl_epi64(biased, _mm_cvtsi32_si128(static_cast<int>(shift)));
}

static inline __m128i ssse3_scale8_u16_to_s16(
    __m128i abs_u16, __m128i sign_s16, uint32_t mult_u32, uint32_t shift,
    int32_t sat_lim, uint32_t *clamped) noexcept {
    const __m128i zero = _mm_setzero_si128();
    const __m128i mult64 = _mm_set1_epi64x(static_cast<int64_t>(mult_u32));
    const __m128i lim32 = _mm_set1_epi32(sat_lim);
    const __m128i shuf_pack32 = _mm_setr_epi8(
        0, 1, 2, 3, 8, 9, 10, 11, -1, -1, -1, -1, -1, -1, -1, -1);

    const __m128i u32_lo = _mm_unpacklo_epi16(abs_u16, zero); // 0, 1, 2, 3
    const __m128i u32_hi = _mm_unpackhi_epi16(abs_u16, zero); // 4, 5, 6, 7

    const __m128i hi_mask = _mm_set1_epi64x(static_cast<int64_t>(0xFFFFFFFFFFFF0000ULL));
    const __m128i cap64 = _mm_set1_epi64x(65536);
    auto cap_lane64 = [&](__m128i p) noexcept -> __m128i {
        const __m128i z32 = _mm_cmpeq_epi32(_mm_and_si128(p, hi_mask), zero);
        const __m128i z64 = _mm_and_si128(z32, _mm_shuffle_epi32(z32, 0xB1));
        return _mm_or_si128(_mm_and_si128(z64, p), _mm_andnot_si128(z64, cap64));
    };

    const __m128i p02 = cap_lane64(ssse3_rne_shr_u64(_mm_mul_epu32(u32_lo, mult64), shift));
    const __m128i p13 = cap_lane64(ssse3_rne_shr_u64(_mm_mul_epu32(_mm_srli_si128(u32_lo, 4), mult64), shift));
    const __m128i p46 = cap_lane64(ssse3_rne_shr_u64(_mm_mul_epu32(u32_hi, mult64), shift));
    const __m128i p57 = cap_lane64(ssse3_rne_shr_u64(_mm_mul_epu32(_mm_srli_si128(u32_hi, 4), mult64), shift));

    __m128i q0123 = _mm_unpacklo_epi32(
        _mm_shuffle_epi8(p02, shuf_pack32), _mm_shuffle_epi8(p13, shuf_pack32));
    __m128i q4567 = _mm_unpacklo_epi32(
        _mm_shuffle_epi8(p46, shuf_pack32), _mm_shuffle_epi8(p57, shuf_pack32));

    const __m128i gt_lo = _mm_cmpgt_epi32(q0123, lim32);
    const __m128i gt_hi = _mm_cmpgt_epi32(q4567, lim32);
    if ((_mm_movemask_epi8(gt_lo) | _mm_movemask_epi8(gt_hi)) != 0) {
        if (clamped != nullptr) {
            *clamped = 1u;
        }
        q0123 = _mm_or_si128(_mm_andnot_si128(gt_lo, q0123), _mm_and_si128(gt_lo, lim32));
        q4567 = _mm_or_si128(_mm_andnot_si128(gt_hi, q4567), _mm_and_si128(gt_hi, lim32));
    }

    const __m128i sat16 = _mm_packs_epi32(q0123, q4567);
    return _mm_sign_epi16(sat16, sign_s16);
}

static void normalize_llr_impl(
    const void *src,
    size_t count,
    uint32_t op_mode,
    uint32_t param_u32,
    void *dst,
    uint32_t *out_clamped) noexcept {
    uint32_t clamped = 0u;
    size_t i = 0u;

    if (op_mode == 0u) {
        const int8_t *in8 = static_cast<const int8_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const __m128i min8_16 = _mm_set1_epi16(-128);
        for (; i + 8u <= count; i += 8u) {
            const __m128i raw8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(in8 + i));
            __m128i v16 = _mm_srai_epi16(_mm_unpacklo_epi8(raw8, raw8), 8);
            const __m128i is_min = _mm_cmpeq_epi16(v16, min8_16);
            if (_mm_movemask_epi8(is_min) != 0) {
                clamped = 1u;
                v16 = _mm_sub_epi16(v16, is_min);
            }
            const __m128i promoted = _mm_slli_epi16(v16, 5);
            const __m128i abs16 = _mm_abs_epi16(promoted);
            const __m128i res = ssse3_scale8_u16_to_s16(abs16, promoted, param_u32, 16u, 32767, &clamped);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out16 + i), res);
        }
    } else if (op_mode == 1u) {
        const int16_t *in16 = static_cast<const int16_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const __m128i min16 = _mm_set1_epi16(-32768);
        for (; i + 8u <= count; i += 8u) {
            __m128i v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in16 + i));
            const __m128i is_min = _mm_cmpeq_epi16(v16, min16);
            if (_mm_movemask_epi8(is_min) != 0) {
                clamped = 1u;
                v16 = _mm_sub_epi16(v16, is_min);
            }
            const __m128i abs16 = _mm_abs_epi16(v16);
            const __m128i res = ssse3_scale8_u16_to_s16(abs16, v16, param_u32, 16u, 32767, &clamped);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out16 + i), res);
        }
    } else if (op_mode == 2u || op_mode == 3u) {
        uint32_t k_log2 = 0u;
        if (bobcat::verify_kern::is_pow2_u32(param_u32, &k_log2)) {
            const int16_t *in16 = static_cast<const int16_t *>(src);
            const uint32_t shift = k_log2 + ((op_mode == 2u) ? 18u : 13u);
            const int32_t sat_lim = (op_mode == 2u) ? 127 : 32767;
            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    const __m128i v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in16 + i));
                    const __m128i abs16 = _mm_abs_epi16(v16);
                    const __m128i res = ssse3_scale8_u16_to_s16(
                        abs16, v16, static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30),
                        shift, sat_lim, nullptr);
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(out16 + i), res);
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    const __m128i v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in16 + i));
                    const __m128i abs16 = _mm_abs_epi16(v16);
                    const __m128i res16 = ssse3_scale8_u16_to_s16(
                        abs16, v16, static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30),
                        shift, sat_lim, nullptr);
                    const __m128i res8 = _mm_packs_epi16(res16, res16);
                    _mm_storel_epi64(reinterpret_cast<__m128i *>(out8 + i), res8);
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
            const __m128i zero = _mm_setzero_si128();
            const __m128i all_ones = _mm_cmpeq_epi32(zero, zero);
            const __m128i sign16 = _mm_set1_epi16(-32768);
            const __m128i v_uclamp_b = _mm_xor_si128(_mm_set1_epi16(static_cast<int16_t>(u_clamp)), sign16);
            const __m128i v_C = _mm_set1_epi64x(static_cast<long long>(C));
            const __m128i v_M_hi = _mm_set1_epi64x(static_cast<long long>(M >> 32u));
            const __m128i v_M_lo = _mm_set1_epi64x(static_cast<long long>(M & 0xFFFFFFFFULL));
            const __m128i v_d = _mm_set1_epi64x(static_cast<long long>(param_u32));
            const __m128i v_one64 = _mm_set1_epi64x(1LL);
            const __m128i v_half32 = _mm_set1_epi32(static_cast<int32_t>(1u << (S - 1u)));
            const __m128i v_masks32 = _mm_set1_epi32(static_cast<int32_t>((1u << S) - 1u));
            const __m128i v_one32 = _mm_set1_epi32(1);
            const __m128i v_sat32 = _mm_set1_epi32(sat_lim);
            const __m128i shuf_lo64 = _mm_setr_epi8(0, 1, 2, 3, 8, 9, 10, 11, -1, -1, -1, -1, -1, -1, -1, -1);
            const __m128i shuf_hi64 = _mm_setr_epi8(-1, -1, -1, -1, -1, -1, -1, -1, 0, 1, 2, 3, 8, 9, 10, 11);
            const __m128i v_shift_s = _mm_cvtsi32_si128(static_cast<int>(S));

            auto quant8_ssse3 = [&](const __m128i v16) noexcept -> __m128i {
                const __m128i abs16 = _mm_xor_si128(
                    _mm_min_epi16(_mm_xor_si128(_mm_abs_epi16(v16), sign16), v_uclamp_b), sign16);
                auto div2 = [&](__m128i u64, __m128i *out_rem) noexcept -> __m128i {
                    const __m128i N = _mm_mul_epu32(u64, v_C);
                    const __m128i q_est = _mm_add_epi64(
                        _mm_mul_epu32(u64, v_M_hi),
                        _mm_srli_epi64(_mm_mul_epu32(u64, v_M_lo), 32));
                    const __m128i rem0 = _mm_sub_epi64(N, _mm_mul_epu32(q_est, v_d));
                    const __m128i diff = _mm_sub_epi64(rem0, v_d);
                    const __m128i lt_d = _mm_shuffle_epi32(_mm_srai_epi32(diff, 31), 0xF5);
                    *out_rem = _mm_sub_epi64(rem0, _mm_andnot_si128(lt_d, v_d));
                    return _mm_add_epi64(q_est, _mm_andnot_si128(lt_d, v_one64));
                };
                auto proc4 = [&](__m128i a32_4) noexcept -> __m128i {
                    __m128i rem_a, rem_b;
                    const __m128i q_a = div2(_mm_unpacklo_epi32(a32_4, zero), &rem_a);
                    const __m128i q_b = div2(_mm_unpackhi_epi32(a32_4, zero), &rem_b);
                    const __m128i q0_4 = _mm_or_si128(_mm_shuffle_epi8(q_a, shuf_lo64), _mm_shuffle_epi8(q_b, shuf_hi64));
                    const __m128i rem_4 = _mm_or_si128(_mm_shuffle_epi8(rem_a, shuf_lo64), _mm_shuffle_epi8(rem_b, shuf_hi64));
                    const __m128i rnz4 = _mm_xor_si128(_mm_cmpeq_epi32(rem_4, zero), all_ones);
                    const __m128i q = _mm_srl_epi32(q0_4, v_shift_s);
                    const __m128i rs = _mm_and_si128(q0_4, v_masks32);
                    const __m128i gt_h = _mm_cmpgt_epi32(rs, v_half32);
                    const __m128i eq_h = _mm_cmpeq_epi32(rs, v_half32);
                    const __m128i q_odd = _mm_cmpeq_epi32(_mm_and_si128(q, v_one32), v_one32);
                    const __m128i inc_m = _mm_or_si128(gt_h, _mm_and_si128(eq_h, _mm_or_si128(rnz4, q_odd)));
                    const __m128i q_inc = _mm_sub_epi32(q, inc_m);
                    const __m128i gt_sat = _mm_cmpgt_epi32(q_inc, v_sat32);
                    return _mm_or_si128(_mm_andnot_si128(gt_sat, q_inc), _mm_and_si128(gt_sat, v_sat32));
                };
                const __m128i qv_lo = proc4(_mm_unpacklo_epi16(abs16, zero));
                const __m128i qv_hi = proc4(_mm_unpackhi_epi16(abs16, zero));
                return _mm_sign_epi16(_mm_packs_epi32(qv_lo, qv_hi), v16);
            };

            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    const __m128i v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in16 + i));
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(out16 + i), quant8_ssse3(v16));
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    const __m128i v16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(in16 + i));
                    const __m128i res16 = quant8_ssse3(v16);
                    _mm_storel_epi64(reinterpret_cast<__m128i *>(out8 + i), _mm_packs_epi16(res16, res16));
                }
            }
        }
    }

    bobcat::verify_kern::scalar_normalize_range(src, i, count, op_mode, param_u32, dst, &clamped);
    *out_clamped = clamped;
}

static void score_terms_impl(
    const int16_t *llrs_q8,
    const uint8_t *template_bits_msb,
    size_t count,
    const uint32_t *logadd_floor_q16,
    const uint32_t *logadd_ceil_q16,
    const int64_t *cand_hi_q16,
    size_t skip_idx,
    int64_t tie_floor_q16,
    int64_t *out_lo_q16,
    int64_t *out_hi_q16,
    int64_t *out_aux_q8) noexcept {
    if (llrs_q8 == nullptr) {
        *out_lo_q16 = 0;
        bobcat::verify_kern::scalar_scan_rivals(
            cand_hi_q16, count, skip_idx, tie_floor_q16, out_hi_q16, out_aux_q8);
        return;
    }

    const __m128i zero = _mm_setzero_si128();
    const __m128i bit_pos_mask = _mm_setr_epi16(0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01);
    const __m128i bcast_byte0 = _mm_setzero_si128();
    __m128i dis_acc64 = _mm_setzero_si128();
    int64_t lo = 0;
    int64_t hi = 0;

    size_t i = 0u;
    for (; i + 8u <= count; i += 8u) {
        const __m128i ell = _mm_loadu_si128(reinterpret_cast<const __m128i *>(llrs_q8 + i));
        const __m128i mag16 = _mm_abs_epi16(ell);

        __m128i bit_is_one = zero;
        if (template_bits_msb != nullptr) {
            const __m128i raw_b = _mm_cvtsi32_si128(static_cast<int>(template_bits_msb[i >> 3u]));
            const __m128i b_rep = _mm_and_si128(_mm_shuffle_epi8(raw_b, bcast_byte0), _mm_set1_epi16(0x00FF));
            bit_is_one = _mm_cmpeq_epi16(_mm_and_si128(b_rep, bit_pos_mask), bit_pos_mask);
        }

        const __m128i ell_pos = _mm_cmpgt_epi16(ell, zero);
        const __m128i ell_neg = _mm_cmpgt_epi16(zero, ell);
        const __m128i disagree_mask = _mm_or_si128(
            _mm_and_si128(bit_is_one, ell_pos),
            _mm_andnot_si128(bit_is_one, ell_neg));
        const __m128i dis16 = _mm_and_si128(mag16, disagree_mask);
        const __m128i dis32 = _mm_add_epi32(_mm_unpacklo_epi16(dis16, zero), _mm_unpackhi_epi16(dis16, zero));
        dis_acc64 = _mm_add_epi64(dis_acc64, _mm_add_epi64(_mm_unpacklo_epi32(dis32, zero), _mm_unpackhi_epi32(dis32, zero)));

        if (skip_idx != ~size_t{0}) {
            alignas(16) uint16_t mags[8];
            _mm_store_si128(reinterpret_cast<__m128i *>(mags), mag16);
            for (size_t k = 0u; k < 8u; ++k) {
                const uint32_t m = mags[k];
                if (m != 0u) {
                    const int64_t fc = (m <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m]) : int64_t{1};
                    const int64_t ff = (m <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[m]) : int64_t{0};
                    lo += (int64_t{65536} - fc);
                    hi += (int64_t{65536} - ff);
                }
            }
        }
    }

    alignas(16) int64_t dis_lanes[2];
    _mm_store_si128(reinterpret_cast<__m128i *>(dis_lanes), dis_acc64);
    int64_t dis = dis_lanes[0] + dis_lanes[1];

    bobcat::verify_kern::scalar_score_obs_range(
        llrs_q8, template_bits_msb, i, count, logadd_floor_q16, logadd_ceil_q16, &lo, &hi, &dis, skip_idx != ~size_t{0});
    *out_lo_q16 = lo;
    *out_hi_q16 = hi;
    *out_aux_q8 = dis;
}

static void llr_accumulate_impl(
    int16_t *accum,
    const int8_t *frame_llr,
    const uint8_t *glare_erasure_mask,
    size_t len,
    uint16_t confidence_weight) noexcept {
    const __m128i zero = _mm_setzero_si128();
    const __m128i m128_8 = _mm_set1_epi8(-128);
    const __m128i floor16 = _mm_set1_epi16(-32767);
    const __m128i h16 = _mm_set1_epi16(static_cast<int16_t>(confidence_weight >> 1u));
    const bool w_zero = (confidence_weight == 0u);
    const bool w_odd = ((confidence_weight & 1u) != 0u);
    size_t i = 0u;

    for (; i + 8u <= len; i += 8u) {
        const __m128i acc16 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(accum + i));
        if (w_zero) {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(accum + i), _mm_max_epi16(acc16, floor16));
            continue;
        }
        const __m128i raw8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(frame_llr + i));
        __m128i v8 = _mm_sub_epi8(raw8, _mm_cmpeq_epi8(raw8, m128_8));
        if (glare_erasure_mask != nullptr) {
            const __m128i m8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(glare_erasure_mask + i));
            v8 = _mm_and_si128(v8, _mm_cmpeq_epi8(m8, zero));
        }
        const __m128i v16 = _mm_srai_epi16(_mm_unpacklo_epi8(v8, v8), 8);
        __m128i prod_lo = _mm_madd_epi16(_mm_unpacklo_epi16(v16, v16), h16);
        __m128i prod_hi = _mm_madd_epi16(_mm_unpackhi_epi16(v16, v16), h16);
        if (w_odd) {
            const __m128i vsign = _mm_srai_epi16(v16, 15);
            prod_lo = _mm_add_epi32(prod_lo, _mm_unpacklo_epi16(v16, vsign));
            prod_hi = _mm_add_epi32(prod_hi, _mm_unpackhi_epi16(v16, vsign));
        }
        const __m128i asign = _mm_srai_epi16(acc16, 15);
        const __m128i acc_lo = _mm_unpacklo_epi16(acc16, asign);
        const __m128i acc_hi = _mm_unpackhi_epi16(acc16, asign);
        const __m128i sum_lo = _mm_add_epi32(acc_lo, prod_lo);
        const __m128i sum_hi = _mm_add_epi32(acc_hi, prod_hi);
        const __m128i sat16 = _mm_max_epi16(_mm_packs_epi32(sum_lo, sum_hi), floor16);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(accum + i), sat16);
    }
    bobcat::verify_kern::scalar_llr_accumulate_range(
        accum, frame_llr, glare_erasure_mask, i, len, confidence_weight);
}

static void llr_finalize_i8_impl(
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) noexcept {
    const __m128i floor16 = _mm_set1_epi16(-32767);
    __m128i max_v = _mm_setzero_si128();
    size_t i = 0u;
    for (; i + 8u <= len; i += 8u) {
        const __m128i x16 = _mm_max_epi16(
            _mm_loadu_si128(reinterpret_cast<const __m128i *>(accum + i)), floor16);
        max_v = _mm_max_epi16(max_v, _mm_abs_epi16(x16));
    }
    max_v = _mm_max_epi16(max_v, _mm_srli_si128(max_v, 8));
    max_v = _mm_max_epi16(max_v, _mm_srli_si128(max_v, 4));
    max_v = _mm_max_epi16(max_v, _mm_srli_si128(max_v, 2));
    uint32_t max_abs = static_cast<uint32_t>(_mm_cvtsi128_si32(max_v) & 0xFFFF);
    max_abs = bobcat::verify_kern::scalar_llr_max_abs_range(accum, i, len, max_abs);

    const uint32_t mult_q15 = (max_abs > 127u)
        ? ((uint32_t{127} * uint32_t{32768} + (max_abs >> 1u)) / max_abs)
        : 32768u;

    size_t j = 0u;
    if (max_abs <= 127u) {
        for (; j + 16u <= len; j += 16u) {
            const __m128i a = _mm_max_epi16(
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(accum + j)), floor16);
            const __m128i b = _mm_max_epi16(
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(accum + j + 8u)), floor16);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_llr + j), _mm_packs_epi16(a, b));
        }
    } else {
        const __m128i mult16 = _mm_set1_epi16(static_cast<int16_t>(mult_q15));
        for (; j + 16u <= len; j += 16u) {
            const __m128i xa = _mm_max_epi16(
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(accum + j)), floor16);
            const __m128i xb = _mm_max_epi16(
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(accum + j + 8u)), floor16);
            const __m128i sa = _mm_sign_epi16(_mm_mulhrs_epi16(_mm_abs_epi16(xa), mult16), xa);
            const __m128i sb = _mm_sign_epi16(_mm_mulhrs_epi16(_mm_abs_epi16(xb), mult16), xb);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_llr + j), _mm_packs_epi16(sa, sb));
        }
    }
    bobcat::verify_kern::scalar_llr_finalize_range(accum, out_llr, j, len, max_abs, mult_q15);
}
