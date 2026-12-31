// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once


namespace plotkin_wire {
using W = uint32_t;
using B = uint8_t;
static_assert(std::endian::native == std::endian::little);
constexpr W mask(int d) {
    return d == 32 ? ~0u : (W(1) << d) - 1;
}
inline constexpr W base[] = {
    0xffffffffu, 0xaaaaaaaau, 0xccccccccu, 0xf0f0f0f0u, 0xff00ff00u, 0xffff0000u, 0xfcc0566au, 0x2d872d78u,
    0xb24de8e8u, 0x9699333cu, 0xcaf6a360u, 0xaaaa0000u, 0xcccc0000u, 0xf0f00000u, 0xff000000u, 0x88888888u,
    0x48a0e800u, 0xa8c8e080u, 0x0a882800u, 0x24886000u, 0xd0802080u, 0xc000c000u, 0x80808080u, 0x88008800u,
    0xc0884800u, 0xa000a000u, 0x80008000u, 0x80800000u, 0x88000000u, 0xa0000000u, 0xc0000000u, 0x80000000u,
};
inline constexpr W simple2[] = {1840700269u, 3067833782u},
                   simple3[] = {2595580629u, 2899948390u, 3474865272u};
inline constexpr W bv[] = {0xDC8F0201u,
                           0x53B04202u,
                           0x8F490204u,
                           0x365E0008u,
                           0xEABE8210u,
                           0x7EA2C040u,
                           0xA3D7C280u,
                           0xC1D88300u ^ 0xC03B4220u,
                           0x576FC400u ^ 0xC03B4220u,
                           0xE9838800u ^ 0xC03B4220u,
                           0x8DEE9000u ^ 0xC03B4220u,
                           0xEF946000u ^ 0xC03B4220u};
constexpr const W *rows(int d) {
    return d == 2 ? simple2 : d == 3 ? simple3 : d == 12 ? bv : base;
}
constexpr W form(const W *g, W m) {
    W w = 0;
    while (m) {
        w ^= g[first_set32(m)];
        m &= m - 1;
    }
    return w;
}
// Column-echelon inverse. Each pivot has a distinct lowest set bit.
struct Projection {
    W echelon[32]{}, coeff[32]{};
    W pivots = 0;
    constexpr void build(int d) {
        for (int j = 0; j < d; j++) {
            W w = rows(d)[j], v = 1u << j;
            while (w) {
                int i = first_set32(w);
                if (!echelon[i]) {
                    echelon[i] = w;
                    coeff[i] = v;
                    pivots |= 1u << i;
                    break;
                }
                w ^= echelon[i];
                v ^= coeff[i];
            }
            if (!w)
                __builtin_trap();
        }
    }
    constexpr W solve(W y) const {
        W v = 0;
        while ((y & pivots) != 0) {
            int i = first_set32(y & pivots);
            v ^= coeff[i];
            y ^= echelon[i];
        }
        return v;
    }
};
struct Inverse {
    W nib[8][16]{};
    constexpr Inverse() {
        Projection p;
        p.build(32);
        for (int i = 0; i < 8; i++)
            for (W j = 0; j < 16; j++)
                nib[i][j] = p.solve(j << (4 * i));
    }
    constexpr W operator()(W w) const {
        W v = 0;
        for (int j = 0; j < 8; j++)
            v ^= nib[j][(w >> (4 * j)) & 15];
        return v;
    }
};
inline constexpr Inverse inverse{};
inline W extract(int d, W w) {
    if (d == 2 || d == 3)
        return (w & 3) | ((w >> 1) & (d == 3 ? 4u : 0u));
    if (d == 12)
        return (w & 31) | ((w >> 1) & 224) | ((w >> 2) & 3840);
    return inverse(w);
}
struct Plan {
    int n = 0, k = 0, blocks = 0;
    B dim[64]{}, pos[32]{}, quality[64]{};
    Projection partial{};
};
inline void fold(W *words, int count) {
    for (int h = 1; h < count; h *= 2)
        for (int a = 0; a < count; a += 2 * h)
            for (int j = a; j < a + h; j++)
                words[j + h] ^= words[j];
}
constexpr bool make(Plan &, int n, int k);
void encode(const Plan &, const B *message, B *code);
bool recover(const Plan &, const B *code, B *message);
bool greedy(const Plan &, const int8_t *llr, B *message);
} // namespace plotkin_wire

