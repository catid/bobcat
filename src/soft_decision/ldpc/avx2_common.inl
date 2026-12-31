/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared AVX2 internal anonymous-namespace kernel bodies for M3-A LDPC_HF
 * Included ONLY inside namespace k_<tier> { namespace { ... } }!
 */

alignas(32) static constexpr uint16_t kLaneIdx16[16] = {
    0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u
};

static inline void init_segment_avx2(
    const int16_t *llrs_q8,
    uint32_t w_start,
    uint32_t count,
    uint32_t v_offset,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    const __m256i v_min_clamp = _mm256_set1_epi16(-32767);
    const __m256i v_4096      = _mm256_set1_epi16(4096);
    const __m256i v_15        = _mm256_set1_epi16(15);
    const __m256i v_1         = _mm256_set1_epi16(1);
    const __m256i v_127       = _mm256_set1_epi16(127);

    uint32_t i = 0u;
    for (; i + 16u <= count; i += 16u) {
        const uint32_t w = w_start + i;
        const uint32_t v = w + v_offset;
        const __m256i x  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(llrs_q8 + w));
        const __m256i u  = _mm256_abs_epi16(_mm256_max_epi16(x, v_min_clamp));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(chan_abs_q8 + v), u);

        const __m256i neg = _mm256_srai_epi16(x, 15);
        const __m256i uc  = _mm256_min_epi16(u, v_4096);
        const __m256i q   = _mm256_and_si256(_mm256_srli_epi16(uc, 5), v_1);
        __m256i m = _mm256_min_epi16(_mm256_srli_epi16(_mm256_add_epi16(_mm256_add_epi16(uc, v_15), q), 5), v_127);
        m = _mm256_sub_epi16(_mm256_xor_si256(m, neg), neg);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(var_tot + v), m);

        const __m128i pk = _mm_packs_epi16(_mm256_castsi256_si128(neg), _mm256_extracti128_si256(neg, 1));
        const uint64_t mask16 = static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(pk)));
        const uint32_t word_idx = v >> 6u;
        const uint32_t bit_off  = v & 63u;
        chan_hard_words[word_idx] |= (mask16 << bit_off);
        if (bit_off > 48u) {
            chan_hard_words[word_idx + 1u] |= (mask16 >> (64u - bit_off));
        }
    }
    for (; i < count; ++i) {
        const uint32_t w = w_start + i;
        scalar_init_var_totals_one(llrs_q8[w], w + v_offset, var_tot, chan_hard_words, chan_abs_q8);
    }
}

void init_var_totals_q8(
    const int16_t *llrs_q8,
    uint32_t n_wire,
    uint32_t s_sent,
    uint32_t k_parent,
    uint32_t n_parent,
    int16_t *var_tot,
    uint64_t *chan_hard_words,
    uint16_t *chan_abs_q8) noexcept {
    const uint32_t num_words = (n_parent + 63u) >> 6u;
    for (uint32_t w = 0u; w < num_words; ++w) {
        chan_hard_words[w] = 0ULL;
    }
    init_segment_avx2(llrs_q8, 0u, s_sent, 0u, var_tot, chan_hard_words, chan_abs_q8);
    for (uint32_t v = s_sent; v < k_parent; ++v) {
        var_tot[v] = -16384;
        chan_abs_q8[v] = 0u;
        chan_hard_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
    }
    init_segment_avx2(
        llrs_q8, s_sent, n_wire - s_sent, k_parent - s_sent, var_tot, chan_hard_words, chan_abs_q8);
}

alignas(32) static constexpr uint16_t kTailInf2000[17][16] = {
    {2000,2000,2000,2000,2000,2000,2000,2000, 2000,2000,2000,2000,2000,2000,2000,2000},
    {0,   2000,2000,2000,2000,2000,2000,2000, 2000,2000,2000,2000,2000,2000,2000,2000},
    {0,0,      2000,2000,2000,2000,2000,2000, 2000,2000,2000,2000,2000,2000,2000,2000},
    {0,0,0,         2000,2000,2000,2000,2000, 2000,2000,2000,2000,2000,2000,2000,2000},
    {0,0,0,0,            2000,2000,2000,2000, 2000,2000,2000,2000,2000,2000,2000,2000},
    {0,0,0,0,0,               2000,2000,2000, 2000,2000,2000,2000,2000,2000,2000,2000},
    {0,0,0,0,0,0,                  2000,2000, 2000,2000,2000,2000,2000,2000,2000,2000},
    {0,0,0,0,0,0,0,                     2000, 2000,2000,2000,2000,2000,2000,2000,2000},
    {0,0,0,0,0,0,0,0,                         2000,2000,2000,2000,2000,2000,2000,2000},
    {0,0,0,0,0,0,0,0, 0,                           2000,2000,2000,2000,2000,2000,2000},
    {0,0,0,0,0,0,0,0, 0,0,                              2000,2000,2000,2000,2000,2000},
    {0,0,0,0,0,0,0,0, 0,0,0,                                 2000,2000,2000,2000,2000},
    {0,0,0,0,0,0,0,0, 0,0,0,0,                                    2000,2000,2000,2000},
    {0,0,0,0,0,0,0,0, 0,0,0,0,0,                                       2000,2000,2000},
    {0,0,0,0,0,0,0,0, 0,0,0,0,0,0,                                          2000,2000},
    {0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,                                             2000},
    {0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0},
};

alignas(32) static constexpr uint16_t kActiveMask16[17][16] = {
    {0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0,0,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0},
    {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF, 0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF},
};

alignas(16) static constexpr uint64_t kHiColMask[5] = {
    0ULL,
    0x000000000000FFFFULL,
    0x00000000FFFFFFFFULL,
    0x0000FFFFFFFFFFFFULL,
    0xFFFFFFFFFFFFFFFFULL,
};

alignas(16) static constexpr uint8_t kSwapAdj16[16] = {
    2,3, 0,1, 6,7, 4,5, 10,11, 8,9, 14,15, 12,13
};

