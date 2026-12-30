/*
 * Bobcat (BOBCAT_1.0) — Compact 24K L1 Sub-Block & High-K (`897 <= k <= 1,022`, `v <= 8`) Solvers
 * Included strictly inside `namespace { ... }` of each isolated ISA TU.
 */

namespace zt_impl::multirate {

// 23.25 KiB L1 sub-block trellis solver used when `n_bits > 1,024` (`S >= 2`) AND
// `BOBCAT_FLAG_LOW_RAM_32K` is set, leaving `>= 8,960 B` inside `32,768 B` for the
// full `<= 8,192 B` (`65,536`-bit) contiguous staged message + sub-block Chase alternates!
struct alignas(64) Small24K {
    static constexpr int Cap = 223, Depth = 3, Lanes = 16, Window = 16, Anchors = 2;
    struct alignas(64) Build {
        Suffix<U16, 9, Cap> suffix;
        alignas(64) U8 saved[Depth - 1][S];
        struct Span { int lo, hi; Level value; };
        Span stack[Depth];
        template <class Ops>
        Level advance_span(const Input &in, U8 (*alpha)[S], int d, int hi) noexcept {
            const auto p = stack[d];
            if (!d) start(alpha[p.lo & 1], in.states());
            else __builtin_memcpy(alpha[p.lo & 1], saved[d - 1], in.states());
            auto l = p.value;
            for (int t = p.lo; t < hi; ++t)
                l = forward<Ops>(in, in.metric(t), alpha[t & 1], alpha[(t + 1) & 1], l);
            return l;
        }
        template <class Ops>
        __attribute__((noinline)) void construct(const Input &in, const Limits &l, Graph<Cap> &g) noexcept {
            alignas(64) U8 alpha[2][S];
            suffix.begin<Ops>(in, l);
            stack[0] = {0, in.c.rows(), {}};
            for (int d = 0; d >= 0;) {
                auto &p = stack[d];
                if (p.lo + 1 < p.hi && d + 1 < Depth) {
                    int mid = p.lo + checkpoint_split(Depth - d, p.hi - p.lo);
                    auto f = advance_span<Ops>(in, alpha, d, mid);
                    __builtin_memcpy(saved[d], alpha[mid & 1], in.states());
                    stack[d + 1] = {mid, p.hi, f};
                    p.hi = mid;
                    ++d;
                } else {
                    const int t = p.hi - 1;
                    auto f = advance_span<Ops>(in, alpha, d, t);
                    suffix.row<Ops>(in, t, alpha[t & 1], f, g.e, nullptr);
                    if (--p.hi == p.lo) --d;
                }
            }
            g.finish(suffix);
        }
    };
    struct alignas(64) Trace {
        U8 beta[2][S];
        U8 saved[Anchors][S];
        U64 choice[Window][S / 64];
        U64 output[Lanes][(K + 63) / 64];
        Level cost[Anchors];
        U16 state[Lanes];
        template <class Ops>
        void recover(const Input &in, const U16 *toggle, int count) noexcept {
            const int n = in.c.k, end = in.c.length(), s = in.states();
            const int blocks = (n + Window - 1) / Window;
            const int span = ((blocks + Anchors - 1) / Anchors) * Window;
            const int groups = (n + span - 1) / span;
            __builtin_memset(beta[end & 1], 0, s);
            __builtin_memset(state, 0, sizeof state);
            __builtin_memset(output, 0, count * sizeof(output[0]));
            Ignore unused;
            Level level{};
            int t = end;
            for (int g = groups - 1; g >= 0; --g) {
                const int hi = mn(n, (g + 1) * span);
                while (t > hi) {
                    --t;
                    level = backward<Ops>(in, in.metric(t), beta[(t + 1) & 1], beta[t & 1], level, unused);
                }
                cost[g] = level;
                __builtin_memcpy(saved[g], beta[t & 1], s);
            }
            for (int lo = 0; lo < n; lo += Window) {
                const int b = lo / span, hi = mn(n, lo + Window), top = mn(n, (b + 1) * span);
                level = cost[b];
                __builtin_memcpy(beta[top & 1], saved[b], s);
                for (int j = top - 1; j >= hi; --j)
                    level = backward<Ops>(in, in.metric(j), beta[(j + 1) & 1], beta[j & 1], level, unused);
                for (int j = hi - 1; j >= lo; --j) {
                    Mark mark{choice[j - lo]};
                    level = backward<Ops>(in, in.metric(j), beta[(j + 1) & 1], beta[j & 1], level, mark);
                }
                for (int j = 0; j < count; ++j) {
                    int st = state[j];
                    for (int i = lo; i < hi; ++i) {
                        int d = int(test(choice[i - lo], st)) ^ int((toggle[i] >> j) & 1u);
                        output[j][i >> 6] |= U64(d) << (i & 63);
                        st = (st * 2 + d) & (s - 1);
                    }
                    state[j] = U16(st);
                }
            }
        }
    };
    struct Candidates {
        U16 toggle[K];
        union { Search<Cap> search; Trace trace; };
    };
    Layout map;
    Graph<Cap> graph;
    union { Build build; Candidates candidates; };
    Small24K() noexcept {}
    __attribute__((noinline)) void decode(const wire::Format &c, const I8 *rx, const U64 *mask_u, const U64 *bits_u,
                const Limits &l, auto &judge) noexcept {
        map.set(c);
        Input in{c, rx, mask_u, bits_u, map, l.scale};
        auto &a = use(build);
        if (in.states() >= 2 * Wide::width) a.construct<Wide>(in, l, graph);
        else a.construct<Scalar>(in, l, graph);
        auto &p = use(candidates);
        __builtin_memset(p.toggle, 0, c.k * sizeof(U16));
        int count = 0, max_count = mn(Lanes, judge.budget - judge.checks_used);
        if (max_count <= 0) return;
        use(p.search).walk(graph, l, [&](const U16 *path, int depth) {
            for (int i = 0; i < depth && path[i] < c.k; ++i) p.toggle[path[i]] |= U16(1u << count);
            return ++count >= max_count;
        });
        if (!count) return;
        auto &x = use(p.trace);
        if (in.states() >= 2 * Wide::width) x.recover<Wide>(in, p.toggle, count);
        else x.recover<Scalar>(in, p.toggle, count);
        for (int i = 0; i < count && judge.remaining(); ++i)
            if (judge.verify_candidate(x.output[i], nullptr)) return;
    }
};
static_assert(sizeof(Small24K) <= 23808, "Small24K must stay <= 23,808 B for S >= 2 L1!");

// High-K (`897 <= k <= 1,022`, `97 <= n <= 1,024`, `v <= 8`, `<= 256` states) solver
// fitting strictly inside `<= 32,768 B` L1 (`HighRate256`) and `<= 23,808 B` (`HighRate24K`)!
template <int CapParam = 511, int LanesParam = 64, class PlaneWord = U64>
struct alignas(64) HighRate256T {
    static constexpr int SH = 256, HH = 128, KH = 1024, TH = 1040, Cap = CapParam;
    static constexpr int Window = 16, Lanes = LanesParam, Depth = 4;
    static_assert((Lanes == 64 && sizeof(PlaneWord) == 8) ||
                  (Lanes == 32 && sizeof(PlaneWord) == 4));

