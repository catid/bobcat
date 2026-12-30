/*
 * Bobcat (BOBCAT_1.0) — Per-TU SIMD Primitives (`fec_simd.inl`)
 * Included strictly inside `namespace { ... }` of each isolated ISA TU (`0` COMDATs!).
 *
 * `BOBCAT_FEC_TU_ISA`:
 *   0 = SCALAR       (pure integer C++20, 0 SIMD registers)
 *   1 = SSSE3        (SSE2 + SSSE3 128-bit only, 0 SSE4.1 / 0 VEX)
 *   2 = AVX2         (AVX2 256-bit + 128-bit VEX, 0 FMA / 0 GFNI / 0 AVX-512)
 *   3 = AVX512       (Skylake-X AVX-512F + BW + VL only, 0 VBMI / 0 DQ / 0 GFNI / 0 BMI2)
 *   4 = NEON_V80     (ARMv8.0-A AdvSIMD `+simd+nocrypto`, 0 Crypto/DotProd/SHA3/SVE/FP)
 *   5 = WASM_SIMD128 (WebAssembly Fixed-Width SIMD128, 0 floats / 0 relaxed SIMD)
 */

#if BOBCAT_FEC_TU_ISA == 3
  #define O14A_ZEN  1
  #define O14A_AVX2 0
  #define O14A_V128 0
#elif BOBCAT_FEC_TU_ISA == 2
  #define O14A_ZEN  0
  #define O14A_AVX2 1
  #define O14A_V128 1
#elif (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 4) || (BOBCAT_FEC_TU_ISA == 5)
  #define O14A_ZEN  0
  #define O14A_AVX2 0
  #define O14A_V128 1
#else
  #define O14A_ZEN  0
  #define O14A_AVX2 0
  #define O14A_V128 0
#endif

namespace wire = ::bobcat::fec::short_wire;
using U8  = uint8_t;
using U16 = uint16_t;
using U32 = uint32_t;
using U64 = uint64_t;
using I8  = int8_t;
using I16 = int16_t;
using I32 = int32_t;

constexpr int mn(int x, int y) noexcept { return x < y ? x : y; }
constexpr int mx(int x, int y) noexcept { return x > y ? x : y; }
constexpr int mag(int v) noexcept { return v < 0 ? -v : v; }
constexpr int clamp_q4_val(int v) noexcept { return v < -127 ? -127 : (v > 127 ? 127 : v); }
constexpr U64 bit(int j) noexcept { return U64(1) << (j & 63); }
constexpr bool test(const U64 *w, int j) noexcept { return (w[j >> 6] & bit(j)) != 0ULL; }
constexpr void flip(U64 *w, int j) noexcept { w[j >> 6] ^= bit(j); }
constexpr U64 low(int i) noexcept { return (i % 64) ? (bit(i) - 1ULL) : ~U64(0); }

inline constexpr uint8_t kFecDeBruijnCtz64[64] = {
     0u,  1u, 48u,  2u, 57u, 49u, 28u,  3u,
    61u, 58u, 50u, 42u, 38u, 29u, 17u,  4u,
    62u, 55u, 59u, 36u, 53u, 51u, 43u, 22u,
    45u, 39u, 33u, 30u, 24u, 18u, 12u,  5u,
    63u, 47u, 56u, 27u, 60u, 41u, 37u, 16u,
    54u, 35u, 52u, 21u, 44u, 32u, 23u, 11u,
    46u, 26u, 40u, 15u, 34u, 20u, 31u, 10u,
    25u, 14u, 19u,  9u, 13u,  8u,  7u,  6u
};

