// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "graph.hpp"
#include "simd.hpp"
namespace half_core {
struct Layout {
    uint16_t src[18][6];
    U rotation[34];
};
struct Plan {
    Graph g;
    Layout layout[2];
    W inv;
    int n, k, stride;
};
inline int gcd(int a, int b) {
    while (b) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}
__attribute__((noinline)) inline bool prepare(Plan &p, const Graph &g, int n, int k, int stride = 0) {
    if (k <= 0 || k >= n || k > 16 * g.z || n - k > 16 * g.z || n < 512 || !inverse(g, p.inv))
        return false;
    if (!stride) {
        if (n == 512 && k == 256)
            stride = 33;
        else if ((n == 592 && k == 296) || (n == 768 && k == 384))
            stride = 71;
        else if (n == 1024 && k == 512)
            stride = 31;
        else if (n == 1024 && k == 552)
            stride = 41;
        else if (n == 1536 && k == 768)
            stride = 85;
        else
            stride = 3;
        while (gcd(stride, n / 8) != 1)
            stride += 2;
    }
    if (stride < 1 || stride >= n / 8 || gcd(stride, n / 8) != 1)
        return false;
    p.g = g;
    p.n = n;
    p.k = k;
    p.stride = stride;
    for (int rev = 0; rev < 2; rev++) {
        auto &m = p.layout[rev];
        for (int i = 0; i < 34; ++i) {
            U z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z0));
#endif
            m.rotation[i] = z0;
        }
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < 18; i++) {
                int r = rev ? 17 - i : i;
                for (int j = 0; j < 6; j++) {
                    auto [c, s] = g.row[r][j];
                    m.src[r][j] = 128 * c + (s + g.z - m.rotation[c]) % g.z;
                    m.rotation[c] = s;
                }
            }
    }
    return true;
}
inline int bit(const U *a, int j) { return (a[j / 8] >> (j % 8)) & 1; }
inline void set(U *a, int j, int v) { a[j / 8] |= U(v << (j % 8)); }
inline int pos(const Plan &p, int j) {
    int m = 16 * p.g.z;
    return j < p.k ? j : m + (j - p.k) * m / (p.n - p.k);
}
inline void unpack(const Plan &p, const U *input, W *w) {
    int z = p.g.z;
    if (z % 8 == 0 && 16 * z == p.k) {
        for (int c = 0; c < 16; c++) {
            w[c] = 0;
            __builtin_memcpy(w + c, input + c * (z / 8), z / 8);
        }
    } else {
        __builtin_memset(w, 0, 16 * sizeof(W));
        for (int i = 0; i < p.k; i++)
            w[i / z] |= W(bit(input, i)) << (i % z);
    }
}
inline void pack(const Plan &p, const W *w, U *msg) {
    int z = p.g.z;
    if (z % 8 == 0 && 16 * z == p.k) {
        for (int c = 0; c < 16; c++)
            __builtin_memcpy(msg + c * (z / 8), w + c, z / 8);
    } else {
        __builtin_memset(msg, 0, (p.k + 7) / 8);
        for (int i = 0; i < p.k; i++)
            set(msg, i, (w[i / z] >> (i % z)) & 1);
    }
}
__attribute__((noinline)) inline void encode(const Plan &p, const U *input, U *wire) {
    W w[34];
    unpack(p, input, w);
    full(p.g, p.inv, w);
    U raw[256];
    int z = p.g.z;
    if (z % 8 == 0 && 16 * z == p.k && 32 * z == p.n) {
        __builtin_memcpy(raw, input, p.k / 8);
        for (int c = 16; c < 32; c++)
            __builtin_memcpy(raw + c * (z / 8), w + c, z / 8);
    } else {
        __builtin_memset(raw, 0, (p.n + 7) / 8);
        for (int i = 0; i < p.n; i++) {
            int a = pos(p, i);
            set(raw, i, (w[a / z] >> (a % z)) & 1);
        }
    }
    int j = 0;
    for (int i = 0; i < p.n / 8; i++) {
        wire[i] = raw[j];
        j += p.stride;
        if (j >= p.n / 8)
            j -= p.n / 8;
    }
    if (p.n % 8)
        wire[p.n / 8] = raw[p.n / 8];
}
struct alignas(64) Work {
    S x[34 * 128];
    I m[108 * 64];
    static constexpr int chunk = L < 16 && lanes > 1 ? 16 : L;
    S v[6 * chunk], cost[6 * chunk];
    I q[2048 + 32];
    U seen[1792];
};
inline void channel(const Plan &p, Work &w, const I *input) {
    int m = 16 * p.g.z;
    I *q = w.q;
    int j = 0;
    for (int i = 0; i < p.n / 8; i++) {
        __builtin_memcpy(q + 8 * j, input + 8 * i, 8);
        j += p.stride;
        if (j >= p.n / 8)
            j -= p.n / 8;
    }
    for (int i = p.n & ~7; i < p.n; i++)
        q[i] = input[i];
    // Expand backwards so that unread symbols are never overwritten.
    if (p.n != 2 * m) {
        int end = 2 * m;
        for (int i = p.n - 1; i >= p.k; i--) {
            int a = pos(p, i);
            while (--end > a)
                q[end] = 0;
            q[a] = q[i];
        }
        __builtin_memset(q + p.k, 0, m - p.k);
    }
    __builtin_memset(q + 2 * m, 0, 32);
}
inline void mirror(S *x, int z) {
    if (z == 32)
        __builtin_memcpy(x + 32, x, 64);
    else if (z == 64)
        __builtin_memcpy(x + 64, x, 128);
    else if (z == 48)
        __builtin_memcpy(x + 48, x, 96);
    else if (z == 16)
        __builtin_memcpy(x + 16, x, 32);
    else if (z == 19)
        __builtin_memcpy(x + 19, x, 38);
    else if (z == 24)
        __builtin_memcpy(x + 24, x, 48);
    else if (z == 35)
        __builtin_memcpy(x + 35, x, 70);
    else
        __builtin_memcpy(x + z, x, 2 * z);
}
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline, optimize("no-tree-vectorize")))
#else
__attribute__((noinline))
#endif
inline void
reset(const Plan &p, Work &a, const Layout &l, int gain) {
    int z = p.g.z;
    __builtin_memset(a.m, 0, sizeof a.m);
    __builtin_memset(a.x, 0, sizeof a.x);
    for (int c = 0; c < 32; c++) {
        S *x = a.x + c * 128;
        for (int i = 0; i < z; i++) {
            int y = int(a.q[c * z + i]) * gain;
            x[i] = S((y + 16 + (y >> 15)) >> 5);
        }
        if (c < 16 && p.k < (c + 1) * z)
            for (int j = 0; j < z; j++)
                if (c * z + j >= p.k)
                    x[j] = 2048;
        mirror(x, z);
        for (int i = 0; i < z; i++)
            x[i] = x[i + l.rotation[c]];
        mirror(x, z);
    }
}
// Source rotation = distance from previous visit, including the sweep boundary.
// All reads for slot i precede writes. Backing rows are 128 entries so the
// last inactive SIMD lanes are safe even for a non-aligned lift.
template <bool Short, int Fixed = 0>
__attribute__((noinline)) inline void sweep(const Plan &p, Work &a, int rev) {
    auto &l = p.layout[rev];
    int z = Fixed ? Fixed : p.g.z;
    for (int k = 0; k < 18; k++) {
        int r = rev ? 17 - k : k;
        auto link = l.src[r];
#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_FEC_TU_ISA != 3
        phi16::update<true>(a.x, a.m + 384 * r, a.v, a.cost, link, 6, z);
#else
        PHI_LOOP
        for (int i = 0; i < (Short ? L : z); i += L) {
            I *m = a.m + 384 * r + i;
            T sg = fill(0), total = fill(0);
#if BOBCAT_FEC_TU_ISA == 3
            T u0, u1, u2, u3, u4, u5, c0, c1, c2, c3, c4, c5;
            auto load_edge = [&](int j, T &uj, T &cj) __attribute__((always_inline)) {
                T v = get(a.x + link[j] + i) - widen(m + 64 * j);
                T t = table(lut, mn(abs16(v), fill(63)));
                sg ^= v;
                total += t;
                uj = v;
                cj = t;
            };
            load_edge(0, u0, c0);
            load_edge(1, u1, c1);
            load_edge(2, u2, c2);
            load_edge(3, u3, c3);
            load_edge(4, u4, c4);
            load_edge(5, u5, c5);
            auto store_edge = [&](int j, T v, T t) __attribute__((always_inline)) {
                T y = message(inv(total - t), sg ^ v, widen(m + 64 * j));
                pack(m + 64 * j, y);
                S *x = a.x + (link[j] & ~127) + i;
                put(x, v + y);
                if constexpr (Short)
                    put(x + z, v + y);
            };
            store_edge(0, u0, c0);
            store_edge(1, u1, c1);
            store_edge(2, u2, c2);
            store_edge(3, u3, c3);
            store_edge(4, u4, c4);
            store_edge(5, u5, c5);
#else
            PHI_LOOP
            for (int j = 0; j < 6; j++) {
                T v = get(a.x + link[j] + i) - widen(m + 64 * j);
                T t = table(lut, mn(abs16(v), fill(63)));
                sg ^= v;
                total += t;
                put(a.v + j * L, v);
                put(a.cost + j * L, t);
            }
            PHI_LOOP
            for (int j = 0; j < 6; j++) {
                T v = get(a.v + j * L), t = get(a.cost + j * L);
                T y = message(inv(total - t), sg ^ v, widen(m + 64 * j));
                pack(m + 64 * j, y);
                S *x = a.x + (link[j] & ~127) + i;
                put(x, v + y);
                if constexpr (Short)
                    put(x + z, v + y);
            }
#endif
        }
        if constexpr (!Short)
#endif
            for (int j = 0; j < 6; j++)
                mirror(a.x + (link[j] & ~127), z);
    }
}
inline void step(const Plan &p, Work &w, int rev) {
    if (p.g.z <= L)
        sweep<true>(p, w, rev);
#if BOBCAT_FEC_TU_ISA == 3
    else if (p.g.z == 35)
        sweep<false, 35>(p, w, rev);
    else if (p.g.z == 48)
        sweep<false, 48>(p, w, rev);
    else
        sweep<false, 64>(p, w, rev);
#else
    else
        sweep<false>(p, w, rev);
#endif
}
inline W signs(const S *x, int z) {
    W m = 0;
    for (int i = 0; i < z; i += L) {
        T v = get(x + i);
#if BOBCAT_FEC_TU_ISA == 3
        W b = _mm512_movepi16_mask((__m512i)v);
#elif BOBCAT_FEC_TU_ISA == 0
        W b = v < 0;
#else
        W b = phi16::signs(v);
#endif
        m |= b << i;
    }
    return m & mask(z);
}
inline bool first_failed(const Plan &p, const Work &a, int rev) {
    auto src = p.layout[rev].src[rev ? 17 : 0];
#if defined(BOBCAT_SVE2)
    if (bobcat_sve2::available()) return bobcat_sve2::failed(a.x, src, p.g.z);
#endif
    for (int i = 0; i < p.g.z; i += L) {
        T v = fill(0);
        for (int j = 0; j < 6; j++)
            v ^= get(a.x + src[j] + i);
#if BOBCAT_FEC_TU_ISA == 3
        if (_mm512_movepi16_mask((__m512i)v) & mask(p.g.z - i))
            return true;
#elif BOBCAT_FEC_TU_ISA == 0
        if (v < 0)
            return true;
#else
        if (phi16::signs(v) & mask(p.g.z - i))
            return true;
#endif
    }
    return false;
}
QC_HALF_KERNEL int decision(const Plan &p, const Work &w, int rev, W *bits) {
    int z = p.g.z;
    for (int c = 0; c < 34; c++) {
        int rotation = p.layout[rev].rotation[c];
        bits[c] = rotate(signs(w.x + 128 * c, z), rotation ? z - rotation : 0, z);
    }
    int wt = 0;
    for (int r = 0; r < 18; r++)
        wt += __builtin_popcountll(sum(p.g, bits, r));
    return wt;
}
using Verify = bool (*)(const U *, uint32_t, void *);
struct Gate {
    int cap;
    Verify cb;
    void *ctx;
    U *output;
    int calls = 0;
    bool ok = false;
    bobcat_effort_t *stage = nullptr;
    int tier = 0;
};
inline int addr(const Plan &p, int rev, int id) {
    int z = p.g.z, c = id / z;
    return c * 128 + (id % z + z - p.layout[rev].rotation[c]) % z;
}
} // namespace half_core
