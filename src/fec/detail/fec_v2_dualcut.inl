// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause

// Checkpointed circular survivor and bidirectional midpoint list search.
// The second cut reuses the first cut's arena and verifier history.
namespace split {
constexpr int S_STATES=4096, S_HALF=2048, S_MASK=4095, V_MEM=12;
struct View : TrellisPlan {
    u8 labels[S_HALF];
    void make_branch(const i16 *f,int tick,int peak,Branch &b) const {
        Obs obs{};
        for (int j=0;j<m;++j) {
            int v=f[tick*m+j], a=iabs(v);
            if (peak>59) a=(a*59+peak/2)/peak;
            obs.ll[j]=i16(v<0 ? -a : a);
            obs.mag+=a;
        }
        b.set(obs);
    }
    int exact_q4_cost(const u8 *msg,const i16 *f) const {
        int syn=0, cost=0;
        for (int i=0;i<k;++i) if (bit_bytes(msg,i)) syn ^= col[i];
        auto in=[&](int i) {return i<k ? bit_bytes(msg,i) : (syn>>(t-1-i))&1;};
        int x=0;
        for (int i=t-v;i<t;++i) x=2*x+in(i);
        for (int i=0;i<t;++i) {
            x=2*(x&mask)+in(i);
            int y=symbol(x);
            for(int j=0;j<m;++j) {
                int z=f[i*m+j];
                if ((z<0)!=((y>>j)&1)) cost+=iabs(z);
            }
        }
        return cost;
    }
};
template<bool back, bool emit=false> inline void step(const View &w,const Branch &br,
        const u8 *x,u8 *y,u8 *plane=nullptr) {
    Row r{};
    r.h=S_HALF;
    r.sym=w.labels;
    r.plane=plane;
    sweep<back,emit>(r,br,x,y);
}
inline int normalize_4096(u8 *a) { return normalize(a,S_STATES); }
inline int cut_mass(const u8 *l, const u8 *r) {
    int best = 511;
#if defined(__AVX512BW__)
    Vec low = vsplat(255);
    for (int i = 0; i < S_STATES; i += 64) low = vmin(low, vsum(vload(l + i), vload(r + i)));
    best = vleast(low);
    if (best <= 195) {
        __m512i acc = _mm512_setzero_si512();
        auto top = _mm512_set1_epi8(char(best + 60));
        auto zero = _mm512_setzero_si512();
        for (int i = 0; i < S_STATES; i += 64) {
            auto cost = (__m512i)vsum(vload(l + i), vload(r + i));
            acc = _mm512_add_epi64(acc, _mm512_sad_epu8(_mm512_subs_epu8(top, cost), zero));
        }
        return int(_mm512_reduce_add_epi64(acc));
    }
#elif defined(__ARM_NEON)
    Vec low = vsplat(255);
    for (int i = 0; i < S_STATES; i += 16) low = vmin(low, vsum(vload(l + i), vload(r + i)));
    best = vleast(low);
    if (best <= 195) {
        Vec top = vsplat(best + 60);
        auto acc = vdupq_n_u16(0);
        for (int i = 0; i < S_STATES; i += 16) {
            Vec cost = vsum(vload(l + i), vload(r + i));
            acc = vpadalq_u8(acc, vqsubq_u8(top, cost));
        }
        return int(vaddlvq_u16(acc));
    }
#endif
    best = 511;
    int z = 0;
    for (int i = 0; i < S_STATES; ++i) best = smaller(best, int(l[i]) + int(r[i]));
    for (int i = 0; i < S_STATES; ++i)
        if (int(l[i]) + int(r[i]) < best + 60) z += best + 60 - int(l[i]) - int(r[i]);
    return z;
}

inline int sum_min_4096(const u8 *a, const u8 *b) {
#if defined(__AVX512BW__)
    Vec low = vsplat(255);
    for (int i = 0; i < S_STATES; i += 64) low = vmin(low, vsum(vload(a + i), vload(b + i)));
    int m = vleast(low);
    if (m < 255) return m;
#elif defined(__ARM_NEON)
    Vec low = vsplat(255);
    for (int i = 0; i < S_STATES; i += 16) low = vmin(low, vsum(vload(a + i), vload(b + i)));
    int m = vleast(low);
    if (m < 255) return m;
#endif
    int lo = 511;
    for (int i = 0; i < S_STATES; ++i) lo = smaller(lo, int(a[i]) + int(b[i]));
    return lo;
}

// Fast Checkpointed Circular Survivor Check (O(t) — only ~320 ACS steps for t=165!).
// Layout: x(4K) + y(4K) + 3 checkpoints c0,c1,c2 (12K) + planes[14] (7K) = 27 KiB (+folded <= 31.4 KiB!)
inline bool fast_wava_survivor(const View &w, const i16 *folded, int peak,
                               Arena a, Gate &gate, bool check_margin,
                               u8 *defer_msg, bool &has_defer) {
    has_defer = false;
    int t = w.t;
    auto *x = a.take<u8>(S_STATES);
    auto *y = a.take<u8>(S_STATES);
    auto *c0 = a.take<u8>(S_STATES); // tick 0
    auto *c1 = a.take<u8>(S_STATES); // tick t1
    auto *c2 = a.take<u8>(S_STATES); // tick t2
    int avail_planes = (a.size - ((a.used + 63) & ~63)) / (S_STATES / 8);
    int seg = smaller(t, smaller(24, avail_planes));
    auto *planes = a.take<u8>(seg * (S_STATES / 8));

    int warm = smaller(t, bounded_max(32, 2*w.v*t/bounded_max(1,w.period-t)));
    int over = smaller(seg, t); // Overrun fits inside ONE planes window (zero replay for overrun!)
    int t1 = t / 3, t2 = (2 * t) / 3;

    // Single forward sweep: [-warm .. t + over), saving c0, c1, c2 and overrun planes directly!
    __builtin_memset(x, 0, S_STATES);
    for (int i = -warm; i < t + over; ++i) {
        if (i == 0) __builtin_memcpy(c0, x, S_STATES);
        else if (i == t1) __builtin_memcpy(c1, x, S_STATES);
        else if (i == t2) __builtin_memcpy(c2, x, S_STATES);
        int u = i < 0 ? i + t : (i < t ? i : i - t);
        Branch br; w.make_branch(folded, u, peak, br);
        if (i >= t) step<false, true>(w, br, x, y, planes + (i - t) * (S_STATES / 8));
        else step<false>(w, br, x, y);
        swap_val(x, y);
        if (((i + 1) & 3) == 0 && normalize_4096(x) == 255) return false;
    }

    int best = 255, best_s = -1, second_best = 255;
    for (int s = 0; s < S_STATES; ++s) {
        if (x[s] < best) { second_best = best; best = x[s]; best_s = s; }
        else if (x[s] < second_best) { second_best = x[s]; }
    }
    if (best_s < 0 || best == 255) return false;

    // Trace overrun directly from already-captured planes!
    int state = best_s;
    for (int i = over - 1; i >= 0; --i) {
        int b0 = state & 1;
        int pb = bit_bytes(planes + i * (S_STATES / 8), (state >> 1) + b0 * S_HALF);
        state = (state >> 1) + pb * S_HALF;
    }
    int end_state = state;

    // Trace [0..t) backward in chunks of `seg`, replaying only from the nearest checkpoint c0/c1/c2!
    u8 msg[kBytes]{};
    int syn = 0;
    for (int top = t; top > 0;) {
        int seg_start = bounded_max(0, top - seg);
        int start = 0;
        if (seg_start >= t2) { __builtin_memcpy(x, c2, S_STATES); start = t2; }
        else if (seg_start >= t1) { __builtin_memcpy(x, c1, S_STATES); start = t1; }
        else { __builtin_memcpy(x, c0, S_STATES); start = 0; }
        for (int i = start; i < seg_start; ++i) {
            Branch br; w.make_branch(folded, i, peak, br);
            step<false>(w, br, x, y); swap_val(x, y);
            if (((i + 1) & 3) == 0) normalize_4096(x);
        }
        for (int i = seg_start; i < top; ++i) {
            Branch br; w.make_branch(folded, i, peak, br);
            step<false, true>(w, br, x, y, planes + (i - seg_start) * (S_STATES / 8));
            swap_val(x, y);
            if (((i + 1) & 3) == 0) normalize_4096(x);
        }
        for (int i = top - 1; i >= seg_start; --i) {
            int b0 = state & 1;
            if (i < w.k && b0) flip_bit(msg, i);
            syn ^= int(w.col[i]) & -b0;
            int pb = bit_bytes(planes + (i - seg_start) * (S_STATES / 8), (state >> 1) + b0 * S_HALF);
            state = (state >> 1) + pb * S_HALF;
        }
        top = seg_start;
    }
    // Retain the unconstrained survivor as a last resort when no
    // syndrome-zero cycle survives the first cut.
    __builtin_memcpy(defer_msg, msg, (w.k + 7) / 8);
    if (state != end_state || syn != 0) return false;
    if (check_margin && second_best <= best + 1) {
        __builtin_memcpy(defer_msg, msg, (w.k + 7) / 8);
        has_defer = true;
        return false;
    }
    return gate.offer(msg);
}

struct SeamInfo {
    int cut = 0;
    int K = 0;
    u16 rank[64]{};
    u8 charge_bias[64]{};
    u8 term_bias[64]{};
};

#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline,noipa,optimize("no-tree-vectorize","no-tree-slp-vectorize","no-unroll-loops")))
#endif
inline void select_seam(const View &w, const i16 *folded, int peak, Arena a,
                        int want_K, int offset_ticks, SeamInfo &out) {
    int t = w.t;
    int span = smaller(t - 1, 96);
    int warm = smaller(t, bounded_max(48, 2*w.v*t/bounded_max(1,w.period-t)));
    constexpr int CUTS = 4;

    int win = smaller(t, 2 * w.v);
    int mx = -1, z = 0, anchor = 0;
    for (int i = 0; i < t + win - 1; ++i) {
        int tick = i % t;
        int m0 = 0;
        for (int h = 0; h < w.m; ++h) m0 += iabs(folded[w.m * tick + h]);
        z += m0;
        if (i >= win) {
            int old_t = (i - win) % t;
            int mo = 0;
            for (int h = 0; h < w.m; ++h) mo += iabs(folded[w.m * old_t + h]);
            z -= mo;
        }
        if (i >= win - 1 && z > mx) {
            mx = z;
            anchor = (i + 1 - win / 2 + t - span / 2) % t;
        }
    }
    int base_cut = (anchor + offset_ticks) % t;
    auto idx = [&](int i) {
        int u = base_cut + i;
        while (u < 0) u += t;
        while (u >= t) u -= t;
        return u;
    };

    auto *x = a.take<u8>(S_STATES);
    auto *y = a.take<u8>(S_STATES);
    auto *f = a.take<u8>(CUTS * S_STATES);

    __builtin_memset(x, 0, S_STATES);
    int j = 0, sample = 0;
    for (int i = -warm; i <= span; ++i) {
        if (j < CUTS && i == sample) {
            __builtin_memcpy(f + j * S_STATES, x, S_STATES);
            ++j;
            sample = (j < CUTS) ? (j * span / (CUTS - 1)) : (span + 1);
        }
        if (i == span) break;
        Branch br; w.make_branch(folded, idx(i), peak, br);
        step<false>(w, br, x, y);
        swap_val(x, y);
        if (((i + 1) & 3) == 0) normalize_4096(x);
    }

    int best_score = 0x7fffffff, best_j = 0, best_shift = 0;
    __builtin_memset(x, 0, S_STATES);
    j = CUTS;
    sample = span;
    for (int i = span + warm - 1; i >= 0; --i) {
        Branch br; w.make_branch(folded, idx(i), peak, br);
        step<true>(w, br, x, y);
        swap_val(x, y);
        if ((i & 3) == 0) normalize_4096(x);
        if (i != sample) continue;
        --j;
        sample = (j > 0) ? ((j - 1) * span / (CUTS - 1)) : -1;
        int sc = cut_mass(f + j * S_STATES, x);
        if (sc < best_score) {
            best_score = sc;
            best_j = j;
            best_shift = i;
        }
    }
    __builtin_memmove(f, f + best_j * S_STATES, S_STATES);
    __builtin_memset(x, 0, S_STATES);
    for (int i = best_shift + warm - 1; i >= best_shift; --i) {
        Branch br; w.make_branch(folded, idx(i), peak, br);
        step<true>(w, br, x, y);
        swap_val(x, y);
        if ((i & 3) == 0) normalize_4096(x);
    }
    const u8 *lvec = f;
    const u8 *rvec = x;
    out.cut = idx(best_shift);
    out.K = smaller(want_K, 64);

    int hist[512]{};
    for (int s = 0; s < S_STATES; ++s) hist[int(lvec[s]) + int(rvec[s])]++;
    int cnt = 0, last = 0;
    while (cnt < out.K && last < 512) {
        int num = hist[last];
        hist[last++] = cnt;
        cnt += num;
    }
    for (int s = 0; s < S_STATES; ++s) {
        int d = int(lvec[s]) + int(rvec[s]);
        if (d < last) {
            int pos = hist[d]++;
            if (pos < out.K) out.rank[pos] = u16(s);
        }
    }
    int lo = 127, hi = -127;
    for (int i = 0; i < out.K; ++i) {
        int s = out.rank[i];
        int b = (int(lvec[s]) - int(rvec[s])) / 2;
        lo = smaller(lo, b);
        hi = bounded_max(hi, b);
    }
    for (int i = 0; i < out.K; ++i) {
        int s = out.rank[i];
        int b = (int(lvec[s]) - int(rvec[s])) / 2;
        out.charge_bias[i] = u8(b - lo);
        out.term_bias[i] = u8(hi - b);
    }
}
inline u32 xor_mask32(u32 m, int d) {
    if (d & 1)  m = ((m & 0x55555555u) << 1) | ((m >> 1) & 0x55555555u);
    if (d & 2)  m = ((m & 0x33333333u) << 2) | ((m >> 2) & 0x33333333u);
    if (d & 4)  m = ((m & 0x0F0F0F0Fu) << 4) | ((m >> 4) & 0x0F0F0F0Fu);
    if (d & 8)  m = ((m & 0x00FF00FFu) << 8) | ((m >> 8) & 0x00FF00FFu);
    if (d & 16) m = (m << 16) | (m >> 16);
    return m;
}

struct BiSplitEngine {
    static constexpr int MAX_LAYERS = (kMaxT + 7) / 8;
    static constexpr int WIDTH = 240;
    static constexpr int TOP_K = 64;
    static constexpr int INF = 0x3fffffff;

