// SPDX-License-Identifier: BSD-3-Clause
// The sum-product bins are the parity integer transfer curve.
#pragma once
#include "osd.hpp"
namespace dense {
template <class V> inline V vmin(V a, V b) { return a < b ? a : b; }
template <class V> inline V vabs(V a) { return a < 0 ? -a : a; }
inline int scalar_back(int t) {
    int i = min(min(t, 63), 10 + (t >> 2));
    i = min(i, min(21 + (t >> 4), 37 + (t >> 6)));
    return top[i] - (t >= cut[i]);
}
template <class V> inline V tab(const S *l, V a) {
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
#else
    for (unsigned i = 0; i < sizeof(a) / 2; i++)
        a[i] = l[a[i]];
#endif
    return a;
}
template <class V> inline V phi(V a) { return tab(lut, vmin(vabs(a), V{} + 63)); }
template <class V> inline V invphi(V t) {
#ifndef __AVX512BW__
    for (unsigned i = 0; i < sizeof(V) / sizeof(S); i++)
        t[i] = S(scalar_back(t[i]));
    return t;
#else
    auto i = vmin(vmin(t, V{} + 63), 10 + (t >> 2));
    i = vmin(i, vmin(21 + (t >> 4), 37 + (t >> 6)));
    return tab(top, i) + (t >= tab(cut, i));
#endif
}
inline void hard(const S *x, B *w, int n) {
#ifdef __AVX512BW__
    for (int i = 0; i < n; i += 32) {
        uint32_t mask = _mm512_movepi16_mask(_mm512_loadu_si512(x + i));
        memcpy(w + i / 8, &mask, 4);
    }
#else
    for (int i = 0; i < n; i += 8) {
        int u = 0;
        for (int j = 0; j < 8; j++)
            u |= int(x[i + j] < 0) << j;
        w[i / 8] = B(u);
    }
#endif
}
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
    static V turn(V a, int k) {
#if defined(__AVX512BW__) && defined(__AVX512VL__)
        if constexpr (Z == 16) {
            auto r = _mm256_setr_epi16(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
            return (V)_mm256_permutexvar_epi16(_mm256_sub_epi16(r, _mm256_set1_epi16(k)), (__m256i)a);
        }
        if constexpr (Z == 8) {
            return (V)_mm_shuffle_epi8((__m128i)a,
                                       _mm_and_si128(_mm_sub_epi8(_mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9,
                                                                                10, 11, 12, 13, 14, 15),
                                                                  _mm_set1_epi8(2 * k)),
                                                     _mm_set1_epi8(15)));
        }
#endif
        V b{};
        for (int i = 0; i < Z; i++)
            b[i] = a[(i - k) & (Z - 1)];
        return b;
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
        template <bool ms> __attribute__((noinline)) void sweep(const Layer &g, int damp, int scale) {
#if !defined(__AVX512BW__)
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
            for (int r = 0; r < 16; r++) {
                V sign{}, small = V{} + 2047, second = small, sum{};
                const int end = g.start[r + 1];
                for (int j = g.start[r]; j < end; j++) {
                    int e = g.edge[j];
                    V u = turn(x[e / Z] - __builtin_convertvector(msg[j], V), e);
                    sign ^= u;
                    if constexpr (ms) {
                        V a = vabs(u);
                        second = vmin(second, a > small ? a : small);
                        small = vmin(small, a);
                    } else
                        sum = vmin(sum + phi(u), V{} + 16384);
                }
                for (int j = g.start[r]; j < end; j++) {
                    int e = g.edge[j];
                    V previous = __builtin_convertvector(msg[j], V), u = x[e / Z] - previous;
                    V v = turn(u, e);
                    V a;
                    if constexpr (ms) {
                        a = vmin((vabs(v) == small ? second : small), V{} + 96);
                        a = (a * S(scale) + 8) >> 4;
                    } else
                        a = invphi(sum - phi(v));
                    V sg = (sign ^ v) >> 15;
                    V diff = turn((a ^ sg) - sg, -e) - previous;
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
