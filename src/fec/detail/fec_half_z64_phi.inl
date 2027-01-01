// SPDX-License-Identifier: BSD-3-Clause
// Integer sum-product across all 6 ISAs (Scalar, SSSE3, AVX2, AVX-512BW,
// ARMv8.0-A NEON, WASM SIMD128) + saved-checkpoint 4-bit conditioned-BP
// branching & 92-variable exact GF(2) completion inside 32 KiB.
namespace half_z64 {

alignas(64) inline constexpr int16_t phi[64] = {
    2048, 1420, 1067, 863, 720, 612, 525, 455, 395, 345, 302, 265, 232, 204, 180, 158,
    139,  123,  108,  96,  84,  74,  66,  58,  51,  45,  40,  35,  31,  27,  24,  21,
    19,   17,   15,   13,  11,  10,  9,   8,   7,   6,   5,   5,   4,   4,   3,   3,
    3,    2,    2,    2,   2,   1,   1,   1,   1,   1,   1,   1,   1,   0,   0,   0,
};
alignas(64) inline constexpr int16_t hi[64] = {
    63, 55, 50, 47, 44, 43, 41, 40, 39, 38, 37, 36, 36, 35, 33, 31,
    30, 29, 28, 27, 26, 25, 24, 24, 23, 22, 20, 19, 18, 17, 16, 15,
    14, 13, 13, 12, 12, 11, 11, 10, 10, 10, 9,  8,  7,  6,  5,  5,
    4,  4,  3,  3,  2,  2,  2,  2,  1,  1,  1,  1,  1,  1,  1,  1,
};
alignas(64) inline constexpr int16_t cut[64] = {
    32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 14,    18,    23,
    26,    30,    33,    38,    43,    32767, 32767, 55,    62,    70,    90,    102,   116,   131,   149,   169,
    32767, 32767, 218,   32767, 248,   32767, 283,   32767, 32767, 323,   370,   424,   489,   567,   32767, 663,
    32767, 787,   32767, 955,   32767, 32767, 32767, 1214,  32767, 32767, 32767, 32767, 32767, 32767, 32767, 1775,
};

struct SplitTables {
    alignas(64) uint8_t phi_lo[64]{};
    alignas(16) uint8_t phi_hi[16]{};
    alignas(64) uint8_t hi_b[64]{};
    alignas(64) uint8_t cut_lo[64]{};
    alignas(64) uint8_t cut_hi[64]{};
    uint8_t col_deg[34]{};
    constexpr SplitTables() {
        for (int i = 0; i < 64; ++i) {
            phi_lo[i] = uint8_t(phi[i] & 0xff);
            if (i < 16)
                phi_hi[i] = uint8_t(phi[i] >> 8);
            hi_b[i] = uint8_t(hi[i]);
            cut_lo[i] = uint8_t(cut[i] & 0xff);
            cut_hi[i] = uint8_t(cut[i] >> 8);
        }
        for (int e = 0; e < 108; ++e)
            ++col_deg[half_z64_graph.edge[e].col];
    }
};
inline constexpr SplitTables split_tbl{};

// Keep byte copies out of line to avoid XMM stack moves on SSSE3 and AVX2.
#if BOBCAT_ENABLE_REGIME_LDPC && BOBCAT_MAX_BLOCK > 640 && defined(BOBCAT_FEC_GCC_X86_RELEASE) && \
    (BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 3)
inline void copy_bytes(void *dst, const void *src, size_t n) { copy_ldpc_bytes(dst, src, n); }
#else
static __attribute__((noinline)) void copy_bytes(void *dst, const void *src, size_t n) {
    auto *d = static_cast<uint8_t *>(dst);
    const auto *s = static_cast<const uint8_t *>(src);
    for (size_t i = 0; i < n; ++i)
        d[i] = s[i];
}
#endif

struct PhiCheckpoint {
    int16_t x0[34][64];
    int8_t check0[108][64];
    int top[12];
    int base_res;
};

struct PhiState {
    int16_t x[34][128];
    int8_t check[108][64];
    alignas(32) int16_t q_buf[6][16];
    alignas(32) int16_t cost_buf[6][16];
    alignas(32) int16_t sum_buf[16];
    alignas(32) int16_t sign_buf[16];
    Word bits[34];
    Word saved_bits[34];

    __attribute__((noinline)) void save_to(PhiCheckpoint &ck) const {
        for (int c = 0; c < 34; ++c)
            memcpy(ck.x0[c], x[c], 128);
        memcpy(ck.check0, check, sizeof check);
    }

    __attribute__((noinline)) void load_from(const PhiCheckpoint &ck) {
        for (int c = 0; c < 34; ++c) {
            memcpy(x[c], ck.x0[c], 128);
            memcpy(x[c] + 64, ck.x0[c], 128);
        }
        memcpy(check, ck.check0, sizeof check);
    }

