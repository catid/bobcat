// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "route.hpp"
namespace rate {
inline Result quick(const Plan &g, ExtraWork &a, const I *y, U *out, int tier, Verify cb, void *ctx) {
    if (!cb || tier < 0 || tier > 2 || !primary_decode(g))
        return {};
    int sum = 0;
    for (int i = 0; i < g.n; ++i)
        sum += mag(q4(y[i]));
    if (sum >= threshold(g) * g.n) {
        Work &w = *activate<Work>(&a.w);
        return compact(g, w, y, out, 64, cb, ctx);
    }
    auto opt = config(g, tier, 64, false);
    if (g.n == 1024)
        return a.apply(g, nullptr, y, out, opt, 64, cb, ctx);
    opt.bases = 0;
    opt.span = tier == 0 ? 12 : tier == 1 ? 19 : g.k == 1536 ? 26 : 28;
    auto d = a.apply(g, nullptr, y, out, opt, 64, cb, ctx);
    if (d.ok || d.calls >= 64)
        return d;
    // rate's 448-column restricted system admits an inconsistent result.
    // All previously submitted words count against the same external budget.
    Work &w = *activate<Work>(&a.w);
    for (int i = 0; i < g.nc() * g.z; ++i) {
        int r = a.acc[i] / 6;
        w.rel[i] = r < -127 ? -127 : low(127, r);
    }
    for (int i = 0; i < g.n; ++i) {
        int r = a.rank[0][i] / 6;
        w.rel[g.at(i)] = r < -127 ? -127 : low(127, r);
    }
    auto submit = [](const U *p, void *ctx) { return static_cast<Context *>(ctx)->offer(p, 9); };
    Gate tail{w.candidate, submit, &a.gate, 64, {}, a.candidate, (g.k + 7) / 8, {}};
    auto opts = settings(g, tier);
    opts.extra = 72;
    opts.singles = 63;
    opts.pairs = 52;
    opts.triples = 26;
    opts.quads = 0;
    complete(g, w, y, opts, tail);
    a.gate.d.free = tail.d.free;
    return a.gate.d;
}
} // namespace rate
