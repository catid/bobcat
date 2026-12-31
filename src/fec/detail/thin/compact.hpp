// SPDX-License-Identifier: BSD-3-Clause
// columns instead of retaining an n-by-p cache or branch messages.
#pragma once
#include "osd.hpp"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging", "no-tree-sra")
#endif
namespace dense {
template <int W> struct Compact {
    using C = Col<W>;
    static constexpr int L = W == 4 ? 160 : W == 2 ? 320 : 512;
    Search<W, L, false> search;
    B word[512];
    int hist[129];
    Setup work_setup;
    __attribute__((noinline)) Result decode(const Shape &s, const I *q, Gate &gate, int tier,
                                            const I *post = nullptr) {
        gate.res = {};
        if (!q || !gate.out || gate.k != s.k() || gate.cap < 1 || gate.cap > 64 ||
            (!gate.verify && gate.cap > 1))
            return {};
        Code<W> c{s, s.z != 0, nullptr};
        auto &a = search;
        C &active = a.stage[4];
        a.clear_col(active);
        for (int j = 0; j < s.p; j++) {
            active.toggle(j);
            a.clear_col(a.inv[j]);
            a.inv[j].toggle(j);
        }
        memset(word, 0, s.n / 8);
        const I *rank = post ? post : q;
        for (int i = 0; i <= 128; ++i) {
            int z = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z));
#endif
            hist[i] = z;
        }
        for (int i = 0; i < s.n; i++) {
            if (rank[i] < 0)
                flip(word, i);
            hist[mag(rank[i])]++;
        }
        int r = 0, m = 0;
        for (int t = 0; t <= 128 && (r < s.p || m < L); t++) {
            if (!hist[t])
                continue;
            c.columns_buf(a.stage, [&](int i, const C &v) {
                if (mag(rank[i]) != t)
                    return;
                C &h = a.stage[5];
                a.transform_into(h, v);
                int j = a.first_and(active, h);
                if (j >= 0) {
                    a.exchange(s.p, j, h);
                    active.toggle(j);
                    a.pivot[j] = Id(i);
                    ++r;
                } else if (m < L) {
                    a.col[++m].assign(h);
                    a.id[m] = Id(i);
                    a.delta[m] = S(bit(word, i) ? -q[i] : q[i]);
                }
            });
        }
        if (r != s.p)
            return gate.res;
        c.syndrome_buf(a.stage[5], a.stage, word);
        a.transform_into(a.syn, a.stage[5]);
        a.clear_col(a.col[0]);
        a.delta[0] = 0;
        a.offset = 0;
        for (auto &v : a.planes)
            a.clear_col(v);
        for (int j = 0; j < s.p; j++) {
            const int at = a.pivot[j];
            const int delta = bit(word, at) ? -q[at] : q[at];
            if (delta < 0) {
                a.planes[8].toggle(j);
                a.offset += delta;
            }
#ifndef __AVX512BW__
            for (int i = 0, u = mag(delta); u; u >>= 1, i++)
                if (u & 1)
                    a.planes[i].toggle(j);
#endif
        }
#ifdef __AVX512BW__
        for (int i = 0; i < 64 * W; ++i)
            a.magnitude[i] = i < s.p ? B(mag(bit(word, a.pivot[i]) ? -q[a.pivot[i]] : q[a.pivot[i]])) : 0;
#endif
        ++gate.res.bases;
        int z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(z0));
#endif
        work_setup.iters = z0;
        work_setup.gain = z0;
        work_setup.damp = z0;
        work_setup.singles = L;
        work_setup.pins = z0;
        work_setup.avg = z0;
        work_setup.retries = z0;
        if (post) {
            a.screen = 0;
            work_setup.pairs = 96;
            work_setup.triples = 32;
            work_setup.span = z0;
            a.enumerate(m, work_setup, gate.cap);
        } else {
            work_setup.pairs = 24 * (tier + 1);
            work_setup.triples = 26 * tier;
            work_setup.span = 38 * tier / 3;
            a.small(m, work_setup, gate.cap);
        }
        a.emit(word, [&](const B *w, int) { return gate.offer(w); });
        return gate.res;
    }
};
} // namespace dense
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
