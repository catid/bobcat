// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
namespace high {
inline bool algebraic(int n, int k) {
    return ::bobcat::fec_detail::v2::classify(n, k) == ::bobcat::fec_detail::v2::Engine::Algebraic;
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

struct Peg {
    int layers, hubs, bridges, degree;
    const Byte *arcs;
};

inline Peg select_peg(int n, int p) {
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 2048
    using namespace ::bobcat::fec_detail::v2;
    switch (mode(Engine::High, n, n - p)) {
    case Mode::Peg3584: return {14, 69, 139, 13, ::bobcat::fec_detail::graphs::high_rate::arcs_3584};
    case Mode::Peg5120: return {12, 55, 0, 12, ::bobcat::fec_detail::graphs::high_rate::arcs_5120};
    case Mode::Peg6144: return {12, 67, 0, 12, ::bobcat::fec_detail::graphs::high_rate::arcs_6144};
    case Mode::Peg8192: return {24, 130, 150, 17, ::bobcat::fec_detail::graphs::high_rate::arcs_8192};
    case Mode::Peg16384: return {16, 173, 325, 13, ::bobcat::fec_detail::graphs::high_rate::arcs_16384};
    case Mode::Peg65535: return {12, 143, 327, 12, ::bobcat::fec_detail::graphs::high_rate::arcs_65535};
    default: break;
    }
#else
    (void)n;
    (void)p;
#endif
    return {};
}

// Uniform PEG lifts use an unlagged staircase. The general graph
// distributes the remainder p % L over the first layers.
struct Matrix {
    [[maybe_unused]] static constexpr int max_layers = 24;
    int k, p, L, z, blocks, hubs, triples, hub_degree;
    bool lag, expanded;
    const Byte *peg;

    Matrix(int n, int data) : k(data), p(n - k) {
        const auto table = select_peg(n, p);
        peg = table.arcs;
        L = peg ? table.layers : 16;
        z = p / L;
        blocks = (k + z - 1) / z;
        if (peg) {
            hubs = table.hubs;
            hub_degree = table.degree;
            triples = blocks - hubs - table.bridges;
            lag = expanded = false;
            return;
        }
        hub_degree = 13;
        int fraction = n < 6144                                      ? 16
                       : blocks > 1024                               ? 17
                       : blocks >= 352 && blocks <= 640 && n < 12288 ? 22
                                                                     : 20;
        hubs = std::min(512, (fraction * blocks + 50) / 100);
        lag = p < 192 || (n < 6144 && (p < 256 || blocks < 352));
        int four = lag && blocks >= 352 && (p < 128 || blocks <= 1024) ? (39 * blocks + 50) / 100 : 0;
        // The large p=112 family must fit layered BP in 512 KiB.
        if (n > 32768 && p < 128)
            four = 0;
        triples = blocks - hubs - four;
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 2048
        expanded = std::max(triples, four) > (extended() ? 128 : 96) * z * z;
        if (expanded) {
            lag = false;
            triples = std::min(triples, 34 * 8 * z * z);
        }
#else
        expanded = false;
#endif
    }
    int width(int r) const { return z + (r < p % L); }
    int start(int r) const { return z * r + std::min(r, p % L); }
    int index(int t) const { return start(t % L) + t / L; }
    int time(int a) const {
        int r = 0;
        while (a >= start(r + 1))
            ++r;
        return (a - start(r)) * L + r;
    }
    int degree(int i) const {
        if (i >= k) {
            int t = time(i - k);
            return 1 + (t + 1 < p) + (lag && t + 7 < p);
        }
        if (i < hubs * z)
            return hub_degree;
        return peg ? (i < (blocks - triples) * z ? 4 : 3) : (i < (hubs + triples) * z ? 3 : 4);
    }
    int data_links() const { return 3 * blocks + (hub_degree - 3) * hubs + (blocks - hubs - triples); }
    int links() const { return data_links() + L * (lag ? 3 : 2); }
    int edges() const {
        return data_links() * z - (blocks * z - k) * degree(k - 1) + 2 * p - 1 + (lag ? p - 7 : 0);
    }

    const Byte *edges_at(int c) const {
        return peg + 3 * c + (hub_degree - 3) * std::min(c, hubs) +
               std::max(0, std::min(c, blocks - triples) - hubs);
    }

    // A dependency among three columns must also cancel their layer
    // masks. No mask containing data can cancel with two others,
    // including the projected staircase columns. The parity columns
    // alone are independent by triangularity.
    bool extended() const { return lag && p >= 128 && blocks > 1024; }
    int period(int c) const {
        if (expanded)
            return c < hubs ? 48 : c < hubs + triples ? 272 : 896;
        return extended() ? 128 : 96;
    }
    uint32_t layers(int c, int &copy) const {
        if (peg) {
            copy = 0;
            uint32_t mask = 0;
            const Byte *e = edges_at(c);
            for (int j = 0; j < degree(c * z); ++j)
                mask |= 1u << (e[j] / z);
            return mask;
        }
        static constexpr uint16_t support[4][6] = {{0xfff8, 0xffea, 0xff7c, 0xff3e, 0xfdfa, 0xfdde},
                                                   {0x15, 0x89, 0xa1, 0x181, 0x209, 0x221},
                                                   {0x47, 0x59, 0x119, 0x149, 0x245, 0x461},
                                                   {0x15, 0x45, 0x51, 0x109, 0x121, 0x205}};
        static constexpr uint16_t extra[2][8] = {
            {0xfff8, 0xffea, 0xffdc, 0xffce, 0xffb6, 0xff7c, 0xff3e, 0xfef6},
            {0xd, 0x29, 0x45, 0x61, 0x91, 0x109, 0x181, 0x241}};
        int family = c < hubs ? 0 : c < hubs + triples ? 1 : 2;
        int j = c - (family == 0 ? 0 : family == 1 ? hubs : hubs + triples);
        copy = j / period(c);
        assert(copy < z * z);
        int shift = j % 16;
        uint32_t b;
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 2048
        if (expanded) {
            // Select odd weight on the alternating layers containing
            // the final check. Every staircase column has this same
            // projection. Use rotations by two to preserve the label.
            static constexpr uint16_t tri[34] = {0x7, 0xb, 0xd, 0x13, 0x15, 0x19, 0x23, 0x25, 0x29, 0x31,
                0x43, 0x45, 0x49, 0x51, 0x61, 0x85, 0x89, 0x91, 0xa1, 0xc1,
                0x103, 0x105, 0x109, 0x111, 0x121, 0x141, 0x181, 0x205, 0x209, 0x211,
                0x221, 0x241, 0x411, 0x421};
            static constexpr uint16_t four[112] = {0x17, 0x1d, 0x2b, 0x35, 0x47, 0x4d, 0x53, 0x59, 0x65, 0x71,
                0x8b, 0x95, 0xa3, 0xa9, 0xc5, 0xd1, 0x107, 0x10d, 0x113, 0x119,
                0x125, 0x131, 0x143, 0x149, 0x161, 0x185, 0x191, 0x1c1, 0x20b, 0x215,
                0x223, 0x229, 0x245, 0x251, 0x283, 0x289, 0x2a1, 0x305, 0x311, 0x341,
                0x413, 0x419, 0x425, 0x431, 0x443, 0x449, 0x461, 0x485, 0x491, 0x509,
                0x521, 0x611, 0x845, 0x851, 0x889, 0x911, 0x2e, 0x3a, 0x56, 0x6a,
                0x8e, 0x9a, 0xa6, 0xb2, 0xca, 0xe2, 0x116, 0x12a, 0x146, 0x152,
                0x18a, 0x1a2, 0x20e, 0x21a, 0x226, 0x232, 0x24a, 0x262, 0x286, 0x292,
                0x2c2, 0x30a, 0x322, 0x382, 0x416, 0x42a, 0x446, 0x452, 0x48a, 0x4a2,
                0x506, 0x512, 0x542, 0x60a, 0x622, 0x682, 0x826, 0x832, 0x84a, 0x862,
                0x886, 0x892, 0x8c2, 0x90a, 0x922, 0xa12, 0xa42, 0xc22, 0x108a, 0x10a2,
                0x1112, 0x1222};
            static constexpr uint16_t hub[] = {0x57ff, 0x5dff, 0x5f7f, 0x5fdf, 0x5ff7, 0x777f};
            int orbit = (j % period(c)) / 8;
            b = family == 0 ? hub[orbit] : family == 1 ? tri[orbit] : four[orbit];
            if (family != 2 && !__builtin_parity(b & 0xaaaau))
                b = (b << 1 | b >> 15) & 65535;
            shift = 2 * (j % 8) + (p & 1);
        } else
#endif
        if (extended())
            b = extra[family][j / 16 % 8];
        else
            b = support[family == 1 && !lag ? 3 : family][j / 16 % 6];
        return ((b << shift) | (b >> (16 - shift))) & 65535;
    }
    int turn(int c, int r, int copy, int at) const {
        if (peg)
            return edges_at(c)[at] % z;
        int w = width(r);
        // The first shift identifies the lane. The next two identify
        // the copy by a permutation on pairs of base-z digits. Rotate
        // the nonzero first digits, then translate the second by a
        // function of the first. Vary the other hub edges freely.
        int base = at < 3 ? c - copy * period(c) : c;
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
        if (peg) {
            const Byte *e = edges_at(c);
            for (int j = 0; j < degree(c * z); ++j)
                f(e[j] / z, e[j] % z);
            return;
        }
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
        if (weight != 1 && weight != 2 && weight != 3 && weight != 4 && weight != hub_degree)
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
                auto b = 1u << (t % L);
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
        int begin = weight == hub_degree ? 0 : weight == 3 ? hubs : hubs + triples;
        int end = weight == hub_degree ? hubs : weight == 3 ? hubs + triples : blocks;
        if (peg && weight != hub_degree) {
            begin = weight == 3 ? blocks - triples : hubs;
            end = weight == 3 ? blocks : blocks - triples;
        }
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
                int count = smaller(len, smaller(56, 64 - dst % 64));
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
