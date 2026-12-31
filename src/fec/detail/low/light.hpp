// SPDX-License-Identifier: BSD-3-Clause
// AVX-512 reads rotate the current column in register, so the duplicated
// buffer is required only for the scalar and narrower implementations.
#pragma once
#include "wire.hpp"
namespace sparse {
namespace {
#include "quick.inc"
template <int Z> QC_LOW_KERNEL void sample(const Plan &p, Work &w, bool first) {
    for (int c = 0; c < p.N; ++c) {
        const S *x = w.bp.x + 2 * c * Z + ((-p.rotation[c]) & (Z - 1));
        S *dest = w.acc + c * Z;
        for (int j = 0; j < Z; j += L) {
            T v = get(x + j);
            v = mn(fill(511), -mn(-v, fill(511)));
            put(dest + j, first ? v : get(dest + j) + v);
        }
    }
}
QC_LOW_FN T quickInv(T u) {
    return table(approx, mn(mn(u, fill(63)), mn(fill(10) + (u >> 3), fill(34) + (u >> 6))));
}

#if BOBCAT_FEC_TU_ISA == 3
alignas(64) inline constexpr S passes[64] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                             16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
                                             0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                             16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
QC_LOW_FN T read_pass(const State &a, int src) {
    return (T)_mm512_permutexvar_epi16((__m512i)get(passes + (src & 31)), (__m512i)get(a.x + (src & ~63)));
}
template <int D, bool Quick> QC_LOW_FN void lightRow(const Edge *e, State &a, I *m) {
    T sg = fill(0), sum = fill(0), u[D], cost[D], previous[D];
    for (int j = 0; j < D; ++j) {
        previous[j] = widen(m + j * 32);
        u[j] = read_pass(a, e[j].src) - previous[j];
        cost[j] = table(lut, mn(abs16(u[j]), fill(63)));
        sg ^= u[j];
        sum += cost[j];
    }
    for (int j = 0; j < D; ++j) {
        T v = message((Quick ? quickInv(sum - cost[j]) : inv(sum - cost[j])), sg ^ u[j], previous[j]);

        pack(m + j * 32, v);
        put(a.x + 64 * e[j].c, u[j] + v);
    }
}
#else
template <int D, bool Quick> QC_LOW_FN void lightRow(const Edge *e, State &a, I *m) {
    // Keep temporary lanes separate from all active columns.
    S *row = a.row;
    for (int i = 0; i < 32; i += L) {
        T sg = fill(0), sum = fill(0);

        for (int l = 0; l < D; ++l) {
            T u = get(a.x + e[l].src + i) - widen(m + 32 * l + i);
            T cost = table(lut, mn(abs16(u), fill(63)));
            sg ^= u;
            sum += cost;
            put(row + 2 * l * L, u);
            put(row + (2 * l + 1) * L, cost);
        }

        for (int l = 0; l < D; ++l) {
            T u = get(row + 2 * l * L), argument = sum - get(row + (2 * l + 1) * L);
            T v = message(Quick ? quickInv(argument) : inv(argument), sg ^ u, widen(m + 32 * l + i));
            pack(m + 32 * l + i, v);
            put(a.x + 64 * e[l].c + i, u + v);
        }
    }
    for (int l = 0; l < D; ++l) {
        S *x = a.x + 64 * e[l].c;
        __builtin_memcpy(x + 32, x, 64);
    }
}
#endif
template <bool Quick> QC_LOW_KERNEL void sweepMode(const Plan &p, State &a) {
    for (int r = 0; r < p.R; ++r) {
        int j = p.off[r];
        auto e = p.edge + j;
        auto m = a.m + j * 32;
        if (p.off[r + 1] - j == 3)
            lightRow<3, Quick>(e, a, m);
        else if (p.off[r + 1] - j == 4)
            lightRow<4, Quick>(e, a, m);
        else
            lightRow<5, Quick>(e, a, m);
    }
}
inline void lightSweep(const Plan &p, State &a, bool quick = false) {
    if (quick)
        sweepMode<true>(p, a);
    else
        sweepMode<false>(p, a);
}
QC_LOW_KERNEL void accumulate(const Plan &p, Work &w, bool first) {
#if BOBCAT_FEC_TU_ISA == 3
    for (int c = 0; c < p.N; ++c) {
        T v = read_pass(w.bp, 64 * c + ((-p.rotation[c]) & 31));
        v = mn(fill(511), -mn(-v, fill(511)));
        put(w.acc + 32 * c, first ? v : get(w.acc + 32 * c) + v);
    }
#else
    sample<32>(p, w, first);
#endif
}
struct Light {
    static int addr(const Plan &p, int i) { return 64 * (i / 32) + ((i - p.rotation[i / 32]) & 31); }
    static QC_LOW_KERNEL void rankBits(const Plan &p, const State &a, int count, int weight,
                                       uint16_t *order) {
        U degree[MaxCols] = {};
        for (int j = 0; j < p.E; ++j)
            ++degree[p.edge[j].c];
        int best[64];
        for (int i = 0; i < count; ++i) {
            best[i] = -32767;
            order[i] = 0;
        }
        for (int i = 0; i < (p.base() + p.C) * 32; ++i) {
            if ((i >= p.k && i < p.K * 32) || i >= p.base() * 32 + p.n - p.k)
                continue;
            int v = a.x[addr(p, i)];
            int score = weight * degree[i / 32] - (v < 0 ? -v : v);
            if (score <= best[count - 1])
                continue;
            int j = count - 1;
            while (j && score > best[j - 1]) {
                best[j] = best[j - 1];
                order[j] = order[j - 1];
                --j;
            }
            best[j] = score;
            order[j] = i;
        }
    }
    // A successful submission also stops on verifier budget exhaustion.
    // Only the outer decoder can publish the candidate.
    static QC_LOW_KERNEL bool iterate(const Plan &p, Work &w, int steps, Verify submit, void *ctx,
                                      bobcat_effort_t *progress = nullptr) {
        W x[MaxCols];

        for (int i = 1; i <= steps; ++i) {
            if (progress && i == 25)
                *progress = BOBCAT_EFFORT_FAST;
            lightSweep(p, w.bp, true);
            if (i % 3 && i < steps && i != 16)
                continue;
            hard<32>(p, w.bp, x);
            int j = 0;
            while (j < p.C + p.H && !check<32>(p, x, j))
                ++j;
            bool hit = j == p.C + p.H;
            if (hit) {
                U msg[96];
                payload(p, x, msg);
                return submit(msg, ctx);
            }
        }
        return false;
    }
    static QC_LOW_KERNEL void decodeLight(const Plan &p, Scratch &s, const I *input, int effort,
                                           bobcat_effort_t &stage, Verify submit, void *ctx, bool single,
                                           int substituted, const U *hard = nullptr) {
        deinterleave(p, input, s.natural);
        auto &w = s.work;
        const I *y = s.natural;
        w.bp.x[0] = 0;
        auto &a = w.bp;
        const bool native = p.k == 512 && p.n == 2048;
        reset<32>(p, a, y, native ? 34 : 31);
        if (iterate(p, w, effort ? 60 : 24, submit, ctx, &stage) || !effort)
            return;
        if (hard && submit(hard, ctx))
            return;

        // Shortened lanes live only in State. Count every real observation
        // (including saturated samples) once, before the parity padding.
        int activity = -substituted;
        for (int i = 0; i < p.n; ++i)
            activity += y[i] < 0 ? -y[i] : y[i];
        const bool strong = 10 * activity >= 40 * p.n + 364 * p.k;
        int reliable = 0;
        for (int j = 0; j < p.k; ++j) {
            int v = a.x[addr(p, j)];
            reliable += v > 63 || v < -63;
        }
        // Spend the additional bases only when most message decisions
        // carry high confidence on a strong observed channel.
        const bool settled = strong && 3 * reliable > 2 * p.k;
        stage = BOBCAT_EFFORT_FAST;
        if (strong || !native) {
            reset<32>(p, a, y, 27);
            if (iterate(p, w, strong ? 60 : 36, submit, ctx))
                return;
        }
        if (effort == 1)
            return;

        // Diversify by static column degree and posterior magnitude alone.
        // All trials start from the same channel and traverse the same rows.
        const bool large = p.k >= 512;
        const bool middle = !large && p.H >= 3;
        const int trials = large ? 4 : 8;
        const int warm = native || middle ? 15 : 6;
        const int steps = (large ? 54 : middle ? 66 : 48) - warm;
        uint16_t order[4];
        for (int i = 0; i < trials; ++i) {
            if (i == 4 && effort == 2)
                return;
            stage = i < 4 ? BOBCAT_EFFORT_BALANCED : BOBCAT_EFFORT_DEEP;
            const int gain = large ? (native ? 31 : 33) : middle ? 30 + 4 * (i / 4) : 29 + 3 * (i / 4);
            reset<32>(p, a, y, gain);
            for (int j = 0; j < warm; ++j)
                lightSweep(p, a, true);
            if (i % 4 == 0)
                rankBits(p, a, middle ? 4 : 2, native ? 4 : 5, order);
            for (int j = 0; j < 2; ++j) {
                int b = addr(p, order[(middle ? 2 * (i / 4) : 0) + j]);
                const int bias = 96;
                a.x[b] += (i >> j) & 1 ? -bias : bias;
                a.x[b + 32] = a.x[b];
            }
            if (iterate(p, w, steps, submit, ctx))
                return;
        }

        // Single-call decoding ranks the best re-encoding across all
        // bases before spending the only verifier call.
        if (effort == 2)
            return;
        stage = BOBCAT_EFFORT_DEEP;
        Winner best;
        struct Basis {
            int gain, sweeps, shift;
        };
        // A nonzero shift averages 2^shift samples taken every third
        // sweep. A zero shift uses the final posterior at full precision.
        constexpr Basis bases[] = {{32, 24, 3}, {19, 24, 3}, {18, 36, 0}, {15, 36, 0},
                                   {37, 6, 1},  {35, 24, 0}, {23, 12, 0}, {15, 12, 2}};
        const int passes = settled ? 8 : large ? 1 : 2;
        for (int pass = 0; pass < passes; ++pass) {
            w.bp.x[0] = 0;
            const auto basis = bases[pass];
            reset<32>(p, w.bp, y, basis.gain);
            for (int i = 1; i <= basis.sweeps; ++i) {
                lightSweep(p, w.bp, true);
                if (i == basis.sweeps || (basis.shift && i % 3 == 0))
                    accumulate(p, w, i == 3 || !basis.shift);
            }
            if (pass == 2) {
                // Order this basis by belief minus the received sample.
                for (int i = 0; i < p.n; ++i)
                    w.acc[i < p.k ? i : i - p.k + p.base() * 32] -= y[i];
            }
            if (p.H == 1 && pass == 5) {
                // Degree-one extension observations have no other source
                // of extrinsic information. Use their channel values.
                for (int i = p.C * 32; i < p.n - p.k; ++i)
                    w.acc[p.base() * 32 + i] = y[p.k + i];
            }
            const int limit = pass + 1 == passes ? 64 : 6;
            const Policy policy = settled ? Policy{30, 24, 14, limit} : Policy{24, 18, 8, limit};
            if (solve<32>(p, w, policy.q, basis.shift)) {
                transfer(p, w);
                candidates(p, w.list, policy.q);
                if (offer(p, w.list, y, policy, submit, ctx, single ? &best : nullptr))
                    return;
            }
        }
        if (single && best.cost < (1 << 30))
            submit(best.msg, ctx);
    }
};
} // namespace
} // namespace sparse
