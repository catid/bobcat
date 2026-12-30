/*
 * Bobcat (BOBCAT_1.0) — Universal Homogeneous (`crc_init = 0`) 2-Family Bit-FEC Wire (`wire/rc3`)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Clean 5-Regime Dispatch Across ALL `1 <= k_bits <= n_bits <= 65,536`:
 *   1. `k_bits == n_bits` (`n_bits >= 1`): Direct identity copy (`0` parity bits).
 *   2. `k_bits == 1` (`n_bits >= 2`): Exact `n_bits`-bit repetition (optimal ML).
 *   3. `2 <= k_bits < n_bits <= 96` (`4,465` pairs): Zero-table shortened/extended `eBCH`
 *      synthesized on the fly from `5` primitive polynomials (`0x0B`, `0x13`, `0x25`, `0x43`, `0x83`),
 *      overall even-parity row (omitted at exact Hamming `m == deg, n < 2^deg`), deterministic
 *      full-rank basis completion, and Ramsey (1970) coprime stride interleaver.
 *   4. `97 <= n_bits <= 1,024` (`2 <= k_bits < n_bits`): Homogeneous `wire/rc3` zero-tail
 *      trellis (`o14_wire_rc1` + Change 1 `n < m*t` + Change 2 `anchor_drop = 0` keeping
 *      weight-9 `g_1 = 06747_8` unpunctured at `v = 11` + `smooth_crc_mid` high-rate `R = 3/4..7/8`
 *      CRC/boundary-puncture ramp, plus seamless extreme low-rate `k < ceil(n/8)` and extreme
 *      high-rate `k > floor(7n/8)` coverage).
 *      `wire_params(n, k)` is cleanly modularized here for drop-in parameter updates.
 *   5. `n_bits > 1,024` (`2 <= k_bits < n_bits <= 65,536`): Balanced sub-block split
 *      `S = (n_bits + 1023) / 1024`, `n_i in [512, 1024]`, `k_i = floor((i+1)*K/S) - floor(i*K/S)`,
 *      globally interleaved across `n_bits` with `stride_u32(n_bits)`.
 *
 * Statutory Prior-Art Provenance (`100% <= 31 Dec 2005`):
 *   - Hocquenghem (1959), Bose & Ray-Chaudhuri (1960), Wagner (1966), Forney (1966),
 *     Viterbi (1967), Ramsey (1970), Odenwalder (1970), Larsen (1973),
 *     Yasuda-Kashiki-Hirata (1984), Hagenauer (1988), Fossorier & Lin (1995/2004 BMA),
 *     Johannesson & Zigangirov (1999).
 */

#ifndef BOBCAT_FEC_WIRE_RC2_HPP
#define BOBCAT_FEC_WIRE_RC2_HPP

#include <stddef.h>
#include <stdint.h>

#ifndef BOBCAT_WIRE_TU_NS
#define BOBCAT_WIRE_TU_NS wire_default
#endif

#if defined(__GNUC__) && !defined(__clang__) && (defined(__aarch64__) || defined(__AVX512F__))
#define BOBCAT_WIRE_SCALAR_FN __attribute__((optimize("no-tree-vectorize", "no-tree-slp-vectorize")))
#else
#define BOBCAT_WIRE_SCALAR_FN
#endif

