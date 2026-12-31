// SPDX-License-Identifier: BSD-3-Clause
// This is a separate, exact erasure-only receiver on the same wire.
#pragma once
#include "family.hpp"
namespace rate_core {
#include "strides.inc"
// Physical index i<k carries logical message bit (i * stride) mod k.
// Parity stays in natural order. The sender and receiver must agree.
inline bool valid_stride(int k, int stride) {
    if (stride < 1 || stride >= k)
        return false;
    while (stride) {
        int t = k % stride;
        k = stride;
        stride = t;
    }
    return k == 1;
}
// Byte mode permutes complete systematic bytes. The residual bits of
// a partial final byte and all parity coordinates keep their positions.
inline int logical_bit(int i, int k, int stride, bool bytes) {
    if (!bytes)
        return (i * stride) % k;
    return i / 8 == k / 8 ? i : ((i / 8 * stride) % (k / 8)) * 8 + (i & 7);
}
inline bool transmit(const Plan &g, const U *msg, U *wire, int stride, bool bytes = false) {
    if (!valid_stride(bytes ? g.k / 8 : g.k, stride) || wire == msg)
        return false;
    encode(g, msg, wire);
    for (int i = 0; i < g.k; ++i)
        if (bit(wire, i) != bit(msg, logical_bit(i, g.k, stride, bytes)))
            flip(wire, i);
    return true;
}
inline W extract_portable(W x, W m) {
    W v = 0, j = 1;
    for (; m; m &= m - 1, j <<= 1)
        if (x & (m & -m))
            v |= j;
    return v;
}
inline W extract(W x, W m) {
    return extract_portable(x, m);
}
enum class Status { unique, ambiguous, inconsistent, invalid };
struct alignas(64) Burst {
    W tri[64 * 8 * 9 / 2];
    U rhs[512];
    U impulse[3904], erased[224];
    U msg[224], tmp[224], base[256];

    W *row(int i, int words) {
        int b = i / 64;
        return tri + 64 * (words * b - b * (b - 1) / 2) + (i % 64) * (words - b);
    }
    bool insert(W *v, U bit, int words, int &rank) {
        for (int b = 0; b < words; ++b)
            while (v[b]) {
                int p = b * 64 + first_set64(v[b]);
                W *dst = row(p, words);
                if (rhs[p] == 2) {
                    rhs[p] = bit;
                    ++rank;
                    __builtin_memcpy(dst, v + b, 8 * (words - b));
                    return true;
                }
                bit ^= rhs[p];
                for (int j = b; j < words; ++j)
                    v[j] ^= dst[j - b];
            }
        return !bit;
    }
    // Reverse the lanes of the unpunctured response so that a rotated
    // word gives all Z coefficients for a single observed parity bit.
    void build(const Plan &g) {
        int z = g.z;
        W x[C];
        __builtin_memset(tmp, 0, sizeof tmp);
        for (int c = 0; c < g.K; ++c) {
            int i = c * z;
            if (i >= g.k)
                break;
            flip(tmp, i);
            g.codeword(tmp, x);
            flip(tmp, i);
            for (int j = 0; j < g.P; ++j) {
                W rev = 0;

                for (int l = 0; l < z; ++l)
                    rev |= ((x[g.K + j] >> ((-l) & (z - 1))) & 1) << l;
                __builtin_memcpy(impulse + (c * g.P + j) * z / 8, &rev, z / 8);
            }
        }
    }
    W effect(const Plan &g, int col, int pos) const {
        W rev = 0;
        int z = g.z;
        __builtin_memcpy(&rev, impulse + (col * g.P + pos / z - g.K) * (z / 8), z / 8);
        return rot(rev, (-pos) & (z - 1), z);
    }
    __attribute__((noinline)) Status recover(const Plan &g, const I *y, int start, int length, U *out,
                                             int stride = 1, bool bytes = false) {
        if (start < 0 || start > g.n || length < 0 || length > g.n - start || g.z < 16 ||
            g.K * g.P * g.z > 8 * 3904 || !valid_stride(bytes ? g.k / 8 : g.k, stride))
            return Status::invalid;
        int width = start < g.k ? low(g.k - start, length) : 0;
        if (width > 512)
            return Status::invalid;
        __builtin_memset(msg, 0, sizeof msg);
        __builtin_memset(erased, 0, sizeof erased);
        for (int i = 0; i < g.k; ++i) {
            int logical = logical_bit(i, g.k, stride, bytes);
            if (i >= start && i < start + length) {
                flip(erased, logical);
                continue;
            }
            if (!y[i])
                return Status::invalid;
            if (y[i] < 0)
                flip(msg, logical);
        }
        encode(g, msg, base);
        build(g);
        __builtin_memset(rhs, 2, width);
        int words = (width + 63) / 64, rank = 0;
        for (int i = g.k; i < g.n; ++i) {
            if (i >= start && i < start + length)
                continue;
            if (!y[i])
                return Status::invalid;
            W v[8]{};
            int pos = g.at(i);
            int shift = 0;
            for (int c = 0; c * g.z < g.k; ++c) {
                W select = 0;
                __builtin_memcpy(&select, erased + c * (g.z / 8), low(g.z, (g.k - c * g.z + 7) & ~7) / 8);
                if (!select)
                    continue;
                W a = extract(effect(g, c, pos), select);
                int b = shift / 64, s = shift % 64;
                v[b] |= a << s;
                if (s && b + 1 < words)
                    v[b + 1] |= a >> (64 - s);
                shift += __builtin_popcountll(select);
            }
            if (!insert(v, bit(base, i) ^ (y[i] < 0), words, rank))
                return Status::inconsistent;
        }
        if (rank != width)
            return Status::ambiguous;
        W solution[8]{};
        for (int i = width - 1; i >= 0; --i) {
            W v = 0, *eq = row(i, words);
            for (int b = i / 64; b < words; ++b)
                v ^= eq[b - i / 64] & solution[b];
            if (__builtin_parityll(v) ^ rhs[i]) {
                solution[i / 64] |= W(1) << (i % 64);
            }
        }
        int j = 0;
        for (int i = 0; i < g.k; ++i)
            if (bit(erased, i)) {
                if ((solution[j / 64] >> (j % 64)) & 1)
                    flip(msg, i);
                ++j;
            }
        __builtin_memcpy(out, msg, (g.k + 7) / 8);
        return Status::unique;
    }
};
union Arena {
    Work regular;
    Burst burst;
};
static_assert(sizeof(Arena) == sizeof(Work));
} // namespace rate_core
