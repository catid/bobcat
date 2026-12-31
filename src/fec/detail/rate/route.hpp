// SPDX-License-Identifier: BSD-3-Clause
// to both the unchanged rate encoder and the corresponding receiver.
#pragma once
#include "rate.hpp"
#include "robust.hpp"
#include "erasure.hpp"
namespace rate {
#include "selected.inc"
inline bool primary(int n, int k) {
    return (n == 1024 && (k == 768 || k == 853 || k == 896)) ||
           (n == 2048 && (k == 1536 || k == 1707 || k == 1792));
}
inline bool primary_decode(const Plan &g) {
    return primary(g.n, g.k) || (g.n <= 2048 && g.k >= 128 && g.nr() * g.z <= 704 && g.nc() * g.z <= 2304);
}
inline bool setup(Plan &g, Work &w, int n, int k) {
    for (auto &s : custom)
        if (n == s.n && k == s.k)
            return unpack(g, s);
    return prepare(g, w, n, k);
}
inline Config config(const Plan &g, int tier, int cap, bool wide) {
    Config o;
    o.gain = 34;
    o.warm = 1;
    o.pins = 4;
    o.bias = 5;
    o.bases = 1;
    o.groups = 1;
    o.lim = {80, 32, 16};
    o.span = 24;
    if (g.n == 1024) {
        o.groups = 2;
        o.span = 24;
        o.lim = {100, 36, 18};
        if (g.k == 896) {
            o.span = 28;
            o.pins = 5;
        }
        if (cap == 1) {
            o.groups = 3;
            o.pins = 5;
            o.random = 6;
            if (g.k == 896) {
                o.groups = 5;
                o.span = 24;
                o.random = 4;
                o.bias = 6;
                o.amplitude = 52;
                o.lim = {96, 36, 16};
            }
        }
        if (g.k == 768) {
            o.random = 5;
            o.pins = 6;
            o.groups = 2;
            o.span = 26;
            o.bias = 6;
            o.amplitude = 44;
        }
    } else if (g.k == 1536) {
        o.span = 20;
        o.lim = {48, 24, 0};
    } else if (g.k == 1792) {
        o.span = 32;
        o.lim = {112, 36, 18};
    }
    if (tier == 0) {
        o.groups = 1;
        o.span = 12;
        o.lim = {48, 16, 0};
    }
    if (tier == 1) {
        o.groups = 1;
        o.span = 20;
        o.lim = {64, 24, 12};
    }
    if (wide && cap > 1) {
        o.groups = g.n == 1024 ? 96 : g.k == 1536 ? 48 : 128;
        o.bases = 6;
        o.span = 44;
        o.pins = 6;
        o.random = 10;
        o.bias = 4;
        o.lim = {128, 44, 22};
    }
    return o;
}
inline Result receive(const Plan &g, ExtraWork &a, const I *y, U *out, int tier, int cap, Verify cb = nullptr,
                      void *ctx = nullptr, bool wide = false) {
    if (tier < 0 || tier > 2 || cap < 1 || cap > 64 || (cap > 1 && !cb))
        return {};
    if (!primary(g.n, g.k)) {
        if (tier < 2 || !primary_decode(g)) {
            Work &w = *activate<Work>(&a.w);
            return decode(g, w, y, out, settings(g, tier), cap, cb, ctx);
        }
        // Rank by early reliability and column degree, excluding shortened
        // coordinates. Project the two posterior histories independently:
        // a restricted 448-column system can have no free columns here.
        Config o{.bases = 2,
                 .span = low(16, (12800 + g.n / 2) / g.n),
                 .pins = 4,
                 .gain = 32,
                 .lim = {64, 28, 14}};
        if (cap > 1) {
            o.lim = {48, 20, 10};
            o.span = low(o.span, 12);
        }
        int sum = 0;
        for (int j = 0; j < g.n; ++j)
            sum += mag(q4(y[j]));
        if (sum >= (threshold(g) + 3) * g.n) {
            o.bases = 4;
            o.groups = 2;
            o.span = 32;
            o.lim = {96, 40, 20};
            o.recheck = 6;
        }
        return a.apply(g, nullptr, y, out, o, cap, cb, ctx);
    }
    Config o = config(g, tier, cap, wide);
    // On high reliability frames keep extra proposals in reserve after
    // callback rejection. For cap one, re-rank troubled BP convergence.
    int sum = 0;
    for (int i = 0; i < g.n; ++i)
        sum += mag(q4(y[i]));
    if (sum >= threshold(g) * g.n) {
        o.warm = 0;
        o.random = 0;
        o.pins = 4;
        o.groups = 5;
        o.span = 40;
        o.bases = 6;
        o.lim = {128, 44, 22};
        o.recheck = 20;
    }
    return a.apply(g, nullptr, y, out, o, cap, cb, ctx);
}
} // namespace rate
namespace rate {
inline int byte_stride(const Plan &g) {
    return primary(g.n, g.k) ? burst_stride(g) : 1;
}
} // namespace rate
namespace rate {
// A late unverified convergence can be a local optimum. Use a few independent
// channel gains on the same scratch and compare viable words by cost.
QC_RATE_KERNEL int channel_cost(const Plan &g, const I *y, const U *msg) {
    U wire[256];
    encode(g, msg, wire);
    int total = 0;
    for (int i = 0; i < g.n; ++i)
        if (bit(wire, i) != (y[i] < 0))
            total += mag(q4(y[i]));
    return total;
}
QC_RATE_KERNEL Result guard(const Plan &g, Work &w, const I *y, U *out, Options o) {
    auto best = decode(g, w, y, out, o);
    if (best.ok && best.stage == 1 && best.iterations < 6)
        return best;
    int cost = best.ok ? channel_cost(g, y, out) : 100000000;
    U tmp[224];
    int iters = best.iterations;
    constexpr int gain[] = {27, 38, 24, 32};
    for (int a : gain) {
        o.gain = a;
        o.trials = 48;
        o.policy = 6;
        o.span = 32;
        auto test = decode(g, w, y, tmp, o);
        iters += test.iterations;
        if (!test.ok)
            continue;
        int q = channel_cost(g, y, tmp);
        if (q < cost) {
            __builtin_memcpy(out, tmp, (g.k + 7) / 8);
            cost = q;
            best = test;
        }
    }
    best.iterations = iters;
    return best;
}
inline Result compact(const Plan &g, Work &w, const I *y, U *out, int cap = 1, Verify cb = nullptr,
                      void *ctx = nullptr) {
    auto o = settings(g, 2);
    o.averaged = true;
    o.steps = 80;
    int sum = 0;
    for (int i = 0; i < g.n; ++i)
        sum += mag(q4(y[i]));
    if (sum >= threshold(g) * g.n) {
        if (cb && cap == 64) {
            Extra info;
            return verified(g, w, y, out, 2, cb, ctx, info);
        }
        if (!cb && cap == 1)
            return guard(g, w, y, out, o);
    }
    return decode(g, w, y, out, o, cap, cb, ctx);
}
} // namespace rate
