// SPDX-License-Identifier: BSD-3-Clause
namespace tbcc {
namespace extended {
// The same add/compare/select butterflies as the short trellis. Each half
// of an eight-output label indexes its own sixteen-byte table.
#if defined(__AVX512BW__) || defined(__AVX2__) || defined(__SSSE3__) || defined(__ARM_NEON) ||               \
    defined(__wasm_simd128__)
#if defined(__AVX512BW__)
constexpr int width = 64;
#elif defined(__AVX2__)
constexpr int width = 32;
#else
constexpr int width = 16;
#endif
using Vec = u8 __attribute__((vector_size(width)));
inline Vec load(const u8 *p) {
    Vec v;
    copy(&v, p, width);
    return v;
}
inline void put(u8 *p, Vec v) {
    copy(p, &v, width);
}
inline Vec splat(int x) {
    return Vec{} + u8(x);
}
inline Vec lookup(Vec t, Vec idx) {
#if defined(__AVX512BW__)
    return (Vec)_mm512_shuffle_epi8((__m512i)t, (__m512i)idx);
#elif defined(__AVX2__)
    return (Vec)_mm256_shuffle_epi8((__m256i)t, (__m256i)idx);
#elif defined(__SSSE3__)
    return (Vec)_mm_shuffle_epi8((__m128i)t, (__m128i)idx);
#elif defined(__ARM_NEON)
    return vqtbl1q_u8(t, idx);
#else
    return (Vec)wasm_i8x16_swizzle((v128_t)t, (v128_t)idx);
#endif
}
inline Vec broadcast(const u8 *p) {
#if defined(__AVX512BW__)
    return (Vec)_mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)p));
#elif defined(__AVX2__)
    return (Vec)_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)p));
#else
    return load(p);
