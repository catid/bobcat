// SPDX-License-Identifier: BSD-3-Clause
// Last verified control. Share the callback budget across independent restart schedules.
#pragma once
#include "quick.hpp"
namespace rate {
inline Result cascade(const Plan &g, ExtraWork &a, const I *y, U *out, int tier, Verify cb, void *ctx) {
    if (!cb || tier < 0 || tier > 2 || !primary_decode(g))
        return {};
    int sum = 0;
    for (int i = 0; i < g.n; ++i)
        sum += mag(q4(y[i]));
    if (sum < threshold(g) * g.n)
        return quick(g, a, y, out, tier, cb, ctx);
    auto d = receive(g, a, y, out, tier, 8, cb, ctx);
    if (d.ok)
        return d;
    // Preserve all sent words and the real verifier. Only the inner gate
    // treats exhaustion as a stop signal. Its output is private scratch.
    a.gate.cap = 64;
    auto submit = [](const U *p, void *state) { return static_cast<Context *>(state)->offer(p, 10); };
    Work &w = *activate<Work>(&a.w);
    auto tail = compact(g, w, y, a.candidate, 64, submit, &a.gate);
    a.gate.d.iterations += tail.iterations;
    return a.gate.d;
}
} // namespace rate