template <bool Scale7>
static inline void bp_layered_sweep_impl(
    uint32_t m_rows,
    const uint32_t * __restrict__ row_offsets,
    const uint16_t * __restrict__ check_cols,
    uint32_t scale_num,
    int16_t * __restrict__ var_tot,
    int8_t * __restrict__ edge_msg,
    int16_t * __restrict__ row_scratch) noexcept {
    const __m128i u127_8   = _mm_set1_epi16(127);
    const __m128i u7_8     = _mm_set1_epi16(7);
    const __m128i v_sc8    = _mm_set1_epi16(static_cast<int16_t>(scale_num));
    const __m128i sw_adj16 = _mm_load_si128(reinterpret_cast<const __m128i *>(kSwapAdj16));
    const __m128i z128     = _mm_setzero_si128();

    const __m256i u127_16  = _mm256_set1_epi16(127);
    const __m256i u7_16    = _mm256_set1_epi16(7);
    const __m256i v_sc16   = _mm256_set1_epi16(static_cast<int16_t>(scale_num));
    const __m256i sw_adj32 = _mm256_broadcastsi128_si256(sw_adj16);

    uint32_t e0 = row_offsets[0];
    for (uint32_t r = 0u; r < m_rows; ++r) {
        const uint32_t e1 = row_offsets[r + 1u];
        const uint32_t deg = e1 - e0;
        if (BOBCAT_LIKELY((deg | 1u) == 7u)) {
            // Ultra-hot deg in {6, 7} fastpath (100% of FT8, MSK80, MSK90; >95% of FST101, FST74, HRA):
            // 7 loads (no lane 7), 7 stores (no lane 7), 0 kHiColMask lookup, 0 branch mispredicts!
            const uint16_t * __restrict__ cols = check_cols + e0;
            int8_t * __restrict__ msgs = edge_msg + e0;
            const uint32_t is7 = deg - 6u; // 0 for deg=6, 1 for deg=7
            const uint32_t c0  = cols[0];
            const uint32_t c1  = cols[1];
            const uint32_t c2  = cols[2];
            const uint32_t c3  = cols[3];
            const uint32_t c4  = cols[4];
            const uint32_t c5  = cols[5];
            const uint32_t c6  = cols[5u + is7];

            const __m128i v_prev = _mm_cvtepi8_epi16(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(msgs)));

            __m128i p01 = _mm_insert_epi16(z128, var_tot[c0], 0);
            __m128i p23 = _mm_insert_epi16(z128, var_tot[c2], 0);
            __m128i p45 = _mm_insert_epi16(z128, var_tot[c4], 0);
            __m128i p67 = _mm_insert_epi16(z128, var_tot[c6], 0);
            p01 = _mm_insert_epi16(p01, var_tot[c1], 1);
            p23 = _mm_insert_epi16(p23, var_tot[c3], 1);
            p45 = _mm_insert_epi16(p45, var_tot[c5], 1);
            const __m128i v_vt = _mm_unpacklo_epi64(_mm_unpacklo_epi32(p01, p23), _mm_unpacklo_epi32(p45, p67));

            const __m128i v_diff = _mm_sub_epi16(v_vt, v_prev);
            const __m128i v_act  = _mm_load_si128(reinterpret_cast<const __m128i *>(kActiveMask16[deg]));
            const __m128i v_neg  = _mm_and_si128(_mm_srai_epi16(v_diff, 15), v_act);
            const __m128i v_abs  = _mm_or_si128(
                _mm_min_epu16(_mm_abs_epi16(v_diff), u127_8),
                _mm_load_si128(reinterpret_cast<const __m128i *>(kTailInf2000[deg])));

            const __m128i np1 = _mm_xor_si128(v_neg, _mm_shuffle_epi32(v_neg, 0x4E));
            const __m128i np2 = _mm_xor_si128(np1, _mm_shuffle_epi32(np1, 0xB1));
            const __m128i v_tot_mask = _mm_xor_si128(np2, _mm_shuffle_epi8(np2, sw_adj16));

            const __m128i s1 = _mm_shuffle_epi8(v_abs, sw_adj16);
            const __m128i m2 = _mm_min_epu16(v_abs, s1);
            const __m128i q2 = _mm_shuffle_epi32(m2, 0xB1);
            const __m128i m4 = _mm_min_epu16(m2, q2);
            const __m128i q4 = _mm_shuffle_epi32(m4, 0x4E);
            const __m128i v_min_oth = _mm_min_epu16(_mm_min_epu16(s1, q2), q4);

            __m128i v_mag;
            if constexpr (Scale7) {
                v_mag = _mm_sub_epi16(v_min_oth, _mm_srli_epi16(_mm_add_epi16(v_min_oth, u7_8), 3));
            } else {
                v_mag = _mm_srli_epi16(_mm_mullo_epi16(v_min_oth, v_sc8), 3);
            }
            const __m128i v_oneg = _mm_xor_si128(v_neg, v_tot_mask);
            const __m128i v_new  = _mm_sub_epi16(_mm_xor_si128(v_mag, v_oneg), v_oneg);
            const __m128i v_tot  = _mm_add_epi16(v_diff, v_new);

            const uint64_t m_pk     = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_packs_epi16(v_new, v_new)));
            const uint32_t m_first4 = static_cast<uint32_t>(m_pk);
            const uint32_t m_last4  = static_cast<uint32_t>(m_pk >> ((2u + is7) * 8u));
            memcpy(msgs, &m_first4, 4u);
            memcpy(msgs + 2u + is7, &m_last4, 4u);

            const uint64_t t_lo = static_cast<uint64_t>(_mm_cvtsi128_si64(v_tot));
            const uint64_t t_hi = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_unpackhi_epi64(v_tot, v_tot)));
            var_tot[c0] = static_cast<int16_t>(t_lo);
            var_tot[c1] = static_cast<int16_t>(t_lo >> 16u);
            var_tot[c2] = static_cast<int16_t>(t_lo >> 32u);
            var_tot[c3] = static_cast<int16_t>(t_lo >> 48u);
            var_tot[c4] = static_cast<int16_t>(t_hi);
            var_tot[c5] = static_cast<int16_t>(t_hi >> 16u);
            *((is7 != 0u) ? (var_tot + c6) : row_scratch) = static_cast<int16_t>(t_hi >> 32u);
        } else if (BOBCAT_LIKELY(deg >= 4u && deg <= 8u)) {
            const uint16_t * __restrict__ cols = check_cols + e0;
            int8_t * __restrict__ msgs = edge_msg + e0;
            const uint32_t rem = deg - 4u;
            const uint64_t hmask = kHiColMask[rem];

            uint64_t c_hi_raw = 0ULL;
            memcpy(&c_hi_raw, cols + 4u, 8u);
            const uint64_t c_hi = c_hi_raw & hmask;

            const __m128i v_prev = _mm_cvtepi8_epi16(_mm_loadl_epi64(reinterpret_cast<const __m128i *>(msgs)));

            __m128i p01 = _mm_insert_epi16(z128, var_tot[cols[0]], 0);
            __m128i p23 = _mm_insert_epi16(z128, var_tot[cols[2]], 0);
            __m128i p45 = _mm_insert_epi16(z128, var_tot[static_cast<uint16_t>(c_hi)], 0);
            __m128i p67 = _mm_insert_epi16(z128, var_tot[static_cast<uint16_t>(c_hi >> 32u)], 0);
            p01 = _mm_insert_epi16(p01, var_tot[cols[1]], 1);
            p23 = _mm_insert_epi16(p23, var_tot[cols[3]], 1);
            p45 = _mm_insert_epi16(p45, var_tot[static_cast<uint16_t>(c_hi >> 16u)], 1);
            p67 = _mm_insert_epi16(p67, var_tot[static_cast<uint16_t>(c_hi >> 48u)], 1);
            const __m128i v_vt = _mm_unpacklo_epi64(_mm_unpacklo_epi32(p01, p23), _mm_unpacklo_epi32(p45, p67));

            const __m128i v_diff = _mm_sub_epi16(v_vt, v_prev);
            const __m128i v_act  = _mm_load_si128(reinterpret_cast<const __m128i *>(kActiveMask16[deg]));
            const __m128i v_neg  = _mm_and_si128(_mm_srai_epi16(v_diff, 15), v_act);
            const __m128i v_abs  = _mm_or_si128(
                _mm_min_epu16(_mm_abs_epi16(v_diff), u127_8),
                _mm_load_si128(reinterpret_cast<const __m128i *>(kTailInf2000[deg])));

            const __m128i np1 = _mm_xor_si128(v_neg, _mm_shuffle_epi32(v_neg, 0x4E));
            const __m128i np2 = _mm_xor_si128(np1, _mm_shuffle_epi32(np1, 0xB1));
            const __m128i v_tot_mask = _mm_xor_si128(np2, _mm_shuffle_epi8(np2, sw_adj16));

            const __m128i s1 = _mm_shuffle_epi8(v_abs, sw_adj16);
            const __m128i m2 = _mm_min_epu16(v_abs, s1);
            const __m128i q2 = _mm_shuffle_epi32(m2, 0xB1);
            const __m128i m4 = _mm_min_epu16(m2, q2);
            const __m128i q4 = _mm_shuffle_epi32(m4, 0x4E);
            const __m128i v_min_oth = _mm_min_epu16(_mm_min_epu16(s1, q2), q4);

            __m128i v_mag;
            if constexpr (Scale7) {
                v_mag = _mm_sub_epi16(v_min_oth, _mm_srli_epi16(_mm_add_epi16(v_min_oth, u7_8), 3));
            } else {
                v_mag = _mm_srli_epi16(_mm_mullo_epi16(v_min_oth, v_sc8), 3);
            }
            const __m128i v_oneg = _mm_xor_si128(v_neg, v_tot_mask);
            const __m128i v_new  = _mm_sub_epi16(_mm_xor_si128(v_mag, v_oneg), v_oneg);
            const __m128i v_tot  = _mm_add_epi16(v_diff, v_new);

            const uint64_t m_pk     = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_packs_epi16(v_new, v_new)));
            const uint32_t m_first4 = static_cast<uint32_t>(m_pk);
            const uint32_t m_last4  = static_cast<uint32_t>(m_pk >> (rem * 8u));
            memcpy(msgs, &m_first4, 4u);
            memcpy(msgs + rem, &m_last4, 4u);

            const uint64_t t_lo = static_cast<uint64_t>(_mm_cvtsi128_si64(v_tot));
            const uint64_t t_hi = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_unpackhi_epi64(v_tot, v_tot)));
            var_tot[cols[0]] = static_cast<int16_t>(t_lo);
            var_tot[cols[1]] = static_cast<int16_t>(t_lo >> 16u);
            var_tot[cols[2]] = static_cast<int16_t>(t_lo >> 32u);
            var_tot[cols[3]] = static_cast<int16_t>(t_lo >> 48u);
            *((rem > 0u) ? (var_tot + static_cast<uint16_t>(c_hi))        : (row_scratch + 0)) = static_cast<int16_t>(t_hi);
            *((rem > 1u) ? (var_tot + static_cast<uint16_t>(c_hi >> 16u)) : (row_scratch + 1)) = static_cast<int16_t>(t_hi >> 16u);
            *((rem > 2u) ? (var_tot + static_cast<uint16_t>(c_hi >> 32u)) : (row_scratch + 2)) = static_cast<int16_t>(t_hi >> 32u);
            *((rem > 3u) ? (var_tot + static_cast<uint16_t>(c_hi >> 48u)) : (row_scratch + 3)) = static_cast<int16_t>(t_hi >> 48u);
        } else if (BOBCAT_LIKELY(deg == 9u)) {
            // Dedicated deg == 9 fastpath (100% of CCSDS TC128, TC256, TC512 rows: 9 loads, 9 stores, 0 cmovs!)
            const uint16_t * __restrict__ cols = check_cols + e0;
            int8_t * __restrict__ msgs = edge_msg + e0;
            const uint32_t c0 = cols[0], c1 = cols[1], c2 = cols[2], c3 = cols[3];
            const uint32_t c4 = cols[4], c5 = cols[5], c6 = cols[6], c7 = cols[7], c8 = cols[8];

            const __m256i v_prev = _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(msgs)));

            __m128i p01 = _mm_insert_epi16(z128, var_tot[c0], 0);
            __m128i p23 = _mm_insert_epi16(z128, var_tot[c2], 0);
            __m128i p45 = _mm_insert_epi16(z128, var_tot[c4], 0);
            __m128i p67 = _mm_insert_epi16(z128, var_tot[c6], 0);
            __m128i vt1 = _mm_insert_epi16(z128, var_tot[c8], 0);
            p01 = _mm_insert_epi16(p01, var_tot[c1], 1);
            p23 = _mm_insert_epi16(p23, var_tot[c3], 1);
            p45 = _mm_insert_epi16(p45, var_tot[c5], 1);
            p67 = _mm_insert_epi16(p67, var_tot[c7], 1);

            const __m128i vt0  = _mm_unpacklo_epi64(_mm_unpacklo_epi32(p01, p23), _mm_unpacklo_epi32(p45, p67));
            const __m256i v_vt = _mm256_inserti128_si256(_mm256_castsi128_si256(vt0), vt1, 1);

            const __m256i v_diff = _mm256_sub_epi16(v_vt, v_prev);
            const __m256i v_act  = _mm256_load_si256(reinterpret_cast<const __m256i *>(kActiveMask16[9]));
            const __m256i v_neg  = _mm256_and_si256(_mm256_srai_epi16(v_diff, 15), v_act);
            const __m256i v_abs  = _mm256_or_si256(
                _mm256_min_epu16(_mm256_abs_epi16(v_diff), u127_16),
                _mm256_load_si256(reinterpret_cast<const __m256i *>(kTailInf2000[9])));

            const __m128i nh  = _mm_xor_si128(_mm256_castsi256_si128(v_neg), _mm256_extracti128_si256(v_neg, 1));
            const __m128i np1 = _mm_xor_si128(nh, _mm_shuffle_epi32(nh, 0x4E));
            const __m128i np2 = _mm_xor_si128(np1, _mm_shuffle_epi32(np1, 0xB1));
            const __m128i tm128 = _mm_xor_si128(np2, _mm_shuffle_epi8(np2, sw_adj16));
            const __m256i v_tot_mask = _mm256_broadcastsi128_si256(tm128);

            const __m256i s1 = _mm256_shuffle_epi8(v_abs, sw_adj32);
            const __m256i m2 = _mm256_min_epu16(v_abs, s1);
            const __m256i q2 = _mm256_shuffle_epi32(m2, 0xB1);
            const __m256i m4 = _mm256_min_epu16(m2, q2);
            const __m256i q4 = _mm256_shuffle_epi32(m4, 0x4E);
            const __m256i m8 = _mm256_min_epu16(m4, q4);
            const __m256i q8 = _mm256_permute2x128_si256(m8, m8, 0x01);
            const __m256i v_min_oth = _mm256_min_epu16(_mm256_min_epu16(s1, q2), _mm256_min_epu16(q4, q8));

            __m256i v_mag;
            if constexpr (Scale7) {
                v_mag = _mm256_sub_epi16(v_min_oth, _mm256_srli_epi16(_mm256_add_epi16(v_min_oth, u7_16), 3));
            } else if (BOBCAT_LIKELY(scale_num == 6u)) {
                v_mag = _mm256_sub_epi16(v_min_oth, _mm256_srli_epi16(_mm256_add_epi16(v_min_oth, _mm256_set1_epi16(3)), 2));
            } else {
                v_mag = _mm256_srli_epi16(_mm256_mullo_epi16(v_min_oth, v_sc16), 3);
            }
            const __m256i v_oneg = _mm256_xor_si256(v_neg, v_tot_mask);
            const __m256i v_new  = _mm256_sub_epi16(_mm256_xor_si256(v_mag, v_oneg), v_oneg);
            const __m256i v_tot  = _mm256_add_epi16(v_diff, v_new);

            const __m128i vt_out0 = _mm256_castsi256_si128(v_tot);
            const __m128i vt_out1 = _mm256_extracti128_si256(v_tot, 1);
            const __m128i pk_msg  = _mm_packs_epi16(_mm256_castsi256_si128(v_new), _mm256_extracti128_si256(v_new, 1));
            _mm_storel_epi64(reinterpret_cast<__m128i *>(msgs), pk_msg);
            msgs[8] = static_cast<int8_t>(_mm_extract_epi16(pk_msg, 4));

            const uint64_t t0 = static_cast<uint64_t>(_mm_cvtsi128_si64(vt_out0));
            const uint64_t t1 = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_unpackhi_epi64(vt_out0, vt_out0)));
            var_tot[c0] = static_cast<int16_t>(t0);
            var_tot[c1] = static_cast<int16_t>(t0 >> 16u);
            var_tot[c2] = static_cast<int16_t>(t0 >> 32u);
            var_tot[c3] = static_cast<int16_t>(t0 >> 48u);
            var_tot[c4] = static_cast<int16_t>(t1);
            var_tot[c5] = static_cast<int16_t>(t1 >> 16u);
            var_tot[c6] = static_cast<int16_t>(t1 >> 32u);
            var_tot[c7] = static_cast<int16_t>(t1 >> 48u);
            var_tot[c8] = static_cast<int16_t>(_mm_extract_epi16(vt_out1, 0));
        } else if (BOBCAT_LIKELY(deg >= 10u && deg <= 16u)) {
            const uint16_t * __restrict__ cols = check_cols + e0;
            int8_t * __restrict__ msgs = edge_msg + e0;
            const uint32_t rem = deg - 8u;

            uint64_t c8b_raw = 0ULL, ccf_raw = 0ULL;
            memcpy(&c8b_raw, cols + 8u, 8u);
            memcpy(&ccf_raw, cols + 12u, 8u);
            const uint64_t c8b = c8b_raw & kHiColMask[(rem < 4u) ? rem : 4u];
            const uint64_t ccf = ccf_raw & kHiColMask[(rem > 4u) ? (rem - 4u) : 0u];

            const __m256i v_prev = _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(msgs)));

            __m128i p01 = _mm_insert_epi16(z128, var_tot[cols[0]], 0);
            __m128i p23 = _mm_insert_epi16(z128, var_tot[cols[2]], 0);
            __m128i p45 = _mm_insert_epi16(z128, var_tot[cols[4]], 0);
            __m128i p67 = _mm_insert_epi16(z128, var_tot[cols[6]], 0);
            p01 = _mm_insert_epi16(p01, var_tot[cols[1]], 1);
            p23 = _mm_insert_epi16(p23, var_tot[cols[3]], 1);
            p45 = _mm_insert_epi16(p45, var_tot[cols[5]], 1);
            p67 = _mm_insert_epi16(p67, var_tot[cols[7]], 1);

            __m128i p89 = _mm_insert_epi16(z128, var_tot[static_cast<uint16_t>(c8b)], 0);
            __m128i pab = _mm_insert_epi16(z128, var_tot[static_cast<uint16_t>(c8b >> 32u)], 0);
            __m128i pcd = _mm_insert_epi16(z128, var_tot[static_cast<uint16_t>(ccf)], 0);
            __m128i pef = _mm_insert_epi16(z128, var_tot[static_cast<uint16_t>(ccf >> 32u)], 0);
            p89 = _mm_insert_epi16(p89, var_tot[static_cast<uint16_t>(c8b >> 16u)], 1);
            pab = _mm_insert_epi16(pab, var_tot[static_cast<uint16_t>(c8b >> 48u)], 1);
            pcd = _mm_insert_epi16(pcd, var_tot[static_cast<uint16_t>(ccf >> 16u)], 1);
            pef = _mm_insert_epi16(pef, var_tot[static_cast<uint16_t>(ccf >> 48u)], 1);

            const __m128i vt0  = _mm_unpacklo_epi64(_mm_unpacklo_epi32(p01, p23), _mm_unpacklo_epi32(p45, p67));
            const __m128i vt1  = _mm_unpacklo_epi64(_mm_unpacklo_epi32(p89, pab), _mm_unpacklo_epi32(pcd, pef));
            const __m256i v_vt = _mm256_inserti128_si256(_mm256_castsi128_si256(vt0), vt1, 1);

            const __m256i v_diff = _mm256_sub_epi16(v_vt, v_prev);
            const __m256i v_act  = _mm256_load_si256(reinterpret_cast<const __m256i *>(kActiveMask16[deg]));
            const __m256i v_neg  = _mm256_and_si256(_mm256_srai_epi16(v_diff, 15), v_act);
            const __m256i v_abs  = _mm256_or_si256(
                _mm256_min_epu16(_mm256_abs_epi16(v_diff), u127_16),
                _mm256_load_si256(reinterpret_cast<const __m256i *>(kTailInf2000[deg])));

            const __m128i nh  = _mm_xor_si128(_mm256_castsi256_si128(v_neg), _mm256_extracti128_si256(v_neg, 1));
            const __m128i np1 = _mm_xor_si128(nh, _mm_shuffle_epi32(nh, 0x4E));
            const __m128i np2 = _mm_xor_si128(np1, _mm_shuffle_epi32(np1, 0xB1));
            const __m128i tm128 = _mm_xor_si128(np2, _mm_shuffle_epi8(np2, sw_adj16));
            const __m256i v_tot_mask = _mm256_broadcastsi128_si256(tm128);

            const __m256i s1 = _mm256_shuffle_epi8(v_abs, sw_adj32);
            const __m256i m2 = _mm256_min_epu16(v_abs, s1);
            const __m256i q2 = _mm256_shuffle_epi32(m2, 0xB1);
            const __m256i m4 = _mm256_min_epu16(m2, q2);
            const __m256i q4 = _mm256_shuffle_epi32(m4, 0x4E);
            const __m256i m8 = _mm256_min_epu16(m4, q4);
            const __m256i q8 = _mm256_permute2x128_si256(m8, m8, 0x01);
            const __m256i v_min_oth = _mm256_min_epu16(_mm256_min_epu16(s1, q2), _mm256_min_epu16(q4, q8));

            __m256i v_mag;
            if constexpr (Scale7) {
                v_mag = _mm256_sub_epi16(v_min_oth, _mm256_srli_epi16(_mm256_add_epi16(v_min_oth, u7_16), 3));
            } else {
                v_mag = _mm256_srli_epi16(_mm256_mullo_epi16(v_min_oth, v_sc16), 3);
            }
            const __m256i v_oneg = _mm256_xor_si256(v_neg, v_tot_mask);
            const __m256i v_new  = _mm256_sub_epi16(_mm256_xor_si256(v_mag, v_oneg), v_oneg);
            const __m256i v_tot  = _mm256_add_epi16(v_diff, v_new);

            const __m128i vt_out0 = _mm256_castsi256_si128(v_tot);
            const __m128i vt_out1 = _mm256_extracti128_si256(v_tot, 1);
            const __m128i pk_msg  = _mm_packs_epi16(_mm256_castsi256_si128(v_new), _mm256_extracti128_si256(v_new, 1));
            const uint64_t m_first8 = static_cast<uint64_t>(_mm_cvtsi128_si64(pk_msg));
            const uint64_t m_hi8    = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_unpackhi_epi64(pk_msg, pk_msg)));
            const uint32_t sh8      = rem * 8u;
            const uint64_t m_last8  = (rem == 8u) ? m_hi8 : ((m_first8 >> sh8) | (m_hi8 << (64u - sh8)));
            memcpy(msgs, &m_first8, 8u);
            memcpy(msgs + rem, &m_last8, 8u);

            const uint64_t t0 = static_cast<uint64_t>(_mm_cvtsi128_si64(vt_out0));
            const uint64_t t1 = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_unpackhi_epi64(vt_out0, vt_out0)));
            const uint64_t t2 = static_cast<uint64_t>(_mm_cvtsi128_si64(vt_out1));
            const uint64_t t3 = static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_unpackhi_epi64(vt_out1, vt_out1)));
            var_tot[cols[0]] = static_cast<int16_t>(t0);
            var_tot[cols[1]] = static_cast<int16_t>(t0 >> 16u);
            var_tot[cols[2]] = static_cast<int16_t>(t0 >> 32u);
            var_tot[cols[3]] = static_cast<int16_t>(t0 >> 48u);
            var_tot[cols[4]] = static_cast<int16_t>(t1);
            var_tot[cols[5]] = static_cast<int16_t>(t1 >> 16u);
            var_tot[cols[6]] = static_cast<int16_t>(t1 >> 32u);
            var_tot[cols[7]] = static_cast<int16_t>(t1 >> 48u);
            var_tot[static_cast<uint16_t>(c8b)] = static_cast<int16_t>(t2);
            *((rem > 1u) ? (var_tot + static_cast<uint16_t>(c8b >> 16u)) : (row_scratch + 1)) = static_cast<int16_t>(t2 >> 16u);
            *((rem > 2u) ? (var_tot + static_cast<uint16_t>(c8b >> 32u)) : (row_scratch + 2)) = static_cast<int16_t>(t2 >> 32u);
            *((rem > 3u) ? (var_tot + static_cast<uint16_t>(c8b >> 48u)) : (row_scratch + 3)) = static_cast<int16_t>(t2 >> 48u);
            *((rem > 4u) ? (var_tot + static_cast<uint16_t>(ccf))        : (row_scratch + 4)) = static_cast<int16_t>(t3);
            *((rem > 5u) ? (var_tot + static_cast<uint16_t>(ccf >> 16u)) : (row_scratch + 5)) = static_cast<int16_t>(t3 >> 16u);
            *((rem > 6u) ? (var_tot + static_cast<uint16_t>(ccf >> 32u)) : (row_scratch + 6)) = static_cast<int16_t>(t3 >> 32u);
            *((rem > 7u) ? (var_tot + static_cast<uint16_t>(ccf >> 48u)) : (row_scratch + 7)) = static_cast<int16_t>(t3 >> 48u);
        } else {
            scalar_bp_layered_sweep(1u, row_offsets + r, check_cols, scale_num, var_tot, edge_msg, row_scratch);
        }
        e0 = e1;
    }
}

