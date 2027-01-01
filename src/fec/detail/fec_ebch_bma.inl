/*
 * Bobcat (BOBCAT_1.0) — Short Family (`2 <= k < n <= 96`) 6-ISA Zero-Table `eBCH-BMA` Solver
 * Included strictly inside `namespace { ... }` of each isolated ISA TU (`0` COMDATs!).
 *
 * Pre-31 Dec 2005 Classical Prior-Art Provenance:
 *   - Hocquenghem (1959), Bose & Ray-Chaudhuri (1960): Shortened/extended eBCH codes.
 *   - Taipale & Pursley (1991), Kaneko et al. (1994): Soft-decision ML optimality lower bounds.
 *   - Fossorier & Lin (1995): Ordered Statistics Decoding (OSD) over Most Reliable Basis (MRB).
 *   - Valembois & Fossorier (2004): Box-and-Match Algorithm (BMA) with control-band syndrome
 *     hashing and cost-threshold pruning.
 *
 * Fits strictly inside `<= 32,768 B` L1 across all 6 ISAs (`Scalar`, `SSSE3`, `AVX2`,
 * `AVX512F+BW+VL`, `ARMv8.0-A NEON`, `WASM_SIMD128`) with 100% bit-exact cross-ISA parity,
 * `0` floating-point instructions, `0` heap allocations, and `0` ZMM/Q stack spills.
 */

namespace ebch_impl {

BOBCAT_FEC_SCALAR_FN inline uint8_t short_exp_lut_u8(uint8_t idx) noexcept {
    const unsigned g = static_cast<unsigned>(idx) >> 3u;
    uint64_t w = 0ULL;
    if (g < 16u) {
        if (g < 8u) {
            if (g < 4u) {
                w = (g < 2u) ? ((g == 0u) ? 0x73777c828a95a5c8ULL : 0x5c5e616365686b6fULL)
                             : ((g == 2u) ? 0x505152545557595aULL : 0x4748494a4b4c4d4fULL);
            } else {
                w = (g < 6u) ? ((g == 4u) ? 0x4041424343444546ULL : 0x3a3b3c3c3d3e3f3fULL)
                             : ((g == 6u) ? 0x363637373839393aULL : 0x3132323333343435ULL);
            }
        } else {
            if (g < 12u) {
                w = (g < 10u) ? ((g == 8u)  ? 0x2e2e2e2f2f303031ULL : 0x2a2a2b2b2c2c2d2dULL)
                              : ((g == 10u) ? 0x272728282829292aULL : 0x2424252525262626ULL);
            } else {
                w = (g < 14u) ? ((g == 12u) ? 0x2121222222232323ULL : 0x1e1f1f1f20202021ULL)
                              : ((g == 14u) ? 0x1c1c1d1d1d1d1e1eULL : 0x1a1a1a1a1b1b1b1cULL);
            }
        }
    } else {
        if (g < 24u) {
            if (g < 20u) {
                w = (g < 18u) ? ((g == 16u) ? 0x1718181818191919ULL : 0x1515161616161717ULL)
                              : ((g == 18u) ? 0x1313141414141515ULL : 0x1111121212121313ULL);
            } else {
                w = (g < 22u) ? ((g == 20u) ? 0x0f10101010101111ULL : 0x0e0e0e0e0e0f0f0fULL)
                              : ((g == 22u) ? 0x0c0c0c0c0d0d0d0dULL : 0x0a0a0a0b0b0b0b0cULL);
            }
        } else {
            if (g < 28u) {
                w = (g < 26u) ? ((g == 24u) ? 0x0809090909090a0aULL : 0x0707070708080808ULL)
                              : ((g == 26u) ? 0x0506060606060607ULL : 0x0404040405050505ULL);
            } else {
                w = (g < 30u) ? ((g == 28u) ? 0x0203030303030304ULL : 0x0101010102020202ULL)
                              : ((g == 30u) ? 0x0000000000000101ULL : 0x0000000000000000ULL);
            }
        }
    }
    return static_cast<uint8_t>((w >> ((static_cast<unsigned>(idx) & 7u) * 8u)) & 0xFFu);
}

__attribute__((always_inline)) inline uint64_t mov_u64_scalar(uint64_t v) noexcept {
#if defined(__aarch64__) && defined(__clang__)
    __asm__("" : "+r"(v));
#endif
    return v;
}

__attribute__((always_inline)) inline uint64_t xor_u64_scalar(uint64_t a, uint64_t b) noexcept {
    return mov_u64_scalar(a ^ b);
}

// A set bit is present at each call site.
__attribute__((always_inline)) inline int scan_low_bit(uint32_t x) noexcept {
    return wire::formula::ctz64_wire(x);
}

#if (BOBCAT_FEC_TU_ISA == 4) && defined(__GNUC__) && !defined(__clang__)
  #define BOBCAT_EBCH_HOT_FN BOBCAT_FEC_SCALAR_FN
#else
  #define BOBCAT_EBCH_HOT_FN
#endif

struct ShortTopList64 {
    static constexpr int kMaxCap = 72;
    int      cap;
    int      cnt;
    int      cut;
    // Costs are bounded by 96 * 127. Keep the two-word messages stationary
    // and shift only their four-byte ranking entries on insertion.
    struct Entry { int16_t cost; uint16_t slot; };
    Entry order[kMaxCap];
    int cost(int i) const noexcept { return order[i].cost; }
    uint64_t lo(int i) const noexcept { return u0[order[i].slot]; }
    uint64_t hi(int i) const noexcept { return u1[order[i].slot]; }
    uint64_t u0[kMaxCap];
    uint64_t u1[kMaxCap];

    BOBCAT_EBCH_HOT_FN void init(int cap_use = 64) noexcept {
        cap = (cap_use > 0 && cap_use <= kMaxCap) ? cap_use : 64;
        cnt = 0;
        cut = 1000000000;
    }

    // Stable cost-indexed deduplication and insertion.
    // Because every candidate's cost `c` is its exact unperturbed L1 discrepancy against `clean_rx`,
    // any duplicate `(word_lo, word_hi)` already in the list MUST have `cost[k] == c`!
    BOBCAT_EBCH_HOT_FN void offer(int c, uint64_t word_lo, uint64_t word_hi) noexcept {
        if (c >= cut) return;
        int pos = cnt;
        while (pos >= 4 && cost(pos - 4) > c) pos -= 4;
        while (pos && cost(pos - 1) > c) --pos;
        for (int k = pos - 1; k >= 0 && cost(k) == c; --k)
            if (lo(k) == word_lo && hi(k) == word_hi) return;
        const int last = cnt < cap ? cnt : cap - 1;
        const unsigned slot = cnt < cap ? unsigned(cnt++) : order[last].slot;
        if (last > pos)
            __builtin_memmove(order + pos + 1, order + pos, sizeof(Entry) * (last - pos));
        order[pos] = {int16_t(c), uint16_t(slot)};
        u0[slot] = word_lo;
        u1[slot] = word_hi;
        if (cnt == cap) cut = cost(cap - 1);
    }
};

// Pure leaf SIMD lower-bound filter functions (return scalar bitmask in GPR so ZERO SIMD
// registers are live across `offer_cand` calls -> 0 `%zmm` and 0 ARM64 `Q` stack spills!).
#if (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 3)
__attribute__((noinline)) uint32_t simd_filter32_x86(
    const uint8_t (*row_t)[128],
    const uint8_t (*nib_lut)[16],
    const int16_t *dc_ev_ptr,
    const int16_t *dc_od_ptr,
    const uint8_t bm_bytes[8],
    int nb,
    int j_even,
    int base_sc,
    int cut_clamped) noexcept {
    const __m256i m0f   = _mm256_set1_epi8(0x0F);
    const __m256i m00ff = _mm256_set1_epi16(0x00FF);
    __m256i acc_ev = _mm256_setzero_si256();
    __m256i acc_od = _mm256_setzero_si256();

    for (int b = 0; b < nb; ++b) {
        const __m256i raw  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(&row_t[b][j_even]));
        const __m256i v    = _mm256_xor_si256(raw, _mm256_set1_epi8(static_cast<char>(bm_bytes[b])));
        const __m256i lo_n = _mm256_and_si256(v, m0f);
        const __m256i hi_n = _mm256_and_si256(_mm256_srli_epi16(v, 4), m0f);
        const __m256i lut0 = _mm256_broadcastsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i *>(nib_lut[2 * b])));
        const __m256i lut1 = _mm256_broadcastsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i *>(nib_lut[2 * b + 1])));
        const __m256i clo  = _mm256_shuffle_epi8(lut0, lo_n);
        const __m256i chi  = _mm256_shuffle_epi8(lut1, hi_n);
        acc_ev = _mm256_add_epi16(acc_ev, _mm256_add_epi16(_mm256_and_si256(clo, m00ff), _mm256_and_si256(chi, m00ff)));
        acc_od = _mm256_add_epi16(acc_od, _mm256_add_epi16(_mm256_srli_epi16(clo, 8), _mm256_srli_epi16(chi, 8)));
    }

    const __m256i v_base = _mm256_set1_epi16(static_cast<int16_t>(base_sc));
    const __m256i v_cut  = _mm256_set1_epi16(static_cast<int16_t>(cut_clamped));
    const __m256i dev    = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dc_ev_ptr + (j_even >> 1)));
    const __m256i dod    = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dc_od_ptr + (j_even >> 1)));
    const __m256i tev    = _mm256_adds_epi16(dev, _mm256_adds_epi16(v_base, _mm256_slli_epi16(acc_ev, 1)));
    const __m256i tod    = _mm256_adds_epi16(dod, _mm256_adds_epi16(v_base, _mm256_slli_epi16(acc_od, 1)));
    const __m256i cev    = _mm256_cmpgt_epi16(v_cut, tev);
    const __m256i cod    = _mm256_cmpgt_epi16(v_cut, tod);
    const __m256i comb   = _mm256_or_si256(_mm256_and_si256(cev, m00ff), _mm256_andnot_si256(m00ff, cod));
    return static_cast<uint32_t>(_mm256_movemask_epi8(comb));
}
#elif BOBCAT_FEC_TU_ISA == 1
__attribute__((noinline)) uint32_t simd_filter16_ssse3(
    const uint8_t (*row_t)[128],
    const uint8_t (*nib_lut)[16],
    const int16_t *dc_ev_ptr,
    const int16_t *dc_od_ptr,
    const uint8_t bm_bytes[8],
    int nb,
    int j_even,
    int base_sc,
    int cut_clamped) noexcept {
    const __m128i m0f   = _mm_set1_epi8(0x0F);
    const __m128i m00ff = _mm_set1_epi16(0x00FF);
    __m128i acc_ev = _mm_setzero_si128();
    __m128i acc_od = _mm_setzero_si128();

    for (int b = 0; b < nb; ++b) {
        const __m128i raw  = _mm_loadu_si128(reinterpret_cast<const __m128i *>(&row_t[b][j_even]));
        const __m128i v    = _mm_xor_si128(raw, _mm_set1_epi8(static_cast<char>(bm_bytes[b])));
        const __m128i lo_n = _mm_and_si128(v, m0f);
        const __m128i hi_n = _mm_and_si128(_mm_srli_epi16(v, 4), m0f);
        const __m128i lut0 = _mm_load_si128(reinterpret_cast<const __m128i *>(nib_lut[2 * b]));
        const __m128i lut1 = _mm_load_si128(reinterpret_cast<const __m128i *>(nib_lut[2 * b + 1]));
        const __m128i clo  = _mm_shuffle_epi8(lut0, lo_n);
        const __m128i chi  = _mm_shuffle_epi8(lut1, hi_n);
        acc_ev = _mm_add_epi16(acc_ev, _mm_add_epi16(_mm_and_si128(clo, m00ff), _mm_and_si128(chi, m00ff)));
        acc_od = _mm_add_epi16(acc_od, _mm_add_epi16(_mm_srli_epi16(clo, 8), _mm_srli_epi16(chi, 8)));
    }

    const __m128i v_base = _mm_set1_epi16(static_cast<int16_t>(base_sc));
    const __m128i v_cut  = _mm_set1_epi16(static_cast<int16_t>(cut_clamped));
    const __m128i dev    = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dc_ev_ptr + (j_even >> 1)));
    const __m128i dod    = _mm_loadu_si128(reinterpret_cast<const __m128i *>(dc_od_ptr + (j_even >> 1)));
    const __m128i tev    = _mm_adds_epi16(dev, _mm_adds_epi16(v_base, _mm_slli_epi16(acc_ev, 1)));
    const __m128i tod    = _mm_adds_epi16(dod, _mm_adds_epi16(v_base, _mm_slli_epi16(acc_od, 1)));
    const __m128i cev    = _mm_cmpgt_epi16(v_cut, tev);
    const __m128i cod    = _mm_cmpgt_epi16(v_cut, tod);
    const __m128i comb   = _mm_or_si128(_mm_and_si128(cev, m00ff), _mm_andnot_si128(m00ff, cod));
    return static_cast<uint32_t>(_mm_movemask_epi8(comb)) & 0xFFFFu;
}
#elif BOBCAT_FEC_TU_ISA == 4
__attribute__((noinline)) uint32_t simd_filter16_neon(
    const uint8_t (*row_t)[128],
    const uint8_t (*nib_lut)[16],
    const int16_t *dc_contig_ptr,
    uint64_t bm,
    int nb,
    int j_even,
    int base_sc,
    int cut_clamped) noexcept {
    const uint8x16_t m0f = vdupq_n_u8(0x0F);
    uint16x8_t acc_lo = vdupq_n_u16(0);
    uint16x8_t acc_hi = vdupq_n_u16(0);

    for (int b = 0; b < nb; ++b) {
        const uint8_t bmb     = static_cast<uint8_t>((bm >> (8 * b)) & 0xFFULL);
        const uint8x16_t raw  = vld1q_u8(&row_t[b][j_even]);
        const uint8x16_t v    = veorq_u8(raw, vdupq_n_u8(bmb));
        const uint8x16_t lut0 = vld1q_u8(nib_lut[2 * b]);
        const uint8x16_t lut1 = vld1q_u8(nib_lut[2 * b + 1]);
        const uint8x16_t clo  = vqtbl1q_u8(lut0, vandq_u8(v, m0f));
        const uint8x16_t chi  = vqtbl1q_u8(lut1, vshrq_n_u8(v, 4));
        acc_lo = vaddq_u16(acc_lo, vaddl_u8(vget_low_u8(clo), vget_low_u8(chi)));
        acc_hi = vaddq_u16(acc_hi, vaddl_high_u8(clo, chi));
    }

    const int16x8_t v_base = vdupq_n_s16(static_cast<int16_t>(base_sc));
    const int16x8_t v_cut  = vdupq_n_s16(static_cast<int16_t>(cut_clamped));
    const int16x8_t dlo    = vld1q_s16(dc_contig_ptr + j_even);
    const int16x8_t dhi    = vld1q_s16(dc_contig_ptr + j_even + 8);
    const int16x8_t tlo    = vqaddq_s16(dlo, vqaddq_s16(v_base, vreinterpretq_s16_u16(vshlq_n_u16(acc_lo, 1))));
    const int16x8_t thi    = vqaddq_s16(dhi, vqaddq_s16(v_base, vreinterpretq_s16_u16(vshlq_n_u16(acc_hi, 1))));
    const uint16x8_t clo_m = vcgtq_s16(v_cut, tlo);
    const uint16x8_t chi_m = vcgtq_s16(v_cut, thi);
    const uint8x16_t packed = vuzp1q_u8(vreinterpretq_u8_u16(clo_m), vreinterpretq_u8_u16(chi_m));
    if (vmaxvq_u8(packed) == 0u) return 0u;
    const uint8x16_t bw = vandq_u8(packed, vreinterpretq_u8_u64(vdupq_n_u64(0x8040201008040201ULL)));
    return static_cast<uint32_t>(vaddv_u8(vget_low_u8(bw))) |
           (static_cast<uint32_t>(vaddv_u8(vget_high_u8(bw))) << 8u);
}
#elif BOBCAT_FEC_TU_ISA == 5
__attribute__((noinline)) uint32_t simd_filter16_wasm(
    const uint8_t (*row_t)[128],
    const uint8_t (*nib_lut)[16],
    const int16_t *dc_ev_ptr,
    const int16_t *dc_od_ptr,
    const uint8_t bm_bytes[8],
    int nb,
    int j_even,
    int base_sc,
    int cut_clamped) noexcept {
    const v128_t m0f   = wasm_i8x16_splat(0x0F);
    const v128_t m00ff = wasm_i16x8_splat(0x00FF);
    v128_t acc_ev = wasm_i16x8_splat(0);
    v128_t acc_od = wasm_i16x8_splat(0);

    for (int b = 0; b < nb; ++b) {
        const v128_t raw  = wasm_v128_load(&row_t[b][j_even]);
        const v128_t v    = wasm_v128_xor(raw, wasm_i8x16_splat(static_cast<int8_t>(bm_bytes[b])));
        const v128_t lo_n = wasm_v128_and(v, m0f);
        const v128_t hi_n = wasm_v128_and(wasm_u16x8_shr(v, 4), m0f);
        const v128_t lut0 = wasm_v128_load(nib_lut[2 * b]);
        const v128_t lut1 = wasm_v128_load(nib_lut[2 * b + 1]);
        const v128_t clo  = nibble_lookup(lut0, lo_n);
        const v128_t chi  = nibble_lookup(lut1, hi_n);
        acc_ev = wasm_i16x8_add(acc_ev, wasm_i16x8_add(wasm_v128_and(clo, m00ff), wasm_v128_and(chi, m00ff)));
        acc_od = wasm_i16x8_add(acc_od, wasm_i16x8_add(wasm_u16x8_shr(clo, 8), wasm_u16x8_shr(chi, 8)));
    }

    const v128_t v_base = wasm_i16x8_splat(static_cast<int16_t>(base_sc));
    const v128_t v_cut  = wasm_i16x8_splat(static_cast<int16_t>(cut_clamped));
    const v128_t dev    = wasm_v128_load(dc_ev_ptr + (j_even >> 1));
    const v128_t dod    = wasm_v128_load(dc_od_ptr + (j_even >> 1));
    const v128_t tev    = wasm_i16x8_add_sat(dev, wasm_i16x8_add_sat(v_base, wasm_i16x8_shl(acc_ev, 1)));
    const v128_t tod    = wasm_i16x8_add_sat(dod, wasm_i16x8_add_sat(v_base, wasm_i16x8_shl(acc_od, 1)));
    const v128_t cev    = wasm_i16x8_gt(v_cut, tev);
    const v128_t cod    = wasm_i16x8_gt(v_cut, tod);
    const v128_t comb   = wasm_v128_bitselect(cev, cod, m00ff);
    return static_cast<uint32_t>(wasm_i8x16_bitmask(comb)) & 0xFFFFu;
}
#endif

