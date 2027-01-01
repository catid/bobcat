// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
namespace high {
using Soft = int16_t;
using Id = uint16_t;

struct Arena {
    Byte *data;
    int left;
    template <class T> T *take(int count) {
        int n = (count * int(sizeof(T)) + 7) & ~7;
        if (n > left)
            return nullptr;
        auto *p = reinterpret_cast<T *>(data);
        data += n;
        left -= n;
        return p;
    }
};

// Store complete information words, ranked by channel disagreement. Never
// spend a lone verification call on a partially decoded set of checks.
struct Receiver {
    int n, k, p;
    // Direct SIMD loads are valid only for native Q4. Other scales
    // use the same signed conversion for BP, search and scoring. No
    // materialized n-byte copy is needed in the low-memory decoder.
    struct Samples {
        const Channel &source;
        const Llr *soft;
        int repeat;
        explicit Samples(const Channel &y)
            : source(y), soft(y.llr_frac_bits == 4 ? y.soft : nullptr), repeat(y.repeat) {}
        int operator[](int i) const { return source.to_q4(source[i]); }
    } y;
    Gate &gate;
    bool single;
    Byte *word, *list;
    int stride = 0;
    int slots, used = 0, worst = 0, best = INT_MAX, bound = INT_MAX;
    int cost[64];
    Word sent = 0;

    // Keep all unsaturated columns and the first complete window of
    // saturated ties. Extra trials can perturb a key by at most 58.
    // Fall back to the full stable sort if a discarded tie could enter.
    struct Columns {
        static constexpr int capacity = 7168, window = 4096 + 64;
        Word data[capacity];
        Word *hi = nullptr;
        Bits syndrome;
        Id index[capacity];
        int count, saturated, weak;
        void add(int i, Bits h, int mag, int keep) {
            if (mag == 127 && saturated++ >= keep)
                return;
            if (count < capacity) {
                index[count] = Id(i);
                data[count] = h.lo;
                if (hi)
                    hi[count] = h.hi;
                weak += mag <= 112;
            }
            ++count;
        }
    };
    Columns *columns = nullptr;
    // A 96-bit column is enough through p=96, leaving space for the
    // full verifier list and the largest match table at n=16384.
    Word *all = nullptr;
    uint32_t *upper = nullptr, *samples = nullptr;
    int unsaturated = 0, weak = 0;
    Bits check{};
    void put_column(int i, Bits h) const {
        all[i] = h.lo;
        upper[i] = uint32_t(h.hi);
        if (p > 96)
            upper[i + n] = uint32_t(h.hi >> 32);
    }
    Word high_word(int i) const {
        return upper[i] | (p > 96 ? Word(upper[i + n]) << 32 : 0);
    }

    Receiver(int n, int k, const Channel &y, Gate &gate, Arena &mem, bool low)
        : n(n), k(k), p(n - k), y(y), gate(gate), single(!gate.opts.verify_cb || gate.cap == 1),
          word(mem.take<Byte>(bytes(n))) {
        if (low || single)
            slots = 1;
        else if (algebraic(n, k))
            slots = std::min(64, 262144 / bytes(k));
        else
            slots = p > 256 || n > 16384 ? 1 : std::min(64, 32768 / bytes(k));
        list = nullptr;
        assert(word);
    }
    bool pinned(int i) const { return gate.opts.known_mask && i < k && get(gate.opts.known_mask, i); }
    int input(int i) const {
        if (pinned(i))
            return get(gate.opts.known_bits, i) ? -2048 : 2048;
        return y[i];
    }
    void hard() const {
        // Decide signs before Q4 conversion. A nonzero observation
        // can carry a reliable sign even when its Q4 cost rounds to zero.
        y.source.pack(0, n, word);
        if (gate.opts.known_mask)
            for (int i = 0; i < k; ++i)
                if (pinned(i) && get(word, i) != get(gate.opts.known_bits, i))
                    flip(word, i);
    }
    // Fixed bits contribute the same cost to every feasible word.
    // Exclude that constant from both the metrics and work estimates.
    int measure(int *peak = nullptr) const {
        int value = 0, largest = 0;
        int i = 0;
#ifdef WIDE
        if (!peak && !y.repeat && y.soft && !gate.opts.known_mask) {
            auto sum = _mm512_setzero_si512();
            for (; i + 64 <= n; i += 64) {
                Word hard;
                memcpy(&hard, word + i / 8, sizeof(hard));
                auto q = _mm512_max_epi8(_mm512_loadu_si512(y.soft + i), _mm512_set1_epi8(-127));
                auto v = _mm512_maskz_abs_epi8(hard ^ _mm512_movepi8_mask(q), q);
                sum = _mm512_add_epi64(sum, _mm512_sad_epu8(v, _mm512_setzero_si512()));
            }
            value = int(_mm512_reduce_add_epi64(sum));
        }
#endif
        for (; i < n; ++i) {
            int q = y[i];
            if (get(word, i) != (q < 0) && !pinned(i)) {
                value += std::abs(q);
                largest = std::max(largest, std::abs(q));
            }
        }
        if (peak)
            *peak = largest;
        return value;
    }
    void trim() const {
        if (k % 8)
            word[k / 8] &= (1 << (k % 8)) - 1;
    }
    Byte *entry(int i) const { return list + i * (stride ? stride : bytes(k)); }
    void save(int value) {
        if (value >= bound)
            return;
        Byte tail = word[(k - 1) / 8];
        trim();
        // In one slot, even a duplicate can block the next distinct word.
        if (slots == 1 && !single && gate.diag.verify_calls && gate.rejected(gate.fingerprint(word))) {
            word[(k - 1) / 8] = tail;
            return;
        }
        assert(!stride);
        remember(word, bytes(k), value);
        word[(k - 1) / 8] = tail;
    }
    void remember(const Byte *src, int width, int value) {
        for (int i = 0; i < used; ++i)
            if (cost[i] == value && !memcmp(entry(i), src, width))
                return;
        int at = used < slots ? used++ : worst;
        memcpy(entry(at), src, width);
        cost[at] = value;
        sent &= ~bit(at);
        best = std::min(best, value);
        if (used == slots) {
            worst = 0;
            for (int i = 1; i < used; ++i)
                if (cost[i] > cost[worst])
                    worst = i;
            bound = cost[worst];
        }
    }
    bool emit(int count) {
        while (count-- > 0) {
            int j = -1;
            for (int i = 0; i < used; ++i)
                if (!(sent & bit(i)) && (j < 0 || cost[i] < cost[j]))
                    j = i;
            if (j < 0)
                break;
            sent |= bit(j);
            Byte *out = entry(j);
            if (stride) {
                auto ids = reinterpret_cast<const Id *>(out);
                hard();
                for (int a = 1; a <= ids[0]; ++a)
                    flip(word, ids[a]);
                trim();
                out = word;
            }
            if (gate.offer(out))
                return true;
            if (slots == 1) {
                // A rejection retires this entry and its pruning bound.
                used = 0;
                bound = INT_MAX;
            }
        }
        return false;
    }
    // Estimate self-information in Q4 metric units. This controls effort
    // only. It cannot accept a word or bypass the verification callback.
    int allowance() const {
        static constexpr uint16_t penalty[] = {
            1420, 1296, 1180, 1071, 971, 878, 792, 714, 642, 576, 516, 462, 412, 368, 328, 292, 260, 231, 205,
            182,  162,  143,  127,  112, 100, 88,  78,  69,  61,  54,  48,  42,  37,  33,  29,  26,  23,  20,
            18,   16,   14,   12,   11,  9,   8,   7,   7,   6,   5,   4,   4,   3,   3,   3,   2,   2,   2,
            2,    1,    1,    1,    1,   1,   1,   1,   1,   1,   0,   0,   0,   0,   0,   0,   0,   0,   0};
        int sum = 0;
        for (int i = 0; i < n; ++i) {
            int a = std::abs(input(i));
            if (a < int(sizeof(penalty) / sizeof(*penalty)))
                sum += penalty[a];
        }
        return (p * 1420 - sum) / 256;
    }
};

inline void parity_syndrome(const Matrix &g, const Byte *word, Word *s) {
    int a = 0;
    for (int t = 0; t < g.p; ++t) {
        int r = g.index(t), b = get(word, g.k + r);
        if (g.lag && t >= 7)
            a ^= get(word, g.k + g.index(t - 7));
        if (a != b)
            s[r / 64] ^= bit(r);
        a = b;
    }
}

inline void syndrome(const Matrix &g, const Byte *word, Word *s) {
#ifdef WIDE
    if (g.z >= 4 && g.z <= 31) {
#else
    if (g.z >= 8 && g.z <= 31 && g.k >= 12000) {
#endif
        // Accumulate rotations before folding the wrap. Read each data
        // block once, including the shortened last block.
        Word row[Matrix::max_layers]{};
        for (int c = 0; c < g.blocks; ++c) {
            int i = c * g.z, len = std::min(g.z, g.k - i);
            // The full hard word includes at least 64 parity bits,
            // so even the final load is within the buffer.
            Word raw;
            memcpy(&raw, word + i / 8, sizeof(raw));
            Word v = (raw >> (i & 7)) & (0xffffffffu >> (32 - len));
            g.block(c, [&](int r, int turn) { row[r] ^= v << turn; });
        }
        memset(s, 0, words(g.p) * sizeof(Word));
        for (int r = 0; r < g.L; ++r) {
            int w = g.width(r), i = g.start(r), shift = i & 63;
            Word v = (row[r] ^ (row[r] >> w)) & (bit(w) - 1);
            s[i / 64] |= v << shift;
            if (shift + w > 64)
                s[i / 64 + 1] |= v >> (64 - shift);
        }
    } else
        g.reduce(word, s);
    parity_syndrome(g, word, s);
}

// For p=2,3,4 the register repeats every 3,7,15 columns. Fold in
// whole words so that the high tail of the final byte is never included.
static Bits short_parity(const BCH &code, int k, const Byte *word) {
    Word fold[15]{};
    int period = (1 << code.p) - 1, j = 0;
    for (int i = 0; i < k / 64; ++i) {
        Word v;
        memcpy(&v, word + 8 * i, 8);
        fold[j] ^= v;
        if (++j == period)
            j = 0;
    }
    Word tail = 0;
    memcpy(&tail, word + 8 * (k / 64), bytes(k % 64));
    fold[j] ^= tail & (bit(k) - 1);
    return code.parity(64 * period, reinterpret_cast<const Byte *>(fold));
}

// The two-word feedback bit is effectively unpredictable. Apply
// the same masked XOR on every step, even without a column cache.
template <class F> inline void bch_remainders(const BCH &code, int k, F visit) {
    Bits a = code.g, feedback = Bits::unit(code.degree);
    feedback ^= code.g;
    for (int i = 0; i < k; ++i) {
        visit(i, a);
        a = a.next();
        Word top = -Word(a.test(code.degree));
        a.lo ^= feedback.lo & top;
        a.hi ^= feedback.hi & top;
    }
}

template <class F> inline void bch_columns(const BCH &code, int k, F visit) {
    if (code.p <= 64)
        return code.data(k, visit);
    bch_remainders(code, k, [&](int i, Bits a) { visit(i, code.column(i, a)); });
}

// Generate the two-word columns and the hard syndrome together.
// Reuse them across the deterministic reliability permutations.
static __attribute__((noinline)) Bits collect(Receiver &f, const BCH &code) {
    Bits b{};
#ifdef WIDE
    if (f.p <= 64) {
        // high_word() still reads the upper array. Clear it once so
        // the one-word loop only stores and accumulates low words.
        memset(f.upper, 0, f.n * sizeof(*f.upper));
        code.data(f.k, [&](int i, Bits h) {
            f.all[i] = h.lo;
            b.lo ^= h.lo & -Word(get(f.word, i));
        });
        for (int r = 0; r < f.p; ++r)
            f.all[f.k + r] = bit(r);
        return b;
    }
#endif
    bch_columns(code, f.k, [&](int i, Bits h) {
        f.put_column(i, h);
        Word mask = -Word(get(f.word, i));
        b.lo ^= h.lo & mask;
        b.hi ^= h.hi & mask;
    });
    for (int r = 0; r < f.p; ++r)
        f.put_column(f.k + r, Bits::unit(r));
    return b;
}

// Keep the graph temporaries out of the algebraic collector. Inlining
// both here spills AVX-512 masks in the combined fast path.
static __attribute__((noinline)) int graph_syndrome(int n, int k, const Byte *word, Word *s) {
    const Matrix g(n, k);
    syndrome(g, word, s);
    return g.hub_degree;
}
static __attribute__((noinline)) int graph_locate(int n, int k, const Word *s, int weight) {
    return Matrix(n, k).locate(s, weight);
}

// A syndrome match gives a nearest word when its cost cannot exceed
// that of any two changes. At tiny redundancy multiple columns can match.
static __attribute__((noinline)) bool direct(Receiver &f, bool greedy, int &deferred) {
    Word s[64];
    int hub_degree = 0;
    if (algebraic(f.n, f.k)) {
        BCH code(f.n, f.k);
        Bits b = f.all ? collect(f, code)
                 : f.p <= 4 && (f.p == 2 || f.k >= 2048) ? short_parity(code, f.k, f.word)
                                            : code.parity(f.k, f.word);
        for (int i = 0; i < f.p; ++i)
            if (get(f.word, f.k + i))
                b ^= Bits::unit(i);
        if (f.all)
            f.check = b;
        s[0] = b.lo;
        s[1] = b.hi;
    } else
        hub_degree = graph_syndrome(f.n, f.k, f.word, s);
    int weight = 0;
    for (int j = 0; j < words(f.p); ++j)
        weight += __builtin_popcountll(s[j]);
    if (greedy) {
        if (weight)
            return false;
        for (int i = 0; i < f.n; ++i)
            if (!f.y.source[i])
                return false;
    }
    if (weight) {
        if (hub_degree && weight > 4 && weight != hub_degree)
            return false;
        auto minimum_pair = [&]() {
            int a = 256, b = 256;
            for (int i = 0; i < f.n; ++i) {
                int q = std::abs(f.input(i));
                if (q < b) {
                    b = std::max(a, q);
                    a = std::min(a, q);
                    if (b == 0)
                        break;
                }
            }
            return a + b;
        };
        // A graph syndrome names at most one column. Defer the two
        // minima until there is a possible correction to compare.
        int match = -1, cost = 127;
        auto test = [&](int i) {
            int c = std::abs(f.input(i));
            if (c <= cost && !f.pinned(i)) {
                match = i;
                cost = c;
            }
        };
        if (f.all) {
            for (int i = 0; i < f.k; ++i)
                if (f.all[i] == s[0] && f.high_word(i) == s[1])
                    test(i);
            if (weight == 1 && f.single)
                test(f.k + (s[0] ? first_set64(s[0]) : 64 + first_set64(s[1])));
        } else if (f.columns) {
            auto &c = *f.columns;
            c.syndrome = {s[0], f.p > 64 ? s[1] : 0};
            c.count = c.saturated = c.weak = 0;
            // Beyond 16384 there is no broad trial. The only unjittered
            // prefix has at most 112 information columns and p pivots.
            int keep = f.n > 16384 ? 112 + f.p : Receiver::Columns::window;
            BCH code(f.n, f.k);
            auto visit = [&](int i, Bits h) {
                c.add(i, h, std::abs(f.y[i]), keep);
                if (h.lo == s[0] && (f.p <= 64 || h.hi == s[1]))
                    test(i);
            };
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 4
            if (f.n > 16384 && code.p > 64) {
                // column() only adds bits at and above degree. Once the
                // saturated quota is full, a low remainder mismatch rules
                // out both uses of the column. Still advance both words.
                const Word mask = code.degree >= 64 ? ~Word(0) : (~Word(0) >> (64 - code.degree));
                const Word target = s[0] & mask;
                bch_remainders(code, f.k, [&](int i, Bits a) {
                    if (a.lo != target && c.saturated >= keep && std::abs(f.y[i]) == 127) {
                        ++c.saturated;
                        return;
                    }
                    visit(i, code.column(i, a));
                });
            } else
#endif
#if BOBCAT_FEC_TU_ISA == 4
                // Pass one reference. Copying the captured visitor here
                // generates a Q-register stack transfer on AArch64.
                bch_columns(code, f.k, [&](int i, Bits h) { visit(i, h); });
#else
                bch_columns(code, f.k, visit);
#endif
            for (int r = 0; r < f.p; ++r)
                c.add(f.k + r, Bits::unit(r), std::abs(f.y[f.k + r]), keep);
            if (weight == 1 && f.single)
                test(f.k + (s[0] ? first_set64(s[0]) : 64 + first_set64(s[1])));
        } else if (algebraic(f.n, f.k)) {
            bch_columns(BCH(f.n, f.k), f.k, [&](int i, Bits h) {
                if (h.lo == s[0] && h.hi == s[1])
                    test(i);
            });
            // With several attempts the systematic hard word has
            // already failed. A parity-only change would repeat it.
            if (weight == 1 && f.single)
                test(f.k + (s[0] ? first_set64(s[0]) : 64 + first_set64(s[1])));
        } else {
            int i = graph_locate(f.n, f.k, s, weight);
            if (i >= 0)
                test(i);
        }
        if (match < 0)
            return false;
        int pair = minimum_pair();
        if (!algebraic(f.n, f.k) && cost > pair) {
            // A strong impulse can cost more than a pair and lie outside
            // every BP trial. Keep its index while the graph borrows the
            // list storage. The systematic hard payload was tried already.
            if (!f.single && match < f.k)
                deferred = match;
            return false;
        }
        flip(f.word, match);
        // The syndrome can locate a saturated error outside every
        // reliability window. Retain the complete word and compare it
        // with the re-encoded choices before spending a lone call.
        if (cost > pair) {
            f.save(cost);
            return false;
        }
    }
    f.trim();
    return f.gate.offer(f.word);
}

// Equal-confidence hard observations can hide both errors outside the
// reliability window. Match complementary check columns in one word.
// The temporary table takes at most 22 KiB and expires before search.
static __attribute__((noinline)) bool pair_columns(Receiver &f, Arena mem) {
    auto *h = mem.take<Word>(f.n);
    auto *next = mem.take<Id>(f.n);
    auto *head = mem.take<Id>(1024);
    if (!h || !next || !head)
        return false;
    BCH(f.n, f.k).data(f.k, [&](int i, Bits b) { h[i] = b.lo; });
    for (int i = 0; i < f.p; ++i)
        h[f.k + i] = bit(i);
    Word s = 0;
    for (int i = 0; i < f.n; ++i)
        if (get(f.word, i))
            s ^= h[i];
    auto bucket = [](Word x) { return mix(uint32_t(x ^ (x >> 32))) & 1023; };
    memset(head, 0, 1024 * sizeof(Id));
    for (int i = 0; i < f.n; ++i) {
        const Word other = s ^ h[i];
        for (int j = head[bucket(other)]; j; j = next[j - 1]) {
            if (h[j - 1] == other) {
                flip(f.word, i);
                flip(f.word, j - 1);
                return true;
            }
        }
        auto &first = head[bucket(h[i])];
        next[i] = first;
        first = Id(i + 1);
    }
    return false;
}

// On a flat channel with exactly two weaker symbols, those two are
// the least expensive pair. Check all parity equations before offering.
static __attribute__((noinline)) bool short_pair(Receiver &f, Arena mem) {
    const int level = std::max(std::abs(f.y[0]), std::max(std::abs(f.y[1]), std::abs(f.y[2])));
    if (!level)
        return false;
    int weak[2], count = 0;
    for (int i = 0; i < f.n; ++i) {
        int a = std::abs(f.y[i]);
        if (a == level)
            continue;
        if (a > level || count == 2)
            return false;
        weak[count++] = i;
    }
    f.hard();
    if (!count && f.p <= 64 && algebraic(f.n, f.k)) {
        if (!pair_columns(f, mem))
            return false;
    } else if (count == 2 && !algebraic(f.n, f.k)) {
        flip(f.word, weak[0]);
        flip(f.word, weak[1]);
        Word s[64];
        graph_syndrome(f.n, f.k, f.word, s);
        for (int i = 0; i < words(f.p); ++i)
            if (s[i]) {
                f.hard();
                return false;
            }
    } else
        return false;
    f.trim();
    if (f.gate.offer(f.word))
        return true;
    f.hard();
    return false;
}

// Shift the check sums and leave posterior storage in place. Each arc visits contiguous
// symbols once. The two halves of the check buffer meet at the wrap.
struct Arc {
    Id base, turn;
};

// Packed checks the actual row counts before building any schedule.
static constexpr int layer_limit = 394;

inline int packed_turn(const Matrix &g, int c, int r) {
    int copy;
    uint32_t rows = g.layers(c, copy);
    int at = (copy || g.peg) ? __builtin_popcount(rows & ((1u << r) - 1u)) : 0;
    return g.turn(c, r, copy, at);
}

struct Beliefs {
    const Matrix &g;
    int first[Matrix::max_layers + 1]{};
    Arc *arc;
    Soft *x, *sum, *sign;
    Llr *msg;
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    // A block occurs once per layer. Cache the extrinsic values
    // contiguously to avoid a masked scatter followed by wider loads.
    Soft *row = nullptr;
    int cached = 0;
    void cache_row(Arena mem) {
        // refine() may have reused the entire previous cache for
        // its queue and saved BP state. Drop it before any early exit.
        cached = 0;
        row = nullptr;
        if (g.width(0) > 16)
            return;
        int count = 0;
        for (int r = 0; r < g.L; ++r)
            count = std::max(count, first[r + 1] - first[r]);
        // This buffer expires before the next search. It cannot
        // affect the choice of a basis or the number of trials.
        int w = g.width(0) <= 8 ? 8 : 16;
#ifndef WIDE
        // Cache both q and phi, with two padded check arrays before q.
        if (!mem.take<Soft>(64))
            return;
        w *= 2;
#endif
        cached = std::min(count, std::max(0, (mem.left / 2 - 32) / w));
#if BOBCAT_FEC_TU_ISA == 4
        // A partial cache leaves the remaining arcs on the scalar tail.
        // Keep the general NEON pass when a full layer does not fit.
        if (cached < count) {
            cached = 0;
            return;
        }
#endif
        row = mem.take<Soft>(w * cached + 32);
        if (!row)
            cached = 0;
        else
            row += ((64 - (uintptr_t(row) & 63)) & 63) / 2;
    }
#endif
    // When full messages fit, keep the posterior at the far end for
    // re-encoding. The schedule names only data arcs in each layer.
    // One byte encodes the number of absent columns and the rotation.
    // A skip marker covers a whole run of floor(255 / width) columns.
    Byte *schedule = nullptr;
    int at[Matrix::max_layers + 1]{};

    bool compressed(Arena m) {
        const int w = g.width(0);
        auto end = m.data + m.left;
        x = reinterpret_cast<Soft *>(end) - (g.k + g.p);
        msg = m.take<Llr>(g.edges());
        sum = m.take<Soft>(4 * w);
        if (!msg || !sum)
            return false;
        sign = sum + 2 * w;
        // Every marker accounts for at least floor(255 / w) of
        // the unoccupied row and block pairs.
        int size = g.data_links() + (g.L * g.blocks - g.data_links()) / (255 / w);
        schedule = m.take<Byte>(size);
        return schedule && m.data <= reinterpret_cast<Byte *>(x);
    }

    void compress() {
        int u = 0;
        for (int r = 0; r < g.L; r++) {
            at[r] = u;
            int prev = 0, w = g.width(r), skip = 255 / w;
            for (int c = 0; c < g.blocks; c++) {
                int copy;
                if (g.layers(c, copy) & (1u << r)) {
                    int gap = c - prev;
                    while (gap >= skip) {
                        schedule[u++] = 255;
                        gap -= skip;
                    }
                    schedule[u++] = Byte(gap * w + packed_turn(g, c, r));
                    prev = c + 1;
                }
            }
        }
        at[g.L] = u;
        assert(u <= g.data_links() + (g.L * g.blocks - g.data_links()) / (255 / g.width(0)));
    }

    template <int W = 0> __attribute__((always_inline)) void layer(int r) {
        int w = W ? W : g.width(r);
        int skip = 255 / w, prev = 0, count = 0;
        for (int i = at[r]; i < at[r + 1]; i++) {
            int d = schedule[i];
            if (d == 255) {
                prev += skip;
                continue;
            }
            int c = prev + d / w;
            assert(count < layer_limit);
            arc[count++] = {Id(c * g.z), Id(d % w)};
            prev = c + 1;
        }
        assert(count + 2 + g.lag <= layer_limit);
        arc[count++] = {Id(g.k + g.start(r)), 0};
        arc[count++] = {Id(g.k + g.start((r + g.L - 1) % g.L)), Id(!r)};
        if (g.lag)
            arc[count++] = {Id(g.k + g.start((r + g.L - 7) % g.L)), Id(r < 7)};
        first[r] = 0;
        first[r + 1] = count;
    }

    explicit Beliefs(const Matrix &g) : g(g) {}

    bool init(Arena &mem) {
        arc = mem.take<Arc>(g.links());
        x = mem.take<Soft>(g.k + g.p);
        msg = mem.take<Llr>(g.edges());
        sum = mem.take<Soft>(4 * g.width(0));
        if (!arc || !x || !msg || !sum)
            return false;
        sign = sum + 2 * g.width(0);
        int cursor[Matrix::max_layers];
        for (int c = 0; c < g.blocks; ++c)
            g.block(c, [&](int r, int) { ++first[r + 1]; });
        for (int r = 0; r < g.L; ++r) {
            cursor[r] = first[r];
            first[r + 1] += first[r] + 2 + g.lag;
        }
        for (int c = 0; c < g.blocks; ++c)
            g.block(c, [&](int r, int turn) { arc[cursor[r]++] = {Id(c * g.z), Id(turn)}; });
        for (int r = 0; r < g.L; ++r) {
            arc[cursor[r]++] = {Id(g.k + g.start(r)), 0};
            arc[cursor[r]++] = {Id(g.k + g.start((r + g.L - 1) % g.L)), Id(!r)};
            if (g.lag)
                arc[cursor[r]++] = {Id(g.k + g.start((r + g.L - 7) % g.L)), Id(r < 7)};
            assert(cursor[r] == first[r + 1]);
        }
        return true;
    }
    int length(int e, int r) const {
        if (arc[e].base < g.k)
            return std::min(g.z, g.k - arc[e].base);
        return g.width(r) - arc[e].turn;
    }
    void reset(const Receiver &f) const {
        int i = 0;
#ifdef WIDE
        if (f.y.soft && !f.y.repeat && !f.gate.opts.known_mask) {
            for (; i + 32 <= f.n; i += 32) {
                auto q = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(f.y.soft + i));
                _mm512_storeu_si512(x + i, _mm512_cvtepi8_epi16(_mm256_max_epi8(q, _mm256_set1_epi8(-127))));
            }
        }
#endif
        for (; i < f.n; ++i)
            x[i] = Soft(f.input(i));
        memset(msg, 0, g.edges());
    }
    // -512 log(tanh(m / 16)), saturated at 2048. The sum bound 8192
    // leaves ample room to remove any one contribution before inversion.
    static constexpr Soft phi[64] = {2048, 1420, 1067, 863, 720, 612, 525, 455, 395, 345, 302, 265, 232,
                                     204,  180,  158,  139, 123, 108, 96,  84,  74,  66,  58,  51,  45,
                                     40,   35,   31,   27,  24,  21,  19,  17,  15,  13,  11,  10,  9,
                                     8,    7,    6,    5,   5,   4,   4,   3,   3,   3,   2,   2,   2,
                                     2,    1,    1,    1,   1,   1,   1,   1,   1,   0,   0,   0};
    static constexpr Soft inv[64] = {76, 55, 50, 47, 44, 43, 41, 40, 39, 38, 37, 36, 36, 35, 34, 34,
                                     33, 33, 31, 29, 27, 25, 24, 23, 22, 21, 20, 19, 19, 18, 17, 17,
                                     16, 16, 16, 15, 15, 14, 13, 12, 11, 10, 9,  9,  8,  7,  7,  6,
                                     6,  6,  5,  5,  5,  4,  3,  2,  2,  1,  1,  1,  1,  1,  0,  0};
    static int lookup(int v) { return phi[std::min(std::abs(v), 63)]; }
    static constexpr int invert(int t) {
        const int lo = smaller(t, 16 + (t >> 3));
        const int hi = smaller(32 + (t >> 5), 48 + (t >> 7));
        return inv[smaller(smaller(lo, hi), 63)];
    }
#ifdef WIDE
    static __m512i lookup32(__m512i q) {
        auto mag = _mm512_min_epi16(_mm512_abs_epi16(q), _mm512_set1_epi16(63));
        return _mm512_permutex2var_epi16(_mm512_loadu_si512(phi), mag, _mm512_loadu_si512(phi + 32));
    }
    static __m512i update32(__m512i t, __m512i signs, __m512i m0, int damp) {
        auto i = _mm512_min_epi16(t, _mm512_set1_epi16(63));
        i = _mm512_min_epi16(i, _mm512_add_epi16(_mm512_srli_epi16(t, 3), _mm512_set1_epi16(16)));
        i = _mm512_min_epi16(i, _mm512_add_epi16(_mm512_srli_epi16(t, 5), _mm512_set1_epi16(32)));
        i = _mm512_min_epi16(i, _mm512_add_epi16(_mm512_srli_epi16(t, 7), _mm512_set1_epi16(48)));
        auto h = _mm512_permutex2var_epi16(_mm512_loadu_si512(inv), i, _mm512_loadu_si512(inv + 32));
        h = _mm512_mask_sub_epi16(h, _mm512_movepi16_mask(signs), _mm512_setzero_si512(), h);
        if (damp == 1 || damp == 2) {
            auto d = _mm512_sub_epi16(m0, h);
            d = _mm512_add_epi16(d, _mm512_srli_epi16(_mm512_srai_epi16(d, 15), damp == 2 ? 13 : 12));
            return _mm512_add_epi16(h, _mm512_srai_epi16(d, damp == 2 ? 3 : 4));
        }
        auto d = _mm512_mullo_epi16(_mm512_sub_epi16(m0, h), _mm512_set1_epi16(damp));
        // Signed division by 16 truncates towards zero.
        d = _mm512_add_epi16(d, _mm512_srli_epi16(_mm512_srai_epi16(d, 15), 12));
        h = _mm512_add_epi16(h, _mm512_srai_epi16(d, 4));
        return h;
    }
#endif
#if (BOBCAT_FEC_TU_ISA == 4) || (BOBCAT_FEC_TU_ISA == 5)
    // All entries beyond index 63 vanish. The high byte of phi
    // vanishes from index 12 onward. Table lookups outside their
    // ranges return zero, so unsigned saturating narrowing suffices.
    struct Tables {
        alignas(16) Byte lo[64]{}, high[16]{}, inv[64]{};
        constexpr Tables() {
            for (int i = 0; i < 64; ++i) {
                lo[i] = Byte(Beliefs::phi[i]);
                inv[i] = Byte(Beliefs::inv[i]);
                if (i < 16)
                    high[i] = Byte(Beliefs::phi[i] >> 8);
            }
        }
    };
#endif
#if BOBCAT_FEC_TU_ISA == 2
    // Pre-replicated 128-bit lanes + RIP-relative memory constants keep peak
    // live YMM count <= 8 out of 16 across GCC loops (0 %sfp vector spills).
    struct alignas(32) Tables {
        Byte lo[4][32]{};
        Byte high[32]{};
        Byte inv[4][32]{};
        Byte bias[32]{};
        Byte c16_8[32]{};
        Soft c63[16]{};
        Soft c8192[16]{};
        Soft c16[16]{};
        Soft c32[16]{};
        Soft c48[16]{};
        constexpr Tables() {
            for (int q = 0; q < 4; ++q) {
                for (int i = 0; i < 16; ++i) {
                    lo[q][i] = lo[q][16 + i] = Byte(Beliefs::phi[16 * q + i]);
                    inv[q][i] = inv[q][16 + i] = Byte(Beliefs::inv[16 * q + i]);
                }
            }
            for (int i = 0; i < 16; ++i) {
                high[i] = high[16 + i] = Byte(Beliefs::phi[i] >> 8);
                c63[i] = 63;
                c8192[i] = 8192;
                c16[i] = 16;
                c32[i] = 32;
                c48[i] = 48;
            }
            for (int i = 0; i < 32; ++i) {
                // The low nibble survives. Saturation sets the shuffle
                // disable bit for every byte outside this 16-entry slice.
                bias[i] = 112;
                c16_8[i] = 16;
            }
        }
    };
    static inline __m256i ld256_tbl(const void *p) {
#if defined(__GNUC__) && !defined(__clang__)
        __asm__("" : "+r"(p));
#endif
        return _mm256_load_si256(static_cast<const __m256i *>(p));
    }
    static inline __m256i lookup16_avx2(__m256i q, const Tables *tb) {
#if defined(__GNUC__) && !defined(__clang__)
        __asm__("" : "+r"(tb));
#endif
        __m256i mag = _mm256_min_epi16(_mm256_abs_epi16(q), ld256_tbl(tb->c63));
        __m256i u = _mm256_packus_epi16(mag, mag);
        __m256i m0 = _mm256_adds_epu8(u, ld256_tbl(tb->bias));
        __m256i lo_b = _mm256_shuffle_epi8(ld256_tbl(tb->lo[0]), m0);
        __m256i hi_b = _mm256_shuffle_epi8(ld256_tbl(tb->high), m0);
        __m256i d = _mm256_sub_epi8(u, ld256_tbl(tb->c16_8));
        lo_b = _mm256_or_si256(
            lo_b, _mm256_shuffle_epi8(ld256_tbl(tb->lo[1]),
                                      _mm256_adds_epu8(d, ld256_tbl(tb->bias))));
        d = _mm256_sub_epi8(d, ld256_tbl(tb->c16_8));
        lo_b = _mm256_or_si256(
            lo_b, _mm256_shuffle_epi8(ld256_tbl(tb->lo[2]),
                                      _mm256_adds_epu8(d, ld256_tbl(tb->bias))));
        d = _mm256_sub_epi8(d, ld256_tbl(tb->c16_8));
        lo_b = _mm256_or_si256(lo_b, _mm256_shuffle_epi8(ld256_tbl(tb->lo[3]), d));
        return _mm256_unpacklo_epi8(lo_b, hi_b);
    }
    template <int damp>
    static inline __m256i update16_avx2(__m256i t, __m256i signs, __m256i m0, const Tables *tb) {
#if defined(__GNUC__) && !defined(__clang__)
        __asm__("" : "+r"(tb));
#endif
        alignas(32) static constexpr Soft kDamp[16] = {damp, damp, damp, damp, damp, damp, damp, damp,
                                                       damp, damp, damp, damp, damp, damp, damp, damp};
        __m256i i = _mm256_min_epi16(t, ld256_tbl(tb->c63));
        i = _mm256_min_epi16(i, _mm256_add_epi16(_mm256_srli_epi16(t, 3), ld256_tbl(tb->c16)));
        i = _mm256_min_epi16(i, _mm256_add_epi16(_mm256_srli_epi16(t, 5), ld256_tbl(tb->c32)));
        i = _mm256_min_epi16(i, _mm256_add_epi16(_mm256_srli_epi16(t, 7), ld256_tbl(tb->c48)));
        __m256i u = _mm256_packus_epi16(i, i);
        __m256i mag_b = _mm256_shuffle_epi8(ld256_tbl(tb->inv[0]),
                                            _mm256_adds_epu8(u, ld256_tbl(tb->bias)));
        __m256i d = _mm256_sub_epi8(u, ld256_tbl(tb->c16_8));
        mag_b = _mm256_or_si256(
            mag_b, _mm256_shuffle_epi8(ld256_tbl(tb->inv[1]),
                                       _mm256_adds_epu8(d, ld256_tbl(tb->bias))));
        d = _mm256_sub_epi8(d, ld256_tbl(tb->c16_8));
        mag_b = _mm256_or_si256(
            mag_b, _mm256_shuffle_epi8(ld256_tbl(tb->inv[2]),
                                       _mm256_adds_epu8(d, ld256_tbl(tb->bias))));
        d = _mm256_sub_epi8(d, ld256_tbl(tb->c16_8));
        mag_b = _mm256_or_si256(mag_b, _mm256_shuffle_epi8(ld256_tbl(tb->inv[3]), d));
        __m256i mag = _mm256_unpacklo_epi8(mag_b, _mm256_setzero_si256());
        __m256i neg = _mm256_srai_epi16(signs, 15);
        __m256i h = _mm256_sub_epi16(_mm256_xor_si256(mag, neg), neg);
        __m256i dv = _mm256_mullo_epi16(_mm256_sub_epi16(m0, h), ld256_tbl(kDamp));
        dv = _mm256_add_epi16(dv, _mm256_srli_epi16(_mm256_srai_epi16(dv, 15), 12));
        return _mm256_add_epi16(h, _mm256_srai_epi16(dv, 4));
    }
#elif BOBCAT_FEC_TU_ISA == 1
    struct alignas(16) Tables {
        Byte lo[4][16]{};
        Byte high[16]{};
        Byte inv[4][16]{};
        Byte c15[16]{};
        Byte c16_8[16]{};
        Soft c63[8]{};
        Soft c8192[8]{};
        Soft c16[8]{};
        Soft c32[8]{};
        Soft c48[8]{};
        constexpr Tables() {
            for (int q = 0; q < 4; ++q) {
                for (int i = 0; i < 16; ++i) {
                    lo[q][i] = Byte(Beliefs::phi[16 * q + i]);
                    inv[q][i] = Byte(Beliefs::inv[16 * q + i]);
                }
            }
            for (int i = 0; i < 16; ++i) {
                high[i] = Byte(Beliefs::phi[i] >> 8);
                c15[i] = 15;
                c16_8[i] = 16;
            }
            for (int i = 0; i < 8; ++i) {
                c63[i] = 63;
                c8192[i] = 8192;
                c16[i] = 16;
                c32[i] = 32;
                c48[i] = 48;
            }
        }
    };
    static inline __m128i ld128_tbl(const void *p) {
#if defined(__GNUC__) && !defined(__clang__)
        __asm__("" : "+r"(p));
#endif
        return _mm_load_si128(static_cast<const __m128i *>(p));
    }
    static inline __m128i lookup8_ssse3(__m128i q, const Tables *tb) {
#if defined(__GNUC__) && !defined(__clang__)
        __asm__("" : "+r"(tb));
#endif
        __m128i mag = _mm_min_epi16(_mm_abs_epi16(q), ld128_tbl(tb->c63));
        __m128i u = _mm_packus_epi16(mag, mag);
        __m128i m0 = _mm_or_si128(u, _mm_cmpgt_epi8(u, ld128_tbl(tb->c15)));
        __m128i lo_b = _mm_shuffle_epi8(ld128_tbl(tb->lo[0]), m0);
        __m128i hi_b = _mm_shuffle_epi8(ld128_tbl(tb->high), m0);
        __m128i d = _mm_sub_epi8(u, ld128_tbl(tb->c16_8));
        lo_b = _mm_or_si128(lo_b, _mm_shuffle_epi8(ld128_tbl(tb->lo[1]),
                                                   _mm_or_si128(d, _mm_cmpgt_epi8(d, ld128_tbl(tb->c15)))));
        d = _mm_sub_epi8(d, ld128_tbl(tb->c16_8));
        lo_b = _mm_or_si128(lo_b, _mm_shuffle_epi8(ld128_tbl(tb->lo[2]),
                                                   _mm_or_si128(d, _mm_cmpgt_epi8(d, ld128_tbl(tb->c15)))));
        d = _mm_sub_epi8(d, ld128_tbl(tb->c16_8));
        lo_b = _mm_or_si128(lo_b, _mm_shuffle_epi8(ld128_tbl(tb->lo[3]), d));
        return _mm_unpacklo_epi8(lo_b, hi_b);
    }
    template <int damp>
    static inline __m128i update8_ssse3(__m128i t, __m128i signs, __m128i m0, const Tables *tb) {
#if defined(__GNUC__) && !defined(__clang__)
        __asm__("" : "+r"(tb));
#endif
        alignas(16) static constexpr Soft kDamp[8] = {damp, damp, damp, damp, damp, damp, damp, damp};
        __m128i i = _mm_min_epi16(t, ld128_tbl(tb->c63));
        i = _mm_min_epi16(i, _mm_add_epi16(_mm_srli_epi16(t, 3), ld128_tbl(tb->c16)));
        i = _mm_min_epi16(i, _mm_add_epi16(_mm_srli_epi16(t, 5), ld128_tbl(tb->c32)));
        i = _mm_min_epi16(i, _mm_add_epi16(_mm_srli_epi16(t, 7), ld128_tbl(tb->c48)));
        __m128i u = _mm_packus_epi16(i, i);
        __m128i mag_b =
            _mm_shuffle_epi8(ld128_tbl(tb->inv[0]), _mm_or_si128(u, _mm_cmpgt_epi8(u, ld128_tbl(tb->c15))));
        __m128i d = _mm_sub_epi8(u, ld128_tbl(tb->c16_8));
        mag_b = _mm_or_si128(mag_b, _mm_shuffle_epi8(ld128_tbl(tb->inv[1]),
                                                     _mm_or_si128(d, _mm_cmpgt_epi8(d, ld128_tbl(tb->c15)))));
        d = _mm_sub_epi8(d, ld128_tbl(tb->c16_8));
        mag_b = _mm_or_si128(mag_b, _mm_shuffle_epi8(ld128_tbl(tb->inv[2]),
                                                     _mm_or_si128(d, _mm_cmpgt_epi8(d, ld128_tbl(tb->c15)))));
        d = _mm_sub_epi8(d, ld128_tbl(tb->c16_8));
        mag_b = _mm_or_si128(mag_b, _mm_shuffle_epi8(ld128_tbl(tb->inv[3]), d));
        __m128i mag = _mm_unpacklo_epi8(mag_b, _mm_setzero_si128());
        __m128i neg = _mm_srai_epi16(signs, 15);
        __m128i h = _mm_sub_epi16(_mm_xor_si128(mag, neg), neg);
        __m128i dv = _mm_mullo_epi16(_mm_sub_epi16(m0, h), ld128_tbl(kDamp));
        dv = _mm_add_epi16(dv, _mm_srli_epi16(_mm_srai_epi16(dv, 15), 12));
        return _mm_add_epi16(h, _mm_srai_epi16(dv, 4));
    }
#elif BOBCAT_FEC_TU_ISA == 4
    static int16x8_t lookup8(int16x8_t q, uint8x16x4_t lo, uint8x16_t high) {
        auto index = vqmovun_s16(vabsq_s16(q));
        auto a = vqtbl4_u8(lo, index), b = vqtbl1_u8(high, index);
        return vreinterpretq_s16_u16(vaddq_u16(vmovl_u8(a), vshll_n_u8(b, 8)));
    }
    static int16x8_t index8(int16x8_t t) {
        auto i = vminq_s16(t, vaddq_s16(vshrq_n_s16(t, 3), vdupq_n_s16(16)));
        i = vminq_s16(i, vaddq_s16(vshrq_n_s16(t, 5), vdupq_n_s16(32)));
        i = vminq_s16(i, vaddq_s16(vshrq_n_s16(t, 7), vdupq_n_s16(48)));
        return i;
    }
    template <int damp> static int16x8_t finish8(int16x8_t mag, int16x8_t signs, int16x8_t m) {
        auto neg = vshrq_n_s16(signs, 15);
        auto h = vsubq_s16(veorq_s16(mag, neg), neg);
        auto d = vmulq_n_s16(vsubq_s16(m, h), damp);
        d = vaddq_s16(d, vandq_s16(vshrq_n_s16(d, 15), vdupq_n_s16(15)));
        return vaddq_s16(h, vshrq_n_s16(d, 4));
    }
    template <int damp>
    static int16x8_t update8(int16x8_t t, int16x8_t signs, int16x8_t m, uint8x16x4_t inv) {
        auto i = index8(t);
        auto mag = vreinterpretq_s16_u16(vmovl_u8(vqtbl4_u8(inv, vqmovun_s16(i))));
        return finish8<damp>(mag, signs, m);
    }
#elif BOBCAT_FEC_TU_ISA == 5
    static inline v128_t tbl64_wasm(v128_t u, v128_t t0, v128_t t1, v128_t t2, v128_t t3) {
        const v128_t r0 = wasm_i8x16_swizzle(t0, u);
        const v128_t r1 = wasm_i8x16_swizzle(t1, wasm_i8x16_sub(u, wasm_i8x16_splat(16)));
        const v128_t r2 = wasm_i8x16_swizzle(t2, wasm_i8x16_sub(u, wasm_i8x16_splat(32)));
        const v128_t r3 = wasm_i8x16_swizzle(t3, wasm_i8x16_sub(u, wasm_i8x16_splat(48)));
        return wasm_v128_or(wasm_v128_or(r0, r1), wasm_v128_or(r2, r3));
    }
    static inline v128_t piece8_wasm(v128_t t) {
        v128_t i = wasm_i16x8_min(t, wasm_i16x8_splat(63));
        i = wasm_i16x8_min(i, wasm_i16x8_add(wasm_u16x8_shr(t, 3), wasm_i16x8_splat(16)));
        i = wasm_i16x8_min(i, wasm_i16x8_add(wasm_u16x8_shr(t, 5), wasm_i16x8_splat(32)));
        return wasm_i16x8_min(i, wasm_i16x8_add(wasm_u16x8_shr(t, 7), wasm_i16x8_splat(48)));
    }
    template <int damp> static inline v128_t finish8_wasm(v128_t mag, v128_t signs, v128_t m0) {
        const v128_t neg = wasm_i16x8_shr(signs, 15);
        const v128_t h = wasm_i16x8_sub(wasm_v128_xor(mag, neg), neg);
        v128_t d = wasm_i16x8_mul(wasm_i16x8_sub(m0, h), wasm_i16x8_splat(damp));
        d = wasm_i16x8_add(d, wasm_u16x8_shr(wasm_i16x8_shr(d, 15), 12));
        return wasm_i16x8_add(h, wasm_i16x8_shr(d, 4));
    }
#endif
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 5
    // One posterior per lane. All three tables vanish at index 63,
    // and only phi needs a high byte (for indices below 12).
    struct Lanes : BP<Soft> {
        using Half = Llr __attribute__((vector_size(L)));
        struct Bytes {
            alignas(16) Byte low[64]{}, high[16]{};
            constexpr Bytes(const Soft *t) {
                for (int i = 0; i < 64; ++i)
                    low[i] = Byte(t[i]);
                for (int i = 0; i < 16; ++i)
                    high[i] = Byte(t[i] >> 8);
            }
        };
        static V extend(const Llr *m) {
#if BOBCAT_FEC_TU_ISA == 1
            auto raw = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m));
            return (V)_mm_srai_epi16(_mm_unpacklo_epi8(raw, raw), 8);
#elif BOBCAT_FEC_TU_ISA == 2
            return (V)_mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m)));