    struct alignas(64) LayoutHR {
        U8 pattern[HH];
        PlaceOnWire at[TH];
        void set(const wire::Format &c) noexcept {
            const int h = 1 << (c.v - 1);
            pattern[0] = 0;
            for (int j = 1; j < h; j *= 2) {
                int p = 0;
                for (int b = 0; b < c.m; ++b) p |= int(bool(c.g.g[b] & (2 * j))) << b;
                for (int i = 0; i < j; ++i) pattern[j + i] = U8(pattern[i] ^ p);
            }
            c.puncture_masks([&](int i, int first, unsigned omit) {
#if BOBCAT_FEC_TU_ISA != 4
                at[i].first = U16(c.wire(first));
#else
                at[i].first = U16(first);
#endif
                at[i].omitted = U8(omit);
            });
            unsigned r = c.r ? 1u : 0u;
            for (int t = c.length() - 1; t >= 0; --t) {
                if (t >= c.rows()) { at[t].col = 0; continue; }
                at[t].col = U8(r);
                r *= 2u;
                if (r >> c.r) r ^= c.polynomial();
            }
        }
    };

    struct InputHR {
        const wire::Format &c;
        const I8 *rx;
        const U64 *mask;
        const U64 *bits;
        const LayoutHR &map;
        int scale;
        int states() const noexcept { return 1 << c.v; }
        int forced(int i) const noexcept {
            if (i >= c.rows()) return 0;
            return (i < c.k && mask && test(mask, i)) ? int(test(bits, i)) : -1;
        }
        BOBCAT_FEC_SCALAR_FN Metric metric(int t) const noexcept {
            const auto a = map.at[t];
#if BOBCAT_FEC_TU_ISA != 4
            int j = a.first;
            const int x = (a.omitted & 1) ? 0 : rx[j];
            if (!(a.omitted & 1)) { j += c.stride_s; if (j >= c.n) j -= c.n; }
            const int y = (a.omitted & 2) ? 0 : rx[j];
            const int u = mn(60, (mag(x) * scale + 4) / 8), v = mn(60, (mag(y) * scale + 4) / 8);
            const int lo = x < 0 ? u : 0, hi = y < 0 ? v : 0;
            Metric z{};
#else
            int j = c.wire(a.first);
            const int x = (a.omitted & 1) ? 0 : rx[j];
            if (!(a.omitted & 1)) { j += c.stride_s; if (j >= c.n) j -= c.n; }
            const int y = (a.omitted & 2) ? 0 : rx[j];
            const int u = mn(60, (mag(x) * scale + 4) / 8), v = mn(60, (mag(y) * scale + 4) / 8);
            const int lo = x < 0 ? u : 0, hi = y < 0 ? v : 0;
            Metric z;
            zero_bytes_novec(&z, sizeof(z));
#endif
            z.w[0][0] = U8(lo + hi);
            z.w[0][1] = U8(u - lo + hi);
            z.w[0][2] = U8(lo + v - hi);
            z.w[0][3] = U8(u - lo + v - hi);
            z.total = U8(u + v);
            z.pin = I8(forced(t));
            return z;
        }
    };

