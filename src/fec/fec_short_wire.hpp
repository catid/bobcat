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

namespace bobcat::fec::BOBCAT_WIRE_TU_NS {

inline constexpr uint32_t kMaxTotalBits = 65536u;
inline constexpr int kShortEbchMaxN = 96;
inline constexpr int kMaxBlockN = 96;
constexpr bool params_valid(uint32_t n_bits, uint32_t k_bits) noexcept {
    return (n_bits >= 1u) && (n_bits <= kMaxTotalBits) &&
           (k_bits >= 1u) && (k_bits <= n_bits);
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

constexpr unsigned bit_u64(const uint64_t *u, int i) noexcept {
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

static inline int ctz64_wire(uint64_t x) noexcept {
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

static inline int msb64_wire(uint64_t x) noexcept {
#if defined(__x86_64__) || defined(_M_X64)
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
#else
    return 63 - __builtin_clzll(x);
#endif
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

BOBCAT_WIRE_SCALAR_FN static inline void zero_bytes_wire(void *dst, size_t n) noexcept {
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

// Dense `n <= 64` and two-word `65 <= n <= 96` halves of the synthesizer, kept as separate out-of-line
// functions so each call site only touches (and a JIT runtime only compiles) the half it needs.
BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) static inline void build_short_ebch_le64(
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
        uint64_t rb[8];
        zero_bytes_wire(rb, static_cast<size_t>(csz) * sizeof(uint64_t));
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

BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) static inline void build_short_ebch_gt64(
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
        uint64_t r0_b[8], r1_b[8];
        zero_bytes_wire(r0_b, static_cast<size_t>(csz) * sizeof(uint64_t));
        zero_bytes_wire(r1_b, static_cast<size_t>(csz) * sizeof(uint64_t));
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

// Pure zero-table on-the-fly shortened/extended eBCH synthesizer (`2 <= k < n <= 96`, `0 B` `.rodata`!).
BOBCAT_WIRE_SCALAR_FN __attribute__((noinline)) static inline void build_short_ebch_nk(int n_in, int k_in, EbchShortCode &out) noexcept {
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

    uint8_t used_exp[128];
    zero_bytes_wire(used_exp, static_cast<size_t>(qm1));

    if (n_in <= 64) {
        build_short_ebch_le64(n_in, deg, qm1, exp_tbl, perm_init, mask0, mask1, used_exp, out);
    } else {
        build_short_ebch_gt64(n_in, deg, qm1, exp_tbl, perm_init, mask0, mask1, used_exp, out);
    }
}

BOBCAT_WIRE_SCALAR_FN static inline void encode_short_ebch(const EbchShortCode &code, const uint64_t *bits, uint8_t *tx_phys) noexcept {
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
