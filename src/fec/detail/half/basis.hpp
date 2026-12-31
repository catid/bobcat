// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "common.hpp"
namespace half {
struct alignas(64) Basis {
    using Id = uint16_t;
    static constexpr int M = 1152, K = 1024, R = 360;
    struct Vec {
        W w[16];
    };
    struct Checks {
        W w[18];
    };
    struct Link {
        Id next;
        U a, b;
    };
    struct Match {
        Checks dir[R + 1];
        Id head[32768];
        Link link[1 + 180 * 181 / 2];
        S sums[M / 8][256];
        Id sig[R + 1];
    };
    struct Overflow {
        W x[M][24];
        W row_buffer[40];
    };
    struct Reduced {
        Vec g[M];
        union {
            Match table;
            Overflow high;
        };
    };
    Reduced red;
    S order[N], rank[N], where[N], pivot[M], freebit[K], key[N];
    Id buckets[2048], idx[K], sel[M];
    U hard[N], origin[K / 8];
    S delta[R + 1]; // Q4 input restricted to [-127,127].
    U cost[M];
    Checks residual;
    struct Candidate {
        int value;
        Id a, b, c, d;
    };
    Candidate list[64];
    int rows, cols, k, nw, mw, base, limit, count, span;
    static bool test(const W *x, int i) { return (x[i >> 6] >> (i & 63)) & 1; }
    static void toggle(W *x, int i) { x[i >> 6] ^= W(1) << (i & 63); }
    QC_HALF_FN void add(W *x, const W *y, int len) {
        int j = 0;
#if BOBCAT_FEC_TU_ISA == 3
        for (; j + 8 <= len; j += 8)
            _mm512_storeu_si512(x + j,
                                _mm512_xor_si512(_mm512_loadu_si512(x + j), _mm512_loadu_si512(y + j)));
#elif BOBCAT_FEC_TU_ISA == 2
        for (; j + 4 <= len; j += 4)
            _mm256_storeu_si256((__m256i *)(x + j),
                                _mm256_xor_si256(_mm256_loadu_si256((const __m256i *)(x + j)),
                                                 _mm256_loadu_si256((const __m256i *)(y + j))));
#endif
        for (; j < len; j++)
            x[j] ^= y[j];
    }
    void sort(const Plan &p, const S *rel, const I *q, int weight) {
        k = p.k;
        rows = 18 * p.g.z;
        cols = rows + k;
        nw = (k + 63) / 64;
        mw = (rows + 63) / 64;
        __builtin_memset(buckets, 0, sizeof buckets);
        for (int i = 0; i < 34 * p.g.z; i++) {
            if (i >= k && i < 16 * p.g.z) {
                rank[i] = cols;
                hard[i] = 0;
                continue;
            }
            int v = rel[i] + weight * (i < 32 * p.g.z ? q[i] : 0);
            hard[i] = v < 0;
            key[i] = mag(v) > 2047 ? 2047 : mag(v);
            ++buckets[key[i]];
        }
        int t = 0;
        for (auto &c : buckets) {
            int n = c;
            c = t;
            t += n;
        }
        for (int i = 0; i < 34 * p.g.z; i++)
            if (i < k || i >= 16 * p.g.z) {
                rank[i] = buckets[key[i]]++;
                order[rank[i]] = i;
            }
    }
    // Each row's first 16 words become its solved free-bit coefficients.
    // The extra words are dead before the projection table is constructed.
#if defined(__GNUC__) && !defined(__clang__)
    template <int Extra, int Width>
    __attribute__((noinline, optimize("no-tree-vectorize"))) void triangular(const Plan &p) {
#else
    template <int Extra, int Width> QC_HALF_KERNEL void triangular(const Plan &p) {
#endif
        int z = p.g.z, width = (cols + 63) / 64;
        auto h = activate<Overflow>(&red.high);
        auto owner = key;
        __builtin_memset(owner, -1, sizeof key);
        int nr = 0;
        for (auto &r : p.g.row)
            for (int j = 0; j < z; j++) {
                auto *x = h->row_buffer;
                __builtin_memset(x, 0, sizeof(W) * (16 + Extra));
                int low = cols;
                for (auto e : r) {
                    int c = e.c * z + (j + e.s >= z ? j + e.s - z : j + e.s), t = rank[c];
                    if (t < cols) {
                        toggle(x, t);
                        if (t < low)
                            low = t;
                    }
                }
                for (int a = low / 64; a < width;) {
                    if (!x[a]) {
                        ++a;
                        continue;
                    }
                    int i = 64 * a + first_set64(x[a]), id = owner[i];
                    if (id < 0) {
                        pivot[nr] = order[i];
                        owner[i] = nr;
                        __builtin_memcpy(red.g[nr].w, x, 128);
                        __builtin_memcpy(h->x[nr], x + 16, Extra * 8);
                        ++nr;
                        break;
                    }
                    add(x, red.g[id].w, 16);
                    add(x + 16, h->x[id], Extra);
                }
            }
        if (nr != rows)
            __builtin_trap();
        int nf = 0;
        for (int i = 0; i < cols; i++) {
            if (owner[i] < 0) {
                freebit[nf] = order[i];
                owner[i] = ~nf++;
            }
            where[order[i]] = owner[i];
        }
        for (int i = cols - 1; i >= 0; i--) {
            int r = owner[i];
            if (r < 0)
                continue;
            auto *tmp = h->row_buffer;
            __builtin_memset(tmp, 0, sizeof(Vec));
            toggle(i < 1024 ? red.g[r].w : h->x[r], i < 1024 ? i : i - 1024);
            for (int j = i / 64; j < width; j++) {
                W v = j < 16 ? red.g[r].w[j] : h->x[r][j - 16];
                for (; v; v &= v - 1) {
                    int slot = owner[64 * j + first_set64(v)];
                    if (slot < 0)
                        toggle(tmp, ~slot);
                    else
                        add(tmp, red.g[slot].w, Width);
                }
            }
            __builtin_memcpy(red.g[r].w, tmp, sizeof(Vec));
        }
        activate<Match>(&red.table);
    }
    void build(const Plan &p) {
        if (cols <= 1536 && nw <= 8)
            triangular<8, 8>(p);
        else if (cols <= 1536)
            triangular<8, 16>(p);
        else if (nw <= 8)
            triangular<24, 8>(p);
        else
            triangular<24, 16>(p);
    }
    struct Panel {
        int id[4], n;
        Vec change[16];
        int code(const W *x) const {
            int t = 0;
            for (int j = 0; j < n; j++)
                t |= int(test(x, id[j])) << j;
            return t;
        }
    };
    Panel exchange_panel;
    Vec exchange_vec;
    void apply(Panel &t) {
        if (!t.n)
            return;
        for (int j = 0; j < rows; j++) {
            auto x = red.g[j].w;
            int mask = t.code(x);
            if (mask)
                add(x, t.change[mask].w, nw);
        }
        t.n = 0;
    }
    // Visit most reliable first. Exchange a dependent column with its
    // least reliable available contributor. Four operations share a traversal.
    QC_HALF_KERNEL int exchange(int budget) {
        Panel &panel = exchange_panel;
        panel.n = 0;
        __builtin_memset(&panel.change[0], 0, sizeof(Vec));
        int swaps = 0;
        for (int a = cols - 1; a >= 0 && swaps < budget; --a) {
            int in = order[a], r = where[in];
            if (r < 0)
                continue;
            Vec &x = exchange_vec;
            __builtin_memcpy(&x, &red.g[r], sizeof(Vec));
            int mask = panel.code(x.w);
            if (mask)
                add(x.w, panel.change[mask].w, nw);
            int best = a, out = -1;
            for (int u = 0; u < nw; u++)
                for (W b = x.w[u]; b; b &= b - 1) {
                    int j = u * 64 + first_set64(b), v = rank[freebit[j]];
                    if (v < best) {
                        best = v;
                        out = j;
                    }
                }
            if (out < 0)
                continue;
            int f = freebit[out];
            where[f] = r;
            pivot[r] = f;
            where[in] = ~out;
            freebit[out] = in;
            int n = 1 << panel.n;
            panel.id[panel.n++] = out;
            for (int j = 0; j < n; j++) {
                panel.change[n + j] = panel.change[j];
                int b = test(panel.change[j].w, out);
                add(panel.change[b ? j : n + j].w, x.w, nw);
                toggle(panel.change[b ? j : n + j].w, out);
            }
            // The incoming row (which would become the unit vector) must
            // instead hold its previous expression for the outgoing bit.
            // Restore it after the panel by giving it the previous unit vector.
            red.g[r] = {};
            toggle(red.g[r].w, out);
            // Earlier exchanges use different output slots. A unit at out
            // selects no earlier correction and is updated by this exchange.
            if (panel.n == 4)
                apply(panel);
            ++swaps;
        }
        apply(panel);
        return swaps;
    }
    static int weight(int v, bool b) { return b ? -v : v; }
    void project(const Plan &p, const I *q, bool tables) {
        int wire = 32 * p.g.z;
        auto &t = red.table;
        int u = 0, v = 0;
        for (int j = 0; j < cols; j++) {
            int c = order[j], r = where[c];
            if (r < 0)
                idx[u++] = ~r;
            else
                sel[v++] = r;
        }
        // Prefer observed channel symbols. A sparse pivot equation
        // contributes little discrimination to a short projection.
        int top = rows;
        for (int pass = 0; pass < 3 && top > rows - 16; pass++) {
            for (int j = top - 1; j >= 0 && top > rows - 16; j--) {
                int r = sel[j], i = pivot[r];
                if (i >= wire || !q[i] || (!pass && mag(q[i]) < 24))
                    continue;
                if (pass < 2 && __builtin_popcountll(red.g[r].w[0]) < 12)
                    continue;
                --top;
                sel[j] = sel[top];
                sel[top] = r;
            }
        }
        Vec input{};
        base = 0;
        __builtin_memset(origin, 0, ((k + 7) / 8));
        for (int j = 0; j < k; j++) {
            int i = freebit[j], y = i < wire ? q[i] : 0;
            if (hard[i]) {
                toggle(input.w, j);
                if (i < k)
                    set(origin, i, 1);
            }
            if (hard[i] != (y < 0))
                base += mag(y);
        }
        delta[0] = 0;
        for (int j = 1; j <= span; j++) {
            int i = freebit[idx[j - 1]];
            delta[j] = i < wire ? weight(q[i], hard[i]) : 0;
        }
        residual = {};
        target = 0;
        __builtin_memset(cost, 0, sizeof cost);
        for (int j = 0; j < rows; j++) {
            int r = sel[j], i = pivot[r], y = i < wire ? q[i] : 0;
            W parity = 0;
            for (int l = 0; l < nw; l++)
                parity ^= red.g[r].w[l] & input.w[l];
            bool b = __builtin_parityll(parity);
            if (b && i < k)
                set(origin, i, 1);
            if (b != (y < 0))
                toggle(residual.w, j);
            cost[j] = mag(y);
            if (j >= rows - 16 && b != bool(hard[i]))
                target |= 1u << (j - rows + 16);
        }
        // Gather directions in blocks of 64 pivot rows. Only columns
        // requested by the ranked search need to survive the transpose.
        t.dir[0] = {};
        W used = 0;
        for (int i = 1; i <= span; i++)
            used |= W(1) << (idx[i - 1] / 64);
        for (int a = 0; a < rows; a += 64) {
            int end = rows - a < 64 ? rows - a : 64;
            for (W v = used; v; v &= v - 1) {
                int j = first_set64(v);
                W temp[64] = {};
                for (int i = 0; i < end; i++)
                    temp[i] = red.g[sel[a + i]].w[j];
                for (int d = 1; d < 64; d *= 2) {
                    W m = ~W(0) / ((W(1) << d) + 1);
                    for (int i = 0; i < 64; i += d * 2)
                        for (int h = i; h < i + d; h++) {
                            W x = ((temp[h] >> d) ^ temp[h + d]) & m;
                            temp[h] ^= x << d;
                            temp[h + d] ^= x;
                        }
                }
                for (int i = 1; i <= span; i++)
                    if (idx[i - 1] / 64 == j)
                        t.dir[i].w[a / 64] = temp[idx[i - 1] % 64];
            }
        }
        if (tables) {
            for (int b = 0; b < mw * 8; b++) {
                S *table = t.sums[b];
                table[0] = 0;
                for (int j = 0; j < 8; j++) {
                    int c = weight(cost[8 * b + j], test(residual.w, 8 * b + j));
                    for (int a = 0; a < 1 << j; a++)
                        table[(1 << j) + a] = table[a] + c;
                }
            }
        }
    }
    QC_HALF_FN W word(const Candidate &c, int j) const {
        auto d = red.table.dir;
        W v = d[c.a].w[j] ^ d[c.b].w[j] ^ d[c.c].w[j] ^ d[c.d].w[j];
        return v;
    }
    int pivotCost(const Candidate &c, bool tables) const {
        int sum = 0;
        if (tables) {
            for (int j = 0; j < mw; j++) {
                W b = word(c, j);
                for (int l = 0; l < 8; l++, b >>= 8)
                    sum += red.table.sums[j * 8 + l][b & 255];
            }
        } else {
#if BOBCAT_FEC_TU_ISA == 3
            __m512i s{};
            for (int j = 0; j < mw; j++) {
                auto v = _mm512_maskz_mov_epi8(word(c, j) ^ residual.w[j], _mm512_loadu_si512(cost + j * 64));
                s = _mm512_add_epi64(s, _mm512_sad_epu8(v, _mm512_setzero_si512()));
            }
            sum = _mm512_reduce_add_epi64(s);
#else
            for (int j = 0; j < mw; j++)
                for (W x = word(c, j) ^ residual.w[j]; x; x &= x - 1)
                    sum += cost[j * 64 + first_set64(x)];
#endif
        }
        return sum;
    }
    void payload(const Candidate &c, U *out) const {
        __builtin_memcpy(out, origin, ((k + 7) / 8));
        for (int j = 0; j < mw; j++)
            for (W b = word(c, j); b; b &= b - 1) {
                int i = pivot[sel[64 * j + first_set64(b)]];
                if (i < k)
                    out[i / 8] ^= 1 << (i % 8);
            }
        Id f[] = {c.a, c.b, c.c, c.d};
        for (auto j : f)
            if (j) {
                int i = freebit[idx[j - 1]];
                if (i < k)
                    out[i / 8] ^= 1 << (i % 8);
            }
    }
    int fixed;
    Id target;
    QC_HALF_FN void consider(bool tables, Stats &stats, int a, int b = 0, int c = 0, int d = 0) {
        int lower = base + delta[a] + delta[b] + delta[c] + delta[d];
        if (count == limit && lower >= list[count - 1].value)
            return;
        Candidate x{lower, Id(a), Id(b), Id(c), Id(d)};
        ++stats.scored;
        x.value += pivotCost(x, tables) + fixed;
        if (count == limit && x.value >= list[count - 1].value)
            return;
        int i = count < limit ? count++ : limit - 1;
        while (i && x.value < list[i - 1].value) {
            list[i] = list[i - 1];
            --i;
        }
        list[i] = x;
    }
    Id signature(const W *w) const {
        int a = rows - 16;
        return Id((w[a / 64] >> (a % 64)) ^ (a % 64 > 48 ? w[a / 64 + 1] << (64 - a % 64) : 0));
    }
    QC_HALF_KERNEL void match(const Options &o, Stats &stats) {
        auto &t = red.table;
        __builtin_memset(t.head, 0, sizeof t.head);
        for (int i = 0; i <= span; i++)
            t.sig[i] = signature(t.dir[i].w);
        int links = 0, hits = 0, probes = 0;
        for (int i = 2; i < span; i++) {
            int a = i - 1;
            if (a <= o.left)
                for (int b = 0; b < a; b++) {
                    auto &h = t.head[(t.sig[a] ^ t.sig[b]) & 32767];
                    t.link[++links] = {h, U(a), U(b)};
                    h = links;
                }
            for (int j = i + 1; j <= span; j++) {
                Id sig = target ^ t.sig[i] ^ t.sig[j];
                for (int l = t.head[sig & 32767]; l; l = t.link[l].next) {
                    if (probes++ >= o.hits * 4)
                        goto done;
                    auto &x = t.link[l];
                    if ((t.sig[x.a] ^ t.sig[x.b]) != sig)
                        continue;
                    if (!x.b && j <= o.triples)
                        continue;
                    stats.quads += x.b != 0;
                    consider(o.tables, stats, i, j, x.a, x.b);
                    if (++hits >= o.hits)
                        goto done;
                }
            }
        }
    done:
        stats.probes += probes;
        stats.hits += hits;
    }
    void search(const Options &o, Stats &stats) {
        count = 0;
        fixed = 0;
        if (o.tables)
            fixed = pivotCost({0, 0, 0, 0, 0}, false);
        consider(o.tables, stats, 0);
        for (int a = 1; a <= span; a++) {
            consider(o.tables, stats, a);
            if (a <= o.pairs)
                for (int b = 1; b < a; b++) {
                    consider(o.tables, stats, a, b);
                    if (a <= o.triples)
                        for (int c = 1; c < b; c++)
                            consider(o.tables, stats, a, b, c);
                }
        }
        if (o.hits > 0)
            match(o, stats);
    }
    QC_HALF_KERNEL void run(const Plan &p, Work &w, Gate &g, Ledger &book, Samples &sn, const Options &o,
                            Stats &stats) {
        span = o.span < p.k ? o.span : p.k;
        int best = 1 << 30;
        U winner[128];
        for (int t = 0; t < sn.count; t++) {
            sort(p, sn.post[t], w.q, t ? 1 : 2);
            if (!t || o.exchanges < 0)
                build(p);
            else
                stats.swaps += exchange(o.exchanges);
            project(p, w.q, o.tables);
            limit = g.cb ? 64 : 1;
            search(o, stats);
            if (!g.cb) {
                if (count && list[0].value < best) {
                    best = list[0].value;
                    payload(list[0], winner);
                }
                continue;
            }
            int allowance = (g.cap - g.calls + sn.count - t - 1) / (sn.count - t);
            int stop = g.calls + allowance;
            for (int i = 0; i < count && g.calls < stop; i++) {
                U out[128];
                payload(list[i], out);
                if (book.send(g, k, out))
                    return;
            }
        }
        if (!g.cb && best < (1 << 30))
            book.send(g, k, winner);
    }
};
} // namespace half
