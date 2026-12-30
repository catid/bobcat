/*
 * Bobcat (BOBCAT_1.0) — 6-ISA Windowed Exact Half-Gap, Checkpointed & IDA* Trellis Engine
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Included strictly inside `namespace bobcat::fec_detail { namespace { ... } }` of each
 * isolated ISA TU (`SCALAR`, `SSSE3`, `AVX2`, `AVX512`, `NEON_V80`, `WASM_SIMD128`) so that
 * every helper template and kernel has internal (`static`) linkage (`0` `.text` COMDATs).
 *
 * Architecture (`100%` bit-exact across all 6 ISAs, `0` floats, `0` heap allocations):
 *   1. Sub-2.5 us zero-stack streamed Fano (1963) + Haccoun-Begin (1989) clean-frame shortcut.
 *   2. Single-build arena-overlaid (`<= 519,296 B < 512 KiB` L2) multi-slice (`<= 15` anchors)
 *      windowed exact `int8_t` half-gap + 2-level checkpointed `alpha + beta` forward-backward
 *      event collector (`Cap <= 8,703`, tie-preserving 64-bucket compaction, `folds < 64`).
 *   3. 6-ISA `32/64/128`-syndrome min-plus lower-bound Korf (1985) `IDA*` + reconvergent
 *      candidate traceback (`B <= 64`, `0` `%zmm` or ARM64 `Q` stack spills).
 *   4. Companion `<= 32 KiB` L1 (`C2L1WorkspaceT`) Griewank-checkpointed 64-lane solver.
 */

namespace fast_u8 {

constexpr int words_for_bits_u8(int bits) noexcept {
  return (bits <= 0) ? 0 : ((bits + 63) >> 6);
}

using U8  = uint8_t;
using U16 = uint16_t;
using U32 = uint32_t;
using U64 = uint64_t;
using I8  = int8_t;
using I16 = int16_t;
using I32 = int32_t;

constexpr int mn_i(int a, int b) noexcept { return (a < b) ? a : b; }
constexpr int mx_i(int a, int b) noexcept { return (a > b) ? a : b; }
constexpr int abs_i(int v) noexcept { return (v < 0) ? -v : v; }

constexpr U64 bit64(int j) noexcept { return U64{1} << static_cast<unsigned>(j & 63); }
constexpr bool test_bit(const U64 *w, int j) noexcept { return (w[j >> 6] & bit64(j)) != 0ULL; }
constexpr unsigned parity16_u8(unsigned a) noexcept {
  a ^= a >> 8u;
  a ^= a >> 4u;
  a ^= a >> 2u;
  a ^= a >> 1u;
  return a & 1u;
}

// Branchless De Bruijn CTZ (`0` BMI1 `tzcnt` leak on x86-64!)
inline constexpr U8 kDeBruijnCtz64U8[64] = {
     0u,  1u, 48u,  2u, 57u, 49u, 28u,  3u,
    61u, 58u, 50u, 42u, 38u, 29u, 17u,  4u,
    62u, 55u, 59u, 36u, 53u, 51u, 43u, 22u,
    45u, 39u, 33u, 30u, 24u, 18u, 12u,  5u,
    63u, 47u, 56u, 27u, 60u, 41u, 37u, 16u,
    54u, 35u, 52u, 21u, 44u, 32u, 23u, 11u,
    46u, 26u, 40u, 15u, 34u, 20u, 31u, 10u,
    25u, 14u, 19u,  9u, 13u,  8u,  7u,  6u
};

__attribute__((always_inline)) inline int ctz64_u8(U64 x) noexcept {
#if defined(__x86_64__) || defined(_M_X64)
  const U64 lsb = x & (U64{0} - x);
  U64 idx = (lsb * 0x03F79D71B4CB0A89ULL) >> 58u;
#if defined(__GNUC__) || defined(__clang__)
  __asm__("" : "+r"(idx));
#endif
  return static_cast<int>(kDeBruijnCtz64U8[idx]);
#else
  return __builtin_ctzll(x);
#endif
}

// Branchless floor(log2(x)) for `x in [1, 1023]` (`0` `lzcnt`/`bsr` instructions!)
constexpr int floor_log2_u10(int x) noexcept {
  int r = 0;
  if (x >= 32) { x >>= 5; r += 5; }
  if (x >= 8)  { x >>= 3; r += 3; }
  if (x >= 2)  { x >>= 1; r += 1; }
  if (x >= 2)  { r += 1; }
  return r;
}

__attribute__((always_inline)) inline void zero_bytes_u8(void *dst, size_t n) noexcept {
#if BOBCAT_FEC_TU_ISA == 0
  auto *p = static_cast<U8 *>(dst);
#if defined(__clang__)
  #pragma clang loop vectorize(disable) unroll(disable)
#endif
  for (size_t i = 0u; i < n; ++i) {
    p[i] = 0u;
#if defined(__GNUC__) || defined(__clang__)
    __asm__ volatile("" : : "r"(p) : "memory");
#endif
  }
#else
  __builtin_memset(dst, 0, n);
#endif
}

__attribute__((always_inline)) inline void fill_bytes_u8(void *dst, U8 val, size_t n) noexcept {
#if BOBCAT_FEC_TU_ISA == 0
  auto *p = static_cast<U8 *>(dst);
#if defined(__clang__)
  #pragma clang loop vectorize(disable) unroll(disable)
#endif
  for (size_t i = 0u; i < n; ++i) {
    p[i] = val;
#if defined(__GNUC__) || defined(__clang__)
    __asm__ volatile("" : : "r"(p) : "memory");
#endif
  }
#else
  __builtin_memset(dst, val, n);
#endif
}

__attribute__((always_inline)) inline void copy_bytes_u8(void *dst, const void *src, size_t n) noexcept {
#if BOBCAT_FEC_TU_ISA == 0
  auto *d       = static_cast<U8 *>(dst);
  const auto *s = static_cast<const U8 *>(src);
#if defined(__clang__)
  #pragma clang loop vectorize(disable) unroll(disable)
#endif
  for (size_t i = 0u; i < n; ++i) {
    d[i] = s[i];
#if defined(__GNUC__) || defined(__clang__)
    __asm__ volatile("" : : "r"(d), "r"(s) : "memory");
#endif
  }
#else
  __builtin_memcpy(dst, src, n);
#endif
}

// Placement activation helpers

template <class T>
__attribute__((always_inline)) inline T &activate(T &dst) noexcept {
  return use(dst);
}

template <class T>
__attribute__((always_inline)) inline T &activate_at(void *p) noexcept {
  return create<T>(p);
}


static constexpr int kMaxV    = 11;
static constexpr int kMaxS    = 1 << kMaxV;       // 2048
static constexpr int kMaxH    = kMaxS / 2;        // 1024
static constexpr int kMaxK     = 896;
static constexpr int kMaxK1024 = 1024;
static constexpr int kMaxR     = 7;
static constexpr int kMaxT     = kMaxK + kMaxV + kMaxR;     // 914
static constexpr int kMaxT1024 = kMaxK1024 + kMaxV + kMaxR; // 1042
static constexpr int kMaxRows = kMaxK + kMaxR;    // 903
static constexpr int kMaxW    = (kMaxK + 63) / 64;// 14

struct PlaceOnWire {
  U16 wire0;
  U8  omitted;
  U8  col;
};

struct StepMetric {
  U8 w[2][16];
  U8 total;
  I8 pin; // -1 = both allowed, 0 = force 0, 1 = force 1
};
static_assert(sizeof(StepMetric) == 34);

template <class FormatT>
constexpr int format_anchor_drop_u8(const FormatT &c) noexcept {
  if constexpr (requires { c.anchor_drop; }) {
    return c.anchor_drop;
  } else {
    return (c.n <= 96) ? static_cast<int>(c.v == 6 || c.v == 10) : 0;
  }
}

template <class FormatT>
struct alignas(64) TrellisMapT {
  U8          pattern[kMaxH];
  PlaceOnWire at[kMaxT];

  BOBCAT_FEC_SCALAR_FN void init_puncture_only(const FormatT &c) noexcept {
    if (!c.valid()) return;
    const int t = c.length();
    const int d = c.m * t - c.n;
    int cur_pos = 0;
    int cur_w   = 0;
    auto emit_tick = [&](int i, int first, unsigned omit) noexcept {
      while (cur_pos < first) {
        cur_w += c.stride_s;
        if (cur_w >= c.n) cur_w -= c.n;
        ++cur_pos;
      }
      at[i].wire0   = static_cast<U16>(cur_w);
      at[i].omitted = static_cast<U8>(omit);
    };
    if (d == 0) {
      int pos = 0;
      for (int i = 0; i < t; ++i) {
        emit_tick(i, pos, 0u);
        pos += c.m;
      }
      return;
    }
    if (c.m == 2) {
      const bool wide = (c.n > 96) && (5 * d >= 4 * t);
      int cap;
      if constexpr (requires { c.anchor_drop; }) {
        cap = wide ? mn_i(2 * c.v + 6, t / 5) : c.v;
      } else {
        cap = (c.n <= 96) ? mn_i(c.v, t / 4) : (wide ? mn_i(2 * c.v + 6, t / 5) : c.v);
      }
      int extra = wide ? mn_i((c.v + 1) / 2, t / 16) : 0;
      if (c.n > 96 && 10 * c.k >= 7 * c.n) {
        const int z = mn_i(t, (5 * d > 3 * t) ? (5 * d - 3 * t) : 0);
        cap   = c.v + (mn_i(2 * c.v + 6, t / 5) - c.v) * z / t;
        extra = mn_i((c.v + 1) / 2, t / 16) * z / t;
      }
      const int  right       = mn_i(d / 2, cap);
      const int  left        = right + mn_i(d - 2 * right, extra);
      const int  den         = t - left - right;
      const int  num         = d - left - right;
      const bool alternate   = (c.n > 96) && (5 * d <= t);
      const int  anchor_drop = format_anchor_drop_u8(c);
      int acc     = 0;
      int ordinal = 0;
      for (int i = 0; i < t; ++i) {
        bool drop = (i < left) || (i >= t - right);
        if (!drop && (acc += num) >= den) {
          acc -= den;
          drop = true;
        }
        const int leg = alternate ? (ordinal & 1) : anchor_drop;
        at[i].wire0   = static_cast<U16>(cur_w);
        at[i].omitted = static_cast<U8>(drop ? (1u << leg) : 0u);
        const int adv = drop ? c.stride_s : ((2 * c.stride_s >= c.n) ? (2 * c.stride_s - c.n) : (2 * c.stride_s));
        cur_w += adv;
        if (cur_w >= c.n) cur_w -= c.n;
        ordinal += static_cast<int>(drop);
      }
      return;
    }
    if constexpr (!requires { c.anchor_drop; }) {
      if (c.n <= 96) {
        const int base = d / t;
        const int rem  = d % t;
        const int edge = mn_i(rem / 2, mn_i(c.v, t / 4));
        const int den  = t - 2 * edge;
        const int num  = rem - 2 * edge;
        const int core = mn_i(c.m, 4);
        const int aux  = c.m - core;
        int acc = den / 2, ca = 0, cc = 0, pos = 0;
        for (int i = 0; i < t; ++i) {
          bool extra = (i < edge) || (i >= t - edge);
          if (!extra && (acc += num) >= den) { acc -= den; extra = true; }
          const int count = base + static_cast<int>(extra);
          const int a     = mn_i(count, aux);
          unsigned mask   = 0u;
          for (int j = 0; j < a; ++j)     mask |= 1u << (c.m - 1 - (ca++ % aux));
          for (int j = a; j < count; ++j) mask |= 1u << (core - 1 - (cc++ % core));
          emit_tick(i, pos, mask);
          pos += c.m - count;
        }
        return;
      }
    }
    // Zero-stack `m >= 3` tapered puncturing using `pattern[0..t-1]` workspace buffer (`t <= 512 <= kMaxH`!):
    U8 *q = pattern;
    zero_bytes_u8(q, static_cast<size_t>(t));
    int rem = d;
    for (int p = 1; p < c.m && rem > 0; ++p) {
      ++q[0];
      --rem;
      if (rem > 0) { ++q[t - 1]; --rem; }
    }
    for (int p = 1; p < c.m && rem > 0; ++p) {
      const int width = mn_i(t / 3, (p == 1) ? (c.v + 4) : ((c.m - p) * (c.v + 1) / (c.m - 1)));
      for (int j = 1; j < width && rem > 0; ++j) {
        ++q[j];
        --rem;
        if (rem > 0) { ++q[t - 1 - j]; --rem; }
      }
    }
    for (int level = 1; level < c.m && rem > 0; ++level) {
      int count = 0;
      BOBCAT_FEC_NOVEC_LOOP
      for (int i = 0; i < t; ++i) count += static_cast<int>(q[i] < level);
      int acc = count / 2;
      const int take = mn_i(count, rem);
      for (int i = 0; i < t && rem > 0; ++i) {
        if (q[i] < level && (acc += take) >= count) {
          acc -= count;
          ++q[i];
          --rem;
        }
      }
    }
    int pos    = 0;
    int cursor = 0;
    for (int i = 0; i < t; ++i) {
      unsigned mask = 0u;
      for (int j = 0; j < q[i]; ++j) mask |= 1u << (c.m - 1 - (cursor++ % c.m));
      emit_tick(i, pos, mask);
      pos += c.m - q[i];
    }
  }

  void init_pattern_and_cols(const FormatT &c) noexcept {
    const int h = 1 << (c.v - 1);
    pattern[0] = 0;
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
    #pragma clang loop vectorize(disable)
#endif
    for (int j = 1; j < h; j <<= 1) {
      int p = 0;
      for (int b = 0; b < c.m; ++b) {
        p |= static_cast<int>((c.g.g[b] & (2 * j)) != 0) << b;
      }
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int i = 0; i < j; ++i) {
        pattern[j + i] = static_cast<U8>(pattern[i] ^ p);
      }
    }
    unsigned rem = c.r ? 1u : 0u;
    const unsigned poly = c.polynomial();
    for (int t = c.length() - 1; t >= 0; --t) {
      if (t >= c.rows()) {
        at[t].col = 0;
        continue;
      }
      at[t].col = static_cast<U8>(rem);
      rem <<= 1u;
      if (rem >> c.r) rem ^= poly;
    }
  }
};

template <class FormatT>
__attribute__((always_inline)) static inline int forced_pin_at(
    const FormatT &c, int t, const U64 *known_mask, const U64 *known_bits) noexcept {
  const int rows = c.rows();
  return (t >= rows) ? 0
       : ((t < c.k && known_mask && test_bit(known_mask, t))
              ? static_cast<int>(test_bit(known_bits, t))
              : -1);
}

template <class FormatT>
__attribute__((always_inline)) static inline void build_step_metric_into(
    StepMetric &z, const FormatT &c, const PlaceOnWire &a, const I8 *rx,
    int eff_scale, int forced_pin, int clip_num = 124) noexcept {
  int j = static_cast<int>(a.wire0);
  if (c.m == 2) {
    const int k0 = (a.omitted & 1u) ? 0 : 1;
    const int k1 = (a.omitted & 2u) ? 0 : 1;
    const int x  = k0 ? static_cast<int>(rx[j]) : 0;
    if (k0) { j += c.stride_s; if (j >= c.n) j -= c.n; }
    const int y  = k1 ? static_cast<int>(rx[j]) : 0;
    const int u  = mn_i(60, (abs_i(x) * eff_scale + 4) >> 3);
    const int v  = mn_i(60, (abs_i(y) * eff_scale + 4) >> 3);
    const int lo = (x < 0) ? u : 0;
    const int hi = (y < 0) ? v : 0;
    const U32 p0123 = static_cast<U32>(lo + hi) |
                      (static_cast<U32>(u - lo + hi) << 8u) |
                      (static_cast<U32>(lo + v - hi) << 16u) |
                      (static_cast<U32>(u - lo + v - hi) << 24u);
    BOBCAT_FEC_NOVEC_LOOP
    for (int k = 0; k < 16; k += 4) {
      copy_bytes_u8(z.w[0] + k, &p0123, 4u);
    }
    z.total = static_cast<U8>(u + v);
    z.pin   = static_cast<I8>(forced_pin);
    return;
  }

  const int clip = clip_num / c.m;
  int total = 0;
  if (c.m <= 4) {
    int base0 = 0;
    int diff0 = 0, diff1 = 0, diff2 = 0, diff3 = 0;
    for (int b = 0; b < c.m; ++b) {
      if (a.omitted & (1u << b)) continue;
      const int ll = static_cast<int>(rx[j]);
      const int w  = mn_i(clip, (abs_i(ll) * eff_scale + 4) >> 3);
      j += c.stride_s;
      if (j >= c.n) j -= c.n;
      total += w;
      int d = w;
      if (ll < 0) { base0 += w; d = -w; }
      if (b == 0) diff0 = d;
      else if (b == 1) diff1 = d;
      else if (b == 2) diff2 = d;
      else diff3 = d;
    }
    const U8 p0 = static_cast<U8>(base0);
    const U8 p1 = static_cast<U8>(base0 + diff0);
    const U8 p2 = static_cast<U8>(p0 + diff1);
    const U8 p3 = static_cast<U8>(p1 + diff1);
    const U8 p4 = static_cast<U8>(p0 + diff2);
    const U8 p5 = static_cast<U8>(p1 + diff2);
    const U8 p6 = static_cast<U8>(p2 + diff2);
    const U8 p7 = static_cast<U8>(p3 + diff2);
    z.w[0][0] = p0; z.w[0][1] = p1; z.w[0][2] = p2; z.w[0][3] = p3;
    z.w[0][4] = p4; z.w[0][5] = p5; z.w[0][6] = p6; z.w[0][7] = p7;
    if (c.m > 3) {
      z.w[0][8]  = static_cast<U8>(p0 + diff3);
      z.w[0][9]  = static_cast<U8>(p1 + diff3);
      z.w[0][10] = static_cast<U8>(p2 + diff3);
      z.w[0][11] = static_cast<U8>(p3 + diff3);
      z.w[0][12] = static_cast<U8>(p4 + diff3);
      z.w[0][13] = static_cast<U8>(p5 + diff3);
      z.w[0][14] = static_cast<U8>(p6 + diff3);
      z.w[0][15] = static_cast<U8>(p7 + diff3);
    } else {
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int i = 8; i < 16; ++i) z.w[0][i] = z.w[0][i - 8];
    }
    z.total = static_cast<U8>(total);
    z.pin   = static_cast<I8>(forced_pin);
    return;
  }

  for (int grp = 0; grp < 2; ++grp) {
    z.w[grp][0] = 0u;
    for (int b = 0; b < 4; ++b) {
      const int leg  = 4 * grp + b;
      const int step = 1 << b;
      int d = 0;
      if (leg < c.m && !(a.omitted & (1u << leg))) {
        const int ll = static_cast<int>(rx[j]);
        const int w  = mn_i(clip, (abs_i(ll) * eff_scale + 4) >> 3);
        j += c.stride_s;
        if (j >= c.n) j -= c.n;
        total += w;
        if (ll < 0) {
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
          #pragma clang loop vectorize(disable)
#endif
          for (int i = 0; i < step; ++i) {
            z.w[grp][i] = static_cast<U8>(static_cast<int>(z.w[grp][i]) + w);
          }
          d = -w;
        } else {
          d = w;
        }
      }
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int i = 0; i < step; ++i) {
        z.w[grp][i + step] = static_cast<U8>(static_cast<int>(z.w[grp][i]) + d);
      }
    }
  }
  z.total = static_cast<U8>(total);
  z.pin   = static_cast<I8>(forced_pin);
}

// ============================================================================
// 1. Sub-2 us Zero-Stack Direct-Wire Greedy + Fano (1963) / Haccoun-Begin (1989)
//    Clean-Frame Shortcut (`0` waterfall overhead via `sum_mag` LLR pre-check!)
// ============================================================================

struct ParityLut12 {
  U8 p[4096]{};
  consteval ParityLut12() {
    for (unsigned i = 0; i < 4096u; ++i) {
      p[i] = static_cast<U8>(parity16_u8(i));
    }
  }
};
inline constexpr ParityLut12 kParity12U8{};

struct SeenCache {
  static constexpr int kArenaWords = 64 * 7; // 448 words: all 64 full bitvectors for N<=512, 32..56 for N<=1024
  U64 arena[kArenaWords];
  int count = 0;
  void reset() noexcept { count = 0; }
  bool contains(const U64 *u, int nw) const noexcept {
    for (int i = 0; i < count; ++i) {
      const U64 *row = arena + i * nw;
      if (row[0] != u[0]) continue;
      int w = 1;
      while (w < nw && row[w] == u[w]) ++w;
      if (w == nw) return true;
    }
    return false;
  }
  void insert(const U64 *u, int nw) noexcept {
    if (nw <= 0 || (count + 1) * nw > kArenaWords) return;
    U64 *row = arena + count * nw;
    BOBCAT_FEC_NOVEC_LOOP
    for (int w = 0; w < nw; ++w) row[w] = u[w];
    ++count;
  }
};

struct CompactFanoTick {
  U8 total;
  I8 pin;
  U8 kept;
  union {
    U8 m2_cost[4]; // fast branchless 2-leg cost table when `c.m == 2`!
    I8 leg_s[8];   // signed Q4-scaled weight when `c.m > 2`
  };
};
static_assert(sizeof(CompactFanoTick) == 11);

struct FanoScratch {
  U64             u_cand[16];
  CompactFanoTick fobs[kMaxT];
  I32             metric_at[kMaxT + 1];
  U16             state_at[kMaxT + 1];
  U8              crc_at[kMaxK + 1];
  U8              flags_at[kMaxT];
  I16             alt_gamma[kMaxT];
};
static_assert(sizeof(FanoScratch) <= 20480);

// 1-Pass Zero-Backtrack Direct-Wire Greedy Shortcut (~0.6-1.9 us on clean frames!):
// When `strict_zero_err == true` (`3*k > 2*n` or `guard.remaining_calls() <= 1`), accepts ONLY
// exact zero-disagreement, zero-erasure codewords (guaranteed unique global ML optimum!).
#include "fec_deconvolution.inl"

template <class FormatT, class SeenT, class GuardT>
BOBCAT_FEC_SCALAR_FN static bool try_greedy_direct_u8(
    const FormatT &c, const PlaceOnWire *at, const I8 *rx,
    const U64 *known_mask, const U64 *known_bits,
    U64 *u_cand, SeenT &seen, GuardT &guard,
    bool strict_zero_err = false) noexcept {
  if (guard.stop_stage()) return true;
  const int len         = c.length();
  const int rows        = c.rows();
  const int nw          = words_for_bits_u8(c.k);
  const unsigned s_mask = (1u << c.v) - 1u;
  const unsigned poly   = c.polynomial();
  const unsigned r_mask = (c.r > 0) ? ((1u << c.r) - 1u) : 0u;
  const bool is_m2      = (c.m == 2);
  const unsigned g0     = c.g.g[0];
  const unsigned g1     = c.g.g[1];

  if (is_m2 && !known_mask) {
    bool valid = false;
#if O14A_ZEN
    if (!strict_zero_err) {
      if (const auto *layout = half_rate_map(c)) valid = invert_bytes(c, *layout, rx, u_cand);
    }
#endif
    if (!valid) {
      valid = strict_zero_err ? invert_two<true>(c, at, rx, u_cand)
                              : invert_two<false>(c, at, rx, u_cand);
    }
    if (!valid || seen.contains(u_cand, nw)) return guard.stop_stage();
    seen.insert(u_cand, nw);
    return guard.submit_candidate(u_cand, c.k) || guard.stop_stage();
  }

  zero_bytes_u8(u_cand, static_cast<size_t>(nw) * sizeof(U64));
  unsigned st  = 0u;
  unsigned crc = 0u;

  for (int t = 0; t < len; ++t) {
    const PlaceOnWire a = at[t];
    int j = static_cast<int>(a.wire0);
    const unsigned w0 = st << 1u;
    int c0 = 0;
    int tot = 0;
    if (is_m2) {
      if (!(a.omitted & 1u)) {
        const int ll = static_cast<int>(rx[j]);
        if (strict_zero_err && ll == 0) return false;
        const int w  = abs_i(ll);
        tot += w;
        if ((ll < 0) != (kParity12U8.p[w0 & g0] != 0u)) c0 += w;
        j += c.stride_s;
        if (j >= c.n) j -= c.n;
      }
      if (!(a.omitted & 2u)) {
        const int ll = static_cast<int>(rx[j]);
        if (strict_zero_err && ll == 0) return false;
        const int w  = abs_i(ll);
        tot += w;
        if ((ll < 0) != (kParity12U8.p[w0 & g1] != 0u)) c0 += w;
      }
    } else {
      for (int b = 0; b < c.m; ++b) {
        if (a.omitted & (1u << b)) continue;
        const int ll = static_cast<int>(rx[j]);
        if (strict_zero_err && ll == 0) return false;
        const int w  = abs_i(ll);
        tot += w;
        if ((ll < 0) != (kParity12U8.p[w0 & c.g.g[b]] != 0u)) c0 += w;
        j += c.stride_s;
        if (j >= c.n) j -= c.n;
      }
    }
    const int c1 = tot - c0;
    unsigned b = static_cast<unsigned>(c1 < c0);
    if (t < c.k) {
      const bool pinned = (known_mask != nullptr) && test_bit(known_mask, t);
      if (pinned) {
        b = static_cast<unsigned>(test_bit(known_bits, t));
        if (strict_zero_err && (b ? c1 : c0) != 0) return false;
      } else if (strict_zero_err && (c0 == c1 || (b ? c1 : c0) != 0)) {
        return false;
      }
      if (b) u_cand[t >> 6] |= bit64(t);
      if (c.r > 0) {
        const unsigned top = ((crc >> (c.r - 1)) ^ b) & 1u;
        crc = ((crc << 1u) ^ (poly * top)) & r_mask;
      }
    } else {
      const unsigned forced = (t < rows) ? ((crc >> (rows - 1 - t)) & 1u) : 0u;
      if (strict_zero_err) {
        if ((forced ? c1 : c0) != 0) return false;
      } else if ((forced ? c1 : c0) > (forced ? c0 : c1)) {
        return false;
      }
      b = forced;
    }
    st = ((st << 1u) | b) & s_mask;
  }
  if (st != 0u) return false;
  if (!seen.contains(u_cand, nw)) {
    seen.insert(u_cand, nw);
    if (guard.submit_candidate(u_cand, c.k)) return true;
  }
  return guard.stop_stage();
}

