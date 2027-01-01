/*
 * Bobcat (BOBCAT_1.0) — Per-ISA Layer-2 Kernels (`fec_layer2_kernels.inl`):
 *   1. `boxplus_q4_array_impl` (`FNV-1a = 0x836152349828b74b` exact integer Jacobian, six shuffle constants on V128)
 *   2. `combine_xor_q4_impl` (`C_P = C_A ^ C_B` soft LLR combining with `kCap = 60` peak normalization)
 *   3. `glare_filter_q4_impl` (`0`-float, `0`-div integer Huber/Tukey saturation attenuation,
 */

namespace layer2_impl {

inline int8_t glare_sample_scalar(int16_t raw_q3, bool sat) noexcept {
    if (sat) return 0;
    int32_t v = static_cast<int32_t>(raw_q3);
    const int32_t mg = (v < 0) ? -v : v;
    if (mg > 192) {
        return 0;
    }
    if (mg > 96) {
        const int32_t shrunk = 96 - ((mg - 96) >> 1);
        v = (v < 0) ? -shrunk : shrunk;
    }
    if (v > 127) v = 127;
    else if (v < -127) v = -127;
    return static_cast<int8_t>(v);
}

void glare_filter_q4_impl(
    const int16_t *raw_samples_q3,
    const uint8_t *sat_mask_bytes,
    size_t count,
    int8_t *out_llr_q4) noexcept {
    size_t i = 0u;
#if BOBCAT_FEC_TU_ISA == 3
    const __m512i v_lo   = _mm512_set1_epi16(-193);
    const __m512i v_hi   = _mm512_set1_epi16(193);
    const __m512i v_96   = _mm512_set1_epi16(96);
    const __m512i v_192  = _mm512_set1_epi16(192);
    const __m512i v_zero = _mm512_setzero_si512();
    for (; i + 32u <= count; i += 32u) {
        __m512i v = _mm512_loadu_si512(raw_samples_q3 + i);
        v = _mm512_min_epi16(_mm512_max_epi16(v, v_lo), v_hi);
        const __m512i mg = _mm512_abs_epi16(v);
        const __m512i over = _mm512_max_epi16(_mm512_sub_epi16(mg, v_96), v_zero);
        const __m512i shrunk = _mm512_sub_epi16(v_96, _mm512_srli_epi16(over, 1));
        __m512i out_mg = _mm512_mask_mov_epi16(mg, _mm512_cmpgt_epi16_mask(mg, v_96), shrunk);
        __mmask32 z_mask = _mm512_cmpgt_epi16_mask(mg, v_192);
        if (sat_mask_bytes != nullptr) {
            const uint8_t *sp = sat_mask_bytes + (i >> 3u);
            const uint32_t m32 = static_cast<uint32_t>(sp[0]) |
                                 (static_cast<uint32_t>(sp[1]) << 8u) |
                                 (static_cast<uint32_t>(sp[2]) << 16u) |
                                 (static_cast<uint32_t>(sp[3]) << 24u);
            z_mask |= static_cast<__mmask32>(m32);
        }
        out_mg = _mm512_mask_mov_epi16(out_mg, z_mask, v_zero);
        const __m512i signed16 = _mm512_mask_sub_epi16(
            out_mg, _mm512_cmplt_epi16_mask(v, v_zero), v_zero, out_mg);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_llr_q4 + i),
                            _mm512_cvtepi16_epi8(signed16));
    }
#elif BOBCAT_FEC_TU_ISA == 2
    const __m256i v_lo     = _mm256_set1_epi16(-193);
    const __m256i v_hi     = _mm256_set1_epi16(193);
    const __m256i v_96     = _mm256_set1_epi16(96);
    const __m256i v_192    = _mm256_set1_epi16(192);
    const __m256i v_zero   = _mm256_setzero_si256();
    const __m256i bits_m16 = _mm256_setr_epi16(
        1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, -32768);
    for (; i + 16u <= count; i += 16u) {
        __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(raw_samples_q3 + i));
        v = _mm256_min_epi16(_mm256_max_epi16(v, v_lo), v_hi);
        const __m256i mg = _mm256_abs_epi16(v);
        const __m256i over = _mm256_max_epi16(_mm256_sub_epi16(mg, v_96), v_zero);
        const __m256i shrunk = _mm256_sub_epi16(v_96, _mm256_srli_epi16(over, 1));
        __m256i out_mg = _mm256_blendv_epi8(mg, shrunk, _mm256_cmpgt_epi16(mg, v_96));
        __m256i z_mask = _mm256_cmpgt_epi16(mg, v_192);
        if (sat_mask_bytes != nullptr) {
            const uint8_t *sp = sat_mask_bytes + (i >> 3u);
            const uint16_t m16 = static_cast<uint16_t>(sp[0]) | (static_cast<uint16_t>(sp[1]) << 8u);
            const __m256i sm_v = _mm256_set1_epi16(static_cast<int16_t>(m16));
            z_mask = _mm256_or_si256(z_mask, _mm256_cmpeq_epi16(_mm256_and_si256(sm_v, bits_m16), bits_m16));
        }
        out_mg = _mm256_andnot_si256(z_mask, out_mg);
        const __m256i signed16 = _mm256_sign_epi16(out_mg, v);
        const __m256i p8 = _mm256_packs_epi16(signed16, signed16);
        const __m128i out16 = _mm256_castsi256_si128(_mm256_permute4x64_epi64(p8, 0xD8));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out_llr_q4 + i), out16);
    }
#elif BOBCAT_FEC_TU_ISA == 1
    const __m128i v_lo    = _mm_set1_epi16(-193);
    const __m128i v_hi    = _mm_set1_epi16(193);
    const __m128i v_96    = _mm_set1_epi16(96);
    const __m128i v_192   = _mm_set1_epi16(192);
    const __m128i v_zero  = _mm_setzero_si128();
    const __m128i bits_m8 = _mm_setr_epi16(1, 2, 4, 8, 16, 32, 64, 128);
    for (; i + 8u <= count; i += 8u) {
        __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(raw_samples_q3 + i));
        v = _mm_min_epi16(_mm_max_epi16(v, v_lo), v_hi);
        const __m128i mg = _mm_abs_epi16(v);
        const __m128i over = _mm_max_epi16(_mm_sub_epi16(mg, v_96), v_zero);
        const __m128i shrunk = _mm_sub_epi16(v_96, _mm_srli_epi16(over, 1));
        const __m128i gt96 = _mm_cmpgt_epi16(mg, v_96);
        __m128i out_mg = _mm_or_si128(_mm_and_si128(gt96, shrunk), _mm_andnot_si128(gt96, mg));
        __m128i z_mask = _mm_cmpgt_epi16(mg, v_192);
        if (sat_mask_bytes != nullptr) {
            const __m128i sm_v = _mm_set1_epi16(static_cast<int16_t>(sat_mask_bytes[i >> 3u]));
            z_mask = _mm_or_si128(z_mask, _mm_cmpeq_epi16(_mm_and_si128(sm_v, bits_m8), bits_m8));
        }
        out_mg = _mm_andnot_si128(z_mask, out_mg);
        const __m128i signed16 = _mm_sign_epi16(out_mg, v);
        const __m128i p8 = _mm_packs_epi16(signed16, signed16);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(out_llr_q4 + i), p8);
    }
#elif BOBCAT_FEC_TU_ISA == 4
    alignas(16) static constexpr uint16_t kGlareBits8[8] = {1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u};
    const int16x8_t  v_lo    = vdupq_n_s16(-193);
    const int16x8_t  v_hi    = vdupq_n_s16(193);
    const int16x8_t  v_96    = vdupq_n_s16(96);
    const int16x8_t  v_192   = vdupq_n_s16(192);
    const int16x8_t  v_zero  = vdupq_n_s16(0);
    const uint16x8_t bits_m8 = vld1q_u16(kGlareBits8);
    for (; i + 8u <= count; i += 8u) {
        int16x8_t v = vld1q_s16(raw_samples_q3 + i);
        v = vminq_s16(vmaxq_s16(v, v_lo), v_hi);
        const int16x8_t mg = vabsq_s16(v);
        const int16x8_t over = vmaxq_s16(vsubq_s16(mg, v_96), v_zero);
        const int16x8_t shrunk = vsubq_s16(v_96, vshrq_n_s16(over, 1));
        int16x8_t out_mg = vbslq_s16(vcgtq_s16(mg, v_96), shrunk, mg);
        uint16x8_t z_mask = vcgtq_s16(mg, v_192);
        if (sat_mask_bytes != nullptr) {
            const uint16x8_t sm_v = vdupq_n_u16(static_cast<uint16_t>(sat_mask_bytes[i >> 3u]));
            z_mask = vorrq_u16(z_mask, vceqq_u16(vandq_u16(sm_v, bits_m8), bits_m8));
        }
        out_mg = vbicq_s16(out_mg, vreinterpretq_s16_u16(z_mask));
        const int16x8_t signed16 = vbslq_s16(vcltq_s16(v, v_zero), vnegq_s16(out_mg), out_mg);
        vst1_s8(out_llr_q4 + i, vqmovn_s16(signed16));
    }
#elif BOBCAT_FEC_TU_ISA == 5
    const v128_t v_144   = wasm_i16x8_splat(144);
    const v128_t v_192   = wasm_i16x8_splat(192);
    const v128_t v_zero  = wasm_i16x8_splat(0);
    const v128_t bits_m8 = wasm_i16x8_const(1, 2, 4, 8, 16, 32, 64, 128);
    if (sat_mask_bytes == nullptr) {
        for (; i + 16u <= count; i += 16u) {
            const v128_t v0  = wasm_v128_load(raw_samples_q3 + i);
            const v128_t lane_word_1  = wasm_v128_load(raw_samples_q3 + i + 8u);
            const v128_t mg0 = wasm_i16x8_abs(v0);
            const v128_t mg1 = wasm_i16x8_abs(lane_word_1);
            const v128_t om0 = wasm_v128_and(wasm_u16x8_min(mg0, wasm_i16x8_sub(v_144, wasm_u16x8_shr(mg0, 1))),
                                             wasm_u16x8_le(mg0, v_192));
            const v128_t om1 = wasm_v128_and(wasm_u16x8_min(mg1, wasm_i16x8_sub(v_144, wasm_u16x8_shr(mg1, 1))),
                                             wasm_u16x8_le(mg1, v_192));
            const v128_t s0  = wasm_v128_bitselect(wasm_i16x8_neg(om0), om0, wasm_i16x8_lt(v0, v_zero));
            const v128_t s1  = wasm_v128_bitselect(wasm_i16x8_neg(om1), om1, wasm_i16x8_lt(lane_word_1, v_zero));
            wasm_v128_store(out_llr_q4 + i, wasm_i8x16_narrow_i16x8(s0, s1));
        }
    } else {
        for (; i + 16u <= count; i += 16u) {
            const v128_t v0  = wasm_v128_load(raw_samples_q3 + i);
            const v128_t lane_word_1  = wasm_v128_load(raw_samples_q3 + i + 8u);
            const v128_t mg0 = wasm_i16x8_abs(v0);
            const v128_t mg1 = wasm_i16x8_abs(lane_word_1);
            const size_t mb  = i >> 3u;
            const v128_t sm0 = wasm_i16x8_splat(static_cast<int16_t>(sat_mask_bytes[mb]));
            const v128_t sm1 = wasm_i16x8_splat(static_cast<int16_t>(sat_mask_bytes[mb + 1u]));
            const v128_t kp0 = wasm_v128_andnot(wasm_u16x8_le(mg0, v_192),
                                                wasm_i16x8_eq(wasm_v128_and(sm0, bits_m8), bits_m8));
            const v128_t kp1 = wasm_v128_andnot(wasm_u16x8_le(mg1, v_192),
                                                wasm_i16x8_eq(wasm_v128_and(sm1, bits_m8), bits_m8));
            const v128_t om0 = wasm_v128_and(wasm_u16x8_min(mg0, wasm_i16x8_sub(v_144, wasm_u16x8_shr(mg0, 1))), kp0);
            const v128_t om1 = wasm_v128_and(wasm_u16x8_min(mg1, wasm_i16x8_sub(v_144, wasm_u16x8_shr(mg1, 1))), kp1);
            const v128_t s0  = wasm_v128_bitselect(wasm_i16x8_neg(om0), om0, wasm_i16x8_lt(v0, v_zero));
            const v128_t s1  = wasm_v128_bitselect(wasm_i16x8_neg(om1), om1, wasm_i16x8_lt(lane_word_1, v_zero));
            wasm_v128_store(out_llr_q4 + i, wasm_i8x16_narrow_i16x8(s0, s1));
        }
    }
    for (; i + 8u <= count; i += 8u) {
        const v128_t v  = wasm_v128_load(raw_samples_q3 + i);
        const v128_t mg = wasm_i16x8_abs(v);
        v128_t out_mg   = wasm_v128_and(wasm_u16x8_min(mg, wasm_i16x8_sub(v_144, wasm_u16x8_shr(mg, 1))),
                                        wasm_u16x8_le(mg, v_192));
        v128_t z_mask   = wasm_i16x8_splat(0);
        if (sat_mask_bytes != nullptr) {
            const v128_t sm_v = wasm_i16x8_splat(static_cast<int16_t>(sat_mask_bytes[i >> 3u]));
            z_mask = wasm_v128_or(z_mask, wasm_i16x8_eq(wasm_v128_and(sm_v, bits_m8), bits_m8));
        }
        out_mg = wasm_v128_andnot(out_mg, z_mask);
        const v128_t signed16 = wasm_v128_bitselect(
            wasm_i16x8_neg(out_mg), out_mg, wasm_i16x8_lt(v, v_zero));
        const v128_t p8 = wasm_i8x16_narrow_i16x8(signed16, signed16);
        wasm_v128_store64_lane(out_llr_q4 + i, p8, 0);
    }
#endif
    for (; i < count; ++i) {
        const bool sat = (sat_mask_bytes != nullptr) &&
                         (((sat_mask_bytes[i >> 3u] >> (i & 7u)) & 1u) != 0u);
        out_llr_q4[i] = glare_sample_scalar(raw_samples_q3[i], sat);
    }
}

