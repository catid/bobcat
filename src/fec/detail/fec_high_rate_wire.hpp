// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace high {
// Preserve the small algebraic code at sparse redundancy. The graph
// covers both rounded rate bands once 80 checks are available.
inline bool algebraic(int n, int k) {
    int p = n - k;
    if (n <= 2048 && 16 * p > n + 7)
        return p <= 64;
    return p < 128 && (p < 80 || n > 64 * p + 32);
}

inline uint32_t mix(uint32_t x) {
    x = (x ^ (x >> 16)) * 0x7feb352du;
    x = (x ^ (x >> 15)) * 0x846ca68bu;
    return x ^ (x >> 16);
}
inline Word bit(int i) {
    return Word(1) << (i & 63);
}

// The small check matrix consists of successive polynomial remainders,
// optional overall parity, supplementary checks and an identity block.
struct Bits {
    Word lo, hi;
    void operator^=(Bits b) {
        lo ^= b.lo;
        hi ^= b.hi;
    }
    Bits next() const { return {lo << 1, hi << 1 | lo >> 63}; }
    static Bits unit(int i) { return i < 64 ? Bits{bit(i), 0} : Bits{0, bit(i)}; }
    bool test(int i) const { return ((i < 64 ? lo : hi) & bit(i)) != 0; }
};

