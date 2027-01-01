// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace native_search {
#if defined(__GNUC__) && !defined(__clang__)
#define BC_LARGE __attribute__((noinline, optimize("no-tree-loop-im", "no-move-loop-invariants")))
#else
#define BC_LARGE __attribute__((noinline))
#endif
// The orientation makes all degree-two columns disappear when XORing
// the 73 checks at one lane. Retain only the 56 degree-three columns
// and the nine punctured columns. A missing degree-three value then
// gives a triple of check positions. Each of the eight systematic
// degree-two columns is the only such column in its leaf check.
struct LeafRepair {
    const Graph &g;
    B *trial;
    const B *hub;
    static inline int get(const B *v, int i) { return (v[i / 8] >> (i & 7)) & 1; }
    static inline void toggle(B *v, int i) { v[i / 8] ^= B(1 << (i & 7)); }
    inline const B *column(int c) const { return c < 64 ? trial + c * (g.Z / 8) : hub + (c - 128) * (g.Z / 8); }
    BC_LARGE void leaves() const {
        for (int c = 0; c < 8; ++c) {
            int first = 6 * (65 + c);
            for (int i = 0; i < g.Z; ++i) {
                int parity = 0, dst = 0;
                for (int j = 0; j < 6; ++j) {
                    int e = first + j, v = g.edge[e].col;
                    int u = (i + neighbors.rotation[e]) & (g.Z - 1);
                    parity ^= get(column(v), u);
                    if (v == c)
                        dst = u;
                }
                if (parity)
                    toggle(trial, c * g.Z + dst);
            }
        }
    }
    BC_LARGE int project(B *residual) const {
        W rows[8]{};
        int words = g.Z / 64;
        for (int c = 8; c < 137; ++c) {
            if (c >= 64 && c < 128)
                continue;
            auto p = column(c);
            for (int j = neighbors.start[c]; j < neighbors.start[c + 1]; ++j) {
                int s = neighbors.at[j].shift;
                for (int w = 0; w < words; ++w) {
                    int k = w + s / 64;
                    W a, b;
                    __builtin_memcpy(&a, p + 8 * (k & (words - 1)), 8);
                    __builtin_memcpy(&b, p + 8 * ((k + 1) & (words - 1)), 8);
                    int t = s & 63;
                    rows[w] ^= t ? (a >> t) | (b << (64 - t)) : a;
                }
            }
        }
        __builtin_memcpy(residual, rows, g.Z / 8);
        int count = 0;
        for (int w = 0; w < words; ++w)
            for (auto a = rows[w]; a; a &= a - 1)
                if (++count > 24)
                    return count;
        return count;
    }
    inline int first(const B *a) const {
        for (int j = 0; j < g.Z; ++j)
            if (get(a, j))
                return j;
        return -1;
    }
    inline int touch(B *bits, int col, int pos, int count) const {
        for (int j = neighbors.start[col]; j < neighbors.start[col + 1]; ++j) {
            int u = (pos - neighbors.at[j].shift) & (g.Z - 1);
            count += get(bits, u) ? -1 : 1;
            toggle(bits, u);
        }
        return count;
    }
    struct LeafCheck {
        static inline W load(const B *p, int j) {
            W a;
            __builtin_memcpy(&a, p + 8 * j, 8);
            return a;
        }
        static inline W read(const B *p, int j, int shift) {
            int off = (64 * j + shift) & 511, t = off & 63;
            W a = load(p, off / 64);
            return t ? (a >> t) | (load(p, ((off / 64) + 1) & 7) << (64 - t)) : a;
        }
        static bool closed(const Graph &g, const B *full_word) {
            if (!full_word)
                return false;
            for (int r = 0; r < 73; ++r)
                for (int j = 0; j < 8; ++j) {
                    W x = 0;
                    for (int e = 6 * r; e < 6 * r + 6; ++e)
                        x ^= read(full_word + g.edge[e].col * 64, j, neighbors.rotation[e]);
                    if (x)
                        return false;
                }
            return true;
        }
    };
    const B *full_word = nullptr;
    inline bool offer_checked(Gate &gate) const {
        if (!gate.opts.verify_cb && !LeafCheck::closed(g, full_word))
            return false;
        return gate.offer(trial);
    }
    // A nonzero component of the projected syndrome must be covered
    // by one of the error columns. Enumerate the incident triples at
    // that lane. If two triples overlap, toggling the first restores
    // the canceled lanes of the second. Test all matching pairs within
    // the caller's budget. No choice is committed without verification.
    template <bool Pair> BC_LARGE bool match(B *bits, int count, Gate &gate) const {
        int pos = first(bits);
        if (pos < 0)
            return false;
        for (int c = 8; c < 64; ++c) {
            auto s = neighbors.at + neighbors.start[c];
            for (int j = 0; j < 3; ++j) {
                int u = (pos + s[j].shift) & (g.Z - 1);
                int n = touch(bits, c, u, count);
                if (n == 0 || n == 3) {
                    toggle(trial, c * g.Z + u);
                    if (n == 0) {
                        B saved[512];
                        if (!gate.opts.verify_cb)
                            __builtin_memcpy(saved, trial, 512);
                        leaves();
                        if (offer_checked(gate))
                            return true;
                        if (!gate.opts.verify_cb)
                            __builtin_memcpy(trial, saved, 512);
                    } else if constexpr (Pair) {
                        if (match<false>(bits, n, gate))
                            return true;
                    }
                    toggle(trial, c * g.Z + u);
                }
                touch(bits, c, u, n);
            }
        }
        return false;
    }
    BC_LARGE bool run(Gate &gate) const {
        if (!gate.opts.verify_cb && !full_word)
            return false;
        B residual[64];
        int count = project(residual);
        if (!count) {
            B saved[512];
            if (!gate.opts.verify_cb)
                __builtin_memcpy(saved, trial, 512);
            leaves();
            if (offer_checked(gate))
                return true;
            if (!gate.opts.verify_cb)
                __builtin_memcpy(trial, saved, 512);
            return false;
        }
        if (count == 3 || count == 2 || count == 4 || count == 6)
            return match<true>(residual, count, gate);
        return false;
    }
};
// Once all messages are dead, reuse the packet storage for a binary
// erasure solve. A small unsatisfied syndrome determines the affected
// neighborhood. Only degree-two and degree-three columns can be erased.
// Check rows with exactly one unknown determine that unknown uniquely.
// Stop on contradiction or a stopping set. Only a complete consistent
// result may reach the caller's verifier.
struct LocalErasure {
    static constexpr int stride = 512 / 8, bytes = 137 * stride, checks = 73 * stride;
    const Graph &g;
    Channel y;
    B *word;
    B *active = word + bytes;
    B *other = active + checks;
    B *erased = other + checks;
    static_assert(bytes <= 2 * checks && bytes + 2 * checks + 128 * stride <= 32768);
    static inline W load(const B *p, int j) {
        W a;
        __builtin_memcpy(&a, p + 8 * j, 8);
        return a;
    }
    static inline void store(B *p, int j, W a) { __builtin_memcpy(p + 8 * j, &a, 8); }
    static inline W read(const B *p, int j, int shift) {
        int off = (64 * j + shift) & 511, t = off & 63;
        W a = load(p, off / 64);
        return t ? (a >> t) | (load(p, ((off / 64) + 1) & 7) << (64 - t)) : a;
    }
    static inline void append(B *p, const B *q, int shift) {
        for (int i = 0; i < 8; ++i)
            store(p, i, load(p, i) | read(q, i, shift));
    }
    BC_LARGE int syndrome() const {
        int count = 0;
        for (int r = 0; r < 73; ++r)
            for (int j = 0; j < 8; ++j) {
                W x = 0;
                for (int e = 6 * r; e < 6 * r + 6; ++e)
                    x ^= read(word + g.edge[e].col * stride, j, neighbors.rotation[e]);
                store(active + r * stride, j, x);
                while (x) {
                    if (++count > 48)
                        return count;
                    x &= x - 1;
                }
            }
        return count;
    }
    BC_LARGE void confidence(int limit) const {
        for (int i = 0; i < 65536; i += 64) {
            W hard = load(word, i / 64), weak = 0;
            for (int j = 0; j < 64; ++j) {
                int value = y.raw(i + j);
                if (((hard >> j) & 1 ? -value : value) < limit)
                    weak |= W(1) << j;
            }
            store(erased, i / 64, weak);
        }
    }
    BC_LARGE void propagate(bool clipped) const {
        __builtin_memcpy(other, active, checks);
        for (int c = 0; c < 128; ++c) {
            B incident[stride]{};
            for (int i = neighbors.start[c]; i < neighbors.start[c + 1]; ++i) {
                auto t = neighbors.at[i];
                append(incident, active + t.edge / 6 * stride, -int(t.shift));
            }
            if (clipped)
                for (int j = 0; j < 8; ++j)
                    store(incident, j, load(incident, j) & load(erased + c * stride, j));
            for (int i = neighbors.start[c]; i < neighbors.start[c + 1]; ++i) {
                auto t = neighbors.at[i];
                append(other + t.edge / 6 * stride, incident, t.shift);
            }
        }
        __builtin_memcpy(active, other, checks);
    }
    BC_LARGE void mark(bool include_weak) const {
        for (int c = 0; c < 128; ++c)
            for (int j = 0; j < 8; ++j) {
                W covered = ~W(0);
                for (int i = neighbors.start[c]; i < neighbors.start[c + 1]; ++i) {
                    auto t = neighbors.at[i];
                    covered &= read(active + t.edge / 6 * stride, j, -int(t.shift));
                }
                B *p = erased + c * stride;
                store(p, j, covered | (include_weak ? load(p, j) : W(0)));
            }
        __builtin_memcpy(active, word, bytes);
    }
    BC_LARGE bool solve(Gate &gate) const {
        // Read a whole row before committing any of its rotated edges.
        for (int it = 0; it < 64; ++it) {
            W pending = 0, progress = 0;
            for (int r = 0; r < 73; ++r) {
                B resolved[stride], change[stride];
                W any = 0;
                for (int j = 0; j < 8; ++j) {
                    W used = 0, several = 0, parity = 0;
                    for (int e = 6 * r; e < 6 * r + 6; ++e) {
                        int c = g.edge[e].col;
                        parity ^= read(active + c * stride, j, neighbors.rotation[e]);
                        if (c < 128) {
                            W mask = read(erased + c * stride, j, neighbors.rotation[e]);
                            several |= used & mask;
                            used |= mask;
                        }
                    }
                    if (parity & ~used)
                        return false;
                    W one = used & ~several;
                    store(resolved, j, one);
                    store(change, j, one & parity);
                    any |= one;
                    pending |= several;
                }
                if (!any)
                    continue;
                progress |= any;
                for (int e = 6 * r; e < 6 * r + 6; ++e) {
                    int c = g.edge[e].col;
                    if (c >= 128)
                        continue;
                    B *p = erased + c * stride, *v = active + c * stride;
                    int shift = -int(neighbors.rotation[e]);
                    for (int j = 0; j < 8; ++j) {
                        W m = load(p, j);
                        store(v, j, load(v, j) ^ (m & read(change, j, shift)));
                        store(p, j, m & ~read(resolved, j, shift));
                    }
                }
            }
            if (!pending)
                return gate.offer(active);
            if (!progress)
                return false;
        }
        return false;
    }
    BC_LARGE bool run(Gate &gate) const {
        for (int pass = 0; pass < 2; ++pass) {
            int n = syndrome();
            if (!n || n > 48)
                return false;
            confidence(pass ? 37 : 16);
            for (int t = 0; t < 4 + pass; ++t)
                propagate(pass != 0);
            mark(!pass);
            if (solve(gate))
                return true;
        }
        return false;
    }
};
struct SparseOps : Projection {
    // Read L consecutive signs at an arbitrary bit offset. Both chunks
    // are within the named circulant, including at the very last lane.
    BC_INLINE V cyclic_bits(const B *p, int pos, int z) {
#if BOBCAT_FEC_TU_ISA == 0
        (void)z;
        return bits(p, pos);
#else
        int a = pos & -L, t = pos - a;
        W x = 0, y = 0;
        __builtin_memcpy(&x, p + a / 8, L / 8);
        if (t) {
            __builtin_memcpy(&y, p + (((a + L) & (z - 1)) >> 3), L / 8);
            x = (x >> t) | (y << (L - t));
        }
        return bits(reinterpret_cast<const B *>(&x), 0);
#endif
    }
    BC_INLINE int limit(int n) { return n == 0 ? 48 : n == 1 ? 80 : n == 2 ? 116 : 156; }
};

