// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
namespace trellis {

constexpr int signbit8 = 0;
inline int metric(u8 a) noexcept { return a ^ signbit8; }


constexpr int legs_max = BOBCAT_MAX_BLOCK > 640 ? 8 : 4;
struct Obs {
    i16 ll[legs_max];
    int mag;
};
struct alignas(16) Branch {
    u8 tab[1 << 4], upper[16];
    int mag;
    __attribute__((noinline)) void set(const Obs &o) noexcept {
        mag = 0;
        for (int part = 0; part < legs_max/4; ++part) {
            u8 *p = part ? upper : tab;
            int zero = 0, weights[4];
            for (int i=0;i<4;++i) {
                int x = o.ll[part*4+i];
                int a = iabs(x);
                int m = o.mag <= 127 ? a : (a*122 + o.mag/2)/o.mag;
                weights[i] = x < 0 ? -m : m;
                if (x < 0) zero += m;
                mag += m;
            }
            p[0] = u8(zero);
            for(int j=0;j<4;++j)
                for(int i=0;i<(1<<j);++i)
                    p[i+(1<<j)] = u8(p[i] + (weights[j]));
        }
    }
    int cost(int label) const {
        int x = tab[label & 15];
        if constexpr (legs_max == 8) x += upper[label >> 4];
        return u8(x);
    }
};
struct Arena {
    u8 *base;
    int size, used = 0;
    template <class T> T *take(int count) noexcept {
        used = (used + 63) & ~63;
        if (used + int(sizeof(T)) * count > size) __builtin_trap();
        auto *p = reinterpret_cast<T *>(base + used);
        used += int(sizeof(T)) * count;
        return p;
    }
};

struct Event {
    u16 a, b, tick;
    u8 change, gap, base;
};
struct Root {
    u16 id;
    u8 crc;
    int d, ordinal;
};

struct Graph {
    Event *e;
    Root *roots;
    int K, ne, nr = 0, high, dropped = 0;
    u16 hist[256]{};
    u16 *l, *r, *remap;