__attribute__((always_inline)) inline int ctz64_nb(uint64_t x) noexcept {
#if (defined(__x86_64__) || defined(_M_X64)) && (defined(__GNUC__) || defined(__clang__))
    uint64_t out;
    __asm__("bsfq %1, %0" : "=r"(out) : "r"(x) : "cc");
    return static_cast<int>(out);
#elif defined(__x86_64__) || defined(_M_X64)
    const uint64_t lsb = x & (uint64_t{0} - x);
    const uint64_t idx = (lsb * 0x03F79D71B4CB0A89ULL) >> 58u;
    return static_cast<int>(kFecDeBruijnCtz64[idx]);
#else
    return __builtin_ctzll(x);
#endif
}

__attribute__((always_inline)) inline int ctz32_nb(uint32_t x) noexcept {
    return ctz64_nb(static_cast<uint64_t>(x));
}

#if ((BOBCAT_FEC_TU_ISA == 3) || (BOBCAT_FEC_TU_ISA == 4)) && defined(__GNUC__) && !defined(__clang__)
  #define BOBCAT_FEC_SCALAR_FN __attribute__((optimize("no-tree-vectorize", "no-tree-slp-vectorize")))
#else
  #define BOBCAT_FEC_SCALAR_FN
#endif

#if defined(__clang__)
  #define BOBCAT_FEC_NOVEC_LOOP _Pragma("clang loop vectorize(disable) interleave(disable) unroll(disable)")
#elif defined(__GNUC__) && (__GNUC__ >= 14)
  #define BOBCAT_FEC_NOVEC_LOOP _Pragma("GCC novector")
#else
  #define BOBCAT_FEC_NOVEC_LOOP
#endif

inline void fill_bytes_novec(void *dst, uint8_t val, size_t n) noexcept {
    auto *p = static_cast<uint8_t *>(dst);
    BOBCAT_FEC_NOVEC_LOOP
    for (size_t i = 0u; i < n; ++i) {
        p[i] = val;
#if defined(__GNUC__) || defined(__clang__)
        __asm__ volatile("" : : "r"(p) : "memory");
#endif
    }
}

inline void zero_bytes_novec(void *dst, size_t n) noexcept {
    fill_bytes_novec(dst, 0u, n);
}

inline void copy_u64_n_novec(U64 *dst, const U64 *src, int n) noexcept {
    BOBCAT_FEC_NOVEC_LOOP
    for (int w = 0; w < n; ++w) {
        dst[w] = src[w];
#if defined(__GNUC__) || defined(__clang__)
        __asm__ volatile("" : : "r"(dst), "r"(src) : "memory");
#endif
    }
}

inline void copy_u64_16_novec(U64 *dst, const U64 *src) noexcept {
    copy_u64_n_novec(dst, src, 16);
}

template <class T>
__attribute__((always_inline)) inline T &use(T &dst) noexcept {
    return dst;
}

template <class T>
__attribute__((always_inline)) inline T &create(void *p) noexcept {
    return *static_cast<T *>(p);
}

