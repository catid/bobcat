// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
namespace tbcc {
template <class T> static inline void swap_values(T &a, T &b) {
    T tmp = a;
    a = b;
    b = tmp;
}
static inline int minimum_cost(const int *values, int count) {
    int best = values[0];
    for (int i = 1; i < count; ++i)
        best = smaller(best, values[i]);
    return best;
}

using Judge = bool (*)(const u8 *, u32, void *);
enum Effort { ULTRA_FAST, FAST, BALANCED, DEEP, LOW_RAM_32K, GREEDY_ONLY };
// 64-byte aligned workspace, exclusive plan and non-overlapping I/O.

#ifdef __ARM_NEON

inline unsigned mask_sum(uint8x8_t x) {
    unsigned a;
    asm("addv %b1, %1.8b\n\tumov %w0, %1.b[0]" : "=r"(a), "+w"(x));
    return a;
}
#endif
#ifdef __SSSE3__

#endif
struct Obs {
    i16 ll[4];
    int mag;
    int cost(int sym) const {
        int a = 0;
        for (int j = 0; j < 4; j++)
            a += bounded_max(0, (sym >> j & 1) ? int(ll[j]) : -int(ll[j]));
        return a;
    }
};
#ifdef __wasm__
// Keep the repeated observation lookup out of the freestanding sweeps.
__attribute__((noinline))
#elif defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging", "no-tree-sra")))
#else
inline
#endif
Obs Compact::at(int j, const i8 *q) const {
    int r0 = 0, r1 = 0, r2 = 0, r3 = 0;
    auto set_r = [&](int idx, int val) {
        if (idx == 0)
            r0 = val;
        else if (idx == 1)
            r1 = val;
        else if (idx == 2)
            r2 = val;
        else
            r3 = val;
    };
    int p = location[j] >> 4;
#if BOBCAT_MAX_BLOCK > 256
    // A repeated period has exactly four transmitted legs per tick.
    // Step through each complete copy with one modular start position.
    if (n > 256 && period < n) {
        r0 = q[p];
        r1 = q[p = next(p)];
        r2 = q[p = next(p)];
        r3 = q[next(p)];
        for (int a = 4 * j + period; a < n; a += period) {
            p = a * stride % n;
            r0 += q[p];
            if (a + 1 < n) r1 += q[p = next(p)];
            if (a + 2 < n) r2 += q[p = next(p)];
            if (a + 3 < n) r3 += q[next(p)];
        }
    } else
#endif
    for (int f = location[j] & 15; f; f &= f - 1) {
        int l = first_set32(f), y = q[p];
        if (period < n) {
            for (int a = 4 * j + l + period; a < n; a += period)
                y += q[a * stride % n];
        }
        if (!scale_repeats())
            y = bounded_max(-127, smaller(127, y));
        set_r(l, y);
        p = next(p);
    }
    int c0 = r0, c1 = r1, c2 = r2, c3 = r3;
    if (peak > 61) {
        auto sc = [&](int x) {
            int w = (std::abs(x) * 61 + peak / 2) / peak;
            return x < 0 ? -w : w;
        };
        c0 = sc(c0);
        c1 = sc(c1);
        c2 = sc(c2);
        c3 = sc(c3);
    }
    int total = std::abs(c0) + std::abs(c1) + std::abs(c2) + std::abs(c3);
#if defined(__GNUC__) && !defined(__clang__)
    asm("" : "+r"(c0), "+r"(c1), "+r"(c2), "+r"(c3), "+r"(total));
#endif
    Obs o;
    o.ll[0] = i16(c0);
    o.ll[1] = i16(c1);
    o.ll[2] = i16(c2);
    o.ll[3] = i16(c3);
    o.mag = total;
    return o;
}
#ifdef __AVX512BW__
using Z = __m512i;
inline Z ld(const i16 *p) { return _mm512_load_si512(p); }
inline void st(i16 *p, Z x) { _mm512_store_si512(p, x); }
inline Z bcast(int a) { return _mm512_set1_epi16(a); }
inline Z add(Z a, Z b) { return _mm512_add_epi16(a, b); }
#endif
using NodeId = u16;
struct Arc {
    NodeId id;
    u8 crc;
};
struct Root {
    Arc path;
    int d, ordinal;
};
struct Event {
    u16 a, b, tick;
    u8 change, gap, base;
};
struct Graph {
    Event *e;
    Root *roots;
    int K, ne, nr = 0, high;
    // A bucket can contain at most the 4,096 live graph events.
    u16 hist[256]{};
    u16 *l, *r, *remap;
    // Split link bytes let both halves share a byte-wide winner mask.
    static int get(const u16 *p, int j, [[maybe_unused]] int s) {
#if defined(__ARM_NEON) || defined(__wasm_simd128__)
        auto a = (const u8 *)p;
        return a[j] + 256 * a[j + s];
#else
        return p[j];
#endif
    }
    static void set(u16 *p, int j, int x, [[maybe_unused]] int s) {
#if defined(__ARM_NEON) || defined(__wasm_simd128__)
        auto a = (u8 *)p;
        a[j] = x;
        a[j + s] = x >> 8;
#else
        p[j] = x;
#endif
    }
    int dropped = 0;
    void trim(int target, int ceiling) {
        while (high >= 0 && (ne - dropped > target || high > ceiling)) {
            dropped += hist[high];
            hist[high--] = 0;
        }
    }
    void shrink(int target, int states) {
        trim(target, high);
        // Remove entire cost buckets. A contracted event inherits the winner's
        // syndrome, so only the low twelve bits of each frontier word change.
        int keep = ne - dropped;
        dropped = 0;

        int last = K;
        for (int i = 0; i < K; i++)
            remap[i] = i;
        for (int i = K; i < ne; i++) {
            Event t = e[i];
            t.a = remap[t.a];
            remap[i] = t.a;
            if (t.base <= high) {
                t.b = remap[t.b];
                remap[i] = last;
                e[last++] = t;
            }
        }
        assert(keep == last);
        for (int i = 0; i < states; i++) {
            int v = get(l, i, states), x = v & 4095;
            set(l, i, (v & 0xf000) | (x < ne ? remap[x] : 0), states);
        }
        ne = last;
    }
};
// The signed kernels store metric m as m-128. Adding a nonnegative
// branch uses a saturating subtraction of its negated cost. The maximum
// byte is a permanent infinity, also during normalization.
#if defined(__ARM_NEON) || defined(__wasm_simd128__)
constexpr int signbit8 = 128;
#else
constexpr int signbit8 = 0;
#endif
inline int metric(u8 a) { return a ^ signbit8; }
struct alignas(16) Branch {
    u8 tab[16];
    int mag;
#if BOBCAT_FEC_TU_ISA == 4 && defined(__clang__)
    // Build the branch table at the call site so it stays in registers.
    __attribute__((always_inline))
#endif
    void
    set(const Obs &o) {
#if defined(__AVX512BW__) && defined(__AVX512VL__)
        // Each lane is one symbol. Negate a leg where its bit is zero.
        // The sum bounds every partial cost, so no byte can overflow.
        if (o.mag <= 127) {
            constexpr __mmask16 zeros[] = {0x5555, 0x3333, 0x0f0f, 0x00ff};
            auto z = _mm_setzero_si128(), cost = z;
#pragma GCC unroll 4
            for (int j = 0; j < 4; ++j) {
                auto x = _mm_set1_epi8(o.ll[j]);
                auto leg = _mm_mask_sub_epi8(x, zeros[j], z, x);
                cost = _mm_add_epi8(cost, _mm_max_epi8(leg, z));
            }
            _mm_store_si128((__m128i *)tab, cost);
            mag = o.mag;
            return;
        }
#endif
        // Keep the complementary costs summing to mag even on hard inputs.
        // Quantize independent leg weights. Every complement now sums to
        // exactly mag, including half-unit ties and punctured legs.
        int weight[4], zero = 0;
        mag = 0;
        for (int i = 0; i < 4; i++) {
            int x = o.ll[i], a = std::abs(x);
            int m = o.mag <= 127 ? a : (a * 124 + o.mag / 2) / o.mag;
            mag += m;
            weight[i] = x < 0 ? -m : m;
            if (x < 0)
                zero += m;
        }
        int c[16];
        c[0] = zero;
        for (int b = 1; b < 16; b *= 2)
            for (int i = 0; i < b; i++)
                c[i + b] = c[i] + weight[first_set32(b)];
        for (int i = 0; i < 16; i++) {
            int v = c[i];
            tab[i] = signbit8 ? -v : v;
        }
    }
};
struct alignas(64) Row {
    int h;
    const u8 *sym;
    Graph *g;
    const u8 *f;
    u8 *plane;
    int col, bound;
    // One fork mask per 64 states, plus the cost of the runner-up.
    u64 *bits;
    u8 *alt;
};
#ifdef __AVX512BW__
inline void unzip(Z a, Z b, Z &even, Z &odd) {
    auto sh = _mm512_broadcast_i32x4(_mm_setr_epi8(0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15));
    a = _mm512_shuffle_epi8(a, sh);
    b = _mm512_shuffle_epi8(b, sh);
    even = _mm512_permutex2var_epi64(a, _mm512_set_epi64(14, 12, 10, 8, 6, 4, 2, 0), b);
    odd = _mm512_permutex2var_epi64(a, _mm512_set_epi64(15, 13, 11, 9, 7, 5, 3, 1), b);
}
inline void zip(u8 *dst, Z u, Z v) {
#if BOBCAT_MAX_BLOCK > 256
    // Arrange 8-byte groups so lane-local unpacks yield contiguous states.
    const Z order = _mm512_set_epi64(7, 3, 6, 2, 5, 1, 4, 0);
    u = _mm512_permutexvar_epi64(order, u);
    v = _mm512_permutexvar_epi64(order, v);
    _mm512_store_si512(dst, _mm512_unpacklo_epi8(u, v));
    _mm512_store_si512(dst + 64, _mm512_unpackhi_epi8(u, v));
#else
    Z a = _mm512_unpacklo_epi8(u, v), b = _mm512_unpackhi_epi8(u, v);
    _mm512_store_si512(dst, _mm512_permutex2var_epi64(a, _mm512_set_epi64(11, 10, 3, 2, 9, 8, 1, 0), b));
    _mm512_store_si512(dst + 64,
                       _mm512_permutex2var_epi64(a, _mm512_set_epi64(15, 14, 7, 6, 13, 12, 5, 4), b));
#endif
}
#elif defined(__AVX2__)
inline __m256i load32(const void *p) { return _mm256_load_si256((const __m256i *)p); }
inline void store32(void *p, __m256i a) { _mm256_store_si256((__m256i *)p, a); }
#endif
// No scalar fork processing inside the SIMD loop. Write a compact mask,
// then visit set bits in canonical state order after the row is complete.
template <bool back, bool emit = false>
__attribute__((noinline)) void sweep(const Row &t, const Branch &o, const u8 *__restrict a,
                                     u8 *__restrict z) {
    [[maybe_unused]] const u16 *links = back && emit ? t.g->l : nullptr;
    [[maybe_unused]] u16 *out = back && emit ? t.g->r : nullptr;
    [[maybe_unused]] const u8 *sym = t.sym;
    [[maybe_unused]] const u8 *f = t.f;
    [[maybe_unused]] u8 *plane = t.plane;
    [[maybe_unused]] u8 *alt = t.alt;
    [[maybe_unused]] u64 *bitmap = t.bits;
    [[maybe_unused]] int col = t.col, bound = t.bound;
    const int h = t.h;
#if defined(BOBCAT_SVE2)
    if constexpr (!back) {
        if (h >= 128 && bobcat_sve2::available())
            return bobcat_sve2::forward(a, z, sym, o.tab, static_cast<int8_t>(-o.mag), h);
    }
#endif
#ifdef __AVX512BW__
    const Z tab = _mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)o.tab));
    const Z mag = _mm512_set1_epi8(o.mag);
#pragma GCC unroll 2
    for (int j = 0; j < h; j += 64) {
        Z l, r;
        if constexpr (back)
            unzip(_mm512_load_si512(a + 2 * j), _mm512_load_si512(a + 2 * j + 64), l, r);
        else {
            l = _mm512_load_si512(a + j);
            r = _mm512_load_si512(a + h + j);
        }
        Z x = _mm512_shuffle_epi8(tab, _mm512_load_si512(sym + j)), y = _mm512_sub_epi8(mag, x);
        Z p = _mm512_adds_epu8(l, x), q = _mm512_adds_epu8(r, y);
        Z d = _mm512_adds_epu8(l, y), e = _mm512_adds_epu8(r, x);
        Z u = _mm512_min_epu8(p, q), v = _mm512_min_epu8(d, e);
        if constexpr (!back) {
            zip(z + 2 * j, u, v);
            if constexpr (emit) {
                ((u64 *)plane)[j / 64] = _mm512_cmplt_epu8_mask(q, p);
                ((u64 *)plane)[(j + h) / 64] = _mm512_cmplt_epu8_mask(e, d);
            }
        } else {
            _mm512_store_si512(z + j, u);
            _mm512_store_si512(z + h + j, v);
            if constexpr (emit) {
                u64 m = _mm512_cmplt_epu8_mask(q, p), n = _mm512_cmplt_epu8_mask(e, d);
                ((u64 *)plane)[j / 64] = m;
                ((u64 *)plane)[(j + h) / 64] = n;
                Z limit = _mm512_set1_epi8(bound), pre0 = _mm512_load_si512(f + j),
                  b = _mm512_load_si512(f + h + j);
                auto record = [&](int k, Z pre, Z worst) {
                    Z cost = _mm512_adds_epu8(pre, worst);
                    u64 mask = _mm512_cmple_epu8_mask(cost, limit);
                    bitmap[k / 64] = mask;
                    _mm512_store_si512(alt + k, cost);
                };
                record(j, pre0, _mm512_max_epu8(p, q));
                record(h + j, b, _mm512_max_epu8(d, e));
                const Z idx = _mm512_set_epi16(62, 60, 58, 56, 54, 52, 50, 48, 46, 44, 42, 40, 38, 36, 34, 32,
                                               30, 28, 26, 24, 22, 20, 18, 16, 14, 12, 10, 8, 6, 4, 2, 0);
                for (int k = 0; k < 64; k += 32) {
                    Z a0 = _mm512_load_si512(links + 2 * (j + k)),
                      a1 = _mm512_load_si512(links + 2 * (j + k) + 32);
                    Z ev = _mm512_permutex2var_epi16(a0, idx, a1);
                    Z od = _mm512_xor_si512(bcast(col << 12),
                                            _mm512_permutex2var_epi16(a0, add(idx, bcast(1)), a1));
                    _mm512_store_si512(out + j + k, _mm512_mask_blend_epi16(m >> k, ev, od));
                    _mm512_store_si512(out + j + k + h, _mm512_mask_blend_epi16(n >> k, ev, od));
                }
            }
        }
    }
#elif defined(__ARM_NEON)
    const auto tab = vld1q_u8(o.tab);
    const auto mag = vdupq_n_s8(-o.mag);
    // Eight inputs in each half of a 128-butterfly block.
    for (int start = 0; start < h; start += 64) {
#pragma GCC unroll 2
        for (int j = start; j < start + 64; j += 16) {
            int8x16_t l, r;
            if constexpr (back) {
                auto x = vld1q_s8((const i8 *)a + 2 * j), y = vld1q_s8((const i8 *)a + 2 * j + 16);
                l = vuzp1q_s8(x, y);
                r = vuzp2q_s8(x, y);
            } else {
                l = vld1q_s8((const i8 *)a + j);
                r = vld1q_s8((const i8 *)a + j + h);
            }
            auto x = vreinterpretq_s8_u8(vqtbl1q_u8(tab, vld1q_u8(sym + j))), y = vsubq_s8(mag, x);
            auto p = vqsubq_s8(l, x), q = vqsubq_s8(r, y), d = vqsubq_s8(l, y), e = vqsubq_s8(r, x);
            auto u = vminq_s8(p, q), v = vminq_s8(d, e);
            if constexpr (!back) {
                vst1q_s8((i8 *)z + 2 * j, vzip1q_s8(u, v));
                vst1q_s8((i8 *)z + 2 * j + 16, vzip2q_s8(u, v));
            } else {
                vst1q_s8((i8 *)z + j, u);
                vst1q_s8((i8 *)z + j + h, v);
                if constexpr (emit) {
                    auto m = vcltq_s8(q, p), n = vcltq_s8(e, d);
                    auto record = [&](int k, uint8x16_t mask, int8x16_t worst) {
                        auto w = vld1q_u8(plane + k);
                        vst1q_u8(plane + k, vsubq_u8(vaddq_u8(w, w), mask));
                        auto bias = vdupq_n_u8(128);
                        auto cost = vqaddq_u8(veorq_u8(vld1q_u8(f + k), bias),
                                              veorq_u8(vreinterpretq_u8_s8(worst), bias));
                        vst1q_u8(alt + k, cost);
                    };
                    record(j, m, vmaxq_s8(p, q));
                    record(j + h, n, vmaxq_s8(d, e));
                    for (int k = 0; k < 2; k++) {
                        auto a0 = vld1q_u8((u8 *)links + 2 * j + k * 2 * h),
                             a1 = vld1q_u8((u8 *)links + 2 * j + k * 2 * h + 16);
                        auto ev = vuzp1q_u8(a0, a1), od = vuzp2q_u8(a0, a1);
                        if (k)
                            od = veorq_u8(od, vdupq_n_u8(col << 4));
                        vst1q_u8((u8 *)out + j + k * 2 * h, vbslq_u8(m, od, ev));
                        vst1q_u8((u8 *)out + j + h + k * 2 * h, vbslq_u8(n, od, ev));
                    }
                }
            }
        }
    }
#else

#if defined(__wasm_simd128__)
    auto tab = wasm_v128_load(o.tab), mag = wasm_i8x16_splat(-o.mag);
    // Work on a pair of aligned contiguous rows at a time. Constant byte
    // shuffles give V8 the even/odd deinterleave and zip idioms.
    for (int start = 0; start < h; start += 64)
        for (int j = start; j < start + 64; j += 16) {
            v128_t l, r;
            if constexpr (back) {
                auto x = wasm_v128_load(a + 2 * j), y = wasm_v128_load(a + 2 * j + 16);
                l = wasm_u8x16_narrow_i16x8(wasm_v128_and(x, wasm_i16x8_splat(255)),
                                            wasm_v128_and(y, wasm_i16x8_splat(255)));
                r = wasm_u8x16_narrow_i16x8(wasm_u16x8_shr(x, 8), wasm_u16x8_shr(y, 8));
            } else {
                l = wasm_v128_load(a + j);
                r = wasm_v128_load(a + h + j);
            }
            auto x = nibble_lookup(tab, wasm_v128_load(sym + j)), y = wasm_i8x16_sub(mag, x);
            auto p = wasm_i8x16_sub_sat(l, x), q = wasm_i8x16_sub_sat(r, y);
            auto d = wasm_i8x16_sub_sat(l, y), e = wasm_i8x16_sub_sat(r, x);
            auto u = wasm_i8x16_min(p, q), v = wasm_i8x16_min(d, e);
            if constexpr (!back) {
                wasm_v128_store(z + 2 * j, wasm_i8x16_shuffle(u, v, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21,
                                                              6, 22, 7, 23));
                wasm_v128_store(z + 2 * j + 16, wasm_i8x16_shuffle(u, v, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28,
                                                                   13, 29, 14, 30, 15, 31));
            } else {
                wasm_v128_store(z + j, u);
                wasm_v128_store(z + h + j, v);
                if constexpr (emit) {
                    auto m = wasm_i8x16_lt(q, p), n = wasm_i8x16_lt(e, d);
                    auto record = [&](int k, v128_t mask, v128_t worst) {
                        ((u16 *)plane)[k / 16] = wasm_i8x16_bitmask(mask);
                        auto bias = wasm_i8x16_splat(-128);
                        auto costs = wasm_u8x16_add_sat(wasm_v128_xor(wasm_v128_load(f + k), bias),
                                                        wasm_v128_xor(worst, bias));
                        wasm_v128_store(alt + k, costs);
                        ((u16 *)bitmap)[k / 16] =
                            wasm_i8x16_bitmask(wasm_u8x16_le(costs, wasm_i8x16_splat(bound)));
                    };
                    record(j, m, wasm_i8x16_max(p, q));
                    record(j + h, n, wasm_i8x16_max(d, e));
                    for (int k = 0; k < 2; k++) {
                        auto a0 = wasm_v128_load((u8 *)links + 2 * j + k * 2 * h),
                             a1 = wasm_v128_load((u8 *)links + 2 * j + k * 2 * h + 16);
                        auto ev = wasm_u8x16_narrow_i16x8(wasm_v128_and(a0, wasm_i16x8_splat(255)),
                                                          wasm_v128_and(a1, wasm_i16x8_splat(255)));
                        auto od = wasm_u8x16_narrow_i16x8(wasm_u16x8_shr(a0, 8), wasm_u16x8_shr(a1, 8));
                        if (k)
                            od = wasm_v128_xor(od, wasm_i8x16_splat(col << 4));
                        wasm_v128_store((u8 *)out + j + k * 2 * h, byte_select(od, ev, m));
                        wasm_v128_store((u8 *)out + j + h + k * 2 * h, byte_select(od, ev, n));
                    }
                }
            }
        }
#elif defined(__SSSE3__)
    // AVX2 uses lane-local byte shuffles and one qword permutation.
#ifdef __AVX2__
    using V = __m256i;
    constexpr int L = 32;
    constexpr auto load = load32;
    constexpr auto store = store32;
    auto tab = _mm256_broadcastsi128_si256(_mm_load_si128((__m128i *)o.tab));
    auto mag = _mm256_set1_epi8(o.mag);
    auto sh =
        _mm256_broadcastsi128_si256(_mm_setr_epi8(0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15));
    auto minus = [](V a, V b) { return _mm256_sub_epi8(a, b); };
    auto plus = [](V a, V b) { return _mm256_adds_epu8(a, b); };
    auto lo = [](V a, V b) { return _mm256_min_epu8(a, b); };
    auto hi = [](V a, V b) { return _mm256_max_epu8(a, b); };
    auto neq = [](V a, V b) { return _mm256_xor_si256(_mm256_cmpeq_epi8(a, b), _mm256_set1_epi8(-1)); };
    auto perm = [](V a, V b) { return _mm256_shuffle_epi8(a, b); };
    auto bits = [](V a) { return _mm256_movemask_epi8(a); };
