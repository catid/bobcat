// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "common.hpp"
namespace half {
#include "branch.inc"
QC_HALF_FN V shuffle(const I *lut16, V x) {
#if BOBCAT_FEC_TU_ISA == 3
    return (V)_mm512_shuffle_epi8(_mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)lut16)), (__m512i)x);
#elif BOBCAT_FEC_TU_ISA == 2
    return (V)_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)lut16)),
                                  (__m256i)x);
#elif BOBCAT_FEC_TU_ISA == 1
    return (V)_mm_shuffle_epi8(_mm_load_si128((const __m128i *)lut16), (__m128i)x);
#elif BOBCAT_FEC_TU_ISA == 4
    return vqtbl1q_s8(vld1q_s8(lut16), (uint8x16_t)x);
#elif BOBCAT_FEC_TU_ISA == 5
    return (V)wasm_i8x16_swizzle(wasm_v128_load(lut16), (v128_t)x);
#else
    return lut16[x];
#endif
}
QC_HALF_FN V lookup64(const I *t, V v) {
#if BOBCAT_FEC_TU_ISA == 4
    return vqtbl4q_s8(vld1q_s8_x4(t), (uint8x16_t)v);
#elif BOBCAT_FEC_TU_ISA == 0
    return t[v];
#else
    V x = val(0);
    PHI_LOOP
    for (int i = 0; i < 64; i += 16) {
        V a = v - val(i);
        const I *pt = t + i;
#if defined(__GNUC__) && !defined(__clang__) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2)
        asm("" : "+r"(pt));
#endif
        x |= shuffle(pt, a > val(15) ? val(-1) : a);
    }
    return x;
#endif
}
QC_HALF_FN V small(V a, V b) { return a < b ? a : b; }
QC_HALF_FN V diff(V a, V b) {
#if BOBCAT_FEC_TU_ISA == 3
    return (V)_mm512_subs_epi8((__m512i)a, (__m512i)b);
#elif BOBCAT_FEC_TU_ISA == 2
    return (V)_mm256_subs_epi8((__m256i)a, (__m256i)b);
#elif BOBCAT_FEC_TU_ISA == 1
    return (V)_mm_subs_epi8((__m128i)a, (__m128i)b);
#elif BOBCAT_FEC_TU_ISA == 4
    return vqsubq_s8(a, b);
#elif BOBCAT_FEC_TU_ISA == 5
    return (V)wasm_i8x16_sub_sat((v128_t)a, (v128_t)b);
#else
    return a - b < -128 ? -128 : a - b > 127 ? 127 : a - b;
#endif
}
QC_HALF_FN V magnitude(V a) { return small(a < val(0) ? diff(val(0), a) : a, val(63)); }
inline I clip(int x) { return x > 127 ? 127 : x < -128 ? -128 : x; }
#if BOBCAT_FEC_TU_ISA == 0
using UV = unsigned;
#else
using UV = U __attribute__((vector_size(lanes)));
#endif
struct alignas(64) Beam {
    enum { slots = 6220 };
    I data[slots][64];
    struct Row {
        S id[6], offset;
        U sum;
        I sign, hard;
    };
    Row row[1152];
    S id[N], var[N], base[N], order[64], prior[64], raw[1152], start[8], chosen[64][7];
    int degree[34], bias;
    I scratch[12][64];
    int used, live, z;
    static int index(Edge e, int j, int z) { return e.c * z + (j + e.s >= z ? j + e.s - z : j + e.s); }
    void prepare(const Plan &p, Work &w, int threshold, Stats &stat) {
        z = p.g.z;
        __builtin_memset(degree, 0, sizeof degree);
        for (auto &r : p.g.row)
            for (auto e : r)
                ++degree[e.c];
        for (int i = 0; i < 34 * z; i++)
            base[i] = w.x[addr(p, 0, i)];
        // Count actual sockets before touching the tile. Keep hidden and
        // channel-disagreeing positions while the available space permits.
        for (;;) {
            live = used = 0;
            for (int i = 0; i < 34 * z; i++) {
                int v = base[i];
                id[i] = -1;
                bool conflict = i >= 32 * z || !w.q[i] || ((v ^ w.q[i]) < 0);
                if ((i < p.k || i >= 16 * z) && (mag(v) < threshold || (threshold > 0 && conflict))) {
                    var[live] = i;
                    id[i] = live++;
                    used += 1 + degree[i / z];
                }
            }
            if (used <= slots)
                break;
            threshold = threshold > 8 ? threshold - 8 : 0;
        }
        stat.active = live;
        stat.edges = used - live;
        int count[7] = {};
        for (int i = 0; i < 18 * z; i++) {
            int d = 0;
            for (auto e : p.g.row[i / z])
                d += id[index(e, i % z, z)] >= 0;
            raw[i] = d;
            ++count[d];
        }
        start[0] = 0;
        for (int j = 0; j <= 6; j++) {
            start[j + 1] = start[j] + count[j];
            count[j] = start[j];
        }

        used = live;
        for (int i = 0; i < 18 * z; i++) {
            int d = raw[i];
            Row &r = row[count[d]++];
            r.offset = used;
            int s = 0, sign = 0, hard = 0, t = 0;
            for (int a = 0; a < 6; a++) {
                int j = index(p.g.row[i / z][a], i % z, z);
                int m = w.m[i / z * 384 + 64 * a + i % z];
                if (id[j] < 0) {
                    int u = base[j] - m;
                    int f = mag(u);
                    s += direct[f > 63 ? 63 : f];
                    sign ^= u;
                    hard ^= base[j];
                } else {
                    r.id[t++] = id[j];
                    __builtin_memset(data[used++], m, 64);
                }
            }

            r.sign = sign < 0 ? -1 : 0;
            r.hard = hard < 0 ? -1 : 0;
            r.sum = s;
        }
        for (int i = 0; i < 64; i++) {
            prior[i] = -32767;
            order[i] = 0;
        }
        for (int j = 0; j < live; j++) {
            int v = base[var[j]];
            __builtin_memset(data[j], clip(v), 64);
            int score = bias * degree[var[j] / z] - mag(v);
            if (score <= prior[63])
                continue;
            int i = 63;
            while (i && score > prior[i - 1]) {
                prior[i] = prior[i - 1];
                order[i] = order[i - 1];
                --i;
            }
            prior[i] = score;
            order[i] = j;
        }
    }
    void pin(int a, int j, int offset) { data[j][a] = clip(data[j][a] + offset); }
    void seed(const Options &o) {
        __builtin_memset(chosen, -1, sizeof chosen);
        uint32_t state = 2971215073u;
        auto draw = [&]() {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state >> 24;
        };
        for (int a = 0; a < 64; a++)
            for (int j = 0; j < o.pins; j++) {
                int t = (a >> o.pins) * o.pins + j;
                if (o.seed)
                    t = 16 * j + (draw() >> 4);
                if (t >= live)
                    continue;
                int idx = chosen[a][j] = order[t];
                int v = base[var[idx]] * 2;
                bool neg = o.seed ? int(draw()) >= 128 + (v > 116    ? 116
                                                          : v < -116 ? -116
                                                                     : v)
                                  : bool(a >> j & 1);
                pin(a, idx, neg ? -o.amplitude : o.amplitude);
            }
    }
    template <int D> QC_HALF_FN void layer(const Row &r, int a) {
        V sign = val(r.sign);
        // D live plus 6-D frozen contributions, each at most 42.
        UV sum = (UV)val(r.sum);
#if BOBCAT_FEC_TU_ISA == 4
        V u[D], phi[D];
#else
        PHI_LOOP
#endif
        for (int j = 0; j < D; j++) {
            V v = diff(load(data[r.id[j]] + a), load(data[r.offset + j] + a));
            V f = lookup64(direct, magnitude(v));
            sign ^= v;
            sum += (UV)f;
#if BOBCAT_FEC_TU_ISA == 4
            u[j] = v;
            phi[j] = f;
#else
            store(scratch[j], v);
            store(scratch[j + 6], f);
#endif
        }
#if BOBCAT_FEC_TU_ISA == 4
#else
        PHI_LOOP
#endif
        for (int j = 0; j < D; j++) {
#if BOBCAT_FEC_TU_ISA == 4
            V v = u[j], f = phi[j];
#else
            V v = load(scratch[j]), f = load(scratch[j + 6]);
#endif
            V h = (V)(sum - (UV)f);
            V m = lookup64(back, h < val(0) ? val(63) : small(h, val(63)));
            V previous = load(data[r.offset + j] + a);
            V neg = (sign ^ v) < val(0) ? val(-1) : val(0);
            V half = (m + val(1)) >> 1;
            m = (previous ^ neg) < neg ? half : m;
            V d = (sign ^ v) < val(0) ? -m : m;
            V post = diff(v, -d);
            store(data[r.offset + j] + a, post - v);
            store(data[r.id[j]] + a, post);
        }
    }
    template <int D> QC_HALF_FN void band() {
        for (int i = start[D]; i < start[D + 1]; i++)
            for (int a = 0; a < 64; a += lanes)
                layer<D>(row[i], a);
    }
    QC_HALF_KERNEL void sweep() {
        band<1>();
        band<2>();
        band<3>();
        band<4>();
        band<5>();
        band<6>();
    }
    W fail(const Row &r, int d) const {
        W result = 0;
        for (int a = 0; a < 64; a += lanes) {
            V x = val(r.hard);
            for (int j = 0; j < d; j++)
                x ^= load(data[r.id[j]] + a);
            result |= bits(x) << a;
        }
        return result;
    }
    QC_HALF_KERNEL W closed() const {
        W ok = ~W(0);
        for (int d = 0; d <= 6; d++)
            for (int i = start[d]; i < start[d + 1]; i++) {
                ok &= ~fail(row[i], d);
                if (!(i & 15) && !ok)
                    return 0;
            }
        return ok;
    }
    bool offer(const Plan &p, Gate &g, Ledger &book, W b) {
        for (; b; b &= b - 1) {
            int a = first_set64(b);
            U tmp[128] = {};
            for (int j = 0; j < p.k; j++)
                set(tmp, j, (id[j] < 0 ? base[j] : data[id[j]][a]) < 0);
            if (book.send(g, p.k, tmp))
                return true;
        }
        return false;
    }
    void rank(S *sorted) {
        S loss[64] = {};
        for (int d = 0; d <= 6; d++)
            for (int i = start[d]; i < start[d + 1]; i++)
                for (W b = fail(row[i], d); b; b &= b - 1)
                    ++loss[first_set64(b)];
        for (int a = 0; a < 64; a++) {
            int j = a;
            while (j && loss[sorted[j - 1]] > loss[a]) {
                sorted[j] = sorted[j - 1];
                --j;
            }
            sorted[j] = a;
        }
    }
    void split(const S *sorted, int strength) {
        for (int i = 0; i < used; i++) {
            I tmp[8];
            for (int j = 0; j < 8; j++)
                tmp[j] = data[i][sorted[j]];
            for (int j = 0; j < 8; j++)
                __builtin_memset(data[i] + 8 * j, tmp[j], 8);
        }
        S parents[8][4];
        for (int a = 0; a < 8; a++)
            __builtin_memcpy(parents[a], chosen[sorted[a]], 8);
        for (int a = 0; a < 64; a += 8) {
            int weak[3] = {-1, -1, -1}, cost[3] = {999, 999, 999};
            for (int idx = 0; idx < live; idx++) {
                int q = mag(data[idx][a]) - bias * degree[var[idx] / z];
                if (q >= cost[2])
                    continue;
                auto parent = parents[a / 8];
                if (idx == parent[0] || idx == parent[1] || idx == parent[2] || idx == parent[3])
                    continue;
                int t = 2;
                while (t && cost[t - 1] > q) {
                    cost[t] = cost[t - 1];
                    weak[t] = weak[t - 1];
                    --t;
                }
                cost[t] = q;
                weak[t] = idx;
            }
            for (int b = 0; b < 8; b++) {
                __builtin_memcpy(chosen[a + b], parents[a / 8], 8);
                for (int j = 0; j < 3; j++)
                    if (weak[j] >= 0) {
                        chosen[a + b][4 + j] = weak[j];
                        pin(a + b, weak[j], (b >> j & 1) ? -strength : strength);
                    }
            }
        }
    }
    QC_HALF_KERNEL bool run(const Plan &p, Work &w, Gate &g, Ledger &book, Samples &sn, const Options &o,
                            Stats &st) {
        bias = o.bias;
        prepare(p, w, o.freeze, st);
        seed(o);
        S sorted[64];
        for (int rotation = 0; rotation < 1 + int(o.second > 0); rotation++) {
            ++st.stages;
            int n = rotation ? o.second : o.first;
            for (int j = 1; j <= n; j++) {
                sweep();
                if ((!(j & 3) || j == n) && offer(p, g, book, closed()))
                    return true;
            }
            if (!rotation && o.second) {
                rank(sorted);
                split(sorted, o.amplitude);
            }
        }
        if (o.bases > 1) {
            rank(sorted);
            for (int t = 0; t < 64 && sn.count < o.bases; t++) {
                int a = sorted[t];
                bool fresh = true;
                for (int k = 1; k < sn.count; k++) {
                    int diff = 0;
                    for (int i = 0; i < live && diff < 3; i++)
                        diff += ((sn.post[k][var[i]] ^ data[i][a]) < 0);
                    if (diff < 3)
                        fresh = false;
                }
                if (!fresh)
                    continue;
                auto r = sn.post[sn.count++];
                for (int i = 0; i < 34 * z; i++)
                    r[i] = id[i] < 0 ? base[i] : data[id[i]][a];
                for (int idx : chosen[a])
                    if (idx >= 0) {
                        int i = var[idx], m = mag(base[i]);
                        m = m > 48 ? 48 : m ? m : 1;
                        r[i] = data[idx][a] < 0 ? -m : m;
                    }
            }
        }
        return false;
    }
};
} // namespace half
