// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "sparse.hpp"
namespace sparse {
namespace {
constexpr int M = 128, Q = 30;
inline int width(const Plan &p) {
    return p.k == 512 && p.n == 2048 ? 96 : M;
}
struct Solve {
    W matrix[M][2];
    uint32_t flags[M];
    uint16_t order[MaxBits];
    U generator[MaxCols * 22 * 4];
    W frozen[22];
    W fixed[MaxCols];
};
struct List {
    W wire[Q + 1][32];
    uint32_t flips[M];
    uint16_t pos[M];
    U msg[96];
};
struct alignas(64) Work {
    union {
        State bp;
        Solve ge;
        List list;
    };
    S acc[MaxBits];
};
using Verify = bool (*)(const U *, void *);
struct Policy {
    int q, pairs, triples, limit;
};

inline W reverseBits(W a) {
    a = ((a >> 1) & 0x5555555555555555ULL) | ((a & 0x5555555555555555ULL) << 1);
    a = ((a >> 2) & 0x3333333333333333ULL) | ((a & 0x3333333333333333ULL) << 2);
    a = ((a >> 4) & 0x0f0f0f0f0f0f0f0fULL) | ((a & 0x0f0f0f0f0f0f0f0fULL) << 4);
    return __builtin_bswap64(a);
}
inline W extract(W x, W mask) {
    W v = 0, b = 1;
    while (mask) {
        if (x & (mask & -mask))
            v |= b;
        b <<= 1;
        mask &= mask - 1;
    }
    return v;
}
// Every equation within a lifted column is a rotation of the first one.
template <int Z> QC_LOW_KERNEL void impulses(const Plan &p, Solve &s) {
    W word[MaxCols];
    for (int j = 0; j < p.K; ++j) {
        __builtin_memset(word, 0, p.K * 8);
        word[j] = 1;
        encodeFull<Z>(p, word);
        for (int c = 0; c < p.N; ++c) {
            W v = rot<Z>(reverseBits(word[c]) >> (64 - Z), Z - 1);
            __builtin_memcpy(s.generator + (c * p.K + j) * (Z / 8), &v, Z / 8);
        }
    }
}
template <int Z> QC_LOW_KERNEL int order(const Plan &p, Work &w, int shift) {
    auto &s = w.ge;
    int len = p.base() * Z + p.n - p.k;
    uint16_t start[512] = {};
    auto bin = [&](int i) {
        int v = w.acc[i];
        if (v < 0)
            v = -v;
        v >>= shift;
        return v >= 511 ? 0 : 511 - v;
    };
    for (int i = 0; i < len; ++i)
        if (i < p.k || i >= p.K * Z)
            ++start[bin(i)];
    int size = 0;
    for (auto &a : start) {
        int t = a;
        a = uint16_t(size);
        size += t;
    }
    for (int i = 0; i < len; ++i)
        if (i < p.k || i >= p.K * Z)
            s.order[start[bin(i)]++] = uint16_t(i);
    // Protect the most reliable systematic positions before bounded GE.
    for (int j = 0; j < p.K; ++j) {
        int k = p.k - j * Z;
        s.frozen[j] = k >= Z ? 0 : k <= 0 ? lowMask(Z) : lowMask(Z) ^ lowMask(k);
        s.fixed[j] = 0;
    }
    int left = p.k - width(p);
    for (int i = 0; left > 0; ++i) {
        int id = s.order[i];
        if (id >= p.k)
            continue;
        s.frozen[id / Z] |= W(1) << (id % Z);
        s.fixed[id / Z] |= W(w.acc[id] < 0) << (id % Z);
        --left;
    }
    encodeFull<Z>(p, s.fixed);
    return size;
}
// Choose independent observations in descending reliability. Carry the RHS
// and perturbations of the Q weakest selected observations in parallel.
template <int Z>
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("no-tree-vectorize")))
#endif
QC_LOW_KERNEL bool solve(const Plan &p, Work &w, int q, int shift) {
    w.ge.matrix[0][0] = 0;
    auto &s = w.ge;
    int count = order<Z>(p, w, shift);
    impulses<Z>(p, s);
    int m = width(p);
    __builtin_memset(s.matrix, 0, m * sizeof(s.matrix[0]));
    int rank = 0;
    for (int idx = 0; idx < count && rank < m; ++idx) {
        int id = s.order[idx], c = id / Z, j = id % Z, offset = 0;
        W eq[3] = {};
        for (int b = 0; b < p.K; ++b) {
            W v = 0;
            __builtin_memcpy(&v, s.generator + (c * p.K + b) * (Z / 8), Z / 8);
            v = rot<Z>(v, (-j) & (Z - 1));
            W mask = lowMask(Z) ^ s.frozen[b];
            v = extract(v, mask);
            eq[offset / 64] |= v << (offset & 63);
            if (offset & 63)
                eq[offset / 64 + 1] |= v >> (64 - (offset & 63));
            offset += __builtin_popcountll(mask);
        }
        uint32_t flag = (w.acc[id] < 0) ^ int(s.fixed[c] >> j & 1);
        if (rank >= m - q)
            flag |= 1u << (m - rank);
        for (int b = 0; b < 2; ++b) {
            while (eq[b]) {
                int pivot = b * 64 + first_set64(eq[b]);
                auto row = s.matrix[pivot];
                if (!row[b]) {
                    row[0] = eq[0];
                    row[1] = eq[1];
                    s.flags[pivot] = flag;
                    ++rank;
                    goto next;
                }
                for (int a = b; a < 2; ++a)
                    eq[a] ^= row[a];
                flag ^= s.flags[pivot];
            }
        }
    next:;
    }
    if (rank != m)
        return false;
    for (int i = m - 1; i >= 0; --i) {
        auto row = s.matrix[i];
        row[i / 64] ^= W(1) << (i & 63);
        uint32_t flag = s.flags[i];
        for (int j = i / 64; j < 2; ++j)
            for (W v = row[j]; v; v &= v - 1)
                flag ^= s.flags[j * 64 + first_set64(v)];
        s.flags[i] = flag;
    }
    return true;
}
// Transfer the solved affine subspace before reusing the matrix arena.
QC_LOW_KERNEL void transfer(const Plan &p, Work &w) {
    uint32_t flags[M];
    uint16_t pos[M];
    U msg[96] = {};
    int j = 0;
    for (int i = 0; i < p.k; ++i) {
        int b = i / p.z, d = i % p.z;
        int bit = int(w.ge.fixed[b] >> d & 1);
        if (!(w.ge.frozen[b] >> d & 1)) {
            uint32_t f = w.ge.flags[j];
            bit = f & 1;
            flags[j] = f >> 1;
            pos[j++] = uint16_t(i);
        }
        msg[i / 8] |= U(bit << (i % 8));
    }
    w.list.flips[0] = 0;
    __builtin_memcpy(w.list.flips, flags, j * 4);
    __builtin_memcpy(w.list.pos, pos, j * 2);
    __builtin_memcpy(w.list.msg, msg, (p.k + 7) / 8);
}
QC_LOW_KERNEL void candidates(const Plan &p, List &l, int q) {
    U t[96];
    int m = width(p);
    for (int b = 0; b <= q; ++b) {
        __builtin_memset(l.wire[b], 0, ((p.n + 63) / 64) * 8);
        if (!b)
            encode(p, l.msg, (U *)l.wire[0]);
        else {
            __builtin_memset(t, 0, (p.k + 7) / 8);
            for (int i = 0; i < m; ++i) {
                int j = l.pos[i];
                t[j / 8] |= U(((l.flips[i] >> (b - 1)) & 1) << (j % 8));
            }
            encode(p, t, (U *)l.wire[b]);
        }
    }
}
struct Choice {
    int score;
    U a, b, c;
};
QC_LOW_KERNEL int metric(const I *y, int n, const List &l, int a, int b, int c) {
    int cost = 0;
    int j = 0;
#if BOBCAT_FEC_TU_ISA == 3
    __m512i total = _mm512_setzero_si512();

    for (; j + 64 <= n; j += 64) {
        W v = l.wire[0][j / 64];
        if (a)
            v ^= l.wire[a][j / 64];
        if (b)
            v ^= l.wire[b][j / 64];
        if (c)
            v ^= l.wire[c][j / 64];
        __m512i t = _mm512_loadu_si512(y + j);
        t = _mm512_maskz_mov_epi8(v, t);
        total = _mm512_add_epi64(
            total, _mm512_sad_epu8(_mm512_xor_si512(t, _mm512_set1_epi8(-128)), _mm512_setzero_si512()));
    }
    cost = int(_mm512_reduce_add_epi64(total)) - j * 128;
#elif BOBCAT_FEC_TU_ISA == 4
    static constexpr U bit_mask[16] = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
    static constexpr U byte_idx[16] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1};
    const uint8x16_t bm = vld1q_u8(bit_mask), idx0 = vld1q_u8(byte_idx);
    for (; j + 64 <= n; j += 64) {
        W v = l.wire[0][j / 64];
        if (a)
            v ^= l.wire[a][j / 64];
        if (b)
            v ^= l.wire[b][j / 64];
        if (c)
            v ^= l.wire[c][j / 64];
        const uint8x16_t bytes8 = vreinterpretq_u8_u64(vdupq_n_u64(v));
        for (int k = 0; k < 4; ++k) {
            uint8x16_t shuf = vqtbl1q_u8(bytes8, vaddq_u8(idx0, vdupq_n_u8(U(2 * k))));
            uint8x16_t m = vtstq_u8(shuf, bm);
            cost += vaddlvq_s8(vandq_s8(vld1q_s8(y + j + 16 * k), vreinterpretq_s8_u8(m)));
        }
    }