    static inline int get(const u16 *p, int j, [[maybe_unused]] int s) noexcept {
#if defined(__wasm_simd128__) || defined(__AVX512BW__) || defined(__ARM_NEON)
        auto *a = reinterpret_cast<const u8 *>(p);
        return int(a[j]) + 256 * int(a[j + s]);
#else
        return int(p[j]);
#endif
    }
    static inline void set(u16 *p, int j, int x, [[maybe_unused]] int s) noexcept {
#if defined(__wasm_simd128__) || defined(__AVX512BW__) || defined(__ARM_NEON)
        auto *a = reinterpret_cast<u8 *>(p);
        a[j] = u8(x);
        a[j + s] = u8(x >> 8);
#else
        p[j] = u16(x);
#endif
    }
    void trim(int target, int ceiling) noexcept {
        while (high >= 0 && (ne - dropped > target || high > ceiling)) {
            dropped += hist[high];
            hist[high--] = 0;
        }
    }
    __attribute__((noinline)) void shrink(int target, int states) noexcept {
        trim(target, high);
        dropped = 0;
        int last = K;
        for (int i = 0; i < K; ++i) remap[i] = u16(i);
        for (int i = K; i < ne; ++i) {
            Event t = e[i];
            t.a = remap[t.a];
            remap[i] = t.a;
            if (t.base <= high) {
                t.b = remap[t.b];
                remap[i] = u16(last);
                e[last++] = t;
            }
        }
        for (int i = 0; i < states; ++i) {
            const int v = get(l, i, states), x = v & 4095;
            set(l, i, (v & 0xf000) | (x < ne ? int(remap[x]) : 0), states);
        }
        ne = last;
    }
};

struct alignas(64) Row {
    int h;
    const u8 *sym;
    Graph *g;
    const u8 *f;
    u8 *plane;
    int col, bound;
    u64 *bits;
    u8 *alt;
};

#if defined(__AVX512BW__)
using Vec = u8 __attribute__((vector_size(64)));
inline Vec vload(const u8 *p) { Vec v; __builtin_memcpy(&v, p, 64); return v; }
inline void vput(u8 *p, Vec v) { __builtin_memcpy(p, &v, 64); }
inline Vec vsplat(int x) { return Vec{} + u8(x); }
inline Vec vsum(Vec a, Vec b) { return (Vec)_mm512_adds_epu8((__m512i)a, (__m512i)b); }
inline Vec vmin(Vec a, Vec b) { return (Vec)_mm512_min_epu8((__m512i)a, (__m512i)b); }
inline Vec vlookup(Vec t, Vec idx) { return (Vec)_mm512_shuffle_epi8((__m512i)t, (__m512i)idx); }
inline Vec vbroadcast16(const u8 *p) { return (Vec)_mm512_broadcast_i32x4(_mm_loadu_si128((const __m128i *)p)); }
inline int vleast(Vec a) {
    auto x = (__m512i)a;
    auto h = _mm256_min_epu8(_mm512_castsi512_si256(x), _mm512_extracti64x4_epi64(x, 1));
    auto v = _mm_min_epu8(_mm256_castsi256_si128(h), _mm256_extracti128_si256(h, 1));
    auto pairs = _mm_min_epu8(v, _mm_srli_epi16(v, 8));
    return _mm_extract_epi16(_mm_minpos_epu16(_mm_and_si128(pairs, _mm_set1_epi16(255))), 0);
}
inline void vzip(u8 *dst, Vec u, Vec v) {
    auto a = _mm512_unpacklo_epi8((__m512i)u, (__m512i)v);
    auto b = _mm512_unpackhi_epi8((__m512i)u, (__m512i)v);
    _mm512_storeu_si512(dst, _mm512_permutex2var_epi64(a, _mm512_set_epi64(11, 10, 3, 2, 9, 8, 1, 0), b));
    _mm512_storeu_si512(dst + 64, _mm512_permutex2var_epi64(a, _mm512_set_epi64(15, 14, 7, 6, 13, 12, 5, 4), b));
}
inline void vunzip(Vec a, Vec b, Vec &even, Vec &odd) {
    auto sh = _mm512_broadcast_i32x4(_mm_setr_epi8(0, 2, 4, 6, 8, 10, 12, 14, 1, 3, 5, 7, 9, 11, 13, 15));
    auto x = _mm512_shuffle_epi8((__m512i)a, sh);
    auto y = _mm512_shuffle_epi8((__m512i)b, sh);
    even = (Vec)_mm512_permutex2var_epi64(x, _mm512_set_epi64(14, 12, 10, 8, 6, 4, 2, 0), y);
    odd  = (Vec)_mm512_permutex2var_epi64(x, _mm512_set_epi64(15, 13, 11, 9, 7, 5, 3, 1), y);
}
#elif defined(__ARM_NEON)
using Vec = uint8x16_t;
inline Vec vload(const u8 *p) { return vld1q_u8(p); }
inline void vput(u8 *p, Vec v) { vst1q_u8(p, v); }
inline Vec vsplat(int x) { return vdupq_n_u8(u8(x)); }
inline Vec vsum(Vec a, Vec b) { return vqaddq_u8(a, b); }
inline Vec vmin(Vec a, Vec b) { return vminq_u8(a, b); }
inline Vec vlookup(Vec t, Vec idx) { return vqtbl1q_u8(t, idx); }
inline Vec vbroadcast16(const u8 *p) { return vld1q_u8(p); }
inline int vleast(Vec a) { return int(vminvq_u8(a)); }
inline u16 vmask16(Vec m) {
    // Reduce the two halves independently. The eight weights fit in a
    // call-preserved D register across the split trellis callbacks.
    const uint8x8_t w = {1, 2, 4, 8, 16, 32, 64, 128};
    auto x = vpadd_u8(vand_u8(vget_low_u8(m), w), vand_u8(vget_high_u8(m), w));
    x = vpadd_u8(x, x);
    return vget_lane_u16(vreinterpret_u16_u8(vpadd_u8(x, x)), 0);
}
#endif
static __attribute__((noinline)) int normalize(u8 *x, int n) noexcept {
#if defined(__wasm_simd128__)
    v128_t lo = wasm_i8x16_splat(-1);
    for (int i = 0; i < n; i += 16) lo = wasm_u8x16_min(lo, wasm_v128_load(x + i));
    lo = wasm_u8x16_min(lo, wasm_i64x2_shuffle(lo, lo, 1, 0));
    lo = wasm_u8x16_min(lo, wasm_i32x4_shuffle(lo, lo, 1, 0, 3, 2));
    lo = wasm_u8x16_min(lo, wasm_i16x8_shuffle(lo, lo, 1, 0, 3, 2, 5, 4, 7, 6));
    int m = smaller(int(wasm_u8x16_extract_lane(lo, 0)), int(wasm_u8x16_extract_lane(lo, 1)));
    if (m && m < 255) {
        const v128_t d = wasm_i8x16_splat(int8_t(m));
        const v128_t inf = wasm_i8x16_splat(-1);
        for (int i = 0; i < n; i += 16) {
            v128_t v = wasm_v128_load(x + i);
            v128_t keep = wasm_v128_andnot(d, wasm_i8x16_eq(v, inf));
            wasm_v128_store(x + i, wasm_i8x16_sub(v, keep));
        }
    }
    return m;
#elif defined(__AVX512BW__) || defined(__ARM_NEON)
    constexpr int width = sizeof(Vec);
    Vec low = vsplat(255);
    for (int i = 0; i < n; i += width) low = vmin(low, vload(x+i));
    int m = vleast(low);
    if (m && m < 255) {
        Vec d = vsplat(m), inf = vsplat(255);
        for (int i = 0; i < n; i += width) {
            Vec v = vload(x+i);
#if defined(__AVX512BW__)
            auto keep = _mm512_cmpneq_epi8_mask((__m512i)v, (__m512i)inf);
            vput(x+i, (Vec)_mm512_mask_sub_epi8((__m512i)v, keep, (__m512i)v, (__m512i)d));
#else
            vput(x+i, vsubq_u8(v, vbicq_u8(d, vceqq_u8(v, inf))));
#endif
        }
    }
    return m;
#else
    int m = 255;
    for (int i = 0; i < n; ++i) m = smaller(m, metric(x[i]));
    if (m && m < 255) {
        for (int i = 0; i < n; ++i)
            if (x[i] != 255) x[i] = u8(x[i] - m);
    }
    return m;
#endif
}

// The two traceback strategies share one add-compare-select butterfly.
template <bool back, bool emit = false>
__attribute__((noinline)) void sweep(const Row &t, const Branch &o, const u8 *__restrict a,
                                     u8 *__restrict z) noexcept {
    [[maybe_unused]] const u16 *links = (back && emit) ? t.g->l : nullptr;
    [[maybe_unused]] u16 *out = (back && emit) ? t.g->r : nullptr;
    const u8 *sym = t.sym;
    [[maybe_unused]] const u8 *f = t.f;
    [[maybe_unused]] u8 *plane = t.plane;
    [[maybe_unused]] u8 *alt = t.alt;
    [[maybe_unused]] u64 *bitmap = t.bits;
    [[maybe_unused]] const int col = t.col, bound = t.bound;
    const int h = t.h;

#if defined(__wasm_simd128__)
    const v128_t tab = wasm_v128_load(o.tab);
    const v128_t mag = wasm_i8x16_splat(int8_t(o.mag));
    for (int start = 0; start < h; start += 64) {
        for (int j = start; j < start + 64; j += 16) {
            v128_t l, r;
            if constexpr (back) {
                v128_t x = wasm_v128_load(a + 2 * j), y = wasm_v128_load(a + 2 * j + 16);
                l = wasm_u8x16_narrow_i16x8(wasm_v128_and(x, wasm_i16x8_splat(255)),
                                            wasm_v128_and(y, wasm_i16x8_splat(255)));
                r = wasm_u8x16_narrow_i16x8(wasm_u16x8_shr(x, 8), wasm_u16x8_shr(y, 8));
            } else {
                l = wasm_v128_load(a + j);
                r = wasm_v128_load(a + h + j);
            }
            v128_t label = wasm_v128_load(sym+j);
#if defined(__wasm_relaxed_simd__)
            v128_t x = wasm_i8x16_relaxed_swizzle(tab, label);
            if constexpr (legs_max == 8) {
                x = wasm_i8x16_add(
                    wasm_i8x16_relaxed_swizzle(tab,wasm_v128_and(label,wasm_i8x16_splat(15))),
                    wasm_i8x16_relaxed_swizzle(wasm_v128_load(o.upper),wasm_u8x16_shr(label,4)));
            }
#else
            v128_t x = wasm_i8x16_swizzle(tab, label);
            if constexpr (legs_max == 8) {
                x = wasm_i8x16_add(
                    wasm_i8x16_swizzle(tab,wasm_v128_and(label,wasm_i8x16_splat(15))),
                    wasm_i8x16_swizzle(wasm_v128_load(o.upper),wasm_u8x16_shr(label,4)));
            }
#endif
            v128_t y = wasm_i8x16_sub(mag, x);
            v128_t p = wasm_u8x16_add_sat(l, x), q = wasm_u8x16_add_sat(r, y);
            v128_t d = wasm_u8x16_add_sat(l, y), e = wasm_u8x16_add_sat(r, x);
            v128_t u = wasm_u8x16_min(p, q), v = wasm_u8x16_min(d, e);
            if constexpr (!back) {
                wasm_v128_store(z + 2 * j,
                    wasm_i8x16_shuffle(u, v, 0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23));
                wasm_v128_store(z + 2 * j + 16,
                    wasm_i8x16_shuffle(u, v, 8,24,9,25,10,26,11,27,12,28,13,29,14,30,15,31));
                if constexpr (emit) {
                    u16 bm0 = u16(wasm_i8x16_bitmask(wasm_u8x16_lt(q, p)));
                    u16 bm1 = u16(wasm_i8x16_bitmask(wasm_u8x16_lt(e, d)));
                    __builtin_memcpy(plane + j / 8, &bm0, 2);
                    __builtin_memcpy(plane + (j + h) / 8, &bm1, 2);
                }
            } else {
                wasm_v128_store(z + j, u);
                wasm_v128_store(z + h + j, v);
                if constexpr (emit) {
                    v128_t m = wasm_u8x16_lt(q, p), n = wasm_u8x16_lt(e, d);
                    auto record = [&](int k, v128_t mask, v128_t worst) {
                        u16 bm = u16(wasm_i8x16_bitmask(mask));
                        __builtin_memcpy(plane + k / 8, &bm, 2);
                        v128_t costs = wasm_u8x16_add_sat(wasm_v128_load(f + k), worst);
                        wasm_v128_store(alt + k, costs);
                        u16 fm = u16(wasm_i8x16_bitmask(wasm_u8x16_le(costs, wasm_i8x16_splat(int8_t(bound)))));
                        __builtin_memcpy(reinterpret_cast<u8 *>(bitmap) + k / 8, &fm, 2);
                    };
                    record(j, m, wasm_u8x16_max(p, q));
                    record(j + h, n, wasm_u8x16_max(d, e));
                    for (int k = 0; k < 2; ++k) {
                        const u8 *lp = reinterpret_cast<const u8 *>(links) + k * 2 * h;
                        u8 *op = reinterpret_cast<u8 *>(out) + k * 2 * h;
                        v128_t a0 = wasm_v128_load(lp + 2 * j);
                        v128_t a1 = wasm_v128_load(lp + 2 * j + 16);
                        v128_t ev = wasm_u8x16_narrow_i16x8(
                            wasm_v128_and(a0, wasm_i16x8_splat(255)),
                            wasm_v128_and(a1, wasm_i16x8_splat(255)));
                        v128_t od = wasm_u8x16_narrow_i16x8(
                            wasm_u16x8_shr(a0, 8), wasm_u16x8_shr(a1, 8));
                        if (k) od = wasm_v128_xor(od, wasm_i8x16_splat(int8_t(col << 4)));
                        wasm_v128_store(op + j, wasm_v128_bitselect(od, ev, m));
                        wasm_v128_store(op + j + h, wasm_v128_bitselect(od, ev, n));
                    }
                }
            }
        }
    }
#else
#if defined(__AVX512BW__) || defined(__ARM_NEON)
    {
#if defined(__AVX512BW__)
    Vec tab = vbroadcast16(o.tab);
    Vec hi = (legs_max==8) ? vbroadcast16(o.upper) : vsplat(0);
    Vec mag = vsplat(o.mag);

    for (int g = 0; g < h/64; ++g) {
        int j = g * 64;
        Vec l, r;
        if constexpr (back) {
            vunzip(vload(a + 2 * j), vload(a + 2 * j + 64), l, r);
        } else {
            l = vload(a + j);
            r = vload(a + h + j);
        }
        Vec idx = vload(sym+j);
        Vec x;
        if constexpr ((legs_max==8)) {
            Vec lo_idx = (Vec)_mm512_and_si512((__m512i)idx, _mm512_set1_epi8(15));
            Vec hi_idx = (Vec)_mm512_and_si512(_mm512_srli_epi16((__m512i)idx, 4), _mm512_set1_epi8(15));
            x = (Vec)_mm512_add_epi8((__m512i)vlookup(tab, lo_idx), (__m512i)vlookup(hi, hi_idx));
        } else {
            x = vlookup(tab, idx);
        }
        Vec y = (Vec)_mm512_sub_epi8((__m512i)mag, (__m512i)x);
        Vec p = vsum(l, x), q = vsum(r, y), d = vsum(l, y), e = vsum(r, x);
        Vec u = vmin(p, q), v = vmin(d, e);
        if constexpr (back) {
            vput(z + j, u);
            vput(z + h + j, v);
        } else {
            vzip(z + 2 * j, u, v);
        }
        if constexpr (emit) {
            u64 m0 = _mm512_cmplt_epu8_mask((__m512i)q, (__m512i)p);
            u64 m1 = _mm512_cmplt_epu8_mask((__m512i)e, (__m512i)d);
            __builtin_memcpy(plane + j / 8, &m0, 8);
            __builtin_memcpy(plane + (h + j) / 8, &m1, 8);
            if constexpr (back) {
                auto record = [&](int k, Vec worst) {
                    Vec cost = vsum(vload(f + k), worst);
                    vput(alt + k, cost);
                    bitmap[k / 64] = _mm512_cmple_epu8_mask((__m512i)cost, (__m512i)vsplat(bound));
                };
                record(j, (Vec)_mm512_max_epu8((__m512i)p, (__m512i)q));
                record(j+h, (Vec)_mm512_max_epu8((__m512i)d, (__m512i)e));
                for (int k = 0; k < 2; ++k) {
                    auto *lp = reinterpret_cast<const u8 *>(links) + k * 2 * h;
                    auto *op = reinterpret_cast<u8 *>(out) + k * 2 * h;
                    Vec ev, od;
                    vunzip(vload(lp + 2*j), vload(lp + 2*j + 64), ev, od);
                    if (k) od ^= vsplat(col << 4);
                    vput(op+j, (Vec)_mm512_mask_blend_epi8(m0, (__m512i)ev, (__m512i)od));
                    vput(op+j+h, (Vec)_mm512_mask_blend_epi8(m1, (__m512i)ev, (__m512i)od));
                }
            }
        }
    }
#elif defined(__ARM_NEON)
    Vec tab = vbroadcast16(o.tab);
    Vec hi = (legs_max==8) ? vbroadcast16(o.upper) : vsplat(0);
    Vec mag = vsplat(o.mag);
    Vec mask15 = vsplat(15);
    for (int g = 0; g < h/64; ++g) {

        for (int sub = 0; sub < 64; sub += 16) {
            int j = g * 64 + sub;
            Vec l, r;
            if constexpr (back) {
                Vec x0 = vload(a + 2 * j), y0 = vload(a + 2 * j + 16);
                l = vuzp1q_u8(x0, y0);
                r = vuzp2q_u8(x0, y0);
            } else {
                l = vload(a + j);
                r = vload(a + h + j);
            }
            Vec idx = vload(sym+j);
            Vec x;
            if constexpr ((legs_max==8)) {
                x = vaddq_u8(vlookup(tab, vandq_u8(idx, mask15)), vlookup(hi, vshrq_n_u8(idx, 4)));
            } else {
                x = vlookup(tab, idx);
            }
            Vec y = vsubq_u8(mag, x);
            Vec p = vsum(l, x), q = vsum(r, y), d = vsum(l, y), e = vsum(r, x);
            Vec u = vmin(p, q), v = vmin(d, e);
            if constexpr (back) {
                vput(z + j, u);
                vput(z + h + j, v);
            } else {
                vput(z + 2 * j, vzip1q_u8(u, v));
                vput(z + 2 * j + 16, vzip2q_u8(u, v));
            }
            if constexpr (emit) {
                u16 m0 = vmask16(vcltq_u8(q, p));
                u16 m1 = vmask16(vcltq_u8(e, d));
                __builtin_memcpy(plane + j / 8, &m0, 2);
                __builtin_memcpy(plane + (h + j) / 8, &m1, 2);
                if constexpr (back) {
                    auto record = [&](int k, Vec worst) {
                        Vec cost = vsum(vload(f + k), worst);
                        vput(alt + k, cost);
                        u16 bm = vmask16(vcleq_u8(cost, vsplat(bound)));
                        __builtin_memcpy(reinterpret_cast<u8 *>(bitmap) + k/8, &bm, 2);
                    };
                    record(j, vmaxq_u8(p,q));
                    record(j+h, vmaxq_u8(d,e));
                    for (int k = 0; k < 2; ++k) {
                        auto *lp = reinterpret_cast<const u8 *>(links) + k * 2 * h;
                        auto *op = reinterpret_cast<u8 *>(out) + k * 2 * h;
                        auto pair = vld2q_u8(lp + 2*j);
                        Vec ev = pair.val[0], od = pair.val[1];
                        if (k) od = veorq_u8(od, vsplat(col << 4));
                        vput(op+j, vbslq_u8(vcltq_u8(q,p), od, ev));
                        vput(op+j+h, vbslq_u8(vcltq_u8(e,d), od, ev));
                    }
                }
            }
        }
    }

#endif
        return;
    }
#endif
    if constexpr (back && emit) {
        __builtin_memset(plane, 0, size_t(h / 4));
        __builtin_memset(bitmap, 0, size_t(h / 4));
    } else if constexpr (!back && emit) {
        __builtin_memset(plane, 0, size_t(h / 4));
    }
    for (int j = 0; j < h; ++j) {
        const int x = o.cost(sym[j]), y = o.mag - x;
        const int l = back ? a[2 * j] : a[j];
        const int r = back ? a[2 * j + 1] : a[j + h];
        const int p = smaller(255, l + x), q = smaller(255, r + y);
        const int d = smaller(255, l + y), e = smaller(255, r + x);
        const int u = smaller(p, q), v = smaller(d, e);
        if constexpr (!back) {
            z[2 * j] = u8(u);
            z[2 * j + 1] = u8(v);
            if constexpr (emit) {
                if (q < p) plane[j >> 3] |= u8(1u << (j & 7));
                if (e < d) plane[(j + h) >> 3] |= u8(1u << ((j + h) & 7));
            }
        } else {
            z[j] = u8(u);
            z[j + h] = u8(v);
            if constexpr (emit) {
                const int m0 = q < p, m1 = e < d;
                if (m0) plane[j >> 3] |= u8(1u << (j & 7));
                if (m1) plane[(j + h) >> 3] |= u8(1u << ((j + h) & 7));
                const int c0 = smaller(255, int(f[j]) + (m0 ? p : q));
                const int c1 = smaller(255, int(f[j + h]) + (m1 ? d : e));
                alt[j] = u8(c0);
                alt[j + h] = u8(c1);
                if (c0 <= bound) bitmap[j >> 6] |= u64(1) << (j & 63);
                if (c1 <= bound) bitmap[(j + h) >> 6] |= u64(1) << ((j + h) & 63);
                const u16 ev = links[2 * j];
                const u16 od = u16(links[2 * j + 1] ^ (col << 12));
                out[j] = m0 ? od : ev;
                out[j + h] = m1 ? od : ev;
            }
        }
    }
#endif
}

struct FoldedObs {
    const TrellisPlan &w;
    // Fold at input scale. A per-branch bound keeps a complete
    // normalization interval representable in a byte.
    i16 samples[kPeriod];
    int peak;
    __attribute__((noinline)) Obs at(int tick) const noexcept {
        Obs o{};
        int slot = w.base[tick];
        for (unsigned f = w.legs[tick]; f; f &= f-1) {
            int v = samples[slot++];
            int a = iabs(v);
            if (peak > 59) a = (a*59 + peak/2)/peak;
            o.ll[ctz32(f)] = i16(v < 0 ? -a : a);
            o.mag += a;
        }
        return o;
    }
    __attribute__((noinline)) bool init(const Channel &y, bool greedy, u8 *msg) {
        u8 hard[kPeriod];
        bool clean = true;
        for (int i=0;i<w.period;++i) {
            int v = y[i];
            hard[i] = u8(v<0);
            if (greedy && !v) clean = false;
        }
        if (clean && trellis_inverse(w,hard,msg)) {
            for (int i=w.period;i<w.n;++i) {
                int v = y[i];
                if ((greedy && !v) || (v<0)!=hard[w.mother_slot(i)]) { clean=false;break; }
            }
            if (clean) return true;
        }
        return false;
    }
    void fold(const Channel &y, int *sum) {
        const int cutoff = w.n - w.n % w.period;
        fold_channel(y,cutoff,w.period,sum);
        for (int j=cutoff;j<w.n;++j) sum[w.mother_slot(j)] += y[j];
        int maximum = 0;
        for(int i=0;i<w.period;++i) maximum = bounded_max(maximum,iabs(sum[i]));
        int shift = 0;
        while ((maximum >> shift) > 32766) ++shift;
        peak=0;
        for(int i=0;i<w.t;++i) {
            int mag=0;
            for(int j=w.base[i];j<w.base[i+1];++j) {
                int v = sum[j];
                int a = (iabs(v)+((1<<shift)/2)) >> shift;
                samples[j] = i16(v<0 ? -a : a);
                mag += a;
            }
            peak = bounded_max(peak,mag);
        }
    }
};
struct Engine {
    const TrellisPlan &w;
    const FoldedObs &fobs;
    Gate &gate;
    u8 *mem;
    int s = w.s, len = w.t, cut = 0;
    Row row{};
    Graph g{};
    Branch *obs = nullptr;
    int K = 0, *rank = nullptr, *offset = nullptr;
    u8 *charge = nullptr, *terminal = nullptr, *planes = nullptr, *dp = nullptr;
    int width = 1, density = 0, period = (4);
    static constexpr int block = 8;
    // One root for a terminated frame. Four check bits require only
    // sixteen lanes per event in the compact graph.
    bool compact = false;
    int dp_stride = 64, events = 4096;

