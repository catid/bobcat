// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause

// A heap item denotes a set of absolute variable assignments. Both
// children share one link. Their low ID bit selects the sign.
struct Paths {
    struct Link {
        Id from, vertex;
    };
    struct Item {
        int score;
        Id id, depth;
        bool before(Item other) const { return score != other.score ? score < other.score : id < other.id; }
    };
    Link *links;
    Item *heap;
    int count = 0, size = 0, limit;
    bool init(Arena &mem, int n) {
        limit = n;
        links = mem.take<Link>(limit);
        heap = mem.take<Item>(limit + 2);
        return links && heap;
    }
    static int charge(int q) {
        // 256 log(1 + exp(-q / 11)), using the even part for both signs.
        static constexpr Byte add[] = {
            177, 166, 155, 145, 135, 126, 117, 109, 101, 94, 87, 80, 74, 68, 63, 58, 54, 49, 46, 42, 39, 35,
            32,  30,  27,  25,  23,  21,  19,  18,  16,  15, 14, 12, 11, 10, 10, 9,  8,  7,  7,  6,  6,  5,
            5,   4,   4,   4,   3,   3,   3,   2,   2,   2,  2,  2,  2,  1,  1,  1,  1,  1,  1,  1,  1};
        int a = std::abs(q);
        return (a < int(sizeof(add)) ? add[a] : 0) + (256 * std::max(-q, 0) + 5) / 11;
    }
    void branch(Item from, int pos, int cost, int q) {
        assert(count < limit && from.depth < 24);
        links[count] = {from.id, Id(pos)};
        int id = 2 * count++;
        for (int s : {-1, 1}) {
            Item a{cost + charge(s * q), Id(++id), Id(from.depth + 1)};
            int k = ++size;
            while (k > 1 && a.before(heap[k / 2])) {
                heap[k] = heap[k / 2];
                k /= 2;
            }
            heap[k] = a;
        }
    }
    Item pop() {
        Item a = heap[1], tail = heap[size--];
        int i = 1;
        while (2 * i <= size) {
            int j = 2 * i;
            if (j < size && heap[j + 1].before(heap[j]))
                ++j;
            if (!heap[j].before(tail))
                break;
            heap[i] = heap[j];
            i = j;
        }
        heap[i] = tail;
        return a;
    }
};

// 4A by default. Set to 1 for the 4B schedule. Short verified
// blocks retain their second pass in DEEP under either policy.
#ifndef BOBCAT_HIGH_PRUNE_DEEP
#define BOBCAT_HIGH_PRUNE_DEEP 0
#endif
static inline bool pruned(const Receiver &f) {
    return f.gate.opts.effort == BOBCAT_EFFORT_BALANCED || (BOBCAT_HIGH_PRUNE_DEEP && f.n > 1024);
}

// Each row here is a single parity check. A lane is a conditioned BP
// evaluation. All lanes restart from the same unconditioned state.
struct Batch {
    int row_capacity = 80;
    const Matrix &g;
    Receiver &f;
    const Beliefs &b;
    int margin, estimate, pass;
    int active = 0, edges = 0, lanes = 32, batches, keep;
    bool wide, small, tight;
    Id *pos, *index;
    int *begin;
    Soft *x, *sum, *sign, *row_q, *row_phi;
    Llr *channel, *initial, *msg, *pool;
    const Llr *prior;
    Byte *degree;
    Paths paths;
    struct Sample {
        int score;
        int slot;
    };
    Sample *rank;
    int retained = 0, worst = 0;
    using Item = Paths::Item;

    Batch(const Beliefs &b, Receiver &f, int margin, int estimate, int pass, const Llr *prior)
        : g(b.g), f(f), b(b), margin(margin), estimate(estimate), pass(pass), prior(prior) {
        wide = g.blocks >= 352;
        small = f.n <= 6144;
        // A verifier must see the same Pass 1 offers at both efforts.
        // Only single-result calls can use different first-pass budgets.
        tight = pruned(f) && (f.single || BOBCAT_HIGH_PRUNE_DEEP) &&
                f.n > 3072 && f.n <= 8192 && f.p >= 192 && f.p <= 256;
        if (tight) {
            batches = small ? 3 : 4;
            keep = 2;
            return;
        }
        if (f.p > 256) {
            batches = f.n <= 8192 ? (pass == 1 ? 7 : 11) : 4;
            keep = 0;
            return;
        }
        if (small) {
            if (f.p > 64) {
                batches = pass == 1 ? 3 : 5;
                keep = pass == 1 ? 3 : 6;
                return;
            }
            if (pass == 1) {
                batches = wide ? 12 : 11;
                keep = wide ? 24 : 19;
            } else if (pass == 4) {
                batches = 48;
                keep = 86;
            } else {
                batches = 56;
                keep = pass == 2 ? 135 : 118;
            }
            return;
        }
        if (pass == 1) {
            batches = f.n <= 8192 ? 6 : 5;
            keep = f.n <= 8192 ? 1 : 3;
        } else {
            batches = 9;
            keep = 4;
        }
    }

    // Larger check sets use two searches and no saved estimates.
    // The second starts at weaker decisions with a longer first sweep.
    bool restart() const { return pass == 2 && !keep; }

    // Reserve the saved estimates first. Once all paths have been
    // evaluated, the rest can be reused for elimination and scoring.
    bool reserve(Arena mem, Arena &spare) {
        pos = mem.take<Id>(active);
        rank = mem.take<Sample>(keep);
        pool = mem.take<Llr>(active * keep);
        channel = mem.take<Llr>(active);
        spare = mem;
        if (!pos || !pool || !rank || (keep && spare.left < 70000))
            return false;
        begin = mem.take<int>(g.p + 1);
        sum = mem.take<Soft>(g.p);
        sign = mem.take<Soft>(g.p);
        index = mem.take<Id>(edges);
        initial = mem.take<Llr>(edges);
        degree = mem.take<Byte>(active);
        row_q = mem.take<Soft>(row_capacity * lanes);
        row_phi = mem.take<Soft>(row_capacity * lanes);
        // The workspace starts on a 64-byte boundary. Reserve a full
        // extra line across ISAs for aligning the posterior array.
        auto buffer = mem.take<Byte>(64 + lanes * (2 * active + edges));
        if (!buffer)
            return false;
        auto offset = (64 - (uintptr_t(buffer) & 63)) & 63;
        x = reinterpret_cast<Soft *>(buffer + offset);
        msg = reinterpret_cast<Llr *>(x + lanes * active);
        if (!begin || !sum || !sign || !index || !initial || !channel || !degree || !row_q || !row_phi ||
            !x || !msg)
            return false;
        if (!keep) {
            int room = (mem.left - 16) / (12 * lanes) - 1;
            if (room < batches)
                return false;
            int cap_batches = f.n <= 8192 ? (pass == 1 ? 7 : 11) : 4;
            batches = std::min(cap_batches, room);
        }
        if (!paths.init(mem, (batches + 1) * lanes))
            return false;
        int capacity = std::min(384, int(mem.left / (2 * lanes * sizeof(Soft))));
#ifndef SCALAR
        // Align the row buffers when slack permits, without changing
        // the selected width, row capacity or path budget.
        int pad = (64 - (uintptr_t(mem.data) & 63)) & 63;
        if (mem.left >= 2 * lanes * capacity * int(sizeof(Soft)) + pad)
            mem.take<Byte>(pad);
#endif
        if (capacity > row_capacity) {
            auto both = mem.take<Soft>(2 * lanes * capacity);
            if (both) {
                row_q = both;
                row_phi = both + lanes * capacity;
                row_capacity = capacity;
            }
        }
        return true;
    }