#else
            Half h;
            memcpy(&h, m, sizeof h);
            return __builtin_convertvector(h, V);
#endif
        }
        static void narrow(Llr *m, V q) {
#if BOBCAT_FEC_TU_ISA == 1
            auto h = _mm_packs_epi16((__m128i)q, (__m128i)q);
            _mm_storel_epi64(reinterpret_cast<__m128i *>(m), h);
#elif BOBCAT_FEC_TU_ISA == 2
            auto h =
                _mm_packs_epi16(_mm256_castsi256_si128((__m256i)q), _mm256_extracti128_si256((__m256i)q, 1));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(m), h);
#else
            auto h = __builtin_convertvector(q, Half);
            memcpy(m, &h, sizeof h);
#endif
        }
        template <bool wide = false> static V read(V index, const Bytes &t) {
#if BOBCAT_FEC_TU_ISA == 1
            const Byte *lp = t.low, *hp = t.high;
            int one16 = 0x10101010, bias70 = 0x70707070, cap63 = 63;
#if defined(__GNUC__) && !defined(__clang__)
            __asm__("" : "+r"(lp), "+r"(hp), "+r"(one16), "+r"(bias70), "+r"(cap63));
#endif
            __m128i clamped = _mm_min_epi16((__m128i)index, _mm_set1_epi16(short(cap63)));
            __m128i z = _mm_setzero_si128();
            __m128i u = _mm_packus_epi16(clamped, z);
            __m128i c70 = _mm_set1_epi32(bias70), c16 = _mm_set1_epi32(one16);
            __m128i hi_b = z;
            if constexpr (wide)
                hi_b = _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(hp)),
                                        _mm_adds_epu8(u, c70));
            __m128i lo_b = _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(lp)),
                                            _mm_adds_epu8(u, c70));
            u = _mm_sub_epi8(u, c16);
            lo_b = _mm_or_si128(lo_b,
                                _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(lp + 16)),
                                                 _mm_adds_epu8(u, c70)));
            u = _mm_sub_epi8(u, c16);
            lo_b = _mm_or_si128(lo_b,
                                _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(lp + 32)),
                                                 _mm_adds_epu8(u, c70)));
            u = _mm_sub_epi8(u, c16);
            lo_b = _mm_or_si128(lo_b,
                                _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(lp + 48)),
                                                 _mm_adds_epu8(u, c70)));
            return (V)_mm_unpacklo_epi8(lo_b, hi_b);
#elif BOBCAT_FEC_TU_ISA == 2
            const Byte *lp = t.low, *hp = t.high;
            int one16 = 0x10101010, bias70 = 0x70707070, cap63 = 63;
#if defined(__GNUC__) && !defined(__clang__)
            __asm__("" : "+r"(lp), "+r"(hp), "+r"(one16), "+r"(bias70), "+r"(cap63));
#endif
            __m256i clamped = _mm256_min_epi16((__m256i)index, _mm256_set1_epi16(short(cap63)));
            __m256i z = _mm256_setzero_si256();
            __m256i u = _mm256_packus_epi16(clamped, z);
            __m256i c70 = _mm256_set1_epi32(bias70), c16 = _mm256_set1_epi32(one16);
            auto bcast = [](const Byte *p) {
                return _mm256_broadcastsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i *>(p)));
            };
            __m256i hi_b = z;
            if constexpr (wide)
                hi_b = _mm256_shuffle_epi8(bcast(hp), _mm256_adds_epu8(u, c70));
            __m256i lo_b = _mm256_shuffle_epi8(bcast(lp), _mm256_adds_epu8(u, c70));
            u = _mm256_sub_epi8(u, c16);
            lo_b = _mm256_or_si256(lo_b, _mm256_shuffle_epi8(bcast(lp + 16), _mm256_adds_epu8(u, c70)));
            u = _mm256_sub_epi8(u, c16);
            lo_b = _mm256_or_si256(lo_b, _mm256_shuffle_epi8(bcast(lp + 32), _mm256_adds_epu8(u, c70)));
            u = _mm256_sub_epi8(u, c16);
            lo_b = _mm256_or_si256(lo_b, _mm256_shuffle_epi8(bcast(lp + 48), _mm256_adds_epu8(u, c70)));
            return (V)_mm256_unpacklo_epi8(lo_b, hi_b);
#elif BOBCAT_FEC_TU_ISA == 4
            auto j = vqmovun_s16(index);
            auto x = vqtbl4_u8(vld1q_u8_x4(t.low), j);
            auto result = vmovl_u8(x);
            if constexpr (wide)
                result = vaddq_u16(result, vshll_n_u8(vqtbl1_u8(vld1q_u8(t.high), j), 8));
            return vreinterpretq_s16_u16(result);
#else
            auto j = wasm_u8x16_narrow_i16x8(index, index);
            auto chunk = [&](int i) {
                return wasm_i8x16_swizzle(wasm_v128_load(t.low + i), wasm_i8x16_sub(j, wasm_i8x16_splat(i)));
            };
            auto x = wasm_v128_or(wasm_v128_or(chunk(0), chunk(16)), wasm_v128_or(chunk(32), chunk(48)));
            if constexpr (!wide)
                return (V)wasm_u16x8_extend_low_u8x16(x);
            auto y = wasm_i8x16_swizzle(wasm_v128_load(t.high), j);
            return (V)wasm_i8x16_shuffle(x, y, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23);
#endif
        }
        static V lookup(V q) {
            static constexpr Bytes t(phi);
            return read<true>(mag(q), t);
        }
        static V invert(V t) {
            static constexpr Bytes table(inv);
#if BOBCAT_FEC_TU_ISA == 2 && defined(__GNUC__) && !defined(__clang__)
            int step16 = 16;
            __asm__("" : "+r"(step16));
            V c16 = val(step16), c32 = c16 + c16;
            auto i = lo(t, (t >> 3) + c16);
            i = lo(i, (t >> 5) + c32);
            i = lo(i, (t >> 7) + c32 + c16);
            return read(i, table);
#else
            auto i = lo(t, (t >> 3) + val(16));
            i = lo(i, (t >> 5) + val(32));
            i = lo(i, (t >> 7) + val(48));
            return read(i, table);
#endif
        }
        template <int damp> static V update(V t, V sign, V prev) {
            auto h = invert(t);
            h = sign < val(0) ? -h : h;
#if BOBCAT_FEC_TU_ISA == 2 && defined(__GNUC__) && !defined(__clang__)
            int m15 = 15, dm = damp;
            __asm__("" : "+r"(m15), "+r"(dm));
            auto d = (prev - h) * val(dm);
            return h + ((d + ((d >> 15) & val(m15))) >> 4);
#else
            auto d = (prev - h) * val(damp);
            return h + ((d + ((d >> 15) & val(15))) >> 4);
#endif
        }
    };
#endif
    template <bool write, int damp>
#if (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 4) ||                      \
    (BOBCAT_FEC_TU_ISA == 5)
    __attribute__((noinline))
#endif
    inline Llr *
    pass(int r, Llr *m) const {
#if (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 4) ||                      \
    (BOBCAT_FEC_TU_ISA == 5)
        static constexpr Tables table;
#endif
#if BOBCAT_FEC_TU_ISA == 4
        auto lo = vld1q_u8_x4(table.lo), inv = vld1q_u8_x4(table.inv);
        auto high = vld1q_u8(table.high);
#elif BOBCAT_FEC_TU_ISA == 5
        const v128_t lo0 = wasm_v128_load(table.lo + 0), lo1 = wasm_v128_load(table.lo + 16),
                     lo2 = wasm_v128_load(table.lo + 32), lo3 = wasm_v128_load(table.lo + 48),
                     hi0 = wasm_v128_load(table.high);
        const v128_t inv0 = wasm_v128_load(table.inv + 0), inv1 = wasm_v128_load(table.inv + 16),
                     inv2 = wasm_v128_load(table.inv + 32), inv3 = wasm_v128_load(table.inv + 48);
#endif
        for (int e = first[r]; e < first[r + 1]; ++e) {
            auto *v = x + arc[e].base;
            auto *a = sum + arc[e].turn;
            auto *b = sign + arc[e].turn;
            int len = length(e, r);
            int j = 0;
#ifdef WIDE
            for (; j < len; j += 32) {
                int count = std::min(32, len - j);
                __mmask32 lanes = 0xffffffffu >> (32 - count);
                auto q = _mm512_maskz_loadu_epi16(lanes, v + j);
                auto m0 = _mm512_cvtepi8_epi16(_mm256_maskz_loadu_epi8(lanes, m + j));
                auto s = _mm512_maskz_loadu_epi16(lanes, a + j);
                auto signs = _mm512_maskz_loadu_epi16(lanes, b + j);
                if constexpr (!write)
                    q = _mm512_sub_epi16(q, m0);
                auto p = lookup32(q);
                signs = _mm512_xor_si512(signs, q);
                if constexpr (!write) {
                    s = _mm512_min_epi16(_mm512_add_epi16(s, p), _mm512_set1_epi16(8192));
                    _mm512_mask_storeu_epi16(a + j, lanes, s);
                    _mm512_mask_storeu_epi16(b + j, lanes, signs);
                } else {
                    auto t = _mm512_sub_epi16(s, p);
                    auto h = update32(t, signs, m0, damp);
                    q = _mm512_add_epi16(q, h);
                    _mm512_mask_cvtepi16_storeu_epi8(m + j, lanes, h);
                }
                _mm512_mask_storeu_epi16(v + j, lanes, q);
            }
#else
#if BOBCAT_FEC_TU_ISA == 2
            for (; j + 16 <= len; j += 16) {
                __m256i x0 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(v + j));
                __m256i prev =
                    _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m + j)));
                if constexpr (!write) {
                    __m256i q = _mm256_sub_epi16(x0, prev);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(v + j), q);
                    _mm256_storeu_si256(
                        reinterpret_cast<__m256i *>(b + j),
                        _mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + j)), q));
                    __m256i p = lookup16_avx2(q, &table);
                    __m256i mag = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + j));
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(a + j),
                                        _mm256_min_epi16(_mm256_add_epi16(mag, p), ld256_tbl(table.c8192)));
                } else {
                    __m256i p = lookup16_avx2(x0, &table);
                    __m256i t =
                        _mm256_sub_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(a + j)), p);
                    __m256i sgn =
                        _mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + j)), x0);
                    __m256i h = update16_avx2<damp>(t, sgn, prev, &table);
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(v + j), _mm256_add_epi16(x0, h));
                    __m256i pk = _mm256_permute4x64_epi64(_mm256_packs_epi16(h, h), 0xD8);
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(m + j), _mm256_castsi256_si128(pk));
                }
            }
#elif BOBCAT_FEC_TU_ISA == 1
            for (; j + 8 <= len; j += 8) {
                __m128i x0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(v + j));
                __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m + j));
                __m128i prev = _mm_srai_epi16(_mm_unpacklo_epi8(raw, raw), 8);
                if constexpr (!write) {
                    __m128i q = _mm_sub_epi16(x0, prev);
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(v + j), q);
                    _mm_storeu_si128(
                        reinterpret_cast<__m128i *>(b + j),
                        _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(b + j)), q));
                    __m128i p = lookup8_ssse3(q, &table);
                    __m128i mag = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a + j));
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(a + j),
                                     _mm_min_epi16(_mm_add_epi16(mag, p), ld128_tbl(table.c8192)));
                } else {
                    __m128i p = lookup8_ssse3(x0, &table);
                    __m128i t = _mm_sub_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(a + j)), p);
                    __m128i sgn =
                        _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(b + j)), x0);
                    __m128i h = update8_ssse3<damp>(t, sgn, prev, &table);
                    _mm_storeu_si128(reinterpret_cast<__m128i *>(v + j), _mm_add_epi16(x0, h));
                    _mm_storel_epi64(reinterpret_cast<__m128i *>(m + j), _mm_packs_epi16(h, h));
                }
            }
#elif BOBCAT_FEC_TU_ISA == 4
            for (; j + 8 <= len; j += 8) {
                auto x0 = vld1q_s16(v + j);
                auto prev = vmovl_s8(vld1_s8(m + j));
                auto mag = vld1q_s16(a + j), sgn = vld1q_s16(b + j);
                if constexpr (!write) {
                    auto q = vsubq_s16(x0, prev);
                    vst1q_s16(v + j, q);
                    mag = vminq_s16(vaddq_s16(mag, lookup8(q, lo, high)), vdupq_n_s16(8192));
                    vst1q_s16(a + j, mag);
                    vst1q_s16(b + j, veorq_s16(sgn, q));
                } else {
                    auto h =
                        update8<damp>(vsubq_s16(mag, lookup8(x0, lo, high)), veorq_s16(sgn, x0), prev, inv);
                    vst1q_s16(v + j, vaddq_s16(x0, h));
                    vst1_s8(m + j, vmovn_s16(h));
                }
            }
            // A 12-column arc leaves four symbols in the general pass.
            // All table operations are lane-local. Never read or store
            // padding in the next arc, even on a shortened last block.
            if (j + 4 <= len) {
                auto load4 = [](const Soft *p) { return vcombine_s16(vld1_s16(p), vdup_n_s16(0)); };
                int8x8_t raw{};
                memcpy(&raw, m + j, 4);
                auto prev = vmovl_s8(raw);
                auto x0 = load4(v + j), mag = load4(a + j), sgn = load4(b + j);
                if constexpr (!write) {
                    auto q = vsubq_s16(x0, prev);
                    mag = vminq_s16(vaddq_s16(mag, lookup8(q, lo, high)), vdupq_n_s16(8192));
                    vst1_s16(v + j, vget_low_s16(q));
                    vst1_s16(a + j, vget_low_s16(mag));
                    vst1_s16(b + j, vget_low_s16(veorq_s16(sgn, q)));
                } else {
                    auto h =
                        update8<damp>(vsubq_s16(mag, lookup8(x0, lo, high)), veorq_s16(sgn, x0), prev, inv);
                    vst1_s16(v + j, vget_low_s16(vaddq_s16(x0, h)));
                    raw = vmovn_s16(h);
                    memcpy(m + j, &raw, 4);
                }
                j += 4;
            }
#elif BOBCAT_FEC_TU_ISA == 5
            const v128_t c63 = wasm_i16x8_splat(63), c8192 = wasm_i16x8_splat(8192);
            for (; j + 16 <= len; j += 16) {
                const v128_t m_raw = wasm_v128_load(m + j);
                const v128_t prev0 = wasm_i16x8_extend_low_i8x16(m_raw);
                const v128_t prev1 = wasm_i16x8_extend_high_i8x16(m_raw);
                v128_t x0 = wasm_v128_load(v + j), x1 = wasm_v128_load(v + j + 8);
                if constexpr (!write) {
                    x0 = wasm_i16x8_sub(x0, prev0);
                    x1 = wasm_i16x8_sub(x1, prev1);
                    wasm_v128_store(v + j, x0);
                    wasm_v128_store(v + j + 8, x1);
                }
                const v128_t mag0 = wasm_i16x8_min(wasm_i16x8_abs(x0), c63);
                const v128_t mag1 = wasm_i16x8_min(wasm_i16x8_abs(x1), c63);
                const v128_t u = wasm_u8x16_narrow_i16x8(mag0, mag1);
                const v128_t lo_b = tbl64_wasm(u, lo0, lo1, lo2, lo3);
                const v128_t hi_b = wasm_i8x16_swizzle(hi0, u);
                const v128_t p0 = wasm_v128_or(wasm_u16x8_extend_low_u8x16(lo_b),
                                               wasm_i16x8_shl(wasm_u16x8_extend_low_u8x16(hi_b), 8));
                const v128_t p1 = wasm_v128_or(wasm_u16x8_extend_high_u8x16(lo_b),
                                               wasm_i16x8_shl(wasm_u16x8_extend_high_u8x16(hi_b), 8));
                const v128_t s0 = wasm_v128_load(a + j), s1 = wasm_v128_load(a + j + 8);
                const v128_t g0 = wasm_v128_load(b + j), g1 = wasm_v128_load(b + j + 8);
                if constexpr (!write) {
                    wasm_v128_store(a + j, wasm_i16x8_min(wasm_i16x8_add(s0, p0), c8192));
                    wasm_v128_store(a + j + 8, wasm_i16x8_min(wasm_i16x8_add(s1, p1), c8192));
                    wasm_v128_store(b + j, wasm_v128_xor(g0, x0));
                    wasm_v128_store(b + j + 8, wasm_v128_xor(g1, x1));
                } else {
                    const v128_t i0 = piece8_wasm(wasm_i16x8_sub(s0, p0));
                    const v128_t i1 = piece8_wasm(wasm_i16x8_sub(s1, p1));
                    const v128_t ib = tbl64_wasm(wasm_u8x16_narrow_i16x8(i0, i1), inv0, inv1, inv2, inv3);
                    const v128_t h0 =
                        finish8_wasm<damp>(wasm_u16x8_extend_low_u8x16(ib), wasm_v128_xor(g0, x0), prev0);
                    const v128_t h1 =
                        finish8_wasm<damp>(wasm_u16x8_extend_high_u8x16(ib), wasm_v128_xor(g1, x1), prev1);
                    wasm_v128_store(v + j, wasm_i16x8_add(x0, h0));
                    wasm_v128_store(v + j + 8, wasm_i16x8_add(x1, h1));
                    wasm_v128_store(m + j, wasm_i8x16_narrow_i16x8(h0, h1));
                }
            }
#endif
            for (; j < len; ++j) {
                if constexpr (!write) {
                    int q = v[j] - m[j];
                    v[j] = Soft(q);
                    a[j] = Soft(std::min(8192, a[j] + lookup(q)));
                    b[j] ^= v[j];
                } else {
                    int q = v[j], h = invert(a[j] - lookup(q));
                    if ((b[j] ^ q) < 0)
                        h = -h;
                    h += (m[j] - h) * damp / 16;
                    v[j] = Soft(q + h);
                    m[j] = Llr(h);
                }
            }
#endif
            m += len;
        }
        return m;
    }