    struct Layer { u16 first, n, base, end; };
    struct Mark {
        u16 x, head;
        int f() const { return head & 255; }
        int b() const { return head >> 8; }
    };
    struct Node { u16 x; };
    struct Event {
        u16 best;
        u16 alt;
        u16 gap;
        u8 choice;
        u8 syn_delta;
    };
    static_assert(sizeof(Event) == 8);

    struct Projection64 {
        u64 left[3][16], right[2][16];
        void init(const View &w, int d) {
            for (int c = 0; c < 3; ++c) {
                left[c][0] = 0;
                for (int i = 0; i < 4; ++i) {
                    int sbit = 1 << (4 * c + i);
                    u64 out = 0;
                    for (int j = 0; j < d; ++j) {
                        int reg = (sbit << (j + 1)) & ((1 << (V_MEM + 1)) - 1);
                        out |= u64(w.symbol(reg)) << (w.m * j);
                    }
                    for (int k = 0; k < (1 << i); ++k)
                        left[c][k + (1 << i)] = left[c][k] ^ out;
                }
            }
            for (int c = 0; c < 2; ++c) {
                right[c][0] = 0;
                for (int i = 0; i < 4; ++i) {
                    int rbit = 1 << (4 * c + i);
                    u64 out = 0;
                    for (int j = 0; j < d; ++j) {
                        int reg = (rbit >> (7 - j)) & ((1 << (V_MEM + 1)) - 1);
                        out |= u64(w.symbol(reg)) << (w.m * j);
                    }
                    for (int k = 0; k < (1 << i); ++k)
                        right[c][k + (1 << i)] = right[c][k] ^ out;
                }
            }
        }
    };

