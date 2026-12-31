// SPDX-License-Identifier: BSD-3-Clause
// All public bit arrays are little-endian, packed low bit first.
#pragma once
#define QC_HALF_FN inline __attribute__((always_inline))
#define QC_HALF_KERNEL inline __attribute__((noinline))
namespace half_core {
using I = int8_t;
using U = uint8_t;
using W = uint64_t;
constexpr int lanes = BOBCAT_FEC_TU_ISA == 0   ? 1
                      : BOBCAT_FEC_TU_ISA == 3 ? 64
                      : BOBCAT_FEC_TU_ISA == 2 ? 32
                                               : 16;
#if BOBCAT_FEC_TU_ISA == 0
using V = int;
QC_HALF_FN V load(const I *x) { return *x; }
QC_HALF_FN void store(I *x, V v) { *x = I(v); }
QC_HALF_FN V val(int a) { return a; }
#else
using V = I __attribute__((vector_size(lanes)));
QC_HALF_FN V load(const I *x) {
    V v;
    __builtin_memcpy(&v, x, lanes);
    return v;
}
QC_HALF_FN void store(I *x, V v) { __builtin_memcpy(x, &v, lanes); }
QC_HALF_FN V val(int a) { return V{} + I(a); }
#endif
QC_HALF_FN W bits(V x) {
#if BOBCAT_FEC_TU_ISA == 3
    return _mm512_movepi8_mask((__m512i)x);
#elif BOBCAT_FEC_TU_ISA == 2
    return unsigned(_mm256_movemask_epi8((__m256i)x));
#elif BOBCAT_FEC_TU_ISA == 1
    return unsigned(_mm_movemask_epi8((__m128i)x));
#elif BOBCAT_FEC_TU_ISA == 4
    uint8x16_t w = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
    auto v = vandq_u8((uint8x16_t)vshrq_n_s8(x, 7), w);
    return vaddv_u8(vget_low_u8(v)) | unsigned(vaddv_u8(vget_high_u8(v))) << 8;
#elif BOBCAT_FEC_TU_ISA == 5
    return wasm_i8x16_bitmask((v128_t)x);
#else
    return x < 0;
#endif
}
using S = int16_t;
#include "fast.inc"
#include "phi.inc"
constexpr int L = lanes == 1 ? 1 : lanes / 2;
#define PHI_FN inline __attribute__((always_inline))
#if BOBCAT_FEC_TU_ISA == 0
using T = int;
PHI_FN T fill(int x) { return x; }
PHI_FN T get(const S *x) { return *x; }
PHI_FN void put(S *x, T v) { *x = S(v); }
PHI_FN T widen(const I *x) { return *x; }
PHI_FN void pack(I *x, T v) { *x = I(v); }
#else
using T = S __attribute__((vector_size(lanes)));
using Half = I __attribute__((vector_size(L)));
PHI_FN T fill(int x) { return T{} + S(x); }
PHI_FN T get(const S *x) {
    T t;
    __builtin_memcpy(&t, x, lanes);
    return t;
}
PHI_FN void put(S *x, T v) { __builtin_memcpy(x, &v, lanes); }
PHI_FN T widen(const I *x) {
    Half v;
    __builtin_memcpy(&v, x, L);
    return __builtin_convertvector(v, T);
}
PHI_FN void pack(I *x, T v) {
    Half w = __builtin_convertvector(v, Half);
    __builtin_memcpy(x, &w, L);
}
#endif
PHI_FN T mn(T a, T b) { return a < b ? a : b; }
PHI_FN T abs16(T a) { return a < fill(0) ? -a : a; }
PHI_FN T table(const S *data, T id) {
#if BOBCAT_FEC_TU_ISA == 3
    return (T)_mm512_permutex2var_epi16((__m512i)get(data), (__m512i)id, (__m512i)get(data + 32));
#elif BOBCAT_FEC_TU_ISA == 0
    return data[id];
#else
    // Two byte indices per lane (little endian), ranging from 0 to 127.
    using Uns = uint16_t __attribute__((vector_size(lanes)));
    Uns pos = (Uns)id * uint16_t(514) + uint16_t(256);
    auto b = (const uint8_t *)data;
#if BOBCAT_FEC_TU_ISA == 4
    auto p = (uint8x16_t)pos;
    auto a = vqtbl4q_u8(vld1q_u8_x4(b), p);
    auto h = vqtbl4q_u8(vld1q_u8_x4(b + 64), vsubq_u8(p, vdupq_n_u8(64)));
    return (T)(a | h);
#else
    V r = val(0);
#if defined(__GNUC__) && !defined(__clang__)
    _Pragma("GCC unroll 1")
#endif
        for (int k = 0; k < 128; k += 16) {
        V index = (V)pos - val(k);
#if BOBCAT_FEC_TU_ISA == 5
        r |= (V)wasm_i8x16_swizzle(wasm_v128_load(b + k), (v128_t)index);
#else
        // Negative indices and values >=16 set the pshufb kill bit.
        V masked = index > val(15) ? val(-1) : index;
        const uint8_t *pk = b + k;
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(pk));
#endif
        auto block = _mm_loadu_si128((const __m128i *)pk);
#if BOBCAT_FEC_TU_ISA == 2
        r |= (V)_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(block), (__m256i)masked);
#else
        r |= (V)_mm_shuffle_epi8(block, (__m128i)masked);
#endif
#endif
    }
    return (T)r;
#endif
#endif
}
#if defined(__GNUC__) && !defined(__clang__) && BOBCAT_FEC_TU_ISA == 2
__attribute__((noinline)) inline T inv(T t) {
#else
PHI_FN T inv(T t) {
#endif
    T i = mn(mn(t, fill(63)), fill(10) + (t >> 2));
    i = mn(i, mn(fill(21) + (t >> 4), fill(37) + (t >> 6)));
    return table(approx, i);
}
PHI_FN T message(T val, T direction, T previous) {
#if BOBCAT_FEC_TU_ISA == 3
    auto negative = _mm512_movepi16_mask((__m512i)direction);
    auto change = _mm512_movepi16_mask((__m512i)(direction ^ previous)) &
                  _mm512_cmpneq_epi16_mask((__m512i)previous, _mm512_setzero_si512());
    auto w = _mm512_mask_avg_epu16((__m512i)val, change, (__m512i)val, _mm512_setzero_si512());
    return (T)_mm512_mask_sub_epi16(w, negative, _mm512_setzero_si512(), w);
#else
    T neg = direction < fill(0) ? fill(-1) : fill(0);
    T w = (previous ^ neg) < neg ? val - (val >> 1) : val;
    return (w ^ neg) - neg;
#endif
}
#if defined(__clang__)
#define PHI_LOOP _Pragma("clang loop unroll(disable)")
#else
#define PHI_LOOP _Pragma("GCC unroll 1")
#endif
} // namespace half_core