void bp_layered_sweep(
    uint32_t m_rows,
    const uint32_t * __restrict__ row_offsets,
    const uint16_t * __restrict__ check_cols,
    uint32_t scale_num,
    int16_t * __restrict__ var_tot,
    int8_t * __restrict__ edge_msg,
    int16_t * __restrict__ row_scratch) noexcept {
    if (BOBCAT_LIKELY(scale_num == 7u)) {
        bp_layered_sweep_impl<true>(m_rows, row_offsets, check_cols, 7u, var_tot, edge_msg, row_scratch);
    } else {
        bp_layered_sweep_impl<false>(m_rows, row_offsets, check_cols, scale_num, var_tot, edge_msg, row_scratch);
    }
}

uint32_t slice_and_check_syndrome(
    uint32_t n_parent,
    uint32_t s_sent,
    uint32_t k_parent,
    uint32_t m_rows,
    const uint32_t *row_offsets,
    const uint16_t *check_cols,
    const int16_t *var_tot,
    uint8_t *hard_bits,
    uint64_t *cw_words) noexcept {
    for (uint32_t r = 0u; r < m_rows; ++r) {
        int16_t acc = 0;
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            acc = static_cast<int16_t>(acc ^ var_tot[check_cols[e]]);
        }
        if (acc < 0) {
            return 0u;
        }
    }
    const uint32_t num_words = (n_parent + 63u) >> 6u;
    for (uint32_t w = 0u; w < num_words; ++w) {
        cw_words[w] = 0ULL;
    }
    const __m128i v_one8 = _mm_set1_epi8(1);
    uint32_t v = 0u;
    for (; v + 16u <= n_parent; v += 16u) {
        const __m256i vt = _mm256_srai_epi16(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(var_tot + v)), 15);
        const __m128i pk = _mm_packs_epi16(_mm256_castsi256_si128(vt), _mm256_extracti128_si256(vt, 1));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(hard_bits + v), _mm_and_si128(pk, v_one8));
        const uint64_t m16 = static_cast<uint64_t>(static_cast<uint32_t>(_mm_movemask_epi8(pk)));
        cw_words[v >> 6u] |= (m16 << (v & 63u));
    }
    for (; v < n_parent; ++v) {
        const uint8_t bit = static_cast<uint8_t>(var_tot[v] < 0 ? 1u : 0u);
        hard_bits[v] = bit;
        if (bit != 0u) {
            cw_words[v >> 6u] |= (uint64_t{1} << (v & 63u));
        }
    }
    uint32_t shortened_changed = 0u;
    for (uint32_t sv = s_sent; sv < k_parent; ++sv) {
        shortened_changed |= static_cast<uint32_t>(hard_bits[sv] ^ 1u);
        hard_bits[sv] = 1u;
        cw_words[sv >> 6u] |= (uint64_t{1} << (sv & 63u));
    }
    // Pre-check above already verified all m_rows parity equations on var_tot sign bits;
    // when no shortened bit changed value, a second syndrome pass is 100% redundant.
    if (BOBCAT_LIKELY(shortened_changed == 0u)) {
        return 1u;
    }
    for (uint32_t r = 0u; r < m_rows; ++r) {
        uint8_t acc = 0u;
        const uint32_t e0 = row_offsets[r];
        const uint32_t e1 = row_offsets[r + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            acc ^= hard_bits[check_cols[e]];
        }
        if (acc != 0u) {
            return 0u;
        }
    }
    return 1u;
}

