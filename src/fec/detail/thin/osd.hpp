// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "code.hpp"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-tree-sra")
#endif
namespace dense {
using Verify = bool (*)(const B *, int, void *);
struct Result {
    int calls = 0, iterations = 0, bases = 0;
    bool ok = false;
};
struct Gate {
    int cap, k;
    B *out;
    Verify verify;
    void *ctx;
    Result res{};
    bobcat_effort_t *progress = nullptr;
    int limit = 3;
    bool single = false;
    bool enter(int e) const {
        if (e > limit)
            return false;
        if (progress)
            *progress = static_cast<bobcat_effort_t>(e);
        return true;
    }
    bool offer(const B *w) {
        if (res.calls >= cap)
            return false;
        ++res.calls;
        if (verify && !verify(w, k, ctx))
            return false;
        memcpy(out, w, k / 8);
        res.ok = true;
        return true;
    }
};
struct Setup {
    int iters, gain, damp, singles, pairs, triples;
    int pins = 0, avg = 0, retries = 0, span = 0;
};
struct Entry {
    int score;
    Id a, b, c, d, e = 0;
};
struct Best {
    Entry heap[64];
    int size, limit, worst;
    void reset(int l) {
        limit = l;
        size = 0;
        worst = INT_MAX;
    }
    void add(Entry e) {
        if (e.score >= worst)
            return;
        if (size < limit) {
            int i = size++;
            while (i && heap[(i - 1) / 2].score < e.score) {
                heap[i] = heap[(i - 1) / 2];
                i = (i - 1) / 2;
            }
            heap[i] = e;
        } else {
            int i = 0;
            while (2 * i + 1 < size) {
                int j = 2 * i + 1;
                if (j + 1 < size && heap[j].score < heap[j + 1].score)
                    ++j;
                if (heap[j].score <= e.score)
                    break;
                heap[i] = heap[j];
                i = j;
            }
            heap[i] = e;
        }
        if (size == limit)
            worst = heap[0].score;
    }
};
struct Stats {
    int outside = 0, unreachable = 0, scored = 0;
};
template <int W, int L = 512, bool Sub = (W == 1)> struct Search {
    using C = Col<W>;
    C inv[W * 64], col[L + 1], planes[9];
    Id pivot[W * 64], id[L + 1];
    S delta[L + 1];
    Best best;
    C syn;
    int offset, screen;
#ifdef __AVX512BW__
    alignas(64) B magnitude[64 * W];
#endif
    S subsets[Sub ? 8 : 1][Sub ? 256 : 1];
    C stage[6];
    int size;
    static inline void clear_col(C &dst) {
        for (int a = 0; a < W; ++a) {
            U z = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z));
#endif
            dst.u[a] = z;
        }
    }
    static inline void xor_col(C &dst, const C &x, const C &y) {
        for (int a = 0; a < W; ++a) {
            U v = x.u[a] ^ y.u[a];
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(v));
#endif
            dst.u[a] = v;
        }
    }
    static inline int first_and(const C &x, const C &y) {
        for (int a = 0; a < W; ++a) {
            U v = x.u[a] & y.u[a];
            if (v)
                return 64 * a + first_set64(v);
        }
        return -1;
    }
    // Map a check-space vector to its pivot representation. At each
    // insertion the new pivot row is the first unused non-zero coordinate.
    __attribute__((always_inline)) inline void transform_into(C &v, const C &h) const {
        clear_col(v);
        h.each([&](int i) { v ^= inv[i]; });
    }
    C transform(const C &h) const {
        C v{};
        h.each([&](int i) { v ^= inv[i]; });
        return v;
    }
    __attribute__((noinline)) void exchange(int p, int j, const C &x_in) {
#ifdef __AVX512BW__
        // Each equation occupies W adjacent lanes. Broadcast its pivot
        // word within those lanes and eliminate all selected rows at once.
        constexpr int rows = 8 / W;
        __m512i patch;
        if constexpr (W == 4) {
            __m128i lo = _mm_set_epi64x(long(x_in.u[1]), long(x_in.u[0]));
            __m128i hi = _mm_set_epi64x(long(x_in.u[3]), long(x_in.u[2]));
            __m512i z = _mm512_inserti32x4(_mm512_castsi128_si512(lo), hi, 1);
            patch = _mm512_shuffle_i64x2(z, z, 0x44);
        } else if constexpr (W == 2) {
            __m128i lo = _mm_set_epi64x(long(x_in.u[1]), long(x_in.u[0]));
            __m512i z = _mm512_castsi128_si512(lo);
            patch = _mm512_shuffle_i32x4(z, z, 0x00);
        } else
            patch = _mm512_set1_epi64(long(x_in.u[0]));
        auto base = _mm512_setr_epi64(0 & -W, 1 & -W, 2 & -W, 3 & -W, 4 & -W, 5 & -W, 6 & -W, 7 & -W);
        auto lanes = _mm512_add_epi64(base, _mm512_set1_epi64(j / 64));
        auto bit = _mm512_set1_epi64(one(j));
        constexpr unsigned first = 0xffu / ((1u << W) - 1);
        patch = _mm512_mask_xor_epi64(patch, __mmask8(first << (j >> 6)), patch, bit);
        assert(p % rows == 0);
        for (int t = 0; t < p; t += rows) {
            auto current = _mm512_loadu_si512(inv + t);
            auto pivot_word = _mm512_permutexvar_epi64(lanes, current);
            auto use = _mm512_test_epi64_mask(pivot_word, bit);
            _mm512_storeu_si512(inv + t, _mm512_mask_xor_epi64(current, use, current, patch));
        }
#else
        U xu[W];
        for (int a = 0; a < W; ++a)
            xu[a] = x_in.u[a];
        xu[j >> 6] ^= one(j);
        for (int t = 0; t < p; ++t) {
            U m = -U(inv[t].test(j));
            for (int a = 0; a < W; ++a)
                inv[t].u[a] ^= m & xu[a];
        }
#endif
    }
    // Four Russians reduction using the same 4-bit subset recurrence as
    // Ocelot sync M4RI. Rows are indexed by the four original coordinates.
    void reduce(C *v, int count, int p) {
        C lut4[16]{};
        for (int r = 0; r < p; r += 4) {
            for (unsigned a = 1; a < 16; ++a)
                lut4[a] = lut4[a & (a - 1)] ^ inv[r + first_set64(a)];
            for (int j = 1; j <= count; ++j)
                col[j] ^= lut4[(v[j].u[r / 64] >> (r & 63)) & 15];
        }
    }
    int build(const Code<W> &code, const S *x, const I *q, const B *word, const Setup &set, Id *order,
              C *raw) {
        int p = code.s.p, n = code.s.n;
        // Stable integer magnitude buckets. Avoid sorting clipped strong bits.
        Id buckets[1025]{};
        for (int i = 0; i < n; ++i)
            ++buckets[min(1023, mag(x[i])) + 1];
        for (int i = 1; i < 1024; ++i)
            buckets[i] += buckets[i - 1];
        for (int i = 0; i < n; ++i)
            order[buckets[min(1023, mag(x[i]))]++] = Id(i);
        C active{};
        for (int i = 0; i < p; ++i) {
            inv[i] = {};
            inv[i].toggle(i);
            active.toggle(i);
        }
        int r = 0, m = 0, limit = min(L, min(n - p, set.singles));
        for (int t = 0; t < n && (r < p || m < limit); ++t) {
            int i = order[t];
            C h = code.column(i);
            if (r < p) {
                C v = transform(h);
                int j = (v & active).first();
                if (j >= 0) {
                    exchange(p, j, v);
                    active.toggle(j);
                    pivot[j] = Id(i);
                    selected[r++] = Id(j);
                    continue;
                }
            }
            if (m < limit) {
                id[++m] = Id(i);
                delta[m] = S(bit(word, i) ? -q[i] : q[i]);
                if (code.qc)
                    col[m] = transform(h);
                else {
                    raw[m] = h;
                    col[m] = {};
                }
            }
        }
        if (r != p)
            return -1;
        if (!code.qc)
            reduce(raw, m, p);
        syn = transform(code.syndrome(word));
        col[0] = {};
        delta[0] = 0;
        if constexpr (Sub) {
            size = p;
            for (int b = 0; b < p / 8; b++) {
                auto *t = subsets[b];
                t[0] = 0;
                for (int j = 0; j < 8; j++) {
                    int i = pivot[8 * b + j], d = bit(word, i) ? -q[i] : q[i];
                    for (int z = 0; z < (1 << j); z++)
                        t[z + (1 << j)] = S(t[z] + d);
                }
            }
            return m;
        }
#ifdef __AVX512BW__
        for (int j = 0; j < 64 * W; ++j)
            magnitude[j] = 0;
#endif
        for (auto &v : planes)
            v = {};
        offset = 0;
        for (int j = 0; j < p; ++j) {
            int i = pivot[j], cost = bit(word, i) ? -q[i] : q[i];
            if (cost < 0) {
                planes[8].toggle(j);
                offset += cost;
                cost = -cost;
            }
#ifdef __AVX512BW__
            magnitude[j] = B(cost);
#else
            for (int t = 0; cost; ++t, cost >>= 1)
                if (cost & 1)
                    planes[t].toggle(j);
#endif
        }
        return m;
    }
    __attribute__((always_inline)) inline void score(const C &mask, int d, int i, int j, int k, int l = 0,
                                                     int h = 0) {
        if ((k || j) && screen && mask.count() > screen)
            return;
        int v = d;
        if constexpr (Sub) {
            U x = mask.u[0];
            v += subsets[0][x & 255];
            if (size >= 16)
                v += subsets[1][(x >> 8) & 255];
            if (size >= 32)
                v += subsets[2][(x >> 16) & 255] + subsets[3][(x >> 24) & 255];
            if (size == 64)
                for (int j = 4; j < 8; j++)
                    v += subsets[j][(x >> (8 * j)) & 255];
        } else {
            v += offset;
#ifdef __AVX512BW__
            auto total = _mm512_setzero_si512();
            for (int b = 0; b < W; b++) {
                U mb = mask.u[b] ^ planes[8].u[b];
                auto cost = _mm512_maskz_loadu_epi8(mb, magnitude + 64 * b);
                total = _mm512_add_epi32(total, _mm512_sad_epu8(cost, _mm512_setzero_si512()));
            }
            v += _mm512_reduce_add_epi32(total);
#else
            for (int b = 0; b < 8; ++b) {
                int cnt = 0;
                for (int a = 0; a < W; ++a)
                    cnt += __builtin_popcountll((mask.u[a] ^ planes[8].u[a]) & planes[b].u[a]);
                v += cnt << b;
            }
#endif
        }
        if (v < best.worst)
            best.add({v, Id(i), Id(j), Id(k), Id(l), Id(h)});
    }
    // Select the last (most reliable) accepted pivots for projection.
    // Store indices, not expanded parity words, in the collision chains.
    struct Table {
        B third[16384];
        Id head[32768], next[32768], pair[32768], keys[L + 1];
    };
    Id selected[W * 64];
