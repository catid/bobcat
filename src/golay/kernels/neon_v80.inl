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

    // 2. Register-resident 512-triple Top-1 scan in two 4-lane halves (<= 19 Q-regs, 0 [sp] spills)
    int32x4_t best1 = vdupq_n_s32(-1);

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

        #define NEON_STEP(VA, VB, VC)                                                                       \
            do {                                                                                            \
                const int32x4_t k = vaddq_s32(vaddq_s32((VA), (VB)), (VC));                                 \
                best1 = vmaxq_s32(best1, k);                                                                \
            } while (0)

        #define NEON_A_ROW(A_IDX, CP0, CP1, CP2, CP3, CP4, CP5, CP6, CP7)                                   \
            do {                                                                                            \
                const int32x4_t aw = vabsq_s32(vld1q_s32(out_w3x64 + 0u * 64u + (A_IDX) * 8u + t_off));     \
                const int32x4_t va = vaddq_s32(                                                             \
                    vshlq_n_s32(aw, 10),                                                                    \
                    vsubq_s32(t_vec, vdupq_n_s32(static_cast<int32_t>((A_IDX) << 1u))));                    \
                NEON_STEP(va, b0, CP0);                                                                     \
                NEON_STEP(va, b1, CP1);                                                                     \
                NEON_STEP(va, b2, CP2);                                                                     \
                NEON_STEP(va, b3, CP3);                                                                     \
                NEON_STEP(va, b4, CP4);                                                                     \
                NEON_STEP(va, b5, CP5);                                                                     \
                NEON_STEP(va, b6, CP6);                                                                     \
                NEON_STEP(va, b7, CP7);                                                                     \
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

    best1 = vmaxq_s32(best1, vextq_s32(best1, best1, 2));
    best1 = vmaxq_s32(best1, vrev64q_s32(best1));
    const int32_t top1_key = vgetq_lane_s32(best1, 0);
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
                __builtin_memcpy(surv + i, &z4, 4u);
                vst1q_s32(nxt + cur_sz + i, vaddq_s32(v, vc1));
                __builtin_memcpy(surv + cur_sz + i, &o4, 4u);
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
                    const int32x4_t v1 = vaddq_s32(raw1, vc1);
                    const uint32x4_t gt = vcgtq_s32(v0, v1);
                    vst1q_s32(nxt + i, vminq_s32(v0, v1));
                    const uint16x4_t n16 = vmovn_u32(vandq_u32(gt, one_u32));
                    const uint8x8_t n8 = vmovn_u16(vcombine_u16(n16, n16));
                    const uint32_t s4 = vget_lane_u32(vreinterpret_u32_u8(n8), 0);
                    __builtin_memcpy(surv + i, &s4, 4u);
                }
            }
        } else if (op == 2u) {
            uint32_t i = 0u;
            #if defined(__clang__)
            #pragma clang loop unroll(disable)
            #endif
            for (; i + 4u <= nxt_sz; i += 4u) {
                const int32x4_t v0 = vaddq_s32(vld1q_s32(cur + i), vc0);
                const int32x4_t v1 = vaddq_s32(vld1q_s32(cur + nxt_sz + i), vc1);
                const uint32x4_t gt = vcgtq_s32(v0, v1);
                vst1q_s32(nxt + i, vminq_s32(v0, v1));
                const uint16x4_t n16 = vmovn_u32(vandq_u32(gt, one_u32));
                const uint8x8_t n8 = vmovn_u16(vcombine_u16(n16, n16));
                const uint32_t s4 = vget_lane_u32(vreinterpret_u32_u8(n8), 0);
                __builtin_memcpy(surv + i, &s4, 4u);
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