#ifdef WIDE
    template <int W> static __m512i gather(const Soft *x, const Arc *a) {
        if constexpr (W == 16) {
            auto q = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(x + a[0].base));
            auto p = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(x + a[1].base));
            return _mm512_inserti64x4(_mm512_castsi256_si512(q), p, 1);
        } else {
            auto read = [&](int i) {
                return _mm_loadu_si128(reinterpret_cast<const __m128i *>(x + a[i].base));
            };
            auto q = _mm512_castsi128_si512(read(0));
            q = _mm512_inserti32x4(q, read(1), 1);
            q = _mm512_inserti32x4(q, read(2), 2);
            return _mm512_inserti32x4(q, read(3), 3);
        }
    }
    template <int W> static void scatter(Soft *x, const Arc *a, __m512i q) {
        if constexpr (W == 16) {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(x + a[0].base), _mm512_castsi512_si256(q));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(x + a[1].base), _mm512_extracti64x4_epi64(q, 1));
        } else {
            _mm_storeu_si128(reinterpret_cast<__m128i *>(x + a[0].base), _mm512_castsi512_si128(q));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(x + a[1].base), _mm512_extracti32x4_epi32(q, 1));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(x + a[2].base), _mm512_extracti32x4_epi32(q, 2));
            _mm_storeu_si128(reinterpret_cast<__m128i *>(x + a[3].base), _mm512_extracti32x4_epi32(q, 3));
        }
    }
    template <int W, bool write> static __m512i rotation(const Arc *a, __m512i seq) {
        // Replicate each turn across its own group of W lanes.
        auto v = _mm_maskz_loadu_epi32((1 << (32 / W)) - 1, a);
        auto index = _mm512_srli_epi16(seq, W == 8 ? 3 : 4);
        index = _mm512_add_epi16(_mm512_slli_epi16(index, 1), _mm512_set1_epi16(1));
        auto shift = _mm512_permutexvar_epi16(index, _mm512_castsi128_si512(v));
        auto x = write ? _mm512_add_epi16(seq, shift) : _mm512_sub_epi16(seq, shift);
        return _mm512_or_si512(_mm512_and_si512(x, _mm512_set1_epi16(W - 1)),
                               _mm512_and_si512(seq, _mm512_set1_epi16(-W)));
    }
    // For a short row, keep the two reductions in registers. Rotating the
    // lane indices also handles an incomplete last block and the two
    // staircase edges that cross the end of the row.
    template <int W, int damp, bool narrow, bool partial = false>
    static __attribute__((noinline)) void short_rows(Beliefs &b) {
        static constexpr Soft sequence[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                              16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
        auto seq = _mm512_loadu_si512(sequence);
        constexpr int width = W ? W : 32;
        const int stride = partial ? b.g.z * (32 / width) : 32;
        auto base = _mm512_and_si512(seq, _mm512_set1_epi16(-width));
        auto slot = _mm512_sub_epi16(seq, base);
        auto used = _mm512_cmplt_epi16_mask(slot, _mm512_set1_epi16(b.g.z));
        auto grp = _mm512_srli_epi16(seq, width == 8 ? 3 : 4);
        auto linear = _mm512_add_epi16(slot, _mm512_mullo_epi16(grp, _mm512_set1_epi16(b.g.z)));
        auto idx = _mm512_add_epi16(_mm512_slli_epi16(grp, 1), _mm512_set1_epi16(1));
        auto compact = seq;
        if constexpr (partial && W) {
            auto mask = _mm512_cmpge_epi16_mask(seq, _mm512_set1_epi16(b.g.z));
            for (int j = 2; j < 32 / W; ++j) {
                compact = _mm512_mask_add_epi16(compact, mask, compact, _mm512_set1_epi16(W - b.g.z));
                mask = _mm512_cmpge_epi16_mask(seq, _mm512_set1_epi16(j * b.g.z));
            }
            compact = _mm512_mask_add_epi16(compact, mask, compact, _mm512_set1_epi16(W - b.g.z));
        }
        auto m = b.msg;
        auto *const post = b.x;
        const auto *const arcs = b.arc;
        for (int r = 0; r < b.g.L; ++r) {
            if constexpr (narrow)
                b.layer<W>(r);
            int w = b.g.width(r);
            auto mod = _mm512_set1_epi16(w);
            auto turn = [&](int j) {
                auto v = _mm512_add_epi16(seq, _mm512_set1_epi16(j));
                return _mm512_min_epu16(v, _mm512_sub_epi16(v, mod));
            };
            auto signs = _mm512_setzero_si512(), total = signs;
            auto u = m;
            int start = b.first[r];
            auto expand = [&](const Llr *p) {
                auto v = _mm512_cvtepi8_epi16(_mm256_maskz_loadu_epi8(0xffffffffu >> (32 - stride), p));
                if constexpr (partial)
                    return _mm512_permutexvar_epi16(linear, v);
                return v;
            };
            auto select = [&](const Arc *a, bool write) {
                if constexpr (!partial)
                    return write ? rotation<width, true>(a, seq) : rotation<width, false>(a, seq);
                auto links = width == 16 ? _mm_loadl_epi64(reinterpret_cast<const __m128i *>(a))
                                         : _mm_loadu_si128(reinterpret_cast<const __m128i *>(a));
                auto shift = _mm512_permutexvar_epi16(idx, _mm512_castsi128_si512(links));
                if (!write)
                    shift = _mm512_sub_epi16(mod, shift);
                auto v = _mm512_add_epi16(slot, shift);
                return _mm512_add_epi16(base, _mm512_min_epu16(v, _mm512_sub_epi16(v, mod)));
            };
            auto store = [&](const Arc *a, __m512i v) {
                if constexpr (!partial)
                    scatter<width>(post, a, v);
                else if constexpr (width == 8) {
                    _mm_mask_storeu_epi16(post + a[0].base, used, _mm512_castsi512_si128(v));
                    _mm_mask_storeu_epi16(post + a[1].base, used, _mm512_extracti32x4_epi32(v, 1));
                    _mm_mask_storeu_epi16(post + a[2].base, used, _mm512_extracti32x4_epi32(v, 2));
                    _mm_mask_storeu_epi16(post + a[3].base, used, _mm512_extracti32x4_epi32(v, 3));
                } else {
                    _mm256_mask_storeu_epi16(post + a[0].base, used, _mm512_castsi512_si256(v));
                    _mm256_mask_storeu_epi16(post + a[1].base, used, _mm512_extracti64x4_epi64(v, 1));
                }
            };
            if constexpr (W) {
                // Only full-width data arcs enter this loop. The final
                // data arc and all staircase arcs use the masked tail.
                constexpr int group = 32 / W;
                int end = b.first[r + 1] - 3 - int(b.g.lag);
                for (; start + group <= end; start += group, u += stride) {
                    const auto *a = arcs + start;
                    auto q = _mm512_sub_epi16(gather<W>(post, a), expand(u));
                    if (!narrow && start - b.first[r] + group <= b.cached)
                        _mm512_store_si512(b.row + W * (start - b.first[r]), q);
                    else
                        store(a, q);
                    auto sel = select(a, false);
                    // Positive 63 contributes neither sign nor phi. Rotate
                    // once for both reductions, even in a wider layer.
                    if constexpr (partial)
                        q = _mm512_mask_mov_epi16(_mm512_set1_epi16(63), used, q);
                    auto v = _mm512_permutexvar_epi16(sel, q);
                    signs = _mm512_xor_si512(signs, v);
                    total = _mm512_adds_epi16(total, lookup32(v));
                }
                // All summands are nonnegative. Clip once before folding.
                total = _mm512_min_epi16(total, _mm512_set1_epi16(8192));
                signs = _mm512_xor_si512(signs, _mm512_shuffle_i32x4(signs, signs, 0x4e));
                total = _mm512_add_epi16(total, _mm512_shuffle_i32x4(total, total, 0x4e));
                total = _mm512_min_epi16(total, _mm512_set1_epi16(8192));
                if constexpr (W == 8) {
                    signs = _mm512_xor_si512(signs, _mm512_shuffle_i32x4(signs, signs, 0xb1));
                    total = _mm512_add_epi16(total, _mm512_shuffle_i32x4(total, total, 0xb1));
                    total = _mm512_min_epi16(total, _mm512_set1_epi16(8192));
                }
            }
            for (int e = start; e < b.first[r + 1]; ++e) {
                int len = b.length(e, r);
                __mmask32 active = 0xffffffffu >> (32 - len);
                auto v = post + arcs[e].base;
                auto q = _mm512_sub_epi16(_mm512_maskz_loadu_epi16(active, v),
                                          _mm512_cvtepi8_epi16(_mm256_maskz_loadu_epi8(active, u)));
                _mm512_mask_storeu_epi16(v, active, q);
                auto p = _mm512_maskz_mov_epi16(active, lookup32(q));
                auto index = turn(w - arcs[e].turn);
                signs = _mm512_xor_si512(signs, _mm512_permutexvar_epi16(index, q));
                auto t = _mm512_add_epi16(total, _mm512_permutexvar_epi16(index, p));
                total = _mm512_min_epi16(t, _mm512_set1_epi16(8192));
                u += len;
            }
            if constexpr (W) {
                // Replicate the tail's completed sum in each group.
                auto repeat = _mm512_and_si512(seq, _mm512_set1_epi16(W - 1));
                total = _mm512_permutexvar_epi16(repeat, total);
                signs = _mm512_permutexvar_epi16(repeat, signs);
                // phi[61..63] is zero. When all active inputs are in
                // this range the inverse sum is shared by every arc.
                auto common = update32(total, signs, _mm512_setzero_si512(), 0);
                for (int i = b.first[r]; i < start; i += 32 / W, m += stride) {
                    const auto *a = arcs + i;
                    auto m0 = expand(m);
                    auto q = !narrow && i - b.first[r] + 32 / W <= b.cached ?
                        _mm512_load_si512(b.row + W * (i - b.first[r])) : gather<W>(post, a);
                    auto sel = select(a, true);
                    __m512i h;
                    if constexpr ((!partial || W == 16) && (damp == 1 || damp == 2)) {
                        if (!_mm512_mask_cmplt_epi16_mask(used, _mm512_abs_epi16(q), _mm512_set1_epi16(61))) {
                            h = _mm512_permutexvar_epi16(sel, common);
                            h = _mm512_mask_sub_epi16(h, _mm512_movepi16_mask(q), _mm512_setzero_si512(), h);
                            auto d = _mm512_sub_epi16(m0, h);
                            d = _mm512_add_epi16(d, _mm512_srli_epi16(_mm512_srai_epi16(d, 15), damp == 2 ? 13 : 12));
                            h = _mm512_add_epi16(h, _mm512_srai_epi16(d, damp == 2 ? 3 : 4));
                        } else {
                            auto s = _mm512_xor_si512(_mm512_permutexvar_epi16(sel, signs), q);
                            auto t = _mm512_sub_epi16(_mm512_permutexvar_epi16(sel, total), lookup32(q));
                            h = update32(t, s, m0, damp);
                        }
                    } else {
                        auto s = _mm512_xor_si512(_mm512_permutexvar_epi16(sel, signs), q);
                        auto t = _mm512_sub_epi16(_mm512_permutexvar_epi16(sel, total), lookup32(q));
                        h = update32(t, s, m0, damp);
                    }
                    store(a, _mm512_add_epi16(q, h));
                    if constexpr (partial)
                        h = _mm512_permutexvar_epi16(compact, h);
                    _mm512_mask_cvtepi16_storeu_epi8(m, 0xffffffffu >> (32 - stride), h);
                }
            }
            for (int e = start; e < b.first[r + 1]; ++e) {
                int len = b.length(e, r);
                __mmask32 active = 0xffffffffu >> (32 - len);
                auto v = post + arcs[e].base;
                auto q = _mm512_maskz_loadu_epi16(active, v);
                auto m0 = _mm512_cvtepi8_epi16(_mm256_maskz_loadu_epi8(active, m));
                auto index = turn(arcs[e].turn);
                auto s = _mm512_xor_si512(_mm512_permutexvar_epi16(index, signs), q);
                auto t = _mm512_sub_epi16(_mm512_permutexvar_epi16(index, total), lookup32(q));
                auto h = update32(t, s, m0, damp);
                _mm512_mask_storeu_epi16(v, active, _mm512_add_epi16(q, h));
                _mm512_mask_cvtepi16_storeu_epi8(m, active, h);
                m += len;
            }
        }
    }
#endif
#if BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    // Cache one full layer of extrinsics and their phi values. Only
    // complete data arcs enter the vector loops. Each visits a distinct
    // variable block, so x can stay untouched until the second pass.
    template <int W, int damp> static __attribute__((noinline)) void cached_rows(Beliefs &b) {
        using K = Lanes;
        constexpr int step = W == 8 && K::L == 16 ? 2 : 1;
        constexpr int stride = W * step;
        constexpr int slots = (stride + K::L - 1) / K::L * K::L;
#if BOBCAT_FEC_TU_ISA == 4
        static constexpr Tables table;
        auto lo = vld1q_u8_x4(table.lo), inv = vld1q_u8_x4(table.inv);
        auto high = vld1q_u8(table.high);
#endif
        auto *m = b.msg;
        for (int r = 0; r < b.g.L; ++r) {
            int first = b.first[r], last = b.first[r + 1];
            int end = std::min(last - 3 - int(b.g.lag), first + b.cached);
            int start = first;
            // Duplicate the check at the wrap. A 12-symbol load can
            // read four extra entries within x and msg: parity symbols
            // and staircase edges always follow the data. The padded
            // lanes contribute neither sign nor phi and are never stored
            // to the posterior or message arrays.
            Soft *mag = b.row - 64, *sign = b.row - 32;
            memset(mag, 0, 64 * sizeof(Soft));
            auto u = m;
            auto *qbuf = b.row;
            for (; start + step <= end; start += step, u += stride, qbuf += 2 * slots) {
                const auto *a = b.arc + start;
                for (int j = 0; j < slots; j += K::L) {
                    auto v = b.x + a->base + j;
                    auto q = K::load(v);
#if BOBCAT_FEC_TU_ISA == 2
                    if constexpr (step == 2)
                        q = (K::V)_mm256_inserti128_si256((__m256i)q,
                            _mm_loadu_si128(reinterpret_cast<const __m128i *>(b.x + a[1].base)), 1);
#endif
                    q -= K::extend(u + j);
                    if constexpr (W == 12) {
                        if (j + K::L > W) {
#if BOBCAT_FEC_TU_ISA == 2
                            q = (K::V)_mm256_blend_epi32((__m256i)q, _mm256_set1_epi16(63), 0xc0);
#else
                            q = vcombine_s16(vget_low_s16(q), vdup_n_s16(63));
#endif
                        }
                    }
#if BOBCAT_FEC_TU_ISA == 2
                    auto p = K::lookup(q);
#else
                    auto p = lookup8(q, lo, high);
#endif
                    K::put(qbuf + j, q);
                    K::put(qbuf + slots + j, p);
#if BOBCAT_FEC_TU_ISA == 2
                    if constexpr (step == 2) {
                        for (int h = 0; h < 2; ++h) {
                            auto s = reinterpret_cast<__m128i *>(sign + a[h].turn);
                            auto t = reinterpret_cast<__m128i *>(mag + a[h].turn);
                            auto x = h ? _mm256_extracti128_si256((__m256i)q, 1) : _mm256_castsi256_si128((__m256i)q);
                            auto y = h ? _mm256_extracti128_si256((__m256i)p, 1) : _mm256_castsi256_si128((__m256i)p);
                            _mm_storeu_si128(s, _mm_xor_si128(_mm_loadu_si128(s), x));
                            _mm_storeu_si128(t, _mm_adds_epi16(_mm_loadu_si128(t), y));
                        }
                        continue;
                    }
#endif
                    auto s = sign + a->turn + j, t = mag + a->turn + j;
#if BOBCAT_FEC_TU_ISA == 2
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(s), (__m256i)(K::load(s) ^ q));
                    _mm256_storeu_si256(reinterpret_cast<__m256i *>(t),
                                        _mm256_adds_epi16((__m256i)K::load(t), (__m256i)p));
#else
                    vst1q_s16(s, veorq_s16(K::load(s), q));
                    vst1q_s16(t, vqaddq_s16(K::load(t), p));
#endif
                }
            }
            for (int j = 0; j < W; ++j) {
                mag[j] = Soft(std::min(8192, mag[j] + mag[j + W]));
                sign[j] ^= sign[j + W];
            }
            for (int e = start; e < last; ++e) {
                int len = b.length(e, r), t = b.arc[e].turn;
                auto v = b.x + b.arc[e].base;
                for (int j = 0; j < len; ++j) {
                    auto q = v[j] = Soft(v[j] - *u++);
                    sign[t] ^= q;
                    mag[t] = Soft(std::min(8192, mag[t] + lookup(q)));
                    if (++t == W)
                        t = 0;
                }
            }
            for (int j = 0; j < W; ++j) {
                mag[j + W] = mag[j];
                sign[j + W] = sign[j];
            }
            qbuf = b.row;
            for (int e = first; e < start; e += step, m += stride, qbuf += 2 * slots) {
                const auto *a = b.arc + e;
                for (int j = 0; j < slots; j += K::L) {
                    auto q = K::load(qbuf + j), p = K::load(qbuf + slots + j);
                    auto read = [&](const Soft *v) {
                        auto x = K::load(v + a->turn + j);
#if BOBCAT_FEC_TU_ISA == 2
                        if constexpr (step == 2)
                            x = (K::V)_mm256_inserti128_si256((__m256i)x,
                                _mm_loadu_si128(reinterpret_cast<const __m128i *>(v + a[1].turn)), 1);
#endif
                        return x;
                    };
                    auto t = read(mag) - p, s = read(sign) ^ q;
                    auto prev = K::extend(m + j);
#if BOBCAT_FEC_TU_ISA == 2
                    auto h = K::update<damp>(t, s, prev);
#else
                    auto h = update8<damp>(t, s, prev, inv);
#endif
                    auto out = q + h;
                    auto v = b.x + a->base + j;
                    if constexpr (step == 2) {
#if BOBCAT_FEC_TU_ISA == 2
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(v), _mm256_castsi256_si128((__m256i)out));
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(b.x + a[1].base),
                                         _mm256_extracti128_si256((__m256i)out, 1));
#endif
                    } else if constexpr (W == 12) {
                        if (j + K::L > W) {
#if BOBCAT_FEC_TU_ISA == 2
                            auto low = _mm256_castsi256_si128((__m256i)out);
                            auto high = _mm256_extracti128_si256((__m256i)out, 1);
                            _mm_storeu_si128(reinterpret_cast<__m128i *>(v), low);
                            _mm_storel_epi64(reinterpret_cast<__m128i *>(v + 8), high);
                            auto raw = _mm_packs_epi16(_mm256_castsi256_si128((__m256i)h),
                                                      _mm256_extracti128_si256((__m256i)h, 1));
                            _mm_storel_epi64(reinterpret_cast<__m128i *>(m), raw);
                            _mm_storeu_si32(m + 8, _mm_srli_si128(raw, 8));
#else
                            vst1_s16(v, vget_low_s16(out));
                            auto raw = vmovn_s16(h);
                            memcpy(m + j, &raw, 4);
#endif
                            continue;
                        }
                        K::put(v, out);
                    } else
                        K::put(v, out);
                    K::narrow(m + j, h);
                }
            }
            for (int e = start; e < last; ++e) {
                int len = b.length(e, r), t = b.arc[e].turn;
                auto v = b.x + b.arc[e].base;
                for (int j = 0; j < len; ++j, ++t) {
                    int h = invert(mag[t] - lookup(v[j]));
                    if ((sign[t] ^ v[j]) < 0)
                        h = -h;
                    h += (*m - h) * damp / 16;
                    *m++ = Llr(h);
                    v[j] += Soft(h);
                }
            }
        }
        assert(m == b.msg + b.g.edges());
    }
#endif
    template <int damp, bool narrow = false> static __attribute__((noinline)) void sweep(Beliefs &b) {
#ifdef WIDE
        if (b.g.z == 8 && !(b.g.p % b.g.L))
            return short_rows<8, damp, narrow>(b);
        if (b.g.z == 16 && !(b.g.p % b.g.L))
            return short_rows<16, damp, narrow>(b);
        if constexpr (!narrow) {
            if (b.g.width(0) <= 8)
                return short_rows<8, damp, false, true>(b);
            if (b.g.width(0) <= 16)
                return short_rows<16, damp, false, true>(b);
        }
        if (b.g.width(0) <= 32)
            return short_rows<0, damp, narrow>(b);
#elif BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
        if constexpr (!narrow) {
            if (b.cached >= 8 && !(b.g.p % b.g.L)) {
                if (b.g.z == 12)
                    return cached_rows<12, damp>(b);
                if (b.g.z == 8)
                    return cached_rows<8, damp>(b);
                if (b.g.z == 16)
                    return cached_rows<16, damp>(b);
            }
        }
#endif
        auto *m = b.msg;
        for (int r = 0; r < b.g.L; ++r) {
            if constexpr (narrow)
                b.layer(r);
            int w = b.g.width(r);
            memset(b.sum, 0, 2 * w * sizeof(Soft));
            memset(b.sign, 0, 2 * w * sizeof(Soft));
            b.pass<false, 0>(r, m);
            for (int j = 0; j < w; ++j) {
                b.sum[j] = b.sum[j + w] = Soft(std::min(8192, b.sum[j] + b.sum[j + w]));
                b.sign[j] = b.sign[j + w] = b.sign[j] ^ b.sign[j + w];
            }
            m = b.pass<true, damp>(r, m);
        }
        assert(m == b.msg + b.g.edges());
    }
    bool valid() const {
#ifdef WIDE
        if (g.width(0) <= 32) {
            for (int r = 0; r < g.L; ++r) {
                int w = g.width(r);
                Word row_sign = 0;
                for (int e = first[r]; e < first[r + 1]; ++e) {
                    int len = length(e, r);
                    __mmask32 lanes = 0xffffffffu >> (32 - len);
                    Word bits = _mm512_movepi16_mask(_mm512_maskz_loadu_epi16(lanes, x + arc[e].base));
                    row_sign ^= bits << arc[e].turn;
                }
                if ((row_sign ^ (row_sign >> w)) & (bit(w) - 1))
                    return false;
            }
            return true;
        }
#endif
        for (int r = 0; r < g.L; ++r) {
            int w = g.width(r);
            memset(sign, 0, 2 * w * sizeof(Soft));
            for (int e = first[r]; e < first[r + 1]; ++e) {
                const auto *v = x + arc[e].base;
                auto *b = sign + arc[e].turn;
                int len = length(e, r);
#ifdef WIDE
                for (int j = 0; j < len; j += 32) {
                    __mmask32 lanes = 0xffffffffu >> (32 - std::min(32, len - j));
                    auto a = _mm512_maskz_loadu_epi16(lanes, b + j);
                    auto q = _mm512_maskz_loadu_epi16(lanes, v + j);
                    _mm512_mask_storeu_epi16(b + j, lanes, _mm512_xor_si512(a, q));
                }
#else
                int j = 0;
#if BOBCAT_FEC_TU_ISA == 4
                for (; j + 8 <= len; j += 8)
                    vst1q_s16(b + j, veorq_s16(vld1q_s16(b + j), vld1q_s16(v + j)));
                if (j + 4 <= len) {
                    vst1_s16(b + j, veor_s16(vld1_s16(b + j), vld1_s16(v + j)));
                    j += 4;
                }
#endif
                for (; j < len; ++j)
                    b[j] ^= v[j];
#endif
            }
            for (int j = 0; j < w; ++j)
                if ((sign[j] ^ sign[j + w]) < 0)
                    return false;
        }
        return true;
    }
    void add(int *acc, int n) const {
        int i = 0;
#ifdef WIDE
        for (; i + 16 <= n; i += 16) {
            auto v = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(x + i));
            auto a = _mm512_loadu_si512(acc + i);
            _mm512_storeu_si512(acc + i, _mm512_add_epi32(a, _mm512_maskz_cvtepi16_epi32(0xffff, v)));
        }
#elif BOBCAT_FEC_TU_ISA == 4
        for (; i + 8 <= n; i += 8) {
            auto v = vld1q_s16(x + i);
            vst1q_s32(acc + i, vaddw_s16(vld1q_s32(acc + i), vget_low_s16(v)));
            vst1q_s32(acc + i + 4, vaddw_high_s16(vld1q_s32(acc + i + 4), v));
        }
#endif
        for (; i < n; ++i)
            acc[i] += x[i];
    }
    void pack(Receiver &f) const {
        int i = 0;
#ifdef WIDE
        for (; i + 32 <= f.n; i += 32) {
            uint32_t a = _mm512_movepi16_mask(_mm512_loadu_si512(x + i));
            memcpy(f.word + i / 8, &a, sizeof a);
        }
#endif
        memset(f.word + i / 8, 0, bytes(f.n - i));
        for (; i < f.n; ++i)
            if (x[i] < 0)
                flip(f.word, i);
    }
};

struct Estimate {
    const int *sum = nullptr;
    const Soft *last = nullptr;
    explicit operator bool() const { return sum || last; }
    int operator[](int i) const { return sum ? sum[i] : last[i]; }
};

// Dual ordered-statistics decoding. The pivot columns span the check
// space. Re-encode each trial on the complementary information set.
// Only the unreliable end of that set needs explicit storage.
template <int D> struct Reencode {
    struct Vec {
        Word w[D];
        bool test(int r) const { return w[r / 64] & bit(r); }
        void toggle(int r) { w[r / 64] ^= bit(r); }
        void operator^=(const Vec &b) {
            for (int j = 0; j < D; ++j)
                w[j] ^= b.w[j];
        }
        template <class F> void each(F f) const {
            for (int j = 0; j < D; ++j)
                for (Word u = w[j]; u; u &= u - 1)
                    f(64 * j + first_set64(u));
        }
    };
    // One Batch pass has a fixed matrix and window. Keep the last basis
    // and, when the dense cache did not fit, just the row numbers of its
    // data columns. All check indices fit in a byte (p <= 256).
    struct Previous {
        static constexpr int max_n = 6144, max_window = 755;
        Id pivot[D * 64];
        Vec *inverse = nullptr;
        Vec syndrome{};
        Word hard[max_n / 64]{};
        Byte *rows = nullptr;
        Arena spare{};
        int hubs = 0, extra = 0;

        Byte *column(int i) const { return rows + 4 * i + extra * std::min(hubs, i); }

        void prepare(Arena &mem, const Matrix &g, bool dense) {
            // Leave room for the full basis buffers, byte table, hits
            // and 16-bit projection. Shrinking the projection changes hits.
            constexpr int width = max_window;
            constexpr int reserve =
                4 * D * 64 + (width + 1) * (6 + sizeof(Vec)) + D * 64 + 4096 * D + 4 * width + 2 * 65536 + 64;
#if !defined(WIDE) && BOBCAT_FEC_TU_ISA != 2
            if (mem.left >= reserve + int(sizeof(Vec)) * g.p)
                inverse = mem.take<Vec>(g.p);
#endif
            if (!dense && !rows && mem.left >= reserve + 4 * g.k + (g.hub_degree - 4) * g.hubs * g.z)
                cache_rows(mem, g);
        }

        void cache_rows(Arena &mem, const Matrix &g) {
            hubs = g.hubs * g.z;
            extra = g.hub_degree - 4;
            rows = mem.take<Byte>(4 * g.k + extra * hubs);
            assert(rows);
            data_columns(g, [&](int i, int j, int r) { column(i)[j] = Byte(r); });
        }

        Vec transform(const Matrix &g, const Vec *inv, int i) const {
            auto r = column(i);
            Vec v = inv[r[0]];
            for (int j = 1; j < g.degree(i); ++j)
                v ^= inv[r[j]];
            return v;
        }
    };
    Previous *previous = nullptr;
    Receiver &f;
    Id *pivot, *order, *info, *keys;
    Llr *change;
    Soft *delta, *table;
    Vec *inverse, *col;
    Vec residual{};
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    Vec opposite{};
#endif
    int rebate = 0;
    const Vec *cache = nullptr;
    bool nibbles = false, compact = false;
    int base = 0, width = 0;
    explicit Reencode(Receiver &f) : f(f) {}
    // All z columns in a block share the same check layers and differ
    // by a cyclic shift. Expand the block once per layer.
    template <class F> static void data_columns(const Matrix &g, F emit) {
        for (int c = 0; c < g.blocks; ++c) {
            int first = c * g.z, length = std::min(g.z, g.k - first), slot = 0;
            g.block(c, [&](int r, int shift) {
                int base = g.start(r), width = g.width(r);
                for (int j = 0; j < length; ++j) {
                    emit(first + j, slot, base + shift);
                    if (++shift == width)
                        shift = 0;
                }
                ++slot;
            });
        }
    }
    static Vec *columns(Arena &mem, const Matrix &g, Previous *last = nullptr) {
        int n = g.k + g.p;
        if (mem.left < int(sizeof(Vec)) * n + 117000)
            return nullptr;
        Vec *v = mem.take<Vec>(n);
        if constexpr (D == 4) {
            // Keep the dense reservation so the inverse, window and key
            // width are unchanged. A pass-local cache needs only the
            // row indices of each data column (one byte per row). Lend
            // the unused tail to Grouped after projection.
            if (last) {
                last->spare = {reinterpret_cast<Byte *>(v), int(sizeof(Vec)) * n};
                last->cache_rows(last->spare, g);
                return nullptr;
            }
        }
        memset(v, 0, n * sizeof(Vec));
        data_columns(g, [&](int i, int, int r) { v[i].toggle(r); });
        for (int i = g.k; i < n; ++i)
            g.column(i, [&](int r) { v[i].toggle(r); });
        return v;
    }

    Vec transform(const Vec &h) const {
        Vec b{};
        h.each([&](int i) { b ^= inverse[i]; });
        return b;
    }
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 4
    __attribute__((noinline))
#endif
    void
    eliminate(int r, const Vec &a) {
        const int p = f.p;
        Word nonzero = 0;
        for (int d = 0; d < D; ++d)
            nonzero |= a.w[d];
        if (!nonzero)
            return;
        int l = 0;
#ifdef WIDE
        // Each vector spans 8 / D consecutive columns. Broadcast the
        // pivot word inside each one before selecting the XOR lanes.
        constexpr int step = 8 / D;
        const auto group =
            D == 4 ? _mm512_setr_epi64(0, 0, 0, 0, 4, 4, 4, 4) : _mm512_setr_epi64(0, 0, 2, 2, 4, 4, 6, 6);
        auto perm = _mm512_add_epi64(group, _mm512_set1_epi64(r / 64));
        auto flag = _mm512_set1_epi64(bit(r));
        __m512i rep;
        if constexpr (D == 4)
            rep = _mm512_broadcast_i64x4(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(&a)));
        else
            rep = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(&a)));
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 4
#endif
        for (; l + step <= p; l += step) {
            auto dst = _mm512_loadu_si512(inverse + l);
            auto take = _mm512_test_epi64_mask(_mm512_permutexvar_epi64(perm, dst), flag);
            _mm512_storeu_si512(inverse + l, _mm512_mask_xor_epi64(dst, take, dst, rep));
        }
#elif BOBCAT_FEC_TU_ISA == 2
        // Select the pivot word directly from each column in the register.
        const int group = r >> 6;
        auto flag = _mm256_set1_epi64x(bit(r));
        auto index = _mm256_set1_epi32(2 * group);
        __m256i rep;
        if constexpr (D == 4)
            rep = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(&a));
        else {
            rep = _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(&a)));
            index = _mm256_add_epi32(index, _mm256_setr_epi32(0, 0, 0, 0, 4, 4, 4, 4));
        }
        index = _mm256_add_epi32(index, _mm256_setr_epi32(0, 1, 0, 1, 0, 1, 0, 1));
        for (; l + 4 / D <= p; l += 4 / D) {
            auto ptr = reinterpret_cast<__m256i *>(inverse + l);
            auto v = _mm256_loadu_si256(ptr);
            auto selected = _mm256_permutevar8x32_epi32(v, index);
            auto take = _mm256_cmpeq_epi64(_mm256_and_si256(selected, flag), flag);
            _mm256_storeu_si256(ptr, _mm256_xor_si256(v, _mm256_and_si256(rep, take)));
        }
#elif BOBCAT_FEC_TU_ISA == 4
        auto flag = vdupq_n_u64(bit(r));
        auto lo = vld1q_u64(a.w);
        for (; l < p; ++l) {
            auto v = inverse[l].w;
            auto take = vtstq_u64(vld1q_dup_u64(v + (r >> 6)), flag);
            vst1q_u64(v, veorq_u64(vld1q_u64(v), vandq_u64(take, lo)));
            if constexpr (D == 4)
                vst1q_u64(v + 2, veorq_u64(vld1q_u64(v + 2), vandq_u64(take, vld1q_u64(a.w + 2))));
        }
#elif BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 5
        {
            // Branchless masked XOR eliminates 50/50 GF(2) pivot branch mispredictions.
            constexpr int chunk = 16;
            typedef Word Block __attribute__((vector_size(chunk)));
            const int w_idx = r >> 6, shift = r & 63;
            Block a0, a1;
            memcpy(&a0, a.w, chunk);
            if constexpr (sizeof(Vec) > chunk)
                memcpy(&a1, a.w + 2, chunk);
            for (; l < p; ++l) {
                Word m = -((inverse[l].w[w_idx] >> shift) & Word(1));
                Block mask = Block{} + m, v0;
                memcpy(&v0, inverse[l].w, chunk);
                v0 ^= a0 & mask;
                memcpy(inverse[l].w, &v0, chunk);
                if constexpr (sizeof(Vec) > chunk) {
                    Block value_one;
                    memcpy(&value_one, inverse[l].w + 2, chunk);
                    value_one ^= a1 & mask;
                    memcpy(inverse[l].w + 2, &value_one, chunk);
                }
            }
        }