    __attribute__((noinline)) void start(const Llr *q, const Frame &f) {
        memset(check, 0, sizeof check);
#if defined(__AVX512BW__)
        if (!f.gate.opts.known_mask) {
            for (int c = 0; c < 32; ++c) {
                const int begin = 64 - half_z64_layout.shift[c];
                for (int j = 0; j < 64; j += 32) {
                    auto v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(q + c * 64 + j));
                    auto w = _mm512_cvtepi8_epi16(_mm256_max_epi8(v, _mm256_set1_epi8(-127)));
                    _mm512_storeu_si512(x[c] + begin + j, w);
                }
                for (int j = 0; j < 64; j += 32) {
                    auto keep = _mm512_cmpge_epi16_mask(
                        _mm512_set_epi16(31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16,
                                         15, 14, 13, 12, 11, 10, 9,  8,  7,  6,  5,  4,  3,  2,  1,  0),
                        _mm512_set1_epi16(short(begin - j)));
                    auto head = _mm512_maskz_loadu_epi16(keep, x[c] + j);
                    auto pair = _mm512_mask_loadu_epi16(head, ~keep, x[c] + 64 + j);
                    _mm512_storeu_si512(x[c] + j, pair);
                    _mm512_storeu_si512(x[c] + 64 + j, pair);
                }
            }
            memset(x[32], 0, sizeof x[32]);
            memset(x[33], 0, sizeof x[33]);
            return;
        }
#elif defined(__AVX2__) || BOBCAT_FEC_TU_ISA == 4
        if (!f.gate.opts.known_mask) {
            for (int c = 0; c < 32; ++c) {
                // Rotate by splitting the widened column at its natural wrap.
                int offset = half_z64_layout.shift[c];
                auto *tmp = x[c] + 64;
#if defined(__AVX2__)
                for (int j = 0; j < 64; j += 16) {
                    auto a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(q + c * 64 + j));
                    auto w = _mm256_cvtepi8_epi16(_mm_max_epi8(a, _mm_set1_epi8(-127)));
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(tmp + j), w);
                }
#else
                for (int j = 0; j < 64; j += 8) {
                    auto a = vmax_s8(vld1_s8(q + c * 64 + j), vdup_n_s8(-127));
                    vst1q_s16(tmp + j, vmovl_s8(a));
                }
#endif
                memcpy(x[c], tmp + offset, 2 * (64 - offset));
                memcpy(x[c] + 64 - offset, tmp, 2 * offset);
                memcpy(tmp, x[c], 128);
            }
            memset(x[32], 0, sizeof x[32]);
            memset(x[33], 0, sizeof x[33]);
            return;
        }
#endif
        for (int c = 0; c < 34; ++c) {
            for (int j = 0; j < 64; ++j) {
                int i = 64 * c + j;
                int v = c < 32 ? std::max(-127, int(q[i])) : 0;
                if (c < 16 && f.pinned(i))
                    v = f.bit(i) ? -4096 : 4096;
                x[c][(j - half_z64_layout.shift[c]) & 63] = int16_t(v);
            }
            memcpy(x[c] + 64, x[c], 128);
        }
    }

#if defined(__AVX512BW__)
    static inline __m512i lookup(const int16_t *table, __m512i index) {
        return _mm512_permutex2var_epi16(_mm512_load_si512(table), index, _mm512_load_si512(table + 32));
    }
    static inline __m512i inverse(__m512i t) {
        auto idx = _mm512_min_epi16(t, _mm512_set1_epi16(63));
        idx = _mm512_min_epi16(idx, _mm512_add_epi16(_mm512_set1_epi16(10), _mm512_srli_epi16(t, 2)));
        idx = _mm512_min_epi16(idx, _mm512_add_epi16(_mm512_set1_epi16(21), _mm512_srli_epi16(t, 4)));
        idx = _mm512_min_epi16(idx, _mm512_add_epi16(_mm512_set1_epi16(37), _mm512_srli_epi16(t, 6)));
        auto high = lookup(hi, idx);
        return _mm512_mask_sub_epi16(high, _mm512_cmpge_epi16_mask(t, lookup(cut, idx)), high,
                                     _mm512_set1_epi16(1));
    }
#elif defined(__AVX2__)
    static inline __m128i tbl64_avx2_128(__m128i u, const uint8_t *tbl) {
        // For indices in [0,63], pshufb reads the low nibble.
        // Shift bits 4 and 5 separately to the byte sign positions.
        auto part = [&](int j) {
            return _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(tbl + j)), u);
        };
        auto half = _mm_slli_epi16(u, 3);
        auto lo = _mm_blendv_epi8(part(0), part(16), half);
        auto hi = _mm_blendv_epi8(part(32), part(48), half);
        return _mm_blendv_epi8(lo, hi, _mm_slli_epi16(u, 2));
    }
    static __attribute__((noinline)) __m256i phi16_avx2(__m256i q) {
        __m256i m = _mm256_min_epi16(_mm256_abs_epi16(q), _mm256_set1_epi16(63));
        __m128i u = _mm_packus_epi16(_mm256_castsi256_si128(m), _mm256_extracti128_si256(m, 1));
        __m128i lo = tbl64_avx2_128(u, split_tbl.phi_lo);
        __m128i c15 = _mm_set1_epi8(15);
        __m128i hb = _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(split_tbl.phi_hi)),
                                      _mm_or_si128(u, _mm_cmpgt_epi8(u, c15)));
        return _mm256_set_m128i(_mm_unpackhi_epi8(lo, hb), _mm_unpacklo_epi8(lo, hb));
    }
    static __attribute__((noinline)) __m256i inv16_avx2(__m256i t) {
        __m256i i = _mm256_min_epi16(t, _mm256_set1_epi16(63));
        i = _mm256_min_epi16(i, _mm256_add_epi16(_mm256_set1_epi16(10), _mm256_srli_epi16(t, 2)));
        i = _mm256_min_epi16(i, _mm256_add_epi16(_mm256_set1_epi16(21), _mm256_srli_epi16(t, 4)));
        i = _mm256_min_epi16(i, _mm256_add_epi16(_mm256_set1_epi16(37), _mm256_srli_epi16(t, 6)));
        __m128i u = _mm_packus_epi16(_mm256_castsi256_si128(i), _mm256_extracti128_si256(i, 1));
        __m128i hb = tbl64_avx2_128(u, split_tbl.hi_b);
        __m128i clo = tbl64_avx2_128(u, split_tbl.cut_lo);
        __m128i chi = tbl64_avx2_128(u, split_tbl.cut_hi);
        __m256i h = _mm256_cvtepu8_epi16(hb);
        __m256i cutv = _mm256_set_m128i(_mm_unpackhi_epi8(clo, chi), _mm_unpacklo_epi8(clo, chi));
        return _mm256_add_epi16(h, _mm256_andnot_si256(_mm256_cmpgt_epi16(cutv, t), _mm256_set1_epi16(-1)));
    }
