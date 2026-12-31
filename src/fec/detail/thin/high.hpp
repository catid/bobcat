// SPDX-License-Identifier: BSD-3-Clause
// Bobcat 1.0, BSD-3-Clause. Matrix formula for n<=4096, p<=64.
// Same factors as fec_high_rate_wire.hpp, no shape-specific matrix tables.
template <class F> inline void high_columns(int n, int p, F emit) {
    int k = n - p, d = p == 8 ? 8 : 12 * ((p - 1) / 12);
    U g = 1;
    for (int f : {0x053, 0x45b, 0x04d, 0x46b, 0x3f5}) {
        if (d < 12)
            break;
        U t = g;
        for (int j = 11; j >= 0; --j)
            g = (g << 1) ^ ((f >> j & 1) ? t : 0);
        d -= 12;
    }
    d = p == 8 ? 8 : 12 * ((p - 1) / 12);
    g = p == 8 ? 29 : g ^ one(d);
    U a = g;
    for (int i = 0; i < k; i++) {
        U v = a;
        if (d < p) {
            if (!(std::popcount(a) & 1))
                v ^= one(d);
            uint32_t x = i + 1;
            x = (x ^ (x >> 16)) * 0x7feb352du;
            x = (x ^ (x >> 15)) * 0x846ca68bu;
            x ^= x >> 16;
            v |= U(x & ((1u << (p - d - 1)) - 1)) << (d + 1);
        }
        emit(i, v);
        a <<= 1;
        if (a & one(d))
            a ^= one(d) | g;
    }
    for (int i = 0; i < p; i++)
        emit(k + i, one(i));
}
