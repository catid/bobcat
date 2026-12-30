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
#ifdef NDEBUG
#error "Assertions required"
#endif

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
inline Obs Compact::at(int j, const i8 *q) const {
    Obs o{};
    int p = location[j] >> 4;
    for (int f = location[j] & 15; f; f &= f - 1) {
        int l = first_set32(f), y = q[p];
        if (period < n) {
            for (int a = 4 * j + l + period; a < n; a += period)
                y += q[a * stride % n];
        }
        y = bounded_max(-127, smaller(127, y));
        o.ll[l] = y;
        o.mag += std::abs(y);
        p = next(p);
    }
    return o;
}
#ifdef __AVX512BW__
using Z = __m512i;
inline Z ld(const i16 *p) {
    return _mm512_load_si512(p);
}
inline void st(i16 *p, Z x) {
    _mm512_store_si512(p, x);
}
inline Z bcast(int a) {
    return _mm512_set1_epi16(a);
}
inline Z add(Z a, Z b) {
    return _mm512_add_epi16(a, b);
}
#endif
using NodeId = u16;
struct Arc {
    NodeId id;
    u8 crc;
};
struct Root {
    Arc path;
    int d, state;
};
struct Event {
    u16 a, b, tick;
    u8 change, gap, base;
};
struct Graph {
    Event *e;
    Root *roots;
    int K, ne, nr = 0, high;
    int hist[256]{};
    u16 *l, *r, *remap;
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
            int x = l[i] & 4095;
            l[i] = (l[i] & 0xf000) | (x < ne ? remap[x] : 0);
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
inline int metric(u8 a) {
    return a ^ signbit8;
}
struct alignas(16) Branch {
    u8 tab[16];
    int mag;
    void set(const Obs &o) {
        // Keep the complementary costs summing to mag even on hard inputs.
        mag = smaller(o.mag, 127);
        int c[16];
        c[0] = o.cost(0);
        for (int b = 1; b < 16; b *= 2)
            for (int i = 0; i < b; i++)
                c[i + b] = c[i] + o.ll[first_set32(b)];
        for (int i = 0; i < 16; i++) {
            int v = o.mag <= 127 ? c[i] : (c[i] * 127 + o.mag / 2) / o.mag;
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
    Z a = _mm512_unpacklo_epi8(u, v), b = _mm512_unpackhi_epi8(u, v);
    _mm512_store_si512(dst, _mm512_permutex2var_epi64(a, _mm512_set_epi64(11, 10, 3, 2, 9, 8, 1, 0), b));
    _mm512_store_si512(dst + 64,
                       _mm512_permutex2var_epi64(a, _mm512_set_epi64(15, 14, 7, 6, 13, 12, 5, 4), b));
}
#elif defined(__AVX2__)
inline __m256i load32(const void *p) {
    return _mm256_load_si256((const __m256i *)p);
}
inline void store32(void *p, __m256i a) {
    _mm256_store_si256((__m256i *)p, a);
}
#endif
// No scalar fork processing inside the SIMD loop. Write a compact mask,
// then visit set bits in canonical state order after the row is complete.
template <bool back, bool emit = false>
__attribute__((noinline)) void sweep(const Row &t, const Branch &o, const u8 *__restrict a,
                                     u8 *__restrict z) {
    [[maybe_unused]] const u16 *links = emit ? t.g->l : nullptr;
    [[maybe_unused]] u16 *out = emit ? t.g->r : nullptr;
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
        Z x = _mm512_shuffle_epi8(tab, _mm512_load_si512(sym + j)), y = _mm512_sub_epi8(mag, x);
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
                    auto mm = vreinterpretq_u16_u8(vzip1q_u8(m, m)),
                         nn = vreinterpretq_u16_u8(vzip1q_u8(n, n));
                    for (int k = 0; k < 16; k += 8) {
                        auto a0 = vld1q_u16(links + 2 * (j + k)), a1 = vld1q_u16(links + 2 * (j + k) + 8);
                        auto ev = vuzp1q_u16(a0, a1),
                             od = veorq_u16(vuzp2q_u16(a0, a1), vdupq_n_u16(col << 12));
                        vst1q_u16(out + j + k, vbslq_u16(mm, od, ev));
                        vst1q_u16(out + j + h + k, vbslq_u16(nn, od, ev));
                        mm = vreinterpretq_u16_u8(vzip2q_u8(m, m));
                        nn = vreinterpretq_u16_u8(vzip2q_u8(n, n));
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
            auto x = wasm_i8x16_swizzle(tab, wasm_v128_load(sym + j)), y = wasm_i8x16_sub(mag, x);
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
                    for (int k = 0; k < 16; k += 8) {
                        auto a0 = wasm_v128_load(links + 2 * (j + k)),
                             a1 = wasm_v128_load(links + 2 * (j + k) + 8);
                        auto ev = wasm_u16x8_narrow_i32x4(wasm_v128_and(a0, wasm_i32x4_splat(65535)),
                                                          wasm_v128_and(a1, wasm_i32x4_splat(65535)));
                        auto od = wasm_v128_xor(
                            wasm_u16x8_narrow_i32x4(wasm_u32x4_shr(a0, 16), wasm_u32x4_shr(a1, 16)),
                            wasm_i16x8_splat(col << 12));
                        auto sel = [&](v128_t mask) {
                            return wasm_v128_bitselect(od, ev,
                                                       k ? wasm_i16x8_extend_high_i8x16(mask)
                                                         : wasm_i16x8_extend_low_i8x16(mask));
                        };
                        wasm_v128_store(out + j + k, sel(m));
                        wasm_v128_store(out + j + h + k, sel(n));
                    }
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
                    auto mask = _mm_set1_epi32(65535);
                    V ev = _mm_packus_epi32(_mm_and_si128(a0, mask), _mm_and_si128(a1, mask));
                    V od = _mm_xor_si128(_mm_packus_epi32(_mm_srli_epi32(a0, 16), _mm_srli_epi32(a1, 16)),
                                         _mm_set1_epi16(t.col << 12));
                    auto sel = [&](V c) {
                        return _mm_blendv_epi8(ev, od, k ? _mm_unpackhi_epi8(c, c) : _mm_unpacklo_epi8(c, c));
                    };
#endif
                    store(t.g->r + j + k, sel(m));
                    store(t.g->r + j + h + k, sel(n));
                }
            }
        }
    }
#else
    if constexpr (emit)
        __builtin_memset(t.plane, 0, h / 4);
    for (int j = 0; j < h; j++) {
        int l = a[back ? 2 * j : j], r = a[back ? 2 * j + 1 : j + h];
        int c = o.tab[t.sym[j]];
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
    Z m = _mm512_set1_epi8(-1);
    for (int i = 0; i < n; i += 64)
        m = _mm512_min_epu8(m, _mm512_load_si512(a + i));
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
    auto m = vdupq_n_s8(127);
    for (int i = 0; i < n; i += 16)
        m = vminq_s8(m, vld1q_s8((i8 *)a + i));
    int off = 128 + vminvq_s8(m);
    if (off)
        for (int i = 0; i < n; i += 16) {
            auto x = vld1q_s8((i8 *)a + i);
            vst1q_s8((i8 *)a + i, vbslq_s8(vceqq_s8(x, vdupq_n_s8(127)), x, vsubq_s8(x, vdupq_n_s8(off))));
        }
#elif defined(__wasm_simd128__)
    auto m = wasm_i8x16_splat(127);
    for (int i = 0; i < n; i += 16)
        m = wasm_i8x16_min(m, wasm_v128_load(a + i));
    m = wasm_i8x16_min(m, wasm_i64x2_shuffle(m, m, 1, 0));
    m = wasm_i8x16_min(m, wasm_i32x4_shuffle(m, m, 1, 0, 3, 2));
    m = wasm_i8x16_min(m, wasm_i16x8_shuffle(m, m, 1, 0, 3, 2, 5, 4, 7, 6));
    int off = 128 + smaller<int>(wasm_i8x16_extract_lane(m, 0), wasm_i8x16_extract_lane(m, 1));
    if (off)
        for (int i = 0; i < n; i += 16) {
            auto x = wasm_v128_load(a + i);
            wasm_v128_store(a + i, wasm_v128_bitselect(x, wasm_i8x16_sub(x, wasm_i8x16_splat(off)),
                                                       wasm_i8x16_eq(x, wasm_i8x16_splat(127))));
        }
#elif defined(__SSSE3__)
    auto m = _mm_set1_epi8(-1);
    for (int j = 0; j < n; j += 16)
        m = _mm_min_epu8(m, _mm_load_si128((__m128i *)(a + j)));
    auto l = _mm_min_epu8(_mm_and_si128(m, _mm_set1_epi16(255)), _mm_srli_epi16(m, 8));
    int off = _mm_extract_epi16(_mm_minpos_epu16(l), 0);
    if (off)
        for (int j = 0; j < n; j += 16) {
            auto u = _mm_load_si128((__m128i *)(a + j));
            auto shift = _mm_andnot_si128(_mm_cmpeq_epi8(u, _mm_set1_epi8(-1)), _mm_set1_epi8(off));
            _mm_store_si128((__m128i *)(a + j), _mm_sub_epi8(u, shift));
        }
#else
    int off = 255;
    for (int i = 0; i < n; i++)
        off = smaller(off, int(a[i]));
    if (off)
        for (int i = 0; i < n; i++)
            if (a[i] != 255)
                a[i] -= off;
#endif
    return off;
}

template <bool back, bool trace = false, bool precise = false>
__attribute__((noinline)) void byte_step(const Compact &w, const Obs &o, u8 *in, u8 *out,
                                         u64 *decisions = nullptr) {
    auto cost = w.cost16;
    if (precise && w.m == 2) {
        int a = bounded_max(0, -o.ll[0]) + bounded_max(0, -o.ll[1]);
        cost[0] = a;
        cost[1] = a + o.ll[0];
        cost[2] = a + o.ll[1];
        cost[3] = o.mag - a;
        for (int j = 4; j < 16; j++)
            cost[j] = cost[j & 3];
    } else
        for (int b = 0; b < 16; b++)
            cost[b] = precise ? smaller(255, o.cost(b)) : (o.cost(b) + 1) / 2;
    int h = w.s / 2;
#ifdef __AVX512BW__
    if (h == 32) {
        int low = 255;
        for (int j = 0; j < h; j++) {
            int a = in[back ? 2 * j : j], b = in[back ? 2 * j + 1 : j + h];
            int x = cost[w.lut(j)], y = cost[w.lut(j) ^ ((1 << w.m) - 1)];
            int u = smaller(255, smaller(a + x, b + y)), v = smaller(255, smaller(a + y, b + x));
            out[back ? j : 2 * j] = u;
            out[back ? j + h : 2 * j + 1] = v;
            low = smaller(low, smaller(u, v));
        }
        for (int j = 0; j < w.s; j++)
            out[j] -= low;
        return;
    }
    const Z tab = _mm512_broadcast_i32x4(_mm_load_si128((__m128i *)cost));
    const Z comp = bcast(((1 << w.m) - 1) * 257);
    Z low = _mm512_set1_epi8(-1);
    const Z pack = _mm512_set_epi64(7, 5, 3, 1, 6, 4, 2, 0);
    const Z blk0 = _mm512_set_epi64(11, 10, 3, 2, 9, 8, 1, 0);
    const Z blk1 = _mm512_set_epi64(15, 14, 7, 6, 13, 12, 5, 4);
    for (int j = 0; j < h; j += 64) {
        Z a, b;
        if constexpr (back) {
            Z l = _mm512_load_si512(in + 2 * j), r = _mm512_load_si512(in + 2 * j + 64);
            Z mask = bcast(255);
            a = _mm512_packus_epi16(_mm512_and_si512(l, mask), _mm512_and_si512(r, mask));
            b = _mm512_packus_epi16(_mm512_srli_epi16(l, 8), _mm512_srli_epi16(r, 8));
            a = _mm512_permutexvar_epi64(pack, a);
            b = _mm512_permutexvar_epi64(pack, b);
        } else {
            a = _mm512_load_si512(in + j);
            b = _mm512_load_si512(in + j + h);
        }
        Z sy = _mm512_xor_si512(_mm512_load_si512(w.sym), _mm512_set1_epi8(w.hi[j / 64]));
        if constexpr (trace) {
            Z ux = _mm512_shuffle_epi8(tab, sy), uy = _mm512_shuffle_epi8(tab, _mm512_xor_si512(sy, comp));
            decisions[j / 32] = _mm512_cmplt_epu8_mask(_mm512_adds_epu8(b, uy), _mm512_adds_epu8(a, ux));
            decisions[j / 32 + 1] = _mm512_cmplt_epu8_mask(_mm512_adds_epu8(b, ux), _mm512_adds_epu8(a, uy));
        }
        Z x = _mm512_shuffle_epi8(tab, sy), y = _mm512_shuffle_epi8(tab, _mm512_xor_si512(sy, comp));
        Z u = _mm512_min_epu8(_mm512_adds_epu8(a, x), _mm512_adds_epu8(b, y));
        Z v = _mm512_min_epu8(_mm512_adds_epu8(a, y), _mm512_adds_epu8(b, x));
        low = _mm512_min_epu8(low, _mm512_min_epu8(u, v));
        if constexpr (back) {
            _mm512_store_si512(out + j, u);
            _mm512_store_si512(out + j + h, v);
        } else {
            Z l = _mm512_unpacklo_epi8(u, v), r = _mm512_unpackhi_epi8(u, v);
            _mm512_store_si512(out + 2 * j, _mm512_permutex2var_epi64(l, blk0, r));
            _mm512_store_si512(out + 2 * j + 64, _mm512_permutex2var_epi64(l, blk1, r));
        }
    }
    auto mm = _mm256_min_epu8(_mm512_castsi512_si256(low), _mm512_extracti64x4_epi64(low, 1));
    auto z = _mm_min_epu8(_mm256_castsi256_si128(mm), _mm256_extracti128_si256(mm, 1));
    z = _mm_min_epu8(z, _mm_srli_epi16(z, 8));
    Z base = _mm512_set1_epi8(_mm_extract_epi16(_mm_minpos_epu16(_mm_and_si128(z, _mm_set1_epi16(255))), 0));
    for (int j = 0; j < w.s; j += 64)
        _mm512_store_si512(out + j, _mm512_sub_epi8(_mm512_load_si512(out + j), base));
#elif defined(__ARM_NEON)
    auto tab = vld1q_u8(cost);
    auto low = vdupq_n_u8(255);
#pragma GCC unroll 2
    for (int j = 0; j < h; j += 16) {
        uint8x16_t a, b;
        if constexpr (back) {
            auto pair = vld2q_u8(in + 2 * j);
            a = pair.val[0];
            b = pair.val[1];
        } else {
            a = vld1q_u8(in + j);
            b = vld1q_u8(in + h + j);
        }
        auto sy = veorq_u8(vld1q_u8(w.sym + (j & 63)), vdupq_n_u8(w.hi[j / 64]));
        auto x = vqtbl1q_u8(tab, sy), y = vqtbl1q_u8(tab, veorq_u8(sy, vdupq_n_u8((1 << w.m) - 1)));
        auto u = vminq_u8(vqaddq_u8(a, x), vqaddq_u8(b, y)), v = vminq_u8(vqaddq_u8(a, y), vqaddq_u8(b, x));
        if constexpr (trace) {
            const uint8x16_t weights = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
            auto pack = [&](uint8x16_t mask) {
                auto z = vandq_u8(mask, weights);
                return u64(mask_sum(vget_low_u8(z))) + (u64(mask_sum(vget_high_u8(z))) << 8);
            };
            int l = j / 64 * 2;
            if (j % 64 == 0)
                decisions[l] = decisions[l + 1] = 0;
            decisions[l] |= pack(vcltq_u8(vqaddq_u8(b, y), vqaddq_u8(a, x))) << (j % 64);
            decisions[l + 1] |= pack(vcltq_u8(vqaddq_u8(b, x), vqaddq_u8(a, y))) << (j % 64);
        }
        low = vminq_u8(low, vminq_u8(u, v));
        if constexpr (back) {
            vst1q_u8(out + j, u);
            vst1q_u8(out + h + j, v);
        } else
            vst2q_u8(out + j * 2, uint8x16x2_t{{u, v}});
    }
    auto base = vdupq_n_u8(vminvq_u8(low));
    for (int j = 0; j < w.s; j += 16)
        vst1q_u8(out + j, vsubq_u8(vld1q_u8(out + j), base));

#else
    int low = 255;
    for (int j = 0; j < h; j++) {
        int a = in[back ? 2 * j : j], b = in[back ? 2 * j + 1 : j + h];
        int x = cost[w.lut(j)], y = cost[w.lut(j) ^ ((1 << w.m) - 1)];
        int u = smaller(255, smaller(a + x, b + y)), v = smaller(255, smaller(a + y, b + x));
        if constexpr (trace) {
            int l = j / 64 * 2;
            if (j % 64 == 0)
                decisions[l] = decisions[l + 1] = 0;
            decisions[l] |= u64(smaller(255, b + y) < smaller(255, a + x)) << (j % 64);
            decisions[l + 1] |= u64(smaller(255, b + x) < smaller(255, a + y)) << (j % 64);
        }
        out[back ? j : 2 * j] = u;
        out[back ? j + h : 2 * j + 1] = v;
        low = smaller(low, smaller(u, v));
    }
    for (int j = 0; j < w.s; j++)
        out[j] -= low;
#endif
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
struct Stats {
    int floor = 0, initial = 0, joins = 0, reopened = 0;
    int cut = 0, K = 0, calls = 0, early = 0, fast = 0, overflow = 0, work = 0, limit = 0, maxd = -1, nev = 0,
        na = 0, runs = 0, examined = 0;
};
using Judge = bool (*)(const u8 *, u32, void *);

struct Check {
    int k;
    Judge fn;
    void *context;
    Stats &st;
    u8 *output;
    u8 prev[2][N / 8];
    int np = 0;
    int last = -1;
    bool verify(const u8 *msg, int metric, bool remember = false) {
        int n = (k + 7) / 8;
        for (int i = 0; i < np; i++)
            if (!__builtin_memcmp(msg, prev[i], n))
                return false;
        if (remember) {
            assert(np < 2);
            __builtin_memcpy(prev[np++], msg, n);
        }
        assert(st.calls < 64);
        if (metric >= 0) {
            assert(last <= metric);
            last = metric;
            st.maxd = metric;
        }
        st.calls++;
        if (fn(msg, k, context)) {
            __builtin_memcpy(output, msg, n);
            return true;
        }
        return false;
    }
};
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
    int width, density = 0;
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
            if ((i & 7) == 7 && normalize(x, s) == 255)
                return false;
        }
        __builtin_memset(x, signbit8, s);
        int shift = 0, least = 1 << 30;
        const u8 *z = nullptr;
        for (int i = span + warm - 1; i >= 0; i--) {
            sweep<true>(row, at(i >= len ? i - len : i), x, y);
            swap_values(x, y);
            if (!(i & 7) && normalize(x, s) == 255)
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
    static __attribute__((noinline)) int mass(const u8 *a, const u8 *b, int n) {
        int low = 511, total = 0;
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
    // Long rings replace each forward checkpoint by a suffix checkpoint.
    // Replay regenerates one 32-tick tile into its own scratch space.
    bool tiled = len > 512;
    int block = tiled ? 32 : 8;
    u8 *tile = nullptr, *temp = nullptr;
    u8 *checkpoint(int i) const { return planes + (i / block) * s; }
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
                __builtin_memcpy(checkpoint(i), x, s);
            sweep<false>(row, at(i), x, y);
            swap_values(x, y);
            int off = (i & 7) == 7 ? normalize(x, s) : 0;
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
                int win = r[x], alt = win ^ l[y] ^ l[y + 1] ^ col;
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
                r[x] = (win & 0xf000) | ne++;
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
        int best = first(x, y);
        if (best < 0)
            return false;
        __builtin_memcpy(x, terminal, s);
        __builtin_memset(g.l, 0, 2 * s);
        for (int h = 0; h < K; h++)
            g.l[rank[h]] = h;
        int bo = 0;
        for (int top = len; top;) {
            int start = (top - 1) / block * block;
            __builtin_memcpy(bank, checkpoint(start), s);
            if (tiled)
                __builtin_memcpy(checkpoint(start), x, s);
            for (int i = start; i + 1 < top; i++) {
                auto l = bank + (i - start) * s;
                sweep<false>(row, at(i), l, l + s);
                if ((i & 7) == 7)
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
                row.plane = tiled ? tile : plane(i);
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
                if (!(i & 7) && i)
                    bo += normalize(x, s);
            }
            top = start;
        }
        for (int h = 0; h < K; h++) {
            int t = rank[h], c = metric(charge[t]) + metric(x[t]) + bo - best;
            if (c < 0)
                return false;
            if (c <= g.high) {
                int v = g.l[t];
                g.roots[g.nr++] = {{u16(v & 4095), u8(v >> 12)}, c, t};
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

        for (int h = 0; h < K; h++) {

            int r = 0;
            while (r < g.nr && g.roots[r].state != rank[h])
                r++;
            if (r == g.nr)
                continue;
            auto root = g.roots[r];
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
                        check.st.limit++;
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
    __attribute__((noinline)) bool replay_tiles() {
        if (!count)
            return false;
        Arena a{temp, 12 * s};
        auto x = a.take<u8>(s), y = a.take<u8>(s);
        g.l = a.take<u16>(s);
        g.r = a.take<u16>(s);
        __builtin_memset(g.l, 0, 2 * s);
        row.f = charge;
        row.alt = a.take<u8>(s);
        row.bits = a.take<u64>(s / 64);
        for (int h = 0; h < count; h++)
            __builtin_memset(list[h].msg, 0, (w.k + 7) / 8);
        for (int start = 0; start < len; start += 32) {
            int top = smaller(start + 32, len);
            __builtin_memcpy(x, checkpoint(start), s);
            __builtin_memset(tile, 0, 4 * s);
            for (int i = top - 1; i >= start; i--) {
#ifdef __ARM_NEON
                row.plane = tile + ((i - start) / 8) * s;
#else
                row.plane = tile + (i - start) * (s / 8);
#endif
                sweep<true, true>(row, at(i), x, y);
                swap_values(x, y);
                if (!(i & 7) && i)
                    normalize(x, s);
            }
            for (int h = 0; h < count; h++) {
                auto &c = list[h];
                int state = c.state;
                for (int i = start; i < top; i++) {
#ifdef __ARM_NEON
                    int win = (tile[(i - start) / 8 * s + state] >> (i & 7)) & 1;
#else
                    int win = bit(tile, (i - start) * s + state);
#endif
                    int b = win ^ bit(c.toggle, i), j = index(i);
                    if (j < w.k)
                        c.msg[j / 8] |= b << (j & 7);
                    state = (state * 2 + b) & w.mask;
                }
                c.state = state;
            }
        }
        for (int i = 0; i < count; i++) {
            auto &c = list[order[i]];
            assert(c.state == c.target);
            if (check.verify(c.msg, c.d))
                return true;
            if (check.st.calls >= cap)
                return false;
        }
        return false;
    }
    __attribute__((noinline)) CONTROL bool replay() {
        if (tiled)
            return replay_tiles();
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
                if (check.st.calls >= cap)
                    return false;
            }
        }
        return false;
    }
    __attribute__((noinline)) bool run(int mode) {
        constexpr int limits[] = {8, 20, 40, 64}, events[] = {880, 1750, 3100, 3990};
        constexpr int starts[] = {12, 16, 20, 24}, radii[] = {94, 102, 115, 125};
        constexpr int budget[] = {8000, 22000, 55000, 160000};
        cap = limits[mode];
        K = starts[mode];
        int radius = radii[mode], goal = events[mode];
        if (w.v < 12)
            K = smaller(256, K * (1 << (12 - w.v)));
        int cuts = mode == 3 ? 12 : mode == 0 ? 8 : 10;
        int warm = smaller(len / 2, mode == 3 ? 72 : mode == 2 ? 65 : mode == 1 ? 55 : 40);
        int span = smaller(len - 1, mode == 3 ? 220 : mode == 2 ? 176 : mode == 1 ? 120 : 84);

        K = smaller(s, K);
        cuts = smaller(cuts, span + 1);
        width = 1 << w.r;
        assert(K > 0 && K <= 256 && cuts > 1 && warm <= len && span < len && radius < 255);
        Arena a{mem, 491520};
        obs = a.take<Branch>(len);
        int sum = 0, mx = -1, window = smaller(w.v, len);
        for (int i = 0; i < len; i++)
            obs[i].set(w.at(i, q));
        for (int i = 0; i < len + window - 1; i++) {
            sum += obs[i % len].mag;
            if (i >= window)
                sum -= obs[i - window].mag;
            if (i >= window - 1 && sum > mx) {
                mx = sum;
                cut = (i + 1 - window / 2 + len - span / 2) % len;
            }
        }
        auto sym = a.take<u8>(s / 2);
        for (int j = 0; j < s / 2; j++)
            sym[j] = w.lut(j);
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

        g.high = smaller(radius, bounded_max(46, predicted - 9 * (density - bucket) / bucket));
        int tr = ((len + block - 1) / block) * s;
        if (tiled) {
            a.size -= 16 * s;
            temp = mem + a.size;
            tile = temp + 12 * s;
        }
        planes = mem + a.size - tr;
        a.size -= tr;
        if (!build(a, goal))
            return false;
        list = a.take<Candidate>(cap);
        path = a.take<Frame>(len);
        if (g.ne * 64 + 63 > a.size - a.used) {
            int old = g.ne;
            g.shrink((a.size - a.used - 63) / 64, 0);
            for (int j = 0; j < g.nr; j++) {
                auto &id = g.roots[j].path.id;
                assert(id < old);
                id = g.remap[id];
            }
        }
        dp = a.take<u8>(64 * g.ne);
        prepare();
        int work = budget[mode], lo = 0, hi = smaller(g.high, 52);
        for (;;) {
            int next = g.high + 1;
            if (!select(work, lo, hi, next))
                return false;
            if (replay())
                return true;
            if (check.st.limit || next > g.high || count == cap || check.st.calls >= cap || hi == g.high)
                return false;
            count = 0;
            lo = next;
            hi = g.high;
        }
    }
};

// Full trellis in both directions. Keep the strongest joint states at
// boundaries V ticks apart. Between two such states the path is unique:
// the destination register spells out all V intervening input bits.
// Replay these edges on the original observations and build a bounded
// multi-parent event graph. Only this retained graph is searched exactly.
struct Small {
    Small(const Compact &a, Check &b, const i8 *c, u8 *d) : w(a), ck(b), q(c), mem(d) {}
    const Compact &w;
    Check &ck;
    const i8 *q;
    u8 *mem;
    static constexpr int capacity = 19456, F = 4;
    // First active bytes of the caller-supplied arena. Includes traceback and DP.
    int bytes = capacity;
    int cut = 0, groups, B, K, width, charge[32], roots[32];
    struct Edge {
        u8 next, gap;
    };
    struct Frame {
        u8 x, e, need, rem;
    };
    u16 *state;
    u8 *sy, *dp;
    Edge *edges;
    Frame *path;
    CONTROL int index(int j) const {
        j += cut;
        return j >= w.t ? j - w.t : j;
    }
    CONTROL int start(int g) const { return g ? w.t - (groups - g) * w.v : 0; }
    // Additional slots for the highest-ranked joint state, funded by
    // dropping two edges per state at the bottom of the layer.
    CONTROL int offset2(int i, int a) const { return i * F + (a ? smaller(2 * (B - a), 2 * (B / 2)) : 0); }
    CONTROL int offset(int i) const { return offset2(i, i % B); }
    CONTROL int degree(int i) const { return offset(i + 1) - offset(i); }
    CONTROL int size(int g) const { return g == 0 || g == groups ? K : B; }

    template <bool back> void advance(u8 *&x, u8 *&y, int a, int b) {
        for (int i = a; i < b; i++) {
            int j = back ? b - 1 - (i - a) : i;
            byte_step<back, false, true>(w, w.at(index(j), q), x, y);
            swap_values(x, y);
        }
    }
    void pins(u8 *a, bool back) {
        __builtin_memset(a, 255, w.s);
        int ma = 0;
        for (int i = 0; i < K; i++)
            ma = bounded_max(ma, back ? charge[i] : -charge[i]);
        for (int i = 0; i < K; i++)
            a[roots[i]] = ma + (back ? -charge[i] : charge[i]);
    }
    // Keep a sorted prefix with deterministic state-index tie order.
    __attribute__((noinline)) void joint(int g, const u8 *a, const u8 *b) {
        auto dst = state + B * g;
        int count = 0, n = size(g);
        auto cost = mem + 4 * w.s;
        auto put = [&](int k, int d) {
            if (count == n && d >= cost[n - 1])
                return;
            int j = smaller(count, n - 1);
            while (j && cost[j - 1] > d) {
                cost[j] = cost[j - 1];
                dst[j] = dst[j - 1];
                j--;
            }
            cost[j] = d;
            dst[j] = k;
            if (count < n)
                ++count;
        };
#ifdef __AVX512BW__
        for (int j = 0; j < w.s; j += 64) {
            auto sum = _mm512_adds_epu8(_mm512_load_si512(a + j), _mm512_load_si512(b + j));
            u64 todo = count == n ? _mm512_cmplt_epu8_mask(sum, _mm512_set1_epi8(cost[n - 1])) : ~0ull;
            while (todo) {
                int k = j + first_set64(todo);
                todo &= todo - 1;
                put(k, smaller(255, a[k] + b[k]));
            }
        }
#else
        for (int k = 0; k < w.s; k++)
            put(k, smaller(255, a[k] + b[k]));
#endif
    }
    __attribute__((noinline)) void screen() {
        auto a = mem, b = a + w.s, y = b + w.s, cp = y + w.s;
        int sum = 0, mx = -1, window0 = 48;
        for (int j = 0; j < w.t + window0 - 1; j++) {
            sum += w.at(j % w.t, q).mag;
            if (j >= window0)
                sum -= w.at(j - window0, q).mag;
            if (j >= window0 - 1 && sum > mx) {
                mx = sum;
                cut = (j + 1 - window0 / 2) % w.t;
            }
        }
        int window = smaller(150, w.t);
        __builtin_memset(a, 0, w.s);
        __builtin_memset(b, 0, w.s);
        advance<false>(a, y, w.t - window, w.t);
        advance<true>(b, y, 0, window);
        joint(0, a, b);
        ck.st.cut = cut;
        ck.st.K = K;
        for (int j = 0; j < K; j++) {
            int x = roots[j] = state[groups * B + j] = state[j];
            charge[j] = (a[x] - b[x]) / 2;
        }
        pins(b, true);
        int stride = 2;
        while (stride * stride < groups)
            stride++;
        for (int top = groups; top > 1;) {
            int first = bounded_max(1, top - stride);
            pins(cp, false);
            advance<false>(cp, y, 0, start(first));
            for (int j = top - 1; j >= first; j--) {
                if (j != first) {
                    __builtin_memcpy(a, cp, w.s);
                    advance<false>(a, y, start(first), start(j));
                }
                advance<true>(b, y, start(j), start(j + 1));
                joint(j, j == first ? cp : a, b);
            }
            top = first;
        }
    }
    __attribute__((noinline)) static void edge_cost(const u16 *tr, const i16 *weights, u64 left, i16 *dst) {
#ifdef __AVX512BW__
        for (int j = 0; j < 64; j += 32) {
            Z a = _mm512_xor_si512(_mm512_load_si512(tr + j), bcast(left & 65535));
            Z b = _mm512_xor_si512(_mm512_load_si512(tr + 64 + j), bcast(left >> 16));
            Z z = _mm512_setzero_si512();
#pragma GCC unroll 6
            for (int h = 0; h < 6; h++) {
                Z row = _mm512_broadcast_i64x4(_mm256_load_si256((const __m256i *)(weights + 16 * h)));
                Z keys = _mm512_srli_epi16(h < 4 ? a : b, 4 * (h % 4));
                z = add(z, _mm512_permutexvar_epi16(keys, row));
            }
            st(dst + j, z);
        }
#else
        for (int j = 0; j < 64; j++) {
            u64 bits = left ^ tr[j] ^ (u64(tr[64 + j]) << 16);
            int z = 0;
            for (int h = 0; h < 6; h++, bits >>= 4)
                z += weights[h * 16 + (bits & 15)];
            dst[j] = z;
        }
#endif
    }
    // Delta code each retained edge against the best open suffix. Unmatched
    // end registers are rejected at a leaf. Their costs can only relax a bound.
    __attribute__((noinline)) CONTROL void build() {
        Arena t{mem + ((2 * (groups + 1) * B + 63) & ~63), bytes - ((2 * (groups + 1) * B + 63) & ~63)};
        int n = (groups + 1) * B;
        sy = t.take<u8>(n);
        edges = t.take<Edge>(n * F);
        path = t.take<Frame>(groups);
        Arena saved = t;
        auto weights = t.take<i16>(12 * 16);
        auto label = t.take<u64>(B);
        auto next = t.take<int>(B), cur = t.take<int>(B);

        auto tr = t.take<u16>(2 * 64);
        auto scratch = t.take<i16>(64);
        for (int j = 0; j < K; j++)
            next[j] = -charge[j];

        __builtin_memset(edges, 255, n * F * sizeof(Edge));
        for (int g = groups - 1; g >= 0; g--) {
            int a = start(g), b = start(g + 1), d = b - a, nb = (d * w.m + 3) / 4;
            auto x = state + g * B, z = x + B;
            for (int j = 0; j < size(g + 1); j++) {
                label[j] = 0;
                sy[(g + 1) * B + j] = 0;
            }
            std::fill_n(weights, 192, 0);
            for (int i = b - 1; i >= a; i--) {
                int p = index(i);
                auto l = w.at(p, q);
                for (int j = 0; j < size(g + 1); j++) {
                    int reg = (z[j] & ((1 << d) - 1)) >> (b - 1 - i);
                    label[j] |= u64(w.symbol(reg)) << ((i - a) * w.m);
                    if (reg & 1)
                        sy[(g + 1) * B + j] ^= w.column(p);
                }

                for (int h = 0; h < w.m; h++) {
                    int bit = (i - a) * w.m + h, v = l.ll[h];
                    auto row = weights + (bit >> 2) * 16;
                    for (int j = 0; j < 16; j++)
                        row[j] += bounded_max(0, (j >> (bit & 3) & 1) ? v : -v);
                }
            }
            if (w.m == 2) {
                __builtin_memset(tr, 0, 256);
                for (int j = 0; j < size(g + 1); j++) {
                    tr[j] = label[j];
                    tr[64 + j] = label[j] >> 16;
                }
            }
            for (int i = 0; i < size(g); i++) {
                u64 left = 0;
                for (int h = 0; h < d; h++)
                    left |= u64(w.symbol(x[i] << (h + 1))) << (h * w.m);
                if (w.m == 2)
                    edge_cost(tr, weights, left, scratch);
                int score[68], id[68];
                int count = 0, f = degree(g * B + i);
                for (int j = 0; j < size(g + 1); j++) {
                    if (((x[i] << d) & w.mask) != (z[j] & ~((1 << d) - 1)))
                        continue;
                    int val = next[j];
                    if (val >= 1000000)
                        continue;
                    if (w.m == 2)
                        val += scratch[j];
                    else {
                        u64 bits = left ^ label[j];
                        for (int h = 0; h < nb; h++, bits >>= 4)
                            val += weights[h * 16 + (bits & 15)];
                    }
                    if (count == f && val >= score[f - 1])
                        continue;
                    int h = smaller(count, f - 1);
                    while (h && score[h - 1] > val) {
                        score[h] = score[h - 1];
                        id[h] = id[h - 1];
                        --h;
                    }
                    score[h] = val;
                    id[h] = j;
                    if (count < f)
                        count++;
                }
                cur[i] = count ? score[0] : 1000000;
                for (int h = 0; h < count; h++) {
                    int gap = score[h] - score[0];
                    if (gap >= 255)
                        break;
                    edges[offset(g * B + i) + h] = {u8(id[h]), u8(gap)};
                    ck.st.nev++;
                }
            }
            swap_values(next, cur);
        }
        for (int j = 0; j < K; j++)
            charge[j] += next[j];
        dp = saved.take<u8>(width * n);
        answers = saved.take<u8>(64 * (groups + 1));
        __builtin_memset(dp, 255, width * n);
        for (int j = 0; j < K; j++)
            dp[(groups * B + j) * width] = 0;
        for (int i = groups * B - 1; i >= 0; i--) {
            auto row = dp + i * width;
            for (int h = 0; h < degree(i); h++) {
                auto e = edges[offset(i) + h];
                if (e.next == 255)
                    break;
                int id = (i / B + 1) * B + e.next;
                auto child = dp + id * width;
                for (int j = 0; j < width; j++)
                    row[j] = smaller<int>(row[j], e.gap + child[j ^ (sy[id] & (width - 1))]);
            }
        }
    }
    u8 *answers;
    CONTROL bool issue(int root, int d) {
        u8 msg[N / 8] = {};
        for (int g = 0; g < groups; g++) {
            int y = state[(g + 1) * B + (g + 1 == groups ? root : path[g + 1].x)];
            for (int i = start(g); i < start(g + 1); i++) {
                int j = index(i);
                if (j < w.k)
                    msg[j >> 3] |= ((y >> (start(g + 1) - 1 - i)) & 1) << (j & 7);
            }
        }
        return ck.verify(msg, d);
    }
    CONTROL bool run(int high, int work) {
        groups = (w.t + w.v - 1) / w.v;
        width = smaller(4, 1 << w.r);
        B = smaller(60,
                    (bytes - 576 - 4 * groups - 64 * (groups + 1)) / ((groups + 1) * (3 + 2 * F + width)));
        B = smaller(B, (bytes - 2560 - 4 * groups) / ((groups + 1) * (3 + 2 * F)));
        B = smaller(B, (bytes - 4 * w.s - 128) / (2 * (groups + 1)));
        assert(B > 0 && w.r <= 4);
        K = smaller(24, B);
        state = (u16 *)(mem + 4 * w.s + 128);
        int len = 2 * (groups + 1) * B;
        assert(4 * w.s + 128 + len <= bytes);
        screen();
        __builtin_memmove(mem, state, len);
        state = (u16 *)mem;
        build();
        int base = minimum_cost(charge, K);
        ck.st.examined = high;
        for (int lo = 0; lo <= high; lo += 32) {
            int top = smaller(lo + 31, high), end = top, used = 0;
            u8 order[64];
            const int stride = groups + 1;
            for (int r = 0; r < K && work > 0; r++) {
                int rem = base + top - charge[r];
                if (rem < dp[r * width])
                    continue;
                path[0] = {u8(r), 0, 0, u8(rem)};
                for (int g = 0; g >= 0;) {
                    if (--work < 0) {
                        ck.st.limit++;
                        break;
                    }
                    auto &f = path[g];
                    if (f.e ==
                        offset2(g * B + f.x + 1, (f.x + 1 == B ? 0 : f.x + 1)) - offset2(g * B + f.x, f.x)) {
                        --g;
                        continue;
                    }
                    auto e = edges[offset2(g * B + f.x, f.x) + f.e++];
                    int left = int(f.rem) - e.gap;
                    if (e.next == 255 || top - left > end) {
                        --g;
                        continue;
                    }
                    int id = (g + 1) * B + e.next, need = f.need ^ sy[id];
                    if (top - left + dp[id * width + (need & (width - 1))] > end)
                        continue;
                    if (g + 1 == groups) {
                        int d = top - left;
                        if (e.next == r && d >= lo && !need) {
                            int slot = used == 64 ? order[63] : used++;
                            auto dst = answers + slot * stride;
                            dst[0] = d;
                            for (int l = 0; l < groups; l++)
                                dst[l + 1] = path[l].x;
                            int h = used - 1;
                            while (h && answers[order[h - 1] * stride] > d) {
                                order[h] = order[h - 1];
                                h--;
                            }
                            order[h] = slot;
                            if (used == 64)
                                end = answers[order[63] * stride] - 1;
                        }
                    } else
                        path[++g] = {e.next, 0, u8(need), u8(left)};
                }
            }
            for (int i = 0; i < used; i++) {
                auto p = answers + order[i] * stride;
                for (int h = 0; h < groups; h++)
                    path[h].x = p[h + 1];
                if (issue(p[1], p[0]))
                    return true;
                if (ck.st.calls >= 64)
                    return false;
            }
            if (work <= 0 || used == 64)
                return false;
        }
        return false;
    }
};

// Parity-check OSD. Each coordinate is represented by one 32-bit column.
// Differential impulse response y1/y0 supplies all parity rows by rotation.
struct Osd {
    u32 H[N], basis[32], coeff[32], value[4][256];
    u16 order[N], freepos[N], pivot[32], counts[130];
    u8 hard[N], imp[N];
    struct Item {
        int d;
        u32 mask;
        int a, b, c, e;
    };
    Item list[64];
    int used, limit;
    void put(Item x) {
        if (used == limit && list[used - 1].d <= x.d)
            return;
        int j = used < limit ? used++ : limit - 1;
        while (j && list[j - 1].d > x.d) {
            list[j] = list[j - 1];
            j--;
        }
        list[j] = x;
    }
    __attribute__((noinline)) bool run(const Compact &w, Check &ck, const i8 *q, int effort) {
        int n = w.n, k = w.k, d = n - k;
        assert(!w.r && d <= 32 && w.anchor);
        limit = effort == 0 ? 8 : effort == 1 ? 24 : 64;
        used = 0;
        int x = w.seam[w.location[0] >> 4];
        for (int i = 0; i < k; i++) {
            x = (x & 4095) * 2;
            x += parity(x & w.g[0]) ^ (i == 0);
            imp[i] = parity(x & w.g[1]);
        }
        int z = 0;
        __builtin_memset(H, 0, sizeof H);
        for (int j = 0; j < k; j++)
            if ((w.location[j] & 15) == 3) {
                u32 m = 1u << z++;
                H[w.next(w.location[j] >> 4)] = m;
                for (int i = 0; i < k; i++)
                    H[w.location[i] >> 4] |= m & -u32(imp[j < i ? j + k - i : j - i]);
            }
        assert(z == d);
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
        u32 sy = 0;
        for (int i = 0; i < n; i++) {
            int p = order[i];
            u32 a = H[p], b = 0;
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
            if (!a)
                freepos[f++] = p;
            H[p] = b;
            sy ^= b & -u32(hard[p]);
        }
        assert(r == d && f == k);
        for (int h = 0; h < 4; h++) {
            value[h][0] = 0;
            for (int i = 1; i < 256; i++) {
                int l = 8 * h + first_set32(i);
                value[h][i] = value[h][i & (i - 1)] + (l < d ? std::abs(q[pivot[l]]) : 0);
            }
        }
        auto add = [&](int base, u32 s, int a = -1, int b = -1, int c = -1, int e = -1) {
            int cost = base + value[0][s & 255] + value[1][s >> 8 & 255] + value[2][s >> 16 & 255] +
                       value[3][s >> 24];
            put({cost, s, a, b, c, e});
        };
        add(0, sy);
        int width = smaller(k, effort == 0   ? 12
                               : effort == 1 ? 20
                               : effort == 2 ? 28
                               : effort == 3 ? 96
                                             : 44);
        int quartic = effort == 3 ? 42 : 22;

        auto cut = [&](int cost) { return used == limit && cost >= list[used - 1].d; };
        for (int i = 0; i < k; i++) {
            int a = freepos[i], u = std::abs(q[a]);
            if (cut(u))
                break;
            add(u, sy ^ H[a], a);
            for (int j = i + 1; j < width; j++) {
                int b = freepos[j], v = u + std::abs(q[b]);
                if (cut(v))
                    break;
                add(v, sy ^ H[a] ^ H[b], a, b);
                if (effort < 1)
                    continue;
                for (int l = j + 1; l < width; l++) {
                    int c = freepos[l], cost = v + std::abs(q[c]);
                    if (cut(cost))
                        break;
                    add(cost, sy ^ H[a] ^ H[b] ^ H[c], a, b, c);
                    if (effort < 3)
                        continue;
                    for (int h = l + 1; h < smaller(width, quartic); h++) {
                        int e = freepos[h], cost4 = cost + std::abs(q[e]);
                        if (cut(cost4))
                            break;
                        add(cost4, sy ^ H[a] ^ H[b] ^ H[c] ^ H[e], a, b, c, e);
                    }
                }
            }
        }
        for (int j = 0; j < used && ck.st.calls < limit; j++) {
            auto a = list[j];
            auto toggle = [&]() {
                for (int i : {a.a, a.b, a.c, a.e})
                    if (i >= 0)
                        hard[i] ^= 1;
                for (u32 b = a.mask; b; b &= b - 1)
                    hard[pivot[first_set32(b)]] ^= 1;
            };
            toggle();
            u8 msg[N / 8];
            assert(w.inverse<true>(hard, msg));
            toggle();
            if (ck.verify(msg, a.d))
                return true;
        }
        return false;
    }
};
static_assert(sizeof(Osd) <= 19456);

#ifdef __SSSE3__

static __attribute__((noinline)) int entering(const Compact &w, const i8 *q) {
    int x = 0, i = 0;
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
    for (; i < w.n; i++)
        x ^= w.seam[i] & -int(q[i] < 0);
    return x;
}

#else
#define entering(w, q) 0
#endif

// Each leg has both endpoint taps. Invert the right half from the
// tail-biting end register, independently of the forward recurrence.
static __attribute__((noinline)) CONTROL bool two(const Compact &w, const u8 *h, u8 *msg, int x) {
#ifndef __SSSE3__
    for (int i = 0; i < w.n; i++)
        x ^= w.seam[i] & -int(h[i]);
#endif
    int y = x, bad = 0, c = 0;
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
        if ((a & 3) == 3)
            bad |= h[w.next(p)] ^ parity(x & w.g[1]);
        if ((b & 3) == 3)
            bad |= h[w.next(q)] ^ parity(y & w.g[1]);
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
        if ((a & 3) == 3)
            bad |= h[w.next(p)] ^ parity(x & w.g[1]);
        c ^= w.col[half] & -(x & 1);
        msg[half / 8] |= (x & 1) << (half % 8);
    }
    if (w.k % 8)
        msg[w.k / 8] &= (1 << (w.k % 8)) - 1;
    return !(bad | c | ((x & w.mask) ^ y));
}

static __attribute__((noinline)) bool greedy(const Compact &w, Check &ck, const i8 *q) {
    u8 hard[N], msg[N / 8];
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
    return (w.m == 2 ? two(w, hard, msg, entering(w, q)) : w.inverse<true>(hard, msg)) &&
           ck.verify(msg, 0, true);
}
static __attribute__((noinline)) CONTROL bool wide(const Compact &w, Check &check, const i8 *q, u8 *mem,
                                                   int e) {
    Engine eng{w, check, q, mem};
    return eng.run(e);
}
namespace compact {

// The signed kernels store metric m as m-128. Adding a nonnegative
// branch uses a saturating subtraction of its negated cost. The maximum
// byte is a permanent infinity, also during normalization.
#if defined(__ARM_NEON) || defined(__wasm_simd128__)
constexpr int signbit8 = 128;
#else
constexpr int signbit8 = 0;
#endif
inline int metric(u8 a) {
    return a ^ signbit8;
}
struct alignas(16) Branch {
    u8 tab[16];
    int mag;
    void set(const Obs &o) {
        // Keep the complementary costs summing to mag even on hard inputs.
        mag = smaller(o.mag, 127);
        int c[16];
        c[0] = o.cost(0);
        for (int b = 1; b < 16; b *= 2)
            for (int i = 0; i < b; i++)
                c[i + b] = c[i] + o.ll[first_set32(b)];
        for (int i = 0; i < 16; i++) {
            int v = o.mag <= 127 ? c[i] : (c[i] * 127 + o.mag / 2) / o.mag;
            tab[i] = signbit8 ? -v : v;
        }
    }
};
struct alignas(64) Row {
    int h;
    const u8 *sym, *hi;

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
    Z a = _mm512_unpacklo_epi8(u, v), b = _mm512_unpackhi_epi8(u, v);
    _mm512_store_si512(dst, _mm512_permutex2var_epi64(a, _mm512_set_epi64(11, 10, 3, 2, 9, 8, 1, 0), b));
    _mm512_store_si512(dst + 64,
                       _mm512_permutex2var_epi64(a, _mm512_set_epi64(15, 14, 7, 6, 13, 12, 5, 4), b));
}
#elif defined(__AVX2__)
inline __m256i load32(const void *p) {
    return _mm256_load_si256((const __m256i *)p);
}
inline void store32(void *p, __m256i a) {
    _mm256_store_si256((__m256i *)p, a);
}
#endif
// No scalar fork processing inside the SIMD loop. Write a compact mask,
// then visit set bits in canonical state order after the row is complete.
template <bool back, bool emit = false>
__attribute__((noinline)) void sweep(const Row &t, const Branch &o, const u8 *__restrict a,
                                     u8 *__restrict z) {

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
            auto x = wasm_i8x16_swizzle(
                     tab, wasm_v128_xor(wasm_v128_load(sym + (j & 63)), wasm_i8x16_splat(t.hi[j / 64]))),
                 y = wasm_i8x16_sub(mag, x);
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
// Renormalize after a fixed number of rows. Keep saturated states dead.
__attribute__((noinline)) inline int normalize(u8 *a, int n) {
#ifdef __AVX512BW__
    Z m = _mm512_set1_epi8(-1);
    for (int i = 0; i < n; i += 64)
        m = _mm512_min_epu8(m, _mm512_load_si512(a + i));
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
    auto m = vdupq_n_s8(127);
    for (int i = 0; i < n; i += 16)
        m = vminq_s8(m, vld1q_s8((i8 *)a + i));
    int off = 128 + vminvq_s8(m);
    if (off)
        for (int i = 0; i < n; i += 16) {
            auto x = vld1q_s8((i8 *)a + i);
            vst1q_s8((i8 *)a + i, vbslq_s8(vceqq_s8(x, vdupq_n_s8(127)), x, vsubq_s8(x, vdupq_n_s8(off))));
        }
#elif defined(__wasm_simd128__)
    auto m = wasm_i8x16_splat(127);
    for (int i = 0; i < n; i += 16)
        m = wasm_i8x16_min(m, wasm_v128_load(a + i));
    m = wasm_i8x16_min(m, wasm_i64x2_shuffle(m, m, 1, 0));
    m = wasm_i8x16_min(m, wasm_i32x4_shuffle(m, m, 1, 0, 3, 2));
    m = wasm_i8x16_min(m, wasm_i16x8_shuffle(m, m, 1, 0, 3, 2, 5, 4, 7, 6));
    int off = 128 + smaller<int>(wasm_i8x16_extract_lane(m, 0), wasm_i8x16_extract_lane(m, 1));
    if (off)
        for (int i = 0; i < n; i += 16) {
            auto x = wasm_v128_load(a + i);
            wasm_v128_store(a + i, wasm_v128_bitselect(x, wasm_i8x16_sub(x, wasm_i8x16_splat(off)),
                                                       wasm_i8x16_eq(x, wasm_i8x16_splat(127))));
        }
#elif defined(__SSSE3__)
    auto m = _mm_set1_epi8(-1);
    for (int j = 0; j < n; j += 16)
        m = _mm_min_epu8(m, _mm_load_si128((__m128i *)(a + j)));
    auto l = _mm_min_epu8(_mm_and_si128(m, _mm_set1_epi16(255)), _mm_srli_epi16(m, 8));
    int off = _mm_extract_epi16(_mm_minpos_epu16(l), 0);
    if (off)
        for (int j = 0; j < n; j += 16) {
            auto u = _mm_load_si128((__m128i *)(a + j));
            auto shift = _mm_andnot_si128(_mm_cmpeq_epi8(u, _mm_set1_epi8(-1)), _mm_set1_epi8(off));
            _mm_store_si128((__m128i *)(a + j), _mm_sub_epi8(u, shift));
        }
#else
    int off = 255;
    for (int i = 0; i < n; i++)
        off = smaller(off, int(a[i]));
    if (off)
        for (int i = 0; i < n; i++)
            if (a[i] != 255)
                a[i] -= off;
#endif
    return off;
}

// Bidirectional midpoint splitting. Every sweep updates every register.
// A compact cut retains both directed prices, allowing either child to

struct Solver {
    const Compact &w;
    Check &ck;
    const i8 *q;
    u8 *mem;
    static constexpr int MaxL = 66, Width = 256, Top = 96, Bytes = 24192, Inf = 1000000;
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
    int index(int i) const {
        int a = i + cut;
        return a >= w.t ? a - w.t : a;
    }
    int tick(int g) const { return g * w.t / layers; }
    template <bool back> __attribute__((noinline)) CONTROL void sweep(u8 *&x, u8 *&tmp, int a, int z) {
        for (int i = a; i < z; i++) {
            int t = index(back ? z - 1 - (i - a) : i);
            Branch o;
            o.set(w.at(t, q));
            compact::sweep<back>(kernel, o, x, tmp);
            swap_values(x, tmp);
            if (((i - a) & 7) == 7)
                normalize(x, w.s);
        }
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
                                                 int cap) {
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
            for (int i = 0; i < n; i += 64) {
#ifdef __wasm_simd128__
                u64 mask = 0;
                auto bias = wasm_i8x16_splat(-128);
                for (int k = 0; k < 64; k += 16) {
                    auto s = wasm_u8x16_add_sat(wasm_v128_xor(wasm_v128_load(a + i + k), bias),
                                                wasm_v128_xor(wasm_v128_load(b + i + k), bias));
                    mask |= u64(wasm_i8x16_bitmask(wasm_u8x16_le(s, wasm_i8x16_splat(bound)))) << k;
                }
#else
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
            int count = extract(a, b, w.s, base + gap, mark + used, room);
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
        int low = 511, total = 0;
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
    __attribute__((noinline)) void split(int wrap, int tries, int starts) {
        auto x = mem, y = x + w.s, tmp = y;
        int best = Inf;
        int span = smaller(w.t - 1, 2 * wrap);
        int start = (anchor() + w.t - span / 2) % w.t;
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
    __attribute__((noinline)) bool enumerate(Lists &l) {
        auto path = l.path;
        int base = minimum_cost(cost, K);
        if (base >= Inf - 255)
            return false;
        for (int low = 0; low <= high; low += 32) {
            int top = smaller(high, low + 31), stop = top, n = 0;
            int cap = list - ck.st.calls;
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
                if (ck.verify(((u8 *)(&l + 1) + p * ((w.k + 7) / 8)), l.dist[p]))
                    return true;
            }
            if (n == cap || budget <= 0)
                break;
        }
        return false;
    }
    __attribute__((noinline)) bool run(int e) {
        int starts = 8, wrap = smaller(w.t / 2, 84), tries = smaller(12, 22300 / w.s - 2);
        kernel.h = w.s / 2;
        kernel.sym = w.sym;
        kernel.hi = w.hi;
        list = e == 0 ? 8 : e == 1 ? 16 : e == 2 ? 32 : 64;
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
        if (e < 3) {
            wrap = bounded_max(4, e * w.t / 4);
            high = e == 0 ? 42 : e == 1 ? 50 : 60;
            beam = e == 0 ? 14 : e == 1 ? 32 : 64;
            starts = smaller(beam, 16);
            budget = e == 0 ? 1200 : e == 1 ? 3000 : 8000;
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
        split(wrap, tries, starts);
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
        capacity = (temp - (u8 *)arc) / sizeof(Event);
        assert(capacity + K < 4096 && row[0].n > 0 && row[0].n <= Top);
        __builtin_memcpy(temp, bias, K * sizeof(int));
        if (!graph(*(Temp *)temp))
            return false;
        return enumerate(*(Lists *)temp);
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
    int s = w.s, len = w.t, cut = 0, K = smaller(256, smaller(s, 24 * (4096 / s)));
    int density = 0, high, ne, dropped = 0;
    Row row{};
    u16 *rank, *offset, *ends, *hist;
    u8 *charge, *terminal, *planes, *sites;
    u32 *events;
    static bool fits(const Compact &w) {
        int k = smaller(256, smaller(w.s, 24 * (4096 / w.s)));
        // Common storage plus the bounded_max of the collection and linking peaks.
        int common = 2 * k + 2 * ((w.t + 32) & ~31) + ((w.t + 7) / 8) * w.s;
        return !w.r && w.s <= 512 && w.t <= 128 &&
               common + bounded_max(3 * (4096 - k) + 13 * w.s + 320 + 2 * ((w.t + 32) & ~31) + k,
                                    4 * (4096 - k) + bounded_max(4 * w.s, 1856) + 3 * k) <=
                   24192;
    }
    int index(int i) const { return (i + cut) % len; }
    __attribute__((noinline)) CONTROL void get(Branch &b, int i) const { b.set(w.at(index(i), q)); }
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
            if ((i & 7) == 7 && normalize(x, s) == 255)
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
            if (!(i & 7) && normalize(x, s) == 255)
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
            int off = (i & 7) == 7 ? normalize(x, s) : 0;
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
                if (!(i & 7) && i)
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
    __attribute__((noinline)) CONTROL bool search(Search &z) {
        int count = 0, work = 160000;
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
                            int slot = count < 64 ? count++ : z.order[63];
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
                            if (count == 64)
                                end = z.c[z.order[63]].d - 1;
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
                if (check.st.calls == 64)
                    return false;
            }
            if (work < 0 || count == 64)
                return false;
            count = 0;
        }
        return false;
    }
    __attribute__((noinline)) bool run() {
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
        return search(*(Search *)(mem + a.used));
    }
};

} // namespace compact
static __attribute__((noinline)) CONTROL bool low(const Compact &w, Check &check, const i8 *q, u8 *mem) {
    if (w.n <= 512) {
        if (compact::Direct::fits(w))
            return compact::Direct{w, check, q, mem}.run();
        return compact::Solver{w, check, q, mem}.run(LOW_RAM_32K);
    }
    Small decoder(w, check, q, mem);
    return decoder.run(126, 150000);
}
static __attribute__((noinline)) bool tiny(const Compact &w, Check &ck, const i8 *q, u8 *mem, int e) {
    struct Score {
        int d, word;
    };
    auto list = (Score *)mem;
    int count = 0, cap = e == 0 ? 8 : e == 1 ? 24 : 64;
    for (int i = 0; i < (1 << w.k); i++) {
        u8 msg[2] = {u8(i), u8(i >> 8)}, cw[N / 8];
        w.encode(msg, cw);
        int d = 0;
        for (int j = 0; j < w.n; j++)
            d += bounded_max(0, bit(cw, j) ? int(q[j]) : -int(q[j]));
        if (count == cap && list[count - 1].d <= d)
            continue;
        int j = count == cap ? cap - 1 : count++;
        while (j && list[j - 1].d > d) {
            list[j] = list[j - 1];
            --j;
        }
        list[j] = {d, i};
    }
    for (int j = 0; j < count && ck.st.calls < cap; j++) {
        int x = list[j].word;
        u8 msg[2] = {u8(x), u8(x >> 8)};
        if (ck.verify(msg, list[j].d))
            return true;
    }
    return false;
}
CONTROL bool decode(const Compact &w, const i8 *q, int e, u8 *mem, Judge judge, void *ctx, u8 *out) {
    assert(e >= 0 && e <= 5 && judge && q && out &&
           (e == 5 || (mem && !(reinterpret_cast<uintptr_t>(mem) & 63))));
    Stats st{};
    Check ck{w.k, judge, ctx, st, out};
    if (greedy(w, ck, q))
        return true;
    if (e == GREEDY_ONLY)
        return false;
    if (w.k <= 12)
        return tiny(w, ck, q, mem, e);
    if (w.n - w.k <= tight && !w.r)
        return reinterpret_cast<Osd *>(mem)->run(w, ck, q, e);
    if (e == LOW_RAM_32K)
        return low(w, ck, q, mem);
    return wide(w, ck, q, mem, e);
}

} // namespace tbcc
#undef entering
#undef CONTROL
#pragma GCC diagnostic pop
