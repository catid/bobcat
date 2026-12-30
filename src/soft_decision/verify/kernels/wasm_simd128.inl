/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Verify WebAssembly SIMD128 kernels (zero FP ops)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

static inline v128_t wasm_rne_shr_u64(v128_t prod, uint32_t shift) noexcept {
    const v128_t half_m1 = wasm_u64x2_splat((uint64_t{1} << (shift - 1u)) - 1u);
    const v128_t one64 = wasm_u64x2_splat(1u);
    const v128_t odd = wasm_v128_and(wasm_u64x2_shr(prod, shift), one64);
    const v128_t biased = wasm_i64x2_add(wasm_i64x2_add(prod, half_m1), odd);
    return wasm_u64x2_shr(biased, shift);
}

static inline v128_t wasm_scale8_u16_to_s16(
    v128_t abs_u16, v128_t neg_mask_u16, uint32_t mult_u32, uint32_t shift,
    uint32_t sat_lim, uint32_t *clamped) noexcept {
    const v128_t mult32 = wasm_u32x4_splat(mult_u32);
    const v128_t lim64 = wasm_u64x2_splat(sat_lim);

    const v128_t u32_lo = wasm_u32x4_extend_low_u16x8(abs_u16);
    const v128_t u32_hi = wasm_u32x4_extend_high_u16x8(abs_u16);

    const v128_t p01 = wasm_rne_shr_u64(wasm_u64x2_extmul_low_u32x4(u32_lo, mult32), shift);
    const v128_t p23 = wasm_rne_shr_u64(wasm_u64x2_extmul_high_u32x4(u32_lo, mult32), shift);
    const v128_t p45 = wasm_rne_shr_u64(wasm_u64x2_extmul_low_u32x4(u32_hi, mult32), shift);
    const v128_t p67 = wasm_rne_shr_u64(wasm_u64x2_extmul_high_u32x4(u32_hi, mult32), shift);

    const v128_t g01 = wasm_i64x2_gt(p01, lim64);
    const v128_t g23 = wasm_i64x2_gt(p23, lim64);
    const v128_t g45 = wasm_i64x2_gt(p45, lim64);
    const v128_t g67 = wasm_i64x2_gt(p67, lim64);
    if (clamped != nullptr) {
        const v128_t g_any = wasm_v128_or(wasm_v128_or(g01, g23), wasm_v128_or(g45, g67));
        if (wasm_v128_any_true(g_any)) {
            *clamped = 1u;
        }
    }

    const v128_t c01 = wasm_v128_bitselect(lim64, p01, g01);
    const v128_t c23 = wasm_v128_bitselect(lim64, p23, g23);
    const v128_t c45 = wasm_v128_bitselect(lim64, p45, g45);
    const v128_t c67 = wasm_v128_bitselect(lim64, p67, g67);

    const v128_t m_lo = wasm_i32x4_shuffle(c01, c23, 0, 2, 4, 6);
    const v128_t m_hi = wasm_i32x4_shuffle(c45, c67, 0, 2, 4, 6);
    const v128_t mag_s16 = wasm_i16x8_narrow_i32x4(m_lo, m_hi);
    const v128_t neg_s16 = wasm_i16x8_neg(mag_s16);
    return wasm_v128_bitselect(neg_s16, mag_s16, neg_mask_u16);
}