struct BCH {
    int p, degree;
    Bits g;
    explicit BCH(int n, int k) : p(n - k), degree(p), g{1, 0} {
        int m = 12;
        while ((1 << m) < n)
            ++m;
        if (p <= m) {
            // A degree-p primitive register. Its period may be shorter than n.
            static constexpr uint16_t taps[] = {3, 3, 3, 5, 3, 3, 29, 17, 9, 5, 83, 27, 43, 3, 45};
            g = {taps[p - 2], 0};
            return;
        }
        // Binary minimal polynomials of alpha, alpha^3, ... in GF(2^m),
        // omitting their monic terms. All cosets here have size m.
        static constexpr uint16_t factors[5][10] = {
            {0x0053, 0x045b, 0x004d, 0x046b, 0x03f5, 0x0ba7, 0x054b, 0x063f, 0x0d5b, 0x0c27},
            {0x001b, 0x06b1, 0x0993, 0x074f, 0x11e1, 0x03a3, 0x1079, 0x02bf, 0x0fff},
            {0x002b, 0x0941, 0x0647, 0x1591, 0x2b55, 0x2389, 0x2ce5, 0x0f21, 0x060f},
            {0x0003, 0x0423, 0x100b, 0x2aab, 0x0437, 0x08c7, 0x00cf, 0x7ffd},
            {0x002d, 0x0173, 0x0fbd, 0x5a55, 0x1f2f, 0xf7b5, 0xaf65}};
        int t = (p - 1) / m;
        degree = m * t;
        for (int i = 0; i < t; ++i) {
            Bits a = g;
            for (int j = m - 1; j >= 0; --j) {
                g = g.next();
                if ((factors[m - 12][i] >> j) & 1)
                    g ^= a;
            }
        }
        g ^= Bits::unit(degree);
    }
    Bits advance(Bits a) const {
        a = a.next();
        if (a.test(degree)) {
            a ^= Bits::unit(degree);
            a ^= g;
        }
        return a;
    }
    Bits column(int i, Bits a) const {
        const int extra = p - degree - 1;
        if (extra >= 0) {
            Word par = Word(!__builtin_parityll(a.lo ^ a.hi));
            if (degree < 64)
                a.lo |= par << degree;
            else
                a.hi |= par << (degree - 64);
            if (extra > 0) {
                Word checks = mix(i + 1) & (bit(extra) - 1);
                int s = degree + 1;
                if (s >= 64)
                    a.hi |= checks << (s - 64);
                else {
                    a.lo |= checks << s;
                    if (s + extra > 64)
                        a.hi |= checks >> (64 - s);
                }
            }
        }
        return a;
    }
    template <class F> void data(int k, F f) const {
        // Both the remainder and all supplementary rows fit one word.
        // Advance the register with a conditional XOR and insert the
        // contiguous supplementary field in one operation per column.
        if (p <= 64) {
            const Word top = bit(degree), feedback = top ^ g.lo;
            const int extra = p - degree - 1;
            const Word mask = extra > 0 ? bit(extra) - 1 : 0;
            Word a = g.lo;
            for (int i = 0; i < k; ++i) {
                Word h = a;
                if (extra >= 0)
                    h |= Word(!__builtin_parityll(a)) << degree;
                if (extra > 0)
                    h |= (mix(i + 1) & mask) << (degree + 1);
                f(i, Bits{h, 0});
                a <<= 1;
                a ^= feedback & -Word((a & top) != 0);
            }
            return;
        }
        Bits a = g;
        for (int i = 0; i < k; ++i, a = advance(a))
            f(i, column(i, a));
    }
    // Process four consecutive columns in reverse order. The new
    // nibble and the four high register bits both multiply x^degree.
    // The check above the remainder makes the cyclic word even.
    __attribute__((noinline)) Bits long_parity(int k, const Byte *msg) const {
        Bits lut[16]{};
        Bits v = g;
        for (int j = 1; j < 16; j *= 2) {
            for (int i = 0; i < j; ++i) {
                lut[j + i] = lut[i];
                lut[j + i] ^= v;
            }
            v = advance(v);
        }
        const Word lo = degree >= 64 ? ~Word(0) : bit(degree) - 1;
        const Word hi = degree >= 64 ? bit(degree) - 1 : 0;
        Bits a{};
        auto step = [&](unsigned u) {
            Word top = degree <= 64 ? a.lo >> (degree - 4)
                       : degree >= 68 ? a.hi >> (degree - 68)
                                      : (a.lo >> (degree - 4)) | (a.hi << (68 - degree));
            a.hi = ((a.hi << 4) | (a.lo >> 60)) & hi;
            a.lo = (a.lo << 4) & lo;
            a ^= lut[top ^ u];
        };
        unsigned par = 0, checks = 0;
        int extra = p - degree - 1;
        for (int j = bytes(k) - 1; j >= 0; --j) {
            unsigned b = msg[j];
            if (8 * j + 8 > k)
                b &= (1u << (k % 8)) - 1;
            step(b >> 4);
            step(b & 15);
            par ^= b;
            if (extra)
                for (unsigned x = b; x; x &= x - 1)
                    checks ^= mix(8 * j + first_set32(x) + 1);
        }
        if (__builtin_parityll(a.lo ^ a.hi ^ par))
            a ^= Bits::unit(degree);
        for (int j = 0; j < extra; ++j)
            if ((checks >> j) & 1)
                a ^= Bits::unit(degree + 1 + j);
        return a;
    }
    Bits parity(int k, const Byte *msg) const {
        if (p > 64 && k + p >= 12288)
            return long_parity(k, msg);
        Bits a{};
        data(k, [&](int i, Bits b) {
            Word m = -Word(get(msg, i));
            a.lo ^= b.lo & m;
            if (p > 64)
                a.hi ^= b.hi & m;
        });
        return a;
    }
};