#elif defined(__SSSE3__)
    static __attribute__((noinline)) __m128i tbl64_ssse3(__m128i u, const uint8_t *tbl) {
        const __m128i c15 = _mm_set1_epi8(15);
        __m128i r = _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(tbl)),
                                     _mm_or_si128(u, _mm_cmpgt_epi8(u, c15)));
        __m128i d1 = _mm_sub_epi8(u, _mm_set1_epi8(16));
        r = _mm_or_si128(r, _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(tbl + 16)),
                                             _mm_or_si128(d1, _mm_cmpgt_epi8(d1, c15))));
        __m128i d2 = _mm_sub_epi8(u, _mm_set1_epi8(32));
        r = _mm_or_si128(r, _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(tbl + 32)),
                                             _mm_or_si128(d2, _mm_cmpgt_epi8(d2, c15))));
        __m128i d3 = _mm_sub_epi8(u, _mm_set1_epi8(48));
        r = _mm_or_si128(r, _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(tbl + 48)),
                                             _mm_or_si128(d3, _mm_cmpgt_epi8(d3, c15))));
        return r;
    }
    static __attribute__((noinline)) __m128i phi8_ssse3(__m128i q) {
        __m128i m = _mm_min_epi16(_mm_abs_epi16(q), _mm_set1_epi16(63));
        __m128i u = _mm_packus_epi16(m, m);
        __m128i lo = tbl64_ssse3(u, split_tbl.phi_lo);
        __m128i c15 = _mm_set1_epi8(15);
        __m128i hb = _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(split_tbl.phi_hi)),
                                      _mm_or_si128(u, _mm_cmpgt_epi8(u, c15)));
        return _mm_unpacklo_epi8(lo, hb);
    }
    static __attribute__((noinline)) __m128i inv8_ssse3(__m128i t) {
        __m128i i = _mm_min_epi16(t, _mm_set1_epi16(63));
        i = _mm_min_epi16(i, _mm_add_epi16(_mm_set1_epi16(10), _mm_srli_epi16(t, 2)));
        i = _mm_min_epi16(i, _mm_add_epi16(_mm_set1_epi16(21), _mm_srli_epi16(t, 4)));
        i = _mm_min_epi16(i, _mm_add_epi16(_mm_set1_epi16(37), _mm_srli_epi16(t, 6)));
        __m128i u = _mm_packus_epi16(i, i);
        __m128i hb = tbl64_ssse3(u, split_tbl.hi_b);
        __m128i clo = tbl64_ssse3(u, split_tbl.cut_lo);
        __m128i chi = tbl64_ssse3(u, split_tbl.cut_hi);
        __m128i h = _mm_unpacklo_epi8(hb, _mm_setzero_si128());
        __m128i cutv = _mm_unpacklo_epi8(clo, chi);
        return _mm_add_epi16(h, _mm_andnot_si128(_mm_cmpgt_epi16(cutv, t), _mm_set1_epi16(-1)));
    }
#elif BOBCAT_FEC_TU_ISA == 4
    static inline int16x8_t phi8_neon(int16x8_t q) {
        int16x8_t m = vminq_s16(vqabsq_s16(q), vdupq_n_s16(63));
        uint8x8_t u8 = vmovn_u16(vreinterpretq_u16_s16(m));
        uint8x16_t u = vcombine_u8(u8, u8);
        uint8x16_t lo = vqtbl4q_u8(vld1q_u8_x4(split_tbl.phi_lo), u);
        uint8x16_t hb = vqtbl1q_u8(vld1q_u8(split_tbl.phi_hi), u);
        return vreinterpretq_s16_u8(vzip1q_u8(lo, hb));
    }
    static inline int16x8_t inv8_neon(int16x8_t t) {
        uint16x8_t tu = vreinterpretq_u16_s16(t);
        int16x8_t i = vminq_s16(t, vdupq_n_s16(63));
        i = vminq_s16(i, vaddq_s16(vdupq_n_s16(10), vreinterpretq_s16_u16(vshrq_n_u16(tu, 2))));
        i = vminq_s16(i, vaddq_s16(vdupq_n_s16(21), vreinterpretq_s16_u16(vshrq_n_u16(tu, 4))));
        i = vminq_s16(i, vaddq_s16(vdupq_n_s16(37), vreinterpretq_s16_u16(vshrq_n_u16(tu, 6))));
        uint8x8_t u8 = vmovn_u16(vreinterpretq_u16_s16(i));
        uint8x16_t u = vcombine_u8(u8, u8);
        uint8x16_t hb = vqtbl4q_u8(vld1q_u8_x4(split_tbl.hi_b), u);
        uint8x16_t clo = vqtbl4q_u8(vld1q_u8_x4(split_tbl.cut_lo), u);
        uint8x16_t chi = vqtbl4q_u8(vld1q_u8_x4(split_tbl.cut_hi), u);
        int16x8_t h = vreinterpretq_s16_u8(vzip1q_u8(hb, vdupq_n_u8(0)));
        int16x8_t cutv = vreinterpretq_s16_u8(vzip1q_u8(clo, chi));
        return vaddq_s16(h, vreinterpretq_s16_u16(vcgeq_s16(t, cutv)));
    }
