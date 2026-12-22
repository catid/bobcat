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
                    const v128_t v1 = wasm_i32x4_add(wasm_i8x16_swizzle(raw1, shuf), vc1);
                    const v128_t gt = wasm_i32x4_gt(v0, v1);
                    wasm_v128_store(nxt + i, wasm_i32x4_min(v0, v1));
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
                const v128_t v1 = wasm_i32x4_add(wasm_v128_load(cur + nxt_sz + i), vc1);
                const v128_t gt = wasm_i32x4_gt(v0, v1);
                wasm_v128_store(nxt + i, wasm_i32x4_min(v0, v1));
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
