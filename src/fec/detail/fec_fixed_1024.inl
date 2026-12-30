/*
 * Bobcat (BOBCAT_1.0) — Specialized (1024, 512) 6-ISA Bit-Exact Zero-Tail Trellis Kernels
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Included strictly inside `namespace fast_u8` within each isolated ISA TU (`SCALAR`, `SSSE3`,
 * `AVX2`, `AVX512`, `NEON_V80`, `WASM_SIMD128`) so all symbols have internal linkage (`0` COMDATs,
 * `0` floats, `0` heap allocations, `0` `%zmm` or ARM64 `Q` stack spills, `<= 512 KiB` L2 / `<= 32 KiB` L1).
 */

#if (BOBCAT_FEC_TU_ISA == 3) && defined(__GNUC__) && !defined(__clang__)
#define BOBCAT_FEC_AVX512_WIDE_FN __attribute__((target("prefer-vector-width=512")))
#else
#define BOBCAT_FEC_AVX512_WIDE_FN
#endif

#if (BOBCAT_FEC_TU_ISA == 4) && defined(__GNUC__) && !defined(__clang__)
#define BOBCAT_FEC_NEON_SCALAR_FN __attribute__((optimize("no-tree-vectorize", "no-tree-slp-vectorize")))
#else
#define BOBCAT_FEC_NEON_SCALAR_FN
#endif

static inline constexpr unsigned parity16_fixed1024(unsigned x) noexcept {
  x ^= x >> 8u;
  x ^= x >> 4u;
  return (0x6996u >> (x & 15u)) & 1u;
}

static inline constexpr unsigned parity64_fixed1024(U64 x) noexcept {
  x ^= x >> 32u;
  x ^= x >> 16u;
  return parity16_fixed1024(static_cast<unsigned>(x));
}

struct FixedMap1024 {
  static constexpr int kN      = 1024;
  static constexpr int kK      = 512;
  static constexpr int kV      = 11;
  static constexpr int kR      = 7;
  static constexpr int kStates = 2048;
  static constexpr int kHalf   = 1024;
  static constexpr int kRows   = 519;
  static constexpr int kLen    = 530;

  PlaceOnWire     at[kLen]{};
  U16             idx0[kLen]{};
  U16             idx1[kLen]{};
  U16             wire0_s[kLen]{};
  U16             wire1_s[kLen]{};
  I8              mask0[kLen]{};
  I8              mask1[kLen]{};
  alignas(64) U8  pattern[kStates]{};
  U64             crc[kR][8]{};
  U8              bitrev8[256]{};

  constexpr FixedMap1024() {
    const wire::Format fmt(kN, kK);
    fmt.puncture_masks([&](int t, int j, unsigned omit) {
      at[t] = {static_cast<U16>(fmt.wire(j)), static_cast<U8>(omit), 0};
    });
    U8 col[kLen]{};
    fmt.columns(col);
    for (int t = 0; t < kLen; ++t) {
      at[t].col = col[t];
      const unsigned om = at[t].omitted;
      const int w0 = static_cast<int>(at[t].wire0);
      idx0[t]    = static_cast<U16>(w0);
      idx1[t]    = static_cast<U16>((w0 + ((om & 1u) ? 0 : fmt.stride_s)) & 1023);
      wire0_s[t] = (om & 1u) ? 1024u : idx0[t];
      wire1_s[t] = (om & 2u) ? 1024u : idx1[t];
      mask0[t]   = (om & 1u) ? I8{0} : I8{-1};
      mask1[t]   = (om & 2u) ? I8{0} : I8{-1};
    }
    for (int i = 0; i < kK; ++i) {
      for (int b = 0; b < kR; ++b) {
        if ((col[i] >> b) & 1u) {
          crc[b][i >> 6] |= (U64{1} << (i & 63));
        }
      }
    }
    for (int i = 0; i < kStates; ++i) {
      const unsigned two_i = static_cast<unsigned>(2 * i);
      pattern[i] = static_cast<U8>(
          parity16_fixed1024(two_i & 04325u) |
          (parity16_fixed1024(two_i & 06747u) << 1u));
    }
    for (int v = 0; v < 256; ++v) {
      unsigned b = static_cast<unsigned>(v);
      b = ((b & 0xF0u) >> 4u) | ((b & 0x0Fu) << 4u);
      b = ((b & 0xCCu) >> 2u) | ((b & 0x33u) << 2u);
      b = ((b & 0xAAu) >> 1u) | ((b & 0x55u) << 1u);
      bitrev8[v] = static_cast<U8>(b);
    }
  }
};

inline constexpr wire::Format kFmt1024(1024, 512);
static_assert(kFmt1024.v == 11 && kFmt1024.r == 7 && kFmt1024.m == 2 &&
              kFmt1024.g.g[0] == 04325 && kFmt1024.g.g[1] == 06747 &&
              kFmt1024.length() == 530 && kFmt1024.rows() == 519);
inline constexpr FixedMap1024 kFixed1024{};

struct GriewankSplits5U8 {
  U16 at[6][532]{};
  consteval GriewankSplits5U8() {
    int cost[6][532]{};
    for (int n = 1; n <= 530; ++n) cost[1][n] = n * (n - 1) / 2;
    for (int d = 2; d <= 5; ++d) {
      int j = 1;
      for (int n = 2; n <= 530; ++n) {
        auto f = [&](int i) { return cost[d][i] + i + cost[d - 1][n - i]; };
        while (j + 1 < n && f(j + 1) < f(j)) ++j;
        at[d][n]   = static_cast<U16>(j);
        cost[d][n] = f(j);
      }
    }
  }
};
inline constexpr GriewankSplits5U8 kSplits5_1024{};

template <class SeenT, class GuardT>
BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) static bool try_fixed_greedy_1024(
    const I8 * __restrict__ rx, U64 * __restrict__ words,
    SeenT &seen, GuardT &guard) noexcept {
  if (guard.stop_stage()) return true;
  unsigned st = 0u;
  for (int w = 0; w < 8; ++w) {
    U64 bits = 0ULL;
    const int base_t = w << 6;
#if defined(__clang__)
    #pragma clang loop unroll_count(8)
#endif
    for (int i = 0; i < 64; ++i) {
      const int t = base_t + i;
      const int x = static_cast<int>(rx[kFixed1024.idx0[t]] & kFixed1024.mask0[t]);
      const int y = static_cast<int>(rx[kFixed1024.idx1[t]] & kFixed1024.mask1[t]);
      const unsigned vote = static_cast<unsigned>(x + y < 0) |
                            (static_cast<unsigned>(x > y) << 1u) |
                            (static_cast<unsigned>(x < y) << 2u) |
                            (static_cast<unsigned>(x + y > 0) << 3u);
      const unsigned b = (vote >> kFixed1024.pattern[st]) & 1u;
      st = ((st << 1u) | b) & 2047u;
      bits |= static_cast<U64>(b) << i;
    }
    words[w] = bits;
  }
  unsigned crc = 0u;
  for (int b = 0; b < 7; ++b) {
    U64 acc = 0ULL;
    for (int w = 0; w < 8; ++w) acc ^= words[w] & kFixed1024.crc[b][w];
    crc |= parity64_fixed1024(acc) << b;
  }
  for (int i = 0; i < 18; ++i) {
    const int t = 512 + i;
    const int x = static_cast<int>(rx[kFixed1024.idx0[t]] & kFixed1024.mask0[t]);
    const int y = static_cast<int>(rx[kFixed1024.idx1[t]] & kFixed1024.mask1[t]);
    const unsigned bit = (i < 7) ? ((crc >> (6 - i)) & 1u) : 0u;
    const unsigned p   = static_cast<unsigned>(kFixed1024.pattern[st]) ^ (bit * 3u);
    const int sx = (x ^ -static_cast<int>(p & 1u)) + static_cast<int>(p & 1u);
    const int sy = (y ^ -static_cast<int>((p >> 1u) & 1u)) + static_cast<int>((p >> 1u) & 1u);
    if (sx + sy < 0) return false;
    st = ((st << 1u) | bit) & 2047u;
  }
  if (!seen.contains(words, 8)) {
    seen.insert(words, 8);
    if (guard.submit_candidate(words, 512)) return true;
  }
  return guard.stop_stage();
}

static inline void build_obs4_1024_at(
    const I8 * __restrict__ rx, int t, int scale, U32 &out_w0, U8 &out_tot) noexcept {
  const int x  = static_cast<int>(rx[kFixed1024.idx0[t]] & kFixed1024.mask0[t]);
  const int y  = static_cast<int>(rx[kFixed1024.idx1[t]] & kFixed1024.mask1[t]);
  const int sx = x >> 31;
  const int sy = y >> 31;
  const int ax = (x ^ sx) - sx;
  const int ay = (y ^ sy) - sy;
  const int p0 = (ax * scale + 4) >> 3;
  const int q0 = (ay * scale + 4) >> 3;
  const int p  = (p0 < 60) ? p0 : 60;
  const int q  = (q0 < 60) ? q0 : 60;
  const int u  = p & sx;
  const int w  = q & sy;
  out_w0 = static_cast<U32>(u + w) |
           (static_cast<U32>(p - u + w) << 8u) |
           (static_cast<U32>(u + q - w) << 16u) |
           (static_cast<U32>(p - u + q - w) << 24u);
  out_tot = static_cast<U8>(p + q);
}

static inline void fill_step_metric_from_w0(StepMetric &m, U32 w0, U8 tot) noexcept {
#if BOBCAT_FEC_TU_ISA == 3 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 1
  _mm_storeu_si128(reinterpret_cast<__m128i *>(m.w[0]), _mm_set1_epi32(static_cast<int>(w0)));
#else
  BOBCAT_FEC_NOVEC_LOOP
  for (int k = 0; k < 16; k += 4) copy_bytes_u8(m.w[0] + k, &w0, 4u);
#endif
  m.total = tot;
  m.pin   = -1;
}

#if BOBCAT_FEC_TU_ISA == 3
static inline void interleave_store_128B_avx512(U8 * __restrict__ dst, __m512i z, __m512i o) noexcept {
  const __m512i ilo = _mm512_unpacklo_epi8(z, o);
  const __m512i ihi = _mm512_unpackhi_epi8(z, o);
  const __m512i t0  = _mm512_shuffle_i64x2(ilo, ihi, 0x44);
  const __m512i t1  = _mm512_shuffle_i64x2(ilo, ihi, 0xEE);
  _mm512_store_si512(dst,      _mm512_shuffle_i64x2(t0, t0, 0xD8));
  _mm512_store_si512(dst + 64, _mm512_shuffle_i64x2(t1, t1, 0xD8));
}

static inline void interleave_regs_128B_avx512(__m512i z, __m512i o, __m512i &out0, __m512i &out1) noexcept {
  const __m512i ilo = _mm512_unpacklo_epi8(z, o);
  const __m512i ihi = _mm512_unpackhi_epi8(z, o);
  const __m512i t0  = _mm512_shuffle_i64x2(ilo, ihi, 0x44);
  const __m512i t1  = _mm512_shuffle_i64x2(ilo, ihi, 0xEE);
  out0 = _mm512_shuffle_i64x2(t0, t0, 0xD8);
  out1 = _mm512_shuffle_i64x2(t1, t1, 0xD8);
}

static inline void deinterleave_bits_64B_avx512(
    __m512i v, __m512i mask_0f, __m512i lut_lo, __m512i lut_hi,
    __m256i &out_ev, __m256i &out_od) noexcept {
  const __m512i v_lo = _mm512_and_si512(v, mask_0f);
  const __m512i v_hi = _mm512_and_si512(_mm512_srli_epi16(v, 4), mask_0f);
  const __m512i comb = _mm512_or_si512(_mm512_shuffle_epi8(lut_lo, v_lo),
                                       _mm512_shuffle_epi8(lut_hi, v_hi));
  const __m512i c_ev = _mm512_and_si512(comb, mask_0f);
  const __m512i c_od = _mm512_and_si512(_mm512_srli_epi16(comb, 4), mask_0f);
  out_ev = _mm512_cvtepi16_epi8(_mm512_or_si512(c_ev, _mm512_srli_epi16(c_ev, 4)));
  out_od = _mm512_cvtepi16_epi8(_mm512_or_si512(c_od, _mm512_srli_epi16(c_od, 4)));
}

static inline void deinterleave_shuf_128B_avx512(
    __m512i a, __m512i b, __m512i v_shuf16, __m512i &out_ev, __m512i &out_od) noexcept {
  const __m512i sa = _mm512_shuffle_epi8(a, v_shuf16);
  const __m512i sb = _mm512_shuffle_epi8(b, v_shuf16);
  const __m512i u0 = _mm512_shuffle_i64x2(sa, sb, 0x88);
  const __m512i u1 = _mm512_shuffle_i64x2(sa, sb, 0xDD);
  out_ev = _mm512_unpacklo_epi64(u0, u1);
  out_od = _mm512_unpackhi_epi64(u0, u1);
}
#endif

template <class Ops>
BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FAST_U8_STEP_ATTR static Level forward_pred_1024(
    U32 w0_packed, U8 tot_u8,
    const U8 * __restrict__ src, U8 * __restrict__ dst, Level prev,
    U64 * __restrict__ pred_bits, U64 * __restrict__ cheap_words, int limit) noexcept {
#if BOBCAT_FEC_TU_ISA == 3
  if constexpr (Ops::width == 64) {
    const __m512i v_low = _mm512_set1_epi8(static_cast<char>(prev.least));
    const __m512i v_mw0 = _mm512_set1_epi32(static_cast<int>(w0_packed));
    const __m512i v_tot = _mm512_set1_epi8(static_cast<char>(tot_u8));
    const __m512i v_254 = _mm512_set1_epi8(static_cast<char>(254));
    const __m512i v_lim = _mm512_set1_epi8(static_cast<char>(limit));
    __m512i best        = _mm512_set1_epi8(-1);
    const U8 * __restrict__ pat = kFixed1024.pattern;
    if (cheap_words != nullptr) {
      for (int j = 0; j < 1024; j += 64) {
        const __m512i x   = _mm512_sub_epi8(_mm512_load_si512(src + j),        v_low);
        const __m512i y   = _mm512_sub_epi8(_mm512_load_si512(src + 1024 + j), v_low);
        const __m512i q   = _mm512_shuffle_epi8(v_mw0, _mm512_load_si512(pat + j));
        const __m512i r   = _mm512_sub_epi8(v_tot, q);
        const __m512i c00 = _mm512_min_epu8(_mm512_adds_epu8(x, q), v_254);
        const __m512i c10 = _mm512_min_epu8(_mm512_adds_epu8(y, r), v_254);
        const __m512i c01 = _mm512_min_epu8(_mm512_adds_epu8(x, r), v_254);
        const __m512i c11 = _mm512_min_epu8(_mm512_adds_epu8(y, q), v_254);
        const __m512i z   = _mm512_min_epu8(c00, c10);
        const __m512i o   = _mm512_min_epu8(c01, c11);
        const __m512i h0  = _mm512_max_epu8(c00, c10);
        const __m512i h1  = _mm512_max_epu8(c01, c11);
        const int g       = j >> 6;
        pred_bits[g]        = _mm512_cmpgt_epu8_mask(c00, c10);
        pred_bits[16 + g]   = _mm512_cmpgt_epu8_mask(c01, c11);
        cheap_words[g]      = _mm512_cmple_epu8_mask(_mm512_sub_epi8(h0, z), v_lim);
        cheap_words[16 + g] = _mm512_cmple_epu8_mask(_mm512_sub_epi8(h1, o), v_lim);
        best = _mm512_min_epu8(best, _mm512_min_epu8(z, o));
        interleave_store_128B_avx512(dst + 2 * j, z, o);
      }
    } else {
      for (int j = 0; j < 1024; j += 64) {
        const __m512i x   = _mm512_sub_epi8(_mm512_load_si512(src + j),        v_low);
        const __m512i y   = _mm512_sub_epi8(_mm512_load_si512(src + 1024 + j), v_low);
        const __m512i q   = _mm512_shuffle_epi8(v_mw0, _mm512_load_si512(pat + j));
        const __m512i r   = _mm512_sub_epi8(v_tot, q);
        const __m512i c00 = _mm512_min_epu8(_mm512_adds_epu8(x, q), v_254);
        const __m512i c10 = _mm512_min_epu8(_mm512_adds_epu8(y, r), v_254);
        const __m512i c01 = _mm512_min_epu8(_mm512_adds_epu8(x, r), v_254);
        const __m512i c11 = _mm512_min_epu8(_mm512_adds_epu8(y, q), v_254);
        const __m512i z   = _mm512_min_epu8(c00, c10);
        const __m512i o   = _mm512_min_epu8(c01, c11);
        const int g       = j >> 6;
        pred_bits[g]      = _mm512_cmpgt_epu8_mask(c00, c10);
        pred_bits[16 + g] = _mm512_cmpgt_epu8_mask(c01, c11);
        best = _mm512_min_epu8(best, _mm512_min_epu8(z, o));
        interleave_store_128B_avx512(dst + 2 * j, z, o);
      }
    }
    return {prev.offset + prev.least, Ops::reduce(best)};
  }
#endif
  const auto v_mw0 = Ops::splat_w0(w0_packed);
  const auto low   = Ops::splat(prev.least);
  const auto total = Ops::splat(tot_u8);
  auto best        = Ops::splat(255);
  BOBCAT_FEC_NOVEC_LOOP
  for (int j = 0; j < 1024; j += Ops::width) {
    const auto x   = Ops::minus(Ops::load(src + j),        low);
    const auto y   = Ops::minus(Ops::load(src + 1024 + j), low);
    const auto q   = Ops::cost_w0(v_mw0, Ops::load(kFixed1024.pattern + j));
    const auto r   = Ops::minus(total, q);
    const auto c00 = Ops::add(x, q);
    const auto c10 = Ops::add(y, r);
    const auto c01 = Ops::add(x, r);
    const auto c11 = Ops::add(y, q);
    const auto z   = Ops::least(c00, c10);
    const auto o   = Ops::least(c01, c11);
    Ops::store_pred_pair(pred_bits, j, Ops::win(c00, c10), Ops::win(c01, c11));
    if (cheap_words != nullptr) {
      Ops::store_mask(cheap_words,      j, Ops::forks(Ops::minus(Ops::most(c00, c10), z), limit));
      Ops::store_mask(cheap_words + 16, j, Ops::forks(Ops::minus(Ops::most(c01, c11), o), limit));
    }
    best = Ops::least(best, Ops::least(z, o));
    Ops::interleave(dst + 2 * j, z, o);
  }
  return {prev.offset + prev.least, Ops::reduce(best)};
}

template <class Ops>
BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FAST_U8_STEP_ATTR static Level forward_gap_1024(
    U32 w0_packed, U8 tot_u8,
    const U8 * __restrict__ src, U8 * __restrict__ dst, Level prev,
    I8 * __restrict__ gap_out) noexcept {
#if BOBCAT_FEC_TU_ISA == 3
  if constexpr (Ops::width == 64) {
    const __m512i v_low  = _mm512_set1_epi8(static_cast<char>(prev.least));
    const __m512i v_mw0  = _mm512_set1_epi32(static_cast<int>(w0_packed));
    const __m512i v_tot  = _mm512_set1_epi8(static_cast<char>(tot_u8));
    const __m512i v_bias = _mm512_set1_epi8(-128);
    const __m512i v_254  = _mm512_set1_epi8(static_cast<char>(254));
    __m512i best         = _mm512_set1_epi8(-1);
    const U8 * __restrict__ pat = kFixed1024.pattern;
    for (int j = 0; j < 1024; j += 64) {
      const __m512i a = _mm512_sub_epi8(_mm512_load_si512(src + j),        v_low);
      const __m512i b = _mm512_sub_epi8(_mm512_load_si512(src + 1024 + j), v_low);
      const __m512i q = _mm512_shuffle_epi8(v_mw0, _mm512_load_si512(pat + j));
      const __m512i r = _mm512_sub_epi8(v_tot, q);
      _mm512_store_si512(gap_out + j, _mm512_subs_epi8(_mm512_xor_si512(b, v_bias), _mm512_xor_si512(a, v_bias)));
      const __m512i z = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(a, q), _mm512_adds_epu8(b, r)), v_254);
      const __m512i o = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(a, r), _mm512_adds_epu8(b, q)), v_254);
      best = _mm512_min_epu8(best, _mm512_min_epu8(z, o));
      interleave_store_128B_avx512(dst + 2 * j, z, o);
    }
    return {prev.offset + prev.least, Ops::reduce(best)};
  }
#endif
  const auto v_mw0 = Ops::splat_w0(w0_packed);
  const auto low   = Ops::splat(prev.least);
  const auto total = Ops::splat(tot_u8);
  auto best        = Ops::splat(255);
  BOBCAT_FEC_NOVEC_LOOP
  for (int j = 0; j < 1024; j += Ops::width) {
    const auto a = Ops::minus(Ops::load(src + j),        low);
    const auto b = Ops::minus(Ops::load(src + 1024 + j), low);
    const auto q = Ops::cost_w0(v_mw0, Ops::load(kFixed1024.pattern + j));
    const auto r = Ops::minus(total, q);
    Ops::store_gap(gap_out + j, a, b);
    const auto z = Ops::least(Ops::add(a, q), Ops::add(b, r));
    const auto o = Ops::least(Ops::add(a, r), Ops::add(b, q));
    best = Ops::least(best, Ops::least(z, o));
    Ops::interleave(dst + 2 * j, z, o);
  }
  return {prev.offset + prev.least, Ops::reduce(best)};
}

template <class Ops>
BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FAST_U8_STEP_ATTR static Level forward_gap_2step_1024(
    U32 w0_a, U8 tot_a, U32 w0_b, U8 tot_b,
    const U8 * __restrict__ src, U8 * __restrict__ dst, Level prev,
    I8 * __restrict__ gap_out0, I8 * __restrict__ gap_out1) noexcept {
#if BOBCAT_FEC_TU_ISA == 3
  const __m512i v_low  = _mm512_set1_epi8(static_cast<char>(prev.least));
  const __m512i v_mw0a = _mm512_set1_epi32(static_cast<int>(w0_a));
  const __m512i v_tota = _mm512_set1_epi8(static_cast<char>(tot_a));
  const __m512i v_mw0b = _mm512_set1_epi32(static_cast<int>(w0_b));
  const __m512i v_totb = _mm512_set1_epi8(static_cast<char>(tot_b));
  const __m512i v_bias = _mm512_set1_epi8(-128);
  const __m512i v_254  = _mm512_set1_epi8(static_cast<char>(254));
  __m512i best         = _mm512_set1_epi8(-1);
  const U8 * __restrict__ pat = kFixed1024.pattern;
  for (int j = 0; j < 512; j += 64) {
    __m512i m_lo0, m_lo1, m_hi0, m_hi1;
    {
      const __m512i a = _mm512_sub_epi8(_mm512_load_si512(src + j),        v_low);
      const __m512i b = _mm512_sub_epi8(_mm512_load_si512(src + 1024 + j), v_low);
      const __m512i q = _mm512_shuffle_epi8(v_mw0a, _mm512_load_si512(pat + j));
      const __m512i r = _mm512_sub_epi8(v_tota, q);
      _mm512_store_si512(gap_out0 + j, _mm512_subs_epi8(_mm512_xor_si512(b, v_bias), _mm512_xor_si512(a, v_bias)));
      const __m512i z = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(a, q), _mm512_adds_epu8(b, r)), v_254);
      const __m512i o = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(a, r), _mm512_adds_epu8(b, q)), v_254);
      interleave_regs_128B_avx512(z, o, m_lo0, m_lo1);
    }
    {
      const __m512i a = _mm512_sub_epi8(_mm512_load_si512(src + 512 + j),  v_low);
      const __m512i b = _mm512_sub_epi8(_mm512_load_si512(src + 1536 + j), v_low);
      const __m512i q = _mm512_shuffle_epi8(v_mw0a, _mm512_load_si512(pat + 512 + j));
      const __m512i r = _mm512_sub_epi8(v_tota, q);
      _mm512_store_si512(gap_out0 + 512 + j, _mm512_subs_epi8(_mm512_xor_si512(b, v_bias), _mm512_xor_si512(a, v_bias)));
      const __m512i z = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(a, q), _mm512_adds_epu8(b, r)), v_254);
      const __m512i o = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(a, r), _mm512_adds_epu8(b, q)), v_254);
      interleave_regs_128B_avx512(z, o, m_hi0, m_hi1);
    }
    {
      const int j2    = 2 * j;
      const __m512i q = _mm512_shuffle_epi8(v_mw0b, _mm512_load_si512(pat + j2));
      const __m512i r = _mm512_sub_epi8(v_totb, q);
      _mm512_store_si512(gap_out1 + j2, _mm512_subs_epi8(_mm512_xor_si512(m_hi0, v_bias), _mm512_xor_si512(m_lo0, v_bias)));
      const __m512i z = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(m_lo0, q), _mm512_adds_epu8(m_hi0, r)), v_254);
      const __m512i o = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(m_lo0, r), _mm512_adds_epu8(m_hi0, q)), v_254);
      best = _mm512_min_epu8(best, _mm512_min_epu8(z, o));
      interleave_store_128B_avx512(dst + 2 * j2, z, o);
    }
    {
      const int j2    = 2 * j + 64;
      const __m512i q = _mm512_shuffle_epi8(v_mw0b, _mm512_load_si512(pat + j2));
      const __m512i r = _mm512_sub_epi8(v_totb, q);
      _mm512_store_si512(gap_out1 + j2, _mm512_subs_epi8(_mm512_xor_si512(m_hi1, v_bias), _mm512_xor_si512(m_lo1, v_bias)));
      const __m512i z = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(m_lo1, q), _mm512_adds_epu8(m_hi1, r)), v_254);
      const __m512i o = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(m_lo1, r), _mm512_adds_epu8(m_hi1, q)), v_254);
      best = _mm512_min_epu8(best, _mm512_min_epu8(z, o));
      interleave_store_128B_avx512(dst + 2 * j2, z, o);
    }
  }
  return {prev.offset + prev.least, Ops::reduce(best)};