// Exact 32-bit u16->u32 extmul RNE quantizer for 17 <= shift <= 46:
// Since kInvLn2Q30 = 1549082005 = (23637 << 16) + 16789 is odd and |y| <= 32768 < 2^(shift-1),
// exact halfway ties never occur and ((|y| * kInvLn2Q30) >> 16) == |y|*23637 + ((|y|*16789) >> 16) < 2^30.
// Zero-variable-shift q15mulr_sat fastpath for 33 <= shift <= 47 (s = shift - 32 in [1..15]):
// U = ((|y|*K_HI + ((|y|*K_LO) >> 16)) >> 16) in [0..11818], mul16 = 1 << (15 - s) in [1..16384].
// q15mulr_sat(U, mul16) == (U * 2^(15-s) + 2^14) >> 15 == (U + 2^(s-1)) >> s identically!
static inline v128_t wasm_quant8_q15_fast(
    v128_t v16, v128_t k_hi_v, v128_t k_lo_v, v128_t mul16_v) noexcept {
    const v128_t abs_u16 = wasm_i16x8_abs(v16);
    const v128_t sign16 = wasm_i16x8_shr(v16, 15);
    const v128_t u32_lo = wasm_i32x4_add(
        wasm_u32x4_extmul_low_u16x8(abs_u16, k_hi_v),
        wasm_u32x4_shr(wasm_u32x4_extmul_low_u16x8(abs_u16, k_lo_v), 16));
    const v128_t u32_hi = wasm_i32x4_add(
        wasm_u32x4_extmul_high_u16x8(abs_u16, k_hi_v),
        wasm_u32x4_shr(wasm_u32x4_extmul_high_u16x8(abs_u16, k_lo_v), 16));
    const v128_t u16_hi = wasm_i16x8_shuffle(u32_lo, u32_hi, 1, 3, 5, 7, 9, 11, 13, 15);
    const v128_t mag16 = wasm_i16x8_q15mulr_sat(u16_hi, mul16_v);
    return wasm_i16x8_sub(wasm_v128_xor(mag16, sign16), sign16);
}

template <bool Clamp32>
static inline v128_t wasm_quant8_pow2_fast(
    v128_t v16, v128_t k_hi_v, v128_t k_lo_v, v128_t bias_v, uint32_t t, v128_t sat32_v) noexcept {
    const v128_t abs_u16 = wasm_i16x8_abs(v16);
    const v128_t sign16 = wasm_i16x8_shr(v16, 15);
    const v128_t acc_lo = wasm_i32x4_add(
        wasm_i32x4_add(wasm_u32x4_extmul_low_u16x8(abs_u16, k_hi_v),
                       wasm_u32x4_shr(wasm_u32x4_extmul_low_u16x8(abs_u16, k_lo_v), 16)),
        bias_v);
    const v128_t acc_hi = wasm_i32x4_add(
        wasm_i32x4_add(wasm_u32x4_extmul_high_u16x8(abs_u16, k_hi_v),
                       wasm_u32x4_shr(wasm_u32x4_extmul_high_u16x8(abs_u16, k_lo_v), 16)),
        bias_v);
    v128_t q_lo = wasm_u32x4_shr(acc_lo, t);
    v128_t q_hi = wasm_u32x4_shr(acc_hi, t);
    if constexpr (Clamp32) {
        q_lo = wasm_i32x4_min(q_lo, sat32_v);
        q_hi = wasm_i32x4_min(q_hi, sat32_v);
    }
    const v128_t mag16 = wasm_i16x8_narrow_i32x4(q_lo, q_hi);
    return wasm_i16x8_sub(wasm_v128_xor(mag16, sign16), sign16);
}

