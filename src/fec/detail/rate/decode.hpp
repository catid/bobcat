// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "rate_core.hpp"
namespace rate_core {
constexpr int Width = 448, Blocks = Width / 64;
struct Matrix {
    // A pivot in block j owns only words j..blocks-1.
    W a[64 * Blocks * (Blocks + 1) / 2];
    U rhs[Width]; // 2 denotes a free column
    W *row(int p, int blocks) {
        int b = p / 64;
        return a + 64 * (blocks * b - b * (b - 1) / 2) + (p % 64) * (blocks - b);
    }
};
struct Pack {
    W v[Blocks];
};
struct Choice {
    int cost;
    W flips;
};
struct Search {
    Pack basis[64], sign;
    U weight[Width];
    Choice best[64];
};
struct Solve {
    union {
        Matrix mat;
        Search search;
    };
    union {
        H rank[N];
        W sol[Width];
    };
    H id[Width];
};
struct Build;
struct alignas(64) Work {
    union {
        BP bp;
        Solve osd;
        alignas(64) U setup[11000];
    };
    I rel[N];
    W hard[C];
    U candidate[224];
    H retry_weak[128];
};
using Verify = bool (*)(const U *, void *);
struct Result {
    bool ok = false;
    int calls = 0, iterations = 0, residual = 0, free = 0, stage = 0;
};
struct Gate {
    U *out;
    Verify cb;
    void *ctx;
    int cap;
    Result d{};
    U *destination;
    int bytes;
    W seen[64];
    bool offer(int stage) {
        if (d.calls >= cap)
            return true;
        // Suppress repeated valid words from independent BP starts.
        if (cb) {
            W h = 1;
            for (int i = 0; i < bytes; ++i)
                h = (h ^ out[i]) * 1099511628211ULL;
            for (int i = 0; i < d.calls; ++i)
                if (seen[i] == h)
                    return false;
            seen[d.calls] = h;
        }
        ++d.calls;
        if (!cb || cb(out, ctx)) {
            __builtin_memcpy(destination, out, bytes);
            d.ok = true;
            d.stage = stage;
            return true;
        }
        return d.calls >= cap;
    }
};
struct Options {
    int gain = 34, steps = 48, extra = 96, singles = 63, pairs = 48, triples = 0, quads = 0;
    int rank_mode = 0, trials = 0, span = 20, policy = 0;
    bool averaged = false, convergence_only = false;
};
inline Options profile(int tier) {
    Options o;
    if (tier == 0) {
        o.steps = 24;
        o.pairs = 20;
    }
    if (tier == 1) {
        o.steps = 48;
        o.pairs = 52;
        o.triples = 18;
    }
    if (tier == 2) {
        o.steps = 80;
        o.pairs = 63;
        o.triples = 40;
        o.quads = 18;
    }
    return o;
}
inline int belief(const Plan &g, const BP &a, int i) {
    int z = g.z, c = i / z;
    return a.x[c * 2 * z + ((i + z - g.rotation[c]) & (z - 1))];
}
inline void snapshot(const Plan &g, Work &w) {
    for (int i = 0; i < g.nc() * g.z; ++i) {
        int v = belief(g, w.bp, i);
        w.rel[i] = I(v < -127 ? -127 : low(v, 127));
    }
}
QC_RATE_KERNEL void order(const Plan &g, Work &w, const I *y, int width, int mode) {
    Solve &a = w.osd;
    H count[256]{};
    int n = g.nc() * g.z;
    for (int i = 0; i < n; ++i) {
        bool fixed = i >= g.k && i < g.K * g.z;
        a.rank[i] = fixed ? 255 : mag(w.rel[i]);
    }
    if (mode) {
        for (int i = 0; i < g.n; ++i) {
            int j = g.at(i);
            int v = mode == 1 ? q4(y[i]) : mode == 2 ? q4(y[i]) + w.rel[j] : 2 * q4(y[i]) + w.rel[j];
            a.rank[j] = low(254, mag(v));
            w.rel[j] = v < 0 ? -1 : 1;
        }
        if (mode == 1) {
            for (int i = g.K * g.z; i < n; ++i)
                a.rank[i] = 0;
            for (int i = g.k; i < g.n; ++i)
                a.rank[g.at(i)] = mag(q4(y[i]));
        }
    }
    for (int i = 0; i < n; ++i)
        ++count[a.rank[i]];
    int used = 0;
    for (auto &v : count) {
        int k = v;
        v = used;
        used += k;
    }
    __builtin_memset(w.hard, 0, g.nc() * sizeof(W));
    for (int i = 0; i < n; ++i) {
        int p = count[a.rank[i]]++;
        a.rank[i] = p;
        if (p < width)
            a.id[p] = i;
        w.hard[i / g.z] |= W(w.rel[i] < 0) << (i % g.z);
    }
}
// Streaming forward elimination. Every check is included, also those
// that currently agree. An inconsistent restricted solve offers nothing.
QC_RATE_KERNEL bool eliminate(const Plan &g, Work &w, int width) {
    Solve &a = w.osd;
    Matrix &m = a.mat;
    int blocks = (width + 63) / 64, z = g.z;
    __builtin_memset(m.rhs, 2, width);
    for (int r = 0; r < g.nr(); ++r) {
        W parity = g.check(r, w.hard);
        for (int l = 0; l < z; ++l) {
            W v[Blocks]{};
            for (int j = g.row[r]; j < g.row[r + 1]; ++j) {
                auto e = g.e[j];
                int p = a.rank[e.c * z + ((l + e.s) & (z - 1))];
                if (p < width)
                    v[p / 64] |= W(1) << (p % 64);
            }
            U rhs = (parity >> l) & 1;
            int b = 0;
            while (b < blocks) {
                if (!v[b]) {
                    ++b;
                    continue;
                }
                int p = 64 * b + first_set64(v[b]);
                W *row = m.row(p, blocks);
                if (m.rhs[p] == 2) {
                    m.rhs[p] = rhs;
                    __builtin_memcpy(row, v + b, 8 * (blocks - b));
                    break;
                }
                rhs ^= m.rhs[p];
                for (int j = b; j < blocks; ++j)
                    v[j] ^= row[j - b];
            }
            if (b == blocks && rhs)
                return false;
        }
    }
    return true;
}
// Bit zero is the particular solution. Up to 63 homogeneous directions
// ride in the other bits. Reduce four columns together using Gray order.
QC_RATE_KERNEL int backsub(Solve &a, int width, int singles) {
    Matrix &m = a.mat;
    int blocks = (width + 63) / 64, f = 0;
    for (int i = 0; i < width; ++i) {
        a.sol[i] = m.rhs[i] != 2 ? m.rhs[i] : (f < singles ? W(1) << ++f : 0);
    }
    for (int j = (width - 1) & ~3; j >= 0; j -= 4) {
        int b = j / 64, s = j % 64;
        for (int i = low(j + 4, width) - 1; i >= j; --i)
            if (m.rhs[i] != 2) {
                int z = int((m.row(i, blocks)[0] >> s) & 15) & (14 << (i - j));
                for (; z; z &= z - 1)
                    a.sol[i] ^= a.sol[j + first_set32(z)];
            }
        W table4[16];
        table4[0] = 0;
        // For a final partial panel the unused columns are never indexed.
        int prev = 0;
        for (int t = 1; t < (1 << low(4, width - j)); ++t) {
            int id = t ^ (t >> 1);
            table4[id] = table4[prev] ^ a.sol[j + first_set32(t)];
            prev = id;
        }
        for (int i = 0; i < j; ++i)
            if (m.rhs[i] != 2)
                a.sol[i] ^= table4[(m.row(i, blocks)[b - i / 64] >> s) & 15];
    }
    return f;
}
QC_RATE_KERNEL void transpose(const Plan &g, Work &w, const I *y, int width, int f) {
    Solve &a = w.osd;
    Search &s = *activate<Search>(&a.search);
    int blocks = (width + 63) / 64;
    for (int i = width; i < blocks * 64; ++i)
        a.sol[i] = 0;
    for (int b = 0; b < blocks; ++b) {
        W *x = a.sol + 64 * b;
        for (int d = 1; d < 64; d *= 2) {
            W mask = ~W(0) / ((W(1) << d) + 1);
            for (int i = 0; i < 64; i += 2 * d)
                for (int j = i; j < i + d; ++j) {
                    W m = ((x[j] >> d) ^ x[j + d]) & mask;
                    x[j] ^= m << d;
                    x[j + d] ^= m;
                }
        }
        for (int i = 0; i <= f; ++i)
            s.basis[i].v[b] = x[i];
        s.sign.v[b] = 0;
    }
    __builtin_memset(w.rel, 0, g.nc() * g.z);
    for (int i = 0; i < g.n; ++i)
        w.rel[g.at(i)] = q4(y[i]);
    __builtin_memset(s.weight, 0, blocks * 64);
    for (int i = 0; i < width; ++i) {
        int j = a.id[i], v = w.rel[j];
        s.weight[i] = mag(v);
        bool hard = (w.hard[j / g.z] >> (j % g.z)) & 1;
        s.sign.v[i / 64] |= W(hard != (v < 0)) << (i % 64);
    }
}
template <int B> QC_RATE_FN int score(const Search &s, int i, int j, int k, int l) {
#if BOBCAT_FEC_TU_ISA == 3
    __m512i sum = _mm512_setzero_si512();
#else
    int sum = 0;
#endif
    for (int b = 0; b < B; ++b) {
        W v = s.sign.v[b] ^ s.basis[0].v[b];
        if (i)
            v ^= s.basis[i].v[b];
        if (j)
            v ^= s.basis[j].v[b];
        if (k)
            v ^= s.basis[k].v[b];
        if (l)
            v ^= s.basis[l].v[b];
#if BOBCAT_FEC_TU_ISA == 3
        auto cost = _mm512_maskz_loadu_epi8(v, s.weight + 64 * b);
        sum = _mm512_add_epi64(sum, _mm512_sad_epu8(cost, _mm512_setzero_si512()));
#else
        for (; v; v &= v - 1)
            sum += s.weight[64 * b + first_set64(v)];
#endif
    }
#if BOBCAT_FEC_TU_ISA == 3
    return int(_mm512_reduce_add_epi64(sum));
#else
    return sum;
#endif
}
template <int B> QC_RATE_KERNEL int shortlist(Search &s, const Options &o, int f, int limit) {
    if (limit <= 0 || limit > 64)
        return 0;
    int n = 0;
    auto add = [&](int i, int j, int k, int l) {
        int cost = score<B>(s, i, j, k, l);
        if (n > 0 && n == limit && cost >= s.best[n - 1].cost)
            return;
        int pos = low(n, limit - 1);
        while (pos > 0 && s.best[pos - 1].cost > cost) {
            s.best[pos] = s.best[pos - 1];
            --pos;
        }
        s.best[pos] = {cost, ((W(1) << i) | (W(1) << j) | (W(1) << k) | (W(1) << l)) & ~W(1)};
        if (n < limit)
            ++n;
    };
    add(0, 0, 0, 0);
    for (int i = 1; i <= f; ++i) {
        add(i, 0, 0, 0);
        if (i > o.pairs)
            continue;
        for (int j = 1; j < i; ++j) {
            add(i, j, 0, 0);
            if (i > o.triples)
                continue;
            for (int k = 1; k < j; ++k) {
                add(i, j, k, 0);
                if (i <= o.quads)
                    for (int l = 1; l < k; ++l)
                        add(i, j, k, l);
            }
        }
    }
    return n;
}
QC_RATE_KERNEL void complete(const Plan &g, Work &w, const I *y, const Options &o, Gate &gate) {
    int width = low(Width, low(g.nr() * g.z + o.extra, g.k + g.nr() * g.z));
    Solve &a = *activate<Solve>(&w.osd);
    activate<Matrix>(&a.mat);
    order(g, w, y, width, o.rank_mode);
    if (!eliminate(g, w, width)) {
        gate.d.free = -1;
        return;
    }
    int f = backsub(a, width, low(63, o.singles));
    gate.d.free = f;
    transpose(g, w, y, width, f);
    int blocks = (width + 63) / 64;
    auto &s = a.search;
    int n = 0;
#define DO(B)                                                                                                \
    case B:                                                                                                  \
        n = shortlist<B>(s, o, f, gate.cap - gate.d.calls);                                                  \
        break
    switch (blocks) {
        DO(1);
        DO(2);
        DO(3);
        DO(4);
        DO(5);
        DO(6);
        DO(7);
    }
#undef DO
    for (int t = 0; t < n; ++t) {
        W x[C];
        __builtin_memcpy(x, w.hard, g.nc() * 8);
        for (int b = 0; b < blocks; ++b) {
            W d = s.basis[0].v[b];
            for (W v = s.best[t].flips; v; v &= v - 1)
                d ^= s.basis[first_set64(v)].v[b];
            for (; d; d &= d - 1) {
                int j = a.id[b * 64 + first_set64(d)];
                x[j / g.z] ^= W(1) << (j % g.z);
            }
        }
        if (syndrome(g, x))
            __builtin_trap();
        payload(g, x, gate.out);
        if (gate.offer(2 + __builtin_popcountll(s.best[t].flips)))
            return;
    }
}
#if defined(__GNUC__) && !defined(__clang__)
template <int Z>
__attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize"))) bool
retry(const Plan &g, Work &w, const I *y, const Options &o, Gate &gate) {
#else
template <int Z> QC_RATE_KERNEL bool retry(const Plan &g, Work &w, const I *y, const Options &o, Gate &gate) {
#endif
    int n = g.nc() * Z;
    H *weak = w.retry_weak;
    H *count = reinterpret_cast<H *>(w.bp.v);
    for (int i = 0; i <= 128; ++i) {
        H z = 0;
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(z));
#endif
        count[i] = z;
    }
    auto eligible = [&](int j) {
        if (j >= g.k && j < g.K * Z)
            return false;
        if (o.policy == 1 || o.policy == 4)
            return j >= (g.K + g.P) * Z;
        if (o.policy == 2)
            return j < (g.K + g.P) * Z;
        return true;
    };
    for (int j = 0; j < n; ++j)
        if (eligible(j))
            ++count[mag(w.rel[j]) + 1];
    for (int i = 1; i <= 128; ++i)
        count[i] += count[i - 1];
    int avail = count[128] < 128 ? int(count[128]) : 128;
#if defined(__GNUC__) && !defined(__clang__)
    asm("" : "+r"(avail));
#endif
    if (!avail)
        return false;
    for (int j = 0; j < n; ++j)
        if (eligible(j)) {
            int p = count[mag(w.rel[j])]++;
            if (p < avail)
                weak[p] = j;
        }
    for (int t = 0; t < o.trials; ++t) {
        auto &a = w.bp;
        int gain = t % 3 == 0 ? 36 : t % 3 == 1 ? 31 : 39;
        init<Z>(g, a, y, gain);
        auto pin = [&](int index, bool invert) {
            int j = weak[index % avail], c = j / Z;
            S *x = a.x + 2 * c * Z + ((j + Z - g.rotation[c]) & (Z - 1));
            x[0] = x[Z] = ((w.rel[j] < 0) ^ invert) ? -2048 : 2048;
        };
        if (o.policy >= 6) {
            // Vary the number and positions of conditioned weak bits.
            unsigned state = (t + 1) * 0x9e3779b9u;
            int bits = o.policy == 6 ? 3 : o.policy == 7 ? 5 : 2 + t % 6;
            int pcap = o.policy == 9 ? 12 : 40;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(pcap));
#endif
            int pool = avail < pcap ? avail : pcap;
            for (int j = 0; j < bits; ++j) {
                state = state * 1664525u + 1013904223u;
                pin((state >> 16) % pool, (state >> 8) & 1);
            }
        } else if (o.policy <= 2)
            pin(t / 2, t & 1);
        else if (o.policy <= 4) {
            for (int j = 0; j < 4; ++j)
                pin(4 * (t / 16) + j, (t >> j) & 1);
        } else if (o.policy == 5) {
            unsigned state = 0x9e3779b9u * (t + 1);
            int p48 = 48;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(p48));
#endif
            int pool48 = avail < p48 ? avail : p48;
            for (int j = 0; j < 10; ++j) {
                state = state * 1664525u + 1013904223u;
                pin((state >> 16) % pool48, state >> 31);
            }
        }
        for (int j = 1; j <= o.span; ++j) {
            sweep<Z>(g, a);
            ++gate.d.iterations;
            if (j % 4 && j != o.span)
                continue;
            decide<Z>(g, a, w.hard);
            if (!syndrome(g, w.hard)) {
                payload(g, w.hard, gate.out);
                if (gate.offer(7))
                    return true;
                break;
            }
        }
    }
    return false;
}
template <int Z> QC_RATE_KERNEL void run(const Plan &g, Work &w, const I *y, const Options &o, Gate &gate) {
    BP &a = *activate<BP>(&w.bp);
    init<Z>(g, a, y, o.gain);
    if (o.averaged) {
        __builtin_memset(w.rel, 0, g.nc() * Z);
        for (int i = 0; i < g.n; ++i)
            w.rel[g.at(i)] = q4(y[i]) / 4;
    }
    for (int j = 1; j <= o.steps; ++j) {
        sweep<Z>(g, a);
        // Compact tier uses the same epochs, quantized to fit one
        // signed byte including the double channel contribution.
        if (o.averaged && (j == 8 || j == 16 || j == 32 || j == 56 || j == 80)) {
            for (int i = 0; i < g.nc() * Z; ++i) {
                int x = belief(g, a, i);
                w.rel[i] += I((x < -127 ? -127 : low(127, x)) / 8);
            }
        }
        if (j < 2 || (j > 8 && (j & 1) && j < o.steps))
            continue;
        decide<Z>(g, a, w.hard);
        int res = syndrome(g, w.hard);
        gate.d.iterations = j;
        gate.d.residual = res;
        if (!res) {
            payload(g, w.hard, gate.out);
            if (gate.offer(1))
                return;
            if (!o.averaged)
                break;
        }
    }
    if (o.convergence_only)
        return;
    if (!o.averaged)
        snapshot(g, w);
    if (o.trials && retry<Z>(g, w, y, o, gate))
        return;
    complete(g, w, y, o, gate);
}
QC_RATE_KERNEL Result decode(const Plan &g, Work &w, const I *y, U *out, const Options &o, int cap = 1,
                             Verify cb = nullptr, void *ctx = nullptr) {
    Gate gate{w.candidate, cb, ctx, cap, {}, out, (g.k + 7) / 8, {}};
    if (cap < 1 || cap > 64 || (cap > 1 && !cb) || o.steps < 2 || o.steps > 1024 || o.span < 1 ||
        o.span > 1024 || o.trials < 0 || o.trials > 512 || o.extra < 0 || o.extra > Width || o.gain < 1 ||
        o.gain > 64)
        return {};
    (g.z == 8 ? run<8> : g.z == 16 ? run<16> : g.z == 32 ? run<32> : run<64>)(g, w, y, o, gate);
    return gate.d;
}
static_assert(sizeof(Work) + sizeof(Plan) + 2048 + 2 * 224 + 256 + 3072 <= 32768);
} // namespace rate_core
