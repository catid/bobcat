/*
 * Bobcat (BOBCAT_1.0) — Stateless On-The-Fly Frozen-Wire Tight-Parity OSD + BMA Solver
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Included strictly inside `namespace { ... }` of each isolated ISA TU (`0` COMDATs!)
 * after `fec_simd.inl` and `BlockJudge` in `fec_tu_body.inl`.
 *
 * Statutory Prior-Art Lineage (`100% <= 31 Dec 2005`):
 *   - D. Chase, IEEE Trans. Inf. Theory, vol. IT-18, no. 1, pp. 170-182, Jan. 1972.
 *   - M. P. C. Fossorier & S. Lin, IEEE Trans. Inf. Theory, vol. 41, no. 5, pp. 1379-1396, Sept. 1995.
 *   - M. P. C. Fossorier, IEEE Trans. Inf. Theory, vol. 47, no. 3, pp. 1161-1170, Mar. 2001 (Multi-Basis OSD).
 *   - A. Valembois & M. Fossorier, IEEE Trans. Inf. Theory, vol. 50, no. 5, pp. 796-810, May 2004 (Box-and-Match).
 */

namespace frozen_osd_impl {

// Closed-form 2D (n, p = n - k) dispatch predicate for frozen-wire `BOBCAT_1.0` (`97 <= n <= 1,024`).
// Tuned empirically across n in [97..1024], p in [2..64] and all 5 modes (UF, FAST, BAL, DEEP, LOW_RAM_32K).
constexpr bool use_frozen_osd(int n, int k) noexcept {
    const int p = n - k;
    if (n < 97 || n > 1024 || k < 2 || p < 2 || p > 64) {
        return false;
    }
    if (wire::formula::wire_params(n, k).m != 2) {
        return false;
    }
    if (k > wire::kMaxCoreK) {
        // HighK regime (`k > 896`, baseline `v <= 8` zero-tail trellis):
        return p <= 34;
    }
    // Core ZT regime (`k <= 896`, baseline `v = 11` zero-tail trellis):
    return p <= 20;
}

struct alignas(64) FrozenGreedyScratch8K {
    U64 hard_y[16];       //   128 B
    U8  abs_y[1024];      // 1,024 B
    U16 w_main_g0[1036];  // 2,072 B: bits [10:0] = primary wire idx, bit 15 = 1 iff g0
    I16 w_extra[1036];    // 2,072 B: secondary wire idx (-1 if punctured)
    U64 u_cand[16];       //   128 B
};
static_assert(sizeof(FrozenGreedyScratch8K) <= kFecScratchGreedyBytes,
              "FrozenGreedyScratch8K must fit inside 8,192 B BOBCAT_FLAG_GREEDY_ONLY scratch");

struct alignas(64) FrozenOsdWorkspace24K {
    static constexpr int kMaxMrb = 256;
    static constexpr int kMaxTop = 64;

    struct CandRef {
        U64 y_hash;
        U64 lrb_flips;
        I32 cost;
        U16 wire_flips[5];
        U8  basis_id;
        U8  n_flips;
    }; // 32 B * 64 = 2,048 B
    static_assert(sizeof(CandRef) == 32u, "CandRef must be exact 32 B");

    U64     h_col[1024];        // 8,192 B
    U64     hard_y[16];         //   128 B
    U8      abs_y[1024];        // 1,024 B
    U16     ord[1024];          // 2,048 B
    U16     w_main_g0[1036];    // 2,072 B
    I16     w_extra[1036];      // 2,072 B
    U64     info_syn[kMaxMrb];  // 2,048 B
    U16     mrb_wire[kMaxMrb];  //   512 B
    U8      mrb_mag[kMaxMrb];   //   256 B
    U16     basis_piv[5][64];   //   640 B
    U16     nib_wt[16][16];     //   512 B
    CandRef top[kMaxTop];       // 2,048 B
    int     n_top;
    I32     worst_cost;
};
static_assert(sizeof(FrozenOsdWorkspace24K) <= 23808u,
              "FrozenOsdWorkspace24K must fit inside 23,808 B S>=2 sub-block L1 slice");

struct alignas(64) FrozenOsdWorkspaceL1 : FrozenOsdWorkspace24K {
    static constexpr int kBoxBits = 9;
    static constexpr int kBoxes   = 1 << kBoxBits; // 512 boxes
    static constexpr int kPoolCap = 960;

    struct BmaEntry {
        U8  i;
        U8  j;      // 0xFFu for Order-1 right-half single
        U16 cost;
        I16 next;
    }; // 6 B * 960 = 5,760 B

    U16      byte_wt[8][256];   // 4,096 B
    I16      box_head[kBoxes];  // 1,024 B
    BmaEntry pool[kPoolCap];    // 5,760 B
};
static_assert(sizeof(FrozenOsdWorkspaceL1) <= kFecScratchL1Bytes,
              "FrozenOsdWorkspaceL1 must fit strictly inside 32,768 B L1 workspace");

// Fast 256-entry byte parity table (eliminates serial shift-XOR chains in O(k) deconvolution)
inline constexpr U8 kOsdPar8[256] = {
    0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0, 1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,
    1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1, 0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,
    1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1, 0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,
    0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0, 1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,
    1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1, 0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0,
    0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0, 1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,
    0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0, 1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1,
    1,0,0,1,0,1,1,0,0,1,1,0,1,0,0,1, 0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0
};

__attribute__((always_inline)) inline unsigned par16_lut(unsigned x) noexcept {
    return static_cast<unsigned>(kOsdPar8[x & 0xFFu] ^ kOsdPar8[(x >> 8u) & 0xFFu]);
}

__attribute__((always_inline)) inline void zero_u64_fast(U64 *dst, int count) noexcept {
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(dst));
#endif
    BOBCAT_FEC_NOVEC_LOOP
    for (int i = 0; i < count; ++i) {
        dst[i] = 0ULL;
#if defined(__GNUC__) || defined(__clang__)
        __asm__ volatile("" : : "r"(dst) : "memory");
#endif
    }
}

__attribute__((always_inline)) inline void zero_i32_fast(int *dst, int count) noexcept {
#if defined(__GNUC__) || defined(__clang__)
    __asm__("" : "+r"(dst));
#endif
    BOBCAT_FEC_NOVEC_LOOP
    for (int i = 0; i < count; ++i) {
        dst[i] = 0;
#if defined(__GNUC__) || defined(__clang__)
        __asm__ volatile("" : : "r"(dst) : "memory");
#endif
    }
}

// Portable SWAR popcount (`0` hardware popcnt instruction on `-mno-popcnt` x86 TUs)
__attribute__((always_inline)) inline int popcnt64_swar(U64 x) noexcept {
    x = x - ((x >> 1u) & 0x5555555555555555ULL);
    x = (x & 0x3333333333333333ULL) + ((x >> 2u) & 0x3333333333333333ULL);
    x = (x + (x >> 4u)) & 0x0F0F0F0F0F0F0F0FULL;
    return static_cast<int>((x * 0x0101010101010101ULL) >> 56u);
}

