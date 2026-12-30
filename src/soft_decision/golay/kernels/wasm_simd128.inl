#include <string.h>

static void turyn_ml_impl(
    const int16_t *llr_q8_24,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    using namespace golay_kern;

    for (uint32_t blk = 0u; blk < 3u; ++blk) {
        for (uint32_t half = 0u; half < 2u; ++half) {
            const uint32_t t_off = half * 4u;
            v128_t r0, r1, r2, r3, r4, r5, r6, r7;
            #define WASM_LOAD_ROW(U, REG)                                                                   \
                do {                                                                                        \
                    const v128_t v = wasm_i32x4_splat(                                                      \
                        static_cast<int32_t>(llr_q8_24[kTurynWireIdx24[blk * 8u + (U)]]));                   \
                    const v128_t m = wasm_v128_load(kTurynTNegMask64 + (U) * 8u + t_off);                    \
                    (REG) = wasm_i32x4_sub(wasm_v128_xor(v, m), m);                                         \
                } while (0)
            WASM_LOAD_ROW(0u, r0);
            WASM_LOAD_ROW(1u, r1);
            WASM_LOAD_ROW(2u, r2);
            WASM_LOAD_ROW(3u, r3);
            WASM_LOAD_ROW(4u, r4);
            WASM_LOAD_ROW(5u, r5);
            WASM_LOAD_ROW(6u, r6);
            WASM_LOAD_ROW(7u, r7);
            #undef WASM_LOAD_ROW

            const v128_t s1_0 = wasm_i32x4_add(r0, r1);
            const v128_t s1_1 = wasm_i32x4_sub(r0, r1);
            const v128_t s1_2 = wasm_i32x4_add(r2, r3);
            const v128_t s1_3 = wasm_i32x4_sub(r2, r3);
            const v128_t s1_4 = wasm_i32x4_add(r4, r5);
            const v128_t s1_5 = wasm_i32x4_sub(r4, r5);
            const v128_t s1_6 = wasm_i32x4_add(r6, r7);
            const v128_t s1_7 = wasm_i32x4_sub(r6, r7);

            const v128_t s2_0 = wasm_i32x4_add(s1_0, s1_2);
            const v128_t s2_1 = wasm_i32x4_add(s1_1, s1_3);
            const v128_t s2_2 = wasm_i32x4_sub(s1_0, s1_2);
            const v128_t s2_3 = wasm_i32x4_sub(s1_1, s1_3);
            const v128_t s2_4 = wasm_i32x4_add(s1_4, s1_6);
            const v128_t s2_5 = wasm_i32x4_add(s1_5, s1_7);
            const v128_t s2_6 = wasm_i32x4_sub(s1_4, s1_6);
            const v128_t s2_7 = wasm_i32x4_sub(s1_5, s1_7);

            wasm_v128_store(out_w3x64 + blk * 64u + 0u * 8u + t_off, wasm_i32x4_add(s2_0, s2_4));
            wasm_v128_store(out_w3x64 + blk * 64u + 1u * 8u + t_off, wasm_i32x4_add(s2_1, s2_5));
            wasm_v128_store(out_w3x64 + blk * 64u + 2u * 8u + t_off, wasm_i32x4_add(s2_2, s2_6));
            wasm_v128_store(out_w3x64 + blk * 64u + 3u * 8u + t_off, wasm_i32x4_add(s2_3, s2_7));
            wasm_v128_store(out_w3x64 + blk * 64u + 4u * 8u + t_off, wasm_i32x4_sub(s2_0, s2_4));
            wasm_v128_store(out_w3x64 + blk * 64u + 5u * 8u + t_off, wasm_i32x4_sub(s2_1, s2_5));
            wasm_v128_store(out_w3x64 + blk * 64u + 6u * 8u + t_off, wasm_i32x4_sub(s2_2, s2_6));
            wasm_v128_store(out_w3x64 + blk * 64u + 7u * 8u + t_off, wasm_i32x4_sub(s2_3, s2_7));
        }
    }

    v128_t best1 = wasm_i32x4_const_splat(-1);
    v128_t best2 = best1;

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (uint32_t half = 0u; half < 2u; ++half) {
        const uint32_t t_off = half * 4u;
        const v128_t t_vec = wasm_v128_load(kTurynTPrioBase + t_off);

        const v128_t b0 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 1u * 64u + 0u * 8u + t_off)), 10);
        const v128_t b1 = wasm_i32x4_sub(wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 1u * 64u + 1u * 8u + t_off)), 10), wasm_i32x4_const_splat(128));
        const v128_t b2 = wasm_i32x4_sub(wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 1u * 64u + 2u * 8u + t_off)), 10), wasm_i32x4_const_splat(256));
        const v128_t b3 = wasm_i32x4_sub(wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 1u * 64u + 3u * 8u + t_off)), 10), wasm_i32x4_const_splat(384));
        const v128_t b4 = wasm_i32x4_sub(wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 1u * 64u + 4u * 8u + t_off)), 10), wasm_i32x4_const_splat(1));
        const v128_t b5 = wasm_i32x4_sub(wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 1u * 64u + 5u * 8u + t_off)), 10), wasm_i32x4_const_splat(129));
        const v128_t b6 = wasm_i32x4_sub(wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 1u * 64u + 6u * 8u + t_off)), 10), wasm_i32x4_const_splat(257));
        const v128_t b7 = wasm_i32x4_sub(wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 1u * 64u + 7u * 8u + t_off)), 10), wasm_i32x4_const_splat(385));

        const v128_t c0 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 2u * 64u + 0u * 8u + t_off)), 10);
        const v128_t c1 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 2u * 64u + 1u * 8u + t_off)), 10);
        const v128_t c2 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 2u * 64u + 2u * 8u + t_off)), 10);
        const v128_t c3 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 2u * 64u + 3u * 8u + t_off)), 10);
        const v128_t c4 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 2u * 64u + 4u * 8u + t_off)), 10);
        const v128_t c5 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 2u * 64u + 5u * 8u + t_off)), 10);
        const v128_t c6 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 2u * 64u + 6u * 8u + t_off)), 10);
        const v128_t c7 = wasm_i32x4_shl(wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 2u * 64u + 7u * 8u + t_off)), 10);

        #define WASM_STEP(ACC, VA, VB, VC)                                                                  \
            do {                                                                                            \
                const v128_t k = wasm_i32x4_add(wasm_i32x4_add((VA), (VB)), (VC));                           \
                ACC = wasm_i32x4_max(ACC, k);                                                               \
            } while (0)

        #define WASM_A_ROW(A_IDX, CP0, CP1, CP2, CP3, CP4, CP5, CP6, CP7)                                   \
            do {                                                                                            \
                const v128_t aw = wasm_i32x4_abs(wasm_v128_load(out_w3x64 + 0u * 64u + (A_IDX) * 8u + t_off)); \
                const v128_t va = wasm_i32x4_add(                                                           \
                    wasm_i32x4_shl(aw, 10),                                                                 \
                    wasm_i32x4_sub(t_vec, wasm_i32x4_splat(static_cast<int32_t>((A_IDX) << 1u))));           \
                WASM_STEP(best1, va, b0, CP0);                                                              \
                WASM_STEP(best2, va, b1, CP1);                                                              \
                WASM_STEP(best1, va, b2, CP2);                                                              \
                WASM_STEP(best2, va, b3, CP3);                                                              \
                WASM_STEP(best1, va, b4, CP4);                                                              \
                WASM_STEP(best2, va, b5, CP5);                                                              \
                WASM_STEP(best1, va, b6, CP6);                                                              \
                WASM_STEP(best2, va, b7, CP7);                                                              \
            } while (0)

        WASM_A_ROW(0u, c0, c1, c2, c3, c4, c5, c6, c7);
        WASM_A_ROW(1u, c1, c0, c3, c2, c5, c4, c7, c6);
        WASM_A_ROW(2u, c2, c3, c0, c1, c6, c7, c4, c5);
        WASM_A_ROW(3u, c3, c2, c1, c0, c7, c6, c5, c4);
        WASM_A_ROW(4u, c4, c5, c6, c7, c0, c1, c2, c3);
        WASM_A_ROW(5u, c5, c4, c7, c6, c1, c0, c3, c2);
        WASM_A_ROW(6u, c6, c7, c4, c5, c2, c3, c0, c1);
        WASM_A_ROW(7u, c7, c6, c5, c4, c3, c2, c1, c0);

        #undef WASM_A_ROW
        #undef WASM_STEP
    }

    v128_t m = wasm_i32x4_max(best1, best2);
    m = wasm_i32x4_max(m, wasm_i32x4_shuffle(m, m, 2, 3, 0, 1));
    m = wasm_i32x4_max(m, wasm_i32x4_shuffle(m, m, 1, 0, 3, 2));
    const int32_t top1_key = wasm_i32x4_extract_lane(m, 0);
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
    alignas(16) static constexpr uint8_t kShuf4[4][16] = {
        { 0,1,2,3, 4,5,6,7, 8,9,10,11, 12,13,14,15 },
        { 4,5,6,7, 0,1,2,3, 12,13,14,15, 8,9,10,11 },
        { 8,9,10,11, 12,13,14,15, 0,1,2,3, 4,5,6,7 },
        { 12,13,14,15, 8,9,10,11, 4,5,6,7, 0,1,2,3 },
    };
    const v128_t one32 = wasm_i32x4_const_splat(1);
    fwd_layers[0] = 0;

    for (uint32_t t = 0u; t < n_steps; ++t) {
        const int32_t ell = static_cast<int32_t>(llr_q8[order[t]]);
        const int32_t c0 = (ell < 0) ? -ell : 0;
        const int32_t c1 = (ell > 0) ? ell : 0;
        const v128_t vc0 = wasm_i32x4_splat(c0);
        const v128_t vc1 = wasm_i32x4_splat(c1);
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
            for (; i + 4u <= cur_sz; i += 4u) {
                const v128_t v = wasm_v128_load(cur + i);
                wasm_v128_store(nxt + i, wasm_i32x4_add(v, vc0));
                memcpy(surv + i, &z4, 4u);
                wasm_v128_store(nxt + cur_sz + i, wasm_i32x4_add(v, vc1));
                memcpy(surv + cur_sz + i, &o4, 4u);
            }
            scalar_acs_expand_range(cur, nxt, surv, i, cur_sz, c0, c1);
        } else if (op == 1u) {
            const uint32_t delta = step_delta[t];
            if (nxt_sz < 4u) {
                scalar_acs_stay_range(cur, nxt, surv, 0u, nxt_sz, delta, c0, c1);
            } else {
                const uint32_t vec_xor = delta & ~3u;
                const v128_t shuf = wasm_v128_load(kShuf4[delta & 3u]);
                for (uint32_t i = 0u; i < nxt_sz; i += 4u) {
                    const v128_t v0 = wasm_i32x4_add(wasm_v128_load(cur + i), vc0);
                    const v128_t raw1 = wasm_v128_load(cur + (i ^ vec_xor));
                    const v128_t lane_word_1 = wasm_i32x4_add(wasm_i8x16_swizzle(raw1, shuf), vc1);
                    const v128_t gt = wasm_i32x4_gt(v0, lane_word_1);
                    wasm_v128_store(nxt + i, wasm_i32x4_min(v0, lane_word_1));
                    const v128_t b32 = wasm_v128_and(gt, one32);
                    const v128_t p16 = wasm_i16x8_narrow_i32x4(b32, b32);
                    const v128_t p8 = wasm_u8x16_narrow_i16x8(p16, p16);
                    wasm_v128_store32_lane(surv + i, p8, 0);
                }
            }
        } else if (op == 2u) {
            uint32_t i = 0u;
            for (; i + 4u <= nxt_sz; i += 4u) {
                const v128_t v0 = wasm_i32x4_add(wasm_v128_load(cur + i), vc0);
                const v128_t lane_word_1 = wasm_i32x4_add(wasm_v128_load(cur + nxt_sz + i), vc1);
                const v128_t gt = wasm_i32x4_gt(v0, lane_word_1);
                wasm_v128_store(nxt + i, wasm_i32x4_min(v0, lane_word_1));
                const v128_t b32 = wasm_v128_and(gt, one32);
                const v128_t p16 = wasm_i16x8_narrow_i32x4(b32, b32);
                const v128_t p8 = wasm_u8x16_narrow_i16x8(p16, p16);
                wasm_v128_store32_lane(surv + i, p8, 0);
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
        auto load_bin4_s32 = [&](uint32_t g, uint8_t dm_g, uint32_t b) noexcept -> v128_t {
            const uint8_t *vm = bobcat::golay::kP25Nested.v_mask_u8[g] + b;
            const int32_t *tg = tbin[g];
            return wasm_i32x4_make(
                tg[vm[0] ^ dm_g], tg[vm[1] ^ dm_g], tg[vm[2] ^ dm_g], tg[vm[3] ^ dm_g]);
        };
        auto fwht4_32 = [](v128_t &x0, v128_t &x1, v128_t &x2, v128_t &x3) noexcept {
            const v128_t s0 = wasm_i32x4_add(x0, x1), d0 = wasm_i32x4_sub(x0, x1);
            const v128_t s1 = wasm_i32x4_add(x2, x3), d1 = wasm_i32x4_sub(x2, x3);
            x0 = wasm_i32x4_add(s0, s1); x1 = wasm_i32x4_add(d0, d1);
            x2 = wasm_i32x4_sub(s0, s1); x3 = wasm_i32x4_sub(d0, d1);
        };
        auto max_s32_wasm = [](v128_t a, v128_t b) noexcept -> v128_t {
            return wasm_v128_bitselect(a, b, wasm_i32x4_gt(a, b));
        };
        for (uint32_t b = 0u; b < 256u; b += 4u) {
            v128_t bmax_v = wasm_i32x4_splat(-0x3fffffff);
            for (uint32_t di = 0u; di < 7u; ++di) {
                const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];
                int32_t *dst_di = out_nested_scores + di * 4096u + b;
                {
                    v128_t x0 = wasm_i32x4_splat(c0_s32[di]);
                    v128_t x1 = load_bin4_s32(1u, dm[1], b);
                    v128_t x2 = load_bin4_s32(2u, dm[2], b);
                    v128_t x3 = load_bin4_s32(3u, dm[3], b);
                    fwht4_32(x0, x1, x2, x3);
                    wasm_v128_store(dst_di + 0u * 256u, x0); wasm_v128_store(dst_di + 1u * 256u, x1);
                    wasm_v128_store(dst_di + 2u * 256u, x2); wasm_v128_store(dst_di + 3u * 256u, x3);
                }
                {
                    v128_t x0 = load_bin4_s32(4u, dm[4], b);
                    v128_t x1 = load_bin4_s32(5u, dm[5], b);
                    v128_t x2 = load_bin4_s32(6u, dm[6], b);
                    v128_t x3 = load_bin4_s32(7u, dm[7], b);
                    fwht4_32(x0, x1, x2, x3);
                    wasm_v128_store(dst_di + 4u * 256u, x0); wasm_v128_store(dst_di + 5u * 256u, x1);
                    wasm_v128_store(dst_di + 6u * 256u, x2); wasm_v128_store(dst_di + 7u * 256u, x3);
                }
                {
                    v128_t x0 = load_bin4_s32(8u, dm[8], b);
                    v128_t x1 = load_bin4_s32(9u, dm[9], b);
                    v128_t x2 = load_bin4_s32(10u, dm[10], b);
                    v128_t x3 = load_bin4_s32(11u, dm[11], b);
                    fwht4_32(x0, x1, x2, x3);
                    wasm_v128_store(dst_di + 8u * 256u, x0);  wasm_v128_store(dst_di + 9u * 256u, x1);
                    wasm_v128_store(dst_di + 10u * 256u, x2); wasm_v128_store(dst_di + 11u * 256u, x3);
                }
                v128_t q3_0 = load_bin4_s32(12u, dm[12], b);
                v128_t q3_1 = load_bin4_s32(13u, dm[13], b);
                v128_t q3_2 = load_bin4_s32(14u, dm[14], b);
                v128_t q3_3 = load_bin4_s32(15u, dm[15], b);
                fwht4_32(q3_0, q3_1, q3_2, q3_3);
                #define WASM_S32_COL(R, Q3R) do {                     v128_t c0_ = wasm_v128_load(dst_di + (0u + (R)) * 256u);                     v128_t c1_ = wasm_v128_load(dst_di + (4u + (R)) * 256u);                     v128_t c2_ = wasm_v128_load(dst_di + (8u + (R)) * 256u);                     v128_t c3_ = (Q3R);                     fwht4_32(c0_, c1_, c2_, c3_);                     wasm_v128_store(dst_di + (0u + (R)) * 256u, c0_);                     wasm_v128_store(dst_di + (4u + (R)) * 256u, c1_);                     wasm_v128_store(dst_di + (8u + (R)) * 256u, c2_);                     wasm_v128_store(dst_di + (12u + (R)) * 256u, c3_);                     if (out_bmax_256 != nullptr) {                         bmax_v = max_s32_wasm(bmax_v, max_s32_wasm(max_s32_wasm(c0_, c1_), max_s32_wasm(c2_, c3_)));                     }                 } while (0)
                WASM_S32_COL(0u, q3_0); WASM_S32_COL(1u, q3_1); WASM_S32_COL(2u, q3_2); WASM_S32_COL(3u, q3_3);
                #undef WASM_S32_COL
            }
            if (out_bmax_256 != nullptr) {
                wasm_v128_store(out_bmax_256 + b, bmax_v);
            }
        }
        return sum_abs;
    }

    int16_t c0_di[7];
    for (uint32_t di = 0u; di < 7u; ++di) {
        c0_di[di] = static_cast<int16_t>(golay_kern::p25_duid_zero_bias(llr_q8_64, di));
    }

    const uint8_t (*lohi)[32] = reinterpret_cast<const uint8_t (*)[32]>(scratch_tbin384 + 256);
    v128_t *s1_buf = reinterpret_cast<v128_t *>(scratch_tbin384);

    auto load_bin8 = [&](uint32_t g, uint8_t dm_g, uint32_t b) noexcept -> v128_t {
        const v128_t idx8 = wasm_v128_xor(
            wasm_v128_load64_zero(bobcat::golay::kP25Nested.v_mask_u8[g] + b),
            wasm_i8x16_splat(static_cast<int8_t>(dm_g)));
        const v128_t lo = wasm_i8x16_swizzle(wasm_v128_load(lohi[g] + 0), idx8);
        const v128_t hi = wasm_i8x16_swizzle(wasm_v128_load(lohi[g] + 16), idx8);
        return wasm_i8x16_shuffle(lo, hi, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
    };

    auto fwht4_16 = [](v128_t &x0, v128_t &x1, v128_t &x2, v128_t &x3) noexcept {
        const v128_t s0 = wasm_i16x8_add(x0, x1);
        const v128_t d0 = wasm_i16x8_sub(x0, x1);
        const v128_t s1 = wasm_i16x8_add(x2, x3);
        const v128_t d1 = wasm_i16x8_sub(x2, x3);
        x0 = wasm_i16x8_add(s0, s1);
        x1 = wasm_i16x8_add(d0, d1);
        x2 = wasm_i16x8_sub(s0, s1);
        x3 = wasm_i16x8_sub(d0, d1);
    };

    auto store_widen8 = [](int32_t *dst, v128_t v) noexcept {
        wasm_v128_store(dst + 0, wasm_i32x4_extend_low_i16x8(v));
        wasm_v128_store(dst + 4, wasm_i32x4_extend_high_i16x8(v));
    };

    for (uint32_t b = 0u; b < 256u; b += 8u) {
        v128_t bmax_v = wasm_i16x8_splat(-32768);
        for (uint32_t di = 0u; di < 7u; ++di) {
            const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];
            int32_t *dst_di = out_nested_scores + di * 4096u + b;

            {
                v128_t x0 = wasm_i16x8_splat(c0_di[di]);
                v128_t x1 = load_bin8(1u, dm[1], b);
                v128_t x2 = load_bin8(2u, dm[2], b);
                v128_t x3 = load_bin8(3u, dm[3], b);
                fwht4_16(x0, x1, x2, x3);
                wasm_v128_store(s1_buf + 0, x0);
                wasm_v128_store(s1_buf + 1, x1);
                wasm_v128_store(s1_buf + 2, x2);
                wasm_v128_store(s1_buf + 3, x3);
            }
            {
                v128_t x0 = load_bin8(4u, dm[4], b);
                v128_t x1 = load_bin8(5u, dm[5], b);
                v128_t x2 = load_bin8(6u, dm[6], b);
                v128_t x3 = load_bin8(7u, dm[7], b);
                fwht4_16(x0, x1, x2, x3);
                wasm_v128_store(s1_buf + 4, x0);
                wasm_v128_store(s1_buf + 5, x1);
                wasm_v128_store(s1_buf + 6, x2);
                wasm_v128_store(s1_buf + 7, x3);
            }
            {
                v128_t x0 = load_bin8(8u, dm[8], b);
                v128_t x1 = load_bin8(9u, dm[9], b);
                v128_t x2 = load_bin8(10u, dm[10], b);
                v128_t x3 = load_bin8(11u, dm[11], b);
                fwht4_16(x0, x1, x2, x3);
                wasm_v128_store(s1_buf + 8, x0);
                wasm_v128_store(s1_buf + 9, x1);
                wasm_v128_store(s1_buf + 10, x2);
                wasm_v128_store(s1_buf + 11, x3);
            }

            v128_t q3_0 = load_bin8(12u, dm[12], b);
            v128_t q3_1 = load_bin8(13u, dm[13], b);
            v128_t q3_2 = load_bin8(14u, dm[14], b);
            v128_t q3_3 = load_bin8(15u, dm[15], b);
            fwht4_16(q3_0, q3_1, q3_2, q3_3);

            #define WASM_STAGE2_COL(R, Q3R) do {                 v128_t c0_ = wasm_v128_load(s1_buf + 0 + (R));                 v128_t c1_ = wasm_v128_load(s1_buf + 4 + (R));                 v128_t c2_ = wasm_v128_load(s1_buf + 8 + (R));                 v128_t c3_ = (Q3R);                 fwht4_16(c0_, c1_, c2_, c3_);                 store_widen8(dst_di + (0u + (R)) * 256u, c0_);                 store_widen8(dst_di + (4u + (R)) * 256u, c1_);                 store_widen8(dst_di + (8u + (R)) * 256u, c2_);                 store_widen8(dst_di + (12u + (R)) * 256u, c3_);                 if (out_bmax_256 != nullptr) {                     const v128_t m01_ = wasm_i16x8_max(c0_, c1_);                     const v128_t m23_ = wasm_i16x8_max(c2_, c3_);                     bmax_v = wasm_i16x8_max(bmax_v, wasm_i16x8_max(m01_, m23_));                 }             } while (0)
            WASM_STAGE2_COL(0u, q3_0);
            WASM_STAGE2_COL(1u, q3_1);
            WASM_STAGE2_COL(2u, q3_2);
            WASM_STAGE2_COL(3u, q3_3);
            #undef WASM_STAGE2_COL
        }
        if (out_bmax_256 != nullptr) {
            store_widen8(out_bmax_256 + b, bmax_v);
        }
    }
    return sum_abs;
}