// Leaf SIMD GF(2) pivot elimination across 64-bit parity rows (`pw == 1`):
// Process eight, four, or two complete rows at a time.
#if BOBCAT_FEC_TU_ISA == 5
__attribute__((noinline))
#endif
inline void pivot_rows_pw1_simd(uint64_t *mat, int k_act, int piv_r, uint64_t cbit) noexcept {
    const uint64_t p_orig = mat[piv_r];
    const uint64_t p_clr  = p_orig & ~cbit;
    int r = 0;
#if BOBCAT_FEC_TU_ISA == 3
    const __m512i vc = _mm512_set1_epi64(static_cast<long long>(cbit));
    const __m512i vp = _mm512_set1_epi64(static_cast<long long>(p_clr));
    for (; r + 8 <= k_act; r += 8) {
        const __m512i row = _mm512_loadu_si512(mat + r);
        const __mmask8 hit = _mm512_test_epi64_mask(row, vc);
        _mm512_storeu_si512(mat + r, _mm512_mask_xor_epi64(row, hit, row, vp));
    }
#elif BOBCAT_FEC_TU_ISA == 1
    const __m128i vc = _mm_set1_epi64x(static_cast<long long>(cbit));
    const __m128i vp = _mm_set1_epi64x(static_cast<long long>(p_clr));
    for (; r + 2 <= k_act; r += 2) {
        const __m128i row = _mm_loadu_si128(reinterpret_cast<const __m128i *>(mat + r));
        const __m128i eq = _mm_cmpeq_epi32(_mm_and_si128(row, vc), vc);
        const __m128i hit = _mm_and_si128(eq, _mm_shuffle_epi32(eq, 0xb1));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(mat + r),
                         _mm_xor_si128(row, _mm_and_si128(hit, vp)));
    }
#elif BOBCAT_FEC_TU_ISA == 2
    const __m256i vc = _mm256_set1_epi64x(static_cast<long long>(cbit));
    const __m256i vp = _mm256_set1_epi64x(static_cast<long long>(p_clr));
    for (; r + 4 <= k_act; r += 4) {
        const __m256i row = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(mat + r));
        const __m256i hit = _mm256_cmpeq_epi64(_mm256_and_si256(row, vc), vc);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(mat + r),
                            _mm256_xor_si256(row, _mm256_and_si256(hit, vp)));
    }
#elif BOBCAT_FEC_TU_ISA == 4
    const uint64x2_t vc = vdupq_n_u64(cbit);
    const uint64x2_t vp = vdupq_n_u64(p_clr);
    for (; r + 2 <= k_act; r += 2) {
        const uint64x2_t row = vld1q_u64(mat + r);
        const uint64x2_t hit = vceqq_u64(vandq_u64(row, vc), vc);
        vst1q_u64(mat + r, veorq_u64(row, vandq_u64(hit, vp)));
    }
#elif BOBCAT_FEC_TU_ISA == 5
    const v128_t vc = wasm_i64x2_splat(static_cast<int64_t>(cbit));
    const v128_t vp = wasm_i64x2_splat(static_cast<int64_t>(p_clr));
    for (; r + 2 <= k_act; r += 2) {
        const v128_t row = wasm_v128_load(mat + r);
        const v128_t hit = wasm_i64x2_eq(wasm_v128_and(row, vc), vc);
        wasm_v128_store(mat + r, wasm_v128_xor(row, wasm_v128_and(hit, vp)));
    }
#endif
    BOBCAT_FEC_NOVEC_LOOP
    for (; r < k_act; ++r) {
        const uint64_t m = uint64_t{0} - static_cast<uint64_t>((mat[r] & cbit) != 0ULL);
        mat[r] ^= (p_clr & m);
    }
    mat[piv_r] = p_orig;
}

// Leaf 6-ISA SIMD `byte_cost[0..nb_par-1][256]` builder (`<= 2` vector regs -> `0` spills!):
#if BOBCAT_FEC_TU_ISA == 5
__attribute__((noinline))
#endif
inline void build_byte_cost_simd(
    uint16_t (*byte_cost)[256],
    const uint8_t *np_w,
    int nb_par) noexcept {
    for (int B = 0; B < nb_par; ++B) {
        uint16_t *bc = byte_cost[B];
        bc[0] = 0u;
        for (int b = 0; b < 4; ++b) {
            const uint16_t w = static_cast<uint16_t>(np_w[8 * B + b]);
            const int step = 1 << b;
            BOBCAT_FEC_NOVEC_LOOP
            for (int mask = 0; mask < step; ++mask) {
                bc[step + mask] = static_cast<uint16_t>(bc[mask] + w);
            }
        }
#if (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 3)
        for (int b = 4; b < 8; ++b) {
            const __m256i vw = _mm256_set1_epi16(static_cast<int16_t>(np_w[8 * B + b]));
            const int step = 1 << b;
            for (int mask = 0; mask < step; mask += 16) {
                const __m256i vs = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(bc + mask));
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(bc + step + mask), _mm256_add_epi16(vs, vw));
            }
        }
#elif BOBCAT_FEC_TU_ISA == 1
        for (int b = 4; b < 8; ++b) {
            const __m128i vw = _mm_set1_epi16(static_cast<int16_t>(np_w[8 * B + b]));
            const int step = 1 << b;
            for (int mask = 0; mask < step; mask += 8) {
                const __m128i vs = _mm_loadu_si128(reinterpret_cast<const __m128i *>(bc + mask));
                _mm_storeu_si128(reinterpret_cast<__m128i *>(bc + step + mask), _mm_add_epi16(vs, vw));
            }
        }
#elif BOBCAT_FEC_TU_ISA == 4
        for (int b = 4; b < 8; ++b) {
            const uint16x8_t vw = vdupq_n_u16(static_cast<uint16_t>(np_w[8 * B + b]));
            const int step = 1 << b;
            for (int mask = 0; mask < step; mask += 8) {
                const uint16x8_t vs = vld1q_u16(bc + mask);
                vst1q_u16(bc + step + mask, vaddq_u16(vs, vw));
            }
        }
#elif BOBCAT_FEC_TU_ISA == 5
        for (int b = 4; b < 8; ++b) {
            const v128_t vw = wasm_i16x8_splat(static_cast<int16_t>(np_w[8 * B + b]));
            const int step = 1 << b;
            for (int mask = 0; mask < step; mask += 8) {
                const v128_t vs = wasm_v128_load(bc + mask);
                wasm_v128_store(bc + step + mask, wasm_i16x8_add(vs, vw));
            }
        }
#else
        for (int b = 4; b < 8; ++b) {
            const uint16_t w = static_cast<uint16_t>(np_w[8 * B + b]);
            const int step = 1 << b;
            BOBCAT_FEC_NOVEC_LOOP
            for (int mask = 0; mask < step; ++mask) {
                bc[step + mask] = static_cast<uint16_t>(bc[mask] + w);
            }
        }
#endif
    }
}

struct alignas(64) EbchShortWorkspaceL1 {
    static constexpr int S   = 11;
    static constexpr int CAP = 1816;

    ShortTopList64      top;
    alignas(64) int16_t simd_dc_contig[128];

    // Disjoint lifetime union: `simd` tables are strictly built/used inside `order_two`/`order_three`,
    // while `bma_pool` (`box_tup`, `link`, `bkt_min_q`) is strictly used inside `box_pass`.
    union {
        struct {
            alignas(64) uint8_t row_t_byte[8][128];
            alignas(64) int16_t simd_dc_ev[64];
            alignas(64) int16_t simd_dc_od[64];
            alignas(64) uint8_t nib_lut[16][16];
        } simd;
        struct {
            uint32_t           box_tup[CAP + 2];
            uint16_t           link[CAP + 2];
            alignas(8) uint8_t bkt_min_q[(1 << S) + 8];
        } bma_pool;
    } u_stage;

    uint16_t            byte_cost[12][256];
    uint64_t            nib_u0[12][16];
    // Two parity words imply m >= 65, so at most 31 active rows.
    uint64_t            mat_pool[96];
    uint64_t            item_np[100][2];
    uint64_t            item_u0[100];

    int8_t              y_log[96];
    uint8_t             abs_y[96];
    uint8_t             np_w_tmp[96];
    uint64_t            sign_y[2];
    int16_t             llr_free[96];
    int16_t             llr_pert[96];