    static Llr clip(int v) { return Llr(std::min(127, std::max(-127, v))); }

#ifdef WIDE
    // A full layer fits in 16 lanes for p <= 256. Fold the frozen
    // contributions in check order and compact the live edges in arc
    // order. A temporary dword carries vertex, message and check.
    __attribute__((noinline)) void project_edges(const int *acc) {
        auto seq = _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
        auto one = _mm512_set1_epi32(1), zero = _mm512_setzero_si512();
        int t = 0, live = 0;
        for (int r = 0; r < g.L; ++r) {
            int w = g.width(r), start = g.start(r);
            auto width = _mm512_set1_epi32(w);
            auto counts = zero, mag = zero, signs = zero;
            __mmask16 used = (1u << w) - 1;
            for (int e = b.first[r]; e < b.first[r + 1]; ++e) {
                int len = b.length(e, r), i = b.arc[e].base;
                __mmask16 valid = (1u << len) - 1;
                auto v = _mm512_maskz_loadu_epi32(valid, acc + i);
                auto m = _mm512_cvtepi8_epi32(_mm_maskz_loadu_epi8(valid, b.msg + t));
                auto y = _mm512_cvtepi16_epi32(_mm256_maskz_loadu_epi16(valid, b.x + i));
                t += len;
                auto q = _mm512_sub_epi32(y, m);
                auto frozen = _mm512_mask_cmplt_epi32_mask(valid, v, zero);
                auto active = __mmask16(valid ^ frozen);
                auto turn = _mm512_set1_epi32(b.arc[e].turn);
                auto dst = _mm512_add_epi32(seq, turn);
                dst = _mm512_min_epu32(dst, _mm512_sub_epi32(dst, width));
                auto src = _mm512_sub_epi32(seq, turn);
                src = _mm512_min_epu32(src, _mm512_add_epi32(src, width));
                auto row = _mm512_add_epi32(dst, _mm512_set1_epi32(start));
                auto label = _mm512_or_si512(_mm512_slli_epi32(row, 24),
                                             _mm512_slli_epi32(_mm512_and_si512(m, _mm512_set1_epi32(255)), 16));
                _mm512_mask_compressstoreu_epi32(msg + 4 * live, active, _mm512_or_si512(label, v));
                unsigned k = active;
                __asm__("" : "+r"(k));
                k -= (k >> 1) & 0x5555u;
                k = (k & 0x3333u) + ((k >> 2) & 0x3333u);
                k = (k + (k >> 4)) & 0x0f0fu;
                live += int((k + (k >> 8)) & 31);
                // lookup32 operates on words. Keep the low word of
                // each signed dword and discard the sign extension.
                auto p = _mm512_and_si512(Beliefs::lookup32(q), _mm512_set1_epi32(65535));
                auto z = _mm512_or_si512(_mm512_and_si512(q, _mm512_set1_epi32(32768)),
                                         _mm512_srli_epi32(y, 31));
                mag = _mm512_add_epi32(mag, _mm512_permutexvar_epi32(src, _mm512_maskz_mov_epi32(frozen, p)));
                signs = _mm512_xor_si512(signs, _mm512_permutexvar_epi32(src, _mm512_maskz_mov_epi32(frozen, z)));
                counts = _mm512_add_epi32(counts, _mm512_permutexvar_epi32(src, _mm512_maskz_mov_epi32(active, one)));
            }
            _mm512_mask_storeu_epi32(begin + start + 1, used, counts);
            _mm512_mask_cvtepi32_storeu_epi16(sign + start, used, signs);
            _mm512_mask_cvtepi32_storeu_epi16(sum + start, used, _mm512_min_epi32(mag, _mm512_set1_epi32(8192)));
        }
        assert(t == g.edges() && live == edges);
        begin[0] = 0;
        for (int r = 0; r < g.p; ++r)
            begin[r + 1] += begin[r];
        for (int i = 0; i < live; ++i) {
            uint32_t entry;
            memcpy(&entry, msg + 4 * i, 4);
            int a = begin[entry >> 24]++;
            index[a] = Id(entry);
            initial[a] = Llr(entry >> 16);
        }
    }
#endif

    bool prepare(Arena &mem, int *acc) {
        int vars[100]{}, links[100]{};
        auto confidence = [&](int i) {
            if (f.pinned(i))
                return 100;
            int q = b.x[i], y = f.y[i];
            if ((q < 0) != (y < 0))
                return 0;
            return std::min({std::abs(q), std::abs(int(prior[i])), std::abs(y) + 28, 100});
        };
        for (int i = 0; i < f.n; ++i) {
            int u = confidence(i);
            if (u < 100) {
                ++vars[u];
                links[u] += g.degree(i);
            }
        }
        int cut = -1;
        Arena spare{};
        for (int width : {32, 16}) {
            if (pass > 1 && width == 32)
                continue;
            lanes = width;
            active = edges = 0;
            int cap = pass == 1 ? (small ? 86 : 80) : pass == 3 ? 90 : 92;
            if (tight)
                cap = small ? 74 : 70;
            for (int u = 0; u <= cap; ++u) {
                active += vars[u];
                edges += links[u];
            }
            int lower = width == 32 ? (small ? (tight ? 62 : 78) : 63) : 62;
            for (; cap >= lower; --cap) {
                if (active >= 1 && reserve(mem, spare)) {
                    cut = cap;
                    break;
                }
                active -= vars[cap];
                edges -= links[cap];
            }
            if (cut >= 0)
                break;
        }
        if (cut < 0)
            return false;
        mem = spare;
        int count = 0;
        memset(begin, 0, (g.p + 1) * sizeof(int));
        memset(sum, 0, g.p * sizeof(Soft));
        memset(sign, 0, g.p * sizeof(Soft));
        for (int i = 0; i < f.n; ++i) {
            if (confidence(i) <= cut) {
                pos[count] = Id(i);
                degree[count] = Byte(g.degree(i));
                channel[count] = Llr(f.y[i]);
                acc[i] = count++;
#ifdef SCALAR
                g.column(i, [&](int r) { ++begin[r + 1]; });
#endif
            } else
                acc[i] = -1;
        }
        assert(count == active);
#ifdef SCALAR
        for (int r = 0; r < g.p; ++r)
            begin[r + 1] += begin[r];
        assert(begin[g.p] == edges);
        // During filling, begin[r] is a cursor, one past the last
        // written edge. Shift the array back to starts afterwards.
        int t = 0;
        for (int r = 0; r < g.L; ++r) {
            int w = g.width(r);
            for (int e = b.first[r]; e < b.first[r + 1]; ++e) {
                int len = b.length(e, r), lane = b.arc[e].turn;
                for (int j = 0; j < len; ++j, ++t) {
                    int i = b.arc[e].base + j, v = acc[i];
                    int row = g.start(r) + lane;
                    if (++lane == w)
                        lane = 0;
                    if (v >= 0) {
                        int a = begin[row]++;
                        index[a] = Id(v);
                        initial[a] = b.msg[t];
                    } else {
                        int q = b.x[i] - b.msg[t];
                        sum[row] = Soft(std::min(8192, sum[row] + Beliefs::lookup(q)));
                        sign[row] ^= Soft((q < 0 ? -32768 : 0) + (b.x[i] < 0));
                    }
                }
            }
        }
        assert(t == g.edges());
#else
#ifdef WIDE
        if (g.p <= 256)
            project_edges(acc);
        else
#endif
        {
            // The lane messages are dead until reset(). Stage active
            // edges there in arc order so we can count rows without
            // regenerating the circulants for each selected variable.
            int live = 0, t = 0;
            for (int r = 0; r < g.L; ++r) {
                int w = g.width(r), base = g.start(r);
                for (int e = b.first[r]; e < b.first[r + 1]; ++e) {
                    int len = b.length(e, r), lane = b.arc[e].turn;
                    for (int j = 0; j < len; ++j, ++t) {
                        int i = b.arc[e].base + j, v = acc[i];
                        int row = base + lane;
                        if (++lane == w)
                            lane = 0;
                        // Inactive edges overwrite the next record. Even the
                        // last spare fits: 6*(edges+1) <= lanes*edges for
                        // at least one edge and 16 or more lanes.
                        int m = b.msg[t], x0 = b.x[i], q = x0 - m;
                        Id pair[3] = {Id(row), Id(v), Id(m)};
                        memcpy(msg + 6 * live, pair, 6);
                        live += v >= 0;
                        begin[row + 1] += v >= 0;
                        sum[row] = Soft(std::min(8192, sum[row] + (Beliefs::lookup(q) & (v >> 31))));
                        sign[row] ^= Soft(((q & 32768) | (x0 < 0)) & (v >> 31));
                    }
                }
            }
            assert(t == g.edges() && live == edges);
            for (int r = 0; r < g.p; ++r)
                begin[r + 1] += begin[r];
            for (int i = 0; i < live; ++i) {
                Id pair[3];
                memcpy(pair, msg + 6 * i, 6);
                int a = begin[pair[0]]++;
                index[a] = pair[1];
                initial[a] = Llr(pair[2]);
            }
        }
#endif
        for (int r = g.p; r > 0; --r)
            begin[r] = begin[r - 1];
        begin[0] = 0;
        return true;
    }

    void roots() {
        // Expand complete levels before using path costs to select a
        // frontier. A vertex cannot be selected twice in one path.
        int picked[5];
        int target = restart() ? 1 : pass == 4 ? 12 : pass == 3 ? 0 : pass == 1 && small ? 6 : 9;
        for (int i = 0; (1 << i) < lanes && i < active; ++i) {
            int best = INT_MIN, v = -1;
            for (int j = 0; j < active; ++j) {
                int q = prior[pos[j]];
                int score =
                    (pass == 3 || restart() ? 10 : 30) * (degree[j] > 4) - std::abs(std::abs(q) - target);
                if (score <= best)
                    continue;
                bool used = false;
                for (int k = 0; k < i; ++k)
                    used |= picked[k] == j;
                if (!used) {
                    best = score;
                    v = j;
                }
            }
            assert(v >= 0);
            picked[i] = v;
            Item level[16];
            int len = 1 << i;
            if (!i)
                level[0] = {};
            else
                for (int j = 0; j < len; ++j)
                    level[j] = paths.pop();
            for (int j = 0; j < len; ++j)
                paths.branch(level[j], v, level[j].score, prior[pos[v]]);
        }
    }