#else
  const auto mw0a = Ops::splat_w0(w0_a);
  const auto mw0b = Ops::splat_w0(w0_b);
  const auto low  = Ops::splat(prev.least);
  const auto tota = Ops::splat(tot_a);
  const auto totb = Ops::splat(tot_b);
  auto best       = Ops::splat(255);
  BOBCAT_FEC_NOVEC_LOOP
  for (int j = 0; j < 512; j += Ops::width) {
    typename Ops::W m_lo0, m_lo1, m_hi0, m_hi1;
    {
      const auto a = Ops::minus(Ops::load(src + j),        low);
      const auto b = Ops::minus(Ops::load(src + 1024 + j), low);
      const auto q = Ops::cost_w0(mw0a, Ops::load(kFixed1024.pattern + j));
      const auto r = Ops::minus(tota, q);
      Ops::store_gap(gap_out0 + j, a, b);
      const auto z = Ops::least(Ops::add(a, q), Ops::add(b, r));
      const auto o = Ops::least(Ops::add(a, r), Ops::add(b, q));
      Ops::interleave_regs(z, o, m_lo0, m_lo1);
    }
    {
      const auto a = Ops::minus(Ops::load(src + 512 + j),  low);
      const auto b = Ops::minus(Ops::load(src + 1536 + j), low);
      const auto q = Ops::cost_w0(mw0a, Ops::load(kFixed1024.pattern + 512 + j));
      const auto r = Ops::minus(tota, q);
      Ops::store_gap(gap_out0 + 512 + j, a, b);
      const auto z = Ops::least(Ops::add(a, q), Ops::add(b, r));
      const auto o = Ops::least(Ops::add(a, r), Ops::add(b, q));
      Ops::interleave_regs(z, o, m_hi0, m_hi1);
    }
    {
      const int j2 = 2 * j;
      const auto q = Ops::cost_w0(mw0b, Ops::load(kFixed1024.pattern + j2));
      const auto r = Ops::minus(totb, q);
      Ops::store_gap(gap_out1 + j2, m_lo0, m_hi0);
      const auto z = Ops::least(Ops::add(m_lo0, q), Ops::add(m_hi0, r));
      const auto o = Ops::least(Ops::add(m_lo0, r), Ops::add(m_hi0, q));
      best = Ops::least(best, Ops::least(z, o));
      Ops::interleave(dst + 2 * j2, z, o);
    }
    {
      const int j2 = 2 * j + Ops::width;
      const auto q = Ops::cost_w0(mw0b, Ops::load(kFixed1024.pattern + j2));
      const auto r = Ops::minus(totb, q);
      Ops::store_gap(gap_out1 + j2, m_lo1, m_hi1);
      const auto z = Ops::least(Ops::add(m_lo1, q), Ops::add(m_hi1, r));
      const auto o = Ops::least(Ops::add(m_lo1, r), Ops::add(m_hi1, q));
      best = Ops::least(best, Ops::least(z, o));
      Ops::interleave(dst + 2 * j2, z, o);
    }
  }
  return {prev.offset + prev.least, Ops::reduce(best)};
#endif
}

#if !defined(BOBCAT_SLIM_ZT)
inline constexpr U8HalfGapPolicy kFixed1024Policies[4] = {
    { 85,  463,   420, 8, 6,  9, 14, 6}, // ULTRA_FAST (handled by Fixed1024DialWorkspace)
    { 96, 1023,   920, 6, 6,  9, 27, 5}, // FAST       (handled by Fixed1024DialWorkspace)
    {125, 8703, 11500, 5, 8,  6, 64, 6}, // BALANCED
    {125, 8703, 17000, 3, 8,  6, 64, 6}  // DEEP
};

template <int MaxCap>
struct alignas(64) Fixed1024Workspace {
  static_assert(MaxCap == 511 || MaxCap == 1023 || MaxCap == 8703);
  static constexpr bool UsePackedU16 = (MaxCap <= 1023);
  static constexpr bool HasHi1Plane  = (MaxCap == 1023);
  static constexpr unsigned kIdMask  = (MaxCap == 511) ? 511u : 1023u;
  static constexpr unsigned kSynSh   = (MaxCap == 511) ? 9u   : 10u;
  static constexpr unsigned kSynLoM  = (MaxCap == 511) ? 127u : 63u;

  static constexpr int kStates    = 2048;
  static constexpr int kHalf      = 1024;
  static constexpr int kK         = 512;
  static constexpr int kLen       = 530;
  static constexpr int kG         = 519; // kLen - 11
  static constexpr int ArenaBytes = (MaxCap == 511)  ? (486 * 1024)
                                  : (MaxCap == 1023) ? (484 * 1024)
                                                     : (436 * 1024);

  struct SeenCache1024 {
    alignas(64) U32 sigs[64];
    U64 words[64][8];
    int count = 0;

    static inline U32 sig32_of(const U64 *u) noexcept {
      const U64 h = u[0]
                  ^ (u[1] * 0x9E3779B97F4A7C15ULL)
                  ^ (u[2] * 0xBF58476D1CE4E5B9ULL)
                  ^ (u[3] * 0x94D049BB133111EBULL)
                  ^ (u[4] * 0xD6E8FEB86659FD93ULL)
                  ^ (u[5] * 0xA0761D6478BD642FULL)
                  ^ (u[6] * 0xE7037ED1A0B428DBULL)
                  ^ (u[7] * 0x8EBC6AF09C88C6E3ULL);
      return static_cast<U32>(h ^ (h >> 32u));
    }

    void reset() noexcept { count = 0; }

    bool contains(const U64 *u, int /*nw*/ = 8) const noexcept {
      if (count <= 0) return false;
      const U32 s = sig32_of(u);
#if BOBCAT_FEC_TU_ISA == 3
      const __m256i vs = _mm256_set1_epi32(static_cast<int>(s));
      for (int base = 0; base < count; base += 8) {
        const int rem = count - base;
        const __mmask8 valid = (rem >= 8) ? __mmask8{0xFFu}
                                          : static_cast<__mmask8>((1u << static_cast<unsigned>(rem)) - 1u);
        unsigned m = static_cast<unsigned>(
            _mm256_mask_cmpeq_epi32_mask(valid, _mm256_load_si256(reinterpret_cast<const __m256i *>(sigs + base)), vs));
#if defined(__GNUC__) || defined(__clang__)
        __asm__("" : "+r"(m));
#endif
        while (m != 0u) {
          const int bit = ctz64_u8(m);
          m &= (m - 1u);
          const int i = base + bit;
          int w = 0;
          while (w < 8 && words[i][w] == u[w]) ++w;
          if (w == 8) return true;
        }
      }
      return false;
#else
      for (int i = 0; i < count; ++i) {
        if (sigs[i] != s) continue;
        int w = 0;
        while (w < 8 && words[i][w] == u[w]) ++w;
        if (w == 8) return true;
      }
      return false;
#endif
    }

    void insert(const U64 *u, int /*nw*/ = 8) noexcept {
      if (count >= 64) return;
      sigs[count] = sig32_of(u);
      copy_u64_n_novec(words[count], u, 8);
      ++count;
    }
  };

  struct alignas(64) BuildScratchU16 {
    alignas(64) U32 obs_w0[536];
    alignas(64) U8  obs_tot[576];
    alignas(64) U8  ping[2][kStates];
    alignas(64) U8  room[kStates];
    alignas(64) U16 paths[2][kStates];
    alignas(64) U64 hi6[2][32];
    alignas(64) U8  win_anchor[kStates];
    alignas(64) U64 fork_mask[32];
    alignas(64) U64 dec_tmp[32];
    alignas(64) U16 fold_hist4[4][64];
    int             fold_hist[64];
    int             seg_hist[64];
    int             cheap_ticks[16];
    StepMetric      sm_tmp;
    Level           win_level;
    alignas(64) U16 remap_buf[MaxCap + 1];
  };

  struct alignas(64) BuildScratchSplit {
    alignas(64) U32 obs_w0[536];
    alignas(64) U8  obs_tot[576];
    alignas(64) U8  ping[2][kStates];
    alignas(64) U8  room[kStates];
    alignas(64) U16 path_id[2][kStates];
    alignas(64) U8  path_syn[2][kStates];
    alignas(64) U8  win_anchor[kStates];
    alignas(64) U64 fork_mask[32];
    alignas(64) U64 dec_tmp[32];
    alignas(64) U16 fold_hist4[4][64];
    int             fold_hist[64];
    int             seg_hist[64];
    int             cheap_ticks[16];
    StepMetric      sm_tmp;
    Level           win_level;
    alignas(64) U16 remap_buf[MaxCap + 1];
  };

  template <bool B, class T, class F> struct PickType { using type = T; };
  template <class T, class F> struct PickType<false, T, F> { using type = F; };
  using BuildScratch1024 = typename PickType<UsePackedU16, BuildScratchU16, BuildScratchSplit>::type;

  static constexpr int BuildBytes   = static_cast<int>((sizeof(BuildScratch1024) + 63u) & ~size_t{63u});
  static constexpr int GapBankBytes = ArenaBytes - BuildBytes;
  static constexpr int kBank256     = (GapBankBytes - 2048) / 256;
  static constexpr int kNMlPred     = (4 * kG <= kBank256) ? 0 : ((4 * kG - kBank256 + 2) / 3);
  static constexpr int kBTop        = 11 + kNMlPred;
  static constexpr int kCheapBytes  = (kNMlPred > 0 ? kNMlPred : 1) * 256;

  static_assert(GapBankBytes - kK * 256 >= kNMlPred * kHalf,
                "Single-slice Fixed1024 replay fits strictly below decision_row[0..511]!");

  using Search511_128  = GraphSearchT<511,  128, 256, Event64>;
  using Search1023_128 = GraphSearchT<1023, 128, 256, Event64>;
  using Search1279_128 = GraphSearchT<1279, 128, 256, Event64>;
  using Search4607_64  = GraphSearchT<4607,  64, 256, Event64>;
  using Search8703_32  = GraphSearchT<8703,  32, 256, Event64>;

  static_assert(MaxCap != 511  || (sizeof(Search511_128)  + kK * 256 <= ArenaBytes));
  static_assert(MaxCap != 1023 || (sizeof(Search1023_128) + kK * 256 <= ArenaBytes));
  static_assert(MaxCap != 8703 || (sizeof(Search4607_64)  + kK * 256 <= ArenaBytes &&
                                   sizeof(Search8703_32)  + kK * 256 <= ArenaBytes));

  struct GraphOrCheap {
    union {
      EventGraphT<MaxCap, Event64> g;
      alignas(64) U8               cheap_buf[kCheapBytes];
    };
    GraphOrCheap() noexcept {}
  };

  alignas(64) U8 arena[ArenaBytes];
  GraphOrCheap   gc;
  SeenCache1024  seen;
  U16            st_base[536];
  U64            u_ml[16];
  U64            u_base[16];
  U64            u_cand[16];
  bool           base_ready = false;

  Fixed1024Workspace() noexcept {}

  __attribute__((always_inline)) BuildScratch1024 &bs() noexcept {
    return *reinterpret_cast<BuildScratch1024 *>(arena);
  }
  __attribute__((always_inline)) U8 *gap_bank_base() noexcept {
    return arena + BuildBytes;
  }
  __attribute__((always_inline)) I8 *gap_row(int idx) noexcept {
    return reinterpret_cast<I8 *>(gap_bank_base() + static_cast<size_t>(idx) * 1024u);
  }
  __attribute__((always_inline)) U64 *decision_row(int t) noexcept {
    return reinterpret_cast<U64 *>(arena + ArenaBytes - static_cast<size_t>(kK - t) * 256u);
  }

  // Fused Single-Loop Branchless Half-Gap + Packed-U16 Link (`MaxCap <= 1023`):
  template <class Ops, bool HasGap>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FAST_U8_STEP_ATTR static U64 halfgap_fused_u16_step(
      BuildScratchU16 &b, int t, int cut, U8 col8,
      const I8 * __restrict__ grow, U64 * __restrict__ dec_out) noexcept {
    const U8  * __restrict__ src   = b.ping[(t + 1) & 1];
    U8        * __restrict__ dst   = b.ping[t & 1];
    const U16 * __restrict__ p_src = b.paths[(t + 1) & 1];
    U16       * __restrict__ p_dst = b.paths[t & 1];
    U8        * __restrict__ room  = b.room;
    U64       * __restrict__ fmask = b.fork_mask;
    const U32 w0_packed            = b.obs_w0[t];
    const U8  tot_u8               = b.obs_tot[t];
    const U16 col_u16              = static_cast<U16>(static_cast<unsigned>(col8 & kSynLoM) << kSynSh);
    U64 any_fork                   = 0ULL;

#if BOBCAT_FEC_TU_ISA == 3
    if constexpr (Ops::width == 64) {
      const __m512i v_vd   = _mm512_load_si512(kAvx512TabU8.deint16);
      const __m512i v_dw16 = _mm512_broadcast_i32x4(
          _mm_setr_epi8(0,1, 4,5, 8,9, 12,13,  2,3, 6,7, 10,11, 14,15));
      const __m512i v_cut  = _mm512_set1_epi8(static_cast<char>(cut));
      const __m512i v_col  = _mm512_set1_epi16(static_cast<short>(col_u16));
      __mmask64 any_m      = 0;
      if constexpr (HasGap) {
        __builtin_prefetch(reinterpret_cast<const char *>(dec_out) - 512,       1, 3);
        __builtin_prefetch(reinterpret_cast<const char *>(dec_out) - 512 + 64,  1, 3);
        __builtin_prefetch(reinterpret_cast<const char *>(dec_out) - 512 + 128, 1, 3);
        __builtin_prefetch(reinterpret_cast<const char *>(dec_out) - 512 + 192, 1, 3);
        const __m512i v_mw0  = _mm512_set1_epi32(static_cast<int>(w0_packed));
        const __m512i v_tot  = _mm512_set1_epi8(static_cast<char>(tot_u8));
        const __m512i v_bias = _mm512_set1_epi8(-128);
        const U8 * __restrict__ pat = kFixed1024.pattern;
        for (int j = 0; j < 1024; j += 64) {
          __builtin_prefetch(grow - 2048 + j, 0, 3);
          __m512i l, r;
          deinterleave_shuf_128B_avx512(_mm512_load_si512(src + 2 * j), _mm512_load_si512(src + 2 * j + 64), v_vd, l, r);
          const __m512i q  = _mm512_shuffle_epi8(v_mw0, _mm512_load_si512(pat + j));
          const __m512i df = _mm512_sub_epi8(_mm512_sub_epi8(v_tot, q), q);
          const __m512i g  = _mm512_load_si512(grow + j);
          const __m512i ub = _mm512_xor_si512(_mm512_adds_epi8(g, df), v_bias);
          const __m512i vb = _mm512_xor_si512(_mm512_subs_epi8(g, df), v_bias);

          const int gi        = j >> 6;
          const __m512i x0    = _mm512_subs_epu8(l, _mm512_subs_epu8(v_bias, ub));
          const __m512i y0    = _mm512_subs_epu8(r, _mm512_subs_epu8(v_bias, vb));
          const __m512i lo0   = _mm512_min_epu8(x0, y0);
          const __m512i hi0   = _mm512_max_epu8(x0, y0);
          const __mmask64 w0  = _mm512_cmpgt_epu8_mask(y0, x0);
          const __mmask64 fm0 = _mm512_cmpge_epu8_mask(lo0, v_cut);
          _mm512_store_si512(dst + j,  hi0);
          _mm512_store_si512(room + j, lo0);
          dec_out[gi] = w0;
          fmask[gi]   = fm0;

          const __m512i x1    = _mm512_subs_epu8(l, _mm512_subs_epu8(ub, v_bias));
          const __m512i y1    = _mm512_subs_epu8(r, _mm512_subs_epu8(vb, v_bias));
          const __m512i lo1   = _mm512_min_epu8(x1, y1);
          const __m512i hi1   = _mm512_max_epu8(x1, y1);
          const __mmask64 w1  = _mm512_cmpgt_epu8_mask(y1, x1);
          const __mmask64 fm1 = _mm512_cmpge_epu8_mask(lo1, v_cut);
          _mm512_store_si512(dst + 1024 + j,  hi1);
          _mm512_store_si512(room + 1024 + j, lo1);
          dec_out[16 + gi] = w1;
          fmask[16 + gi]   = fm1;
          any_m |= (fm0 | fm1);

          __m512i e0, o0_raw, e1, o1_raw;
          deinterleave_shuf_128B_avx512(_mm512_load_si512(p_src + 2 * j), _mm512_load_si512(p_src + 2 * j + 32), v_dw16, e0, o0_raw);
          const __m512i o0 = _mm512_xor_si512(o0_raw, v_col);
          _mm512_store_si512(p_dst + j,        _mm512_mask_blend_epi16(static_cast<__mmask32>(w0), e0, o0));
          _mm512_store_si512(p_dst + 1024 + j, _mm512_mask_blend_epi16(static_cast<__mmask32>(w1), e0, o0));

          deinterleave_shuf_128B_avx512(_mm512_load_si512(p_src + 2 * j + 64), _mm512_load_si512(p_src + 2 * j + 96), v_dw16, e1, o1_raw);
          const __m512i o1 = _mm512_xor_si512(o1_raw, v_col);
          _mm512_store_si512(p_dst + j + 32,        _mm512_mask_blend_epi16(static_cast<__mmask32>(w0 >> 32), e1, o1));
          _mm512_store_si512(p_dst + 1024 + j + 32, _mm512_mask_blend_epi16(static_cast<__mmask32>(w1 >> 32), e1, o1));
        }
      } else {
        (void)grow;
        const __m512i v_zero = _mm512_setzero_si512();
        for (int j = 0; j < 1024; j += 64) {
          __m512i l, r;
          deinterleave_shuf_128B_avx512(_mm512_load_si512(src + 2 * j), _mm512_load_si512(src + 2 * j + 64), v_vd, l, r);
          const __m512i lo0   = _mm512_min_epu8(l, r);
          const __m512i hi0   = _mm512_max_epu8(l, r);
          const __mmask64 w0  = _mm512_cmpgt_epu8_mask(r, l);
          const __mmask64 fm0 = _mm512_cmpge_epu8_mask(lo0, v_cut);
          const int gi        = j >> 6;
          _mm512_store_si512(dst + j,  hi0);
          _mm512_store_si512(room + j, lo0);
          dec_out[gi]      = w0;
          fmask[gi]        = fm0;
          _mm512_store_si512(dst + 1024 + j, v_zero);
          dec_out[16 + gi] = 0ULL;
          fmask[16 + gi]   = 0ULL;
          any_m |= fm0;

          __m512i e0, o0_raw, e1, o1_raw;
          deinterleave_shuf_128B_avx512(_mm512_load_si512(p_src + 2 * j), _mm512_load_si512(p_src + 2 * j + 32), v_dw16, e0, o0_raw);
          const __m512i o0 = _mm512_xor_si512(o0_raw, v_col);
          _mm512_store_si512(p_dst + j,        _mm512_mask_blend_epi16(static_cast<__mmask32>(w0), e0, o0));
          _mm512_store_si512(p_dst + 1024 + j, e0);

          deinterleave_shuf_128B_avx512(_mm512_load_si512(p_src + 2 * j + 64), _mm512_load_si512(p_src + 2 * j + 96), v_dw16, e1, o1_raw);
          const __m512i o1 = _mm512_xor_si512(o1_raw, v_col);
          _mm512_store_si512(p_dst + j + 32,        _mm512_mask_blend_epi16(static_cast<__mmask32>(w0 >> 32), e1, o1));
          _mm512_store_si512(p_dst + 1024 + j + 32, e1);
        }
      }
      if constexpr (HasHi1Plane) {
        const __m512i m0f    = _mm512_set1_epi8(0x0F);
        const __m512i lut_lo = _mm512_broadcast_i32x4(_mm_setr_epi8(
            0x00, 0x01, 0x10, 0x11, 0x02, 0x03, 0x12, 0x13,
            0x20, 0x21, 0x30, 0x31, 0x22, 0x23, 0x32, 0x33));
        const __m512i lut_hi = _mm512_broadcast_i32x4(_mm_setr_epi8(
            0x00, 0x04, 0x40, 0x44, 0x08, 0x0C, 0x48, 0x4C,
            static_cast<char>(0x80), static_cast<char>(0x84), static_cast<char>(0xC0), static_cast<char>(0xC4),
            static_cast<char>(0x88), static_cast<char>(0x8C), static_cast<char>(0xC8), static_cast<char>(0xCC)));
        const __m256i c6 = _mm256_set1_epi64x((col8 & 64u) ? -1LL : 0LL);
        const U64 * __restrict__ h6_s = b.hi6[(t + 1) & 1];
        U64       * __restrict__ h6_d = b.hi6[t & 1];
        for (int g = 0; g < 16; g += 4) {
          const __m256i w0v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dec_out + g));
          const __m256i w1v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dec_out + 16 + g));
          __m256i e6, o6_raw;
          deinterleave_bits_64B_avx512(_mm512_load_si512(h6_s + 2 * g), m0f, lut_lo, lut_hi, e6, o6_raw);
          const __m256i o6 = _mm256_xor_si256(o6_raw, c6);
          _mm256_store_si256(reinterpret_cast<__m256i *>(h6_d + g),      _mm256_ternarylogic_epi64(e6, o6, w0v, 0xD8));
          _mm256_store_si256(reinterpret_cast<__m256i *>(h6_d + 16 + g), _mm256_ternarylogic_epi64(e6, o6, w1v, 0xD8));
        }
      }
      return static_cast<U64>(any_m);
    }