#else
    using V = __m128i;
    constexpr int L = 16;
    auto load = [](const void *p) { return _mm_load_si128((__m128i *)p); };
    auto store = [](void *p, V a) { _mm_store_si128((__m128i *)p, a); };
    auto tab = load(o.tab), mag = _mm_set1_epi8(o.mag);
    auto sh = _mm_setr_epi8(0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15);
    auto minus = [](V a, V b) { return _mm_sub_epi8(a, b); };
    auto plus = [](V a, V b) { return _mm_adds_epu8(a, b); };
    auto lo = [](V a, V b) { return _mm_min_epu8(a, b); };
    auto hi = [](V a, V b) { return _mm_max_epu8(a, b); };
    auto neq = [](V a, V b) { return _mm_xor_si128(_mm_cmpeq_epi8(a, b), _mm_set1_epi8(-1)); };
    auto perm = [](V a, V b) { return _mm_shuffle_epi8(a, b); };
    auto bits = [](V a) { return _mm_movemask_epi8(a); };
#endif
    auto process = [&](int j) __attribute__((always_inline)) {
        V l, r;
        if constexpr (back) {
            auto a0 = perm(load(a + 2 * j), sh), a1 = perm(load(a + 2 * j + L), sh);
#ifdef __AVX2__
            l = _mm256_permute4x64_epi64(_mm256_unpacklo_epi64(a0, a1), 0xd8);
            r = _mm256_permute4x64_epi64(_mm256_unpackhi_epi64(a0, a1), 0xd8);
#else
            l = _mm_unpacklo_epi64(a0, a1);
            r = _mm_unpackhi_epi64(a0, a1);
#endif
        } else {
            l = load(a + j);
            r = load(a + j + h);
        }
        V x = perm(tab, load(t.sym + j)), y = minus(mag, x);
        V p = plus(l, x), q = plus(r, y), d = plus(l, y), e = plus(r, x);
        V u = lo(p, q), v = lo(d, e);
        if constexpr (!back) {
#ifdef __AVX2__
            auto e0 = _mm256_unpacklo_epi8(u, v), e1 = _mm256_unpackhi_epi8(u, v);
            store(z + 2 * j, _mm256_permute2x128_si256(e0, e1, 0x20));
            store(z + 2 * j + L, _mm256_permute2x128_si256(e0, e1, 0x31));
#else
            store(z + 2 * j, _mm_unpacklo_epi8(u, v));
            store(z + 2 * j + L, _mm_unpackhi_epi8(u, v));
#endif
#if BOBCAT_MAX_BLOCK > 256
            if constexpr (emit) {
                int b0 = bits(neq(p, u)), b1 = bits(neq(d, v));
                __builtin_memcpy(t.plane + j / 8, &b0, L / 8);
                __builtin_memcpy(t.plane + (j + h) / 8, &b1, L / 8);
            }
#endif
        } else {
            store(z + j, u);
            store(z + h + j, v);
            if constexpr (emit) {
                V m = neq(p, u), n = neq(d, v);
                store(t.alt + j, plus(load(t.f + j), hi(p, q)));
                store(t.alt + h + j, plus(load(t.f + h + j), hi(d, e)));
                int b0 = bits(m), b1 = bits(n);
                __builtin_memcpy(t.plane + j / 8, &b0, L / 8);
                __builtin_memcpy(t.plane + (j + h) / 8, &b1, L / 8);
                for (int k = 0; k < L; k += L / 2) {
                    V a0 = load(t.g->l + 2 * (j + k)), a1 = load(t.g->l + 2 * (j + k) + L / 2);
#ifdef __AVX2__
                    auto pack = [](V a, V b) {
                        return _mm256_permute4x64_epi64(_mm256_packus_epi32(a, b), 0xd8);
                    };
                    auto mask = _mm256_set1_epi32(65535);
                    V ev = pack(_mm256_and_si256(a0, mask), _mm256_and_si256(a1, mask));
                    V od = _mm256_xor_si256(pack(_mm256_srli_epi32(a0, 16), _mm256_srli_epi32(a1, 16)),
                                            _mm256_set1_epi16(t.col << 12));
                    auto sel = [&](V c) {
                        return _mm256_blendv_epi8(ev, od,
                                                  _mm256_cvtepi8_epi16(k ? _mm256_extracti128_si256(c, 1)
                                                                         : _mm256_castsi256_si128(c)));
                    };
#else
                    // Deinterleave the even and odd 16-bit links without arithmetic narrowing.
                    const V order = _mm_setr_epi8(0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15);
                    V x0 = _mm_shuffle_epi8(a0, order), x1 = _mm_shuffle_epi8(a1, order);
                    V ev = _mm_unpacklo_epi64(x0, x1);
                    V od = _mm_xor_si128(_mm_unpackhi_epi64(x0, x1), _mm_set1_epi16(t.col << 12));
                    const V delta = _mm_xor_si128(ev, od);
                    auto sel = [&](V c) {
                        const V take = k ? _mm_unpackhi_epi8(c, c) : _mm_unpacklo_epi8(c, c);
                        return _mm_xor_si128(ev, _mm_and_si128(take, delta));
                    };
#endif
                    store(t.g->r + j + k, sel(m));
                    store(t.g->r + j + h + k, sel(n));
                }
            }
        }
    };
    // The smallest trellis has 64 pairs. Process a full group when
    // no fork or link records are needed.
#if BOBCAT_MAX_BLOCK > 256 && !defined(__AVX2__)
    constexpr int group = !emit ? 64 : L;
#else
    constexpr int group = (L == 16 && !emit) ? 32 : L;
#endif
    for (int j = 0; j < h; j += group) {
        process(j);
        if constexpr (group > L)
            process(j + L);
#if BOBCAT_MAX_BLOCK > 256 && !defined(__AVX2__)
        if constexpr (group == 4 * L) {
            process(j + 2 * L);
            process(j + 3 * L);
        }
#endif
    }
#else
    if constexpr (emit)
        __builtin_memset(t.plane, 0, h / 4);
    for (int j = 0; j < h; j++) {
        int l = a[back ? 2 * j : j], r = a[back ? 2 * j + 1 : j + h];
        int c = o.tab[t.sym[j]];
        if constexpr (!emit) {
            // Saturation commutes with min. Only the winning costs are
            // needed on these passes. Both branches share the complement.
            int d = o.mag - c;
            z[back ? j : 2 * j] = smaller(255, smaller(l + c, r + d));
            z[back ? j + h : 2 * j + 1] = smaller(255, smaller(l + d, r + c));
            continue;
        }
        for (int k = 0; k < 2; k++) {
            int p = smaller(255, l + c), q = smaller(255, r + o.mag - c);
            int i = back ? j + k * h : 2 * j + k;
            z[i] = smaller(p, q);
            if constexpr (emit) {
                if (q < p)
                    flip(t.plane, i);
                t.alt[i] = smaller(255, t.f[i] + bounded_max(p, q));
                t.g->r[i] = t.g->l[2 * j + (q < p)] ^ ((q < p ? t.col : 0) << 12);
            }
            c = o.mag - c;
        }
    }
#endif

