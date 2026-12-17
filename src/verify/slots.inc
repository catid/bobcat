void (*normalize_llr)(
    const void *src,
    size_t count,
    uint32_t op_mode,
    uint32_t param_u32,
    void *dst,
    uint32_t *out_clamped) noexcept;

void (*score_terms)(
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
    int64_t *out_aux_q8) noexcept;
