// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace ldpc::rates {
constexpr int max_columns = 144, max_edges = 448, max_degree = 32, max_lift = 1536;
constexpr int max_bits = 81920, max_checks = 67584;
constexpr int local_bytes = 8512;
using namespace ::bobcat::fec_detail::graphs::variable;

// For short payloads use a complete period with no erased check
// columns. The first output of every register has a unit input tap,
// so the payload can also be read by triangular substitution.
struct Folded {
    static constexpr int maximum = 160, memory = 10, states = 1 << memory;
    static constexpr int taps[] = {03117, 02751, 03535, 02465, 03337, 02263, 02677, 03453};
    int k, checks, length;
    static bool use(int n, int k) { return n > 2048 && k >= 2 && k <= maximum && 10 * k < n; }
    explicit Folded(int bits)
        : k(bits), checks(k <= 48 ? 6 : 8),
          length(k <= 10 ? (1 << k) - 1 : k <= 16 ? 1024 : 8 * (k + checks + memory)) {}
    int column(int i) const {
        if (k <= 10)
            return i + 1;
        if (k <= 16)
            return i < k ? 1 << i : 1 + int(high::mix(i + 1) % ((1u << k) - 1));
        return 1 + int(high::mix(i + 1) % ((1u << checks) - 1));
    }
    bool partial(int n) const { return k > 16 && length < n && n < 2 * length - 8 * memory; }
    int copy_position(int i) const { return length + (i % 8) * (length / 8) + i / 8; }
    static int symbol(int x) {
        int a = 0;
        for (int j = 0; j < 8; ++j)
            a |= __builtin_parity(x & taps[j]) << j;
        return a;
    }
    template <class Add> void fingerprint(int n, Add add) const {
        add(length);
        if (partial(n))
            add(8);
        if (k > 16)
            for (int tap : taps)
                add(tap);
        for (int i = 0; i < (k > 16 ? k : length); ++i)
            add(column(i));
    }
    void encode(int n, const Byte *msg, Byte *out) const {
        memset(out, 0, bytes(n));
        if (k <= 16) {
            int m = msg[0] + (k > 8 ? 256 * msg[1] : 0);
            for (int i = 0; i < length; ++i)
                if (__builtin_parity(m & column(i)))
                    flip(out, i);
        } else {
            int x = 0, check = 0;
            for (int i = 0; i < length / 8; ++i) {
                int u = i < k ? get(msg, i) : (check >> (i - k)) & 1;
                if (i < k && u)
                    check ^= column(i);
                x = 2 * (x & (states - 1)) + u;
                out[i] = Byte(symbol(x));
            }
        }
        if (partial(n)) {
            for (int i = 0; i < length; ++i) {
                int j = copy_position(i);
                if (j < n && get(out, i))
                    flip(out, j);
            }
        } else if (length % 8 == 0) {
            for (int j = length / 8; j < bytes(n); ++j)
                out[j] = out[j - length / 8];
            if (n % 8)
                out[n / 8] &= (1 << (n % 8)) - 1;
        } else {
            for (int j = length; j < n; ++j)
                if (get(out, j - length))
                    flip(out, j);
        }
    }
};

struct Match {
    const Base *base = nullptr;
    int z = 0, parts = 1;

