// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace ldpc {
#if BOBCAT_FEC_TU_ISA == 0
#define SCALAR
#elif BOBCAT_FEC_TU_ISA == 3
#define WIDE
#endif
struct Frame {
    int n, k;
    Gate &gate;
    Byte *assembly = nullptr;
    int first = 0;
    const Params *balanced = nullptr;
    bool pinned(int i) const { return gate.opts.known_mask && get(gate.opts.known_mask, first + i); }
    int bit(int i) const { return get(gate.opts.known_bits, first + i); }
    bool require_closure = false;
    bool defer() const {
        if (require_closure)
            return true;
        return !assembly && n >= 2049 && gate.cap == 1 && !gate.opts.known_mask &&
               gate.opts.effort > BOBCAT_EFFORT_ULTRA_FAST && !(gate.opts.flags & BOBCAT_FLAG_LOW_RAM_32K);
    }
    // A stripe is never visible to the verifier. Save the last primary
    // estimate until a complete set of checks is satisfied.
    bool offer(const Byte *msg, bool closed, bool primary) const {
        if (!assembly)
            return (closed || (gate.opts.verify_cb && !defer())) && gate.offer(msg);
        if ((primary || closed) && !first && k == gate.k) {
            memcpy(assembly, msg, bytes(k));
        } else if (primary || closed)
            for (int i = 0; i < k; i++) {
                if (get(msg, i) != get(assembly, first + i))
                    flip(assembly, first + i);
            }
        return closed;
    }
};
struct Stats {
    int steps = 0;
};
inline int stateOffset(int k) { return (bytes(k) + 63) & ~63; }

#ifdef WIDE
constexpr int width = 64;
#elif defined(__AVX2__)
constexpr int width = 32;
#else
constexpr int width = 16;
#endif

template <class T> struct BP {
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
        if constexpr (!small)
            return (V)_mm512_abs_epi16((__m512i)a);
#endif
        return a < val(0) ? -a : a;
    }
    static V shr(V a, int s) {
#if !defined(SCALAR) && !defined(__aarch64__) && !defined(__wasm__)
        if constexpr (small) {
            using U = unsigned short __attribute__((vector_size(width)));
            return (V)(((U)a) >> s) & val(127 >> s);
        }
#endif
        return a >> s;
    }
    static V plus(V a, V b) {
        if constexpr (!small)
            return a + b;
#ifdef SCALAR
        return hi(val(-127), lo(val(127), a + b));
#elif defined(WIDE)
        return hi(val(-127), (V)_mm512_adds_epi8((__m512i)a, (__m512i)b));
#elif defined(__AVX2__)
        return hi(val(-127), (V)_mm256_adds_epi8((__m256i)a, (__m256i)b));
#elif defined(__SSSE3__)
        return hi(val(-127), (V)_mm_adds_epi8((__m128i)a, (__m128i)b));
#elif BOBCAT_FEC_TU_ISA == 4
        return hi(val(-127), (V)vqaddq_s8((int8x16_t)a, (int8x16_t)b));
#else
        return hi(val(-127), (V)wasm_i8x16_add_sat((v128_t)a, (v128_t)b));
#endif
    }
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 5
    // For unshortened lifts, the six signed extrinsics stay live through
    // the three-minimum reduction. Merge two sorted triples.
    template <int Z>
#if defined(WIDE)
    static inline __attribute__((always_inline)) void fullByte(T *x, T *msg, T *, const Link *links,
                                                               const Params &t) {
        for (int l = 0; l < Z; l += L) {
            auto read = [&](int j) {
                V a = load(x + links[j].src + l), previous = load(msg + j * Z + l);
                return hi(val(-127), (V)_mm512_subs_epi8((__m512i)a, (__m512i)previous));
            };
            V u = read(0), v = read(1), w = read(2), r = read(3), s = read(4), q = read(5);
            V sign = u ^ v ^ w ^ r ^ s ^ q;
            V a = mag(u), b = mag(v), c = mag(w), d = mag(r), e = mag(s), f = mag(q);
            V ab = lo(a, b), de = lo(d, e), left = lo(ab, c), right = lo(de, f);
            V m = lo(hi(a, b), hi(ab, c)), n = lo(hi(d, e), hi(de, f));
            V low = lo(left, right), high = hi(left, right), mid = lo(m, n);
            V second = lo(high, mid);
            V third = lo(lo(hi(high, mid), hi(m, n)), lo(hi(hi(a, b), c), hi(hi(d, e), f)));
            auto minus = [](V a, V b) { return (V)_mm512_subs_epu8((__m512i)a, (__m512i)b); };
            auto adjust = [&](V a, V b) { return minus(a, shr(minus(val(t.gap), b - a), 2)); };
            V firstOut = minus(adjust(low, second), shr(minus(val(13), third - low), 3));
            V secondOut = adjust(second, third), thirdOut = adjust(low, third);
            auto write = [&](int j, V a) __attribute__((always_inline)) {
                V h = mag(a) == low ? secondOut : (mag(a) == second ? thirdOut : firstOut);
                T *edge = msg + j * Z + l;
                V previous = load(edge);
                auto neg = (sign ^ a) < val(0);
                V mask = neg ? val(-1) : val(0);
                auto reverse = (previous ^ mask) < mask;
                h -= reverse ? shr(h, 2) : val(0);
                V y = plus(a, neg ? -h : h);
                put(edge, y - a);
                T *dst = x + links[j].dst + l;
                put(dst, y);
                put(dst + Z, y);
            };
            write(0, u);
            write(1, v);
            write(2, w);
            write(3, r);
            write(4, s);
            write(5, q);
        }
    }
