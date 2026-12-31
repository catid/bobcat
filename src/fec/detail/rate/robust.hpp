// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "family.hpp"
namespace rate_core {
inline int threshold(const Plan &g) {
    // Integer mean absolute Q4, including erasures (zero), clipped at 127.
    if (10 * g.k < 7 * g.n)
        return g.n < 1024 ? 41 : 38;
    if (5 * g.k < 4 * g.n - 20)
        return g.n < 1024 ? 51 : g.n < 1536 ? 49 : 47;
    if (100 * g.k < 82 * g.n)
        return 57;
    if (100 * g.k < 86 * g.n)
        return g.n < 1024 ? 66 : g.n < 1536 ? 64 : 62;
    return g.n < 1024 ? 75 : g.n < 1536 ? 73 : 71;
}
struct Extra {
    int trigger = 0, passes = 0;
};
QC_RATE_KERNEL Result verified(const Plan &g, Work &w, const I *y, U *out, int tier, Verify cb, void *ctx,
                               Extra &info) {
    info = {};
    if (!cb || tier < 0 || tier > 2)
        return {};
    int sum = 0;
    for (int i = 0; i < g.n; ++i)
        sum += mag(q4(y[i]));
    if (sum < g.n * threshold(g))
        return decode(g, w, y, out, settings(g, tier), 64, cb, ctx);
    info.trigger = 1;
    // Each stage raises the cumulative limit. Rejected messages cannot
    // consume the entire callback budget in the first basis.
    Gate gate{w.candidate, cb, ctx, 0, {}, out, (g.k + 7) / 8, {}};
    auto apply = g.z == 8 ? run<8> : g.z == 16 ? run<16> : g.z == 32 ? run<32> : run<64>;
    Options o = settings(g, 2);
    constexpr int gains[] = {34, 27, 39, 31, 24, 35, 30, 36};
    constexpr int modes[] = {0, 0, 2, 1, 0, 3, 0, 2};
    constexpr int policies[] = {3, 0, 1, 4, 6, 2, 9, 7};
    for (int i = 0; i < 8 && !gate.d.ok; ++i) {
        gate.cap = 8 * (i + 1);
        o.gain = gains[i];
        o.rank_mode = modes[i];
        o.policy = policies[i];
        o.trials = i == 0 ? 32 : 64;
        o.steps = i == 0 ? 72 : 104;
        o.span = i == 0 ? 24 : 32;
        o.pairs = 63;
        o.triples = 48;
        o.quads = 24;
        ++info.passes;
        apply(g, w, y, o, gate);
    }
    // On short codes a failed late basis can be highly correlated with
    // its restarts. Fill unused offers from early posteriors at different
    // channel gains, retaining at most three proposals for each new basis.
    if (g.n <= 1024 && !gate.d.ok) {
        o.trials = 0;
        o.rank_mode = 0;
        o.triples = 63;
        o.quads = 30;
        constexpr int sweeps[] = {2, 9};
        for (int j = 0; j < 2 && gate.d.calls < 64 && !gate.d.ok; ++j) {
            o.steps = sweeps[j];
            for (int t = 0; t <= 16 && gate.d.calls < 64 && !gate.d.ok; ++t) {
                o.gain = 32 + ((t & 1) ? -t - 1 : t);
                gate.cap = low(64, gate.d.calls + 3);
                apply(g, w, y, o, gate);
            }
        }
    }
    return gate.d;
}
} // namespace rate_core
