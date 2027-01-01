// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
struct DualOsd {
    Checks H[kMaxN], basis[80], coeff[80], sy, pin_piv_mask;
    u16 order[kMaxN], freepos[kMaxN], pivot[80], counts[130], value[10][256];
    u8 hard[kMaxN], weight[kMaxN], is_pinned[kMaxN];
    struct Item { int d; Checks mask; int16_t a, b, c, e; };
    Item list[64];
    int used, limit, n_free;

    __attribute__((noinline)) void put(Item x) noexcept {
        if (used == limit && list[limit - 1].d <= x.d) return;
        int j = (used < limit) ? used++ : (limit - 1);
        while (j && list[j - 1].d > x.d) { list[j] = list[j - 1]; --j; }
        list[j] = x;
    }
    __attribute__((noinline)) void add_item(int base, Checks s, int a = -1, int b = -1, int c = -1, int e = -1) noexcept {
        if (s & pin_piv_mask) return;
        int cost = base;
        int group = 0;
        for (Checks x = s; x; x >>= 8) {
            cost += value[group++][u8(x)];
        }
        put({cost, s, int16_t(a), int16_t(b), int16_t(c), int16_t(e)});
    }

#if defined(__GNUC__) && !defined(__clang__) && defined(__AVX2__) && !defined(__AVX512F__)
    // Keep the 128-bit check masks in general registers across calls
    // to the scorer. GCC otherwise spills their vector temporaries.
    __attribute__((target("general-regs-only")))
#endif
    __attribute__((noinline)) bool run(const AlgPlan &w, const i8 *q, Gate &gate, bool greedy) noexcept {
        const int n = w.n, k = w.k, p = w.p;
        const int kbytes = (k + 7) >> 3;
        __builtin_memset(is_pinned, 0, size_t(n));
        if (gate.opts.known_mask) {
            for (int i = 0; i < k; ++i) {
                if (bit_bytes(gate.opts.known_mask, i)) {
                    const int pos = w.sys_perm[i];
                    is_pinned[pos] = 1;
                    hard[pos] = u8(bit_bytes(gate.opts.known_bits, i));
                }
            }
        }

        // Fast zero-syndrome check (GREEDY_ONLY & clean frames!)
        Checks raw_syn = 0;
        bool greedy_ok = true;
        __builtin_memset(counts, 0, sizeof(counts));
        int n_unpinned = 0;
        for (int i = 0; i < n; ++i) {
            const int v = q[i];
            if (greedy && !v) greedy_ok = false;
            if (!is_pinned[i]) {
                hard[i] = u8(v < 0);
                ++counts[1 + iabs(v)];
                ++n_unpinned;
            } else if (greedy && hard[i] != u8(v < 0)) {
                greedy_ok = false;
            }
            if (hard[i]) raw_syn ^= w.column(i);
        }
        if (raw_syn == 0u && (!greedy || greedy_ok)) {
            u8 msg[kBytes]{};
            for (int i = 0; i < k; ++i) {
                if (hard[w.sys_perm[i]]) msg[i >> 3] |= u8(1u << (i & 7));
            }
            if (gate.offer(msg)) return true;
        }
        if (greedy) return false;

        // Bucket-sort unpinned positions ascending by |q[i]|, pinned positions last
        for (int i = 1; i < 129; ++i) counts[i] += counts[i - 1];
        int pin_slot = n_unpinned;
        for (int i = 0; i < n; ++i) {
            if (!is_pinned[i]) order[counts[iabs(q[i])]++] = u16(i);
            else               order[pin_slot++] = u16(i);
        }

        __builtin_memset(basis, 0, sizeof(basis));
        int r = 0, f = 0;
        sy = 0;
        pin_piv_mask = 0;
        for (int i = 0; i < n; ++i) {
            const int pos = order[i];
            Checks a = w.column(pos), b = 0;
            while (a) {
                const int h = first(a);
                if (!basis[h]) {
                    basis[h] = a;
                    pivot[r] = u16(pos);
                    const Checks one = unit(r++);
                    coeff[h] = b ^ one;
                    b = one;
                    if (is_pinned[pos]) pin_piv_mask |= one;
                    break;
                }
                a ^= basis[h];
                b ^= coeff[h];
            }
            if (!a && !is_pinned[pos]) {
                H[f] = b;
                weight[f] = u8(iabs(q[pos]));
                freepos[f++] = u16(pos);
            }
            sy ^= hard[pos] ? b : 0;
        }
        if (r != p) return false;
        n_free = f;

        for (int h = 0; h*8 < p; ++h) {
            value[h][0] = 0;
            for (int i = 1; i < 256; ++i) {
                const int l = 8 * h + ctz32(u32(i));
                value[h][i] = u16(value[h][i & (i - 1)] + (l < p ? iabs(q[pivot[l]]) : 0));
            }
        }

        const bool verified = gate.opts.verify_cb != nullptr;
        const int req_eff = int(gate.opts.effort);
        const int cap = verified ? int(smaller(gate.cap, 64u)) : 1;

        static constexpr int kSpans[4]   = {68, 80, 88, 96};
        static constexpr int kFourths[4] = {0, 0, 52, 68};
        static constexpr int kBudgets[4] = {24, 32, 48, 64};

        // Single pass when unverified; progressive tiers when verified
        const int start_e = verified ? 0 : req_eff;
        for (int e = start_e; e <= req_eff; ++e) {
            if (verified) gate.stage = static_cast<bobcat_effort_t>(e);
            const int budget = verified ? smaller(cap, (p <= 12) ? smaller(64, 16 << e) : kBudgets[e]) : 1;
            const int span = (p <= 4) ? n_free : smaller(n_free, kSpans[e]);
            const bool widen = (p > 24 && (e == 3 || !verified));
            const int triples = widen ? 144 : span;
            const int fourth = widen ? 80 : kFourths[e];

            limit = budget;
            used = 0;
            add_item(0, sy);
            auto cut = [&](int cost) noexcept { return used == limit && cost >= list[used - 1].d; };
            for (int i = 0; i < n_free; ++i) {
                const int u = weight[i];
                if (cut(u)) break;
                const Checks one = sy ^ H[i];
                add_item(u, one, i);
                for (int j = i + 1; j < span; ++j) {
                    const int v = u + weight[j];
                    if (cut(v)) break;
                    const Checks two = one ^ H[j];
                    add_item(v, two, i, j);
                    if (e == 0 && p <= 24) continue;
                    const int third = smaller(n_free, triples - i - j);
                    for (int l = j + 1; l < third; ++l) {
                        const int cost = v + weight[l];
                        if (cut(cost)) break;
                        const Checks three = two ^ H[l];
                        add_item(cost, three, i, j, l);
                        const int end4 = smaller(n_free, fourth - i - j - l);
                        for (int h = l + 1; h < end4; ++h) {
                            const int cost4 = cost + weight[h];
                            if (cut(cost4)) break;
                            add_item(cost4, three ^ H[h], i, j, l, h);
                        }
                    }
                }
            }

            u8 msg[kBytes];
            for (int j = 0; j < used; ++j) {
                const auto &a = list[j];
                auto toggle = [&]() __attribute__((noinline)) {
                    if (a.a >= 0) hard[freepos[a.a]] ^= 1;
                    if (a.b >= 0) hard[freepos[a.b]] ^= 1;
                    if (a.c >= 0) hard[freepos[a.c]] ^= 1;
                    if (a.e >= 0) hard[freepos[a.e]] ^= 1;
                    for (Checks b = a.mask; b; clear_first(b)) hard[pivot[first(b)]] ^= 1;
                };
                toggle();
                __builtin_memset(msg, 0, size_t(kbytes));
                for (int bi = 0; bi < k; ++bi) {
                    if (hard[w.sys_perm[bi]]) msg[bi >> 3] |= u8(1u << (bi & 7));
                }
                toggle();
                if (gate.offer(msg)) return true;
                if (gate.diag.verify_calls >= uint32_t(budget)) break;
            }
            if (!verified) break;
        }
        return false;
    }
};
static_assert(sizeof(DualOsd) <= 32768);
