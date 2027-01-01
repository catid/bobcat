// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#define BC_INLINE static inline __attribute__((always_inline))
#define BC_KERNEL static __attribute__((noinline))
namespace native_search {
using namespace ::bobcat::fec_detail::native_ldpc;
using B = uint8_t;
using Y = int8_t;
using S = int16_t;
using W = uint64_t;
constexpr int width = BOBCAT_FEC_TU_ISA == 3 ? 64 : BOBCAT_FEC_TU_ISA == 2 ? 32 : 16;
template <class T> struct Lane {
    static constexpr bool byte = sizeof(T) == 1;
#if BOBCAT_FEC_TU_ISA == 0
    using V = int;
    using U = unsigned;
    static constexpr int L = 1;
    BC_INLINE V load(const T *x) { return *x; }
    BC_INLINE void put(T *x, V v) { *x = T(v); }
    BC_INLINE V val(int t) { return t; }
#else
    typedef T V __attribute__((vector_size(width)));
    typedef uint16_t U __attribute__((vector_size(width)));
    static constexpr int L = width / sizeof(T);
    BC_INLINE V load(const T *x) {
        V a;
        __builtin_memcpy(&a, x, width);
        return a;
    }
    BC_INLINE void put(T *x, V a) { __builtin_memcpy(x, &a, width); }
    BC_INLINE V val(int t) { return V{} + T(t); }
#endif
    BC_INLINE V lo(V a, V b) { return a < b ? a : b; }
    BC_INLINE V hi(V a, V b) { return a > b ? a : b; }
    BC_INLINE V mag(V a) {
#if BOBCAT_FEC_TU_ISA == 3
        if constexpr (byte)
            return (V)_mm512_abs_epi8((__m512i)a);
        else
            return (V)_mm512_abs_epi16((__m512i)a);
#elif BOBCAT_FEC_TU_ISA == 2
        if constexpr (byte)
            return (V)_mm256_abs_epi8((__m256i)a);
        else
            return (V)_mm256_abs_epi16((__m256i)a);
#elif BOBCAT_FEC_TU_ISA == 1
        if constexpr (byte)
            return (V)_mm_abs_epi8((__m128i)a);
        else
            return (V)_mm_abs_epi16((__m128i)a);
#elif BOBCAT_FEC_TU_ISA == 4
        if constexpr (byte)
            return (V)vabsq_s8((int8x16_t)a);
        else
            return (V)vabsq_s16((int16x8_t)a);
#elif BOBCAT_FEC_TU_ISA == 5
        if constexpr (byte)
            return (V)wasm_i8x16_abs((v128_t)a);
        else
            return (V)wasm_i16x8_abs((v128_t)a);
#else
        return a < 0 ? -a : a;
#endif
    }
    BC_INLINE V right(V v, int s) {
#if BOBCAT_FEC_TU_ISA == 3 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 1
        if constexpr (byte)
            return V(U(v) >> s) & val(127 >> s);
#endif
        return v >> s;
    }
    BC_INLINE V add(V a, V b) {
        if constexpr (!byte)
            return a + b;
        else {
#if BOBCAT_FEC_TU_ISA == 3
            V t = (V)_mm512_adds_epi8((__m512i)a, (__m512i)b);
#elif BOBCAT_FEC_TU_ISA == 2
            V t = (V)_mm256_adds_epi8((__m256i)a, (__m256i)b);
#elif BOBCAT_FEC_TU_ISA == 1
            V t = (V)_mm_adds_epi8((__m128i)a, (__m128i)b);
#elif BOBCAT_FEC_TU_ISA == 4
            V t = (V)vqaddq_s8((int8x16_t)a, (int8x16_t)b);
#elif BOBCAT_FEC_TU_ISA == 5
            V t = (V)wasm_i8x16_add_sat((v128_t)a, (v128_t)b);
#else
            V t = lo(a + b, 127);
#endif
            return hi(t, val(-127));
        }
    }
    BC_INLINE W signs(V v) {
#if BOBCAT_FEC_TU_ISA == 3
        if constexpr (byte)
            return _mm512_movepi8_mask((__m512i)v);
        else
            return _mm512_movepi16_mask((__m512i)v);
#elif BOBCAT_FEC_TU_ISA == 2
        if constexpr (byte)
            return unsigned(_mm256_movemask_epi8((__m256i)v));
        else {
            __m256i p = _mm256_packs_epi16((__m256i)v, (__m256i)v);
            unsigned t = unsigned(_mm256_movemask_epi8(p));
            return (t & 255u) | ((t >> 8) & 65280u);
        }
#elif BOBCAT_FEC_TU_ISA == 1
        if constexpr (byte)
            return unsigned(_mm_movemask_epi8((__m128i)v));
        else
            return _mm_movemask_epi8(_mm_packs_epi16((__m128i)v, (__m128i)v)) & 255;
#elif BOBCAT_FEC_TU_ISA == 4
        if constexpr (byte) {
            const uint8x16_t w = {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
            uint8x16_t t = vandq_u8((uint8x16_t)vshrq_n_s8((int8x16_t)v, 7), w);
            return vaddv_u8(vget_low_u8(t)) | unsigned(vaddv_u8(vget_high_u8(t))) << 8;
        } else {
            const uint16x8_t w = {1, 2, 4, 8, 16, 32, 64, 128};
            return vaddvq_u16(vandq_u16((uint16x8_t)vshrq_n_s16((int16x8_t)v, 15), w));
        }
#elif BOBCAT_FEC_TU_ISA == 5
        if constexpr (byte)
            return wasm_i8x16_bitmask((v128_t)v);
        else
            return wasm_i16x8_bitmask((v128_t)v);
#else
        return v < 0;
#endif
    }
    BC_INLINE bool negative(V v) {
#if BOBCAT_FEC_TU_ISA == 4
        if constexpr (byte)
            return vminvq_s8((int8x16_t)v) < 0;
        else
            return vminvq_s16((int16x8_t)v) < 0;
#else
        return signs(v) != 0;
#endif
    }
    BC_INLINE void hard(const T *src, B *dst, int n) {
        for (int i = 0; i < n; i += 64) {
            W x = 0;
            for (int j = 0; j < 64; j += L)
                x |= signs(load(src + i + j)) << j;
            __builtin_memcpy(dst + i / 8, &x, 8);
        }
    }
};
// Rounded Q5 Jacobian correction evaluated at even arguments.
// The table is monotone with adjacent differences of at most one.
#define BC_JAC 11, 10, 9, 8, 8, 7, 6, 6, 5, 4, 4, 4, 3, 3, 3, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0
static_assert([]() {
    constexpr int a[32] = {BC_JAC};
    for (int i = 1; i < 32; i++)
        if (a[i] > a[i - 1] || a[i - 1] - a[i] > 1)
            return false;
    return a[31] == 0;
}());
struct Jac : Lane<S> {
    BC_INLINE V jac(V a) {
        V i = lo(a >> 1, val(31));
#if BOBCAT_FEC_TU_ISA == 3
        alignas(64) static constexpr S table[32] = {BC_JAC};
        return (V)_mm512_permutexvar_epi16((__m512i)i, _mm512_load_si512(table));
#else
        alignas(32) static constexpr B lut[32] = {BC_JAC};
#if BOBCAT_FEC_TU_ISA == 2
        auto part = [&](int off) {
            return (V)_mm256_shuffle_epi8(
                _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)(lut + off))), (__m256i)i);
        };
        // Bit four selects the half. Both high bytes hold lut[0] or
        // lut[16] and are discarded after the byte blend.
        auto select = _mm256_slli_epi16((__m256i)i, 3);
        return (V)_mm256_blendv_epi8((__m256i)part(0), (__m256i)part(16), select) & val(255);
#elif BOBCAT_FEC_TU_ISA == 1
        auto part = [&](int off) {
            return (V)_mm_shuffle_epi8(_mm_load_si128((const __m128i *)(lut + off)), (__m128i)i);
        };
        return (i < val(16) ? part(0) : part(16)) & val(255);
#elif BOBCAT_FEC_TU_ISA == 4
        // One 32-byte table. Suppress the high byte of every word.
        auto idx = vorrq_u16((uint16x8_t)i, vdupq_n_u16(0xff00));
        return (V)vqtbl2q_u8(vld1q_u8_x2(lut), (uint8x16_t)idx);
#elif BOBCAT_FEC_TU_ISA == 5
        V a0 = (V)wasm_i8x16_swizzle(wasm_v128_load(lut), (v128_t)i);
        V a1 = (V)wasm_i8x16_swizzle(wasm_v128_load(lut + 16), (v128_t)(i - val(16)));
        return (a0 | a1) & val(255);
#else
        return lut[i];
#endif
#endif
    }
    BC_INLINE V box(V a, V b) {
        // Max column degree 15 and message cap 511 guarantee a+b <= 14816.
        // The lookup indices before saturation differ by min(a,b).
        // Each table step drops by at most one, so this is nonnegative.
        return lo(a, b) + (jac(a + b) - jac(mag(a - b)));
    }
};
#undef BC_JAC

