
static void normalize_llr_impl(
    const void *src, size_t count, uint32_t op_mode, uint32_t param_u32,
    void *dst, uint32_t *out_clamped) noexcept {
    bobcat::BOBCAT_VERIFY_AVX2_NS::normalize_avx2_core(src, count, op_mode, param_u32, dst, out_clamped);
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

    const __m256i zero = _mm256_setzero_si256();
    // 1-instruction VEX VGF2P8AFFINEQB bit-reversal matrix (MSB chronological -> LSB index)
    const __m256i gfni_bitrev = _mm256_set1_epi64x(static_cast<int64_t>(0x8040201008040201ULL));
    const __m256i lsb_pos_mask = _mm256_setr_epi16(
        0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80,
        0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80);
    const __m256i shuf_bcast = _mm256_setr_epi8(
        0, -1, 0, -1, 0, -1, 0, -1, 0, -1, 0, -1, 0, -1, 0, -1,
        1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1, 1, -1);

    __m256i dis_acc64 = _mm256_setzero_si256();
    int64_t lo = 0;
    int64_t hi = 0;
    size_t i = 0u;

    for (; i + 16u <= count; i += 16u) {
        const __m256i ell = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(llrs_q8 + i));
        const __m256i mag16 = _mm256_abs_epi16(ell);

        __m256i bit_is_one = zero;
        if (template_bits_msb != nullptr) {
            uint16_t raw2 = 0u;
            __builtin_memcpy(&raw2, template_bits_msb + (i >> 3u), sizeof(raw2));
            const __m256i b_in = _mm256_set1_epi16(static_cast<int16_t>(raw2));
            const __m256i b_rev = _mm256_gf2p8affine_epi64_epi8(b_in, gfni_bitrev, 0);
            const __m256i b_rep = _mm256_shuffle_epi8(b_rev, shuf_bcast);
            bit_is_one = _mm256_cmpeq_epi16(_mm256_and_si256(b_rep, lsb_pos_mask), lsb_pos_mask);
        }

        const __m256i ell_pos = _mm256_cmpgt_epi16(ell, zero);
        const __m256i ell_neg = _mm256_cmpgt_epi16(zero, ell);
        const __m256i disagree_mask = _mm256_or_si256(
            _mm256_and_si256(bit_is_one, ell_pos),
            _mm256_andnot_si256(bit_is_one, ell_neg));
        const __m256i dis16 = _mm256_and_si256(mag16, disagree_mask);
        const __m256i dis32 = _mm256_add_epi32(_mm256_unpacklo_epi16(dis16, zero), _mm256_unpackhi_epi16(dis16, zero));
        dis_acc64 = _mm256_add_epi64(dis_acc64, _mm256_add_epi64(_mm256_unpacklo_epi32(dis32, zero), _mm256_unpackhi_epi32(dis32, zero)));

        if (skip_idx != ~size_t{0}) {
            alignas(32) uint16_t mags[16];
            _mm256_store_si256(reinterpret_cast<__m256i *>(mags), mag16);
            for (size_t k = 0u; k < 16u; ++k) {
                const uint32_t m = mags[k];
                if (m != 0u) {
                    const int64_t fc = (m <= 8192u) ? static_cast<int64_t>(logadd_ceil_q16[m]) : int64_t{1};
                    const int64_t ff = (m <= 8192u) ? static_cast<int64_t>(logadd_floor_q16[m]) : int64_t{0};
                    lo += (int64_t{65536} - fc);
                    hi += (int64_t{65536} - ff);
                }
            }
        }
    }

    alignas(32) int64_t dis_lanes[4];
    _mm256_store_si256(reinterpret_cast<__m256i *>(dis_lanes), dis_acc64);
    int64_t dis = dis_lanes[0] + dis_lanes[1] + dis_lanes[2] + dis_lanes[3];

    bobcat::verify_kern::scalar_score_obs_range(
        llrs_q8, template_bits_msb, i, count, logadd_floor_q16, logadd_ceil_q16, &lo, &hi, &dis, skip_idx != ~size_t{0});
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
    bobcat::BOBCAT_VERIFY_AVX2_NS::llr_accumulate_avx2_core(
        accum, frame_llr, glare_erasure_mask, len, confidence_weight);
}

static void llr_finalize_i8_impl(
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) noexcept {
    bobcat::BOBCAT_VERIFY_AVX2_NS::llr_finalize_i8_avx2_core(accum, out_llr, len);
}