template <class FormatT, class SeenT, class GuardT>
BOBCAT_FEC_SCALAR_FN static bool try_fano_1963_fast(
    const FormatT &c, const PlaceOnWire *at, const I8 *rx,
    const U64 *known_mask, const U64 *known_bits, int eff_scale,
    FanoScratch &fs, SeenT &seen, GuardT &guard, int clip_num = 124) noexcept {
  if (guard.stop_stage()) return true;

  const int len         = c.length();
  const int rows        = c.rows();
  const int s_mask      = (1 << c.v) - 1;
  const bool is_m2      = (c.m == 2);
  const unsigned g0     = c.g.g[0];
  const unsigned g1     = c.g.g[1];
  const int clip        = clip_num / c.m;
  const unsigned poly   = c.polynomial();
  const unsigned r_mask = (c.r > 0) ? ((1u << c.r) - 1u) : 0u;

  int built_hi = 0;

  auto get_fobs = [&](int t) noexcept -> const CompactFanoTick & {
    while (built_hi <= t) {
      const PlaceOnWire a = at[built_hi];
      CompactFanoTick &ft = fs.fobs[built_hi];
      ft.pin = static_cast<I8>(forced_pin_at(c, built_hi, known_mask, known_bits));
      int j = static_cast<int>(a.wire0);
      if (is_m2) {
        const int k0 = (a.omitted & 1u) ? 0 : 1;
        const int k1 = (a.omitted & 2u) ? 0 : 1;
        const int x  = k0 ? static_cast<int>(rx[j]) : 0;
        if (k0) { j += c.stride_s; if (j >= c.n) j -= c.n; }
        const int y  = k1 ? static_cast<int>(rx[j]) : 0;
        const int u  = mn_i(60, (abs_i(x) * eff_scale + 4) >> 3);
        const int v  = mn_i(60, (abs_i(y) * eff_scale + 4) >> 3);
        const int lo = (x < 0) ? u : 0;
        const int hi = (y < 0) ? v : 0;
        ft.m2_cost[0] = static_cast<U8>(lo + hi);
        ft.m2_cost[1] = static_cast<U8>(u - lo + hi);
        ft.m2_cost[2] = static_cast<U8>(lo + v - hi);
        ft.m2_cost[3] = static_cast<U8>(u - lo + v - hi);
        ft.total      = static_cast<U8>(u + v);
        ft.kept       = static_cast<U8>(k0 + k1);
      } else {
        int tot = 0;
        int kpt = 0;
        for (int b = 0; b < c.m; ++b) {
          if (a.omitted & (1u << b)) {
            ft.leg_s[b] = 0;
            continue;
          }
          ++kpt;
          const int ll = static_cast<int>(rx[j]);
          j += c.stride_s;
          if (j >= c.n) j -= c.n;
          const int w = mn_i(clip, (abs_i(ll) * eff_scale + 4) >> 3);
          tot += w;
          ft.leg_s[b] = static_cast<I8>((ll < 0) ? -w : w);
        }
        ft.total = static_cast<U8>(tot);
        ft.kept  = static_cast<U8>(kpt);
      }
      ++built_hi;
    }
    return fs.fobs[t];
  };

  auto branch_cost_b0 = [&](const CompactFanoTick &ft, int st) noexcept -> int {
    const unsigned w0 = static_cast<unsigned>(st) << 1u;
    if (is_m2) {
      const unsigned idx = static_cast<unsigned>(kParity12U8.p[w0 & g0]) |
                           (static_cast<unsigned>(kParity12U8.p[w0 & g1]) << 1u);
      return static_cast<int>(ft.m2_cost[idx]);
    }
    int c0 = 0;
    for (int b = 0; b < c.m; ++b) {
      const int sb = ft.leg_s[b];
      if (sb == 0) continue;
      const unsigned pb = kParity12U8.p[w0 & c.g.g[b]];
      if ((sb < 0) != (pb != 0u)) c0 += abs_i(sb);
    }
    return c0;
  };

  const bool high_rate  = (4 * c.k >= 3 * c.n);
  const int  delta_f    = high_rate ? 24 : 16;
  const int  max_bt     = high_rate ? 420 : 240;
  const int  min_thresh = high_rate ? -144 : -96;
  const int  max_steps  = len + (high_rate ? 960 : 640);

  int t = 0;
  int thresh = 0;
  int steps = 0;
  int backtracks = 0;
  int zero_init_hi = 0;
  fs.metric_at[0] = 0;
  fs.state_at[0]  = 0;
  fs.crc_at[0]    = 0;

  bool look_forward = true;

  while (steps < max_steps) {
    ++steps;
    if (look_forward) {
      if (t == len) {
        if (fs.state_at[len] != 0u) return false;
        const int nw = words_for_bits_u8(c.k);
        zero_bytes_u8(fs.u_cand, static_cast<size_t>(nw) * sizeof(U64));
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
        #pragma clang loop vectorize(disable)
#endif
        for (int i = 0; i < c.k; ++i) {
          if (fs.flags_at[i] & 1u) fs.u_cand[i >> 6] |= bit64(i);
        }
        if (!seen.contains(fs.u_cand, nw)) {
          seen.insert(fs.u_cand, nw);
          if (guard.submit_candidate(fs.u_cand, c.k)) return true;
        }
        return guard.stop_stage();
      }

      while (zero_init_hi <= t) fs.flags_at[zero_init_hi++] = 0u;

      const CompactFanoTick &ft = get_fobs(t);
      const int st = static_cast<int>(fs.state_at[t]);
      int pin = ft.pin;
      if (t >= c.k && t < rows && c.r > 0) {
        pin = static_cast<int>((static_cast<unsigned>(fs.crc_at[c.k]) >> (rows - 1 - t)) & 1u);
      }
      const int bias = (ft.kept <= 1u && pin < 0)
                           ? 0
                           : (high_rate ? ((static_cast<int>(ft.total) + 4) >> 3)
                                        : ((static_cast<int>(ft.total) + 2) >> 2));

      const int c0 = branch_cost_b0(ft, st);
      const int c1 = static_cast<int>(ft.total) - c0;

      int best_b = 0;
      int best_g = 0;
      int sec_g  = -32768;
      bool has_sec = false;

      if (pin == 0 || pin == 1) {
        best_b = pin;
        best_g = bias - 2 * (pin ? c1 : c0);
      } else {
        const int g0_m = bias - 2 * c0;
        const int g1_m = bias - 2 * c1;
        has_sec = true;
        if (g1_m > g0_m) {
          best_b = 1; best_g = g1_m; sec_g = g0_m;
        } else {
          best_b = 0; best_g = g0_m; sec_g = g1_m;
        }
      }

      const U8 prev_first_done = static_cast<U8>(fs.flags_at[t] & 8u);
      fs.flags_at[t]  = static_cast<U8>((best_b & 1) | (has_sec ? 2u : 0u) | prev_first_done);
      fs.alt_gamma[t] = static_cast<I16>(sec_g);

      const int m_next = fs.metric_at[t] + best_g;
      if (m_next >= thresh) {
        const int m_cur = fs.metric_at[t];
        fs.metric_at[t + 1] = m_next;
        fs.state_at[t + 1]  = static_cast<U16>(((st << 1) | best_b) & s_mask);
        if (t < c.k && c.r > 0) {
          const unsigned cur_crc = fs.crc_at[t];
          const unsigned top = ((cur_crc >> (c.r - 1)) ^ static_cast<unsigned>(best_b)) & 1u;
          fs.crc_at[t + 1] = static_cast<U8>(((cur_crc << 1u) ^ (poly * top)) & r_mask);
        }
        if (!(fs.flags_at[t] & 8u)) {
          fs.flags_at[t] |= 8u;
          if (m_cur < thresh + delta_f && m_next >= thresh + delta_f) {
            thresh = (m_next / delta_f) * delta_f;
          }
        }
        ++t;
        look_forward = true;
        continue;
      }
      look_forward = false;
    }

    for (;;) {
      if (++backtracks > max_bt) return false;
      if (t == 0) {
        thresh -= delta_f;
        if (thresh < min_thresh) return false;
        fs.flags_at[0] &= 8u;
        look_forward = true;
        break;
      }
      --t;
      const U8 fl = fs.flags_at[t];
      if ((fl & 2u) && !(fl & 4u)) {
        const int m_alt = fs.metric_at[t] + static_cast<int>(fs.alt_gamma[t]);
        if (m_alt >= thresh) {
          const int alt_b = (fl & 1u) ^ 1u;
          fs.flags_at[t] = static_cast<U8>((fl & ~1u) | static_cast<U8>(alt_b) | 4u);
          const int st = static_cast<int>(fs.state_at[t]);
          fs.metric_at[t + 1] = m_alt;
          fs.state_at[t + 1]  = static_cast<U16>(((st << 1) | alt_b) & s_mask);
          if (t < c.k && c.r > 0) {
            const unsigned cur_crc = fs.crc_at[t];
            const unsigned top = ((cur_crc >> (c.r - 1)) ^ static_cast<unsigned>(alt_b)) & 1u;
            fs.crc_at[t + 1] = static_cast<U8>(((cur_crc << 1u) ^ (poly * top)) & r_mask);
          }
          ++t;
          if (t < zero_init_hi) fs.flags_at[t] &= 8u;
          look_forward = true;
          break;
        }
      }
      if (fs.metric_at[t] < thresh) {
        thresh -= delta_f;
        if (thresh < min_thresh) return false;
        fs.flags_at[t] &= 8u;
        look_forward = true;
        break;
      }
    }
  }
  return false;
}

// ============================================================================
// 2. 6-ISA Bit-Exact SIMD Backend
//    (`Scalar == SSSE3 == AVX2 == Skylake-X/Zen5 AVX-512F+BW+VL == NEON == WASM128`)
// ============================================================================

struct ScalarOps {
  using W  = U8;
  using WS = I8;
  using W0 = U32;
  static constexpr int width = 1;

  static W  splat(int v) noexcept { return static_cast<W>(v); }
  static WS splat_s(int v) noexcept { return static_cast<WS>(v); }
  static W  load(const U8 *p) noexcept { return *p; }
  static WS load_s(const I8 *p) noexcept { return *p; }
  static void store(U8 *p, W x) noexcept { *p = x; }
  static void store_s(I8 *p, WS x) noexcept { *p = x; }

  static W least(W x, W y) noexcept { return static_cast<U8>(mn_i(x, y)); }
  static W most(W x, W y) noexcept  { return static_cast<U8>(mx_i(x, y)); }
  static W minus(W x, W y) noexcept { return static_cast<U8>(x - y); }
  static W subs_u(W x, W y) noexcept { return static_cast<U8>(mx_i(0, static_cast<int>(x) - static_cast<int>(y))); }
  static W add(W x, W y) noexcept   { return static_cast<U8>(mn_i(254, static_cast<int>(x) + static_cast<int>(y))); }
  static W arc(W x, W y) noexcept   { return (most(x, y) == 255u) ? 255u : add(x, y); }
  static W sub(W x, W y) noexcept   { return (x == 255u) ? x : minus(x, y); }
  static W bxor(W x, W y) noexcept  { return static_cast<U8>(x ^ y); }

  static WS adds_s(WS x, WS y) noexcept {
    return static_cast<I8>(mn_i(127, mx_i(-128, static_cast<int>(x) + static_cast<int>(y))));
  }
  static WS subs_s(WS x, WS y) noexcept {
    return static_cast<I8>(mn_i(127, mx_i(-128, static_cast<int>(x) - static_cast<int>(y))));
  }
  static WS as_s(W x) noexcept { return static_cast<WS>(x); }
  static W  as_u(WS x) noexcept { return static_cast<W>(x); }

  // Signed gap `sat_i8(b - a)` for unsigned `a, b in [0, 255]` (`100%` identical to `xor 0x80 + subs_s`!):
  static void store_gap(I8 *dst, W a, W b) noexcept {
    *dst = static_cast<I8>(mn_i(127, mx_i(-128, static_cast<int>(b) - static_cast<int>(a))));
  }

  static W cost(const StepMetric &m, W p) noexcept {
    return static_cast<U8>(m.w[0][p & 15u] + m.w[1][(p >> 4u) & 15u]);
  }
  static W cost4(const StepMetric &m, W p) noexcept { return m.w[0][p]; }
  static W0 splat_w0(U32 w0) noexcept { return w0; }
  static W cost_w0(W0 v_mw0, W p) noexcept { return static_cast<U8>((v_mw0 >> (8u * (p & 3u))) & 0xFFu); }
  static W even_lane(W x, W) noexcept { return x; }
  static W odd_lane(W, W y) noexcept  { return y; }
  static void deinterleave(W x, W y, W &ev, W &od) noexcept { ev = x; od = y; }
  static void interleave(U8 *p, W x, W y) noexcept { p[0] = x; p[1] = y; }
  static void interleave_regs(W x, W y, W &out0, W &out1) noexcept { out0 = x; out1 = y; }

  static void store_pred_pair(U64 *dst_words, int j, U64 b_even, U64 b_odd) noexcept {
    if ((j & 63) == 0) {
      dst_words[j >> 6] = 0ULL;
      dst_words[(kMaxH >> 6) + (j >> 6)] = 0ULL;
    }
    dst_words[j >> 6]                  |= (b_even & 1ULL) << (j & 63);
    dst_words[(kMaxH >> 6) + (j >> 6)] |= (b_odd  & 1ULL) << (j & 63);
  }
  static void store_mask(U64 *dst_words, int pos, U64 m) noexcept {
    if ((pos & 63) == 0) dst_words[pos >> 6] = 0ULL;
    dst_words[pos >> 6] |= (m & 1ULL) << static_cast<unsigned>(pos & 63);
  }

  static bool is_zero_pair(W x, W y) noexcept { return ((x | y) == 0u); }
  static U8  reduce(W x) noexcept { return x; }
  static U64 win(W x, W y) noexcept { return static_cast<U64>(x > y); }
  static U64 forks(W x, int gate) noexcept { return static_cast<U64>(x <= gate); }
  static U64 ge_mask(W x, int cut) noexcept { return static_cast<U64>(x >= cut); }
  static void link8_pair(U8 *d0, U8 *d1, const U8 *src, U64 w0, U64 w1, U8 col8) noexcept {
    const U8 es = src[0];
    const U8 os = static_cast<U8>(src[1] ^ col8);
    d0[0] = (w0 & 1ULL) ? os : es;
    d1[0] = (w1 & 1ULL) ? os : es;
  }
  static void link16(U16 *d, const U16 *src, U64 pick_one, U16 col) noexcept {
    const U64 b = pick_one & 1ULL;
    d[0] = static_cast<U16>(src[b] ^ (b ? col : U16{0}));
  }
  static void link16_pair(U16 *d0, U16 *d1, const U16 *src, U64 w0, U64 w1, U16 col) noexcept {
    link16(d0, src, w0, col);
    link16(d1, src, w1, col);
  }
  static void link32_pair(U32 *d0, U32 *d1, const U32 *src, U64 w0, U64 w1, U32 col) noexcept {
    const U32 a = src[0];
    const U32 b = src[1] ^ col;
    d0[0] = (w0 & 1ULL) ? b : a;
    d1[0] = (w1 & 1ULL) ? b : a;
  }
};

#if BOBCAT_FEC_TU_ISA == 3

// Pure Skylake-X `AVX-512F + AVX-512BW + AVX-512VL` (`0` VBMI, `0` DQ, `0` VPOPCNTDQ, `0` GFNI, `0` BMI2!)
struct alignas(64) Avx512TablesU8 {
  U64 q_ziplo[8];
  U64 q_ziphi[8];
  U64 q_deint_ev[8];
  U64 q_deint_od[8];
  U8  deint16[64];
  U16 pick_w[2][32];
  U32 pick_d[2][16];
  U32 ev_zip_lo[16];
  U32 ev_zip_hi[16];
  U32 id_inc16[16];
  U8  popcnt8[256];

  consteval Avx512TablesU8()
      : q_ziplo{0, 1, 8, 9, 2, 3, 10, 11},
        q_ziphi{4, 5, 12, 13, 6, 7, 14, 15},
        q_deint_ev{0, 2, 4, 6, 8, 10, 12, 14},
        q_deint_od{1, 3, 5, 7, 9, 11, 13, 15},
        deint16{},
        pick_w{},
        pick_d{},
        ev_zip_lo{0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23},
        ev_zip_hi{8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31},
        id_inc16{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16},
        popcnt8{} {
    for (int lane = 0; lane < 4; ++lane) {
      for (int k = 0; k < 8; ++k) {
        deint16[16 * lane + k]     = static_cast<U8>(2 * k);
        deint16[16 * lane + 8 + k] = static_cast<U8>(2 * k + 1);
      }
    }
    for (int j = 0; j < 32; ++j) {
      pick_w[0][j] = static_cast<U16>(2 * j);
      pick_w[1][j] = static_cast<U16>(2 * j + 1);
    }
    for (int j = 0; j < 16; ++j) {
      pick_d[0][j] = static_cast<U32>(2 * j);
      pick_d[1][j] = static_cast<U32>(2 * j + 1);
    }
    for (int m = 0; m < 256; ++m) {
      int c = 0;
      for (int b = 0; b < 8; ++b) c += (m >> b) & 1;
      popcnt8[m] = static_cast<U8>(c);
    }
  }
};
inline constexpr Avx512TablesU8 kAvx512TabU8{};

struct WideOps {
  using W  = __m512i;
  using WS = __m512i;
  using W0 = __m512i;
  static constexpr int width = 64;

  static W  splat(int v) noexcept { return _mm512_set1_epi8(static_cast<char>(v)); }
  static WS splat_s(int v) noexcept { return _mm512_set1_epi8(static_cast<char>(v)); }
  static W  load(const U8 *p) noexcept { return _mm512_loadu_si512(p); }
  static WS load_s(const I8 *p) noexcept { return _mm512_loadu_si512(p); }
  static void store(U8 *p, W x) noexcept { _mm512_storeu_si512(p, x); }
  static void store_s(I8 *p, WS x) noexcept { _mm512_storeu_si512(p, x); }

  static W least(W x, W y) noexcept { return _mm512_min_epu8(x, y); }
  static W most(W x, W y) noexcept  { return _mm512_max_epu8(x, y); }
  static W minus(W x, W y) noexcept { return _mm512_sub_epi8(x, y); }
  static W subs_u(W x, W y) noexcept { return _mm512_subs_epu8(x, y); }
  static W add(W x, W y) noexcept   { return least(_mm512_adds_epu8(x, y), splat(254)); }
  static W arc(W x, W y) noexcept {
    return _mm512_mask_set1_epi8(add(x, y), _mm512_cmpeq_epi8_mask(most(x, y), splat(255)), -1);
  }
  static W sub(W x, W y) noexcept {
    return _mm512_mask_sub_epi8(x, _mm512_cmpneq_epi8_mask(x, splat(255)), x, y);
  }
  static W  bxor(W x, W y) noexcept  { return _mm512_xor_si512(x, y); }
  static WS adds_s(WS x, WS y) noexcept { return _mm512_adds_epi8(x, y); }
  static WS subs_s(WS x, WS y) noexcept { return _mm512_subs_epi8(x, y); }
  static WS as_s(W x) noexcept { return x; }
  static W  as_u(WS x) noexcept { return x; }

  static void store_gap(I8 *dst, W a, W b) noexcept {
    const W bias = splat(-128);
    store_s(dst, _mm512_subs_epi8(_mm512_xor_si512(b, bias), _mm512_xor_si512(a, bias)));
  }

  static W cost(const StepMetric &m, W p) noexcept {
    const auto a = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0])));
    const auto b = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[1])));
    return _mm512_add_epi8(
        _mm512_shuffle_epi8(a, _mm512_and_si512(p, splat(15))),
        _mm512_shuffle_epi8(b, _mm512_and_si512(_mm512_srli_epi16(p, 4), splat(15))));
  }
  static W cost4(const StepMetric &m, W p) noexcept {
    const auto a = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0])));
    return _mm512_shuffle_epi8(a, p);
  }
  static W0 splat_w0(U32 w0) noexcept { return _mm512_set1_epi32(static_cast<int>(w0)); }
  static W cost_w0(W0 v_mw0, W p) noexcept { return _mm512_shuffle_epi8(v_mw0, p); }
  static void deinterleave(W x, W y, W &ev, W &od) noexcept {
    const W vd = _mm512_load_si512(kAvx512TabU8.deint16);
    const W sx = _mm512_shuffle_epi8(x, vd);
    const W sy = _mm512_shuffle_epi8(y, vd);
    ev = _mm512_permutex2var_epi64(sx, _mm512_load_si512(kAvx512TabU8.q_deint_ev), sy);
    od = _mm512_permutex2var_epi64(sx, _mm512_load_si512(kAvx512TabU8.q_deint_od), sy);
  }
  static W even_lane(W x, W y) noexcept {
    const W vd = _mm512_load_si512(kAvx512TabU8.deint16);
    return _mm512_permutex2var_epi64(_mm512_shuffle_epi8(x, vd),
                                     _mm512_load_si512(kAvx512TabU8.q_deint_ev),
                                     _mm512_shuffle_epi8(y, vd));
  }
  static W odd_lane(W x, W y) noexcept {
    const W vd = _mm512_load_si512(kAvx512TabU8.deint16);
    return _mm512_permutex2var_epi64(_mm512_shuffle_epi8(x, vd),
                                     _mm512_load_si512(kAvx512TabU8.q_deint_od),
                                     _mm512_shuffle_epi8(y, vd));
  }
  static void interleave(U8 *p, W x, W y) noexcept {
    const W lo = _mm512_unpacklo_epi8(x, y);
    const W hi = _mm512_unpackhi_epi8(x, y);
    store(p,      _mm512_permutex2var_epi64(lo, _mm512_load_si512(kAvx512TabU8.q_ziplo), hi));
    store(p + 64, _mm512_permutex2var_epi64(lo, _mm512_load_si512(kAvx512TabU8.q_ziphi), hi));
  }
  static void interleave_regs(W x, W y, W &out0, W &out1) noexcept {
    const W lo = _mm512_unpacklo_epi8(x, y);
    const W hi = _mm512_unpackhi_epi8(x, y);
    out0 = _mm512_permutex2var_epi64(lo, _mm512_load_si512(kAvx512TabU8.q_ziplo), hi);
    out1 = _mm512_permutex2var_epi64(lo, _mm512_load_si512(kAvx512TabU8.q_ziphi), hi);
  }
  static void store_pred_pair(U64 *dst_words, int j, U64 b_even, U64 b_odd) noexcept {
    dst_words[j >> 6]                  = b_even;
    dst_words[(kMaxH >> 6) + (j >> 6)] = b_odd;
  }
  static void store_mask(U64 *dst_words, int pos, U64 m) noexcept {
    dst_words[pos >> 6] = m;
  }
  static bool is_zero_pair(W x, W y) noexcept {
    U64 eq = static_cast<U64>(_mm512_cmpeq_epi8_mask(_mm512_or_si512(x, y), _mm512_setzero_si512()));
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(eq));
#endif
    return eq == ~U64{0};
  }
  static U8 reduce(W x) noexcept {
    const __m256i q = _mm256_min_epu8(_mm512_castsi512_si256(x), _mm512_extracti64x4_epi64(x, 1));
    __m128i p = _mm_min_epu8(_mm256_castsi256_si128(q), _mm256_extracti128_si256(q, 1));
    p = _mm_min_epu8(p, _mm_srli_epi16(p, 8));
    return static_cast<U8>(_mm_cvtsi128_si32(_mm_minpos_epu16(p)));
  }
  static U64 win(W x, W y) noexcept { return _mm512_cmpgt_epu8_mask(x, y); }
  static U64 forks(W x, int gate) noexcept { return _mm512_cmple_epu8_mask(x, splat(gate)); }
  static U64 ge_mask(W x, int cut) noexcept { return _mm512_cmpge_epu8_mask(x, splat(cut)); }
  static void link8_pair(U8 *dst0, U8 *dst1, const U8 *src, U64 w0, U64 w1, U8 col8) noexcept {
    W ev, od_raw;
    deinterleave(load(src), load(src + 64), ev, od_raw);
    const W od = bxor(od_raw, splat(col8));
    store(dst0, _mm512_mask_blend_epi8(w0, ev, od));
    store(dst1, _mm512_mask_blend_epi8(w1, ev, od));
  }
  static void link16(U16 *dst, const U16 *src, U64 pick_one, U16 col) noexcept {
    const auto p0 = _mm512_load_si512(kAvx512TabU8.pick_w[0]);
    const auto p1 = _mm512_load_si512(kAvx512TabU8.pick_w[1]);
    for (int i = 0; i < 64; i += 32) {
      const auto a    = _mm512_loadu_si512(src + 2 * i);
      const auto b    = _mm512_loadu_si512(src + 2 * i + 32);
      const auto mask = static_cast<__mmask32>(pick_one >> i);
      const auto sel  = _mm512_mask_blend_epi16(mask, p0, p1);
      const auto z    = _mm512_permutex2var_epi16(a, sel, b);
      _mm512_storeu_si512(dst + i, _mm512_xor_si512(z, _mm512_maskz_set1_epi16(mask, static_cast<short>(col))));
    }
  }
  static void link16_pair(U16 *dst0, U16 *dst1, const U16 *src, U64 w0, U64 w1, U16 col) noexcept {
    const auto p0   = _mm512_load_si512(kAvx512TabU8.pick_w[0]);
    const auto p1   = _mm512_load_si512(kAvx512TabU8.pick_w[1]);
    const auto vcol = _mm512_set1_epi16(static_cast<short>(col));
    for (int i = 0; i < 64; i += 32) {
      const auto a  = _mm512_loadu_si512(src + 2 * i);
      const auto b  = _mm512_loadu_si512(src + 2 * i + 32);
      const auto ev = _mm512_permutex2var_epi16(a, p0, b);
      const auto od = _mm512_xor_si512(_mm512_permutex2var_epi16(a, p1, b), vcol);
      _mm512_storeu_si512(dst0 + i, _mm512_mask_blend_epi16(static_cast<__mmask32>(w0 >> i), ev, od));
      _mm512_storeu_si512(dst1 + i, _mm512_mask_blend_epi16(static_cast<__mmask32>(w1 >> i), ev, od));
    }
  }
  static void link32_pair(U32 *dst0, U32 *dst1, const U32 *src, U64 w0, U64 w1, U32 col) noexcept {
    const auto p0   = _mm512_load_si512(kAvx512TabU8.pick_d[0]);
    const auto p1   = _mm512_load_si512(kAvx512TabU8.pick_d[1]);
    const auto vcol = _mm512_set1_epi32(static_cast<int>(col));
    for (int i = 0; i < 64; i += 16) {
      const auto a  = _mm512_loadu_si512(src + 2 * i);
      const auto b  = _mm512_loadu_si512(src + 2 * i + 16);
      const auto ev = _mm512_permutex2var_epi32(a, p0, b);
      const auto od = _mm512_xor_si512(_mm512_permutex2var_epi32(a, p1, b), vcol);
      _mm512_storeu_si512(dst0 + i, _mm512_mask_blend_epi32(static_cast<__mmask16>((w0 >> i) & 0xFFFFu), ev, od));
      _mm512_storeu_si512(dst1 + i, _mm512_mask_blend_epi32(static_cast<__mmask16>((w1 >> i) & 0xFFFFu), ev, od));
    }
  }
};

#elif BOBCAT_FEC_TU_ISA == 2

// Pure `AVX2` 256-Bit VEX (`0` FMA, `0` GFNI, `0` BMI2, `0` EVEX!)
struct WideOps {
  using W  = __m256i;
  using WS = __m256i;
  using W0 = __m256i;
  static constexpr int width = 32;

  static W  splat(int v) noexcept { return _mm256_set1_epi8(static_cast<char>(v)); }
  static WS splat_s(int v) noexcept { return _mm256_set1_epi8(static_cast<char>(v)); }
  static W  load(const U8 *p) noexcept { return _mm256_loadu_si256(reinterpret_cast<const __m256i *>(p)); }
  static WS load_s(const I8 *p) noexcept { return _mm256_loadu_si256(reinterpret_cast<const __m256i *>(p)); }
  static void store(U8 *p, W x) noexcept { _mm256_storeu_si256(reinterpret_cast<__m256i *>(p), x); }
  static void store_s(I8 *p, WS x) noexcept { _mm256_storeu_si256(reinterpret_cast<__m256i *>(p), x); }

  static W least(W x, W y) noexcept { return _mm256_min_epu8(x, y); }
  static W most(W x, W y) noexcept  { return _mm256_max_epu8(x, y); }
  static W minus(W x, W y) noexcept { return _mm256_sub_epi8(x, y); }
  static W subs_u(W x, W y) noexcept { return _mm256_subs_epu8(x, y); }
  static W add(W x, W y) noexcept   { return least(_mm256_adds_epu8(x, y), splat(254)); }
  static W arc(W x, W y) noexcept {
    return _mm256_blendv_epi8(add(x, y), splat(255), _mm256_cmpeq_epi8(most(x, y), splat(255)));
  }
  static W sub(W x, W y) noexcept {
    return _mm256_blendv_epi8(_mm256_sub_epi8(x, y), x, _mm256_cmpeq_epi8(x, splat(255)));
  }
  static W  bxor(W x, W y) noexcept  { return _mm256_xor_si256(x, y); }
  static WS adds_s(WS x, WS y) noexcept { return _mm256_adds_epi8(x, y); }
  static WS subs_s(WS x, WS y) noexcept { return _mm256_subs_epi8(x, y); }
  static WS as_s(W x) noexcept { return x; }
  static W  as_u(WS x) noexcept { return x; }

  static void store_gap(I8 *dst, W a, W b) noexcept {
    const W bias = splat(-128);
    store_s(dst, _mm256_subs_epi8(_mm256_xor_si256(b, bias), _mm256_xor_si256(a, bias)));
  }