    inline int index(int j) const noexcept { return (cut + j >= len) ? (cut + j - len) : (cut + j); }
    inline const Branch &at(int j) const noexcept { return obs[index(j)]; }
    inline u8 *checkpoint(int i) const noexcept { return planes + (i / block) * s; }
    inline u8 *plane(int i) const noexcept { return planes + i * (s / 8); }

    static __attribute__((noinline)) int mass(const u8 *a, const u8 *b, int n) noexcept {
        int low = 511, total = 0;
        for (int j = 0; j < n; ++j) low = smaller(low, metric(a[j]) + metric(b[j]));
        for (int j = 0; j < n; ++j) total += bounded_max(0, low + 68 - metric(a[j]) - metric(b[j]));
        return total;
    }

    __attribute__((noinline)) bool choose(Arena a, int cuts, int warm, int span) noexcept {
        auto *x = a.take<u8>(s), *y = a.take<u8>(s);
        auto *f = a.take<u8>(cuts * s), *r = a.take<u8>(s);
        __builtin_memset(x, signbit8, size_t(s));
        int j = 0;
        for (int i = -warm; i <= span; ++i) {
            if (j < cuts && i == j * span / (cuts - 1)) {
                __builtin_memcpy(f + j * s, x, size_t(s));
                ++j;
            }
            if (i == span) break;
            sweep<false>(row, at(i < 0 ? len + i : i), x, y);
            swap_val(x, y);
            if ((i + 1) % period == 0 && normalize(x, s) == 255) return false;
        }
        __builtin_memset(x, signbit8, size_t(s));
        int shift = 0, least = 1 << 30;
        const u8 *z = nullptr;
        for (int i = span + warm - 1; i >= 0; --i) {
            sweep<true>(row, at(i >= len ? i - len : i), x, y);
            swap_val(x, y);
            if (i % period == 0 && normalize(x, s) == 255) return false;
            if (i != (j - 1) * span / (cuts - 1)) continue;
            const u8 *l = f + (--j) * s;
            const int score = mass(l, x, s);
            density += score;
            if (score < least) {
                least = score; shift = i; z = l;
                __builtin_memcpy(r, x, size_t(s));
            }
        }
        density = density * 12 / cuts;
        auto *hist = a.take<int>(511);
        __builtin_memset(hist, 0, 511 * sizeof(int));
        for (int i = 0; i < s; ++i) ++hist[metric(z[i]) + metric(r[i])];
        int p = 0, last = 0;
        while (p < K) { int cnt = hist[last]; hist[last++] = p; p += cnt; }
        for (int i = 0; i < s; ++i) {
            const int d = metric(z[i]) + metric(r[i]);
            if (d < last) {
                const int slot = hist[d]++;
                if (slot < K) rank[slot] = i;
            }
        }
        cut = index(shift);
        auto bias = [&](int i) noexcept { return (metric(z[i]) - metric(r[i])) / 2; };
        __builtin_memset(charge, metric(255), size_t(s));
        __builtin_memset(terminal, metric(255), size_t(s));
        int lo = 127, hi = -127;
        for (int k = 0; k < K; ++k) {
            const int b = bias(rank[k]);
            lo = smaller(lo, b); hi = bounded_max(hi, b);
        }
        for (int k = 0; k < K; ++k) {
            const int i = rank[k];
            charge[i] = u8(metric(bias(i) - lo));
            terminal[i] = u8(metric(hi - bias(i)));
        }
        return true;
    }