static void normalize_llr_impl(
    const void *src, size_t count, uint32_t op_mode, uint32_t param_u32,
    void *dst, uint32_t *out_clamped) noexcept {
    uint32_t clamped = 0u;
    size_t i = 0u;
    const v128_t zero16 = wasm_i16x8_const_splat(0);

    if (op_mode <= 1u && param_u32 == 65536u) {
        int16_t *out = static_cast<int16_t *>(dst);
        if (op_mode == 1u) {
            const int16_t *in = static_cast<const int16_t *>(src);
            const v128_t limit = wasm_i16x8_const_splat(-32767);
            const v128_t min16 = wasm_i16x8_const_splat(-32768);
            v128_t any_min = zero16;
            for (; i + 8u <= count; i += 8u) {
                const v128_t x = wasm_v128_load(in + i);
                any_min = wasm_v128_or(any_min, wasm_i16x8_eq(x, min16));
                wasm_v128_store(out + i, wasm_i16x8_max(x, limit));
            }
            if (wasm_v128_any_true(any_min)) {
                clamped = 1u;
            }
        } else {
            const int8_t *in = static_cast<const int8_t *>(src);
            const v128_t limit = wasm_i8x16_const_splat(-127);
            const v128_t min8 = wasm_i8x16_const_splat(-128);
            v128_t any_min = zero16;
            for (; i + 16u <= count; i += 16u) {
                const v128_t x = wasm_v128_load(in + i);
                any_min = wasm_v128_or(any_min, wasm_i8x16_eq(x, min8));
                const v128_t v = wasm_i8x16_max(x, limit);
                wasm_v128_store(out + i, wasm_i16x8_shl(wasm_i16x8_extend_low_i8x16(v), 5));
                wasm_v128_store(out + i + 8u, wasm_i16x8_shl(wasm_i16x8_extend_high_i8x16(v), 5));
            }
            if (wasm_v128_any_true(any_min)) {
                clamped = 1u;
            }
        }
    } else if (op_mode == 0u) {
        const int8_t *in8 = static_cast<const int8_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const v128_t min8_16 = wasm_i16x8_const_splat(-128);
        const v128_t rep8_16 = wasm_i16x8_const_splat(-127);
        for (; i + 8u <= count; i += 8u) {
            v128_t v16 = wasm_i16x8_load8x8(in8 + i);
            const v128_t is_min = wasm_i16x8_eq(v16, min8_16);
            if (wasm_v128_any_true(is_min)) {
                clamped = 1u;
                v16 = wasm_v128_bitselect(rep8_16, v16, is_min);
            }
            const v128_t promoted = wasm_i16x8_shl(v16, 5);
            const v128_t neg_m = wasm_i16x8_lt(promoted, zero16);
            const v128_t abs_u16 = wasm_i16x8_abs(promoted);
            const v128_t res = wasm_scale8_u16_to_s16(abs_u16, neg_m, param_u32, 16u, 32767u, &clamped);
            wasm_v128_store(out16 + i, res);
        }
    } else if (op_mode == 1u) {
        const int16_t *in16 = static_cast<const int16_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const v128_t min16 = wasm_i16x8_const_splat(-32768);
        const v128_t rep16 = wasm_i16x8_const_splat(-32767);
        for (; i + 8u <= count; i += 8u) {
            v128_t v16 = wasm_v128_load(in16 + i);
            const v128_t is_min = wasm_i16x8_eq(v16, min16);
            if (wasm_v128_any_true(is_min)) {
                clamped = 1u;
                v16 = wasm_v128_bitselect(rep16, v16, is_min);
            }
            const v128_t neg_m = wasm_i16x8_lt(v16, zero16);
            const v128_t abs_u16 = wasm_i16x8_abs(v16);
            const v128_t res = wasm_scale8_u16_to_s16(abs_u16, neg_m, param_u32, 16u, 32767u, &clamped);
            wasm_v128_store(out16 + i, res);
        }
    } else if (op_mode == 2u || op_mode == 3u) {
        uint32_t k_log2 = 0u;
        if (bobcat::verify_kern::is_pow2_u32(param_u32, &k_log2)) {
            const int16_t *in16 = static_cast<const int16_t *>(src);
            const uint32_t shift = k_log2 + ((op_mode == 2u) ? 18u : 13u);
            if (shift >= 48u) {
                if (op_mode == 2u) {
                    int8_t *out8 = static_cast<int8_t *>(dst);
                    for (; i + 16u <= count; i += 16u) {
                        wasm_v128_store(out8 + i, zero16);
                    }
                } else {
                    int16_t *out16 = static_cast<int16_t *>(dst);
                    for (; i + 8u <= count; i += 8u) {
                        wasm_v128_store(out16 + i, zero16);
                    }
                }
            } else if (shift >= 33u) {
                const uint32_t s = shift - 32u;
                const v128_t k_hi_v = wasm_u16x8_const_splat(static_cast<uint16_t>(bobcat::verify_kern::kInvLn2Q30 >> 16u));
                const v128_t k_lo_v = wasm_u16x8_const_splat(static_cast<uint16_t>(bobcat::verify_kern::kInvLn2Q30 & 0xFFFFu));
                const v128_t mul16_v = wasm_i16x8_splat(static_cast<int16_t>(uint32_t{1} << (15u - s)));
                if (op_mode == 2u) {
                    int8_t *out8 = static_cast<int8_t *>(dst);
                    const v128_t floor8 = wasm_i8x16_const_splat(-127);
                    for (; i + 16u <= count; i += 16u) {
                        const v128_t s0 = wasm_quant8_q15_fast(wasm_v128_load(in16 + i), k_hi_v, k_lo_v, mul16_v);
                        const v128_t s1 = wasm_quant8_q15_fast(wasm_v128_load(in16 + i + 8u), k_hi_v, k_lo_v, mul16_v);
                        wasm_v128_store(out8 + i, wasm_i8x16_max(wasm_i8x16_narrow_i16x8(s0, s1), floor8));
                    }
                } else {
                    int16_t *out16 = static_cast<int16_t *>(dst);
                    for (; i + 8u <= count; i += 8u) {
                        wasm_v128_store(out16 + i, wasm_quant8_q15_fast(wasm_v128_load(in16 + i), k_hi_v, k_lo_v, mul16_v));
                    }
                }
            } else if (shift >= 17u) {
                const uint32_t t = shift - 16u;
                const v128_t k_hi_v = wasm_u16x8_const_splat(static_cast<uint16_t>(bobcat::verify_kern::kInvLn2Q30 >> 16u));
                const v128_t k_lo_v = wasm_u16x8_const_splat(static_cast<uint16_t>(bobcat::verify_kern::kInvLn2Q30 & 0xFFFFu));
                const v128_t bias_v = wasm_u32x4_splat(uint32_t{1} << (t - 1u));
                if (op_mode == 2u) {
                    int8_t *out8 = static_cast<int8_t *>(dst);
                    const v128_t floor8 = wasm_i8x16_const_splat(-127);
                    const v128_t sat32 = wasm_i32x4_const_splat(127);
                    if (t >= 16u) {
                        for (; i + 16u <= count; i += 16u) {
                            const v128_t s0 = wasm_quant8_pow2_fast<false>(
                                wasm_v128_load(in16 + i), k_hi_v, k_lo_v, bias_v, t, sat32);
                            const v128_t s1 = wasm_quant8_pow2_fast<false>(
                                wasm_v128_load(in16 + i + 8u), k_hi_v, k_lo_v, bias_v, t, sat32);
                            wasm_v128_store(out8 + i, wasm_i8x16_max(wasm_i8x16_narrow_i16x8(s0, s1), floor8));
                        }
                    } else {
                        for (; i + 16u <= count; i += 16u) {
                            const v128_t s0 = wasm_quant8_pow2_fast<true>(
                                wasm_v128_load(in16 + i), k_hi_v, k_lo_v, bias_v, t, sat32);
                            const v128_t s1 = wasm_quant8_pow2_fast<true>(
                                wasm_v128_load(in16 + i + 8u), k_hi_v, k_lo_v, bias_v, t, sat32);
                            wasm_v128_store(out8 + i, wasm_i8x16_narrow_i16x8(s0, s1));
                        }
                    }
                } else {
                    int16_t *out16 = static_cast<int16_t *>(dst);
                    const v128_t sat32 = wasm_i32x4_const_splat(32767);
                    if (t >= 16u) {
                        for (; i + 8u <= count; i += 8u) {
                            wasm_v128_store(out16 + i, wasm_quant8_pow2_fast<false>(
                                wasm_v128_load(in16 + i), k_hi_v, k_lo_v, bias_v, t, sat32));
                        }
                    } else {
                        for (; i + 8u <= count; i += 8u) {
                            wasm_v128_store(out16 + i, wasm_quant8_pow2_fast<true>(
                                wasm_v128_load(in16 + i), k_hi_v, k_lo_v, bias_v, t, sat32));
                        }
                    }
                }
            } else {
                // 13 <= shift <= 16 (op_mode == 3, k_log2 <= 3)
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    const v128_t v16 = wasm_v128_load(in16 + i);
                    const v128_t neg_m = wasm_i16x8_lt(v16, zero16);
                    const v128_t abs_u16 = wasm_i16x8_abs(v16);
                    const v128_t res = wasm_scale8_u16_to_s16(
                        abs_u16, neg_m, static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30),
                        shift, 32767u, nullptr);
                    wasm_v128_store(out16 + i, res);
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
            const v128_t v_uclamp = wasm_u16x8_splat(u_clamp);
            const v128_t v_C32 = wasm_u32x4_splat(static_cast<uint32_t>(C));
            const v128_t v_Mhi32 = wasm_u32x4_splat(static_cast<uint32_t>(M >> 32u));
            const v128_t v_Mlo32 = wasm_u32x4_splat(static_cast<uint32_t>(M & 0xFFFFFFFFULL));
            const v128_t v_d32 = wasm_u32x4_splat(param_u32);
            const v128_t v_d64 = wasm_u64x2_splat(param_u32);
            const v128_t v_one64 = wasm_u64x2_splat(1ULL);
            const v128_t v_half32 = wasm_u32x4_splat(1u << (S - 1u));
            const v128_t v_masks32 = wasm_u32x4_splat((1u << S) - 1u);
            const v128_t v_one32 = wasm_u32x4_splat(1u);
            const v128_t v_sat32 = wasm_u32x4_splat(sat_lim);

            auto quant8_wasm = [&](const v128_t v16) noexcept -> v128_t {
                const v128_t neg_m = wasm_i16x8_lt(v16, zero16);
                const v128_t abs_u16 = wasm_u16x8_min(wasm_i16x8_abs(v16), v_uclamp);
                auto proc4 = [&](v128_t u4) noexcept -> v128_t {
                    const v128_t N_lo = wasm_u64x2_extmul_low_u32x4(u4, v_C32);
                    const v128_t N_hi = wasm_u64x2_extmul_high_u32x4(u4, v_C32);
                    const v128_t qe_lo = wasm_i64x2_add(
                        wasm_u64x2_extmul_low_u32x4(u4, v_Mhi32),
                        wasm_u64x2_shr(wasm_u64x2_extmul_low_u32x4(u4, v_Mlo32), 32));
                    const v128_t qe_hi = wasm_i64x2_add(
                        wasm_u64x2_extmul_high_u32x4(u4, v_Mhi32),
                        wasm_u64x2_shr(wasm_u64x2_extmul_high_u32x4(u4, v_Mlo32), 32));
                    const v128_t qe_32 = wasm_i32x4_shuffle(qe_lo, qe_hi, 0, 2, 4, 6);
                    v128_t rem_lo = wasm_i64x2_sub(N_lo, wasm_u64x2_extmul_low_u32x4(qe_32, v_d32));
                    v128_t rem_hi = wasm_i64x2_sub(N_hi, wasm_u64x2_extmul_high_u32x4(qe_32, v_d32));
                    const v128_t lt_lo = wasm_i64x2_lt(wasm_i64x2_sub(rem_lo, v_d64), zero16);
                    const v128_t lt_hi = wasm_i64x2_lt(wasm_i64x2_sub(rem_hi, v_d64), zero16);
                    rem_lo = wasm_i64x2_sub(rem_lo, wasm_v128_andnot(v_d64, lt_lo));
                    rem_hi = wasm_i64x2_sub(rem_hi, wasm_v128_andnot(v_d64, lt_hi));
                    const v128_t q0_lo = wasm_i64x2_add(qe_lo, wasm_v128_andnot(v_one64, lt_lo));
                    const v128_t q0_hi = wasm_i64x2_add(qe_hi, wasm_v128_andnot(v_one64, lt_hi));
                    const v128_t q0_4 = wasm_i32x4_shuffle(q0_lo, q0_hi, 0, 2, 4, 6);
                    const v128_t rem_4 = wasm_i32x4_shuffle(rem_lo, rem_hi, 0, 2, 4, 6);
                    const v128_t rnz4 = wasm_i32x4_ne(rem_4, zero16);
                    const v128_t q = wasm_u32x4_shr(q0_4, S);
                    const v128_t rs = wasm_v128_and(q0_4, v_masks32);
                    const v128_t gt_h = wasm_u32x4_gt(rs, v_half32);
                    const v128_t eq_h = wasm_i32x4_eq(rs, v_half32);
                    const v128_t q_odd = wasm_i32x4_eq(wasm_v128_and(q, v_one32), v_one32);
                    const v128_t inc_m = wasm_v128_or(gt_h, wasm_v128_and(eq_h, wasm_v128_or(rnz4, q_odd)));
                    return wasm_u32x4_min(wasm_i32x4_sub(q, inc_m), v_sat32);
                };
                const v128_t qv_lo = proc4(wasm_u32x4_extend_low_u16x8(abs_u16));
                const v128_t qv_hi = proc4(wasm_u32x4_extend_high_u16x8(abs_u16));
                const v128_t mag16 = wasm_i16x8_narrow_i32x4(qv_lo, qv_hi);
                return wasm_v128_bitselect(wasm_i16x8_neg(mag16), mag16, neg_m);
            };

            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    wasm_v128_store(out16 + i, quant8_wasm(wasm_v128_load(in16 + i)));
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 16u <= count; i += 16u) {
                    const v128_t r0 = quant8_wasm(wasm_v128_load(in16 + i));
                    const v128_t r1 = quant8_wasm(wasm_v128_load(in16 + i + 8u));
                    wasm_v128_store(out8 + i, wasm_i8x16_narrow_i16x8(r0, r1));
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

    const v128_t zero = wasm_i16x8_const_splat(0);
    const v128_t bit_pos_mask = wasm_u16x8_const(0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u);
    v128_t dis_acc64 = wasm_i64x2_const_splat(0);
    int64_t lo = 0;
    int64_t hi = 0;
    size_t i = 0u;
    const bool need_common = (skip_idx != ~size_t{0});

    for (; i + 8u <= count; i += 8u) {
        const v128_t ell = wasm_v128_load(llrs_q8 + i);
        const v128_t mag16 = wasm_i16x8_abs(ell);

        v128_t bit_is_one = zero;
        if (template_bits_msb != nullptr) {
            const v128_t b_rep = wasm_u16x8_splat(static_cast<uint16_t>(template_bits_msb[i >> 3u]));
            bit_is_one = wasm_i16x8_eq(wasm_v128_and(b_rep, bit_pos_mask), bit_pos_mask);
        }

        const v128_t ell_pos = wasm_i16x8_gt(ell, zero);
        const v128_t ell_neg = wasm_i16x8_lt(ell, zero);
        const v128_t disagree_mask = wasm_v128_or(
            wasm_v128_and(bit_is_one, ell_pos),
            wasm_v128_andnot(ell_neg, bit_is_one));
        const v128_t dis16 = wasm_v128_and(mag16, disagree_mask);
        const v128_t dis32 = wasm_u32x4_extadd_pairwise_u16x8(dis16);
        dis_acc64 = wasm_i64x2_add(
            dis_acc64,
            wasm_i64x2_add(wasm_u64x2_extend_low_u32x4(dis32), wasm_u64x2_extend_high_u32x4(dis32)));

        if (need_common && wasm_v128_any_true(mag16)) {
            uint64_t w0 = wasm_u64x2_extract_lane(mag16, 0);
            uint64_t w1 = wasm_u64x2_extract_lane(mag16, 1);
            for (uint32_t k = 0u; k < 4u; ++k) {
                const uint32_t m0 = static_cast<uint32_t>(w0 & 0xFFFFu);
                w0 >>= 16u;
                if (m0 != 0u) {
                    const int64_t fc0 = (m0 <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m0]) : int64_t{1};
                    const int64_t ff0 = (m0 <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[m0]) : int64_t{0};
                    lo += (int64_t{65536} - fc0);
                    hi += (int64_t{65536} - ff0);
                }
                const uint32_t m1 = static_cast<uint32_t>(w1 & 0xFFFFu);
                w1 >>= 16u;
                if (m1 != 0u) {
                    const int64_t fc1 = (m1 <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m1]) : int64_t{1};
                    const int64_t ff1 = (m1 <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[m1]) : int64_t{0};
                    lo += (int64_t{65536} - fc1);
                    hi += (int64_t{65536} - ff1);
                }
            }
        }
    }

    int64_t dis = wasm_i64x2_extract_lane(dis_acc64, 0) + wasm_i64x2_extract_lane(dis_acc64, 1);
    bobcat::verify_kern::scalar_score_obs_range(
        llrs_q8, template_bits_msb, i, count, logadd_floor_q16, logadd_ceil_q16,
        &lo, &hi, &dis, need_common);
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
    const v128_t zero = wasm_i8x16_const_splat(0);
    const v128_t floor8 = wasm_i8x16_const_splat(-127);
    const v128_t floor16 = wasm_i16x8_const_splat(-32767);
    size_t i = 0u;

    if (confidence_weight == 0u) {
        for (; i + 8u <= len; i += 8u) {
            wasm_v128_store(accum + i, wasm_i16x8_max(wasm_v128_load(accum + i), floor16));
        }
    } else if (confidence_weight <= 258u) {
        // |v8_clamped| <= 127 and weight <= 258 => product in [-32766, +32766], exact in i16x8!
        const v128_t w16 = wasm_i16x8_splat(static_cast<int16_t>(confidence_weight));
        for (; i + 16u <= len; i += 16u) {
            v128_t v8 = wasm_i8x16_max(wasm_v128_load(frame_llr + i), floor8);
            if (glare_erasure_mask != nullptr) {
                v8 = wasm_v128_and(v8, wasm_i8x16_eq(wasm_v128_load(glare_erasure_mask + i), zero));
            }
            const v128_t d0 = wasm_i16x8_mul(wasm_i16x8_extend_low_i8x16(v8), w16);
            const v128_t d1 = wasm_i16x8_mul(wasm_i16x8_extend_high_i8x16(v8), w16);
            const v128_t a0 = wasm_i16x8_max(wasm_i16x8_add_sat(wasm_v128_load(accum + i), d0), floor16);
            const v128_t a1 = wasm_i16x8_max(wasm_i16x8_add_sat(wasm_v128_load(accum + i + 8u), d1), floor16);
            wasm_v128_store(accum + i, a0);
            wasm_v128_store(accum + i + 8u, a1);
        }
    } else if (confidence_weight <= 32767u) {
        // Fits signed int16_t: use i32x4.extmul_low/high_i16x8 (saves 2 widening ops per 8 lanes).
        const v128_t w16 = wasm_i16x8_splat(static_cast<int16_t>(confidence_weight));
        for (; i + 8u <= len; i += 8u) {
            const v128_t acc16 = wasm_v128_load(accum + i);
            v128_t v8 = wasm_i8x16_max(wasm_v128_load64_zero(frame_llr + i), floor8);
            if (glare_erasure_mask != nullptr) {
                v8 = wasm_v128_and(v8, wasm_i8x16_eq(wasm_v128_load64_zero(glare_erasure_mask + i), zero));
            }
            const v128_t v16 = wasm_i16x8_extend_low_i8x16(v8);
            const v128_t sum_lo = wasm_i32x4_add(wasm_i32x4_extend_low_i16x8(acc16),
                                                 wasm_i32x4_extmul_low_i16x8(v16, w16));
            const v128_t sum_hi = wasm_i32x4_add(wasm_i32x4_extend_high_i16x8(acc16),
                                                 wasm_i32x4_extmul_high_i16x8(v16, w16));
            wasm_v128_store(accum + i, wasm_i16x8_max(wasm_i16x8_narrow_i32x4(sum_lo, sum_hi), floor16));
        }
    } else {
        const v128_t w32 = wasm_i32x4_splat(static_cast<int32_t>(confidence_weight));
        for (; i + 8u <= len; i += 8u) {
            const v128_t acc16 = wasm_v128_load(accum + i);
            v128_t v8 = wasm_i8x16_max(wasm_v128_load64_zero(frame_llr + i), floor8);
            if (glare_erasure_mask != nullptr) {
                v8 = wasm_v128_and(v8, wasm_i8x16_eq(wasm_v128_load64_zero(glare_erasure_mask + i), zero));
            }
            const v128_t v16 = wasm_i16x8_extend_low_i8x16(v8);
            const v128_t sum_lo = wasm_i32x4_add(wasm_i32x4_extend_low_i16x8(acc16),
                                                 wasm_i32x4_mul(wasm_i32x4_extend_low_i16x8(v16), w32));
            const v128_t sum_hi = wasm_i32x4_add(wasm_i32x4_extend_high_i16x8(acc16),
                                                 wasm_i32x4_mul(wasm_i32x4_extend_high_i16x8(v16), w32));
            wasm_v128_store(accum + i, wasm_i16x8_max(wasm_i16x8_narrow_i32x4(sum_lo, sum_hi), floor16));
        }
    }
    bobcat::verify_kern::scalar_llr_accumulate_range(
        accum, frame_llr, glare_erasure_mask, i, len, confidence_weight);
}