// One byte contains the weakest socket, two two-bit magnitudes and the
// first sign. Five bit planes store the other signs. Exact hub sums in
// units of eight fit in signed bytes (15 checks, at most eight each).
struct Thirteen : SparseOps {
    static constexpr int z = 256, records = 73 * z, storage = 13 * records / 8 + 9 * z;
    static_assert(storage == 32672);
    const Graph &g;
    Channel y;
    Y *codes;
    B *planes;
    Y *hubs;
    bool finish_scale = false;
    Thirteen(const Graph &graph, Channel src, B *start)
        : g(graph), y(src), codes(reinterpret_cast<Y *>(start)), planes(start + records),
          hubs(codes + 13 * records / 8) {}
    BC_INLINE V quant(V x) {
        return (mask(x >= val(4)) & val(1)) + (mask(x >= val(12)) & val(1)) + (mask(x >= val(24)) & val(1));
    }
    BC_INLINE V units(V code, int j) {
        alignas(16) static constexpr B base[16] = {0, 1, 2, 4, 0, 1, 2, 4, 0, 1, 2, 4, 0, 1, 2, 4};
        alignas(16) static constexpr B high[16] = {0, 1, 2, 4, 1, 2, 3, 5, 2, 3, 4, 6, 4, 5, 6, 8};
        V index = shr(code, 3) & val(15);
        return choose(equal(code & val(7), val(j)), lut(index, high), lut(index, base));
    }
    inline V sign_at(int r, int j, int i, V code) const {
        if (!j)
            return sign(code);
        return cyclic_bits(planes + (r * 5 + j - 1) * (z / 8), i, z);
    }
    inline V local_sign(int r, int j, int l, V prev) const {
        return j ? bits(planes, (r * 5 + j - 1) * z + l) : sign(prev);
    }
    inline V message(int e, int i) const {
        int r = e / 6, j = e % 6;
        V code = get(codes + r * z, i, z);
        return flip(shl(units(code, j), 3), sign_at(r, j, i, code));
    }
    inline V channel(int c, int i) const {
        V q = hi(val(-60), lo(sample(y, c * z, i, z), val(60)));
        return finish_scale ? flip(shr(mag(q) + val(1), 1), sign(q)) : q;
    }
    inline V extrinsic(int e, int l, V prev, V n) const {
        int c = g.edge[e].col;
        int i = (l + neighbors.rotation[e]) & (z - 1);
        if (c >= 128) {
            auto v = get(hubs + (c - 128) * z, i, z) - flip(units(prev, e % 6), n);
            return shl(hi(val(-15), lo(v, val(15))), 3);
        }
        V v = channel(c, i);
        for (int j = neighbors.start[c]; j < neighbors.start[c + 1]; ++j) {
            auto a = neighbors.at[j];
            if (a.edge != e)
                v = add(v, message(a.edge, (i - a.shift) & (z - 1)));
        }
        return v;
    }
    template <bool Buffered>
    inline __attribute__((always_inline)) void group(int r, int l, [[maybe_unused]] Y *values) const {
        V prev = load(codes + r * z + l);
        V last = sign(prev);
        for (int j = 1; j < 6; ++j)
            last ^= bits(planes, (r * 5 + j - 1) * z + l);
        V damp = ~equal(prev & val(24), val(0));
        Minima h;
#if defined(__clang__)
#pragma clang loop unroll(disable)
#else
#pragma GCC unroll 1
#endif
        for (int j = 0; j < 6; ++j) {
            V n = local_sign(r, j, l, prev);
            V x;
            if constexpr (Buffered)
                x = load(values + j * L);
            else
                x = extrinsic(6 * r + j, l, prev, n);
#if BOBCAT_FEC_TU_ISA == 1
            h.absorb(x, j, Buffered ? val(0) : damp & (last ^ n ^ sign(x)));
#else
            // Halving a magnitude rounds away from zero, preserving its
            // sign. Apply damping once here for either input layout.
            h.absorb(x, j, damp & (last ^ n ^ sign(x)));
#endif
        }
        auto odd = parity(h.s);
        V low = clipped(adjust(h.a, h.b, 20), shr(clipped(val(25), h.c - h.a), 3));
        low -= (damp & (last ^ odd)) & shr(low, 1);
        V q = quant(low);
        V x = shl(q - equal(q, val(3)), 3);
        V t = quant(clipped(adjust(h.b, h.c, 20), x));
        V next = h.index | shl(q, 3) | shl(t, 5) | shl(h.s ^ odd, 7);
        if constexpr (Buffered) {
            put(values, next);
            put(values + L, h.s ^ odd);
        } else
            publish(r, l, prev, next, h.s ^ odd);
    }
    inline __attribute__((always_inline)) void publish(int r, int l, V prev, V next, V s) const {
#if defined(__clang__)
#pragma clang loop unroll(disable)
#else
#pragma GCC unroll 1
#endif
        for (int j = 0; j < 6; ++j) {
            int e = r * 6 + j, c = g.edge[e].col;
            V n = bit(s, j);
            if (c >= 128) {
                int pos = (l + neighbors.rotation[e]) & (z - 1);
                auto p = hubs + (c - 128) * z;
                V v = get(p, pos, z) - flip(units(prev, j), local_sign(r, j, l, prev));
                set(p, pos, z, v + flip(units(next, j), n));
            }
            if (j)
                store_bits(planes, (r * 5 + j - 1) * z + l, n);
        }
        put(codes + r * z + l, next);
    }
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
#if BOBCAT_FEC_TU_ISA == 1
    BC_LARGE void attenuate(int r, int l, Y *values) const {
        V prev = load(codes + r * z + l), last = sign(prev);
        for (int j = 1; j < 6; ++j)
            last ^= local_sign(r, j, l, prev);
        V damp = ~equal(prev & val(24), val(0));
        for (int j = 0; j < 6; ++j) {
            V x = load(values + j * L);
            V changed = damp & (last ^ local_sign(r, j, l, prev) ^ sign(x));
            put(values + j * L, x - flip(changed & shr(mag(x), 1), sign(x)));
        }
    }
#endif
    BC_LARGE void reduce(int r, int l, Y *values) const { group<true>(r, l, values); }
    BC_LARGE void update_hub(int r, int l, int j, const Y *values) const {
        auto prev = load(codes + r * z + l);
        auto next = load(values);
        int e = r * 6 + j, c = g.edge[e].col, pos = (l + neighbors.rotation[e]) & (z - 1);
        auto p = hubs + (c - 128) * z;
        auto x = flip(units(prev, j), local_sign(r, j, l, prev));
        auto y = flip(units(next, j), bit(load(values + L), j));
        set(p, pos, z, get(p, pos, z) + (y - x));
    }
    BC_LARGE void commit(int r, int l, const Y *values) const {
        for (int j = 0; j < 6; ++j)
            if (g.edge[r * 6 + j].col >= 128)
                update_hub(r, l, j, values);
        for (int j = 1; j < 6; ++j)
            store_bits(planes, (r * 5 + j - 1) * z + l, bit(load(values + L), j));
        put(codes + r * z + l, load(values));
    }
    BC_LARGE void gather(int r, int l, Y *values) const {
        V prev = load(codes + r * z + l);
        for (int j = 0; j < 6; ++j)
            put(values + j * L, extrinsic(6 * r + j, l, prev, local_sign(r, j, l, prev)));
    }
    BC_LARGE void step(int r) const {
#if BOBCAT_FEC_TU_ISA == 2
        alignas(32) Y values[6 * L];
#else
        static_assert(storage + 6 * L <= 32768);
        Y *values = codes + storage;
#endif
        for (int l = 0; l < z; l += L) {
            gather(r, l, values);
#if BOBCAT_FEC_TU_ISA == 1
            attenuate(r, l, values);
#endif
            reduce(r, l, values);
            commit(r, l, values);
        }
    }
#else
    BC_LARGE void step(int r) const {
        for (int l = 0; l < z; l += L)
            group<false>(r, l, nullptr);
    }
#endif
    inline V posterior(int c, int i) const {
        if (c >= 128)
            return get(hubs + (c - 128) * z, i, z);
        V v = channel(c, i);
        for (int j = neighbors.start[c]; j < neighbors.start[c + 1]; ++j) {
            auto a = neighbors.at[j];
            v = add(v, message(a.edge, (i - a.shift) & (z - 1)));
        }
        return v;
    }
    BC_LARGE bool valid() const {
        for (int r = 0; r < 73; ++r)
            for (int l = 0; l < z; l += L) {
                // A sign word survives calls to posterior without a live vector.
#if BOBCAT_FEC_TU_ISA == 3 && defined(__clang__)
                W parity = 0;
#pragma clang loop unroll(disable)
                for (int e = 6 * r; e < 6 * r + 6; ++e)
                    parity ^= signs(posterior(g.edge[e].col, (l + neighbors.rotation[e]) & (z - 1)));
                if (parity)
#else
                V parity = val(0);
                for (int e = 6 * r; e < 6 * r + 6; ++e)
                    parity ^= posterior(g.edge[e].col, (l + neighbors.rotation[e]) & (z - 1));
                if (negative(parity))
#endif
                    return false;
            }
        return true;
    }
    BC_LARGE bool finish(Gate &gate) const {
        B hard_hub[9 * z / 8];
        hard(hubs, hard_hub, 9 * z);
        B trial[64 * z / 8];
        for (int c = 0; c < 64; ++c)
            for (int l = 0; l < z; l += 64) {
                W x = 0;
                for (int j = 0; j < 64; j += L)
                    x |= signs(posterior(c, l + j)) << j;
                __builtin_memcpy(trial + (c * z + l) / 8, &x, 8);
            }
        return gate.offer(trial) || LeafRepair{g, trial, hard_hub}.run(gate);
    }
    BC_LARGE bool run(Gate &gate) {
        __builtin_memset(codes, 0, storage);
        int it = 0;
        for (int stage = 0; stage <= int(gate.opts.effort); ++stage) {
            bool ready = false;
            int cap = limit(stage) + (stage == 3 ? 32 : 0);
            while (it < cap) {
                ++it;
                // Reduce channel weight only after the common prefix.
                finish_scale = it > limit(3);
                for (int r = 0; r < 73; ++r)
                    step(r);
                if (!(it & 3) && valid()) {
                    ready = true;
                    break;
                }
            }
            gate.stage = gate.opts.verify_cb ? bobcat_effort_t(stage) : gate.opts.effort;
            if ((ready || gate.opts.verify_cb || stage == int(gate.opts.effort)) && finish(gate))
                return true;
            if (ready)
                break;
        }
        return false;
    }
};
// Seven bits per check at Z=512. The first 64 rows each own the low
// seven bits of 512 bytes. For each of the other nine rows, seven
// consecutive high bits at the same lane store its packet. That leaves
// one high bit unused per lane. A common magnitude has one
// of three sign patterns: even parity at two levels, or odd parity at
// the lower level. The other codes denote a single signed correction
// to the weakest socket, or zero. No posterior matrix is materialized.
#if defined(__GNUC__) && !defined(__clang__) &&                                                                \
    (BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4)
