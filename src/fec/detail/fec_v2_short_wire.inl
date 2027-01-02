// Bobcat 2.0
// SPDX-License-Identifier: BSD-3-Clause

#include "fec_v2_short.hpp"
namespace bobcat::fec_detail::v2short {
namespace short_data {
// Exact optimal short parent tables from Bobcat (892 B total .rodata):
// Golay [24,12,8], [12,4], [16,5], [18,9], [21,5], [24,14], [32,17], [33,23], etc.
static constexpr uint16_t narrow[] = {
    0xceu, 0x3eu, 0xd9u, 0xb5u,
    0xd7cu, 0xb9eu, 0x34cfu, 0x637u, 0x13e5u,
    0x12eu, 0xd6u, 0x165u, 0x1bdu, 0x19au, 0x172u, 0xabu, 0x1c3u, 0x15fu,
    0x9ab5u, 0x516fu, 0x4f33u, 0xb1f2u, 0x6ceau,
    0x3c67u, 0x495bu, 0x3ed2u, 0x639eu, 0x7d95u, 0x4ba3u, 0x665du, 0x34bbu,
    0x61edu, 0x3b74u, 0x776au, 0x7eacu,
    0x11eu, 0x334u, 0x12du, 0x27bu, 0x247u, 0x1fau, 0x3b3u, 0x6eu,
    0x75u, 0xcdu, 0x3aeu, 0xbfu, 0x2d2u, 0x398u,
    0x4fffu, 0x6a9du, 0x3f2fu, 0x27ecu, 0x21b5u, 0x582bu, 0xd4bu, 0x40dbu,
    0x71eu, 0xaeau, 0x77d9u, 0x69f8u, 0x4cacu, 0x345fu, 0x13cfu, 0x3e50u, 0x30e9u,
    0x2bdu, 0x275u, 0x1aeu, 0x7bu, 0x157u, 0xf6u, 0x3c2u, 0x366u,
    0x1e3u, 0x185u, 0x25cu, 0x99u, 0x31au, 0xcbu, 0x3abu, 0x38cu,
    0x253u, 0x1edu, 0x292u, 0x1b2u, 0x26au, 0x2a6u,
    0x7u, 0xbu, 0x13u, 0x1du, 0x1eu,
};
static constexpr uint32_t wide[] = {
    0x1366d3u, 0x2dd0deu, 0x1e31f9u, 0xa9d97u, 0x2faf30u,
    0x269fu, 0x1e147u, 0x16c2du, 0x17ac1u, 0x1ba37u, 0xb8dcu, 0x1b760u,
    0x384f9bu, 0x2e9c96u, 0x8faccu, 0x33acd9u, 0x3b813fu, 0x2cf439u, 0x25c3f8u,
    0x57345du, 0x6ce47au, 0x4f8eb7u, 0x50edadu, 0x2aff14u,
    0x339fbu, 0xb4b9u, 0x1d5a4u, 0x2f137u, 0x26d70u, 0x43fau, 0x1cb0bu, 0x33466u, 0x7ec4u, 0xe62eu,
    0xfb18u, 0x8679u, 0x19d0du, 0x1d996u, 0x5c77u, 0x17e84u, 0x14be8u, 0x1cb8u,
    0xb24du, 0x353bu, 0x245eu, 0x136eau, 0x193a3u, 0x35c7u,
    0x166c0dfu, 0x1d519fau, 0x18fe538u, 0x1d0ee2fu, 0xed9e49u, 0x1feb384u,
    0xa37c2u, 0xc9ea3u, 0x55789u, 0x87bacu, 0xe1857u, 0x32b36u, 0x8a26fu, 0xb4ae1u,
    0xf843eu, 0xcd35au, 0x9f630u,
    0x13e91c6u, 0x16cccb2u, 0xdc3ba8u, 0x1842fd3u, 0x185d2eau, 0x14f6515u, 0x1b8fc9u, 0x1297fe4u,
    0x457a4u, 0x306e6u, 0x41d4bu, 0x7accau, 0x7422bu, 0x6b1fbu, 0x56bbeu, 0x9cdf7u,
    0xad529u, 0x8833fu, 0xbba39u, 0xb357cu, 0x4e14eu,
};
static constexpr uint8_t selector[324] = {
      0,  67,
     36,  89,  67,
      1,   5,   0,   0,
      1,   5,  10,   0,   0,
      5,   5,  10,   0,   0,   0,
      5,   5,  10,  10,   0,   0,   0,
      0,   5,  10,  10,  10,   0,   0,   0,
      5,   0,  24,  10,  10,  10,   0,   0,   0,
      5,   5,  24,  24,  10,  10,  24,   0,   0,   0,
      5,   5,  24,  24,  24,  10,  24,   0,   0,   0,   0,
    129,   5,  24,  24,  24,  24,  24,  24,   0,   0,   0,   0,
     19,  19,  24,  24,  24,  24,  24,  24,  24,   0,   0,   0,   0,
    129,  19, 134,  24,  24,  24,  24,  24,  24,  36,   0,   0,   0,   0,
    129, 129, 134, 134,  24,  24,  24,  24,  24,  36,  36,   0,   0,   0,   0,
    129, 129, 134, 134,  24,  24,  24,  24,  24,  36,  36,   0,   0,   0,   0,   0,
    129, 129, 141, 134, 153,  24,  24,  24,  24,   0,  36,  67,   0,   0,   0,   0,   0,
    129, 129, 141, 141, 153, 153,  24,  24,  24, 163,   0,  67,  67,   0,   0,   0,   0,   0,
    129, 129, 141, 141, 153, 153, 153,  24,  24, 163, 163,   0,  67,  67,   0,   0,   0,   0,   0,
    148, 129, 141, 141, 183, 153, 153, 163,  24, 163, 163,   0,   0,  67,  67,   0,   0,   0,   0,   0,
    177, 148, 177, 141, 183, 183, 153, 183, 163, 163, 163,  50,   0,   0,  67,  67,   0,   0,   0,   0,   0,
    177, 177, 177, 141,   0, 183, 183, 183, 202, 163, 163,  50,  50,   0,   0,  67,  67,   0,   0,   0,   0,   0,
      0, 177, 177, 194,   0,   0, 183, 183, 202, 202, 163,  50,  50,  50,   0,   0,  67,  67,   0,   0,   0,   0,   0,
      0,   0, 177, 194, 194,   0,   0, 183, 202, 202, 163,   0,  50,  50,   0,   0,   0,  67,  67,   0,   0,   0,   0,   0,
      0,   0,   0, 194, 194,   0,   0,   0, 202, 202,   0,   0,   0,  50,   0,   0,   0,   0,  67,   0,   0,   0,   0,   0,   0,
};
static inline unsigned parent(int n, int k) noexcept {
    return (n >= 9 && n <= 32 && k >= 4 && k <= n - 4)
        ? selector[(n - 9) * (n - 6) / 2 + k - 4] : 0u;
}
} // namespace short_data
__attribute__((noinline)) void build_alg_plan(int n, int k, AlgPlan &out) noexcept {
    const int p = n - k;
    out.n = n;
    out.k = k;
    out.p = p;

    // Optimal pre-2006 short parents (Golay 24/12, [32,17], [32,23], etc.)
    if (const unsigned id = short_data::parent(n, k); id != 0u) {
        const u32 mask = (p == 32) ? ~u32(0) : ((u32(1) << p) - 1u);
        const unsigned start = (id & 127u) - 1u;
        for (int i = 0; i < n; ++i) out.sys_perm[i] = u8(i);
        for (int i = 0; i < k; ++i) {
            const unsigned r = start + unsigned(i);
            const u32 col = ((id & 128u) ? short_data::wide[r] : short_data::narrow[r]) & mask;
            out.set(i, col);
        }
        for (int r = 0; r < p; ++r) out.set(k + r, unit(r));
        return;
    }

    const int deg = (n <= 8) ? 3 : (n <= 16) ? 4 : (n <= 32) ? 5 :
                    (n <= 64) ? 6 : (n <= 128) ? 7 : (n <= 256) ? 8 : (n <= 512) ? 9 : 10;

    auto perm = [st = stride_n(n), n](int j) { return u16((j*st)%n); };


    // Balanced nonzero dual columns for p <= 6 (or p <= deg && n >= (1<<p)):
    // Guarantees A_1 = 0 (d_min >= 2) and minimum A_2 by convexity.
    if (p <= 6 || (p <= deg && n >= (1 << p))) {
        for (int j = 0; j < n; ++j) out.sys_perm[j] = perm(j);
        const u32 lim = u32(1) << p;
        u32 col = 1;
        bool first = true;
        for (int i = 0; i < k; ++i) {
            while (first && (col & (col - 1u)) == 0u) ++col;
            out.set(out.sys_perm[i], col);
            if (++col == lim) {
                first = false;
                col = 1;
            }
        }
        for (int r = 0; r < p; ++r) out.set(out.sys_perm[k + r], unit(r));
        return;
    }
    // General shortened/extended primitive BCH over GF(2^deg) (degree 3 through 10)
    static constexpr u32 prims[8] = {0x0Bu, 0x13u, 0x25u, 0x43u, 0x83u, 0x11Du, 0x211u, 0x409u};
    const u32 prim = prims[deg - 3];
    const int qm1 = (1 << deg) - 1;
    u16 exp_tbl[1024];
    u32 cur = 1;
    for (int i = 0; i < qm1; ++i) {
        exp_tbl[i] = u16(cur);
        cur <<= 1;
        if (cur & (u32(1) << deg)) cur ^= prim;
    }

    u64 mask[kWords] = {};
    for (int j = 0; j < n; ++j) mask[j >> 6] |= u64(1) << (j & 63);

    u64 H[80][kWords] = {};
    u16 piv_col[80] = {};
    u8 col_to_row[kMaxN];
    __builtin_memset(col_to_row, 0xFF, sizeof(col_to_row));
    u64 par_mask[kWords] = {};
    int n_rows = 0;

    auto try_add = [&](const u64 r[kWords]) noexcept {
        if (n_rows >= p) return;
        u64 t[kWords];
#if defined(__wasm__)
        #pragma clang loop unroll(disable)
#endif
        for (int w = 0; w < kWords; ++w) t[w] = r[w] & mask[w];
        for (int i = 0; i < n_rows; ++i) {
            const int pc = piv_col[i];
            if ((t[pc >> 6] >> (pc & 63)) & 1ULL) {
#if defined(__wasm__)
                #pragma clang loop unroll(disable)
#endif
                for (int w = 0; w < kWords; ++w) t[w] ^= H[i][w];
            }
        }
        int pc = -1;
        for (int w = kWords - 1; w >= 0; --w) {
            if (t[w]) { pc = (w << 6) + msb64(t[w]); break; }
        }
        if (pc < 0) return;
        for (int i = 0; i < n_rows; ++i) {
            if ((H[i][pc >> 6] >> (pc & 63)) & 1ULL) {
#if defined(__wasm__)
                #pragma clang loop unroll(disable)
#endif
                for (int w = 0; w < kWords; ++w) H[i][w] ^= t[w];
            }
        }
#if defined(__wasm__)
        #pragma clang loop unroll(disable)
#endif
        for (int w = 0; w < kWords; ++w) H[n_rows][w] = t[w];
        piv_col[n_rows] = u16(pc);
        col_to_row[pc] = u8(n_rows);
        par_mask[pc >> 6] |= u64(1) << (pc & 63);
        ++n_rows;
    };

    if (!(p == deg && n < (1 << deg))) {
        try_add(mask);
    }
    u8 used[1024] = {};
    const int j_lim = (n < qm1) ? n : qm1;
    for (int e = 1; e < qm1 && n_rows < p; e += 2) {
        if (used[e]) continue;
        int ce = e;
        while (!used[ce]) {
            used[ce] = 1;
            ce <<= 1;
            if (ce >= qm1) ce -= qm1;
        }
        u64 rb[10][kWords] = {};
        int pwr = 0;
        for (int j = 0; j < j_lim; ++j) {
            u32 val = exp_tbl[pwr];
            pwr += e;
            if (pwr >= qm1) pwr -= qm1;
            const u64 jb = u64(1) << (j & 63);
            const int jw = j >> 6;
            while (val) {
                const int b = ctz32(val);
                rb[b][jw] |= jb;
                val &= val - 1;
            }
        }
        for (int b = 0; b < deg && n_rows < p; ++b) try_add(rb[b]);
    }
    for (int j = 0; j < n && n_rows < p; ++j) {
        u64 u[kWords] = {};
        u[j >> 6] = u64(1) << (j & 63);
        try_add(u);
    }

    int info_cnt = 0;
    for (int c = 0; c < n; ++c) {
        if (!((par_mask[c >> 6] >> (c & 63)) & 1ULL)) {
            out.sys_perm[info_cnt] = perm(c);
            out.set(perm(c), 0);
            ++info_cnt;
        }
    }
    int par_cnt = 0;
    for (int c = n - 1; c >= 0; --c) {
        if ((par_mask[c >> 6] >> (c & 63)) & 1ULL) {
            out.sys_perm[k + par_cnt] = perm(c);
            const int rr = col_to_row[c];
            const Checks rbit = unit(par_cnt);
            for (int j = 0; j < n; ++j) {
                if (!((par_mask[j >> 6] >> (j & 63)) & 1ULL) &&
                    ((H[rr][j >> 6] >> (j & 63)) & 1ULL)) {
                    out.set(perm(j),out.column(perm(j))|rbit);
                }
            }
            ++par_cnt;
        }
    }
    for (int r = 0; r < p; ++r) out.set(out.sys_perm[k + r], unit(r));
}
__attribute__((noinline)) void build_fwht_plan(int n, int k, FwhtPlan &out) noexcept {
    out.n = n;
    out.k = k;
    const int p = n - k;

    out.period = n;
    const auto mode = v2::mode(v2::Engine::Fwht, n, k);
    if (mode == v2::Mode::Block422) {
        // The two information bits and parity columns of [4,2,2].
        out.sys_pos[0]=0; out.sys_pos[1]=1;
        out.col[0]=1; out.col[1]=2; out.col[2]=3; out.col[3]=2;
        return;
    }
    // Retain optimal short parents (Golay 24/12, RM(2,5) 32/16, eBCH <= 48)
    if (mode == v2::Mode::Parent) {
        AlgPlan alg{};
        build_alg_plan(n, k, alg);
        for (int i = 0; i < k; ++i) {
            out.sys_pos[i] = alg.sys_perm[i];
            out.col[alg.sys_perm[i]] = u16(1u << i);
        }
        for (int r = 0; r < p; ++r) {
            u16 c = 0;
            for (int i = 0; i < k; ++i) {
                if ((u32(alg.column(alg.sys_perm[i])) >> r) & 1u) c |= u16(1u << i);
            }
            out.col[alg.sys_perm[k + r]] = c;
        }
        return;
    }

    // Full simplex for small dimensions. Bound the mother at 1024
    // symbols for long frames to keep the folded sums in L1.
    if (mode == v2::Mode::Simplex || mode == v2::Mode::Hashed) {
        const bool simplex = mode == v2::Mode::Simplex;
        const int len = simplex ? (1 << k) - 1 : (n > 2048 ? 1024 : n);
        out.period = len;
        for (int i = 0; i < k; ++i) out.sys_pos[i] = u16(simplex ? (1 << i) - 1 : i);
        for (int i = 0; i < len; ++i) {
            if constexpr (BOBCAT_MAX_BLOCK <= 256) {
                out.col[i] = u16(i + 1);
                continue;
            }
            u32 x = u32(i + 1);
            x = (x ^ (x >> 16)) * 0x7feb352du;
            x = (x ^ (x >> 15)) * 0x846ca68bu;
            x ^= x >> 16;
            out.col[i] = u16(simplex ? i + 1 : i < k ? 1 << i : 1 + x % ((1u << k) - 1));
        }
        return;
    }
    // Unified primitive LFSR simplex-prefix columns over GF(2^k) (d_min=29@96/16, 30@97/16, 74@192/16, 101@256/16)
    static constexpr u32 kPrims[17] = {
        0, 0, 0x7u, 0xBu, 0x13u, 0x25u, 0x43u, 0x89u,
        0x11Du, 0x211u, 0x409u, 0x805u, 0x1053u, 0x201Bu, 0x4443u, 0x8003u, 0x1100Bu
    };
    const u32 prim = kPrims[k];
    const u32 hi_bit = u32(1) << k;
    const int st = stride_n(n);
    int pos = 0;
    u32 x = 1;
    for (int j = 0; j < n; ++j) {
        out.col[pos] = u16(x);
        if (j < k) out.sys_pos[j] = u16(pos);
        x <<= 1;
        if (x & hi_bit) x ^= prim;
        pos += st;
        if (pos >= n) pos -= n;
    }
}
static __attribute__((noinline)) bool trellis_solve(TrellisPlan &w, bool fixed) noexcept {
    struct Lin {
        u64 b[(kPeriod+63)/64];
        u32 a;
        __attribute__((noinline)) void add(const Lin &z) noexcept {
            a ^= z.a;
#if defined(__wasm__)
            #pragma clang loop unroll(disable)
#endif
            for (int j = 0; j < (kPeriod+63)/64; ++j) b[j] ^= z.b[j];
        }
    };
    Lin h[12]{}, rows[12]{};
    int rank = 0;
    for (int j = 0; j < w.v; ++j) h[j].a = u32(1) << j;
    auto insert = [&](Lin &x) __attribute__((noinline)) {
        while (x.a) {
            int j = ctz32(x.a);
            if (!rows[j].a) { rows[j] = x; ++rank; return; }
            x.add(rows[j]);
        }
    };
    for (int i = 0; i < w.t && rank < w.v; ++i) {
        int p = w.base[i], f = w.legs[i];
        Lin u{};
        bool pivot = true;
        while (f) {
            int l = ctz32(f);
            f &= f - 1;
            Lin z{};
            z.b[p >> 6] = u64(1) << (p & 63);
            ++p;
            for (int b = w.g[l] >> 1; b; b &= b - 1) z.add(h[ctz32(b)]);
            if (pivot) { u = z; pivot = false; }
            else if (!fixed) { z.add(u); insert(z); }
        }
        for (int j = w.v - 1; j; --j) h[j] = h[j - 1];
        h[0] = u;
    }
    for (int j = 0; j < w.v && rank < w.v; ++j) {
        h[j].a ^= u32(1) << j;
        insert(h[j]);
    }
    if (rank != w.v) return false;
    __builtin_memset(w.seam, 0, sizeof(w.seam));
    for (int j = w.v - 1; j >= 0; --j) {
        auto &x = rows[j];
        while (x.a != (u32(1) << j)) x.add(rows[ctz32(x.a ^ (u32(1) << j))]);
#if defined(__wasm__)
        #pragma clang loop unroll(disable)
#endif
        for (int a = 0; a < (kPeriod+63)/64; ++a)
            for (u64 b = x.b[a]; b; b &= b - 1)
                w.seam[64 * a + ctz64(b)] |= u16(1u << j);
    }
    return true;
}

// A single wire builder for cached and uncached plans. In particular,
// both paths always retain leg zero for a punctured pair.
void build_trellis_plan(int n, int k, TrellisPlan &w) noexcept {
    __builtin_memset(&w,0,sizeof(w));
    w.n = n;
    w.k = k;
    // At short lengths termination punctures too many of the
    // available legs. Close the short ring in both memory profiles.
    const auto mode = v2::mode(v2::Engine::Trellis, n, k);
    w.terminated = mode == v2::Mode::Terminated10;
    w.v = mode == v2::Mode::Circular12 ? 12 : 10;
    w.s = 1 << w.v;
    w.mask = w.s - 1;
    w.r = int(v2::trellis_checks(n, k));
    const int data = k + w.r;
    w.t = data + (w.terminated ? w.v : 0);
    const int rotation = (kMaxN >= 512 && n == 512 && k == 256) ? 170 : 0;
    if (w.r) {
        const int poly = w.r == 2 ? 7 : 0x1d;
        for (int j = data - 1, a = 1; j >= 0; --j) {
            w.col[(j + data - rotation) % data] = u8(a);
            a <<= 1;
            if (a >= (1 << w.r)) a ^= poly;
        }
        if (rotation) {
            u8 inv[16]{};
            for (int a = 1; a < 16; ++a) {
                int b = 0;
                for (int j = 0; j < 4; ++j)
                    if ((a >> j) & 1) b ^= w.col[data-1-j];
                inv[b] = u8(a);
            }
            for (int j = 0; j < data; ++j) w.col[j] = inv[w.col[j]];
        }
    }
    w.m = int(v2::trellis_legs(n, w.t));
    w.period = n < w.m*w.t ? n : w.m*w.t;
    constexpr u16 taps[2][4][8] = {
        {{02473,03217}, {02353,02671,03175}, {02327,02353,02671,03175},
         {03117,02751,03535,02465,03337,02263,02677,03453}},
        {{010627,016765}, {010533,010675,017661}, {011145,012477,015573,016727},
         {011345,012467,015571,014577,013155,010477,016573,016523}}
    };
#if defined(__wasm__)
    #pragma clang loop unroll(disable)
#endif
    for (int j = 0; j < w.m; ++j)
        w.g[j] = taps[w.v == 12][w.m == 8 ? 3 : w.m - 2][j];
    for (int attempt = 0;; ++attempt) {
        if (attempt) w.g[0] = w.v == 10 ? 02011 : 010173;
        int acc = w.t / 2, ord = 0, pos = 0;
        for (int i = 0; i < w.t; ++i) {
            w.base[i] = u16(pos);
            int legs = (1 << w.m) - 1;
            acc += w.m * w.t - w.period;
            while (acc >= w.t) {
                acc -= w.t;
                const bool fixed = attempt || w.m == 2;
                int h = fixed ? 31 - __builtin_clz(unsigned(legs))
                              : w.m - 1 - ord % w.m;
                if (w.m == 8) h = 2 + (ord + i) % 6;
                legs &= ~(1 << h);
                ++ord;
            }
            w.legs[i] = u8(legs);
            pos += __builtin_popcount(unsigned(legs));
        }
        w.base[w.t] = u16(pos);
        if (w.terminated || trellis_solve(w, attempt != 0)) break;
        if (attempt) __builtin_trap();
    }
    auto label = [&](int state) __attribute__((noinline)) {
        int x = 0;
#if defined(__wasm__)
        #pragma clang loop unroll(disable)
#endif
        for (int j = 0; j < w.m; ++j) x |= parity32(state & w.g[j]) << j;
        return u8(x);
    };
    for (int j = 0; j < 64; ++j) w.sym[j] = label(2*j);
    for (int j = 0; j < 32; ++j) w.hi[j] = label(128*j);
}

void trellis_encode(const TrellisPlan &w, const u8 *msg, u8 *cw, bool repeat) noexcept {
    int a = 0;
    for (int i = 0; i < w.k; ++i) a ^= (-bit_bytes(msg,i)) & w.col[i];
    auto input = [&](int i) {
        if (i < w.k) return bit_bytes(msg,i);
        return i < w.k+w.r ? (a >> (w.k+w.r-1-i)) & 1 : 0;
    };
    int x = 0;
    if (!w.terminated)
        for (int i = w.t-w.v; i < w.t; ++i) x = 2*x + input(i);
    const int size = repeat ? w.n : w.period;
    __builtin_memset(cw, 0, (size + 7) / 8);
    for (int i = 0; i < w.t; ++i) {
        x = 2*(x & w.mask) + input(i);
        int y = w.symbol(x), p = w.base[i];
        for (unsigned f = w.legs[i]; f; f &= f-1, ++p)
            if ((y >> ctz32(f)) & 1) flip_bit(cw,p);
    }
    for (int j = w.period; j < size; ++j)
        if (bit_bytes(cw,w.mother_slot(j))) flip_bit(cw,j);
}

bool trellis_inverse(const TrellisPlan &w, const u8 *hard, u8 *msg) noexcept {
    int x = 0;
    if (!w.terminated)
        for (int i = 0; i < w.period; ++i) x ^= w.seam[i] & -int(hard[i]);
    const int init = x;
    int check = 0;
    __builtin_memset(msg,0,(w.k+7)/8);
    for (int i = 0; i < w.t; ++i) {
        int p = w.base[i], legs = w.legs[i];
        x = (x & w.mask) * 2;
        int u = hard[p] ^ parity32(x & w.g[ctz32(legs)]);
        x += u;
        if (i < w.k && u) flip_bit(msg,i);
        check ^= w.col[i] & -u;
        for (int b = legs & (legs-1); b; b &= b-1)
            if (hard[++p] != parity32(x & w.g[ctz32(b)])) return false;
    }
    return !check && (x & w.mask) == init;
}

bool build_trellis_dual_h_with_buf(const TrellisPlan &w, u64 *H_col, u64 (*G)[4]) noexcept {
    const int n = w.n, k = w.k, p = n - k;
    if (!trellis_has_dual_osd(n, k, w.period)) return false;
    __builtin_memset(G, 0, size_t(k) * 4u * sizeof(u64));
    u8 msg[32]{}, cw[32]{};
    for (int i = 0; i < k; ++i) {
        __builtin_memset(msg, 0, size_t((k + 7) >> 3));
        msg[i >> 3] = u8(1u << (i & 7));
        trellis_encode(w, msg, cw, false);
        for (int b = 0; b < n; ++b) {
            if ((cw[b >> 3] >> (b & 7)) & 1u) G[i][b >> 6] |= (u64(1) << (b & 63));
        }
    }
    int piv[256]{};
    u8 is_piv[256]{};
    int r = 0;
    for (int c = 0; c < n && r < k; ++c) {
        int found = -1;
        for (int i = r; i < k; ++i) {
            if ((G[i][c >> 6] >> (c & 63)) & 1u) { found = i; break; }
        }
        if (found < 0) continue;
        if (found != r) {
            for (int w4 = 0; w4 < 4; ++w4) { u64 t = G[r][w4]; G[r][w4] = G[found][w4]; G[found][w4] = t; }
        }
        for (int i = 0; i < k; ++i) {
            if (i != r && ((G[i][c >> 6] >> (c & 63)) & 1u)) {
                for (int w4 = 0; w4 < 4; ++w4) G[i][w4] ^= G[r][w4];
            }
        }
        piv[r++] = c;
        is_piv[c] = 1;
    }
    int npiv[64]{}, np = 0;
    for (int c = 0; c < n; ++c) if (!is_piv[c]) npiv[np++] = c;
    if (r != k || np != p) return false;
    for (int c = 0; c < n; ++c) H_col[c] = 0;
    for (int j = 0; j < p; ++j) H_col[npiv[j]] = u64(1) << j;
    for (int i = 0; i < k; ++i) {
        u64 m = 0;
        for (int j = 0; j < p; ++j) {
            const int c = npiv[j];
            if ((G[i][c >> 6] >> (c & 63)) & 1u) m |= u64(1) << j;
        }
        H_col[piv[i]] = m;
    }
    return true;
}

__attribute__((noinline)) bool build_trellis_dual_h(const TrellisPlan &w, u64 *H_col) noexcept {
    u64 G[256][4];
    return build_trellis_dual_h_with_buf(w, H_col, G);
}

static void init(int n,int k,AlgPlan &w) { build_alg_plan(n,k,w); }
static void init(int n,int k,FwhtPlan &w) { build_fwht_plan(n,k,w); }
static void init(int n,int k,TrellisPlan &w) { build_trellis_plan(n,k,w); }
template<class Plan> static void build(int n, int k, Plan &w, const u8 *data) {
    if (data) __builtin_memcpy(&w,data,sizeof(w));
    else {
        __builtin_memset(&w,0,sizeof(w));
        init(n,k,w);
    }
}

size_t cache_bytes(int n, int k) noexcept {
    switch (v2::classify(n,k)) {
        case v2::Engine::Fwht: return sizeof(FwhtPlan);
        case v2::Engine::Algebraic: return sizeof(AlgPlan);
        case v2::Engine::Trellis: {
            if (n <= 256 && k > 0 && k < n && (n - k) <= 64) {
                const auto mode = v2::mode(v2::Engine::Trellis, n, k);
                const int r = int(v2::trellis_checks(n, k));
                const int t = k + r + (mode == v2::Mode::Terminated10 ? 10 : 0);
                const int m = int(v2::trellis_legs(n, t));
                const int period = n < m * t ? n : m * t;
                if (trellis_has_dual_osd(n, k, period))
                    return trellis_dual_h_offset() + size_t(n) * sizeof(u64);
            }
            return sizeof(TrellisPlan);
        }
        default: return 0;
    }
}
void encode(int n, int k, const u8 *msg, u8 *cw, const u8 *payload) noexcept {
    const auto e = v2::classify(n,k);
    if (e == v2::Engine::Trellis) {
        TrellisPlan w;
        build(n,k,w,payload);
        trellis_encode(w,msg,cw);
        return;
    }
    __builtin_memset(cw,0,(n+7)/8);
    if (e == v2::Engine::Spc) {
        int a = 0, pos = 0, step = stride_n(n);
        for (int i=0;i<k;++i) {
            int b = bit_bytes(msg,i);
            if (b) flip_bit(cw,pos);
            a ^= b;
            pos += step;
            if (pos>=n) pos -= n;
        }
        if (a) flip_bit(cw,pos);
    } else if (e == v2::Engine::Fwht) {
        FwhtPlan w;
        build(n,k,w,payload);
        u32 x = msg[0] | (k > 8 ? u32(msg[1]) << 8 : 0);
        for (int j=0;j<n;++j)
            if (parity32(x & w.col[j%w.period])) flip_bit(cw,j);
    } else {
        AlgPlan w;
        build(n,k,w,payload);
        Checks a = 0;
        for (int i=0;i<k;++i) if (bit_bytes(msg,i)) {
            flip_bit(cw,w.sys_perm[i]);
            a ^= w.column(w.sys_perm[i]);
        }
        for (int i=k;i<n;++i,a>>=1) if (a&1) flip_bit(cw,w.sys_perm[i]);
    }
}
} // namespace bobcat::fec_detail::v2short