#include "extend.inc"
#include "narrow.inc"
    void match(int m, int p, int span, Table &t) {
        int bits = min(p, span >= 400 ? 15 : 13);
        memset(t.head, 0, (2 << bits));
        auto key = [&](const C &v) {
            int k = 0;
            for (int j = 0; j < bits; ++j)
                k = 2 * k + int(v.test(selected[p - 1 - j]));
            return k;
        };
        for (int j = 0; j <= m; ++j)
            t.keys[j] = Id(key(col[j]));
        int target = key(syn);
        int used = 0, limit = span >= 400 ? 51000 : 16000;
        for (int i = 2; i <= m && 2 * i < span; ++i) {
            int u = i - 1;
            if (u < min(251, span / 2)) {
                for (int v = 1; v < u; ++v) {
                    auto &h = t.head[t.keys[u] ^ t.keys[v]];
                    t.next[++used] = h;
                    t.pair[used] = Id(256 * u + v);
                    h = Id(used);
                }
            }
            xor_col(stage[0], syn, col[i]);
            int q = target ^ t.keys[i];
            for (int j = i + 1; j <= min(m, span - i); ++j) {
                for (int h = t.head[q ^ t.keys[j]]; h; h = t.next[h]) {
                    int x = t.pair[h] >> 8, y = t.pair[h] & 255;
                    xor_col(stage[1], stage[0], col[j]);
                    xor_col(stage[2], stage[1], col[x]);
                    xor_col(stage[3], stage[2], col[y]);
                    score(stage[3], delta[i] + delta[j] + delta[x] + delta[y], j, i, x, y);
                    if (!--limit)
                        return;
                }
            }
        }
    }
    void threes(int m, int p, int span, Table &t, int covered) {
        int bits = min(p, span >= 400 ? 9 : 7);
        memset(t.head, 0, (2 << bits));
        auto key = [&](const C &v) {
            int k = 0;
            for (int j = 0; j < bits; ++j)
                k = 2 * k + int(v.test(selected[p - 1 - j]));
            return k;
        };
        for (int j = 1; j <= m; ++j)
            t.keys[j] = Id(key(col[j]));
        int target = key(syn), limit = span >= 400 ? 24000 : 9000;
        for (int i = 2; i <= m && 2 * i < span; ++i) {
            int u = i - 1;
            if (u <= 100) {
                auto &h = t.head[t.keys[u]];
                t.next[u] = h;
                h = Id(u);
            }
            xor_col(stage[0], syn, col[i]);
            int q = target ^ t.keys[i];
            for (int j = max(i, covered) + 1; j <= min(m, span - i); ++j) {
                for (int h = t.head[q ^ t.keys[j]]; h; h = t.next[h]) {
                    xor_col(stage[1], stage[0], col[j]);
                    xor_col(stage[2], stage[1], col[h]);
                    score(stage[2], delta[i] + delta[j] + delta[h], j, i, h);
                    if (!--limit)
                        return;
                }
            }
        }
    }
    // Channel order has non-negative monotone flip costs. Reject a whole
    // suffix once its non-pivot contribution reaches the retained bound.