#if O14A_V128
namespace v128 {
using B = U8 __attribute__((vector_size(16)));
using S = I8 __attribute__((vector_size(16)));
using W = U16 __attribute__((vector_size(16)));
using D = U32 __attribute__((vector_size(16)));

template <class V = B>
__attribute__((always_inline)) inline V rd(const void *src) noexcept {
    V v;
    __builtin_memcpy(&v, src, sizeof(v));
    return v;
}
template <class V>
__attribute__((always_inline)) inline void wr(void *dst, V x) noexcept {
    __builtin_memcpy(dst, &x, sizeof(x));
}
__attribute__((always_inline)) inline B splat(U8 z) noexcept { return B{} + z; }
__attribute__((always_inline)) inline B low(B x, B y) noexcept {
    return __builtin_shufflevector(x, y, 0,16, 1,17, 2,18, 3,19, 4,20, 5,21, 6,22, 7,23);
}
__attribute__((always_inline)) inline B high(B x, B y) noexcept {
    return __builtin_shufflevector(x, y, 8,24, 9,25, 10,26, 11,27, 12,28, 13,29, 14,30, 15,31);
}
__attribute__((always_inline)) inline B left(B x, B y) noexcept {
    return __builtin_shufflevector(x, y, 0,2,4,6,8,10,12,14, 16,18,20,22,24,26,28,30);
}
__attribute__((always_inline)) inline B right(B x, B y) noexcept {
    return __builtin_shufflevector(x, y, 1,3,5,7,9,11,13,15, 17,19,21,23,25,27,29,31);
}

#if (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 2)
// x86-64 SSSE3 / AVX2 128-bit primitives (pure SSE2 + SSSE3 — ZERO SSE4.1!)
__attribute__((always_inline)) inline B min(B x, B y) noexcept {
    return (B)_mm_min_epu8((__m128i)x, (__m128i)y);
}
__attribute__((always_inline)) inline B max(B x, B y) noexcept {
    return (B)_mm_max_epu8((__m128i)x, (__m128i)y);
}
__attribute__((always_inline)) inline S positive(S x) noexcept {
    __m128i vx = (__m128i)x;
    return (S)_mm_and_si128(vx, _mm_cmpgt_epi8(vx, _mm_setzero_si128()));
}
__attribute__((always_inline)) inline S negative(S x) noexcept {
    __m128i vx = (__m128i)x;
    return (S)_mm_and_si128(vx, _mm_cmpgt_epi8(_mm_setzero_si128(), vx));
}
__attribute__((always_inline)) inline B adds(B x, B y) noexcept {
    return (B)_mm_adds_epu8((__m128i)x, (__m128i)y);
}
__attribute__((always_inline)) inline B subs(B x, B y) noexcept {
    return (B)_mm_subs_epu8((__m128i)x, (__m128i)y);
}
__attribute__((always_inline)) inline S diff(S x, S y) noexcept {
    return (S)_mm_subs_epi8((__m128i)x, (__m128i)y);
}
__attribute__((always_inline)) inline B perm(B x, B j) noexcept {
    return (B)_mm_shuffle_epi8((__m128i)x, (__m128i)j);
}
__attribute__((always_inline)) inline B shr4(B p) noexcept {
    return (B)_mm_and_si128(_mm_srli_epi16((__m128i)p, 4), _mm_set1_epi8(15));
}
__attribute__((always_inline)) inline U16 bits(S x) noexcept {
    return U16(unsigned(_mm_movemask_epi8((__m128i)x)));
}
__attribute__((always_inline)) inline U16 gt_mask_u8(B x, B y) noexcept {
    __m128i vx = (__m128i)x, vy = (__m128i)y;
    return U16(unsigned(~_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_min_epu8(vx, vy), vx))) & 0xFFFFu);
}
__attribute__((always_inline)) inline U16 le_mask_u8(B x, B y) noexcept {
    __m128i vx = (__m128i)x, vy = (__m128i)y;
    return U16(unsigned(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_min_epu8(vx, vy), vx))) & 0xFFFFu);
}
__attribute__((always_inline)) inline B blend_eq_u8(B a_eq, B b_neq, B lhs, B rhs) noexcept {
    __m128i eq = _mm_cmpeq_epi8((__m128i)lhs, (__m128i)rhs);
    return (B)_mm_or_si128(_mm_and_si128(eq, (__m128i)a_eq),
                           _mm_andnot_si128(eq, (__m128i)b_neq));
}
__attribute__((always_inline)) inline U8 hmin(B x) noexcept {
    __m128i v = (__m128i)x;
    v = _mm_min_epu8(v, _mm_srli_si128(v, 8));
    v = _mm_min_epu8(v, _mm_srli_si128(v, 4));
    v = _mm_min_epu8(v, _mm_srli_si128(v, 2));
    v = _mm_min_epu8(v, _mm_srli_si128(v, 1));
    return U8(_mm_cvtsi128_si32(v) & 0xFF);
}
#elif BOBCAT_FEC_TU_ISA == 5
// WebAssembly SIMD128
__attribute__((always_inline)) inline B min(B x, B y) noexcept { return (B)wasm_u8x16_min((v128_t)x, (v128_t)y); }
__attribute__((always_inline)) inline B max(B x, B y) noexcept { return (B)wasm_u8x16_max((v128_t)x, (v128_t)y); }
__attribute__((always_inline)) inline S positive(S x) noexcept {
    return (S)wasm_v128_and((v128_t)x, wasm_i8x16_gt((v128_t)x, wasm_i8x16_splat(0)));
}
__attribute__((always_inline)) inline S negative(S x) noexcept {
    return (S)wasm_v128_and((v128_t)x, wasm_i8x16_lt((v128_t)x, wasm_i8x16_splat(0)));
}
__attribute__((always_inline)) inline B adds(B x, B y) noexcept { return (B)wasm_u8x16_add_sat((v128_t)x, (v128_t)y); }
__attribute__((always_inline)) inline B subs(B x, B y) noexcept { return (B)wasm_u8x16_sub_sat((v128_t)x, (v128_t)y); }
__attribute__((always_inline)) inline S diff(S x, S y) noexcept { return (S)wasm_i8x16_sub_sat((v128_t)x, (v128_t)y); }
__attribute__((always_inline)) inline B perm(B x, B j) noexcept { return (B)wasm_i8x16_swizzle((v128_t)x, (v128_t)j); }
__attribute__((always_inline)) inline B shr4(B p) noexcept {
    return (B)wasm_v128_and(wasm_u16x8_shr((v128_t)p, 4), wasm_i8x16_splat(15));
}
__attribute__((always_inline)) inline U16 bits(S x) noexcept { return U16(wasm_i8x16_bitmask((v128_t)x)); }
__attribute__((always_inline)) inline U16 gt_mask_u8(B x, B y) noexcept {
    return U16(wasm_i8x16_bitmask(wasm_u8x16_gt((v128_t)x, (v128_t)y)));
}
__attribute__((always_inline)) inline U16 le_mask_u8(B x, B y) noexcept {
    return U16(wasm_i8x16_bitmask(wasm_u8x16_le((v128_t)x, (v128_t)y)));
}
__attribute__((always_inline)) inline B blend_eq_u8(B a_eq, B b_neq, B lhs, B rhs) noexcept {
    return (B)wasm_v128_bitselect((v128_t)a_eq, (v128_t)b_neq, wasm_i8x16_eq((v128_t)lhs, (v128_t)rhs));
}
__attribute__((always_inline)) inline U8 hmin(B x) noexcept {
    x = min(x, __builtin_shufflevector(x, x, 8,9,10,11,12,13,14,15, 0,1,2,3,4,5,6,7));
    x = min(x, __builtin_shufflevector(x, x, 4,5,6,7, 0,1,2,3, 12,13,14,15, 8,9,10,11));
    x = min(x, __builtin_shufflevector(x, x, 2,3,0,1, 6,7,4,5, 10,11,8,9, 14,15,12,13));
    return U8(mn(x[0], x[1]));
}
#else
// ARMv8.0-A NEON (`+simd+nocrypto`)
__attribute__((always_inline)) inline B min(B x, B y) noexcept { return vminq_u8(x, y); }
__attribute__((always_inline)) inline B max(B x, B y) noexcept { return vmaxq_u8(x, y); }
__attribute__((always_inline)) inline S positive(S x) noexcept { return (x > 0) ? x : S{}; }
__attribute__((always_inline)) inline S negative(S x) noexcept { return (x < 0) ? x : S{}; }
__attribute__((always_inline)) inline B adds(B x, B y) noexcept { return vqaddq_u8(x, y); }
__attribute__((always_inline)) inline B subs(B x, B y) noexcept { return vqsubq_u8(x, y); }
__attribute__((always_inline)) inline S diff(S x, S y) noexcept { return vqsubq_s8(x, y); }
__attribute__((always_inline)) inline B perm(B x, B j) noexcept { return vqtbl1q_u8(x, j); }
__attribute__((always_inline)) inline B shr4(B p) noexcept { return vshrq_n_u8(p, 4); }
__attribute__((always_inline)) inline U16 bits(S x) noexcept {
    B y = (B)x & B{1,2,4,8,16,32,64,128, 1,2,4,8,16,32,64,128};
    return U16(vaddv_u8(vget_low_u8(y)) + (unsigned(vaddv_u8(vget_high_u8(y))) << 8));
}
__attribute__((always_inline)) inline U16 gt_mask_u8(B x, B y) noexcept { return bits((S)vcgtq_u8(x, y)); }
__attribute__((always_inline)) inline U16 le_mask_u8(B x, B y) noexcept { return bits((S)vcleq_u8(x, y)); }
__attribute__((always_inline)) inline B blend_eq_u8(B a_eq, B b_neq, B lhs, B rhs) noexcept {
    return vbslq_u8(vceqq_u8(lhs, rhs), a_eq, b_neq);
}
__attribute__((always_inline)) inline U8 hmin(B x) noexcept { return vminvq_u8(x); }
#endif