static void llr_finalize_i8_impl(
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) noexcept {
    const v128_t zero16 = wasm_i16x8_const_splat(0);
    const v128_t floor16 = wasm_i16x8_const_splat(-32767);
    v128_t max_v = zero16;
    size_t i = 0u;
    for (; i + 8u <= len; i += 8u) {
        const v128_t x16 = wasm_i16x8_max(wasm_v128_load(accum + i), floor16);
        max_v = wasm_u16x8_max(max_v, wasm_i16x8_abs(x16));
    }
    max_v = wasm_u16x8_max(max_v, wasm_i32x4_shuffle(max_v, max_v, 2, 3, 0, 1));
    max_v = wasm_u16x8_max(max_v, wasm_i32x4_shuffle(max_v, max_v, 1, 0, 3, 2));
    const uint32_t m32 = wasm_u32x4_extract_lane(max_v, 0);
    const uint32_t m0 = m32 & 0xFFFFu;
    const uint32_t m1 = m32 >> 16u;
    uint32_t max_abs = (m0 > m1) ? m0 : m1;
    max_abs = bobcat::verify_kern::scalar_llr_max_abs_range(accum, i, len, max_abs);

    const uint32_t mult_q15 = (max_abs > 127u)
        ? ((uint32_t{127} * uint32_t{32768} + (max_abs >> 1u)) / max_abs)
        : 32768u;

    size_t j = 0u;
    if (max_abs <= 127u) {
        for (; j + 16u <= len; j += 16u) {
            const v128_t a = wasm_i16x8_max(wasm_v128_load(accum + j), floor16);
            const v128_t b = wasm_i16x8_max(wasm_v128_load(accum + j + 8u), floor16);
            wasm_v128_store(out_llr + j, wasm_i8x16_narrow_i16x8(a, b));
        }
    } else {
        const v128_t mult16 = wasm_i16x8_splat(static_cast<int16_t>(mult_q15));
        for (; j + 16u <= len; j += 16u) {
            const v128_t xa = wasm_i16x8_max(wasm_v128_load(accum + j), floor16);
            const v128_t xb = wasm_i16x8_max(wasm_v128_load(accum + j + 8u), floor16);
            const v128_t sca = wasm_i16x8_q15mulr_sat(wasm_i16x8_abs(xa), mult16);
            const v128_t scb = wasm_i16x8_q15mulr_sat(wasm_i16x8_abs(xb), mult16);
            const v128_t sa = wasm_v128_bitselect(wasm_i16x8_neg(sca), sca, wasm_i16x8_lt(xa, zero16));
            const v128_t sb = wasm_v128_bitselect(wasm_i16x8_neg(scb), scb, wasm_i16x8_lt(xb, zero16));
            wasm_v128_store(out_llr + j, wasm_i8x16_narrow_i16x8(sa, sb));
        }
    }
    bobcat::verify_kern::scalar_llr_finalize_range(accum, out_llr, j, len, max_abs, mult_q15);
}