    void reset(const Item *set, int size) {
        for (int i = 0; i < active; ++i) {
            Soft q = b.x[pos[i]];
#ifdef WIDE
            _mm512_mask_storeu_epi16(x + lanes * i, mask(), _mm512_set1_epi16(q));
#else
            for (int j = 0; j < lanes; ++j)
                x[lanes * i + j] = q;
#endif
        }
        for (int i = 0; i < edges; ++i)
#ifdef WIDE
            _mm256_mask_storeu_epi8(msg + lanes * i, mask(), _mm256_set1_epi8(initial[i]));
#else
            memset(msg + lanes * i, Byte(initial[i]), lanes);
#endif
        for (int j = 0; j < size; ++j)
            for (int id = set[j].id; id;) {
                auto t = paths.links[(id - 1) / 2];
                x[lanes * t.vertex + j] += Soft(id & 1 ? -2048 : 2048);
                id = t.from;
            }
    }

#ifdef WIDE
    __mmask32 mask() const { return 0xffffffffu >> (32 - lanes); }
    __m512i load(const Soft *v) const { return _mm512_maskz_loadu_epi16(mask(), v); }
    __m512i extend(const Llr *v) const { return _mm512_cvtepi8_epi16(_mm256_maskz_loadu_epi8(mask(), v)); }
#endif
    template <int damp, int width>
#if defined(WIDE) && defined(__GNUC__) && !defined(__clang__)
    __attribute__((aligned(64)))
#endif
    static __attribute__((noinline)) void sweep(Batch &a) {
        int w = width ? width : a.lanes;
#ifdef WIDE
        auto read = [](const Soft *v) {
            if constexpr (width == 32)
                return _mm512_loadu_si512(v);
            return _mm512_zextsi256_si512(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(v)));
        };
        auto put = [](Soft *v, __m512i q) {
            if constexpr (width == 32)
                _mm512_storeu_si512(v, q);
            else
                _mm256_storeu_si256(reinterpret_cast<__m256i *>(v), _mm512_castsi512_si256(q));
        };
        auto extend = [](const Llr *m) {
            if constexpr (width == 32)
                return _mm512_cvtepi8_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(m)));
            auto x = _mm_loadu_si128(reinterpret_cast<const __m128i *>(m));
            return _mm512_zextsi256_si512(_mm256_cvtepi8_epi16(x));
        };
#elif (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 4) ||                    \
    (BOBCAT_FEC_TU_ISA == 5)
        static constexpr Beliefs::Tables table;
#if BOBCAT_FEC_TU_ISA == 4
        auto lo = vld1q_u8_x4(table.lo);
        auto high = vld1q_u8(table.high);
#elif BOBCAT_FEC_TU_ISA == 5
        const v128_t lo0 = wasm_v128_load(table.lo + 0), lo1 = wasm_v128_load(table.lo + 16),
                     lo2 = wasm_v128_load(table.lo + 32), lo3 = wasm_v128_load(table.lo + 48),
                     hi0 = wasm_v128_load(table.high);
        const v128_t inv0 = wasm_v128_load(table.inv + 0), inv1 = wasm_v128_load(table.inv + 16),
                     inv2 = wasm_v128_load(table.inv + 32), inv3 = wasm_v128_load(table.inv + 48);
#endif
#endif
        for (int r = 0; r < a.g.p; ++r) {
            int first = a.begin[r], last = a.begin[r + 1], deg = last - first;
            if (!deg)
                continue;
#ifdef WIDE
            if constexpr (width == 16) {
                if (deg <= a.row_capacity) {
                    // Every phi is nonnegative. Saturating at 32767
                    // and then clipping once to 8192 is exact.
                    __m512i sum512 = _mm512_zextsi256_si512(_mm256_set1_epi16(a.sum[r]));
                    __m512i sign512 = _mm512_zextsi256_si512(_mm256_set1_epi16(a.sign[r]));
                    int k = 0;
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 2
#endif
                    for (; k + 2 <= deg; k += 2) {
                        int j = first + k;
                        auto x0 =
                            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a.x + 16 * a.index[j]));
                        auto x1 =
                            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a.x + 16 * a.index[j + 1]));
                        auto x01 = _mm512_inserti64x4(_mm512_castsi256_si512(x0), x1, 1);
                        auto m01 = _mm512_cvtepi8_epi16(
                            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a.msg + 16 * j)));
                        auto q01 = _mm512_sub_epi16(x01, m01);
                        auto phi01 = Beliefs::lookup32(q01);
                        _mm512_storeu_si512(a.row_q + 16 * k, q01);
                        _mm512_storeu_si512(a.row_phi + 16 * k, phi01);
                        sign512 = _mm512_xor_si512(sign512, q01);
                        sum512 = _mm512_adds_epi16(sum512, phi01);
                    }
                    __m256i s256 = _mm256_min_epi16(_mm256_adds_epi16(_mm512_castsi512_si256(sum512),
                                                                     _mm512_extracti64x4_epi64(sum512, 1)),
                                                    _mm256_set1_epi16(8192));
                    __m256i sg256 = _mm256_xor_si256(_mm512_castsi512_si256(sign512),
                                                     _mm512_extracti64x4_epi64(sign512, 1));
                    if (k < deg) {
                        int j = first + k;
                        auto q = _mm512_sub_epi16(read(a.x + 16 * a.index[j]), extend(a.msg + 16 * j));
                        auto phi = Beliefs::lookup32(q);
                        put(a.row_q + 16 * k, q);
                        put(a.row_phi + 16 * k, phi);
                        sg256 = _mm256_xor_si256(sg256, _mm512_castsi512_si256(q));
                        s256 = _mm256_min_epi16(_mm256_add_epi16(s256, _mm512_castsi512_si256(phi)),
                                                _mm256_set1_epi16(8192));
                    }
                    auto sum = _mm512_broadcast_i64x4(s256);
                    auto sign = _mm512_broadcast_i64x4(sg256);
                    k = 0;
                    for (; k + 2 <= deg; k += 2) {
                        int j = first + k;
                        // Each data block appears once per layer. The
                        // staircase arcs have distinct parity blocks.
                        auto q01 = _mm512_loadu_si512(a.row_q + 16 * k);
                        auto phi01 = _mm512_loadu_si512(a.row_phi + 16 * k);
                        auto m01 = _mm512_cvtepi8_epi16(
                            _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a.msg + 16 * j)));
                        auto h01 = Beliefs::update32(_mm512_sub_epi16(sum, phi01),
                                                     _mm512_xor_si512(sign, q01), m01, damp);
                        auto xh01 = _mm512_add_epi16(q01, h01);
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a.x + 16 * a.index[j]),
                                            _mm512_castsi512_si256(xh01));
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a.x + 16 * a.index[j + 1]),
                                            _mm512_extracti64x4_epi64(xh01, 1));
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a.msg + 16 * j),
                                            _mm512_cvtepi16_epi8(h01));
                    }
                    for (; k < deg; ++k) {
                        int j = first + k;
                        auto m = a.msg + 16 * j;
                        auto q = read(a.row_q + 16 * k);
                        auto phi = read(a.row_phi + 16 * k);
                        auto h = Beliefs::update32(_mm512_sub_epi16(sum, phi), _mm512_xor_si512(sign, q),
                                                   extend(m), damp);
                        put(a.x + 16 * a.index[j], _mm512_add_epi16(q, h));
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(m),
                                         _mm256_cvtepi16_epi8(_mm512_castsi512_si256(h)));
                    }
                    continue;
                }
            }
            auto sum = _mm512_set1_epi16(a.sum[r]), sign = _mm512_set1_epi16(a.sign[r]);
            if (deg <= a.row_capacity) {
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 4
#endif
                for (int k = 0; k < deg; ++k) {
                    int j = first + k;
                    auto q = _mm512_sub_epi16(read(a.x + w * a.index[j]), extend(a.msg + w * j));
                    auto phi = Beliefs::lookup32(q);
                    put(a.row_q + w * k, q);
                    put(a.row_phi + w * k, phi);
                    sign = _mm512_xor_si512(sign, q);
                    sum = _mm512_adds_epi16(sum, phi);
                }
                sum = _mm512_min_epi16(sum, _mm512_set1_epi16(8192));
                for (int k = 0; k < deg; ++k) {
                    int j = first + k;
                    auto m = a.msg + w * j;
                    auto q = read(a.row_q + w * k);
                    auto phi = read(a.row_phi + w * k);
                    auto h = Beliefs::update32(_mm512_sub_epi16(sum, phi), _mm512_xor_si512(sign, q),
                                               extend(m), damp);
                    put(a.x + w * a.index[j], _mm512_add_epi16(q, h));
                    if constexpr (width == 32)
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(m), _mm512_cvtepi16_epi8(h));
                    else
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(m),
                                         _mm256_cvtepi16_epi8(_mm512_castsi512_si256(h)));
                }
            } else {
                for (int j = first; j < last; ++j) {
                    auto v = a.x + w * a.index[j];
                    auto q = _mm512_sub_epi16(read(v), extend(a.msg + w * j));
                    put(v, q);
                    sign = _mm512_xor_si512(sign, q);
                    sum = _mm512_min_epi16(_mm512_add_epi16(sum, Beliefs::lookup32(q)),
                                           _mm512_set1_epi16(8192));
                }
                for (int j = first; j < last; ++j) {
                    auto v = a.x + w * a.index[j];
                    auto m = a.msg + w * j;
                    auto q = read(v);
                    auto h = Beliefs::update32(_mm512_sub_epi16(sum, Beliefs::lookup32(q)),
                                               _mm512_xor_si512(sign, q), extend(m), damp);
                    put(v, _mm512_add_epi16(q, h));
                    if constexpr (width == 32)
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(m), _mm512_cvtepi16_epi8(h));
                    else
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(m),
                                         _mm256_cvtepi16_epi8(_mm512_castsi512_si256(h)));
                }
            }
