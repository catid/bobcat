// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "common.hpp"
namespace half {
// Bounded first-order ordered-statistics completion for verified stalls.
// Freeze the reliable systematic decisions. Solve for the remaining 64
// coordinates using independent observations in reliability order.
struct Completion {
    S post[N];
    uint16_t order[N];
    W response[16][18], row[64], rhs[64];

    QC_HALF_KERNEL void collect(const Plan &p, Work &w, int gain) {
        reset(p, w, p.layout[0], gain);
        int z = p.g.z;
        for (int t = 1; t <= 16; ++t) {
            step(p, w, 0);
            if (t % 4)
                continue;
            for (int c = 0; c < 34; ++c) {
                auto *v = w.x + c * 128 + z - p.layout[0].rotation[c];
                for (int j = 0; j < z; ++j) {
                    auto &x = post[c * z + j];
                    x = S((t == 4 ? 0 : x) + std::clamp(int(v[j]), -511, 511));
                }
            }
        }
    }
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    QC_HALF_KERNEL
#endif
    int sort(const Plan &p) {
        uint16_t *bin = reinterpret_cast<uint16_t *>(response);
        for (int i = 0; i < 512; ++i) {
            uint16_t z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z0));
#endif
            bin[i] = z0;
        }
        const int m = 16 * p.g.z;
        auto index = [&](int i) { return std::min(511, mag(post[i])); };
        for (int i = 0; i < 34 * p.g.z; ++i)
            if (i < p.k || i >= m)
                ++bin[index(i)];
        int size = 0;
        for (int i = 0; i < 512; ++i) {
            int count = bin[i];
            bin[i] = uint16_t(size);
            size += count;
        }
        for (int i = 0; i < 34 * p.g.z; ++i)
            if (i < p.k || i >= m)
                order[bin[index(i)]++] = uint16_t(i);
        return size;
    }
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    QC_HALF_KERNEL
#endif
    bool recover(const Plan &p, Work &w, Gate &g, int gain) {
        collect(p, w, gain);
        const int z = p.g.z, size = sort(p);
        W fixed[34];
        for (int i = 0; i < 34; ++i) {
            W z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z0));
#endif
            fixed[i] = z0;
        }
        int weak[64], used = 0;
        for (int j = 0; j < size; ++j) {
            int i = order[j];
            if (i >= p.k)
                continue;
            if (used < 64)
                weak[used++] = i;
            else if (post[i] < 0)
                fixed[i / z] |= W(1) << (i % z);
        }
        if (used < 64)
            return false;
        full(p.g, p.inv, fixed);
        for (int c = 0; c < 16; ++c) {
            W unit[34];
            for (int i = 0; i < 34; ++i) {
                W z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
                asm("" : "+r"(z0));
#endif
                unit[i] = z0;
            }
            unit[c] = 1;
            full(p.g, p.inv, unit);
            for (int i = 0; i < 18; ++i) {
                W u = unit[16 + i];
#if defined(__GNUC__) && !defined(__clang__)
                asm("" : "+r"(u));
#endif
                response[c][i] = u;
            }
        }
        for (int i = 0; i < 64; ++i) {
            W z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z0));
#endif
            row[i] = z0;
        }
        int rank = 0;
        for (int j = size - 1; j >= 0 && rank < 64; --j) {
            int i = order[j], c = i / z, lane = i % z;
            W eq = 0;
            if (c < 16) {
                for (int b = 0; b < 64; ++b)
                    if (weak[b] == i)
                        eq = W(1) << b;
            } else {
                for (int b = 0; b < 64; ++b) {
                    int x = weak[b], at = (lane + z - x % z) % z;
                    eq |= ((response[x / z][c - 16] >> at) & 1) << b;
                }
            }
            W v = ((fixed[c] >> lane) & 1) ^ W(post[i] < 0);
            if (rank)
                v |= W(1) << (64 - rank);
            while (eq) {
                int b = first_set64(eq);
                if (!row[b]) {
                    row[b] = eq;
                    rhs[b] = v;
                    ++rank;
                    break;
                }
                eq ^= row[b];
                v ^= rhs[b];
            }
        }
        if (rank != 64)
            return false;
        for (int b = 63; b >= 0; --b)
            for (W v = row[b] & (row[b] - 1); v; v &= v - 1)
                rhs[b] ^= rhs[first_set64(v)];
        U msg[128];
        for (int t = 0; t < 16; ++t) {
            pack(p, fixed, msg);
            for (int b = 0; b < 64; ++b)
                set(msg, weak[b], int((rhs[b] ^ (t ? rhs[b] >> t : 0)) & 1));
            if (g.cb(msg, p.k, g.ctx))
                return true;
        }
        return false;
    }
};
static_assert(sizeof(Work) + sizeof(Completion) <= 32768);