#endif
    if constexpr (HasGap) {
      const auto v_mw0  = Ops::splat_w0(w0_packed);
      const auto v_tot  = Ops::splat(tot_u8);
      const auto v_bias = Ops::splat(0x80);
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < 1024; j += Ops::width) {
        const auto p  = Ops::load(src + 2 * j);
        const auto qv = Ops::load(src + 2 * j + Ops::width);
        typename Ops::W l, r;
        Ops::deinterleave(p, qv, l, r);
        const auto q   = Ops::cost_w0(v_mw0, Ops::load(kFixed1024.pattern + j));
        const auto dif = Ops::as_s(Ops::minus(Ops::minus(v_tot, q), q));
        const auto g   = Ops::load_s(grow + j);
        const auto ub  = Ops::bxor(Ops::as_u(Ops::adds_s(g, dif)), v_bias);
        const auto vb  = Ops::bxor(Ops::as_u(Ops::subs_s(g, dif)), v_bias);

        const auto x0  = Ops::subs_u(l, Ops::subs_u(v_bias, ub));
        const auto y0  = Ops::subs_u(r, Ops::subs_u(v_bias, vb));
        const auto lo0 = Ops::least(x0, y0);
        const auto hi0 = Ops::most(x0, y0);
        const U64  w0  = Ops::win(y0, x0);
        const U64  fm0 = Ops::ge_mask(lo0, cut);
        Ops::store(dst + j,  hi0);
        Ops::store(room + j, lo0);
        Ops::store_mask(dec_out, j, w0);
        Ops::store_mask(fmask,   j, fm0);

        const auto x1  = Ops::subs_u(l, Ops::subs_u(ub, v_bias));
        const auto y1  = Ops::subs_u(r, Ops::subs_u(vb, v_bias));
        const auto lo1 = Ops::least(x1, y1);
        const auto hi1 = Ops::most(x1, y1);
        const U64  w1  = Ops::win(y1, x1);
        const U64  fm1 = Ops::ge_mask(lo1, cut);
        Ops::store(dst + 1024 + j,  hi1);
        Ops::store(room + 1024 + j, lo1);
        Ops::store_mask(dec_out, 1024 + j, w1);
        Ops::store_mask(fmask,   1024 + j, fm1);
        any_fork |= (fm0 | fm1);
      }
    } else {
      (void)grow;
      const auto vz = Ops::splat(0);
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < 1024; j += Ops::width) {
        const auto p  = Ops::load(src + 2 * j);
        const auto qv = Ops::load(src + 2 * j + Ops::width);
        typename Ops::W l, r;
        Ops::deinterleave(p, qv, l, r);
        const auto lo0 = Ops::least(l, r);
        const auto hi0 = Ops::most(l, r);
        const U64  w0  = Ops::win(r, l);
        const U64  fm0 = Ops::ge_mask(lo0, cut);
        Ops::store(dst + j,  hi0);
        Ops::store(room + j, lo0);
        Ops::store_mask(dec_out, j, w0);
        Ops::store_mask(fmask,   j, fm0);
        any_fork |= fm0;

        Ops::store(dst + 1024 + j,  vz);
        Ops::store(room + 1024 + j, vz);
        Ops::store_mask(dec_out, 1024 + j, 0ULL);
        Ops::store_mask(fmask,   1024 + j, 0ULL);
      }
    }
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < 1024; j += Ops::width) {
      const U64 w0 = dec_out[j >> 6] >> static_cast<unsigned>(j & 63);
      const U64 w1 = dec_out[16 + (j >> 6)] >> static_cast<unsigned>(j & 63);
      Ops::link16_pair(p_dst + j, p_dst + 1024 + j, p_src + 2 * j, w0, w1, col_u16);
    }
    if constexpr (HasHi1Plane) {
      const U64 c6 = U64{0} - static_cast<U64>((col8 >> 6u) & 1u);
      const U64 * __restrict__ h6_s = b.hi6[(t + 1) & 1];
      U64       * __restrict__ h6_d = b.hi6[t & 1];
      for (int g = 0; g < 16; ++g) {
        const U64 w0  = dec_out[g];
        const U64 w1  = dec_out[16 + g];
        const U64 a6  = h6_s[2 * g], b6 = h6_s[2 * g + 1];
        const U64 ev6 = static_cast<U64>(compact_even_bits_u64(a6)) | (static_cast<U64>(compact_even_bits_u64(b6)) << 32u);
        const U64 od6 = (static_cast<U64>(compact_even_bits_u64(a6 >> 1u)) | (static_cast<U64>(compact_even_bits_u64(b6 >> 1u)) << 32u)) ^ c6;
        h6_d[g]      = ev6 ^ ((ev6 ^ od6) & w0);
        h6_d[16 + g] = ev6 ^ ((ev6 ^ od6) & w1);
      }
    }
    return any_fork;
  }

  // Fused Single-Loop Branchless Half-Gap + Split (`U16 path_id + U8 path_syn`) Link (`BALANCED` & `DEEP`):
  template <class Ops, bool HasGap>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FAST_U8_STEP_ATTR static U64 halfgap_fused_split_step(
      BuildScratchSplit &b, int t, int cut, U8 col8, bool has_ids,
      const I8 * __restrict__ grow, U64 * __restrict__ dec_out) noexcept {
    const U8  * __restrict__ src     = b.ping[(t + 1) & 1];
    U8        * __restrict__ dst     = b.ping[t & 1];
    const U8  * __restrict__ syn_src = b.path_syn[(t + 1) & 1];
    U8        * __restrict__ syn_dst = b.path_syn[t & 1];
    const U16 * __restrict__ id_src  = b.path_id[(t + 1) & 1];
    U16       * __restrict__ id_dst  = b.path_id[t & 1];
    U8        * __restrict__ room    = b.room;
    U64       * __restrict__ fmask   = b.fork_mask;
    const U32 w0_packed              = b.obs_w0[t];
    const U8  tot_u8                 = b.obs_tot[t];
    U64 any_fork                     = 0ULL;

#if BOBCAT_FEC_TU_ISA == 3
    if constexpr (Ops::width == 64) {
      const __m512i v_vd   = _mm512_load_si512(kAvx512TabU8.deint16);
      const __m512i v_dw16 = _mm512_broadcast_i32x4(
          _mm_setr_epi8(0,1, 4,5, 8,9, 12,13,  2,3, 6,7, 10,11, 14,15));
      const __m512i v_cut  = _mm512_set1_epi8(static_cast<char>(cut));
      const __m512i v_col8 = _mm512_set1_epi8(static_cast<char>(col8));
      __mmask64 any_m      = 0;
      if constexpr (HasGap) {
        __builtin_prefetch(reinterpret_cast<const char *>(dec_out) - 512,       1, 3);
        __builtin_prefetch(reinterpret_cast<const char *>(dec_out) - 512 + 64,  1, 3);
        __builtin_prefetch(reinterpret_cast<const char *>(dec_out) - 512 + 128, 1, 3);
        __builtin_prefetch(reinterpret_cast<const char *>(dec_out) - 512 + 192, 1, 3);
        const __m512i v_mw0  = _mm512_set1_epi32(static_cast<int>(w0_packed));
        const __m512i v_tot  = _mm512_set1_epi8(static_cast<char>(tot_u8));
        const __m512i v_bias = _mm512_set1_epi8(-128);
        const U8 * __restrict__ pat = kFixed1024.pattern;
        for (int j = 0; j < 1024; j += 64) {
          __builtin_prefetch(grow - 2048 + j, 0, 3);
          __m512i l, r;
          deinterleave_shuf_128B_avx512(_mm512_load_si512(src + 2 * j), _mm512_load_si512(src + 2 * j + 64), v_vd, l, r);
          const __m512i q  = _mm512_shuffle_epi8(v_mw0, _mm512_load_si512(pat + j));
          const __m512i df = _mm512_sub_epi8(_mm512_sub_epi8(v_tot, q), q);
          const __m512i g  = _mm512_load_si512(grow + j);
          const __m512i ub = _mm512_xor_si512(_mm512_adds_epi8(g, df), v_bias);
          const __m512i vb = _mm512_xor_si512(_mm512_subs_epi8(g, df), v_bias);

          const int gi        = j >> 6;
          const __m512i x0    = _mm512_subs_epu8(l, _mm512_subs_epu8(v_bias, ub));
          const __m512i y0    = _mm512_subs_epu8(r, _mm512_subs_epu8(v_bias, vb));
          const __m512i lo0   = _mm512_min_epu8(x0, y0);
          const __m512i hi0   = _mm512_max_epu8(x0, y0);
          const __mmask64 w0  = _mm512_cmpgt_epu8_mask(y0, x0);
          const __mmask64 fm0 = _mm512_cmpge_epu8_mask(lo0, v_cut);
          _mm512_store_si512(dst + j,  hi0);
          _mm512_store_si512(room + j, lo0);
          dec_out[gi] = w0;
          fmask[gi]   = fm0;

          const __m512i x1    = _mm512_subs_epu8(l, _mm512_subs_epu8(ub, v_bias));
          const __m512i y1    = _mm512_subs_epu8(r, _mm512_subs_epu8(vb, v_bias));
          const __m512i lo1   = _mm512_min_epu8(x1, y1);
          const __m512i hi1   = _mm512_max_epu8(x1, y1);
          const __mmask64 w1  = _mm512_cmpgt_epu8_mask(y1, x1);
          const __mmask64 fm1 = _mm512_cmpge_epu8_mask(lo1, v_cut);
          _mm512_store_si512(dst + 1024 + j,  hi1);
          _mm512_store_si512(room + 1024 + j, lo1);
          dec_out[16 + gi] = w1;
          fmask[16 + gi]   = fm1;
          any_m |= (fm0 | fm1);

          __m512i ev_s, od_s_raw;
          deinterleave_shuf_128B_avx512(_mm512_load_si512(syn_src + 2 * j), _mm512_load_si512(syn_src + 2 * j + 64), v_vd, ev_s, od_s_raw);
          const __m512i od_s = _mm512_xor_si512(od_s_raw, v_col8);
          _mm512_store_si512(syn_dst + j,        _mm512_mask_blend_epi8(w0, ev_s, od_s));
          _mm512_store_si512(syn_dst + 1024 + j, _mm512_mask_blend_epi8(w1, ev_s, od_s));

          if (has_ids) {
            __m512i e0, o0, e1, o1;
            deinterleave_shuf_128B_avx512(_mm512_load_si512(id_src + 2 * j), _mm512_load_si512(id_src + 2 * j + 32), v_dw16, e0, o0);
            _mm512_store_si512(id_dst + j,        _mm512_mask_blend_epi16(static_cast<__mmask32>(w0), e0, o0));
            _mm512_store_si512(id_dst + 1024 + j, _mm512_mask_blend_epi16(static_cast<__mmask32>(w1), e0, o0));

            deinterleave_shuf_128B_avx512(_mm512_load_si512(id_src + 2 * j + 64), _mm512_load_si512(id_src + 2 * j + 96), v_dw16, e1, o1);
            _mm512_store_si512(id_dst + j + 32,        _mm512_mask_blend_epi16(static_cast<__mmask32>(w0 >> 32), e1, o1));
            _mm512_store_si512(id_dst + 1024 + j + 32, _mm512_mask_blend_epi16(static_cast<__mmask32>(w1 >> 32), e1, o1));
          }
        }
        return static_cast<U64>(any_m);
      } else {
        (void)grow;
        const __m512i v_zero = _mm512_setzero_si512();
        for (int j = 0; j < 1024; j += 64) {
          __m512i l, r;
          deinterleave_shuf_128B_avx512(_mm512_load_si512(src + 2 * j), _mm512_load_si512(src + 2 * j + 64), v_vd, l, r);
          const __m512i lo0   = _mm512_min_epu8(l, r);
          const __m512i hi0   = _mm512_max_epu8(l, r);
          const __mmask64 w0  = _mm512_cmpgt_epu8_mask(r, l);
          const __mmask64 fm0 = _mm512_cmpge_epu8_mask(lo0, v_cut);
          const int gi        = j >> 6;
          _mm512_store_si512(dst + j,  hi0);
          _mm512_store_si512(room + j, lo0);
          dec_out[gi]      = w0;
          fmask[gi]        = fm0;
          _mm512_store_si512(dst + 1024 + j, v_zero);
          dec_out[16 + gi] = 0ULL;
          fmask[16 + gi]   = 0ULL;
          any_m |= fm0;

          __m512i ev_s, od_s_raw;
          deinterleave_shuf_128B_avx512(_mm512_load_si512(syn_src + 2 * j), _mm512_load_si512(syn_src + 2 * j + 64), v_vd, ev_s, od_s_raw);
          const __m512i od_s = _mm512_xor_si512(od_s_raw, v_col8);
          _mm512_store_si512(syn_dst + j,        _mm512_mask_blend_epi8(w0, ev_s, od_s));
          _mm512_store_si512(syn_dst + 1024 + j, ev_s);

          if (has_ids) {
            __m512i e0, o0, e1, o1;
            deinterleave_shuf_128B_avx512(_mm512_load_si512(id_src + 2 * j), _mm512_load_si512(id_src + 2 * j + 32), v_dw16, e0, o0);
            _mm512_store_si512(id_dst + j,        _mm512_mask_blend_epi16(static_cast<__mmask32>(w0), e0, o0));
            _mm512_store_si512(id_dst + 1024 + j, e0);

            deinterleave_shuf_128B_avx512(_mm512_load_si512(id_src + 2 * j + 64), _mm512_load_si512(id_src + 2 * j + 96), v_dw16, e1, o1);
            _mm512_store_si512(id_dst + j + 32,        _mm512_mask_blend_epi16(static_cast<__mmask32>(w0 >> 32), e1, o1));
            _mm512_store_si512(id_dst + 1024 + j + 32, e1);
          }
        }
        return static_cast<U64>(any_m);
      }
    }
#endif
    if constexpr (HasGap) {
      const auto v_mw0  = Ops::splat_w0(w0_packed);
      const auto v_tot  = Ops::splat(tot_u8);
      const auto v_bias = Ops::splat(0x80);
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < 1024; j += Ops::width) {
        const auto p  = Ops::load(src + 2 * j);
        const auto qv = Ops::load(src + 2 * j + Ops::width);
        typename Ops::W l, r;
        Ops::deinterleave(p, qv, l, r);
        const auto q   = Ops::cost_w0(v_mw0, Ops::load(kFixed1024.pattern + j));
        const auto dif = Ops::as_s(Ops::minus(Ops::minus(v_tot, q), q));
        const auto g   = Ops::load_s(grow + j);
        const auto ub  = Ops::bxor(Ops::as_u(Ops::adds_s(g, dif)), v_bias);
        const auto vb  = Ops::bxor(Ops::as_u(Ops::subs_s(g, dif)), v_bias);

        const auto x0  = Ops::subs_u(l, Ops::subs_u(v_bias, ub));
        const auto y0  = Ops::subs_u(r, Ops::subs_u(v_bias, vb));
        const auto lo0 = Ops::least(x0, y0);
        const auto hi0 = Ops::most(x0, y0);
        const U64  w0  = Ops::win(y0, x0);
        const U64  fm0 = Ops::ge_mask(lo0, cut);
        Ops::store(dst + j,  hi0);
        Ops::store(room + j, lo0);
        Ops::store_mask(dec_out, j, w0);
        Ops::store_mask(fmask,   j, fm0);

        const auto x1  = Ops::subs_u(l, Ops::subs_u(ub, v_bias));
        const auto y1  = Ops::subs_u(r, Ops::subs_u(vb, v_bias));
        const auto lo1 = Ops::least(x1, y1);
        const auto hi1 = Ops::most(x1, y1);
        const U64  w1  = Ops::win(y1, x1);
        const U64  fm1 = Ops::ge_mask(lo1, cut);
        Ops::store(dst + 1024 + j,  hi1);
        Ops::store(room + 1024 + j, lo1);
        Ops::store_mask(dec_out, 1024 + j, w1);
        Ops::store_mask(fmask,   1024 + j, fm1);
        any_fork |= (fm0 | fm1);
      }
    } else {
      (void)grow;
      const auto vz = Ops::splat(0);
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < 1024; j += Ops::width) {
        const auto p  = Ops::load(src + 2 * j);
        const auto qv = Ops::load(src + 2 * j + Ops::width);
        typename Ops::W l, r;
        Ops::deinterleave(p, qv, l, r);
        const auto lo0 = Ops::least(l, r);
        const auto hi0 = Ops::most(l, r);
        const U64  w0  = Ops::win(r, l);
        const U64  fm0 = Ops::ge_mask(lo0, cut);
        Ops::store(dst + j,  hi0);
        Ops::store(room + j, lo0);
        Ops::store_mask(dec_out, j, w0);
        Ops::store_mask(fmask,   j, fm0);
        any_fork |= fm0;

        Ops::store(dst + 1024 + j,  vz);
        Ops::store(room + 1024 + j, vz);
        Ops::store_mask(dec_out, 1024 + j, 0ULL);
        Ops::store_mask(fmask,   1024 + j, 0ULL);
      }
    }
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < 1024; j += Ops::width) {
      const U64 w0 = dec_out[j >> 6] >> static_cast<unsigned>(j & 63);
      const U64 w1 = dec_out[16 + (j >> 6)] >> static_cast<unsigned>(j & 63);
      Ops::link8_pair(syn_dst + j, syn_dst + 1024 + j, syn_src + 2 * j, w0, w1, col8);
    }
    if (has_ids) {
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < 1024; j += Ops::width) {
        const U64 w0 = dec_out[j >> 6] >> static_cast<unsigned>(j & 63);
        const U64 w1 = dec_out[16 + (j >> 6)] >> static_cast<unsigned>(j & 63);
        Ops::link16_pair(id_dst + j, id_dst + 1024 + j, id_src + 2 * j, w0, w1, 0u);
      }
    }
    return any_fork;
  }

  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) void record_forks_u16(
      BuildScratchU16 &b, int t, int radius, int cap, U8 col8) noexcept {
    const U8  * __restrict__ dst    = b.ping[t & 1];
    const U8  * __restrict__ room   = b.room;
    const U16 * __restrict__ p_prev = b.paths[(t + 1) & 1];
    U16       * __restrict__ p_cur  = b.paths[t & 1];
    Event64   * __restrict__ ev_arr = gc.g.e;
    const U16 col_u16 = static_cast<U16>(static_cast<unsigned>(col8 & kSynLoM) << kSynSh);
    int n = gc.g.n;

#if BOBCAT_FEC_TU_ISA == 3
    U32 groups = 0u;
    for (int g = 0; g < 32; g += 8) {
      const __m512i x = _mm512_load_si512(b.fork_mask + g);
      groups |= static_cast<U32>(_mm512_test_epi64_mask(x, x)) << g;
    }
    const __m512i zip_lo   = _mm512_load_si512(kAvx512TabU8.ev_zip_lo);
    const __m512i zip_hi   = _mm512_load_si512(kAvx512TabU8.ev_zip_hi);
    const __m512i inc16    = _mm512_load_si512(kAvx512TabU8.id_inc16);
    const __m512i v_u16m   = _mm512_set1_epi32(0xFFFF);
    const __m512i v_idm    = _mm512_set1_epi32(static_cast<int>(kIdMask));
    const __m512i v_synm   = _mm512_set1_epi32(static_cast<int>(kSynLoM));
    const __m512i v_col_lo = _mm512_set1_epi32(static_cast<int>(col8 & kSynLoM));
    const __m512i v_rad1   = _mm512_set1_epi32(radius + 1);
    const __m512i v_63     = _mm512_set1_epi32(63);
    const __m512i v_255    = _mm512_set1_epi32(255);
    const __m512i v_tick   = _mm512_set1_epi32(t & 1023);
    const __m512i v_zero   = _mm512_setzero_si512();
    const U64 * __restrict__ h6_prev = b.hi6[(t + 1) & 1];
    const unsigned c6_m16 = ((col8 >> 6u) & 1u) ? 0xFFFFu : 0u;

    while (groups != 0u && n < cap) {
      const int w = ctz64_u8(groups);
      groups &= (groups - 1u);
      U64 fm = b.fork_mask[w];
      if (n + 64 <= cap) {
        const int base_j = w << 6;
        const int half_j = base_j & 1023;
        while (fm != 0ULL) {
          const int c          = ctz64_u8(fm) >> 4;
          const unsigned m16_u = static_cast<unsigned>((fm >> (16 * c)) & 0xFFFFu);
          fm &= ~(0xFFFFULL << (16 * c));
          const __mmask16 m16  = static_cast<__mmask16>(m16_u);
          const int cnt = static_cast<int>(kAvx512TabU8.popcnt8[m16_u & 0xFFu] +
                                           kAvx512TabU8.popcnt8[m16_u >> 8u]);
          const int off   = base_j + 16 * c;
          const int p_off = 2 * (half_j + 16 * c);

          const __m512i nrm_p  = _mm512_cvtepu16_epi32(_mm256_load_si256(reinterpret_cast<const __m256i *>(p_cur + off)));
          const __m512i pair_p = _mm512_load_si512(p_prev + p_off);
          const __m512i xor_p  = _mm512_xor_si512(_mm512_and_si512(pair_p, v_u16m), _mm512_srli_epi32(pair_p, 16));
          const __m512i nrm_id = _mm512_and_si512(nrm_p, v_idm);
          const __m512i alt_id = _mm512_and_si512(_mm512_xor_si512(xor_p, nrm_p), v_idm);
          __m512i vdf          = _mm512_and_si512(_mm512_xor_si512(_mm512_srli_epi32(xor_p, kSynSh), v_col_lo), v_synm);
          if constexpr (HasHi1Plane) {
            U32 p6_32 = 0u;
            __builtin_memcpy(&p6_32, reinterpret_cast<const U8 *>(h6_prev) + (p_off >> 3), 4u);
            const __mmask16 m6 = static_cast<__mmask16>(compact_even_bits_u64(p6_32 ^ (p6_32 >> 1u)) ^ c6_m16);
            vdf = _mm512_or_si512(vdf, _mm512_maskz_set1_epi32(m6, 64));
          }

          const __m512i vlo = _mm512_cvtepu8_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(room + off)));
          const __m512i vhi = _mm512_cvtepu8_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(dst + off)));
          const __m512i vdl = _mm512_and_si512(_mm512_sub_epi32(vhi, vlo), v_255);
          const __m512i vsc = _mm512_min_epi32(v_63, _mm512_srli_epi32(_mm512_max_epi32(v_zero, _mm512_sub_epi32(v_rad1, vlo)), 1));

          const __m512i dw_lo = _mm512_or_si512(nrm_id, _mm512_slli_epi32(alt_id, 16));
          const __m512i dw_hi = _mm512_or_si512(
              _mm512_or_si512(v_tick, _mm512_slli_epi32(vsc, 10)),
              _mm512_or_si512(_mm512_slli_epi32(vdl, 16), _mm512_slli_epi32(vdf, 24)));

          const __m512i c_lo = _mm512_maskz_compress_epi32(m16, dw_lo);
          const __m512i c_hi = _mm512_maskz_compress_epi32(m16, dw_hi);
          _mm512_storeu_si512(ev_arr + n + 1, _mm512_permutex2var_epi32(c_lo, zip_lo, c_hi));
          if (cnt > 8) {
            _mm512_storeu_si512(ev_arr + n + 9, _mm512_permutex2var_epi32(c_lo, zip_hi, c_hi));
          }

          const __m512i vids = _mm512_add_epi32(_mm512_set1_epi32(n), inc16);
          const __m512i nid  = _mm512_mask_expand_epi32(nrm_id, m16, vids);
          const __m512i pupd = _mm512_or_si512(_mm512_andnot_si512(v_idm, nrm_p), nid);
          _mm256_store_si256(reinterpret_cast<__m256i *>(p_cur + off), _mm512_cvtepi32_epi16(pupd));
          n += cnt;
        }
        continue;
      }
      while (fm != 0ULL && n < cap) {
        const int bit_i = ctz64_u8(fm);
        fm &= (fm - 1ULL);
        const int pos   = (w << 6) + bit_i;
        const int p_off = 2 * (pos & 1023);
        const U16 nrm_p = p_cur[pos];
        const U16 xor_p = static_cast<U16>(p_prev[p_off] ^ p_prev[p_off + 1] ^ col_u16);
        const U16 nrm   = static_cast<U16>(nrm_p & kIdMask);
        const U16 alt   = static_cast<U16>((xor_p ^ nrm_p) & kIdMask);
        const int lo_v  = static_cast<int>(room[pos]);
        const int hi_v  = static_cast<int>(dst[pos]);
        unsigned dif7   = static_cast<unsigned>((xor_p >> kSynSh) & kSynLoM);
        if constexpr (HasHi1Plane) {
          const unsigned d6 = static_cast<unsigned>(((h6_prev[p_off >> 6] >> (p_off & 62)) ^ (h6_prev[p_off >> 6] >> ((p_off & 62) + 1))) & 1ULL) ^ ((col8 >> 6u) & 1u);
          dif7 |= (d6 << 6u);
        }
        const int sc6   = mn_i(63, mx_i(0, (radius + 1 - lo_v) >> 1));
        ev_arr[++n]     = Event64::make(nrm, alt, t, sc6, hi_v - lo_v, static_cast<int>(dif7));
        p_cur[pos]      = static_cast<U16>((nrm_p & ~kIdMask) | static_cast<unsigned>(n));
      }
    }
#else
    const U64 * __restrict__ h6_prev = b.hi6[(t + 1) & 1];
    for (int w = 0; w < 32 && n < cap; ++w) {
      U64 fm = b.fork_mask[w];
      while (fm != 0ULL && n < cap) {
        const int bit_i = ctz64_u8(fm);
        fm &= (fm - 1ULL);
        const int pos   = (w << 6) + bit_i;
        const int p_off = 2 * (pos & 1023);
        const U16 nrm_p = p_cur[pos];
        const U16 xor_p = static_cast<U16>(p_prev[p_off] ^ p_prev[p_off + 1] ^ col_u16);
        const U16 nrm   = static_cast<U16>(nrm_p & kIdMask);
        const U16 alt   = static_cast<U16>((xor_p ^ nrm_p) & kIdMask);
        const int lo_v  = static_cast<int>(room[pos]);
        const int hi_v  = static_cast<int>(dst[pos]);
        unsigned dif7   = static_cast<unsigned>((xor_p >> kSynSh) & kSynLoM);
        if constexpr (HasHi1Plane) {
          const unsigned d6 = static_cast<unsigned>(((h6_prev[p_off >> 6] >> (p_off & 62)) ^ (h6_prev[p_off >> 6] >> ((p_off & 62) + 1))) & 1ULL) ^ ((col8 >> 6u) & 1u);
          dif7 |= (d6 << 6u);
        }
        const int sc6   = mn_i(63, mx_i(0, (radius + 1 - lo_v) >> 1));
        ev_arr[++n]     = Event64::make(nrm, alt, t, sc6, hi_v - lo_v, static_cast<int>(dif7));
        p_cur[pos]      = static_cast<U16>((nrm_p & ~kIdMask) | static_cast<unsigned>(n));
      }
    }
#endif
    gc.g.n = n;
  }

  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) void record_forks_split(
      BuildScratchSplit &b, int t, int radius, int cap, U8 col8, bool has_ids) noexcept {
    const U8  * __restrict__ dst      = b.ping[t & 1];
    const U8  * __restrict__ room     = b.room;
    const U16 * __restrict__ id_prev  = b.path_id[(t + 1) & 1];
    U16       * __restrict__ id_cur   = b.path_id[t & 1];
    const U8  * __restrict__ syn_prev = b.path_syn[(t + 1) & 1];
    Event64   * __restrict__ ev_arr   = gc.g.e;
    int n = gc.g.n;
    if (!has_ids) {
      zero_bytes_u8(id_cur, sizeof(b.path_id[0]));
    }

#if BOBCAT_FEC_TU_ISA == 3
    U32 groups = 0u;
    for (int g = 0; g < 32; g += 8) {
      const __m512i x = _mm512_load_si512(b.fork_mask + g);
      groups |= static_cast<U32>(_mm512_test_epi64_mask(x, x)) << g;
    }
    const __m512i zip_lo   = _mm512_load_si512(kAvx512TabU8.ev_zip_lo);
    const __m512i zip_hi   = _mm512_load_si512(kAvx512TabU8.ev_zip_hi);
    const __m512i inc16    = _mm512_load_si512(kAvx512TabU8.id_inc16);
    const __m512i v_u16m   = _mm512_set1_epi32(0xFFFF);
    const __m512i v_rad1   = _mm512_set1_epi32(radius + 1);
    const __m512i v_63     = _mm512_set1_epi32(63);
    const __m512i v_255    = _mm512_set1_epi32(255);
    const __m512i v_tick   = _mm512_set1_epi32(t & 1023);
    const __m512i v_zero   = _mm512_setzero_si512();
    const __m256i v_col16  = _mm256_set1_epi16(static_cast<short>(col8));
    const __m256i v_127_16 = _mm256_set1_epi16(127);

    while (groups != 0u && n < cap) {
      const int w = ctz64_u8(groups);
      groups &= (groups - 1u);
      U64 fm = b.fork_mask[w];
      if (n + 64 <= cap) {
        const int base_j = w << 6;
        const int half_j = base_j & 1023;
        while (fm != 0ULL) {
          const int c          = ctz64_u8(fm) >> 4;
          const unsigned m16_u = static_cast<unsigned>((fm >> (16 * c)) & 0xFFFFu);
          fm &= ~(0xFFFFULL << (16 * c));
          const __mmask16 m16  = static_cast<__mmask16>(m16_u);
          const int cnt = static_cast<int>(kAvx512TabU8.popcnt8[m16_u & 0xFFu] +
                                           kAvx512TabU8.popcnt8[m16_u >> 8u]);
          const int off   = base_j + 16 * c;
          const int p_off = 2 * (half_j + 16 * c);

          __m512i nrm_id = v_zero;
          __m512i alt_id = v_zero;
          if (has_ids) {
            nrm_id = _mm512_cvtepu16_epi32(_mm256_load_si256(reinterpret_cast<const __m256i *>(id_cur + off)));
            const __m512i pair_id = _mm512_load_si512(id_prev + p_off);
            alt_id = _mm512_xor_si512(
                _mm512_xor_si512(_mm512_and_si512(pair_id, v_u16m), _mm512_srli_epi32(pair_id, 16)),
                nrm_id);
          }

          const __m256i ps   = _mm256_load_si256(reinterpret_cast<const __m256i *>(syn_prev + p_off));
          const __m256i df16 = _mm256_and_si256(
              _mm256_xor_si256(_mm256_xor_si256(ps, _mm256_srli_epi16(ps, 8)), v_col16),
              v_127_16);
          const __m512i vdf  = _mm512_cvtepu16_epi32(df16);

          const __m512i vlo = _mm512_cvtepu8_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(room + off)));
          const __m512i vhi = _mm512_cvtepu8_epi32(_mm_load_si128(reinterpret_cast<const __m128i *>(dst + off)));
          const __m512i vdl = _mm512_and_si512(_mm512_sub_epi32(vhi, vlo), v_255);
          const __m512i vsc = _mm512_min_epi32(v_63, _mm512_srli_epi32(_mm512_max_epi32(v_zero, _mm512_sub_epi32(v_rad1, vlo)), 1));

          const __m512i dw_lo = _mm512_or_si512(nrm_id, _mm512_slli_epi32(alt_id, 16));
          const __m512i dw_hi = _mm512_or_si512(
              _mm512_or_si512(v_tick, _mm512_slli_epi32(vsc, 10)),
              _mm512_or_si512(_mm512_slli_epi32(vdl, 16), _mm512_slli_epi32(vdf, 24)));

          const __m512i c_lo = _mm512_maskz_compress_epi32(m16, dw_lo);
          const __m512i c_hi = _mm512_maskz_compress_epi32(m16, dw_hi);
          _mm512_storeu_si512(ev_arr + n + 1, _mm512_permutex2var_epi32(c_lo, zip_lo, c_hi));
          if (cnt > 8) {
            _mm512_storeu_si512(ev_arr + n + 9, _mm512_permutex2var_epi32(c_lo, zip_hi, c_hi));
          }

          const __m512i vids = _mm512_add_epi32(_mm512_set1_epi32(n), inc16);
          const __m512i pupd = _mm512_mask_expand_epi32(nrm_id, m16, vids);
          _mm256_store_si256(reinterpret_cast<__m256i *>(id_cur + off), _mm512_cvtepi32_epi16(pupd));
          n += cnt;
        }
        continue;
      }
      while (fm != 0ULL && n < cap) {
        const int bit_i = ctz64_u8(fm);
        fm &= (fm - 1ULL);
        const int pos   = (w << 6) + bit_i;
        const int p_off = 2 * (pos & 1023);
        const U16 nrm   = has_ids ? id_cur[pos] : U16{0};
        const U16 alt   = has_ids ? static_cast<U16>(id_prev[p_off] ^ id_prev[p_off + 1] ^ nrm) : U16{0};
        const int lo_v  = static_cast<int>(room[pos]);
        const int hi_v  = static_cast<int>(dst[pos]);
        const int dif7  = static_cast<int>(syn_prev[p_off] ^ syn_prev[p_off + 1] ^ col8) & 127;
        const int sc6   = mn_i(63, mx_i(0, (radius + 1 - lo_v) >> 1));
        ev_arr[++n]     = Event64::make(nrm, alt, t, sc6, hi_v - lo_v, dif7);
        id_cur[pos]     = static_cast<U16>(n);
      }
    }