namespace bobcat::fec::BOBCAT_WIRE_TU_NS {
namespace {

inline constexpr uint32_t kMaxTotalBits = 65536u;
inline constexpr int kShortEbchMaxN = 96;
inline constexpr int kZtMinN = 97;
inline constexpr int kMaxBlockN = 1024;
inline constexpr int kMaxCoreK = 896;
inline constexpr int kMaxHighK = 1022;
inline constexpr int kMaxV = 11;
inline constexpr int kMaxHighV = 8;
inline constexpr int kMaxR = 7;
inline constexpr int kMaxCoreT = kMaxCoreK + kMaxV + kMaxR; // 914
inline constexpr int kMaxK = kMaxCoreK;
inline constexpr int kMaxT = kMaxCoreT;
inline constexpr int kMaxHighT = kMaxHighK + kMaxHighV + 4; // 1034
inline constexpr unsigned kCrcInit = 0u;

constexpr bool params_valid(uint32_t n_bits, uint32_t k_bits) noexcept {
    return (n_bits >= 1u) && (n_bits <= kMaxTotalBits) &&
           (k_bits >= 1u) && (k_bits <= n_bits);
}

constexpr bool slim_zt_shape_supported(uint32_t n_bits, uint32_t k_bits) noexcept {
    if (!params_valid(n_bits, k_bits) || n_bits > static_cast<uint32_t>(kMaxBlockN)) {
        return false;
    }
    if (k_bits == n_bits || k_bits == 1u) {
        return true;
    }
    return (n_bits >= static_cast<uint32_t>(kZtMinN)) &&
           (k_bits <= static_cast<uint32_t>(kMaxCoreK));
}

namespace formula {

constexpr int min2(int a, int b) noexcept { return (a < b) ? a : b; }
constexpr int max2(int a, int b) noexcept { return (a > b) ? a : b; }

constexpr uint32_t gcd_u32(uint32_t a, uint32_t b) noexcept {
    while (b != 0u) {
        const uint32_t r = a % b;
        a = b;
        b = r;
    }
    return a;
}

constexpr uint32_t stride_u32(uint32_t n) noexcept {
    if (n <= 1u) return 1u;
    uint32_t s = static_cast<uint32_t>((618034ULL * uint64_t(n)) / 1000000ULL) | 1u;
    if (s >= n) s = 1u;
    while (gcd_u32(s, n) != 1u) {
        s += 2u;
        if (s >= n) s = 1u;
    }
    return s;
}

constexpr int stride(int n) noexcept {
    return (n <= 1) ? 1 : static_cast<int>(stride_u32(static_cast<uint32_t>(n)));
}

constexpr bool is_core_zt_rc2_domain(int n, int k) noexcept {
    return (n >= kZtMinN) && (n <= kMaxBlockN) &&
           (k >= 2) && (k <= kMaxCoreK) &&
           (n <= 8 * k) && (8 * k <= 7 * n);
}

struct Generators {
    uint16_t g[8];
};

constexpr uint16_t reverse_bits(uint16_t x, int len) noexcept {
    uint16_t y = 0u;
    for (int i = 0; i < len; ++i) {
        y = static_cast<uint16_t>(y * 2u + (x & 1u));
        x >>= 1u;
    }
    return y;
}

constexpr Generators generators(int v, int m) noexcept {
    if (v <= 1)  return {{03, 03, 03, 03, 03, 03, 03, 03}};
    if (v == 2)  return (m == 2) ? Generators{{05, 07, 0, 0, 0, 0, 0, 0}} : Generators{{05, 07, 07, 07, 05, 07, 05, 07}};
    if (v == 3)  return (m == 2) ? Generators{{015, 017, 0, 0, 0, 0, 0, 0}} : Generators{{013, 015, 015, 017, 015, 017, 013, 017}};
    if (v == 4)  return {{023, 035, 0, 0, 0, 0, 0, 0}};
    if (v == 5)  return {{053, 075, 0, 0, 0, 0, 0, 0}};
    if (v == 6)  return {{0133, 0171, 0, 0, 0, 0, 0, 0}};
    if (v == 7)  return {{0247, 0371, 0, 0, 0, 0, 0, 0}};
    if (v == 8)  return {{0561, 0753, 0, 0, 0, 0, 0, 0}};
    if (v == 9)  return {{01131, 01537, 0, 0, 0, 0, 0, 0}};
    if (v == 10) return {{02473, 03217, 0, 0, 0, 0, 0, 0}};
    // v == 11 (Odenwalder 1970 / Larsen 1973)
    if (m == 2) return {{04325, 06747, 0, 0, 0, 0, 0, 0}};
    if (m == 3) return {{04767, 05723, 06265, 0, 0, 0, 0, 0}};
    if (m == 6) return {{04767, 05723, 06265, 07455, 04325, 06747, 0, 0}};
    if (m == 8) {
        return {{04767, 05723, 06265, 07455,
                 reverse_bits(04767, v + 1), reverse_bits(05723, v + 1),
                 reverse_bits(06265, v + 1), reverse_bits(07455, v + 1)}};
    }
    return {{04767, 05723, 06265, 07455, 0, 0, 0, 0}};
}

constexpr unsigned polynomial(int r) noexcept {
    return (r == 0) ? 0u : (r == 1) ? 3u : (r == 2) ? 5u : (r == 3) ? 9u :
           (r == 4) ? 29u : (r == 5) ? 53u : (r == 6) ? 111u : 197u;
}

// Change 1 (`wire/rc2`): exact-multiple `<` boundary.
constexpr int multiplicity_rc2(int n, int t) noexcept {
    return (n < 2 * t) ? 2 :
           (n < 3 * t) ? 3 :
           (n < 4 * t) ? 4 :
           (n < 6 * t) ? 6 : 8;
}

constexpr int zt_core_checks(int n, int k, int v) noexcept {
    const int s = n - k - v;
    if (s <= 0) return 0;
    int r = (s <= 3) ? 1 : (s <= 8) ? 2 : (s <= 14) ? 3 : (s <= 19) ? 4 :
            (s <= 26) ? 5 : (s <= 60) ? ((k >= 160) ? 6 : 5) :
            ((s <= 80 || 2 * k > n || k <= 160) ? 6 : 7);
    if (k <= 56 && s >= 56 && s <= 96) r = min2(r, 5);
    else if (k <= 72 && s <= 60) r = min2(r, 3);
    else if (k <= 96) r = min2(r, 4);
    // `wire/rc3` (`smooth_crc_mid`): +1 CRC check inside `3/5 < D/T < 4/5` for `R >= 7/10`.
    const int t0 = k + r + v;
    const int d0 = 2 * t0 - n;
    if (n > 96 && 10 * k >= 7 * n && 5 * d0 > 3 * t0 && 5 * d0 < 4 * t0) {
        r = min2(7, r + 1);
    }
    return r;
}

// Modularized `ZtWireParams` (`97 <= n <= 1,024`) so any future `rc3` rate-table tweak
// drops into this single pure function without touching decoders or public headers.
struct ZtWireParams {
    int v;
    int r;
    int m;
    int stride_s;
    int anchor_drop; // leg omitted when m == 2 and !alternate
};

constexpr ZtWireParams wire_params(int n, int k) noexcept {
    const int p = n - k;
    const int v = (k > kMaxCoreK) ? min2(kMaxHighV, p) : min2(kMaxV, p);
    const int s = p - v;
    int r = 0;
    if (s > 0) {
        if (8 * k > 7 * n) {
            if (s > 3) {
                const int cap = (k > kMaxCoreK) ? min2(4, s / 2) : (s / 2);
                r = min2(zt_core_checks(n, k, v), cap);
            }
        } else {
            r = min2(zt_core_checks(n, k, v), s);
        }
    }
    const int t = k + r + v;
    const int m = multiplicity_rc2(n, t);
    // Change 2 (`wire/rc2`): `anchor_drop = 0` on `n >= 97` keeps weight-9 `g_1 = 06747_8` unpunctured.
    const int anchor_drop = 0;
    return ZtWireParams{v, r, m, stride(n), anchor_drop};
}

constexpr unsigned bit_u64(const uint64_t *u, int i) noexcept {
    return static_cast<unsigned>((u[i >> 6] >> (i & 63)) & 1ULL);
}

inline unsigned bit_bytes(const uint8_t *buf, uint32_t i) noexcept {
    return static_cast<unsigned>((buf[i >> 3u] >> (i & 7u)) & 1u);
}

inline void set_bit_bytes(uint8_t *buf, uint32_t i, unsigned b) noexcept {
    const uint8_t m = static_cast<uint8_t>(1u << (i & 7u));
    if (b & 1u) buf[i >> 3u] |= m;
    else        buf[i >> 3u] &= static_cast<uint8_t>(~m);
}

constexpr unsigned parity16(unsigned a) noexcept {
    a ^= a >> 8u;
    a ^= a >> 4u;
    a ^= a >> 2u;
    a ^= a >> 1u;
    return a & 1u;
}

inline constexpr uint8_t kWireDeBruijnCtz64[64] = {
     0u,  1u, 48u,  2u, 57u, 49u, 28u,  3u,
    61u, 58u, 50u, 42u, 38u, 29u, 17u,  4u,
    62u, 55u, 59u, 36u, 53u, 51u, 43u, 22u,
    45u, 39u, 33u, 30u, 24u, 18u, 12u,  5u,
    63u, 47u, 56u, 27u, 60u, 41u, 37u, 16u,
    54u, 35u, 52u, 21u, 44u, 32u, 23u, 11u,
    46u, 26u, 40u, 15u, 34u, 20u, 31u, 10u,
    25u, 14u, 19u,  9u, 13u,  8u,  7u,  6u
};

inline int ctz64_wire(uint64_t x) noexcept {
#if defined(__x86_64__) || defined(_M_X64)
    const uint64_t lsb = x & (uint64_t{0} - x);
    uint64_t idx = (lsb * 0x03F79D71B4CB0A89ULL) >> 58u;
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(idx));
#endif
    return static_cast<int>(kWireDeBruijnCtz64[idx]);
#else
    return __builtin_ctzll(x);
#endif
}

inline constexpr uint8_t kWireDeBruijnMsb64[64] = {
     0u, 47u,  1u, 56u, 48u, 27u,  2u, 60u,
    57u, 49u, 41u, 37u, 28u, 16u,  3u, 61u,
    54u, 58u, 35u, 52u, 50u, 42u, 21u, 44u,
    38u, 32u, 29u, 23u, 17u, 11u,  4u, 62u,
    46u, 55u, 26u, 59u, 40u, 36u, 15u, 53u,
    34u, 51u, 20u, 43u, 31u, 22u, 10u, 45u,
    25u, 39u, 14u, 33u, 19u, 30u,  9u, 24u,
    13u, 18u,  8u, 12u,  7u,  6u,  5u, 63u
};

inline int msb64_wire(uint64_t x) noexcept {
    x |= x >> 1u;
    x |= x >> 2u;
    x |= x >> 4u;
    x |= x >> 8u;
    x |= x >> 16u;
    x |= x >> 32u;
    uint64_t idx = (x * 0x03F79D71B4CB0A89ULL) >> 58u;
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(idx));
#endif
    return static_cast<int>(kWireDeBruijnMsb64[idx]);
}

} // namespace formula