  static W cost(const StepMetric &m, W p) noexcept {
    const auto a = _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0])));
    const auto b = _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[1])));
    return _mm256_add_epi8(
        _mm256_shuffle_epi8(a, _mm256_and_si256(p, splat(15))),
        _mm256_shuffle_epi8(b, _mm256_and_si256(_mm256_srli_epi16(p, 4), splat(15))));
  }
  static W cost4(const StepMetric &m, W p) noexcept {
    const auto a = _mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0])));
    return _mm256_shuffle_epi8(a, p);
  }
  static W0 splat_w0(U32 w0) noexcept { return _mm256_set1_epi32(static_cast<int>(w0)); }
  static W cost_w0(W0 v_mw0, W p) noexcept { return _mm256_shuffle_epi8(v_mw0, p); }
  static void deinterleave(W x, W y, W &ev, W &od) noexcept {
    const auto deint = _mm256_setr_epi8(0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15,
                                        0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15);
    const auto sx = _mm256_shuffle_epi8(x, deint);
    const auto sy = _mm256_shuffle_epi8(y, deint);
    ev = _mm256_permute4x64_epi64(_mm256_unpacklo_epi64(sx, sy), 0xD8);
    od = _mm256_permute4x64_epi64(_mm256_unpackhi_epi64(sx, sy), 0xD8);
  }
  static W even_lane(W x, W y) noexcept {
    const auto deint = _mm256_setr_epi8(0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15,
                                        0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15);
    return _mm256_permute4x64_epi64(
        _mm256_unpacklo_epi64(_mm256_shuffle_epi8(x, deint), _mm256_shuffle_epi8(y, deint)), 0xD8);
  }
  static W odd_lane(W x, W y) noexcept {
    const auto deint = _mm256_setr_epi8(0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15,
                                        0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15);
    return _mm256_permute4x64_epi64(
        _mm256_unpackhi_epi64(_mm256_shuffle_epi8(x, deint), _mm256_shuffle_epi8(y, deint)), 0xD8);
  }
  static void interleave(U8 *p, W x, W y) noexcept {
    const auto lo = _mm256_unpacklo_epi8(x, y);
    const auto hi = _mm256_unpackhi_epi8(x, y);
    store(p,      _mm256_permute2x128_si256(lo, hi, 0x20));
    store(p + 32, _mm256_permute2x128_si256(lo, hi, 0x31));
  }
  static void interleave_regs(W x, W y, W &out0, W &out1) noexcept {
    const auto lo = _mm256_unpacklo_epi8(x, y);
    const auto hi = _mm256_unpackhi_epi8(x, y);
    out0 = _mm256_permute2x128_si256(lo, hi, 0x20);
    out1 = _mm256_permute2x128_si256(lo, hi, 0x31);
  }
  static void store_pred_pair(U64 *dst_words, int j, U64 b_even, U64 b_odd) noexcept {
    if ((j & 63) == 0) {
      dst_words[j >> 6] = 0ULL;
      dst_words[(kMaxH >> 6) + (j >> 6)] = 0ULL;
    }
    const unsigned sh = static_cast<unsigned>(j & 63);
    dst_words[j >> 6]                  |= (b_even & 0xFFFFFFFFULL) << sh;
    dst_words[(kMaxH >> 6) + (j >> 6)] |= (b_odd  & 0xFFFFFFFFULL) << sh;
  }
  static void store_mask(U64 *dst_words, int pos, U64 m) noexcept {
    if ((pos & 63) == 0) dst_words[pos >> 6] = 0ULL;
    dst_words[pos >> 6] |= (m & 0xFFFFFFFFULL) << static_cast<unsigned>(pos & 63);
  }
  static bool is_zero_pair(W x, W y) noexcept {
    const W u = _mm256_or_si256(x, y);
    return _mm256_testz_si256(u, u) != 0;
  }
  static U8 reduce(W x) noexcept {
    __m128i p = _mm_min_epu8(_mm256_castsi256_si128(x), _mm256_extracti128_si256(x, 1));
    p = _mm_min_epu8(p, _mm_srli_epi16(p, 8));
    return static_cast<U8>(_mm_cvtsi128_si32(_mm_minpos_epu16(p)));
  }
  static U64 win(W x, W y) noexcept {
    return static_cast<U32>(~static_cast<U32>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_min_epu8(x, y), x))));
  }
  static U64 forks(W x, int gate) noexcept {
    return static_cast<U32>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_min_epu8(x, splat(gate)), x)));
  }
  static U64 ge_mask(W x, int cut) noexcept {
    return static_cast<U32>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_max_epu8(x, splat(cut)), x)));
  }
  static void link8_pair(U8 *dst0, U8 *dst1, const U8 *src, U64 w0, U64 w1, U8 col8) noexcept {
    W ev, od_raw;
    deinterleave(load(src), load(src + 32), ev, od_raw);
    const W od      = bxor(od_raw, splat(col8));
    const W shuf_pk = _mm256_setr_epi8(0,0,0,0,0,0,0,0, 1,1,1,1,1,1,1,1,
                                       2,2,2,2,2,2,2,2, 3,3,3,3,3,3,3,3);
    const W bit8    = _mm256_setr_epi8(1,2,4,8,16,32,64,-128, 1,2,4,8,16,32,64,-128,
                                       1,2,4,8,16,32,64,-128, 1,2,4,8,16,32,64,-128);
    const W m0 = _mm256_cmpeq_epi8(_mm256_and_si256(_mm256_shuffle_epi8(_mm256_set1_epi32(static_cast<int>(w0)), shuf_pk), bit8), bit8);
    const W m1 = _mm256_cmpeq_epi8(_mm256_and_si256(_mm256_shuffle_epi8(_mm256_set1_epi32(static_cast<int>(w1)), shuf_pk), bit8), bit8);
    store(dst0, _mm256_blendv_epi8(ev, od, m0));
    store(dst1, _mm256_blendv_epi8(ev, od, m1));
  }
  static void link16(U16 *dst, const U16 *src, U64 pick_one, U16 col) noexcept {
    const W shuf_w  = _mm256_setr_epi8(0,1, 4,5, 8,9, 12,13,  2,3, 6,7, 10,11, 14,15,
                                       0,1, 4,5, 8,9, 12,13,  2,3, 6,7, 10,11, 14,15);
    const W shuf_pk = _mm256_setr_epi8(0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
                                       1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1);
    const W bitw    = _mm256_setr_epi8(1,1, 2,2, 4,4, 8,8, 16,16, 32,32, 64,64, -128,-128,
                                       1,1, 2,2, 4,4, 8,8, 16,16, 32,32, 64,64, -128,-128);
    const W vcol    = _mm256_set1_epi16(static_cast<short>(col));
    for (int half = 0; half < 2; ++half) {
      const W r0   = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 32 * half));
      const W r1   = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 32 * half + 16));
      const W x    = _mm256_permute2x128_si256(r0, r1, 0x20);
      const W y    = _mm256_permute2x128_si256(r0, r1, 0x31);
      const W sx   = _mm256_shuffle_epi8(x, shuf_w);
      const W sy   = _mm256_shuffle_epi8(y, shuf_w);
      const W a    = _mm256_unpacklo_epi64(sx, sy);
      const W b    = _mm256_xor_si256(_mm256_unpackhi_epi64(sx, sy), vcol);
      const U16 pk = static_cast<U16>((pick_one >> (16 * half)) & 0xFFFFu);
      const W vpk  = _mm256_shuffle_epi8(_mm256_set1_epi16(static_cast<short>(pk)), shuf_pk);
      const W mask = _mm256_cmpeq_epi8(_mm256_and_si256(vpk, bitw), bitw);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + 16 * half), _mm256_blendv_epi8(a, b, mask));
    }
  }
  static void link16_pair(U16 *dst0, U16 *dst1, const U16 *src, U64 w0, U64 w1, U16 col) noexcept {
    const W shuf_w  = _mm256_setr_epi8(0,1, 4,5, 8,9, 12,13,  2,3, 6,7, 10,11, 14,15,
                                       0,1, 4,5, 8,9, 12,13,  2,3, 6,7, 10,11, 14,15);
    const W shuf_pk = _mm256_setr_epi8(0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
                                       1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1);
    const W bitw    = _mm256_setr_epi8(1,1, 2,2, 4,4, 8,8, 16,16, 32,32, 64,64, -128,-128,
                                       1,1, 2,2, 4,4, 8,8, 16,16, 32,32, 64,64, -128,-128);
    const W vcol    = _mm256_set1_epi16(static_cast<short>(col));
    for (int half = 0; half < 2; ++half) {
      const W r0  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 32 * half));
      const W r1  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 32 * half + 16));
      const W sx  = _mm256_shuffle_epi8(_mm256_permute2x128_si256(r0, r1, 0x20), shuf_w);
      const W sy  = _mm256_shuffle_epi8(_mm256_permute2x128_si256(r0, r1, 0x31), shuf_w);
      const W a   = _mm256_unpacklo_epi64(sx, sy);
      const W b   = _mm256_xor_si256(_mm256_unpackhi_epi64(sx, sy), vcol);
      const U16 pk0 = static_cast<U16>((w0 >> (16 * half)) & 0xFFFFu);
      const U16 pk1 = static_cast<U16>((w1 >> (16 * half)) & 0xFFFFu);
      const W m0 = _mm256_cmpeq_epi8(_mm256_and_si256(_mm256_shuffle_epi8(_mm256_set1_epi16(static_cast<short>(pk0)), shuf_pk), bitw), bitw);
      const W m1 = _mm256_cmpeq_epi8(_mm256_and_si256(_mm256_shuffle_epi8(_mm256_set1_epi16(static_cast<short>(pk1)), shuf_pk), bitw), bitw);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst0 + 16 * half), _mm256_blendv_epi8(a, b, m0));
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst1 + 16 * half), _mm256_blendv_epi8(a, b, m1));
    }
  }
  static void link32_pair(U32 *dst0, U32 *dst1, const U32 *src, U64 w0, U64 w1, U32 col) noexcept {
    const W perm_d = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7);
    const W bitd   = _mm256_setr_epi32(1, 2, 4, 8, 16, 32, 64, 128);
    const W vcol   = _mm256_set1_epi32(static_cast<int>(col));
    for (int c = 0; c < 4; ++c) {
      const int off = 8 * c;
      const W x  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 2 * off));
      const W y  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src + 2 * off + 8));
      const W sx = _mm256_permutevar8x32_epi32(x, perm_d);
      const W sy = _mm256_permutevar8x32_epi32(y, perm_d);
      const W ev = _mm256_permute2x128_si256(sx, sy, 0x20);
      const W od = _mm256_xor_si256(_mm256_permute2x128_si256(sx, sy, 0x31), vcol);
      const W m0 = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_set1_epi32(static_cast<int>((w0 >> off) & 0xFFu)), bitd), bitd);
      const W m1 = _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_set1_epi32(static_cast<int>((w1 >> off) & 0xFFu)), bitd), bitd);
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst0 + off), _mm256_blendv_epi8(ev, od, m0));
      _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst1 + off), _mm256_blendv_epi8(ev, od, m1));
    }
  }
};

#elif BOBCAT_FEC_TU_ISA == 1

// Pure `SSE2 + SSSE3` 128-Bit (`0` SSE4.1 / `0` VEX!)
struct WideOps {
  using W  = __m128i;
  using WS = __m128i;
  using W0 = __m128i;
  static constexpr int width = 16;

  static W  splat(int v) noexcept { return _mm_set1_epi8(static_cast<char>(v)); }
  static WS splat_s(int v) noexcept { return _mm_set1_epi8(static_cast<char>(v)); }
  static W  load(const U8 *p) noexcept { return _mm_loadu_si128(reinterpret_cast<const __m128i *>(p)); }
  static WS load_s(const I8 *p) noexcept { return _mm_loadu_si128(reinterpret_cast<const __m128i *>(p)); }
  static void store(U8 *p, W x) noexcept { _mm_storeu_si128(reinterpret_cast<__m128i *>(p), x); }
  static void store_s(I8 *p, WS x) noexcept { _mm_storeu_si128(reinterpret_cast<__m128i *>(p), x); }

  static W least(W x, W y) noexcept { return _mm_min_epu8(x, y); }
  static W most(W x, W y) noexcept  { return _mm_max_epu8(x, y); }
  static W minus(W x, W y) noexcept { return _mm_sub_epi8(x, y); }
  static W subs_u(W x, W y) noexcept { return _mm_subs_epu8(x, y); }
  static W add(W x, W y) noexcept   { return least(_mm_adds_epu8(x, y), splat(254)); }
  static W blend_mask(W f_val, W t_val, W m) noexcept {
    return _mm_or_si128(_mm_andnot_si128(m, f_val), _mm_and_si128(m, t_val));
  }
  static W arc(W x, W y) noexcept {
    return blend_mask(add(x, y), splat(255), _mm_cmpeq_epi8(most(x, y), splat(255)));
  }
  static W sub(W x, W y) noexcept {
    return blend_mask(_mm_sub_epi8(x, y), x, _mm_cmpeq_epi8(x, splat(255)));
  }
  static W  bxor(W x, W y) noexcept  { return _mm_xor_si128(x, y); }
  static WS adds_s(WS x, WS y) noexcept { return _mm_adds_epi8(x, y); }
  static WS subs_s(WS x, WS y) noexcept { return _mm_subs_epi8(x, y); }
  static WS as_s(W x) noexcept { return x; }
  static W  as_u(WS x) noexcept { return x; }

  static void store_gap(I8 *dst, W a, W b) noexcept {
    const W bias = splat(-128);
    store_s(dst, _mm_subs_epi8(_mm_xor_si128(b, bias), _mm_xor_si128(a, bias)));
  }

  static W cost(const StepMetric &m, W p) noexcept {
    const W a = _mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0]));
    const W b = _mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[1]));
    return _mm_add_epi8(
        _mm_shuffle_epi8(a, _mm_and_si128(p, splat(15))),
        _mm_shuffle_epi8(b, _mm_and_si128(_mm_srli_epi16(p, 4), splat(15))));
  }
  static W cost4(const StepMetric &m, W p) noexcept {
    return _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0])), p);
  }
  static W0 splat_w0(U32 w0) noexcept { return _mm_set1_epi32(static_cast<int>(w0)); }
  static W cost_w0(W0 v_mw0, W p) noexcept { return _mm_shuffle_epi8(v_mw0, p); }
  static void deinterleave(W x, W y, W &ev, W &od) noexcept {
    const W deint = _mm_setr_epi8(0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15);
    const W sx    = _mm_shuffle_epi8(x, deint);
    const W sy    = _mm_shuffle_epi8(y, deint);
    ev = _mm_unpacklo_epi64(sx, sy);
    od = _mm_unpackhi_epi64(sx, sy);
  }
  static W even_lane(W x, W y) noexcept {
    const W deint = _mm_setr_epi8(0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15);
    return _mm_unpacklo_epi64(_mm_shuffle_epi8(x, deint), _mm_shuffle_epi8(y, deint));
  }
  static W odd_lane(W x, W y) noexcept {
    const W deint = _mm_setr_epi8(0,2,4,6,8,10,12,14, 1,3,5,7,9,11,13,15);
    return _mm_unpackhi_epi64(_mm_shuffle_epi8(x, deint), _mm_shuffle_epi8(y, deint));
  }
  static void interleave(U8 *p, W x, W y) noexcept {
    store(p,      _mm_unpacklo_epi8(x, y));
    store(p + 16, _mm_unpackhi_epi8(x, y));
  }
  static void interleave_regs(W x, W y, W &out0, W &out1) noexcept {
    out0 = _mm_unpacklo_epi8(x, y);
    out1 = _mm_unpackhi_epi8(x, y);
  }
  static void store_pred_pair(U64 *dst_words, int j, U64 b_even, U64 b_odd) noexcept {
    if ((j & 63) == 0) {
      dst_words[j >> 6] = 0ULL;
      dst_words[(kMaxH >> 6) + (j >> 6)] = 0ULL;
    }
    const unsigned sh = static_cast<unsigned>(j & 63);
    dst_words[j >> 6]                  |= (b_even & 0xFFFFULL) << sh;
    dst_words[(kMaxH >> 6) + (j >> 6)] |= (b_odd  & 0xFFFFULL) << sh;
  }
  static void store_mask(U64 *dst_words, int pos, U64 m) noexcept {
    if ((pos & 63) == 0) dst_words[pos >> 6] = 0ULL;
    dst_words[pos >> 6] |= (m & 0xFFFFULL) << static_cast<unsigned>(pos & 63);
  }
  static bool is_zero_pair(W x, W y) noexcept {
    return _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_or_si128(x, y), _mm_setzero_si128())) == 0xFFFF;
  }
  static U8 reduce(W p) noexcept {
    p = _mm_min_epu8(p, _mm_srli_si128(p, 8));
    p = _mm_min_epu8(p, _mm_srli_si128(p, 4));
    p = _mm_min_epu8(p, _mm_srli_si128(p, 2));
    p = _mm_min_epu8(p, _mm_srli_si128(p, 1));
    return static_cast<U8>(_mm_cvtsi128_si32(p) & 0xFF);
  }
  static U64 win(W x, W y) noexcept {
    return static_cast<U16>(~static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_min_epu8(x, y), x))) & 0xFFFFu);
  }
  static U64 forks(W x, int gate) noexcept {
    return static_cast<U16>(static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_min_epu8(x, splat(gate)), x))) & 0xFFFFu);
  }
  static U64 ge_mask(W x, int cut) noexcept {
    return static_cast<U16>(static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_max_epu8(x, splat(cut)), x))) & 0xFFFFu);
  }
  static void link8_pair(U8 *dst0, U8 *dst1, const U8 *src, U64 w0, U64 w1, U8 col8) noexcept {
    W ev, od_raw;
    deinterleave(load(src), load(src + 16), ev, od_raw);
    const W od      = bxor(od_raw, splat(col8));
    const W shuf_pk = _mm_setr_epi8(0,0,0,0,0,0,0,0, 1,1,1,1,1,1,1,1);
    const W bit8    = _mm_setr_epi8(1,2,4,8,16,32,64,-128, 1,2,4,8,16,32,64,-128);
    const W m0 = _mm_cmpeq_epi8(_mm_and_si128(_mm_shuffle_epi8(_mm_cvtsi32_si128(static_cast<int>(w0 & 0xFFFFu)), shuf_pk), bit8), bit8);
    const W m1 = _mm_cmpeq_epi8(_mm_and_si128(_mm_shuffle_epi8(_mm_cvtsi32_si128(static_cast<int>(w1 & 0xFFFFu)), shuf_pk), bit8), bit8);
    store(dst0, blend_mask(ev, od, m0));
    store(dst1, blend_mask(ev, od, m1));
  }
  static void link16(U16 *dst, const U16 *src, U64 pick_one, U16 col) noexcept {
    const W shuf_w = _mm_setr_epi8(0,1, 4,5, 8,9, 12,13,  2,3, 6,7, 10,11, 14,15);
    const W bitw   = _mm_setr_epi8(1,1, 2,2, 4,4, 8,8, 16,16, 32,32, 64,64, -128,-128);
    const W vcol   = _mm_set1_epi16(static_cast<short>(col));
    for (int half = 0; half < 2; ++half) {
      const W x    = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 16 * half));
      const W y    = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 16 * half + 8));
      const W sx   = _mm_shuffle_epi8(x, shuf_w);
      const W sy   = _mm_shuffle_epi8(y, shuf_w);
      const W a    = _mm_unpacklo_epi64(sx, sy);
      const W b    = _mm_xor_si128(_mm_unpackhi_epi64(sx, sy), vcol);
      const W vpk  = _mm_set1_epi8(static_cast<char>((pick_one >> (8 * half)) & 0xFFu));
      const W mask = _mm_cmpeq_epi8(_mm_and_si128(vpk, bitw), bitw);
      _mm_storeu_si128(reinterpret_cast<__m128i *>(dst + 8 * half), blend_mask(a, b, mask));
    }
  }
  static void link16_pair(U16 *dst0, U16 *dst1, const U16 *src, U64 w0, U64 w1, U16 col) noexcept {
    const W shuf_w = _mm_setr_epi8(0,1, 4,5, 8,9, 12,13,  2,3, 6,7, 10,11, 14,15);
    const W bitw   = _mm_setr_epi8(1,1, 2,2, 4,4, 8,8, 16,16, 32,32, 64,64, -128,-128);
    const W vcol   = _mm_set1_epi16(static_cast<short>(col));
    for (int half = 0; half < 2; ++half) {
      const W sx = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 16 * half)), shuf_w);
      const W sy = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 16 * half + 8)), shuf_w);
      const W a  = _mm_unpacklo_epi64(sx, sy);
      const W b  = _mm_xor_si128(_mm_unpackhi_epi64(sx, sy), vcol);
      const W m0 = _mm_cmpeq_epi8(_mm_and_si128(_mm_set1_epi8(static_cast<char>((w0 >> (8 * half)) & 0xFFu)), bitw), bitw);
      const W m1 = _mm_cmpeq_epi8(_mm_and_si128(_mm_set1_epi8(static_cast<char>((w1 >> (8 * half)) & 0xFFu)), bitw), bitw);
      _mm_storeu_si128(reinterpret_cast<__m128i *>(dst0 + 8 * half), blend_mask(a, b, m0));
      _mm_storeu_si128(reinterpret_cast<__m128i *>(dst1 + 8 * half), blend_mask(a, b, m1));
    }
  }
  static void link32_pair(U32 *dst0, U32 *dst1, const U32 *src, U64 w0, U64 w1, U32 col) noexcept {
    const W bitd = _mm_setr_epi32(1, 2, 4, 8);
    const W vcol = _mm_set1_epi32(static_cast<int>(col));
    for (int c = 0; c < 4; ++c) {
      const int off = 4 * c;
      const W x  = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 2 * off));
      const W y  = _mm_loadu_si128(reinterpret_cast<const __m128i *>(src + 2 * off + 4));
      const W sx = _mm_shuffle_epi32(x, _MM_SHUFFLE(3, 1, 2, 0));
      const W sy = _mm_shuffle_epi32(y, _MM_SHUFFLE(3, 1, 2, 0));
      const W ev = _mm_unpacklo_epi64(sx, sy);
      const W od = _mm_xor_si128(_mm_unpackhi_epi64(sx, sy), vcol);
      const W m0 = _mm_cmpeq_epi32(_mm_and_si128(_mm_set1_epi32(static_cast<int>((w0 >> off) & 0xFu)), bitd), bitd);
      const W m1 = _mm_cmpeq_epi32(_mm_and_si128(_mm_set1_epi32(static_cast<int>((w1 >> off) & 0xFu)), bitd), bitd);
      _mm_storeu_si128(reinterpret_cast<__m128i *>(dst0 + off), blend_mask(ev, od, m0));
      _mm_storeu_si128(reinterpret_cast<__m128i *>(dst1 + off), blend_mask(ev, od, m1));
    }
  }
};

#elif (BOBCAT_FEC_TU_ISA == 4) || (BOBCAT_FEC_TU_ISA == 5)

// Pure Baseline `ARMv8.0-A NEON` (`+simd+nocrypto`) & `0`-Import `WASM32 SIMD128` (`16` lanes)
namespace v128u8 {
using B   = U8  __attribute__((vector_size(16)));
using S   = I8  __attribute__((vector_size(16)));
using W   = U16 __attribute__((vector_size(16)));
using D32 = U32 __attribute__((vector_size(16)));

template <class V = B>
__attribute__((always_inline)) inline V rd(const void *src) noexcept {
  V v;
  __builtin_memcpy(&v, src, sizeof(v));
  return v;
}
template <class V>
__attribute__((always_inline)) inline void wr(void *dst, V x) noexcept {
  __builtin_memcpy(dst, &x, sizeof(x));
}
__attribute__((always_inline)) inline B splat(U8 z) noexcept { return B{} + z; }
__attribute__((always_inline)) inline S splat_s(I8 z) noexcept { return S{} + z; }
__attribute__((always_inline)) inline B low(B x, B y) noexcept {
  return __builtin_shufflevector(x, y, 0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23);
}
__attribute__((always_inline)) inline B high(B x, B y) noexcept {
  return __builtin_shufflevector(x, y, 8,24,9,25,10,26,11,27,12,28,13,29,14,30,15,31);
}
__attribute__((always_inline)) inline B left(B x, B y) noexcept {
  return __builtin_shufflevector(x, y, 0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30);
}
__attribute__((always_inline)) inline B right(B x, B y) noexcept {
  return __builtin_shufflevector(x, y, 1,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31);
}

#if BOBCAT_FEC_TU_ISA == 5
__attribute__((always_inline)) inline B vmin(B x, B y) noexcept {
  return reinterpret_cast<B>(wasm_u8x16_min(reinterpret_cast<v128_t>(x), reinterpret_cast<v128_t>(y)));
}
__attribute__((always_inline)) inline B vmax(B x, B y) noexcept {
  return reinterpret_cast<B>(wasm_u8x16_max(reinterpret_cast<v128_t>(x), reinterpret_cast<v128_t>(y)));
}
__attribute__((always_inline)) inline B adds(B x, B y) noexcept {
  return reinterpret_cast<B>(wasm_u8x16_add_sat(reinterpret_cast<v128_t>(x), reinterpret_cast<v128_t>(y)));
}
__attribute__((always_inline)) inline B subs_u(B x, B y) noexcept {
  return reinterpret_cast<B>(wasm_u8x16_sub_sat(reinterpret_cast<v128_t>(x), reinterpret_cast<v128_t>(y)));
}
__attribute__((always_inline)) inline S adds_s(S x, S y) noexcept {
  return reinterpret_cast<S>(wasm_i8x16_add_sat(reinterpret_cast<v128_t>(x), reinterpret_cast<v128_t>(y)));
}
__attribute__((always_inline)) inline S subs_s(S x, S y) noexcept {
  return reinterpret_cast<S>(wasm_i8x16_sub_sat(reinterpret_cast<v128_t>(x), reinterpret_cast<v128_t>(y)));
}
__attribute__((always_inline)) inline B perm(B x, B j) noexcept {
  return reinterpret_cast<B>(wasm_i8x16_swizzle(reinterpret_cast<v128_t>(x), reinterpret_cast<v128_t>(j)));
}
__attribute__((always_inline)) inline U16 bits(S x) noexcept {
  return static_cast<U16>(wasm_i8x16_bitmask(reinterpret_cast<v128_t>(x)));
}
__attribute__((always_inline)) inline bool is_zero2(B x, B y) noexcept {
  return !wasm_v128_any_true(wasm_v128_or(reinterpret_cast<v128_t>(x), reinterpret_cast<v128_t>(y)));
}
__attribute__((always_inline)) inline U8 hmin(B x) noexcept {
  x = vmin(x, __builtin_shufflevector(x, x, 8,9,10,11,12,13,14,15,0,1,2,3,4,5,6,7));
  x = vmin(x, __builtin_shufflevector(x, x, 4,5,6,7,0,1,2,3,12,13,14,15,8,9,10,11));
  x = vmin(x, __builtin_shufflevector(x, x, 2,3,0,1,6,7,4,5,10,11,8,9,14,15,12,13));
  return static_cast<U8>(mn_i(x[0], x[1]));
}
#else
__attribute__((always_inline)) inline B vmin(B x, B y) noexcept {
  return reinterpret_cast<B>(vminq_u8(reinterpret_cast<uint8x16_t>(x), reinterpret_cast<uint8x16_t>(y)));
}
__attribute__((always_inline)) inline B vmax(B x, B y) noexcept {
  return reinterpret_cast<B>(vmaxq_u8(reinterpret_cast<uint8x16_t>(x), reinterpret_cast<uint8x16_t>(y)));
}
__attribute__((always_inline)) inline B adds(B x, B y) noexcept {
  return reinterpret_cast<B>(vqaddq_u8(reinterpret_cast<uint8x16_t>(x), reinterpret_cast<uint8x16_t>(y)));
}
__attribute__((always_inline)) inline B subs_u(B x, B y) noexcept {
  return reinterpret_cast<B>(vqsubq_u8(reinterpret_cast<uint8x16_t>(x), reinterpret_cast<uint8x16_t>(y)));
}
__attribute__((always_inline)) inline S adds_s(S x, S y) noexcept {
  return reinterpret_cast<S>(vqaddq_s8(reinterpret_cast<int8x16_t>(x), reinterpret_cast<int8x16_t>(y)));
}
__attribute__((always_inline)) inline S subs_s(S x, S y) noexcept {
  return reinterpret_cast<S>(vqsubq_s8(reinterpret_cast<int8x16_t>(x), reinterpret_cast<int8x16_t>(y)));
}
__attribute__((always_inline)) inline B perm(B x, B j) noexcept {
  return reinterpret_cast<B>(vqtbl1q_u8(reinterpret_cast<uint8x16_t>(x), reinterpret_cast<uint8x16_t>(j)));
}
__attribute__((always_inline)) inline U16 bits(S x) noexcept {
  const B y = reinterpret_cast<B>(x) & B{1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
  return static_cast<U16>(vaddv_u8(vget_low_u8(reinterpret_cast<uint8x16_t>(y))) +
                          (static_cast<unsigned>(vaddv_u8(vget_high_u8(reinterpret_cast<uint8x16_t>(y)))) << 8u));
}
__attribute__((always_inline)) inline bool is_zero2(B x, B y) noexcept {
  return vmaxvq_u8(vorrq_u8(reinterpret_cast<uint8x16_t>(x), reinterpret_cast<uint8x16_t>(y))) == 0u;
}
__attribute__((always_inline)) inline U8 hmin(B x) noexcept {
  return vminvq_u8(reinterpret_cast<uint8x16_t>(x));
}
#endif

inline constexpr B kIdx16   = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
inline constexpr B kBitW16Pair = {1,1, 2,2, 4,4, 8,8, 16,16, 32,32, 64,64, 128,128};
} // namespace v128u8

struct WideOps {
  using W  = v128u8::B;
  using WS = v128u8::S;
  using W0 = v128u8::B;
  static constexpr int width = 16;

  static W  splat(int v) noexcept { return v128u8::splat(static_cast<U8>(v)); }
  static WS splat_s(int v) noexcept { return v128u8::splat_s(static_cast<I8>(v)); }
  static W  load(const U8 *p) noexcept { return v128u8::rd<W>(p); }
  static WS load_s(const I8 *p) noexcept { return v128u8::rd<WS>(p); }
  static void store(U8 *p, W x) noexcept { v128u8::wr(p, x); }
  static void store_s(I8 *p, WS x) noexcept { v128u8::wr(p, x); }

  static W least(W x, W y) noexcept { return v128u8::vmin(x, y); }
  static W most(W x, W y) noexcept  { return v128u8::vmax(x, y); }
  static W minus(W x, W y) noexcept { return x - y; }
  static W subs_u(W x, W y) noexcept { return v128u8::subs_u(x, y); }
  static W add(W x, W y) noexcept   { return least(v128u8::adds(x, y), splat(254)); }
  static W arc(W x, W y) noexcept   { return (most(x, y) == splat(255)) ? splat(255) : add(x, y); }
  static W sub(W x, W y) noexcept   { return (x == splat(255)) ? x : (x - y); }
  static W  bxor(W x, W y) noexcept  { return x ^ y; }
  static WS adds_s(WS x, WS y) noexcept { return v128u8::adds_s(x, y); }
  static WS subs_s(WS x, WS y) noexcept { return v128u8::subs_s(x, y); }
  static WS as_s(W x) noexcept { return reinterpret_cast<WS>(x); }
  static W  as_u(WS x) noexcept { return reinterpret_cast<W>(x); }

  static void store_gap(I8 *dst, W a, W b) noexcept {
    const W bias = splat(0x80);
    store_s(dst, v128u8::subs_s(reinterpret_cast<WS>(b ^ bias), reinterpret_cast<WS>(a ^ bias)));
  }

