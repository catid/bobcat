static void normalize_llr_impl(
    const void *src,
    size_t count,
    uint32_t op_mode,
    uint32_t param_u32,
    void *dst,
    uint32_t *out_clamped) noexcept {
    uint32_t clamped = 0u;
    bobcat::verify_kern::scalar_normalize_range(src, 0u, count, op_mode, param_u32, dst, &clamped);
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
    int64_t lo = 0;
    int64_t hi = 0;
    int64_t dis = 0;
    bobcat::verify_kern::scalar_score_obs_range(
        llrs_q8, template_bits_msb, 0u, count, logadd_floor_q16, logadd_ceil_q16, &lo, &hi, &dis, skip_idx != ~size_t{0});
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
    bobcat::verify_kern::scalar_llr_accumulate_range(
        accum, frame_llr, glare_erasure_mask, 0u, len, confidence_weight);
}

static void llr_finalize_i8_impl(
    const int16_t *accum,
    int8_t *out_llr,
    size_t len) noexcept {
    const uint32_t max_abs = bobcat::verify_kern::scalar_llr_max_abs_range(accum, 0u, len, 0u);
    const uint32_t mult_q15 = (max_abs > 127u)
        ? ((uint32_t{127} * uint32_t{32768} + (max_abs >> 1u)) / max_abs)
        : 32768u;
    bobcat::verify_kern::scalar_llr_finalize_range(accum, out_llr, 0u, len, max_abs, mult_q15);
}
