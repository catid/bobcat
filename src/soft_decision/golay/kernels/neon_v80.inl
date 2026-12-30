#include <string.h>
static void turyn_ml_impl(
    const int16_t *llr_q8_24,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    using namespace golay_kern;

    // 1. Walsh transforms stored directly to out_w3x64 (zero stack vector buffers)
    for (uint32_t blk = 0u; blk < 3u; ++blk) {
        for (uint32_t half = 0u; half < 2u; ++half) {
            const uint32_t t_off = half * 4u;
            int32x4_t r0, r1, r2, r3, r4, r5, r6, r7;
            #define NEON_LOAD_ROW(U, REG)                                                                   \
                do {                                                                                        \
                    const int32x4_t v = vdupq_n_s32(                                                        \
                        static_cast<int32_t>(llr_q8_24[kTurynWireIdx24[blk * 8u + (U)]]));                   \
                    const int32x4_t m = vld1q_s32(kTurynTNegMask64 + (U) * 8u + t_off);                     \
                    (REG) = vsubq_s32(veorq_s32(v, m), m);                                                  \
                } while (0)
            NEON_LOAD_ROW(0u, r0);
            NEON_LOAD_ROW(1u, r1);
            NEON_LOAD_ROW(2u, r2);
            NEON_LOAD_ROW(3u, r3);
            NEON_LOAD_ROW(4u, r4);
            NEON_LOAD_ROW(5u, r5);
            NEON_LOAD_ROW(6u, r6);
            NEON_LOAD_ROW(7u, r7);
            #undef NEON_LOAD_ROW

            const int32x4_t s1_0 = vaddq_s32(r0, r1);
            const int32x4_t s1_1 = vsubq_s32(r0, r1);
            const int32x4_t s1_2 = vaddq_s32(r2, r3);
            const int32x4_t s1_3 = vsubq_s32(r2, r3);
            const int32x4_t s1_4 = vaddq_s32(r4, r5);
            const int32x4_t s1_5 = vsubq_s32(r4, r5);
            const int32x4_t s1_6 = vaddq_s32(r6, r7);
            const int32x4_t s1_7 = vsubq_s32(r6, r7);

            const int32x4_t s2_0 = vaddq_s32(s1_0, s1_2);
            const int32x4_t s2_1 = vaddq_s32(s1_1, s1_3);
            const int32x4_t s2_2 = vsubq_s32(s1_0, s1_2);
            const int32x4_t s2_3 = vsubq_s32(s1_1, s1_3);
            const int32x4_t s2_4 = vaddq_s32(s1_4, s1_6);
            const int32x4_t s2_5 = vaddq_s32(s1_5, s1_7);
            const int32x4_t s2_6 = vsubq_s32(s1_4, s1_6);
            const int32x4_t s2_7 = vsubq_s32(s1_5, s1_7);

            vst1q_s32(out_w3x64 + blk * 64u + 0u * 8u + t_off, vaddq_s32(s2_0, s2_4));
            vst1q_s32(out_w3x64 + blk * 64u + 1u * 8u + t_off, vaddq_s32(s2_1, s2_5));
            vst1q_s32(out_w3x64 + blk * 64u + 2u * 8u + t_off, vaddq_s32(s2_2, s2_6));
            vst1q_s32(out_w3x64 + blk * 64u + 3u * 8u + t_off, vaddq_s32(s2_3, s2_7));
            vst1q_s32(out_w3x64 + blk * 64u + 4u * 8u + t_off, vsubq_s32(s2_0, s2_4));
            vst1q_s32(out_w3x64 + blk * 64u + 5u * 8u + t_off, vsubq_s32(s2_1, s2_5));
            vst1q_s32(out_w3x64 + blk * 64u + 6u * 8u + t_off, vsubq_s32(s2_2, s2_6));
            vst1q_s32(out_w3x64 + blk * 64u + 7u * 8u + t_off, vsubq_s32(s2_3, s2_7));
        }
    }

    // 2. Register-resident 512-triple Top-1 scan in two 4-lane halves with independent maxima
    int32x4_t best1 = vdupq_n_s32(-1);
    int32x4_t best2 = best1;

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t half = 0u; half < 2u; ++half) {
        const uint32_t t_off = half * 4u;
        const int32x4_t t_vec = vld1q_s32(kTurynTPrioBase + t_off);

        const int32x4_t b0 = vsubq_s32(vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 1u * 64u + 0u * 8u + t_off)), 10), vdupq_n_s32(0));
        const int32x4_t b1 = vsubq_s32(vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 1u * 64u + 1u * 8u + t_off)), 10), vdupq_n_s32(128));
        const int32x4_t b2 = vsubq_s32(vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 1u * 64u + 2u * 8u + t_off)), 10), vdupq_n_s32(256));
        const int32x4_t b3 = vsubq_s32(vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 1u * 64u + 3u * 8u + t_off)), 10), vdupq_n_s32(384));
        const int32x4_t b4 = vsubq_s32(vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 1u * 64u + 4u * 8u + t_off)), 10), vdupq_n_s32(1));
        const int32x4_t b5 = vsubq_s32(vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 1u * 64u + 5u * 8u + t_off)), 10), vdupq_n_s32(129));
        const int32x4_t b6 = vsubq_s32(vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 1u * 64u + 6u * 8u + t_off)), 10), vdupq_n_s32(257));
        const int32x4_t b7 = vsubq_s32(vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 1u * 64u + 7u * 8u + t_off)), 10), vdupq_n_s32(385));

        const int32x4_t c0 = vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 2u * 64u + 0u * 8u + t_off)), 10);
        const int32x4_t c1 = vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 2u * 64u + 1u * 8u + t_off)), 10);
        const int32x4_t c2 = vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 2u * 64u + 2u * 8u + t_off)), 10);
        const int32x4_t c3 = vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 2u * 64u + 3u * 8u + t_off)), 10);
        const int32x4_t c4 = vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 2u * 64u + 4u * 8u + t_off)), 10);
        const int32x4_t c5 = vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 2u * 64u + 5u * 8u + t_off)), 10);
        const int32x4_t c6 = vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 2u * 64u + 6u * 8u + t_off)), 10);
        const int32x4_t c7 = vshlq_n_s32(vabsq_s32(vld1q_s32(out_w3x64 + 2u * 64u + 7u * 8u + t_off)), 10);

        #define NEON_STEP(ACC, VA, VB, VC)                                                                  \
            do {                                                                                            \
                const int32x4_t k = vaddq_s32(vaddq_s32((VA), (VB)), (VC));                                 \
                ACC = vmaxq_s32(ACC, k);                                                                    \
            } while (0)

        #define NEON_A_ROW(A_IDX, CP0, CP1, CP2, CP3, CP4, CP5, CP6, CP7)                                   \
            do {                                                                                            \
                const int32x4_t aw = vabsq_s32(vld1q_s32(out_w3x64 + 0u * 64u + (A_IDX) * 8u + t_off));     \
                const int32x4_t va = vaddq_s32(                                                             \
                    vshlq_n_s32(aw, 10),                                                                    \
                    vsubq_s32(t_vec, vdupq_n_s32(static_cast<int32_t>((A_IDX) << 1u))));                    \
                NEON_STEP(best1, va, b0, CP0);                                                              \
                NEON_STEP(best2, va, b1, CP1);                                                              \
                NEON_STEP(best1, va, b2, CP2);                                                              \
                NEON_STEP(best2, va, b3, CP3);                                                              \
                NEON_STEP(best1, va, b4, CP4);                                                              \
                NEON_STEP(best2, va, b5, CP5);                                                              \
                NEON_STEP(best1, va, b6, CP6);                                                              \
                NEON_STEP(best2, va, b7, CP7);                                                              \
            } while (0)

        NEON_A_ROW(0u, c0, c1, c2, c3, c4, c5, c6, c7);
        NEON_A_ROW(1u, c1, c0, c3, c2, c5, c4, c7, c6);
        NEON_A_ROW(2u, c2, c3, c0, c1, c6, c7, c4, c5);
        NEON_A_ROW(3u, c3, c2, c1, c0, c7, c6, c5, c4);
        NEON_A_ROW(4u, c4, c5, c6, c7, c0, c1, c2, c3);
        NEON_A_ROW(5u, c5, c4, c7, c6, c1, c0, c3, c2);
        NEON_A_ROW(6u, c6, c7, c4, c5, c2, c3, c0, c1);
        NEON_A_ROW(7u, c7, c6, c5, c4, c3, c2, c1, c0);

        #undef NEON_A_ROW
        #undef NEON_STEP
    }

    const int32_t top1_key = vmaxvq_s32(vmaxq_s32(best1, best2));
    finalize_turyn_top1_w32(out_w3x64, top1_key, 0u, 0u, 0u, false, out_summary_u32, out_metrics_s32);
}