#endif
}
inline u64 mask_of(Vec v) {
#if defined(__AVX512BW__)
    return _mm512_movepi8_mask((__m512i)v);
#elif defined(__AVX2__)
    return u32(_mm256_movemask_epi8((__m256i)v));
#elif defined(__SSSE3__)
    return _mm_movemask_epi8((__m128i)v);
#elif defined(__ARM_NEON)
    const Vec b = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
    return vaddv_u8(vget_low_u8(v & b)) + 256u * vaddv_u8(vget_high_u8(v & b));
#else
    return wasm_i8x16_bitmask((v128_t)v);
#endif
}
template <class T, T... J> struct Sequence {};
template <int h, int... J> inline Vec zip(Vec a, Vec b, Sequence<int, J...>) {
    return __builtin_shufflevector(a, b, ((J + h * width) / 2 + (J & 1) * width)...);
}
template <int h, int... J> inline Vec unzip(Vec a, Vec b, Sequence<int, J...>) {
    return __builtin_shufflevector(a, b, (2 * J + h)...);
}
#ifdef __clang__
using Lanes = __make_integer_seq<Sequence, int, width>;
#else
template <int N> using Make = Sequence<int, __integer_pack(N)...>;
using Lanes = Make<width>;
#endif
inline Vec sum(Vec a, Vec b) {
#if defined(__AVX512BW__)
    return (Vec)_mm512_adds_epu8((__m512i)a, (__m512i)b);
#elif defined(__AVX2__)
    return (Vec)_mm256_adds_epu8((__m256i)a, (__m256i)b);
#elif defined(__SSSE3__)
    return (Vec)_mm_adds_epu8((__m128i)a, (__m128i)b);
#elif defined(__ARM_NEON)
    return vqaddq_u8(a, b);
#else
    return (Vec)wasm_u8x16_add_sat((v128_t)a, (v128_t)b);
#endif
}
inline Vec mn(Vec a, Vec b) {
    return a < b ? a : b;
}
inline int least(Vec a) {
#if defined(__AVX512BW__)
    const auto x = (__m512i)a;
    const auto h = _mm256_min_epu8(_mm512_castsi512_si256(x), _mm512_extracti64x4_epi64(x, 1));
    const auto v = _mm_min_epu8(_mm256_castsi256_si128(h), _mm256_extracti128_si256(h, 1));
    const auto pairs = _mm_min_epu8(v, _mm_srli_epi16(v, 8));
    return _mm_extract_epi16(_mm_minpos_epu16(pairs), 0);
#elif defined(__AVX2__)
    const auto v = _mm_min_epu8(_mm256_castsi256_si128((__m256i)a), _mm256_extracti128_si256((__m256i)a, 1));
    const auto pairs = _mm_min_epu8(v, _mm_srli_epi16(v, 8));
    return _mm_extract_epi16(_mm_minpos_epu16(pairs), 0);
#elif defined(__ARM_NEON)
    return vminvq_u8(a);
#else
    int x = 255;
    for (int i = 0; i < width; ++i)
        x = min2(x, a[i]);
    return x;
#endif
}
#endif
inline int normalize_row(u8 *x, int s, int known = -1) {
    int off = 255;
#if defined(__AVX512BW__) || defined(__AVX2__) || defined(__SSSE3__) || defined(__ARM_NEON) ||               \
    defined(__wasm_simd128__)
    if (known >= 0)
        off = known;
    else {
        Vec a = splat(255), b = a;
        for (int j = 0; j < s; j += 2 * width) {
            a = mn(a, load(x + j));
            b = mn(b, load(x + j + width));
        }
        off = least(mn(a, b));
    }
    if (off)
        for (int j = 0; j < s; j += width) {
            Vec v = load(x + j);
#ifdef __AVX512BW__
            auto keep = _mm512_cmpneq_epi8_mask((Z)v, _mm512_set1_epi8(-1));
            put(x + j, (Vec)_mm512_mask_sub_epi8((Z)v, keep, (Z)v, _mm512_set1_epi8(off)));
#else
            put(x + j, v - ((Vec)(v != splat(255)) & splat(off)));
#endif
        }
#else
    if (known >= 0)
        off = known;
    else {
        int p = 255, q = 255, r = 255;
        for (int j = 0; j < s; j += 4) {
            off = min2(off, x[j]);
            p = min2(p, x[j + 1]);
            q = min2(q, x[j + 2]);
            r = min2(r, x[j + 3]);
        }
        off = min2(min2(off, p), min2(q, r));
    }
    if (off)
        for (int j = 0; j < s; j++)
            x[j] -= off & -(x[j] != 255);
#endif
    return off;
}
struct Row {
    int s;
    u8 *sym, *plane, *alt;
    const u8 *prefix;
    u64 *active;
    int limit;
    template <bool reverse, bool emit, bool eight>
    __attribute__((noinline)) void sweep(const Branch &b, const u8 *__restrict a, u8 *__restrict z) const {
        const int h = s / 2;
#if defined(__AVX512BW__) || defined(__AVX2__) || defined(__SSSE3__) || defined(__ARM_NEON) ||               \
    defined(__wasm_simd128__)
        Vec tab = broadcast(b.lo), hi = {};
        if constexpr (eight)
            hi = broadcast(b.hi);
#ifdef __AVX512BW__
#pragma GCC unroll 2
#endif
        for (int j = 0; j < h; j += width) {
            Vec l, r;
            if constexpr (reverse) {
                Vec x = load(a + 2 * j), y = load(a + 2 * j + width);
#ifdef __AVX512BW__
                Z even, odd;
                tbcc::unzip((Z)x, (Z)y, even, odd);
                l = (Vec)even;
                r = (Vec)odd;
#else
                l = unzip<0>(x, y, Lanes{});
                r = unzip<1>(x, y, Lanes{});
#endif
            } else {
                l = load(a + j);
                r = load(a + h + j);
            }
            Vec idx = load(sym + j), x = lookup(tab, idx & splat(15));
            if constexpr (eight)
                x += lookup(hi, idx >> 4);
            Vec y = splat(b.mag) - x;
            Vec p = sum(l, x), q = sum(r, y), d = sum(l, y), e = sum(r, x);
            Vec u = mn(p, q), v = mn(d, e);
            if constexpr (reverse) {
                put(z + j, u);
                put(z + h + j, v);
            } else {
#ifdef __AVX512BW__
                tbcc::zip(z + 2 * j, (Z)u, (Z)v);
#else
                put(z + 2 * j, zip<0>(u, v, Lanes{}));
                put(z + 2 * j + width, zip<1>(u, v, Lanes{}));
#endif
            }
            if constexpr (emit) {
                auto store = [&](int k, Vec p0, Vec q0, Vec least) {
#ifdef __AVX512BW__
                    u64 mask = _mm512_cmplt_epu8_mask((Z)q0, (Z)p0);
#else
                    u64 mask = mask_of((Vec)(q0 < p0));
#endif
                    copy(plane + k / 8, &mask, width / 8);
                    if constexpr (reverse) {
                        put(alt + k, p0 > q0 ? p0 : q0);
#ifdef __AVX512BW__
                        u64 pass = _mm512_cmple_epu8_mask((Z)sum(load(prefix + k), least), (Z)splat(limit));
#else
                        u64 pass = mask_of((Vec)(sum(load(prefix + k), least) <= splat(limit)));
#endif
                        copy((u8 *)active + k / 8, &pass, width / 8);
                    }
                };
                store(j, p, q, u);
                store(h + j, d, e, v);
            }
        }
#else
        if constexpr (emit) {
            clear(plane, s / 8);
            if constexpr (reverse)
                clear(active, s / 8);
        }
        for (int j = 0; j < h; j++) {
            int x = b.lo[sym[j] & 15];
            if constexpr (eight)
                x += b.hi[sym[j] >> 4];
            if constexpr (!emit) {
                int l = a[reverse ? 2 * j : j], r = a[reverse ? 2 * j + 1 : h + j];
                int y = b.mag - x;
                z[reverse ? j : 2 * j] = min2(255, min2(l + x, r + y));
                z[reverse ? j + h : 2 * j + 1] = min2(255, min2(l + y, r + x));
                continue;
            }
            for (int u = 0; u < 2; u++) {
                int k = j + u * h, c = u ? b.mag - x : x;
                int p = min2(255, a[reverse ? 2 * j : j] + c),
                    q = min2(255, a[reverse ? 2 * j + 1 : h + j] + b.mag - c);
                int least = min2(p, q);
                z[reverse ? k : 2 * j + u] = least;
                if constexpr (emit) {
                    plane[k / 8] |= u8((q < p) << (k & 7));
                    if constexpr (reverse) {
                        alt[k] = p > q ? p : q;
                        if (prefix[k] + least <= limit)
                            flip((u8 *)active, k);
                    }
                }
            }
        }
#endif
    }
    template <bool back, bool emit = false>
    inline void step(const Branch &b, const u8 *a, u8 *z, int m) const {
        if (m == 4)
            sweep<back, emit, false>(b, a, z);
        else
            sweep<back, emit, true>(b, a, z);
    }
    void labels(const Plan &w) {
        u8 inner[64];
        for (int i = 0; i < 64; i++)
            inner[i] = w.label(2 * i);
        for (int j = 0; j < s / 2; j += 64) {
            int hi = w.label(2 * j);
            for (int i = 0; i < 64; i++)
                sym[j + i] = inner[i] ^ hi;
        }
    }
};
struct Arena {
    u8 *base;
    int bytes, used = 0;
    template <class T> T *take(int n) {
        used = (used + 63) & ~63;
        assert(used + int(sizeof(T)) * n <= bytes);
        auto result = (T *)(base + used);
        used += sizeof(T) * n;
        return result;
    }
};
struct Delivery {
    const Plan &w;
    u8 *out;
    Verify fn;
    void *ctx;
    int calls = 0;
    u8 *previous = nullptr;
    bool offer(const u8 *m) {
        int bytes = (w.k + 7) / 8;
        if (fn) {
            if (previous && !__builtin_memcmp(previous, m, bytes))
                return false;
            calls++;
            if (!fn(m, ctx))
                return false;
        }
        copy(out, m, bytes);
        return true;
    }
};
struct Event {
    u16 a, b, tick, change;
    u8 gap, base;
};
struct Path {
    u16 id, need;
    u8 rem;
};
struct Choice {
    int metric, state;
    u8 toggle[ticks / 8];
};
struct Search {
    const Plan &w;
    const i8 *q;
    Delivery &delivery;
    int tier;
    int s = w.s, t = w.t, cut = 0, K = 0;
    Row row{s, nullptr, nullptr, nullptr, nullptr, nullptr, 0};
    Branch *obs = nullptr;
    u8 *charge = nullptr, *terminal = nullptr, *planes = nullptr;
    int *rank = nullptr, *offset = nullptr;
    Event *events = nullptr;
    int count = 0, threshold = 0;
    bool rescore = false, deferred = false, expand = false;
    int capacity = 2048, missed = 255;
    static constexpr u32 invalid = 0xffffffffu;
    int index(int i) const {
        int j = cut + i;
        return j >= t ? j - t : j;
    }
    const Branch &at(int i) const { return obs[index(i)]; }
    u8 *plane(int i) const { return planes + i * (s / 8); }
    static int mass(const u8 *l, const u8 *r, int s) {
        int best = 511, z = 0;
#ifdef __AVX512BW__
        Vec low = splat(255);
        for (int i = 0; i < s; i += 64)
            low = mn(low, sum(load(l + i), load(r + i)));
        best = least(low);
        if (best <= 195) {
            __m512i acc = _mm512_setzero_si512();
            for (int i = 0; i < s; i += 64) {
                Vec cost = sum(load(l + i), load(r + i));
                auto value = _mm512_subs_epu8((__m512i)splat(best + 60), (__m512i)cost);
                acc = _mm512_add_epi64(acc, _mm512_sad_epu8(value, _mm512_setzero_si512()));
            }
            return _mm512_reduce_add_epi64(acc);
        }
        best = 511;
#endif
        for (int i = 0; i < s; i++)
            best = min2(best, l[i] + r[i]);
        for (int i = 0; i < s; i++)
            if (l[i] + r[i] < best + 60)
                z += best + 60 - l[i] - r[i];
        return z;
    }
    // Shortlist entering registers from both open ends of a warm interval.
    // Opposite biases cancel for every closed path.
    __attribute__((noinline)) void choose(Arena a) {
        int span = min2(t - 1, 64 + 32 * tier), warm = min2(t, 40 + 8 * tier),
            cuts = min2(span + 1, 5 + 2 * tier);
        int mx = -1, z = 0, window = min2(t, 2 * w.v);
        for (int i = 0; i < t + window - 1; i++) {
            z += obs[i % t].mag;
            if (i >= window)
                z -= obs[i - window].mag;
            if (i >= window - 1 && z > mx) {
                mx = z;
                cut = (i + 1 - window / 2 + t - span / 2) % t;
            }
        }
        if (w.period < w.n) {
            constexpr int quarter[] = {0, 2, 1, 3};
            cut = (cut + quarter[tier] * t / 4) % t;
        }
        auto x = a.take<u8>(s), y = a.take<u8>(s), f = a.take<u8>(s * cuts), r = a.take<u8>(s);
        clear(x, s);
        int j = 0, sample = 0;
        for (int i = -warm; i <= span; i++) {
            if (j < cuts && i == sample) {
                copy(f + j * s, x, s);
                ++j;
                sample = j * span / (cuts - 1);
            }
            if (i == span)
                break;
            row.step<false>(at(i < 0 ? t + i : i), x, y, w.m);
            swap_values(x, y);
            if ((i + 1) % 4 == 0)
                normalize_row(x, s);
        }
        int least = 0x7fffffff, shift = 0;
        sample = span;
        const u8 *l = f;
        clear(x, s);
        for (int i = span + warm - 1; i >= 0; i--) {
            row.step<true>(at(i >= t ? i - t : i), x, y, w.m);
            swap_values(x, y);
            if (i % 4 == 0)
                normalize_row(x, s);
            if (i != sample)
                continue;
            auto here = f + (--j) * s;
            sample = (j - 1) * span / (cuts - 1);
            int score = mass(here, x, s);
            if (score < least) {
                least = score;
                shift = i;
                l = here;
                copy(r, x, s);
            }
        }
        cut = index(shift);
        auto hist = a.take<int>(511);
        clear(hist, 511 * 4);
        for (int i = 0; i < s; i++)
            hist[l[i] + r[i]]++;
        int n = 0, last = 0;
        while (n < K) {
            int num = hist[last];
            hist[last++] = n;
            n += num;
        }
        for (int i = 0; i < s; i++) {
            int d = l[i] + r[i];
            if (d < last) {
                int b = hist[d]++;
                if (b < K)
                    rank[b] = i;
            }
        }
        int lo = 127, hi = -127;
        auto bias = [&](int x) { return (l[x] - r[x]) / 2; };
        for (int i = 0; i < K; i++) {
            int b = bias(rank[i]);
            lo = min2(lo, b);
            if (b > hi)
                hi = b;
        }
        __builtin_memset(charge, 255, s);
        __builtin_memset(terminal, 255, s);
        for (int i = 0; i < K; i++) {
            int x0 = rank[i];
            charge[x0] = bias(x0) - lo;
            terminal[x0] = hi - bias(x0);
        }
    }
    // One circular pass with short warmup and overrun before constructing
    // the two-sided search. Verify both closure and the full syndrome.
    __attribute__((noinline)) bool survivor(Arena a) {
        auto x = a.take<u8>(s), y = a.take<u8>(s);
        const int warm = min2(32, t);
        auto extra = a.take<u8>(warm * (s / 8));
        clear(x, s);
        for (int i = -warm; i < t + warm; i++) {
            int u = i < 0 ? t + i : i < t ? i : i - t;
            // Warm-up decisions are never read during traceback.
            if (i < 0)
                row.step<false>(obs[u], x, y, w.m);
            else {
                row.plane = i < t ? plane(i) : extra + u * (s / 8);
                row.step<false, true>(obs[u], x, y, w.m);
            }
            swap_values(x, y);
            if (((i + 1) & (w.period < w.n ? 3 : 7)) == 0 && normalize_row(x, s) == 255)
                return false;
        }
        int best = 255, start = -1;
#ifdef __AVX512BW__
        Vec low = splat(255);
        for (int j = 0; j < s; j += 64)
            low = mn(low, load(x + j));
        best = least(low);
#else
        for (int j = 0; j < s; j++)
            best = min2(best, x[j]);
#endif
        for (int j = 0; j < s; j++)
            if (x[j] == best) {
                start = j;
                break;
            }
        if (start < 0 || best == 255)
            return false;
        int endpoint = start;
        for (int i = warm - 1; i >= 0; i--) {
            int bit0 = start & 1;
            start = (start >> 1) + s / 2 * bit(extra + i * (s / 8), (start >> 1) + bit0 * s / 2);
        }
        int state = start, syn = 0;
        u8 msg[64] = {};
        for (int i = t - 1; i >= 0; i--) {
            int b = state & 1, j = index(i);
            if (j < w.k && b)
                flip(msg, j);
            syn ^= w.col[j] & -b;
            state = (state >> 1) + s / 2 * bit(plane(i), (state >> 1) + b * s / 2);
        }
        if (state != start || syn)
            return false;
        if (rescore && w.k >= 128) {
            // Check for a competing overrun endpoint within one
            // quantized unit. Save this valid word even if the graph
            // cannot retain a complete path at the selected cut.
            x[endpoint] = 255;
            int other = normalize_row(x, s);
            if (other < 255 && other <= best + 1) {
                deferred = true;
                copy(remember, msg, (w.k + 7) / 8);
                return false;
            }
        }
        if (delivery.offer(msg))
            return true;
        delivery.previous = remember;
        copy(remember, msg, (w.k + 7) / 8);
        return false;
    }
    u8 remember[64]{};
    // A link holds an event index and the syndrome of the winning suffix.
    // Only states inside the retained band propagate a link. A stamp guards
    // against recycled rows, including with ties and saturated byte metrics.
    // Nine stamp bits cover all ticks, leaving twelve bits for event IDs.
    static_assert(ticks < 511);
    static u32 pack(int tick, int syn, int id) { return (u32(tick) << 23) | (u32(syn) << 12) | u32(id); }
    static int node(u32 link) { return link & 4095; }
    static int syndrome(u32 link) { return (link >> 12) & 2047; }
    static bool live(u32 link, int tick) { return (link >> 23) == u32(tick); }
#if defined(__AVX512BW__)
    using Index = u32;
    u16 *freq = nullptr;
#else
    using Index = u16;
#endif
    __attribute__((noinline)) void prune(int limit, u32 *links, Index *map, int tick) {
        (void)tick;
        // Drop complete upper buckets. Redirect removed forks to their winner.
#if !defined(__AVX512BW__)
        u16 freq[128] = {};
        for (int j = K; j < count; j++)
            freq[events[j].base]++;
#endif
        int n = count;
        while (n > limit)
            n -= freq[threshold--];
        n = K;
        for (int j = 0; j < K; j++)
            map[j] = j;
        const int end = count, band = threshold;
        auto table = events;
        for (int j = K; j < end; j++) {
            auto e = table[j];
            e.a = map[e.a];
            e.b = map[e.b];
#if defined(__AVX512BW__)
            // Children precede their parent. A discarded fork redirects
            // to its winner and leaves this output slot for the next fork.
            bool keep = e.base <= band;
            map[j] = keep ? n : e.a;
            table[n] = e;
            n += keep;
        }
        // Only current links can be read again. The other slots can
        // still carry a stamp and index from an older, larger event set.
        for (int j = 0; j < s; j += 16) {
            auto v = _mm512_loadu_si512(links + j);
            auto live = _mm512_cmpeq_epi32_mask(_mm512_srli_epi32(v, 23), _mm512_set1_epi32(tick));
            auto mask = _mm512_set1_epi32(4095);
            auto id = _mm512_and_si512(v, mask);
            auto remap = _mm512_mask_i32gather_epi32(_mm512_setzero_si512(), live, id, map, 4);
            auto updated = _mm512_or_si512(_mm512_andnot_si512(mask, v), remap);
            _mm512_mask_storeu_epi32(links + j, live, updated);
        }
#else
            if (e.base <= band) {
                map[j] = n;
                table[n++] = e;
            } else
                map[j] = e.a;
        }
        for (int j = 0; j < s; j++)
            if (links[j] != invalid)
                links[j] = (links[j] & ~4095u) | map[node(links[j])];
#endif
        count = n;
    }