#endif
}
// Renormalize after a fixed number of rows. Keep saturated states dead.
__attribute__((noinline)) inline int normalize(u8 *a, int n) {
#ifdef __AVX512BW__
    // State counts are multiples of 128. Split the minimum into two chains.
    Z m = _mm512_set1_epi8(-1), hi = m;
#if BOBCAT_MAX_BLOCK > 256
    if (n >= 256) {
        Z p = m, q = m;
        for (int i = 0; i < n; i += 256) {
            m = _mm512_min_epu8(m, _mm512_load_si512(a + i));
            hi = _mm512_min_epu8(hi, _mm512_load_si512(a + i + 64));
            p = _mm512_min_epu8(p, _mm512_load_si512(a + i + 128));
            q = _mm512_min_epu8(q, _mm512_load_si512(a + i + 192));
        }
        m = _mm512_min_epu8(m, p);
        hi = _mm512_min_epu8(hi, q);
    } else
#endif
    for (int i = 0; i < n; i += 128) {
        m = _mm512_min_epu8(m, _mm512_load_si512(a + i));
        hi = _mm512_min_epu8(hi, _mm512_load_si512(a + i + 64));
    }
    m = _mm512_min_epu8(m, hi);
    auto x = _mm256_min_epu8(_mm512_castsi512_si256(m), _mm512_extracti64x4_epi64(m, 1));
    auto b = _mm_min_epu8(_mm256_castsi256_si128(x), _mm256_extracti128_si256(x, 1));
    int off = _mm_extract_epi16(
        _mm_minpos_epu16(_mm_min_epu8(_mm_and_si128(b, _mm_set1_epi16(255)), _mm_srli_epi16(b, 8))), 0);
    if (off)
        for (int i = 0; i < n; i += 64) {
            Z x = _mm512_load_si512(a + i);
            _mm512_store_si512(a + i,
                               _mm512_mask_sub_epi8(x, _mm512_cmpneq_epi8_mask(x, _mm512_set1_epi8(-1)), x,
                                                    _mm512_set1_epi8(off)));
        }
#elif defined(__ARM_NEON)
    auto m = vdupq_n_s8(127), b = m, c = m, d = m;
    for (int i = 0; i < n; i += 64) {
        m = vminq_s8(m, vld1q_s8((i8 *)a + i));
        b = vminq_s8(b, vld1q_s8((i8 *)a + i + 16));
        c = vminq_s8(c, vld1q_s8((i8 *)a + i + 32));
        d = vminq_s8(d, vld1q_s8((i8 *)a + i + 48));
    }
    m = vminq_s8(vminq_s8(m, b), vminq_s8(c, d));
    int off = 128 + vminvq_s8(m);
    if (off)
        for (int i = 0; i < n; i += 16) {
            const auto x = vld1q_u8(a + i);
            const auto shifted = vsubq_u8(x, vdupq_n_u8(static_cast<u8>(off)));
            vst1q_u8(a + i, vbslq_u8(vceqq_u8(x, vdupq_n_u8(127)), x, shifted));
        }
#elif defined(__wasm_simd128__)
    // State counts are multiples of 64. Keep four independent minima
    // so each vector load can start before the other reductions finish.
    auto m = wasm_i8x16_splat(127), b = m, c = m, d = m;
    for (int i = 0; i < n; i += 64) {
        decltype(m) row[4];
        __builtin_memcpy(row, a + i, sizeof row);
        m = wasm_i8x16_min(m, row[0]);
        b = wasm_i8x16_min(b, row[1]);
        c = wasm_i8x16_min(c, row[2]);
        d = wasm_i8x16_min(d, row[3]);
    }
    m = wasm_i8x16_min(wasm_i8x16_min(m, b), wasm_i8x16_min(c, d));
    m = wasm_i8x16_min(m, wasm_i64x2_shuffle(m, m, 1, 0));
    m = wasm_i8x16_min(m, wasm_i32x4_shuffle(m, m, 1, 0, 3, 2));
    m = wasm_i8x16_min(m, wasm_i16x8_shuffle(m, m, 1, 0, 3, 2, 5, 4, 7, 6));
    int off = 128 + smaller<int>(wasm_i8x16_extract_lane(m, 0), wasm_i8x16_extract_lane(m, 1));
    if (off)
        for (int i = 0; i < n; i += 16) {
            auto x = wasm_v128_load(a + i);
            wasm_v128_store(a + i, byte_select(x, wasm_i8x16_sub(x, wasm_i8x16_splat(off)),
                                                       wasm_i8x16_eq(x, wasm_i8x16_splat(127))));
        }
#elif BOBCAT_MAX_BLOCK > 256 && defined(__AVX2__)
    auto lo = _mm256_set1_epi8(-1), hi = lo;
    for (int i = 0; i < n; i += 64) {
        lo = _mm256_min_epu8(lo, load32(a + i));
        hi = _mm256_min_epu8(hi, load32(a + i + 32));
    }
    auto v = _mm256_min_epu8(lo, hi);
    auto m = _mm_min_epu8(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
    int off = _mm_extract_epi16(_mm_minpos_epu16(_mm_min_epu8(m, _mm_srli_epi16(m, 8))), 0);
    if (off)
        for (int i = 0; i < n; i += 32) {
            auto u = load32(a + i);
            auto inf = _mm256_cmpeq_epi8(u, _mm256_set1_epi8(-1));
            store32(a + i, _mm256_sub_epi8(u, _mm256_andnot_si256(inf, _mm256_set1_epi8(off))));
        }
#elif defined(__SSSE3__)
    auto m = _mm_set1_epi8(-1);
#if BOBCAT_MAX_BLOCK > 256
    auto p = m, q = m, r = m;
    for (int j = 0; j < n; j += 64) {
        m = _mm_min_epu8(m, _mm_load_si128((__m128i *)(a + j)));
        p = _mm_min_epu8(p, _mm_load_si128((__m128i *)(a + j + 16)));
        q = _mm_min_epu8(q, _mm_load_si128((__m128i *)(a + j + 32)));
        r = _mm_min_epu8(r, _mm_load_si128((__m128i *)(a + j + 48)));
    }
    m = _mm_min_epu8(_mm_min_epu8(m, p), _mm_min_epu8(q, r));
#else
    for (int j = 0; j < n; j += 16)
        m = _mm_min_epu8(m, _mm_load_si128((__m128i *)(a + j)));
#endif
    auto l = _mm_min_epu8(_mm_and_si128(m, _mm_set1_epi16(255)), _mm_srli_epi16(m, 8));
    int off = _mm_extract_epi16(_mm_minpos_epu16(l), 0);
    if (off)
        for (int j = 0; j < n; j += 16) {
            auto u = _mm_load_si128((__m128i *)(a + j));
            auto shift = _mm_andnot_si128(_mm_cmpeq_epi8(u, _mm_set1_epi8(-1)), _mm_set1_epi8(off));
            _mm_store_si128((__m128i *)(a + j), _mm_sub_epi8(u, shift));
        }
#else
    // All state counts are multiples of four.
    int p = 255, q = 255, r = 255, t = 255;
    for (int i = 0; i < n; i += 4) {
        p = smaller(p, int(a[i]));
        q = smaller(q, int(a[i + 1]));
        r = smaller(r, int(a[i + 2]));
        t = smaller(t, int(a[i + 3]));
    }
    int off = smaller(smaller(p, q), smaller(r, t));
    if (off)
        for (int i = 0; i < n; i++)
            if (a[i] != 255)
                a[i] -= off;
#endif
    return off;
}

struct Arena {
    u8 *base;
    int size, used = 0;
    template <class X> X *take(int count) {
        used = (used + 63) & ~63;
        X *r = reinterpret_cast<X *>(base + used);
        used += count * sizeof(X);
        assert(used <= size);
        return r;
    }
};
using Judge = bool (*)(const u8 *, u32, void *);

enum class Policy { Verify, Masked, Best };
struct Check {
    int k;
    Judge fn;
    void *context;
    u8 prev[6][max_bits / 8];
    int np = 0, last = -1, calls = 0;
    bool limited = false;
    Policy policy = Policy::Verify;
    u32 pinned = 0, values = 0;

    Check(int bits, Judge judge, void *ctx) : k(bits), fn(judge), context(ctx) {}
    // Forget only this pass's proposals. The public callback gate
    // tracks duplicates and the total budget across all passes.
    void reset() {
        calls = np = 0;
        last = -1;
        limited = false;
    }
    bool verify(const u8 *msg, int metric, bool remember = false) {
        int n = (k + 7) / 8;
        for (int i = 0; i < np; i++)
            if (!__builtin_memcmp(msg, prev[i], n))
                return false;
        if (remember) {
            assert(np < 6);
            __builtin_memcpy(prev[np++], msg, n);
        }
        assert(calls < 64);
        if (metric >= 0) {
            assert(last <= metric);
            last = metric;
        }
        calls++;
        return fn(msg, k, context);
    }
};
// Four simultaneous outputs can exhaust byte metrics before the next
// eight-tick checkpoint. Normalize halfway as well on those rings.
inline int norm_period(const Compact &w) { return w.m == 4 ? 4 : 8; }
inline int seam_count(const Compact &w, int e) {
    return smaller(256, smaller(w.s, (12 + 4 * e) * (4096 / w.s)));
}
constexpr int work_budget[] = {8000, 22000, 55000, 160000};

struct Engine {
    const Compact &w;
    Check &check;
    const i8 *q;
    u8 *mem;
    int s = w.s, len = w.t, cut = 0;
    Row row{};
    Graph g{};
    Branch *obs;
    int K, *rank, *offset;
    u8 *charge, *terminal, *planes, *dp;
    int width, density = 0, period = norm_period(w);
#ifdef __AVX512BW__
    static int min_pair(const u8 *l, const u8 *r, int s) {
        Z lo = _mm512_set1_epi8(-1);
        for (int i = 0; i < s; i += 64)
            lo = _mm512_min_epu8(lo, _mm512_adds_epu8(_mm512_load_si512(l + i), _mm512_load_si512(r + i)));
        auto y = _mm256_min_epu8(_mm512_castsi512_si256(lo), _mm512_extracti64x4_epi64(lo, 1));
        auto b = _mm_min_epu8(_mm256_castsi256_si128(y), _mm256_extracti128_si256(y, 1));
        return _mm_extract_epi16(
            _mm_minpos_epu16(_mm_min_epu8(_mm_and_si128(b, _mm_set1_epi16(255)), _mm_srli_epi16(b, 8))), 0);
    }
#endif
    // Form a stable short list from only the near-minimum sums. If the
    // filtered band is too narrow the full counting sort is still exact.
    __attribute__((noinline)) void shortlist(Arena a, const u8 *l, const u8 *r) {
        auto sum = [&](int i) { return metric(l[i]) + metric(r[i]); };
        auto hist = a.take<int>(511);
        auto indices = a.take<u16>(s);
        int count = 0;
#ifdef __AVX512BW__
        // Extract a narrow band with a saturating prefilter.
        // Dense lists can go directly to the full histogram.
        int first = min_pair(l, r, s);
        for (int d = first + 48; 2 * K < s && d < 255; d += 48) {
            count = 0;
            for (int i = 0; i < s; i += 64) {
                auto cost = _mm512_adds_epu8(_mm512_load_si512(l + i), _mm512_load_si512(r + i));
                u64 active = _mm512_cmple_epu8_mask(cost, _mm512_set1_epi8(d));
                while (active) {
                    indices[count++] = i + first_set64(active);
                    active &= active - 1;
                }
            }
            if (count >= K)
                break;
        }
#endif
        memset(hist, 0, 511 * sizeof(int));
        if (count < K) {
            for (int i = 0; i < s; i++)
                hist[sum(i)]++;
        } else
            for (int i = 0; i < count; i++)
                hist[sum(indices[i])]++;
        int p = 0, last = 0;
        do {
            int n = hist[last];
            hist[last++] = p;
            p += n;
        } while (p < K);
        auto put = [&](int i) {
            int d = sum(i);
            if (d < last) {
                int j = hist[d]++;
                if (j < K)
                    rank[j] = i;
            }
        };
        if (count < K) {
            for (int i = 0; i < s; i++)
                put(i);
        } else
            for (int i = 0; i < count; i++)
                put(indices[i]);
    }

    int index(int j) const { return cut + j >= len ? cut + j - len : cut + j; }
    const Branch &at(int j) const { return obs[index(j)]; }
    // Score an adjustable interval of candidate cuts. Both directions
    // start from equal metrics outside the interval.
    bool choose(Arena a, int cuts, int warm, int span) {
        auto x = a.take<u8>(s), y = a.take<u8>(s);
        auto f = a.take<u8>(cuts * s), r = a.take<u8>(s);
        __builtin_memset(x, signbit8, s);
        int j = 0;
        for (int i = -warm; i <= span; i++) {
            if (j < cuts && i == j * span / (cuts - 1)) {
                __builtin_memcpy(f + j * s, x, s);
                j++;
            }
            if (i == span)
                break;
            sweep<false>(row, at(i < 0 ? len + i : i), x, y);
            swap_values(x, y);
            if ((i + 1) % period == 0 && normalize(x, s) == 255)
                return false;
        }
        __builtin_memset(x, signbit8, s);
        int shift = 0, least = 1 << 30;
        const u8 *z = nullptr;
        for (int i = span + warm - 1; i >= 0; i--) {
            sweep<true>(row, at(i >= len ? i - len : i), x, y);
            swap_values(x, y);
            if (i % period == 0 && normalize(x, s) == 255)
                return false;
            if (i != (j - 1) * span / (cuts - 1))
                continue;
            auto l = f + (--j) * s;
            int score = mass(l, x, s);
            density += score;
            if (score < least) {
                least = score;
                shift = i;
                z = l;
                __builtin_memcpy(r, x, s);
            }
        }
        assert(j == 0 && z);
        density = density * 12 / cuts;
        shortlist(a, z, r);
        cut = index(shift);
        auto bias = [&](int i) { return (metric(z[i]) - metric(r[i])) / 2; };
        __builtin_memset(charge, metric(255), s);
        __builtin_memset(terminal, metric(255), s);
        int low = 127, high = -127;
        for (int k = 0; k < K; k++) {
            int b = bias(rank[k]);
            low = smaller(low, b);
            high = bounded_max(high, b);
        }
        for (int k = 0; k < K; k++) {
            int i = rank[k];
            charge[i] = metric(bias(i) - low);
            terminal[i] = metric(high - bias(i));
        }
        return true;
    }
    static __attribute__((noinline)) int mass(const u8 *a, const u8 *b, int n) {
        [[maybe_unused]] int low = 511;
        int total = 0;
#ifdef __AVX512BW__
        // If min(a+b) + 68 fits a byte, every sum clipped to 255
        // contributes zero. Otherwise compute both passes at full width.
        int top = min_pair(a, b, n) + 68;
        if (top <= 255) {
            Z sums = _mm512_setzero_si512();
            for (int i = 0; i < n; i += 64) {
                Z cost = _mm512_adds_epu8(_mm512_load_si512(a + i), _mm512_load_si512(b + i));
                Z part = _mm512_subs_epu8(_mm512_set1_epi8(top), cost);
                sums = _mm512_add_epi64(sums, _mm512_sad_epu8(part, _mm512_setzero_si512()));
            }
            return _mm512_reduce_add_epi64(sums);
        }
        auto m = bcast(511);
        for (int j = 0; j < n; j += 32)
            m = _mm512_min_epu16(m, add(_mm512_cvtepu8_epi16(_mm256_load_si256((__m256i *)(a + j))),
                                        _mm512_cvtepu8_epi16(_mm256_load_si256((__m256i *)(b + j)))));
        auto r = _mm256_min_epu16(_mm512_castsi512_si256(m), _mm512_extracti64x4_epi64(m, 1));
        low = _mm_extract_epi16(
            _mm_minpos_epu16(_mm_min_epu16(_mm256_castsi256_si128(r), _mm256_extracti128_si256(r, 1))), 0);
        Z acc = bcast(0);
        for (int j = 0; j < n; j += 32) {
            auto s = add(_mm512_cvtepu8_epi16(_mm256_load_si256((__m256i *)(a + j))),
                         _mm512_cvtepu8_epi16(_mm256_load_si256((__m256i *)(b + j))));
            acc = add(acc, _mm512_subs_epu16(bcast(low + 68), s));
        }
        total = _mm512_reduce_add_epi32(_mm512_madd_epi16(acc, bcast(1)));
#elif defined(__ARM_NEON)
        auto m = vdupq_n_s16(511);
        for (int j = 0; j < n; j += 8)
            m = vminq_s16(m, vaddl_s8(vld1_s8((i8 *)a + j), vld1_s8((i8 *)b + j)));
        auto target = vdupq_n_s16(vminvq_s16(m) + 68);
        auto acc = vdupq_n_s32(0);
        for (int j = 0; j < n; j += 8)
            acc = vpadalq_s16(
                acc, vmaxq_s16(vdupq_n_s16(0),
                               vsubq_s16(target, vaddl_s8(vld1_s8((i8 *)a + j), vld1_s8((i8 *)b + j)))));
        total = vaddvq_s32(acc);
#elif defined(__wasm_simd128__)
        auto m = wasm_i16x8_splat(511);
        auto sum = [&](int j) {
            return wasm_i16x8_add(wasm_i16x8_load8x8(a + j), wasm_i16x8_load8x8(b + j));
        };
        for (int j = 0; j < n; j += 8)
            m = wasm_i16x8_min(m, sum(j));
        auto fold = [](v128_t x) {
            return wasm_i16x8_min(x, wasm_i16x8_shuffle(x, x, 4, 5, 6, 7, 0, 1, 2, 3));
        };
        m = fold(m);
        m = wasm_i16x8_min(m, wasm_i16x8_shuffle(m, m, 2, 3, 0, 1, 6, 7, 4, 5));
        low = smaller<int>(wasm_i16x8_extract_lane(m, 0), wasm_i16x8_extract_lane(m, 1));
        auto acc = wasm_i16x8_splat(0);
        for (int j = 0; j < n; j += 8)
            acc = wasm_i16x8_add(
                acc, wasm_i16x8_max(wasm_i16x8_splat(0), wasm_i16x8_sub(wasm_i16x8_splat(low + 68), sum(j))));
        auto t = wasm_u32x4_extadd_pairwise_u16x8(acc);
        total = wasm_i32x4_extract_lane(t, 0) + wasm_i32x4_extract_lane(t, 1) +
                wasm_i32x4_extract_lane(t, 2) + wasm_i32x4_extract_lane(t, 3);
#else
        for (int j = 0; j < n; j++)
            low = smaller(low, metric(a[j]) + metric(b[j]));
        for (int j = 0; j < n; j++)
            total += bounded_max(0, low + 68 - metric(a[j]) - metric(b[j]));
#endif
        return total;
    }
    // One checkpoint per eight ticks, inside that block's future traceback.
    static constexpr int block = 8;
    u8 *checkpoint(int i) const { return planes + (i / block) * s; }
    u8 *plane(int i) const {
#ifdef __ARM_NEON
        return planes + (i / 8) * s;
#else
        return planes + i * (s / 8);
#endif
    }
    bool early = false;
    // A traceback is constrained to one of the four cheapest open endpoints.
    // Rank the detours on each winning path by local excess. Only a circular,
    // syndrome-zero word is allowed to reach the caller.
    __attribute__((noinline)) bool quick(const u8 *last, u8 *bank) {

        int best[4] = {511, 511, 511, 511}, state[4] = {};
        for (int j = 0; j < K; j++) {
            int x = rank[j], d = metric(last[x]) + metric(terminal[x]);
            if (d >= 255 || d >= best[3])
                continue;
            int a = 3;
            while (a && best[a - 1] > d) {
                best[a] = best[a - 1];
                state[a] = state[a - 1];
                --a;
            }
            best[a] = d;
            state[a] = x;
        }
        int least = 511, turn = -1, first = -1;
#if defined(__AVX512BW__) || BOBCAT_MAX_BLOCK > 256
        // All four endpoints use the same checkpoint metrics. Rebuild each
        // interval once, keeping the endpoint histories separate. The single
        // detour depends on the complete first pass.
#if BOBCAT_MAX_BLOCK > 256 && (defined(__ARM_NEON) || (defined(__SSSE3__) && !defined(__AVX2__)))
        // On shorter rings, endpoint zero often closes immediately.
        // Preserve serial traceback there so a hit can skip the other three.
        const bool replay_four = w.n > 256 && (check.policy == Policy::Verify || !w.r);
        if (replay_four) {
#else
        if (check.policy == Policy::Verify || !w.r) {
#endif
            int pos[4], syn[4]{}, turns[4], excess[4];
            u8 messages[4][N / 8]{};
            for (int h = 0; h < 4; ++h) {
                pos[h] = best[h] < 255 ? state[h] : -1;
                excess[h] = 511;
                int none = -1;
#if BOBCAT_MAX_BLOCK > 256 && defined(__ARM_NEON) && defined(__GNUC__)
                // Keep endpoint initializers scalar in this small stack array.
                asm("" : "+r"(none));
#endif
                turns[h] = none;
            }
            for (int top = len; top;) {
                const int start = (top - 1) / block * block;
                __builtin_memcpy(bank, checkpoint(start), s);
                for (int a = start; a + 1 < top; ++a) {
                    auto src = bank + (a - start) * s;
                    sweep<false>(row, at(a), src, src + s);
                    if ((a + 1) % period == 0)
                        normalize(src + s, s);
                }
                for (int h = 0; h < 4; ++h) {
                    int x = pos[h];
                    for (int i = top - 1; x >= 0 && i >= start; --i) {
                        int j = index(i), b = x & 1, y = x >> 1;
                        const auto &t = obs[j];
                        int c = t.tab[row.sym[y]];
#if BOBCAT_MAX_BLOCK > 256
                        if constexpr (signbit8)
                            c = u8(-c);
#endif
                        if (b)
                            c = t.mag - c;
                        const auto f = bank + (i - start) * s;
#if BOBCAT_MAX_BLOCK > 256
                        int p = metric(f[y]) + c, q = metric(f[y + s / 2]) + t.mag - c;
#else
                        int p = f[y] + c, q = f[y + s / 2] + t.mag - c;
#endif
                        if (std::min(p, q) >= 255) {
                            x = -1;
                            break;
                        }
                        if (std::max(p, q) < 255 && best[h] + std::abs(p - q) < excess[h]) {
                            excess[h] = best[h] + std::abs(p - q);
                            turns[h] = i;
                        }
                        if (j < w.k)
                            messages[h][j / 8] |= b << (j % 8);
                        syn[h] ^= w.col[j] & -b;
                        x = y + (q < p ? s / 2 : 0);
                    }
                    pos[h] = x;
                }
                top = start;
            }
            for (int h = 0; h < 4; ++h) {
                // Even an endpoint invalidated by earlier saturation can
                // have supplied a detour on its valid suffix.
                if (excess[h] < least) {
                    least = excess[h];
                    turn = turns[h];
                    first = h;
                }
                if (pos[h] == state[h] && !syn[h] && check.verify(messages[h], -1, true))
                    return true;
            }
        }
#if BOBCAT_MAX_BLOCK > 256 && (defined(__ARM_NEON) || (defined(__SSSE3__) && !defined(__AVX2__)))
        const int begin = replay_four ? 4 : 0;
#else
        const int begin = check.policy != Policy::Verify && w.r ? 0 : 4;
#endif
#else
        constexpr int begin = 0;
#endif
        // An open endpoint with a pending outer check cannot certify the
        // best checked path. Let the cost-ordered search resolve it.
        for (int h = begin; h < (check.policy != Policy::Verify && w.r ? 1 : 5); h++) {
            bool detour = h == 4;
            if (detour && turn < 0)
                break;
            if (!detour && best[h] >= 255)
                continue;
            u8 msg[N / 8] = {};
            int start = state[detour ? first : h], x = start, crc = 0;
            for (int i = len - 1; i >= 0; i--) {
                int j = index(i), b = x & 1, y = x >> 1;
                const auto &t = obs[j];
                int c = t.tab[row.sym[y]];
                if constexpr (signbit8)
                    c = u8(-c);
                if (b)
                    c = t.mag - c;
                // Reconstruct a single checkpoint interval in the normal replay bank.
                const int start_tick = i / block * block;
                if (i == len - 1 || (i + 1) % block == 0) {
                    __builtin_memcpy(bank, checkpoint(start_tick), s);
                    for (int a = start_tick; a < i; ++a) {
                        auto src = bank + (a - start_tick) * s;
                        sweep<false>(row, at(a), src, src + s);
                        if ((a + 1) % period == 0)
                            normalize(src + s, s);
                    }
                }
                const auto f = bank + (i - start_tick) * s;
                int p = metric(f[y]) + c, q = metric(f[y + s / 2]) + t.mag - c;
                if (std::min(p, q) >= 255) {
                    x = -1;
                    break;
                }
                if (!detour && std::max(p, q) < 255) {
                    int d = best[h] + std::abs(p - q);
                    if (d < least) {
                        least = d;
                        turn = i;
                        first = h;
                    }
                }
                if (j < w.k)
                    msg[j / 8] |= b << (j % 8);
                crc ^= w.col[j] & -b;
                x = y + (((q < p) ^ (detour && turn == i)) ? s / 2 : 0);
            }
            if (x == start && !crc && check.verify(msg, -1, true))
                return true;
        }
        return false;
    }
#if defined(__AVX512BW__) || (BOBCAT_MAX_BLOCK > 256 && defined(__AVX2__))
    // Borrow the checkpoint space for one predecessor bit per state. When
    // the cheapest open path closes, this avoids replaying every interval.
    // A miss rebuilds all checkpoints. Check remembers any rejected offer.
    __attribute__((noinline)) bool survivor(u8 *x, u8 *y) {
        __builtin_memcpy(x, charge, s);
        for (int i = 0; i < len; i++) {
            row.plane = plane(i);
            sweep<false, true>(row, at(i), x, y);
            swap_values(x, y);
            if ((i + 1) % period == 0 && normalize(x, s) == 255)
                return false;
        }
        int best = 255, start = -1;
        for (int j = 0; j < K; j++) {
            int t = rank[j], d = metric(x[t]) + metric(terminal[t]);
            if (d < best) {
                start = t;
                best = d;
            }
        }
        if (start < 0)
            return false;
        int state = start, crc = 0;
        u8 msg[N / 8]{};
        for (int i = len - 1; i >= 0; i--) {
            int j = index(i), b = state & 1;
            if (j < w.k)
                msg[j / 8] |= b << (j % 8);
            crc ^= w.col[j] & -b;
            // The forward butterfly stores even and odd decisions apart.
            int half = s / 2, y = state >> 1;
            state = y + half * bit(plane(i), y + b * half);
        }
        return state == start && !crc && check.verify(msg, -1, true);
    }
#endif
    int first(u8 *x, u8 *y, u8 *bank) {
#if defined(__AVX512BW__) || (BOBCAT_MAX_BLOCK > 256 && defined(__AVX2__))
        if (cap <= 20 && survivor(x, y)) {
            early = true;
            return -1;
        }
#endif
        __builtin_memcpy(x, charge, s);
        offset[0] = 0;
        for (int i = 0; i < len; i++) {
            if (i % block == 0)
                __builtin_memcpy(checkpoint(i), x, s);
            sweep<false>(row, at(i), x, y);
            swap_values(x, y);
            int off = (i + 1) % period == 0 ? normalize(x, s) : 0;
            if (off == 255)
                return -1;
            offset[i + 1] = offset[i] + off;
        }
        bool replay_endpoint = cap <= 20;
#if defined(__AVX512BW__) || (BOBCAT_MAX_BLOCK > 256 && defined(__AVX2__))
        // For a checked ring in Best mode quick only traces the first
        // endpoint. The survivor already traced that same strict winner.
        if (check.policy == Policy::Best && w.r && w.n > 256 && w.scale_repeats() && w.k > 32)
            replay_endpoint = false;
#endif
        if (replay_endpoint && quick(x, bank)) {
            early = true;
            return -1;
        }
        int d = 511;
        for (int j = 0; j < K; j++) {
            int t = rank[j];
            d = smaller(d, metric(x[t]) + metric(terminal[t]));
        }
        return d >= 255 ? -1 : d + offset[len];
    }
    static __attribute__((noinline)) void masks([[maybe_unused]] Row &t) {
#if !defined(__AVX512BW__) && !defined(__wasm_simd128__)
        for (int j = 0; j < 2 * t.h; j += 64) {
            u64 m = 0;
#ifdef __ARM_NEON
            const uint8x16_t wt = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
            auto get = [&](int k) {
                return vandq_u8(wt, vcleq_u8(vld1q_u8(t.alt + j + k), vdupq_n_u8(t.bound)));
            };
            auto z = vpaddq_u8(vpaddq_u8(get(0), get(16)), vpaddq_u8(get(32), get(48)));
            m = vgetq_lane_u64(vreinterpretq_u64_u8(vpaddq_u8(z, z)), 0);
#elif defined(__wasm_simd128__)
            for (int k = 0; k < 64; k += 16)
                m |= u64(wasm_i8x16_bitmask(
                         wasm_u8x16_le(wasm_v128_load(t.alt + j + k), wasm_i8x16_splat(t.bound))))
                     << k;
#elif BOBCAT_MAX_BLOCK > 256 && defined(__AVX2__)
            for (int k = 0; k < 64; k += 32) {
                auto x = load32(t.alt + j + k);
                auto b = _mm256_min_epu8(x, _mm256_set1_epi8(t.bound));
                m |= u64(u32(_mm256_movemask_epi8(_mm256_cmpeq_epi8(x, b)))) << k;
            }
#elif defined(__SSSE3__)
            for (int k = 0; k < 64; k += 16) {
                auto x = _mm_load_si128((__m128i *)(t.alt + j + k));
                m |= u64(_mm_movemask_epi8(_mm_cmpeq_epi8(x, _mm_min_epu8(x, _mm_set1_epi8(t.bound))))) << k;
            }
#else
            for (int k = 0; k < 64; k++)
                m |= u64(t.alt[j + k] <= t.bound) << k;
#endif
            t.bits[j / 64] = m;
        }
#endif
    }
    __attribute__((noinline)) void emit(int i, const u8 *b, int adjust) {
        int ne = g.ne, groups = s / 64, mask = w.mask, high = g.high, col = row.col << 12;
        auto l = g.l, r = g.r;
        auto table = g.e;
        auto costs = row.alt;
        auto f = row.f;
        auto bitmap = row.bits;
        for (int j = 0; j < groups; j++) {
            u64 bits = bitmap[j];
            while (bits) {
                int x = j * 64 + first_set64(bits);
                bits &= bits - 1;
                int y = (x * 2) & mask;
                int win = g.get(r, x, s), alt = win ^ g.get(l, y, s) ^ g.get(l, y + 1, s) ^ col;
                int cost = costs[x] + adjust;
                int gap = costs[x] - metric(b[x]) - metric(f[x]);
                assert(gap >= 0 && gap <= cost && cost <= high);
                // No partial bucket contraction. Bound the list on a pathological
                // tie row by retaining its first forks in state order.
                if (ne == 4096) {
                    g.ne = ne;
                    return;
                }
                table[ne] = {u16(win & 4095),       u16(alt & 4095), u16(i),
                             u8((win ^ alt) >> 12), u8(gap),         u8(cost)};
                ++g.hist[cost];
                g.set(r, x, (win & 0xf000) | ne++, s);
            }
        }
        g.ne = ne;
    }
    bool build(Arena a, int capEvents) {
        auto bank = a.take<u8>(s * block), x = a.take<u8>(s + 64), y = a.take<u8>(s + 64);
        row.g = &g;
        row.bits = a.take<u64>(s / 64);
        row.alt = a.take<u8>(s);
        g.l = a.take<u16>(s + 32);
        g.r = a.take<u16>(s + 32);
        g.remap = a.take<u16>(4096);
        int best = first(x, y, bank);
        if (best < 0)
            return false;
        __builtin_memcpy(x, terminal, s);
        __builtin_memset(g.l, 0, 2 * s);
        for (int h = 0; h < K; h++)
            g.set(g.l, rank[h], h, s);
        int bo = 0;
        for (int top = len; top;) {
            int start = (top - 1) / block * block;
            __builtin_memcpy(bank, checkpoint(start), s);
            for (int i = start; i + 1 < top; i++) {
                auto l = bank + (i - start) * s;
                sweep<false>(row, at(i), l, l + s);
                if ((i + 1) % period == 0)
                    normalize(l + s, s);
            }
            for (int i = top - 1; i >= start; i--) {
                int target = K + (capEvents - K) * (2 * len + 7 * (len - i)) / (10 * len);
                if (g.ne > 4000)
                    g.shrink(smaller(target, 3350), s);
                // Both prefix and suffix are nonnegative. Restrict the open
                // radius so no retained path can cross either saturation wall,
                // including the prefix cost BEFORE the preceding normalization.
                int adjust = offset[i] + bo - best;
                g.trim(target, 254 + adjust - (i ? offset[i] - offset[i - 1] : 0));
                if (g.high < 0 || adjust > 0)
                    return false;
                row.bound = g.high - adjust;
                row.plane = plane(i);
                row.f = bank + (i - start) * s;
                row.col = w.col[index(i)];
#ifdef __ARM_NEON
                if (i == top - 1 || (i & 7) == 7)
                    __builtin_memset(row.plane, 0, s);
#endif
                sweep<true, true>(row, at(i), x, y);
                masks(row);
                emit(i, y, adjust);
                swap_values(g.l, g.r);
                swap_values(x, y);
                if (i % period == 0 && i)
                    bo += normalize(x, s);
            }
            top = start;
        }
        for (int h = 0; h < K; h++) {
            int t = rank[h], c = metric(charge[t]) + metric(x[t]) + bo - best;
            if (c < 0)
                return false;
            if (c <= g.high) {
                int v = g.get(g.l, t, s);
                g.roots[g.nr++] = {{u16(v & 4095), u8(v >> 12)}, c, h};
            }
        }
        return g.nr > 0;
    }
    __attribute__((noinline)) void prepare() {
        __builtin_memset(dp, 255, 64 * K);
        for (int j = 0; j < K; j++)
            dp[j * 64 + (j * width) % 64] = 0;
        for (int i = K; i < g.ne; i++) {
            auto e = g.e[i];
            auto a = dp + 64 * e.a, b = dp + 64 * e.b, z = dp + 64 * i;
#ifdef __AVX512BW__
            auto seq =
                _mm512_broadcast_i32x4(_mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15));
            auto mask = _mm512_xor_si512(seq, _mm512_set1_epi8(e.change));
            auto alt =
                _mm512_adds_epu8(_mm512_shuffle_epi8(_mm512_load_si512(b), mask), _mm512_set1_epi8(e.gap));
            _mm512_store_si512(z, _mm512_min_epu8(_mm512_load_si512(a), alt));
#elif defined(__ARM_NEON)
            const uint8x16_t seq = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
            auto mask = veorq_u8(seq, vdupq_n_u8(e.change)), gap = vdupq_n_u8(e.gap);
            for (int j = 0; j < 64; j += 16)
                vst1q_u8(z + j, vminq_u8(vld1q_u8(a + j), vqaddq_u8(vqtbl1q_u8(vld1q_u8(b + j), mask), gap)));
#elif defined(__wasm_simd128__)
            auto seq = wasm_i8x16_make(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
            auto mask = wasm_v128_xor(seq, wasm_i8x16_splat(e.change)), gap = wasm_i8x16_splat(e.gap);
            for (int j = 0; j < 64; j += 16)
                wasm_v128_store(
                    z + j,
                    wasm_u8x16_min(wasm_v128_load(a + j),
                                   wasm_u8x16_add_sat(wasm_i8x16_swizzle(wasm_v128_load(b + j), mask), gap)));
#elif defined(__SSSE3__)
            auto seq = _mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
            auto mask = _mm_xor_si128(seq, _mm_set1_epi8(e.change)), gap = _mm_set1_epi8(e.gap);
            for (int j = 0; j < 64; j += 16)
                _mm_store_si128(
                    (__m128i *)(z + j),
                    _mm_min_epu8(
                        _mm_load_si128((__m128i *)(a + j)),
                        _mm_adds_epu8(_mm_shuffle_epi8(_mm_load_si128((__m128i *)(b + j)), mask), gap)));
#else
            for (int j = 0; j < 64; j++)
                z[j] = smaller<int>(a[j], e.gap + b[j ^ e.change]);
#endif
        }
    }
    struct Candidate {
        int d, state, target;
        u8 toggle[(T + 7) / 8], msg[N / 8];
    };
    Candidate *list;
    int count = 0, cap = 64, order[64];
    struct Frame {
        NodeId id;
        u8 need, rem;
    };
    Frame *path;
    bool select(int &work, int low, int high, int &next) {
        // Seams sharing a terminal bucket give admissible bounds. Only a leaf
        // with the exact requested start/end identity may pass.

        // Build appends surviving roots in rank order. Their original
        // ordinals still identify the terminal buckets after pruning.
        for (int r = 0; r < g.nr; ++r) {
            auto root = g.roots[r];
            int h = root.ordinal;
            int id0 = root.path.id;
            int end = high;
            if (count == cap)
                end = smaller(end, list[order[count - 1]].d - 1);
            auto data = dp + (h * width) % 64;
            const int stride = 64;
            int bound = root.d + data[id0 * stride + root.path.crc];
            if (bound > end) {
                next = smaller(next, bound);
                continue;
            }
            {
                if (high < g.high)
                    next = smaller(next, high + 1);
                const int d = end;
                int depth = 0, id = id0, need = root.path.crc, rem = d - root.d;
                for (;;) {
                    if (--work < 0) {
                        check.limited = true;
                        return count != 0;
                    }
                    if (d - rem <= end && id < K) {
                        if (id == h && !need && d - rem >= low) {
                            int metric = d - rem;
                            int index = count < cap ? count++ : order[count - 1];
                            Candidate &c = list[index];
                            c.d = metric;
                            c.state = rank[h];
                            c.target = rank[h];
                            __builtin_memset(c.toggle, 0, (len + 7) / 8);
                            for (int j = 0; j < depth; j++)
                                flip(c.toggle, g.e[path[j].id].tick);
                            int u = count - 1;
                            while (u && list[order[u - 1]].d > metric) {
                                order[u] = order[u - 1];
                                --u;
                            }
                            order[u] = index;
                            if (count == cap) {
                                end = list[order[count - 1]].d - 1;
                            }
                        }
                    } else if (id >= K && data[id * stride + need] <= rem + end - d) {
                        auto e = g.e[id];
                        if (e.gap + data[e.b * stride + (need ^ e.change)] <= rem + end - d) {
                            path[depth++] = {NodeId(id), u8(need), u8(rem)};
                            need ^= e.change;
                            id = e.b;
                            rem -= e.gap;
                            continue;
                        }
                        id = e.a;
                        continue;
                    }
                    if (!depth)
                        break;
                    auto f = path[--depth];
                    id = g.e[f.id].a;
                    rem = f.rem;
                    need = f.need;
                }
            }
        }
        return true;
    }
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 256
    // A second, bounded walk on the same graph leaves the incumbent
    // and the arena allocation unchanged. Compare only closed paths on
    // the repeated four-output ring, before rounding the observations.
    __attribute__((noinline)) void compare_closed() {
        Candidate *original = list;
        const Candidate *best = original;
        Candidate extra[3];
        int work = 3000, next = g.high + 1;
        list = extra;
        count = 0;
        cap = 3;
        select(work, 0, smaller(g.high, best->d + 8), next);
        u8 first[T];
        int delta = 0;
        for (int j = -1; j < count; ++j) {
            const Candidate &c = j < 0 ? *original : extra[order[j]];
            if (j >= 0 && c.state == original->state &&
                !__builtin_memcmp(c.toggle, original->toggle, (len + 7) / 8))
                continue;
            int x = c.state, cost = 0;
            for (int i = 0; i < len; ++i) {
#ifdef __ARM_NEON
                int u = ((plane(i)[x] >> (i & 7)) & 1) ^ bit(c.toggle, i);
#else
                int u = bit(plane(i), x) ^ bit(c.toggle, i);
#endif
                int y = w.symbol(2 * x + u);
                x = (2 * x + u) & w.mask;
                if (j < 0) {
                    first[i] = u8(y);
                    continue;
                }
                for (unsigned d = first[i] ^ y; d; d &= d - 1) {
                    int h = first_set32(d);
                    for (int z = 4 * index(i) + h; z < w.n; z += w.period)
                        cost += (y >> h & 1) ? q[z * w.stride % w.n] : -q[z * w.stride % w.n];
                }
            }
            if (cost < delta) {
                delta = cost;
                best = &c;
            }
        }
        list = original;
        if (best != original) {
            list->state = list->target = best->state;
            list->d = best->d;
            __builtin_memcpy(list->toggle, best->toggle, (len + 7) / 8);
        }
        order[0] = 0;
        cap = count = 1;
    }
#endif
    __attribute__((noinline)) CONTROL bool replay() {
        for (int l = 0; l < count; l += 4) {
            Candidate *group[4];
            unsigned state[4];
            for (int h = 0; h < 4; h++) {
                auto c = list + order[smaller(l + h, count - 1)];
                group[h] = c;
                state[h] = c->state;
                __builtin_memset(c->msg, 0, (w.k + 7) / 8);
            }
            for (int i = 0; i < len; i++) {
                int j = i + cut;
                if (j >= len)
                    j -= len;
#ifdef __ARM_NEON
                auto p = planes + (i / 8) * s;
#else
                auto p = planes + i * (s / 8);
#endif
#pragma GCC unroll 4
                for (int h = 0; h < 4; h++) {
                    unsigned x = state[h];
#ifdef __ARM_NEON
                    int winner = (p[x] >> (i & 7)) & 1;
#else
                    int winner = (p[x / 8] >> (x & 7)) & 1;
#endif
                    int b = winner ^ ((group[h]->toggle[i / 8] >> (i & 7)) & 1);
                    if (j < w.k)
                        group[h]->msg[j / 8] |= b << (j & 7);
                    state[h] = (2 * x + b) & w.mask;
                }
            }
            for (int h = 0; h < 4 && l + h < count; h++) {
                auto &c = *group[h];
                assert(state[h] == unsigned(c.target));
                if (check.verify(c.msg, c.d))
                    return true;
                if (check.calls >= cap)
                    return false;
            }
        }
        return false;
    }
    __attribute__((noinline)) bool run(int mode) {
        constexpr int limits[] = {8, 20, 40, 64}, events[] = {880, 1750, 3100, 3990};
        constexpr int radii[] = {94, 102, 115, 125};
        cap = check.policy == Policy::Best ? 1 : limits[mode];
        K = seam_count(w, mode);
        int radius = radii[mode], goal = events[mode];
        int cuts = mode == 3 ? 12 : mode == 0 ? 8 : 10;
        constexpr int first_warm = 40, first_span = 84;
        int warm = smaller(len / 2, mode == 3 ? 72 : mode == 2 ? 65 : mode == 1 ? 55 : first_warm);
        int span = smaller(len - 1, mode == 3 ? 220 : mode == 2 ? 176 : mode == 1 ? 120 : first_span);

        // Only n-t ticks on a punctured two-output ring supply a second
        // observation. Scale the seam window by their mean spacing.
        const bool high_rate = 3 * w.k >= 2 * w.n;
        const bool sparse = w.r == 4 && high_rate;
        // On short rings the two initial fronts can already cover the
        // entire ring, or second observations can be four ticks apart.
        const bool tight_cut = w.r == 2 && high_rate && w.n <= 256 &&
                               (len <= 2 * first_warm + first_span || len >= 4 * (w.n - len));
        const bool full_radius = (sparse || tight_cut) && check.policy == Policy::Verify;
        const bool extend = sparse || full_radius || w.sparse_pair();
        const bool first_list = full_radius && mode == ULTRA_FAST;
        if (extend) {
            const int reach = smaller(len / 4, 2 * w.v * len / (w.n - len));
            if (first_list) {
                // Give both fronts more evidence before the first cut.
                // The two directions can overlap by up to a quarter turn.
                warm = 2 * reach;
                span = reach;
                // Keep enough low-cost detours for the chosen starts.
                // The first list retains its own proposal and visit limits.
                goal = events[FAST];
            } else {
                warm = bounded_max(warm, reach);
                span = bounded_max(span, 2 * reach);
            }
            if (sparse && check.policy != Policy::Verify)
                K *= 2;
            // Keep the same first list across the register-size change.
            // Two-check rings also need room for detours on retries.
            if (first_list || (w.r == 2 && check.policy == Policy::Verify))
                K = 48;
            if (mode == ULTRA_FAST && check.policy != Policy::Best)
                cap = 12;
        }
        if (w.scale_repeats()) {
            K = 64 + 32 * mode;
            warm = smaller(len, 48 + 8 * mode);
        }
        K = smaller(s, K);
        cuts = smaller(cuts, span + 1);
        width = 1 << w.r;
        assert(K > 0 && K <= 256 && cuts > 1 && warm <= len && span < len && radius < 255);
        Arena a{mem, 491520};
        obs = a.take<Branch>(len);
        int sum = 0, mx = -1, window = smaller(w.v, len);
        int total = 0;
        for (int i = 0; i < len; i++) {
            auto a = w.at(i, q);
            total += a.mag;
            obs[i].set(a);
        }
        // A single transmitted leg per tick rarely needs rescaling.
        if (total > len * (sparse ? 108 : 72)) {
            int shift = total > len * 180 ? 3 : 2;
            for (int i = 0; i < len; i++) {
                auto a = w.at(i, q);
                a.mag = 0;
                for (auto &x : a.ll) {
                    int weight = (std::abs(x) + (1 << (shift - 1))) >> shift;
                    x = x < 0 ? -weight : weight;
                    a.mag += weight;
                }
                obs[i].set(a);
            }
            period = 4;
        }
        for (int i = 0; i < len + window - 1; i++) {
            sum += obs[i % len].mag;
            if (i >= window)
                sum -= obs[i - window].mag;
            if (i >= window - 1 && sum > mx) {
                mx = sum;
                cut = (i + 1 - window / 2 + len - span / 2) % len;
            }
        }
        // The window can span the same observations at several tiers.
        // Spread verified retries around the ring instead of spending the
        // remaining list on nearly identical cuts.
        if ((extend || w.scale_repeats()) && check.policy == Policy::Verify) {
            constexpr int quarter[] = {0, 2, 1, 3};
            cut = (cut + quarter[mode] * len / 4) % len;
        }
        auto sym = a.take<u8>(s / 2);
#ifdef __AVX512BW__
        auto base_sym = _mm512_loadu_si512(w.sym);
        for (int j = 0; j < s / 2; j += 64)
            _mm512_store_si512(sym + j, _mm512_xor_si512(base_sym, _mm512_set1_epi8(w.hi[j / 64])));
#else
        for (int j = 0; j < s / 2; j++)
            sym[j] = w.lut(j);
#endif
        row.sym = sym;
        row.h = s / 2;
        rank = a.take<int>(K);
        charge = a.take<u8>(s);
        terminal = a.take<u8>(s);
        if (!choose(a, cuts, warm, span))
            return false;
        offset = a.take<int>(len + 1);
        g.roots = a.take<Root>(K);
        g.e = a.take<Event>(4096);
        g.ne = g.K = K;
        constexpr int base[] = {98, 103, 109, 114};
        int bucket = 1024, predicted = base[mode];
        while (bucket * 2 <= density) {
            bucket *= 2;
            predicted -= 9;
        }

        // Sparse observations crowd the cut even on a good path.
        // Preserve each verified tier's radius so retries can add detours.
        // The event budget and saturation bounds still apply on every row.
        predicted -= 9 * (density - bucket) / bucket;
        g.high = full_radius ? radius : smaller(radius, bounded_max(46, predicted));
        int tr = ((len + block - 1) / block) * s;
        planes = mem + a.size - tr;
        a.size -= tr;
        if (!build(a, goal))
            return early;
        list = a.take<Candidate>(cap);
        path = a.take<Frame>(len);
        if (g.ne * 64 + 63 > a.size - a.used) {
            int previous = g.ne;
            g.shrink((a.size - a.used - 63) / 64, 0);
            for (int j = 0; j < g.nr; j++) {
                auto &id = g.roots[j].path.id;
                assert(id < previous);
                id = g.remap[id];
            }
        }
        dp = a.take<u8>(64 * g.ne);
        prepare();
        int work = work_budget[mode], lo = 0, hi = smaller(g.high, 52);
        for (;;) {
            int next = g.high + 1;
            if (!select(work, lo, hi, next))
                return false;
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 256
            if (count && mode == DEEP && check.policy == Policy::Best && w.n > 256 &&
                w.scale_repeats() && w.k > 32)
                compare_closed();
#endif
            if (replay())
                return true;
            if (check.limited || next > g.high || count == cap || check.calls >= cap || hi == g.high)
                return false;
            count = 0;
            lo = next;
            hi = g.high;
        }
    }
};
// Parity-check OSD. Each coordinate is represented by one 32-bit column.
// Differential impulse response y1/y0 supplies all parity rows by rotation.
struct Osd {
    u32 raw[N], H[N], basis[32], coeff[32], sy;
    u16 order[N], freepos[N], pivot[32], counts[130], value[4][256];
    u8 hard[N], weight[N];
    struct Item {
        int d;
        u32 mask;
        int a, b, c, e;
    };
    Item list[64];
    int used, limit, keep;
    static int offers(const Compact &w, int effort) {
        constexpr int budgets[] = {16, 24, 40, 64};
        // With at most one check per register bit, many words can tie.
        return w.n - w.k <= w.v ? smaller(64, 16 << effort) : budgets[effort];
    }
    void put(Item x) {
        if (used == limit && list[limit - 1].d <= x.d)
            return;
        int j = used < limit ? used++ : limit - 1;
        while (j && list[j - 1].d > x.d) {
            list[j] = list[j - 1];
            j--;
        }
        list[j] = x;
    }
    void add_item(int base, u32 s, int a = -1, int b = -1, int c = -1, int e = -1) {
        int cost =
            base + value[0][s & 255] + value[1][s >> 8 & 255] + value[2][s >> 16 & 255] + value[3][s >> 24];
        put({cost, s, a, b, c, e});
    }
#ifdef __AVX512BW__
    alignas(64) u16 nibbles[4][32];
    void make_tables() {
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 32; ++i)
                nibbles[j][i] = value[(i / 16) * 2 + j / 2][(i % 16) << (4 * (j % 2))];
    }
    // Both halves of a 32-bit column contribute four nibbles. Each
    // permutation scores one nibble per half across sixteen columns.
    __attribute__((noinline)) void final_bits(int start, int end, int base, u32 s, int a, int b, int c = -1) {
        for (int i = start; i < end; i += 16) {
            if (used == limit && base + weight[i] >= list[limit - 1].d)
                break;
            const unsigned valid = 65535u >> (16 - smaller(16, end - i));
            unsigned mask = valid;
            if (used == limit) {
                Z m = _mm512_xor_si512(_mm512_set1_epi32(s), _mm512_maskz_loadu_epi32(valid, H + i));
                Z sums = _mm512_setzero_si512();
#pragma GCC unroll 4
                for (int j = 0; j < 4; ++j) {
                    Z index = _mm512_or_si512(_mm512_and_si512(m, bcast(15)), _mm512_set1_epi32(16 << 16));
                    sums = add(sums, _mm512_permutexvar_epi16(index, _mm512_load_si512(nibbles[j])));
                    m = _mm512_srli_epi16(m, 4);
                }
                Z costs = _mm512_add_epi32(_mm512_madd_epi16(sums, bcast(1)),
                                           _mm512_cvtepu8_epi32(_mm_maskz_loadu_epi8(valid, weight + i)));
                mask =
                    _mm512_mask_cmplt_epi32_mask(valid, costs, _mm512_set1_epi32(list[limit - 1].d - base));
            }
            // The worst retained score can only decrease once full.
            // Recheck survivors in order so equal scores keep their place.
            while (mask) {
                int j = i + first_set32(mask);
                add_item(base + weight[j], s ^ H[j], a, b, c < 0 ? j : c, c < 0 ? -1 : j);
                mask &= mask - 1;
            }
        }
    }
#endif
    // The ordered basis and pivot costs are shared by all verified passes.
    __attribute__((noinline)) void prepare(const Compact &w, const i8 *q, int requested) {
        keep = offers(w, requested);
        int n = w.n, k = w.k, d = n - k;
        assert(!w.r && d <= 32 && w.anchor);
        w.columns(raw, weight);
        __builtin_memset(counts, 0, sizeof counts);
        for (int i = 0; i < n; i++) {
            counts[1 + std::abs(q[i])]++;
            hard[i] = q[i] < 0;
        }
        for (int i = 1; i < 129; i++)
            counts[i] += counts[i - 1];
        for (int i = 0; i < n; i++)
            order[counts[std::abs(q[i])]++] = i;
        __builtin_memset(basis, 0, sizeof basis);
        int r = 0, f = 0;
        sy = 0;
        for (int i = 0; i < n; i++) {
            int p = order[i];
            u32 a = raw[p], b = 0;
            while (a) {
                int h = first_set32(a);
                if (!basis[h]) {
                    basis[h] = a;
                    pivot[r] = p;
                    u32 one = 1u << r++;
                    coeff[h] = b ^ one;
                    b = one;
                    break;
                }
                a ^= basis[h];
                b ^= coeff[h];
            }
            if (!a) {
                H[f] = b;
                weight[f] = std::abs(q[p]);
                freepos[f++] = p;
            }
            sy ^= b & -u32(hard[p]);
        }
        assert(r == d && f == k);
        for (int h = 0; h < 4; h++) {
            value[h][0] = 0;
#ifdef __AVX512BW__
            // Appending one pivot doubles the table. Each new subset
            // adds its weight to the matching subset without that pivot.
            auto *row = value[h];
            for (int b = 0; b < 8; ++b) {
                int l = 8 * h + b, span = 1 << b;
                int cost = l < d ? std::abs(q[pivot[l]]) : 0;
                if (b < 4) {
                    for (int j = 0; j < span; ++j)
                        row[j + span] = row[j] + cost;
                } else {
                    auto z = _mm256_set1_epi16(cost);
                    for (int j = 0; j < span; j += 16) {
                        auto x = _mm256_loadu_si256((const __m256i *)(row + j));
                        _mm256_storeu_si256((__m256i *)(row + j + span), _mm256_add_epi16(x, z));
                    }
                }
            }
#else
            for (int i = 1; i < 256; i++) {
                int l = 8 * h + first_set32(i);
                value[h][i] = value[h][i & (i - 1)] + (l < d ? std::abs(q[pivot[l]]) : 0);
            }
#endif
        }
#ifdef __AVX512BW__
        make_tables();
#endif
        used = 0;
    }
    __attribute__((noinline)) bool run(const Compact &w, Check &ck, int effort) {
        const int k = w.k;
        // The verified search bounds triples and quadruples by the sum
        // of their reliability ranks. Try pairs first, then remember the
        // first offer since the wider pass includes the same pairs.
        const bool progressive = ck.policy == Policy::Verify;
        const bool extended = progressive || w.n - k > tight;
        constexpr int spans[] = {68, 80, 88, 96}, fourths[] = {0, 0, 52, 68};
        constexpr int widths[] = {12, 20, 28, 96};
        const int span = extended ? spans[effort] : widths[effort];
        // With 25 to 32 checks many close contenders need three or
        // four free positions. Extend only the last verified pass.
        const bool widen = progressive && effort == DEEP && w.n - k > tight;
        const int triples = widen ? 144 : span;
        const int fourth = widen ? 80 : extended ? fourths[effort] : (effort == DEEP ? 42 : 0);
        const int budget = extended ? offers(w, effort) : effort == ULTRA_FAST ? 8 : effort == FAST ? 24 : 64;
        const int prev = progressive && effort ? spans[effort - 1] : 0;
        const int prev4 = progressive && effort ? fourths[effort - 1] : 0;
        bool pairs = progressive && effort == ULTRA_FAST;
        for (;;) {
            // Keep the requested tier's full prefix on every verified pass.
            // Adding subsets can only push a discarded item further back.
            limit = pairs || ck.policy == Policy::Best ? 1 : progressive ? keep : budget;
            assert(limit > 0 && limit <= 64);
            if (!prev) {
                used = 0;
                add_item(0, sy);
            }
            auto cut = [&](int cost) { return used == limit && cost >= list[used - 1].d; };
            for (int i = 0; i < k; i++) {
                int u = weight[i];
                if (cut(u))
                    break;
                u32 one = sy ^ H[i];
                if (!prev)
                    add_item(u, one, i);
                for (int j = i + 1; j < smaller(k, span); j++) {
                    int v = u + weight[j];
                    if (cut(v))
                        break;
                    u32 two = one ^ H[j];
                    if (j >= prev)
                        add_item(v, two, i, j);
                    if (pairs || (!extended && effort == ULTRA_FAST))
                        continue;
                    int third = extended ? triples - i - j : span;
                    for (int l = j + 1; l < smaller(k, third); l++) {
                        int cost = v + weight[l];
                        if (cut(cost))
                            break;
#ifdef __AVX512BW__
                        // Only batch triples once no fourth change can follow.
                        if ((extended ? 2 * l + 1 + i + j : l + 1) >= fourth) {
                            final_bits(bounded_max(l, prev - i - j), smaller(k, third), v, two, i, j);
                            break;
                        }
#endif
                        u32 three = two ^ H[l];
                        if (i + j + l >= prev)
                            add_item(cost, three, i, j, l);
                        int end = extended ? fourth - i - j - l : fourth;
                        int start = bounded_max(l + 1, prev4 - i - j - l);
#ifdef __AVX512BW__
                        if (start + 8 <= smaller(k, end)) {
                            final_bits(start, smaller(k, end), cost, three, i, j, l);
                            continue;
                        }
#endif
                        for (int h = start; h < smaller(k, end); h++) {
                            int cost4 = cost + weight[h];
                            if (cut(cost4))
                                break;
                            add_item(cost4, three ^ H[h], i, j, l, h);
                        }
                    }
                }
            }
            for (int j = 0; j < used && ck.calls < budget; j++) {
                const auto &a = list[j];
                auto toggle = [&]() {
                    for (int i : {a.a, a.b, a.c, a.e})
                        if (i >= 0)
                            hard[freepos[i]] ^= 1;
                    for (u32 b = a.mask; b; b &= b - 1)
                        hard[pivot[first_set32(b)]] ^= 1;
                };
                toggle();
                u8 msg[N / 8];
                bool valid = w.inverse<true>(hard, msg);
                assert(valid);
                (void)valid;
                toggle();
                if (ck.verify(msg, pairs ? -1 : a.d, pairs))
                    return true;
            }
            if (!pairs)
                break;
            pairs = false;
        }
        return false;
    }
};
static_assert(sizeof(Osd) <= 19456);

static __attribute__((noinline)) int entering(const Compact &w, const i8 *q) {
    int x = 0, i = 0;
#ifdef __SSSE3__
    // Each negative LLR contributes the corresponding 12-bit seam column.
    // XOR across the eight word lanes before the short scalar tail.
    auto a = _mm_setzero_si128();
    for (; i + 16 <= w.n; i += 16) {
        auto h = _mm_cmpgt_epi8(_mm_setzero_si128(), _mm_loadu_si128((const __m128i *)(q + i)));
        auto lo = _mm_loadu_si128((const __m128i *)(w.seam + i));
        auto hi = _mm_loadu_si128((const __m128i *)(w.seam + i + 8));
        a = _mm_xor_si128(a, _mm_and_si128(lo, _mm_unpacklo_epi8(h, h)));
        a = _mm_xor_si128(a, _mm_and_si128(hi, _mm_unpackhi_epi8(h, h)));
    }
    a = _mm_xor_si128(a, _mm_srli_si128(a, 8));
    a = _mm_xor_si128(a, _mm_srli_si128(a, 4));
    a = _mm_xor_si128(a, _mm_srli_si128(a, 2));
    x = _mm_extract_epi16(a, 0);
#elif defined(__ARM_NEON) || defined(__wasm_simd128__)
    using Signs = i8 __attribute__((vector_size(8)));
    using Columns = u16 __attribute__((vector_size(16)));
    Columns sum{};
    for (; i + 8 <= w.n; i += 8) {
        Signs signs;
        Columns rows;
        __builtin_memcpy(&signs, q + i, sizeof signs);
        __builtin_memcpy(&rows, w.seam + i, sizeof rows);
        sum ^= rows & __builtin_convertvector(signs >> 7, Columns);
    }
    u64 halves[2];
    __builtin_memcpy(halves, &sum, sizeof sum);
    u64 a = halves[0] ^ halves[1];
    a ^= a >> 32;
    x = u16(a ^ (a >> 16));
#endif
    for (; i < w.n; i++)
        x ^= w.seam[i] & -int(q[i] < 0);
    return x;
}

// Each leg has both endpoint taps. Invert the right half from the
// tail-biting end register, independently of the forward recurrence.
// Use the same target as parity() and next() so both stay inline.
static __attribute__((noinline)) bool two(const Compact &w, const u8 *h, u8 *msg, int x) {
    int y = x, c = 0;
    __builtin_memset(msg, 0, (w.t + 7) / 8);
    const int half = w.t / 2;
    unsigned a_out = 0, b_out = 0;
#ifndef __x86_64__
#pragma GCC unroll 4
#endif
    for (int i = 0; i < half; i++) {
        int j = w.t - 1 - i;
        int a = w.location[i], b = w.location[j], p = a >> 4, q = b >> 4;
        int f = w.g[!(a & 1)], g = w.g[!(b & 1)];
        x = (x & w.mask) * 2;
        x |= h[p] ^ parity(x & f);
        int z = h[q] ^ parity(y & g);
        y |= z << w.v;
        if (((a & 3) == 3 && h[w.next(p)] != parity(x & w.g[1])) ||
            ((b & 3) == 3 && h[w.next(q)] != parity(y & w.g[1])))
            return false;
        c ^= (w.col[i] & -(x & 1)) ^ (w.col[j] & -(y & 1));
        a_out = (a_out >> 1) | ((x & 1) << 7);
        b_out = b_out * 2 + (y & 1);
        if (i % 8 == 7)
            msg[i / 8] = a_out;
        if (j % 8 == 0)
            msg[j / 8] = b_out;
        y >>= 1;
    }
    if (half % 8)
        msg[half / 8] |= a_out >> (8 - half % 8);
    int r = w.t - half;
    if (r % 8)
        msg[r / 8] |= b_out << (r % 8);
    if (w.t % 2) {
        int a = w.location[half], p = a >> 4;
        x = (x & w.mask) * 2;
        x |= h[p] ^ parity(x & w.g[!(a & 1)]);
        if ((a & 3) == 3 && h[w.next(p)] != parity(x & w.g[1]))
            return false;
        c ^= w.col[half] & -(x & 1);
        msg[half / 8] |= (x & 1) << (half % 8);
    }
    if (w.k % 8)
        msg[w.k / 8] &= (1 << (w.k % 8)) - 1;
    return !c && (x & w.mask) == y;
}

static __attribute__((noinline)) bool greedy(const Compact &w, Check &ck, const i8 *q) {
    u8 hard[max_bits], msg[max_bits / 8];
    // An erasure cannot certify an error-free hard slice.
    int i = 0;
    for (; i + 8 <= w.n; i += 8) {
        u64 x;
        __builtin_memcpy(&x, q + i, 8);
        constexpr u64 ones = 0x0101010101010101ULL;
        if ((x - ones) & ~x & (ones << 7))
            return false;
        x = (x >> 7) & ones;
        __builtin_memcpy(hard + i, &x, 8);
    }
    for (; i < w.n; i++) {
        if (!q[i])
            return false;
        hard[i] = q[i] < 0;
    }
    const int x = entering(w, q);
    return (w.m == 2 ? two(w, hard, msg, x) : w.inverse<true>(hard, msg, x)) && ck.verify(msg, 0, true);
}
static __attribute__((noinline)) CONTROL bool wide(const Compact &w, Check &check, const i8 *q, u8 *mem,
                                                   int e) {
    Engine eng{w, check, q, mem};
    return eng.run(e);
}
namespace compact {

struct alignas(64) Row {
    int h;
    const u8 *sym, *hi;

    const u8 *f;
    u8 *plane;
    int col, bound;
    // One fork mask per 64 states, plus the cost of the runner-up.
    u64 *bits;
    u8 *alt;
#ifdef __wasm_simd128__
    using Block = decltype(wasm_i8x16_splat(0));
    Block labels[2048 / 16];

    void expand() {
        // Every sweep uses the same half-state labels. Expand the two
        // parts once so each swizzle needs only one contiguous load.
        assert(h <= 2048 && h % 64 == 0);
        for (int g = 0; g < h / 64; ++g) {
            auto high = wasm_i8x16_splat(hi[g]);
            for (int j = 0; j < 4; ++j) {
                Block low;
                __builtin_memcpy(&low, sym + 16 * j, sizeof low);
                labels[4 * g + j] = low ^ high;
            }
        }
    }
#endif
};
#ifdef __AVX512BW__
inline void unzip(Z a, Z b, Z &even, Z &odd) {
    auto sh = _mm512_broadcast_i32x4(_mm_setr_epi8(0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15));
    a = _mm512_shuffle_epi8(a, sh);
    b = _mm512_shuffle_epi8(b, sh);
    even = _mm512_permutex2var_epi64(a, _mm512_set_epi64(14, 12, 10, 8, 6, 4, 2, 0), b);
    odd = _mm512_permutex2var_epi64(a, _mm512_set_epi64(15, 13, 11, 9, 7, 5, 3, 1), b);
}
inline void zip(u8 *dst, Z u, Z v) {
    Z a = _mm512_unpacklo_epi8(u, v), b = _mm512_unpackhi_epi8(u, v);
    _mm512_store_si512(dst, _mm512_permutex2var_epi64(a, _mm512_set_epi64(11, 10, 3, 2, 9, 8, 1, 0), b));
    _mm512_store_si512(dst + 64,
                       _mm512_permutex2var_epi64(a, _mm512_set_epi64(15, 14, 7, 6, 13, 12, 5, 4), b));
}
#elif defined(__AVX2__)
inline __m256i load32(const void *p) { return _mm256_load_si256((const __m256i *)p); }
inline void store32(void *p, __m256i a) { _mm256_store_si256((__m256i *)p, a); }
#endif
// No scalar fork processing inside the SIMD loop. Write a compact mask,
// then visit set bits in canonical state order after the row is complete.
template <bool back, bool emit = false>
#if defined(__clang__) && defined(__ARM_NEON)
// Keep the branch table by reference. Promoting its fields to vector
// arguments forces callers to save them across sweeps.
__attribute__((used))
#endif
__attribute__((noinline)) void
sweep(const Row &t, const Branch &o, const u8 *__restrict a, u8 *__restrict z) {

    [[maybe_unused]] const u8 *sym = t.sym;
    [[maybe_unused]] const u8 *f = t.f;
    [[maybe_unused]] u8 *plane = t.plane;
    [[maybe_unused]] u8 *alt = t.alt;
    [[maybe_unused]] u64 *bitmap = t.bits;
    [[maybe_unused]] int col = t.col, bound = t.bound;
    const int h = t.h;
#ifdef __AVX512BW__
    const Z tab = _mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)o.tab));
    const Z mag = _mm512_set1_epi8(o.mag);
    for (int j = 0; j < h; j += 64) {
        Z l, r;
        if constexpr (back)
            unzip(_mm512_load_si512(a + 2 * j), _mm512_load_si512(a + 2 * j + 64), l, r);
        else {
            l = _mm512_load_si512(a + j);
            r = _mm512_load_si512(a + h + j);
        }
        Z x = _mm512_shuffle_epi8(tab,
                                  _mm512_xor_si512(_mm512_load_si512(sym), _mm512_set1_epi8(t.hi[j / 64]))),
          y = _mm512_sub_epi8(mag, x);
        Z p = _mm512_adds_epu8(l, x), q = _mm512_adds_epu8(r, y);
        Z d = _mm512_adds_epu8(l, y), e = _mm512_adds_epu8(r, x);
        Z u = _mm512_min_epu8(p, q), v = _mm512_min_epu8(d, e);
        if constexpr (!back)
            zip(z + 2 * j, u, v);
        else {
            _mm512_store_si512(z + j, u);
            _mm512_store_si512(z + h + j, v);
            if constexpr (emit) {
                u64 m = _mm512_cmplt_epu8_mask(q, p), n = _mm512_cmplt_epu8_mask(e, d);
                ((u64 *)plane)[j / 64] = m;
                ((u64 *)plane)[(j + h) / 64] = n;
                Z limit = _mm512_set1_epi8(bound), pre0 = _mm512_load_si512(f + j),
                  b = _mm512_load_si512(f + h + j);
                auto record = [&](int k, Z pre, Z worst) {
                    Z cost = _mm512_adds_epu8(pre, worst);
                    u64 mask = _mm512_cmple_epu8_mask(cost, limit);
                    bitmap[k / 64] = mask;
                    _mm512_store_si512(alt + k, cost);
                };
                record(j, pre0, _mm512_max_epu8(p, q));
                record(h + j, b, _mm512_max_epu8(d, e));
            }
        }
    }
