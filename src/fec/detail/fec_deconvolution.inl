/*
 * Bobcat (BOBCAT_1.0) — Two-Leg GF(2) Unit-Triangular Deconvolution & Half-Rate Wire Cache
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Included strictly inside `namespace fast_u8` within each isolated ISA TU (`0` `.text` COMDATs).
 * Two odd generators define two unit-triangular systems over GF(2). At each unpinned message
 * tick, the stronger non-punctured observation selects the bit after cancelling earlier inputs;
 * on equal reliability, 1 is selected only when both equations require 1.
 */

struct HalfRateMap {
    PlaceOnWire at[530]{};
#if O14A_ZEN
    int index[2][512]{};
    U16 live[2][32]{};
    U16 last[3]{};
#endif
    consteval explicit HalfRateMap(int n) {
        const wire::Format c(n, n / 2);
        c.puncture_masks([&](int t, int j, unsigned omit) {
            at[t] = {U16(c.wire(j)), U8(omit), 0};
#if O14A_ZEN
            if (t >= c.k) return;
            for (int leg = 0; leg < 2; ++leg) {
                if (omit & (1u << leg)) continue;
                int w = c.wire(j++);
                // Gather reads four bytes; patch the final three positions separately.
                if (w > n - 4) last[w - (n - 3)] = U16(1 + leg * 512 + t);
                else {
                    live[leg][t / 16] |= U16(1u << (t % 16));
                    index[leg][t] = w;
                }
            }
#endif
        });
    }
};

// Cache physical wire addresses for standard dyadic half-rate blocks.
inline const HalfRateMap *half_rate_map(const wire::Format &c) noexcept {
    if (c.n != 2 * c.k || c.stride_s == 1) return nullptr;
    static constexpr HalfRateMap maps[] = {
        HalfRateMap(128), HalfRateMap(256), HalfRateMap(512), HalfRateMap(1024)
    };
    switch (c.n) {
    case 128: return &maps[0];
    case 256: return &maps[1];
    case 512: return &maps[2];
    case 1024: return &maps[3];
    default: return nullptr;
    }
}

struct CheckBytes {
    U8 rem[8][256]{};
    U8 reversed[256]{};
    consteval CheckBytes() {
        for (int x = 0; x < 256; ++x) {
            for (int i = 0; i < 8; ++i) reversed[x] |= U8(((x >> i) & 1) << (7 - i));
            for (int r = 1; r <= 7; ++r) {
                unsigned a = 0;
                for (int i = 7; i >= 0; --i) {
                    unsigned top = ((a >> (r - 1)) ^ (x >> i)) & 1u;
                    a = ((a << 1) ^ (top * wire::formula::polynomial(r))) & ((1u << r) - 1);
                }
                rem[r][x] = U8(a);
            }
        }
    }
};
inline constexpr CheckBytes check_bytes{};

template <bool Strict>
__attribute__((always_inline)) static inline int leg_vote_fast(
    int n_bits, int stride_s, unsigned g0, unsigned g1,
    PlaceOnWire a, const I8 * __restrict__ rx,
    unsigned state, bool &bad) noexcept {
    const int j    = static_cast<int>(a.wire0);
    const unsigned om = a.omitted;
    const unsigned w0 = state << 1u;
    if (om == 2u) {
        const int x = static_cast<int>(rx[j]);
        if constexpr (Strict) bad = (x == 0);
        return kParity12U8.p[w0 & g0] ? -x : x;
    }
    if (om == 1u) {
        const int y = static_cast<int>(rx[j]);
        if constexpr (Strict) bad = (y == 0);
        return kParity12U8.p[w0 & g1] ? -y : y;
    }
    if (om == 3u) {
        if constexpr (Strict) bad = false;
        return 0;
    }
    int next = j + stride_s;
    if (next >= n_bits) next -= n_bits;
    const int x = static_cast<int>(rx[j]);
    const int y = static_cast<int>(rx[next]);
    const int p = kParity12U8.p[w0 & g0] ? -x : x;
    const int q = kParity12U8.p[w0 & g1] ? -y : y;
    if constexpr (Strict) {
        bad = (x == 0) || (y == 0) || ((p * q) < 0);
    }
    return p + q;
}