#ifdef __AVX512BW__
    // For p<=32 on the channel-only path. At most four signed byte tables.
    // Compute all costs in an eight-entry tile before changing the list.
    template <int Bytes> inline __attribute__((always_inline)) int value(U x) const {
        int v = subsets[0][x & 255];
        if constexpr (Bytes > 1)
            v += subsets[1][(x >> 8) & 255];
        if constexpr (Bytes > 2)
            v += subsets[2][(x >> 16) & 255] + subsets[3][(x >> 24) & 255];
        return v;
    }
    template <int Bytes>
    inline __attribute__((always_inline)) void tail(U x, int d, int lo, int hi, int b, int c, int e) {
        int t = lo;
        for (; t + 7 <= hi; t += 8) {
            if (d + delta[t] >= best.worst)
                return;
            int costs[8];
#pragma GCC unroll 8
            for (int j = 0; j < 8; j++)
                costs[j] = d + delta[t + j] + value<Bytes>(x ^ col[t + j].u[0]);
            unsigned use = _mm256_cmplt_epi32_mask(_mm256_loadu_si256((const __m256i *)costs),
                                                   _mm256_set1_epi32(best.worst));
            // The bound can only decrease. Recheck before each heap insertion.
            while (use) {
                int j = first_set32(use);
                use &= use - 1;
                if (costs[j] < best.worst)
                    best.add({costs[j], Id(t + j), Id(b), Id(c), Id(e)});
            }
        }
        for (; t <= hi && d + delta[t] < best.worst; t++) {
            int v = d + delta[t] + value<Bytes>(x ^ col[t].u[0]);
            if (v < best.worst)
                best.add({v, Id(t), Id(b), Id(c), Id(e)});
        }
    }
    template <int Bytes> void channel_search(int m, const Setup &set, int cap) {
        best.reset(cap);
        const U s = syn.u[0];
        best.add({value<Bytes>(s), 0, 0, 0, 0});
        tail<Bytes>(s, 0, 1, m, 0, 0, 0);
        for (int i = 1; i < min(m, set.pairs); i++)
            tail<Bytes>(s ^ col[i].u[0], delta[i], i + 1, min(set.pairs, m), i, 0, 0);
        for (int i = 1; i <= min(m, set.triples); i++) {
            U x = s ^ col[i].u[0];
            for (int j = i + 1; j <= m && i + 2 * j < set.triples; j++) {
                int d = delta[i] + delta[j];
                if (d + delta[j] >= best.worst)
                    break;
                tail<Bytes>(x ^ col[j].u[0], d, j + 1, min(m, set.triples - i - j), j, i, 0);
            }
        }
        for (int i = 1; i <= min(m, set.span); i++) {
            U x = s ^ col[i].u[0];
            for (int j = i + 1; j <= m && i + 3 * j < set.span; j++) {
                int d = delta[i] + delta[j];
                if (d + 2 * delta[j] >= best.worst)
                    break;
                U y = x ^ col[j].u[0];
                for (int k = j + 1; k <= m && i + j + 2 * k < set.span; k++) {
                    int v = d + delta[k];
                    if (v + delta[k] >= best.worst)
                        break;
                    tail<Bytes>(y ^ col[k].u[0], v, k + 1, min(m, set.span - i - j - k), k, j, i);
                }
            }
        }
    }
    void tiled(int m, const Setup &set, int cap) {
        screen = 0;
        if (size == 8)
            channel_search<1>(m, set, cap);
        else if (size == 16)
            channel_search<2>(m, set, cap);
        else
            channel_search<4>(m, set, cap);
    }