#if defined(__AVX512BW__)
    // Propagate the winning links in parallel. Only forks that can enter
    // the event list need the scalar walk, in their original state order.
    inline u64 winners(int base, int i, u32 col, u64 active, const u32 *next, u32 *head) const {
        u64 decisions;
        copy(&decisions, row.plane + base / 8, sizeof decisions);
        const auto even = _mm512_setr_epi32(0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30);
        const auto stamp = _mm512_set1_epi32(i << 23);
        const auto tick = _mm512_set1_epi32(i + 1);
        const auto *src = next + ((2 * base) & (s - 1));
        u64 valid_pair = 0;
        for (int j = 0; j < 64; j += 16) {
            auto choice = __mmask16(decisions >> j);
            auto lo = _mm512_loadu_si512(src + 2 * j);
            auto hi = _mm512_loadu_si512(src + 2 * j + 16);
            auto index = _mm512_mask_add_epi32(even, choice, even, _mm512_set1_epi32(1));
            auto win = _mm512_permutex2var_epi32(lo, index, hi);
            auto lose = _mm512_permutex2var_epi32(lo, _mm512_xor_si512(index, _mm512_set1_epi32(1)), hi);
            auto valid = _mm512_cmpeq_epi32_mask(_mm512_srli_epi32(win, 23), tick);
            auto other = _mm512_cmpeq_epi32_mask(_mm512_srli_epi32(lose, 23), tick);
            valid_pair |= u64(valid & other) << j;
            win = _mm512_mask_xor_epi32(win, choice, win, _mm512_set1_epi32(col));
            win = _mm512_or_si512(stamp, _mm512_and_si512(win, _mm512_set1_epi32((1 << 23) - 1)));
            _mm512_mask_storeu_epi32(head + base + j, __mmask16(active >> j),
                                     _mm512_mask_mov_epi32(_mm512_set1_epi32(-1), valid, win));
        }
        Vec d = sum(load(row.alt + base), load(row.prefix + base));
        return valid_pair & active & mask_of((Vec)(d <= splat(row.limit)));
    }