#elif BOBCAT_FEC_TU_ISA == 2
            if (deg <= a.row_capacity) {
                for (int lane = 0; lane < w; lane += 16) {
                    __m256i sum = _mm256_set1_epi16(a.sum[r]);
                    __m256i sign = _mm256_set1_epi16(a.sign[r]);
                    for (int k = 0; k < deg; ++k) {
                        int j = first + k;
                        __m256i x0 = _mm256_loadu_si256(
                            reinterpret_cast<const __m256i *>(a.x + w * a.index[j] + lane));
                        __m256i m0 = _mm256_cvtepi8_epi16(
                            _mm_loadu_si128(reinterpret_cast<const __m128i *>(a.msg + w * j + lane)));
                        __m256i q = _mm256_sub_epi16(x0, m0);
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a.row_q + 16 * k), q);
                        sign = _mm256_xor_si256(sign, q);
                        __m256i p = Beliefs::lookup16_avx2(q, &table);
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a.row_phi + 16 * k), p);
                        sum = _mm256_min_epi16(_mm256_add_epi16(sum, p), Beliefs::ld256_tbl(table.c8192));
                    }
                    for (int k = 0; k < deg; ++k) {
                        int j = first + k;
                        Llr *m = a.msg + w * j + lane;
                        __m256i q = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a.row_q + 16 * k));
                        __m256i p = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(a.row_phi + 16 * k));
                        __m256i m0 =
                            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m)));
                        __m256i h = Beliefs::update16_avx2<damp>(_mm256_sub_epi16(sum, p),
                                                                 _mm256_xor_si256(sign, q), m0, &table);
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(a.x + w * a.index[j] + lane),
                                            _mm256_add_epi16(q, h));
                        __m256i pk = _mm256_permute4x64_epi64(_mm256_packs_epi16(h, h), 0xD8);
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(m), _mm256_castsi256_si128(pk));
                    }
                }
            } else {
                for (int lane = 0; lane < w; lane += 16) {
                    __m256i sum = _mm256_set1_epi16(a.sum[r]);
                    __m256i sign = _mm256_set1_epi16(a.sign[r]);
                    for (int j = first; j < last; ++j) {
                        Soft *v = a.x + w * a.index[j] + lane;
                        __m256i m0 = _mm256_cvtepi8_epi16(
                            _mm_loadu_si128(reinterpret_cast<const __m128i *>(a.msg + w * j + lane)));
                        __m256i q =
                            _mm256_sub_epi16(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(v)), m0);
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(v), q);
                        sign = _mm256_xor_si256(sign, q);
                        __m256i p = Beliefs::lookup16_avx2(q, &table);
                        sum = _mm256_min_epi16(_mm256_add_epi16(sum, p), Beliefs::ld256_tbl(table.c8192));
                    }
                    for (int j = first; j < last; ++j) {
                        Soft *v = a.x + w * a.index[j] + lane;
                        Llr *m = a.msg + w * j + lane;
                        __m256i q = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(v));
                        __m256i p = Beliefs::lookup16_avx2(q, &table);
                        __m256i m0 =
                            _mm256_cvtepi8_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m)));
                        __m256i h = Beliefs::update16_avx2<damp>(_mm256_sub_epi16(sum, p),
                                                                 _mm256_xor_si256(sign, q), m0, &table);
                        _mm256_storeu_si256(reinterpret_cast<__m256i *>(v), _mm256_add_epi16(q, h));
                        __m256i pk = _mm256_permute4x64_epi64(_mm256_packs_epi16(h, h), 0xD8);
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(m), _mm256_castsi256_si128(pk));
                    }
                }
            }
#elif BOBCAT_FEC_TU_ISA == 1
            if (deg <= a.row_capacity) {
                for (int lane = 0; lane < w; lane += 8) {
                    __m128i sum = _mm_set1_epi16(a.sum[r]);
                    __m128i sign = _mm_set1_epi16(a.sign[r]);
                    for (int k = 0; k < deg; ++k) {
                        int j = first + k;
                        __m128i raw =
                            _mm_loadl_epi64(reinterpret_cast<const __m128i *>(a.msg + w * j + lane));
                        __m128i m0 = _mm_srai_epi16(_mm_unpacklo_epi8(raw, raw), 8);
                        __m128i q = _mm_sub_epi16(
                            _mm_loadu_si128(reinterpret_cast<const __m128i *>(a.x + w * a.index[j] + lane)),
                            m0);
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(a.row_q + 8 * k), q);
                        sign = _mm_xor_si128(sign, q);
                        __m128i p = Beliefs::lookup8_ssse3(q, &table);
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(a.row_phi + 8 * k), p);
                        sum = _mm_min_epi16(_mm_add_epi16(sum, p), Beliefs::ld128_tbl(table.c8192));
                    }
                    for (int k = 0; k < deg; ++k) {
                        int j = first + k;
                        Llr *m = a.msg + w * j + lane;
                        __m128i q = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a.row_q + 8 * k));
                        __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i *>(a.row_phi + 8 * k));
                        __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m));
                        __m128i m0 = _mm_srai_epi16(_mm_unpacklo_epi8(raw, raw), 8);
                        __m128i h = Beliefs::update8_ssse3<damp>(_mm_sub_epi16(sum, p),
                                                                 _mm_xor_si128(sign, q), m0, &table);
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(a.x + w * a.index[j] + lane),
                                         _mm_add_epi16(q, h));
                        _mm_storel_epi64(reinterpret_cast<__m128i *>(m), _mm_packs_epi16(h, h));
                    }
                }
            } else {
                for (int lane = 0; lane < w; lane += 8) {
                    __m128i sum = _mm_set1_epi16(a.sum[r]);
                    __m128i sign = _mm_set1_epi16(a.sign[r]);
                    for (int j = first; j < last; ++j) {
                        Soft *v = a.x + w * a.index[j] + lane;
                        __m128i raw =
                            _mm_loadl_epi64(reinterpret_cast<const __m128i *>(a.msg + w * j + lane));
                        __m128i m0 = _mm_srai_epi16(_mm_unpacklo_epi8(raw, raw), 8);
                        __m128i q = _mm_sub_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(v)), m0);
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(v), q);
                        sign = _mm_xor_si128(sign, q);
                        __m128i p = Beliefs::lookup8_ssse3(q, &table);
                        sum = _mm_min_epi16(_mm_add_epi16(sum, p), Beliefs::ld128_tbl(table.c8192));
                    }
                    for (int j = first; j < last; ++j) {
                        Soft *v = a.x + w * a.index[j] + lane;
                        Llr *m = a.msg + w * j + lane;
                        __m128i q = _mm_loadu_si128(reinterpret_cast<const __m128i *>(v));
                        __m128i p = Beliefs::lookup8_ssse3(q, &table);
                        __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i *>(m));
                        __m128i m0 = _mm_srai_epi16(_mm_unpacklo_epi8(raw, raw), 8);
                        __m128i h = Beliefs::update8_ssse3<damp>(_mm_sub_epi16(sum, p),
                                                                 _mm_xor_si128(sign, q), m0, &table);
                        _mm_storeu_si128(reinterpret_cast<__m128i *>(v), _mm_add_epi16(q, h));
                        _mm_storel_epi64(reinterpret_cast<__m128i *>(m), _mm_packs_epi16(h, h));
                    }
                }
            }