// Even and odd successors occupy neighboring slots. Duplicate each byte of 0x00/0xFF
// sign mask via __builtin_shufflevector (pure SSE2/SSSE3/NEON/WASM — 0 SSE4.1 pmovsx!).
template <int i>
__attribute__((always_inline)) inline void select(U16 *dst, const U16 *src, S m, U16 col) noexcept {
    auto x = rd<W>(src + 2 * i);
    auto y = rd<W>(src + 2 * i + 8);
    auto a = __builtin_shufflevector(x, y, 0,2,4,6,8,10,12,14);
    auto b = __builtin_shufflevector(x, y, 1,3,5,7,9,11,13,15);
    B mb = (B)m;
    B tb = __builtin_shufflevector(mb, mb, i,i, i+1,i+1, i+2,i+2, i+3,i+3, i+4,i+4, i+5,i+5, i+6,i+6, i+7,i+7);
    W t = (W)tb;
    wr(dst + i, a ^ ((a ^ b ^ (W{} + col)) & t));
}

template <int i>
__attribute__((always_inline)) inline void select(U32 *dst, const U32 *src, S m, U32 col) noexcept {
    auto x = rd<D>(src + 2 * i);
    auto y = rd<D>(src + 2 * i + 4);
    auto a = __builtin_shufflevector(x, y, 0,2,4,6);
    auto b = __builtin_shufflevector(x, y, 1,3,5,7);
    B mb = (B)m;
    B tb = __builtin_shufflevector(mb, mb, i,i,i,i, i+1,i+1,i+1,i+1, i+2,i+2,i+2,i+2, i+3,i+3,i+3,i+3);
    D t = (D)tb;
    wr(dst + i, a ^ ((a ^ b ^ (D{} + col)) & t));
}

} // namespace v128
#endif