void boxplus_q4_array_impl(
    const int8_t *a_q4,
    const int8_t *b_q4,
    size_t count,
    int8_t *out_q4) noexcept {
    size_t i = 0u;
#if BOBCAT_FEC_TU_ISA == 3
    // Vectorized 64-byte Skylake-X AVX-512BW exact integer Jacobian boxplus (`0x836152349828b74b`!)
    const __m512i z0 = _mm512_setzero_si512();
    for (; i + 64u <= count; i += 64u) {
        const __m512i va = _mm512_loadu_si512(a_q4 + i);
        const __m512i vb = _mm512_loadu_si512(b_q4 + i);
        const __m512i aa = _mm512_abs_epi8(va);
        const __m512i bb = _mm512_abs_epi8(vb);
        const __m512i x  = _mm512_min_epu8(aa, bb);
        const __m512i mx_ab = _mm512_max_epu8(aa, bb);
        const __m512i d  = _mm512_sub_epi8(mx_ab, x);

        auto le_u8 = [](__m512i lhs, int k) noexcept -> __mmask64 {
            return _mm512_cmple_epu8_mask(lhs, _mm512_set1_epi8(char(k)));
        };
        auto ge_u8 = [](__m512i lhs, __m512i rhs) noexcept -> __mmask64 {
            return _mm512_cmpge_epu8_mask(lhs, rhs);
        };
        auto sel_u8 = [](__mmask64 m, __m512i f, int t_val) noexcept -> __m512i {
            return _mm512_mask_set1_epi8(f, m, char(t_val));
        };

        const __mmask64 nz_d21 = _mm512_cmpgt_epu8_mask(x, z0) & le_u8(d, 21);

        __m512i t1 = _mm512_set1_epi8(10);
        t1 = sel_u8(le_u8(d, 20), t1, 7);
        t1 = sel_u8(le_u8(d, 19), t1, 5);
        t1 = sel_u8(le_u8(d, 17), t1, 4);
        t1 = sel_u8(le_u8(d, 16), t1, 3);
        t1 = sel_u8(le_u8(d, 13), t1, 2);
        t1 = sel_u8(le_u8(d, 7),  t1, 1);
        __m512i red = _mm512_maskz_set1_epi8(nz_d21 & ge_u8(x, t1), 1);

        __m512i t2 = _mm512_set1_epi8(12);
        t2 = sel_u8(le_u8(d, 11), t2, 8);
        t2 = sel_u8(le_u8(d, 10), t2, 6);
        t2 = sel_u8(le_u8(d, 9),  t2, 5);
        t2 = sel_u8(le_u8(d, 7),  t2, 4);
        t2 = sel_u8(le_u8(d, 5),  t2, 3);
        t2 = sel_u8(le_u8(d, 2),  t2, 2);
        red = _mm512_mask_add_epi8(red, nz_d21 & le_u8(d, 12) & ge_u8(x, t2), red, _mm512_set1_epi8(1));

        __m512i t3 = _mm512_set1_epi8(25);
        t3 = sel_u8(le_u8(d, 7), t3, 10);
        t3 = sel_u8(le_u8(d, 6), t3, 8);
        t3 = sel_u8(le_u8(d, 5), t3, 6);
        t3 = sel_u8(le_u8(d, 4), t3, 5);
        t3 = sel_u8(le_u8(d, 2), t3, 4);
        red = _mm512_mask_add_epi8(red, nz_d21 & le_u8(d, 8) & ge_u8(x, t3), red, _mm512_set1_epi8(1));

        __m512i t4 = _mm512_set1_epi8(12);
        t4 = sel_u8(le_u8(d, 3), t4, 9);
        t4 = _mm512_mask_add_epi8(t4, le_u8(d, 2), d, _mm512_set1_epi8(5));
        red = _mm512_mask_add_epi8(red, nz_d21 & le_u8(d, 4) & ge_u8(x, t4), red, _mm512_set1_epi8(1));

        __m512i t5 = _mm512_set1_epi8(17);
        t5 = sel_u8(le_u8(d, 1), t5, 10);
        t5 = sel_u8(le_u8(d, 0), t5, 8);
        red = _mm512_mask_add_epi8(red, nz_d21 & le_u8(d, 2) & ge_u8(x, t5), red, _mm512_set1_epi8(1));

        red = _mm512_mask_add_epi8(red, nz_d21 & le_u8(d, 0) & ge_u8(x, _mm512_set1_epi8(21)),
                                   red, _mm512_set1_epi8(1));

        const __m512i m = _mm512_sub_epi8(x, red);
        const __mmask64 neg = _mm512_cmplt_epi8_mask(_mm512_xor_si512(va, vb), z0);
        _mm512_storeu_si512(out_q4 + i, _mm512_mask_sub_epi8(m, neg, z0, m));
    }
#elif O14A_V128 && !(defined(BOBCAT_WASM_ONLY) && BOBCAT_MAX_BLOCK == 256 && \
                      !BOBCAT_ENABLE_REGIME_SHORT && BOBCAT_ENABLE_REGIME_TBCC && !BOBCAT_ENABLE_REGIME_LDPC)
    // The TBCC-only AirGap reactor uses the scalar tail to stay within 39,000 compressed bytes.
    // Row r identifies the first x for which the scalar rule subtracts r+1.
    // In row zero d=0..7 share a threshold. All other rows vanish by d=13.
    struct Thresholds {
        I8 row[6][16]{};
        constexpr Thresholds() {
            for (int r = 0; r < 6; ++r) {
                for (int j = 0; j < 16; ++j) {
                    const int d = j + (r == 0 ? 7 : 0);
                    int x = 1;
                    while (x <= 128 && exact_boxplus_reduction_q4(x, d) <= r) ++x;
                    row[r][j] = I8(x - 2);
                }
            }
        }
    };
    static constexpr Thresholds thresholds{};
    using namespace v128;
    for (; count - i >= 16u; i += 16u) {
        const B a = rd(a_q4 + i), b = rd(b_q4 + i);
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2
        const B aa = B(_mm_abs_epi8(__m128i(a)));
        const B bb = B(_mm_abs_epi8(__m128i(b)));
#else
        const B aa = (S(a) < 0) ? -a : a;
        const B bb = (S(b) < 0) ? -b : b;
#endif
        const B x = min(aa, bb);
        const B d = max(aa, bb) - x;
        const B j0 = min(subs(d, splat(7)), splat(15));
        const B j = min(d, splat(15));
        // x=0..128 maps to signed -1..127. A threshold of 129 never matches.
        const S xm1 = S(x - splat(1));
        const auto step = [&](int r, B index) {
            return B(xm1 > S(perm(rd(thresholds.row[r]), index)));
        };
        const B m = x + step(0, j0) + step(1, j) + step(2, j)
                      + step(3, j) + step(4, j) + step(5, j);
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2
        // Keep the XOR sign, but never give psignb a zero control byte.
        wr(out_q4 + i, _mm_sign_epi8(__m128i(m), __m128i((a ^ b) | splat(15))));
#else
        wr(out_q4 + i, (S(a ^ b) < 0) ? -m : m);
#endif
    }
#endif
    BOBCAT_FEC_NOVEC_LOOP
    for (; i < count; ++i) {
        out_q4[i] = ::bobcat::fec_detail::exact_boxplus_q4(a_q4[i], b_q4[i]);
    }
}

BOBCAT_FEC_SCALAR_FN void combine_xor_q4_impl(
    uint32_t n_bits,
    const int8_t *rx_target_llr_q4,
    const int8_t *rx_xor_llr_q4,
    const uint8_t *partner_codeword_bytes,
    int8_t *out_llr_q4) noexcept {
    int32_t peak = 0;
    BOBCAT_FEC_NOVEC_LOOP
    for (uint32_t j = 0u; j < n_bits; ++j) {
        const int32_t rx_a = (rx_target_llr_q4 == nullptr)
            ? 0
            : clamp_q4_val(static_cast<int32_t>(rx_target_llr_q4[j]));
        const int32_t rx_p = clamp_q4_val(static_cast<int32_t>(rx_xor_llr_q4[j]));
        const unsigned cb = (partner_codeword_bytes[j >> 3u] >> (j & 7u)) & 1u;
        const int32_t sum = rx_a + (cb ? -rx_p : rx_p);
        const int32_t mg  = (sum < 0) ? -sum : sum;
        if (mg > peak) peak = mg;
    }

    static constexpr int32_t kCap = 60;
    const int32_t half = peak >> 1;
    BOBCAT_FEC_NOVEC_LOOP
    for (uint32_t j = 0u; j < n_bits; ++j) {
        const int32_t rx_a = (rx_target_llr_q4 == nullptr)
            ? 0
            : clamp_q4_val(static_cast<int32_t>(rx_target_llr_q4[j]));
        const int32_t rx_p = clamp_q4_val(static_cast<int32_t>(rx_xor_llr_q4[j]));
        const unsigned cb = (partner_codeword_bytes[j >> 3u] >> (j & 7u)) & 1u;
        int32_t v = rx_a + (cb ? -rx_p : rx_p);
        if (peak > kCap) {
            const int32_t num = v * kCap + ((v >= 0) ? half : -half);
            v = num / peak;
        }
        out_llr_q4[j] = static_cast<int8_t>(clamp_q4_val(v));
    }
}

// ============================================================================
// 4. Spatial 2x2-Quad Optical Glare & Halo Conditioner (`glare_filter_quads224_q4_impl`):
//    14x8 Batcher Odd-Even Merge Sort order statistics (Batcher 1968; Tukey 1977) +
//    Box-Tiao (1968) two-component Gaussian/Cauchy Bayesian mixture LUT + 2x2-quad
//    halo pedestal subtraction / steep-slope blanking + fused symmetric Q5->Q4 output.

// ============================================================================

namespace quads224_detail {

alignas(64) inline constexpr int16_t kRecipQ15[128] = {
    16384, 16384,  8192,  5461,  4096,  3277,  2731,  2341,  2048,  1820,  1638,  1489,  1365,  1260,  1170,  1092,
     1024,   964,   910,   862,   819,   780,   745,   712,   683,   655,   630,   607,   585,   565,   546,   529,
      512,   496,   482,   468,   455,   443,   431,   420,   410,   400,   390,   381,   372,   364,   356,   349,
      341,   334,   328,   321,   315,   309,   303,   298,   293,   287,   282,   278,   273,   269,   264,   260,
      256,   252,   248,   245,   241,   237,   234,   231,   228,   224,   221,   218,   216,   213,   210,   207,
      205,   202,   200,   197,   195,   193,   191,   188,   186,   184,   182,   180,   178,   176,   174,   172,
      171,   169,   167,   165,   164,   162,   161,   159,   158,   156,   155,   153,   152,   150,   149,   148,
      146,   145,   144,   142,   141,   140,   139,   138,   137,   135,   134,   133,   132,   131,   130,   129
};

alignas(64) inline constexpr uint8_t kLutLinear[64] = {
     1,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
    48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63
};

alignas(64) inline constexpr uint8_t kLutBayesGlare[2][64] = {
    {
         1,  3,  6,  9, 12, 15, 18, 20, 23, 25, 27, 28, 30, 30, 31, 31,
        31, 31, 30, 30, 29, 28, 27, 26, 25, 24, 23, 21, 20, 18, 16, 15,
        13, 11,  9,  8,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
         0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0
    },
    {
         1,  2,  3,  5,  7,  8, 10, 12, 13, 15, 17, 18, 20, 21, 23, 24,
        26, 27, 28, 29, 30, 30, 31, 31, 31, 31, 30, 30, 29, 28, 28, 27,
        26, 25, 23, 22, 21, 20, 18, 17, 16, 14, 13, 11, 10,  8,  7,  6,
         5,  4,  3,  2,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0
    }
};

#if defined(__GNUC__) || defined(__clang__)
__attribute__((always_inline))
#endif
static inline uint16_t load_le16_q(const uint8_t *p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u);
}

static inline int compute_scale_shift(int16_t active_q2_16) noexcept {
    if (active_q2_16 <= 63) return 0;
    uint32_t tq = static_cast<uint32_t>(active_q2_16) >> 6u;
    int shift = 1;
    if (tq >= 256u) { tq >>= 8u; shift += 8; }
    if (tq >= 16u)  { tq >>= 4u; shift += 4; }
    if (tq >= 4u)   { tq >>= 2u; shift += 2; }
    if (tq >= 2u)   { shift += 1; }
    return shift;
}

BOBCAT_FEC_SCALAR_FN static inline int16_t median8_scalar(const int16_t *x_in) noexcept {
    int16_t x0 = x_in[0], x1 = x_in[1], x2 = x_in[2], x3 = x_in[3];
    int16_t x4 = x_in[4], x5 = x_in[5], x6 = x_in[6], x7 = x_in[7];
    auto cs = [](int16_t &a, int16_t &b) noexcept {
        const int16_t lo = (a < b) ? a : b;
        const int16_t hi = (a < b) ? b : a;
        a = lo;
        b = hi;
    };
    cs(x0, x1); cs(x2, x3); cs(x4, x5); cs(x6, x7);
    cs(x0, x2); cs(x1, x3); cs(x4, x6); cs(x5, x7);
    cs(x1, x2); cs(x5, x6);
    cs(x0, x4); cs(x1, x5); cs(x2, x6); cs(x3, x7);
    cs(x2, x4); cs(x3, x5);
    cs(x1, x2); cs(x3, x4); cs(x5, x6);
    return static_cast<int16_t>((static_cast<int32_t>(x3) + static_cast<int32_t>(x4) + 1) >> 1);
}

#define BOBCAT_BATCHER_SORT14(CS) \
    CS(0, 1); CS(2, 3); CS(4, 5); CS(6, 7); CS(8, 9); CS(10, 11); CS(12, 13); \
    CS(0, 2); CS(1, 3); CS(4, 6); CS(5, 7); CS(8, 10); CS(9, 11); \
    CS(1, 2); CS(5, 6); CS(9, 10); \
    CS(0, 4); CS(1, 5); CS(2, 6); CS(3, 7); CS(8, 12); CS(9, 13); \
    CS(2, 4); CS(3, 5); CS(10, 12); CS(11, 13); \
    CS(1, 2); CS(3, 4); CS(5, 6); CS(9, 10); CS(11, 12); \
    CS(0, 8); CS(1, 9); CS(2, 10); CS(3, 11); CS(4, 12); CS(5, 13); \
    CS(4, 8); CS(5, 9); CS(6, 10); CS(7, 11); \
    CS(2, 4); CS(3, 5); CS(6, 8); CS(7, 9); CS(10, 12); CS(11, 13); \
    CS(1, 2); CS(3, 4); CS(5, 6); CS(7, 8); CS(9, 10); CS(11, 12)

#if BOBCAT_FEC_TU_ISA == 4
alignas(16) inline constexpr int16_t kNeonBitMask8[8] = {1, 2, 4, 8, 16, 32, 64, 128};
alignas(16) inline constexpr uint8_t kNeonDiagRotTbl[8][16] = {
    { 0, 1,  6, 7,  8, 9, 14,15, 16,17, 22,23, 24,25, 30,31},
    { 6, 7,  8, 9, 14,15, 16,17, 22,23, 24,25, 30,31,  0, 1},
    { 8, 9, 14,15, 16,17, 22,23, 24,25, 30,31,  0, 1,  6, 7},
    {14,15, 16,17, 22,23, 24,25, 30,31,  0, 1,  6, 7,  8, 9},
    {16,17, 22,23, 24,25, 30,31,  0, 1,  6, 7,  8, 9, 14,15},
    {22,23, 24,25, 30,31,  0, 1,  6, 7,  8, 9, 14,15, 16,17},
    {24,25, 30,31,  0, 1,  6, 7,  8, 9, 14,15, 16,17, 22,23},
    {30,31,  0, 1,  6, 7,  8, 9, 14,15, 16,17, 22,23, 24,25}
};

template <bool HasSat>
__attribute__((noinline))
static uint32_t prep224_neon_extract(
    const int16_t *raw_q3,
    const uint8_t *sat_mask28,
    int16_t *psub,
    bool *any_sat_out,
    int *n_zero_out) noexcept {
    const int16x8_t  v_min16 = vdupq_n_s16(-32767);
    const int16x8_t  v_cap64 = vdupq_n_s16(64);
    const int16x8_t  v_zero  = vdupq_n_s16(0);
    const uint16x8_t bits_m8 = vreinterpretq_u16_s16(vld1q_s16(kNeonBitMask8));
    bool any_sat = false;
    uint16x8_t gate_acc = vdupq_n_u16(0);
    uint16x8_t zero_acc = vdupq_n_u16(0);

    for (int r = 0; r < 14; ++r) {
        int16x8_t vlo = vmaxq_s16(vld1q_s16(raw_q3 + r * 16), v_min16);
        int16x8_t vhi = vmaxq_s16(vld1q_s16(raw_q3 + r * 16 + 8), v_min16);
        if constexpr (HasSat) {
            const uint16_t sm = load_le16_q(sat_mask28 + 2 * r);
            if (__builtin_expect(sm != 0u, 0)) {
                any_sat = true;
                const uint16x8_t sm_lo = vdupq_n_u16(static_cast<uint16_t>(sm & 0xFFu));
                const uint16x8_t sm_hi = vdupq_n_u16(static_cast<uint16_t>((sm >> 8u) & 0xFFu));
                vlo = vreinterpretq_s16_u16(vbicq_u16(vreinterpretq_u16_s16(vlo), vceqq_u16(vandq_u16(sm_lo, bits_m8), bits_m8)));
                vhi = vreinterpretq_s16_u16(vbicq_u16(vreinterpretq_u16_s16(vhi), vceqq_u16(vandq_u16(sm_hi, bits_m8), bits_m8)));
            }
        }
        const int16x8_t alo = vabsq_s16(vlo);
        const int16x8_t ahi = vabsq_s16(vhi);
        gate_acc = vaddq_u16(gate_acc, vreinterpretq_u16_s16(vaddq_s16(vminq_s16(alo, v_cap64), vminq_s16(ahi, v_cap64))));
        uint8x16x2_t pair{vreinterpretq_u8_s16(alo), vreinterpretq_u8_s16(ahi)};
        const int16x8_t d = vreinterpretq_s16_u8(vqtbl2q_u8(pair, vld1q_u8(kNeonDiagRotTbl[(3 * r) & 7])));
        zero_acc = vsubq_u16(zero_acc, vceqq_s16(d, v_zero));
        vst1q_s16(psub + r * 8, d);
    }
    *any_sat_out = any_sat;
    *n_zero_out  = static_cast<int>(vaddlvq_u16(zero_acc));
    return vaddlvq_u16(gate_acc);
}

