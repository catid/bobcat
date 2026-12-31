// SPDX-License-Identifier: BSD-3-Clause
// least reliable transmitted coordinates. All indices here are wire order.
#pragma once
#include "family.hpp"
namespace rate {
using namespace rate_core;
constexpr int MaxRows = 704, MaxBits = 2304, MaxFree = 128;
struct Column {
    H row[32];
    int n;
};
struct Checks {
    int n, k, m, rows;
    Column col[MaxBits];
    int wire[MaxBits];
    void from(const Plan &g) {
        n = g.n;
        k = g.k;
        m = n - k;
        rows = g.nr() * g.z;
        for (int i = 0; i < g.nc() * g.z; ++i)
            wire[i] = -1;
        for (int i = 0; i < n; ++i)
            wire[g.at(i)] = i;
        int next = n;
        for (int j = g.K * g.z; j < g.nc() * g.z; ++j)
            if (wire[j] < 0)
                wire[j] = next++;
        for (int i = 0; i < next; ++i)
            col[i].n = 0;
        for (int r = 0; r < g.nr(); ++r)
            for (int a = g.row[r]; a < g.row[r + 1]; ++a) {
                auto e = g.e[a];
                for (int l = 0; l < g.z; ++l) {
                    int i = wire[e.c * g.z + ((l + e.s) & (g.z - 1))];
                    if (i >= 0) {
                        auto &c = col[i];
                        c.row[c.n++] = r * g.z + l;
                    }
                }
            }
    }
};
struct Limits {
    int pairs = 128, triples = 44, quads = 22;
};
struct Pool {
    U msg[64][224];
    int cost[64], idx[64], used, bytes, limit;
    void clear(int k, int cap) {
        used = 0;
        bytes = (k + 7) / 8;
        limit = cap;
    }
    int bound() const { return used < limit ? 100000000 : cost[idx[limit - 1]]; }
    void add(const U *p, int c) {
        if (c >= bound())
            return;
        int i = used;
        while (i && cost[idx[i - 1]] > c)
            --i;
        for (int j = i - 1; j >= 0 && cost[idx[j]] == c; --j)
            if (!__builtin_memcmp(msg[idx[j]], p, bytes))
                return;
        int slot = used < limit ? used : idx[used - 1];
        if (used < limit)
            ++used;
        for (int j = used - 1; j > i; --j)
            idx[j] = idx[j - 1];
        idx[i] = slot;
        cost[slot] = c;
        __builtin_memcpy(msg[slot], p, bytes);
    }
};
struct Scored {
    int cost;
    U f[4];
};
struct Short {
    Scored list[64];
    int size, limit, ceiling;
    QC_RATE_FN void add(int c, int i, int j, int k, int l) {
        if (c >= ceiling)
            return;
        int p = low(size, limit - 1);
        while (p && list[p - 1].cost > c) {
            list[p] = list[p - 1];
            --p;
        }
        list[p] = {c, {U(i), U(j), U(k), U(l)}};
        if (size < limit)
            ++size;
        if (size == limit)
            ceiling = list[limit - 1].cost;
    }
};
template <int B> struct Vec {
    W v[B];
};
template <int B> QC_RATE_FN Vec<B> operator^(Vec<B> a, const Vec<B> &b) {
    for (int i = 0; i < B; ++i)
        a.v[i] ^= b.v[i];
    return a;
}
template <int B> struct Dual {
    using V = Vec<B>;
    struct Pair {
        V syn, label;
    };
    Pair piv[B * 64];
    U have[B * 64];
    // Panel table. Each nonzero index is the next four syndrome bits.
    // Build entries on demand after all four leading rows are available.
    Pair tab[32][16];
    H built[B * 16];
    int pos[MaxRows], free_id[129], delta[129];
    V dir[129];
    U hard[256], weight[B * 64];
    H order[2048], hist[1025];
    int base;
    QC_RATE_FN static void apply(Pair &a, const Pair &b) {
        a.syn = a.syn ^ b.syn;
        a.label = a.label ^ b.label;
    }
    QC_RATE_FN int reduce(Pair &u, bool panel) {
        for (int b = 0; b < B; ++b)
            while (W t = u.syn.v[b]) {
                int p = 64 * b + first_set64(t);
                if (!have[p])
                    return p;
                if (panel && p >= 64 * B - 128) {
                    int j = p / 4, code = (t >> (p & 60)) & 15;
                    if (!(built[j] & (1 << code))) {
                        int q = code;
                        Pair a{};
                        while (q) {
                            int r = 4 * j + first_set32(q);
                            apply(a, piv[r]);
                            q ^= (piv[r].syn.v[b] >> (p & 60)) & 15;
                        }
                        tab[j - (B * 16 - 32)][code] = a;
                        built[j] |= H(1 << code);
                    }
                    apply(u, tab[j - (B * 16 - 32)][code]);
                } else
                    apply(u, piv[p]);
            }
        return -1;
    }
    QC_RATE_KERNEL bool construct(const Checks &h, const I *y, const S *rel, int nf) {
        __builtin_memset(hist, 0, sizeof(hist));
        __builtin_memset(hard, 0, sizeof(hard));
        __builtin_memset(have, 0, sizeof(have));
        __builtin_memset(built, 0, sizeof(built));
        __builtin_memset(weight, 0, sizeof(weight));
        Pair rhs{};
        base = 0;
        for (int i = 0; i < h.n; ++i) {
            ++hist[low(1023, mag(rel[i])) + 1];
            if (rel[i] < 0) {
                flip(hard, i);
                auto &c = h.col[i];
                for (int j = 0; j < c.n; ++j)
                    flip((U *)&rhs.syn, c.row[j]);
            }
            if ((rel[i] < 0) != (y[i] < 0))
                base += mag(q4(y[i]));
        }
        for (int i = 1; i < 1024; ++i)
            hist[i] += hist[i - 1];
        for (int i = 0; i < h.n; ++i)
            order[hist[low(1023, mag(rel[i]))]++] = i;
        int f = 0, count = 0, hidden = h.rows - h.m;
        V offsets{};
        for (int t = -hidden; t < h.n; ++t) {
            int i = t < 0 ? h.n + hidden + t : order[t];
            Pair u{};
            auto &c = h.col[i];
            for (int j = 0; j < c.n; ++j)
                flip((U *)&u.syn, c.row[j]);
            int p = reduce(u, count == h.rows);
            if (p >= 0) {
                if (t >= 0) {
                    int v = count - hidden;
                    pos[v] = i;
                    flip((U *)&u.label, v);
                    weight[v] = mag(q4(y[i]));
                    if ((rel[i] < 0) != (y[i] < 0)) {
                        flip((U *)&offsets, v);
                        base -= weight[v];
                    }
                }
                have[p] = 1;
                piv[p] = u;
                ++count;
            } else if (t < 0)
                return false;
            else if (f < nf) {
                dir[++f] = u.label;
                free_id[f] = i;
                delta[f] = rel[i] < 0 ? -q4(y[i]) : q4(y[i]);
            }
            if (f == nf && count == h.rows)
                break;
        }
        if (count != h.rows || f < nf || reduce(rhs, true) >= 0)
            return false;
        dir[0] = rhs.label ^ offsets;
        // Set the pivot bits of hard to the channel decisions.
        for (int j = 0; j < h.m; ++j)
            if (bit((U *)&offsets, j))
                flip(hard, pos[j]);
        delta[0] = 0;
        return true;
    }
    template <int D> QC_RATE_KERNEL int weighted(const V &v) const {
#if BOBCAT_FEC_TU_ISA == 3
        auto total = _mm512_setzero_si512();
        const W *vp = v.v;
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(vp));
        _Pragma("GCC unroll 1")
#endif
            for (int j = 0; j < D; ++j) {
            auto z = _mm512_maskz_loadu_epi8(vp[j], weight + 64 * j);
            total = _mm512_add_epi64(total, _mm512_sad_epu8(z, _mm512_setzero_si512()));
        }
        return _mm512_reduce_add_epi32(total);
#else
        int s = 0;
        for (int j = 0; j < D; ++j)
            for (W a = v.v[j]; a; a &= a - 1)
                s += weight[64 * j + first_set64(a)];
        return s;
#endif
    }
    template <int D> QC_RATE_KERNEL void score(Short &best, const Limits &lim) {
        best.add(base + weighted<D>(dir[0]), 0, 0, 0, 0);
        for (int i = 1; i <= lim.pairs; ++i) {
            V x = dir[0] ^ dir[i];
            int a = base + delta[i];
            best.add(a + weighted<D>(x), i, 0, 0, 0);
            for (int j = 1; j < i; ++j) {
                V y = x ^ dir[j];
                int b = a + delta[j];
                best.add(b + weighted<D>(y), i, j, 0, 0);
                if (i > lim.triples)
                    continue;
                for (int k = 1; k < j; ++k) {
                    V z = y ^ dir[k];
                    int c = b + delta[k];
                    best.add(c + weighted<D>(z), i, j, k, 0);
                    if (i <= lim.quads)
                        for (int l = 1; l < k; ++l)
                            best.add(c + delta[l] + weighted<D>(z ^ dir[l]), i, j, k, l);
                }
            }
        }
    }
    template <int D>
    QC_RATE_KERNEL void search(const Checks &h, const I *y, const S *rel, Limits lim, Pool &pool) {
        if (!construct(h, y, rel, lim.pairs))
            __builtin_trap();
        Short best;
        best.size = 0;
        best.limit = pool.limit;
        best.ceiling = pool.bound();
        score<D>(best, lim);
        for (int j = 0; j < best.size; ++j) {
            auto &s = best.list[j];
            if (s.cost >= pool.bound())
                break;
            U out[256];
            __builtin_memcpy(out, hard, sizeof(out));
            V v = dir[0];
            for (auto f : s.f)
                if (f) {
                    v = v ^ dir[f];
                    flip(out, free_id[f]);
                }
            for (int b = 0; b < D; ++b)
                for (W a = v.v[b]; a; a &= a - 1)
                    flip(out, pos[64 * b + first_set64(a)]);
            if (h.k % 8)
                out[h.k / 8] &= mask(h.k % 8);
            pool.add(out, s.cost);
        }
    }
};
struct Engine {
    union {
        Dual<4> a;
        Dual<6> b;
        Dual<8> c;
        Dual<10> d;
        Dual<11> e;
    };
    void search(const Checks &h, const I *y, const S *rel, Limits lim, Pool &pool) {
        if (h.m > 256)
            lim.quads = 0;
        if (h.rows <= 256) {
            auto &v = *activate<Dual<4>>(&a);
            if (h.m <= 128)
                v.search<2>(h, y, rel, lim, pool);
            else if (h.m <= 192)
                v.search<3>(h, y, rel, lim, pool);
            else
                v.search<4>(h, y, rel, lim, pool);
        } else if (h.rows <= 384) {
            auto &v = *activate<Dual<6>>(&b);
            if (h.m <= 256)
                v.search<4>(h, y, rel, lim, pool);
            else
                v.search<6>(h, y, rel, lim, pool);
        } else if (h.rows <= 512)
            (activate<Dual<8>>(&c))->search<8>(h, y, rel, lim, pool);
        else if (h.rows <= 640 && h.m <= 512)
            (activate<Dual<10>>(&d))->search<8>(h, y, rel, lim, pool);
        else
            (activate<Dual<11>>(&e))->search<11>(h, y, rel, lim, pool);
    }
};
} // namespace rate