    int                 n_act;
    int                 k_act;
    int                 m;
    int                 pw;
    int                 nb_par;
    int                 s_eff;
    int                 length;
    int                 box_size;
    int                 min_box_prune;
    int                 remaining;
    uint8_t             last_clean_p;
    uint8_t             last_end_p;
    uint8_t             last_resume_i;
    int                 pivot_base_cost;
    int                 order2_lb;
    int                 order3_lb;
    bool                all_nonneg_dc;
    bool                all_nonneg_prune;
    bool                mono_prune;
    bool                fast_u0_only;
    bool                simd_tables_ready;
    bool                head_zeroed;
    uint16_t            target;
    uint16_t            extra_valid_mask;
    uint16_t            swapped_np_cnt;
    uint8_t             act_orig_col[96];
    uint64_t            pinned_u[2];
    uint64_t            pinned_par[2];
    uint64_t            base_np[2];
    uint64_t            np_sign[2];
    uint64_t            base_piv_u0;
    uint64_t            base_sys_u[2];
    uint16_t            piv_col[96];
    uint16_t            nonpiv_col[96];
    uint16_t            swapped_np_slot[96];
    uint16_t            extra_slot[S];
    int16_t             index[100];
    uint16_t            label[100];
    int16_t             delta_cost[100];
    int16_t             prune_cost[100];
    int16_t             pref_min_prune[100];
    int16_t             suf_min_prune[101];

    // Disjoint lifetime union: `setup` (`code` + `act_parity`) is read strictly during
    // initial unpack + `init_mrb` (`pass == 0`), while `head` is zeroed & used strictly inside `box_pass`!
    union {
        struct {
            wire::EbchShortCode code;
            uint64_t            act_parity[96][2];
        } setup;
        uint16_t head[(1 << S) + 2];
    } u_mem;

    inline uint64_t *row_ptr(int r) noexcept { return mat_pool + r * pw; }
    inline const uint64_t *row_ptr(int r) const noexcept { return mat_pool + r * pw; }

    BOBCAT_EBCH_HOT_FN inline uint16_t sig_of(const uint64_t *np_vec) const noexcept {
        unsigned v = 0u;
        for (int t = 0; t < s_eff; ++t) {
            const unsigned c = extra_slot[t];
            v |= static_cast<unsigned>((np_vec[c >> 6] >> (c & 63)) & 1ULL) << t;
        }
        return static_cast<uint16_t>(v & extra_valid_mask);
    }

    // Exact 16-bit byte-sliced soft parity discrepancy (`<= 6` L1 lookups for `m <= 48`!)
    BOBCAT_EBCH_HOT_FN __attribute__((always_inline)) inline int np_metric_w1(uint64_t np0) const noexcept {
        const uint64_t miss = xor_u64_scalar(np0, np_sign[0]);
        if (nb_par == 6) {
            return static_cast<int>(byte_cost[0][static_cast<uint8_t>(miss)])
                 + static_cast<int>(byte_cost[1][static_cast<uint8_t>(miss >> 8u)])
                 + static_cast<int>(byte_cost[2][static_cast<uint8_t>(miss >> 16u)])
                 + static_cast<int>(byte_cost[3][static_cast<uint8_t>(miss >> 24u)])
                 + static_cast<int>(byte_cost[4][static_cast<uint8_t>(miss >> 32u)])
                 + static_cast<int>(byte_cost[5][static_cast<uint8_t>(miss >> 40u)]);
        }
        if (nb_par >= 2 && nb_par <= 4) {
            int cost = byte_cost[0][uint8_t(miss)] + byte_cost[1][uint8_t(miss >> 8)];
            if (nb_par >= 3) cost += byte_cost[2][uint8_t(miss >> 16)];
            if (nb_par == 4) cost += byte_cost[3][uint8_t(miss >> 24)];
            return cost;
        }
        int s = 0;
        BOBCAT_FEC_NOVEC_LOOP
        for (int b = 0; b < nb_par; ++b) {
            s += static_cast<int>(byte_cost[b][static_cast<uint8_t>(miss >> (8 * b))]);
        }
        return s;
    }

    BOBCAT_FEC_SCALAR_FN inline int np_metric(const uint64_t *np_vec) const noexcept {
        if (pw == 1) return np_metric_w1(np_vec[0]);
        const uint64_t m0 = xor_u64_scalar(np_vec[0], np_sign[0]);
        const uint64_t m1 = xor_u64_scalar(np_vec[1], np_sign[1]);
        int s = 0;
        BOBCAT_FEC_NOVEC_LOOP
        for (int b = 0; b < 8; ++b) {
            s += static_cast<int>(byte_cost[b][static_cast<uint8_t>(m0 >> (8 * b))]);
        }
        BOBCAT_FEC_NOVEC_LOOP
        for (int b = 8; b < nb_par; ++b) {
            s += static_cast<int>(byte_cost[b][static_cast<uint8_t>(m1 >> (8 * (b - 8)))]);
        }
        return s;
    }

    inline void pivot_row(int piv_r, int piv_c) noexcept {
        const int cw = piv_c >> 6;
        const uint64_t cbit = uint64_t{1} << (piv_c & 63);
        if (pw == 1) {
            pivot_rows_pw1_simd(mat_pool, k_act, piv_r, cbit);
        } else {
            const uint64_t p0 = mat_pool[2 * piv_r + 0], p1 = mat_pool[2 * piv_r + 1];
            uint64_t c0 = p0, c1 = p1;
            if (cw == 0) c0 &= ~cbit; else c1 &= ~cbit;
            BOBCAT_FEC_NOVEC_LOOP
            for (int r = 0; r < k_act; ++r) {
                const uint64_t m_hit = uint64_t{0} - static_cast<uint64_t>((mat_pool[2 * r + cw] & cbit) != 0ULL);
                mat_pool[2 * r + 0] ^= (c0 & m_hit);
                mat_pool[2 * r + 1] ^= (c1 & m_hit);
            }
            mat_pool[2 * piv_r + 0] = p0;
            mat_pool[2 * piv_r + 1] = p1;
        }
    }

    BOBCAT_EBCH_HOT_FN __attribute__((always_inline)) inline void offer_cand_u0_fast(
        int total_cost, uint64_t np0, uint64_t piv_u0_xor) noexcept {
        if (total_cost >= top.cut) return;
        uint64_t u0 = base_piv_u0 ^ piv_u0_xor;
        if (nb_par == 6) {
            u0 ^= nib_u0[0][np0 & 0xFULL]
                ^ nib_u0[1][(np0 >> 4u) & 0xFULL]
                ^ nib_u0[2][(np0 >> 8u) & 0xFULL]
                ^ nib_u0[3][(np0 >> 12u) & 0xFULL]
                ^ nib_u0[4][(np0 >> 16u) & 0xFULL]
                ^ nib_u0[5][(np0 >> 20u) & 0xFULL]
                ^ nib_u0[6][(np0 >> 24u) & 0xFULL]
                ^ nib_u0[7][(np0 >> 28u) & 0xFULL]
                ^ nib_u0[8][(np0 >> 32u) & 0xFULL]
                ^ nib_u0[9][(np0 >> 36u) & 0xFULL]
                ^ nib_u0[10][(np0 >> 40u) & 0xFULL]
                ^ nib_u0[11][(np0 >> 44u) & 0xFULL];
        } else {
            const int n_nib = 2 * nb_par;
            for (int q = 0; q < n_nib; ++q) {
                u0 ^= nib_u0[q][(np0 >> (4 * q)) & 0xFULL];
            }
        }
        top.offer(total_cost, u0, pinned_u[1]);
    }

    BOBCAT_EBCH_HOT_FN inline void offer_cand(int total_cost, const uint64_t *np_vec, const int *flips, int n_flips) noexcept {
        if (total_cost >= top.cut) return;
        if (fast_u0_only) {
            uint64_t u0 = base_piv_u0;
            for (int f = 0; f < n_flips; ++f) {
                const int r = flips[f];
                if (r >= 0) {
                    const int acol = piv_col[r];
                    if (acol < k_act) u0 ^= (uint64_t{1} << act_orig_col[acol]);
                }
            }
            const uint64_t np0 = np_vec[0];
            if (nb_par == 6) {
                u0 ^= nib_u0[0][np0 & 0xFULL]
                    ^ nib_u0[1][(np0 >> 4u) & 0xFULL]
                    ^ nib_u0[2][(np0 >> 8u) & 0xFULL]
                    ^ nib_u0[3][(np0 >> 12u) & 0xFULL]
                    ^ nib_u0[4][(np0 >> 16u) & 0xFULL]
                    ^ nib_u0[5][(np0 >> 20u) & 0xFULL]
                    ^ nib_u0[6][(np0 >> 24u) & 0xFULL]
                    ^ nib_u0[7][(np0 >> 28u) & 0xFULL]
                    ^ nib_u0[8][(np0 >> 32u) & 0xFULL]
                    ^ nib_u0[9][(np0 >> 36u) & 0xFULL]
                    ^ nib_u0[10][(np0 >> 40u) & 0xFULL]
                    ^ nib_u0[11][(np0 >> 44u) & 0xFULL];
            } else {
                const int n_nib = 2 * nb_par;
                for (int q = 0; q < n_nib; ++q) {
                    u0 ^= nib_u0[q][(np0 >> (4 * q)) & 0xFULL];
                }
            }
            top.offer(total_cost, u0, pinned_u[1]);
            return;
        }
        uint64_t u0 = base_sys_u[0], u1 = base_sys_u[1];
        for (int f = 0; f < n_flips; ++f) {
            const int r = flips[f];
            if (r >= 0) {
                const int acol = piv_col[r];
                if (acol < k_act) {
                    const int ocol = act_orig_col[acol];
                    if (ocol < 64) u0 ^= (uint64_t{1} << ocol);
                    else           u1 ^= (uint64_t{1} << (ocol - 64));
                }
            }
        }
        for (uint16_t s = 0; s < swapped_np_cnt; ++s) {
            const unsigned c    = swapped_np_slot[s];
            const unsigned ocol = act_orig_col[nonpiv_col[c]];
            const bool on = ((np_vec[c >> 6] >> (c & 63)) & 1ULL) != 0ULL;
            if (ocol < 64u) {
                const uint64_t b = uint64_t{1} << ocol;
                if (on) u0 |= b; else u0 &= ~b;
            } else {
                const uint64_t b = uint64_t{1} << (ocol - 64u);
                if (on) u1 |= b; else u1 &= ~b;
            }
        }
        top.offer(total_cost, u0, u1);
    }

    // Build exact `byte_cost[0..nb_par-1][256]` + `nib_u0` (deferring SIMD `order_two` tables until needed!)
    void build_parity_tables() noexcept {
        nb_par = (m + 7) >> 3;
        BOBCAT_FEC_NOVEC_LOOP
        for (int c = 0; c < m; ++c) np_w_tmp[c] = abs_y[nonpiv_col[c]];
        BOBCAT_FEC_NOVEC_LOOP
        for (int c = m; c < 8 * nb_par; ++c) np_w_tmp[c] = 0u;

        build_byte_cost_simd(byte_cost, np_w_tmp, nb_par);

        fast_u0_only = (pw == 1 && m <= 48);
        if (fast_u0_only) {
            BOBCAT_FEC_NOVEC_LOOP
            for (int i = 0; i < k_act; ++i) {
                if (act_orig_col[i] >= 64u) { fast_u0_only = false; break; }
            }
        }
        if (fast_u0_only) {
            const int n_nib = 2 * nb_par;
            for (int q = 0; q < n_nib; ++q) {
                nib_u0[q][0] = 0ULL;
                for (int b = 0; b < 4; ++b) {
                    const int c = 4 * q + b;
                    uint64_t ub = 0ULL;
                    if (c < m && nonpiv_col[c] < k_act) {
                        ub = (uint64_t{1} << act_orig_col[nonpiv_col[c]]);
                    }
                    const int step = 1 << b;
                    BOBCAT_FEC_NOVEC_LOOP
                    for (int mask = 0; mask < step; ++mask) {
                        nib_u0[q][step + mask] = nib_u0[q][mask] ^ ub;
                    }
                }
            }
        }
        simd_tables_ready = false;
    }

    BOBCAT_EBCH_HOT_FN void prepare_simd_tables() noexcept {
        head_zeroed = false;
        box_size    = 0;
        simd_tables_ready = true;
        if (pw != 1) return;
        const int n_nib = 2 * nb_par;
        for (int q = 0; q < n_nib; ++q) {
            u_stage.simd.nib_lut[q][0] = 0u;
            for (int b = 0; b < 4; ++b) {
                const uint8_t hw = static_cast<uint8_t>(np_w_tmp[4 * q + b] >> 1u);
                const int step = 1 << b;
                for (int mask = 0; mask < step; ++mask) {
                    u_stage.simd.nib_lut[q][step + mask] = static_cast<uint8_t>(u_stage.simd.nib_lut[q][mask] + hw);
                }
            }
        }
        // A SIMD range may start at any even lane, including the final pair.
        const int pad_len = mn(128, (length + 32) & ~1);
        const int pad_h   = pad_len >> 1;
        for (int j = length; j < pad_len; ++j) simd_dc_contig[j] = 32000;
        for (int k = 0; k < pad_h; ++k) {
            u_stage.simd.simd_dc_ev[k] = simd_dc_contig[2 * k];
            u_stage.simd.simd_dc_od[k] = simd_dc_contig[2 * k + 1];
        }
        for (int b = 0; b < nb_par; ++b) {
            for (int j = 0; j < length; ++j) {
                u_stage.simd.row_t_byte[b][j] = static_cast<uint8_t>(item_np[j][0] >> (8 * b));
            }
            for (int j = length; j < pad_len; ++j) u_stage.simd.row_t_byte[b][j] = 0u;
        }
    }