    template <class Ops>
    __attribute__((noinline)) static Level forward_hr(const InputHR &in, const Metric &m, const U8 *src, U8 *dst, Level prev) noexcept {
        const int h = in.states() / 2;
        const auto inf = Ops::splat(255), low_v = Ops::splat(prev.least), total = Ops::splat(m.total);
        auto best = inf;
        for (int j = 0; j < h; j += Ops::width) {
            auto x = Ops::sub(Ops::load(src + j), low_v), y = Ops::sub(Ops::load(src + h + j), low_v);
            auto q = Ops::cost(m, Ops::load(in.map.pattern + j)), r = Ops::minus(total, q);
            auto z = m.pin == 1 ? inf : Ops::finite(x, y, Ops::least(Ops::add(x, q), Ops::add(y, r)));
            auto o = m.pin == 0 ? inf : Ops::finite(x, y, Ops::least(Ops::add(x, r), Ops::add(y, q)));
            best = Ops::least(best, Ops::least(z, o));
            Ops::interleave(dst + 2 * j, z, o);
        }
        return {prev.offset + prev.least, Ops::reduce(best)};
    }

    template <class Ops, class Visitor>
    __attribute__((noinline)) static Level backward_hr(const InputHR &in, const Metric &m, const U8 *src, U8 *dst, Level prev, Visitor &vis) noexcept {
        const int h = in.states() / 2;
        if constexpr (Visitor::kVisKind == 2) {
            int best_s = 255;
            for (int half = 0; half < 2; ++half) {
                for (int j = 0; j < h; j += Ops::width) {
                    const auto inf = Ops::splat(255), low_v = Ops::splat(prev.least), total = Ops::splat(m.total);
                    auto a = Ops::minus(Ops::load(src + 2 * j), low_v);
                    auto b = Ops::minus(Ops::load(src + 2 * j + Ops::width), low_v);
                    auto q = Ops::cost(m, Ops::load(in.map.pattern + j));
                    if (half) q = Ops::minus(total, q);
                    auto z = m.pin == 1 ? inf : Ops::add(Ops::even_lane(a, b), q);
                    auto o = m.pin == 0 ? inf : Ops::add(Ops::odd_lane(a, b), Ops::minus(total, q));
                    auto v = Ops::least(z, o);
                    best_s = mn(best_s, int(Ops::reduce(v)));
                    Ops::store(dst + j + half * h, v);
                    vis.template put<Ops>(j + half * h, z, o);
                }
            }
            return {prev.offset + prev.least, U8(best_s)};
        }
        const auto inf = Ops::splat(255), low_v = Ops::splat(prev.least), total = Ops::splat(m.total);
        auto best = inf;
        for (int half = 0; half < 2; ++half) {
            for (int j = 0; j < h; j += Ops::width) {
                auto a = Ops::minus(Ops::load(src + 2 * j), low_v);
                auto b = Ops::minus(Ops::load(src + 2 * j + Ops::width), low_v);
                auto q = Ops::cost(m, Ops::load(in.map.pattern + j));
                if (half) q = Ops::minus(total, q);
                auto z = m.pin == 1 ? inf : Ops::add(Ops::even_lane(a, b), q);
                auto o = m.pin == 0 ? inf : Ops::add(Ops::odd_lane(a, b), Ops::minus(total, q));
                auto v = Ops::least(z, o);
                best = Ops::least(best, v);
                Ops::store(dst + j + half * h, v);
                vis.template put<Ops>(j + half * h, z, o);
            }
        }
        return {prev.offset + prev.least, Ops::reduce(best)};
    }

