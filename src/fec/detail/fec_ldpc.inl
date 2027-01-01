// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
namespace ldpc {
#if BOBCAT_FEC_TU_ISA == 0
#define SCALAR
#elif BOBCAT_FEC_TU_ISA == 3
#define WIDE
#endif
inline int stateOffset(int k) { return (bytes(k) + 63) & ~63; }

#ifdef WIDE
constexpr int width = 64;
#elif defined(__AVX2__)
constexpr int width = 32;
#else
constexpr int width = 16;
#endif

template <class T, int width = ldpc::width> struct BP {
    static constexpr bool small = sizeof(T) == 1;
#ifdef SCALAR
    using V = int;
    static constexpr int L = 1;
    static V load(const T *p) { return *p; }
    static void put(T *p, V a) { *p = a; }
#else
    typedef T V __attribute__((vector_size(width)));
    static constexpr int L = width / sizeof(T);
    static V load(const T *p) {
        V a;
        memcpy(&a, p, width);
        return a;
    }
    static void put(T *p, V a) { memcpy(p, &a, width); }
#endif
    static V val(int a) { return V{} + T(a); }
    static V lo(V a, V b) { return a < b ? a : b; }
    static V hi(V a, V b) { return a > b ? a : b; }
    static V mag(V a) {
#ifdef WIDE
        if constexpr (!small && width == 64)
            return (V)_mm512_abs_epi16((__m512i)a);
#endif
        return a < val(0) ? -a : a;
    }
    static V shr(V a, int s) {
#if !defined(SCALAR) && !defined(__aarch64__) && !defined(__wasm__)
        if constexpr (small) {
            typedef unsigned short U __attribute__((vector_size(width)));
            return (V)(((U)a) >> s) & val(127 >> s);
        }
#endif
        return a >> s;
    }
    static V plus(V a, V b) {
        if constexpr (!small) {
            return a + b;
        }
#ifdef SCALAR
        return hi(val(-127), lo(val(127), a + b));
#elif defined(__SSSE3__)
#ifdef WIDE
        if constexpr (width == 64)
            return hi(val(-127), (V)_mm512_adds_epi8((__m512i)a, (__m512i)b));
        else
#endif
#ifdef __AVX2__
        if constexpr (width == 32)
            return hi(val(-127), (V)_mm256_adds_epi8((__m256i)a, (__m256i)b));
        else
#endif
            return hi(val(-127), (V)_mm_adds_epi8((__m128i)a, (__m128i)b));
#elif BOBCAT_FEC_TU_ISA == 4
        return hi(val(-127), (V)vqaddq_s8((int8x16_t)a, (int8x16_t)b));
#else
        return hi(val(-127), (V)wasm_i8x16_add_sat((v128_t)a, (v128_t)b));
#endif
    }
    template <int D, int Z, class Index = Link, bool Full = false>
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && !defined(WIDE)
#if BOBCAT_FEC_TU_ISA == 2
    static
        __attribute__((noinline, optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#else
    static __attribute__((noinline))
#endif
#else
    static inline __attribute__((always_inline))
#endif
        void
        row(T *x, T *msg, T *buf, const Index *links, int degree, int size, const Params &t) {
        constexpr bool rolling = requires(Index a) { a.check; };
        int z = Z ? Z : size, d = D ? D : degree;
        constexpr bool inplace = small && Z && Z <= L;
        constexpr int limit = small ? 127 : 511;
        auto input = [](const T *p) {
            if constexpr (inplace && Z < L) {
#ifdef WIDE
                return (V)_mm512_maskz_loadu_epi8(0xffffffffULL, p);
#else
                __builtin_trap();
#endif
            } else
                return load(p);
        };
        for (int l = 0; l < z; l += L) {
            V a = val(small ? 127 : 32767), b = a, c = a, sign = val(0);
            for (int j = 0; j < d; j++) {
                V prev = input(x + links[j].src + l);
                V v;
#ifdef WIDE
                if constexpr (small && width == 64)
                    v = hi(val(-127), (V)_mm512_subs_epi8((__m512i)prev, (__m512i)input(msg + j * z + l)));
                else
#elif BOBCAT_FEC_TU_ISA == 4
                if constexpr (small)
                    v = hi(val(-127), (V)vqsubq_s8((int8x16_t)prev, (int8x16_t)input(msg + j * z + l)));
                else
#endif
                    v = plus(prev, -input(msg + j * z + l));
                if constexpr (small && !Full) {
                    // Only a shortened lane ever carries this sentinel.
                    put(buf + j * L, prev == val(-128) ? prev : v);
                    v = prev == val(-128) ? val(127) : v;
                } else
                    put(buf + j * L, v);
                sign ^= v;
                V m = mag(v), e = hi(a, m);
                c = lo(c, hi(b, e));
                b = lo(b, e);
                a = lo(a, m);
            }
            int gap = t.gap;
            if (!Full && !gap)
                gap = (small ? 11 : 42) + (d - 6) * (small ? 1 : 2);
            auto correct = [&](V u, V v) {
                V delta = shr(hi(val(0), val(gap) - (v - u)), 2);
                return hi(val(0), u - delta);
            };
            V m = correct(a, b), second = correct(b, c), third = correct(a, c);
            if (!rolling || d > 3)
                m = hi(val(0), m - shr(hi(val(0), val(small ? 13 : 40) - (c - a)), 3));
            m = lo(m, val(limit));
            second = lo(second, val(limit));
            third = lo(third, val(limit));
            // Split selection from damping to fit the SSSE3 register file.
            constexpr bool split = rolling && BOBCAT_FEC_TU_ISA == 1;
            if constexpr (split) {
                for (int j = 0; j < d; j++) {
                    V v = load(buf + j * L);
                    V w = mag(v == val(-128) ? val(0) : v);
                    V h = w == a ? second : (w == b ? third : m);
                    put(x + links[j].dst + l, h);
                }
            }
            for (int j = 0; j < d; j++) {
                T *q = msg + j * z + l;
                V stored = load(buf + j * L), v = stored;
                if constexpr (small && !Full)
                    v = stored == val(-128) ? val(0) : stored;
                V w = mag(v), previous = input(q);
                V h = split ? load(x + links[j].dst + l) : (w == a ? second : (w == b ? third : m));
                V neg = (sign ^ v) < val(0) ? val(-1) : val(0);
                h -= ((previous ^ neg) < neg) ? shr(h, Full && !rolling ? 2 : t.damp) : val(0);
                h = (h ^ neg) - neg;
                V y = plus(v, h);
                if constexpr (small && !Full) {
                    y = stored == val(-128) ? stored : y;
                    v = stored;
                }
                if constexpr (inplace && Z < L) {
                    V delta = y - v;
                    memcpy(q, &delta, Z);
                } else
                    put(q, small ? y - v : h);
                if constexpr (rolling || Full)
                    put(x + links[j].dst + l, y);
                else if constexpr (small && !inplace && Z != 128)
                    put(buf + d * L + j * z + l, y);
                else {
                    auto dst = x + links[j].dst + l;
                    if constexpr (inplace && Z < L) {
                        memcpy(dst, &y, Z);
                        memcpy(dst + Z, &y, Z);
                    } else {
                        put(dst, y);
                        put(dst + z, y);
                    }
                }
            }
        }
        // Every source in a rolling column starts at or ahead of the
        // destination. Its second copy stays readable until the row ends.
        if constexpr (rolling || Full) {
            for (int j = 0; j < d; j++) {
                T *dst = x + links[j].dst;
                for (int l = 0; l < z; l += L)
                    put(dst + z + l, load(dst + l));
            }
        } else if constexpr (small && !inplace && Z != 128) {
            for (int j = 0; j < d; j++) {
                T *dst = x + links[j].dst;
                memcpy(dst, buf + d * L + j * z, z);
                memcpy(dst + z, dst, z);
            }
        }
    }
};
#include "fec_high_rate.inl"
#if defined(WIDE) || (defined(__ARM_NEON) && BOBCAT_FEC_TU_ISA == 4)
#define BOBCAT_HAS_RATE_SWEEPS
#endif
#if defined(__wasm__)
#pragma clang attribute push(__attribute__((minsize)), apply_to = function)
#endif
#include "fec_rate_decode.inl"
#if defined(__wasm__)
#pragma clang attribute pop
#endif
#undef BOBCAT_HAS_RATE_SWEEPS
#undef WIDE
#undef SCALAR
} // namespace ldpc
