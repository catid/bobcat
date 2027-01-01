// SPDX-License-Identifier: BSD-3-Clause
// The sum-product bins are the parity integer transfer curve.
#pragma once
#include "osd.hpp"
namespace dense {
#define BOBCAT_THIN_FN inline __attribute__((always_inline))
template <class V> BOBCAT_THIN_FN V vmin(V a, V b) {
    return a < b ? a : b;
}
template <class V> BOBCAT_THIN_FN V vabs(V a) {
    return a < 0 ? -a : a;
}
inline int scalar_back(int t) {
    int i = min(min(t, 63), 10 + (t >> 2));
    i = min(i, min(21 + (t >> 4), 37 + (t >> 6)));
    return top[i] - (t >= cut[i]);
}
#if defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA != 0
#define BOBCAT_THIN_SIMD 1
#else
#define BOBCAT_THIN_SIMD 0
#endif

struct SplitThinTables {
    alignas(16) uint8_t lut_lo[64]{}, lut_hi[16]{}, top_b[64]{}, cut_lo[64]{}, cut_hi[64]{};
    constexpr SplitThinTables() {
        for (int i = 0; i < 64; ++i) {
            lut_lo[i] = static_cast<uint8_t>(lut[i] & 0xFF);
            if (i < 16)
                lut_hi[i] = static_cast<uint8_t>((lut[i] >> 8) & 0xFF);
            top_b[i] = static_cast<uint8_t>(top[i]);
            cut_lo[i] = static_cast<uint8_t>(cut[i] & 0xFF);
            cut_hi[i] = static_cast<uint8_t>((cut[i] >> 8) & 0xFF);
        }
    }
};
inline constexpr SplitThinTables kSplitThin{};

#if defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA == 4
BOBCAT_THIN_FN int16x8_t neon_phi8(int16x8_t q) {
    int16x8_t m = vminq_s16(vabsq_s16(q), vdupq_n_s16(63));
    uint8x8_t u8 = vmovn_u16(vreinterpretq_u16_s16(m));
    uint8x16_t u = vcombine_u8(u8, u8);
    const uint8_t *lt = kSplitThin.lut_lo;
    const uint8_t *lh = kSplitThin.lut_hi;
    __asm__("" : "+r"(lt), "+r"(lh));
    uint8x16_t lo = vqtbl4q_u8(vld1q_u8_x4(lt), u);
    uint8x16_t hi = vqtbl1q_u8(vld1q_u8(lh), u);
    return vreinterpretq_s16_u8(vzip1q_u8(lo, hi));
}
BOBCAT_THIN_FN int16x8_t neon_invphi8(int16x8_t t) {
    int16x8_t i = vminq_s16(t, vdupq_n_s16(63));
    i = vminq_s16(i, vaddq_s16(vdupq_n_s16(10), vshrq_n_s16(t, 2)));
    i = vminq_s16(i, vaddq_s16(vdupq_n_s16(21), vshrq_n_s16(t, 4)));
    i = vminq_s16(i, vaddq_s16(vdupq_n_s16(37), vshrq_n_s16(t, 6)));
    uint8x8_t u8 = vmovn_u16(vreinterpretq_u16_s16(i));
    uint8x16_t u = vcombine_u8(u8, u8);
    const uint8_t *tb = kSplitThin.top_b;
    const uint8_t *ct = kSplitThin.cut_lo;
    const uint8_t *ch = kSplitThin.cut_hi;
    __asm__("" : "+r"(tb), "+r"(ct), "+r"(ch));
    uint8x16_t hb = vqtbl4q_u8(vld1q_u8_x4(tb), u);
    uint8x16_t clo = vqtbl4q_u8(vld1q_u8_x4(ct), u);
    uint8x16_t chi = vqtbl4q_u8(vld1q_u8_x4(ch), u);
    int16x8_t h = vreinterpretq_s16_u8(vzip1q_u8(hb, vdupq_n_u8(0)));
    int16x8_t cutv = vreinterpretq_s16_u8(vzip1q_u8(clo, chi));
    return vaddq_s16(h, vreinterpretq_s16_u16(vcgeq_s16(t, cutv)));
}
#endif

// The branch search also calls these helpers. Its 32-way batch keeps
// many independent scores live, so keep its original indexed loads.
template <bool layer = false, class V> BOBCAT_THIN_FN V tab(const S *l, V a) {
#if !defined(__AVX512BW__)
    if constexpr (!layer) {
        for (unsigned i = 0; i < sizeof(a) / 2; ++i)
            a[i] = l[a[i]];
        return a;
    }
#endif
    if constexpr (sizeof(V) == 2) {
        a[0] = l[a[0]];
        return a;
    }
#ifdef __AVX512BW__
    __m512i idx;
    if constexpr (sizeof(V) == 64)
        idx = (__m512i)a;
    else if constexpr (sizeof(V) == 32)
        idx = _mm512_castsi256_si512((__m256i)a);
    else if constexpr (sizeof(V) == 16)
        idx = _mm512_castsi128_si512((__m128i)a);
    else {
        int64_t t;
        memcpy(&t, &a, 8);
        idx = _mm512_castsi128_si512(_mm_cvtsi64_si128(t));
    }
    auto x = _mm512_permutex2var_epi16(_mm512_loadu_si512(l), idx, _mm512_loadu_si512(l + 32));
    memcpy(&a, &x, sizeof a);
#elif defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA == 4
    const auto *b = reinterpret_cast<const uint8_t *>(l);
    auto look16 = [&](uint16x8_t id) -> int16x8_t {
        uint8x16_t p = vreinterpretq_u8_u16(vaddq_u16(vmulq_n_u16(id, 514u), vdupq_n_u16(256u)));
        return vreinterpretq_s16_u8(
            vorrq_u8(vqtbl4q_u8(vld1q_u8_x4(b), p), vqtbl4q_u8(vld1q_u8_x4(b + 64), vsubq_u8(p, vdupq_n_u8(64)))));
    };
    if constexpr (sizeof(V) == 32) {
        using V16u = uint16_t __attribute__((vector_size(32)));
        uint16x8_t lo = __builtin_shufflevector((V16u)a, (V16u)a, 0, 1, 2, 3, 4, 5, 6, 7);
        uint16x8_t hi = __builtin_shufflevector((V16u)a, (V16u)a, 8, 9, 10, 11, 12, 13, 14, 15);
        int16x8_t rlo = look16(lo), rhi = look16(hi);
        return (V)__builtin_shufflevector(rlo, rhi, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    } else if constexpr (sizeof(V) == 16) {
        return (V)look16(vreinterpretq_u16_s16((int16x8_t)a));
    } else if constexpr (sizeof(V) == 8) {
        uint16x4_t id4 = vreinterpret_u16_s16((int16x4_t)a);
        return (V)vget_low_s16(look16(vcombine_u16(id4, id4)));
    }
#elif defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA == 5
    const auto *b = reinterpret_cast<const uint8_t *>(l);
    if constexpr (sizeof(V) == 32) {
        v128_t lo = wasm_v128_load(reinterpret_cast<const uint8_t *>(&a));
        v128_t hi = wasm_v128_load(reinterpret_cast<const uint8_t *>(&a) + 16);
        v128_t plo = wasm_i16x8_add(wasm_i16x8_mul(lo, wasm_i16x8_splat(514)), wasm_i16x8_splat(256));
        v128_t phi_idx = wasm_i16x8_add(wasm_i16x8_mul(hi, wasm_i16x8_splat(514)), wasm_i16x8_splat(256));
        v128_t rlo = wasm_i8x16_splat(0), rhi = wasm_i8x16_splat(0);
        for (int k = 0; k < 128; k += 16) {
            v128_t tbl = wasm_v128_load(b + k);
            v128_t vk = wasm_i8x16_splat(static_cast<int8_t>(k));
            rlo = wasm_v128_or(rlo, wasm_i8x16_swizzle(tbl, wasm_i8x16_sub(plo, vk)));
            rhi = wasm_v128_or(rhi, wasm_i8x16_swizzle(tbl, wasm_i8x16_sub(phi_idx, vk)));
        }
        wasm_v128_store(reinterpret_cast<uint8_t *>(&a), rlo);
        wasm_v128_store(reinterpret_cast<uint8_t *>(&a) + 16, rhi);
    } else {
        v128_t id = wasm_i8x16_splat(0);
        memcpy(&id, &a, sizeof(V));
        v128_t p = wasm_i16x8_add(wasm_i16x8_mul(id, wasm_i16x8_splat(514)), wasm_i16x8_splat(256));
        v128_t r = wasm_i8x16_splat(0);
        for (int k = 0; k < 128; k += 16) {
            r = wasm_v128_or(r, wasm_i8x16_swizzle(wasm_v128_load(b + k),
                                                   wasm_i8x16_sub(p, wasm_i8x16_splat(static_cast<int8_t>(k)))));
        }
        memcpy(&a, &r, sizeof(V));
    }
#elif defined(BOBCAT_FEC_TU_ISA) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    const auto *b = reinterpret_cast<const uint8_t *>(l);
    __asm__("" : "+r"(b));
#if BOBCAT_FEC_TU_ISA == 2
    if constexpr (sizeof(V) == 32) {
        __m256i id = (__m256i)a;
        __m256i p = _mm256_add_epi16(_mm256_mullo_epi16(id, _mm256_set1_epi16(514)), _mm256_set1_epi16(256));
        __m256i r = _mm256_setzero_si256();
        const __m256i bias = _mm256_set1_epi8(112);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 1
#endif
        for (int k = 0; k < 128; k += 16) {
            __m256i idx = _mm256_sub_epi8(p, _mm256_set1_epi8(static_cast<char>(k)));
            __m256i m = _mm256_adds_epu8(idx, bias);
            __m256i tbl = _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(b + k)));
            r = _mm256_or_si256(r, _mm256_shuffle_epi8(tbl, m));
        }
        return (V)r;
    }
#endif
    const __m128i bias = _mm_set1_epi8(112);
    if constexpr (sizeof(V) == 16) {
        __m128i id = (__m128i)a;
        __m128i p = _mm_add_epi16(_mm_mullo_epi16(id, _mm_set1_epi16(514)), _mm_set1_epi16(256));
        __m128i r = _mm_setzero_si128();
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 1
#endif
        for (int k = 0; k < 128; k += 16) {
            __m128i tbl = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + k));
            __m128i idx = _mm_sub_epi8(p, _mm_set1_epi8(static_cast<char>(k)));
            r = _mm_or_si128(r, _mm_shuffle_epi8(tbl, _mm_adds_epu8(idx, bias)));
        }
        return (V)r;
    } else if constexpr (sizeof(V) == 8) {
        __m128i id = _mm_cvtsi64_si128(__builtin_bit_cast(int64_t, a));
        __m128i p = _mm_add_epi16(_mm_mullo_epi16(id, _mm_set1_epi16(514)), _mm_set1_epi16(256));
        __m128i r = _mm_setzero_si128();
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 1
#endif
        for (int k = 0; k < 128; k += 16) {
            __m128i tbl = _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + k));
            __m128i idx = _mm_sub_epi8(p, _mm_set1_epi8(static_cast<char>(k)));
            r = _mm_or_si128(r, _mm_shuffle_epi8(tbl, _mm_adds_epu8(idx, bias)));
        }
        return __builtin_bit_cast(V, _mm_cvtsi128_si64(r));
    }
