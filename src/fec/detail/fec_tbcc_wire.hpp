// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once
namespace tbcc {
#define assert(x)                                                                                            \
    do {                                                                                                     \
        if (!(x))                                                                                            \
            __builtin_trap();                                                                                \
    } while (0)
#if defined(__AVX512F__) && !defined(__clang__)
#define CONTROL __attribute__((target("no-avx512f,no-avx512bw,no-avx512vl")))
#else
#define CONTROL
#endif
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i8 = int8_t;
using i16 = int16_t;
constexpr int N = 896, T = 896;
inline int bit(const u8 *x, int i) { return (x[i / 8] >> (i % 8)) & 1; }
inline void flip(u8 *x, int i) { x[i / 8] ^= 1u << (i % 8); }
inline constexpr int parity(u32 a) {
#ifdef __ARM_NEON
    a ^= a >> 8;
    a ^= a >> 4;
    return (0x6996u >> (a & 15)) & 1;
#else
    return __builtin_parity(a);
#endif
}
inline constexpr int gcd(int a, int b) {
    while (b) {
        int c = a % b;
        a = b;
        b = c;
    }
    return a;
}
constexpr int tight = 24;
struct Obs;
struct alignas(64) Compact {
    static constexpr int tb = 1;
    int v, s, mask;
    int n, k, t, r, m, g[4], stride, period, anchor, poly, rotation;
    // location stores first wire coordinate plus leg-presence nibble.
    u16 location[T], seam[N];
    u8 col[T];
    alignas(64) u8 sym[64], hi[32];
    int lut(int i) const { return sym[i & 63] ^ hi[i >> 6]; }
    int symbol(int x) const { return lut((x & mask) >> 1) ^ ((-((x ^ (x >> v)) & 1)) & ((1 << m) - 1)); }
    constexpr int next(int p) const {
        p += stride;
        return p >= n ? p - n : p;
    }
    int column(int i) const { return col[i]; }
    Obs at(int j, const i8 *q) const;
    struct Linear {
        u64 b[14];
        unsigned a;
        constexpr void add(const Linear &z) {
            a ^= z.a;
            for (int j = 0; j < 14; j++)
                b[j] ^= z.b[j];
        }
    };
    // Symbolic triangular deconvolution. Reduce extra outputs and closure
    // against the v unknown entering register bits, retaining wire coefficients.
    __attribute__((noinline)) CONTROL constexpr bool solve() {
        Linear h[12]{}, rows[12]{};
        int rank = 0;
        for (int j = 0; j < v; j++)
            h[j].a = 1u << j;
        auto insert = [&](Linear &x) {
            while (x.a) {
                int j = first_set32(x.a);
                if (!rows[j].a) {
                    rows[j] = x;
                    rank++;
                    return;
                }
                x.add(rows[j]);
            }
        };
        for (int i = 0; i < t && rank < v; i++) {
            int p = location[i] >> 4, f = location[i] & 15;
            Linear u{};
            bool pivot = true;
            while (f) {
                int l = first_set32(f);
                f &= f - 1;
                Linear z{};
                z.b[p / 64] = 1ull << (p % 64);
                p = next(p);
                for (int b = g[l] >> 1; b; b &= b - 1)
                    z.add(h[first_set32(b)]);
                if (pivot) {
                    u = z;
                    pivot = false;
                } else if (!anchor) {
                    z.add(u);
                    insert(z);
                }
            }
            for (int j = v - 1; j; j--)
                h[j] = h[j - 1];
            h[0] = u;
        }
        for (int j = 0; j < v && rank < v; j++) {
            h[j].a ^= 1u << j;
            insert(h[j]);
        }
        if (rank != v)
            return false;
        for (auto &a : seam)
            a = 0;
        for (int j = v - 1; j >= 0; j--) {
            auto &x = rows[j];
            while (x.a != (1u << j))
                x.add(rows[first_set32(x.a ^ (1u << j))]);
            for (int a = 0; a < 14; a++)
                for (u64 b = x.b[a]; b; b &= b - 1)
                    seam[64 * a + first_set64(b)] |= 1u << j;
        }
        return true;
    }
    CONTROL constexpr void init(int nn, int kk, bool trellis = true) {
        assert(nn >= 97 && nn <= N && kk >= 2 && kk <= nn - 2);
        n = nn;
        k = kk;
        const int deficit = n - k;
        r = deficit <= tight ? 0 : deficit <= 40 ? 2 : n <= 256 ? (k * 3 >= 2 * n ? 2 : 0) : 4;
        t = k + r;
        poly = r == 2 ? 7 : 0x1d;
        rotation = (n == 512 && k == 256) ? 170 : 0;
        for (auto &a : col)
            a = 0;
        if (r) {
            for (int j = t - 1, x = 1; j >= 0; j--) {
                col[(j + t - rotation) % t] = x;
                x *= 2;
                if (x >= (1 << r))
                    x ^= poly;
            }
            u8 inv[16] = {};
            for (int a = 1; a < (1 << r); a++) {
                int b = 0;
                for (int j = 0; j < r; j++)
                    if (a >> j & 1)
                        b ^= col[t - 1 - j];
                assert(b && !inv[b]);
                inv[b] = a;
            }
            for (int i = 0; i < t; i++)
                col[i] = inv[col[i]];
        }
        stride = (618034 * n / 1000000) | 1;
        while (gcd(n, stride) != 1) {
            stride += 2;
            if (stride >= n)
                stride = 1;
        }
        m = smaller(4, bounded_max(2, (n + t - 1) / t));
        period = smaller(n, t * m);

        // including fallback, depends only on the two public lengths.
        constexpr int codes[7][3][4] = {
            {{0133, 0171}, {0133, 0145, 0175}, {0135, 0135, 0147, 0163}},
            {{0247, 0371}, {0225, 0331, 0367}, {0235, 0275, 0313, 0357}},
            {{0561, 0753}, {0557, 0663, 0711}, {0463, 0535, 0733, 0745}},
            {{01131, 01537}, {01117, 01365, 01633}, {01117, 01365, 01633, 01653}},
            {{02473, 03217}, {02353, 02671, 03175}, {02327, 02353, 02671, 03175}},
            {{05735, 06723}, {04767, 05723, 06265}, {04767, 05723, 06265, 07455}},
            {{010627, 016765}, {010533, 010675, 017661}, {011145, 012477, 015573, 016727}}};
        v = deficit <= 40                                ? 9
            : n <= 112                                   ? 7
            : n <= 160                                   ? 9
            : n <= 256 && (k * 3 <= n || k * 3 >= 2 * n) ? 10
            : n <= 384                                   ? 11
                                                         : 12;
        for (anchor = (n - k <= tight && !r);; anchor++) {
            if (anchor)
                v = 12;
            s = 1 << v;
            mask = s - 1;
            for (int j = 0; j < 4; j++)
                g[j] = codes[v - 6][m - 2][j];
            if (anchor)
                g[0] = 010173;
            int acc = t / 2, ord = 0, p = 0;
            for (int i = 0; i < t; i++) {
                int legs = (1 << m) - 1;
                if ((acc += m * t - period) >= t) {
                    acc -= t;
                    int h = anchor ? m - 1 : (m == 2 ? ord % 2 : m - 1 - ord % m);
                    legs ^= 1 << h;
                    ord++;
                }
                location[i] = p * 16 + legs;
                for (int a = legs; a; a &= a - 1)
                    p = next(p);
            }
            if (solve())
                break;
            assert(!anchor);
        }
        if (trellis)
            init_labels();
    }
    constexpr void init_labels() {
        auto label = [&](int j) {
            int z = 0;
            for (int b = 0; b < m; b++)
                z |= parity((j << 1) & g[b]) << b;
            return z;
        };
        for (int j = 0; j < 64; j++)
            sym[j] = label(j);
        for (int j = 0; j < 32; j++)
            hi[j] = label(j * 64);
    }
    void encode(const u8 *msg, u8 *cw) const {
        int a = 0;
        for (int i = 0; i < k; i++)
            a ^= (-bit(msg, i)) & col[i];
        auto in = [&](int i) { return i < k ? bit(msg, i) : ((a >> (t - 1 - i)) & 1); };
        int x = 0;
        for (int i = 0; i < v; i++)
            x = 2 * x + in((t * v - v + i) % t);
        int init = x;
        __builtin_memset(cw, 0, (n + 7) / 8);
        for (int i = 0; i < t; i++) {
            x = 2 * x + in(i);
            int y = symbol(x);
            x &= mask;
            int p = location[i] >> 4;
            for (unsigned f = location[i] & 15; f; f &= f - 1) {
                if (y >> first_set32(f) & 1)
                    flip(cw, p);
                p = next(p);
            }
        }
        assert(init == x);
        for (int j = period; j < n; j++)
            if (bit(cw, (j % period) * stride % n))
                flip(cw, j * stride % n);
    }
    // hard[] contains unpacked received bits in transmitted order.
    template <bool check> bool inverse(const u8 *hard, u8 *msg) const {
        int x = 0;
        for (int i = 0; i < n; i++)
            x ^= seam[i] & -int(hard[i]);
        const int init = x;
        int c = 0, bad = 0;
        __builtin_memset(msg, 0, (k + 7) / 8);
        for (int i = 0; i < t; i++) {
            int p = location[i] >> 4, legs = location[i] & 15;
            x = (x & mask) * 2;
            int u = hard[p] ^ parity(x & g[first_set32(legs)]);
            x += u;
            if (i < k)
                msg[i / 8] |= u << (i % 8);
            if constexpr (check) {
                c ^= col[i] & -u;
                for (int b = legs & (legs - 1); b; b &= b - 1) {
                    p = next(p);
                    bad |= hard[p] ^ parity(x & g[first_set32(b)]);
                }
            }
        }
        if constexpr (check) {
            // Compare neighbours one period apart. Equality is transitive
            // across all repetitions and avoids division at each coordinate.
            for (int i = period, p = period * stride % n, q = 0; i < n; i++, p = next(p), q = next(q))
                bad |= hard[p] ^ hard[q];
            return !bad && !c && (x & mask) == init;
        }
        return true;
    }
};
} // namespace tbcc