#else
    for (int w = 0; w < 32 && n < cap; ++w) {
      U64 fm = b.fork_mask[w];
      while (fm != 0ULL && n < cap) {
        const int bit_i = ctz64_u8(fm);
        fm &= (fm - 1ULL);
        const int pos   = (w << 6) + bit_i;
        const int p_off = 2 * (pos & 1023);
        const U16 nrm   = has_ids ? id_cur[pos] : U16{0};
        const U16 alt   = has_ids ? static_cast<U16>(id_prev[p_off] ^ id_prev[p_off + 1] ^ nrm) : U16{0};
        const int lo_v  = static_cast<int>(room[pos]);
        const int hi_v  = static_cast<int>(dst[pos]);
        const int dif7  = static_cast<int>(syn_prev[p_off] ^ syn_prev[p_off + 1] ^ col8) & 127;
        const int sc6   = mn_i(63, mx_i(0, (radius + 1 - lo_v) >> 1));
        ev_arr[++n]     = Event64::make(nrm, alt, t, sc6, hi_v - lo_v, dif7);
        id_cur[pos]     = static_cast<U16>(n);
      }
    }
#endif
    gc.g.n = n;
  }

  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) void fold_events_1024(
      BuildScratch1024 &b, U16 * __restrict__ id_or_path_cur,
      int cap, int radius, int keep16, int &base_cut) noexcept {
    const int n_ev = gc.g.n;
    Event64 * __restrict__ ev_arr = gc.g.e;
    zero_bytes_u8(b.fold_hist4, sizeof(b.fold_hist4));
    U16 *h0 = b.fold_hist4[0];
    U16 *h1 = b.fold_hist4[1];
    U16 *h2 = b.fold_hist4[2];
    U16 *h3 = b.fold_hist4[3];
    int idx = 1;
    for (; idx + 3 <= n_ev; idx += 4) {
      ++h0[ev_arr[idx    ].score()];
      ++h1[ev_arr[idx + 1].score()];
      ++h2[ev_arr[idx + 2].score()];
      ++h3[ev_arr[idx + 3].score()];
    }
    for (; idx <= n_ev; ++idx) {
      ++h0[ev_arr[idx].score()];
    }
    for (int k = 0; k < 64; ++k) {
      b.fold_hist[k] = static_cast<int>(h0[k]) + static_cast<int>(h1[k]) +
                       static_cast<int>(h2[k]) + static_cast<int>(h3[k]);
    }
    int left = (cap * keep16) >> 4;
    int threshold = 0;
    while (threshold < 64 && b.fold_hist[threshold] <= left) left -= b.fold_hist[threshold++];
    int tie_keep = (threshold < 64) ? left : 0;
    U16 * __restrict__ remap = b.remap_buf;
    int write = 0;
    remap[0] = 0;
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
    for (int i = 1; i <= n_ev; ++i) {
      U64 raw = 0ULL;
      __builtin_memcpy(&raw, &ev_arr[i], 8u);
      const U16 nw_id = remap[raw & 0xFFFFULL];
      const U16 nl_id = remap[(raw >> 16u) & 0xFFFFULL];
      const int sc    = static_cast<int>((raw >> 42u) & 63ULL);
      const int is_lt = static_cast<int>(sc < threshold);
      const int is_eq = static_cast<int>((sc == threshold) & (tie_keep > 0));
      tie_keep -= is_eq;
      const int keep  = is_lt | is_eq;
      const U64 rnew  = (raw & 0xFFFFFFFF00000000ULL) |
                        static_cast<U64>(nw_id) |
                        (static_cast<U64>(nl_id) << 16u);
      __builtin_memcpy(&ev_arr[write + 1], &rnew, 8u);
      write += keep;
      remap[i] = keep ? static_cast<U16>(write) : nw_id;
    }
#else
    for (int i = 1; i <= n_ev; ++i) {
      Event64 ev = ev_arr[i];
      const U16 nw_id = remap[ev.win_id()];
      const U16 nl_id = remap[ev.lose_id()];
      ev.retarget(nw_id, nl_id);
      const int sc    = ev.score();
      const int is_lt = static_cast<int>(sc < threshold);
      const int is_eq = static_cast<int>((sc == threshold) & (tie_keep > 0));
      tie_keep -= is_eq;
      const int keep  = is_lt | is_eq;
      ev_arr[write + 1] = ev;
      write += keep;
      remap[i] = keep ? static_cast<U16>(write) : nw_id;
    }
#endif

#if BOBCAT_FEC_TU_ISA == 3
    const int *remap_i32 = reinterpret_cast<const int *>(remap);
    if constexpr (UsePackedU16) {
      const __m512i v_idm = _mm512_set1_epi32(static_cast<int>(kIdMask));
      for (int j = 0; j < 2048; j += 16) {
        const __m512i vp   = _mm512_cvtepu16_epi32(_mm256_load_si256(reinterpret_cast<const __m256i *>(id_or_path_cur + j)));
        const __m512i vids = _mm512_and_si512(vp, v_idm);
        const __m512i vsyn = _mm512_andnot_si512(v_idm, vp);
        const __m512i vg   = _mm512_or_si512(vsyn, _mm512_and_si512(_mm512_i32gather_epi32(vids, remap_i32, 2), v_idm));
        _mm256_store_si256(reinterpret_cast<__m256i *>(id_or_path_cur + j), _mm512_cvtepi32_epi16(vg));
      }
    } else {
      const __m512i v_u16m = _mm512_set1_epi32(0xFFFF);
      for (int j = 0; j < 2048; j += 16) {
        const __m512i vids = _mm512_cvtepu16_epi32(_mm256_load_si256(reinterpret_cast<const __m256i *>(id_or_path_cur + j)));
        const __m512i vg   = _mm512_and_si512(_mm512_i32gather_epi32(vids, remap_i32, 2), v_u16m);
        _mm256_store_si256(reinterpret_cast<__m256i *>(id_or_path_cur + j), _mm512_cvtepi32_epi16(vg));
      }
    }
#else
    if constexpr (UsePackedU16) {
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < 2048; ++j) {
        const U16 p = id_or_path_cur[j];
        id_or_path_cur[j] = static_cast<U16>((p & ~kIdMask) | remap[p & kIdMask]);
      }
    } else {
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < 2048; ++j) {
        id_or_path_cur[j] = remap[id_or_path_cur[j]];
      }
    }
#endif
    gc.g.n = write;
    if (threshold < 64) {
      const int ncut = (tie_keep == 0 && threshold > 0) ? (radius + 2 - 2 * threshold)
                                                        : (radius - 2 * threshold);
      if (ncut > base_cut) base_cut = ncut;
    }
  }

  template <class Ops, bool HasGap>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN inline void run_bwd_tick_1024(
      BuildScratch1024 &b, int t, const I8 * __restrict__ grow,
      int cap, int radius, int keep16, int init_c, int log_cap, U32 inv_cap_q20,
      int fold_tr, int ratio, int slack, int adaptive_cut,
      int &cut, int &base_cut, int &folds, bool &has_ids,
      int &segment, int &available, int &previous) noexcept {
    static constexpr int kQMask = 31;
    static constexpr int kQStep = 32;
    U64 *dec_dst  = (t < kK) ? decision_row(t) : b.dec_tmp;
    const U8 col8 = static_cast<U8>(kFixed1024.at[t].col & 127u);
    U64 any_fork  = 0ULL;
    if constexpr (UsePackedU16) {
      any_fork = halfgap_fused_u16_step<Ops, HasGap>(b, t, cut, col8, grow, dec_dst);
    } else {
      any_fork = halfgap_fused_split_step<Ops, HasGap>(b, t, cut, col8, has_ids, grow, dec_dst);
    }
    if (__builtin_expect(any_fork != 0ULL && gc.g.n < cap, 0)) {
      if constexpr (UsePackedU16) {
        record_forks_u16(b, t, radius, cap, col8);
      } else {
        record_forks_split(b, t, radius, cap, col8, has_ids);
      }
      has_ids = (gc.g.n > 0);
      if (gc.g.n >= fold_tr && folds < 64 && t > 0) {
        if constexpr (UsePackedU16) {
          fold_events_1024(b, b.paths[t & 1], cap, radius, keep16, base_cut);
        } else {
          fold_events_1024(b, b.path_id[t & 1], cap, radius, keep16, base_cut);
        }
        segment   = t;
        available = cap - gc.g.n;
        previous  = gc.g.n;
        zero_bytes_u8(b.seg_hist, sizeof(b.seg_hist));
        ++folds;
      }
      if (adaptive_cut > 0) {
        const int rem      = mx_i(1, cap - gc.g.n);
        const int log_rem  = floor_log2_u14(rem);
        const int fill_cut = init_c + static_cast<int>((static_cast<U64>(static_cast<U32>(adaptive_cut) * static_cast<U32>(gc.g.n) * 4u) * inv_cap_q20) >> 20u);
        const int log_cut  = init_c + adaptive_cut * mx_i(0, log_cap - log_rem);
        cut = mn_i(254, mx_i(base_cut, mx_i(fill_cut, log_cut)));
      } else {
        cut = mn_i(254, base_cut);
      }
    }
    if ((t & kQMask) == 0 && t > kQStep && t + kQStep <= segment) {
      for (int i = previous + 1; i <= gc.g.n; ++i) ++b.seg_hist[gc.g.e[i].score()];
      previous = gc.g.n;
      int lvl  = 0;
      int left = (available * (segment - t + slack) * ratio) / (segment * 16);
      while (lvl < 63 && b.seg_hist[lvl] <= left) left -= b.seg_hist[lvl++];
      const int proposed = radius - 2 * lvl - 1;
      cut      = mx_i(cut, proposed);
      base_cut = mx_i(base_cut, proposed);
    }
  }

  template <class Ops, class GuardT>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) bool build_halfgap_1024(
      const I8 * __restrict__ rx, U8HalfGapPolicy pol, GuardT &guard) noexcept {
    auto &b = activate_at<BuildScratch1024>(arena);
    U8 *ml_pred_base = gap_bank_base() + static_cast<size_t>(kLen - kBTop) * 1024u;
    auto ml_pred_row = [&](int idx) noexcept -> U64 * {
      return reinterpret_cast<U64 *>(ml_pred_base + static_cast<size_t>(idx) * 256u);
    };
    auto cheap_row = [&](int idx) noexcept -> U64 * {
      return reinterpret_cast<U64 *>(gc.cheap_buf + static_cast<size_t>(idx) * 256u);
    };

    for (int t = 0; t < kLen; ++t) {
      build_obs4_1024_at(rx, t, pol.scale, b.obs_w0[t], b.obs_tot[t]);
    }

    const int limit = pol.scale * 4;
    init_alpha(b.ping[0], kStates);
    Level level{};
    {
      for (int t = 0; t < 11; ++t) {
        fill_step_metric_from_w0(b.sm_tmp, b.obs_w0[t], b.obs_tot[t]);
        level = forward_gap_step<Ops, true, true>(
            kStates, kFixed1024.pattern, b.sm_tmp, b.ping[t & 1], b.ping[(t + 1) & 1], level, nullptr);
      }
      if constexpr (kNMlPred > 0) {
        copy_bytes_u8(b.win_anchor, b.ping[11 & 1], kStates);
        b.win_level = level;
        for (int t = 11; t < kBTop; ++t) {
          level = forward_pred_1024<Ops>(
              b.obs_w0[t], b.obs_tot[t], b.ping[t & 1], b.ping[(t + 1) & 1],
              level, ml_pred_row(t - 11), cheap_row(t - 11), limit);
        }
      }
      int par   = kBTop & 1;
      int t_gap = kBTop;
      for (; t_gap + 1 < kLen; t_gap += 2) {
        level = forward_gap_2step_1024<Ops>(
            b.obs_w0[t_gap], b.obs_tot[t_gap],
            b.obs_w0[t_gap + 1], b.obs_tot[t_gap + 1],
            b.ping[par], b.ping[par ^ 1], level,
            gap_row(t_gap - kBTop), gap_row(t_gap + 1 - kBTop));
        par ^= 1;
      }
      if (t_gap < kLen) {
        level = forward_gap_1024<Ops>(
            b.obs_w0[t_gap], b.obs_tot[t_gap],
            b.ping[par], b.ping[par ^ 1], level, gap_row(t_gap - kBTop));
        par ^= 1;
      }
    }

    int *cheap       = b.cheap_ticks;
    int alternatives = 0;
    int n_cand_8703  = 0;
    unsigned ml_syn  = 0u;
    zero_bytes_u8(u_ml, 64);
    {
      const U8 *obs_bytes = reinterpret_cast<const U8 *>(b.obs_w0);
      // For MaxCap == 8703, b.remap_buf[8704] is idle during the forward traceback;
      // use b.remap_buf[0..71] to retain the 36 cheapest merge ticks across the whole block.
      U16 *cand_cost = b.remap_buf;
      U16 *cand_tick = b.remap_buf + 40;
      auto push_cand_8703 = [&](int tick_i, int cost_i) noexcept {
        if constexpr (MaxCap == 8703) {
          const U16 c_u16 = static_cast<U16>(cost_i);
          int pos = n_cand_8703;
          if (pos < 36) {
            ++n_cand_8703;
          } else if (c_u16 >= cand_cost[35]) {
            return;
          } else {
            pos = 35;
          }
          while (pos > 0 && c_u16 < cand_cost[pos - 1]) {
            cand_cost[pos] = cand_cost[pos - 1];
            cand_tick[pos] = cand_tick[pos - 1];
            --pos;
          }
          cand_cost[pos] = c_u16;
          cand_tick[pos] = static_cast<U16>(tick_i);
        }
      };

      int st = 0;
      unsigned syn = 0u;
      for (int t = kLen - 1; t >= 0; --t) {
        st_base[t + 1] = static_cast<U16>(st);
        const int bit  = st & 1;
        syn ^= static_cast<unsigned>(kFixed1024.at[t].col) & (0u - static_cast<unsigned>(bit));
        if (t < kK) u_ml[t >> 6] |= static_cast<U64>(bit) << (t & 63);
        int hi = 0;
        if (t >= kBTop) {
          const int j        = st >> 1;
          const unsigned pat = static_cast<unsigned>(kFixed1024.pattern[j]) ^ (static_cast<unsigned>(bit) * 3u);
          const int q        = static_cast<int>(obs_bytes[(t << 2) + pat]);
          const int delta    = static_cast<int>(gap_row(t - kBTop)[j]) + static_cast<int>(b.obs_tot[t]) - 2 * q;
          hi = static_cast<int>(delta < 0);
          const int ad = abs_i(delta);
          if (ad <= limit) {
            if (alternatives < 12) cheap[alternatives] = t;
            ++alternatives;
            push_cand_8703(t, ad);
          }
        } else if (t >= 11) {
          if (test_bit(cheap_row(t - 11) + bit * 16, st >> 1)) {
            if (alternatives < 12) cheap[alternatives] = t;
            ++alternatives;
            push_cand_8703(t, limit - 4);
          }
          hi = static_cast<int>(test_bit(ml_pred_row(t - 11) + bit * 16, st >> 1));
        }
        st = (st >> 1) | (hi << 10);
      }
      st_base[0] = 0;
      ml_syn = syn;
      if (st == 0 && syn == 0u) {
        if (!seen.contains(u_ml)) {
          seen.insert(u_ml);
          if (guard.submit_candidate(u_ml, kK)) return true;
        }
        if (guard.stop_stage()) return true;
      } else if (alternatives > 0) {
        auto apply_bubble_xor = [&](int t0_b, int t_stop_b) noexcept {
          int cur_st = static_cast<int>(st_base[t0_b]) ^ 1024;
          for (int tr = t0_b - 1; tr >= t_stop_b && cur_st != static_cast<int>(st_base[tr + 1]); --tr) {
            const int bit  = cur_st & 1;
            const int flip = (cur_st ^ static_cast<int>(st_base[tr + 1])) & 1;
            if (tr < kK) u_cand[tr >> 6] ^= static_cast<U64>(flip) << (tr & 63);
            int hi = 0;
            if (tr >= kBTop) {
              const unsigned pat = static_cast<unsigned>(kFixed1024.pattern[cur_st >> 1]) ^ (static_cast<unsigned>(bit) * 3u);
              const int q        = static_cast<int>(obs_bytes[(tr << 2) + pat]);
              hi = static_cast<int>(static_cast<int>(gap_row(tr - kBTop)[cur_st >> 1]) + static_cast<int>(b.obs_tot[tr]) < 2 * q);
            } else if (tr >= 11) {
              hi = static_cast<int>(test_bit(ml_pred_row(tr - 11) + bit * 16, cur_st >> 1));
            }
            cur_st = (cur_st >> 1) | (hi << 10);
          }
        };

        if constexpr (MaxCap == 8703) {
          U16 *bub_t0    = b.remap_buf + 80;
          U16 *bub_tmerg = b.remap_buf + 120;
          U16 *bub_dsyn  = b.remap_buf + 160;
          int n_bub      = 0;
          int tried_1b   = 0;
          const int max_1b = (guard.remaining_calls() > 8) ? 2 : 1;
          for (int j = 0; j < n_cand_8703; ++j) {
            const int t0   = static_cast<int>(cand_tick[j]);
            int cur_st     = static_cast<int>(st_base[t0]) ^ 1024;
            unsigned dsyn  = 0u;
            int t          = t0 - 1;
            for (; t >= 0 && cur_st != static_cast<int>(st_base[t + 1]); --t) {
              const int bit  = cur_st & 1;
              const int flip = (cur_st ^ static_cast<int>(st_base[t + 1])) & 1;
              dsyn ^= static_cast<unsigned>(kFixed1024.at[t].col) & (0u - static_cast<unsigned>(flip));
              int hi = 0;
              if (t >= kBTop) {
                const unsigned pat = static_cast<unsigned>(kFixed1024.pattern[cur_st >> 1]) ^ (static_cast<unsigned>(bit) * 3u);
                const int q        = static_cast<int>(obs_bytes[(t << 2) + pat]);
                hi = static_cast<int>(static_cast<int>(gap_row(t - kBTop)[cur_st >> 1]) + static_cast<int>(b.obs_tot[t]) < 2 * q);
              } else if (t >= 11) {
                hi = static_cast<int>(test_bit(ml_pred_row(t - 11) + bit * 16, cur_st >> 1));
              }
              cur_st = (cur_st >> 1) | (hi << 10);
            }
            if (cur_st != static_cast<int>(st_base[t + 1])) continue;
            if (dsyn == ml_syn && tried_1b < max_1b) {
              copy_u64_n_novec(u_cand, u_ml, 8);
              apply_bubble_xor(t0, 0);
              if (!seen.contains(u_cand)) {
                seen.insert(u_cand);
                ++tried_1b;
                if (guard.submit_candidate(u_cand, kK) || guard.stop_stage()) return true;
              }
            } else if (dsyn != 0u && n_bub < 36) {
              bub_t0[n_bub]    = static_cast<U16>(t0);
              bub_tmerg[n_bub] = static_cast<U16>(t + 1);
              bub_dsyn[n_bub]  = static_cast<U16>(dsyn);
              ++n_bub;
            }
          }
          if (guard.remaining_calls() > 8 && n_bub >= 2) {
            int tried_2b = 0;
            for (int c = 1; c < n_bub && tried_2b < 2; ++c) {
              const unsigned target_s = ml_syn ^ static_cast<unsigned>(bub_dsyn[c]);
              const int t0_c = static_cast<int>(bub_t0[c]);
              const int tm_c = static_cast<int>(bub_tmerg[c]);
              for (int a = 0; a < c && tried_2b < 2; ++a) {
                if (static_cast<unsigned>(bub_dsyn[a]) != target_s) continue;
                const int t0_a = static_cast<int>(bub_t0[a]);
                const int tm_a = static_cast<int>(bub_tmerg[a]);
                if (!(tm_a > t0_c || tm_c > t0_a)) continue;
                copy_u64_n_novec(u_cand, u_ml, 8);
                apply_bubble_xor(t0_a, 0);
                apply_bubble_xor(t0_c, 0);
                if (!seen.contains(u_cand)) {
                  seen.insert(u_cand);
                  ++tried_2b;
                  if (guard.submit_candidate(u_cand, kK) || guard.stop_stage()) return true;
                }
              }
            }
          }
        } else {
          static constexpr int kMaxTry  = (MaxCap == 511) ? 8  : 12;
          static constexpr int kMaxSpan = (MaxCap == 511) ? 72 : 112;
          const int n_try = mn_i(kMaxTry, alternatives);
          for (int j = 0; j < n_try; ++j) {
            const int t0     = cheap[j];
            const int t_stop = mx_i(0, t0 - kMaxSpan);
            int cur_st       = static_cast<int>(st_base[t0]) ^ 1024;
            unsigned s2      = ml_syn;
            int t            = t0 - 1;
            for (; t >= t_stop && cur_st != static_cast<int>(st_base[t + 1]); --t) {
              const int bit  = cur_st & 1;
              const int flip = (cur_st ^ static_cast<int>(st_base[t + 1])) & 1;
              s2 ^= static_cast<unsigned>(kFixed1024.at[t].col) & (0u - static_cast<unsigned>(flip));
              int hi = 0;
              if (t >= kBTop) {
                const unsigned pat = static_cast<unsigned>(kFixed1024.pattern[cur_st >> 1]) ^ (static_cast<unsigned>(bit) * 3u);
                const int q        = static_cast<int>(obs_bytes[(t << 2) + pat]);
                hi = static_cast<int>(static_cast<int>(gap_row(t - kBTop)[cur_st >> 1]) + static_cast<int>(b.obs_tot[t]) < 2 * q);
              } else if (t >= 11) {
                hi = static_cast<int>(test_bit(ml_pred_row(t - 11) + bit * 16, cur_st >> 1));
              }
              cur_st = (cur_st >> 1) | (hi << 10);
            }
            if (cur_st == static_cast<int>(st_base[t + 1]) && s2 == 0u) {
              copy_u64_n_novec(u_cand, u_ml, 8);
              apply_bubble_xor(t0, t_stop);
              if (!seen.contains(u_cand)) {
                seen.insert(u_cand);
                if (guard.submit_candidate(u_cand, kK) || guard.stop_stage()) return true;
                break;
              }
            }
          }
        }
      }
    }

    const int cap    = mn_i(MaxCap, pol.max_nodes);
    const int radius = mn_i(125, pol.radius);
    const int keep16 = (pol.keep16 > 0) ? static_cast<int>(pol.keep16) : 9;
    const int acut   = static_cast<int>(pol.adaptive_cut);
    const int init_c = (acut < 0)   ? mn_i(radius, -acut)
                     : (acut >= 12) ? mx_i(1, radius - 86)
                     : (acut >=  8) ? mx_i(1, radius - 104)
                                    : 1;
    int first_cut = init_c;
    if constexpr (MaxCap == 511) {
      if (alternatives >= 14)     first_cut = 26;
      else if (alternatives >= 7) first_cut = 14;
    } else if constexpr (MaxCap == 1023) {
      if (alternatives >= 15)     first_cut = 22;
      else if (alternatives >= 8) first_cut = 12;
    } else {
      if (pol.max_steps < 13000 && alternatives >= 12) first_cut = 20;
    }
    const int log_cap     = floor_log2_u14(mx_i(1, cap));
    const U32 inv_cap_q20 = (1u << 20u) / static_cast<U32>(mx_i(1, cap)) + 1u;

    zero_bytes_u8(b.ping[kLen & 1], kStates);
    b.ping[kLen & 1][0] = static_cast<U8>(radius + 1);
    if constexpr (UsePackedU16) {
      zero_bytes_u8(b.paths[kLen & 1], sizeof(b.paths[0]));
      if constexpr (HasHi1Plane) {
        zero_bytes_u8(b.hi6[kLen & 1], sizeof(b.hi6[0]));
      }
    } else {
      zero_bytes_u8(b.path_syn[kLen & 1], kStates);
    }
    gc.g.n = 0;

    int  base_cut  = first_cut;
    int  cut       = first_cut;
    int  folds     = 0;
    bool has_ids   = false;
    const int fold_tr = mx_i(1, (cap * 15) >> 4);
    const int ratio   = (cap > 2000) ? 14 : 12;
    const int slack   = (cap > 2000) ? 12 : 16;
    zero_bytes_u8(b.seg_hist, sizeof(b.seg_hist));
    int segment    = kLen;
    int available  = cap;
    int previous   = 0;

    for (int t = kLen - 1; t >= kBTop; --t) {
      run_bwd_tick_1024<Ops, true>(
          b, t, gap_row(t - kBTop), cap, radius, keep16, init_c, log_cap, inv_cap_q20,
          fold_tr, ratio, slack, acut, cut, base_cut, folds, has_ids, segment, available, previous);
    }
    if constexpr (kNMlPred > 0) {
      U8 *a_src = b.win_anchor;
      U8 *a_dst = b.room;
      Level lv  = b.win_level;
      int t_rep = 11;
      for (; t_rep + 1 < kBTop; t_rep += 2) {
        lv = forward_gap_2step_1024<Ops>(
            b.obs_w0[t_rep], b.obs_tot[t_rep],
            b.obs_w0[t_rep + 1], b.obs_tot[t_rep + 1],
            a_src, a_dst, lv, gap_row(t_rep - 11), gap_row(t_rep + 1 - 11));
        U8 *tmp = a_src; a_src = a_dst; a_dst = tmp;
      }
      if (t_rep < kBTop) {
        lv = forward_gap_1024<Ops>(
            b.obs_w0[t_rep], b.obs_tot[t_rep], a_src, a_dst, lv, gap_row(t_rep - 11));
        U8 *tmp = a_src; a_src = a_dst; a_dst = tmp;
      }
      for (int t = kBTop - 1; t >= 11; --t) {
        run_bwd_tick_1024<Ops, true>(
            b, t, gap_row(t - 11), cap, radius, keep16, init_c, log_cap, inv_cap_q20,
            fold_tr, ratio, slack, acut, cut, base_cut, folds, has_ids, segment, available, previous);
      }
      for (int t = 10; t >= 0; --t) {
        run_bwd_tick_1024<Ops, false>(
            b, t, nullptr, cap, radius, keep16, init_c, log_cap, inv_cap_q20,
            fold_tr, ratio, slack, acut, cut, base_cut, folds, has_ids, segment, available, previous);
      }
    } else {
      for (int t = 10; t >= 0; --t) {
        run_bwd_tick_1024<Ops, false>(
            b, t, nullptr, cap, radius, keep16, init_c, log_cap, inv_cap_q20,
            fold_tr, ratio, slack, acut, cut, base_cut, folds, has_ids, segment, available, previous);
      }
    }

    if constexpr (UsePackedU16) {
      const U16 p0  = b.paths[0][0];
      gc.g.root     = static_cast<int>(p0 & kIdMask);
      unsigned syn7 = static_cast<unsigned>((p0 >> kSynSh) & kSynLoM);
      if constexpr (HasHi1Plane) {
        syn7 |= (static_cast<unsigned>(b.hi6[0][0] & 1ULL) << 6u);
      }
      gc.g.syndrome = static_cast<int>(syn7);
    } else {
      gc.g.root     = has_ids ? static_cast<int>(b.path_id[0][0]) : 0;
      gc.g.syndrome = static_cast<int>(b.path_syn[0][0] & 127u);
    }
    base_ready = false;
    return false;
  }

  BOBCAT_FEC_SCALAR_FN void ensure_base_ready_1024() noexcept {
    if (base_ready) return;
    const U64 *dec0 = decision_row(0);
    U8 *ub_bytes    = reinterpret_cast<U8 *>(u_base);
    unsigned st     = 0u;
    st_base[0]      = 0u;
    for (int blk = 0; blk < 64; ++blk) {
      const int base_i = blk << 3;
      if (base_i + 16 < kK) {
        __builtin_prefetch(reinterpret_cast<const U8 *>(dec0 + ((base_i + 9) << 5)) + ((st & 3u) << 6), 0, 3);
      }
#if defined(__clang__)
      #pragma clang loop unroll(full)
#endif
      for (int j = 0; j < 8; ++j) {
        const int i      = base_i + j;
        const unsigned d = static_cast<unsigned>(test_bit(dec0 + (i << 5), static_cast<int>(st)));
        st = ((st << 1u) | d) & 2047u;
        st_base[i + 1] = static_cast<U16>(st);
      }
      ub_bytes[blk] = kFixed1024.bitrev8[st & 255u];
    }
    base_ready = true;
  }

  template <class SearchT, class GuardT>
  BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void walk_1024_t(SearchT &srch, U8HalfGapPolicy pol, GuardT &guard) noexcept {
    if (guard.stop_stage()) return;
    const int radius   = mn_i(125, pol.radius);
    const int max_cand = (pol.max_cands > 0) ? static_cast<int>(pol.max_cands) : 64;
    const U64 *first   = decision_row(0);
    int emitted = 0;
    srch.walk(gc.g, radius, pol.band, pol.max_steps, [&](const U16 *path, int depth) -> bool {
      if (!base_ready) ensure_base_ready_1024();
      copy_u64_n_novec(u_cand, u_base, 8);
      if (depth > 0 && path[0] < kK) {
        int i = static_cast<int>(path[0]);
        int toggle = 0;
        unsigned state = st_base[i];
        U8 *bytes = reinterpret_cast<U8 *>(u_cand);
        do {
          const int next = (toggle < depth) ? static_cast<int>(path[toggle]) : kK;
          if ((i & 7) == 0 && i + 8 <= next) {
            if (i + 16 < kK) {
              __builtin_prefetch(reinterpret_cast<const U8 *>(first + ((i + 9) << 5)) + ((state & 3u) << 6), 0, 3);
            }
#if defined(__clang__)
            #pragma clang loop unroll(full)
#endif
            for (int j = 0; j < 8; ++j) {
              const unsigned bit = static_cast<unsigned>(test_bit(first + ((i + j) << 5), static_cast<int>(state)));
              state = ((state << 1u) | bit) & 2047u;
            }
            bytes[i >> 3] = kFixed1024.bitrev8[state & 255u];
            i += 8;
          } else {
            const int is_tog   = static_cast<int>(i == next);
            const unsigned dif = static_cast<unsigned>(test_bit(first + (i << 5), static_cast<int>(state))) ^ static_cast<unsigned>(is_tog);
            toggle += is_tog;
            state = ((state << 1u) | dif) & 2047u;
            const unsigned flip = dif ^ (static_cast<unsigned>(st_base[i + 1]) & 1u);
            bytes[i >> 3] ^= static_cast<U8>(flip << (i & 7));
            ++i;
          }
          if (state == st_base[i]) {
            if (toggle >= depth || path[toggle] >= kK) break;
            i = static_cast<int>(path[toggle]);
            state = st_base[i];
          }
        } while (i < kK);
      }
      if (seen.contains(u_cand)) {
        return guard.stop_stage();
      }
      seen.insert(u_cand);
      ++emitted;
      if (guard.submit_candidate(u_cand, kK)) return true;
      return guard.stop_stage() || (emitted >= max_cand);
    });
  }

  template <class GuardT>
  BOBCAT_FEC_SCALAR_FN void decode_fixed_1024(
      const I8 * __restrict__ rx, U8HalfGapPolicy pol, GuardT &guard, int sum_mag) noexcept {
    seen.reset();
    if (sum_mag >= 42 * 1024) {
      if (guard.remaining_calls() <= 1) {
        if (try_greedy_direct_u8(kFmt1024, kFixed1024.at, rx, nullptr, nullptr, u_cand, seen, guard, true)) {
          return;
        }
      } else {
        if (try_fixed_greedy_1024(rx, u_cand, seen, guard)) return;
      }
      if (guard.stop_stage()) return;
      if (sum_mag >= 72 * 1024 && guard.remaining_calls() >= 2) {
        auto &fs = activate_at<FanoScratch>(arena);
        if (try_fano_1963_fast(kFmt1024, kFixed1024.at, rx, nullptr, nullptr, pol.scale, fs, seen, guard)) {
          return;
        }
        if (guard.stop_stage()) return;
      }
    }

    if (build_halfgap_1024<WideOps>(rx, pol, guard)) return;
    if constexpr (MaxCap == 511) {
      auto &srch = activate_at<Search511_128>(arena);
      srch.prepare(gc.g);
      walk_1024_t(srch, pol, guard);
    } else if constexpr (MaxCap == 1023) {
      if (gc.g.n <= 511) {
        auto &srch = activate_at<Search511_128>(arena);
        srch.prepare(gc.g);
        walk_1024_t(srch, pol, guard);
      } else {
        auto &srch = activate_at<Search1023_128>(arena);
        srch.prepare(gc.g);
        walk_1024_t(srch, pol, guard);
      }
    } else {
      if (gc.g.n <= 1279) {
        auto &srch = activate_at<Search1279_128>(arena);
        srch.prepare(gc.g);
        walk_1024_t(srch, pol, guard);
      } else if (gc.g.n <= 4607) {
        auto &srch = activate_at<Search4607_64>(arena);
        srch.prepare(gc.g);
        walk_1024_t(srch, pol, guard);
      } else {
        auto &srch = activate_at<Search8703_32>(arena);
        srch.prepare(gc.g);
        walk_1024_t(srch, pol, guard);
      }
    }
  }
};