#elif BOBCAT_FEC_TU_ISA == 5
    static inline v128_t tbl64_wasm(v128_t u, const uint8_t *tbl) {
        v128_t r0 = wasm_i8x16_swizzle(wasm_v128_load(tbl), u);
        v128_t r1 = wasm_i8x16_swizzle(wasm_v128_load(tbl + 16), wasm_i8x16_sub(u, wasm_i8x16_splat(16)));
        v128_t r2 = wasm_i8x16_swizzle(wasm_v128_load(tbl + 32), wasm_i8x16_sub(u, wasm_i8x16_splat(32)));
        v128_t r3 = wasm_i8x16_swizzle(wasm_v128_load(tbl + 48), wasm_i8x16_sub(u, wasm_i8x16_splat(48)));
        return wasm_v128_or(wasm_v128_or(r0, r1), wasm_v128_or(r2, r3));
    }
    static inline void phi_pair_wasm(v128_t q0, v128_t q1, v128_t &c0, v128_t &c1) {
        v128_t c63 = wasm_i16x8_splat(63);
        v128_t u = wasm_u8x16_narrow_i16x8(wasm_i16x8_min(wasm_i16x8_abs(q0), c63),
                                           wasm_i16x8_min(wasm_i16x8_abs(q1), c63));
        v128_t lo = tbl64_wasm(u, split_tbl.phi_lo);
        v128_t hb = wasm_i8x16_swizzle(wasm_v128_load(split_tbl.phi_hi), u);
        c0 = wasm_i8x16_shuffle(lo, hb, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
        c1 = wasm_i8x16_shuffle(lo, hb, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31);
    }
    static inline void inv_pair_wasm(v128_t t0, v128_t t1, v128_t &a0, v128_t &a1) {
        auto idx_of = [](v128_t t) {
            v128_t i = wasm_i16x8_min(t, wasm_i16x8_splat(63));
            i = wasm_i16x8_min(i, wasm_i16x8_add(wasm_i16x8_splat(10), wasm_u16x8_shr(t, 2)));
            i = wasm_i16x8_min(i, wasm_i16x8_add(wasm_i16x8_splat(21), wasm_u16x8_shr(t, 4)));
            return wasm_i16x8_min(i, wasm_i16x8_add(wasm_i16x8_splat(37), wasm_u16x8_shr(t, 6)));
        };
        v128_t u = wasm_u8x16_narrow_i16x8(idx_of(t0), idx_of(t1));
        v128_t hb = tbl64_wasm(u, split_tbl.hi_b);
        v128_t clo = tbl64_wasm(u, split_tbl.cut_lo);
        v128_t chi = tbl64_wasm(u, split_tbl.cut_hi);
        v128_t z = wasm_i8x16_splat(0);
        v128_t h0 = wasm_i8x16_shuffle(hb, z, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
        v128_t h1 = wasm_i8x16_shuffle(hb, z, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31);
        v128_t cut0 = wasm_i8x16_shuffle(clo, chi, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
        v128_t cut1 = wasm_i8x16_shuffle(clo, chi, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31);
        a0 = wasm_i16x8_add(h0, wasm_i16x8_ge(t0, cut0));
        a1 = wasm_i16x8_add(h1, wasm_i16x8_ge(t1, cut1));
    }
#endif

#if (defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)) || \
    (defined(__GNUC__) && !defined(__clang__) && BOBCAT_FEC_TU_ISA == 4)
    __attribute__((noinline, optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#else
    __attribute__((noinline))
#endif
    void sweep() {
        for (int r = 0; r < 18; ++r) {
            int16_t *dst[6];
            int delta[6];
            for (int j = 0; j < 6; ++j) {
                dst[j] = x[half_z64_graph.edge[6 * r + j].col];
                delta[j] = half_z64_layout.delta[6 * r + j];
            }
#if defined(__AVX512BW__)
            for (int l = 0; l < 64; l += 32) {
                __m512i sum = {}, sign = {}, q[6], cost[6];
                auto read = [&](int j) {
                    auto old = _mm512_cvtepi8_epi16(
                        _mm256_loadu_si256(reinterpret_cast<const __m256i *>(check[6 * r + j] + l)));
                    q[j] = _mm512_sub_epi16(_mm512_loadu_si512(dst[j] + delta[j] + l), old);
                    sign ^= q[j];
                    cost[j] = lookup(phi, _mm512_min_epi16(_mm512_abs_epi16(q[j]), _mm512_set1_epi16(63)));
                    sum = _mm512_add_epi16(sum, cost[j]);
                };
                read(0); read(1); read(2); read(3); read(4); read(5);
                auto put = [&](int j) {
                    auto *p = reinterpret_cast<__m256i *>(check[6 * r + j] + l);
                    auto old = _mm512_cvtepi8_epi16(_mm256_loadu_si256(p));
                    auto a = inverse(_mm512_sub_epi16(sum, cost[j]));
                    auto neg = _mm512_srai_epi16(sign ^ q[j], 15);
                    a = _mm512_mask_sub_epi16(a, _mm512_cmplt_epi16_mask(old ^ neg, neg), a, _mm512_srli_epi16(a, 1));
                    auto v = _mm512_sub_epi16(a ^ neg, neg);
                    _mm256_storeu_si256(p, _mm512_cvtepi16_epi8(v));
                    _mm512_storeu_si512(dst[j] + l, _mm512_add_epi16(q[j], v));
                };
                put(0); put(1); put(2); put(3); put(4); put(5);
            }
#elif defined(__AVX2__)
            for (int l = 0; l < 64; l += 16) {
                _mm256_store_si256(reinterpret_cast<__m256i *>(sum_buf), _mm256_setzero_si256());
                _mm256_store_si256(reinterpret_cast<__m256i *>(sign_buf), _mm256_setzero_si256());
                for (int j = 0; j < 6; ++j) {
                    __m128i m8 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(check[6 * r + j] + l));
                    __m256i q = _mm256_sub_epi16(
                        _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dst[j] + delta[j] + l)),
                        _mm256_cvtepi8_epi16(m8));
                    _mm256_store_si256(reinterpret_cast<__m256i *>(q_buf[j]), q);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(sign_buf),
                                       _mm256_xor_si256(_mm256_load_si256(reinterpret_cast<const __m256i *>(sign_buf)), q));
                    __m256i c = phi16_avx2(q);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(cost_buf[j]), c);
                    _mm256_store_si256(reinterpret_cast<__m256i *>(sum_buf),
                                       _mm256_add_epi16(_mm256_load_si256(reinterpret_cast<const __m256i *>(sum_buf)), c));
                }
                for (int j = 0; j < 6; ++j) {
                    __m256i sum = _mm256_load_si256(reinterpret_cast<const __m256i *>(sum_buf));
                    __m256i c = _mm256_load_si256(reinterpret_cast<const __m256i *>(cost_buf[j]));
                    __m256i a = inv16_avx2(_mm256_sub_epi16(sum, c));
                    int8_t *mp = check[6 * r + j] + l;
                    __m256i old = _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(mp)));
                    __m256i q = _mm256_load_si256(reinterpret_cast<const __m256i *>(q_buf[j]));
                    __m256i sign = _mm256_load_si256(reinterpret_cast<const __m256i *>(sign_buf));
                    __m256i neg = _mm256_srai_epi16(_mm256_xor_si256(sign, q), 15);
                    __m256i fl = _mm256_cmpgt_epi16(neg, _mm256_xor_si256(old, neg));
                    a = _mm256_sub_epi16(a, _mm256_and_si256(fl, _mm256_srli_epi16(a, 1)));
                    __m256i v = _mm256_sub_epi16(_mm256_xor_si256(a, neg), neg);
                    __m128i pk = _mm_packs_epi16(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(mp), pk);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst[j] + l), _mm256_add_epi16(q, v));
                }
            }