#elif BOBCAT_FEC_TU_ISA == 4
            if (deg <= a.row_capacity) {
                // Two sets of eight words share each 16-byte table lookup.
                for (int lane = 0; lane < w; lane += 16) {
                    auto s0 = vdupq_n_s16(a.sign[r]), s1 = s0;
                    auto u0 = vdupq_n_s16(a.sum[r]), u1 = u0;
                    for (int k = 0; k < deg; ++k) {
                        int j = first + k;
                        auto v = a.x + w * a.index[j] + lane;
                        auto m = vld1q_s8(a.msg + w * j + lane);
                        auto q0 = vsubw_s8(vld1q_s16(v), vget_low_s8(m));
                        auto q1 = vsubw_high_s8(vld1q_s16(v + 8), m);
                        auto idx = vqmovun_high_s16(vqmovun_s16(vabsq_s16(q0)), vabsq_s16(q1));
                        auto l = vqtbl4q_u8(lo, idx), h = vqtbl1q_u8(high, idx);
                        auto p0 = vreinterpretq_s16_u8(vzip1q_u8(l, h));
                        auto p1 = vreinterpretq_s16_u8(vzip2q_u8(l, h));
                        vst1q_s16(a.row_q + 16 * k, q0);
                        vst1q_s16(a.row_q + 16 * k + 8, q1);
                        vst1q_s16(a.row_phi + 16 * k, p0);
                        vst1q_s16(a.row_phi + 16 * k + 8, p1);
                        s0 = veorq_s16(s0, q0);
                        s1 = veorq_s16(s1, q1);
                        u0 = vqaddq_s16(u0, p0);
                        u1 = vqaddq_s16(u1, p1);
                    }
                    u0 = vminq_s16(u0, vdupq_n_s16(8192));
                    u1 = vminq_s16(u1, vdupq_n_s16(8192));
                    // Keep the four inverse registers out of the first pass.
                    auto lut = table.inv;
#if defined(__GNUC__) && !defined(__clang__)
                    __asm__("" : "+r"(lut));
#endif
                    auto inv = vld1q_u8_x4(lut);
                    for (int k = 0; k < deg; ++k) {
                        int j = first + k;
                        auto m = a.msg + w * j + lane;
                        auto q0 = vld1q_s16(a.row_q + 16 * k);
                        auto q1 = vld1q_s16(a.row_q + 16 * k + 8);
                        auto p = a.row_phi + 16 * k;
                        auto i0 = Beliefs::index8(vsubq_s16(u0, vld1q_s16(p)));
                        auto i1 = Beliefs::index8(vsubq_s16(u1, vld1q_s16(p + 8)));
                        auto mag = vqtbl4q_u8(inv, vqmovun_high_s16(vqmovun_s16(i0), i1));
                        auto old = vld1q_s8(m);
                        auto h0 = Beliefs::finish8<damp>(vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(mag))),
                                                         veorq_s16(s0, q0), vmovl_s8(vget_low_s8(old)));
                        auto h1 = Beliefs::finish8<damp>(vreinterpretq_s16_u16(vmovl_high_u8(mag)),
                                                         veorq_s16(s1, q1), vmovl_high_s8(old));
                        auto v = a.x + w * a.index[j] + lane;
                        vst1q_s16(v, vaddq_s16(q0, h0));
                        vst1q_s16(v + 8, vaddq_s16(q1, h1));
                        vst1q_s8(m, vmovn_high_s16(vmovn_s16(h0), h1));
                    }
                }
            } else {
                for (int lane = 0; lane < w; lane += 8) {
                    auto sum = vdupq_n_s16(a.sum[r]), sign = vdupq_n_s16(a.sign[r]);
                    for (int j = first; j < last; ++j) {
                        auto v = a.x + w * a.index[j] + lane;
                        auto m = vmovl_s8(vld1_s8(a.msg + w * j + lane));
                        auto q = vsubq_s16(vld1q_s16(v), m);
                        vst1q_s16(v, q);
                        sign = veorq_s16(sign, q);
                        sum = vminq_s16(vaddq_s16(sum, Beliefs::lookup8(q, lo, high)), vdupq_n_s16(8192));
                    }
                    for (int j = first; j < last; ++j) {
                        auto v = a.x + w * a.index[j] + lane;
                        auto m = a.msg + w * j + lane;
                        auto q = vld1q_s16(v);
                        auto h = Beliefs::update8<damp>(vsubq_s16(sum, Beliefs::lookup8(q, lo, high)),
                                                        veorq_s16(sign, q), vmovl_s8(vld1_s8(m)), vld1q_u8_x4(table.inv));
                        vst1q_s16(v, vaddq_s16(q, h));
                        vst1_s8(m, vmovn_s16(h));
                    }
                }
            }
#elif BOBCAT_FEC_TU_ISA == 5
            const v128_t c63 = wasm_i16x8_splat(63), c8192 = wasm_i16x8_splat(8192);
            if (deg <= a.row_capacity) {
                for (int lane = 0; lane < w; lane += 16) {
                    v128_t sum0 = wasm_i16x8_splat(a.sum[r]), sum1 = sum0;
                    v128_t sgn0 = wasm_i16x8_splat(a.sign[r]), sgn1 = sgn0;
                    for (int k = 0; k < deg; ++k) {
                        int j = first + k;
                        const Soft *xp = a.x + w * a.index[j] + lane;
                        const v128_t m_raw = wasm_v128_load(a.msg + w * j + lane);
                        const v128_t q0 =
                            wasm_i16x8_sub(wasm_v128_load(xp), wasm_i16x8_extend_low_i8x16(m_raw));
                        const v128_t q1 =
                            wasm_i16x8_sub(wasm_v128_load(xp + 8), wasm_i16x8_extend_high_i8x16(m_raw));
                        const v128_t mag0 = wasm_i16x8_min(wasm_i16x8_abs(q0), c63);
                        const v128_t mag1 = wasm_i16x8_min(wasm_i16x8_abs(q1), c63);
                        const v128_t u = wasm_u8x16_narrow_i16x8(mag0, mag1);
                        const v128_t lo_b = Beliefs::tbl64_wasm(u, lo0, lo1, lo2, lo3);
                        const v128_t hi_b = wasm_i8x16_swizzle(hi0, u);
                        const v128_t p0 = wasm_v128_or(wasm_u16x8_extend_low_u8x16(lo_b),
                                                       wasm_i16x8_shl(wasm_u16x8_extend_low_u8x16(hi_b), 8));
                        const v128_t p1 = wasm_v128_or(wasm_u16x8_extend_high_u8x16(lo_b),
                                                       wasm_i16x8_shl(wasm_u16x8_extend_high_u8x16(hi_b), 8));
                        wasm_v128_store(a.row_q + 16 * k, q0);
                        wasm_v128_store(a.row_q + 16 * k + 8, q1);
                        wasm_v128_store(a.row_phi + 16 * k, p0);
                        wasm_v128_store(a.row_phi + 16 * k + 8, p1);
                        sgn0 = wasm_v128_xor(sgn0, q0);
                        sgn1 = wasm_v128_xor(sgn1, q1);
                        sum0 = wasm_i16x8_min(wasm_i16x8_add(sum0, p0), c8192);
                        sum1 = wasm_i16x8_min(wasm_i16x8_add(sum1, p1), c8192);
                    }
                    for (int k = 0; k < deg; ++k) {
                        int j = first + k;
                        const v128_t q0 = wasm_v128_load(a.row_q + 16 * k);
                        const v128_t q1 = wasm_v128_load(a.row_q + 16 * k + 8);
                        const v128_t p0 = wasm_v128_load(a.row_phi + 16 * k);
                        const v128_t p1 = wasm_v128_load(a.row_phi + 16 * k + 8);
                        const v128_t m_raw = wasm_v128_load(a.msg + w * j + lane);
                        const v128_t i0 = Beliefs::piece8_wasm(wasm_i16x8_sub(sum0, p0));
                        const v128_t i1 = Beliefs::piece8_wasm(wasm_i16x8_sub(sum1, p1));
                        const v128_t ib =
                            Beliefs::tbl64_wasm(wasm_u8x16_narrow_i16x8(i0, i1), inv0, inv1, inv2, inv3);
                        const v128_t h0 = Beliefs::finish8_wasm<damp>(wasm_u16x8_extend_low_u8x16(ib),
                                                                      wasm_v128_xor(sgn0, q0),
                                                                      wasm_i16x8_extend_low_i8x16(m_raw));
                        const v128_t h1 = Beliefs::finish8_wasm<damp>(wasm_u16x8_extend_high_u8x16(ib),
                                                                      wasm_v128_xor(sgn1, q1),
                                                                      wasm_i16x8_extend_high_i8x16(m_raw));
                        Soft *xp = a.x + w * a.index[j] + lane;
                        wasm_v128_store(xp, wasm_i16x8_add(q0, h0));
                        wasm_v128_store(xp + 8, wasm_i16x8_add(q1, h1));
                        wasm_v128_store(a.msg + w * j + lane, wasm_i8x16_narrow_i16x8(h0, h1));
                    }
                }
            } else {
                for (int lane = 0; lane < w; lane += 16) {
                    v128_t sum0 = wasm_i16x8_splat(a.sum[r]), sum1 = sum0;
                    v128_t sgn0 = wasm_i16x8_splat(a.sign[r]), sgn1 = sgn0;
                    for (int j = first; j < last; ++j) {
                        Soft *xp = a.x + w * a.index[j] + lane;
                        const v128_t m_raw = wasm_v128_load(a.msg + w * j + lane);
                        const v128_t q0 =
                            wasm_i16x8_sub(wasm_v128_load(xp), wasm_i16x8_extend_low_i8x16(m_raw));
                        const v128_t q1 =
                            wasm_i16x8_sub(wasm_v128_load(xp + 8), wasm_i16x8_extend_high_i8x16(m_raw));
                        wasm_v128_store(xp, q0);
                        wasm_v128_store(xp + 8, q1);
                        const v128_t mag0 = wasm_i16x8_min(wasm_i16x8_abs(q0), c63);
                        const v128_t mag1 = wasm_i16x8_min(wasm_i16x8_abs(q1), c63);
                        const v128_t u = wasm_u8x16_narrow_i16x8(mag0, mag1);
                        const v128_t lo_b = Beliefs::tbl64_wasm(u, lo0, lo1, lo2, lo3);
                        const v128_t hi_b = wasm_i8x16_swizzle(hi0, u);
                        const v128_t p0 = wasm_v128_or(wasm_u16x8_extend_low_u8x16(lo_b),
                                                       wasm_i16x8_shl(wasm_u16x8_extend_low_u8x16(hi_b), 8));
                        const v128_t p1 = wasm_v128_or(wasm_u16x8_extend_high_u8x16(lo_b),
                                                       wasm_i16x8_shl(wasm_u16x8_extend_high_u8x16(hi_b), 8));
                        sgn0 = wasm_v128_xor(sgn0, q0);
                        sgn1 = wasm_v128_xor(sgn1, q1);
                        sum0 = wasm_i16x8_min(wasm_i16x8_add(sum0, p0), c8192);
                        sum1 = wasm_i16x8_min(wasm_i16x8_add(sum1, p1), c8192);
                    }
                    for (int j = first; j < last; ++j) {
                        Soft *xp = a.x + w * a.index[j] + lane;
                        Llr *mp = a.msg + w * j + lane;
                        const v128_t q0 = wasm_v128_load(xp), q1 = wasm_v128_load(xp + 8);
                        const v128_t mag0 = wasm_i16x8_min(wasm_i16x8_abs(q0), c63);
                        const v128_t mag1 = wasm_i16x8_min(wasm_i16x8_abs(q1), c63);
                        const v128_t u = wasm_u8x16_narrow_i16x8(mag0, mag1);
                        const v128_t lo_b = Beliefs::tbl64_wasm(u, lo0, lo1, lo2, lo3);
                        const v128_t hi_b = wasm_i8x16_swizzle(hi0, u);
                        const v128_t p0 = wasm_v128_or(wasm_u16x8_extend_low_u8x16(lo_b),
                                                       wasm_i16x8_shl(wasm_u16x8_extend_low_u8x16(hi_b), 8));
                        const v128_t p1 = wasm_v128_or(wasm_u16x8_extend_high_u8x16(lo_b),
                                                       wasm_i16x8_shl(wasm_u16x8_extend_high_u8x16(hi_b), 8));
                        const v128_t m_raw = wasm_v128_load(mp);
                        const v128_t i0 = Beliefs::piece8_wasm(wasm_i16x8_sub(sum0, p0));
                        const v128_t i1 = Beliefs::piece8_wasm(wasm_i16x8_sub(sum1, p1));
                        const v128_t ib =
                            Beliefs::tbl64_wasm(wasm_u8x16_narrow_i16x8(i0, i1), inv0, inv1, inv2, inv3);
                        const v128_t h0 = Beliefs::finish8_wasm<damp>(wasm_u16x8_extend_low_u8x16(ib),
                                                                      wasm_v128_xor(sgn0, q0),
                                                                      wasm_i16x8_extend_low_i8x16(m_raw));
                        const v128_t h1 = Beliefs::finish8_wasm<damp>(wasm_u16x8_extend_high_u8x16(ib),
                                                                      wasm_v128_xor(sgn1, q1),
                                                                      wasm_i16x8_extend_high_i8x16(m_raw));
                        wasm_v128_store(xp, wasm_i16x8_add(q0, h0));
                        wasm_v128_store(xp + 8, wasm_i16x8_add(q1, h1));
                        wasm_v128_store(mp, wasm_i8x16_narrow_i16x8(h0, h1));
                    }
                }
            }
