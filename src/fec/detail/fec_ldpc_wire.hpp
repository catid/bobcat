// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace ldpc {
using Byte = uint8_t;
using Word = uint64_t;
using Llr = int8_t;
inline int bytes(int k) { return (k + 7) / 8; }
inline int words(int k) { return (k + 63) / 64; }
inline int get(const Byte *p, int i) { return p[i / 8] >> (i % 8) & 1; }
inline void flip(Byte *p, int i) { p[i / 8] ^= 1 << (i % 8); }
constexpr int Columns = 72, Rows = 54, Edges = 228, Degree = 11;
struct Edge {
    Byte col, shift;
};
struct Graph {
    int K, P, H, Z, map;
    uint16_t start[Rows + 1];
    Edge edge[Edges];
    Word inverse[2];
    int ncol() const { return K + P + H; }
    int rows() const { return P + H; }
    int size() const { return start[rows()]; }
    int pos(int i, int k) const {
        if (!map || k == K * Z)
            return i;
        if (map == 1)
            return (i % K) * Z + i / K;
        if (map == 2)
            return i * K * Z / k;
        return ((K - 1 - i / Z) * Z + i % Z);
    }
};
struct Params {
    int mode, cap, gap, damp, scale, order, branches = 0, length = 0, early = 0, cut = 0, budget = 0,
                                            amplitude = 200;
};

struct Link {
    uint16_t src, dst;
};
// At retirement of the last writer, all the incident columns are in
// their final slots. Each check belongs to exactly one retirement list.
struct Finish {
    Byte head[Rows], link[Rows + 1];
    void build(const Graph &g, const Byte *last) {
        memset(head, 0, sizeof head);
        for (int r = 0; r < g.rows(); r++) {
            int at = 0;
            for (int j = g.start[r]; j < g.start[r + 1]; j++)
                at = std::max(at, int(last[g.edge[j].col]));
            link[r + 1] = head[at];
            head[at] = r + 1;
        }
    }
};
struct Plan {
    Finish finish;
    Link link[Edges];
    Byte shift[Columns];
    uint16_t start[Rows + 1];
    int slots;
    bool unshortened;
};
inline int profile_index(int n, int k) {
    if (n > 8192)
        return -1;
    if (k == n / 2)
        return n <= 2112 ? 0 : n <= 2560 ? 1 : n <= 3072 ? 2 : n <= 3584 ? 3 : n <= 4096 ? 4 : 5;
    if (n == 3072 || n == 4096) {
        if (k == n / 4)
            return n == 3072 ? 6 : 7;
        if (k == 3 * n / 4)
            return n == 3072 ? 8 : 9;
    }
    return -1;
}
#include "fec_graphs.inl"