static_assert(sizeof(Fixed1024Workspace<511>) + 64 <= 524288,
              "Fixed1024Workspace<511> must fit inside 512 KiB caller scratch!");
static_assert(sizeof(Fixed1024Workspace<1023>) + 64 <= 524288,
              "Fixed1024Workspace<1023> must fit inside 512 KiB caller scratch!");
static_assert(sizeof(Fixed1024Workspace<8703>) + 64 <= 524288,
              "Fixed1024Workspace<8703> must fit inside 512 KiB caller scratch!");

// ============================================================================
// Every-3rd-Tick Reverse Viterbi + GF(2) Coset Radix-8 Dial (1969) /
// Soong-Huang (1991) Tree-Trellis Search + 128-Syndrome IDA* (`ULTRA_FAST` & `FAST`)
// 6-ISA Bit-Exact (`SCALAR == SSSE3 == AVX2 == AVX512 == NEON == WASM_SIMD128`).
// ============================================================================

struct alignas(64) Radix8CosetLut1024 {
  static constexpr int kG      = 173; // 3 * 173 == 519 == kRows
  static constexpr int kStates = 2048;

  alignas(64) U8 comp[3][64]{};
  alignas(16) U8 xor_shuf16[8][16]{};
  alignas(16) U8 xor_shuf8[8][16]{};
  U8             state_slot[kStates]{};
  U8             col_tri[kG][8]{};

  static constexpr unsigned code6_of(unsigned st, unsigned oct) noexcept {
    const unsigned b0 = (oct >> 2u) & 1u;
    const unsigned b1 = (oct >> 1u) & 1u;
    const unsigned b2 = oct & 1u;
    const unsigned p0 = static_cast<unsigned>(kFixed1024.pattern[st]) ^ (b0 * 3u);
    const unsigned s1 = ((st << 1u) | b0) & 2047u;
    const unsigned p1 = static_cast<unsigned>(kFixed1024.pattern[s1]) ^ (b1 * 3u);
    const unsigned s2 = ((s1 << 1u) | b1) & 2047u;
    const unsigned p2 = static_cast<unsigned>(kFixed1024.pattern[s2]) ^ (b2 * 3u);
    return p0 | (p1 << 2u) | (p2 << 4u);
  }

  consteval Radix8CosetLut1024() {
    for (int loc = 0; loc < 8; ++loc) {
      for (int b = 0; b < 16; ++b) {
        xor_shuf16[loc][b] = static_cast<U8>(b ^ (2 * loc));
        xor_shuf8[loc][b]  = (b < 8) ? static_cast<U8>(b ^ loc) : U8{0x80u};
      }
    }
    for (int g = 0; g < kG; ++g) {
      const U8 c0 = kFixed1024.at[3 * g].col;
      const U8 c1 = kFixed1024.at[3 * g + 1].col;
      const U8 c2 = kFixed1024.at[3 * g + 2].col;
      for (unsigned oct = 0u; oct < 8u; ++oct) {
        U8 s = 0u;
        if (oct & 4u) s ^= c0;
        if (oct & 2u) s ^= c1;
        if (oct & 1u) s ^= c2;
        col_tri[g][oct] = s;
      }
    }
    unsigned z0[8]{};
    for (unsigned oct = 0u; oct < 8u; ++oct) z0[oct] = code6_of(0u, oct);
    bool     seen64[64]{};
    U8       inv_slot[64]{};
    unsigned n_cosets = 0u;
    for (unsigned rep = 0u; rep < 64u; ++rep) {
      if (seen64[rep]) continue;
      for (unsigned oct = 0u; oct < 8u; ++oct) {
        const unsigned c6   = rep ^ z0[oct];
        const unsigned slot = 8u * n_cosets + oct;
        seen64[c6]          = true;
        inv_slot[c6]        = static_cast<U8>(slot);
        comp[0][slot]       = static_cast<U8>(c6 & 3u);
        comp[1][slot]       = static_cast<U8>((c6 >> 2u) & 3u);
        comp[2][slot]       = static_cast<U8>((c6 >> 4u) & 3u);
      }
      ++n_cosets;
    }
    for (unsigned st = 0u; st < static_cast<unsigned>(kStates); ++st) {
      const U8 sl = inv_slot[code6_of(st, 0u)];
      state_slot[st] = sl;
      for (unsigned oct = 0u; oct < 8u; ++oct) {
        const unsigned mapped_slot = (sl & 56u) | ((sl & 7u) ^ oct);
        const unsigned c6_mapped   = static_cast<unsigned>(comp[0][mapped_slot]) |
                                     (static_cast<unsigned>(comp[1][mapped_slot]) << 2u) |
                                     (static_cast<unsigned>(comp[2][mapped_slot]) << 4u);
        if (c6_mapped != code6_of(st, oct)) {
          __builtin_trap();
        }
      }
    }
  }
};
inline constexpr Radix8CosetLut1024 kR8Lut1024{};

struct DialPolicy1024 {
  U8  s1_max_d;
  U8  s1_vcap;
  U8  s2_max_d;
  U16 s2_det_cap;
  U16 s2_node_cap;
  U16 s2_ida_steps;
  U8  s2_band;
  U8  s2_rad;
  U8  max_cands;
};

inline constexpr DialPolicy1024 kDial1024Policies[2] = {
    {32u, 4u, 148u, 375u, 1940u, 1560u, 4u, 158u, 17u}, // ULTRA_FAST
    {38u, 4u, 152u, 720u, 3480u, 2600u, 5u, 164u, 55u}  // FAST
};

#if BOBCAT_FEC_TU_ISA == 0
#define BOBCAT_DIAL_SCALAR_NOVEC BOBCAT_FEC_NOVEC_LOOP
#else
#define BOBCAT_DIAL_SCALAR_NOVEC
#endif

struct alignas(64) Fixed1024DialWorkspace {
  static constexpr int kStates   = 2048;
  static constexpr int kHalf     = 1024;
  static constexpr int kK        = 512;
  static constexpr int kLen      = 530;
  static constexpr int kG        = 173;
  static constexpr int kMaxNodes = 4608;
  static constexpr int kHashSize = 8192;
  static constexpr int kMaxQueue = 7168;
  static constexpr int kMaxDets  = 1024;
  static constexpr int kMaxEv    = 1023;
  static constexpr int kMaxDialD = 160;

  using SeenCache1024 = Fixed1024Workspace<511>::SeenCache1024;
  using SearchS2_128  = GraphSearchT<kMaxEv, 128, 256, Event64>;

  struct DialNode {
    U16 next_id;
    U16 head;          // det_head during pop_until; ev_head during build_ev_dag
    U16 next_in_step;
    U16 st_oct;        // (state << 3u) | best_oct
    U8  step_g;
    U8  win_d;
    U8  suffix_syn;
    U8  pad_;
  };
  static_assert(sizeof(DialNode) == 12);

  struct QueueItem {
    U16 arc;           // (vid << 3u) | oct
    U16 next_q;
  };
  static_assert(sizeof(QueueItem) == 4);

  struct DetourRec {
    U16 next_det;
    U16 child_id;
    U8  oct;
    U8  gap;
  };
  static_assert(sizeof(DetourRec) == 6);

  struct DialMeta {
    U16 v_id;
    U16 child_id;
    U8  oct;
    U8  step_g;
  };
  static_assert(sizeof(DialMeta) == 6);

  struct alignas(64) DialScratch {
    struct HashArena {
      alignas(64) U32 hash_tab[kHashSize];
    } ha;
    DialNode        nodes[kMaxNodes];
    QueueItem       q_pool[kMaxQueue];
    DetourRec       dets[kMaxDets];
    EventGraphT<kMaxEv, Event64> ev_g;
    DialMeta        meta[kMaxEv + 1];
    U16             q_head[kMaxDialD + 2];
    U16             q_hist[kMaxDialD + 2];
    U16             step_head[kG + 3][4];
    U16             root_vid_at[kG + 3];
    U8              root_oct_at[kG + 5];
    alignas(16) U16 inc_buf[2][8];
    alignas(16) U16 sc_buf[2][8];
    alignas(64) U64 u_ml[8];
  };

  struct alignas(64) DialBody {
    union RegionA {
      alignas(64) U8 beta_row[kG][kStates];
      SearchS2_128   srch2;
      RegionA() noexcept {}
    } rA;

    alignas(64) U16 table64[kG][64];

    union StageScratch {
      struct PreDialScratch {
        alignas(64) U32 obs_u32[536];
        union TmpBuf {
          alignas(64) U16 tail_buf[2][kStates];
          alignas(64) U8  beta_tmp[2][kStates];
          TmpBuf() noexcept {}
        } tmp;
        PreDialScratch() noexcept {}
      } pre;
      DialScratch dial;
      StageScratch() noexcept {}
    } st;
  };

  union MainUnion {
    FanoScratch fano;
    DialBody    d;
    MainUnion() noexcept {}
  } u;
  SeenCache1024 seen;
  U64           u_cand[16];

  Fixed1024DialWorkspace() noexcept {}

  // Single-pass in-register deferred-normalization backward butterflies across all 6 ISAs:
  template <bool SubLow, bool FindMin>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FAST_U8_STEP_ATTR static U8 bwd_step_dial_fused_1024(
      const U8 * __restrict__ src, U8 * __restrict__ dst, U32 op4, U8 low_in = 0u) noexcept {
#if BOBCAT_FEC_TU_ISA == 3
    const __m512i v_map  = _mm512_set1_epi32(static_cast<int>(op4));
    const __m512i v_rmap = _mm512_set1_epi32(static_cast<int>(__builtin_bswap32(op4)));
    const __m512i v_vd   = _mm512_load_si512(kAvx512TabU8.deint16);
    const __m512i v_low  = _mm512_set1_epi8(static_cast<char>(low_in));
    __m512i best         = _mm512_set1_epi8(-1);
    const U8 * __restrict__ pat_tbl = kFixed1024.pattern;
    for (int j = 0; j < 1024; j += 64) {
      __m512i a = _mm512_load_si512(src + 2 * j);
      __m512i b = _mm512_load_si512(src + 2 * j + 64);
      if constexpr (SubLow) {
        a = _mm512_sub_epi8(a, v_low);
        b = _mm512_sub_epi8(b, v_low);
      }
      __m512i e0, e1;
      deinterleave_shuf_128B_avx512(a, b, v_vd, e0, e1);
      const __m512i pat = _mm512_load_si512(pat_tbl + j);
      const __m512i q   = _mm512_shuffle_epi8(v_map, pat);
      const __m512i r   = _mm512_shuffle_epi8(v_rmap, pat);
      const __m512i u0  = _mm512_min_epu8(_mm512_adds_epu8(e0, q), _mm512_adds_epu8(e1, r));
      const __m512i u1  = _mm512_min_epu8(_mm512_adds_epu8(e0, r), _mm512_adds_epu8(e1, q));
      _mm512_store_si512(dst + j,        u0);
      _mm512_store_si512(dst + 1024 + j, u1);
      if constexpr (FindMin) best = _mm512_min_epu8(best, _mm512_min_epu8(u0, u1));
    }
    if constexpr (FindMin) return WideOps::reduce(best);
    return 0u;
#elif BOBCAT_FEC_TU_ISA == 2
    const __m256i v_map  = _mm256_set1_epi32(static_cast<int>(op4));
    const __m256i v_rmap = _mm256_set1_epi32(static_cast<int>(__builtin_bswap32(op4)));
    const __m256i v_low  = _mm256_set1_epi8(static_cast<char>(low_in));
    __m256i best         = _mm256_set1_epi8(-1);
    for (int j = 0; j < 1024; j += 32) {
      __m256i a = WideOps::load(src + 2 * j);
      __m256i b = WideOps::load(src + 2 * j + 32);
      if constexpr (SubLow) {
        a = _mm256_sub_epi8(a, v_low);
        b = _mm256_sub_epi8(b, v_low);
      }
      __m256i e0, e1;
      WideOps::deinterleave(a, b, e0, e1);
      const __m256i pat = WideOps::load(kFixed1024.pattern + j);
      const __m256i q   = _mm256_shuffle_epi8(v_map, pat);
      const __m256i r   = _mm256_shuffle_epi8(v_rmap, pat);
      const __m256i u0  = _mm256_min_epu8(_mm256_adds_epu8(e0, q), _mm256_adds_epu8(e1, r));
      const __m256i u1  = _mm256_min_epu8(_mm256_adds_epu8(e0, r), _mm256_adds_epu8(e1, q));
      WideOps::store(dst + j,        u0);
      WideOps::store(dst + 1024 + j, u1);
      if constexpr (FindMin) best = _mm256_min_epu8(best, _mm256_min_epu8(u0, u1));
    }
    if constexpr (FindMin) return WideOps::reduce(best);
    return 0u;
#elif BOBCAT_FEC_TU_ISA == 1
    const __m128i v_map  = _mm_set1_epi32(static_cast<int>(op4));
    const __m128i v_rmap = _mm_set1_epi32(static_cast<int>(__builtin_bswap32(op4)));
    const __m128i v_low  = _mm_set1_epi8(static_cast<char>(low_in));
    __m128i best         = _mm_set1_epi8(-1);
    for (int j = 0; j < 1024; j += 16) {
      __m128i a = WideOps::load(src + 2 * j);
      __m128i b = WideOps::load(src + 2 * j + 16);
      if constexpr (SubLow) {
        a = _mm_sub_epi8(a, v_low);
        b = _mm_sub_epi8(b, v_low);
      }
      __m128i e0, e1;
      WideOps::deinterleave(a, b, e0, e1);
      const __m128i pat = WideOps::load(kFixed1024.pattern + j);
      const __m128i q   = _mm_shuffle_epi8(v_map, pat);
      const __m128i r   = _mm_shuffle_epi8(v_rmap, pat);
      const __m128i u0  = _mm_min_epu8(_mm_adds_epu8(e0, q), _mm_adds_epu8(e1, r));
      const __m128i u1  = _mm_min_epu8(_mm_adds_epu8(e0, r), _mm_adds_epu8(e1, q));
      WideOps::store(dst + j,        u0);
      WideOps::store(dst + 1024 + j, u1);
      if constexpr (FindMin) best = _mm_min_epu8(best, _mm_min_epu8(u0, u1));
    }
    if constexpr (FindMin) return WideOps::reduce(best);
    return 0u;
#elif (BOBCAT_FEC_TU_ISA == 4) || (BOBCAT_FEC_TU_ISA == 5)
    const U8 c0 = static_cast<U8>(op4 & 0xFFu);
    const U8 c1 = static_cast<U8>((op4 >> 8u) & 0xFFu);
    const U8 c2 = static_cast<U8>((op4 >> 16u) & 0xFFu);
    const U8 c3 = static_cast<U8>((op4 >> 24u) & 0xFFu);
    const v128u8::B v_map  = {c0,c1,c2,c3, c0,c1,c2,c3, c0,c1,c2,c3, c0,c1,c2,c3};
    const v128u8::B v_rmap = {c3,c2,c1,c0, c3,c2,c1,c0, c3,c2,c1,c0, c3,c2,c1,c0};
    const v128u8::B v_low  = v128u8::splat(low_in);
    v128u8::B best         = v128u8::splat(255u);
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < 1024; j += 16) {
      v128u8::B a = v128u8::rd<v128u8::B>(src + 2 * j);
      v128u8::B b = v128u8::rd<v128u8::B>(src + 2 * j + 16);
      if constexpr (SubLow) {
        a = a - v_low;
        b = b - v_low;
      }
      const v128u8::B e0  = v128u8::left(a, b);
      const v128u8::B e1  = v128u8::right(a, b);
      const v128u8::B pat = v128u8::rd<v128u8::B>(kFixed1024.pattern + j);
      const v128u8::B q   = v128u8::perm(v_map, pat);
      const v128u8::B r   = v128u8::perm(v_rmap, pat);
      const v128u8::B u0  = v128u8::vmin(v128u8::adds(e0, q), v128u8::adds(e1, r));
      const v128u8::B u1  = v128u8::vmin(v128u8::adds(e0, r), v128u8::adds(e1, q));
      v128u8::wr(dst + j,        u0);
      v128u8::wr(dst + 1024 + j, u1);
      if constexpr (FindMin) best = v128u8::vmin(best, v128u8::vmin(u0, u1));
    }
    if constexpr (FindMin) return v128u8::hmin(best);
    return 0u;
#else
    const U8 c4[4] = {
        static_cast<U8>(op4 & 0xFFu),
        static_cast<U8>((op4 >> 8u) & 0xFFu),
        static_cast<U8>((op4 >> 16u) & 0xFFu),
        static_cast<U8>((op4 >> 24u) & 0xFFu)
    };
    const int low_i = SubLow ? static_cast<int>(low_in) : 0;
    U8 best         = 255u;
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < 1024; ++j) {
      const int e0     = static_cast<int>(src[2 * j]) - low_i;
      const int e1     = static_cast<int>(src[2 * j + 1]) - low_i;
      const unsigned p = kFixed1024.pattern[j];
      const int q      = static_cast<int>(c4[p]);
      const int r      = static_cast<int>(c4[p ^ 3u]);
      const U8  u0     = static_cast<U8>(mn_i(mn_i(255, e0 + q), mn_i(255, e1 + r)));
      const U8  u1     = static_cast<U8>(mn_i(mn_i(255, e0 + r), mn_i(255, e1 + q)));
      dst[j]           = u0;
      dst[1024 + j]    = u1;
      if constexpr (FindMin) best = static_cast<U8>(mn_i(best, mn_i(u0, u1)));
    }
    if constexpr (FindMin) return best;
    return 0u;