    // Split the lift into residue classes only when a complete sweep no
    // longer fits in the compact message store. The classes share a few
    // information or auxiliary columns. Each side sends one sum per lane.
    int spacing() const {
        if (base->K < base->P)
            return 1;
        if (base->K > 96)
            return base->K == 107 ? 6 : 5;
        if (base->K == 40 || base->K == 48 || base->K == 60 || (base->K == 56 && base->P == 10))
            return 2;
        return 8;
    }
    int shared_info() const { return (base->K + spacing() - 1) / spacing(); }
    int shared_count() const { return base->H - 1 + shared_info(); }
    int shared(int c) const {
        int root = base->K + base->P;
        if (c > root)
            return shared_info() + c - root - 1;
        if (c >= base->K)
            return -1;
        return c % spacing() == 0 ? c / spacing() : -1;
    }
    // The packed decisions beyond the local array share the 32 KiB
    // scratch area with the check messages. Reserve their bytes first.
    int tail_bytes() const { return bounded_max(0, base->cols() * z / 8 - local_bytes); }
    int split() const {
        int nibbles = 2 * (32768 - tail_bytes());
        if (base->size() * z <= nibbles)
            return 1;
        for (int count = 2; count <= z / base->Z; ++count)
            if (z % (count * base->Z) == 0 && base->size() * (z / count) + z * shared_count() <= nibbles)
                return count;
        __builtin_trap();
    }
    // Keep the boosting columns of the extension code. For the
    // staircase codes, shorten complete leading columns first.
    int first(int k) const { return base->E ? 0 : base->K - (k + z - 1) / z; }
    int period(int n, int k) const { return smaller(n, k + base->P * z); }
    int parity(int i, int count) const {
        int length = base->P * z;
        if (length == count)
            return base->K * z + i;
        // Sample each residue class separately. A common stride can
        // otherwise puncture an entire class when the counts align.
        int part = i % parts;
        int kept = (count + parts - 1 - part) / parts;
        int j = int(uint64_t(i / parts) * (length / parts) / kept);
        return base->K * z + j * parts + part;
    }
};

inline Match select(int n, int k) {
    if ((n <= 2048 && !(n == 2048 && k > 1024 && 3 * k < 2 * n)) || tight(n, k) || half_length(n, k) ||
        k == 1 || Folded::use(n, k))
        return {};
    auto fit = [=](const Base &b) {
        const int block = (b.K + b.P) * b.Z;
        int count = bounded_max((k + b.K * b.Z - 1) / (b.K * b.Z), 10 * k < n ? 1 : (n + block / 2) / block);
        int z = count * b.Z;
        if (z > max_lift || b.cols() * z > max_bits || b.rows() * z > max_checks ||
            b.size() * z > 262144 || (2 * b.cols() + b.size()) * z > 512000)
            return Match{};
        Match m{&b, z};
        m.parts = m.split();
        return m;
    };
    // At small lifts, limit shortening on the larger base. At long
    // lengths, prefer its stronger connections across residue classes.
    auto choose = [&](const Base &a, const Base &b) {
        auto longer = fit(b);
        if (longer.base && (longer.z >= 256 || 5 * k >= 4 * b.K * longer.z))
            return longer;
        return fit(a);
    };
    if (16 * k < 3 * n) {
        // Minimize unused information positions. For equal capacity
        // prefer the shorter lift to keep more messages in one sweep.
        auto small = fit(eighth);
        auto extra = fit(eighth_80);
        if (extra.base && (!small.base || extra.z * eighth_80.K <= small.z * eighth.K))
            small = extra;
        if (small.base && small.parts == 1)
            return small;
        // Above one sixth, use the shorter extension to avoid
        // puncturing a large fraction of the core parity observations.
        if (6 * k <= n) {
            auto longer = fit(long_eighth);
            if (longer.base)
                return longer;
        }
        return fit(sixth);
    }
    if (8 * k <= 3 * n) {
        auto q = choose(quarter, long_quarter);
        // At a lift boundary a full doubling shortens nearly half the
        // information columns. Minimize shortening on smaller blocks.
        if (k <= quarter_52.K * 384) {
            for (auto b : {&quarter_36, &quarter_44, &quarter_52}) {
                auto other = fit(*b);
                if (other.base && other.z <= 384 && (!q.base || other.z * b->K < q.z * q.base->K))
                    q = other;
            }
        }
        if (q.base)
            return q;
    }
    if (4 * k >= n && 16 * k <= 9 * n) {
        auto h = fit(half);
        if (h.base)
            return h;
    }
    if (2 * k > n && 16 * k <= 11 * n) {
        auto mid = fit(five_eighths);
        if (mid.base && mid.z <= 1024)
            return mid;
    }
    if (10 * k > 9 * n || k > 56 * 1024)
        return fit(ten_elevenths);
    if (2 * k > n && 24 * k <= 19 * n)
        return choose(three_quarters, long_three_quarters);
    if (24 * k <= 19 * n)
        return {};
    if (32 * k <= 27 * n) {
        // Above eight lifts of the larger base, the smaller one fits
        // the remaining payloads in 1024 lanes with less shortening.
        if (k > long_five_sixths.K * 512)
            return fit(five_sixths);
        return choose(five_sixths, long_five_sixths);
    }
    // Where the eight parity columns would require at least an eighth
    // of a column of repeats, send more distinct checks.
    auto extra = fit(seven_eighths_extra);
    if (extra.base && n - k >= seven_eighths.P * extra.z + extra.z / 8)
        return extra;
    return choose(seven_eighths, long_seven_eighths);
}

