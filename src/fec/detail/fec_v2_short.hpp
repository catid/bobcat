// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace bobcat::fec_detail::v2short {

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i8  = int8_t;
using i16 = int16_t;

inline constexpr int kMaxN = BOBCAT_MAX_BLOCK <= 256 ? 256 : 640;
inline constexpr int kPeriod = BOBCAT_MAX_BLOCK <= 256 ? 256 : 2080;
inline constexpr int kWords = kMaxN / 64;
inline constexpr int kBytes = kMaxN / 8;
inline constexpr int kMaxT = kMaxN;

// Match DualOsd::run on GCC AVX2. Keep its integer helpers inlined
// across both target contexts to avoid ISA-specific weak definitions.
#if defined(__GNUC__) && !defined(__clang__) && defined(__AVX2__) && !defined(__AVX512F__)
#define BOBCAT_OSD_INLINE __attribute__((always_inline, target("general-regs-only")))
#else
#define BOBCAT_OSD_INLINE
#endif
BOBCAT_OSD_INLINE static constexpr int bit_bytes(const u8 *buf, int i) noexcept {
    return (buf[i >> 3] >> (i & 7)) & 1;
}
inline constexpr void flip_bit(u8 *buf, int i) noexcept {
    buf[i >> 3] ^= u8(1u << (i & 7));
}
inline constexpr int parity32(u32 a) noexcept {
    return __builtin_parity(a);
}
// All callers remove zero before scanning. Keep BMI1 out of the
// baseline translation unit, including compiler encodings of rep bsf.
BOBCAT_OSD_INLINE inline constexpr int ctz64(u64 x) noexcept {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    if (!__builtin_is_constant_evaluated()) {
        u64 i;
        __asm__("bsf{q %1, %0| %0, %1}" : "=r"(i) : "r"(x) : "cc");
        return int(i);
    }
#endif
    return __builtin_ctzll(x);
}
BOBCAT_OSD_INLINE inline constexpr int ctz32(u32 x) noexcept {
    return ctz64(x);
}
inline constexpr int msb64(u64 x) noexcept {
    return 63 - __builtin_clzll(x);
}
inline constexpr int gcd_i(int a, int b) noexcept {
    while (b) { int c = a % b; a = b; b = c; }
    return a;
}
// Keep the helper local to its caller across scalar and SIMD translation units.
__attribute__((always_inline))
inline int stride_n(int n) noexcept {
    if (n <= 1) return 1;
    int s = (618034ULL * n / 1000000) | 1;
    if (s >= n) s = 1;
    while (gcd_i(n, s) != 1) { s += 2; if (s >= n) s = 1; }
    return s;
}

