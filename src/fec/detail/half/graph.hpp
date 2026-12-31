// SPDX-License-Identifier: BSD-3-Clause
#pragma once
namespace half_core {
using W = uint64_t;
using I = int8_t;
using U = uint8_t;
struct Edge {
    U c, s;
};
struct Graph {
    U z;
    Edge row[18][6];
};
inline W mask(int z) {
    return ~W(0) >> (64 - z);
}
inline W rotate(W x, int s, int z) {
    return ((x >> s) | (x << ((z - s) & 63))) & mask(z);
}
inline W sum(const Graph &g, const W *x, int r) {
    W y = 0;
    for (auto e : g.row[r])
        y ^= rotate(x[e.c], e.s, g.z);
    return y;
}
inline void chain(const Graph &g, W *x) {
    for (int r = 0; r < 16; r++) {
        x[16 + r] = 0;
        x[16 + r] = sum(g, x, r);
    }
}
// Reduce columns of the closure circulant. Track the preimage of e_0;
// its rotations are the preimages of all other unit vectors.
inline bool inverse(const Graph &g, W &inv) {
    if (g.z < 16 || g.z > 64)
        return false;
    W used = 0;
    for (int r = 0; r < 18; r++) {
        bool pivot = false;
        W seen = 0;
        for (auto [c, s] : g.row[r]) {
            if (c >= 34 || s >= g.z || ((seen >> c) & 1))
                return false;
            if ((r < 16 && c < 32 && c > 16 + r) || (r == 17 && c >= 16 && c != 33))
                return false;
            seen |= W(1) << c;
            pivot |= c == 16 + r && s == 0;
        }
        if (!pivot && r != 16)
            return false;
        used |= seen;
    }
    if (used != mask(34))
        return false;
    W x[34] = {}, basis[64] = {}, pre[64] = {};
    x[32] = 1;
    chain(g, x);
    W h = sum(g, x, 16);
    for (int i = 0; i < g.z; i++) {
        W b = rotate(h, i, g.z), a = W(1) << i;
        while (b) {
            int j = first_set64(b);
            if (!basis[j]) {
                basis[j] = b;
                pre[j] = a;
                break;
            }
            b ^= basis[j];
            a ^= pre[j];
        }
        if (!b)
            return false;
    }
    inv = 0;
    for (W b = 1; b;) {
        int j = first_set64(b);
        inv ^= pre[j];
        b ^= basis[j];
    }
    return true;
}
inline void full(const Graph &g, W inv, W *x) {
    x[32] = x[33] = 0;
    x[33] = sum(g, x, 17);
    chain(g, x);
    W rhs = sum(g, x, 16);
    for (; inv; inv &= inv - 1)
        x[32] ^= rotate(rhs, first_set64(inv), g.z);
    chain(g, x);
}
} // namespace half_core