    bool early = false;
    __attribute__((noinline)) bool quick(const u8 *last, u8 *bank) noexcept {
        int best[4] = {511, 511, 511, 511}, state[4] = {};
        for (int j = 0; j < K; ++j) {
            const int x = rank[j], d = metric(last[x]) + metric(terminal[x]);
            if (d >= 255 || d >= best[3]) continue;
            int a = 3;
            while (a && best[a - 1] > d) { best[a] = best[a - 1]; state[a] = state[a - 1]; --a; }
            best[a] = d; state[a] = x;
        }
        int least = 511, turn = -1, first = -1;
        const int lim = (!gate.opts.verify_cb && w.r) ? 1 : 5;
        for (int h = 0; h < lim; ++h) {
            const bool detour = (h == 4);
            if (detour && turn < 0) break;
            if (!detour && best[h] >= 255) continue;
            u8 msg[kBytes]{};
            int start = state[detour ? first : h], x = start, crc = 0;
            for (int i = len - 1; i >= 0; --i) {
                const int j = index(i), b = x & 1, y = x >> 1;
                const auto &t = obs[j];
                int c = t.cost(row.sym[y]);

                if (b) c = t.mag - c;
                const int start_tick = (i / block) * block;
                if (i == len - 1 || (i + 1) % block == 0) {
                    __builtin_memcpy(bank, checkpoint(start_tick), size_t(s));
                    for (int a = start_tick; a < i; ++a) {
                        u8 *src = bank + (a - start_tick) * s;
                        sweep<false>(row, at(a), src, src + s);
                        if ((a + 1) % period == 0) normalize(src + s, s);
                    }
                }
                const u8 *f = bank + (i - start_tick) * s;
                const int p = metric(f[y]) + c, q = metric(f[y + s / 2]) + t.mag - c;
                if (smaller(p, q) >= 255) { x = -1; break; }
                if (!detour && bounded_max(p, q) < 255) {
                    const int d = best[h] + iabs(p - q);
                    if (d < least) { least = d; turn = i; first = h; }
                }
                if (j < w.k && b) msg[j >> 3] |= u8(1u << (j & 7));
                crc ^= w.col[j] & -b;
                x = y + (((q < p) ^ (detour && turn == i)) ? (s / 2) : 0);
            }
            if (x == start && !crc && gate.offer(msg)) return true;
        }
        return false;
    }

    __attribute__((noinline)) void emit(int i, const u8 *b, int adjust) noexcept {
        int ne = g.ne;
        const int groups = s / 64, mask = w.mask, col = row.col << 12;
        for (int j = 0; j < groups; ++j) {
            u64 bits = row.bits[j];
            while (bits) {
                const int x = j * 64 + ctz64(bits);
                bits &= bits - 1;
                const int y = (x * 2) & mask;
                const int win = g.get(g.r, x, s);
                const int alt = win ^ g.get(g.l, y, s) ^ g.get(g.l, y + 1, s) ^ col;
                const int cost = row.alt[x] + adjust;
                const int gap = row.alt[x] - metric(b[x]) - metric(row.f[x]);
                if (ne == events) { g.ne = ne; return; }
                g.e[ne] = {u16(win & 4095), u16(alt & 4095), u16(i),
                           u8((win ^ alt) >> 12), u8(gap), u8(cost)};
                if (unsigned(cost)>255u) continue;
                ++g.hist[cost];
                g.set(g.r, x, (win & 0xf000) | ne++, s);
            }
        }
        g.ne = ne;
    }

    __attribute__((noinline)) bool build(Arena a, int capEvents, int cap) noexcept {
        const int rows = compact ? 4 : block;
        auto *saved = a.take<u8>(compact ? s / 2 : 0);
        auto *bank = a.take<u8>(s * rows);
        auto *x = a.take<u8>(s + 64), *y = a.take<u8>(s + 64);
        row.g = &g;
        row.bits = a.take<u64>(s / 64);
        row.alt = a.take<u8>(s);
        g.l = a.take<u16>(s + 32);
        g.r = a.take<u16>(s + 32);
        g.remap = a.take<u16>(events);

        __builtin_memcpy(x, charge, size_t(s));
        offset[0] = 0;
        for (int i = 0; i < len; ++i) {
            if (i % block == 0) __builtin_memcpy(checkpoint(i), x, size_t(s));
            sweep<false>(row, at(i), x, y);
            swap_val(x, y);
            const int off = ((i + 1) % period == 0) ? normalize(x, s) : 0;
            if (off == 255) return false;
            offset[i + 1] = offset[i] + off;
        }
        if (!compact && cap <= 20 && quick(x, bank)) { early = true; return false; }
        int best = 511;
        for (int j = 0; j < K; ++j) best = smaller(best, metric(x[rank[j]]) + metric(terminal[rank[j]]));
        if (best >= 255) return false;
        best += offset[len];

        __builtin_memcpy(x, terminal, size_t(s));
        __builtin_memset(g.l, 0, size_t(2 * s));
        for (int h = 0; h < K; ++h) g.set(g.l, rank[h], h, s);
        int bo = 0;
        for (int top = len; top;) {
            const int start = ((top - 1) / rows) * rows;
            const int base = (start / block) * block;
            if (start != base) {
                // Planes 4..7 reuse the upper half of the checkpoint.
                // Save those bytes until replaying ticks 0..3.
                __builtin_memcpy(saved, checkpoint(base)+s/2, size_t(s/2));
                __builtin_memcpy(bank, checkpoint(base), size_t(s));
                for (int i=base; i<start; ++i) {
                    sweep<false>(row, at(i), bank, bank+s);
                    __builtin_memcpy(bank,bank+s,size_t(s));
                }
                normalize(bank,s);
            } else {
                __builtin_memcpy(bank, checkpoint(base), size_t(s));
                if (compact && base+rows < len)
                    __builtin_memcpy(bank+s/2,saved,size_t(s/2));
            }
            for (int i = start; i + 1 < top; ++i) {
                u8 *l = bank + (i - start) * s;
                sweep<false>(row, at(i), l, l + s);
                if ((i + 1) % period == 0) normalize(l + s, s);
            }
            for (int i = top - 1; i >= start; --i) {
                const int target = K + (capEvents - K) * (2 * len + 7 * (len - i)) / (10 * len);
                if (g.ne > events - 96) g.shrink(smaller(target, events*4/5), s);
                const int adjust = offset[i] + bo - best;
                g.trim(target, 254 + adjust - (i ? offset[i] - offset[i - 1] : 0));
                if (g.high < 0 || adjust > 0) return false;
                row.bound = smaller(255, g.high - adjust);
                row.plane = plane(i);
                row.f = bank + (i - start) * s;
                row.col = w.col[index(i)];
                sweep<true, true>(row, at(i), x, y);
                emit(i, y, adjust);
                swap_val(g.l, g.r);
                swap_val(x, y);
                if (i && i % period == 0) bo += normalize(x, s);
            }
            top = start;
        }
        for (int h = 0; h < K; ++h) {
            const int t = rank[h], c = metric(charge[t]) + metric(x[t]) + bo - best;
            if (c < 0) return false;
            if (c <= g.high) {
                const int v = g.get(g.l, t, s);
                g.roots[g.nr++] = {u16(v & 4095), u8(v >> 12), c, h};
            }
        }
        return g.nr > 0;
    }