struct Suspicion {
    S cell[64], val[64], score[64];
    QC_HALF_KERNEL void rank(const Plan &p, Work &w, int weight) {
        int z = p.g.z;
        int degree[34] = {};
        for (auto &r : p.g.row)
            for (auto e : r)
                ++degree[e.c];
        for (int j = 0; j < 64; j++)
            score[j] = -32767;
        for (int c = 0; c < 34; c++) {
            for (int j = 0; j < z; j++) {
                int i = c * z + j;
                if (i >= p.k && i < 16 * z)
                    continue;
                int a = addr(p, 0, i), post = w.x[a], priority = weight * degree[c] - mag(post);
                if (priority <= score[63])
                    continue;
                int h = 63;
                while (h && score[h - 1] < priority) {
                    score[h] = score[h - 1];
                    cell[h] = cell[h - 1];
                    val[h] = val[h - 1];
                    --h;
                }
                score[h] = priority;
                cell[h] = a;
                val[h] = post;
            }
        }
    }
    void setPins(const Plan &p, Work &w, int t, int width, int strength, int seed) {
        unsigned state = 2971215073u + unsigned(t) * 1640531527u;
        auto draw = [&]() {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state >> 24;
        };
        int group = t >> width;
        for (int j = 0; j < width; j++) {
            int h = ((seed == 2 ? t : group) * width + j) % 64;
            if (seed == 1)
                h = j * 16 + (draw() >> 4);
            int a = cell[h];
            int pr = val[h] * 2;
            bool flip = seed == 2   ? val[h] >= 0
                        : seed == 1 ? int(draw()) >= 128 + (pr > 116    ? 116
                                                            : pr < -116 ? -116
                                                                        : pr)
                                    : bool(t >> j & 1);
            w.x[a] += flip ? -strength : strength;
            w.x[a + p.g.z] = w.x[a];
        }
    }
};
QC_HALF_KERNEL bool close(const Plan &p, Work &w, Gate &g, int n, Ledger *book, int *found = nullptr) {
    for (int it = 1; it <= n; it++) {
        step(p, w, 0);
        if (it % 2 || first_failed(p, w, 0))
            continue;
        W b[34];
        if (decision(p, w, 0, b))
            continue;
        U m[128];
        pack(p, b, m);
        if (found) {
            *found = it;
            __builtin_memcpy(g.output, m, (p.k + 7) / 8);
            return true;
        }
        if (book)
            return book->send(g, p.k, m);
        // Compact storage is sized for all scheduled attempts.
        if (g.cb) {
            if (g.calls >= g.cap)
                return true;
            for (int i = 0; i < g.calls; i++)
                if (!__builtin_memcmp(w.seen + i * (((p.k + 7) / 8)), m, ((p.k + 7) / 8)))
                    return false;
            __builtin_memcpy(w.seen + g.calls++ * (((p.k + 7) / 8)), m, ((p.k + 7) / 8));
            if (!g.cb(m, p.k, g.ctx))
                return g.calls == g.cap;
        }
        __builtin_memcpy(g.output, m, ((p.k + 7) / 8));
        return g.ok = true;
    }
    return false;
}
// A checkpoint holds one copy of each active column and edge. A full
// Work copy would exceed the 32 KiB arena even at the smaller lifts.
struct Checkpoint {
    static constexpr int lift = 35;
    S x[34][lift];
    I m[108][lift];
    template <bool Save> void transfer(Work &w) {
        for (int c = 0; c < 34; ++c) {
            S *v = w.x + c * 128;
            if constexpr (Save)
                __builtin_memcpy(x[c], v, sizeof x[c]);
            else {
                __builtin_memcpy(v, x[c], sizeof x[c]);
                mirror(v, lift);
            }
        }
        for (int j = 0; j < 108; ++j) {
            I *v = w.m + j * 64;
            if constexpr (Save)
                __builtin_memcpy(m[j], v, sizeof m[j]);
            else
                __builtin_memcpy(v, m[j], sizeof m[j]);
        }
    }
};
static_assert(sizeof(Work) + sizeof(Checkpoint) <= 32768);
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
QC_HALF_KERNEL
#endif
bool retry(const Plan &p, Work &w, Gate &g, const Options &o, Ledger *book, Work *cache) {
    Suspicion rank{};
    const auto fast = schedule(p, 1), balanced = schedule(p, 2);
    const int shared = g.stage && g.tier >= 2 ? (g.tier == 2 ? fast.attempts : balanced.attempts) : 0;
    const int bytes = (p.k + 7) / 8;
    static_assert(10 * 128 <= sizeof w.seen);
    int found[10];
    for (int i = 0; i < 10; ++i) {
        int z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(z0));
#endif
        found[i] = z0;
    }
    if (shared && !book)
        g.calls = 0;
    for (int t = 0; t < o.attempts; t++) {
        if (!t || !cache) {
            reset(p, w, p.layout[0], o.retryGain);
            for (int j = 0; j < o.warm; j++)
                step(p, w, 0);
            if (!t)
                rank.rank(p, w, o.bias);
            if (cache) {
                __builtin_memcpy(cache->x, w.x, sizeof w.x);
                __builtin_memcpy(cache->m, w.m, sizeof w.m);
            }
        } else {
            __builtin_memcpy(w.x, cache->x, sizeof w.x);
            __builtin_memcpy(w.m, cache->m, sizeof w.m);
        }
        rank.setPins(p, w, t, o.pins, o.amplitude, o.seed);
        if (t < shared) {
            int depth = g.tier == 3 && balanced.depth > o.depth ? balanced.depth : o.depth;
            if (close(p, w, g, depth, nullptr, &found[t]))
                __builtin_memcpy(w.seen + t * bytes, g.output, bytes);
            if (t + 1 != shared)
                continue;
            for (int e = 1; e <= g.tier; ++e) {
                *g.stage = static_cast<bobcat_effort_t>(e);
                const auto &level = e == 1 ? fast : e == 2 ? balanced : o;
                for (int i = 0; i < shared && i < level.attempts; ++i) {
                    if (!found[i] || found[i] > level.depth)
                        continue;
                    auto *candidate = w.seen + i * bytes;
                    if (book) {
                        if (book->send(g, p.k, candidate))
                            return true;
                    } else if (g.cb(candidate, p.k, g.ctx)) {
                        return g.ok = true;
                    }
                }
            }
        } else if (close(p, w, g, o.depth, book)) {
            return true;
        }
    }
    return false;
}
inline bool compact(const Plan &p, Work &w, const I *y, Gate &g, const Options &o) {
    g.ok = false;
    g.calls = 0;
    if (g.cap < 1 || g.cap > 64 || (!g.cb && g.cap != 1) || !valid(o) || o.first || o.bases ||
        unsigned((o.attempts + 1) * (((p.k + 7) / 8))) > sizeof w.seen)
        return false;
    channel(p, w, y);
    reset(p, w, p.layout[0], o.gain);
    if (!close(p, w, g, o.initial, nullptr))
        retry(p, w, g, o, nullptr, nullptr);
    return g.ok;
}
} // namespace half