    BOBCAT_FEC_SCALAR_FN void finalize_basis(const int16_t *llr, bool compute_o3_lb) noexcept {
        base_np[0] = 0ULL; base_np[1] = 0ULL;
        np_sign[0] = 0ULL; np_sign[1] = 0ULL;
        swapped_np_cnt = 0;
        for (int c = 0; c < m; ++c) {
            const int acol = nonpiv_col[c];
            if (acol < k_act) swapped_np_slot[swapped_np_cnt++] = static_cast<uint16_t>(c);
            if ((sign_y[acol >> 6] >> (acol & 63)) & 1ULL) {
                np_sign[c >> 6] |= (uint64_t{1} << (c & 63));
            }
        }
        build_parity_tables();

        base_sys_u[0] = pinned_u[0];
        base_sys_u[1] = pinned_u[1];
        base_piv_u0   = pinned_u[0];
        pivot_base_cost = 0;
        int16_t row_delta[96];
        for (int r = 0; r < k_act; ++r) {
            const int acol = piv_col[r];
            const int bval = (llr[acol] < 0) ? 1 : 0;
            if (bval) {
                const uint64_t *rp = row_ptr(r);
                for (int w = 0; w < pw; ++w) base_np[w] ^= rp[w];
                if (acol < k_act) {
                    const int ocol = act_orig_col[acol];
                    if (ocol < 64) {
                        base_sys_u[0] |= (uint64_t{1} << ocol);
                        base_piv_u0   |= (uint64_t{1} << ocol);
                    } else {
                        base_sys_u[1] |= (uint64_t{1} << (ocol - 64));
                    }
                }
            }
            const int rx_neg = static_cast<int>((sign_y[acol >> 6] >> (acol & 63)) & 1ULL);
            const int w_rx   = static_cast<int>(abs_y[acol]);
            if (bval != rx_neg) {
                pivot_base_cost += w_rx;
                row_delta[r] = static_cast<int16_t>(-w_rx);
            } else {
                row_delta[r] = static_cast<int16_t>(w_rx);
            }
        }
        for (uint16_t s = 0; s < swapped_np_cnt; ++s) {
            const unsigned c    = swapped_np_slot[s];
            const unsigned ocol = act_orig_col[nonpiv_col[c]];
            if ((base_np[c >> 6] >> (c & 63)) & 1ULL) {
                if (ocol < 64u) base_sys_u[0] |= (uint64_t{1} << ocol);
                else            base_sys_u[1] |= (uint64_t{1} << (ocol - 64u));
            }
        }

        extra_valid_mask = 0u;
        int16_t dummy_prune[S];
        for (int t = 0; t < s_eff; ++t) {
            const int acol = nonpiv_col[extra_slot[t]];
            if (abs_y[acol] > 0 || llr[acol] != 0) {
                extra_valid_mask |= static_cast<uint16_t>(1u << t);
                const bool llr_neg = (llr[acol] < 0);
                const bool rx_neg  = ((sign_y[acol >> 6] >> (acol & 63)) & 1ULL) != 0ULL;
                dummy_prune[t] = (llr_neg == rx_neg) ? static_cast<int16_t>(abs_y[acol]) : int16_t{0};
            } else {
                dummy_prune[t] = 0;
            }
        }

        all_nonneg_dc    = true;
        all_nonneg_prune = true;
        mono_prune       = true;
        int mrb_seen = 0;
        int lb_sum2  = pivot_base_cost;
        int lb_sum3  = pivot_base_cost;
        for (int j = 0; j < length; ++j) {
            const int r = index[j];
            if (r >= 0) {
                const int16_t dc = row_delta[r];
                delta_cost[j] = dc;
                prune_cost[j] = dc;
                if (dc < 0) { all_nonneg_dc = false; all_nonneg_prune = false; }
                if (mrb_seen < 2) lb_sum2 += static_cast<int>(dc);
                if (mrb_seen < 3) { lb_sum3 += static_cast<int>(dc); ++mrb_seen; }
                const uint64_t *rp = row_ptr(r);
                item_np[j][0] = rp[0];
                item_np[j][1] = (pw > 1) ? rp[1] : 0ULL;
                const int acol = piv_col[r];
                item_u0[j]    = (acol < k_act && act_orig_col[acol] < 64u)
                                    ? (uint64_t{1} << act_orig_col[acol])
                                    : 0ULL;
                label[j]      = sig_of(rp);
                simd_dc_contig[j] = dc;
            } else {
                const uint16_t raw_lbl = label[j];
                const int t = (raw_lbl != 0u) ? scan_low_bit(raw_lbl) : 0;
                delta_cost[j]     = 0;
                prune_cost[j]     = (raw_lbl != 0u && t < s_eff) ? dummy_prune[t] : int16_t{0};
                item_np[j][0]     = 0ULL;
                item_np[j][1]     = 0ULL;
                item_u0[j]        = 0ULL;
                label[j]         &= extra_valid_mask;
                simd_dc_contig[j] = 32000;
            }
            if (j > 0 && prune_cost[j] < prune_cost[j - 1]) mono_prune = false;
        }
        if (!all_nonneg_prune) mono_prune = false;
        if (compute_o3_lb) {
            order2_lb = (mrb_seen >= 2 && all_nonneg_dc) ? lb_sum2 : 0;
            order3_lb = (mrb_seen == 3 && all_nonneg_dc) ? lb_sum3 : 0;
        }

        if (length > 0) {
            pref_min_prune[0] = prune_cost[0];
            for (int j = 1; j < length; ++j) {
                pref_min_prune[j] = (prune_cost[j] < pref_min_prune[j - 1]) ? prune_cost[j] : pref_min_prune[j - 1];
            }
            suf_min_prune[length] = 32000;
            for (int j = length - 1; j >= 0; --j) {
                suf_min_prune[j] = (prune_cost[j] < suf_min_prune[j + 1]) ? prune_cost[j] : suf_min_prune[j + 1];
            }
        } else {
            suf_min_prune[0] = 32000;
        }

        target = sig_of(base_np);
        for (int t = 0; t < s_eff; ++t) {
            if ((extra_valid_mask >> t) & 1u) {
                const int acol = nonpiv_col[extra_slot[t]];
                if (llr[acol] < 0) target ^= static_cast<uint16_t>(1u << t);
            }
        }
    }

    // Exact O(N) stable 2-pass 32-bucket radix sort descending on `mag(llr[i]) in [0, 1023]`
    // Uses 32-byte `uint8_t` bucket counts (`n <= 96 < 255`, `< 64 B` -> 0 `%zmm` and 0 volatile barriers!)
    BOBCAT_FEC_SCALAR_FN static inline void sort_desc_abs(const int16_t *llr, int n, uint16_t *out_idx) noexcept {
        uint16_t mag_v[96];
        alignas(8) uint8_t cnt0[32];
        alignas(8) uint8_t cnt1[32];
        zero_bytes_novec(cnt0, sizeof(cnt0));
        zero_bytes_novec(cnt1, sizeof(cnt1));
        for (int i = 0; i < n; ++i) {
            const unsigned w = static_cast<unsigned>(mag(llr[i]));
            const unsigned wc = (w <= 1023u) ? w : 1023u;
            mag_v[i] = static_cast<uint16_t>(wc);
            ++cnt0[31u - (wc & 31u)];
            ++cnt1[31u - (wc >> 5u)];
        }
        uint8_t pos0 = 0u, pos1 = 0u;
        BOBCAT_FEC_NOVEC_LOOP
        for (int b = 0; b < 32; ++b) {
            const uint8_t c0 = cnt0[b]; cnt0[b] = pos0; pos0 = static_cast<uint8_t>(pos0 + c0);
            const uint8_t c1 = cnt1[b]; cnt1[b] = pos1; pos1 = static_cast<uint8_t>(pos1 + c1);
        }
        uint16_t tmp[96];
        for (int i = 0; i < n; ++i) {
            const unsigned b0 = 31u - (static_cast<unsigned>(mag_v[i]) & 31u);
            tmp[cnt0[b0]++] = static_cast<uint16_t>(i);
        }
        for (int i = 0; i < n; ++i) {
            const uint16_t id = tmp[i];
            const unsigned b1 = 31u - (static_cast<unsigned>(mag_v[id]) >> 5u);
            out_idx[cnt1[b1]++] = id;
        }
    }

    BOBCAT_FEC_SCALAR_FN void init_mrb(const int16_t *llr, int s_cap) noexcept {
        s_eff  = mn(m, mn(s_cap, S));
        length = k_act + s_eff;

        uint16_t sort_idx[96];
        // Initial reliabilities are exactly four times the input magnitude.
        // Place equal magnitudes in increasing column order in one stable pass.
        uint8_t counts[128];
        zero_bytes_novec(counts, sizeof(counts));
        for (int i = 0; i < n_act; ++i) ++counts[abs_y[i]];
        uint8_t pos = 0;
        for (int w = 127; w >= 0; --w) {
            const uint8_t count = counts[w];
            counts[w] = pos;
            pos += count;
        }
        for (int i = 0; i < n_act; ++i) sort_idx[counts[abs_y[i]]++] = uint16_t(i);

        int16_t  owner[96];
        uint16_t np_idx[96];
        uint8_t  free_row[96];
        int nsys = 0;
        for (int j = n_act - 1; j >= 0; --j) {
            const int x = sort_idx[j];
            if (x < k_act) {
                uint64_t *dst = row_ptr(nsys);
                for (int w = 0; w < pw; ++w) dst[w] = u_mem.setup.act_parity[x][w];
                piv_col[nsys] = static_cast<uint16_t>(x);
                owner[x]      = static_cast<int16_t>(nsys);
                free_row[nsys++] = 1u;
            } else {
                const int c = x - k_act;
                nonpiv_col[c] = static_cast<uint16_t>(x);
                owner[x]      = -1;
                np_idx[x]     = static_cast<uint16_t>(c);
            }
        }

        int good = 0, bad = 0, first_free = 0, sz = 0;
        for (int h = 0; h < n_act && (good < k_act || bad < s_eff); ++h) {
            const int x = sort_idx[h];
            int r = owner[x];
            if (r < 0 && good < k_act) {
                const int c = np_idx[x];
                const int cw = c >> 6;
                const uint64_t cbit = uint64_t{1} << (c & 63);
                r = first_free;
                while (r < k_act && (!free_row[r] || !(row_ptr(r)[cw] & cbit))) ++r;
                if (r == k_act) {
                    r = -1;
                } else {
                    pivot_row(r, c);
                    const uint16_t y = piv_col[r];
                    owner[y]      = -1;
                    np_idx[y]     = static_cast<uint16_t>(c);
                    nonpiv_col[c] = y;
                    piv_col[r]    = static_cast<uint16_t>(x);
                    owner[x]      = static_cast<int16_t>(r);
                }
            }
            const int j = length - 1 - sz;
            if (r >= 0) {
                ++good;
                free_row[r] = 0u;
                while (first_free < k_act && !free_row[first_free]) ++first_free;
                index[j] = static_cast<int16_t>(r);
            } else if (bad < s_eff) {
                extra_slot[bad] = np_idx[x];
                index[j]        = -1;
                label[j]        = static_cast<uint16_t>(1u << bad++);
            } else {
                continue;
            }
            ++sz;
        }
        head_zeroed = false;
        box_size    = 0;
        finalize_basis(llr, true);
    }

#if BOBCAT_FEC_TU_ISA == 5
    __attribute__((always_inline))
#endif
    BOBCAT_FEC_SCALAR_FN void delta_mrb(const int16_t *llr, int s_cap) noexcept {
        s_eff  = mn(m, mn(s_cap, S));
        length = k_act + s_eff;

        uint16_t sort_idx[96];
        sort_desc_abs(llr, n_act, sort_idx);

        int16_t  owner[96];
        uint16_t np_idx[96];
        BOBCAT_FEC_NOVEC_LOOP
        for (int j = 0; j < n_act; ++j) owner[j] = -1;
        for (int r = 0; r < k_act; ++r) owner[piv_col[r]] = static_cast<int16_t>(r);
        for (int c = 0; c < m; ++c)     np_idx[nonpiv_col[c]] = static_cast<uint16_t>(c);

        // Extract `window` (descending `nonpiv` slots) and `unrel` (ascending `piv` rows) in O(N) from `sort_idx`:
        int16_t unrel[96];
        uint16_t window[96];
        int n_win = 0, n_unrel = 0;
        for (int j = 0; j < n_act; ++j) {
            const int x = sort_idx[j];
            if (owner[x] < 0) window[n_win++] = np_idx[x];
        }
        for (int j = n_act - 1; j >= 0; --j) {
            const int r = owner[sort_idx[j]];
            if (r >= 0) unrel[n_unrel++] = static_cast<int16_t>(r);
        }

        // Each pivot row occurs once. Mark its slot when that row has been exchanged.
        int head_a = 0;
        for (int v = 0; v < m; ++v) {
            const int c  = window[v];
            const int rw = mag(llr[nonpiv_col[c]]);
            while (head_a < k_act && unrel[head_a] < 0) ++head_a;
            if (head_a >= k_act || mag(llr[piv_col[unrel[head_a]]]) >= rw) break;
            const int cw = c >> 6;
            const uint64_t cbit = uint64_t{1} << (c & 63);
            for (int a = head_a; a < k_act; ++a) {
                const int r = unrel[a];
                if (r < 0) continue;
                if (mag(llr[piv_col[r]]) >= rw) break;
                if (row_ptr(r)[cw] & cbit) {
                    unrel[a] = -1;
                    pivot_row(r, c);
                    const uint16_t saved_piv = piv_col[r];
                    const uint16_t new_piv = nonpiv_col[c];
                    piv_col[r]    = new_piv;
                    nonpiv_col[c] = saved_piv;
                    owner[saved_piv]  = -1;
                    np_idx[saved_piv] = static_cast<uint16_t>(c);
                    owner[new_piv]  = static_cast<int16_t>(r);
                    break;
                }
            }
        }

        int cnt = 0, z = length;
        for (int j = 0; j < n_act && z > 0; ++j) {
            const int x = sort_idx[j];
            const int r = owner[x];
            if (r < 0) {
                if (cnt >= s_eff) continue;
                extra_slot[cnt] = np_idx[x];
                --z;
                index[z] = -1;
                label[z] = static_cast<uint16_t>(1u << cnt++);
            } else {
                --z;
                index[z] = static_cast<int16_t>(r);
            }
        }
        finalize_basis(llr, false);
    }