#else
            Soft sum[32], sign[32];
            for (int i = 0; i < w; ++i) {
                sum[i] = a.sum[r];
                sign[i] = a.sign[r];
            }
            if (deg <= a.row_capacity) {
                for (int k = 0; k < deg; ++k) {
                    int j = first + k;
                    auto v = a.x + w * a.index[j];
                    auto m = a.msg + w * j;
                    auto rq = a.row_q + w * k, rphi = a.row_phi + w * k;
                    for (int i = 0; i < w; ++i) {
                        Soft q = Soft(v[i] - m[i]);
                        Soft phi = Soft(Beliefs::lookup(q));
                        rq[i] = q;
                        rphi[i] = phi;
                        sign[i] ^= q;
                        sum[i] = Soft(std::min(8192, sum[i] + phi));
                    }
                }
                for (int k = 0; k < deg; ++k) {
                    int j = first + k;
                    auto v = a.x + w * a.index[j];
                    auto m = a.msg + w * j;
                    auto rq = a.row_q + w * k, rphi = a.row_phi + w * k;
                    for (int i = 0; i < w; ++i) {
                        Soft q = rq[i];
                        int h = Beliefs::invert(sum[i] - rphi[i]);
                        if ((sign[i] ^ q) < 0)
                            h = -h;
                        h += (m[i] - h) * damp / 16;
                        v[i] = Soft(q + h);
                        m[i] = Llr(h);
                    }
                }
            } else {
                for (int j = first; j < last; ++j) {
                    auto v = a.x + w * a.index[j];
                    auto m = a.msg + w * j;
                    for (int i = 0; i < w; ++i) {
                        v[i] -= m[i];
                        sign[i] ^= v[i];
                        sum[i] = Soft(std::min(8192, sum[i] + Beliefs::lookup(v[i])));
                    }
                }
                for (int j = first; j < last; ++j) {
                    auto v = a.x + w * a.index[j];
                    auto m = a.msg + w * j;
                    for (int i = 0; i < w; ++i) {
                        int h = Beliefs::invert(sum[i] - Beliefs::lookup(v[i]));
                        if ((sign[i] ^ v[i]) < 0)
                            h = -h;
                        h += (m[i] - h) * damp / 16;
                        v[i] += Soft(h);
                        m[i] = Llr(h);
                    }
                }
            }
#endif
        }
    }

    template <int damp> static void iterate(Batch &a, int n) {
        for (int i = 0; i < n; ++i) {
#ifdef WIDE
            if (a.lanes == 32)
                sweep<damp, 32>(a);
            else
                sweep<damp, 16>(a);
#else
            sweep<damp, 0>(a);
#endif
        }
    }

    // The Bethe free energy is used only to schedule further evaluations.
    // A channel cost and a check log partition use the same Q7 units.
    // Keep the low 16 bits, then center the signed result at the frame
    // allowance. Wraparound can change the order, never the final metric.
    static constexpr Soft logpart[64] = {89, 81, 74, 67, 61, 55, 50, 45, 40, 36, 32, 29, 26, 23, 21, 18,
                                         16, 14, 13, 11, 10, 9,  8,  7,  6,  6,  5,  4,  4,  3,  3,  3,
                                         2,  2,  2,  2,  1,  1,  1,  1,  1,  1,  1,  1,  1,  0,  0,  0,
                                         0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0};
#ifdef WIDE
    static __m512i part(__m512i v) {
        return _mm512_permutex2var_epi16(_mm512_loadu_si512(logpart),
                                         _mm512_min_epi16(v, _mm512_set1_epi16(63)),
                                         _mm512_loadu_si512(logpart + 32));
    }
    static __m512i normal(__m512i v) {
        auto mag = _mm512_abs_epi16(v);
        return _mm512_add_epi16(_mm512_slli_epi16(mag, 3), part(mag));
    }