// Single-pass 6-ISA Q4 LLR clamping (`-128 -> -127`) + magnitude sum + erasure count.
__attribute__((noinline)) inline void sanitize_rx_and_stats(
    const I8 *src, I8 *dst, int n, int &sum_mag_out, int &zero_cnt_out) noexcept {
    int sum_m = 0;
    int z_cnt = 0;
    int j = 0;
#if BOBCAT_FEC_TU_ISA == 3
    const __m512i vmin127 = _mm512_set1_epi8(-127);
    const __m512i vzero   = _mm512_setzero_si512();
    const __m512i vone    = _mm512_set1_epi8(1);
    __m512i vsum_m = vzero;
    __m512i vsum_z = vzero;
    for (; j + 64 <= n; j += 64) {
        const __m512i raw = _mm512_loadu_si512(src + j);
        const __m512i cl  = _mm512_max_epi8(raw, vmin127);
        _mm512_storeu_si512(dst + j, cl);
        vsum_m = _mm512_add_epi64(vsum_m, _mm512_sad_epu8(_mm512_abs_epi8(cl), vzero));
        const __mmask64 zm = _mm512_cmpeq_epi8_mask(cl, vzero);
        vsum_z = _mm512_add_epi64(vsum_z, _mm512_maskz_mov_epi8(zm, vone));
    }
    vsum_z = _mm512_sad_epu8(vsum_z, vzero);
    const __m256i m256 = _mm256_add_epi64(_mm512_castsi512_si256(vsum_m), _mm512_extracti64x4_epi64(vsum_m, 1));
    const __m128i m128 = _mm_add_epi64(_mm256_castsi256_si128(m256), _mm256_extracti128_si256(m256, 1));
    sum_m = static_cast<int>(_mm_cvtsi128_si64(_mm_add_epi64(m128, _mm_srli_si128(m128, 8))));
    const __m256i z256 = _mm256_add_epi64(_mm512_castsi512_si256(vsum_z), _mm512_extracti64x4_epi64(vsum_z, 1));
    const __m128i z128 = _mm_add_epi64(_mm256_castsi256_si128(z256), _mm256_extracti128_si256(z256, 1));
    z_cnt = static_cast<int>(_mm_cvtsi128_si64(_mm_add_epi64(z128, _mm_srli_si128(z128, 8))));
#elif BOBCAT_FEC_TU_ISA == 2
    const __m256i vmin127 = _mm256_set1_epi8(-127);
    const __m256i vzero   = _mm256_setzero_si256();
    __m256i vsum_m = vzero;
    __m256i vsum_z = vzero;
    for (; j + 32 <= n; j += 32) {
        const __m256i raw = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + j));
        const __m256i cl  = _mm256_max_epi8(raw, vmin127);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + j), cl);
        vsum_m = _mm256_add_epi64(vsum_m, _mm256_sad_epu8(_mm256_abs_epi8(cl), vzero));
        const __m256i zb = _mm256_sub_epi8(vzero, _mm256_cmpeq_epi8(cl, vzero));
        vsum_z = _mm256_add_epi64(vsum_z, _mm256_sad_epu8(zb, vzero));
    }
    const __m128i m128 = _mm_add_epi64(_mm256_castsi256_si128(vsum_m), _mm256_extracti128_si256(vsum_m, 1));
    sum_m = static_cast<int>(_mm_cvtsi128_si64(_mm_add_epi64(m128, _mm_srli_si128(m128, 8))));
    const __m128i z128 = _mm_add_epi64(_mm256_castsi256_si128(vsum_z), _mm256_extracti128_si256(vsum_z, 1));
    z_cnt = static_cast<int>(_mm_cvtsi128_si64(_mm_add_epi64(z128, _mm_srli_si128(z128, 8))));