__attribute__((noinline))
static void prep224_neon_sort14(int16_t *psub) noexcept {
    int16x8_t s0  = vld1q_s16(psub +   0);
    int16x8_t s1  = vld1q_s16(psub +   8);
    int16x8_t s2  = vld1q_s16(psub +  16);
    int16x8_t s3  = vld1q_s16(psub +  24);
    int16x8_t s4  = vld1q_s16(psub +  32);
    int16x8_t s5  = vld1q_s16(psub +  40);
    int16x8_t s6  = vld1q_s16(psub +  48);
    int16x8_t s7  = vld1q_s16(psub +  56);
    int16x8_t s8  = vld1q_s16(psub +  64);
    int16x8_t s9  = vld1q_s16(psub +  72);
    int16x8_t s10 = vld1q_s16(psub +  80);
    int16x8_t s11 = vld1q_s16(psub +  88);
    int16x8_t s12 = vld1q_s16(psub +  96);
    int16x8_t s13 = vld1q_s16(psub + 104);

    #define BOBCAT_NEON_CS(I, J) do { \
        int16x8_t a_ = s##I, b_ = s##J; \
        s##I = vminq_s16(a_, b_); \
        s##J = vmaxq_s16(a_, b_); \
    } while (0)
    BOBCAT_BATCHER_SORT14(BOBCAT_NEON_CS);
    #undef BOBCAT_NEON_CS

    vst1q_s16(psub +   0, s0);  vst1q_s16(psub +   8, s1);
    vst1q_s16(psub +  16, s2);  vst1q_s16(psub +  24, s3);
    vst1q_s16(psub +  32, s4);  vst1q_s16(psub +  40, s5);
    vst1q_s16(psub +  48, s6);  vst1q_s16(psub +  56, s7);
    vst1q_s16(psub +  64, s8);  vst1q_s16(psub +  72, s9);
    vst1q_s16(psub +  80, s10); vst1q_s16(psub +  88, s11);
    vst1q_s16(psub +  96, s12); vst1q_s16(psub + 104, s13);
}

template <bool HasSat>
__attribute__((noinline))
static void prep224_neon_count_tails(
    const int16_t *raw_q3,
    const uint8_t *sat_mask28,
    int16_t t_tail,
    int16_t t_ext,
    uint32_t *tail_out,
    uint32_t *ext_out) noexcept {
    const int16x8_t  v_min16  = vdupq_n_s16(-32767);
    const int16x8_t  v_t_tail = vdupq_n_s16(t_tail);
    const int16x8_t  v_t_ext  = vdupq_n_s16(t_ext);
    const uint16x8_t bits_m8  = vreinterpretq_u16_s16(vld1q_s16(kNeonBitMask8));
    uint16x8_t tail_acc = vdupq_n_u16(0);
    uint16x8_t ext_acc  = vdupq_n_u16(0);

    for (int r = 0; r < 14; ++r) {
        int16x8_t vlo = vmaxq_s16(vld1q_s16(raw_q3 + r * 16), v_min16);
        int16x8_t vhi = vmaxq_s16(vld1q_s16(raw_q3 + r * 16 + 8), v_min16);
        if constexpr (HasSat) {
            const uint16_t sm = load_le16_q(sat_mask28 + 2 * r);
            if (__builtin_expect(sm != 0u, 0)) {
                const uint16x8_t sm_lo = vdupq_n_u16(static_cast<uint16_t>(sm & 0xFFu));
                const uint16x8_t sm_hi = vdupq_n_u16(static_cast<uint16_t>((sm >> 8u) & 0xFFu));
                vlo = vreinterpretq_s16_u16(vbicq_u16(vreinterpretq_u16_s16(vlo), vceqq_u16(vandq_u16(sm_lo, bits_m8), bits_m8)));
                vhi = vreinterpretq_s16_u16(vbicq_u16(vreinterpretq_u16_s16(vhi), vceqq_u16(vandq_u16(sm_hi, bits_m8), bits_m8)));
            }
        }
        const int16x8_t alo = vabsq_s16(vlo);
        const int16x8_t ahi = vabsq_s16(vhi);
        tail_acc = vsubq_u16(tail_acc, vaddq_u16(vcgtq_s16(alo, v_t_tail), vcgtq_s16(ahi, v_t_tail)));
        ext_acc  = vsubq_u16(ext_acc,  vaddq_u16(vcgtq_s16(alo, v_t_ext),  vcgtq_s16(ahi, v_t_ext)));
    }
    *tail_out = vaddlvq_u16(tail_acc);
    *ext_out  = vaddlvq_u16(ext_acc);
}

template <bool HasSat>
__attribute__((always_inline))
static inline int16x8_t prep224_neon_halo_half(
    int16x8_t v,
    bool row_has_sat,
    int16_t pos_floor,
    int16_t peak_min,
    int16_t diff_min,
    int16_t diff_max,
    int16_t flat_min) noexcept {
    const int16x8_t s1  = vrev32q_s16(v);
    const int16x8_t mn1 = vminq_s16(v, s1);
    const int16x8_t mx1 = vmaxq_s16(v, s1);
    const int16x8_t mn  = vminq_s16(mn1, vreinterpretq_s16_s32(vrev64q_s32(vreinterpretq_s32_s16(mn1))));
    const int16x8_t mx  = vmaxq_s16(mx1, vreinterpretq_s16_s32(vrev64q_s32(vreinterpretq_s32_s16(mx1))));
    const uint16x8_t pos = vcgtq_s16(mn, vdupq_n_s16(pos_floor));
    uint16x8_t sat_m = vdupq_n_u16(0);
    if constexpr (HasSat) {
        if (row_has_sat) {
            sat_m = vceqq_s16(mx, vdupq_n_s16(32767));
        }
    }
    const uint16x8_t halo = vbicq_u16(vandq_u16(pos, vcgeq_s16(mx, vdupq_n_s16(peak_min))), sat_m);
    const int16x8_t  df   = vqsubq_s16(mx, mn);
    const uint16x8_t stp  = vcgtq_s16(df, vdupq_n_s16(diff_max));
    const uint16x8_t ok   = vbicq_u16(vcgeq_s16(df, vdupq_n_s16(diff_min)), stp);
    const uint16x8_t act  = vandq_u16(halo, ok);
    const uint16x8_t clr  = vandq_u16(vbicq_u16(halo, ok), vorrq_u16(stp, vcgtq_s16(mn, vdupq_n_s16(flat_min))));
    const int16x8_t  ped  = vhaddq_s16(mx, mn);
    int16x8_t d = vsubq_s16(v, ped);
    d = vbslq_s16(vceqq_s16(d, vdupq_n_s16(0)), vdupq_n_s16(-1), d);
    v = vreinterpretq_s16_u16(vbicq_u16(vreinterpretq_u16_s16(vbslq_s16(act, d, v)), clr));
    if constexpr (HasSat) {
        if (row_has_sat) {
            v = vreinterpretq_s16_u16(vbicq_u16(vreinterpretq_u16_s16(v), vandq_u16(sat_m, vcgtq_s16(v, vdupq_n_s16(0)))));
        }
    }
    return v;
}

template <bool HasSat>
__attribute__((noinline))
static void prep224_neon_emit(
    const int16_t *raw_q3,
    const uint8_t *sat_mask28,
    int8_t *out_q4,
    bool has_glare,
    int shift,
    int16_t inv_scale_s16,
    const uint8_t *lut_ptr,
    int16_t pos_floor,
    int16_t peak_min,
    int16_t diff_min,
    int16_t diff_max,
    int16_t flat_min) noexcept {
    if (!has_glare) {
        const int16x8_t  v_min16     = vdupq_n_s16(-32767);
        const int16x8_t  v_zero      = vdupq_n_s16(0);
        const int16x8_t  v_neg_sh    = vdupq_n_s16(static_cast<int16_t>(-shift));
        const int16x8_t  v_255       = vdupq_n_s16(255);
        const int16x8_t  v_inv_scale = vdupq_n_s16(inv_scale_s16);
        const uint8x16_t v_63_8      = vdupq_n_u8(63);
        const uint8x16_t u_zero8     = vdupq_n_u8(0);
        const uint8x16x4_t lut64 = vld1q_u8_x4(lut_ptr);
        for (int r = 0; r < 14; ++r) {
            const int16x8_t  vlo   = vmaxq_s16(vld1q_s16(raw_q3 + r * 16), v_min16);
            const int16x8_t  vhi   = vmaxq_s16(vld1q_s16(raw_q3 + r * 16 + 8), v_min16);
            const uint8x16_t is_z8 = vcombine_u8(vmovn_u16(vceqq_s16(vlo, v_zero)), vmovn_u16(vceqq_s16(vhi, v_zero)));
            const int8x16_t  sgn8  = vcombine_s8(vmovn_s16(vshrq_n_s16(vlo, 15)), vmovn_s16(vshrq_n_s16(vhi, 15)));
            const int16x8_t  a8_lo = vminq_s16(vshlq_s16(vabsq_s16(vlo), v_neg_sh), v_255);
            const int16x8_t  a8_hi = vminq_s16(vshlq_s16(vabsq_s16(vhi), v_neg_sh), v_255);
            const int16x8_t  u_lo  = vqrdmulhq_s16(vshlq_n_s16(a8_lo, 5), v_inv_scale);
            const int16x8_t  u_hi  = vqrdmulhq_s16(vshlq_n_s16(a8_hi, 5), v_inv_scale);
            const uint8x16_t u8    = vminq_u8(vcombine_u8(vqmovun_s16(u_lo), vqmovun_s16(u_hi)), v_63_8);
            const uint8x16_t mag_q5    = vbicq_u8(vqtbl4q_u8(lut64, u8), is_z8);
            const int8x16_t  mag_q4    = vreinterpretq_s8_u8(vrhaddq_u8(mag_q5, u_zero8));
            const int8x16_t  signed_q4 = vsubq_s8(veorq_s8(mag_q4, sgn8), sgn8);
            vst1q_s8(out_q4 + r * 16, signed_q4);
        }
        return;
    }

    for (int r = 0; r < 14; ++r) {
        int16x8_t vlo = vmaxq_s16(vld1q_s16(raw_q3 + r * 16), vdupq_n_s16(-32767));
        int16x8_t vhi = vmaxq_s16(vld1q_s16(raw_q3 + r * 16 + 8), vdupq_n_s16(-32767));
        uint16_t sm = 0u;
        if constexpr (HasSat) {
            sm = load_le16_q(sat_mask28 + 2 * r);
            if (__builtin_expect(sm != 0u, 0)) {
                const uint16x8_t bits_m8 = vreinterpretq_u16_s16(vld1q_s16(kNeonBitMask8));
                vlo = vminq_s16(vlo, vdupq_n_s16(32766));
                vhi = vminq_s16(vhi, vdupq_n_s16(32766));
                const uint16x8_t sm_lo = vdupq_n_u16(static_cast<uint16_t>(sm & 0xFFu));
                const uint16x8_t sm_hi = vdupq_n_u16(static_cast<uint16_t>((sm >> 8u) & 0xFFu));
                vlo = vbslq_s16(vceqq_u16(vandq_u16(sm_lo, bits_m8), bits_m8), vdupq_n_s16(32767), vlo);
                vhi = vbslq_s16(vceqq_u16(vandq_u16(sm_hi, bits_m8), bits_m8), vdupq_n_s16(32767), vhi);
            }
        }

        int n_pos_cells = 0;
        {
            const int16x8_t lo_mn1 = vminq_s16(vlo, vrev32q_s16(vlo));
            const int16x8_t lo_mn  = vminq_s16(lo_mn1, vreinterpretq_s16_s32(vrev64q_s32(vreinterpretq_s32_s16(lo_mn1))));
            const uint16x8_t p_lo  = vcgtq_s16(lo_mn, vdupq_n_s16(pos_floor));
            n_pos_cells += int(vgetq_lane_u16(p_lo, 0) & 1u) + int(vgetq_lane_u16(p_lo, 4) & 1u);
        }
        {
            const int16x8_t hi_mn1 = vminq_s16(vhi, vrev32q_s16(vhi));
            const int16x8_t hi_mn  = vminq_s16(hi_mn1, vreinterpretq_s16_s32(vrev64q_s32(vreinterpretq_s32_s16(hi_mn1))));
            const uint16x8_t p_hi  = vcgtq_s16(hi_mn, vdupq_n_s16(pos_floor));
            n_pos_cells += int(vgetq_lane_u16(p_hi, 0) & 1u) + int(vgetq_lane_u16(p_hi, 4) & 1u);
        }

        if ((n_pos_cells >= 2) || (HasSat && sm != 0u)) {
            vlo = prep224_neon_halo_half<HasSat>(vlo, sm != 0u, pos_floor, peak_min, diff_min, diff_max, flat_min);
            vhi = prep224_neon_halo_half<HasSat>(vhi, sm != 0u, pos_floor, peak_min, diff_min, diff_max, flat_min);
        }

        const int16x8_t  v_zero   = vdupq_n_s16(0);
        const int16x8_t  v_neg_sh = vdupq_n_s16(static_cast<int16_t>(-shift));
        const int16x8_t  v_255    = vdupq_n_s16(255);
        const int16x8_t  v_inv    = vdupq_n_s16(inv_scale_s16);
        const uint8x16_t is_z8    = vcombine_u8(vmovn_u16(vceqq_s16(vlo, v_zero)), vmovn_u16(vceqq_s16(vhi, v_zero)));
        const int8x16_t  sgn8     = vcombine_s8(vmovn_s16(vshrq_n_s16(vlo, 15)), vmovn_s16(vshrq_n_s16(vhi, 15)));
        const int16x8_t  a8_lo    = vminq_s16(vshlq_s16(vabsq_s16(vlo), v_neg_sh), v_255);
        const int16x8_t  a8_hi    = vminq_s16(vshlq_s16(vabsq_s16(vhi), v_neg_sh), v_255);
        const int16x8_t  u_lo     = vqrdmulhq_s16(vshlq_n_s16(a8_lo, 5), v_inv);
        const int16x8_t  u_hi     = vqrdmulhq_s16(vshlq_n_s16(a8_hi, 5), v_inv);
        const uint8x16_t u8       = vminq_u8(vcombine_u8(vqmovun_s16(u_lo), vqmovun_s16(u_hi)), vdupq_n_u8(63));
        const uint8x16x4_t lut64 = vld1q_u8_x4(lut_ptr);
        const uint8x16_t mag_q5    = vbicq_u8(vqtbl4q_u8(lut64, u8), is_z8);
        const int8x16_t  mag_q4    = vreinterpretq_s8_u8(vrhaddq_u8(mag_q5, vdupq_n_u8(0)));
        const int8x16_t  signed_q4 = vsubq_s8(veorq_s8(mag_q4, sgn8), sgn8);
        vst1q_s8(out_q4 + r * 16, signed_q4);
    }
}
#endif