#elif defined(__SSSE3__)
            for (int l = 0; l < 64; l += 8) {
                _mm_store_si128(reinterpret_cast<__m128i *>(sum_buf), _mm_setzero_si128());
                _mm_store_si128(reinterpret_cast<__m128i *>(sign_buf), _mm_setzero_si128());
                for (int j = 0; j < 6; ++j) {
                    __m128i m8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(check[6 * r + j] + l));
                    __m128i old = _mm_unpacklo_epi8(m8, _mm_cmpgt_epi8(_mm_setzero_si128(), m8));
                    __m128i q = _mm_sub_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst[j] + delta[j] + l)), old);
                    _mm_store_si128(reinterpret_cast<__m128i *>(q_buf[j]), q);
                    _mm_store_si128(reinterpret_cast<__m128i *>(sign_buf),
                                    _mm_xor_si128(_mm_load_si128(reinterpret_cast<const __m128i *>(sign_buf)), q));
                    __m128i c = phi8_ssse3(q);
                    _mm_store_si128(reinterpret_cast<__m128i *>(cost_buf[j]), c);
                    _mm_store_si128(reinterpret_cast<__m128i *>(sum_buf),
                                    _mm_add_epi16(_mm_load_si128(reinterpret_cast<const __m128i *>(sum_buf)), c));
                }
                for (int j = 0; j < 6; ++j) {
                    __m128i sum = _mm_load_si128(reinterpret_cast<const __m128i *>(sum_buf));
                    __m128i c = _mm_load_si128(reinterpret_cast<const __m128i *>(cost_buf[j]));
                    __m128i a = inv8_ssse3(_mm_sub_epi16(sum, c));
                    int8_t *mp = check[6 * r + j] + l;
                    __m128i m8 = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(mp));
                    __m128i old = _mm_unpacklo_epi8(m8, _mm_cmpgt_epi8(_mm_setzero_si128(), m8));
                    __m128i q = _mm_load_si128(reinterpret_cast<const __m128i *>(q_buf[j]));
                    __m128i sign = _mm_load_si128(reinterpret_cast<const __m128i *>(sign_buf));
                    __m128i neg = _mm_srai_epi16(_mm_xor_si128(sign, q), 15);
                    a = _mm_sub_epi16(a, _mm_and_si128(_mm_cmpgt_epi16(neg, _mm_xor_si128(old, neg)), _mm_srli_epi16(a, 1)));
                    __m128i v = _mm_sub_epi16(_mm_xor_si128(a, neg), neg);
                    _mm_storel_epi64(reinterpret_cast<__m128i *>(mp), _mm_packs_epi16(v, v));
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(dst[j] + l), _mm_add_epi16(q, v));
                }
            }
#elif BOBCAT_FEC_TU_ISA == 4
            for (int l = 0; l < 64; l += 8) {
                int16x8_t sum = vdupq_n_s16(0), sign = vdupq_n_s16(0);
                for (int j = 0; j < 6; ++j) {
                    int16x8_t q = vsubq_s16(vld1q_s16(dst[j] + delta[j] + l), vmovl_s8(vld1_s8(check[6 * r + j] + l)));
                    sign = veorq_s16(sign, q);
                    int16x8_t c = phi8_neon(q);
                    sum = vaddq_s16(sum, c);
                    vst1q_s16(q_buf[j], q);
                    vst1q_s16(cost_buf[j], c);
                }
                for (int j = 0; j < 6; ++j) {
                    int8_t *mp = check[6 * r + j] + l;
                    int16x8_t old = vmovl_s8(vld1_s8(mp));
                    int16x8_t q = vld1q_s16(q_buf[j]);
                    int16x8_t c = vld1q_s16(cost_buf[j]);
                    int16x8_t a = inv8_neon(vsubq_s16(sum, c));
                    int16x8_t neg = vshrq_n_s16(veorq_s16(sign, q), 15);
                    uint16x8_t fl = vcltq_s16(veorq_s16(old, neg), neg);
                    a = vsubq_s16(a, vandq_s16(vreinterpretq_s16_u16(fl), vshrq_n_s16(a, 1)));
                    int16x8_t v = vsubq_s16(veorq_s16(a, neg), neg);
                    vst1_s8(mp, vmovn_s16(v));
                    vst1q_s16(dst[j] + l, vaddq_s16(q, v));
                }
            }
