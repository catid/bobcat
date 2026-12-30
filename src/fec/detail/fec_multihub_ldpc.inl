// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause

namespace multihub {
#if BOBCAT_FEC_TU_ISA == 0
#define SCALAR
#elif BOBCAT_FEC_TU_ISA == 3
#define WIDE
#endif
// Align each group of six check inputs by rotating their circulants.
// The padded suffix is discarded before the inverse rotation.
template <class T> inline void transfer(T *dst, const T *src, int z, int s) {
    memcpy(dst, src + s, (z - s) * sizeof(T));
    memcpy(dst + z - s, src, s * sizeof(T));
}
namespace compressed {
#ifdef SCALAR
using V = int;
constexpr int L = 1;
inline V load(const Llr *p) {
    return *p;
}
inline void store(Llr *p, V v) {
    *p = v;
}
inline V splat(int v) {
    return v;
}
inline V mag(V v) {
    return std::abs(v);
}
inline V add(V a, V b) {
    return smaller(127, bounded_max(-127, a + b));
}
inline V diffSat(V a, V b) {
    return add(a, -b);
}
inline V quarter(V v) {
    return v >> 2;
}
#else
#ifdef WIDE
constexpr int L = 64;
#elif defined(__AVX2__)
constexpr int L = 32;
#else
constexpr int L = 16;
#endif
using V = signed char __attribute__((vector_size(L)));
inline V load(const Llr *p) {
    V v;
    memcpy(&v, p, L);
    return v;
}
inline void store(Llr *p, V v) {
    memcpy(p, &v, L);
}
inline V splat(int x) {
    return V{} + Llr(x);
}
inline V clip(V x) {
#ifdef __ARM_NEON
    return vmaxq_s8(x, vdupq_n_s8(-127));
#elif defined(WIDE)
    return (V)_mm512_max_epi8((__m512i)x, _mm512_set1_epi8(-127));
#else
    return x < splat(-127) ? splat(-127) : x;
#endif
}
inline V quarter(V x) {
    return (V)(((unsigned short __attribute__((vector_size(L))))x) >> 2) & splat(31);
}
#ifdef __wasm_simd128__
inline V mag(V a) {
    return (V)wasm_i8x16_abs((v128_t)a);
}
inline V add(V a, V b) {
    return clip((V)wasm_i8x16_add_sat((v128_t)a, (v128_t)b));
}
inline V diffSat(V a, V b) {
    return clip((V)wasm_i8x16_sub_sat((v128_t)a, (v128_t)b));
}
#elif defined(__ARM_NEON)
inline V mag(V a) {
    return vabsq_s8(a);
}
inline V add(V a, V b) {
    return clip(vqaddq_s8(a, b));
}
inline V diffSat(V a, V b) {
    return clip(vqsubq_s8(a, b));
}
#else
#ifdef WIDE
#define OP(x) _mm512_##x
using Reg = __m512i;
#elif defined(__AVX2__)
#define OP(x) _mm256_##x
using Reg = __m256i;
#else
#define OP(x) _mm_##x
using Reg = __m128i;
#endif
inline V mag(V a) {
    return (V)OP(abs_epi8)((Reg)a);
}
inline V add(V a, V b) {
    return clip((V)OP(adds_epi8)((Reg)a, (Reg)b));
}
inline V diffSat(V a, V b) {
    return clip((V)OP(subs_epi8)((Reg)a, (Reg)b));
}
#endif
#endif
inline V sub(V x, V m) {
    return diffSat(x, m);
}
inline V mn(V a, V b) {
    return a < b ? a : b;
}
inline V positive(V x) {
    return x < splat(0) ? splat(0) : x;
}

// Gap-dependent offset at each binary reduction. Each true SIMD
// comparison is -1, so adding the masks subtracts the offset.
inline V pairmin(V a, V b) {
#ifdef __ARM_NEON
    V d = vabdq_s8(a, b);
#else
    V d = mag(a - b);
#endif
    V t = mn(a, b);
#ifdef WIDE
    Reg discount = _mm512_subs_epu8(_mm512_set1_epi8(2), (Reg)quarter(d));
    return (V)_mm512_subs_epu8((Reg)t, discount);
#elif defined(__wasm_simd128__)
    V discount = (V)wasm_u8x16_sub_sat((v128_t)splat(2), (v128_t)quarter(d));
    return (V)wasm_u8x16_sub_sat((v128_t)t, (v128_t)discount);
#elif defined(__ARM_NEON)
    auto discount = vqsubq_u8(vdupq_n_u8(2), vreinterpretq_u8_s8(vshrq_n_s8(d, 2)));
    return vreinterpretq_s8_u8(vqsubq_u8(vreinterpretq_u8_s8(t), discount));
#elif defined(SCALAR)
    return positive(t - (d < 4) - (d < 8));
#else
    return positive(t + (d < splat(4)) + (d < splat(8)));
#endif
}
inline V correct(V v) {
    return mn(v, splat(48));
}
inline V applied(V x, V sg, V v, V old) {
    auto neg = (sg ^ x) < splat(0);
    auto disagree = neg ? (old > splat(0)) : (old < splat(0));
#ifdef __ARM_NEON
    V half = vshrq_n_s8(v, 1);
#else
    V half = quarter(v + v);
#endif
    v -= disagree ? half : splat(0);
    return add(x, neg ? -v : v);
}
// Exclusion by pairs. Each output uses exactly the other five edges.
__attribute__((noinline)) static void update(int Z, Llr *dst, Llr *msg, V a, V b, V c, V d, V e, V f) {
    a = sub(a, load(msg));
    b = sub(b, load(msg + Z));
    c = sub(c, load(msg + 2 * Z));
    d = sub(d, load(msg + 3 * Z));
    e = sub(e, load(msg + 4 * Z));
    f = sub(f, load(msg + 5 * Z));
    V sg = a ^ b ^ c ^ d ^ e ^ f;
#ifdef __ARM_NEON
    asm("" : "+w"(sg));
#endif
#if !defined(SCALAR) && !defined(__wasm_simd128__) && !defined(WIDE) && !defined(__ARM_NEON)
    // Explicit row-arena staging on the 16-register targets.
    store(dst, a);
    store(dst + Z, b);
    store(dst + 2 * Z, c);
    store(dst + 3 * Z, d);
    store(dst + 4 * Z, e);
    store(dst + 5 * Z, f);
    asm volatile("" ::: "memory");
    for (int i = 0; i < 6; i += 2)
        store(dst + (6 + i / 2) * Z, pairmin(mag(load(dst + i * Z)), mag(load(dst + (i + 1) * Z))));
    asm volatile("" ::: "memory");
#pragma GCC unroll 1
    for (int i = 0; i < 6; i++) {
        V rest = pairmin(load(dst + (6 + (i / 2 + 1) % 3) * Z), load(dst + (6 + (i / 2 + 2) % 3) * Z));
        V x = load(dst + i * Z);
        V v = correct(pairmin(mag(load(dst + (i ^ 1) * Z)), rest));
        V out = applied(x, sg, v, load(msg + i * Z));
        store(msg + i * Z, out - x);
        if (i % 2 == 0)
            store(dst + 9 * Z, out);
        else {
            store(dst + (i - 1) * Z, load(dst + 9 * Z));
            store(dst + i * Z, out);
        }
    }
#else
    V ab = pairmin(mag(a), mag(b)), cd = pairmin(mag(c), mag(d)), ef = pairmin(mag(e), mag(f));
    auto put = [&](int i, V x, V y, V rest) __attribute__((always_inline)) {
#ifdef __ARM_NEON
        asm("" : "+w"(y));
#endif
        V v = correct(pairmin(mag(y), rest));
        V out = applied(x, sg, v, load(msg + i * Z));
        store(msg + i * Z, out - x);
        store(dst + i * Z, out);
    };
    V t = pairmin(cd, ef);
    put(0, a, b, t);
    put(1, b, a, t);
    asm volatile("" ::: "memory");
    t = pairmin(ab, ef);
    put(2, c, d, t);
    put(3, d, c, t);
    asm volatile("" ::: "memory");
    t = pairmin(ab, cd);
    put(4, e, f, t);
    put(5, f, e, t);
#endif
}

#undef OP
} // namespace compressed
namespace precise {
constexpr int clip = 511, DS = 2, T = 40, GAP = 42;
#ifdef SCALAR
using V = int;
constexpr int lanes = 1;
inline V mag(V a) {
    return std::abs(a);
}
inline V lo(V a, V b) {
    return smaller(a, b);
}
inline V splat(int a) {
    return a;
}
#else
#ifdef WIDE
constexpr int lanes = 32;
#elif defined(__AVX2__)
constexpr int lanes = 16;
#else
constexpr int lanes = 8;
#endif
using V = short __attribute__((vector_size(lanes * 2)));

inline V splat(int x) {
    return V{} + short(x);
}
#ifdef WIDE
inline V mag(V a) {
    return (V)_mm512_abs_epi16((__m512i)a);
}
#elif defined(__ARM_NEON)
inline V mag(V a) {
    return vabsq_s16(a);
}
#else
inline V mag(V a) {
    return a < splat(0) ? -a : a;
}
#endif
inline V lo(V a, V b) {
    return a < b ? a : b;
}
inline V load(const void *p) {
    V a;
    memcpy(&a, p, sizeof a);
    return a;
}
#ifdef WIDE
inline V indexVec(int offset) {
    alignas(64) static constexpr auto idx = []() {
        struct X {
            short a[128];
        };
        X x{};
        for (int i = 0; i < 128; i++)
            x.a[i] = i % 64;
        return x;
    }();
    return load(idx.a + offset);
}
#endif
#endif
inline V hi(V a, V b) {
    return a > b ? a : b;
}

#if defined(__ARM_NEON) && defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2","no-schedule-insns")))
#endif
static __attribute__((noinline)) void update(int Z, int16_t *dst, int16_t *msg) {
    V sg = splat(0);
    auto fetch = [](const int16_t *p) {
#ifdef SCALAR
        return int(*p);
#else
        return load(p);
#endif
    };
    auto read = [&](int i) { return fetch(dst + i * Z) - fetch(msg + i * Z); };
    auto emit = [&](int i, V x, V h) {
        auto neg = (sg ^ x) < splat(0);
        V prev = fetch(msg + i * Z);
        auto disagree = neg ? (prev > splat(0)) : (prev < splat(0));
        h -= disagree ? (h >> DS) : splat(0);
        V m = neg ? -h : h;
        V next = x + m;
#ifdef SCALAR
        msg[i * Z] = int16_t(m);
        dst[i * Z] = int16_t(next);
#else
        memcpy(msg + i * Z, &m, sizeof m);
        memcpy(dst + i * Z, &next, sizeof next);
#endif
    };
#if !defined(SCALAR) && !defined(__wasm_simd128__) && !defined(__ARM_NEON) && !defined(WIDE)
    auto slot = [&](int i) { return dst + i * Z; };
#endif
#if !defined(SCALAR) && !defined(__wasm_simd128__) && !defined(__ARM_NEON) && !defined(WIDE)
// Hold the extrinsics in the caller's row buffer on 16-register ISAs.
#define STAGED
    V m1 = splat(32767), m2 = m1, m3 = m1;
#pragma GCC unroll 1
    for (int i = 0; i < 6; i++) {
        V v = read(i);
        sg ^= v;
        memcpy(slot(i), &v, sizeof v);
        V x1 = mag(v), x2 = hi(m1, x1);
        m3 = lo(m3, hi(m2, x2));
        m2 = lo(m2, x2);
        m1 = lo(m1, x1);
    }
    asm volatile("" ::: "memory");
#else
    // Sort two triples, then merge only the first three order statistics.
    V v0 = read(0), lane_word_1 = read(1), lane_word_2 = read(2), v3 = read(3), v4 = read(4), v5 = read(5);
    sg = (v0 ^ lane_word_1) ^ (lane_word_2 ^ v3) ^ (v4 ^ v5);
    V a = mag(v0), b = mag(lane_word_1), c2 = mag(lane_word_2), d = mag(v3), e = mag(v4), f = mag(v5);
    V ab = lo(a, b), de = lo(d, e);
    V u = lo(ab, c2), v = lo(de, f);
    V s1 = lo(hi(a, b), hi(ab, c2)), s2 = lo(hi(d, e), hi(de, f));
    V m1 = lo(u, v), mc = hi(u, v), ms = lo(s1, s2), m2 = lo(mc, ms);
    V m3 = lo(hi(mc, ms), lo(hi(s1, s2), lo(hi(hi(a, b), c2), hi(hi(d, e), f))));
#endif
    auto gap = [&](V p, V q) {
#ifdef __ARM_NEON
        V delta = (V)vqsubq_u16((uint16x8_t)splat(GAP), (uint16x8_t)(q - p));
        return (V)vqsubq_u16((uint16x8_t)p, (uint16x8_t)(delta >> 2));
#else
        V delta = hi(splat(0), splat(GAP) - (q - p)) >> 2;
        V low = splat(0);
        return hi(low, p - delta);
#endif
    };
    V t1 = gap(m1, m2), t2 = gap(m2, m3), t3 = gap(m1, m3);
    // Third-neighbor penalty for outputs that retain both smallest elements.
    t1 = hi(splat(0), t1 - (hi(splat(0), splat(T) - (m3 - m1)) >> 3));
    t1 = lo(splat(clip), t1);
    t2 = lo(splat(clip), t2);
    t3 = lo(splat(clip), t3);
    auto send = [&](int i, V x0, V m) {
        V h1 = m == m2 ? t3 : t1;
        emit(i, x0, m == m1 ? t2 : h1);
    };
#ifdef STAGED
#pragma GCC unroll 1
    for (int i = 0; i < 6; i++) {
        V v = load(slot(i));
        send(i, v, mag(v));
    }
#undef STAGED
#else
    send(0, v0, a);
    send(1, lane_word_1, b);
    send(2, lane_word_2, c2);
    send(3, v3, d);
    send(4, v4, e);
    send(5, v5, f);
#endif
}
} // namespace precise
// Check reduction and writeback. The old delta is removed on both visits.
// Each row has distinct columns, including the two staircase parities.
namespace staircase_kernel {
#ifdef WIDE
constexpr int width = 64;
#elif defined(__AVX2__)
constexpr int width = 32;
#else
constexpr int width = 16;
#endif
template <class T> struct Arithmetic {
#ifdef SCALAR
    using V = int;
    static constexpr int L = 1;
#else
    typedef T V __attribute__((vector_size(width)));
    static constexpr int L = width / sizeof(T);
#endif
    static V load(const T *p) {
#ifdef SCALAR
        return *p;
#else
        V v;
        memcpy(&v, p, width);
        return v;
#endif
    }
    static void put(T *p, V v) {
#ifdef SCALAR
        *p = v;
#else
        memcpy(p, &v, width);
#endif
    }
    static V val(int x) { return V{} + T(x); }
    static V absval(V a) { return a < val(0) ? -a : a; }
    static V smaller(V a, V b) { return a < b ? a : b; }
    static V larger(V a, V b) { return a > b ? a : b; }
    static V add(V a, V b) {
        if constexpr (sizeof(T) == 2)
            return a + b;
#ifdef SCALAR
        return smaller(val(127), larger(val(-127), a + b));
#else
        using U = unsigned char __attribute__((vector_size(width)));
        V c = (V)((U)a + (U)b);
        V lim = a < val(0) ? val(-127) : val(127);
        return larger(val(-127), ((a ^ c) & (b ^ c)) < val(0) ? lim : c);
#endif
    }
    static __attribute__((noinline)) void row(T *x, T *msg, T *buf, Rate g, int r, int degree) {
        int z = g.z;
        for (int j = 0; j < degree; j++) {
            auto [c, s] = g.edge(r, j);
            auto p = x + c * z;
            memcpy(buf + j * z, p + s, (z - s) * sizeof(T));
            memcpy(buf + j * z + z - s, p, s * sizeof(T));
        }
        for (int w = 0; w < z; w += L) {
            V a = val(sizeof(T) == 1 ? 127 : 511), b = a, sign = val(0);
            for (int j = w; j < degree * z; j += z) {
                V v = add(load(buf + j), -load(msg + j));
                put(buf + j, v);
                sign ^= v;
                V t = absval(v);
                b = smaller(b, larger(a, t));
                a = smaller(a, t);
            }
            for (int j = w; j < degree * z; j += z) {
                V v = load(buf + j);
                V m = absval(v) == a ? b : a;
                m = larger(val(0), m - val((sizeof(T) == 1 ? 1 : 4) * (degree >= 40 ? 3 : 2)));
                V h = (sign ^ v) < val(0) ? -m : m;
                V y = add(v, h);
                put(msg + j, y - v);
                put(buf + j, y);
            }
        }
        for (int j = 0; j < degree; j++) {
            auto [c, s] = g.edge(r, j);
            auto p = x + c * z;
            memcpy(p + s, buf + j * z, (z - s) * sizeof(T));
            memcpy(p, buf + j * z + z - s, s * sizeof(T));
        }
    }
    static void sweep(Rate g, T *x, T *buf) {
        T *msg = x + g.k + g.rows * g.z;
        for (int r = 0; r < g.rows; r++) {
            int d = g.d + 1 + (r > 0);
            row(x, msg, buf, g, r, d);
            msg += d * g.z;
        }
    }
};
} // namespace staircase_kernel

template <class T> static bool rate_decode(Rate g, Channel y, Byte *out, Byte *mem, int limit, Gate &gate) {
    int n = g.k + g.rows * g.z;
    int state = n + (g.rows * (g.d + 2) - 1) * g.z;
    T *x = reinterpret_cast<T *>(mem);
    memset(x + n, 0, (state - n) * sizeof(T));
    for (int i = 0; i < n; i++)
        x[i] = sizeof(T) == 2 ? 2 * y[i] : (y[i] + (y[i] < 0 ? -1 : 1)) / 2;
    for (int j = 1; j <= limit; j++) {
        staircase_kernel::Arithmetic<T>::sweep(g, x, x + state);
        const bool stage_end = sizeof(T) == 1 && (j == 14 || j == 20);
        if (j != limit &&
            (!gate.opts.verify_cb || gate.cap == 1 || (!stage_end && j != 2 && j != 5 && j != 10)))
            continue;
        if constexpr (sizeof(T) == 1)
            gate.stage = j <= 14   ? BOBCAT_EFFORT_ULTRA_FAST
                         : j <= 20 ? BOBCAT_EFFORT_FAST
                                   : BOBCAT_EFFORT_BALANCED;
        for (int i = 0; i < g.k; i++)
            wire::formula::set_bit_bytes(out, i, x[i] < 0);
        if (gate.offer(out))
            return true;
    }
    return false;
}

#undef SCALAR
#undef WIDE
template <int W> static inline Word ring(const Word *p, int j, int shift) {
    if constexpr (W == 1)
        return std::rotr(*p, shift);
    unsigned a = (j + (unsigned(shift) >> 6)) & (W - 1);
    int t = shift & 63;
    return t ? ((p[a] >> t) | (p[(a + 1) & (W - 1)] << (64 - t))) : p[a];
}
// Anchor each auxiliary hub. Estimate hub zero after cancelling those
// estimates. A second set of votes removes isolated anchor errors.
template <int W>
__attribute__((noinline)) static int repair(const Stripe &h, int k, const Channel &y, Byte *out, Word *hard) {
    auto &g = *h.g;
    int K = g.K, C = K * 64 * W, H = g.h, R = K + H;
    Word *syn = hard + (2 * K + H) * W, *mask = syn + R * W;

    memcpy(hard, out, C / 8);
    y.pack(k, C, (Byte *)hard + C / 8);
    memset(hard + 2 * K * W, 0, H * W * 8);
    // Hub positions are punctured. Peel the singleton auxiliary rows
    // first, then cancel the anchors in the five independent votes.
    for (int i = 0; i < R; i++)
        for (int w = 0; w < W; w++) {
            Word v = 0;
            for (int j = 0; j < 6; j++) {
                auto [c, s] = g.edge[i * 6 + j];
                v ^= ring<W>(hard + c * W, w, s);
            }
            syn[i * W + w] = v;
        }
    memcpy(hard + (2 * K + 1) * W, syn + (K + 1) * W, (H - 1) * W * 8);
    for (int u = 0; u < H; u++)
        for (int w = 0; w < W; w++) {
            Word one = 0, two = 0, four = 0;
            for (int a = 0; a < 5; a++) {
                auto [i, s] = g.votes[u * 5 + a];
                Word v = ring<W>(syn + i * W, w, -s);
                for (int j = 0; j < 6; j++) {
                    auto [c, t] = g.edge[i * 6 + j];
                    if (c >= 2 * K && c != 2 * K + u)
                        v ^= ring<W>(hard + c * W, w, t - s);
                }
                Word carry = one & v;
                four |= two & carry;
                two ^= carry;
                one ^= v;
            }
            hard[(2 * K + u) * W + w] = four | (two & one);
        }
    memset(mask, 255, K * W * 8);
    Word *once = mask + K * W, *twice = once + K * W;
    if (W >= 8) {
        // Track unsatisfied checks separately for data and parity columns.
        // Reuse the vote planes for the two halves of the systematic graph.
        for (int pass = 0; pass < 12; pass++) {
            Word residual = 0;
            for (int r = 0; r < R; r++)
                for (int w = 0; w < W; w++) {
                    Word v = 0;
                    for (int j = 0; j < 6; j++) {
                        auto [c, s] = g.edge[6 * r + j];
                        v ^= ring<W>(hard + c * W, w, s);
                    }
                    residual |= syn[r * W + w] = v;
                }
            if (!residual) {
                if (!pass)
                    return 0;
                memcpy(out, hard, C / 8);
                return 1;
            }
            for (int begin = 0; begin < 2 * K; begin += K) {
                memset(mask, 255, K * W * 8);
                memset(once, 0, 2 * K * W * 8);
                for (int r = 0; r < R; r++)
                    for (int j = 0; j < 6; j++) {
                        auto [c, s] = g.edge[6 * r + j];
                        if (c < begin || c >= begin + K)
                            continue;
                        for (int w = 0; w < W; w++) {
                            int a = (c - begin) * W + w;
                            Word v = ring<W>(syn + r * W, w, -s);
                            twice[a] |= once[a] & v;
                            once[a] |= v;
                            mask[a] &= v;
                        }
                    }
                for (int j = 0; j < K * W; j++)
                    hard[begin * W + j] ^= (pass % 3 == 2 ? twice[j] : mask[j]);
            }
        }
        return -1;
    }
    if (W >= 4)
        memset(once, 0, 2 * K * W * 8);
    for (int i = 0; i < R; i++) {
        auto p = g.edge + i * 6;

        for (int w = 0; w < W; w++) {

            for (int j = 0; j < 6; j++) {
                auto [c, s] = p[j];
                if (c >= 2 * K)
                    syn[i * W + w] ^= ring<W>(hard + c * W, w, s);
            }
        }
        for (int j = 0; j < 6; j++)
            if (p[j].c < K)
                for (int w = 0; w < W; w++) {
                    int a = p[j].c * W + w;
                    Word v = ring<W>(syn + i * W, w, -p[j].s);
                    if (W >= 4) {
                        twice[a] |= once[a] & v;
                        once[a] |= v;
                    }
                    mask[a] &= v;
                }
    }
    int changes = 0;
    for (int i = 0; i < words(h.len); i++)
        for (Word m = W >= 4 ? twice[i] : mask[i]; m; m &= m - 1) {
            int j = i * 64 + first_set64(m);
            if (j < h.len && std::abs(int(y[h.start + j])) <= ((mask[i] >> (j % 64) & 1) ? 72 : 34)) {
                if (++changes > 256)
                    return -1;
                flip(out, h.start + j);
            }
        }
    return changes;
}

// A two-minimum check needs one exceptional edge. Store the six outgoing
// signs, the smallest edge index, and two 7-bit magnitudes in three bytes.
// With 32 columns of 128 bits and four hubs, beliefs and checks occupy
// 2*68*128 + 3*36*128 = 31,232 bytes. The output follows in the same arena.
static __attribute__((noinline)) bool compact_checks(const Stripe &h, int k, const Channel &y, Byte *out,
                                                      Byte *mem, size_t available, Gate &gate) {
    const auto &g = *h.g;
    const int z = g.z, C = g.K * z, rows = g.K + g.h, columns = (2 * g.K + g.h) * z;
    const size_t need = 2 * columns + 3 * rows * z;
    assert(need <= available);
    memset(mem, 0, need);
    auto *belief = reinterpret_cast<int16_t *>(mem);
    auto *checks = mem + 2 * columns;
    for (int i = 0; i < h.len; ++i)
        belief[i] = y[h.start + i];
    for (int i = h.len; i < C; ++i)
        belief[i] = 12000;
    for (int i = 0; i < h.par; ++i)
        belief[C + pickParity(C, h.par, i)] = y[k + h.offset + i];
    constexpr int sweeps = 96;
    for (int it = 1; it <= sweeps; ++it) {
        for (int r = 0; r < rows; ++r) {
            int index[6];
            for (int j = 0; j < 6; ++j)
                index[j] = g.edge[6*r+j].s;
            for (int a = 0; a < z; ++a) {
                Byte *record = checks + 3 * (r * z + a);
                const int prev = record[0] | (record[1] << 8) | (record[2] << 16);
                const int exception = (prev >> 6) & 7;
                int values[6], locations[6], signs = 0, parity = 0;
                int first = 32767, second = first, third = first, least = 0;
                for (int j = 0; j < 6; ++j) {
                    const int pos = g.edge[6*r+j].c * z + index[j];
                    locations[j] = pos;
                    if (++index[j] == z) index[j] = 0;
                    const int amplitude = (prev >> (exception == j ? 16 : 9)) & 127;
                    const int v = belief[pos] - ((prev >> j) & 1 ? -amplitude : amplitude);
                    values[j] = v;
                    parity ^= (v < 0);
                    signs |= (v < 0) << j;
                    const int mag = std::abs(v);
                    const int larger = bounded_max(first, mag);
                    third = smaller(third, bounded_max(second, larger));
                    second = smaller(second, larger);
                    if (mag < first) {
                        first = mag;
                        least = j;
                    }
                }
                if (parity) signs ^= 63;
                auto corrected = [](int a, int b) {
                    int penalty = bounded_max(0, 21 - (b - a)) >> 2;
                    return smaller(127, bounded_max(0, a - penalty));
                };
                const int normal = corrected(first, second);
                const int special = corrected(second, third);
                const int next = signs | (least << 6) | (normal << 9) | (special << 16);
                record[0] = Byte(next);
                record[1] = Byte(next >> 8);
                record[2] = Byte(next >> 16);
                for (int j = 0; j < 6; ++j) {
                    int mag = j == least ? special : normal;
                    belief[locations[j]] = int16_t(values[j] + ((signs >> j) & 1 ? -mag : mag));
                }
            }
        }
        if (it == sweeps || (h.B == 1 && gate.opts.verify_cb && gate.cap > 1 && it % 4 == 0)) {
            for (int i = 0; i < h.len; ++i)
                wire::formula::set_bit_bytes(out, h.start + i, belief[i] < 0);
            if (h.B == 1 && gate.offer(out)) return true;
        }
    }
    return false;
}

// Two bits per edge encode zero or a signed check vote. This keeps the
// same parity equations when full byte messages do not fit the arena.
template <bool packed>
static bool votes(const Stripe &h, int k, const Channel &y, Byte *out, Byte *mem, size_t available, Gate &gate) {
    const Graph &g = *h.g;
    const int z = g.z, C = g.K * z, R = g.K + g.h, N = (2 * g.K + g.h) * z;
    const int storage = packed ? N / 2 : N;
    const size_t need = storage + 6 * R * z / 4;
    assert(need <= available);
    Byte *messages = mem + storage;
    constexpr int weight = packed ? 2 : 12;
    constexpr int cutoff = packed ? 1 : 4;
    auto input = [](int q) {
        int v = smaller(20, bounded_max(-20, q));
        return packed ? (v + (v < 0 ? -3 : 3)) / 6 : v;
    };
    auto read = [&](int i) {
        if constexpr (!packed)
            return int(static_cast<Llr>(mem[i]));
        return int(((mem[i / 2] >> (4 * (i % 2))) & 15) ^ 8) - 8;
    };
    auto write = [&](int i, int v) {
        if constexpr (packed) {
            const int shift = 4 * (i % 2);
            v = smaller(7, bounded_max(-7, v));
            mem[i / 2] = (mem[i / 2] & ~(15 << shift)) | ((v & 15) << shift);
        } else
            mem[i] = smaller(127, bounded_max(-127, v));
    };
    memset(mem, 0, need);
    for (int i = 0; i < h.len; i++)
        write(i, input(y[h.start + i]));
    for (int i = h.len; i < C; i++)
        write(i, 64);
    for (int i = 0; i < h.par; i++)
        write(C + pickParity(C, h.par, i), input(y[k + h.offset + i]));
    for (int it = 0; it < 24; ++it) {
        for (int r = 0; r < R; r++)
            for (int a = 0; a < z; ++a) {
                int values[6], indices[6], minimal = 128, runner = 128, sign = 0;
                for (int j = 0; j < 6; j++) {
                    auto [c, s] = g.edge[6 * r + j];
                    int i = indices[j] = c * z + (s + a >= z ? s + a - z : s + a);
                    int t = (6 * r + j) * z + a;
                    int m = messages[t / 4] >> (2 * (t % 4)) & 3;
                    int v = values[j] = read(i) - (m == 1 ? weight : m == 2 ? -weight : 0);
                    sign ^= v;
                    int mag = std::abs(v);
                    runner = smaller(runner, bounded_max(mag, minimal));
                    minimal = smaller(minimal, mag);
                }
                for (int j = 0; j < 6; j++) {
                    int v = values[j], t = (6 * r + j) * z + a, shift = 2 * (t % 4);
                    int reliability = std::abs(v) == minimal ? runner : minimal;
                    int tag = reliability < cutoff ? 0 : (sign ^ v) < 0 ? 2 : 1;
                    messages[t / 4] = (messages[t / 4] & ~(3 << shift)) | (tag << shift);
                    write(indices[j], v + (tag == 1 ? weight : tag == 2 ? -weight : 0));
                }
            }
        for (int j = 0; j < h.len; j++)
            wire::formula::set_bit_bytes(out, h.start + j, read(j) < 0);
        if (h.B == 1 && (it == 23 || (gate.opts.verify_cb && gate.cap > 1)) && gate.offer(out))
            return true;
    }
    return false;
}

// Beliefs occupy the graph's columns. Six extrinsic messages per row
// follow, then a transient row buffer. Padding never crosses a circulant.
template <class T>
static bool iterate(const Stripe &h, int k, const Channel &y, Byte *out, Byte *mem, size_t available, int limit, int scale,
                    Gate &gate) {
    const Graph &g = *h.g;
    const int z = g.z, C = g.K * z, R = g.K + g.h;
    const int width = sizeof(T) == 1 ? 64 : 32;
    const int pitch = (z + width - 1) & -width;
    const int columns = (2 * g.K + g.h) * z;
    const size_t need = (columns + (6 * R + 10) * pitch) * sizeof(T);
    if (need > available)
        return false;
    T *x = reinterpret_cast<T *>(mem);
    memset(x, 0, need);
    T *messages = x + columns, *row = messages + 6 * R * pitch;
    auto channel = [=](int v) {
        if constexpr (sizeof(T) == 2)
            return 2 * v;
        int a = smaller(127, (std::abs(v) * scale + 8) / 16);
        return v < 0 ? -a : a;
    };
    for (int i = 0; i < h.len; ++i)
        x[i] = channel(y[h.start + i]);
    for (int i = h.len; i < C; ++i)
        x[i] = sizeof(T) == 1 ? 127 : 12000;
    for (int i = 0; i < h.par; ++i)
        x[C + pickParity(C, h.par, i)] = channel(y[k + h.offset + i]);
    auto pack = [&]() {
        for (int i = 0; i < h.len; ++i)
            wire::formula::set_bit_bytes(out, h.start + i, x[i] < 0);
    };
    const int lanes = sizeof(T) == 1 ? compressed::L : precise::lanes;
    for (int it = 1; it <= limit; ++it) {
        for (int r = 0; r < 6 * R; r += 6) {
            for (int j = 0; j < 6; j++) {
                auto [c, s] = g.edge[r + j];
                transfer(row + j * pitch, x + c * z, z, s);
            }
            for (int i = 0; i < z; i += lanes) {
                auto a = row + i;
                auto m = messages + r * pitch + i;
                if constexpr (sizeof(T) == 1) {
                    using compressed::load;
                    compressed::update(pitch, a, m, load(a), load(a + pitch), load(a + 2 * pitch),
                                       load(a + 3 * pitch), load(a + 4 * pitch), load(a + 5 * pitch));
                } else
                    precise::update(pitch, a, m);
            }
            for (int j = 0; j < 6; ++j) {
                auto [c, s] = g.edge[r + j];
                transfer(x + c * z, row + j * pitch, z, z - s);
            }
        }
        if (h.B == 1 && (it == limit || (it % 8 == 0 && gate.opts.verify_cb && gate.cap > 1))) {
            pack();
            if (gate.offer(out))
                return true;
        }
    }
    pack();
    return false;
}

static bool decode(int n, int k, Channel y, Byte *mem, Gate &gate, bool low, bool greedy) {
    int B = stripes(n, k);
    size_t size = low ? 32768 : 524288;
    const int reserve = (bytes(k) + 63) & -64;
    Byte *out = greedy ? mem : mem + size - reserve;
    y.pack(0, k, out);
    if (greedy) {
        Byte code[8192];
        encode(n, k, out, code);
        for (int i = 0; i < n; i++)
            if (!y[i] || get(code, i) != (y[i] < 0))
                return false;
        return gate.offer(out);
    }
    const bool single = !gate.opts.verify_cb || gate.cap == 1;
    if (single) {
        Byte code[8192];
        encode(n, k, out, code);
        int i = 0;
        while (i < n && get(code, i) == (y[i] < 0))
            ++i;
        if (i == n)
            return gate.offer(out);
    }
    if (high(n, k)) {
        if (!single && gate.offer(out))
            return true;
        Rate g = staircase(n, k);
        int e = gate.opts.effort;
        gate.stage = gate.opts.effort;
        if (e == 3 && !low) {
            if (!single && rate_decode<int8_t>(g, y, out, mem, 28, gate))
                return true;
            gate.stage = BOBCAT_EFFORT_DEEP;
            return rate_decode<int16_t>(g, y, out, mem, 40, gate);
        }
        // For the longest high-rate word the byte graph needs more
        // than 32 KiB. Use a packed syndrome and the three edge votes.
        if (!low || n + (g.rows * (g.d + 2) - 1 + g.d + 2) * g.z <= int(size) - reserve)
            return rate_decode<int8_t>(g, y, out, mem, e == 0 ? 14 : e == 1 ? 20 : 28, gate);
        for (int pass = 0; pass < 4; ++pass) {
            encode(n, k, out, mem);
            auto counts = mem + bytes(n);
            memset(counts, 0, k);
            for (int r = 0; r < g.rows; r++)
                for (int w = 0; w < g.z; w++) {
                    int i = k + r * g.z + w;
                    int syn = get(mem, i) ^ (y[i] < 0);
                    if (r)
                        syn ^= get(mem, i - g.z) ^ (y[i - g.z] < 0);
                    if (syn)
                        for (int j = 0; j < g.d; j++) {
                            auto [c, t] = g.edge(r, j);
                            ++counts[c * g.z + (w + t) % g.z];
                        }
                }
            for (int i = 0; i < k; i++)
                if (counts[i] == 3 && std::abs(y[i]) < 48)
                    flip(out, i);
            if (gate.offer(out))
                return true;
        }
        return false;
    }
    const int sent = n;
    n = mother(n, k);
    B = stripes(n, k);
    y.repeat = sent - n;
    y.period = n;
    if (tight(n, k) || k < B) {
        if (k < B) {
            memset(out, 0, bytes(k));
            for (int i = 0; i < k; ++i) {
                int sum = 0;
                for (int j = i; j < n; j += k)
                    sum += y[j];
                if (sum < 0)
                    flip(out, i);
            }
            return gate.offer(out);
        }
        // Three-check systematic columns. Iterate majority decisions
        // over the mismatching checks, refreshing the syndrome each pass.
        if (!single && gate.offer(out))
            return true;
        auto code = mem;
        for (int pass = 0; pass < 4; pass++) {
            encode(n, k, out, code);
            int changed = 0;
            for (int i = 0; i < k; i++) {
                int bad = 0, d = smaller(3, n - k);
                for (int j = 0; j < d; j++) {
                    int a = k + tap(n - k, i, j);
                    bad += get(code, a) != (y[a] < 0);
                }
                if (bad == d && std::abs(y[i]) <= 16 + pass * 12) {
                    flip(out, i);
                    ++changed;
                    for (int j = 0; j < d; j++)
                        flip(code, k + tap(n - k, i, j));
                }
            }
            if (changed && gate.offer(out))
                return true;
        }
        return single && gate.offer(out);
    }
    // The systematic slice is an admissible proposal when a verifier
    // can reject it without consuming the only attempt.
    if (!single && gate.offer(out))
        return true;
    auto first = stripe(n, k, 0);
    if (B == 1 && k == n - k && k == first.g->K * first.g->z && first.g->z % 64 == 0) {
        auto hard = reinterpret_cast<Word *>(mem);
        int changes = 0;
        switch (first.g->z) {
        case 64:
            changes = repair<1>(first, k, y, out, hard);
            break;
        case 128:
            changes = repair<2>(first, k, y, out, hard);
            break;
        case 256:
            changes = repair<4>(first, k, y, out, hard);
            break;
        case 512:
            changes = repair<8>(first, k, y, out, hard);
            break;
        case 1024:
            changes = repair<16>(first, k, y, out, hard);
            break;
        }
        if (changes > 0 && gate.offer(out))
            return true;
        if (changes)
            y.pack(0, k, out);
    }
    // Reuse the same arena across stripes. Only complete frames are offered.
    for (int effort = single ? int(gate.opts.effort) : 0; effort <= int(gate.opts.effort); ++effort) {
        gate.stage = static_cast<bobcat_effort_t>(effort);
        for (int b = 0; b < B; ++b) {
            const Stripe h = stripe(n, k, b);
            const int z = h.g->z;
            const auto &g = *h.g;
            const size_t byte_need = (2 * g.K + g.h) * z + (6 * (g.K + g.h) + 10) * ((z + 63) & -64);
            if (low && byte_need > size - reserve) {
                if ((!effort || single) && z <= 256) {
                    const size_t packed_need = (2 * (2 * g.K + g.h) + 3 * (g.K + g.h)) * z;
                    if (packed_need <= size - reserve) {
                        if (compact_checks(h, k, y, out, mem, size - reserve, gate))
                            return true;
                        continue;
                    }
                    const size_t need = (2 * g.K + g.h) * z + 6 * (g.K + g.h) * z / 4;
                    bool stop = need <= size - reserve ? votes<false>(h, k, y, out, mem, size - reserve, gate)
                                                       : votes<true>(h, k, y, out, mem, size - reserve, gate);
                    if (stop)
                        return true;
                }
            } else if (effort == 3 && !low && z <= 256) {
                int cap = z <= 64 ? (h.g->K == 24 ? 154 : 131) : z <= 128 ? 80 : 56;
                if (iterate<int16_t>(h, k, y, out, mem, size - reserve, cap, 0, gate))
                    return true;
            } else {
                const int caps[] = {n == 3072 ? 32 : 36, n == 3072 ? 52 : 54,
                                    n == 3072    ? 96
                                    : n <= 4096  ? 88
                                    : n <= 8192  ? 100
                                    : n <= 16384 ? 56
                                    : n == 32768 ? 76
                                                 : 88,
                                    n <= 4096 ? 104 : 72};
                const int scale = effort == 3 ? 6 : z >= 512 && effort == 2 ? 8 : 7;
                if (iterate<int8_t>(h, k, y, out, mem, size - reserve, caps[effort], scale, gate))
                    return true;
            }
        }
        if (gate.offer(out))
            return true;
    }
    return false;
}
} // namespace multihub