#endif
    void small(int m, const Setup &set, int cap) {
#ifdef __AVX512BW__
        if constexpr (Sub)
            if (size <= 32)
                return tiled(m, set, cap);
#endif
        screen = 0;
        best.reset(cap);
        score(syn, 0, 0, 0, 0);
        for (int i = 1; i <= m && delta[i] < best.worst; ++i) {
            xor_col(stage[0], syn, col[i]);
            score(stage[0], delta[i], i, 0, 0);
        }
        for (int i = 1; i < min(set.pairs, m); ++i) {
            xor_col(stage[0], syn, col[i]);
            for (int j = i + 1; j <= min(set.pairs, m); ++j) {
                int d = delta[i] + delta[j];
                if (d >= best.worst)
                    break;
                xor_col(stage[1], stage[0], col[j]);
                score(stage[1], d, j, i, 0);
            }
        }
        // Total reliability rank caps, instead of a cube around a tiny prefix.
        for (int i = 1; i <= min(m, set.triples); ++i) {
            xor_col(stage[0], syn, col[i]);
            for (int j = i + 1; j <= m && i + 2 * j < set.triples; ++j) {
                int d = delta[i] + delta[j];
                if (d + delta[j] >= best.worst)
                    break;
                xor_col(stage[1], stage[0], col[j]);
                for (int k = j + 1; k <= min(m, set.triples - i - j); ++k) {
                    int v = d + delta[k];
                    if (v >= best.worst)
                        break;
                    xor_col(stage[2], stage[1], col[k]);
                    score(stage[2], v, k, j, i);
                }
            }
        }
        for (int i = 1; i <= min(m, set.span); ++i) {
            xor_col(stage[0], syn, col[i]);
            for (int j = i + 1; j <= m && i + 3 * j < set.span; ++j) {
                int d = delta[i] + delta[j];
                if (d + 2 * delta[j] >= best.worst)
                    break;
                xor_col(stage[1], stage[0], col[j]);
                for (int k = j + 1; k <= m && i + j + 2 * k < set.span; ++k) {
                    int v = d + delta[k];
                    if (v + delta[k] >= best.worst)
                        break;
                    xor_col(stage[2], stage[1], col[k]);
                    for (int h = k + 1; h <= min(m, set.span - i - j - k); ++h) {
                        if (v + delta[h] >= best.worst)
                            break;
                        xor_col(stage[3], stage[2], col[h]);
                        score(stage[3], v + delta[h], h, k, j, i);
                    }
                }
            }
        }
    }
    void enumerate(int m, const Setup &set, int cap) {
        best.reset(cap);
        score(syn, 0, 0, 0, 0);
        for (int i = 1; i <= m; ++i) {
            xor_col(stage[0], syn, col[i]);
            score(stage[0], delta[i], i, 0, 0);
            if (i > set.pairs)
                continue;
            for (int j = 1; j < i; ++j) {
                xor_col(stage[1], stage[0], col[j]);
                int d = delta[i] + delta[j];
                score(stage[1], d, i, j, 0);
                if (i <= set.triples)
                    for (int k = 1; k < j; ++k) {
                        xor_col(stage[2], stage[1], col[k]);
                        score(stage[2], d + delta[k], i, j, k);
                    }
            }
        }
    }
    template <class F> bool emit(B *word, F offer) {
        auto before = [](const Entry &a, const Entry &b) {
            if (a.score != b.score)
                return a.score < b.score;
            if (a.a != b.a)
                return a.a < b.a;
            return a.b != b.b ? a.b < b.b : a.c != b.c ? a.c < b.c : a.d != b.d ? a.d < b.d : a.e < b.e;
        };
        // At most 64 entries. Sort indices to avoid copying whole records.
        Id order[64];
        for (int i = 0; i < best.size; i++) {
            int j = i;
            while (j > 0 && before(best.heap[i], best.heap[order[j - 1]])) {
                order[j] = order[j - 1];
                j--;
            }
            order[j] = Id(i);
        }
        for (int i = 0; i < best.size; ++i) {
            const Entry &e = best.heap[order[i]];
            auto apply = [&] {
                C &v = stage[4];
                v.assign(syn);
                for (auto a : {e.a, e.b, e.c, e.d, e.e})
                    if (a) {
                        flip(word, id[a]);
                        v ^= col[a];
                    }
                v.each([&](int j) { flip(word, pivot[j]); });
            };
            apply();
            if (offer(word, e.score))
                return true;
            apply();
        }
        return false;
    }
    void diagnostic(const B *truth, const B *word, int n, int p, int m, const Setup &set, Stats &st) const {
        B diff[512]{};
        for (int i = 0; i < n / 8; ++i)
            diff[i] = truth[i] ^ word[i];
        for (int j = 0; j < p; ++j)
            if (bit(diff, pivot[j]))
                flip(diff, pivot[j]);
        int r = 0;
        for (int i = 0; i < n / 8; ++i)
            r += std::popcount(diff[i]);
        int in = 0, lim = r == 1 ? m : r == 2 ? set.pairs : r == 3 ? set.triples : 0;
        for (int j = 1; j <= min(m, lim); ++j)
            in += bit(diff, id[j]);
        st.outside = r;
        st.unreachable = in != r;
    }
};