    BOBCAT_EBCH_HOT_FN __attribute__((noinline)) void order_one() noexcept {
        offer_cand(pivot_base_cost + np_metric(base_np), base_np, nullptr, 0);
        uint64_t np[2];
        for (int j = 0; j < length; ++j) {
            const int r = index[j];
            if (r < 0) continue;
            const int sc = pivot_base_cost + delta_cost[j];
            if (sc >= top.cut) continue;
            for (int w = 0; w < pw; ++w) np[w] = xor_u64_scalar(base_np[w], item_np[j][w]);
            offer_cand(sc + np_metric(np), np, &r, 1);
        }
    }

    // 6-ISA bit-exact inner-loop batch scorer for `order_two` (`n_prefix == 1`) & `order_three` (`n_prefix == 2`)
    BOBCAT_EBCH_HOT_FN inline void score_range_pw1(
        uint64_t np_prefix,
        int base_sc,
        int j_start,
        int width,
        const int *prefix_flips,
        int n_prefix) noexcept {
        if (j_start >= width) return;
        if (all_nonneg_dc && base_sc >= top.cut) return;

#if BOBCAT_FEC_TU_ISA != 0
        while (j_start < width && top.cut > 32000) {
            const int rj = index[j_start++];
            if (rj < 0) continue;
            const int sc = base_sc + delta_cost[j_start - 1];
            if (sc >= top.cut) continue;
            const uint64_t np_cand = xor_u64_scalar(np_prefix, item_np[j_start - 1][0]);
            const int tot = sc + np_metric_w1(np_cand);
            if (tot < top.cut) {
                int flips[3];
                flips[0] = prefix_flips[0];
                if (n_prefix == 2) { flips[1] = prefix_flips[1]; flips[2] = rj; }
                else               { flips[1] = rj; }
                offer_cand(tot, &np_cand, flips, n_prefix + 1);
            }
        }
        if (j_start >= width) return;
        if (top.cut <= 32000) {
            const uint64_t bm = xor_u64_scalar(np_prefix, np_sign[0]);
#if BOBCAT_FEC_TU_ISA != 4
            uint8_t bm_bytes[8];
            for (int b = 0; b < 8; ++b) bm_bytes[b] = static_cast<uint8_t>(bm >> (8 * b));
#endif

            const int j_align = j_start & ~1;
#if (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 3)
            constexpr int W_STEP = 32;
#else
            constexpr int W_STEP = 16;
#endif
            for (int j = j_align; j < width; j += W_STEP) {
                const int cut_now = (top.cut < 32000) ? top.cut : 32000;
                if (all_nonneg_dc && base_sc >= cut_now) return;
#if (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 3)
                uint32_t hit = simd_filter32_x86(
                    u_stage.simd.row_t_byte, u_stage.simd.nib_lut, u_stage.simd.simd_dc_ev, u_stage.simd.simd_dc_od, bm_bytes, nb_par, j, base_sc, cut_now);
#elif BOBCAT_FEC_TU_ISA == 1
                uint32_t hit = simd_filter16_ssse3(
                    u_stage.simd.row_t_byte, u_stage.simd.nib_lut, u_stage.simd.simd_dc_ev, u_stage.simd.simd_dc_od, bm_bytes, nb_par, j, base_sc, cut_now);
#elif BOBCAT_FEC_TU_ISA == 4
                uint32_t hit = simd_filter16_neon(
                    u_stage.simd.row_t_byte, u_stage.simd.nib_lut, simd_dc_contig, bm, nb_par, j, base_sc, cut_now);
#elif BOBCAT_FEC_TU_ISA == 5
                uint32_t hit = simd_filter16_wasm(
                    u_stage.simd.row_t_byte, u_stage.simd.nib_lut, u_stage.simd.simd_dc_ev, u_stage.simd.simd_dc_od, bm_bytes, nb_par, j, base_sc, cut_now);
#endif
                if (j == j_align && (j_start & 1) != 0) hit &= ~uint32_t{1};
                const int rem = width - j;
                if (rem < W_STEP) hit &= ((uint32_t{1} << static_cast<unsigned>(rem)) - 1u);
                while (hit != 0u) {
                    const int at = scan_low_bit(hit);
                    hit &= (hit - 1u);
                    const int jj = j + at;
                    const int rj = index[jj];
                    if (rj < 0) continue;
                    const int sc = base_sc + delta_cost[jj];
                    if (sc >= top.cut) continue;
                    const uint64_t np_cand = xor_u64_scalar(np_prefix, item_np[jj][0]);
                    const int tot = sc + np_metric_w1(np_cand);
                    if (tot < top.cut) {
                        int flips[3];
                        flips[0] = prefix_flips[0];
                        if (n_prefix == 2) { flips[1] = prefix_flips[1]; flips[2] = rj; }
                        else               { flips[1] = rj; }
                        offer_cand(tot, &np_cand, flips, n_prefix + 1);
                    }
                }
            }
            return;
        }
#endif
        int flips[3];
        flips[0] = prefix_flips[0];
        if (n_prefix == 2) flips[1] = prefix_flips[1];
        for (int jj = j_start; jj < width; ++jj) {
            const int rj = index[jj];
            if (rj < 0) continue;
            const int sc = base_sc + delta_cost[jj];
            if (sc >= top.cut) continue;
            const uint64_t np_cand = xor_u64_scalar(np_prefix, item_np[jj][0]);
            const int tot = sc + np_metric_w1(np_cand);
            if (tot < top.cut) {
                flips[n_prefix] = rj;
                offer_cand(tot, &np_cand, flips, n_prefix + 1);
            }
        }
    }

    // First basis only. Pivots are sorted by rising channel penalty even
    // when extra slots intervene. Equal costs retain the first emitted word.
    BOBCAT_EBCH_HOT_FN __attribute__((noinline)) void best_pair() noexcept {
        for (int i = 0; i < length; ++i) {
            if (index[i] < 0) continue;
            const int first = delta_cost[i];
            if (first * 2 >= top.cut) break;
            const uint64_t np = base_np[0] ^ item_np[i][0];
            for (int j = i + 1; j < length; ++j) {
                if (index[j] < 0) continue;
                const int lower = first + delta_cost[j];
                if (lower >= top.cut) break;
                const uint64_t both = np ^ item_np[j][0];
                const int cost = lower + np_metric_w1(both);
                if (cost < top.cut) {
                    const int flips[2] = {index[i], index[j]};
                    offer_cand(cost, &both, flips, 2);
                }
            }
        }
    }

    BOBCAT_EBCH_HOT_FN __attribute__((noinline)) void order_two(int width) noexcept {
        if (width > length) width = length;
        if (pw == 1) {
            if (!simd_tables_ready) prepare_simd_tables();
            for (int i = 0; i < width; ++i) {
                const int ri = index[i];
                if (ri < 0) continue;
                const int c1 = pivot_base_cost + delta_cost[i];
                if (all_nonneg_dc && c1 >= top.cut) continue;
                const uint64_t np1 = xor_u64_scalar(base_np[0], item_np[i][0]);
                score_range_pw1(np1, c1, i + 1, width, &ri, 1);
            }
            return;
        }
        uint64_t np1[2], np2[2];
        for (int i = 0; i < width; ++i) {
            const int ri = index[i];
            if (ri < 0) continue;
            for (int w = 0; w < pw; ++w) np1[w] = xor_u64_scalar(base_np[w], item_np[i][w]);
            const int c1 = pivot_base_cost + delta_cost[i];
            for (int j = i + 1; j < width; ++j) {
                const int rj = index[j];
                if (rj < 0) continue;
                const int sc = c1 + delta_cost[j];
                if (sc >= top.cut) continue;
                for (int w = 0; w < pw; ++w) np2[w] = xor_u64_scalar(np1[w], item_np[j][w]);
                const int flips[2] = {ri, rj};
                offer_cand(sc + np_metric(np2), np2, flips, 2);
            }
        }
    }

    BOBCAT_EBCH_HOT_FN __attribute__((noinline)) void order_three(int width, int min_l = 0) noexcept {
        if (width > length) width = length;
        if (min_l >= width) return;
        if (pw == 1) {
            if (!simd_tables_ready) prepare_simd_tables();
            if (n_act > 64 && min_l == 0) {
                for (int i = 0; i < width; ++i) {
                    const int ri = index[i];
                    if (ri < 0) continue;
                    const int c1 = pivot_base_cost + delta_cost[i];
                    if (all_nonneg_dc && c1 >= top.cut) continue;
                    const uint64_t np1 = xor_u64_scalar(base_np[0], item_np[i][0]);
                    for (int j = i + 1; j < width; ++j) {
                        const int rj = index[j];
                        if (rj < 0) continue;
                        const int c2 = c1 + delta_cost[j];
                        if (all_nonneg_dc && c2 >= top.cut) continue;
                        const uint64_t np2 = xor_u64_scalar(np1, item_np[j][0]);
                        const int pf[2] = {ri, rj};
                        score_range_pw1(np2, c2, j + 1, width, pf, 2);
                    }
                }
                return;
            }
            for (int l = mx(2, min_l); l < width; ++l) {
                const int rl = index[l];
                if (rl < 0) continue;
                const int cl = pivot_base_cost + delta_cost[l];
                if (all_nonneg_dc && cl >= top.cut) continue;
                const uint64_t npl = xor_u64_scalar(base_np[0], item_np[l][0]);
                for (int i = 0; i + 1 < l; ++i) {
                    const int ri = index[i];
                    if (ri < 0) continue;
                    const int c2 = cl + delta_cost[i];
                    if (all_nonneg_dc && c2 >= top.cut) continue;
                    const uint64_t np2 = xor_u64_scalar(npl, item_np[i][0]);
                    const int pf[2] = {ri, rl};
                    score_range_pw1(np2, c2, i + 1, l, pf, 2);
                }
            }
            return;
        }
        if (n_act > 64 && min_l == 0) {
            uint64_t np1[2], np2[2], np3[2];
            for (int i = 0; i < width; ++i) {
                const int ri = index[i];
                if (ri < 0) continue;
                for (int w = 0; w < pw; ++w) np1[w] = xor_u64_scalar(base_np[w], item_np[i][w]);
                const int c1 = pivot_base_cost + delta_cost[i];
                for (int j = i + 1; j < width; ++j) {
                    const int rj = index[j];
                    if (rj < 0) continue;
                    for (int w = 0; w < pw; ++w) np2[w] = xor_u64_scalar(np1[w], item_np[j][w]);
                    const int c2 = c1 + delta_cost[j];
                    for (int l = j + 1; l < width; ++l) {
                        const int rl = index[l];
                        if (rl < 0) continue;
                        const int sc = c2 + delta_cost[l];
                        if (sc >= top.cut) continue;
                        for (int w = 0; w < pw; ++w) np3[w] = xor_u64_scalar(np2[w], item_np[l][w]);
                        const int flips[3] = {ri, rj, rl};
                        offer_cand(sc + np_metric(np3), np3, flips, 3);
                    }
                }
            }
            return;
        }
        uint64_t npl[2], np2[2], np3[2];
        for (int l = mx(2, min_l); l < width; ++l) {
            const int rl = index[l];
            if (rl < 0) continue;
            for (int w = 0; w < pw; ++w) npl[w] = xor_u64_scalar(base_np[w], item_np[l][w]);
            const int cl = pivot_base_cost + delta_cost[l];
            for (int i = 0; i + 1 < l; ++i) {
                const int ri = index[i];
                if (ri < 0) continue;
                for (int w = 0; w < pw; ++w) np2[w] = xor_u64_scalar(npl[w], item_np[i][w]);
                const int c2 = cl + delta_cost[i];
                for (int j = i + 1; j < l; ++j) {
                    const int rj = index[j];
                    if (rj < 0) continue;
                    const int sc = c2 + delta_cost[j];
                    if (sc >= top.cut) continue;
                    for (int w = 0; w < pw; ++w) np3[w] = xor_u64_scalar(np2[w], item_np[j][w]);
                    const int flips[3] = {ri, rj, rl};
                    offer_cand(sc + np_metric(np3), np3, flips, 3);
                }
            }
        }
    }

    BOBCAT_EBCH_HOT_FN __attribute__((always_inline)) inline bool bucket_viable(int h, int rhs_prune) const noexcept {
        const uint8_t bmq = u_stage.bma_pool.bkt_min_q[h];
        if (bmq == 255u) return false;
        return (!all_nonneg_prune) || (rhs_prune + (static_cast<int>(bmq) << 1) < top.cut);
    }

