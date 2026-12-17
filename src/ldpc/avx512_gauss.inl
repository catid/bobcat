uint32_t gauss_jordan_rref_256(
    uint32_t k_rows,
    uint32_t n_cols,
    const uint16_t *col_order,
    uint64_t *rows_4w,
    uint16_t *piv_cols_out,
    uint16_t *nonpiv_cols_out) noexcept {
    uint32_t piv = 0u;
    uint32_t nonpiv = 0u;
    for (uint32_t c_idx = 0u; c_idx < n_cols; ++c_idx) {
        const uint16_t col = col_order[c_idx];
        if (piv >= k_rows) {
            nonpiv_cols_out[nonpiv++] = col;
            continue;
        }
        const uint32_t w = static_cast<uint32_t>(col) >> 6u;
        const uint32_t b = static_cast<uint32_t>(col) & 63u;
        const uint64_t bit_mask = uint64_t{1} << b;

        uint32_t p_row = k_rows;
        for (uint32_t r = piv; r < k_rows; ++r) {
            if ((rows_4w[4u * r + w] & bit_mask) != 0ULL) {
                p_row = r;
                break;
            }
        }
        if (p_row == k_rows) {
            nonpiv_cols_out[nonpiv++] = col;
            continue;
        }
        if (p_row != piv) {
            const __m256i a = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * piv));
            const __m256i c = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * p_row));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(rows_4w + 4u * piv), c);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(rows_4w + 4u * p_row), a);
        }
        const __m256i vp = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * piv));
        const __m512i zp = _mm512_broadcast_i64x4(vp);
        rows_4w[4u * piv + w] ^= bit_mask; // temporarily clear pivot bit so row piv is skipped without branching!

        uint32_t r = 0u;
        for (; r + 2u <= k_rows; r += 2u) {
            const uint64_t w0 = rows_4w[4u * r + w];
            const uint64_t w1 = rows_4w[4u * (r + 1u) + w];
            if (((w0 | w1) & bit_mask) != 0ULL) {
                const __mmask16 km = static_cast<__mmask16>(
                    (((w0 & bit_mask) != 0ULL) ? 0x00FFu : 0u) |
                    (((w1 & bit_mask) != 0ULL) ? 0xFF00u : 0u));
                const __m512i zr = _mm512_loadu_si512(reinterpret_cast<const void *>(rows_4w + 4u * r));
                _mm512_storeu_si512(
                    reinterpret_cast<void *>(rows_4w + 4u * r),
                    _mm512_mask_xor_epi32(zr, km, zr, zp));
            }
        }
        if (r < k_rows && (rows_4w[4u * r + w] & bit_mask) != 0ULL) {
            const __m256i vr = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * r));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(rows_4w + 4u * r), _mm256_xor_si256(vr, vp));
        }
        rows_4w[4u * piv + w] |= bit_mask;
        piv_cols_out[piv++] = col;
    }
    return piv;
}