#elif defined(__ARM_NEON)
    const auto tab = vld1q_u8(o.tab);
    const auto mag = vdupq_n_s8(-o.mag);
    // Eight inputs in each half of a 128-butterfly block.
    for (int start = 0; start < h; start += 64) {
#pragma GCC unroll 2
        for (int j = start; j < start + 64; j += 16) {
            int8x16_t l, r;
            if constexpr (back) {
                auto x = vld1q_s8((const i8 *)a + 2 * j), y = vld1q_s8((const i8 *)a + 2 * j + 16);
                l = vuzp1q_s8(x, y);
                r = vuzp2q_s8(x, y);
            } else {
                l = vld1q_s8((const i8 *)a + j);
                r = vld1q_s8((const i8 *)a + j + h);
            }
            auto x = vreinterpretq_s8_u8(
                     vqtbl1q_u8(tab, veorq_u8(vld1q_u8(sym + (j & 63)), vdupq_n_u8(t.hi[j / 64])))),
                 y = vsubq_s8(mag, x);
            auto p = vqsubq_s8(l, x), q = vqsubq_s8(r, y), d = vqsubq_s8(l, y), e = vqsubq_s8(r, x);
            auto u = vminq_s8(p, q), v = vminq_s8(d, e);
            if constexpr (!back) {
                vst1q_s8((i8 *)z + 2 * j, vzip1q_s8(u, v));
                vst1q_s8((i8 *)z + 2 * j + 16, vzip2q_s8(u, v));
            } else {
                vst1q_s8((i8 *)z + j, u);
                vst1q_s8((i8 *)z + j + h, v);
                if constexpr (emit) {
                    auto m = vcltq_s8(q, p), n = vcltq_s8(e, d);
                    auto record = [&](int k, uint8x16_t mask, int8x16_t worst) {
                        auto w = vld1q_u8(plane + k);
                        vst1q_u8(plane + k, vsubq_u8(vaddq_u8(w, w), mask));
                        auto bias = vdupq_n_u8(128);
                        auto cost = vqaddq_u8(veorq_u8(vld1q_u8(f + k), bias),
                                              veorq_u8(vreinterpretq_u8_s8(worst), bias));
                        vst1q_u8(alt + k, cost);
                    };
                    record(j, m, vmaxq_s8(p, q));
                    record(j + h, n, vmaxq_s8(d, e));
                }
            }
        }
    }