static void syndrome_acs_impl(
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
    const uint32x4_t one_u32 = vdupq_n_u32(1u);
    fwd_layers[0] = 0;

    for (uint32_t t = 0u; t < n_steps; ++t) {
        const int32_t ell = static_cast<int32_t>(llr_q8[order[t]]);
        const int32_t c0 = (ell < 0) ? -ell : 0;
        const int32_t c1 = (ell > 0) ? ell : 0;
        const int32x4_t vc0 = vdupq_n_s32(c0);
        const int32x4_t vc1 = vdupq_n_s32(c1);
        const int32_t *cur = fwd_layers + cut_offsets[t];
        int32_t *nxt = fwd_layers + cut_offsets[t + 1u];
        uint8_t *surv = survivors + cut_offsets[t + 1u];
        const uint8_t op = step_ops[t];
        const uint32_t cur_sz = step_cur_sz[t];
        const uint32_t nxt_sz = step_nxt_sz[t];

        if (op == 0u) {
            uint32_t i = 0u;
            const uint32_t z4 = 0u;
            const uint32_t o4 = 0x01010101u;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; i + 4u <= cur_sz; i += 4u) {
                const int32x4_t v = vld1q_s32(cur + i);
                vst1q_s32(nxt + i, vaddq_s32(v, vc0));
                memcpy(surv + i, &z4, 4u);
                vst1q_s32(nxt + cur_sz + i, vaddq_s32(v, vc1));
                memcpy(surv + cur_sz + i, &o4, 4u);
            }
            scalar_acs_expand_range(cur, nxt, surv, i, cur_sz, c0, c1);
        } else if (op == 1u) {
            const uint32_t delta = step_delta[t];
            if (nxt_sz < 4u) {
                scalar_acs_stay_range(cur, nxt, surv, 0u, nxt_sz, delta, c0, c1);
            } else {
                const uint32_t vec_xor = delta & ~3u;
                const uint32_t lane_xor = delta & 3u;
                #if defined(__clang__)
                #pragma clang loop unroll(disable)
                #endif
                for (uint32_t i = 0u; i < nxt_sz; i += 4u) {
                    const int32x4_t v0 = vaddq_s32(vld1q_s32(cur + i), vc0);
                    int32x4_t raw1 = vld1q_s32(cur + (i ^ vec_xor));
                    if ((lane_xor & 1u) != 0u) {
                        raw1 = vrev64q_s32(raw1);
                    }
                    if ((lane_xor & 2u) != 0u) {
                        raw1 = vextq_s32(raw1, raw1, 2);
                    }
                    const int32x4_t lane_word_1 = vaddq_s32(raw1, vc1);
                    const uint32x4_t gt = vcgtq_s32(v0, lane_word_1);
                    vst1q_s32(nxt + i, vminq_s32(v0, lane_word_1));
                    const uint16x4_t n16 = vmovn_u32(vandq_u32(gt, one_u32));
                    const uint8x8_t n8 = vmovn_u16(vcombine_u16(n16, n16));
                    const uint32_t s4 = vget_lane_u32(vreinterpret_u32_u8(n8), 0);
                    memcpy(surv + i, &s4, 4u);
                }
            }
        } else if (op == 2u) {
            uint32_t i = 0u;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; i + 4u <= nxt_sz; i += 4u) {
                const int32x4_t v0 = vaddq_s32(vld1q_s32(cur + i), vc0);
                const int32x4_t lane_word_1 = vaddq_s32(vld1q_s32(cur + nxt_sz + i), vc1);
                const uint32x4_t gt = vcgtq_s32(v0, lane_word_1);
                vst1q_s32(nxt + i, vminq_s32(v0, lane_word_1));
                const uint16x4_t n16 = vmovn_u32(vandq_u32(gt, one_u32));
                const uint8x8_t n8 = vmovn_u16(vcombine_u16(n16, n16));
                const uint32_t s4 = vget_lane_u32(vreinterpret_u32_u8(n8), 0);
                memcpy(surv + i, &s4, 4u);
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
        golay_kern::find_trellis_runner_up_s32(
            n_steps, order, step_ops, step_cur_sz, step_nxt_sz, step_delta,
            bridge_src0, bridge_src1, cut_offsets, llr_q8, fwd_layers, survivors,
            out_bits_wire, *out_best_disagree_q8, out_second_bits_wire, out_second_disagree_q8);
    }
}