#endif
        const int w_idx = r >> 6, shift = r & 63;
        for (; l < p; ++l) {
            Word m = -((inverse[l].w[w_idx] >> shift) & Word(1));
            for (int d = 0; d < D; ++d)
                inverse[l].w[d] ^= a.w[d] & m;
        }
    }

    // Only used for unpinned, non-repeated soft Batch input. The clipped
    // mixture has magnitude <= 16 * 127, below the outlier threshold.
    // Signed divisions truncate toward zero.
    __attribute__((noinline)) Vec rank_block(const Matrix &g, const int *sum, int trial, Id *bucket) {
        int mode = trial % 3;
        int i = 0;
        uint32_t bias_u = uint32_t(trial) * 0x9e3779b9u;
#ifdef WIDE
        auto seq = _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
        auto bias = _mm512_set1_epi32(int(bias_u));
        auto penalty = _mm512_setzero_si512();
        for (; i + 16 <= f.n; i += 16) {
            auto a = _mm512_loadu_si512(sum + i);
            auto q = _mm512_cvtepi8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(f.y.soft + i)));
            q = _mm512_max_epi32(q, _mm512_set1_epi32(-127));
            auto raw = _mm512_slli_epi32(q, 4);
            if (mode == 2) {
                a = _mm512_add_epi32(_mm512_add_epi32(_mm512_slli_epi32(a, 1), a), raw);
                auto correction = _mm512_srli_epi32(_mm512_srai_epi32(a, 31), 30);
                a = _mm512_srai_epi32(_mm512_add_epi32(a, correction), 2);
            } else if (mode == 1) {
                a = _mm512_add_epi32(a, raw);
                a = _mm512_srai_epi32(_mm512_add_epi32(a, _mm512_srli_epi32(a, 31)), 1);
            }
            Id signs = Id(_mm512_cmplt_epi32_mask(a, _mm512_setzero_si512()));
            memcpy(f.word + i / 8, &signs, 2);
            auto diff = _mm512_cmplt_epi32_mask(_mm512_xor_si512(a, q), _mm512_setzero_si512());
            penalty = _mm512_mask_add_epi32(penalty, diff, penalty, _mm512_abs_epi32(q));
            // Same mix and modulo as the scalar tie breaker.
            auto h = _mm512_xor_si512(seq, bias);
            seq = _mm512_add_epi32(seq, _mm512_set1_epi32(16));
            h = _mm512_mullo_epi32(_mm512_xor_si512(h, _mm512_srli_epi32(h, 16)),
                                   _mm512_set1_epi32(0x7feb352d));
            h = _mm512_mullo_epi32(_mm512_xor_si512(h, _mm512_srli_epi32(h, 15)),
                                   _mm512_set1_epi32(0x846ca68b));
            h = _mm512_xor_si512(h, _mm512_srli_epi32(h, 16));
            // floor(h / 18) from the high half of the unsigned product.
            auto mul = _mm512_set1_epi32(0x38e38e39);
            auto even = _mm512_srli_epi64(_mm512_mul_epu32(h, mul), 34);
            auto odd = _mm512_srli_epi64(_mm512_mul_epu32(_mm512_srli_epi64(h, 32), mul), 34);
            auto div = _mm512_or_si512(even, _mm512_slli_epi64(odd, 32));
            auto noise = _mm512_sub_epi32(h, _mm512_mullo_epi32(div, _mm512_set1_epi32(18)));
            auto key = _mm512_add_epi32(_mm512_srli_epi32(_mm512_abs_epi32(a), 2), noise);
            key = _mm512_min_epi32(key, _mm512_set1_epi32(511));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(bucket + i), _mm512_cvtepi32_epi16(key));
        }
        base = _mm512_reduce_add_epi32(penalty);
#elif BOBCAT_FEC_TU_ISA == 4
        uint32x4_t seq = {0, 1, 2, 3};
        const uint32x4_t bias = vdupq_n_u32(bias_u);
        int32x4_t penalty = vdupq_n_s32(0);
        for (; i + 8 <= f.n; i += 8) {
            int8x8_t raw8 = vmax_s8(vld1_s8(f.y.soft + i), vdup_n_s8(-127));
            int16x8_t q16 = vmovl_s8(raw8);
            uint32_t sign_byte = 0;
            for (int half = 0; half < 2; ++half) {
                int32x4_t q = half ? vmovl_high_s16(q16) : vmovl_s16(vget_low_s16(q16));
                int32x4_t a = vld1q_s32(sum + i + 4 * half);
                int32x4_t raw = vshlq_n_s32(q, 4);
                if (mode == 2) {
                    a = vaddq_s32(vaddq_s32(vshlq_n_s32(a, 1), a), raw);
                    a = vshrq_n_s32(vaddq_s32(a, vreinterpretq_s32_u32(vshrq_n_u32(
                                                     vreinterpretq_u32_s32(vshrq_n_s32(a, 31)), 30))),
                                    2);
                } else if (mode == 1) {
                    a = vaddq_s32(a, raw);
                    a = vshrq_n_s32(
                        vaddq_s32(a, vreinterpretq_s32_u32(vshrq_n_u32(vreinterpretq_u32_s32(a), 31))), 1);
                }
                const uint32x4_t sign_weights = {1u, 2u, 4u, 8u};
                sign_byte |= vaddvq_u32(vandq_u32(vcltzq_s32(a), sign_weights)) << (4 * half);
                uint32x4_t diff = vcltzq_s32(veorq_s32(a, q));
                penalty = vaddq_s32(penalty, vandq_s32(vreinterpretq_s32_u32(diff), vabsq_s32(q)));
                uint32x4_t h = veorq_u32(seq, bias);
                seq = vaddq_u32(seq, vdupq_n_u32(4));
                h = vmulq_u32(veorq_u32(h, vshrq_n_u32(h, 16)), vdupq_n_u32(0x7feb352du));
                h = vmulq_u32(veorq_u32(h, vshrq_n_u32(h, 15)), vdupq_n_u32(0x846ca68bu));
                h = veorq_u32(h, vshrq_n_u32(h, 16));
                uint32x2_t m_tbl = vdup_n_u32(0x38e38e39u);
                uint32x2_t d_lo = vmovn_u64(vshrq_n_u64(vmull_u32(vget_low_u32(h), m_tbl), 34));
                uint32x2_t d_hi = vmovn_u64(vshrq_n_u64(vmull_u32(vget_high_u32(h), m_tbl), 34));
                uint32x4_t noise = vsubq_u32(h, vmulq_u32(vcombine_u32(d_lo, d_hi), vdupq_n_u32(18u)));
                uint32x4_t key = vminq_u32(
                    vaddq_u32(vshrq_n_u32(vreinterpretq_u32_s32(vabsq_s32(a)), 2), noise), vdupq_n_u32(511u));
                vst1_u16(bucket + i + 4 * half, vmovn_u32(key));
            }
            f.word[i / 8] = Byte(sign_byte);
        }
        base = vaddvq_s32(penalty);
#else
        base = 0;
#endif
        int total_pen = base;
        memset(f.word + i / 8, 0, bytes(f.n - i));
        BOBCAT_FEC_NOVEC_LOOP
        for (int idx = i; idx < f.n; ++idx) {
            int q = std::max(-127, int(f.y.soft[idx]));
            int a = sum[idx];
            if (mode == 2)
                a = (3 * a + 16 * q) / 4;
            else if (mode == 1)
                a = (a + 16 * q) / 2;
            if (a < 0)
                flip(f.word, idx);
            if ((a < 0) != (q < 0))
                total_pen += std::abs(q);
            uint32_t h = mix(uint32_t(idx) ^ bias_u);
            uint32_t div = uint32_t((uint64_t(h) * 0x38e38e39ull) >> 34);
            int key = (std::abs(a) >> 2) + int(h - div * 18u);
            bucket[idx] = Id(std::min(511, key));
        }
        base = total_pen;
        // Update only the columns whose effective hard sign changed.
        Vec s = previous->syndrome;
        for (int j = 0; j < words(f.n); ++j) {
            Word w = 0;
            memcpy(&w, f.word + 8 * j, std::min(8, bytes(f.n) - 8 * j));
            for (Word u = w ^ previous->hard[j]; u; u &= u - 1) {
                int i = 64 * j + first_set64(u);
                if (cache)
                    s ^= cache[i];
                else if (previous->rows && i < f.k) {
                    auto r = previous->column(i);
                    for (int a = 0; a < g.degree(i); ++a)
                        s.toggle(r[a]);
                } else
                    g.column(i, [&](int r) { s.toggle(r); });
            }
            previous->hard[j] = w;
        }
        previous->syndrome = s;
        return s;
    }

#ifdef WIDE
    // The first two long-graph trials use respectively 32 accumulated
    // sweeps and a blend of six sweeps with the raw channel. A
    // terminal posterior is unscaled and needs no blending.
    __attribute__((noinline)) void rank_long(const int *sum, const Soft *post, int trial, Id *bucket) {
        auto seq = _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
        auto penalty = _mm512_setzero_si512();
        for (int i = 0; i < f.n; i += 16) {
            __mmask16 mask = 65535u >> (16 - std::min(16, f.n - i));
            auto a = post ? _mm512_cvtepi16_epi32(_mm256_maskz_loadu_epi16(mask, post + i)) :
                            _mm512_maskz_loadu_epi32(mask, sum + i);
            auto q = _mm512_cvtepi8_epi32(_mm_maskz_loadu_epi8(mask, f.y.soft + i));
            q = _mm512_max_epi32(q, _mm512_set1_epi32(-127));
            auto key = post ? _mm512_slli_epi32(_mm512_abs_epi32(a), 2) :
                              _mm512_srli_epi32(_mm512_abs_epi32(a), 3);
            if (trial) {
                auto raw = _mm512_mullo_epi32(q, _mm512_set1_epi32(6));
                auto outlier = _mm512_cmpgt_epi32_mask(_mm512_abs_epi32(a), _mm512_set1_epi32(1200));
                a = _mm512_add_epi32(a, raw);
                a = _mm512_srai_epi32(_mm512_add_epi32(a, _mm512_srli_epi32(a, 31)), 1);
                a = _mm512_mask_mov_epi32(a, outlier, raw);
                // |a| <= 981. Multiply by 2/3 with exact truncation.
                key = _mm512_srli_epi32(_mm512_mullo_epi32(_mm512_abs_epi32(a), _mm512_set1_epi32(43691)), 16);
                auto h = _mm512_xor_si512(seq, _mm512_set1_epi32(int(0x9e3779b9u)));
                seq = _mm512_add_epi32(seq, _mm512_set1_epi32(16));
                h = _mm512_mullo_epi32(_mm512_xor_si512(h, _mm512_srli_epi32(h, 16)), _mm512_set1_epi32(0x7feb352d));
                h = _mm512_mullo_epi32(_mm512_xor_si512(h, _mm512_srli_epi32(h, 15)), _mm512_set1_epi32(0x846ca68b));
                h = _mm512_xor_si512(h, _mm512_srli_epi32(h, 16));
                auto mul = _mm512_set1_epi32(0x38e38e39);
                auto even = _mm512_srli_epi64(_mm512_mul_epu32(h, mul), 34);
                auto odd = _mm512_srli_epi64(_mm512_mul_epu32(_mm512_srli_epi64(h, 32), mul), 34);
                auto div = _mm512_or_si512(even, _mm512_slli_epi64(odd, 32));
                key = _mm512_add_epi32(key, _mm512_sub_epi32(h, _mm512_mullo_epi32(div, _mm512_set1_epi32(18))));
            }
            Id signs = Id(_mm512_cmplt_epi32_mask(a, _mm512_setzero_si512()));
            f.word[i / 8] = Byte(signs);
            if (i + 8 < f.n)
                f.word[i / 8 + 1] = Byte(signs >> 8);
            auto diff = _mm512_cmplt_epi32_mask(_mm512_xor_si512(a, q), _mm512_setzero_si512());
            penalty = _mm512_mask_add_epi32(penalty, diff, penalty, _mm512_abs_epi32(q));
            key = _mm512_min_epi32(key, _mm512_set1_epi32(511));
            _mm256_mask_storeu_epi16(bucket + i, mask, _mm512_cvtepi32_epi16(key));
        }
        base = _mm512_reduce_add_epi32(penalty);
    }
#endif
    bool basis(Arena &mem, const Matrix *g, Estimate soft, int scale, int trial, int window) {
        int p = f.p, extent = p + window;
        // A short posterior can occupy the far end of the arena. Keep
        // indices at the front until both reliability passes have read it.
        auto sorted = soft.last ? mem.take<Id>(extent) : nullptr;
        // Reuse the start of the basis arrays for the two sort passes.
        Arena staging = mem;
        int *count = staging.take<int>(512);
        pivot = mem.take<Id>(p);
        order = mem.take<Id>(p);
        info = mem.take<Id>(window + 1);
        keys = mem.take<Id>(window + 1);
        col = mem.take<Vec>(window + 1);
        change = mem.take<Llr>(D * 64);
        delta = mem.take<Soft>(window + 1);
        if (!count || staging.data > mem.data ||
            (soft.last && staging.data > reinterpret_cast<const Byte *>(soft.last)))
            return false;
        Arena transient = mem;
        inverse = transient.take<Vec>(p);
        if (!soft.last)
            sorted = transient.take<Id>(extent + (previous != nullptr));
        auto bucket = g && (!soft.last || f.n > 16384) ? transient.take<Id>(f.n) : nullptr;
        auto dense = g || f.all ? nullptr : transient.take<Bits>(extent);
        if (!pivot || !order || !info || !keys || !inverse || !col || !change || !delta || !sorted ||
            (!g && !f.all && !dense))
            return false;
        // Stable counting sort. Vary the reliability ties between bases.
        memset(count, 0, 512 * sizeof(int));
        auto reliability = [&](int i) {
            if (!soft)
                return f.input(i);
            if (compact)
                return soft[i];
            int a = soft[i];
            if (trial % 3 == 2)
                a = (3 * a + scale * f.input(i)) / 4;
            else if (trial % 3 == 1) {
                int raw = scale * f.input(i);
                a = std::abs(a) > 200 * scale ? raw : (a + raw) / 2;
            }
            return a;
        };
        auto key = [&](int i, int v) {
            unsigned h = mix(uint32_t(i) ^ (uint32_t(trial) * 0x9e3779b9u));
            int noise = trial ? int(h % (soft ? 18 : 59)) : 0;
            int key = (std::abs(v) * 4) / scale + noise;
            if (soft.last && !compact && trial > 3)
                key = std::min(key, 5 * std::abs(f.input(i)) + int((h >> 16) % 18) + 8);
            return std::min(511, key);
        };
        Vec syndrome_bits{};
        auto *saved = f.columns;
        if (f.all) {
            f.hard();
            syndrome_bits.w[0] = f.check.lo;
            syndrome_bits.w[1] = f.check.hi;
            // The temporary keys expire before inverse construction.
            auto rank_key = transient.take<Id>(f.n);
            assert(rank_key);
#ifdef WIDE
            // Exclude magnitudes above 96 only if enough cheaper
            // columns remain even after the largest tie perturbation.
            if (!trial && f.samples && !f.unsaturated) {
                for (int i = 0; i < f.n; i += 64) {
                    auto q = _mm512_maskz_loadu_epi8(~Word(0) >> (64 - std::min(64, f.n - i)), f.y.soft + i);
                    Word mask = _mm512_cmple_epu8_mask(_mm512_abs_epi8(q), _mm512_set1_epi8(96));
                    mask &= ~Word(0) >> (64 - std::min(64, f.n - i));
                    if (f.unsaturated > 4096 - 64) {
                        f.samples = nullptr;
                        break;
                    }
                    while (mask) {
                        int j = i + first_set64(mask), mag = std::abs(int(f.y.soft[j]));
                        f.samples[f.unsaturated++] = uint32_t((mag << 16) | j);
                        f.weak += mag <= 82;
                        mask &= mask - 1;
                    }
                }
            }
            bool subset = f.samples && (trial ? f.weak : f.unsaturated) >= extent;
            int size = subset ? f.unsaturated : f.n;
#else
            // A key from |q| <= 112 is at most 4*112+58, strictly
            // below every saturated key. Preserve input order for ties.
            if (!trial && f.samples && !f.unsaturated) {
                for (int i = 0; i < f.n; ++i) {
                    int mag = std::abs(int(f.y.soft[i]));
                    if (mag < 127) {
                        f.samples[f.unsaturated++] = uint32_t((mag << 16) | i);
                        f.weak += mag <= 112;
                    }
                }
            }
            bool subset = f.samples && (trial ? f.weak : f.unsaturated) >= extent;
            int size = subset ? f.unsaturated : f.n;
#endif
            for (int j = 0; j < size; ++j) {
                int i = subset ? Id(f.samples[j]) : j;
                int q = subset ? int(f.samples[j] >> 16) : std::max(-127, int(f.y.soft[i]));
                int v = key(i, q);
                rank_key[j] = Id(v);
                ++count[v];
            }
            int total = 0;
            for (int i = 0; i < 512; ++i) {
                int len = count[i];
                count[i] = total;
                total += len;
            }
            for (int j = 0; j < size; ++j) {
                int pos = count[rank_key[j]]++;
                if (pos < extent)
                    sorted[pos] = subset ? Id(f.samples[j]) : Id(j);
            }
        } else if (saved && saved->count && saved->count <= Receiver::Columns::capacity &&
            extent <= Receiver::Columns::window && (!trial || saved->weak >= extent)) {
            f.hard();
            syndrome_bits.w[0] = saved->syndrome.lo;
            if constexpr (D >= 2)
                syndrome_bits.w[1] = saved->syndrome.hi;
            for (int j = 0; j < saved->count; ++j) {
                int i = saved->index[j];
                ++count[key(i, f.y[i])];
            }
            int total = 0;
            for (int i = 0; i < 512; ++i) {
                int len = count[i];
                count[i] = total;
                total += len;
            }
            for (int j = 0; j < saved->count; ++j) {
                int i = saved->index[j], pos = count[key(i, f.y[i])]++;
                if (pos < extent) {
                    sorted[pos] = Id(i);
                    dense[pos] = {saved->data[j], saved->hi ? saved->hi[j] : 0};
                }
            }
        } else {
#ifdef WIDE
            if (g && f.n >= 12000 && bucket && !cache && !previous && !compact && f.y.soft &&
                !f.y.repeat && !f.gate.opts.known_mask &&
                ((soft.last && !trial && scale == 1) ||
                 (soft.sum && ((!trial && scale == 32) || (trial == 1 && scale == 6))))) {
                rank_long(soft.sum, soft.last, trial, bucket);
                for (int i = 0; i < f.n; ++i)
                    ++count[bucket[i]];
            } else
#endif
            if (previous && bucket) {
                syndrome_bits = rank_block(*g, soft.sum, trial, bucket);
                for (int i = 0; i < f.n; ++i)
                    ++count[bucket[i]];
            } else {
                memset(f.word, 0, bytes(f.n));
                for (int i = 0; i < f.n; ++i) {
                    int v = reliability(i);
                    // A sparse algebraic entry stores changes relative to
                    // hard(). Preserve its sign on a rounded Q4 tie too.
                    if (v < 0 || (!g && !v && f.y.source[i] < 0)) {
                        flip(f.word, i);
                        if (cache)
                            syndrome_bits ^= cache[i];
                    }
                    int q = f.y[i];
                    if ((q < 0) != (v < 0) && !f.pinned(i))
                        base += std::abs(q);
                    if (!f.pinned(i)) {
                        int a = key(i, v);
                        ++count[a];
                        if (bucket)
                            bucket[i] = Id(a);
                    }
                }
            }
            int total = 0;
            for (int i = 0; i < 512; ++i) {
                int len = count[i];
                count[i] = total;
                total += len;
            }
            extent = std::min(extent, total);
            if (previous && bucket) {
                // Record exact ranks for the next pivot exchange. All indices
                // outside the window share a single discard slot.
                for (int i = 0; i < f.n; ++i) {
                    int j = count[bucket[i]]++;
                    bucket[i] = Id(j);
                    sorted[std::min(j, extent)] = Id(i);
                }
            } else if (g) {
                for (int i = 0; i < f.n; ++i) {
                    if (f.pinned(i))
                        continue;
                    int j = count[bucket ? bucket[i] : key(i, reliability(i))]++;
                    if (j < extent)
                        sorted[j] = Id(i);
                }
                if (!cache)
                    syndrome(*g, f.word, syndrome_bits.w);
            } else {
                Bits b{};
                auto place = [&](int i, Bits h) {
                    if (get(f.word, i))
                        b ^= h;
                    if (f.pinned(i))
                        return;
                    int j = count[key(i, f.input(i))]++;
                    if (j < extent) {
                        sorted[j] = Id(i);
                        dense[j] = h;
                    }
                };
                bch_columns(BCH(f.n, f.k), f.k, place);
                for (int r = 0; r < p; ++r)
                    place(f.k + r, Bits::unit(r));
                syndrome_bits.w[0] = b.lo;
                syndrome_bits.w[1] = b.hi;
            }
        }
        memset(change, 0, 64 * D * sizeof(Llr));
        // The previous inverse maps the previous pivot columns to unit
        // vectors. Prefer exchanging rows outside the new first p.
        // The test for independence still uses *all* unclaimed rows,
        // so the greedy pivot order and every projected hit are unchanged.
        Vec protect{};
        if (previous && previous->inverse && bucket)
            inverse = previous->inverse;
        if (previous && previous->inverse && bucket && trial > 1) {
            for (int r = 0; r < p; ++r)
                if (bucket[previous->pivot[r]] < p)
                    protect.toggle(r);
        } else {
            memset(inverse, 0, p * sizeof(Vec));
            for (int r = 0; r < p; ++r)
                inverse[r].toggle(r);
        }
        Vec used{};
        int rank = 0;
        // Append the systematic parity basis to cover rank-deficient
        // windows. Dependent columns already stored stay dependent.
        for (int j = 0; j < extent + p && (rank < p || j < extent); ++j) {
            int i = j < extent ? sorted[j] : f.k + j - extent;
            Vec h{};
            bool cached_rows = previous && previous->rows && i < f.k;
            if (cached_rows) {
                if (rank < p)
                    h = previous->transform(*g, inverse, i);
            } else if (cache)
                h = cache[i];
            else if (g)
                g->column(i, [&](int r) { h.toggle(r); });
            else if (f.all) {
                h.w[0] = f.all[i];
                h.w[1] = f.high_word(i);
            } else if (j < extent) {
                h.w[0] = dense[j].lo;
                h.w[1] = dense[j].hi;
            } else
                h.toggle(j - extent);
            int r = -1;
            Vec a{};
            if (rank < p) {
                a = cached_rows ? h : transform(h);
                for (int d = 0; d < D; ++d) {
                    Word u = a.w[d] & ~used.w[d];
                    if (!u)
                        continue;
                    if (Word outside = u & ~protect.w[d]) {
                        r = d * 64 + first_set64(outside);
                        break;
                    }
                    if (r < 0)
                        r = d * 64 + first_set64(u);
                }
            }
            int c = get(f.word, i) ? -f.y[i] : f.y[i];
            if (r < 0) {
                if (j < extent && width < window) {
                    info[++width] = Id(i);
                    col[width] = h;
                    delta[width] = Soft(c);
                }
                continue;
            }
            a.toggle(r);
            Word nonzero = 0;
            for (int d = 0; d < D; ++d)
                nonzero |= a.w[d];
            if (nonzero)
                eliminate(r, a);
            used.toggle(r);
            order[rank++] = Id(r);
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
            if (c < 0)
                opposite.toggle(r);
            change[r] = Llr(std::abs(c));
#elif BOBCAT_FEC_TU_ISA == 5
            change[128 * (r / 128) + 16 * (r % 8) + (r % 128) / 8] = Llr(c);
#else
            change[r] = Llr(c);
#endif
            rebate += std::min(0, c);
            pivot[r] = Id(i);
        }
        assert(rank == p);
        residual = transform(syndrome_bits);
        col[0] = {};
        delta[0] = keys[0] = 0;
#ifdef WIDE
        bool expanded = false;
        // Expand four inverse columns at a time for a broad dense basis.
        if constexpr (D == 2) {
            if (f.all && width >= 1024) {
                auto tab = transient;
                if (Vec *t = tab.take<Vec>(16 * ((p + 3) / 4))) {
                    for (int r = 0; r < p; r += 4) {
                        Vec *u = t + 4 * r;
                        u[0] = {};
                        for (int j = 0; j < 4 && r + j < p; ++j)
                            for (int a = 0; a < (1 << j); ++a) {
                                u[(1 << j) + a] = u[a];
                                u[(1 << j) + a] ^= inverse[r + j];
                            }
                    }
                    for (int j = 1; j <= width; ++j) {
                        Vec v{};
                        for (int r = 0; r < p; r += 4)
                            v ^= t[4 * r + ((col[j].w[r / 64] >> (r % 64)) & 15)];
                        col[j] = v;
                    }
                    expanded = true;
                }
            }
        }
        if (!expanded)
#endif
        {
            for (int i = 1; i <= width; ++i) {
                if (previous && previous->rows && info[i] < f.k)
                    col[i] = previous->transform(*g, inverse, info[i]);
                else
                    col[i] = transform(col[i]);
            }
        }
        // The transformed columns now own everything needed for scoring.
        // Reuse the inverse and the sort area for byte sums and matches.
        // Keep the same space for matches in every implementation.
        table = compact ? nullptr : mem.take<Soft>(8 * D * 256);
        if (previous && table && bucket) {
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2
            // AVX-512 and AVX2 metrics never write the reserved byte table.
            // Its first p vectors still hold the inverse for this pass.
            static_assert(64 * D * sizeof(Vec) <= 4096 * D);
            previous->inverse = inverse;
#endif
            if (previous->inverse)
                memcpy(previous->pivot, pivot, sizeof(Id) * p);
        }
        if (!table) {
            nibbles = true;
            table = mem.take<Soft>(16 * D * 16);
        }
#if BOBCAT_FEC_TU_ISA == 4
        // For each bit pair in a pivot byte, store four possible
        // unsigned costs per lane. Two magnitudes sum to at most 254.
        // This fits even the smaller of the two table reservations.
        if (table) {
            auto t = reinterpret_cast<Byte *>(table);
            for (int h = 0; h < D / 2; ++h)
                for (int bit = 0; bit < 8; bit += 2)
                    for (int lane = 0; lane < 16; ++lane) {
                        auto c = change + 128 * h + 8 * lane + bit;
                        *t++ = 0;
                        *t++ = Byte(c[0]);
                        *t++ = Byte(c[1]);
                        *t++ = Byte(c[0] + c[1]);
                    }
        }
#elif BOBCAT_FEC_TU_ISA <= 1
        if (table) {
            int bits = nibbles ? 4 : 8;
            for (int i = 0; i < D * 64 / bits; ++i) {
                Soft *t = table + (i << bits);
                t[0] = 0;
                for (int j = 1; j < (1 << bits); ++j)
                    t[j] = Soft(t[j & (j - 1)] + change[bits * i + first_set32(j)]);
            }
        }
#endif
        return true;
    }
#if BOBCAT_FEC_TU_ISA == 2
    static __attribute__((noinline)) int metric_avx2(const Llr *change, Word w0, Word w1, Word w2, Word w3) {
        const Word words[4] = {w0, w1, w2, w3};
        const __m256i shuf = _mm256_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2,
                                              2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3);
        const __m256i bitmask = _mm256_set1_epi64x(0x8040201008040201ull);
        const __m256i zero = _mm256_setzero_si256();
        auto expand = [&](uint32_t m32, const Llr *src) {
            auto rep = _mm256_shuffle_epi8(_mm256_set1_epi32(int(m32)), shuf);
            auto mask = _mm256_cmpeq_epi8(_mm256_and_si256(rep, bitmask), bitmask);
            return _mm256_and_si256(mask, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src)));
        };
        __m256i total = zero;
        for (int d = 0; d < D; ++d) {
            Word w = words[d];
            auto pair = _mm256_add_epi8(expand(uint32_t(w), change + 64 * d),
                                        expand(uint32_t(w >> 32), change + 64 * d + 32));
            total = _mm256_add_epi64(total, _mm256_sad_epu8(pair, zero));
        }
        auto s128 = _mm_add_epi64(_mm256_castsi256_si128(total), _mm256_extracti128_si256(total, 1));
        return int(_mm_cvtsi128_si64(s128) + _mm_extract_epi64(s128, 1));
    }
#elif BOBCAT_FEC_TU_ISA == 5
    static int metric(const Llr *change, const Vec &b) {
        auto sum = wasm_i16x8_splat(0);
        for (int h = 0; h < D / 2; ++h) {
            auto v = wasm_v128_load(b.w + 2 * h);
            for (int i = 0; i < 8; ++i) {
                auto bits = wasm_v128_and(v, wasm_i8x16_splat(Byte(1 << i)));
                auto mask = wasm_i8x16_ne(bits, wasm_i8x16_splat(0));
                auto cost = wasm_v128_load(change + 128 * h + 16 * i);
                sum = wasm_i16x8_add(sum, wasm_i16x8_extadd_pairwise_i8x16(wasm_v128_and(mask, cost)));
            }
        }
        auto t = wasm_i32x4_extadd_pairwise_i16x8(sum);
        return wasm_i32x4_extract_lane(t, 0) + wasm_i32x4_extract_lane(t, 1) + wasm_i32x4_extract_lane(t, 2) +
               wasm_i32x4_extract_lane(t, 3);
    }
#elif BOBCAT_FEC_TU_ISA == 4
    static __attribute__((noinline)) int metric(const Byte *table, Word a, Word b, Word c, Word d) {
        const uint8x16_t pos = {0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60};
        auto sum = vdupq_n_u16(0);
        for (int h = 0; h < D / 2; ++h) {
            auto v = vreinterpretq_u8_u64(vcombine_u64(vcreate_u64(h ? c : a), vcreate_u64(h ? d : b)));
            for (int j = 0; j < 4; ++j) {
                auto index = vorrq_u8(pos, vandq_u8(v, vdupq_n_u8(3)));
                sum = vpadalq_u8(sum, vqtbl4q_u8(vld1q_u8_x4(table), index));
                v = vshrq_n_u8(v, 2);
                table += 64;
            }
        }
        return int(vaddvq_u16(sum));
    }