// 6-ISA Zero-Spill Channel LLR Extractor: packs `hard_y[16]`, fills `abs_y[0..n-1]`, returns `has_zero`!
__attribute__((noinline)) inline bool extract_hard_and_abs_simd(
    int n,
    const I8 *clean_rx,
    U64 hard_y[16],
    U8 *abs_y) noexcept {
    zero_bytes_novec(hard_y, 16u * sizeof(U64));
    bool any_zero = false;
    int j = 0;

#if BOBCAT_FEC_TU_ISA == 3
    const __m512i vz = _mm512_setzero_si512();
    for (; j + 64 <= n; j += 64) {
        const __m512i v   = _mm512_loadu_si512(clean_rx + j);
        const __m512i ab  = _mm512_abs_epi8(v);
        _mm512_storeu_si512(abs_y + j, ab);
        hard_y[j >> 6] = static_cast<U64>(_mm512_cmplt_epi8_mask(v, vz));
        if (_mm512_cmpeq_epi8_mask(v, vz) != 0ULL) any_zero = true;
    }
#elif BOBCAT_FEC_TU_ISA == 2
    const __m256i vz = _mm256_setzero_si256();
    for (; j + 32 <= n; j += 32) {
        const __m256i v  = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(clean_rx + j));
        const __m256i ab = _mm256_abs_epi8(v);
        _mm256_storeu_si256(reinterpret_cast<__m256i *>(abs_y + j), ab);
        const U32 sm = static_cast<U32>(_mm256_movemask_epi8(v));
        hard_y[j >> 6] |= (static_cast<U64>(sm) << (j & 32));
        if (_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, vz)) != 0) any_zero = true;
    }
#elif BOBCAT_FEC_TU_ISA == 1
    const __m128i vz = _mm_setzero_si128();
    for (; j + 16 <= n; j += 16) {
        const __m128i v  = _mm_loadu_si128(reinterpret_cast<const __m128i *>(clean_rx + j));
        const __m128i ab = _mm_abs_epi8(v);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(abs_y + j), ab);
        const U32 sm = static_cast<U32>(_mm_movemask_epi8(v)) & 0xFFFFu;
        hard_y[j >> 6] |= (static_cast<U64>(sm) << (j & 48));
        if (_mm_movemask_epi8(_mm_cmpeq_epi8(v, vz)) != 0) any_zero = true;
    }
#elif BOBCAT_FEC_TU_ISA == 4
    static constexpr U8 kWeights16[16] = {1,2,4,8,16,32,64,128,1,2,4,8,16,32,64,128};
    const uint8x16_t vw = vld1q_u8(kWeights16);
    const int8x16_t  vz = vdupq_n_s8(0);
    for (; j + 16 <= n; j += 16) {
        const int8x16_t  v   = vld1q_s8(clean_rx + j);
        const uint8x16_t neg = vcltq_s8(v, vz);
        const uint8x16_t pos = vreinterpretq_u8_s8(v);
        const uint8x16_t ab  = vbslq_u8(neg, vreinterpretq_u8_s8(vnegq_s8(v)), pos);
        vst1q_u8(abs_y + j, ab);
        const uint8x16_t mw = vandq_u8(neg, vw);
        const U32 sm = static_cast<U32>(vaddlv_u8(vget_low_u8(mw))) |
                       (static_cast<U32>(vaddlv_u8(vget_high_u8(mw))) << 8u);
        hard_y[j >> 6] |= (static_cast<U64>(sm) << (j & 48));
        if (vminvq_u8(ab) == 0u) any_zero = true;
    }
#elif BOBCAT_FEC_TU_ISA == 5
    const v128_t vz = wasm_i8x16_splat(0);
    for (; j + 16 <= n; j += 16) {
        const v128_t v  = wasm_v128_load(clean_rx + j);
        const v128_t ab = wasm_i8x16_abs(v);
        wasm_v128_store(abs_y + j, ab);
        const U32 sm = static_cast<U32>(wasm_i8x16_bitmask(v)) & 0xFFFFu;
        hard_y[j >> 6] |= (static_cast<U64>(sm) << (j & 48));
        if (wasm_i8x16_bitmask(wasm_i8x16_eq(v, vz)) != 0) any_zero = true;
    }
#endif

    BOBCAT_FEC_NOVEC_LOOP
    for (; j < n; ++j) {
        const int v = static_cast<int>(clean_rx[j]);
        if (v == 0) any_zero = true;
        if (v < 0) hard_y[j >> 6] |= (U64(1) << (j & 63));
        if (abs_y != nullptr) abs_y[j] = static_cast<U8>(v < 0 ? -v : v);
    }
    return any_zero;
}

// Division-free O(T) wire-map builder (eliminates up to 2,040 64-bit `% n` divisions per frame!)
BOBCAT_FEC_SCALAR_FN inline void build_tick_wire_map(
    const wire::Format &c,
    U16 *w_main_g0,
    I16 *w_extra) noexcept {
    const int n  = c.n;
    const int st = c.stride_s;
    int w_cur    = 0;
    auto next_wire = [&]() noexcept -> int {
        const int w = w_cur;
        w_cur += st;
        if (w_cur >= n) w_cur -= n;
        return w;
    };
    c.puncture_masks([&](int i, int /*j*/, unsigned mask) noexcept {
        if (mask == 0u) {
            w_extra[i]   = static_cast<I16>(next_wire());
            w_main_g0[i] = static_cast<U16>(next_wire()); // g1 (bit 15 = 0)
        } else if (mask == 1u) {
            w_extra[i]   = -1;
            w_main_g0[i] = static_cast<U16>(next_wire()); // leg 0 dropped -> g1
        } else {
            w_extra[i]   = -1;
            w_main_g0[i] = static_cast<U16>(next_wire() | 0x8000); // leg 1 dropped -> g0
        }
    });
}

// O(T) unit-lower-triangular deconvolution + full zero-error verification (~0.25 us)
BOBCAT_FEC_SCALAR_FN inline bool deconvolve_and_check_all(
    const wire::Format &c,
    const U16 *w_main_g0,
    const I16 *w_extra,
    const U64 hard_y[16],
    U64 u_out[16]) noexcept {
    const int k          = c.k;
    const int r          = c.r;
    const int rows       = c.rows();
    const int len        = c.length();
    const int nw         = (k + 63) >> 6;
    const unsigned g0    = c.g.g[0];
    const unsigned g1    = c.g.g[1];
    const unsigned poly  = c.polynomial();
    const unsigned r_msk = (r > 0) ? ((1u << r) - 1u) : 0u;
    const unsigned v_msk = (1u << c.v) - 1u;

    zero_u64_fast(u_out, nw);
    unsigned st  = 0u;
    unsigned crc = 0u;

    for (int i = 0; i < len; ++i) {
        const U16 mg      = w_main_g0[i];
        const int wm      = static_cast<int>(mg & 0x7FFu);
        const unsigned gm = (mg & 0x8000u) ? g0 : g1;
        const unsigned ym = static_cast<unsigned>((hard_y[wm >> 6] >> (wm & 63)) & 1ULL);
        const unsigned fb = par16_lut((st << 1u) & gm);
        const unsigned bi = ym ^ fb;
        const unsigned full_st = (st << 1u) | bi;

        if (w_extra[i] >= 0) {
            const int we = static_cast<int>(w_extra[i]);
            const unsigned ye = static_cast<unsigned>((hard_y[we >> 6] >> (we & 63)) & 1ULL);
            if (ye != par16_lut(full_st & g0)) return false;
        }
        if (i < k) {
            u_out[i >> 6] |= (static_cast<U64>(bi) << (i & 63));
            if (r > 0) {
                const unsigned top = ((crc >> (r - 1)) ^ bi) & 1u;
                crc = ((crc << 1u) ^ (poly * top)) & r_msk;
            }
        } else if (i < rows) {
            const unsigned exp_c = (crc >> (rows - 1 - i)) & 1u;
            if (bi != exp_c) return false;
        } else {
            if (bi != 0u) return false;
        }
        st = full_st & v_msk;
    }
    return true;
}

