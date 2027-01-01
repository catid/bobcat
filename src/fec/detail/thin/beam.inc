// SPDX-License-Identifier: BSD-3-Clause
// Rank by the integer Bethe free energy used by Bobcat Batch. Every
// pinned bit contributes a common constant. Sum modulo 2^16, centering
// at the channel estimate. The rank only controls search, never scoring.
struct Path {
    Id ids[32];
    unsigned bits;
    int depth;
};
Path paths[32];
#include "paths.inc"
template <class T> static T logpart(T q) {
    static constexpr S tbl[64] = {89, 81, 74, 67, 61, 55, 50, 45, 40, 36, 32, 29, 26, 23, 21, 18,
                                  16, 14, 13, 11, 10, 9,  8,  7,  6,  6,  5,  4,  4,  3,  3,  3,
                                  2,  2,  2,  2,  1,  1,  1,  1,  1,  1,  1,  1,  1,  0,  0,  0,
                                  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0};
    return tab(tbl, vmin(vabs(q), T{} + 63));
}
template <int W>
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline, optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#else
__attribute__((noinline))
#endif
void beamrun(const Code<W> &a, const I *q, const S *prior, int group, int it, int scale, int width,
             int *quality) {
    assert(width == 3);
    int p = a.s.p;
    if (warm)
        for (int i = 0; i < first[p]; i++)
            m[i] = Msg{} + previous[i];
    else
        memset(m, 0, first[p] * sizeof(Msg));
    memset(acc, 0, n * sizeof(V));
    for (int i = 0; i < n; i++)
        x[i] = warm ? V{} + init[i] : V{} + S(q[id[i]]);
    if (!group && width == 3)
        queue.start(hubs, roots, id, prior);
    for (int l = 0; l < 32; l++) {
        auto &v = paths[l];
        if (width == 3)
            queue.get(l, v);
        else if (!group) {
            v = {};
            v.depth = min(5, hubs);
            for (int j = 0; j < v.depth; j++)
                v.ids[j] = roots[j];
            v.bits = l;
        }
        for (int j = 0; j < v.depth; j++)
            x[v.ids[j]][l] += ((v.bits >> j) & 1) ? -1024 : 1024;
    }
    for (int h = 0; h < it; h++) {
        if (scale)
            sweep<true>(p, 12, scale);
        else
            sweep<false>(p, warm ? (h < it - 2 ? 16 : 10) : 14, 0);
        if (h >= it / 2)
            for (int i = 0; i < n; i++)
                acc[i] += x[i];
    }
    S *energy = energy_buf;
    S *pick = pick_buf;
    if constexpr (false) {
    }
#if defined(__AVX512BW__)
    constexpr int chunk = 32;
#elif !defined(__AVX2__) && !defined(__ARM_NEON) && !defined(__wasm_simd128__)
    constexpr int chunk = 1;
#else
    constexpr int chunk = 8;
#endif
    for (int lane = 0; lane < 32; lane += chunk) {
        using Block = S __attribute__((vector_size(2 * chunk)));
        using UBlock = uint16_t __attribute__((vector_size(2 * chunk)));
        using ByteBlock = I __attribute__((vector_size(chunk)));
        auto u16 = [](Block v) { return __builtin_convertvector(v, UBlock); };
        auto load = [&](int i) {
            Block z;
            memcpy(&z, reinterpret_cast<const S *>(x + i) + lane, sizeof z);
            return z;
        };
        UBlock value{};
        Block best = Block{} + 3000, chosen{};
        for (int i = 0; i < n; i++) {
            int d = a.column(id[i]).count();
            Block u = load(i);
            value += (u16(vabs(u)) * 8 + u16(logpart(u))) * uint16_t(d - 1) + uint16_t(8 * mag(q[id[i]]));
            Block score = d > 5 ? vabs(u) - 28 : vabs(u);
            auto improve = score < best;
            chosen = improve ? Block{} + S(i) : chosen;
            best = vmin(best, score);
        }
        for (int r = 0; r < p; r++) {
            Block sg = Block{} + sign[r], sum = Block{} + base[r];
            for (int j = first[r]; j < first[r + 1]; j++) {
                ByteBlock previous;
                memcpy(&previous, reinterpret_cast<const I *>(m + j) + lane, sizeof previous);
                Block u = load(to[j]) - __builtin_convertvector(previous, Block);
                value -= u16(vabs(u)) * 8 + u16(logpart(u));
                sum = vmin(Block{} + 16384, sum + phi(u));
                sg ^= u;
            }
            Block h = invphi(sum);
            value += u16(logpart(h)) + (u16(sg >> 15) & (16 * u16(h)));
        }
        memcpy(energy + lane, &value, sizeof value);
        *reinterpret_cast<Block *>(pick + lane) = chosen;
    }
    for (int l = 0; l < 32; l++) {
        quality[l] = int16_t(energy[l] + 8192 * paths[l].depth - 80 * p);
        int j = queue.last[l], k = pick[l];
        int e = (30 * (j ? queue.nodes[j].cost : 0) + 130 * quality[l]) / 100;
        quality[l] += 60 * paths[l].depth;
        if (paths[l].depth < 24 && mag(x[k][l]) < 700)
            queue.push(j, k, e, x[k][l]);
    }
}