  static W cost(const StepMetric &m, W p) noexcept {
    return v128u8::perm(load(m.w[0]), p & splat(15)) +
           v128u8::perm(load(m.w[1]), (p >> 4) & splat(15));
  }
  static W cost4(const StepMetric &m, W p) noexcept { return v128u8::perm(load(m.w[0]), p); }
  static W0 splat_w0(U32 w0) noexcept {
    const U8 c0 = static_cast<U8>(w0 & 0xFFu);
    const U8 c1 = static_cast<U8>((w0 >> 8u) & 0xFFu);
    const U8 c2 = static_cast<U8>((w0 >> 16u) & 0xFFu);
    const U8 c3 = static_cast<U8>((w0 >> 24u) & 0xFFu);
    return W{c0,c1,c2,c3, c0,c1,c2,c3, c0,c1,c2,c3, c0,c1,c2,c3};
  }
  static W cost_w0(W0 v_mw0, W p) noexcept { return v128u8::perm(v_mw0, p); }
  static void deinterleave(W x, W y, W &ev, W &od) noexcept {
    ev = v128u8::left(x, y);
    od = v128u8::right(x, y);
  }
  static W even_lane(W x, W y) noexcept { return v128u8::left(x, y); }
  static W odd_lane(W x, W y) noexcept  { return v128u8::right(x, y); }
  static void interleave(U8 *p, W x, W y) noexcept {
    store(p,      v128u8::low(x, y));
    store(p + 16, v128u8::high(x, y));
  }
  static void interleave_regs(W x, W y, W &out0, W &out1) noexcept {
    out0 = v128u8::low(x, y);
    out1 = v128u8::high(x, y);
  }
  static void store_pred_pair(U64 *dst_words, int j, U64 b_even, U64 b_odd) noexcept {
    if ((j & 63) == 0) {
      dst_words[j >> 6] = 0ULL;
      dst_words[(kMaxH >> 6) + (j >> 6)] = 0ULL;
    }
    const unsigned sh = static_cast<unsigned>(j & 63);
    dst_words[j >> 6]                  |= (b_even & 0xFFFFULL) << sh;
    dst_words[(kMaxH >> 6) + (j >> 6)] |= (b_odd  & 0xFFFFULL) << sh;
  }
  static void store_mask(U64 *dst_words, int pos, U64 m) noexcept {
    if ((pos & 63) == 0) dst_words[pos >> 6] = 0ULL;
    dst_words[pos >> 6] |= (m & 0xFFFFULL) << static_cast<unsigned>(pos & 63);
  }
  static bool is_zero_pair(W x, W y) noexcept { return v128u8::is_zero2(x, y); }
  static U8 reduce(W x) noexcept { return v128u8::hmin(x); }
  static U64 win(W x, W y) noexcept { return v128u8::bits(reinterpret_cast<WS>(x > y)); }
  static U64 forks(W x, int gate) noexcept { return v128u8::bits(reinterpret_cast<WS>(x <= splat(gate))); }
  static U64 ge_mask(W x, int cut) noexcept { return v128u8::bits(reinterpret_cast<WS>(x >= splat(cut))); }
  static void link8_pair(U8 *dst0, U8 *dst1, const U8 *src, U64 w0, U64 w1, U8 col8) noexcept {
    W ev, od_raw;
    deinterleave(load(src), load(src + 16), ev, od_raw);
    const W eo   = ev ^ (od_raw ^ splat(col8));
    const W bit8 = {1,2,4,8,16,32,64,128, 1,2,4,8,16,32,64,128};
    const W pk0  = __builtin_shufflevector(splat(static_cast<int>(w0 & 0xFFu)), splat(static_cast<int>((w0 >> 8) & 0xFFu)),
                                           0,1,2,3,4,5,6,7, 16,17,18,19,20,21,22,23);
    const W pk1  = __builtin_shufflevector(splat(static_cast<int>(w1 & 0xFFu)), splat(static_cast<int>((w1 >> 8) & 0xFFu)),
                                           0,1,2,3,4,5,6,7, 16,17,18,19,20,21,22,23);
    const W m0   = reinterpret_cast<W>((pk0 & bit8) == bit8);
    const W m1   = reinterpret_cast<W>((pk1 & bit8) == bit8);
    store(dst0, ev ^ (eo & m0));
    store(dst1, ev ^ (eo & m1));
  }
  static void link16(U16 *dst, const U16 *src, U64 pick_one, U16 col) noexcept {
    for (int half = 0; half < 2; ++half) {
      const auto x   = v128u8::rd<v128u8::W>(src + 16 * half);
      const auto y   = v128u8::rd<v128u8::W>(src + 16 * half + 8);
      const auto a   = __builtin_shufflevector(x, y, 0,2,4,6,8,10,12,14);
      const auto b   = __builtin_shufflevector(x, y, 1,3,5,7,9,11,13,15) ^ (v128u8::W{} + col);
      const W    vpk = splat(static_cast<int>((pick_one >> (8 * half)) & 0xFFu));
      const W    msk = reinterpret_cast<W>((vpk & v128u8::kBitW16Pair) == v128u8::kBitW16Pair);
      const auto tw  = reinterpret_cast<v128u8::W>(msk);
      v128u8::wr(dst + 8 * half, a ^ ((a ^ b) & tw));
    }
  }
  static void link16_pair(U16 *dst0, U16 *dst1, const U16 *src, U64 w0, U64 w1, U16 col) noexcept {
    for (int half = 0; half < 2; ++half) {
      const auto x   = v128u8::rd<v128u8::W>(src + 16 * half);
      const auto y   = v128u8::rd<v128u8::W>(src + 16 * half + 8);
      const auto a   = __builtin_shufflevector(x, y, 0,2,4,6,8,10,12,14);
      const auto b   = __builtin_shufflevector(x, y, 1,3,5,7,9,11,13,15) ^ (v128u8::W{} + col);
      const auto ab  = a ^ b;
      const W vpk0   = splat(static_cast<int>((w0 >> (8 * half)) & 0xFFu));
      const W vpk1   = splat(static_cast<int>((w1 >> (8 * half)) & 0xFFu));
      const auto tw0 = reinterpret_cast<v128u8::W>((vpk0 & v128u8::kBitW16Pair) == v128u8::kBitW16Pair);
      const auto tw1 = reinterpret_cast<v128u8::W>((vpk1 & v128u8::kBitW16Pair) == v128u8::kBitW16Pair);
      v128u8::wr(dst0 + 8 * half, a ^ (ab & tw0));
      v128u8::wr(dst1 + 8 * half, a ^ (ab & tw1));
    }
  }
  static void link32_pair(U32 *dst0, U32 *dst1, const U32 *src, U64 w0, U64 w1, U32 col) noexcept {
    const v128u8::D32 bitd = {1u, 2u, 4u, 8u};
    const v128u8::D32 vcol = v128u8::D32{} + col;
    for (int c = 0; c < 4; ++c) {
      const int off = 4 * c;
      const auto x  = v128u8::rd<v128u8::D32>(src + 2 * off);
      const auto y  = v128u8::rd<v128u8::D32>(src + 2 * off + 4);
      const auto ev = __builtin_shufflevector(x, y, 0, 2, 4, 6);
      const auto od = __builtin_shufflevector(x, y, 1, 3, 5, 7) ^ vcol;
      const auto eo = ev ^ od;
      const auto m0 = reinterpret_cast<v128u8::D32>(((v128u8::D32{} + static_cast<U32>((w0 >> off) & 0xFu)) & bitd) == bitd);
      const auto m1 = reinterpret_cast<v128u8::D32>(((v128u8::D32{} + static_cast<U32>((w1 >> off) & 0xFu)) & bitd) == bitd);
      v128u8::wr(dst0 + off, ev ^ (eo & m0));
      v128u8::wr(dst1 + off, ev ^ (eo & m1));
    }
  }
};

#else
using WideOps = ScalarOps;
#endif

// ============================================================================
// 3. Forward, Backward & Half-Gap ACS Kernels (`0` `%zmm` / `Q` spills!)
// ============================================================================

struct Level {
  int offset;
  U8  least;
};

static inline void init_alpha(U8 *alpha, int states) noexcept {
  fill_bytes_u8(alpha, 255u, static_cast<size_t>(states));
  alpha[0] = 0u;
}

#if BOBCAT_FEC_TU_ISA == 4
  #define BOBCAT_FAST_U8_STEP_ATTR __attribute__((noinline))
#else
  #define BOBCAT_FAST_U8_STEP_ATTR inline
#endif

template <class Ops, bool SavePred, bool UnpinnedFast, bool MLe4>
BOBCAT_FAST_U8_STEP_ATTR static Level forward_step(
    int states, const U8 *pattern, const StepMetric &m,
    const U8 *src, U8 *dst, Level prev, U64 *pred_bits = nullptr) noexcept {
  const int h      = states >> 1;
  const auto inf   = Ops::splat(255);
  const auto low   = Ops::splat(prev.least);
  const auto total = Ops::splat(m.total);
  auto best = inf;
  if constexpr (UnpinnedFast) {
#if BOBCAT_FEC_TU_ISA == 3
    if constexpr (MLe4 && Ops::width == 64) {
      const __m512i v_mw0 = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0])));
      const __m512i v_zlo = _mm512_load_si512(kAvx512TabU8.q_ziplo);
      const __m512i v_zhi = _mm512_load_si512(kAvx512TabU8.q_ziphi);
      const __m512i v_254 = _mm512_set1_epi8(static_cast<char>(254));
      for (int j = 0; j < h; j += 64) {
        const __m512i x = _mm512_sub_epi8(_mm512_loadu_si512(src + j),     low);
        const __m512i y = _mm512_sub_epi8(_mm512_loadu_si512(src + h + j), low);
        const __m512i q = _mm512_shuffle_epi8(v_mw0, _mm512_loadu_si512(pattern + j));
        const __m512i r = _mm512_sub_epi8(total, q);
        if constexpr (SavePred) {
          const __m512i c00 = _mm512_min_epu8(_mm512_adds_epu8(x, q), v_254);
          const __m512i c10 = _mm512_min_epu8(_mm512_adds_epu8(y, r), v_254);
          const __m512i c01 = _mm512_min_epu8(_mm512_adds_epu8(x, r), v_254);
          const __m512i c11 = _mm512_min_epu8(_mm512_adds_epu8(y, q), v_254);
          const __m512i z   = _mm512_min_epu8(c00, c10);
          const __m512i o   = _mm512_min_epu8(c01, c11);
          Ops::store_pred_pair(pred_bits, j, _mm512_cmpgt_epu8_mask(c00, c10), _mm512_cmpgt_epu8_mask(c01, c11));
          best = _mm512_min_epu8(best, _mm512_min_epu8(z, o));
          const __m512i ilo = _mm512_unpacklo_epi8(z, o);
          const __m512i ihi = _mm512_unpackhi_epi8(z, o);
          _mm512_storeu_si512(dst + 2 * j,      _mm512_permutex2var_epi64(ilo, v_zlo, ihi));
          _mm512_storeu_si512(dst + 2 * j + 64, _mm512_permutex2var_epi64(ilo, v_zhi, ihi));
        } else {
          const __m512i z = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(x, q), _mm512_adds_epu8(y, r)), v_254);
          const __m512i o = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(x, r), _mm512_adds_epu8(y, q)), v_254);
          best = _mm512_min_epu8(best, _mm512_min_epu8(z, o));
          const __m512i ilo = _mm512_unpacklo_epi8(z, o);
          const __m512i ihi = _mm512_unpackhi_epi8(z, o);
          _mm512_storeu_si512(dst + 2 * j,      _mm512_permutex2var_epi64(ilo, v_zlo, ihi));
          _mm512_storeu_si512(dst + 2 * j + 64, _mm512_permutex2var_epi64(ilo, v_zhi, ihi));
        }
      }
      return {prev.offset + prev.least, Ops::reduce(best)};
    }
#endif
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < h; j += Ops::width) {
      const auto x   = Ops::minus(Ops::load(src + j),     low);
      const auto y   = Ops::minus(Ops::load(src + h + j), low);
      const auto q   = MLe4 ? Ops::cost4(m, Ops::load(pattern + j))
                            : Ops::cost(m,  Ops::load(pattern + j));
      const auto r   = Ops::minus(total, q);
      const auto c00 = Ops::add(x, q);
      const auto c10 = Ops::add(y, r);
      const auto c01 = Ops::add(x, r);
      const auto c11 = Ops::add(y, q);
      const auto z   = Ops::least(c00, c10);
      const auto o   = Ops::least(c01, c11);
      if constexpr (SavePred) {
        Ops::store_pred_pair(pred_bits, j, Ops::win(c00, c10), Ops::win(c01, c11));
      }
      best = Ops::least(best, Ops::least(z, o));
      Ops::interleave(dst + 2 * j, z, o);
    }
    return {prev.offset + prev.least, Ops::reduce(best)};
  }
  BOBCAT_FEC_NOVEC_LOOP
  for (int j = 0; j < h; j += Ops::width) {
    const auto x   = Ops::sub(Ops::load(src + j),     low);
    const auto y   = Ops::sub(Ops::load(src + h + j), low);
    const auto q   = MLe4 ? Ops::cost4(m, Ops::load(pattern + j))
                          : Ops::cost(m,  Ops::load(pattern + j));
    const auto r   = Ops::minus(total, q);
    const auto c00 = Ops::arc(x, q);
    const auto c10 = Ops::arc(y, r);
    const auto c01 = Ops::arc(x, r);
    const auto c11 = Ops::arc(y, q);
    const auto z   = (m.pin == 1) ? inf : Ops::least(c00, c10);
    const auto o   = (m.pin == 0) ? inf : Ops::least(c01, c11);
    if constexpr (SavePred) {
      const U64 p0 = (m.pin == 1) ? 0ULL : Ops::win(c00, c10);
      const U64 p1 = (m.pin == 0) ? 0ULL : Ops::win(c01, c11);
      Ops::store_pred_pair(pred_bits, j, p0, p1);
    }
    best = Ops::least(best, Ops::least(z, o));
    Ops::interleave(dst + 2 * j, z, o);
  }
  return {prev.offset + prev.least, Ops::reduce(best)};
}

// 6-ISA Half-Gap Forward Step (`Start == true` for `t < v`, `Start == false` stores `gap[0..h-1]`!):
template <class Ops, bool Start, bool MLe4>
BOBCAT_FAST_U8_STEP_ATTR static Level forward_gap_step(
    int states, const U8 *pattern, const StepMetric &m,
    const U8 *src, U8 *dst, Level prev, I8 *gap_out) noexcept {
  const int h      = states >> 1;
  const auto low   = Ops::splat(prev.least);
  const auto total = Ops::splat(m.total);
  auto best        = Ops::splat(255);
#if BOBCAT_FEC_TU_ISA == 3
  if constexpr (!Start && MLe4 && Ops::width == 64) {
    const __m512i v_mw0  = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0])));
    const __m512i v_zlo  = _mm512_load_si512(kAvx512TabU8.q_ziplo);
    const __m512i v_zhi  = _mm512_load_si512(kAvx512TabU8.q_ziphi);
    const __m512i v_bias = _mm512_set1_epi8(-128);
    const __m512i v_254  = _mm512_set1_epi8(static_cast<char>(254));
    for (int j = 0; j < h; j += 64) {
      const __m512i a = _mm512_sub_epi8(_mm512_loadu_si512(src + j),     low);
      const __m512i b = _mm512_sub_epi8(_mm512_loadu_si512(src + h + j), low);
      const __m512i q = _mm512_shuffle_epi8(v_mw0, _mm512_loadu_si512(pattern + j));
      const __m512i r = _mm512_sub_epi8(total, q);
      _mm512_storeu_si512(gap_out + j, _mm512_subs_epi8(_mm512_xor_si512(b, v_bias), _mm512_xor_si512(a, v_bias)));
      const __m512i z = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(a, q), _mm512_adds_epu8(b, r)), v_254);
      const __m512i o = _mm512_min_epu8(_mm512_min_epu8(_mm512_adds_epu8(a, r), _mm512_adds_epu8(b, q)), v_254);
      best = _mm512_min_epu8(best, _mm512_min_epu8(z, o));
      const __m512i ilo = _mm512_unpacklo_epi8(z, o);
      const __m512i ihi = _mm512_unpackhi_epi8(z, o);
      _mm512_storeu_si512(dst + 2 * j,      _mm512_permutex2var_epi64(ilo, v_zlo, ihi));
      _mm512_storeu_si512(dst + 2 * j + 64, _mm512_permutex2var_epi64(ilo, v_zhi, ihi));
    }
    return {prev.offset + prev.least, Ops::reduce(best)};
  }
#endif
  BOBCAT_FEC_NOVEC_LOOP
  for (int j = 0; j < h; j += Ops::width) {
    const auto a = Start ? Ops::sub(Ops::load(src + j),     low)
                         : Ops::minus(Ops::load(src + j),   low);
    const auto b = Start ? Ops::sub(Ops::load(src + h + j), low)
                         : Ops::minus(Ops::load(src + h + j), low);
    const auto q = MLe4 ? Ops::cost4(m, Ops::load(pattern + j))
                        : Ops::cost(m,  Ops::load(pattern + j));
    const auto r = Ops::minus(total, q);
    if constexpr (!Start) {
      Ops::store_gap(gap_out + j, a, b);
    }
    const auto z = Start ? Ops::least(Ops::arc(a, q), Ops::arc(b, r))
                         : Ops::least(Ops::add(a, q), Ops::add(b, r));
    const auto o = Start ? Ops::least(Ops::arc(a, r), Ops::arc(b, q))
                         : Ops::least(Ops::add(a, r), Ops::add(b, q));
    best = Ops::least(best, Ops::least(z, o));
    Ops::interleave(dst + 2 * j, z, o);
  }
  return {prev.offset + prev.least, Ops::reduce(best)};
}

struct MarkVisitor {
  U64 *bits;
  template <class Ops, bool FastJoint = false>
  void put(int j, typename Ops::W z, typename Ops::W o) const noexcept {
    Ops::store_mask(bits, j, Ops::win(z, o));
  }
};

template <class Ops, bool MLe4>
BOBCAT_FAST_U8_STEP_ATTR static Level fused_backward_ignore(
    int states, const U8 *pattern, const StepMetric &m,
    const U8 *src, U8 *dst, Level prev) noexcept {
  const int h      = states >> 1;
  const auto inf   = Ops::splat(255);
  const auto low   = Ops::splat(prev.least);
  const auto total = Ops::splat(m.total);
  auto best = inf;
  if (m.pin < 0) {
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < h; j += Ops::width) {
      const auto a = Ops::minus(Ops::load(src + 2 * j),              low);
      const auto b = Ops::minus(Ops::load(src + 2 * j + Ops::width), low);
      typename Ops::W e0, e1;
      Ops::deinterleave(a, b, e0, e1);
      const auto q  = MLe4 ? Ops::cost4(m, Ops::load(pattern + j))
                           : Ops::cost(m,  Ops::load(pattern + j));
      const auto r  = Ops::minus(total, q);
      const auto v0 = Ops::least(Ops::add(e0, q), Ops::add(e1, r));
      const auto v1 = Ops::least(Ops::add(e0, r), Ops::add(e1, q));
      Ops::store(dst + j,     v0);
      Ops::store(dst + h + j, v1);
      best = Ops::least(best, Ops::least(v0, v1));
    }
    return {prev.offset + prev.least, Ops::reduce(best)};
  }
  BOBCAT_FEC_NOVEC_LOOP
  for (int j = 0; j < h; j += Ops::width) {
    const auto a = Ops::minus(Ops::load(src + 2 * j),              low);
    const auto b = Ops::minus(Ops::load(src + 2 * j + Ops::width), low);
    typename Ops::W e0, e1;
    Ops::deinterleave(a, b, e0, e1);
    const auto q  = MLe4 ? Ops::cost4(m, Ops::load(pattern + j))
                         : Ops::cost(m,  Ops::load(pattern + j));
    const auto r  = Ops::minus(total, q);
    const auto v0 = (m.pin == 1) ? Ops::add(e1, r) : Ops::add(e0, q);
    const auto v1 = (m.pin == 1) ? Ops::add(e1, q) : Ops::add(e0, r);
    Ops::store(dst + j,     v0);
    Ops::store(dst + h + j, v1);
    best = Ops::least(best, Ops::least(v0, v1));
  }
  return {prev.offset + prev.least, Ops::reduce(best)};
}

template <class Ops, class Visitor, bool UnpinnedFast, bool MLe4>
BOBCAT_FAST_U8_STEP_ATTR static Level backward_visit_step(
    int states, const U8 *pattern, const StepMetric &m,
    const U8 *src, U8 *dst, Level prev, Visitor &visitor) noexcept {
  const int h      = states >> 1;
  const auto inf   = Ops::splat(255);
  const auto low   = Ops::splat(prev.least);
  const auto total = Ops::splat(m.total);
  auto best = inf;
  if constexpr (UnpinnedFast) {
    for (int half = 0; half < 2; ++half) {
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < h; j += Ops::width) {
        const auto a = Ops::minus(Ops::load(src + 2 * j),              low);
        const auto b = Ops::minus(Ops::load(src + 2 * j + Ops::width), low);
        typename Ops::W e0, e1;
        Ops::deinterleave(a, b, e0, e1);
        auto q = MLe4 ? Ops::cost4(m, Ops::load(pattern + j))
                      : Ops::cost(m,  Ops::load(pattern + j));
        if (half) q = Ops::minus(total, q);
        const auto z = Ops::add(e0, q);
        const auto o = Ops::add(e1, Ops::minus(total, q));
        const auto v = Ops::least(z, o);
        best = Ops::least(best, v);
        Ops::store(dst + j + half * h, v);
        visitor.template put<Ops, true>(j + half * h, z, o);
      }
    }
    return {prev.offset + prev.least, Ops::reduce(best)};
  }
  for (int half = 0; half < 2; ++half) {
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < h; j += Ops::width) {
      const auto a = Ops::minus(Ops::load(src + 2 * j),              low);
      const auto b = Ops::minus(Ops::load(src + 2 * j + Ops::width), low);
      typename Ops::W e0, e1;
      Ops::deinterleave(a, b, e0, e1);
      auto q = MLe4 ? Ops::cost4(m, Ops::load(pattern + j))
                    : Ops::cost(m,  Ops::load(pattern + j));
      if (half) q = Ops::minus(total, q);
      const auto z = (m.pin == 1) ? inf : Ops::add(e0, q);
      const auto o = (m.pin == 0) ? inf : Ops::add(e1, Ops::minus(total, q));
      const auto v = Ops::least(z, o);
      best = Ops::least(best, v);
      Ops::store(dst + j + half * h, v);
      visitor.template put<Ops, false>(j + half * h, z, o);
    }
  }
  return {prev.offset + prev.least, Ops::reduce(best)};
}

// ============================================================================
// 4. Event Graph (`Event64` 8 B with 64-Bucket Score for L2; `Event48` 6 B for L1)
//    & 6-ISA `16/32`-Syndrome Min-Plus `IDA*` (`0` `%zmm` Stack Spills!)
// ============================================================================

// Aligned 8-byte event node (`Cap <= 1023`, 6-bit 64-bucket `score()` of width 2 -> zero fold collapse,
// direct aligned loads in `GraphSearch` -> zero bitfield unpacking overhead!):
struct Event64 {
  U16 win, lose, when;
  U8  delta, diff;

  static constexpr Event64 make(U16 w, U16 l, int tick, int sc6, int del, int dif) noexcept {
    return Event64{
        w, l,
        static_cast<U16>((mn_i(1023, tick) & 1023) | ((sc6 & 63) << 10)),
        static_cast<U8>(del),
        static_cast<U8>(dif)
    };
  }
  U16 win_id()    const noexcept { return win; }
  U16 lose_id()   const noexcept { return lose; }
  int tick()      const noexcept { return when & 1023u; }
  int score()     const noexcept { return (when >> 10u) & 63u; }
  U8  delta_val() const noexcept { return delta; }
  U8  diff_val()  const noexcept { return diff; }
  void retarget(U16 nw, U16 nl) noexcept { win = nw; lose = nl; }
};
static_assert(sizeof(Event64) == 8);

// Compact 6-byte event node strictly for <= 32 KiB L1 (`C2L1Workspace`):
struct Event48 {
  U16 w0, w1, w2;

  static constexpr Event48 make(U16 win, U16 lose, int tick, int sc4, int del7, int dif7) noexcept {
    return Event48{
        static_cast<U16>((win & 1023u) | ((sc4 & 15) << 10) | ((dif7 & 3) << 14)),
        static_cast<U16>((lose & 1023u) | (((dif7 >> 2) & 31) << 10) | (((del7 >> 6) & 1) << 15)),
        static_cast<U16>((mn_i(1023, tick) & 1023) | ((del7 & 63) << 10))
    };
  }
  U16 win_id()    const noexcept { return static_cast<U16>(w0 & 1023u); }
  U16 lose_id()   const noexcept { return static_cast<U16>(w1 & 1023u); }
  int score()     const noexcept { return (w0 >> 10u) & 15u; }
  int tick()      const noexcept { return w2 & 1023u; }
  U8  diff_val()  const noexcept { return static_cast<U8>(((w0 >> 14u) & 3u) | (((w1 >> 10u) & 31u) << 2u)); }
  U8  delta_val() const noexcept { return static_cast<U8>(((w2 >> 10u) & 63u) | (((w1 >> 15u) & 1u) << 6u)); }
  void retarget(U16 nw, U16 nl) noexcept {
    w0 = static_cast<U16>((w0 & ~1023u) | (nw & 1023u));
    w1 = static_cast<U16>((w1 & ~1023u) | (nl & 1023u));
  }
};
static_assert(sizeof(Event48) == 6);

static inline U32 compact_even_bits_u64(U64 x) noexcept {
  x &= 0x5555555555555555ULL;
  x = (x | (x >> 1u))  & 0x3333333333333333ULL;
  x = (x | (x >> 2u))  & 0x0F0F0F0F0F0F0F0FULL;
  x = (x | (x >> 4u))  & 0x00FF00FF00FF00FFULL;
  x = (x | (x >> 8u))  & 0x0000FFFF0000FFFFULL;
  x = (x | (x >> 16u)) & 0x00000000FFFFFFFFULL;
  return static_cast<U32>(x);
}

template <int Cap, class EventT = Event48>
struct EventGraphT {
  EventT e[Cap + 1];
  int    n;
  int    root;
  int    syndrome;
};

template <int Cap>
using EventGraph48 = EventGraphT<Cap, Event48>;

struct VisitFrame {
  U16 id;
  U8  syndrome;
  U8  left;
};

template <int Cap, int SynDim, int MaxStack = 256, class EventT = Event48>
struct alignas(64) GraphSearchT {
  static_assert(SynDim == 16 || SynDim == 32 || SynDim == 64 || SynDim == 128);
  static constexpr int kSynMask = SynDim - 1;
  static constexpr int kChunks  = SynDim / 16;

  alignas(64) U8 lower[Cap + 1][SynDim];
  U16            skip[Cap + 1];
  VisitFrame     stack[MaxStack];
  U16            path[MaxStack];

