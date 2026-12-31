// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "dual.hpp"
namespace rate {
struct Config {
    int bases = 4, groups = 1, span = 24, bias = 4, pins = 5, gain = 34;
    Limits lim{};
    int perturb = 6, active = 0, random = 0, warm = 0, amplitude = 120, recheck = 0;
};
struct Context {
    Pool list;
    U sent[64][224];
    int bytes, cap;
    U *out;
    Verify cb;
    void *ctx;
    Result d;
    bool offer(const U *p, int stage) {
        if (d.calls >= cap)
            return true;
        for (int j = 0; j < d.calls; ++j)
            if (!__builtin_memcmp(sent[j], p, bytes))
                return false;
        __builtin_memcpy(sent[d.calls++], p, bytes);
        if (!cb || cb(p, ctx)) {
            __builtin_memcpy(out, p, bytes);
            d.ok = true;
            d.stage = stage;
            return true;
        }
        return d.calls == cap;
    }
    bool finish(int stage = 9) {
        for (int j = 0; j < list.used; ++j)
            if (offer(list.msg[list.idx[j]], stage))
                return true;
        return false;
    }
};
// Branch-major sign choices, 32 replicas of each lifted bit at adjacent addresses.
struct Branches {
    H pinned[32][10];
    S x[N][32];
    I msg[M][32];
    S tmp[D][32], cost[D][32];
    H link[M];
    H row[MaxRows + 1];
    S sign0[MaxRows], prior_sign[MaxRows], base[MaxRows];
#if defined(__GNUC__) && !defined(__clang__) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 3)
__attribute__((optimize("no-tree-pre", "no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#endif
    QC_RATE_KERNEL void sweep32(int rows) {
        for (int r = 0; r < rows; ++r) {
            int first = row[r], d = row[r + 1] - first;
            for (int l = 0; l < 32; l += L) {
                T sign = fill(prior_sign[r]), sum = fill(base[r]);
                for (int j = 0; j < d; ++j) {
                    int e = first + j;
                    T v = get(x[link[e]] + l) - widen(msg[e] + l);
                    T q = table(lut, mn(abs16(v), fill(63)));
                    sign ^= v;
                    sum = mn(sum + q, fill(4096));
                    put(tmp[j] + l, v);
                    put(cost[j] + l, q);
                }
                for (int j = 0; j < d; ++j) {
                    int e = first + j;
                    T v = get(tmp[j] + l);
                    T neg = (sign ^ v) < fill(0) ? fill(-1) : fill(0);
                    T w = inv(sum - get(cost[j] + l));
                    T previous = widen(msg[e] + l);
                    w = (previous ^ neg) < neg ? w - (w >> 1) : w;
                    T b = (w ^ neg) - neg;
                    pack(msg[e] + l, b);
                    put(x[link[e]] + l, v + b);
                }
            }
        }
    }
    int init32(const Plan &g, const I *y, const Config &o, const H *weak, int group, const S *acc,
               const S *early, const I *previous) {
        int z = g.z, t = 0, rows = 0;
        __builtin_memset(x, 0, sizeof(*x) * g.nc() * z);
        U keep[N]{};
        for (int i = 0; i < g.nc() * z; ++i)
            keep[i] = 1;
        for (int i = g.k; i < g.K * z; ++i) {
            keep[i] = 0;
            for (auto &v : x[i])
                v = 2048;
        }
        for (int i = 0; i < g.n; ++i) {
            int j = g.at(i);
            int prior = scale(y[i], o.gain);
            if (o.active && mag(y[i]) >= o.active && mag(acc[j]) >= 5 * o.active &&
                mag(early[j]) >= o.active && ((acc[j] ^ y[i]) >= 0) && ((early[j] ^ y[i]) >= 0))
                keep[j] = 0;
            for (auto &v : x[j])
                v = prior;
        }
        if (o.warm) {
            for (int i = 0; i < g.nc() * z; ++i) {
                if (o.active && mag(early[i]) >= o.active && mag(acc[i]) >= o.active * 4 &&
                    ((acc[i] ^ early[i]) >= 0))
                    keep[i] = 0;
                for (auto &v : x[i])
                    v = early[i];
            }
        }
        for (int a = 0; a < (o.random ? o.random * o.pins : 40); ++a)
            keep[weak[a]] = 1;
        for (int r = 0; r < g.nr(); ++r)
            for (int l = 0; l < z; ++l) {
                row[rows] = t;
                int s = 0, phi0 = 0, ext = 0;
                for (int j = g.row[r]; j < g.row[r + 1]; ++j) {
                    auto e = g.e[j];
                    int i = e.c * z + ((l + e.s) & (z - 1));
                    int m = o.warm ? previous[j * z + l] : 0;
                    if (keep[i]) {
                        __builtin_memset(msg[t], m, 32);
                        link[t++] = i;
                    } else {
                        int v = x[i][0] - m;
                        s ^= x[i][0];
                        ext ^= v;
                        phi0 += lut[low(63, mag(v))];
                    }
                }
                prior_sign[rows] = ext;
                base[rows] = low(4096, phi0);
                sign0[rows++] = s;
            }
        row[rows] = t;

        for (int l = 0; l < 32; ++l) {
            unsigned s = (32 * group + l + 1) * 2654435761u;
            for (int j = 0; j < o.pins; ++j) {
                int index = j + o.pins * ((32 * group + l) >> o.pins);
                int sign = (l >> j) & 1;
                if (o.warm && o.random) {
                    auto next = [&]() {
                        s ^= s << 13;
                        s ^= s >> 17;
                        s ^= s << 5;
                        return s;
                    };
                    index = j * o.random + (((next() >> 16) * o.random) >> 16);
                    int delta = early[weak[index]] * 2;
                    sign = int(next() >> 24) >= 128 + (delta > 116 ? 116 : delta < -116 ? -116 : delta);
                } else if (group && !o.random) {
                    s = ((32 * group + l) >> o.pins) * 2654435761u;
                    s ^= s >> 16;
                    s *= 0x7feb352d;
                    s ^= s >> 15;
                    int nb = group < 3 ? 2 : group < 10 ? 4 : 8;
                    index = j + o.pins * ((s >> (4 * j)) % nb);
                } else if (o.random) {
                    s = s * 1664525 + 1013904223;
                    int nb = o.random ? o.random : (group % 3 + 2) * 2;
                    index = j + o.pins * ((s >> 16) % nb);
                    sign = s >> 31;
                    if (o.pins > 5 && (s & 3) == 0)
                        sign = early[weak[index]] < 0;
                }
                pinned[l][j] = weak[index];
                if (o.warm)
                    x[weak[index]][l] += sign ? -o.amplitude : o.amplitude;
                else
                    x[weak[index]][l] = sign ? -160 : 160;
            }
        }
        return rows;
    }
    QC_RATE_KERNEL void residual(int rows, H *counts) {
        __builtin_memset(counts, 0, 64);
        for (int l = 0; l < 32; l += L) {
            T sum = fill(0);
            for (int r = 0; r < rows; ++r) {
                T s = fill(sign0[r]);
                for (int j = row[r]; j < row[r + 1]; ++j)
                    s ^= get(x[link[j]] + l);
                sum -= s >> 15;
            }
            put((S *)counts + l, sum);
        }
    }
};
struct ExtraWork {
    struct Completion {
        Engine eng;
        Checks checks;
    };
    union {
        Completion osd;
        Branches branch;
        Work w;
    };
    Context gate;
    S rank[8][2048], early[N], acc[N];
    I previous[M];
    H weak[256], best[8];
    U candidate[224];
    QC_RATE_KERNEL void sortbits(const Plan &g, int bias) {
        int dg[C]{}, hist[512]{};
        for (int j = 0; j < g.row[g.nr()]; ++j)
            ++dg[g.e[j].c];
        auto score = [&](int i) { return low(511, mag(early[i]) + 128 - bias * low(16, dg[i / g.z])); };
        for (int i = 0; i < g.nc() * g.z; ++i)
            if (i < g.k || i >= g.K * g.z)
                ++hist[score(i)];
        int s = 0;
        for (auto &t : hist) {
            int a = t;
            t = s;
            s += a;
        }
        for (int i = 0; i < g.nc() * g.z; ++i)
            if (i < g.k || i >= g.K * g.z) {
                int j = hist[score(i)]++;
                if (j < 256)
                    weak[j] = i;
            }
    }
    bool collect(const Plan &g, const I *y, const Config &o) {
        sortbits(g, o.bias);
        for (auto &b : best)
            b = 65535;
        int extra = o.bases - 2;
        for (int b = 0; b < o.groups; ++b) {
            auto &a = *activate<Branches>(&branch);
            int rows = a.init32(g, y, o, weak, b, acc, early, previous);
            H counts[32];
            unsigned done = 0;
            for (int t = 1; t <= o.span; ++t) {
                a.sweep32(rows);
                ++gate.d.iterations;
                if (t % 8 && t != o.span)
                    continue;
                a.residual(rows, counts);
                for (int j = 0; j < 32; ++j)
                    if (!counts[j] && !((done >> j) & 1)) {
                        __builtin_memset(candidate, 0, gate.bytes);
                        for (int i = 0; i < g.k; ++i)
                            if (a.x[i][j] < 0)
                                flip(candidate, i);
                        if (gate.cb && gate.cap > 1) {
                            if (gate.offer(candidate, 3))
                                return true;
                        } else {
                            int cost = 0;

                            for (int i = 0; i < g.n; ++i)
                                if ((a.x[g.at(i)][j] < 0) != (y[i] < 0))
                                    cost += mag(q4(y[i]));
                            gate.list.add(candidate, cost);
                        }
                        done |= 1u << j;
                    }
            }
            // A verified caller has already seen each converged word.
            // Unverified low-SNR admission compares all successes within
            // the first successful group at exact channel cost.
            if (gate.cap == 1 && !o.recheck && gate.list.used)
                return gate.finish(3);
            for (int j = 0; j < 32 && extra > 0; ++j) {
                int u = 0;
                for (int t = 1; t < extra; ++t)
                    if (best[t] > best[u])
                        u = t;
                if (best[u] <= counts[j])
                    continue;
                best[u] = counts[j];
                unsigned s = unsigned(32 * b + j + 1) * 2654435761u;
                for (int i = 0; i < g.n; ++i) {
                    s = 1664525 * s + 1013904223;
                    int q = g.at(i), posterior = a.x[q][j];
                    rank[2 + u][i] = posterior + int((s >> 16) % (2 * o.perturb + 1)) - o.perturb;
                }
                // Keep a forced sign but undo its imposed reliability.
                for (int l = 0; l < o.pins; ++l) {
                    int q = a.pinned[j][l], i = q;
                    if (q >= g.k) {
                        i = g.k;
                        while (i < g.n && g.at(i) < q)
                            ++i;
                        if (i == g.n || g.at(i) != q)
                            continue;
                    }
                    int v = mag(early[q]);
                    if (!v)
                        v = 1;
                    rank[2 + u][i] = a.x[q][j] < 0 ? -v : v;
                }
            }
        }
        return false;
    }
    template <int Z> QC_RATE_KERNEL void run(const Plan &g, const Checks *h, const I *y, const Config &o) {
        activate<Work>(&w);
        gate.list.clear(g.k, gate.cap);
        BP &a = *activate<BP>(&w.bp);
        init<Z>(g, a, y, o.gain);
        for (int j = 1; j <= 80; ++j) {
            sweep<Z>(g, a);
            if (j < 2 || (j > 8 && (j & 1)))
                continue;
            decide<Z>(g, a, w.hard);
            int r = syndrome(g, w.hard);
            gate.d.residual = r;
            gate.d.iterations = j;
            if (!r) {
                payload(g, w.hard, candidate);
                if (gate.cap == 1 && o.recheck && j >= o.recheck) {
                    int cost = 0;
                    for (int i = 0; i < g.n; ++i) {
                        int u = g.at(i);
                        if (bool((w.hard[u / Z] >> (u % Z)) & 1) != (y[i] < 0))
                            cost += mag(q4(y[i]));
                    }
                    gate.list.add(candidate, cost);
                } else if (gate.offer(candidate, 1))
                    return;
            }
            if (j == 12 && o.warm)
                __builtin_memcpy(previous, a.m, Z * g.row[g.nr()]);
            if (j == 8 || j == 12 || j == 16 || j == 32 || j == 56 || j == 80) {
                for (int c = 0; c < g.nc(); ++c) {
                    auto p = a.x + 2 * Z * c + ((Z - g.rotation[c]) & (Z - 1));
                    for (int l = 0; l < Z; ++l) {
                        int i = c * Z + l;
                        if (j == 8)
                            acc[i] = p[l];
                        else if (j == 12)
                            early[i] = p[l];
                        else
                            acc[i] += p[l];
                    }
                }
            }
        }
        for (int i = 0; i < g.n; ++i) {
            int j = g.at(i);
            rank[0][i] = acc[j] + 2 * q4(y[i]);
            rank[1][i] = early[j] + 4 * q4(y[i]);
        }
        if (o.groups && collect(g, y, o))
            return;
        if (o.bases > 0) {
            auto &v = *activate<Completion>(&osd);
            if (!h) {
                v.checks.from(g);
                h = &v.checks;
            }
            for (int t = 0; t < o.bases; ++t)
                v.eng.search(*h, y, rank[t], o.lim, gate.list);
        }
        gate.finish();
    }
    Result apply(const Plan &g, const Checks *h, const I *y, U *out, const Config &o, int cap = 1,
                 Verify cb = nullptr, void *ctx = nullptr) {
        if (o.active < 0 || o.active > 127 || cap < 1 || cap > 64 || (cap > 1 && !cb) || o.bases < 0 ||
            o.bases > 8 || (o.bases > 2 && !o.groups) || o.groups < 0 || o.groups > 1024 || o.span < 1 ||
            o.span > 256 || o.pins < 4 || o.pins > 10 || o.random < 0 || o.random > 256 / o.pins ||
            o.amplitude < 1 || o.amplitude > 512 || (!o.random && o.pins > 5) || o.bias < 0 || o.bias > 8 ||
            o.gain < 1 || o.gain > 64 || o.perturb < 0 || o.perturb > 128 || o.lim.pairs < 1 ||
            o.lim.pairs > 128 || g.nr() * g.z > MaxRows ||
            (h && (h->rows > MaxRows || h->m > MaxRows || h->n != g.n || h->k != g.k)))
            return {};
        gate.cap = cap;
        gate.bytes = (g.k + 7) / 8;
        gate.cb = cb;
        gate.ctx = ctx;
        gate.out = out;
        gate.d = {};
        if (g.z == 32)
            run<32>(g, h, y, o);
        else if (g.z == 64)
            run<64>(g, h, y, o);
        else if (g.z == 16)
            run<16>(g, h, y, o);
        else
            run<8>(g, h, y, o);
        return gate.d;
    }
};
} // namespace rate