// ============================================================================
// Short Family (`2 <= k < n <= 96`): Zero-Table Shortened/Extended `eBCH`
// ============================================================================

struct EbchShortCode {
    int      n;
    int      k;
    int      m;
    int      pw;
    uint8_t  sys_perm[kShortEbchMaxN];
    uint64_t r_words[kShortEbchMaxN][2]; // systematic parity rows (`k <= 95, m <= 94`)
};

BOBCAT_WIRE_SCALAR_FN inline void zero_bytes_wire(void *dst, size_t n) noexcept {
    uint8_t *p = static_cast<uint8_t *>(dst);
#if defined(__GNUC__) || defined(__clang__)
    __asm__ volatile("" : "+r"(p) : : "memory");
#endif
#if defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
#endif
    for (size_t i = 0; i < n; ++i) {
        p[i] = 0u;
    }
}

#if !defined(BOBCAT_SLIM_ZT)
struct ShortBchRawConst {
    uint8_t  stride_tbl[kShortEbchMaxN + 1];
    uint8_t  deg36_off[4];
    uint8_t  deg36_cnt[4];
    uint64_t deg36_r0[120];
    uint8_t  deg7_cnt;
    uint64_t deg7_r[128][2];

    consteval ShortBchRawConst() noexcept
        : stride_tbl{}, deg36_off{}, deg36_cnt{}, deg36_r0{}, deg7_cnt(0u), deg7_r{} {
        for (int n = 0; n <= kShortEbchMaxN; ++n) {
            stride_tbl[n] = static_cast<uint8_t>(formula::stride(n));
        }
        int cur_off = 0;
        const int degs[4] = {3, 4, 5, 6};
        const unsigned prims[4] = {0x0Bu, 0x13u, 0x25u, 0x43u};
        for (int di = 0; di < 4; ++di) {
            const int deg = degs[di];
            const unsigned prim = prims[di];
            const int qm1 = (1 << deg) - 1;
            uint8_t exp_tbl[256]{};
            unsigned cur = 1u;
            for (int i = 0; i < qm1; ++i) {
                exp_tbl[i] = static_cast<uint8_t>(cur);
                exp_tbl[i + qm1] = static_cast<uint8_t>(cur);
                cur <<= 1u;
                if (cur & (1u << deg)) cur ^= prim;
            }
            deg36_off[di] = static_cast<uint8_t>(cur_off);
            uint8_t used[128]{};
            int cnt = 0;
            for (int e = 1; e < qm1; e += 2) {
                if (used[e]) continue;
                int ce = e, csz = 0;
                while (!used[ce]) {
                    used[ce] = 1u;
                    ++csz;
                    ce <<= 1;
                    if (ce >= qm1) ce -= qm1;
                }
                uint64_t rb[8]{};
                int pwr = 0;
                for (int j = 0; j < qm1; ++j) {
                    unsigned val = exp_tbl[pwr];
                    pwr += e;
                    if (pwr >= qm1) pwr -= qm1;
                    const uint64_t jb = uint64_t{1} << j;
                    for (int b = 0; b < deg; ++b) {
                        if ((val >> b) & 1u) rb[b] |= jb;
                    }
                }
                for (int bit = 0; bit < csz; ++bit) {
                    deg36_r0[cur_off + cnt++] = rb[bit];
                }
            }
            deg36_cnt[di] = static_cast<uint8_t>(cnt);
            cur_off += cnt;
        }
        {
            constexpr int deg = 7;
            constexpr unsigned prim = 0x83u;
            constexpr int qm1 = 127;
            uint8_t exp_tbl[256]{};
            unsigned cur = 1u;
            for (int i = 0; i < qm1; ++i) {
                exp_tbl[i] = static_cast<uint8_t>(cur);
                exp_tbl[i + qm1] = static_cast<uint8_t>(cur);
                cur <<= 1u;
                if (cur & (1u << deg)) cur ^= prim;
            }
            uint8_t used[128]{};
            int cnt = 0;
            for (int e = 1; e < qm1; e += 2) {
                if (used[e]) continue;
                int ce = e, csz = 0;
                while (!used[ce]) {
                    used[ce] = 1u;
                    ++csz;
                    ce <<= 1;
                    if (ce >= qm1) ce -= qm1;
                }
                uint64_t r0_b[8]{}, r1_b[8]{};
                int pwr = 0;
                for (int j = 0; j < 64; ++j) {
                    unsigned val = exp_tbl[pwr];
                    pwr += e;
                    if (pwr >= qm1) pwr -= qm1;
                    const uint64_t jb = uint64_t{1} << j;
                    for (int b = 0; b < deg; ++b) {
                        if ((val >> b) & 1u) r0_b[b] |= jb;
                    }
                }
                for (int j = 64; j < kShortEbchMaxN; ++j) {
                    unsigned val = exp_tbl[pwr];
                    pwr += e;
                    if (pwr >= qm1) pwr -= qm1;
                    const uint64_t jb = uint64_t{1} << (j - 64);
                    for (int b = 0; b < deg; ++b) {
                        if ((val >> b) & 1u) r1_b[b] |= jb;
                    }
                }
                for (int bit = 0; bit < csz; ++bit) {
                    deg7_r[cnt][0] = r0_b[bit];
                    deg7_r[cnt][1] = r1_b[bit];
                    ++cnt;
                }
            }
            deg7_cnt = static_cast<uint8_t>(cnt);
        }
    }
};
inline constexpr ShortBchRawConst kShortBchRaw{};

constexpr int msb64_cx(uint64_t x) noexcept {
    int r = 0;
    if (x >> 32u) { r += 32; x >>= 32u; }
    if (x >> 16u) { r += 16; x >>= 16u; }
    if (x >>  8u) { r +=  8; x >>=  8u; }
    if (x >>  4u) { r +=  4; x >>=  4u; }
    if (x >>  2u) { r +=  2; x >>=  2u; }
    if (x >>  1u) { r +=  1; }
    return r;
}

