
static inline uint64x2_t neon_rne_shr_u64(uint64x2_t prod, uint32_t shift) noexcept {
    const uint64x2_t half_m1 = vdupq_n_u64((uint64_t{1} << (shift - 1u)) - 1u);
    const uint64x2_t one64 = vdupq_n_u64(1u);
    const int64x2_t neg_sh = vdupq_n_s64(-static_cast<int64_t>(shift));
    const uint64x2_t odd = vandq_u64(vshlq_u64(prod, neg_sh), one64);
    const uint64x2_t biased = vaddq_u64(vaddq_u64(prod, half_m1), odd);
    return vshlq_u64(biased, neg_sh);
}

static inline int16x8_t neon_scale8_u16_to_s16(
    uint16x8_t abs_u16, uint16x8_t neg_mask_u16, uint32_t mult_u32, uint32_t shift,
    uint32_t sat_lim, uint32_t *clamped) noexcept {
    const uint32x2_t mult2 = vdup_n_u32(mult_u32);
    const uint64x2_t lim64 = vdupq_n_u64(sat_lim);

    const uint32x4_t u32_lo = vmovl_u16(vget_low_u16(abs_u16));
    const uint32x4_t u32_hi = vmovl_u16(vget_high_u16(abs_u16));

    const uint64x2_t p01 = neon_rne_shr_u64(vmull_u32(vget_low_u32(u32_lo), mult2), shift);
    const uint64x2_t p23 = neon_rne_shr_u64(vmull_u32(vget_high_u32(u32_lo), mult2), shift);
    const uint64x2_t p45 = neon_rne_shr_u64(vmull_u32(vget_low_u32(u32_hi), mult2), shift);
    const uint64x2_t p67 = neon_rne_shr_u64(vmull_u32(vget_high_u32(u32_hi), mult2), shift);

    const uint64x2_t g01 = vcgtq_u64(p01, lim64);
    const uint64x2_t g23 = vcgtq_u64(p23, lim64);
    const uint64x2_t g45 = vcgtq_u64(p45, lim64);
    const uint64x2_t g67 = vcgtq_u64(p67, lim64);
    const uint64x2_t g_any = vorrq_u64(vorrq_u64(g01, g23), vorrq_u64(g45, g67));
    if ((vgetq_lane_u64(g_any, 0) | vgetq_lane_u64(g_any, 1)) != 0u && clamped != nullptr) {
        *clamped = 1u;
    }

    const uint64x2_t c01 = vbslq_u64(g01, lim64, p01);
    const uint64x2_t c23 = vbslq_u64(g23, lim64, p23);
    const uint64x2_t c45 = vbslq_u64(g45, lim64, p45);
    const uint64x2_t c67 = vbslq_u64(g67, lim64, p67);

    const uint32x4_t m_lo = vcombine_u32(vmovn_u64(c01), vmovn_u64(c23));
    const uint32x4_t m_hi = vcombine_u32(vmovn_u64(c45), vmovn_u64(c67));
    const int16x8_t mag_s16 = vreinterpretq_s16_u16(vcombine_u16(vmovn_u32(m_lo), vmovn_u32(m_hi)));
    const int16x8_t neg_s16 = vnegq_s16(mag_s16);
    return vbslq_s16(neg_mask_u16, neg_s16, mag_s16);
}