#endif
    // Use one checkpoint per eight rows, overwritten by traceback decisions
    // only after the prefix rows in the corresponding interval are replayed.
    __attribute__((noinline)) bool build(Arena a, u32 *roots, int *cost) {
        auto x = a.take<u8>(s), y = a.take<u8>(s), bank = a.take<u8>(8 * s);
        auto next = a.take<u32>(s), head = a.take<u32>(s);
        row.alt = a.take<u8>(s);
        row.active = a.take<u64>(s / 64);
        auto map = a.take<Index>(capacity);
#if defined(__AVX512BW__)
        // Pruning only discards whole high buckets, never a subset of
        // one. Lower counts are still exact after the threshold drops.
        freq = a.take<u16>(128);
        clear(freq, 128 * sizeof(u16));
#endif
        copy(x, charge, s);
        offset[0] = 0;
        for (int i = 0; i < t; i++) {
            if (!(i & 7))
                copy(plane(i), x, s);
            row.step<false>(at(i), x, y, w.m);
            swap_values(x, y);
            int off = (i & 3) == 3 ? normalize_row(x, s) : 0;
            if (off == 255)
                return false;
            offset[i + 1] = offset[i] + off;
        }
        int best = 255;
        __builtin_memset(next, 255, 4 * s);
        __builtin_memset(head, 255, 4 * s);
        for (int h = 0; h < K; h++) {
            int z = rank[h];
            best = min2(best, x[z] + terminal[z]);
            next[z] = pack(t, 0, h);
        }
        if (best == 255)
            return false;
        best += offset[t];
        copy(x, terminal, s);
        count = K;
        int bo = 0;
        for (int top = t; top;) {
            int start = (top - 1) & ~7;
            copy(bank, plane(start), s);
            for (int i = start; i + 1 < top; i++) {
                auto src = bank + (i - start) * s;
                row.step<false>(at(i), src, src + s, w.m);
                // The prefix pass already found this exact minimum.
                if ((i & 3) == 3)
                    normalize_row(src + s, s, offset[i + 1] - offset[i]);
            }
            for (int i = top - 1; i >= start; i--) {
                if (count >= capacity - 148)
                    prune(capacity - 548, next, map, i + 1);
                int adjust = offset[i] + bo - best;
                if (adjust > 0 || threshold < 0)
                    return false;
                row.limit = min2(254, threshold - adjust);
                row.prefix = bank + (i - start) * s;
                row.plane = plane(i);
                row.step<true, true>(at(i), x, y, w.m);
                const u32 col = w.col[index(i)] << 12;
                for (int g = 0; g < s / 64; g++) {
                    u64 bits = row.active[g];
#if defined(__AVX512BW__)
                    if (!bits)
                        continue;
                    bits = winners(64 * g, i, col, bits, next, head);
                    // Both suffixes are live and the alternative is in band.
                    // Winners were already propagated, including beyond capacity.
                    for (; bits && count < capacity; bits &= bits - 1) {
                        int z = g * 64 + first_set64(bits);
                        int d = row.alt[z] + row.prefix[z] + adjust;
                        int gap = row.alt[z] - y[z];
                        if (d < gap)
                            continue;
                        ++freq[d];
                        int b = bit(row.plane, z);
                        int p = (2 * z & (s - 1)) + (b ^ 1);
                        u32 win = head[z], lose = next[p];
                        events[count] = {u16(node(win)), u16(node(lose)), u16(i),
                                         u16(syndrome(win ^ lose ^ (b ? 0 : col))),
                                         u8(gap), u8(d)};
                        head[z] = (win & ~4095u) | u32(count++);
                    }
                    if (bits && rescore && adjust >= -254) {
                        Vec pre = load(row.prefix + 64 * g);
                        Vec win = sum(pre, load(y + 64 * g));
                        Vec alt = sum(pre, load(row.alt + 64 * g));
                        // d >= gap iff prefix + winner >= -adjust.
                        bits &= mask_of((Vec)(win >= splat(-adjust)));
                        Vec d = (Vec)_mm512_mask_mov_epi8(_mm512_set1_epi8(-1), bits, (Z)alt);
                        if (bits)
                            missed = min2(missed, least(d) + adjust);
                    }
#else
                    for (; bits; bits &= bits - 1) {
                        int z = g * 64 + first_set64(bits), b = bit(row.plane, z);
                        int p = 2 * z & (s - 1);
                        u32 win = next[p + b], lose = next[p + 1 - b];
                        head[z] = invalid;
                        if (!live(win, i + 1))
                            continue;
                        if (b)
                            win ^= col;
                        else
                            lose ^= col;
                        int id = node(win), d = row.alt[z] + row.prefix[z];
                        if (d <= row.limit && live(next[p + 1 - b], i + 1)) {
                            int gap = row.alt[z] - y[z];
                            if (d + adjust >= gap && count == capacity)
                                missed = min2(missed, d + adjust);
                            else if (d + adjust >= gap) {
                                events[count] = {u16(id), u16(node(lose)), u16(i), u16(syndrome(win ^ lose)),
                                                 u8(gap), u8(d + adjust)};
                                id = count++;
                            }
                        }
                        head[z] = pack(i, syndrome(win), id);
                    }
#endif
                }
                swap_values(next, head);
                swap_values(x, y);
                if (i && !(i & 3))
                    bo += normalize_row(x, s);
            }
            top = start;
        }
        for (int h = 0; h < K; h++) {
            int z = rank[h];
            roots[h] = next[z];
            cost[h] = x[z] + charge[z] + bo - best;
        }
        return true;
    }
    // Project the suffix syndrome onto six bits for an admissible bound.
    // The leaf test always checks the full syndrome and the entering state.
    template <int width> __attribute__((noinline)) void prepare(u8 *dp) {
        __builtin_memset(dp, 255, width * K);
        for (int h = 0; h < K; h++)
            dp[width * h] = 0;
        const int end = count;
        auto table = events;
        for (int j = K; j < end; j++) {
            auto e = table[j];
            auto a = dp + width * e.a, b = dp + width * e.b, z = dp + width * j;
            int delta = e.change & 63;
#if defined(__SSSE3__)
            const __m128i idx =
                _mm_xor_si128(_mm_set1_epi8(delta & 15),
                              _mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15));
            for (int i = 0; i < width; i += 16) {
                auto alt = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(b + (i ^ (delta & 48)))), idx);
                auto best = _mm_min_epu8(_mm_loadu_si128((const __m128i *)(a + i)),
                                         _mm_adds_epu8(alt, _mm_set1_epi8(e.gap)));
                _mm_storeu_si128((__m128i *)(z + i), best);
            }