#endif
    void consider(const Vec &b, int value, int i = 0, int j = 0, int u = 0, int v = 0, int w = 0) {
#ifdef WIDE
        // Flipping a pivot that disagreed with the channel removes
        // its cost. Subtract all such costs, then count remaining misses.
        // Each byte receives at most two magnitudes of at most 127.
        auto lo = _mm512_setzero_si512(), hi = lo;
        for (int d = 0; d < D; ++d) {
            auto a = _mm512_maskz_loadu_epi8(b.w[d] ^ opposite.w[d], change + 64 * d);
            if (d < 2)
                lo = _mm512_add_epi8(lo, a);
            else
                hi = _mm512_add_epi8(hi, a);
        }
        auto sum = _mm512_sad_epu8(lo, _mm512_setzero_si512());
        if constexpr (D > 2)
            sum = _mm512_add_epi64(sum, _mm512_sad_epu8(hi, _mm512_setzero_si512()));
        value += rebate + int(_mm512_reduce_add_epi64(sum));
#elif BOBCAT_FEC_TU_ISA == 2
        value += rebate;
        if (value >= f.bound)
            return;
        value += metric_avx2(change, b.w[0] ^ opposite.w[0], b.w[1] ^ opposite.w[1],
                             b.w[2 % D] ^ opposite.w[2 % D], b.w[3 % D] ^ opposite.w[3 % D]);
#elif BOBCAT_FEC_TU_ISA == 5
        if (value + rebate >= f.bound)
            return;
        value += metric(change, b);
#elif BOBCAT_FEC_TU_ISA == 4
        value += rebate;
        if (value >= f.bound)
            return;
        if (table)
            value +=
                metric(reinterpret_cast<const Byte *>(table), b.w[0] ^ opposite.w[0], b.w[1] ^ opposite.w[1],
                       b.w[2 % D] ^ opposite.w[2 % D], b.w[3 % D] ^ opposite.w[3 % D]);
        else {
            Vec miss = b;
            miss ^= opposite;
            miss.each([&](int r) { value += change[r]; });
        }
#else
        if (value + rebate >= f.bound)
            return;
        if (nibbles && table) {
            for (int d = 0; d < D; ++d)
                for (int a = 0; a < 16; ++a)
                    value += table[16 * (16 * d + a) + ((b.w[d] >> (a * 4)) & 15)];
        } else if (table) {
            for (int d = 0; d < D; ++d)
                for (int a = 0; a < 8; ++a)
                    value += table[256 * (8 * d + a) + Byte(b.w[d] >> (a * 8))];
        } else
            b.each([&](int r) { value += change[r]; });
#endif
        if (value >= f.bound)
            return;
        submit(b, i, j, u, v, w, value);
    }
    // With the channel ordering the base payload is fixed. A
    // sorted set of changes stores an exact list entry in a few bytes.
    __attribute__((noinline)) void sparse(const Vec &b, int i, int j, int u, int v, int w, int value) {
        Id set[140];
        int len = 0;
        auto add = [&](int r) {
            if (r >= f.k)
                return;
            assert(len < f.p + 5);
            int at = ++len;
            while (at > 1 && set[at - 1] > r) {
                set[at] = set[at - 1];
                --at;
            }
            set[at] = Id(r);
        };
        b.each([&](int r) { add(pivot[r]); });
        if (i)
            add(info[i]);
        if (j)
            add(info[j]);
        if (u)
            add(info[u]);
        if (v)
            add(info[v]);
        if (w)
            add(info[w]);
        // The systematic hard payload was already offered.
        if (len) {
            set[0] = Id(len);
            for (int t = len + 1; t < f.stride / 2; ++t)
                set[t] = 0;
            f.remember(reinterpret_cast<const Byte *>(set), f.stride, value);
        }
    }
    __attribute__((noinline)) void submit(const Vec &b, int i, int j, int u, int v, int w, int value) {
        if constexpr (D == 2)
            if (f.stride)
                return sparse(b, i, j, u, v, w, value);
        auto apply = [&]() {
            b.each([&](int r) { flip(f.word, pivot[r]); });
            for (int a : {i, j, u, v, w})
                if (a)
                    flip(f.word, info[a]);
        };
        apply();
        f.save(value);
        apply();
    }
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    struct Screen {
        // A fourth group on AVX2 would spill live vectors in the pair loop.
        static constexpr int groups = D == 2 || BOBCAT_FEC_TU_ISA == 2 ? 3 : 4;
        uint32_t *bits[groups]{}, weights[groups]{};
        const Soft *delta = nullptr;
        int bound = 0;
        static Id *by_weight(const Reencode &m, Arena &mem, int size) {
            auto count = mem.take<Id>(128);
            auto ids = mem.take<Id>(size);
            if (!count || !ids)
                return nullptr;
            memset(count, 0, 128 * sizeof(Id));
            for (int i = 0; i < size; ++i)
                ++count[int(m.change[i])];
            int pos = 0;
            for (int i = 127; i >= 0; --i) {
                int n = count[i];
                count[i] = Id(pos);
                pos += n;
            }
            for (int i = 0; i < size; ++i)
                ids[count[int(m.change[i])]++] = Id(i);
            return ids;
        }
        __attribute__((noinline)) bool setup(const Reencode &m, Arena mem) {
#ifdef WIDE
            if (m.f.p < groups * 32 && !(m.f.all && m.f.p >= 32))
                return false;
#else
            if (m.f.p < groups * 32)
                return false;
#endif
            delta = m.delta;
            for (auto &b : bits)
                if (!(b = mem.take<uint32_t>(m.width + 1)))
                    return false;
            auto ids = by_weight(m, mem, m.f.p);
            if (!ids)
                return false;
#ifdef WIDE
            constexpr __mmask32 mask = (1u << (4 * D)) - 1;
            auto head = _mm512_xor_si512(_mm512_maskz_loadu_epi16(mask, m.residual.w),
                                         _mm512_maskz_loadu_epi16(mask, m.opposite.w));
            for (int h = 0; h < groups; ++h) {
                if (32 * (h + 1) > m.f.p) {
                    weights[h] = 0;
                    bits[h] = bits[0];
                    continue;
                }
                auto r = _mm512_loadu_si512(ids + 32 * h);
                auto index = _mm512_srli_epi16(r, 4);
                auto shift = _mm512_andnot_si512(r, _mm512_set1_epi16(15));
                uint32_t w = 0;
                for (int t = 0; t < 4; ++t)
                    w |= uint32_t(m.change[ids[32 * h + 8 * t + 7]]) << (8 * t);
                weights[h] = w;
                for (int j = 0; j <= m.width; ++j) {
                    auto a = j ? _mm512_maskz_loadu_epi16(mask, m.col[j].w) : head;
                    auto b = _mm512_sllv_epi16(_mm512_permutexvar_epi16(index, a), shift);
                    bits[h][j] = uint32_t(_mm512_movepi16_mask(b));
                }
            }
#else
            for (int h = 0; h < groups; ++h) {
                uint32_t w = 0;
                for (int t = 0; t < 4; ++t)
                    w |= uint32_t(m.change[ids[32 * h + 8 * t + 7]]) << (8 * t);
                weights[h] = w;
                project(m, ids + 32 * h, [&](int j, uint32_t v) { bits[h][j] = v; });
            }
#endif
            return true;
        }
#if BOBCAT_FEC_TU_ISA == 2
        template <class Store>
        static __attribute__((noinline)) void project(const Reencode &m, const Id *ids, Store store) {
            auto load = [](const Vec &col) {
                if constexpr (D == 2)
                    return _mm256_zextsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(&col)));
                return _mm256_loadu_si256(reinterpret_cast<const __m256i *>(&col));
            };
            for (int j = 0; j <= m.width; ++j) {
                auto v = j ? load(m.col[j]) : _mm256_xor_si256(load(m.residual), load(m.opposite));
                uint32_t key = 0;
                for (int t = 0; t < 32; t += 8) {
                    auto r =
                        _mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(ids + t)));
                    auto shift = _mm256_andnot_si256(r, _mm256_set1_epi32(31));
                    auto bits = _mm256_permutevar8x32_epi32(v, _mm256_srli_epi32(r, 5));
                    auto x = _mm256_sllv_epi32(bits, shift);
                    key |= uint32_t(_mm256_movemask_ps(_mm256_castsi256_ps(x))) << t;
                }
                store(j, key);
            }
        }
        __attribute__((noinline)) void test(int i, int j, int end, int base, Id *dst) const {
            auto lut = _mm256_setr_epi32(0x02010100, 0x03020201, 0x03020201, 0x04030302, 0x02010100,
                                         0x03020201, 0x03020201, 0x04030302);
            auto nibble = _mm256_set1_epi8(15);
            for (; j + 15 <= end; j += 16) {
                unsigned mask = 0;
                for (int l = 0; l < 16; l += 8) {
                    auto d = _mm_loadu_si128(reinterpret_cast<const __m128i *>(delta + j + l));
                    auto q = _mm256_add_epi32(_mm256_set1_epi32(base), _mm256_cvtepi16_epi32(d));
                    for (int h = 0; h < groups; ++h) {
                        auto b = bits[h];
                        auto x = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(b + j + l));
                        auto v = _mm256_xor_si256(x, _mm256_set1_epi32(int(b[0] ^ b[i])));
                        auto lo = _mm256_shuffle_epi8(lut, _mm256_and_si256(v, nibble));
                        auto hi = _mm256_shuffle_epi8(lut, _mm256_and_si256(_mm256_srli_epi16(v, 4), nibble));
                        auto w = _mm256_set1_epi32(int(weights[h]));
                        auto u = _mm256_maddubs_epi16(_mm256_add_epi8(lo, hi), w);
                        q = _mm256_add_epi32(q, _mm256_madd_epi16(u, _mm256_set1_epi16(1)));
                    }
                    auto take = _mm256_cmpgt_epi32(_mm256_set1_epi32(bound), q);
                    mask |= unsigned(_mm256_movemask_ps(_mm256_castsi256_ps(take))) << l;
                }
                *dst++ = Id(mask);
            }
        }
#elif BOBCAT_FEC_TU_ISA == 4
        // Pack 32 selected pivots into four bytes. Each set bit costs
        // at least the smallest weight in its group of eight.
        template <class Store>
        static __attribute__((noinline)) void project(const Reencode &m, const Id *ids, Store store) {
            auto rows = [&](int i) {
                return vcombine_u8(vmovn_u16(vld1q_u16(ids + i)), vmovn_u16(vld1q_u16(ids + i + 8)));
            };
            auto lo = rows(0), hi = rows(16);
            const uint8x16_t position = {0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3, 4, 5, 6, 7};
            const uint8x16_t mask = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
            for (int j = 0; j <= m.width; ++j) {
                auto input = reinterpret_cast<const Byte *>(j ? m.col[j].w : m.residual.w);
                auto read = [&](int offset) {
                    auto v = vld1q_u8(input + offset);
                    if (!j)
                        v = veorq_u8(v, vld1q_u8(reinterpret_cast<const Byte *>(m.opposite.w) + offset));
                    return v;
                };
                uint8x16x2_t src;
                src.val[0] = read(0);
                src.val[1] = D == 4 ? read(16) : src.val[0];
                auto select = [&](uint8x16_t r) {
                    auto v = vqtbl2q_u8(src, vshrq_n_u8(r, 3));
                    auto shift = vsubq_u8(position, vandq_u8(r, vdupq_n_u8(7)));
                    return vandq_u8(vshlq_u8(v, vreinterpretq_s8_u8(shift)), mask);
                };
                auto a = vpaddq_u8(select(lo), select(hi));
                a = vpaddq_u8(a, a);
                store(j, vgetq_lane_u32(vreinterpretq_u32_u8(vpaddq_u8(a, a)), 0));
            }
        }
        __attribute__((noinline)) void test(int i, int j, int end, int base, Id *dst) const {
            const uint32x4_t bits4 = {1, 2, 4, 8};
            for (; j + 15 <= end; j += 16) {
                unsigned mask = 0;
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 1
#endif
                for (int l = 0; l < 16; l += 4) {
                    auto q = vaddw_s16(vdupq_n_s32(base), vld1_s16(delta + j + l));
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 1
#endif
                    for (int h = 0; h < groups; ++h) {
                        auto b = bits[h];
                        auto v = veorq_u32(vdupq_n_u32(b[0] ^ b[i]), vld1q_u32(b + j + l));
                        auto n = vcntq_u8(vreinterpretq_u8_u32(v));
                        auto w = vreinterpret_u8_u32(vdup_n_u32(weights[h]));
                        auto lo = vpaddlq_u16(vmull_u8(vget_low_u8(n), w));
                        auto hi = vpaddlq_u16(vmull_u8(vget_high_u8(n), w));
                        q = vaddq_s32(q, vreinterpretq_s32_u32(vpaddq_u32(lo, hi)));
                    }
                    auto take = vcltq_s32(q, vdupq_n_s32(bound));
                    mask |= vaddvq_u32(vandq_u32(take, bits4)) << l;
                }
                *dst++ = Id(mask);
            }
        }
#else
        __attribute__((noinline)) void test(int i, int j, int end, int base, Id *dst) const {
            const auto lut =
                _mm512_setr_epi32(0x02010100, 0x03020201, 0x03020201, 0x04030302, 0x02010100, 0x03020201,
                                  0x03020201, 0x04030302, 0x02010100, 0x03020201, 0x03020201, 0x04030302,
                                  0x02010100, 0x03020201, 0x03020201, 0x04030302);
            const auto nibble = _mm512_set1_epi8(15);
            const auto limit = _mm512_set1_epi32(bound);
            for (; j + 15 <= end; j += 16) {
                auto d = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(delta + j));
                auto q = _mm512_add_epi32(_mm512_set1_epi32(base), _mm512_cvtepi16_epi32(d));
                for (int h = 0; h < groups; ++h) {
                    auto b = bits[h];
                    auto v = _mm512_xor_si512(_mm512_set1_epi32(int(b[0] ^ b[i])), _mm512_loadu_si512(b + j));
                    auto lo = _mm512_shuffle_epi8(lut, _mm512_and_si512(v, nibble));
                    auto hi = _mm512_shuffle_epi8(lut, _mm512_and_si512(_mm512_srli_epi16(v, 4), nibble));
                    auto u =
                        _mm512_maddubs_epi16(_mm512_add_epi8(lo, hi), _mm512_set1_epi32(int(weights[h])));
                    q = _mm512_add_epi32(q, _mm512_madd_epi16(u, _mm512_set1_epi16(1)));
                }
                *dst++ = Id(_mm512_cmplt_epi32_mask(q, limit));
            }
        }
#endif
    };
#endif
    void pairs(int span, Arena mem, bool cross) {
        consider(residual, base);
        int prefix = std::min(width, span);
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
        Screen screen;
        bool can = prefix >= 96 && prefix <= 1024 && screen.setup(*this, mem);
#else
        (void)mem;
#endif
        for (int i = 1; i <= width; ++i) {
            Vec a = residual;
            a ^= col[i];
            int q = base + delta[i];
            consider(a, q, i);
            int end = cross && i <= 88 ? std::min(width, 1024) : prefix;
            int j = i + 1;
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
            if (can && j + 15 <= end && f.bound < INT_MAX) {
                Id flags[64];
                screen.bound = f.bound;
                screen.test(i, j, end, q + rebate, flags);
                int group = 0;
                for (; j + 15 <= end; j += 16) {
                    for (unsigned sel = flags[group++]; sel; sel &= sel - 1) {
                        int next = j + first_set32(sel);
                        Vec b = a;
                        b ^= col[next];
                        consider(b, q + delta[next], i, next);
                    }
                }
            }
#endif
            if (cross && i <= 16)
                end = width;
            for (; j <= end; ++j) {
                int v = q + delta[j];
                if (v + rebate >= f.bound)
                    continue;
                Vec b = a;
                b ^= col[j];
                consider(b, v, i, j);
            }
        }
    }
    // Select independent, well populated control rows from the reliable
    // end of the pivot order. Match partial re-encodings on those rows.
#ifdef WIDE
    Vec selected_rows{};
#endif
    int project(int bits) {
        Word span[64]{};
        int key = 0, used = 0;
#ifdef WIDE
        selected_rows = {};
        Byte selected[16]{};
        assert(bits <= 16);
#else
        memset(keys, 0, (width + 1) * sizeof(Id));
#endif
        for (int pass = 0; pass < 2 && used < bits; ++pass) {
            for (int t = f.p - 1; t >= 0 && used < bits; --t) {
                int r = order[t], degree = 0;
                Word u = 0;
                for (int j = 0; j < std::min(width, 64); ++j) {
                    bool b = col[j + 1].test(r);
                    u |= Word(b) << j;
                    degree += b;
                }
                if ((degree >= 15) != (pass == 0))
                    continue;
                while (u) {
                    int a = first_set64(u);
                    if (!span[a]) {
                        span[a] = u;
#ifdef WIDE
                        selected[used] = Byte(r);
                        selected_rows.toggle(r);
#endif
                        int v = 1 << used++;
                        key |= residual.test(r) * v;
#ifndef WIDE
                        for (int j = 1; j <= width; ++j)
                            keys[j] |= Id(col[j].test(r) * v);
#endif
                        break;
                    }
                    u ^= span[a];
                }
            }
        }
#ifdef WIDE
        auto small = _mm256_cvtepu8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(selected)));
        auto rows = _mm512_zextsi256_si512(small);
        auto index = _mm512_srli_epi16(rows, 4);
        auto shift = _mm512_andnot_si512(rows, _mm512_set1_epi16(15));
        keys[0] = 0;
        for (int j = 1; j <= width; ++j) {
            auto v = _mm512_maskz_loadu_epi16((1u << (4 * D)) - 1, col[j].w);
            auto x = _mm512_sllv_epi16(_mm512_permutexvar_epi16(index, v), shift);
            keys[j] = Id(_mm512_movepi16_mask(x) & ((1u << used) - 1));
        }
#endif
        return key;
    }
#ifdef WIDE
    // A 1024-bit index tests up to 32 projected labels. A set bit
    // only admits the original chain lookup. It cannot create a hit.
    static __attribute__((noinline)) void candidates(const Id *present, const Id *keys, int key, int count,
                                                     uint32_t *out) {
        auto lo = _mm512_loadu_si512(present);
        auto hi = _mm512_loadu_si512(present + 32);
        for (int j = 0; j < count; j += 32) {
            int len = std::min(32, count - j);
            __mmask32 mask = 0xffffffffu >> (32 - len);
            auto u = _mm512_maskz_loadu_epi16(mask, keys + j);
            auto v = _mm512_xor_si512(u, _mm512_set1_epi16(Soft(key)));
            auto w = _mm512_permutex2var_epi16(lo, _mm512_srli_epi16(v, 4), hi);
            auto bit = _mm512_sllv_epi16(_mm512_set1_epi16(1), _mm512_and_si512(v, _mm512_set1_epi16(15)));
            *out++ = _mm512_mask_test_epi16_mask(mask, w, bit);
        }
    }
#endif

#ifdef WIDE
    struct Bins {
        static constexpr int slots = 4;
        uint32_t *slot[slots], *head, *projection;
        int weight, longest = 0;

        __attribute__((noinline)) bool init(Reencode &m, Arena &mem, int bits) {
            int n = 1 << bits;
            head = mem.take<uint32_t>(n);
            projection = mem.take<uint32_t>(m.width + 1);
            for (auto &s : slot)
                s = mem.take<uint32_t>(n);
            if (!head || !projection || !slot[slots - 1])
                return false;
            memset(head, 0, 4 * n);
            for (auto s : slot)
                memset(s, 255, 4 * n);
            // Select the 24 costliest rows outside the match key.
            // A group of eight contributes at least its population
            // times its smallest magnitude. Each cell packs the three
            // groups below a rounded-down half cost (at most 190).
            auto rows = mem.take<Id>(32);
            if (!rows)
                return false;
            memset(rows, 0, 32 * sizeof(Id));
            Id cnt[128]{};
            for (int i = 0; i < m.f.p; ++i)
                if (!m.selected_rows.test(i))
                    ++cnt[int(m.change[i])];
            int used = 0;
            for (int i = 127; i >= 0; --i) {
                int p = cnt[i];
                cnt[i] = Id(used);
                used += p;
            }
            for (int i = 0; i < m.f.p; ++i)
                if (!m.selected_rows.test(i)) {
                    int j = cnt[int(m.change[i])]++;
                    if (j < 24)
                        rows[j] = Id(i);
                }
            weight = m.change[rows[7]] + 256 * m.change[rows[15]] + 65536 * m.change[rows[23]];
            auto r = _mm512_loadu_si512(rows);
            auto index = _mm512_srli_epi16(r, 4);
            auto shift = _mm512_andnot_si512(r, _mm512_set1_epi16(15));
            for (int i = 0; i <= m.width; ++i) {
                auto col = _mm512_maskz_loadu_epi16(255, i ? m.col[i].w : m.residual.w);
                auto q = _mm512_sllv_epi16(_mm512_permutexvar_epi16(index, col), shift);
                projection[i] = _mm512_movepi16_mask(q) & 0xffffff;
            }
            return true;
        }

        Id add(int key, int index, uint32_t v, int cost) {
            uint32_t old = head[key];
            int n = old >> 16;
            if (n < slots) {
                slot[n][key] = v | (uint32_t(cost / 2) << 24);
                longest = std::max(longest, n + 1);
            }
            head[key] = ((n + 1) << 16) | index;
            return Id(old);
        }

        // Each lane corresponds to one right pair. Charge even the
        // discarded collisions. Replay every overflow chain in full.
        __attribute__((noinline)) int scan(const Reencode &m, int key, int i, int end, Id *flags) const {
            auto lut = _mm512_broadcast_i32x4(_mm_setr_epi32(0x02010100, 0x03020201, 0x03020201, 0x04030302));
            auto nibble = _mm512_set1_epi8(15);
            auto sum = _mm512_setzero_si512();
            auto x = _mm512_set1_epi32(int(projection[0] ^ projection[i]));
            auto base = _mm512_set1_epi32(m.base + m.delta[i]);
            for (int j = i + 1; j <= end; j += 16) {
                __mmask16 valid = 65535u >> (16 - std::min(16, end - j + 1));
                auto y = _mm512_xor_si512(x, _mm512_maskz_loadu_epi32(valid, projection + j));
                auto d = _mm512_cvtepi16_epi32(_mm256_maskz_loadu_epi16(valid, m.delta + j));
                auto b = _mm512_add_epi32(base, d);
                auto labels = _mm256_maskz_loadu_epi16(valid, m.keys + j);
                auto addr = _mm512_cvtepu16_epi32(_mm256_xor_si256(labels, _mm256_set1_epi16(Soft(key))));
                auto count = _mm512_srli_epi32(_mm512_i32gather_epi32(addr, head, 4), 16);
                sum = _mm512_mask_add_epi32(sum, valid, sum, count);
                auto admit = _mm512_cmpgt_epi32_mask(count, _mm512_set1_epi32(slots));
                for (int l = 0; l < longest; ++l) {
                    auto active = _mm512_cmpgt_epi32_mask(count, _mm512_set1_epi32(l));
                    // Test in a GPR to keep KORTESTW out of the AVX-512 dispatch tier.
                    unsigned occupied = active;
                    __asm__("" : "+r"(occupied));
                    if (!occupied)
                        break;
                    auto row = _mm512_mask_i32gather_epi32(_mm512_setzero_si512(), active, addr, slot[l], 4);
                    auto v = _mm512_xor_si512(y, row);
                    auto lo = _mm512_shuffle_epi8(lut, _mm512_and_si512(v, nibble));
                    auto hi = _mm512_shuffle_epi8(lut, _mm512_and_si512(_mm512_srli_epi16(v, 4), nibble));
                    auto w = _mm512_maddubs_epi16(_mm512_add_epi8(lo, hi), _mm512_set1_epi32(weight));
                    auto q = _mm512_madd_epi16(w, _mm512_set1_epi16(1));
                    auto cost = _mm512_add_epi32(b, _mm512_slli_epi32(_mm512_srli_epi32(row, 24), 1));
                    auto lower = _mm512_add_epi32(q, cost);
                    admit |= _mm512_mask_cmplt_epi32_mask(active, lower, _mm512_set1_epi32(m.f.bound));
                }
                *flags++ = Id(admit & valid);
            }
            return _mm512_reduce_add_epi32(sum);
        }
    };

    // Only the dense hard basis has nonnegative information deltas and
    // zero rebate. A loose list bound rarely rejects a whole chain, so
    // keep the direct walk in that case. Neither path drops a collision.
    __attribute__((noinline)) bool screen_join(Arena mem, int bits, int span, int left, int limit, int count) {
        if (width > 1024 || f.bound > 410)
            return false;
        struct Link {
            Id next;
            Byte u, v, w;
        };
        int n = std::min(width, left);
        int size = count == 1 ? n : n * (n - 1) / 2;
        if (count == 3)
            size = size * (n - 2) / 3;
        assert(size < 65536 && left < 256);
        auto links = mem.take<Link>(size + 1);
        if (!links)
            return false;
        int target = project(bits), used = 0;
        Bins bins;
        if (!bins.init(*this, mem, bits))
            return false;
        for (int i = count == 1 ? 2 : 3; i <= width && 2 * i < span; ++i) {
            int u = i - 1;
            if (u <= n) {
                for (int v = count > 1; v < (count == 1 ? 1 : u); ++v) {
                    auto a = bins.projection[u] ^ (v ? bins.projection[v] : 0);
                    for (int w = count == 3; w < (count == 3 ? v : 1); ++w) {
                        int key = keys[u] ^ keys[v] ^ keys[w];
                        auto x = a ^ (w ? bins.projection[w] : 0);
                        int q = delta[u] + delta[v] + delta[w];
                        auto next = bins.add(key, ++used, x, q);
                        links[used] = {next, Byte(u), Byte(v), Byte(w)};
                    }
                }
            }
            int end = std::min(width, span - i), key = target ^ keys[i];
            Id flags[64];
            int hits = bins.scan(*this, key, i, end, flags);
            // Only the last row may stop in the middle of a chain.
            // Walk that row in full to stop at the identical hit.
            bool last = hits >= limit;
            if (!last)
                limit -= hits;
            for (int g = i + 1; g <= end; g += 16) {
                unsigned mask = last ? 65535u >> (16 - std::min(16, end - g + 1)) : flags[(g - i - 1) / 16];
                for (; mask; mask &= mask - 1) {
                    int j = g + first_set32(mask);
                    for (int k = Id(bins.head[key ^ keys[j]]); k; k = links[k].next) {
                        auto &s = links[k];
                        int v = base + delta[i] + delta[j] + delta[s.u] + delta[s.v] + delta[s.w];
                        if (v < f.bound) {
                            Vec c = residual;
                            c ^= col[i];
                            c ^= col[j];
                            c ^= col[s.u];
                            c ^= col[s.v];
                            c ^= col[s.w];
                            consider(c, v, i, j, s.u, s.v, s.w);
                        }
                        if (last && !--limit)
                            return true;
                    }
                }
            }
        }
        return true;
    }
#endif
    // Match a single left change against two ordered right changes.
    // The linked lists retain collisions on a shorter projection. Both
    // the outer triangle and the number of full scores are bounded.
    void triples(Arena mem, int bits, int span, int prefix, int limit) {
#ifdef WIDE
        if constexpr (D == 2)
            if (f.all && screen_join(mem, bits, span, prefix, limit, 1))
                return;
#endif
        auto head = mem.take<Id>(1 << bits);
        auto next = mem.take<Id>(width + 1);
        if (!head || !next)
            return;
        int target = project(bits);
        memset(head, 0, sizeof(Id) << bits);
#ifdef WIDE
        Id present[64]{};
        assert(bits <= 10 && width <= 1024);
#endif
        for (int i = 2; i <= width && 2 * i < span; ++i) {
            if (i <= prefix + 1) {
                auto &h = head[keys[i - 1]];
#ifdef WIDE
                int value = keys[i - 1];
                present[value / 16] |= Id(1u << (value % 16));
#endif
                next[i - 1] = h;
                h = Id(i - 1);
            }
            Vec a = residual;
            a ^= col[i];
            int key = target ^ keys[i], cost = base + delta[i];
            int end = std::min(width, span - i);
#ifdef WIDE
            uint32_t hits[32];
            candidates(present, keys + i + 1, key, end - i, hits);
            for (int g = i + 1; g <= end; g += 32)
                for (uint32_t mask = hits[(g - i - 1) / 32]; mask; mask &= mask - 1) {
                    int j = g + first_set32(mask);
#else
            for (int j = i + 1; j <= end; ++j) {
#endif
                    for (int u = head[key ^ keys[j]]; u; u = next[u]) {
                        int v = cost + delta[u] + delta[j];
                        if (v + rebate < f.bound) {
                            Vec b = a;
                            b ^= col[u];
                            b ^= col[j];
                            consider(b, v, i, j, u);
                        }
                        if (!--limit)
                            return;
                    }
                }
        }
    }

    // Visit hits in order even when looking up 16 buckets at a time.
    // A gather reads 4 bytes from an initialized, padded 2-byte table.
    static __attribute__((noinline)) int scan(const Id *head, const Id *keys, int key, int j, int end,
                                              uint32_t *hits) {
        int count = 0;
#ifdef WIDE
        // Count the low 16 bits without a call across live vectors.
        auto population = [](unsigned k) {
            k -= (k >> 1) & 0x5555u;
            k = (k & 0x3333u) + ((k >> 2) & 0x3333u);
            k = (k + (k >> 4)) & 0x0f0fu;
            return int((k + (k >> 8)) & 31);
        };
        auto lanes = _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
        auto index = _mm512_slli_epi32(_mm512_add_epi32(lanes, _mm512_set1_epi32(j)), 16);
        auto low = _mm512_set1_epi32(65535);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 4
#endif
        for (; j + 15 <= end; j += 16) {
            auto chunk = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(keys + j));
            auto addr = _mm512_cvtepu16_epi32(_mm256_xor_si256(chunk, _mm256_set1_epi16(short(key))));
            auto data = _mm512_i32gather_epi32(addr, head, 2);
            auto mask = _mm512_test_epi32_mask(data, low);
            auto hit = _mm512_or_si512(_mm512_and_si512(data, low), index);
            // A full store fits: count never exceeds the number of
            // preceding labels. The next group overwrites the padding.
            _mm512_storeu_si512(hits + count, _mm512_maskz_compress_epi32(mask, hit));
            count += population(mask);
            index = _mm512_add_epi32(index, _mm512_set1_epi32(16 << 16));
        }
        // A row usually ends with 1..15 labels. Mask both reads and
        // store only actual hits since a full final store may overrun.
        if (j <= end) {
            unsigned valid = (1u << (end - j + 1)) - 1;
            auto chunk = _mm256_maskz_loadu_epi16(valid, keys + j);
            auto addr = _mm512_cvtepu16_epi32(_mm256_xor_si256(chunk, _mm256_set1_epi16(short(key))));
            auto data = _mm512_mask_i32gather_epi32(_mm512_setzero_si512(), valid, addr, head, 2);
            auto mask = _mm512_test_epi32_mask(data, low);
            auto hit = _mm512_or_si512(_mm512_and_si512(data, low), index);
            _mm512_mask_compressstoreu_epi32(hits + count, mask, hit);
            count += population(mask);
        }
#else
        for (; j <= end; ++j) {
            int pair = head[key ^ keys[j]];
            hits[count] = uint32_t(j << 16) | uint32_t(pair);
            count += pair != 0;
        }
#endif
        return count;
    }

#ifdef WIDE
    // Compact hits in order against the bound at row entry. It can
    // only decrease until emit(), so recheck survivors in consider().
    __attribute__((noinline)) int filter(uint32_t *hits, int n, Vec a, int cost) const {
        a ^= opposite;
        int bound = f.bound;
        if (bound == INT_MAX)
            return n;
        int kept = 0;
        auto v0 = _mm512_loadu_si512(change);
        auto value_one = _mm512_loadu_si512(change + 64);
        auto value_two = _mm512_loadu_si512(change + (2 % D) * 64);
        auto v3 = _mm512_loadu_si512(change + (3 % D) * 64);
        for (int h = 0; h < n; ++h) {
            unsigned hit = hits[h];
            int j = int(hit >> 16), x = (hit >> 8) & 255, y = hit & 255;
            x = x >= 253 ? 0 : x;
            int value = cost + delta[j] + delta[x] + delta[y] + rebate;
            Vec b;
            if constexpr (D == 4) {
                auto load = [](const Vec &v) {
                    return _mm256_loadu_si256(reinterpret_cast<const __m256i *>(&v));
                };
                auto c = _mm256_xor_si256(load(a), load(col[j]));
                auto d = _mm256_ternarylogic_epi64(c, load(col[x]), load(col[y]), 0x96);
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(&b), d);
#if defined(__GNUC__) && !defined(__clang__)
                // GCC otherwise moves low lanes through stack slots
                // when transferring the vector into mask registers.
                __asm__("" : "+r"(b.w[0]), "+r"(b.w[1]), "+r"(b.w[2]), "+r"(b.w[3]));
#endif
            } else {
                b = a;
                b ^= col[j];
                b ^= col[x];
                b ^= col[y];
            }
            auto lo = _mm512_maskz_mov_epi8(b.w[0], v0);
            lo = _mm512_mask_add_epi8(lo, b.w[1], lo, value_one);
            if constexpr (D == 4) {
                // Unsigned saturation only lowers this preliminary cost.
                // consider() recomputes the exact sum for each survivor.
                auto hi = _mm512_maskz_mov_epi8(b.w[2], value_two);
                hi = _mm512_mask_add_epi8(hi, b.w[3], hi, v3);
                lo = _mm512_adds_epu8(lo, hi);
            }
            auto sum = _mm512_sad_epu8(lo, _mm512_setzero_si512());
            value += int(_mm512_reduce_add_epi64(sum));
            if (value < bound)
                hits[kept++] = hit;
        }
        return kept;
    }
#elif BOBCAT_FEC_TU_ISA == 4
    __attribute__((noinline)) int filter(uint32_t *hits, int n, Vec a, int cost) const {
        int bound = f.bound;
        if (bound == INT_MAX || !table)
            return n;
        a ^= opposite;
        auto tbl = reinterpret_cast<const Byte *>(table);
        const uint8x16_t pos = {0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60};
        const uint8x16_t c3 = vdupq_n_u8(3);
        const auto t0 = vld1q_u8_x4(tbl);
        const auto t1 = vld1q_u8_x4(tbl + 64);
        const auto t2 = vld1q_u8_x4(tbl + 128);
        const auto t3 = vld1q_u8_x4(tbl + 192);
        int kept = 0;
        for (int h = 0; h < n; ++h) {
            unsigned hit = hits[h];
            int j = int(hit >> 16), x = (hit >> 8) & 255, y = hit & 255;
            x = x >= 253 ? 0 : x;
            int value = cost + delta[j] + delta[x] + delta[y] + rebate;
            if (value >= bound)
                continue;
            Vec b = a;
            b ^= col[j];
            b ^= col[x];
            b ^= col[y];
            auto v0 = vreinterpretq_u8_u64(vcombine_u64(vcreate_u64(b.w[0]), vcreate_u64(b.w[1])));
            auto sum = vpadalq_u8(vdupq_n_u16(0), vqtbl4q_u8(t0, vorrq_u8(pos, vandq_u8(v0, c3))));
            sum = vpadalq_u8(sum, vqtbl4q_u8(t1, vorrq_u8(pos, vandq_u8(vshrq_n_u8(v0, 2), c3))));
            sum = vpadalq_u8(sum, vqtbl4q_u8(t2, vorrq_u8(pos, vandq_u8(vshrq_n_u8(v0, 4), c3))));
            sum = vpadalq_u8(sum, vqtbl4q_u8(t3, vorrq_u8(pos, vshrq_n_u8(v0, 6))));
            if constexpr (D == 4) {
                value += int(vaddvq_u16(sum));
                if (value >= bound)
                    continue;
                auto value_one = vreinterpretq_u8_u64(vcombine_u64(vcreate_u64(b.w[2]), vcreate_u64(b.w[3])));
                auto s1 = vdupq_n_u16(0);
                for (int k = 0; k < 4; ++k) {
                    s1 = vpadalq_u8(s1, vqtbl4q_u8(vld1q_u8_x4(tbl + 256 + 64 * k),
                                                   vorrq_u8(pos, vandq_u8(value_one, c3))));
                    value_one = vshrq_n_u8(value_one, 2);
                }
                value += int(vaddvq_u16(s1));
            } else {
                value += int(vaddvq_u16(sum));
            }
            if (value < bound)
                hits[kept++] = hit;
        }
        return kept;
    }