// Only n <= 96 may need more than 40 check bits. Avoid wide variable
// shifts so freestanding wasm never needs compiler runtime imports.
#if defined(__SIZEOF_INT128__)
using Checks = __uint128_t;
BOBCAT_OSD_INLINE inline Checks join_checks(u64 lo, u64 hi) noexcept {
    return Checks(lo) | (Checks(hi) << 64);
}
BOBCAT_OSD_INLINE inline u64 upper(Checks x) noexcept { return u64(x >> 64); }
BOBCAT_OSD_INLINE inline void clear_first(Checks &x) noexcept { x &= x - 1; }
#else
// Short algebraic codes use up to 79 checks, including on 32-bit targets.
struct Checks {
    u64 lo, hi;
    Checks() = default;
    Checks(u64 low, u64 high = 0) noexcept : lo(low), hi(high) {}
    explicit operator bool() const noexcept { return (lo | hi) != 0; }
    explicit operator u64() const noexcept { return lo; }
    explicit operator u32() const noexcept { return u32(lo); }
    explicit operator u8() const noexcept { return u8(lo); }
    bool operator==(const Checks &b) const noexcept = default;
    Checks operator&(Checks b) const noexcept { return {lo & b.lo, hi & b.hi}; }
    Checks operator|(Checks b) const noexcept { return {lo | b.lo, hi | b.hi}; }
    Checks operator^(Checks b) const noexcept { return {lo ^ b.lo, hi ^ b.hi}; }
    void operator^=(Checks b) noexcept { *this = *this ^ b; }
    void operator|=(Checks b) noexcept { *this = *this | b; }
    // The encoder, scorer and fingerprint consume 1, 8 and 32 bits.
    void operator>>=(unsigned bits) noexcept {
        lo = (lo >> bits) | (hi << (64 - bits));
        hi >>= bits;
    }
};
inline Checks join_checks(u64 lo, u64 hi) noexcept { return {lo, hi}; }
inline u64 upper(Checks x) noexcept { return x.hi; }
inline void clear_first(Checks &x) noexcept {
    u64 &word = x.lo ? x.lo : x.hi;
    word &= word - 1;
}
#endif
BOBCAT_OSD_INLINE inline Checks unit(int i) noexcept {
    u64 b = u64(1) << (i & 63);
    return i < 64 ? Checks(b) : join_checks(0, b);
}
BOBCAT_OSD_INLINE inline int first(Checks x) noexcept {
    return u64(x) ? ctz64(u64(x)) : 64 + ctz64(upper(x));
}
struct FwhtPlan {
    int n, k, period;
    u16 col[kPeriod], sys_pos[16];
};
struct AlgPlan {
    int n, k, p;
    u64 lo[kMaxN];
    u16 hi[96];
    BOBCAT_OSD_INLINE Checks column(int i) const noexcept {
        return join_checks(lo[i], i < 96 ? hi[i] : 0);
    }
    void set(int i, Checks c) noexcept {
        lo[i] = u64(c);
        if (i < 96) hi[i] = u16(upper(c));
    }
    u16 sys_perm[kMaxN];
};
#undef BOBCAT_OSD_INLINE
struct TrellisPlan {
    int n, k, t, v, s, mask, r, m, g[8], period;
    bool terminated;
    u16 base[kMaxT + 1], seam[kPeriod];
    u8 legs[kMaxT], col[kMaxT], sym[64], hi[32];
    __attribute__((always_inline)) int lut(int i) const { return sym[i & 63] ^ hi[i >> 6]; }
    __attribute__((always_inline)) int symbol(int x) const {
        return lut((x & mask) >> 1) ^ ((-((x ^ (x >> v)) & 1)) & ((1 << m) - 1));
    }
    bool scale_repeats() const { return period < n; }
    int mother_slot(int j) const {
        const int cutoff = n - n % period;
        if (j < cutoff) return j % period;
        int tail = j - cutoff;
        return (tail % t) * m + tail / t;
    }
};
void build_fwht_plan(int n, int k, FwhtPlan &w) noexcept;
void build_alg_plan(int n, int k, AlgPlan &w) noexcept;
void build_trellis_plan(int n, int k, TrellisPlan &w) noexcept;
void trellis_encode(const TrellisPlan &w, const u8 *msg, u8 *cw, bool repeat = true) noexcept;
bool trellis_inverse(const TrellisPlan &w, const u8 *hard, u8 *msg) noexcept;
inline bool trellis_has_dual_osd(int n, int k, int period) noexcept {
    return n <= 256 && period == n && k > 0 && k < n && (n - k) <= 64;
}
inline constexpr size_t trellis_dual_h_offset() noexcept {
    return (sizeof(TrellisPlan) + 7u) & ~size_t(7u);
}
bool build_trellis_dual_h_with_buf(const TrellisPlan &w, u64 *H_col, u64 (*G)[4]) noexcept;
bool build_trellis_dual_h(const TrellisPlan &w, u64 *H_col) noexcept;
size_t cache_bytes(int n, int k) noexcept;
void encode(int n, int k, const u8 *msg, u8 *cw, const u8 *payload = nullptr) noexcept;
template<class Add> void fingerprint(int n, int k, Add sink, u8 *cache) noexcept {
    // Keep one instance of the common fingerprint mixer across all wires.
    auto add = [&](u32 word) __attribute__((noinline)) { sink(word); };
    const auto e = v2::classify(n,k);
    // Plan initialization can keep the same tables used by the mixer.
    // Clear padding and unused entries before exporting their byte image.
    auto prepare = [&](auto &w, auto init) {
        if (cache) __builtin_memset(&w, 0, sizeof(w));
        init(n, k, w);
        if (cache) __builtin_memcpy(cache, &w, sizeof(w));
    };
    add(stride_n(n));
    if (e == v2::Engine::Fwht) {
        FwhtPlan w;
        prepare(w, build_fwht_plan);
        for (int i=0;i<w.period;++i) add(w.col[i]);
    } else if (e == v2::Engine::Algebraic) {
        AlgPlan w;
        prepare(w, build_alg_plan);
        for (int i=0;i<n;++i) {
            add(w.sys_perm[i]);
            Checks x = w.column(i);
            for(int j=0;j<w.p;j+=32,x>>=32) add(u32(x));
        }
    } else if (e == v2::Engine::Trellis) {
        TrellisPlan w;
        prepare(w, build_trellis_plan);
        if (cache && trellis_has_dual_osd(w.n, w.k, w.period)) {
            if (trellis_dual_h_offset() > sizeof(TrellisPlan))
                __builtin_memset(cache + sizeof(TrellisPlan), 0, trellis_dual_h_offset() - sizeof(TrellisPlan));
            u64 dual_h[256]{};
            build_trellis_dual_h(w, dual_h);
            __builtin_memcpy(cache + trellis_dual_h_offset(), dual_h, size_t(w.n) * sizeof(u64));
        }
        add(w.period);
        add(w.terminated);
        for(int j=0;j<w.m;++j) add(w.g[j]);
        for(int i=0;i<w.t;++i) {add(w.legs[i]); add(w.col[i]);}
    }
}
} // namespace bobcat::fec_detail::v2short
