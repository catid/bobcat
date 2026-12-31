// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "profile.hpp"
namespace half {
struct Options {
    int initial = 64, gain = 35, warm = 12, freeze = 40, first = 12, second = 20, pins = 2, amplitude = 103;
    int bases = 2, left = 144, span = 300, pairs = 32, triples = 12, hits = 1400, exchanges = 40;
    int tables = 0, seed = 0, attempts = 0, depth = 44, retryGain = 32, bias = 4, selective = 0;
};
inline bool valid(const Options &o) {
    return o.initial >= 8 && o.initial <= 128 && o.gain > 0 && o.gain <= 64 && o.warm >= 0 && o.warm <= 64 &&
           o.freeze >= 0 && o.freeze <= 256 && o.first >= 0 && o.first <= 128 && o.second >= 0 &&
           o.second <= 128 && o.pins >= 1 && o.pins <= 4 && o.amplitude >= 0 && o.amplitude <= 512 &&
           o.bases >= 0 && o.bases <= 4 && o.left >= 0 && o.left <= 180 && o.span >= 1 && o.span <= 360 &&
           o.pairs >= 0 && o.pairs <= o.span && o.triples >= 0 && o.triples <= o.pairs && o.hits >= 0 &&
           o.hits <= 65536 && o.exchanges >= -1 && o.attempts >= 0 && o.attempts <= 64 && o.depth >= 0 &&
           o.depth <= 128 && o.retryGain > 0 && o.retryGain <= 64 && o.bias >= 0 && o.bias <= 128 &&
           o.selective >= 0 && o.selective <= 34;
}
inline Options schedule(const Plan &p, int tier, bool low = false) {
    Options o;
    o.first = o.second = o.bases = 0;
    o.amplitude = 84;
    o.bias = 2;
    o.attempts = p.g.z <= 32 ? 16 : 10;
    o.warm = 16;
    if (p.k == 384) {
        o.attempts = 24;
        o.depth = 42;
        o.retryGain = 35;
        o.warm = 10;
    }
    if (p.k == 512) {
        o.attempts = 24;
        o.depth = 32;
        o.pins = 3;
    }
    if (p.k == 552) {
        o.attempts = 16;
        o.depth = 32;
        o.pins = 3;
        o.bias = 4;
    }
    if (p.k == 768) {
        o.attempts = 16;
        o.depth = 42;
        o.bias = 4;
    }
    if (p.k == 1024) {
        o.attempts = 10;
        o.depth = 40;
        o.retryGain = 35;
    }
    if (tier == 0) {
        o.initial = p.g.z <= 32 ? 48 : 28;
        o.attempts = 0;
    }
    if (tier == 1) {
        o.attempts = p.g.z <= 32 ? 4 : 2;
        o.depth = 28;
    }
    if (tier == 2) {
        o.attempts = p.g.z <= 32 ? 10 : 5;
        o.depth = 34;
    }
    if (low && tier == 3) {
        if (p.k == 512)
            o.attempts = 18;
        if (p.k == 552)
            o.attempts = 12;
        if (p.k == 768)
            o.attempts = 14;
        if (p.k == 1024)
            o.attempts = 8;
    }
    if (!low && tier == 3) {
        o.first = 12;
        o.second = 20;
        o.bases = 3;
        o.selective = 23;
        o.freeze = 88;
        o.left = 148;
        o.span = 320;
        o.pairs = 52;
        o.triples = 20;
    }
    return o;
}
struct Ledger {
    U history[64][128];
    bool send(Gate &g, int k, const U *msg) {
        int nb = ((k + 7) / 8);
        if (g.cb) {
            if (g.calls >= g.cap)
                return true;
            for (int i = 0; i < g.calls; i++)
                if (!__builtin_memcmp(history[i], msg, nb))
                    return false;
            __builtin_memcpy(history[g.calls++], msg, nb);
            if (!g.cb(msg, k, g.ctx))
                return g.calls == g.cap;
        }
        __builtin_memcpy(g.output, msg, nb);
        return g.ok = true;
    }
};
struct Samples {
    S post[4][N];
    int count;
    void sample(const Plan &p, const Work &w, bool first) {
        int z = p.g.z;
        for (int c = 0; c < 34; c++) {
            auto v = w.x + c * 128 + z - p.layout[0].rotation[c];
            for (int j = 0; j < z; j++) {
                S &x = post[0][c * z + j];
                x = v[j] + (first ? 0 : x);
            }
        }
    }
};
struct Stats {
    int active, edges, stages, probes, hits, scored, swaps, quads;
};
} // namespace half
