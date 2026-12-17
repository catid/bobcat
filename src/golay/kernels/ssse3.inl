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
                __builtin_memcpy(surv + i, &z4, 4u);
                _mm_storeu_si128(reinterpret_cast<__m128i *>(nxt + cur_sz + i), _mm_add_epi32(v, vc1));
                __builtin_memcpy(surv + cur_sz + i, &o4, 4u);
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
                    const __m128i v1 = _mm_add_epi32(_mm_shuffle_epi8(raw1, shuf), vc1);
                    const __m128i gt = _mm_cmpgt_epi32(v0, v1);
                    const __m128i mn = _mm_or_si128(_mm_and_si128(gt, v1), _mm_andnot_si128(gt, v0));
                    _mm_store_si128(reinterpret_cast<__m128i *>(nxt + i), mn);
                    const __m128i b32 = _mm_and_si128(gt, one32);
                    const __m128i p16 = _mm_packs_epi32(b32, b32);
                    const uint32_t s4 = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(p16, p16)));
                    __builtin_memcpy(surv + i, &s4, 4u);
                }
            }
        } else if (op == 2u) {
            uint32_t i = 0u;
            for (; i + 4u <= nxt_sz; i += 4u) {
                const __m128i v0 = _mm_add_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(cur + i)), vc0);
                const __m128i v1 = _mm_add_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(cur + nxt_sz + i)), vc1);
                const __m128i gt = _mm_cmpgt_epi32(v0, v1);
                const __m128i mn = _mm_or_si128(_mm_and_si128(gt, v1), _mm_andnot_si128(gt, v0));
                _mm_store_si128(reinterpret_cast<__m128i *>(nxt + i), mn);
                const __m128i b32 = _mm_and_si128(gt, one32);
                const __m128i p16 = _mm_packs_epi32(b32, b32);
                const uint32_t s4 = static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(p16, p16)));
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