constexpr void build_short_ebch_cx(int n_in, int k_in, uint8_t sys_perm[kShortEbchMaxN], uint64_t r_w0[72]) noexcept {
    const int m_out = n_in - k_in;
    const int deg = (n_in <= 8) ? 3 : ((n_in <= 16) ? 4 : ((n_in <= 32) ? 5 : ((n_in <= 64) ? 6 : 7)));
    uint8_t perm_init[kShortEbchMaxN]{};
    const int st = kShortBchRaw.stride_tbl[n_in];
    int cur_perm = 0;
    for (int j = 0; j < n_in; ++j) {
        perm_init[j] = static_cast<uint8_t>(cur_perm);
        cur_perm += st;
        if (cur_perm >= n_in) cur_perm -= n_in;
    }
    uint64_t H[kShortEbchMaxN][2]{};
    int par_cols[kShortEbchMaxN]{};
    uint8_t is_par[kShortEbchMaxN]{};
    int n_rows = 0;
    const uint64_t mask0 = (n_in >= 64) ? ~uint64_t{0} : ((uint64_t{1} << n_in) - 1ULL);
    const uint64_t mask1 = (n_in <= 64) ? 0ULL : ((uint64_t{1} << (n_in - 64)) - 1ULL);

    auto add_row = [&](uint64_t r0, uint64_t r1) noexcept {
        if (n_rows >= m_out) return;
        uint64_t t0 = r0 & mask0, t1 = r1 & mask1;
        for (int r = 0; r < n_rows; ++r) {
            const int pc = par_cols[r];
            const bool hit = (pc < 64) ? (((t0 >> pc) & 1ULL) != 0ULL) : (((t1 >> (pc - 64)) & 1ULL) != 0ULL);
            if (hit) { t0 ^= H[r][0]; t1 ^= H[r][1]; }
        }
        if (t0 == 0ULL && t1 == 0ULL) return;
        const int pc = (t1 != 0ULL) ? (64 + msb64_cx(t1)) : msb64_cx(t0);
        for (int r = 0; r < n_rows; ++r) {
            const bool hit = (pc < 64) ? (((H[r][0] >> pc) & 1ULL) != 0ULL) : (((H[r][1] >> (pc - 64)) & 1ULL) != 0ULL);
            if (hit) { H[r][0] ^= t0; H[r][1] ^= t1; }
        }
        int pos = n_rows++;
        while (pos > 0 && par_cols[pos - 1] < pc) {
            par_cols[pos] = par_cols[pos - 1];
            H[pos][0] = H[pos - 1][0];
            H[pos][1] = H[pos - 1][1];
            --pos;
        }
        par_cols[pos] = pc;
        H[pos][0] = t0;
        H[pos][1] = t1;
        is_par[pc] = 1u;
    };

    if (m_out >= 1 && !(m_out == deg && n_in < (1 << deg))) {
        add_row(mask0, mask1);
    }
    if (deg <= 6) {
        const int di = deg - 3;
        const int off = kShortBchRaw.deg36_off[di];
        const int cnt = kShortBchRaw.deg36_cnt[di];
        for (int i = 0; i < cnt && n_rows < m_out; ++i) {
            add_row(kShortBchRaw.deg36_r0[off + i], 0ULL);
        }
    } else {
        const int cnt = kShortBchRaw.deg7_cnt;
        for (int i = 0; i < cnt && n_rows < m_out; ++i) {
            add_row(kShortBchRaw.deg7_r[i][0], kShortBchRaw.deg7_r[i][1]);
        }
    }
    for (int j = 0; j < n_in && n_rows < m_out; ++j) {
        add_row((j < 64) ? (uint64_t{1} << j) : 0ULL, (j >= 64) ? (uint64_t{1} << (j - 64)) : 0ULL);
    }
    int info_cnt = 0;
    uint8_t col_to_info[kShortEbchMaxN]{};
    for (int col = 0; col < n_in; ++col) {
        if (!is_par[col]) {
            col_to_info[col] = static_cast<uint8_t>(info_cnt);
            sys_perm[info_cnt] = perm_init[col];
            ++info_cnt;
        }
    }
    for (int r = 0; r < m_out; ++r) sys_perm[k_in + r] = perm_init[par_cols[r]];
    for (int i = 0; i < k_in; ++i) r_w0[i] = 0ULL;
    for (int r = 0; r < m_out; ++r) {
        const uint64_t rbit = uint64_t{1} << r;
        for (int col = 0; col < n_in; ++col) {
            if (!is_par[col]) {
                const bool on = (col < 64) ? (((H[r][0] >> col) & 1ULL) != 0ULL)
                                           : (((H[r][1] >> (col - 64)) & 1ULL) != 0ULL);
                if (on) r_w0[col_to_info[col]] |= rbit;
            }
        }
    }
}

struct ShortEbchPresetEntry {
    uint8_t  n;
    uint8_t  k;
    uint8_t  sys_perm[kShortEbchMaxN];
    uint64_t r_w0[72];
};

struct ShortEbchPresetBank {
    static constexpr int kNumPresets = 9;
    ShortEbchPresetEntry entries[kNumPresets];
    consteval ShortEbchPresetBank() noexcept : entries{} {
        const int pairs[kNumPresets][2] = {
            {8, 4}, {16, 8}, {32, 16}, {64, 32}, {64, 48},
            {80, 40}, {96, 48}, {96, 64}, {96, 72}
        };
        for (int p = 0; p < kNumPresets; ++p) {
            entries[p].n = static_cast<uint8_t>(pairs[p][0]);
            entries[p].k = static_cast<uint8_t>(pairs[p][1]);
            build_short_ebch_cx(pairs[p][0], pairs[p][1], entries[p].sys_perm, entries[p].r_w0);
        }
    }
};
inline constexpr ShortEbchPresetBank kShortEbchPresets{};

BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) inline void build_short_ebch_nk(int n_in, int k_in, EbchShortCode &out) noexcept {
    out.n  = n_in;
    out.k  = k_in;
    out.m  = n_in - k_in;
    out.pw = (out.m + 63) >> 6;

    for (int p = 0; p < ShortEbchPresetBank::kNumPresets; ++p) {
        const auto &e = kShortEbchPresets.entries[p];
        if (static_cast<int>(e.n) == n_in && static_cast<int>(e.k) == k_in) {
            for (int j = 0; j < n_in; ++j) out.sys_perm[j] = e.sys_perm[j];
            for (int i = 0; i < k_in; ++i) {
                out.r_words[i][0] = e.r_w0[i];
                out.r_words[i][1] = 0ULL;
            }
            return;
        }
    }

    const int deg = (n_in <= 8) ? 3 : ((n_in <= 16) ? 4 : ((n_in <= 32) ? 5 : ((n_in <= 64) ? 6 : 7)));
    uint8_t perm_init[kShortEbchMaxN];
    const int st = kShortBchRaw.stride_tbl[n_in];
    int cur_perm = 0;
    for (int j = 0; j < n_in; ++j) {
        perm_init[j] = static_cast<uint8_t>(cur_perm);
        cur_perm += st;
        if (cur_perm >= n_in) cur_perm -= n_in;
    }

    const uint64_t mask0 = (n_in >= 64) ? ~uint64_t{0} : ((uint64_t{1} << n_in) - 1ULL);
    const uint64_t mask1 = (n_in <= 64) ? 0ULL : ((uint64_t{1} << (n_in - 64)) - 1ULL);

    if (n_in <= 64) {
        uint64_t H0[64];
        int raw_pc[64];
        uint8_t col_to_raw[64];
        uint64_t par_mask0 = 0ULL;
        int n_rows = 0;

        auto try_add64 = [&](uint64_t r0) noexcept {
            if (n_rows >= out.m) return;
            uint64_t t0 = r0 & mask0;
            for (int r = 0; r < n_rows; ++r) {
                const uint64_t m = uint64_t{0} - ((t0 >> raw_pc[r]) & 1ULL);
                t0 ^= (H0[r] & m);
            }
            if (t0 == 0ULL) return;
            const int pc = formula::msb64_wire(t0);
            for (int r = 0; r < n_rows; ++r) {
                const uint64_t m = uint64_t{0} - ((H0[r] >> pc) & 1ULL);
                H0[r] ^= (t0 & m);
            }
            H0[n_rows] = t0;
            raw_pc[n_rows] = pc;
            col_to_raw[pc] = static_cast<uint8_t>(n_rows);
            par_mask0 |= (uint64_t{1} << pc);
            ++n_rows;
        };

        if (out.m >= 1 && !(out.m == deg && n_in < (1 << deg))) {
            try_add64(mask0);
        }
        const int di = deg - 3;
        const int off = kShortBchRaw.deg36_off[di];
        const int cnt = kShortBchRaw.deg36_cnt[di];
        for (int i = 0; i < cnt && n_rows < out.m; ++i) {
            try_add64(kShortBchRaw.deg36_r0[off + i]);
        }
        for (int j = 0; j < n_in && n_rows < out.m; ++j) {
            try_add64(uint64_t{1} << j);
        }

        const uint64_t info_mask0 = (~par_mask0) & mask0;
        uint8_t col_to_info[64];
        int info_cnt = 0;
        uint64_t im = info_mask0;
        while (im != 0ULL) {
            const int col = formula::ctz64_wire(im);
            im &= (im - 1ULL);
            col_to_info[col] = static_cast<uint8_t>(info_cnt);
            out.sys_perm[info_cnt] = perm_init[col];
            out.r_words[info_cnt][0] = 0ULL;
            out.r_words[info_cnt][1] = 0ULL;
            ++info_cnt;
        }
        uint64_t pm = par_mask0;
        for (int r = 0; r < out.m; ++r) {
            const int pc = formula::msb64_wire(pm);
            pm ^= (uint64_t{1} << pc);
            out.sys_perm[out.k + r] = perm_init[pc];
            uint64_t x0 = H0[col_to_raw[pc]] & info_mask0;
            const uint64_t rbit = uint64_t{1} << r;
            while (x0 != 0ULL) {
                const int col = formula::ctz64_wire(x0);
                out.r_words[col_to_info[col]][0] |= rbit;
                x0 &= (x0 - 1ULL);
            }
        }
        return;
    }

    uint64_t H0[kShortEbchMaxN], H1[kShortEbchMaxN];
    int raw_pc[kShortEbchMaxN];
    uint8_t col_to_raw[kShortEbchMaxN];
    uint64_t par_mask0 = 0ULL, par_mask1 = 0ULL;
    int n_rows = 0;

    auto try_add96 = [&](uint64_t r0, uint64_t r1) noexcept {
        if (n_rows >= out.m) return;
        uint64_t t0 = r0 & mask0, t1 = r1 & mask1;
        for (int r = 0; r < n_rows; ++r) {
            const int pc = raw_pc[r];
            const uint64_t bit = (pc < 64) ? ((t0 >> pc) & 1ULL) : ((t1 >> (pc - 64)) & 1ULL);
            const uint64_t m = uint64_t{0} - bit;
            t0 ^= (H0[r] & m);
            t1 ^= (H1[r] & m);
        }
        if ((t0 | t1) == 0ULL) return;
        const int pc = (t1 != 0ULL) ? (64 + formula::msb64_wire(t1)) : formula::msb64_wire(t0);
        if (pc < 64) {
            for (int r = 0; r < n_rows; ++r) {
                const uint64_t m = uint64_t{0} - ((H0[r] >> pc) & 1ULL);
                H0[r] ^= (t0 & m);
                H1[r] ^= (t1 & m);
            }
            par_mask0 |= (uint64_t{1} << pc);
        } else {
            const int s = pc - 64;
            for (int r = 0; r < n_rows; ++r) {
                const uint64_t m = uint64_t{0} - ((H1[r] >> s) & 1ULL);
                H0[r] ^= (t0 & m);
                H1[r] ^= (t1 & m);
            }
            par_mask1 |= (uint64_t{1} << s);
        }
        H0[n_rows] = t0;
        H1[n_rows] = t1;
        raw_pc[n_rows] = pc;
        col_to_raw[pc] = static_cast<uint8_t>(n_rows);
        ++n_rows;
    };

    if (out.m >= 1 && !(out.m == deg && n_in < (1 << deg))) {
        try_add96(mask0, mask1);
    }
    const int cnt = kShortBchRaw.deg7_cnt;
    for (int i = 0; i < cnt && n_rows < out.m; ++i) {
        try_add96(kShortBchRaw.deg7_r[i][0], kShortBchRaw.deg7_r[i][1]);
    }
    for (int j = 0; j < n_in && n_rows < out.m; ++j) {
        try_add96((j < 64) ? (uint64_t{1} << j) : 0ULL, (j >= 64) ? (uint64_t{1} << (j - 64)) : 0ULL);
    }

    const uint64_t info_mask0 = (~par_mask0) & mask0;
    const uint64_t info_mask1 = (~par_mask1) & mask1;
    uint8_t col_to_info[kShortEbchMaxN];
    int info_cnt = 0;
    uint64_t im0 = info_mask0;
    while (im0 != 0ULL) {
        const int col = formula::ctz64_wire(im0);
        im0 &= (im0 - 1ULL);
        col_to_info[col] = static_cast<uint8_t>(info_cnt);
        out.sys_perm[info_cnt] = perm_init[col];
        out.r_words[info_cnt][0] = 0ULL;
        out.r_words[info_cnt][1] = 0ULL;
        ++info_cnt;
    }
    uint64_t im1 = info_mask1;
    while (im1 != 0ULL) {
        const int col = 64 + formula::ctz64_wire(im1);
        im1 &= (im1 - 1ULL);
        col_to_info[col] = static_cast<uint8_t>(info_cnt);
        out.sys_perm[info_cnt] = perm_init[col];
        out.r_words[info_cnt][0] = 0ULL;
        out.r_words[info_cnt][1] = 0ULL;
        ++info_cnt;
    }
    uint64_t pm0 = par_mask0, pm1 = par_mask1;
    for (int r = 0; r < out.m; ++r) {
        int pc;
        if (pm1 != 0ULL) {
            const int s = formula::msb64_wire(pm1);
            pm1 ^= (uint64_t{1} << s);
            pc = 64 + s;
        } else {
            pc = formula::msb64_wire(pm0);
            pm0 ^= (uint64_t{1} << pc);
        }
        out.sys_perm[out.k + r] = perm_init[pc];
        const int rr = col_to_raw[pc];
        const int rw = r >> 6;
        const uint64_t rbit = uint64_t{1} << (r & 63);
        uint64_t x0 = H0[rr] & info_mask0;
        while (x0 != 0ULL) {
            const int col = formula::ctz64_wire(x0);
            out.r_words[col_to_info[col]][rw] |= rbit;
            x0 &= (x0 - 1ULL);
        }
        uint64_t x1 = H1[rr] & info_mask1;
        while (x1 != 0ULL) {
            const int col = 64 + formula::ctz64_wire(x1);
            out.r_words[col_to_info[col]][rw] |= rbit;
            x1 &= (x1 - 1ULL);
        }
    }
}