#else
            for (int i = 0; i < width; i++)
                z[i] = min2(a[i], b[i ^ delta] + e.gap);
#endif
        }
    }
    // Repeated rings use a common scale for byte metrics. Compare close
    // closed paths on the original Q4 observations, counting only positions
    // where their transmitted symbols differ. Keep the first path on ties.
    __attribute__((noinline)) int best_closed(const Choice *choices, const int *order, int used) const {
        u8 first[ticks];
        int best = 0, low = 0;
        if (!deferred)
            used = min2(used, 8);
        for (int j = 0; j < used; ++j) {
            const Choice &c = choices[order[j]];
            if (!deferred && c.metric > choices[order[0]].metric + 12)
                break;
            int x = c.state, delta = 0;
            for (int i = 0; i < t; ++i) {
                int b = bit(plane(i), x) ^ bit(c.toggle, i);
                int sym = row.sym[x & (s / 2 - 1)] ^ (255 * (b ^ (x >> (w.v - 1))));
                x = (2 * x + b) & (s - 1);
                if (!j) {
                    first[i] = u8(sym);
                    continue;
                }
                for (unsigned d = sym ^ first[i]; d; d &= d - 1) {
                    int h = first_set32(d);
                    int sign = (sym >> h & 1) ? 1 : -1;
                    for (int z = 8 * index(i) + h; z < w.n; z += w.period)
                        delta += sign * q[w.position(z)];
                }
            }
            if (delta < low) {
                best = j;
                low = delta;
            }
        }
        return best;
    }
    __attribute__((noinline)) bool improves(const u8 *msg) const {
        u8 a[256], b[256];
        w.send(remember, a);
        w.send(msg, b);
        int delta = 0;
        for (int j = 0; j < (w.n + 7) / 8; ++j)
            for (unsigned diff = a[j] ^ b[j]; diff; diff &= diff - 1) {
                int i = first_set32(diff);
                delta += (b[j] >> i & 1) ? q[j * 8 + i] : -q[j * 8 + i];
            }
        return delta < 0;
    }
    __attribute__((noinline)) bool select(Arena a, const u32 *roots, const int *cost) {
        // All suffix syndromes fit in 16 or 32 slots for short checks.
        int stride = min2(64, 1 << w.r);
        auto dp = a.take<u8>(count * stride);
        if (stride == 16)
            prepare<16>(dp);
        else if (stride == 32)
            prepare<32>(dp);
        else
            prepare<64>(dp);
        auto path = a.take<Path>(t);
        auto choices = a.take<Choice>(64);
        int order[64], used = 0;
        int cap = delivery.fn ? 64 : 1;
        constexpr int quotas[] = {3000, 8700, 26000, 48000};
        int remaining = quotas[tier], limit = threshold;
        int prev = -1;
        for (int pass = 0; pass < 2; pass++) {
            if (pass && used == cap)
                break;
            limit = pass ? threshold : min2(threshold, 31);
            int band = limit;

            for (int h = 0; h < K && remaining > 0; h++) {
                if (!live(roots[h], 0) || cost[h] < 0 || cost[h] > limit)
                    continue;
                int need = syndrome(roots[h]), id = node(roots[h]), depth = 0, d = cost[h];
                for (;;) {
                    if (--remaining < 0)
                        break;
                    if (id < K) {
                        if (id == h && !need && d <= limit && d > prev) {
                            int ci = used == cap ? order[cap - 1] : used++;
                            auto &c = choices[ci];
                            c.metric = d;
                            c.state = rank[h];
                            clear(c.toggle, sizeof c.toggle);
                            for (int j = 0; j < depth; j++)
                                flip(c.toggle, events[path[j].id].tick);
                            int u = used - 1;
                            while (u && choices[order[u - 1]].metric > d) {
                                order[u] = order[u - 1];
                                u--;
                            }
                            order[u] = ci;
                            if (used == cap)
                                limit = choices[order[cap - 1]].metric - 1;
                        }
                    } else if (dp[stride * id + (need & 63)] + d <= limit) {
                        auto e = events[id];
                        if (d + e.gap + dp[stride * e.b + ((need ^ e.change) & 63)] <= limit) {
                            assert(depth < t);
                            path[depth++] = {u16(id), u16(need), u8(d)};
                            need ^= e.change;
                            id = e.b;
                            d += e.gap;
                        } else
                            id = e.a;
                        continue;
                    }
                    if (!depth)
                        break;
                    auto f = path[--depth];
                    id = events[f.id].a;
                    need = f.need;
                    d = f.rem;
                }
            }
            prev = band;
        }
        if (rescore && used > 1 && (deferred || choices[order[1]].metric <= choices[order[0]].metric + 12))
            swap_values(order[0], order[best_closed(choices, order, used)]);
        for (int j = 0; j < used && delivery.calls < 64; j++) {
            const Choice &c = choices[order[j]];
            u8 msg[64] = {};
            int x = c.state, syn = 0;
            for (int i = 0; i < t; i++) {
                int b = bit(plane(i), x) ^ bit(c.toggle, i), pos = index(i);
                syn ^= w.col[pos] & -b;
                if (pos < w.k && b)
                    flip(msg, pos);
                x = (2 * x + b) & (s - 1);
            }
            assert(!syn && x == c.state);
            // A crowded row can fill before the next bucket prune.
            // Retry only if a discarded fork could beat this path.
            if (rescore && !deferred && capacity == 2048 && w.k >= 128 && missed + 3 < c.metric) {
                copy(remember, msg, (w.k + 7) / 8);
                deferred = expand = true;
                return false;
            }
            if (deferred) {
                if (!__builtin_memcmp(remember, msg, (w.k + 7) / 8) || !improves(msg))
                    return delivery.offer(remember);
            }
            if (delivery.offer(msg))
                return true;
        }
        return false;
    }
    __attribute__((noinline)) bool run(Arena a, bool retry) {
        // long_trellis enters verified tiers consecutively from zero.
        // Leave room for clean() to rebuild its t rows or packed word
        // before another tier, then keep all tier-independent data ahead
        // of the variable-sized rank and traceback allocations.
        a.take<u32>(ticks);
        auto saved = a.take<u8>(1 + 32);
        obs = a.take<Branch>(t);
        row.sym = a.take<u8>(s / 2);
        if (!retry) {
            int maximum = w.peak(q);
            for (int i = 0; i < t; i++)
                w.observe(i, q, obs[i], maximum);
            row.labels(w);
        }
        constexpr int starts[] = {6, 12, 18, 32};
        // Only short rings can fit within the 64-step warm interval.
        // A broad starting list on longer rings crowds out later retries.
        K = w.period < w.n && t <= 64 ? 48 + 24 * tier : starts[tier];
        charge = a.take<u8>(s);
        terminal = a.take<u8>(s);
        rank = a.take<int>(K);
        Arena early = a;
        planes = a.take<u8>(((t + 7) / 8) * s);
        if (!retry) {
            if (survivor(a))
                return true;
            saved[0] = delivery.previous != nullptr;
            if (saved[0])
                copy(saved + 1, remember, (w.k + 7) / 8);
        } else if (saved[0]) {
            // Let the gate handle duplicates and pins exactly as before.
            if (delivery.offer(saved + 1))
                return true;
            delivery.previous = saved + 1;
        }
        choose(early);
        offset = a.take<int>(t + 1);
        constexpr int bands[] = {54, 64, 73, 81};
        // A deferred survivor is already closed. Only close rivals
        // are worth retaining in the comparison graph.
        threshold = deferred ? 12 : bands[tier];
        auto roots = a.take<u32>(K);
        auto cost = a.take<int>(K);
        Arena graph = a;
        events = a.take<Event>(capacity);
        if (build(a, roots, cost) && select(a, roots, cost))
            return true;
        if (!expand)
            return deferred && delivery.offer(remember);
        // Retain more forks at the same cut. For a verified request
        // all original proposals have failed, and the public gate
        // retains its history. For a deferred word keep it on ties.
        capacity = 4096;
        a = graph;
        events = a.take<Event>(capacity);
        threshold = deferred ? 32 : bands[tier];
        delivery.calls = 0;
        if (build(a, roots, cost) && select(a, roots, cost))
            return true;
        return deferred && delivery.offer(remember);
    }
};
// Trace one complete turn in overlapping windows. Replay the exact 32-step
// circular survivor first, then evaluate endpoints at cut 0 and odd circular
// cuts while keeping each lower effort tier an exact proposal prefix.
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
__attribute__((noinline))
#endif
inline void compact_trace(const Plan &w, const i8 *q, int maximum, Arena a, int enabled, int cut,
                          bool circular, u8 *msgs, int *state, int *end, int *syn) {
    constexpr int candidates = 16, stride = 32;
    int s = w.s, t = w.t;
    Row row{s, nullptr, nullptr, nullptr, nullptr, nullptr, 0};
    auto x = a.take<u8>(s), y = a.take<u8>(s);
    row.sym = a.take<u8>(s / 2);
    row.labels(w);
    clear(msgs, stride * enabled);
    auto depth = min2(t, (a.bytes - a.used) / (s / 8));
    assert(depth > 0 && enabled >= 1 && enabled <= candidates);
    auto planes = a.take<u8>(depth * (s / 8));
    for (int j = 0; j < enabled; ++j) {
        int z0 = 0;
#if defined(__GNUC__) && !defined(__clang__)
        asm("" : "+r"(z0));
#endif
        state[j] = z0;
        end[j] = z0;
        syn[j] = z0;
    }
    const int warm = min2(circular ? 32 : 44, t);
    const int stop = circular ? t + warm : t;
    const int norm_mask = circular ? (w.period < w.n ? 3 : 7) : 3;
    auto index = [&](int i) {
        int j = i + cut;
        return j < 0 ? j + t : j >= t ? j - t : j;
    };
    for (int top = stop; top;) {
        int start = top > depth ? top - depth : 0;
        clear(x, s);
        for (int i = circular ? -warm : start - warm; i < top; i++) {
            Branch b;
            w.observe(index(i), q, b, maximum);
            if (i < start)
                row.step<false>(b, x, y, w.m);
            else {
                row.plane = planes + (i - start) * (s / 8);
                row.step<false, true>(b, x, y, w.m);
            }
            swap_values(x, y);
            if (((i + 1) & norm_mask) == 0) {
                int least_m = normalize_row(x, s);
                if (circular && least_m == 255) {
                    syn[0] = 1;
                    return;
                }
            }
        }
        if (top == stop) {
            int score[candidates];
            for (int i = 0; i < enabled; i++)
                score[i] = 256;
            for (int j = 0; j < s; j++) {
                if (x[j] >= score[enabled - 1])
                    continue;
                int k = enabled - 1;
                while (k && x[j] < score[k - 1]) {
                    score[k] = score[k - 1];
                    end[k] = end[k - 1];
                    k--;
                }
                score[k] = x[j];
                end[k] = j;
            }
            if (circular && score[0] == 255) {
                syn[0] = 1;
                return;
            }
            for (int j = 0; j < enabled; j++)
                state[j] = end[j];
        }
        for (int i = top - 1; i >= start; i--) {
            auto f = planes + (i - start) * (s / 8);
            for (int j = 0; j < enabled; j++) {
                int b = state[j] & 1;
                if (i == t - 1)
                    end[j] = state[j];
                if (i < t) {
                    int tick = index(i);
                    if (tick < w.k && b)
                        flip(msgs + stride * j, tick);
                    syn[j] ^= w.col[tick] & -b;
                }
                state[j] = (state[j] >> 1) + s / 2 * bit(f, (state[j] >> 1) + b * s / 2);
            }
        }
        top = start;
    }
}