#if !defined(BOBCAT_LDPC_USE_ZMM_GAUSS)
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
        rows_4w[4u * piv + w] ^= bit_mask;
        for (uint32_t r = 0u; r < k_rows; ++r) {
            if ((rows_4w[4u * r + w] & bit_mask) != 0ULL) {
                const __m256i vr = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * r));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(rows_4w + 4u * r), _mm256_xor_si256(vr, vp));
            }
        }
        rows_4w[4u * piv + w] |= bit_mask;
        piv_cols_out[piv++] = col;
    }
    return piv;
}

#endif

void tep_score_batch16(
    const uint64_t * __restrict__ batch_words,
    uint32_t num_words,
    const uint8_t * __restrict__ lut_lo,
    const uint8_t * __restrict__ lut_mid,
    const uint8_t * __restrict__ lut_top,
    const uint32_t * __restrict__ batch_piv_dis,
    uint8_t * __restrict__ xpose_scratch,
    uint32_t * __restrict__ out_dis_q8) noexcept {
    (void)xpose_scratch;
    const __m128i mask0f   = _mm_set1_epi8(0x0F);
    const __m256i z256     = _mm256_setzero_si256();
    __m256i acc_lo_0_7     = z256;
    __m256i acc_lo_8_15    = z256;
    __m256i acc_mid_0_7    = z256;
    __m256i acc_mid_8_15   = z256;
    __m256i acc_top256     = z256;

    auto score_bv = [&](__m128i bv, uint32_t off) noexcept {
        const __m128i nib0   = _mm_and_si128(bv, mask0f);
        const __m128i nib1   = _mm_and_si128(_mm_srli_epi16(bv, 4), mask0f);
        const __m256i nib256 = _mm256_inserti128_si256(_mm256_castsi128_si256(nib0), nib1, 1);

        const __m256i lo256 = _mm256_shuffle_epi8(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lut_lo + off)), nib256);
        acc_lo_0_7  = _mm256_add_epi16(acc_lo_0_7,  _mm256_unpacklo_epi8(lo256, z256));
        acc_lo_8_15 = _mm256_add_epi16(acc_lo_8_15, _mm256_unpackhi_epi8(lo256, z256));

        const __m256i md256 = _mm256_shuffle_epi8(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lut_mid + off)), nib256);
        acc_mid_0_7  = _mm256_add_epi16(acc_mid_0_7,  _mm256_unpacklo_epi8(md256, z256));
        acc_mid_8_15 = _mm256_add_epi16(acc_mid_8_15, _mm256_unpackhi_epi8(md256, z256));

        const __m256i tp256 = _mm256_shuffle_epi8(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(lut_top + off)), nib256);
        acc_top256 = _mm256_add_epi8(acc_top256, tp256);
    };

    for (uint32_t w = 0u; w < num_words; ++w) {
        const uint64_t * __restrict__ w16 = batch_words + w * 16u;
        const uint32_t base_off = w * 256u;

        const __m128i r0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 +  0));
        const __m128i r1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 +  2));
        const __m128i p0 = _mm_unpacklo_epi8(r0, _mm_unpackhi_epi64(r0, r0));
        const __m128i p1 = _mm_unpacklo_epi8(r1, _mm_unpackhi_epi64(r1, r1));
        const __m128i q0_lo = _mm_unpacklo_epi16(p0, p1);
        const __m128i q0_hi = _mm_unpackhi_epi16(p0, p1);

        const __m128i r2 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 +  4));
        const __m128i r3 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 +  6));
        const __m128i p2 = _mm_unpacklo_epi8(r2, _mm_unpackhi_epi64(r2, r2));
        const __m128i p3 = _mm_unpacklo_epi8(r3, _mm_unpackhi_epi64(r3, r3));
        const __m128i q1_lo = _mm_unpacklo_epi16(p2, p3);
        const __m128i q1_hi = _mm_unpackhi_epi16(p2, p3);

        const __m128i r4 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 +  8));
        const __m128i r5 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 10));
        const __m128i p4 = _mm_unpacklo_epi8(r4, _mm_unpackhi_epi64(r4, r4));
        const __m128i p5 = _mm_unpacklo_epi8(r5, _mm_unpackhi_epi64(r5, r5));
        const __m128i q2_lo = _mm_unpacklo_epi16(p4, p5);
        const __m128i q2_hi = _mm_unpackhi_epi16(p4, p5);

        const __m128i r6 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 12));
        const __m128i r7 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(w16 + 14));
        const __m128i p6 = _mm_unpacklo_epi8(r6, _mm_unpackhi_epi64(r6, r6));
        const __m128i p7 = _mm_unpacklo_epi8(r7, _mm_unpackhi_epi64(r7, r7));
        const __m128i q3_lo = _mm_unpacklo_epi16(p6, p7);
        const __m128i q3_hi = _mm_unpackhi_epi16(p6, p7);

        const __m128i s0_01 = _mm_unpacklo_epi32(q0_lo, q1_lo);
        const __m128i s0_23 = _mm_unpackhi_epi32(q0_lo, q1_lo);
        const __m128i s1_01 = _mm_unpacklo_epi32(q2_lo, q3_lo);
        const __m128i s1_23 = _mm_unpackhi_epi32(q2_lo, q3_lo);

        score_bv(_mm_unpacklo_epi64(s0_01, s1_01), base_off +   0u);
        score_bv(_mm_unpackhi_epi64(s0_01, s1_01), base_off +  32u);
        score_bv(_mm_unpacklo_epi64(s0_23, s1_23), base_off +  64u);
        score_bv(_mm_unpackhi_epi64(s0_23, s1_23), base_off +  96u);

        const __m128i s0_45 = _mm_unpacklo_epi32(q0_hi, q1_hi);
        const __m128i s0_67 = _mm_unpackhi_epi32(q0_hi, q1_hi);
        const __m128i s1_45 = _mm_unpacklo_epi32(q2_hi, q3_hi);
        const __m128i s1_67 = _mm_unpackhi_epi32(q2_hi, q3_hi);

        score_bv(_mm_unpacklo_epi64(s0_45, s1_45), base_off + 128u);
        score_bv(_mm_unpackhi_epi64(s0_45, s1_45), base_off + 160u);
        score_bv(_mm_unpacklo_epi64(s0_67, s1_67), base_off + 192u);
        score_bv(_mm_unpackhi_epi64(s0_67, s1_67), base_off + 224u);
    }

    const __m128i lo_0_7   = _mm_add_epi16(_mm256_castsi256_si128(acc_lo_0_7),   _mm256_extracti128_si256(acc_lo_0_7, 1));
    const __m128i lo_8_15  = _mm_add_epi16(_mm256_castsi256_si128(acc_lo_8_15),  _mm256_extracti128_si256(acc_lo_8_15, 1));
    const __m128i mid_0_7  = _mm_add_epi16(_mm256_castsi256_si128(acc_mid_0_7),  _mm256_extracti128_si256(acc_mid_0_7, 1));
    const __m128i mid_8_15 = _mm_add_epi16(_mm256_castsi256_si128(acc_mid_8_15), _mm256_extracti128_si256(acc_mid_8_15, 1));
    const __m128i top_all  = _mm_add_epi8 (_mm256_castsi256_si128(acc_top256),   _mm256_extracti128_si256(acc_top256, 1));
    const __m256i top16    = _mm256_cvtepu8_epi16(top_all);

    const __m256i sum_0_7 = _mm256_add_epi32(
        _mm256_add_epi32(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(batch_piv_dis + 0)),
            _mm256_cvtepu16_epi32(lo_0_7)),
        _mm256_add_epi32(
            _mm256_slli_epi32(_mm256_cvtepu16_epi32(mid_0_7), 8),
            _mm256_slli_epi32(_mm256_cvtepu16_epi32(_mm256_castsi256_si128(top16)), 16)));

    const __m256i sum_8_15 = _mm256_add_epi32(
        _mm256_add_epi32(
            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(batch_piv_dis + 8)),
            _mm256_cvtepu16_epi32(lo_8_15)),
        _mm256_add_epi32(
            _mm256_slli_epi32(_mm256_cvtepu16_epi32(mid_8_15), 8),
            _mm256_slli_epi32(_mm256_cvtepu16_epi32(_mm256_extracti128_si256(top16, 1)), 16)));

    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_dis_q8 + 0), sum_0_7);
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(out_dis_q8 + 8), sum_8_15);
}