BOBCAT_WIRE_SCALAR_FN inline void encode_short_ebch(const EbchShortCode &code, const uint64_t *bits, uint8_t *tx_phys) noexcept {
    const uint64_t (*rw)[2] = code.r_words;
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(rw));
#endif
    if (code.pw == 1) {
        uint64_t p0 = 0ULL;
        for (int i = 0; i < code.k; ++i) {
            const uint8_t b = static_cast<uint8_t>((bits[i >> 6] >> (i & 63)) & 1ULL);
            tx_phys[code.sys_perm[i]] = b;
            p0 ^= (rw[i][0] & (uint64_t{0} - static_cast<uint64_t>(b)));
        }
        for (int c = 0; c < code.m; ++c) {
            tx_phys[code.sys_perm[code.k + c]] = static_cast<uint8_t>((p0 >> c) & 1ULL);
        }
        return;
    }
    uint64_t p0 = 0ULL, p1 = 0ULL;
    for (int i = 0; i < code.k; ++i) {
        const uint8_t b = static_cast<uint8_t>((bits[i >> 6] >> (i & 63)) & 1ULL);
        tx_phys[code.sys_perm[i]] = b;
        const uint64_t bm = uint64_t{0} - static_cast<uint64_t>(b);
        p0 ^= (rw[i][0] & bm);
        p1 ^= (rw[i][1] & bm);
    }
    for (int c = 0; c < code.m; ++c) {
        const uint64_t pv = (c < 64) ? p0 : p1;
        tx_phys[code.sys_perm[code.k + c]] = static_cast<uint8_t>((pv >> (c & 63)) & 1ULL);
    }
}
#endif // !defined(BOBCAT_SLIM_ZT)

// ============================================================================
// Single-Block Classification & `ZT` `Format` (`97 <= n <= 1,024`)
// ============================================================================

enum class BlockKind : uint8_t {
    kInvalid       = 0,
    kZero          = 1, // k == 0, n >= 1 (empty sub-block when n_bits > 1024 and k_bits < S)
    kIdentity      = 2, // k == n, n >= 1
    kRepetition1   = 3, // k == 1, n >= 2
    kShortEbch     = 4, // 2 <= k < n <= 96 (`eBCH-BMA` family!)
    kSpc           = 5, // 97 <= n <= 1024, k == n - 1 (`[n, n-1, 2]` overall parity)
    kTrellisCore   = 6, // 97 <= n <= 1024, 2 <= k <= 896, t <= n <= 8*t (`ZT` `wire/rc2`)
    kTrellisHighK  = 7, // 97 <= n <= 1024, 897 <= k <= 1022, n - k >= 2 (`ZT` `v <= 8`)
    kCycledLowRate = 8  // 97 <= n <= 1024, 2 <= k, n > 8*t (`ZT` `m = 8` cycled)
};

constexpr BlockKind classify_single_block(int n, int k) noexcept {
    if (n < 1 || n > kMaxBlockN || k < 0 || k > n) return BlockKind::kInvalid;
    if (k == 0) return BlockKind::kZero;
    if (k == n) return BlockKind::kIdentity;
    if (k == 1) return BlockKind::kRepetition1;
    if (n <= kShortEbchMaxN) return BlockKind::kShortEbch;
    if (n - k == 1) return BlockKind::kSpc;
    const auto wp = formula::wire_params(n, k);
    const int t = k + wp.r + wp.v;
    if (n > 8 * t) return BlockKind::kCycledLowRate;
    if (k > kMaxCoreK) return BlockKind::kTrellisHighK;
    return BlockKind::kTrellisCore;
}

struct Format {
    int n;
    int k;
    int v;
    int r;
    int m;
    int stride_s;
    int anchor_drop;
    formula::Generators g;

    constexpr void clear_scalar() noexcept {
        if (!__builtin_is_constant_evaluated()) {
            zero_bytes_wire(this, sizeof(*this));
        } else {
            n = 0; k = 0; v = 0; r = 0; m = 0; stride_s = 0; anchor_drop = 0;
            for (int i = 0; i < 8; ++i) g.g[i] = 0u;
        }
    }

    constexpr void set_gen_scalar(const formula::Generators &src) noexcept {
        for (int i = 0; i < 8; ++i) {
            uint16_t val = src.g[i];
            if (!__builtin_is_constant_evaluated()) {
#if defined(__GNUC__) || defined(__clang__)
                __asm__ volatile("" : "+r"(val));
#endif
            }
            g.g[i] = val;
        }
    }

    constexpr Format() noexcept {
        clear_scalar();
    }

    constexpr Format(int N, int K, bool identity_stride = false) noexcept {
        if (N < kZtMinN || N > kMaxBlockN || K < 2 || K >= N || (N - K) < 2) {
            clear_scalar();
            return;
        }
        const auto wp = formula::wire_params(N, K);
        const int tt = K + wp.r + wp.v;
        if (N < tt || N > 8 * tt) {
            clear_scalar();
            return;
        }
        n = N;
        k = K;
        v = wp.v;
        r = wp.r;
        m = wp.m;
        stride_s = identity_stride ? 1 : wp.stride_s;
        anchor_drop = wp.anchor_drop;
        set_gen_scalar(formula::generators(wp.v, wp.m));
    }

    static constexpr Format make_cycled_base(int phys_n, int K) noexcept {
        Format f;
        if (phys_n < kZtMinN || phys_n > kMaxBlockN || K < 2 || K >= phys_n) return f;
        const auto wp = formula::wire_params(phys_n, K);
        const int tt = K + wp.r + wp.v;
        if (phys_n <= 8 * tt || 8 * tt > kMaxBlockN) return f;
        f.n = 8 * tt;
        f.k = K;
        f.v = wp.v;
        f.r = wp.r;
        f.m = 8;
        f.stride_s = 1;
        f.anchor_drop = 0;
        f.set_gen_scalar(formula::generators(wp.v, 8));
        return f;
    }

    constexpr bool valid() const noexcept { return n != 0; }
    constexpr int rows() const noexcept { return k + r; }
    constexpr int length() const noexcept { return rows() + v; }
    constexpr int wire(int j) const noexcept {
        return n ? static_cast<int>((int64_t(stride_s) * int64_t(j)) % int64_t(n)) : -1;
    }
    constexpr unsigned polynomial() const noexcept { return formula::polynomial(r); }

    constexpr unsigned check(const uint64_t *u) const noexcept {
        unsigned a = kCrcInit;
        if (r != 0) {
            for (int i = 0; i < k; ++i) {
                const unsigned top = (a >> (r - 1)) ^ formula::bit_u64(u, i);
                a = ((a << 1u) ^ (polynomial() * (top & 1u))) & ((1u << r) - 1u);
            }
        }
        return a;
    }

    template <class T>
    constexpr void columns(T *col) const noexcept {
        unsigned a = static_cast<unsigned>(r != 0);
        for (int i = length() - 1; i >= rows(); --i) col[i] = 0;
        for (int i = rows() - 1; i >= 0; --i) {
            col[i] = static_cast<T>(a);
            a <<= 1u;
            if (a >> r) a ^= polynomial();
        }
    }