#endif

    for (; j < n; ++j) {
        int i = j / 64;
        W v = l.wire[0][i];
        if (a)
            v ^= l.wire[a][i];
        if (b)
            v ^= l.wire[b][i];
        if (c)
            v ^= l.wire[c][i];
        if ((v >> (j & 63)) & 1)
            cost += y[j];
    }
    return cost;
}
struct Winner {
    int cost = 1 << 30;
    U msg[96];
};
QC_LOW_KERNEL bool offer(const Plan &p, const List &l, const I *y, Policy t, Verify verify, void *ctx,
                         Winner *best) {
    U out[96];
    Choice top[64];
    top[0] = {metric(y, p.n, l, 0, 0, 0), 0, 0, 0};
    int size = 1;
    const int limit = best ? 1 : std::clamp(t.limit, 1, 64);
    auto visit = [&](int a, int b, int c) {
        int cost = metric(y, p.n, l, a, b, c);
        if (size >= limit && cost >= top[size - 1].score)
            return;
        if (size < limit)
            ++size;
        int j = size - 1;
        for (; j && top[j - 1].score > cost; --j)
            top[j] = top[j - 1];
        top[j] = {cost, U(a), U(b), U(c)};
    };
    for (int i = 1; i <= t.q; ++i) {
        visit(i, 0, 0);
        if (i <= t.pairs)
            for (int j = 1; j < i; ++j) {
                visit(i, j, 0);
                if (i <= t.triples)
                    for (int b = 1; b < j; ++b)
                        visit(i, j, b);
            }
    }
    for (int i = 0; i < size; ++i) {
        auto v = top[i];
        for (int j = 0; j < (p.k + 7) / 8; ++j) {
            U b = ((const U *)l.wire[0])[j];
            if (v.a)
                b ^= ((const U *)l.wire[v.a])[j];
            if (v.b)
                b ^= ((const U *)l.wire[v.b])[j];
            if (v.c)
                b ^= ((const U *)l.wire[v.c])[j];
            if (j == p.k / 8)
                b &= U(lowMask(p.k & 7));
            out[j] = b;
        }
        if (best) {
            if (v.score < best->cost) {
                best->cost = v.score;
                __builtin_memcpy(best->msg, out, (p.k + 7) / 8);
            }
            return false;
        }
        if (verify(out, ctx))
            return true;
    }
    return false;
}
} // namespace
} // namespace sparse