    static int bin_gap(int d) { return smaller(15, (d + 3) / 6); }

#if defined(__GNUC__) && !defined(__clang__) && defined(__AVX512BW__)
    // Keep state extraction independent of the cut workspace.
    __attribute__((noinline))
#endif
    static int extract_states(const u8 *a, const u8 *b, int bound, Mark *dst, int cap) {
        int cnt = 0;
#if defined(__AVX512BW__)
        if (bound < 255) {
            auto thr = _mm512_set1_epi8(char(bound));
            for (int i = 0; i < S_STATES; i += 64) {
                u64 mask = _mm512_cmple_epu8_mask((__m512i)vsum(vload(a + i), vload(b + i)), thr);
                while (mask) {
                    int j = i + ctz64(mask);
                    mask &= mask - 1;
                    if (cnt == cap) return cap + 1;
                    dst[cnt++] = {u16(j), u16(int(a[j]) + 256 * int(b[j]))};
                }
            }
            return cnt;
        }
#elif defined(__ARM_NEON)
        if (bound < 255) {
            Vec thr = vsplat(bound);
            for (int i = 0; i < S_STATES; i += 16) {
                u16 mask = vmask16(vcleq_u8(vsum(vload(a + i), vload(b + i)), thr));
                while (mask) {
                    int j = i + ctz32(mask);
                    mask &= u16(mask - 1);
                    if (cnt == cap) return cap + 1;
                    dst[cnt++] = {u16(j), u16(int(a[j]) + 256 * int(b[j]))};
                }
            }
            return cnt;
        }
#endif
        for (int j = 0; j < S_STATES; ++j)
            if (int(a[j]) + int(b[j]) <= bound) {
                if (cnt == cap) return cap + 1;
                dst[cnt++] = {u16(j), u16(int(a[j]) + 256 * int(b[j]))};
            }
        return cnt;
    }

