namespace tbcc {
// Bobcat 1.0 extended trellis. SPDX-License-Identifier: BSD-3-Clause
// Included in namespace tbcc.
namespace extended {
constexpr int ticks = 272, full = 524288, small = 23552;
using Verify = bool (*)(const u8 *, void *);
inline int min2(int x, int y) {
    return x < y ? x : y;
}
inline int absval(int x) {
    return x < 0 ? -x : x;
}
inline void clear(void *p, int size) {
    __builtin_memset(p, 0, size);
}
inline void copy(void *d, const void *s, int size) {
    __builtin_memcpy(d, s, size);
}
struct alignas(16) Branch {
    u8 lo[16], hi[16];
    int mag;
    static void table(u8 *tab, const int *y) {
#if defined(__AVX512BW__) && defined(__AVX512VL__)
        int total = absval(y[0]) + absval(y[1]) + absval(y[2]) + absval(y[3]);
        if (total <= 127) {
            constexpr __mmask16 zero[] = {0x5555, 0x3333, 0x0f0f, 0x00ff};
            auto v = _mm_setzero_si128();

            for (int j = 0; j < 4; j++) {
                auto a = _mm_set1_epi8(y[j]), z = _mm_setzero_si128();
                v = _mm_add_epi8(v, _mm_max_epi8(z, _mm_mask_sub_epi8(a, zero[j], z, a)));
            }
            _mm_store_si128((__m128i *)tab, v);
            return;
        }
#endif
        int z = 0;
        for (int j = 0; j < 4; j++)
            if (y[j] < 0)
                z -= y[j];
        tab[0] = z;
        for (int h = 0; h < 4; h++)
            for (int k = 0; k < (1 << h); k++)
                tab[(1 << h) + k] = tab[k] + y[h];
    }
};
struct Plan {
    int n, k, t, r, v, s, m, period, stride, g[8];
    u16 base[ticks + 1], col[ticks];
    u8 perm[256];
    inline int position(int z) const { return (n & 7) ? z * stride % n : 8 * perm[z >> 3] + (z & 7); }
    inline int leg(int i, int j) const {
        // Retain two relatively prime outputs across every puncture.
        int l = base[i + 1] - base[i];
        if (l == m || j < 2)
            return j;
        return 2 + (j - 2 + i) % (m - 2);
    }
    inline int label(int state) const {
        int a = 0;
        for (int j = 0; j < m; j++)
            a |= parity(state & g[j]) << j;
        return a;
    }
    bool init(int nn, int kk, int memory, int checks, bool repeat = false) {
        if (nn < 641 || nn > 2048 || kk < 1 || kk > 256 || 2 * (kk + checks) > nn || memory != 12 ||
            checks < 4 || checks > 11)
            return false;
        n = nn;
        k = kk;
        r = checks;
        v = memory;
        t = k + r;
        s = 1 << v;
        m = !repeat && n > 4 * t ? 8 : 4;
        static constexpr u16 four[][4] = {{01117, 01365, 01633, 01653},
                                          {03227, 02671, 02373, 03165},
                                          {04767, 05723, 06265, 07455},
                                          {011155, 012437, 014573, 016563},
                                          {021113, 023175, 035527, 035537}};
        static constexpr u16 eight[][8] = {{01113, 01765, 01633, 01673, 01157, 01365, 01231, 01753},
                                           {03117, 02751, 03535, 02465, 03337, 02263, 02677, 03453},
                                           {04727, 05523, 06225, 07745, 04767, 05733, 06335, 07455},
                                           {011345, 012467, 015571, 014577, 013155, 010477, 016573, 016523},
                                           {021113, 023175, 035127, 035437, 025331, 023275, 031527, 035577}};
        for (int j = 0; j < m; j++)
            g[j] = m == 4 ? four[v - 9][j] : eight[v - 9][j];
        period = min2(n, t * m);
        for (int i = 0; i <= t; i++)
            base[i] = (i * period + t / 2) / t;
        const int size = n & 7 ? n : n / 8;
        stride = (size * 618034 / 1000000) | 1;
        while (gcd(size, stride) != 1)
            stride += 2;
        if (!(n & 7))
            for (int j = 0; j < size; j++)
                perm[j] = j * stride % size;
        // Last r columns form an identity. Payload columns are consecutive remainders.
        constexpr int poly[] = {0x1d, 0x25, 0x43, 0x89, 0x11d, 0x211, 0x409, 0x805, 0x1053};
        for (int j = t - 1, x = 1; j >= 0; j--) {
            col[j] = x;
            x *= 2;
            if (x & (1 << r))
                x ^= poly[r - 4];
        }
        return true;
    }
    bool configure(int nn, int kk) {
        int r0 = kk <= 128 ? 4 : kk <= 224 ? 5 : kk <= 320 ? (nn >= 6 * kk ? 8 : 6) : 9;
        if (!init(nn, kk, 12, r0))
            return false;
        if (kk <= 9) {
            // A one-bit block uses all ones on all legs. For the other
            // short rings search for high minimum weight over one full period.
            if (kk == 1)
                col[0] = 15;
            static constexpr u16 tuned[9][8] = {
                {015125, 011433, 017373, 017007, 015431, 016041, 017631,
                 016201}, // k=1, minimum 40, multiplicity 1
                {012177, 013213, 010221, 013705, 010505, 014331, 014665,
                 017601}, // k=2, minimum 32, multiplicity 3
                {011423, 011637, 012501, 015127, 015237, 011143, 012537,
                 013257}, // k=3, minimum 32, multiplicity 7
                {010517, 014275, 011431, 013175, 015217, 013447, 015247,
                 011155}, // k=4, minimum 32, multiplicity 1
                {017531, 010077, 011345, 013373, 011277, 015311, 013517,
                 012775}, // k=5, minimum 36, multiplicity 18
                {010537, 012763, 011053, 011133, 011055, 014537, 016217,
                 016147}, // k=6, minimum 36, multiplicity 1
                {014167, 015413, 011077, 011727, 010267, 014543, 011151,
                 015363}, // k=7, minimum 40, multiplicity 19
                {010773, 017055, 011671, 013051, 015125, 010147, 016041,
                 015411}, // k=8, minimum 42, multiplicity 5
                {011247, 012117, 011615, 017551, 016655, 013605, 015315,
                 012165}, // k=9, minimum 44, multiplicity 11
            };
            for (int i = 0; i < 8; i++)
                g[i] = tuned[kk - 1][i];
        }
        return true;
    }
    void send(const u8 *msg, u8 *cw) const {
        int syn = 0;
        for (int j = 0; j < k; j++)
            syn ^= col[j] & -bit(msg, j);
        auto in = [&](int i) { return i < k ? bit(msg, i) : (syn >> (t - 1 - i)) & 1; };
        int x = 0;
        for (int i = v; i > 0; i--)
            x = 2 * x + in((t * v - i) % t);
        clear(cw, (n + 7) / 8);
        for (int i = 0; i < t; i++) {
            x = 2 * (x & (s - 1)) + in(i);
            int y = label(x);
            for (int z = base[i]; z < base[i + 1]; z++)
                if (y >> leg(i, z - base[i]) & 1)
                    flip(cw, position(z));
        }
        for (int j = period; j < n; j++)
            if (bit(cw, position(j % period)))
                flip(cw, position(j));
    }
    int repeated(int i, const i8 *q, int *y) const {
        int mag = 0;
        for (int z = base[i]; z < base[i + 1]; ++z) {
            int a = 0;
            for (int p = z; p < n; p += period)
                a += q[position(p)];
            y[leg(i, z - base[i])] = a;
            mag += absval(a);
        }
        return mag;
    }
    int peak(const i8 *q) const {
        int maximum = 0;
        if (period < n)
            for (int i = 0; i < t; ++i) {
                int y[8];
                int mag = repeated(i, q, y);
                if (mag > maximum)
                    maximum = mag;
            }
        return maximum;
    }
    inline void observe(int i, const i8 *q, Branch &b, int maximum) const {
        int y[8] = {}, mag = 0;
        if (!(n & 7) && period == n && base[i + 1] - base[i] == m) {
            int z = base[i];
            auto add = [&](int j) {
                y[j] = q[8 * perm[(j + z) >> 3] + ((j + z) & 7)];
                mag += absval(y[j]);
            };
            add(0);
            add(1);
            add(2);
            add(3);
            if (m == 8) {
                add(4);
                add(5);
                add(6);
                add(7);
            }
        } else
            mag = repeated(i, q, y);
        // With one scale for the entire ring, four ticks including
        // rounding cost at most 4 * (59 + 8/2) = 252.
        if (maximum > 59) {
            mag = 0;
            for (int j = 0; j < m; ++j) {
                int w = (absval(y[j]) * 59 + maximum / 2) / maximum;
                y[j] = y[j] < 0 ? -w : w;
                mag += w;
            }
        }
        while (mag > 144) {
            mag = 0;
            for (int j = 0; j < m; j++) {
                y[j] /= 2;
                mag += absval(y[j]);
            }
        }
        b.mag = mag;
        Branch::table(b.lo, y);
        if (m == 8)
            Branch::table(b.hi, y + 4);
    }
    // Triangular inverse of the circular FIR code. Variables to the left of
    // tick zero are the v unknown entering bits. No hard slices for erasures.
    __attribute__((noinline)) bool clean(const i8 *q, u8 *mem, u8 *msg) const {
        if (t <= v)
            return false;
        auto row = (u32 *)mem;
        clear(row, t * 4);
        u32 tail[13] = {};
        for (int b = 0; b < v; b++)
            row[t - 1 - b] = 1u | (65536u << b);
        int rank = v;
        for (int i = 0; i < t; i++)
            for (int z = base[i]; z < base[i + 1]; z++) {
                int y = q[position(z)];
                if (!y)
                    continue;
                int j = i;
                u32 x = g[leg(i, z - base[i])];
                if (j < v)
                    x = (x & ((2u << j) - 1)) | ((x >> (j + 1)) << 16);
                if (y < 0)
                    x |= 1u << 31;
                while (x & 65535) {
                    int d = first_set32(x);
                    j -= d;
                    x = (x & 0xffff0000u) | ((x & 65535) >> d);
                    if (!row[j]) {
                        row[j] = x;
                        rank++;
                        x = 0;
                        break;
                    }
                    x ^= row[j];
                }
                while (x & 0x7fff0000u) {
                    int h = first_set32(x) - 16;
                    if (!tail[h]) {
                        tail[h] = x;
                        rank++;
                        x = 0;
                        break;
                    }
                    x ^= tail[h];
                }
                if (x)
                    return false;
            }
        if (rank != t + v)
            return false;
        u32 state = 1u << 31;
        for (int b = v - 1; b >= 0; b--)
            state |= u32(__builtin_parity(state & tail[b])) << (16 + b);
        clear(msg, (k + 7) / 8);
        int syn = 0;
        for (int i = 0; i < t; i++) {
            int u = __builtin_parity(state & row[i]);
            state = (state & 0xffff0000u) | (((state | u) << 1) & 65535);
            syn ^= col[i] & -u;
            if (i < k && u)
                flip(msg, i);
        }
        if (syn)
            return false;
        auto cw = mem;
        send(msg, cw);
        for (int i = 0; i < n; i++)
            if (q[i] && bit(cw, i) != (q[i] < 0))
                return false;
        return true;
    }
};
} // namespace extended
} // namespace tbcc