#endif
  }

  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) static void run_reverse_and_tables_1024(
      DialBody &d, const I8 * __restrict__ rx) noexcept {
    auto &pre = activate(d.st.pre);
    {
      // Unquantized Q4 LLRs (`[-127, +127]`, `0` precision loss, `c0..c3 in [0, 254]`):
      BOBCAT_DIAL_SCALAR_NOVEC
      for (int t = 0; t < kLen; ++t) {
        const int x0 = static_cast<int>(rx[kFixed1024.idx0[t]] & kFixed1024.mask0[t]);
        const int y0 = static_cast<int>(rx[kFixed1024.idx1[t]] & kFixed1024.mask1[t]);
        const int x  = mx_i(-127, x0);
        const int y  = mx_i(-127, y0);
        const int nx = -x;
        const int ny = -y;
        const int a  = (nx & ~(nx >> 31)) + (ny & ~(ny >> 31));
        const U32 c0 = static_cast<U32>(a);
        const U32 c1 = static_cast<U32>(a + x);
        const U32 c2 = static_cast<U32>(a + y);
        const U32 c3 = static_cast<U32>(a + x + y);
        pre.obs_u32[t] = c0 | (c1 << 8u) | (c2 << 16u) | (c3 << 24u);
      }
    }

    {
      auto &tb    = activate(pre.tmp.tail_buf);
      U16 *tail16 = tb[0];
      U16 *tmp16  = tb[1];
      tail16[0]   = 0u;
      for (int step = 0; step < 11; ++step) {
        const int stride = 1024 >> step;
        const U32 op4    = pre.obs_u32[529 - step];
        BOBCAT_DIAL_SCALAR_NOVEC
        for (int s = 0; s < kStates; s += stride * 2) {
          const U16 a          = tail16[s];
          const int u_idx      = s >> 1;
          const unsigned p0    = kFixed1024.pattern[u_idx];
          const unsigned c0    = (op4 >> (8u * p0)) & 0xFFu;
          const unsigned c1    = (op4 >> (8u * (p0 ^ 3u))) & 0xFFu;
          tail16[u_idx]        = static_cast<U16>(a + c0);
          tmp16[u_idx + 1024]  = static_cast<U16>(a + c1);
        }
        BOBCAT_DIAL_SCALAR_NOVEC
        for (int s = 1024; s < kStates; s += stride) tail16[s] = tmp16[s];
      }
#if BOBCAT_FEC_TU_ISA == 3
      __m512i vmin = _mm512_set1_epi16(-1);
      for (int s = 0; s < kStates; s += 32) {
        vmin = _mm512_min_epu16(vmin, _mm512_load_si512(tail16 + s));
      }
      const __m256i m256 = _mm256_min_epu16(_mm512_castsi512_si256(vmin), _mm512_extracti64x4_epi64(vmin, 1));
      const __m128i m128 = _mm_min_epu16(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
      const U16 tmin     = static_cast<U16>(_mm_extract_epi16(_mm_minpos_epu16(m128), 0));
      const __m256i vsub = _mm256_set1_epi16(static_cast<short>(tmin));
      U8 *row_last       = d.rA.beta_row[kG - 1];
      for (int s = 0; s < kStates; s += 32) {
        const __m256i a = _mm256_sub_epi16(_mm256_load_si256(reinterpret_cast<const __m256i *>(tail16 + s)), vsub);
        const __m256i b = _mm256_sub_epi16(_mm256_load_si256(reinterpret_cast<const __m256i *>(tail16 + s + 16)), vsub);
        _mm256_store_si256(reinterpret_cast<__m256i *>(row_last + s),
                           _mm256_permute4x64_epi64(_mm256_packus_epi16(a, b), 0xD8));
      }
#else
      U16 tmin = 0xFFFFu;
      BOBCAT_DIAL_SCALAR_NOVEC
      for (int s = 0; s < kStates; ++s) {
        if (tail16[s] < tmin) tmin = tail16[s];
      }
      U8 *row_last = d.rA.beta_row[kG - 1];
      BOBCAT_DIAL_SCALAR_NOVEC
      for (int s = 0; s < kStates; ++s) {
        row_last[s] = static_cast<U8>(mn_i(255, static_cast<int>(tail16[s] - tmin)));
      }
#endif
    }

    auto &btmp  = activate(pre.tmp.beta_tmp);
    U8 prev_low = 0u;
    for (int g = kG - 1; g > 0; --g) {
      (void)bwd_step_dial_fused_1024<true,  false>(d.rA.beta_row[g], btmp[0],              pre.obs_u32[3 * g + 2], prev_low);
      (void)bwd_step_dial_fused_1024<false, false>(btmp[0],          btmp[1],              pre.obs_u32[3 * g + 1]);
      prev_low = bwd_step_dial_fused_1024<false, true>(btmp[1],      d.rA.beta_row[g - 1], pre.obs_u32[3 * g]);
    }

#if BOBCAT_FEC_TU_ISA == 3
    const __m512i c_idx0 = _mm512_load_si512(kR8Lut1024.comp[0]);
    const __m512i c_idx1 = _mm512_load_si512(kR8Lut1024.comp[1]);
    const __m512i c_idx2 = _mm512_load_si512(kR8Lut1024.comp[2]);
    for (int g = 0; g < kG; ++g) {
      const __m512i a8 = _mm512_shuffle_epi8(_mm512_set1_epi32(static_cast<int>(pre.obs_u32[3 * g])),     c_idx0);
      const __m512i b8 = _mm512_shuffle_epi8(_mm512_set1_epi32(static_cast<int>(pre.obs_u32[3 * g + 1])), c_idx1);
      const __m512i c8 = _mm512_shuffle_epi8(_mm512_set1_epi32(static_cast<int>(pre.obs_u32[3 * g + 2])), c_idx2);
      const __m512i lo = _mm512_add_epi16(
          _mm512_add_epi16(_mm512_cvtepu8_epi16(_mm512_castsi512_si256(a8)),
                           _mm512_cvtepu8_epi16(_mm512_castsi512_si256(b8))),
          _mm512_cvtepu8_epi16(_mm512_castsi512_si256(c8)));
      const __m512i hi = _mm512_add_epi16(
          _mm512_add_epi16(_mm512_cvtepu8_epi16(_mm512_extracti64x4_epi64(a8, 1)),
                           _mm512_cvtepu8_epi16(_mm512_extracti64x4_epi64(b8, 1))),
          _mm512_cvtepu8_epi16(_mm512_extracti64x4_epi64(c8, 1)));
      _mm512_store_si512(d.table64[g],      lo);
      _mm512_store_si512(d.table64[g] + 32, hi);
    }
#else
    BOBCAT_DIAL_SCALAR_NOVEC
    for (int g = 0; g < kG; ++g) {
      const U32 m0 = pre.obs_u32[3 * g];
      const U32 m1 = pre.obs_u32[3 * g + 1];
      const U32 m2 = pre.obs_u32[3 * g + 2];
      BOBCAT_DIAL_SCALAR_NOVEC
      for (int s = 0; s < 64; ++s) {
        const unsigned a = (m0 >> (8u * kR8Lut1024.comp[0][s])) & 0xFFu;
        const unsigned b = (m1 >> (8u * kR8Lut1024.comp[1][s])) & 0xFFu;
        const unsigned c = (m2 >> (8u * kR8Lut1024.comp[2][s])) & 0xFFu;
        d.table64[g][s]  = static_cast<U16>(a + b + c);
      }
    }
#endif
  }

  __attribute__((always_inline)) static inline void eval_score8_1024(
      const DialBody &d, int g, unsigned st, int max_inc,
      unsigned &out_ob, unsigned &out_m8,
      U16 * __restrict__ inc_out, U16 * __restrict__ sc_tmp) noexcept {
#if BOBCAT_FEC_TU_ISA == 3
    (void)sc_tmp;
    const unsigned sl = kR8Lut1024.state_slot[st];
    const __m128i suf = _mm_cvtepu8_epi16(
        _mm_loadl_epi64(reinterpret_cast<const __m128i *>(d.rA.beta_row[g] + ((st << 3u) & 2047u))));
    const __m128i br16 = _mm_shuffle_epi8(
        _mm_load_si128(reinterpret_cast<const __m128i *>(d.table64[g] + (sl & 56u))),
        _mm_load_si128(reinterpret_cast<const __m128i *>(kR8Lut1024.xor_shuf16[sl & 7u])));
    const __m128i sc  = _mm_add_epi16(suf, br16);
    const __m128i mp  = _mm_minpos_epu16(sc);
    const int c_min   = _mm_extract_epi16(mp, 0);
    const unsigned ob = static_cast<unsigned>(_mm_extract_epi16(mp, 1)) & 7u;
    out_ob            = ob;
    if (max_inc >= 0) {
      const __m128i inc_v = _mm_sub_epi16(sc, _mm_set1_epi16(static_cast<short>(c_min)));
      unsigned m8         = static_cast<unsigned>(
          _mm_cmple_epi16_mask(inc_v, _mm_set1_epi16(static_cast<short>(max_inc)))) & ~(1u << ob);
#if defined(__GNUC__) || defined(__clang__)
      __asm__("" : "+r"(m8));
#endif
      out_m8 = m8;
      if (m8 != 0u) _mm_store_si128(reinterpret_cast<__m128i *>(inc_out), inc_v);
    } else {
      out_m8 = 0u;
    }
#elif BOBCAT_FEC_TU_ISA == 2
    (void)sc_tmp;
    const unsigned sl = kR8Lut1024.state_slot[st];
    const __m128i suf = _mm_cvtepu8_epi16(
        _mm_loadl_epi64(reinterpret_cast<const __m128i *>(d.rA.beta_row[g] + ((st << 3u) & 2047u))));
    const __m128i br16 = _mm_shuffle_epi8(
        _mm_load_si128(reinterpret_cast<const __m128i *>(d.table64[g] + (sl & 56u))),
        _mm_load_si128(reinterpret_cast<const __m128i *>(kR8Lut1024.xor_shuf16[sl & 7u])));
    const __m128i sc  = _mm_add_epi16(suf, br16);
    const __m128i mp  = _mm_minpos_epu16(sc);
    const int c_min   = _mm_extract_epi16(mp, 0);
    const unsigned ob = static_cast<unsigned>(_mm_extract_epi16(mp, 1)) & 7u;
    out_ob            = ob;
    if (max_inc >= 0) {
      const __m128i inc_v = _mm_sub_epi16(sc, _mm_set1_epi16(static_cast<short>(c_min)));
      const __m128i gt    = _mm_cmpgt_epi16(inc_v, _mm_set1_epi16(static_cast<short>(max_inc)));
      const unsigned le16 = static_cast<unsigned>(~_mm_movemask_epi8(gt)) & 0xFFFFu;
      const unsigned m8   = compact_even_bits_u64(le16) & ~(1u << ob);
      out_m8 = m8;
      if (m8 != 0u) _mm_store_si128(reinterpret_cast<__m128i *>(inc_out), inc_v);
    } else {
      out_m8 = 0u;
    }
#else
    const unsigned sl   = kR8Lut1024.state_slot[st];
    const unsigned base = sl & 56u;
    const unsigned loc  = sl & 7u;
    const U8  *suf_p    = d.rA.beta_row[g] + ((st << 3u) & 2047u);
    const U16 *tb_p     = d.table64[g] + base;
    int c_min           = 0x7FFFFFFF;
    unsigned ob         = 0u;
    BOBCAT_FEC_NOVEC_LOOP
    for (unsigned oct = 0u; oct < 8u; ++oct) {
      const int v = static_cast<int>(suf_p[oct]) + static_cast<int>(tb_p[loc ^ oct]);
      sc_tmp[oct] = static_cast<U16>(v);
      if (v < c_min) {
        c_min = v;
        ob    = oct;
      }
    }
    out_ob = ob;
    unsigned m8 = 0u;
    if (max_inc >= 0) {
      BOBCAT_FEC_NOVEC_LOOP
      for (unsigned oct = 0u; oct < 8u; ++oct) {
        const int dv = static_cast<int>(sc_tmp[oct]) - c_min;
        inc_out[oct] = static_cast<U16>(dv);
        if (oct != ob && dv <= max_inc) m8 |= (1u << oct);
      }
    }
    out_m8 = m8;
#endif
  }

  __attribute__((always_inline)) inline void materialize_dial_path_1024(
      const DialScratch &dl, const U16 *picked, int depth) noexcept {
    copy_u64_n_novec(u_cand, dl.u_ml, 8);
    u_cand[8] = 0ULL;
    int at = 0;
    while (at < depth) {
      const DialMeta m = dl.meta[picked[at++]];
      int g = static_cast<int>(m.step_g);
      if (g > 170) break;
      unsigned oct = m.oct;
      U16 cur_v    = m.child_id;
      for (;;) {
        const unsigned xoct = oct ^ static_cast<unsigned>(dl.root_oct_at[g]);
        const U64 bits3     = static_cast<U64>(((xoct & 4u) >> 2u) | (xoct & 2u) | ((xoct & 1u) << 2u));
        const int t0        = 3 * g;
        const int w         = t0 >> 6;
        const int sh        = t0 & 63;
        u_cand[w] ^= (bits3 << sh);
        if (sh >= 62) {
          u_cand[w + 1] ^= (bits3 >> (64 - sh));
        }
        ++g;
        if (g > 170) {
          at = depth;
          break;
        }
        if (at < depth && dl.meta[picked[at]].v_id == cur_v) {
          break;
        }
        if (cur_v == dl.root_vid_at[g]) {
          break;
        }
        const DialNode &nd = dl.nodes[cur_v];
        oct   = static_cast<unsigned>(nd.st_oct & 7u);
        cur_v = nd.next_id;
      }
    }
  }

  __attribute__((always_inline)) static inline U32 ctz32_bsf(U32 x) noexcept {
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(_M_X64))
    U32 r;
    __asm__("bsfl %1, %0" : "=r"(r) : "r"(x));
    return r;
#else
    return static_cast<U32>(ctz64_u8(x));
#endif
  }

  struct DialRunner {
    DialBody    &d;
    DialScratch &dl;
    U32          hash_mask;
    U32          line_mask;
    int          det_max;
    int          n_nodes;
    int          n_q;
    int          n_dets;
    int          q_cut_d;
    int          q_live;
    int          cur_d;

    __attribute__((always_inline)) inline bool hash_find_or_insert(
        int g, unsigned st, U16 &out_id) noexcept {
      const U32 key19 = (static_cast<U32>(g) << 11u) | (st & 2047u);
      U32 line = ((key19 * 2654435769u) >> 23u) & line_mask;
      U32 step = 0u;
#if BOBCAT_FEC_TU_ISA == 3
      const __m512i v_k = _mm512_set1_epi32(static_cast<int>(key19));
      for (;; line = (line + (++step)) & line_mask) {
        const __m512i row = _mm512_load_si512(dl.ha.hash_tab + (line << 4u));
        U32 hm = static_cast<U32>(_mm512_cmpeq_epi32_mask(_mm512_srli_epi32(row, 13), v_k));
#if defined(__GNUC__) || defined(__clang__)
        __asm__("" : "+r"(hm));
#endif
        if (__builtin_expect(hm != 0u, 0)) {
          const U32 idx = (line << 4u) + ctz32_bsf(hm);
          out_id        = static_cast<U16>(dl.ha.hash_tab[idx] & 0x1FFFu);
          return true;
        }
        U32 fm = static_cast<U32>(_mm512_testn_epi32_mask(row, row));
#if defined(__GNUC__) || defined(__clang__)
        __asm__("" : "+r"(fm));
#endif
        if (__builtin_expect(fm != 0u, 1)) {
          const U32 idx       = (line << 4u) + ctz32_bsf(fm);
          const U16 vid       = static_cast<U16>(++n_nodes);
          dl.ha.hash_tab[idx] = (key19 << 13u) | vid;
          out_id              = vid;
          return false;
        }
      }
#else
      for (;; line = (line + (++step)) & line_mask) {
        const U32 base_idx = line << 4u;
        for (U32 j = 0u; j < 16u; ++j) {
          const U32 entry = dl.ha.hash_tab[base_idx + j];
          if (entry == 0u) {
            const U16 vid                = static_cast<U16>(++n_nodes);
            dl.ha.hash_tab[base_idx + j] = (key19 << 13u) | vid;
            out_id                       = vid;
            return false;
          }
          if ((entry >> 13u) == key19) {
            out_id = static_cast<U16>(entry & 0x1FFFu);
            return true;
          }
        }
      }
#endif
    }

    __attribute__((always_inline)) inline void hash_insert_unique(
        int g, unsigned st, U16 vid) noexcept {
      const U32 key19 = (static_cast<U32>(g) << 11u) | (st & 2047u);
      U32 line = ((key19 * 2654435769u) >> 23u) & line_mask;
      U32 step = 0u;
#if BOBCAT_FEC_TU_ISA == 3
      for (;; line = (line + (++step)) & line_mask) {
        const __m512i row = _mm512_load_si512(dl.ha.hash_tab + (line << 4u));
        U32 fm = static_cast<U32>(_mm512_testn_epi32_mask(row, row));
#if defined(__GNUC__) || defined(__clang__)
        __asm__("" : "+r"(fm));
#endif
        if (fm != 0u) {
          const U32 idx       = (line << 4u) + ctz32_bsf(fm);
          dl.ha.hash_tab[idx] = (key19 << 13u) | vid;
          return;
        }
      }
#else
      for (;; line = (line + (++step)) & line_mask) {
        const U32 base_idx = line << 4u;
        for (U32 j = 0u; j < 16u; ++j) {
          if (dl.ha.hash_tab[base_idx + j] == 0u) {
            dl.ha.hash_tab[base_idx + j] = (key19 << 13u) | vid;
            return;
          }
        }
      }
#endif
    }

    __attribute__((always_inline)) inline void ratchet_cut() noexcept {
      while (q_cut_d > cur_d &&
             (n_dets + q_live - static_cast<int>(dl.q_hist[q_cut_d])) >= det_max) {
        q_live -= static_cast<int>(dl.q_hist[q_cut_d]);
        --q_cut_d;
      }
    }

    __attribute__((always_inline)) inline void push_q(
        U16 vid, unsigned oct, int dist) noexcept {
      if (dist > q_cut_d || n_q + 1 >= kMaxQueue) return;
      const U16 qid   = static_cast<U16>(++n_q);
      dl.q_pool[qid]  = {static_cast<U16>((vid << 3u) | oct), dl.q_head[dist]};
      dl.q_head[dist] = qid;
      ++dl.q_hist[dist];
      if (++q_live > det_max) ratchet_cut();
    }

    BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN inline void finish_term_node(
        unsigned st, U8 wd, U16 *link) noexcept {
      U16 term_id = 0u;
      if (!hash_find_or_insert(kG, st, term_id)) {
        U16 &sh           = dl.step_head[kG][term_id & 3u];
        dl.nodes[term_id] = {0u, 0u, sh, static_cast<U16>(st << 3u),
                             static_cast<U8>(kG), wd, 0u, 0u};
        sh                = term_id;
      }
      *link = term_id;
    }

    BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN inline U16 expand_spine(
        int start_g, unsigned start_st, int dist) noexcept {
      U16 first   = 0u;
      U16 *link   = &first;
      int g       = start_g;
      unsigned st = start_st;
      const U8 wd = static_cast<U8>(mn_i(255, dist));
      U16 *inc_loc = dl.inc_buf[0];
      U16 *sc_loc  = dl.sc_buf[0];

      while (g < kG) {
        U16 vid = 0u;
        if (g > 0) {
          if (__builtin_expect(hash_find_or_insert(g, st, vid), 0)) {
            *link = vid;
            return first;
          }
        } else {
          vid = static_cast<U16>(++n_nodes);
        }
        *link = vid;

        unsigned ob = 0u, m8 = 0u;
        eval_score8_1024(d, g, st, q_cut_d - dist, ob, m8, inc_loc, sc_loc);

        DialNode &nd = dl.nodes[vid];
        U16 &sh      = dl.step_head[g][vid & 3u];
        nd = {
            0u, 0u, sh,
            static_cast<U16>((st << 3u) | ob),
            static_cast<U8>(g), wd, 0u, 0u
        };
        sh   = vid;
        link = &nd.next_id;

        while (m8 != 0u) {
          const unsigned oct = ctz32_bsf(m8);
          m8 &= (m8 - 1u);
          push_q(vid, oct, dist + static_cast<int>(inc_loc[oct]));
        }

        st = ((st << 3u) | ob) & 2047u;
        ++g;
      }

      finish_term_node(st, wd, link);
      return first;
    }

    BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN inline void expand_2spines(
        int g0, unsigned st0, U16 &first0,
        int g1, unsigned st1, U16 &first1,
        int dist) noexcept {
      first0      = 0u;
      first1      = 0u;
      U16 *link0  = &first0;
      U16 *link1  = &first1;
      const U8 wd = static_cast<U8>(mn_i(255, dist));
      bool act0   = (g0 < kG);
      bool act1   = (g1 < kG);
      U16 *inc0   = dl.inc_buf[0];
      U16 *inc1   = dl.inc_buf[1];
      U16 *sc0    = dl.sc_buf[0];
      U16 *sc1    = dl.sc_buf[1];
      if (!act0) finish_term_node(st0, wd, link0);
      if (!act1) finish_term_node(st1, wd, link1);

      while (act0 && act1) {
        U16 vid0 = 0u, vid1 = 0u;
        const bool hit0 = (g0 > 0) ? hash_find_or_insert(g0, st0, vid0)
                                   : (vid0 = static_cast<U16>(++n_nodes), false);
        *link0 = vid0;
        const bool hit1 = (g1 > 0) ? hash_find_or_insert(g1, st1, vid1)
                                   : (vid1 = static_cast<U16>(++n_nodes), false);
        *link1 = vid1;

        if (__builtin_expect(hit0 | hit1, 0)) {
          if (hit0) act0 = false;
          if (hit1) act1 = false;
          if (act0) {
            unsigned ob0 = 0u, m80 = 0u;
            eval_score8_1024(d, g0, st0, q_cut_d - dist, ob0, m80, inc0, sc0);
            DialNode &nd0 = dl.nodes[vid0];
            U16 &sh0      = dl.step_head[g0][vid0 & 3u];
            nd0   = {0u, 0u, sh0, static_cast<U16>((st0 << 3u) | ob0), static_cast<U8>(g0), wd, 0u, 0u};
            sh0   = vid0;
            link0 = &nd0.next_id;
            while (m80 != 0u) {
              const unsigned oct = ctz32_bsf(m80);
              m80 &= (m80 - 1u);
              push_q(vid0, oct, dist + static_cast<int>(inc0[oct]));
            }
            st0 = ((st0 << 3u) | ob0) & 2047u;
            if (++g0 == kG) { finish_term_node(st0, wd, link0); act0 = false; }
          }
          if (act1) {
            unsigned ob1 = 0u, m81 = 0u;
            eval_score8_1024(d, g1, st1, q_cut_d - dist, ob1, m81, inc1, sc1);
            DialNode &nd1 = dl.nodes[vid1];
            U16 &sh1      = dl.step_head[g1][vid1 & 3u];
            nd1   = {0u, 0u, sh1, static_cast<U16>((st1 << 3u) | ob1), static_cast<U8>(g1), wd, 0u, 0u};
            sh1   = vid1;
            link1 = &nd1.next_id;
            while (m81 != 0u) {
              const unsigned oct = ctz32_bsf(m81);
              m81 &= (m81 - 1u);
              push_q(vid1, oct, dist + static_cast<int>(inc1[oct]));
            }
            st1 = ((st1 << 3u) | ob1) & 2047u;
            if (++g1 == kG) { finish_term_node(st1, wd, link1); act1 = false; }
          }
          break;
        }

        unsigned ob0 = 0u, m80 = 0u;
        unsigned ob1 = 0u, m81 = 0u;
        const int max_inc = q_cut_d - dist;
        eval_score8_1024(d, g0, st0, max_inc, ob0, m80, inc0, sc0);
        eval_score8_1024(d, g1, st1, max_inc, ob1, m81, inc1, sc1);

        DialNode &nd0 = dl.nodes[vid0];
        U16 &sh0      = dl.step_head[g0][vid0 & 3u];
        nd0   = {0u, 0u, sh0, static_cast<U16>((st0 << 3u) | ob0), static_cast<U8>(g0), wd, 0u, 0u};
        sh0   = vid0;
        link0 = &nd0.next_id;

        DialNode &nd1 = dl.nodes[vid1];
        U16 &sh1      = dl.step_head[g1][vid1 & 3u];
        nd1   = {0u, 0u, sh1, static_cast<U16>((st1 << 3u) | ob1), static_cast<U8>(g1), wd, 0u, 0u};
        sh1   = vid1;
        link1 = &nd1.next_id;

        while (m80 != 0u) {
          const unsigned oct = ctz32_bsf(m80);
          m80 &= (m80 - 1u);
          push_q(vid0, oct, dist + static_cast<int>(inc0[oct]));
        }
        while (m81 != 0u) {
          const unsigned oct = ctz32_bsf(m81);
          m81 &= (m81 - 1u);
          push_q(vid1, oct, dist + static_cast<int>(inc1[oct]));
        }

        st0 = ((st0 << 3u) | ob0) & 2047u;
        st1 = ((st1 << 3u) | ob1) & 2047u;
        if (++g0 == kG) { finish_term_node(st0, wd, link0); act0 = false; }
        if (++g1 == kG) { finish_term_node(st1, wd, link1); act1 = false; }
      }

      if (act0) *link0 = expand_spine(g0, st0, dist);
      if (act1) *link1 = expand_spine(g1, st1, dist);
    }

    template <class GuardT>
    BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN inline bool pop_until(
        Fixed1024DialWorkspace &ws, GuardT &guard, U8 ml_syn,
        int s1_max_d, int s1_vcap,
        int &det_lim, int &node_lim, int &d_lim, int &out_nonreconv_mode) noexcept {
      int s1_tried       = 0;
      out_nonreconv_mode = 0;
      while (cur_d <= q_cut_d && cur_d <= d_lim && n_dets < det_lim && n_nodes < node_lim) {
        const U16 qid = dl.q_head[cur_d];
        if (qid == 0u) {
          ++cur_d;
          continue;
        }
        const U16 qid1 = dl.q_pool[qid].next_q;
        if (qid1 != 0u && cur_d > s1_max_d &&
            n_dets + 2 <= det_lim && n_nodes + 2 < node_lim &&
            (n_dets >= 140 || n_dets + 2 < 140)) {
          const QueueItem qi0 = dl.q_pool[qid];
          const QueueItem qi1 = dl.q_pool[qid1];
          dl.q_head[cur_d]    = qi1.next_q;
          dl.q_hist[cur_d]   -= 2u;
          q_live             -= 2;

          const U16 p_id0      = static_cast<U16>(qi0.arc >> 3u);
          const unsigned oct0  = static_cast<unsigned>(qi0.arc & 7u);
          const DialNode &pnd0 = dl.nodes[p_id0];
          const int pg0        = static_cast<int>(pnd0.step_g);
          const unsigned pst0  = static_cast<unsigned>(pnd0.st_oct >> 3u);
          const int arc_gap0   = mx_i(0, cur_d - static_cast<int>(pnd0.win_d));

          const U16 p_id1      = static_cast<U16>(qi1.arc >> 3u);
          const unsigned oct1  = static_cast<unsigned>(qi1.arc & 7u);
          const DialNode &pnd1 = dl.nodes[p_id1];
          const int pg1        = static_cast<int>(pnd1.step_g);
          const unsigned pst1  = static_cast<unsigned>(pnd1.st_oct >> 3u);
          const int arc_gap1   = mx_i(0, cur_d - static_cast<int>(pnd1.win_d));

          U16 cid0 = 0u, cid1 = 0u;
          expand_2spines(pg0 + 1, ((pst0 << 3u) | oct0) & 2047u, cid0,
                         pg1 + 1, ((pst1 << 3u) | oct1) & 2047u, cid1,
                         cur_d);

          const U16 did0 = static_cast<U16>(++n_dets);
          dl.dets[did0]  = {dl.nodes[p_id0].head, cid0, static_cast<U8>(oct0),
                            static_cast<U8>(mn_i(254, arc_gap0))};
          dl.nodes[p_id0].head = did0;

          const U16 did1 = static_cast<U16>(++n_dets);
          dl.dets[did1]  = {dl.nodes[p_id1].head, cid1, static_cast<U8>(oct1),
                            static_cast<U8>(mn_i(254, arc_gap1))};
          dl.nodes[p_id1].head = did1;
          continue;
        }

        const QueueItem qi = dl.q_pool[qid];
        dl.q_head[cur_d]   = qi.next_q;
        --dl.q_hist[cur_d];
        --q_live;

        const U16 p_id      = static_cast<U16>(qi.arc >> 3u);
        const unsigned oct  = static_cast<unsigned>(qi.arc & 7u);
        const DialNode &pnd = dl.nodes[p_id];
        const int pg        = static_cast<int>(pnd.step_g);
        const unsigned pst  = static_cast<unsigned>(pnd.st_oct >> 3u);
        const int arc_gap   = mx_i(0, cur_d - static_cast<int>(pnd.win_d));
        const U16 cid       = expand_spine(pg + 1, ((pst << 3u) | oct) & 2047u, cur_d);

        const U16 did = static_cast<U16>(++n_dets);
        dl.dets[did] = {
            dl.nodes[p_id].head, cid, static_cast<U8>(oct),
            static_cast<U8>(mn_i(254, arc_gap))
        };
        dl.nodes[p_id].head = did;

        if (__builtin_expect(did == 140u && node_lim > 2500 && n_nodes > 1310, 0)) {
          if (cur_d <= 36) {
            out_nonreconv_mode = 1;
            node_lim           = 2900;
            det_lim            = mn_i(det_lim, 620);
            det_max            = det_lim;
            ratchet_cut();
          } else {
            out_nonreconv_mode = 2;
            det_lim            = mn_i(det_lim, 640);
            det_max            = det_lim;
            ratchet_cut();
          }
        }

        if (__builtin_expect(p_id <= static_cast<U16>(kG) && cur_d <= s1_max_d && s1_tried < s1_vcap, 0)) {
          U8 xsyn = static_cast<U8>(
              kR8Lut1024.col_tri[pg][oct] ^ kR8Lut1024.col_tri[pg][dl.root_oct_at[pg]]);
          U16 cv = cid;
          int cg = pg + 1;
          while (cg < kG && cv != dl.root_vid_at[cg]) {
            const DialNode &cnd = dl.nodes[cv];
            const unsigned coct = static_cast<unsigned>(cnd.st_oct & 7u);
            xsyn ^= static_cast<U8>(
                kR8Lut1024.col_tri[cg][coct] ^ kR8Lut1024.col_tri[cg][dl.root_oct_at[cg]]);
            cv = cnd.next_id;
            ++cg;
          }
          if (xsyn == ml_syn) {
            dl.meta[0] = {p_id, cid, static_cast<U8>(oct), static_cast<U8>(pg)};
            const U16 pick0 = 0u;
            ws.materialize_dial_path_1024(dl, &pick0, 1);
            if (!ws.seen.contains(ws.u_cand)) {
              ws.seen.insert(ws.u_cand);
              ++s1_tried;
              if (guard.submit_candidate(ws.u_cand, kK) || guard.stop_stage()) return true;
            }
          }
        }
      }
      return false;
    }

    __attribute__((always_inline)) inline void build_ev_dag(U16 root_v, int ev_cap) noexcept {
      int n_ev = 0;
      for (int lane = 0; lane < 4; ++lane) {
        for (U16 v = dl.step_head[kG][lane]; v != 0u; v = dl.nodes[v].next_in_step) {
          dl.nodes[v].head       = 0u;
          dl.nodes[v].suffix_syn = 0u;
        }
      }
      for (int g = kG - 1; g >= 0; --g) {
        U16 v0 = dl.step_head[g][0];
        U16 v1 = dl.step_head[g][1];
        U16 v2 = dl.step_head[g][2];
        U16 v3 = dl.step_head[g][3];
        auto step_one = [&](U16 &v) noexcept {
          if (v == 0u) return;
          DialNode &nv       = dl.nodes[v];
          const U16 nxt_v    = nv.next_in_step;
          const DialNode &ch = dl.nodes[nv.next_id];
          const U8 vsyn      = static_cast<U8>(ch.suffix_syn ^ kR8Lut1024.col_tri[g][nv.st_oct & 7u]);
          U16 eh             = ch.head;
          U16 di             = nv.head;
          nv.suffix_syn      = vsyn;
          while (di != 0u && n_ev < ev_cap) {
            const DetourRec &dr = dl.dets[di];
            const DialNode &oth = dl.nodes[dr.child_id];
            const U8 sdiff      = static_cast<U8>(vsyn ^ kR8Lut1024.col_tri[g][dr.oct] ^ oth.suffix_syn);
            ++n_ev;
            dl.ev_g.e[n_ev] = Event64::make(eh, oth.head, n_ev, 0, dr.gap, sdiff);
            dl.meta[n_ev]   = {v, dr.child_id, dr.oct, static_cast<U8>(g)};
            eh = static_cast<U16>(n_ev);
            di = dr.next_det;
          }
          nv.head = eh;
          v       = nxt_v;
        };
        while ((v0 | v1 | v2 | v3) != 0u) {
          step_one(v0);
          step_one(v1);
          step_one(v2);
          step_one(v3);
        }
      }
      dl.ev_g.n        = n_ev;
      dl.ev_g.root     = static_cast<int>(dl.nodes[root_v].head);
      dl.ev_g.syndrome = static_cast<int>(dl.nodes[root_v].suffix_syn & 127u);
    }
  };

  template <class SearchT, class GuardT>
  BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) bool run_dial_search_1024(
      DialScratch &dl, SearchT &srch,
      int radius, int band, int max_steps, int max_cands, GuardT &guard) noexcept {
    if (guard.stop_stage() || dl.ev_g.root <= 0) return guard.accepted;
    srch.prepare(dl.ev_g);

    int emitted = 0;
    auto emit_cand = [&](const U16 *path, int depth) noexcept -> bool {
      if (depth <= 0) return guard.stop_stage();
      materialize_dial_path_1024(dl, path, depth);
      if (seen.contains(u_cand)) {
        return guard.stop_stage();
      }
      seen.insert(u_cand);
      ++emitted;
      if (guard.submit_candidate(u_cand, kK)) return true;
      return guard.stop_stage() || (emitted >= max_cands);
    };

    // Exact Korf (1985) `next_lo` band-jumping `IDA*`:
    int visits = 0;
    int lo     = static_cast<int>(srch.lower[dl.ev_g.root][dl.ev_g.syndrome & 127]);
    while (lo <= radius) {
      const int hi     = mn_i(radius, lo + band - 1);
      int next_lo      = radius + 1;
      int top          = 0;
      unsigned cur_id  = static_cast<unsigned>(dl.ev_g.root);
      unsigned cur_syn = static_cast<unsigned>(dl.ev_g.syndrome);
      int cur_left     = hi;
      for (;;) {
        while (cur_id != 0u) {
          const int lb = static_cast<int>(srch.lower[cur_id][cur_syn & 127u]);
          if (lb > cur_left) {
            next_lo = mn_i(next_lo, (hi - cur_left) + lb);
            break;
          }
          ++visits;
          if (visits > max_steps) return guard.accepted;
          const Event64 a = dl.ev_g.e[cur_id];
          const int adel  = static_cast<int>(a.delta_val());
          const int rem   = cur_left - adel;
          if (rem < 0) {
            next_lo = mn_i(next_lo, (hi - cur_left) + adel);
            cur_id  = srch.skip[cur_id];
            continue;
          }
          cur_id          = a.win_id();
          srch.path[top]  = static_cast<U16>(a.tick());
          const unsigned nxt_syn = cur_syn ^ static_cast<unsigned>(a.diff_val());
          if (nxt_syn == 0u && (hi - rem) >= lo && emit_cand(srch.path, top + 1)) return true;
          const unsigned al = a.lose_id();
          if (al != 0u) {
            if (top + 1 < 256) {
              const int alb = static_cast<int>(srch.lower[al][nxt_syn & 127u]);
              if (alb <= rem) {
                srch.stack[top++] = {static_cast<U16>(cur_id), static_cast<U8>(cur_syn), static_cast<U8>(cur_left)};
                cur_id   = al;
                cur_syn  = nxt_syn;
                cur_left = rem;
              } else {
                next_lo = mn_i(next_lo, (hi - rem) + alb);
              }
            } else {
              next_lo = hi + 1;
            }
          }
        }
        if (top == 0) break;
        const VisitFrame pf = srch.stack[--top];
        cur_id   = pf.id;
        cur_syn  = pf.syndrome;
        cur_left = pf.left;
      }
      lo = mx_i(hi + 1, next_lo);
    }
    return guard.accepted;
  }

  template <class GuardT>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) void decode_dial_1024(
      const I8 * __restrict__ rx, DialPolicy1024 pol, GuardT &guard, int sum_mag) noexcept {
    seen.reset();
    if (sum_mag >= 42 * 1024) {
      if (guard.remaining_calls() <= 1) {
        if (try_greedy_direct_u8(kFmt1024, kFixed1024.at, rx, nullptr, nullptr, u_cand, seen, guard, true)) {
          return;
        }
      } else {
        if (try_fixed_greedy_1024(rx, u_cand, seen, guard)) return;
      }
      if (guard.stop_stage()) return;
      if (sum_mag >= 72 * 1024 && guard.remaining_calls() >= 2) {
        auto &fs = activate(u.fano);
        if (try_fano_1963_fast(kFmt1024, kFixed1024.at, rx, nullptr, nullptr, 6, fs, seen, guard)) {
          return;
        }
        if (guard.stop_stage()) return;
      }
    }

    auto &d = activate(u.d);
    activate(d.rA.beta_row);
    run_reverse_and_tables_1024(d, rx);

    int d_lim          = mn_i(kMaxDialD, static_cast<int>(pol.s2_max_d));
    int det_lim        = mn_i(kMaxEv,    static_cast<int>(pol.s2_det_cap));
    int node_lim       = mn_i(kMaxNodes - kG - 4, static_cast<int>(pol.s2_node_cap));
    int ida_lim        = static_cast<int>(pol.s2_ida_steps);
    int cand_lim       = static_cast<int>(pol.max_cands);
    const int s2_rad   = static_cast<int>(pol.s2_rad);

    auto &dl            = activate(d.st.dial);
    const U32 hash_mask = (node_lim <= 2400) ? 4095u : 8191u;
    zero_bytes_u8(dl.q_head,    static_cast<size_t>(d_lim + 2) * sizeof(U16));
    zero_bytes_u8(dl.q_hist,    static_cast<size_t>(d_lim + 2) * sizeof(U16));
    zero_bytes_u8(dl.step_head, sizeof(dl.step_head));

    DialRunner runner{
        d,
        dl,
        hash_mask,
        hash_mask >> 4u,
        det_lim,
        0,
        0,
        0,
        d_lim,
        0,
        0
    };

    const U16 root_v = 1u;
    U8 ml_syn        = 0u;
    {
      zero_bytes_novec(u_cand, 9 * sizeof(U64));
      unsigned st  = 0u;
      U16 *inc_loc = dl.inc_buf[0];
      U16 *sc_loc  = dl.sc_buf[0];
      for (int g = 0; g < kG; ++g) {
        const U16 vid     = static_cast<U16>(++runner.n_nodes);
        dl.root_vid_at[g] = vid;

        unsigned ob = 0u, m8 = 0u;
        eval_score8_1024(d, g, st, runner.q_cut_d, ob, m8, inc_loc, sc_loc);

        U16 &sh       = dl.step_head[g][vid & 3u];
        dl.nodes[vid] = {
            static_cast<U16>(vid + 1u), 0u, sh,
            static_cast<U16>((st << 3u) | ob),
            static_cast<U8>(g), 0u, 0u, 0u
        };
        sh = vid;

        while (m8 != 0u) {
          const unsigned oct = ctz32_bsf(m8);
          m8 &= (m8 - 1u);
          runner.push_q(vid, oct, static_cast<int>(inc_loc[oct]));
        }

        dl.root_oct_at[g] = static_cast<U8>(ob);
        ml_syn           ^= kR8Lut1024.col_tri[g][ob];
        if (g <= 170) {
          const U64 bits3 = static_cast<U64>(((ob & 4u) >> 2u) | (ob & 2u) | ((ob & 1u) << 2u));
          const int t0    = 3 * g;
          const int w     = t0 >> 6;
          const int sh_b  = t0 & 63;
          u_cand[w] ^= (bits3 << sh_b);
          if (sh_b >= 62) u_cand[w + 1] ^= (bits3 >> (64 - sh_b));
        }
        st = ((st << 3u) | ob) & 2047u;
      }
      copy_u64_n_novec(dl.u_ml, u_cand, 8);
      const U16 term_vid = static_cast<U16>(++runner.n_nodes);
      U16 &tsh           = dl.step_head[kG][term_vid & 3u];
      dl.nodes[term_vid] = {0u, 0u, tsh, static_cast<U16>(st << 3u),
                            static_cast<U8>(kG), 0u, 0u, 0u};
      tsh                = term_vid;
      dl.root_vid_at[kG] = term_vid;
      dl.root_oct_at[kG] = 0u;
    }
    if (ml_syn == 0u) {
      copy_u64_n_novec(u_cand, dl.u_ml, 8);
      seen.insert(u_cand);
      if (guard.submit_candidate(u_cand, kK) || guard.stop_stage()) return;
    }

    activate(dl.ha.hash_tab);
    zero_bytes_u8(dl.ha.hash_tab, static_cast<size_t>(hash_mask + 1u) * sizeof(U32));
    for (int g = 1; g <= kG; ++g) {
      const U16 vid = dl.root_vid_at[g];
      runner.hash_insert_unique(g, static_cast<unsigned>(dl.nodes[vid].st_oct >> 3u), vid);
    }

    int nonreconv_mode = 0;
    if (runner.pop_until(*this, guard, ml_syn,
                         static_cast<int>(pol.s1_max_d), static_cast<int>(pol.s1_vcap),
                         det_lim, node_lim, d_lim, nonreconv_mode)) {
      return;
    }
    if (guard.stop_stage() || runner.n_dets == 0) return;
    (void)nonreconv_mode;
    if (runner.n_nodes > 2320) {
      const int excess = runner.n_nodes - 2320;
      ida_lim          = mx_i(1360, ida_lim - ((excess * 9) >> 3));
      cand_lim         = mx_i(38,   cand_lim - (excess >> 6));
    }
    runner.build_ev_dag(root_v, det_lim);
    if (dl.ev_g.root <= 0) return;
    auto &srch2 = activate(d.rA.srch2);
    (void)run_dial_search_1024(dl, srch2, s2_rad, static_cast<int>(pol.s2_band),
                               ida_lim, cand_lim, guard);
  }
};

