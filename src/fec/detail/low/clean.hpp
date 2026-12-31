// SPDX-License-Identifier: BSD-3-Clause
// Recover erased systematic bits. Match every received sign before publishing a solution.
#pragma once
#include "wire.hpp"
namespace sparse {
namespace {
struct Missing {
    W rows[320][5];
    U rhs[320];
    uint32_t generator[MaxCols][22];
    uint32_t gaps[22];
    I y[2048];
    W x[MaxCols];
    U msg[96], wire[256];
    QC_LOW_KERNEL bool recover(const Plan &p, const I *in) {
        deinterleave(p, in, y);
        int unknown = 0;
        for (int c = 0; c < p.K; ++c) {
            uint32_t miss = 0, v = 0;
            for (int j = 0; j < 32 && c * 32 + j < p.k; ++j) {
                int a = y[c * 32 + j];
                miss |= uint32_t(a == 0) << j;
                v |= uint32_t(a < 0) << j;
            }
            gaps[c] = miss;
            unknown += __builtin_popcount(miss);
            __builtin_memcpy(msg + 4 * c, &v, 4);
        }
        if (unknown > 320)
            return false;
        if (unknown) {
            // Each variable block is circulant. Retain one row of each block.
            for (int c = 0; c < p.K; ++c) {
                __builtin_memset(x, 0, p.K * sizeof(W));
                x[c] = 1;
                encodeFull<32>(p, x);
                for (int j = p.base(); j < p.N; ++j)
                    generator[j][c] = uint32_t(rot<32>(reverseBits(x[j]) >> 32, 31));
            }
            unpack(p, msg, x);
            encodeFull<32>(p, x);
            __builtin_memset(rows, 0, unknown * sizeof(rows[0]));
            int rank = 0;
            for (int i = p.k; i < p.n && rank < unknown; ++i) {
                if (!y[i])
                    continue;
                int c = p.base() + (i - p.k) / 32, j = (i - p.k) % 32;
                W eq[6] = {};
                int b = 0;
                for (int v = 0; v < p.K; ++v) {
                    W r = rot<32>(generator[c][v], (-j) & 31);
                    W part = extract(r, gaps[v]);
                    eq[b / 64] |= part << (b % 64);
                    if (b % 64 > 32)
                        eq[b / 64 + 1] |= part >> (64 - b % 64);
                    b += __builtin_popcount(gaps[v]);
                }
                int bit = (y[i] < 0) ^ int(x[c] >> j & 1);
                for (int a = 0; a < 5; ++a) {
                    while (eq[a]) {
                        int u = a * 64 + first_set64(eq[a]);
                        if (!rows[u][a]) {
                            __builtin_memcpy(rows[u], eq, 40);
                            rhs[u] = bit;
                            ++rank;
                            goto placed;
                        }
                        for (int l = a; l < 5; ++l)
                            eq[l] ^= rows[u][l];
                        bit ^= rhs[u];
                    }
                }
                if (bit)
                    return false;
            placed:;
            }
            if (rank != unknown)
                return false;
            for (int u = unknown - 1; u >= 0; --u) {
                rows[u][u / 64] ^= W(1) << (u % 64);
                for (int a = u / 64; a < 5; ++a)
                    for (W v = rows[u][a]; v; v &= v - 1)
                        rhs[u] ^= rhs[64 * a + first_set64(v)];
            }
            int b = 0;
            for (int i = 0; i < p.k; ++i)
                if (!y[i])
                    msg[i / 8] |= rhs[b++] << (i % 8);
        }
        encode(p, msg, wire);
        for (int i = 0; i < p.n; ++i)
            if (y[i] && (y[i] < 0) != ((wire[i / 8] >> (i % 8)) & 1))
                return false;
        return true;
    }
};
union alignas(64) Arena {
    Scratch normal;
    Missing erased;
};
static_assert(sizeof(Arena) == sizeof(Scratch));
} // namespace
} // namespace sparse