#define BC_SMALL __attribute__((noinline, optimize("O2", "no-tree-loop-im", "no-move-loop-invariants")))
#else
#define BC_SMALL BC_LARGE
#endif
#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_FEC_TU_ISA != 3
struct SevenSigns {
    alignas(16) B table[6][16]{};
    // The sign bit selects the sign of a shared correction. Shifting
    // left twice selects a single socket. Bytes congruent to 16 or 48
    // modulo 64 become +64 or -64. Multiples of 64 become zero.
    consteval SevenSigns() {
        for (int j = 0; j < 6; ++j)
            for (int q = 0; q < 16; ++q) {
                bool negative = j == 5 ? __builtin_parity(unsigned(q)) : (q >> j) & 1;
                int single = (q & 7) == j + 1 ? (q & 8 ? 48 : 16) : 0;
                table[j][q] = B(negative ? single - 64 : single ? single : 64);
            }
    }
};
static constexpr SevenSigns polarities{};
#endif
struct SevenLevels {
    int low, peak, odd, single, high;
#if BOBCAT_FEC_TU_ISA == 0 || BOBCAT_FEC_TU_ISA == 3
    alignas(64) Y correction[6][128]{};
#else
    alignas(16) B group[3][16]{};
#endif
    static constexpr int band(int j) { return j < 4 ? 0 : j - 3; }
    consteval int value(int j, int q) const {
        if (q < 32) {
            if ((q & 7) != j + 1)
                return 0;
            int amplitude = q & 16 ? high : single;
            return q & 8 ? -amplitude : amplitude;
        }
        bool negative = j < 5 ? ((q >> j) & 1) : __builtin_parity(unsigned(q & 31)) ^ (q >= 96);
        int amplitude = q >= 96 ? odd : q >= 64 ? peak : low;
        return negative ? -amplitude : amplitude;
    }
    consteval SevenLevels(int a, int b, int c, int d, int e) : low(a), peak(b), odd(c), single(d), high(e) {
#if BOBCAT_FEC_TU_ISA != 0 && BOBCAT_FEC_TU_ISA != 3
        // The upper three bits select the magnitude. Bit four also
        // affects the signs at sockets 4 and 5. The parity socket
        // inverts once more in the highest group.
        for (int t = 0; t < 8; ++t) {
            int v = t < 2 ? (t ? high : single) : t < 4 ? low : t < 6 ? peak : odd;
            group[0][t] = B(v);
            group[1][t] = B(t >= 2 && (t & 1) ? -v : v);
            group[2][t] = B(t >= 2 && ((t & 1) ^ int(t >= 6)) ? -v : v);
        }
#endif
        for (int j = 0; j < 6; ++j)
            for (int q = 0; q < 128; ++q) {
                int v = value(j, q);
                if (v < -127 || v > 127)
                    __builtin_trap();
#if BOBCAT_FEC_TU_ISA == 0 || BOBCAT_FEC_TU_ISA == 3
                // Each AVX-512 word holds entries 64 codes apart.
                int slot = BOBCAT_FEC_TU_ISA == 3 ? (q & 63) * 2 + (q >> 6) : q;
                correction[j][slot] = Y(v);
#else
                // Verify both nibble lookups for every representable packet.
                int m = Y(group[band(j)][q >> 4]);
                int p = Y(polarities.table[j][q & 15] << (q < 32 ? 2 : 0));
                if ((p < 0 ? -m : p > 0 ? m : 0) != v)
                    __builtin_trap();
#endif
            }
    }
};
struct Seven : SparseOps {
    struct Schedule {
        const SevenLevels &main, &finish;
        int clip, gap, extra, first, peak, change, cut, odd, gate, scale, order;
    };
    static constexpr int z = 512, storage = 64 * z;
    static_assert(storage == 32768 && 9 * 7 <= 64);
    static constexpr SevenLevels gentle{10, 52, 14, 8, 40}, sharp{12, 104, 16, 8, 56};
    static constexpr SevenLevels steady{16, 56, 18, 12, 40}, moderate{20, 52, 16, 12, 48};
    static constexpr SevenLevels mixed{10, 52, 10, 10, 40}, strong_mix{12, 104, 16, 10, 56};
    static constexpr Schedule regular = {gentle, sharp, 48, 17, 18, 5, 31, 28, 2, 9, 20, 8, 0};
    static constexpr Schedule heavier = {steady, moderate, 56, 21, 22, 8, 36, 30, 4, 9, 26, 10, 0};
    static constexpr Schedule plans[] = {regular,
                                         heavier,
                                         {regular.main, regular.finish, 48, 17, 18, 5, 31, 44, 2, 9, 20, 8, 1},
                                         {heavier.main, heavier.finish, 32, 21, 22, 8, 36, 36, 4, 9, 26, 8, 0},
                                         {mixed, strong_mix, 62, 19, 22, 7, 31, 30, 2, 9, 20, 8, 2}};
    // The milder peak keeps a single large check from fixing all
    // adjacent signs before the longer full-channel pass converges.
    static constexpr SevenLevels wide{10, 30, 22, 10, 40}, narrow{10, 29, 20, 10, 40},
        varied{10, 30, 22, 11, 40};
    static constexpr Schedule weak[] = {{wide, sharp, 60, 17, 18, 6, 28, 96, 2, 9, 20, 8, 0},
                                        {narrow, sharp, 60, 17, 18, 6, 28, 124, 2, 9, 20, 8, 2},
                                        {varied, sharp, 64, 17, 18, 6, 28, 140, 2, 9, 20, 8, 1},
                                        {wide, sharp, 60, 17, 18, 6, 28, 144, 2, 9, 20, 8, 3}};
    const Graph &g;
    Channel y;
    Y *packets;
    const Schedule &s;
    bool second = false, transition = false;
    int current = 0;
    Seven(const Graph &graph, Channel source, B *buf, const Schedule &t)
        : g(graph), y(source), packets(reinterpret_cast<Y *>(buf)), s(t) {}