#else

#if defined(__wasm_simd128__)
    auto tab = wasm_v128_load(o.tab), mag = wasm_i8x16_splat(-o.mag);
    // Work on a pair of aligned contiguous rows at a time. Constant byte
    // shuffles give V8 the even/odd deinterleave and zip idioms.
    for (int start = 0; start < h; start += 64)
        for (int j = start; j < start + 64; j += 16) {
            v128_t l, r;
            if constexpr (back) {
                auto x = wasm_v128_load(a + 2 * j), y = wasm_v128_load(a + 2 * j + 16);
                l = wasm_u8x16_narrow_i16x8(wasm_v128_and(x, wasm_i16x8_splat(255)),
                                            wasm_v128_and(y, wasm_i16x8_splat(255)));
                r = wasm_u8x16_narrow_i16x8(wasm_u16x8_shr(x, 8), wasm_u16x8_shr(y, 8));
            } else {
                l = wasm_v128_load(a + j);
                r = wasm_v128_load(a + h + j);
            }
            auto x = nibble_lookup(tab, t.labels[j / 16]), y = wasm_i8x16_sub(mag, x);
            auto p = wasm_i8x16_sub_sat(l, x), q = wasm_i8x16_sub_sat(r, y);
            auto d = wasm_i8x16_sub_sat(l, y), e = wasm_i8x16_sub_sat(r, x);
            auto u = wasm_i8x16_min(p, q), v = wasm_i8x16_min(d, e);
            if constexpr (!back) {
                wasm_v128_store(z + 2 * j, wasm_i8x16_shuffle(u, v, 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21,
                                                              6, 22, 7, 23));
                wasm_v128_store(z + 2 * j + 16, wasm_i8x16_shuffle(u, v, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28,
                                                                   13, 29, 14, 30, 15, 31));
            } else {
                wasm_v128_store(z + j, u);
                wasm_v128_store(z + h + j, v);
                if constexpr (emit) {
                    auto m = wasm_i8x16_lt(q, p), n = wasm_i8x16_lt(e, d);
                    auto record = [&](int k, v128_t mask, v128_t worst) {
                        ((u16 *)plane)[k / 16] = wasm_i8x16_bitmask(mask);
                        auto bias = wasm_i8x16_splat(-128);
                        auto costs = wasm_u8x16_add_sat(wasm_v128_xor(wasm_v128_load(f + k), bias),
                                                        wasm_v128_xor(worst, bias));
                        wasm_v128_store(alt + k, costs);
                        ((u16 *)bitmap)[k / 16] =
                            wasm_i8x16_bitmask(wasm_u8x16_le(costs, wasm_i8x16_splat(bound)));
                    };
                    record(j, m, wasm_i8x16_max(p, q));
                    record(j + h, n, wasm_i8x16_max(d, e));
                }
            }
        }
#elif defined(__SSSE3__)
    // AVX2 uses lane-local byte shuffles and one qword permutation.
#ifdef __AVX2__
    using V = __m256i;
    constexpr int L = 32;
    auto load = load32;
    auto store = store32;
    auto tab = _mm256_broadcastsi128_si256(_mm_load_si128((__m128i *)o.tab));
    auto mag = _mm256_set1_epi8(o.mag);
    auto sh =
        _mm256_broadcastsi128_si256(_mm_setr_epi8(0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15));
    auto minus = [](V a, V b) { return _mm256_sub_epi8(a, b); };
    auto plus = [](V a, V b) { return _mm256_adds_epu8(a, b); };
    auto lo = [](V a, V b) { return _mm256_min_epu8(a, b); };
    auto hi = [](V a, V b) { return _mm256_max_epu8(a, b); };
    auto neq = [](V a, V b) { return _mm256_xor_si256(_mm256_cmpeq_epi8(a, b), _mm256_set1_epi8(-1)); };
    auto perm = [](V a, V b) { return _mm256_shuffle_epi8(a, b); };
    auto bits = [](V a) { return _mm256_movemask_epi8(a); };
#else
    using V = __m128i;
    constexpr int L = 16;
    auto load = [](const void *p) { return _mm_load_si128((__m128i *)p); };
    auto store = [](void *p, V a) { _mm_store_si128((__m128i *)p, a); };
    auto tab = load(o.tab), mag = _mm_set1_epi8(o.mag);
    auto sh = _mm_setr_epi8(0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15);
    auto minus = [](V a, V b) { return _mm_sub_epi8(a, b); };
    auto plus = [](V a, V b) { return _mm_adds_epu8(a, b); };
    auto lo = [](V a, V b) { return _mm_min_epu8(a, b); };
    auto hi = [](V a, V b) { return _mm_max_epu8(a, b); };
    auto neq = [](V a, V b) { return _mm_xor_si128(_mm_cmpeq_epi8(a, b), _mm_set1_epi8(-1)); };
    auto perm = [](V a, V b) { return _mm_shuffle_epi8(a, b); };
    auto bits = [](V a) { return _mm_movemask_epi8(a); };
#endif
    for (int j = 0; j < h; j += L) {
        V l, r;
        if constexpr (back) {
            auto a0 = perm(load(a + 2 * j), sh), a1 = perm(load(a + 2 * j + L), sh);
#ifdef __AVX2__
            l = _mm256_permute4x64_epi64(_mm256_unpacklo_epi64(a0, a1), 0xd8);
            r = _mm256_permute4x64_epi64(_mm256_unpackhi_epi64(a0, a1), 0xd8);
#else
            l = _mm_unpacklo_epi64(a0, a1);
            r = _mm_unpackhi_epi64(a0, a1);
#endif
        } else {
            l = load(a + j);
            r = load(a + j + h);
        }
        V xs = load(t.sym + (j & 63));
#ifdef __AVX2__
        xs = _mm256_xor_si256(xs, _mm256_set1_epi8(t.hi[j / 64]));
#else
        xs = _mm_xor_si128(xs, _mm_set1_epi8(t.hi[j / 64]));
#endif
        V x = perm(tab, xs), y = minus(mag, x);
        V p = plus(l, x), q = plus(r, y), d = plus(l, y), e = plus(r, x);
        V u = lo(p, q), v = lo(d, e);
        if constexpr (!back) {
#ifdef __AVX2__
            auto e0 = _mm256_unpacklo_epi8(u, v), e1 = _mm256_unpackhi_epi8(u, v);
            store(z + 2 * j, _mm256_permute2x128_si256(e0, e1, 0x20));
            store(z + 2 * j + L, _mm256_permute2x128_si256(e0, e1, 0x31));
#else
            store(z + 2 * j, _mm_unpacklo_epi8(u, v));
            store(z + 2 * j + L, _mm_unpackhi_epi8(u, v));
#endif
        } else {
            store(z + j, u);
            store(z + h + j, v);
            if constexpr (emit) {
                V m = neq(p, u), n = neq(d, v);
                store(t.alt + j, plus(load(t.f + j), hi(p, q)));
                store(t.alt + h + j, plus(load(t.f + h + j), hi(d, e)));
                int b0 = bits(m), b1 = bits(n);
                __builtin_memcpy(t.plane + j / 8, &b0, L / 8);
                __builtin_memcpy(t.plane + (j + h) / 8, &b1, L / 8);
            }
        }
    }
#else
    if constexpr (emit)
        __builtin_memset(t.plane, 0, h / 4);
    for (int j = 0; j < h; j++) {
        int l = a[back ? 2 * j : j], r = a[back ? 2 * j + 1 : j + h];
        int c = o.tab[t.sym[j & 63] ^ t.hi[j / 64]];
        for (int k = 0; k < 2; k++) {
            int p = smaller(255, l + c), q = smaller(255, r + o.mag - c);
            int i = back ? j + k * h : 2 * j + k;
            z[i] = smaller(p, q);
            if constexpr (emit) {
                if (q < p)
                    flip(t.plane, i);
                t.alt[i] = smaller(255, t.f[i] + bounded_max(p, q));
            }
            c = o.mag - c;
        }
    }
#endif

#endif
}

// Bidirectional midpoint splitting. Each cut stores both directed prices
// so the two adjacent intervals can start from the same frontier.
struct Solver {
    const Compact &w;
    Check &ck;
    const i8 *q;
    u8 *mem;
    static constexpr int MaxL = 82, Width = 256, Top = 96, Bytes = 28672, Inf = 1000000;
    struct Layer {
        u16 first, n, base, end;
    };
    struct Mark {
        u16 x, head;
        int f() const { return head & 255; }
        int b() const { return head >> 8; }
    };
    struct Node {
        u16 x;
    };
    int packed = 0; // leaf records grow down from the far end of scratch
    Node *end() const { return (Node *)row; }
    static int bin(int d) { return smaller(15, (d + 3) / 6); }