    struct alignas(64) BuildHR {
        alignas(64) U8 beta[2][SH];
        alignas(64) U16 paths[2][SH];
        alignas(64) U8 tmp_delta[64];
        alignas(64) U8 tmp_score[64];
        U16 remap[Cap + 1];
        Level cost;
        int optimum, n, cap, limit, folds;
        alignas(64) U8 alpha[2][SH];
        alignas(64) U8 saved[Depth - 1][SH];
        struct Span { int lo, hi; Level value; };
        Span stack[Depth];

        void compact_hr(Event *e, int t, int states) noexcept {
            int hist[64];
            zero_bytes_novec(hist, sizeof(hist));
            for (int i = 1; i <= n; ++i) ++hist[e[i].score()];
            int left_n = cap / 2, threshold = 0;
            while (threshold < 64 && hist[threshold] <= left_n) left_n -= hist[threshold++];
            int write = 0;
            remap[0] = 0;
            for (int i = 1; i <= n; ++i) {
                Event a = e[i];
                a.win = remap[a.win];
                a.lose = remap[a.lose];
                const bool keep = a.score() < threshold;
                e[write + 1] = a;
                write += int(keep);
                remap[i] = keep ? U16(write) : a.win;
            }
            constexpr unsigned msk = (1u << 9) - 1u;
            for (int i = 0; i < states; ++i) {
                const unsigned p = paths[t & 1][i];
                paths[t & 1][i] = U16((p & ~msk) | remap[p & msk]);
            }
            n = write;
            limit = mn(limit, 2 * threshold - 1);
            ++folds;
        }

        template <class Ops>
        Level advance_hr(const InputHR &in, int d, int hi) noexcept {
            const auto p = stack[d];
            if (!d) start(alpha[p.lo & 1], in.states());
            else __builtin_memcpy(alpha[p.lo & 1], saved[d - 1], in.states());
            auto l = p.value;
            for (int t = p.lo; t < hi; ++t)
                l = forward_hr<Ops>(in, in.metric(t), alpha[t & 1], alpha[(t + 1) & 1], l);
            return l;
        }