#else
    static __attribute__((noinline)) void fullByte(T *x, T *msg, T *buf, const Link *links, const Params &t) {
        for (int l = 0; l < Z; l += L) {
            V low = val(127), second = low, third = low, sign = val(0);
            for (int j = 0; j < 6; ++j) {
                V a = load(x + links[j].src + l), previous = load(msg + j * Z + l);
#if BOBCAT_FEC_TU_ISA == 4
                V v = hi(val(-127), (V)vqsubq_s8((int8x16_t)a, (int8x16_t)previous));
#else
                V v = hi(val(-127), (V)wasm_i8x16_sub_sat((v128_t)a, (v128_t)previous));
#endif
                put(buf + j * L, v);
                sign ^= v;
                V m = mag(v), e = hi(low, m);
                third = lo(third, hi(second, e));
                second = lo(second, e);
                low = lo(low, m);
            }
            auto minus = [](V a, V b) {
#if BOBCAT_FEC_TU_ISA == 4
                return (V)vqsubq_u8((uint8x16_t)a, (uint8x16_t)b);
#else
                return (V)wasm_u8x16_sub_sat((v128_t)a, (v128_t)b);
#endif
            };
            auto adjust = [&](V a, V b) { return minus(a, shr(minus(val(t.gap), b - a), 2)); };
            V firstOut = minus(adjust(low, second), shr(minus(val(13), third - low), 3));
            V secondOut = adjust(second, third), thirdOut = adjust(low, third);
            for (int j = 0; j < 6; ++j) {
                V a = load(buf + j * L), w = mag(a);
                V h = w == low ? secondOut : (w == second ? thirdOut : firstOut);
                T *edge = msg + j * Z + l;
                V previous = load(edge);
                auto neg = (sign ^ a) < val(0);
                V mask = neg ? val(-1) : val(0);
                h -= ((previous ^ mask) < mask) ? shr(h, 2) : val(0);
                V y = plus(a, neg ? -h : h);
                put(edge, y - a);
                if constexpr (Z < 128) {
                    put(buf + 6 * L + j * Z + l, y);
                } else {
                    T *dst = x + links[j].dst + l;
                    put(dst, y);
                    put(dst + Z, y);
                }
            }
        }
        if constexpr (Z < 128) {
            for (int j = 0; j < 6; ++j) {
                T *dst = x + links[j].dst;
                for (int l = 0; l < Z; l += L) {
                    V y = load(buf + 6 * L + j * Z + l);
                    put(dst + l, y);
                    put(dst + Z + l, y);
                }
            }
        }
    }
#endif
#endif
#if defined(WIDE) || defined(__AVX2__) || BOBCAT_FEC_TU_ISA == 4 || \
    (BOBCAT_FEC_TU_ISA == 5 && BOBCAT_ENABLE_REGIME_LDPC && BOBCAT_MAX_BLOCK > 640)
    // Word rows use distinct destination slots, so a strip can be
    // committed immediately. Missing inputs are positive infinity.
    template <int Z, int D = 6>