    Layer *row;
    Mark *mark;
    int layers, cut = 0, step = 8, limit, used = 0, high, list, budget, beam;
    Row kernel{};
    Branch *cache = nullptr;
    int index(int i) const {
        int a = i + cut;
        return a >= w.t ? a - w.t : a;
    }
    int tick(int g) const { return g * w.t / layers; }
    template <bool back> __attribute__((noinline)) CONTROL void sweep(u8 *&x, u8 *&tmp, int a, int z) {
        // The 4096-state solver shares its eight-tick frontier between
        // the first and last passes, including deferred compact lists.
        const int norm_mask = w.v == 12 && !w.scale_repeats() ? 7 : norm_period(w) - 1;
        for (int i = a; i < z; i++) {
            int t = index(back ? z - 1 - (i - a) : i);
            if (cache)
                compact::sweep<back>(kernel, cache[t], x, tmp);
            else {
                Branch o;
                const auto obs = w.at(t, q);
                if (w.m == 2 && obs.mag <= 127) {
                    // Without rescaling, the four two-leg costs are exact.
                    const int l = obs.ll[0], r = obs.ll[1], zero = (obs.mag - l - r) / 2;
                    constexpr int sign = signbit8 ? -1 : 1;
                    const u8 table[] = {u8(sign * zero), u8(sign * (zero + l)), u8(sign * (zero + r)),
                                        u8(sign * (obs.mag - zero))};
                    o.mag = obs.mag;
                    for (int j = 0; j < 16; j += 4)
                        __builtin_memcpy(o.tab + j, table, 4);
                } else
                    o.set(obs);
                compact::sweep<back>(kernel, o, x, tmp);
            }
            swap_values(x, tmp);
            if (((i - a) & norm_mask) == norm_mask)
                normalize(x, w.s);
        }
        // A split can carry this same frontier into the next sweep.
        if (w.scale_repeats() && ((z - a) & norm_mask))
            normalize(x, w.s);
    }
    // Only the small-difference tail is retained. Ties use increasing register ID.
    static __attribute__((noinline)) int minimum(const u8 *a, const u8 *b, int n) {
#ifdef __AVX512BW__
        Z z = bcast(-1);
        for (int i = 0; i < n; i += 64)
            z = _mm512_min_epu8(z, _mm512_adds_epu8(_mm512_load_si512(a + i), _mm512_load_si512(b + i)));
        auto y = _mm256_min_epu8(_mm512_castsi512_si256(z), _mm512_extracti64x4_epi64(z, 1));
        auto x = _mm_min_epu8(_mm256_castsi256_si128(y), _mm256_extracti128_si256(y, 1));
        x = _mm_min_epu8(x, _mm_srli_epi16(x, 8));
        return _mm_extract_epi16(_mm_minpos_epu16(_mm_and_si128(x, _mm_set1_epi16(255))), 0);
#elif defined(__ARM_NEON)
        auto m = vdupq_n_u8(255);
        auto bias = vdupq_n_u8(128);
        for (int i = 0; i < n; i += 16)
            m = vminq_u8(m, vqaddq_u8(veorq_u8(vld1q_u8(a + i), bias), veorq_u8(vld1q_u8(b + i), bias)));
        return vminvq_u8(m);
#elif defined(__wasm_simd128__)
        auto m = wasm_i8x16_splat(-1), bias = wasm_i8x16_splat(-128);
        for (int i = 0; i < n; i += 16)
            m = wasm_u8x16_min(m, wasm_u8x16_add_sat(wasm_v128_xor(wasm_v128_load(a + i), bias),
                                                     wasm_v128_xor(wasm_v128_load(b + i), bias)));
        m = wasm_u8x16_min(m, wasm_i64x2_shuffle(m, m, 1, 0));
        m = wasm_u8x16_min(m, wasm_i32x4_shuffle(m, m, 1, 0, 3, 2));
        m = wasm_u8x16_min(m, wasm_i16x8_shuffle(m, m, 1, 0, 3, 2, 5, 4, 7, 6));
        return smaller<int>(wasm_u8x16_extract_lane(m, 0), wasm_u8x16_extract_lane(m, 1));
#else
        int lo = 255;
        for (int i = 0; i < n; i++)
            lo = smaller(lo, metric(a[i]) + metric(b[i]));
        return lo;
#endif
    }
    __attribute__((noinline)) static int extract(const u8 *a, const u8 *b, int n, int bound, Mark *dst,
#ifdef __wasm_simd128__
                                                 int cap, bool keep_prefix = true) {
#else
                                                 int cap) {
#endif
        int cnt = 0;
#ifdef __AVX512BW__
        if (bound < 255) {
            auto threshold = _mm512_set1_epi8(bound);
            for (int i = 0; i < n; i += 64) {
                u64 mask = _mm512_cmple_epu8_mask(
                    _mm512_adds_epu8(_mm512_load_si512(a + i), _mm512_load_si512(b + i)), threshold);
                while (mask) {
                    int j = i + first_set64(mask);
                    mask &= mask - 1;
                    if (cnt == cap)
                        return cap + 1;
                    dst[cnt++] = {u16(j), u16(metric(a[j]) + 256 * metric(b[j]))};
                }
            }
            return cnt;
        }
#elif defined(__wasm_simd128__) || defined(__ARM_NEON)
        if (bound < 255) {
#ifdef __wasm_simd128__
            // A dense cut can require several narrower retries. Count the
            // selected states before gathering their prices. The final cut
            // still needs the first cap entries even when more states tie.
            u64 masks[4096 / 64];
            int blocks = 0;
            for (int i = 0; i < n; i += 64) {
                u64 mask = 0;
                auto bias = wasm_i8x16_splat(-128);
                for (int k = 0; k < 64; k += 16) {
                    auto s = wasm_u8x16_add_sat(wasm_v128_xor(wasm_v128_load(a + i + k), bias),
                                                wasm_v128_xor(wasm_v128_load(b + i + k), bias));
                    mask |= u64(wasm_i8x16_bitmask(wasm_u8x16_le(s, wasm_i8x16_splat(bound)))) << k;
                }
                masks[blocks++] = mask;
                cnt += __builtin_popcountll(mask);
                if (cnt > cap) {
                    if (!keep_prefix)
                        return cap + 1;
                    break;
                }
            }
            cnt = 0;
            for (int i = 0; i < blocks * 64; i += 64) {
                u64 mask = masks[i / 64];
#else
            for (int i = 0; i < n; i += 64) {
                const uint8x16_t wt = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
                auto get = [&](int k) {
                    auto bias = vdupq_n_u8(128);
                    auto s =
                        vqaddq_u8(veorq_u8(vld1q_u8(a + i + k), bias), veorq_u8(vld1q_u8(b + i + k), bias));
                    return vandq_u8(wt, vcleq_u8(s, vdupq_n_u8(bound)));
                };
                auto z = vpaddq_u8(vpaddq_u8(get(0), get(16)), vpaddq_u8(get(32), get(48)));
                u64 mask = vgetq_lane_u64(vreinterpretq_u64_u8(vpaddq_u8(z, z)), 0);
#endif
                while (mask) {
                    if (cnt == cap)
                        return cap + 1;
                    int j = i + first_set64(mask);
                    mask &= mask - 1;
                    dst[cnt++] = {u16(j), u16(metric(a[j]) + 256 * metric(b[j]))};
                }
            }
            return cnt;
        }
#endif
        for (int j = 0; j < n; j++)
            if (metric(a[j]) + metric(b[j]) <= bound) {
                if (cnt == cap)
                    return cap + 1;
                dst[cnt++] = {u16(j), u16(metric(a[j]) + 256 * metric(b[j]))};
            }
        return cnt;
    }
    void shrink() {
        // The split order is recorded separately, so compaction is in-place.
        int tail = 0, shorts = 0;
        for (int l = 0; l < made; l++) {
            Layer &r = row[order[l]];
            if (r.end) {
                int start = shorts;
                for (int j = 0; j < r.n; j++) {
                    auto v = end()[-1 - r.first - j];
                    if ((v.x >> 12) <= bin(high))
                        end()[-1 - shorts++] = v;
                }
                r.first = start;
                r.n = shorts - start;
                continue;
            }
            int start = tail;
            for (int i = 0; i < r.n; i++) {
                auto m = mark[r.first + i];
                if (!l || m.f() + m.b() <= r.base + high)
                    mark[tail++] = m;
            }
            r.first = start;
            r.n = tail - start;
        }
        used = tail;
        packed = shorts;
    }
    int made = 0;
    u8 order[MaxL];
    void record(int g, u8 *a, u8 *b, int cap, bool leaf) {
        int base = minimum(a, b, w.s);
        if (base == 255) {
            base = 511;
            for (int j = 0; j < w.s; j++)
                base = smaller(base, metric(a[j]) + metric(b[j]));
        }
        // If a local cap binds, retain the nearest states, including a minimizer.
        int gap = high;
        for (;;) {
            int slots = ((u8 *)row - (u8 *)mark - 2 * packed) / 4;
            int available = smaller(limit - used - packed, slots - used) - (layers - made - 1);
            assert(available > 0);
            int room = smaller(available, cap);
#ifdef __wasm_simd128__
            int count = extract(a, b, w.s, base + gap, mark + used, room, gap == 0);
#else
            int count = extract(a, b, w.s, base + gap, mark + used, room);
#endif
            if (count <= room || !gap) {
                count = smaller(count, room);
                assert(count);

                if (leaf) {
                    row[g] = {u16(packed), u16(count), u16(base), 1};
                    // Input and output can overlap. Shrink from the high end.
                    for (int j = count - 1; j >= 0; j--) {
                        auto v = mark[used + j];
                        end()[-packed - count + j].x = v.x | (bin(v.f() + v.b() - base) << 12);
                    }
                    packed += count;
                } else {
                    row[g] = {u16(used), u16(count), u16(base), 0};
                    used += count;
                }
                order[made++] = g;
                return;
            }
            if (available < cap && high) {
                high = bounded_max(0, high - 4);
                shrink();
                gap = smaller(gap, high);
                if (!high && used + packed + layers - made > limit)
                    __builtin_trap();
            } else
                gap = bounded_max(0, gap - 5);
        }
    }
    void seed(u8 *x, int g, bool rev) {
        auto r = row[g == layers ? 0 : g];
        int ma = -255;
        auto p = mark + r.first;
        __builtin_memset(x, metric(255), w.s);
        if (!g || g == layers) {
            for (int j = 0; j < r.n; j++) {
                int bias = (int(p[j].f()) - p[j].b()) / 2;
                ma = bounded_max(ma, rev ? bias : -bias);
            }
            for (int j = 0; j < r.n; j++) {
                int bias = (int(p[j].f()) - p[j].b()) / 2;
                x[p[j].x] = metric(ma + (rev ? -bias : bias));
            }
        } else {
            int mn = 255;
            for (int j = 0; j < r.n; j++)
                mn = smaller(mn, rev ? p[j].b() : p[j].f());
            for (int j = 0; j < r.n; j++)
                x[p[j].x] = metric((rev ? p[j].b() : p[j].f()) - mn);
        }
    }
    int anchor() const {
        int width = smaller(44, w.t), sum = 0, best = -1, start = 0;
        for (int i = 0; i < w.t + width - 1; i++) {
            sum += w.at(i % w.t, q).mag;
            if (i >= width)
                sum -= w.at(i - width, q).mag;
            if (i >= width - 1 && sum > best) {
                best = sum;
                start = (i + 1 - width / 2) % w.t;
            }
        }
        return start;
    }
    static __attribute__((noinline)) int mass(const u8 *a, const u8 *b, int n) {
        [[maybe_unused]] int low = 511;
        int total = 0;
#ifdef __AVX512BW__
        auto m = bcast(511);
        for (int j = 0; j < n; j += 32)
            m = _mm512_min_epu16(m, add(_mm512_cvtepu8_epi16(_mm256_load_si256((__m256i *)(a + j))),
                                        _mm512_cvtepu8_epi16(_mm256_load_si256((__m256i *)(b + j)))));
        auto r = _mm256_min_epu16(_mm512_castsi512_si256(m), _mm512_extracti64x4_epi64(m, 1));
        low = _mm_extract_epi16(
            _mm_minpos_epu16(_mm_min_epu16(_mm256_castsi256_si128(r), _mm256_extracti128_si256(r, 1))), 0);
        Z acc = bcast(0);
        for (int j = 0; j < n; j += 32) {
            auto s = add(_mm512_cvtepu8_epi16(_mm256_load_si256((__m256i *)(a + j))),
                         _mm512_cvtepu8_epi16(_mm256_load_si256((__m256i *)(b + j))));
            acc = add(acc, _mm512_subs_epu16(bcast(low + 68), s));
        }
        total = _mm512_reduce_add_epi32(_mm512_madd_epi16(acc, bcast(1)));
#elif defined(__ARM_NEON)
        auto m = vdupq_n_s16(511);
        for (int j = 0; j < n; j += 8)
            m = vminq_s16(m, vaddl_s8(vld1_s8((i8 *)a + j), vld1_s8((i8 *)b + j)));
        auto target = vdupq_n_s16(vminvq_s16(m) + 68);
        auto acc = vdupq_n_s32(0);
        for (int j = 0; j < n; j += 8)
            acc = vpadalq_s16(
                acc, vmaxq_s16(vdupq_n_s16(0),
                               vsubq_s16(target, vaddl_s8(vld1_s8((i8 *)a + j), vld1_s8((i8 *)b + j)))));
        total = vaddvq_s32(acc);
#elif defined(__wasm_simd128__)
    auto m = wasm_i16x8_splat(511);
    auto sum = [&](int j) { return wasm_i16x8_add(wasm_i16x8_load8x8(a + j), wasm_i16x8_load8x8(b + j)); };
    for (int j = 0; j < n; j += 8)
        m = wasm_i16x8_min(m, sum(j));
    auto fold = [](v128_t x) { return wasm_i16x8_min(x, wasm_i16x8_shuffle(x, x, 4, 5, 6, 7, 0, 1, 2, 3)); };
    m = fold(m);
    m = wasm_i16x8_min(m, wasm_i16x8_shuffle(m, m, 2, 3, 0, 1, 6, 7, 4, 5));
    low = smaller<int>(wasm_i16x8_extract_lane(m, 0), wasm_i16x8_extract_lane(m, 1));
    auto acc = wasm_i16x8_splat(0);
    for (int j = 0; j < n; j += 8)
        acc = wasm_i16x8_add(
            acc, wasm_i16x8_max(wasm_i16x8_splat(0), wasm_i16x8_sub(wasm_i16x8_splat(low + 68), sum(j))));
    auto t = wasm_u32x4_extadd_pairwise_u16x8(acc);
    total = wasm_i32x4_extract_lane(t, 0) + wasm_i32x4_extract_lane(t, 1) + wasm_i32x4_extract_lane(t, 2) +
            wasm_i32x4_extract_lane(t, 3);
#else
    for (int j = 0; j < n; j++)
        low = smaller(low, metric(a[j]) + metric(b[j]));
    for (int j = 0; j < n; j++)
        total += bounded_max(0, low + 68 - metric(a[j]) - metric(b[j]));
#endif
    return total;
    }
    __attribute__((noinline)) void split(int wrap, int tries, int starts, int offset) {
        auto x = mem, y = x + w.s, tmp = y;
        int best = Inf;
        int span = smaller(w.t - 1, 2 * wrap);
        int start = (anchor() + offset + w.t - span / 2) % w.t;
        cut = start;
        int chosen = 0, nr = 0, base = 0;

        auto saved = mem + 2 * w.s;
        auto roots = (Mark *)((u8 *)row - Top * sizeof(Mark));
        assert(saved + tries * w.s <= (u8 *)roots);

        __builtin_memset(x, signbit8, w.s);
        sweep<false>(x, tmp, w.t - wrap, w.t);
        for (int j = 0; j < tries; j++) {
            if (j)
                sweep<false>(x, tmp, (j - 1) * span / (tries - 1), j * span / (tries - 1));
            __builtin_memcpy(saved + j * w.s, x, w.s);
        }
        y = x;
        __builtin_memset(y, signbit8, w.s);
        sweep<true>(y, tmp, 0, bounded_max(0, span + wrap - w.t));
        sweep<true>(y, tmp, span, smaller(w.t, span + wrap));
        for (int j = tries - 1; j >= 0; j--) {
            int pos = j * span / (tries - 1);
            if (j + 1 < tries)
                sweep<true>(y, tmp, pos, (j + 1) * span / (tries - 1));
            auto f = saved + j * w.s;
            int score = mass(f, y, w.s);
            if (score <= best) {
                best = score;
                chosen = index(pos);
                int d = minimum(f, y, w.s);
                if (d == 255) {
                    d = 511;
                    for (int l = 0; l < w.s; l++)
                        d = smaller(d, metric(f[l]) + metric(y[l]));
                }
                int lo = 0, hi = 90;
                while (lo < hi) {
                    int m = (lo + hi + 1) / 2;
                    if (extract(f, y, w.s, d + m, roots, starts) <= starts)
                        lo = m;
                    else
                        hi = m - 1;
                }
                nr = smaller(starts, extract(f, y, w.s, d + lo, roots, starts));
                base = d;
            }
        }
        x = mem;
        y = x + w.s;
        tmp = y + w.s;
        cut = chosen;
        __builtin_memcpy(mark, roots, nr * sizeof(Mark));
        row[0] = {0, u16(nr), u16(base), 0};
        used = nr;
        order[made++] = 0;
        // This iterative walk visits the same balanced binary splits as recursion.
        // The pending stack holds at most ceil(log2(layers)) right intervals.
        u8 pending[10];
        int depth = 0;
        for (int l = 0, r = layers;;) {
            if (r == l + 1) {
                if (!depth)
                    break;
                l = r;
                r = pending[--depth];
                continue;
            }
            int m = (l + r) / 2;
            seed(x, l, false);
            seed(y, r, true);
            sweep<false>(x, tmp, tick(l), tick(m));
            sweep<true>(y, tmp, tick(m), tick(r));
            record(m, x, y, beam, r - l == 2);
            assert(depth < 10);
            pending[depth++] = r;
            r = m;
        }
        assert(made == layers);
    }
    // Build a serial-list trellis of unique short bridges. Each target register
    // encodes every new input. The shared high bits constrain possible sources.
    struct Event {
        u16 best, alt, choice;
    };
    Node *nodes;
    Event *arc;
    int narcs, capacity, K;
    int *cost;
    struct Temp {
        int cost[Top];
        u16 roots[Top];
        u32 labels[Width];
        u16 a[Width], b[Width];
        u16 prices[Width], jumps[2][Width], winner[2][Width], first[257], table[6][64];
    };
    static_assert(sizeof(Temp) <= 6752);
    // The two length-eight transforms are linear. Store the image of
    // each nibble once. A short last block uses a prefix of the same transform.
    struct Projection {
        u32 left[3][16], right[2][16];
        template <int n> void init(const Compact &w, u32 (&tab)[n][16], bool input) {
            for (int chunk = 0; chunk < n; chunk++) {
                auto a = tab[chunk];
                a[0] = 0;
                for (int i = 0; i < 4; i++) {
                    int v = 1 << (4 * chunk + i);
                    u32 x = 0;
                    for (int j = 0; j < 8; j++)
                        x |= u32(w.symbol(input ? v >> (7 - j) : v << (j + 1))) << (w.m * j);
                    for (int k = 0; k < (1 << i); k++)
                        a[k + (1 << i)] = a[k] ^ x;
                }
            }
        }
    };
    __attribute__((noinline)) bool graph(Temp &t) {
        Projection table;
        table.init(w, table.left, false);
        table.init(w, table.right, true);
        cost = t.cost;
        K = row[0].n;
        auto a = t.a, b = t.b;
        for (int j = 0; j < K; j++) {
            b[j] = 255 - cost[j];
        }
        for (int g = layers - 1; g >= 0; --g) {
            int h = (g + 1) % layers, from = tick(g), to = tick(g + 1), d = to - from;
            auto src = nodes + row[g].first, dst = nodes + row[h].first;
            int ns = row[g].n, nt = row[h].n, keys = w.s >> d;
            assert(keys <= 256 && d <= 8);
            int nb = bounded_max(2, (w.m * d + 5) / 6);
            t.table[2][0] = 0;
            // Six-bit tables evaluate the XOR of incoming and outgoing labels.
            for (int p = 0; p < nb; p++)
                t.table[p][0] = 0;
            for (int i = 0; i < d; i++) {
                auto o = w.at(index(from + i), q);
                for (int j = 0; j < w.m; j++) {
                    int bit = i * w.m + j;
                    auto v = t.table[bit / 6];
                    int ll = o.ll[j];
                    int inc = 1 << (bit % 6);
                    for (int x = 0; x < inc; x++) {
                        v[x + inc] = v[x] + bounded_max(0, ll);
                        v[x] += bounded_max(0, -ll);
                    }
                }
            }
            u8 col[2][16];
            for (int c = 0; c < 2; c++) {
                col[c][0] = 0;
                for (int i = 0; i < 4; i++) {
                    int u = 4 * c + i;
                    int coef = u < d ? w.col[index(to - 1 - u)] : 0;
                    for (int j = 0; j < (1 << i); j++)
                        col[c][j + (1 << i)] = col[c][j] ^ coef;
                }
            }
            u32 mask = ~u32(0) >> (32 - w.m * d);
            int p = 0;
            for (int j = 0; j < nt; j++) {
                int state = dst[j].x & w.mask;
                while (p <= state >> d)
                    t.first[p++] = j;
                int bits = state & ((1 << d) - 1), r = bits << (8 - d);
                int syn = col[0][bits & 15] ^ col[1][bits >> 4];
                if (h) {
                    dst[j].x = (state & 255) | (t.winner[h & 1][j] << 8);
                    t.jumps[h & 1][j] ^= syn << 12;
                } else
                    dst[j].x = state | (syn << 12);
                t.labels[j] = (table.right[0][r & 15] ^ table.right[1][r >> 4]) & mask;
            }
            while (p <= keys)
                t.first[p++] = nt;
            int layerMin = Inf;
            auto jump = [&](int j) { return h ? int(t.jumps[h & 1][j]) : j + (dst[j].x & 0xf000); };
            // Once labels are projected, only the low byte of each state

            auto target = t.winner[g & 1];

            for (int i = 0; i < ns; i++) {
                int id = src[i].x & w.mask;
                int through = g ? 6 * (src[i].x >> 12) : 0;
                u32 left =
                    (table.left[0][id & 15] ^ table.left[1][id >> 4 & 15] ^ table.left[2][id >> 8]) & mask;
                int key = id & (keys - 1), begin = t.first[key], end = t.first[key + 1];
                int min = Inf, best = -1;
                auto price = [&](int j) {
                    u32 v = left ^ t.labels[j];
                    int c = t.table[0][v & 63];
                    if (w.m * d > 6)
                        c += t.table[1][v >> 6 & 63];
                    if (nb > 2)
                        c += t.table[2][v >> 12 & 63];
                    if (nb > 3)
                        c += t.table[3][v >> 18 & 63];
                    if (nb > 4)
                        c += t.table[4][v >> 24 & 63];
                    if (nb > 5)
                        c += t.table[5][v >> 30];
                    return b[j] == 65535 ? Inf : c + b[j];
                };
                if (w.m == 2) {
                    for (int j = begin; j < end; j++) {
                        u32 v = left ^ t.labels[j];
                        int c = t.table[0][v & 63] + t.table[1][v >> 6 & 63] + t.table[2][v >> 12] + b[j];
                        t.prices[j] = smaller(c, 65535);
                        if (c < min) {
                            best = j;
                            min = c;
                        }
                    }
                } else
                    for (int j = begin; j < end; j++) {
                        int c = price(j);
                        t.prices[j] = smaller(c, 65535);
                        if (c < min) {
                            best = j;
                            min = c;
                        }
                    }
                if (min >= 65535) {
                    t.jumps[g & 1][i] = 0;
                    target[i] = 0;
                    a[i] = 65535;
                    continue;
                }
                a[i] = min;
                layerMin = smaller(layerMin, min);
                target[i] = best;
                id = jump(best);
                int last = min + bounded_max(0, high - through);
                for (int j = begin; j < end; j++) {
                    int c = t.prices[j];
                    if (c <= last && j != best && narcs < capacity) {
                        arc[narcs] = {u16(id), u16(jump(j)), u16(j + ((c - min) << 9))};
                        id = K + narcs++;
                    }
                }
                t.jumps[g & 1][i] = id;
            }

            if (g == 0)
                for (int i = 0; i < K; i++) {
                    t.roots[i] = t.jumps[0][i];
                    src[i].x = (src[i].x & 255) | (target[i] << 8);
                }
            row[g].end = narcs;
            if (layerMin == Inf)
                return false;
            swap_values(a, b);
        }
        for (int j = 0; j < K; j++)
            cost[j] += b[j] == 65535 ? Inf : b[j];
        return true;
    }

    struct Walk {
        u16 id;
        u8 d, need;
    };
    struct Lists {
        int cost[Top];
        u16 roots[Top];
        Walk path[MaxL];
        u8 order[64], dist[64];
    };
    void pack(u8 *out, Walk *path, int count, int root) {
        __builtin_memset(out, 0, (w.k + 7) / 8);
        // A destination spells the intervening inputs in reverse order.
        int j = cut, from = 0, next = 0, y = root;
        for (int g = 0; g < layers; g++) {
            int choice = nodes[row[g].first + y].x >> 8;
            if (next < count && (!(g + 1 < layers) || path[next].id >= row[g + 1].end)) {
                choice = arc[path[next++].id].choice & 511;
            }
            y = choice;
            int x = nodes[row[(g + 1) % layers].first + y].x & 255;
            x = (x >> 4) | ((x & 15) << 4);
            x = ((x & 204) >> 2) | ((x & 51) << 2);
            x = ((x & 170) >> 1) | ((x & 85) << 1);
            int end = tick(g + 1), d = end - from;
            from = end;
            x >>= 8 - d;
            int n = smaller(d, w.k - j);
            if (n > 0) {
                int v = (x & ((1 << n) - 1)) << (j & 7);
                out[j >> 3] |= v;
                if (v > 255)
                    out[(j >> 3) + 1] |= v >> 8;
            }
            j += d;
            if (j >= w.t) {
                j -= w.t;
                if (j)
                    out[0] |= (x >> (d - j)) & ((1 << smaller(j, w.k)) - 1);
            }
        }
        assert(y == root && next == count);
    }
    // Retain the longer list in the unused tail of the compact workspace.
    // Replay it through the shared verifier only after both alternate cuts.
    struct Deferred {
        u8 *data;
        int count = 0;
    };
    __attribute__((noinline)) bool enumerate(Lists &l, Deferred *save = nullptr) {
        auto path = l.path;
        int base = minimum_cost(cost, K);
        if (base >= Inf - 255)
            return false;
        for (int low = 0; low <= high; low += 32) {
            int top = smaller(high, low + 31), stop = top, n = 0;
            int cap = list - (save ? save->count : ck.calls);
            if (cap <= 0)
                return false;
            for (int r = 0; r < K && budget > 0; r++) {
                int first = cost[r] - base;
                if (first > stop)
                    continue;
                int ref = l.roots[r], d = first, need = 0, depth = 0;
                for (;;) {
                    if (--budget < 0)
                        break;
                    int id = (ref & 4095) - K;
                    need ^= ref >> 12;
                    if (d <= stop && id >= 0) {
                        auto e = arc[id];
                        int alt = d + (e.choice >> 9);
                        if (alt <= stop) {
                            assert(depth < layers);
                            path[depth++] = {u16(id), u8(d), u8(need)};
                            ref = e.alt;
                            d = alt;
                            continue;
                        }
                        ref = e.best;
                        continue;
                    }
                    if (id + K == r && !need && d >= low && d <= stop) {
                        int slot = n == cap ? l.order[n - 1] : n++;
                        pack(((u8 *)(&l + 1) + slot * ((w.k + 7) / 8)), path, depth, r);
                        l.dist[slot] = d;
                        int p = n - 1;
                        while (p && l.dist[l.order[p - 1]] > d) {
                            l.order[p] = l.order[p - 1];
                            p--;
                        }
                        l.order[p] = slot;
                        if (n == cap)
                            stop = l.dist[l.order[n - 1]] - 1;
                    }
                    if (!depth)
                        break;
                    auto p = path[--depth];
                    ref = arc[p.id].best;
                    need = p.need;
                    d = p.d;
                }
            }
            for (int i = 0; i < n; i++) {
                int p = l.order[i];
                int bytes = (w.k + 7) / 8;
                auto msg = reinterpret_cast<u8 *>(&l + 1) + p * bytes;
                if (save) {
                    assert(bytes <= 64 && save->count < 64);
                    __builtin_memcpy(save->data + save->count++ * bytes, msg, bytes);
                } else if (ck.verify(msg, l.dist[p]))
                    return true;
            }
            if (n == cap || budget <= 0)
                break;
        }
        return false;
    }
    __attribute__((noinline)) bool run(int e, Deferred *save = nullptr) {
        int starts = 8, wrap = smaller(w.t / 2, 84), tries = smaller(12, 22300 / w.s - 2);
        // Reserve the tail of scratch for deferred messages on long rings.
        if (w.n <= 512 && w.t * sizeof(Branch) <= BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES - Bytes) {
            cache = reinterpret_cast<Branch *>(mem + Bytes);
            for (int j = 0; j < w.t; j++)
                cache[j].set(w.at(j, q));
        }
        kernel.h = w.s / 2;
        kernel.sym = w.sym;
        kernel.hi = w.hi;
#ifdef __wasm_simd128__
        kernel.expand();
#endif
        list = ck.policy == Policy::Best ? 1 : 8 << e;
        budget = 30000;
        high = 80;
        beam = Width;
        // Shorter bridges reduce the number of pair prices in dense rows.
        // The near-full-rate punctured rings require the longer step.
        if (w.n - w.k <= 40) {
            starts = 84;
            high = 106;
        } else if (w.v <= 10) {
            starts = 24;
        } else if (w.v == 11) {
            starts = 84;
            high = 76;
            step = 7;
            if (w.t <= 100) {
                step = 6;
                starts = 96;
                high = 68;
                budget = 100000;
            }
        } else if (w.t <= 160) {
            starts = 84;
            high = 76;
            step = 7;
        } else if (w.t <= 300) {
            starts = 6;
            step = 7;
            high = 84;
            budget = 17500;
        } else {
            starts = 24;
        }
        // With 2048 states, warm both fronts for most of the ring.
        // Eight ticks per bridge leave room for 32 promising seam states.
        if (e == 0 && w.v == 11) {
            wrap = 7 * w.t / 8;
            starts = 32;
            step = 8;
        }
        if (e == 1 || e == 2) {
            wrap = bounded_max(4, e * w.t / 4);
            high = e == 1 ? 70 : 80;
            beam = e == 1 ? 64 : 128;
            starts = smaller(beam, 16);
            budget = e == 1 ? 5000 : 12000;
        }
        int offset = 0;
        if (w.sparse_pair() && ck.policy == Policy::Verify) {
            // Cover more starting states on short lists. Longer lists
            // need the room for alternate paths from each state.
            constexpr int roots[] = {16, 16, 4, 8};
            starts = roots[e];
            offset = e * w.t / 4;
            if (e == ULTRA_FAST || e == DEEP)
                wrap = w.t / 4;
        }
        assert(tries >= 2 && tries <= 32 && wrap >= 0 && step >= 6 && step <= 8 && starts >= 1 && list >= 1 &&
               beam >= 1 && high >= 0);
        if (w.t > 390)
            step = 8;
        step = smaller(w.v, step);
        layers = (w.t + step - 1) / step;
        assert(layers >= 2 && layers < MaxL && starts <= Top && beam <= Width && high <= 127 && list <= 64);
        row = (Layer *)(mem + Bytes - sizeof(Layer) * MaxL);
        mark = (Mark *)(mem + 3 * w.s);
        limit = 3430;
        split(wrap, tries, starts, offset);
        nodes = (Node *)mem;
        K = row[0].n;
        __builtin_memmove(mem, mark, 4 * used);
        mark = (Mark *)mem;
        // Reserve one temporary price per seam state until all leaves move.
        int bias[Top];
        for (int j = 0; j < K; j++)
            bias[j] = (int(mark[j].f()) - mark[j].b()) / 2;
        for (int l = 0; l < made; l++) {
            int g = order[l];
            auto &r = row[g];
            if (r.end)
                continue;
            for (int j = 0; j < r.n; j++) {
                auto v = mark[r.first + j];
                nodes[r.first + j].x = v.x | (g ? (bin(v.f() + v.b() - r.base) << 12) : 0);
            }
        }
        for (int g = 0; g < layers; g++) {
            auto &r = row[g];
            if (!r.end)
                continue;
            __builtin_memcpy(nodes + used, end() - r.first - r.n, 2 * r.n);
            r.first = used;
            used += r.n;
        }

        arc = (Event *)(nodes + used);
        u8 *temp;
        static_assert(sizeof(Lists) <= sizeof(Temp) + 1024);
        temp = (u8 *)row - bounded_max(sizeof(Temp), sizeof(Lists) + 64 * ((w.k + 7) / 8));
        assert(temp > (u8 *)arc);
        capacity = smaller(4095 - K, int((temp - (u8 *)arc) / sizeof(Event)));
        assert(capacity + K < 4096 && row[0].n > 0 && row[0].n <= Top);
        __builtin_memcpy(temp, bias, K * sizeof(int));
        if (!graph(*(Temp *)temp))
            return false;
        int allowance = budget;
        if (enumerate(*(Lists *)temp))
            return true;
        // The 4096-state first and last stages build the same graph.
        if (save && ck.calls == list) {
            list = 64;
            budget = allowance;
            enumerate(*(Lists *)temp, save);
        }
        return false;
    }
};

// No check columns on these short rings. First collect (register, gap,
// through cost) in three bytes. Once winner planes replace all checkpoints,
// expand the retained sites into two 12-bit successors and a byte gap.
// Tick boundaries are shared by all sites in a row.
struct Direct {
    const Compact &w;
    Check &check;
    const i8 *q;
    u8 *mem;
    int s = w.s, len = w.t, cut = 0, K;
    int density = 0, high, ne, dropped = 0;
    int norm_mask = norm_period(w) - 1;
    Row row{};
    u16 *rank, *offset, *ends, *hist;
    u8 *charge, *terminal, *planes, *sites;
    u32 *events;
    static bool fits(const Compact &w) {
        int k = seam_count(w, DEEP);
        // Common storage plus the bounded_max of the collection and linking peaks.
        int common = 2 * k + 2 * ((w.t + 32) & ~31) + ((w.t + 7) / 8) * w.s;
        return !w.r && w.s <= 512 && w.t <= 128 &&
               common + bounded_max(3 * (4096 - k) + 13 * w.s + 320 + 2 * ((w.t + 32) & ~31) + k,
                                    4 * (4096 - k) + bounded_max(4 * w.s, 1856) + 3 * k) <=
                   24192;
    }
    int index(int i) const { return (i + cut) % len; }
#if BOBCAT_FEC_TU_ISA == 4 && defined(__clang__)
    __attribute__((always_inline))
#else
    __attribute__((noinline)) CONTROL
#endif
    void
    get(Branch &b, int i) const {
        b.set(w.at(index(i), q));
    }
    static int mass(const u8 *a, const u8 *b, int n) { return Solver::mass(a, b, n); }
    bool choose(Arena a, int cuts, int warm, int span) {
        auto x = a.take<u8>(s), y = a.take<u8>(s);
        auto f = a.take<u8>(cuts * s), r = a.take<u8>(s);
        __builtin_memset(x, signbit8, s);
        int j = 0;
        for (int i = -warm; i <= span; i++) {
            if (j < cuts && i == j * span / (cuts - 1)) {
                __builtin_memcpy(f + j * s, x, s);
                j++;
            }
            if (i == span)
                break;
            Branch b;
            get(b, i < 0 ? len + i : i);
            sweep<false>(row, b, x, y);
            swap_values(x, y);
            if ((i & norm_mask) == norm_mask && normalize(x, s) == 255)
                return false;
        }
        __builtin_memset(x, signbit8, s);
        int shift = 0, least = 1 << 30;
        const u8 *z = nullptr;
        for (int i = span + warm - 1; i >= 0; i--) {
            Branch b;
            get(b, i);
            sweep<true>(row, b, x, y);
            swap_values(x, y);
            if (!(i & norm_mask) && normalize(x, s) == 255)
                return false;
            if (i != (j - 1) * span / (cuts - 1))
                continue;
            auto l = f + (--j) * s;
            int score = mass(l, x, s);
            density += score;
            if (score < least) {
                least = score;
                shift = i;
                z = l;
                __builtin_memcpy(r, x, s);
            }
        }
        assert(j == 0 && z);
        density = density * 12 / cuts;
        auto hist = a.take<int>(511);
        __builtin_memset(hist, 0, 511 * sizeof(int));
        auto sum = [&](int i) { return metric(z[i]) + metric(r[i]); };
        for (int i = 0; i < s; i++)
            hist[sum(i)]++;
        int p = 0;
        for (int i = 0; i <= 510; i++) {
            int n = hist[i];
            hist[i] = p;
            p += n;
        }
        for (int i = 0; i < s; i++) {
            int k = hist[sum(i)]++;
            if (k < K)
                rank[k] = i;
        }
        cut = index(shift);
        auto bias = [&](int i) { return (metric(z[i]) - metric(r[i])) / 2; };
        __builtin_memset(charge, metric(255), s);
        __builtin_memset(terminal, metric(255), s);
        int low = 127, high = -127;
        for (int k = 0; k < K; k++) {
            int b = bias(rank[k]);
            low = smaller(low, b);
            high = bounded_max(high, b);
        }
        for (int k = 0; k < K; k++) {
            int i = rank[k];
            charge[i] = metric(bias(i) - low);
            terminal[i] = metric(high - bias(i));
        }
        return true;
    }
    // One checkpoint per eight ticks, inside that block's future traceback.
    static constexpr int block = 8;
    u8 *plane(int i) const {
#ifdef __ARM_NEON
        return planes + (i / 8) * s;
#else
        return planes + i * (s / 8);
#endif
    }
    int first(u8 *x, u8 *y) {
        __builtin_memcpy(x, charge, s);
        offset[0] = 0;
        for (int i = 0; i < len; i++) {
            if (i % block == 0)
                __builtin_memcpy(plane(i), x, s);
            Branch b;
            get(b, i);
            sweep<false>(row, b, x, y);
            swap_values(x, y);
            int off = (i & norm_mask) == norm_mask ? normalize(x, s) : 0;
            if (off == 255)
                return -1;
            offset[i + 1] = offset[i] + off;
        }
        int d = 511;
        for (int j = 0; j < K; j++) {
            int t = rank[j];
            d = smaller(d, metric(x[t]) + metric(terminal[t]));
        }
        return d >= 255 ? -1 : d + offset[len];
    }
    static __attribute__((noinline)) void masks([[maybe_unused]] Row &t) {
#if !defined(__AVX512BW__) && !defined(__wasm_simd128__)
        for (int j = 0; j < 2 * t.h; j += 64) {
            u64 m = 0;
#ifdef __ARM_NEON
            const uint8x16_t wt = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
            auto get = [&](int k) {
                return vandq_u8(wt, vcleq_u8(vld1q_u8(t.alt + j + k), vdupq_n_u8(t.bound)));
            };
            auto z = vpaddq_u8(vpaddq_u8(get(0), get(16)), vpaddq_u8(get(32), get(48)));
            m = vgetq_lane_u64(vreinterpretq_u64_u8(vpaddq_u8(z, z)), 0);
#elif defined(__wasm_simd128__)
            for (int k = 0; k < 64; k += 16)
                m |= u64(wasm_i8x16_bitmask(
                         wasm_u8x16_le(wasm_v128_load(t.alt + j + k), wasm_i8x16_splat(t.bound))))
                     << k;
#elif defined(__SSSE3__)
            for (int k = 0; k < 64; k += 16) {
                auto x = _mm_load_si128((__m128i *)(t.alt + j + k));
                m |= u64(_mm_movemask_epi8(_mm_cmpeq_epi8(x, _mm_min_epu8(x, _mm_set1_epi8(t.bound))))) << k;
            }
#else
            for (int k = 0; k < 64; k++)
                m |= u64(t.alt[j + k] <= t.bound) << k;
#endif
            t.bits[j / 64] = m;
        }
#endif
    }
    void trim(int goal, int ceiling) {
        while (high >= 0 && (ne - dropped > goal || high > ceiling)) {
            dropped += hist[high];
            hist[high--] = 0;
        }
    }
    void compact(int bottom) {
        int src = K, dst = K;
        for (int i = len - 1; i >= bottom; i--) {
            for (; src < ends[i]; src++) {
                auto p = sites + (src - K) * 3;
                if (p[2] <= high) {
                    auto z = sites + (dst++ - K) * 3;
                    z[0] = p[0];
                    z[1] = p[1];
                    z[2] = p[2];
                }
            }
            ends[i] = dst;
        }
        assert(dst == ne - dropped);
        ne = dst;
        dropped = 0;
    }
    u8 *rootcost;
    __attribute__((noinline)) bool build(Arena a) {
        offset = a.take<u16>(len + 1);
        auto bank = a.take<u8>(8 * s), x = a.take<u8>(s), y = a.take<u8>(s);
        row.bits = a.take<u64>(s / 64);
        row.alt = a.take<u8>(s);
        hist = a.take<u16>(128);
        __builtin_memset(hist, 0, 256);
        sites = a.take<u8>(3 * (4096 - K));
        ne = K;
        int best = first(x, y);
        if (best < 0)
            return false;
        __builtin_memcpy(x, terminal, s);
        int bo = 0;
        for (int top = len; top;) {
            int start = (top - 1) / 8 * 8;
            __builtin_memcpy(bank, plane(start), s);
            for (int i = start; i + 1 < top; i++) {
                auto l = bank + (i - start) * s;
                Branch b;
                get(b, i);
                sweep<false>(row, b, l, l + s);
                if ((i & norm_mask) == norm_mask)
                    normalize(l + s, s);
            }
            for (int i = top - 1; i >= start; i--) {
                int target = K + (3990 - K) * (2 * len + 7 * (len - i)) / (10 * len);
                if (ne > 4000) {
                    trim(smaller(target, 3350), high);
                    compact(i + 1);
                }
                int adjust = offset[i] + bo - best;
                trim(target, 254 + adjust - (i ? offset[i] - offset[i - 1] : 0));
                if (high < 0 || adjust > 0)
                    return false;
                row.bound = high - adjust;
                row.plane = plane(i);
                row.f = bank + (i - start) * s;
#ifdef __ARM_NEON
                if (i == top - 1)
                    __builtin_memset(row.plane, 0, s);
#endif
                Branch b;
                get(b, i);
                sweep<true, true>(row, b, x, y);
                masks(row);
                for (int j = 0; j < s / 64; j++) {
                    u64 bits = row.bits[j];
                    while (bits && ne < 4096) {
                        int h = j * 64 + first_set64(bits);
                        bits &= bits - 1;
                        int d = row.alt[h], gap = d - metric(y[h]) - metric(row.f[h]);
                        assert(gap >= 0 && gap <= d + adjust && d + adjust <= high);
                        auto p = sites + 3 * (ne++ - K);
                        p[0] = h;
                        p[1] = (h >> 8) + 2 * gap;
                        p[2] = d + adjust;
                        hist[p[2]]++;
                    }
                }
                ends[i] = ne;
                swap_values(x, y);
                if (!(i & norm_mask) && i)
                    bo += normalize(x, s);
            }
            top = start;
        }
        if (dropped)
            compact(0);
        for (int j = 0; j < K; j++) {
            int i = rank[j], c = metric(charge[i]) + metric(x[i]) + bo - best;
            if (c < 0)
                return false;
            rootcost[j] = c > high ? 255 : c;
        }
        return true;
    }
    int winner(int i, int x) const {
#ifdef __ARM_NEON
        return (plane(i)[x] >> (i & 7)) & 1;
#else
        return bit(plane(i), x);
#endif
    }
    __attribute__((noinline)) void propagate(int i, u16 *a, u16 *z) {
#ifdef __AVX512BW__
        auto ids = _mm512_set_epi16(62, 60, 58, 56, 54, 52, 50, 48, 46, 44, 42, 40, 38, 36, 34, 32, 30, 28,
                                    26, 24, 22, 20, 18, 16, 14, 12, 10, 8, 6, 4, 2, 0);
        auto p = (u32 *)plane(i);
        for (int j = 0; j < s / 2; j += 32) {
            auto x = _mm512_load_si512(a + 2 * j), y = _mm512_load_si512(a + 2 * j + 32);
            auto u = _mm512_permutex2var_epi16(x, ids, y),
                 v = _mm512_permutex2var_epi16(x, add(ids, bcast(1)), y);
            _mm512_store_si512(z + j, _mm512_mask_blend_epi16(p[j / 32], u, v));
            _mm512_store_si512(z + s / 2 + j, _mm512_mask_blend_epi16(p[(j + s / 2) / 32], u, v));
        }
#else
        for (int j = 0; j < s; j++)
            z[j] = a[2 * j % s + winner(i, j)];
#endif
    }
    u16 *root;
    __attribute__((noinline)) void link(Arena a) {
        auto l = a.take<u16>(s), r = a.take<u16>(s);
        a.used += bounded_max(0, 1856 - 4 * s);
        events = a.take<u32>(ne - K);
        auto data = (u8 *)events + ne - K;
        __builtin_memmove(data, sites, 3 * (ne - K));
        __builtin_memset(l, 0, 2 * s);
        for (int j = 0; j < K; j++)
            l[rank[j]] = j;
        int id = K;
        for (int i = len - 1; i >= 0; i--) {
            propagate(i, l, r);
            for (; id < ends[i]; id++) {
                auto p = data + 3 * (id - K);
                int x = p[0] + ((p[1] & 1) << 8), y = 2 * x & w.mask;
                u32 win = r[x], alt = win ^ l[y] ^ l[y + 1];
                events[id - K] = win + (alt << 12) + (u32(p[1] >> 1) << 24);
                r[x] = id;
            }
            swap_values(l, r);
        }
        root = memroot;
        for (int h = 0; h < K; h++)
            root[h] = l[rank[h]];
    }
    u16 *memroot;
    struct Pick {
        u16 state;
        u8 d;
        u8 toggle[16];
    };
    struct Frame {
        u16 id;
        u8 d;
    };
    struct Search {
        Pick c[64];
        u8 order[64];
        Frame path[128];
    };
    static_assert(sizeof(Search) <= 1856);
    __attribute__((noinline)) CONTROL bool search(Search &z, int e) {
        const int cap = check.policy == Policy::Best ? 1 : 64;
        int count = 0, work = work_budget[e];
        int width = high <= 62 ? 126 : 53;
        for (int lo = 0; lo <= high; lo += width) {
            int end = smaller(lo + width - 1, high);
            for (int h = 0; h < K; h++) {
                int d = rootcost[h], id = root[h], depth = 0;
                if (d > end)
                    continue;
                for (;;) {
                    while (id >= K && d <= end) {
                        if (--work < 0)
                            goto replay;
                        u32 v = events[id - K];
                        int alt = d + (v >> 24);
                        if (alt <= end) {
                            assert(depth < len);
                            z.path[depth++] = {u16(id), u8(d)};
                            id = (v >> 12) & 4095;
                            d = alt;
                        } else
                            id = v & 4095;
                    }
                    if (d <= end) {
                        if (id == h && d >= lo) {
                            int slot = count < cap ? count++ : z.order[cap - 1];
                            auto &c = z.c[slot];
                            c.d = d;
                            c.state = rank[h];
                            __builtin_memset(c.toggle, 0, sizeof c.toggle);
                            int i = 0;
                            for (int j = 0; j < depth; j++) {
                                while (i + 1 < len && z.path[j].id < ends[i + 1])
                                    i++;
                                flip(c.toggle, i);
                            }
                            int j = count - 1;
                            while (j && z.c[z.order[j - 1]].d > d) {
                                z.order[j] = z.order[j - 1];
                                j--;
                            }
                            z.order[j] = slot;
                            if (count == cap)
                                end = z.c[z.order[cap - 1]].d - 1;
                        }
                    }
                    if (!depth)
                        break;
                    auto t = z.path[--depth];
                    d = t.d;
                    id = events[t.id - K] & 4095;
                }
            }
        replay:
            for (int h = 0; h < count; h++) {
                auto &c = z.c[z.order[h]];
                u8 msg[16]{};
                int x = c.state;
                for (int i = 0; i < len; i++) {
                    int u = winner(i, x) ^ bit(c.toggle, i), j = i + cut;
                    if (j >= len)
                        j -= len;
                    msg[j / 8] |= u << (j & 7);
                    x = (2 * x + u) & w.mask;
                }
                assert(x == c.state);
                if (check.verify(msg, c.d))
                    return true;
                if (check.calls == cap)
                    return false;
            }
            if (work < 0 || count == cap)
                return false;
            count = 0;
        }
        return false;
    }
    __attribute__((noinline)) bool run(int e) {
        K = seam_count(w, e);
        int span = len - 1, warm = len / 2, sum = 0, mx = -1;
        for (int i = 0; i < len + w.v - 1; i++) {
            sum += smaller(127, w.at(i % len, q).mag);
            if (i >= w.v)
                sum -= smaller(127, w.at(i - w.v, q).mag);
            if (i >= w.v - 1 && sum > mx) {
                mx = sum;
                cut = (i + 1 - w.v / 2 + len - span / 2) % len;
            }
        }
        row.h = s / 2;
        row.sym = w.sym;
        row.hi = w.hi;
#ifdef __wasm_simd128__
        row.expand();
#endif
        Arena a{mem, 24192};
        rank = a.take<u16>(K);
        ends = a.take<u16>(len + 1);
        planes = a.take<u8>(s * ((len + 7) / 8));
        rootcost = a.take<u8>(K);
        Arena b = a;
        charge = b.take<u8>(s);
        terminal = b.take<u8>(s);
        if (!choose(b, 12, warm, span))
            return false;
        int bucket = 1024, predicted = 114;
        while (bucket * 2 <= density) {
            bucket *= 2;
            predicted -= 9;
        }
        high = smaller(125, bounded_max(46, predicted - 9 * (density - bucket) / bucket));
        if (!build(b))
            return false;
        memroot = a.take<u16>(K);
        link(a);
        assert((u8 *)events >= mem + a.used + sizeof(Search));
        return search(*(Search *)(mem + a.used), e);
    }
};

static __attribute__((noinline)) bool begin_deferred(const Compact &w, Check &check, const i8 *q, u8 *mem,
                                                     Solver::Deferred &saved) {
    return Solver{w, check, q, mem}.run(0, &saved);
}
} // namespace compact
// Reliability-ordered triangular solve. The low half of each row is a
// convolution window (pivot first). The high half carries the entering
// register and RHS. XOR elimination never widens the window.
static __attribute__((noinline)) bool mild(const Compact &w, Check &ck, const i8 *q, u8 *mem, bool planned) {
    if (w.t <= w.v || w.period < w.n)
        return false;
    auto row = reinterpret_cast<u32 *>(mem);
    auto next = row + w.t;
    u32 head[32]{};
    u32 seam[12]{};
    memset(row, 0, w.t * sizeof(*row));
    int rank = w.v;
    auto insert = [&](int j, u32 a) {
        for (;;) {
            if (!row[j]) {
                row[j] = a;
                ++rank;
                return;
            }
            a ^= row[j];
            if (!(a & 65535))
                break;
            int d = first_set32(a);
            j -= d;
            a = (a & 0xffff0000u) | ((a & 65535) >> d);
        }
        while (a & 0x7fff0000u) {
            int b = first_set32(a) - 16;
            if (!seam[b]) {
                seam[b] = a;
                ++rank;
                return;
            }
            a ^= seam[b];
        }
    };
    // Close the trellis before selecting independent observations.
    for (int b = 0; b < w.v; b++)
        row[w.t - 1 - b] = 1u | (65536u << b);

    // Pack the one-based link and the signed observation together.
    // One dependent load advances the list, newest observation first.
    int n = 0;
    auto push = [&](int p, int code) {
        int x = q[p], d = std::abs(x) / 4;
        next[++n] = head[d];
        head[d] = (n << 16) | code | (x < 0);
    };
    if (planned && w.fits_order()) {
        auto order = w.location + w.t;
        for (int i = 0; i < w.n; ++i)
            push(order[2 * i + 1], order[2 * i]);
    } else {
        for (int j = 0; j < w.t; ++j) {
            int p = w.location[j] >> 4;
            for (int f = w.location[j] & 15; f; f &= f - 1) {
                push(p, (j << 3) | (first_set32(f) << 1));
                p = w.next(p);
            }
        }
    }
    for (int d = 31; d >= 0 && rank < w.t + w.v; --d) {
        for (u32 i = head[d]; i && rank < w.t + w.v; i = next[i >> 16]) {
            int j = u16(i) >> 3;
            u32 a = w.g[(i >> 1) & 3];
            if (j < w.v)
                a = (a & ((2u << j) - 1)) | ((a >> (j + 1)) << 16);
            insert(j, a | (i << 31));
        }
    }
    if (rank != w.t + w.v)
        return false;
    u32 state = 1u << 31;
    for (int b = w.v - 1; b >= 0; b--)
        state |= u32(__builtin_parity(state & seam[b])) << (16 + b);
    u8 msg[N / 8]{};
    int crc = 0;
    for (int j = 0; j < w.t; ++j) {
        unsigned u = __builtin_parity(row[j] & state);
        state = (state & 0xffff0000u) | (((state | u) << 1) & 65535);
        crc ^= w.col[j] & -int(u);
        if (j < w.k)
            msg[j / 8] |= u << (j % 8);
    }
    return !crc && ck.verify(msg, -1);
}