#endif

#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    // Each byte covers eight pivots, in descending channel magnitude.
    // Pricing all disagreements at the lightest weight in that byte is
    // a lower bound. Keep signed information costs exact and recompute
    // every survivor in the original pivot coordinates.
    struct Grouped {
        struct Entry {
            uint32_t part[2 * D];
        };
        Entry *packed;
        Entry weights{}, origin{};
        __attribute__((noinline)) bool init(const Reencode &m, Arena mem) {
            if (m.previous && m.previous->spare.left > mem.left)
                mem = m.previous->spare;
            packed = mem.take<Entry>(m.width + 1);
            // basis() zeros the unused change entries through 64 * D.
            if (!packed)
                return false;
            auto ids = Screen::by_weight(m, mem, 64 * D);
            if (!ids)
                return false;
            for (int i = 0; i < 8 * D; ++i)
                reinterpret_cast<Byte *>(&weights)[i] = Byte(m.change[ids[8 * i + 7]]);
#ifdef WIDE
            constexpr __mmask32 mask = (1u << (4 * D)) - 1;
            auto head = _mm512_xor_si512(_mm512_maskz_loadu_epi16(mask, m.residual.w),
                                         _mm512_maskz_loadu_epi16(mask, m.opposite.w));
#endif
            for (int t = 0; t < 2 * D; ++t) {
#ifdef WIDE
                auto r = _mm512_loadu_si512(ids + 32 * t);
                auto index = _mm512_srli_epi16(r, 4);
                auto shift = _mm512_andnot_si512(r, _mm512_set1_epi16(15));
                for (int j = 0; j <= m.width; ++j) {
                    auto v = j ? _mm512_maskz_loadu_epi16(mask, m.col[j].w) : head;
                    auto b = _mm512_sllv_epi16(_mm512_permutexvar_epi16(index, v), shift);
                    packed[j].part[t] = uint32_t(_mm512_movepi16_mask(b));
                }
#else
                Screen::project(m, ids + 32 * t, [&](int j, uint32_t v) { packed[j].part[t] = v; });
#endif
            }
            // Slot zero initially carries the residual with channel
            // disagreements removed. Empty and singleton hits need zero.
            origin = packed[0];
            packed[0] = {};
            return true;
        }
        __attribute__((noinline)) int filter(const Reencode &m, uint32_t *hits, int n, int i) const {
            // No emit during match, so this threshold can only tighten.
            int threshold = m.f.bound - (m.base + m.rebate + m.delta[i]);
            int kept = 0;
#if BOBCAT_FEC_TU_ISA == 4
            auto load = [](const Entry &e, int k) {
                return vld1q_u8(reinterpret_cast<const Byte *>(&e) + k);
            };
            auto a0 = veorq_u8(load(origin, 0), load(packed[i], 0));
            auto w0 = load(weights, 0);
            uint8x16_t a1{}, w1{};
            if constexpr (D == 4) {
                a1 = veorq_u8(load(origin, 16), load(packed[i], 16));
                w1 = load(weights, 16);
            }
#else
            const auto lut = _mm256_setr_epi32(0x02010100, 0x03020201, 0x03020201, 0x04030302,
                                              0x02010100, 0x03020201, 0x03020201, 0x04030302);
            const auto mask = _mm256_set1_epi8(15);
            auto load = [](const Entry &v) {
                if constexpr (D == 2)
                    return _mm256_zextsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(&v)));
                return _mm256_loadu_si256(reinterpret_cast<const __m256i *>(&v));
            };
            auto a = _mm256_xor_si256(load(origin), load(packed[i]));
            auto w = load(weights);
#endif
            for (int h = 0; h < n; ++h) {
                unsigned hit = hits[h];
                int j = int(hit >> 16), x = (hit >> 8) & 255, y = hit & 255;
                x = x >= 253 ? 0 : x;
                int v = m.delta[j] + m.delta[x] + m.delta[y];
#if BOBCAT_FEC_TU_ISA == 4
                auto accumulate = [&](uint16x8_t sum, int k, uint8x16_t a, uint8x16_t weight) {
                    auto b = veorq_u8(veorq_u8(a, load(packed[j], k)),
                                      veorq_u8(load(packed[x], k), load(packed[y], k)));
                    auto c = vcntq_u8(b);
                    sum = vmlal_u8(sum, vget_low_u8(c), vget_low_u8(weight));
                    return vmlal_high_u8(sum, c, weight);
                };
                auto sum = accumulate(vdupq_n_u16(0), 0, a0, w0);
                if constexpr (D == 4)
                    sum = accumulate(sum, 16, a1, w1);
                v += vaddvq_u16(sum);
#else
                auto p = _mm256_xor_si256(a, load(packed[j]));
                auto b = _mm256_xor_si256(p, _mm256_xor_si256(load(packed[x]), load(packed[y])));
                auto lo = _mm256_shuffle_epi8(lut, _mm256_and_si256(b, mask));
                auto hi = _mm256_shuffle_epi8(lut, _mm256_and_si256(_mm256_srli_epi16(b, 4), mask));
                auto z = _mm256_maddubs_epi16(_mm256_add_epi8(lo, hi), w);
                auto q = _mm256_castsi256_si128(z);
                if constexpr (D == 4)
                    q = _mm_add_epi16(q, _mm256_extracti128_si256(z, 1));
                auto sum = _mm_madd_epi16(q, _mm_set1_epi16(1));
                sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 8));
                v += _mm_cvtsi128_si32(_mm_add_epi32(sum, _mm_srli_si128(sum, 4)));
#endif
                if (v < threshold)
                    hits[kept++] = hit;
            }
            return kept;
        }
    };
#endif
    // Introduce u < i one at a time. Keep the first exact pair in a
    // bucket. In the layered search reserve short-distance keys for
    // the empty pair (0xfd00), then allow singletons with one mismatch
    // (0xfe00 | u) where an exact match is absent. All candidates pay
    // the full channel cost on the information symbols and every pivot.
    static __attribute__((noinline)) void match(Reencode &m, Arena mem, int limit, int span, int pass) {
        if (!limit || m.width < 3)
            return;
        auto hits = mem.take<uint32_t>(m.width);
        bool fast = pass == 1, broad = fast && m.f.n <= 6144 && D == 2;
        int bits = std::min(fast && !broad ? 15 : 16, m.f.p);
        while (bits > 1 && (2 << bits) + 8 > mem.left)
            --bits;
        auto head = mem.take<Id>((1 << bits) + 2);
        if (!hits || !head)
            return;
        memset(head, 0, (sizeof(Id) << bits) + 4);
        int target = m.project(bits);
        if (pass) {
            head[0] = 0xfd00;
            for (int a = 0; a < bits; ++a) {
                head[1 << a] = 0xfd00;
                for (int b = 0; b < a; ++b)
                    head[(1 << a) | (1 << b)] = 0xfd00;
            }
        }
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
        Grouped grouped;
        // Use only spare space after choosing and allocating the exact
        // table. A short arena must never narrow the projected key.
        bool use = pass && limit >= 4000 && m.f.bound != INT_MAX && grouped.init(m, mem);
#endif
        int left = broad ? 162 : fast ? 144 : 220, reach = fast ? 220 : 440;
        for (int i = 2; i <= m.width && 2 * i < span; ++i) {
            int u = i - 1;
            if (u <= left)
                for (int v = 0; v < u && u + v <= reach; ++v) {
                    auto &h = head[m.keys[u] ^ m.keys[v]];
                    // Preserve the first pair or reserved empty pair.
#ifdef SCALAR
                    h = h && h < 0xfe00 ? h : Id(256 * u + v);
#else
                    h = unsigned(h - 1) < 0xfe00u - 1 ? h : Id(256 * u + v);
#endif
                }
            if (pass && u <= 170)
                for (int b = 0; b < bits; ++b) {
                    auto &h = head[m.keys[u] ^ (1 << b)];
                    h = h ? h : Id(0xfe00 | u);
                }
            int end = std::min(m.width, span - i), lookup = target ^ m.keys[i];
            int count = scan(head, m.keys, lookup, i + 1, end, hits);
            Vec a = m.residual;
            a ^= m.col[i];
            int cost = m.base + m.delta[i];
            // The limit counts projected hits, including filtered hits.
            count = std::min(count, limit);
            limit -= count;
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
            if (use && count >= 8)
                count = grouped.filter(m, hits, count, i);
#if BOBCAT_FEC_TU_ISA != 2
            else if (count >= 8)
                count = m.filter(hits, count, a, cost);
#endif
#endif
            for (int h = 0; h < count; ++h) {
                int j = int(hits[h] >> 16), x = (hits[h] >> 8) & 255, y = hits[h] & 255;
                x = x >= 253 ? 0 : x;
                int v = cost + m.delta[j] + m.delta[x] + m.delta[y];
#if !defined(WIDE) && BOBCAT_FEC_TU_ISA != 4
                if (v + m.rebate >= m.f.bound)
                    continue;
#endif
                Vec b = a;
                b ^= m.col[j];
                b ^= m.col[x];
                b ^= m.col[y];
                m.consider(b, v, i, j, x, y);
            }
            if (!limit)
                return;
        }
    }

    // Match two right changes with two or three earlier positions.
    // Keep collisions in submission order within each left prefix.
    static __attribute__((noinline)) void extend(Reencode &m, Arena mem, bool five, int bits, int left,
                                                 int span, int limit) {
        struct Link {
            Id next;
            Byte u, v, w;
        };
        int n = std::min(left, m.width);
        if (n < 3)
            return;
        int size = n * (n - 1) / 2;
        if (five)
            size = size * (n - 2) / 3;
        assert(size < 65536 && left < 256);
#ifdef WIDE
        if constexpr (D == 2)
            if (m.f.all && m.screen_join(mem, bits, span, left, limit, five ? 3 : 2))
                return;
#endif
        auto hits = mem.take<uint32_t>(m.width);
        auto head = mem.take<Id>((1 << bits) + 2);
        auto links = mem.take<Link>(size + 1);
        if (!hits || !head || !links)
            return;
        int target = m.project(bits), used = 0;
        memset(head, 0, (sizeof(Id) << bits) + 4);
        for (int i = 3; i <= m.width && 2 * i < span; ++i) {
            int u = i - 1;
            if (u <= n) {
                for (int v = 1; v < u; ++v) {
                    int a = m.keys[u] ^ m.keys[v];
                    for (int w = five; w < (five ? v : 1); ++w) {
                        auto &h = head[a ^ m.keys[w]];
                        assert(used < size);
                        links[++used] = {h, Byte(u), Byte(v), Byte(w)};
                        h = Id(used);
                    }
                }
            }
            int end = std::min(m.width, span - i);
            int count = scan(head, m.keys, target ^ m.keys[i], i + 1, end, hits);
            Vec a = m.residual;
            a ^= m.col[i];
            for (int h = 0; h < count; ++h) {
                int j = int(hits[h] >> 16);
                Vec b = a;
                b ^= m.col[j];
                int cost = m.base + m.delta[i] + m.delta[j];
                for (int k = Id(hits[h]); k; k = links[k].next) {
                    auto &s = links[k];
                    int v = cost + m.delta[s.u] + m.delta[s.v] + m.delta[s.w];
                    if (v + m.rebate < m.f.bound) {
                        Vec c = b;
                        c ^= m.col[s.u];
                        c ^= m.col[s.v];
                        c ^= m.col[s.w];
                        m.consider(c, v, i, j, s.u, s.v, s.w);
                    }
                    if (!--limit)
                        return;
                }
            }
        }
    }

    // With a graph, no trial changes more than four information
    // positions. Give every pivot its best sign for free and subtract
    // the four largest possible information savings. Even this relaxed
    // cost must beat the receiver's insertion bound, including for lists
    // containing rejected words. A tie cannot replace an existing slot.
    bool dominated() const {
        if (base + rebate < f.bound)
            return false;
        int savings[4]{};
        for (int i = 1; i <= width; ++i) {
            int v = delta[i];
            if (v >= savings[3])
                continue;
            for (int &best : savings)
                if (v < best)
                    std::swap(v, best);
        }
        return base + rebate + savings[0] + savings[1] + savings[2] + savings[3] >= f.bound;
    }

    static __attribute__((noinline)) bool run(Receiver &f, Arena mem, const Matrix *g, Estimate soft,
                                              int scale, int trial, int window, int pairs, int limit,
                                              int span, const Vec *cached = nullptr, int pass = 0,
                                              Previous *last = nullptr) {
        assert(!last || (g && soft.sum && scale == 16 && trial > 0 && window <= Previous::max_window &&
                         f.p <= D * 64 && f.n <= Previous::max_n));
        Reencode m(f);
        m.cache = cached;
        m.previous = last;
        m.compact = pass == 4;
        if (!m.basis(mem, g, soft, scale, trial, window))
            return false;
        if (g && pass && f.n <= 6144 && m.dominated())
            return false;
        m.pairs(pairs, mem, !g && !trial && window > 112);
        if (!g && f.p > 24 && trial > 0) {
            if (trial == 1)
                m.triples(mem, 6, 340, 68, 49000);
            if (trial == 2)
                m.triples(mem, 8, 710, 100, 33000);
            if (trial == 3 || trial == 6 || trial == 9)
                m.triples(mem, 7, 568, 110, 51000);
            if (trial == 4 || trial == 7)
                m.triples(mem, 5, 295, 70, 39000);
            if constexpr (D == 2)
                if (f.p >= 49) {
                    if (trial == 1 || trial == 5 || trial == 8)
                        extend(m, mem, false, 10, 69, 352, 46000);
                    if (trial == 3 || trial == 6 || trial == 9)
                        extend(m, mem, true, 12, 42, 330, 48000);
                    if (trial == 7 || trial == 10)
                        extend(m, mem, false, 8, 43, 240, 38500);
                }
        }
        // On the initial channel ordering, any remaining word changes
        // three information symbols or one beyond the tested prefix.
        // All other increments are nonnegative, including the pivots.
        if (!g && trial == 0 && pairs >= m.width && m.width >= 3) {
            int cost = std::min<int>(m.delta[m.width], m.delta[1] + m.delta[2] + m.delta[3]);
            if (f.best <= m.base + cost)
                return true;
        }
        if (pass && !trial)
            m.triples(mem, 9, 460, 100, 10000);
        else if (pass >= 2 && trial % 3 == 0)
            m.triples(mem, 10, m.compact && f.n <= 5120 ? 625 : 530, 90, m.compact ? 11000 : 12000);
        match(m, mem, limit, span, pass);
        return false;
    }
};

#if BOBCAT_MAX_BLOCK > 16384
#include "fec_high_rate_gmd.inl"
#endif

static __attribute__((noinline)) void small(Receiver &f, Arena mem, bool low) {
#if BOBCAT_MAX_BLOCK > 16384
    const bool algebra = f.n > 16384 && f.p > 64 && !low && !f.y.source.hard && !f.gate.opts.known_mask;
    // Before the first save the list and free arena are contiguous.
    // The field tables expire before any candidate is stored.
    if (algebra && !f.single && !f.used &&
        Algebraic::run(f, {f.list, int(mem.data - f.list) + mem.left}))
        return;
#endif
    int effort = int(f.gate.opts.effort), allowance = f.allowance();
    int span = f.p <= 24 ? 112 : f.p <= 48 ? 196 : 328;
    // At most 38p + 40w + 400 bytes during elimination, including
    // alignment. The table and match buckets are optional.
    int maximum = (mem.left - 38 * f.p - 400) / 40;
    if (low)
        span = std::min(span, maximum);
    constexpr int ends[] = {1, 3, 6, 11};
    int trial = 0, shown = INT_MAX;
    int rounds = f.n >= 32768 ? 2 : f.n > 16384 ? 4 : 11;
    if (allowance < 0)
        rounds = std::min(rounds, 3);
    for (int stage = 0; stage <= effort; ++stage) {
        f.gate.stage = static_cast<bobcat_effort_t>(stage);
        int end = std::min(ends[stage], rounds);
        for (; trial < end; ++trial) {
            int w = trial ? span : std::min(span, 112);
            int budget = f.p <= 24 ? 2400 : 12500;
            bool broad = trial == 1 && f.p >= 13 && f.n <= 16384;
            if (broad) {
                int widest = std::min(maximum, std::min(4096, std::max(1024, f.n / 2)));
                Reencode<2>::run(f, mem, nullptr, {}, 1, 0, widest, std::min(f.p <= 24 ? 156 : 430, widest),
                                 0, 0);
                if (f.single && f.best <= allowance - 28 && f.emit(1))
                    return;
                if (!f.single && f.best < shown) {
                    shown = f.best;
                    if (f.emit(1))
                        return;
                }
            }
            if (trial == 2 && f.p >= 25 && f.n <= 16384)
                w = std::min(maximum, 768);
            bool optimal = Reencode<2>::run(f, mem, nullptr, {}, 1, trial, w,
                                            std::min(w, trial == 2 && f.p >= 25 ? 300 : 138),
                                            trial ? budget : 0, std::min(800, w * 2));
            if (f.single && (optimal || f.best <= allowance - 28) && f.emit(1))
                return;
#if BOBCAT_MAX_BLOCK > 16384
            // With a single offer, keep the first channel-order result
            // and pay for algebraic trials only if it remains uncertain.
            if (algebra && f.single && !trial &&
                (Algebraic::run(f, mem) || (f.best <= allowance - 28 && f.emit(1))))
                return;
#endif
            if (!f.single && f.best < shown) {
                shown = f.best;
                if (f.emit(1))
                    return;
            }
        }
        if ((!f.single || stage == effort) && f.emit(stage == 3 ? 64 : 1 << stage))
            return;
    }
}

// Best-first conditioning of uncertain graph variables. The low 12
// bits identify a branch, the rest of a heap key carry its path cost.
// Both children share one (parent, position) entry.
struct Decisions {
    uint32_t *node, *heap;
    int size = 0, count = 0;
    static constexpr unsigned mask = 4095;

    bool init(Arena &mem, int budget) {
        assert(budget * 2 <= int(mask));
        node = mem.take<uint32_t>(budget);
        heap = mem.take<uint32_t>(budget + 2);
        return node && heap;
    }
    void push(uint32_t from, int pos, int q) {
        // Quantized log(1 + exp(-q / 11)), including both signs.
        static constexpr Byte extra[] = {
            244, 228, 213, 199, 186, 173, 161, 150, 139, 129, 119, 110, 102, 94, 87, 80, 74, 68,
            63,  58,  53,  49,  45,  41,  38,  35,  32,  29,  27,  24,  22,  20, 19, 17, 16, 14,
            13,  12,  11,  10,  9,   8,   8,   7,   6,   6,   5,   5,   4,   4,  4,  3,  3,  3,
            3,   2,   2,   2,   2,   2,   2,   1,   1,   1,   1,   1,   1,   1,  1,  1,  1,  1};
        int a = std::abs(q);
        int penalty = a < int(sizeof(extra)) ? extra[a] : 0;
        node[count] = (uint32_t(pos) << 12) | (from & mask);
        int id = 2 * count++;
        for (int sign : {-1, 1}) {
            // At depth <=24 with |q| <800, the cost fits in 20 bits.
            uint32_t score = (from >> 12) + penalty + 32 * std::max(0, -q * sign);
            uint32_t key = (score << 12) | uint32_t(++id);
            int j = ++size;
            while (j > 1 && key < heap[j / 2]) {
                heap[j] = heap[j / 2];
                j /= 2;
            }
            heap[j] = key;
        }
    }
    uint32_t pop() {
        uint32_t key = heap[1], end = heap[size--];
        int j = 1;
        while (2 * j <= size) {
            int c = 2 * j;
            if (c < size && heap[c + 1] < heap[c])
                ++c;
            if (heap[c] >= end)
                break;
            heap[j] = heap[c];
            j = c;
        }
        heap[j] = end;
        return key;
    }
    template <class F> int condition(uint32_t key, F set) const {
        int depth = 0;
        for (unsigned i = key & mask; i;) {
            uint32_t u = node[(i - 1) / 2];
            set(int(u >> 12), i & 1 ? -2048 : 2048);
            i = u & mask;
            ++depth;
        }
        return depth;
    }
};

#include "fec_high_rate_search.inl"

static __attribute__((noinline)) void refine(Receiver &f, Arena mem, Beliefs &b, int *acc, int scale) {
    const Matrix &g = b.g;
    int margin = f.allowance();
    if (!acc || (f.single && !f.best))
        return;
    if ((f.n <= 12288 || (f.p > 256 && f.n <= 18432)) && f.p <= 640 &&
        (margin >= 2 * f.p || (f.n <= 1024 && !f.single)) && scale == 32 &&
        Batch::run(b, f, mem, acc, margin))
        return;
    int budget = f.n <= 8192 ? 10 : f.n <= 16384 ? 6 : 2;
    if (margin < 2 * f.p)
        budget = 2;
    int bases = f.p <= 256 ? std::min(budget, 5) : 0;
    int sweeps = 12;
    Decisions queue;
    if (!queue.init(mem, budget))
        return;
    Arena spare = mem;
    Soft *saved = spare.take<Soft>(f.n);
    Llr *messages = spare.take<Llr>(g.edges());
    if (saved && messages) {
        memcpy(saved, b.x, f.n * sizeof(Soft));
        memcpy(messages, b.msg, g.edges());
        mem = spare;
    } else
        saved = nullptr;
    int shown = INT_MAX;
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    b.cache_row(mem);
#endif
    for (int t = 0; t < budget; ++t) {
        uint32_t id = 0;
        int depth = 0;
        if (t) {
            if (!queue.size)
                break;
            id = queue.pop();
            if (saved) {
                memcpy(b.x, saved, f.n * sizeof(Soft));
                memcpy(b.msg, messages, g.edges());
            } else
                b.reset(f);
            depth = queue.condition(id, [&](int i, int value) { b.x[i] += Soft(value); });
            scale = 6;
            memset(acc, 0, f.n * sizeof(int));
            for (int j = 0; j < sweeps; ++j) {
                Beliefs::sweep<1>(b);
                if (j >= sweeps - scale)
                    b.add(acc, f.n);
            }
            if (b.valid()) {
                b.pack(f);
                f.save(f.measure());
                if ((!f.single || f.best <= margin - (f.p <= 128 ? 12 : 44)) && f.emit(1))
                    return;
                continue;
            }
        }
        if (t < bases) {
            bool narrow = t % 3 != 0;
            int width = narrow ? 360 : 540;
            int pairs = !(t % 6) ? width : narrow ? 112 : 224;
            int limit = narrow ? 6000 : 12000, span = narrow ? 450 : 600;
            if (f.p <= 128)
                Reencode<2>::run(f, mem, &g, {acc}, scale, t, width, pairs, limit, span);
            else
                Reencode<4>::run(f, mem, &g, {acc}, scale, t, width, pairs, limit, span);
            if (!f.single && f.best < shown) {
                shown = f.best;
                if (f.emit(1))
                    return;
            }
            if (f.single && t >= 2 && f.best <= margin - 52)
                return;
        }
        if (depth >= 24)
            continue;
        int pick = -1, score = INT_MIN;
        for (int i = 0; i < f.n; ++i) {
            int q = t ? acc[i] / scale : b.x[i];
            // Conditioned and externally fixed values exceed the range of
            // a channel sample plus all incoming messages.
            if (std::abs(q) >= 800)
                continue;
            int w = g.degree(i) * 6 - 2 * std::abs(q);
            if (w > score) {
                score = w;
                pick = i;
            }
        }
        if (pick >= 0)
            queue.push(id, pick, t ? acc[pick] / scale : b.x[pick]);
    }
}

struct Correction {
    int cost = INT_MAX;
    int first = -1, second = -1, third = -1;
    void apply(Byte *word) const {
        flip(word, first);
        if (second >= 0) {
            flip(word, second);
            flip(word, third);
        }
    }
};

// Invert a rotation at a given check. Each group of 16 blocks
// contributes at most three entries. Keep the remaining two checks
// in staircase order, so that a single parity change moves by one.
struct Neighbors {
    struct Entry {
        Id i, u, v;
    };
    Entry entry[3 * (544 / 16)];
    int count;
    void fill(const Matrix &g, const Receiver &f, int t) {
        count = 0;
        if (t < 0 || t >= g.p)
            return;
        int r = t % 16;
        for (int c = g.hubs; c < g.hubs + g.triples; ++c) {
            int copy;
            auto m = g.layers(c, copy);
            if (!(m & (1u << r)))
                continue;
            int rank = __builtin_popcount(m & ((1u << r) - 1));
            int lane = t / 16 - g.turn(c, r, copy, rank);
            if (lane < 0)
                lane += g.width(r);
            int i = c * g.z + lane;
            if (lane >= g.z || i >= g.k || f.pinned(i))
                continue;
            auto other = [&](int j) {
                int layer = first_set32(m);
                m &= m - 1;
                int pos = lane + g.turn(c, layer, copy, j);
                if (pos >= g.width(layer))
                    pos -= g.width(layer);
                return 16 * pos + layer;
            };
            m &= ~(1u << r);
            int a = other(rank == 0 ? 1 : 0);
            int b = other(rank == 2 ? 1 : 2);
            assert(count < 102);
            entry[count++] = {Id(i), Id(std::min(a, b)), Id(std::max(a, b))};
        }
    }
};