uint32_t osd_feed_prefix(
    const OsdFeedArgs * __restrict__ a,
    uint32_t * __restrict__ io_i,
    uint32_t * __restrict__ io_slot) noexcept {
    uint32_t i    = *io_i;
    uint32_t slot = *io_slot;
    const uint32_t j_len = a->j_len;
    const uint32_t nw    = a->num_np_words;
    const uint64_t np0   = a->np_base[0];
    const uint64_t np1   = a->np_base[1];
    const uint64_t np2   = a->np_base[2];
    const uint64_t * __restrict__ g0 = a->g_np_wm;
    const uint64_t * __restrict__ g1 = a->g_np_wm + 256u;
    const uint64_t * __restrict__ g2 = a->g_np_wm + 512u;
    const int32_t  * __restrict__ pd = a->piv_delta;
    uint64_t * __restrict__ bw = a->batch_words;
    uint32_t * __restrict__ bp = a->batch_piv_dis;
    uint32_t * __restrict__ bm = a->batch_meta;
    uint32_t * __restrict__ od = a->batch_out_dis;
    const int32_t  cbase = a->cost_base;
    const uint32_t mbase = a->meta_base;
    const uint32_t worst = a->worst_u32;

    auto hmin16_u32 = [&]() noexcept -> uint32_t {
        const __m256i v0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(od + 0));
        const __m256i lane_word_1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(od + 8));
        const __m256i vm = _mm256_min_epu32(v0, lane_word_1);
        const __m128i m4 = _mm_min_epu32(_mm256_castsi256_si128(vm), _mm256_extracti128_si256(vm, 1));
        const __m128i m2 = _mm_min_epu32(m4, _mm_shuffle_epi32(m4, 0x4E));
        const __m128i m1 = _mm_min_epu32(m2, _mm_shuffle_epi32(m2, 0xB1));
        uint32_t r = static_cast<uint32_t>(_mm_cvtsi128_si32(m1));