        template <class Ops>
        void construct(const InputHR &in, const Limits &l, Graph<Cap> &g) noexcept {
            const int end = in.c.length(), rows = in.c.rows(), s = in.states();
            __builtin_memset(beta[end & 1], 0, s);
            __builtin_memset(paths[rows & 1], 0, s * sizeof(U16));
            cost = {};
            n = folds = 0;
            cap = mn(Cap, l.max_nodes);
            limit = l.radius;
            Ignore unused;
            for (int t = end - 1; t >= rows; --t)
                cost = backward_hr<Ops>(in, in.metric(t), beta[(t + 1) & 1], beta[t & 1], cost, unused);

            stack[0] = {0, rows, {}};
            for (int d = 0; d >= 0;) {
                auto &p = stack[d];
                if (p.lo + 1 < p.hi && d + 1 < Depth) {
                    int mid = p.lo + checkpoint_split(Depth - d, p.hi - p.lo);
                    auto f = advance_hr<Ops>(in, d, mid);
                    __builtin_memcpy(saved[d], alpha[mid & 1], s);
                    stack[d + 1] = {mid, p.hi, f};
                    p.hi = mid;
                    ++d;
                } else {
                    const int t = p.hi - 1;
                    auto prefix = advance_hr<Ops>(in, d, t);
                    const auto m = in.metric(t);
                    if (t + 1 == rows) {
                        Level lv = backward_hr<Ops>(in, m, beta[(t + 1) & 1], beta[t & 1], cost, unused);
                        int best = 512;
                        for (int j = 0; j < s; ++j) best = mn(best, int(alpha[t & 1][j]) + beta[t & 1][j]);
                        optimum = best + prefix.offset + lv.offset;
                    }
                    int base = optimum - prefix.offset - cost.offset - cost.least;
                    int gate = (m.pin < 0 && limit >= 0) ? mn(253, base + limit) : -1;
                    Collector<U16, 9> emit{alpha[t & 1], paths[t & 1], paths[(t + 1) & 1], nullptr, g.e, n,
                                           cap, t, s / 2, gate, base, U16(unsigned(in.map.at[t].col) << 9),
                                           tmp_delta, tmp_score};
                    cost = backward_hr<Ops>(in, m, beta[(t + 1) & 1], beta[t & 1], cost, emit);
                    if (n * 16 >= 15 * cap && folds < 9 && t > 0) compact_hr(g.e, t, s);
                    if (--p.hi == p.lo) --d;
                }
            }
            g.n = n;
            g.root = paths[0][0] & ((1u << 9) - 1u);
            g.syndrome = paths[0][0] >> 9;
        }
    };

    struct alignas(64) SearchHR {
        alignas(64) U8 lower[Cap + 1][16];
        U16 skip[Cap + 1];
        Visit stack[TH + 1];
        U16 path[TH + 1];
        bool walk(const Graph<Cap> &g, const Limits &l, auto emit) noexcept {
            if (!g.syndrome && emit(path, 0)) return true;
            if (!g.root) return false;
            __builtin_memset(lower[0], 255, 16);
            skip[0] = 0;
            for (int i = 1; i <= g.n; ++i) {
                auto a = g.e[i];
                int x = a.diff & 15;
                const U8 *lv = lower[a.win], *rv = lower[a.lose];
                auto v = lower[i];
                for (int j = 0; j < 16; ++j) v[j] = U8(mn(lv[j], rv[j ^ x] + a.delta));
                v[x] = U8(mn(v[x], a.delta));
                int z = a.win;
                for (int j = 0; j < 4 && z && g.e[z].delta >= a.delta; ++j) z = skip[z];
                skip[i] = U16(z);
            }
            int visits = 0;
            for (int lo = 0; lo <= l.radius; lo += l.band) {
                int hi = mn(l.radius, lo + l.band - 1);
                if (lower[g.root][g.syndrome & 15] > hi) continue;
                int top = 0;
                stack[0] = {U16(g.root), U8(g.syndrome), U8(hi)};
                while (top >= 0) {
                    auto &f = stack[top];
                    if (!f.id || lower[f.id][f.syndrome & 15] > f.left) { --top; continue; }
                    if (++visits > l.max_steps) return false;
                    auto a = g.e[f.id];
                    if (f.left < a.delta) { f.id = skip[f.id]; continue; }
                    f.id = a.win;
                    path[top] = U16(a.tick());
                    int rem = f.left - a.delta, s = f.syndrome ^ a.diff;
                    if (!s && hi - rem >= lo && emit(path, top + 1)) return true;
                    if (a.lose && lower[a.lose][s & 15] <= rem)
                        stack[++top] = {a.lose, U8(s), U8(rem)};
                }
            }
            return false;
        }
    };

    struct alignas(64) TraceHR {
        U8 beta[2][SH];
        U8 saved[Depth - 1][SH];
        U64 choice[Window][SH / 64];
        U16 state[Lanes], answer[Lanes];
        struct Span { int start_b, stop_b; Level cost; };
        Span stack[Depth];

        template <class Ops>
        Level advance_back(const InputHR &in, int blocks, int depth, int hi) noexcept {
            const auto v = stack[depth];
            int t = depth ? (blocks - v.start_b) * Window : in.c.length();
            if (depth) __builtin_memcpy(beta[t & 1], saved[depth - 1], in.states());
            else __builtin_memset(beta[t & 1], 0, in.states());
            Ignore unused;
            Level level = v.cost;
            while (t > hi) {
                --t;
                level = backward_hr<Ops>(in, in.metric(t), beta[(t + 1) & 1], beta[t & 1], level, unused);
            }
            return level;
        }