[[maybe_unused]] static inline uint64_t wasm_turyn_part512(
    const int32_t *lblk,
    int32_t h_anchor) noexcept {
    const v128_t vh = wasm_i32x4_splat(h_anchor);
    const v128_t v25 = wasm_i32x4_splat(25);
    uint64_t sum_y = 512ULL;
    uint32_t d_buf[4];
    for (uint32_t a = 0u; a < 8u; ++a) {
        const v128_t la0 = wasm_v128_load(lblk + a * 8u);
        const v128_t la1 = wasm_v128_load(lblk + a * 8u + 4u);
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t c = a ^ b;
            const v128_t d0 = wasm_i32x4_sub(vh, wasm_i32x4_add(
                wasm_i32x4_add(la0, wasm_v128_load(lblk + 64u + b * 8u)),
                wasm_v128_load(lblk + 128u + c * 8u)));
            if (wasm_v128_any_true(wasm_u32x4_lt(wasm_u32x4_shr(d0, 16), v25))) {
                wasm_v128_store(d_buf, d0);
                for (uint32_t k = 0u; k < 4u; ++k) {
                    const uint32_t q = d_buf[k] >> 16u;
                    if (q <= 24u) sum_y += (golay_kern::turyn_block_exp_p_q31(d_buf[k]) >> (7u + q));
                }
            }
            const v128_t d1 = wasm_i32x4_sub(vh, wasm_i32x4_add(
                wasm_i32x4_add(la1, wasm_v128_load(lblk + 64u + b * 8u + 4u)),
                wasm_v128_load(lblk + 128u + c * 8u + 4u)));
            if (wasm_v128_any_true(wasm_u32x4_lt(wasm_u32x4_shr(d1, 16), v25))) {
                wasm_v128_store(d_buf, d1);
                for (uint32_t k = 0u; k < 4u; ++k) {
                    const uint32_t q = d_buf[k] >> 16u;
                    if (q <= 24u) sum_y += (golay_kern::turyn_block_exp_p_q31(d_buf[k]) >> (7u + q));
                }
            }
        }
    }
    return sum_y;
}
