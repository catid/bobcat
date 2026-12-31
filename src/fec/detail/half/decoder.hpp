// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "compact.hpp"
#include "beam.hpp"
#include "basis.hpp"
namespace half {
struct alignas(64) Extra {
    union {
        Work cache;
        Beam beam;
        Basis basis;
    };
    Samples samples;
    Ledger book;
    Stats stats;
};
static_assert(sizeof(Extra) + sizeof(Work) <= 524288);
QC_HALF_KERNEL bool initial(const Plan &p, Work &w, Gate &g, Extra &d, const Options &o) {
    reset(p, w, p.layout[0], o.gain);
    d.samples.count = 1;
    for (int j = 1; j <= o.initial; j++) {
        step(p, w, 0);
        if (o.bases && (j == 8 || j == 16 || j == 32 || j == 64))
            d.samples.sample(p, w, j == 8);
        if (!(j & 1) && !first_failed(p, w, 0)) {
            W bits[34];
            if (!decision(p, w, 0, bits)) {
                U m[128];
                pack(p, bits, m);
                if (d.book.send(g, p.k, m))
                    return true;
                if (j < 8)
                    d.samples.sample(p, w, true);
                break;
            }
        }
    }
    return false;
}
inline bool receive(const Plan &p, Work &w, const I *y, Gate &g, Extra &d, const Options &o) {
    g.ok = false;
    g.calls = 0;
    if (g.cap < 1 || g.cap > 64 || (!g.cb && g.cap != 1) || !valid(o))
        return false;
    d.stats = {};
    channel(p, w, y);
    if (initial(p, w, g, d, o))
        return g.ok;
    int confident = 0;
    if (o.selective) {
        for (int c = 0; c < 34; c++)
            for (int j = 0; j < p.g.z; j++)
                confident += mag(w.x[c * 128 + j]) >= 64;
    }
    if (o.attempts && retry(p, w, g, o, &d.book, activate<Work>(&d.cache)))
        return g.ok;
    if (g.stage)
        *g.stage = static_cast<bobcat_effort_t>(g.tier);
    // Limit completion to stalls with many already reliable decisions.
    if (o.selective && confident < o.selective * p.g.z) {
        // Energy is a second indicator of high-confidence receptions,
        // including heavily punctured words. No signal level is supplied.
        int energy = 0;
        for (int j = 0; j < p.n; j++)
            energy += y[j] * y[j];
        if (energy < p.n * (p.k == 552 ? 968 : 902))
            return false;
    }
    if (o.first) {
        reset(p, w, p.layout[0], o.retryGain);
        for (int j = 0; j < o.warm; j++)
            step(p, w, 0);
        auto b = activate<Beam>(&d.beam);
        if (b->run(p, w, g, d.book, d.samples, o, d.stats))
            return g.ok;
    }
    if (o.bases) {
        auto a = activate<Basis>(&d.basis);
        a->run(p, w, g, d.book, d.samples, o, d.stats);
    }
    return g.ok;
}
} // namespace half
