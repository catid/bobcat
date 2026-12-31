// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "branch.hpp"
#if defined(__AVX512BW__)
#include "group.hpp"
#endif
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-tree-sra")
#endif
namespace dense {
struct Config {
    int it = 16, gain = 31, damp = 13, ms = 0, groups = 2, steps = 12, scale = 0, width = 5, clip = 44;
    int bases = 6, pairs = 100, triples = 32, four = 18, options = 0;
};
__attribute__((noinline)) inline void copy_cfg(Config &dst, const Config &src) {
    const int *sp = &src.it;
    int *dp = &dst.it;
    for (int i = 0; i < 14; ++i) {
        int v = sp[i];
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(v));
#endif
        dp[i] = v;
    }
}
template <int W> struct Decoder {
    using C = Col<W>;
    using G = Layer<W * 4>;
    G layer;
    // Retain only one column per orbit, or all algebraic columns.
    C cache[W == 1 ? 2048 : 1024];
    S prior[4096], v[4096];
    B word[512];
    Pool pool;
    Search<W> search;
    Id order[4096];
    Config work_cfg, retry_cfg;
    Setup work_setup;
    typename G::State state;
    // Grouped check updates, branch exploration and late projections run
    // sequentially. The basis, saved messages and candidate pool stay live.
    union {
#ifdef __AVX512BW__
        parallel_checks::Group<W * 4> grouped;
#endif
        typename Search<W>::Table table;
        Batch batch;
        C raw[513];
    };
    Code<W> prepare(const Shape &s) {
        layer.prepare(s);
#ifdef __AVX512BW__
        if (s.z)
            (activate<parallel_checks::Group<W * 4>>(&grouped))->prepare(layer);
#endif
        Code<W> a{s, s.z != 0, cache};
        a.prepare();
        return a;
    }
    __attribute__((noinline)) void basis(const Code<W> &a, const S *x, const I *q, Gate &gate,
                                         const Config &c, bool extend = false) {
        int n = a.s.n;
        hard(x, word, n);
        auto &o = search;
        int z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(z0));
#endif
        work_setup.iters = z0;
        work_setup.gain = z0;
        work_setup.damp = z0;
        work_setup.singles = 512;
        work_setup.pairs = c.pairs;
        work_setup.triples = c.triples;
        work_setup.pins = z0;
        work_setup.avg = z0;
        work_setup.retries = z0;
        work_setup.span = c.four;
        Setup &set = work_setup;
        int m = o.build(a, x, q, word, set, order, a.qc ? nullptr : raw);
        if (m < 0)
            return;
        gate.res.bases++;
        if (!a.qc) {
            if (c.groups < 0) {
                if constexpr (W == 1)
                    o.narrow(m, set, gate.cap, -c.groups);
            } else if (!c.groups) {
                if (gate.single) {
                    // Start at the ordinary first-tier limits.
                    set.pairs /= 2;
                    set.triples = set.span = 0;
                }
                o.small(m, set, gate.cap);
            } else {
                o.screen = a.s.p * 44 / 100;
                o.enumerate(m, set, gate.cap);
                if (c.four > 0) {
                    o.threes(m, a.s.p, c.four, table, min(c.triples, c.pairs));
                    o.match(m, a.s.p, c.four, table);
                    if (c.scale && gate.res.bases == 1)
                        o.five(m, a.s.p, c.scale, table);
                }
            }
        } else {
            o.screen = a.s.p * 31 / 100;
            o.enumerate(m, set, gate.cap);
            if (c.four >= 80 && (gate.res.bases == 1 || c.four >= 1000)) {
                o.threes(m, a.s.p, c.four % 1000, table, min(c.triples, c.pairs));
                o.match(m, a.s.p, c.four % 1000, table);
            } else if (c.four < 80)
                for (int i = 4; i <= min(m, c.four); i++) {
                    o.xor_col(o.stage[0], o.syn, o.col[i]);
                    for (int j = 3; j < i; j++) {
                        o.xor_col(o.stage[1], o.stage[0], o.col[j]);
                        int d = o.delta[i] + o.delta[j];
                        for (int k = 2; k < j; k++) {
                            o.xor_col(o.stage[2], o.stage[1], o.col[k]);
                            for (int l = 1; l < k; l++) {
                                o.xor_col(o.stage[3], o.stage[2], o.col[l]);
                                o.score(o.stage[3], d + o.delta[k] + o.delta[l], i, j, k, l);
                            }
                        }
                    }
                }
        }
        int base = cost(word, q, n);
        auto save = [&](const B *w, int candidate) {
            pool.save(base + candidate, w, a.s.k() / 8);
            return false;
        };
        o.emit(word, save);
        if constexpr (W == 1) {
            // Before committing a costly algebraic projection, use the
            // same pivots for a larger search with the next tier's limits.
            if (!a.qc && gate.single && !c.groups && pool.count && pool.cost[pool.top()] > 2 * a.s.p) {
                set.pairs = c.pairs;
                set.triples = c.triples;
                set.span = c.four;
                o.small(m, set, 1);
                o.emit(word, save);
            }
            if (!extend || !a.qc || a.s.p != 64 || m < 64)
                return;
            // Strong observations can put a wrong sign far outside the
            // first 512 positions. Keep the first 64 independent choices
            // and stream the others in batches through the same storage.
            int r = 0, skip = 64, used = 64;
            o.screen = 0;
            o.best.reset(gate.cap);
            for (int t = 0; t < n; ++t) {
                int i = order[t];
                if (r < a.s.p && i == o.pivot[o.selected[r]]) {
                    ++r;
                    continue;
                }
                if (skip) {
                    --skip;
                    continue;
                }
                int slot = ++used;
                o.id[slot] = Id(i);
                o.transform_into(o.col[slot], a.column(i));
                int d = bit(word, i) ? -q[i] : q[i];
                o.xor_col(o.stage[0], o.syn, o.col[slot]);
                for (int j = 0; j <= 64; ++j) {
                    o.xor_col(o.stage[1], o.stage[0], o.col[j]);
                    o.score(o.stage[1], d + o.delta[j], slot, j, 0);
                }
                if (used == 512) {
                    o.emit(word, save);
                    o.best.reset(gate.cap);
                    used = 64;
                }
            }
            if (used > 64)
                o.emit(word, save);
        }
    }