    __attribute__((noinline)) void prepare() noexcept {
        __builtin_memset(dp, 255, size_t(dp_stride * K));
        for (int j = 0; j < K; ++j) dp[j * dp_stride + (j * width) % dp_stride] = 0;
        for (int i = K; i < g.ne; ++i) {
            const auto e = g.e[i];
            const u8 *a = dp + dp_stride * e.a;
            const u8 *b = dp + dp_stride * e.b;
            u8 *z = dp + dp_stride * i;
#if defined(__wasm_simd128__)
            const v128_t seq = wasm_i8x16_make(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
            const v128_t mask = wasm_v128_xor(seq, wasm_i8x16_splat(int8_t(e.change)));
            const v128_t gap = wasm_i8x16_splat(int8_t(e.gap));
            for (int j = 0; j < dp_stride; j += 16) {
                wasm_v128_store(z + j, wasm_u8x16_min(
                    wasm_v128_load(a + j),
                    wasm_u8x16_add_sat(wasm_i8x16_swizzle(wasm_v128_load(b + j), mask), gap)));
            }
#else
            for (int j = 0; j < dp_stride; ++j)
                z[j] = u8(smaller(int(a[j]), smaller(255, int(e.gap) + int(b[j ^ e.change]))));
#endif
        }
    }

    struct Candidate {
        int d, state;
        u8 toggle[(kMaxT + 7) / 8];
    };
    struct Frame { u16 id; u8 need, rem; };

    __attribute__((noinline)) bool run(int mode) noexcept {
        static constexpr int kLimits[4] = {8, 20, 40, 64};
        static constexpr int kEvents[4] = {880, 1750, 3100, 3990};
        static constexpr int kRadii[4]  = {94, 102, 115, 125};
        static constexpr int kWork[4]   = {8000, 22000, 55000, 160000};
        static constexpr int kBase[4]   = {98, 103, 109, 114};

        const bool verified = gate.opts.verify_cb != nullptr;
        const int cap = verified ? (compact && !w.r ? 2 << mode : kLimits[mode]) : 1;
        // Before the memory cap, v10 ranks 48 to 96 seam states and v12 ranks 24 to 60.
        K = (w.v <= 10) ? smaller(256, smaller(s, (12 + 4 * mode) * (4096 / s)))
                        : smaller(256, 24 + 12 * mode);
        if (w.scale_repeats()) K = 64 + 32 * mode;
        const bool high_rate = (3 * w.k >= 2 * w.n);
        int radius = kRadii[mode], goal = kEvents[mode];
        int cuts = (mode == 3) ? 12 : (mode == 0) ? 8 : 10;
        int warm = smaller(len / 2, (mode == 3) ? 72 : (mode == 2) ? 65 : (mode == 1) ? 55 : 40);
        int span = smaller(len - 1, (mode == 3) ? 220 : (mode == 2) ? 176 : (mode == 1) ? 120 : 84);
        if (high_rate && w.r == 2 && verified) {
            K = bounded_max(K, 48);
            const int reach = smaller(len / 4, 2 * w.v * len / bounded_max(1, w.n - len));
            warm = bounded_max(warm, reach);
            span = bounded_max(span, 2 * reach);
        }
        K = smaller(s, K);
        cuts = smaller(cuts, span + 1);
        width = 1 << w.r;

        if (w.terminated) K = 1;
        if (compact) {
            // With 1024 states we can retain the entire traceback and
            // reserve a bounded graph for both zero and circular starts.
            dp_stride = 16;
            K = smaller(K,64);
            events = w.terminated && len <= 32 ? 896 : len <= 48 ? 480 : len <= 64 ? 320 : len <= 80 ? 192 : 128;
            goal = smaller(events*4/5,goal);
        }
        Arena a{mem, compact ? 32768 : 524288};
        obs = a.take<Branch>(len);
        for (int i = 0; i < len; ++i) obs[i].set(fobs.at(i));
        int sum = 0, mx = -1, window = smaller(w.v, len);
        for (int i = 0; i < len + window - 1; ++i) {
            sum += obs[i % len].mag;
            if (i >= window) sum -= obs[i - window].mag;
            if (i >= window - 1 && sum > mx) {
                mx = sum;
                cut = (i + 1 - window / 2 + len - span / 2) % len;
            }
        }
        if (verified && mode > 0) {
            static constexpr int quarter[4] = {0, 2, 1, 3};
            cut = (cut + quarter[mode] * len / 4) % len;
        }

        auto *sym = a.take<u8>(s / 2);
        for (int j = 0; j < s / 2; ++j) sym[j] = u8(w.lut(j));
        row.sym = sym;
        row.h = s / 2;
        rank = a.take<int>(K);
        charge = a.take<u8>(s);
        terminal = w.terminated ? charge : a.take<u8>(s);
        if (w.terminated) {
            cut=0;
            K=1;
            rank[0]=0;
            __builtin_memset(charge,metric(255),s);
            __builtin_memset(terminal,metric(255),s);
            charge[0]=terminal[0]=signbit8;
        } else if (!choose(a, cuts, warm, span)) return false;

        offset = a.take<int>(len + 1);
        g.roots = a.take<Root>(K);
        g.e = a.take<Event>(events);
        g.ne = g.K = K;
        int bucket = 1024, predicted = kBase[mode];
        while (bucket * 2 <= density) { bucket *= 2; predicted -= 9; }
        predicted -= 9 * (density - bucket) / bucket;
        g.high = (high_rate && verified) ? radius : smaller(radius, bounded_max(46, predicted));

        const int tr = ((len + block - 1) / block) * s;
        planes = mem + a.size - tr;
        a.size -= tr;
        if (!build(a, goal, cap)) return early;

        auto *list = a.take<Candidate>(cap);
        auto *path = a.take<Frame>(len);
        if (g.ne * dp_stride + 63 > a.size - a.used) {
            g.shrink((a.size - a.used - 63) / dp_stride, 0);
            for (int j = 0; j < g.nr; ++j) g.roots[j].id = g.remap[g.roots[j].id];
        }
        dp = a.take<u8>(dp_stride * g.ne);
        prepare();

        int order[64], count = 0;
        int work = kWork[mode], lo = 0, hi = smaller(g.high, 52);
        const int kbytes = (w.k + 7) >> 3;
        for (;;) {
            int next = g.high + 1;
            bool limited = false;
            for (int r = 0; r < g.nr && !limited; ++r) {
                const auto root = g.roots[r];
                const int h = root.ordinal;
                const int id0 = root.id;
                int end = hi;
                if (count == cap) end = smaller(end, list[order[count - 1]].d - 1);
                const u8 *data = dp + (h * width) % dp_stride;
                const int bound = root.d + data[id0 * dp_stride + root.crc];
                if (bound > end) { next = smaller(next, bound); continue; }
                if (hi < g.high) next = smaller(next, hi + 1);
                const int d = end;
                int depth = 0, id = id0, need = root.crc, rem = d - root.d;
                for (;;) {
                    if (--work < 0) { limited = true; break; }
                    if (d - rem <= end && id < K) {
                        if (id == h && !need && d - rem >= lo) {
                            const int met = d - rem;
                            const int idx = (count < cap) ? count++ : order[count - 1];
                            Candidate &c = list[idx];
                            c.d = met;
                            c.state = rank[h];
                            __builtin_memset(c.toggle, 0, sizeof(c.toggle));
                            for (int j = 0; j < depth; ++j) flip_bit(c.toggle, g.e[path[j].id].tick);
                            int u = count - 1;
                            while (u && list[order[u - 1]].d > met) { order[u] = order[u - 1]; --u; }
                            order[u] = idx;
                            if (count == cap) end = list[order[count - 1]].d - 1;
                        }
                    } else if (id >= K && data[id * dp_stride + need] <= rem + end - d) {
                        const auto e = g.e[id];
                        if (e.gap + data[e.b * dp_stride + (need ^ e.change)] <= rem + end - d) {
                            path[depth++] = {u16(id), u8(need), u8(rem)};
                            need ^= e.change; id = e.b; rem -= e.gap;
                            continue;
                        }
                        id = e.a; continue;
                    }
                    if (!depth) break;
                    const auto f = path[--depth];
                    id = g.e[f.id].a; rem = f.rem; need = f.need;
                }
            }
            for (int l = 0; l < count; ++l) {
                const Candidate &c = list[order[l]];
                u8 msg[kBytes]{};
                unsigned state = unsigned(c.state);
                for (int i = 0; i < len; ++i) {
                    const int j = index(i);
                    const int winner = bit_bytes(plane(i), int(state));
                    const int b = winner ^ bit_bytes(c.toggle, i);
                    if (j < w.k && b) msg[j >> 3] |= u8(1u << (j & 7));
                    state = (2u * state + unsigned(b)) & unsigned(w.mask);
                }
                if (gate.offer(msg)) return true;
                if (gate.diag.verify_calls >= gate.cap) return false;
            }
            if (limited || next > g.high || count == cap || hi == g.high) return false;
            count = 0; lo = next; hi = g.high;
        }
        (void)kbytes;
    }
};

// Store the exact packed width. A compact traceback can also be entered
// from the two-cut search, where the payload can exceed 256 bits.
struct CompactList {
    struct Entry { int cost, slot; };
    Entry items[64];
    int count, cap, kbytes;
    u8 *data;

    static CompactList *create(Arena &a, int bytes, int capacity) noexcept {
        auto *list = a.take<CompactList>(1);
        list->count = 0;
        list->cap = capacity;
        list->kbytes = bytes;
        list->data = a.take<u8>(capacity * bytes);
        return list;
    }
    const u8 *message(int rank) const noexcept {
        return data + items[rank].slot * kbytes;
    }