    template <class F>
    constexpr void puncture_masks(F &&step) const noexcept {
        using formula::min2;
        if (!valid()) return;
        const int t = length();
        const int d = m * t - n;
        int pos = 0;
        if (d == 0) {
            for (int i = 0; i < t; ++i) {
                step(i, pos, 0u);
                pos += m;
            }
            return;
        }
        if (m == 2) {
            const bool wide = (n > 96) && (5 * d >= 4 * t);
            int cap = wide ? min2(2 * v + 6, t / 5) : v;
            int extra = wide ? min2((v + 1) / 2, t / 16) : 0;
            if (n > 96 && 10 * k >= 7 * n) {
                const int z = min2(t, (5 * d > 3 * t) ? (5 * d - 3 * t) : 0);
                cap = v + (min2(2 * v + 6, t / 5) - v) * z / t;
                extra = min2((v + 1) / 2, t / 16) * z / t;
            }
            const int right = min2(d / 2, cap);
            const int left = right + min2(d - 2 * right, extra);
            const int den = t - left - right;
            const int num = d - left - right;
            const bool alternate = (n > 96) && (5 * d <= t);
            int acc = 0;
            int ordinal = 0;
            for (int i = 0; i < t; ++i) {
                bool drop = (i < left) || (i >= t - right);
                if (!drop && (acc += num) >= den) {
                    acc -= den;
                    drop = true;
                }
                const int leg = alternate ? (ordinal & 1) : anchor_drop;
                step(i, pos, drop ? (1u << leg) : 0u);
                ordinal += int(drop);
                pos += 2 - int(drop);
            }
            return;
        }
        // `m >= 3` on `n >= 97`: boundary-cone tapered puncturing (`t <= 512`).
        uint8_t q[kMaxBlockN / 2 + 2];
        for (int i = 0; i < t; ++i) {
            q[i] = 0u;
#if defined(__GNUC__) || defined(__clang__)
            if (!__builtin_is_constant_evaluated()) {
                __asm__ volatile("" : : "r"(q) : "memory");
            }
#endif
        }
        int rem = d;
        for (int p = 1; p < m && rem > 0; ++p) {
            ++q[0];
            --rem;
            if (rem > 0) {
                ++q[t - 1];
                --rem;
            }
        }
        for (int p = 1; p < m && rem > 0; ++p) {
            const int width = min2(t / 3, (p == 1) ? (v + 4) : ((m - p) * (v + 1) / (m - 1)));
            for (int j = 1; j < width && rem > 0; ++j) {
                ++q[j];
                --rem;
                if (rem > 0) {
                    ++q[t - 1 - j];
                    --rem;
                }
            }
        }
        for (int level = 1; level < m && rem > 0; ++level) {
            int count = 0;
            for (int i = 0; i < t; ++i) {
                count += int(q[i] < level);
#if defined(__GNUC__) || defined(__clang__)
                if (!__builtin_is_constant_evaluated()) {
                    __asm__ volatile("" : : "r"(q) : "memory");
                }
#endif
            }
            int acc = count / 2;
            const int take = min2(count, rem);
            for (int i = 0; i < t && rem > 0; ++i) {
                if (q[i] < level && (acc += take) >= count) {
                    acc -= count;
                    ++q[i];
                    --rem;
                }
            }
        }
        int cursor = 0;
        for (int i = 0; i < t; ++i) {
            unsigned mask = 0u;
            for (int j = 0; j < q[i]; ++j) mask |= 1u << (m - 1 - (cursor++ % m));
            step(i, pos, mask);
            pos += m - q[i];
        }
    }

    template <class F>
    constexpr void puncture(F &&step) const noexcept {
        puncture_masks([&](int i, int j, unsigned mask) {
            int w[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
            for (int a = 0; a < m; ++a) {
                if (!(mask & (1u << a))) w[a] = wire(j++);
            }
            step(i, w);
        });
    }

    constexpr bool encode_one_bit_per_byte(const uint64_t *u, uint8_t *tx) const noexcept {
        if (!valid() || !u || !tx) return false;
        const unsigned crc = check(u);
        unsigned state = 0u;
        puncture_masks([&](int i, int j, unsigned mask) {
            const unsigned b = (i < k) ? formula::bit_u64(u, i)
                                       : ((i < rows()) ? ((crc >> (rows() - 1 - i)) & 1u) : 0u);
            state = (state << 1u) | b;
            for (int a = 0; a < m; ++a) {
                if (!(mask & (1u << a))) {
                    tx[wire(j++)] = static_cast<uint8_t>(formula::parity16(state & g.g[a]));
                }
            }
        });
        return true;
    }
};

// Encode any single block `1 <= n <= 1,024`, `0 <= k <= n` into `tx[0..n-1]` (`{0, 1}` bytes).
BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) inline bool encode_single_block_u64(int n, int k, const uint64_t *u, uint8_t *tx) noexcept {
    const BlockKind kind = classify_single_block(n, k);
    if (kind == BlockKind::kInvalid || !tx || (k > 0 && !u)) return false;

    if (kind == BlockKind::kZero) {
        for (int j = 0; j < n; ++j) tx[j] = 0u;
        return true;
    }
    if (kind == BlockKind::kIdentity) {
        for (int j = 0; j < n; ++j) tx[j] = static_cast<uint8_t>(formula::bit_u64(u, j));
        return true;
    }
    if (kind == BlockKind::kRepetition1) {
        const uint8_t b0 = static_cast<uint8_t>(u[0] & 1ULL);
        for (int j = 0; j < n; ++j) tx[j] = b0;
        return true;
    }
    if (kind == BlockKind::kShortEbch) {
#if defined(BOBCAT_SLIM_ZT)
        return false;
#else
        EbchShortCode code;
        build_short_ebch_nk(n, k, code);
        encode_short_ebch(code, u, tx);
        return true;
#endif
    }
    if (kind == BlockKind::kTrellisHighK) {
#if defined(BOBCAT_SLIM_ZT)
        return false;
#endif
    }
    if (kind == BlockKind::kSpc) {
        const int s = formula::stride(n);
        unsigned par = 0u;
        for (int i = 0; i < k; ++i) {
            const unsigned bi = formula::bit_u64(u, i);
            par ^= bi;
            const int pos = static_cast<int>((int64_t(s) * int64_t(i)) % int64_t(n));
            tx[pos] = static_cast<uint8_t>(bi);
        }
        const int ppos = static_cast<int>((int64_t(s) * int64_t(k)) % int64_t(n));
        tx[ppos] = static_cast<uint8_t>(par & 1u);
        return true;
    }
    if (kind == BlockKind::kCycledLowRate) {
        const Format f_base = Format::make_cycled_base(n, k);
        if (!f_base.valid()) return false;
        uint8_t y_base[kMaxBlockN];
        if (!f_base.encode_one_bit_per_byte(u, y_base)) return false;
        const int s = formula::stride(n);
        for (int j = 0; j < n; ++j) {
            const int pos = static_cast<int>((int64_t(s) * int64_t(j)) % int64_t(n));
            tx[pos] = y_base[j % f_base.n];
        }
        return true;
    }
    const Format f(n, k);
    return f.encode_one_bit_per_byte(u, tx);
}

struct PartitionGeometry {
    uint32_t n_bits;
    uint32_t k_bits;
    uint32_t subblocks;
    uint32_t global_stride;