#include "nearby.inc"
    __attribute__((noinline)) Result decode(const Code<W> &a, const I *q, Gate gate, const Config &cfg_in) {
        copy_cfg(work_cfg, cfg_in);
        Config &c = work_cfg;
        const Shape &s = a.s;
        if (!q || !gate.out || gate.k != s.k() || gate.cap < 1 || gate.cap > 64 ||
            (!gate.verify && gate.cap > 1))
            return {};
        pool.init(gate.cap);
        if (!a.qc) {
            activate<C[513]>(&raw);
            for (int i = 0; i < s.n; i++)
                prior[i] = q[i];
            basis(a, prior, q, gate, c);
            for (int t = 1; t < c.groups; t++) {
                uint32_t seed = 1377371u * t;
                for (int i = 0; i < s.n; i++) {
                    seed = 1664525u * seed + 1013904223u;
                    int z = 4 * mag(q[i]) + 1 + int((seed >> 16) % unsigned(c.clip));
                    v[i] = S(q[i] < 0 ? -z : z);
                }
                copy_cfg(retry_cfg, c);
                retry_cfg.pairs = c.steps;
                retry_cfg.triples = 0;
                retry_cfg.four = t % 2 ? c.width : 0;
                basis(a, v, q, gate, retry_cfg);
            }
            pool.send(gate);
            return gate.res;
        }
        // Q4 saturation is frequent on a clean channel. Switch to a
        // lower gain before converging to a trapping set or spending cap 1.
        int threshold = (s.n == 16 * s.p ? 89 : s.n == 32 * s.p ? 103 : 114);
        if (c.options & 32)
            threshold = (s.n == 16 * s.p ? 93 : s.n == 32 * s.p ? 107 : 114);
        auto strong = [&]() {
            int sum = 0;
            for (int i = 0; i < s.n; i++)
                sum += mag(q[i]);
            return sum > threshold * s.n;
        };
        const bool refine = gate.cap == 1 && (c.options & 64) && strong();
        bool cool = (c.options & 16) && strong();
        if (cool) {
            c.gain = 16;
            c.damp = 10;
            c.it = 26;
        }
        auto *bp = activate<typename G::State>(&state);
        int its;
#ifdef __AVX512BW__
        if (!c.ms) {
            its = grouped.run(a, q, word, prior, c.it, c.gain, c.damp);

        } else
#endif
            its = bp->run(layer, a, q, word, prior, c.it, c.gain, c.damp, c.ms);
        gate.res.iterations = its ? its : c.it;
        if (its && refine) {
            // Only compare syndrome-valid proposals. No verifier probing at cap one.
            pool.save(cost(word, q, s.n), word, s.k() / 8);
            int other;
#ifdef __AVX512BW__
            other = grouped.run(a, q, word, v, 26, 16, 10);
#else
            other = bp->run(layer, a, q, word, v, 26, 16, 10, 0);
#endif
            gate.res.iterations += other ? other : 26;
            if (other)
                pool.save(cost(word, q, s.n), word, s.k() / 8);
            if (gate.single && pool.cost[pool.top()] > 2 * s.p) {
                // Rebuild the independent basis in channel order when
                // closed words still have large wire discrepancy.
                for (int i = 0; i < s.n; ++i)
                    prior[i] = q[i] * 8;
                basis(a, prior, q, gate, c);
            }
            pool.send(gate);
            return gate.res;
        }
        if (its) {
            if (gate.offer(word) || gate.res.calls >= gate.cap)
                return gate.res;
            pool.save(cost(word, q, s.n), word, s.k() / 8);
            pool.sent[0] = true;
            for (int i = 0; i < s.n; i++)
                prior[i] = q[i] * 8;
        }
#ifdef __AVX512BW__
        if (!c.ms)
            grouped.save(layer, *bp, s.n);
#endif
        basis(a, prior, q, gate, c);
        int allowance = budget(q, s.n, s.p) - 94;
        if (refine)
            allowance = min(allowance, 2 * s.p);
        // At cap one, offer a confident winner at the same point across
        // efforts. Keep ambiguous alternatives for the final comparison.
        int lightest = 127;
        if (gate.cap == 1)
            for (int i = 0; i < s.n; ++i)
                lightest = min(lightest, mag(q[i]));
        int shown = INT_MAX;
        auto early = [&]() {
            if (!pool.count)
                return false;
            int idx = pool.top(), score = pool.cost[idx];
            if (gate.cap == 1) {
                if (score >= allowance && score > 2 * lightest)
                    return false;
                pool.send(gate);
                return true;
            }
            if (gate.res.ok || gate.res.calls >= gate.cap)
                return true;
            if (score >= shown || pool.sent[idx])
                return false;
            shown = score;
            pool.sent[idx] = true;
            return gate.offer(pool.words[idx]);
        };
        assert(c.four < 80);
        if (c.groups && !early()) {
            if (!gate.enter(1))
                return gate.res;
            auto &b = *activate<Batch>(&batch);
            if (c.width <= -10)
                b.prepare(a, q, prior, c.clip, &layer, bp, order);
            else
                b.prepare(a, q, prior, c.clip);
            for (int g = 0; b.n && g < c.groups; g++) {
                if (!gate.enter(1 + 3 * g / c.groups))
                    return gate.res;
                int *quality = b.quality_buf;
                b.beamrun(a, q, prior, g, c.steps, c.scale, (-c.width) % 10, quality);
                S *uns = b.uns_buf;
                b.unsat(s.p, uns);
                for (int l = 0; l < 32; l++) {
                    if (uns[l] == 0) {
                        b.extract(l, q, s.n, v, c.steps, true);
                        hard(v, word, s.n);
                        pool.save(cost(word, q, s.n), word, s.k() / 8);
                    }
                }
                if (early())
                    break;
                for (int pass = 0; pass < c.bases; pass++) {
                    int l = std::min_element(quality, quality + 32) - quality;
                    quality[l] = INT_MAX;
                    b.extract(l, q, s.n, v, (c.steps + 1) / 2, false);
                    {
                        // Remove repeated pin contributions from the accumulated
                        // posterior before selecting reliability pivots.
                        int steps = c.steps - c.steps / 2;
                        const auto &path = b.paths[l];
                        for (int i = 0; i < path.depth; ++i) {
                            int t = path.ids[i], bias = 0;
                            for (int j = 0; j < path.depth; ++j)
                                if (path.ids[j] == t)
                                    bias += ((path.bits >> j) & 1) ? -1024 : 1024;
                            int raw_sum = int(b.acc[t][l]) - steps * bias;
                            v[b.id[t]] = S(std::clamp(raw_sum * 8 / steps, -1023, 1023));
                        }
                    }
                    basis(a, v, q, gate, c);
                    if (early())
                        break;
                }
                if (early())
                    break;
            }
        }
        if (gate.res.ok || gate.res.calls >= gate.cap || !gate.enter(3))
            return gate.res;
        if (!gate.res.ok && (c.options & 12) && gate.res.calls < gate.cap) {
            // On unusually clean channels many incoming phi values round to
            // zero. Restore dynamic range with a separate cooler restart.
            bool high = cool || strong();
            if ((c.options & 8) || high) {
#ifdef __AVX512BW__
                (activate<parallel_checks::Group<W * 4>>(&grouped))->prepare(layer);
#endif
                for (int gain : {16, 11, 23, 28, 32}) {
                    if (!cool && gain > 23 && !(c.options & 64))
                        break;
                    if (cool && gain == 16)
                        continue;
                    if (cool && gate.cap == 1 && early())
                        break;
                    if ((c.options & 8) && gain != 16 && !high)
                        break;
                    int steps = high ? 26 : 10, damp = gain >= 28 ? 14 : 10;
                    int stop;
#ifdef __AVX512BW__
                    stop = grouped.run(a, q, word, v, steps, gain, damp);
#else
                    stop = bp->run(layer, a, q, word, v, steps, gain, damp, 0);
#endif
                    gate.res.iterations += stop ? stop : steps;
                    if (stop)
                        pool.save(cost(word, q, s.n), word, s.k() / 8);
                    else {
                        copy_cfg(retry_cfg, c);
                        if (steps > 10) {
                            retry_cfg.pairs = 152;
                            retry_cfg.triples = 38;
                            retry_cfg.four = 20;
                        }
                        basis(a, v, q, gate, retry_cfg, high && gain == 16);
                    }
                    if (early())
                        break;
                }
                if (high && (c.options & 64) && !gate.res.ok && gate.res.calls < gate.cap) {
                    // Last basis ordered by the original channel. For a rare
                    // failed clean frame, extend coverage using pair projections.
                    copy_cfg(retry_cfg, c);
                    retry_cfg.pairs = 212;
                    retry_cfg.triples = 44;
                    activate<typename Search<W>::Table>(&table);
                    retry_cfg.four = 1450;
                    for (int i = 0; i < s.n; i++)
                        v[i] = q[i];
                    basis(a, v, q, gate, retry_cfg);
                    if ((c.options & 128) && gate.cap > 1)
                        neighbors(a, q);
                }
            }
        }
        if (!gate.res.ok) {
            pool.send(gate);
        }
        return gate.res;
    }
};
} // namespace dense
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