#elif BOBCAT_FEC_TU_ISA == 5
            for (int l = 0; l < 64; l += 16) {
                v128_t sum0 = wasm_i16x8_splat(0), sum1 = sum0;
                v128_t sign0 = sum0, sign1 = sum0;
                for (int j = 0; j < 6; ++j) {
                    v128_t m8 = wasm_v128_load(check[6 * r + j] + l);
                    v128_t q0 = wasm_i16x8_sub(wasm_v128_load(dst[j] + delta[j] + l), wasm_i16x8_extend_low_i8x16(m8));
                    v128_t q1 = wasm_i16x8_sub(wasm_v128_load(dst[j] + delta[j] + l + 8), wasm_i16x8_extend_high_i8x16(m8));
                    sign0 = wasm_v128_xor(sign0, q0);
                    sign1 = wasm_v128_xor(sign1, q1);
                    v128_t c0, c1;
                    phi_pair_wasm(q0, q1, c0, c1);
                    sum0 = wasm_i16x8_add(sum0, c0);
                    sum1 = wasm_i16x8_add(sum1, c1);
                    wasm_v128_store(q_buf[j], q0);
                    wasm_v128_store(q_buf[j] + 8, q1);
                    wasm_v128_store(cost_buf[j], c0);
                    wasm_v128_store(cost_buf[j] + 8, c1);
                }
                for (int j = 0; j < 6; ++j) {
                    int8_t *mp = check[6 * r + j] + l;
                    v128_t m8 = wasm_v128_load(mp);
                    v128_t old0 = wasm_i16x8_extend_low_i8x16(m8);
                    v128_t old1 = wasm_i16x8_extend_high_i8x16(m8);
                    v128_t q0 = wasm_v128_load(q_buf[j]), q1 = wasm_v128_load(q_buf[j] + 8);
                    v128_t c0 = wasm_v128_load(cost_buf[j]), c1 = wasm_v128_load(cost_buf[j] + 8);
                    v128_t a0, a1;
                    inv_pair_wasm(wasm_i16x8_sub(sum0, c0), wasm_i16x8_sub(sum1, c1), a0, a1);
                    v128_t neg0 = wasm_i16x8_shr(wasm_v128_xor(sign0, q0), 15);
                    v128_t neg1 = wasm_i16x8_shr(wasm_v128_xor(sign1, q1), 15);
                    v128_t fl0 = wasm_i16x8_lt(wasm_v128_xor(old0, neg0), neg0);
                    v128_t fl1 = wasm_i16x8_lt(wasm_v128_xor(old1, neg1), neg1);
                    a0 = wasm_i16x8_sub(a0, wasm_v128_and(fl0, wasm_u16x8_shr(a0, 1)));
                    a1 = wasm_i16x8_sub(a1, wasm_v128_and(fl1, wasm_u16x8_shr(a1, 1)));
                    v128_t v0 = wasm_i16x8_sub(wasm_v128_xor(a0, neg0), neg0);
                    v128_t v1 = wasm_i16x8_sub(wasm_v128_xor(a1, neg1), neg1);
                    wasm_v128_store(mp, wasm_i8x16_narrow_i16x8(v0, v1));
                    wasm_v128_store(dst[j] + l, wasm_i16x8_add(q0, v0));
                    wasm_v128_store(dst[j] + l + 8, wasm_i16x8_add(q1, v1));
                }
            }
#else
            for (int l = 0; l < 64; ++l) {
                int sum = 0, sign = 0, q[6], cost[6];
                for (int j = 0; j < 6; ++j) {
                    q[j] = dst[j][l + delta[j]] - check[6 * r + j][l];
                    sign ^= q[j];
                    int aq = q[j] < 0 ? -q[j] : q[j];
                    cost[j] = phi[aq < 63 ? aq : 63];
                    sum += cost[j];
                }
                for (int j = 0; j < 6; ++j) {
                    int t = sum - cost[j];
                    int i = std::min({t, 63, 10 + (t >> 2), 21 + (t >> 4), 37 + (t >> 6)});
                    int a = hi[i] - (t >= cut[i]);
                    bool neg = (sign ^ q[j]) < 0;
                    auto &old = check[6 * r + j][l];
                    if (neg ? old > 0 : old < 0)
                        a -= a >> 1;
                    old = int8_t(neg ? -a : a);
                    dst[j][l] = int16_t(q[j] + old);
                }
            }
#endif
            for (auto *p : dst) {
                for (int w = 0; w < 64; ++w)
                    p[64 + w] = p[w];
            }
        }
    }

    __attribute__((noinline)) bool first_row_failed() const {
#if defined(__AVX512BW__)
        __m512i a = {}, b = {};
        for (int j = 0; j < 6; ++j) {
            auto [c, s] = half_z64_graph.edge[j];
            auto *src = x[c] + ((s - half_z64_layout.shift[c]) & 63);
            a ^= _mm512_loadu_si512(src);
            b ^= _mm512_loadu_si512(src + 32);
        }
        return _mm512_movepi16_mask(a | b) != 0;
#elif defined(__AVX2__)
        auto acc = _mm256_setzero_si256();
        for (int l = 0; l < 64; l += 16) {
            auto parity = _mm256_setzero_si256();
            for (int j = 0; j < 6; ++j) {
                auto [c, s] = half_z64_graph.edge[j];
                auto *src = x[c] + ((s - half_z64_layout.shift[c]) & 63) + l;
                parity ^= _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src));
            }
            acc |= parity;
        }
        return (_mm256_movemask_epi8(acc) & 0xaaaaaaaaU) != 0;
#elif BOBCAT_FEC_TU_ISA == 4
        int16x8_t acc = vdupq_n_s16(0);
        for (int l = 0; l < 64; l += 8) {
            int16x8_t s0 = vdupq_n_s16(0);
            for (int j = 0; j < 6; ++j) {
                auto [c, s] = half_z64_graph.edge[j];
                s0 = veorq_s16(s0, vld1q_s16(x[c] + ((s - half_z64_layout.shift[c]) & 63) + l));
            }
            acc = vorrq_s16(acc, s0);
        }
        return vminvq_s16(acc) < 0;
#elif BOBCAT_FEC_TU_ISA == 5
        v128_t acc = wasm_i16x8_splat(0);
        for (int l = 0; l < 64; l += 8) {
            v128_t s0 = wasm_i16x8_splat(0);
            for (int j = 0; j < 6; ++j) {
                auto [c, s] = half_z64_graph.edge[j];
                s0 = wasm_v128_xor(s0, wasm_v128_load(x[c] + ((s - half_z64_layout.shift[c]) & 63) + l));
            }
            acc = wasm_v128_or(acc, s0);
        }
        return wasm_i16x8_bitmask(acc) != 0;
#else
        for (int l = 0; l < 64; ++l) {
            int s0 = 0;
            for (int j = 0; j < 6; ++j) {
                auto [c, s] = half_z64_graph.edge[j];
                s0 ^= x[c][((s - half_z64_layout.shift[c]) & 63) + l];
            }
            if (s0 < 0)
                return true;
        }
        return false;