// Word-batched O(k) message-prefix deconvolution for valid OSD codeword `y_cand` (~0.22 us at k=1008)
BOBCAT_FEC_SCALAR_FN inline void deconvolve_message_only(
    const wire::Format &c,
    const U16 *w_main_g0,
    const U64 y_cand[16],
    U64 u_out[16]) noexcept {
    const int k          = c.k;
    const int nw         = (k + 63) >> 6;
    const unsigned g0    = c.g.g[0];
    const unsigned g1    = c.g.g[1];
    const unsigned v_msk = (1u << c.v) - 1u;

    unsigned st = 0u;
    int i = 0;
    for (int w = 0; w < nw; ++w) {
        const int lim = mn(64, k - i);
        U64 acc = 0ULL;
        for (int b = 0; b < lim; ++b, ++i) {
            const U16 mg      = w_main_g0[i];
            const int wm      = static_cast<int>(mg & 0x7FFu);
            const unsigned gm = (mg & 0x8000u) ? g0 : g1;
            const unsigned ym = static_cast<unsigned>((y_cand[wm >> 6] >> (wm & 63)) & 1ULL);
            const unsigned bi = ym ^ par16_lut((st << 1u) & gm);
            acc |= (static_cast<U64>(bi) << b);
            st = ((st << 1u) | bi) & v_msk;
        }
        u_out[w] = acc;
    }
}

// O(T * v) 64-bit bit-parallel backward adjoint synthesis of exact `p_eff x n` parity-check matrix (~0.45 us)
BOBCAT_FEC_SCALAR_FN inline int synthesize_parity_matrix_u64(
    const wire::Format &c,
    const U16 *w_main_g0,
    const I16 *w_extra,
    const U64 *mask_use,
    const U64 *bits_use,
    U64 *h_col,
    U64 &target_syn_out) noexcept {
    const int n          = c.n;
    const int k          = c.k;
    const int p          = n - k;
    const int r          = c.r;
    const int v          = c.v;
    const int rows       = c.rows();
    const int len        = c.length();
    const unsigned g0    = c.g.g[0];
    const unsigned g1    = c.g.g[1];
    const unsigned poly  = c.polynomial();

    zero_u64_fast(h_col, n);
    U64 eq_ring[16];
    zero_u64_fast(eq_ring, 16);

    unsigned crc_col = (r > 0) ? 1u : 0u;
    int extra_idx    = (n - len) - 1;
    int pin_eq       = p;
    U64 target_syn   = 0ULL;

    for (int i = len - 1; i >= 0; --i) {
        U64 eq = eq_ring[i & 15];
        eq_ring[i & 15] = 0ULL;

        if (w_extra[i] >= 0) {
            const U64 ebit = U64(1) << (r + v + extra_idx);
            --extra_idx;
            h_col[w_extra[i]] ^= ebit;
            eq ^= ebit;
            for (int d = 1; d <= v && d <= i; ++d) {
                if ((g0 >> d) & 1u) eq_ring[(i - d) & 15] ^= ebit;
            }
        }
        if (i >= rows) {
            eq ^= (U64(1) << (r + (i - rows)));
        } else if (r > 0) {
            eq ^= static_cast<U64>(crc_col);
            crc_col <<= 1u;
            if (crc_col >> r) crc_col ^= poly;
        }
        if (i < k && mask_use != nullptr && test(mask_use, i)) {
            if (pin_eq < 64) {
                const U64 pbit = U64(1) << pin_eq;
                if (bits_use != nullptr && test(bits_use, i)) target_syn ^= pbit;
                eq ^= pbit;
                ++pin_eq;
            }
        }
        if (eq != 0ULL) {
            const U16 mg      = w_main_g0[i];
            const int wm      = static_cast<int>(mg & 0x7FFu);
            const unsigned gm = (mg & 0x8000u) ? g0 : g1;
            h_col[wm] ^= eq;
            for (int d = 1; d <= v && d <= i; ++d) {
                if ((gm >> d) & 1u) eq_ring[(i - d) & 15] ^= eq;
            }
        }
    }

    target_syn_out = target_syn;
    return pin_eq; // p_eff in [p .. 64]
}

#if defined(__aarch64__)
#define BOBCAT_OSD_ARM64_NOVEC BOBCAT_FEC_NOVEC_LOOP
#else
#define BOBCAT_OSD_ARM64_NOVEC
#endif

