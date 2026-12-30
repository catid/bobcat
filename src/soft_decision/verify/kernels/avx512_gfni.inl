
static void normalize_llr_impl(
    const void *src, size_t count, uint32_t op_mode, uint32_t param_u32,
    void *dst, uint32_t *out_clamped) noexcept {
    bobcat::BOBCAT_VERIFY_AVX512_NS::normalize_avx512_core(src, count, op_mode, param_u32, dst, out_clamped);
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
        bobcat::BOBCAT_VERIFY_AVX512_NS::scan_rivals_avx512(
            cand_hi_q16, count, skip_idx, tie_floor_q16, out_hi_q16, out_aux_q8);
        return;
    }

    const __m512i zero = _mm512_setzero_si512();
    const __m128i gfni_bitrev = _mm_set1_epi64x(static_cast<int64_t>(0x8040201008040201ULL));
    __m512i lo_acc64 = _mm512_setzero_si512();
    __m512i hi_acc64 = _mm512_setzero_si512();
    __m512i dis_acc64 = _mm512_setzero_si512();
    size_t i = 0u;

    #if defined(__clang__)
    #pragma clang loop unroll(disable)
    #endif
    for (; i + 32u <= count; i += 32u) {
        const __m512i ell = _mm512_loadu_si512(reinterpret_cast<const __m512i *>(llrs_q8 + i));
        const __m512i mag16 = _mm512_abs_epi16(ell);

        __mmask32 tmpl_mask = 0u;
        if (template_bits_msb != nullptr) {
            uint32_t raw4 = 0u;
            __builtin_memcpy(&raw4, template_bits_msb + (i >> 3u), sizeof(raw4));
            const __m128i vraw = _mm_cvtsi32_si128(static_cast<int>(raw4));
            const __m128i vrev = _mm_gf2p8affine_epi64_epi8(vraw, gfni_bitrev, 0);
            const uint32_t rev4 = static_cast<uint32_t>(_mm_cvtsi128_si32(vrev));
            tmpl_mask = _cvtu32_mask32(rev4);
        }

        const __mmask32 ell_pos = _mm512_cmpgt_epi16_mask(ell, zero);
        const __mmask32 ell_neg = _mm512_cmpgt_epi16_mask(zero, ell);
        const __mmask32 disagree = (tmpl_mask & ell_pos) | (~tmpl_mask & ell_neg);
        const __m512i dis16 = _mm512_maskz_mov_epi16(disagree, mag16);
        const __m512i dis32_a = _mm512_cvtepu16_epi32(_mm512_castsi512_si256(dis16));
        const __m512i dis32_b = _mm512_cvtepu16_epi32(_mm512_extracti64x4_epi64(dis16, 1));
        const __m512i dis32 = _mm512_add_epi32(dis32_a, dis32_b);
        dis_acc64 = _mm512_add_epi64(dis_acc64, _mm512_cvtepu32_epi64(_mm512_castsi512_si256(dis32)));
        dis_acc64 = _mm512_add_epi64(dis_acc64, _mm512_cvtepu32_epi64(_mm512_extracti64x4_epi64(dis32, 1)));

        if (skip_idx != ~size_t{0}) {
            bobcat::BOBCAT_VERIFY_AVX512_NS::accum_logadd16_avx512(
                _mm512_castsi512_si256(mag16), logadd_floor_q16, logadd_ceil_q16, &lo_acc64, &hi_acc64);
            bobcat::BOBCAT_VERIFY_AVX512_NS::accum_logadd16_avx512(
                _mm512_extracti64x4_epi64(mag16, 1), logadd_floor_q16, logadd_ceil_q16, &lo_acc64, &hi_acc64);
        }
    }

    const bool need_common = (skip_idx != ~size_t{0});
    int64_t lo = need_common ? bobcat::BOBCAT_VERIFY_AVX512_NS::hsum_epi64_avx512(lo_acc64) : 0;
    int64_t hi = need_common ? bobcat::BOBCAT_VERIFY_AVX512_NS::hsum_epi64_avx512(hi_acc64) : 0;
    int64_t dis = bobcat::BOBCAT_VERIFY_AVX512_NS::hsum_epi64_avx512(dis_acc64);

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
    bobcat::BOBCAT_VERIFY_AVX512_NS::llr_accumulate_avx512_core(
        accum, frame_llr, glare_erasure_mask, len, confidence_weight);
}

static void llr_finalize_i8_impl(
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) noexcept {
    bobcat::BOBCAT_VERIFY_AVX512_NS::llr_finalize_i8_avx512_core(accum, out_llr, len);
}
