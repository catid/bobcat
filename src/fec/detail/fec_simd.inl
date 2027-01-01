// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
// Private per-ISA primitives for channel combining and glare filtering.
constexpr int clamp_q4_val(int v) noexcept { return v < -127 ? -127 : (v > 127 ? 127 : v); }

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

inline void zero_bytes_novec(void *dst, size_t n) noexcept {
    auto *p = static_cast<uint8_t *>(dst);
    BOBCAT_FEC_NOVEC_LOOP
    for (size_t i = 0; i < n; ++i) {
        p[i] = 0;
        __asm__ volatile("" : : "r"(p) : "memory");
    }
}

#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_FEC_TU_ISA != 3
namespace v128 {
using B = uint8_t __attribute__((vector_size(16)));
using S = int8_t __attribute__((vector_size(16)));

inline B rd(const void *src) noexcept {
    B v;
    __builtin_memcpy(&v, src, sizeof(v));
    return v;
}
template <class V>
inline void wr(void *dst, V v) noexcept {
    __builtin_memcpy(dst, &v, sizeof(v));
}
inline B splat(uint8_t z) noexcept { return B{} + z; }

#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2
inline B min(B x, B y) noexcept { return B(_mm_min_epu8(__m128i(x), __m128i(y))); }
inline B max(B x, B y) noexcept { return B(_mm_max_epu8(__m128i(x), __m128i(y))); }
inline B subs(B x, B y) noexcept { return B(_mm_subs_epu8(__m128i(x), __m128i(y))); }
inline B perm(B x, B j) noexcept { return B(_mm_shuffle_epi8(__m128i(x), __m128i(j))); }
#elif BOBCAT_FEC_TU_ISA == 5
inline B min(B x, B y) noexcept { return B(wasm_u8x16_min(v128_t(x), v128_t(y))); }
inline B max(B x, B y) noexcept { return B(wasm_u8x16_max(v128_t(x), v128_t(y))); }
inline B subs(B x, B y) noexcept { return B(wasm_u8x16_sub_sat(v128_t(x), v128_t(y))); }
inline B perm(B x, B j) noexcept { return B(wasm_i8x16_swizzle(v128_t(x), v128_t(j))); }
#else
inline B min(B x, B y) noexcept { return vminq_u8(x, y); }
inline B max(B x, B y) noexcept { return vmaxq_u8(x, y); }
inline B subs(B x, B y) noexcept { return vqsubq_u8(x, y); }
inline B perm(B x, B j) noexcept { return vqtbl1q_u8(x, j); }
#endif
} // namespace v128
#endif

// Limit live vector ranges in the 14-row GCC sorting network.
#if defined(BOBCAT_FEC_GCC_X86_RELEASE)
#define BOBCAT_FEC_COMPACT_SORT __attribute__((optimize("Os")))
#else
#define BOBCAT_FEC_COMPACT_SORT
#endif