namespace plotkin_wire {
constexpr int Q = 65536;
constexpr int mul(int a, int b) {
    return int((int64_t(a) * b + 32768) >> 16);
}
constexpr void channels(int *x, int M, int active, int root) {
    for (int i = 0; i < M; i++)
        x[i] = i < active ? root : 0;
    for (int h = M / 2, level = 0; h; h /= 2, level++)
        for (int j = 0; j < M; j += h * 2)
            for (int i = j; i < j + h; i++) {
                int a = x[i], b = x[i + h];
                int z = mul(a, b);
                int curve = -1689 + mul(11171, (a + b - Q) / 2) - 5196 * (level - 2) + (M == 64 ? 4531 : 0);
                int weak = z + mul(mul(z, mul(Q - a, Q - b)), curve);
                if (weak < 0)
                    weak = 0;
                if (weak < a + b - Q)
                    weak = a + b - Q;
                if (weak > a)
                    weak = a;
                if (weak > b)
                    weak = b;
                x[i] = a + b - weak;
                x[i + h] = weak;
            }
}
// Required effective channel information, scaled by 1024.
constexpr int threshold[] = {9,   26,  47,  67,  74,  126, 169, 223, 263, 270, 280, 363, 370, 416, 443, 560,
                             567, 581, 615, 645, 663, 707, 765, 776, 819, 855, 889, 926, 948, 978, 998, 1021};
constexpr B distance[] = {32, 21, 18, 16, 16, 16, 12, 12, 12, 12, 12, 10, 8, 8, 8, 8,
                          6,  6,  6,  6,  6,  4,  4,  4,  4,  4,  2,  2,  2, 2, 2, 1};
// Near rate one, reduce reliance on the 30th increment as the weakest
// channel becomes viable for a 21st bit. The order remains strictly increasing.
constexpr inline int price(int i, int high) {
    return threshold[i] + (i == 20 ? -high : i == 29 ? high + high / 3 : 0);
}
constexpr inline int below(int v, int cap, int high) {
    int lo = 0, hi = cap;
    while (lo < hi) {
        int mid = (hi + lo) / 2;
        if (price(mid, high) < v)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}
// At full length, each component's distance is multiplied by the
// number of copies of its coordinates in the transmitted word. The
// calibrated allocations balance this distance with list survival.
struct Allocation {
    uint16_t k, beam[4];
    B dim[64];
};
inline constexpr Allocation allocation_sets[][7] = {
    {
        {128, {72, 144, 252, 480},
         {31, 22, 20, 6, 15, 4, 2, 1, 12, 1, 1, 0, 1, 0, 0, 0,
          7, 1, 1, 0, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0}},
        {256, {27, 60, 108, 480},
         {31, 29, 29, 20, 27, 15, 13, 2, 25, 11, 8, 1, 6, 1, 0, 0,
          21, 6, 5, 0, 3, 0, 0, 0, 2, 0, 1, 0, 0, 0, 0, 0}},
        {768, {40, 84, 152, 640},
         {32, 32, 32, 31, 32, 31, 32, 30, 32, 32, 31, 29, 31, 27, 26, 11,
          32, 31, 31, 27, 31, 25, 22, 7, 31, 21, 16, 5, 13, 2, 2, 1}},
        {853, {80, 160, 280, 832},
         {32, 32, 32, 32, 32, 31, 31, 31, 32, 32, 32, 31, 32, 31, 29, 19,
          32, 31, 32, 30, 32, 30, 28, 15, 31, 27, 26, 11, 22, 7, 6, 2}},
        {896, {80, 160, 280, 832},
         {32, 32, 32, 31, 32, 32, 31, 31, 32, 32, 32, 31, 32, 31, 31, 24,
          32, 31, 32, 31, 32, 31, 31, 21, 31, 30, 29, 15, 26, 13, 10, 3}},
        {960, {64, 128, 224, 464},
         {32, 32, 32, 32, 32, 32, 32, 31, 32, 32, 32, 32, 32, 31, 32, 29,
          32, 32, 32, 31, 32, 32, 32, 27, 32, 31, 32, 26, 31, 24, 20, 7}},
        {992, {64, 134, 236, 580},
         {32, 32, 32, 32, 32, 32, 32, 31, 32, 32, 32, 32, 32, 32, 32, 30,
          32, 32, 32, 32, 32, 32, 32, 31, 32, 32, 31, 30, 32, 28, 27, 16}},
    },
    {
        {256, {72, 144, 252, 480},
         {31, 30, 27, 18, 26, 14, 11, 1, 24, 9, 6, 0, 5, 0, 0, 0,
          19, 6, 3, 1, 2, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
          14, 2, 2, 0, 2, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0,
          0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
        {512, {24, 51, 120, 480},
         {31, 31, 31, 28, 31, 27, 26, 13, 31, 26, 23, 8, 19, 6, 5, 0,
          30, 21, 17, 5, 14, 2, 1, 0, 10, 2, 0, 0, 1, 0, 1, 0,
          26, 15, 11, 1, 7, 1, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0,
          5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
        {1536, {24, 52, 128, 640},
         {32, 32, 32, 32, 32, 32, 32, 31, 32, 32, 32, 32, 32, 31, 31, 28,
          32, 32, 32, 31, 32, 32, 31, 26, 32, 31, 31, 24, 31, 21, 17, 5,
          32, 32, 32, 31, 32, 31, 31, 22, 32, 31, 30, 19, 28, 15, 11, 2,
          32, 29, 27, 14, 25, 10, 7, 1, 21, 6, 4, 0, 4, 0, 0, 0}},
        {1707, {80, 160, 280, 1024},
         {32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 31, 32, 31, 31, 31,
          32, 32, 32, 32, 32, 31, 32, 30, 32, 32, 32, 28, 31, 28, 26, 13,
          31, 32, 32, 32, 32, 32, 31, 29, 31, 31, 32, 27, 31, 26, 22, 8,
          32, 31, 31, 24, 31, 21, 18, 5, 29, 15, 13, 3, 9, 1, 1, 1}},
        {1792, {80, 160, 280, 832},
         {32, 32, 32, 32, 32, 32, 32, 31, 32, 32, 32, 32, 32, 31, 32, 31,
          32, 32, 32, 32, 32, 32, 32, 31, 32, 32, 32, 31, 31, 30, 28, 19,
          32, 32, 32, 32, 32, 32, 31, 30, 32, 32, 32, 29, 32, 28, 27, 14,
          32, 32, 31, 28, 31, 27, 24, 8, 31, 22, 19, 6, 15, 4, 3, 1}},
        {1920, {64, 128, 224, 352},
         {32, 32, 32, 32, 32, 32, 31, 32, 32, 32, 32, 32, 32, 32, 32, 32,
          32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 31, 31, 26,
          32, 32, 32, 32, 32, 32, 32, 32, 32, 31, 32, 31, 32, 32, 31, 25,
          32, 32, 32, 31, 32, 31, 31, 21, 32, 29, 30, 17, 27, 14, 11, 1}},
        {1984, {64, 128, 224, 464},
         {32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 31,
          32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 31, 30,
          32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 32, 29,
          32, 32, 32, 32, 32, 31, 32, 28, 32, 32, 31, 26, 31, 24, 21, 7}},
    },
};
constexpr const Allocation *allocation(int n, int k) {
    if ((n != 1024 && n != 2048) || 2 * k == n)
        return nullptr;
    for (const auto &row : allocation_sets[n == 2048])
        if (row.k == k)
            return &row;
    return nullptr;
}
constexpr bool make(Plan &p, int n, int k) {
    if (n < 641 || n > 2048 || k < 2 || k > n - 2)
        return false;
    if (p.n == n && p.k == k)
        return true;
    p = {};
    p.n = n;
    p.k = k;
    int M = p.blocks = n <= 1024 ? 32 : 64;
    const int q = n / 32, r = n % 32, m = q + (r != 0);
    int a[64], b[64];
    int rate = (k * Q + n / 2) / n, u = rate - Q / 2;
    int correction = -811 + (M == 64 ? 471 : 0) + mul(1933, u) + mul(24569, mul(u, u));
    // Ease the design channel below rate 1/4, with a smaller change at
    // greater depth. This keeps more weak repetition leaves in the list.
    if (rate < Q / 4)
        correction -= (Q / 4 - rate) * 32 / M;
    int root = rate + mul(correction, mul(rate, Q - rate));
    channels(a, M, q, root);
    if (r)
        channels(b, M, q + 1, root);
    for (int j = 0; j < m; j++)
        a[j] = ((32 - r) * a[j] + (r ? r * b[j] : 0) + 1024) >> 11;
    // Compensate for the sparsely observed half when fewer than two
    // thirds of the mother coordinates are present. Scale to zero at
    // extreme rates and preserve the column-rank cap of the last word.
    int gap = 2 * M * 32 - 3 * n;
    if (gap > 0) {
        int penalty = mul((gap * 42 + M * 16) / (M * 32), 4 * mul(rate, Q - rate));
        for (int j = M / 2; j < m; j++)
            a[j] = a[j] > penalty ? a[j] - penalty : 0;
    }
    if (auto design = allocation(n, k)) {
        for (int j = 0; j < m; j++) {
            p.quality[j] = B((a[j] * 255 + 512) >> 10);
            p.dim[j] = design->dim[j];
        }
        return true;
    }
    // Find first score threshold[d-1]-a[j] reaching rank k.
    int high = rate > 61440 ? (rate - 61440) * 13 / 3072 : 0;
    if (high > 13)
        high = 13;
    int lo = -1025, hi = 1024;
    while (hi - lo > 1) {
        int mid = (lo + hi + 2048) / 2 - 1024, sum = 0;
        for (int j = 0; j < m; j++)
            sum += below(a[j] + mid + 1, j == q ? r : 32, high);
        if (sum < k)
            lo = mid;
        else
            hi = mid;
    }
    int left = k;
    for (int j = 0; j < m; j++) {
        p.quality[j] = B((a[j] * 255 + 512) >> 10);
        p.dim[j] = below(a[j] + hi, j == q ? r : 32, high);
        left -= p.dim[j];
    }
    while (left--) {
        int best = -1, dist = -1;
        for (int j = 0; j < m; j++) {
            int d = p.dim[j];
            if (d < (j == q ? r : 32) && price(d, high) - a[j] == hi && distance[d] > dist) {
                best = j;
                dist = distance[d];
            }
        }
        if (best < 0)
            __builtin_trap();
        ++p.dim[best];
    }
    if (r) {
        p.partial.build(p.dim[q]);
        int at = 0;
        for (int flag = 1; flag >= 0; --flag)
            for (int i = 0; i < 32 && at < r; i++)
                if (int((p.partial.pivots >> i) & 1) == flag)
                    p.pos[at++] = i;
    }
    return true;
}
constexpr Plan half(int n) {
    Plan p{};
    if (!make(p, n, n / 2))
        __builtin_trap();
    return p;
}
[[maybe_unused]] void encode(const Plan &p, const B *msg, B *code) {
    W w[64];
    uint64_t buf = 0;
    int bits = 0, at = 0;
    for (int j = p.blocks - 1; j >= 0; --j) {
        int d = p.dim[j];
        while (bits < d) {
            buf |= uint64_t(msg[at++]) << bits;
            bits += 8;
        }
        w[j] = form(rows(d), W(buf) & mask(d));
        buf >>= d;
        bits -= d;
    }
    fold(w, p.blocks);
    int q = p.n / 32, r = p.n % 32;
    memcpy(code, w, q * 4);
    if (r) {
        W end = 0;
        for (int i = 0; i < r; i++)
            end |= ((w[q] >> p.pos[i]) & 1u) << i;
        memcpy(code + q * 4, &end, (r + 7) / 8);
    }
}
[[maybe_unused]] bool recover(const Plan &p, const B *code, B *msg) {
    W w[64];
    int q = p.n / 32, r = p.n % 32;
    memcpy(w, code, 4 * q);
    if (q < p.blocks)
        memset(w + q, 0, (p.blocks - q) * 4);
    W used = 0;
    if (r) {
        W last = 0;
        memcpy(&last, code + 4 * q, (r + 7) / 8);
        for (int i = 0; i < r; i++) {
            used |= 1u << p.pos[i];
            w[q] |= ((last >> i) & 1u) << p.pos[i];
        }
    }
    fold(w, p.blocks);
    uint64_t buf = 0;
    int bits = 0, at = 0;
    W diff = 0;
    for (int j = q - 1 + (r != 0); j >= 0; --j) {
        int d = p.dim[j];
        W v;
        if (j == q) {
            v = p.partial.solve(w[j]);
            diff |= (form(rows(d), v) ^ w[j]) & used;
        } else if (!d) {
            diff |= w[j];
            continue;
        } else {
            v = extract(d, w[j]);
            diff |= v & ~mask(d);
            v &= mask(d);
            if (d == 2 || d == 3 || d == 12)
                diff |= form(rows(d), v) ^ w[j];
        }
        buf |= uint64_t(v) << bits;
        bits += d;
        if (bits >= 32) {
            memcpy(msg + at, &buf, 4);
            at += 4;
            bits -= 32;
            buf >>= 32;
        }
    }
    if (bits)
        memcpy(msg + at, &buf, (bits + 7) / 8);
    return !diff;
}

// No input padding is required, even at the last partial byte.
#if defined(__AVX512BW__) || defined(__ARM_NEON)
__attribute__((noinline)) static void signs(const int8_t *y, W *w, int n) {
    int i = 0;
    for (; i + 64 <= n; i += 64) {
#if defined(__AVX512BW__)
        uint64_t bits = _mm512_movepi8_mask(_mm512_loadu_si512(y + i));
#else
        const auto weight = vreinterpretq_u8_u64(vdupq_n_u64(0x8040201008040201ull));
        auto pack = [&](int j) { return vandq_u8(vcltq_s8(vld1q_s8(y + i + j), vdupq_n_s8(0)), weight); };
        auto t = vpaddq_u8(vpaddq_u8(pack(0), pack(16)), vpaddq_u8(pack(32), pack(48)));
        uint64_t bits = vgetq_lane_u64(vreinterpretq_u64_u8(vpaddq_u8(t, t)), 0);
#endif
        memcpy(w + (i >> 5), &bits, 8);
    }
    for (; i + 8 <= n; i += 8) {
        uint64_t a;
        memcpy(&a, y + i, 8);
        reinterpret_cast<B *>(w)[i >> 3] = B(((a & 0x8080808080808080ull) * 0x0002040810204081ull) >> 56);
    }
    for (; i < n; i++)
        w[i >> 5] |= W(y[i] < 0) << (i & 31);
}
__attribute__((noinline)) static void transform(W *w, W *v, int blocks) {
#if defined(__AVX512BW__)
    for (int j = 0; j < blocks; j += 16) {
        auto x = _mm512_loadu_si512(w + j);
        x = _mm512_xor_si512(x, _mm512_bslli_epi128(x, 4) & _mm512_set1_epi64(0xffffffff00000000ull));
        x = _mm512_xor_si512(x, _mm512_bslli_epi128(x, 8));
        x = _mm512_mask_xor_epi32(x, 0xf0f0, x, _mm512_shuffle_i32x4(x, x, 0xa0));
        x = _mm512_mask_xor_epi32(x, 0xff00, x, _mm512_shuffle_i32x4(x, x, 0x44));
        if (j & 16)
            x = _mm512_xor_si512(x, _mm512_loadu_si512(w + j - 16));
        _mm512_storeu_si512(w + j, x);
    }
    if (blocks == 64)
        for (int j = 32; j < 64; j += 16)
            _mm512_storeu_si512(w + j,
                                _mm512_xor_si512(_mm512_loadu_si512(w + j), _mm512_loadu_si512(w + j - 32)));
    auto lut = inverse.nib;
    asm("" : "+r"(lut));
    for (int j = 0; j < blocks; j += 16) {
        auto x = _mm512_loadu_si512(w + j), z = _mm512_setzero_si512();
#pragma GCC unroll 8
        for (int t = 0; t < 8; t++)
            z = _mm512_xor_si512(
                z, _mm512_permutexvar_epi32(_mm512_srli_epi32(x, 4 * t), _mm512_loadu_si512(lut[t])));
        _mm512_storeu_si512(v + j, z);
    }
#else
    for (int j = 0; j < blocks; j += 4) {
        auto x = vld1q_u32(w + j);
        x = veorq_u32(x, vreinterpretq_u32_u64(vshlq_n_u64(vreinterpretq_u64_u32(x), 32)));
        vst1q_u32(w + j, veorq_u32(x, vextq_u32(vdupq_n_u32(0), x, 2)));
    }
    for (int h = 4; h < blocks; h *= 2)
        for (int j = 0; j < blocks; j += 2 * h)
            for (int i = j; i < j + h; i += 4)
                vst1q_u32(w + h + i, veorq_u32(vld1q_u32(w + i), vld1q_u32(w + i + h)));
    for (int j = 0; j < blocks; j += 16) {
        auto x = vld4q_u8((const B *)(w + j));
        uint8x16x4_t z = {};
#pragma GCC unroll 4
        for (int t = 0; t < 4; t++) {
            auto lo = vandq_u8(x.val[t], vdupq_n_u8(15)), hi = vshrq_n_u8(x.val[t], 4);
            auto lut = inverse.nib;
#if defined(__clang__) && defined(BOBCAT_FEC_TU_ISA) && BOBCAT_FEC_TU_ISA == 4
            // Consume one table pair before loading the next.
            asm("" : "+r"(lut) : "w"(z.val[0]), "w"(z.val[1]), "w"(z.val[2]), "w"(z.val[3]));
#endif
            auto a = vld4q_u8((const B *)lut[t * 2]), b = vld4q_u8((const B *)lut[t * 2 + 1]);
            for (int h = 0; h < 4; h++)
                z.val[h] = veorq_u8(z.val[h], veorq_u8(vqtbl1q_u8(a.val[h], lo), vqtbl1q_u8(b.val[h], hi)));
        }
        auto a = vzip1q_u8(z.val[0], z.val[1]), b = vzip1q_u8(z.val[2], z.val[3]);
        auto c = vzip2q_u8(z.val[0], z.val[1]), d = vzip2q_u8(z.val[2], z.val[3]);
        auto interleave = [&](int offset, uint8x16_t lo, uint8x16_t hi) {
            auto x = vreinterpretq_u16_u8(lo), y = vreinterpretq_u16_u8(hi);
            vst1q_u16((uint16_t *)(v + j + offset), vzip1q_u16(x, y));
            vst1q_u16((uint16_t *)(v + j + offset + 4), vzip2q_u16(x, y));
        };
        interleave(0, a, b);
        interleave(8, c, d);
    }
#endif
}
bool greedy(const Plan &p, const int8_t *y, B *msg) {
    W w[64], v[64];
    const int q = p.n / 32, r = p.n & 31;
    if (q < p.blocks)
        memset(w + q, 0, (p.blocks - q) * 4);
    signs(y, w, p.n);
    W used = 0;
    if (r) {
        W last = w[q];
        w[q] = 0;
        for (int i = 0; i < r; i++) {
            used |= 1u << p.pos[i];
            w[q] |= ((last >> i) & 1u) << p.pos[i];
        }
    }
    transform(w, v, p.blocks);
    W diff = 0;
    uint64_t buf = 0;
    int bits = 0, at = 0;
    if (r) {
        int d = p.dim[q];
        W a = p.partial.solve(w[q]);
        diff = (form(rows(d), a) ^ w[q]) & used;
        bits = d;
        buf = a;
    }
    for (int j = q - 1; j >= 0; --j) {
        int d = p.dim[j];
        W a = v[j];
        if (d == 2 || d == 3 || d == 12) {
            a = extract(d, w[j]);
            diff |= form(rows(d), a) ^ w[j];
        }
        diff |= W(uint64_t(a) >> d);
        buf |= uint64_t(a) << bits;
        bits += d;
        if (bits >= 32) {
            memcpy(msg + at, &buf, 4);
            at += 4;
            bits -= 32;
            buf >>= 32;
        }
    }
    if (bits)
        memcpy(msg + at, &buf, (bits + 7) / 8);
    return diff == 0;
}
#else
[[maybe_unused]] bool greedy(const Plan &p, const int8_t *y, B *msg) {
    B x[256];
    int i = 0;
    for (; i + 8 <= p.n; i += 8) {
        uint64_t w;
        memcpy(&w, y + i, 8);
        x[i / 8] = B(((w & 0x8080808080808080ull) * 0x0002040810204081ull) >> 56);
    }
    if (i < p.n) {
        x[i / 8] = 0;
        for (; i < p.n; i++)
            x[i / 8] |= (y[i] < 0) << (i % 8);
    }
    return recover(p, x, msg);
}
#endif
} // namespace plotkin_wire