template<bool Strict>
BOBCAT_FEC_SCALAR_FN static bool invert_two(const wire::Format &c, const PlaceOnWire * __restrict__ at,
                                            const I8 * __restrict__ rx, U64 * __restrict__ message) noexcept {
    const int n_bits      = c.n;
    const int stride_s    = c.stride_s;
    const int k_bits      = c.k;
    const int len         = c.length();
    const int rows        = c.rows();
    const int r_bits      = c.r;
    const unsigned g0     = c.g.g[0];
    const unsigned g1     = c.g.g[1];
    const unsigned mask   = (1u << c.v) - 1u;
    const U8 * __restrict__ rem_r = check_bytes.rem[r_bits];
    unsigned state = 0u, crc = 0u;
    bool bad = false;
    int t = 0;
    for (; t + 8 <= k_bits; t += 8) {
        unsigned word = 0u;
#if defined(__clang__)
        #pragma clang loop unroll(full)
#endif
        for (int j = 0; j < 8; ++j) {
            const int v = leg_vote_fast<Strict>(n_bits, stride_s, g0, g1, at[t + j], rx, state, bad);
            if constexpr (Strict) {
                if (bad) return false;
            }
            const unsigned b = static_cast<unsigned>(v < 0);
            word |= b << j;
            state = ((state << 1u) | b) & mask;
        }
        if (!(t & 63)) message[t >> 6] = 0ULL;
        message[t >> 6] |= U64(word) << (t & 63);
        crc = rem_r[check_bytes.reversed[word] ^ (crc << (8 - r_bits))];
    }
    if (t < k_bits) {
        const int width = k_bits - t;
        unsigned word = 0u;
        for (int j = 0; j < width; ++j) {
            const int v = leg_vote_fast<Strict>(n_bits, stride_s, g0, g1, at[t + j], rx, state, bad);
            if constexpr (Strict) {
                if (bad) return false;
            }
            const unsigned b = static_cast<unsigned>(v < 0);
            word |= b << j;
            state = ((state << 1u) | b) & mask;
        }
        if (!(t & 63)) message[t >> 6] = 0ULL;
        message[t >> 6] |= U64(word) << (t & 63);
        if (r_bits > 0) {
            const unsigned poly   = c.polynomial();
            const unsigned r_mask = (1u << r_bits) - 1u;
            for (int j = 0; j < width; ++j) {
                const unsigned top = ((crc >> (r_bits - 1)) ^ (word >> j)) & 1u;
                crc = ((crc << 1u) ^ (top * poly)) & r_mask;
            }
        }
    }
    for (int ti = k_bits; ti < len; ++ti) {
        const unsigned b = (ti < rows) ? ((crc >> (rows - 1 - ti)) & 1u) : 0u;
        const int v = leg_vote_fast<Strict>(n_bits, stride_s, g0, g1, at[ti], rx, state, bad);
        if constexpr (Strict) {
            if (bad) return false;
        }
        if (b ? (v > 0) : (v < 0)) return false;
        state = ((state << 1u) | b) & mask;
    }
    return true;
}

#if O14A_ZEN
struct ByteInverse {
    U16 projection[2048]{};
    U8 difference[256]{};
    U8 response[256][16]{};