#else
    for (unsigned i = 0; i < sizeof(a) / 2; i++)
        a[i] = l[a[i]];
#endif
    return a;
}
template <bool layer = false, class V> BOBCAT_THIN_FN V phi(V a) {
#if defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA == 4
    if constexpr (layer && sizeof(V) == 16)
        return (V)neon_phi8((int16x8_t)a);
    if constexpr (layer && sizeof(V) == 8) {
        int16x4_t a4 = (int16x4_t)a;
        return (V)vget_low_s16(neon_phi8(vcombine_s16(a4, a4)));
    }
#endif
    return tab<layer>(lut, vmin(vabs(a), V{} + 63));
}
template <bool layer = false, class V> BOBCAT_THIN_FN V invphi(V t) {
#ifndef __AVX512BW__
    if constexpr (!layer) {
        for (unsigned i = 0; i < sizeof(V) / sizeof(S); i++)
            t[i] = S(scalar_back(t[i]));
        return t;
    }
#endif
#if !BOBCAT_THIN_SIMD
    for (unsigned i = 0; i < sizeof(V) / sizeof(S); i++)
        t[i] = S(scalar_back(t[i]));
    return t;
#elif defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA == 4
    if constexpr (layer && sizeof(V) == 16)
        return (V)neon_invphi8((int16x8_t)t);
    if constexpr (layer && sizeof(V) == 8) {
        int16x4_t t4 = (int16x4_t)t;
        return (V)vget_low_s16(neon_invphi8(vcombine_s16(t4, t4)));
    }
#endif
    auto i = vmin(vmin(t, V{} + 63), 10 + (t >> 2));
    i = vmin(i, vmin(21 + (t >> 4), 37 + (t >> 6)));
    return tab<layer>(top, i) + (t >= tab<layer>(cut, i));
}
inline void hard(const S *x, B *w, int n) {
    int i = 0;
#ifdef __AVX512BW__
    for (; i + 32 <= n; i += 32) {
        uint32_t mask = _mm512_movepi16_mask(_mm512_loadu_si512(x + i));
        memcpy(w + i / 8, &mask, 4);
    }
#elif defined(BOBCAT_FEC_TU_ISA) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
    for (; i + 16 <= n; i += 16) {
        __m128i lo = _mm_loadu_si128(reinterpret_cast<const __m128i *>(x + i));
        __m128i hi = _mm_loadu_si128(reinterpret_cast<const __m128i *>(x + i + 8));
        uint16_t mask = static_cast<uint16_t>(_mm_movemask_epi8(_mm_packs_epi16(lo, hi)));
        memcpy(w + i / 8, &mask, 2);
    }
#elif defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA == 4
    static constexpr uint16_t kBits[8] = {1, 2, 4, 8, 16, 32, 64, 128};
    const uint16x8_t vb = vld1q_u16(kBits);
    for (; i + 8 <= n; i += 8) {
        uint16x8_t m = vreinterpretq_u16_s16(vshrq_n_s16(vld1q_s16(x + i), 15));
        w[i / 8] = static_cast<B>(vaddvq_u16(vandq_u16(m, vb)));
    }
#elif defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA == 5
    for (; i + 16 <= n; i += 16) {
        uint16_t mask = static_cast<uint16_t>(
            wasm_i8x16_bitmask(wasm_i8x16_narrow_i16x8(wasm_v128_load(x + i), wasm_v128_load(x + i + 8))));
        memcpy(w + i / 8, &mask, 2);
    }
#endif
    for (; i < n; i += 8) {
        int u = 0;
        for (int j = 0; j < 8; j++)
            u |= int(x[i + j] < 0) << j;
        w[i / 8] = B(u);
    }
}
struct RotTables {
    alignas(16) uint8_t r8[8][16]{};
    alignas(32) uint8_t r16[16][32]{};
    constexpr RotTables() {
        for (int s = 0; s < 8; ++s)
            for (int b = 0; b < 16; ++b)
                r8[s][b] = static_cast<uint8_t>((b - 2 * s) & 15);
        for (int s = 0; s < 16; ++s)
            for (int b = 0; b < 32; ++b)
                r16[s][b] = static_cast<uint8_t>((b - 2 * s) & 31);
    }
};
inline constexpr RotTables kRotTables{};

