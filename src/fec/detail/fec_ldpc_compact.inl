// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#include "fec_ldpc_compact_ops.inl"
namespace native_search {
// The smallest incoming edge gets the second magnitude. Every other
// edge gets the first. Store the exact quantized values used in the
// posterior update so a later subtraction removes the same contribution.
struct Projection : CompactOps {
    struct Result {
        V code, value;
    };
    alignas(16) static constexpr B lower[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                                16, 18, 20, 22, 24, 26, 28, 30, 32, 34, 36, 40, 44, 48, 52, 56};
    alignas(16) static constexpr B upper[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 13, 17, 22, 30, 41, 56};
    struct alignas(64) Table {
        uint16_t pair[64];
        B code[64];
    };
    template <bool High> static consteval Table levels() {
        Table out{};
        auto a = High ? upper : lower;
        for (int i = 0; i < 64; ++i) {
            int j = 0;
            while (j + 1 < (High ? 16 : 32) && 2 * i >= a[j] + a[j + 1])
                ++j;
            out.code[i] = B(j);
            out.pair[i] = uint16_t(j + (a[j] << 8));
        }
        return out;
    }
    BC_INLINE V expand(V nibble, V top) { return choose(top, lut(nibble, lower + 16), nibble); }
    template <bool High> BC_INLINE Result quant(V v) {
        static constexpr auto t = levels<High>();
        auto x = lo(v, val(63));
#if BOBCAT_FEC_TU_ISA == 3
        // Use both halves of a 64-entry word table, twice per pair of
        // adjacent bytes. Each word contains both index and reconstruction.
        auto a = _mm512_load_si512(t.pair), b = _mm512_load_si512(t.pair + 32);
        auto even = _mm512_permutex2var_epi16(a, (__m512i)x, b);
        auto odd = _mm512_permutex2var_epi16(a, _mm512_srli_epi16((__m512i)x, 8), b);
        auto m = _mm512_set1_epi16(255);
        return {(V)_mm512_or_si512(_mm512_and_si512(m, even), _mm512_slli_epi16(odd, 8)),
                (V)_mm512_or_si512(_mm512_andnot_si512(m, odd), _mm512_srli_epi16(even, 8))};
#elif BOBCAT_FEC_TU_ISA == 4
        auto idx = (V)vqtbl4q_u8(vld1q_u8_x4(t.code), (uint8x16_t)x);
        if constexpr (High)
            return {idx, lut(idx, upper)};
        return {idx, expand(idx & val(15), bit(idx, 4))};
#else
        auto low = x & val(15);
        auto u = choose(bit(x, 4), lut(low, t.code + 16), lut(low, t.code));
        auto w = choose(bit(x, 4), lut(low, t.code + 48), lut(low, t.code + 32));
        auto idx = choose(bit(x, 5), w, u);
        if constexpr (High)
            return {idx, lut(idx, upper)};
        return {idx, expand(idx & val(15), bit(idx, 4))};
#endif
    }
    BC_INLINE V parity(V x) {
        x ^= shr(x, 4);
        x ^= shr(x, 2);
        x ^= shr(x, 1);
        return bit(x, 0);
    }
    struct Packet {
        V s, t, i, a, b;
        inline V negative_at(int j) const { return bit(j < 8 ? s : t, j & 7); }
        inline V at(int j, int cap = 56) const {
            return flip(lo(choose(equal(i, val(j)), b, a), val(cap)), negative_at(j));
        }
    };
    struct Minima {
        V s = val(0), t = val(0), index = val(0), a = val(127), b = val(127), c = val(127);
        inline void absorb(V x, int j, V changed) {
            (j < 8 ? s : t) |= sign(x) & val(1 << (j & 7));
            V u = mag(x);
            V w = u - (changed & shr(u, 1));
            index = choose(mask(w < a), val(j), index);
            V m = hi(a, w);
            c = lo(c, hi(m, b));
            b = lo(b, m);
            a = lo(a, w);
        }
    };
    BC_INLINE V adjust(V x, V y, int gap) { return clipped(x, shr(clipped(val(gap), y - x), 2)); }
};

#if defined(__GNUC__) && !defined(__clang__)
#define BC_COMPACT __attribute__((noinline, optimize("no-tree-loop-im", "no-move-loop-invariants")))
#else
#define BC_COMPACT __attribute__((noinline))
#endif
struct Compact : Projection {
    int retry = 0;
    inline V channel(V raw) const {
        if (!retry)
            return obs(raw);
        V a = hi(raw, val(-127));
        V v = shr(lo(mag(a), val(120)) + val(2), 2);
        if (retry == 2)
            v -= shr(v + val(2), 2);
        return flip(lo(v, val(28)), sign(raw));
    }
    const LowMap &g;
    Channel y;
    B *buf;
    Y *post;
    int z, total;
    Compact(const LowMap &m, Channel source, B *start)
        : g(m), y(source), buf(start), post(reinterpret_cast<Y *>(start + m.bytes)), z(m.Z),
          total(m.rows() * m.Z) {}
    inline int degree(int r) const { return g.start[r + 1] - g.start[r]; }
    // Six-way checks take 18 bits. For the other rates use 15 or 17
    // bits for four or five edges, and 26 bits for up to thirteen.
    inline __attribute__((always_inline)) Packet packet(int r, int l) const {
        int at = r * z + l;
        V v = load(reinterpret_cast<const Y *>(buf) + at);
        V a = val(0), b = val(0), i = val(0), top;
        if (g.K == 16) {
            int n = degree(r);
            const B *side = buf + total + g.plane[r];
            for (int j = 0; j < n; ++j)
                a |= bits(side, l + j * z) & val(1 << j);
            for (int j = 0; j < n - 2; ++j)
                i |= bits(side, l + (n + j) * z) & val(1 << j);
            top = bits(side, l + (2 * n - 2) * z);
        } else {
            const Y *p = reinterpret_cast<const Y *>(buf) + total;
            auto h = load(p + at);
            if (g.K == 48) {
                V w = load(p + total + at);
                a = h;
                b = w & val(31);
                i = shr(w, 5) | (bits(buf + 3 * total, at) & val(8));
            } else {
                a = h & val(63);
                i = shr(h, 6) | (bits(buf + 2 * total, at) & val(4));
            }
            top = bits(buf + (g.K == 48 ? 3 : 2) * total, at + total);
        }
        V m = expand(v & val(15), top);
        return {a, b, i, m, hi(m, lut(shr(v, 4), upper))};
    }
    inline __attribute__((always_inline)) Packet send(int r, int l, V s, V t, V i, V low, V high) const {
        auto a = quant<false>(low), b = quant<true>(high);
        int at = r * z + l;
        put(reinterpret_cast<Y *>(buf) + at, (a.code & val(15)) | shl(b.code, 4));
        if (g.K == 16) {
            int n = degree(r);
            B *side = buf + total + g.plane[r];
            for (int j = 0; j < n; ++j)
                store_bits(side, l + j * z, bit(s, j));
            for (int j = 0; j < n - 2; ++j)
                store_bits(side, l + (n + j) * z, bit(i, j));
            store_bits(side, l + (2 * n - 2) * z, bit(a.code, 4));
        } else {
            Y *p = reinterpret_cast<Y *>(buf) + total;
            if (g.K == 48) {
                put(p + at, s);
                put(p + total + at, t | shl(i, 5));
                store_bits(buf + 3 * total, at, bit(i, 3));
            } else {
                put(p + at, (s & val(63)) | shl(i, 6));
                store_bits(buf + 2 * total, at, bit(i, 2));
            }
            store_bits(buf + (g.K == 48 ? 3 : 2) * total, at + total, bit(a.code, 4));
        }
        return {s, t, i, a.value, hi(a.value, b.value)};
    }
    inline __attribute__((always_inline)) V peer(int e, int l) const {
        int row;
        if (g.K == 64)
            row = e / 6;
        else {
            row = 0;
            while (g.start[row + 1] <= e)
                ++row;
        }
        return packet(row, l).at(e - g.start[row]);
    }
    inline __attribute__((always_inline)) V input(const LowTap &t, int l, int j, const Packet &prev) const {
        int u = (l + t.shift) & (z - 1);
        if (t.slot == 255)
            return obs(sample(y, t.col * z, u, z)) + peer(t.peer, l);
        auto *p = post + t.slot * z;
        V base = get(p, u, z);
        if (t.limit)
            return base - prev.at(j, t.limit);
        Sum hub{base, get(p + g.H * z, u, z)};
        hub.inc(-prev.at(j));
        return hub.limit();
    }
    inline void change(const LowTap &t, int l, int j, const Packet &prev, const Packet &next) const {
        if (t.slot == 255)
            return;
        int u = (l + t.shift) & (z - 1);
        Y *p = post + t.slot * z;
        if (t.limit) {
            auto v = get(p, u, z) - prev.at(j, t.limit);
            set(p, u, z, v + next.at(j, t.limit));
        } else {
            Sum hub{get(p, u, z), get(p + g.H * z, u, z)};
            hub.inc(next.at(j) - prev.at(j));
            set(p, u, z, hub.a);
            set(p + g.H * z, u, z, hub.b);
        }
    }
    inline Packet project(int r, int l, int count, V last, V damp, const Minima &h) const {
        auto odd = parity(h.s ^ h.t);
        const int gap = retry ? (retry == 1 ? 6 : 5) : g.K == 16 ? 10 : g.K == 48 ? 12 : 11;
        const int extra = retry ? (retry == 1 ? 6 : 10) : g.K == 48 ? 12 : 11;
        V low = clipped(adjust(h.a, h.b, gap), shr(clipped(val(extra), h.c - h.a), 3));
        low -= (damp & (odd ^ last)) & shr(low, 1);
#if BOBCAT_FEC_TU_ISA == 3 && defined(__clang__)
        // Both bounds come from the immutable graph. Derive the masks
        // here so Clang need not keep them live through the packet loop.
        count = degree(r);
#endif
        V s = (h.s ^ odd) & val(count < 8 ? (1 << count) - 1 : 255);
        V t = (h.t ^ odd) & val(count > 8 ? (1 << (count - 8)) - 1 : 0);
        return send(r, l, s, t, h.index, low, adjust(h.b, h.c, gap));
    }
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    // Remove, gather, reduce and restore one lane group. Every socket
    // in a row addresses a distinct column, so no partially updated
    // value can be read through another socket of this check.
    template <bool Remove> BC_COMPACT void apply(int r, int l, Y *values) const {
        const auto tap = g.edge + g.start[r];
        auto v = packet(r, l);
        for (int j = 0; j < degree(r); ++j) {
            const auto &t = tap[j];
            int u = (l + t.shift) & (z - 1);
            if (t.slot == 255)
                continue;
            auto *p = post + t.slot * z;
            auto m = v.at(j, t.limit ? t.limit : 56);
            if constexpr (Remove)
                m = -m;
            // Each column occurs once. Save the extrinsic before it is
            // wrapped back into the posteriors, avoiding a separate gather.
            if (t.limit) {
                V x = get(p, u, z) + m;
                set(p, u, z, x);
                if constexpr (Remove)
                    put(values + j * L, x);
            } else {
                Sum hub{get(p, u, z), get(p + g.H * z, u, z)};
                hub.inc(m);
                set(p, u, z, hub.a);
                set(p + g.H * z, u, z, hub.b);
                if constexpr (Remove)
                    put(values + j * L, hub.limit());
            }
        }
    }
    // Only the 16384 graph has implicit degree-two columns. Keep its
    // peer-packet lookup separate so the current packet is no longer live.
    BC_COMPACT void implicit(int r, int l, Y *values) const {
        const auto *tap = g.edge + g.start[r];
        for (int j = 0; j < degree(r); ++j) {
            const auto &t = tap[j];
            if (t.slot == 255) {
                int u = (l + t.shift) & (z - 1);
                put(values + j * L, obs(sample(y, t.col * z, u, z)) + peer(t.peer, l));
            }
        }
    }
    BC_COMPACT void attenuate(int r, int l, Y *values) const {
        auto prev = packet(r, l);
        auto last = parity(prev.s ^ prev.t);
        auto damp = ~equal(prev.a, val(0));
        put(values + degree(r) * L, last);
        put(values + (degree(r) + 1) * L, damp);
        for (int j = 0; j < degree(r); ++j) {
            auto x = load(values + j * L);
            auto changed = damp & (sign(x) ^ prev.negative_at(j) ^ last);
            put(values + j * L, x - flip(changed & shr(mag(x), 1), sign(x)));
        }
    }
    BC_COMPACT void reduce(int r, int l, Y *values) const {
        int count = degree(r);
        Minima h;
        for (int j = 0; j < count; ++j)
            h.absorb(load(values + j * L), j, val(0));
        V last = val(0), damp = val(0);
        if (!retry && !(count & 1)) {
            last = load(values + count * L);
            damp = load(values + (count + 1) * L);
        }
        project(r, l, count, last, damp, h);
    }
    BC_COMPACT void step(int r) const {
        auto values = reinterpret_cast<Y *>(buf + g.storage());
        for (int l = 0; l < z; l += L) {
            apply<true>(r, l, values);
            if (g.K != 32)
                implicit(r, l, values);
            if (!retry && degree(r) % 2 == 0)
                attenuate(r, l, values);
            reduce(r, l, values);
            apply<false>(r, l, values);
        }
    }
#else
    BC_COMPACT void step(int r) const {
        int count = degree(r);
        auto tap = g.edge + g.start[r];
        for (int l = 0; l < z; l += L) {
            auto prev = packet(r, l);
            auto last = parity(prev.s ^ prev.t);
            V damp = !retry && count % 2 == 0 ? ~equal(prev.a, val(0)) : val(0);
            Minima h;
            for (int j = 0; j < count; ++j) {
                V x = input(tap[j], l, j, prev);
                h.absorb(x, j, damp & (sign(x) ^ prev.negative_at(j) ^ last));
            }
            auto next = project(r, l, count, last, damp, h);
            for (int j = 0; j < count; ++j)
                change(tap[j], l, j, prev, next);
        }
    }
#endif
    inline __attribute__((always_inline)) V posterior(int e, int l) const {
        auto &t = g.edge[e];
        int u = (l + t.shift) & (z - 1);
        if (t.slot == 255) {
            auto x = obs(sample(y, t.col * z, u, z)) + peer(t.peer, l);
            return add(x, peer(e, l));
        }
        auto *p = post + t.slot * z;
        V v = get(p, u, z);
        if (t.limit)
            return v;
        return Sum{v, get(p + g.H * z, u, z)}.limit();
    }
    BC_COMPACT bool valid() const {
        for (int r = 0; r < g.rows(); ++r) {
            for (int l = 0; l < z; l += L) {
                V parity = val(0);
                for (int e = g.start[r]; e < g.start[r + 1]; ++e)
                    parity ^= posterior(e, l);
                if (negative(parity))
                    return false;
            }
        }
        return true;
    }
    BC_COMPACT void read_column(int e, Y *temp) const {
        for (int l = 0; l < z; l += L)
            set(temp, (l + g.edge[e].shift) & (z - 1), z, posterior(e, l));
    }
    BC_COMPACT B *message(B *trial = nullptr) const {
        // At the terminal boundary the hub sums can be overwritten.
        // A preliminary proposal needs a separate output stripe.
        if (g.K == 32)
            trial = buf + 22528;
        else if (!trial)
            trial = reinterpret_cast<B *>(post + (g.posts - g.H) * z);
        Y temp[256]{};
        for (int c = 0; c < g.K; ++c) {
            int e = g.first[c];
            const auto &t = g.edge[e];
            const Y *p;
            if (t.slot == 255) {
                read_column(e, temp);
                p = temp;
            } else
                p = post + t.slot * z;
            hard(p, trial + c * (z / 8), z);
        }
        return trial;
    }
    // At 8192 a small unsatisfied syndrome can persist even once every
    // subsequent update reproduces the same hard decision. The systematic
    // part of a sparse right inverse provides one further verified trial.
    BC_COMPACT bool complete(B *trial, Gate &gate) const {
        int count = 0;
        for (int r = 0; r < g.rows(); ++r) {
            auto &path = completion[r];
            for (int l = 0; l < 128; l += L) {
                V parity = val(0);
                for (int e = 6 * r; e < 6 * r + 6; ++e)
                    parity ^= posterior(e, l);
                W mask = signs(parity);
                while (mask) {
                    if (++count > 24)
                        return false;
                    int i = l + wire::formula::ctz64_wire(mask);
                    mask &= mask - 1;
                    for (int j = 0; j < path.count; ++j) {
                        int pos = path.position[j];
                        int bit = (pos & ~127) | ((pos + i) & 127);
                        trial[bit / 8] ^= B(1 << (bit % 8));
                    }
                }
            }
        }
        return count && gate.offer(trial);
    }
    BC_COMPACT bool run(Gate &gate) const {
        __builtin_memset(buf, 0, g.storage());
        for (int c = 0; c < g.K + g.P; ++c) {
            auto t = g.edge[g.first[c]];
            if (t.slot != 255)
                for (int l = 0; l < z; l += L)
                    put(post + t.slot * z + l, channel(sample(y, c * z, l, z)));
        }
        constexpr int stop[4] = {44, 76, 112, 144};
        int it = 0;
        for (int stage = retry ? 3 : 0; stage <= int(gate.opts.effort); ++stage) {
            bool ready = false;
            while (it < stop[stage]) {
                ++it;
                for (int r = 0; r < g.rows(); ++r)
                    step(r);
                if (!(it & 3) && valid()) {
                    ready = true;
                    break;
                }
            }
            const bool final_pass = (stage == int(gate.opts.effort)) &&
                                    (g.K != 32 || gate.opts.effort != BOBCAT_EFFORT_DEEP || retry == 2);
            bool last = ready || final_pass;
            if (last || gate.opts.verify_cb) {
                gate.stage = gate.opts.verify_cb ? bobcat_effort_t(stage) : gate.opts.effort;
                B temporary[1536];
                auto trial = message((ready || stage == int(gate.opts.effort)) ? nullptr : temporary);
                if (gate.offer(trial))
                    return true;
                if (g.K == 32 && gate.opts.verify_cb && complete(trial, gate))
                    return true;
            }
            if (ready)
                break;
        }
        return false;
    }
};

BC_KERNEL bool low8192(Channel y, B *buf, Gate &gate) {
    gate.exact = buf + 24576;
    y.pack(0, 8192, buf);
    ldpc::encode(ldpc::bank[5], 8192, 4096, buf, buf + 1024);
    if (!__builtin_memcmp(buf, buf + 1024, 1024) && gate.offer(buf))
        return true;
    Compact decoder(small_low, y, buf);
    if (decoder.run(gate))
        return true;
    if (gate.opts.effort != BOBCAT_EFFORT_DEEP)
        return false;
    // A fresh scale can escape a stationary set of unsatisfied checks.
    // Restore the observations and clear all messages before each pass.
    for (int i = 1; i <= 2; ++i) {
        decoder.retry = i;
        if (decoder.run(gate))
            return true;
    }
    return false;
}
#undef BC_COMPACT
} // namespace native_search