#elif BOBCAT_FEC_TU_ISA == 1
    const __m128i vm128 = _mm_set1_epi8(-128);
    const __m128i vzero = _mm_setzero_si128();
    __m128i vsum_m = vzero;
    __m128i vsum_z = vzero;
    for (; j + 16 <= n; j += 16) {
        const __m128i raw = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + j));
        const __m128i cl  = _mm_sub_epi8(raw, _mm_cmpeq_epi8(raw, vm128));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + j), cl);
        vsum_m = _mm_add_epi64(vsum_m, _mm_sad_epu8(_mm_abs_epi8(cl), vzero));
        const __m128i zb = _mm_sub_epi8(vzero, _mm_cmpeq_epi8(cl, vzero));
        vsum_z = _mm_add_epi64(vsum_z, _mm_sad_epu8(zb, vzero));
    }
    sum_m = static_cast<int>(_mm_cvtsi128_si64(_mm_add_epi64(vsum_m, _mm_srli_si128(vsum_m, 8))));
    z_cnt = static_cast<int>(_mm_cvtsi128_si64(_mm_add_epi64(vsum_z, _mm_srli_si128(vsum_z, 8))));
#elif BOBCAT_FEC_TU_ISA == 4
    const int8x16_t  vmin127 = vdupq_n_s8(-127);
    const uint8x16_t vone    = vdupq_n_u8(1u);
    for (; j + 16 <= n; j += 16) {
        const int8x16_t raw = vld1q_s8(src + j);
        const int8x16_t cl  = vmaxq_s8(raw, vmin127);
        vst1q_s8(dst + j, cl);
        sum_m += static_cast<int>(vaddlvq_u8(vreinterpretq_u8_s8(vabsq_s8(cl))));
        z_cnt += static_cast<int>(vaddlvq_u8(vandq_u8(vceqzq_s8(cl), vone)));
    }