// Packed little-endian rings. The effective inverse is computed offline.
__attribute__((noinline)) inline void encode(const Graph &g, int n, int k, const Byte *m, Byte *w) {
    const int z = g.Z, b = g.K + g.P;
    assert(z <= 128 && b + g.H <= Columns && k <= g.K * z && n - k <= g.P * z);
    struct Ring {
        Word a, b;
        void operator^=(Ring r) {
            a ^= r.a;
            b ^= r.b;
        }
    };
    Ring x[Columns] = {};
    auto turn = [=](Ring a, int s) {
        if (!s)
            return a;
        if (z == 32)
            return Ring{uint32_t((a.a >> s) | (a.a << (32 - s))), 0};
        if (z == 64)
            return Ring{(a.a >> s) | (a.a << (64 - s)), 0};
        if (s >= 64) {
            a = Ring{a.b, a.a};
            s -= 64;
        }
        if (!s)
            return a;
        return Ring{(a.a >> s) | (a.b << (64 - s)), (a.b >> s) | (a.a << (64 - s))};
    };
    for (int i = 0; i < k; i++)
        if (get(m, i)) {
            int j = g.pos(i, k);
            auto &r = x[j / z];
            (j % z < 64 ? r.a : r.b) |= Word(1) << ((j % z) % 64);
        }
    auto sum = [&](int r, int skip) {
        Ring a{};
        for (int j = g.start[r]; j < g.start[r + 1]; j++) {
            auto [c, s] = g.edge[j];
            if (c != skip)
                a ^= turn(x[c], s);
        }
        return a;
    };
    for (int r = g.P + 1; r < g.rows(); r++)
        x[g.K + r] = sum(r, g.K + r);
    for (int r = 0; r < g.P; r++)
        x[g.K + r] = sum(r, g.K + r);
    Ring rhs = sum(g.P, b);
    for (int a = 0; a < 2; a++)
        for (Word t = g.inverse[a]; t; t &= t - 1)
            x[b] ^= turn(rhs, a * 64 + first_set64(t));
    for (int r = 0; r < g.P; r++)
        x[g.K + r] = sum(r, g.K + r);

    memset(w, 0, bytes(n));
    memcpy(w, m, bytes(k));
    if (k % 8)
        w[k / 8] &= (1 << (k % 8)) - 1;
    if (n - k == g.P * z && z == 128 && !(k % 8))
        memcpy(w + k / 8, x + g.K, g.P * 16);
    else
        for (int i = 0; i < n - k; i++) {
            int a = i * (g.P * z) / (n - k);
            auto r = x[g.K + a / z];
            if (((a % z < 64 ? r.a : r.b) >> ((a % z) % 64)) & 1)
                flip(w, k + i);
        }
}
// Preserve byte schedules for general rates and partitioned frames.
inline constexpr Params general[] = {
    {0, 30, 10, 2, 6, 0},  {1, 47, 10, 2, 6, 0},
    {2, 106, 10, 2, 6, 0}, {3, 148, 38, 1, 7, 0, 12, 84, 16, -120, 216, 200},
    {4, 110, 10, 2, 6, 0},
};
// DEEP can also recover messages unique to the byte trajectory. Resume
// these two stages from the byte state saved at the end of ULTRA_FAST.
inline constexpr Params byte_completion[][2] = {
    {{1, 48, 10, 2, 6, 0}, {2, 48, 10, 2, 6, 0, 4, 12, 0, 0, 0, 40}},
    {{1, 76, 10, 2, 6, 0}, {2, 100, 10, 2, 6, 0, 4, 16, 0, 0, 0, 40}},
    {{1, 60, 10, 2, 6, 0}, {2, 64, 10, 2, 6, 0, 4, 14, 0, 0, 0, 40}},
    {{1, 56, 10, 2, 6, 0}, {2, 52, 10, 2, 6, 0, 4, 12, 0, 0, 0, 40}},
    {general[1], general[2]},
};
inline constexpr Params presets[][6] = {
    {
        {0, 32, 10, 2, 6, 0, 0, 0, 0, 0, 0, 200},
        {3, 128, 38, 1, 7, 0},
        {3, 152, 38, 1, 7, 0, 4, 44, 16, -120},
        {3, 152, 38, 1, 7, 0, 12, 84, 16, -120, 445, 200},
        {3, 208, 36, 1, 7, 0},
        {3, 180, 38, 1, 7, 0, 48, 136, 16, 293, 0, 200},
    },
    {
        {0, 48, 10, 2, 6, 0, 0, 0, 0, 0, 0, 200},
        {3, 112, 38, 1, 7, 0},
        {3, 144, 38, 1, 7, 0, 4, 36, 16, -120},
        {3, 144, 38, 1, 7, 0, 12, 84, 16, -120, 426, 200},
        {4, 160, 10, 2, 6, 0},
        {3, 180, 38, 1, 7, 0, 48, 136, 16, 365, 0, 200},
    },
    {
        {0, 40, 10, 2, 6, 0, 0, 0, 0, 0, 0, 200},
        {3, 88, 38, 1, 7, 0},
        {3, 152, 38, 1, 7, 0},
        {3, 152, 38, 1, 7, 0, 12, 84, 16, -120, 285, 200},
        {4, 120, 10, 2, 6, 0, 0, 0, 0, 0, 0, 200},
        {3, 180, 38, 1, 7, 0, 48, 136, 16, 438, 0, 200},
    },
    {
        {0, 34, 10, 2, 6, 0, 0, 0, 0, 0, 0, 200},
        {3, 80, 38, 1, 7, 0},
        {3, 148, 38, 1, 7, 0},
        {3, 148, 38, 1, 7, 0, 12, 84, 16, -120, 245, 200},
        {4, 110, 10, 2, 6, 0, 0, 0, 0, 0, 0, 200},
        {3, 180, 38, 1, 7, 0, 48, 136, 16, 512, 0, 200},
    },
    {
        {0, 30, 10, 2, 6, 0, 0, 0, 0, 0, 0, 200},
        {3, 72, 38, 1, 7, 0},
        {3, 148, 38, 1, 7, 0},
        {3, 148, 38, 1, 7, 0, 12, 84, 16, -120, 216, 200},
        {4, 110, 10, 2, 6, 0, 0, 0, 0, 0, 0, 200},
        {3, 180, 38, 1, 7, 0, 48, 136, 16, 585, 0, 200},
    },
    {
        {0, 36, 11, 2, 7, 0, 0, 0, 0, 0, 0, 200},
        {1, 48, 11, 2, 7, 0, 0, 0, 0, 0, 0, 200},
        {2, 92, 11, 2, 7, 0, 0, 0, 0, 0, 0, 200},
        {3, 154, 42, 2, 7, 0, 12, 84, 16, -120, 93, 200},
        {},
        {3, 180, 42, 2, 7, 0, 48, 136, 16, 1170, 0, 200},
    },
    {
        {},
        {},
        {},
        {3, 110, 38, 1, 7, 0, 12, 84, 16, -120, 290, 200},
        {},
        {},
    },
    {
        {},
        {},
        {},
        {3, 110, 38, 1, 7, 0, 12, 84, 16, -120, 185, 200},
        {},
        {},
    },
    {
        {},
        {},
        {},
        {3, 118, 42, 1, 7, 0, 12, 84, 16, -120, 340, 200},
        {},
        {},
    },
    {
        {},
        {},
        {},
        {3, 118, 42, 1, 7, 0, 12, 84, 16, -120, 224, 200},
        {},
        {},
    },
};
// A shared retry may continue past the balanced endpoint only when every
// branch in that prefix fits the full schedule, including its sweep budget.
static_assert([] {
    for (const auto &row : presets) {
        const auto &a = row[2], &b = row[3];
        if (a.mode == 3 && a.branches &&
            (b.mode != 3 || a.cap != b.cap || a.gap != b.gap || a.damp != b.damp || a.order != b.order ||
             a.scale != b.scale || a.amplitude != b.amplitude || a.cut != b.cut || a.early != b.early ||
             !a.early || a.length < a.early || a.length > b.length || a.branches >= b.branches ||
             a.branches > 4 || a.budget || (b.budget && a.branches * b.length > b.budget)))
            return false;
    }
    return true;
}());
inline const Params &schedule(int i, int effort) {
    return i >= 0 && presets[i][effort].cap ? presets[i][effort] : general[effort];
}
// Carry the posterior in its most recent row orientation. Each source
// contains two contiguous copies so a rotation needs one unaligned load.
static __attribute__((noinline)) void prepare(const Graph &g, Plan &p, const Params &t, int k) {
    assert(t.branches >= 0 && t.branches <= 48 && t.early >= 0 && t.early <= t.length && g.map == 0);
    int z = g.Z, N = g.ncol(), R = g.rows(), top = 0;
    Byte last[Columns], cur[Columns], pool[Columns + Degree];
    auto row = [&](int i) {
        return t.order == 1 ? R - 1 - i : t.order == 2 ? (i % 2 ? (R + 1) / 2 + i / 2 : i / 2) : i;
    };
    for (int c = 0; c < N; c++) {
        cur[c] = c;
        last[c] = 255;
    }
    for (int i = 0; i < R; i++) {
        int r = row(i);
        for (int j = g.start[r]; j < g.start[r + 1]; j++) {
            auto [c, s] = g.edge[j];
            last[c] = i;
            p.shift[c] = s;
        }
    }
    p.slots = N;
    int a = 0;
    for (int i = 0; i < R; i++) {
        int r = row(i);
        p.start[i] = a;
        for (int j = g.start[r]; j < g.start[r + 1]; j++) {
            auto [c, s] = g.edge[j];
            int dest = ((t.mode != 3 && z != 128) || i == last[c]) ? c : top ? pool[--top] : p.slots++;
            p.link[a++] = {uint16_t(cur[c] * 2 * z + (s + z - p.shift[c]) % z), uint16_t(dest * 2 * z)};
            p.shift[c] = s;
        }
        for (int j = g.start[r]; j < g.start[r + 1]; j++) {
            int c = g.edge[j].col;
            if (cur[c] >= N)
                pool[top++] = cur[c];
            cur[c] = p.link[p.start[i] + j - g.start[r]].dst / (2 * z);
        }
    }
    p.start[R] = a;
    p.finish.build(g, last);
    p.unshortened = k == g.K * z;
    for (int c = 0; c < N; c++)
        assert(last[c] != 255 && cur[c] == c);
}