  template <int GCap>
  __attribute__((noinline)) void prepare(const EventGraphT<GCap, EventT> &g) noexcept {
    const int prep_n = mn_i(g.n, g.root);
    static_assert(Cap <= GCap);
    fill_bytes_u8(lower[0], 255u, SynDim);
    skip[0] = 0;
    if (prep_n <= 0 || g.root <= 0 || g.root > g.n) return;
    if constexpr (SynDim >= 64) {
      zero_bytes_u8(skip, static_cast<size_t>(prep_n + 1) * sizeof(U16));
      skip[g.root] = 1u;
      for (int i = prep_n; i >= 1; --i) {
        if (skip[i]) {
          const EventT ev = g.e[i];
          skip[ev.win_id()]  = 1u;
          skip[ev.lose_id()] = 1u;
        }
      }
      skip[0] = 0u;
    }
#if BOBCAT_FEC_TU_ISA == 3
    if constexpr (SynDim >= 64) {
      const __m128i b16     = _mm_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
      const __m512i b16_512 = _mm512_broadcast_i32x4(b16);
      const __m512i base_q  = _mm512_setr_epi64(0, 1, 2, 3, 4, 5, 6, 7);
      __m512i prev_v0       = _mm512_set1_epi8(-1);
      __m512i prev_v1       = _mm512_set1_epi8(-1);
      int prev_i            = -1;
      for (int i = 1; i <= prep_n; ++i) {
        if (!skip[i]) continue;
        const EventT a = g.e[i];
        const U16 aw   = a.win_id();
        const U16 al   = a.lose_id();
        const U8  adel = a.delta_val();
        const int x    = a.diff_val() & kSynMask;
        const U8 *l    = lower[aw];
        const U8 *r    = lower[al];
        U8 *v          = lower[i];
        const __m512i ix512  = _mm512_xor_si512(b16_512, _mm512_set1_epi8(static_cast<char>(x & 15)));
        const __m512i dv512  = _mm512_set1_epi8(static_cast<char>(adel));
        const __m512i perm_q = _mm512_xor_si512(base_q,
                                                _mm512_set1_epi64(static_cast<long long>((x >> 3) & 6)));
        const int     x_b64  = x >> 6;
        const __mmask64 xm   = 1ULL << (x & 63);
        if constexpr (SynDim == 64) {
          const __m512i r_raw = (static_cast<int>(al) == prev_i) ? prev_v0 : _mm512_load_si512(r);
          const __m512i lc    = (static_cast<int>(aw) == prev_i) ? prev_v0 : _mm512_load_si512(l);
          const __m512i rc    = _mm512_permutexvar_epi64(perm_q, r_raw);
          __m512i out = _mm512_min_epu8(lc, _mm512_adds_epu8(_mm512_shuffle_epi8(rc, ix512), dv512));
          out = _mm512_mask_min_epu8(out, xm, out, dv512);
          prev_v0 = out;
          prev_i  = i;
          _mm512_store_si512(v, out);
        } else {
          const __m512i r0_raw = (static_cast<int>(al) == prev_i) ? (x_b64 ? prev_v1 : prev_v0) : _mm512_load_si512(r + 64 * x_b64);
          const __m512i r1_raw = (static_cast<int>(al) == prev_i) ? (x_b64 ? prev_v0 : prev_v1) : _mm512_load_si512(r + 64 * (1 ^ x_b64));
          const __m512i lc0    = (static_cast<int>(aw) == prev_i) ? prev_v0 : _mm512_load_si512(l);
          const __m512i lc1    = (static_cast<int>(aw) == prev_i) ? prev_v1 : _mm512_load_si512(l + 64);
          __m512i out0 = _mm512_min_epu8(lc0, _mm512_adds_epu8(_mm512_shuffle_epi8(_mm512_permutexvar_epi64(perm_q, r0_raw), ix512), dv512));
          __m512i out1 = _mm512_min_epu8(lc1, _mm512_adds_epu8(_mm512_shuffle_epi8(_mm512_permutexvar_epi64(perm_q, r1_raw), ix512), dv512));
          if (x_b64 == 0) out0 = _mm512_mask_min_epu8(out0, xm, out0, dv512);
          else            out1 = _mm512_mask_min_epu8(out1, xm, out1, dv512);
          prev_v0 = out0;
          prev_v1 = out1;
          prev_i  = i;
          _mm512_store_si512(v,      out0);
          _mm512_store_si512(v + 64, out1);
        }
        U16 z = aw;
        while (z != 0u && g.e[z].delta_val() >= adel) z = skip[z];
        skip[i] = z;
      }
    } else if constexpr (SynDim == 32) {
      const __m128i b16      = _mm_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
      const __m256i b16_256  = _mm256_broadcastsi128_si256(b16);
      const __m256i base_q32 = _mm256_setr_epi64x(0, 1, 2, 3);
      __m256i prev_v         = _mm256_set1_epi8(-1);
      for (int i = 1; i <= prep_n; ++i) {
        const EventT a = g.e[i];
        const U16 aw   = a.win_id();
        const U16 al   = a.lose_id();
        const U8  adel = a.delta_val();
        const int x    = a.diff_val() & kSynMask;
        const U8 *l    = lower[aw];
        const U8 *r    = lower[al];
        U8 *v          = lower[i];
        const __m256i ix256  = _mm256_xor_si256(b16_256, _mm256_set1_epi8(static_cast<char>(x & 15)));
        const __m256i dv256  = _mm256_set1_epi8(static_cast<char>(adel));
        const __m256i perm_q = _mm256_xor_si256(base_q32, _mm256_set1_epi64x((x >> 3) & 2));
        const __m256i r_raw  = (al == i - 1) ? prev_v : _mm256_load_si256(reinterpret_cast<const __m256i *>(r));
        const __m256i lc     = (aw == i - 1) ? prev_v : _mm256_load_si256(reinterpret_cast<const __m256i *>(l));
        const __m256i rc     = _mm256_permutexvar_epi64(perm_q, r_raw);
        __m256i out = _mm256_min_epu8(lc, _mm256_adds_epu8(_mm256_shuffle_epi8(rc, ix256), dv256));
        out = _mm256_mask_min_epu8(out, static_cast<__mmask32>(1u << x), out, dv256);
        prev_v = out;
        _mm256_store_si256(reinterpret_cast<__m256i *>(v), out);
        U16 z = aw;
        while (z != 0u && g.e[z].delta_val() >= adel) z = skip[z];
        skip[i] = z;
      }
    } else {
      const __m128i base_ix = _mm_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
      __m128i prev_v        = _mm_set1_epi8(-1);
      for (int i = 1; i <= prep_n; ++i) {
        const EventT a = g.e[i];
        const U16 aw   = a.win_id();
        const U16 al   = a.lose_id();
        const U8  adel = a.delta_val();
        const int x    = a.diff_val() & kSynMask;
        const U8 *l    = lower[aw];
        const U8 *r    = lower[al];
        U8 *v          = lower[i];
        const __m128i ix  = _mm_xor_si128(base_ix, _mm_set1_epi8(static_cast<char>(x & 15)));
        const __m128i dv  = _mm_set1_epi8(static_cast<char>(adel));
        const __m128i rc  = (al == i - 1) ? prev_v : _mm_load_si128(reinterpret_cast<const __m128i *>(r));
        const __m128i lc  = (aw == i - 1) ? prev_v : _mm_load_si128(reinterpret_cast<const __m128i *>(l));
        __m128i out = _mm_min_epu8(lc, _mm_adds_epu8(_mm_shuffle_epi8(rc, ix), dv));
        out = _mm_mask_min_epu8(out, static_cast<__mmask16>(1u << x), out, dv);
        prev_v = out;
        _mm_store_si128(reinterpret_cast<__m128i *>(v), out);
        U16 z = aw;
        while (z != 0u && g.e[z].delta_val() >= adel) z = skip[z];
        skip[i] = z;
      }
    }
#elif BOBCAT_FEC_TU_ISA == 2
    if constexpr (SynDim >= 32) {
      const __m128i b16      = _mm_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
      const __m256i b16_256  = _mm256_broadcastsi128_si256(b16);
      const __m256i base_d32 = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
      const __m256i idx32    = _mm256_setr_epi8(
          0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31);
      __m256i prev_v         = _mm256_set1_epi8(-1);
      for (int i = 1; i <= prep_n; ++i) {
        if constexpr (SynDim >= 64) { if (!skip[i]) continue; }
        const EventT a = g.e[i];
        const U16 aw   = a.win_id();
        const U16 al   = a.lose_id();
        const U8  adel = a.delta_val();
        const int x    = a.diff_val() & kSynMask;
        const U8 *l    = lower[aw];
        const U8 *r    = lower[al];
        U8 *v          = lower[i];
        const __m256i ix256  = _mm256_xor_si256(b16_256, _mm256_set1_epi8(static_cast<char>(x & 15)));
        const __m256i dv256  = _mm256_set1_epi8(static_cast<char>(adel));
        const __m256i perm_d = _mm256_xor_si256(base_d32, _mm256_set1_epi32((x >> 2) & 4));
        const __m256i eq_x   = _mm256_cmpeq_epi8(idx32, _mm256_set1_epi8(static_cast<char>(x & 31)));
        const int     x_b32  = x >> 5;
        if constexpr (SynDim == 32) {
          const __m256i r_raw = (al == i - 1) ? prev_v : _mm256_load_si256(reinterpret_cast<const __m256i *>(r));
          const __m256i lc    = (aw == i - 1) ? prev_v : _mm256_load_si256(reinterpret_cast<const __m256i *>(l));
          const __m256i rc    = _mm256_permutevar8x32_epi32(r_raw, perm_d);
          __m256i out = _mm256_min_epu8(lc, _mm256_adds_epu8(_mm256_shuffle_epi8(rc, ix256), dv256));
          out = _mm256_blendv_epi8(out, _mm256_min_epu8(out, dv256), eq_x);
          prev_v = out;
          _mm256_store_si256(reinterpret_cast<__m256i *>(v), out);
        } else {
          for (int b = 0; b < SynDim / 32; ++b) {
            const __m256i r_raw = _mm256_load_si256(reinterpret_cast<const __m256i *>(r + 32 * (b ^ x_b32)));
            const __m256i rc    = _mm256_permutevar8x32_epi32(r_raw, perm_d);
            const __m256i lc    = _mm256_load_si256(reinterpret_cast<const __m256i *>(l + 32 * b));
            __m256i out = _mm256_min_epu8(lc, _mm256_adds_epu8(_mm256_shuffle_epi8(rc, ix256), dv256));
            if (b == x_b32) out = _mm256_blendv_epi8(out, _mm256_min_epu8(out, dv256), eq_x);
            _mm256_store_si256(reinterpret_cast<__m256i *>(v + 32 * b), out);
          }
        }
        U16 z = aw;
        while (z != 0u && g.e[z].delta_val() >= adel) z = skip[z];
        skip[i] = z;
      }
    } else {
      const __m128i base_ix = _mm_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
      __m128i prev_v        = _mm_set1_epi8(-1);
      for (int i = 1; i <= prep_n; ++i) {
        const EventT a = g.e[i];
        const U16 aw   = a.win_id();
        const U16 al   = a.lose_id();
        const U8  adel = a.delta_val();
        const int x    = a.diff_val() & kSynMask;
        const U8 *l    = lower[aw];
        const U8 *r    = lower[al];
        U8 *v          = lower[i];
        const __m128i ix   = _mm_xor_si128(base_ix, _mm_set1_epi8(static_cast<char>(x & 15)));
        const __m128i dv   = _mm_set1_epi8(static_cast<char>(adel));
        const __m128i eq_x = _mm_cmpeq_epi8(base_ix, _mm_set1_epi8(static_cast<char>(x & 15)));
        const __m128i rc   = (al == i - 1) ? prev_v : _mm_load_si128(reinterpret_cast<const __m128i *>(r));
        const __m128i lc   = (aw == i - 1) ? prev_v : _mm_load_si128(reinterpret_cast<const __m128i *>(l));
        __m128i out = _mm_min_epu8(lc, _mm_adds_epu8(_mm_shuffle_epi8(rc, ix), dv));
        out = _mm_blendv_epi8(out, _mm_min_epu8(out, dv), eq_x);
        prev_v = out;
        _mm_store_si128(reinterpret_cast<__m128i *>(v), out);
        U16 z = aw;
        while (z != 0u && g.e[z].delta_val() >= adel) z = skip[z];
        skip[i] = z;
      }
    }
#else
    for (int i = 1; i <= prep_n; ++i) {
      if constexpr (SynDim >= 64) { if (!skip[i]) continue; }
      const EventT a = g.e[i];
      const U16 aw   = a.win_id();
      const U16 al   = a.lose_id();
      const U8  adel = a.delta_val();
      const int x    = a.diff_val() & kSynMask;
      const U8 *l    = lower[aw];
      const U8 *r    = lower[al];
      U8 *v          = lower[i];
#if BOBCAT_FEC_TU_ISA == 1
      const __m128i base_ix = _mm_setr_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
      const __m128i ix      = _mm_xor_si128(base_ix, _mm_set1_epi8(static_cast<char>(x & 15)));
      const __m128i dv      = _mm_set1_epi8(static_cast<char>(adel));
      const __m128i eq_x    = _mm_cmpeq_epi8(base_ix, _mm_set1_epi8(static_cast<char>(x & 15)));
      const int     x_hi    = x >> 4;
      for (int c = 0; c < kChunks; ++c) {
        const __m128i rc = _mm_load_si128(reinterpret_cast<const __m128i *>(r + 16 * (c ^ x_hi)));
        const __m128i lc = _mm_load_si128(reinterpret_cast<const __m128i *>(l + 16 * c));
        __m128i out = _mm_min_epu8(lc, _mm_adds_epu8(_mm_shuffle_epi8(rc, ix), dv));
        if (c == x_hi) out = _mm_min_epu8(out, _mm_or_si128(dv, _mm_andnot_si128(eq_x, _mm_set1_epi8(-1))));
        _mm_store_si128(reinterpret_cast<__m128i *>(v + 16 * c), out);
      }
#elif (BOBCAT_FEC_TU_ISA == 4) || (BOBCAT_FEC_TU_ISA == 5)
      const v128u8::B ix = v128u8::kIdx16 ^ v128u8::splat(static_cast<U8>(x & 15));
      const v128u8::B dv = v128u8::splat(adel);
      const int     x_hi = x >> 4;
      for (int c = 0; c < kChunks; ++c) {
        const v128u8::B rc = v128u8::rd(r + 16 * (c ^ x_hi));
        const v128u8::B lc = v128u8::rd(l + 16 * c);
        v128u8::wr(v + 16 * c, v128u8::vmin(lc, v128u8::adds(v128u8::perm(rc, ix), dv)));
      }
      v[x] = static_cast<U8>(mn_i(v[x], adel));
#else
      #if defined(__clang__)
      #pragma clang loop vectorize(disable)
      #endif
      for (int j = 0; j < SynDim; ++j) {
        v[j] = static_cast<U8>(mn_i(l[j], static_cast<int>(r[j ^ x]) + static_cast<int>(adel)));
      }
      v[x] = static_cast<U8>(mn_i(v[x], adel));
#endif
      U16 z = aw;
      while (z != 0u && g.e[z].delta_val() >= adel) z = skip[z];
      skip[i] = z;
    }
#endif
  }

  template <int GCap, class Emit>
  bool walk(const EventGraphT<GCap, EventT> &g, int radius, int band, int max_steps, Emit emit) noexcept {
    if (g.syndrome == 0 && emit(path, 0)) return true;
    if (!g.root) return false;
    int visits = 0;
    for (int lo = 0; lo <= radius; lo += band) {
      const int hi = mn_i(radius, lo + band - 1);
      if (lower[g.root][g.syndrome & kSynMask] > hi) continue;
      int top = 0;
      unsigned cur_id  = static_cast<unsigned>(g.root);
      unsigned cur_syn = static_cast<unsigned>(g.syndrome);
      int cur_left     = hi;
      for (;;) {
        while (cur_id && lower[cur_id][cur_syn & kSynMask] <= cur_left) {
          ++visits;
          if (visits > max_steps) return false;
          const EventT a = g.e[cur_id];
          const int rem  = cur_left - static_cast<int>(a.delta_val());
          if (rem < 0) {
            cur_id = skip[cur_id];
            continue;
          }
          cur_id    = a.win_id();
          path[top] = static_cast<U16>(a.tick());
          const unsigned nxt_syn = cur_syn ^ static_cast<unsigned>(a.diff_val());
          if (nxt_syn == 0u && (hi - rem) >= lo && emit(path, top + 1)) return true;
          const unsigned al = a.lose_id();
          if (al && (top + 1 < MaxStack) && lower[al][nxt_syn & kSynMask] <= rem) {
            stack[top++] = {static_cast<U16>(cur_id), static_cast<U8>(cur_syn), static_cast<U8>(cur_left)};
            cur_id   = al;
            cur_syn  = nxt_syn;
            cur_left = rem;
          }
        }
        if (top == 0) break;
        const VisitFrame pf = stack[--top];
        cur_id   = pf.id;
        cur_syn  = pf.syndrome;
        cur_left = pf.left;
      }
    }
    return false;
  }
};

template <int Cap, int SynDim, int MaxStack = 256>
using GraphSearch48 = GraphSearchT<Cap, SynDim, MaxStack, Event48>;

// ============================================================================
// 5. Single-Build Arena-Overlaid Policies & `<= 512 KiB` Workspace (`Cap = 8,703`)
// ============================================================================

struct U8HalfGapPolicy {
  int16_t radius;
  int16_t max_nodes;    // up to 8703
  int16_t max_steps;    // IDA* visit cap
  int16_t band;         // banded IDA* width (8)
  int16_t scale;        // Q4 metric scale: (|x| * scale + 4) >> 3
  int16_t adaptive_cut; // < 0 => initial cut = -adaptive_cut; 0 => exact 64-bucket fold; > 0 => log cut
  int16_t max_cands = 64;
  int16_t keep16    = 9; // fold retention numerator / 16 (7 = 43.75%, 8 = 50%, 9 = 56.25%)
};
using C1Policy = U8HalfGapPolicy;

// 1. `BOBCAT_EFFORT_ULTRA_FAST`: L1D-resident `U16` (`9b ID + 7b syn`, `Cap <= 511`) fast path!
static inline constexpr U8HalfGapPolicy policy_ultra_fast_nk(int n, int k) noexcept {
  if (n <= 128) {
    return (2 * k <= n) ? U8HalfGapPolicy{ 90, 1472, 520, 8, 8,   0, 56, 9}
                        : U8HalfGapPolicy{ 90, 1279, 480, 8, 6,   0, 52, 8};
  }
  if (n <= 256) {
    return (2 * k <= n) ? U8HalfGapPolicy{ 96, 496, 392, 8, 8,   0, 64, 9}
                        : U8HalfGapPolicy{ 82, 432, 370, 8, 8,   0, 64, 9};
  }
  if (n <= 512) {
    if (3 * k <= n) return { 96, 511, 212, 8, 8,   0, 24, 8};
    if (2 * k <= n) return { 86, 288, 288, 8, 8,  10, 64, 9};
    if (k <= 320)   return { 74, 256, 256, 8, 8,  12, 64, 9};
    return {74, 176, static_cast<int16_t>((168 * 320) / k), 8, 8, 12, 64, 8};
  }
  if (k <= 360)   return {114, 511, 520, 6, 7, -10, 32, 7};
  if (2 * k <= n) return { 92, 464, 450, 6, 6,  10, 26, 4};
  return {88, 320, static_cast<int16_t>((260 * 512) / k), 7, 6, -16, 32, 7};
}

// 2. `BOBCAT_EFFORT_FAST`: Single-Build `Cap = 511..2,047` + Exact `32/64/128`-Syndrome DP!
static inline constexpr U8HalfGapPolicy policy_fast_nk(int n, int k) noexcept {
  if (n <= 128) {
    return (2 * k <= n) ? U8HalfGapPolicy{ 98, 2047, 1020, 8, 8,  0, 64, 9}
                        : U8HalfGapPolicy{ 94, 1664,  920, 8, 6,  0, 56, 9};
  }
  if (n <= 256) {
    return (2 * k <= n) ? U8HalfGapPolicy{112, 1535, 1550, 5, 8,  0, 64, 9}
                        : U8HalfGapPolicy{100, 1279, static_cast<int16_t>((1350 * 160) / k), 5, 6,  0, 56, 9};
  }
  if (n <= 512) {
    if (3 * k <= n) return {118, 1535, 1500, 6, 8,   0, 64, 9};
    if (2 * k <= n) return {100, 1535, 1450, 6, 8,   0, 64, 8};
    return {94, 1023, static_cast<int16_t>((760 * 344) / k), 8, 6, -10, 44, 8};
  }
  if (k <= 360)   return {120, 1535, 1650, 6, 7,  -6, 64, 8};
  if (2 * k <= n) return {106, 1279,  710, 9, 6,  10, 42, 4};
  if (k <= 800)   return { 98, 1023,  360, 8, 6, -16, 32, 8};
  if (k <= 896)   return { 98,  511,  350, 8, 6, -16, 38, 8};
  return {96, 1279, 700, 5, 5, -14, 40, 7};
}

// 3. `BOBCAT_EFFORT_BALANCED`: Single-Build `Cap = 1,855..8,703` + Tight-Band `32/64`-Syndrome DP!
static inline constexpr U8HalfGapPolicy policy_balanced_nk(int n, int k) noexcept {
  if (n <= 128) {
    return (2 * k <= n) ? U8HalfGapPolicy{118, 3400, 4200, 5, 8, 0, 64, 9}
                        : U8HalfGapPolicy{112, 3135, 3600, 5, 7, 0, 64, 9};
  }
  if (n <= 256) {
    return (2 * k <= n) ? U8HalfGapPolicy{118, 3400, 4200, 5, 8, 0, 64, 9}
                        : U8HalfGapPolicy{112, 3135, 3800, 5, 7, 0, 64, 9};
  }
  if (n <= 512) {
    if (2 * k <= n) return {120, 3400, 4400, 5, 8,  0, 64, 8};
    return {110, 1792, 2550, 5, 6, -6, 64, 8};
  }
  if (k <= 550) {
    return {125, 8703, 8500, 5, 8, 7, 64, 5};
  }
  if (k <= 800) {
    return {116, 3135, 4400, 5, 7, -6, 64, 8};
  }
  return {110, 2175, 2600, 5, 6, -8, 64, 8};
}

// 4. `BOBCAT_EFFORT_DEEP`: Single-Build `Cap = 8,703` (`K <= 550`) / `6,079` (`K <= 896`) / `4,607` (`K > 896`)!
static inline constexpr U8HalfGapPolicy policy_deep_nk(int n, int k) noexcept {
  if (n <= 128) {
    return {125, 8703, 18000, 4, 8, 0, 64, 9};
  }
  if (n <= 256) {
    return (2 * k <= n) ? U8HalfGapPolicy{125, 8703, 16000, 4, 8, 0, 64, 9}
                        : U8HalfGapPolicy{120, 8703, 16000, 4, 7, 0, 64, 9};
  }
  if (n <= 512) {
    if (2 * k <= n) return {125, 8703, 16000, 5, 8,  0, 64, 9};
    return {120, 8703, 14000, 5, 7, -2, 64, 8};
  }
  if (k <= 360) {
    return {125, 8703, 18000, 5, 8, -1, 64, 8};
  }
  if (k <= 550) {
    return {125, 8703, 13000, 5, 8, -1, 64, 6};
  }
  if (k <= 800) {
    return {124, 6079, 12000, 5, 7, -2, 64, 8};
  }
  if (k <= 896) {
    return {118, 6079, 9500, 5, 6, -3, 64, 8};
  }
  return {110, 4607, 6000, 5, 5, -4, 64, 8};
}

static inline constexpr U8HalfGapPolicy policy_for_c1_nk(int n, int k) noexcept {
  return policy_fast_nk(n, k);
}

static inline constexpr int floor_log2_u14(int x) noexcept {
  int r = 0;
  if (x >= 128) { x >>= 7; r += 7; }
  if (x >= 16)  { x >>= 4; r += 4; }
  if (x >= 4)   { x >>= 2; r += 2; }
  if (x >= 2)   { r += 1; }
  return r;
}

#if !defined(BOBCAT_SLIM_ZT)
template <class FormatT>
struct alignas(64) C1WorkspaceT {
  static constexpr int Cap          = 8703;       // 14-bit event IDs in U32 links (`0` syn6!)
  static constexpr int ArenaBytes   = 428 * 1024; // 438,272 B overlaid BuildScratch / SearchArena + decision_row!
  static constexpr int MaxObsT      = kMaxT1024 + 2;  // 1044 (`obs_lo` covers ALL 2 <= K < N <= 1024 directly!)
  static constexpr int MaxAnchors   = 15;         // Zero decision_row overlap across ALL 467,792+ shapes up to K = 1023!
  static constexpr int TailPredRows = kMaxT1024 - kMaxK1024 + 2; // 20

  struct alignas(64) BuildScratch {
    StepMetric      obs_lo[MaxObsT];
    alignas(64) U8  ping[2][kMaxS];
    U8              skew1_[192];
    alignas(64) U8  room[kMaxS];
    U8              skew2_[192];
    alignas(64) U32 paths32[2][kMaxS];
    U8              skew3_[192];
    alignas(64) U8  win_anchor[MaxAnchors][kMaxS];
    Level           win_level[MaxAnchors];
    int             sl_lo[MaxAnchors];
    int             sl_hi[MaxAnchors];
    alignas(64) U64 fork_mask[kMaxS / 64];
    alignas(64) U64 dec_tmp[kMaxS / 64];
    Level           stripe_cost[20];
    int             fold_hist[64];
    alignas(64) U16 fold_hist4[4][64];
    U16             remap_buf[Cap + 1];
  };

  static constexpr int BuildBytes   = static_cast<int>((sizeof(BuildScratch) + 63u) & ~size_t{63u});
  static constexpr int GapBankBytes = ArenaBytes - BuildBytes;

  using SearchSmall32  = GraphSearchT< 511,  32, 256, Event64>;
  using SearchSmall64  = GraphSearchT< 511,  64, 256, Event64>;
  using SearchSmall128 = GraphSearchT< 511, 128, 256, Event64>;
  using SearchUltra128 = GraphSearchT<1279, 128, 256, Event64>;
  using SearchFast128  = GraphSearchT<1535, 128, 256, Event64>;
  using SearchMid128   = GraphSearchT<2335, 128, 256, Event64>;
  using SearchUltra64  = GraphSearchT<2303,  64, 256, Event64>;
  using SearchHigh64   = GraphSearchT<3135,  64, 256, Event64>;
  using SearchBal64    = GraphSearchT<4607,  64, 256, Event64>;
  using SearchUltra32  = GraphSearchT<4607,  32, 256, Event64>;
  using SearchHigh32   = GraphSearchT<6079,  32, 256, Event64>;
  using SearchDeep32   = GraphSearchT<Cap,   32, 256, Event64>;
  using SearchFast32   = GraphSearchT<1472,  32, 256, Event64>;
  using SearchMid32    = GraphSearchT<2047,  32, 256, Event64>;

  static constexpr int kMaxSearchFast128K = (ArenaBytes - static_cast<int>(sizeof(SearchFast128))) / 256;
  static constexpr int kMaxSearchMid128K  = (ArenaBytes - static_cast<int>(sizeof(SearchMid128)))  / 256;
  static constexpr int kMaxSearchHigh64K  = (ArenaBytes - static_cast<int>(sizeof(SearchHigh64)))  / 256;
  static constexpr int kMaxSearchBal64K   = (ArenaBytes - static_cast<int>(sizeof(SearchBal64)))   / 256;
  static constexpr int kMaxSearchHigh32K  = (ArenaBytes - static_cast<int>(sizeof(SearchHigh32)))  / 256;
  static constexpr int kMaxSearchDeep32K  = (ArenaBytes - static_cast<int>(sizeof(SearchDeep32)))  / 256;

  static_assert(sizeof(SearchUltra128) <= ArenaBytes - kMaxK1024 * 256,
                "SearchUltra128 (Cap=1279 exact 7-bit CRC DP) must fit below decision_row for ALL K <= 1024!");
  static_assert(sizeof(SearchUltra64) <= ArenaBytes - kMaxK1024 * 256,
                "SearchUltra64 (Cap=2303 exact 6-bit CRC DP) must fit below decision_row for ALL K <= 1024!");
  static_assert(sizeof(SearchUltra32) <= ArenaBytes - kMaxK1024 * 256,
                "SearchUltra32 (Cap=4607 32-syn DP) must fit below decision_row for ALL K <= 1024!");
  static_assert(kMaxSearchFast128K >= 896 && kMaxSearchHigh64K >= 896 && kMaxSearchHigh32K >= 896,
                "SearchFast128 / SearchHigh64 / SearchHigh32 must fit below decision_row for ALL K <= 896!");
  static_assert(kMaxSearchMid128K >= 518 && kMaxSearchBal64K >= 518 && kMaxSearchDeep32K >= 550,
                "SearchMid128 / SearchBal64 / SearchDeep32 must fit below decision_row for 1024/512!");
  static_assert(GapBankBytes - kMaxK1024 * 256 >= 66 * kMaxH,
                "Windowed Half-Gap slice replay must fit strictly below decision_row[0..1023]!");
  static_assert(19 * kMaxS + 10 * kMaxS + TailPredRows * 256 + 68 * static_cast<int>(sizeof(Level))
                <= GapBankBytes - kMaxK1024 * 256,
                "Multi-substripe checkpointed pinned layout (N=1024,K=1023) must not overlap decision_row!");

  alignas(64) U8            arena[ArenaBytes];
  TrellisMapT<FormatT>      map;
  EventGraphT<Cap, Event64> graph;
  SeenCache                 seen;
  U16                       st_base[MaxObsT];
  U64                       u_ml[16];
  U64                       u_base[16];
  U64                       u_cand[16];
  bool                      base_ready = false;

  C1WorkspaceT() noexcept {}

  __attribute__((always_inline)) BuildScratch &bs() noexcept {
    return *reinterpret_cast<BuildScratch *>(arena);
  }
  __attribute__((always_inline)) U8 *gap_bank_base() noexcept {
    return arena + BuildBytes;
  }
  __attribute__((always_inline)) U8  *ping_buf(BuildScratch &b, int par) noexcept    { return b.ping[par & 1]; }
  __attribute__((always_inline)) U32 *paths32_buf(BuildScratch &b, int par) noexcept { return b.paths32[par & 1]; }
  __attribute__((always_inline)) U16 *paths16_buf(BuildScratch &b, int par) noexcept { return reinterpret_cast<U16 *>(b.paths32[par & 1]); }

  __attribute__((always_inline)) I8 *gap_row(int idx) noexcept {
    return reinterpret_cast<I8 *>(gap_bank_base() + static_cast<size_t>(idx) * kMaxH);
  }
  __attribute__((always_inline)) U64 *decision_row(int k_total, int t) noexcept {
    return reinterpret_cast<U64 *>(
        arena + ArenaBytes - static_cast<size_t>(k_total) * 256u + static_cast<size_t>(t) * 256u);
  }

  template <bool UseLink16 = false>
  __attribute__((noinline)) void fold_halfgap_events(
      BuildScratch &b, int t, int s, int cap, int radius, int keep16, int &base_cut) noexcept {
    const int n_ev = graph.n;
    zero_bytes_u8(b.fold_hist4, sizeof(b.fold_hist4));
    U16 *h0 = b.fold_hist4[0];
    U16 *h1 = b.fold_hist4[1];
    U16 *h2 = b.fold_hist4[2];
    U16 *h3 = b.fold_hist4[3];
    int idx = 1;
    for (; idx + 3 <= n_ev; idx += 4) {
      ++h0[graph.e[idx    ].score()];
      ++h1[graph.e[idx + 1].score()];
      ++h2[graph.e[idx + 2].score()];
      ++h3[graph.e[idx + 3].score()];
    }
    for (; idx <= n_ev; ++idx) {
      ++h0[graph.e[idx].score()];
    }
    for (int k = 0; k < 64; ++k) {
      b.fold_hist[k] = static_cast<int>(h0[k]) + static_cast<int>(h1[k]) +
                       static_cast<int>(h2[k]) + static_cast<int>(h3[k]);
    }
    int left = (cap * keep16) >> 4;
    int threshold = 0;
    while (threshold < 64 && b.fold_hist[threshold] <= left) left -= b.fold_hist[threshold++];
    int tie_keep = (threshold < 64) ? left : 0;
    U16 *remap = b.remap_buf;
    int write = 0;
    remap[0] = 0;
    for (int i = 1; i <= n_ev; ++i) {
      Event64 ev = graph.e[i];
      const U16 nw_id = remap[ev.win_id()];
      const U16 nl_id = remap[ev.lose_id()];
      ev.retarget(nw_id, nl_id);
      const int sc    = ev.score();
      const int is_lt = static_cast<int>(sc < threshold);
      const int is_eq = static_cast<int>((sc == threshold) & (tie_keep > 0));
      tie_keep -= is_eq;
      const int keep  = is_lt | is_eq;
      graph.e[write + 1] = ev;
      write += keep;
      remap[i] = keep ? static_cast<U16>(write) : nw_id;
    }
    if constexpr (UseLink16) {
      static constexpr U16 kIdMask16 = 0x01FFu;
      U16 *p_cur = paths16_buf(b, t);
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int j = 0; j < s; ++j) {
        const U16 p = p_cur[j];
        p_cur[j] = static_cast<U16>((p & ~kIdMask16) | remap[p & kIdMask16]);
      }
    } else {
      static constexpr U32 kIdMask32 = 0xFFFFu;
      U32 *p_cur = paths32_buf(b, t);
#if BOBCAT_FEC_TU_ISA == 3
      const __m512i v_idmsk = _mm512_set1_epi32(0x0000FFFF);
      const __m512i v_himsk = _mm512_set1_epi32(static_cast<int>(0xFFFF0000u));
      const int *remap_i32  = reinterpret_cast<const int *>(remap);
      int j = 0;
      for (; j + 16 <= s; j += 16) {
        const __m512i vp   = _mm512_loadu_si512(p_cur + j);
        const __m512i vids = _mm512_and_si512(vp, v_idmsk);
        const __m512i vg   = _mm512_and_si512(_mm512_i32gather_epi32(vids, remap_i32, 2), v_idmsk);
        _mm512_storeu_si512(p_cur + j, _mm512_or_si512(_mm512_and_si512(vp, v_himsk), vg));
      }
      for (; j < s; ++j) {
        const U32 p = p_cur[j];
        p_cur[j] = (p & ~kIdMask32) | static_cast<U32>(remap[p & kIdMask32]);
      }
#else
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int j = 0; j < s; ++j) {
        const U32 p = p_cur[j];
        p_cur[j] = (p & ~kIdMask32) | static_cast<U32>(remap[p & kIdMask32]);
      }
#endif
    }
    graph.n = write;
    if (threshold < 64) {
      const int ncut = (tie_keep == 0 && threshold > 0) ? (radius + 2 - 2 * threshold)
                                                        : (radius - 2 * threshold);
      if (ncut > base_cut) base_cut = ncut;
    }
  }

  template <class Ops, bool MLe4, bool UseLink16 = false>
#if (BOBCAT_FEC_TU_ISA == 4) || (!defined(__clang__) && (BOBCAT_FEC_TU_ISA == 3))
  __attribute__((noinline))
#else
  inline