#if defined(BOBCAT_FEC_GCC_X86_RELEASE) && BOBCAT_FEC_TU_ISA == 2
    __attribute__((optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#endif
    static __attribute__((noinline)) void wideRow(T *__restrict x, T *__restrict msg,
                                                    const Link *__restrict links, const Params &t) {
        const int damp = t.damp;
#ifdef WIDE
#pragma GCC unroll 2
#endif
        for (int l = 0; l < Z; l += L) {
            auto read = [&](int j) { return load(x + links[j].src + l) - load(msg + j * Z + l); };
#if BOBCAT_FEC_TU_ISA == 2
            // Reduce first and reload each input for the update. This
            // keeps the live set within the sixteen YMM registers.
            V low = val(32767), second = low, third = low, sign = val(0);
#pragma GCC unroll 1
            for (int j = 0; j < D; ++j) {
                V a = read(j);
                sign ^= a;
                V m = mag(a), h = hi(low, m);
                third = lo(third, hi(second, h));
                second = lo(second, h);
                low = lo(low, m);
            }
#else
            V u = read(0), v = read(1), w = read(2), r = read(3);
            V s = D >= 5 ? read(4) : val(32767), q = D >= 6 ? read(5) : val(32767);
            V sign = u ^ v ^ w ^ r ^ s ^ q;
            V a = mag(u), b = mag(v), c = mag(w), d = mag(r), e = mag(s), f = mag(q);
            V ab = lo(a, b), cd = lo(c, d), h = hi(a, b), k = hi(c, d);
            V p = hi(ab, cd), z = lo(h, k);
            V low = lo(ab, cd), second = lo(p, z), third = lo(hi(p, z), hi(h, k));
            auto insert = [&](V v) {
                V next = hi(low, v);
                low = lo(low, v);
                third = lo(third, hi(second, next));
                second = lo(second, next);
            };
            if constexpr (D >= 5)
                insert(e);
            if constexpr (D >= 6)
                insert(f);
#endif
            auto minus = [](V a, V b) {
#if defined(WIDE)
                return (V)_mm512_subs_epu16((__m512i)a, (__m512i)b);
#elif defined(__AVX2__)
                return (V)_mm256_subs_epu16((__m256i)a, (__m256i)b);
#elif BOBCAT_FEC_TU_ISA == 4
                return (V)vqsubq_u16((uint16x8_t)a, (uint16x8_t)b);
#else
                return (V)wasm_u16x8_sub_sat((v128_t)a, (v128_t)b);
#endif
            };
            auto adjust = [&](V a, V b) { return minus(a, shr(minus(val(t.gap), b - a), 2)); };
            V firstOut = lo(val(511), minus(adjust(low, second), shr(minus(val(40), third - low), 3)));
            V secondOut = lo(val(511), adjust(second, third)), thirdOut = lo(val(511), adjust(low, third));
            auto write = [&](int j, V a) __attribute__((always_inline)) {
                V h = mag(a) == low ? secondOut : (mag(a) == second ? thirdOut : firstOut);
                T *edge = msg + j * Z + l;
                V previous = load(edge);
                // Complementing a positive value makes it strictly less than -1.
                // A zero message never reverses the sign.
                V neg = shr(sign ^ a, 15);
#ifdef WIDE
                if constexpr (D < 6) {
                    // Damping by one retains the rounded-up half.
                    auto reverse = _mm512_cmplt_epi16_mask((__m512i)(previous ^ neg), (__m512i)neg);
                    h = (V)_mm512_mask_avg_epu16((__m512i)h, reverse, (__m512i)h, _mm512_setzero_si512());
                } else
#endif
                    h -= ((previous ^ neg) < neg) ? shr(h, damp) : val(0);
                h = (h ^ neg) - neg;
                put(edge, h);
                T *dst = x + links[j].dst + l;
                put(dst, a + h);
                put(dst + Z, a + h);
            };
#if BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
#pragma GCC unroll 1
            for (int j = 0; j < D; ++j)
                write(j, read(j));
#else
            write(0, u);
            write(1, v);
            write(2, w);
            write(3, r);
            if constexpr (D >= 5)
                write(4, s);
            if constexpr (D >= 6)
                write(5, q);
#endif
        }
    }

#endif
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
#ifdef WIDE
                V v;
                if constexpr (small)
                    v = hi(val(-127), (V)_mm512_subs_epi8((__m512i)prev, (__m512i)input(msg + j * z + l)));
                else
                    v = prev - input(msg + j * z + l);
#else
                V v = plus(prev, -input(msg + j * z + l));
#endif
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
    // Count failed lanes in one retired row. A shortened byte has
    // negative storage but represents a known zero bit.
    static __attribute__((noinline)) int residual(const Graph &g, const Plan &p, const T *x, int r) {
        int z = g.Z, total = 0;
        for (int l = 0; l < z; l += L) {
            V syn = val(0);
            for (int j = g.start[r]; j < g.start[r + 1]; j++) {
                auto [c, s] = g.edge[j];
                auto ptr = x + 2 * c * z + ((s + z - p.shift[c]) & (z - 1)) + l;
                V w;
#ifdef WIDE
                if constexpr (small) {
                    if (z == 32)
                        w = (V)_mm512_maskz_loadu_epi8(0xffffffffULL, ptr);
                    else
                        w = load(ptr);
                } else
#endif
                    w = load(ptr);
                if constexpr (small)
                    w = w == val(-128) ? val(0) : w;
                syn ^= w;
            }
#ifdef SCALAR
            total += syn < 0;
#elif defined(WIDE)
            uint64_t bits = small ? _mm512_movepi8_mask((__m512i)syn) : _mm512_movepi16_mask((__m512i)syn);
            uint64_t count = bits - ((bits >> 1) & 0x5555555555555555ULL);
            count = (count & 0x3333333333333333ULL) + ((count >> 2) & 0x3333333333333333ULL);
            total += (((count + (count >> 4)) & 0x0f0f0f0f0f0f0f0fULL) * 0x0101010101010101ULL) >> 56;
#elif defined(__AVX2__)
            unsigned mask = _mm256_movemask_epi8((__m256i)syn);
            if constexpr (!small)
                mask &= 0xaaaaaaaa;
            mask -= (mask >> 1) & 0x55555555;
            mask = (mask & 0x33333333) + ((mask >> 2) & 0x33333333);
            total += (((mask + (mask >> 4)) & 0x0f0f0f0f) * 0x01010101u) >> 24;
#elif defined(__SSSE3__)
            unsigned mask = _mm_movemask_epi8((__m128i)syn);
            if constexpr (!small)
                mask &= 0xaaaa;
            mask -= (mask >> 1) & 0x5555;
            mask = (mask & 0x3333) + ((mask >> 2) & 0x3333);
            mask = (mask + (mask >> 4)) & 0x0f0f;
            total += (mask + (mask >> 8)) & 31;
#elif defined(__aarch64__)
            if constexpr (small)
                total += vaddvq_u8(vshrq_n_u8((uint8x16_t)syn, 7));
            else
                total += vaddvq_u16(vshrq_n_u16((uint16x8_t)syn, 15));
#else
            if constexpr (small)
                total += __builtin_popcount(__builtin_wasm_bitmask_i8x16(syn));
            else
                total += __builtin_popcount(__builtin_wasm_bitmask_i16x8(syn));
#endif
        }
        return total;
    }
#if !defined(WIDE) && !defined(SCALAR)
    static inline void fullByte16(T *x, T *msg, T *buf, const Link *links, int z, const Params &t) {
        row<6, 0, Link, true>(x, msg, buf, links, 6, z, t);
    }
#endif
    template <int Z>
    static __attribute__((noinline)) int sweep(T *x, T *msg, T *buf, const Plan &p, const Graph &g, int count,
                                               const Params &t, Stats &stats, bool measure, bool exact) {
        int z = Z ? Z : g.Z, rows = g.rows(), bad = 0;
        for (int i = 0; i < count; i++) {
            bad = 0;
            bool full = measure && i + 1 == count;
            for (int r = 0; r < rows; r++) {
                int first = p.start[r], d = p.start[r + 1] - first;
                bool handled = false;
#if (defined(WIDE) || BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 5) && !defined(SCALAR)
                if constexpr (small && (Z == 128 || Z == 64)) {
                    if (p.unshortened && t.damp == 2 && t.gap && d == 6) {
                        fullByte<Z>(x, msg + first * z, buf, p.link + first, t);
                        handled = true;
                    }
                }
#endif
#if defined(WIDE) || defined(__AVX2__) || BOBCAT_FEC_TU_ISA == 4 || \
    (BOBCAT_FEC_TU_ISA == 5 && BOBCAT_ENABLE_REGIME_LDPC && BOBCAT_MAX_BLOCK > 640)
                if constexpr (!small && Z == 64) {
                    if (d >= 4 && d <= 6 && t.gap && (d == 6 || t.damp == 1)) {
                        if (d == 4)
                            wideRow<64, 4>(x, msg + first * z, p.link + first, t);
                        else if (d == 5)
                            wideRow<64, 5>(x, msg + first * z, p.link + first, t);
                        else
                            wideRow<64>(x, msg + first * z, p.link + first, t);
                        handled = true;
                    }
                }
#endif
                if (!handled) {
#if defined(WIDE) && !defined(SCALAR)
                    if constexpr (small && (Z == 128 || Z == 64)) {
                        if (Z == 64 && d == 4)
                            row<4, Z>(x, msg + first * z, buf, p.link + first, d, z, t);
                        else if (Z == 64 && d == 5)
                            row<5, Z>(x, msg + first * z, buf, p.link + first, d, z, t);
                        else if (Z == 64 && d == 6)
                            row<6, Z>(x, msg + first * z, buf, p.link + first, d, z, t);
                        else
                            row<0, Z>(x, msg + first * z, buf, p.link + first, d, z, t);
                    } else if constexpr (!small) {
                        if (d == 6 && t.gap)
                            wideRow<Z>(x, msg + first * z, p.link + first, t);
                        else
                            row<0, Z>(x, msg + first * z, buf, p.link + first, d, z, t);
                    } else if (d == 6)
                        row<6, Z>(x, msg + first * z, buf, p.link + first, d, z, t);
                    else
#elif !defined(SCALAR)
                    if (small && p.unshortened && t.damp == 2 && t.gap && d == 6)
                        fullByte16(x, msg + first * z, buf, p.link + first, z, t);
                    else
#endif
                        row<0, Z>(x, msg + first * z, buf, p.link + first, d, z, t);
                }
                if (!bad || full)
                    for (int q = p.finish.head[r]; q; q = p.finish.link[q]) {
                        bad += residual(g, p, x, q - 1);
                        if (bad && !full)
                            break;
                    }
            }
            ++stats.steps;
            if (!bad && !exact)
                break;
        }
        return bad;
    }
    static void rank(const Graph &g, const Plan &p, const T *x, const Frame &f, int *pick, int wanted) {
        const int z = g.Z;
        int degree[Columns]{};
        for (int j = 0; j < g.size(); ++j)
            ++degree[g.edge[j].col];
        int *scores = pick + 24;
        memset(pick, 0, 48 * sizeof(int));
        for (int c = 0; c < g.ncol(); c++)
            for (int lane = 0; lane < z; lane++) {
                int i = c * z + lane;
                if (i < g.K * z && (i >= f.k || f.pinned(i)))
                    continue;
                int at = 2 * c * z + ((lane + z - p.shift[c]) & (z - 1));
                int score = 32768 + degree[c] * (small ? 4 : 20) - std::abs(int(x[at]));
                int j = wanted - 1;
                if (score <= scores[j])
                    continue;
                while (j && scores[j - 1] < score) {
                    scores[j] = scores[j - 1];
                    pick[j] = pick[j - 1];
                    --j;
                }
                scores[j] = score;
                pick[j] = at;
            }
    }
    static bool run(const Graph &g, const Plan &p, const Frame &f, const Params &t, const Llr *y, Byte *space,
                    Stats &s, Byte *hist, int gain = 32) {
        const int k = f.k, n = f.n, z = g.Z, N = g.ncol(), m = bytes(k);
        assert(z % L == 0 || (small && z == 32));
        T *x = (T *)space, *msg = x + 2 * z * p.slots, *buf = msg + g.size() * z;
        auto pos = [&](int i) {
            int c = i / z;
            return 2 * z * c + (i % z + z - p.shift[c]) % z;
        };
        auto reset = [&]() __attribute__((noinline)) {
            memset(x, 0, (2 * p.slots + g.size()) * z * sizeof(T));
            auto channel = [&](int v) {
                v = std::max(v, -127);
                return (v * (small ? t.scale : gain) + 8 + (v >> 31)) >> 4;
            };
            if (k < g.K * z)
                for (int c = 0; c < g.K; c++)
                    std::fill_n(x + 2 * z * c, z, small ? -128 : 12000);
            auto fill = [&](int col, int count, const Llr *src) {
                for (int c = 0; c * z < count; c++) {
                    int len = std::min(z, count - c * z), cut = p.shift[c + col];
                    T *dest = x + 2 * z * (c + col);
                    int i = 0;
#ifdef WIDE
                    if constexpr (small) {
                        if (len == 128) {
                            for (; i < 128; i += 32) {
                                __m256i a = _mm256_loadu_si256((const __m256i *)(src + c * z + i));
                                auto w = _mm512_cvtepi8_epi16(_mm256_max_epi8(a, _mm256_set1_epi8(-127)));
                                auto v = _mm512_mullo_epi16(w, _mm512_set1_epi16(t.scale));
                                v = _mm512_add_epi16(
                                    v, _mm512_add_epi16(_mm512_set1_epi16(8), _mm512_srai_epi16(w, 15)));
                                _mm256_storeu_si256((__m256i *)(dest + z - cut + i),
                                                    _mm512_cvtepi16_epi8(_mm512_srai_epi16(v, 4)));
                            }
                            memcpy(dest, dest + z, z - cut);
                        }
                    }
#endif
                    for (; i < len; i++)
                        dest[i - cut + (i < cut ? z : 0)] = channel(src[c * z + i]);
                }
            };
            fill(0, k, y);
            if (f.gate.opts.known_mask)
                for (int i = 0; i < k; ++i)
                    if (f.pinned(i))
                        x[pos(i)] = (f.bit(i) ? -1 : 1) * (small ? 127 : 12000);
            if (n - k == g.P * z)
                fill(g.K, n - k, y + k);
            else
                for (int i = 0; i < n - k; i++)
                    x[pos(g.K * z + i * g.P * z / (n - k))] = channel(y[k + i]);
            for (int c = 0; c < N; c++)
                memcpy(x + (2 * c + 1) * z, x + 2 * c * z, z * sizeof(T));
        };
        auto sweep_for = [&](int count, bool measure, bool exact) {
#ifdef WIDE
            if (z == 32)
                return sweep<32>(x, msg, buf, p, g, count, t, s, measure, exact);
            if (z == 128)
                return sweep<128>(x, msg, buf, p, g, count, t, s, measure, exact);
            assert(z == 64);
            return sweep<64>(x, msg, buf, p, g, count, t, s, measure, exact);
#elif defined(__AVX2__) || BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 5
            if (z == 64)
                return sweep<64>(x, msg, buf, p, g, count, t, s, measure, exact);
            if constexpr (small) {
                if (z == 128)
                    return sweep<128>(x, msg, buf, p, g, count, t, s, measure, exact);
            }
            return sweep<0>(x, msg, buf, p, g, count, t, s, measure, exact);
#else
            return sweep<0>(x, msg, buf, p, g, count, t, s, measure, exact);
#endif
        };
        auto advance = [&](int count, bool measure = false, bool exact = false) __attribute__((noinline)) {
            const int stop = s.steps + count;
            for (;;) {
                int bad = sweep_for(stop - s.steps, measure, exact);
                if (bad || !f.gate.opts.known_mask)
                    return bad;
                // A clipped posterior may pass every check while violating
                // an input constraint. Restore both copies before resuming.
                for (int i = 0; i < k; ++i) {
                    if (!f.pinned(i))
                        continue;
                    int at = pos(i);
                    if ((x[at] < 0) != f.bit(i)) {
                        x[at] = x[at + z] = T((f.bit(i) ? -1 : 1) * (small ? 127 : 12000));
                        ++bad;
                    }
                }
                if (!bad || s.steps >= stop)
                    return bad;
            }
        };
        auto pack = [&](Byte *out) __attribute__((noinline)) {
            memset(out, 0, m);
            {
                for (int c = 0; c < g.K; c++) {
                    auto u = x + 2 * c * z + (z - p.shift[c]);
                    int len = std::min(z, k - c * z), i = 0;
#ifdef WIDE
                    if constexpr (small) {
                        if (z == 32 && len == 32) {
                            auto bits = _mm256_movepi8_mask(_mm256_loadu_si256((const __m256i *)u));
                            memcpy(out + c * 4, &bits, 4);
                            i = 32;
                        }
                    }
                    for (; i + L <= len; i += L) {
                        if constexpr (small) {
                            auto bits = _mm512_movepi8_mask((__m512i)load(u + i));
                            memcpy(out + (c * z + i) / 8, &bits, 8);
                        } else {
                            auto bits = _mm512_movepi16_mask((__m512i)load(u + i));
                            memcpy(out + (c * z + i) / 8, &bits, 4);
                        }
                    }
#endif
                    for (; i < len; i++)
                        if (u[i] < 0)
                            flip(out, c * z + i);
                }
            }
            // An exact input constraint dominates a clipped sum, even
            // when all incident checks favor the opposite sign.
            if (f.gate.opts.known_mask)
                for (int i = 0; i < k; ++i)
                    if (f.pinned(i) && f.bit(i) != get(out, i))
                        flip(out, i);
        };
        auto offer = [&](bool closed, bool primary = false) {
            if (!closed && !primary && (f.assembly || !f.gate.opts.verify_cb || f.defer()))
                return false;
            pack(hist);
            return f.offer(hist, closed, primary);
        };
        if (!s.steps)
            reset();
        const int cap = (f.assembly || n != 2048) && (f.gate.opts.flags & BOBCAT_FLAG_LOW_RAM_32K)
                            ? f.gate.low_limit(t.cap)
                            : t.cap;
        // A failed partition primary needs precisely its sweep-16
        // state for the branch search. Save it while passing through.
        const bool checkpoint = f.assembly && t.branches && !f.gate.opts.known_mask;
        if (checkpoint) {
            if (!advance(16))
                return offer(true, true);
            memcpy(buf + Degree * (64 + z), x, (buf - x) * sizeof(T));
        }
        int samples = f.assembly ? 1 : t.mode == 4 ? 2 : small && t.mode < 2 ? 3 : 8;
        for (int j = 1; j <= samples; j++) {
            int count = (cap * j + samples - 1) / samples - s.steps;
            if (count <= 0)
                continue;
            bool closed = !advance(count);
            if (offer(closed, true))
                return true;
            if (closed)
                break;
        }
        if (!t.branches)
            return false;
        // A pinned run needs the original exact replay and pin checks.
        T *saved = buf + Degree * (64 + z);
        Byte *deferred_buf = (Byte *)(saved + (buf - x));
        int *pick = (int *)(deferred_buf + N * z);
        const int size = (buf - x) * sizeof(T);
        int initial = 0;
        if (checkpoint) {
            for (int r = 0; r < g.rows(); ++r)
                initial += residual(g, p, saved, r);
        } else {
            reset();
            initial = advance(16, true, true);
            if (offer(!initial))
                return true;
            memcpy(saved, x, size);
        }
        rank(g, p, saved, f, pick, 2 * ((t.branches + 3) / 4));
        // Reserve up to four packed messages so the verifier sees all
        // BALANCED endpoints before any DEEP tail, including at small caps.
        int deferred = 0;
        assert(!f.balanced || (!f.assembly && f.balanced->branches * m <= N * z));
        int begin = s.steps;
        for (int b = 0; b < t.branches; b++) {
            if (f.balanced && b == f.balanced->branches) {
                f.gate.stage = BOBCAT_EFFORT_DEEP;
                for (int j = 0; j < deferred; ++j)
                    if (f.gate.offer(deferred_buf + j * m))
                        return true;
            }
            int left = t.budget ? t.budget - (s.steps - begin) : t.length;
            if (left < t.early || left <= 0)
                break;
            memcpy(x, saved, size);
            for (int i = 0; i < 2; i++) {
                int at = pick[2 * (b / 4) + i];
                int delta = ((b >> i) & 1) ? -t.amplitude : t.amplitude;
                int value = x[at] + delta;
                if constexpr (small)
                    value = std::max(-127, std::min(127, value));
                x[at] = x[at + z] = T(value);
            }
            int len = std::min(t.length, left);
            int bad;
            // The short retries are prefixes of the corresponding DEEP
            // branches. Offer their endpoints without restarting the search.
            const bool shared = f.balanced && b < f.balanced->branches;
            if (t.early) {
                bad = advance(t.early, true);
                int limit = t.cut < 0 ? (-t.cut * initial) / 100 : t.cut;
                if (bad && bad <= limit && len > t.early) {
                    int stop = shared ? std::min(len, f.balanced->length) : len;
                    bad = advance(stop - t.early);
                    if (bad && stop < len) {
                        if (offer(false))
                            return true;
                        advance(len - stop);
                        pack(deferred_buf + deferred++ * m);
                        continue;
                    }
                }
            } else
                bad = advance(len);
            if (offer(!bad))
                return true;
        }
        return false;
    }
};

int scratch(const Graph &g, int k, const Params &t, const Plan &p) {
    int z = g.Z, N = g.ncol();
    // Word mode uses the actual prepared slot count. Keep the original
    // byte-mode admission bound for the 128-lane fallback.
    int slots = t.mode == 3 ? p.slots : z == 128 ? 2 * N + Degree : N;
    int d = 0;
    for (int r = 0; r < g.rows(); r++)
        d = std::max(d, g.start[r + 1] - g.start[r]);
    int state = (2 * slots + g.size()) * z, width = t.mode == 3 ? 2 : 1;
    int work = t.branches ? 2 * state + Degree * (64 + z) : state + d * (64 + z);
    return stateOffset(k) + width * work + (t.branches ? N * z + 192 : 0);
}
#include "fec_half_z64.inl"
// When the doubled column bank would exceed L1, use natural column
// orientation in 16-bit Q4 posteriors with damped sum-product extrinsics
// (exact 8-bit extrinsics where 32 KiB permits, or 8-level Q4 nibbles).
static __attribute__((noinline)) bool narrow(const Graph &g, int n, int k, const Channel &y, Byte *mem,
                                             Gate &gate) {
    const int z = g.Z;
    const int x_bytes = 2 * g.ncol() * z;
    const bool byte_msg = (x_bytes + g.size() * z <= 32768);
    const int m_bytes = byte_msg ? (g.size() * z) : (g.size() * z / 2);
    assert(x_bytes + m_bytes <= 32768);
    memset(mem, 0, x_bytes + m_bytes);
    auto *x = reinterpret_cast<int16_t *>(mem);
    auto *links = mem + x_bytes;
    Byte out[512];

    auto pinned = [&](int i) { return gate.opts.known_mask && i < k && get(gate.opts.known_mask, i); };
    uint64_t editable[Columns * 2]{};
    auto mark_edit = [&](int pos) { editable[pos >> 6] |= uint64_t(1) << (pos & 63); };
    auto is_edit = [&](int pos) { return int((editable[pos >> 6] >> (pos & 63)) & 1); };
    for (int i = 0; i < g.K * z; i++)
        x[i] = 2048;
    for (int i = 0; i < k; i++) {
        int pos = g.pos(i, k);
        if (pinned(i)) {
            x[pos] = get(gate.opts.known_bits, i) ? -2048 : 2048;
        } else {
            x[pos] = int16_t((std::max(-127, int(y[i])) * 17 + 8) >> 4);
            mark_edit(pos);
        }
    }
    for (int i = 0; i < n - k; i++) {
        int pos = g.K * z + i * g.P * z / (n - k);
        int scaled = (std::max(-127, int(y[k + i])) * 17 + 8) >> 4;
        x[pos] = int16_t(std::clamp(int(x[pos]) + scaled, -2048, 2048));
    }

    static constexpr int8_t q4_lvl[8] = {0, 2, 5, 9, 15, 23, 34, 50};
    static constexpr int8_t q4_cut[7] = {1, 4, 7, 12, 19, 29, 42};
    const int limit = gate.low_limit(72);
    auto closed = [&]() {
        for (int r = 0; r < g.rows(); r++)
            for (int l = 0; l < z; l++) {
                int check = 0;
                for (int j = g.start[r]; j < g.start[r + 1]; ++j) {
                    auto a = g.edge[j];
                    check ^= x[a.col * z + ((l + a.shift) & (z - 1))] < 0;
                }
                if (check)
                    return false;
            }
        return true;
    };
    for (int it = 1; it <= limit; it++) {
        for (int r = 0; r < g.rows(); r++)
            for (int l = 0; l < z; l++) {
                int sg = 0, sum_phi = 0, at[Degree], v[Degree], old_e[Degree], c_phi[Degree];
                int start = g.start[r], d = g.start[r + 1] - start;
                for (int j = 0; j < d; ++j) {
                    auto a = g.edge[start + j];
                    at[j] = a.col * z + ((l + a.shift) & (z - 1));
                    int p = (start + j) * z + l;
                    int prev;
                    if (byte_msg) {
                        prev = reinterpret_cast<const int8_t *>(links)[p];
                    } else {
                        int nib = (links[p / 2] >> (4 * (p % 2))) & 15;
                        prev = (nib & 8) ? -int(q4_lvl[nib & 7]) : int(q4_lvl[nib & 7]);
                    }
                    old_e[j] = prev;
                    v[j] = x[at[j]] - prev;
                    sg ^= v[j] < 0;
                    c_phi[j] = half_z64::phi[smaller(63, std::abs(v[j]))];
                    sum_phi += c_phi[j];
                }
                for (int j = 0; j < d; j++) {
                    int t = smaller(4096, sum_phi - c_phi[j]);
                    int idx = std::min({t, 63, 10 + (t >> 2), 21 + (t >> 4), 37 + (t >> 6)});
                    int mag_h = half_z64::hi[idx] - (t >= half_z64::cut[idx]);
                    bool neg = sg ^ (v[j] < 0);
                    if (old_e[j] && (neg != (old_e[j] < 0)))
                        mag_h -= mag_h >> 1;
                    int p = (start + j) * z + l;
                    int h;
                    if (byte_msg) {
                        h = neg ? -mag_h : mag_h;
                        reinterpret_cast<int8_t *>(links)[p] = int8_t(h);
                    } else {
                        int qi = 0;
                        while (qi < 7 && mag_h >= q4_cut[qi])
                            ++qi;
                        int nib = (neg && qi) ? (8 | qi) : qi;
                        int s = 4 * (p % 2);
                        links[p / 2] = uint8_t((links[p / 2] & ~(15 << s)) | (nib << s));
                        h = neg ? -int(q4_lvl[qi]) : int(q4_lvl[qi]);
                    }
                    if (is_edit(at[j]) || at[j] >= g.K * z)
                        x[at[j]] = int16_t(std::clamp(v[j] + h, -4096, 4096));
                }
            }
        if (it == limit || (it % 4 == 0 && ((gate.opts.verify_cb && gate.cap > 1) || closed()))) {
            memset(out, 0, bytes(k));
            for (int i = 0; i < k; i++)
                if (x[g.pos(i, k)] < 0)
                    flip(out, i);
            if (gate.offer(out))
                return true;
        }
    }
    return false;
}
static __attribute__((noinline)) bool decode(int n, int k, const Channel &y, Byte *mem, Gate &gate, bool low,
                                             bool greedy, int i, const Byte *cached) {
    auto &g = matched_graph(n, k);
    y.pack(0, k, mem);
    if (greedy || !gate.opts.verify_cb || gate.cap == 1) {
        Byte cw[1024];
        encode(g, n, k, mem, cw);
        int j = 0;
        while (j < n && (!greedy || y[j]) && get(cw, j) == (y[j] < 0))
            ++j;
        if (j == n && gate.offer(mem))
            return true;
        if (greedy)
            return false;
    } else if (gate.offer(mem))
        return true;
    if (low && g.Z == 128) {
        gate.stage = gate.opts.effort;
        return narrow(g, n, k, y, mem, gate);
    }
    // Put an expanded hard channel at the end of the workspace. The
    // 32-lane compact schedule uses at most 29376 bytes for n <= 2112.
    // The 64-lane compact schedules use at most 25728 for n <= 4096.
    constexpr int full = BOBCAT_SCRATCH_MAX_DEFAULT_BYTES;
    int available = (low ? BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES : full) - (y.soft ? 0 : (n + 63) & ~63);
    const Llr *q = y.soft;
    if (!q) {
        auto hard = reinterpret_cast<Llr *>(mem + available);
        for (int j = 0; j < n; j++)
            hard[j] = y[j];
        q = hard;
    }
    // A DEEP miss can resume byte decoding without replaying ULTRA_FAST.
    // Each state fits in half the default workspace, including retry storage.
    constexpr int half = BOBCAT_SCRATCH_MAX_DEFAULT_BYTES / 2;
    const bool complete =
        gate.opts.verify_cb && !low && gate.opts.effort == BOBCAT_EFFORT_DEEP && i >= 0 && i <= 4;
    // With a single verification call, keep the same DEEP estimate as
    // the no-callback path until a closure or the end of refinement.
    const bool defer = Frame{n, k, gate}.defer();
    const bool retry =
        n == 8192 && k == 4096 && !low && !gate.opts.known_mask && gate.opts.effort == BOBCAT_EFFORT_DEEP;
    Stats s, byte_stats;
    const Params *previous = nullptr;
    Params reduced;
    Plan p;
    for (int effort = low     ? 4
                      : retry ? 0
                              : gate.first_effort();
         effort <= (low ? 4 : int(gate.opts.effort)); ++effort) {
        gate.stage = low ? gate.opts.effort : static_cast<bobcat_effort_t>(effort);
        Frame f{n, k, gate};
        if (gate.opts.verify_cb && effort == BOBCAT_EFFORT_BALANCED &&
            gate.opts.effort == BOBCAT_EFFORT_DEEP && schedule(i, effort).mode == 3 &&
            schedule(i, effort).branches) {
            f.balanced = &schedule(i, effort);
            ++effort;
        }
        if (retry && !gate.opts.verify_cb && (effort == 1 || effort == 2))
            continue;
        const auto &preset = schedule(i, effort);
        if (retry && effort == BOBCAT_EFFORT_DEEP) {
            reduced = preset;
            reduced.cap = 112;
            reduced.branches = 0;
        }
        const Params &t = (retry && effort == BOBCAT_EFFORT_DEEP) ? reduced : preset;
        // Resume only compatible primary sweeps. Retry states cannot be resumed.
        if (!previous || (t.mode == 3) != (previous->mode == 3) || previous->branches ||
            t.gap != previous->gap || t.damp != previous->damp || t.scale != previous->scale ||
            t.order != previous->order) {
            s.steps = 0;
            if (cached)
                memcpy(&p, cached + sizeof(Plan) * effort, sizeof p);
            else
                prepare(g, p, t, k);
        }
        assert(scratch(g, k, t, p) <= (complete ? half : available));
        assert(!complete || effort || half + scratch(g, k, t, p) <= available);
        previous = &t;
        auto state = mem + stateOffset(k) + (complete && effort == 0 ? half : 0);
        if (t.mode == 3 ? BP<int16_t>::run(g, p, f, t, q, state, s, mem)
                        : BP<int8_t>::run(g, p, f, t, q, state, s, mem))
            return true;
        if (complete && effort == 0)
            byte_stats = s;
    }
    if (complete) {
        if (cached)
            memcpy(&p, cached, sizeof p);
        else
            prepare(g, p, presets[i][0], k);
        gate.stage = BOBCAT_EFFORT_DEEP;
        Frame f{n, k, gate};
        for (const auto &t : byte_completion[i]) {
            assert(half + scratch(g, k, t, p) <= available);
            if (BP<int8_t>::run(g, p, f, t, q, mem + half + stateOffset(k), byte_stats, mem))
                return true;
        }
    }
    if (retry) {
        // A reverse sweep uses its own layout and freshly initialized
        // messages. Reuse the local plan after its final forward pass.
        constexpr Params reverse{3, 128, 36, 1, 7, 1};
        prepare(g, p, reverse, k);
        gate.stage = BOBCAT_EFFORT_DEEP;
        Stats restart;
        Frame f{n, k, gate};
        assert(scratch(g, k, reverse, p) <= half);
        if (BP<int16_t>::run(g, p, f, reverse, q, mem + stateOffset(k), restart, mem + half))
            return true;
    }
    return (!gate.opts.verify_cb || defer) && gate.offer(mem);
}

static __attribute__((noinline)) bool consistent(int n, int k, const Channel &y, Byte *code, bool greedy) {
    encode_partition(n, k, code, code);
    int j = 0;
    while (j < n && (!greedy || y[j]) && get(code, j) == (y[j] < 0))
        ++j;
    if (k % 8)
        code[k / 8] &= (1 << (k % 8)) - 1;
    return j == n;
}
// Compact the private schedule only. Each omitted systematic column
// carries +127 in the byte reduction. In bank[4] a systematic has at
// most three edges, so its word extrinsic is >= 12000 - 2*511, far
// above the output clip and correction range. Its canonical slot stays
// positive for residual checks. A partially sent column stays live.
static __attribute__((noinline)) void shorten(Plan &p, const Params &t, int k) {
    const auto &g = bank[4];
    int used = 0;
    for (int i = 0; i < g.rows(); ++i) {
        int r = i;
        if (t.order == 1)
            r = g.rows() - 1 - i;
        if (t.order == 2)
            r = (i & 1 ? (g.rows() + 1) / 2 : 0) + i / 2;
        int first = p.start[i];
        p.start[i] = used;
        for (int j = g.start[r]; j < g.start[r + 1]; ++j) {
            int c = g.edge[j].col;
            if (c >= g.K || c * g.Z < k)
                p.link[used++] = p.link[first + j - g.start[r]];
        }
    }
    p.start[g.rows()] = used;
}

// Solve the original lifted checks for the least reliable mother
// coordinates. The remaining hard signs are fixed. Require a unique,
// consistent solution and submit the repaired payload through Gate.
static __attribute__((noinline)) bool complete_partition(const Plan &p, const Frame &f, Byte *state,
                                                         Byte *mem) {
    const auto &g = bank[4];
    auto *x = reinterpret_cast<const int16_t *>(state);
    int bad = 0;
    for (int r = 0; r < g.rows(); ++r) {
        bad += BP<int16_t>::residual(g, p, x, r);
        if (bad > 128)
            return false;
    }

    using Row = half_z64::Row92;
    constexpr int S = 127, N = 69 * 64;
    struct Work {
        Row pivot[S];
        uint16_t bins[256], variable[S];
        Byte index[N], hard[N];
    };
    static_assert(sizeof(Work) <= 16384);
    auto &w = *block::activate<Work>(mem);
    memset(&w, 0, sizeof w);
    auto value = [&](int i) {
        int c = i / 64;
        return x[128 * c + ((i + 64 - p.shift[c]) & 63)];
    };
    auto key = [&](int i) { return std::min(255, std::abs(int(value(i)))); };
    for (int i = 0; i < N; ++i) {
        w.hard[i] = value(i) < 0;
        if (i < f.k || i >= 2048)
            ++w.bins[key(i)];
    }
    int count = 0;
    for (auto &bin : w.bins) {
        int n = bin;
        bin = uint16_t(count);
        count += n;
    }
    for (int i = 0; i < N; ++i) {
        if (i >= f.k && i < 2048)
            continue;
        int j = w.bins[key(i)]++;
        if (j < S) {
            w.variable[j] = uint16_t(i);
            w.index[i] = Byte(j + 1);
        }
    }
    int rank = 0;
    for (int r = 0; r < g.rows(); ++r) {
        for (int l = 0; l < 64; ++l) {
            Row a{};
            int syn = 0;
            for (int j = g.start[r]; j < g.start[r + 1]; ++j) {
                auto [c, shift] = g.edge[j];
                int i = c * 64 + ((l + shift) & 63);
                syn ^= w.hard[i];
                if (w.index[i])
                    a.set_bit(w.index[i] - 1);
            }
            if (syn)
                a.set_bit(S);
            while (!a.zero()) {
                int j = a.first_bit();
                if (j == S)
                    return false;
                if (w.pivot[j].zero()) {
                    w.pivot[j] = a;
                    ++rank;
                    break;
                }
                a.xor_with(w.pivot[j]);
            }
        }
    }
    if (rank != S)
        return false;
    Row sol{};
    sol.set_bit(S);
    for (int i = S - 1; i >= 0; --i) {
        if (w.pivot[i].parity_and(sol)) {
            sol.set_bit(i);
            if (w.variable[i] < f.k)
                flip(f.assembly, w.variable[i]);
        }
    }
    return f.gate.offer(f.assembly);
}

// Preserve the entire verified prefix. An unverified open word stays
// in out until a retry closes and improves the wire correlation.
static __attribute__((noinline)) bool retry_partition(int n, int k, const Channel &y, const Llr *q,
                                                      Byte *out, Byte *mem, Plan &p, Gate &gate) {
    const auto &g = bank[4];
    const bool verified = gate.opts.verify_cb != nullptr;
    const int offset = stateOffset(k);
    Byte *trial = mem + offset, *state = trial + offset;
    Byte *aux = mem + 131072;
    auto score = [&](const Byte *word) {
        encode(g, n, k, word, aux);
        int sum = 0;
        for (int j = 0; j < n; ++j)
            sum += get(aux, j) ? -y[j] : y[j];
        return sum;
    };
    bool scored = false;
    int best = 0;
    const bool high = 2 * k > n;
    const int sweeps = verified ? (high ? 78 : 108) : (high ? 34 : 48);
    for (int order = 1; order <= 2; ++order) {
        // Reverse first, then interleave the two halves.
        bool reduced = (order == 1) != high;
        Params retry{3, sweeps, reduced ? 30 : 34, 1, 7, order};
        prepare(g, p, retry, k);
        shorten(p, retry, k);
        assert(2 * offset + scratch(g, k, retry, p) <= 131072);
        Stats s;
        Frame f{n, k, gate, trial};
        bool closed = BP<int16_t>::run(g, p, f, retry, q, state, s, mem, reduced ? 26 : 30);
        if (verified) {
            if (gate.offer(trial))
                return true;
            if (!closed && !gate.opts.known_mask && complete_partition(p, f, state, aux))
                return true;
        } else if (closed) {
            if (!scored) {
                best = score(out);
                scored = true;
            }
            int value = score(trial);
            if (value > best) {
                best = value;
                memcpy(out, trial, bytes(k));
            }
        }
    }
    return !verified && gate.offer(out);
}

static __attribute__((noinline)) bool decode_partition(int n, int k, const Channel &y, Byte *mem, Gate &gate,
                                                       bool low, bool greedy, const Byte *cached) {
    y.pack(0, k, mem);
    bool single = !gate.opts.verify_cb || gate.cap == 1;
    if ((single || greedy) && consistent(n, k, y, mem, greedy) && gate.offer(mem))
        return true;
    if (greedy)
        return false;
    Byte *out = mem;
    if (!single && gate.offer(out))
        return true;
    mem += stateOffset(k);
    Partition parts(n, k);
    const auto &g = bank[4];
    Llr q[4096];
    auto observation = [&](int i) {
        int sum = y[i];
        for (i += parts.period; i < n; i += parts.period)
            sum += y[i];
        return Llr(std::clamp(sum, -127, 127));
    };
    // For a single stripe the three byte presets differ only in their
    // iteration limit. Resume open states at the exact effort boundaries.
    const bool stripe = !low && n <= 2048;
    Stats progress;
    for (int effort = low ? 4 : gate.first_effort(); effort <= (low ? 4 : int(gate.opts.effort)); ++effort) {
        const Params &t = general[effort];
        gate.stage = low ? gate.opts.effort : static_cast<bobcat_effort_t>(effort);
        Plan p;
        if (cached)
            memcpy(&p, cached + sizeof(Plan) * effort, sizeof p);
        else
            prepare(g, p, t, 0);
        if (stripe)
            shorten(p, t, k);
        bool closed = false;
        for (int a = 0; a < parts.count; a++) {
            auto b = parts.span(k, a);
            for (int j = 0; j < b.length; j++)
                q[j] = observation(b.first + j);
            for (int j = 0; j < b.checks; j++)
                q[b.length + j] = observation(b.parity + j);
            assert(stateOffset(k) + scratch(g, b.length, t, p) <= (low ? 32768 : 524288));
            Frame f{b.length + b.checks, b.length, gate, out, b.first};
            p.unshortened = b.length == g.K * g.Z;
            Stats s;
            auto state = mem + stateOffset(b.length);
            if (t.mode == 3)
                closed = BP<int16_t>::run(g, p, f, t, q, state, s, mem);
            else if (stripe) {
                if (BP<int8_t>::run(g, p, f, t, q, state, progress, mem))
                    progress.steps = 0;
            } else
                BP<int8_t>::run(g, p, f, t, q, state, s, mem);
        }
        const bool verified = gate.opts.verify_cb != nullptr;
        if ((verified || closed || !stripe || t.mode != 3) && gate.offer(out))
            return true;
        if (stripe && t.mode == 3)
            return retry_partition(n, k, y, q, out, mem, p, gate);
    }
    return false;
}
#include "fec_high_rate.inl"
#if defined(WIDE) || (defined(__ARM_NEON) && BOBCAT_FEC_TU_ISA == 4) || \
    (defined(__wasm_simd128__) && BOBCAT_FEC_TU_ISA == 5 && BOBCAT_ENABLE_REGIME_LDPC && BOBCAT_MAX_BLOCK > 640)
#define BOBCAT_HAS_RATE_SWEEPS
#endif
#include "fec_rate_decode.inl"
#undef BOBCAT_HAS_RATE_SWEEPS
#undef WIDE
#undef SCALAR
} // namespace ldpc