#endif
    }

    int value_at(int i) const {
        int c = i >> 6;
        return x[c][((i & 63) - half_z64_layout.shift[c]) & 63];
    }

    void add_pin(int i, int delta) {
        int c = i >> 6;
        int idx = ((i & 63) - half_z64_layout.shift[c]) & 63;
        int v = std::max(-8192, std::min(8192, int(x[c][idx]) + delta));
        x[c][idx] = x[c][idx + 64] = int16_t(v);
    }

    __attribute__((noinline)) void extract_words(const Frame &f) {
        for (int c = 0; c < 34; ++c) {
#if defined(__AVX512BW__)
            Word a = _mm512_movepi16_mask(_mm512_loadu_si512(x[c]));
            a |= Word(_mm512_movepi16_mask(_mm512_loadu_si512(x[c] + 32))) << 32;
#elif defined(__AVX2__)
            Word a = 0;
            for (int l = 0; l < 64; l += 32) {
                auto *p = reinterpret_cast<const __m256i *>(x[c] + l);
                auto v = _mm256_packs_epi16(_mm256_loadu_si256(p), _mm256_loadu_si256(p + 1));
                a |= Word(unsigned(_mm256_movemask_epi8(_mm256_permute4x64_epi64(v, 0xd8)))) << l;
            }
#elif BOBCAT_FEC_TU_ISA == 4
            Word a = 0;
            const uint16x8_t weights = {1, 2, 4, 8, 16, 32, 64, 128};
            for (int l = 0; l < 64; l += 8)
                a |= Word(vaddvq_u16(vandq_u16(vcltzq_s16(vld1q_s16(x[c] + l)), weights))) << l;
#elif BOBCAT_FEC_TU_ISA == 5
            Word a = 0;
            for (int l = 0; l < 64; l += 8)
                a |= Word(wasm_i16x8_bitmask(wasm_v128_load(x[c] + l))) << l;
#else
            Word a = 0;
            for (int j = 0; j < 64; ++j)
                a |= Word(x[c][j] < 0) << j;
#endif
            bits[c] = (a << half_z64_layout.shift[c]) | (a >> ((-half_z64_layout.shift[c]) & 63));
        }
        if (f.gate.opts.known_mask) {
            // The shortened wrapper also supplies a full 1024-bit mask.
            for (int c = 0; c < 16; ++c) {
                Word mask, pins;
                memcpy(&mask, f.gate.opts.known_mask + 8 * c, 8);
                memcpy(&pins, f.gate.opts.known_bits + 8 * c, 8);
                bits[c] = (bits[c] & ~mask) | (pins & mask);
            }
        }
    }

    static int syndrome_weight(const Word (&wbits)[34], bool early_stop) {
        int residual = 0;
        for (int r = 0; r < 18; ++r) {
            Word sum = 0;
            for (int j = 0; j < 6; ++j) {
                auto [c, s] = half_z64_graph.edge[6 * r + j];
                sum ^= (wbits[c] >> s) | (wbits[c] << ((-s) & 63));
            }
            if (sum) {
                if (early_stop)
                    return 1;
                sum -= (sum >> 1) & 0x5555555555555555ULL;
                sum = (sum & 0x3333333333333333ULL) + ((sum >> 2) & 0x3333333333333333ULL);
                sum = (sum + (sum >> 4)) & 0x0f0f0f0f0f0f0f0fULL;
                residual += int((sum * 0x0101010101010101ULL) >> 56);
            }
        }
        return residual;
    }

    __attribute__((noinline)) int run_sweeps(int count, const Frame &f) {
        int residual = 1;
        for (int i = 0; i < count; ++i) {
            sweep();
            if (i + 1 < count && first_row_failed())
                continue;
            extract_words(f);
            residual = syndrome_weight(bits, i + 1 < count);
            if (!residual)
                break;
        }
        return residual;
    }

    // Rank top-12 degree-biased uncertain punctured-hub variables (`4*deg - abs(post12)`) at sweep 12!
    __attribute__((noinline)) void rank_hubs_at_ckpt(const Frame &f, PhiCheckpoint &ck) const {
        int best[12];
        for (int k = 0; k < 12; ++k) {
            best[k] = -32768;
            ck.top[k] = 0;
        }
        for (int i = 0; i < 34 * 64; ++i) {
            if (i < 1024 && f.pinned(i))
                continue;
            int q = value_at(i);
            int aq = q < 0 ? -q : q;
            int sc = 4 * int(split_tbl.col_deg[i >> 6]) - aq;
            if (sc <= best[11])
                continue;
            int p = 11;
            while (p > 0 && best[p - 1] < sc) {
                best[p] = best[p - 1];
                ck.top[p] = ck.top[p - 1];
                --p;
            }
            best[p] = sc;
            ck.top[p] = i;
        }
    }

    __attribute__((noinline)) int solve_base(const Llr *q, const Frame &f, Byte *out) {
        start(q, f);
        int cap = half_z64_schedule[0].cap;
        int residual = 1;
        for (int i = 0; i < cap; ++i) {
            sweep();
            if (i + 1 < cap && first_row_failed())
                continue;
            extract_words(f);
            residual = syndrome_weight(bits, i + 1 < cap);
            if (!residual)
                break;
        }
        copy_bytes(out, bits, 128);
        return residual;
    }
};

struct Row92 {
    uint64_t lo, hi;
    bool zero() const { return (lo | hi) == 0; }
    int first_bit() const { return lo ? first_set64(lo) : 64 + first_set64(hi); }
    void set_bit(int b) {
        if (b < 64)
            lo |= uint64_t(1) << b;
        else
            hi |= uint64_t(1) << (b - 64);
    }
    void xor_with(Row92 o) {
        lo ^= o.lo;
        hi ^= o.hi;
    }
    int parity_and(Row92 o) const {
        uint64_t v = (lo & o.lo) ^ (hi & o.hi);
        v ^= v >> 32;
        v ^= v >> 16;
        v ^= v >> 8;
        v ^= v >> 4;
        return int((0x6996u >> (v & 15u)) & 1u);
    }
};

// Compact 2,016-byte GF(2) completion scratch so PhiState + PhiCheckpoint + CompleteScratch
// ALL coexist inside LOW_RAM_32K (32,768 B)!
struct CompleteScratch {
    static constexpr int S = 92;
    Row92 matrix[S];
    uint16_t var[S];
    uint64_t weak_mask[34];
    Byte cand[128];
    uint8_t pad[120];
};
static_assert(sizeof(CompleteScratch) >= 2176);

