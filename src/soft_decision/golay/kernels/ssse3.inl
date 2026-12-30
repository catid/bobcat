#include <string.h>
static inline __m128i ssse3_max_s32(__m128i a, __m128i b) noexcept {
    const __m128i gt = _mm_cmpgt_epi32(a, b);
    return _mm_or_si128(_mm_and_si128(gt, a), _mm_andnot_si128(gt, b));
}

static inline __m128i ssse3_min_s32(__m128i a, __m128i b) noexcept {
    const __m128i gt = _mm_cmpgt_epi32(a, b);
    return _mm_or_si128(_mm_andnot_si128(gt, a), _mm_and_si128(gt, b));
}

static void turyn_ml_impl(
    const int16_t *llr_q8_24,
    int32_t *out_w3x64,
    uint32_t *out_summary_u32,
    int32_t *out_metrics_s32) noexcept {
    using namespace golay_kern;

    for (uint32_t blk = 0u; blk < 3u; ++blk) {
        for (uint32_t half = 0u; half < 2u; ++half) {
            const uint32_t t_off = half * 4u;
            __m128i r[8];
            for (uint32_t u = 0u; u < 8u; ++u) {
                const __m128i v = _mm_set1_epi32(static_cast<int32_t>(llr_q8_24[kTurynWireIdx24[blk * 8u + u]]));
                const __m128i m = _mm_loadu_si128(reinterpret_cast<const __m128i *>(kTurynTNegMask64 + u * 8u + t_off));
                r[u] = _mm_sub_epi32(_mm_xor_si128(v, m), m);
            }
            const __m128i s1_0 = _mm_add_epi32(r[0], r[1]);
            const __m128i s1_1 = _mm_sub_epi32(r[0], r[1]);
            const __m128i s1_2 = _mm_add_epi32(r[2], r[3]);
            const __m128i s1_3 = _mm_sub_epi32(r[2], r[3]);
            const __m128i s1_4 = _mm_add_epi32(r[4], r[5]);
            const __m128i s1_5 = _mm_sub_epi32(r[4], r[5]);
            const __m128i s1_6 = _mm_add_epi32(r[6], r[7]);
            const __m128i s1_7 = _mm_sub_epi32(r[6], r[7]);

            const __m128i s2_0 = _mm_add_epi32(s1_0, s1_2);
            const __m128i s2_1 = _mm_add_epi32(s1_1, s1_3);
            const __m128i s2_2 = _mm_sub_epi32(s1_0, s1_2);
            const __m128i s2_3 = _mm_sub_epi32(s1_1, s1_3);
            const __m128i s2_4 = _mm_add_epi32(s1_4, s1_6);
            const __m128i s2_5 = _mm_add_epi32(s1_5, s1_7);
            const __m128i s2_6 = _mm_sub_epi32(s1_4, s1_6);
            const __m128i s2_7 = _mm_sub_epi32(s1_5, s1_7);

            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w3x64 + blk * 64u + 0u * 8u + t_off), _mm_add_epi32(s2_0, s2_4));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w3x64 + blk * 64u + 1u * 8u + t_off), _mm_add_epi32(s2_1, s2_5));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w3x64 + blk * 64u + 2u * 8u + t_off), _mm_add_epi32(s2_2, s2_6));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w3x64 + blk * 64u + 3u * 8u + t_off), _mm_add_epi32(s2_3, s2_7));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w3x64 + blk * 64u + 4u * 8u + t_off), _mm_sub_epi32(s2_0, s2_4));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w3x64 + blk * 64u + 5u * 8u + t_off), _mm_sub_epi32(s2_1, s2_5));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w3x64 + blk * 64u + 6u * 8u + t_off), _mm_sub_epi32(s2_2, s2_6));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_w3x64 + blk * 64u + 7u * 8u + t_off), _mm_sub_epi32(s2_3, s2_7));
        }
    }

    alignas(16) int32_t a_sh[64];
    alignas(16) int32_t b_sh[64];
    alignas(16) int32_t c_sh[64];
    const __m128i t_lo = _mm_setr_epi32(511, 495, 479, 463);
    const __m128i t_hi = _mm_setr_epi32(447, 431, 415, 399);

    for (uint32_t x = 0u; x < 8u; ++x) {
        const __m128i a_off = _mm_set1_epi32(static_cast<int32_t>(x << 1u));
        const __m128i b_off = _mm_set1_epi32(kTurynBPrioSub[x]);
        const __m128i w0_l = _mm_abs_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(out_w3x64 + 0u * 64u + x * 8u)));
        const __m128i w0_h = _mm_abs_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(out_w3x64 + 0u * 64u + x * 8u + 4u)));
        _mm_store_si128(reinterpret_cast<__m128i *>(a_sh + x * 8u), _mm_add_epi32(_mm_slli_epi32(w0_l, 10), _mm_sub_epi32(t_lo, a_off)));
        _mm_store_si128(reinterpret_cast<__m128i *>(a_sh + x * 8u + 4u), _mm_add_epi32(_mm_slli_epi32(w0_h, 10), _mm_sub_epi32(t_hi, a_off)));

        const __m128i w1_l = _mm_abs_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(out_w3x64 + 1u * 64u + x * 8u)));
        const __m128i w1_h = _mm_abs_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(out_w3x64 + 1u * 64u + x * 8u + 4u)));
        _mm_store_si128(reinterpret_cast<__m128i *>(b_sh + x * 8u), _mm_sub_epi32(_mm_slli_epi32(w1_l, 10), b_off));
        _mm_store_si128(reinterpret_cast<__m128i *>(b_sh + x * 8u + 4u), _mm_sub_epi32(_mm_slli_epi32(w1_h, 10), b_off));

        const __m128i w2_l = _mm_abs_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(out_w3x64 + 2u * 64u + x * 8u)));
        const __m128i w2_h = _mm_abs_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(out_w3x64 + 2u * 64u + x * 8u + 4u)));
        _mm_store_si128(reinterpret_cast<__m128i *>(c_sh + x * 8u), _mm_slli_epi32(w2_l, 10));
        _mm_store_si128(reinterpret_cast<__m128i *>(c_sh + x * 8u + 4u), _mm_slli_epi32(w2_h, 10));
    }

    __m128i best1 = _mm_set1_epi32(-1);
    for (uint32_t a = 0u; a < 8u; ++a) {
        const __m128i al = _mm_load_si128(reinterpret_cast<const __m128i *>(a_sh + a * 8u));
        const __m128i ah = _mm_load_si128(reinterpret_cast<const __m128i *>(a_sh + a * 8u + 4u));
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t c = a ^ b;
            const __m128i kl = _mm_add_epi32(
                _mm_add_epi32(al, _mm_load_si128(reinterpret_cast<const __m128i *>(b_sh + b * 8u))),
                _mm_load_si128(reinterpret_cast<const __m128i *>(c_sh + c * 8u)));
            best1 = ssse3_max_s32(best1, kl);

            const __m128i kh = _mm_add_epi32(
                _mm_add_epi32(ah, _mm_load_si128(reinterpret_cast<const __m128i *>(b_sh + b * 8u + 4u))),
                _mm_load_si128(reinterpret_cast<const __m128i *>(c_sh + c * 8u + 4u)));
            best1 = ssse3_max_s32(best1, kh);
        }
    }

    best1 = ssse3_max_s32(best1, _mm_shuffle_epi32(best1, 0x4E));
    best1 = ssse3_max_s32(best1, _mm_shuffle_epi32(best1, 0xB1));
    const int32_t top1_key = _mm_cvtsi128_si32(best1);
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
    static constexpr uint8_t kShuf4[4][16] = {
        { 0,1,2,3, 4,5,6,7, 8,9,10,11, 12,13,14,15 },
        { 4,5,6,7, 0,1,2,3, 12,13,14,15, 8,9,10,11 },
        { 8,9,10,11, 12,13,14,15, 0,1,2,3, 4,5,6,7 },
        { 12,13,14,15, 8,9,10,11, 4,5,6,7, 0,1,2,3 },
    };
    const __m128i one32 = _mm_set1_epi32(1);
    fwd_layers[0] = 0;

    for (uint32_t t = 0u; t < n_steps; ++t) {
        const int32_t ell = static_cast<int32_t>(llr_q8[order[t]]);
        const int32_t c0 = (ell < 0) ? -ell : 0;
        const int32_t c1 = (ell > 0) ? ell : 0;
        const __m128i vc0 = _mm_set1_epi32(c0);
        const __m128i vc1 = _mm_set1_epi32(c1);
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
                const __m128i v = _mm_load_si128(reinterpret_cast<const __m128i *>(cur + i));
                _mm_store_si128(reinterpret_cast<__m128i *>(nxt + i), _mm_add_epi32(v, vc0));
                memcpy(surv + i, &z4, 4u);
                _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + cur_sz + i), _mm_add_epi32(v, vc1));
                memcpy(surv + cur_sz + i, &o4, 4u);
            }
            scalar_acs_expand_range(cur, nxt, surv, i, cur_sz, c0, c1);
        } else if (op == 1u) {
            const uint32_t delta = step_delta[t];
            if (nxt_sz < 4u) {
                scalar_acs_stay_range(cur, nxt, surv, 0u, nxt_sz, delta, c0, c1);
            } else {
                const uint32_t vec_xor = delta & ~3u;
                const __m128i shuf = _mm_loadu_si128(reinterpret_cast<const __m128i *>(kShuf4[delta & 3u]));
                for (uint32_t i = 0u; i < nxt_sz; i += 4u) {
                    const __m128i v0 = _mm_add_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(cur + i)), vc0);
                    const __m128i raw1 = _mm_load_si128(reinterpret_cast<const __m128i *>(cur + (i ^ vec_xor)));
                    const __m128i lane_word_1 = _mm_add_epi32(_mm_shuffle_epi8(raw1, shuf), vc1);
                    const __m128i gt = _mm_cmpgt_epi32(v0, lane_word_1);
                    const __m128i mn = _mm_or_si128(_mm_and_si128(gt, lane_word_1), _mm_andnot_si128(gt, v0));
                    _mm_store_si128(reinterpret_cast<__m128i *>(nxt + i), mn);
                    const __m128i b32 = _mm_and_si128(gt, one32);
                    const __m128i p16 = _mm_packs_epi32(b32, b32);
                    const uint32_t s4 = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(p16, p16)));
                    memcpy(surv + i, &s4, 4u);
                }
            }
        } else if (op == 2u) {
            uint32_t i = 0u;
            for (; i + 4u <= nxt_sz; i += 4u) {
                const __m128i v0 = _mm_add_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(cur + i)), vc0);
                const __m128i lane_word_1 = _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + nxt_sz + i)), vc1);
                const __m128i gt = _mm_cmpgt_epi32(v0, lane_word_1);
                const __m128i mn = _mm_or_si128(_mm_and_si128(gt, lane_word_1), _mm_andnot_si128(gt, v0));
                _mm_store_si128(reinterpret_cast<__m128i *>(nxt + i), mn);
                const __m128i b32 = _mm_and_si128(gt, one32);
                const __m128i p16 = _mm_packs_epi32(b32, b32);
                const uint32_t s4 = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(p16, p16)));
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
        return golay_kern::scalar_p25_nid_propose_from_tbin(
            llr_q8_64, sum_abs,
            reinterpret_cast<const int32_t (*)[16]>(scratch_tbin384),
            out_nested_scores, out_bmax_256);
    }

    int16_t c0_di[7];
    for (uint32_t di = 0u; di < 7u; ++di) {
        c0_di[di] = static_cast<int16_t>(golay_kern::p25_duid_zero_bias(llr_q8_64, di));
    }

    const uint8_t (*lohi)[32] = reinterpret_cast<const uint8_t (*)[32]>(scratch_tbin384 + 256);
    __m128i *s1_buf = reinterpret_cast<__m128i *>(scratch_tbin384);

    auto load_bin8 = [&](uint32_t g, uint8_t dm_g, uint32_t b) noexcept -> __m128i {
        const __m128i idx8 = _mm_xor_si128(
            _mm_loadl_epi64(reinterpret_cast<const __m128i *>(bobcat::golay::kP25Nested.v_mask_u8[g] + b)),
            _mm_set1_epi8(static_cast<char>(dm_g)));
        const __m128i lo = _mm_shuffle_epi8(
            _mm_load_si128(reinterpret_cast<const __m128i *>(lohi[g] + 0)), idx8);
        const __m128i hi = _mm_shuffle_epi8(
            _mm_load_si128(reinterpret_cast<const __m128i *>(lohi[g] + 16)), idx8);
        return _mm_unpacklo_epi8(lo, hi);
    };

    auto fwht4_16 = [](__m128i &x0, __m128i &x1, __m128i &x2, __m128i &x3) noexcept {
        const __m128i s0 = _mm_add_epi16(x0, x1);
        const __m128i d0 = _mm_sub_epi16(x0, x1);
        const __m128i s1 = _mm_add_epi16(x2, x3);
        const __m128i d1 = _mm_sub_epi16(x2, x3);
        x0 = _mm_add_epi16(s0, s1);
        x1 = _mm_add_epi16(d0, d1);
        x2 = _mm_sub_epi16(s0, s1);
        x3 = _mm_sub_epi16(d0, d1);
    };

    auto store_widen8 = [](int32_t *dst, __m128i v) noexcept {
        const __m128i lo32 = _mm_srai_epi32(_mm_unpacklo_epi16(v, v), 16);
        const __m128i hi32 = _mm_srai_epi32(_mm_unpackhi_epi16(v, v), 16);
        _mm_store_si128(reinterpret_cast<__m128i *>(dst + 0), lo32);
        _mm_store_si128(reinterpret_cast<__m128i *>(dst + 4), hi32);
    };

    for (uint32_t b = 0u; b < 256u; b += 8u) {
        __m128i bmax_v = _mm_set1_epi16(-32768);
        for (uint32_t di = 0u; di < 7u; ++di) {
            const uint8_t *dm = bobcat::golay::kP25Nested.duid_mask[di];
            int32_t *dst_di = out_nested_scores + di * 4096u + b;

            {
                __m128i x0 = _mm_set1_epi16(c0_di[di]);
                __m128i x1 = load_bin8(1u, dm[1], b);
                __m128i x2 = load_bin8(2u, dm[2], b);
                __m128i x3 = load_bin8(3u, dm[3], b);
                fwht4_16(x0, x1, x2, x3);
                _mm_store_si128(s1_buf + 0, x0);
                _mm_store_si128(s1_buf + 1, x1);
                _mm_store_si128(s1_buf + 2, x2);
                _mm_store_si128(s1_buf + 3, x3);
            }
            {
                __m128i x0 = load_bin8(4u, dm[4], b);
                __m128i x1 = load_bin8(5u, dm[5], b);
                __m128i x2 = load_bin8(6u, dm[6], b);
                __m128i x3 = load_bin8(7u, dm[7], b);
                fwht4_16(x0, x1, x2, x3);
                _mm_store_si128(s1_buf + 4, x0);
                _mm_store_si128(s1_buf + 5, x1);
                _mm_store_si128(s1_buf + 6, x2);
                _mm_store_si128(s1_buf + 7, x3);
            }
            {
                __m128i x0 = load_bin8(8u, dm[8], b);
                __m128i x1 = load_bin8(9u, dm[9], b);
                __m128i x2 = load_bin8(10u, dm[10], b);
                __m128i x3 = load_bin8(11u, dm[11], b);
                fwht4_16(x0, x1, x2, x3);
                _mm_store_si128(s1_buf + 8, x0);
                _mm_store_si128(s1_buf + 9, x1);
                _mm_store_si128(s1_buf + 10, x2);
                _mm_store_si128(s1_buf + 11, x3);
            }

            __m128i q3_0 = load_bin8(12u, dm[12], b);
            __m128i q3_1 = load_bin8(13u, dm[13], b);
            __m128i q3_2 = load_bin8(14u, dm[14], b);
            __m128i q3_3 = load_bin8(15u, dm[15], b);
            fwht4_16(q3_0, q3_1, q3_2, q3_3);

            #define SSSE3_STAGE2_COL(R, Q3R) do {                 __m128i c0_ = _mm_load_si128(s1_buf + 0 + (R));                 __m128i c1_ = _mm_load_si128(s1_buf + 4 + (R));                 __m128i c2_ = _mm_load_si128(s1_buf + 8 + (R));                 __m128i c3_ = (Q3R);                 fwht4_16(c0_, c1_, c2_, c3_);                 store_widen8(dst_di + (0u + (R)) * 256u, c0_);                 store_widen8(dst_di + (4u + (R)) * 256u, c1_);                 store_widen8(dst_di + (8u + (R)) * 256u, c2_);                 store_widen8(dst_di + (12u + (R)) * 256u, c3_);                 if (out_bmax_256 != nullptr) {                     const __m128i m01_ = _mm_max_epi16(c0_, c1_);                     const __m128i m23_ = _mm_max_epi16(c2_, c3_);                     bmax_v = _mm_max_epi16(bmax_v, _mm_max_epi16(m01_, m23_));                 }             } while (0)
            SSSE3_STAGE2_COL(0u, q3_0);
            SSSE3_STAGE2_COL(1u, q3_1);
            SSSE3_STAGE2_COL(2u, q3_2);
            SSSE3_STAGE2_COL(3u, q3_3);
            #undef SSSE3_STAGE2_COL
        }
        if (out_bmax_256 != nullptr) {
            store_widen8(out_bmax_256 + b, bmax_v);
        }
    }
    return sum_abs;
}