#endif
  U64 halfgap_simd_phase1(
      int t, int h, int cut, U32 col_shifted, const I8 *grow, U64 *dec_out) noexcept {
    BuildScratch &b     = bs();
    const U8 *src       = ping_buf(b, t + 1);
    U8       *dst       = ping_buf(b, t);
    const StepMetric &m = b.obs_lo[t];
    U64 any_fork        = 0ULL;

#if BOBCAT_FEC_TU_ISA == 3
    if constexpr (MLe4 && Ops::width == 64) {
      if (h >= 64 && grow != nullptr) {
        const __m512i v_vd   = _mm512_load_si512(kAvx512TabU8.deint16);
        const __m512i v_dev  = _mm512_load_si512(kAvx512TabU8.q_deint_ev);
        const __m512i v_dod  = _mm512_load_si512(kAvx512TabU8.q_deint_od);
        const __m512i v_cut  = _mm512_set1_epi8(static_cast<char>(cut));
        const __m512i v_mw0  = _mm512_broadcast_i32x4(_mm_loadu_si128(reinterpret_cast<const __m128i *>(m.w[0])));
        const __m512i v_tot  = _mm512_set1_epi8(static_cast<char>(m.total));
        const __m512i v_bias = _mm512_set1_epi8(-128);
        for (int j = 0; j < h; j += 64) {
          const __m512i sx = _mm512_shuffle_epi8(_mm512_loadu_si512(src + 2 * j),      v_vd);
          const __m512i sy = _mm512_shuffle_epi8(_mm512_loadu_si512(src + 2 * j + 64), v_vd);
          const __m512i l  = _mm512_permutex2var_epi64(sx, v_dev, sy);
          const __m512i r  = _mm512_permutex2var_epi64(sx, v_dod, sy);
          const __m512i q  = _mm512_shuffle_epi8(v_mw0, _mm512_loadu_si512(map.pattern + j));
          const __m512i df = _mm512_sub_epi8(_mm512_sub_epi8(v_tot, q), q);
          const __m512i g  = _mm512_loadu_si512(grow + j);
          const __m512i ub = _mm512_xor_si512(_mm512_adds_epi8(g, df), v_bias);
          const __m512i vb = _mm512_xor_si512(_mm512_subs_epi8(g, df), v_bias);

          const __m512i x0  = _mm512_subs_epu8(l, _mm512_subs_epu8(v_bias, ub));
          const __m512i y0  = _mm512_subs_epu8(r, _mm512_subs_epu8(v_bias, vb));
          const __m512i lo0 = _mm512_min_epu8(x0, y0);
          const __m512i hi0 = _mm512_max_epu8(x0, y0);
          const U64 w0      = _mm512_cmpgt_epu8_mask(y0, x0);
          const U64 fm0     = _mm512_cmpge_epu8_mask(lo0, v_cut);
          _mm512_storeu_si512(dst + j, hi0);
          if (fm0 != 0ULL) _mm512_storeu_si512(b.room + j, lo0);
          dec_out[j >> 6]     = w0;
          b.fork_mask[j >> 6] = fm0;

          const __m512i x1  = _mm512_subs_epu8(l, _mm512_subs_epu8(ub, v_bias));
          const __m512i y1  = _mm512_subs_epu8(r, _mm512_subs_epu8(vb, v_bias));
          const __m512i lo1 = _mm512_min_epu8(x1, y1);
          const __m512i hi1 = _mm512_max_epu8(x1, y1);
          const U64 w1      = _mm512_cmpgt_epu8_mask(y1, x1);
          const U64 fm1     = _mm512_cmpge_epu8_mask(lo1, v_cut);
          _mm512_storeu_si512(dst + h + j, hi1);
          if (fm1 != 0ULL) _mm512_storeu_si512(b.room + h + j, lo1);
          dec_out[(h + j) >> 6]     = w1;
          b.fork_mask[(h + j) >> 6] = fm1;
          any_fork |= (fm0 | fm1);

          if constexpr (UseLink16) {
            Ops::link16_pair(paths16_buf(b, t) + j, paths16_buf(b, t) + h + j,
                             paths16_buf(b, t + 1) + 2 * j, w0, w1, static_cast<U16>(col_shifted));
          } else {
            Ops::link32_pair(paths32_buf(b, t) + j, paths32_buf(b, t) + h + j,
                             paths32_buf(b, t + 1) + 2 * j, w0, w1, col_shifted);
          }
        }
        return any_fork;
      }
    }
#endif

    if (grow != nullptr) {
      const auto v_tot  = Ops::splat(m.total);
      const auto v_bias = Ops::splat(0x80);

      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < h; j += Ops::width) {
        const auto p  = Ops::load(src + 2 * j);
        const auto qv = Ops::load(src + 2 * j + Ops::width);
        typename Ops::W l, r;
        Ops::deinterleave(p, qv, l, r);
        const auto q   = MLe4 ? Ops::cost4(m, Ops::load(map.pattern + j))
                              : Ops::cost(m,  Ops::load(map.pattern + j));
        const auto dif = Ops::as_s(Ops::minus(Ops::minus(v_tot, q), q));
        const auto g   = Ops::load_s(grow + j);
        const auto ub  = Ops::bxor(Ops::as_u(Ops::adds_s(g, dif)), v_bias);
        const auto vb  = Ops::bxor(Ops::as_u(Ops::subs_s(g, dif)), v_bias);

        const auto x0  = Ops::subs_u(l, Ops::subs_u(v_bias, ub));
        const auto y0  = Ops::subs_u(r, Ops::subs_u(v_bias, vb));
        const auto lo0 = Ops::least(x0, y0);
        const auto hi0 = Ops::most(x0, y0);
        const U64  w0  = Ops::win(y0, x0);
        const U64  fm0 = Ops::ge_mask(lo0, cut);
        Ops::store(dst + j,    hi0);
        Ops::store(b.room + j, lo0);
        Ops::store_mask(dec_out, j, w0);
        Ops::store_mask(b.fork_mask, j, fm0);

        const auto x1  = Ops::subs_u(l, Ops::subs_u(ub, v_bias));
        const auto y1  = Ops::subs_u(r, Ops::subs_u(vb, v_bias));
        const auto lo1 = Ops::least(x1, y1);
        const auto hi1 = Ops::most(x1, y1);
        const U64  w1  = Ops::win(y1, x1);
        const U64  fm1 = Ops::ge_mask(lo1, cut);
        Ops::store(dst + h + j,    hi1);
        Ops::store(b.room + h + j, lo1);
        Ops::store_mask(dec_out, h + j, w1);
        Ops::store_mask(b.fork_mask, h + j, fm1);
        any_fork |= (fm0 | fm1);
#if BOBCAT_FEC_TU_ISA != 4
        if constexpr (UseLink16) {
          Ops::link16_pair(paths16_buf(b, t) + j, paths16_buf(b, t) + h + j,
                           paths16_buf(b, t + 1) + 2 * j, w0, w1, static_cast<U16>(col_shifted));
        } else {
          Ops::link32_pair(paths32_buf(b, t) + j, paths32_buf(b, t) + h + j,
                           paths32_buf(b, t + 1) + 2 * j, w0, w1, col_shifted);
        }
#endif
      }
    } else {
      const auto vz = Ops::splat(0);
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < h; j += Ops::width) {
        const auto p  = Ops::load(src + 2 * j);
        const auto qv = Ops::load(src + 2 * j + Ops::width);
        typename Ops::W l, r;
        Ops::deinterleave(p, qv, l, r);
        const auto lo0 = Ops::least(l, r);
        const auto hi0 = Ops::most(l, r);
        const U64  w0  = Ops::win(r, l);
        const U64  fm0 = Ops::ge_mask(lo0, cut);
        Ops::store(dst + j,    hi0);
        Ops::store(b.room + j, lo0);
        Ops::store_mask(dec_out, j, w0);
        Ops::store_mask(b.fork_mask, j, fm0);
        any_fork |= fm0;

        Ops::store(dst + h + j,    vz);
        Ops::store(b.room + h + j, vz);
        Ops::store_mask(dec_out, h + j, 0ULL);
        Ops::store_mask(b.fork_mask, h + j, 0ULL);
#if BOBCAT_FEC_TU_ISA != 4
        if constexpr (UseLink16) {
          Ops::link16_pair(paths16_buf(b, t) + j, paths16_buf(b, t) + h + j,
                           paths16_buf(b, t + 1) + 2 * j, w0, 0ULL, static_cast<U16>(col_shifted));
        } else {
          Ops::link32_pair(paths32_buf(b, t) + j, paths32_buf(b, t) + h + j,
                           paths32_buf(b, t + 1) + 2 * j, w0, 0ULL, col_shifted);
        }
#endif
      }
    }

#if BOBCAT_FEC_TU_ISA == 4
    if constexpr (UseLink16) {
      U16       *p_dst = paths16_buf(b, t);
      const U16 *p_src = paths16_buf(b, t + 1);
      const U16  col16 = static_cast<U16>(col_shifted);
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < h; j += Ops::width) {
        const U64 w0 = dec_out[j >> 6] >> static_cast<unsigned>(j & 63);
        const U64 w1 = dec_out[(h + j) >> 6] >> static_cast<unsigned>((h + j) & 63);
        Ops::link16_pair(p_dst + j, p_dst + h + j, p_src + 2 * j, w0, w1, col16);
      }
    } else {
      U32       *p_dst = paths32_buf(b, t);
      const U32 *p_src = paths32_buf(b, t + 1);
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < h; j += Ops::width) {
        const U64 w0 = dec_out[j >> 6] >> static_cast<unsigned>(j & 63);
        const U64 w1 = dec_out[(h + j) >> 6] >> static_cast<unsigned>((h + j) & 63);
        Ops::link32_pair(p_dst + j, p_dst + h + j, p_src + 2 * j, w0, w1, col_shifted);
      }
    }
#endif
    return any_fork;
  }

  template <bool UseLink16 = false>
  __attribute__((noinline)) void record_halfgap_forks(
      BuildScratch &b, int t, int s, int h, int radius, int cap, U32 col_shifted, const U64 *dec_out) noexcept {
    const U8 *dst    = ping_buf(b, t);
    const int fwords = (s + 63) >> 6;
    if constexpr (UseLink16) {
      static constexpr U16 kIdMask16 = 0x01FFu;
      U16       *p_dst = paths16_buf(b, t);
      const U16 *p_src = paths16_buf(b, t + 1);
      const U16  col16 = static_cast<U16>(col_shifted);
#if BOBCAT_FEC_TU_ISA == 3
      const __m512i zip_lo  = _mm512_load_si512(kAvx512TabU8.ev_zip_lo);
      const __m512i zip_hi  = _mm512_load_si512(kAvx512TabU8.ev_zip_hi);
      const __m512i inc16   = _mm512_load_si512(kAvx512TabU8.id_inc16);
      const __m512i v_col16 = _mm512_set1_epi32(static_cast<int>(col16));
      const __m512i v_idmsk = _mm512_set1_epi32(0x01FF);
      const __m512i v_himsk = _mm512_set1_epi32(0xFE00);
      const __m512i v_u16m  = _mm512_set1_epi32(0xFFFF);
      const __m512i v_rad1  = _mm512_set1_epi32(radius + 1);
      const __m512i v_63    = _mm512_set1_epi32(63);
      const __m512i v_127   = _mm512_set1_epi32(127);
      const __m512i v_255   = _mm512_set1_epi32(255);
      const __m512i v_tick  = _mm512_set1_epi32(mn_i(1023, t) & 1023);
      const __m512i v_zero  = _mm512_setzero_si512();
#endif
      for (int w = 0; w < fwords && graph.n < cap; ++w) {
        U64 fm = b.fork_mask[w];
        if (fm == 0ULL) continue;
#if BOBCAT_FEC_TU_ISA == 3
        if (s >= 64 && graph.n + 64 <= cap) {
          const U64 w_dec  = dec_out[w];
          const int base_j = w << 6;
          const int half_j = base_j & (h - 1);
          for (int c = 0; c < 4; ++c) {
            const unsigned m16_u = static_cast<unsigned>((fm >> (16 * c)) & 0xFFFFu);
            if (m16_u == 0u) continue;
            const __mmask16 m16 = static_cast<__mmask16>(m16_u);
            const __mmask16 w16 = static_cast<__mmask16>((w_dec >> (16 * c)) & 0xFFFFu);
            const int cnt = static_cast<int>(kAvx512TabU8.popcnt8[m16_u & 0xFFu] +
                                             kAvx512TabU8.popcnt8[m16_u >> 8u]);
            const int off   = base_j + 16 * c;
            const int p_off = 2 * (half_j + 16 * c);

            const __m512i x   = _mm512_loadu_si512(p_src + p_off);
            const __m512i ev  = _mm512_and_si512(x, v_u16m);
            const __m512i od  = _mm512_xor_si512(_mm512_srli_epi32(x, 16), v_col16);
            const __m512i nrm = _mm512_mask_blend_epi32(w16, ev, od);
            const __m512i alt = _mm512_mask_blend_epi32(w16, od, ev);

            const __m512i vlo = _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(b.room + off)));
            const __m512i vhi = _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + off)));
            const __m512i vdl = _mm512_and_si512(_mm512_sub_epi32(vhi, vlo), v_255);
            const __m512i vsc = _mm512_min_epi32(v_63, _mm512_srli_epi32(_mm512_max_epi32(v_zero, _mm512_sub_epi32(v_rad1, vlo)), 1));
            const __m512i vdf = _mm512_and_si512(_mm512_srli_epi32(_mm512_xor_si512(nrm, alt), 9), v_127);

            const __m512i dw_lo = _mm512_or_si512(_mm512_and_si512(nrm, v_idmsk),
                                                  _mm512_slli_epi32(_mm512_and_si512(alt, v_idmsk), 16));
            const __m512i dw_hi = _mm512_or_si512(
                _mm512_or_si512(v_tick, _mm512_slli_epi32(vsc, 10)),
                _mm512_or_si512(_mm512_slli_epi32(vdl, 16), _mm512_slli_epi32(vdf, 24)));

            const __m512i c_lo = _mm512_maskz_compress_epi32(m16, dw_lo);
            const __m512i c_hi = _mm512_maskz_compress_epi32(m16, dw_hi);
            _mm512_storeu_si512(graph.e + graph.n + 1, _mm512_permutex2var_epi32(c_lo, zip_lo, c_hi));
            if (cnt > 8) {
              _mm512_storeu_si512(graph.e + graph.n + 9, _mm512_permutex2var_epi32(c_lo, zip_hi, c_hi));
            }

            const __m512i vids = _mm512_add_epi32(_mm512_set1_epi32(graph.n), inc16);
            const __m512i vexp = _mm512_maskz_expand_epi32(m16, vids);
            const __m512i pupd = _mm512_mask_or_epi32(nrm, m16, _mm512_and_si512(nrm, v_himsk), vexp);
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(p_dst + off), _mm512_cvtepi32_epi16(pupd));
            graph.n += cnt;
          }
          continue;
        }
#endif
        while (fm != 0ULL && graph.n < cap) {
          const int bit_i = ctz64_u8(fm);
          fm &= fm - 1ULL;
          const int j = (w << 6) + bit_i;
          if (j >= s) break;
          const bool pick1  = ((dec_out[w] >> bit_i) & 1ULL) != 0ULL;
          const int  p_off  = 2 * (j & (h - 1));
          const U16  a      = p_src[p_off];
          const U16  bv     = static_cast<U16>(p_src[p_off + 1] ^ col16);
          const U16  normal = pick1 ? bv : a;
          const U16  alt    = pick1 ? a  : bv;
          const int  lo_v   = static_cast<int>(b.room[j]);
          const int  hi_v   = static_cast<int>(dst[j]);
          const int  dif7   = static_cast<int>((normal ^ alt) >> 9u) & 127;
          const int  sc6    = mn_i(63, mx_i(0, (radius + 1 - lo_v) >> 1));
          graph.e[++graph.n] = Event64::make(
              static_cast<U16>(normal & kIdMask16),
              static_cast<U16>(alt & kIdMask16),
              t, sc6, hi_v - lo_v, dif7);
          p_dst[j] = static_cast<U16>((normal & ~kIdMask16) | static_cast<U16>(graph.n));
        }
      }
    } else {
      static constexpr U32 kIdMask32 = 0xFFFFu;
      U32       *p_dst = paths32_buf(b, t);
      const U32 *p_src = paths32_buf(b, t + 1);
#if BOBCAT_FEC_TU_ISA == 3
      const __m512i pick_d0 = _mm512_load_si512(kAvx512TabU8.pick_d[0]);
      const __m512i pick_d1 = _mm512_load_si512(kAvx512TabU8.pick_d[1]);
      const __m512i zip_lo  = _mm512_load_si512(kAvx512TabU8.ev_zip_lo);
      const __m512i zip_hi  = _mm512_load_si512(kAvx512TabU8.ev_zip_hi);
      const __m512i inc16   = _mm512_load_si512(kAvx512TabU8.id_inc16);
      const __m512i vcol    = _mm512_set1_epi32(static_cast<int>(col_shifted));
      const __m512i v_idmsk = _mm512_set1_epi32(0x0000FFFF);
      const __m512i v_himsk = _mm512_set1_epi32(static_cast<int>(0xFFFF0000u));
      const __m512i v_rad1  = _mm512_set1_epi32(radius + 1);
      const __m512i v_63    = _mm512_set1_epi32(63);
      const __m512i v_127   = _mm512_set1_epi32(127);
      const __m512i v_255   = _mm512_set1_epi32(255);
      const __m512i v_tick  = _mm512_set1_epi32(mn_i(1023, t) & 1023);
      const __m512i v_zero  = _mm512_setzero_si512();
#endif
      for (int w = 0; w < fwords && graph.n < cap; ++w) {
        U64 fm = b.fork_mask[w];
        if (fm == 0ULL) continue;
#if BOBCAT_FEC_TU_ISA == 3
        if (s >= 64 && graph.n + 64 <= cap) {
          const U64 w_dec  = dec_out[w];
          const int base_j = w << 6;
          const int half_j = base_j & (h - 1);
          for (int c = 0; c < 4; ++c) {
            const unsigned m16_u = static_cast<unsigned>((fm >> (16 * c)) & 0xFFFFu);
            if (m16_u == 0u) continue;
            const __mmask16 m16 = static_cast<__mmask16>(m16_u);
            const __mmask16 w16 = static_cast<__mmask16>((w_dec >> (16 * c)) & 0xFFFFu);
            const int cnt = static_cast<int>(kAvx512TabU8.popcnt8[m16_u & 0xFFu] +
                                             kAvx512TabU8.popcnt8[m16_u >> 8u]);
            const int off   = base_j + 16 * c;
            const int p_off = 2 * (half_j + 16 * c);

            const __m512i x0  = _mm512_loadu_si512(p_src + p_off);
            const __m512i x1  = _mm512_loadu_si512(p_src + p_off + 16);
            const __m512i ev  = _mm512_permutex2var_epi32(x0, pick_d0, x1);
            const __m512i od  = _mm512_xor_si512(_mm512_permutex2var_epi32(x0, pick_d1, x1), vcol);
            const __m512i nrm = _mm512_mask_blend_epi32(w16, ev, od);
            const __m512i alt = _mm512_mask_blend_epi32(w16, od, ev);

            const __m512i vlo = _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(b.room + off)));
            const __m512i vhi = _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(dst + off)));
            const __m512i vdl = _mm512_and_si512(_mm512_sub_epi32(vhi, vlo), v_255);
            const __m512i vsc = _mm512_min_epi32(v_63, _mm512_srli_epi32(_mm512_max_epi32(v_zero, _mm512_sub_epi32(v_rad1, vlo)), 1));
            const __m512i vdf = _mm512_and_si512(_mm512_srli_epi32(_mm512_xor_si512(nrm, alt), 16), v_127);

            const __m512i dw_lo = _mm512_or_si512(_mm512_and_si512(nrm, v_idmsk), _mm512_slli_epi32(alt, 16));
            const __m512i dw_hi = _mm512_or_si512(
                _mm512_or_si512(v_tick, _mm512_slli_epi32(vsc, 10)),
                _mm512_or_si512(_mm512_slli_epi32(vdl, 16), _mm512_slli_epi32(vdf, 24)));

            const __m512i c_lo = _mm512_maskz_compress_epi32(m16, dw_lo);
            const __m512i c_hi = _mm512_maskz_compress_epi32(m16, dw_hi);
            _mm512_storeu_si512(graph.e + graph.n + 1, _mm512_permutex2var_epi32(c_lo, zip_lo, c_hi));
            if (cnt > 8) {
              _mm512_storeu_si512(graph.e + graph.n + 9, _mm512_permutex2var_epi32(c_lo, zip_hi, c_hi));
            }

            const __m512i vids = _mm512_add_epi32(_mm512_set1_epi32(graph.n), inc16);
            const __m512i vexp = _mm512_maskz_expand_epi32(m16, vids);
            const __m512i pupd = _mm512_mask_or_epi32(nrm, m16, _mm512_and_si512(nrm, v_himsk), vexp);
            _mm512_storeu_si512(p_dst + off, pupd);
            graph.n += cnt;
          }
          continue;
        }
#endif
        while (fm != 0ULL && graph.n < cap) {
          const int bit_i = ctz64_u8(fm);
          fm &= fm - 1ULL;
          const int j = (w << 6) + bit_i;
          if (j >= s) break;
          const bool pick1  = ((dec_out[w] >> bit_i) & 1ULL) != 0ULL;
          const int  p_off  = 2 * (j & (h - 1));
          const U32  a      = p_src[p_off];
          const U32  bv     = p_src[p_off + 1] ^ col_shifted;
          const U32  normal = pick1 ? bv : a;
          const U32  alt    = pick1 ? a  : bv;
          const int  lo_v   = static_cast<int>(b.room[j]);
          const int  hi_v   = static_cast<int>(dst[j]);
          const int  dif7   = static_cast<int>((normal ^ alt) >> 16u) & 127;
          const int  sc6    = mn_i(63, mx_i(0, (radius + 1 - lo_v) >> 1));
          graph.e[++graph.n] = Event64::make(
              static_cast<U16>(normal & kIdMask32),
              static_cast<U16>(alt & kIdMask32),
              t, sc6, hi_v - lo_v, dif7);
          p_dst[j] = (normal & ~kIdMask32) | static_cast<U32>(graph.n);
        }
      }
    }
  }

  template <class Ops, bool MLe4, bool UseLink16 = false>
#if (BOBCAT_FEC_TU_ISA == 4) || (!defined(__clang__) && (BOBCAT_FEC_TU_ISA == 3))
  __attribute__((noinline))
#else
  inline
