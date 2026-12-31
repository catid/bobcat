// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "decode.hpp"
namespace rate_core {
struct Shape {
    H n, k;
    U z, K, P, h;
    const U *rows;
};
#include "graphs.inc"
inline bool unpack(Plan &g, const Shape &s) {
    g.n = s.n;
    g.k = s.k;
    g.z = s.z;
    g.K = s.K;
    g.P = s.P;
    g.h = s.h;
    const U *data = s.rows;
    g.row[0] = 0;
    for (int r = 0; r < g.nr(); ++r) {
        int d = *data++;
        g.row[r + 1] = g.row[r] + d;
        for (int j = g.row[r]; j < g.row[r + 1]; ++j) {
            g.e[j] = {data[0], data[1], 0};
            data += 2;
        }
    }
    return g.prepare();
}
// One column of the fallback graph is added at a time. Store occupied
// pair differences as bit sets, not a lift-sized counter per difference.
struct Build {
    W used[R][R];
    U degree[R], col[R][D], shift[R][D];
    unsigned seed;
    unsigned draw() {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 16;
    }
    bool add(int c, int size, int *row, int *rot, int z) {
        for (int i = 0; i < size; ++i) {
            int r = row[i];
            if (degree[r] >= D)
                return false;
            int j = degree[r]++;
            col[r][j] = c;
            shift[r][j] = rot[i];
            for (int a = 0; a < i; ++a) {
                int k = row[a], d = (rot[i] + z - rot[a]) & (z - 1);
                used[r][k] |= W(1) << d;
                used[k][r] |= W(1) << ((-d) & (z - 1));
            }
        }
        return true;
    }
    // A common graph for every shortening of the widest information
    // block at a given parity count. Add information columns from the
    // left so dropping a suffix cannot change an earlier column.
    // The offsets select the first graph whose distinct systematic
    // unit words have pairwise distance at least nine after puncture.
    static unsigned start(int z, int p, bool sparse) {
        if (sparse) {
            static constexpr H short_offsets[] = {
                13,  37,  8,   53, 295, 145, 115,  66,   9,   5,    3,   67,  274, 351, 295, 11, 68,  130,
                46,  69,  234, 51, 83,  65,  133,  7,    35,  455,  545, 393, 27,  132, 323, 71, 2,   135,
                15,  83,  98,  55, 99,  7,   18,   1812, 172, 1684, 119, 249, 367, 130, 450, 68, 253, 10,
                245, 147, 61,  47, 4,   789, 1362, 461,  318, 912,  52,  330, 29,  285, 92,
            };
            static_assert(sizeof short_offsets / sizeof *short_offsets == 170 - 102 + 1);
            int limit = low(1024 - p, 53 * p / 10);
            return unsigned(limit + p) * 191u + unsigned(limit) +
                   unsigned(short_offsets[p - 102]) * 2654435761u;
        }
        static constexpr U offsets16[] = {
            88, 67, 4, 11, 11, 16, 13, 8, 0, 21, 4, 3, 0, 2, 3, 0, 3, 9, 0, 8, 0, 3,  4, 6, 3, 1, 0,  5,
            2,  4,  9, 0,  23, 18, 11, 0, 0, 25, 1, 1, 2, 0, 3, 2, 2, 2, 0, 0, 2, 11, 2, 7, 2, 0, 15, 0,
            19, 5,  2, 1,  1,  3,  2,  1, 1, 1,  0, 1, 6, 2, 4, 3, 6, 0, 1, 4, 0, 0,  1, 0, 1, 3, 0,  2,
            0,  3,  0, 3,  1,  0,  5,  0, 1, 1,  0, 0, 2, 2, 0, 0, 2, 0, 0, 1, 0, 0,  0, 0, 0, 3, 0,  0,
            0,  1,  4, 0,  0,  1,  0,  2, 0, 1,  0, 2, 0, 0, 0, 0, 2, 0, 1, 0, 0, 0,  1, 1, 0, 0, 1,  1,
            0,  0,  0, 0,  0,  4,  0,  0, 2, 0,  0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1,  0, 0, 0, 0, 1,  0,
            1,  0,  0, 0,  0,  0,  0,  0, 1, 1,  0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0,  0, 1, 0, 1, 0,  0,
            0,  0,  0, 0,  0,  0,  0,  0, 0, 0,  1, 0, 1, 0, 2, 0, 0, 2, 0, 1, 0, 0,  0, 0, 0, 0, 0,  0,
            0,  0,  0, 0,  0,  0,  0,  0, 0, 0,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2,  0, 0, 0, 0, 0,  0,
            0,  0,  0, 0,  0,  0,  0,  0, 0, 0,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,  0, 0, 0, 0,
        };
        static constexpr U offsets32[] = {
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1,
            1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2, 1, 0, 2, 0, 0, 1, 0, 1, 2, 0, 2, 1,
            1, 4, 0, 1, 0, 0, 0, 0, 0, 0, 0, 3, 0, 3, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0,
            0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0,
            2, 2, 0, 0, 1, 1, 0, 0, 1, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 1, 1, 0, 0, 0, 1, 0, 0, 0,
            0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0,
            0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0,
            0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 1, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        };
        static_assert(sizeof offsets16 == 342 - 65 + 1 && sizeof offsets32 == 683 - 102 + 1);
        int widest = low(low((z == 16 ? 1024 : 2048) - p, 1792), 9 * p + 9);
        int offset = z == 16 ? offsets16[p - 65] : offsets32[p - 102];
        return unsigned(widest + p) * 191u + unsigned(widest) + unsigned(offset) * 2654435761u;
    }
    // Each frozen information coordinate is fixed to zero. Unsent
    // parity is initialized as an erasure just like an auxiliary hub.
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize"))) bool generate(Plan &g, int n, int k) {
#else
    bool generate(Plan &g, int n, int k) {
#endif
        int z = n <= 1024 ? 16 : 32;
        int K = (k + z - 1) / z, P = (n - k + z - 1) / z;
        g.n = n;
        g.k = k;
        g.z = z;
        g.K = K;
        g.P = P;
        g.h = 2;
        int nr = P + 2;
        if (n - k < (z == 16 ? 65 : 102) || n - k > (z == 16 ? 342 : 683))
            return false;
        int parity = n - k;
        bool sparse = z == 16 && parity >= 102 && parity <= 170 && 10 * k <= 53 * parity;
        seed = start(z, parity, sparse);
        __builtin_memset(degree, 0, sizeof(degree));
        __builtin_memset(used, 0, sizeof(used));
        for (int j = 0; j < P; ++j) {
            int a[] = {j, j + 1}, s[] = {0, int(draw() % z)};
            if (!add(K + j, 2, a, s, z))
                return false;
        }
        for (int h = 0; h < 2; ++h) {
            int a[R], s[R], d = P + (P % 2 == 0);
            for (int j = 0; j < d; ++j) {
                a[j] = j * P / (d - 1);
                int best = 100000;
                for (int t = 0; t < z; ++t) {
                    int cost = draw() % 128;
                    for (int i = 0; i < j; ++i)
                        cost += 1024 * ((used[a[j]][a[i]] >> ((t + z - s[i]) % z)) & 1);
                    if (cost < best) {
                        s[j] = t;
                        best = cost;
                    }
                }
            }
            if (h) {
                a[d] = P + 1;
                s[d++] = 0;
            }
            if (!add(K + P + h, d, a, s, z))
                return false;
        }
        for (int c = 0; c < K; ++c) {
            // Spread the degree-three columns across the graph.
            int a[4], s[4];
            int weight = 3 + (!sparse && c % 3 != 2);
            for (int j = 0; j < weight; ++j) {
                int best = 1000000;
                for (int r = 0; r < nr; ++r) {
                    if (degree[r] >= D || (j && r == a[0]) || (j >= 2 && r == a[1]) || (j >= 3 && r == a[2]))
                        continue;
                    W free = mask(z);
                    for (int t = 0; t < j; ++t)
                        free &= ~rot(used[r][a[t]], (-s[t]) & (z - 1), z);
                    int cost = degree[r] * 256 + int(draw() % 256) + (free ? 0 : 10000);
                    if (cost < best) {
                        best = cost;
                        a[j] = r;
                        int start = draw() % z;
                        s[j] = free ? (start + first_set64(rot(free, start, z))) % z : start;
                    }
                }
                if (best == 1000000)
                    return false;
            }
            if (!add(c, weight, a, s, z))
                return false;
        }
        int m = 0;
        g.row[0] = 0;
        for (int i = 0; i < nr; ++i) {
            for (int j = 0; j < degree[i]; ++j) {
                if (m == E)
                    return false;
                g.e[m++] = {col[i][j], shift[i][j], 0};
            }
            g.row[i + 1] = m;
        }
        return g.prepare();
    }
};
static_assert(sizeof(Build) <= sizeof(Work::setup));
inline bool prepare(Plan &g, Work &w, int n, int k) {
    if (n < 512 || n > 2048 || k < 2 * n / 3 || k > (9 * n + 9) / 10 || k > 1792 || n - k <= 64)
        return false;
    for (auto &s : shapes)
        if (n == s.n && k == s.k)
            return unpack(g, s);
    // Reuse the work union without replacing the containing Work object.
    w.setup[0] = 0;
    Build *b = activate<Build>(w.setup);
    bool ok = b->generate(g, n, k);
    activate<BP>(&w.bp);
    return ok;
}
inline Options settings(const Plan &g, int tier) {
    auto o = profile(tier);
    o.gain = 34;
    o.extra = 112;
    if (tier == 0) {
        o.steps = 32;
        o.pairs = 42;
    }
    if (tier == 1) {
        o.steps = 56;
        o.trials = 12;
        o.span = 20;
        o.pairs = 56;
        o.triples = 24;
    }
    if (tier == 2) {
        o.steps = 64;
        o.trials = g.n < 640 ? 56 : g.n < 1536 ? 64 : 48;
        o.span = 24;
        o.pairs = 63;
        o.triples = 40;
        o.quads = 18;
    }
    o.policy = (g.n < 640 || g.k * 8 >= g.n * 7) && g.n < 1536 ? 3 : 0;
    return o;
}
} // namespace rate_core