        template <class Ops>
        void recover(const InputHR &in, PlaneWord *plane, int count) noexcept {
            const int n = in.c.k, blocks = (n + Window - 1) / Window;
            __builtin_memset(state, 0, count * sizeof(U16));
            stack[0] = {0, blocks, {}};
            for (int d = 0; d >= 0;) {
                auto &fr = stack[d];
                if (d + 1 < Depth && fr.start_b + 1 < fr.stop_b) {
                    const int mid = fr.start_b + checkpoint_split(Depth - d, fr.stop_b - fr.start_b);
                    const int t = (blocks - mid) * Window;
                    const auto level = advance_back<Ops>(in, blocks, d, t);
                    __builtin_memcpy(saved[d], beta[t & 1], in.states());
                    stack[d + 1] = {mid, fr.stop_b, level};
                    fr.stop_b = mid;
                    ++d;
                } else {
                    const int lo = (blocks - fr.stop_b) * Window, hi = mn(n, lo + Window);
                    auto level = advance_back<Ops>(in, blocks, d, hi);
                    for (int j = hi - 1; j >= lo; --j) {
                        Mark mark{choice[j - lo]};
                        level = backward_hr<Ops>(in, in.metric(j), beta[(j + 1) & 1], beta[j & 1], level, mark);
                    }
                    for (int lane = 0; lane < count; ++lane) {
                        int st = state[lane];
                        unsigned row = 0u;
                        for (int i = lo; i < hi; ++i) {
                            const int b_i = int(test(choice[i - lo], st)) ^ int((plane[i] >> lane) & 1u);
                            row |= unsigned(b_i) << (i - lo);
                            st = (st * 2 + b_i) & (in.states() - 1);
                        }
                        answer[lane] = U16(row);
                        state[lane] = U16(st);
                    }
                    __builtin_memcpy(plane + lo, answer, count * sizeof(U16));
                    if (--fr.stop_b == fr.start_b) --d;
                }
            }
        }
    };

    struct CandidatesHR {
        PlaneWord plane[KH];
        union { SearchHR search; TraceHR trace; };
    };

    LayoutHR map;
    Graph<Cap> graph;
    union { BuildHR build; CandidatesHR candidates; };

    HighRate256T() noexcept {}
    __attribute__((noinline)) void decode(const wire::Format &c, const I8 *rx, const U64 *mask_u, const U64 *bits_u,
                const Limits &l, auto &judge) noexcept {
        map.set(c);
        InputHR in{c, rx, mask_u, bits_u, map, l.scale};
        auto &a = use(build);
        if (in.states() >= 2 * Wide::width) a.template construct<Wide>(in, l, graph);
        else a.template construct<Scalar>(in, l, graph);
        auto &p = use(candidates);
        __builtin_memset(p.plane, 0, c.k * sizeof(PlaneWord));
        int count = 0, max_count = mn(Lanes, judge.budget - judge.checks_used);
        if (max_count <= 0) return;
        use(p.search).walk(graph, l, [&](const U16 *path, int depth) {
            for (int i = 0; i < depth && path[i] < c.k; ++i) p.plane[path[i]] |= PlaneWord(1) << count;
            return ++count >= max_count;
        });
        if (!count) return;
        auto &x = use(p.trace);
        if (in.states() >= 2 * Wide::width) x.template recover<Wide>(in, p.plane, count);
        else x.template recover<Scalar>(in, p.plane, count);
        for (int j = 0; j < count && judge.remaining(); ++j) {
            U64 u[16];
            zero_bytes_novec(u, sizeof(u));
            for (int i = 0; i < c.k; i += Window) {
                U16 val;
                const auto *src = reinterpret_cast<const U8 *>(p.plane + i) + j * sizeof(U16);
                __builtin_memcpy(&val, src, sizeof val);
                u[i >> 6] |= U64(val) << (i & 63);
            }
            if (judge.verify_candidate(u, nullptr)) return;
        }
    }
};

using HighRate256 = HighRate256T<511, 64, U64>;
using HighRate24K = HighRate256T<223, 32, U32>;
static_assert(sizeof(HighRate256) <= 32768, "HighRate256 must fit strictly inside <= 32,768 B L1!");
static_assert(sizeof(HighRate24K) <= 23808, "HighRate24K must stay <= 23,808 B for S >= 2 L1!");

} // namespace zt_impl::multirate