using V4 = S __attribute__((vector_size(8)));
using V8 = S __attribute__((vector_size(16)));
using V16 = S __attribute__((vector_size(32)));
using V32 = S __attribute__((vector_size(64)));
using B4 = I __attribute__((vector_size(4)));
using B8 = I __attribute__((vector_size(8)));
using B16 = I __attribute__((vector_size(16)));
template <int Z> struct Layer {
    using V = std::conditional_t<Z == 4, V4, std::conditional_t<Z == 8, V8, V16>>;
    using ByteVec = std::conditional_t<Z == 4, B4, std::conditional_t<Z == 8, B8, B16>>;
    static BOBCAT_THIN_FN void turn(V &out, const V &input, int k) {
        V a = input;
#if BOBCAT_THIN_SIMD
        if constexpr (Z == 4) {
            uint64_t u = __builtin_bit_cast(uint64_t, a);
            const unsigned sh = static_cast<unsigned>(k & 3) * 16u;
            if (sh)
                u = (u << sh) | (u >> (64u - sh));
            out = __builtin_bit_cast(V, u);
            return;
        }
        if constexpr (Z == 8) {
            const uint8_t *m = kRotTables.r8[k & 7];
#if BOBCAT_FEC_TU_ISA == 4
            out = (V)vqtbl1q_u8((uint8x16_t)a, vld1q_u8(m));
            return;
#elif BOBCAT_FEC_TU_ISA == 5
            out = (V)wasm_i8x16_swizzle((v128_t)a, wasm_v128_load(m));
            return;
#else
            out = (V)_mm_shuffle_epi8((__m128i)a, _mm_load_si128(reinterpret_cast<const __m128i *>(m)));
            return;
#endif
        }
        if constexpr (Z == 16) {
#if defined(__AVX512BW__) && defined(__AVX512VL__)
            auto r = _mm256_setr_epi16(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
            out = (V)_mm256_permutexvar_epi16(_mm256_sub_epi16(r, _mm256_set1_epi16(k)), (__m256i)a);
            return;
#elif BOBCAT_FEC_TU_ISA == 5
            const uint8_t *m = kRotTables.r16[k & 15];
            v128_t alo = wasm_v128_load(reinterpret_cast<const uint8_t *>(&a));
            v128_t ahi = wasm_v128_load(reinterpret_cast<const uint8_t *>(&a) + 16);
            v128_t m0 = wasm_v128_load(m), m1 = wasm_v128_load(m + 16), c16 = wasm_i8x16_splat(16);
            v128_t rlo = wasm_v128_or(wasm_i8x16_swizzle(alo, m0), wasm_i8x16_swizzle(ahi, wasm_i8x16_sub(m0, c16)));
            v128_t rhi = wasm_v128_or(wasm_i8x16_swizzle(alo, m1), wasm_i8x16_swizzle(ahi, wasm_i8x16_sub(m1, c16)));
            wasm_v128_store(reinterpret_cast<uint8_t *>(&a), rlo);
            wasm_v128_store(reinterpret_cast<uint8_t *>(&a) + 16, rhi);
            out = a;
            return;
#elif BOBCAT_FEC_TU_ISA == 2
            const uint8_t *m = kRotTables.r16[k & 15];
            __m256i mv = _mm256_load_si256(reinterpret_cast<const __m256i *>(m));
            __m256i blo = _mm256_permute4x64_epi64((__m256i)a, 0x44);
            __m256i bhi = _mm256_permute4x64_epi64((__m256i)a, 0xEE);
            __m256i mlo = _mm256_or_si256(mv, _mm256_cmpgt_epi8(mv, _mm256_set1_epi8(15)));
            __m256i mhi = _mm256_sub_epi8(mv, _mm256_set1_epi8(16));
            out = (V)_mm256_or_si256(_mm256_shuffle_epi8(blo, mlo), _mm256_shuffle_epi8(bhi, mhi));
            return;
#endif
        }
#endif
        V b{};
        for (int i = 0; i < Z; i++)
            b[i] = a[(i - k) & (Z - 1)];
        out = b;
    }
    Id edge[24576 / Z], start[17];
    constexpr void prepare(const Shape &s) {
        if (!s.z)
            return;
        // Count and scatter once per orbit, retaining column order.
        Id cursor[16]{};
        auto a = s.graph;
        for (int i = 0; i < s.n; i += Z)
            for (int d = *a++; d--;)
                ++cursor[*a++ / Z];
        int cnt = 0;
        for (int row = 0; row < 16; ++row) {
            start[row] = Id(cnt);
            cnt += cursor[row];
            cursor[row] = start[row];
        }
        assert(cnt <= 24576 / Z);
        start[16] = Id(cnt);
        a = s.graph;
        for (int i = 0; i < s.n; i += Z)
            for (int d = *a++; d--;) {
                int v = *a++;
                edge[cursor[v / Z]++] = Id(i + (v & (Z - 1)));
            }
    }
    // The sum-product back transfer is bounded by 63, and convex damping
    // preserves this range, so compact mode stores signed byte extrinsics.
    template <bool packed> struct Storage {
        using Message = std::conditional_t<packed, ByteVec, V>;
        Message msg[(packed ? 20416 : 24576) / Z];
        V x[4096 / Z], avg[packed ? 1 : 4096 / Z];
        void init(const Layer &g, const I *q, int n, int gain) {
            memset(msg, 0, g.start[16] * sizeof(Message));
            if constexpr (!packed)
                memset(avg, 0, n * 2);
            for (int i = 0; i < n; ++i)
                x[i / Z][i % Z] = S((gain * q[i] + 16 - (q[i] < 0)) >> 5);
        }
        template <bool ms>
#if defined(__aarch64__) && defined(__GNUC__) && !defined(__clang__)
        __attribute__((optimize("no-schedule-insns")))
#elif defined(BOBCAT_FEC_GCC_X86_RELEASE) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
        __attribute__((optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting", "no-tree-pre", "no-gcse")))
#endif
        __attribute__((noinline)) void sweep(const Layer &g, int damp, int scale) {
#if !BOBCAT_THIN_SIMD
            // Disjoint rows allow a scalar walk in check order. This avoids
            // decomposing every lane permutation into several temporary vectors.
            for (int r = 0; r < 16; r++)
                for (int l = 0; l < Z; l++) {
                    int sign = 0, small = 2047, second = 2047, sum = 0;
                    for (int j = g.start[r]; j < g.start[r + 1]; j++) {
                        int e = g.edge[j], t = (l - e) & (Z - 1);
                        int v = x[e / Z][t] - msg[j][t];
                        sign ^= v;
                        if constexpr (ms) {
                            second = min(second, max(small, mag(v)));
                            small = min(small, mag(v));
                        } else
                            sum = min(16384, sum + lut[min(63, mag(v))]);
                    }
                    for (int j = g.start[r]; j < g.start[r + 1]; j++) {
                        int e = g.edge[j], t = (l - e) & (Z - 1);
                        int previous = msg[j][t], v = x[e / Z][t] - previous;
                        int a = ms ? ((min(mag(v) == small ? second : small, 96) * scale + 8) >> 4)
                                   : scalar_back(sum - lut[min(63, mag(v))]);
                        int diff = ((sign ^ v) < 0 ? -a : a) - previous;
                        int nm = previous + ((diff * damp + 8 - (diff < 0)) >> 4);
                        msg[j][t] = static_cast<std::conditional_t<packed, I, S>>(nm);
                        x[e / Z][t] = S(v + nm);
                    }
                }
#else
#if BOBCAT_FEC_TU_ISA == 4
            if constexpr (Z == 16) {
                // Process the two halves of a full-width row in native NEON registers.
                auto message = [](const Message &m, int lane) {
                    if constexpr (packed)
                        return vmovl_s8(vld1_s8(reinterpret_cast<const I *>(&m) + lane));
                    else
                        return vld1q_s16(reinterpret_cast<const S *>(&m) + lane);
                };
                auto store = [](Message &m, int lane, int16x8_t v) {
                    if constexpr (packed)
                        vst1_s8(reinterpret_cast<I *>(&m) + lane, vmovn_s16(v));
                    else
                        vst1q_s16(reinterpret_cast<S *>(&m) + lane, v);
                };
                const S s_scale = static_cast<S>(scale);
                const S s_damp = static_cast<S>(damp);
                for (int r = 0; r < 16; r++) {
                    int16x8_t sign0 = vdupq_n_s16(0), sign1 = vdupq_n_s16(0);
                    int16x8_t small0 = vdupq_n_s16(2047), small1 = vdupq_n_s16(2047);
                    int16x8_t sec0 = vdupq_n_s16(2047), sec1 = vdupq_n_s16(2047);
                    int16x8_t sum0 = vdupq_n_s16(0), sum1 = vdupq_n_s16(0);
                    const int end = g.start[r + 1];
                    for (int j = g.start[r]; j < end; j++) {
                        int e = g.edge[j];
                        const S *xp = reinterpret_cast<const S *>(&x[e / 16]);
                        uint8x16_t alo = vreinterpretq_u8_s16(vsubq_s16(vld1q_s16(xp), message(msg[j], 0)));
                        uint8x16_t ahi = vreinterpretq_u8_s16(vsubq_s16(vld1q_s16(xp + 8), message(msg[j], 8)));
                        const uint8_t *m = kRotTables.r16[e & 15];
                        uint8x16_t m0 = vld1q_u8(m);
                        int16x8_t u0 = vreinterpretq_s16_u8(
                            vorrq_u8(vqtbl1q_u8(alo, m0), vqtbl1q_u8(ahi, vsubq_u8(m0, vdupq_n_u8(16)))));
                        sign0 = veorq_s16(sign0, u0);
                        if constexpr (ms) {
                            int16x8_t a0 = vabsq_s16(u0);
                            sec0 = vminq_s16(sec0, vmaxq_s16(a0, small0));
                            small0 = vminq_s16(small0, a0);
                        } else {
                            sum0 = vminq_s16(vaddq_s16(sum0, neon_phi8(u0)), vdupq_n_s16(16384));
                        }
                        uint8x16_t m1 = vld1q_u8(m + 16);
                        int16x8_t u1 = vreinterpretq_s16_u8(
                            vorrq_u8(vqtbl1q_u8(alo, m1), vqtbl1q_u8(ahi, vsubq_u8(m1, vdupq_n_u8(16)))));
                        sign1 = veorq_s16(sign1, u1);
                        if constexpr (ms) {
                            int16x8_t a1 = vabsq_s16(u1);
                            sec1 = vminq_s16(sec1, vmaxq_s16(a1, small1));
                            small1 = vminq_s16(small1, a1);
                        } else {
                            sum1 = vminq_s16(vaddq_s16(sum1, neon_phi8(u1)), vdupq_n_s16(16384));
                        }
                    }
                    for (int j = g.start[r]; j < end; j++) {
                        int e = g.edge[j];
                        S *xp = reinterpret_cast<S *>(&x[e / 16]);
                        uint8x16_t ub0 = vreinterpretq_u8_s16(vsubq_s16(vld1q_s16(xp), message(msg[j], 0)));
                        uint8x16_t ub1 = vreinterpretq_u8_s16(vsubq_s16(vld1q_s16(xp + 8), message(msg[j], 8)));
                        const uint8_t *mf = kRotTables.r16[e & 15];
                        uint8x16_t mf0 = vld1q_u8(mf);
                        int16x8_t v0 = vreinterpretq_s16_u8(
                            vorrq_u8(vqtbl1q_u8(ub0, mf0), vqtbl1q_u8(ub1, vsubq_u8(mf0, vdupq_n_u8(16)))));
                        int16x8_t a0;
                        if constexpr (ms) {
                            a0 = vminq_s16(vbslq_s16(vceqq_s16(vabsq_s16(v0), small0), sec0, small0), vdupq_n_s16(96));
                            a0 = vshrq_n_s16(vaddq_s16(vmulq_n_s16(a0, s_scale), vdupq_n_s16(8)), 4);
                        } else {
                            a0 = neon_invphi8(vsubq_s16(sum0, neon_phi8(v0)));
                        }
                        int16x8_t sg0 = vshrq_n_s16(veorq_s16(sign0, v0), 15);
                        uint8x16_t sb0 = vreinterpretq_u8_s16(vsubq_s16(veorq_s16(a0, sg0), sg0));
                        __asm__ volatile("" : "+w"(sb0));

                        uint8x16_t mf1 = vld1q_u8(mf + 16);
                        int16x8_t v1 = vreinterpretq_s16_u8(
                            vorrq_u8(vqtbl1q_u8(ub0, mf1), vqtbl1q_u8(ub1, vsubq_u8(mf1, vdupq_n_u8(16)))));
                        int16x8_t a1;
                        if constexpr (ms) {
                            a1 = vminq_s16(vbslq_s16(vceqq_s16(vabsq_s16(v1), small1), sec1, small1), vdupq_n_s16(96));
                            a1 = vshrq_n_s16(vaddq_s16(vmulq_n_s16(a1, s_scale), vdupq_n_s16(8)), 4);
                        } else {
                            a1 = neon_invphi8(vsubq_s16(sum1, neon_phi8(v1)));
                        }
                        int16x8_t sg1 = vshrq_n_s16(veorq_s16(sign1, v1), 15);
                        uint8x16_t sb1 = vreinterpretq_u8_s16(vsubq_s16(veorq_s16(a1, sg1), sg1));
                        __asm__ volatile("" : "+w"(sb1));

                        const uint8_t *mb = kRotTables.r16[(-e) & 15];
                        uint8x16_t mb0 = vld1q_u8(mb), mb1 = vld1q_u8(mb + 16);
                        int16x8_t r0 = vreinterpretq_s16_u8(
                            vorrq_u8(vqtbl1q_u8(sb0, mb0), vqtbl1q_u8(sb1, vsubq_u8(mb0, vdupq_n_u8(16)))));
                        int16x8_t r1 = vreinterpretq_s16_u8(
                            vorrq_u8(vqtbl1q_u8(sb0, mb1), vqtbl1q_u8(sb1, vsubq_u8(mb1, vdupq_n_u8(16)))));
                        int16x8_t p0 = message(msg[j], 0), x0 = vld1q_s16(xp);
                        int16x8_t df0 = vsubq_s16(r0, p0);
                        int16x8_t nm0 = vaddq_s16(
                            p0, vshrq_n_s16(vaddq_s16(vaddq_s16(vmulq_n_s16(df0, s_damp), vdupq_n_s16(8)), vshrq_n_s16(df0, 15)), 4));
                        store(msg[j], 0, nm0);
                        vst1q_s16(xp, vaddq_s16(vsubq_s16(x0, p0), nm0));

                        int16x8_t p1 = message(msg[j], 8), x1 = vld1q_s16(xp + 8);
                        int16x8_t df1 = vsubq_s16(r1, p1);
                        int16x8_t nm1 = vaddq_s16(
                            p1, vshrq_n_s16(vaddq_s16(vaddq_s16(vmulq_n_s16(df1, s_damp), vdupq_n_s16(8)), vshrq_n_s16(df1, 15)), 4));
                        store(msg[j], 8, nm1);
                        vst1q_s16(xp + 8, vaddq_s16(vsubq_s16(x1, p1), nm1));
                    }
                }
            } else
#elif BOBCAT_FEC_TU_ISA == 1
            if constexpr (Z == 16) {
                // Each half of a check row fits in a native register. Mirror
                // the totals so the inverse rotation is one unaligned load.
                using HalfMsg = std::conditional_t<packed, B8, V8>;
                auto load = [](const auto &row, int lane) {
                    using Half = std::conditional_t<sizeof(row) == 16, B8, V8>;
                    Half h;
                    memcpy(&h, reinterpret_cast<const B *>(&row) + lane * sizeof(Half) / 8, sizeof h);
                    return __builtin_convertvector(h, V8);
                };
                auto rotate = [](V8 lo, V8 hi, const B *m) {
                    __m128i idx = _mm_load_si128(reinterpret_cast<const __m128i *>(m));
                    return (V8)_mm_or_si128(
                        _mm_shuffle_epi8((__m128i)lo, _mm_adds_epu8(idx, _mm_set1_epi8(112))),
                        _mm_shuffle_epi8((__m128i)hi, _mm_sub_epi8(idx, _mm_set1_epi8(16))));
                };
                for (int r = 0; r < 16; ++r) {
                    const int end = g.start[r + 1];
                    alignas(16) S signs[32], totals[32], next[ms ? 32 : 1];
                    for (int lane : {0, 8}) {
                        V8 sign{}, total = V8{} + S(ms ? 2047 : 0), second = total;
                        for (int j = g.start[r]; j < end; ++j) {
                            int e = g.edge[j];
                            V8 lo = load(x[e / 16], 0) - load(msg[j], 0);
                            V8 hi = load(x[e / 16], 8) - load(msg[j], 8);
                            V8 u = rotate(lo, hi, kRotTables.r16[e & 15] + 2 * lane);
                            sign ^= u;
                            if constexpr (ms) {
                                V8 a = vabs(u);
                                second = vmin(second, a > total ? a : total);
                                total = vmin(total, a);
                            } else
                                total = vmin(total + phi<true>(u), V8{} + 16384);
                        }
                        for (int offset : {lane, lane + 16}) {
                            memcpy(signs + offset, &sign, sizeof sign);
                            memcpy(totals + offset, &total, sizeof total);
                            if constexpr (ms)
                                memcpy(next + offset, &second, sizeof second);
                        }
                    }
                    for (int j = g.start[r]; j < end; ++j) {
                        int e = g.edge[j];
                        for (int lane : {0, 8}) {
                            const int offset = (e + lane) & 15;
                            V8 previous = load(msg[j], lane), u = load(x[e / 16], lane) - previous;
                            V8 total, sign, a;
                            memcpy(&total, totals + offset, sizeof total);
                            if constexpr (ms) {
                                V8 second;
                                memcpy(&second, next + offset, sizeof second);
                                a = vmin(vabs(u) == total ? second : total, V8{} + 96);
                                a = (a * S(scale) + 8) >> 4;
                            } else
                                a = invphi<true>(total - phi<true>(u));
                            memcpy(&sign, signs + offset, sizeof sign);
                            V8 sg = (sign ^ u) >> 15;
                            V8 diff = ((a ^ sg) - sg) - previous;
                            V8 nm = previous + ((diff * S(damp) + 8 + (diff >> 15)) >> 4);
                            HalfMsg h = __builtin_convertvector(nm, HalfMsg);
                            V8 value = u + nm;
                            memcpy(reinterpret_cast<B *>(&msg[j]) + lane * sizeof(h) / 8, &h, sizeof h);
                            memcpy(reinterpret_cast<B *>(&x[e / 16]) + 2 * lane, &value, sizeof value);
                        }
                    }
                }
            } else
#endif
            for (int r = 0; r < 16; r++) {
                V sign{}, small = V{} + 2047, second = small, sum{};
                const int end = g.start[r + 1];
                for (int j = g.start[r]; j < end; j++) {
                    int e = g.edge[j];
                    V u;
                    turn(u, x[e / Z] - __builtin_convertvector(msg[j], V), e);
                    sign ^= u;
                    if constexpr (ms) {
                        V a = u < 0 ? -u : u;
                        V hi = a > small ? a : small;
                        second = second < hi ? second : hi;
                        small = small < a ? small : a;
                    } else {
                        sum += phi<true>(u);
                        sum = sum < 16384 ? sum : V{} + 16384;
                    }
                }
                for (int j = g.start[r]; j < end; j++) {
                    int e = g.edge[j];
                    V previous = __builtin_convertvector(msg[j], V), u = x[e / Z] - previous;
                    V v;
                    turn(v, u, e);
                    V a;
                    if constexpr (ms) {
                        a = (v < 0 ? -v : v) == small ? second : small;
                        a = a < 96 ? a : V{} + 96;
                        a = (a * S(scale) + 8) >> 4;
                    } else {
                        a = invphi<true>(sum - phi<true>(v));
                    }
                    V sg = (sign ^ v) >> 15;
                    V diff;
                    turn(diff, (a ^ sg) - sg, -e);
                    diff -= previous;
                    V nm = previous + ((diff * S(damp) + 8 + (diff >> 15)) >> 4);
                    msg[j] = __builtin_convertvector(nm, Message);
                    x[e / Z] = u + nm;
                }
            }
#endif
        }
        template <int W>
        __attribute__((noinline)) int run(const Layer &g, const Code<W> &code, const I *q, B *word, S *post,
                                          int it, int gain, int damp, int scale) {
            int n = code.s.n;
            init(g, q, n, gain);
            for (int i = 1; i <= it; ++i) {
                if (scale)
                    sweep<true>(g, damp, scale);
                else
                    sweep<false>(g, damp, scale);
                if constexpr (!packed) {
                    if (i <= 28)
                        for (int k = 0; k < n / Z; k++)
                            avg[k] += x[k];
                }
                if (i % 2 == 0 || i == it) {
                    hard((const S *)x, word, n);
                    if (code.syndrome(word).zero())
                        return i;
                }
            }
            if constexpr (!packed) {
                for (int i = 0; i < n; i++)
                    post[i] = S(int(avg[i / Z][i % Z]) * 8 / min(28, it));
            }
            return 0;
        }
    };
    using State = Storage<false>;
    using Packed = Storage<true>;
};

template <int index>
inline constexpr auto compact_layer = [] {
    constexpr auto s = shapes[index];
    Layer<s.z> layer{};
    layer.prepare(s);
    return layer;
}();

template <int index> __attribute__((noinline)) bool compact_bp(const I *q, B *word, B *arena, int tier) {
    constexpr auto s = shapes[index];
    using State = typename Layer<s.z>::Packed;
    constexpr auto &layer = compact_layer<index>;
    static_assert(sizeof(State) <= 32768 - 4096 && layer.start[16] * s.z <= 20416);
    auto &w = *activate<State>(arena);
    Code<s.p / 64> code{s, true, nullptr};
    const int it = 8 * (tier + 1);
    if (w.run(layer, code, q, word, nullptr, it, 32, 14, 0))
        return true;
    if (tier >= 2 && w.run(layer, code, q, word, nullptr, it, 23, 10, 0))
        return true;
    auto *post = reinterpret_cast<I *>(arena + 32768 - 4096);
    for (int i = 0; i < s.n; ++i)
        post[i] = I(std::clamp(int(w.x[i / s.z][i % s.z]), -127, 127));
    return false;
}
} // namespace dense

#undef BOBCAT_THIN_FN
#undef BOBCAT_THIN_SIMD
