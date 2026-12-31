// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#ifndef BOBCAT_FEC_WIRE_SHORT_HPP
#define BOBCAT_FEC_WIRE_SHORT_HPP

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

namespace bobcat::fec::short_data {
extern const uint16_t narrow[];
extern const uint32_t wide[];
extern const uint8_t selector[324];

struct CheckColumns {
    uint32_t bits[32]{};
    // Degree-five field checks in orbit order. The extension column
    // has only the overall parity bit.
    consteval CheckColumns() {
        unsigned power[31];
        unsigned x = 1;
        for (int j = 0; j < 31; ++j) {
            power[j] = x;
            x <<= 1;
            if (x & 32u) x ^= 0x25u;
        }
        for (int j = 0; j < 31; ++j) {
            bits[j] = 1u | (power[j] << 1) | (power[3 * j % 31] << 6) |
                      (power[5 * j % 31] << 11) | (power[7 * j % 31] << 16) |
                      (power[11 * j % 31] << 21);
        }
        bits[31] = 1u;
    }
};
extern const CheckColumns checks;

static inline unsigned parent(int n, int k) noexcept {
    // Each length uses k = 4 through n - 4.
    return n >= 9 && n <= 32 && k >= 4 && k <= n - 4
        ? selector[(n - 9) * (n - 6) / 2 + k - 4] : 0u;
}
} // namespace bobcat::fec::short_data

