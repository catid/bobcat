// SPDX-License-Identifier: BSD-3-Clause
// non-active hard signs. A lane never consults the verifier or the payload.
#pragma once
#include "bp.hpp"
namespace dense {
struct Batch {
    using V = V32;
    using Msg = I __attribute__((vector_size(32)));
    static constexpr int N = 928, E = 4520;

    V x[N], acc[N];
    Msg m[E];
    Id first[257], to[E], id[N], roots[32];
    S sign[256], base[256], init[N], frozen[256];
    I previous[E];
    bool warm;
    int n, hubs;
    template <int W>
    __attribute__((noinline)) void prepare(const Code<W> &a, const I *q, const S *prior, int clip,
                                           const Layer<4 * W> *g = nullptr,
                                           const typename Layer<4 * W>::State *bp = nullptr,
                                           Id *map = nullptr) {
        warm = bp != nullptr;
        constexpr int Z = 4 * W;
        const int p = a.s.p;
        int count[256]{}, size = 0;
        bool calibrated = clip < 0;
        if (calibrated)
            clip = -clip;
        n = hubs = 0;
        Col<W> offset{};
        // Prefer bits with small posterior or channel magnitude. Recompute
        // a tighter threshold if this frame exceeds fixed scratch space.
        for (;;) {
            n = size = 0;
            offset = {};
            for (int i = 0; i < a.s.n; i++) {
                int score =
                    calibrated ? (((q[i] < 0) != (prior[i] < 0)) ? 0 : min(mag(q[i]) + 32, mag(prior[i]) / 8))
                               : min(mag(q[i]), mag(prior[i]) / 8);
                if (warm) {
                    int v = bp->x[i / Z][i % Z];
                    score = (v < 0) != (q[i] < 0) ? 0 : min(mag(v), score);
                }
                if (score < clip) {
                    size += a.column(i).count();
                    if (n == N || size > E)
                        break;
                    id[n++] = Id(i);
                } else if (q[i] < 0)
                    offset ^= a.column(i);
            }
            if (n < N && size <= E)
                break;
            clip -= 3;
        }
        int scores[32];
        for (int t = 0; t < n; t++) {
            int i = id[t];
            auto h = a.column(i);
            h.each([&](int j) { ++count[j]; });
            if (h.count() >= 6) {
                int v = warm ? mag(mag(prior[i]) - 48) : mag(prior[i]) + 2 * mag(q[i]);
                int j = hubs;
                if (j == 32 && scores[31] <= v)
                    continue;
                if (j < 32)
                    ++hubs;
                for (; j && scores[j - 1] > v; --j)
                    if (j < 32) {
                        roots[j] = roots[j - 1];
                        scores[j] = scores[j - 1];
                    }
                roots[j] = Id(t);
                scores[j] = v;
            }
        }
        first[0] = 0;
        for (int j = 0; j < p; j++) {
            first[j + 1] = first[j] + count[j];
            count[j] = first[j];
            base[j] = 0;
            sign[j] = frozen[j] = offset.test(j) ? -1 : 0;
        }
        if (!warm) {
            for (int i = 0; i < n; i++)
                a.column(id[i]).each([&](int j) { to[count[j]++] = Id(i); });
            return;
        }
        memset(map, 255, 2 * a.s.n);
        for (int i = 0; i < n; i++) {
            map[id[i]] = Id(i);
            init[i] = bp->x[id[i] / Z][id[i] % Z];
        }
        memset(sign, 0, 2 * p);
        for (int r = 0; r < 16; r++)
            for (int e = g->start[r]; e < g->start[r + 1]; e++) {
                int k = g->edge[e];
                for (int l = 0; l < Z; l++) {
                    int i = (k & -Z) + l, j = r * Z + ((k + l) & (Z - 1)), v = bp->msg[e][l];
                    if (map[i] != 65535) {
                        int idx = count[j]++;
                        to[idx] = map[i];
                        previous[idx] = I(v);
                    } else {
                        int u = bp->x[i / Z][l] - v;
                        base[j] = S(min(16384, int(base[j]) + lut[min(63, mag(u))]));
                        sign[j] ^= S(u >> 15);
                    }
                }
            }
    }
    template <bool ms> __attribute__((noinline)) void sweep(int p, int damp, int scale) {
#if defined(__AVX512BW__)
        constexpr int step = 32;
#elif defined(__AVX2__)
        constexpr int step = 16;
#elif defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
        constexpr int step = 8;
#else
        constexpr int step = 1;
#endif
        using V = S __attribute__((vector_size(2 * step)));
        using Block = I __attribute__((vector_size(step)));
        for (int lane = 0; lane < 32; lane += step) {
            auto load = [&](int i) {
                V y;
                memcpy(&y, reinterpret_cast<const S *>(x + i) + lane, sizeof y);
                return y;
            };
            auto read_message = [&](int e) {
                Block b;
                memcpy(&b, reinterpret_cast<const I *>(m + e) + lane, sizeof b);
                return __builtin_convertvector(b, V);
            };
            for (int r = 0; r < p; r++) {
                int end = first[r + 1];
                V sg = V{} + sign[r], t = V{} + base[r], lo = V{} + 2047, hi = lo;
                for (int e = first[r]; e < end; e++) {
                    V v = load(to[e]) - read_message(e);
                    sg ^= v;
                    if constexpr (ms) {
                        V z = vabs(v);
                        hi = vmin(hi, z > lo ? z : lo);
                        lo = vmin(lo, z);
                    } else
                        t = vmin(t + phi(v), V{} + 16384);
                }
                for (int e = first[r]; e < end; e++) {
                    int k = to[e];
                    V previous = read_message(e), u = load(k) - previous;
                    V a;
                    if constexpr (ms)
                        a = (vmin((vabs(u) == lo ? hi : lo), V{} + 96) * S(scale) + 8) >> 4;
                    else
                        a = invphi(t - phi(u));
                    V sn = (sg ^ u) >> 15, d = ((a ^ sn) - sn) - previous;
                    V nm = previous + ((d * S(damp) + 8 + (d >> 15)) >> 4);
                    Block b = __builtin_convertvector(nm, Block);
                    memcpy(reinterpret_cast<I *>(m + e) + lane, &b, sizeof b);
                    V y = u + nm;
                    memcpy(reinterpret_cast<S *>(x + k) + lane, &y, sizeof y);
                }
            }
        }
    }
    alignas(64) S energy_buf[32], pick_buf[32];
#include "beam.inc"
    alignas(64) S uns_buf[32];
    int quality_buf[32];
    __attribute__((noinline)) void unsat(int p, S *weight_out) const {
#if defined(__AVX512BW__)
        constexpr int step = 32;
#elif defined(__AVX2__)
        constexpr int step = 16;
#elif defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
        constexpr int step = 8;
#else
        constexpr int step = 1;
#endif
        if constexpr (step == 1) {
            for (int lane = 0; lane < 32; ++lane) {
                S total = 0;
                for (int r = 0; r < p; ++r) {
                    S sg = frozen[r];
                    for (int j = first[r]; j < first[r + 1]; ++j)
                        sg ^= reinterpret_cast<const S *>(x + to[j])[lane];
                    total -= sg >> 15;
                }
                weight_out[lane] = total;
            }
        } else {
            using Vec = S __attribute__((vector_size(2 * step)));
            for (int lane = 0; lane < 32; lane += step) {
                Vec total{};
                for (int r = 0; r < p; ++r) {
                    Vec sg = Vec{} + frozen[r];
                    for (int j = first[r]; j < first[r + 1]; ++j) {
                        Vec part;
                        memcpy(&part, reinterpret_cast<const S *>(x + to[j]) + lane, sizeof part);
                        sg ^= part;
                    }
                    total -= sg >> 15;
                }
                *reinterpret_cast<Vec *>(weight_out + lane) = total;
            }
        }
    }
    [[gnu::noinline]] void extract(int l, const I *q, int len, S *v, int it, bool last) const {
        for (int j = 0; j < len; j++)
            v[j] = S(q[j] * 8);
        for (int i = 0; i < n; i++)
            v[id[i]] = last ? x[i][l] : S(int(acc[i][l]) * 8 / it);
    }
};
} // namespace dense