// Three degree-three errors can leave just one unsatisfied check.
// A column through it leaves two checks u,v. Match a column through
// each of u,v on both remaining rows, allowing one adjacent change.
static __attribute__((noinline)) void trio(Receiver &f, const Matrix &g, int t, int base, Correction &best) {
    auto delta = [&](int i) { return get(f.word, i) ? -f.y[i] : int(f.y[i]); };
    Neighbors center, left, right;
    // One parity error may also displace the initial check itself.
    for (int dt : {0, -1, 1}) {
        if (t + dt < 0 || t + dt >= g.p)
            continue;
        int initial = base + (dt ? delta(g.k + g.index(std::min(t, t + dt))) : 0);
        center.fill(g, f, t + dt);
        for (int j = 0; j < center.count; ++j) {
            auto c = center.entry[j];
            constexpr int step[][2] = {{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
            for (auto [du, dv] : step) {
                if (dt && (du || dv))
                    break;
                int u = c.u + du, v = c.v + dv;
                int parity = du ? std::min(u, int(c.u)) : dv ? std::min(v, int(c.v)) : -1;
                left.fill(g, f, u);
                right.fill(g, f, v);
                for (int a = 0; a < left.count; ++a) {
                    auto x = left.entry[a];
                    if (x.i == c.i)
                        continue;
                    for (int b = 0; b < right.count; ++b) {
                        auto y = right.entry[b];
                        int distance = std::abs(x.u - y.u) + std::abs(x.v - y.v);
                        if (distance > int(!dt && !du && !dv))
                            continue;
                        if (y.i == x.i || y.i == c.i)
                            continue;
                        int score = initial + delta(c.i) + delta(x.i) + delta(y.i);
                        int at = parity;
                        if (distance)
                            at = x.u != y.u ? std::min(x.u, y.u) : std::min(x.v, y.v);
                        if (at >= 0)
                            score += delta(g.k + g.index(at));
                        if (score < best.cost)
                            best = {score, c.i, x.i, y.i};
                    }
                }
            }
        }
    }
}

// Reuse the full layered schedule while it is live. Each data arc
// contributes one shifted block. At least 64 parity bits follow the
// data, so even the final unaligned word load stays in the frame.
static __attribute__((noinline)) void scheduled(const Beliefs &b, const Byte *word, Word *s) {
    const Matrix &g = b.g;
    assert(g.p >= 64 && g.p <= 512);
    memset(s, 0, words(g.p) * sizeof(Word));
    for (int r = 0; r < g.L; ++r) {
        Word row = 0;
        int end = b.first[r + 1] - 2 - int(g.lag);
        for (int e = b.first[r]; e < end; ++e) {
            int i = b.arc[e].base;
            Word v;
            memcpy(&v, word + i / 8, sizeof v);
            v = (v >> (i & 7)) & (bit(std::min(g.z, g.k - i)) - 1);
            row ^= v << b.arc[e].turn;
        }
        int w = g.width(r), i = g.start(r), shift = i & 63;
        Word v = (row ^ (row >> w)) & (bit(w) - 1);
        s[i / 64] |= v << shift;
        if (shift + w > 64)
            s[i / 64 + 1] |= v >> (64 - shift);
    }
}

// A data error can cancel all but one of its checks against a parity
// error. Rank adjacent data columns by residual weight, promoting exact
// matches and matches leaving a single parity column. Score each trial
// against the original posterior, including every induced parity flip.
static __attribute__((noinline)) Correction repair(Receiver &f, const Matrix &g, const Beliefs *b = nullptr) {
    Word s[64];
    if (b && g.p >= 64 && g.p <= 512) {
        scheduled(*b, f.word, s);
        parity_syndrome(g, f.word, s);
    } else
        syndrome(g, f.word, s);
    int weight = 0;
    for (int j = 0; j < words(g.p); ++j)
        weight += __builtin_popcountll(s[j]);
    if (!weight || weight > 16)
        return {};
    auto toggle = [&](int i) { g.column(i, [&](int r) { s[r / 64] ^= bit(r); }); };
    auto delta = [&](int i) { return get(f.word, i) ? -f.y[i] : int(f.y[i]); };
    auto residual = [&](int r) { return int(s[r / 64] >> (r % 64) & 1); };
    auto parity = [&](int w) {
        if (w > (g.lag ? 3 : 2))
            return false;
        int t = g.p;
        for (int j = 0; j < words(g.p); ++j)
            for (Word a = s[j]; a;) {
                int r = 63 - __builtin_clzll(a);
                t = std::min(t, g.time(j * 64 + r));
                a ^= bit(r);
            }
        if (t == g.p)
            return false;
        int at = g.k + g.index(t);
        if (g.degree(at) != w)
            return false;
        bool match = true;
        g.column(at, [&](int r) { match &= residual(r) != 0; });
        return match;
    };
    constexpr int limit = 32;
    int rank[limit], id[limit], count = 0;
    Byte col_hits[6144];
    const bool fast_hits = g.k <= int(sizeof(col_hits));
    if (fast_hits) {
        memset(col_hits, 0, g.k);
        Reencode<2>::data_columns(g, [&](int i, int, int r) { col_hits[i] = Byte(col_hits[i] + residual(r)); });
    }
    auto visit = [&](int i, int hits) {
        int w = weight + g.degree(i) - 2 * hits;
        if (!hits || w > 8 || f.pinned(i))
            return;
        if (w && w <= 3) {
            toggle(i);
            if (parity(w))
                w = 0;
            toggle(i);
        }
        int score = w * 128 + std::abs(f.y[i]);
        if (count == limit && score >= rank[limit - 1])
            return;
        int a = std::min(count, limit - 1);
        while (a && score < rank[a - 1]) {
            rank[a] = rank[a - 1];
            id[a] = id[a - 1];
            --a;
        }
        rank[a] = score;
        id[a] = i;
        if (count < limit)
            ++count;
    };
    if (!fast_hits && g.z <= 31 && g.hub_degree < 16) {
        // Rotate the residual once per block edge. The lanes of each
        // block occupy consecutive checks within a layer. Only positions
        // touching a failed check can enter the existing ranking.
        uint32_t layer[Matrix::max_layers];
        for (int r = 0; r < g.L; ++r) {
            int at = g.start(r), shift = at % 64, w = g.width(r);
            Word v = s[at / 64] >> shift;
            if (shift + w > 64)
                v |= s[at / 64 + 1] << (64 - shift);
            layer[r] = uint32_t(v & (bit(w) - 1));
        }
        for (int c = 0; c < g.blocks; ++c) {
            int first = c * g.z, length = std::min(g.z, g.k - first);
            uint32_t one = 0, two = 0, four = 0, eight = 0;
            g.block(c, [&](int r, int turn) {
                if (!layer[r])
                    return;
                Word repeated = layer[r] | (Word(layer[r]) << g.width(r));
                uint32_t v = uint32_t(repeated >> turn);
                uint32_t a = one & v, b = two & a;
                eight ^= four & b;
                four ^= b;
                two ^= a;
                one ^= v;
            });
            uint32_t active = (one | two | four | eight) & ((1u << length) - 1);
            for (; active; active &= active - 1) {
                int j = first_set32(active);
                int hits = ((one >> j) & 1) + 2 * ((two >> j) & 1) +
                           4 * ((four >> j) & 1) + 8 * ((eight >> j) & 1);
                visit(first + j, hits);
            }
        }
    } else {
        for (int i = 0; i < g.k; ++i) {
            int hits = 0;
            if (fast_hits)
                hits = col_hits[i];
            else
                g.column(i, [&](int r) { hits += residual(r); });
            visit(i, hits);
        }
    }
    // Every immediate neighbor can be pinned while a displaced
    // triple remains eligible on the next row.
    bool triples = weight == 1 && f.n > 8192 && !g.peg && !g.expanded && !g.lag && g.triples <= 544;
    if (!count && !triples)
        return {};
    int base = f.measure();
    Correction result;
    for (int j = -1; j < count; ++j) {
        int value = base, a = 0, history = 0;
        if (j >= 0) {
            toggle(id[j]);
            value += delta(id[j]);
        }
        for (int t = 0; t < g.p; ++t) {
            int r = g.index(t);
            a ^= residual(r);
            if (g.lag)
                a ^= history >> 6;
            history = ((history & 63) << 1) | a;
            if (a)
                value += delta(g.k + r);
        }
        if (j < 0)
            result.cost = value;
        else {
            toggle(id[j]);
            if (value < result.cost)
                result = {value, id[j]};
        }
    }
    // Limit the extra row inversions to sparse failures on the
    // long codes. The one-step staircase makes adjacency exact.
    if (triples) {
        int r = 0;
        while (!residual(r))
            ++r;
        trio(f, g, g.time(r), base, result);
    }
    return result;
}

inline bool alternative(Receiver &f, const Matrix &g, const Beliefs *b = nullptr) {
    auto trial = repair(f, g, b);
    if (trial.first < 0)
        return false;
    trial.apply(f.word);
    f.save(trial.cost);
    trial.apply(f.word);
    return !f.single && f.emit(1);
}

// Complete an estimate by systematic re-encoding before comparing costs.
inline void complete(Receiver &f, const Beliefs *b = nullptr) {
    f.trim();
    memset(f.word + bytes(f.k), 0, bytes(f.n) - bytes(f.k));
    if (b && f.p >= 64 && f.p <= 512) {
        const Matrix &g = b->g;
        Word s[8];
        scheduled(*b, f.word, s);
        int a = 0;
        for (int t = 0; t < g.p; ++t) {
            int r = g.index(t);
            a ^= int((s[r / 64] >> (r % 64)) & 1);
            if (g.lag && t >= 7)
                a ^= get(f.word, g.k + g.index(t - 7));
            if (a)
                flip(f.word, g.k + r);
        }
    } else
        encode(f.n, f.k, f.word, f.word);
    f.save(f.measure());
}

// If a valid word contradicts several confident signs, a nearby
// weight-four difference can include one reliable position beyond
// the basis window. Match triples of strong discrepancies to a
// fourth column. All comparisons use the untouched channel costs.
static __attribute__((noinline)) void nearby(Receiver &f, const Matrix &g, int value) {
    constexpr int limit = 8;
    int id[limit], cost[limit], used = 0;
    for (int i = 0; i < f.n; ++i) {
        int v = get(f.word, i) ? f.y[i] : -f.y[i];
        if (v <= 0 || f.pinned(i) || (used == limit && v <= cost[limit - 1]))
            continue;
        int j = std::min(used, limit - 1);
        while (j && v > cost[j - 1]) {
            id[j] = id[j - 1];
            cost[j] = cost[j - 1];
            --j;
        }
        id[j] = i;
        cost[j] = v;
        if (used < limit)
            ++used;
    }
    assert(g.p <= 256);
    Word s[4] = {};
    auto change = [&](int j) { g.column(id[j], [&](int a) { s[a / 64] ^= bit(a); }); };
    for (int a = 2; a < used; ++a) {
        change(a);
        for (int b = 1; b < a; ++b) {
            change(b);
            for (int c = 0; c < b; ++c) {
                change(c);
                int wt = 0;
                for (Word v : s)
                    wt += __builtin_popcountll(v);
                int i = g.locate(s, wt);
                change(c);
                if (i < 0 || f.pinned(i))
                    continue;
                int delta = get(f.word, i) ? -f.y[i] : int(f.y[i]);
                int rank = value - cost[a] - cost[b] - cost[c] + delta;
                if (rank >= f.best)
                    continue;
                auto apply = [&]() {
                    flip(f.word, id[a]);
                    flip(f.word, id[b]);
                    flip(f.word, id[c]);
                    flip(f.word, i);
                };
                apply();
                f.save(rank);
                apply();
            }
            change(b);
        }
        change(a);
    }
}

// Convergence certifies a codeword but not its channel cost. For a
// short list of discrepancies, compare a raw channel basis before
// spending a lone call. The iteration buffers can be borrowed here
// because a single response always ends this decode.
static __attribute__((noinline)) bool converged(Receiver &f, const Matrix &g, Arena free) {
    int peak = 0;
    int value = f.measure(&peak);
    f.save(value);
    if (!f.single)
        return f.emit(1);
    if (f.p <= 256 && peak >= 40 && 4 * peak >= value && value <= 2 * f.p)
        nearby(f, g, value);
    if (f.p <= 256 && peak >= 48 && 3 * peak >= value && value <= 2 * f.p) {
        if (f.p <= 128)
            Reencode<2>::run(f, free, &g, {}, 1, 0, 96, 48, 0, 0);
        else
            Reencode<4>::run(f, free, &g, {}, 1, 0, 96, 48, 0, 0);
    }
    f.emit(1);
    return true;
}

static __attribute__((noinline)) void layered(Receiver &f, Arena mem, Beliefs &b, Arena free) {
    auto *acc = mem.take<int>(f.n);
    if (acc)
        memset(acc, 0, f.n * sizeof(int));
#if defined(WIDE) || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    b.cache_row(mem);
#endif
    b.reset(f);
    // Reencode<2/4> shares a 32-sweep prefix between the two search
    // schedules. Wider parities retain the cheaper 24-sweep BALANCED tier.
    const bool shared = f.p <= 256;
    const int steps[] = {6, 14, shared ? 32 : 24, 32};
    int done = 0;
    for (int stage = 0; stage <= int(f.gate.opts.effort); ++stage) {
        f.gate.stage = static_cast<bobcat_effort_t>(stage);
        for (; done < steps[stage];) {
            Beliefs::sweep<2>(b);
            ++done;
            if (acc)
                b.add(acc, f.n);
            if ((done == 1 || done % 4 == 0 || done == steps[stage]) && b.valid()) {
                b.pack(f);
                if (converged(f, b.g, free))
                    return;
            }
        }
        // Finish the shared BP prefix only once. In particular, do
        // not spend an extra verification call before DEEP repair.
        if (shared && stage == 2 && f.gate.opts.effort == BOBCAT_EFFORT_DEEP)
            continue;
        if (!f.single || stage == int(f.gate.opts.effort)) {
            b.pack(f);
            if ((stage == 3 || (shared && stage == 2)) && alternative(f, b.g, &b))
                return;
            complete(f, &b);
            if (!f.single && f.emit(1))
                return;
        }
    }
    if (f.gate.opts.effort == BOBCAT_EFFORT_DEEP || (shared && f.gate.opts.effort == BOBCAT_EFFORT_BALANCED))
        refine(f, mem, b, acc, done);
    if (!f.gate.accepted)
        f.emit(64);
#if BOBCAT_MAX_BLOCK > 16384
    // Long graphs have only one list slot while BP is live. After
    // every original proposal failed, recycle its workspace for one
    // posterior basis and a short list. Keep the gate history intact.
    if (f.n > 16384 && f.p >= 128 && f.p <= 256 && !f.single && !f.gate.accepted &&
        f.gate.opts.effort == BOBCAT_EFFORT_DEEP && !f.y.source.hard && !f.y.repeat && !f.gate.opts.known_mask &&
        f.gate.diag.verify_calls < std::min(f.gate.cap, f.gate.ceiling) && free.left > 350000) {
        f.slots = 8;
        f.used = f.worst = 0;
        f.sent = 0;
        f.best = f.bound = INT_MAX;
        f.list = free.take<Byte>(f.slots * bytes(f.k));
        assert(f.list);

        // The list reservation writes no bytes. Move x to the far end
        // before the first list insertion or basis allocation.
        auto posterior = reinterpret_cast<Soft *>(free.data + free.left) - f.n;
        memmove(posterior, b.x, sizeof(Soft) * f.n);
        free.left -= sizeof(Soft) * f.n;
        Reencode<4>::run(f, free, &b.g, {nullptr, posterior}, 1, 0, 360, 154, 4000, 435);
        f.emit(64);
    }
#endif
}

// Flooding offset min-sum for frames too large for the layered state.
// Each check retains two magnitudes, their minimum's block and sign,
// and the sign product. Each block contributes at most once to a check.
struct Compact {
    struct Bank {
        Id *pair;
        Byte *tag, *high;

        void add(int id, int v, int r) const {
            Id state = pair[r];
            int m = std::min(63, std::abs(v)), a = state & 63;
            state ^= v < 0 ? 128 : 0;
            if (m <= a) {
                int b = (a << 8) | ((id & 768) << 6);
                state = Id(b | (state & 128) | (v < 0 ? 64 : 0) | m);
                tag[r] = Byte(id);
                if (high)
                    high[r] = Byte(id >> 10);
            } else if (m < ((state >> 8) & 63))
                state = Id((state & 0xc0ff) | (m << 8));
            pair[r] = state;
        }
        int read(int id, int r, int sign, int offset) const {
            Id state = pair[r];
            int owner = tag[r] | ((state >> 6) & 768) | (high ? high[r] << 10 : 0);
            int m = state & 63;
            if (owner == id) {
                m = (state >> 8) & 63;
                sign = (state >> 6) & 1;
            }
            int a = std::max(0, m - offset);
            return ((state >> 7) & 1) ^ sign ? -a : a;
        }
    };
    Bank bank[2];
    Byte *signs;
    Soft *sum;
    int pick = -1;
    bool select = false;
    Byte *saved;
    const Matrix &g;
    Receiver &f;

    Compact(const Matrix &g, Receiver &f, Arena mem) : g(g), f(f) {
        for (int a : {0, 1}) {
            auto buf = mem.take<Byte>(3 * g.p);
            assert(buf);
            bank[a].pair = reinterpret_cast<Id *>(buf);
            bank[a].tag = buf + 2 * g.p;
            bank[a].high = g.blocks + g.L > 1024 ? mem.take<Byte>(g.p) : nullptr;
            assert(bank[a].high || g.blocks + g.L <= 1024);
        }
        signs = mem.take<Byte>(bytes(g.edges()));
        sum = signs ? mem.take<Soft>(g.p) : nullptr;
        saved = f.single ? mem.take<Byte>(bytes(f.k)) : nullptr;
    }

#ifdef WIDE
    // Each data block uses distinct layers. Within one layer a block
    // visits a consecutive run, wrapping at most once. Read the same
    // incoming messages on both passes so no vector array is needed.
    static unsigned mask(int n) { return ~0u >> (32 - n); }

    static unsigned bits(const Byte *p, int i, int n) {
        int len = bytes(i % 8 + n);
        p += i / 8;
        Word w = 0;
        for (int b = 0; b < len; ++b)
            w |= Word(p[b]) << (8 * b);
        return unsigned(w >> (i % 8)) & mask(n);
    }

    static void store(Byte *p, int i, int n, unsigned data) {
        int len = bytes(i % 8 + n);
        p += i / 8;
        Word w = 0;
        for (int b = 0; b < len; ++b)
            w |= Word(p[b]) << (8 * b);
        w &= ~(Word(mask(n)) << (i % 8));
        w |= Word(data & mask(n)) << (i % 8);
        for (int b = 0; b < len; ++b)
            p[b] = Byte(w >> (8 * b));
    }

    static __m512i sequence(int start) {
        static constexpr Id lanes[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                         16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
        return _mm512_add_epi16(_mm512_loadu_si512(lanes), _mm512_set1_epi16(short(start)));
    }

    // Keep the live posterior and extrinsics in registers. Clang
    // saves them across these calls, GCC allocates them across calls.
#if defined(__clang__)
#define BC_COMPACT_VECTOR __attribute__((always_inline))
#else
#define BC_COMPACT_VECTOR __attribute__((noinline))
#endif
    static BC_COMPACT_VECTOR __m512i incoming(const Bank &b, int id, unsigned sign, int offset, int pos,
                                              int base, int left, int size) {
        int n = std::min(size, left);
        auto pair = _mm512_maskz_loadu_epi16(mask(n), b.pair + pos);
        auto tag = _mm512_cvtepu8_epi16(_mm256_maskz_loadu_epi8(mask(n), b.tag + pos));
        if (n < size) {
            auto lo = mask(size - n);
            auto sel = sequence(-n);
            auto hi = _mm512_maskz_loadu_epi16(lo, b.pair + base);
            auto extra = _mm512_cvtepu8_epi16(_mm256_maskz_loadu_epi8(lo, b.tag + base));
            pair = _mm512_mask_permutexvar_epi16(pair, ~mask(n), sel, hi);
            tag = _mm512_mask_permutexvar_epi16(tag, ~mask(n), sel, extra);
        }
        auto src = _mm512_or_si512(tag, _mm512_and_si512(_mm512_srli_epi16(pair, 6), _mm512_set1_epi16(768)));
        auto own = _mm512_cmpeq_epi16_mask(src, _mm512_set1_epi16(short(id)));
        auto x = _mm512_mask_srli_epi16(pair, own, pair, 8);
        auto a = _mm512_and_si512(x, _mm512_set1_epi16(63));
        a = _mm512_subs_epu16(a, _mm512_set1_epi16(short(offset)));
        auto first = _mm512_test_epi16_mask(pair, _mm512_set1_epi16(64));
        auto neg = _mm512_test_epi16_mask(pair, _mm512_set1_epi16(128));
        neg ^= (first & own) | (sign & ~own);
        return _mm512_mask_sub_epi16(a, neg, _mm512_setzero_si512(), a);
    }

    static BC_COMPACT_VECTOR void accumulate(const Bank &b, Soft *sum, int id, __m512i v, int pos, int n) {
        auto lanes = mask(n);
        auto a = _mm512_maskz_loadu_epi16(lanes, b.pair + pos);
        auto clip = _mm512_set1_epi16(63);
        auto first = _mm512_and_si512(a, clip);
        auto second = _mm512_and_si512(_mm512_srli_epi16(a, 8), clip);
        auto q = _mm512_min_epi16(clip, _mm512_abs_epi16(v));
        auto take = _mm512_cmple_epi16_mask(q, first);
        auto next = _mm512_min_epi16(second, _mm512_max_epi16(first, q));
        auto out = _mm512_or_si512(_mm512_min_epi16(q, first), _mm512_slli_epi16(next, 8));
        auto neg = _mm512_movepi16_mask(v);
        auto marks = _mm512_and_si512(a, _mm512_set1_epi16(short(0xc0c0)));
        marks = _mm512_mask_mov_epi16(marks, take,
                                      _mm512_or_si512(_mm512_and_si512(marks, _mm512_set1_epi16(128)),
                                                      _mm512_set1_epi16(short((id & 768) << 6))));
        marks = _mm512_mask_add_epi16(marks, neg & take, marks, _mm512_set1_epi16(64));
        marks = _mm512_xor_si512(marks, _mm512_maskz_set1_epi16(neg, 128));
        _mm512_mask_storeu_epi16(b.pair + pos, lanes, _mm512_or_si512(out, marks));
        _mm256_mask_storeu_epi8(b.tag + pos, lanes & take, _mm256_set1_epi8(char(id)));
        if (sum) {
            auto s = _mm512_maskz_loadu_epi16(lanes, sum + pos);
            s = _mm512_add_epi16(s, Beliefs::lookup32(v));
            _mm512_mask_storeu_epi16(sum + pos, lanes, _mm512_min_epi16(s, _mm512_set1_epi16(8192)));
        }
    }

    static BC_COMPACT_VECTOR int minimum(__m512i x, int n, int &lane) {
        auto a = _mm512_mask_mov_epi16(_mm512_set1_epi16(32767), mask(n), _mm512_abs_epi16(x));
        auto b = _mm256_min_epi16(_mm512_castsi512_si256(a), _mm512_extracti64x4_epi64(a, 1));
        auto c = _mm_min_epi16(_mm256_castsi256_si128(b), _mm256_extracti128_si256(b, 1));
        int m = _mm_extract_epi16(_mm_minpos_epu16(c), 0);
        lane = first_set32(_mm512_mask_cmpeq_epi16_mask(mask(n), a, _mm512_set1_epi16(short(m))));
        return m;
    }

#undef BC_COMPACT_VECTOR

    // Within a block the sign vector is arc-major, each arc has width
    // equal to the number of actual data bits (possibly shortened).
    static __attribute__((noinline)) void group(Compact &c, int round, int pos, int force, int &score,
                                                int block, int edge, int len, const int *rows, const int *end,
                                                const int *base) {
        int to = round & 1, start = block * c.g.z;
        int size = std::min(c.g.z, c.g.k - start);
        int offset = c.sum ? 0 : round <= 12 ? 6 : 5;
        for (int j = 0; j < size; j += 32) {
            int n = std::min(size - j, 32), i = start + j;
            auto raw = _mm256_maskz_loadu_epi8(mask(n), c.f.y.soft + i);
            auto x = _mm512_cvtepi8_epi16(_mm256_max_epi8(raw, _mm256_set1_epi8(-127)));
            if (pos >= i && pos < i + n)
                x = _mm512_mask_add_epi16(x, 1u << (pos - i), x, _mm512_set1_epi16(short(force)));
            unsigned decision = c.signs ? 0 : bits(c.f.word, i, n);
            auto row = [&](int a) {
                int r = rows[a] + j;
                return r < end[a] ? r : r - end[a] + base[a];
            };
            auto read = [&](int a, int r) {
                unsigned sign = c.signs ? bits(c.signs, edge + a * size + j, n) : decision;
                return incoming(c.bank[1 - to], block, sign, offset, r, base[a], end[a] - r, n);
            };
            if (round)
                for (int a = 0; a < len; ++a)
                    x = _mm512_add_epi16(x, read(a, row(a)));
            if (c.select) {
                int lane = 0, m = minimum(x, n, lane), value = len * 9 - 2 * m;
                if (value > score) {
                    score = value;
                    c.pick = i + lane;
                }
            }
            for (int a = 0; a < len; ++a) {
                int r = row(a), count = std::min(n, end[a] - r);
                auto q = round ? _mm512_sub_epi16(x, read(a, r)) : x;
                accumulate(c.bank[to], c.sum, block, q, r, count);
                if (count < n) {
                    auto tail = _mm512_permutexvar_epi16(sequence(count), q);
                    accumulate(c.bank[to], c.sum, block, tail, base[a], n - count);
                }
                if (c.signs)
                    store(c.signs, edge + a * size + j, n, _mm512_movepi16_mask(q));
            }
            store(c.f.word, i, n, _mm512_movepi16_mask(x));
        }
    }
#elif BOBCAT_FEC_TU_ISA == 4
    // Lane j visits check (turn+j) mod width. If the run crosses
    // the seam, its two backing windows, each eight checks long,
    // are disjoint. Table extensions preserve the other lanes.
    struct Ring {
        int pos, base, left;
        static constexpr Byte seq[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};

        template <class T> uint16x8_t read(const T *p) const {
            auto b = reinterpret_cast<const Byte *>(p);
            if (left >= 8)
                return vreinterpretq_u16_u8(vld1q_u8(b + 2 * pos));
            int start = pos + left - 8;
            auto i = vsubq_u8(vld1q_u8(seq), vdupq_n_u8(Byte(2 * left)));
            auto lo = vqtbl1q_u8(vld1q_u8(b + 2 * start), vaddq_u8(i, vdupq_n_u8(16)));
            return vreinterpretq_u16_u8(vqtbx1q_u8(lo, vld1q_u8(b + 2 * base), i));
        }
        uint8x8_t tags(const Byte *p) const {
            if (left >= 8)
                return vld1_u8(p + pos);
            auto w = vcombine_u8(vld1_u8(p + pos + left - 8), vld1_u8(p + base));
            return vqtbl1_u8(w, vadd_u8(vld1_u8(seq), vdup_n_u8(Byte(8 - left))));
        }
        template <class T> void write(T *p, uint16x8_t values) const {
            auto b = reinterpret_cast<Byte *>(p);
            auto v = vreinterpretq_u8_u16(values);
            if (left >= 8) {
                vst1q_u8(b + 2 * pos, v);
                return;
            }
            auto first = b + 2 * (pos + left - 8), second = b + 2 * base;
            auto i = vaddq_u8(vld1q_u8(seq), vdupq_n_u8(Byte(2 * left)));
            vst1q_u8(first, vqtbx1q_u8(vld1q_u8(first), v, vsubq_u8(i, vdupq_n_u8(16))));
            vst1q_u8(second, vqtbx1q_u8(vld1q_u8(second), v, i));
        }
        void mark(Byte *p, uint8x8_t v) const {
            if (left >= 8) {
                vst1_u8(p + pos, v);
                return;
            }
            auto first = p + pos + left - 8, second = p + base;
            auto i = vadd_u8(vld1_u8(seq), vdup_n_u8(Byte(left)));
            vst1_u8(first, vtbx1_u8(vld1_u8(first), v, vsub_u8(i, vdup_n_u8(8))));
            vst1_u8(second, vtbx1_u8(vld1_u8(second), v, i));
        }
    };
    static constexpr Byte lane[8] = {1, 2, 4, 8, 16, 32, 64, 128};
    static Byte mask8(uint16x8_t q) { return vaddv_u8(vand_u8(vmovn_u16(q), vld1_u8(lane))); }
    static uint16x8_t expand8(Byte sign) { return vtstq_u16(vdupq_n_u16(sign), vmovl_u8(vld1_u8(lane))); }
    static __attribute__((always_inline)) int16x8_t incoming8(const Bank &b, int id, Byte sign, int offset,
                                                              Ring window) {
        auto pair = window.read(b.pair);
        auto tag = vmovl_u8(window.tags(b.tag));
        auto src = vorrq_u16(tag, vandq_u16(vshrq_n_u16(pair, 6), vdupq_n_u16(768)));
        auto own = vceqq_u16(src, vdupq_n_u16(Id(id)));
        auto x = vbslq_u16(own, vshrq_n_u16(pair, 8), pair);
        auto m = vqsubq_u16(vandq_u16(x, vdupq_n_u16(63)), vdupq_n_u16(Id(offset)));
        auto first = vtstq_u16(pair, vdupq_n_u16(64));
        auto neg = veorq_u16(vtstq_u16(pair, vdupq_n_u16(128)), vbslq_u16(own, first, expand8(sign)));
        return vreinterpretq_s16_u16(vsubq_u16(veorq_u16(m, neg), neg));
    }
    // GCC needs a separate register set for the inverse permutation.
    // Clang keeps the active decisions live across the inlined work.
#if defined(__clang__)
    __attribute__((always_inline))
#else
    __attribute__((noinline))
#endif
    static void
    accumulate8(const Bank &b, Soft *sum, int id, int16x8_t v, Ring window) {
        auto a = window.read(b.pair);
        auto clip = vdupq_n_u16(63);
        auto first = vandq_u16(a, clip);
        auto second = vandq_u16(vshrq_n_u16(a, 8), clip);
        auto q = vminq_u16(clip, vreinterpretq_u16_s16(vabsq_s16(v)));
        auto take = vcleq_u16(q, first);
        auto next = vminq_u16(second, vmaxq_u16(first, q));
        auto out = vorrq_u16(vminq_u16(q, first), vshlq_n_u16(next, 8));
        auto neg = vcltq_s16(v, vdupq_n_s16(0));
        auto repl = vorrq_u16(vandq_u16(neg, vdupq_n_u16(64)), vdupq_n_u16(Id((id & 768) << 6)));
        auto marks = vbslq_u16(take, repl, vandq_u16(a, vdupq_n_u16(0xc040)));
        marks = vorrq_u16(marks, vandq_u16(veorq_u16(a, neg), vdupq_n_u16(128)));
        window.write(b.pair, vorrq_u16(out, marks));
        window.mark(b.tag, vbsl_u8(vmovn_u16(take), vdup_n_u8(Byte(id)), window.tags(b.tag)));
        if (sum) {
            static constexpr Beliefs::Tables table;
            auto phi = Beliefs::lookup8(v, vld1q_u8_x4(table.lo), vld1q_u8(table.high));
            auto s = vaddq_u16(window.read(sum), vreinterpretq_u16_s16(phi));
            window.write(sum, vminq_u16(s, vdupq_n_u16(8192)));
        }
    }
    // Use arc-major signs only for complete, byte-aligned groups.
    static __attribute__((noinline)) void group8(Compact &c, int round, int pos, int force, int &score,
                                                 int block, int edge, int len, int size, const int *rows,
                                                 const int *end, const int *base) {
        int to = round & 1, start = block * c.g.z;
        int offset = c.sum ? 0 : round <= 12 ? 6 : 5;
        for (int j = 0; j < size; j += 8) {
            auto i = start + j;
            auto x = vmovl_s8(vmax_s8(vld1_s8(c.f.y.soft + i), vdup_n_s8(-127)));
            if (pos >= i && pos < i + 8)
                x = vaddq_s16(x, vreinterpretq_s16_u16(
                                     vandq_u16(expand8(Byte(1u << (pos - i))), vdupq_n_u16(Id(force)))));
            auto window = [&](int a) {
                int r = rows[a] + j;
                if (r >= end[a])
                    r += base[a] - end[a];
                return Ring{r, base[a], end[a] - r};
            };
            auto read = [&](int a, Ring w) {
                Byte sign = c.signs ? c.signs[(edge + a * size + j) / 8] : c.f.word[i / 8];
                return incoming8(c.bank[1 - to], block, sign, offset, w);
            };
            if (round)
                for (int a = 0; a < len; ++a)
                    x = vaddq_s16(x, read(a, window(a)));
            if (c.select) {
                auto magn = vabsq_s16(x);
                int m = vminvq_s16(magn), value = len * 9 - 2 * m;
                if (value > score) {
                    score = value;
                    c.pick = i + first_set32(mask8(vceqq_s16(magn, vdupq_n_s16(Soft(m)))));
                }
            }
            for (int a = 0; a < len; ++a) {
                auto w = window(a);
                auto q = round ? vsubq_s16(x, read(a, w)) : x;
                accumulate8(c.bank[to], c.sum, block, q, w);
                if (c.signs)
                    c.signs[(edge + a * size + j) / 8] = mask8(vcltq_s16(q, vdupq_n_s16(0)));
            }
            c.f.word[i / 8] = mask8(vcltq_s16(x, vdupq_n_s16(0)));
        }
    }
#endif

    static __attribute__((noinline)) void step(Compact &c, int round, int pos, int force) {
        auto &f = c.f;
        auto &g = c.g;
        int to = round & 1, from = 1 - to, edge = 0, score = INT_MIN;
        if (c.sum)
            memset(c.sum, 0, g.p * sizeof(Soft));
        memset(c.bank[to].pair, 63, 2 * g.p);
#if BOBCAT_FEC_TU_ISA == 4
        // Tag updates may merge a partial set of lanes on the first visit.
        memset(c.bank[to].tag, 0, g.p);
#endif
        if (!round) {
            memset(f.word, 0, bytes(f.n));
            if (c.signs)
                memset(c.signs, 0, bytes(g.edges()));
        }
        int rows[Matrix::max_layers], end[Matrix::max_layers], base[Matrix::max_layers];
        auto update = [&](int i, int id, int len) {
            int q[Matrix::max_layers], x = f.input(i) + (i == pos ? force : 0);
            if (round) {
                // When per-edge signs do not fit, approximate the other
                // signs by the last decision. The minimum is always exact.
                for (int a = 0; a < len; ++a) {
                    int r = rows[a], sign = c.signs ? get(c.signs, edge + a) : get(f.word, i);
                    q[a] = c.bank[from].read(id, r, sign, c.sum ? 0 : round <= 12 ? 6 : 5);
                    x += q[a];
                }
            }
            if (c.select && !f.pinned(i)) {
                int value = len * 9 - 2 * std::abs(x);
                if (value > score) {
                    score = value;
                    c.pick = i;
                }
            }
            if (get(f.word, i) != (x < 0))
                flip(f.word, i);
            for (int a = 0; a < len; ++a, ++edge) {
                int r = rows[a], v = round ? x - q[a] : x;
                c.bank[to].add(id, v, r);
                if (c.sum)
                    c.sum[r] = Soft(std::min(8192, c.sum[r] + Beliefs::lookup(v)));
                if (c.signs && get(c.signs, edge) != (v < 0))
                    flip(c.signs, edge);
            }
        };
        for (int block = 0; block < g.blocks; ++block) {
            int count = 0;
            g.block(block, [&](int r, int turn) {
                base[count] = g.start(r);
                end[count] = g.start(r) + g.width(r);
                rows[count++] = g.start(r) + turn;
            });
            int stop = std::min(g.k, (block + 1) * g.z);
#ifdef WIDE
            if (g.z >= 16 && !c.bank[to].high && f.y.soft && !f.y.repeat && !f.gate.opts.known_mask) {
                group(c, round, pos, force, score, block, edge, count, rows, end, base);
                edge += count * (stop - block * g.z);
                continue;
            }
#elif BOBCAT_FEC_TU_ISA == 4
            int size = stop - block * g.z;
            if (g.z >= 16 && !(g.z % 8) && !(size % 8) && !c.bank[to].high && f.y.soft && !f.y.repeat &&
                !f.gate.opts.known_mask) {
                group8(c, round, pos, force, score, block, edge, count, size, rows, end, base);
                edge += count * size;
                continue;
            }
#endif
            for (int i = block * g.z; i < stop; ++i) {
                update(i, block, count);
                for (int a = 0; a < count; ++a)
                    if (++rows[a] == end[a])
                        rows[a] = base[a];
            }
        }
        for (int t = 0; t < g.p; ++t) {
            rows[0] = g.index(t);
            if (t + 1 < g.p)
                rows[1] = g.index(t + 1);
            if (g.lag && t + 7 < g.p)
                rows[2] = g.index(t + 7);
            update(g.k + rows[0], g.blocks + t % g.L, 1 + (t + 1 < g.p) + (g.lag && t + 7 < g.p));
        }
        assert(edge == g.edges());
        // When there is room, exclude the minimum exactly and use the
        // aggregate magnitude as an approximation for other positions.
        if (c.sum) {
            for (int i = 0; i < g.p; ++i) {
                auto &a = c.bank[to].pair[i];
                int total = c.sum[i], rest = total - Beliefs::lookup(a & 63);
                a = Id((a & 0xc0c0) | std::min(63, Beliefs::invert(total)) |
                       (std::min(63, Beliefs::invert(rest)) << 8));
            }
        }
    }

    int metric(bool &valid) const {
        Word s[64];
        g.reduce(f.word, s);
        int a = 0, cost = 0, history = 0;
        valid = true;
        int first = 0;
#ifdef WIDE
        if (f.y.soft && !f.y.repeat && !f.gate.opts.known_mask) {
            auto sum = _mm512_setzero_si512();
            for (; first + 64 <= f.k; first += 64) {
                Word bits;
                memcpy(&bits, f.word + first / 8, 8);
                auto q = _mm512_loadu_si512(f.y.soft + first);
                q = _mm512_max_epi8(q, _mm512_set1_epi8(-127));
                auto m = _mm512_maskz_abs_epi8(bits ^ _mm512_movepi8_mask(q), q);
                sum = _mm512_add_epi64(sum, _mm512_sad_epu8(m, _mm512_setzero_si512()));
            }
            cost = int(_mm512_reduce_add_epi64(sum));
        }
#elif BOBCAT_FEC_TU_ISA == 4
        if (f.y.soft && !f.y.repeat && !f.gate.opts.known_mask) {
            auto sum = vdupq_n_s32(0);
            for (; first + 8 <= f.k; first += 8) {
                auto q = vmax_s8(vld1_s8(f.y.soft + first), vdup_n_s8(-127));
                auto diff =
                    veor_u8(vclt_s8(q, vdup_n_s8(0)), vtst_u8(vdup_n_u8(f.word[first / 8]), vld1_u8(lane)));
                sum = vpadalq_s16(sum, vmovl_s8(vand_s8(vreinterpret_s8_u8(diff), vabs_s8(q))));
            }
            cost = vaddvq_s32(sum);
        }
#endif
        for (int i = first; i < f.k; ++i) {
            int q = f.y[i];
            if (get(f.word, i) != (q < 0) && !f.pinned(i))
                cost += std::abs(q);
        }
        for (int t = 0; t < g.p; ++t) {
            int r = g.index(t), i = g.k + r, q = f.y[i];
            a ^= int((s[r / 64] >> (r % 64)) & 1);
            if (g.lag)
                a ^= history >> 6;
            history = ((history & 63) << 1) | a;
            valid &= a == get(f.word, i);
            if (a != (q < 0))
                cost += std::abs(q);
        }
        return cost;
    }
};

static __attribute__((noinline)) void compact(Receiver &f, Arena mem, const Matrix &g) {
    Compact c(g, f, mem);
    constexpr int steps[] = {8, 16, 32, 48};
    int end = steps[int(f.gate.opts.effort)];
    bool expand = false;
    int choices[3], count = 0;
    int best = INT_MAX, at = 0, sign = 0, pos = -1;
    Correction change;
    auto stage = BOBCAT_EFFORT_ULTRA_FAST;
    int last = -1, previous = 0, location = -1;
    // The first evaluation records up to three different uncertain
    // positions. Restart from the channel for either sign of each.
    for (int j = 0; j <= 2 * count; ++j) {
        int pick = j ? choices[(j - 1) / 2] : -1;
        int force = j ? (j % 2 ? -2048 : 2048) : 0;
        int limit = j ? (expand ? 44 : 28) : end;
        for (int t = 0; t <= limit; ++t) {
            f.gate.stage = j ? BOBCAT_EFFORT_DEEP
                             : static_cast<bobcat_effort_t>(t <= 8    ? 0
                                                            : t <= 16 ? 1
                                                            : t <= 32 ? 2
                                                                      : 3);
            if (!j && c.sum && end == 48 && t == 32)
                expand = f.allowance() >= 2 * f.p;
            c.select = !j && c.sum && (t == 48 || (expand && (t == 32 || t == 40)));
            c.pick = -1;
            Compact::step(c, t, pick, force);
            if (c.pick >= 0) {
                bool fresh = true;
                for (int i = 0; i < count; ++i)
                    fresh &= choices[i] != c.pick;
                if (fresh) {
                    assert(count < 3);
                    choices[count++] = c.pick;
                }
            }
            Correction trial;
            if (!j && t == 48)
                trial = repair(f, g);
            if (!f.single) {
                // At most twelve bias probes plus one residual repair.
                if (j && (expand ? t != 22 && t != 44 : t < 8 || t % 4))
                    continue;
                Byte tail = f.word[(f.k - 1) / 8];
                if (trial.first >= 0) {
                    trial.apply(f.word);
                    f.trim();
                    if (f.gate.offer(f.word))
                        return;
                    trial.apply(f.word);
                    f.word[(f.k - 1) / 8] = tail;
                }
                f.trim();
                if (f.gate.offer(f.word))
                    return;
                f.word[(f.k - 1) / 8] = tail;
                continue;
            }
            bool valid;
            int value = c.metric(valid);
            if (trial.first >= 0)
                value = trial.cost;
            if (value < best) {
                change = trial;
                best = value;
                stage = f.gate.stage;
                at = t;
                sign = force;
                pos = pick;
                if (c.saved)
                    memcpy(c.saved, f.word, bytes(f.k));
            }
            last = t;
            previous = force;
            location = pick;
            if (valid) {
                if (!j)
                    count = 0;
                break;
            }
        }
    }
    if (f.single) {
        // On the largest frames there may be no room for a second
        // payload. Replay only the winning prefix with the same bias.
        if (c.saved)
            memcpy(f.word, c.saved, bytes(f.k));
        else if (last != at || previous != sign || location != pos) {
            c.select = false;
            for (int t = 0; t <= at; ++t)
                Compact::step(c, t, pos, sign);
        }
        f.gate.stage = stage;
        if (change.first >= 0)
            change.apply(f.word);
        f.trim();
        f.gate.offer(f.word);
    }
}

// The small workspace can keep a layered decoder by packing each edge
// into four bits. Even message levels allow exact half-sums. At degree
// four these are at most 112, while the degree-13 columns need 364.
struct Packed {
    Receiver &f;
    const Matrix &g;
    int split;
    Soft *large;
    Llr *small;
    Byte *edges;
    Beliefs exact;
    bool precise;
    static constexpr Llr value[16] = {0, 2, 4, 8, 12, 20, 32, 56, 0, -2, -4, -8, -12, -20, -32, -56};
#ifdef WIDE
    using Level = Soft;
#else
    using Level = Byte;
#endif
    static constexpr Level level[64] = {0, 0, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5,
                                        5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
                                        6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7};

    Packed(Receiver &f, const Matrix &g, Arena mem)
        : f(f), g(g), split(g.hubs * g.z), large(nullptr), small(nullptr), edges(nullptr), exact(g) {
        precise = f.n <= 5120 && f.p <= 256 && exact.compressed(mem);
        if (!precise) {
            large = mem.take<Soft>(split);
            small = mem.take<Llr>(f.n - split);
            edges = mem.take<Byte>((g.edges() + 1) / 2 + 16);
        }
    }
    void reset() {
        if (precise) {
            exact.compress();
            exact.reset(f);
            return;
        }
        memset(large, 0, sizeof(Soft) * split);
        memset(small, 0, f.n - split);
        memset(edges, 0, (g.edges() + 1) / 2 + 16);
    }
    void fix(int i, int a) {
        if (precise)
            exact.x[i] += Soft(a);
        else if (i < split)
            large[i] = Soft(a / 2);
        else
            small[i - split] = a < 0 ? -127 : 127;
    }
    int posterior(int i) const {
        if (precise)
            return exact.x[i];
        int s = i < split ? large[i] : small[i - split];
        if (i >= split && std::abs(s) == 127)
            s = s < 0 ? -1024 : 1024;
        return f.input(i) + 2 * s;
    }
    void adjust(int i, int d) {
        if (i < split) {
            if (std::abs(large[i]) != 1024)
                large[i] += Soft(d);
        } else if (std::abs(small[i - split]) != 127)
            small[i - split] += Llr(d);
    }
#ifdef WIDE
    inline __m512i received(int first, __mmask32 lanes, __m512i &s) const {
        auto channel = _mm256_maskz_loadu_epi8(lanes, f.y.soft + first);
        auto a = _mm512_maskz_cvtepi8_epi16(lanes, _mm256_max_epi8(channel, _mm256_set1_epi8(-127)));

        if (first < split)
            s = _mm512_maskz_loadu_epi16(lanes, large + first);
        else {
            auto v = _mm256_maskz_loadu_epi8(lanes, small + (first - split));
            s = _mm512_maskz_cvtepi8_epi16(lanes, v);
            auto fixed = _mm512_cmpeq_epi16_mask(_mm512_abs_epi16(s), _mm512_set1_epi16(127));
            auto mag = _mm512_set1_epi16(1024);
            s = _mm512_mask_mov_epi16(
                s, fixed, _mm512_mask_sub_epi16(mag, _mm512_movepi16_mask(s), _mm512_setzero_si512(), mag));
        }
        return _mm512_add_epi16(a, _mm512_add_epi16(s, s));
    }
    inline __m512i decode32(int edge, __mmask16 pairs, __mmask32 lanes, __m512i values) const {
        auto packed = _mm256_cvtepu8_epi16(_mm_maskz_loadu_epi8(pairs, edges + edge / 2));
        auto indices = _mm256_and_si256(_mm256_or_si256(packed, _mm256_slli_epi16(packed, 4)),
                                        _mm256_set1_epi16(0x0f0f));
        return _mm512_permutexvar_epi16(_mm512_maskz_cvtepu8_epi16(lanes, indices), values);
    }
    template <bool write> void arc32(int first, int length, int edge, Soft *sum, Soft *sign, int damp) {
        __mmask32 lanes = 0xffffffffu >> (32 - length);
        __mmask16 pairs = __mmask16((1u << (length / 2)) - 1);
        auto values = _mm512_maskz_cvtepi8_epi16(0xffff, _mm256_maskz_loadu_epi8(0xffff, value));
        auto m = decode32(edge, pairs, lanes, values);
        __m512i s;
        auto q = _mm512_sub_epi16(received(first, lanes, s), m);
        auto p = Beliefs::lookup32(q);
        auto u = _mm512_maskz_loadu_epi16(lanes, sum);
        auto signs = _mm512_xor_si512(q, _mm512_maskz_loadu_epi16(lanes, sign));
        if constexpr (!write) {
            u = _mm512_min_epi16(_mm512_add_epi16(u, p), _mm512_set1_epi16(8192));
            _mm512_mask_storeu_epi16(sum, lanes, u);
            _mm512_mask_storeu_epi16(sign, lanes, signs);
        } else {
            auto h = Beliefs::update32(_mm512_sub_epi16(u, p), signs, m, damp);
            auto i = _mm512_min_epi16(_mm512_abs_epi16(h), _mm512_set1_epi16(63));
            auto code =
                _mm512_permutex2var_epi16(_mm512_loadu_si512(level), i, _mm512_loadu_si512(level + 32));
            code = _mm512_mask_add_epi16(code, _mm512_movepi16_mask(h), code, _mm512_set1_epi16(8));
            auto two =
                _mm256_maddubs_epi16(_mm512_maskz_cvtepi16_epi8(lanes, code), _mm256_set1_epi16(0x1001));
            _mm256_mask_cvtepi16_storeu_epi8(edges + edge / 2, pairs, two);
            auto next = _mm512_permutexvar_epi16(code, values);
            auto delta = _mm512_srai_epi16(_mm512_sub_epi16(next, m), 1);
            auto mask = lanes & _mm512_cmpneq_epi16_mask(_mm512_abs_epi16(s), _mm512_set1_epi16(1024));
            s = _mm512_add_epi16(s, delta);
            if (first < split)
                _mm512_mask_storeu_epi16(large + first, mask, s);
            else
                _mm512_mask_cvtepi16_storeu_epi8(small + (first - split), mask, s);
        }
    }
#endif
#if BOBCAT_FEC_TU_ISA == 4
    template <bool write, int damp>
    __attribute__((noinline)) void lanes8(int first, int length, int edge, Soft *sum, Soft *sign) {
        static constexpr Beliefs::Tables table;
        auto high = vld1q_u8(table.high);
        for (int j = 0; j < length; j += 8, edge += 8) {
            uint32_t u;
            memcpy(&u, edges + edge / 2, 4);
            auto bytes0 = vreinterpret_u8_u32(vdup_n_u32(u));
            auto id = vzip1_u8(vand_u8(bytes0, vdup_n_u8(15)), vshr_n_u8(bytes0, 4));
            auto values = vld1q_s8(value);
            auto m = vmovl_s8(vqtbl1_s8(values, id));
            int i = first + j;
            auto sample = vmax_s8(vld1_s8(f.y.soft + i), vdup_n_s8(-127));
            auto raw = i < split ? vld1q_s16(large + i) : vmovl_s8(vld1_s8(small + (i - split)));
            auto fixed = vceqq_s16(vabsq_s16(raw), vdupq_n_s16(i < split ? 1024 : 127));
            auto limit = vbslq_s16(vcltzq_s16(raw), vdupq_n_s16(-1024), vdupq_n_s16(1024));
            auto x = vbslq_s16(fixed, limit, raw);
            auto q = vsubq_s16(vaddw_s8(vaddq_s16(x, x), sample), m);
            auto tptr = &table;
            const Byte *bins = level;
#if defined(__GNUC__) && !defined(__clang__)
            // Keep each table load next to its lookup on GCC.
            __asm__("" : "+r"(tptr), "+r"(bins));
#endif
            auto phi = Beliefs::lookup8(q, vld1q_u8_x4(tptr->lo), high);
            int t = j;
            auto mag = vld1q_s16(sum + t);
            auto neg = veorq_s16(vld1q_s16(sign + t), q);
            if constexpr (!write) {
                vst1q_s16(sum + t, vminq_s16(vaddq_s16(mag, phi), vdupq_n_s16(8192)));
                vst1q_s16(sign + t, neg);
            } else {
                auto inv = vld1q_u8_x4(tptr->inv);
                auto h = Beliefs::update8<damp>(vsubq_s16(mag, phi), neg, m, inv);
                auto index = vmovn_u16(vreinterpretq_u16_s16(vminq_s16(vabsq_s16(h), vdupq_n_s16(63))));
                auto code = vqtbl4_u8(vld1q_u8_x4(bins), index);
                code = vorr_u8(code, vand_u8(vmovn_u16(vcltzq_s16(h)), vdup_n_u8(8)));
                auto merged = vorr_u8(vuzp1_u8(code, code), vshl_n_u8(vuzp2_u8(code, code), 4));
                uint32_t pair = vget_lane_u32(vreinterpret_u32_u8(merged), 0);
                memcpy(edges + edge / 2, &pair, 4);
                auto delta = vshrq_n_s16(vsubq_s16(vmovl_s8(vqtbl1_s8(values, code)), m), 1);
                auto next = vbslq_s16(fixed, raw, vaddq_s16(raw, delta));
                if (i < split)
                    vst1q_s16(large + i, next);
                else
                    vst1_s8(small + (i - split), vmovn_s16(next));
            }
        }
    }
#endif
    template <bool write, int damp>
    int pass(int edge, const Arc *arc, int count, int w, Soft *sum, Soft *sign) {
        for (int a = 0; a < count; ++a) {
            int first = arc[a].base, shift = arc[a].turn;
            int length = first < g.k ? std::min(g.z, g.k - first) : w - shift;
#ifdef WIDE
            if (f.y.soft && !f.y.repeat && !f.gate.opts.known_mask && !((edge | length) & 1)) {
                arc32<write>(first, length, edge, sum + shift, sign + shift, damp);
                edge += length;
                continue;
            }
#endif
            int j = 0;
#if BOBCAT_FEC_TU_ISA == 4
            if (f.y.soft && !f.y.repeat && !f.gate.opts.known_mask && !(edge & 1)) {
                j = length & ~7;
                if (j)
                    lanes8<write, damp>(first, j, edge, sum + shift, sign + shift);
                edge += j;
            }
#endif
            for (; j < length; ++j, ++edge) {
                Byte &v = edges[edge / 2];
                int d = 4 * (edge % 2), m = value[(v >> d) & 15];
                int i = first + j, q = posterior(i) - m, t = shift + j;
                if constexpr (!write) {
                    sum[t] = Soft(std::min(8192, sum[t] + Beliefs::lookup(q)));
                    sign[t] ^= Soft(q);
                } else {
                    int h = Beliefs::invert(sum[t] - Beliefs::lookup(q));
                    if ((sign[t] ^ q) < 0)
                        h = -h;
                    h += (m - h) * damp / 16;
                    int u = level[std::min(63, std::abs(h))] | (h < 0 ? 8 : 0);
                    v = Byte((v & ~(15 << d)) | (u << d));
                    adjust(i, (value[u] - m) / 2);
                }
            }
        }
        return edge;
    }
    // A single layer fits on the stack. In either representation its
    // final data arc may be short and the staircase may wrap.
    int arcs(Arc *arc, int r) {
        if (precise) {
            exact.arc = arc;
            exact.layer(r);
            exact.arc = nullptr;
            return exact.first[r + 1];
        }
        int count = 0;
        for (int c = 0; c < g.blocks; ++c) {
            int copy;
            auto mask = g.layers(c, copy);
            if (mask & (1u << r)) {
                int rank = __builtin_popcount(mask & ((1u << r) - 1));
                arc[count++] = {Id(c * g.z), Id(g.turn(c, r, copy, rank))};
            }
        }
        assert(count + 2 + g.lag <= layer_limit);
        arc[count++] = {Id(g.k + g.start(r)), 0};
        arc[count++] = {Id(g.k + g.start((r + g.L - 1) % g.L)), Id(!r)};
        if (g.lag)
            arc[count++] = {Id(g.k + g.start((r + g.L - 7) % g.L)), Id(r < 7)};
        return count;
    }

    template <int damp> static __attribute__((noinline)) void sweep(Packed &b) {
        Arc arc[layer_limit];
        if (b.precise) {
            b.exact.arc = arc;
            Beliefs::sweep<damp, true>(b.exact);
            b.exact.arc = nullptr;
            return;
        }
        const Matrix &g = b.g;
        int edge = 0;
        for (int r = 0; r < g.L; ++r) {
            int w = g.width(r), count = b.arcs(arc, r);
            // Each row starts on a byte, with at most one unused nibble.
            edge = (edge + 1) & ~1;
            Soft sum[64]{}, sign[64]{};
            b.pass<false, 0>(edge, arc, count, w, sum, sign);
            for (int j = 0; j < w; ++j) {
                sum[j] = sum[j + w] = Soft(std::min(8192, sum[j] + sum[j + w]));
                sign[j] = sign[j + w] = sign[j] ^ sign[j + w];
            }
            edge = b.pass<true, damp>(edge, arc, count, w, sum, sign);
        }
        assert(g.edges() <= edge && edge < g.edges() + g.L);
    }
    bool valid() const {
        if (precise)
            exact.pack(f);
        else {
            memset(f.word, 0, bytes(f.n));
            for (int i = 0; i < f.n; ++i)
                if (posterior(i) < 0)
                    flip(f.word, i);
        }
        Word s[8];
        syndrome(g, f.word, s);
        for (int j = 0; j < words(g.p); ++j)
            if (s[j])
                return false;
        return true;
    }
    // Use the same energy heuristic for the queue in either layout.
    // A fixed variable contributes 2048 * 8 to the normalization.
    __attribute__((noinline)) int energy(int depth, bool &good) {
        good = true;
        int edge = 0, total = depth * 16384;
        for (int i = 0; i < f.n; ++i)
            total += 8 * std::abs(f.input(i)) + (g.degree(i) - 1) * Batch::normal(posterior(i));
        Arc arc[layer_limit];
        for (int r = 0; r < g.L; ++r) {
            int w = g.width(r), count = arcs(arc, r);
            if (!precise)
                edge = (edge + 1) & ~1;
            Soft sum[64]{}, sign[64]{};
            for (int a = 0; a < count; ++a) {
                int first = arc[a].base, shift = arc[a].turn;
                int length = first < g.k ? std::min(g.z, g.k - first) : w - shift;
#ifdef WIDE
                if (precise ||
                    (f.y.soft && !f.y.repeat && !f.gate.opts.known_mask && !((edge | length) & 1))) {
                    __mmask32 lanes = 0xffffffffu >> (32 - length);
                    __m512i p, m;
                    if (precise) {
                        p = _mm512_maskz_loadu_epi16(lanes, exact.x + first);
                        m = _mm512_cvtepi8_epi16(_mm256_maskz_loadu_epi8(lanes, exact.msg + edge));
                    } else {
                        __m512i s;
                        auto values =
                            _mm512_maskz_cvtepi8_epi16(0xffff, _mm256_maskz_loadu_epi8(0xffff, value));
                        p = received(first, lanes, s);
                        m = decode32(edge, __mmask16((1u << (length / 2)) - 1), lanes, values);
                    }
                    auto q = _mm512_sub_epi16(p, m);
                    auto mag = Batch::normal(q);
                    if (!precise) {
                        auto neg = _mm512_cmplt_epi16_mask(p, _mm512_set1_epi16(-1300));
                        auto pos = _mm512_cmpgt_epi16_mask(p, _mm512_set1_epi16(1300));
                        mag = _mm512_mask_sub_epi16(mag, neg, mag, _mm512_slli_epi16(m, 3));
                        mag = _mm512_mask_add_epi16(mag, pos, mag, _mm512_slli_epi16(m, 3));
                    }
                    auto norm = _mm512_madd_epi16(_mm512_maskz_mov_epi16(lanes, mag), _mm512_set1_epi16(1));
                    total -= _mm512_reduce_add_epi32(norm);
                    auto phi =
                        _mm512_add_epi16(_mm512_maskz_loadu_epi16(lanes, sum + shift), Beliefs::lookup32(q));
                    _mm512_mask_storeu_epi16(sum + shift, lanes,
                                             _mm512_min_epi16(phi, _mm512_set1_epi16(8192)));
                    auto signs = _mm512_or_si512(_mm512_and_si512(q, _mm512_set1_epi16(-32768)),
                                                 _mm512_srli_epi16(p, 15));
                    auto v = _mm512_xor_si512(signs, _mm512_maskz_loadu_epi16(lanes, sign + shift));
                    _mm512_mask_storeu_epi16(sign + shift, lanes, v);
                    edge += length;
                    continue;
                }
#endif
                for (int j = 0; j < length; ++j, ++edge) {
                    int m = precise ? exact.msg[edge] : value[(edges[edge / 2] >> (4 * (edge % 2))) & 15];
                    int p = posterior(first + j), q = p - m;
                    total -= Batch::normal(q);
                    // In the packed representation an imposed decision
                    // keeps its sentinel in place of a running sum.
                    if (!precise && std::abs(p) > 1300 && !f.pinned(first + j))
                        total += p > 0 ? -8 * m : 8 * m;
                    int lane = j + shift;
                    sum[lane] = Soft(std::min(8192, sum[lane] + Beliefs::lookup(q)));
                    sign[lane] ^= Soft((q < 0 ? -32768 : 0) + (p < 0));
                }
            }
            for (int j = 0; j < w; ++j) {
                good &= !((sign[j] ^ sign[j + w]) & 1);
                int h = Beliefs::invert(sum[j] + sum[j + w]);
                total += Batch::logpart[std::min(h, 63)] + ((sign[j] ^ sign[j + w]) < 0 ? 16 * h : 0);
            }
        }
        assert(g.edges() <= edge && edge < g.edges() + g.L);

        return total;
    }

    // A four-way start avoids committing the entire search to the
    // estimated reliability of one initial bit.
    void seed(Decisions &queue) const {
        int chosen[2] = {-1, -1}, best[2] = {INT_MIN, INT_MIN};
        for (int i = 0; i < f.n; ++i) {
            int q = posterior(i);
            if (std::abs(q) >= 800)
                continue;
            int score = 30 * (g.degree(i) > 4) - std::abs(std::abs(q) - 1);
            if (score > best[1]) {
                int j = score > best[0] ? 0 : 1;
                if (!j) {
                    best[1] = best[0];
                    chosen[1] = chosen[0];
                }
                best[j] = score;
                chosen[j] = i;
            }
        }
        if (chosen[1] < 0)
            return;
        queue.push(400000u << 12, chosen[0], posterior(chosen[0]));
        uint32_t a = queue.pop(), b = queue.pop();
        queue.push(a, chosen[1], posterior(chosen[1]));
        queue.push(b, chosen[1], posterior(chosen[1]));
    }

    // Elimination borrows the entire arena after the two sorting
    // passes. The next conditioned path rebuilds its state from input.
    __attribute__((noinline)) void search(Decisions &queue, int budget, Arena mem) {
        int margin = f.allowance(), ep = 0, shown = INT_MAX;
        if (margin < 2 * f.p || !f.best)
            budget = 8;
        if (precise) {
            seed(queue);
            budget -= 4;
        }
        bool short_code = f.p <= 256;
        int trial = 0;
        for (int t = 0; t < budget; ++t) {
            uint32_t id = 0;
            int depth = 0, e = 0;
            bool good = true;
            if (t) {
                if (!queue.size)
                    break;
                id = queue.pop();
                reset();
                depth = queue.condition(id, [&](int i, int v) { fix(i, v); });
                if (precise) {
                    for (int j = 0; j < 9; ++j)
                        sweep<1>(*this);
                    for (int j = 0; j < 3; ++j)
                        sweep<6>(*this);
                } else if (short_code) {
                    for (int j = 0; j < 10; ++j)
                        sweep<1>(*this);
                    sweep<2>(*this);
                } else {
                    for (int j = 0; j < 15; ++j)
                        sweep<1>(*this);
                }
                if (short_code)
                    e = energy(depth, good);
                if (good && valid()) {
                    f.save(f.measure());
                    int reserve = precise ? 20 : short_code ? 90 : 88;
                    if ((!f.single || f.best <= margin - reserve) && f.emit(1))
                        return;
                    continue;
                }
            }
            if (short_code) {
                if (!t)
                    e = energy(depth, good);
                if (!t)
                    ep = e;
                // A key reserves 20 bits for the biased energy and
                // branch charge. At |q| < 800 the latter is < 26000.
                int64_t prev = t ? int(id >> 12) - 400000 : 0;
                int64_t cost = prev * 30 / 100 + (int64_t(e) - ep) * (precise ? 150 : 117) / 100 + 400000;
                cost = std::clamp<int64_t>(cost, 0, 1000000);
                id = (uint32_t(cost) << 12) | (id & Decisions::mask);
            }
            bool use = short_code && (t < (precise ? 4 : 5) || t % (precise ? 2 : 3) == 0);
            auto last = reinterpret_cast<Soft *>(mem.data + mem.left) - f.n;
            assert(precise ? last == exact.x : reinterpret_cast<Byte *>(last) >= edges);
            int pick = -1, score = INT_MIN, chosen = 0;
            for (int i = 0; i < f.n; ++i) {
                int q = posterior(i);
                if (use)
                    last[i] = Soft(q);
                if (std::abs(q) >= 800)
                    continue;
                int value = short_code ? (g.degree(i) > 4 ? (precise ? 15 : 14) : 0) - std::abs(q)
                                       : 6 * g.degree(i) - 2 * std::abs(q - (q >= 0 ? 1 : -1));
                if (value > score) {
                    score = value;
                    pick = i;
                    chosen = q;
                }
            }
            if (depth < 24 && pick >= 0 && (t || !queue.size))
                queue.push(id, pick, chosen);
            if (!use)
                continue;
            // Only path decisions carry artificial information. A strong
            // unconstrained posterior can also exceed the branch cutoff.
            queue.condition(id, [&](int i, int) { last[i] = Soft(f.input(i)); });
            int width = precise ? 370 : 410, num = precise ? 3 * trial : t;
            int pairs = num % 3 ? 152 : width;
            int limit = precise ? 10800 : 18000;
            int span = width + (precise ? 130 : 128);
            if (f.p <= 128)
                Reencode<2>::run(f, mem, &g, {nullptr, last}, 1, num, width, pairs, limit, span, nullptr, 4);
            else
                Reencode<4>::run(f, mem, &g, {nullptr, last}, 1, num, width, pairs, limit, span, nullptr, 4);
            ++trial;
            if (!f.single && f.best < shown) {
                shown = f.best;
                if (f.emit(1))
                    return;
            }
            if (f.single && (precise || t) && f.best <= margin - (precise ? 20 : 32) &&
                f.best <= ep / 16 - (precise ? 5 : 12))
                return;
        }
    }

    static __attribute__((noinline)) bool run(Receiver &f, Arena mem, const Matrix &g) {
        int counts[Matrix::max_layers]{};
        for (int c = 0; c < g.blocks; ++c) {
            int copy;
            for (auto m = g.layers(c, copy); m; m &= m - 1)
                if (++counts[first_set32(m)] + 2 + g.lag > layer_limit)
                    return false;
        }
        // This scoped buffer stores one candidate and both queue arrays.
        alignas(8) Byte storage[4096];
        Arena local{storage, sizeof storage};
        // A dense short graph can borrow the working word's space.
        // All candidate data and the queue survive in local storage.
        int split = g.hubs * g.z;
        auto pad = [](int n) { return (n + 7) & ~7; };
        bool borrow = pad(2 * split) + pad(f.n - split) + pad((g.edges() + 1) / 2 + 16) > mem.left;
        if (borrow)
            mem = {f.word, 32768};
        Packed b(f, g, mem);
        if (!b.precise && (!b.large || !b.small || !b.edges))
            return false;
        int budget = f.n <= 6144 ? 28 : (borrow ? 48 : 64);
        Byte *best = local.take<Byte>(bytes(f.k));
        auto word = borrow ? local.take<Byte>(bytes(f.n)) : f.word;
        Decisions queue;
        if (!best || !word || !queue.init(local, budget))
            return false;
        assert(!f.used);
        f.word = word;
        f.list = best;
        b.reset();
        constexpr int steps[] = {6, 14, 24, 40};
        int done = 0;
        for (int stage = 0; stage <= int(f.gate.opts.effort); ++stage) {
            int end = b.precise && stage == 3 ? 32 : steps[stage];
            f.gate.stage = static_cast<bobcat_effort_t>(stage);
            while (done < end) {
                sweep<2>(b);
                ++done;
                if ((done == 1 || done % 4 == 0 || done == end) && b.valid()) {
                    if (converged(f, g, mem))
                        return true;
                }
            }
            if (!f.single || stage == int(f.gate.opts.effort)) {
                if (stage == 3 && alternative(f, g))
                    return true;
                complete(f);
                if (!f.single && f.emit(1))
                    return true;
            }
        }
        if (f.gate.opts.effort == BOBCAT_EFFORT_DEEP)
            b.search(queue, budget, mem);
        if (!f.gate.accepted)
            f.emit(64);
        return true;
    }
};

static __attribute__((noinline)) void decode(int n, int k, const Channel &y, Byte *data, Gate &gate, bool low,
                                             bool greedy) {
    // A systematic payload can pass independently of parity errors.
    // Preserve the short clean path when verification can try again.
    if (!greedy && gate.opts.verify_cb && gate.cap > 1) {
        y.pack(0, k, data);
        if (gate.opts.known_mask)
            for (int i = 0; i < k; ++i)
                if (get(gate.opts.known_mask, i) && get(gate.opts.known_bits, i) != get(data, i))
                    flip(data, i);
        if (gate.offer(data))
            return;
    }
    Arena mem{data, greedy ? 8192 : low ? 32768 : 524288};
    Receiver f(n, k, y, gate, mem, low);
    // Even the broad 4096-column elimination and the full match
    // buckets fit independently in the remaining 172 KiB.
    int hi_bytes = n - k > 64 ? int(Receiver::Columns::capacity * sizeof(Word)) : 0;
    if (!low && !greedy && n >= 6144 && n <= 16384 && f.p >= 49 && algebraic(n, k) &&
        f.y.soft && !gate.opts.known_mask &&
        mem.left - f.slots * bytes(k) >= n * (f.p > 96 ? 16 : 12) + 176160) {
        f.all = mem.take<Word>(n);
        f.upper = mem.take<uint32_t>(f.p > 96 ? 2 * n : n);
#ifdef WIDE
        if (mem.left - f.slots * bytes(k) >= 4096 * 4 + 176160)
            f.samples = mem.take<uint32_t>(4096);
#else
        if (mem.left - f.slots * bytes(k) >= n * 4 + 176160)
            f.samples = mem.take<uint32_t>(n);
#endif
    } else if (!low && !greedy && algebraic(n, k) && n >= 1536 && f.y.soft && !gate.opts.known_mask &&
        mem.left - f.slots * bytes(k) >= int(sizeof(Receiver::Columns)) + hi_bytes + 176128) {
        f.columns = mem.take<Receiver::Columns>(1);
        f.columns->hi = hi_bytes ? mem.take<Word>(Receiver::Columns::capacity) : nullptr;
        f.columns->count = 0;
    }
    Arena compact_mem = mem;
    if (greedy)
        y.pack(0, n, f.word);
    else {
        f.list = mem.take<Byte>(f.slots * bytes(k));
        assert(f.list);
        f.hard();
    }
    int deferred = -1;
    if (direct(f, greedy, deferred) || greedy)
        return;
    if (n <= 2048 && f.p >= 32 && !f.used && !gate.opts.known_mask && short_pair(f, mem))
        return;
    if (algebraic(n, k)) {
        if (!f.single && !f.used && f.slots < 64) {
            int stride = 2 * (f.p + 6);
            int available = compact_mem.left - 38 * f.p - 408;
            int reserve = std::min(328, (mem.left - 38 * f.p - 400) / 40);
            int slots = std::min(64, (available - 40 * reserve) / stride);
            if (slots > f.slots) {
                mem = compact_mem;
                f.slots = slots;
                f.stride = stride;
                f.list = mem.take<Byte>(slots * stride);
                assert(f.list);
            }
        }
        return small(f, mem, low);
    }
    Matrix g(n, k);
    if (!(low && n <= 8192 && g.p <= 512 && Packed::run(f, compact_mem, g))) {
        Beliefs b(g);
        Arena work = mem;
        if (b.init(work))
            layered(f, work, b, mem);
        else
            compact(f, compact_mem, g);
    }
    // Append only to DEEP so every shorter effort remains a prefix.
    // Packed may have replaced word with a pointer into its local arena.
    if (deferred >= 0 && gate.opts.effort == BOBCAT_EFFORT_DEEP &&
        !gate.accepted && gate.diag.verify_calls < gate.cap) {
        f.word = data;
        f.hard();
        flip(data, deferred);
        f.trim();
        gate.stage = BOBCAT_EFFORT_DEEP;
        gate.offer(data);
    }
}
} // namespace high