template <bool HasSat>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
BOBCAT_FEC_COMPACT_SORT static void prep224_q4_core(
    const int16_t *raw_q3,
    const uint8_t *sat_mask28,
    int8_t *out_q4) noexcept {

#if BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 3
    // 256-bit AVX2 / AVX-512VL path (0 %zmm registers -> 0 %zmm spills at -O2/-O3)
    const __m256i v_min16    = _mm256_set1_epi16(-32767);
    const __m256i v_cap64    = _mm256_set1_epi16(64);
    const __m256i v_zero256  = _mm256_setzero_si256();
    const __m128i v_zero128  = _mm_setzero_si128();
    const __m256i bits_m16   = _mm256_setr_epi16(
        1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, -32768);
    bool any_sat = false;

    __m128i sub[14];
    __m256i abs_vec[14];
    __m256i gate_acc = v_zero256;
    __m128i zero_acc = v_zero128;

    const __m128i diag_shuf = _mm_setr_epi8(0,1, 6,7, 8,9, 14,15, -1,-1,-1,-1,-1,-1,-1,-1);
    alignas(16) static constexpr int8_t kRotShuf[8][16] = {
        {0,1, 2,3, 4,5, 6,7, 8,9, 10,11, 12,13, 14,15},
        {2,3, 4,5, 6,7, 8,9, 10,11, 12,13, 14,15, 0,1},
        {4,5, 6,7, 8,9, 10,11, 12,13, 14,15, 0,1, 2,3},
        {6,7, 8,9, 10,11, 12,13, 14,15, 0,1, 2,3, 4,5},
        {8,9, 10,11, 12,13, 14,15, 0,1, 2,3, 4,5, 6,7},
        {10,11, 12,13, 14,15, 0,1, 2,3, 4,5, 6,7, 8,9},
        {12,13, 14,15, 0,1, 2,3, 4,5, 6,7, 8,9, 10,11},
        {14,15, 0,1, 2,3, 4,5, 6,7, 8,9, 10,11, 12,13}
    };

    for (int r = 0; r < 14; ++r) {
        __m256i v = _mm256_max_epi16(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(raw_q3 + r * 16)), v_min16);
        if constexpr (HasSat) {
            const uint16_t sm = load_le16_q(sat_mask28 + 2 * r);
            if (__builtin_expect(sm != 0u, 0)) {
                any_sat = true;
                const __m256i sm_v = _mm256_set1_epi16(static_cast<int16_t>(sm));
                const __m256i sat_m = _mm256_cmpeq_epi16(_mm256_and_si256(sm_v, bits_m16), bits_m16);
                v = _mm256_andnot_si256(sat_m, v);
            }
        }
        const __m256i a = _mm256_abs_epi16(v);
        abs_vec[r] = a;
        gate_acc = _mm256_add_epi16(gate_acc, _mm256_min_epi16(a, v_cap64));

        const __m128i alo = _mm256_castsi256_si128(a);
        const __m128i ahi = _mm256_extracti128_si256(a, 1);
        const __m128i d0 = _mm_unpacklo_epi64(_mm_shuffle_epi8(alo, diag_shuf), _mm_shuffle_epi8(ahi, diag_shuf));
        const __m128i d  = _mm_shuffle_epi8(d0, _mm_load_si128(reinterpret_cast<const __m128i *>(kRotShuf[(3 * r) & 7])));
        sub[r] = d;
        zero_acc = _mm_sub_epi16(zero_acc, _mm_cmpeq_epi16(d, v_zero128));
    }

    auto hsum_u16x8 = [](__m128i x) noexcept -> uint32_t {
        const __m128i s32 = _mm_madd_epi16(x, _mm_set1_epi16(1));
        const __m128i s64 = _mm_add_epi32(s32, _mm_shuffle_epi32(s32, _MM_SHUFFLE(1, 0, 3, 2)));
        return static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_add_epi32(s64, _mm_shuffle_epi32(s64, _MM_SHUFFLE(2, 3, 0, 1)))));
    };

    const uint32_t gate_sum = hsum_u16x8(_mm_add_epi16(_mm256_castsi256_si128(gate_acc), _mm256_extracti128_si256(gate_acc, 1)));
    if (gate_sum == 0u) {
        for (int r = 0; r < 14; ++r) _mm_storeu_si128(reinterpret_cast<__m128i *>(out_q4 + r * 16), v_zero128);
        return;
    }

    #define BOBCAT_AVX_CS(I, J) do { __m128i a_ = sub[I], b_ = sub[J]; sub[I] = _mm_min_epi16(a_, b_); sub[J] = _mm_max_epi16(a_, b_); } while (0)
    BOBCAT_BATCHER_SORT14(BOBCAT_AVX_CS);
    #undef BOBCAT_AVX_CS

    const int n_zero_112 = static_cast<int>(hsum_u16x8(zero_acc));
    int z_rows = (n_zero_112 + 4) >> 3;
    if (z_rows > 13) z_rows = 13;
    const int rem = 14 - z_rows;
    const int r_q1    = z_rows + (rem >> 2);
    const int r_q2_lo = z_rows + ((rem - 1) >> 1);
    const int r_q2_hi = z_rows + (rem >> 1);
    int r_q3_c = z_rows + ((rem * 11) >> 4);
    int r_q3_f = z_rows + (((rem * 3) - 1) >> 2);
    if (r_q3_c > 13) r_q3_c = 13;
    if (r_q3_f > 13) r_q3_f = 13;

    auto row_med8 = [&](int idx) noexcept -> int16_t {
        alignas(16) int16_t tmp[8];
        _mm_store_si128(reinterpret_cast<__m128i *>(tmp), sub[idx]);
        return median8_scalar(tmp);
    };

    const int16_t q1_16 = row_med8(r_q1);
    int16_t q2_lo = row_med8(r_q2_lo);
    if (q2_lo < 1) q2_lo = 1;
    const int16_t q2_hi = (r_q2_hi == r_q2_lo) ? q2_lo : row_med8(r_q2_hi);
    int16_t q2_16 = static_cast<int16_t>((static_cast<int32_t>(q2_lo) + q2_hi + 1) >> 1);
    if (q2_16 < 1) q2_16 = 1;
    int16_t q3_c = row_med8(r_q3_c);
    if (q3_c < q2_lo) q3_c = q2_lo;
    int16_t q3_f = row_med8(r_q3_f);
    if (q3_f < q2_16) q3_f = q2_16;
    const int32_t iqr_c = static_cast<int32_t>(q3_c) - q1_16;
    const int32_t iqr_f = static_cast<int32_t>(q3_f) - q1_16;
    const int32_t lo_spread = static_cast<int32_t>(q2_lo) - q1_16;

    const bool is_wide_low_snr  = (q2_16 <= 50) || (iqr_f * 16 >= static_cast<int32_t>(q2_16) * 15);
    const bool is_low_snr_glare = (q2_lo <= 38) || (lo_spread * 16 > static_cast<int32_t>(q2_lo) * 6);
    int32_t t_tail32;
    if (is_wide_low_snr) {
        const int32_t a = static_cast<int32_t>(q2_16) * 3 + (q2_16 >> 1);
        const int32_t b = static_cast<int32_t>(q3_f) + iqr_f * 2 + (iqr_f >> 1);
        t_tail32 = (a > b) ? a : b;
    } else {
        const int32_t a = static_cast<int32_t>(q2_lo) * 2 + ((static_cast<int32_t>(q2_lo) * 5) >> 4);
        const int32_t b = static_cast<int32_t>(q3_c) + iqr_c + ((iqr_c * 3) >> 2);
        t_tail32 = (a > b) ? a : b;
    }
    const int16_t t_tail = static_cast<int16_t>(t_tail32 > 32766 ? 32766 : t_tail32);
    const int32_t ef1 = static_cast<int32_t>(q2_16) * 4 + (q2_16 >> 1);
    const int32_t ef2 = static_cast<int32_t>(q3_c) + iqr_c * 4;
    const int32_t efm = (ef1 > ef2) ? ef1 : ef2;
    const int16_t t_ext = static_cast<int16_t>(efm > 32766 ? 32766 : efm);

    const __m256i v_t_tail = _mm256_set1_epi16(t_tail);
    const __m256i v_t_ext  = _mm256_set1_epi16(t_ext);
    __m256i tail_acc = v_zero256, ext_acc = v_zero256;
    for (int r = 0; r < 14; ++r) {
        tail_acc = _mm256_sub_epi16(tail_acc, _mm256_cmpgt_epi16(abs_vec[r], v_t_tail));
        ext_acc  = _mm256_sub_epi16(ext_acc,  _mm256_cmpgt_epi16(abs_vec[r], v_t_ext));
    }
    const uint32_t tail_cnt = hsum_u16x8(_mm_add_epi16(_mm256_castsi256_si128(tail_acc), _mm256_extracti128_si256(tail_acc, 1)));
    const uint32_t ext_cnt  = hsum_u16x8(_mm_add_epi16(_mm256_castsi256_si128(ext_acc),  _mm256_extracti128_si256(ext_acc, 1)));
    const bool has_glare = (tail_cnt >= 9u) || (ext_cnt >= 4u) || (HasSat && any_sat);

    int16_t active_q2_16 = has_glare ? q2_lo : q2_16;
    if (has_glare && !is_low_snr_glare && q1_16 > 8) {
        const int32_t q1_cap = static_cast<int32_t>(q1_16) + (q1_16 >> 1) + (q1_16 >> 2);
        if (active_q2_16 > q1_cap) active_q2_16 = static_cast<int16_t>(q1_cap);
    }
    if (active_q2_16 < 1) active_q2_16 = 1;

    const int shift = compute_scale_shift(active_q2_16);
    int16_t q2_8 = static_cast<int16_t>(active_q2_16 >> shift);
    if (q2_8 < 1) q2_8 = 1;
    if (q2_8 > 127) q2_8 = 127;

    // Bound constant lifetimes to one row. This keeps the sorting network
    // and the saturation/halo computation in separate register sets.
    auto emit = [](int r, const int16_t *raw_q3, const uint8_t *sat_mask28, int8_t *out_q4,
                   int16_t active_q2_16, int shift, int16_t q2_8, bool has_glare,
                   bool is_low_snr_glare) __attribute__((noinline)) {
        const __m256i v_min16 = _mm256_set1_epi16(-32767);
        const __m256i v_max16 = _mm256_set1_epi16(32767);
        const __m256i v_max32766 = _mm256_set1_epi16(32766);
        const __m256i v_zero256 = _mm256_setzero_si256();
        const __m128i v_zero128 = _mm_setzero_si128();
        const __m256i bits_m16 =
            _mm256_setr_epi16(1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, -32768);
        const __m256i v_inv_scale = _mm256_set1_epi16(kRecipQ15[q2_8]);
        const uint8_t *lut_ptr = !has_glare ? kLutLinear : kLutBayesGlare[is_low_snr_glare ? 1 : 0];
        const __m128i lut0 = _mm_load_si128(reinterpret_cast<const __m128i *>(lut_ptr + 0));
        const __m128i lut1 = _mm_load_si128(reinterpret_cast<const __m128i *>(lut_ptr + 16));
        const __m128i lut2 = _mm_load_si128(reinterpret_cast<const __m128i *>(lut_ptr + 32));
        const __m128i lut3 = _mm_load_si128(reinterpret_cast<const __m128i *>(lut_ptr + 48));

        const __m256i v_255 = _mm256_set1_epi16(255);
        const __m256i v_neg1 = _mm256_set1_epi16(-1);
        const __m128i v_63_8 = _mm_set1_epi8(63);
        const __m128i v_15_8 = _mm_set1_epi8(15);
        const __m128i v_16_8 = _mm_set1_epi8(16);
        const __m128i v_32_8 = _mm_set1_epi8(32);
        const __m128i v_48_8 = _mm_set1_epi8(48);
        const __m128i v_hi80 = _mm_set1_epi8(-128);

        const int16_t pos_floor = static_cast<int16_t>(active_q2_16 >> 2);
        const int32_t fl32 = static_cast<int32_t>(active_q2_16) + (active_q2_16 >> 2);
        const int16_t flat_min = static_cast<int16_t>(fl32 > 32766 ? 32766 : fl32);
        const int32_t pk32 = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 3);
        const int16_t peak_min = static_cast<int16_t>(pk32 > 32766 ? 32766 : pk32);
        const int16_t diff_min = static_cast<int16_t>(active_q2_16 - (active_q2_16 >> 2));
        const int32_t df32 = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 1);
        const int16_t diff_max = static_cast<int16_t>(df32 > 32766 ? 32766 : df32);

        const __m256i v_pos_floor = _mm256_set1_epi16(pos_floor);
        const __m256i v_peak_min1 = _mm256_set1_epi16(static_cast<int16_t>(peak_min - 1));
        const __m256i v_diff_min1 = _mm256_set1_epi16(static_cast<int16_t>(diff_min - 1));
        const __m256i v_diff_max = _mm256_set1_epi16(diff_max);
        const __m256i v_flat_min = _mm256_set1_epi16(flat_min);
        const __m128i shift_cnt = _mm_cvtsi32_si128(shift);

        const __m256i shuf_s1 = _mm256_setr_epi8(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13, 2, 3,
                                                 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13);
        const __m256i shuf_s2 = _mm256_setr_epi8(4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11, 4, 5,
                                                 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11);

        auto swizzle16 = [&](const __m128i &tbl, const __m128i &idx) noexcept -> __m128i {
            const __m128i oob = _mm_or_si128(_mm_cmpgt_epi8(v_zero128, idx), _mm_cmpgt_epi8(idx, v_15_8));
            return _mm_shuffle_epi8(tbl, _mm_or_si128(idx, _mm_and_si128(oob, v_hi80)));
        };

        {
            __m256i v = _mm256_max_epi16(
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(raw_q3 + r * 16)), v_min16);
            uint16_t sm = 0u;
            if constexpr (HasSat) {
                sm = load_le16_q(sat_mask28 + 2 * r);
                if (__builtin_expect(sm != 0u, 0)) {
                    v = _mm256_min_epi16(v, v_max32766);
                    const __m256i sm_v = _mm256_set1_epi16(static_cast<int16_t>(sm));
                    const __m256i sat_m = _mm256_cmpeq_epi16(_mm256_and_si256(sm_v, bits_m16), bits_m16);
                    v = _mm256_blendv_epi8(v, v_max16, sat_m);
                }
            }

            if (__builtin_expect(has_glare, 0)) {
                const __m256i v_s1 = _mm256_shuffle_epi8(v, shuf_s1);
                const __m256i mn1 = _mm256_min_epi16(v, v_s1);
                const __m256i mx1 = _mm256_max_epi16(v, v_s1);
                const __m256i mn = _mm256_min_epi16(mn1, _mm256_shuffle_epi8(mn1, shuf_s2));
                const __m256i mx = _mm256_max_epi16(mx1, _mm256_shuffle_epi8(mx1, shuf_s2));

                const __m256i pos = _mm256_cmpgt_epi16(mn, v_pos_floor);
                const __m128i pos8 =
                    _mm_packs_epi16(_mm256_castsi256_si128(pos), _mm256_extracti128_si256(pos, 1));
                const uint32_t cbits = static_cast<uint32_t>(_mm_movemask_epi8(pos8)) & 0x1111u;
                const bool macro_halo = ((cbits & (cbits - 1u)) != 0u) || (HasSat && sm != 0u);
                if (macro_halo) {
                    __m256i sat_cell = v_zero256;
                    if constexpr (HasSat) {
                        if (sm != 0u)
                            sat_cell = _mm256_cmpeq_epi16(mx, v_max16);
                    }
                    const __m256i halo = _mm256_andnot_si256(
                        sat_cell, _mm256_and_si256(pos, _mm256_cmpgt_epi16(mx, v_peak_min1)));
                    const __m256i df = _mm256_subs_epi16(mx, mn);
                    const __m256i steep = _mm256_cmpgt_epi16(df, v_diff_max);
                    const __m256i ok_df = _mm256_andnot_si256(steep, _mm256_cmpgt_epi16(df, v_diff_min1));
                    const __m256i act = _mm256_and_si256(halo, ok_df);
                    const __m256i clr =
                        _mm256_and_si256(_mm256_andnot_si256(ok_df, halo),
                                         _mm256_or_si256(steep, _mm256_cmpgt_epi16(mn, v_flat_min)));
                    const __m256i ped = _mm256_add_epi16(_mm256_and_si256(mx, mn),
                                                         _mm256_srai_epi16(_mm256_xor_si256(mx, mn), 1));
                    __m256i d = _mm256_sub_epi16(v, ped);
                    d = _mm256_blendv_epi8(d, v_neg1, _mm256_cmpeq_epi16(d, v_zero256));
                    v = _mm256_andnot_si256(clr, _mm256_blendv_epi8(v, d, act));
                    if constexpr (HasSat) {
                        if (sm != 0u) {
                            v = _mm256_andnot_si256(
                                _mm256_and_si256(sat_cell, _mm256_cmpgt_epi16(v, v_zero256)), v);
                        }
                    }
                }
            }

            const __m256i is_z16 = _mm256_cmpeq_epi16(v, v_zero256);
            const __m128i is_z8 =
                _mm_packs_epi16(_mm256_castsi256_si128(is_z16), _mm256_extracti128_si256(is_z16, 1));
            const __m256i sgn16 = _mm256_srai_epi16(v, 15);
            const __m128i sgn8 =
                _mm_packs_epi16(_mm256_castsi256_si128(sgn16), _mm256_extracti128_si256(sgn16, 1));

            const __m256i a8 = _mm256_min_epi16(_mm256_srl_epi16(_mm256_abs_epi16(v), shift_cnt), v_255);
            const __m256i u16 = _mm256_mulhrs_epi16(_mm256_slli_epi16(a8, 5), v_inv_scale);
            const __m128i u8 = _mm_min_epu8(
                _mm_packus_epi16(_mm256_castsi256_si128(u16), _mm256_extracti128_si256(u16, 1)), v_63_8);

            const __m128i y0 = swizzle16(lut0, u8);
            const __m128i y1 = swizzle16(lut1, _mm_sub_epi8(u8, v_16_8));
            const __m128i y2 = swizzle16(lut2, _mm_sub_epi8(u8, v_32_8));
            const __m128i y3 = swizzle16(lut3, _mm_sub_epi8(u8, v_48_8));

            const __m128i mag_q5 =
                _mm_andnot_si128(is_z8, _mm_or_si128(_mm_or_si128(y0, y1), _mm_or_si128(y2, y3)));
            const __m128i mag_q4 = _mm_avg_epu8(mag_q5, v_zero128);
            const __m128i signed_q4 = _mm_sub_epi8(_mm_xor_si128(mag_q4, sgn8), sgn8);
            _mm_storeu_si128(reinterpret_cast<__m128i *>(out_q4 + r * 16), signed_q4);
        }
    };
    for (int r = 0; r < 14; r++)
        emit(r, raw_q3, sat_mask28, out_q4, active_q2_16, shift, q2_8, has_glare, is_low_snr_glare);

