// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#ifdef NDEBUG
#error Assertions required
#endif
#if defined(BOBCAT_HAS_WASM32) && defined(BOBCAT_WASM_ONLY)
#include "fec_freestanding.hpp"
#else
#include <algorithm>
#include <bit>
#include <cassert>
#include <climits>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#endif
#if defined(__SSSE3__)
#include <immintrin.h>
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif
#undef assert
#define assert(x)                                                                                            \
    do {                                                                                                     \
        if (!(x))                                                                                            \
            __builtin_trap();                                                                                \
    } while (0)

static constexpr int first_set64(uint64_t x) {
#if defined(__x86_64__)
    if (!__builtin_is_constant_evaluated()) {
        uint64_t index;
        __asm__("bsfq %1,%0" : "=r"(index) : "r"(x) : "cc");
        return int(index);
    }
#endif
    return __builtin_ctzll(x);
}
static constexpr int first_set32(uint32_t x) {
    return first_set64(x);
}
template <class T> static constexpr T smaller(T a, T b) {
    return a < b ? a : b;
}
template <class T> static constexpr T bounded_max(T a, T b) {
    return a > b ? a : b;
}
#if defined(__SSSE3__) && !defined(__SSE4_1__)
static inline __m128i choose_bytes(__m128i a, __m128i b, __m128i high) {
    auto mask = _mm_cmpgt_epi8(_mm_setzero_si128(), high);
    return _mm_or_si128(_mm_andnot_si128(mask, a), _mm_and_si128(mask, b));
}
static inline __m128i choose_words(__m128i a, __m128i b, int bits) {
    auto positions = _mm_setr_epi16(1, 2, 4, 8, 16, 32, 64, 128);
    return choose_bytes(b, a,
                        _mm_cmpeq_epi16(_mm_and_si128(positions, _mm_set1_epi16(bits)), _mm_setzero_si128()));
}
static inline __m128i smaller_signed(__m128i a, __m128i b) {
    return choose_bytes(a, b, _mm_cmpgt_epi8(a, b));
}
static inline __m128i larger_signed(__m128i a, __m128i b) {
    return choose_bytes(b, a, _mm_cmpgt_epi8(a, b));
}
static inline __m128i widen_signed(__m128i a) {
    return _mm_unpacklo_epi8(a, _mm_cmpgt_epi8(_mm_setzero_si128(), a));
}
static inline __m128i widen_unsigned(__m128i a) {
    return _mm_unpacklo_epi8(a, _mm_setzero_si128());
}
static inline __m128i minimum_word(__m128i a) {
    auto m = [](__m128i x, __m128i y) { return _mm_sub_epi16(x, _mm_subs_epu16(x, y)); };
    a = m(a, _mm_srli_si128(a, 8));
    a = m(a, _mm_srli_si128(a, 4));
    return m(a, _mm_srli_si128(a, 2));
}
#define _mm_blendv_epi8 choose_bytes
#undef _mm_blend_epi16
#define _mm_blend_epi16 choose_words
#define _mm_min_epi8 smaller_signed
#define _mm_max_epi8 larger_signed
#define _mm_cvtepi8_epi16 widen_signed
#define _mm_cvtepu8_epi16 widen_unsigned
#define _mm_minpos_epu16 minimum_word
static inline __m128i pack_unsigned(__m128i x, __m128i y) {
    auto bias = _mm_set1_epi32(32768);
    auto biased = [&](__m128i a) { return _mm_sub_epi32(_mm_andnot_si128(_mm_srai_epi32(a, 31), a), bias); };
    return _mm_xor_si128(_mm_packs_epi32(biased(x), biased(y)), _mm_set1_epi16(-32768));
}
#define _mm_packus_epi32 pack_unsigned
#endif