    constexpr PartitionGeometry(uint32_t n, uint32_t k) noexcept
        : n_bits(n),
          k_bits(k),
          subblocks((n <= uint32_t(kMaxBlockN) || k <= 1u || k == n) ? 1u : ((n + 1023u) / 1024u)),
          global_stride((n <= uint32_t(kMaxBlockN) || k <= 1u || k == n) ? 1u : formula::stride_u32(n)) {}

    constexpr uint32_t block_n_offset(uint32_t b) const noexcept {
        return static_cast<uint32_t>((uint64_t(b) * uint64_t(n_bits)) / uint64_t(subblocks));
    }
    constexpr uint32_t block_n_len(uint32_t b) const noexcept {
        return block_n_offset(b + 1u) - block_n_offset(b);
    }
    constexpr uint32_t block_k_offset(uint32_t b) const noexcept {
        return static_cast<uint32_t>((uint64_t(b) * uint64_t(k_bits)) / uint64_t(subblocks));
    }
    constexpr uint32_t block_k_len(uint32_t b) const noexcept {
        return block_k_offset(b + 1u) - block_k_offset(b);
    }
    constexpr uint32_t phys_wire_pos(uint32_t logical_idx) const noexcept {
        return (subblocks <= 1u)
                   ? logical_idx
                   : static_cast<uint32_t>((uint64_t(global_stride) * uint64_t(logical_idx)) %
                                           uint64_t(n_bits));
    }
};

inline void load_subblock_u64(const uint8_t *msg_bytes, uint32_t k_off, uint32_t k_len,
                              uint64_t u_out[16]) noexcept {
    for (int w = 0; w < 16; ++w) u_out[w] = 0ULL;
    if (k_len == 0u) return;
    if ((k_off & 7u) == 0u) {
        const uint8_t *src = msg_bytes + (k_off >> 3u);
        const uint32_t full_bytes = k_len >> 3u;
        for (uint32_t b = 0; b < full_bytes; ++b) {
            u_out[b >> 3u] |= uint64_t(src[b]) << ((b & 7u) * 8u);
        }
        const uint32_t rem = k_len & 7u;
        if (rem != 0u) {
            const uint8_t tail = static_cast<uint8_t>(src[full_bytes] & ((1u << rem) - 1u));
            u_out[full_bytes >> 3u] |= uint64_t(tail) << ((full_bytes & 7u) * 8u);
        }
        return;
    }
    for (uint32_t i = 0u; i < k_len; ++i) {
        const uint64_t b = formula::bit_bytes(msg_bytes, k_off + i);
        u_out[i >> 6u] |= (b << (i & 63u));
    }
}

inline void store_subblock_u64(const uint64_t u_in[16], uint32_t k_off, uint32_t k_len,
                               uint8_t *msg_out) noexcept {
    if (k_len == 0u) return;
    if ((k_off & 7u) == 0u && (k_len & 7u) == 0u) {
        uint8_t *dst = msg_out + (k_off >> 3u);
        const uint32_t nbytes = k_len >> 3u;
        for (uint32_t b = 0; b < nbytes; ++b) {
            dst[b] = static_cast<uint8_t>((u_in[b >> 3u] >> ((b & 7u) * 8u)) & 0xFFu);
        }
        return;
    }
    for (uint32_t i = 0u; i < k_len; ++i) {
        const unsigned b = formula::bit_u64(u_in, static_cast<int>(i));
        formula::set_bit_bytes(msg_out, k_off + i, b);
    }
}

inline bool encode_packed_bits(uint32_t n_bits, uint32_t k_bits,
                               const uint8_t *msg_bytes, uint8_t *codeword_bytes) noexcept {
    if (!params_valid(n_bits, k_bits) || !msg_bytes || !codeword_bytes) return false;

    const size_t cw_bytes = (size_t(n_bits) + 7u) >> 3u;
    if (k_bits == n_bits) {
        for (size_t b = 0u; b < cw_bytes; ++b) codeword_bytes[b] = msg_bytes[b];
        if ((n_bits & 7u) != 0u) {
            codeword_bytes[cw_bytes - 1u] &= static_cast<uint8_t>((1u << (n_bits & 7u)) - 1u);
        }
        return true;
    }
    if (k_bits == 1u) {
        const uint8_t fill = (msg_bytes[0] & 1u) ? 0xFFu : 0x00u;
        for (size_t b = 0u; b < cw_bytes; ++b) codeword_bytes[b] = fill;
        if ((n_bits & 7u) != 0u) {
            codeword_bytes[cw_bytes - 1u] &= static_cast<uint8_t>((1u << (n_bits & 7u)) - 1u);
        }
        return true;
    }

    for (size_t b = 0u; b < cw_bytes; ++b) codeword_bytes[b] = 0u;

    const PartitionGeometry geom(n_bits, k_bits);
    uint64_t u_sub[16];
    uint8_t tx_sub[kMaxBlockN];

    if (geom.subblocks == 1u) {
        load_subblock_u64(msg_bytes, 0u, k_bits, u_sub);
        if (!encode_single_block_u64(static_cast<int>(n_bits), static_cast<int>(k_bits), u_sub, tx_sub)) {
            return false;
        }
        const uint32_t full_bytes = n_bits >> 3u;
        for (uint32_t b = 0u; b < full_bytes; ++b) {
            const uint8_t *p = tx_sub + (b * 8u);
            codeword_bytes[b] = static_cast<uint8_t>(
                (p[0] & 1u) | ((p[1] & 1u) << 1u) | ((p[2] & 1u) << 2u) | ((p[3] & 1u) << 3u) |
                ((p[4] & 1u) << 4u) | ((p[5] & 1u) << 5u) | ((p[6] & 1u) << 6u) | ((p[7] & 1u) << 7u));
        }
        for (uint32_t i = full_bytes * 8u; i < n_bits; ++i) {
            if (tx_sub[i] & 1u) codeword_bytes[i >> 3u] |= static_cast<uint8_t>(1u << (i & 7u));
        }
        return true;
    }

    for (uint32_t sb = 0u; sb < geom.subblocks; ++sb) {
        const uint32_t ni = geom.block_n_len(sb);
        const uint32_t ki = geom.block_k_len(sb);
        const uint32_t noff = geom.block_n_offset(sb);
        const uint32_t koff = geom.block_k_offset(sb);
        load_subblock_u64(msg_bytes, koff, ki, u_sub);
        if (!encode_single_block_u64(static_cast<int>(ni), static_cast<int>(ki), u_sub, tx_sub)) {
            return false;
        }
        for (uint32_t j = 0u; j < ni; ++j) {
            if (tx_sub[j] & 1u) {
                const uint32_t phys = geom.phys_wire_pos(noff + j);
                codeword_bytes[phys >> 3u] |= static_cast<uint8_t>(1u << (phys & 7u));
            }
        }
    }
    return true;
}

} // namespace
} // namespace bobcat::fec::BOBCAT_WIRE_TU_NS

namespace bobcat::fec {
namespace wire_rc2 = BOBCAT_WIRE_TU_NS;
} // namespace bobcat::fec

#endif // BOBCAT_FEC_WIRE_RC2_HPP