#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
__attribute__((noinline))
#endif
inline bool compact(const Plan &w, const i8 *q, Arena a, Delivery &d, int effort, bobcat_effort_t *stage) {
    constexpr int candidates = 16, stride = 32;
    const int maximum = w.peak(q), bytes = (w.k + 7) / 8;
    auto base_msgs = a.take<u8>(stride * candidates);
    auto cut_msgs = a.take<u8>(stride * 8);
    int state0[candidates], end0[candidates], syn0[candidates];
    int state1[8], end1[8], syn1[8];
    if (stage)
        *stage = static_cast<bobcat_effort_t>(0);
    compact_trace(w, q, maximum, a, 1, 0, true, cut_msgs, state1, end1, syn1);
    if (!syn1[0] && state1[0] == end1[0] && d.offer(cut_msgs))
        return true;

    const int top_cut0 = effort >= 3 ? candidates : (2 << effort);
    compact_trace(w, q, maximum, a, top_cut0, 0, false, base_msgs, state0, end0, syn0);

    u8 best_unverified[stride]{};
    int best_unverified_cost = 1000000;
    auto score_and_emit = [&](u8 *msgs, int *st, int *en, int *sy, int first, int lim) -> bool {
        int costs[candidates];
        for (int j = 0; j < lim; ++j)
            costs[j] = 1000000;
        for (int j = first; j < lim; ++j) {
            auto m = msgs + stride * j;
            const bool exact_closed = (!sy[j] && st[j] == en[j]);
            if (st[j] == en[j] && sy[j]) {
                for (int b = 0; b < w.k; ++b)
                    if (w.col[b] == sy[j]) {
                        flip(m, b);
                        sy[j] = 0;
                        break;
                    }
            }
            bool duplicate = false;
            for (int i = 0; i < j; ++i)
                if (!__builtin_memcmp(msgs + stride * i, m, bytes))
                    duplicate = true;
            if (duplicate)
                continue;
            if (exact_closed && stage) {
                if (d.offer(m))
                    return true;
                continue;
            }
            auto cw = a.base + a.used;
            w.send(m, cw);
            int cost = 0;
            for (int i = 0; i < w.n; ++i)
                if ((q[i] < 0) != bit(cw, i))
                    cost += absval(q[i]);
            if (!stage) {
                if (cost < best_unverified_cost) {
                    best_unverified_cost = cost;
                    copy(best_unverified, m, bytes);
                }
            } else
                costs[j] = cost;
        }
        if (!stage)
            return false;
        for (;;) {
            int best = first;
            for (int j = first + 1; j < lim; ++j)
                if (costs[j] < costs[best])
                    best = j;
            if (costs[best] == 1000000)
                break;
            if (d.offer(msgs + stride * best))
                return true;
            costs[best] = 1000000;
        }
        return false;
    };

    int first = 0;
    for (int e = 0; e <= effort; ++e) {
        if (stage)
            *stage = static_cast<bobcat_effort_t>(e);
        const int enabled = e >= 3 ? candidates : (2 << e);
        if (score_and_emit(base_msgs, state0, end0, syn0, first, enabled))
            return true;
        first = enabled;
        for (int j = 1; j < (1 << e); j += 2) {
            compact_trace(w, q, maximum, a, 8, j * w.t / (1 << e), false, cut_msgs, state1, end1, syn1);
            if (score_and_emit(cut_msgs, state1, end1, syn1, 0, 8))
                return true;
        }
    }
    if (!stage && best_unverified_cost < 1000000)
        return d.offer(best_unverified);
    return false;
}
// Use all correlations through 16 payload bits. Evaluate high-bit cosets
// separately so the largest table occupies 16 KiB in every memory mode.
__attribute__((noinline)) inline bool tiny(const Plan &w, const i8 *q, Arena a, Delivery &d, int pinned,
                                           int values) {
    int words = 1 << w.k, bins = min2(4096, words);
    auto corr = a.take<int>(bins);
    // Propagate linear forms instead of encoding each basis vector over
    // the full repeated frame. Each of the last r inputs is one row of
    // the existing check map, in transmission order.
    auto mask = a.take<u16>(w.period);
    auto value = a.take<int>(w.period);
    u16 input[16 + 11]{};
    for (int j = 0; j < w.k; ++j) {
        input[j] = u16(1u << j);
        for (int i = w.k; i < w.t; ++i)
            input[i] |= ((w.col[j] >> (w.t - 1 - i)) & 1) << j;
    }
    for (int i = 0; i < w.t; ++i)
        for (int z = w.base[i]; z < w.base[i + 1]; ++z) {
            int c = 0;
            for (int g = w.g[w.leg(i, z - w.base[i])]; g; g &= g - 1)
                c ^= input[(i + w.v * w.t - first_set32(g)) % w.t];
            mask[z] = u16(c);
            int v = 0;
            for (int p = z; p < w.n; p += w.period)
                v += q[w.position(p)];
            value[z] = v;
        }
    struct Item {
        int score;
        u16 value;
    };
    auto list = a.take<Item>(64);
    int used = 0, cap = d.fn ? 64 : 1;
    for (int base = 0; base < words; base += bins) {
        clear(corr, 4 * bins);
        for (int z = 0; z < w.period; z++)
            corr[mask[z] & (bins - 1)] += parity(base & mask[z]) ? -value[z] : value[z];
#ifdef __AVX512BW__
        if (bins >= 16)
            walsh(corr, bins);
        else
#endif
        for (int h = 1; h < bins; h *= 2)
            for (int j = 0; j < bins; j += 2 * h)
                for (int i = j; i < j + h; i++) {
                    int left = corr[i], right = corr[i + h];
                    corr[i] = left + right;
                    corr[i + h] = left - right;
                }
        // Visit full payloads in numeric order, preserving earlier ties.
        for (int i = 0; i < bins; i++) {
#ifdef __AVX512BW__
            if (!(i & 15) && bins >= 16 && used == cap &&
                !beats_cutoff(corr + i, list[cap - 1].score)) {
                i += 15;
                continue;
            }
#endif
            if (((base + i) ^ values) & pinned)
                continue;
            int v = corr[i];
            if (used == cap && list[cap - 1].score >= v)
                continue;
            int pos = used == cap ? cap - 1 : used++;
            while (pos && list[pos - 1].score < v) {
                list[pos] = list[pos - 1];
                pos--;
            }
            list[pos] = {v, u16(base + i)};
        }
    }
    for (int j = 0; j < used; j++) {
        int best = list[j].value;
        u8 msg[] = {u8(best), u8(best >> 8)};
        if (d.offer(msg))
            return true;
    }
    return false;
}