#if defined(__clang__)
        asm volatile("" : "+r"(r));
#endif
        return r;
    };

    if (slot != 0u) {
        const uint32_t avail = 16u - slot;
        const uint32_t rem   = j_len - i;
        const uint32_t take  = (rem < avail) ? rem : avail;
#if defined(__clang__)
#pragma clang loop vectorize(disable) unroll(disable)
#endif
        for (uint32_t t = 0u; t < take; ++t) {
            const uint32_t ii = i + t;
            bw[slot + t] = np0 ^ g0[ii];
            if (nw >= 2u) bw[16u + slot + t] = np1 ^ g1[ii];
            if (nw >= 3u) bw[32u + slot + t] = np2 ^ g2[ii];
            bp[slot + t] = static_cast<uint32_t>(cbase + pd[ii]);
            bm[slot + t] = mbase | (ii << 8u);
        }
        slot += take;
        i += take;
        if (slot < 16u) {
            *io_i    = i;
            *io_slot = slot;
            return 0u;
        }
        tep_score_batch16(bw, nw, a->lut_lo, a->lut_mid, a->lut_top, bp, a->xpose_scratch, od);
        slot = 0u;
        if (hmin16_u32() <= worst) {
            *io_i    = i;
            *io_slot = 0u;
            return 1u;
        }
    }

    const __m256i v_np0   = _mm256_set1_epi64x(static_cast<int64_t>(np0));
    const __m256i v_np1   = _mm256_set1_epi64x(static_cast<int64_t>(np1));
    const __m256i v_np2   = _mm256_set1_epi64x(static_cast<int64_t>(np2));
    const __m256i v_cbase = _mm256_set1_epi32(cbase);

    while (i + 16u <= j_len) {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw +  0), _mm256_xor_si256(v_np0, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g0 + i +  0))));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw +  4), _mm256_xor_si256(v_np0, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g0 + i +  4))));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw +  8), _mm256_xor_si256(v_np0, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g0 + i +  8))));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 12), _mm256_xor_si256(v_np0, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g0 + i + 12))));
        if (nw >= 2u) {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 16), _mm256_xor_si256(v_np1, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g1 + i +  0))));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 20), _mm256_xor_si256(v_np1, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g1 + i +  4))));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 24), _mm256_xor_si256(v_np1, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g1 + i +  8))));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 28), _mm256_xor_si256(v_np1, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g1 + i + 12))));
            if (nw >= 3u) {
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 32), _mm256_xor_si256(v_np2, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g2 + i +  0))));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 36), _mm256_xor_si256(v_np2, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g2 + i +  4))));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 40), _mm256_xor_si256(v_np2, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g2 + i +  8))));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(bw + 44), _mm256_xor_si256(v_np2, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(g2 + i + 12))));
            }
        }
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(bp + 0), _mm256_add_epi32(v_cbase, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(pd + i + 0))));
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(bp + 8), _mm256_add_epi32(v_cbase, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(pd + i + 8))));

        tep_score_batch16(bw, nw, a->lut_lo, a->lut_mid, a->lut_top, bp, a->xpose_scratch, od);
        const uint32_t base_i = i;
        i += 16u;
        if (BOBCAT_UNLIKELY(hmin16_u32() <= worst)) {
            const __m256i v_mb = _mm256_set1_epi32(static_cast<int32_t>(mbase + (base_i << 8u)));
            const __m256i v_o0 = _mm256_setr_epi32(0<<8, 1<<8, 2<<8, 3<<8, 4<<8, 5<<8, 6<<8, 7<<8);
            const __m256i v_o1 = _mm256_setr_epi32(8<<8, 9<<8, 10<<8, 11<<8, 12<<8, 13<<8, 14<<8, 15<<8);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(bm + 0), _mm256_add_epi32(v_mb, v_o0));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(bm + 8), _mm256_add_epi32(v_mb, v_o1));
            *io_i    = i;
            *io_slot = 0u;
            return 1u;
        }
    }

    const uint32_t rem = j_len - i;