#endif
    static int normal(int q) { return 8 * std::abs(q) + logpart[std::min(std::abs(q), 63)]; }
    // Estimate the unconditioned free energy from one complete sweep's
    // outgoing messages. Use the same Q7 units as the search heuristic,
    // then convert to channel cost. No posterior or message is changed.
    static __attribute__((noinline)) int energy(Beliefs &b, const Receiver &f) {
        const Matrix &g = b.g;
        int64_t total = 0;
        for (int i = 0; i < f.n; ++i)
            total += 8 * std::abs(f.input(i)) + (g.degree(i) - 1) * normal(b.x[i]);
        int edge = 0;
        for (int r = 0; r < g.L; ++r) {
            int w = g.width(r);
            memset(b.sum, 0, w * sizeof(Soft));
            memset(b.sign, 0, w * sizeof(Soft));
            for (int e = b.first[r]; e < b.first[r + 1]; ++e) {
                int lane = b.arc[e].turn, len = b.length(e, r);
                for (int j = 0; j < len; ++j) {
                    int q = b.x[b.arc[e].base + j] - b.msg[edge++];
                    b.sign[lane] ^= Soft(q);
                    total -= normal(q);
                    b.sum[lane] = Soft(std::min(8192, b.sum[lane] + Beliefs::lookup(q)));
                    if (++lane == w)
                        lane = 0;
                }
            }
            for (int j = 0; j < w; ++j) {
                int h = Beliefs::invert(b.sum[j]);
                total += logpart[std::min(h, 63)] + (b.sign[j] < 0 ? 16 * h : 0);
            }
        }
        return int(total / 16);
    }
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 5
    static __attribute__((noinline)) void evaluate_lanes(const Batch &a, int lane, int bonus, int target,
                                                         Id *cost, Id *pick, Soft *failed) {
        int w = a.lanes;
        using K = Beliefs::Lanes;
        using V = K::V;
        using U = Id __attribute__((vector_size(sizeof(V))));
        static constexpr K::Bytes parts(logpart);
        auto normal_v = [](V q) {
            auto mag = K::mag(q);
            return (U)mag * Id(8) + (U)K::read(mag, parts);
        };
        U total{};
        V best = K::val(-30000), sel{};
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2
        unsigned misses = 0;
#else
        V misses{};
#endif
        for (int i = 0; i < a.active; ++i) {
            auto q = K::load(a.x + w * i + lane);
            total += normal_v(q) * Id(a.degree[i] - 1) + Id(8 * std::abs(int(a.channel[i])));
            auto score = K::val(a.degree[i] > 4 ? bonus : 0) - K::mag(K::mag(q) - K::val(target));
            sel = score > best ? K::val(i) : sel;
            best = K::hi(best, score);
        }
        memcpy(pick + lane, &sel, sizeof sel);
        for (int r = 0; r < a.g.p; ++r) {
            auto s = K::val(a.sign[r]), sum = K::val(a.sum[r]), parity = K::val(-(a.sign[r] & 1));
            for (int j = a.begin[r]; j < a.begin[r + 1]; ++j) {
                auto v = K::load(a.x + w * a.index[j] + lane);
                auto q = v - K::extend(a.msg + w * j + lane);
                parity ^= v;
                s ^= q;
                total -= normal_v(q);
                sum = K::lo(sum + K::lookup(q), K::val(8192));
            }
#if BOBCAT_FEC_TU_ISA == 1
            misses |= unsigned(_mm_movemask_epi8((__m128i)parity));
#elif BOBCAT_FEC_TU_ISA == 2
            misses |= unsigned(_mm256_movemask_epi8((__m256i)parity));
#else
            misses |= parity;
#endif
            auto h = K::invert(sum);
            total += (U)(K::read(h, parts) + ((s >> 15) & (h << 4)));
        }
        memcpy(cost + lane, &total, sizeof total);
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2
        // Only the sign is tested. Keep the running mask in a GPR.
        for (int i = 0; i < K::L; ++i)
            failed[lane + i] = Soft(-int((misses >> (2 * i + 1)) & 1));
#else
        K::put(failed + lane, misses);
#endif
    }