static void turyn_runner_up_impl(
    int32_t *w3x64,
    uint32_t summary_flag16,
    uint32_t cw0_in,
    uint32_t tr_win,
    int32_t corr0,
    uint32_t *out_cw0,
    uint32_t *out_cw1,
    int32_t *out_corr1) noexcept {
    golay_kern::turyn_runner_up_base(
        w3x64, summary_flag16, cw0_in, tr_win, corr0, out_cw0, out_cw1, out_corr1);
}

static int32_t p25_nid_propose_impl(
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
        auto load_bin4_s32 = [&](uint32_t g, uint8_t dm_g, uint32_t b) noexcept -> int32x4_t {
            const uint8_t *vm = bobcat::golay::kP25Nested.v_mask_u8[g] + b;
            const int32_t *tg = tbin[g];
            int32x4_t r = vld1q_dup_s32(tg + (vm[0] ^ dm_g));
            r = vld1q_lane_s32(tg + (vm[1] ^ dm_g), r, 1);
            r = vld1q_lane_s32(tg + (vm[2] ^ dm_g), r, 2);
            r = vld1q_lane_s32(tg + (vm[3] ^ dm_g), r, 3);
            return r;
        };
        auto fwht4_32 = [](int32x4_t &x0, int32x4_t &x1, int32x4_t &x2, int32x4_t &x3) noexcept {
            const int32x4_t s0 = vaddq_s32(x0, x1), d0 = vsubq_s32(x0, x1);
            const int32x4_t s1 = vaddq_s32(x2, x3), d1 = vsubq_s32(x2, x3);
            x0 = vaddq_s32(s0, s1); x1 = vaddq_s32(d0, d1);
            x2 = vsubq_s32(s0, s1); x3 = vsubq_s32(d0, d1);
        };
        for (uint32_t b = 0u; b < 256u; b += 4u) {
            int32x4_t bmax_v = vdupq_n_s32(-0x3fffffff);
            for (uint32_t di = 0u; di < 7u; ++di) {
                const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];
                int32_t *dst_di = out_nested_scores + di * 4096u + b;
                {
                    int32x4_t x0 = vdupq_n_s32(c0_s32[di]);
                    int32x4_t x1 = load_bin4_s32(1u, dm[1], b);
                    int32x4_t x2 = load_bin4_s32(2u, dm[2], b);
                    int32x4_t x3 = load_bin4_s32(3u, dm[3], b);
                    fwht4_32(x0, x1, x2, x3);
                    vst1q_s32(dst_di + 0u * 256u, x0); vst1q_s32(dst_di + 1u * 256u, x1);
                    vst1q_s32(dst_di + 2u * 256u, x2); vst1q_s32(dst_di + 3u * 256u, x3);
                }
                {
                    int32x4_t x0 = load_bin4_s32(4u, dm[4], b);
                    int32x4_t x1 = load_bin4_s32(5u, dm[5], b);
                    int32x4_t x2 = load_bin4_s32(6u, dm[6], b);
                    int32x4_t x3 = load_bin4_s32(7u, dm[7], b);
                    fwht4_32(x0, x1, x2, x3);
                    vst1q_s32(dst_di + 4u * 256u, x0); vst1q_s32(dst_di + 5u * 256u, x1);
                    vst1q_s32(dst_di + 6u * 256u, x2); vst1q_s32(dst_di + 7u * 256u, x3);
                }
                {
                    int32x4_t x0 = load_bin4_s32(8u, dm[8], b);
                    int32x4_t x1 = load_bin4_s32(9u, dm[9], b);
                    int32x4_t x2 = load_bin4_s32(10u, dm[10], b);
                    int32x4_t x3 = load_bin4_s32(11u, dm[11], b);
                    fwht4_32(x0, x1, x2, x3);
                    vst1q_s32(dst_di + 8u * 256u, x0);  vst1q_s32(dst_di + 9u * 256u, x1);
                    vst1q_s32(dst_di + 10u * 256u, x2); vst1q_s32(dst_di + 11u * 256u, x3);
                }
                int32x4_t q3_0 = load_bin4_s32(12u, dm[12], b);
                int32x4_t q3_1 = load_bin4_s32(13u, dm[13], b);
                int32x4_t q3_2 = load_bin4_s32(14u, dm[14], b);
                int32x4_t q3_3 = load_bin4_s32(15u, dm[15], b);
                fwht4_32(q3_0, q3_1, q3_2, q3_3);
                #define NEON_S32_COL(R, Q3R) do {                     int32x4_t c0_ = vld1q_s32(dst_di + (0u + (R)) * 256u);                     int32x4_t c1_ = vld1q_s32(dst_di + (4u + (R)) * 256u);                     int32x4_t c2_ = vld1q_s32(dst_di + (8u + (R)) * 256u);                     int32x4_t c3_ = (Q3R);                     fwht4_32(c0_, c1_, c2_, c3_);                     vst1q_s32(dst_di + (0u + (R)) * 256u, c0_);                     vst1q_s32(dst_di + (4u + (R)) * 256u, c1_);                     vst1q_s32(dst_di + (8u + (R)) * 256u, c2_);                     vst1q_s32(dst_di + (12u + (R)) * 256u, c3_);                     if (out_bmax_256 != nullptr) {                         bmax_v = vmaxq_s32(bmax_v, vmaxq_s32(vmaxq_s32(c0_, c1_), vmaxq_s32(c2_, c3_)));                     }                 } while (0)
                NEON_S32_COL(0u, q3_0); NEON_S32_COL(1u, q3_1); NEON_S32_COL(2u, q3_2); NEON_S32_COL(3u, q3_3);
                #undef NEON_S32_COL
            }
            if (out_bmax_256 != nullptr) {
                vst1q_s32(out_bmax_256 + b, bmax_v);
            }
        }
        return sum_abs;
    }

    int16_t c0_di[7];
    for (uint32_t di = 0u; di < 7u; ++di) {
        c0_di[di] = static_cast<int16_t>(golay_kern::p25_duid_zero_bias(llr_q8_64, di));
    }

    const uint8_t (*lohi)[32] = reinterpret_cast<const uint8_t (*)[32]>(scratch_tbin384 + 256);
    int16_t *s1_buf = reinterpret_cast<int16_t *>(scratch_tbin384);

    // 2 x vqtbl1_u8 (1-register TBL, 0 TBL2/TBL4, 0 Q-spills!)
    auto load_bin8 = [&](uint32_t g, uint8_t dm_g, uint32_t b) noexcept -> int16x8_t {
        const uint8x8_t idx8 = veor_u8(
            vld1_u8(bobcat::golay::kP25Nested.v_mask_u8[g] + b), vdup_n_u8(dm_g));
        const uint8x8_t lo8 = vqtbl1_u8(vld1q_u8(lohi[g] + 0), idx8);
        const uint8x8_t hi8 = vqtbl1_u8(vld1q_u8(lohi[g] + 16), idx8);
        return vreinterpretq_s16_u16(vorrq_u16(vmovl_u8(lo8), vshll_n_u8(hi8, 8)));
    };

    auto fwht4_16 = [](int16x8_t &x0, int16x8_t &x1, int16x8_t &x2, int16x8_t &x3) noexcept {
        const int16x8_t s0 = vaddq_s16(x0, x1);
        const int16x8_t d0 = vsubq_s16(x0, x1);
        const int16x8_t s1 = vaddq_s16(x2, x3);
        const int16x8_t d1 = vsubq_s16(x2, x3);
        x0 = vaddq_s16(s0, s1);
        x1 = vaddq_s16(d0, d1);
        x2 = vsubq_s16(s0, s1);
        x3 = vsubq_s16(d0, d1);
    };

    auto store_widen8 = [](int32_t *dst, int16x8_t v) noexcept {
        vst1q_s32(dst + 0, vmovl_s16(vget_low_s16(v)));
        vst1q_s32(dst + 4, vmovl_high_s16(v));
    };

    for (uint32_t b = 0u; b < 256u; b += 8u) {
        int16x8_t bmax_v = vdupq_n_s16(-32768);
        for (uint32_t di = 0u; di < 7u; ++di) {
            const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];
            int32_t *dst_di = out_nested_scores + di * 4096u + b;

            {
                int16x8_t x0 = vdupq_n_s16(c0_di[di]);
                int16x8_t x1 = load_bin8(1u, dm[1], b);
                int16x8_t x2 = load_bin8(2u, dm[2], b);
                int16x8_t x3 = load_bin8(3u, dm[3], b);
                fwht4_16(x0, x1, x2, x3);
                vst1q_s16(s1_buf + 0 * 8, x0);
                vst1q_s16(s1_buf + 1 * 8, x1);
                vst1q_s16(s1_buf + 2 * 8, x2);
                vst1q_s16(s1_buf + 3 * 8, x3);
            }
            {
                int16x8_t x0 = load_bin8(4u, dm[4], b);
                int16x8_t x1 = load_bin8(5u, dm[5], b);
                int16x8_t x2 = load_bin8(6u, dm[6], b);
                int16x8_t x3 = load_bin8(7u, dm[7], b);
                fwht4_16(x0, x1, x2, x3);
                vst1q_s16(s1_buf + 4 * 8, x0);
                vst1q_s16(s1_buf + 5 * 8, x1);
                vst1q_s16(s1_buf + 6 * 8, x2);
                vst1q_s16(s1_buf + 7 * 8, x3);
            }
            {
                int16x8_t x0 = load_bin8(8u, dm[8], b);
                int16x8_t x1 = load_bin8(9u, dm[9], b);
                int16x8_t x2 = load_bin8(10u, dm[10], b);
                int16x8_t x3 = load_bin8(11u, dm[11], b);
                fwht4_16(x0, x1, x2, x3);
                vst1q_s16(s1_buf + 8 * 8, x0);
                vst1q_s16(s1_buf + 9 * 8, x1);
                vst1q_s16(s1_buf + 10 * 8, x2);
                vst1q_s16(s1_buf + 11 * 8, x3);
            }

            int16x8_t q3_0 = load_bin8(12u, dm[12], b);
            int16x8_t q3_1 = load_bin8(13u, dm[13], b);
            int16x8_t q3_2 = load_bin8(14u, dm[14], b);
            int16x8_t q3_3 = load_bin8(15u, dm[15], b);
            fwht4_16(q3_0, q3_1, q3_2, q3_3);

            #define NEON_STAGE2_COL(R, Q3R) do {                 int16x8_t c0_ = vld1q_s16(s1_buf + (0 + (R)) * 8);                 int16x8_t c1_ = vld1q_s16(s1_buf + (4 + (R)) * 8);                 int16x8_t c2_ = vld1q_s16(s1_buf + (8 + (R)) * 8);                 int16x8_t c3_ = (Q3R);                 fwht4_16(c0_, c1_, c2_, c3_);                 store_widen8(dst_di + (0u + (R)) * 256u, c0_);                 store_widen8(dst_di + (4u + (R)) * 256u, c1_);                 store_widen8(dst_di + (8u + (R)) * 256u, c2_);                 store_widen8(dst_di + (12u + (R)) * 256u, c3_);                 if (out_bmax_256 != nullptr) {                     const int16x8_t m01_ = vmaxq_s16(c0_, c1_);                     const int16x8_t m23_ = vmaxq_s16(c2_, c3_);                     bmax_v = vmaxq_s16(bmax_v, vmaxq_s16(m01_, m23_));                 }             } while (0)
            NEON_STAGE2_COL(0u, q3_0);
            NEON_STAGE2_COL(1u, q3_1);
            NEON_STAGE2_COL(2u, q3_2);
            NEON_STAGE2_COL(3u, q3_3);
            #undef NEON_STAGE2_COL
        }
        if (out_bmax_256 != nullptr) {
            store_widen8(out_bmax_256 + b, bmax_v);
        }
    }
    return sum_abs;
}