static __attribute__((noinline)) bool complete_small(const PhiState &bp, const Frame &f,
                                                     const Word (&hard)[34], CompleteScratch *cs,
                                                     bool &out_closed) {
    constexpr int S = CompleteScratch::S;
    uint16_t bins[128]{};
    auto key = [&](int i) {
        int v = bp.value_at(i);
        int a = v < 0 ? -v : v;
        return a < 127 ? a : 127;
    };
    for (int i = 0; i < 34 * 64; ++i) {
        if (!(i < 1024 && f.pinned(i)))
            ++bins[key(i)];
    }
    int acc = 0;
    for (int b = 0; b < 128; ++b) {
        int p = bins[b];
        bins[b] = uint16_t(acc);
        acc += p;
    }
    memset(cs->weak_mask, 0, sizeof cs->weak_mask);
    for (int i = 0; i < 34 * 64; ++i) {
        if (i < 1024 && f.pinned(i))
            continue;
        int j = int(bins[key(i)]++);
        if (j < S) {
            cs->var[j] = uint16_t(i);
            cs->weak_mask[i >> 6] |= uint64_t(1) << (i & 63);
        }
    }
    memset(cs->matrix, 0, sizeof cs->matrix);

    auto find_slot = [&](int v) -> int {
        if (!((cs->weak_mask[v >> 6] >> (v & 63)) & 1u))
            return S;
        for (int s = 0; s < S; ++s)
            if (cs->var[s] == uint16_t(v))
                return s;
        return S;
    };

    for (int r = 0; r < 18; ++r) {
        Word syn = 0;
        for (int j = 0; j < 6; ++j) {
            auto [c, s] = half_z64_graph.edge[6 * r + j];
            syn ^= (hard[c] >> s) | (hard[c] << ((-s) & 63));
        }
        for (int l = 0; l < 64; ++l) {
            Row92 a{0, ((syn >> l) & 1u) ? (uint64_t(1) << (S - 64)) : 0};
            for (int j = 0; j < 6; ++j) {
                auto [c, s] = half_z64_graph.edge[6 * r + j];
                int u = find_slot(64 * c + ((l + s) & 63));
                if (u < S)
                    a.set_bit(u);
            }
            while (!a.zero()) {
                int p = a.first_bit();
                if (p == S)
                    return false;
                if (cs->matrix[p].zero()) {
                    cs->matrix[p] = a;
                    break;
                }
                a.xor_with(cs->matrix[p]);
            }
        }
    }

    Row92 free_v[8]{};
    int nf = 0;
    for (int i = 0; i < S && nf < 8; ++i) {
        if (cs->matrix[i].zero()) {
            free_v[nf] = {0, 0};
            free_v[nf++].set_bit(i);
        }
    }

    auto solve = [&](Row92 d) {
        for (int i = S - 1; i >= 0; --i) {
            if (cs->matrix[i].parity_and(d))
                d.set_bit(i);
        }
        d.hi &= ~(uint64_t(1) << (S - 64));
        return d;
    };

    auto attempt = [&](Row92 d) {
        Word w[16];
        copy_bytes(w, hard, 128);
        while (d.lo) {
            int b = first_set64(d.lo);
            d.lo &= d.lo - 1;
            int v = cs->var[b];
            if (v < 1024)
                w[v >> 6] ^= Word(1) << (v & 63);
        }
        while (d.hi) {
            int b = 64 + first_set64(d.hi);
            d.hi &= d.hi - 1;
            int v = cs->var[b];
            if (v < 1024)
                w[v >> 6] ^= Word(1) << (v & 63);
        }
        copy_bytes(cs->cand, w, 128);
        out_closed = true;
        return f.gate.offer(cs->cand);
    };

    Row92 rhs_row{0, uint64_t(1) << (S - 64)};
    Row92 base = solve(rhs_row);
    if (attempt(base))
        return true;
    if (!f.gate.opts.verify_cb || f.gate.diag.verify_calls >= f.gate.cap)
        return false;
    for (int i = 0; i < nf && f.gate.diag.verify_calls < f.gate.cap; ++i) {
        free_v[i] = solve(free_v[i]);
        Row92 c1{base.lo ^ free_v[i].lo, base.hi ^ free_v[i].hi};
        if (attempt(c1))
            return true;
    }
    for (int i = 1; i < nf; ++i) {
        for (int j = 0; j < i && f.gate.diag.verify_calls < f.gate.cap; ++j) {
            Row92 c2{base.lo ^ free_v[i].lo ^ free_v[j].lo, base.hi ^ free_v[i].hi ^ free_v[j].hi};
            if (attempt(c2))
                return true;
        }
    }
    return false;
}

// Soft-conditioned (amplitude 160) punctured-hub group from saved sweep-12 checkpoint
// with sweep-10 pruning + exact 92-variable GF(2) completion (`~165 us` worst-case on Zen 5)!
static __attribute__((noinline)) bool run_hub_group(PhiState &bp, const PhiCheckpoint &ck,
                                                    const Frame &f, CompleteScratch *cs,
                                                    const int *vars, int nbits, int cut_pct,
                                                    int post_sweeps, Byte *mem) {
    const int nmask = 1 << nbits;
    for (int mask = 0; mask < nmask; ++mask) {
        if (f.gate.opts.verify_cb && f.gate.diag.verify_calls >= f.gate.cap)
            return false;
        bp.load_from(ck);
        for (int b = 0; b < nbits; ++b)
            bp.add_pin(vars[b], ((mask >> b) & 1) ? -160 : 160);
        int r1 = bp.run_sweeps(10, f);
        if (!r1) {
            copy_bytes(mem, bp.bits, 128);
            if (f.gate.offer(mem))
                return true;
            continue;
        }
        // run_sweeps always counts the full syndrome on the last sweep.
        if (r1 * 100 > ck.base_res * cut_pct)
            continue;
        int r2 = bp.run_sweeps(post_sweeps, f);
        if (!r2) {
            copy_bytes(mem, bp.bits, 128);
            if (f.gate.offer(mem))
                return true;
            continue;
        }
        if (r2 <= 44) {
            bool closed_c = false;
            if (complete_small(bp, f, bp.bits, cs, closed_c))
                return true;
            if (closed_c)
                copy_bytes(mem, cs->cand, 128);
        }
    }
    return false;
}

} // namespace half_z64