    __attribute__((noinline)) void add(int cost, const u8 *msg) noexcept {
        if (count == cap && items[cap - 1].cost <= cost) return;
        // Each message has a unique re-encoded score, independent
        // of which seam produced it.
        for (int i = 0; i < count; ++i)
            if (!__builtin_memcmp(message(i), msg, size_t(kbytes))) return;
        const int slot = count < cap ? count : items[cap - 1].slot;
        int j = count < cap ? count++ : cap - 1;
        while (j && items[j - 1].cost > cost) { items[j] = items[j - 1]; --j; }
        items[j] = {cost, slot};
        __builtin_memcpy(data + slot * kbytes, msg, size_t(kbytes));
    }
};

// The sum over all repeats is a sufficient statistic for ranking.
template<class Sample>
static int score_msg(const TrellisPlan &w, const Sample *samples, const u8 *msg) noexcept {
    u8 cw[(kPeriod + 7) / 8];
    trellis_encode(w, msg, cw, false);
    int cost = 0;
    for (int i = 0; i < w.period; ++i)
        if ((samples[i] < 0) != bit_bytes(cw, i)) cost += iabs(samples[i]);
    return cost;
}

static __attribute__((noinline)) bool compact_run(
    const TrellisPlan &w, const FoldedObs &fobs, u8 *arena_mem, Gate &gate, int effort,
    int arena_bytes = int(::bobcat::fec_detail::kFecScratchL1Bytes)) noexcept {
    const int s = w.s, t = w.t, h = s / 2;
    const int kbytes = (w.k + 7) >> 3;

    const bool verified = gate.opts.verify_cb != nullptr;
    const int norm_mask = (3);

    Arena a{arena_mem, arena_bytes};
    // Pin conflicts can eliminate proposals without spending a callback.
    auto *clist = CompactList::create(a, kbytes, verified ? 64 : 1);

    auto *sym = a.take<u8>(h);
    for (int j = 0; j < h; ++j) sym[j] = u8(w.lut(j));
    auto *x = a.take<u8>(s);
    auto *y = a.take<u8>(s);
    Row row{};
    row.h = h;
    row.sym = sym;

    // Choose cut at strongest v-tick energy window
    int base_cut = 0;
    {
        int sum = 0, mx = -1, win = smaller(w.v, t);
        for (int i = 0; i < t + win - 1; ++i) {
            sum += fobs.at(i % t).mag;
            if (i >= win) sum -= fobs.at((i - win) % t).mag;
            if (i >= win - 1 && sum > mx) { mx = sum; base_cut = (i + 1 - win / 2) % t; }
        }
    }

    // Bidirectional warm-cut ranking of top M closing states S[0..M-1]
    // A second cut makes a burst straddling the first seam visible
    // inside the traceback window. Spread later cuts around the ring.
    const int n_cuts = w.r ? (verified && effort == 3 ? 2 : 1)
                           : verified ? (1 << effort) : (effort + 1);
    const int states_per_cut = w.r ? (verified ? smaller(20,4 << effort) : smaller(6,2 << effort))
                                    : verified ? ((w.v == 10 ? 6 : 3) << effort) : 3;
    for (int ci = 0; ci < n_cuts; ++ci) {
        const int cut = (base_cut + (2*ci + int(verified && effort != 0))*t/(2*n_cuts)) % t;
        auto idx = [&](int i) noexcept {
            int j = i + cut;
            while (j < 0) j += t;
            while (j >= t) j -= t;
            return j;
        };

        // Rank seam states by the sum of both directional metrics.
        u16 top_states[48];
        int n_top = 0;
        {
            Arena sub = a;
            auto *f = sub.take<u8>(s);
            const int warm = smaller(bounded_max(36, 2*w.v*t/bounded_max(1,w.period-t)), t);
            __builtin_memset(x, signbit8, size_t(s));
            for (int i = -warm; i < 0; ++i) {
                Branch b; b.set(fobs.at(idx(i)));
                sweep<false, false>(row, b, x, y);
                swap_val(x, y);
                if (((i + warm + 1) & norm_mask) == 0) normalize(x, s);
            }
            __builtin_memcpy(f, x, size_t(s));
            __builtin_memset(x, signbit8, size_t(s));
            for (int i = warm - 1; i >= 0; --i) {
                Branch b; b.set(fobs.at(idx(i)));
                sweep<true, false>(row, b, x, y);
                swap_val(x, y);
                if ((i & norm_mask) == 0) normalize(x, s);
            }
            int top_sc[48];
            for (int i = 0; i < states_per_cut; ++i) top_sc[i] = 1000;
            for (int j = 0; j < s; ++j) {
                const int d = metric(f[j]) + metric(x[j]);
                if (d >= top_sc[states_per_cut - 1]) continue;
                int p = (n_top < states_per_cut) ? n_top++ : (states_per_cut - 1);
                while (p && d < top_sc[p - 1]) { top_sc[p] = top_sc[p - 1]; top_states[p] = top_states[p - 1]; --p; }
                top_sc[p] = d; top_states[p] = u16(j);
            }
        }

        // Pin both ends of the path to the same state.
        Arena sub = a;
        const int depth = smaller(t, (sub.size - ((sub.used + 63) & ~63)) / (s / 8));
        auto *planes = sub.take<u8>(depth * (s / 8));
        const int detours_for_top = verified ? (w.r ? (effort == 3 ? 3 : 1) : 2 + 2*effort) : 0;

        // Reuse branch costs across closing states and traceback windows.
        // The smallest WebAssembly profile recomputes them to save space.
#if !(defined(BOBCAT_WASM_ONLY) && BOBCAT_MAX_BLOCK <= 256)
        alignas(16) Branch cut_br[128];
        const bool have_br = (t <= 128);
        if (have_br) {
            for (int i = 0; i < t; ++i) cut_br[i].set(fobs.at(idx(i)));
        }
        auto get_br = [&](int i, Branch &tmp) noexcept -> const Branch & {
            if (have_br) return cut_br[i];
            tmp.set(fobs.at(idx(i)));
            return tmp;
        };
#else
        auto get_br = [&](int i, Branch &tmp) noexcept -> const Branch & {
            tmp.set(fobs.at(idx(i)));
            return tmp;
        };
#endif

        for (int si = 0; si < n_top; ++si) {
            const int sh = top_states[si];
            // Trace the closed survivor first. Then measure branch
            // margins on the entire survivor, including windows that
            // have already been evicted from the plane buffer.
            u16 path_st[kMaxT + 1];
            int ticks[8], gaps[8], count = 0;
            [[maybe_unused]] int max_tick = t - 1;
            for (int pass = 0; pass < 2; ++pass) {
                // All detours share one pinned forward recursion per
                // window. Only their traceback states differ.
                u8 msg[8][kBytes]{};
                int st[8], syn[8]{};
                const int paths = pass ? count : 1;
#if !(defined(BOBCAT_WASM_ONLY) && BOBCAT_MAX_BLOCK <= 256)
                int top_init = t;
                if (!pass) {
                    st[0] = sh;
                } else {
                    // For all i > max_tick, every detour follows path_st identically.
                    u8 msg_hi[kBytes]{};
                    int syn_hi = 0;
                    for (int i = t - 1; i > max_tick; --i) {
                        const int b = path_st[i + 1] & 1;
                        const int tick = idx(i);
                        if (tick < w.k && b) flip_bit(msg_hi, tick);
                        syn_hi ^= w.col[tick] & -b;
                    }
                    const int st_hi = (max_tick + 1 == t) ? sh : int(path_st[max_tick + 1]);
                    for (int j = 0; j < paths; ++j) {
                        st[j] = st_hi;
                        __builtin_memcpy(msg[j], msg_hi, size_t(kbytes));
                        syn[j] = syn_hi;
                    }
                    top_init = max_tick + 1;
                }
#else
                const int top_init = t;
                for (int j = 0; j < paths; ++j) st[j] = sh;
#endif
                bool ok = true;
                for (int top = top_init; top && ok;) {
                    const int start = bounded_max(top - depth, 0);
                    // The margin pass never writes planes. Reuse the survivor for detours.
                    if (!pass || depth < t) {
                        __builtin_memset(x, metric(255), size_t(s));
                        x[sh] = u8(signbit8);
                        for (int i = 0; i < top; ++i) {
                            Branch tmp_b;
                            const Branch &b = get_br(i, tmp_b);
                            if (i < start) sweep<false, false>(row, b, x, y);
                            else {
                                row.plane = planes + (i - start) * (s / 8);
                                sweep<false, true>(row, b, x, y);
                            }
                            swap_val(x, y);
                            if (((i + 1) & norm_mask) == 0 && normalize(x, s) == 255) {
                                ok = false;
                                break;
                            }
                        }
                        if (!ok || (top == t && metric(x[sh]) == 255)) { ok = false; break; }
                    }
                    for (int i = top - 1; i >= start; --i) {
                        if (!pass) path_st[i + 1] = u16(st[0]);
                        const u8 *pl = planes + (i - start) * (s / 8);
                        const int tick = idx(i);
                        for (int j = 0; j < paths; ++j) {
                            const int b = st[j] & 1;
                            if (tick < w.k && b) flip_bit(msg[j], tick);
                            syn[j] ^= w.col[tick] & -b;
                            const int hs = st[j] >> 1;
                            const int other = pass && ticks[j] == i;
                            st[j] = hs + h * (bit_bytes(pl, hs + b * h) ^ other);
                        }
                    }
                    top = start;
                }
                if (!ok) break;
                for (int j = 0; j < paths; ++j) {
                    if (st[j] != sh || syn[j]) continue;
                    if (verified && !si && !ci && !effort && !pass && gate.offer(msg[j])) return true;
                    clist->add(score_msg(w, fobs.samples, msg[j]), msg[j]);
                }
                if (pass || !detours_for_top || si >= 8) break;
                __builtin_memset(x, metric(255), size_t(s));
                x[sh] = u8(signbit8);
                for (int i = 0; i < t; ++i) {
                    Branch tmp_b;
                    const Branch &b = get_br(i, tmp_b);
                    const int next = path_st[i + 1], prev = next >> 1;
                    int c = b.cost(sym[prev]);
                    if (next & 1) c = b.mag - c;
                    int left = metric(x[prev]) + c;
                    int right = metric(x[prev + h]) + b.mag - c;
                    if (left < 255 && right < 255) {
                        int gap = iabs(left - right);
                        int j = count;
                        while (j && gap < gaps[j-1]) {
                            if (j < detours_for_top) {
                                gaps[j] = gaps[j-1];
                                ticks[j] = ticks[j-1];
                            }
                            --j;
                        }
                        if (j < detours_for_top) {
                            count += count < detours_for_top;
                            gaps[j] = gap;
                            ticks[j] = i;
                        }
                    }
                    sweep<false, false>(row, b, x, y);
                    swap_val(x, y);
                    if (((i + 1) & norm_mask) == 0) normalize(x, s);
                }
                if (!count) break;
#if !(defined(BOBCAT_WASM_ONLY) && BOBCAT_MAX_BLOCK <= 256)
                max_tick = ticks[0];
                for (int j = 1; j < count; ++j)
                    if (ticks[j] > max_tick) max_tick = ticks[j];
#endif
            }
        }
        // Reserve the full offer budget for the final cut.
        if (verified && (ci + 1 == n_cuts || (ci & 1))) {
            gate.stage = static_cast<bobcat_effort_t>(effort);
            const int budget = ci + 1 < n_cuts ? 4 : effort == 3 ? 64 : 2 << effort;
            for (int j = 0; j < smaller(clist->count, budget); ++j) {
                if (gate.offer(clist->message(j))) return true;
            }
        }
    }
    if (!verified && clist->count > 0) {
        gate.stage = static_cast<bobcat_effort_t>(effort);
        return gate.offer(clist->message(0));
    }
    return false;
}

struct TrellisDualOsd {
    u64 H[256], basis[64], coeff[64];
    u16 order[256], freepos[256], pivot[64], counts[130], mag[256], weight[256];
    u32 value[8][256];
    u8 hard[256];