struct Address {
    uint32_t src, dst, check;
};
// Only the rolling byte decoder needs the address table.
struct Layout {
    uint16_t rotation[max_edges], term[max_columns];
    int terms;
};
struct Offsets {
    Address link[max_edges];
    uint16_t cut[max_columns];
};
constexpr int cache_bytes = sizeof(Layout) + sizeof(Offsets);
static_assert(cache_bytes < 8192);

inline void prepare(const Match &m, Layout &p) {
    const Base &b = *m.base;
    const int z = m.z, end = b.P - b.E, root = b.K + b.P;
    assert(z % b.Z == 0 && z <= max_lift && b.size() <= max_edges && b.cols() <= max_columns);
    // On a short closed walk the alternating sum of the class
    // displacements is -1, 0 or 1. If it vanishes modulo groups the
    // walk projects to one of the same length on the base lift.
    int groups = m.parts, span = z / groups;
    for (int r = 0; r < b.rows(); ++r) {
        bool share = groups > 1 && (r & 1) && (r <= end || r >= end + b.H);
        for (int j = b.start[r]; j < b.start[r + 1]; ++j) {
            int s = b.edge[j].shift % span;
            p.rotation[j] = uint16_t(s * groups + (share && m.shared(b.edge[j].col) >= 0));
        }
    }
    // Express the last check in terms of the root by walking the chain
    // backwards. Make each exponent a multiple of the odd factor of z.
    // This is possible since Z is a power of two.
    int odd = z / (z & -z), suffix = 0;
    p.terms = 0;
    for (int r = end; r >= 0; --r) {
        int step = 0;
        for (int j = b.start[r]; j < b.start[r + 1]; j++) {
            int c = b.edge[j].col, s = p.rotation[j];
            if (c == root) {
                while ((s + suffix) % odd)
                    s = (s + groups * b.Z) % z;
                p.rotation[j] = uint16_t(s);
                p.term[p.terms++] = uint16_t((s + suffix) % z);
            }
            if (r && c == b.K + r - 1)
                step = s;
        }
        suffix = (suffix + step) % z;
    }
    assert(p.terms & 1);
}

inline void offsets(const Match &m, const Layout &p, Offsets &a) {
    const Base &b = *m.base;
    const int z = m.z;
    for (int j = 0; j < b.size(); j++)
        a.cut[b.edge[j].col] = p.rotation[j];
    for (int j = 0; j < b.size(); j++) {
        int c = b.edge[j].col;
        a.link[j].check = 2 * c * z + (p.rotation[j] + z - a.cut[c]) % z;
    }
    for (int j = 0; j < b.size(); j++) {
        int c = b.edge[j].col;
        a.link[j].dst = 2 * c * z;
        a.link[j].src = a.link[j].dst + (p.rotation[j] + z - a.cut[c]) % z;
        a.cut[c] = p.rotation[j];
    }
}

static __attribute__((noinline)) inline void cache(const Match &m, Byte *data) {
    Layout layout{};
    prepare(m, layout);
    memcpy(data, &layout, sizeof layout);
    Offsets a{};
    offsets(m, layout, a);
    memcpy(data + sizeof layout, &a, sizeof a);
}

template <class Add>
__attribute__((noinline)) void fingerprint(const Match &m, int n, int k, Add add) {
    Layout layout;
    prepare(m, layout);
    const auto &b = *m.base;
    add(b.K);
    add(b.P);
    add(b.H);
    add(b.E);
    add(m.z);
    if (m.first(k))
        add(m.first(k));
    add(m.period(n, k));
    for (int r = 0; r < b.rows(); r++)
        add(b.start[r]);
    for (int j = 0; j < b.size(); j++) {
        add(b.edge[j].col);
        add(layout.rotation[j]);
    }
}