    // Each hidden column has at most 15 neighbors. Sum their signed
    // bytes in words and clamp once, after all cancellation.
    struct HubSum {
#if BOBCAT_FEC_TU_ISA == 0
        S total;
        inline void inc(V x) { total = S(total + x); }
        inline V limit() const { return hi(-127, lo(127, total)); }
#elif BOBCAT_FEC_TU_ISA == 4
        int16x8_t first, last;
        inline void inc(V x) {
            first = vaddw_s8(first, vget_low_s8((int8x16_t)x));
            last = vaddw_high_s8(last, (int8x16_t)x);
        }
        inline V limit() const {
            auto bytes = vqmovn_high_s16(vqmovn_s16(first), last);
            return hi(val(-127), (V)bytes);
        }
#else
        using H = Lane<S>;
        using Half = H::V;
        Half even, odd;
        inline void inc(V x) {
            even += Half(U(x) << 8) >> 8;
            odd += Half(x) >> 8;
        }
        BC_INLINE V pack_words(Half a, Half b) { return V((U(a) & 255) | (U(b) << 8)); }
        inline V limit() const {
            const auto clip = [](Half x) { return H::lo(H::hi(x, H::val(-127)), H::val(127)); };
            return pack_words(clip(even), clip(odd));
        }
#endif
    };
    static_assert(sizeof(HubSum) == 2 * L);
#if BOBCAT_FEC_TU_ISA == 3
    // A word contains two signed corrections for codes 64 apart. Select
    // the requested byte before sign extension in each of the two lanes.
    BC_INLINE HubSum words(const SevenLevels &w, int j, V q) {
        const Y *table = w.correction[j];
        const auto a = _mm512_load_si512(table), b = _mm512_load_si512(table + 64);
        const auto pick = [&](const __m512i index) __attribute__((always_inline)) {
            auto u = _mm512_permutex2var_epi16(a, index, b);
            const auto lower = _mm512_testn_epi16_mask(index, _mm512_set1_epi16(64));
            return (HubSum::Half)_mm512_srai_epi16(_mm512_mask_slli_epi16(u, lower, u, 8), 8);
        };
        return {pick((__m512i)q), pick(_mm512_srli_epi16((__m512i)q, 8))};
    }
#endif
    inline int rank(int r) const {
        if (s.order == 1)
            return 72 - r;
        if (s.order == 2)
            return r >= 64 ? r - 64 : 9 + ((r * 55) & 63);
        return r;
    }
    inline int row(int i) const {
        if (!second)
            return s.order == 3 ? 72 - i : i;
        if (s.order == 1)
            return 72 - i;
        if (s.order == 2)
            return i < 9 ? i + 64 : ((i - 9) * 7 & 63);
        return i;
    }
#if BOBCAT_FEC_TU_ISA == 3 && defined(__clang__)
    inline __attribute__((always_inline))
#else
    BC_SMALL
#endif
    V gather(int r, int i) const {
        const Y *p = packets + 7 * (72 - r) * z;
        V v = val(0);
        if (i <= z - L) {
            for (int j = 0; j < 7; ++j)
                v |= sign(load(p + j * z + i)) & val(1 << j);
        } else {
            for (int j = 0; j < 7; ++j)
                v |= sign(get(p + j * z, i, z)) & val(1 << j);
        }
        return v;
    }
    inline V code(int r, int i) const {
        if (r < 64)
            return get(packets + r * z, i, z) & val(127);
        return gather(r, i);
    }
    inline void store(int r, int l, V v) const {
        if (r < 64) {
            Y *p = packets + r * z + l;
            put(p, (load(p) & val(128)) | v);
        } else {
            Y *p = packets + 7 * (72 - r) * z + l;
            for (int j = 0; j < 7; ++j)
                put(p + j * z, (load(p + j * z) & val(127)) | (bit(v, j) & val(128)));
        }
    }
#if BOBCAT_FEC_TU_ISA == 3 && defined(__clang__)
    __attribute__((always_inline))
#endif
    inline V contribution(int e, int i) const {
        return correction(levels(e / 6), e % 6, code(e / 6, i));
    }
    inline const SevenLevels &levels(int r) const {
        return second && (!transition || rank(r) < current) ? s.finish : s.main;
    }
    BC_INLINE V correction(const SevenLevels &w, int j, V q) {
#if BOBCAT_FEC_TU_ISA == 3
        const auto t = words(w, j, q);
        return HubSum::pack_words(t.even, t.odd);
#elif BOBCAT_FEC_TU_ISA == 0
        return w.correction[j][q];
#else
        V m = lut(shr(q, 4), w.group[SevenLevels::band(j)]);
        V p = lut(q & val(15), polarities.table[j]);
        p = choose(mask(q < val(32)), shl(p, 2), p);
#if BOBCAT_FEC_TU_ISA == 1
        return (V)_mm_sign_epi8((__m128i)m, (__m128i)p);
#elif BOBCAT_FEC_TU_ISA == 2
        return (V)_mm256_sign_epi8((__m256i)m, (__m256i)p);
#else
        return flip(m, sign(p)) & ~equal(p, val(0));
#endif
#endif
    }
    inline V channel(int c, int i) const {
        auto v = hi(val(-s.clip), lo(sample(y, c * z, i, z), val(s.clip)));
        if (!second)
            return v;
        auto a = mag(v);
        V u;
        if (s.scale == 8)
            u = shr(a + val(2), 2);
        else {
            // Round 5*a/16 with a nonnegative byte intermediate.
            u = shr(a, 4) * Y(5) + shr((a & val(15)) * Y(5) + val(8), 4);
        }
        return flip(u, sign(v));
    }
    BC_SMALL V sum(int c, int i) const {
        int begin = neighbors.start[c], end = neighbors.start[c + 1];
        if (c < 128) {
            V v = channel(c, i);
            for (int k = begin; k < end; ++k) {
                const auto peer = neighbors.at[k];
                v = add(v, contribution(peer.edge, (i - peer.shift) & 511));
            }
            return v;
        }
        HubSum x{};
        for (int k = begin; k < end; ++k) {
            const auto peer = neighbors.at[k];
            x.inc(contribution(peer.edge, (i - peer.shift) & 511));
        }
        return x.limit();
    }
    inline __attribute__((always_inline)) V symbol(const Minima &h) const {
        V odd = parity(h.s);
        V low = clipped(adjust(h.a, h.b, s.gap), shr(clipped(val(s.extra), h.c - h.a), 3));
        V high = adjust(h.b, h.c, s.gap);
        V strong = second ? mask(low >= val(s.gate)) : mask(high >= val(s.peak));
        V take = second ? mask(low >= val(s.cut)) : mask(low >= val(s.first));
        V alternate = second ? mask(low >= val(s.odd)) & ~strong
                             : mask(low >= val(s.main.odd / 2 + (s.first - s.main.low / 2))) &
                                   mask(high < val(s.main.high));
        V group = choose(odd, val(96), choose(strong, val(64), val(32)));
        V common = group | ((h.s ^ odd) & val(31));
        V chosen = val(0);
        for (int j = 0; j < 6; ++j)
            chosen |= equal(h.index, val(j)) & bit(h.s, j);
        V one = (h.index + val(1)) | ((chosen ^ odd) & val(8)) |
                (mask(high >= val(second ? s.finish.high == 48 ? 24 : 12 : (s.main.single + s.main.high) / 2)) &
                 val(16));
        return choose(choose(odd, alternate, take), common, one & mask(high >= val(s.main.single / 2)));
    }
    template <bool hub>
    __attribute__((noinline)) void column(Y *__restrict out, HubSum *__restrict acc, int c, int e) const {
        const int shift = neighbors.rotation[e];
        if constexpr (hub)
            __builtin_memset(acc, 0, 2 * z);
        else
            for (int l = 0; l < z; l += L)
                put(out + l, channel(c, (l + shift) & 511));
        // Traverse each contributing row once in check coordinates. Keep
        // the transmitted column's channel-first saturation order.
        for (int t = neighbors.start[c]; t < neighbors.start[c + 1]; ++t) {
            const auto peer = neighbors.at[t];
            if (peer.edge == e)
                continue;
            const int offset = (shift - peer.shift) & 511;
            const int r = peer.edge / 6, j = peer.edge % 6;
            const auto &w = levels(r);
            const auto apply = [&](int l, V q) __attribute__((always_inline)) {
                if constexpr (hub) {
#if BOBCAT_FEC_TU_ISA == 3
                    const auto d = words(w, j, q);
                    acc[l / L].even += d.even;
                    acc[l / L].odd += d.odd;
#else
                    acc[l / L].inc(correction(w, j, q));
#endif
                } else {
                    put(out + l, add(load(out + l), correction(w, j, q)));
                }
            };
            if (r < 64) {
                const Y *p = packets + r * z;
                for (int l = 0; l < z; l += L)
                    apply(l, get(p, (l + offset) & 511, z) & val(127));
            } else {
                for (int l = 0; l < z; l += L)
                    apply(l, gather(r, (l + offset) & 511));
            }
        }
        if constexpr (hub)
            for (int l = 0; l < z; l += L)
                put(out + l, acc[l / L].limit());
    }
    BC_SMALL void write_all(const Y (*values)[z], int r) const {
        for (int l = 0; l < z; l += L) {
            Minima h;
            for (int j = 0; j < 6; ++j)
                h.absorb(load(values[j] + l), j, val(0));
            store(r, l, symbol(h));
        }
    }
    BC_SMALL void step(int r) const {
        // The graph builder requires distinct columns at a check. Its
        // six extrinsic streams are independent of this row's packet.
        // Stores preserve the other packets sharing the same bytes.
        alignas(64) HubSum acc[z / L];
        alignas(64) Y values[6][z];
        for (int j = 0; j < 6; ++j) {
            const int e = r * 6 + j, c = g.edge[e].col;
            if (c < 128)
                column<false>(values[j], nullptr, c, e);
            else
                column<true>(values[j], acc, c, e);
        }
        write_all(values, r);
    }
    BC_SMALL bool valid() const {
        for (int r = 0; r < 73; ++r)
            for (int l = 0; l < z; l += L) {
                W parity = 0;
#if BOBCAT_FEC_TU_ISA == 3 && defined(__clang__)
#pragma clang loop unroll(disable)
#endif
                for (int e = r * 6; e < 6 * r + 6; ++e)
                    parity ^= signs(sum(g.edge[e].col, (l + neighbors.rotation[e]) & 511));
                if (parity)
                    return false;
            }
        return true;
    }
    BC_SMALL void pack(B *p, int first, int count) const {
        for (int c = first; c < first + count; ++c)
            for (int l = 0; l < z; l += 64) {
                W word = 0;
                for (int j = 0; j < 64; j += L)
                    word |= signs(sum(c, l + j)) << j;
                __builtin_memcpy(p + ((c - first) * z + l) / 8, &word, 8);
            }
    }
    BC_SMALL bool finish(Gate &gate, bool ready = true, bool final_pass = true) const {
        B trial[4096], hub[576];
        pack(trial, 0, 64);
        if ((gate.opts.verify_cb || ready) && gate.offer(trial))
            return true;
        pack(hub, 128, 9);
        // Parity column 64+c needs only rows c and c+1. Pack the
        // last one before retiring the high bits that encode row 64.
        // The remaining 63 columns use only the low seven bits.
        auto word = reinterpret_cast<B *>(packets);
        B last[64];
        pack(last, 127, 1);
        for (int c = 0; c < 63; ++c) {
            B row[64];
            pack(row, 64 + c, 1);
            __builtin_memcpy(word + 64 * c, row, 64);
        }
        __builtin_memcpy(word + 63 * 64, last, 64);
        __builtin_memcpy(word + 4096, word, 4096);
        __builtin_memcpy(word, trial, 4096);
        __builtin_memcpy(word + 8192, hub, 576);
        if (gate.opts.verify_cb)
            return LeafRepair{g, trial, hub}.run(gate) || LocalErasure{g, y, word}.run(gate);
        if (LocalErasure{g, y, word}.run(gate))
            return true;
        if (LeafRepair{g, word, word + 8192, word}.run(gate))
            return true;
        return final_pass && gate.offer(trial);
    }
    BC_SMALL bool run(Gate &gate, bool final_pass = false) {
        __builtin_memset(packets, 0, storage);
        bool ready = false;
        for (int t = 1; t <= s.change + 48; ++t) {
            transition = t == s.change;
            second = t >= s.change;
            for (current = 0; current < 73; ++current)
                step(row(current));
            transition = false;
            if (!(t & 3) && valid()) {
                ready = true;
                break;
            }
        }
        if (!gate.opts.verify_cb) {
            gate.stage = gate.opts.effort;
            if (!ready && ((s.change + 48) & 3))
                ready = valid();
        }
        return finish(gate, ready, final_pass);
    }
    BC_KERNEL bool search(const Graph &g, Channel y, B *buf, Gate &gate) {
        // Early channel attenuation prevents overconfident messages
        // from becoming stationary on strong frames. When the input
        // is weak, keep the full channel weight through convergence.
        gate.stage = gate.opts.verify_cb ? BOBCAT_EFFORT_ULTRA_FAST : gate.opts.effort;
        int level = 0;
        if (!y.soft)
            level = 65536 * 32;
        else {
#if BOBCAT_FEC_TU_ISA == 3
            auto sum = _mm512_setzero_si512();
            for (int i = 0; i < 65536; i += L) {
                V v = mag(hi(load(y.soft + i), val(-127)));
                sum = _mm512_add_epi64(sum, _mm512_sad_epu8((__m512i)v, _mm512_setzero_si512()));
            }
            level = int(_mm512_reduce_add_epi64(sum));
#elif BOBCAT_FEC_TU_ISA == 2
            auto sum = _mm256_setzero_si256();
            for (int i = 0; i < 65536; i += L) {
                V v = mag(hi(load(y.soft + i), val(-127)));
                sum = _mm256_add_epi64(sum, _mm256_sad_epu8((__m256i)v, _mm256_setzero_si256()));
            }
            auto pair = _mm_add_epi64(_mm256_castsi256_si128(sum), _mm256_extracti128_si256(sum, 1));
            level = _mm_cvtsi128_si32(_mm_add_epi64(pair, _mm_srli_si128(pair, 8)));
#elif BOBCAT_FEC_TU_ISA == 4
            auto sum = vdupq_n_u32(0);
            for (int i = 0; i < 65536; i += L) {
                V v = mag(hi(load(y.soft + i), val(-127)));
                sum = vpadalq_u16(sum, vpaddlq_u8((uint8x16_t)v));
            }
            level = int(vaddvq_u32(sum));
#else
            for (int i = 0; i < 65536; ++i)
                level += __builtin_abs(y.raw(i));
#endif
        }
        if (level >= 65536 * 24 + 32768) {
            Schedule first = regular;
            first.change = level >= 65536 * 30           ? 4
                           : level >= 65536 * 26 + 32768 ? 6
                           : level >= 65536 * 25         ? 9
                                                         : 12;
            if (Seven(g, y, buf, first).run(gate))
                return true;
            first.order = 3;
            first.change = first.change < 9 ? first.change + 3 : first.change - 2;
            if (Seven(g, y, buf, first).run(gate))
                return true;
            Schedule next = heavier;
            next.change = level >= 65536 * 30 ? 5 : level >= 65536 * 26 ? 8 : 14;
            if (Seven(g, y, buf, next).run(gate))
                return true;
        }
        const int effort = int(gate.opts.effort);
        const bool strong = level >= 65536 * 23 + 32768;
        if (strong) {
            const int total = effort == BOBCAT_EFFORT_DEEP ? 5 : 1 + effort;
            for (int i = 0; i < total; ++i) {
                if (gate.opts.verify_cb)
                    gate.stage = bobcat_effort_t(i < 3 ? i : 3);
                if (Seven(g, y, buf, plans[i]).run(gate, effort != BOBCAT_EFFORT_DEEP && i + 1 == total))
                    return true;
            }
            if (effort != BOBCAT_EFFORT_DEEP)
                return false;
        }
        // At high magnitudes the alternate alphabet is a DEEP retry.
        // Otherwise the four traversals are the shared effort prefixes.
        for (int i = 0; i <= effort; ++i) {
            if (!strong && gate.opts.verify_cb)
                gate.stage = bobcat_effort_t(i);
            Schedule pass = weak[i];
            if (!i) {
                if (level >= 65536 * 23)
                    pass.change = 40;
                else if (level >= 65536 * 22 + 49152)
                    pass.change = 56;
                else if (level >= 65536 * 22 + 32768)
                    pass.change = 76;
            }
            if (Seven(g, y, buf, pass).run(gate, i == effort))
                return true;
        }
        return false;
    }
};
#undef BC_SMALL
#undef BC_LARGE
} // namespace native_search