static __attribute__((noinline)) CONTROL bool low(const Compact &w, Check &check, const i8 *q, u8 *mem,
                                                  int e) {

    // Keep the full first list for callbacks and masks. For an unconstrained
    // best proposal, scale both the seam count and work by the requested tier.
    if ((e == 0 || check.policy == Policy::Best) && compact::Direct::fits(w)) {
        if (compact::Direct{w, check, q, mem}.run(check.policy == Policy::Best ? e : DEEP))
            return true;
        if (e == 0)
            return false;
    }
    return compact::Solver{w, check, q, mem}.run(e);
}
#ifdef __AVX512BW__
// Keep the 16-lane test in a general register on this ISA tier.
inline bool beats_cutoff(const int *scores, int cutoff) {
    unsigned mask = _mm512_cmpgt_epi32_mask(_mm512_load_si512(scores), _mm512_set1_epi32(cutoff));
    asm("" : "+r"(mask));
    return mask != 0;
}
// Pair each lane with the column whose index differs in one bit.
// All full-block correlations fit in signed 32 bits.
__attribute__((noinline)) inline void walsh(int *a, int bins) {
    for (int i = 0; i < bins; i += 16) {
        auto x = _mm512_load_si512(a + i);
        auto step = [&](Z y, __mmask16 upper) {
            x = _mm512_mask_sub_epi32(_mm512_add_epi32(x, y), upper, y, x);
        };
        step(_mm512_shuffle_epi32(x, _MM_PERM_CDAB), 0xaaaa);
        step(_mm512_shuffle_epi32(x, _MM_PERM_BADC), 0xcccc);
        step(_mm512_shuffle_i32x4(x, x, 0xb1), 0xf0f0);
        step(_mm512_shuffle_i32x4(x, x, 0x4e), 0xff00);
        _mm512_store_si512(a + i, x);
    }
    for (int h = 16; h < bins; h *= 2)
        for (int l = 0; l < bins; l += 2 * h)
            for (int i = l; i < l + h; i += 16) {
                Z x = _mm512_load_si512(a + i), y = _mm512_load_si512(a + i + h);
                _mm512_store_si512(a + i, _mm512_add_epi32(x, y));
                _mm512_store_si512(a + i + h, _mm512_sub_epi32(x, y));
            }
}
#endif
static __attribute__((noinline)) bool tiny(const Compact &w, Check &ck, const i8 *q, u8 *mem, int e) {
    struct Score {
        int d, word;
    };
    // For column c, message i contributes q or -q according to the
    // parity of i & c. A Walsh transform sums those contributions for
    // all messages, including every copy of a repeated observation.
    struct Table {
        int corr[1 << 12];
        u16 column[max_bits];
        Score list[64];
    };
    static_assert(sizeof(Table) <= BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES);
    auto &table = *reinterpret_cast<Table *>(mem);
    auto list = table.list;
    const int words = 1 << w.k;
#if !defined(__wasm__)
    // For a complete ring with no extra checks, each column is a
    // rotation of its leg's tap mask. Taps that meet after wrapping
    // around a short ring cancel in pairs.
    if (w.t == w.k && w.period == w.m * w.k) {
        int leg[4]{};
        for (int b = 0; b < w.m; ++b)
            for (int taps = w.g[b]; taps; taps &= taps - 1) {
                int lag = first_set32(taps);
                leg[b] ^= 1 << ((w.k - lag % w.k) % w.k);
            }
        int p = 0, b = 0;
        for (int j = 0; j < w.n; ++j) {
            int x = leg[b];
            table.column[p] = u16(x);
            leg[b] = ((x << 1) & (words - 1)) | (x >> (w.k - 1));
            p = w.next(p);
            if (++b == w.m)
                b = 0;
        }
    } else
#endif
    {
        __builtin_memset(table.column, 0, w.n * sizeof(u16));
        for (int b = 0; b < w.k; b++) {
            u8 msg[2]{}, cw[max_bits / 8];
            flip(msg, b);
            w.encode(msg, cw);
            for (int j = 0; j < w.n; j++)
                table.column[j] |= bit(cw, j) << b;
        }
    }
    // Hold the upper message bits fixed and transform the lower
    // twelve. Their signs multiply each column before accumulation.
    auto a = table.corr;
    const int bins = smaller(words, 4096);
    int mag = 0;
    int at = 0;
#ifdef __AVX512BW__
    // Absolute byte magnitudes, including 128, are unsigned SAD inputs.
    auto sums = _mm512_setzero_si512();
    for (; at + 64 <= w.n; at += 64) {
        auto v = _mm512_abs_epi8(_mm512_loadu_si512(q + at));
        sums = _mm512_add_epi64(sums, _mm512_sad_epu8(v, _mm512_setzero_si512()));
    }
    mag = int(_mm512_reduce_add_epi64(sums));
#endif
    for (; at < w.n; at++)
        mag += std::abs(int(q[at]));
    int count = 0, cap = e == 0 ? 8 : e == 1 ? 24 : 64;
    if (ck.policy == Policy::Best)
        cap = 1;
    for (int base = 0; base < words; base += bins) {
        __builtin_memset(a, 0, bins * sizeof(int));
#if defined(__AVX512BW__)
        // A single transform covers every message. The column is
        // already a complete bin index and there are no upper signs.
        if (words == bins) {
            for (int j = 0; j < w.n; j++)
                a[table.column[j]] += int(q[j]);
        } else
#endif
        for (int j = 0; j < w.n; j++) {
            int mask = table.column[j];
            a[mask & (bins - 1)] += parity(base & mask) ? -int(q[j]) : int(q[j]);
        }
#ifdef __AVX512BW__
        if (bins >= 16)
            walsh(a, bins);
        else
#endif
        for (int h = 1; h < bins; h *= 2)
            for (int l = 0; l < bins; l += 2 * h)
                for (int j = l; j < l + h; j++) {
                    int x = a[j], y = a[j + h];
                    a[j] = x + y;
                    a[j + h] = x - y;
                }
        for (int i = 0; i < bins; i++) {
#ifdef __AVX512BW__
            if (!(i & 15) && bins >= 16 && count == cap &&
                !beats_cutoff(a + i, mag - 2 * list[count - 1].d)) {
                i += 15;
                continue;
            }
#endif
            if (((base + i) & ck.pinned) != ck.values)
                continue;
            int d = (mag - a[i]) / 2;
            if (count == cap && list[count - 1].d <= d)
                continue;
            int j = count == cap ? cap - 1 : count++;
            while (j && list[j - 1].d > d) {
                list[j] = list[j - 1];
                --j;
            }
            list[j] = {d, base + i};
        }
    }
    for (int j = 0; j < count && ck.calls < cap; j++) {
        int x = list[j].word;
        u8 msg[2] = {u8(x), u8(x >> 8)};
        if (ck.verify(msg, list[j].d))
            return true;
    }
    return false;
}
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 256
// A complete four-leg ring through sixteen inputs fits in one word.
// Offer the hard information set followed by its first-order neighbors
// in reverse pivot order, only after every trellis offer was rejected.
static __attribute__((noinline)) bool short_basis(const Compact &w, Check &ck, const i8 *q, u8 *mem) {
    assert(w.k >= 13 && w.k <= 16 && w.period == 4 * w.k && w.n < 224);
    // At most five observations of magnitude <= 127 per column.
    auto buckets = reinterpret_cast<u64 *>(mem);
    __builtin_memset(buckets, 0, (5 * 127 + 1) * sizeof(u64));
    u64 hard = 0;
    int maximum = 0;
    for (int i = 0; i < w.period; ++i) {
        int sum = 0;
        for (int j = i; j < w.n; j += w.period)
            sum += q[j * w.stride % w.n];
        int cost = std::abs(sum);
        buckets[cost] |= u64(1) << i;
        maximum = bounded_max(maximum, cost);
        hard |= u64(sum < 0) << i;
    }
    u64 row[16], pivots[16], x = 0;
    u16 msg[16];
    for (int i = 0; i < w.k; ++i)
        for (int j = 0; j < 4; ++j)
            x |= u64((w.g[j] >> i) & 1) << (4 * i + j);
    for (int j = 0; j < w.k; ++j) {
        row[j] = x;
        msg[j] = 1u << j;
        x = (x << 4) | ((x >> (w.period - 4)) & 15);
    }
    int rank = 0;
    for (int c = maximum; c >= 0 && rank < w.k; --c)
        for (u64 bits = buckets[c]; bits && rank < w.k; bits &= bits - 1) {
            u64 col = bits & -bits;
            int j = rank;
            while (j < w.k && !(row[j] & col))
                ++j;
            if (j == w.k)
                continue;
            swap_values(row[j], row[rank]);
            swap_values(msg[j], msg[rank]);
            for (int i = 0; i < w.k; ++i) {
                u64 mask = -u64(i != rank && (row[i] & col));
                row[i] ^= row[rank] & mask;
                msg[i] ^= msg[rank] & mask;
            }
            pivots[rank++] = col;
        }
    if (rank != w.k)
        return false;
    // The retained columns are now an identity matrix.
    int base = 0;
    for (int i = 0; i < rank; ++i)
        if (hard & pivots[i])
            base ^= msg[i];
    for (int i = rank; i >= 0; --i) {
        int word = i == rank ? base : base ^ msg[i];
        u8 out[] = {u8(word), u8(word >> 8)};
        if (ck.verify(out, -1))
            return true;
    }
    return false;
}