    inline bool offer_cand(const TrellisPlan &w, u64 s, int a, int b, Gate &gate) noexcept {
        if (a >= 0) hard[freepos[a]] ^= 1;
        if (b >= 0) hard[freepos[b]] ^= 1;
        for (u64 m = s; m; m &= m - 1) hard[pivot[ctz64(m)]] ^= 1;
        u8 msg[kBytes];
        const bool inv_ok = trellis_inverse(w, hard, msg);
        if (a >= 0) hard[freepos[a]] ^= 1;
        if (b >= 0) hard[freepos[b]] ^= 1;
        for (u64 m = s; m; m &= m - 1) hard[pivot[ctz64(m)]] ^= 1;
        return inv_ok && gate.offer(msg);
    }

#if defined(__GNUC__) && !defined(__clang__) && defined(__AVX2__) && !defined(__AVX512F__)
    __attribute__((target("general-regs-only")))
#endif
    __attribute__((noinline)) bool run(const TrellisPlan &w, const u64 *H_col,
                                       const FoldedObs &fobs, Gate &gate) noexcept {
        const int n = w.n, k = w.k, p = n - k;
        int max_a = 0;
        int zero_cnt = 0;
        u64 hard_syn = 0;
        for (int i = 0; i < n; ++i) {
            const int v = fobs.samples[i];
            const int a = iabs(v);
            if (a > max_a) max_a = a;
            if (!a) ++zero_cnt;
            const u8 h = u8(v < 0);
            hard[i] = h;
            mag[i] = u16(a);
            if (h) hard_syn ^= H_col[i];
        }
        if (!max_a) return false;
        // Exact zero-syndrome fastpath: when hard[] is already a valid codeword and every
        // coordinate has nonzero reliability (m1 >= 1 > 0), D(c_0) = 0 < m1 <= m1 + m2 is
        // globally ML-optimal and identical to OSD-0 candidate #0 (no Gaussian elimination).
        if (hard_syn == 0 && zero_cnt == 0) {
            u8 msg[kBytes];
            if (trellis_inverse(w, hard, msg)) {
                gate.stage = BOBCAT_EFFORT_ULTRA_FAST;
                return gate.offer(msg);
            }
            return false;
        }
        int bshift = 0;
        while ((max_a >> bshift) > 127) ++bshift;

        __builtin_memset(counts, 0, sizeof(counts));
        for (int i = 0; i < n; ++i) {
            ++counts[1 + (mag[i] >> bshift)];
        }
        for (int i = 1; i < 129; ++i) counts[i] += counts[i - 1];
        for (int i = 0; i < n; ++i) order[counts[mag[i] >> bshift]++] = u16(i);

        __builtin_memset(basis, 0, sizeof(basis));
        int r = 0, f = 0;
        u64 sy = 0;
        for (int i = 0; i < n; ++i) {
            const int pos = order[i];
            u64 a = H_col[pos], b = 0;
            while (a) {
                const int h = ctz64(a);
                if (!basis[h]) {
                    basis[h] = a;
                    pivot[r] = u16(pos);
                    const u64 one = u64(1) << (r++);
                    coeff[h] = b ^ one;
                    b = one;
                    break;
                }
                a ^= basis[h];
                b ^= coeff[h];
            }
            if (!a) {
                H[f] = b;
                weight[f] = mag[pos];
                freepos[f++] = u16(pos);
            }
            if (hard[pos]) sy ^= b;
        }
        if (r != p) return false;

        // Compute exact two smallest free-column magnitudes m1 <= m2 for Fossorier's ML certificate.
        u32 m1 = 0xFFFFFFFFu, m2 = 0xFFFFFFFFu;
        for (int i = 0; i < f; ++i) {
            const u32 w_i = weight[i];
            if (w_i < m1) { m2 = m1; m1 = w_i; }
            else if (w_i < m2) { m2 = w_i; }
        }
        if (f < 1) m1 = 0;
        if (f < 2) m2 = 0;

        const int p_bytes = (p + 7) >> 3;
        for (int h = 0; h < p_bytes; ++h) {
            value[h][0] = 0;
            for (int i = 1; i < 256; ++i) {
                const int l = 8 * h + ctz32(u32(i));
                value[h][i] = value[h][i & (i - 1)] + (l < p ? u32(mag[pivot[l]]) : 0u);
            }
        }
        for (int h = p_bytes; h < 8; ++h) __builtin_memset(value[h], 0, sizeof(value[h]));

        auto full_cost = [&](u32 base, u64 s) noexcept -> u32 {
            return base + value[0][u8(s)]       + value[1][u8(s >> 8)]
                        + value[2][u8(s >> 16)] + value[3][u8(s >> 24)]
                        + value[4][u8(s >> 32)] + value[5][u8(s >> 40)]
                        + value[6][u8(s >> 48)] + value[7][u8(s >> 56)];
        };

        const bool verified = gate.opts.verify_cb != nullptr;
        const u32 cert1 = m1;
        const u32 cert2 = (f >= 2) ? (m1 + m2) : 0xFFFFFFFFu;
        gate.stage = BOBCAT_EFFORT_ULTRA_FAST;

        // OSD-0 check; skip OSD-1 scan when Fossorier certificate proves D(c_0) < m1.
        const u32 d0 = full_cost(0u, sy);
        u32 best_d = d0;
        u64 best_s = sy;
        int best_a = -1;
        if (d0 >= cert1) {
            for (int i = 0; i < f; ++i) {
                const u32 u = weight[i];
                if (!bshift && u >= best_d) break;
                if (u >= best_d) continue;
                const u64 s = sy ^ H[i];
                const u32 c = full_cost(u, s);
                if (c < best_d) { best_d = c; best_s = s; best_a = i; }
            }
        }

        if (!verified) {
            // Fossorier sufficient ML optimality certificate: D(c_0) < m1 or D(c_best) < m1 + m2.
            if (best_d < cert2) return offer_cand(w, best_s, best_a, -1, gate);
            return false;
        }

        // Verified: if Fossorier certificate proves no 2-flip can beat best_d, skip OSD-2!
        if (best_d < cert2) {
            return offer_cand(w, best_s, best_a, -1, gate);
        }

        // Stage B: correlation-ranked OSD-2 across all MRIPs.
        u32 best2_d = best_d;
        u64 best2_s = 0;
        int best2_a = -1, best2_b = -1;
        const bool p_le_56 = (p <= 56);
        for (int i = 0; i + 1 < f; ++i) {
            const u32 u = weight[i];
            if (!bshift && u + weight[i + 1] >= best2_d) break;
            if (u >= best2_d) continue;
            u32 rem = best2_d - u;
            const u64 one = sy ^ H[i];
            if (p_le_56) {
                for (int j = i + 1; j < f; ++j) {
                    const u32 wj = weight[j];
                    if (!bshift && wj >= rem) break;
                    if (wj >= rem) continue;
                    const u64 two = one ^ H[j];
                    const u32 hi = wj + value[6][u8(two >> 48)] + value[5][u8(two >> 40)]
                                      + value[4][u8(two >> 32)];
                    if (hi >= rem) continue;
                    const u32 c = u + hi + value[3][u8(two >> 24)] + value[2][u8(two >> 16)]
                                         + value[1][u8(two >> 8)]  + value[0][u8(two)];
                    if (c < best2_d) { best2_d = c; rem = best2_d - u; best2_s = two; best2_a = i; best2_b = j; }
                }
            } else {
                for (int j = i + 1; j < f; ++j) {
                    const u32 wj = weight[j];
                    if (!bshift && wj >= rem) break;
                    if (wj >= rem) continue;
                    const u64 two = one ^ H[j];
                    const u32 hi = wj + value[7][u8(two >> 56)] + value[6][u8(two >> 48)]
                                      + value[5][u8(two >> 40)] + value[4][u8(two >> 32)];
                    if (hi >= rem) continue;
                    const u32 c = u + hi + value[3][u8(two >> 24)] + value[2][u8(two >> 16)]
                                         + value[1][u8(two >> 8)]  + value[0][u8(two)];
                    if (c < best2_d) { best2_d = c; rem = best2_d - u; best2_s = two; best2_a = i; best2_b = j; }
                }
            }
        }
        // Offer strictly lower-discrepancy candidate first (exact ML order, cap-independent prefix).
        if (best2_a >= 0 && offer_cand(w, best2_s, best2_a, best2_b, gate)) return true;
        if (offer_cand(w, best_s, best_a, -1, gate)) return true;
        return false;
    }
};

static __attribute__((noinline)) bool wava2_run(
    const TrellisPlan &w, const FoldedObs &fobs, u8 *arena_mem, Gate &gate,
    int warm_ticks, int top_k, int arena_bytes) noexcept {
    const int s = w.s, t = w.t, h = s / 2;
    Arena a{arena_mem, arena_bytes};
    auto *sym = a.take<u8>(h);
    for (int j = 0; j < h; ++j) sym[j] = u8(w.lut(j));
    auto *x = a.take<u8>(s);
    auto *y = a.take<u8>(s);
    auto *br = a.take<Branch>(t);
    auto *planes = a.take<u8>(t * (s / 8));
    Row row{};
    row.h = h;
    row.sym = sym;

    int base_cut = 0;
    {
        int sum = 0, mx = -1, win = smaller(w.v, t);
        for (int i = 0; i < t + win - 1; ++i) {
            sum += fobs.at(i % t).mag;
            if (i >= win) sum -= fobs.at((i - win) % t).mag;
            if (i >= win - 1 && sum > mx) { mx = sum; base_cut = (i + 1 - win / 2) % t; }
        }
    }
    auto idx = [&](int i) noexcept {
        int j = i + base_cut;
        while (j < 0) j += t;
        while (j >= t) j -= t;
        return j;
    };
    for (int i = 0; i < t; ++i) br[i].set(fobs.at(idx(i)));

    const int warm = smaller(warm_ticks, t);
    __builtin_memset(x, signbit8, size_t(s));
    for (int i = t - warm; i < t; ++i) {
        sweep<false, false>(row, br[i], x, y);
        swap_val(x, y);
        if (((i - (t - warm) + 1) & 3) == 0) normalize(x, s);
    }

    const int k_lim = smaller(top_k, 48);
    gate.stage = BOBCAT_EFFORT_ULTRA_FAST;
    for (int lap = 0; lap < 2; ++lap) {
        for (int i = 0; i < t; ++i) {
            row.plane = planes + i * (s / 8);
            sweep<false, true>(row, br[i], x, y);
            swap_val(x, y);
            if (((i + 1) & 3) == 0 && normalize(x, s) == 255) return false;
        }
        // Fast min scan + tight threshold filter avoids O(s * k_lim) insertion sort.
        int min_m = 255;
        for (int j = 0; j < s; ++j) {
            const int m = metric(x[j]);
            if (m < min_m) min_m = m;
        }
        if (min_m >= 255) return false;
        const int thr = smaller(254, min_m + 36);
        int best_m[48], best_st[48], nb = 0;
        for (int i = 0; i < k_lim; ++i) best_m[i] = 255;
        for (int j = 0; j < s; ++j) {
            const int m = metric(x[j]);
            if (m > thr || m >= best_m[k_lim - 1]) continue;
            int p = (nb < k_lim) ? nb++ : (k_lim - 1);
            while (p && m < best_m[p - 1]) { best_m[p] = best_m[p - 1]; best_st[p] = best_st[p - 1]; --p; }
            best_m[p] = m;
            best_st[p] = j;
        }
        // Offer valid closing zero-syndrome codewords directly in path-metric order (zero re-encode).
        int offered = 0;
        const int max_lap_offers = (lap == 0) ? 4 : 6;
        for (int ki = 0; ki < nb && offered < max_lap_offers; ++ki) {
            u8 msg[kBytes]{};
            int st = best_st[ki], syn = 0;
            for (int i = t - 1; i >= 0; --i) {
                const u8 *pl = planes + i * (s / 8);
                const int tick = idx(i);
                const int b = st & 1;
                if (tick < w.k && b) flip_bit(msg, tick);
                syn ^= w.col[tick] & -b;
                const int hs = st >> 1;
                st = hs + h * bit_bytes(pl, hs + b * h);
            }
            if (st == best_st[ki] && !syn) {
                ++offered;
                if (gate.offer(msg)) return true;
            }
        }
    }
    return false;
}

#if BOBCAT_MAX_BLOCK > 256
#include "fec_v2_dualcut.inl"
#endif
static bool search_graph(const TrellisPlan &, const FoldedObs &, u8 *, Gate &, bool) noexcept;
static __attribute__((noinline)) bool decode_trellis(
    int n, int k, const Channel &y, u8 *arena, Gate &gate, bool low, bool greedy,
    const u8 *cache) noexcept {
    TrellisPlan w;
    if (cache) __builtin_memcpy(&w,cache,sizeof(w));
    else build_trellis_plan(n,k,w);
    FoldedObs fobs{w,{},0};
    u8 msg[kBytes];
    if (fobs.init(y,greedy,msg) && gate.offer(msg)) return true;
    if (greedy) return false;
    fobs.fold(y,reinterpret_cast<int *>(arena));
    // With six or fewer unknown bits every admissible word fits
    // in the verifier list, even on an entirely erased channel.
    if (gate.opts.known_mask) {
        int free[7], count = 0;
        __builtin_memset(msg, 0, sizeof msg);
        for (int i = 0; i < k && count < 7; ++i) {
            if (!bit_bytes(gate.opts.known_mask, i)) free[count++] = i;
            else if (bit_bytes(gate.opts.known_bits, i)) flip_bit(msg, i);
        }
        if (count <= 6) {
            Arena a{arena, 32768};
#if BOBCAT_MAX_BLOCK <= 256
            // At these lengths the folded sum fits without shifting.
            const auto *sums = fobs.samples;
#else
            auto *sums = a.take<int>(kPeriod);
#endif
            auto *list = CompactList::create(a, (k + 7) / 8, 1 << count);
            for (int j = 0; j < (1 << count); ++j) {
                if (j) flip_bit(msg, free[ctz32(j)]);
                list->add(score_msg(w, sums, msg), msg);
            }
            for (int i = 0; i < list->count; ++i)
                if (gate.offer(list->message(i))) return true;
            return false;
        }
    }
    // Correlation-ranked dual-OSD front-door for high-rate short trellis codes (p <= 64).
    // Uses Fossorier's sufficient ML optimality certificate when unverified or cap == 1 (0.000 dB loss).
    if (!gate.opts.known_mask && trellis_has_dual_osd(w.n, w.k, w.period)) {
        Arena a{arena, 32768};
        auto *osd = a.take<TrellisDualOsd>(1);
        auto *h_buf = a.take<u64>(256);
        bool have_h = false;
        if (cache) {
            __builtin_memcpy(h_buf, cache + trellis_dual_h_offset(), size_t(w.n) * sizeof(u64));
            have_h = true;
        } else {
            auto *g_buf = reinterpret_cast<u64 (*)[4]>(a.take<u64>(256 * 4));
            have_h = build_trellis_dual_h_with_buf(w, h_buf, g_buf);
        }
        if (have_h && osd->run(w, h_buf, fobs, gate)) return true;
    }
    // Strictly nested resident-plane WAVA prefix for verified Circular12 short blocks.
    // Runs before search_graph at every effort level so effort 0 < 1 < 2 < 3 keeps exact
    // candidate prefixes and preserves full Engine::run(0..effort) FER on every shape.
    if (!low && w.v == 12 && !w.terminated && n <= 256 && gate.opts.verify_cb && !gate.opts.known_mask) {
        const int res_bytes = w.t * (w.s / 8) + w.t * int(sizeof(Branch)) + 24576;
        if (res_bytes <= int(BOBCAT_SCRATCH_MAX_DEFAULT_BYTES)) {
            if (wava2_run(w, fobs, arena, gate, 32, 48, res_bytes)) return true;
        }
    }
    if (low && w.v == 12) {
#if BOBCAT_MAX_BLOCK > 256
        if (n > 256) return dualcut(w,fobs,arena,gate);
#endif
        int e=gate.opts.verify_cb ? 0 : int(gate.opts.effort);
        for (;e<=int(gate.opts.effort);++e)
            if (compact_run(w,fobs,arena,gate,e)) return true;
        return false;
    }
    return search_graph(w,fobs,arena,gate,low);
}

static __attribute__((noinline)) bool search_graph(
    const TrellisPlan &w, const FoldedObs &fobs, u8 *arena, Gate &gate, bool compact) noexcept {
    const bool verified = gate.opts.verify_cb != nullptr;
    const int req_eff = int(gate.opts.effort);
    for (int pass = 0; pass <= req_eff; ++pass) {
        const int e = verified ? pass : (pass == 0 ? req_eff : pass - 1);
        gate.stage = static_cast<bobcat_effort_t>(e);
        Engine eng{w, fobs, gate, arena};
        eng.compact = compact;
        if ((!compact || !verified || w.r || e < 2) && eng.run(e)) return true;
        // A flat metric band can prune all equal-cost graph events.
        // Replay fixed starting states to recover closed alternatives.
        if (compact && !w.terminated && compact_run(w,fobs,arena,gate,e)) return true;
    }
    return false;
}

} // namespace trellis