#elif BOBCAT_FEC_TU_ISA == 1
    // 128-bit SSSE3 path (pure SSE2 + SSSE3, 0 SSE4.1!)
    const __m128i v_min16    = _mm_set1_epi16(-32767);
    const __m128i v_cap64    = _mm_set1_epi16(64);
    const __m128i v_zero     = _mm_setzero_si128();
    const __m128i bits_m8    = _mm_setr_epi16(1, 2, 4, 8, 16, 32, 64, 128);
    bool any_sat = false;

    __m128i sub[14];
    __m128i alo_arr[14], ahi_arr[14];
    __m128i gate_acc = v_zero;
    __m128i zero_acc = v_zero;

    const __m128i diag_shuf = _mm_setr_epi8(0,1, 6,7, 8,9, 14,15, -1,-1,-1,-1,-1,-1,-1,-1);
    alignas(16) static constexpr int8_t kRotShuf[8][16] = {
        {0,1, 2,3, 4,5, 6,7, 8,9, 10,11, 12,13, 14,15},
        {2,3, 4,5, 6,7, 8,9, 10,11, 12,13, 14,15, 0,1},
        {4,5, 6,7, 8,9, 10,11, 12,13, 14,15, 0,1, 2,3},
        {6,7, 8,9, 10,11, 12,13, 14,15, 0,1, 2,3, 4,5},
        {8,9, 10,11, 12,13, 14,15, 0,1, 2,3, 4,5, 6,7},
        {10,11, 12,13, 14,15, 0,1, 2,3, 4,5, 6,7, 8,9},
        {12,13, 14,15, 0,1, 2,3, 4,5, 6,7, 8,9, 10,11},
        {14,15, 0,1, 2,3, 4,5, 6,7, 8,9, 10,11, 12,13}
    };

    for (int r = 0; r < 14; ++r) {
        __m128i vlo = _mm_max_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(raw_q3 + r * 16)), v_min16);
        __m128i vhi = _mm_max_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(raw_q3 + r * 16 + 8)), v_min16);
        if constexpr (HasSat) {
            const uint16_t sm = load_le16_q(sat_mask28 + 2 * r);
            if (__builtin_expect(sm != 0u, 0)) {
                any_sat = true;
                const __m128i sm_lo = _mm_set1_epi16(static_cast<int16_t>(sm & 0xFFu));
                const __m128i sm_hi = _mm_set1_epi16(static_cast<int16_t>((sm >> 8u) & 0xFFu));
                vlo = _mm_andnot_si128(_mm_cmpeq_epi16(_mm_and_si128(sm_lo, bits_m8), bits_m8), vlo);
                vhi = _mm_andnot_si128(_mm_cmpeq_epi16(_mm_and_si128(sm_hi, bits_m8), bits_m8), vhi);
            }
        }
        const __m128i alo = _mm_abs_epi16(vlo);
        const __m128i ahi = _mm_abs_epi16(vhi);
        alo_arr[r] = alo;
        ahi_arr[r] = ahi;
        gate_acc = _mm_add_epi16(gate_acc, _mm_add_epi16(_mm_min_epi16(alo, v_cap64), _mm_min_epi16(ahi, v_cap64)));

        const __m128i d0 = _mm_unpacklo_epi64(_mm_shuffle_epi8(alo, diag_shuf), _mm_shuffle_epi8(ahi, diag_shuf));
        const __m128i d  = _mm_shuffle_epi8(d0, _mm_load_si128(reinterpret_cast<const __m128i *>(kRotShuf[(3 * r) & 7])));
        sub[r] = d;
        zero_acc = _mm_sub_epi16(zero_acc, _mm_cmpeq_epi16(d, v_zero));
    }

    auto hsum_u16x8 = [](__m128i x) noexcept -> uint32_t {
        const __m128i s32 = _mm_madd_epi16(x, _mm_set1_epi16(1));
        const __m128i s64 = _mm_add_epi32(s32, _mm_shuffle_epi32(s32, _MM_SHUFFLE(1, 0, 3, 2)));
        return static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_add_epi32(s64, _mm_shuffle_epi32(s64, _MM_SHUFFLE(2, 3, 0, 1)))));
    };

    if (hsum_u16x8(gate_acc) == 0u) {
        for (int r = 0; r < 14; ++r) _mm_storeu_si128(reinterpret_cast<__m128i *>(out_q4 + r * 16), v_zero);
        return;
    }

    #define BOBCAT_SSSE3_CS(I, J) do { __m128i a_ = sub[I], b_ = sub[J]; sub[I] = _mm_min_epi16(a_, b_); sub[J] = _mm_max_epi16(a_, b_); } while (0)
    BOBCAT_BATCHER_SORT14(BOBCAT_SSSE3_CS);
    #undef BOBCAT_SSSE3_CS

    const int n_zero_112 = static_cast<int>(hsum_u16x8(zero_acc));
    int z_rows = (n_zero_112 + 4) >> 3;
    if (z_rows > 13) z_rows = 13;
    const int rem = 14 - z_rows;
    const int r_q1    = z_rows + (rem >> 2);
    const int r_q2_lo = z_rows + ((rem - 1) >> 1);
    const int r_q2_hi = z_rows + (rem >> 1);
    int r_q3_c = z_rows + ((rem * 11) >> 4);
    int r_q3_f = z_rows + (((rem * 3) - 1) >> 2);
    if (r_q3_c > 13) r_q3_c = 13;
    if (r_q3_f > 13) r_q3_f = 13;

    auto row_med8 = [&](int idx) noexcept -> int16_t {
        alignas(16) int16_t tmp[8];
        _mm_store_si128(reinterpret_cast<__m128i *>(tmp), sub[idx]);
        return median8_scalar(tmp);
    };

    const int16_t q1_16 = row_med8(r_q1);
    int16_t q2_lo = row_med8(r_q2_lo);
    if (q2_lo < 1) q2_lo = 1;
    const int16_t q2_hi = (r_q2_hi == r_q2_lo) ? q2_lo : row_med8(r_q2_hi);
    int16_t q2_16 = static_cast<int16_t>((static_cast<int32_t>(q2_lo) + q2_hi + 1) >> 1);
    if (q2_16 < 1) q2_16 = 1;
    int16_t q3_c = row_med8(r_q3_c);
    if (q3_c < q2_lo) q3_c = q2_lo;
    int16_t q3_f = row_med8(r_q3_f);
    if (q3_f < q2_16) q3_f = q2_16;
    const int32_t iqr_c = static_cast<int32_t>(q3_c) - q1_16;
    const int32_t iqr_f = static_cast<int32_t>(q3_f) - q1_16;
    const int32_t lo_spread = static_cast<int32_t>(q2_lo) - q1_16;

    const bool is_wide_low_snr  = (q2_16 <= 50) || (iqr_f * 16 >= static_cast<int32_t>(q2_16) * 15);
    const bool is_low_snr_glare = (q2_lo <= 38) || (lo_spread * 16 > static_cast<int32_t>(q2_lo) * 6);
    int32_t t_tail32;
    if (is_wide_low_snr) {
        const int32_t a = static_cast<int32_t>(q2_16) * 3 + (q2_16 >> 1);
        const int32_t b = static_cast<int32_t>(q3_f) + iqr_f * 2 + (iqr_f >> 1);
        t_tail32 = (a > b) ? a : b;
    } else {
        const int32_t a = static_cast<int32_t>(q2_lo) * 2 + ((static_cast<int32_t>(q2_lo) * 5) >> 4);
        const int32_t b = static_cast<int32_t>(q3_c) + iqr_c + ((iqr_c * 3) >> 2);
        t_tail32 = (a > b) ? a : b;
    }
    const int16_t t_tail = static_cast<int16_t>(t_tail32 > 32766 ? 32766 : t_tail32);
    const int32_t ef1 = static_cast<int32_t>(q2_16) * 4 + (q2_16 >> 1);
    const int32_t ef2 = static_cast<int32_t>(q3_c) + iqr_c * 4;
    const int32_t efm = (ef1 > ef2) ? ef1 : ef2;
    const int16_t t_ext = static_cast<int16_t>(efm > 32766 ? 32766 : efm);

    const __m128i v_t_tail = _mm_set1_epi16(t_tail);
    const __m128i v_t_ext  = _mm_set1_epi16(t_ext);
    __m128i tail_acc = v_zero, ext_acc = v_zero;
    for (int r = 0; r < 14; ++r) {
        tail_acc = _mm_sub_epi16(tail_acc, _mm_add_epi16(_mm_cmpgt_epi16(alo_arr[r], v_t_tail), _mm_cmpgt_epi16(ahi_arr[r], v_t_tail)));
        ext_acc  = _mm_sub_epi16(ext_acc,  _mm_add_epi16(_mm_cmpgt_epi16(alo_arr[r], v_t_ext),  _mm_cmpgt_epi16(ahi_arr[r], v_t_ext)));
    }
    const bool has_glare = (hsum_u16x8(tail_acc) >= 9u) || (hsum_u16x8(ext_acc) >= 4u) || (HasSat && any_sat);

    int16_t active_q2_16 = has_glare ? q2_lo : q2_16;
    if (has_glare && !is_low_snr_glare && q1_16 > 8) {
        const int32_t q1_cap = static_cast<int32_t>(q1_16) + (q1_16 >> 1) + (q1_16 >> 2);
        if (active_q2_16 > q1_cap) active_q2_16 = static_cast<int16_t>(q1_cap);
    }
    if (active_q2_16 < 1) active_q2_16 = 1;

    const int shift = compute_scale_shift(active_q2_16);
    int16_t q2_8 = static_cast<int16_t>(active_q2_16 >> shift);
    if (q2_8 < 1) q2_8 = 1;
    if (q2_8 > 127) q2_8 = 127;

    // Bound constant lifetimes to one row. This keeps the sorting network
    // and the saturation/halo computation in separate register sets.
    auto emit = [](const int16_t *raw_q3, int8_t *out_q4, uint8_t sm, bool saturated, bool macro_halo,
                   int16_t active_q2_16, int shift, int16_t q2_8, bool has_glare,
                   bool is_low_snr_glare) __attribute__((noinline)) {
        const __m128i v_min16 = _mm_set1_epi16(-32767);
        const __m128i v_max16 = _mm_set1_epi16(32767);
        const __m128i v_max32766 = _mm_set1_epi16(32766);
        const __m128i v_zero = _mm_setzero_si128();
        const __m128i bits_m8 = _mm_setr_epi16(1, 2, 4, 8, 16, 32, 64, 128);
        const __m128i v_inv_scale = _mm_set1_epi16(kRecipQ15[q2_8]);
        const uint8_t *lut_ptr = !has_glare ? kLutLinear : kLutBayesGlare[is_low_snr_glare ? 1 : 0];
        const __m128i lut0 = _mm_load_si128(reinterpret_cast<const __m128i *>(lut_ptr + 0));
        const __m128i lut1 = _mm_load_si128(reinterpret_cast<const __m128i *>(lut_ptr + 16));
        const __m128i lut2 = _mm_load_si128(reinterpret_cast<const __m128i *>(lut_ptr + 32));
        const __m128i lut3 = _mm_load_si128(reinterpret_cast<const __m128i *>(lut_ptr + 48));

        const __m128i v_255 = _mm_set1_epi16(255);
        const __m128i v_neg1 = _mm_set1_epi16(-1);
        const __m128i v_63_8 = _mm_set1_epi8(63);
        const __m128i v_15_8 = _mm_set1_epi8(15);
        const __m128i v_16_8 = _mm_set1_epi8(16);
        const __m128i v_32_8 = _mm_set1_epi8(32);
        const __m128i v_48_8 = _mm_set1_epi8(48);
        const __m128i v_hi80 = _mm_set1_epi8(-128);

        const int16_t pos_floor = static_cast<int16_t>(active_q2_16 >> 2);
        const int32_t fl32 = static_cast<int32_t>(active_q2_16) + (active_q2_16 >> 2);
        const int16_t flat_min = static_cast<int16_t>(fl32 > 32766 ? 32766 : fl32);
        const int32_t pk32 = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 3);
        const int16_t peak_min = static_cast<int16_t>(pk32 > 32766 ? 32766 : pk32);
        const int16_t diff_min = static_cast<int16_t>(active_q2_16 - (active_q2_16 >> 2));
        const int32_t df32 = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 1);
        const int16_t diff_max = static_cast<int16_t>(df32 > 32766 ? 32766 : df32);

        const __m128i v_pos_floor = _mm_set1_epi16(pos_floor);
        const __m128i v_peak_min1 = _mm_set1_epi16(static_cast<int16_t>(peak_min - 1));
        const __m128i v_diff_min1 = _mm_set1_epi16(static_cast<int16_t>(diff_min - 1));
        const __m128i v_diff_max = _mm_set1_epi16(diff_max);
        const __m128i v_flat_min = _mm_set1_epi16(flat_min);
        const __m128i shift_cnt = _mm_cvtsi32_si128(shift);

        const __m128i shuf_s1 = _mm_setr_epi8(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13);
        const __m128i shuf_s2 = _mm_setr_epi8(4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11);

        auto blend128 = [](const __m128i &f_val, const __m128i &t_val,
                           const __m128i &mask) noexcept -> __m128i {
            return _mm_or_si128(_mm_and_si128(mask, t_val), _mm_andnot_si128(mask, f_val));
        };
        auto swizzle16 = [&](const __m128i &tbl, const __m128i &idx) noexcept -> __m128i {
            const __m128i oob = _mm_or_si128(_mm_cmpgt_epi8(v_zero, idx), _mm_cmpgt_epi8(idx, v_15_8));
            return _mm_shuffle_epi8(tbl, _mm_or_si128(idx, _mm_and_si128(oob, v_hi80)));
        };

        {
            __m128i vlo = _mm_max_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(raw_q3)), v_min16);
            if constexpr (HasSat) {
                if (__builtin_expect(saturated, 0)) {
                    vlo = _mm_min_epi16(vlo, v_max32766);
                    const __m128i sm_lo = _mm_set1_epi16(static_cast<int16_t>(sm & 0xFFu));
                    vlo = blend128(vlo, v_max16, _mm_cmpeq_epi16(_mm_and_si128(sm_lo, bits_m8), bits_m8));
                }
            }

            if (__builtin_expect(macro_halo, 0)) {
                const __m128i lo_s1 = _mm_shuffle_epi8(vlo, shuf_s1);
                const __m128i lo_mn1 = _mm_min_epi16(vlo, lo_s1), lo_mx1 = _mm_max_epi16(vlo, lo_s1);
                const __m128i lo_mn = _mm_min_epi16(lo_mn1, _mm_shuffle_epi8(lo_mn1, shuf_s2));
                const __m128i lo_mx = _mm_max_epi16(lo_mx1, _mm_shuffle_epi8(lo_mx1, shuf_s2));

                const __m128i pos_lo = _mm_cmpgt_epi16(lo_mn, v_pos_floor);
                __m128i sat_lo = v_zero;
                if constexpr (HasSat) {
                    if (saturated) {
                        sat_lo = _mm_cmpeq_epi16(lo_mx, v_max16);
                    }
                }
                const __m128i halo_lo =
                    _mm_andnot_si128(sat_lo, _mm_and_si128(pos_lo, _mm_cmpgt_epi16(lo_mx, v_peak_min1)));
                const __m128i df_lo = _mm_subs_epi16(lo_mx, lo_mn);
                const __m128i stp_lo = _mm_cmpgt_epi16(df_lo, v_diff_max);
                const __m128i ok_lo = _mm_andnot_si128(stp_lo, _mm_cmpgt_epi16(df_lo, v_diff_min1));
                const __m128i act_lo = _mm_and_si128(halo_lo, ok_lo);
                const __m128i clr_lo =
                    _mm_and_si128(_mm_andnot_si128(ok_lo, halo_lo),
                                  _mm_or_si128(stp_lo, _mm_cmpgt_epi16(lo_mn, v_flat_min)));
                const __m128i ped_lo = _mm_add_epi16(_mm_and_si128(lo_mx, lo_mn),
                                                     _mm_srai_epi16(_mm_xor_si128(lo_mx, lo_mn), 1));
                __m128i d_lo = _mm_sub_epi16(vlo, ped_lo);
                d_lo = blend128(d_lo, v_neg1, _mm_cmpeq_epi16(d_lo, v_zero));
                vlo = _mm_andnot_si128(clr_lo, blend128(vlo, d_lo, act_lo));
                if constexpr (HasSat) {
                    if (saturated) {
                        vlo = _mm_andnot_si128(_mm_and_si128(sat_lo, _mm_cmpgt_epi16(vlo, v_zero)), vlo);
                    }
                }
            }

            const __m128i is_z8 = _mm_packs_epi16(_mm_cmpeq_epi16(vlo, v_zero), _mm_cmpeq_epi16(vlo, v_zero));
            const __m128i sgn8 = _mm_packs_epi16(_mm_srai_epi16(vlo, 15), _mm_srai_epi16(vlo, 15));
            const __m128i a8_lo = _mm_min_epi16(_mm_srl_epi16(_mm_abs_epi16(vlo), shift_cnt), v_255);
            const __m128i u_lo = _mm_mulhrs_epi16(_mm_slli_epi16(a8_lo, 5), v_inv_scale);
            const __m128i u8 = _mm_min_epu8(_mm_packus_epi16(u_lo, u_lo), v_63_8);

            const __m128i y0 = swizzle16(lut0, u8);
            const __m128i y1 = swizzle16(lut1, _mm_sub_epi8(u8, v_16_8));
            const __m128i y2 = swizzle16(lut2, _mm_sub_epi8(u8, v_32_8));
            const __m128i y3 = swizzle16(lut3, _mm_sub_epi8(u8, v_48_8));

            const __m128i mag_q5 =
                _mm_andnot_si128(is_z8, _mm_or_si128(_mm_or_si128(y0, y1), _mm_or_si128(y2, y3)));
            const __m128i mag_q4 = _mm_avg_epu8(mag_q5, v_zero);
            const __m128i signed_q4 = _mm_sub_epi8(_mm_xor_si128(mag_q4, sgn8), sgn8);
            _mm_storel_epi64(reinterpret_cast<__m128i *>(out_q4), signed_q4);
        }
    };
    auto two_quads = [](const int16_t *row, int16_t active_q2_16) __attribute__((noinline)) {
        // A quad qualifies only if all four of its samples exceed the floor.
        const __m128i floor = _mm_set1_epi16(active_q2_16 >> 2);
        const auto lo = _mm_cmpgt_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(row)), floor);
        const auto hi = _mm_cmpgt_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(row + 8)), floor);
        const unsigned positive = _mm_movemask_epi8(_mm_packs_epi16(lo, hi));
        const unsigned quads = positive & (positive >> 1) & (positive >> 2) & (positive >> 3) & 0x1111u;
        return (quads & (quads - 1u)) != 0;
    };
    for (int r = 0; r < 14; ++r) {
        const int16_t *row = raw_q3 + 16 * r;
        const uint16_t sm = HasSat ? load_le16_q(sat_mask28 + 2 * r) : 0;
        const bool halo = has_glare && (sm != 0 || two_quads(row, active_q2_16));
        for (int offset = 0; offset < 16; offset += 8)
            emit(row + offset, out_q4 + 16 * r + offset, static_cast<uint8_t>(sm >> offset), sm != 0, halo,
                 active_q2_16, shift, q2_8, has_glare, is_low_snr_glare);
    }