__attribute__((always_inline)) inline int mov_i32_scalar(int v) noexcept {
#if defined(__aarch64__) && defined(__clang__)
    __asm__("" : "+r"(v));
#endif
    return v;
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) inline bool try_solve_frozen_osd_block(
    const wire::Format &c,
    const SingleBlockDecodeReq &req,
    const I8 *clean_rx,
    const U64 *mask_use,
    const U64 *bits_use,
    BlockJudge &judge) noexcept {
    const int n = c.n;
    const int k = c.k;
    const int p = n - k;
    if (c.m != 2 || p < 2 || p > 64) return false;

    // Count pinned message bits: if `p + p_known > 64`, fall back cleanly to trellis solver
    int p_known = 0;
    if (mask_use != nullptr) {
        const int kw = (k + 63) >> 6;
        for (int w = 0; w < kw; ++w) {
            const U64 mw = (w + 1 == kw) ? (mask_use[w] & low(k)) : mask_use[w];
            p_known += popcnt64_swar(mw);
        }
        if (p + p_known > 64) return false;
    }

    // 1. BOBCAT_FLAG_GREEDY_ONLY (`8 KiB` scratch ceiling)
    if (req.greedy_only) {
        if (req.scratch_bytes < sizeof(FrozenGreedyScratch8K)) return false;
        auto &gws = create<FrozenGreedyScratch8K>(req.scratch);
        build_tick_wire_map(c, gws.w_main_g0, gws.w_extra);
        const bool has_zero = extract_hard_and_abs_simd(n, clean_rx, gws.hard_y, gws.abs_y);
        if ((!has_zero || req.allow_greedy_fano) &&
            deconvolve_and_check_all(c, gws.w_main_g0, gws.w_extra, gws.hard_y, gws.u_cand)) {
            if (judge.pins_ok(gws.u_cand) && judge.open(BOBCAT_EFFORT_ULTRA_FAST, 1)) {
                judge.verify_candidate(gws.u_cand, nullptr);
            }
        }
        return true;
    }

    if (req.scratch_bytes < sizeof(FrozenOsdWorkspace24K)) return false;
    const bool has_full_l1 = (req.scratch_bytes >= sizeof(FrozenOsdWorkspaceL1));
    auto &ws24 = create<FrozenOsdWorkspace24K>(req.scratch);
    auto *ws32 = has_full_l1 ? &create<FrozenOsdWorkspaceL1>(req.scratch) : nullptr;

    // 2. Stage 0A: 6-ISA SIMD LLR extract + O(T) Zero-Error Clean Deconvolution (~0.8..1.6 us!)
    const bool has_zero = extract_hard_and_abs_simd(n, clean_rx, ws24.hard_y, ws24.abs_y);
    (void)has_zero;
    build_tick_wire_map(c, ws24.w_main_g0, ws24.w_extra);

    int uf_cap = 0, fast_cap = 0, bal_cap = 0, deep_cap = 0;
    if (judge.live && !req.capture_alts) {
        compute_max_effort_stage_caps(req.effort, judge.total_cap, uf_cap, fast_cap, bal_cap, deep_cap);
    }

    auto open_for_clean_or_early = [&]() noexcept -> bool {
        if (!judge.live || req.capture_alts) {
            return judge.open(req.effort, judge.total_cap);
        }
        if (uf_cap > judge.checks_used)   return judge.open(BOBCAT_EFFORT_ULTRA_FAST, uf_cap);
        if (fast_cap > judge.checks_used) return judge.open(BOBCAT_EFFORT_FAST, fast_cap);
        if (bal_cap > judge.checks_used)  return judge.open(BOBCAT_EFFORT_BALANCED, bal_cap);
        if (deep_cap > judge.checks_used) return judge.open(BOBCAT_EFFORT_DEEP, deep_cap);
        return false;
    };

    bool clean_zero_submitted = false;
    {
        U64 u_zero[16];
        if (deconvolve_and_check_all(c, ws24.w_main_g0, ws24.w_extra, ws24.hard_y, u_zero) &&
            judge.pins_ok(u_zero)) {
            if (!req.capture_alts) {
                if (open_for_clean_or_early()) {
                    clean_zero_submitted = true;
                    if (judge.verify_candidate(u_zero, nullptr) ||
                        (!judge.remaining() && judge.checks_used >= judge.total_cap)) {
                        return true;
                    }
                }
            }
        }
    }

    // 3. Stage 0B: On-the-fly 64-bit Backward Adjoint Synthesis of `h_col[0..n-1]` (~0.6 us)
    U64 target_syn = 0ULL;
    const int p_eff = synthesize_parity_matrix_u64(
        c, ws24.w_main_g0, ws24.w_extra, mask_use, bits_use, ws24.h_col, target_syn);

    U64 hard_syn = target_syn;
    int hist[128];
    zero_i32_fast(hist, 128);
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < n; ++j) {
        ++hist[ws24.abs_y[j]];
        if ((ws24.hard_y[j >> 6] >> (j & 63)) & 1ULL) {
            hard_syn ^= ws24.h_col[j];
        }
    }
    int acc = 0;
    for (int m = 0; m < 128; ++m) {
        const int cnt = hist[m];
        hist[m] = acc;
        acc += cnt;
    }
    for (int j = 0; j < n; ++j) {
        ws24.ord[hist[ws24.abs_y[j]]++] = static_cast<U16>(j);
    }

    const bobcat_effort_t eff = req.effort;
    const int tier_keep = (eff == BOBCAT_EFFORT_ULTRA_FAST) ? ((n <= 256) ? 64 : 28)
                        : ((eff == BOBCAT_EFFORT_FAST)      ? ((n <= 256) ? 64 : 44)
                                                            : FrozenOsdWorkspace24K::kMaxTop);
    ws24.n_top      = 0;
    ws24.worst_cost = 1000000000;
    const int max_keep = mn(tier_keep, mx(4, judge.total_cap));

    auto hash_flips = [&](int basis_id, U64 lrb_flips, const U16 wf[5], int nf) noexcept -> U64 {
        // Order-independent exact codeword signature via commutative SplitMix64 sum over flipped wire indices!
        U64 sig = 0x9E3779B97F4A7C15ULL;
        const U16 *piv = ws24.basis_piv[basis_id];
        for (int t = 0; t < nf; ++t) {
            U64 x = static_cast<U64>(wf[t] + 1u) * 0xBF58476D1CE4E5B9ULL;
            x = (x ^ (x >> 30u)) * 0x94D049BB133111EBULL;
            sig ^= x ^ (x >> 31u);
        }
        U64 z = lrb_flips;
        while (z != 0ULL) {
            const int b = ctz64_nb(z);
            z &= (z - 1ULL);
            U64 x = static_cast<U64>(piv[b] + 1u) * 0xBF58476D1CE4E5B9ULL;
            x = (x ^ (x >> 30u)) * 0x94D049BB133111EBULL;
            sig ^= x ^ (x >> 31u);
        }
        return sig;
    };

    auto push_cand = [&](I32 tot_cost, int basis_id, U64 lrb_flips, const U16 wf[5], int nf) noexcept {
        if (ws24.n_top >= max_keep && tot_cost >= ws24.worst_cost) return;
        U64 yh = 0ULL;
        if (basis_id > 0) {
            yh = hash_flips(basis_id, lrb_flips, wf, nf);
            for (int i = 0; i < ws24.n_top; ++i) {
                if (ws24.top[i].y_hash == 0ULL) {
                    ws24.top[i].y_hash = hash_flips(
                        ws24.top[i].basis_id, ws24.top[i].lrb_flips,
                        ws24.top[i].wire_flips, ws24.top[i].n_flips);
                }
                if (ws24.top[i].y_hash == yh) return;
            }
        }
        int pos = (ws24.n_top < max_keep) ? ws24.n_top++ : (max_keep - 1);
        while (pos > 0 && tot_cost < ws24.top[pos - 1].cost) {
            ws24.top[pos] = ws24.top[pos - 1];
            --pos;
        }
        auto &dst     = ws24.top[pos];
        dst.cost      = tot_cost;
        dst.y_hash    = yh;
        dst.lrb_flips = lrb_flips;
        for (int t = 0; t < 5; ++t) dst.wire_flips[t] = (t < nf) ? wf[t] : U16(0xFFFFu);
        dst.basis_id  = static_cast<U8>(basis_id);
        dst.n_flips   = static_cast<U8>(nf);
        if (ws24.n_top >= max_keep) ws24.worst_cost = ws24.top[max_keep - 1].cost;
    };

    U64 submitted_hash[64];
    int n_submitted = 0;
    if (clean_zero_submitted) {
        // `u_zero` (`nf = 0, lrb_flips = 0`) has exact signature `0x9E3779B97F4A7C15ULL`!
        submitted_hash[n_submitted++] = 0x9E3779B97F4A7C15ULL;
    }

    auto is_submitted = [&](U64 yh) noexcept -> bool {
        for (int s = 0; s < n_submitted; ++s) {
            if (submitted_hash[s] == yh) return true;
        }
        return false;
    };

    // Stage 0C: O(n) 1-bit & low-weight 2-bit syndrome fast-path before Gaussian elimination (`~1.8-2.3 us`!)
    // Solves 1-error & 2-error `+6 dB` (`clean p95/p99`) and waterfall (`wf_p50`) frames without `O(p*n)` RREF.
    if (!req.capture_alts && hard_syn != 0ULL && n >= 3) {
        const int lb2 = int(ws24.abs_y[ws24.ord[0]]) + int(ws24.abs_y[ws24.ord[1]]);
        const int lb3 = lb2 + int(ws24.abs_y[ws24.ord[2]]);
        int best_w1   = -1;
        int best_c1   = 1000000000;
        for (int t = 0; t < n; ++t) {
            const U16 wi = ws24.ord[t];
            if (ws24.h_col[wi] == hard_syn) {
                best_w1 = static_cast<int>(wi);
                best_c1 = static_cast<int>(ws24.abs_y[wi]);
                break; // `ord` is ascending in `abs_y`, so first hit is minimum-cost 1-bit flip!
            }
        }
        auto submit_raw_wire_flips = [&](const U16 *wf_raw, int nf_raw) noexcept -> bool {
            U64 sig = 0x9E3779B97F4A7C15ULL;
            for (int t = 0; t < nf_raw; ++t) {
                U64 x = static_cast<U64>(wf_raw[t] + 1u) * 0xBF58476D1CE4E5B9ULL;
                x = (x ^ (x >> 30u)) * 0x94D049BB133111EBULL;
                sig ^= x ^ (x >> 31u);
            }
            if (is_submitted(sig)) return false;
            if (!judge.remaining() && !open_for_clean_or_early()) return false;
            if (n_submitted < 64) submitted_hash[n_submitted++] = sig;
            U64 y_try[16];
            copy_u64_16_novec(y_try, ws24.hard_y);
            for (int t = 0; t < nf_raw; ++t) {
                const U16 w = wf_raw[t];
                y_try[w >> 6] ^= (U64(1) << (w & 63));
            }
            U64 u_try[16];
            deconvolve_message_only(c, ws24.w_main_g0, y_try, u_try);
            return judge.verify_candidate(u_try, nullptr);
        };

        const bool ml_cert_1 = (best_w1 >= 0) && (best_c1 <= lb2);
        if (best_w1 >= 0 && (ml_cert_1 || (judge.live && judge.total_cap >= 16 && best_c1 <= lb3))) {
            const U16 wf1[1] = {static_cast<U16>(best_w1)};
            if (submit_raw_wire_flips(wf1, 1) ||
                (!judge.remaining() && judge.checks_used >= judge.total_cap)) {
                return true;
            }
        }

        const int pair_lim = mn(n, 16);
        int best_wa = -1, best_wb = -1;
        int best_c2 = best_c1;
        for (int a = 0; a < pair_lim - 1; ++a) {
            const U16 wa = ws24.ord[a];
            const int ca = static_cast<int>(ws24.abs_y[wa]);
            if (ca + static_cast<int>(ws24.abs_y[ws24.ord[a + 1]]) >= best_c2) break;
            const U64 need = hard_syn ^ ws24.h_col[wa];
            for (int b = a + 1; b < pair_lim; ++b) {
                const U16 wb = ws24.ord[b];
                const int cab = ca + static_cast<int>(ws24.abs_y[wb]);
                if (cab >= best_c2) break;
                if (ws24.h_col[wb] == need) {
                    best_c2 = cab;
                    best_wa = static_cast<int>(wa);
                    best_wb = static_cast<int>(wb);
                    break;
                }
            }
        }
        const int lb4 = lb3 + ((n >= 4) ? int(ws24.abs_y[ws24.ord[3]]) : 0);
        const bool ml_cert_2 = (best_wa >= 0) && (best_c2 <= lb3);
        if (best_wa >= 0 && (ml_cert_2 || (judge.live && judge.total_cap >= 16 && best_c2 <= lb4))) {
            const U16 wf2[2] = {static_cast<U16>(best_wa), static_cast<U16>(best_wb)};
            if (submit_raw_wire_flips(wf2, 2) ||
                (!judge.remaining() && judge.checks_used >= judge.total_cap)) {
                return true;
            }
        }
        if (best_w1 >= 0 && !ml_cert_1 && judge.live && judge.total_cap >= 16 && best_c1 <= lb4) {
            const U16 wf1[1] = {static_cast<U16>(best_w1)};
            if (submit_raw_wire_flips(wf1, 1) ||
                (!judge.remaining() && judge.checks_used >= judge.total_cap)) {
                return true;
            }
        }
    }

    auto submit_cand_ref = [&](const FrozenOsdWorkspace24K::CandRef &cr) noexcept -> bool {
        const U64 yh = (cr.y_hash != 0ULL)
                           ? cr.y_hash
                           : hash_flips(cr.basis_id, cr.lrb_flips, cr.wire_flips, cr.n_flips);
        if (is_submitted(yh)) return false;
        if (n_submitted < 64) submitted_hash[n_submitted++] = yh;

        U64 y_try[16];
        copy_u64_16_novec(y_try, ws24.hard_y);
        for (int t = 0; t < int(cr.n_flips); ++t) {
            const U16 w = cr.wire_flips[t];
            y_try[w >> 6] ^= (U64(1) << (w & 63));
        }
        const U16 *piv = ws24.basis_piv[cr.basis_id];
        U64 z = cr.lrb_flips;
        while (z != 0ULL) {
            const int b = ctz64_nb(z);
            z &= (z - 1ULL);
            const U16 w = piv[b];
            y_try[w >> 6] ^= (U64(1) << (w & 63));
        }
        U64 u_try[16];
        deconvolve_message_only(c, ws24.w_main_g0, y_try, u_try);
        return judge.verify_candidate(u_try, nullptr);
    };

    auto try_early_unsubmitted = [&](int max_new) noexcept -> bool {
        if (!judge.live || req.capture_alts || ws24.n_top <= 0) return false;
        int tried = 0;
        for (int ci = 0; ci < ws24.n_top && tried < max_new; ++ci) {
            if (ws24.top[ci].y_hash == 0ULL) {
                ws24.top[ci].y_hash = hash_flips(
                    ws24.top[ci].basis_id, ws24.top[ci].lrb_flips,
                    ws24.top[ci].wire_flips, ws24.top[ci].n_flips);
            }
            if (is_submitted(ws24.top[ci].y_hash)) continue;
            if (!judge.remaining() && !open_for_clean_or_early()) break;
            ++tried;
            if (submit_cand_ref(ws24.top[ci])) return true;
        }
        return judge.accepted;
    };

    // Select per-effort search parameters (`LOW_RAM_32K` shares full 32 KiB L1 workspace!)
    int maxcols       = 96;
    int w2_p0         = 56;
    int w3_p0         = 20;
    int w4_direct_p0  = 0;
    int w5_direct_p0  = 0;
    int bma_left_p0   = 0;
    int bma_right_p0  = 0;
    int bma_budget_p0 = 0;
    int n_extra_bases = 0;

    if (eff == BOBCAT_EFFORT_ULTRA_FAST) {
        maxcols       = 224;
        w2_p0         = (p <= 20) ? 72 : 104;
        w3_p0         = (p <= 20) ? 22 : 28;
        bma_left_p0   = (has_full_l1 && p > 20) ? 68 : 0;
        bma_right_p0  = (has_full_l1 && p > 20) ? 30 : 0;
        bma_budget_p0 = (has_full_l1 && p > 20) ? 3200 : 0;
    } else if (eff == BOBCAT_EFFORT_FAST) {
        maxcols       = 256;
        w2_p0         = 112;
        w3_p0         = 32;
        w4_direct_p0  = (p <= 20 || !has_full_l1) ? 16 : 0;
        bma_left_p0   = (has_full_l1 && p > 20) ? 88 : 0;
        bma_right_p0  = (has_full_l1 && p > 20) ? 36 : 0;
        bma_budget_p0 = (has_full_l1 && p > 20) ? 6000 : 0;
    } else if (eff == BOBCAT_EFFORT_BALANCED) {
        maxcols       = 256;
        w2_p0         = (p <= 20) ? 144 : 168;
        w3_p0         = (p <= 20) ? 38  : 42;
        bma_left_p0   = has_full_l1 ? ((p <= 20) ? 88   : 108)   : 0;
        bma_right_p0  = has_full_l1 ? ((p <= 20) ? 38   : 42)    : 0;
        bma_budget_p0 = has_full_l1 ? ((p <= 20) ? 5500 : 10000) : 0;
        n_extra_bases = (p >= 20) ? 1 : 0;
    } else if (req.low_ram_32k) {
        // Dedicated LOW_RAM_32K schedule (`<= 32 KiB` L1): right-sized by p for 2x-4x lower p99!
        maxcols       = 256;
        w2_p0         = (p <= 20) ? 168 : 196;
        w3_p0         = (p <= 20) ? 42  : 48;
        w4_direct_p0  = (!has_full_l1) ? 18 : 0;
        bma_left_p0   = has_full_l1 ? ((p <= 20) ? 112  : 140)   : 0;
        bma_right_p0  = has_full_l1 ? 42 : 0;
        bma_budget_p0 = has_full_l1 ? ((p <= 20) ? 8000 : 16000) : 0;
        n_extra_bases = (p >= 24) ? 1 : 0;
    } else {
        // BOBCAT_EFFORT_DEEP (`<= 32 KiB` L1): scaled cleanly with p so p<=20 & p<=36 both beat trellis p99!
        maxcols       = 256;
        w2_p0         = (p <= 20) ? 184 : 224;
        w3_p0         = (p <= 20) ? 46  : 52;
        w5_direct_p0  = (p >= 28) ? 19  : 0;
        bma_left_p0   = has_full_l1 ? ((p <= 20) ? 128   : 168)   : 0;
        bma_right_p0  = has_full_l1 ? ((p <= 20) ? 42    : 44)    : 0;
        bma_budget_p0 = has_full_l1 ? ((p <= 20) ? 10500 : 25000) : 0;
        n_extra_bases = (p >= 28) ? 2 : ((p >= 16) ? 1 : 0);
    }

    auto run_basis_pass = [&](const U16 *pass_ord, int basis_id) noexcept {
        U64 lead[64];
        U64 comb[64];
        zero_u64_fast(lead, 64);
        zero_u64_fast(comb, 64);

        auto reduce = [&](U64 &a, U64 &b) noexcept {
            while (a != 0ULL) {
                const int l = ctz64_nb(a);
                if (((lead[l] >> l) & 1ULL) == 0ULL) break;
                a ^= lead[l];
                b ^= comb[l];
            }
        };

        const int cur_maxcols = (basis_id == 0) ? maxcols : mn(maxcols, 160);
        U16 *piv = ws24.basis_piv[basis_id];
        int rank = 0;
        int num  = 0;

        for (int t = 0; t < n; ++t) {
            const U16 wi = pass_ord[t];
            U64 a = ws24.h_col[wi];
            U64 b = 0ULL;
            reduce(a, b);
            if (a != 0ULL) {
                const int l = ctz64_nb(a);
                b |= (U64(1) << rank);
                piv[rank++] = wi;
                lead[l] = a;
                comb[l] = b;
            } else if (num < cur_maxcols) {
                ws24.info_syn[num] = b;
                ws24.mrb_wire[num] = wi;
                ws24.mrb_mag[num]  = ws24.abs_y[wi];
                ++num;
            }
            if (rank == p_eff && num == cur_maxcols) break;
        }
        if (rank < p_eff) return;

        U64 rem_syn  = hard_syn;
        U64 base_syn = 0ULL;
        reduce(rem_syn, base_syn);
        if (rem_syn != 0ULL) return; // inconsistent known_mask pins

        // Build fast LRB soft-weight lookup tables (`byte_wt` when 32K, `nib_wt` when 24K)
        const int n_bytes = (p_eff + 7) >> 3;
        const int n_nibs  = (p_eff + 3) >> 2;
        if (has_full_l1) {
            BOBCAT_OSD_ARM64_NOVEC
            for (int bi = 0; bi < n_bytes; ++bi) {
                U16 *bw = ws32->byte_wt[bi];
                bw[0] = 0u;
                const int r0 = bi << 3;
                BOBCAT_OSD_ARM64_NOVEC
                for (int bit_j = 0; bit_j < 8; ++bit_j) {
                    const U16 w = (r0 + bit_j < rank) ? ws24.abs_y[piv[r0 + bit_j]] : U16(0);
                    const int step = 1 << bit_j;
                    BOBCAT_OSD_ARM64_NOVEC
                    for (int m = 0; m < step; ++m) {
                        bw[m + step] = static_cast<U16>(bw[m] + w);
                    }
                }
            }
        } else {
            BOBCAT_OSD_ARM64_NOVEC
            for (int ni = 0; ni < n_nibs; ++ni) {
                U16 *nw_t = ws24.nib_wt[ni];
                nw_t[0] = 0u;
                const int r0 = ni << 2;
                BOBCAT_OSD_ARM64_NOVEC
                for (int bit_j = 0; bit_j < 4; ++bit_j) {
                    const U16 w = (r0 + bit_j < rank) ? ws24.abs_y[piv[r0 + bit_j]] : U16(0);
                    const int step = 1 << bit_j;
                    BOBCAT_OSD_ARM64_NOVEC
                    for (int m = 0; m < step; ++m) {
                        nw_t[m + step] = static_cast<U16>(nw_t[m] + w);
                    }
                }
            }
        }

        auto score_lrb = [&](U64 z) noexcept -> I32 {
            if (has_full_l1) {
                I32 s = ws32->byte_wt[0][z & 0xFFu];
                if (n_bytes > 1) s += ws32->byte_wt[1][(z >> 8u)  & 0xFFu];
                if (n_bytes > 2) {
                    s += ws32->byte_wt[2][(z >> 16u) & 0xFFu];
                    if (n_bytes > 3) s += ws32->byte_wt[3][(z >> 24u) & 0xFFu];
                    if (n_bytes > 4) {
                        s += ws32->byte_wt[4][(z >> 32u) & 0xFFu];
                        if (n_bytes > 5) s += ws32->byte_wt[5][(z >> 40u) & 0xFFu];
                        if (n_bytes > 6) s += ws32->byte_wt[6][(z >> 48u) & 0xFFu];
                        if (n_bytes > 7) s += ws32->byte_wt[7][(z >> 56u) & 0xFFu];
                    }
                }
                return s;
            }
            I32 s = 0;
            for (int ni = 0; ni < n_nibs; ++ni) {
                s += ws24.nib_wt[ni][(z >> (ni << 2)) & 0xFu];
            }
            return s;
        };

        U16 wf[5];
        zero_bytes_novec(wf, sizeof(wf));
        // Order-0 & Order-1
        push_cand(score_lrb(base_syn), basis_id, base_syn, wf, 0);
        const int num_sc = mov_i32_scalar(num);
        BOBCAT_OSD_ARM64_NOVEC
        for (int i = 0; i < num_sc; ++i) {
            const I32 ci = ws24.mrb_mag[i];
            if (basis_id == 0 && ci >= ws24.worst_cost) break;
            if (ci >= ws24.worst_cost) continue;
            wf[0] = ws24.mrb_wire[i];
            const U64 s1 = base_syn ^ ws24.info_syn[i];
            push_cand(ci + score_lrb(s1), basis_id, s1, wf, 1);
        }

        if (basis_id == 0 && ws24.n_top > 0) {
            if (judge.live && !req.capture_alts && judge.total_cap >= 16) {
                if (try_early_unsubmitted(1)) return;
                if (!judge.remaining() && judge.checks_used >= judge.total_cap) return;
            } else if (!judge.live && !req.capture_alts && num_sc >= 2) {
                const I32 o2_lb = int(ws24.mrb_mag[0]) + int(ws24.mrb_mag[1]);
                if (ws24.top[0].cost <= o2_lb) return;
            }
        }

        const int w2 = mov_i32_scalar(mn(num_sc, (basis_id == 0) ? w2_p0 : 128));
        const int w3 = mov_i32_scalar(mn(num_sc, (basis_id == 0) ? w3_p0 : 32));
        const int w4 = mov_i32_scalar(mn(num_sc, (basis_id == 0) ? w4_direct_p0 : 0));
        const int w5 = mov_i32_scalar(mn(num_sc, (basis_id == 0) ? w5_direct_p0 : 0));

        // Order-2A: weakest `w2_fast` MRB columns + early waterfall exit
        const int w2_fast = mov_i32_scalar(
            (basis_id == 0 && judge.live && !req.capture_alts && judge.total_cap >= 16)
                ? mn(w2, 56)
                : w2);
        BOBCAT_OSD_ARM64_NOVEC
        for (int i = 0; i < w2_fast; ++i) {
            const I32 ci = ws24.mrb_mag[i];
            if (basis_id == 0 && ci + ci >= ws24.worst_cost) break;
            if (ci >= ws24.worst_cost) continue;
            wf[0] = ws24.mrb_wire[i];
            const U64 si = base_syn ^ ws24.info_syn[i];
            BOBCAT_OSD_ARM64_NOVEC
            for (int j = mov_i32_scalar(i + 1); j < w2_fast; ++j) {
                const I32 cij = ci + ws24.mrb_mag[j];
                if (basis_id == 0 && cij >= ws24.worst_cost) break;
                if (cij >= ws24.worst_cost) continue;
                wf[1] = ws24.mrb_wire[j];
                const U64 sij = si ^ ws24.info_syn[j];
                push_cand(cij + score_lrb(sij), basis_id, sij, wf, 2);
            }
        }
        if (w2_fast < w2) {
            if (try_early_unsubmitted(1)) return;
            if (!judge.remaining() && judge.checks_used >= judge.total_cap) return;
            BOBCAT_OSD_ARM64_NOVEC
            for (int i = 0; i < w2; ++i) {
                const I32 ci = ws24.mrb_mag[i];
                if (ci + ci >= ws24.worst_cost) break;
                wf[0] = ws24.mrb_wire[i];
                const U64 si = base_syn ^ ws24.info_syn[i];
                const int j_start = mov_i32_scalar(mx(i + 1, w2_fast));
                BOBCAT_OSD_ARM64_NOVEC
                for (int j = j_start; j < w2; ++j) {
                    const I32 cij = ci + ws24.mrb_mag[j];
                    if (cij >= ws24.worst_cost) break;
                    wf[1] = ws24.mrb_wire[j];
                    const U64 sij = si ^ ws24.info_syn[j];
                    push_cand(cij + score_lrb(sij), basis_id, sij, wf, 2);
                }
            }
        }

        // Fast early exit after Pass-0 Order-2 in live authenticated mode (<= 2 verify calls!)
        if (basis_id == 0 && judge.total_cap >= 16 && try_early_unsubmitted(2)) {
            return;
        }
        if (basis_id == 0 && (!judge.remaining() && judge.checks_used >= judge.total_cap)) return;

        // Order-3
        BOBCAT_OSD_ARM64_NOVEC
        for (int i = 0; i < w3; ++i) {
            const I32 ci = ws24.mrb_mag[i];
            if (basis_id == 0 && 3 * ci >= ws24.worst_cost) break;
            if (ci >= ws24.worst_cost) continue;
            wf[0] = ws24.mrb_wire[i];
            const U64 si = base_syn ^ ws24.info_syn[i];
            BOBCAT_OSD_ARM64_NOVEC
            for (int j = mov_i32_scalar(i + 1); j < w3; ++j) {
                const I32 cij = ci + ws24.mrb_mag[j];
                if (basis_id == 0 && cij + ws24.mrb_mag[j] >= ws24.worst_cost) break;
                if (cij >= ws24.worst_cost) continue;
                wf[1] = ws24.mrb_wire[j];
                const U64 sij = si ^ ws24.info_syn[j];
                BOBCAT_OSD_ARM64_NOVEC
                for (int l = mov_i32_scalar(j + 1); l < w3; ++l) {
                    const I32 cijl = cij + ws24.mrb_mag[l];
                    if (basis_id == 0 && cijl >= ws24.worst_cost) break;
                    if (cijl >= ws24.worst_cost) continue;
                    wf[2] = ws24.mrb_wire[l];
                    const U64 sijl = sij ^ ws24.info_syn[l];
                    push_cand(cijl + score_lrb(sijl), basis_id, sijl, wf, 3);
                }
            }
        }

        // Direct Order-4 (`FAST` or `24K` slice)
        BOBCAT_OSD_ARM64_NOVEC
        for (int i = 0; i < w4; ++i) {
            const I32 ci = ws24.mrb_mag[i];
            if (4 * ci >= ws24.worst_cost) break;
            wf[0] = ws24.mrb_wire[i];
            const U64 si = base_syn ^ ws24.info_syn[i];
            BOBCAT_OSD_ARM64_NOVEC
            for (int j = mov_i32_scalar(i + 1); j < w4; ++j) {
                const I32 cij = ci + ws24.mrb_mag[j];
                if (cij + 2 * ws24.mrb_mag[j] >= ws24.worst_cost) break;
                wf[1] = ws24.mrb_wire[j];
                const U64 sij = si ^ ws24.info_syn[j];
                BOBCAT_OSD_ARM64_NOVEC
                for (int l = mov_i32_scalar(j + 1); l < w4; ++l) {
                    const I32 cijl = cij + ws24.mrb_mag[l];
                    if (cijl + ws24.mrb_mag[l] >= ws24.worst_cost) break;
                    wf[2] = ws24.mrb_wire[l];
                    const U64 sijl = sij ^ ws24.info_syn[l];
                    BOBCAT_OSD_ARM64_NOVEC
                    for (int q = mov_i32_scalar(l + 1); q < w4; ++q) {
                        const I32 c4 = cijl + ws24.mrb_mag[q];
                        if (c4 >= ws24.worst_cost) break;
                        wf[3] = ws24.mrb_wire[q];
                        const U64 s4 = sijl ^ ws24.info_syn[q];
                        push_cand(c4 + score_lrb(s4), basis_id, s4, wf, 4);
                    }
                }
            }
        }

        // Valembois-Fossorier (2004) 9-bit (`512`-Box) Unified Order-3 (`2+1`) & Order-4 (`2+2`) BMA inside 32 KiB L1!
        const int b_left   = mn(num, (basis_id == 0) ? bma_left_p0  : (has_full_l1 && p >= 32 ? 96 : 0));
        const int b_right  = mn(num, (basis_id == 0) ? bma_right_p0 : (has_full_l1 && p >= 32 ? 36 : 0));
        const int b_budget = (basis_id == 0) ? bma_budget_p0 : (has_full_l1 && p >= 32 ? 8000 : 0);

        if (has_full_l1 && b_left >= 4 && p_eff >= 8 && b_budget > 0) {
            const int cb_bits = mn(FrozenOsdWorkspaceL1::kBoxBits, mx(4, p_eff - 2));
            const int cb_lo   = p_eff - cb_bits;
            const U32 cb_mask = (1u << cb_bits) - 1u;

            U32 probes[64];
            int n_probes = 0;
            probes[n_probes++] = 0u;
            for (int b0 = 0; b0 < cb_bits; ++b0) probes[n_probes++] = (1u << b0);
            if ((basis_id == 0 || p_eff >= 28) && cb_bits <= 9) {
                for (int b0 = 0; b0 < cb_bits; ++b0) {
                    for (int b1 = b0 + 1; b1 < cb_bits; ++b1) {
                        probes[n_probes++] = (1u << b0) | (1u << b1);
                    }
                }
            }

            I16 *b_head = ws32->box_head;
            auto *b_pool = ws32->pool;
            BOBCAT_FEC_NOVEC_LOOP
            for (int bx = 0; bx < (1 << cb_bits); ++bx) b_head[bx] = -1;
            int pool_sz = 0;

            // Index right-half Order-1 singles (`c >= w3`) -> yields `2 + 1 = Order-3` coverage up to `num`!
            for (int c_i = mx(2, w3); c_i < mn(num, 240) && pool_sz < 160; ++c_i) {
                const U16 mc = ws24.mrb_mag[c_i];
                if (mc >= ws24.worst_cost) break;
                const U32 bx = static_cast<U32>(ws24.info_syn[c_i] >> cb_lo) & cb_mask;
                const I16 id = static_cast<I16>(pool_sz++);
                b_pool[id] = {static_cast<U8>(c_i), U8(0xFFu), mc, b_head[bx]};
                b_head[bx] = id;
            }
            // Index right-half Order-2 pairs (`c < d < b_right`) -> yields `2 + 2 = Order-4` coverage!
            for (int c_i = 2; c_i < b_right && pool_sz < FrozenOsdWorkspaceL1::kPoolCap; ++c_i) {
                const U16 mc = ws24.mrb_mag[c_i];
                if (2 * int(mc) >= ws24.worst_cost) break;
                const U64 sc = ws24.info_syn[c_i];
                for (int d_i = c_i + 1; d_i < b_right && pool_sz < FrozenOsdWorkspaceL1::kPoolCap; ++d_i) {
                    const U16 mcd = static_cast<U16>(mc + ws24.mrb_mag[d_i]);
                    if (mcd >= ws24.worst_cost) break;
                    const U32 bx = static_cast<U32>((sc ^ ws24.info_syn[d_i]) >> cb_lo) & cb_mask;
                    const I16 id = static_cast<I16>(pool_sz++);
                    b_pool[id] = {static_cast<U8>(c_i), static_cast<U8>(d_i), mcd, b_head[bx]};
                    b_head[bx] = id;
                }
            }

            int evals = 0, visits = 0;
            const int max_vis = b_budget * 3;
            const int max_ab  = 2 * b_left - 3;
            for (int ab_sum = 1; ab_sum <= max_ab && evals < b_budget; ++ab_sum) {
                const int a_hi = mn(b_left - 3, (ab_sum - 1) >> 1);
                const int a_lo = mx(0, ab_sum - (b_left - 2));
                for (int a = a_lo; a <= a_hi && evals < b_budget; ++a) {
                    const int b = ab_sum - a;
                    const I32 cab = int(ws24.mrb_mag[a]) + int(ws24.mrb_mag[b]);
                    if (cab + ws24.mrb_mag[b] >= ws24.worst_cost) continue;
                    wf[0] = ws24.mrb_wire[a];
                    wf[1] = ws24.mrb_wire[b];
                    const U64 sab   = base_syn ^ ws24.info_syn[a] ^ ws24.info_syn[b];
                    const U32 need0 = static_cast<U32>(sab >> cb_lo) & cb_mask;

                    for (int pr = 0; pr < n_probes && evals < b_budget; ++pr) {
                        if (++visits > max_vis) { evals = b_budget; break; }
                        const U32 bx = need0 ^ probes[pr];
                        for (I16 id = b_head[bx]; id >= 0; id = b_pool[id].next) {
                            if (++visits > max_vis) { evals = b_budget; break; }
                            const auto &ent = b_pool[id];
                            if (ent.i <= b) continue;
                            const I32 mtot = cab + ent.cost;
                            if (mtot >= ws24.worst_cost) continue;
                            if (++evals > b_budget) break;
                            wf[2] = ws24.mrb_wire[ent.i];
                            U64 sall = sab ^ ws24.info_syn[ent.i];
                            int nf = 3;
                            if (ent.j != 0xFFu) {
                                wf[3] = ws24.mrb_wire[ent.j];
                                sall ^= ws24.info_syn[ent.j];
                                nf = 4;
                            }
                            push_cand(mtot + score_lrb(sall), basis_id, sall, wf, nf);
                        }
                    }
                }
            }
        }

        // Direct Order-5 on weakest `w5` MRB bits (`DEEP`, `p >= 24`)
        BOBCAT_FEC_NOVEC_LOOP
        for (int i = 0; i < w5; ++i) {
            const I32 ci = ws24.mrb_mag[i];
            if (5 * ci >= ws24.worst_cost) break;
            wf[0] = ws24.mrb_wire[i];
            const U64 si = base_syn ^ ws24.info_syn[i];
            BOBCAT_FEC_NOVEC_LOOP
            for (int j = mov_i32_scalar(i + 1); j < w5; ++j) {
                const I32 cij = ci + ws24.mrb_mag[j];
                if (cij + 3 * ws24.mrb_mag[j] >= ws24.worst_cost) break;
                wf[1] = ws24.mrb_wire[j];
                const U64 sij = si ^ ws24.info_syn[j];
                BOBCAT_FEC_NOVEC_LOOP
                for (int l = mov_i32_scalar(j + 1); l < w5; ++l) {
                    const I32 cijl = cij + ws24.mrb_mag[l];
                    if (cijl + 2 * ws24.mrb_mag[l] >= ws24.worst_cost) break;
                    wf[2] = ws24.mrb_wire[l];
                    const U64 sijl = sij ^ ws24.info_syn[l];
                    BOBCAT_FEC_NOVEC_LOOP
                    for (int q = mov_i32_scalar(l + 1); q < w5; ++q) {
                        const I32 c4 = cijl + ws24.mrb_mag[q];
                        if (c4 + ws24.mrb_mag[q] >= ws24.worst_cost) break;
                        wf[3] = ws24.mrb_wire[q];
                        const U64 s4 = sijl ^ ws24.info_syn[q];
                        BOBCAT_FEC_NOVEC_LOOP
                        for (int r5 = mov_i32_scalar(q + 1); r5 < w5; ++r5) {
                            const I32 c5 = c4 + ws24.mrb_mag[r5];
                            if (c5 >= ws24.worst_cost) break;
                            wf[4] = ws24.mrb_wire[r5];
                            const U64 s5 = s4 ^ ws24.info_syn[r5];
                            push_cand(c5 + score_lrb(s5), basis_id, s5, wf, 5);
                        }
                    }
                }
            }
        }
    };

    // Basis 0: Canonical Most-Reliable Basis
    run_basis_pass(ws24.ord, 0);
    if (judge.accepted || (!judge.remaining() && judge.checks_used >= judge.total_cap)) return true;

    // Early check of top-4 fresh Basis-0 BMA candidates before running secondary bases (~95% waterfall exit!)
    if (n_extra_bases > 0 && try_early_unsubmitted(4)) {
        return true;
    }
    if (!judge.remaining() && judge.checks_used >= judge.total_cap) return true;

    // Bases 1..N: Fossorier (2001) Half-Block Overlapping Boundary Perturbations
    // Reuses `ws24.w_extra` (`2,072 B >= 2,048 B`), which is dead after Stage 0B, for zero extra stack/RAM!
    if (n_extra_bases > 0) {
        const int blk_sz = mx(4, mn(p_eff / 2, 24));
        const int stride = mx(2, blk_sz >> 1);
        U16 *alt_ord = reinterpret_cast<U16 *>(ws24.w_extra);
        for (int pass = 1; pass <= n_extra_bases && !judge.accepted; ++pass) {
            const int src_lo = p_eff + (pass - 1) * stride;
            if (src_lo + blk_sz > n || p_eff < blk_sz) break;
            BOBCAT_FEC_NOVEC_LOOP
            for (int j = 0; j < n; ++j) alt_ord[j] = ws24.ord[j];
            const int dst_lo = p_eff - blk_sz;
            BOBCAT_FEC_NOVEC_LOOP
            for (int i = 0; i < blk_sz; ++i) {
                const U16 tmp       = alt_ord[dst_lo + i];
                alt_ord[dst_lo + i] = alt_ord[src_lo + i];
                alt_ord[src_lo + i] = tmp;
            }
            run_basis_pass(alt_ord, pass);
        }
    }

    // Final stage-escalated submission in strictly ascending Euclidean soft-cost order!
    if (judge.live && !req.capture_alts) {
        const bobcat_effort_t stages[4] = {
            BOBCAT_EFFORT_ULTRA_FAST, BOBCAT_EFFORT_FAST, BOBCAT_EFFORT_BALANCED, BOBCAT_EFFORT_DEEP
        };
        const int caps[4] = {uf_cap, fast_cap, bal_cap, deep_cap};
        int ci = 0;
        for (int st = 0; st < 4 && !judge.accepted; ++st) {
            if (caps[st] <= judge.checks_used) continue;
            if (!judge.open(stages[st], caps[st])) continue;
            while (ci < ws24.n_top && judge.remaining()) {
                if (submit_cand_ref(ws24.top[ci++])) return true;
            }
        }
    } else {
        if (judge.open(req.effort, judge.total_cap)) {
            for (int ci = 0; ci < ws24.n_top && judge.remaining(); ++ci) {
                if (submit_cand_ref(ws24.top[ci])) return true;
            }
        }
    }
    return true;
}

} // namespace frozen_osd_impl