    static __attribute__((noinline)) bool run_single_cut(const View &w, const i16 *folded, int peak,
                               Arena base_a, int cut_offset, int want_starts,
                               int init_high, int dfs_budget,
                               Gate &gate, bool has_defer, const u8 *defer_msg) {
        int t = w.t;
        const bool verified = gate.opts.verify_cb != nullptr;
        // A bridge is encoded by at most eight input bits.
        int spacing = t <= 96 ? 6 : t <= 336 ? 7 : 8;
        int layers = (t + spacing - 1) / spacing;
        if (layers < 2) { spacing = bounded_max(2, t / 2); layers = (t + spacing - 1) / spacing; }
        auto tick = [&](int g) { return g * t / layers; };

        SeamInfo seam;
        {
            Arena sub = base_a;
            select_seam(w, folded, peak, sub, smaller(want_starts, TOP_K), cut_offset, seam);
        }
        int cut = seam.cut;
        auto idx = [&](int i) { int u = cut + i; return u >= t ? u - t : u; };

        Arena a = base_a;
        u8 *work_base = a.take<u8>(3 * S_STATES); // 12,288 B
        int layer_bytes = MAX_LAYERS * int(sizeof(Layer));
        if (a.size - a.used < layer_bytes + 1024) return false;
        u8 *mark_mem = a.base + a.used;
        auto *row = reinterpret_cast<Layer *>(a.base + a.size - layer_bytes);

        u8 *x = work_base, *y = work_base + S_STATES, *tmp = work_base + 2 * S_STATES;
        auto *mark = reinterpret_cast<Mark *>(mark_mem);
        auto *leaf_end = reinterpret_cast<Node *>(row);

        int used = 0, packed = 0, made = 0;
        int high = init_high;
        // Cap total_nodes at 2,750 (5,500 B) for wide corridor during split(), while ALWAYS
        // guaranteeing room for BOTH syn_mask (4 B/id) AND root_mask16 (2 B/id) in Phase 5!
        int limit = smaller(2750, (int(reinterpret_cast<u8 *>(row) - mark_mem)) / 2 - 64);
        u8 order[MAX_LAYERS]{};

        int K = seam.K;
        for (int j = 0; j < K; ++j)
            mark[j] = {seam.rank[j], u16(int(seam.charge_bias[j]) + 256 * int(seam.term_bias[j]))};
        for(int i=1;i<K;++i) {
            Mark m=mark[i];
            int j=i;
            while(j && mark[j-1].x>m.x) { mark[j]=mark[j-1]; --j; }
            mark[j]=m;
        }
        row[0] = {0, u16(K), 0, 0};
        used = K;
        order[made++] = 0;

        auto sweep_range = [&](u8 *&buf, u8 *&tbuf, int from, int to, bool back) {
            // Normalize EVERY tick so seeded states with f(s) up to ~120 NEVER saturate to 255
            // when crossing a noisy 63-unit 8-leg burst!
            for (int i = from; i < to; ++i) {
                int tk = idx(back ? (to - 1 - (i - from)) : i);
                Branch br; w.make_branch(folded, tk, peak, br);
                if (back) step<true>(w, br, buf, tbuf);
                else step<false>(w, br, buf, tbuf);
                swap_val(buf, tbuf);
                normalize_4096(buf);
            }
        };
        auto seed_layer = [&](u8 *dst, int g, bool rev) {
            const auto &r0 = row[g == layers ? 0 : g];
            const Mark *p = mark + r0.first;
            __builtin_memset(dst, 255, S_STATES);
            if (g == 0 || g == layers) {
                for (int j = 0; j < r0.n; ++j)
                    dst[p[j].x] = rev ? u8(p[j].b()) : u8(p[j].f());
            } else {
                int mn = 255;
                for (int j = 0; j < r0.n; ++j) mn = smaller(mn, rev ? p[j].b() : p[j].f());
                for (int j = 0; j < r0.n; ++j) dst[p[j].x] = u8((rev ? p[j].b() : p[j].f()) - mn);
            }
        };
        auto shrink_all = [&]() {
            int tail = 0, shorts = 0;
            for (int l = 0; l < made; ++l) {
                Layer &r0 = row[order[l]];
                if (r0.end) {
                    int st = shorts;
                    for (int j = 0; j < r0.n; ++j) {
                        Node v = leaf_end[-1 - r0.first - j];
                        if ((v.x >> 12) <= bin_gap(high)) leaf_end[-1 - shorts++] = v;
                    }
                    r0.first = u16(st);
                    r0.n = u16(shorts - st);
                    continue;
                }
                int st = tail;
                for (int i = 0; i < r0.n; ++i) {
                    Mark m0 = mark[r0.first + i];
                    if (l == 0 || m0.f() + m0.b() <= r0.base + high) mark[tail++] = m0;
                }
                r0.first = u16(st);
                r0.n = u16(tail - st);
            }
            used = tail;
            packed = shorts;
        };
        auto record_layer = [&](int g, const u8 *fa, const u8 *fb, int cap, bool leaf) -> bool {
            int base = sum_min_4096(fa, fb);
            int gap = high;
            for (;;) {
                int free_bytes = int(reinterpret_cast<u8 *>(row) - reinterpret_cast<u8 *>(mark)) - 2 * packed;
                int slots = free_bytes / 4;
                int avail = smaller(limit - used - packed, slots - used) - (layers - made - 1);
                if (avail <= 0) {
                    if (high > 0) {
                        high = bounded_max(0, high - 5);
                        shrink_all();
                        gap = smaller(gap, high);
                        continue;
                    }
                    return false;
                }
                int room = smaller(avail, cap);
                int count = extract_states(fa, fb, base + gap, mark + used, room);
                if (count > room && gap > 0 && avail >= cap) {
                    // Exact binary search on local gap so we fill ~room slots instead of dropping 60+ slots!
                    int lo_g = 0, hi_g = gap - 1;
                    while (lo_g < hi_g) {
                        int mid_g = (lo_g + hi_g + 1) / 2;
                        if (extract_states(fa, fb, base + mid_g, mark + used, room) <= room) lo_g = mid_g;
                        else hi_g = mid_g - 1;
                    }
                    gap = lo_g;
                    count = extract_states(fa, fb, base + gap, mark + used, room);
                }
                if (count <= room || gap == 0) {
                    count = smaller(count, room);
                    if (count == 0) return false;
                    if (leaf) {
                        row[g] = {u16(packed), u16(count), u16(base), 1};
                        for (int j = count - 1; j >= 0; --j) {
                            Mark mv = mark[used + j];
                            leaf_end[-packed - count + j].x = u16(mv.x | (bin_gap(mv.f() + mv.b() - base) << 12));
                        }
                        packed += count;
                    } else {
                        row[g] = {u16(used), u16(count), u16(base), 0};
                        used += count;
                    }
                    order[made++] = u8(g);
                    return true;
                }
                if (avail < cap && high > 0) {
                    high = bounded_max(0, high - 4);
                    shrink_all();
                    gap = smaller(gap, high);
                } else {
                    gap = bounded_max(0, gap - 1);
                }
            }
        };

        u8 pending[12]{};
        int depth = 0;
        for (int l = 0, r0 = layers;;) {
            if (r0 == l + 1) {
                if (!depth) break;
                l = r0;
                r0 = pending[--depth];
                continue;
            }
            int mid = (l + r0) / 2;
            u8 *px = x, *py = y, *pt = tmp;
            seed_layer(px, l, false);
            sweep_range(px, pt, tick(l), tick(mid), false);
            seed_layer(py, r0, true);
            sweep_range(py, pt, tick(mid), tick(r0), true);
            if (!record_layer(mid, px, py, WIDTH, (r0 - l) == 2)) return false;
            pending[depth++] = u8(r0);
            r0 = mid;
        }

        // Compact nodes into work_base
        auto *nodes = reinterpret_cast<Node *>(work_base);
        __builtin_memmove(work_base, mark, size_t(used) * sizeof(Mark));
        auto *moved_mark = reinterpret_cast<Mark *>(work_base);
        for (int l = 0; l < made; ++l) {
            int g = order[l];
            Layer &rg = row[g];
            if (rg.end) continue;
            for (int j = 0; j < rg.n; ++j) {
                Mark mv = moved_mark[rg.first + j];
                nodes[rg.first + j].x = u16(mv.x | (g ? (bin_gap(mv.f() + mv.b() - rg.base) << 12) : 0));
            }
        }
        for (int g = 0; g < layers; ++g) {
            Layer &rg = row[g];
            if (!rg.end) continue;
            __builtin_memcpy(nodes + used, leaf_end - rg.first - rg.n, size_t(rg.n) * sizeof(Node));
            rg.first = u16(used);
            used += rg.n;
        }
        int total_nodes = used;

        // Lean Temp (~7.6 KiB even at WIDTH=240!) — no prices[] needed with 2-pass layer builder!
        struct Temp {
            int cost[TOP_K];
            u32 roots[TOP_K];
            u64 labels[WIDTH];
            int a[WIDTH], b[WIDTH];
            u32 jumps[2][WIDTH];
            u8 winner[2][WIDTH];
            u16 first[257];
            u16 table[16][16];
            Projection64 proj;
        };
        struct Lists {
            int cost[TOP_K];
            u32 roots[TOP_K];
            struct Walk { u16 id; int d; u8 need; } path[MAX_LAYERS];
            int dist[64];
            u8 order[64];
            u8 msgs[64][kBytes];
        };
        u8 *arc_base = reinterpret_cast<u8 *>(nodes + total_nodes);
        arc_base = reinterpret_cast<u8 *>((uintptr_t(arc_base) + 7) & ~uintptr_t(7));
        size_t temp_sz = bounded_max(int(sizeof(Temp)), int(sizeof(Lists)));
        u8 *temp_mem = reinterpret_cast<u8 *>(row) - ((temp_sz + 7) & ~size_t(7));
        u8 *lists_mem_est = reinterpret_cast<u8 *>(row) - ((sizeof(Lists) + 7) & ~size_t(7));
        if (temp_mem <= arc_base + 64 * int(sizeof(Event))) return false;
        auto *arc = reinterpret_cast<Event *>(arc_base);
        int cap_graph = int((temp_mem - arc_base) / int(sizeof(Event)));
        // Guarantee syn_mask (when r > 0) and root_mask (when K <= 32) ALWAYS fit!
        int mask_bytes_per_arc = (w.r > 0 ? 4 : 0) + (K <= 16 ? 2 : K <= 32 ? 4 : 0);
        int per_arc_phase5 = int(sizeof(Event)) + mask_bytes_per_arc;
        int cap_masks = bounded_max(64, (int(lists_mem_est - arc_base) - K * 8 - 32) / per_arc_phase5);
        // Each event requires 8 bytes plus 6 bytes for its reachability masks.
        int capacity = smaller(2304 - K, smaller(cap_graph, cap_masks));
        if (capacity < 64) return false;

        // Exact Q4 scale factor (never truncated to 1!)
        auto band = [peak](int c) { return (c*bounded_max(peak,59)+58)/59; };
        // Dynamic arc admission band in Q4 units; pruned cleanly if narcs nears capacity!
        int arc_band = band((high + 16));
        u8 arc_prio[2304]; // quantized priority 0..255 for exact bucket pruning!

        auto &tp = *reinterpret_cast<Temp *>(temp_mem);
        for (int j = 0; j < K; ++j) tp.b[j] = 0;
        int narcs = 0;

        // In-place bucket pruner: drops worst-priority arcs and remaps all DAG links + layer end markers!
        auto prune_arcs = [&](int cur_g, int cur_ns) {
            int target = (capacity * 4) / 5;
            int hist[256]{};
            for (int id = 0; id < narcs; ++id) hist[arc_prio[id]]++;
            int keep_cut = 255, n_keep = narcs;
            while (keep_cut > 0 && n_keep > target) {
                n_keep -= hist[keep_cut--];
            }
            u16 remap[2304];
            for (int r0 = 0; r0 < K; ++r0) remap[r0] = u16(r0);
            int dst_n = 0;
            int next_layer_g = layers - 1;
            for (int id = 0; id < narcs; ++id) {
                while (next_layer_g > cur_g && id == row[next_layer_g].end) {
                    row[next_layer_g].end = u16(dst_n);
                    --next_layer_g;
                }
                Event e = arc[id];
                e.best = remap[e.best];
                e.alt = remap[e.alt];
                if (arc_prio[id] <= keep_cut) {
                    remap[K + id] = u16(K + dst_n);
                    arc[dst_n] = e;
                    arc_prio[dst_n] = arc_prio[id];
                    ++dst_n;
                } else {
                    // Redirect dropped fork cleanly to its winning branch!
                    remap[K + id] = e.best;
                }
            }
            while (next_layer_g > cur_g) {
                row[next_layer_g].end = u16(dst_n);
                --next_layer_g;
            }
            // Remap live jumps in layer cur_g + 1 (if cur_g + 1 < layers) AND already-written nodes in cur_g!
            if (cur_g + 1 < layers) {
                int h = cur_g + 1;
                for (int j = 0; j < row[h].n; ++j) {
                    u32 jv = tp.jumps[h & 1][j];
                    tp.jumps[h & 1][j] = (jv & 0xFFFF0000u) | u32(remap[jv & 0xFFFF]);
                }
            }
            for (int i = 0; i < cur_ns; ++i) {
                u32 jv = tp.jumps[cur_g & 1][i];
                tp.jumps[cur_g & 1][i] = (jv & 0xFFFF0000u) | u32(remap[jv & 0xFFFF]);
            }
            narcs = dst_n;
            // Tighten arc_band gently to keep_cut + 1 so valid arcs in early layers aren't over-pruned!
            arc_band = bounded_max(band(24), ((keep_cut + 4) * arc_band + 254) / 255);
        };

        for (int g = layers - 1; g >= 0; --g) {
            int h = (g + 1 == layers) ? 0 : (g + 1);
            int from = tick(g), to = tick(g + 1), d = to - from;
            Node *src = nodes + row[g].first;
            Node *dst = nodes + row[h].first;
            int ns = row[g].n, nt = row[h].n;
            int keys = S_STATES >> d;
            tp.proj.init(w, d);

            int nnib = (w.m == 8) ? (2 * d) : d;
            for (int ti = 0; ti < d; ++ti) {
                const i16 *f = folded + w.m * idx(from + ti);
                auto build_nib = [&](u16 *tab, int leg_off, int nlegs) {
                    int base0 = 0;
                    for (int b0 = 0; b0 < nlegs; ++b0)
                        if (f[leg_off + b0] < 0) base0 += -f[leg_off + b0];
                    tab[0] = u16(smaller(65535, base0));
                    for (int b0 = 0; b0 < nlegs; ++b0) {
                        int val = f[leg_off + b0];
                        for (int k0 = 0; k0 < (1 << b0); ++k0)
                            tab[k0 + (1 << b0)] = u16(smaller(65535, int(tab[k0]) + val));
                    }
                };
                if (w.m == 8) {
                    build_nib(tp.table[2 * ti], 0, 4);
                    build_nib(tp.table[2 * ti + 1], 4, 4);
                } else {
                    build_nib(tp.table[ti], 0, w.m);
                }
            }

            u8 col_tab[2][16]{};
            for (int c0 = 0; c0 < 2; ++c0) {
                for (int i0 = 0; i0 < 4; ++i0) {
                    int bit_pos = 4 * c0 + i0;
                    u8 cf = (bit_pos < d) ? u8(w.col[idx(to - 1 - bit_pos)]) : 0;
                    for (int j0 = 0; j0 < (1 << i0); ++j0)
                        col_tab[c0][j0 + (1 << i0)] = col_tab[c0][j0] ^ cf;
                }
            }

            u64 out_mask = (w.m * d == 64) ? ~u64(0) : ((u64(1) << (w.m * d)) - 1);
            int p0 = 0;
            int dst_slot = (h != 0) ? (h & 1) : ((g ^ 1) & 1);
            for (int j = 0; j < nt; ++j) {
                int st = dst[j].x & S_MASK;
                while (p0 <= (st >> d)) tp.first[p0++] = u16(j);
                int bits_d = st & ((1 << d) - 1);
                int r_shift = bits_d << (8 - d);
                u8 syn_d = col_tab[0][bits_d & 15] ^ col_tab[1][bits_d >> 4];
                if (h != 0) {
                    dst[j].x = u16((st & 255) | (int(tp.winner[h & 1][j]) << 8));
                    tp.jumps[dst_slot][j] ^= u32(syn_d) << 16;
                } else {
                    tp.jumps[dst_slot][j] = u32(j) | (u32(syn_d) << 16);
                }
                tp.labels[j] = (tp.proj.right[0][r_shift & 15] ^ tp.proj.right[1][r_shift >> 4]) & out_mask;
            }
            while (p0 <= keys) tp.first[p0++] = u16(nt);

            // Two-pass per layer: Pass A computes exact layer_min & best_j for all ns nodes,
            // Pass B emits ONLY arcs within `arc_band` of layer_min (and prunes cleanly if needed!).
            int layer_min = INF;
            u8 *target = tp.winner[g & 1];
            auto get_jump = [&](int j) { return tp.jumps[dst_slot][j]; };

            // First find layer_min across ns nodes (fast pass!)
            for (int i = 0; i < ns; ++i) {
                int st_id = src[i].x & S_MASK;
                u64 left_bits = (tp.proj.left[0][st_id & 15] ^
                                 tp.proj.left[1][(st_id >> 4) & 15] ^
                                 tp.proj.left[2][st_id >> 8]) & out_mask;
                int key = st_id & (keys - 1);
                int beg = tp.first[key], end0 = tp.first[key + 1];
                int mn = INF, best_j = -1;
                for (int j = beg; j < end0; ++j) {
                    if (tp.b[j] >= INF) continue;
                    u64 v = left_bits ^ tp.labels[j];
                    int c = tp.b[j];
                    if (w.m == 8) {
                        for (int nb0 = 0; nb0 < nnib; ++nb0)
                            c += int(tp.table[nb0][(v >> (4 * nb0)) & 15]);
                    } else if (w.m == 4) {
                        for (int nb0 = 0; nb0 < d; ++nb0)
                            c += int(tp.table[nb0][(v >> (4 * nb0)) & 15]);
                    } else {
                        for (int nb0 = 0; nb0 < d; ++nb0)
                            c += int(tp.table[nb0][(v >> (w.m * nb0)) & ((1u << w.m)-1)]);
                    }
                    if (c < mn) { mn = c; best_j = j; }
                }
                tp.a[i] = mn;
                target[i] = u8(best_j < 0 ? 0 : best_j);
                if (mn < layer_min) layer_min = mn;
            }
            if (layer_min >= INF) return false;

            // Second pass: emit arcs ordered cleanly and bucket-prune if narcs nears capacity!
            for (int i = 0; i < ns; ++i) {
                if (tp.a[i] >= INF) { tp.jumps[g & 1][i] = 0; continue; }
                if (narcs >= capacity - 96) prune_arcs(g, i);
                int st_id = src[i].x & S_MASK;
                int through_q = g ? (6 * (src[i].x >> 12) * bounded_max(peak,59) / 59) : 0;
                int mn = tp.a[i];
                int best_j = target[i];
                u32 cur_jump = get_jump(best_j);

                // Use exact two-sided forward+backward slack `through_q` from split()
                // (never one-sided backward `mn - layer_min`, which wrongly penalizes low-prefix optimal states!).
                int node_slack = through_q;
                if (node_slack <= arc_band) {
                    u64 left_bits = (tp.proj.left[0][st_id & 15] ^
                                     tp.proj.left[1][(st_id >> 4) & 15] ^
                                     tp.proj.left[2][st_id >> 8]) & out_mask;
                    int key = st_id & (keys - 1);
                    int beg = tp.first[key], end0 = tp.first[key + 1];
                    int max_alt_c = mn + (arc_band - node_slack);
                    for (int j = beg; j < end0; ++j) {
                        if (j == best_j || tp.b[j] >= INF) continue;
                        u64 v = left_bits ^ tp.labels[j];
                        int c = tp.b[j];
                        if (w.m == 8) {
                            for (int nb0 = 0; nb0 < nnib; ++nb0)
                                c += int(tp.table[nb0][(v >> (4 * nb0)) & 15]);
                        } else if (w.m == 4) {
                            for (int nb0 = 0; nb0 < d; ++nb0)
                                c += int(tp.table[nb0][(v >> (4 * nb0)) & 15]);
                        } else {
                            for (int nb0 = 0; nb0 < d; ++nb0)
                                c += int(tp.table[nb0][(v >> (w.m * nb0)) & ((1u << w.m)-1)]);
                        }
                        if (c <= max_alt_c && narcs < capacity) {
                            u32 alt_jump = get_jump(j);
                            int gap_q4 = smaller(65535, c - mn);
                            int total_pen = node_slack + gap_q4;
                            int prio = (arc_band > 0) ? smaller(255, (total_pen * 255) / bounded_max(1, arc_band)) : 0;
                            u8 s_best = u8(cur_jump >> 16);
                            u8 s_alt = u8(alt_jump >> 16);
                            arc[narcs] = {u16(cur_jump & 0xFFFF), u16(alt_jump & 0xFFFF),
                                          u16(gap_q4), u8(j), u8(s_best ^ s_alt)};
                            arc_prio[narcs] = u8(prio);
                            cur_jump = (u32(s_best) << 16) | u32(K + narcs);
                            ++narcs;
                        }
                    }
                }
                tp.jumps[g & 1][i] = cur_jump;
            }
            if (g == 0) {
                for (int i = 0; i < K; ++i) {
                    tp.roots[i] = tp.jumps[0][i];
                    src[i].x = u16((src[i].x & 255) | (int(target[i]) << 8));
                }
            }
            row[g].end = u16(narcs);
            __builtin_memcpy(tp.b, tp.a, size_t(ns) * sizeof(int));
        }
        for (int j = 0; j < K; ++j) tp.cost[j] = tp.b[j];

        // Step 5: Exact Syndrome- & Root-Reachability-Pruned K-Best DFS!
        int k_copy = smaller(K, TOP_K);
        int root_cost[TOP_K];
        u32 root_ref[TOP_K];
        for (int j = 0; j < k_copy; ++j) {
            root_cost[j] = tp.cost[j];
            root_ref[j] = tp.roots[j];
        }

        u8 *lists_mem = reinterpret_cast<u8 *>(row) - ((sizeof(Lists) + 7) & ~size_t(7));
        u8 *rmask_base = reinterpret_cast<u8 *>(arc + narcs);
        rmask_base = reinterpret_cast<u8 *>((uintptr_t(rmask_base) + 3) & ~uintptr_t(3));
        u32 *syn_mask = nullptr;
        u32 *root_mask32 = nullptr;
        u16 *root_mask16 = nullptr;
        int n_ids = K + narcs;
        if (w.r > 0 && rmask_base + n_ids * 4 <= lists_mem) {
            syn_mask = reinterpret_cast<u32 *>(rmask_base);
            rmask_base += n_ids * 4;
            for (int r0 = 0; r0 < K; ++r0) syn_mask[r0] = 1u;
            for (int id = 0; id < narcs; ++id) {
                const auto &e = arc[id];
                syn_mask[K + id] = syn_mask[e.best] | xor_mask32(syn_mask[e.alt], e.syn_delta & 31);
            }
        }
        if (K <= 16 && rmask_base + n_ids * 2 <= lists_mem) {
            root_mask16 = reinterpret_cast<u16 *>(rmask_base);
            for (int r0 = 0; r0 < K; ++r0) root_mask16[r0] = u16(1u << r0);
            for (int id = 0; id < narcs; ++id) {
                const auto &e = arc[id];
                root_mask16[K + id] = u16(root_mask16[e.best] | root_mask16[e.alt]);
            }
        } else if (K <= 32 && rmask_base + n_ids * 4 <= lists_mem) {
            root_mask32 = reinterpret_cast<u32 *>(rmask_base);
            for (int r0 = 0; r0 < K; ++r0) root_mask32[r0] = 1u << r0;
            for (int id = 0; id < narcs; ++id) {
                const auto &e = arc[id];
                root_mask32[K + id] = root_mask32[e.best] | root_mask32[e.alt];
            }
        }
        auto can_reach_root = [&](int node_id, int r0) -> bool {
            if (root_mask16) return ((root_mask16[node_id] >> r0) & 1) != 0;
            if (root_mask32) return ((root_mask32[node_id] >> r0) & 1) != 0;
            return true;
        };

        auto &L = *reinterpret_cast<Lists *>(lists_mem);
        for (int j = 0; j < k_copy; ++j) {
            L.cost[j] = root_cost[j];
            L.roots[j] = root_ref[j];
        }

        int base_c = INF;
        for (int j = 0; j < K; ++j) base_c = smaller(base_c, L.cost[j]);
        if (base_c >= INF) return false;

        auto pack_msg = [&](u8 *out_msg, const Lists::Walk *path, int pcnt, int root_i) {
            __builtin_memset(out_msg, 0, (w.k + 7) / 8);
            int j_pos = cut, from = 0, next_p = 0, y_idx = root_i;
            for (int g = 0; g < layers; ++g) {
                int choice = nodes[row[g].first + y_idx].x >> 8;
                if (next_p < pcnt && ((g + 1 == layers) || path[next_p].id >= row[g + 1].end)) {
                    choice = arc[path[next_p++].id].choice;
                }
                y_idx = choice;
                int h = (g + 1 == layers) ? 0 : (g + 1);
                int xbits = nodes[row[h].first + y_idx].x & 255;
                int end_tk = tick(g + 1), d = end_tk - from;
                from = end_tk;
                for (int u = 0; u < d; ++u) {
                    if ((xbits >> (d - 1 - u)) & 1) {
                        int pos = j_pos + u;
                        if (pos >= t) pos -= t;
                        if (pos < w.k) flip_bit(out_msg, pos);
                    }
                }
                j_pos += d;
                if (j_pos >= t) j_pos -= t;
            }
        };

        int max_band = bounded_max(120, band((high + 32)));
        int band_step = bounded_max(32, band(28));
        int budget = dfs_budget;
        int defer_cost = has_defer ? w.exact_q4_cost(defer_msg, folded) : INF;

        for (int low_b = 0; low_b <= max_band && budget > 0; low_b += band_step) {
            int top_b = smaller(max_band, low_b + band_step - 1);
            int stop_b = top_b;
            int nfound = 0;
            // The best survivor may already have visited the verifier.
            // Only Gate counts unique offers against the user budget.
            const int rem_cap = verified ? 64 : 1;

            for (int r0 = 0; r0 < K && budget > 0; ++r0) {
                if (L.cost[r0] >= INF) continue;
                int first_d = L.cost[r0] - base_c;
                if (first_d > stop_b) continue;
                int id = int(L.roots[r0] & 0xFFFF);
                u8 need = u8(L.roots[r0] >> 16);
                int d = first_d, dep = 0;

                for (;;) {
                    if (--budget < 0) break;
                    if (d <= stop_b && id >= K) {
                        if (syn_mask && !((syn_mask[id] >> (need & 31)) & 1)) {
                            // Pruned by exact syndrome reachability!
                        } else if (!can_reach_root(id, r0)) {
                            // Pruned by exact closure reachability!
                        } else {
                            const auto &e = arc[id - K];
                            int alt_d = d + int(e.gap);
                            u8 alt_need = need ^ e.syn_delta;
                            bool can_alt = (alt_d <= stop_b) &&
                                           (!syn_mask || ((syn_mask[e.alt] >> (alt_need & 31)) & 1)) &&
                                           can_reach_root(e.alt, r0);
                            if (can_alt) {
                                L.path[dep++] = {u16(id - K), d, need};
                                id = e.alt;
                                d = alt_d;
                                need = alt_need;
                                continue;
                            }
                            id = e.best;
                            continue;
                        }
                    } else if (id == r0 && need == 0 && d >= low_b && d <= stop_b) {
                        int slot = (nfound == rem_cap) ? L.order[rem_cap - 1] : nfound++;
                        pack_msg(L.msgs[slot], L.path, dep, r0);
                        L.dist[slot] = d;
                        int p = nfound - 1;
                        while (p > 0 && L.dist[L.order[p - 1]] > d) {
                            L.order[p] = L.order[p - 1];
                            --p;
                        }
                        L.order[p] = u8(slot);
                        if (nfound == rem_cap) stop_b = L.dist[L.order[rem_cap - 1]] - 1;
                    }
                    if (!dep) break;
                    auto prev = L.path[--dep];
                    id = arc[prev.id].best;
                    d = prev.d;
                    need = prev.need;
                }
            }
            for (int i = 0; i < nfound; ++i) {
                int sl = L.order[i];
                if (!verified && has_defer) {
                    int cand_c = w.exact_q4_cost(L.msgs[sl], folded);
                    return gate.offer(defer_cost <= cand_c ? defer_msg : L.msgs[sl]);
                }
                if (gate.offer(L.msgs[sl])) {
                    return true;
                }
            }
            if (nfound == rem_cap || budget <= 0) break;
        }
        if (!verified && has_defer) return gate.offer(defer_msg);
        return false;
    }
};


} // namespace split
static __attribute__((noinline)) bool dualcut(const TrellisPlan &plan,const FoldedObs &obs,
                                                u8 *mem, Gate &gate) {
    using namespace split;
    View w;
    static_cast<TrellisPlan &>(w)=plan;
    for (int j=0;j<S_HALF;++j) w.labels[j]=u8(w.lut(j));
    Arena a{mem,32768};
    // Long frames have <=260 ticks with up to eight legs. The
    // punctured short frames have at most 603 ticks and 640 symbols.
    auto *folded=a.take<i16>(w.m*w.t);
    __builtin_memset(folded,0,w.m*w.t*sizeof(i16));
    for(int i=0;i<w.t;++i) {
        int z=w.base[i];
        for(unsigned f=w.legs[i];f;f&=f-1) folded[w.m*i+ctz32(f)]=obs.samples[z++];
    }
    const bool verified=gate.opts.verify_cb!=nullptr;
    u8 deferred[kBytes]{};
    bool has_defer=false;
    if(fast_wava_survivor(w,folded,obs.peak,a,gate,!verified,deferred,has_defer)) return true;
    const int effort=int(gate.opts.effort);

    int high=w.t<=170 ? 84 : 76;
    for(int pass=0;pass<(verified && effort>=2 ? 2 : 1);++pass) {
        gate.stage=verified ? (pass ? BOBCAT_EFFORT_BALANCED : BOBCAT_EFFORT_ULTRA_FAST) : gate.opts.effort;
        if(BiSplitEngine::run_single_cut(w,folded,obs.peak,a,pass*w.t/2,16,high,
                     pass ? 64000 : 96000,gate,has_defer,deferred)) return true;
        if (!pass && !gate.diag.verify_calls) {
            gate.stage = BOBCAT_EFFORT_ULTRA_FAST;
            if (w.n <= 640 && compact_run(w,obs,mem,gate,0)) return true;
            if (!gate.diag.verify_calls && gate.offer(deferred)) return true;
            if (w.n <= 640) {
                for(int i=0;i<w.t;++i) {
                    int z=w.base[i];
                    for(int j=0;j<w.m;++j)
                        folded[w.m*i+j]=(w.legs[i]>>j)&1 ? obs.samples[z++] : 0;
                }
            }
        }
        if(gate.diag.verify_calls>=gate.cap) return true;
    }
    return false;
}