// Each check message has magnitude <= 511. Damping rounds a
// convex combination, so even the signed extrema fit losslessly.
struct Triple10 : Lane<S> {
    struct Three {
        V x, y, z;
    };
    // Keep two low signed residues, skip bit 10, use the two high
    // five-bit fields for the third signed residue. Packing shifts are unsigned.
    BC_INLINE V sign(V a) { return ((a & val(1023)) ^ val(512)) - val(512); }
    BC_INLINE Three unpack(const S *m, int stride) {
        V a = load(m), b = load(m + stride);
        // Scalar V is promoted to int. Truncate both stored words before shifts.
#if BOBCAT_FEC_TU_ISA == 0
        V c = (uint16_t(a) >> 11) | ((uint16_t(b) >> 11) << 5);
#else
        V c = V((U(a) >> 11) | ((U(b) >> 11) << 5));
#endif
#if BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 3 || BOBCAT_FEC_TU_ISA == 4
        // Move bit nine to the sign position, then extend arithmetically.
        return {V(U(a) << 6) >> 6, V(U(b) << 6) >> 6, V(U(c) << 6) >> 6};
#else
        return {sign(a), sign(b), sign(c)};
#endif
    }
    BC_INLINE void pack(S *m, int stride, V x, V y, V z) {
        V a = (x & val(1023)) | V(U(z & val(31)) << 11);
        V b = (y & val(1023)) | V(U(z & val(992)) << 6);
        put(m, a);
        put(m + stride, b);
    }
};
template <class T> struct Update : Lane<T> {
    using Base = Lane<T>;
    using V = typename Base::V;
    using Base::add;
    using Base::byte;
    using Base::hi;
    using Base::L;
    using Base::lo;
    using Base::load;
    using Base::mag;
    using Base::put;
    using Base::right;
    using Base::val;
    struct Three {
        V a, b, c;
    };
    BC_INLINE Three sort3(V a, V b, V c) {
        V x = lo(a, b), y = hi(a, b);
        return {lo(c, x), lo(y, hi(c, x)), hi(c, y)};
    }
    BC_INLINE Three min3(V in_0, V in_1, V in_2, V in_3, V in_4, V in_5) {
        auto u = sort3(mag(in_0), mag(in_1), mag(in_2));
        auto v = sort3(mag(in_3), mag(in_4), mag(in_5));
        V w = hi(u.a, v.a), q = lo(u.b, v.b);
        return {lo(u.a, v.a), lo(w, q), lo(hi(w, q), lo(hi(u.b, v.b), lo(u.c, v.c)))};
    }
    // Both operands are nonnegative magnitudes. One unsigned
    // saturating subtraction implements max(a-b,0).
    BC_INLINE V floor_sub(V a, V b) {
#if BOBCAT_FEC_TU_ISA == 3
        if constexpr (byte)
            return (V)_mm512_subs_epu8((__m512i)a, (__m512i)b);
        else
            return (V)_mm512_subs_epu16((__m512i)a, (__m512i)b);
#elif BOBCAT_FEC_TU_ISA == 2
        if constexpr (byte)
            return (V)_mm256_subs_epu8((__m256i)a, (__m256i)b);
        else
            return (V)_mm256_subs_epu16((__m256i)a, (__m256i)b);
#elif BOBCAT_FEC_TU_ISA == 4
        if constexpr (byte)
            return (V)vqsubq_u8((uint8x16_t)a, (uint8x16_t)b);
        else
            return (V)vqsubq_u16((uint16x8_t)a, (uint16x8_t)b);
#else
        return hi(val(0), a - b);
#endif
    }
    BC_INLINE V pair(V a, V b) { return floor_sub(a, right(floor_sub(val(byte ? 12 : 42), b - a), 2)); }
    BC_INLINE Three corrections(Three q) {
        V t0 = pair(q.a, q.b), t1 = pair(q.b, q.c), t2 = pair(q.a, q.c);
        t0 = floor_sub(t0, right(floor_sub(val(byte ? 13 : 40), q.c - q.a), 3));
        V lim = val(byte ? 56 : 480);
        return {lo(lim, t0), lo(lim, t1), lo(lim, t2)};
    }
    template <int Lift = 0> BC_INLINE V signed_rev(Three q, Three h, V sg, V v, V previous) {
        V w = mag(v);
        V m = w == q.a ? h.b : (w == q.b ? h.c : h.a);
#if BOBCAT_FEC_TU_ISA == 3
        // A sign change counts only if the previous message was nonzero.
        // The unsigned average with zero gives ceil(m/2) for bytes.
        const auto zero = _mm512_setzero_si512();
        const auto direction = (__m512i)(sg ^ v);
        const auto change = (__m512i)previous ^ direction;
        if constexpr (byte) {
            __mmask64 reversed;
            if constexpr (Lift == 256 || Lift == 512) {
                // A zero previous delta must never trigger damping.
                auto flip = _mm512_movm_epi8(_mm512_movepi8_mask(direction));
                reversed = _mm512_cmplt_epi8_mask((__m512i)previous ^ flip, flip);
            } else {
                reversed = _mm512_movepi8_mask(change) & _mm512_cmpneq_epi8_mask((__m512i)previous, zero);
            }
            const auto damped = _mm512_mask_avg_epu8((__m512i)m, reversed, (__m512i)m, zero);
            return (V)_mm512_mask_sub_epi8(damped, _mm512_movepi8_mask(direction), zero, damped);
        } else {
#if defined(__clang__)
            // Test positive and negative explicitly so only the sign masks
            // stay live during the packed three-minimum reduction.
            const auto neg = _mm512_movepi16_mask(direction);
            const auto reversed = (neg & _mm512_cmpgt_epi16_mask((__m512i)previous, zero)) |
                                  (~neg & _mm512_movepi16_mask((__m512i)previous));
#else
            const auto reversed =
                _mm512_movepi16_mask(change) & _mm512_cmpneq_epi16_mask((__m512i)previous, zero);
#endif
            const auto damped =
                _mm512_mask_sub_epi16((__m512i)m, reversed, (__m512i)m, _mm512_srli_epi16((__m512i)m, 2));
            return (V)_mm512_mask_sub_epi16(damped, _mm512_movepi16_mask(direction), zero, damped);
        }
#else
        V neg = (sg ^ v) < val(0) ? val(-1) : val(0);
        V rev = (previous ^ neg) < neg ? val(-1) : val(0);
        m -= rev & right(m, byte ? 1 : 2);
        return (m ^ neg) - neg;
#endif
    }
    BC_INLINE V signed_bp(V rest, V partner, V sg, V v, V previous, bool damp) {
        V m = lo(val(511), Jac::box(mag(partner), rest));
        V hs = (sg ^ v) < val(0) ? -m : m;
        if (!damp)
            return hs;
        // previous-hs is in [-1022,1022]. Signed multiply and round by 1/8
        // rounds ties toward positive infinity including negative inputs.
#if BOBCAT_FEC_TU_ISA == 3
        return hs + V(_mm512_mulhrs_epi16((__m512i)(previous - hs), _mm512_set1_epi16(4096)));
#elif BOBCAT_FEC_TU_ISA == 2
        return hs + V(_mm256_mulhrs_epi16((__m256i)(previous - hs), _mm256_set1_epi16(4096)));
#elif BOBCAT_FEC_TU_ISA == 1
        return hs + V(_mm_mulhrs_epi16((__m128i)(previous - hs), _mm_set1_epi16(4096)));
#elif BOBCAT_FEC_TU_ISA == 4
        return hs + V(vrshrq_n_s16((int16x8_t)(previous - hs), 3));
#elif BOBCAT_FEC_TU_ISA == 5
        return hs + V(wasm_i16x8_q15mulr_sat((v128_t)(previous - hs), wasm_i16x8_splat(4096)));
#else
        return hs + ((previous - hs + 4) >> 3);
#endif
    }
#if BOBCAT_FEC_TU_ISA == 1 || BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
    // The trial message is dead while a row is active. Reuse at most
    // 16 vectors there for input, output and paired check reductions.
    // Keeping the six incidences in loops also bounds the live registers.
#if defined(__clang__)
#define BC_ROW_LOOP _Pragma("clang loop unroll(disable)")
#else
#define BC_ROW_LOOP _Pragma("GCC unroll 1")
#endif
    BC_KERNEL void box_group(T *buffer, V parity, bool damp) {
        BC_ROW_LOOP
        for (int j = 0; j < 3; ++j) {
            V pair = Jac::box(mag(load(buffer + (6 + 2 * j) * L)), mag(load(buffer + (7 + 2 * j) * L)));
            put(buffer + (12 + j) * L, pair);
        }
        BC_ROW_LOOP
        for (int j = 0; j < 3; ++j) {
            V left = load(buffer + (12 + (j + 1) % 3) * L);
            V right_half = load(buffer + (12 + (j + 2) % 3) * L);
            V rest = Jac::box(left, right_half);
            BC_ROW_LOOP
            for (int i = 2 * j; i < 2 * j + 2; ++i) {
                V v = load(buffer + (6 + i) * L), partner = load(buffer + (6 + (i ^ 1)) * L);
                put(buffer + i * L, signed_bp(rest, partner, parity, v, load(buffer + i * L), damp));
            }
        }
    }

    BC_KERNEL void min_group(T *buffer, V parity) {
#if BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
        auto input = [&](int j) { return load(buffer + (6 + j) * L); };
        Three minima = min3(input(0), input(1), input(2), input(3), input(4), input(5));
#else
        V a = val(byte ? 127 : 32767), b = a, c = a;
        BC_ROW_LOOP
        for (int j = 0; j < 6; ++j) {
            V w = mag(load(buffer + (6 + j) * L)), e = hi(w, a);
            c = lo(c, hi(e, b));
            b = lo(b, e);
            a = lo(a, w);
        }
        Three minima{a, b, c};
#endif
        Three h = corrections(minima);
        BC_ROW_LOOP
        for (int j = 0; j < 6; ++j) {
            V v = load(buffer + (6 + j) * L);
            put(buffer + j * L, signed_rev(minima, h, parity, v, load(buffer + j * L)));
        }
    }

    // Separate the packed inputs from the six cyclic address calculations
    // and the box update on the sixteen-register AVX2 tier.
#if BOBCAT_FEC_TU_ISA == 2
    BC_KERNEL void unpack_row(const S *msg, int z, S *buffer) {
#else
    BC_INLINE void unpack_row(const S *msg, int z, S *buffer) {
        BC_ROW_LOOP
#endif
        for (int j = 0; j < 2; ++j) {
            auto values = Triple10::unpack(msg + 2 * j * z, z);
            put(buffer + (3 * j) * L, values.x);
            put(buffer + (3 * j + 1) * L, values.y);
            put(buffer + (3 * j + 2) * L, values.z);
        }
    }
    template <bool Box, bool Pack>
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((optimize("no-tree-loop-im", "no-move-loop-invariants", "no-code-hoisting")))
#endif
    BC_KERNEL void stripe(T *__restrict x, T *__restrict msg, const Link *__restrict u, int z, bool chain,
                          bool damp, T *__restrict buffer) {
        static_assert(!byte || (!Box && !Pack));
        static_assert(16 * width <= 1024);
        BC_ROW_LOOP
        for (int i = 0; i < z; i += L) {
            if constexpr (Pack)
                unpack_row(msg + i, z, buffer);
            V parity = val(0);
#if BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
#pragma GCC unroll 6
#else
            BC_ROW_LOOP
#endif
            for (int j = 0; j < 6; ++j) {
                uint32_t off = u[j].src;
                if constexpr (Pack)
                    off = (off & 0x3ffffu) + (((off >> 18) + i) & 511u);
                else
                    off += i;
                if constexpr (!Pack)
                    put(buffer + j * L, load(msg + j * z + i));
                V v;
#if BOBCAT_FEC_TU_ISA == 2
                if constexpr (byte)
                    v = hi(val(-127), (V)_mm256_subs_epi8((__m256i)load(x + off), (__m256i)load(buffer + j * L)));
                else
#elif BOBCAT_FEC_TU_ISA == 4
                if constexpr (byte)
                    v = hi(val(-127), (V)vqsubq_s8((int8x16_t)load(x + off), (int8x16_t)load(buffer + j * L)));
                else
#endif
                    v = add(load(x + off), -load(buffer + j * L));
                put(buffer + (6 + j) * L, v);
                parity ^= v;
            }
            if constexpr (Box)
                box_group(buffer, parity, damp);
            else
                min_group(buffer, parity);
#if BOBCAT_FEC_TU_ISA == 2 || BOBCAT_FEC_TU_ISA == 4
#pragma GCC unroll 6
#else
            BC_ROW_LOOP
#endif
            for (int j = 0; j < 6; ++j) {
                V v = load(buffer + (6 + j) * L), m = load(buffer + j * L);
                V y = add(v, m);
                T *dst = x + u[j].dst + i;
                put(dst, y);
                if ((!chain || j >= 2) && (!Pack || i < 64))
                    put(dst + z, y);
                if constexpr (!Pack)
                    put(msg + i + j * z, byte ? y - v : m);
            }
            if constexpr (Pack) {
                BC_ROW_LOOP
                for (int j = 0; j < 2; ++j) {
                    auto *src = buffer + 3 * j * L;
                    Triple10::pack(msg + i + 2 * j * z, z, load(src), load(src + L), load(src + 2 * L));
                }
            }
        }
    }
#undef BC_ROW_LOOP
#else
    template <bool Box, bool Pack, bool Chain, int Lift = 0>
#if defined(__GNUC__) && !defined(__clang__)
    __attribute__((optimize("no-tree-loop-im", "no-move-loop-invariants")))
#endif
    BC_KERNEL void row(T *__restrict x, T *__restrict msg, const Link *__restrict u, int z, bool damp) {
        static_assert(!byte || (!Box && !Pack));
        if constexpr (Lift)
            z = Lift;
        for (int i = 0; i < z; i += L) {
            V a0, a1, a2, a3, a4, a5;
            if constexpr (Pack) {
                auto a = Triple10::unpack(msg + i, z), b = Triple10::unpack(msg + i + 2 * z, z);
                a0 = a.x;
                a1 = a.y;
                a2 = a.z;
                a3 = b.x;
                a4 = b.y;
                a5 = b.z;
            } else {
                a0 = load(msg + i);
                a1 = load(msg + i + z);
                a2 = load(msg + i + 2 * z);
                a3 = load(msg + i + 3 * z);
                a4 = load(msg + i + 4 * z);
                a5 = load(msg + i + 5 * z);
            }
            auto read = [&](int e, V previous) {
                // Pack uses contiguous Z+64 slots. Source has slot*stride + shift.
                uint32_t off = u[e].src;
                if constexpr (Pack) {
                    uint32_t base = off & 0x3ffffu, rel = off >> 18;
                    off = base + ((rel + i) & 511u);
                } else
                    off += i;
#if BOBCAT_FEC_TU_ISA == 3
                if constexpr (byte)
                    return hi(val(-127), (V)_mm512_subs_epi8((__m512i)load(x + off), (__m512i)previous));
#endif
                return add(load(x + off), -previous);
            };
            V in_0 = read(0, a0), in_1 = read(1, a1), in_2 = read(2, a2), in_3 = read(3, a3),
              in_4 = read(4, a4), in_5 = read(5, a5);
            V sg = (in_0 ^ in_1) ^ (in_2 ^ in_3) ^ (in_4 ^ in_5);
            auto write = [&](int e, V v, V m) {
                V y = add(v, m);
                T *dst = x + u[e].dst + i;
                put(dst, y);
                if ((!Chain || e >= 2) && (!Pack || i < 64))
                    put(dst + z, y);
                if constexpr (byte)
                    m = y - v;
                if constexpr (!Pack)
                    put(msg + i + e * z, m);
                return m;
            };
            V m0, m1, m2, m3, m4, m5;
            if constexpr (Box) {
                V p01 = Jac::box(mag(in_0), mag(in_1)), p23 = Jac::box(mag(in_2), mag(in_3)),
                  p45 = Jac::box(mag(in_4), mag(in_5));
                V r0 = Jac::box(p23, p45), r2 = Jac::box(p01, p45), r4 = Jac::box(p01, p23);
                m0 = write(0, in_0, signed_bp(r0, in_1, sg, in_0, a0, damp));
                m1 = write(1, in_1, signed_bp(r0, in_0, sg, in_1, a1, damp));
                m2 = write(2, in_2, signed_bp(r2, in_3, sg, in_2, a2, damp));
                m3 = write(3, in_3, signed_bp(r2, in_2, sg, in_3, a3, damp));
                m4 = write(4, in_4, signed_bp(r4, in_5, sg, in_4, a4, damp));
                m5 = write(5, in_5, signed_bp(r4, in_4, sg, in_5, a5, damp));
            } else {
                auto q = min3(in_0, in_1, in_2, in_3, in_4, in_5), h = corrections(q);
                m0 = write(0, in_0, signed_rev<Lift>(q, h, sg, in_0, a0));
                m1 = write(1, in_1, signed_rev<Lift>(q, h, sg, in_1, a1));
                m2 = write(2, in_2, signed_rev<Lift>(q, h, sg, in_2, a2));
                m3 = write(3, in_3, signed_rev<Lift>(q, h, sg, in_3, a3));
                m4 = write(4, in_4, signed_rev<Lift>(q, h, sg, in_4, a4));
                m5 = write(5, in_5, signed_rev<Lift>(q, h, sg, in_5, a5));
            }
            if constexpr (Pack) {
                Triple10::pack(msg + i, z, m0, m1, m2);
                Triple10::pack(msg + i + 2 * z, z, m3, m4, m5);
            }
        }
    }
#endif
};

} // namespace native_search