#endif
  void backward_halfgap_tick(
      BuildScratch &b, int t, int s, int h, int cut, int radius, int cap,
      U32 col_shifted, const I8 *grow, U64 *dec_out) noexcept {
    const U64 any_fork = halfgap_simd_phase1<Ops, MLe4, UseLink16>(
        t, h, cut, col_shifted, grow, dec_out);
    if (__builtin_expect(any_fork != 0ULL && graph.n < cap, 0)) {
      record_halfgap_forks<UseLink16>(b, t, s, h, radius, cap, col_shifted, dec_out);
    }
  }

  template <class Ops, bool UnpinnedFast, bool MLe4>
  __attribute__((noinline)) Level backward_ckpt_tick(
      BuildScratch &b, int t, int s, int h, const StepMetric &m, const U8 *alpha_row,
      Level prev, int gate, int origin, int cap, int &n_ev,
      U32 col_sh16, U64 *win_dst) noexcept {
    static constexpr U32 kIdMask = 0xFFFFu;
    const U8  *src     = ping_buf(b, t + 1);
    U8        *dst     = ping_buf(b, t);
    U32       *p_dst   = paths32_buf(b, t);
    const U32 *p_src   = paths32_buf(b, t + 1);
    const int fwords   = (s + 63) >> 6;
    const bool do_fork = (gate >= 0) && (n_ev < cap);

    if (do_fork) {
      zero_bytes_u8(b.fork_mask, static_cast<size_t>(fwords) * sizeof(U64));
    }

    const auto inf   = Ops::splat(255);
    const auto low   = Ops::splat(prev.least);
    const auto total = Ops::splat(m.total);
    auto best        = inf;

#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
    #pragma clang loop vectorize(disable)
#endif
    for (int j = 0; j < h; j += Ops::width) {
      const auto a = Ops::minus(Ops::load(src + 2 * j),              low);
      const auto bv = Ops::minus(Ops::load(src + 2 * j + Ops::width), low);
      typename Ops::W e0, e1;
      Ops::deinterleave(a, bv, e0, e1);
      const auto q0 = MLe4 ? Ops::cost4(m, Ops::load(map.pattern + j))
                           : Ops::cost(m,  Ops::load(map.pattern + j));
      const auto r0 = Ops::minus(total, q0);

      const auto z0   = UnpinnedFast ? Ops::add(e0, q0) : ((m.pin == 1) ? inf : Ops::add(e0, q0));
      const auto o0   = UnpinnedFast ? Ops::add(e1, r0) : ((m.pin == 0) ? inf : Ops::add(e1, r0));
      const auto v0   = Ops::least(z0, o0);
      const auto oth0 = Ops::most(z0, o0);
      const U64  win0 = Ops::win(z0, o0);
      best = Ops::least(best, v0);
      Ops::store(dst + j,    v0);
      Ops::store(b.room + j, oth0);
      Ops::store_mask(win_dst, j, win0);
      if (do_fork) {
        const auto jnt0 = UnpinnedFast ? Ops::add(Ops::load(alpha_row + j), oth0)
                                       : Ops::arc(Ops::load(alpha_row + j), oth0);
        Ops::store_mask(b.fork_mask, j, Ops::forks(jnt0, gate));
      }

      const auto z1   = UnpinnedFast ? Ops::add(e0, r0) : ((m.pin == 1) ? inf : Ops::add(e0, r0));
      const auto o1   = UnpinnedFast ? Ops::add(e1, q0) : ((m.pin == 0) ? inf : Ops::add(e1, q0));
      const auto v1   = Ops::least(z1, o1);
      const auto oth1 = Ops::most(z1, o1);
      const U64  win1 = Ops::win(z1, o1);
      best = Ops::least(best, v1);
      Ops::store(dst + h + j,    v1);
      Ops::store(b.room + h + j, oth1);
      Ops::store_mask(win_dst, h + j, win1);
      if (do_fork) {
        const auto jnt1 = UnpinnedFast ? Ops::add(Ops::load(alpha_row + h + j), oth1)
                                       : Ops::arc(Ops::load(alpha_row + h + j), oth1);
        Ops::store_mask(b.fork_mask, h + j, Ops::forks(jnt1, gate));
      }
    }

    const U8 best_u8 = Ops::reduce(best);

    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < h; j += Ops::width) {
      const U64 w0 = win_dst[j >> 6] >> static_cast<unsigned>(j & 63);
      const U64 w1 = win_dst[(h + j) >> 6] >> static_cast<unsigned>((h + j) & 63);
      Ops::link32_pair(p_dst + j, p_dst + h + j, p_src + 2 * j, w0, w1, col_sh16);
    }

    if (do_fork) {
      for (int w = 0; w < fwords && n_ev < cap; ++w) {
        U64 fm = b.fork_mask[w];
        while (fm != 0ULL && n_ev < cap) {
          const int bit_i = ctz64_u8(fm);
          fm &= fm - 1ULL;
          const int pos = (w << 6) + bit_i;
          if (pos >= s) break;
          const bool pick1  = ((win_dst[w] >> bit_i) & 1ULL) != 0ULL;
          const int  p_off  = 2 * (pos & (h - 1));
          const U32  a      = p_src[p_off];
          const U32  bv     = p_src[p_off + 1] ^ col_sh16;
          const U32  normal = pick1 ? bv : a;
          const U32  alt    = pick1 ? a  : bv;
          const int lo_v = static_cast<int>(dst[pos]);
          const int hi_v = static_cast<int>(b.room[pos]);
          const int a_v  = static_cast<int>(alpha_row[pos]);
          const int jnt  = UnpinnedFast
                               ? mn_i(254, a_v + hi_v)
                               : ((mx_i(a_v, hi_v) == 255) ? 255 : mn_i(254, a_v + hi_v));
          const int dif7 = static_cast<int>((normal ^ alt) >> 16u) & 127;
          const int sc6  = mn_i(63, mx_i(0, jnt - origin) >> 1);
          graph.e[++n_ev] = Event64::make(
              static_cast<U16>(normal & kIdMask),
              static_cast<U16>(alt & kIdMask),
              t, sc6, hi_v - lo_v, dif7);
          p_dst[pos] = (normal & ~kIdMask) | static_cast<U32>(n_ev);
        }
      }
    }

    return {prev.offset + prev.least, best_u8};
  }

  static constexpr int max_cap_for_k(int k) noexcept {
    if (k <= kMaxSearchDeep32K) return Cap;
    if (k <= kMaxSearchHigh32K) return 6079;
    return 4607;
  }

  // Path A: Multi-Slice Windowed In-Place-Overlay Exact `int8_t` Half-Gap Engine
  template <class Ops, bool MLe4, bool UseLink16 = false, class GuardT>
  bool build_windowed_halfgap_t(const FormatT &c, const I8 *rx,
                                U8HalfGapPolicy pol, GuardT &guard) noexcept {
    auto &b       = activate_at<BuildScratch>(arena);
    const int s   = 1 << c.v;
    const int h   = s >> 1;
    const int len = c.length();
    const int nw  = words_for_bits_u8(c.k);
    const int G   = len - c.v;

    static constexpr int kBank256 = (GapBankBytes - 2048) / 256;
    const int n_ml_pred = (4 * G <= kBank256) ? 0 : ((4 * G - kBank256 + 2) / 3);
    const int b_top     = c.v + n_ml_pred;

    int n_slices = 0;
    if (n_ml_pred > 0) {
      const int max_slice = mx_i(1, mn_i(216, (GapBankBytes - c.k * 256) / kMaxH));
      n_slices = mn_i(MaxAnchors, (n_ml_pred + max_slice - 1) / max_slice);
      for (int si = 0; si < n_slices; ++si) {
        b.sl_lo[si] = c.v + (si * n_ml_pred) / n_slices;
        b.sl_hi[si] = c.v + ((si + 1) * n_ml_pred) / n_slices;
      }
    }

    U8 *ml_pred_base = gap_bank_base() + static_cast<size_t>(len - b_top) * kMaxH;
    auto ml_pred_row = [&](int idx) noexcept -> U64 * {
      return reinterpret_cast<U64 *>(ml_pred_base + static_cast<size_t>(idx) * 256u);
    };

    map.init_pattern_and_cols(c);
    for (int t = 0; t < len; ++t) {
      build_step_metric_into(b.obs_lo[t], c, map.at[t], rx, pol.scale, -1);
    }

    init_alpha(ping_buf(b, 0), s);
    Level level{};
    for (int t = 0; t < c.v; ++t) {
      level = forward_gap_step<Ops, true, MLe4>(
          s, map.pattern, b.obs_lo[t], ping_buf(b, t), ping_buf(b, t + 1), level, nullptr);
    }
    int cur_sl = 0;
    for (int t = c.v; t < b_top; ++t) {
      if (cur_sl < n_slices && t == b.sl_lo[cur_sl]) {
        copy_bytes_u8(b.win_anchor[cur_sl], ping_buf(b, t), static_cast<size_t>(s));
        b.win_level[cur_sl] = level;
        ++cur_sl;
      }
      level = forward_step<Ops, true, true, MLe4>(
          s, map.pattern, b.obs_lo[t], ping_buf(b, t), ping_buf(b, t + 1), level, ml_pred_row(t - c.v));
    }
    for (int t = b_top; t < len; ++t) {
      level = forward_gap_step<Ops, false, MLe4>(
          s, map.pattern, b.obs_lo[t], ping_buf(b, t), ping_buf(b, t + 1), level, gap_row(t - b_top));
    }

    // Immediate 0-Replay ML Early-Exit Traceback:
    zero_bytes_u8(u_ml, static_cast<size_t>(nw) * sizeof(U64));
    {
      int st = 0;
      unsigned syn = 0u;
      for (int t = len - 1; t >= 0; --t) {
        const int bit = st & 1;
        if (bit) syn ^= static_cast<unsigned>(map.at[t].col);
        if (t < c.k && bit) u_ml[t >> 6] |= bit64(t);
        int hi = 0;
        if (t >= b_top) {
          const int j        = st >> 1;
          const unsigned pat = map.pattern[j];
          int q = MLe4 ? static_cast<int>(b.obs_lo[t].w[0][pat])
                       : (static_cast<int>(b.obs_lo[t].w[0][pat & 15u]) +
                          static_cast<int>(b.obs_lo[t].w[1][(pat >> 4u) & 15u]));
          if (bit) q = static_cast<int>(b.obs_lo[t].total) - q;
          hi = static_cast<int>(static_cast<int>(gap_row(t - b_top)[j]) +
                                static_cast<int>(b.obs_lo[t].total) - q < q);
        } else if (t >= c.v) {
          hi = static_cast<int>(test_bit(ml_pred_row(t - c.v) + bit * (kMaxH >> 6), st >> 1));
        }
        st = (st >> 1) | (hi << (c.v - 1));
      }
      if (st == 0 && syn == 0u) {
        if (!seen.contains(u_ml, nw)) {
          seen.insert(u_ml, nw);
          if (guard.submit_candidate(u_ml, c.k)) return true;
        }
        if (guard.stop_stage()) return true;
      }
    }

    const int cap    = mn_i(max_cap_for_k(c.k), pol.max_nodes);
    const int radius = mn_i(125, pol.radius);
    const int keep16 = (pol.keep16 > 0) ? static_cast<int>(pol.keep16) : 9;
    const int init_c = (pol.adaptive_cut < 0) ? mn_i(radius, -static_cast<int>(pol.adaptive_cut))
                     : (c.n > 512 && pol.adaptive_cut >= 12) ? mx_i(1, radius - 86)
                     : (c.n > 512 && pol.adaptive_cut >=  8) ? mx_i(1, radius - 104)
                                                             : 1;
    int base_cut     = init_c;
    int cut          = init_c;
    int folds        = 0;
    graph.n          = 0;

    zero_bytes_u8(ping_buf(b, len), static_cast<size_t>(s));
    ping_buf(b, len)[0] = static_cast<U8>(radius + 1);
    if constexpr (UseLink16) {
      zero_bytes_u8(paths16_buf(b, len), static_cast<size_t>(s) * sizeof(U16));
    } else {
      zero_bytes_u8(paths32_buf(b, len), static_cast<size_t>(s) * sizeof(U32));
    }

    const int log_cap = floor_log2_u14(mx_i(1, cap));
    static constexpr unsigned kSynShift = UseLink16 ? 9u : 16u;

    auto run_bwd_tick = [&](int t, const I8 *grow) noexcept {
      U64 *dec_out     = (t < c.k) ? decision_row(c.k, t) : b.dec_tmp;
      const U32 col_sh = static_cast<U32>(map.at[t].col) << kSynShift;
      backward_halfgap_tick<Ops, MLe4, UseLink16>(
          b, t, s, h, cut, radius, cap, col_sh, grow, dec_out);
      if (graph.n * 16 >= 15 * cap && folds < 64 && t > 0) {
        fold_halfgap_events<UseLink16>(b, t, s, cap, radius, keep16, base_cut);
        ++folds;
      }
      if (pol.adaptive_cut > 0) {
        const int rem      = mx_i(1, cap - graph.n);
        const int log_rem  = floor_log2_u14(rem);
        const int fill_cut = init_c + (static_cast<int>(pol.adaptive_cut) * graph.n * 4) / mx_i(1, cap);
        const int log_cut  = init_c + static_cast<int>(pol.adaptive_cut) * mx_i(0, log_cap - log_rem);
        cut = mn_i(254, mx_i(base_cut, mx_i(fill_cut, log_cut)));
      } else {
        cut = mn_i(254, base_cut);
      }
    };

    for (int t = len - 1; t >= b_top; --t) {
      run_bwd_tick(t, gap_row(t - b_top));
    }
    for (int si = n_slices - 1; si >= 0; --si) {
      const int t_lo = b.sl_lo[si];
      const int t_hi = b.sl_hi[si];
      Level lv  = b.win_level[si];
      U8 *a_src = b.win_anchor[si];
      U8 *a_dst = b.room;
      for (int t = t_lo; t < t_hi; ++t) {
        lv = forward_gap_step<Ops, false, MLe4>(
            s, map.pattern, b.obs_lo[t], a_src, a_dst, lv, gap_row(t - t_lo));
        U8 *tmp = a_src; a_src = a_dst; a_dst = tmp;
      }
      for (int t = t_hi - 1; t >= t_lo; --t) {
        run_bwd_tick(t, gap_row(t - t_lo));
      }
    }
    for (int t = c.v - 1; t >= 0; --t) {
      run_bwd_tick(t, nullptr);
    }

    if constexpr (UseLink16) {
      graph.root     = static_cast<int>(paths16_buf(b, 0)[0] & 0x01FFu);
      graph.syndrome = static_cast<int>((paths16_buf(b, 0)[0] >> 9u) & 0x7Fu);
    } else {
      graph.root     = static_cast<int>(paths32_buf(b, 0)[0] & 0xFFFFu);
      graph.syndrome = static_cast<int>((paths32_buf(b, 0)[0] >> 16u) & 0x7Fu);
    }
    return false;
  }

  // Path B: 2-Level Midpoint Checkpointed `alpha + beta` Engine (ONLY for `known_mask` pins or `rows < v` `32/4`)
  template <class Ops, bool Unpinned, bool MLe4, class GuardT>
  bool build_ckpt_t(const FormatT &c, const I8 *rx,
                    const U64 *known_mask, const U64 *known_bits,
                    U8HalfGapPolicy pol, GuardT &guard) noexcept {
    auto &b            = activate_at<BuildScratch>(arena);
    const int s        = 1 << c.v;
    const int h        = s >> 1;
    const int len      = c.length();
    const int rows     = c.rows();
    const int nw       = words_for_bits_u8(c.k);
    const bool multi_lvl = (c.k > 520);
    const int stripe_w   = (c.k <= 128 && rows <= 136) ? 2
                         : (c.k <= 520 && rows <= 528) ? 8
                         : (c.k <= 860)                ? 28
                                                       : 56;
    const int sub_w      = (c.k <= 520) ? stripe_w : ((c.k <= 860) ? 14 : 8);
    const int n_saved    = (rows - 1) / stripe_w + 1;

    U8    *saved_base  = gap_bank_base();
    U8    *stripe_base = saved_base + static_cast<size_t>(n_saved) * kMaxS; // 15 + 1 = 16 rows max!
    U64   *tail_pred   = reinterpret_cast<U64 *>(stripe_base + static_cast<size_t>(sub_w + 2) * kMaxS);
    Level *saved_cost  = reinterpret_cast<Level *>(tail_pred + TailPredRows * (kMaxS / 64));

    auto saved_row  = [&](int bi) noexcept -> U8 * { return saved_base + static_cast<size_t>(bi) * kMaxS; };
    auto stripe_row = [&](int i)  noexcept -> U8 * { return stripe_base + static_cast<size_t>(i) * kMaxS; };
    auto mid_row    = [&]()       noexcept -> U8 * { return stripe_base + static_cast<size_t>(sub_w + 1) * kMaxS; };
    auto tpred_row  = [&](int r)  noexcept -> U64 * { return tail_pred + static_cast<size_t>(r) * (kMaxS / 64); };

    map.init_pattern_and_cols(c);
    for (int t = 0; t < len; ++t) {
      build_step_metric_into(b.obs_lo[t], c, map.at[t], rx, pol.scale,
                             forced_pin_at(c, t, known_mask, known_bits));
    }

    init_alpha(saved_row(0), s);
    saved_cost[0] = {};
    Level level{};
    const U8 *prev = saved_row(0);

    for (int t = 0; t < len; ++t) {
      const bool save_snap = (((t + 1) % stripe_w) == 0) && ((t + 1) < rows);
      U8  *next     = save_snap ? saved_row((t + 1) / stripe_w) : stripe_row((t + 1) & 1);
      U64 *pred_dst = (t < c.k) ? decision_row(c.k, t) : tpred_row(t - c.k);
      if (Unpinned && t >= c.v && t < rows) {
        level = forward_step<Ops, true, true, MLe4>(s, map.pattern, b.obs_lo[t], prev, next, level, pred_dst);
      } else {
        level = forward_step<Ops, true, false, MLe4>(s, map.pattern, b.obs_lo[t], prev, next, level, pred_dst);
      }
      if (save_snap) saved_cost[(t + 1) / stripe_w] = level;
      prev = next;
    }

    auto read_pred_bit = [](const U64 *pred_row, int st_i) noexcept -> int {
      return static_cast<int>(test_bit(pred_row + (st_i & 1) * (kMaxH >> 6), st_i >> 1));
    };

    if (prev[0] != 255u) {
      zero_bytes_u8(u_ml, static_cast<size_t>(nw) * sizeof(U64));
      int st = 0;
      bool tail_ok = true;
      for (int t = len - 1; t >= 0; --t) {
        const int in_bit    = st & 1;
        const U64 *pred_row = (t < c.k) ? decision_row(c.k, t) : tpred_row(t - c.k);
        const int hi_bit    = read_pred_bit(pred_row, st);
        if (t < c.k && in_bit) {
          u_ml[t >> 6] |= bit64(t);
        } else if (t >= rows && in_bit != 0) {
          tail_ok = false;
          break;
        }
        st = (st >> 1) | (hi_bit << (c.v - 1));
      }
      if (tail_ok && st == 0) {
        bool crc_ok = true;
        if (c.r > 0) {
          const unsigned crc = c.check(u_ml);
          st = 0;
          for (int t = len - 1; t >= c.k; --t) {
            const int in_bit = st & 1;
            const int hi_bit = read_pred_bit(tpred_row(t - c.k), st);
            if (t < rows && static_cast<unsigned>(in_bit) != ((crc >> (rows - 1 - t)) & 1u)) {
              crc_ok = false;
              break;
            }
            st = (st >> 1) | (hi_bit << (c.v - 1));
          }
        }
        if (crc_ok) {
          if (!seen.contains(u_ml, nw)) {
            seen.insert(u_ml, nw);
            if (guard.submit_candidate(u_ml, c.k)) return true;
          }
          if (guard.stop_stage()) return true;
        }
      }
    }

    zero_bytes_u8(ping_buf(b, len), static_cast<size_t>(s));
    zero_bytes_u8(paths32_buf(b, rows), static_cast<size_t>(s) * sizeof(U32));

    Level bcost{};
    for (int t = len - 1; t >= rows; --t) {
      bcost = fused_backward_ignore<Ops, MLe4>(
          s, map.pattern, b.obs_lo[t], ping_buf(b, t + 1), ping_buf(b, t), bcost);
    }

    int n_ev      = 0;
    int folds     = 0;
    int limit     = mn_i(125, pol.radius);
    const int cap = mn_i(max_cap_for_k(c.k), pol.max_nodes);
    int optimum   = 0;
    static constexpr U32 kIdMask = 0xFFFFu;

    auto compact_events = [&](int t) noexcept {
      zero_bytes_u8(b.fold_hist, sizeof(b.fold_hist));
      for (int i = 1; i <= n_ev; ++i) ++b.fold_hist[graph.e[i].score()];
      int left = (cap * 9) >> 4, threshold = 0;
      while (threshold < 64 && b.fold_hist[threshold] <= left) left -= b.fold_hist[threshold++];
      int tie_keep = (threshold < 64) ? left : 0;
      U16 *remap = b.remap_buf;
      int write = 0;
      remap[0] = 0;
      for (int i = 1; i <= n_ev; ++i) {
        Event64 ev = graph.e[i];
        const U16 nw_id = remap[ev.win_id()];
        const U16 nl_id = remap[ev.lose_id()];
        ev.retarget(nw_id, nl_id);
        bool keep = (ev.score() < threshold);
        if (!keep && ev.score() == threshold && tie_keep > 0) { keep = true; --tie_keep; }
        if (keep) {
          graph.e[++write] = ev;
          remap[i] = static_cast<U16>(write);
        } else {
          remap[i] = nw_id;
        }
      }
      U32 *p_cur = paths32_buf(b, t);
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int i = 0; i < s; ++i) {
        const U32 p = p_cur[i];
        p_cur[i] = (p & ~kIdMask) | static_cast<U32>(remap[p & kIdMask]);
      }
      n_ev = write;
      if (threshold > 0 && threshold < 64) limit = mn_i(limit, 2 * threshold + 1);
      ++folds;
    };

    auto run_sub_stripe = [&](int p_sub, int cnt_sub, const U8 *base_row, Level base_lv) noexcept {
      for (int i = 0; i + 1 < cnt_sub; ++i) {
        const int t          = p_sub + i;
        const U8 *src_row    = (i == 0) ? base_row : stripe_row(i);
        const Level src_cost = (i == 0) ? base_lv  : b.stripe_cost[i];
        if (Unpinned && t >= c.v) {
          b.stripe_cost[i + 1] = forward_step<Ops, false, true, MLe4>(
              s, map.pattern, b.obs_lo[t], src_row, stripe_row(i + 1), src_cost);
        } else {
          b.stripe_cost[i + 1] = forward_step<Ops, false, false, MLe4>(
              s, map.pattern, b.obs_lo[t], src_row, stripe_row(i + 1), src_cost);
        }
      }
      for (int i = cnt_sub - 1; i >= 0; --i) {
        const int t            = p_sub + i;
        const U8 *alpha_row    = (i == 0) ? base_row : stripe_row(i);
        const Level alpha_cost = (i == 0) ? base_lv  : b.stripe_cost[i];
        const StepMetric &sm   = b.obs_lo[t];

        if (t + 1 == rows) {
          const Level l = fused_backward_ignore<Ops, MLe4>(
              s, map.pattern, sm, ping_buf(b, t + 1), ping_buf(b, t), bcost);
          int best = 512;
          const U8 *b_cur = ping_buf(b, t);
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
          #pragma clang loop vectorize(disable)
#endif
          for (int j = 0; j < s; ++j) best = mn_i(best, static_cast<int>(alpha_row[j]) + b_cur[j]);
          optimum = best + alpha_cost.offset + l.offset;
        }

        const int base   = optimum - alpha_cost.offset - bcost.offset - bcost.least;
        const int gate   = (sm.pin < 0 && limit >= 0) ? mn_i(253, base + limit) : -1;
        const U32 col_sh = static_cast<U32>(map.at[t].col) << 16u;
        U64 *win_dst     = (t < c.k) ? decision_row(c.k, t) : b.dec_tmp;

        if (Unpinned && t >= c.v) {
          bcost = backward_ckpt_tick<Ops, true, MLe4>(
              b, t, s, h, sm, alpha_row, bcost, gate, base, cap, n_ev, col_sh, win_dst);
        } else {
          bcost = backward_ckpt_tick<Ops, false, MLe4>(
              b, t, s, h, sm, alpha_row, bcost, gate, base, cap, n_ev, col_sh, win_dst);
        }
        if (n_ev * 16 >= 15 * cap && folds < 64 && t > 0) compact_events(t);
      }
    };

    const int last = (rows - 1) / stripe_w;
    for (int bi = last; bi >= 0; --bi) {
      const int p     = bi * stripe_w;
      const int count = mn_i(stripe_w, rows - p);
      if (!multi_lvl || count <= sub_w) {
        run_sub_stripe(p, count, saved_row(bi), saved_cost[bi]);
      } else {
        for (int s_hi = ((count - 1) / sub_w) * sub_w; s_hi >= 0; s_hi -= sub_w) {
          const int cnt_sub = mn_i(sub_w, count - s_hi);
          if (s_hi == 0) {
            run_sub_stripe(p, cnt_sub, saved_row(bi), saved_cost[bi]);
          } else {
            Level lv_mid    = saved_cost[bi];
            const U8 *cur_r = saved_row(bi);
            U8 *nxt_r       = stripe_row(1);
            for (int i = 0; i < s_hi; ++i) {
              const int t = p + i;
              U8 *dst_r   = (i + 1 == s_hi) ? mid_row() : nxt_r;
              if (Unpinned && t >= c.v) {
                lv_mid = forward_step<Ops, false, true, MLe4>(s, map.pattern, b.obs_lo[t], cur_r, dst_r, lv_mid);
              } else {
                lv_mid = forward_step<Ops, false, false, MLe4>(s, map.pattern, b.obs_lo[t], cur_r, dst_r, lv_mid);
              }
              cur_r = dst_r;
              nxt_r = (dst_r == stripe_row(1)) ? stripe_row(2) : stripe_row(1);
            }
            run_sub_stripe(p + s_hi, cnt_sub, mid_row(), lv_mid);
          }
        }
      }
    }

    graph.n        = n_ev;
    graph.root     = static_cast<int>(paths32_buf(b, 0)[0] & kIdMask);
    graph.syndrome = static_cast<int>((paths32_buf(b, 0)[0] >> 16u) & 0x7Fu);
    return false;
  }

  void ensure_base_ready(const FormatT &c) noexcept {
    if (base_ready) return;
    const int s_mask = (1 << c.v) - 1;
    const int nw     = words_for_bits_u8(c.k);
    const U8 *dec0   = reinterpret_cast<const U8 *>(decision_row(c.k, 0));
    zero_bytes_u8(u_base, static_cast<size_t>(nw) * sizeof(U64));
    st_base[0] = 0;
    int st = 0;
    const bool pf9 = (c.v == 11);
    for (int i = 0; i < c.k; ++i) {
#if BOBCAT_FEC_TU_ISA != 0
      if (pf9 && i + 9 < c.k) {
        __builtin_prefetch(dec0 + (static_cast<size_t>(i + 9) << 8u) + ((st & 3) << 6), 0, 1);
      }
#else
      (void)pf9;
#endif
      const int d = static_cast<int>((dec0[(static_cast<size_t>(i) << 8u) + (st >> 3)] >> (st & 7)) & 1u);
      u_base[i >> 6] |= static_cast<U64>(d) << (i & 63);
      st = ((st << 1) | d) & s_mask;
      st_base[i + 1] = static_cast<U16>(st);
    }
    base_ready = true;
  }

  // Exact search tier dispatch inside `arena[0 .. ArenaBytes - K*256)`:
  int select_search_kind(const FormatT &c, bool small_cap, int max_nodes = Cap) const noexcept {
    if (small_cap) {
      if (c.n > 512 && c.k <= 896) {
        return (c.r >= 7) ? 1 : ((c.r >= 6) ? 2 : 3);
      }
      if (c.n == 512 && 3 * c.k <= c.n && c.r >= 6) {
        return 2; // SearchSmall64 (`Cap = 511`, exact 6-bit CRC DP for `512/128 UltraFast`!)
      }
      if (c.n >= 512 && graph.n > 384 && c.r >= 6) {
        return 2; // SearchSmall64 (`Cap = 511`, L1D-resident 32 KiB 64-syndrome DP!)
      }
      return 3;
    }
    if (max_nodes <= 1535 && c.r >= 7) {
      if (c.k <= kMaxSearchFast128K && graph.n <= 1535) return 4;  // SearchFast128
      if (graph.n <= 1279)                              return 10; // SearchUltra128
    }
    if (c.n <= 128 && c.r <= 5 && max_nodes <= 2047) {
      return (graph.n <= 1472) ? 13 : 14;                          // L1D/L2-compact SearchFast32 / SearchMid32!
    }
    if (c.n > 512 && c.r >= 7 && c.k <= 360 && graph.n <= 1279)   return 10; // SearchUltra128
    if (c.n > 512 && c.r >= 7 && c.k <= kMaxSearchMid128K && graph.n > 960 && graph.n <= 2335) return 5;
    if (c.r >= 6 && c.k <= kMaxSearchBal64K   && graph.n <= 4607) return 6;  // SearchBal64
    if (c.r >= 6 && c.k <= kMaxSearchHigh64K  && graph.n <= 3135) return 7;  // SearchHigh64
    if (c.r >= 6 && graph.n <= 2303)                              return 11; // SearchUltra64 (fits ALL K <= 1024!)
    if (c.k <= kMaxSearchDeep32K)                                 return 8;  // SearchDeep32 (Cap = 8703!)
    if (c.k <= kMaxSearchHigh32K)                                 return 9;  // SearchHigh32 (Cap = 6079!)
    return 12;                                                               // SearchUltra32 (Cap = 4607, fits ALL K <= 1024!)
  }

  void prepare_base_and_search(const FormatT &c, bool small_cap = false, int max_nodes = Cap) noexcept {
    base_ready = false;
    if (graph.root == 0 && graph.syndrome != 0) return;
    switch (select_search_kind(c, small_cap, max_nodes)) {
      case 1:  activate_at<SearchSmall128>(arena).prepare(graph); break;
      case 2:  activate_at<SearchSmall64>(arena).prepare(graph);  break;
      case 3:  activate_at<SearchSmall32>(arena).prepare(graph);  break;
      case 4:  activate_at<SearchFast128>(arena).prepare(graph);  break;
      case 5:  activate_at<SearchMid128>(arena).prepare(graph);   break;
      case 6:  activate_at<SearchBal64>(arena).prepare(graph);    break;
      case 7:  activate_at<SearchHigh64>(arena).prepare(graph);   break;
      case 8:  activate_at<SearchDeep32>(arena).prepare(graph);   break;
      case 9:  activate_at<SearchHigh32>(arena).prepare(graph);   break;
      case 10: activate_at<SearchUltra128>(arena).prepare(graph); break;
      case 11: activate_at<SearchUltra64>(arena).prepare(graph);  break;
      case 13: activate_at<SearchFast32>(arena).prepare(graph);   break;
      case 14: activate_at<SearchMid32>(arena).prepare(graph);    break;
      default: activate_at<SearchUltra32>(arena).prepare(graph);  break;
    }
  }

  template <class SearchT, class GuardT>
  void walk_prepared_t(const FormatT &c, U8HalfGapPolicy pol, GuardT &guard) noexcept {
    const int s_mask   = (1 << c.v) - 1;
    const int nw       = words_for_bits_u8(c.k);
    const int cand_lim = (pol.max_cands > 0) ? static_cast<int>(pol.max_cands) : 64;
    int       emitted  = 0;
    auto *srch         = reinterpret_cast<SearchT *>(arena);
    const U8 *dec0     = reinterpret_cast<const U8 *>(decision_row(c.k, 0));
    const bool pf9     = (c.v == 11);
    srch->walk(graph, mn_i(125, pol.radius), pol.band, pol.max_steps, [&](const U16 *path, int depth) -> bool {
      ensure_base_ready(c);
      copy_bytes_u8(u_cand, u_base, static_cast<size_t>(nw) * sizeof(U64));
      if (depth > 0 && path[0] < c.k) {
        int i  = static_cast<int>(path[0]);
        int st = static_cast<int>(st_base[i]);
        int at = 0;
        for (; i < c.k; ++i) {
#if BOBCAT_FEC_TU_ISA != 0
          if (pf9 && i + 9 < c.k) {
            __builtin_prefetch(dec0 + (static_cast<size_t>(i + 9) << 8u) + ((st & 3) << 6), 0, 1);
          }
#else
          (void)pf9;
#endif
          int d = static_cast<int>((dec0[(static_cast<size_t>(i) << 8u) + (st >> 3)] >> (st & 7)) & 1u);
          if (at < depth && path[at] == i) {
            d ^= 1;
            ++at;
          }
          const int d_base = static_cast<int>((u_base[i >> 6] >> (i & 63)) & 1ULL);
          u_cand[i >> 6] ^= static_cast<U64>(d ^ d_base) << (i & 63);
          st = ((st << 1) | d) & s_mask;
          if (st == static_cast<int>(st_base[i + 1])) {
            if (at >= depth || path[at] >= c.k) break;
            const int nxt = static_cast<int>(path[at]);
            if (nxt > i + 1) {
              i  = nxt - 1;
              st = static_cast<int>(st_base[nxt]);
            }
          }
        }
      }
      const bool dup = seen.contains(u_cand, nw);
      if (!dup) seen.insert(u_cand, nw);
      if (dup) return guard.stop_stage();
      ++emitted;
      return guard.submit_candidate(u_cand, c.k) || guard.stop_stage() || (emitted >= cand_lim);
    });
  }

  template <class GuardT>
  void walk_prepared(const FormatT &c, U8HalfGapPolicy pol, GuardT &guard, bool small_cap = false) noexcept {
    if (graph.root == 0 && graph.syndrome != 0) return;
    switch (select_search_kind(c, small_cap, pol.max_nodes)) {
      case 1:  walk_prepared_t<SearchSmall128>(c, pol, guard); break;
      case 2:  walk_prepared_t<SearchSmall64>(c, pol, guard);  break;
      case 3:  walk_prepared_t<SearchSmall32>(c, pol, guard);  break;
      case 4:  walk_prepared_t<SearchFast128>(c, pol, guard);  break;
      case 5:  walk_prepared_t<SearchMid128>(c, pol, guard);   break;
      case 6:  walk_prepared_t<SearchBal64>(c, pol, guard);    break;
      case 7:  walk_prepared_t<SearchHigh64>(c, pol, guard);   break;
      case 8:  walk_prepared_t<SearchDeep32>(c, pol, guard);   break;
      case 9:  walk_prepared_t<SearchHigh32>(c, pol, guard);   break;
      case 10: walk_prepared_t<SearchUltra128>(c, pol, guard); break;
      case 11: walk_prepared_t<SearchUltra64>(c, pol, guard);  break;
      case 13: walk_prepared_t<SearchFast32>(c, pol, guard);   break;
      case 14: walk_prepared_t<SearchMid32>(c, pol, guard);    break;
      default: walk_prepared_t<SearchUltra32>(c, pol, guard);  break;
    }
  }

  template <class GuardT>
  bool build_graph_only(
      const FormatT &c, const I8 *rx,
      const U64 *known_mask, const U64 *known_bits,
      U8HalfGapPolicy pol, GuardT &guard,
      int sum_mag_hint = -1, bool reset_seen = true,
      bool skip_clean_shortcuts = false) noexcept {
    if (reset_seen) seen.reset();

    int sum_mag = sum_mag_hint;
    if (sum_mag < 0) {
      sum_mag = 0;
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int i = 0; i < c.n; ++i) sum_mag += abs_i(static_cast<int>(rx[i]));
    }

    const auto *cached = half_rate_map(c);
    if (!cached) map.init_puncture_only(c);
    const auto *positions = cached ? cached->at : map.at;

    if (!skip_clean_shortcuts && sum_mag >= 42 * c.n) {
      const bool strict_zero_err = (3 * c.k > 2 * c.n) || (guard.remaining_calls() <= 1);
      if (try_greedy_direct_u8(c, positions, rx, known_mask, known_bits, u_cand, seen, guard, strict_zero_err)) {
        return true;
      }
      if (guard.stop_stage()) return true;
      if (sum_mag >= 72 * c.n && guard.remaining_calls() >= 2) {
        auto &fs = activate_at<FanoScratch>(arena);
        if (try_fano_1963_fast(c, positions, rx, known_mask, known_bits, pol.scale, fs, seen, guard)) {
          return true;
        }
        if (guard.stop_stage()) return true;
      }
    }
    if (cached) copy_bytes_u8(map.at, cached->at, static_cast<size_t>(c.length()) * sizeof(PlaceOnWire));

    const int h         = 1 << (c.v - 1);
    const int rows      = c.rows();
    const bool use_wide = (h >= WideOps::width);

    if (!known_mask && rows >= c.v) {
      bool done = false;
      const bool link16 = (pol.max_nodes <= 511);
      if (use_wide) {
        if (link16) {
          done = (c.m <= 4) ? build_windowed_halfgap_t<WideOps, true,  true>(c, rx, pol, guard)
                            : build_windowed_halfgap_t<WideOps, false, true>(c, rx, pol, guard);
        } else {
          done = (c.m <= 4) ? build_windowed_halfgap_t<WideOps, true,  false>(c, rx, pol, guard)
                            : build_windowed_halfgap_t<WideOps, false, false>(c, rx, pol, guard);
        }
      } else {
        if (link16) {
          done = (c.m <= 4) ? build_windowed_halfgap_t<ScalarOps, true,  true>(c, rx, pol, guard)
                            : build_windowed_halfgap_t<ScalarOps, false, true>(c, rx, pol, guard);
        } else {
          done = (c.m <= 4) ? build_windowed_halfgap_t<ScalarOps, true,  false>(c, rx, pol, guard)
                            : build_windowed_halfgap_t<ScalarOps, false, false>(c, rx, pol, guard);
        }
      }
      if (done) return true;
      prepare_base_and_search(c, link16, pol.max_nodes);
      return false;
    }

    bool done = false;
    if (use_wide) {
      if (!known_mask) {
        done = (c.m <= 4) ? build_ckpt_t<WideOps, true,  true>(c, rx, nullptr, nullptr, pol, guard)
                          : build_ckpt_t<WideOps, true,  false>(c, rx, nullptr, nullptr, pol, guard);
      } else {
        done = (c.m <= 4) ? build_ckpt_t<WideOps, false, true>(c, rx, known_mask, known_bits, pol, guard)
                          : build_ckpt_t<WideOps, false, false>(c, rx, known_mask, known_bits, pol, guard);
      }
    } else {
      if (!known_mask) {
        done = (c.m <= 4) ? build_ckpt_t<ScalarOps, true,  true>(c, rx, nullptr, nullptr, pol, guard)
                          : build_ckpt_t<ScalarOps, true,  false>(c, rx, nullptr, nullptr, pol, guard);
      } else {
        done = (c.m <= 4) ? build_ckpt_t<ScalarOps, false, true>(c, rx, known_mask, known_bits, pol, guard)
                          : build_ckpt_t<ScalarOps, false, false>(c, rx, known_mask, known_bits, pol, guard);
      }
    }
    if (done) return true;
    prepare_base_and_search(c, pol.max_nodes <= 511, pol.max_nodes);
    return false;
  }

  template <class GuardT>
  BOBCAT_FEC_SCALAR_FN void decode_c1(
      const FormatT &c, const I8 *rx,
      const U64 *known_mask, const U64 *known_bits,
      U8HalfGapPolicy pol, GuardT &guard,
      int sum_mag_hint = -1, bool reset_seen = true) noexcept {
    if (build_graph_only(c, rx, known_mask, known_bits, pol, guard, sum_mag_hint, reset_seen)) {
      return;
    }
    walk_prepared(c, pol, guard, pol.max_nodes <= 511);
  }

  // Zero-Rebuild Single-Build `Escalate`:
  //   - Clean frames (`sum_mag >= 42*N`) exit in ~1.8 us via 1-pass `try_greedy_direct_u8` inside `build_graph_only`!
  //   - Noisy frames build ONE `Cap = 8,703` (`SearchDeep32`) graph in-place (`0` rebuilds!) and walk progressively
  //     through `uf_cap -> bal_cap -> deep_cap` (`0` duplicate trellis passes, `0` duplicate verify calls!).
  template <class GuardT>
  BOBCAT_FEC_SCALAR_FN int decode_escalate_full(
      const FormatT &c, const I8 *rx,
      const U64 *known_mask, const U64 *known_bits,
      uint16_t uf_cap, uint16_t bal_cap, uint16_t deep_cap,
      GuardT &guard, int sum_mag_hint = -1) noexcept {
    if (sum_mag_hint < 0) {
      sum_mag_hint = 0;
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int i = 0; i < c.n; ++i) sum_mag_hint += abs_i(static_cast<int>(rx[i]));
    }
    seen.reset();
    const auto deep_pol = policy_deep_nk(c.n, c.k);
    if (!guard.live_verifier) {
      decode_c1(c, rx, known_mask, known_bits, deep_pol, guard, sum_mag_hint, false);
      return 3;
    }
    const uint16_t first_hi = (uf_cap > 0u) ? uf_cap : ((bal_cap > 0u) ? bal_cap : deep_cap);
    guard.set_stage_cap(first_hi);
    if (build_graph_only(c, rx, known_mask, known_bits, deep_pol, guard, sum_mag_hint, false)) {
      return (first_hi == uf_cap && uf_cap < deep_cap) ? 0
           : (first_hi == bal_cap && bal_cap < deep_cap) ? 1 : 3;
    }
    if (uf_cap > guard.calls_used) {
      auto uf_walk = deep_pol;
      uf_walk.max_steps = 600;
      uf_walk.max_cands = static_cast<int16_t>(uf_cap);
      guard.set_stage_cap(uf_cap);
      walk_prepared(c, uf_walk, guard, false);
      if (guard.stop_all() || guard.calls_used >= deep_cap) return 0;
    }
    if (bal_cap > guard.calls_used && !guard.stop_all()) {
      auto bal_walk = deep_pol;
      bal_walk.max_steps = 2600;
      bal_walk.max_cands = static_cast<int16_t>(bal_cap);
      guard.set_stage_cap(bal_cap);
      walk_prepared(c, bal_walk, guard, false);
      if (guard.stop_all() || guard.calls_used >= deep_cap) return 1;
    }
    if (deep_cap > guard.calls_used && !guard.stop_all()) {
      auto deep_walk = deep_pol;
      deep_walk.max_steps = static_cast<int16_t>(mx_i(5400, deep_pol.max_steps - 2800));
      guard.set_stage_cap(deep_cap);
      walk_prepared(c, deep_walk, guard, false);
    }
    return 3;
  }
};
#endif // !defined(BOBCAT_SLIM_ZT)