[[maybe_unused]] static inline uint64_t ssse3_turyn_part512(
    const int32_t *lblk,
    int32_t h_anchor) noexcept {
    const __m128i vh = _mm_set1_epi32(h_anchor);
    const __m128i v25 = _mm_set1_epi32(25);
    uint64_t sum_y = 512ULL;
    uint32_t d_buf[4];
    for (uint32_t a = 0u; a < 8u; ++a) {
        const __m128i la0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(lblk + a * 8u));
        const __m128i la1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(lblk + a * 8u + 4u));
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint32_t c = a ^ b;
            const __m128i d0 = _mm_sub_epi32(vh, _mm_add_epi32(
                _mm_add_epi32(la0, _mm_loadu_si128(reinterpret_cast<const __m128i *>(lblk + 64u + b * 8u))),
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(lblk + 128u + c * 8u))));
            const int m0 = _mm_movemask_epi8(_mm_cmpgt_epi32(v25, _mm_srli_epi32(d0, 16)));
            if (m0 != 0) {
                _mm_storeu_si128(reinterpret_cast<__m128i *>(d_buf), d0);
                for (uint32_t k = 0u; k < 4u; ++k) {
                    const uint32_t q = d_buf[k] >> 16u;
                    if (q <= 24u) sum_y += (golay_kern::turyn_block_exp_p_q31(d_buf[k]) >> (7u + q));
                }
            }
            const __m128i d1 = _mm_sub_epi32(vh, _mm_add_epi32(
                _mm_add_epi32(la1, _mm_loadu_si128(reinterpret_cast<const __m128i *>(lblk + 64u + b * 8u + 4u))),
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(lblk + 128u + c * 8u + 4u))));
            const int m1 = _mm_movemask_epi8(_mm_cmpgt_epi32(v25, _mm_srli_epi32(d1, 16)));
            if (m1 != 0) {
                _mm_storeu_si128(reinterpret_cast<__m128i *>(d_buf), d1);
                for (uint32_t k = 0u; k < 4u; ++k) {
                    const uint32_t q = d_buf[k] >> 16u;
                    if (q <= 24u) sum_y += (golay_kern::turyn_block_exp_p_q31(d_buf[k]) >> (7u + q));
                }
            }
        }
    }
    return sum_y;
}