// Sixteen layers, with the leading p mod 16 layers one check longer.
// Systematic circulants have width z. The final one may be shortened.
struct Matrix {
    int k, p, z, blocks, hubs, triples;
    bool lag;
    Matrix(int n, int data) : k(data), p(n - k), z(p / 16), blocks((k + z - 1) / z) {
        int fraction = n < 6144                                      ? 16
                       : blocks > 1024                               ? 17
                       : blocks >= 352 && blocks <= 640 && n < 12288 ? 22
                                                                     : 20;
        hubs = std::min(512, (fraction * blocks + 50) / 100);
        lag = p < 192 || (n < 6144 && (p < 256 || blocks < 352));
        int four = lag && blocks >= 352 && (p < 128 || blocks <= 1024) ? (39 * blocks + 50) / 100 : 0;
        triples = blocks - hubs - four;
    }
    int width(int r) const { return z + (r < p % 16); }
    int start(int r) const { return z * r + std::min(r, p % 16); }
    int index(int t) const { return start(t % 16) + t / 16; }
    int time(int a) const {
        int r = 0;
        while (a >= start(r + 1))
            ++r;
        return (a - start(r)) * 16 + r;
    }
    int degree(int i) const {
        if (i >= k) {
            int t = time(i - k);
            return 1 + (t + 1 < p) + (lag && t + 7 < p);
        }
        return i < hubs * z ? 13 : i < (hubs + triples) * z ? 3 : 4;
    }
    int data_links() const { return 3 * blocks + 10 * hubs + (blocks - hubs - triples); }
    int links() const { return data_links() + (lag ? 48 : 32); }
    int edges() const {
        return data_links() * z - (blocks * z - k) * degree(k - 1) + 2 * p - 1 + (lag ? p - 7 : 0);
    }