    consteval ByteInverse() {
        constexpr auto g = wire::formula::generators(11, 2);
        for (int s = 0; s < 2048; ++s) {
            for (int i = 0; i < 8; ++i) {
                unsigned w = unsigned(s) << (i + 1);
                projection[s] |= U16(kParity12U8.p[w & g.g[0]] << i);
                projection[s] |= U16(kParity12U8.p[w & (g.g[0] ^ g.g[1])] << (i + 8));
            }
        }
        for (int v = 0; v < 256; ++v) {
            int s = 0;
            for (int i = 0; i < 8; ++i) {
                s = s * 2 + ((v >> i) & 1);
                difference[v] |= U8(kParity12U8.p[s & (g.g[0] ^ g.g[1])] << i);
            }
        }
        for (int m = 0; m < 256; ++m) {
            for (int x = 0; x < 16; ++x) {
                int s = 0;
                for (int i = 0; i < 8; ++i) {
                    int b = ((x >> i) ^ kParity12U8.p[(2 * s) & g.g[(m >> i) & 1]]) & 1;
                    s = s * 2 + b;
                    response[m][x] |= U8(b << i);
                }
            }
        }
    }
};
inline constexpr ByteInverse inverse{};

// All cached layouts have v=11, m=2, and k divisible by 64. If tied
// observations disagree after cancellation, defer to the per-tick tie rule.
__attribute__((noinline)) inline bool invert_bytes(const wire::Format &c, const HalfRateMap &layout,
                                                   const I8 *rx, U64 *u) noexcept {
    alignas(16) I8 obs[1024];
    for (int leg = 0; leg < 2; ++leg) {
        for (int j = 0; j < c.k; j += 16) {
            auto index = _mm512_loadu_si512(layout.index[leg] + j);
            auto values = _mm512_mask_i32gather_epi32(_mm512_setzero_si512(), layout.live[leg][j / 16],
                                                      index, rx, 1);
            _mm_store_si128(reinterpret_cast<__m128i *>(obs + 512 * leg + j), _mm512_cvtepi32_epi8(values));
        }
    }
    for (int j = 0; j < 3; ++j) {
        if (layout.last[j]) obs[layout.last[j] - 1] = rx[c.n - 3 + j];
    }
    unsigned state = 0, crc = 0;
    for (int j = 0; j < c.k; j += 64) {
        auto a = _mm512_loadu_si512(obs + j);
        auto b = _mm512_loadu_si512(obs + 512 + j);
        auto x = _mm512_abs_epi8(a), y = _mm512_abs_epi8(b);
        if (_mm512_cmpeq_epi8_mask(_mm512_max_epu8(x, y), _mm512_setzero_si512())) return false;
        U64 sel = _mm512_cmplt_epu8_mask(x, y);
        U64 signs = _mm512_movepi8_mask(_mm512_mask_blend_epi8(sel, a, b));
        U64 ties = _mm512_cmpeq_epi8_mask(x, y);
        U64 diff = _mm512_movepi8_mask(_mm512_xor_si512(a, b));
        U64 word = 0;
        for (int i = 0; i < 64; i += 8) {
            unsigned p = inverse.projection[state];
            unsigned m = U8(sel >> i);
            unsigned v = U8((signs >> i) ^ p ^ ((p >> 8) & m));
            unsigned z = U8(inverse.response[m][v & 15] ^ (inverse.response[m >> 4][v >> 4] << 4));
            if ((((p >> 8) ^ inverse.difference[z] ^ (diff >> i)) & U8(ties >> i)) != 0) return false;
            word |= U64(z) << i;
            unsigned rev = check_bytes.reversed[z];
            state = ((state & 7) << 8) | rev;
            crc = check_bytes.rem[c.r][rev ^ (crc << (8 - c.r))];
        }
        u[j / 64] = word;
    }
    bool bad = false;
    for (int t = c.k; t < c.length(); ++t) {
        unsigned b = t < c.rows() ? (crc >> (c.rows() - 1 - t)) & 1u : 0u;
        int v = leg_vote_fast<false>(c.n, c.stride_s, c.g.g[0], c.g.g[1], layout.at[t], rx, state, bad);
        if (b ? v > 0 : v < 0) return false;
        state = ((state << 1) | b) & 2047;
    }
    return true;
}
#endif