// Long frames split into independent systematic stripes. The two integer
// partitions have the same count, with at most 2048 bits on either side.
// The final check graph also covers arbitrary shortened and punctured rates.
inline bool tight(int n, int k) { return n - k <= 64 || 16 * (n - k) <= n; }
inline int tap(int p, int i, int j) {
    if (p >= 148 && i / p < 15) {
        static constexpr Byte delta[15][2] = {{1, 3},   {4, 9},   {6, 13},  {8, 18},  {11, 23},
                                              {14, 29}, {16, 33}, {19, 39}, {21, 43}, {24, 49},
                                              {26, 53}, {28, 58}, {31, 63}, {34, 69}, {36, 73}};
        return (i + (j ? delta[i / p][j - 1] : 0)) % p;
    }
    int d = 1 + (i / p) % bounded_max(1, (p - 1) / 2);
    return (i + j * d) % p;
}
struct Partition {
    int period, count;
    Partition(int n, int k) : period(std::min(n, 4 * k)), count((std::max(k, period - k) + 2047) / 2048) {}
    struct Span {
        int first, length, parity, checks;
    };
    Span span(int k, int i) const {
        int p = period - k;
        int a = i * k / count, b = i * p / count;
        return {a, (i + 1) * k / count - a, k + b, (i + 1) * p / count - b};
    }
};
static __attribute__((noinline)) void encode_partition(int n, int k, const Byte *msg, Byte *word) {
    memset(word, 0, bytes(n));
    memcpy(word, msg, bytes(k));
    if (k % 8)
        word[k / 8] &= (1 << (k % 8)) - 1;
    if (tight(n, k)) {
        for (int i = 0; i < k; i++)
            if (get(msg, i))
                for (int j = 0; j < std::min(3, n - k); j++)
                    flip(word, k + tap(n - k, i, j));
        return;
    }
    Partition p(n, k);
    for (int a = 0; a < p.count; a++) {
        auto b = p.span(k, a);
        Byte local[256]{}, coded[512];
        for (int j = 0; j < b.length; j++)
            if (get(msg, b.first + j))
                flip(local, j);
        encode(bank[4], b.length + b.checks, b.length, local, coded);
        for (int j = 0; j < b.checks; j++)
            if (get(coded, b.length + j))
                flip(word, b.parity + j);
    }
    for (int j = p.period; j < n; j++)
        if (get(word, j % p.period))
            flip(word, j);
}
} // namespace ldpc