// Order-three re-encoding on a most reliable basis of a repeated ring.
// The first period has one byte per tick. Rank with the original signed
// sums, without the scaling used for byte path metrics.
struct RepeatedBasis {
    static constexpr int dimension = 24, bytes = dimension + 4;
    struct Word {
        u8 bits[bytes];
        u32 msg;
        void add(const Word &x) {
            for (int j = 0; j < bytes; ++j)
                bits[j] ^= x.bits[j];
            msg ^= x.msg;
        }
    };
    struct Item {
        int cost;
        u32 msg;
    };
    Word row[dimension];
    int value[8 * bytes], order[8 * bytes];
    int table[bytes][256];
    Item list[32];
    int count;

    __attribute__((noinline)) void score(const Word &x, int t) {
        int d = 0;
        for (int j = 0; j < t; ++j)
            d += table[j][x.bits[j]];
        if (count == 32 && d >= list[31].cost)
            return;
        int pos = count == 32 ? 31 : count++;
        while (pos && list[pos - 1].cost > d) {
            list[pos] = list[pos - 1];
            --pos;
        }
        list[pos] = {d, x.msg};
    }

    __attribute__((noinline)) bool run(const Plan &w, const i8 *q, Delivery &d) {
        assert(w.r == 4 && w.t <= bytes && w.period == w.t * 8);
        for (int j = 0; j < w.t; ++j) {
            auto cost = table[j];
            int neg = 0;
            for (int b = 0; b < 8; ++b) {
                int i = j * 8 + b, sum = 0;
                for (int p = i; p < w.n; p += w.period)
                    sum += q[w.position(p)];
                value[i] = sum;
                order[i] = i;
                if (sum < 0)
                    neg -= sum;
            }
            cost[0] = neg;
            for (int i = 1; i < 256; ++i)
                cost[i] = cost[i & (i - 1)] + value[8 * j + first_set32(i)];
        }
        for (int b = 0; b < w.k; ++b) {
            Word x{};
            x.msg = 1u << b;
            int payload = 1 << b;
            auto input = [&](int i) {
                return i < w.k ? (payload >> i) & 1 : (w.col[b] >> (w.t - 1 - i)) & 1;
            };
            int state = 0;
            for (int i = w.t - w.v; i < w.t; ++i)
                state = 2 * state + input(i);
            for (int i = 0; i < w.t; ++i) {
                state = 2 * (state & (w.s - 1)) + input(i);
                x.bits[i] = u8(w.label(state));
            }
            row[b] = x;
        }
        int pivot[dimension], rank = 0;
        for (int i = 0; rank < w.k && i < w.period; ++i) {
            int best = i;
            for (int j = i + 1; j < w.period; ++j)
                if (absval(value[order[j]]) > absval(value[order[best]]))
                    best = j;
            swap_values(order[i], order[best]);
            int col = order[i], h = rank;
            while (h < w.k && !bit(row[h].bits, col))
                ++h;
            if (h == w.k)
                continue;
            swap_values(row[h], row[rank]);
            for (int j = 0; j < w.k; ++j)
                if (j != rank && bit(row[j].bits, col))
                    row[j].add(row[rank]);
            pivot[rank++] = col;
        }
        if (rank != w.k)
            return false;
        Word base{};
        for (int j = 0; j < rank; ++j)
            if (value[pivot[j]] < 0)
                base.add(row[j]);
        count = 0;
        score(base, w.t);
        for (int i = 0; i < rank; ++i) {
            Word a = base;
            a.add(row[i]);
            score(a, w.t);
            for (int j = 0; j < i; ++j) {
                Word b = a;
                b.add(row[j]);
                score(b, w.t);
                for (int h = 0; h < j; ++h) {
                    Word c = b;
                    c.add(row[h]);
                    score(c, w.t);
                }
            }
        }
        for (int j = 0; j < count; ++j) {
            u32 x = list[j].msg;
            u8 msg[] = {u8(x), u8(x >> 8), u8(x >> 16)};
            if (d.offer(msg))
                return true;
        }
        return false;
    }
};
static_assert(sizeof(RepeatedBasis) <= full);

