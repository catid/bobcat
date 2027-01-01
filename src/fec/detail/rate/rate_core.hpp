// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "simd.hpp"
namespace rate_core {
using namespace rate_simd;
using namespace rate_simd::phi;
using H = uint16_t;
constexpr int C = 72, R = 32, E = 256, D = 32, N = 2304, M = 8192;
inline int low(int x, int y) { return x < y ? x : y; }
inline int mag(int v) { return v < 0 ? -v : v; }
inline W mask(int z) { return ~W(0) >> (64 - z); }
inline W rot(W x, int s, int z) { return ((x >> s) | (x << ((z - s) & (z - 1)))) & mask(z); }
inline bool bit(const U *p, int i) { return (p[i / 8] >> (i % 8)) & 1; }
inline void flip(U *p, int i) { p[i / 8] ^= U(1 << (i % 8)); }
struct Edge {
    U c, s;
    H src;
};
struct Plan {
    int n, k, z, K, P, h;
    H row[R + 1];
    Edge e[E];
    U rotation[C];
    W inverse;
    int nr() const { return P + h; }
    int nc() const { return K + nr(); }
    int root() const { return K + P - (h == 0); }
    int end() const { return root() - K; }
    int at(int i) const { return i < k ? i : K * z + (i - k) * (P * z) / (n - k); }
    W check(int r, const W *x) const {
        W v = 0;
        for (int j = row[r]; j < row[r + 1]; ++j)
            v ^= rot(x[e[j].c], e[j].s, z);
        return v;
    }
    W chain(W *x) const {
        for (int r = 0; r < end(); ++r) {
            x[K + r] = 0;
            x[K + r] = check(r, x);
        }
        return check(end(), x);
    }
    // Each row uses a column at most once. Relative reads are at or
    // ahead of the destination, so narrow lanes cannot clobber a later read.
    bool prepare() {
        if (n < 512 || n > 2048 || k <= 0 || k > 1792 || k >= n ||
            (z != 8 && z != 16 && z != 32 && z != 64) || K <= 0 || K > C || P < 1 || P > R || h < 0 ||
            h > R || nr() > R || nc() > C || nc() * z > N || k > K * z || n - k > P * z || row[0] ||
            row[nr()] > E || row[nr()] * z > M)
            return false;
        U degree[C]{};
        for (int r = 0; r < nr(); ++r) {
            if (row[r + 1] > E || row[r + 1] <= row[r] || row[r + 1] - row[r] > D)
                return false;
            bool pivot = false;
            for (int j = row[r]; j < row[r + 1]; ++j) {
                int c = e[j].c, s = e[j].s;
                if (c >= nc() || s >= z)
                    return false;
                for (int a = row[r]; a < j; ++a)
                    if (c == e[a].c)
                        return false;
                if (c == K + r && !s)
                    pivot = true;
                if (r < end() && c > K + r && c < root())
                    return false;
                if (r > end() && c >= K && c != K + r)
                    return false;
                rotation[c] = s;
                ++degree[c];
            }
            if (r != end() && !pivot)
                return false;
        }
        for (int c = 0; c < nc(); ++c)
            if (!degree[c])
                return false;
        for (int j = 0; j < row[nr()]; ++j) {
            Edge &a = e[j];
            a.src = 2 * z * a.c + ((a.s + z - rotation[a.c]) & (z - 1));
            rotation[a.c] = a.s;
        }
        // For a power of two lift, F^Z=1 iff F has odd weight.
        W x[C]{};
        x[root()] = 1;
        W f = chain(x);
        if (!__builtin_parityll(f))
            return false;
        inverse = 1;
        for (int i = 1; i < z; ++i) {
            W v = 0;
            for (W a = f; a; a &= a - 1)
                v ^= rot(inverse, (-first_set64(a)) & (z - 1), z);
            inverse = v;
        }
        return true;
    }
    void codeword(const U *in, W *x) const {
        __builtin_memset(x, 0, nc() * sizeof(W));
        for (int c = 0; c < K && c * z < k; ++c) {
            int b = low(k - c * z, z);
            __builtin_memcpy(x + c, in + c * (z / 8), (b + 7) / 8);
            x[c] &= mask(b);
        }
        for (int i = end() + 1; i < nr(); ++i)
            x[K + i] = check(i, x);
        W y = chain(x), u = 0;
        for (W a = inverse; a; a &= a - 1)
            u ^= rot(y, (-first_set64(a)) & (z - 1), z);
        x[root()] = u;
        chain(x);
    }
};
inline void payload(const Plan &g, const W *x, U *dst) {
    for (int c = 0; c * g.z < g.k; ++c) {
        int b = low(g.k - c * g.z, g.z);
        W v = x[c] & mask(b);
        __builtin_memcpy(dst + c * (g.z / 8), &v, (b + 7) / 8);
    }
}
QC_RATE_KERNEL void encode(const Plan &g, const U *in, U *dst) {
    W x[C];
    g.codeword(in, x);
    payload(g, x, dst);
    if (!(g.k & 7) && g.P * g.z == g.n - g.k) {
        for (int i = 0; i < g.P; ++i)
            __builtin_memcpy(dst + g.k / 8 + i * (g.z / 8), x + g.K + i, g.z / 8);
    } else {
        __builtin_memset(dst + (g.k + 7) / 8, 0, (g.n + 7) / 8 - (g.k + 7) / 8);
        for (int i = g.k; i < g.n; ++i) {
            int v = g.at(i);
            dst[i / 8] |= U(((x[v / g.z] >> (v % g.z)) & 1) << (i % 8));
        }
    }
}
struct alignas(64) BP {
    S x[N * 2];
    I m[M];
    S v[D * 32], cost[D * 32];
};
inline int q4(int a) { return a == -128 ? -127 : a; }
inline int scale(int a, int gain) {
    int v = q4(a) * gain;
    return (v + 16 - (v < 0)) >> 5;
}
#if defined(__GNUC__) && !defined(__clang__)
template <int Z>
__attribute__((noinline, optimize("no-tree-vectorize"))) void init(const Plan &g, BP &a, const I *y,
                                                                   int gain) {
#else
template <int Z> inline void init(const Plan &g, BP &a, const I *y, int gain) {
#endif
    __builtin_memset(a.m, 0, g.row[g.nr()] * Z);
    int i = 0;
    for (int c = 0; c < g.nc(); ++c) {
        S *p = a.x + 2 * c * Z;
        if ((c + 1) * Z <= g.k || (c >= g.K && c < g.K + g.P && g.P * Z == g.n - g.k)) {
            for (int l = 0; l < Z; ++l)
                p[l] = scale(y[i + l], gain);
            i += Z;
        } else {
            for (int l = 0; l < Z; ++l)
                p[l] = c < g.K ? 2048 : 0;
            while (i < g.n && g.at(i) < (c + 1) * Z) {
                p[g.at(i) - c * Z] = scale(y[i], gain);
                ++i;
            }
        }
        __builtin_memcpy(p + Z, p, 2 * Z);
        __builtin_memmove(p, p + g.rotation[c], 2 * Z);
        __builtin_memcpy(p + Z, p, 2 * Z);
    }
}
template <int Z>
#if defined(__GNUC__) && !defined(__clang__) && (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 3)
__attribute__((optimize("no-tree-pre", "no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#endif
QC_RATE_KERNEL void sweep(const Plan &g, BP &a) {
    constexpr int B = Z < L ? Z : L;
    for (int r = 0; r < g.nr(); ++r) {
        int first = g.row[r], d = g.row[r + 1] - first;
        const Edge *links = g.e + first;
#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_FEC_TU_ISA != 3
        if constexpr (Z >= 16)
            phi16::update<false>(a.x, a.m + first * Z, a.v, a.cost, links, d, Z);
        else
#endif
        for (int l = 0; l < Z; l += B) {
            I *m = a.m + first * Z + l;
            T sg = fill(0), sum = fill(0);
            for (int j = 0; j < d; ++j) {
                T v;
                if constexpr (Z >= L)
                    v = get(a.x + links[j].src + l) - widen(m + j * Z);
                else {
#if BOBCAT_FEC_TU_ISA == 3
                    constexpr auto kept = __mmask32((1u << B) - 1);
                    auto samples = _mm512_maskz_loadu_epi16(kept, a.x + links[j].src);
                    auto messages = _mm256_maskz_loadu_epi8(kept, m + j * Z);
                    v = T(_mm512_sub_epi16(samples, _mm512_cvtepi8_epi16(messages)));
#elif BOBCAT_FEC_TU_ISA == 2
                    auto samples =
                        _mm256_zextsi128_si256(_mm_loadu_si128((const __m128i *)(a.x + links[j].src)));
                    auto messages = _mm256_cvtepi8_epi16(_mm_loadl_epi64((const __m128i *)(m + j * Z)));
                    v = T(_mm256_sub_epi16(samples, messages));
#elif BOBCAT_FEC_TU_ISA != 0
                    T z{};
                    Half b{};
                    __builtin_memcpy(&z, a.x + links[j].src, 2 * Z);
                    __builtin_memcpy(&b, m + j * Z, Z);
                    v = z - __builtin_convertvector(b, T);
#endif
                }
                T t = table(lut, mn(abs16(v), fill(63)));
                sg ^= v;
                // After exclusion the inverse is zero for all sums >=1775.
                sum = mn(sum + t, fill(4096));
                put(a.v + j * L, v);
                put(a.cost + j * L, t);
            }
            for (int j = 0; j < d; ++j) {
                T v = get(a.v + j * L), t = get(a.cost + j * L);
                T previous;
                if constexpr (Z >= L)
                    previous = widen(m + j * Z);
                else {
#if BOBCAT_FEC_TU_ISA == 3
                    previous =
                        T(_mm512_cvtepi8_epi16(_mm256_maskz_loadu_epi8(__mmask32((1u << B) - 1), m + j * Z)));
#elif BOBCAT_FEC_TU_ISA == 2
                    previous = T(_mm256_cvtepi8_epi16(_mm_loadl_epi64((const __m128i *)(m + j * Z))));
#elif BOBCAT_FEC_TU_ISA != 0
                    Half b{};
                    __builtin_memcpy(&b, m + j * Z, Z);
                    previous = __builtin_convertvector(b, T);
#endif
                }
                T neg = (sg ^ v) < fill(0) ? fill(-1) : fill(0);
                T w = inv(sum - t);
                w = (previous ^ neg) < neg ? w - (w >> 1) : w;
                T b = (w ^ neg) - neg;
                S *dst = a.x + 2 * Z * links[j].c + l;
                if constexpr (Z >= L) {
                    pack(m + j * Z, b);
                    put(dst, v + b);
                } else {
#if BOBCAT_FEC_TU_ISA == 3
                    constexpr auto kept = __mmask32((1u << B) - 1);
                    _mm512_mask_cvtepi16_storeu_epi8(m + j * Z, kept, (__m512i)b);
                    _mm512_mask_storeu_epi16(dst, kept, (__m512i)(v + b));
#elif BOBCAT_FEC_TU_ISA == 2
                    auto b128 = _mm256_castsi256_si128((__m256i)b);
                    _mm_storel_epi64((__m128i *)(m + j * Z), _mm_packs_epi16(b128, b128));
                    _mm_storeu_si128((__m128i *)dst, _mm256_castsi256_si128((__m256i)(v + b)));
#elif BOBCAT_FEC_TU_ISA != 0
                    Half h = __builtin_convertvector(b, Half);
                    T u = v + b;
                    __builtin_memcpy(m + j * Z, &h, Z);
                    __builtin_memcpy(dst, &u, 2 * Z);
#endif
                }
            }
        }
        for (int j = 0; j < d; ++j) {
            S *p = a.x + 2 * Z * links[j].c;
            __builtin_memcpy(p + Z, p, 2 * Z);
        }
    }
}
template <int Z> QC_RATE_KERNEL void decide(const Plan &g, const BP &a, W *x) {
#if defined(BOBCAT_SVE2) && !defined(__AARCH64EB__)
    if (bobcat_sve2::available()) return bobcat_sve2::decide(a.x, x, g.rotation, g.nc(), Z);
#endif
    for (int c = 0; c < g.nc(); ++c) {
        const S *p = a.x + 2 * Z * c;
        W m = 0;
        for (int l = 0; l < Z; l += L) {
#if BOBCAT_FEC_TU_ISA == 3
            W b = _mm512_movepi16_mask(_mm512_maskz_loadu_epi16(__mmask32(mask(low(Z, 32))), p + l));
#elif BOBCAT_FEC_TU_ISA == 2
            W b;
            if constexpr (Z >= 16) {
                auto vv = (__m256i)get(p + l);
                b = unsigned(_mm_movemask_epi8(
                    _mm_packs_epi16(_mm256_castsi256_si128(vv), _mm256_extracti128_si256(vv, 1))));
            } else {
                b = unsigned(_mm_movemask_epi8(
                        _mm_packs_epi16(_mm_loadu_si128((const __m128i *)(p + l)), _mm_setzero_si128()))) &
                    0xffu;
            }
#elif BOBCAT_FEC_TU_ISA == 1
            W b = unsigned(_mm_movemask_epi8(_mm_packs_epi16((__m128i)get(p + l), _mm_setzero_si128()))) &
                  0xffu;
#elif BOBCAT_FEC_TU_ISA == 4
            static constexpr uint16_t kBit[8] = {1, 2, 4, 8, 16, 32, 64, 128};
            W b = vaddvq_u16(vandq_u16(vcltq_s16((int16x8_t)get(p + l), vdupq_n_s16(0)), vld1q_u16(kBit)));
#elif BOBCAT_FEC_TU_ISA == 0
            W b = p[l] < 0;
#else
            Half h = __builtin_convertvector(get(p + l) >> 15, Half);
            V v{};
            __builtin_memcpy(&v, &h, L);
            W b = bits(v);
#endif
            m |= b << l;
        }
        x[c] = rot(m & mask(Z), (-g.rotation[c]) & (Z - 1), Z);
    }
}
inline int syndrome(const Plan &g, const W *x) {
    int w = 0;
    for (int r = 0; r < g.nr(); ++r)
        w += __builtin_popcountll(g.check(r, x));
    return w;
}
} // namespace rate_core