    BOBCAT_FEC_SCALAR_FN inline void clear_box_heads() noexcept {
        if (box_size <= 0 && head_zeroed) return;
        const size_t buckets = size_t{1} << s_eff;
        __builtin_memset(u_mem.head, 0, buckets * sizeof(u_mem.head[0]));
        __builtin_memset(u_stage.bma_pool.bkt_min_q, 255, buckets);
        box_size = 0;
    }

    BOBCAT_EBCH_HOT_FN inline void box_insert_packed(int bucket, uint32_t packed, int prune_tuple) noexcept {
        const int z = ++box_size;
        u_stage.bma_pool.box_tup[z] = packed;
        u_stage.bma_pool.link[z] = u_mem.head[bucket];
        u_mem.head[bucket] = static_cast<uint16_t>(z);
        const uint8_t pq = static_cast<uint8_t>((prune_tuple <= 0) ? 0 : ((prune_tuple >= 508) ? 254 : (prune_tuple >> 1)));
        auto &prior = u_stage.bma_pool.bkt_min_q[bucket];
        prior = prior < pq ? prior : pq;
        if (prune_tuple < min_box_prune) min_box_prune = prune_tuple;
    }

    template <int A, bool AllowAllDummy>
    BOBCAT_EBCH_HOT_FN int box_count_viable(int i) const noexcept {
        if (i <= 0) return 0;
        const int cut_lim = top.cut - pivot_base_cost;
        const int pi = prune_cost[i];
        if (all_nonneg_prune && (pi + (A - 1) * static_cast<int>(pref_min_prune[i - 1]) >= cut_lim)) return 0;
        const int d1 = (index[i] < 0) ? 1 : 0;
        int cnt = 0;
        for (int j = 0; j < i; ++j) {
            const int p2 = pi + prune_cost[j];
            if (all_nonneg_prune && p2 >= cut_lim) {
                if (mono_prune) break;
                continue;
            }
            const int d2 = d1 + ((index[j] < 0) ? 1 : 0);
            if constexpr (A == 2) {
                if (AllowAllDummy || d2 < 2) ++cnt;
            } else {
                if (j == 0 || (all_nonneg_prune && (p2 + (A - 2) * static_cast<int>(pref_min_prune[j - 1]) >= cut_lim))) continue;
                for (int k_i = 0; k_i < j; ++k_i) {
                    const int p3 = p2 + prune_cost[k_i];
                    if (all_nonneg_prune && p3 >= cut_lim) {
                        if (mono_prune) break;
                        continue;
                    }
                    const int d3 = d2 + ((index[k_i] < 0) ? 1 : 0);
                    if constexpr (A == 3) {
                        if (AllowAllDummy || d3 < 3) ++cnt;
                    } else {
                        if (k_i == 0 || (all_nonneg_prune && (p3 + static_cast<int>(pref_min_prune[k_i - 1]) >= cut_lim))) continue;
                        for (int l_i = 0; l_i < k_i; ++l_i) {
                            const int p4 = p3 + prune_cost[l_i];
                            if (all_nonneg_prune && p4 >= cut_lim) {
                                if (mono_prune) break;
                                continue;
                            }
                            if (AllowAllDummy || (d3 + ((index[l_i] < 0) ? 1 : 0) < 4)) ++cnt;
                        }
                    }
                }
            }
        }
        return cnt;
    }

    template <int A, bool AllowAllDummy>
    BOBCAT_EBCH_HOT_FN void box_add(int i) noexcept {
        if (i <= 0) return;
        const int cut_lim = top.cut - pivot_base_cost;
        const int pi  = prune_cost[i];
        if (all_nonneg_prune && (pi + (A - 1) * static_cast<int>(pref_min_prune[i - 1]) >= cut_lim)) return;
        const int d1  = (index[i] < 0) ? 1 : 0;
        const int dci = delta_cost[i];
        const int h   = label[i];
        const uint32_t ui = static_cast<uint32_t>(i);
        for (int j = 0; j < i; ++j) {
            const int p2 = pi + prune_cost[j];
            if (all_nonneg_prune && p2 >= cut_lim) {
                if (mono_prune) break;
                continue;
            }
            const int d2  = d1 + ((index[j] < 0) ? 1 : 0);
            const int dc2 = dci + delta_cost[j];
            const int h1  = h ^ label[j];
            const uint32_t uj = static_cast<uint32_t>(j);
            if constexpr (A == 2) {
                if (!AllowAllDummy && d2 == 2) continue;
                const uint32_t enc_dc = static_cast<uint32_t>(dc2 + 1024);
                box_insert_packed(h1, ui | (uj << 7u) | (enc_dc << 14u), p2);
            } else {
                if (j == 0 || (all_nonneg_prune && (p2 + (A - 2) * static_cast<int>(pref_min_prune[j - 1]) >= cut_lim))) continue;
                for (int k_i = 0; k_i < j; ++k_i) {
                    const int p3 = p2 + prune_cost[k_i];
                    if (all_nonneg_prune && p3 >= cut_lim) {
                        if (mono_prune) break;
                        continue;
                    }
                    const int d3  = d2 + ((index[k_i] < 0) ? 1 : 0);
                    const int dc3 = dc2 + delta_cost[k_i];
                    const int h2  = h1 ^ label[k_i];
                    const uint32_t uk = static_cast<uint32_t>(k_i);
                    if constexpr (A == 3) {
                        if (!AllowAllDummy && d3 == 3) continue;
                        const uint32_t enc_dc = static_cast<uint32_t>(dc3 + 512);
                        box_insert_packed(h2, ui | (uj << 7u) | (uk << 14u) | (enc_dc << 21u), p3);
                    } else {
                        if (k_i == 0 || (all_nonneg_prune && (p3 + static_cast<int>(pref_min_prune[k_i - 1]) >= cut_lim))) continue;
                        for (int l_i = 0; l_i < k_i; ++l_i) {
                            const int p4 = p3 + prune_cost[l_i];
                            if (all_nonneg_prune && p4 >= cut_lim) {
                                if (mono_prune) break;
                                continue;
                            }
                            if (!AllowAllDummy && (d3 + ((index[l_i] < 0) ? 1 : 0) == 4)) continue;
                            const uint32_t ul = static_cast<uint32_t>(l_i);
                            box_insert_packed(h2 ^ label[l_i], ui | (uj << 7u) | (uk << 14u) | (ul << 21u), p4);
                        }
                    }
                }
            }
        }
    }

    template <int A>
    BOBCAT_EBCH_HOT_FN __attribute__((always_inline)) inline void box_hit_pw1_u0(
        uint64_t right_np0, uint64_t right_u0, int right_cost, int h) noexcept {
        for (int z = u_mem.head[h]; z != 0; z = u_stage.bma_pool.link[z]) {
            if (--remaining < 0) return;
            const uint32_t tup = u_stage.bma_pool.box_tup[z];
            if constexpr (A == 2) {
                const int dc_l = static_cast<int>(tup >> 14u) - 1024;
                const int sc = right_cost + dc_l;
                if (sc >= top.cut) continue;
                const unsigned i = tup & 127u;
                const unsigned j = (tup >> 7u) & 127u;
                const uint64_t np0 = right_np0 ^ item_np[i][0] ^ item_np[j][0];
                const int tot = sc + np_metric_w1(np0);
                if (tot < top.cut) {
                    offer_cand_u0_fast(tot, np0, right_u0 ^ item_u0[i] ^ item_u0[j]);
                }
            } else if constexpr (A == 3) {
                const int dc_l = static_cast<int>(tup >> 21u) - 512;
                const int sc = right_cost + dc_l;
                if (sc >= top.cut) continue;
                const unsigned i   = tup & 127u;
                const unsigned j   = (tup >> 7u) & 127u;
                const unsigned k_i = (tup >> 14u) & 127u;
                const uint64_t np0 = right_np0 ^ item_np[i][0] ^ item_np[j][0] ^ item_np[k_i][0];
                const int tot = sc + np_metric_w1(np0);
                if (tot < top.cut) {
                    offer_cand_u0_fast(tot, np0, right_u0 ^ item_u0[i] ^ item_u0[j] ^ item_u0[k_i]);
                }
            } else if constexpr (A == 4) {
                const unsigned i   = tup & 127u;
                const unsigned j   = (tup >> 7u) & 127u;
                const unsigned k_i = (tup >> 14u) & 127u;
                const unsigned l_i = (tup >> 21u) & 127u;
                const int sc  = right_cost + delta_cost[i] + delta_cost[j] + delta_cost[k_i] + delta_cost[l_i];
                if (sc >= top.cut) continue;
                const uint64_t np0 = right_np0 ^ item_np[i][0] ^ item_np[j][0] ^ item_np[k_i][0] ^ item_np[l_i][0];
                const int tot = sc + np_metric_w1(np0);
                if (tot < top.cut) {
                    offer_cand_u0_fast(tot, np0, right_u0 ^ item_u0[i] ^ item_u0[j] ^ item_u0[k_i] ^ item_u0[l_i]);
                }
            }
        }
    }

#if BOBCAT_MAX_BLOCK > 256 && defined(__AVX512BW__)
    // The list cutoff can only fall within a row. Eliminate empty and
    // already unaffordable buckets together. Recheck the remaining hits
    // in increasing index order, including the direct key even if empty.
    // Isolate vector temporaries from calls that update the candidate list.
    __attribute__((noinline)) unsigned pair_mask(int start, int end, int h, int cut, bool direct) const noexcept {
        const unsigned lanes = (1u << mn(16, end - start)) - 1;
        auto keys = _mm512_xor_si512(_mm512_set1_epi32(h),
            _mm512_cvtepu16_epi32(_mm256_maskz_loadu_epi16(lanes, label + start)));
        // Keys are at most 2047. bkt_min_q has eight spare bytes for the
        // final unaligned dword. Only the low byte enters the bound.
        auto q = _mm512_and_si512(_mm512_set1_epi32(255),
            _mm512_i32gather_epi32(keys, u_stage.bma_pool.bkt_min_q, 1));
        unsigned mask = _mm512_cmpneq_epi32_mask(q, _mm512_set1_epi32(255));
        if (all_nonneg_prune) {
            auto pj = _mm512_cvtepi16_epi32(_mm256_maskz_loadu_epi16(lanes, prune_cost + start));
            auto lb = _mm512_add_epi32(pj, _mm512_slli_epi32(q, 1));
            mask &= unsigned(_mm512_cmplt_epi32_mask(lb, _mm512_set1_epi32(cut)));
        }
        if (direct)
            mask |= unsigned(_mm512_cmpeq_epi32_mask(keys, _mm512_setzero_si512()));
        mask &= lanes;
        asm("" : "+r"(mask));
        return mask;
    }

    // The parity fits one word even when the payload needs two. Keep the
    // right parity and the two item indices in registers until a score
    // enters the list. Budget accounting still includes every chain entry.
    template <int A>
    BOBCAT_EBCH_HOT_FN inline void pair_hits(uint64_t right, int cost, int i, int j, int h) noexcept {
        for (int z = u_mem.head[h]; z; z = u_stage.bma_pool.link[z]) {
            if (--remaining < 0) return;
            const uint32_t t = u_stage.bma_pool.box_tup[z];
            const int sc = cost + (A == 2 ? int(t >> 14) - 1024 : int(t >> 21) - 512);
            if (sc >= top.cut) continue;
            const int a = t & 127, b = (t >> 7) & 127, c = (t >> 14) & 127;
            uint64_t parity = right ^ item_np[a][0] ^ item_np[b][0];
            if constexpr (A == 3) parity ^= item_np[c][0];
            const int total = sc + np_metric_w1(parity);
            if (total < top.cut) {
                int flips[5] = {index[i], index[j], index[a], index[b]};
                if constexpr (A == 3) flips[4] = index[c];
                offer_cand(total, &parity, flips, A + 2);
            }
        }
    }
#endif

