// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "graph.hpp"
#include "clean.hpp"
#include "light.hpp"
namespace sparse {
namespace {
QC_LOW_KERNEL void receive(const Plan &p, Arena &a, const I *in, int effort, bobcat_effort_t &stage,
                           Verify submit, void *ctx, bool single, int substituted,
                           const U *hard = nullptr) {
    stage = BOBCAT_EFFORT_ULTRA_FAST;
    int magnitude = 0, i = 0, zeros = 0;
    for (; i < p.n; ++i) {
        int v = in[i];
        if (!v) {
            ++zeros;
            continue;
        }
        int m = v < 0 ? -v : v;
        if (magnitude && m != magnitude)
            break;
        magnitude = m;
    }
    if (i == p.n && zeros && magnitude) {
        a.erased.rows[0][0] = 0;
        if (a.erased.recover(p, in) && submit(a.erased.msg, ctx))
            return;
    }
    a.normal.natural[0] = 0;
    Light::decodeLight(p, a.normal, in, effort, stage, submit, ctx, single, substituted, hard);
}
} // namespace
} // namespace sparse