#undef BOBCAT_DIAL_SCALAR_NOVEC

static_assert(sizeof(Fixed1024DialWorkspace) + 64 <= 524288,
              "Fixed1024DialWorkspace must fit strictly inside 512 KiB caller scratch!");
#endif // !defined(BOBCAT_SLIM_ZT)

// ============================================================================
// 32 KiB L1 Fixed (1024, 512) Zero-Graph ML Pre-Pass (`Quick32_1024`) + `Cap=1023` `FixedL1_1024`
// ============================================================================

struct alignas(64) Quick32_1024 {
  alignas(64) U8  save[6][2048];
  alignas(64) U8  buf[2][2048];
  alignas(64) U64 pred[60][32];
  Level           level[7];
  U64             msg[16];
  StepMetric      sm_tmp;

  template <class GuardT>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) bool try_path(
      const I8 * __restrict__ rx, int scale, GuardT &g) noexcept {
    using O = WideOps;
    level[0] = {};
    auto run = [&](int block, int end, int save_from, int dest) noexcept {
      const int start = 76 * block;
      if (block > 0) copy_bytes_u8(buf[0], save[block - 1], 2048);
      else           init_alpha(buf[0], 2048);
      Level lv = level[block];
      for (int i = start; i < end; ++i) {
        U32 w0 = 0;
        U8  tot = 0;
        build_obs4_1024_at(rx, i, scale, w0, tot);
        if (i < 11) {
          fill_step_metric_from_w0(sm_tmp, w0, tot);
          lv = forward_gap_step<O, true, true>(2048, kFixed1024.pattern, sm_tmp, buf[i & 1], buf[(i + 1) & 1], lv, nullptr);
        } else if (i >= save_from) {
          lv = forward_pred_1024<O>(w0, tot, buf[i & 1], buf[(i + 1) & 1], lv, pred[i - save_from], nullptr, 0);
        } else {
          fill_step_metric_from_w0(sm_tmp, w0, tot);
          lv = forward_step<O, false, true, true>(2048, kFixed1024.pattern, sm_tmp, buf[i & 1], buf[(i + 1) & 1], lv);
        }
      }
      if (dest >= 0) {
        copy_bytes_u8(save[dest], buf[end & 1], 2048);
        level[dest + 1] = lv;
      }
    };

    for (int b = 0; b < 6; ++b) run(b, (b + 1) * 76, 530, b);
    zero_bytes_u8(msg, 64);
    int st = 0;
    unsigned syn = 0u;
    for (int b = 6; b >= 0; --b) {
      int end = (b == 6) ? 530 : (b + 1) * 76;
      while (end > b * 76) {
        const int lo = mx_i(b * 76, end - 60);
        run(b, end, lo, -1);
        for (int i = end - 1; i >= lo; --i) {
          const int bit = st & 1;
          if (i < 512) msg[i >> 6] |= static_cast<U64>(bit) << (i & 63);
          syn ^= static_cast<unsigned>(kFixed1024.at[i].col) & (0u - static_cast<unsigned>(bit));
          const int d = (i >= 11) ? static_cast<int>(test_bit(pred[i - lo] + 16 * bit, st >> 1)) : 0;
          st = (st >> 1) | (d << 10);
        }
        end = lo;
      }
    }
    return (syn == 0u) && g.submit_candidate(msg, 512);
  }
};
static_assert(sizeof(Quick32_1024) + 64 <= 32768, "Quick32_1024 must fit inside 32 KiB L1 scratch!");

struct alignas(64) FixedL1_1024 {
  static constexpr int Cap      = 1023; // 10-bit ID + 6-bit syn in U16 + 1-bit high[2][32] plane
  static constexpr int Depth    = 5;
  static constexpr int Lanes    = 64;
  static constexpr int Window   = 28;
  static constexpr int Anchors  = 4;
  static constexpr int MaxStack = 160;

  struct SeenCacheL1_1024 {
    U64 words[8][8];
    int count = 0;
    void reset() noexcept { count = 0; }
    bool contains(const U64 *u, int /*nw*/ = 8) const noexcept {
      for (int i = 0; i < count; ++i) {
        if (words[i][0] != u[0]) continue;
        int w = 1;
        while (w < 8 && words[i][w] == u[w]) ++w;
        if (w == 8) return true;
      }
      return false;
    }
    void insert(const U64 *u, int /*nw*/ = 8) noexcept {
      if (count >= 8) return;
      copy_u64_n_novec(words[count], u, 8);
      ++count;
    }
  };

  struct CompactObs2_1024 {
    I8 sx, sy;
  };

  static inline void metric_from_compact(const CompactObs2_1024 &o, U32 &out_w0, U8 &out_tot) noexcept {
    const int sx  = static_cast<int>(o.sx);
    const int sy  = static_cast<int>(o.sy);
    const int mx  = sx >> 31;
    const int my  = sy >> 31;
    const int ux  = (sx ^ mx) - mx;
    const int uy  = (sy ^ my) - my;
    const int lx0 = ux & mx;
    const int lx1 = ux - lx0;
    const int ly0 = uy & my;
    const int ly1 = uy - ly0;
    out_w0 = static_cast<U32>(lx0 + ly0) |
             (static_cast<U32>(lx1 + ly0) << 8u) |
             (static_cast<U32>(lx0 + ly1) << 16u) |
             (static_cast<U32>(lx1 + ly1) << 24u);
    out_tot = static_cast<U8>(ux + uy);
  }

  template <class Ops, bool PinnedZero = false>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FAST_U8_STEP_ATTR static Level bwd_ignore_1024(
      StepMetric &sm_buf, U32 w0_packed, U8 tot_u8,
      const U8 * __restrict__ src, U8 * __restrict__ dst, Level prev) noexcept {
#if BOBCAT_FEC_TU_ISA == 3
    (void)sm_buf;
    if constexpr (Ops::width == 64) {
      const __m512i v_low = _mm512_set1_epi8(static_cast<char>(prev.least));
      const __m512i v_mw0 = _mm512_set1_epi32(static_cast<int>(w0_packed));
      const __m512i v_tot = _mm512_set1_epi8(static_cast<char>(tot_u8));
      const __m512i v_vd  = _mm512_load_si512(kAvx512TabU8.deint16);
      const __m512i v_dev = _mm512_load_si512(kAvx512TabU8.q_deint_ev);
      const __m512i v_dod = _mm512_load_si512(kAvx512TabU8.q_deint_od);
      const __m512i v_254 = _mm512_set1_epi8(static_cast<char>(254));
      __m512i best        = _mm512_set1_epi8(-1);
      const U8 * __restrict__ pat = kFixed1024.pattern;
      for (int j = 0; j < 1024; j += 64) {
        const __m512i a  = _mm512_sub_epi8(_mm512_load_si512(src + 2 * j),      v_low);
        const __m512i b  = _mm512_sub_epi8(_mm512_load_si512(src + 2 * j + 64), v_low);
        const __m512i sx = _mm512_shuffle_epi8(a, v_vd);
        const __m512i sy = _mm512_shuffle_epi8(b, v_vd);
        const __m512i e0 = _mm512_permutex2var_epi64(sx, v_dev, sy);
        const __m512i q  = _mm512_shuffle_epi8(v_mw0, _mm512_load_si512(pat + j));
        const __m512i r  = _mm512_sub_epi8(v_tot, q);
        __m512i v0, v1;
        if constexpr (PinnedZero) {
          v0 = _mm512_min_epu8(_mm512_adds_epu8(e0, q), v_254);
          v1 = _mm512_min_epu8(_mm512_adds_epu8(e0, r), v_254);
        } else {
          const __m512i e1 = _mm512_permutex2var_epi64(sx, v_dod, sy);
          v0 = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(e0, q), _mm512_adds_epu8(e1, r)), v_254);
          v1 = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(e0, r), _mm512_adds_epu8(e1, q)), v_254);
        }
        _mm512_store_si512(dst + j,        v0);
        _mm512_store_si512(dst + 1024 + j, v1);
        best = _mm512_min_epu8(best, _mm512_min_epu8(v0, v1));
      }
      return {prev.offset + prev.least, Ops::reduce(best)};
    }