    template <int A>
    BOBCAT_EBCH_HOT_FN void box_hit(const uint64_t *right_np, int right_cost, const int *right_flips, int n_right, int h) noexcept {
        uint64_t np[2];
        int flips[8];
        for (int f = 0; f < n_right; ++f) flips[f] = right_flips[f];

        for (int z = u_mem.head[h]; z != 0; z = u_stage.bma_pool.link[z]) {
            if (--remaining < 0) return;
            const uint32_t tup = u_stage.bma_pool.box_tup[z];
            if constexpr (A == 2) {
                const int dc_l = static_cast<int>(tup >> 14u) - 1024;
                const int sc = right_cost + dc_l;
                if (sc >= top.cut) continue;
                const int i = static_cast<int>(tup & 127u);
                const int j = static_cast<int>((tup >> 7u) & 127u);
                for (int w = 0; w < pw; ++w) {
                    np[w] = xor_u64_scalar(xor_u64_scalar(right_np[w], item_np[i][w]), item_np[j][w]);
                }
                const int tot = sc + np_metric(np);
                if (tot < top.cut) {
                    flips[n_right] = index[i]; flips[n_right + 1] = index[j];
                    offer_cand(tot, np, flips, n_right + 2);
                }
            } else if constexpr (A == 3) {
                const int dc_l = static_cast<int>(tup >> 21u) - 512;
                const int sc = right_cost + dc_l;
                if (sc >= top.cut) continue;
                const int i   = static_cast<int>(tup & 127u);
                const int j   = static_cast<int>((tup >> 7u) & 127u);
                const int k_i = static_cast<int>((tup >> 14u) & 127u);
                for (int w = 0; w < pw; ++w) {
                    np[w] = xor_u64_scalar(xor_u64_scalar(right_np[w], item_np[i][w]),
                                           xor_u64_scalar(item_np[j][w], item_np[k_i][w]));
                }
                const int tot = sc + np_metric(np);
                if (tot < top.cut) {
                    flips[n_right] = index[i]; flips[n_right + 1] = index[j]; flips[n_right + 2] = index[k_i];
                    offer_cand(tot, np, flips, n_right + 3);
                }
            } else if constexpr (A == 4) {
                const int i   = static_cast<int>(tup & 127u);
                const int j   = static_cast<int>((tup >> 7u) & 127u);
                const int k_i = static_cast<int>((tup >> 14u) & 127u);
                const int l_i = static_cast<int>((tup >> 21u) & 127u);
                const int sc  = right_cost + delta_cost[i] + delta_cost[j] + delta_cost[k_i] + delta_cost[l_i];
                if (sc >= top.cut) continue;
                for (int w = 0; w < pw; ++w) {
                    np[w] = xor_u64_scalar(
                        xor_u64_scalar(right_np[w], item_np[i][w]),
                        xor_u64_scalar(item_np[j][w], xor_u64_scalar(item_np[k_i][w], item_np[l_i][w])));
                }
                const int tot = sc + np_metric(np);
                if (tot < top.cut) {
                    flips[n_right] = index[i]; flips[n_right + 1] = index[j];
                    flips[n_right + 2] = index[k_i]; flips[n_right + 3] = index[l_i];
                    offer_cand(tot, np, flips, n_right + 4);
                }
            }
        }
    }

    template <int A>
    BOBCAT_EBCH_HOT_FN __attribute__((noinline)) void box_pass(
        int left_width, int width, int max_right, int min_right, int max_hits,
        int init_start_p = A - 1, int init_end_p = 0, int init_resume_i = 0) noexcept {
        remaining = max_hits;
        if (width > length) width = length;
        if (left_width > width) left_width = width;
        if (A == 2 && left_width > 96) left_width = 96;
        if (A == 3 && left_width > 34) left_width = 34;
        if (A == 4 && left_width > 24) left_width = 24;
        if (init_start_p < A - 1) init_start_p = A - 1;
        last_clean_p  = static_cast<uint8_t>(init_start_p);
        last_end_p    = 0u;
        last_resume_i = 0u;
        if (init_start_p >= left_width || (init_start_p + min_right) >= width) {
            last_clean_p = static_cast<uint8_t>(left_width);
            return;
        }
        simd_tables_ready = false;

        if (!head_zeroed || box_size > 0) {
            clear_box_heads();
            head_zeroed = true;
        }

        if constexpr (A == 2) {
            if (min_right == 0 && init_start_p == 1 && init_resume_i == 0) {
                uint64_t np[2];
                for (int i = 0; i < 2 && i < width; ++i) {
                    for (int j = i + 1; j < width; ++j) {
                        if ((label[i] ^ label[j]) == target) {
                            const int sc = pivot_base_cost + delta_cost[i] + delta_cost[j];
                            if (sc >= top.cut) continue;
                            for (int w = 0; w < pw; ++w) np[w] = xor_u64_scalar(base_np[w], xor_u64_scalar(item_np[i][w], item_np[j][w]));
                            const int flips[2] = {index[i], index[j]};
                            offer_cand(sc + np_metric(np), np, flips, 2);
                        }
                    }
                }
            }
        }

        auto save_stop = [&](int sp_cur, int ep_cur, int i_cur) noexcept {
            last_clean_p  = static_cast<uint8_t>(sp_cur);
            last_end_p    = static_cast<uint8_t>(ep_cur);
            last_resume_i = static_cast<uint8_t>(i_cur);
            clear_box_heads();
        };

        const int box_cap = (n_act <= 64) ? CAP : 1760;
        int start_p = init_start_p;
        if (fast_u0_only) {
            const uint64_t b_np0 = base_np[0];
            while (start_p < left_width && (start_p + min_right) < width) {
                const bool resuming_chunk = (start_p == init_start_p && init_resume_i > start_p + 1);
                int end_p = start_p;
                clear_box_heads();
                min_box_prune = 1000000000;
                bool full = false;

                for (int i = start_p + 1; i < width; ++i) {
                    if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                    const int u_idx = i - 1;
                    if (resuming_chunk && init_end_p > 0 && u_idx >= init_end_p) {
                        full = true;
                    }
                    if (!full && u_idx < left_width) {
                        const int worst_cnt =
                            (A == 2) ? u_idx
                                     : ((A == 3) ? ((u_idx * (u_idx - 1)) >> 1)
                                                 : ((u_idx * (u_idx - 1) * (u_idx - 2)) / 6));
                        if (box_size + worst_cnt <= box_cap) {
                            if (max_right >= 3) box_add<A, true>(u_idx);
                            else                box_add<A, false>(u_idx);
                            end_p = i;
                        } else {
                            const int viable = (max_right >= 3) ? box_count_viable<A, true>(u_idx)
                                                                : box_count_viable<A, false>(u_idx);
                            if (box_size + viable <= box_cap) {
                                if (max_right >= 3) box_add<A, true>(u_idx);
                                else                box_add<A, false>(u_idx);
                                end_p = i;
                            } else {
                                full = true;
                            }
                        }
                    }
                    if (resuming_chunk && i < init_resume_i) {
                        continue;
                    }

                    const bool allow_direct_pair = (A == 2 && min_right == 0 && start_p == 1);
                    if (box_size == 0 && !allow_direct_pair) continue;

                    if (all_nonneg_prune && (full || i >= left_width)) {
                        const int min_rem = pivot_base_cost + suf_min_prune[i];
                        const bool dead_all_box = (box_size == 0) || (min_rem + min_box_prune >= top.cut);
                        const bool dead_all_dir = (!allow_direct_pair) || (min_rem >= top.cut);
                        if (dead_all_box && dead_all_dir) break;
                    }

                    const int r_prune = pivot_base_cost + prune_cost[i];
                    if (all_nonneg_prune) {
                        const bool dead_box = (box_size == 0) || (r_prune + min_box_prune >= top.cut);
                        const bool dead_dir = (!allow_direct_pair) || (r_prune >= top.cut);
                        if (dead_box && dead_dir) continue;
                    }

                    const int r_cost = pivot_base_cost + delta_cost[i];
                    const int h = target ^ label[i];
                    const uint64_t r_np0 = b_np0 ^ item_np[i][0];
                    const uint64_t r_u0  = item_u0[i];

                    if (min_right <= 1 && box_size > 0 && bucket_viable(h, r_prune)) {
                        box_hit_pw1_u0<A>(r_np0, r_u0, r_cost, h);
                        if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                    }
                    if (max_right <= 1) continue;

                    int j_hi = width;
                    if (all_nonneg_prune) {
                        const int j_lim = top.cut - r_prune - (allow_direct_pair ? 0 : min_box_prune);
                        if (j_lim <= 0) continue;
                        while (j_hi > i + 1 && suf_min_prune[j_hi - 1] >= j_lim) --j_hi;
                    }

#if BOBCAT_MAX_BLOCK > 256 && defined(__AVX512BW__)
                    if (max_right == 2 && j_hi - i > 16) {
                        const int cut_r = top.cut - r_prune;
                        for (int start = i + 1; start < j_hi; start += 16) {
                            auto pending = pair_mask(start, j_hi, h, cut_r, allow_direct_pair);
                            for (; pending; pending &= pending - 1) {
                                const int j = start + scan_low_bit(pending);
                                const int h1 = h ^ label[j];
                                const int pj = prune_cost[j];
                                const int cost = r_cost + delta_cost[j];
                                const auto parity = r_np0 ^ item_np[j][0];
                                const auto payload = r_u0 ^ item_u0[j];
                                if (allow_direct_pair && !h1 && (!all_nonneg_prune || pj < cut_r) && cost < top.cut)
                                    offer_cand_u0_fast(cost + np_metric_w1(parity), parity, payload);
                                const int bound = allow_direct_pair ? top.cut - r_prune : cut_r;
                                const int bmq = u_stage.bma_pool.bkt_min_q[h1];
                                if (bmq < 255 && (!all_nonneg_prune || pj + 2 * bmq < bound)) {
                                    box_hit_pw1_u0<A>(parity, payload, cost, h1);
                                    if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                                }
                            }
                        }
                        continue;
                    }
#endif
                    if (max_right == 2 && !allow_direct_pair) {
                        if (box_size == 0) continue;
                        const int cut_r = top.cut - r_prune;
                        for (int j = i + 1; j < j_hi; ++j) {
                            const int h1 = h ^ label[j];
                            const uint8_t bmq = u_stage.bma_pool.bkt_min_q[h1];
                            if (bmq == 255u) continue;
                            if (all_nonneg_prune && (prune_cost[j] + (static_cast<int>(bmq) << 1) >= cut_r)) continue;
                            box_hit_pw1_u0<A>(r_np0 ^ item_np[j][0], r_u0 ^ item_u0[j], r_cost + delta_cost[j], h1);
                            if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                        }
                        continue;
                    }

                    if (max_right == 2 && allow_direct_pair) {
                        const int cut_r = top.cut - r_prune;
                        for (int j = i + 1; j < j_hi; ++j) {
                            const int h1 = h ^ label[j];
                            const uint8_t bmq = u_stage.bma_pool.bkt_min_q[h1];
                            if (bmq == 255u && h1 != 0) continue;
                            const int pj = prune_cost[j];
                            if constexpr (A == 2) {
                                if (h1 == 0 && (!all_nonneg_prune || pj < cut_r)) {
                                    const int p_cost = r_cost + delta_cost[j];
                                    if (p_cost < top.cut) {
                                        const uint64_t p_np0 = r_np0 ^ item_np[j][0];
                                        offer_cand_u0_fast(p_cost + np_metric_w1(p_np0), p_np0, r_u0 ^ item_u0[j]);
                                    }
                                }
                            }
                            if (bmq != 255u && (!all_nonneg_prune || (pj + (static_cast<int>(bmq) << 1) < top.cut - r_prune))) {
                                box_hit_pw1_u0<A>(r_np0 ^ item_np[j][0], r_u0 ^ item_u0[j], r_cost + delta_cost[j], h1);
                                if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                            }
                        }
                        continue;
                    }

                    for (int j = i + 1; j < j_hi; ++j) {
                        const int p_prune = r_prune + prune_cost[j];
                        if (all_nonneg_prune && (box_size == 0 || p_prune + min_box_prune >= top.cut)) continue;
                        const int h1 = h ^ label[j];
                        const bool hit_b2 = (min_right <= 2 && bucket_viable(h1, p_prune));
                        int k_hi = width;
                        if (all_nonneg_prune) {
                            const int k_lim = top.cut - p_prune - min_box_prune;
                            if (k_lim <= 0) k_hi = j + 1;
                            else {
                                while (k_hi > j + 1 && suf_min_prune[k_hi - 1] >= k_lim) --k_hi;
                            }
                        }
                        if (!hit_b2 && k_hi <= j + 1) continue;

                        const int p_cost = r_cost + delta_cost[j];
                        const uint64_t p_np0 = r_np0 ^ item_np[j][0];
                        const uint64_t p_u0  = r_u0 ^ item_u0[j];
                        if (hit_b2) {
                            box_hit_pw1_u0<A>(p_np0, p_u0, p_cost, h1);
                            if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                        }
                        const int cut_p = top.cut - p_prune;
                        for (int k_i = j + 1; k_i < k_hi; ++k_i) {
                            const int h2 = h1 ^ label[k_i];
                            const uint8_t bmq = u_stage.bma_pool.bkt_min_q[h2];
                            if (bmq == 255u) continue;
                            if (all_nonneg_prune && (prune_cost[k_i] + (static_cast<int>(bmq) << 1) >= cut_p)) continue;
                            box_hit_pw1_u0<A>(p_np0 ^ item_np[k_i][0], p_u0 ^ item_u0[k_i], p_cost + delta_cost[k_i], h2);
                            if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                        }
                    }
                }
                if (end_p == start_p) break;
                start_p       = end_p;
                last_clean_p  = static_cast<uint8_t>(start_p);
                last_end_p    = 0u;
                last_resume_i = 0u;
            }
            last_clean_p  = static_cast<uint8_t>(left_width);
            last_end_p    = 0u;
            last_resume_i = 0u;
            clear_box_heads();
            return;
        }

        uint64_t r_np[2], p_np[2], q_np[2];
        zero_bytes_novec(r_np, sizeof(r_np));
        zero_bytes_novec(p_np, sizeof(p_np));
        zero_bytes_novec(q_np, sizeof(q_np));

        while (start_p < left_width && (start_p + min_right) < width) {
            const bool resuming_chunk = (start_p == init_start_p && init_resume_i > start_p + 1);
            int end_p = start_p;
            clear_box_heads();
            min_box_prune = 1000000000;
            bool full = false;

            for (int i = start_p + 1; i < width; ++i) {
                if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                const int u_idx = i - 1;
                if (resuming_chunk && init_end_p > 0 && u_idx >= init_end_p) {
                    full = true;
                }
                if (!full && u_idx < left_width) {
                    const int worst_cnt =
                        (A == 2) ? u_idx
                                 : ((A == 3) ? ((u_idx * (u_idx - 1)) >> 1)
                                             : ((u_idx * (u_idx - 1) * (u_idx - 2)) / 6));
                    if (box_size + worst_cnt <= box_cap) {
                        if (max_right >= 3) box_add<A, true>(u_idx);
                        else                box_add<A, false>(u_idx);
                        end_p = i;
                    } else {
                        const int viable = (max_right >= 3) ? box_count_viable<A, true>(u_idx)
                                                            : box_count_viable<A, false>(u_idx);
                        if (box_size + viable <= box_cap) {
                            if (max_right >= 3) box_add<A, true>(u_idx);
                            else                box_add<A, false>(u_idx);
                            end_p = i;
                        } else {
                            full = true;
                        }
                    }
                }
                if (resuming_chunk && i < init_resume_i) {
                    continue;
                }

                const bool allow_direct_pair = (A == 2 && min_right == 0 && start_p == 1);
                if (box_size == 0 && !allow_direct_pair) continue;

                if (all_nonneg_prune && (full || i >= left_width)) {
                    const int min_rem = pivot_base_cost + suf_min_prune[i];
                    const bool dead_all_box = (box_size == 0) || (min_rem + min_box_prune >= top.cut);
                    const bool dead_all_dir = (!allow_direct_pair) || (min_rem >= top.cut);
                    if (dead_all_box && dead_all_dir) break;
                }

                const int r_prune = pivot_base_cost + prune_cost[i];
                if (all_nonneg_prune) {
                    const bool dead_box = (box_size == 0) || (r_prune + min_box_prune >= top.cut);
                    const bool dead_dir = (!allow_direct_pair) || (r_prune >= top.cut);
                    if (dead_box && dead_dir) continue;
                }

                const int r_cost = pivot_base_cost + delta_cost[i];
                const int h = target ^ label[i];
                for (int w = 0; w < pw; ++w) r_np[w] = xor_u64_scalar(base_np[w], item_np[i][w]);
                const int r_flips[1] = {index[i]};

                if (min_right <= 1 && box_size > 0 && bucket_viable(h, r_prune)) {
                    box_hit<A>(r_np, r_cost, r_flips, 1, h);
                    if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                }
                if (max_right <= 1) continue;

#if BOBCAT_MAX_BLOCK > 256 && defined(__AVX512BW__)
                if constexpr (A == 2 || A == 3) {
                    if (pw == 1 && max_right == 2 && min_right <= 2) {
                        const int floor = allow_direct_pair ? 0 : min_box_prune;
                        int end = width;
                        if (all_nonneg_prune) {
                            const int bound = top.cut - r_prune - floor;
                            while (end > i + 1 && suf_min_prune[end - 1] >= bound) --end;
                        }
                        for (int start = i + 1; start < end; start += 16) {
                            auto pending = pair_mask(start, end, h, top.cut - r_prune, allow_direct_pair);
                            for (; pending; pending &= pending - 1) {
                                const int j = start + scan_low_bit(pending);
                                const int h1 = h ^ label[j];
                                const int bmq = u_stage.bma_pool.bkt_min_q[h1];
                                const bool direct_key = allow_direct_pair && !h1;
                                if (bmq == 255 && !direct_key) continue;
                                const int limit = top.cut - r_prune - prune_cost[j];
                                const bool direct = direct_key && (!all_nonneg_prune || limit > 0);
                                const bool hit = bmq < 255 && (!all_nonneg_prune ||
                                    (floor < limit && 2 * bmq < limit));
                                if (!direct && !hit) continue;
                                const int cost = r_cost + delta_cost[j];
                                const uint64_t parity = r_np[0] ^ item_np[j][0];
                                if (direct && cost < top.cut) {
                                    const int flips[2] = {index[i], index[j]};
                                    offer_cand(cost + np_metric_w1(parity), &parity, flips, 2);
                                }
                                if (hit) {
                                    pair_hits<A>(parity, cost, i, j, h1);
                                    if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                                }
                            }
                        }
                        continue;
                    }
                }
#endif
                if (max_right == 2 && min_right <= 2) {
                    for (int j = i + 1; j < width; ++j) {
                        const int limit = top.cut - r_prune;
                        const int floor = allow_direct_pair ? 0 : min_box_prune;
                        if (all_nonneg_prune && suf_min_prune[j] + floor >= limit)
                            break;
                        const int h1 = h ^ label[j];
                        const int bmq = u_stage.bma_pool.bkt_min_q[h1];
                        if (bmq == 255 && !(allow_direct_pair && !h1))
                            continue;
                        const int pj = prune_cost[j];
                        const bool direct = allow_direct_pair && !h1 && (!all_nonneg_prune || pj < limit);
                        // Determine the hit before a direct offer can lower the cutoff.
                        const bool hit = bmq < 255 && (!all_nonneg_prune ||
                            (pj + floor < limit && pj + 2 * bmq < limit));
                        if (!direct && !hit)
                            continue;
                        const int cost = r_cost + delta_cost[j];
                        for (int w = 0; w < pw; ++w)
                            p_np[w] = xor_u64_scalar(r_np[w], item_np[j][w]);
                        const int flips[2] = {index[i], index[j]};
                        if (direct && cost < top.cut)
                            offer_cand(cost + np_metric(p_np), p_np, flips, 2);
                        if (hit) {
                            box_hit<A>(p_np, cost, flips, 2, h1);
                            if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                        }
                    }
                    continue;
                }
                for (int j = i + 1; j < width; ++j) {
                    if (all_nonneg_prune) {
                        const int min_j = r_prune + suf_min_prune[j];
                        const bool any_box = (box_size > 0) && (min_j + min_box_prune < top.cut);
                        const bool any_dir = allow_direct_pair && (min_j < top.cut);
                        if (!any_box && !any_dir) break;
                    }
                    const int p_prune = r_prune + prune_cost[j];
                    if (all_nonneg_prune) {
                        const bool box_ok = (box_size > 0) && (p_prune + min_box_prune < top.cut);
                        const bool dir_ok = allow_direct_pair && (p_prune < top.cut);
                        if (!box_ok && !dir_ok) continue;
                    }

                    const int h1 = h ^ label[j];
                    const bool hit_direct = (allow_direct_pair && !h1 && (!all_nonneg_prune || p_prune < top.cut));
                    const bool hit_b2 = (min_right <= 2 && box_size > 0 && bucket_viable(h1, p_prune));
                    const bool need_b3 = (max_right > 2 && box_size > 0 &&
                                          (!all_nonneg_prune || (p_prune + suf_min_prune[j + 1] + min_box_prune < top.cut)));
                    if (!hit_direct && !hit_b2 && !need_b3) continue;

                    const int p_cost = r_cost + delta_cost[j];
                    for (int w = 0; w < pw; ++w) p_np[w] = xor_u64_scalar(r_np[w], item_np[j][w]);
                    const int p_flips[2] = {index[i], index[j]};
                    if constexpr (A == 2) {
                        if (hit_direct && p_cost < top.cut) {
                            offer_cand(p_cost + np_metric(p_np), p_np, p_flips, 2);
                        }
                    }
                    if (hit_b2) {
                        box_hit<A>(p_np, p_cost, p_flips, 2, h1);
                        if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                    }
                    if (!need_b3) continue;
                    for (int k_i = j + 1; k_i < width; ++k_i) {
                        if (all_nonneg_prune && (p_prune + suf_min_prune[k_i] + min_box_prune >= top.cut)) break;
                        const int q_prune = p_prune + prune_cost[k_i];
                        const int h2 = h1 ^ label[k_i];
                        if (bucket_viable(h2, q_prune)) {
                            const int q_cost = p_cost + delta_cost[k_i];
                            for (int w = 0; w < pw; ++w) q_np[w] = xor_u64_scalar(p_np[w], item_np[k_i][w]);
                            const int q_flips[3] = {index[i], index[j], index[k_i]};
                            box_hit<A>(q_np, q_cost, q_flips, 3, h2);
                            if (remaining < 0) { save_stop(start_p, end_p, i); return; }
                        }
                    }
                }
            }
            if (end_p == start_p) break;
            start_p       = end_p;
            last_clean_p  = static_cast<uint8_t>(start_p);
            last_end_p    = 0u;
            last_resume_i = 0u;
        }
        last_clean_p  = static_cast<uint8_t>(left_width);
        last_end_p    = 0u;
        last_resume_i = 0u;
        clear_box_heads();
    }

    BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void exact_gray_codebook_ml() noexcept {
        uint64_t np_cur[2];
        zero_bytes_novec(np_cur, sizeof(np_cur));
        for (int c = 0; c < m; ++c) nonpiv_col[c] = static_cast<uint16_t>(k_act + c);
        np_sign[0] = 0ULL; np_sign[1] = 0ULL;
        for (int c = 0; c < m; ++c) {
            const int acol = k_act + c;
            if ((sign_y[acol >> 6] >> (acol & 63)) & 1ULL) {
                np_sign[c >> 6] |= (uint64_t{1} << (c & 63));
            }
        }
        build_parity_tables();

        int sys_cost = 0;
        for (int i = 0; i < k_act; ++i) {
            if ((sign_y[i >> 6] >> (i & 63)) & 1ULL) sys_cost += static_cast<int>(abs_y[i]);
        }
        uint64_t u0 = pinned_u[0], u1 = pinned_u[1];
        top.offer(sys_cost + np_metric(np_cur), u0, u1);

        const uint32_t total = (uint32_t{1} << static_cast<unsigned>(k_act));
        uint32_t prev_gray = 0u;
        for (uint32_t step = 1u; step < total; ++step) {
            const uint32_t gray = step ^ (step >> 1u);
            const int flip_i    = scan_low_bit(gray ^ prev_gray);
            prev_gray = gray;

            const bool now_one = ((gray >> static_cast<unsigned>(flip_i)) & 1u) != 0u;
            const bool rx_neg  = ((sign_y[flip_i >> 6] >> (flip_i & 63)) & 1ULL) != 0ULL;
            const int w_i      = static_cast<int>(abs_y[flip_i]);
            if (now_one) sys_cost += (rx_neg ? -w_i : +w_i);
            else         sys_cost += (rx_neg ? +w_i : -w_i);

            np_cur[0] = xor_u64_scalar(np_cur[0], u_mem.setup.act_parity[flip_i][0]);
            np_cur[1] = xor_u64_scalar(np_cur[1], u_mem.setup.act_parity[flip_i][1]);

            const int ocol = act_orig_col[flip_i];
            if (ocol < 64) u0 ^= (uint64_t{1} << ocol);
            else           u1 ^= (uint64_t{1} << (ocol - 64));

            if (sys_cost < top.cut) {
                top.offer(sys_cost + np_metric(np_cur), u0, u1);
            }
        }
    }
};
static_assert(sizeof(EbchShortWorkspaceL1) <= 32768u, "EbchShortWorkspaceL1 must fit in <= 32 KiB L1!");

// Branchless zero-error clean-frame hard-syndrome fast-path (`~0.15-0.25 us` on `N = 16..96`):
BOBCAT_FEC_SCALAR_FN inline bool try_clean_hard_ebch(
    const wire::EbchShortCode &code,
    const int8_t *clean_rx,
    const uint64_t *known_mask,
    const uint64_t *known_bits,
    uint64_t u_out[2]) noexcept {
    const bool has_pins = (known_mask != nullptr && known_bits != nullptr);
    const uint64_t (*rw)[2] = code.r_words;
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(rw));
#endif
    if (!has_pins && code.pw == 1) {
        uint64_t u0 = 0ULL, u1 = 0ULL, p0 = 0ULL;
        for (int i = 0; i < code.k; ++i) {
            const int v = static_cast<int>(clean_rx[code.sys_perm[i]]);
            if (v == 0) return false;
            const uint64_t neg_m = uint64_t{0} - static_cast<uint64_t>(v < 0);
            if (i < 64) u0 |= (neg_m & (uint64_t{1} << i));
            else        u1 |= (neg_m & (uint64_t{1} << (i - 64)));
            p0 ^= (rw[i][0] & neg_m);
        }
        uint64_t rx_p0 = 0ULL;
        for (int c = 0; c < code.m; ++c) {
            const int vp = static_cast<int>(clean_rx[code.sys_perm[code.k + c]]);
            if (vp == 0) return false;
            rx_p0 |= (static_cast<uint64_t>(vp < 0) << c);
        }
        if (rx_p0 != p0) return false;
        u_out[0] = u0;
        u_out[1] = u1;
        return true;
    }

    uint64_t u0 = 0ULL, u1 = 0ULL;
    uint64_t p0 = 0ULL, p1 = 0ULL;
    for (int i = 0; i < code.k; ++i) {
        bool b_val = false;
        if (has_pins && (((known_mask[i >> 6] >> (i & 63)) & 1ULL) != 0ULL)) {
            b_val = (((known_bits[i >> 6] >> (i & 63)) & 1ULL) != 0ULL);
        } else {
            const int v = static_cast<int>(clean_rx[code.sys_perm[i]]);
            if (v == 0) return false;
            b_val = (v < 0);
        }
        if (b_val) {
            if (i < 64) u0 |= (uint64_t{1} << i);
            else        u1 |= (uint64_t{1} << (i - 64));
            p0 ^= rw[i][0];
            p1 ^= rw[i][1];
        }
    }
    for (int c = 0; c < code.m; ++c) {
        const int vp = static_cast<int>(clean_rx[code.sys_perm[code.k + c]]);
        if (vp == 0) return false;
        const uint64_t pw_v = (c < 64) ? p0 : p1;
        const bool p_bit = (((pw_v >> (c & 63)) & 1ULL) != 0ULL);
        if ((vp < 0) != p_bit) return false;
    }
    u_out[0] = u0;
    u_out[1] = u1;
    return true;
}

} // namespace ebch_impl