inline void add_shift(Word *dst, const Word *src, int count, int rotation) {
    int offset = rotation >> 6, bits = rotation & 63;
    for (int i = 0; i < count; i++) {
        Word v = src[offset] >> bits;
        if (++offset == count)
            offset = 0;
        if (bits)
            v |= src[offset] << (64 - bits);
        dst[i] ^= v;
    }
}

// The systematic columns are already available from the caller. Only
// the check columns need storage. All reads precede the first output
// write, so a clean-slice test may expand its candidate in place.
static __attribute__((noinline)) void encode_into(const Match &m, int n, int k, const Byte *message, Byte *out,
                                                 const Layout &p, Word *x) {
    const Base &b = *m.base;
    const int z = m.z, count = z / 64, root = b.K + b.P, end = b.P - b.E;
    const int first = m.first(k);
    assert(z % 64 == 0 && b.rows() * z <= max_checks);
    auto column = [&](int c) { return x + (c - b.K) * count; };
    memset(column(root), 0, z / 8);
    Word tmp[max_lift / 64];
    auto solve = [&](int row, int target) {
        Word *dst = column(target);
        memset(dst, 0, count * sizeof(Word));
        for (int j = b.start[row]; j < b.start[row + 1]; j++) {
            int c = b.edge[j].col;
            if (c == target)
                continue;
            if (c >= b.K) {
                add_shift(dst, column(c), count, p.rotation[j]);
                continue;
            }
            int start = (c - first) * z;
            if (start < 0 || start >= k)
                continue;
            int size = smaller(k - start, z);
            if (size < z)
                memset(tmp, 0, z / 8);
            memcpy(tmp, message + start / 8, bytes(size));
            if (size % 64)
                tmp[size / 64] &= (Word(1) << (size % 64)) - 1;
            add_shift(dst, tmp, count, p.rotation[j]);
        }
    };
    for (int i = 1; i < b.H; i++)
        solve(end + i, root + i);
    for (int i = 0; i < end; i++)
        solve(i, b.K + i);
    solve(end, root);

    // In the binary cyclic ring the odd number of terms gives
    // T^(z & -z) = 1. Multiply by T, T^2, T^4, ... to invert T.
    for (int power = 1; power < (z & -z); power *= 2) {
        memset(tmp, 0, z / 8);
        for (int i = 0; i < p.terms; i++)
            add_shift(tmp, column(root), count, p.term[i] * power % z);
        memcpy(column(root), tmp, z / 8);
    }
    for (int i = 0; i < end; i++)
        solve(i, b.K + i);
    for (int i = end; i < b.P; i++)
        solve(i + b.H, b.K + i);

    const int length = m.period(n, k);
    if (message != out)
        memcpy(out, message, bytes(k));
    if (k % 8)
        out[k / 8] &= (1 << (k % 8)) - 1;
    memset(out + bytes(k), 0, bytes(n) - bytes(k));
    if (length - k == b.P * z && k % 8 == 0)
        memcpy(out + k / 8, column(b.K), b.P * z / 8);
    else
        for (int i = 0; i < length - k; i++) {
            int at = m.parity(i, length - k) - b.K * z;
            if ((x[at / 64] >> (at % 64)) & 1)
                flip(out, k + i);
        }
    for (int i = length; i < n; i++)
        if (get(out, i - length))
            flip(out, i);
}

static __attribute__((noinline)) void encode(const Match &m, int n, int k, const Byte *message, Byte *out,
                                             const Layout &p) {
    Word x[max_checks / 64];
    encode_into(m, n, k, message, out, p, x);
}

static __attribute__((noinline)) inline void encode_cached(const Match &m, int n, int k, const Byte *message,
                                                         Byte *out, const Byte *cache) {
    Layout p;
    if (cache)
        memcpy(&p, cache, sizeof p);
    else
        prepare(m, p);
    encode(m, n, k, message, out, p);
}
} // namespace ldpc::rates
