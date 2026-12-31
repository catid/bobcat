// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "vector.hpp"
namespace sparse {
namespace {
constexpr int MaxCols = 72, MaxEdges = 300, MaxBits = 2304, MaxMsg = MaxEdges * 32;
struct Edge {
    U c, s;
    uint16_t src;
};
struct Plan {
    int n, k, K, H, C, z, R, N, E;
    W taps;
    Edge edge[MaxEdges];
    uint16_t off[MaxCols + 1];
    U rotation[MaxCols];
    int base() const { return K + H; }
};
struct alignas(64) State {
    S x[2 * MaxBits];
    I m[MaxMsg];
    S row[10 * 16];
};
template <int Z> struct WordType {
    static constexpr uint64_t value = 0;
};
template <> struct WordType<32> {
    static constexpr uint32_t value = 0;
};
template <int Z> QC_LOW_FN W rot(W v, int s) {
    using Word = decltype(+WordType<Z>::value);
    Word x = Word(v);
    return Word((x >> s) | (x << ((-s) & (Z - 1))));
}
template <int Z> inline W check(const Plan &p, const W *x, int r) {
    W v = 0;
    for (int j = p.off[r]; j < p.off[r + 1]; ++j) {
        auto e = p.edge[j];
        v ^= rot<Z>(x[e.c], e.s);
    }
    return v;
}
template <int Z> inline W chain(const Plan &p, W *x) {
    for (int r = 0; r < p.C; ++r) {
        x[p.base() + r] = 0;
        x[p.base() + r] = check<Z>(p, x, r);
    }
    return check<Z>(p, x, p.C);
}
template <int Z> inline bool inverse(Plan &p) {
    W x[MaxCols] = {};
    x[p.K] = 1;
    W response = chain<Z>(p, x), inv = 1;
    // Response bits have reversed exponents. For odd weight F, F^Z = 1.
    for (int j = 0; j < Z; ++j) {
        if (j == Z - 1)
            p.taps = inv;
        W v = 0;
        for (W a = response; a; a &= a - 1)
            v ^= rot<Z>(inv, first_set64(a));
        inv = v;
    }
    return inv == 1;
}
// Only the internal graph constructors supply these descriptors.
inline bool prepare(Plan &p, int n, int k, const U *spec) {
    if (n < 512 || n > 2048 || k < 64 || k > 768 || 8 * k < n || 8 * k > 3 * n)
        return false;
    p.n = n;
    p.k = k;
    p.K = *spec++;
    p.H = *spec++;
    p.C = *spec++;
    p.z = *spec++;
    int maxrows = *spec++, z = p.z;
    if ((z != 32 && z != 64) || k > p.K * z || p.K < 2 || p.K > 22 || p.H < 1 || p.C < 1)
        return false;
    p.R = (n - k + z - 1) / z + p.H;
    if (p.R < p.C + p.H)
        p.R = p.C + p.H;
    p.N = p.K + p.R;
    if (p.N > MaxCols || p.N * z > MaxBits || p.N * p.K * z > MaxCols * 22 * 32 || p.R > maxrows)
        return false;
    p.E = 0;
    for (int r = 0; r < p.R; ++r) {
        p.off[r] = p.E;
        int d = *spec++;
        if (d < 3 || d > 5 || p.E + d > MaxEdges)
            return false;
        bool seen[MaxCols] = {};
        int pivot = r < p.C ? p.base() + r : r == p.C ? -1 : r < p.C + p.H ? p.K + r - p.C : p.K + r;
        bool found = pivot < 0;
        for (int j = 0; j < d; ++j) {
            int c = *spec++, s = *spec++ % z;
            if (c >= p.N || seen[c])
                return false;
            if (c == pivot)
                found = !s;
            else if (r < p.C && c >= p.base() + r)
                return false;
            else if (r > p.C && r < p.C + p.H && c >= p.K)
                return false;
            else if (r >= p.C && c >= p.base() + p.C)
                return false;
            p.rotation[c] = s;
            seen[c] = true;
            p.edge[p.E++] = {U(c), U(s), 0};
        }
        if (!found)
            return false;
    }
    if (p.E * z > MaxMsg)
        return false;
    p.off[p.R] = p.E;
    for (int i = 0; i < p.E; ++i) {
        auto &e = p.edge[i];
        e.src = 2 * z * e.c + ((e.s - p.rotation[e.c]) & (z - 1));
        p.rotation[e.c] = e.s;
    }
    return z == 32 ? inverse<32>(p) : inverse<64>(p);
}
template <int Z> inline void encodeFull(const Plan &p, W *x) {
    x[p.K] = 0;
    for (int j = 1; j < p.H; ++j) {
        x[p.K + j] = 0;
        x[p.K + j] = check<Z>(p, x, p.C + j);
    }
    W rhs = chain<Z>(p, x), root = 0;
    for (W a = p.taps; a; a &= a - 1)
        root ^= rot<Z>(rhs, first_set64(a));
    x[p.K] = root;
    chain<Z>(p, x);
    for (int r = p.C + p.H; r < p.R; ++r) {
        x[p.K + r] = 0;
        x[p.K + r] = check<Z>(p, x, r);
    }
}
inline W lowMask(int k) {
    return ~W(0) >> (63 - ((k - 1) & 63));
}
inline void unpack(const Plan &p, const U *msg, W *x) {
    for (int i = 0; i < p.K; ++i) {
        int b = p.k - i * p.z;
        x[i] = 0;
        if (b > 0) {
            int size = b < p.z ? b : p.z;
            __builtin_memcpy(x + i, msg + i * (p.z / 8), (size + 7) / 8);
            x[i] &= lowMask(size);
        }
    }
}
inline void payload(const Plan &p, const W *x, U *out) {
    for (int i = 0; i < p.K && i * p.z < p.k; ++i) {
        int b = p.k - i * p.z;
        __builtin_memcpy(out + i * (p.z / 8), x + i, ((b < p.z ? b : p.z) + 7) / 8);
    }
    if (p.k & 7)
        out[p.k / 8] &= U(lowMask(p.k & 7));
}
template <int Z> QC_LOW_KERNEL void encodeZ(const Plan &p, const U *msg, U *out) {
    W x[MaxCols];
    unpack(p, msg, x);
    encodeFull<Z>(p, x);
    payload(p, x, out);
    int i = p.k;
    for (int c = p.base(); i < p.n; ++c, i += Z) {
        if (i + Z + 7 <= p.n && Z == 32) {
            int shift = i & 7;
            W v = x[c] << shift;
            if (shift) {
                v |= out[i / 8];
                out[i / 8 + 4] = U(v >> 32);
            }
            __builtin_memcpy(out + i / 8, &v, 4);
        } else {
            int size = std::min(Z, p.n - i);
            W v = x[c] & lowMask(size);
            if (!(i & 7))
                __builtin_memcpy(out + i / 8, &v, (size + 7) / 8);
            else {
                out[i / 8] |= U(v << (i & 7));
                v >>= 8 - (i & 7);
                __builtin_memcpy(out + i / 8 + 1, &v, (size + (i & 7) - 1) / 8);
            }
        }
    }
}
inline void encode(const Plan &p, const U *msg, U *out) {
    if (p.z == 32)
        encodeZ<32>(p, msg, out);
    else
        encodeZ<64>(p, msg, out);
}
template <int Z> QC_LOW_KERNEL void reset(const Plan &p, State &a, const I *y, int gain) {
    __builtin_memset(a.m, 0, p.E * Z);
    for (int c = 0; c < p.N; ++c) {
        S *x = a.x + 2 * c * Z;
        int start = c < p.K ? c * Z : c < p.base() ? p.n : p.k + (c - p.base()) * Z;
        int end = c < p.K ? p.k : p.n;
        if (start + Z <= end) {
            for (int i = 0; i < Z; i += L) {
                T v = widen(y + start + i) * fill(gain);
                put(x + i, (v + fill(16) + (v >> 15)) >> 5);
            }
        } else {
            for (int i = 0; i < Z; ++i) {
                if (start + i < end) {
                    int v = y[start + i] * gain;
                    x[i] = S((v + 16 + (v >> 15)) >> 5);
                } else
                    x[i] = c < p.K ? 8192 : 0;
            }
        }
        __builtin_memcpy(x + Z, x, 2 * Z);
        for (int i = 0; i < Z; i += L)
            put(x + i, get(x + i + p.rotation[c]));
        __builtin_memcpy(x + Z, x, 2 * Z);
    }
}
template <int Z, int D> QC_LOW_FN void row(const Edge *e, State &a, I *m) {
    for (int i = 0; i < Z; i += L) {
        T sg = fill(0), sum = fill(0), u[D], cost[D], previous[D];
        for (int j = 0; j < D; ++j) {
            previous[j] = widen(m + j * Z + i);
            u[j] = get(a.x + e[j].src + i) - previous[j];
            cost[j] = table(lut, mn(abs16(u[j]), fill(63)));
            sg ^= u[j];
            sum += cost[j];
        }
        for (int j = 0; j < D; ++j) {
            T y = message(inv(sum - cost[j]), sg ^ u[j], previous[j]);
            pack(m + j * Z + i, y);
            put(a.x + 2 * Z * e[j].c + i, u[j] + y);
        }
    }
    for (int j = 0; j < D; ++j) {
        S *x = a.x + 2 * Z * e[j].c;
        __builtin_memcpy(x + Z, x, 2 * Z);
    }
}
template <int Z> QC_LOW_KERNEL void sweep(const Plan &p, State &a) {
    for (int r = 0; r < p.R; ++r) {
        int b = p.off[r], d = p.off[r + 1] - b;
        auto e = p.edge + b;
        I *m = a.m + b * Z;
        if (d == 4)
            row<Z, 4>(e, a, m);
        else if (d == 3)
            row<Z, 3>(e, a, m);
        else
            row<Z, 5>(e, a, m);
    }
}
template <int Z> QC_LOW_KERNEL void hard(const Plan &p, const State &a, W *x) {
    for (int c = 0; c < p.base() + p.C; ++c) {
        W h = 0;
        for (int i = 0; i < Z; i += L) {
            T v = get(a.x + 2 * c * Z + i);
#if BOBCAT_FEC_TU_ISA == 3
            W b = _mm512_movepi16_mask((__m512i)v);
#elif BOBCAT_FEC_TU_ISA == 2
            auto vv = (__m256i)v;
            W b = unsigned(_mm_movemask_epi8(_mm_packs_epi16(_mm256_castsi256_si128(vv),
                                                              _mm256_extracti128_si256(vv, 1))));
#elif BOBCAT_FEC_TU_ISA == 1
            W b = unsigned(_mm_movemask_epi8(_mm_packs_epi16((__m128i)v, _mm_setzero_si128())));
#elif BOBCAT_FEC_TU_ISA == 4
            uint16x8_t weights = {1, 2, 4, 8, 16, 32, 64, 128};
            W b = vaddvq_u16(vandq_u16(vcltq_s16((int16x8_t)v, vdupq_n_s16(0)), weights));
#elif BOBCAT_FEC_TU_ISA == 5
            W b = unsigned(wasm_i16x8_bitmask((v128_t)v));
#else
            W b = v < 0;
#endif
            h |= b << i;
        }
        x[c] = rot<Z>(h, (-p.rotation[c]) & (Z - 1));
    }
}
template <int Z> inline bool bp(const Plan &p, State &a, const I *y, U *out, int gain, int limit) {
    W x[MaxCols];
    reset<Z>(p, a, y, gain);
    for (int i = 1; i <= limit; ++i) {
        sweep<Z>(p, a);
        if (i % 3 && i < limit)
            continue;
        hard<Z>(p, a, x);
        int r = 0;
        while (r < p.C + p.H && !check<Z>(p, x, r))
            ++r;
        if (r == p.C + p.H) {
            payload(p, x, out);
            return true;
        }
    }
    return false;
}
} // namespace
} // namespace sparse