struct GriewankSplitsU8 {
  U16 at[5][kMaxT + 1]{};
  consteval GriewankSplitsU8() {
    int cost[5][kMaxT + 1]{};
    for (int n = 1; n <= kMaxT; ++n) cost[1][n] = n * (n - 1) / 2;
    for (int d = 2; d <= 4; ++d) {
      int j = 1;
      for (int n = 2; n <= kMaxT; ++n) {
        auto f = [&](int i) { return cost[d][i] + i + cost[d - 1][n - i]; };
        while (j + 1 < n && f(j + 1) < f(j)) ++j;
        at[d][n]   = static_cast<U16>(j);
        cost[d][n] = f(j);
      }
    }
  }
};
inline constexpr GriewankSplitsU8 kSplitsU8{};

struct C2L1Policy {
  int radius;
  int max_nodes;
  int max_steps;
  int band;
  int scale;
};

static inline constexpr C2L1Policy policy_for_c2_ultra_nk(int /*n*/, int k) noexcept {
  const int steps = (k <= 448) ? 512 : ((512 * 448) / k);
  return {64, 255, steps, 8, 8};
}

static inline constexpr C2L1Policy policy_for_c2_nk(int /*n*/, int k) noexcept {
  const int steps = (k <= 448) ? 1400 : ((1400 * 448) / k);
  return {76, 511, steps, 8, 8};
}

template <class FormatT>
struct alignas(64) C2L1WorkspaceT {
  static constexpr int Cap      = 511; // 9-bit ID + 7-bit syndrome in `U16` (`0` syn6!)
  static constexpr int Depth    = 4;
  static constexpr int Lanes    = 64;  // Full B = 64 candidate recovery inside 32 KiB!
  static constexpr int MaxStack = 160;

  struct SeenCacheL1 {
    U64 words[8][kMaxW];
    int count = 0;
    void reset() noexcept { count = 0; }
    bool contains(const U64 *u, int nw) const noexcept {
      for (int i = 0; i < count; ++i) {
        if (words[i][0] != u[0]) continue;
        int w = 1;
        while (w < nw && words[i][w] == u[w]) ++w;
        if (w == nw) return true;
      }
      return false;
    }
    void insert(const U64 *u, int nw) noexcept {
      if (count >= 8) return;
      copy_u64_n_novec(words[count], u, nw);
      ++count;
    }
  };

  struct CompactObs2 {
    I8 sx, sy;
  };

  struct L1FastInput {
    const FormatT              &c;
    const TrellisMapT<FormatT> &map;
    const CompactObs2          *obs2;
    const I8                   *rx;
    const U64                  *known_mask;
    const U64                  *known_bits;
    int                         eff_scale;

    __attribute__((noinline)) void metric_into(StepMetric &z, int t) const noexcept {
      const int pin = forced_pin_at(c, t, known_mask, known_bits);
      if (obs2 != nullptr) {
        const int sx  = static_cast<int>(obs2[t].sx);
        const int sy  = static_cast<int>(obs2[t].sy);
        const int ux  = (sx < 0) ? -sx : sx;
        const int uy  = (sy < 0) ? -sy : sy;
        const int lx0 = (sx < 0) ? ux : 0;
        const int lx1 = ux - lx0;
        const int ly0 = (sy < 0) ? uy : 0;
        const int ly1 = uy - ly0;
        const U32 p0123 = static_cast<U32>(lx0 + ly0) |
                          (static_cast<U32>(lx1 + ly0) << 8u) |
                          (static_cast<U32>(lx0 + ly1) << 16u) |
                          (static_cast<U32>(lx1 + ly1) << 24u);
        BOBCAT_FEC_NOVEC_LOOP
        for (int k = 0; k < 16; k += 4) {
          copy_bytes_u8(z.w[0] + k, &p0123, 4u);
        }
        z.total = static_cast<U8>(ux + uy);
        z.pin   = static_cast<I8>(pin);
        return;
      }
      build_step_metric_into(z, c, map.at[t], rx, eff_scale, pin, 120);
    }
  };

  struct alignas(64) BuildL1 {
    alignas(64) U8  beta[2][kMaxS];
    alignas(64) U8  alpha_cur[kMaxS];
    alignas(64) U8  saved[Depth - 1][kMaxS];
    alignas(64) U16 paths[2][kMaxS];
    alignas(64) U64 fork_mask[kMaxS / 64];
    alignas(64) U64 win_mask[kMaxS / 64];
    StepMetric      cur_sm;
    struct Span { int lo, hi; Level value; };
    Span            stack[Depth];
    int             fold_hist[16];
    Level           cost;
    int             optimum, n, cap, limit, folds;

    template <class Ops, bool UnpinnedFast, bool MLe4>
    __attribute__((noinline)) Level backward_ckpt_tick_l1(
        int t, int s, int h, const U8 *pattern, const StepMetric &m,
        Level prev, int gate, int origin, U16 col_sh9, Event48 *ev_out) noexcept {
      static constexpr unsigned kIdMask = 511u;
      U8       *src_mut = beta[(t + 1) & 1];
      U8       *dst     = beta[t & 1];
      const int fwords  = (s + 63) >> 6;
      const bool do_fk  = (gate >= 0) && (n < cap);

      if (do_fk) {
        zero_bytes_u8(fork_mask, static_cast<size_t>(fwords) * sizeof(U64));
      }

      const auto inf   = Ops::splat(255);
      const auto low   = Ops::splat(prev.least);
      const auto total = Ops::splat(m.total);
      auto best        = inf;

      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < h; j += Ops::width) {
        const auto a = Ops::minus(Ops::load(src_mut + 2 * j),              low);
        const auto b = Ops::minus(Ops::load(src_mut + 2 * j + Ops::width), low);
        typename Ops::W e0, e1;
        Ops::deinterleave(a, b, e0, e1);
        const auto q0 = MLe4 ? Ops::cost4(m, Ops::load(pattern + j))
                             : Ops::cost(m,  Ops::load(pattern + j));
        const auto r0 = Ops::minus(total, q0);

        const auto z0   = UnpinnedFast ? Ops::add(e0, q0) : ((m.pin == 1) ? inf : Ops::add(e0, q0));
        const auto o0   = UnpinnedFast ? Ops::add(e1, r0) : ((m.pin == 0) ? inf : Ops::add(e1, r0));
        const auto v0   = Ops::least(z0, o0);
        const auto oth0 = Ops::most(z0, o0);
        const U64  w0   = Ops::win(z0, o0);
        best = Ops::least(best, v0);
        Ops::store(dst + j, v0);
        Ops::store_mask(win_mask, j, w0);
        if (do_fk) {
          const auto jnt0 = UnpinnedFast ? Ops::add(Ops::load(alpha_cur + j), oth0)
                                         : Ops::arc(Ops::load(alpha_cur + j), oth0);
          Ops::store_mask(fork_mask, j, Ops::forks(jnt0, gate));
        }

        const auto z1   = UnpinnedFast ? Ops::add(e0, r0) : ((m.pin == 1) ? inf : Ops::add(e0, r0));
        const auto o1   = UnpinnedFast ? Ops::add(e1, q0) : ((m.pin == 0) ? inf : Ops::add(e1, q0));
        const auto v1   = Ops::least(z1, o1);
        const auto oth1 = Ops::most(z1, o1);
        const U64  w1   = Ops::win(z1, o1);
        best = Ops::least(best, v1);
        Ops::store(dst + h + j, v1);
        Ops::store_mask(win_mask, h + j, w1);
        if (do_fk) {
          const auto jnt1 = UnpinnedFast ? Ops::add(Ops::load(alpha_cur + h + j), oth1)
                                         : Ops::arc(Ops::load(alpha_cur + h + j), oth1);
          Ops::store_mask(fork_mask, h + j, Ops::forks(jnt1, gate));
          Ops::interleave(src_mut + 2 * j, oth0, oth1);
        }
      }

      const U8 best_u8 = Ops::reduce(best);

      U16       *p_dst = paths[t & 1];
      const U16 *p_src = paths[(t + 1) & 1];
      BOBCAT_FEC_NOVEC_LOOP
      for (int j = 0; j < h; j += Ops::width) {
        const U64 w0 = win_mask[j >> 6] >> static_cast<unsigned>(j & 63);
        const U64 w1 = win_mask[(h + j) >> 6] >> static_cast<unsigned>((h + j) & 63);
        Ops::link16_pair(p_dst + j, p_dst + h + j, p_src + 2 * j, w0, w1, col_sh9);
      }

      if (do_fk) {
        for (int w = 0; w < fwords && n < cap; ++w) {
          U64 fm = fork_mask[w];
          while (fm != 0ULL && n < cap) {
            const int bit_i = ctz64_u8(fm);
            fm &= fm - 1ULL;
            const int pos = (w << 6) + bit_i;
            if (pos >= s) break;
            const bool pick1  = ((win_mask[w] >> bit_i) & 1ULL) != 0ULL;
            const int  p_off  = 2 * (pos & (h - 1));
            const unsigned a  = paths[(t + 1) & 1][p_off];
            const unsigned b  = paths[(t + 1) & 1][p_off + 1] ^ col_sh9;
            const unsigned normal = pick1 ? b : a;
            const unsigned alt    = pick1 ? a : b;
            const int lo_v = static_cast<int>(dst[pos]);
            const int hi_v = static_cast<int>(src_mut[p_off + (pos >= h ? 1 : 0)]);
            const int a_v  = static_cast<int>(alpha_cur[pos]);
            const int jnt  = UnpinnedFast
                                 ? mn_i(254, a_v + hi_v)
                                 : ((mx_i(a_v, hi_v) == 255) ? 255 : mn_i(254, a_v + hi_v));
            const int dif7 = static_cast<int>((normal ^ alt) >> 9u) & 127;
            const int sc4  = mn_i(15, mx_i(0, jnt - origin) >> 3);
            const int del7 = mn_i(127, hi_v - lo_v);
            ev_out[++n] = Event48::make(
                static_cast<U16>(normal & kIdMask),
                static_cast<U16>(alt & kIdMask),
                t, sc4, del7, dif7);
            paths[t & 1][pos] = static_cast<U16>((normal & ~kIdMask) | static_cast<unsigned>(n));
          }
        }
      }

      return {prev.offset + prev.least, best_u8};
    }

    template <class Ops, bool Unp, bool M4>
    Level advance(int states, const L1FastInput &in, int d, int target_hi) noexcept {
      const Span p    = stack[d];
      const int steps = target_hi - p.lo;
      U8 *buf_a       = alpha_cur;
      U8 *buf_b       = beta[(p.hi & 1) ^ 1];
      U8 *start_buf   = (steps & 1) ? buf_b : buf_a;
      if (d == 0) init_alpha(start_buf, states);
      else        copy_bytes_u8(start_buf, saved[d - 1], static_cast<size_t>(states));
      Level lv = p.value;
      U8 *cur  = start_buf;
      U8 *nxt  = (cur == buf_a) ? buf_b : buf_a;
      for (int t = p.lo; t < target_hi; ++t) {
        in.metric_into(cur_sm, t);
        if (Unp && t >= in.c.v) {
          lv = forward_step<Ops, false, true,  M4>(states, in.map.pattern, cur_sm, cur, nxt, lv);
        } else {
          lv = forward_step<Ops, false, false, M4>(states, in.map.pattern, cur_sm, cur, nxt, lv);
        }
        U8 *tmp = cur; cur = nxt; nxt = tmp;
      }
      return lv;
    }

    void compact(Event48 *e, int t, int states) noexcept {
      static constexpr unsigned kIdMask = 511u;
      zero_bytes_u8(fold_hist, sizeof(fold_hist));
      for (int i = 1; i <= n; ++i) ++fold_hist[e[i].score()];
      int left = cap / 2, threshold = 0;
      while (threshold < 16 && fold_hist[threshold] <= left) left -= fold_hist[threshold++];
      U16 *remap = reinterpret_cast<U16 *>(alpha_cur);
      int write = 0;
      remap[0] = 0;
      for (int i = 1; i <= n; ++i) {
        Event48 a = e[i];
        const U16 nw = remap[a.win_id()];
        const U16 nl = remap[a.lose_id()];
        a.retarget(nw, nl);
        if (a.score() < threshold) {
          e[++write] = a;
          remap[i] = static_cast<U16>(write);
        } else {
          remap[i] = nw;
        }
      }
      BOBCAT_FEC_NOVEC_LOOP
      for (int i = 0; i < states; ++i) {
        const U16 p = paths[t & 1][i];
        paths[t & 1][i] = static_cast<U16>((p & ~kIdMask) | remap[p & kIdMask]);
      }
      n = write;
      if (threshold < 15) limit = mn_i(limit, 8 * threshold - 1);
      ++folds;
    }

    template <class Ops, bool Unp, bool M4>
    void construct(const L1FastInput &in, const C2L1Policy &pol, EventGraph48<Cap> &g) noexcept {
      const int s    = 1 << in.c.v;
      const int len  = in.c.length();
      const int rows = in.c.rows();
      zero_bytes_u8(beta[len & 1], static_cast<size_t>(s));
      zero_bytes_u8(paths[rows & 1], static_cast<size_t>(s) * sizeof(U16));
      cost  = {};
      n     = 0;
      folds = 0;
      cap   = mn_i(Cap, pol.max_nodes);
      limit = pol.radius;
      for (int t = len - 1; t >= rows; --t) {
        in.metric_into(cur_sm, t);
        cost = fused_backward_ignore<Ops, M4>(s, in.map.pattern, cur_sm, beta[(t + 1) & 1], beta[t & 1], cost);
      }

      stack[0] = {0, rows, {}};
      for (int d = 0; d >= 0;) {
        Span &p = stack[d];
        if (p.lo + 1 < p.hi && d + 1 < Depth) {
          const int mid = p.lo + kSplitsU8.at[Depth - d][p.hi - p.lo];
          const Level f = advance<Ops, Unp, M4>(s, in, d, mid);
          copy_bytes_u8(saved[d], alpha_cur, static_cast<size_t>(s));
          stack[d + 1] = {mid, p.hi, f};
          p.hi = mid;
          ++d;
        } else {
          const int t   = p.hi - 1;
          const Level f = advance<Ops, Unp, M4>(s, in, d, t);
          in.metric_into(cur_sm, t);
          if (t + 1 == rows) {
            const Level l = fused_backward_ignore<Ops, M4>(
                s, in.map.pattern, cur_sm, beta[(t + 1) & 1], beta[t & 1], cost);
            int best = 512;
            BOBCAT_FEC_NOVEC_LOOP
            for (int j = 0; j < s; ++j) best = mn_i(best, static_cast<int>(alpha_cur[j]) + beta[t & 1][j]);
            optimum = best + f.offset + l.offset;
          }
          int eff_lim = limit;
          if (n >= ((cap * 3) >> 2)) eff_lim = mn_i(limit, (limit * 5) >> 3);
          const int base    = optimum - f.offset - cost.offset - cost.least;
          const int gate    = (cur_sm.pin < 0 && eff_lim >= 0) ? mn_i(253, base + eff_lim) : -1;
          const U16 col_sh9 = static_cast<U16>(static_cast<unsigned>(in.map.at[t].col) << 9u);
          if (Unp && t >= in.c.v) {
            cost = backward_ckpt_tick_l1<Ops, true,  M4>(
                t, s, s >> 1, in.map.pattern, cur_sm, cost, gate, base, col_sh9, g.e);
          } else {
            cost = backward_ckpt_tick_l1<Ops, false, M4>(
                t, s, s >> 1, in.map.pattern, cur_sm, cost, gate, base, col_sh9, g.e);
          }
          if (n * 16 >= 15 * cap && folds < 3 && t > 0) compact(g.e, t, s);
          if (--p.hi == p.lo) --d;
        }
      }
      g.n        = n;
      g.root     = static_cast<int>(paths[0][0] & 511u);
      g.syndrome = static_cast<int>((paths[0][0] >> 9u) & 127u);
    }
  };

  // With up to eight candidates each row of toggle bits needs one byte,
  // freeing space for a fourth checkpoint and a wider traceback window.
  template <class Plane>
  struct alignas(64) TraceL1 {
    static constexpr int Window  = (sizeof(Plane) == 1) ? 29 : 12;
    static constexpr int Anchors = (sizeof(Plane) == 1) ? 4  : 3;
    U8         beta[2][kMaxS];
    U8         saved[Anchors][kMaxS];
    U64        choice[Window][kMaxS / 64];
    StepMetric cur_sm;
    Level      cost[Anchors];
    U16        state[Lanes];

    template <class Ops, bool Unp, bool M4>
    void recover(const L1FastInput &in, Plane *toggle, int count) noexcept {
      const int k_len  = in.c.k;
      const int end    = in.c.length();
      const int s      = 1 << in.c.v;
      const int blocks = (k_len + Window - 1) / Window;
      const int span   = ((blocks + Anchors - 1) / Anchors) * Window;
      const int groups = (k_len + span - 1) / span;

      zero_bytes_u8(beta[end & 1], static_cast<size_t>(s));
      zero_bytes_u8(state, sizeof(state));
      Level lv{};
      int t = end;
      for (int g = groups - 1; g >= 0; --g) {
        const int hi = mn_i(k_len, (g + 1) * span);
        while (t > hi) {
          --t;
          in.metric_into(cur_sm, t);
          lv = fused_backward_ignore<Ops, M4>(s, in.map.pattern, cur_sm, beta[(t + 1) & 1], beta[t & 1], lv);
        }
        cost[g] = lv;
        copy_bytes_u8(saved[g], beta[t & 1], static_cast<size_t>(s));
      }
      for (int lo = 0; lo < k_len; lo += Window) {
        const int b   = lo / span;
        const int hi  = mn_i(k_len, lo + Window);
        const int top = mn_i(k_len, (b + 1) * span);
        lv = cost[b];
        copy_bytes_u8(beta[top & 1], saved[b], static_cast<size_t>(s));
        for (int j = top - 1; j >= hi; --j) {
          in.metric_into(cur_sm, j);
          lv = fused_backward_ignore<Ops, M4>(s, in.map.pattern, cur_sm, beta[(j + 1) & 1], beta[j & 1], lv);
        }
        for (int j = hi - 1; j >= lo; --j) {
          MarkVisitor mark{choice[j - lo]};
          in.metric_into(cur_sm, j);
          if (Unp) lv = backward_visit_step<Ops, MarkVisitor, true,  M4>(s, in.map.pattern, cur_sm, beta[(j + 1) & 1], beta[j & 1], lv, mark);
          else     lv = backward_visit_step<Ops, MarkVisitor, false, M4>(s, in.map.pattern, cur_sm, beta[(j + 1) & 1], beta[j & 1], lv, mark);
        }
        for (int i = lo; i < hi; ++i) {
          const Plane tog = toggle[i];
          Plane out_mask  = Plane{0};
          BOBCAT_FEC_NOVEC_LOOP
          for (int lane = 0; lane < count; ++lane) {
            int st = state[lane];
            const int d = static_cast<int>(test_bit(choice[i - lo], st)) ^
                          static_cast<int>((tog >> lane) & Plane{1});
            if (d) out_mask = static_cast<Plane>(out_mask | (Plane{1} << lane));
            state[lane] = static_cast<U16>(((st << 1) | d) & (s - 1));
          }
          toggle[i] = out_mask;
        }
      }
    }
  };

  template <class Plane>
  struct CandidatesL1 {
    Plane toggle[kMaxK];
    U64   u_cand[16];
    union {
      GraphSearch48<Cap, 16, MaxStack> search;
      TraceL1<Plane>                   trace;
    };
  };

  TrellisMapT<FormatT> map;         // 4,736 B
  CompactObs2          obs2[kMaxT]; // 1,828 B (`1,828 B` saved inside 32 KiB!)
  EventGraph48<Cap>    graph;       // 3,084 B
  SeenCacheL1          seen;        //   456 B
  union {
    FanoScratch        fano;        // 20,104 B (`0` stack arrays!)
    BuildL1            build;       // 21,184 B
    CandidatesL1<U64>  candidates;  // 20,736 B
    CandidatesL1<U8>   narrow;
  };

  C2L1WorkspaceT() noexcept {}

  template <class GuardT>
  BOBCAT_FEC_SCALAR_FN void decode_c2(
      const FormatT &c, const I8 *rx,
      const U64 *known_mask, const U64 *known_bits,
      const C2L1Policy &pol, GuardT &guard,
      int sum_mag_hint = -1, bool reset_seen = true) noexcept {
    if (reset_seen) seen.reset();

    int sum_mag = sum_mag_hint;
    if (sum_mag < 0) {
      sum_mag = 0;
#if BOBCAT_FEC_TU_ISA == 0 && defined(__clang__)
      #pragma clang loop vectorize(disable)
#endif
      for (int i = 0; i < c.n; ++i) sum_mag += abs_i(static_cast<int>(rx[i]));
    }

    const auto *cached = half_rate_map(c);
    if (!cached) map.init_puncture_only(c);
    const auto *positions = cached ? cached->at : map.at;

    if (sum_mag >= 42 * c.n) {
      auto &fs = activate(fano);
      const bool strict_zero_err = (3 * c.k > 2 * c.n) || (guard.remaining_calls() <= 1);
      if (try_greedy_direct_u8(c, positions, rx, known_mask, known_bits, fs.u_cand, seen, guard, strict_zero_err)) {
        return;
      }
      if (guard.stop_stage()) return;
      if (sum_mag >= 72 * c.n && guard.remaining_calls() >= 2) {
        if (try_fano_1963_fast(c, positions, rx, known_mask, known_bits, pol.scale, fs, seen, guard, 120)) {
          return;
        }
        if (guard.stop_stage()) return;
      }
    }
    if (cached) copy_bytes_u8(map.at, cached->at, static_cast<size_t>(c.length()) * sizeof(PlaceOnWire));

    map.init_pattern_and_cols(c);

    const bool is_m2 = (c.m == 2);
    if (is_m2) {
      const int len = c.length();
      BOBCAT_FEC_NOVEC_LOOP
      for (int t = 0; t < len; ++t) {
        const PlaceOnWire a = map.at[t];
        int j = static_cast<int>(a.wire0);
        const int k0 = (a.omitted & 1u) ? 0 : 1;
        const int k1 = (a.omitted & 2u) ? 0 : 1;
        const int x  = k0 ? static_cast<int>(rx[j]) : 0;
        if (k0) { j += c.stride_s; if (j >= c.n) j -= c.n; }
        const int y  = k1 ? static_cast<int>(rx[j]) : 0;
        const int u  = mn_i(60, (abs_i(x) * pol.scale + 4) >> 3);
        const int v  = mn_i(60, (abs_i(y) * pol.scale + 4) >> 3);
        obs2[t] = {
            static_cast<I8>((x < 0) ? -u : u),
            static_cast<I8>((y < 0) ? -v : v)
        };
      }
    }

    const L1FastInput in{c, map, is_m2 ? obs2 : nullptr, rx, known_mask, known_bits, pol.scale};
    const bool use_wide = ((1 << (c.v - 1)) >= WideOps::width);

    {
      auto &b = activate(build);
      if (use_wide) {
        if (!known_mask) {
          if (c.m <= 4) b.template construct<WideOps, true,  true>(in, pol, graph);
          else          b.template construct<WideOps, true,  false>(in, pol, graph);
        } else {
          if (c.m <= 4) b.template construct<WideOps, false, true>(in, pol, graph);
          else          b.template construct<WideOps, false, false>(in, pol, graph);
        }
      } else {
        if (!known_mask) {
          if (c.m <= 4) b.template construct<ScalarOps, true,  true>(in, pol, graph);
          else          b.template construct<ScalarOps, true,  false>(in, pol, graph);
        } else {
          if (c.m <= 4) b.template construct<ScalarOps, false, true>(in, pol, graph);
          else          b.template construct<ScalarOps, false, false>(in, pol, graph);
        }
      }
    }

    const int rem_budget = guard.live_verifier
                               ? static_cast<int>(guard.stage_cap - guard.calls_used)
                               : 1;
    const int max_lanes = mn_i(Lanes, mx_i(0, rem_budget + seen.count));
    if (max_lanes <= 0) return;

    if (max_lanes <= 8) {
      walk_lanes(activate(narrow), in, pol, guard, max_lanes, use_wide, known_mask);
    } else {
      walk_lanes(activate(candidates), in, pol, guard, max_lanes, use_wide, known_mask);
    }
  }

  template <class Plane, class GuardT>
  BOBCAT_FEC_SCALAR_FN void walk_lanes(
      CandidatesL1<Plane> &cand, const L1FastInput &in,
      const C2L1Policy &pol, GuardT &guard, int max_lanes,
      bool use_wide, const U64 *known_mask) noexcept {
    const auto &c = in.c;
    zero_bytes_u8(cand.toggle, static_cast<size_t>(c.k) * sizeof(Plane));
    int count = 0;
    {
      auto &srch = activate(cand.search);
      srch.prepare(graph);
      srch.walk(graph, mn_i(125, pol.radius), pol.band, pol.max_steps, [&](const U16 *path, int depth) -> bool {
        for (int i = 0; i < depth && path[i] < c.k; ++i) {
          cand.toggle[path[i]] = static_cast<Plane>(cand.toggle[path[i]] | (Plane{1} << count));
        }
        return (++count >= max_lanes);
      });
    }
    if (count == 0) return;

    auto &tr = activate(cand.trace);
    if (use_wide) {
      if (!known_mask) {
        if (c.m <= 4) tr.template recover<WideOps, true,  true>(in, cand.toggle, count);
        else          tr.template recover<WideOps, true,  false>(in, cand.toggle, count);
      } else {
        if (c.m <= 4) tr.template recover<WideOps, false, true>(in, cand.toggle, count);
        else          tr.template recover<WideOps, false, false>(in, cand.toggle, count);
      }
    } else {
      if (!known_mask) {
        if (c.m <= 4) tr.template recover<ScalarOps, true,  true>(in, cand.toggle, count);
        else          tr.template recover<ScalarOps, true,  false>(in, cand.toggle, count);
      } else {
        if (c.m <= 4) tr.template recover<ScalarOps, false, true>(in, cand.toggle, count);
        else          tr.template recover<ScalarOps, false, false>(in, cand.toggle, count);
      }
    }

    const int nw = words_for_bits_u8(c.k);
    for (int lane = 0; lane < count && !guard.stop_stage(); ++lane) {
      zero_bytes_u8(cand.u_cand, static_cast<size_t>(nw) * sizeof(U64));
      for (int i = 0; i < c.k; ++i) {
        if ((cand.toggle[i] >> lane) & Plane{1}) cand.u_cand[i >> 6] |= bit64(i);
      }
      if (seen.contains(cand.u_cand, nw)) continue;
      seen.insert(cand.u_cand, nw);
      if (guard.submit_candidate(cand.u_cand, c.k)) return;
    }
  }
};

#include "fec_fixed_1024.inl"

#undef BOBCAT_FAST_U8_STEP_ATTR
} // namespace fast_u8