struct Pool {
    int count, cap, limit, worst;
    B words[64][512];
    bool sent[64];
    int cost[64];
    void init(int maxcap) {
        count = 0;
        limit = INT_MAX;
        cap = maxcap;
        worst = 0;
    }
    int top() const {
        int j = 0;
        for (int i = 1; i < count; ++i)
            if (cost[i] < cost[j])
                j = i;
        return j;
    }
    void save(int v, const B *w, int bytes) {
        if (v >= limit)
            return;
        for (int i = 0; i < count; ++i)
            if (cost[i] == v && !std::memcmp(w, words[i], bytes))
                return;
        int j = count == cap ? worst : count++;
        memcpy(words[j], w, bytes);
        sent[j] = false;
        cost[j] = v;
        if (count == cap) {
            worst = 0;
            for (int i = 1; i < count; ++i)
                if (cost[i] > cost[worst])
                    worst = i;
            limit = cost[worst];
        }
    }
    void send(Gate &gate) {
        while (gate.res.calls < gate.cap) {
            int j = top();
            if (!count || cost[j] == INT_MAX)
                return;
            if (!sent[j] && gate.offer(words[j]))
                return;
            cost[j] = INT_MAX;
        }
    }
};
inline int cost(const B *w, const I *q, int n) {
    int d = 0;
    for (int i = 0; i < n; ++i)
        d += bit(w, i) != (q[i] < 0) ? mag(q[i]) : 0;
    return d;
}
inline int budget(const I *q, int n, int p) {
    // 8 * log(1+exp(-a/8)) in Q8. Based on Bobcat high-rate Receiver.
    static constexpr Id penalty[] = {1420, 1296, 1180, 1071, 971, 878, 792, 714, 642, 576, 516, 462, 412,
                                     368,  328,  292,  260,  231, 205, 182, 162, 143, 127, 112, 100, 88,
                                     78,   69,   61,   54,   48,  42,  37,  33,  29,  26,  23,  20,  18,
                                     16,   14,   12,   11,   9,   8,   7,   6,   5,   5,   4,   4,   3,
                                     3,    2,    2,    2,    2,   1,   1,   1,   1,   1,   1,   1,   1};
    int sum = 0;
    for (int i = 0; i < n; ++i) {
        int a = mag(q[i]);
        if (a < int(sizeof(penalty) / 2))
            sum += penalty[a];
    }
    return (p * 1420 - sum) / 256;
}
} // namespace dense
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