#endif
    fill_step_metric_from_w0(sm_buf, w0_packed, tot_u8);
    if constexpr (PinnedZero) sm_buf.pin = 0;
    return fused_backward_ignore<Ops, true>(2048, kFixed1024.pattern, sm_buf, src, dst, prev);
  }

  template <class Ops>
  BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FAST_U8_STEP_ATTR static Level bwd_visit_1024(
      StepMetric &sm_buf, U32 w0_packed, U8 tot_u8,
      const U8 * __restrict__ src, U8 * __restrict__ dst,
      Level prev, U64 * __restrict__ choice_row) noexcept {
#if BOBCAT_FEC_TU_ISA == 3
    (void)sm_buf;
    if constexpr (Ops::width == 64) {
      const __m512i v_low = _mm512_set1_epi8(static_cast<char>(prev.least));
      const __m512i v_mw0 = _mm512_set1_epi32(static_cast<int>(w0_packed));
      const __m512i v_tot = _mm512_set1_epi8(static_cast<char>(tot_u8));
      const __m512i v_vd  = _mm512_load_si512(kAvx512TabU8.deint16);
      const __m512i v_dev = _mm512_load_si512(kAvx512TabU8.q_deint_ev);
      const __m512i v_dod = _mm512_load_si512(kAvx512TabU8.q_deint_od);
      const __m512i v_254 = _mm512_set1_epi8(static_cast<char>(254));
      __m512i best        = _mm512_set1_epi8(-1);
      const U8 * __restrict__ pat = kFixed1024.pattern;
      for (int j = 0; j < 1024; j += 64) {
        const __m512i a  = _mm512_sub_epi8(_mm512_load_si512(src + 2 * j),      v_low);
        const __m512i b  = _mm512_sub_epi8(_mm512_load_si512(src + 2 * j + 64), v_low);
        const __m512i sx = _mm512_shuffle_epi8(a, v_vd);
        const __m512i sy = _mm512_shuffle_epi8(b, v_vd);
        const __m512i e0 = _mm512_permutex2var_epi64(sx, v_dev, sy);
        const __m512i e1 = _mm512_permutex2var_epi64(sx, v_dod, sy);
        const __m512i q  = _mm512_shuffle_epi8(v_mw0, _mm512_load_si512(pat + j));
        const __m512i r  = _mm512_sub_epi8(v_tot, q);
        const __m512i z0 = _mm512_min_epu8(_mm512_adds_epu8(e0, q), v_254);
        const __m512i o0 = _mm512_min_epu8(_mm512_adds_epu8(e1, r), v_254);
        const __m512i z1 = _mm512_min_epu8(_mm512_adds_epu8(e0, r), v_254);
        const __m512i o1 = _mm512_min_epu8(_mm512_adds_epu8(e1, q), v_254);
        const __m512i v0 = _mm512_min_epu8(z0, o0);
        const __m512i v1 = _mm512_min_epu8(z1, o1);
        const int g      = j >> 6;
        choice_row[g]      = _mm512_cmpgt_epu8_mask(z0, o0);
        choice_row[16 + g] = _mm512_cmpgt_epu8_mask(z1, o1);
        _mm512_store_si512(dst + j,        v0);
        _mm512_store_si512(dst + 1024 + j, v1);
        best = _mm512_min_epu8(best, _mm512_min_epu8(v0, v1));
      }
      return {prev.offset + prev.least, Ops::reduce(best)};
    }
#endif
    fill_step_metric_from_w0(sm_buf, w0_packed, tot_u8);
    MarkVisitor mark{choice_row};
    return backward_visit_step<Ops, MarkVisitor, true, true>(2048, kFixed1024.pattern, sm_buf, src, dst, prev, mark);
  }

  struct alignas(64) BuildL1_1024 {
    alignas(64) U8  beta[2][2048];
    alignas(64) U8  alpha_cur[2048];
    alignas(64) U8  saved[Depth - 1][2048];
    alignas(64) U16 paths[2][2048];
    alignas(64) U64 high[2][32];
    alignas(64) U64 fork_mask[32];
    alignas(64) U64 win_mask[32];
    StepMetric      sm_tmp;
    struct Span { int lo, hi; Level value; };
    Span            stack[Depth];
    int             fold_hist[16];
    Level           cost;
    int             optimum, n, cap, limit, folds;

    U32 read_path(int parity, int pos) const noexcept {
      return static_cast<U32>(paths[parity][pos]) |
             (static_cast<U32>((high[parity][pos >> 6] >> (pos & 63)) & 1ULL) << 16u);
    }

    template <class Ops, bool UnpinnedFast>
    BOBCAT_FEC_AVX512_WIDE_FN __attribute__((noinline)) Level backward_ckpt_tick_1024(
        int t, U32 w0_packed, U8 tot_u8, Level prev, int gate, int origin,
        unsigned col, Event48 * __restrict__ ev_out) noexcept {
      static constexpr unsigned kIdMaskL1 = 1023u;
      U8 * __restrict__ src_mut = beta[(t + 1) & 1];
      U8 * __restrict__ dst     = beta[t & 1];
      const bool do_fk          = (gate >= 0) && (n < cap);
      const U16 col_lo          = static_cast<U16>((col & 63u) << 10u);
      const U64 col_hi          = U64{0} - static_cast<U64>((col >> 6u) & 1u);

      if (do_fk) zero_bytes_u8(fork_mask, sizeof(fork_mask));

      U8 best_u8 = 255u;
#if BOBCAT_FEC_TU_ISA == 3
      if constexpr (Ops::width == 64 && UnpinnedFast) {
        const __m512i v_low  = _mm512_set1_epi8(static_cast<char>(prev.least));
        const __m512i v_mw0  = _mm512_set1_epi32(static_cast<int>(w0_packed));
        const __m512i v_tot  = _mm512_set1_epi8(static_cast<char>(tot_u8));
        const __m512i v_vd   = _mm512_load_si512(kAvx512TabU8.deint16);
        const __m512i v_dev  = _mm512_load_si512(kAvx512TabU8.q_deint_ev);
        const __m512i v_dod  = _mm512_load_si512(kAvx512TabU8.q_deint_od);
        const __m512i v_254  = _mm512_set1_epi8(static_cast<char>(254));
        const __m512i v_gate = _mm512_set1_epi8(static_cast<char>(gate));
        __m512i best         = _mm512_set1_epi8(-1);
        const U8 * __restrict__ pat = kFixed1024.pattern;
        const U8 * __restrict__ ac  = alpha_cur;
        for (int j = 0; j < 1024; j += 64) {
          const __m512i a  = _mm512_sub_epi8(_mm512_load_si512(src_mut + 2 * j),      v_low);
          const __m512i b  = _mm512_sub_epi8(_mm512_load_si512(src_mut + 2 * j + 64), v_low);
          const __m512i sx = _mm512_shuffle_epi8(a, v_vd);
          const __m512i sy = _mm512_shuffle_epi8(b, v_vd);
          const __m512i e0 = _mm512_permutex2var_epi64(sx, v_dev, sy);
          const __m512i e1 = _mm512_permutex2var_epi64(sx, v_dod, sy);
          const __m512i q0 = _mm512_shuffle_epi8(v_mw0, _mm512_load_si512(pat + j));
          const __m512i r0 = _mm512_sub_epi8(v_tot, q0);

          const __m512i z0   = _mm512_min_epu8(_mm512_adds_epu8(e0, q0), v_254);
          const __m512i o0   = _mm512_min_epu8(_mm512_adds_epu8(e1, r0), v_254);
          const __m512i v0   = _mm512_min_epu8(z0, o0);
          const __m512i oth0 = _mm512_max_epu8(z0, o0);
          const int g        = j >> 6;
          win_mask[g]        = _mm512_cmpgt_epu8_mask(z0, o0);
          _mm512_store_si512(dst + j, v0);

          const __m512i z1   = _mm512_min_epu8(_mm512_adds_epu8(e0, r0), v_254);
          const __m512i o1   = _mm512_min_epu8(_mm512_adds_epu8(e1, q0), v_254);
          const __m512i v1   = _mm512_min_epu8(z1, o1);
          const __m512i oth1 = _mm512_max_epu8(z1, o1);
          win_mask[16 + g]   = _mm512_cmpgt_epu8_mask(z1, o1);
          _mm512_store_si512(dst + 1024 + j, v1);
          best = _mm512_min_epu8(best, _mm512_min_epu8(v0, v1));

          if (do_fk) {
            const __m512i jnt0 = _mm512_min_epu8(_mm512_adds_epu8(_mm512_load_si512(ac + j),        oth0), v_254);
            const __m512i jnt1 = _mm512_min_epu8(_mm512_adds_epu8(_mm512_load_si512(ac + 1024 + j), oth1), v_254);
            const U64 fm0 = _mm512_cmple_epu8_mask(jnt0, v_gate);
            const U64 fm1 = _mm512_cmple_epu8_mask(jnt1, v_gate);
            fork_mask[g]      = fm0;
            fork_mask[16 + g] = fm1;
            if ((fm0 | fm1) != 0ULL) {
              interleave_store_128B_avx512(src_mut + 2 * j, oth0, oth1);
            }
          }
        }
        best_u8 = Ops::reduce(best);
      } else
#endif
      {
        const auto v_mw0 = Ops::splat_w0(w0_packed);
        const auto inf   = Ops::splat(255);
        const auto low   = Ops::splat(prev.least);
        const auto total = Ops::splat(tot_u8);
        auto best        = inf;
        BOBCAT_FEC_NOVEC_LOOP
        for (int j = 0; j < 1024; j += Ops::width) {
          const auto a = Ops::minus(Ops::load(src_mut + 2 * j),              low);
          const auto b = Ops::minus(Ops::load(src_mut + 2 * j + Ops::width), low);
          typename Ops::W e0, e1;
          Ops::deinterleave(a, b, e0, e1);
          const auto q0 = Ops::cost_w0(v_mw0, Ops::load(kFixed1024.pattern + j));
          const auto r0 = Ops::minus(total, q0);

          const auto z0   = Ops::add(e0, q0);
          const auto o0   = Ops::add(e1, r0);
          const auto v0   = Ops::least(z0, o0);
          const auto oth0 = Ops::most(z0, o0);
          const U64  w0   = Ops::win(z0, o0);
          best = Ops::least(best, v0);
          Ops::store(dst + j, v0);
          Ops::store_mask(win_mask, j, w0);
          if (do_fk) {
            const auto jnt0 = UnpinnedFast ? Ops::add(Ops::load(alpha_cur + j), oth0)
                                           : Ops::arc(Ops::load(alpha_cur + j), oth0);
            Ops::store_mask(fork_mask, j, Ops::forks(jnt0, gate));
          }

          const auto z1   = Ops::add(e0, r0);
          const auto o1   = Ops::add(e1, q0);
          const auto v1   = Ops::least(z1, o1);
          const auto oth1 = Ops::most(z1, o1);
          const U64  w1   = Ops::win(z1, o1);
          best = Ops::least(best, v1);
          Ops::store(dst + 1024 + j, v1);
          Ops::store_mask(win_mask, 1024 + j, w1);
          if (do_fk) {
            const auto jnt1 = UnpinnedFast ? Ops::add(Ops::load(alpha_cur + 1024 + j), oth1)
                                           : Ops::arc(Ops::load(alpha_cur + 1024 + j), oth1);
            Ops::store_mask(fork_mask, 1024 + j, Ops::forks(jnt1, gate));
            Ops::interleave(src_mut + 2 * j, oth0, oth1);
          }
        }
        best_u8 = Ops::reduce(best);
      }

      U16       * __restrict__ p_dst = paths[t & 1];
      const U16 * __restrict__ p_src = paths[(t + 1) & 1];
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < 1024; j += Ops::width) {
        const U64 w0 = win_mask[j >> 6] >> static_cast<unsigned>(j & 63);
        const U64 w1 = win_mask[16 + (j >> 6)] >> static_cast<unsigned>(j & 63);
        Ops::link16_pair(p_dst + j, p_dst + 1024 + j, p_src + 2 * j, w0, w1, col_lo);
      }
      const U64 * __restrict__ h_src = high[(t + 1) & 1];
      U64       * __restrict__ h_dst = high[t & 1];
#if BOBCAT_FEC_TU_ISA == 3
      {
        const __m512i m0f    = _mm512_set1_epi8(0x0F);
        const __m512i lut_lo = _mm512_broadcast_i32x4(_mm_setr_epi8(
            0x00, 0x01, 0x10, 0x11, 0x02, 0x03, 0x12, 0x13,
            0x20, 0x21, 0x30, 0x31, 0x22, 0x23, 0x32, 0x33));
        const __m512i lut_hi = _mm512_broadcast_i32x4(_mm_setr_epi8(
            0x00, 0x04, 0x40, 0x44, 0x08, 0x0C, 0x48, 0x4C,
            static_cast<char>(0x80), static_cast<char>(0x84), static_cast<char>(0xC0), static_cast<char>(0xC4),
            static_cast<char>(0x88), static_cast<char>(0x8C), static_cast<char>(0xC8), static_cast<char>(0xCC)));
        const __m256i vc = _mm256_set1_epi64x(static_cast<long long>(col_hi));
        for (int g = 0; g < 16; g += 4) {
          const __m256i w0v = _mm256_load_si256(reinterpret_cast<const __m256i *>(win_mask + g));
          const __m256i w1v = _mm256_load_si256(reinterpret_cast<const __m256i *>(win_mask + 16 + g));
          __m256i ev, od_raw;
          deinterleave_bits_64B_avx512(_mm512_load_si512(h_src + 2 * g), m0f, lut_lo, lut_hi, ev, od_raw);
          const __m256i od  = _mm256_xor_si256(od_raw, vc);
          _mm256_store_si256(reinterpret_cast<__m256i *>(h_dst + g),      _mm256_ternarylogic_epi64(ev, od, w0v, 0xD8));
          _mm256_store_si256(reinterpret_cast<__m256i *>(h_dst + 16 + g), _mm256_ternarylogic_epi64(ev, od, w1v, 0xD8));
        }
      }
#else
      for (int g = 0; g < 16; ++g) {
        const U64 a   = h_src[2 * g];
        const U64 b   = h_src[2 * g + 1];
        const U64 ev  = static_cast<U64>(compact_even_bits_u64(a)) |
                        (static_cast<U64>(compact_even_bits_u64(b)) << 32u);
        const U64 od  = (static_cast<U64>(compact_even_bits_u64(a >> 1u)) |
                        (static_cast<U64>(compact_even_bits_u64(b >> 1u)) << 32u)) ^ col_hi;
        const U64 w0  = win_mask[g];
        const U64 w1  = win_mask[16 + g];
        h_dst[g]      = ev ^ ((ev ^ od) & w0);
        h_dst[16 + g] = ev ^ ((ev ^ od) & w1);
      }
#endif

      if (do_fk) {
        const U32 col32 = static_cast<U32>(col_lo) | static_cast<U32>(col_hi & 65536ULL);
        for (int w = 0; w < 32 && n < cap; ++w) {
          U64 fm = fork_mask[w];
          while (fm != 0ULL && n < cap) {
            const int bit_i   = ctz64_u8(fm);
            fm &= (fm - 1ULL);
            const int pos     = (w << 6) + bit_i;
            const bool pick1  = ((win_mask[w] >> bit_i) & 1ULL) != 0ULL;
            const int  p_off  = 2 * (pos & 1023);
            const U32  a      = read_path((t + 1) & 1, p_off);
            const U32  b      = read_path((t + 1) & 1, p_off + 1) ^ col32;
            const U32  normal = pick1 ? b : a;
            const U32  alt    = pick1 ? a : b;
            const int lo_v    = static_cast<int>(dst[pos]);
            const int hi_v    = static_cast<int>(src_mut[p_off + (pos >= 1024 ? 1 : 0)]);
            const int a_v     = static_cast<int>(alpha_cur[pos]);
            const int jnt     = UnpinnedFast
                                    ? mn_i(254, a_v + hi_v)
                                    : ((mx_i(a_v, hi_v) == 255) ? 255 : mn_i(254, a_v + hi_v));
            const int dif7    = static_cast<int>((normal ^ alt) >> 10u) & 127;
            const int sc4     = mn_i(15, mx_i(0, jnt - origin) >> 3);
            const int del7    = mn_i(127, hi_v - lo_v);
            ev_out[++n]       = Event48::make(
                static_cast<U16>(normal & kIdMaskL1),
                static_cast<U16>(alt & kIdMaskL1),
                t, sc4, del7, dif7);
            paths[t & 1][pos] = static_cast<U16>((normal & ~kIdMaskL1) | static_cast<unsigned>(n));
          }
        }
      }
      return {prev.offset + prev.least, best_u8};
    }

    template <class Ops>
    BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN Level advance_1024(
        const CompactObs2_1024 * __restrict__ obs2, int d, int target_hi) noexcept {
      const Span p    = stack[d];
      const int steps = target_hi - p.lo;
      U8 *buf_a       = alpha_cur;
      U8 *buf_b       = beta[(p.hi & 1) ^ 1];
      U8 *start_buf   = (steps & 1) ? buf_b : buf_a;
      if (d == 0) init_alpha(start_buf, 2048);
      else        copy_bytes_u8(start_buf, saved[d - 1], 2048);
      Level lv = p.value;
      U8 *cur  = start_buf;
      U8 *nxt  = (cur == buf_a) ? buf_b : buf_a;
      for (int t = p.lo; t < target_hi; ++t) {
        U32 w0 = 0; U8 tot = 0;
        metric_from_compact(obs2[t], w0, tot);
        fill_step_metric_from_w0(sm_tmp, w0, tot);
        if (t >= 11) {
          lv = forward_step<Ops, false, true,  true>(2048, kFixed1024.pattern, sm_tmp, cur, nxt, lv);
        } else {
          lv = forward_step<Ops, false, false, true>(2048, kFixed1024.pattern, sm_tmp, cur, nxt, lv);
        }
        U8 *tmp = cur; cur = nxt; nxt = tmp;
      }
      return lv;
    }

    BOBCAT_FEC_SCALAR_FN void compact_1024(Event48 * __restrict__ e, int t) noexcept {
      static constexpr unsigned kIdMaskL1 = 1023u;
      zero_bytes_u8(fold_hist, sizeof(fold_hist));
      for (int i = 1; i <= n; ++i) ++fold_hist[e[i].score()];
      int left = cap / 2, threshold = 0;
      while (threshold < 16 && fold_hist[threshold] <= left) left -= fold_hist[threshold++];
      U16 * __restrict__ remap = reinterpret_cast<U16 *>(alpha_cur);
      int write = 0;
      remap[0] = 0;
      for (int i = 1; i <= n; ++i) {
        Event48 a = e[i];
        const U16 nw = remap[a.win_id()];
        const U16 nl = remap[a.lose_id()];
        a.retarget(nw, nl);
        if (a.score() < threshold) {
          e[++write] = a;
          remap[i] = static_cast<U16>(write);
        } else {
          remap[i] = nw;
        }
      }
      U16 * __restrict__ p_cur = paths[t & 1];
      BOBCAT_FEC_NOVEC_LOOP
      for (int i = 0; i < 2048; ++i) {
        const U16 p = p_cur[i];
        p_cur[i] = static_cast<U16>((p & ~kIdMaskL1) | remap[p & kIdMaskL1]);
      }
      n = write;
      if (threshold < 15) limit = mn_i(limit, 8 * threshold - 1);
      ++folds;
    }

    template <class Ops>
    BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) void construct_1024(
        const CompactObs2_1024 * __restrict__ obs2, const C2L1Policy &pol, EventGraph48<Cap> &g) noexcept {
      zero_bytes_u8(beta[530 & 1], 2048);
      zero_bytes_u8(high[519 & 1], sizeof(high[0]));
      zero_bytes_u8(paths[519 & 1], sizeof(paths[0]));
      cost  = {};
      n     = 0;
      folds = 0;
      cap   = mn_i(Cap, pol.max_nodes);
      limit = pol.radius;
      for (int t = 529; t >= 519; --t) {
        U32 w0 = 0; U8 tot = 0;
        metric_from_compact(obs2[t], w0, tot);
        cost = bwd_ignore_1024<Ops, true>(sm_tmp, w0, tot, beta[(t + 1) & 1], beta[t & 1], cost);
      }

      stack[0] = {0, 519, {}};
      for (int d = 0; d >= 0;) {
        Span &p = stack[d];
        if (p.lo + 1 < p.hi && d + 1 < Depth) {
          const int mid = p.lo + kSplits5_1024.at[Depth - d][p.hi - p.lo];
          const Level f = advance_1024<Ops>(obs2, d, mid);
          copy_bytes_u8(saved[d], alpha_cur, 2048);
          stack[d + 1] = {mid, p.hi, f};
          p.hi = mid;
          ++d;
        } else {
          const int t   = p.hi - 1;
          const Level f = advance_1024<Ops>(obs2, d, t);
          U32 w0 = 0; U8 tot = 0;
          metric_from_compact(obs2[t], w0, tot);
          if (t + 1 == 519) {
            const Level l = bwd_ignore_1024<Ops>(sm_tmp, w0, tot, beta[(t + 1) & 1], beta[t & 1], cost);
            int best = 512;
            BOBCAT_FEC_NOVEC_LOOP
            for (int j = 0; j < 2048; ++j) best = mn_i(best, static_cast<int>(alpha_cur[j]) + beta[t & 1][j]);
            optimum = best + f.offset + l.offset;
          }
          int eff_lim = limit;
          if (n >= ((cap * 3) >> 2)) eff_lim = mn_i(limit, (limit * 5) >> 3);
          const int base = optimum - f.offset - cost.offset - cost.least;
          const int gate = (eff_lim >= 0) ? mn_i(253, base + eff_lim) : -1;
          const unsigned col = kFixed1024.at[t].col;
          if (t >= 11) {
            cost = backward_ckpt_tick_1024<Ops, true>(t, w0, tot, cost, gate, base, col, g.e);
          } else {
            cost = backward_ckpt_tick_1024<Ops, false>(t, w0, tot, cost, gate, base, col, g.e);
          }
          if (n * 16 >= 15 * cap && folds < 3 && t > 0) compact_1024(g.e, t);
          if (--p.hi == p.lo) --d;
        }
      }
      const U32 root_p = read_path(0, 0);
      g.n        = n;
      g.root     = static_cast<int>(root_p & 1023u);
      g.syndrome = static_cast<int>((root_p >> 10u) & 127u);
    }
  };

  struct alignas(64) TraceL1_1024 {
    alignas(64) U8  beta[2][2048];
    alignas(64) U8  saved[Anchors][2048];
    alignas(64) U64 choice[Window][32];
    StepMetric      sm_tmp;
    Level           cost[Anchors];
    alignas(64) U32 state32[Lanes];

    template <class Ops>
    BOBCAT_FEC_AVX512_WIDE_FN BOBCAT_FEC_NEON_SCALAR_FN __attribute__((noinline)) void recover_1024(
        const CompactObs2_1024 * __restrict__ obs2, U64 * __restrict__ toggle, int count) noexcept {
      static constexpr int blocks = (512 + Window - 1) / Window;
      static constexpr int span   = ((blocks + Anchors - 1) / Anchors) * Window;
      static constexpr int groups = (512 + span - 1) / span;

      zero_bytes_u8(beta[530 & 1], 2048);
      zero_bytes_u8(state32, sizeof(state32));
      Level lv{};
      int t = 530;
      for (int g = groups - 1; g >= 0; --g) {
        const int hi = mn_i(512, (g + 1) * span);
        while (t > hi) {
          --t;
          U32 w0 = 0; U8 tot = 0;
          metric_from_compact(obs2[t], w0, tot);
          if (t >= 519) {
            lv = bwd_ignore_1024<Ops, true>(sm_tmp, w0, tot, beta[(t + 1) & 1], beta[t & 1], lv);
          } else {
            lv = bwd_ignore_1024<Ops, false>(sm_tmp, w0, tot, beta[(t + 1) & 1], beta[t & 1], lv);
          }
        }
        cost[g] = lv;
        copy_bytes_u8(saved[g], beta[t & 1], 2048);
      }
      for (int lo = 0; lo < 512; lo += Window) {
        const int b   = lo / span;
        const int hi  = mn_i(512, lo + Window);
        const int top = mn_i(512, (b + 1) * span);
        lv = cost[b];
        copy_bytes_u8(beta[top & 1], saved[b], 2048);
        for (int j = top - 1; j >= hi; --j) {
          U32 w0 = 0; U8 tot = 0;
          metric_from_compact(obs2[j], w0, tot);
          lv = bwd_ignore_1024<Ops>(sm_tmp, w0, tot, beta[(j + 1) & 1], beta[j & 1], lv);
        }
        for (int j = hi - 1; j >= lo; --j) {
          U32 w0 = 0; U8 tot = 0;
          metric_from_compact(obs2[j], w0, tot);
          lv = bwd_visit_1024<Ops>(sm_tmp, w0, tot, beta[(j + 1) & 1], beta[j & 1], lv, choice[j - lo]);
        }
#if BOBCAT_FEC_TU_ISA == 3
        const __m512i v_31   = _mm512_set1_epi32(31);
        const __m512i v_2047 = _mm512_set1_epi32(2047);
        const __m512i v_one  = _mm512_set1_epi32(1);
        for (int i = lo; i < hi; ++i) {
          const U64 tog    = toggle[i];
          const int *ch32  = reinterpret_cast<const int *>(choice[i - lo]);
          U64 out_mask     = 0ULL;
          for (int c = 0; c < count; c += 16) {
            const __m512i st  = _mm512_load_si512(state32 + c);
            const __m512i wix = _mm512_srli_epi32(st, 5);
            const __m512i bix = _mm512_and_si512(st, v_31);
            const __m512i gw  = _mm512_i32gather_epi32(wix, ch32, 4);
            const __m512i cb  = _mm512_and_si512(_mm512_srlv_epi32(gw, bix), v_one);
            const __mmask16 tm = static_cast<__mmask16>((tog >> c) & 0xFFFFULL);
            const __mmask16 cm = _mm512_test_epi32_mask(cb, cb) ^ tm;
            const __m512i d   = _mm512_maskz_set1_epi32(cm, 1);
            _mm512_store_si512(state32 + c, _mm512_and_si512(_mm512_or_si512(_mm512_slli_epi32(st, 1), d), v_2047));
            out_mask |= static_cast<U64>(cm) << c;
          }
          if (count < 64) out_mask &= ((U64{1} << count) - 1ULL);
          toggle[i] = out_mask;
        }
#else
        for (int i = lo; i < hi; ++i) {
          const U64 tog = toggle[i];
          U64 out_mask  = 0ULL;
          BOBCAT_FEC_NOVEC_LOOP
          for (int lane = 0; lane < count; ++lane) {
            const int st = static_cast<int>(state32[lane]);
            const int d  = static_cast<int>(test_bit(choice[i - lo], st)) ^
                           static_cast<int>((tog >> lane) & 1ULL);
            out_mask |= static_cast<U64>(d) << lane;
            state32[lane] = static_cast<U32>(((st << 1) | d) & 2047);
          }
          toggle[i] = out_mask;
        }
#endif
      }
    }
  };

  struct CandidatesL1_1024 {
    U64 toggle[512];
    U64 u_cand[16];
    union {
      GraphSearchT<Cap, 16, MaxStack, Event48> search;
      TraceL1_1024                             trace;
    };
  };

  CompactObs2_1024  obs2[530];
  EventGraph48<Cap> graph;
  SeenCacheL1_1024  seen;
  union {
    FanoScratch       fano;
    BuildL1_1024      build;
    CandidatesL1_1024 candidates;
  };

  FixedL1_1024() noexcept {}

  template <class GuardT>
  BOBCAT_FEC_SCALAR_FN void decode_fixed_l1(
      const I8 * __restrict__ rx, const C2L1Policy &pol, GuardT &guard,
      int sum_mag, bool reset_seen = true) noexcept {
    if (guard.stop_stage()) return;
    if (reset_seen) seen.reset();
    if (sum_mag >= 42 * 1024) {
      if (guard.remaining_calls() <= 1) {
        if (try_greedy_direct_u8(kFmt1024, kFixed1024.at, rx, nullptr, nullptr, candidates.u_cand, seen, guard, true)) {
          return;
        }
      } else {
        if (try_fixed_greedy_1024(rx, candidates.u_cand, seen, guard)) return;
      }
      if (guard.stop_stage()) return;
      if (sum_mag >= 72 * 1024 && guard.remaining_calls() >= 2) {
        auto &fs = activate(fano);
        if (try_fano_1963_fast(kFmt1024, kFixed1024.at, rx, nullptr, nullptr, pol.scale, fs, seen, guard)) {
          return;
        }
        if (guard.stop_stage()) return;
      }
    }

    const int eff_scale = mx_i(1, mn_i(pol.scale, 120 * 8 / 127));
    for (int t = 0; t < 530; ++t) {
      const int x0 = static_cast<int>(rx[kFixed1024.idx0[t]] & kFixed1024.mask0[t]);
      const int y0 = static_cast<int>(rx[kFixed1024.idx1[t]] & kFixed1024.mask1[t]);
      const int sx = x0 >> 31;
      const int sy = y0 >> 31;
      const int ax = (x0 ^ sx) - sx;
      const int ay = (y0 ^ sy) - sy;
      const int u0 = (ax * eff_scale + 4) >> 3;
      const int v0 = (ay * eff_scale + 4) >> 3;
      const int ux = (u0 < 60) ? u0 : 60;
      const int uy = (v0 < 60) ? v0 : 60;
      obs2[t].sx = static_cast<I8>((ux ^ sx) - sx);
      obs2[t].sy = static_cast<I8>((uy ^ sy) - sy);
    }

    {
      auto &b = activate(build);
      b.template construct_1024<WideOps>(obs2, pol, graph);
    }

    auto &cand = activate(candidates);
    zero_bytes_u8(cand.toggle, sizeof(cand.toggle));
    const int rem_budget = guard.live_verifier
                               ? static_cast<int>(guard.stage_cap - guard.calls_used)
                               : 1;
    const int max_lanes = mn_i(Lanes, mx_i(0, rem_budget + seen.count));
    if (max_lanes <= 0) return;

    int count = 0;
    {
      auto &srch = activate(cand.search);
      srch.prepare(graph);
      srch.walk(graph, mn_i(125, pol.radius), pol.band, pol.max_steps, [&](const U16 *path, int depth) -> bool {
        for (int i = 0; i < depth && path[i] < 512; ++i) {
          cand.toggle[path[i]] |= (U64{1} << count);
        }
        return (++count >= max_lanes);
      });
    }
    if (count == 0) return;

    {
      auto &tr = activate(cand.trace);
      tr.template recover_1024<WideOps>(obs2, cand.toggle, count);
    }

    for (int lane = 0; lane < count && !guard.stop_stage(); ++lane) {
      zero_bytes_novec(cand.u_cand, 64);
      for (int i = 0; i < 512; ++i) {
        cand.u_cand[i >> 6] |= ((cand.toggle[i] >> lane) & 1ULL) << (i & 63);
      }
      if (seen.contains(cand.u_cand)) continue;
      seen.insert(cand.u_cand);
      if (guard.submit_candidate(cand.u_cand, 512)) return;
    }
  }
};
static_assert(sizeof(FixedL1_1024) + 64 <= 32768, "FixedL1_1024 must fit inside 32 KiB L1 scratch!");

#undef BOBCAT_FEC_NEON_SCALAR_FN
#undef BOBCAT_FEC_AVX512_WIDE_FN