#elif BOBCAT_FEC_TU_ISA == 4
    // ARMv8.0-A NEON path (+simd+nocrypto): leaf-only noinline SIMD stages with zero function calls
    // inside NEON frames and <= 15 live Q-registers per stage -> 0 [sp] Q-spills on GCC & Clang O2/O3!
    alignas(16) int16_t sorted_mem[14 * 8];
    int16_t *psub = sorted_mem;
    __asm__("" : "+r"(psub));
    bool any_sat = false;
    int n_zero_112 = 0;
    const uint32_t gate_sum = prep224_neon_extract<HasSat>(raw_q3, sat_mask28, psub, &any_sat, &n_zero_112);
    if (gate_sum == 0u) {
        zero_bytes_novec(out_q4, 224u);
        return;
    }
    prep224_neon_sort14(psub);

    int z_rows = (n_zero_112 + 4) >> 3;
    if (z_rows > 13) z_rows = 13;
    const int rem = 14 - z_rows;
    const int r_q1    = z_rows + (rem >> 2);
    const int r_q2_lo = z_rows + ((rem - 1) >> 1);
    const int r_q2_hi = z_rows + (rem >> 1);
    int r_q3_c = z_rows + ((rem * 11) >> 4);
    int r_q3_f = z_rows + (((rem * 3) - 1) >> 2);
    if (r_q3_c > 13) r_q3_c = 13;
    if (r_q3_f > 13) r_q3_f = 13;

    const int16_t q1_16 = median8_scalar(psub + r_q1 * 8);
    int16_t q2_lo = median8_scalar(psub + r_q2_lo * 8);
    if (q2_lo < 1) q2_lo = 1;
    const int16_t q2_hi = (r_q2_hi == r_q2_lo) ? q2_lo : median8_scalar(psub + r_q2_hi * 8);
    int16_t q2_16 = static_cast<int16_t>((static_cast<int32_t>(q2_lo) + q2_hi + 1) >> 1);
    if (q2_16 < 1) q2_16 = 1;
    int16_t q3_c = median8_scalar(psub + r_q3_c * 8);
    if (q3_c < q2_lo) q3_c = q2_lo;
    int16_t q3_f = median8_scalar(psub + r_q3_f * 8);
    if (q3_f < q2_16) q3_f = q2_16;
    const int32_t iqr_c = static_cast<int32_t>(q3_c) - q1_16;
    const int32_t iqr_f = static_cast<int32_t>(q3_f) - q1_16;
    const int32_t lo_spread = static_cast<int32_t>(q2_lo) - q1_16;

    const bool is_wide_low_snr  = (q2_16 <= 50) || (iqr_f * 16 >= static_cast<int32_t>(q2_16) * 15);
    const bool is_low_snr_glare = (q2_lo <= 38) || (lo_spread * 16 > static_cast<int32_t>(q2_lo) * 6);
    int32_t t_tail32;
    if (is_wide_low_snr) {
        const int32_t a = static_cast<int32_t>(q2_16) * 3 + (q2_16 >> 1);
        const int32_t b = static_cast<int32_t>(q3_f) + iqr_f * 2 + (iqr_f >> 1);
        t_tail32 = (a > b) ? a : b;
    } else {
        const int32_t a = static_cast<int32_t>(q2_lo) * 2 + ((static_cast<int32_t>(q2_lo) * 5) >> 4);
        const int32_t b = static_cast<int32_t>(q3_c) + iqr_c + ((iqr_c * 3) >> 2);
        t_tail32 = (a > b) ? a : b;
    }
    const int16_t t_tail = static_cast<int16_t>(t_tail32 > 32766 ? 32766 : t_tail32);
    const int32_t ef1 = static_cast<int32_t>(q2_16) * 4 + (q2_16 >> 1);
    const int32_t ef2 = static_cast<int32_t>(q3_c) + iqr_c * 4;
    const int32_t efm = (ef1 > ef2) ? ef1 : ef2;
    const int16_t t_ext = static_cast<int16_t>(efm > 32766 ? 32766 : efm);

    uint32_t tail_cnt = 0u, ext_cnt = 0u;
    prep224_neon_count_tails<HasSat>(raw_q3, sat_mask28, t_tail, t_ext, &tail_cnt, &ext_cnt);
    const bool has_glare = (tail_cnt >= 9u) || (ext_cnt >= 4u) || (HasSat && any_sat);

    int16_t active_q2_16 = has_glare ? q2_lo : q2_16;
    if (has_glare && !is_low_snr_glare && q1_16 > 8) {
        const int32_t q1_cap = static_cast<int32_t>(q1_16) + (q1_16 >> 1) + (q1_16 >> 2);
        if (active_q2_16 > q1_cap) active_q2_16 = static_cast<int16_t>(q1_cap);
    }
    if (active_q2_16 < 1) active_q2_16 = 1;

    const int shift = compute_scale_shift(active_q2_16);
    int16_t q2_8 = static_cast<int16_t>(active_q2_16 >> shift);
    if (q2_8 < 1) q2_8 = 1;
    if (q2_8 > 127) q2_8 = 127;

    const uint8_t *lut_ptr = !has_glare ? kLutLinear : kLutBayesGlare[is_low_snr_glare ? 1 : 0];
    const int16_t pos_floor = static_cast<int16_t>(active_q2_16 >> 2);
    const int32_t fl32      = static_cast<int32_t>(active_q2_16) + (active_q2_16 >> 2);
    const int16_t flat_min  = static_cast<int16_t>(fl32 > 32766 ? 32766 : fl32);
    const int32_t pk32      = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 3);
    const int16_t peak_min  = static_cast<int16_t>(pk32 > 32766 ? 32766 : pk32);
    const int16_t diff_min  = static_cast<int16_t>(active_q2_16 - (active_q2_16 >> 2));
    const int32_t df32      = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 1);
    const int16_t diff_max  = static_cast<int16_t>(df32 > 32766 ? 32766 : df32);

    prep224_neon_emit<HasSat>(
        raw_q3, sat_mask28, out_q4, has_glare, shift, kRecipQ15[q2_8], lut_ptr,
        pos_floor, peak_min, diff_min, diff_max, flat_min);