#elif BOBCAT_FEC_TU_ISA == 5
    const v128_t vmin127 = wasm_i8x16_splat(-127);
    const v128_t vzero   = wasm_i8x16_splat(0);
    const v128_t vone    = wasm_i8x16_splat(1);
    v128_t vsum_m = vzero;
    v128_t vsum_z = vzero;
    for (; j + 16 <= n; j += 16) {
        const v128_t raw = wasm_v128_load(src + j);
        const v128_t cl  = wasm_i8x16_max(raw, vmin127);
        wasm_v128_store(dst + j, cl);
        vsum_m = wasm_i32x4_add(vsum_m, wasm_u32x4_extadd_pairwise_u16x8(wasm_u16x8_extadd_pairwise_u8x16(wasm_i8x16_abs(cl))));
        const v128_t zb = wasm_v128_and(wasm_i8x16_eq(cl, vzero), vone);
        vsum_z = wasm_i32x4_add(vsum_z, wasm_u32x4_extadd_pairwise_u16x8(wasm_u16x8_extadd_pairwise_u8x16(zb)));
    }
    sum_m = wasm_i32x4_extract_lane(vsum_m, 0) + wasm_i32x4_extract_lane(vsum_m, 1) +
            wasm_i32x4_extract_lane(vsum_m, 2) + wasm_i32x4_extract_lane(vsum_m, 3);
    z_cnt = wasm_i32x4_extract_lane(vsum_z, 0) + wasm_i32x4_extract_lane(vsum_z, 1) +
            wasm_i32x4_extract_lane(vsum_z, 2) + wasm_i32x4_extract_lane(vsum_z, 3);
#endif
    BOBCAT_FEC_NOVEC_LOOP
    for (; j < n; ++j) {
        const I8 v = src[j];
        const I8 c = (v == static_cast<I8>(-128)) ? static_cast<I8>(-127) : v;
        dst[j] = c;
        sum_m += mag(static_cast<int>(c));
        z_cnt += static_cast<int>(c == 0);
    }
    sum_mag_out  = sum_m;
    zero_cnt_out = z_cnt;
}

// Limit live vector ranges in GCC's x86 release kernels. The 14-row
// sorting network benefits from keeping the loop body compact.
#if defined(BOBCAT_FEC_GCC_X86_RELEASE)
#define BOBCAT_FEC_COMPACT_SORT __attribute__((optimize("Os")))
#define BOBCAT_FEC_LIMIT_UNROLL __attribute__((optimize("O2")))
#else
#define BOBCAT_FEC_COMPACT_SORT
#define BOBCAT_FEC_LIMIT_UNROLL
#endif
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && BOBCAT_FEC_TU_ISA == 1
#define BOBCAT_FEC_SSSE3_LEAF BOBCAT_FEC_LIMIT_UNROLL
#else
#define BOBCAT_FEC_SSSE3_LEAF
#endif
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && BOBCAT_FEC_TU_ISA == 2
#define BOBCAT_FEC_AVX2_OCTAD BOBCAT_FEC_LIMIT_UNROLL
#else
#define BOBCAT_FEC_AVX2_OCTAD
#endif