#if defined(__clang__)
#pragma clang loop vectorize(disable) unroll(disable)
#endif
    for (uint32_t t = 0u; t < rem; ++t) {
        const uint32_t ii = i + t;
        bw[t] = np0 ^ g0[ii];
        if (nw >= 2u) bw[16u + t] = np1 ^ g1[ii];
        if (nw >= 3u) bw[32u + t] = np2 ^ g2[ii];
        bp[t] = static_cast<uint32_t>(cbase + pd[ii]);
        bm[t] = mbase | (ii << 8u);
    }
    *io_i    = j_len;
    *io_slot = rem;
    return 0u;
}

#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("no-tree-vectorize")))
#endif
void osd_prep_gnp_luts(
    const uint64_t * __restrict__ rows_4w,
    uint32_t k_eff,
    const uint16_t * __restrict__ nonpiv_cols,
    uint32_t m_np,
    const uint16_t * __restrict__ chan_abs_q8,
    uint64_t * __restrict__ g_np_wm,
    uint8_t * __restrict__ lut_lo,
    uint8_t * __restrict__ lut_mid,
    uint8_t * __restrict__ lut_top) noexcept {
    uint8_t np_cw[256];
    uint8_t np_cb[256];
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
    for (uint32_t b = 0u; b < m_np; ++b) {
        const uint32_t np_col = nonpiv_cols[b];
        np_cw[b] = static_cast<uint8_t>(np_col >> 6u);
        np_cb[b] = static_cast<uint8_t>(np_col & 63u);
    }

    const uint32_t b_end0 = (m_np < 64u)  ? m_np : 64u;
    const uint32_t b_end1 = (m_np < 128u) ? m_np : 128u;
    const __m256i v_one64 = _mm256_set1_epi64x(1);

    uint32_t i = 0u;
    for (; i + 4u <= k_eff; i += 4u) {
        const __m256i rw0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * (i + 0u)));
        const __m256i rw1 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * (i + 1u)));
        const __m256i rw2 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * (i + 2u)));
        const __m256i rw3 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(rows_4w + 4u * (i + 3u)));

        const __m256i t0 = _mm256_unpacklo_epi64(rw0, rw1);
        const __m256i t1 = _mm256_unpackhi_epi64(rw0, rw1);
        const __m256i t2 = _mm256_unpacklo_epi64(rw2, rw3);
        const __m256i t3 = _mm256_unpackhi_epi64(rw2, rw3);

        const __m256i vc0 = _mm256_permute2x128_si256(t0, t2, 0x20);
        const __m256i vc1 = _mm256_permute2x128_si256(t1, t3, 0x20);
        const __m256i vc2 = _mm256_permute2x128_si256(t0, t2, 0x31);
        const __m256i vc3 = _mm256_permute2x128_si256(t1, t3, 0x31);

        auto pick_vc = [&](uint8_t cw) noexcept -> __m256i {
            const __m256i lo = (cw == 0u) ? vc0 : vc1;
            const __m256i hi = (cw == 2u) ? vc2 : vc3;
            return (cw < 2u) ? lo : hi;
        };

        __m256i acc0 = _mm256_setzero_si256();
        for (uint32_t b = 0u; b < b_end0; ++b) {
            const __m128i sh_in  = _mm_cvtsi32_si128(static_cast<int>(np_cb[b]));
            const __m128i sh_out = _mm_cvtsi32_si128(static_cast<int>(b));
            const __m256i bits   = _mm256_and_si256(_mm256_srl_epi64(pick_vc(np_cw[b]), sh_in), v_one64);
            acc0 = _mm256_or_si256(acc0, _mm256_sll_epi64(bits, sh_out));
        }
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(g_np_wm + 0u * 256u + i), acc0);

        __m256i acc1 = _mm256_setzero_si256();
        for (uint32_t b = 64u; b < b_end1; ++b) {
            const __m128i sh_in  = _mm_cvtsi32_si128(static_cast<int>(np_cb[b]));
            const __m128i sh_out = _mm_cvtsi32_si128(static_cast<int>(b - 64u));
            const __m256i bits   = _mm256_and_si256(_mm256_srl_epi64(pick_vc(np_cw[b]), sh_in), v_one64);
            acc1 = _mm256_or_si256(acc1, _mm256_sll_epi64(bits, sh_out));
        }
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(g_np_wm + 1u * 256u + i), acc1);

        __m256i acc2 = _mm256_setzero_si256();
        for (uint32_t b = 128u; b < m_np; ++b) {
            const __m128i sh_in  = _mm_cvtsi32_si128(static_cast<int>(np_cb[b]));
            const __m128i sh_out = _mm_cvtsi32_si128(static_cast<int>(b - 128u));
            const __m256i bits   = _mm256_and_si256(_mm256_srl_epi64(pick_vc(np_cw[b]), sh_in), v_one64);
            acc2 = _mm256_or_si256(acc2, _mm256_sll_epi64(bits, sh_out));
        }
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(g_np_wm + 2u * 256u + i), acc2);
    }
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
    for (; i < k_eff; ++i) {
        const uint64_t * __restrict__ gr = rows_4w + 4u * i;
        uint64_t w0 = 0ULL, w1 = 0ULL, w2 = 0ULL;
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
        for (uint32_t b = 0u; b < b_end0; ++b)   w0 |= (((gr[np_cw[b]] >> np_cb[b]) & 1ULL) << b);
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
        for (uint32_t b = 64u; b < b_end1; ++b)  w1 |= (((gr[np_cw[b]] >> np_cb[b]) & 1ULL) << (b - 64u));
#if defined(__clang__)
#pragma clang loop vectorize(disable)
#endif
        for (uint32_t b = 128u; b < m_np; ++b)   w2 |= (((gr[np_cw[b]] >> np_cb[b]) & 1ULL) << (b - 128u));
        g_np_wm[0u * 256u + i] = w0;
        g_np_wm[1u * 256u + i] = w1;
        g_np_wm[2u * 256u + i] = w2;
    }

    const __m256i z256 = _mm256_setzero_si256();
    for (uint32_t off = 0u; off < 48u * 16u; off += 32u) {
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(lut_lo  + off), z256);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(lut_mid + off), z256);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(lut_top + off), z256);
    }

    const __m256i m_b0 = _mm256_setr_epi32(0, -1, 0, -1, 0, -1, 0, -1);
    const __m256i m_b1 = _mm256_setr_epi32(0, 0, -1, -1, 0, 0, -1, -1);
    const __m256i m_b2 = _mm256_setr_epi32(0, 0, 0, 0, -1, -1, -1, -1);
    const __m256i mask_ff = _mm256_set1_epi32(0xFF);
    const __m128i pack_b_shuf = _mm_setr_epi8(0, 4, 8, 12, -1,-1,-1,-1, -1,-1,-1,-1, -1,-1,-1,-1);

    auto pack16_u32_lowbyte = [&](__m256i v_lo8, __m256i v_hi8) noexcept -> __m128i {
        const __m128i q0 = _mm_shuffle_epi8(_mm256_castsi256_si128(v_lo8), pack_b_shuf);
        const __m128i q1 = _mm_shuffle_epi8(_mm256_extracti128_si256(v_lo8, 1), pack_b_shuf);
        const __m128i q2 = _mm_shuffle_epi8(_mm256_castsi256_si128(v_hi8), pack_b_shuf);
        const __m128i q3 = _mm_shuffle_epi8(_mm256_extracti128_si256(v_hi8, 1), pack_b_shuf);
        return _mm_unpacklo_epi64(_mm_unpacklo_epi32(q0, q1), _mm_unpacklo_epi32(q2, q3));
    };

    const uint32_t active_nibs = (m_np + 3u) >> 2u;
    for (uint32_t g = 0u; g < active_nibs; ++g) {
        const uint32_t idx0 = 4u * g;
        const int32_t w0 = (idx0 + 0u < m_np) ? static_cast<int32_t>(chan_abs_q8[nonpiv_cols[idx0 + 0u]]) : 0;
        const int32_t w1 = (idx0 + 1u < m_np) ? static_cast<int32_t>(chan_abs_q8[nonpiv_cols[idx0 + 1u]]) : 0;
        const int32_t w2 = (idx0 + 2u < m_np) ? static_cast<int32_t>(chan_abs_q8[nonpiv_cols[idx0 + 2u]]) : 0;
        const int32_t w3 = (idx0 + 3u < m_np) ? static_cast<int32_t>(chan_abs_q8[nonpiv_cols[idx0 + 3u]]) : 0;

        const __m256i s_lo = _mm256_add_epi32(
            _mm256_add_epi32(_mm256_and_si256(m_b0, _mm256_set1_epi32(w0)),
                             _mm256_and_si256(m_b1, _mm256_set1_epi32(w1))),
            _mm256_and_si256(m_b2, _mm256_set1_epi32(w2)));
        const __m256i s_hi = _mm256_add_epi32(s_lo, _mm256_set1_epi32(w3));

        _mm_storeu_si128(reinterpret_cast<__m128i *>(lut_lo  + 16u * g),
            pack16_u32_lowbyte(_mm256_and_si256(s_lo, mask_ff), _mm256_and_si256(s_hi, mask_ff)));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(lut_mid + 16u * g),
            pack16_u32_lowbyte(_mm256_and_si256(_mm256_srli_epi32(s_lo, 8), mask_ff),
                               _mm256_and_si256(_mm256_srli_epi32(s_hi, 8), mask_ff)));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(lut_top + 16u * g),
            pack16_u32_lowbyte(_mm256_srli_epi32(s_lo, 16), _mm256_srli_epi32(s_hi, 16)));
    }
}