#elif BOBCAT_FEC_TU_ISA == 5
    // WebAssembly SIMD128 path (0 floats, 0 divs, 0 imports!)
    #define BOBCAT_WASM_DIAG_ROT(lo, hi, R) \
        wasm_i16x8_shuffle((lo), (hi), \
            ((0 + (R)) & 7) == 0 ? 0 : ((0 + (R)) & 7) == 1 ? 3 : ((0 + (R)) & 7) == 2 ? 4 : ((0 + (R)) & 7) == 3 ? 7 : ((0 + (R)) & 7) == 4 ? 8 : ((0 + (R)) & 7) == 5 ? 11 : ((0 + (R)) & 7) == 6 ? 12 : 15, \
            ((1 + (R)) & 7) == 0 ? 0 : ((1 + (R)) & 7) == 1 ? 3 : ((1 + (R)) & 7) == 2 ? 4 : ((1 + (R)) & 7) == 3 ? 7 : ((1 + (R)) & 7) == 4 ? 8 : ((1 + (R)) & 7) == 5 ? 11 : ((1 + (R)) & 7) == 6 ? 12 : 15, \
            ((2 + (R)) & 7) == 0 ? 0 : ((2 + (R)) & 7) == 1 ? 3 : ((2 + (R)) & 7) == 2 ? 4 : ((2 + (R)) & 7) == 3 ? 7 : ((2 + (R)) & 7) == 4 ? 8 : ((2 + (R)) & 7) == 5 ? 11 : ((2 + (R)) & 7) == 6 ? 12 : 15, \
            ((3 + (R)) & 7) == 0 ? 0 : ((3 + (R)) & 7) == 1 ? 3 : ((3 + (R)) & 7) == 2 ? 4 : ((3 + (R)) & 7) == 3 ? 7 : ((3 + (R)) & 7) == 4 ? 8 : ((3 + (R)) & 7) == 5 ? 11 : ((3 + (R)) & 7) == 6 ? 12 : 15, \
            ((4 + (R)) & 7) == 0 ? 0 : ((4 + (R)) & 7) == 1 ? 3 : ((4 + (R)) & 7) == 2 ? 4 : ((4 + (R)) & 7) == 3 ? 7 : ((4 + (R)) & 7) == 4 ? 8 : ((4 + (R)) & 7) == 5 ? 11 : ((4 + (R)) & 7) == 6 ? 12 : 15, \
            ((5 + (R)) & 7) == 0 ? 0 : ((5 + (R)) & 7) == 1 ? 3 : ((5 + (R)) & 7) == 2 ? 4 : ((5 + (R)) & 7) == 3 ? 7 : ((5 + (R)) & 7) == 4 ? 8 : ((5 + (R)) & 7) == 5 ? 11 : ((5 + (R)) & 7) == 6 ? 12 : 15, \
            ((6 + (R)) & 7) == 0 ? 0 : ((6 + (R)) & 7) == 1 ? 3 : ((6 + (R)) & 7) == 2 ? 4 : ((6 + (R)) & 7) == 3 ? 7 : ((6 + (R)) & 7) == 4 ? 8 : ((6 + (R)) & 7) == 5 ? 11 : ((6 + (R)) & 7) == 6 ? 12 : 15, \
            ((7 + (R)) & 7) == 0 ? 0 : ((7 + (R)) & 7) == 1 ? 3 : ((7 + (R)) & 7) == 2 ? 4 : ((7 + (R)) & 7) == 3 ? 7 : ((7 + (R)) & 7) == 4 ? 8 : ((7 + (R)) & 7) == 5 ? 11 : ((7 + (R)) & 7) == 6 ? 12 : 15)

    const v128_t v_min16  = wasm_i16x8_splat(-32767);
    const v128_t v_max16  = wasm_i16x8_splat(32767);
    const v128_t v_cap64  = wasm_i16x8_splat(64);
    const v128_t v_zero   = wasm_i16x8_splat(0);
    const v128_t bits_m8  = wasm_i16x8_make(1, 2, 4, 8, 16, 32, 64, 128);
    bool any_sat = false;

    v128_t sub[14];
    v128_t gate_acc = v_zero;
    v128_t zero_acc = v_zero;

    auto prep_row = [&](int r) __attribute__((always_inline)) -> v128_t {
        v128_t vlo = wasm_i16x8_max(wasm_v128_load(raw_q3 + r * 16), v_min16);
        v128_t vhi = wasm_i16x8_max(wasm_v128_load(raw_q3 + r * 16 + 8), v_min16);
        if constexpr (HasSat) {
            const uint16_t sm = load_le16_q(sat_mask28 + 2 * r);
            if (__builtin_expect(sm != 0u, 0)) {
                any_sat = true;
                const v128_t sm_lo = wasm_i16x8_splat(static_cast<int16_t>(sm & 0xFFu));
                const v128_t sm_hi = wasm_i16x8_splat(static_cast<int16_t>((sm >> 8u) & 0xFFu));
                vlo = wasm_v128_andnot(vlo, wasm_i16x8_eq(wasm_v128_and(sm_lo, bits_m8), bits_m8));
                vhi = wasm_v128_andnot(vhi, wasm_i16x8_eq(wasm_v128_and(sm_hi, bits_m8), bits_m8));
            }
        }
        const v128_t alo = wasm_i16x8_abs(vlo);
        const v128_t ahi = wasm_i16x8_abs(vhi);
        gate_acc = wasm_i16x8_add(gate_acc, wasm_i16x8_add(wasm_i16x8_min(alo, v_cap64), wasm_i16x8_min(ahi, v_cap64)));
        v128_t d;
        switch ((3 * r) & 7) {
            case 0: d = BOBCAT_WASM_DIAG_ROT(alo, ahi, 0); break;
            case 1: d = BOBCAT_WASM_DIAG_ROT(alo, ahi, 1); break;
            case 2: d = BOBCAT_WASM_DIAG_ROT(alo, ahi, 2); break;
            case 3: d = BOBCAT_WASM_DIAG_ROT(alo, ahi, 3); break;
            case 4: d = BOBCAT_WASM_DIAG_ROT(alo, ahi, 4); break;
            case 5: d = BOBCAT_WASM_DIAG_ROT(alo, ahi, 5); break;
            case 6: d = BOBCAT_WASM_DIAG_ROT(alo, ahi, 6); break;
            default: d = BOBCAT_WASM_DIAG_ROT(alo, ahi, 7); break;
        }
        zero_acc = wasm_i16x8_sub(zero_acc, wasm_i16x8_eq(d, v_zero));
        return d;
    };

    for (int r = 0; r < 14; ++r) sub[r] = prep_row(r);
    #undef BOBCAT_WASM_DIAG_ROT

    auto hsum_u16x8 = [](v128_t x) noexcept -> uint32_t {
        v128_t s32 = wasm_u32x4_extadd_pairwise_u16x8(x);
        s32 = wasm_i32x4_add(s32, wasm_i32x4_shuffle(s32, s32, 2, 3, 0, 1));
        return static_cast<uint32_t>(wasm_i32x4_extract_lane(s32, 0) + wasm_i32x4_extract_lane(s32, 1));
    };

    if (hsum_u16x8(gate_acc) == 0u) {
        for (int r = 0; r < 14; ++r) wasm_v128_store(out_q4 + r * 16, v_zero);
        return;
    }

    #define BOBCAT_WASM_CS(I, J) do { v128_t a_ = sub[I], b_ = sub[J]; sub[I] = wasm_i16x8_min(a_, b_); sub[J] = wasm_i16x8_max(a_, b_); } while (0)
    BOBCAT_BATCHER_SORT14(BOBCAT_WASM_CS);
    #undef BOBCAT_WASM_CS

    const v128_t m_s1 = wasm_i16x8_make(0, -1, 0, -1, 0, -1, 0, -1);
    const v128_t m_s2 = wasm_i16x8_make(0, 0, -1, -1, 0, 0, -1, -1);
    const v128_t m_s3 = wasm_i16x8_make(0, 0, -1, 0, 0, 0, -1, 0);
    const v128_t m_s4 = wasm_i16x8_make(0, 0, 0, 0, -1, -1, -1, -1);
    const v128_t m_s5 = wasm_i16x8_make(0, 0, 0, 0, -1, -1, 0, 0);
    const v128_t m_s6 = wasm_i16x8_make(0, 0, -1, 0, -1, 0, -1, 0);
    auto med8_simd = [&](v128_t x) noexcept -> int16_t {
        v128_t p = wasm_i16x8_shuffle(x, x, 1,0, 3,2, 5,4, 7,6);
        x = wasm_v128_bitselect(wasm_i16x8_max(x, p), wasm_i16x8_min(x, p), m_s1);
        p = wasm_i16x8_shuffle(x, x, 2,3, 0,1, 6,7, 4,5);
        x = wasm_v128_bitselect(wasm_i16x8_max(x, p), wasm_i16x8_min(x, p), m_s2);
        p = wasm_i16x8_shuffle(x, x, 0,2, 1,3, 4,6, 5,7);
        x = wasm_v128_bitselect(wasm_i16x8_max(x, p), wasm_i16x8_min(x, p), m_s3);
        p = wasm_i16x8_shuffle(x, x, 4,5, 6,7, 0,1, 2,3);
        x = wasm_v128_bitselect(wasm_i16x8_max(x, p), wasm_i16x8_min(x, p), m_s4);
        p = wasm_i16x8_shuffle(x, x, 0,1, 4,5, 2,3, 6,7);
        x = wasm_v128_bitselect(wasm_i16x8_max(x, p), wasm_i16x8_min(x, p), m_s5);
        p = wasm_i16x8_shuffle(x, x, 0,2, 1,4, 3,6, 5,7);
        x = wasm_v128_bitselect(wasm_i16x8_max(x, p), wasm_i16x8_min(x, p), m_s6);
        return static_cast<int16_t>((wasm_i16x8_extract_lane(x, 3) + wasm_i16x8_extract_lane(x, 4) + 1) >> 1);
    };

    const int n_zero_112 = static_cast<int>(hsum_u16x8(zero_acc));
    int z_rows = (n_zero_112 + 4) >> 3;
    if (z_rows > 13) z_rows = 13;
    const int rem = 14 - z_rows;
    const int r_q1    = z_rows + (rem >> 2);
    const int r_q2_lo = z_rows + ((rem - 1) >> 1);
    const int r_q2_hi = z_rows + (rem >> 1);
    int r_q3_c = z_rows + ((rem * 11) >> 4);
    int r_q3_f = z_rows + (((rem * 3) - 1) >> 2);
    if (r_q3_c > 13) r_q3_c = 13;
    if (r_q3_f > 13) r_q3_f = 13;

    const int16_t q1_16 = med8_simd(sub[r_q1]);
    int16_t q2_lo = med8_simd(sub[r_q2_lo]);
    if (q2_lo < 1) q2_lo = 1;
    const int16_t q2_hi = (r_q2_hi == r_q2_lo) ? q2_lo : med8_simd(sub[r_q2_hi]);
    int16_t q2_16 = static_cast<int16_t>((static_cast<int32_t>(q2_lo) + q2_hi + 1) >> 1);
    if (q2_16 < 1) q2_16 = 1;
    int16_t q3_c = med8_simd(sub[r_q3_c]);
    if (q3_c < q2_lo) q3_c = q2_lo;
    int16_t q3_f = med8_simd(sub[r_q3_f]);
    if (q3_f < q2_16) q3_f = q2_16;
    const int32_t iqr_c = static_cast<int32_t>(q3_c) - q1_16;
    const int32_t iqr_f = static_cast<int32_t>(q3_f) - q1_16;
    const int32_t lo_spread = static_cast<int32_t>(q2_lo) - q1_16;

    const bool is_wide_low_snr  = (q2_16 <= 50) || (iqr_f * 16 >= static_cast<int32_t>(q2_16) * 15);
    const bool is_low_snr_glare = (q2_lo <= 38) || (lo_spread * 16 > static_cast<int32_t>(q2_lo) * 6);
    int32_t t_tail32;
    if (is_wide_low_snr) {
        const int32_t a = static_cast<int32_t>(q2_16) * 3 + (q2_16 >> 1);
        const int32_t b = static_cast<int32_t>(q3_f) + iqr_f * 2 + (iqr_f >> 1);
        t_tail32 = (a > b) ? a : b;
    } else {
        const int32_t a = static_cast<int32_t>(q2_lo) * 2 + ((static_cast<int32_t>(q2_lo) * 5) >> 4);
        const int32_t b = static_cast<int32_t>(q3_c) + iqr_c + ((iqr_c * 3) >> 2);
        t_tail32 = (a > b) ? a : b;
    }
    const int16_t t_tail = static_cast<int16_t>(t_tail32 > 32766 ? 32766 : t_tail32);
    const int32_t ef1 = static_cast<int32_t>(q2_16) * 4 + (q2_16 >> 1);
    const int32_t ef2 = static_cast<int32_t>(q3_c) + iqr_c * 4;
    const int32_t efm = (ef1 > ef2) ? ef1 : ef2;
    const int16_t t_ext = static_cast<int16_t>(efm > 32766 ? 32766 : efm);

    const v128_t v_t_tail = wasm_i16x8_splat(t_tail);
    const v128_t v_t_ext  = wasm_i16x8_splat(t_ext);
    v128_t tail_acc = v_zero, ext_acc = v_zero;
    for (int r = 0; r < 14; ++r) {
        v128_t vlo = wasm_i16x8_max(wasm_v128_load(raw_q3 + r * 16), v_min16);
        v128_t vhi = wasm_i16x8_max(wasm_v128_load(raw_q3 + r * 16 + 8), v_min16);
        if constexpr (HasSat) {
            const uint16_t sm = load_le16_q(sat_mask28 + 2 * r);
            if (__builtin_expect(sm != 0u, 0)) {
                const v128_t sm_lo = wasm_i16x8_splat(static_cast<int16_t>(sm & 0xFFu));
                const v128_t sm_hi = wasm_i16x8_splat(static_cast<int16_t>((sm >> 8u) & 0xFFu));
                vlo = wasm_v128_andnot(vlo, wasm_i16x8_eq(wasm_v128_and(sm_lo, bits_m8), bits_m8));
                vhi = wasm_v128_andnot(vhi, wasm_i16x8_eq(wasm_v128_and(sm_hi, bits_m8), bits_m8));
            }
        }
        const v128_t alo = wasm_i16x8_abs(vlo);
        const v128_t ahi = wasm_i16x8_abs(vhi);
        tail_acc = wasm_i16x8_sub(tail_acc, wasm_i16x8_add(wasm_i16x8_gt(alo, v_t_tail), wasm_i16x8_gt(ahi, v_t_tail)));
        ext_acc  = wasm_i16x8_sub(ext_acc,  wasm_i16x8_add(wasm_i16x8_gt(alo, v_t_ext),  wasm_i16x8_gt(ahi, v_t_ext)));
    }
    const bool has_glare = (hsum_u16x8(tail_acc) >= 9u) || (hsum_u16x8(ext_acc) >= 4u) || (HasSat && any_sat);

    int16_t active_q2_16 = has_glare ? q2_lo : q2_16;
    if (has_glare && !is_low_snr_glare && q1_16 > 8) {
        const int32_t q1_cap = static_cast<int32_t>(q1_16) + (q1_16 >> 1) + (q1_16 >> 2);
        if (active_q2_16 > q1_cap) active_q2_16 = static_cast<int16_t>(q1_cap);
    }
    if (active_q2_16 < 1) active_q2_16 = 1;

    const int shift = compute_scale_shift(active_q2_16);
    int16_t q2_8 = static_cast<int16_t>(active_q2_16 >> shift);
    if (q2_8 < 1) q2_8 = 1;
    if (q2_8 > 127) q2_8 = 127;

    const v128_t v_inv_scale = wasm_i16x8_splat(kRecipQ15[q2_8]);
    const uint8_t *lut_ptr = !has_glare ? kLutLinear : kLutBayesGlare[is_low_snr_glare ? 1 : 0];
    const v128_t lut0 = wasm_v128_load(lut_ptr + 0);
    const v128_t lut1 = wasm_v128_load(lut_ptr + 16);
    const v128_t lut2 = wasm_v128_load(lut_ptr + 32);
    const v128_t lut3 = wasm_v128_load(lut_ptr + 48);

    const v128_t v_255  = wasm_i16x8_splat(255);
    const v128_t v_neg1 = wasm_i16x8_splat(-1);
    const v128_t v_63_8 = wasm_i8x16_splat(63);
    const v128_t v_16_8 = wasm_i8x16_splat(16);
    const v128_t v_32_8 = wasm_i8x16_splat(32);
    const v128_t v_48_8 = wasm_i8x16_splat(48);

    const int16_t pos_floor = static_cast<int16_t>(active_q2_16 >> 2);
    const int32_t fl32      = static_cast<int32_t>(active_q2_16) + (active_q2_16 >> 2);
    const int16_t flat_min  = static_cast<int16_t>(fl32 > 32766 ? 32766 : fl32);
    const int32_t pk32      = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 3);
    const int16_t peak_min  = static_cast<int16_t>(pk32 > 32766 ? 32766 : pk32);
    const int16_t diff_min  = static_cast<int16_t>(active_q2_16 - (active_q2_16 >> 2));
    const int32_t df32      = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 1);
    const int16_t diff_max  = static_cast<int16_t>(df32 > 32766 ? 32766 : df32);

    const v128_t v_pos_floor = wasm_i16x8_splat(pos_floor);
    const v128_t v_peak_min1 = wasm_i16x8_splat(static_cast<int16_t>(peak_min - 1));
    const v128_t v_diff_min1 = wasm_i16x8_splat(static_cast<int16_t>(diff_min - 1));
    const v128_t v_diff_max  = wasm_i16x8_splat(diff_max);
    const v128_t v_flat_min  = wasm_i16x8_splat(flat_min);
    const v128_t v_max32766  = wasm_i16x8_splat(32766);

    for (int r = 0; r < 14; ++r) {
        v128_t vlo = wasm_i16x8_max(wasm_v128_load(raw_q3 + r * 16), v_min16);
        v128_t vhi = wasm_i16x8_max(wasm_v128_load(raw_q3 + r * 16 + 8), v_min16);
        uint16_t sm = 0u;
        if constexpr (HasSat) {
            sm = load_le16_q(sat_mask28 + 2 * r);
            if (__builtin_expect(sm != 0u, 0)) {
                vlo = wasm_i16x8_min(vlo, v_max32766);
                vhi = wasm_i16x8_min(vhi, v_max32766);
                const v128_t sm_lo = wasm_i16x8_splat(static_cast<int16_t>(sm & 0xFFu));
                const v128_t sm_hi = wasm_i16x8_splat(static_cast<int16_t>((sm >> 8u) & 0xFFu));
                vlo = wasm_v128_bitselect(v_max16, vlo, wasm_i16x8_eq(wasm_v128_and(sm_lo, bits_m8), bits_m8));
                vhi = wasm_v128_bitselect(v_max16, vhi, wasm_i16x8_eq(wasm_v128_and(sm_hi, bits_m8), bits_m8));
            }
        }

        if (__builtin_expect(has_glare, 0)) {
            const v128_t lo_s1  = wasm_i16x8_shuffle(vlo, vlo, 1,0, 3,2, 5,4, 7,6);
            const v128_t hi_s1  = wasm_i16x8_shuffle(vhi, vhi, 1,0, 3,2, 5,4, 7,6);
            const v128_t lo_mn1 = wasm_i16x8_min(vlo, lo_s1), lo_mx1 = wasm_i16x8_max(vlo, lo_s1);
            const v128_t hi_mn1 = wasm_i16x8_min(vhi, hi_s1), hi_mx1 = wasm_i16x8_max(vhi, hi_s1);
            const v128_t lo_mn  = wasm_i16x8_min(lo_mn1, wasm_i16x8_shuffle(lo_mn1, lo_mn1, 2,3, 0,1, 6,7, 4,5));
            const v128_t lo_mx  = wasm_i16x8_max(lo_mx1, wasm_i16x8_shuffle(lo_mx1, lo_mx1, 2,3, 0,1, 6,7, 4,5));
            const v128_t hi_mn  = wasm_i16x8_min(hi_mn1, wasm_i16x8_shuffle(hi_mn1, hi_mn1, 2,3, 0,1, 6,7, 4,5));
            const v128_t hi_mx  = wasm_i16x8_max(hi_mx1, wasm_i16x8_shuffle(hi_mx1, hi_mx1, 2,3, 0,1, 6,7, 4,5));

            const v128_t pos_lo = wasm_i16x8_gt(lo_mn, v_pos_floor);
            const v128_t pos_hi = wasm_i16x8_gt(hi_mn, v_pos_floor);
            const uint32_t cbits = static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_i8x16_narrow_i16x8(pos_lo, pos_hi))) & 0x1111u;
            const bool macro_halo = ((cbits & (cbits - 1u)) != 0u) || (HasSat && sm != 0u);
            if (macro_halo) {
                v128_t sat_lo = v_zero, sat_hi = v_zero;
                if constexpr (HasSat) {
                    if (sm != 0u) {
                        sat_lo = wasm_i16x8_eq(lo_mx, v_max16);
                        sat_hi = wasm_i16x8_eq(hi_mx, v_max16);
                    }
                }
                const v128_t halo_lo = wasm_v128_andnot(wasm_v128_and(pos_lo, wasm_i16x8_gt(lo_mx, v_peak_min1)), sat_lo);
                const v128_t halo_hi = wasm_v128_andnot(wasm_v128_and(pos_hi, wasm_i16x8_gt(hi_mx, v_peak_min1)), sat_hi);
                const v128_t df_lo   = wasm_i16x8_sub_sat(lo_mx, lo_mn);
                const v128_t df_hi   = wasm_i16x8_sub_sat(hi_mx, hi_mn);
                const v128_t stp_lo  = wasm_i16x8_gt(df_lo, v_diff_max);
                const v128_t stp_hi  = wasm_i16x8_gt(df_hi, v_diff_max);
                const v128_t ok_lo   = wasm_v128_andnot(wasm_i16x8_gt(df_lo, v_diff_min1), stp_lo);
                const v128_t ok_hi   = wasm_v128_andnot(wasm_i16x8_gt(df_hi, v_diff_min1), stp_hi);
                const v128_t act_lo  = wasm_v128_and(halo_lo, ok_lo);
                const v128_t act_hi  = wasm_v128_and(halo_hi, ok_hi);
                const v128_t clr_lo  = wasm_v128_and(wasm_v128_andnot(halo_lo, ok_lo), wasm_v128_or(stp_lo, wasm_i16x8_gt(lo_mn, v_flat_min)));
                const v128_t clr_hi  = wasm_v128_and(wasm_v128_andnot(halo_hi, ok_hi), wasm_v128_or(stp_hi, wasm_i16x8_gt(hi_mn, v_flat_min)));

                const v128_t ped_lo = wasm_i16x8_add(wasm_v128_and(lo_mx, lo_mn), wasm_i16x8_shr(wasm_v128_xor(lo_mx, lo_mn), 1));
                const v128_t ped_hi = wasm_i16x8_add(wasm_v128_and(hi_mx, hi_mn), wasm_i16x8_shr(wasm_v128_xor(hi_mx, hi_mn), 1));
                v128_t d_lo = wasm_i16x8_sub(vlo, ped_lo);
                v128_t d_hi = wasm_i16x8_sub(vhi, ped_hi);
                d_lo = wasm_v128_bitselect(v_neg1, d_lo, wasm_i16x8_eq(d_lo, v_zero));
                d_hi = wasm_v128_bitselect(v_neg1, d_hi, wasm_i16x8_eq(d_hi, v_zero));
                vlo = wasm_v128_andnot(wasm_v128_bitselect(d_lo, vlo, act_lo), clr_lo);
                vhi = wasm_v128_andnot(wasm_v128_bitselect(d_hi, vhi, act_hi), clr_hi);
                if constexpr (HasSat) {
                    if (sm != 0u) {
                        vlo = wasm_v128_andnot(vlo, wasm_v128_and(sat_lo, wasm_i16x8_gt(vlo, v_zero)));
                        vhi = wasm_v128_andnot(vhi, wasm_v128_and(sat_hi, wasm_i16x8_gt(vhi, v_zero)));
                    }
                }
            }
        }

        const v128_t nz8   = wasm_v128_not(wasm_i8x16_narrow_i16x8(wasm_i16x8_eq(vlo, v_zero), wasm_i16x8_eq(vhi, v_zero)));
        const v128_t sgn8  = wasm_i8x16_narrow_i16x8(wasm_i16x8_shr(vlo, 15), wasm_i16x8_shr(vhi, 15));
        const v128_t a8_lo = wasm_i16x8_min(wasm_i16x8_shr(wasm_i16x8_abs(vlo), shift), v_255);
        const v128_t a8_hi = wasm_i16x8_min(wasm_i16x8_shr(wasm_i16x8_abs(vhi), shift), v_255);
        const v128_t u_lo  = wasm_i16x8_q15mulr_sat(wasm_i16x8_shl(a8_lo, 5), v_inv_scale);
        const v128_t u_hi  = wasm_i16x8_q15mulr_sat(wasm_i16x8_shl(a8_hi, 5), v_inv_scale);
        const v128_t u8    = wasm_u8x16_min(wasm_u8x16_narrow_i16x8(u_lo, u_hi), v_63_8);

        const v128_t y0 = wasm_i8x16_swizzle(lut0, u8);
        const v128_t y1 = wasm_i8x16_swizzle(lut1, wasm_i8x16_sub(u8, v_16_8));
        const v128_t y2 = wasm_i8x16_swizzle(lut2, wasm_i8x16_sub(u8, v_32_8));
        const v128_t y3 = wasm_i8x16_swizzle(lut3, wasm_i8x16_sub(u8, v_48_8));

        const v128_t mag_q5    = wasm_v128_and(wasm_v128_or(wasm_v128_or(y0, y1), wasm_v128_or(y2, y3)), nz8);
        const v128_t mag_q4    = wasm_u8x16_avgr(mag_q5, v_zero);
        const v128_t signed_q4 = wasm_i8x16_sub(wasm_v128_xor(mag_q4, sgn8), sgn8);
        wasm_v128_store(out_q4 + r * 16, signed_q4);
    }