static void normalize_llr_impl(
    const void *src, size_t count, uint32_t op_mode, uint32_t param_u32,
    void *dst, uint32_t *out_clamped) noexcept {
    uint32_t clamped = 0u;
    size_t i = 0u;
    const int16x8_t zero_s16 = vdupq_n_s16(0);
    const uint16x8_t zero_u16 = vdupq_n_u16(0);

    // At unit Q16 gain only the asymmetric signed minimum needs clipping.
    if (op_mode <= 1u && param_u32 == 65536u) {
        int16_t *out = static_cast<int16_t *>(dst);
        if (op_mode == 1u) {
            const int16_t *in = static_cast<const int16_t *>(src);
            const int16x8_t limit = vdupq_n_s16(-32767);
            int16x8_t lowest = zero_s16;
            for (; i + 8u <= count; i += 8u) {
                const int16x8_t x = vld1q_s16(in + i);
                lowest = vminq_s16(lowest, x);
                vst1q_s16(out + i, vmaxq_s16(x, limit));
            }
            clamped = vminvq_s16(lowest) == -32768;
        } else {
            const int8_t *in = static_cast<const int8_t *>(src);
            const int8x16_t limit = vdupq_n_s8(-127);
            int8x16_t lowest = vdupq_n_s8(0);
            for (; i + 16u <= count; i += 16u) {
                const int8x16_t x = vld1q_s8(in + i);
                lowest = vminq_s8(lowest, x);
                const int8x16_t v = vmaxq_s8(x, limit);
                vst1q_s16(out + i, vshll_n_s8(vget_low_s8(v), 5));
                vst1q_s16(out + i + 8u, vshll_high_n_s8(v, 5));
            }
            clamped = vminvq_s8(lowest) == -128;
        }
    } else if (op_mode == 0u) {
        const int8_t *in8 = static_cast<const int8_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const int16x8_t min8_16 = vdupq_n_s16(-128);
        const int16x8_t rep8_16 = vdupq_n_s16(-127);
        for (; i + 8u <= count; i += 8u) {
            int16x8_t v16 = vmovl_s8(vld1_s8(in8 + i));
            const uint16x8_t is_min = vceqq_s16(v16, min8_16);
            if ((vgetq_lane_u64(vreinterpretq_u64_u16(is_min), 0) |
                 vgetq_lane_u64(vreinterpretq_u64_u16(is_min), 1)) != 0u) {
                clamped = 1u;
                v16 = vbslq_s16(is_min, rep8_16, v16);
            }
            const int16x8_t promoted = vshlq_n_s16(v16, 5);
            const uint16x8_t neg_m = vcltq_s16(promoted, zero_s16);
            const uint16x8_t vu = vreinterpretq_u16_s16(promoted);
            const uint16x8_t abs_u16 = vbslq_u16(neg_m, vsubq_u16(zero_u16, vu), vu);
            const int16x8_t res = neon_scale8_u16_to_s16(abs_u16, neg_m, param_u32, 16u, 32767u, &clamped);
            vst1q_s16(out16 + i, res);
        }
    } else if (op_mode == 1u) {
        const int16_t *in16 = static_cast<const int16_t *>(src);
        int16_t *out16 = static_cast<int16_t *>(dst);
        const int16x8_t min16 = vdupq_n_s16(-32768);
        const int16x8_t rep16 = vdupq_n_s16(-32767);
        for (; i + 8u <= count; i += 8u) {
            int16x8_t v16 = vld1q_s16(in16 + i);
            const uint16x8_t is_min = vceqq_s16(v16, min16);
            if ((vgetq_lane_u64(vreinterpretq_u64_u16(is_min), 0) |
                 vgetq_lane_u64(vreinterpretq_u64_u16(is_min), 1)) != 0u) {
                clamped = 1u;
                v16 = vbslq_s16(is_min, rep16, v16);
            }
            const uint16x8_t neg_m = vcltq_s16(v16, zero_s16);
            const uint16x8_t vu = vreinterpretq_u16_s16(v16);
            const uint16x8_t abs_u16 = vbslq_u16(neg_m, vsubq_u16(zero_u16, vu), vu);
            const int16x8_t res = neon_scale8_u16_to_s16(abs_u16, neg_m, param_u32, 16u, 32767u, &clamped);
            vst1q_s16(out16 + i, res);
        }
    } else if (op_mode == 2u || op_mode == 3u) {
        uint32_t k_log2 = 0u;
        if (bobcat::verify_kern::is_pow2_u32(param_u32, &k_log2)) {
            const int16_t *in16 = static_cast<const int16_t *>(src);
            const uint32_t shift = k_log2 + ((op_mode == 2u) ? 18u : 13u);
            const uint32_t sat_lim = (op_mode == 2u) ? 127u : 32767u;
            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    const int16x8_t v16 = vld1q_s16(in16 + i);
                    const uint16x8_t neg_m = vcltq_s16(v16, zero_s16);
                    const uint16x8_t vu = vreinterpretq_u16_s16(v16);
                    const uint16x8_t abs_u16 = vbslq_u16(neg_m, vsubq_u16(zero_u16, vu), vu);
                    const int16x8_t res = neon_scale8_u16_to_s16(
                        abs_u16, neg_m, static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30),
                        shift, sat_lim, nullptr);
                    vst1q_s16(out16 + i, res);
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    const int16x8_t v16 = vld1q_s16(in16 + i);
                    const uint16x8_t neg_m = vcltq_s16(v16, zero_s16);
                    const uint16x8_t vu = vreinterpretq_u16_s16(v16);
                    const uint16x8_t abs_u16 = vbslq_u16(neg_m, vsubq_u16(zero_u16, vu), vu);
                    const int16x8_t res16 = neon_scale8_u16_to_s16(
                        abs_u16, neg_m, static_cast<uint32_t>(bobcat::verify_kern::kInvLn2Q30),
                        shift, sat_lim, nullptr);
                    vst1_s8(out8 + i, vmovn_s16(res16));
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
            const uint16x8_t v_uclamp = vdupq_n_u16(u_clamp);
            const uint32x2_t v_C2 = vdup_n_u32(static_cast<uint32_t>(C));
            const uint32x2_t v_Mhi2 = vdup_n_u32(static_cast<uint32_t>(M >> 32u));
            const uint32x2_t v_Mlo2 = vdup_n_u32(static_cast<uint32_t>(M & 0xFFFFFFFFULL));
            const uint32x2_t v_d2 = vdup_n_u32(param_u32);
            const uint64x2_t v_d64 = vdupq_n_u64(param_u32);
            const uint64x2_t v_one64 = vdupq_n_u64(1ULL);
            const int32x4_t v_neg_s = vdupq_n_s32(-static_cast<int32_t>(S));
            const uint32x4_t v_half32 = vdupq_n_u32(1u << (S - 1u));
            const uint32x4_t v_masks32 = vdupq_n_u32((1u << S) - 1u);
            const uint32x4_t v_one32 = vdupq_n_u32(1u);
            const uint32x4_t v_sat32 = vdupq_n_u32(sat_lim);
            const uint32x4_t v_zero32 = vdupq_n_u32(0u);

            auto quant8_neon = [&](const int16x8_t v16) noexcept -> int16x8_t {
                const uint16x8_t neg_m = vcltq_s16(v16, zero_s16);
                const uint16x8_t vu = vreinterpretq_u16_s16(v16);
                const uint16x8_t abs_u16 = vminq_u16(vbslq_u16(neg_m, vsubq_u16(zero_u16, vu), vu), v_uclamp);
                auto div2 = [&](uint32x2_t u2, uint32x2_t *out_rem2) noexcept -> uint32x2_t {
                    const uint64x2_t N = vmull_u32(u2, v_C2);
                    const uint64x2_t q_est = vaddq_u64(vmull_u32(u2, v_Mhi2), vshrq_n_u64(vmull_u32(u2, v_Mlo2), 32));
                    uint64x2_t rem = vsubq_u64(N, vmull_u32(vmovn_u64(q_est), v_d2));
                    const uint64x2_t ge_d = vcgeq_u64(rem, v_d64);
                    rem = vsubq_u64(rem, vandq_u64(ge_d, v_d64));
                    const uint64x2_t q0 = vaddq_u64(q_est, vandq_u64(ge_d, v_one64));
                    *out_rem2 = vmovn_u64(rem);
                    return vmovn_u64(q0);
                };
                auto proc4 = [&](uint32x4_t u4) noexcept -> uint32x4_t {
                    uint32x2_t r_lo, r_hi;
                    const uint32x2_t q_lo = div2(vget_low_u32(u4), &r_lo);
                    const uint32x2_t q_hi = div2(vget_high_u32(u4), &r_hi);
                    const uint32x4_t q0_4 = vcombine_u32(q_lo, q_hi);
                    const uint32x4_t rem_4 = vcombine_u32(r_lo, r_hi);
                    const uint32x4_t rnz4 = vmvnq_u32(vceqq_u32(rem_4, v_zero32));
                    const uint32x4_t q = vshlq_u32(q0_4, v_neg_s);
                    const uint32x4_t rs = vandq_u32(q0_4, v_masks32);
                    const uint32x4_t gt_h = vcgtq_u32(rs, v_half32);
                    const uint32x4_t eq_h = vceqq_u32(rs, v_half32);
                    const uint32x4_t q_odd = vtstq_u32(q, v_one32);
                    const uint32x4_t inc_m = vorrq_u32(gt_h, vandq_u32(eq_h, vorrq_u32(rnz4, q_odd)));
                    return vminq_u32(vsubq_u32(q, inc_m), v_sat32);
                };
                const uint32x4_t qv_lo = proc4(vmovl_u16(vget_low_u16(abs_u16)));
                const uint32x4_t qv_hi = proc4(vmovl_u16(vget_high_u16(abs_u16)));
                const int16x8_t mag_s16 = vreinterpretq_s16_u16(vcombine_u16(vmovn_u32(qv_lo), vmovn_u32(qv_hi)));
                return vbslq_s16(neg_m, vnegq_s16(mag_s16), mag_s16);
            };

            if (op_mode == 3u) {
                int16_t *out16 = static_cast<int16_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    vst1q_s16(out16 + i, quant8_neon(vld1q_s16(in16 + i)));
                }
            } else {
                int8_t *out8 = static_cast<int8_t *>(dst);
                for (; i + 8u <= count; i += 8u) {
                    vst1_s8(out8 + i, vmovn_s16(quant8_neon(vld1q_s16(in16 + i))));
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

    static constexpr uint16_t kBitPosArr[8] = { 0x80u, 0x40u, 0x20u, 0x10u, 0x08u, 0x04u, 0x02u, 0x01u };
    const uint16x8_t bit_pos_mask = vld1q_u16(kBitPosArr);
    const int16x8_t zero_s16 = vdupq_n_s16(0);
    const uint16x8_t zero_u16 = vdupq_n_u16(0);
    uint64x2_t dis_acc64 = vdupq_n_u64(0u);
    int64_t lo = 0;
    int64_t hi = 0;
    size_t i = 0u;
    const bool need_common = (skip_idx != ~size_t{0});

    for (; i + 8u <= count; i += 8u) {
        const int16x8_t ell = vld1q_s16(llrs_q8 + i);
        const uint16x8_t ell_neg = vcltq_s16(ell, zero_s16);
        const uint16x8_t ell_pos = vcgtq_s16(ell, zero_s16);
        const uint16x8_t vu = vreinterpretq_u16_s16(ell);
        const uint16x8_t mag16 = vbslq_u16(ell_neg, vsubq_u16(zero_u16, vu), vu);

        uint16x8_t bit_is_one = zero_u16;
        if (template_bits_msb != nullptr) {
            const uint16x8_t b_rep = vdupq_n_u16(static_cast<uint16_t>(template_bits_msb[i >> 3u]));
            bit_is_one = vtstq_u16(b_rep, bit_pos_mask);
        }

        const uint16x8_t disagree_mask = vorrq_u16(
            vandq_u16(bit_is_one, ell_pos),
            vbicq_u16(ell_neg, bit_is_one));
        const uint16x8_t dis16 = vandq_u16(mag16, disagree_mask);
        dis_acc64 = vpadalq_u32(dis_acc64, vpaddlq_u16(dis16));

        if (need_common) {
        const uint64x2_t mag_u64 = vreinterpretq_u64_u16(mag16);
        uint64_t w0 = vgetq_lane_u64(mag_u64, 0);
        uint64_t w1 = vgetq_lane_u64(mag_u64, 1);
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

    int64_t dis = static_cast<int64_t>(vgetq_lane_u64(dis_acc64, 0) + vgetq_lane_u64(dis_acc64, 1));
    bobcat::verify_kern::scalar_score_obs_range(
        llrs_q8, template_bits_msb, i, count, logadd_floor_q16, logadd_ceil_q16, &lo, &hi, &dis, need_common);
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
    const int8x8_t floor8 = vdup_n_s8(-127);
    const int16x8_t floor16 = vdupq_n_s16(-32767);
    const int32x4_t w32 = vdupq_n_s32(static_cast<int32_t>(confidence_weight));
    const bool w_zero = (confidence_weight == 0u);
    size_t i = 0u;

    for (; i + 8u <= len; i += 8u) {
        const int16x8_t acc16 = vld1q_s16(accum + i);
        if (w_zero) {
            vst1q_s16(accum + i, vmaxq_s16(acc16, floor16));
            continue;
        }
        int8x8_t v8 = vmax_s8(vld1_s8(frame_llr + i), floor8);
        if (glare_erasure_mask != nullptr) {
            const uint8x8_t keep = vceqz_u8(vld1_u8(glare_erasure_mask + i));
            v8 = vand_s8(v8, vreinterpret_s8_u8(keep));
        }
        const int16x8_t v16 = vmovl_s8(v8);
        const int32x4_t acc_lo = vmovl_s16(vget_low_s16(acc16));
        const int32x4_t acc_hi = vmovl_s16(vget_high_s16(acc16));
        const int32x4_t sum_lo = vmlaq_s32(acc_lo, vmovl_s16(vget_low_s16(v16)), w32);
        const int32x4_t sum_hi = vmlaq_s32(acc_hi, vmovl_s16(vget_high_s16(v16)), w32);
        const int16x8_t packed = vcombine_s16(vqmovn_s32(sum_lo), vqmovn_s32(sum_hi));
        vst1q_s16(accum + i, vmaxq_s16(packed, floor16));
    }
    bobcat::verify_kern::scalar_llr_accumulate_range(
        accum, frame_llr, glare_erasure_mask, i, len, confidence_weight);
}

static void llr_finalize_i8_impl(
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) noexcept {
    const int16x8_t zero16 = vdupq_n_s16(0);
    const int16x8_t floor16 = vdupq_n_s16(-32767);
    int16x8_t max_v = zero16;
    size_t i = 0u;
    for (; i + 8u <= len; i += 8u) {
        const int16x8_t x16 = vmaxq_s16(vld1q_s16(accum + i), floor16);
        max_v = vmaxq_s16(max_v, vabsq_s16(x16));
    }
    int16x4_t m4 = vmax_s16(vget_low_s16(max_v), vget_high_s16(max_v));
    m4 = vpmax_s16(m4, m4);
    m4 = vpmax_s16(m4, m4);
    uint32_t max_abs = static_cast<uint32_t>(vget_lane_s16(m4, 0));
    max_abs = bobcat::verify_kern::scalar_llr_max_abs_range(accum, i, len, max_abs);

    const uint32_t mult_q15 = (max_abs > 127u)
        ? ((uint32_t{127} * uint32_t{32768} + (max_abs >> 1u)) / max_abs)
        : 32768u;

    size_t j = 0u;
    if (max_abs <= 127u) {
        for (; j + 8u <= len; j += 8u) {
            const int16x8_t x16 = vmaxq_s16(vld1q_s16(accum + j), floor16);
            vst1_s8(out_llr + j, vmovn_s16(x16));
        }
    } else {
        const int16x8_t mult16 = vdupq_n_s16(static_cast<int16_t>(mult_q15));
        for (; j + 8u <= len; j += 8u) {
            const int16x8_t x16 = vmaxq_s16(vld1q_s16(accum + j), floor16);
            const int16x8_t sc16 = vqrdmulhq_s16(vabsq_s16(x16), mult16);
            const uint16x8_t neg_m = vcltq_s16(x16, zero16);
            const int16x8_t s16 = vbslq_s16(neg_m, vnegq_s16(sc16), sc16);
            vst1_s8(out_llr + j, vmovn_s16(s16));
        }
    }
    bobcat::verify_kern::scalar_llr_finalize_range(accum, out_llr, j, len, max_abs, mult_q15);
}