    // Eight orbits cover the longest runs of triples at z=8.
    // All other layouts need at most six orbits per family.
    bool extended() const { return lag && p >= 128 && blocks > 1024; }
    uint32_t layers(int c, int &copy) const {
        static constexpr uint16_t support[4][6] = {{0xfff8, 0xffea, 0xff7c, 0xff3e, 0xfdfa, 0xfdde},
                                                   {0x15, 0x89, 0xa1, 0x181, 0x209, 0x221},
                                                   {0x47, 0x59, 0x119, 0x149, 0x245, 0x461},
                                                   {0x15, 0x45, 0x51, 0x109, 0x121, 0x205}};
        static constexpr uint16_t extra[2][8] = {
            {0xfff8, 0xffea, 0xffdc, 0xffce, 0xffb6, 0xff7c, 0xff3e, 0xfef6},
            {0xd, 0x29, 0x45, 0x61, 0x91, 0x109, 0x181, 0x241}};
        int family = c < hubs ? 0 : c < hubs + triples ? 1 : 2;
        int j = c - (family == 0 ? 0 : family == 1 ? hubs : hubs + triples);
        uint32_t b;
        if (extended()) {
            copy = j / 128;
            b = extra[family][j / 16 % 8];
        } else {
            copy = j / 96;
            b = support[family == 1 && !lag ? 3 : family][j / 16 % 6];
        }
        return ((b << (j % 16)) | (b >> (16 - j % 16))) & 65535;
    }
    int turn(int c, int r, int copy, int at) const {
        int w = width(r);
        // The first shift identifies the lane. The next two identify
        // the copy by a permutation on pairs of base-z digits. Rotate
        // the nonzero first digits, then translate the second by a
        // function of the first. Vary the other hub edges freely.
        int base = at < 3 ? c - copy * (extended() ? 128 : 96) : c;
        uint32_t h = mix((base * 16 + r) ^ 0x9e3779b9u);
        int shift = int((Word(h) * w) >> 32);
        if (copy && (at == 1 || at == 2)) {
            int a = copy % z, b = copy / z;
            if (a) {
                uint32_t seed = mix(uint32_t(base) ^ 0xf85edd74u);
                int x = int((Word(seed) * (z - 1)) >> 32);
                a += x;
                if (a >= z)
                    a -= z - 1;
                int step = 1 + int((Word(mix(seed ^ uint32_t(a))) * (z - 2)) >> 32);
                b += step + (step >= a);
                if (b >= z)
                    b -= z;
            }
            shift += at == 1 ? a : b;
            if (shift >= w)
                shift -= w;
        }
        return shift ? w - shift : 0;
    }
    template <class F> void block(int c, F f) const {
        int copy, at = 0;
        uint32_t mask = layers(c, copy);
        while (mask) {
            int r = first_set32(mask);
            f(r, turn(c, r, copy, at));
            ++at;
            mask &= mask - 1;
        }
    }
    template <class F> void column(int i, F f) const {
        if (i < k) {
            int j = i % z;
            block(i / z, [&](int r, int turn) {
                int t = j + turn;
                f(start(r) + (t < width(r) ? t : t - width(r)));
            });
        } else {
            int t = time(i - k);
            f(i - k);
            if (t + 1 < p)
                f(index(t + 1));
            if (lag && t + 7 < p)
                f(index(t + 7));
        }
    }
    // The syndrome has zero padding and weight set bits.
    // Invert one column. A parity column starts at its earliest time.
    // A data column has one entry per selected layer. Its first layer
    // determines the lane, even when that layer has an extra row.
    int locate(const Word *s, int weight) const {
        if (weight != 1 && weight != 2 && weight != 3 && weight != 4 && weight != 13)
            return -1;
        auto same = [&](int i) {
            bool ok = true;
            column(i, [&](int a) { ok &= bool(s[a / 64] & bit(a)); });
            return ok;
        };
        int first = p, earliest = p;
        uint32_t mask = 0;
        for (int j = 0; j < words(p); ++j)
            for (Word v = s[j]; v; v &= v - 1) {
                int a = 64 * j + first_set64(v);
                int t = time(a);
                first = std::min(first, a);
                earliest = std::min(earliest, t);
                auto b = 1u << (t % 16);
                if (mask & b)
                    return -1;
                mask |= b;
            }
        if (!mask)
            return -1;
        if (weight <= 3) {
            int i = k + index(earliest);
            if (degree(i) == weight && same(i))
                return i;
        }
        if (weight < 3)
            return -1;
        int r = first_set32(mask), w = width(r);
        int begin = weight == 13 ? 0 : weight == 3 ? hubs : hubs + triples;
        int end = weight == 13 ? hubs : weight == 3 ? hubs + triples : blocks;
        for (int c = begin; c < end; ++c) {
            int copy;
            if (layers(c, copy) != mask)
                continue;
            int lane = first - start(r) - turn(c, r, copy, 0);
            if (lane < 0)
                lane += w;
            int i = c * z + lane;
            if (lane < z && i < k && same(i))
                return i;
        }
        return -1;
    }
    // Data contribution in row order. Split each rotation at the wrap.
    void reduce(const Byte *msg, Word *s) const {
        memset(s, 0, words(p) * sizeof(Word));
        auto add = [&](int src, int dst, int len) {
            while (len > 0) {
                int count = std::min({len, 56, 64 - dst % 64});
                Word v = 0;
                memcpy(&v, msg + src / 8, bytes(src % 8 + count));
                s[dst / 64] ^= ((v >> (src % 8)) & (bit(count) - 1)) << (dst % 64);
                src += count;
                dst += count;
                len -= count;
            }
        };
        for (int c = 0; c < blocks; ++c) {
            int i = c * z, len = std::min(z, k - i);
            block(c, [&](int r, int turn) {
                int a = std::min(len, width(r) - turn);
                add(i, start(r) + turn, a);
                add(i + a, start(r), len - a);
            });
        }
    }
};

static __attribute__((noinline)) void encode(int n, int k, const Byte *msg, Byte *word) {
    if (algebraic(n, k)) {
        Bits a = BCH(n, k).parity(k, msg);
        for (int j = 0; j < n - k; ++j)
            if (a.test(j))
                flip(word, k + j);
        return;
    }
    Matrix g(n, k);
    Word s[64];
    g.reduce(msg, s);
    int a = 0;
    for (int t = 0; t < g.p; ++t) {
        int i = g.index(t);
        a ^= int((s[i / 64] >> (i % 64)) & 1);
        if (g.lag && t >= 7)
            a ^= get(word, k + g.index(t - 7));
        if (a)
            flip(word, k + i);
    }
}

template <class F> void fingerprint(int n, int k, F add) {
    if (algebraic(n, k)) {
        BCH(n, k).data(k, [&](int, Bits b) {
            add(b.lo);
            add(b.hi);
        });
    } else {
        Matrix g(n, k);
        for (int i = 0; i < n; ++i) {
            add(g.degree(i));
            g.column(i, add);
        }
    }
}
} // namespace high