// On short repeated rings a single cut can exclude most valid starts.
// Use the most reliable independent observations as information symbols
// and rank re-encoded words against the original, unscaled sums.
struct RingBasis {
    static constexpr int length = 4 * (32 + 4);
    struct Word {
        u64 a, b;
        u32 c, msg;
        bool test(int i) const {
            return i < 64 ? (a >> i) & 1 : i < 128 ? (b >> (i - 64)) & 1 : (c >> (i - 128)) & 1;
        }
        Word operator^(const Word &x) const { return {a ^ x.a, b ^ x.b, c ^ x.c, msg ^ x.msg}; }
    };
    struct Item {
        int cost;
        u32 msg;
    };
    Word row[32];
    int value[length], order[length], pivot[32];
    int table[length / 8][256];
    Item list[64];
    int count, cap;

#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize")))
#else
    __attribute__((noinline))
#endif
    void score(const Word &x) {
        int d = table[16][x.c & 255] + table[17][x.c >> 8];
        for (int i = 0; i < 8; ++i)
            d += table[i][(x.a >> (8 * i)) & 255] + table[i + 8][(x.b >> (8 * i)) & 255];
        if (count == cap && d >= list[cap - 1].cost)
            return;
        int j = count == cap ? cap - 1 : count++;
        while (j && list[j - 1].cost > d) {
            list[j] = list[j - 1];
            --j;
        }
        list[j] = {d, x.msg};
    }
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((noinline, optimize("no-tree-vectorize", "no-tree-slp-vectorize", "no-store-merging")))
#else
    __attribute__((noinline))
#endif
    bool run(const Compact &w, Check &ck, const i8 *q, int e) {
        __builtin_memset(value, 0, sizeof value);
        for (int i = 0, p = 0; i < w.n; ++i, p = w.next(p))
            value[i % w.period] += q[p];
        for (int j = 0; j < length / 8; ++j) {
            auto t = table[j];
            t[0] = 0;
            for (int i = 0; i < 8; ++i) {
                int v = value[8 * j + i];
                t[0] += v < 0 ? -v : 0;
            }
            for (int i = 1; i < 256; ++i)
                t[i] = t[i & (i - 1)] + value[8 * j + first_set32(i)];
        }
        for (int i = 0; i < w.period; ++i) {
            int j = i;
            while (j && std::abs(value[order[j - 1]]) < std::abs(value[i])) {
                order[j] = order[j - 1];
                --j;
            }
            order[j] = i;
        }
        Word base{0, 0, 0, 0};
        int dimension = 0;
        for (int b = 0; b < w.k; ++b) {
            u8 msg[4]{}, cw[max_bits / 8];
            flip(msg, b);
            w.encode(msg, cw);
            Word x{0, 0, 0, 1u << b};
            for (int i = 0, p = 0; i < w.period; ++i, p = w.next(p)) {
                if (!bit(cw, p))
                    continue;
                if (i < 64)
                    x.a |= u64(1) << i;
                else if (i < 128)
                    x.b |= u64(1) << (i - 64);
                else
                    x.c |= 1u << (i - 128);
            }
            if (ck.values & x.msg)
                base = base ^ x;
            if (!(ck.pinned & x.msg))
                row[dimension++] = x;
        }
        int rank = 0;
        for (int j = 0; j < w.period && rank < dimension; ++j) {
            int i = order[j], r = rank;
            while (r < dimension && !row[r].test(i))
                ++r;
            if (r == dimension)
                continue;
            swap_values(row[r], row[rank]);
            for (int a = 0; a < dimension; ++a)
                if (a != rank && row[a].test(i))
                    row[a] = row[a] ^ row[rank];
            pivot[rank++] = i;
        }
        assert(rank == dimension);
        for (int j = 0; j < rank; ++j)
            if ((value[pivot[j]] < 0) != base.test(pivot[j]))
                base = base ^ row[j];
        cap = ck.policy == Policy::Verify ? (e == DEEP ? 64 : 8) : 1;
        count = 0;
        score(base);
        for (int i = 0; i < rank; ++i) {
            Word a = base ^ row[i];
            score(a);
            for (int j = 0; j < i; ++j) {
                Word b = a ^ row[j];
                score(b);
                for (int l = 0; l < j; ++l) {
                    Word c = b ^ row[l];
                    score(c);
                    for (int h = 0; h < l; ++h) {
                        Word d = c ^ row[h];
                        score(d);
                        for (int u = 0; e == DEEP && u < h; ++u) {
                            Word f = d ^ row[u];
                            score(f);
                        }
                    }
                }
            }
        }
        for (int j = 0; j < count; ++j) {
            u32 x = list[j].msg;
            u8 msg[4] = {u8(x), u8(x >> 8), u8(x >> 16), u8(x >> 24)};
            if (ck.verify(msg, list[j].cost))
                return true;
        }
        return false;
    }
};
static_assert(sizeof(RingBasis) <= BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES);
#endif

CONTROL bool decode(const Compact &w, const i8 *q, int e, u8 *mem, Check &ck, bool small) {
    assert(e >= 0 && e <= DEEP && ck.fn && q && mem && !(reinterpret_cast<uintptr_t>(mem) & 63));

#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 256
    if (e >= BALANCED && w.scale_repeats() && w.k >= 17 && w.k <= 32)
        return reinterpret_cast<RingBasis *>(mem)->run(w, ck, q, e);
#endif
    if (w.k <= 12)
        return tiny(w, ck, q, mem, e);
    if (w.parity_list())
        return reinterpret_cast<Osd *>(mem)->run(w, ck, e);
    if (small)
        return low(w, ck, q, mem, e);
    if (wide(w, ck, q, mem, e))
        return true;
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 256
    if (e == DEEP && w.k <= 16 && w.n < 224 && ck.policy == Policy::Verify) {
        ck.reset();
        return short_basis(w, ck, q, mem);
    }
#endif
    return false;
}

} // namespace tbcc
#undef CONTROL
#pragma GCC diagnostic pop