#else
    // Reference baseline Scalar path (BOBCAT_FEC_TU_ISA == 0)
    int16_t sub[14][8];
    int16_t abs_all[224];
    uint32_t gate_sum = 0u;
    int n_zero_112 = 0;
    bool any_sat = false;
    static constexpr uint8_t kDiagIdx[8] = {0, 3, 4, 7, 8, 11, 12, 15};

    BOBCAT_FEC_NOVEC_LOOP
    for (int r = 0; r < 14; ++r) {
        const int base = r * 16;
        const uint16_t sm = HasSat ? load_le16_q(sat_mask28 + 2 * r) : uint16_t{0};
        if constexpr (HasSat) {
            if (sm != 0u) any_sat = true;
        }
        BOBCAT_FEC_NOVEC_LOOP
        for (int k = 0; k < 16; ++k) {
            int16_t v = raw_q3[base + k];
            if (v < -32767) v = -32767;
            if constexpr (HasSat) {
                if ((sm >> k) & 1u) v = 0;
            }
            const int16_t a = (v < 0) ? static_cast<int16_t>(-v) : v;
            abs_all[base + k] = a;
            gate_sum += static_cast<uint32_t>((a < 64) ? a : 64);
        }
        const int rot = (3 * r) & 7;
        BOBCAT_FEC_NOVEC_LOOP
        for (int l = 0; l < 8; ++l) {
            const int16_t a = abs_all[base + kDiagIdx[(l + rot) & 7]];
            sub[r][l] = a;
            n_zero_112 += (a == 0);
        }
    }

    if (gate_sum == 0u) {
        zero_bytes_novec(out_q4, 224u);
        return;
    }

    #define BOBCAT_SCAL_CS(I, J) do { \
        BOBCAT_FEC_NOVEC_LOOP \
        for (int l = 0; l < 8; ++l) { \
            const int16_t a_ = sub[I][l], b_ = sub[J][l]; \
            sub[I][l] = (a_ < b_) ? a_ : b_; \
            sub[J][l] = (a_ < b_) ? b_ : a_; \
        } \
    } while (0)
    BOBCAT_BATCHER_SORT14(BOBCAT_SCAL_CS);
    #undef BOBCAT_SCAL_CS

    int z_rows = (n_zero_112 + 4) >> 3;
    if (z_rows > 13) z_rows = 13;
    const int rem = 14 - z_rows;
    const int r_q1    = z_rows + (rem >> 2);
    const int r_q2_lo = z_rows + ((rem - 1) >> 1);
    const int r_q2_hi = z_rows + (rem >> 1);
    int r_q3_c = z_rows + ((rem * 11) >> 4);
    int r_q3_f = z_rows + (((rem * 3) - 1) >> 2);
    if (r_q3_c > 13) r_q3_c = 13;
    if (r_q3_f > 13) r_q3_f = 13;

    const int16_t q1_16 = median8_scalar(sub[r_q1]);
    int16_t q2_lo = median8_scalar(sub[r_q2_lo]);
    if (q2_lo < 1) q2_lo = 1;
    const int16_t q2_hi = (r_q2_hi == r_q2_lo) ? q2_lo : median8_scalar(sub[r_q2_hi]);
    int16_t q2_16 = static_cast<int16_t>((static_cast<int32_t>(q2_lo) + q2_hi + 1) >> 1);
    if (q2_16 < 1) q2_16 = 1;
    int16_t q3_c = median8_scalar(sub[r_q3_c]);
    if (q3_c < q2_lo) q3_c = q2_lo;
    int16_t q3_f = median8_scalar(sub[r_q3_f]);
    if (q3_f < q2_16) q3_f = q2_16;
    const int32_t iqr_c = static_cast<int32_t>(q3_c) - q1_16;
    const int32_t iqr_f = static_cast<int32_t>(q3_f) - q1_16;
    const int32_t lo_spread = static_cast<int32_t>(q2_lo) - q1_16;

    const bool is_wide_low_snr  = (q2_16 <= 50) || (iqr_f * 16 >= static_cast<int32_t>(q2_16) * 15);
    const bool is_low_snr_glare = (q2_lo <= 38) || (lo_spread * 16 > static_cast<int32_t>(q2_lo) * 6);
    int32_t t_tail32;
    if (is_wide_low_snr) {
        const int32_t a = static_cast<int32_t>(q2_16) * 3 + (q2_16 >> 1);
        const int32_t b = static_cast<int32_t>(q3_f) + iqr_f * 2 + (iqr_f >> 1);
        t_tail32 = (a > b) ? a : b;
    } else {
        const int32_t a = static_cast<int32_t>(q2_lo) * 2 + ((static_cast<int32_t>(q2_lo) * 5) >> 4);
        const int32_t b = static_cast<int32_t>(q3_c) + iqr_c + ((iqr_c * 3) >> 2);
        t_tail32 = (a > b) ? a : b;
    }
    const int16_t t_tail = static_cast<int16_t>(t_tail32 > 32766 ? 32766 : t_tail32);
    const int32_t ef1 = static_cast<int32_t>(q2_16) * 4 + (q2_16 >> 1);
    const int32_t ef2 = static_cast<int32_t>(q3_c) + iqr_c * 4;
    const int32_t efm = (ef1 > ef2) ? ef1 : ef2;
    const int16_t t_ext = static_cast<int16_t>(efm > 32766 ? 32766 : efm);

    int tail_cnt = 0, ext_cnt = 0;
    BOBCAT_FEC_NOVEC_LOOP
    for (int i = 0; i < 224; ++i) {
        tail_cnt += (abs_all[i] > t_tail);
        ext_cnt  += (abs_all[i] > t_ext);
    }
    const bool has_glare = (tail_cnt >= 9) || (ext_cnt >= 4) || (HasSat && any_sat);

    int16_t active_q2_16 = has_glare ? q2_lo : q2_16;
    if (has_glare && !is_low_snr_glare && q1_16 > 8) {
        const int32_t q1_cap = static_cast<int32_t>(q1_16) + (q1_16 >> 1) + (q1_16 >> 2);
        if (active_q2_16 > q1_cap) active_q2_16 = static_cast<int16_t>(q1_cap);
    }
    if (active_q2_16 < 1) active_q2_16 = 1;

    const int shift = compute_scale_shift(active_q2_16);
    int16_t q2_8 = static_cast<int16_t>(active_q2_16 >> shift);
    if (q2_8 < 1) q2_8 = 1;
    if (q2_8 > 127) q2_8 = 127;

    const int16_t inv_scale = kRecipQ15[q2_8];
    const uint8_t *lut = !has_glare ? kLutLinear : kLutBayesGlare[is_low_snr_glare ? 1 : 0];

    const int16_t pos_floor = static_cast<int16_t>(active_q2_16 >> 2);
    const int32_t fl32      = static_cast<int32_t>(active_q2_16) + (active_q2_16 >> 2);
    const int16_t flat_min  = static_cast<int16_t>(fl32 > 32766 ? 32766 : fl32);
    const int32_t pk32      = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 3);
    const int16_t peak_min  = static_cast<int16_t>(pk32 > 32766 ? 32766 : pk32);
    const int16_t diff_min  = static_cast<int16_t>(active_q2_16 - (active_q2_16 >> 2));
    const int32_t df32      = static_cast<int32_t>(active_q2_16) * 2 + (active_q2_16 >> 1);
    const int16_t diff_max  = static_cast<int16_t>(df32 > 32766 ? 32766 : df32);

    BOBCAT_FEC_NOVEC_LOOP
    for (int r = 0; r < 14; ++r) {
        const int base = r * 16;
        const uint16_t sm = HasSat ? load_le16_q(sat_mask28 + 2 * r) : uint16_t{0};
        int16_t blk[16];
        BOBCAT_FEC_NOVEC_LOOP
        for (int k = 0; k < 16; ++k) {
            int16_t v = raw_q3[base + k];
            if (v < -32767) v = -32767;
            if constexpr (HasSat) {
                if (sm != 0u) {
                    if (v > 32766) v = 32766;
                    if ((sm >> k) & 1u) v = 32767;
                }
            }
            blk[k] = v;
        }

        if (has_glare) {
            int16_t cmin[4], cmax[4];
            int pos_cells = 0;
            BOBCAT_FEC_NOVEC_LOOP
            for (int c = 0; c < 4; ++c) {
                const int16_t y0 = blk[4 * c + 0], y1 = blk[4 * c + 1];
                const int16_t y2 = blk[4 * c + 2], y3 = blk[4 * c + 3];
                int16_t mn_v = (y0 < y1) ? y0 : y1;
                if (y2 < mn_v) mn_v = y2;
                if (y3 < mn_v) mn_v = y3;
                int16_t mx_v = (y0 > y1) ? y0 : y1;
                if (y2 > mx_v) mx_v = y2;
                if (y3 > mx_v) mx_v = y3;
                cmin[c] = mn_v;
                cmax[c] = mx_v;
                if (mn_v > pos_floor) ++pos_cells;
            }
            const bool macro_halo = (pos_cells >= 2) || (HasSat && sm != 0u);
            if (macro_halo) {
                BOBCAT_FEC_NOVEC_LOOP
                for (int c = 0; c < 4; ++c) {
                    const int16_t mn_v = cmin[c], mx_v = cmax[c];
                    if constexpr (HasSat) {
                        if (sm != 0u && mx_v == 32767) {
                            for (int s = 0; s < 4; ++s) {
                                if (blk[4 * c + s] > 0) blk[4 * c + s] = 0;
                            }
                            continue;
                        }
                    }
                    if (mn_v > pos_floor && mx_v >= peak_min) {
                        const int32_t df32_c = static_cast<int32_t>(mx_v) - mn_v;
                        const int16_t df = static_cast<int16_t>(df32_c > 32767 ? 32767 : df32_c);
                        if (df >= diff_min && df <= diff_max) {
                            const int16_t ped = static_cast<int16_t>((static_cast<int32_t>(mx_v) + mn_v) >> 1);
                            for (int s = 0; s < 4; ++s) {
                                const int16_t d = static_cast<int16_t>(blk[4 * c + s] - ped);
                                blk[4 * c + s] = (d == 0) ? int16_t{-1} : d;
                            }
                        } else if (df > diff_max || mn_v > flat_min) {
                            for (int s = 0; s < 4; ++s) blk[4 * c + s] = 0;
                        }
                    }
                }
            }
        }

        BOBCAT_FEC_NOVEC_LOOP
        for (int k = 0; k < 16; ++k) {
            const int16_t v = blk[k];
            if (v == 0) {
                out_q4[base + k] = 0;
                continue;
            }
            const int16_t a16 = (v < 0) ? static_cast<int16_t>(-v) : v;
            int16_t a8 = static_cast<int16_t>(a16 >> shift);
            if (a8 > 255) a8 = 255;
            int16_t u = static_cast<int16_t>(
                (static_cast<int32_t>(static_cast<int16_t>(a8 << 5)) * static_cast<int32_t>(inv_scale) + 16384) >> 15);
            if (u > 63) u = 63;
            const int mag_q5 = static_cast<int>(lut[u]);
            const int mag_q4 = (mag_q5 + 1) >> 1;
            out_q4[base + k] = (v < 0) ? static_cast<int8_t>(-mag_q4) : static_cast<int8_t>(mag_q4);
        }
    }
#endif
}

#undef BOBCAT_BATCHER_SORT14

} // namespace quads224_detail

BOBCAT_FEC_SCALAR_FN void glare_filter_quads224_q4_impl(
    const int16_t *raw_q3,
    const uint8_t *sat_lsb,
    uint32_t valid_symbols,
    int8_t *out_q4) noexcept {
    if (valid_symbols == 224u) {
        if (sat_lsb == nullptr) {
            quads224_detail::prep224_q4_core<false>(raw_q3, nullptr, out_q4);
            return;
        }
        uint8_t any_sat = 0u;
        BOBCAT_FEC_NOVEC_LOOP
        for (uint32_t b = 0u; b < 28u; ++b) {
            any_sat |= sat_lsb[b];
        }
        if (any_sat == 0u) {
            quads224_detail::prep224_q4_core<false>(raw_q3, nullptr, out_q4);
        } else {
            quads224_detail::prep224_q4_core<true>(raw_q3, sat_lsb, out_q4);
        }
        return;
    }

    alignas(32) int16_t tile_q3[224];
    alignas(16) uint8_t tile_sat28[28];
    alignas(32) int8_t  tile_q4[224];
    int16_t *p_q3  = tile_q3;
    uint8_t *p_sat = tile_sat28;
    int8_t  *p_out = tile_q4;
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(p_q3), "+r"(p_sat), "+r"(p_out));
#endif
    zero_bytes_novec(p_sat, 28u);

    uint32_t src_i = 0u;
    uint8_t any_sat = 0u;
    BOBCAT_FEC_NOVEC_LOOP
    for (uint32_t i = 0u; i < 224u; ++i) {
        p_q3[i] = raw_q3[src_i];
        if (sat_lsb != nullptr) {
            if (((sat_lsb[src_i >> 3u] >> (src_i & 7u)) & 1u) != 0u) {
                const uint8_t bit = static_cast<uint8_t>(1u << (i & 7u));
                p_sat[i >> 3u] |= bit;
                any_sat |= bit;
            }
        }
        if (++src_i == valid_symbols) {
            src_i = 0u;
        }
    }

    if (any_sat == 0u) {
        quads224_detail::prep224_q4_core<false>(p_q3, nullptr, p_out);
    } else {
        quads224_detail::prep224_q4_core<true>(p_q3, p_sat, p_out);
    }

    BOBCAT_FEC_NOVEC_LOOP
    for (uint32_t i = 0u; i < valid_symbols; ++i) {
        out_q4[i] = p_out[i];
    }
}

} // namespace layer2_impl