[[maybe_unused]] __attribute__((noinline)) static uint64_t neon_turyn_part512(
    const int32_t *lblk,
    int32_t h_anchor) noexcept {
    const int32x4_t vh = vdupq_n_s32(h_anchor);
    const uint32x4_t m15 = vdupq_n_u32(15u);
    const uint32x4_t mask_hi24 = vdupq_n_u32(0xFFFFFF00u);
    const uint32x4_t m4095 = vdupq_n_u32(4095u);
    const uint32x4_t v2778 = vdupq_n_u32(2778u);
    const uint32x4_t v65536 = vdupq_n_u32(65536u);
    const uint32x4_t v7 = vdupq_n_u32(7u);
    const uint32x4_t v32 = vdupq_n_u32(32u);
    const uint8x16_t lut_lo = vld1q_u8(golay_kern::kTurynBlockExpCLo);
    const uint8x16_t lut_hi = vld1q_u8(golay_kern::kTurynBlockExpCHi);

    uint32x4_t acc = vdupq_n_u32(0u);
    for (uint32_t a = 0u; a < 8u; ++a) {
        const int32x4_t la0 = vld1q_s32(lblk + a * 8u);
        const int32x4_t la1 = vld1q_s32(lblk + a * 8u + 4u);
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t c = a ^ b;
            for (uint32_t half = 0u; half < 2u; ++half) {
                const int32x4_t la_v = (half == 0u) ? la0 : la1;
                const int32x4_t lb_v = vld1q_s32(lblk + 64u + b * 8u + half * 4u);
                const int32x4_t lc_v = vld1q_s32(lblk + 128u + c * 8u + half * 4u);
                const uint32x4_t d = vreinterpretq_u32_s32(vsubq_s32(vh, vaddq_s32(vaddq_s32(la_v, lb_v), lc_v)));
                const uint32x4_t q = vshrq_n_u32(d, 16);
                const uint8x16_t idx_a = vreinterpretq_u8_u32(vorrq_u32(vandq_u32(vshrq_n_u32(d, 12), m15), mask_hi24));
                const uint32x4_t r = vandq_u32(d, m4095);
                const uint32x4_t f_r = vsubq_u32(v65536, vshrq_n_u32(vmulq_u32(r, v2778), 12));
                const uint32x4_t c_lo = vreinterpretq_u32_u8(vqtbl1q_u8(lut_lo, idx_a));
                const uint32x4_t c_hi = vshlq_n_u32(vreinterpretq_u32_u8(vqtbl1q_u8(lut_hi, idx_a)), 8);
                const uint32x4_t p_d = vmulq_u32(vorrq_u32(c_lo, c_hi), f_r);
                const uint32x4_t sh = vminq_u32(vaddq_u32(q, v7), v32);
                const uint32x4_t term = vshlq_u32(p_d, vnegq_s32(vreinterpretq_s32_u32(sh)));
                acc = vaddq_u32(acc, term);
            }
        }
    }
    return 512ULL + static_cast<uint64_t>(vaddlvq_u32(acc));
}
