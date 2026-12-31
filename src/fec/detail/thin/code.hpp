// SPDX-License-Identifier: BSD-3-Clause
// The codec is single-threaded. No allocation or floating point in the codec.
#pragma once
namespace dense {
using U = uint64_t;
using B = uint8_t;
using S = int16_t;
using I = int8_t;
using Id = uint16_t;
using std::max;
using std::memcpy;
using std::memset;
using std::min;
using Seed = uint16_t;
struct Shape {
    int n, p, z, bound;
    const B *graph;
    const Seed *inverse;
    U polynomial[4];
    int k() const { return n - p; }
};
#include "design.inc"
inline int bit(const B *d, int i) { return (d[i >> 3] >> (i & 7)) & 1; }
inline U one(int i) { return U(1) << (i & 63); }
inline void flip(B *d, int i) { d[i >> 3] ^= B(1u << (i & 7)); }
inline int mag(int v) { return v < 0 ? -v : v; }
template <int W> struct Col {
    U u[W];
    void clear() {
        for (int i = 0; i < W; ++i) {
            U z = 0;
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(z));
#endif
            u[i] = z;
        }
    }
    void assign(const Col &y) {
        for (int i = 0; i < W; ++i) {
            U v = y.u[i];
#if defined(__GNUC__) && !defined(__clang__)
            asm("" : "+r"(v));
#endif
            u[i] = v;
        }
    }
    bool test(int i) const { return (u[i >> 6] & one(i)) != 0; }
    void toggle(int i) { u[i >> 6] ^= one(i); }
    bool zero() const {
        U v = 0;
        for (U x : u)
            v |= x;
        return v == 0;
    }
    __attribute__((always_inline)) int count() const {
        U sum = 0;
        for (U value : u) {
            value -= (value >> 1) & 0x5555555555555555ULL;
            value = (value & 0x3333333333333333ULL) + ((value >> 2) & 0x3333333333333333ULL);
            sum += (value + (value >> 4)) & 0x0f0f0f0f0f0f0f0fULL;
        }
        if constexpr (W == 4) {
            sum = (sum + (sum >> 8)) & 0x00ff00ff00ff00ffULL;
            return int((sum * 0x0001000100010001ULL) >> 48);
        } else
            return int((sum * 0x0101010101010101ULL) >> 56);
    }
    __attribute__((always_inline)) inline Col &operator^=(const Col &y) {
        for (int i = 0; i < W; ++i)
            u[i] ^= y.u[i];
        return *this;
    }
    Col operator^(const Col &y) const {
        Col x{};
        for (int i = 0; i < W; ++i)
            x.u[i] = u[i] ^ y.u[i];
        return x;
    }
    Col operator&(const Col &y) const {
        Col x{};
        for (int i = 0; i < W; ++i)
            x.u[i] = u[i] & y.u[i];
        return x;
    }
    int first() const {
        for (int i = 0; i < W; ++i)
            if (u[i])
                return 64 * i + first_set64(u[i]);
        return -1;
    }
    template <class F> __attribute__((always_inline)) inline void each(F f) const {
        for (int j = 0; j < W; ++j)
            for (U x = u[j]; x; x &= x - 1)
                f(j * 64 + first_set64(x));
    }
};
inline U rotate(U v, int i, int z) { return ((v << i) | (v >> ((z - i) & 63))) & (~U(0) >> (64 - z)); }
#include "high.hpp"
template <int W> struct Code {
    using C = Col<W>;
    const Shape &s;
    bool qc;
    C *cache;
    // A QC orbit is stored once. Rotate all Z-bit subwords together.
    C column(int i) const {
        if (!qc)
            return cache[i];
        constexpr int z = 4 * W;
        C v = cache[i / z];
        int left = i & (z - 1);
        constexpr U lanes = ~U(0) / ((U(1) << z) - 1);
        U lo = lanes * ((U(1) << left) - 1);
        for (U &x : v.u)
            x = ((x << left) & ~lo) | ((x >> (z - left)) & lo);
        return v;
    }
    template <class F> void columns_buf(C *tmp, F emit) const {
        int k = s.k(), p = s.p, z = s.z;
        C &v = tmp[0];
        if (qc) {
            const B *a = s.graph;
            for (int b = 0; b < s.n; b += z) {
                int d = *a++;
                for (int i = 0; i < z; ++i) {
                    v.clear();
                    for (int j = 0; j < d; ++j)
                        v.toggle((a[j] & -z) + ((a[j] + i) & (z - 1)));
                    emit(b + i, v);
                }
                a += d;
            }
        } else {
            if (s.bound == -1) {
                v.clear();
                high_columns(s.n, p, [&](int i, U w) {
                    v.u[0] = w;
                    emit(i, v);
                });
                return;
            }
            C &reg = tmp[1], &poly = tmp[2];
            reg.clear();
            for (int i = 0; i < W; ++i) {
                U pw = s.polynomial[i];
#if defined(__GNUC__) && !defined(__clang__)
                asm("" : "+r"(pw));
#endif
                poly.u[i] = pw;
            }
            int m = p - (p != 8);
            reg.toggle(0);
            for (int j = 0; j < s.n - (p != 8); ++j) {
                v.assign(reg);
                if (p != 8)
                    v.toggle(m);
                emit(j < m ? k + j : j - m, v);
                bool reduce = reg.test(m - 1);
                for (int i = W - 1; i >= 0; --i)
                    reg.u[i] = (reg.u[i] << 1) | (i ? reg.u[i - 1] >> 63 : 0);
                if (reduce) {
                    if (m < W * 64)
                        reg.toggle(m);
                    reg ^= poly;
                }
            }
            if (p != 8) {
                v.clear();
                v.toggle(m);
                emit(s.n - 1, v);
            }
        }
    }
    template <class F> void columns(F emit) const {
        C tmp[3];
        columns_buf(tmp, emit);
    }
    void prepare() const {
        if (!cache)
            return;
        if (!qc) {
            columns([&](int i, C v) { cache[i] = v; });
            return;
        }
        auto a = s.graph;
        for (int b = 0; b < s.n / s.z; ++b) {
            C v{};
            for (int d = *a++; d--;)
                v.toggle(*a++);
            cache[b] = v;
        }
    }
    void syndrome_buf(C &out, C *tmp, const B *word, bool data = false) const {
        out.clear();
        int n = data ? s.k() : s.n;
        if (qc) {
            const B *a = s.graph;
            int z = s.z;
            for (int b = 0; b < n; b += z) {
                U v = 0;
                if (z < 8)
                    v = (word[b / 8] >> (b & 7)) & 15;
                else
                    memcpy(&v, word + b / 8, z / 8);
                for (int d = *a++; d--;) {
                    int r = *a++;
                    out.u[r / 64] ^= rotate(v, r & (z - 1), z) << ((r & 63) & -z);
                }
            }
        } else if (cache) {
            for (int j = 0; j < n; j += 8) {
                for (unsigned x = word[j / 8]; x; x &= x - 1)
                    out ^= cache[j + first_set64(x)];
            }
        } else
            columns_buf(tmp, [&](int i, const C &v) {
                if (i < n && bit(word, i))
                    out ^= v;
            });
    }
    C syndrome(const B *word, bool data = false) const {
        C out, tmp[3];
        syndrome_buf(out, tmp, word, data);
        return out;
    }
    void encode(const B *msg, B *word) const {
        int k = s.k(), p = s.p, z = s.z;
        if (msg != word)
            memcpy(word, msg, k / 8);
        C syn = syndrome(msg, true), par{};
        if (!qc) {
            par = syn;
            if (s.bound != -1 && p != 8 && ((syn.count() - int(syn.test(p - 1))) & 1))
                par.toggle(p - 1);
        } else {
            syn.each([&](int i) {
                for (int j = 0; j < p; j += z) {
                    U v = s.inverse[(i / z) * (p / z) + j / z];
                    par.u[j / 64] ^= rotate(v, i & (z - 1), z) << (j & 63);
                }
            });
        }
        memcpy(word + k / 8, &par, p / 8);
    }
};
} // namespace dense