#endif
    static __attribute__((noinline)) void evaluate(const Batch &a, Id *cost, Id *pick, Soft *failed) {
        int w = a.lanes;
        int bonus = a.pass == 4 ? 19 : a.pass == 3 ? 13 : 27;
        int target = a.pass == 3 ? 2 : 0;
#ifdef WIDE
        auto total = _mm512_setzero_si512(), misses = total, sel = total;
        auto best = _mm512_set1_epi16(-30000);
        for (int i = 0; i < a.active; ++i) {
            auto q = a.load(a.x + w * i);
            auto u = _mm512_mullo_epi16(normal(q), _mm512_set1_epi16(a.degree[i] - 1));
            auto base = _mm512_set1_epi16(8 * std::abs(int(a.channel[i])));
            total = _mm512_add_epi16(total, _mm512_add_epi16(base, u));
            auto bias = _mm512_set1_epi16(a.degree[i] > 4 ? bonus : 0);
            auto offset = _mm512_sub_epi16(_mm512_abs_epi16(q), _mm512_set1_epi16(target));
            auto score = _mm512_sub_epi16(bias, _mm512_abs_epi16(offset));
            sel = _mm512_mask_mov_epi16(sel, _mm512_cmpgt_epi16_mask(score, best), _mm512_set1_epi16(i));
            best = _mm512_max_epi16(score, best);
        }
        for (int r = 0; r < a.g.p; ++r) {
            auto s = _mm512_set1_epi16(a.sign[r]), sum = _mm512_set1_epi16(a.sum[r]);
            auto parity = _mm512_set1_epi16(-(a.sign[r] & 1));
            for (int j = a.begin[r]; j < a.begin[r + 1]; ++j) {
                auto v = a.load(a.x + w * a.index[j]);
                auto q = _mm512_sub_epi16(v, a.extend(a.msg + w * j));
                parity = _mm512_xor_si512(parity, v);
                s = _mm512_xor_si512(s, q);
                total = _mm512_sub_epi16(total, normal(q));
                sum = _mm512_adds_epi16(sum, Beliefs::lookup32(q));
            }
            misses = _mm512_or_si512(misses, parity);
            auto z = _mm512_setzero_si512();
            // All phi terms are nonnegative, so one final clip suffices.
            sum = _mm512_min_epi16(sum, _mm512_set1_epi16(8192));
            auto h = Beliefs::update32(sum, z, z, 0);
            total = _mm512_add_epi16(total, part(h));
            total = _mm512_mask_add_epi16(total, _mm512_movepi16_mask(s), total, _mm512_slli_epi16(h, 4));
        }
        _mm512_storeu_si512(cost, total);
        _mm512_storeu_si512(pick, sel);
        _mm512_storeu_si512(failed, misses);
#elif BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4 || BOBCAT_FEC_TU_ISA == 5
        for (int lane = 0; lane < w; lane += Beliefs::Lanes::L)
            evaluate_lanes(a, lane, bonus, target, cost, pick, failed);
#else
        for (int l = 0; l < w; ++l) {
            unsigned total = 0;
            int best = INT_MIN, sel = 0, miss = 0;
            for (int i = 0; i < a.active; ++i) {
                int v = a.x[w * i + l];
                total += 8 * std::abs(int(a.channel[i])) + (a.degree[i] - 1) * normal(v);
                int score = bonus * (a.degree[i] > 4) - std::abs(std::abs(v) - target);
                if (score > best) {
                    best = score;
                    sel = i;
                }
            }
            for (int r = 0; r < a.g.p; ++r) {
                int s = a.sign[r], sum = a.sum[r], parity = -(s & 1);
                for (int j = a.begin[r]; j < a.begin[r + 1]; ++j) {
                    int v = a.x[w * a.index[j] + l], q = v - a.msg[w * j + l];
                    parity ^= v;
                    s ^= q;
                    total -= normal(q);
                    sum = std::min(8192, sum + Beliefs::lookup(q));
                }
                miss |= parity;
                int h = Beliefs::invert(sum);
                total += logpart[std::min(h, 63)] + (s < 0 ? 16 * h : 0);
            }
            cost[l] = Id(total);
            pick[l] = Id(sel);
            failed[l] = Soft(miss);
        }
#endif
    }

    void update_worst() {
        if (retained == keep) {
            worst = 0;
            for (int t = 1; t < keep; ++t)
                if (rank[t].score >= rank[worst].score)
                    worst = t;
        }
    }
    void snapshot(int j, int score, int id) {
        if (!keep || (retained == keep && score >= rank[worst].score))
            return;
        Llr cand[512];
        if (active <= 512) {
            for (int t = 0; t < active; ++t)
                cand[t] = clip(x[lanes * t + j]);
            int cur = id;
            while (cur) {
                auto link = paths.links[(cur - 1) / 2];
                cand[link.vertex] = channel[link.vertex];
                cur = link.from;
            }
            for (int r = 0; r < retained; ++r) {
                if (!memcmp(pool + rank[r].slot * active, cand, active)) {
                    if (score < rank[r].score) {
                        rank[r].score = score;
                        if (r == worst)
                            update_worst();
                    }
                    return;
                }
            }
        }
        int i = retained < keep ? retained++ : worst;
        Llr *v = pool + i * active;
        rank[i] = {score, i};
        update_worst();
        if (active <= 512) {
            memcpy(v, cand, active);
            return;
        }
        for (int t = 0; t < active; ++t)
            v[t] = clip(x[lanes * t + j]);
        while (id) {
            auto link = paths.links[(id - 1) / 2];
            v[link.vertex] = channel[link.vertex];
            id = link.from;
        }
    }
    bool check(int j) {
        b.pack(f);
        for (int t = 0; t < active; ++t)
            if ((x[lanes * t + j] < 0) != get(f.word, pos[t]))
                flip(f.word, pos[t]);
        Word check[64];
        syndrome(g, f.word, check);
        for (int i = 0; i < words(f.p); ++i)
            if (check[i])
                return false;
        f.save(f.measure());
        return (!f.single || f.best <= std::min(margin - 16, estimate - 7)) && f.emit(1);
    }
    bool complete_best(const uint64_t *best_sign) {
        int prev_best = f.best;
        b.pack(f);
        for (int t = 0; t < active; ++t)
            if (((best_sign[t >> 6] >> (t & 63)) & 1u) != unsigned(get(f.word, pos[t])))
                flip(f.word, pos[t]);
        f.trim();
        memset(f.word + bytes(f.k), 0, bytes(f.n) - bytes(f.k));
        encode(f.n, f.k, f.word, f.word);
        f.save(f.measure());
        if (!f.single)
            return f.best < prev_best && f.emit(1);
        return f.best <= std::min(margin - 20, estimate - 10) && f.emit(1);
    }
    static __attribute__((noinline)) bool search(Batch &a) {
        a.roots();
        uint64_t best_sign[64]{};
        bool have_best = false;
        int best_e = INT_MAX;
        for (int t = 0; t < a.batches && a.paths.size; ++t) {
            int size = std::min(a.lanes, a.paths.size);
            Item next[32];
            for (int j = 0; j < size; ++j)
                next[j] = a.paths.pop();
            a.reset(next, size);
            iterate<1>(a, a.restart() ? 10 : a.pass == 4 ? 11 : a.pass == 3 ? 9 : 7);
            iterate<6>(a, a.pass == 1 || a.pass == 4 ? 2 : 3);
            Id cost[32], pick[32];
            Soft failed[32];
            evaluate(a, cost, pick, failed);
            for (int j = 0; j < size; ++j) {
                if (failed[j] >= 0) {
                    if (a.check(j))
                        return true;
                    continue;
                }
                Item cur = next[j];
                int e = int(Id(cost[j] + cur.depth * 16384 - 16 * a.margin + 32768)) - 32768;
                if (!a.keep && e < best_e && a.active <= 4096) {
                    best_e = e;
                    have_best = true;
                    memset(best_sign, 0, ((a.active + 63) / 64) * sizeof(uint64_t));
                    for (int k = 0; k < a.active; ++k)
                        if (a.x[a.lanes * k + j] < 0)
                            best_sign[k >> 6] |= uint64_t(1) << (k & 63);
                }
                a.snapshot(j, e + (a.pass == 4 ? 110 : 60) * cur.depth, cur.id);
                int q = a.x[pick[j] * a.lanes + j];
                if (cur.depth < 24 && std::abs(q) < 800) {
                    // Scores stay within +/- 100000. Clamp assignments
                    // are outside the eligible magnitude range.
                    int score = (30 * cur.score + 130 * e) / 100;
                    a.paths.branch(cur, pick[j], score, q);
                }
            }
        }
        if (!a.keep && have_best && a.complete_best(best_sign))
            return true;
        return false;
    }
    template <int D>
    static __attribute__((noinline)) bool reencode(Batch &a, Arena mem, int *acc,
                                                   const typename Reencode<D>::Vec *pre = nullptr) {
        auto &f = a.f;
        for (int i = 0; i < f.n; ++i)
            acc[i] = f.pinned(i) ? 16 * f.input(i) : 16 * int(a.prior[i]);
        typename Reencode<D>::Previous state;
        // Trial-specific mixing and tie breaks still apply to every
        // snapshot, even if two paths have identical hard decisions.
        bool reuse = a.small && f.n <= state.max_n && f.y.soft && !f.y.repeat && !f.gate.opts.known_mask;
        auto last = reuse ? &state : nullptr;
        auto cache = pre ? pre : (a.retained > 2 ? Reencode<D>::columns(mem, a.g, last) : nullptr);
        if (last)
            last->prepare(mem, a.g, cache != nullptr);
        int shown = INT_MAX;
        for (int t = 1; t <= a.retained; ++t) {
            int best = 0, left = a.retained + 1 - t;
            for (int i = 1; i < left; ++i)
                if (a.rank[i].score < a.rank[best].score)
                    best = i;
            auto v = a.pool + a.rank[best].slot * a.active;
            a.rank[best] = a.rank[left - 1];
            for (int i = 0; i < a.active; ++i)
                acc[a.pos[i]] = 13 * int(v[i]) + 3 * int(a.channel[i]);
            if (a.pass == 1) {
                int width = !a.small ? 440 : a.wide ? 742 : 634;
                int span = !a.small ? 540 : a.wide ? 841 : 714;
                int limit = !a.small ? 7000 : a.wide ? 12600 : 11900;
                if (a.tight && a.small) {
                    width = 540;
                    span = 640;
                    limit = 9000;
                }
                const int pairs = a.small && !a.tight ? 90 : 84;
                Reencode<D>::run(f, mem, &a.g, {acc}, 16, t, width, pairs, limit, span, cache, 1, last);
            } else if (a.pass == 2) {
                int width = !a.small ? 540 : 670;
                int span = !a.small ? 700 : 900;
                int limit = !a.small ? 14000 : 32000;
                Reencode<D>::run(f, mem, &a.g, {acc}, 16, t, width, !a.small ? 136 : 190, limit, span, cache,
                                 2, last);
            } else {
                Reencode<D>::run(f, mem, &a.g, {acc}, 16, t, 755, 140, 22300, 900, cache, 3, last);
            }
            if (!f.single && f.best < shown) {
                shown = f.best;
                if (f.emit(1))
                    return true;
            }
            if (f.single && (!f.best || f.best <= std::min(a.margin - 18, a.estimate - 8)))
                return true;
        }
        return false;
    }

    // Every pass starts at exactly the original BP state. After the
    // initial basis the clipped estimate suffices for cutoffs below
    // 100, and the accumulator is free for mapping and re-encoding.
    static __attribute__((noinline)) bool run(Beliefs &b, Receiver &f, Arena mem, int *acc, int margin) {
        int estimate = energy(b, f);
        const Reencode<2>::Vec *cache2 = nullptr;
        const Reencode<4>::Vec *cache4 = nullptr;
        if (f.p <= 256) {
            int w0 = f.n <= 6144 ? 490 : 380;
            int p0 = f.n <= 6144 ? 140 : 96;
            int l0 = f.n <= 6144 ? 16990 : 6500;
            int s0 = f.n <= 6144 ? 640 : 480;
            if (f.p <= 128) {
                if (f.n <= 6144 && mem.left >= int(sizeof(Reencode<2>::Vec)) * f.n + 260000)
                    cache2 = Reencode<2>::columns(mem, b.g);
                Reencode<2>::run(f, mem, &b.g, {acc}, 32, 0, w0, p0, l0, s0, cache2, 1);
            } else {
                if (f.n <= 6144 && mem.left >= int(sizeof(Reencode<4>::Vec)) * f.n + 260000)
                    cache4 = Reencode<4>::columns(mem, b.g);
                Reencode<4>::run(f, mem, &b.g, {acc}, 32, 0, w0, p0, l0, s0, cache4, 1);
            }
            if (f.single ? f.best <= std::min(margin - 20, estimate - 24) : f.emit(1))
                return true;
        }
        auto prior = mem.take<Llr>(f.n);
        if (!prior)
            return false;
        for (int i = 0; i < f.n; ++i)
            prior[i] = clip(acc[i] / 32);
        int passes = f.p > 256 ? 2 : f.n > 8192 ? 1 : f.n <= 6144 ? 3 : 2;
        if (passes == 3 && f.single && b.g.blocks >= 352)
            ++passes;
        if (BOBCAT_HIGH_PRUNE_DEEP && f.n > 1024)
            passes = 1;
        else if (f.n <= 1024 && !f.single)
            passes = std::min(passes, 2);
        const bool prefix = passes > 1 && f.gate.opts.effort == BOBCAT_EFFORT_BALANCED;
        if (prefix)
            passes = 1;
        for (int pass = 1; pass <= passes; ++pass) {
            if (f.single && !f.best)
                break;
            Arena spare = mem;
            Batch a(b, f, margin, estimate, pass, prior);
            if (!a.prepare(spare, acc)) {
                if (pass == 1)
                    return false;
                continue;
            }
            if (search(a))
                return true;
            if (f.p > 256) {
                assert(!a.keep);
                continue;
            }
            if (f.p <= 128 ? reencode<2>(a, spare, acc, cache2) : reencode<4>(a, spare, acc, cache4))
                return true;
            // The estimates schedule work, never certify a word.
            // Preserve calls for later bases. The multi-call schedule
            // uses only the unconditioned state to decide on more work.
            if (!f.single) {
                unsigned used = f.gate.diag.verify_calls;
                if (pass == 1 && f.gate.ceiling >= used + 32 && f.emit(7))
                    return true;
                if (f.n > 1024 && a.small && estimate >= margin + (a.wide ? 10 : -18))
                    break;
                // DEEP would rank the remaining entries against later
                // bases. Stop BALANCED at the last common offer instead
                // of draining those entries in a different order.
                if (prefix)
                    f.used = 0;
            } else {
                int cut = a.wide ? (margin + estimate) / 2 + (a.small ? 20 : 27)
                                 : (margin + 9 * estimate) / 10 + (a.small ? 24 : 28);
                if (pass > 1)
                    cut -= 8;
                if (f.best <= cut)
                    break;
            }
        }
        return true;
    }
};
