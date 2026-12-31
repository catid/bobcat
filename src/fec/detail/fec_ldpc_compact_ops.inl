// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
namespace native_search {
struct CompactOps : Lane<Y> {
#if BOBCAT_FEC_TU_ISA == 0
    BC_INLINE V wrap(int v) { return Y(v); }
    BC_INLINE V mask(int b) { return -int(bool(b)); }
    BC_INLINE V shr(V v, int s) { return B(v) >> s; }
    BC_INLINE V shl(V v, int s) { return Y(B(v) << s); }
#else
    using Bytes = B __attribute__((vector_size(width)));
    BC_INLINE V wrap(V v) { return v; }
    BC_INLINE V mask(V b) { return b; }
    BC_INLINE V shr(V v, int s) {
#if BOBCAT_FEC_TU_ISA < 4
        return V(U(v) >> s) & val(255 >> s);
#else
        return V(Bytes(v) >> s);
#endif
    }
    BC_INLINE V shl(V v, int s) {
#if BOBCAT_FEC_TU_ISA < 4
        return V(U(v) << s) & val(255 << s);
#else
        return V(Bytes(v) << s);
#endif
    }
#endif
    BC_INLINE V choose(V m, V a, V b) { return (m & a) | (~m & b); }
    BC_INLINE V equal(V a, V b) { return mask(a == b); }
    BC_INLINE V sign(V x) { return mask(x < val(0)); }
    BC_INLINE V bit(V x, int j) { return ~equal(x & val(1 << j), val(0)); }
    BC_INLINE V flip(V x, V m) { return (x ^ m) - m; }
    BC_INLINE V plus(V a, V b) {
#if BOBCAT_FEC_TU_ISA == 0
        return wrap(a + b);
#else
        return V(Bytes(a) + Bytes(b));
#endif
    }
    BC_INLINE V clipped(V a, V b) { return hi(a - b, val(0)); }
    BC_INLINE V obs(V raw) {
        V a = hi(val(-127), raw);
        return flip(shr(lo(mag(a), val(56)) + val(1), 1), sign(a));
    }
    BC_INLINE V lut(V idx, const B *table) {
#if BOBCAT_FEC_TU_ISA == 3
        return (V)_mm512_shuffle_epi8(_mm512_broadcast_i32x4(_mm_loadu_si128((const __m128i *)table)),
                                      (__m512i)idx);
#elif BOBCAT_FEC_TU_ISA == 2
        return (V)_mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i *)table)),
                                      (__m256i)idx);
#elif BOBCAT_FEC_TU_ISA == 1
        return (V)_mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)table), (__m128i)idx);
#elif BOBCAT_FEC_TU_ISA == 4
        return (V)vqtbl1q_u8(vld1q_u8(table), (uint8x16_t)idx);
#elif BOBCAT_FEC_TU_ISA == 5
        return (V)wasm_i8x16_swizzle(wasm_v128_load(table), (v128_t)idx);
#else
        return table[idx];
#endif
    }
    BC_INLINE V bits(const B *src, int pos) {
#if BOBCAT_FEC_TU_ISA == 0
        return -((src[pos >> 3] >> (pos & 7)) & 1);
#elif BOBCAT_FEC_TU_ISA == 3
        W v;
        __builtin_memcpy(&v, src + (pos >> 3), 8);
        return (V)_mm512_maskz_set1_epi8(v, -1);
#else
        static constexpr B weights[16] = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
        auto p = src + (pos >> 3);
#if BOBCAT_FEC_TU_ISA == 4
        auto groups = vcombine_u8(vdup_n_u8(p[0]), vdup_n_u8(p[1]));
        return (V)vtstq_u8(groups, vld1q_u8(weights));
#elif BOBCAT_FEC_TU_ISA == 2
        uint32_t raw;
        __builtin_memcpy(&raw, p, 4);
        auto a = _mm256_shuffle_epi8(
            _mm256_set1_epi32(int(raw)),
            _mm256_set_epi64x(0x0303030303030303LL, 0x0202020202020202LL, 0x0101010101010101LL, 0));
        auto b = _mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i *)weights));
        return (V)_mm256_cmpeq_epi8(_mm256_and_si256(a, b), b);
#else
        uint16_t raw;
        __builtin_memcpy(&raw, p, 2);
#if BOBCAT_FEC_TU_ISA == 1
        auto a = _mm_shuffle_epi8(_mm_set1_epi16(short(raw)), _mm_set_epi64x(0x0101010101010101LL, 0));
        auto b = _mm_loadu_si128((const __m128i *)weights);
        return (V)_mm_cmpeq_epi8(_mm_and_si128(a, b), b);
#else
        V a = (V)wasm_i8x16_swizzle(wasm_i16x8_splat(short(raw)), wasm_i64x2_make(0, 0x0101010101010101LL));
        auto b = (V)wasm_v128_load(weights);
        return equal(a & b, b);
#endif
#endif
#endif
    }
    BC_INLINE void store_bits(B *dst, int pos, V x) {
#if BOBCAT_FEC_TU_ISA == 0
        dst[pos >> 3] = B((dst[pos >> 3] & ~(1 << (pos & 7))) | ((x & 1) << (pos & 7)));
#else
        W v = signs(x);
        __builtin_memcpy(dst + (pos >> 3), &v, L / 8);
#endif
    }