inline bool decode(const Plan &w, const i8 *q, int tier, u8 *mem, int bytes, u8 *out, Verify fn = nullptr,
                   Gate *ctx = nullptr, int pinned = 0, int values = 0, int effort = 3,
                   bobcat_effort_t *stage = nullptr) {
    if (tier < 0 || tier > LOW_RAM_32K || bytes < (tier == LOW_RAM_32K ? small : full) || !q || !mem ||
        !out || ((uintptr_t)mem & 63))
        return false;
    Delivery d{w, out, fn, ctx};
    u8 msg[64];
    if (w.k <= 16)
        return tiny(w, q, {mem, bytes}, d, pinned, values);
    if ((absval(q[0]) >= 60 || !q[0] || absval(q[0]) == absval(q[1])) && w.clean(q, mem, msg))
        return d.offer(msg);
    if (tier == LOW_RAM_32K)
        return compact(w, q, {mem, min2(bytes, 32768)}, d, effort, stage);
    const bool reuse = tier > 0 && ctx && ctx->opts.verify_cb;
    Search search{w, q, d, tier};
    search.rescore = tier == DEEP && ctx && !ctx->opts.verify_cb && !ctx->opts.known_mask &&
                     w.k > 40 && w.m == 8 && w.period < w.n;
    search.expand = tier == DEEP && ctx && ctx->opts.verify_cb && !ctx->opts.known_mask &&
                    w.k >= 128 && w.m == 8 && w.period < w.n;
    if (search.run({mem, bytes}, reuse))
        return true;
    if (tier != DEEP || w.k > 24 || !ctx || !ctx->opts.verify_cb)
        return false;
    // The gate retains every rejection and the global call limit.
    Delivery retry{w, out, fn, ctx};
    return reinterpret_cast<RepeatedBasis *>(mem)->run(w, q, retry);
}
} // namespace extended
} // namespace tbcc
