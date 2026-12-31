// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_FEC_TU_ISA != 3
namespace phi16 {
using I = int8_t;
using U = uint8_t;
using S = int16_t;
using Bytes = U __attribute__((vector_size(16)));

// Collect one sign per 16-bit sample, including on the byte-mask ISAs.
#if BOBCAT_FEC_TU_ISA == 2
template <class T> inline unsigned signs(T input) {
    auto v = (__m256i)input;
    auto pair = _mm_packs_epi16(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
    return unsigned(_mm_movemask_epi8(pair));
}
#elif BOBCAT_FEC_TU_ISA == 1
template <class T> inline unsigned signs(T input) {
    auto v = (__m128i)input;
    return unsigned(_mm_movemask_epi8(_mm_packs_epi16(v, _mm_setzero_si128())));
}
#elif BOBCAT_FEC_TU_ISA == 4
inline unsigned signs(int16x8_t v) {
    const uint16x8_t weights = {1, 2, 4, 8, 16, 32, 64, 128};
    return vaddvq_u16(vandq_u16(vcltq_s16(v, vdupq_n_s16(0)), weights));
}
#else
template <class T> inline unsigned signs(T v) { return wasm_i16x8_bitmask((v128_t)v); }
#endif
#include "half/phi.inc"
#include "half/fast.inc"

// All forward values from index 12 on fit in a byte. The two inverse
// maps fit entirely in bytes, but the exact thresholds need both halves.
struct Tables {
    alignas(64) U lo[64], hi[16], fast[64], exact[64], lower[64], upper[64];
    constexpr Tables() {
        for (int i = 0; i < 64; ++i) {
            lo[i] = U(lut[i]);
            if (i < 16)
                hi[i] = U(lut[i] >> 8);
            fast[i] = U(approx[i]);
            exact[i] = U(top[i]);
            lower[i] = U(cut[i]);
            upper[i] = U(cut[i] >> 8);
        }
    }
};
inline constexpr Tables maps{};

// Zip low and high bytes directly in the vector register file.
#if BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 5
#if BOBCAT_FEC_TU_ISA == 4
inline __attribute__((always_inline)) uint8x16_t tbl64_neon(const U *data, uint8x16_t id) {
    const U *p = data;
#if defined(__GNUC__) && !defined(__clang__)
    asm("" : "+r"(p));
#endif
    return vqtbl4q_u8(vld1q_u8_x4(p), id);
}
inline __attribute__((always_inline)) uint8x16_t tbl16_neon(const U *data, uint8x16_t id) {
    const U *p = data;
#if defined(__GNUC__) && !defined(__clang__)
    asm("" : "+r"(p));
#endif
    return vqtbl1q_u8(vld1q_u8(p), id);
}
inline __attribute__((always_inline)) int16x8_t idx8_neon(int16x8_t t) {
    int16x8_t a = vminq_s16(t, vdupq_n_s16(63));
    a = vminq_s16(a, vaddq_s16(vdupq_n_s16(10), vshrq_n_s16(t, 2)));
    a = vminq_s16(a, vaddq_s16(vdupq_n_s16(21), vshrq_n_s16(t, 4)));
    return vminq_s16(a, vaddq_s16(vdupq_n_s16(37), vshrq_n_s16(t, 6)));
}
#elif BOBCAT_FEC_TU_ISA == 5
inline __attribute__((always_inline)) v128_t tbl64_wasm(const U *tbl, v128_t u) {
    v128_t r0 = wasm_i8x16_swizzle(wasm_v128_load(tbl), u);
    v128_t r1 = wasm_i8x16_swizzle(wasm_v128_load(tbl + 16), wasm_i8x16_sub(u, wasm_i8x16_splat(16)));
    v128_t r2 = wasm_i8x16_swizzle(wasm_v128_load(tbl + 32), wasm_i8x16_sub(u, wasm_i8x16_splat(32)));
    v128_t r3 = wasm_i8x16_swizzle(wasm_v128_load(tbl + 48), wasm_i8x16_sub(u, wasm_i8x16_splat(48)));
    return wasm_v128_or(wasm_v128_or(r0, r1), wasm_v128_or(r2, r3));
}
inline __attribute__((always_inline)) v128_t idx8_wasm(v128_t t) {
    v128_t a = wasm_i16x8_min(t, wasm_i16x8_splat(63));
    a = wasm_i16x8_min(a, wasm_i16x8_add(wasm_i16x8_splat(10), wasm_i16x8_shr(t, 2)));
    a = wasm_i16x8_min(a, wasm_i16x8_add(wasm_i16x8_splat(21), wasm_i16x8_shr(t, 4)));
    return wasm_i16x8_min(a, wasm_i16x8_add(wasm_i16x8_splat(37), wasm_i16x8_shr(t, 6)));
}
#endif
template <bool Fast, class Link>
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noipa, optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#else
__attribute__((noinline))
#endif
void update(S *x, I *messages, S *values, S *costs, const Link *links, int degree, int z) {
    const int pitch = Fast ? 64 : z;
    const int count = Fast ? 6 : degree;
#if BOBCAT_FEC_TU_ISA == 4
    uint8x16x4_t lo_fast{}, out_fast{};
    uint8x16_t hi_fast{};
    if constexpr (Fast) {
        lo_fast = vld1q_u8_x4(maps.lo);
        hi_fast = vld1q_u8(maps.hi);
        out_fast = vld1q_u8_x4(maps.fast);
    }
#endif
    for (int i = 0; i < z; i += 16) {
#if BOBCAT_FEC_TU_ISA == 4
        int16x8_t sign0 = vdupq_n_s16(0), sign1 = vdupq_n_s16(0);
        int16x8_t tot0 = vdupq_n_s16(0), tot1 = vdupq_n_s16(0);
        for (int j = 0; j < count; ++j) {
            int src;
            if constexpr (Fast) src = links[j]; else src = links[j].src;
            int8x16_t m8 = vld1q_s8(messages + j * pitch + i);
            int16x8_t v0 = vsubq_s16(vld1q_s16(x + src + i), vmovl_s8(vget_low_s8(m8)));
            int16x8_t v1 = vsubq_s16(vld1q_s16(x + src + i + 8), vmovl_high_s8(m8));
            sign0 = veorq_s16(sign0, v0);
            sign1 = veorq_s16(sign1, v1);
            int16x8_t a0 = vminq_s16(vqabsq_s16(v0), vdupq_n_s16(63));
            int16x8_t a1 = vminq_s16(vqabsq_s16(v1), vdupq_n_s16(63));
            uint8x16_t id = vqmovun_high_s16(vqmovun_s16(a0), a1);
            uint8x16_t lo, hi;
            if constexpr (Fast) {
                lo = vqtbl4q_u8(lo_fast, id);
                hi = vqtbl1q_u8(hi_fast, id);
            } else {
                lo = tbl64_neon(maps.lo, id);
                hi = tbl16_neon(maps.hi, id);
            }
            int16x8_t t0 = vreinterpretq_s16_u8(vzip1q_u8(lo, hi));
            int16x8_t t1 = vreinterpretq_s16_u8(vzip2q_u8(lo, hi));
            tot0 = vaddq_s16(tot0, t0);
            tot1 = vaddq_s16(tot1, t1);
            if constexpr (!Fast) {
                tot0 = vminq_s16(tot0, vdupq_n_s16(4096));
                tot1 = vminq_s16(tot1, vdupq_n_s16(4096));
            }
            vst1q_s16(values + j * 16, v0);
            vst1q_s16(values + j * 16 + 8, v1);
            vst1q_s16(costs + j * 16, t0);
            vst1q_s16(costs + j * 16 + 8, t1);
        }
        for (int j = 0; j < count; ++j) {
            int16x8_t v0 = vld1q_s16(values + j * 16), v1 = vld1q_s16(values + j * 16 + 8);
            int16x8_t t0 = vsubq_s16(tot0, vld1q_s16(costs + j * 16));
            int16x8_t t1 = vsubq_s16(tot1, vld1q_s16(costs + j * 16 + 8));
            uint8x16_t id = vqmovun_high_s16(vqmovun_s16(idx8_neon(t0)), idx8_neon(t1));
            uint8x16_t wb;
            if constexpr (Fast)
                wb = vqtbl4q_u8(out_fast, id);
            else
                wb = tbl64_neon(maps.exact, id);
            int16x8_t w0 = vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(wb)));
            int16x8_t w1 = vreinterpretq_s16_u16(vmovl_high_u8(wb));
            if constexpr (!Fast) {
                uint8x16_t clo = tbl64_neon(maps.lower, id);
                uint8x16_t chi = tbl64_neon(maps.upper, id);
                int16x8_t cut0 = vreinterpretq_s16_u8(vzip1q_u8(clo, chi));
                int16x8_t cut1 = vreinterpretq_s16_u8(vzip2q_u8(clo, chi));
                w0 = vaddq_s16(w0, vreinterpretq_s16_u16(vcgeq_s16(t0, cut0)));
                w1 = vaddq_s16(w1, vreinterpretq_s16_u16(vcgeq_s16(t1, cut1)));
            }
            I *edge = messages + j * pitch + i;
            int8x16_t m8 = vld1q_s8(edge);
            int16x8_t old0 = vmovl_s8(vget_low_s8(m8)), old1 = vmovl_high_s8(m8);
            int16x8_t neg0 = vshrq_n_s16(veorq_s16(sign0, v0), 15);
            int16x8_t neg1 = vshrq_n_s16(veorq_s16(sign1, v1), 15);
            uint16x8_t fl0 = vcltq_s16(veorq_s16(old0, neg0), neg0);
            uint16x8_t fl1 = vcltq_s16(veorq_s16(old1, neg1), neg1);
            w0 = vsubq_s16(w0, vandq_s16(vreinterpretq_s16_u16(fl0), vshrq_n_s16(w0, 1)));
            w1 = vsubq_s16(w1, vandq_s16(vreinterpretq_s16_u16(fl1), vshrq_n_s16(w1, 1)));
            w0 = vsubq_s16(veorq_s16(w0, neg0), neg0);
            w1 = vsubq_s16(veorq_s16(w1, neg1), neg1);
            vst1q_s8(edge, vqmovn_high_s16(vqmovn_s16(w0), w1));
            int dst;
            if constexpr (Fast) dst = links[j] & ~127; else dst = 2 * z * links[j].c;
            vst1q_s16(x + dst + i, vaddq_s16(v0, w0));
            vst1q_s16(x + dst + i + 8, vaddq_s16(v1, w1));
        }
#elif BOBCAT_FEC_TU_ISA == 5
        v128_t sign0 = wasm_i16x8_splat(0), sign1 = sign0;
        v128_t tot0 = sign0, tot1 = sign0;
        const v128_t c63 = wasm_i16x8_splat(63);
        const v128_t hi_tbl = wasm_v128_load(maps.hi);
        for (int j = 0; j < count; ++j) {
            int src;
            if constexpr (Fast) src = links[j]; else src = links[j].src;
            v128_t m8 = wasm_v128_load(messages + j * pitch + i);
            v128_t v0 = wasm_i16x8_sub(wasm_v128_load(x + src + i), wasm_i16x8_extend_low_i8x16(m8));
            v128_t v1 = wasm_i16x8_sub(wasm_v128_load(x + src + i + 8), wasm_i16x8_extend_high_i8x16(m8));
            sign0 = wasm_v128_xor(sign0, v0);
            sign1 = wasm_v128_xor(sign1, v1);
            v128_t id = wasm_u8x16_narrow_i16x8(wasm_i16x8_min(wasm_i16x8_abs(v0), c63),
                                                wasm_i16x8_min(wasm_i16x8_abs(v1), c63));
            v128_t lo = tbl64_wasm(maps.lo, id);
            v128_t hi = wasm_i8x16_swizzle(hi_tbl, id);
            v128_t t0 = wasm_i8x16_shuffle(lo, hi, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
            v128_t t1 = wasm_i8x16_shuffle(lo, hi, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31);
            tot0 = wasm_i16x8_add(tot0, t0);
            tot1 = wasm_i16x8_add(tot1, t1);
            if constexpr (!Fast) {
                const v128_t c4096 = wasm_i16x8_splat(4096);
                tot0 = wasm_i16x8_min(tot0, c4096);
                tot1 = wasm_i16x8_min(tot1, c4096);
            }
            wasm_v128_store(values + j * 16, v0);
            wasm_v128_store(values + j * 16 + 8, v1);
            wasm_v128_store(costs + j * 16, t0);
            wasm_v128_store(costs + j * 16 + 8, t1);
        }
        const v128_t zero = wasm_i8x16_splat(0);
        for (int j = 0; j < count; ++j) {
            v128_t v0 = wasm_v128_load(values + j * 16), v1 = wasm_v128_load(values + j * 16 + 8);
            v128_t t0 = wasm_i16x8_sub(tot0, wasm_v128_load(costs + j * 16));
            v128_t t1 = wasm_i16x8_sub(tot1, wasm_v128_load(costs + j * 16 + 8));
            v128_t id = wasm_u8x16_narrow_i16x8(idx8_wasm(t0), idx8_wasm(t1));
            v128_t wb = tbl64_wasm(Fast ? maps.fast : maps.exact, id);
            v128_t w0 = wasm_i8x16_shuffle(wb, zero, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
            v128_t w1 = wasm_i8x16_shuffle(wb, zero, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31);
            if constexpr (!Fast) {
                v128_t clo = tbl64_wasm(maps.lower, id);
                v128_t chi = tbl64_wasm(maps.upper, id);
                v128_t cut0 = wasm_i8x16_shuffle(clo, chi, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
                v128_t cut1 = wasm_i8x16_shuffle(clo, chi, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31);
                w0 = wasm_i16x8_add(w0, wasm_i16x8_ge(t0, cut0));
                w1 = wasm_i16x8_add(w1, wasm_i16x8_ge(t1, cut1));
            }
            I *edge = messages + j * pitch + i;
            v128_t m8 = wasm_v128_load(edge);
            v128_t old0 = wasm_i16x8_extend_low_i8x16(m8), old1 = wasm_i16x8_extend_high_i8x16(m8);
            v128_t neg0 = wasm_i16x8_shr(wasm_v128_xor(sign0, v0), 15);
            v128_t neg1 = wasm_i16x8_shr(wasm_v128_xor(sign1, v1), 15);
            v128_t fl0 = wasm_i16x8_lt(wasm_v128_xor(old0, neg0), neg0);
            v128_t fl1 = wasm_i16x8_lt(wasm_v128_xor(old1, neg1), neg1);
            w0 = wasm_i16x8_sub(w0, wasm_v128_and(fl0, wasm_i16x8_shr(w0, 1)));
            w1 = wasm_i16x8_sub(w1, wasm_v128_and(fl1, wasm_i16x8_shr(w1, 1)));
            w0 = wasm_i16x8_sub(wasm_v128_xor(w0, neg0), neg0);
            w1 = wasm_i16x8_sub(wasm_v128_xor(w1, neg1), neg1);
            wasm_v128_store(edge, wasm_i8x16_narrow_i16x8(w0, w1));
            int dst;
            if constexpr (Fast) dst = links[j] & ~127; else dst = 2 * z * links[j].c;
            wasm_v128_store(x + dst + i, wasm_i16x8_add(v0, w0));
            wasm_v128_store(x + dst + i + 8, wasm_i16x8_add(v1, w1));
        }
#endif
    }
}
#else
template <int N> inline __attribute__((always_inline)) Bytes lookup(const U (&data)[N], Bytes index) {
    Bytes result{};
#if defined(__GNUC__) && !defined(__clang__) && BOBCAT_FEC_TU_ISA == 1
#pragma GCC unroll 1
#endif
    for (int i = 0; i < N; i += 16) {
        // An underflow already sets bit seven. Kill positive indices
        // beyond this block explicitly, as pshufb ignores bits 4..6.
        auto mask = _mm_cmpgt_epi8((__m128i)index, _mm_set1_epi8(15));
        result |= (Bytes)_mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(data + i)),
                                         _mm_or_si128((__m128i)index, mask));
        index -= U(16);
    }
    return result;
}

// Work on two native halves. The packed byte index spans both halves,
// but the sums and the signed posterior stay in 16-bit lanes.
using Word = S __attribute__((vector_size(16)));
using Eight = U __attribute__((vector_size(8)));
using Signed = I __attribute__((vector_size(8)));
inline Word load(const S *p) {
    Word w;
    __builtin_memcpy(&w, p, sizeof w);
    return w;
}
inline void store(S *p, Word v) { __builtin_memcpy(p, &v, sizeof v); }
inline Word widen(const I *p) {
    Signed x;
    __builtin_memcpy(&x, p, 8);
    return __builtin_convertvector(x, Word);
}
inline Bytes narrow(Word a, Word b) {
    return (Bytes)_mm_packus_epi16((__m128i)a, (__m128i)b);
}
template <int Offset> inline Word expand(Bytes x) {
    Eight b;
    __builtin_memcpy(&b, (const U *)&x + Offset, 8);
    return __builtin_convertvector(b, Word);
}
inline Word minimum(Word a, Word b) { return a < b ? a : b; }
inline Word magnitude(Word v) { return minimum(v < 0 ? -v : v, Word{} + S(63)); }
inline Word index(Word t) {
    Word a = minimum(t, Word{} + S(63));
    a = minimum(a, (t >> 2) + S(10));
    a = minimum(a, (t >> 4) + S(21));
    return minimum(a, (t >> 6) + S(37));
}
template <int Offset> inline void write(S *x, I *m, const S *values, Word sign, Word w) {
    Word v = load(values + Offset);
    Word neg = (sign ^ v) >> 15;
    w -= (widen(m + Offset) ^ neg) < neg ? w >> 1 : S(0);
    w = (w ^ neg) - neg;
    auto next = __builtin_convertvector(w, Signed);
    __builtin_memcpy(m + Offset, &next, sizeof next);
    store(x + Offset, v + w);
}

// Every source edge is read before any posterior in this chunk changes.
// The caller refreshes circular mirrors once all chunks are complete.
// Half-rate rows pad both messages and columns for a partial final chunk.
template <bool Fast, class Link>
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noipa, optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#else
__attribute__((noinline))
#endif
void update(S *x, I *messages, S *values, S *costs, const Link *links, int degree, int z) {
    const int pitch = Fast ? 64 : z;
    for (int i = 0; i < z; i += 16) {
        Word sa{}, sb{}, ta{}, tb{};
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 1
#endif
        for (int j = 0; j < degree; ++j) {
            int src;
            if constexpr (Fast)
                src = links[j];
            else
                src = links[j].src;
            const I *m = messages + j * pitch + i;
            Word a = load(x + src + i) - widen(m);
            Word b = load(x + src + i + 8) - widen(m + 8);
            store(values + j * 16, a);
            store(values + j * 16 + 8, b);
            sa ^= a;
            sb ^= b;
            Bytes id = narrow(magnitude(a), magnitude(b));
            Bytes lo = lookup(maps.lo, id), hi = lookup(maps.hi, id);
            Word u = expand<0>(lo) | (expand<0>(hi) << 8);
            Word v = expand<8>(lo) | (expand<8>(hi) << 8);
            store(costs + j * 16, u);
            store(costs + j * 16 + 8, v);
            ta += u;
            tb += v;
            if constexpr (!Fast) {
                ta = minimum(ta, Word{} + S(4096));
                tb = minimum(tb, Word{} + S(4096));
            }
        }
#if BOBCAT_FEC_TU_ISA == 1
        // Only bit 15 participates in the sign parity.
        int sign_bits = _mm_movemask_epi8(_mm_packs_epi16((__m128i)sa, (__m128i)sb));
#endif
        for (int j = 0; j < degree; ++j) {
            Word a = ta - load(costs + j * 16);
            Word b = tb - load(costs + j * 16 + 8);
            Bytes id = narrow(index(a), index(b));
#if BOBCAT_FEC_TU_ISA == 1
            asm("" : "+x"(id));
#endif
            Bytes w = lookup(Fast ? maps.fast : maps.exact, id);
            Word u, v;
            if constexpr (!Fast) {
                Bytes lo = lookup(maps.lower, id), hi = lookup(maps.upper, id);
                u = expand<0>(w) - (a >= (expand<0>(lo) | (expand<0>(hi) << 8)) ? S(1) : S(0));
                v = expand<8>(w) - (b >= (expand<8>(lo) | (expand<8>(hi) << 8)) ? S(1) : S(0));
            } else {
                u = expand<0>(w);
                v = expand<8>(w);
            }
            int dst;
            if constexpr (Fast)
                dst = links[j] & ~127;
            else
                dst = 2 * z * links[j].c;
            I *m = messages + j * pitch + i;
#if BOBCAT_FEC_TU_ISA == 1
            int bits = sign_bits;
            asm("" : "+r"(bits));
            Word packed = (Word)_mm_set1_epi16(S(bits));
            sa = (packed & Word{1, 2, 4, 8, 16, 32, 64, 128}) != 0;
            sb = (packed & Word{256, 512, 1024, 2048, 4096, 8192, 16384, -32768}) != 0;
#endif
            write<0>(x + dst + i, m, values + j * 16, sa, u);
            write<8>(x + dst + i, m, values + j * 16, sb, v);
        }
    }
}
#endif
} // namespace phi16
#endif