namespace bobcat::fec::BOBCAT_WIRE_TU_NS {

inline constexpr uint32_t kMaxTotalBits = 65536u;
inline constexpr int kShortEbchMaxN = 96;
inline constexpr int kMaxBlockN = 96;
[[maybe_unused]] static constexpr bool params_valid(uint32_t n_bits, uint32_t k_bits) noexcept {
    return (n_bits >= 1u) && (n_bits <= kMaxTotalBits) &&
           (k_bits >= 1u) && (k_bits <= n_bits);
}

namespace formula {

[[maybe_unused]] static constexpr int min2(int a, int b) noexcept { return (a < b) ? a : b; }
[[maybe_unused]] static constexpr int max2(int a, int b) noexcept { return (a > b) ? a : b; }

[[maybe_unused]] static constexpr uint32_t gcd_u32(uint32_t a, uint32_t b) noexcept {
    while (b != 0u) {
        const uint32_t r = a % b;
        a = b;
        b = r;
    }
    return a;
}

[[maybe_unused]] static constexpr uint32_t stride_u32(uint32_t n) noexcept {
    if (n <= 1u) return 1u;
    uint32_t s = static_cast<uint32_t>((618034ULL * uint64_t(n)) / 1000000ULL) | 1u;
    if (s >= n) s = 1u;
    while (gcd_u32(s, n) != 1u) {
        s += 2u;
        if (s >= n) s = 1u;
    }
    return s;
}

static constexpr int stride(int n) noexcept {
    return (n <= 1) ? 1 : static_cast<int>(stride_u32(static_cast<uint32_t>(n)));
}

[[maybe_unused]] static constexpr unsigned bit_u64(const uint64_t *u, int i) noexcept {
    return static_cast<unsigned>((u[i >> 6] >> (i & 63)) & 1ULL);
}

static inline unsigned bit_bytes(const uint8_t *buf, uint32_t i) noexcept {
    return static_cast<unsigned>((buf[i >> 3u] >> (i & 7u)) & 1u);
}

static inline void set_bit_bytes(uint8_t *buf, uint32_t i, unsigned b) noexcept {
    const uint8_t m = static_cast<uint8_t>(1u << (i & 7u));
    if (b & 1u) buf[i >> 3u] |= m;
    else        buf[i >> 3u] &= static_cast<uint8_t>(~m);
}

[[maybe_unused]] static constexpr unsigned parity16(unsigned a) noexcept {
    a ^= a >> 8u;
    a ^= a >> 4u;
    a ^= a >> 2u;
    a ^= a >> 1u;
    return a & 1u;
}

// The caller removes zero before scanning. Keep the baseline x86
// instruction encoding independent of optional bit-manipulation extensions.
static constexpr int ctz64_wire(uint64_t x) noexcept {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    if (!__builtin_is_constant_evaluated()) {
        uint64_t bit;
        __asm__("bsf{q %1, %0| %0, %1}" : "=r"(bit) : "r"(x) : "cc");
        return static_cast<int>(bit);
    }
#endif
    return __builtin_ctzll(x);
}

[[maybe_unused]] static constexpr int msb64_wire(uint64_t x) noexcept {
    return 63 - __builtin_clzll(x);
}

} // namespace formula

// ============================================================================
// Short Family (`2 <= k < n <= 96`): Systematic binary codes
// ============================================================================

struct EbchShortCode {
    int      n;
    int      k;
    int      m;
    int      pw;
    uint8_t  sys_perm[kShortEbchMaxN];
    uint64_t r_words[kShortEbchMaxN][2]; // systematic parity rows (`k <= 95, m <= 94`)
};

[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN inline void zero_bytes_wire(void *dst, size_t n) noexcept {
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

#if defined(__GNUC__) && !defined(__clang__) && defined(__x86_64__)
#pragma GCC push_options
#pragma GCC target("general-regs-only")
#endif
// Dense `n <= 64` and two-word `65 <= n <= 96` halves of the synthesizer, kept as separate out-of-line
// functions so each call site only touches (and a JIT runtime only compiles) the half it needs.
[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) constexpr void build_short_ebch_le64(
    int n_in, int deg, int qm1, const uint8_t *exp_tbl, const uint8_t *perm_init, uint64_t mask0, uint64_t mask1, uint8_t *used_exp, EbchShortCode &out) noexcept {
    (void)mask1;
    uint64_t H0[64];
    uint64_t raw_pbit[64];
    uint8_t col_to_raw[64];
    uint64_t par_mask0 = 0ULL;
    int n_rows = 0;

    auto try_add64 = [&](uint64_t r0) noexcept {
        if (n_rows >= out.m) return;
        uint64_t t0 = r0 & mask0;
        for (int r = 0; r < n_rows; ++r) {
            if (t0 & raw_pbit[r]) t0 ^= H0[r];
        }
        if (t0 == 0ULL) return;
        const int pc = formula::msb64_wire(t0);
        const uint64_t pb = uint64_t{1} << pc;
        for (int r = 0; r < n_rows; ++r) {
            if (H0[r] & pb) H0[r] ^= t0;
        }
        H0[n_rows] = t0;
        raw_pbit[n_rows] = pb;
        col_to_raw[pc] = static_cast<uint8_t>(n_rows);
        par_mask0 |= pb;
        ++n_rows;
    };

    if (out.m >= 1 && !(out.m == deg && n_in < (1 << deg))) {
        try_add64(mask0);
    }
    const int j_lim = (n_in < qm1) ? n_in : qm1;
    for (int e = 1; e < qm1 && n_rows < out.m; e += 2) {
        if (used_exp[e]) continue;
        int ce = e, csz = 0;
        while (!used_exp[ce]) {
            used_exp[ce] = 1u;
            ++csz;
            ce <<= 1;
            if (ce >= qm1) ce -= qm1;
        }
        // A short orbit can still set any polynomial-basis bit.
        uint64_t rb[8]{};
        int pwr = 0;
        for (int j = 0; j < j_lim; ++j) {
            unsigned val = exp_tbl[pwr];
            pwr += e;
            if (pwr >= qm1) pwr -= qm1;
            const uint64_t jb = uint64_t{1} << j;
            while (val != 0u) {
                const int b = formula::ctz64_wire(val);
                rb[b] |= jb;
                val &= (val - 1u);
            }
        }
        for (int bit = 0; bit < csz && n_rows < out.m; ++bit) {
            try_add64(rb[bit]);
        }
    }
    for (int j = 0; j < n_in && n_rows < out.m; ++j) {
        try_add64(uint64_t{1} << j);
    }

    const uint64_t info_mask0 = (~par_mask0) & mask0;
    uint64_t pm = par_mask0;
    if (n_in > 32 && out.m >= 16) {
        // (Dense case only.) Gather parity rows in descending pivot order, then one branchless 64x64 GF(2) bit-matrix
        // transpose turns row r / column col into the systematic parity word of info column col.
        uint64_t T[64];
        int r = 0;
        for (; r < out.m; ++r) {
            const int pc = formula::msb64_wire(pm);
            pm ^= (uint64_t{1} << pc);
            out.sys_perm[out.k + r] = perm_init[pc];
            T[r] = H0[col_to_raw[pc]] & info_mask0;
        }
        for (; r < 64; ++r) T[r] = 0ULL;
        uint64_t tm = 0x00000000FFFFFFFFULL;
        for (int j = 32; j != 0; j >>= 1, tm ^= (tm << j)) {
            for (int kk = 0; kk < 64; kk = ((kk | j) + 1) & ~j) {
                const uint64_t t = ((T[kk] >> j) ^ T[kk | j]) & tm;
                T[kk] ^= (t << j);
                T[kk | j] ^= t;
            }
        }
        int info_cnt = 0;
        uint64_t im = info_mask0;
        while (im != 0ULL) {
            const int col = formula::ctz64_wire(im);
            im &= (im - 1ULL);
            out.sys_perm[info_cnt] = perm_init[col];
            out.r_words[info_cnt][0] = T[col];
            out.r_words[info_cnt][1] = 0ULL;
            ++info_cnt;
        }
        return;
    }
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

[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) constexpr void build_short_ebch_gt64(
    int n_in, int deg, int qm1, const uint8_t *exp_tbl, const uint8_t *perm_init, uint64_t mask0, uint64_t mask1, uint8_t *used_exp, EbchShortCode &out) noexcept {
    uint64_t H0[kShortEbchMaxN], H1[kShortEbchMaxN];
    uint64_t raw_pb0[kShortEbchMaxN], raw_pb1[kShortEbchMaxN];
    uint8_t col_to_raw[kShortEbchMaxN];
    uint64_t par_mask0 = 0ULL, par_mask1 = 0ULL;
    int n_rows = 0;

    auto try_add96 = [&](uint64_t r0, uint64_t r1) noexcept {
        if (n_rows >= out.m) return;
        uint64_t t0 = r0 & mask0, t1 = r1 & mask1;
        for (int r = 0; r < n_rows; ++r) {
            if ((t0 & raw_pb0[r]) | (t1 & raw_pb1[r])) {
                t0 ^= H0[r];
                t1 ^= H1[r];
            }
        }
        if ((t0 | t1) == 0ULL) return;
        int pc;
        uint64_t pb0 = 0ULL, pb1 = 0ULL;
        if (t1 != 0ULL) {
            const int s = formula::msb64_wire(t1);
            pc = 64 + s;
            pb1 = uint64_t{1} << s;
            for (int r = 0; r < n_rows; ++r) {
                if (H1[r] & pb1) {
                    H0[r] ^= t0;
                    H1[r] ^= t1;
                }
            }
            par_mask1 |= pb1;
        } else {
            pc = formula::msb64_wire(t0);
            pb0 = uint64_t{1} << pc;
            for (int r = 0; r < n_rows; ++r) {
                if (H0[r] & pb0) {
                    H0[r] ^= t0;
                    H1[r] ^= t1;
                }
            }
            par_mask0 |= pb0;
        }
        H0[n_rows] = t0;
        H1[n_rows] = t1;
        raw_pb0[n_rows] = pb0;
        raw_pb1[n_rows] = pb1;
        col_to_raw[pc] = static_cast<uint8_t>(n_rows);
        ++n_rows;
    };

    if (out.m >= 1 && !(out.m == deg && n_in < (1 << deg))) {
        try_add96(mask0, mask1);
    }
    for (int e = 1; e < qm1 && n_rows < out.m; e += 2) {
        if (used_exp[e]) continue;
        int ce = e, csz = 0;
        while (!used_exp[ce]) {
            used_exp[ce] = 1u;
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
            while (val != 0u) {
                const int b = formula::ctz64_wire(val);
                r0_b[b] |= jb;
                val &= (val - 1u);
            }
        }
        for (int j = 64; j < n_in; ++j) {
            unsigned val = exp_tbl[pwr];
            pwr += e;
            if (pwr >= qm1) pwr -= qm1;
            const uint64_t jb = uint64_t{1} << (j - 64);
            while (val != 0u) {
                const int b = formula::ctz64_wire(val);
                r1_b[b] |= jb;
                val &= (val - 1u);
            }
        }
        for (int bit = 0; bit < csz && n_rows < out.m; ++bit) {
            try_add96(r0_b[bit], r1_b[bit]);
        }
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

// Algebraic fast synthesizer for the shortened/extended eBCH family (2 <= k < n <= 96).
// Produces byte-identical `EbchShortCode` contents (sys_perm, r_words) to the reference synthesizer.
//
// Idea: the reference accepts check rows in a fixed order (optional overall parity, then the coordinate rows of
// each cyclotomic coset, then unit rows) and returns the systematic form of the resulting check space.  That
// output depends only on the *span* of the accepted rows.  Complete cosets (the common prefix) define a shortened
// cyclic code with generator polynomial g(x), whose systematic parity rows are x^(i-k) mod g(x) -- one shift/xor
// step per information bit, no elimination.  The remaining rows (a partial coset, and rare rank-deficient or unit
// rows) are folded in on the generator side: row h restricted to the information columns (after eliminating the
// parity columns through the stored parity rows) is the residual; its highest set column becomes a new pivot.

[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN inline uint64_t rev64_wire(uint64_t x) noexcept {
    x = ((x >> 1) & 0x5555555555555555ULL) | ((x & 0x5555555555555555ULL) << 1);
    x = ((x >> 2) & 0x3333333333333333ULL) | ((x & 0x3333333333333333ULL) << 2);
    x = ((x >> 4) & 0x0F0F0F0F0F0F0F0FULL) | ((x & 0x0F0F0F0F0F0F0F0FULL) << 4);
    return __builtin_bswap64(x);
}

[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN inline int parity64_wire(uint64_t x) noexcept {
    x ^= x >> 32;
    x ^= x >> 16;
    x ^= x >> 8;
    x ^= x >> 4;
    return static_cast<int>((0x6996u >> (x & 15u)) & 1u);
}

[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN inline uint64_t transpose8x8_wire(uint64_t x) noexcept {
    uint64_t t = (x ^ (x >> 7)) & 0x00AA00AA00AA00AAULL;
    x = x ^ t ^ (t << 7);
    t = (x ^ (x >> 14)) & 0x0000CCCC0000CCCCULL;
    x = x ^ t ^ (t << 14);
    t = (x ^ (x >> 28)) & 0x00000000F0F0F0F0ULL;
    x = x ^ t ^ (t << 28);
    return x;
}

[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) inline void build_short_ebch_poly(int n_in, int k_in, EbchShortCode &out) noexcept {
    out.n  = n_in;
    out.k  = k_in;
    out.m  = n_in - k_in;
    out.pw = (out.m + 63) >> 6;
    const int m = out.m;

    const int deg = (n_in <= 8) ? 3 : ((n_in <= 16) ? 4 : ((n_in <= 32) ? 5 : ((n_in <= 64) ? 6 : 7)));
    const unsigned prim = (deg == 3) ? 0x0Bu
                        : ((deg == 4) ? 0x13u
                        : ((deg == 5) ? 0x25u
                        : ((deg == 6) ? 0x43u : 0x83u)));
    const int qm1 = (1 << deg) - 1;

    uint8_t exp_tbl[256];
    {
        unsigned cur = 1u;
        for (int i = 0; i < qm1; ++i) {
            exp_tbl[i] = static_cast<uint8_t>(cur);
            exp_tbl[i + qm1] = static_cast<uint8_t>(cur);
            cur <<= 1u;
            cur ^= (cur >> deg) * prim;
        }
    }

    uint8_t perm_init[kShortEbchMaxN];
    {
        const int st = formula::stride(n_in);
        int cur_perm = 0;
        for (int j = 0; j < n_in; ++j) {
            perm_init[j] = static_cast<uint8_t>(cur_perm);
            cur_perm += st;
            cur_perm -= (cur_perm >= n_in) ? n_in : 0;
        }
    }

    const uint64_t mask0 = (n_in >= 64) ? ~uint64_t{0} : ((uint64_t{1} << n_in) - 1ULL);
    const uint64_t mask1 = (n_in <= 64) ? 0ULL : ((uint64_t{1} << (n_in - 64)) - 1ULL);

    const int ext = (n_in == (1 << deg)) ? 1 : 0;  // column n-1 only participates in the overall parity row
    const bool overall = (m >= 1) && !(m == deg && n_in < (1 << deg));

    // ---- Step 1: generator polynomial of the complete-coset prefix ------------------------------------------------
    uint64_t g0 = 1ULL, g1 = 0ULL;  // g(x) bits 0..127
    int n_rows = 0;
    int gdeg = 0;
    if (overall) {
        n_rows = 1;
        if (!ext) {
            g0 = 3ULL;  // (x + 1)
            gdeg = 1;
        }
    }

    uint8_t used_exp[128];
    for (int i = 0; i < qm1; ++i) used_exp[i] = 0u;

    int n_acc = n_rows;  // accepted rows in reference order (prefix rows + deferred rank-deficient cosets)
    uint8_t deferred[4];
    int n_def = 0;

    int e = 1;
    for (; e < qm1 && n_acc < m; e += 2) {
        if (used_exp[e]) continue;
        // coset size (without committing the used marks)
        int csz = 0;
        {
            int ce = e;
            do {
                ++csz;
                ce <<= 1;
                if (ce >= qm1) ce -= qm1;
            } while (ce != e);
        }
        const bool deficient = (deg == 6 && (e == 9 || e == 27));  // coordinate rows span only 2 of the 3 equations
        const int rank_e = deficient ? 2 : csz;
        if (n_acc + rank_e > m) break;
        {
            int ce = e;
            for (int t = 0; t < csz; ++t) {
                used_exp[ce] = 1u;
                ce <<= 1;
                if (ce >= qm1) ce -= qm1;
            }
        }
        if (deficient) {
            deferred[n_def++] = static_cast<uint8_t>(e);
            n_acc += rank_e;
            continue;
        }
        // minimal polynomial of alpha^e: v_csz = sum c_i v_i over GF(2), v_t = alpha^(e t)
        uint8_t bvec[8], bcomb[8];
        for (int i = 0; i < 8; ++i) { bvec[i] = 0u; bcomb[i] = 0u; }
        int pe = 0;
        for (int i = 0; i < csz; ++i) {
            unsigned x = exp_tbl[pe];
            unsigned cb = 1u << i;
            for (int bit = deg - 1; bit >= 0; --bit) {
                if ((x >> bit) & 1u) {
                    if (bvec[bit]) {
                        x ^= bvec[bit];
                        cb ^= bcomb[bit];
                    } else {
                        bvec[bit] = static_cast<uint8_t>(x);
                        bcomb[bit] = static_cast<uint8_t>(cb);
                        break;
                    }
                }
            }
            pe += e;
            pe -= (pe >= qm1) ? qm1 : 0;
        }
        unsigned xt = exp_tbl[pe];  // alpha^(e csz)
        unsigned ct = 0u;
        for (int bit = deg - 1; bit >= 0; --bit) {
            if ((xt >> bit) & 1u) {
                xt ^= bvec[bit];
                ct ^= bcomb[bit];
            }
        }
        const unsigned mpoly = (1u << csz) | ct;
        // g <- g * mpoly (carry-less)
        uint64_t n0 = 0ULL, n1 = 0ULL;
        for (int t = 0; t <= csz; ++t) {
            if ((mpoly >> t) & 1u) {
                n0 ^= g0 << t;
                n1 ^= (g1 << t) | (t ? (g0 >> (64 - t)) : 0ULL);
            }
        }
        g0 = n0;
        g1 = n1;
        gdeg += csz;
        n_rows += csz;
        n_acc += csz;
    }
    const int m_full = n_rows;
    const int k_full = n_in - m_full;

    // ---- Step 2: systematic parity rows of the prefix code ------------------------------------------------------
    // Slot r (r < m_full) <-> wire column n-1-r.  Row for information column i is
    //   reg bit r' = coefficient of x^(gdeg-1-r') in x^(i-k_full) mod g   (r' = r - ext)
    uint64_t rw0[kShortEbchMaxN], rw1[kShortEbchMaxN];
    {
        const int md = gdeg;  // polynomial degree == register width
        uint64_t gm0 = 0ULL, gm1 = 0ULL;
        uint64_t top_mask0 = 0ULL, top_mask1 = 0ULL;
        int topbit = md - 1;
        if (md > 0) {
            // gmask bit r = g_{md-r}, r = 0..md-1  (reverse of g's low md+1 bits, dropping g_0)
            const uint64_t a0 = rev64_wire(g1), a1 = rev64_wire(g0);  // rev128(g): coeff j at bit 127-j
            const int sh = 127 - md;                                   // want coeff j at bit md-j
            if (sh == 0) { gm0 = a0; gm1 = a1; }
            else if (sh < 64) { gm0 = (a0 >> sh) | (a1 << (64 - sh)); gm1 = a1 >> sh; }
            else { gm0 = a1 >> (sh - 64); gm1 = 0ULL; }
            if (md >= 64) { top_mask0 = ~uint64_t{0}; top_mask1 = (md == 64) ? 0ULL : ((uint64_t{1} << (md - 64)) - 1ULL); }
            else { top_mask0 = (uint64_t{1} << md) - 1ULL; top_mask1 = 0ULL; }
            gm0 &= top_mask0;
            gm1 &= top_mask1;
        }
        uint64_t s0 = 0ULL, s1 = 0ULL;
        if (md > 0) {
            if (topbit < 64) s0 = uint64_t{1} << topbit; else s1 = uint64_t{1} << (topbit - 64);
        }
        for (int i = k_full - 1; i >= 0; --i) {
            if (md > 0) {
                const uint64_t b = (topbit < 64) ? ((s0 >> topbit) & 1ULL) : ((s1 >> (topbit - 64)) & 1ULL);
                const uint64_t mk = uint64_t{0} - b;
                s1 = (s1 << 1) | (s0 >> 63);
                s0 = s0 << 1;
                s0 &= top_mask0;
                s1 &= top_mask1;
                s0 ^= (gm0 & mk);
                s1 ^= (gm1 & mk);
            }
            if (ext) {
                const uint64_t pb = static_cast<uint64_t>(1 ^ parity64_wire(s0 ^ s1));
                rw1[i] = (s1 << 1) | (s0 >> 63);
                rw0[i] = (s0 << 1) | pb;
            } else {
                rw0[i] = s0;
                rw1[i] = s1;
            }
        }
    }

    // ---- Step 3: remaining check rows folded in on the generator side -----------------------------------------
    uint8_t  pcol[kShortEbchMaxN];
    int      n_app = 0;
    uint64_t piv_app0 = 0ULL, piv_app1 = 0ULL;  // appended pivot columns (info columns promoted to parity)

    uint64_t mf0, mf1;  // mask of the m_full prefix slots
    if (m_full >= 64) { mf0 = ~uint64_t{0}; mf1 = (m_full == 64) ? 0ULL : ((uint64_t{1} << (m_full - 64)) - 1ULL); }
    else { mf0 = (uint64_t{1} << m_full) - 1ULL; mf1 = 0ULL; }

    const bool one_word = (m <= 64) && (k_full <= 64);
    auto add_row = [&](uint64_t r0, uint64_t r1) noexcept {
        if (n_rows >= m) return;
        const uint64_t h0 = r0 & mask0, h1 = r1 & mask1;
        // slot mask: prefix slot s <-> column n-1-s
        const uint64_t a0 = rev64_wire(h1), a1 = rev64_wire(h0);  // column c at bit 127-c
        const int sh = 128 - n_in;                                 // 32..125
        uint64_t s0, s1;
        if (sh < 64) { s0 = (a0 >> sh) | (a1 << (64 - sh)); s1 = a1 >> sh; }
        else { s0 = a1 >> (sh - 64); s1 = 0ULL; }
        s0 &= mf0;
        s1 &= mf1;
        for (int a = 0; a < n_app; ++a) {
            const int pc = pcol[a];
            const uint64_t bit = (pc < 64) ? ((h0 >> pc) & 1ULL) : ((h1 >> (pc - 64)) & 1ULL);
            const int sl = m_full + a;
            if (sl < 64) s0 |= bit << sl; else s1 |= bit << (sl - 64);
        }
        uint64_t rho0 = 0ULL, rho1 = 0ULL;
        if (one_word) {
            for (int i = 0; i < k_full; ++i) {
                rho0 |= static_cast<uint64_t>(parity64_wire(s0 & rw0[i])) << i;
            }
            rho0 = (rho0 ^ h0) & ~piv_app0;
            rho0 &= (k_full >= 64) ? ~uint64_t{0} : ((uint64_t{1} << k_full) - 1ULL);
        } else {
            for (int i = 0; i < k_full; ++i) {
                const uint64_t pb = static_cast<uint64_t>(parity64_wire((s0 & rw0[i]) ^ (s1 & rw1[i])));
                if (i < 64) rho0 |= pb << i; else rho1 |= pb << (i - 64);
            }
            rho0 = (rho0 ^ h0) & ~piv_app0;
            rho1 = (rho1 ^ h1) & ~piv_app1;
            if (k_full < 64) { rho0 &= (uint64_t{1} << k_full) - 1ULL; rho1 = 0ULL; }
            else if (k_full < 128) { rho1 &= (uint64_t{1} << (k_full - 64)) - 1ULL; }
        }
        if ((rho0 | rho1) == 0ULL) return;
        const int istar = (rho1 != 0ULL) ? (64 + formula::msb64_wire(rho1)) : formula::msb64_wire(rho0);
        // Insert the new slot at its final (descending pivot column) position so the stored rows stay in output order.
        int pos = 0;
        for (int a2 = 0; a2 < n_app; ++a2) pos += (pcol[a2] > istar) ? 1 : 0;
        const int sp = m_full + pos;  // slot index of the new parity bit
        const uint64_t star0 = rw0[istar], star1 = rw1[istar];
        if (one_word) {
            const uint64_t lowm = (uint64_t{1} << sp) - 1ULL;
            const uint64_t st0 = (star0 & lowm) | ((star0 & ~lowm) << 1);
            for (int i = 0; i < k_full; ++i) {
                const uint64_t rb = (rho0 >> i) & 1ULL;
                const uint64_t w = rw0[i];
                rw0[i] = ((w & lowm) | ((w & ~lowm) << 1) | (rb << sp)) ^ (st0 & (uint64_t{0} - rb));
            }
        } else {
            uint64_t st0, st1;
            uint64_t lm0, lm1;
            if (sp < 64) {
                lm0 = (uint64_t{1} << sp) - 1ULL; lm1 = 0ULL;
                st0 = (star0 & lm0) | ((star0 & ~lm0) << 1);
                st1 = (star1 << 1) | (star0 >> 63);
            } else {
                lm0 = ~uint64_t{0}; lm1 = (uint64_t{1} << (sp - 64)) - 1ULL;
                st0 = star0;
                st1 = (star1 & lm1) | ((star1 & ~lm1) << 1);
            }
            for (int i = 0; i < k_full; ++i) {
                const uint64_t rb = (i < 64) ? ((rho0 >> i) & 1ULL) : ((rho1 >> (i - 64)) & 1ULL);
                const uint64_t mk = uint64_t{0} - rb;
                const uint64_t w0 = rw0[i], w1 = rw1[i];
                uint64_t n0, n1;
                if (sp < 64) {
                    n0 = (w0 & lm0) | ((w0 & ~lm0) << 1) | (rb << sp);
                    n1 = (w1 << 1) | (w0 >> 63);
                } else {
                    n0 = w0;
                    n1 = (w1 & lm1) | ((w1 & ~lm1) << 1) | (rb << (sp - 64));
                }
                rw0[i] = n0 ^ (st0 & mk);
                rw1[i] = n1 ^ (st1 & mk);
            }
        }
        for (int a2 = n_app; a2 > pos; --a2) pcol[a2] = pcol[a2 - 1];
        pcol[pos] = static_cast<uint8_t>(istar);
        ++n_app;
        if (istar < 64) piv_app0 |= uint64_t{1} << istar; else piv_app1 |= uint64_t{1} << (istar - 64);
        ++n_rows;
    };

    if (n_rows < m) {
        const int j_lim = (n_in < qm1) ? n_in : qm1;
        const int groups = (j_lim + 7) >> 3;
        auto add_coset = [&](int ec, int csz) noexcept {
            alignas(8) uint8_t rowb[8][16];
            for (int b = 0; b < 8; ++b) {
                for (int g = 0; g < 16; ++g) rowb[b][g] = 0u;
            }
            int ie[9];
            ie[0] = 0;
            for (int i = 1; i < 9; ++i) {
                int v = ie[i - 1] + ec;
                v -= (v >= qm1) ? qm1 : 0;
                ie[i] = v;
            }
            int base = 0;
            for (int g = 0; g < groups; ++g) {
                uint64_t x = 0ULL;
                const int jb = g << 3;
                for (int i = 0; i < 8; ++i) {
                    const uint64_t v = (jb + i < j_lim) ? static_cast<uint64_t>(exp_tbl[base + ie[i]]) : 0ULL;
                    x |= v << (8 * i);
                }
                base += ie[8];
                base -= (base >= qm1) ? qm1 : 0;
                const uint64_t tx = transpose8x8_wire(x);
                for (int b = 0; b < csz; ++b) rowb[b][g] = static_cast<uint8_t>(tx >> (8 * b));
            }
            for (int bit = 0; bit < csz && n_rows < m; ++bit) {
                uint64_t r0, r1;
                __builtin_memcpy(&r0, &rowb[bit][0], 8);
                __builtin_memcpy(&r1, &rowb[bit][8], 8);
                add_row(r0, r1);
            }
        };
        for (int d = 0; d < n_def; ++d) add_coset(deferred[d], 3);
        for (; e < qm1 && n_rows < m; e += 2) {
            if (used_exp[e]) continue;
            int ce = e, csz = 0;
            while (!used_exp[ce]) {
                used_exp[ce] = 1u;
                ++csz;
                ce <<= 1;
                if (ce >= qm1) ce -= qm1;
            }
            add_coset(e, csz);
        }
        for (int j = 0; j < n_in && n_rows < m; ++j) {
            add_row((j < 64) ? (uint64_t{1} << j) : 0ULL, (j >= 64) ? (uint64_t{1} << (j - 64)) : 0ULL);
        }
    }

    // ---- Step 4: emit ---------------------------------------------------------------------------------------------
    // Parity order: prefix slots (columns n-1 .. n-m_full), then appended pivots in descending column order.
    for (int r = 0; r < m_full; ++r) out.sys_perm[k_in + r] = perm_init[n_in - 1 - r];

    for (int a = 0; a < n_app; ++a) out.sys_perm[k_in + m_full + a] = perm_init[pcol[a]];

    int info_cnt = 0;
    for (int i = 0; i < k_full; ++i) {
        const uint64_t pv = (i < 64) ? (piv_app0 >> i) : (piv_app1 >> (i - 64));
        if (pv & 1ULL) continue;
        out.sys_perm[info_cnt] = perm_init[i];
        out.r_words[info_cnt][0] = rw0[i];
        out.r_words[info_cnt][1] = rw1[i];
        ++info_cnt;
    }
    // Information columns above k_full cannot exist: the prefix parity occupies the top m_full columns.
}

// Pure zero-table on-the-fly shortened/extended eBCH synthesizer (`2 <= k < n <= 96`, `0 B` `.rodata`!).
[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) constexpr void synthesize_short_ebch(int n_in, int k_in, EbchShortCode &out) noexcept {
    out.n  = n_in;
    out.k  = k_in;
    out.m  = n_in - k_in;
    out.pw = (out.m + 63) >> 6;

    const int deg = (n_in <= 8) ? 3 : ((n_in <= 16) ? 4 : ((n_in <= 32) ? 5 : ((n_in <= 64) ? 6 : 7)));
    const unsigned prim = (deg == 3) ? 0x0Bu
                        : ((deg == 4) ? 0x13u
                        : ((deg == 5) ? 0x25u
                        : ((deg == 6) ? 0x43u : 0x83u)));
    const int qm1 = (1 << deg) - 1;

    uint8_t exp_tbl[256];
    unsigned cur = 1u;
    for (int i = 0; i < qm1; ++i) {
        exp_tbl[i]       = static_cast<uint8_t>(cur);
        exp_tbl[i + qm1] = static_cast<uint8_t>(cur);
        cur <<= 1u;
        if (cur & (1u << deg)) cur ^= prim;
    }

    uint8_t perm_init[kShortEbchMaxN];
    const int st = formula::stride(n_in);
    int cur_perm = 0;
    for (int j = 0; j < n_in; ++j) {
        perm_init[j] = static_cast<uint8_t>(cur_perm);
        cur_perm += st;
        if (cur_perm >= n_in) cur_perm -= n_in;
    }

    const uint64_t mask0 = (n_in >= 64) ? ~uint64_t{0} : ((uint64_t{1} << n_in) - 1ULL);
    const uint64_t mask1 = (n_in <= 64) ? 0ULL : ((uint64_t{1} << (n_in - 64)) - 1ULL);

    uint8_t used_exp[128]{};

    if (n_in <= 64) {
        build_short_ebch_le64(n_in, deg, qm1, exp_tbl, perm_init, mask0, mask1, used_exp, out);
    } else {
        build_short_ebch_gt64(n_in, deg, qm1, exp_tbl, perm_init, mask0, mask1, used_exp, out);
    }
}

#if defined(__GNUC__) && !defined(__clang__) && defined(__x86_64__)
#pragma GCC pop_options
#endif

// Compile-time form of the same wire construction, used only to derive the fixed
// 32/16 Walsh coordinate maps.  The runtime path always synthesizes on demand.
template<int N, int K>
consteval EbchShortCode fixed_short_code() {
    EbchShortCode code{};
    synthesize_short_ebch(N, K, code);
    return code;
}

// Each nonzero column of a binary simplex generator occurs once per
// period. The first columns are systematic. Every prefix of the seven
// columns has maximum possible minimum distance for dimension three.
static BOBCAT_WIRE_SCALAR_FN inline bool build_short_rows(int n, int k, EbchShortCode &out) noexcept {
    const int m = n - k;
    const bool simplex = (k == 2 && (n == 4 || n >= 7)) || (k == 3 && n >= 8);
    const bool dual = m <= 6 && n >= (1 << m);
    const unsigned id = short_data::parent(n, k);
    if (!simplex && !dual && !id) return false;

    out.n = n;
    out.k = k;
    out.m = m;
    out.pw = (m + 63) / 64;
    for (int i = 0; i < n; ++i) out.sys_perm[i] = static_cast<uint8_t>(i);
    if (simplex) {
        for (int i = 0; i < k; ++i) {
            uint64_t a = 0, b = 0;
            // Parity column sequence 3,2,1 or 7,3,5,6,1,2,4 (low nibble first).
            const unsigned seq = k == 2 ? 0x123u : 0x4216537u;
            const int period = (1 << k) - 1;
            for (int j = 0; j < m; ++j) {
                const uint64_t bit = (seq >> (4 * (j % period) + i)) & 1u;
                if (j < 64) a |= bit << j;
                else b |= bit << (j - 64);
            }
            out.r_words[i][0] = a;
            out.r_words[i][1] = b;
        }
    } else if (dual) {
        // H = [P^T | I]. Reserve one copy of every unit column for I,
        // then balance the remaining copies across all nonzero syndromes.
        const unsigned limit = 1u << m;
        unsigned col = 1;
        bool first = true;
        for (int i = 0; i < k; ++i) {
            while (first && (col & (col - 1u)) == 0) ++col;
            out.r_words[i][0] = col;
            out.r_words[i][1] = 0;
            if (++col == limit) {
                first = false;
                col = 1;
            }
        }
    } else {
        const uint32_t mask = (1u << m) - 1u;
        const unsigned start = (id & 127u) - 1u;
        for (int i = 0; i < k; ++i) {
            const unsigned r = start + static_cast<unsigned>(i);
            out.r_words[i][0] = (id & 128u ? short_data::wide[r] : short_data::narrow[r]) & mask;
            out.r_words[i][1] = 0;
        }
    }
    return true;
}

[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN inline void build_short_ebch_nk(int n, int k, EbchShortCode &out) noexcept {
    if (n - k == 1) {
        out.n = n;
        out.k = k;
        out.m = out.pw = 1;
        const int stride = formula::stride(n);
        int pos = 0;
        for (int i = 0; i < k; ++i) {
            out.sys_perm[i] = uint8_t(pos);
            out.r_words[i][0] = 1;
            out.r_words[i][1] = 0;
            pos += stride;
            if (pos >= n) pos -= n;
        }
        out.sys_perm[k] = uint8_t(pos);
        return;
    }
    if (build_short_rows(n, k, out)) return;
    if (n >= 9) {
        build_short_ebch_poly(n, k, out);
        return;
    }
    synthesize_short_ebch(n, k, out);
}

[[maybe_unused]] static BOBCAT_WIRE_SCALAR_FN inline void encode_short_ebch(const EbchShortCode &code, const uint64_t *bits, uint8_t *tx_phys) noexcept {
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
static inline bool encode_single_block_u64(int n,int k,const uint64_t *u,uint8_t *tx) noexcept {
    EbchShortCode code;
    build_short_ebch_nk(n,k,code);
    encode_short_ebch(code,u,tx);
    return true;
}
static inline void load_subblock_u64(const uint8_t *msg_bytes, uint32_t k_off, uint32_t k_len,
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

static inline void store_subblock_u64(const uint64_t u_in[16], uint32_t k_off, uint32_t k_len,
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

} // namespace bobcat::fec::BOBCAT_WIRE_TU_NS

namespace bobcat::fec {
namespace short_wire = BOBCAT_WIRE_TU_NS;
} // namespace bobcat::fec

#endif // BOBCAT_FEC_WIRE_SHORT_HPP