#if BOBCAT_FEC_TU_ISA == 3
    BC_INLINE __m512i turn(__m512i v, int d) {
        alignas(64) static constexpr uint16_t seq[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                                                         11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                                                         22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
        auto ix = _mm512_add_epi16(_mm512_load_si512(seq), _mm512_set1_epi16(d >> 1));
        auto first = _mm512_permutexvar_epi16(ix, v);
        if (!(d & 1))
            return first;
        auto next = _mm512_permutexvar_epi16(_mm512_add_epi16(ix, _mm512_set1_epi16(1)), v);
        return _mm512_or_si512(_mm512_srli_epi16(first, 8), _mm512_slli_epi16(next, 8));
    }
#elif BOBCAT_FEC_TU_ISA != 0
    using Part = Y __attribute__((vector_size(16)));
    BC_INLINE Part seq(int off) { return Part{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15} + Y(off); }
    BC_INLINE Part shuffle(Part a, Part j) {
        j &= Y(15);
#if BOBCAT_FEC_TU_ISA == 4
        return (Part)vqtbl1q_s8((int8x16_t)a, (uint8x16_t)j);
#elif BOBCAT_FEC_TU_ISA == 5
        return (Part)wasm_i8x16_swizzle((v128_t)a, (v128_t)j);
#else
        return (Part)_mm_shuffle_epi8((__m128i)a, (__m128i)j);
#endif
    }
    BC_INLINE Part read16(const Y *p) {
        Part a;
        __builtin_memcpy(&a, p, 16);
        return a;
    }
    BC_INLINE Part get16(const Y *p, int u, int z) {
        if (u <= z - 16)
            return read16(p + u);
        Part j = seq(16 + u - z);
        return j < Y(16) ? shuffle(read16(p + z - 16), j) : shuffle(read16(p), j);
    }
    BC_INLINE void set16(Y *p, int u, int z, Part a) {
        if (u <= z - 16) {
            __builtin_memcpy(p + u, &a, 16);
            return;
        }
        Part j = seq(z - u), rotated = shuffle(a, j);
        Part end = j < Y(16) ? read16(p + z - 16) : rotated;
        Part begin = j < Y(16) ? rotated : read16(p);
        __builtin_memcpy(p + z - 16, &end, 16);
        __builtin_memcpy(p, &begin, 16);
    }
#endif
    // Rows have no padding. Keep each pointer in its actual array, even
    // for masked instructions. A wrap reads the suffix and rotated head.
    BC_INLINE V get(const Y *p, int u, int z) {
        if (u <= z - L)
            return load(p + u);
#if BOBCAT_FEC_TU_ISA == 3
        int t = z - u;
        return (V)_mm512_mask_loadu_epi8(turn(_mm512_loadu_si512(p), 64 - t), (W(1) << t) - 1, p + u);
#elif BOBCAT_FEC_TU_ISA == 2
        return (V)_mm256_inserti128_si256(_mm256_castsi128_si256((__m128i)get16(p, u, z)),
                                          (__m128i)get16(p, (u + 16) & (z - 1), z), 1);
#elif BOBCAT_FEC_TU_ISA == 0
        __builtin_unreachable();
#else
        return get16(p, u, z);
#endif
    }
    BC_INLINE void set(Y *p, int u, int z, V a) {
        if (u <= z - L) {
            put(p + u, a);
            return;
        }
#if BOBCAT_FEC_TU_ISA == 3
        int t = z - u;
        _mm512_mask_storeu_epi8(p + u, (W(1) << t) - 1, (__m512i)a);
        _mm512_mask_storeu_epi8(p, ~W(0) >> t, turn((__m512i)a, t));
#elif BOBCAT_FEC_TU_ISA == 2
        set16(p, u, z, (Part)_mm256_castsi256_si128((__m256i)a));
        set16(p, (u + 16) & (z - 1), z, (Part)_mm256_extracti128_si256((__m256i)a, 1));
#elif BOBCAT_FEC_TU_ISA != 0
        set16(p, u, z, a);
#endif
    }
    BC_INLINE V sample(Channel y, int base, int u, int z) {
        if (y.soft)
            return get(y.soft + base, u, z);
#if BOBCAT_FEC_TU_ISA == 0
        return y.raw(base + u);
#else
        int pos = u & -L;
        W a = 0, b = 0;
        const B *p = y.hard + base / 8;
        __builtin_memcpy(&a, p + pos / 8, L / 8);
        unsigned offset = u - pos;
        if (offset) {
            __builtin_memcpy(&b, p + (((pos + L) & (z - 1)) >> 3), L / 8);
            a = (a >> offset) | (b << (L - offset));
        }
        return choose(bits(reinterpret_cast<const B *>(&a), 0), val(-32), val(32));
#endif
    }

    // Signed byte and carry preserve hub sums exactly on replacement.
    struct Sum {
        V a, b;
        inline void inc(V d) {
            V t = plus(a, d);
            V over = sign((a ^ t) & (d ^ t));
            b += over & choose(sign(a), val(-1), val(1));
            a = t;
        }
        inline V limit() const {
            return choose(equal(b, val(0)), hi(a, val(-127)), choose(sign(b), val(-127), val(127)));
        }
    };
};
} // namespace native_search
