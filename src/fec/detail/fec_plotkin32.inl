// Bobcat 1.0
// SPDX-License-Identifier: BSD-3-Clause
#define PLT_MODE BOBCAT_FEC_TU_ISA
#define PLT_NS kernels
#define PLT_ISA_NAME "Bobcat"

//   1. k = 16 (`eBCH(32,16,8) = RM(2,5)`) Exact Zero-GE Recursive Plotkin `(eHamming(16,11,4) | RM(1,4))`
//   2. k = 11..15 Subcodes of `RM(2,5)` 16-pt `fbox` `v`-Pruned Nested Decomposition + 32-Way SIMD `[32,12,10]` `0x1F20`
//   3. k = 17..25 `GF(2^5)` Quadratic-Root `t <= 2` BCH Exact Distance Certifier + No-GE `t <= 3/4` Resolver + Stall-Free `2/3-vpermw` OSD
//   4. k = 26..30 Direct Zero-GE `RM(1,5)`/`eHamming`-Dual Algebraic Kernels (`d=26,27,28,29,30`)

// Strict 1954-2004 classical public-domain prior art ONLY (+ SipHash-2-4 framing exception).


// Unconditional fail-closed runtime invariant check (NEVER stripped even if NDEBUG is defined!):
#define PLT_CHECK(C)                                                                                         \
    do {                                                                                                     \
        if (!(C))                                                                                            \
            __builtin_trap();                                                                                \
    } while (0)

namespace plt {

constexpr int kMaxN = 2048;
constexpr int kLeafWidth = 32;
constexpr int kMaxBlocks = kMaxN / kLeafWidth; // 64
constexpr int kMaxBeamL = 1024;
constexpr int kVerifyCap = 64;
constexpr int kMaxPreDedup = 16;
constexpr int kMaxSubcodeFamilies = 4; // 0=base, 1=opt, 2=rot2, 3=rot3

enum EffortLevel : int {
    EFF_ULTRA_FAST = 0,
    EFF_FAST = 1,
    EFF_BALANCED = 2,
    EFF_DEEP = 3,
    EFF_LOW_RAM_32K = 4
};

enum D12Mode : int {
    D12_EBCH_8 = 0, // Canonical eBCH/RM [32, 12, 8]
    D12_BV_1F20 = 1,
    D12_BV_FIRST12 = 2 // First-12 hyperplane [32, 12, 10] (A_10 = 241, A_12 = 524)
};

struct PltProfileConfig {
    uint16_t pair_start = 0, pair_ticks = 0;
    int effort = EFF_DEEP;

    int L = 64;                         // Peak beam width (1..1024)
    uint16_t leaf_cap[kMaxBlocks] = {}; // 0 => use L; optional per-leaf cap schedule (b = 0..blocks-1)
    int window_ticks = 108;             // Metric pruning window (<= 127 enables O(1) 128-bucket heap)

    int chase_order = 3;      // Primary OSD order on top parents (< tier_o3_cap)
    int weak_chase_order = 2; // Secondary OSD order on mid parents (< tier_o2_cap)
    int tail_chase_order = 2; // Tail OSD order on parents >= tier_o2_cap (1 => single-vector Order-1!)
    int tier_o3_cap = 0;
    int tier_o2_cap = 0; // 0 => all remaining use weak_chase_order; >0 => >= tier_o2_cap use tail_chase_order

    bool enable_dmin_skip = true;  // Lossless d_min(C_d) pre-skip across ALL coded leaves
    bool enable_sparse_dfs = true; // Exact ML subset DFS when live coords <= 5 (12..26) or <= 7 (27..30)
    static constexpr bool enable_alg_fast =
        false; // Direct Zero-GE RM(1,5)-dual algebraic kernels for d=26, 29, 30
    static constexpr bool enable_rm25_turbo =
        true; // Zero-GE RM(2,5) (u, u^v) k=11..16 + 32-way [32,12,10]
    static constexpr bool enable_bch_turbo =
        false; // GF(2^5) Algebraic t<=2 BCH Certifier/Resolver + r-specialized RREF/OSD + 0-GE d=27,28
    static constexpr bool enable_bch_cert = false;
    static constexpr bool enable_eham_direct = false;
    bool use_final_pool =
        true; // Stop tree at b=1 + single-pass sums32_exact_words + 8-slot unpacked-prefix cache

    bool fuse_frozen = false;
    uint64_t fuse_mask = ~0ULL; // 64-bit mask of barrier-entry leaves b > 0 where fuse_frozen_barriers runs
    int fuse_win = 124;         // Optional wider window_ticks (<= 127) on fused d<=16 leaves

    int verify_cap = kVerifyCap; // Max total Sip40 checks per frame (1..64)
    int b0_flip_win = 10000;     // Max single/multi-bit b0 flip cost delta in FinalPool

    bool stage0_sc = false;    // Optional ultra-fast L=1 SC stage (~1.3 us, 1 Sip40 check) before list decode
    int stage0_min_mean = 0;   // Minimum mean absolute channel observation in sixteenths.
    int stage1_l = 0;          // 0 => monolithic L; >0 => Adaptive stage1_l -> L escalation!
    int stage1_verify_cap = 4; // Max Sip40 openings during Stage 1 (shared with total verify_cap <= 64)

    uint64_t focus_mask = 0ULL; // 64-bit mask of transition leaves b > 0 using 14 B/slot lookahead re-ranking
    int pool_cap = 0;           // Expanded intermediate heap/select pool on focus leaves (0 => out_cap)
    int focus_win = 0;          // Optional wider window_ticks (<= 127) on focus leaves
    static constexpr int look_mode =
        0; // 0=off, 1=1-leaf, 2=chained full, 3=chained zero-GE (GMD+RM+WHT+Simplex)

    int max_chunk = 2048; // Max subtree LLR chunk (auto-stepped down to 32 B to fit <=32K / <=512K!)
    bool low_ram_32k = false;
    uint8_t pack_carry = 0;         // 3 selects compressed right siblings
    bool metric_bins = false;
    uint8_t groups = 0;
    bool force_no_shortcut = false; // True ONLY during pure-noise forced-64 stress & first-loss observer

    int cap_at(int b, int active_cap) const noexcept {
        if (active_cap < L) {
            return (leaf_cap[b] && static_cast<int>(leaf_cap[b]) < active_cap) ? static_cast<int>(leaf_cap[b])
                                                                               : active_cap;
        }
        const int c = leaf_cap[b] ? static_cast<int>(leaf_cap[b]) : active_cap;
        return (c < active_cap) ? c : active_cap;
    }
};

struct PltLayoutInfo {
    size_t root_bytes = 0;
    size_t subtree_llr_bytes = 0;
    size_t right_slab_bytes = 0;
    size_t edge_slab_bytes = 0;
    size_t scratch_bytes = 0;
    size_t dedup_retry_bytes = 0; // Included inside scratch_bytes, itemized explicitly
    size_t mutable_need = 0;
    size_t arena_align_bytes = 64;
    size_t base_table_bytes = 0;
    size_t extra_family_bytes = 0;
    size_t special_leaf_bytes = 0;
    size_t active_table_bytes = 0; // base_table_bytes + extra_family_bytes + special_leaf_bytes
    size_t input_llr_bytes = 0;    // 64B-aligned input LLR buffer
    size_t caller_output_bytes = 256;
    size_t live_verifier_bytes = 192;
    size_t stack_budget_bytes = 2560;
    size_t total_workspace_bytes = 0;
    int chunk = 32;
    int tree_depth = 4;
    bool parent_u8 = true;
    uint16_t depth_cap[6] = {};
};

struct PltCounters {
    uint64_t frames = 0;
    uint64_t stage0_hits = 0;
    uint64_t stage2_retries = 0;
    uint64_t ns_shortcut = 0;
    uint64_t ns_tree_combine = 0;
    uint64_t ns_fuse_frozen = 0;
    uint64_t ns_leaf_d01 = 0;
    uint64_t ns_leaf_low = 0;    // d = 2..10
    uint64_t ns_leaf_k11_15 = 0; // d = 11..15 (incl. [32,12,10] 0x1F20)
    uint64_t ns_leaf_k16 = 0;    // d = 16 (RM(2,5))
    uint64_t ns_leaf_k17_25 = 0; // d = 17..25
    uint64_t ns_leaf_k26_30 = 0; // d = 26..30
    uint64_t ns_leaf_high = 0;   // d = 31..32
    uint64_t ns_radix_select = 0;
    uint64_t ns_final_pool = 0;
    uint64_t k11_15_parents = 0;
    uint64_t k11_15_skipped = 0;
    uint64_t k16_parents = 0;
    uint64_t k16_skipped = 0;
    uint64_t k17_25_parents = 0;
    uint64_t k17_25_zero_ge = 0; // Solved/certified with 0 RREF!
    uint64_t k17_25_rref = 0;    // Required RREF + OSD
    uint64_t k26_30_parents = 0;
    uint64_t k26_30_zero_ge = 0;
};

struct PltLossObserver {
    const uint32_t *true_leaf_words = nullptr;
    int first_lost_block = -1;
    int truth_final_rank = 0;
    int16_t leaf_ranks[kMaxBlocks] = {};
};

using VerifyFn = bool (*)(const uint8_t *msg_bytes, uint32_t k_bits, void *opaque);

struct PltVerifyState {
    VerifyFn fn = nullptr;
    void *opaque = nullptr;
    uint32_t k_bits = 0;
    int calls = 0;
    int limit = kVerifyCap;
    int duplicates = 0;
    int stage0_hits = 0;
    int stage2_retries = 0;
    uint8_t out_msg[256] = {};
    uint8_t *record_log = nullptr;
    PltCounters *prof = nullptr;
    PltLossObserver *obs = nullptr;

    bool test(const uint8_t *cand) noexcept;
};

struct PltCompiledPlan;

struct PltIsaApi {
    const char *name;
    size_t (*compute_layout)(const PltCompiledPlan &plan, const PltProfileConfig &cfg,
                             PltLayoutInfo &out) noexcept;
    bool (*decode)(const PltCompiledPlan &plan, const PltProfileConfig &cfg, const int8_t *llr,
                   uint8_t *arena, PltVerifyState &vstate) noexcept;
};

} // namespace plt

namespace plt {

using Word = uint32_t;

inline constexpr Word low_mask(int d) noexcept {
    return (d >= 32) ? ~0u : ((d <= 0) ? 0u : ((1u << d) - 1u));
}

inline int ceil_div_small(int a, int c) noexcept {
    return (smaller(a, 1 << 20) + c - 1) / c;
}

inline constexpr int bitweight32_swar(Word v) noexcept {
    v = v - ((v >> 1u) & 0x55555555u);
    v = (v & 0x33333333u) + ((v >> 2u) & 0x33333333u);
    return static_cast<int>((((v + (v >> 4u)) & 0x0F0F0F0Fu) * 0x01010101u) >> 24u);
}

inline constexpr int parity32_swar(Word v) noexcept {
    v ^= v >> 16u;
    v ^= v >> 8u;
    v ^= v >> 4u;
    return static_cast<int>((0x6996u >> (v & 15u)) & 1u);
}

inline constexpr int parity16_swar(uint32_t v) noexcept {
    v ^= v >> 8u;
    v ^= v >> 4u;
    return static_cast<int>((0x6996u >> (v & 15u)) & 1u);
}

// 5-bit syndrome of 16-bit word u in eHamming(16, 11, 4) == RM(2, 4):
// Returns (parity << 4) | d4 in 0..31. Zero iff u in eHamming(16, 11, 4); (16 | j) for 1-bit error (1 << j)!
inline constexpr unsigned eham16_syn5(uint32_t u) noexcept {
    u &= 0xFFFFu;
    const unsigned p = static_cast<unsigned>(parity16_swar(u));
    const unsigned d4 = static_cast<unsigned>(parity16_swar(u & 0xAAAAu)) |
                        (static_cast<unsigned>(parity16_swar(u & 0xCCCCu)) << 1u) |
                        (static_cast<unsigned>(parity16_swar(u & 0xF0F0u)) << 2u) |
                        (static_cast<unsigned>(parity16_swar(u & 0xFF00u)) << 3u);
    return (p << 4u) | d4;
}

// 4-bit syndrome of 8-bit word u in eHamming(8, 4, 4) == RM(1, 3):
// Returns (parity << 3) | d3 in 0..15. Zero iff u in eHamming(8, 4, 4); (8 | g) for 1-bit error (1 << g)!
inline constexpr unsigned eham8_syn4(uint32_t u) noexcept {
    u &= 0xFFu;
    const unsigned p = static_cast<unsigned>(parity16_swar(u));
    const unsigned d3 = static_cast<unsigned>(parity16_swar(u & 0xAAu)) |
                        (static_cast<unsigned>(parity16_swar(u & 0xCCu)) << 1u) |
                        (static_cast<unsigned>(parity16_swar(u & 0xF0u)) << 2u);
    return (p << 3u) | d3;
}

inline constexpr unsigned gf32_mul(unsigned a, unsigned b) noexcept {
    unsigned r = 0u;
    while (b) {
        if (b & 1u)
            r ^= a;
        b >>= 1u;
        a <<= 1u;
        if (a & 32u)
            a ^= 0x25u;
    }
    return r;
}

inline constexpr unsigned gf32_pow(unsigned a, int e) noexcept {
    unsigned p = 1u;
    for (int t = 0; t < e; ++t)
        p = gf32_mul(p, a);
    return p;
}

inline constexpr unsigned gf32_power_sum(Word row, int e) noexcept {
    unsigned sum = 0u;
    for (unsigned j = 0u; j < 32u; ++j) {
        if ((row >> j) & 1u) {
            sum ^= gf32_pow(j, e);
        }
    }
    return sum;
}

// Fast SWAR computation of s_1 = xor_{j : (w >> j) & 1} j in GF(2^5) (0..31) in 5 parity masks!
inline constexpr unsigned gf32_s1_swar(Word w) noexcept {
    return static_cast<unsigned>(parity32_swar(w & 0xAAAAAAAAu)) |
           (static_cast<unsigned>(parity32_swar(w & 0xCCCCCCCCu)) << 1u) |
           (static_cast<unsigned>(parity32_swar(w & 0xF0F0F0F0u)) << 2u) |
           (static_cast<unsigned>(parity32_swar(w & 0xFF00FF00u)) << 3u) |
           (static_cast<unsigned>(parity32_swar(w & 0xFFFF0000u)) << 4u);
}

constexpr inline Word form_word(const Word *rows, Word x) noexcept {
    Word v = 0u;
    while (x != 0u) {
        v ^= rows[first_set32(x)];
        x &= (x - 1u);
    }
    return v;
}

inline int get_bit(const uint8_t *p, int j) noexcept {
    return (p[j >> 3] >> (j & 7)) & 1;
}

inline void flip_bit(uint8_t *p, int j) noexcept {
    p[j >> 3] ^= static_cast<uint8_t>(1u << (j & 7));
}

inline void put_bit_or(uint8_t *p, int j, int b) noexcept {
    p[j >> 3] |= static_cast<uint8_t>((b & 1) << (j & 7));
}

alignas(64) inline constexpr uint8_t kCut5[5][16] = {
    {0, 8, 14, 17, 18, 20, 20, 21, 21, 21, 22, 22, 22, 22, 22, 22},
    {0, 0, 3, 6, 8, 10, 11, 11, 12, 12, 12, 12, 13, 13, 13, 13},
    {0, 0, 0, 0, 3, 5, 6, 6, 7, 7, 8, 8, 8, 8, 8, 8},
    {0, 0, 0, 0, 0, 1, 2, 3, 3, 4, 4, 4, 5, 5, 5, 5},
    {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 2, 2, 2, 2},
};

// Exact 32-subdivision per-bit log-partition table: round(256 * log(1 + exp(-j / 8))).
alignas(64) inline constexpr uint8_t kFineJac[64] = {
    177, 162, 147, 134, 121, 110, 99, 89, 80, 72, 64, 58, 52, 46, 41, 37, 32, 29, 26, 23, 20, 18,
    16,  14,  12,  11,  10,  9,   8,  7,  6,  5,  5,  4,  4,  3,  3,  2,  2,  2,  2,  2,  1,  1,
    1,   1,   1,   1,   1,   1,   0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0};

inline constexpr int box_scalar(int a, int b) noexcept {
    const int x = (a < 0) ? -a : a;
    const int y = (b < 0) ? -b : b;
    const int m = (x < y) ? x : y;
    const int e = ((x > y) ? x : y) - m;
    const int idx = (m < 15) ? m : 15;
    const int sub = static_cast<int>(kCut5[0][idx] > e) + static_cast<int>(kCut5[1][idx] > e) +
                    static_cast<int>((static_cast<int>(kCut5[2][idx]) + static_cast<int>(m > 24)) > e) +
                    static_cast<int>(kCut5[3][idx] > e) +
                    static_cast<int>((static_cast<int>(kCut5[4][idx]) + static_cast<int>(m > 16)) > e) +
                    static_cast<int>(static_cast<int>(m > 20) > e);
    const int s = m - sub;
    return ((a ^ b) < 0) ? -s : s;
}

// ============================================================================
// 1. Optimal k=2,3 Simplex Leaf Book ((32,2,21) & (32,3,18), 64 B exact)
// ============================================================================
struct alignas(64) SimplexK23Book {
    Word words2[4] = {};
    Word words3[8] = {};
    Word pad[4] = {};

    constexpr void init() noexcept {
        constexpr Word kGen2[2] = {1840700269u, 3067833782u};
        constexpr Word kGen3[3] = {2595580629u, 2899948390u, 3474865272u};
        for (Word i = 0; i < 4u; ++i)
            words2[i] = form_word(kGen2, i);
        for (Word i = 0; i < 8u; ++i)
            words3[i] = form_word(kGen3, i);
    }

    inline const Word *book(int d) const noexcept { return (d == 2) ? words2 : words3; }

    inline Word invert(int d, Word x) const noexcept {
        const Word v = (x & 3u) | ((d == 3) ? ((x >> 1u) & 4u) : 0u);
        return (book(d)[v] == x) ? v : ~0u;
    }
};
static_assert(sizeof(SimplexK23Book) == 64u, "Exact 64-byte SimplexK23Book table budget");

// ============================================================================
// 2. Zero-GE 32-Way SIMD Optimal d_min=10 Leaf Codebook ([32,12,10] u&0x1F20 A_10=152,
//    First12 A_10=241, [32,13,10] A_10=348; 512 B exact when active!)
// ============================================================================
struct alignas(64) Bv10CodeBook {
    alignas(64) Word h_col[32] = {};        // 128 B
    alignas(64) Word w_lo[32] = {};         // 128 B: 32 words of optimal 5-generator lower subgroup
    alignas(32) uint8_t lo24_b[3][32] = {}; // 96 B: packed 24-bit active support bytes for 32-way SIMD!
    Word gen[13] = {};                      //  52 B
    Word hi_gen[8] = {};                    //  32 B: remaining d - 5 coset generators
    Word inv_mask = 0u;                     //   4 B: >=8-bit zero-support invariant mask of w_lo[0..31]
    uint8_t act_pos[24] = {};               //  24 B: <=24 active coordinate positions (padded with 0xFF)
    uint8_t inv_pos[12] = {};               //  12 B: >=8 invariant coordinate positions
    uint8_t d = 12;                         //   1 B
    uint8_t r = 20;                         //   1 B
    uint8_t mode = 1;                       //   1 B
    uint8_t n_act = 23;                     //   1 B
    uint8_t n_inv = 9;                      //   1 B
    uint8_t n_hi = 7;                       //   1 B
    Word split[7] = {};                     // active and invariant deltas for the selected BV12

    static constexpr Word kParent13[13] = {0xDC8F0201u, 0x53B04202u, 0x8F490204u, 0x365E0008u, 0xEABE8210u,
                                           0xC03B4220u, 0x7EA2C040u, 0xA3D7C280u, 0xC1D88300u, 0x576FC400u,
                                           0xE9838800u, 0x8DEE9000u, 0xEF946000u};

    constexpr void init(int which_mode) noexcept {
        *this = {};
        mode = static_cast<uint8_t>(which_mode);
        Word info_mask = 0u;
        uint8_t piv_of_row[13] = {};

        if (which_mode == 1) {
            d = 12;
            r = 20;
            int k = 0;
            constexpr uint8_t kPivs1F20[12] = {0, 1, 2, 3, 4, 6, 7, 8, 10, 11, 12, 13};
            for (int i = 0; i < 13; ++i) {
                if (i == 5)
                    continue;
                Word w = kParent13[i];
                if ((0x1F20u >> i) & 1u)
                    w ^= kParent13[5];
                gen[k] = w;
                piv_of_row[k] = kPivs1F20[k];
                info_mask |= (1u << kPivs1F20[k]);
                ++k;
            }
            PLT_CHECK(k == 12);
        } else if (which_mode == 2) {
            d = 12;
            r = 20;
            constexpr uint8_t kPivsFirst12[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12};
            for (int i = 0; i < 12; ++i) {
                gen[i] = kParent13[i];
                piv_of_row[i] = kPivsFirst12[i];
                info_mask |= (1u << kPivsFirst12[i]);
            }
        } else {
            PLT_CHECK(which_mode == 3);
            d = 13;
            r = 19;
            constexpr uint8_t kPivs13[13] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13};
            for (int i = 0; i < 13; ++i) {
                gen[i] = kParent13[i];
                piv_of_row[i] = kPivs13[i];
                info_mask |= (1u << kPivs13[i]);
            }
        }

        const Word check_mask = ~info_mask;
        PLT_CHECK(bitweight32_swar(check_mask) == r);
        uint8_t check_pos[20] = {};
        int cm = 0;
        for (Word m = check_mask; m != 0u; m &= (m - 1u)) {
            const int j = first_set32(m);
            check_pos[cm] = static_cast<uint8_t>(j);
            h_col[j] = (1u << cm);
            ++cm;
        }
        PLT_CHECK(cm == r);
        for (int t = 0; t < d; ++t) {
            Word col = 0u;
            for (int m = 0; m < r; ++m) {
                if ((gen[t] >> check_pos[m]) & 1u) {
                    col |= (1u << m);
                }
            }
            h_col[piv_of_row[t]] = col;
        }

        // Find optimal 5-generator lower subgroup maximizing zero-support invariant bits (>= 8 bits => <= 24 active bits!):
        int best_inv = -1;
        Word best_sel = 0u;
        for (Word sel = 0x1Fu; sel < (1u << d); ++sel) {
            if (bitweight32_swar(sel) != 5)
                continue;
            Word u_or = 0u;
            for (int i = 0; i < d; ++i) {
                if ((sel >> i) & 1u)
                    u_or |= gen[i];
            }
            const int n_z = 32 - bitweight32_swar(u_or);
            if (n_z > best_inv) {
                best_inv = n_z;
                best_sel = sel;
            }
        }
        PLT_CHECK(best_inv >= 8 && best_inv <= 12);

        Word lo_gen[5] = {};
        int n_l = 0, n_h = 0;
        Word act_m = 0u;
        for (int i = 0; i < d; ++i) {
            if ((best_sel >> i) & 1u) {
                lo_gen[n_l++] = gen[i];
                act_m |= gen[i];
            } else {
                hi_gen[n_h++] = gen[i];
            }
        }
        PLT_CHECK(n_l == 5 && n_h == (d - 5));
        n_hi = static_cast<uint8_t>(n_h);
        inv_mask = ~act_m;
        n_inv = static_cast<uint8_t>(bitweight32_swar(inv_mask));
        n_act = static_cast<uint8_t>(32 - n_inv);
        PLT_CHECK(n_act <= 24);

        for (auto &item : act_pos)
            item = 0xFF;
        for (auto &item : inv_pos)
            item = 0xFF;
        int ia = 0, ii = 0;
        for (int j = 0; j < 32; ++j) {
            if ((act_m >> j) & 1u)
                act_pos[ia++] = static_cast<uint8_t>(j);
            else
                inv_pos[ii++] = static_cast<uint8_t>(j);
        }
        PLT_CHECK(ia == n_act && ii == n_inv);

        if (mode == 1)
            for (int i = 0; i < 7; i++) {
                Word w = hi_gen[i];
                split[i] = pack_act24(w);
                for (int j = 0; j < n_inv; j++)
                    split[i] |= ((w >> inv_pos[j]) & 1u) << (n_act + j);
            }
        for (Word u = 0u; u < 32u; ++u) {
            const Word w = form_word(lo_gen, u);
            PLT_CHECK((w & inv_mask) == 0u);
            w_lo[u] = w;
            uint32_t p24 = 0u;
            for (int k = 0; k < n_act; ++k) {
                if ((w >> act_pos[k]) & 1u)
                    p24 |= (1u << k);
            }
            lo24_b[0][u] = static_cast<uint8_t>(p24 & 0xFFu);
            lo24_b[1][u] = static_cast<uint8_t>((p24 >> 8u) & 0xFFu);
            lo24_b[2][u] = static_cast<uint8_t>((p24 >> 16u) & 0xFFu);
        }
    }

    constexpr inline uint32_t pack_act24(Word w) const noexcept {
        uint32_t p24 = 0u;
        for (int k = 0; k < n_act; ++k) {
            p24 |= ((w >> act_pos[k]) & 1u) << k;
        }
        return p24;
    }

    inline Word extract_u(Word w) const noexcept {
        if (mode == 1) {
            return (w & 0x1Fu) | ((w >> 1u) & 0x0E0u) | ((w >> 2u) & 0xF00u);
        }
        if (mode == 2) {
            return (w & 0x1FFu) | ((w >> 1u) & 0xE00u);
        }
        return (w & 0x1FFu) | ((w >> 1u) & 0x1E00u);
    }

    inline Word invert(Word w) const noexcept {
        const Word u = extract_u(w);
        return (form_word(gen, u) == w) ? u : ~0u;
    }

    inline uint32_t syndrome(Word w) const noexcept {
        uint32_t s = 0u;
        while (w != 0u) {
            s ^= h_col[first_set32(w)];
            w &= (w - 1u);
        }
        return s;
    }
};
static_assert(sizeof(Bv10CodeBook) == 512u, "Exact 512-byte Bv10CodeBook table budget");

// ============================================================================
// 3. Compact 896-Byte Quotient-Shell Subcode Family (with Zero-GE d=22..25, 27, 28, 29, 30 Tables)
//    & 1,856-Byte eBCH(32) Base (with RM(2,5) d=11..16 (u, u^v) & GF(2^5) Algebraic BCH Tables)
// ============================================================================
struct alignas(64) SubcodeFamily {
    alignas(64) Word gen[32] = {};        // 128 B
    alignas(64) uint16_t inv_hi[32] = {}; //  64 B: inv_basis[i] >> 16
    alignas(64) Word enc_nib[8][16] = {}; // 512 B, replay forward map
    // 64 B RM(1,5)-dual decomposition block for direct zero-GE d=29 ([4,1,4] over 4x8B) & d=30 (SPC16 x SPC16):
    Word d30_maskA = 0u;       //   4 B
    Word d29_bmask[4] = {};    //  16 B
    uint8_t d29_bidx[32] = {}; //  32 B
    uint8_t pad_alg[12] = {};  //  12 B -> 768 B
    // 128 B Zero-GE d=27 (16x2 eHamming16-dual), d=28 (8x4 eHamming8-dual), & d=22..25 nested GF(2^5) s_3 cosets:
    uint8_t d28_bidx[32] = {};         //  32 B: 8 buckets g=0..7 x 4 coordinate indices (col4 == 8|g)
    uint8_t d27_pidx[32] = {};         //  32 B: 16 pairs g=0..15 x 2 coordinate indices (col5 == 16|g)
    uint32_t s3_subspace_mask[4] = {}; //  16 B: for d=22..25 (idx=d-22), bit s3 is 1 iff s3 in U_d
    uint8_t s3_coset_list[16] = {};    //  16 B: nested U_25 s3 values (first 2^(d-21) span U_d for d=22..25!)
    uint8_t pad_alg2[32] = {};         //  32 B -> 896 B exact!

    inline Word invert(Word w) const noexcept { return plotkin_wire::inverse(w); }

    constexpr void build_from_generators(const Word src_gen[32]) noexcept {
        *this = {};
        for (int i = 0; i < 32; ++i)
            gen[i] = src_gen[i];
        Word a[32] = {}, b[32] = {};
        for (int d = 1; d <= 32; ++d) {
            Word x = gen[d - 1], y = 1u << (d - 1);
            for (int i = 0; i < 32; ++i) {
                if (((x >> i) & 1u) && a[i]) {
                    x ^= a[i];
                    y ^= b[i];
                }
            }
            PLT_CHECK(x != 0u);
            const int p = first_set32(x);
            for (int i = 0; i < 32; ++i) {
                if ((a[i] >> p) & 1u) {
                    a[i] ^= x;
                    b[i] ^= y;
                }
            }
            a[p] = x;
            b[p] = y;
        }
        for (int i = 0; i < 32; ++i) {
            inv_hi[i] = static_cast<uint16_t>(b[i] >> 16u);
        }
        for (int j = 0; j < 32; ++j) {
            PLT_CHECK(form_word(b, gen[j]) == (1u << j));
        }
        for (int nib = 0; nib < 8; ++nib) {
            for (Word v = 0; v < 16u; ++v) {
                PLT_CHECK(plotkin_wire::inverse.nib[nib][v] == form_word(b, v << (4 * nib)));
                enc_nib[nib][v] = form_word(gen, v << (4 * nib));
            }
        }

        // Precompute d=30 (SPC(16) x SPC(16)):
        const unsigned sA = static_cast<unsigned>(inv_hi[0] >> 14u);
        PLT_CHECK(sA != 0u);
        Word mA = 0u;
        unsigned sB = 0u;
        for (int j = 0; j < 32; ++j) {
            const unsigned sj = static_cast<unsigned>(inv_hi[j] >> 14u);
            PLT_CHECK(sj != 0u);
            if (sj == sA) {
                mA |= (1u << j);
            } else {
                if (sB == 0u)
                    sB = sj;
                PLT_CHECK(sj == sB);
            }
        }
        PLT_CHECK(bitweight32_swar(mA) == 16 && sB != 0u && sB != sA);
        d30_maskA = mA;

        // Precompute d=29 (4 disjoint 8-bit affine quadrants with [4,1,4] parity):
        unsigned qsyn[4] = {};
        int nq = 0;
        for (int j = 0; j < 32; ++j) {
            const unsigned sj = static_cast<unsigned>(inv_hi[j] >> 13u);
            PLT_CHECK(sj != 0u);
            int found = -1;
            for (int q = 0; q < nq; ++q) {
                if (qsyn[q] == sj) {
                    found = q;
                    break;
                }
            }
            if (found < 0) {
                PLT_CHECK(nq < 4);
                found = nq;
                qsyn[nq++] = sj;
            }
            d29_bmask[found] |= (1u << j);
        }
        PLT_CHECK(nq == 4 && (qsyn[0] ^ qsyn[1] ^ qsyn[2] ^ qsyn[3]) == 0u);
        for (int q = 0; q < 4; ++q) {
            PLT_CHECK(bitweight32_swar(d29_bmask[q]) == 8);
            int cnt = 0;
            for (Word m = d29_bmask[q]; m != 0u; m &= (m - 1u)) {
                d29_bidx[q * 8 + cnt++] = static_cast<uint8_t>(first_set32(m));
            }
            PLT_CHECK(cnt == 8);
        }

        // Precompute d=28 (8 disjoint 4-bit buckets with check column 8 | g, eHamming(8,4,4) dual):
        uint8_t cnt28[8] = {};
        for (int j = 0; j < 32; ++j) {
            const unsigned c4 = static_cast<unsigned>(inv_hi[j] >> 12u);
            PLT_CHECK((c4 & 8u) == 8u);
            const unsigned g = c4 & 7u;
            PLT_CHECK(cnt28[g] < 4u);
            d28_bidx[g * 4u + cnt28[g]++] = static_cast<uint8_t>(j);
        }
        for (int g = 0; g < 8; ++g)
            PLT_CHECK(cnt28[g] == 4u);

        // Precompute d=27 (16 disjoint 2-bit pairs with check column 16 | g, eHamming(16,11,4) dual):
        uint8_t cnt27[16] = {};
        for (int j = 0; j < 32; ++j) {
            const unsigned c5 = static_cast<unsigned>(inv_hi[j] >> 11u);
            PLT_CHECK((c5 & 16u) == 16u);
            const unsigned g = c5 & 15u;
            PLT_CHECK(cnt27[g] < 2u);
            d27_pidx[g * 2u + cnt27[g]++] = static_cast<uint8_t>(j);
        }
        for (int g = 0; g < 16; ++g)
            PLT_CHECK(cnt27[g] == 2u);

        // Precompute nested GF(2^5) s_3 coset subspaces U_22 .. U_25:
        for (Word m = 0u; m < 16u; ++m) {
            const Word cw = form_word(gen + 21, m);
            PLT_CHECK((bitweight32_swar(cw) & 1) == 0 && gf32_power_sum(cw, 1) == 0u);
            const unsigned s3 = gf32_power_sum(cw, 3);
            s3_coset_list[m] = static_cast<uint8_t>(s3);
            for (int idx = 0; idx < 4; ++idx) {
                if (m < (1u << (idx + 1))) {
                    s3_subspace_mask[idx] |= (1u << s3);
                }
            }
        }
        for (int idx = 0; idx < 4; ++idx) {
            PLT_CHECK(bitweight32_swar(s3_subspace_mask[idx]) == (1 << (idx + 1)));
        }
    }
};
static_assert(sizeof(SubcodeFamily) == 896u, "Exact 896-byte SubcodeFamily table budget");

struct alignas(64) Ebch32DualBasis {
    SubcodeFamily fam;                      // 896 B
    alignas(64) Word linear[16] = {};       //  64 B
    alignas(64) Word offset32[32] = {};     // 128 B
    alignas(64) Word sign_col[32] = {};     // 128 B
    alignas(64) uint8_t ham26_pos[64] = {}; //  64 B
    uint8_t ham26_col[32] = {};             //  32 B
    uint8_t dmin_ebch[32] = {};             //  32 B -> 1,344 B
    // BV12 Gray-index cosets factor into a 4-bit and a 3-bit part.
    alignas(64) uint16_t fixed[32]{};
    Word active[24]{}, whole[24]{};
    Word zero[32]{};
    constexpr void init_groups(const Bv10CodeBook &bk) {
        for (unsigned i = 0; i < 32; i++) {
            Word w = plotkin_wire::form(bk.split, i ^ (i >> 1));
            fixed[i] = w >> bk.n_act;
        }
        for (unsigned i = 0; i < 24; i++) {
            unsigned mask = i < 16 ? i : (i - 16) * 16;
            active[i] = plotkin_wire::form(bk.split, mask) & low_mask(bk.n_act);
            whole[i] = plotkin_wire::form(bk.hi_gen, mask);
        }
    }
    uint8_t bch_s3_col[32] = {};     //  32 B: j^3 in GF(2^5) for j=0..31
    uint8_t gf32_inv3[32] = {};      //  32 B: s_1^{-3} in GF(2^5) for s_1=0..31
    uint8_t gf32_quad_root[32] = {}; //  32 B: u in GF(2^5) solving u^2 + u = D (0xFF if Tr(D)==1)
    uint8_t eham8_words[16] = {};    //  16 B: all 16 8-bit codewords of eHamming(8,4,4)

    static inline constexpr int proven_dmin_high(int d) noexcept {
        return (d <= 6)
                   ? 16
                   : ((d <= 11) ? 12
                                : ((d <= 16) ? 8 : ((d <= 21) ? 6 : ((d <= 26) ? 4 : ((d <= 31) ? 2 : 1)))));
    }

    inline uint16_t rm14_word(int vid) const noexcept {
        return static_cast<uint16_t>((vid < 16) ? linear[vid] : (linear[vid - 16] ^ 0xFFFFu));
    }

    inline int rm14_vid(uint32_t v) const noexcept {
        v &= 0xFFFFu;
        const unsigned inv = (v & 1u) ? 16u : 0u;
        const uint32_t v0 = inv ? (v ^ 0xFFFFu) : v;
        const unsigned idx = ((v0 >> 1u) & 1u) | (((v0 >> 2u) & 1u) << 1u) | (((v0 >> 4u) & 1u) << 2u) |
                             (((v0 >> 8u) & 1u) << 3u);
        return (linear[idx] == v0) ? static_cast<int>(inv | idx) : -1;
    }

    inline unsigned gf32_s3_of_word(Word w) const noexcept {
        unsigned s3 = 0u;
        while (w != 0u) {
            s3 ^= bch_s3_col[first_set32(w)];
            w &= (w - 1u);
        }
        return s3;
    }

    constexpr void init() noexcept {
        *this = {};
        const auto *gen = plotkin_wire::base;
        for (int i = 0; i < 16; i++)
            linear[i] = form_word(gen + 1, Word(i)) & 65535;
        for (int j = 0; j < 32; ++j) {
            offset32[j] = form_word(gen + 6, static_cast<Word>(j));
        }
        for (int j = 0; j < 32; ++j) {
            Word col = 0u;
            for (int c = 0; c < 32; ++c) {
                col |= ((offset32[c] >> j) & 1u) << c;
            }
            sign_col[j] = col;
        }

        fam.build_from_generators(gen);

        // Build d=26 [32,26,4] Hamming bijection:
        for (auto &item : ham26_pos)
            item = 0xFF;
        for (int j = 0; j < 32; ++j) {
            const uint8_t s = static_cast<uint8_t>(fam.inv_hi[j] >> 10u);
            PLT_CHECK(s > 0u && s < 64u && ham26_pos[s] == 0xFFu);
            ham26_col[j] = s;
            ham26_pos[s] = static_cast<uint8_t>(j);
        }

        for (int i = 0; i < 32; i++)
            dmin_ebch[i] = i <= 1 ? 32 : proven_dmin_high(i);
        // Build GF(2^5) Algebraic t<=2 BCH LUTs & eHamming(8,4,4) codebook:
        for (auto &item : gf32_quad_root)
            item = 0xFF;
        for (unsigned u = 0u; u < 32u; ++u) {
            bch_s3_col[u] = static_cast<uint8_t>(gf32_pow(u, 3));
            gf32_inv3[u] = (u == 0u) ? 0u : static_cast<uint8_t>(gf32_pow(gf32_pow(u, 3), 30));
            const unsigned d_val = gf32_mul(u, u) ^ u;
            if (gf32_quad_root[d_val] == 0xFFu) {
                gf32_quad_root[d_val] = static_cast<uint8_t>(u);
            }
        }
        int n_eh8 = 0;
        for (unsigned w = 0u; w < 256u; ++w) {
            if (eham8_syn4(w) == 0u) {
                PLT_CHECK(n_eh8 < 16);
                eham8_words[n_eh8++] = static_cast<uint8_t>(w);
            }
        }
        PLT_CHECK(n_eh8 == 16);
    }
};
struct SubcodeCatalog {
    Ebch32DualBasis base;
    SimplexK23Book simplex;
    Bv10CodeBook bv12_1f20;
    const SubcodeFamily &family(int fid) const {
        PLT_CHECK(fid == 0);
        return base.fam;
    }
    const Bv10CodeBook &bv12_book(int mode) const {
        PLT_CHECK(mode == 1);
        return bv12_1f20;
    }
    constexpr void init() {
        base.init();
        simplex.init();
        bv12_1f20.init(1);
        base.init_groups(bv12_1f20);
    }
};

struct PltCompiledPlan {
    int shape_idx = 0;
    int n = 512;
    int k = 256;
    int mother = 512;
    int blocks = 16;
    int tree_depth = 4;
    int msg_bytes = 32;
    int num_active_families = 1;
    uint8_t active_fam_bitmap = 1u;
    bool use_simplex_k23 = false;
    int d12_mode = D12_EBCH_8;
    bool use_bv13 = false;
    bool has_active_simplex = false;
    bool has_active_bv12 = false;
    bool has_active_bv13 = false;
    uint8_t dim[kMaxBlocks] = {};
    uint8_t fam_id[kMaxBlocks] = {};
    uint16_t startbit[kMaxBlocks] = {};
    uint16_t offset[kMaxBlocks] = {};

    inline Word invalid_mask(int b) const noexcept { return ~low_mask(dim[b]); }

    const SubcodeCatalog *catalog;
    const plotkin_wire::Plan *wire;
    uint8_t max_stride[6];
    void init(const plotkin_wire::Plan &w, const SubcodeCatalog &c) {
        wire = &w;
        catalog = &c;
        n = w.n;
        k = w.k;
        blocks = w.blocks;
        mother = blocks * 32;
        msg_bytes = (k + 7) / 8;
        tree_depth = first_set32(blocks);
        use_simplex_k23 = true;
        d12_mode = D12_BV_1F20;
        int at = 0;
        for (int j = blocks - 1; j >= 0; --j) {
            startbit[j] = at;
            dim[j] = w.dim[j];
            offset[j] = at += dim[j];
        }
        PLT_CHECK(at == k);
        for (int j = 0; j < tree_depth; j++) {
            int z = 0;
            for (int b = 1 << j; b < blocks; b += 2 << j)
                z = bounded_max(z, packed_size(b, j));
            max_stride[j] = z;
        }
    }
    int packed_size(int b, int j) const {
        if (j == 1 || (j == 2 && blocks == 32))
            return 4 << j; // cheap shallow joins
        return (offset[b] - startbit[b + (1 << j) - 1] + 7) / 8;
    }
    int stride(int j, bool packed) const { return packed && j ? max_stride[j] : (4 << j); }
    Word encode_leaf(int b, Word v) const { return plotkin_wire::form(plotkin_wire::rows(dim[b]), v); }
    Word invert_leaf(int b, Word v) const {
        int d = dim[b];
        if (d == 2 || d == 3)
            return catalog->simplex.invert(d, v);
        if (d == 12)
            return catalog->bv12_1f20.invert(v);
        return catalog->base.fam.invert(v);
    }
};

inline bool unpack_unfolded_words(const PltCompiledPlan &plan, const Word *u, uint8_t *m_out,
                                  bool validate) noexcept {
    std::memset(m_out, 0, static_cast<size_t>(plan.msg_bytes));
    uint64_t acc = 0ULL;
    int at = 0, ix = 0;
    Word reject = 0u;
    for (int b = plan.blocks - 1; b >= 0; --b) {
        const Word w = u[b];
        const int d = plan.dim[b];
        if (d == 0) {
            reject |= w;
            continue;
        }
        const Word v = plan.invert_leaf(b, w);
        reject |= (v & plan.invalid_mask(b));
        acc |= static_cast<uint64_t>(v & ~plan.invalid_mask(b)) << at;
        at += d;
        if (at >= 32) {
            std::memcpy(m_out + ix, &acc, 4);
            acc >>= 32u;
            at -= 32;
            ix += 4;
        }
    }
    if (validate && reject != 0u)
        return false;
    if (at > 0) {
        std::memcpy(m_out + ix, &acc, static_cast<size_t>((at + 7) >> 3));
    }
    return true;
}

inline void patch_b0_message_bits(const PltCompiledPlan &plan, Word w0, uint8_t *m_out) noexcept {
    PLT_CHECK(plan.dim[0] == 32);
    const Word v0 = plan.catalog->base.fam.invert(w0);
    const int s0 = plan.startbit[0];
    if ((s0 & 7) == 0) {
        std::memcpy(m_out + (s0 >> 3), &v0, 4);
    } else {
        const int byte_ix = s0 >> 3;
        const int sh = s0 & 7;
        PLT_CHECK(byte_ix + 5 <= plan.msg_bytes);
        uint32_t lo32 = 0u;
        std::memcpy(&lo32, m_out + byte_ix, 4);
        uint64_t cur = static_cast<uint64_t>(lo32) | (static_cast<uint64_t>(m_out[byte_ix + 4]) << 32u);
        cur &= ~(0xFFFFFFFFULL << sh);
        cur |= (static_cast<uint64_t>(v0) << sh);
        lo32 = static_cast<uint32_t>(cur & 0xFFFFFFFFULL);
        std::memcpy(m_out + byte_ix, &lo32, 4);
        m_out[byte_ix + 4] = static_cast<uint8_t>((cur >> 32u) & 0xFFu);
    }
}

inline bool PltVerifyState::test(const uint8_t *cand) noexcept {
    const size_t bytes = static_cast<size_t>((k_bits + 7u) >> 3u);
    PLT_CHECK(calls < limit && calls < kVerifyCap);
    if (record_log != nullptr) {
        for (int j = 0; j < calls; ++j) {
            if (std::memcmp(record_log + static_cast<size_t>(j) * bytes, cand, bytes) == 0) {
                ++duplicates;
                return false;
            }
        }
        std::memcpy(record_log + static_cast<size_t>(calls) * bytes, cand, bytes);
    }
    ++calls;
    if (!fn(cand, k_bits, opaque)) {
        return false;
    }
    std::memcpy(out_msg, cand, bytes);
    return true;
}

} // namespace plt

namespace plt {
inline int stage0_gate(int k, int n, int offset_cdb) {
    // BI-AWGN capacity limit (Es/N0, 1/100 dB) for rate r/32, and mean |LLR| * 16 of the benchmark channel every 0.5 dB from -12 dB.
    static constexpr int16_t kLimit[33] = {-1655, -1655, -1344, -1159, -1024, -917, -827, -750, -681, -619, -562, -509, -460, -413, -368, -324,
                                           -282, -241, -201, -162, -123, -83, -44, -4, 38, 80, 125, 174, 226, 287, 361, 465, 465};
    static constexpr int16_t kMean16[41] = {76, 82, 87, 93, 100, 107, 114, 123, 132, 142, 153, 165, 179, 194, 211, 229, 250, 273, 299, 328, 360,
                                            397, 438, 485, 538, 597, 664, 739, 824, 919, 1025, 1141, 1264, 1392, 1519, 1640, 1747, 1838, 1908, 1958, 1992};
    const int pos = k * 32, r = pos / n, rem = pos - r * n;
    int snr = (kLimit[r] * (n - rem) + kLimit[r + 1] * rem + n / 2) / n + offset_cdb;
    snr = snr < -1200 ? -1200 : snr > 800 ? 800 : snr;
    const int i = (snr + 1200) / 50, f = (snr + 1200) - 50 * i;
    return i >= 40 ? kMean16[40] : (kMean16[i] * (50 - f) + kMean16[i + 1] * f + 25) / 50;
}
inline int stage0_offset(int effort) { return effort == 0 ? 155 : effort == 1 ? 145 : effort == 2 ? 135 : 130; }

inline PltProfileConfig profile(const PltCompiledPlan &p, int e, const PltIsaApi &api, PltLayoutInfo &mem) {
    PLT_CHECK(e >= 0 && e < 5);
    PltProfileConfig c;
    c.effort = e;
    c.stage0_sc = true;
    c.stage0_min_mean = stage0_gate(p.k, p.n, stage0_offset(e));

    if (e < 3 && ((p.n == 1000 && p.k == 503) || (p.n == 1024 && p.k == 1008) ||
                  (p.n == p.mother && (4 * p.k == p.n || 2 * p.k == p.n || 4 * p.k == 3 * p.n)))) {
        const bool large = p.blocks == 64, half = p.k * 2 == p.n, quarter = p.k * 4 == p.n;

        c.L = e == 0 ? 14 : e == 1 ? 28 : 68;
        if (quarter && large)
            c.L = e == 0 ? 16 : e == 1 ? 34 : 80;
        if (quarter && !large)
            c.L = e == 0 ? 18 : e == 1 ? 40 : 72;
        if (large && half)
            c.L = e == 0 ? 13 : e == 1 ? 32 : 84;
        if (large && 4 * p.k == 3 * p.n)
            c.L = e == 0 ? 12 : e == 1 ? 26 : 64;
        if (p.k * 4 == 3 * p.n && !large)
            c.L = e == 0 ? 20 : e == 1 ? 42 : 76;
        if (p.k * 16 > 15 * p.n)
            c.L = e == 0 ? 14 : e == 1 ? 30 : 64;
        if (auto design = plotkin_wire::allocation(p.n, p.k))
            c.L = design->beam[e];
        c.fuse_frozen = true;
        c.window_ticks = e == 0 ? 94 : e == 1 ? 99 : 102;
        c.verify_cap = e == 0 ? 16 : e == 1 ? 28 : 48;
        if (p.k * 16 > 15 * p.n)
            c.verify_cap = e == 0 ? 16 : e == 1 ? 32 : 64;
        c.tier_o3_cap = e <= 1 ? 2 : 4;
        c.tier_o2_cap = e <= 1 ? 6 : 12;
        c.tail_chase_order = 1;
        c.max_chunk = 512;
        if (half && large && e == 2) {
            c.pair_start = 24;
            c.pair_ticks = 43;
        }
        for (int j = 1; j < p.blocks && p.dim[j] >= 31; j++) {
            int cut = smaller(c.L, c.verify_cap);
            if (p.k * 16 <= 15 * p.n)
                cut = smaller(cut, (c.L * 3 + 3) / 4);
            c.leaf_cap[j] = cut;
        }
        PLT_CHECK(api.compute_layout(p, c, mem) <= 524288u);
        return c;
    }
    const bool punctured = p.n * 8 < 7 * p.mother;
    const bool high = p.k * 16 >= p.n * 15;
    const bool severe = 3 * p.n < 2 * p.mother;
    const bool middle = p.n == p.mother && 8 * p.k >= 3 * p.n && 8 * p.k <= 5 * p.n;
    c.L = e == 0   ? (severe      ? 152
                      : punctured ? 88
                                  : 32)
          : e == 1 ? (severe      ? 352
                      : punctured ? 168
                                  : 64)
          : e == 2 ? (severe      ? 704
                      : punctured ? 320
                                  : 112)
          : e == 3 ? (severe      ? 960
                      : punctured ? 512
                      : high      ? 176
                      : middle    ? (p.blocks == 32 ? 218 : 232)
                                  : 320)
          : middle ? (p.blocks == 32 ? 210 : 156)
                   : 240;
    if (!punctured && p.k * 6 <= p.n && e < 3)
        c.L += c.L / 2;
    if (e < 4)
        if (auto design = plotkin_wire::allocation(p.n, p.k))
            c.L = design->beam[e];
    c.fuse_frozen = true;
    c.window_ticks = severe || e == 4 ? 120 : e == 0 ? 104 : e == 3 ? 116 : 106;
    if (middle && e >= 3) {
        c.pair_start = 24;
        c.pair_ticks = 43;
    }
    c.verify_cap = 64;
    c.tier_o3_cap = e <= 1 ? 3 : 6;
    c.tier_o2_cap = e <= 1 ? 8 : 16;
    c.tail_chase_order = 1;
    c.low_ram_32k = e == 4;
    c.pack_carry = e == 4 ? 3 : 0;
    c.max_chunk = e == 4 ? 32 : 512;
    // The fixed-chunk LOW layout grows monotonically with even width.
    int lo = 0, hi = c.L + 2;
    for (;;) {
        // Taper only terminal uncoded/SPC leaves. Coarse carries get partial caps
        // at high-reliability boundaries, leaving peak width near weak channels.
        bool terminal = true;
        for (int j = 0; j < p.blocks; j++) {
            const int d = p.dim[j];
            if (d < 31)
                terminal = false;
            int cap = c.L;
            if (terminal)
                cap = smaller(c.L, high ? 72 : bounded_max(64, c.L / 2));
            else if (d == 32 && p.wire->quality[j] >= 240 && (j & 7) == 0)
                cap = (c.L * 4 + 7) / 8;
            else if (d >= 28 && p.wire->quality[j] >= 208 && (j & 7) == 0)
                cap = (c.L * 7 + 7) / 8;
            if (middle && e >= 3) {
                if (terminal)
                    cap = smaller(64, c.L);
                else if (d >= 26)
                    cap = smaller(cap, ((e == 4 ? 8 : 9) * c.L + 15) / 16);
                else if (e == 4 && d >= 23)
                    cap = (c.L * 3 + 3) / 4;
            } else if (high && terminal && e == 3)
                cap = smaller(64, c.L);
            c.leaf_cap[j] = cap;
        }
        if (api.compute_layout(p, c, mem) <= (e == 4 ? 32768u : 524288u)) {
            if (hi - c.L == 2)
                break;
            lo = c.L;
        } else
            hi = c.L;
        PLT_CHECK(hi > 4);
        c.L = lo + ((hi - lo) / 4) * 2;
    }
    return c;
}
} // namespace plt

#if PLT_MODE == 1 || PLT_MODE == 2 || PLT_MODE == 3

#elif PLT_MODE == 4

#elif PLT_MODE == 5

#endif

#if PLT_MODE == 3 && defined(__x86_64__)
#define PLT_SCALAR_AVX2 __attribute__((target("no-avx512f,no-avx512bw,no-avx512vl")))
#else
#define PLT_SCALAR_AVX2
#endif

#ifdef __wasm__
#define PLT_BARRIER(...)
#else
#define PLT_BARRIER asm
#endif
namespace plt {
namespace PLT_NS {

using U = uint8_t;
using L = int8_t;
using S = int16_t;
using H = uint16_t;
using W = uint64_t;

static constexpr uint64_t now_ns_prof() noexcept {
    return 0;
}

// ============================================================================
// 1. 5-ISA SIMD Primitives: fbox, lower, upper, adjust, quote32, sums32, fast_fold
// ============================================================================

alignas(64) static constexpr int8_t kBitSign64[64] = {
    1,  2,    4,  8,    16, 32, 64, -128, 1,  2,    4,  8,    16, 32, 64, -128, 1,  2,    4,  8,   16, 32,
    64, -128, 1,  2,    4,  8,  16, 32,   64, -128, 1,  2,    4,  8,  16, 32,   64, -128, 1,  2,   4,  8,
    16, 32,   64, -128, 1,  2,  4,  8,    16, 32,   64, -128, 1,  2,  4,  8,    16, 32,   64, -128};

alignas(64) static constexpr int8_t kCut5Rep64[5][64] = {
    {0,  8,  14, 17, 18, 20, 20, 21, 21, 21, 22, 22, 22, 22, 22, 22, 0,  8,  14, 17, 18, 20,
     20, 21, 21, 21, 22, 22, 22, 22, 22, 22, 0,  8,  14, 17, 18, 20, 20, 21, 21, 21, 22, 22,
     22, 22, 22, 22, 0,  8,  14, 17, 18, 20, 20, 21, 21, 21, 22, 22, 22, 22, 22, 22},
    {0,  0,  3,  6,  8,  10, 11, 11, 12, 12, 12, 12, 13, 13, 13, 13, 0,  0,  3,  6,  8,  10,
     11, 11, 12, 12, 12, 12, 13, 13, 13, 13, 0,  0,  3,  6,  8,  10, 11, 11, 12, 12, 12, 12,
     13, 13, 13, 13, 0,  0,  3,  6,  8,  10, 11, 11, 12, 12, 12, 12, 13, 13, 13, 13},
    {0, 0, 0, 0, 3, 5, 6, 6, 7, 7, 8, 8, 8, 8, 8, 8, 0, 0, 0, 0, 3, 5, 6, 6, 7, 7, 8, 8, 8, 8, 8, 8,
     0, 0, 0, 0, 3, 5, 6, 6, 7, 7, 8, 8, 8, 8, 8, 8, 0, 0, 0, 0, 3, 5, 6, 6, 7, 7, 8, 8, 8, 8, 8, 8},
    {0, 0, 0, 0, 0, 1, 2, 3, 3, 4, 4, 4, 5, 5, 5, 5, 0, 0, 0, 0, 0, 1, 2, 3, 3, 4, 4, 4, 5, 5, 5, 5,
     0, 0, 0, 0, 0, 1, 2, 3, 3, 4, 4, 4, 5, 5, 5, 5, 0, 0, 0, 0, 0, 1, 2, 3, 3, 4, 4, 4, 5, 5, 5, 5},
    {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 2, 2, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 2, 2, 2, 2,
     0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 2, 2, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 2, 2, 2, 2}};

// Native SIMD128 support. All byte inputs are quantized to [-127,127].
#if PLT_MODE == 5
using V = v128_t;
static inline V bits16(Word w) {
    V x = wasm_i16x8_splat(w);
    V rep = wasm_i8x16_shuffle(x, x, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1);
    return wasm_i8x16_ne(wasm_v128_and(rep, wasm_v128_load(kBitSign64)), wasm_i8x16_splat(0));
}
static inline V sign8(V x, V s) {
    return wasm_i8x16_sub(wasm_v128_xor(x, s), s);
}
static inline V f128(V a, V b) {
    V x = wasm_i8x16_abs(a), y = wasm_i8x16_abs(b), m = wasm_i8x16_min(x, y);
    V gap = wasm_i8x16_sub(wasm_i8x16_max(x, y), m);
    V idx = wasm_i8x16_min(m, wasm_i8x16_splat(15)), sum = m;
#pragma clang loop unroll(full)
    for (int j = 0; j < 5; j++) {
        V cut = wasm_i8x16_swizzle(wasm_v128_load(kCut5Rep64[j]), idx);
        if (j == 2 || j == 4)
            cut = wasm_i8x16_sub(cut, wasm_i8x16_gt(m, wasm_i8x16_splat(j == 2 ? 24 : 16)));
        sum = wasm_i8x16_add(sum, wasm_i8x16_gt(cut, gap));
    }
    sum = wasm_i8x16_add(
        sum, wasm_v128_and(wasm_i8x16_gt(m, wasm_i8x16_splat(20)), wasm_i8x16_eq(gap, wasm_i8x16_splat(0))));
    return sign8(sum, wasm_i8x16_shr(wasm_v128_xor(a, b), 7));
}
static inline int sum16(V x) {
    V s = wasm_i32x4_extadd_pairwise_i16x8(x);
    return wasm_i32x4_extract_lane(s, 0) + wasm_i32x4_extract_lane(s, 1) + wasm_i32x4_extract_lane(s, 2) +
           wasm_i32x4_extract_lane(s, 3);
}
static inline int sum8(V x) {
    return sum16(wasm_u16x8_extadd_pairwise_u8x16(x));
}
static inline Word mask32(V lo, V hi) {
    return wasm_i8x16_bitmask(lo) | (Word(wasm_i8x16_bitmask(hi)) << 16);
}
// 16+16 candidates. Six nibble tables for BV, two or four for OSD.
// Accumulate the high bytes separately so costs never wrap modulo 256.
template <int Bytes>
static inline Word score128(const U (*col)[32], Word diff, const U (*lo)[32], const U (*hi)[32], const H *mag,
                            H *out, int cut) {
    Word take = 0;
    for (int half = 0; half < 32; half += 16) {
        V a = mag ? wasm_v128_load(mag + half) : wasm_i16x8_splat(0);
        V b = mag ? wasm_v128_load(mag + half + 8) : wasm_i16x8_splat(0);
        V high = wasm_i8x16_splat(0);
#pragma clang loop unroll(full)
        for (int i = 0; i < Bytes; i++) {
            V x = wasm_v128_xor(wasm_v128_load(col[i] + half), wasm_i8x16_splat(diff >> (i * 8)));
            for (int j = 0; j < 2; j++) {
                V ix = j ? wasm_u8x16_shr(x, 4) : wasm_v128_and(x, wasm_i8x16_splat(15));
                V l = wasm_i8x16_swizzle(wasm_v128_load(lo[i * 2 + j]), ix);
                high = wasm_i8x16_add(high, wasm_i8x16_swizzle(wasm_v128_load(hi[i * 2 + j]), ix));
                a = wasm_i16x8_add(a, wasm_u16x8_extend_low_u8x16(l));
                b = wasm_i16x8_add(b, wasm_u16x8_extend_high_u8x16(l));
            }
        }
        a = wasm_i16x8_add(a, wasm_i16x8_shl(wasm_u16x8_extend_low_u8x16(high), 8));
        b = wasm_i16x8_add(b, wasm_i16x8_shl(wasm_u16x8_extend_high_u8x16(high), 8));
        V lim = wasm_i16x8_splat(cut);
        Word live =
            wasm_i16x8_bitmask(wasm_i16x8_lt(a, lim)) | (wasm_i16x8_bitmask(wasm_i16x8_lt(b, lim)) << 8);
        if (live) {
            wasm_v128_store(out + half, a);
            wasm_v128_store(out + half + 8, b);
            take |= live << half;
        }
    }
    return take;
}
static inline V butterfly8(V x) {
    V y = wasm_i16x8_shuffle(x, x, 1, 0, 3, 2, 5, 4, 7, 6);
    x = wasm_v128_bitselect(wasm_i16x8_sub(y, x), wasm_i16x8_add(x, y),
                            wasm_i16x8_make(0, -1, 0, -1, 0, -1, 0, -1));
    y = wasm_i16x8_shuffle(x, x, 2, 3, 0, 1, 6, 7, 4, 5);
    x = wasm_v128_bitselect(wasm_i16x8_sub(y, x), wasm_i16x8_add(x, y),
                            wasm_i16x8_make(0, 0, -1, -1, 0, 0, -1, -1));
    y = wasm_i16x8_shuffle(x, x, 4, 5, 6, 7, 0, 1, 2, 3);
    return wasm_i16x8_shuffle(wasm_i16x8_add(x, y), wasm_i16x8_sub(y, x), 0, 1, 2, 3, 12, 13, 14, 15);
}
// Sort the 32 reliability keys as four 8-lane runs using constant permutations.
template <int Width, int Step> static inline V stage(V a, V b, int off) {
    V hi = wasm_i16x8_max(a, b), lo = wasm_i16x8_min(a, b);
    V id = wasm_i16x8_add(wasm_i16x8_make(0, 1, 2, 3, 4, 5, 6, 7), wasm_i16x8_splat(off));
    V m = wasm_i16x8_eq(wasm_v128_and(id, wasm_i16x8_splat(Step)), wasm_i16x8_splat(0));
    V dir = wasm_i16x8_eq(wasm_v128_and(id, wasm_i16x8_splat(Width)), wasm_i16x8_splat(0));
    return wasm_v128_bitselect(hi, lo, wasm_v128_xor(m, dir));
}
template <int Width, int Step> static inline void network(V *a) {
#pragma clang loop unroll(full)
    for (int i = 0; i < 4; i++) {
        if constexpr (Step >= 8) {
            if (!(i & (Step / 8))) {
                int j = i + Step / 8;
                V x = a[i], y = a[j];
                a[i] = stage<Width, Step>(x, y, i * 8);
                a[j] = stage<Width, Step>(x, y, j * 8);
            }
        } else {
            V x = a[i], y = wasm_i16x8_shuffle(x, x, Step, 1 ^ Step, 2 ^ Step, 3 ^ Step, 4 ^ Step, 5 ^ Step,
                                               6 ^ Step, 7 ^ Step);
            a[i] = stage<Width, Step>(x, y, i * 8);
        }
    }
    if constexpr (Step > 1)
        network<Width, Step / 2>(a);
    else if constexpr (Width < 32)
        network<2 * Width, Width>(a);
}
#endif

#if PLT_MODE == 1
__attribute__((always_inline)) static inline __m128i fbox128(__m128i a, __m128i b) noexcept {
    const __m128i zero = _mm_setzero_si128();
    const __m128i x = _mm_abs_epi8(a);
    const __m128i y = _mm_abs_epi8(b);
    const __m128i m = _mm_min_epi8(x, y);
    const __m128i e = _mm_sub_epi8(_mm_max_epi8(x, y), m);
    const __m128i idx = _mm_min_epi8(m, _mm_set1_epi8(15));
    __m128i z = _mm_add_epi8(
        _mm_cmpgt_epi8(_mm_shuffle_epi8(_mm_load_si128((const __m128i *)kCut5Rep64[0]), idx), e),
        _mm_cmpgt_epi8(_mm_shuffle_epi8(_mm_load_si128((const __m128i *)kCut5Rep64[1]), idx), e));
    z = _mm_add_epi8(
        z, _mm_cmpgt_epi8(_mm_sub_epi8(_mm_shuffle_epi8(_mm_load_si128((const __m128i *)kCut5Rep64[2]), idx),
                                       _mm_cmpgt_epi8(m, _mm_set1_epi8(24))),
                          e));
    z = _mm_add_epi8(
        z, _mm_cmpgt_epi8(_mm_shuffle_epi8(_mm_load_si128((const __m128i *)kCut5Rep64[3]), idx), e));
    z = _mm_add_epi8(
        z, _mm_cmpgt_epi8(_mm_sub_epi8(_mm_shuffle_epi8(_mm_load_si128((const __m128i *)kCut5Rep64[4]), idx),
                                       _mm_cmpgt_epi8(m, _mm_set1_epi8(16))),
                          e));
    z = _mm_add_epi8(z, _mm_cmpgt_epi8(_mm_sub_epi8(zero, _mm_cmpgt_epi8(m, _mm_set1_epi8(20))), e));
    const __m128i s = _mm_add_epi8(m, z);
    const __m128i sign = _mm_cmpgt_epi8(zero, _mm_xor_si128(a, b));
    return _mm_sub_epi8(_mm_xor_si128(s, sign), sign);
}
#elif PLT_MODE == 2 || PLT_MODE == 3
__attribute__((always_inline)) static inline __m256i fbox256(__m256i a, __m256i b) noexcept {
    const auto *cut_p = kCut5;
    PLT_BARRIER("" : "+r"(cut_p));
    const __m256i zero = _mm256_setzero_si256();
    const __m256i x = _mm256_abs_epi8(a);
    const __m256i y = _mm256_abs_epi8(b);
    const __m256i m = _mm256_min_epi8(x, y);
    const __m256i e = _mm256_sub_epi8(_mm256_max_epi8(x, y), m);
    const __m256i idx = _mm256_min_epi8(m, _mm256_set1_epi8(15));
    __m256i z = _mm256_add_epi8(
        _mm256_cmpgt_epi8(
            _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)cut_p[0])), idx),
            e),
        _mm256_cmpgt_epi8(
            _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)cut_p[1])), idx),
            e));
    int c24 = 24, c16 = 16, c20 = 20;
#if PLT_MODE == 2
    PLT_BARRIER("" : "+r"(c24), "+r"(c16), "+r"(c20));
#endif
    z = _mm256_add_epi8(
        z,
        _mm256_cmpgt_epi8(
            _mm256_sub_epi8(_mm256_shuffle_epi8(
                                _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)cut_p[2])), idx),
                            _mm256_cmpgt_epi8(m, _mm256_set1_epi8(static_cast<char>(c24)))),
            e));
    z = _mm256_add_epi8(
        z, _mm256_cmpgt_epi8(_mm256_shuffle_epi8(
                                 _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)cut_p[3])), idx),
                             e));
    z = _mm256_add_epi8(
        z,
        _mm256_cmpgt_epi8(
            _mm256_sub_epi8(_mm256_shuffle_epi8(
                                _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)cut_p[4])), idx),
                            _mm256_cmpgt_epi8(m, _mm256_set1_epi8(static_cast<char>(c16)))),
            e));
    z = _mm256_add_epi8(
        z, _mm256_cmpgt_epi8(
               _mm256_sub_epi8(zero, _mm256_cmpgt_epi8(m, _mm256_set1_epi8(static_cast<char>(c20)))), e));
    const __m256i s = _mm256_add_epi8(m, z);
    const __m256i sign = _mm256_cmpgt_epi8(zero, _mm256_xor_si256(a, b));
    return _mm256_sub_epi8(_mm256_xor_si256(s, sign), sign);
}
#endif

#if PLT_MODE == 3
__attribute__((always_inline)) static inline __m512i fbox512(__m512i a, __m512i b) noexcept {
    const auto *cut_p = kCut5;
    PLT_BARRIER("" : "+r"(cut_p));
    const __m512i zero = _mm512_setzero_si512();
    const __m512i x = _mm512_abs_epi8(a);
    const __m512i y = _mm512_abs_epi8(b);
    const __m512i m = _mm512_min_epi8(x, y);
    const __m512i e = _mm512_sub_epi8(_mm512_max_epi8(x, y), m);
    const __m512i idx = _mm512_min_epi8(m, _mm512_set1_epi8(15));
    auto sub_lt = [](__m512i tbl, __m512i rhs) noexcept -> __m512i {
        return _mm512_movm_epi8(_mm512_cmpgt_epi8_mask(tbl, rhs));
    };
    __m512i z = _mm512_add_epi8(
        sub_lt(_mm512_shuffle_epi8(_mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)cut_p[0])), idx),
               e),
        sub_lt(_mm512_shuffle_epi8(_mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)cut_p[1])), idx),
               e));
    z = _mm512_add_epi8(
        z, sub_lt(_mm512_sub_epi8(_mm512_shuffle_epi8(
                                      _mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)cut_p[2])), idx),
                                  _mm512_movm_epi8(_mm512_cmpgt_epi8_mask(m, _mm512_set1_epi8(24)))),
                  e));
    z = _mm512_add_epi8(
        z, sub_lt(_mm512_shuffle_epi8(_mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)cut_p[3])), idx),
                  e));
    z = _mm512_add_epi8(
        z, sub_lt(_mm512_sub_epi8(_mm512_shuffle_epi8(
                                      _mm512_broadcast_i32x4(_mm_load_si128((const __m128i *)cut_p[4])), idx),
                                  _mm512_movm_epi8(_mm512_cmpgt_epi8_mask(m, _mm512_set1_epi8(16)))),
                  e));
    z = _mm512_add_epi8(
        z,
        sub_lt(_mm512_sub_epi8(zero, _mm512_movm_epi8(_mm512_cmpgt_epi8_mask(m, _mm512_set1_epi8(20)))), e));
    const __m512i s = _mm512_add_epi8(m, z);
    const __mmask64 sign_m = _mm512_cmpgt_epi8_mask(zero, _mm512_xor_si512(a, b));
    return _mm512_mask_sub_epi8(s, sign_m, zero, s);
}
#elif PLT_MODE == 4
__attribute__((always_inline)) static inline int8x16_t fbox_neon(int8x16_t a, int8x16_t b) noexcept {
    const int8x16_t zero = vdupq_n_s8(0);
    const int8x16_t x = vabsq_s8(a);
    const int8x16_t y = vabsq_s8(b);
    const int8x16_t m = vminq_s8(x, y);
    const int8x16_t e = vsubq_s8(vmaxq_s8(x, y), m);
    const uint8x16_t idx = vreinterpretq_u8_s8(vminq_s8(m, vdupq_n_s8(15)));
    int8x16_t z = vaddq_s8(vreinterpretq_s8_u8(vcgtq_s8(vqtbl1q_s8(vld1q_s8(kCut5Rep64[0]), idx), e)),
                           vreinterpretq_s8_u8(vcgtq_s8(vqtbl1q_s8(vld1q_s8(kCut5Rep64[1]), idx), e)));
    z = vaddq_s8(z, vreinterpretq_s8_u8(vcgtq_s8(vsubq_s8(vqtbl1q_s8(vld1q_s8(kCut5Rep64[2]), idx),
                                                          vreinterpretq_s8_u8(vcgtq_s8(m, vdupq_n_s8(24)))),
                                                 e)));
    z = vaddq_s8(z, vreinterpretq_s8_u8(vcgtq_s8(vqtbl1q_s8(vld1q_s8(kCut5Rep64[3]), idx), e)));
    z = vaddq_s8(z, vreinterpretq_s8_u8(vcgtq_s8(vsubq_s8(vqtbl1q_s8(vld1q_s8(kCut5Rep64[4]), idx),
                                                          vreinterpretq_s8_u8(vcgtq_s8(m, vdupq_n_s8(16)))),
                                                 e)));
    z = vaddq_s8(z, vreinterpretq_s8_u8(
                        vcgtq_s8(vsubq_s8(zero, vreinterpretq_s8_u8(vcgtq_s8(m, vdupq_n_s8(20)))), e)));
    const int8x16_t s = vaddq_s8(m, z);
    const int8x16_t sign = vreinterpretq_s8_u8(vcltq_s8(veorq_s8(a, b), zero));
    return vsubq_s8(veorq_s8(s, sign), sign);
}
#endif

__attribute__((noinline)) static void lower_block(L *dst, const L *a, int t) noexcept {
#if PLT_MODE == 5
    for (int i = 0; i < t; i += 16)
        wasm_v128_store(dst + i, f128(wasm_v128_load(a + i), wasm_v128_load(a + t + i)));
#elif PLT_MODE == 0
    for (int i = 0; i < t; ++i) {
        dst[i] = static_cast<L>(box_scalar(a[i], a[i + t]));
    }
#elif PLT_MODE == 1
    for (int i = 0; i < t; i += 16) {
        _mm_storeu_si128((__m128i *)(dst + i), fbox128(_mm_loadu_si128((const __m128i *)(a + i)),
                                                       _mm_loadu_si128((const __m128i *)(a + i + t))));
    }
#elif PLT_MODE == 2
    for (int i = 0; i < t; i += 32) {
        _mm256_storeu_si256((__m256i *)(dst + i), fbox256(_mm256_loadu_si256((const __m256i *)(a + i)),
                                                          _mm256_loadu_si256((const __m256i *)(a + i + t))));
    }
#elif PLT_MODE == 3
    int i = 0;
    for (; i + 64 <= t; i += 64) {
        _mm512_storeu_si512(dst + i, fbox512(_mm512_loadu_si512(a + i), _mm512_loadu_si512(a + i + t)));
    }
    for (; i < t; i += 32) {
        _mm256_storeu_si256((__m256i *)(dst + i), fbox256(_mm256_loadu_si256((const __m256i *)(a + i)),
                                                          _mm256_loadu_si256((const __m256i *)(a + i + t))));
    }
#elif PLT_MODE == 4
    for (int i = 0; i < t; i += 16) {
        vst1q_s8(dst + i, fbox_neon(vld1q_s8(a + i), vld1q_s8(a + i + t)));
    }
#endif
}

__attribute__((noinline)) static void lower_batch_parents(L *out, const L *in, int t, int count) noexcept {
#if PLT_MODE == 3
    if (t == 32) {
        int i = 0;
        for (; i + 1 < count; i += 2) {
            const __m512i p0 = _mm512_loadu_si512(in + i * 64);
            const __m512i p1 = _mm512_loadu_si512(in + (i + 1) * 64);
            const __m512i x = _mm512_shuffle_i32x4(p0, p1, 0x44);
            const __m512i y = _mm512_shuffle_i32x4(p0, p1, 0xEE);
            _mm512_storeu_si512(out + i * 32, fbox512(x, y));
        }
        if (i < count)
            lower_block(out + i * 32, in + i * 64, 32);
        return;
    }
#endif
    const int len = t << 1;
    for (int i = 0; i < count; ++i) {
        lower_block(out + i * t, in + i * len, t);
    }
}

__attribute__((noinline)) static void upper_block_words(L *dst, const L *a, int t,
                                                        const Word *u_words) noexcept {
#if PLT_MODE == 5
    for (int i = 0; i < t; i += 16) {
        V b = sign8(wasm_v128_load(a + t + i), bits16(u_words[i / 32] >> (i & 16)));
        wasm_v128_store(dst + i,
                        wasm_i8x16_max(wasm_i8x16_add_sat(wasm_v128_load(a + i), b), wasm_i8x16_splat(-127)));
    }
#elif PLT_MODE == 0
    for (int i = 0; i < t; ++i) {
        const int u = (u_words[i >> 5] >> (i & 31)) & 1;
        int v = static_cast<int>(a[i]) + (u ? -static_cast<int>(a[i + t]) : static_cast<int>(a[i + t]));
        if (v > 127)
            v = 127;
        else if (v < -127)
            v = -127;
        dst[i] = static_cast<L>(v);
    }
#elif PLT_MODE == 1
    const __m128i bmask = _mm_load_si128((const __m128i *)kBitSign64);
    const __m128i shuf = _mm_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1);
    const __m128i zero = _mm_setzero_si128();
    const __m128i m127 = _mm_set1_epi8(-127);
    for (int i = 0; i < t; i += 32) {
        const Word w = u_words[i >> 5];
        for (int sub = 0; sub < 32; sub += 16) {
            const uint16_t bits = static_cast<uint16_t>((w >> sub) & 0xFFFFu);
            const __m128i rep = _mm_shuffle_epi8(_mm_cvtsi32_si128(bits), shuf);
            const __m128i sign =
                _mm_xor_si128(_mm_cmpeq_epi8(_mm_and_si128(rep, bmask), zero), _mm_set1_epi8(-1));
            const __m128i va = _mm_loadu_si128((const __m128i *)(a + i + sub));
            const __m128i vb = _mm_loadu_si128((const __m128i *)(a + i + sub + t));
            const __m128i s = _mm_adds_epi8(va, _mm_sub_epi8(_mm_xor_si128(vb, sign), sign));
            _mm_storeu_si128((__m128i *)(dst + i + sub), _mm_max_epi8(s, m127));
        }
    }
#elif PLT_MODE == 2
    const __m256i bmask = _mm256_load_si256((const __m256i *)kBitSign64);
    const __m256i shuf = _mm256_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2,
                                          2, 3, 3, 3, 3, 3, 3, 3, 3);
    const __m256i zero = _mm256_setzero_si256();
    const __m256i m127 = _mm256_set1_epi8(-127);
    for (int i = 0; i < t; i += 32) {
        const Word bits = u_words[i >> 5];
        const __m256i rep = _mm256_shuffle_epi8(_mm256_set1_epi32(static_cast<int>(bits)), shuf);
        const __m256i sign =
            _mm256_xor_si256(_mm256_cmpeq_epi8(_mm256_and_si256(rep, bmask), zero), _mm256_set1_epi8(-1));
        const __m256i va = _mm256_loadu_si256((const __m256i *)(a + i));
        const __m256i vb = _mm256_loadu_si256((const __m256i *)(a + i + t));
        const __m256i s = _mm256_adds_epi8(va, _mm256_sub_epi8(_mm256_xor_si256(vb, sign), sign));
        _mm256_storeu_si256((__m256i *)(dst + i), _mm256_max_epi8(s, m127));
    }
#elif PLT_MODE == 3
    const __m512i zero512 = _mm512_setzero_si512();
    const __m512i m127_512 = _mm512_set1_epi8(-127);
    int i = 0;
    for (; i + 64 <= t; i += 64) {
        const uint64_t bits64 =
            static_cast<uint64_t>(u_words[i >> 5]) | (static_cast<uint64_t>(u_words[(i >> 5) + 1]) << 32u);
        const __m512i va = _mm512_loadu_si512(a + i);
        const __m512i vb = _mm512_loadu_si512(a + i + t);
        const __m512i s = _mm512_adds_epi8(va, _mm512_mask_sub_epi8(vb, bits64, zero512, vb));
        _mm512_storeu_si512(dst + i, _mm512_max_epi8(s, m127_512));
    }
    if (i < t) {
        const __m256i zero = _mm256_setzero_si256();
        const __m256i m127 = _mm256_set1_epi8(-127);
        const Word bits = u_words[i >> 5];
        const __m256i va = _mm256_loadu_si256((const __m256i *)(a + i));
        const __m256i vb = _mm256_loadu_si256((const __m256i *)(a + i + t));
        const __m256i s = _mm256_adds_epi8(va, _mm256_mask_sub_epi8(vb, bits, zero, vb));
        _mm256_storeu_si256((__m256i *)(dst + i), _mm256_max_epi8(s, m127));
    }
#elif PLT_MODE == 4
    const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
    const int8x16_t m127 = vdupq_n_s8(-127);
    for (int i = 0; i < t; i += 32) {
        const Word w = u_words[i >> 5];
        for (int sub = 0; sub < 32; sub += 16) {
            const uint16_t bits = static_cast<uint16_t>((w >> sub) & 0xFFFFu);
            const uint8x16_t rep = vcombine_u8(vdup_n_u8(static_cast<uint8_t>(bits & 0xFFu)),
                                               vdup_n_u8(static_cast<uint8_t>(bits >> 8u)));
            const int8x16_t sign = vreinterpretq_s8_u8(vtstq_u8(rep, bmask));
            const int8x16_t va = vld1q_s8(a + i + sub);
            const int8x16_t vb = vld1q_s8(a + i + sub + t);
            const int8x16_t s = vqaddq_s8(va, vsubq_s8(veorq_s8(vb, sign), sign));
            vst1q_s8(dst + i + sub, vmaxq_s8(s, m127));
        }
    }
#endif
}

__attribute__((noinline)) static void upper_batch_t32(L *dst, const L *src, const U *right0,
                                                      const uint8_t *e_u8, const uint16_t *e_u16, int count,
                                                      bool prev_odd_zero) noexcept {
#if PLT_MODE == 3
    const __m512i zero512 = _mm512_setzero_si512();
    const __m512i m127_512 = _mm512_set1_epi8(-127);
    int i = 0;
    if (prev_odd_zero) {
        for (; i + 1 < count; i += 2) {
            const __m512i p0 = _mm512_loadu_si512(src + i * 64);
            const __m512i p1 = _mm512_loadu_si512(src + (i + 1) * 64);
            const __m512i va = _mm512_shuffle_i32x4(p0, p1, 0x44);
            const __m512i vb = _mm512_shuffle_i32x4(p0, p1, 0xEE);
            _mm512_storeu_si512(dst + i * 32, _mm512_max_epi8(_mm512_adds_epi8(va, vb), m127_512));
        }
        if (i < count) {
            const __m256i m127 = _mm256_set1_epi8(-127);
            const __m256i va = _mm256_loadu_si256((const __m256i *)(src + i * 64));
            const __m256i vb = _mm256_loadu_si256((const __m256i *)(src + i * 64 + 32));
            _mm256_storeu_si256((__m256i *)(dst + i * 32), _mm256_max_epi8(_mm256_adds_epi8(va, vb), m127));
        }
        return;
    }
    const Word *rw = reinterpret_cast<const Word *>(right0);
    for (; i + 1 < count; i += 2) {
        const int e0 = e_u8 ? static_cast<int>(e_u8[i]) : static_cast<int>(e_u16[i]);
        const int e1 = e_u8 ? static_cast<int>(e_u8[i + 1]) : static_cast<int>(e_u16[i + 1]);
        const __m512i p0 = _mm512_loadu_si512(src + e0 * 64);
        const __m512i p1 = _mm512_loadu_si512(src + e1 * 64);
        const __m512i va = _mm512_shuffle_i32x4(p0, p1, 0x44);
        const __m512i vb = _mm512_shuffle_i32x4(p0, p1, 0xEE);
        const uint64_t bits64 = static_cast<uint64_t>(rw[i]) | (static_cast<uint64_t>(rw[i + 1]) << 32u);
        const __m512i s = _mm512_adds_epi8(va, _mm512_mask_sub_epi8(vb, bits64, zero512, vb));
        _mm512_storeu_si512(dst + i * 32, _mm512_max_epi8(s, m127_512));
    }
    if (i < count) {
        const int e0 = e_u8 ? static_cast<int>(e_u8[i]) : static_cast<int>(e_u16[i]);
        upper_block_words(dst + i * 32, src + e0 * 64, 32, rw + i);
    }
#else
    if (prev_odd_zero) {
        static constexpr Word kZeroW = 0u;
        for (int i = 0; i < count; ++i) {
            upper_block_words(dst + i * 32, src + i * 64, 32, &kZeroW);
        }
        return;
    }
    const Word *rw = reinterpret_cast<const Word *>(right0);
    for (int i = 0; i < count; ++i) {
        const int e0 = e_u8 ? static_cast<int>(e_u8[i]) : static_cast<int>(e_u16[i]);
        upper_block_words(dst + i * 32, src + e0 * 64, 32, rw + i);
    }
#endif
}

#if PLT_MODE == 2 || PLT_MODE == 3
__attribute__((always_inline)) static inline int sumabs256(__m256i v) noexcept {
    const __m256i s = _mm256_sad_epu8(v, _mm256_setzero_si256());
    const __m128i t = _mm_add_epi32(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1));
    return _mm_cvtsi128_si32(t) + _mm_cvtsi128_si32(_mm_srli_si128(t, 8));
}
#endif

#if PLT_MODE == 4
// Load the two halves in the kernel that consumes them. Promoting a
// pointer argument to vectors keeps them live across other calls.
template <class T> static inline const T *neon_source(const T *p) {
#ifdef __clang__
    PLT_BARRIER("" : "+r"(p));
#endif
    return p;
}
#endif

__attribute__((noinline)) static void extract_hd_norm32(const L *q, Word &hd_out, int &norm_out) noexcept {
#if PLT_MODE == 5
    V x = wasm_v128_load(q), y = wasm_v128_load(q + 16);
    hd_out = mask32(x, y);
    norm_out = sum8(wasm_i8x16_abs(x)) + sum8(wasm_i8x16_abs(y));
#elif PLT_MODE == 0
    Word hd = 0u;
    int norm = 0;
    for (int i = 0; i < 32; ++i) {
        hd |= static_cast<Word>(q[i] < 0) << i;
        norm += (q[i] < 0) ? -static_cast<int>(q[i]) : static_cast<int>(q[i]);
    }
    hd_out = hd;
    norm_out = norm;
#elif PLT_MODE == 1
    const __m128i v0 = _mm_loadu_si128((const __m128i *)q);
    const __m128i lane_group_one = _mm_loadu_si128((const __m128i *)(q + 16));
    hd_out = static_cast<Word>(_mm_movemask_epi8(v0)) |
             (static_cast<Word>(_mm_movemask_epi8(lane_group_one)) << 16u);
    const __m128i s = _mm_add_epi32(_mm_sad_epu8(_mm_abs_epi8(v0), _mm_setzero_si128()),
                                    _mm_sad_epu8(_mm_abs_epi8(lane_group_one), _mm_setzero_si128()));
    norm_out = _mm_cvtsi128_si32(s) + _mm_cvtsi128_si32(_mm_srli_si128(s, 8));
#elif PLT_MODE == 2
    const __m256i v = _mm256_loadu_si256((const __m256i *)q);
    hd_out = static_cast<Word>(_mm256_movemask_epi8(v));
    norm_out = sumabs256(_mm256_abs_epi8(v));
#elif PLT_MODE == 3
    const __m256i v = _mm256_loadu_si256((const __m256i *)q);
    hd_out = static_cast<Word>(_mm256_movepi8_mask(v));
    norm_out = sumabs256(_mm256_abs_epi8(v));
#elif PLT_MODE == 4
    q = neon_source(q);
    const int8x16_t v0 = vld1q_s8(q);
    const int8x16_t lane_group_one = vld1q_s8(q + 16);
    const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
    const uint8x16_t m0 = vandq_u8(vcltq_s8(v0, vdupq_n_s8(0)), bmask);
    const uint8x16_t m1 = vandq_u8(vcltq_s8(lane_group_one, vdupq_n_s8(0)), bmask);
    const Word h0 =
        static_cast<Word>(vaddv_u8(vget_low_u8(m0))) | (static_cast<Word>(vaddv_u8(vget_high_u8(m0))) << 8u);
    const Word h1 =
        static_cast<Word>(vaddv_u8(vget_low_u8(m1))) | (static_cast<Word>(vaddv_u8(vget_high_u8(m1))) << 8u);
    hd_out = h0 | (h1 << 16u);
    norm_out = static_cast<int>(vaddlvq_u8(vreinterpretq_u8_s8(vabsq_s8(v0))) +
                                vaddlvq_u8(vreinterpretq_u8_s8(vabsq_s8(lane_group_one))));
#endif
}

static inline Word leaf_signs(const L *q) noexcept {
#if PLT_MODE == 3
    return Word(_mm256_movemask_epi8(_mm256_loadu_si256(reinterpret_cast<const __m256i *>(q))));
#elif PLT_MODE == 5
    return mask32(wasm_v128_load(q), wasm_v128_load(q + 16));
#else
    Word hd;
    int norm;
    extract_hd_norm32(q, hd, norm);
    return hd;
#endif
}

#if PLT_MODE == 3 || PLT_MODE == 5
static inline int adjust_leaf32(const L *q, bool zero_leaf) noexcept {
#else
BOBCAT_FEC_SSSE3_LEAF __attribute__((noinline)) static int adjust_leaf32(const L *q, bool zero_leaf) noexcept {
#endif
#if PLT_MODE == 5
    int adj = 16, pen = 0;
    for (int i = 0; i < 32; i += 16) {
        V v = wasm_v128_load(q + i), x = wasm_i8x16_abs(v), y = wasm_i8x16_splat(0);
        for (int j = 0; j < 64; j += 16)
            y = wasm_v128_or(
                y, wasm_i8x16_swizzle(wasm_v128_load(kFineJac + j), wasm_i8x16_sub(x, wasm_i8x16_splat(j))));
        adj += sum8(y);
        if (zero_leaf)
            pen += sum8(wasm_v128_and(x, wasm_i8x16_shr(v, 7)));
    }
    return (adj >> 5) + pen;
#elif PLT_MODE == 0
    int s = 16, t = 0;
    for (int i = 0; i < 32; ++i) {
        const int a = (q[i] < 0) ? -static_cast<int>(q[i]) : static_cast<int>(q[i]);
        s += kFineJac[(a < 63) ? a : 63];
        if (q[i] < 0)
            t -= static_cast<int>(q[i]);
    }
    return (s >> 5) + (zero_leaf ? t : 0);
#elif PLT_MODE == 1
    const __m128i zero = _mm_setzero_si128();
    const __m128i t0 = _mm_load_si128((const __m128i *)(kFineJac + 0));
    const __m128i t1 = _mm_load_si128((const __m128i *)(kFineJac + 16));
    const __m128i t2 = _mm_load_si128((const __m128i *)(kFineJac + 32));
    const __m128i t3 = _mm_load_si128((const __m128i *)(kFineJac + 48));
    int s = 16, neg = 0;
    for (int h = 0; h < 32; h += 16) {
        const __m128i v = _mm_loadu_si128((const __m128i *)(q + h));
        const __m128i a = _mm_abs_epi8(v);
        const __m128i lo = _mm_and_si128(a, _mm_set1_epi8(15));
        const __m128i b0 = _mm_blendv_epi8(_mm_shuffle_epi8(t0, lo), _mm_shuffle_epi8(t1, lo),
                                           _mm_cmpgt_epi8(a, _mm_set1_epi8(15)));
        const __m128i b1 = _mm_blendv_epi8(_mm_shuffle_epi8(t2, lo), _mm_shuffle_epi8(t3, lo),
                                           _mm_cmpgt_epi8(a, _mm_set1_epi8(47)));
        __m128i val = _mm_blendv_epi8(b0, b1, _mm_cmpgt_epi8(a, _mm_set1_epi8(31)));
        val = _mm_andnot_si128(_mm_cmpgt_epi8(a, _mm_set1_epi8(63)), val);
        const __m128i rs = _mm_sad_epu8(val, zero);
        s += _mm_cvtsi128_si32(rs) + _mm_cvtsi128_si32(_mm_srli_si128(rs, 8));
        if (zero_leaf) {
            const __m128i rn = _mm_sad_epu8(_mm_and_si128(a, _mm_cmpgt_epi8(zero, v)), zero);
            neg += _mm_cvtsi128_si32(rn) + _mm_cvtsi128_si32(_mm_srli_si128(rn, 8));
        }
    }
    return (s >> 5) + neg;
#elif PLT_MODE == 3
    const __m256i x = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(q));
    const __m256i m = _mm256_min_epu8(_mm256_abs_epi8(x), _mm256_set1_epi8(63));
    auto weights = _mm512_permutex2var_epi16(
        _mm512_cvtepu8_epi16(_mm256_load_si256(reinterpret_cast<const __m256i *>(kFineJac))),
        _mm512_cvtepu8_epi16(m),
        _mm512_cvtepu8_epi16(_mm256_load_si256(reinterpret_cast<const __m256i *>(kFineJac + 32))));
    const int c = (sumabs256(_mm512_cvtepi16_epi8(weights)) + 16) >> 5;
    if (!zero_leaf)
        return c;
    return c + sumabs256(_mm256_abs_epi8(_mm256_min_epi8(x, _mm256_setzero_si256())));
#elif PLT_MODE == 2
    const __m256i zero = _mm256_setzero_si256();
    const __m256i v = _mm256_loadu_si256((const __m256i *)q);
    const __m256i a = _mm256_abs_epi8(v);
    const __m256i lo = _mm256_and_si256(a, _mm256_set1_epi8(15));
    const __m256i t0 = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)(kFineJac + 0)));
    const __m256i t1 = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)(kFineJac + 16)));
    const __m256i t2 = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)(kFineJac + 32)));
    const __m256i t3 = _mm256_broadcastsi128_si256(_mm_load_si128((const __m128i *)(kFineJac + 48)));
    const __m256i b0 = _mm256_blendv_epi8(_mm256_shuffle_epi8(t0, lo), _mm256_shuffle_epi8(t1, lo),
                                          _mm256_cmpgt_epi8(a, _mm256_set1_epi8(15)));
    const __m256i b1 = _mm256_blendv_epi8(_mm256_shuffle_epi8(t2, lo), _mm256_shuffle_epi8(t3, lo),
                                          _mm256_cmpgt_epi8(a, _mm256_set1_epi8(47)));
    __m256i val = _mm256_blendv_epi8(b0, b1, _mm256_cmpgt_epi8(a, _mm256_set1_epi8(31)));
    val = _mm256_andnot_si256(_mm256_cmpgt_epi8(a, _mm256_set1_epi8(63)), val);
    const int c = (sumabs256(val) + 16) >> 5;
    if (!zero_leaf)
        return c;
    return c + sumabs256(_mm256_and_si256(a, _mm256_cmpgt_epi8(zero, v)));
#elif PLT_MODE == 4
    q = neon_source(q);
    const uint8x16x4_t tbl = vld1q_u8_x4(kFineJac);
    const int8x16_t v0 = vld1q_s8(q);
    const int8x16_t lane_group_one = vld1q_s8(q + 16);
    const uint8x16_t a0 = vreinterpretq_u8_s8(vabsq_s8(v0));
    const uint8x16_t a1 = vreinterpretq_u8_s8(vabsq_s8(lane_group_one));
    const int s = 16 + static_cast<int>(vaddlvq_u8(vqtbl4q_u8(tbl, a0)) + vaddlvq_u8(vqtbl4q_u8(tbl, a1)));
    if (!zero_leaf)
        return s >> 5;
    const uint8x16_t n0 = vandq_u8(a0, vcltq_s8(v0, vdupq_n_s8(0)));
    const uint8x16_t n1 = vandq_u8(a1, vcltq_s8(lane_group_one, vdupq_n_s8(0)));
    return (s >> 5) + static_cast<int>(vaddlvq_u8(n0) + vaddlvq_u8(n1));
#endif
}

__attribute__((noinline)) static int quote_mask32(const L *q, Word e) noexcept {
    if (e == 0u)
        return 0;
#if PLT_MODE == 5
    return sum8(wasm_v128_and(bits16(e), wasm_i8x16_abs(wasm_v128_load(q)))) +
           sum8(wasm_v128_and(bits16(e >> 16), wasm_i8x16_abs(wasm_v128_load(q + 16))));
#elif PLT_MODE == 3
    return sumabs256(_mm256_maskz_abs_epi8(e, _mm256_loadu_si256((const __m256i *)q)));
#elif PLT_MODE == 2
    const __m256i bmask = _mm256_load_si256((const __m256i *)kBitSign64);
    const __m256i shuf = _mm256_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2,
                                          2, 3, 3, 3, 3, 3, 3, 3, 3);
    const __m256i rep = _mm256_shuffle_epi8(_mm256_set1_epi32(static_cast<int>(e)), shuf);
    const __m256i z = _mm256_cmpeq_epi8(_mm256_and_si256(rep, bmask), _mm256_setzero_si256());
    const __m256i mag = _mm256_abs_epi8(_mm256_loadu_si256((const __m256i *)q));
    return sumabs256(_mm256_andnot_si256(z, mag));
#elif PLT_MODE == 1
    const __m128i bmask = _mm_load_si128((const __m128i *)kBitSign64);
    const __m128i shuf = _mm_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1);
    const __m128i zero = _mm_setzero_si128();
    int c = 0;
    for (int i = 0; i < 32; i += 16) {
        const __m128i rep = _mm_shuffle_epi8(_mm_cvtsi32_si128(static_cast<int>(e & 0xFFFFu)), shuf);
        const __m128i z = _mm_cmpeq_epi8(_mm_and_si128(rep, bmask), zero);
        const __m128i mag = _mm_abs_epi8(_mm_loadu_si128((const __m128i *)(q + i)));
        const __m128i s = _mm_sad_epu8(_mm_andnot_si128(z, mag), zero);
        c += _mm_cvtsi128_si32(s) + _mm_cvtsi128_si32(_mm_srli_si128(s, 8));
        e >>= 16u;
    }
    return c;
#elif PLT_MODE == 4
    const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
    const uint8x16_t r0 = vcombine_u8(vdup_n_u8(static_cast<uint8_t>(e & 0xFFu)),
                                      vdup_n_u8(static_cast<uint8_t>((e >> 8u) & 0xFFu)));
    const uint8x16_t r1 = vcombine_u8(vdup_n_u8(static_cast<uint8_t>((e >> 16u) & 0xFFu)),
                                      vdup_n_u8(static_cast<uint8_t>(e >> 24u)));
    const uint8x16_t m0 = vandq_u8(vtstq_u8(r0, bmask), vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(q))));
    const uint8x16_t m1 = vandq_u8(vtstq_u8(r1, bmask), vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(q + 16))));
    return static_cast<int>(vaddlvq_u8(m0) + vaddlvq_u8(m1));
#else
    int c = 0;
    while (e != 0u) {
        const int j = first_set32(e);
        c += (q[j] < 0) ? -static_cast<int>(q[j]) : static_cast<int>(q[j]);
        e &= (e - 1u);
    }
    return c;
#endif
}

__attribute__((noinline)) static Word live_mask32(const L *q, int bound) noexcept {
    if (bound <= 0)
        return 0u;
    if (bound > 127)
        return ~0u;
#if PLT_MODE == 5
    V lim = wasm_i8x16_splat(bound);
    return mask32(wasm_i8x16_lt(wasm_i8x16_abs(wasm_v128_load(q)), lim),
                  wasm_i8x16_lt(wasm_i8x16_abs(wasm_v128_load(q + 16)), lim));
#elif PLT_MODE == 3
    const __m256i v = _mm256_abs_epi8(_mm256_loadu_si256((const __m256i *)q));
    return static_cast<Word>(_mm256_cmplt_epu8_mask(v, _mm256_set1_epi8(static_cast<char>(bound))));
#elif PLT_MODE == 2
    const __m256i v = _mm256_abs_epi8(_mm256_loadu_si256((const __m256i *)q));
    return static_cast<Word>(
        _mm256_movemask_epi8(_mm256_cmpgt_epi8(_mm256_set1_epi8(static_cast<char>(bound)), v)));
#elif PLT_MODE == 1
    const __m128i lim = _mm_set1_epi8(static_cast<char>(bound));
    const __m128i v0 = _mm_abs_epi8(_mm_loadu_si128((const __m128i *)q));
    const __m128i lane_group_one = _mm_abs_epi8(_mm_loadu_si128((const __m128i *)(q + 16)));
    return static_cast<Word>(_mm_movemask_epi8(_mm_cmpgt_epi8(lim, v0))) |
           (static_cast<Word>(_mm_movemask_epi8(_mm_cmpgt_epi8(lim, lane_group_one))) << 16u);
#elif PLT_MODE == 4
    const int8x16_t lim = vdupq_n_s8(static_cast<int8_t>(bound));
    const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
    const uint8x16_t m0 = vandq_u8(vcltq_s8(vabsq_s8(vld1q_s8(q)), lim), bmask);
    const uint8x16_t m1 = vandq_u8(vcltq_s8(vabsq_s8(vld1q_s8(q + 16)), lim), bmask);
    const Word h0 =
        static_cast<Word>(vaddv_u8(vget_low_u8(m0))) | (static_cast<Word>(vaddv_u8(vget_high_u8(m0))) << 8u);
    const Word h1 =
        static_cast<Word>(vaddv_u8(vget_low_u8(m1))) | (static_cast<Word>(vaddv_u8(vget_high_u8(m1))) << 8u);
    return h0 | (h1 << 16u);
#else
    Word v = 0u;
    for (int i = 0; i < 32; ++i) {
        const int a = (q[i] < 0) ? -static_cast<int>(q[i]) : static_cast<int>(q[i]);
        if (a < bound)
            v |= (1u << i);
    }
    return v;
#endif
}

static inline int total_abs_frame(const L *y, int n_bits) noexcept {
    int total = 0, i = 0;
#if PLT_MODE == 2 || PLT_MODE == 3
    for (; i + 32 <= n_bits; i += 32) {
        total += sumabs256(_mm256_abs_epi8(_mm256_loadu_si256((const __m256i *)(y + i))));
    }
#elif PLT_MODE == 1
    const __m128i zero = _mm_setzero_si128();
    for (; i + 16 <= n_bits; i += 16) {
        const __m128i s = _mm_sad_epu8(_mm_abs_epi8(_mm_loadu_si128((const __m128i *)(y + i))), zero);
        total += _mm_cvtsi128_si32(s) + _mm_cvtsi128_si32(_mm_srli_si128(s, 8));
    }
#elif PLT_MODE == 4
    for (; i + 16 <= n_bits; i += 16) {
        total += static_cast<int>(vaddlvq_u8(vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(y + i)))));
    }
#endif
    for (; i < n_bits; ++i) {
        total += (y[i] < 0) ? -static_cast<int>(y[i]) : static_cast<int>(y[i]);
    }
    return total;
}

static inline int score_words_codeword(const L *y, const Word *x_words, int n_bits) noexcept {
    int cost = 0, i = 0;
    for (; i + 32 <= n_bits; i += 32) {
        const Word lbl = x_words[i >> 5];
        Word hd = 0u;
        int dummy = 0;
        extract_hd_norm32(y + i, hd, dummy);
        cost += quote_mask32(y + i, lbl ^ hd);
    }
    for (; i < n_bits; ++i) {
        const int xb = (x_words[i >> 5] >> (i & 31)) & 1;
        if (xb ^ static_cast<int>(y[i] < 0)) {
            cost += (y[i] < 0) ? -static_cast<int>(y[i]) : static_cast<int>(y[i]);
        }
    }
    return cost;
}

__attribute__((noinline)) static void fast_fold_bytes(U *dst, const U *src, int mother) noexcept {
#if PLT_MODE == 2 || PLT_MODE == 3
    auto load_fold256 = [&](int idx) noexcept -> __m256i {
        __m256i t = _mm256_loadu_si256((const __m256i *)(src + 32 * idx));
        t = _mm256_xor_si256(t, _mm256_slli_epi64(t, 32));
        t = _mm256_xor_si256(t, _mm256_slli_si256(t, 8));
        return _mm256_xor_si256(t, _mm256_permute2x128_si256(t, t, 0x08));
    };
    if (mother == 256) {
        _mm256_storeu_si256((__m256i *)dst, load_fold256(0));
        return;
    }
    if (mother == 512) {
        __m256i u0 = load_fold256(0), u1 = load_fold256(1);
        u1 = _mm256_xor_si256(u1, u0);
        _mm256_storeu_si256((__m256i *)(dst + 0), u0);
        _mm256_storeu_si256((__m256i *)(dst + 32), u1);
        return;
    }
    if (mother == 1024) {
        __m256i u0 = load_fold256(0), u1 = load_fold256(1), u2 = load_fold256(2), u3 = load_fold256(3);
        u1 = _mm256_xor_si256(u1, u0);
        u3 = _mm256_xor_si256(u3, u2);
        u2 = _mm256_xor_si256(u2, u0);
        u3 = _mm256_xor_si256(u3, u1);
        _mm256_storeu_si256((__m256i *)(dst + 0), u0);
        _mm256_storeu_si256((__m256i *)(dst + 32), u1);
        _mm256_storeu_si256((__m256i *)(dst + 64), u2);
        _mm256_storeu_si256((__m256i *)(dst + 96), u3);
        return;
    }
    if (mother == 2048) {
        __m256i u0 = load_fold256(0), u1 = load_fold256(1), u2 = load_fold256(2), u3 = load_fold256(3);
        __m256i u4 = load_fold256(4), u5 = load_fold256(5), u6 = load_fold256(6), u7 = load_fold256(7);
        u1 = _mm256_xor_si256(u1, u0);
        u3 = _mm256_xor_si256(u3, u2);
        u5 = _mm256_xor_si256(u5, u4);
        u7 = _mm256_xor_si256(u7, u6);
        u2 = _mm256_xor_si256(u2, u0);
        u3 = _mm256_xor_si256(u3, u1);
        u6 = _mm256_xor_si256(u6, u4);
        u7 = _mm256_xor_si256(u7, u5);
        u4 = _mm256_xor_si256(u4, u0);
        u5 = _mm256_xor_si256(u5, u1);
        u6 = _mm256_xor_si256(u6, u2);
        u7 = _mm256_xor_si256(u7, u3);
        _mm256_storeu_si256((__m256i *)(dst + 0), u0);
        _mm256_storeu_si256((__m256i *)(dst + 32), u1);
        _mm256_storeu_si256((__m256i *)(dst + 64), u2);
        _mm256_storeu_si256((__m256i *)(dst + 96), u3);
        _mm256_storeu_si256((__m256i *)(dst + 128), u4);
        _mm256_storeu_si256((__m256i *)(dst + 160), u5);
        _mm256_storeu_si256((__m256i *)(dst + 192), u6);
        _mm256_storeu_si256((__m256i *)(dst + 224), u7);
        return;
    }
#elif PLT_MODE == 1
    if (mother >= 256 && mother <= 2048) {
        const int n128 = mother >> 7;
        for (int i = 0; i < n128; ++i) {
            __m128i t = _mm_loadu_si128((const __m128i *)(src + 16 * i));
            t = _mm_xor_si128(t, _mm_slli_epi64(t, 32));
            t = _mm_xor_si128(t, _mm_slli_si128(t, 8));
            _mm_storeu_si128((__m128i *)(dst + 16 * i), t);
        }
        for (int s = 1; s < n128; s <<= 1) {
            for (int i = 0; i < n128; ++i) {
                if (i & s) {
                    const __m128i a = _mm_loadu_si128((const __m128i *)(dst + 16 * i));
                    const __m128i b = _mm_loadu_si128((const __m128i *)(dst + 16 * (i - s)));
                    _mm_storeu_si128((__m128i *)(dst + 16 * i), _mm_xor_si128(a, b));
                }
            }
        }
        return;
    }
#elif PLT_MODE == 4
    auto load_fold128 = [&](int idx) noexcept -> uint64x2_t {
        uint64x2_t t = vreinterpretq_u64_u8(vld1q_u8(src + 16 * idx));
        t = veorq_u64(t, vshlq_n_u64(t, 32));
        const uint64x1_t lo = vget_low_u64(t);
        return vcombine_u64(lo, veor_u64(vget_high_u64(t), lo));
    };
    if (mother == 256) {
        uint64x2_t u0 = load_fold128(0), u1 = load_fold128(1);
        u1 = veorq_u64(u1, u0);
        vst1q_u8(dst + 0, vreinterpretq_u8_u64(u0));
        vst1q_u8(dst + 16, vreinterpretq_u8_u64(u1));
        return;
    }
    if (mother == 512) {
        uint64x2_t u0 = load_fold128(0), u1 = load_fold128(1), u2 = load_fold128(2), u3 = load_fold128(3);
        u1 = veorq_u64(u1, u0);
        u3 = veorq_u64(u3, u2);
        u2 = veorq_u64(u2, u0);
        u3 = veorq_u64(u3, u1);
        vst1q_u8(dst + 0, vreinterpretq_u8_u64(u0));
        vst1q_u8(dst + 16, vreinterpretq_u8_u64(u1));
        vst1q_u8(dst + 32, vreinterpretq_u8_u64(u2));
        vst1q_u8(dst + 48, vreinterpretq_u8_u64(u3));
        return;
    }
    if (mother == 1024) {
        uint64x2_t u0 = load_fold128(0), u1 = load_fold128(1), u2 = load_fold128(2), u3 = load_fold128(3);
        uint64x2_t u4 = load_fold128(4), u5 = load_fold128(5), u6 = load_fold128(6), u7 = load_fold128(7);
        u1 = veorq_u64(u1, u0);
        u3 = veorq_u64(u3, u2);
        u5 = veorq_u64(u5, u4);
        u7 = veorq_u64(u7, u6);
        u2 = veorq_u64(u2, u0);
        u3 = veorq_u64(u3, u1);
        u6 = veorq_u64(u6, u4);
        u7 = veorq_u64(u7, u5);
        u4 = veorq_u64(u4, u0);
        u5 = veorq_u64(u5, u1);
        u6 = veorq_u64(u6, u2);
        u7 = veorq_u64(u7, u3);
        vst1q_u8(dst + 0, vreinterpretq_u8_u64(u0));
        vst1q_u8(dst + 16, vreinterpretq_u8_u64(u1));
        vst1q_u8(dst + 32, vreinterpretq_u8_u64(u2));
        vst1q_u8(dst + 48, vreinterpretq_u8_u64(u3));
        vst1q_u8(dst + 64, vreinterpretq_u8_u64(u4));
        vst1q_u8(dst + 80, vreinterpretq_u8_u64(u5));
        vst1q_u8(dst + 96, vreinterpretq_u8_u64(u6));
        vst1q_u8(dst + 112, vreinterpretq_u8_u64(u7));
        return;
    }
    if (mother == 2048) {
        // Two 8-vector subset-XOR halves (24 usable Q regs under -ffixed-v8..v15 => 0 spills):
        for (int hf = 0; hf < 2; ++hf) {
            uint64x2_t u0 = load_fold128(8 * hf + 0), u1 = load_fold128(8 * hf + 1);
            uint64x2_t u2 = load_fold128(8 * hf + 2), u3 = load_fold128(8 * hf + 3);
            uint64x2_t u4 = load_fold128(8 * hf + 4), u5 = load_fold128(8 * hf + 5);
            uint64x2_t u6 = load_fold128(8 * hf + 6), u7 = load_fold128(8 * hf + 7);
            u1 = veorq_u64(u1, u0);
            u3 = veorq_u64(u3, u2);
            u5 = veorq_u64(u5, u4);
            u7 = veorq_u64(u7, u6);
            u2 = veorq_u64(u2, u0);
            u3 = veorq_u64(u3, u1);
            u6 = veorq_u64(u6, u4);
            u7 = veorq_u64(u7, u5);
            u4 = veorq_u64(u4, u0);
            u5 = veorq_u64(u5, u1);
            u6 = veorq_u64(u6, u2);
            u7 = veorq_u64(u7, u3);
            if (hf == 1) {
                u0 = veorq_u64(u0, vreinterpretq_u64_u8(vld1q_u8(dst + 0)));
                u1 = veorq_u64(u1, vreinterpretq_u64_u8(vld1q_u8(dst + 16)));
                u2 = veorq_u64(u2, vreinterpretq_u64_u8(vld1q_u8(dst + 32)));
                u3 = veorq_u64(u3, vreinterpretq_u64_u8(vld1q_u8(dst + 48)));
                u4 = veorq_u64(u4, vreinterpretq_u64_u8(vld1q_u8(dst + 64)));
                u5 = veorq_u64(u5, vreinterpretq_u64_u8(vld1q_u8(dst + 80)));
                u6 = veorq_u64(u6, vreinterpretq_u64_u8(vld1q_u8(dst + 96)));
                u7 = veorq_u64(u7, vreinterpretq_u64_u8(vld1q_u8(dst + 112)));
            }
            U *dh = dst + 128 * hf;
            vst1q_u8(dh + 0, vreinterpretq_u8_u64(u0));
            vst1q_u8(dh + 16, vreinterpretq_u8_u64(u1));
            vst1q_u8(dh + 32, vreinterpretq_u8_u64(u2));
            vst1q_u8(dh + 48, vreinterpretq_u8_u64(u3));
            vst1q_u8(dh + 64, vreinterpretq_u8_u64(u4));
            vst1q_u8(dh + 80, vreinterpretq_u8_u64(u5));
            vst1q_u8(dh + 96, vreinterpretq_u8_u64(u6));
            vst1q_u8(dh + 112, vreinterpretq_u8_u64(u7));
        }
        return;
    }
#endif
    std::memcpy(dst, src, static_cast<size_t>(mother >> 3));
    plotkin_wire::fold(reinterpret_cast<Word *>(dst), mother / 32);
}

__attribute__((noinline)) static void xor_bytes_fast(U *dst, const U *lhs, const U *rhs, int len) noexcept {
    int i = 0;
#if PLT_MODE == 3
    for (; i + 64 <= len; i += 64) {
        _mm512_storeu_si512(dst + i,
                            _mm512_xor_si512(_mm512_loadu_si512(lhs + i), _mm512_loadu_si512(rhs + i)));
    }
#endif
#if PLT_MODE == 2 || PLT_MODE == 3
    for (; i + 32 <= len; i += 32) {
        _mm256_storeu_si256((__m256i *)(dst + i),
                            _mm256_xor_si256(_mm256_loadu_si256((const __m256i *)(lhs + i)),
                                             _mm256_loadu_si256((const __m256i *)(rhs + i))));
    }
#endif
#if PLT_MODE == 1 || PLT_MODE == 2 || PLT_MODE == 3
    for (; i + 16 <= len; i += 16) {
        _mm_storeu_si128((__m128i *)(dst + i), _mm_xor_si128(_mm_loadu_si128((const __m128i *)(lhs + i)),
                                                             _mm_loadu_si128((const __m128i *)(rhs + i))));
    }
#elif PLT_MODE == 4
    for (; i + 16 <= len; i += 16) {
        vst1q_u8(dst + i, veorq_u8(vld1q_u8(lhs + i), vld1q_u8(rhs + i)));
    }
#endif
    for (; i + 8 <= len; i += 8) {
        uint64_t a = 0, b = 0;
        std::memcpy(&a, lhs + i, 8);
        std::memcpy(&b, rhs + i, 8);
        a ^= b;
        std::memcpy(dst + i, &a, 8);
    }
    if (i + 4 <= len) {
        Word a = 0, b = 0;
        std::memcpy(&a, lhs + i, 4);
        std::memcpy(&b, rhs + i, 4);
        a ^= b;
        std::memcpy(dst + i, &a, 4);
    }
}

__attribute__((noinline)) static int sums32_exact_words(const Word *x_words, const L *y, int mother,
                                                        int y_tot, S *mag_out, S *s_scratch,
                                                        Word &hard_out) noexcept {
    (void)s_scratch;
#if PLT_MODE == 5
    V x[4] = {};
    for (int i = 0; i < mother; i += 32)
        for (int j = 0; j < 2; j++) {
            V t = sign8(wasm_v128_load(y + i + 16 * j), bits16(x_words[i / 32] >> (16 * j)));
            x[j * 2] = wasm_i16x8_add(x[j * 2], wasm_i16x8_extend_low_i8x16(t));
            x[j * 2 + 1] = wasm_i16x8_add(x[j * 2 + 1], wasm_i16x8_extend_high_i8x16(t));
        }
    hard_out = 0;
    for (int j = 0; j < 4; j++) {
        hard_out |= Word(wasm_i16x8_bitmask(x[j])) << (8 * j);
        V m = wasm_i16x8_abs(x[j]);
        wasm_v128_store(mag_out + 8 * j, m);
        y_tot -= sum16(m);
    }
    return y_tot >> 1;
#elif PLT_MODE == 3
    __m512i acc32 = _mm512_setzero_si512();
    const __m512i zero512 = _mm512_setzero_si512();
    int j = 0;
    for (; j + 64 <= mother; j += 64) {
        const uint64_t w64 =
            static_cast<uint64_t>(x_words[j >> 5]) | (static_cast<uint64_t>(x_words[(j >> 5) + 1]) << 32u);
        __m512i t = _mm512_loadu_si512(y + j);
        t = _mm512_mask_sub_epi8(t, w64, zero512, t);
        const __m512i s0 = _mm512_cvtepi8_epi16(_mm512_castsi512_si256(t));
        const __m512i s1 = _mm512_cvtepi8_epi16(_mm512_extracti64x4_epi64(t, 1));
        acc32 = _mm512_add_epi16(acc32, _mm512_add_epi16(s0, s1));
    }
    if (j < mother) {
        const Word w = x_words[j >> 5];
        __m256i t = _mm256_loadu_si256((const __m256i *)(y + j));
        t = _mm256_mask_sub_epi8(t, w, _mm256_setzero_si256(), t);
        acc32 = _mm512_add_epi16(acc32, _mm512_cvtepi8_epi16(t));
    }
    hard_out = static_cast<Word>(_mm512_movepi16_mask(acc32));
    const __m512i mag32 = _mm512_abs_epi16(acc32);
    _mm512_storeu_si512(mag_out, mag32);
    const __m256i a0 = _mm512_castsi512_si256(mag32);
    const __m256i a1 = _mm512_extracti64x4_epi64(mag32, 1);
    const __m256i ones = _mm256_set1_epi16(1);
    const __m256i s256 = _mm256_add_epi32(_mm256_madd_epi16(a0, ones), _mm256_madd_epi16(a1, ones));
    const __m128i s128 = _mm_add_epi32(_mm256_castsi256_si128(s256), _mm256_extracti128_si256(s256, 1));
    const __m128i s64 = _mm_add_epi32(s128, _mm_srli_si128(s128, 8));
    const int total = _mm_cvtsi128_si32(s64) + _mm_cvtsi128_si32(_mm_srli_si128(s64, 4));
    return (y_tot - total) >> 1;
#elif PLT_MODE == 2
    __m256i acc0 = _mm256_setzero_si256();
    __m256i acc1 = _mm256_setzero_si256();
    const __m256i bmask = _mm256_load_si256((const __m256i *)kBitSign64);
    const __m256i shuf = _mm256_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2,
                                          2, 3, 3, 3, 3, 3, 3, 3, 3);
    const __m256i zero = _mm256_setzero_si256();
    for (int j = 0; j < mother; j += 32) {
        const Word w = x_words[j >> 5];
        const __m256i rep = _mm256_shuffle_epi8(_mm256_set1_epi32(static_cast<int>(w)), shuf);
        const __m256i sign =
            _mm256_xor_si256(_mm256_cmpeq_epi8(_mm256_and_si256(rep, bmask), zero), _mm256_set1_epi8(-1));
        __m256i t = _mm256_loadu_si256((const __m256i *)(y + j));
        t = _mm256_sub_epi8(_mm256_xor_si256(t, sign), sign);
        acc0 = _mm256_add_epi16(acc0, _mm256_cvtepi8_epi16(_mm256_castsi256_si128(t)));
        acc1 = _mm256_add_epi16(acc1, _mm256_cvtepi8_epi16(_mm256_extracti128_si256(t, 1)));
    }
    const __m256i pk = _mm256_packs_epi16(_mm256_srai_epi16(acc0, 15), _mm256_srai_epi16(acc1, 15));
    const uint32_t raw_m = static_cast<uint32_t>(_mm256_movemask_epi8(pk));
    hard_out = (raw_m & 0xFF0000FFu) | ((raw_m & 0x0000FF00u) << 8u) | ((raw_m & 0x00FF0000u) >> 8u);
    const __m256i a0 = _mm256_abs_epi16(acc0);
    const __m256i a1 = _mm256_abs_epi16(acc1);
    _mm256_storeu_si256((__m256i *)mag_out, a0);
    _mm256_storeu_si256((__m256i *)(mag_out + 16), a1);
    const __m256i ones = _mm256_set1_epi16(1);
    const __m256i s256 = _mm256_add_epi32(_mm256_madd_epi16(a0, ones), _mm256_madd_epi16(a1, ones));
    const __m128i s128 = _mm_add_epi32(_mm256_castsi256_si128(s256), _mm256_extracti128_si256(s256, 1));
    const __m128i s64 = _mm_add_epi32(s128, _mm_srli_si128(s128, 8));
    const int total = _mm_cvtsi128_si32(s64) + _mm_cvtsi128_si32(_mm_srli_si128(s64, 4));
    return (y_tot - total) >> 1;
#elif PLT_MODE == 1
    __m128i acc0 = _mm_setzero_si128(), acc1 = _mm_setzero_si128();
    __m128i acc2 = _mm_setzero_si128(), acc3 = _mm_setzero_si128();
    const __m128i bmask = _mm_load_si128((const __m128i *)kBitSign64);
    const __m128i shuf = _mm_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1);
    const __m128i zero = _mm_setzero_si128();
    for (int j = 0; j < mother; j += 32) {
        const Word w = x_words[j >> 5];
        const __m128i r0 = _mm_shuffle_epi8(_mm_cvtsi32_si128(static_cast<int>(w & 0xFFFFu)), shuf);
        const __m128i r1 = _mm_shuffle_epi8(_mm_cvtsi32_si128(static_cast<int>(w >> 16u)), shuf);
        const __m128i sgn0 = _mm_xor_si128(_mm_cmpeq_epi8(_mm_and_si128(r0, bmask), zero), _mm_set1_epi8(-1));
        const __m128i sgn1 = _mm_xor_si128(_mm_cmpeq_epi8(_mm_and_si128(r1, bmask), zero), _mm_set1_epi8(-1));
        __m128i t0 = _mm_loadu_si128((const __m128i *)(y + j));
        __m128i t1 = _mm_loadu_si128((const __m128i *)(y + j + 16));
        t0 = _mm_sub_epi8(_mm_xor_si128(t0, sgn0), sgn0);
        t1 = _mm_sub_epi8(_mm_xor_si128(t1, sgn1), sgn1);
        acc0 = _mm_add_epi16(acc0, _mm_cvtepi8_epi16(t0));
        acc1 = _mm_add_epi16(acc1, _mm_cvtepi8_epi16(_mm_srli_si128(t0, 8)));
        acc2 = _mm_add_epi16(acc2, _mm_cvtepi8_epi16(t1));
        acc3 = _mm_add_epi16(acc3, _mm_cvtepi8_epi16(_mm_srli_si128(t1, 8)));
    }
    const __m128i pk0 = _mm_packs_epi16(_mm_srai_epi16(acc0, 15), _mm_srai_epi16(acc1, 15));
    const __m128i pk1 = _mm_packs_epi16(_mm_srai_epi16(acc2, 15), _mm_srai_epi16(acc3, 15));
    hard_out = static_cast<Word>(_mm_movemask_epi8(pk0)) | (static_cast<Word>(_mm_movemask_epi8(pk1)) << 16u);
    const __m128i m0 = _mm_abs_epi16(acc0), m1 = _mm_abs_epi16(acc1);
    const __m128i m2 = _mm_abs_epi16(acc2), m3 = _mm_abs_epi16(acc3);
    _mm_storeu_si128((__m128i *)(mag_out + 0), m0);
    _mm_storeu_si128((__m128i *)(mag_out + 8), m1);
    _mm_storeu_si128((__m128i *)(mag_out + 16), m2);
    _mm_storeu_si128((__m128i *)(mag_out + 24), m3);
    const __m128i ones = _mm_set1_epi16(1);
    const __m128i s32 = _mm_add_epi32(_mm_add_epi32(_mm_madd_epi16(m0, ones), _mm_madd_epi16(m1, ones)),
                                      _mm_add_epi32(_mm_madd_epi16(m2, ones), _mm_madd_epi16(m3, ones)));
    const __m128i s64 = _mm_add_epi32(s32, _mm_srli_si128(s32, 8));
    const int total = _mm_cvtsi128_si32(s64) + _mm_cvtsi128_si32(_mm_srli_si128(s64, 4));
    return (y_tot - total) >> 1;
#elif PLT_MODE == 4
    int16x8_t acc0 = vdupq_n_s16(0), acc1 = vdupq_n_s16(0);
    int16x8_t acc2 = vdupq_n_s16(0), acc3 = vdupq_n_s16(0);
    const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
    for (int j = 0; j < mother; j += 32) {
        const Word w = x_words[j >> 5];
        const uint8x16_t r0 = vcombine_u8(vdup_n_u8(static_cast<uint8_t>(w & 0xFFu)),
                                          vdup_n_u8(static_cast<uint8_t>((w >> 8u) & 0xFFu)));
        const uint8x16_t r1 = vcombine_u8(vdup_n_u8(static_cast<uint8_t>((w >> 16u) & 0xFFu)),
                                          vdup_n_u8(static_cast<uint8_t>(w >> 24u)));
        const int8x16_t sgn0 = vreinterpretq_s8_u8(vtstq_u8(r0, bmask));
        const int8x16_t sgn1 = vreinterpretq_s8_u8(vtstq_u8(r1, bmask));
        int8x16_t t0 = vld1q_s8(y + j);
        int8x16_t t1 = vld1q_s8(y + j + 16);
        t0 = vsubq_s8(veorq_s8(t0, sgn0), sgn0);
        t1 = vsubq_s8(veorq_s8(t1, sgn1), sgn1);
        acc0 = vaddw_s8(acc0, vget_low_s8(t0));
        acc1 = vaddw_s8(acc1, vget_high_s8(t0));
        acc2 = vaddw_s8(acc2, vget_low_s8(t1));
        acc3 = vaddw_s8(acc3, vget_high_s8(t1));
    }
    const int16x8_t z16 = vdupq_n_s16(0);
    const uint8x16_t n01 =
        vandq_u8(vcombine_u8(vmovn_u16(vcltq_s16(acc0, z16)), vmovn_u16(vcltq_s16(acc1, z16))), bmask);
    const uint8x16_t n23 =
        vandq_u8(vcombine_u8(vmovn_u16(vcltq_s16(acc2, z16)), vmovn_u16(vcltq_s16(acc3, z16))), bmask);
    const Word h01 = static_cast<Word>(vaddv_u8(vget_low_u8(n01))) |
                     (static_cast<Word>(vaddv_u8(vget_high_u8(n01))) << 8u);
    const Word h23 = static_cast<Word>(vaddv_u8(vget_low_u8(n23))) |
                     (static_cast<Word>(vaddv_u8(vget_high_u8(n23))) << 8u);
    hard_out = h01 | (h23 << 16u);
    const int16x8_t m0 = vabsq_s16(acc0), m1 = vabsq_s16(acc1);
    const int16x8_t m2 = vabsq_s16(acc2), m3 = vabsq_s16(acc3);
    vst1q_s16(mag_out + 0, m0);
    vst1q_s16(mag_out + 8, m1);
    vst1q_s16(mag_out + 16, m2);
    vst1q_s16(mag_out + 24, m3);
    const int total = static_cast<int>(vaddlvq_s16(m0)) + static_cast<int>(vaddlvq_s16(m1)) +
                      static_cast<int>(vaddlvq_s16(m2)) + static_cast<int>(vaddlvq_s16(m3));
    return (y_tot - total) >> 1;
#else
    int total = 0;
    Word hard = 0u;
    for (int i = 0; i < 32; ++i) {
        int s = 0;
        for (int j = 0; j < mother; j += 32) {
            const int xb = (x_words[j >> 5] >> i) & 1;
            s += xb ? -static_cast<int>(y[j + i]) : static_cast<int>(y[j + i]);
        }
        const S a = static_cast<S>((s < 0) ? -s : s);
        mag_out[i] = a;
        total += a;
        hard |= static_cast<Word>(s < 0) << i;
    }
    hard_out = hard;
    return (y_tot - total) >> 1;
#endif
}

// ============================================================================
// 2. SmallFlatHeap16 (cap <= 16) + O(1) 128-Bin Circular-Bucket Heap (cap > 16) + Bitonic32
// ============================================================================

struct Hit {
    int cost;
    Word word;
    int parent;
};

static inline constexpr W pack_hit_key(int cost, int parent, Word word) noexcept {
    return (static_cast<W>(static_cast<uint32_t>(cost)) << 42u) |
           (static_cast<W>(static_cast<uint32_t>(parent) & 1023u) << 32u) | static_cast<W>(word);
}

// Up to eight contiguous groups. Recompute only the group that lost a path.
// Keys fit in signed 64 bits (cost <= 2048 * 127 + leaf corrections).
static inline int worst8(const W *a, int n) {
#if PLT_MODE == 3
    if (n == 8) {
        auto v = _mm512_loadu_si512(a);
        W mx = _mm512_reduce_max_epu64(v);
        return first_set32(_mm512_cmpeq_epi64_mask(v, _mm512_set1_epi64(mx)));
    }
#elif PLT_MODE == 5
    if (n == 8) {
        auto v = wasm_v128_load(a);
        for (int j = 2; j < 8; j += 2) {
            auto b = wasm_v128_load(a + j);
            v = wasm_v128_bitselect(b, v, wasm_i64x2_gt(b, v));
        }
        W x = wasm_i64x2_extract_lane(v, 0), y = wasm_i64x2_extract_lane(v, 1);
        W mx = x > y ? x : y;
        for (int j = x < y; j < 8; j += 2)
            if (a[j] == mx)
                return j;
    }
#elif PLT_MODE == 4
    if (n == 8) {
        auto v = vld1q_u64(a);
        for (int j = 2; j < 8; j += 2) {
            auto b = vld1q_u64(a + j);
            v = vbslq_u64(vcgtq_u64(b, v), b, v);
        }
        W x = vgetq_lane_u64(v, 0), y = vgetq_lane_u64(v, 1);
        W mx = x > y ? x : y;
        for (int j = x < y; j < 8; j += 2)
            if (a[j] == mx)
                return j;
    }
#endif
    int i = 0;
    for (int j = 1; j < n; j++)
        i = a[j] > a[i] ? j : i;
    return i;
}
#if PLT_MODE == 3
template <int xorLane, int hi> __attribute__((always_inline)) static inline __m512i step8(__m512i x) {
    const auto partner = _mm512_set_epi64(7 ^ xorLane, 6 ^ xorLane, 5 ^ xorLane, 4 ^ xorLane, 3 ^ xorLane,
                                          2 ^ xorLane, 1 ^ xorLane, xorLane);
    auto y = _mm512_permutexvar_epi64(partner, x);
    return _mm512_mask_max_epu64(_mm512_min_epu64(x, y), hi, x, y);
}
static inline __m512i merge8(__m512i x) {
    return step8<1, 0xaa>(step8<2, 0xcc>(step8<4, 0xf0>(x)));
}
static inline __m512i sort8(__m512i x) {
    return merge8(step8<1, 0x5a>(step8<2, 0x3c>(step8<1, 0x66>(x))));
}
// Register sort runs of eight. Merge adjacent runs in place with a mirrored first stage.
__attribute__((noinline)) static void sort_narrow(W *a, int n) {
    const int len = n <= 8 ? 8 : n <= 16 ? 16 : n <= 32 ? 32 : n <= 64 ? 64 : n <= 128 ? 128 : 256;
    for (int i = n; i < len; i++)
        a[i] = ~W(0);
    for (int i = 0; i < len; i += 8)
        _mm512_storeu_si512(a + i, sort8(_mm512_loadu_si512(a + i)));
    for (int w = 8; w < len; w *= 2) {
        for (int j = 0; j < len; j += 2 * w) {
            for (int k = w; k >= 8; k /= 2)
                for (int u = 0; u < 2 * w; u += 2 * k) {
                    for (int i = 0; i < k; i += 8) {
                        W *l = a + j + u + i, *r = a + j + u + (k == w ? 2 * k - i - 8 : i + k);
                        auto x = _mm512_loadu_si512(l), y = _mm512_loadu_si512(r);
                        auto rev = _mm512_set_epi64(0, 1, 2, 3, 4, 5, 6, 7);
                        if (k == w)
                            y = _mm512_permutexvar_epi64(rev, y);
                        auto lo = _mm512_min_epu64(x, y), hi = _mm512_max_epu64(x, y);
                        if (k == w)
                            hi = _mm512_permutexvar_epi64(rev, hi);
                        if (k == 8) {
                            lo = merge8(lo);
                            hi = merge8(hi);
                        }
                        _mm512_storeu_si512(l, lo);
                        _mm512_storeu_si512(r, hi);
                    }
                }
        }
    }
}
#else
static inline void sort_narrow(W *a, int n) {
    for (int gap = n > 24 ? 13 : 1; gap; gap = gap == 13 ? 4 : gap == 4 ? 1 : 0) {
        for (int i = gap; i < n; i++) {
            W x = a[i];
            int j = i;
            while (j >= gap && x < a[j - gap]) {
                a[j] = a[j - gap];
                j -= gap;
            }
            a[j] = x;
        }
    }
}
#endif

static inline int worst_flat(const W *a, int n) {
#if PLT_MODE == 3
    if (n < 8)
        return worst8(a, n);
    auto x = _mm512_loadu_si512(a);
    int j = 8;
    for (; j + 8 <= n; j += 8)
        x = _mm512_max_epu64(x, _mm512_loadu_si512(a + j));
    if (j < n)
        x = _mm512_max_epu64(x, _mm512_loadu_si512(a + n - 8));
    auto goal = _mm512_set1_epi64(_mm512_reduce_max_epu64(x));
    for (int i = 0; i < j; i += 8) {
        unsigned hit = _mm512_cmpeq_epi64_mask(_mm512_loadu_si512(a + i), goal);
        if (hit)
            return i + first_set32(hit);
    }
    return n - 8 + first_set32(_mm512_cmpeq_epi64_mask(_mm512_loadu_si512(a + n - 8), goal));
#else
    int best = worst8(a, n > 8 ? 8 : n);
    for (int i = 8; i < n; i += 8) {
        int at = i + worst8(a + i, n - i >= 8 ? 8 : n - i);
        best = a[at] > a[best] ? at : best;
    }
    return best;
#endif
}

static inline bool hit_idx_less(const Hit *hits, H ia, H ib) noexcept {
    const Hit &a = hits[ia];
    const Hit &b = hits[ib];
    if (a.cost != b.cost)
        return a.cost < b.cost;
    if (a.parent != b.parent)
        return a.parent < b.parent;
    return a.word < b.word;
}

__attribute__((noinline)) static int select_survivor_indices(Hit *hits, int n, int keep, int window_ticks,
                                                             H *sel_idx, U *sel_scratch) noexcept {
    PLT_CHECK(n > 0);
#if PLT_MODE == 3
    // The 2 KiB dead scratch holds a padded power-of-two run of 256 keys.
    if (n <= 256) {
        W *ks = reinterpret_cast<W *>(sel_scratch);
        for (int i = 0; i < n; i++)
            ks[i] = pack_hit_key(hits[i].cost, hits[i].parent, hits[i].word);
        sort_narrow(ks, n);
        const int limit = window_ticks < 10000 ? int(ks[0] >> 42) + window_ticks : INT_MAX;
        int m = smaller(n, keep);
        while (int(ks[m - 1] >> 42) >= limit)
            --m;
        for (int i = 0; i < m; i++) {
            hits[i] = {int(ks[i] >> 42), Word(ks[i]), int((ks[i] >> 32) & 1023)};
            sel_idx[i] = i;
        }
        return m;
    }
#endif
    int min_c = hits[0].cost, max_c = hits[0].cost;
    for (int i = 1; i < n; ++i) {
        if (hits[i].cost < min_c)
            min_c = hits[i].cost;
        if (hits[i].cost > max_c)
            max_c = hits[i].cost;
    }
    const int lim_c = (window_ticks < 10000) ? (min_c + window_ticks) : INT_MAX;

    if (n <= 48) {
        W *ks = reinterpret_cast<W *>(sel_scratch); // 384 B inside idle 2,048 B aux_buf (0 stack bytes!)
        int m = 0;
        for (int i = 0; i < n; ++i) {
            if (hits[i].cost < lim_c) {
                ks[m++] = pack_hit_key(hits[i].cost, hits[i].parent, hits[i].word);
            }
        }
        static constexpr int kSmallGaps[3] = {13, 4, 1};
        for (int g = 0; g < 3; ++g) {
            const int gap = kSmallGaps[g];
            for (int i = gap; i < m; ++i) {
                const W v = ks[i];
                int j = i;
                while (j >= gap && v < ks[j - gap]) {
                    ks[j] = ks[j - gap];
                    j -= gap;
                }
                ks[j] = v;
            }
        }
        const int out_n = (m < keep) ? m : keep;
        for (int i = 0; i < out_n; ++i) {
            const W kv = ks[i];
            hits[i] = {static_cast<int>(kv >> 42u), static_cast<Word>(kv & 0xFFFFFFFFULL),
                       static_cast<int>((kv >> 32u) & 1023u)};
            sel_idx[i] = static_cast<H>(i);
        }
        return out_n;
    }

    const int eff_max = (max_c < lim_c) ? max_c : (lim_c - 1);
    const int span = eff_max - min_c;

    if (span >= 128) {
        int m = 0;
        for (int i = 0; i < n; ++i) {
            if (hits[i].cost < lim_c)
                sel_idx[m++] = static_cast<H>(i);
        }
        static constexpr int kGaps[5] = {57, 23, 10, 4, 1};
        for (int g = 0; g < 5; ++g) {
            const int gap = kGaps[g];
            for (int i = gap; i < m; ++i) {
                const H v = sel_idx[i];
                int j = i;
                while (j >= gap && hit_idx_less(hits, v, sel_idx[j - gap])) {
                    sel_idx[j] = sel_idx[j - gap];
                    j -= gap;
                }
                sel_idx[j] = v;
            }
        }
        return (m < keep) ? m : keep;
    }

    uint16_t *cnt = reinterpret_cast<uint16_t *>(sel_scratch);          // 260 B inside idle aux_buf
    uint16_t *starts = reinterpret_cast<uint16_t *>(sel_scratch + 264); // 260 B inside idle aux_buf
    for (int b = 0; b <= span + 1; ++b) {
        cnt[b] = 0;
    }
    for (int i = 0; i < n; ++i) {
        const int c = hits[i].cost;
        if (c < lim_c)
            ++cnt[c - min_c + 1];
    }
    starts[0] = cnt[0];
    for (int b = 1; b <= span + 1; ++b) {
        cnt[b] = static_cast<uint16_t>(cnt[b] + cnt[b - 1]);
        starts[b] = cnt[b];
    }
    const int total = cnt[span + 1];
    for (int i = 0; i < n; ++i) {
        const int c = hits[i].cost;
        if (c < lim_c)
            sel_idx[cnt[c - min_c]++] = static_cast<H>(i);
    }
    for (int b = 0; b <= span; ++b) {
        const int s0 = starts[b], s1 = starts[b + 1];
        for (int i = s0 + 1; i < s1; ++i) {
            const H v = sel_idx[i];
            const Hit &hv = hits[v];
            const W kv = (static_cast<W>(static_cast<uint32_t>(hv.parent)) << 32u) | static_cast<W>(hv.word);
            int j = i;
            while (j > s0) {
                const Hit &hj = hits[sel_idx[j - 1]];
                const W kj =
                    (static_cast<W>(static_cast<uint32_t>(hj.parent)) << 32u) | static_cast<W>(hj.word);
                if (kv < kj) {
                    sel_idx[j] = sel_idx[j - 1];
                    --j;
                } else {
                    break;
                }
            }
            sel_idx[j] = v;
        }
        if (s1 >= keep)
            break;
    }
    return (total < keep) ? total : keep;
}

static inline void sort_u16_deterministic(H *arr, int n) noexcept {
    for (int i = 1; i < n; ++i) {
        const H v = arr[i];
        int j = i;
        while (j > 0 && v < arr[j - 1]) {
            arr[j] = arr[j - 1];
            --j;
        }
        arr[j] = v;
    }
}

#if PLT_MODE == 3
alignas(64) static constexpr int16_t kIdx32[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                                                   11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                                                   22, 23, 24, 25, 26, 27, 28, 29, 30, 31};

template <int Span, int Step>
__attribute__((always_inline)) static inline __m512i bitonic_net32_avx512(__m512i a) noexcept {
    constexpr Word kTake = []() constexpr -> Word {
        Word m = 0u;
        for (int i = 0; i < 32; ++i) {
            if (bool(i & Span) != bool(i & Step))
                m |= (1u << i);
        }
        return m;
    }();
    __m512i b;
    if constexpr (Step == 1)
        b = _mm512_rol_epi32(a, 16);
    else if constexpr (Step == 2)
        b = _mm512_shuffle_epi32(a, _MM_PERM_CDAB);
    else if constexpr (Step == 4)
        b = _mm512_shuffle_epi32(a, _MM_PERM_BADC);
    else if constexpr (Step == 8)
        b = _mm512_shuffle_i32x4(a, a, 0xB1);
    else
        b = _mm512_shuffle_i32x4(a, a, 0x4E);
    const __m512i x = _mm512_mask_max_epi16(_mm512_min_epi16(a, b), static_cast<__mmask32>(kTake), a, b);
    if constexpr (Step > 1)
        return bitonic_net32_avx512<Span, Step / 2>(x);
    else if constexpr (Span < 32)
        return bitonic_net32_avx512<Span * 2, Span>(x);
    else
        return x;
}

__attribute__((always_inline)) static inline __m512i order32_avx512(const L *q) noexcept {
    const __m256i absq = _mm256_abs_epi8(_mm256_loadu_si256((const __m256i *)q));
    const __m512i z =
        _mm512_or_si512(_mm512_slli_epi16(_mm512_cvtepu8_epi16(absq), 5), _mm512_load_si512(kIdx32));
    return bitonic_net32_avx512<2, 1>(z);
}
#endif

__attribute__((noinline)) static void sort_abs_keys32(const L *q, H *out) noexcept {
#if PLT_MODE == 5
    V a[4];
    for (int i = 0; i < 4; i++) {
        V v = wasm_i8x16_abs(wasm_v128_load64_zero(q + 8 * i));
        V id = wasm_i16x8_add(wasm_i16x8_make(0, 1, 2, 3, 4, 5, 6, 7), wasm_i16x8_splat(8 * i));
        a[i] = wasm_v128_or(wasm_i16x8_shl(wasm_u16x8_extend_low_u8x16(v), 5), id);
    }
    network<2, 1>(a);
    for (int i = 0; i < 4; i++)
        wasm_v128_store(out + 8 * i, a[i]);
#elif PLT_MODE == 3
    _mm512_storeu_si512(out, order32_avx512(q));
#elif PLT_MODE == 2
    alignas(32) static constexpr int16_t kIdx0[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    alignas(32) static constexpr int16_t kIdx1[16] = {16, 17, 18, 19, 20, 21, 22, 23,
                                                      24, 25, 26, 27, 28, 29, 30, 31};
    alignas(32) static constexpr int8_t kRev8[32] = {14, 15, 12, 13, 10, 11, 8, 9, 6, 7, 4, 5, 2, 3, 0, 1,
                                                     14, 15, 12, 13, 10, 11, 8, 9, 6, 7, 4, 5, 2, 3, 0, 1};
    const __m256i rev8 = _mm256_load_si256((const __m256i *)kRev8);
    const __m256i v = _mm256_abs_epi8(_mm256_loadu_si256((const __m256i *)q));
    __m256i x0 = _mm256_or_si256(_mm256_slli_epi16(_mm256_cvtepu8_epi16(_mm256_castsi256_si128(v)), 5),
                                 _mm256_load_si256((const __m256i *)kIdx0));
    __m256i x1 = _mm256_or_si256(_mm256_slli_epi16(_mm256_cvtepu8_epi16(_mm256_extracti128_si256(v, 1)), 5),
                                 _mm256_load_si256((const __m256i *)kIdx1));

#define PLT_CMP_SHUF16(X, SHUF_IMM, BLEND_IMM)                                                               \
    do {                                                                                                     \
        const __m256i _y = _mm256_shufflelo_epi16(_mm256_shufflehi_epi16((X), (SHUF_IMM)), (SHUF_IMM));      \
        (X) = _mm256_blend_epi16(_mm256_min_epi16((X), _y), _mm256_max_epi16((X), _y), (BLEND_IMM));         \
    } while (0)
#define PLT_BMS16(X)                                                                                         \
    do {                                                                                                     \
        const __m256i _y8 = _mm256_permute2x128_si256((X), (X), 0x01);                                       \
        (X) = _mm256_permute2x128_si256(_mm256_min_epi16((X), _y8), _mm256_max_epi16((X), _y8), 0x20);       \
        const __m256i _y4 = _mm256_permute4x64_epi64((X), 0xB1);                                             \
        (X) = _mm256_blend_epi16(_mm256_min_epi16((X), _y4), _mm256_max_epi16((X), _y4), 0xF0);              \
        PLT_CMP_SHUF16((X), 0x4E, 0xCC);                                                                     \
        PLT_CMP_SHUF16((X), 0xB1, 0xAA);                                                                     \
    } while (0)
#define PLT_SORT16(X)                                                                                        \
    do {                                                                                                     \
        PLT_CMP_SHUF16((X), 0xB1, 0xAA);                                                                     \
        PLT_CMP_SHUF16((X), 0x1B, 0xCC);                                                                     \
        PLT_CMP_SHUF16((X), 0xB1, 0xAA);                                                                     \
        const __m256i _r8 = _mm256_shuffle_epi8((X), rev8);                                                  \
        (X) = _mm256_blend_epi16(_mm256_min_epi16((X), _r8), _mm256_max_epi16((X), _r8), 0xF0);              \
        PLT_CMP_SHUF16((X), 0x4E, 0xCC);                                                                     \
        PLT_CMP_SHUF16((X), 0xB1, 0xAA);                                                                     \
        const __m256i _t16 = _mm256_shuffle_epi8((X), rev8);                                                 \
        const __m256i _r16 = _mm256_permute2x128_si256(_t16, _t16, 0x01);                                    \
        (X) = _mm256_permute2x128_si256(_mm256_min_epi16((X), _r16), _mm256_max_epi16((X), _r16), 0x20);     \
        const __m256i _y4 = _mm256_permute4x64_epi64((X), 0xB1);                                             \
        (X) = _mm256_blend_epi16(_mm256_min_epi16((X), _y4), _mm256_max_epi16((X), _y4), 0xF0);              \
        PLT_CMP_SHUF16((X), 0x4E, 0xCC);                                                                     \
        PLT_CMP_SHUF16((X), 0xB1, 0xAA);                                                                     \
    } while (0)

    PLT_SORT16(x0);
    PLT_SORT16(x1);
    const __m256i t1 = _mm256_shuffle_epi8(x1, rev8);
    const __m256i r1 = _mm256_permute2x128_si256(t1, t1, 0x01);
    const __m256i lo = _mm256_min_epi16(x0, r1);
    const __m256i hi = _mm256_max_epi16(x0, r1);
    x0 = lo;
    x1 = hi;
    PLT_BMS16(x0);
    PLT_BMS16(x1);
#undef PLT_SORT16
#undef PLT_BMS16
#undef PLT_CMP_SHUF16

    _mm256_storeu_si256((__m256i *)(out + 0), x0);
    _mm256_storeu_si256((__m256i *)(out + 16), x1);
#elif PLT_MODE == 4
    alignas(16) static constexpr uint16_t kIdx[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                                                      11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                                                      22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
    alignas(16) static constexpr uint16_t kM1[8] = {0xFFFFu, 0u, 0xFFFFu, 0u, 0xFFFFu, 0u, 0xFFFFu, 0u};
    alignas(16) static constexpr uint16_t kM2[8] = {0xFFFFu, 0xFFFFu, 0u, 0u, 0xFFFFu, 0xFFFFu, 0u, 0u};
    alignas(16) static constexpr uint16_t kM4[8] = {0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0u, 0u, 0u, 0u};
    const uint16x8_t m1 = vld1q_u16(kM1);
    const uint16x8_t m2 = vld1q_u16(kM2);
    const uint16x8_t m4 = vld1q_u16(kM4);

    const uint8x16_t a0 = vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(q)));
    const uint8x16_t a1 = vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(q + 16)));
    int16x8_t v0 = vreinterpretq_s16_u16(vorrq_u16(vshll_n_u8(vget_low_u8(a0), 5), vld1q_u16(kIdx + 0)));
    int16x8_t lane_group_one =
        vreinterpretq_s16_u16(vorrq_u16(vshll_n_u8(vget_high_u8(a0), 5), vld1q_u16(kIdx + 8)));
    int16x8_t lane_group_two =
        vreinterpretq_s16_u16(vorrq_u16(vshll_n_u8(vget_low_u8(a1), 5), vld1q_u16(kIdx + 16)));
    int16x8_t v3 = vreinterpretq_s16_u16(vorrq_u16(vshll_n_u8(vget_high_u8(a1), 5), vld1q_u16(kIdx + 24)));

    auto rev8 = [](int16x8_t x) noexcept -> int16x8_t {
        const int16x8_t r = vrev64q_s16(x);
        return vextq_s16(r, r, 4);
    };
    auto bms4 = [&](int16x8_t x) noexcept -> int16x8_t {
        const int16x8_t y2 = vreinterpretq_s16_s32(vrev64q_s32(vreinterpretq_s32_s16(x)));
        x = vbslq_s16(m2, vminq_s16(x, y2), vmaxq_s16(x, y2));
        const int16x8_t y1 = vrev32q_s16(x);
        return vbslq_s16(m1, vminq_s16(x, y1), vmaxq_s16(x, y1));
    };
    auto bms8 = [&](int16x8_t x) noexcept -> int16x8_t {
        const int16x8_t y4 = vextq_s16(x, x, 4);
        x = vbslq_s16(m4, vminq_s16(x, y4), vmaxq_s16(x, y4));
        return bms4(x);
    };
    auto sort8 = [&](int16x8_t x) noexcept -> int16x8_t {
        const int16x8_t y1 = vrev32q_s16(x);
        x = vbslq_s16(m1, vminq_s16(x, y1), vmaxq_s16(x, y1));
        const int16x8_t r4 = vrev64q_s16(x);
        x = vbslq_s16(m2, vminq_s16(x, r4), vmaxq_s16(x, r4));
        const int16x8_t y1b = vrev32q_s16(x);
        x = vbslq_s16(m1, vminq_s16(x, y1b), vmaxq_s16(x, y1b));
        const int16x8_t r8 = rev8(x);
        x = vbslq_s16(m4, vminq_s16(x, r8), vmaxq_s16(x, r8));
        return bms4(x);
    };

    v0 = sort8(v0);
    lane_group_one = sort8(lane_group_one);
    lane_group_two = sort8(lane_group_two);
    v3 = sort8(v3);
    {
        const int16x8_t r1 = rev8(lane_group_one);
        const int16x8_t lo0 = vminq_s16(v0, r1), hi0 = vmaxq_s16(v0, r1);
        v0 = bms8(lo0);
        lane_group_one = bms8(hi0);
        const int16x8_t r3 = rev8(v3);
        const int16x8_t lo2 = vminq_s16(lane_group_two, r3), hi2 = vmaxq_s16(lane_group_two, r3);
        lane_group_two = bms8(lo2);
        v3 = bms8(hi2);
    }
    {
        const int16x8_t r3 = rev8(v3), r2 = rev8(lane_group_two);
        const int16x8_t a_0 = vminq_s16(v0, r3), b_3 = vmaxq_s16(v0, r3);
        const int16x8_t a_1 = vminq_s16(lane_group_one, r2), b_2 = vmaxq_s16(lane_group_one, r2);
        v0 = bms8(vminq_s16(a_0, a_1));
        lane_group_one = bms8(vmaxq_s16(a_0, a_1));
        lane_group_two = bms8(vminq_s16(b_2, b_3));
        v3 = bms8(vmaxq_s16(b_2, b_3));
    }
    vst1q_u16(out + 0, vreinterpretq_u16_s16(v0));
    vst1q_u16(out + 8, vreinterpretq_u16_s16(lane_group_one));
    vst1q_u16(out + 16, vreinterpretq_u16_s16(lane_group_two));
    vst1q_u16(out + 24, vreinterpretq_u16_s16(v3));
#else
    for (int i = 0; i < 32; ++i) {
        const int a = (q[i] < 0) ? -static_cast<int>(q[i]) : static_cast<int>(q[i]);
        out[i] = static_cast<H>((a << 5) | i);
    }
    sort_u16_deterministic(out, 32);
#endif
}

struct Heap {
    Hit *h;
    W *k_small;
    uint16_t *head;
    int cap;
    int size;
    uint16_t *link;
    int bound;
    int window_ticks;
    int ceiling;
    int high;
    W max_key;
    int max_idx;
    bool use_small;

    void init(Hit *buf, uint16_t *head_buf, uint16_t *link_buf, int capacity, int win_ticks, bool bins = false) noexcept {
        PLT_BARRIER("" : "+r"(head_buf), "+r"(link_buf));
        h = buf;
        head = head_buf;
        link = link_buf;
        cap = capacity;
        size = 0;
        bound = INT_MAX;
        window_ticks = win_ticks;
        ceiling = INT_MAX;
        high = -1;
        max_key = 0ULL;
        max_idx = 0;
        use_small = capacity < 8 || (!bins && capacity <= 64);
        if (use_small) {
            k_small = reinterpret_cast<W *>(buf);
        } else {
            k_small = nullptr;
            if (win_ticks <= 128) {
                std::memset(head, 0, 128u * sizeof(uint16_t));
            }
        }
    }

    inline void rebuild(int c) noexcept {
        std::memset(head, 0, 128u * sizeof(uint16_t));
        high = -1;
        int r = 0;
        for (int j = 0; j < size; ++j) {
            const int z = h[j].cost;
            if (z >= c + window_ticks)
                continue;
            if (z > high)
                high = z;
            h[r] = h[j];
            link[r] = head[z & 127];
            head[z & 127] = static_cast<uint16_t>(++r);
        }
        size = r;
    }

    __attribute__((always_inline)) inline void put_bin(int c, Word word, int parent) noexcept {
        if (high - c >= 128)
            rebuild(c);
        int i;
        if (size == cap) {
            uint16_t &v = head[high & 127];
            i = v - 1;
            v = link[i];
            if (!v) {
                while (high > c && !head[high & 127])
                    --high;
            }
        } else {
            i = size++;
            if (c > high)
                high = c;
        }
        h[i] = {c, word, parent};
        link[i] = head[c & 127];
        head[c & 127] = static_cast<uint16_t>(i + 1);
        bound = (size == cap) ? ((high < ceiling) ? high : ceiling) : ceiling;
    }

    __attribute__((noinline)) void put_small(int c, Word word, int parent) noexcept {
        const W kv = pack_hit_key(c, parent, word);
        if (cap == 1) {
            k_small[0] = kv;
            size = 1;
            bound = c;
            return;
        }
        if (window_ticks < 10000) {
            const int cw = c + window_ticks;
            if (cw < ceiling)
                ceiling = cw;
        }
        // Max heap of packed keys. A tie at the cost bound is never
        // admitted. Evict the same largest key as the flat scan.
        int at = 0;
        if (size < cap) {
            at = size++;
            while (at) {
                int up = (at - 1) / 2;
                if (k_small[up] >= kv)
                    break;
                k_small[at] = k_small[up];
                at = up;
            }
        } else {
            while (2 * at + 1 < size) {
                int j = 2 * at + 1;
                j += j + 1 < size && k_small[j + 1] > k_small[j];
                if (k_small[j] <= kv)
                    break;
                k_small[at] = k_small[j];
                at = j;
            }
        }
        k_small[at] = kv;
        max_key = k_small[0];
        if (size == cap) {
            const int hc = static_cast<int>(max_key >> 42u);
            bound = (hc < ceiling) ? hc : ceiling;
        } else {
            bound = ceiling;
        }
    }

#if PLT_MODE == 1 || PLT_MODE == 2
    // Keep bucket insertion out of the Walsh loop with 16 vector registers.
    __attribute__((noinline))
#else
    __attribute__((always_inline)) inline
#endif
    void put_accept(int c, Word word, int parent) noexcept {
        if (window_ticks < 10000) {
            const int cw = c + window_ticks;
            if (cw < ceiling)
                ceiling = cw;
        }
        if (window_ticks <= 128) {
            put_bin(c, word, parent);
            return;
        }
        int i = 0;
        if (size < cap) {
            i = size++;
            while (i > 0 && h[(i - 1) >> 1].cost < c) {
                h[i] = h[(i - 1) >> 1];
                i = (i - 1) >> 1;
            }
        } else {
            for (int j = 1; j < size; j = (i << 1) + 1) {
                if (j + 1 < size && h[j + 1].cost > h[j].cost)
                    ++j;
                if (h[j].cost <= c)
                    break;
                h[i] = h[j];
                i = j;
            }
        }
        h[i] = {c, word, parent};
        bound = (size == cap) ? ((h[0].cost < ceiling) ? h[0].cost : ceiling) : ceiling;
    }

    inline void put(int c, Word word, int parent) noexcept {
        if (__builtin_expect(c < bound, 0)) {
            if (use_small)
                put_small(c, word, parent);
            else
                put_accept(c, word, parent);
        }
    }
};

__attribute__((noinline)) static int finalize_small_heap(Heap &h, int keep, int window_ticks, H *sel_idx,
                                                         U *scratch) noexcept {
    PLT_CHECK(h.use_small && h.size > 0);
    W *ks = h.k_small;
    const int n = h.size;
    if (n == 1) {
        const W kv = ks[0];
        h.h[0] = {static_cast<int>(kv >> 42u), static_cast<Word>(kv & 0xFFFFFFFFULL),
                  static_cast<int>((kv >> 32u) & 1023u)};
        sel_idx[0] = 0;
        return 1;
    }
    // Padded network needs up to 64 keys. Aux is dead after leaf search.
    W *sorted = reinterpret_cast<W *>(scratch);
    std::memcpy(sorted, ks, 8 * n);
    sort_narrow(sorted, n);
    ks = sorted;
    const int lim = window_ticks < 10000 ? int(ks[0] >> 42) + window_ticks : INT_MAX;
    int out_n = smaller(keep, n);
    while (int(ks[out_n - 1] >> 42) >= lim)
        --out_n;
    for (int i = 0; i < out_n; i++) {
        const W kv = ks[i];
        h.h[i] = {static_cast<int>(kv >> 42u), static_cast<Word>(kv & 0xFFFFFFFFULL),
                  static_cast<int>((kv >> 32u) & 1023u)};
        sel_idx[i] = static_cast<H>(i);
    }
    return out_n;
}

// ============================================================================
// 3. 5-ISA Zero-GE Algebraic Leaf Kernels:
//    (A) RM(2,5) Recursive (u, u^v) 16-pt fbox v-Pruned Kernels
//        * d = 14, 15, 16: leaf_d14_16_rm25_eham16 (100% Exact ML / Top-L via eHamming(16,11,4)!)
//        * d = 11, 12, 13: leaf_d11_13_rm25_subcode (100% Exact ML / Top-L via 2/4/8 RM(1,4) cosets!)
//        * [32,12,10] 0x1F20 & [32,13,10]: leaf_bv10_32way (Zero-GE 9/10-bit Invariant + 32-Way SIMD!)

//    (B) Zero-GE d = 30, 29, 28 (eHamming8 8x4), 27 (eHamming16 16x2), 26 (Hamming32)
//    (C) d = 17..25 GF(2^5) Quadratic-Root t<=2 BCH Exact Distance Certifier

// ============================================================================

// Register-resident 5-ISA 16-point symmetric int16_t Fast Walsh-Hadamard Transform:
__attribute__((noinline)) static void fwht16_s16_inplace(S *a) noexcept {
#if PLT_MODE == 5
    V x = wasm_v128_load(a), y = wasm_v128_load(a + 8);
    wasm_v128_store(a, butterfly8(wasm_i16x8_add(x, y)));
    wasm_v128_store(a + 8, butterfly8(wasm_i16x8_sub(x, y)));
#elif PLT_MODE == 2 || PLT_MODE == 3
    __m256i f = _mm256_loadu_si256((const __m256i *)a);
    const __m256i t0 = _mm256_shufflelo_epi16(_mm256_shufflehi_epi16(f, 0xB1), 0xB1);
    f = _mm256_blend_epi16(_mm256_add_epi16(f, t0), _mm256_sub_epi16(t0, f), 0xAA);
    const __m256i t1 = _mm256_shuffle_epi32(f, 0xB1);
    f = _mm256_blend_epi16(_mm256_add_epi16(f, t1), _mm256_sub_epi16(t1, f), 0xCC);
    const __m256i t2 = _mm256_shuffle_epi32(f, 0x4E);
    f = _mm256_blend_epi16(_mm256_add_epi16(f, t2), _mm256_sub_epi16(t2, f), 0xF0);
    const __m256i t3 = _mm256_permute2x128_si256(f, f, 0x01);
    f = _mm256_permute2x128_si256(_mm256_add_epi16(f, t3), _mm256_sub_epi16(t3, f), 0x30);
    _mm256_storeu_si256((__m256i *)a, f);
#elif PLT_MODE == 1
    auto step124 = [](__m128i x) noexcept -> __m128i {
        const __m128i t0 = _mm_shufflelo_epi16(_mm_shufflehi_epi16(x, 0xB1), 0xB1);
        x = _mm_blend_epi16(_mm_add_epi16(x, t0), _mm_sub_epi16(t0, x), 0xAA);
        const __m128i t1 = _mm_shuffle_epi32(x, 0xB1);
        x = _mm_blend_epi16(_mm_add_epi16(x, t1), _mm_sub_epi16(t1, x), 0xCC);
        const __m128i t2 = _mm_shuffle_epi32(x, 0x4E);
        return _mm_blend_epi16(_mm_add_epi16(x, t2), _mm_sub_epi16(t2, x), 0xF0);
    };
    const __m128i f0 = _mm_loadu_si128((const __m128i *)(a + 0));
    const __m128i f1 = _mm_loadu_si128((const __m128i *)(a + 8));
    _mm_storeu_si128((__m128i *)(a + 0), step124(_mm_add_epi16(f0, f1)));
    _mm_storeu_si128((__m128i *)(a + 8), step124(_mm_sub_epi16(f0, f1)));
#elif PLT_MODE == 4
    int16x8_t a0 = vld1q_s16(a);
    int16x8_t b0 = vld1q_s16(a + 8);
    {
        const int16x8_t u = vaddq_s16(a0, b0);
        b0 = vsubq_s16(a0, b0);
        a0 = u;
    }
    for (int st = 0; st < 3; ++st) {
        const int16x8_t e = vuzp1q_s16(a0, b0);
        const int16x8_t o = vuzp2q_s16(a0, b0);
        a0 = vaddq_s16(e, o);
        b0 = vsubq_s16(e, o);
    }
    vst1q_s16(a + 0, vuzp1q_s16(a0, b0));
    vst1q_s16(a + 8, vuzp2q_s16(a0, b0));
#else
    for (int st = 1; st < 16; st <<= 1) {
        for (int i = 0; i < 16; i += (st << 1)) {
            for (int j = 0; j < st; ++j) {
                const S u = static_cast<S>(a[i + j] + a[i + j + st]);
                const S v = static_cast<S>(a[i + j] - a[i + j + st]);
                a[i + j] = u;
                a[i + j + st] = v;
            }
        }
    }
#endif
}

// Compute exact Plotkin fbox lower bounds lb[0..31] for all 32 v in RM(1,4) and return viable_v bitmask (< rem):
// Uses aux_scratch[0..95] (0 stack arrays!):
//   f_buf = aux_scratch[0..31] (S[16]), lb_out = aux_scratch[32..95] (S[32]).
[[maybe_unused]] __attribute__((noinline)) static Word rm14_fbox_viable_v32(const L *q, int rem, S *f_buf,
                                                                            S *lb_out) noexcept {
    if (rem <= 0)
        return 0u;
    const int rem_cap = (rem < 16384) ? rem : 16384;
    int sum_min = 0;
#if PLT_MODE == 1 || PLT_MODE == 2 || PLT_MODE == 3
    const __m128i zero8 = _mm_setzero_si128();
    const __m128i qa = _mm_loadu_si128((const __m128i *)q);
    const __m128i qb = _mm_loadu_si128((const __m128i *)(q + 16));
    const __m128i ma = _mm_abs_epi8(qa);
    const __m128i mb = _mm_abs_epi8(qb);
    const __m128i mn = _mm_min_epi8(ma, mb);
    const __m128i sad = _mm_sad_epu8(mn, zero8);
    sum_min = _mm_cvtsi128_si32(sad) + _mm_cvtsi128_si32(_mm_srli_si128(sad, 8));
    const __m128i sgn = _mm_cmpgt_epi8(zero8, _mm_xor_si128(qa, qb));
    const __m128i fs8 = _mm_sub_epi8(_mm_xor_si128(mn, sgn), sgn);
#if PLT_MODE == 2 || PLT_MODE == 3
    _mm256_storeu_si256((__m256i *)f_buf, _mm256_cvtepi8_epi16(fs8));
#else
    _mm_storeu_si128((__m128i *)(f_buf + 0), _mm_cvtepi8_epi16(fs8));
    _mm_storeu_si128((__m128i *)(f_buf + 8), _mm_cvtepi8_epi16(_mm_srli_si128(fs8, 8)));
#endif
#elif PLT_MODE == 4
    const int8x16_t z8 = vdupq_n_s8(0);
    const int8x16_t qa = vld1q_s8(q);
    const int8x16_t qb = vld1q_s8(q + 16);
    const int8x16_t mn = vminq_s8(vabsq_s8(qa), vabsq_s8(qb));
    sum_min = static_cast<int>(vaddlvq_u8(vreinterpretq_u8_s8(mn)));
    const int8x16_t sgn = vreinterpretq_s8_u8(vcltq_s8(veorq_s8(qa, qb), z8));
    const int8x16_t fs8 = vsubq_s8(veorq_s8(mn, sgn), sgn);
    vst1q_s16(f_buf + 0, vmovl_s8(vget_low_s8(fs8)));
    vst1q_s16(f_buf + 8, vmovl_s8(vget_high_s8(fs8)));
#else
    for (int j = 0; j < 16; ++j) {
        const int a = static_cast<int>(q[j]);
        const int b = static_cast<int>(q[j + 16]);
        const int aa = (a < 0) ? -a : a;
        const int ab = (b < 0) ? -b : b;
        const int mn = (aa < ab) ? aa : ab;
        sum_min += mn;
        f_buf[j] = static_cast<S>(((a ^ b) < 0) ? -mn : mn);
    }
#endif

    fwht16_s16_inplace(f_buf);

#if PLT_MODE == 3
    const __m256i F = _mm256_loadu_si256((const __m256i *)f_buf);
    const __m256i vs = _mm256_set1_epi16(static_cast<short>(sum_min));
    const __m256i vt = _mm256_set1_epi16(static_cast<short>(rem_cap));
    const __m256i lb0 = _mm256_srai_epi16(_mm256_sub_epi16(vs, F), 1);
    const __m256i lb1 = _mm256_srai_epi16(_mm256_add_epi16(vs, F), 1);
    _mm256_storeu_si256((__m256i *)(lb_out + 0), lb0);
    _mm256_storeu_si256((__m256i *)(lb_out + 16), lb1);
    const Word m0 = static_cast<Word>(_mm256_cmplt_epi16_mask(lb0, vt));
    const Word m1 = static_cast<Word>(_mm256_cmplt_epi16_mask(lb1, vt));
    return m0 | (m1 << 16u);
#elif PLT_MODE == 2
    const __m256i F = _mm256_loadu_si256((const __m256i *)f_buf);
    const __m256i vs = _mm256_set1_epi16(static_cast<short>(sum_min));
    const __m256i vt = _mm256_set1_epi16(static_cast<short>(rem_cap));
    const __m256i lb0 = _mm256_srai_epi16(_mm256_sub_epi16(vs, F), 1);
    const __m256i lb1 = _mm256_srai_epi16(_mm256_add_epi16(vs, F), 1);
    _mm256_storeu_si256((__m256i *)(lb_out + 0), lb0);
    _mm256_storeu_si256((__m256i *)(lb_out + 16), lb1);
    const __m256i pk = _mm256_packs_epi16(_mm256_cmpgt_epi16(vt, lb0), _mm256_cmpgt_epi16(vt, lb1));
    const uint32_t rm = static_cast<uint32_t>(_mm256_movemask_epi8(pk));
    return (rm & 0xFF0000FFu) | ((rm & 0x0000FF00u) << 8u) | ((rm & 0x00FF0000u) >> 8u);
#elif PLT_MODE == 4
    const int16x8_t vs = vdupq_n_s16(static_cast<int16_t>(sum_min));
    const int16x8_t vt = vdupq_n_s16(static_cast<int16_t>(rem_cap));
    const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
    const int16x8_t F0 = vld1q_s16(f_buf + 0), F1 = vld1q_s16(f_buf + 8);
    const int16x8_t l0a = vshrq_n_s16(vsubq_s16(vs, F0), 1), l0b = vshrq_n_s16(vsubq_s16(vs, F1), 1);
    const int16x8_t l1a = vshrq_n_s16(vaddq_s16(vs, F0), 1), l1b = vshrq_n_s16(vaddq_s16(vs, F1), 1);
    vst1q_s16(lb_out + 0, l0a);
    vst1q_s16(lb_out + 8, l0b);
    vst1q_s16(lb_out + 16, l1a);
    vst1q_s16(lb_out + 24, l1b);
    const uint8x16_t pk0 =
        vandq_u8(vcombine_u8(vmovn_u16(vcltq_s16(l0a, vt)), vmovn_u16(vcltq_s16(l0b, vt))), bmask);
    const uint8x16_t pk1 =
        vandq_u8(vcombine_u8(vmovn_u16(vcltq_s16(l1a, vt)), vmovn_u16(vcltq_s16(l1b, vt))), bmask);
    const Word m0 = static_cast<Word>(vaddv_u8(vget_low_u8(pk0))) |
                    (static_cast<Word>(vaddv_u8(vget_high_u8(pk0))) << 8u);
    const Word m1 = static_cast<Word>(vaddv_u8(vget_low_u8(pk1))) |
                    (static_cast<Word>(vaddv_u8(vget_high_u8(pk1))) << 8u);
    return m0 | (m1 << 16u);
#else
    Word mask = 0u;
    for (int idx = 0; idx < 16; ++idx) {
        const S l0 = static_cast<S>((sum_min - static_cast<int>(f_buf[idx])) >> 1);
        const S l1 = static_cast<S>((sum_min + static_cast<int>(f_buf[idx])) >> 1);
        lb_out[idx] = l0;
        lb_out[idx + 16] = l1;
        if (l0 < rem_cap)
            mask |= (1u << idx);
        if (l1 < rem_cap)
            mask |= (1u << (idx + 16));
    }
    return mask;
#endif
}

// Form 16-element combined g[j] = q[j] + (v_j ? -q[j+16] : +q[j+16]) in int16_t, plus hd_u & ag[0..15]:
[[maybe_unused]] __attribute__((noinline)) static void build_rm25_g16(const L *q, uint16_t v, S *g_out,
                                                                      uint16_t *ag_out, uint16_t &hd_u_out,
                                                                      int &sum_ag_out) noexcept {
#if PLT_MODE == 2 || PLT_MODE == 3
    const __m128i bmask = _mm_load_si128((const __m128i *)kBitSign64);
    const __m128i shuf = _mm_setr_epi8(0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1);
    const __m128i rep = _mm_shuffle_epi8(_mm_cvtsi32_si128(static_cast<int>(v)), shuf);
    const __m128i sgn =
        _mm_xor_si128(_mm_cmpeq_epi8(_mm_and_si128(rep, bmask), _mm_setzero_si128()), _mm_set1_epi8(-1));
    const __m256i qa = _mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)q));
    __m128i qb8 = _mm_loadu_si128((const __m128i *)(q + 16));
    const __m256i sgn16 = _mm256_cvtepi8_epi16(sgn);
    const __m256i qb = _mm256_sub_epi16(_mm256_xor_si256(_mm256_cvtepi8_epi16(qb8), sgn16), sgn16);
    const __m256i g = _mm256_add_epi16(qa, qb);
    const __m256i ag = _mm256_abs_epi16(g);
    _mm256_storeu_si256((__m256i *)g_out, g);
    _mm256_storeu_si256((__m256i *)ag_out, ag);
#if PLT_MODE == 3
    hd_u_out = static_cast<uint16_t>(_mm256_movepi16_mask(g));
#else
    const __m128i pk = _mm_packs_epi16(_mm256_castsi256_si128(_mm256_srai_epi16(g, 15)),
                                       _mm256_extracti128_si256(_mm256_srai_epi16(g, 15), 1));
    hd_u_out = static_cast<uint16_t>(_mm_movemask_epi8(pk));
#endif
    const __m256i s32 = _mm256_madd_epi16(ag, _mm256_set1_epi16(1));
    const __m128i s16 = _mm_add_epi32(_mm256_castsi256_si128(s32), _mm256_extracti128_si256(s32, 1));
    const __m128i s64 = _mm_add_epi32(s16, _mm_srli_si128(s16, 8));
    sum_ag_out = _mm_cvtsi128_si32(s64) + _mm_cvtsi128_si32(_mm_srli_si128(s64, 4));
#elif PLT_MODE == 4
    const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
    const uint8x16_t rep =
        vcombine_u8(vdup_n_u8(static_cast<uint8_t>(v & 0xFFu)), vdup_n_u8(static_cast<uint8_t>(v >> 8u)));
    const uint8x16_t vm = vtstq_u8(rep, bmask);
    const int8x16_t qa8 = vld1q_s8(q);
    const int8x16_t qb8 = vld1q_s8(q + 16);
    const int16x8_t s0 = vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(vm)));
    const int16x8_t s1 = vreinterpretq_s16_u16(vmovl_u8(vget_high_u8(vm)));
    const int16x8_t sgn0 = vnegq_s16(vshrq_n_s16(vshlq_n_s16(s0, 15), 15)); // 0 or -1!
    const int16x8_t sgn1 = vnegq_s16(vshrq_n_s16(vshlq_n_s16(s1, 15), 15));
    (void)sgn0;
    (void)sgn1;
    // Simpler: vmovl_s8 on signed mask vm directly! Since vm lanes are 0x00 or 0xFF (int8_t 0 or -1), vmovl_s8 sign-extends 0->0 and -1->-1!
    const int16x8_t m_lo = vmovl_s8(vreinterpret_s8_u8(vget_low_u8(vm)));
    const int16x8_t m_hi = vmovl_s8(vreinterpret_s8_u8(vget_high_u8(vm)));
    const int16x8_t b_lo = vsubq_s16(veorq_s16(vmovl_s8(vget_low_s8(qb8)), m_lo), m_lo);
    const int16x8_t b_hi = vsubq_s16(veorq_s16(vmovl_s8(vget_high_s8(qb8)), m_hi), m_hi);
    const int16x8_t g0 = vaddq_s16(vmovl_s8(vget_low_s8(qa8)), b_lo);
    const int16x8_t g1 = vaddq_s16(vmovl_s8(vget_high_s8(qa8)), b_hi);
    const int16x8_t a0 = vabsq_s16(g0), a1 = vabsq_s16(g1);
    vst1q_s16(g_out + 0, g0);
    vst1q_s16(g_out + 8, g1);
    vst1q_u16(ag_out + 0, vreinterpretq_u16_s16(a0));
    vst1q_u16(ag_out + 8, vreinterpretq_u16_s16(a1));
    const int16x8_t z16 = vdupq_n_s16(0);
    const uint8x16_t pk =
        vandq_u8(vcombine_u8(vmovn_u16(vcltq_s16(g0, z16)), vmovn_u16(vcltq_s16(g1, z16))), bmask);
    hd_u_out = static_cast<uint16_t>(static_cast<unsigned>(vaddv_u8(vget_low_u8(pk))) |
                                     (static_cast<unsigned>(vaddv_u8(vget_high_u8(pk))) << 8u));
    sum_ag_out = static_cast<int>(vaddlvq_s16(a0) + vaddlvq_s16(a1));
#else
    uint16_t hd_u = 0u;
    int sum_ag = 0;
    for (int j = 0; j < 16; ++j) {
        const int gj = static_cast<int>(q[j]) +
                       (((v >> j) & 1u) ? -static_cast<int>(q[j + 16]) : static_cast<int>(q[j + 16]));
        g_out[j] = static_cast<S>(gj);
        if (gj < 0)
            hd_u |= static_cast<uint16_t>(1u << j);
        const uint16_t aj = static_cast<uint16_t>((gj < 0) ? -gj : gj);
        ag_out[j] = aj;
        sum_ag += static_cast<int>(aj);
    }
    hd_u_out = hd_u;
    sum_ag_out = sum_ag;
#endif
}

// Zero-GE 32-Way SIMD Exact-ML `[32,12,10]` (`0x1F20`) & `[32,13,10]` Scorer!
struct alignas(64) Bv10SimdScratch {
    alignas(64) int16_t perm5[5][32];
    alignas(64) int16_t wp[2][32];
    alignas(32) uint8_t nib_lo[6][32];
    alignas(32) uint8_t nib_hi[6][32];
    alignas(64) uint16_t cost_out[32];
    uint16_t inv_lut0[64];
    uint16_t inv_lut1[64];
    alignas(64) H ord32[32];
    uint16_t inv_w[16];
    uint16_t act_w[32];
};
static_assert(sizeof(Bv10SimdScratch) <= 2048u, "Bv10SimdScratch fits inside 2048 B aux_buf");

#if PLT_MODE == 3
__attribute__((noinline)) static void bv10_prep_avx512(const Bv10CodeBook &bk, Bv10SimdScratch &gs) noexcept {
    const uint16_t *act_w = gs.act_w;
    for (int blk = 0; blk < 5; ++blk) {
        __m512i z = _mm512_setzero_si512();
        z = _mm512_mask_add_epi16(z, 0xAAAAAAAAu, z,
                                  _mm512_set1_epi16(static_cast<short>(act_w[5 * blk + 0])));
        z = _mm512_mask_add_epi16(z, 0xCCCCCCCCu, z,
                                  _mm512_set1_epi16(static_cast<short>(act_w[5 * blk + 1])));
        z = _mm512_mask_add_epi16(z, 0xF0F0F0F0u, z,
                                  _mm512_set1_epi16(static_cast<short>(act_w[5 * blk + 2])));
        z = _mm512_mask_add_epi16(z, 0xFF00FF00u, z,
                                  _mm512_set1_epi16(static_cast<short>(act_w[5 * blk + 3])));
        z = _mm512_mask_add_epi16(z, 0xFFFF0000u, z,
                                  _mm512_set1_epi16(static_cast<short>(act_w[5 * blk + 4])));
        _mm512_store_si512(gs.perm5[blk], z);
    }
    const __m512i vlo0 = _mm512_cvtepu8_epi16(_mm256_load_si256((const __m256i *)bk.lo24_b[0]));
    const __m512i vlo1 = _mm512_cvtepu8_epi16(_mm256_load_si256((const __m256i *)bk.lo24_b[1]));
    const __m512i vlo2 = _mm512_cvtepu8_epi16(_mm256_load_si256((const __m256i *)bk.lo24_b[2]));
    const __m512i wp0 = _mm512_or_si512(vlo0, _mm512_slli_epi16(vlo1, 8));
    const __m512i wp1 = _mm512_or_si512(_mm512_srli_epi16(wp0, 10), _mm512_slli_epi16(vlo2, 6));
    _mm512_store_si512(gs.wp[0], wp0);
    _mm512_store_si512(gs.wp[1], wp1);
}

__attribute__((noinline)) static Word bv10_score32_avx512(Bv10SimdScratch &gs, uint32_t hi24,
                                                          int lim) noexcept {
    const __m512i d0 =
        _mm512_xor_si512(_mm512_load_si512(gs.wp[0]), _mm512_set1_epi16(static_cast<short>(hi24 & 0xFFFFu)));
    const __m512i d1 = _mm512_xor_si512(_mm512_load_si512(gs.wp[1]),
                                        _mm512_set1_epi16(static_cast<short>((hi24 >> 10u) & 0x3FFFu)));
    const __m512i c0 = _mm512_permutexvar_epi16(d0, _mm512_load_si512(gs.perm5[0]));
    const __m512i c1 = _mm512_permutexvar_epi16(_mm512_srli_epi16(d0, 5), _mm512_load_si512(gs.perm5[1]));
    const __m512i c2 = _mm512_permutexvar_epi16(d1, _mm512_load_si512(gs.perm5[2]));
    const __m512i c3 = _mm512_permutexvar_epi16(_mm512_srli_epi16(d1, 5), _mm512_load_si512(gs.perm5[3]));
    const __m512i c4 = _mm512_permutexvar_epi16(_mm512_srli_epi16(d1, 10), _mm512_load_si512(gs.perm5[4]));
    const __m512i ct =
        _mm512_add_epi16(_mm512_add_epi16(c0, c1), _mm512_add_epi16(_mm512_add_epi16(c2, c3), c4));
    const Word take =
        static_cast<Word>(_mm512_cmplt_epi16_mask(ct, _mm512_set1_epi16(static_cast<short>(lim))));
    if (take != 0u)
        _mm512_store_si512(gs.cost_out, ct);
    return take;
}
#endif

#if PLT_MODE == 3
// Frozen BV12 coset order. Score invariant bits across 32 whole
// cosets, then evaluate only the active groups which can still enter.
__attribute__((noinline)) static void screen12(Bv10SimdScratch &gs, Heap &h, int base, int p,
                                               const Bv10CodeBook &bk, Word hd, Word inv, Word act,
                                               bool emitted, const Ebch32DualBasis &groups) {
    for (int j = 0; j < 128 && base < h.bound; j += 32) {
        PLT_BARRIER("" : "+r"(inv));
        auto x = _mm512_xor_si512(
            _mm512_load_si512(groups.fixed),
            _mm512_set1_epi16(inv ^ (plotkin_wire::form(bk.split, j ^ (j >> 1)) >> bk.n_act)));
        auto lo = _mm512_permutex2var_epi16(_mm512_loadu_si512(gs.inv_lut0), x,
                                            _mm512_loadu_si512(gs.inv_lut0 + 32));
        auto hi = _mm512_permutexvar_epi16(
            _mm512_srli_epi16(x, 6), _mm512_maskz_loadu_epi16(low_mask(1u << (bk.n_inv - 6)), gs.inv_lut1));
        auto z = _mm512_add_epi16(lo, hi);
        Word pass = _mm512_cmplt_epi16_mask(z, _mm512_set1_epi16(smaller(8192, h.bound - base)));
        if (!pass)
            continue;
        _mm512_storeu_si512(gs.ord32, z);
        for (; pass; pass &= pass - 1) {
            int k = first_set32(pass), g = j + k, paid = base + gs.ord32[k];
            if (paid >= h.bound)
                continue;
            int gray = g ^ (g >> 1), a = gray & 15, b = 16 + (gray >> 4);
            Word take = bv10_score32_avx512(gs, act ^ groups.active[a] ^ groups.active[b],
                                            smaller(8192, h.bound - paid));
            for (; take; take &= take - 1) {
                int i = first_set32(take);
                Word w = groups.whole[a] ^ groups.whole[b] ^ bk.w_lo[i];
                if (!emitted || w != hd)
                    h.put(paid + gs.cost_out[i], w, p);
            }
        }
    }
}
#endif

__attribute__((noinline)) static void leaf_bv10_32way(Heap &h, int p, int base, const L *q, Word hd,
                                                      const Bv10CodeBook &bk,
                                                      [[maybe_unused]] const Ebch32DualBasis &groups,
                                                      U *aux_scratch, bool enable_dmin_skip,
                                                      PltCounters *prof) noexcept {
    if (prof)
        ++prof->k11_15_parents;
    int rem = h.bound - base;
    if (rem <= 0)
        return;

    Bv10SimdScratch &gs = *reinterpret_cast<Bv10SimdScratch *>(aux_scratch);
    bool zero_emitted = false;
    if (enable_dmin_skip) {
        if (bk.syndrome(hd) == 0u) {
            h.put(base, hd, p);
            zero_emitted = true;
            rem = h.bound - base;
            if (rem <= 0) {
                if (prof)
                    ++prof->k11_15_skipped;
                return;
            }
            if (rem <= 127) {
                const Word live = live_mask32(q, rem);
                if (bitweight32_swar(live) < 10 || live_mask32(q, (rem + 9) / 10) == 0u) {
                    if (prof)
                        ++prof->k11_15_skipped;
                    return;
                }
                sort_abs_keys32(q, gs.ord32);
                int s10 = 0;
                for (int t = 0; t < 10; ++t)
                    s10 += static_cast<int>(gs.ord32[t] >> 5u);
                if (s10 >= rem) {
                    if (prof)
                        ++prof->k11_15_skipped;
                    return;
                }
            }
        } else if (rem <= 127) {
            if (parity32_swar(hd) != 0) {
                if (live_mask32(q, rem) == 0u) {
                    if (prof)
                        ++prof->k11_15_skipped;
                    return;
                }
            } else {
                const Word lh = live_mask32(q, (rem + 1) >> 1);
                if (lh == 0u) {
                    if (prof)
                        ++prof->k11_15_skipped;
                    return;
                }
            }
        }
    }

    // Build 2x6-bit invariant-coordinate LUTs (covers up to 12 invariant bits in O(1), 0 stack arrays!):
    uint16_t *inv_w = gs.inv_w;
    for (int i = 0; i < 12; ++i)
        inv_w[i] = 0u;
    for (int i = 0; i < bk.n_inv; ++i) {
        const int pos = bk.inv_pos[i];
        inv_w[i] = static_cast<uint16_t>((q[pos] < 0) ? -static_cast<int>(q[pos]) : static_cast<int>(q[pos]));
    }
    // Two tiny subset sums. Never generate the unused high entries.
    for (int j = 0; j < 2; j++) {
        H *lut = j ? gs.inv_lut1 : gs.inv_lut0;
        lut[0] = 0;
        int bits = j ? bk.n_inv - 6 : 6;
        for (int b = 0; b < bits; b++) {
            int count = 1 << b;
            H w = inv_w[6 * j + b];
            for (int i = 0; i < count; i++)
                lut[i + count] = lut[i] + w;
        }
    }

#if PLT_MODE != 0
    uint16_t *act_w = gs.act_w;
    for (int i = 0; i < 25; ++i)
        act_w[i] = 0u;
    for (int i = 0; i < bk.n_act; ++i) {
        const int pos = bk.act_pos[i];
        act_w[i] = static_cast<uint16_t>((q[pos] < 0) ? -static_cast<int>(q[pos]) : static_cast<int>(q[pos]));
    }
#endif
#if PLT_MODE == 3
    bv10_prep_avx512(bk, gs);
#elif PLT_MODE != 0
    for (int nib = 0; nib < 6; ++nib) {
        for (unsigned m = 0u; m < 16u; ++m) {
            const uint16_t s = static_cast<uint16_t>(
                ((m & 1u) ? act_w[4 * nib + 0] : 0u) + ((m & 2u) ? act_w[4 * nib + 1] : 0u) +
                ((m & 4u) ? act_w[4 * nib + 2] : 0u) + ((m & 8u) ? act_w[4 * nib + 3] : 0u));
            gs.nib_lo[nib][m] = gs.nib_lo[nib][m + 16] = static_cast<uint8_t>(s & 0xFFu);
            gs.nib_hi[nib][m] = gs.nib_hi[nib][m + 16] = static_cast<uint8_t>(s >> 8u);
        }
    }
#endif

    auto pack_inv12 = [&](Word w) noexcept -> unsigned {
        unsigned r = 0u;
        for (int i = 0; i < bk.n_inv; ++i)
            r |= ((w >> bk.inv_pos[i]) & 1u) << i;
        return r;
    };
    unsigned cur_inv = pack_inv12(hd);
    uint32_t cur_act = bk.pack_act24(hd);
#if PLT_MODE == 3
    if (bk.mode == 1 && bk.n_inv <= 11) {
        screen12(gs, h, base, p, bk, hd, cur_inv, cur_act, zero_emitted, groups);
        return;
    }
#endif
    Word w_hi = 0u;
    const int n_cosets = 1 << bk.n_hi;

    for (int g_step = 0; g_step < n_cosets; ++g_step) {
        if (g_step > 0) {
            const int bit = first_set32(static_cast<unsigned>(g_step));
            w_hi ^= bk.hi_gen[bit];
            cur_inv ^= bk.split[bit] >> bk.n_act;
            cur_act ^= bk.split[bit] & low_mask(bk.n_act);
        }
        if (base >= h.bound)
            break;
        const int paid = base + static_cast<int>(gs.inv_lut0[cur_inv & 63u]) +
                         static_cast<int>(gs.inv_lut1[cur_inv >> 6u]);
        if (paid >= h.bound)
            continue;
        const int lim_raw = h.bound - paid;
        const int lim = (lim_raw < 8192) ? lim_raw : 8192;
        const uint32_t hi24 = cur_act;

#if PLT_MODE == 0
        (void)lim;
        (void)hi24;
        for (int u_lo = 0; u_lo < 32; ++u_lo) {
            const Word w = w_hi ^ bk.w_lo[u_lo];
            if (zero_emitted && w == hd)
                continue;
            const int tot = base + quote_mask32(q, w ^ hd);
            if (tot < h.bound)
                h.put(tot, w, p);
        }
#elif PLT_MODE == 3 || PLT_MODE == 5
#if PLT_MODE == 5
        Word take = score128<3>(bk.lo24_b, hi24, gs.nib_lo, gs.nib_hi, nullptr, gs.cost_out, lim);
#else
        Word take = bv10_score32_avx512(gs, hi24, lim);
#endif
        for (; take != 0u; take &= (take - 1u)) {
            const int u_lo = first_set32(take);
            const Word w = w_hi ^ bk.w_lo[u_lo];
            if (zero_emitted && w == hd)
                continue;
            const int tot = paid + static_cast<int>(gs.cost_out[u_lo]);
            if (tot < h.bound)
                h.put(tot, w, p);
        }
#elif PLT_MODE == 2
        const __m256i m0f = _mm256_set1_epi8(0x0F);
        const __m256i d0 = _mm256_xor_si256(_mm256_load_si256((const __m256i *)bk.lo24_b[0]),
                                            _mm256_set1_epi8(static_cast<char>(hi24 & 0xFFu)));
        const __m256i d1 = _mm256_xor_si256(_mm256_load_si256((const __m256i *)bk.lo24_b[1]),
                                            _mm256_set1_epi8(static_cast<char>((hi24 >> 8u) & 0xFFu)));
        const __m256i d2 = _mm256_xor_si256(_mm256_load_si256((const __m256i *)bk.lo24_b[2]),
                                            _mm256_set1_epi8(static_cast<char>((hi24 >> 16u) & 0xFFu)));
        const __m256i n0 = _mm256_and_si256(d0, m0f), n1 = _mm256_and_si256(_mm256_srli_epi16(d0, 4), m0f);
        const __m256i n2 = _mm256_and_si256(d1, m0f), n3 = _mm256_and_si256(_mm256_srli_epi16(d1, 4), m0f);
        const __m256i n4 = _mm256_and_si256(d2, m0f), n5 = _mm256_and_si256(_mm256_srli_epi16(d2, 4), m0f);
        const __m256i l0 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_lo[0]), n0);
        const __m256i l1 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_lo[1]), n1);
        const __m256i l2 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_lo[2]), n2);
        const __m256i l3 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_lo[3]), n3);
        const __m256i l4 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_lo[4]), n4);
        const __m256i l5 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_lo[5]), n5);
        const __m256i hh = _mm256_add_epi8(
            _mm256_add_epi8(
                _mm256_add_epi8(_mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_hi[0]), n0),
                                _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_hi[1]), n1)),
                _mm256_add_epi8(_mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_hi[2]), n2),
                                _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_hi[3]), n3))),
            _mm256_add_epi8(_mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_hi[4]), n4),
                            _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)gs.nib_hi[5]), n5)));
        auto sum_h = [](__m128i a0, __m128i a1, __m128i a2, __m128i a3, __m128i a4, __m128i a5,
                        __m128i hb) noexcept -> __m256i {
            return _mm256_add_epi16(
                _mm256_slli_epi16(_mm256_cvtepu8_epi16(hb), 8),
                _mm256_add_epi16(
                    _mm256_add_epi16(_mm256_add_epi16(_mm256_cvtepu8_epi16(a0), _mm256_cvtepu8_epi16(a1)),
                                     _mm256_add_epi16(_mm256_cvtepu8_epi16(a2), _mm256_cvtepu8_epi16(a3))),
                    _mm256_add_epi16(_mm256_cvtepu8_epi16(a4), _mm256_cvtepu8_epi16(a5))));
        };
        const __m256i c0 =
            sum_h(_mm256_castsi256_si128(l0), _mm256_castsi256_si128(l1), _mm256_castsi256_si128(l2),
                  _mm256_castsi256_si128(l3), _mm256_castsi256_si128(l4), _mm256_castsi256_si128(l5),
                  _mm256_castsi256_si128(hh));
        const __m256i c1 = sum_h(_mm256_extracti128_si256(l0, 1), _mm256_extracti128_si256(l1, 1),
                                 _mm256_extracti128_si256(l2, 1), _mm256_extracti128_si256(l3, 1),
                                 _mm256_extracti128_si256(l4, 1), _mm256_extracti128_si256(l5, 1),
                                 _mm256_extracti128_si256(hh, 1));
        const __m256i thr = _mm256_set1_epi16(static_cast<short>(lim));
        const __m256i pk = _mm256_packs_epi16(_mm256_cmpgt_epi16(thr, c0), _mm256_cmpgt_epi16(thr, c1));
        const uint32_t rm = static_cast<uint32_t>(_mm256_movemask_epi8(pk));
        Word take = (rm & 0xFF0000FFu) | ((rm & 0x0000FF00u) << 8u) | ((rm & 0x00FF0000u) >> 8u);
        if (take != 0u) {
            _mm256_store_si256((__m256i *)gs.cost_out, c0);
            _mm256_store_si256((__m256i *)(gs.cost_out + 16), c1);
            for (; take != 0u; take &= (take - 1u)) {
                const int u_lo = first_set32(take);
                const Word w = w_hi ^ bk.w_lo[u_lo];
                if (zero_emitted && w == hd)
                    continue;
                const int tot = paid + static_cast<int>(gs.cost_out[u_lo]);
                if (tot < h.bound)
                    h.put(tot, w, p);
            }
        }
#elif PLT_MODE == 1
        const __m128i m0f = _mm_set1_epi8(0x0F);
        const __m128i thr = _mm_set1_epi16(static_cast<short>(lim));
        Word take = 0u;
        for (int half = 0; half < 32; half += 16) {
            __m128i c_lo = _mm_setzero_si128();
            __m128i c_hi = _mm_setzero_si128();
            __m128i hh = _mm_setzero_si128();
            for (int b_ix = 0; b_ix < 3; ++b_ix) {
                PLT_BARRIER("" : "+r"(b_ix));
                const __m128i hb = _mm_set1_epi8(static_cast<char>((hi24 >> (8 * b_ix)) & 0xFFu));
                const __m128i db =
                    _mm_xor_si128(_mm_load_si128((const __m128i *)(bk.lo24_b[b_ix] + half)), hb);
                const __m128i na = _mm_and_si128(db, m0f);
                const __m128i nb = _mm_and_si128(_mm_srli_epi16(db, 4), m0f);
                const __m128i la =
                    _mm_shuffle_epi8(_mm_load_si128((const __m128i *)gs.nib_lo[2 * b_ix + 0]), na);
                const __m128i lb =
                    _mm_shuffle_epi8(_mm_load_si128((const __m128i *)gs.nib_lo[2 * b_ix + 1]), nb);
                hh = _mm_add_epi8(
                    hh, _mm_add_epi8(
                            _mm_shuffle_epi8(_mm_load_si128((const __m128i *)gs.nib_hi[2 * b_ix + 0]), na),
                            _mm_shuffle_epi8(_mm_load_si128((const __m128i *)gs.nib_hi[2 * b_ix + 1]), nb)));
                c_lo = _mm_add_epi16(c_lo, _mm_add_epi16(_mm_cvtepu8_epi16(la), _mm_cvtepu8_epi16(lb)));
                c_hi = _mm_add_epi16(c_hi, _mm_add_epi16(_mm_cvtepu8_epi16(_mm_srli_si128(la, 8)),
                                                         _mm_cvtepu8_epi16(_mm_srli_si128(lb, 8))));
            }
            c_lo = _mm_add_epi16(c_lo, _mm_slli_epi16(_mm_cvtepu8_epi16(hh), 8));
            c_hi = _mm_add_epi16(c_hi, _mm_slli_epi16(_mm_cvtepu8_epi16(_mm_srli_si128(hh, 8)), 8));
            _mm_store_si128((__m128i *)(gs.cost_out + half), c_lo);
            _mm_store_si128((__m128i *)(gs.cost_out + half + 8), c_hi);
            const __m128i pk = _mm_packs_epi16(_mm_cmpgt_epi16(thr, c_lo), _mm_cmpgt_epi16(thr, c_hi));
            take |= static_cast<Word>(_mm_movemask_epi8(pk)) << half;
        }
        for (; take != 0u; take &= (take - 1u)) {
            const int u_lo = first_set32(take);
            const Word w = w_hi ^ bk.w_lo[u_lo];
            if (zero_emitted && w == hd)
                continue;
            const int tot = paid + static_cast<int>(gs.cost_out[u_lo]);
            if (tot < h.bound)
                h.put(tot, w, p);
        }
#elif PLT_MODE == 4
        const uint8x16_t m0f = vdupq_n_u8(0x0Fu);
        const uint16x8_t thr = vdupq_n_u16(static_cast<uint16_t>(lim));
        const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
        Word take = 0u;
        for (int half = 0; half < 32; half += 16) {
            uint16x8_t c_lo = vdupq_n_u16(0);
            uint16x8_t c_hi = vdupq_n_u16(0);
            uint8x16_t hh = vdupq_n_u8(0);
            for (int b_ix = 0; b_ix < 3; ++b_ix) {
                PLT_BARRIER("" : "+r"(b_ix));
                const uint8x16_t hb = vdupq_n_u8(static_cast<uint8_t>((hi24 >> (8 * b_ix)) & 0xFFu));
                const uint8x16_t db = veorq_u8(vld1q_u8(bk.lo24_b[b_ix] + half), hb);
                const uint8x16_t na = vandq_u8(db, m0f);
                const uint8x16_t nb = vshrq_n_u8(db, 4);
                const uint8x16_t la = vqtbl1q_u8(vld1q_u8(gs.nib_lo[2 * b_ix + 0]), na);
                const uint8x16_t lb = vqtbl1q_u8(vld1q_u8(gs.nib_lo[2 * b_ix + 1]), nb);
                hh = vaddq_u8(hh, vaddq_u8(vqtbl1q_u8(vld1q_u8(gs.nib_hi[2 * b_ix + 0]), na),
                                           vqtbl1q_u8(vld1q_u8(gs.nib_hi[2 * b_ix + 1]), nb)));
                c_lo = vaddq_u16(c_lo, vaddl_u8(vget_low_u8(la), vget_low_u8(lb)));
                c_hi = vaddq_u16(c_hi, vaddl_u8(vget_high_u8(la), vget_high_u8(lb)));
            }
            c_lo = vaddq_u16(c_lo, vshll_n_u8(vget_low_u8(hh), 8));
            c_hi = vaddq_u16(c_hi, vshll_n_u8(vget_high_u8(hh), 8));
            vst1q_u16(gs.cost_out + half, c_lo);
            vst1q_u16(gs.cost_out + half + 8, c_hi);
            const uint8x16_t pk = vandq_u8(
                vcombine_u8(vmovn_u16(vcltq_u16(c_lo, thr)), vmovn_u16(vcltq_u16(c_hi, thr))), bmask);
            const Word m16 = static_cast<Word>(vaddv_u8(vget_low_u8(pk))) |
                             (static_cast<Word>(vaddv_u8(vget_high_u8(pk))) << 8u);
            take |= (m16 << half);
        }
        for (; take != 0u; take &= (take - 1u)) {
            const int u_lo = first_set32(take);
            const Word w = w_hi ^ bk.w_lo[u_lo];
            if (zero_emitted && w == hd)
                continue;
            const int tot = paid + static_cast<int>(gs.cost_out[u_lo]);
            if (tot < h.bound)
                h.put(tot, w, p);
        }
#endif
    }
}

// ============================================================================

// ============================================================================

static inline bool min_flips_ge_rem(const L *q, int cnt, int r_lim, Word ex_mask, H *ord_buf,
                                    bool &ord_ready) noexcept {
    if (r_lim <= 0)
        return true;
    const int flo = ceil_div_small(r_lim, cnt);
    if (flo <= 127) {
        const Word m_lo = live_mask32(q, flo) & ~ex_mask;
        const int k_lo = bitweight32_swar(m_lo);
        if (k_lo >= cnt)
            return false;
        const int ceil_b = flo;
        if (ceil_b == flo && k_lo == 0)
            return true;
        if (ceil_b != flo && ceil_b <= 127 && (live_mask32(q, ceil_b) & ~ex_mask) == 0u)
            return true;
    }
    if (r_lim <= 127 && bitweight32_swar(live_mask32(q, r_lim) & ~ex_mask) < cnt)
        return true;
    if (!ord_ready) {
        sort_abs_keys32(q, ord_buf);
        ord_ready = true;
    }
    int s = 0, got = 0;
    for (int i = 0; i < 32 && got < cnt; ++i) {
        const unsigned j = ord_buf[i] & 31u;
        if ((ex_mask >> j) & 1u)
            continue;
        s += static_cast<int>(ord_buf[i] >> 5u);
        ++got;
    }
    return s >= r_lim;
}

static inline bool try_exact_dmin_wht_skip(Heap &h, int p, int base, const L *q, int d, Word hd,
                                           const Ebch32DualBasis &B, H *ord_scratch, bool enable_bch_precert,
                                           bool &has_skip_w, Word &skip_w) noexcept {
    has_skip_w = false;
    skip_w = 0u;
    int rem = h.bound - base;
    if (rem <= 0)
        return true;

    if (!enable_bch_precert) {
        if (rem > 127)
            return false;
        if (parity32_swar(hd) != 0) {
            return live_mask32(q, rem) == 0u;
        }
        const unsigned syn = static_cast<unsigned>(B.fam.invert(hd) >> d);
        if (syn != 0u) {
            const Word lh = live_mask32(q, (rem + 1) >> 1);
            if (lh == 0u)
                return true;
            if ((lh & (lh - 1u)) == 0u) {
                const int j0 = first_set32(lh);
                const int a0 = (q[j0] < 0) ? -static_cast<int>(q[j0]) : static_cast<int>(q[j0]);
                if ((live_mask32(q, rem - a0) & ~(1u << j0)) == 0u)
                    return true;
            }
            return false;
        }
        int eff_rem = (h.window_ticks < rem) ? h.window_ticks : rem;
        const int d_min = static_cast<int>(B.dmin_ebch[d]);
        bool ord_r = false;
        if (min_flips_ge_rem(q, d_min, eff_rem, 0u, ord_scratch, ord_r)) {
            h.put(base, hd, p);
            return true;
        }
        return false;
    }

    bool ord_r = false;
    const int d_min = static_cast<int>(B.dmin_ebch[d]);
    auto mag_at = [&](unsigned j) noexcept -> int {
        const int v = static_cast<int>(q[j]);
        return (v < 0) ? -v : v;
    };

    if (parity32_swar(hd) == 0) {
        const unsigned s1 = gf32_s1_swar(hd);
        if (s1 == 0u) {
            const Word inv_hd = B.fam.invert(hd);
            if ((inv_hd >> d) == 0u) {
                h.put(base, hd, p);
                has_skip_w = true;
                skip_w = hd;
                rem = h.bound - base;
                return min_flips_ge_rem(q, d_min, rem, 0u, ord_scratch, ord_r);
            }
            const unsigned s3 = B.gf32_s3_of_word(hd);
            const int need = (s3 != 0u) ? 4 : (((inv_hd >> 16u) == 0u) ? 8 : 6);
            return min_flips_ge_rem(q, need, rem, 0u, ord_scratch, ord_r);
        }
        if (rem <= 254 && live_mask32(q, (rem + 1) >> 1) == 0u)
            return true;
        const unsigned s3 = B.gf32_s3_of_word(hd);
        const unsigned D = 1u ^ gf32_mul(s3, B.gf32_inv3[s1]);
        const uint8_t ur = B.gf32_quad_root[D];
        if (ur == 0xFFu) {
            return min_flips_ge_rem(q, 4, rem, 0u, ord_scratch, ord_r);
        }
        const unsigned j1 = gf32_mul(s1, ur);
        const unsigned j2 = j1 ^ s1;
        const Word w2 = hd ^ (1u << j1) ^ (1u << j2);
        const Word inv_w2 = B.fam.invert(w2);
        if ((inv_w2 >> d) != 0u) {
            const int need = ((inv_w2 >> 16u) == 0u) ? 6 : 4;
            return min_flips_ge_rem(q, need, rem, 0u, ord_scratch, ord_r);
        }
        const int c2 = mag_at(j1) + mag_at(j2);
        if (base + c2 < h.bound)
            h.put(base + c2, w2, p);
        has_skip_w = true;
        skip_w = w2;
        rem = h.bound - base;
        return min_flips_ge_rem(q, d_min - 2, rem, (1u << j1) | (1u << j2), ord_scratch, ord_r);
    } else {
        if (rem <= 127 && live_mask32(q, rem) == 0u)
            return true;
        const unsigned s1 = gf32_s1_swar(hd);
        const unsigned s3 = B.gf32_s3_of_word(hd);
        if (s3 != B.bch_s3_col[s1]) {
            return min_flips_ge_rem(q, 3, rem, 0u, ord_scratch, ord_r);
        }
        const Word w1 = hd ^ (1u << s1);
        const Word inv_w1 = B.fam.invert(w1);
        if ((inv_w1 >> d) != 0u) {
            const int need = ((inv_w1 >> 16u) == 0u) ? 7 : 5;
            return min_flips_ge_rem(q, need, rem, 0u, ord_scratch, ord_r);
        }
        const int c1 = mag_at(s1);
        if (base + c1 < h.bound)
            h.put(base + c1, w1, p);
        has_skip_w = true;
        skip_w = w1;
        rem = h.bound - base;
        return min_flips_ge_rem(q, d_min - 1, rem, (1u << s1), ord_scratch, ord_r);
    }
}

#if PLT_MODE == 3
template <int M, bool Second>
__attribute__((noinline)) static __m512i wht_coset_half32_avx512(const L *qh, const Word *sc,
                                                                 S *work) noexcept {
    const __m512i z = _mm512_setzero_si512();
#define PLT_LDZ(I)                                                                                           \
    __m512i x##I = _mm512_set1_epi16(static_cast<short>(qh[I]));                                             \
    x##I = _mm512_mask_sub_epi16(x##I, static_cast<__mmask32>(sc[I]), z, x##I)
    PLT_LDZ(0);
    PLT_LDZ(1);
    PLT_LDZ(2);
    PLT_LDZ(3);
    PLT_LDZ(4);
    PLT_LDZ(5);
    PLT_LDZ(6);
    PLT_LDZ(7);
    PLT_LDZ(8);
    PLT_LDZ(9);
    PLT_LDZ(10);
    PLT_LDZ(11);
    PLT_LDZ(12);
    PLT_LDZ(13);
    PLT_LDZ(14);
    PLT_LDZ(15);
#undef PLT_LDZ
#define PLT_BF(A, B)                                                                                         \
    do {                                                                                                     \
        const __m512i _u = (A), _v = (B);                                                                    \
        (A) = _mm512_add_epi16(_u, _v);                                                                      \
        (B) = _mm512_sub_epi16(_u, _v);                                                                      \
    } while (0)
    PLT_BF(x0, x1);
    PLT_BF(x2, x3);
    PLT_BF(x4, x5);
    PLT_BF(x6, x7);
    PLT_BF(x8, x9);
    PLT_BF(x10, x11);
    PLT_BF(x12, x13);
    PLT_BF(x14, x15);
    PLT_BF(x0, x2);
    PLT_BF(x1, x3);
    PLT_BF(x4, x6);
    PLT_BF(x5, x7);
    PLT_BF(x8, x10);
    PLT_BF(x9, x11);
    PLT_BF(x12, x14);
    PLT_BF(x13, x15);
    PLT_BF(x0, x4);
    PLT_BF(x1, x5);
    PLT_BF(x2, x6);
    PLT_BF(x3, x7);
    PLT_BF(x8, x12);
    PLT_BF(x9, x13);
    PLT_BF(x10, x14);
    PLT_BF(x11, x15);
    PLT_BF(x0, x8);
    PLT_BF(x1, x9);
    PLT_BF(x2, x10);
    PLT_BF(x3, x11);
    PLT_BF(x4, x12);
    PLT_BF(x5, x13);
    PLT_BF(x6, x14);
    PLT_BF(x7, x15);
#undef PLT_BF
    x0 = _mm512_abs_epi16(x0);
    x1 = _mm512_abs_epi16(x1);
    x2 = _mm512_abs_epi16(x2);
    x3 = _mm512_abs_epi16(x3);
    x4 = _mm512_abs_epi16(x4);
    x5 = _mm512_abs_epi16(x5);
    x6 = _mm512_abs_epi16(x6);
    x7 = _mm512_abs_epi16(x7);
    x8 = _mm512_abs_epi16(x8);
    x9 = _mm512_abs_epi16(x9);
    x10 = _mm512_abs_epi16(x10);
    x11 = _mm512_abs_epi16(x11);
    x12 = _mm512_abs_epi16(x12);
    x13 = _mm512_abs_epi16(x13);
    x14 = _mm512_abs_epi16(x14);
    x15 = _mm512_abs_epi16(x15);
    if constexpr (M >= 2) {
        x0 = _mm512_max_epi16(x0, x1);
        x2 = _mm512_max_epi16(x2, x3);
        x4 = _mm512_max_epi16(x4, x5);
        x6 = _mm512_max_epi16(x6, x7);
        x8 = _mm512_max_epi16(x8, x9);
        x10 = _mm512_max_epi16(x10, x11);
        x12 = _mm512_max_epi16(x12, x13);
        x14 = _mm512_max_epi16(x14, x15);
    }
    if constexpr (M >= 4) {
        x0 = _mm512_max_epi16(x0, x2);
        x4 = _mm512_max_epi16(x4, x6);
        x8 = _mm512_max_epi16(x8, x10);
        x12 = _mm512_max_epi16(x12, x14);
    }
    if constexpr (M >= 8) {
        x0 = _mm512_max_epi16(x0, x4);
        x8 = _mm512_max_epi16(x8, x12);
    }
    if constexpr (M >= 16) {
        x0 = _mm512_max_epi16(x0, x8);
    }
    __m512i best = z;
#define PLT_EMITG(G, REG)                                                                                    \
    do {                                                                                                     \
        if constexpr (!Second)                                                                               \
            _mm512_store_si512(work + 32 * (G), (REG));                                                      \
        else                                                                                                 \
            best = _mm512_max_epi16(best, _mm512_add_epi16((REG), _mm512_load_si512(work + 32 * (G))));      \
    } while (0)
    if constexpr (M == 1) {
        PLT_EMITG(0, x0);
        PLT_EMITG(1, x1);
        PLT_EMITG(2, x2);
        PLT_EMITG(3, x3);
        PLT_EMITG(4, x4);
        PLT_EMITG(5, x5);
        PLT_EMITG(6, x6);
        PLT_EMITG(7, x7);
        PLT_EMITG(8, x8);
        PLT_EMITG(9, x9);
        PLT_EMITG(10, x10);
        PLT_EMITG(11, x11);
        PLT_EMITG(12, x12);
        PLT_EMITG(13, x13);
        PLT_EMITG(14, x14);
        PLT_EMITG(15, x15);
    } else if constexpr (M == 2) {
        PLT_EMITG(0, x0);
        PLT_EMITG(1, x2);
        PLT_EMITG(2, x4);
        PLT_EMITG(3, x6);
        PLT_EMITG(4, x8);
        PLT_EMITG(5, x10);
        PLT_EMITG(6, x12);
        PLT_EMITG(7, x14);
    } else if constexpr (M == 4) {
        PLT_EMITG(0, x0);
        PLT_EMITG(1, x4);
        PLT_EMITG(2, x8);
        PLT_EMITG(3, x12);
    } else if constexpr (M == 8) {
        PLT_EMITG(0, x0);
        PLT_EMITG(1, x8);
    } else {
        PLT_EMITG(0, x0);
    }
#undef PLT_EMITG
    return best;
}
#elif PLT_MODE == 4
// Register-lean NEON 16-pt WHT over 8 cosets/vector (-ffixed-v8..v15 leaves only 24 Q regs: two 8-vector halves
// + one 16-vector stage-4 pass through the idle aux scratch tmp (work[256..383]) => 0 Q-register stack spills):
// Expand the two sign nibbles with one pair of table loads.
static constexpr struct Signs {
    int16_t rows[16][4]{};
    constexpr Signs() {
        for (int i = 0; i < 16; i++)
            for (int j = 0; j < 4; j++)
                rows[i][j] = -((i >> j) & 1);
    }
} signs;
template <int M, bool Second>
__attribute__((noinline)) static int16x8_t wht_coset_half8_neon(const L *qh, const Word *sc, int shift,
                                                                S *work) noexcept {
    alignas(16) [[maybe_unused]] static constexpr uint16_t kBit16[8] = {1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u};
    S *tmp = work + 256;
#define PLT_LDN(I)                                                                                           \
    int16x8_t x##I;                                                                                          \
    do {                                                                                                     \
        const int16x8_t _a = vdupq_n_s16(static_cast<int16_t>(qh[(I) + 8 * hf]));                            \
        const unsigned code = (sc[(I) + 8 * hf] >> shift) & 255;                                             \
        const int16x8_t _s = vcombine_s16(vld1_s16(signs.rows[code & 15]), vld1_s16(signs.rows[code >> 4])); \
        x##I = vsubq_s16(veorq_s16(_a, _s), _s);                                                             \
    } while (0)
#define PLT_BF(A, B)                                                                                         \
    do {                                                                                                     \
        const int16x8_t _u = (A), _v = (B);                                                                  \
        (A) = vaddq_s16(_u, _v);                                                                             \
        (B) = vsubq_s16(_u, _v);                                                                             \
    } while (0)
    for (int hf = 0; hf < 2; ++hf) {
        PLT_LDN(0);
        PLT_LDN(1);
        PLT_LDN(2);
        PLT_LDN(3);
        PLT_LDN(4);
        PLT_LDN(5);
        PLT_LDN(6);
        PLT_LDN(7);
        PLT_BF(x0, x1);
        PLT_BF(x2, x3);
        PLT_BF(x4, x5);
        PLT_BF(x6, x7);
        PLT_BF(x0, x2);
        PLT_BF(x1, x3);
        PLT_BF(x4, x6);
        PLT_BF(x5, x7);
        PLT_BF(x0, x4);
        PLT_BF(x1, x5);
        PLT_BF(x2, x6);
        PLT_BF(x3, x7);
        S *t = tmp + 64 * hf;
        vst1q_s16(t + 0, x0);
        vst1q_s16(t + 8, x1);
        vst1q_s16(t + 16, x2);
        vst1q_s16(t + 24, x3);
        vst1q_s16(t + 32, x4);
        vst1q_s16(t + 40, x5);
        vst1q_s16(t + 48, x6);
        vst1q_s16(t + 56, x7);
    }
#undef PLT_BF
#undef PLT_LDN
    for (int k = 0; k < 8; ++k) {
        const int16x8_t a = vld1q_s16(tmp + 8 * k);
        const int16x8_t b = vld1q_s16(tmp + 64 + 8 * k);
        vst1q_s16(tmp + 8 * k, vabsq_s16(vaddq_s16(a, b)));
        vst1q_s16(tmp + 64 + 8 * k, vabsq_s16(vsubq_s16(a, b)));
    }
    int16x8_t best = vdupq_n_s16(0);
    for (int g = 0; g < 16 / M; ++g) {
        int16x8_t acc = vld1q_s16(tmp + 8 * (M * g));
        for (int i = 1; i < M; ++i)
            acc = vmaxq_s16(acc, vld1q_s16(tmp + 8 * (M * g + i)));
        if constexpr (!Second)
            vst1q_s16(work + 8 * g, acc);
        else
            best = vmaxq_s16(best, vaddq_s16(acc, vld1q_s16(work + 8 * g)));
    }
    return best;
}
#elif PLT_MODE == 5
template <int M, bool Second>
__attribute__((noinline)) static V wht_coset_half8_wasm(const L *qh, const Word *sc, int shift,
                                                        S *work) noexcept {
    alignas(16) [[maybe_unused]] static constexpr uint16_t kBit16[8] = {1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u};
    const V bm = wasm_v128_load(kBit16);
    S *tmp = work + 256;
#define PLT_LDN(I)                                                                                           \
    V x##I;                                                                                                  \
    do {                                                                                                     \
        const V _a = wasm_i16x8_splat(static_cast<int16_t>(qh[(I) + 8 * hf]));                               \
        const V _s = wasm_i16x8_ne(wasm_v128_and(wasm_i16x8_splat(sc[I + 8 * hf] >> shift), bm),             \
                                   wasm_i16x8_splat(0));                                                     \
        x##I = wasm_i16x8_sub(wasm_v128_xor(_a, _s), _s);                                                    \
    } while (0)
#define PLT_BF(A, B)                                                                                         \
    do {                                                                                                     \
        const V _u = (A), _v = (B);                                                                          \
        (A) = wasm_i16x8_add(_u, _v);                                                                        \
        (B) = wasm_i16x8_sub(_u, _v);                                                                        \
    } while (0)
    for (int hf = 0; hf < 2; ++hf) {
        PLT_LDN(0);
        PLT_LDN(1);
        PLT_LDN(2);
        PLT_LDN(3);
        PLT_LDN(4);
        PLT_LDN(5);
        PLT_LDN(6);
        PLT_LDN(7);
        PLT_BF(x0, x1);
        PLT_BF(x2, x3);
        PLT_BF(x4, x5);
        PLT_BF(x6, x7);
        PLT_BF(x0, x2);
        PLT_BF(x1, x3);
        PLT_BF(x4, x6);
        PLT_BF(x5, x7);
        PLT_BF(x0, x4);
        PLT_BF(x1, x5);
        PLT_BF(x2, x6);
        PLT_BF(x3, x7);
        S *t = tmp + 64 * hf;
        wasm_v128_store(t + 0, x0);
        wasm_v128_store(t + 8, x1);
        wasm_v128_store(t + 16, x2);
        wasm_v128_store(t + 24, x3);
        wasm_v128_store(t + 32, x4);
        wasm_v128_store(t + 40, x5);
        wasm_v128_store(t + 48, x6);
        wasm_v128_store(t + 56, x7);
    }
#undef PLT_BF
#undef PLT_LDN
    for (int k = 0; k < 8; ++k) {
        const V a = wasm_v128_load(tmp + 8 * k);
        const V b = wasm_v128_load(tmp + 64 + 8 * k);
        wasm_v128_store(tmp + 8 * k, wasm_i16x8_abs(wasm_i16x8_add(a, b)));
        wasm_v128_store(tmp + 64 + 8 * k, wasm_i16x8_abs(wasm_i16x8_sub(a, b)));
    }
    V best = wasm_i16x8_splat(0);
    for (int g = 0; g < 16 / M; ++g) {
        V acc = wasm_v128_load(tmp + 8 * (M * g));
        for (int i = 1; i < M; ++i)
            acc = wasm_i16x8_max(acc, wasm_v128_load(tmp + 8 * (M * g + i)));
        if constexpr (!Second)
            wasm_v128_store(work + 8 * g, acc);
        else
            best = wasm_i16x8_max(best, wasm_i16x8_add(acc, wasm_v128_load(work + 8 * g)));
    }
    return best;
}
#endif

#if PLT_MODE == 1 || PLT_MODE == 2
// Eight or sixteen independent cosets per vector. The two halves of
// a butterfly pass through the existing scratch to bound register use.
#if PLT_MODE == 2
using Band = short __attribute__((vector_size(32)));
#else
using Band = short __attribute__((vector_size(16)));
#endif
static inline Band band_max(Band a, Band b) {
    return (a > b) ? a : b;
}
__attribute__((noinline)) static Word screen_walsh(const L *q, int count, int r, int cut, const Word *sign,
                                                   S *work) {
    constexpr int width = sizeof(Band) / 2;
    alignas(32) static constexpr H mask[] = {1,   2,   4,    8,    16,   32,   64,    128,
                                             256, 512, 1024, 2048, 4096, 8192, 16384, 32768};
    Band bits;
    std::memcpy(&bits, mask, sizeof bits);
    Band *a = reinterpret_cast<Band *>(work);
    Band *left = a + 16;
    Word live = 0;
    for (int k = 0; k < count; k += width) {
        Band best = {};
        for (int half = 0; half < 32; half += 16) {
            for (int j = 0; j < 16; j++) {
                short signs = short(sign[j + half] >> k);
                Band x = Band{} + signs;
                Band v = Band{} + short(q[j + half]);
                a[j] = ((x & bits) != 0) ? -v : v;
            }
            for (int h = 1; h < 16; h *= 2)
                for (int j = 0; j < 16; j += h * 2)
                    for (int i = j; i < j + h; i++) {
                        Band x = a[i], y = a[i + h];
                        a[i] = x + y;
                        a[i + h] = x - y;
                    }
            for (int j = 0; j < 16; j += 1 << r) {
                Band mx = {};
                for (int i = j; i < j + (1 << r); i++)
                    mx = band_max(mx, band_max(a[i], -a[i]));
                if (half)
                    best = band_max(best, mx + left[j]);
                else
                    left[j] = mx;
            }
        }
        Band test = best >= short(cut);
#if PLT_MODE == 2
        auto lo = _mm256_castsi256_si128((__m256i)test), hi = _mm256_extracti128_si256((__m256i)test, 1);
        live |= Word(_mm_movemask_epi8(_mm_packs_epi16(lo, hi))) << k;
#else
        live |= Word(_mm_movemask_epi8(_mm_packs_epi16((__m128i)test, _mm_setzero_si128()))) << k;
#endif
    }
    return live & low_mask(count);
}
#endif

__attribute__((noinline)) static Word coset_viable_mask32(const L *q, int count, int r, int cut0,
                                                          const Ebch32DualBasis &B, S *work) noexcept {
    const Word mask_all = low_mask(count);
    if (count <= 4 || cut0 <= 0)
        return mask_all;
#if PLT_MODE == 3
    __m512i best;
    switch (r) {
    case 0:
        (void)wht_coset_half32_avx512<1, false>(q, B.sign_col, work);
        best = wht_coset_half32_avx512<1, true>(q + 16, B.sign_col + 16, work);
        break;
    case 1:
        (void)wht_coset_half32_avx512<2, false>(q, B.sign_col, work);
        best = wht_coset_half32_avx512<2, true>(q + 16, B.sign_col + 16, work);
        break;
    case 2:
        (void)wht_coset_half32_avx512<4, false>(q, B.sign_col, work);
        best = wht_coset_half32_avx512<4, true>(q + 16, B.sign_col + 16, work);
        break;
    case 3:
        (void)wht_coset_half32_avx512<8, false>(q, B.sign_col, work);
        best = wht_coset_half32_avx512<8, true>(q + 16, B.sign_col + 16, work);
        break;
    default:
        (void)wht_coset_half32_avx512<16, false>(q, B.sign_col, work);
        best = wht_coset_half32_avx512<16, true>(q + 16, B.sign_col + 16, work);
        break;
    }
    PLT_BARRIER("" : "+r"(cut0) : "v"(best));
    return static_cast<Word>(_mm512_cmpge_epi16_mask(best, _mm512_set1_epi16(static_cast<short>(cut0)))) &
           mask_all;
#elif PLT_MODE == 1 || PLT_MODE == 2
    return screen_walsh(q, count, r, cut0, B.sign_col, work);
#elif PLT_MODE == 4
    alignas(16) [[maybe_unused]] static constexpr uint16_t kBit16[8] = {1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u};
    Word out = 0u;
    for (int c0 = 0; c0 < count; c0 += 8) {
        int16x8_t best;
        switch (r) {
        case 0:
            (void)wht_coset_half8_neon<1, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_neon<1, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        case 1:
            (void)wht_coset_half8_neon<2, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_neon<2, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        case 2:
            (void)wht_coset_half8_neon<4, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_neon<4, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        case 3:
            (void)wht_coset_half8_neon<8, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_neon<8, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        default:
            (void)wht_coset_half8_neon<16, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_neon<16, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        }
        PLT_BARRIER("" : "+r"(cut0) : "w"(best));
        const uint16x8_t cmp =
            vandq_u16(vcgeq_s16(best, vdupq_n_s16(static_cast<int16_t>(cut0))), vld1q_u16(neon_source(kBit16)));
        out |= static_cast<Word>(vaddvq_u16(cmp)) << c0;
    }
    return out & mask_all;
#elif PLT_MODE == 5
    alignas(16) [[maybe_unused]] static constexpr uint16_t kBit16[8] = {1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u};
    Word out = 0u;
    for (int c0 = 0; c0 < count; c0 += 8) {
        V best;
        switch (r) {
        case 0:
            (void)wht_coset_half8_wasm<1, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_wasm<1, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        case 1:
            (void)wht_coset_half8_wasm<2, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_wasm<2, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        case 2:
            (void)wht_coset_half8_wasm<4, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_wasm<4, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        case 3:
            (void)wht_coset_half8_wasm<8, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_wasm<8, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        default:
            (void)wht_coset_half8_wasm<16, false>(q, B.sign_col, c0, work);
            best = wht_coset_half8_wasm<16, true>(q + 16, B.sign_col + 16, c0, work);
            break;
        }
        out |= Word(wasm_i16x8_bitmask(wasm_i16x8_ge(best, wasm_i16x8_splat(cut0)))) << c0;
    }
    return out & mask_all;
#else
    (void)q;
    (void)r;
    (void)B;
    (void)work;
    return mask_all;
#endif
}

#if PLT_MODE == 3
__attribute__((noinline)) static Word wht_u32_avx512(const L *q, Word off, int r, int cut0,
                                                     S *wht_arena) noexcept {
    __m512i f = _mm512_cvtepi8_epi16(_mm256_loadu_si256((const __m256i *)q));
    f = _mm512_mask_sub_epi16(f, static_cast<__mmask32>(off), _mm512_setzero_si512(), f);
    const __m512i t0 = _mm512_rol_epi32(f, 16);
    f = _mm512_mask_sub_epi16(_mm512_add_epi16(f, t0), 0xAAAAAAAAu, t0, f);
    const __m512i t1 = _mm512_shuffle_epi32(f, _MM_PERM_CDAB);
    f = _mm512_mask_sub_epi16(_mm512_add_epi16(f, t1), 0xCCCCCCCCu, t1, f);
    const __m512i t2 = _mm512_shuffle_epi32(f, _MM_PERM_BADC);
    f = _mm512_mask_sub_epi16(_mm512_add_epi16(f, t2), 0xF0F0F0F0u, t2, f);
    const __m512i t3 = _mm512_shuffle_i32x4(f, f, 0xB1);
    f = _mm512_mask_sub_epi16(_mm512_add_epi16(f, t3), 0xFF00FF00u, t3, f);

    const __m512i af = _mm512_abs_epi16(f);
    __m512i z = af;
    if (r >= 1)
        z = _mm512_max_epi16(z, _mm512_rol_epi32(z, 16));
    if (r >= 2)
        z = _mm512_max_epi16(z, _mm512_shuffle_epi32(z, _MM_PERM_CDAB));
    if (r >= 3)
        z = _mm512_max_epi16(z, _mm512_shuffle_epi32(z, _MM_PERM_BADC));
    if (r >= 4)
        z = _mm512_max_epi16(z, _mm512_shuffle_i32x4(z, z, 0xB1));
    const __m512i score = _mm512_add_epi16(af, _mm512_shuffle_i32x4(z, z, 0x4E));
    const Word live_u =
        static_cast<Word>(_mm512_cmpge_epi16_mask(score, _mm512_set1_epi16(static_cast<short>(cut0)))) &
        0xFFFFu;
    if (live_u != 0u) {
        _mm512_store_si512(wht_arena, f);
        _mm512_store_si512(wht_arena + 32, af);
    }
    return live_u;
}
#endif

#if PLT_MODE == 4 || PLT_MODE == 5
// Score two signed 16-point transforms. A lower Walsh index survives
// exactly when the strongest eligible partner reaches the cutoff.
__attribute__((noinline)) static Word wht_u32_pair(const L *q, Word off, int r, int cut, S *work) noexcept {
    using Octet = L __attribute__((vector_size(8)));
    using Eight = S __attribute__((vector_size(16)));
    [[maybe_unused]] const Eight bits{1, 2, 4, 8, 16, 32, 64, 128};
    auto load = [&](int first) {
        Octet input;
        __builtin_memcpy(&input, q + first, 8);
        Eight x = __builtin_convertvector(input, Eight);
        Eight mask = (bits & S((off >> first) & 255)) != 0;
        return (x ^ mask) - mask;
    };
    // Alternating factors of -2 turn selected sums into differences.
    // The two half-transforms have magnitude at most 16 * 127.
    auto transform = [](Eight x) {
        Eight y = __builtin_shufflevector(x, x, 1, 0, 3, 2, 5, 4, 7, 6);
        x = (y + x) + (Eight{0, -2, 0, -2, 0, -2, 0, -2} * x);
        y = __builtin_shufflevector(x, x, 2, 3, 0, 1, 6, 7, 4, 5);
        x = (y + x) + (Eight{0, 0, -2, -2, 0, 0, -2, -2} * x);
        y = __builtin_shufflevector(x, x, 4, 5, 6, 7, 0, 1, 2, 3);
        return __builtin_shufflevector(x + y, y - x, 0, 1, 2, 3, 12, 13, 14, 15);
    };
    auto magnitude = [](Eight x) { return x < 0 ? -x : x; };
    auto maximum = [](Eight x, Eight y) { return x > y ? x : y; };
    auto reduce = [&](Eight x) {
        if (r >= 1)
            x = maximum(x, __builtin_shufflevector(x, x, 1, 0, 3, 2, 5, 4, 7, 6));
        if (r >= 2)
            x = maximum(x, __builtin_shufflevector(x, x, 2, 3, 0, 1, 6, 7, 4, 5));
        if (r >= 3)
            x = maximum(x, __builtin_shufflevector(x, x, 4, 5, 6, 7, 0, 1, 2, 3));
        return x;
    };
    Eight a = load(0), b = load(8), c = load(16), d = load(24);
    Eight x = transform(a + b), y = transform(a - b);
    Eight u = transform(c + d), v = transform(c - d);
    Eight ax = magnitude(x), ay = magnitude(y);
    Eight au = magnitude(u), av = magnitude(v);
    Eight m = reduce(au), n = reduce(av);
    if (r == 4)
        m = n = maximum(m, n);
    auto mask = [&](Eight z) {
        Eight yes = z >= S(cut);
#if PLT_MODE == 5
        return Word(wasm_i16x8_bitmask((v128_t)yes));
#else
        return Word(vaddvq_u16((uint16x8_t)(yes & bits)));
#endif
    };
    Word live = mask(ax + m) | (mask(ay + n) << 8);
    if (live) {
        __builtin_memcpy(work + 0, &x, 16);
        __builtin_memcpy(work + 8, &y, 16);
        __builtin_memcpy(work + 16, &u, 16);
        __builtin_memcpy(work + 24, &v, 16);
        __builtin_memcpy(work + 32, &ax, 16);
        __builtin_memcpy(work + 40, &ay, 16);
        __builtin_memcpy(work + 48, &au, 16);
        __builtin_memcpy(work + 56, &av, 16);
    }
    return live;
}
#endif

// Each lower Walsh index matches one contiguous group of upper indices.
// A strict mask avoids scanning the whole group on a nearly full list.
static inline Word partners([[maybe_unused]] const S *upper, int start, int m, int target) {
    Word group = ((1u << m) - 1) << start;
    if (m == 1 || target <= 0)
        return group;
#if PLT_MODE == 3
    return group &
           _mm256_cmpge_epi16_mask(_mm256_loadu_si256((const __m256i *)upper), _mm256_set1_epi16(target));
#elif PLT_MODE == 5
    V bar = wasm_i16x8_splat(target);
    return group & (wasm_i16x8_bitmask(wasm_i16x8_ge(wasm_v128_load(upper), bar)) |
                    (wasm_i16x8_bitmask(wasm_i16x8_ge(wasm_v128_load(upper + 8), bar)) << 8));
#elif PLT_MODE == 2 || PLT_MODE == 1
    auto t = _mm_set1_epi16(target - 1);
    auto x = _mm_cmpgt_epi16(_mm_loadu_si128((const __m128i *)upper), t);
    auto y = _mm_cmpgt_epi16(_mm_loadu_si128((const __m128i *)(upper + 8)), t);
    return group & Word(_mm_movemask_epi8(_mm_packs_epi16(x, y)));
#elif PLT_MODE == 4
    static constexpr H bits[] = {1, 2, 4, 8, 16, 32, 64, 128};
    auto t = vdupq_n_s16(target);
    auto x = vcgeq_s16(vld1q_s16(upper), t), y = vcgeq_s16(vld1q_s16(upper + 8), t);
    auto weights = vld1q_u16(neon_source(bits));
    return group & (vaddvq_u16(x & weights) | (Word(vaddvq_u16(y & weights) << 8)));
#else
    return group;
#endif
}
__attribute__((noinline)) static void pair_list_wht_single_parent(Heap &h, const L *q, int p, int base, int d,
                                                                  const Ebch32DualBasis &B, S *wht_arena,
                                                                  bool enable_dmin_skip, PltCounters *prof,
                                                                  bool enable_rm25_turbo = false) noexcept {
    if (prof) {
        if (d == 16)
            ++prof->k16_parents;
        else if (d >= 11)
            ++prof->k11_15_parents;
    }
    Word hd = 0u;
    int nm = 0;
    extract_hd_norm32(q, hd, nm);
    bool has_skip_w = false;
    Word skip_w = 0u;
    if (enable_dmin_skip) {
        if (try_exact_dmin_wht_skip(h, p, base, q, d, hd, B, reinterpret_cast<H *>(wht_arena),
                                    enable_rm25_turbo, has_skip_w, skip_w)) {
            if (prof) {
                if (d == 16)
                    ++prof->k16_skipped;
                else if (d >= 11)
                    ++prof->k11_15_skipped;
            }
            return;
        }
    } else if ((h.bound - base) <= 127 && parity32_swar(hd) != 0 && live_mask32(q, h.bound - base) == 0u) {
        return;
    }

    const int eff_d = (d == 16) ? 15 : d;
    const int r = (eff_d > 11) ? (eff_d - 11) : 0;
    const int count = 1 << (eff_d - 6 - r);
    const int m = 1 << r;
    const int n_passes = (d == 16) ? 2 : 1;
    L *q_flip_buf = reinterpret_cast<L *>(wht_arena + 512);

    auto put_wht = [&](int c_tot, Word w_cand) noexcept {
        if (has_skip_w && w_cand == skip_w)
            return;
        h.put(c_tot, w_cand, p);
    };

    for (int pass = 0; pass < n_passes; ++pass) {
        if (base >= h.bound)
            return;
        const Word xor_mask = (pass == 0) ? 0u : B.fam.gen[15];
        const L *q_cur = q;
        if (pass == 1) {
            for (int j = 0; j < 32; ++j) {
                const L vq = q[j];
                q_flip_buf[j] = ((xor_mask >> j) & 1u) ? static_cast<L>(-vq) : vq;
            }
            q_cur = q_flip_buf;
        }
        const int rem_init = ((h.bound - base) < 8192) ? (h.bound - base) : 8192;
        Word vmask = coset_viable_mask32(q_cur, count, r, nm - 2 * rem_init + 1, B, wht_arena);

        for (; vmask != 0u; vmask &= (vmask - 1u)) {
            const int coset = first_set32(vmask);
            if (base >= h.bound)
                return;
            const int rem0 = ((h.bound - base) < 8192) ? (h.bound - base) : 8192;
            const int cut0 = nm - 2 * rem0 + 1;
            const Word off = B.offset32[coset];
            Word live_u = 0u;

#if PLT_MODE == 3
            live_u = wht_u32_avx512(q_cur, off, r, cut0, wht_arena);
            if (live_u == 0u)
                continue;
#elif PLT_MODE == 4 || PLT_MODE == 5
            live_u = wht_u32_pair(q_cur, off, r, cut0, wht_arena);
#else
            {
                for (int half = 0; half < 32; half += 16) {
                    S *a = wht_arena + half;
                    const Word h_off = off >> half;
                    for (int k = 0; k < 16; ++k) {
                        const S v = static_cast<S>(q_cur[half + k]);
                        a[k] = ((h_off >> k) & 1u) ? static_cast<S>(-v) : v;
                    }
                    fwht16_s16_inplace(a);
                    for (int k = 0; k < 16; ++k) {
                        wht_arena[32 + half + k] = (a[k] < 0) ? static_cast<S>(-a[k]) : a[k];
                    }
                }
                for (int g0 = 0; g0 < 16; g0 += m) {
                    S mg = 0;
                    for (int sub = 0; sub < m; ++sub) {
                        if (wht_arena[48 + g0 + sub] > mg)
                            mg = wht_arena[48 + g0 + sub];
                    }
                    for (int sub = 0; sub < m; ++sub) {
                        if (static_cast<int>(wht_arena[32 + g0 + sub]) + static_cast<int>(mg) >= cut0) {
                            live_u |= (1u << (g0 + sub));
                        }
                    }
                }
                if (live_u == 0u)
                    continue;
            }
#endif

            for (; live_u != 0u; live_u &= (live_u - 1u)) {
                if (base >= h.bound)
                    break;
                const int u = first_set32(live_u);
                const int g0 = u & -m;
                const int x = wht_arena[u];
                const int ax = wht_arena[32 + u];
                const int rem = (h.bound - base) < 8192 ? h.bound - base : 8192;
                Word possible = partners(wht_arena + 48, g0, m, nm - ax - 2 * rem + 1);
                for (; possible; possible &= possible - 1) {
                    const int v = first_set32(possible);
                    const int ay = wht_arena[48 + v];
                    const int c = (nm - ax - ay) >> 1;
                    if (base + c >= h.bound)
                        continue;
                    const int y = wht_arena[16 + v];
                    Word w = xor_mask ^ off ^ B.linear[u] ^ (B.linear[v] << 16u);
                    w ^= (x < 0 ? 0x0000FFFFu : 0u) ^ (y < 0 ? 0xFFFF0000u : 0u);
                    put_wht(base + c, w);
                    if (base + c + ax < h.bound)
                        put_wht(base + c + ax, w ^ 0x0000FFFFu);
                    if (base + c + ay < h.bound)
                        put_wht(base + c + ay, w ^ 0xFFFF0000u);
                    if (base + c + ax + ay < h.bound)
                        put_wht(base + c + ax + ay, ~w);
                }
            }
        }
    }
}

// ============================================================================
// Direct Zero-GE Algebraic Decoders for d = 30, 29, 28, 27, 26
// ============================================================================

// 1) d = 30: [32, 30, 2] == SPC(16) x SPC(16) over disjoint 16-bit halves (d30_maskA, ~d30_maskA).
__attribute__((noinline)) PLT_SCALAR_AVX2 static void
leaf_d30_dual_spc(Heap &h, int p, int base, const L *q, Word hd, const SubcodeFamily &fam, U *aux_scratch,
                  PltCounters *prof, bool zero_emitted = false, const H *pre_ord = nullptr) noexcept {
    if (prof) {
        ++prof->k26_30_parents;
        ++prof->k26_30_zero_ge;
    }
    int rem = h.bound - base;
    if (rem <= 0)
        return;

    const Word mA = fam.d30_maskA;
    const Word mB = ~mA;
    const int pA = parity32_swar(hd & mA);
    const int pB = parity32_swar(hd & mB);

    if (pA == 0 && pB == 0) {
        if (!zero_emitted)
            h.put(base, hd, p);
        rem = h.bound - base;
        if (rem <= 0)
            return;
        if (rem <= 127 && live_mask32(q, (rem + 1) >> 1) == 0u)
            return;
    }

    H *ord32 = reinterpret_cast<H *>(aux_scratch);
    H *ordA = reinterpret_cast<H *>(aux_scratch + 64);
    H *ordB = reinterpret_cast<H *>(aux_scratch + 96);
    W *halfA = reinterpret_cast<W *>(aux_scratch + 128);
    W *halfB = reinterpret_cast<W *>(aux_scratch + 640);

    if (pre_ord != nullptr) {
        std::memmove(ord32, pre_ord, 32u * sizeof(H));
    } else {
        sort_abs_keys32(q, ord32);
    }
    int nA_k = 0, nB_k = 0;
    for (int i = 0; i < 32; ++i) {
        const H kv = ord32[i];
        if ((mA >> (kv & 31u)) & 1u)
            ordA[nA_k++] = kv;
        else
            ordB[nB_k++] = kv;
    }
    PLT_CHECK(nA_k == 16 && nB_k == 16);

    const int wA0 = static_cast<int>(ordA[0] >> 5u);
    const int wA1 = static_cast<int>(ordA[1] >> 5u);
    const int wB0 = static_cast<int>(ordB[0] >> 5u);
    const int wB1 = static_cast<int>(ordB[1] >> 5u);

    const int cML_A = pA ? wA0 : 0;
    const int cML_B = pB ? wB0 : 0;
    const Word wML_A = (hd & mA) ^ (pA ? (1u << (ordA[0] & 31u)) : 0u);
    const Word wML_B = (hd & mB) ^ (pB ? (1u << (ordB[0] & 31u)) : 0u);

    if (pA != 0 || pB != 0) {
        if (base + cML_A + cML_B < h.bound) {
            h.put(base + cML_A + cML_B, wML_A | wML_B, p);
        }
    }

    rem = h.bound - base;
    const int nextA = pA ? wA1 : (wA0 + wA1);
    const int nextB = pB ? wB1 : (wB0 + wB1);
    const int second_best = ((nextA + cML_B) < (cML_A + nextB)) ? (nextA + cML_B) : (cML_A + nextB);
    if (second_best >= rem)
        return;

    auto enum_spc16 = [](const H *key, Word hd_h, int p_h, int lim, W *out_arr) noexcept -> int {
        if (lim <= 0)
            return 0;
        const Word pivot = 1u << (key[0] & 31u);
        const int weight = static_cast<int>(key[0] >> 5u);
        const bool odd0 = (p_h != 0);
        Word cur_hd = odd0 ? (hd_h ^ pivot) : hd_h;
        const int c0 = odd0 ? weight : 0;
        if (c0 >= lim)
            return 0;

        int cnt = 0;
        int cur_lim = lim;
        auto push_hw = [&](int hc, Word hw) noexcept {
            if (hc >= cur_lim)
                return;
            const W kv = (static_cast<W>(static_cast<uint32_t>(hc)) << 32u) | static_cast<W>(hw);
            if (cnt < 64) {
                out_arr[cnt++] = kv;
                if (cnt == 64) {
                    W mx = out_arr[0];
                    for (int t = 1; t < 64; ++t)
                        if (out_arr[t] > mx)
                            mx = out_arr[t];
                    const int mc = static_cast<int>(mx >> 32u);
                    if (mc < cur_lim)
                        cur_lim = mc;
                }
            } else {
                int mi = 0;
                W mx = out_arr[0];
                for (int t = 1; t < 64; ++t) {
                    if (out_arr[t] > mx) {
                        mx = out_arr[t];
                        mi = t;
                    }
                }
                if (kv < mx) {
                    out_arr[mi] = kv;
                    W mx2 = out_arr[0];
                    for (int t = 1; t < 64; ++t)
                        if (out_arr[t] > mx2)
                            mx2 = out_arr[t];
                    const int mc = static_cast<int>(mx2 >> 32u);
                    if (mc < cur_lim)
                        cur_lim = mc;
                }
            }
        };

        push_hw(c0, cur_hd);
        int max_end = 16;
        while (max_end > 1 && static_cast<int>(key[max_end - 1] >> 5u) >= cur_lim)
            --max_end;

        Word active = 0u;
        int i = 1, end = max_end, c = 0;
        bool odd = odd0;
        for (;;) {
            if (i < end && c + static_cast<int>(key[i] >> 5u) < cur_lim) {
                const int b = c + static_cast<int>(key[i] >> 5u);
                const Word w = cur_hd ^ pivot ^ (1u << (key[i] & 31u));
                push_hw(b + (odd ? 0 : weight), w);
                if (i > 1 && b + static_cast<int>(key[1] >> 5u) < cur_lim) {
                    active |= (1u << i);
                    end = i;
                    i = 1;
                    c = b;
                    cur_hd = w;
                    odd = !odd;
                } else {
                    ++i;
                }
            } else if (active != 0u) {
                i = first_set32(active);
                active &= (active - 1u);
                cur_hd ^= pivot ^ (1u << (key[i] & 31u));
                odd = !odd;
                c -= static_cast<int>(key[i] >> 5u);
                ++i;
                end = (active != 0u) ? first_set32(active) : max_end;
            } else {
                break;
            }
        }
        for (int a = 1; a < cnt; ++a) {
            const W v = out_arr[a];
            int j = a;
            while (j > 0 && v < out_arr[j - 1]) {
                out_arr[j] = out_arr[j - 1];
                --j;
            }
            out_arr[j] = v;
        }
        return cnt;
    };

    const int nA = enum_spc16(ordA, hd & mA, pA, rem - cML_B, halfA);
    const int nB = enum_spc16(ordB, hd & mB, pB, rem - cML_A, halfB);
    for (int ia = 0; ia < nA; ++ia) {
        const int ca = static_cast<int>(halfA[ia] >> 32u);
        if (base + ca + cML_B >= h.bound)
            break;
        const Word wa = static_cast<Word>(halfA[ia] & 0xFFFFFFFFULL);
        for (int ib = 0; ib < nB; ++ib) {
            const Word wb = static_cast<Word>(halfB[ib] & 0xFFFFFFFFULL);
            if (wa == wML_A && wb == wML_B)
                continue;
            const int cb = static_cast<int>(halfB[ib] >> 32u);
            if (base + ca + cb >= h.bound)
                break;
            h.put(base + ca + cb, wa | wb, p);
        }
    }
}

// 2) d = 29: [32, 29, 2] == 4 disjoint 8-bit quadrants with [4, 1, 4] bucket parity.
__attribute__((noinline)) PLT_SCALAR_AVX2 static bool
try_fast_d29_rep4(Heap &h, int p, int base, const L *q, Word hd, const SubcodeFamily &fam, Word &skip_w0,
                  Word &skip_w1, bool &has_skip2, PltCounters *prof, bool zero_emitted = false) noexcept {
    has_skip2 = false;
    if (base >= h.bound) {
        if (prof)
            ++prof->k26_30_zero_ge;
        return true;
    }

    int c_opt0 = 0, c_opt1 = 0;
    Word w_opt0 = hd, w_opt1 = hd;
    int min_d0 = 100000, min_d1 = 100000;

    for (int u = 0; u < 4; ++u) {
        const int pu = parity32_swar(hd & fam.d29_bmask[u]);
        const uint8_t *bidx = fam.d29_bidx + (u * 8);
        H k1 = 0xFFFFu, k2 = 0xFFFFu;
        for (int s = 0; s < 8; ++s) {
            const int j = bidx[s];
            const int a = (q[j] < 0) ? -static_cast<int>(q[j]) : static_cast<int>(q[j]);
            const H kv = static_cast<H>((a << 5) | j);
            if (kv < k1) {
                k2 = k1;
                k1 = kv;
            } else if (kv < k2) {
                k2 = kv;
            }
        }
        const int c1 = static_cast<int>(k1 >> 5u);
        const int j1 = static_cast<int>(k1 & 31u);
        const int c2 = static_cast<int>(k2 >> 5u);

        if (pu != 0) {
            c_opt0 += c1;
            w_opt0 ^= (1u << j1);
            const int d0 = c2 - c1;
            if (d0 < min_d0)
                min_d0 = d0;
            const int d1 = c1 + c2;
            if (d1 < min_d1)
                min_d1 = d1;
        } else {
            const int d0 = c1 + c2;
            if (d0 < min_d0)
                min_d0 = d0;
            c_opt1 += c1;
            w_opt1 ^= (1u << j1);
            const int d1 = c2 - c1;
            if (d1 < min_d1)
                min_d1 = d1;
        }
    }

    auto emit_opt = [&](int co, Word wo) noexcept {
        if (zero_emitted && wo == hd)
            return;
        if (base + co < h.bound)
            h.put(base + co, wo, p);
    };
    if (c_opt0 <= c_opt1) {
        emit_opt(c_opt0, w_opt0);
        emit_opt(c_opt1, w_opt1);
    } else {
        emit_opt(c_opt1, w_opt1);
        emit_opt(c_opt0, w_opt0);
    }

    const int next0 = c_opt0 + min_d0;
    const int next1 = c_opt1 + min_d1;
    const int third_best = (next0 < next1) ? next0 : next1;
    if (base + third_best >= h.bound) {
        if (prof)
            ++prof->k26_30_zero_ge;
        return true;
    }

    skip_w0 = w_opt0;
    skip_w1 = w_opt1;
    has_skip2 = true;
    return false;
}

// 3) d = 28: [32, 28, 2] == 8 disjoint 4-bit buckets with eHamming(8, 4, 4) bucket parity (16 patterns)!
//    100% lossless zero-GE resolver when 2-bucket intra-bucket lower bound >= h.bound - base!
__attribute__((noinline)) static bool try_fast_d28_eham8(Heap &h, int p, int base, const L *q, Word hd,
                                                         const SubcodeFamily &fam, const Ebch32DualBasis &B,
                                                         U *aux_scratch, PltCounters *prof,
                                                         bool zero_emitted) noexcept {
    int rem = h.bound - base;
    if (rem <= 0) {
        if (prof)
            ++prof->k26_30_zero_ge;
        return true;
    }
    const unsigned syn4 = static_cast<unsigned>(fam.invert(hd) >> 28u) & 15u;
    const uint8_t chg_base =
        (syn4 == 0u) ? 0u
                     : static_cast<uint8_t>(((syn4 & 8u) != 0u) ? (1u << (syn4 & 7u)) : (1u | (1u << syn4)));

    // Store bucket minima in aux_scratch[1152..1279] (outside Search32Arena's order[32] at 256..319!):
    H *bk1 = reinterpret_cast<H *>(aux_scratch + 1792); // 16 B
    H *bk2 = reinterpret_cast<H *>(aux_scratch + 1808); // 16 B
    H *bk3 = reinterpret_cast<H *>(aux_scratch + 1824); // 16 B
    for (int g = 0; g < 8; ++g) {
        const uint8_t *bi = fam.d28_bidx + 4 * g;
        H a0 = 0xFFFFu, a1 = 0xFFFFu, a2 = 0xFFFFu;
        for (int s = 0; s < 4; ++s) {
            const int j = bi[s];
            const int mag = (q[j] < 0) ? -static_cast<int>(q[j]) : static_cast<int>(q[j]);
            const H kv = static_cast<H>((mag << 5) | j);
            if (kv < a0) {
                a2 = a1;
                a1 = a0;
                a0 = kv;
            } else if (kv < a1) {
                a2 = a1;
                a1 = kv;
            } else if (kv < a2) {
                a2 = kv;
            }
        }
        bk1[g] = a0;
        bk2[g] = a1;
        bk3[g] = a2;
    }

    // First verify whether the global unemitted lower bound (after emitting best + 1-bucket delta for all 16 chg)
    // is guaranteed >= h.bound - base; if NOT guaranteed, return false BEFORE emitting anything (0 duplicate risk!).

    int unemitted_lb = INT_MAX;
    for (int idx = 0; idx < 16; ++idx) {
        const uint8_t chg = static_cast<uint8_t>(chg_base ^ B.eham8_words[idx]);
        int c_chg = 0;
        int d_min1 = 100000, d_min2 = 100000;
        int third_in_bucket = 100000;
        for (int g = 0; g < 8; ++g) {
            const int c1 = static_cast<int>(bk1[g] >> 5u);
            const int c2 = static_cast<int>(bk2[g] >> 5u);
            const int c3 = static_cast<int>(bk3[g] >> 5u);
            int dg = 0, tg = 0;
            if ((chg >> g) & 1u) {
                c_chg += c1;
                dg = c2 - c1; // 1-flip j2 instead of j1
                tg = c3 - c1; // 1-flip j3 (or 3-flip j1+j2+j3 costs c2+c3 >= c3-c1)
            } else {
                dg = c1 + c2; // 2-flip {j1, j2}
                tg = c1 + c3; // 2-flip {j1, j3}
            }
            if (dg < d_min1) {
                d_min2 = d_min1;
                d_min1 = dg;
            } else if (dg < d_min2) {
                d_min2 = dg;
            }
            if (tg < third_in_bucket)
                third_in_bucket = tg;
        }
        const int best_unemit_idx =
            c_chg + ((d_min1 + d_min2 < third_in_bucket) ? (d_min1 + d_min2) : third_in_bucket);
        if (best_unemit_idx < unemitted_lb)
            unemitted_lb = best_unemit_idx;
    }

    if (base + unemitted_lb < h.bound) {
        return false; // Fall through to 1-vpermw r=4 Search32 cleanly with 0 prior emissions!
    }

    // 100% mathematically guaranteed that EVERY codeword with cost < h.bound is either a chg base codeword
    // or a single-bucket delta (j2 for chg_g==1, {j1,j2} for chg_g==0)! Emit them all with 0 GE!
    for (int idx = 0; idx < 16; ++idx) {
        const uint8_t chg = static_cast<uint8_t>(chg_base ^ B.eham8_words[idx]);
        int c_chg = 0;
        Word w_chg = hd;
        for (int g = 0; g < 8; ++g) {
            if ((chg >> g) & 1u) {
                c_chg += static_cast<int>(bk1[g] >> 5u);
                w_chg ^= (1u << (bk1[g] & 31u));
            }
        }
        if (base + c_chg >= h.bound)
            continue;
        if (!(zero_emitted && w_chg == hd)) {
            h.put(base + c_chg, w_chg, p);
        }
        const int lim = h.bound - (base + c_chg);
        if (lim <= 0)
            continue;
        for (int g = 0; g < 8; ++g) {
            const int c1 = static_cast<int>(bk1[g] >> 5u);
            const int c2 = static_cast<int>(bk2[g] >> 5u);
            if ((chg >> g) & 1u) {
                if (c2 - c1 < lim) {
                    h.put(base + c_chg + c2 - c1, w_chg ^ (1u << (bk1[g] & 31u)) ^ (1u << (bk2[g] & 31u)), p);
                }
            } else {
                if (c1 + c2 < lim) {
                    h.put(base + c_chg + c1 + c2, w_chg ^ (1u << (bk1[g] & 31u)) ^ (1u << (bk2[g] & 31u)), p);
                }
            }
        }
    }
    if (prof)
        ++prof->k26_30_zero_ge;
    return true;
}

// 4) d = 27: [32, 27, 2] == 16 disjoint 2-bit pairs with eHamming(16, 11, 4) pair parity!
//    100% lossless zero-GE resolver on all parents where higher-weight lower bound >= h.bound - base!
__attribute__((noinline)) static bool try_fast_d27_eham16(Heap &h, int p, int base, const L *q, Word hd,
                                                          const SubcodeFamily &fam, U *aux_scratch,
                                                          PltCounters *prof, bool zero_emitted) noexcept {
    int rem = h.bound - base;
    if (rem <= 0) {
        if (prof)
            ++prof->k26_30_zero_ge;
        return true;
    }
    const unsigned syn5 = static_cast<unsigned>(fam.invert(hd) >> 27u) & 31u;
    const unsigned p_s = syn5 >> 4u;
    const unsigned d_4 = syn5 & 15u;

    H *pk1 = reinterpret_cast<H *>(aux_scratch + 1792); // 32 B
    H *pk2 = reinterpret_cast<H *>(aux_scratch + 1824); // 32 B
    H *sc1 = reinterpret_cast<H *>(aux_scratch + 1856); // 32 B
    int psum_min1 = 100000, psum_min2 = 100000;
    for (int g = 0; g < 16; ++g) {
        const int j0 = fam.d27_pidx[2 * g + 0];
        const int j1 = fam.d27_pidx[2 * g + 1];
        const int m0 = (q[j0] < 0) ? -static_cast<int>(q[j0]) : static_cast<int>(q[j0]);
        const int m1 = (q[j1] < 0) ? -static_cast<int>(q[j1]) : static_cast<int>(q[j1]);
        const H k0 = static_cast<H>((m0 << 5) | j0);
        const H k1 = static_cast<H>((m1 << 5) | j1);
        if (k0 <= k1) {
            pk1[g] = k0;
            pk2[g] = k1;
        } else {
            pk1[g] = k1;
            pk2[g] = k0;
        }
        sc1[g] = static_cast<H>(((pk1[g] >> 5u) << 4u) | static_cast<unsigned>(g));
        const int ps = m0 + m1;
        if (ps < psum_min1) {
            psum_min2 = psum_min1;
            psum_min1 = ps;
        } else if (ps < psum_min2) {
            psum_min2 = ps;
        }
    }
    sort_u16_deterministic(sc1, 16);

    if (syn5 == 0u) {
        // Unemitted after hd + single-pair 2-flips: either 2 intra-pair 2-flips (psum_min1 + psum_min2)
        // or a weight-4 eHamming16 chg (sum of 4 smallest pk1)!
        const int lb4 = static_cast<int>(sc1[0] >> 4u) + static_cast<int>(sc1[1] >> 4u) +
                        static_cast<int>(sc1[2] >> 4u) + static_cast<int>(sc1[3] >> 4u);
        const int unemit_lb = (psum_min1 + psum_min2 < lb4) ? (psum_min1 + psum_min2) : lb4;
        if (base + unemit_lb < h.bound)
            return false;
        if (!zero_emitted)
            h.put(base, hd, p);
        for (int g = 0; g < 16; ++g) {
            const int ps = static_cast<int>(pk1[g] >> 5u) + static_cast<int>(pk2[g] >> 5u);
            if (base + ps < h.bound) {
                h.put(base + ps, hd ^ (1u << (pk1[g] & 31u)) ^ (1u << (pk2[g] & 31u)), p);
            }
        }
        if (prof)
            ++prof->k26_30_zero_ge;
        return true;
    }

    if (p_s == 1u) {
        // Unique 1-pair chg is pair g0 = d_4!
        const int g0 = static_cast<int>(d_4);
        const int c1_0 = static_cast<int>(pk1[g0] >> 5u);
        const int c2_0 = static_cast<int>(pk2[g0] >> 5u);
        // Unemitted after 1-flips (j1[g0], j2[g0]) + (1-flip in g0 + 1 intra-pair 2-flip in g != g0):
        // Either (1-flip in g0 + 2 intra-pair 2-flips) >= c1_0 + psum_min1 + psum_min2,
        // OR a weight-3 eHamming16 chg disjoint from g0 (sum of 3 smallest pk1[g != g0])!
        int lb3 = 0, taken = 0;
        for (int i = 0; i < 16 && taken < 3; ++i) {
            if (static_cast<int>(sc1[i] & 15u) == g0)
                continue;
            lb3 += static_cast<int>(sc1[i] >> 4u);
            ++taken;
        }
        const int lb_2p = c1_0 + psum_min1 + psum_min2;
        const int unemit_lb = (lb3 < lb_2p) ? lb3 : lb_2p;
        if (base + unemit_lb < h.bound)
            return false;

        if (base + c1_0 < h.bound)
            h.put(base + c1_0, hd ^ (1u << (pk1[g0] & 31u)), p);
        if (base + c2_0 < h.bound)
            h.put(base + c2_0, hd ^ (1u << (pk2[g0] & 31u)), p);
        for (int g = 0; g < 16; ++g) {
            if (g == g0)
                continue;
            const int ps = static_cast<int>(pk1[g] >> 5u) + static_cast<int>(pk2[g] >> 5u);
            const Word pair_m = (1u << (pk1[g] & 31u)) ^ (1u << (pk2[g] & 31u));
            if (base + c1_0 + ps < h.bound)
                h.put(base + c1_0 + ps, hd ^ (1u << (pk1[g0] & 31u)) ^ pair_m, p);
            if (base + c2_0 + ps < h.bound)
                h.put(base + c2_0 + ps, hd ^ (1u << (pk2[g0] & 31u)) ^ pair_m, p);
        }
        if (prof)
            ++prof->k26_30_zero_ge;
        return true;
    }

    // p_s == 0 && d_4 != 0: 8 disjoint pair-of-pairs {g, g ^ d_4}!
    int min_chg2 = 100000;
    for (unsigned g = 0u; g < 16u; ++g) {
        const unsigned hg = g ^ d_4;
        if (g > hg)
            continue;
        const int c2p = static_cast<int>(pk1[g] >> 5u) + static_cast<int>(pk1[hg] >> 5u);
        if (c2p < min_chg2)
            min_chg2 = c2p;
    }
    const int lb4 = static_cast<int>(sc1[0] >> 4u) + static_cast<int>(sc1[1] >> 4u) +
                    static_cast<int>(sc1[2] >> 4u) + static_cast<int>(sc1[3] >> 4u);
    const int lb_2p_plus_pair = min_chg2 + psum_min1;
    const int unemit_lb = (lb4 < lb_2p_plus_pair) ? lb4 : lb_2p_plus_pair;
    if (base + unemit_lb < h.bound)
        return false;

    for (unsigned g = 0u; g < 16u; ++g) {
        const unsigned hg = g ^ d_4;
        if (g > hg)
            continue;
        const H a0 = pk1[g], a1 = pk2[g];
        const H b0 = pk1[hg], b1 = pk2[hg];
        const int ca0 = static_cast<int>(a0 >> 5u), cb0 = static_cast<int>(b0 >> 5u);
        if (base + ca0 + cb0 >= h.bound)
            continue;
        h.put(base + ca0 + cb0, hd ^ (1u << (a0 & 31u)) ^ (1u << (b0 & 31u)), p);
        const int ca1 = static_cast<int>(a1 >> 5u), cb1 = static_cast<int>(b1 >> 5u);
        if (base + ca1 + cb0 < h.bound)
            h.put(base + ca1 + cb0, hd ^ (1u << (a1 & 31u)) ^ (1u << (b0 & 31u)), p);
        if (base + ca0 + cb1 < h.bound)
            h.put(base + ca0 + cb1, hd ^ (1u << (a0 & 31u)) ^ (1u << (b1 & 31u)), p);
        if (base + ca1 + cb1 < h.bound)
            h.put(base + ca1 + cb1, hd ^ (1u << (a1 & 31u)) ^ (1u << (b1 & 31u)), p);
    }
    if (prof)
        ++prof->k26_30_zero_ge;
    return true;
}

// 5) d = 26: [32, 26, 4] Extended Hamming direct syndrome-to-coordinate bijection (0 GE):
__attribute__((noinline)) PLT_SCALAR_AVX2 static void
leaf_d26_hamming(Heap &h, int p, int base, const L *q, Word hd, int max_wt, const Ebch32DualBasis &B,
                 U *aux_scratch, PltCounters *prof, bool zero_emitted = false,
                 const H *pre_ord = nullptr) noexcept {
    if (prof) {
        ++prof->k26_30_parents;
        ++prof->k26_30_zero_ge;
    }
    int rem = h.bound - base;
    if (rem <= 0)
        return;

    const uint8_t syn = static_cast<uint8_t>(B.fam.invert(hd) >> 26u);
    const uint8_t j0_raw = B.ham26_pos[syn];

    if (syn == 0u) {
        if (!zero_emitted)
            h.put(base, hd, p);
        rem = h.bound - base;
        if (rem <= 0 || max_wt < 4)
            return;
        if (rem <= 127 && (live_mask32(q, (rem + 3) >> 2) == 0u || bitweight32_swar(live_mask32(q, rem)) < 4))
            return;
    } else if (j0_raw != 0xFFu) {
        const int j0 = static_cast<int>(j0_raw);
        const int a0 = (q[j0] < 0) ? -static_cast<int>(q[j0]) : static_cast<int>(q[j0]);
        if (base + a0 < h.bound)
            h.put(base + a0, hd ^ (1u << j0), p);
        rem = h.bound - base;
        if (rem <= 0 || max_wt < 3)
            return;
        if (rem <= 127 &&
            (live_mask32(q, (rem + 2) / 3) == 0u || bitweight32_swar(live_mask32(q, rem) & ~(1u << j0)) < 3))
            return;
    } else {
        if (rem <= 127) {
            const Word m_half = live_mask32(q, (rem + 1) >> 1);
            for (Word m = m_half; m != 0u; m &= (m - 1u)) {
                const int j = first_set32(m);
                const int k = static_cast<int>(B.ham26_pos[syn ^ B.ham26_col[j]]);
                if (((m_half >> k) & 1u) && k < j)
                    continue;
                const int cj = (q[j] < 0) ? -static_cast<int>(q[j]) : static_cast<int>(q[j]);
                const int ck = (q[k] < 0) ? -static_cast<int>(q[k]) : static_cast<int>(q[k]);
                if (base + cj + ck < h.bound)
                    h.put(base + cj + ck, hd ^ (1u << j) ^ (1u << k), p);
            }
        } else {
            for (int j = 0; j < 32; ++j) {
                const int k = static_cast<int>(B.ham26_pos[syn ^ B.ham26_col[j]]);
                if (k < j)
                    continue;
                const int cj = (q[j] < 0) ? -static_cast<int>(q[j]) : static_cast<int>(q[j]);
                const int ck = (q[k] < 0) ? -static_cast<int>(q[k]) : static_cast<int>(q[k]);
                if (base + cj + ck < h.bound)
                    h.put(base + cj + ck, hd ^ (1u << j) ^ (1u << k), p);
            }
        }
        rem = h.bound - base;
        if (rem <= 0 || max_wt < 4)
            return;
        if (rem <= 127 && (live_mask32(q, (rem + 3) >> 2) == 0u || bitweight32_swar(live_mask32(q, rem)) < 4))
            return;
    }

    H *ord = reinterpret_cast<H *>(aux_scratch);
    uint8_t *prank = aux_scratch + 64;
    if (pre_ord != nullptr) {
        std::memmove(ord, pre_ord, 32u * sizeof(H));
    } else {
        sort_abs_keys32(q, ord);
    }
    rem = h.bound - base;
    std::memset(prank, 0xFF, 32u);
    int m = 0;
    for (int i = 0; i < 32; ++i) {
        if (static_cast<int>(ord[i] >> 5u) >= rem)
            break;
        prank[ord[i] & 31u] = static_cast<uint8_t>(i);
        ++m;
    }

    if (j0_raw == 0xFFu) {
        for (int a = 0; a + 3 < m; ++a) {
            const int ca = static_cast<int>(ord[a] >> 5u);
            if (ca + static_cast<int>(ord[a + 1] >> 5u) + static_cast<int>(ord[a + 2] >> 5u) +
                    static_cast<int>(ord[a + 3] >> 5u) >=
                (h.bound - base))
                break;
            const int ja = static_cast<int>(ord[a] & 31u);
            const uint8_t sa = syn ^ B.ham26_col[ja];
            for (int b = a + 1; b + 2 < m; ++b) {
                const int cab = ca + static_cast<int>(ord[b] >> 5u);
                if (cab + static_cast<int>(ord[b + 1] >> 5u) + static_cast<int>(ord[b + 2] >> 5u) >=
                    (h.bound - base))
                    break;
                const int jb = static_cast<int>(ord[b] & 31u);
                const uint8_t sab = sa ^ B.ham26_col[jb];
                if (sab == 0u)
                    continue;
                for (int c = b + 1; c + 1 < m; ++c) {
                    const int cc = static_cast<int>(ord[c] >> 5u);
                    if (cab + 2 * cc >= (h.bound - base))
                        break;
                    const int jc = static_cast<int>(ord[c] & 31u);
                    const uint8_t k = B.ham26_pos[sab ^ B.ham26_col[jc]];
                    PLT_CHECK(k < 32u);
                    const uint8_t rk = prank[k];
                    if (rk != 0xFFu && static_cast<int>(rk) > c) {
                        const int tot = base + cab + cc + static_cast<int>(ord[rk] >> 5u);
                        if (tot < h.bound)
                            h.put(tot, hd ^ (1u << ja) ^ (1u << jb) ^ (1u << jc) ^ (1u << k), p);
                    }
                }
            }
        }
    } else {
        const int j0 = static_cast<int>(j0_raw);
        for (int a = 0; a + 2 < m; ++a) {
            const int ca = static_cast<int>(ord[a] >> 5u);
            if (ca + static_cast<int>(ord[a + 1] >> 5u) + static_cast<int>(ord[a + 2] >> 5u) >=
                (h.bound - base))
                break;
            const int ja = static_cast<int>(ord[a] & 31u);
            if (ja == j0)
                continue;
            const uint8_t sa = syn ^ B.ham26_col[ja];
            for (int b = a + 1; b + 1 < m; ++b) {
                const int cb = static_cast<int>(ord[b] >> 5u);
                if (ca + 2 * cb >= (h.bound - base))
                    break;
                const int jb = static_cast<int>(ord[b] & 31u);
                if (jb == j0)
                    continue;
                const uint8_t k = B.ham26_pos[sa ^ B.ham26_col[jb]];
                PLT_CHECK(k < 32u);
                const uint8_t rk = prank[k];
                if (rk != 0xFFu && static_cast<int>(rk) > b && static_cast<int>(k) != j0) {
                    const int tot = base + ca + cb + static_cast<int>(ord[rk] >> 5u);
                    if (tot < h.bound)
                        h.put(tot, hd ^ (1u << ja) ^ (1u << jb) ^ (1u << k), p);
                }
            }
        }
        if (max_wt >= 5 && m >= 5) {
            const int a0 = (q[j0] < 0) ? -static_cast<int>(q[j0]) : static_cast<int>(q[j0]);
            const Word hd1 = hd ^ (1u << j0);
            for (int a = 0; a + 3 < m; ++a) {
                const int ca = a0 + static_cast<int>(ord[a] >> 5u);
                if (ca + static_cast<int>(ord[a + 1] >> 5u) + static_cast<int>(ord[a + 2] >> 5u) +
                        static_cast<int>(ord[a + 3] >> 5u) >=
                    (h.bound - base))
                    break;
                const int ja = static_cast<int>(ord[a] & 31u);
                if (ja == j0)
                    continue;
                const uint8_t sa = B.ham26_col[ja];
                for (int b = a + 1; b + 2 < m; ++b) {
                    const int cab = ca + static_cast<int>(ord[b] >> 5u);
                    if (cab + static_cast<int>(ord[b + 1] >> 5u) + static_cast<int>(ord[b + 2] >> 5u) >=
                        (h.bound - base))
                        break;
                    const int jb = static_cast<int>(ord[b] & 31u);
                    if (jb == j0)
                        continue;
                    const uint8_t sab = sa ^ B.ham26_col[jb];
                    for (int c = b + 1; c + 1 < m; ++c) {
                        const int cc = static_cast<int>(ord[c] >> 5u);
                        if (cab + 2 * cc >= (h.bound - base))
                            break;
                        const int jc = static_cast<int>(ord[c] & 31u);
                        if (jc == j0)
                            continue;
                        const uint8_t k = B.ham26_pos[sab ^ B.ham26_col[jc]];
                        PLT_CHECK(k < 32u);
                        const uint8_t rk = prank[k];
                        if (rk != 0xFFu && static_cast<int>(rk) > c && static_cast<int>(k) != j0) {
                            const int tot = base + cab + cc + static_cast<int>(ord[rk] >> 5u);
                            if (tot < h.bound)
                                h.put(tot, hd1 ^ (1u << ja) ^ (1u << jb) ^ (1u << jc) ^ (1u << k), p);
                        }
                    }
                }
            }
        }
    }
}

// ============================================================================

// Exact Distance Certifier & No-GE t<=3/4 Resolver + 1/2/3-vpermw r-Specialized OSD!
// ============================================================================

struct alignas(64) Search32Arena {
    alignas(64) H col[32];
    alignas(64) H label[32];
    alignas(64) uint32_t col32[32];
    alignas(64) uint32_t label32[32];
    alignas(64) H order[32];
    alignas(64) int16_t perm_tbl[4][32];
    alignas(64) uint16_t c5[4][32];
    uint16_t wt20[20];
    alignas(32) uint8_t t_lo[5][32];
    alignas(32) uint8_t t_hi[5][32];
    alignas(32) uint8_t cnib[5][32];
    alignas(64) uint16_t mag16[32];
    alignas(64) uint16_t cost_arr[32];
    const L *q;
    Word info;

    __attribute__((noinline)) void prepare(const SubcodeFamily &fam, int d, bool order_ready) noexcept {
        info = ~0u;
        const int shift = d - 16;
        int r = 32 - d;

#if PLT_MODE == 3
        if (!order_ready) {
            _mm512_store_si512(order, order32_avx512(q));
        }

        __m512i x = _mm512_srl_epi16(_mm512_loadu_si512(fam.inv_hi), _mm_cvtsi32_si128(shift));
        __m512i lab = _mm512_setzero_si512();
        unsigned avail = (r >= 16) ? 0xFFFFu : ((1u << r) - 1u);
        for (int i = 0; r > 0 && i < 32; ++i) {
            const int j = order[i] & 31;
            const __m512i vj = _mm512_permutexvar_epi16(_mm512_set1_epi16(static_cast<short>(j)), x);
            const unsigned v = static_cast<unsigned>(_mm_cvtsi128_si32(_mm512_castsi512_si128(vj))) & 0xFFFFu;
            const unsigned t = v & avail;
            if (!t)
                continue;
            const unsigned u = t & (~t + 1u);
            avail ^= u;
            info ^= (1u << j);
            const __m512i vu = _mm512_set1_epi16(static_cast<short>(u));
            lab = _mm512_mask_mov_epi16(lab, static_cast<__mmask32>(1u << j), vu);
            x = _mm512_mask_mov_epi16(x, _mm512_test_epi16_mask(x, vu),
                                      _mm512_xor_si512(x, _mm512_set1_epi16(static_cast<short>(v ^ u))));
            --r;
        }
        _mm512_store_si512(col, x);
        _mm512_store_si512(label, lab);
#else
        if (!order_ready)
            sort_abs_keys32(q, order);
        unsigned avail = (r >= 16) ? 0xFFFFu : ((1u << r) - 1u);
        for (int i = 0; i < 32; ++i) {
            col[i] = static_cast<H>(fam.inv_hi[i] >> shift);
            label[i] = 0;
        }
        for (int i = 0; r > 0 && i < 32; ++i) {
            const int j = order[i] & 31;
            const unsigned v = col[j];
            const unsigned t = v & avail;
            const unsigned u = t & (~t + 1u);
            if (!u)
                continue;
            avail ^= u;
            label[j] = static_cast<H>(u);
            info ^= (1u << j);
            const H xmask = static_cast<H>(v ^ u);
#if PLT_MODE == 5
            V mask = wasm_i16x8_splat(u), elim = wasm_i16x8_splat(xmask);
            for (int k = 0; k < 32; k += 8) {
                V x = wasm_v128_load(col + k);
                V keep = wasm_i16x8_ne(wasm_v128_and(x, mask), wasm_i16x8_splat(0));
                wasm_v128_store(col + k, wasm_v128_xor(x, wasm_v128_and(keep, elim)));
            }
#elif PLT_MODE == 2
            const __m256i vu = _mm256_set1_epi16(static_cast<short>(u));
            const __m256i vx = _mm256_set1_epi16(static_cast<short>(xmask));
            const __m256i zero = _mm256_setzero_si256();
            for (int k = 0; k < 32; k += 16) {
                __m256i c = _mm256_load_si256((const __m256i *)(col + k));
                const __m256i nz = _mm256_cmpeq_epi16(_mm256_and_si256(c, vu), zero);
                c = _mm256_xor_si256(c, _mm256_andnot_si256(nz, vx));
                _mm256_store_si256((__m256i *)(col + k), c);
            }
#elif PLT_MODE == 1
            const __m128i vu = _mm_set1_epi16(static_cast<short>(u));
            const __m128i vx = _mm_set1_epi16(static_cast<short>(xmask));
            const __m128i zero = _mm_setzero_si128();
            for (int k = 0; k < 32; k += 8) {
                __m128i c = _mm_load_si128((const __m128i *)(col + k));
                const __m128i nz = _mm_cmpeq_epi16(_mm_and_si128(c, vu), zero);
                c = _mm_xor_si128(c, _mm_andnot_si128(nz, vx));
                _mm_store_si128((__m128i *)(col + k), c);
            }
#elif PLT_MODE == 4
            const uint16x8_t vu = vdupq_n_u16(static_cast<uint16_t>(u));
            const uint16x8_t vx = vdupq_n_u16(xmask);
            for (int k = 0; k < 32; k += 8) {
                uint16x8_t c = vld1q_u16(col + k);
                c = veorq_u16(c, vandq_u16(vtstq_u16(c, vu), vx));
                vst1q_u16(col + k, c);
            }
#else
            for (int k = 0; k < 32; ++k) {
                if (col[k] & u)
                    col[k] ^= xmask;
            }
#endif
            --r;
        }
#endif
    }

#if defined(__GNUC__) && !defined(__clang__) && PLT_MODE == 3
    __attribute__((noinline)) Word unpack_syndrome(unsigned syn) const noexcept {
#else
    __attribute__((always_inline)) inline Word unpack_syndrome(unsigned syn) const noexcept {
#endif
        if (syn == 0u)
            return 0u;
#if PLT_MODE == 3
        const __m256i vs = _mm256_set1_epi16(static_cast<short>(syn));
        const Word lo =
            static_cast<Word>(_mm256_test_epi16_mask(_mm256_load_si256((const __m256i *)(label + 0)), vs));
        const Word hi =
            static_cast<Word>(_mm256_test_epi16_mask(_mm256_load_si256((const __m256i *)(label + 16)), vs));
        return lo | (hi << 16u);
#elif PLT_MODE == 4
        const uint16x8_t vs = vdupq_n_u16(static_cast<uint16_t>(syn));
        const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
        const uint8x16_t p0 = vandq_u8(vcombine_u8(vmovn_u16(vtstq_u16(vld1q_u16(label + 0), vs)),
                                                   vmovn_u16(vtstq_u16(vld1q_u16(label + 8), vs))),
                                       bmask);
        const uint8x16_t p1 = vandq_u8(vcombine_u8(vmovn_u16(vtstq_u16(vld1q_u16(label + 16), vs)),
                                                   vmovn_u16(vtstq_u16(vld1q_u16(label + 24), vs))),
                                       bmask);
        const Word h0 = static_cast<Word>(vaddv_u8(vget_low_u8(p0))) |
                        (static_cast<Word>(vaddv_u8(vget_high_u8(p0))) << 8u);
        const Word h1 = static_cast<Word>(vaddv_u8(vget_low_u8(p1))) |
                        (static_cast<Word>(vaddv_u8(vget_high_u8(p1))) << 8u);
        return h0 | (h1 << 16u);
#else
        Word e = 0u;
        for (Word m = ~info; m != 0u; m &= (m - 1u)) {
            const int j = first_set32(m);
            if (label[j] & syn)
                e |= (1u << j);
        }
        return e;
#endif
    }
};
static_assert(sizeof(Search32Arena) <= 2048u, "Search32Arena fits inside 2048 B aux_buf");

// OSD-1 needs only one vector of costs. Add each redundant magnitude
// directly to the lanes requiring that check, without building subset LUTs.
#if PLT_MODE != 0
__attribute__((noinline)) static Word single_costs(Search32Arena &s, unsigned syn, int bound, Word live) {
#if PLT_MODE == 3
    auto diff = _mm512_xor_si512(_mm512_load_si512(s.col), _mm512_set1_epi16(syn));
    auto sum = _mm512_cvtepu8_epi16(_mm256_abs_epi8(_mm256_loadu_si256((const __m256i *)s.q)));
    for (Word bits = ~s.info; bits; bits &= bits - 1) {
        int j = first_set32(bits);
        auto yes = _mm512_test_epi16_mask(diff, _mm512_set1_epi16(s.label[j]));
        sum = _mm512_mask_add_epi16(sum, yes, sum, _mm512_set1_epi16(std::abs(int(s.q[j]))));
    }
    _mm512_store_si512(s.cost_arr, sum);
    Word qualified = _mm512_cmplt_epi16_mask(sum, _mm512_set1_epi16(smaller(8192, bound)));
    PLT_BARRIER("" : "+r"(live), "+r"(qualified));
    return live & qualified;
#else
#if PLT_MODE == 2
    using Part = H __attribute__((vector_size(32)));
#else
    using Part = H __attribute__((vector_size(16)));
#endif
    auto costs = reinterpret_cast<Part *>(s.cost_arr);
    auto cols = reinterpret_cast<const Part *>(s.col);
    constexpr int count = 64 / sizeof(Part);
#if PLT_MODE == 4
    for (int i = 0; i < 32; i += 16) {
        auto mag = vreinterpretq_u8_s8(vabsq_s8(vld1q_s8(s.q + i)));
        vst1q_u16(s.cost_arr + i, vmovl_u8(vget_low_u8(mag)));
        vst1q_u16(s.cost_arr + i + 8, vmovl_high_u8(mag));
    }
#elif PLT_MODE == 5
    for (int i = 0; i < 32; i += 16) {
        auto m = wasm_i8x16_abs(wasm_v128_load(s.q + i));
        wasm_v128_store(s.cost_arr + i, wasm_u16x8_extend_low_u8x16(m));
        wasm_v128_store(s.cost_arr + i + 8, wasm_u16x8_extend_high_u8x16(m));
    }
#else
    for (int i = 0; i < 32; i++)
        s.cost_arr[i] = std::abs(int(s.q[i]));
#endif
    for (Word bits = ~s.info; bits; bits &= bits - 1) {
        int j = first_set32(bits);
        H wt = std::abs(int(s.q[j])), m = s.label[j];
#pragma GCC unroll 4
        for (int k = 0; k < count; k++)
            costs[k] += Part(((cols[k] ^ H(syn)) & m) != 0) & wt;
    }
#if PLT_MODE == 4
    auto cmp = [&](int i) {
        return vmovn_u16(vcltq_u16(vld1q_u16(s.cost_arr + i), vdupq_n_u16(smaller(8192, bound))));
    };
    auto bits = [&](int i) {
        return vandq_u8(vcombine_u8(cmp(i), cmp(i + 8)), vld1q_u8((const U *)kBitSign64));
    };
    auto mask = vpaddq_u8(bits(0), bits(16));
    mask = vpaddq_u8(mask, mask);
    mask = vpaddq_u8(mask, mask);
    return live & vgetq_lane_u32(vreinterpretq_u32_u8(mask), 0);
#elif PLT_MODE == 5
    Word take = 0;
    for (int i = 0; i < 32; i += 8)
        take |= Word(wasm_i16x8_bitmask(
                    wasm_i16x8_lt(wasm_v128_load(s.cost_arr + i), wasm_i16x8_splat(smaller(8192, bound)))))
                << i;
    return take & live;
#else
    Word take = 0;
    for (Word bits = live; bits; bits &= bits - 1) {
        int j = first_set32(bits);
        if (s.cost_arr[j] < bound)
            take |= 1u << j;
    }
    return take;
#endif
#endif
}
#endif

static inline bool try_exact_dmin_parent_skip(Heap &h, int p, int base, const L *q, int d, Word hd,
                                              const SubcodeFamily &fam, H *order_out, bool &order_ready,
                                              bool &zero_emitted, bool shared) noexcept {
    order_ready = false;
    zero_emitted = false;
    int rem = (shared ? h.ceiling : h.bound) - base;
    if (rem <= 0)
        return true;
    if (rem > 127)
        return false;

    const unsigned syn_full = static_cast<unsigned>(fam.invert(hd) >> d);
    if (syn_full == 0u) {
        h.put(base, hd, p);
        zero_emitted = true;
        rem = (shared ? h.ceiling : h.bound) - base;
        if (rem <= 0)
            return true;
        if (rem > 127)
            return false;

        const int d_min = Ebch32DualBasis::proven_dmin_high(d);
        const Word live = live_mask32(q, rem);
        if (bitweight32_swar(live) < d_min)
            return true;
        if (live_mask32(q, ceil_div_small(rem, d_min)) == 0u)
            return true;

        sort_abs_keys32(q, order_out);
        order_ready = true;
        int sum_min = 0;
        for (int i = 0; i < d_min; ++i)
            sum_min += static_cast<int>(order_out[i] >> 5u);
        return sum_min >= rem;
    }

    const Word live = live_mask32(q, rem);
    if (live == 0u)
        return true;

    // All checks include parity. An odd syndrome permits one or at least
    // three flips. Check the exact column before admitting a singleton.
    if(d<=26 && (syn_full>>(31-d)) && !live_mask32(q,(rem+2)/3)){
        int j=gf32_s1_swar(hd);
        if((live>>j&1u) && unsigned(fam.inv_hi[j]>>(d-16))==syn_full)
            h.put(base+std::abs(int(q[j])),hd^(1u<<j),p);
        return true;
    }
    const Word live_half = live_mask32(q, (rem + 1) >> 1);
    bool can_two_flip = true;
    if (live_half == 0u) {
        can_two_flip = false;
    } else if ((live_half & (live_half - 1u)) == 0u) {
        const int j0 = first_set32(live_half);
        const int m0 = (q[j0] < 0) ? -static_cast<int>(q[j0]) : static_cast<int>(q[j0]);
        if ((live_mask32(q, rem - m0) & ~(1u << j0)) == 0u) {
            can_two_flip = false;
        }
    }

    if (!can_two_flip) {
        const int shift = d - 16;
        for (Word m = live; m != 0u; m &= (m - 1u)) {
            const int j = first_set32(m);
            if (static_cast<unsigned>(fam.inv_hi[j] >> shift) == syn_full) {
                const int a = (q[j] < 0) ? -static_cast<int>(q[j]) : static_cast<int>(q[j]);
                h.put(base + a, hd ^ (1u << j), p);
            }
        }
        return true;
    }
    return false;
}

__attribute__((noinline)) static bool try_sparse_live_dfs(Heap &h, int p, int base, const L *q, int d,
                                                          Word hd, const SubcodeFamily &fam,
                                                          bool zero_emitted, bool has_skip2, Word skip_w0,
                                                          Word skip_w1, bool shared) noexcept {
    const int rem0 = (shared ? h.ceiling : h.bound) - base;
    if (rem0 <= 0)
        return true;
    if (rem0 > 127)
        return false;
    Word todo = live_mask32(q, rem0);
    const int max_wt = (d >= 27) ? 7 : 5;
    if (bitweight32_swar(todo) > max_wt)
        return false;

    const int shift = d - 16;
    unsigned syn = static_cast<unsigned>(fam.invert(hd) >> d);
    if (syn == 0u && !zero_emitted) {
        if (!(has_skip2 && (hd == skip_w0 || hd == skip_w1))) {
            h.put(base, hd, p);
        }
    }
    Word pending = 0u;
    int paid = base;
    for (;;) {
        if (todo != 0u && paid < h.bound) {
            const int j = first_set32(todo);
            todo &= (todo - 1u);
            const int a = (q[j] < 0) ? -static_cast<int>(q[j]) : static_cast<int>(q[j]);
            const int z = paid + a;
            if (z >= h.bound)
                continue;
            const unsigned t = syn ^ static_cast<unsigned>(fam.inv_hi[j] >> shift);
            const Word w = hd ^ (1u << j);
            if (t == 0u && !(has_skip2 && (w == skip_w0 || w == skip_w1))) {
                h.put(z, w, p);
            }
            if (todo != 0u && z < h.bound) {
                pending |= (1u << j);
                paid = z;
                syn = t;
                hd = w;
            }
        } else if (pending != 0u) {
            const int j = 31 - __builtin_clz(pending);
            pending ^= (1u << j);
            const int a = (q[j] < 0) ? -static_cast<int>(q[j]) : static_cast<int>(q[j]);
            paid -= a;
            syn ^= static_cast<unsigned>(fam.inv_hi[j] >> shift);
            hd ^= (1u << j);
            if (paid < h.bound) {
                todo = live_mask32(q, h.bound - paid) & ~low_mask(j + 1);
            }
        } else {
            break;
        }
    }
    return true;
}

// for d = 17..25 (plus d = 26 eHamming32 Zero-GE Certifier)! 100% mathematically lossless;
// resolves ~90% of queries in 1 SIMD live_mask32 call with 0 sorting!
__attribute__((noinline)) PLT_SCALAR_AVX2 static bool
try_bch_t2_certify_or_solve(Heap &h, int p, int base, const L *q, int d, Word hd, const SubcodeFamily &fam,
                            const Ebch32DualBasis &B, H *order, bool &order_ready, bool &has_skip2,
                            Word &skip_w0, Word &skip_w1) noexcept {
    int rem = h.bound - base;
    if (rem <= 0)
        return true;

    auto ensure_ord = [&]() noexcept {
        if (!order_ready) {
            sort_abs_keys32(q, order);
            order_ready = true;
        }
    };
    auto first_ge = [&](int cnt) noexcept -> bool {
        return min_flips_ge_rem(q, cnt, rem, 0u, order, order_ready);
    };
    auto excl_ge = [&](int cnt, int ex0, int ex1) noexcept -> bool {
        const Word exm = (1u << ex0) | ((ex1 >= 0) ? (1u << ex1) : 0u);
        return min_flips_ge_rem(q, cnt, rem, exm, order, order_ready);
    };
    auto mag_at = [&](unsigned j) noexcept -> int {
        const int v = static_cast<int>(q[j]);
        return (v < 0) ? -v : v;
    };

    const int p0 = parity32_swar(hd);
    const unsigned s1 = gf32_s1_swar(hd);
    if (d == 26) {
        if (p0 == 1) {
            const Word w1 = hd ^ (1u << s1);
            const int c1 = mag_at(s1);
            if (base + c1 < h.bound)
                h.put(base + c1, w1, p);
            has_skip2 = true;
            skip_w0 = skip_w1 = w1;
            rem = h.bound - base;
            return excl_ge(3, static_cast<int>(s1), -1);
        }
        if (s1 == 0u) {
            return first_ge(4);
        }
        if (first_ge(4)) {
            for (unsigned x = 0u; x < 32u; ++x) {
                const unsigned y = x ^ s1;
                if (x > y)
                    continue;
                const int tot = base + mag_at(x) + mag_at(y);
                if (tot < h.bound)
                    h.put(tot, hd ^ (1u << x) ^ (1u << y), p);
            }
            return true;
        }
        return false;
    }

    const unsigned s3 = B.gf32_s3_of_word(hd);

    if (d <= 21) {
        if (p0 == 0) {
            if (s1 == 0u) {
                const int need = (s3 == 0u) ? 6 : 4;
                if (first_ge(need))
                    return true;
                if (s3 != 0u && first_ge(6)) {
                    ensure_ord();
                    const int pair_lim = (rem - 1) >> 1;
                    int n_pairs = 0;
                    for (int ia = 0; ia < 16; ++ia) {
                        const int ca = static_cast<int>(order[ia] >> 5u);
                        if (ca * 2 > pair_lim)
                            break;
                        for (int ib = ia + 1; ib < 16; ++ib) {
                            if (ca + static_cast<int>(order[ib] >> 5u) > pair_lim)
                                break;
                            ++n_pairs;
                        }
                    }
                    if (n_pairs <= 20) {
                        uint8_t prk[32];
                        for (int i = 0; i < 32; ++i)
                            prk[order[i] & 31u] = static_cast<uint8_t>(i);
                        for (int ia = 0; ia < 16; ++ia) {
                            const int ca = static_cast<int>(order[ia] >> 5u);
                            if (ca * 2 > pair_lim)
                                break;
                            const unsigned ja = order[ia] & 31u;
                            for (int ib = ia + 1; ib < 16; ++ib) {
                                const int cab = ca + static_cast<int>(order[ib] >> 5u);
                                if (cab > pair_lim)
                                    break;
                                const unsigned jb = order[ib] & 31u;
                                const unsigned ns1 = ja ^ jb;
                                const unsigned ns3 = s3 ^ B.bch_s3_col[ja] ^ B.bch_s3_col[jb];
                                const unsigned D = 1u ^ gf32_mul(ns3, B.gf32_inv3[ns1]);
                                const uint8_t ur = B.gf32_quad_root[D];
                                if (ur == 0xFFu)
                                    continue;
                                const unsigned j1 = gf32_mul(ns1, ur);
                                const unsigned j2 = j1 ^ ns1;
                                if (prk[j1] <= ib || prk[j2] <= ib)
                                    continue;
                                const int tot = base + cab + mag_at(j1) + mag_at(j2);
                                if (tot < h.bound) {
                                    const Word w = hd ^ (1u << ja) ^ (1u << jb) ^ (1u << j1) ^ (1u << j2);
                                    if ((fam.invert(w) >> d) == 0u)
                                        h.put(tot, w, p);
                                }
                            }
                        }
                        return true;
                    }
                }
                return false;
            }
            const unsigned D = 1u ^ gf32_mul(s3, B.gf32_inv3[s1]);
            const uint8_t ur = B.gf32_quad_root[D];
            if (ur == 0xFFu) {
                if (first_ge(4))
                    return true;
                if (first_ge(6)) {
                    ensure_ord();
                    const int pair_lim = (rem - 1) >> 1;
                    int n_pairs = 0;
                    for (int ia = 0; ia < 16; ++ia) {
                        const int ca = static_cast<int>(order[ia] >> 5u);
                        if (ca * 2 > pair_lim)
                            break;
                        for (int ib = ia + 1; ib < 16; ++ib) {
                            if (ca + static_cast<int>(order[ib] >> 5u) > pair_lim)
                                break;
                            ++n_pairs;
                        }
                    }
                    if (n_pairs <= 20) {
                        uint8_t prk[32];
                        for (int i = 0; i < 32; ++i)
                            prk[order[i] & 31u] = static_cast<uint8_t>(i);
                        for (int ia = 0; ia < 16; ++ia) {
                            const int ca = static_cast<int>(order[ia] >> 5u);
                            if (ca * 2 > pair_lim)
                                break;
                            const unsigned ja = order[ia] & 31u;
                            for (int ib = ia + 1; ib < 16; ++ib) {
                                const int cab = ca + static_cast<int>(order[ib] >> 5u);
                                if (cab > pair_lim)
                                    break;
                                const unsigned jb = order[ib] & 31u;
                                const unsigned ns1 = s1 ^ ja ^ jb;
                                if (ns1 == 0u)
                                    continue;
                                const unsigned ns3 = s3 ^ B.bch_s3_col[ja] ^ B.bch_s3_col[jb];
                                const unsigned D2 = 1u ^ gf32_mul(ns3, B.gf32_inv3[ns1]);
                                const uint8_t ur2 = B.gf32_quad_root[D2];
                                if (ur2 == 0xFFu)
                                    continue;
                                const unsigned j1 = gf32_mul(ns1, ur2);
                                const unsigned j2 = j1 ^ ns1;
                                if (prk[j1] <= ib || prk[j2] <= ib)
                                    continue;
                                const int tot = base + cab + mag_at(j1) + mag_at(j2);
                                if (tot < h.bound) {
                                    const Word w = hd ^ (1u << ja) ^ (1u << jb) ^ (1u << j1) ^ (1u << j2);
                                    if ((fam.invert(w) >> d) == 0u)
                                        h.put(tot, w, p);
                                }
                            }
                        }
                        return true;
                    }
                }
                return false;
            }
            const unsigned j1 = gf32_mul(s1, ur);
            const unsigned j2 = j1 ^ s1;
            const Word w2 = hd ^ (1u << j1) ^ (1u << j2);
            if ((fam.invert(w2) >> d) == 0u) {
                const int c2 = mag_at(j1) + mag_at(j2);
                if (base + c2 < h.bound)
                    h.put(base + c2, w2, p);
                has_skip2 = true;
                skip_w0 = skip_w1 = w2;
                rem = h.bound - base;
            }
            return excl_ge(4, static_cast<int>(j1), static_cast<int>(j2));
        } else {
            if (s3 == B.bch_s3_col[s1]) {
                const Word w1 = hd ^ (1u << s1);
                if ((fam.invert(w1) >> d) == 0u) {
                    const int c1 = mag_at(s1);
                    if (base + c1 < h.bound)
                        h.put(base + c1, w1, p);
                    has_skip2 = true;
                    skip_w0 = skip_w1 = w1;
                    rem = h.bound - base;
                }
                return excl_ge(5, static_cast<int>(s1), -1);
            }
            if (first_ge(3))
                return true;
            if (first_ge(5)) {
                ensure_ord();
                const int a_lim = (rem - 1) / 3;
                uint8_t prk[32];
                for (int i = 0; i < 32; ++i)
                    prk[order[i] & 31u] = static_cast<uint8_t>(i);
                for (int ia = 0; ia < 32; ++ia) {
                    const int ca = static_cast<int>(order[ia] >> 5u);
                    if (ca > a_lim)
                        break;
                    const unsigned ja = order[ia] & 31u;
                    const unsigned ns1 = s1 ^ ja;
                    if (ns1 == 0u)
                        continue;
                    const unsigned ns3 = s3 ^ B.bch_s3_col[ja];
                    const unsigned D = 1u ^ gf32_mul(ns3, B.gf32_inv3[ns1]);
                    const uint8_t ur = B.gf32_quad_root[D];
                    if (ur == 0xFFu)
                        continue;
                    const unsigned j1 = gf32_mul(ns1, ur);
                    const unsigned j2 = j1 ^ ns1;
                    if (prk[j1] <= ia || prk[j2] <= ia)
                        continue;
                    const int tot = base + ca + mag_at(j1) + mag_at(j2);
                    if (tot < h.bound) {
                        const Word w = hd ^ (1u << ja) ^ (1u << j1) ^ (1u << j2);
                        if ((fam.invert(w) >> d) == 0u)
                            h.put(tot, w, p);
                    }
                }
                return true;
            }
            return false;
        }
    } else {
        const int u_idx = d - 22;
        const uint32_t smask = fam.s3_subspace_mask[u_idx];
        if (p0 == 0) {
            if (s1 == 0u) {
                return first_ge(4);
            }
            if (first_ge(4)) {
                const int n_cos = 1 << (d - 21);
                for (int m = 0; m < n_cos; ++m) {
                    const unsigned dl = fam.s3_coset_list[m];
                    const unsigned D = 1u ^ gf32_mul(s3 ^ dl, B.gf32_inv3[s1]);
                    const uint8_t ur = B.gf32_quad_root[D];
                    if (ur == 0xFFu)
                        continue;
                    const unsigned j1 = gf32_mul(s1, ur);
                    const unsigned j2 = j1 ^ s1;
                    const int tot = base + mag_at(j1) + mag_at(j2);
                    if (tot < h.bound)
                        h.put(tot, hd ^ (1u << j1) ^ (1u << j2), p);
                }
                return true;
            }
            if (d == 22) {
                Word w_seen[2] = {};
                int n_s = 0;
                const int n_cos = 2;
                for (int m = 0; m < n_cos; ++m) {
                    const unsigned dl = fam.s3_coset_list[m];
                    const unsigned D = 1u ^ gf32_mul(s3 ^ dl, B.gf32_inv3[s1]);
                    const uint8_t ur = B.gf32_quad_root[D];
                    if (ur == 0xFFu)
                        continue;
                    const unsigned j1 = gf32_mul(s1, ur);
                    const unsigned j2 = j1 ^ s1;
                    const Word w2 = hd ^ (1u << j1) ^ (1u << j2);
                    const int tot = base + mag_at(j1) + mag_at(j2);
                    if (tot < h.bound)
                        h.put(tot, w2, p);
                    if (n_s < 2)
                        w_seen[n_s++] = w2;
                }
                if (n_s > 0) {
                    has_skip2 = true;
                    skip_w0 = w_seen[0];
                    skip_w1 = (n_s == 2) ? w_seen[1] : w_seen[0];
                    rem = h.bound - base;
                    if (first_ge(4))
                        return true;
                }
            }
            return false;
        } else {
            if (((smask >> (s3 ^ B.bch_s3_col[s1])) & 1u) != 0u) {
                const Word w1 = hd ^ (1u << s1);
                const int c1 = mag_at(s1);
                if (base + c1 < h.bound)
                    h.put(base + c1, w1, p);
                has_skip2 = true;
                skip_w0 = skip_w1 = w1;
                rem = h.bound - base;
            }
            return excl_ge(3, static_cast<int>(s1), -1);
        }
    }
}

#if PLT_MODE != 0
#if PLT_MODE == 3 || PLT_MODE == 5
__attribute__((always_inline)) static inline Word
#else
BOBCAT_FEC_SSSE3_LEAF __attribute__((noinline)) static Word
#endif
batch_expand_mask32(Search32Arena &s, int r_bits, unsigned v, int thr_val, Word allowed) noexcept {
#if PLT_MODE == 5
    // All terms are nonnegative. Saturation cannot change any score
    // below a byte-sized exclusive bound, or admit a discarded score.
    if (thr_val <= 255) {
        Word take = 0;
        for (int h = 0; h < 32; h += 16) {
            V x = wasm_v128_xor(wasm_v128_load(s.cnib[0] + h), wasm_i8x16_splat(v));
            V a = wasm_i8x16_swizzle(wasm_v128_load(s.t_lo[0] + 16), wasm_v128_and(x, wasm_i8x16_splat(15)));
            V b = wasm_i8x16_swizzle(wasm_v128_load(s.t_lo[1] + 16), wasm_u8x16_shr(x, 4));
            V sum = wasm_u8x16_add_sat(a, b);
            if (r_bits > 8) {
                V y = wasm_v128_xor(wasm_v128_load(s.cnib[1] + h), wasm_i8x16_splat(v >> 8));
                V c =
                    wasm_i8x16_swizzle(wasm_v128_load(s.t_lo[2] + 16), wasm_v128_and(y, wasm_i8x16_splat(15)));
                V d = wasm_i8x16_swizzle(wasm_v128_load(s.t_lo[3] + 16), wasm_u8x16_shr(y, 4));
                sum = wasm_u8x16_add_sat(sum, wasm_u8x16_add_sat(c, d));
            }
            V score = wasm_u8x16_add_sat(sum, wasm_v128_load(s.cnib[2] + h));
            Word hits = wasm_i8x16_bitmask(wasm_u8x16_lt(score, wasm_i8x16_splat(thr_val)));
            if (hits) {
                wasm_v128_store(s.cost_arr + h, wasm_u16x8_extend_low_u8x16(score));
                wasm_v128_store(s.cost_arr + h + 8, wasm_u16x8_extend_high_u8x16(score));
                take |= hits << h;
            }
        }
        return take & allowed;
    }
    if (r_bits <= 8)
        return allowed & score128<1>(s.cnib, v, s.t_lo, s.t_hi, s.mag16, s.cost_arr, thr_val);
    return allowed & score128<2>(s.cnib, v, s.t_lo, s.t_hi, s.mag16, s.cost_arr, thr_val);
#elif PLT_MODE == 3
    const __m512i vcol = _mm512_loadu_si512(s.col);
    const __m512i diff = _mm512_xor_si512(vcol, _mm512_set1_epi16(static_cast<short>(v)));
    __m512i c_tot = _mm512_add_epi16(_mm512_loadu_si512(s.mag16),
                                     _mm512_permutexvar_epi16(diff, _mm512_loadu_si512(s.perm_tbl[0])));
    if (r_bits > 5) {
        c_tot = _mm512_add_epi16(
            c_tot, _mm512_permutexvar_epi16(_mm512_srli_epi16(diff, 5), _mm512_loadu_si512(s.perm_tbl[1])));
        if (r_bits > 10) {
            if (r_bits <= 15) {
                c_tot = _mm512_add_epi16(c_tot, _mm512_permutexvar_epi16(_mm512_srli_epi16(diff, 10),
                                                                         _mm512_loadu_si512(s.perm_tbl[2])));
            } else {
                c_tot = _mm512_add_epi16(c_tot, _mm512_permutex2var_epi16(_mm512_loadu_si512(s.perm_tbl[2]),
                                                                          _mm512_srli_epi16(diff, 10),
                                                                          _mm512_loadu_si512(s.perm_tbl[3])));
            }
        }
    }
    Word qualified = _mm512_cmplt_epi16_mask(c_tot, _mm512_set1_epi16(static_cast<short>(thr_val)));
    PLT_BARRIER("" : "+r"(qualified), "+r"(allowed));
    const Word take = qualified & allowed;
    if (take != 0u)
        _mm512_storeu_si512(s.cost_arr, c_tot);
    return take;
#elif PLT_MODE == 2
    const __m256i m0f = _mm256_set1_epi8(0x0F);
    const __m256i d_lo = _mm256_xor_si256(_mm256_load_si256((const __m256i *)s.cnib[0]),
                                          _mm256_set1_epi8(static_cast<char>(v & 0xFFu)));
    const __m256i n0 = _mm256_and_si256(d_lo, m0f);
    const __m256i n1 = _mm256_and_si256(_mm256_srli_epi16(d_lo, 4), m0f);
    const __m256i lo0 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)s.t_lo[0]), n0);
    const __m256i lo1 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)s.t_lo[1]), n1);
    __m256i hi_all = _mm256_add_epi8(_mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)s.t_hi[0]), n0),
                                     _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)s.t_hi[1]), n1));
    __m256i c0, c1;
    if (r_bits <= 8) {
        auto sum2 = [&](__m128i l0, __m128i l1, __m128i hh, const uint16_t *mp) -> __m256i {
            __m256i acc = _mm256_load_si256((const __m256i *)mp);
            acc = _mm256_add_epi16(acc, _mm256_add_epi16(_mm256_cvtepu8_epi16(l0), _mm256_cvtepu8_epi16(l1)));
            return _mm256_add_epi16(acc, _mm256_slli_epi16(_mm256_cvtepu8_epi16(hh), 8));
        };
        c0 = sum2(_mm256_castsi256_si128(lo0), _mm256_castsi256_si128(lo1), _mm256_castsi256_si128(hi_all),
                  s.mag16);
        c1 = sum2(_mm256_extracti128_si256(lo0, 1), _mm256_extracti128_si256(lo1, 1),
                  _mm256_extracti128_si256(hi_all, 1), s.mag16 + 16);
    } else {
        const __m256i d_hi = _mm256_xor_si256(_mm256_load_si256((const __m256i *)s.cnib[1]),
                                              _mm256_set1_epi8(static_cast<char>(v >> 8u)));
        const __m256i n2 = _mm256_and_si256(d_hi, m0f);
        const __m256i n3 = _mm256_and_si256(_mm256_srli_epi16(d_hi, 4), m0f);
        const __m256i lo2 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)s.t_lo[2]), n2);
        const __m256i lo3 = _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)s.t_lo[3]), n3);
        hi_all = _mm256_add_epi8(
            hi_all, _mm256_add_epi8(_mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)s.t_hi[2]), n2),
                                    _mm256_shuffle_epi8(_mm256_load_si256((const __m256i *)s.t_hi[3]), n3)));
        auto sum4 = [&](__m128i l0, __m128i l1, __m128i l2, __m128i l3, __m128i hh,
                        const uint16_t *mp) -> __m256i {
            __m256i acc = _mm256_load_si256((const __m256i *)mp);
            acc = _mm256_add_epi16(acc, _mm256_add_epi16(_mm256_cvtepu8_epi16(l0), _mm256_cvtepu8_epi16(l1)));
            acc = _mm256_add_epi16(acc, _mm256_add_epi16(_mm256_cvtepu8_epi16(l2), _mm256_cvtepu8_epi16(l3)));
            return _mm256_add_epi16(acc, _mm256_slli_epi16(_mm256_cvtepu8_epi16(hh), 8));
        };
        c0 = sum4(_mm256_castsi256_si128(lo0), _mm256_castsi256_si128(lo1), _mm256_castsi256_si128(lo2),
                  _mm256_castsi256_si128(lo3), _mm256_castsi256_si128(hi_all), s.mag16);
        c1 = sum4(_mm256_extracti128_si256(lo0, 1), _mm256_extracti128_si256(lo1, 1),
                  _mm256_extracti128_si256(lo2, 1), _mm256_extracti128_si256(lo3, 1),
                  _mm256_extracti128_si256(hi_all, 1), s.mag16 + 16);
    }
    const __m256i thr = _mm256_set1_epi16(static_cast<short>(thr_val));
    const __m256i pk = _mm256_packs_epi16(_mm256_cmpgt_epi16(thr, c0), _mm256_cmpgt_epi16(thr, c1));
    const uint32_t rm = static_cast<uint32_t>(_mm256_movemask_epi8(pk));
    const Word take =
        allowed & ((rm & 0xFF0000FFu) | ((rm & 0x0000FF00u) << 8u) | ((rm & 0x00FF0000u) >> 8u));
    if (take != 0u) {
        _mm256_store_si256((__m256i *)s.cost_arr, c0);
        _mm256_store_si256((__m256i *)(s.cost_arr + 16), c1);
    }
    return take;
#elif PLT_MODE == 1
    const __m128i m0f = _mm_set1_epi8(0x0F);
    const __m128i vlo = _mm_set1_epi8(static_cast<char>(v & 0xFFu));
    const __m128i vhi = _mm_set1_epi8(static_cast<char>(v >> 8u));
    const __m128i thr = _mm_set1_epi16(static_cast<short>(thr_val));
    Word cmp_mask = 0u;
    for (int half = 0; half < 32; half += 16) {
        const __m128i d_lo = _mm_xor_si128(_mm_load_si128((const __m128i *)(s.cnib[0] + half)), vlo);
        const __m128i n0 = _mm_and_si128(d_lo, m0f);
        const __m128i n1 = _mm_and_si128(_mm_srli_epi16(d_lo, 4), m0f);
        const __m128i lo0 = _mm_shuffle_epi8(_mm_load_si128((const __m128i *)s.t_lo[0]), n0);
        const __m128i lo1 = _mm_shuffle_epi8(_mm_load_si128((const __m128i *)s.t_lo[1]), n1);
        __m128i hh = _mm_add_epi8(_mm_shuffle_epi8(_mm_load_si128((const __m128i *)s.t_hi[0]), n0),
                                  _mm_shuffle_epi8(_mm_load_si128((const __m128i *)s.t_hi[1]), n1));
        __m128i s_lo = _mm_add_epi16(_mm_cvtepu8_epi16(lo0), _mm_cvtepu8_epi16(lo1));
        __m128i s_hi = _mm_add_epi16(_mm_cvtepu8_epi16(_mm_srli_si128(lo0, 8)),
                                     _mm_cvtepu8_epi16(_mm_srli_si128(lo1, 8)));
        if (r_bits > 8) {
            const __m128i d_hi = _mm_xor_si128(_mm_load_si128((const __m128i *)(s.cnib[1] + half)), vhi);
            const __m128i n2 = _mm_and_si128(d_hi, m0f);
            const __m128i n3 = _mm_and_si128(_mm_srli_epi16(d_hi, 4), m0f);
            const __m128i lo2 = _mm_shuffle_epi8(_mm_load_si128((const __m128i *)s.t_lo[2]), n2);
            const __m128i lo3 = _mm_shuffle_epi8(_mm_load_si128((const __m128i *)s.t_lo[3]), n3);
            hh = _mm_add_epi8(hh,
                              _mm_add_epi8(_mm_shuffle_epi8(_mm_load_si128((const __m128i *)s.t_hi[2]), n2),
                                           _mm_shuffle_epi8(_mm_load_si128((const __m128i *)s.t_hi[3]), n3)));
            s_lo = _mm_add_epi16(s_lo, _mm_add_epi16(_mm_cvtepu8_epi16(lo2), _mm_cvtepu8_epi16(lo3)));
            s_hi = _mm_add_epi16(s_hi, _mm_add_epi16(_mm_cvtepu8_epi16(_mm_srli_si128(lo2, 8)),
                                                     _mm_cvtepu8_epi16(_mm_srli_si128(lo3, 8))));
        }
        const __m128i c_lo = _mm_add_epi16(_mm_add_epi16(_mm_load_si128((const __m128i *)(s.mag16 + half)),
                                                         _mm_slli_epi16(_mm_cvtepu8_epi16(hh), 8)),
                                           s_lo);
        const __m128i c_hi =
            _mm_add_epi16(_mm_add_epi16(_mm_load_si128((const __m128i *)(s.mag16 + half + 8)),
                                        _mm_slli_epi16(_mm_cvtepu8_epi16(_mm_srli_si128(hh, 8)), 8)),
                          s_hi);
        _mm_store_si128((__m128i *)(s.cost_arr + half), c_lo);
        _mm_store_si128((__m128i *)(s.cost_arr + half + 8), c_hi);
        const __m128i pk = _mm_packs_epi16(_mm_cmpgt_epi16(thr, c_lo), _mm_cmpgt_epi16(thr, c_hi));
        cmp_mask |= static_cast<Word>(_mm_movemask_epi8(pk)) << half;
    }
    return allowed & cmp_mask;
#elif PLT_MODE == 4
    const uint8x16_t m0f = vdupq_n_u8(0x0Fu);
    const uint8x16_t vlo = vdupq_n_u8(static_cast<uint8_t>(v & 0xFFu));
    const uint8x16_t vhi = vdupq_n_u8(static_cast<uint8_t>(v >> 8u));
    const uint16x8_t thr = vdupq_n_u16(static_cast<uint16_t>(thr_val));
    const uint8x16_t bmask = vreinterpretq_u8_s8(vld1q_s8(kBitSign64));
    Word cmp_mask = 0u;
    for (int half = 0; half < 32; half += 16) {
        const uint8x16_t d_lo = veorq_u8(vld1q_u8(s.cnib[0] + half), vlo);
        const uint8x16_t n0 = vandq_u8(d_lo, m0f);
        const uint8x16_t n1 = vshrq_n_u8(d_lo, 4);
        const uint8x16_t lo0 = vqtbl1q_u8(vld1q_u8(s.t_lo[0]), n0);
        const uint8x16_t lo1 = vqtbl1q_u8(vld1q_u8(s.t_lo[1]), n1);
        uint8x16_t hh = vaddq_u8(vqtbl1q_u8(vld1q_u8(s.t_hi[0]), n0), vqtbl1q_u8(vld1q_u8(s.t_hi[1]), n1));
        uint16x8_t s_lo = vaddl_u8(vget_low_u8(lo0), vget_low_u8(lo1));
        uint16x8_t s_hi = vaddl_u8(vget_high_u8(lo0), vget_high_u8(lo1));
        if (r_bits > 8) {
            const uint8x16_t d_hi = veorq_u8(vld1q_u8(s.cnib[1] + half), vhi);
            const uint8x16_t n2 = vandq_u8(d_hi, m0f);
            const uint8x16_t n3 = vshrq_n_u8(d_hi, 4);
            const uint8x16_t lo2 = vqtbl1q_u8(vld1q_u8(s.t_lo[2]), n2);
            const uint8x16_t lo3 = vqtbl1q_u8(vld1q_u8(s.t_lo[3]), n3);
            hh = vaddq_u8(hh,
                          vaddq_u8(vqtbl1q_u8(vld1q_u8(s.t_hi[2]), n2), vqtbl1q_u8(vld1q_u8(s.t_hi[3]), n3)));
            s_lo = vaddq_u16(s_lo, vaddl_u8(vget_low_u8(lo2), vget_low_u8(lo3)));
            s_hi = vaddq_u16(s_hi, vaddl_u8(vget_high_u8(lo2), vget_high_u8(lo3)));
        }
        const uint16x8_t c_lo =
            vaddq_u16(vaddq_u16(vld1q_u16(s.mag16 + half), vshll_n_u8(vget_low_u8(hh), 8)), s_lo);
        const uint16x8_t c_hi =
            vaddq_u16(vaddq_u16(vld1q_u16(s.mag16 + half + 8), vshll_n_u8(vget_high_u8(hh), 8)), s_hi);
        vst1q_u16(s.cost_arr + half, c_lo);
        vst1q_u16(s.cost_arr + half + 8, c_hi);
        const uint8x16_t pk =
            vandq_u8(vcombine_u8(vmovn_u16(vcltq_u16(c_lo, thr)), vmovn_u16(vcltq_u16(c_hi, thr))), bmask);
        const Word m16 = static_cast<Word>(vaddv_u8(vget_low_u8(pk))) |
                         (static_cast<Word>(vaddv_u8(vget_high_u8(pk))) << 8u);
        cmp_mask |= (m16 << half);
    }
    return allowed & cmp_mask;
#endif
}
#endif

// r-Specialized 1/2/3-vpermw OSD-1/2/3 (0 vpermi2w, 2-nibble NEON/AVX2 for r<=8!):
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noclone))
#endif
__attribute__((noinline)) static void batch_inner32(Heap &h, int p, int base, Search32Arena &s, int d,
                                                    Word hd, int depth, bool zero_emitted,
                                                    bool has_skip2 = false, Word skip_w0 = 0u,
                                                    Word skip_w1 = 0u) noexcept {
    const int r_bits = 32 - d; // 1..15 (since d=16 uses RM(2,5) exact recursive Plotkin!)
    (void)r_bits;
#if PLT_MODE == 3
    unsigned syn = 0u;
    {
        const __m512i x512 = _mm512_maskz_loadu_epi16(static_cast<__mmask32>(hd), s.col);
        const __m256i y256 =
            _mm256_xor_si256(_mm512_castsi512_si256(x512), _mm512_extracti64x4_epi64(x512, 1));
        __m128i z128 = _mm_xor_si128(_mm256_castsi256_si128(y256), _mm256_extracti128_si256(y256, 1));
        z128 = _mm_xor_si128(z128, _mm_srli_si128(z128, 8));
        z128 = _mm_xor_si128(z128, _mm_srli_si128(z128, 4));
        const unsigned pair = static_cast<unsigned>(_mm_cvtsi128_si32(z128));
        syn = (pair ^ (pair >> 16)) & 65535u;
    }
#else
    unsigned syn = 0u;
    for (Word x = hd; x != 0u; x &= (x - 1u)) {
        syn ^= s.col[first_set32(x)];
    }
#endif

    auto put_chk = [&](int c, Word w) noexcept {
        if (has_skip2 && (w == skip_w0 || w == skip_w1))
            return;
        h.put(c, w, p);
    };

    const Word e0 = s.unpack_syndrome(syn);
    if (!(zero_emitted && syn == 0u)) {
        put_chk(base + quote_mask32(s.q, e0), hd ^ e0);
    }
    if (depth <= 0)
        return;

    const int rem0 = h.bound - base;
    if (rem0 <= 0)
        return;
    const Word live_info = s.info & live_mask32(s.q, rem0);
    if (live_info == 0u)
        return;

#if PLT_MODE != 0
    if (depth == 1) {
        Word take = single_costs(s, syn, rem0, live_info);
        for (; take; take &= take - 1) {
            int j = first_set32(take);
            int total = base + s.cost_arr[j];
            if (total < h.bound)
                put_chk(total, hd ^ (1u << j) ^ s.unpack_syndrome(syn ^ s.col[j]));
        }
        return;
    }
#endif
    if (bitweight32_swar(live_info) <= 5) {
        auto direct_expand = [&](int paid, Word w, unsigned v, Word allowed) noexcept {
            const int lim = h.bound - base;
            if (paid >= lim)
                return;
            for (Word m1 = allowed & live_info; m1 != 0u; m1 &= (m1 - 1u)) {
                const int i = first_set32(m1);
                const int a = (s.q[i] < 0) ? -static_cast<int>(s.q[i]) : static_cast<int>(s.q[i]);
                const int b = paid + a;
                if (b >= lim)
                    continue;
                const Word e = s.unpack_syndrome(v ^ s.col[i]);
                put_chk(base + b + quote_mask32(s.q, e), w ^ (1u << i) ^ e);
            }
        };
        direct_expand(0, hd, syn, live_info);
        if (depth < 2)
            return;
        const int init_lim = h.bound - base;
        if (init_lim > 0) {
            H *ord_s = reinterpret_cast<H *>(s.perm_tbl[0]);
            Word *sm_s = reinterpret_cast<Word *>(s.perm_tbl[1]);
            int m = 0;
            for (int i = 0; i < 32; ++i) {
                const H v = s.order[i];
                if (static_cast<int>(v >> 5u) >= init_lim)
                    break;
                if ((s.info >> (v & 31u)) & 1u)
                    ord_s[m++] = v;
            }
            if (m >= 2) {
                Word prev = 0u;
                for (int i = 0; i < m; ++i) {
                    sm_s[i] = prev;
                    prev |= (1u << (ord_s[i] & 31u));
                }
                int j = 1, end = m, paid = 0, level = 2;
                Word prefix = 0u;
                for (;;) {
                    if (j < end &&
                        paid + static_cast<int>(ord_s[j] >> 5u) + static_cast<int>(ord_s[0] >> 5u) <
                            (h.bound - base)) {
                        const int key = ord_s[j], a = key & 31;
                        const int c = paid + (key >> 5);
                        const Word w = hd ^ (1u << a);
                        const unsigned t = syn ^ s.col[a];
                        direct_expand(c, w, t, sm_s[j]);
                        if (level < depth && j >= 2 &&
                            c + static_cast<int>(ord_s[0] >> 5u) + static_cast<int>(ord_s[1] >> 5u) <
                                (h.bound - base)) {
                            ++level;
                            paid = c;
                            hd = w;
                            syn = t;
                            end = j;
                            prefix |= (1u << j);
                            j = 1;
                        } else {
                            ++j;
                        }
                    } else if (prefix != 0u) {
                        const int i = first_set32(prefix);
                        prefix &= (prefix - 1u);
                        end = (prefix != 0u) ? first_set32(prefix) : m;
                        const int key = ord_s[i], a = key & 31;
                        --level;
                        paid -= (key >> 5);
                        hd ^= (1u << a);
                        syn ^= s.col[a];
                        j = i + 1;
                    } else {
                        break;
                    }
                }
            }
        }
        return;
    }

#if PLT_MODE == 3
    uint16_t *wt = s.wt20;
    std::memset(wt, 0, 16u * sizeof(uint16_t));
    for (Word x = ~s.info; x != 0u; x &= (x - 1u)) {
        const int j = first_set32(x);
        const int a = (s.q[j] < 0) ? -static_cast<int>(s.q[j]) : static_cast<int>(s.q[j]);
        wt[first_set32(s.label[j])] = static_cast<uint16_t>(a);
    }
    auto build_tbl32 = [&](int idx0) noexcept -> __m512i {
        __m512i z = _mm512_setzero_si512();
        z = _mm512_mask_add_epi16(z, 0xAAAAAAAAu, z, _mm512_set1_epi16(static_cast<short>(wt[idx0 + 0])));
        z = _mm512_mask_add_epi16(z, 0xCCCCCCCCu, z, _mm512_set1_epi16(static_cast<short>(wt[idx0 + 1])));
        z = _mm512_mask_add_epi16(z, 0xF0F0F0F0u, z, _mm512_set1_epi16(static_cast<short>(wt[idx0 + 2])));
        z = _mm512_mask_add_epi16(z, 0xFF00FF00u, z, _mm512_set1_epi16(static_cast<short>(wt[idx0 + 3])));
        z = _mm512_mask_add_epi16(z, 0xFFFF0000u, z, _mm512_set1_epi16(static_cast<short>(wt[idx0 + 4])));
        return z;
    };
    _mm512_storeu_si512(s.perm_tbl[0], build_tbl32(0));
    if (r_bits > 5)
        _mm512_storeu_si512(s.perm_tbl[1], build_tbl32(5));
    if (r_bits > 10) {
        const __m512i tC = build_tbl32(10);
        _mm512_storeu_si512(s.perm_tbl[2], tC);
        if (r_bits > 15) {
            _mm512_storeu_si512(s.perm_tbl[3],
                                _mm512_add_epi16(tC, _mm512_set1_epi16(static_cast<short>(wt[15]))));
        }
    }
    _mm512_storeu_si512(s.mag16,
                        _mm512_cvtepu8_epi16(_mm256_abs_epi8(_mm256_loadu_si256((const __m256i *)s.q))));
#elif PLT_MODE != 0
    uint16_t *wt = s.wt20;
    std::memset(wt, 0, 16u * sizeof(uint16_t));
    for (Word x = ~s.info; x != 0u; x &= (x - 1u)) {
        const int j = first_set32(x);
        const int a = (s.q[j] < 0) ? -static_cast<int>(s.q[j]) : static_cast<int>(s.q[j]);
        wt[first_set32(s.label[j])] = static_cast<uint16_t>(a);
    }
    const int n_nibs = (r_bits <= 8) ? 2 : 4;
    uint8_t (*t_lo)[32] = s.t_lo;
    uint8_t (*t_hi)[32] = s.t_hi;
#if PLT_MODE == 5
    // Split each exact sum into bytes. Also retain the saturated
    // sum in the second half of the low-byte row for narrow bounds.
    for (int k = 0; k < n_nibs; ++k) {
        V a = wasm_v128_and(wasm_i16x8_splat(wt[4 * k]), wasm_i16x8_make(0, -1, 0, -1, 0, -1, 0, -1));
        a = wasm_i16x8_add(
            a, wasm_v128_and(wasm_i16x8_splat(wt[4 * k + 1]), wasm_i16x8_make(0, 0, -1, -1, 0, 0, -1, -1)));
        a = wasm_i16x8_add(
            a, wasm_v128_and(wasm_i16x8_splat(wt[4 * k + 2]), wasm_i16x8_make(0, 0, 0, 0, -1, -1, -1, -1)));
        V b = wasm_i16x8_add(a, wasm_i16x8_splat(wt[4 * k + 3]));
        wasm_v128_store(t_lo[k],
                        wasm_i8x16_shuffle(a, b, 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30));
        wasm_v128_store(t_hi[k],
                        wasm_i8x16_shuffle(a, b, 1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31));
        wasm_v128_store(t_lo[k] + 16, wasm_u8x16_narrow_i16x8(a, b));
    }
    for (int i = 0; i < 32; i += 16) {
        V a = wasm_v128_load(s.col + i), b = wasm_v128_load(s.col + i + 8);
        wasm_v128_store(s.cnib[0] + i,
                        wasm_i8x16_shuffle(a, b, 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30));
        wasm_v128_store(s.cnib[1] + i,
                        wasm_i8x16_shuffle(a, b, 1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31));
        V m = wasm_i8x16_abs(wasm_v128_load(s.q + i));
        wasm_v128_store(s.cnib[2] + i, m);
        wasm_v128_store(s.mag16 + i, wasm_u16x8_extend_low_u8x16(m));
        wasm_v128_store(s.mag16 + i + 8, wasm_u16x8_extend_high_u8x16(m));
    }
#else
    for (int k = 0; k < n_nibs; ++k) {
        for (int m = 0; m < 16; ++m) {
            const uint16_t sum =
                static_cast<uint16_t>(((m & 1) ? wt[4 * k + 0] : 0u) + ((m & 2) ? wt[4 * k + 1] : 0u) +
                                      ((m & 4) ? wt[4 * k + 2] : 0u) + ((m & 8) ? wt[4 * k + 3] : 0u));
            t_lo[k][m] = t_lo[k][m + 16] = static_cast<uint8_t>(sum & 0xFFu);
            t_hi[k][m] = t_hi[k][m + 16] = static_cast<uint8_t>(sum >> 8u);
        }
    }
    uint8_t *col_lo = s.cnib[0];
    uint8_t *col_hi = s.cnib[1];
    uint16_t *mag16 = s.mag16;
    for (int i = 0; i < 32; ++i) {
        col_lo[i] = static_cast<uint8_t>(s.col[i] & 0xFFu);
        col_hi[i] = static_cast<uint8_t>(s.col[i] >> 8u);
        mag16[i] = static_cast<uint16_t>((s.q[i] < 0) ? -static_cast<int>(s.q[i]) : static_cast<int>(s.q[i]));
    }
#endif
#endif

    auto expand = [&](int paid, Word w, unsigned v, Word allowed) noexcept {
        if (!allowed)
            return;
        const int lim = h.bound - base;
        if (paid >= lim)
            return;
#if PLT_MODE == 0
        for (; allowed != 0u; allowed &= (allowed - 1u)) {
            const int i = first_set32(allowed);
            const int a = (s.q[i] < 0) ? -static_cast<int>(s.q[i]) : static_cast<int>(s.q[i]);
            const int b = paid + a;
            if (b >= lim)
                continue;
            const Word e = s.unpack_syndrome(v ^ s.col[i]);
            put_chk(base + b + quote_mask32(s.q, e), w ^ (1u << i) ^ e);
        }
#else
        const int thr_val = ((lim - paid) < 8192) ? (lim - paid) : 8192;
        Word take = batch_expand_mask32(s, r_bits, v, thr_val, allowed);
        while (take != 0u) {
            const int i = first_set32(take);
            const int z = s.cost_arr[i];
            if (paid + z < (h.bound - base)) {
                put_chk(base + paid + z, w ^ (1u << i) ^ s.unpack_syndrome(v ^ s.col[i]));
            }
            take &= (take - 1u);
        }
#endif
    };

    expand(0, hd, syn, s.info);
    if (depth < 2)
        return;

    int m = 0;
    const int init_lim = h.bound - base;
    for (int i = 0; i < 32; ++i) {
        const H v = s.order[i];
        if (static_cast<int>(v >> 5u) >= init_lim)
            break;
        s.order[m] = v;
        m += static_cast<int>((s.info >> (v & 31u)) & 1u);
    }
    if (m >= 2) {
        Word *smaller = s.col32; // Reuse unused col32[0..31] in arena (0 stack bytes!)
        Word prev = 0u;
        for (int i = 0; i < m; ++i) {
            smaller[i] = prev;
            prev |= (1u << (s.order[i] & 31u));
        }
        int j = 1, end = m, paid = 0, level = 2;
        Word prefix = 0u;
        for (;;) {
            if (j < end && paid + static_cast<int>(s.order[j] >> 5u) + static_cast<int>(s.order[0] >> 5u) <
                               (h.bound - base)) {
                const int key = s.order[j], a = key & 31;
                const int c = paid + (key >> 5);
                const Word w = hd ^ (1u << a);
                const unsigned t = syn ^ s.col[a];
                expand(c, w, t, smaller[j]);
                if (level < depth && j >= 2 &&
                    c + static_cast<int>(s.order[0] >> 5u) + static_cast<int>(s.order[1] >> 5u) <
                        (h.bound - base)) {
                    ++level;
                    paid = c;
                    hd = w;
                    syn = t;
                    end = j;
                    prefix |= (1u << j);
                    j = 1;
                } else {
                    ++j;
                }
            } else if (prefix != 0u) {
                const int i = first_set32(prefix);
                prefix &= (prefix - 1u);
                end = (prefix != 0u) ? first_set32(prefix) : m;
                const int key = s.order[i], a = key & 31;
                --level;
                paid -= (key >> 5);
                hd ^= (1u << a);
                syn ^= s.col[a];
                j = i + 1;
            } else {
                break;
            }
        }
    }
}

__attribute__((noinline)) static void run_bv10_rref(Heap &h, int p, int base, const L *q, Word hd,
                                                    const Bv10CodeBook &bk, Search32Arena &s, int ord_depth,
                                                    PltCounters *prof) noexcept {
    if (prof)
        ++prof->k11_15_parents;
    int rem = h.bound - base;
    if (rem <= 0)
        return;
    bool zero_emitted = false;
    if (bk.syndrome(hd) == 0u) {
        h.put(base, hd, p);
        zero_emitted = true;
        rem = h.bound - base;
        if (rem <= 0)
            return;
    }
    s.q = q;
    s.info = ~0u;
    sort_abs_keys32(q, s.order);
    int r = bk.r;
    uint32_t avail = (1u << r) - 1u;
    for (int i = 0; i < 32; ++i) {
        s.col32[i] = bk.h_col[i];
        s.label32[i] = 0u;
    }
    for (int i = 0; r > 0 && i < 32; ++i) {
        const int j = s.order[i] & 31;
        const uint32_t v = s.col32[j];
        const uint32_t t = v & avail;
        const uint32_t u = t & (~t + 1u);
        if (!u)
            continue;
        avail ^= u;
        s.label32[j] = u;
        s.info ^= (1u << j);
        const uint32_t xm = v ^ u;
        for (int k = 0; k < 32; ++k) {
            if (s.col32[k] & u)
                s.col32[k] ^= xm;
        }
        --r;
    }
    auto unpack32 = [&](uint32_t syn) noexcept -> Word {
        Word e = 0u;
        for (Word m = ~s.info; m != 0u; m &= (m - 1u)) {
            const int j = first_set32(m);
            if (s.label32[j] & syn)
                e |= (1u << j);
        }
        return e;
    };
    uint32_t syn = 0u;
    for (Word x = hd; x != 0u; x &= (x - 1u))
        syn ^= s.col32[first_set32(x)];
    const Word e0 = unpack32(syn);
    if (!(zero_emitted && syn == 0u))
        h.put(base + quote_mask32(q, e0), hd ^ e0, p);
    if (ord_depth <= 0)
        return;

    auto expand1 = [&](int paid, Word w, uint32_t v, Word allowed) noexcept {
        const int lim = h.bound - base;
        if (paid >= lim)
            return;
        for (; allowed != 0u; allowed &= (allowed - 1u)) {
            const int i = first_set32(allowed);
            const int a = (q[i] < 0) ? -static_cast<int>(q[i]) : static_cast<int>(q[i]);
            if (paid + a >= lim)
                continue;
            const Word e = unpack32(v ^ s.col32[i]);
            h.put(base + paid + a + quote_mask32(q, e), w ^ (1u << i) ^ e, p);
        }
    };
    expand1(0, hd, syn, s.info);
    if (ord_depth < 2)
        return;
    int m = 0;
    const int init_lim = h.bound - base;
    for (int i = 0; i < 32; ++i) {
        const H v = s.order[i];
        if (static_cast<int>(v >> 5u) >= init_lim)
            break;
        if ((s.info >> (v & 31u)) & 1u)
            s.order[m++] = v;
    }
    if (m >= 2) {
        Word *smaller = reinterpret_cast<Word *>(s.perm_tbl[0]);
        Word prev = 0u;
        for (int i = 0; i < m; ++i) {
            smaller[i] = prev;
            prev |= (1u << (s.order[i] & 31u));
        }
        int j = 1, end = m, paid = 0, level = 2;
        Word prefix = 0u;
        for (;;) {
            if (j < end && paid + static_cast<int>(s.order[j] >> 5u) + static_cast<int>(s.order[0] >> 5u) <
                               (h.bound - base)) {
                const int key = s.order[j], a = key & 31;
                const int c = paid + (key >> 5);
                const Word w = hd ^ (1u << a);
                const uint32_t t = syn ^ s.col32[a];
                expand1(c, w, t, smaller[j]);
                if (level < ord_depth && j >= 2 &&
                    c + static_cast<int>(s.order[0] >> 5u) + static_cast<int>(s.order[1] >> 5u) <
                        (h.bound - base)) {
                    ++level;
                    paid = c;
                    hd = w;
                    syn = t;
                    end = j;
                    prefix |= (1u << j);
                    j = 1;
                } else {
                    ++j;
                }
            } else if (prefix != 0u) {
                const int i = first_set32(prefix);
                prefix &= (prefix - 1u);
                end = (prefix != 0u) ? first_set32(prefix) : m;
                const int key = s.order[i], a = key & 31;
                --level;
                paid -= (key >> 5);
                hd ^= (1u << a);
                syn ^= s.col32[a];
                j = i + 1;
            } else {
                break;
            }
        }
    }
}

__attribute__((noinline)) PLT_SCALAR_AVX2 static void leaf_high_rate(Heap &h, int p, int base, const L *q,
                                                                     int d, Word hd, H *key) noexcept {
    if (d == 32) {
        h.put(base, hd, p);
        const int rem = h.bound - base;
        if (rem <= 0)
            return;
        const Word live = live_mask32(q, rem);
        if (live == 0u)
            return;
        if ((live & (live - 1u)) == 0u) {
            const int j0 = first_set32(live);
            const int a0 = (q[j0] < 0) ? -static_cast<int>(q[j0]) : static_cast<int>(q[j0]);
            h.put(base + a0, hd ^ live, p);
            return;
        }
    } else {
        const bool odd0_fast = (parity32_swar(hd) != 0);
        if (!odd0_fast) {
            h.put(base, hd, p);
            const int rem = h.bound - base;
            if (rem <= 0)
                return;
            if (rem <= 127) {
                const Word live_half = live_mask32(q, (rem + 1) >> 1);
                if (live_half == 0u)
                    return;
                if ((live_half & (live_half - 1u)) == 0u) {
                    const int j0 = first_set32(live_half);
                    const int a0 = (q[j0] < 0) ? -static_cast<int>(q[j0]) : static_cast<int>(q[j0]);
                    if ((live_mask32(q, rem - a0) & ~(1u << j0)) == 0u)
                        return;
                }
            }
        } else {
            const int rem = h.bound - base;
            if (rem <= 0)
                return;
            const Word live = live_mask32(q, rem);
            if (live == 0u)
                return;
            if ((live & (live - 1u)) == 0u) {
                const int j0 = first_set32(live);
                const int a0 = (q[j0] < 0) ? -static_cast<int>(q[j0]) : static_cast<int>(q[j0]);
                h.put(base + a0, hd ^ live, p);
                return;
            }
        }
    }
    sort_abs_keys32(q, key);

    const int begin = (d == 31) ? 1 : 0;
    const Word pivot = begin ? (1u << (key[0] & 31u)) : 0u;
    const int weight = begin ? (key[0] >> 5u) : 0;
    const bool odd0 = begin && (parity32_swar(hd) != 0);
    if (odd0)
        hd ^= pivot;
    if (begin && odd0)
        h.put(base + weight, hd, p);

    int max_end = 32;
    const int init_rem = h.bound - base;
    while (max_end > begin && static_cast<int>(key[max_end - 1] >> 5u) >= init_rem)
        --max_end;

    Word active = 0u;
    int i = begin, end = max_end, c = base;
    bool odd = odd0;
    // Cancelling a parity correction takes another flip, which costs at
    // least the pivot weight. The corrected cost bounds all descendants.
    for (;;) {
        if (i < end && c + static_cast<int>(key[i] >> 5u) + (odd ? 0 : weight) < h.bound) {
            const int b = c + (key[i] >> 5u);
            const Word w = hd ^ pivot ^ (1u << (key[i] & 31u));
            h.put(b + (odd ? 0 : weight), w, p);
            if (i > begin && b + static_cast<int>(key[begin] >> 5u) + (odd ? weight : 0) < h.bound) {
                active |= (1u << i);
                end = i;
                i = begin;
                c = b;
                hd = w;
                odd = !odd;
            } else {
                ++i;
            }
        } else if (active != 0u) {
            i = first_set32(active);
            active &= (active - 1u);
            hd ^= pivot ^ (1u << (key[i] & 31u));
            odd = !odd;
            c -= (key[i] >> 5u);
            ++i;
            end = (active != 0u) ? first_set32(active) : 32;
        } else {
            break;
        }
    }
}

// ============================================================================
// 4. Multi-Family Fast Clean-Channel Hard-Inverse + 1/2-Flip Rescue (< 0.65 us)
// ============================================================================

// ============================================================================

// A carry is valid until the next subtree at its own depth replaces it.
// Cache expanded top-level paths across regenerations, independent of leaf scratch.

// The packed stream is little endian, including its partial final byte.
static inline Word encode_carry(const SubcodeFamily &fam, int d, Word v) {
    if (!v)
        return 0;
    if (d == 2 || d == 3 || d == 12)
        return plotkin_wire::form(plotkin_wire::rows(d), v);
    auto &g = fam.enc_nib;
    Word w = g[0][v & 15] ^ g[1][v >> 4 & 15];
    if (d > 8)
        w ^= g[2][v >> 8 & 15] ^ g[3][v >> 12 & 15];
    if (d > 16)
        w ^= g[4][v >> 16 & 15] ^ g[5][v >> 20 & 15];
    if (d > 24)
        w ^= g[6][v >> 24 & 15] ^ g[7][v >> 28];
    return w;
}
static inline void fold_carry(Word *w, int len) {
    if (len < 4) {
        plotkin_wire::fold(w, len);
        return;
    }
    for (int i = 0; i < len; i += 4) {
        Word a = w[i], b = w[i + 1], c = w[i + 2];
        w[i + 1] = a ^ b;
        w[i + 2] = c ^ a;
        w[i + 3] ^= (a ^ b) ^ c;
    }
    for (int h = 4; h < len; h *= 2)
        for (int a = 0; a < len; a += 2 * h)
            for (int i = a; i < a + h; i += 4) {
#if PLT_MODE == 0
                for (int k = i; k < i + 4; k++)
                    w[k + h] ^= w[k];
#else
                using Four = Word __attribute__((vector_size(16)));
                Four x, y;
                std::memcpy(&x, w + i, 16);
                std::memcpy(&y, w + i + h, 16);
                y ^= x;
                std::memcpy(w + i + h, &y, 16);
#endif
            }
}

// Retain the g outputs for the next child. Compute its sibling's f from the same
// registers before moving to the next parent. Source and both levels are disjoint.
#if PLT_MODE == 4 && defined(__clang__)
__attribute__((noinline))
#endif
static inline void descend64(L *mid, L *leaf, const L *src, const Word *carry) {
#if PLT_MODE == 3 || PLT_MODE == 2
    auto half = [&](int i) __attribute__((always_inline)) {
        auto a = _mm256_loadu_si256((const __m256i *)(src + i));
        auto b = _mm256_loadu_si256((const __m256i *)(src + 64 + i));
#if PLT_MODE == 3
        b = _mm256_mask_sub_epi8(b, carry[i >> 5], _mm256_setzero_si256(), b);
#else
        auto z = _mm256_setzero_si256();
        auto w = _mm256_set1_epi32(carry[i >> 5]);
        auto rep = _mm256_shuffle_epi8(
            w, _mm256_set_epi64x(0x303030303030303LL, 0x202020202020202LL, 0x101010101010101LL, 0));
        auto m = _mm256_cmpeq_epi8(z, _mm256_and_si256(rep, _mm256_load_si256((const __m256i *)kBitSign64)));
        b = _mm256_blendv_epi8(_mm256_sub_epi8(z, b), b, m);
#endif
        return _mm256_max_epi8(_mm256_set1_epi8(-127), _mm256_adds_epi8(a, b));
    };
    auto x = half(0), y = half(32);
    _mm256_storeu_si256((__m256i *)mid, x);
    _mm256_storeu_si256((__m256i *)(mid + 32), y);
    _mm256_storeu_si256((__m256i *)leaf, fbox256(x, y));
#elif PLT_MODE == 5
    for (int i = 0; i < 32; i += 16) {
        auto half = [&](int j) {
            auto b = sign8(wasm_v128_load(src + 64 + j), bits16(carry[j >> 5] >> (j & 16)));
            return wasm_i8x16_max(wasm_i8x16_splat(-127), wasm_i8x16_add_sat(wasm_v128_load(src + j), b));
        };
        V x = half(i), y = half(i + 32);
        wasm_v128_store(mid + i, x);
        wasm_v128_store(mid + i + 32, y);
        wasm_v128_store(leaf + i, f128(x, y));
    }
#elif PLT_MODE == 4 || PLT_MODE == 1
    for (int i = 0; i < 32; i += 16) {
        auto half = [&](int j) {
            unsigned w = carry[j >> 5] >> (j & 16);
#if PLT_MODE == 4
            auto rep = vcombine_u8(vdup_n_u8(w), vdup_n_u8(w >> 8));
            auto mask = vreinterpretq_s8_u8(vtstq_u8(rep, vreinterpretq_u8_s8(vld1q_s8(kBitSign64))));
            auto b = vsubq_s8(veorq_s8(vld1q_s8(src + 64 + j), mask), mask);
            return vmaxq_s8(vdupq_n_s8(-127), vqaddq_s8(vld1q_s8(src + j), b));
#else
            auto rep = _mm_shuffle_epi8(_mm_set1_epi16(w), _mm_set_epi64x(0x101010101010101LL, 0));
            auto m = _mm_cmpeq_epi8(_mm_setzero_si128(),
                                    _mm_and_si128(rep, _mm_load_si128((const __m128i *)kBitSign64)));
            auto b = _mm_loadu_si128((const __m128i *)(src + 64 + j));
            b = _mm_blendv_epi8(_mm_sub_epi8(_mm_setzero_si128(), b), b, m);
            return _mm_max_epi8(_mm_set1_epi8(-127),
                                _mm_adds_epi8(_mm_loadu_si128((const __m128i *)(src + j)), b));
#endif
        };
        auto x = half(i), y = half(i + 32);
#if PLT_MODE == 4
        vst1q_s8(mid + i, x);
        vst1q_s8(mid + i + 32, y);
        vst1q_s8(leaf + i, fbox_neon(x, y));
#else
        _mm_storeu_si128((__m128i *)(mid + i), x);
        _mm_storeu_si128((__m128i *)(mid + i + 32), y);
        _mm_storeu_si128((__m128i *)(leaf + i), fbox128(x, y));
#endif
    }
#else
    upper_block_words(mid, src, 64, carry);
    lower_block(leaf, mid, 32);
#endif
}

// General 32-way scorer for non-systematic generators. Lane i represents
// the i-th linear combination of the first five rows. The caller supplies
// one column sign mask per symbol and the XOR offset of the coset.
static inline void score_group(const Word *cols, const L *q, Word offset, H *costs) {
#if PLT_MODE == 3
    __m512i total = _mm512_setzero_si512();
    for (int j = 0; j < 32; j++) {
        Word e = cols[j] ^ (0u - (((offset >> j) & 1u) ^ (q[j] < 0)));
        total = _mm512_mask_add_epi16(total, e, total, _mm512_set1_epi16(std::abs(int(q[j]))));
    }
    _mm512_storeu_si512(costs, total);
#elif PLT_MODE == 2
    auto mask =
        _mm256_set_epi16(-32768, 16384, 8192, 4096, 2048, 1024, 512, 256, 128, 64, 32, 16, 8, 4, 2, 1);
    for (int i = 0; i < 32; i += 16) {
        auto sum = _mm256_setzero_si256();
        for (int j = 0; j < 32; j++) {
            Word e = cols[j] ^ (0u - (((offset >> j) & 1u) ^ (q[j] < 0)));
            auto empty =
                _mm256_cmpeq_epi16(_mm256_and_si256(_mm256_set1_epi16(e >> i), mask), _mm256_setzero_si256());
            sum = _mm256_add_epi16(sum, _mm256_andnot_si256(empty, _mm256_set1_epi16(std::abs(int(q[j])))));
        }
        _mm256_storeu_si256((__m256i *)(costs + i), sum);
    }
#elif PLT_MODE != 0
    alignas(16) static constexpr H bits[] = {1, 2, 4, 8, 16, 32, 64, 128};
    for (int i = 0; i < 32; i += 8) {
#if PLT_MODE == 1
        auto sum = _mm_setzero_si128();
#elif PLT_MODE == 4
        auto sum = vdupq_n_u16(0);
#else
        V sum = wasm_i16x8_splat(0);
#endif
        for (int j = 0; j < 32; j++) {
            Word e = (cols[j] ^ (0u - (((offset >> j) & 1u) ^ (q[j] < 0)))) >> i;
            int mag = std::abs(int(q[j]));
#if PLT_MODE == 1
            auto zero = _mm_cmpeq_epi16(
                _mm_and_si128(_mm_set1_epi16(e), _mm_load_si128((const __m128i *)bits)), _mm_setzero_si128());
            sum = _mm_add_epi16(sum, _mm_andnot_si128(zero, _mm_set1_epi16(mag)));
#elif PLT_MODE == 4
            auto m = vtstq_u16(vdupq_n_u16(e), vld1q_u16(bits));
            sum = vaddq_u16(sum, vandq_u16(m, vdupq_n_u16(mag)));
#else
            V m =
                wasm_i16x8_ne(wasm_v128_and(wasm_i16x8_splat(e), wasm_v128_load(bits)), wasm_i16x8_splat(0));
            sum = wasm_i16x8_add(sum, wasm_v128_and(m, wasm_i16x8_splat(mag)));
#endif
        }
        std::memcpy(costs + i, &sum, 16);
    }
#else
    for (int i = 0; i < 32; i++) {
        int c = 0;
        for (int j = 0; j < 32; j++)
            if ((((cols[j] >> i) ^ (offset >> j)) & 1u) != (q[j] < 0))
                c += std::abs(int(q[j]));
        costs[i] = c;
    }
#endif
}

static inline size_t slab_bytes(const PltCompiledPlan &p, const PltProfileConfig &cfg, int j, int cap) {
    size_t bytes = 0;
    if (cfg.pack_carry && j) {
        for (int b = 1 << j; b < p.blocks; b += 2 << j)
            bytes = bounded_max(bytes, size_t(p.packed_size(b, j)) * cfg.cap_at(b, cfg.L));
    } else
        bytes = size_t(4 << j) * cap;
    return (bytes + 7) & ~size_t(7);
}
static size_t compute_layout_impl(const PltCompiledPlan &plan, const PltProfileConfig &cfg,
                                  PltLayoutInfo &out) noexcept {
    PLT_CHECK(cfg.L >= 1 && cfg.L <= kMaxBeamL);
    const int mother = plan.mother;
    const int L = cfg.L;
    const int depth = plan.tree_depth;
    const bool use_u8_parent = (L <= 256);

    static_assert(sizeof(Ebch32DualBasis) == 1856u, "Ebch32DualBasis exact budget");
    static_assert(sizeof(SubcodeFamily) == 896u, "SubcodeFamily exact budget");
    static_assert(sizeof(SimplexK23Book) == 64u, "SimplexK23Book exact budget");
    static_assert(sizeof(Bv10CodeBook) == 512u, "Bv10CodeBook exact budget");
    static_assert(sizeof(PltCompiledPlan) <= 464u, "PltCompiledPlan size audit");
    static_assert(sizeof(PltProfileConfig) <= 256u, "PltProfileConfig size audit");
    static_assert(sizeof(PltVerifyState) <= 384u, "PltVerifyState size audit");
    const int max_pool = (cfg.look_mode > 0 && cfg.pool_cap > L) ? cfg.pool_cap : L;
    PLT_CHECK(max_pool >= L && max_pool <= kMaxBeamL);

    std::memset(out.depth_cap, 0, sizeof(out.depth_cap));
    for (int j = 0; j < depth; ++j)
        out.depth_cap[j] = 1u;
    for (int b = 1; b < plan.blocks; ++b) {
        const int dj = first_set32(static_cast<unsigned>(b));
        const int cb = cfg.cap_at(b, L);
        PLT_CHECK(plan.dim[b] || cb == L);
        if (cb > static_cast<int>(out.depth_cap[dj])) {
            out.depth_cap[dj] = static_cast<uint16_t>(cb);
        }
    }

    size_t raw_right_b = 0;
    size_t raw_edge_b = 0;
    const size_t edge_elem = use_u8_parent ? sizeof(uint8_t) : sizeof(uint16_t);
    for (int j = 0; j < depth; ++j) {
        raw_right_b += slab_bytes(plan, cfg, j, out.depth_cap[j]);
        raw_edge_b += (size_t(out.depth_cap[j]) * edge_elem + 7) & ~size_t(7);
    }
    const size_t right_b = (raw_right_b + 63u) & ~size_t(63u);
    const size_t edge_b = (raw_edge_b + 63u) & ~size_t(63u);

    constexpr size_t base_tbl_b = 3584; // Charge the native ABI on wasm32 as well.
    static_assert(sizeof(SubcodeCatalog) + sizeof(plotkin_wire::Plan) + sizeof(PltCompiledPlan) +
                      sizeof(PltProfileConfig) <=
                  base_tbl_b);
    const size_t extra_fam_b = 0, special_b = 0;
    const size_t act_tbl_b = base_tbl_b + extra_fam_b + special_b;
    const size_t in_llr_b = (static_cast<size_t>(plan.n) + 63u) & ~size_t(63u);
    const size_t align_b = 64u;
    const size_t caller_out = 256u;
    const size_t live_ver_b = 192u;
    const size_t stk_b = 2560u; // Verified from the release .ci call paths plus headroom.
    const size_t fixed_over = align_b + act_tbl_b + in_llr_b + caller_out + live_ver_b + stk_b;

    const size_t state_b =
        704u + (cfg.pack_carry
                    ? 64 + mother / 8
                    : 0); // Arena-resident SlabTree (0..383) + PltLayoutInfo (384..575) + Heap (576..703)!
    const size_t hits_b = (static_cast<size_t>(max_pool) * sizeof(Hit) + 63u) & ~size_t(63u);
    const size_t aux_union_b = 2048u;
    const size_t n_pre = (cfg.stage1_l > 0 || cfg.stage0_sc) ? static_cast<size_t>(kMaxPreDedup) : 2u;
    const size_t pre_dedup_b = (n_pre * static_cast<size_t>(plan.msg_bytes) + 63u) & ~size_t(63u);
    const size_t cost_b = ((static_cast<size_t>(L) + 1) & ~size_t(1)) * sizeof(int);
    const size_t idx_b = (128u + static_cast<size_t>(max_pool) + 4u) * sizeof(uint16_t);
    const size_t core_scr_b =
        state_b + (((hits_b + aux_union_b + pre_dedup_b + cost_b + idx_b) + 63u) & ~size_t(63u));
    const size_t look_b =
        (cfg.look_mode > 0)
            ? ((static_cast<size_t>(mother) + 288u + static_cast<size_t>(L) * sizeof(uint64_t) + 63u) &
               ~size_t(63u))
            : 0u;
    const size_t scratch_b = core_scr_b + look_b;

    const size_t limit_bytes = cfg.low_ram_32k ? 32768u : 524288u;

    int chunk = smaller(cfg.max_chunk, smaller(mother >> 1, 512));
    if (chunk < 32)
        chunk = 32;
    int p2 = 32;
    while ((p2 << 1) <= chunk)
        p2 <<= 1;
    chunk = p2;

    const size_t pad_root_b = (plan.n == mother) ? 0u : static_cast<size_t>(mother);
    const size_t root_b = (pad_root_b + static_cast<size_t>(mother >> 1) + 63u) & ~size_t(63u);
    size_t sub_llr_b = 0, mut_need = 0;

    for (;;) {
        const size_t raw_sub =
            (static_cast<size_t>(2 * chunk - 32) * static_cast<size_t>(L) + 63u) & ~size_t(63u);
        sub_llr_b = (raw_sub < 2048u) ? 2048u : raw_sub; // >= 2,048 B for 8-slot unpacked-prefix msg_cache!
        mut_need = root_b + sub_llr_b + right_b + edge_b + scratch_b;
        if (chunk == 32 || (mut_need + fixed_over) <= limit_bytes) {
            break;
        }
        chunk >>= 1;
    }

    out.root_bytes = root_b;
    out.subtree_llr_bytes = sub_llr_b;
    out.right_slab_bytes = right_b;
    out.edge_slab_bytes = edge_b;
    out.scratch_bytes = scratch_b;
    out.dedup_retry_bytes = pre_dedup_b;
    out.mutable_need = mut_need;
    out.arena_align_bytes = align_b;
    out.base_table_bytes = base_tbl_b;
    out.extra_family_bytes = extra_fam_b;
    out.special_leaf_bytes = special_b;
    out.active_table_bytes = act_tbl_b;
    out.input_llr_bytes = in_llr_b;
    out.caller_output_bytes = caller_out;
    out.live_verifier_bytes = live_ver_b;
    out.stack_budget_bytes = stk_b;
    out.total_workspace_bytes = mut_need + fixed_over;
    out.chunk = chunk;
    out.tree_depth = depth;
    out.parent_u8 = use_u8_parent;
    return out.total_workspace_bytes;
}

__attribute__((noinline)) static void small_costs(const L *q, S *a) {
#if PLT_MODE == 3 || PLT_MODE == 2
    _mm256_storeu_si256((__m256i *)a,
                        _mm256_add_epi16(_mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)q)),
                                         _mm256_cvtepi8_epi16(_mm_loadu_si128((const __m128i *)(q + 16)))));
#elif PLT_MODE == 5
    auto x = wasm_v128_load(q), y = wasm_v128_load(q + 16);
    wasm_v128_store(a, wasm_i16x8_add(wasm_i16x8_extend_low_i8x16(x), wasm_i16x8_extend_low_i8x16(y)));
    wasm_v128_store(a + 8, wasm_i16x8_add(wasm_i16x8_extend_high_i8x16(x), wasm_i16x8_extend_high_i8x16(y)));
#elif PLT_MODE == 4
    q = neon_source(q);
    auto x = vld1q_s8(q), y = vld1q_s8(q + 16);
    vst1q_s16(a, vaddl_s8(vget_low_s8(x), vget_low_s8(y)));
    vst1q_s16(a + 8, vaddl_high_s8(x, y));
#else
    for (int j = 0; j < 16; j++)
        a[j] = int(q[j]) + q[j + 16];
#endif
}

// Bounded-weight fallback for low-ranked parents.
__attribute__((noinline)) static void tail_pairs(Heap &h, int p, int base, const L *q, int d, Word hd,
                                                 const SubcodeFamily &fam) {
    unsigned syn = fam.invert(hd) >> d;
    if (!syn)
        h.put(base, hd, p);
    int rem = h.bound - base;
    if (rem <= 0)
        return;
    Word live = live_mask32(q, rem);
    int sh = d - 16;
    auto match = [&](unsigned x) -> Word {
#if PLT_MODE == 3
        const H *data = fam.inv_hi;
        int shift = sh;
        PLT_BARRIER("" : "+r"(data), "+r"(shift), "+r"(x));
        auto col = _mm512_srl_epi16(_mm512_loadu_si512(data), _mm_cvtsi32_si128(shift));
        Word m = _cvtmask32_u32(_mm512_cmpeq_epi16_mask(col, _mm512_set1_epi16(short(x))));
        PLT_BARRIER("" : "+r"(m));
        return m;
#elif PLT_MODE == 4 || PLT_MODE == 5
        // For d <= 26 the high six bits identify at most one column.
        // For shorter checks, tabulate the four projections of those bits.
        struct Masks {
            U position[64]{};
            Word bucket[32]{};
            constexpr Masks() {
                for (int j = 0; j < 32; j++) {
                    unsigned col = plotkin_wire::inverse(1u << j) >> 26;
                    position[col] = j;
                    for (int k = 1; k <= 4; k++)
                        bucket[col >> k] |= 1u << j;
                }
            }
        };
        static constexpr Masks masks;
        if (d >= 27)
            return x >= (1u << (31 - d)) ? masks.bucket[x] : 0;
        unsigned j = masks.position[x >> (26 - d)];
        return (unsigned(fam.inv_hi[j] >> sh) == x) ? 1u << j : 0;
#else
        Word out = 0;
        for (Word u = live; u; u &= u - 1) {
            int j = first_set32(u);
            if (unsigned(fam.inv_hi[j] >> sh) == x)
                out |= 1u << j;
        }
        return out;
#endif
    };
    if (parity32_swar(hd)) {
        for (Word u = match(syn) & live; u; u &= u - 1) {
            int j = first_set32(u);
            h.put(base + std::abs(int(q[j])), hd ^ (1u << j), p);
        }
    } else {
        for (Word u = live; u;) {
            int j = first_set32(u);
            u &= u - 1;
            Word v = match(syn ^ (fam.inv_hi[j] >> sh)) & u;
            if (!v)
                continue;
            int c = base + std::abs(int(q[j]));
            for (; v; v &= v - 1) {
                int k = first_set32(v);
                h.put(c + std::abs(int(q[k])), hd ^ (1u << j) ^ (1u << k), p);
            }
        }
    }
}

#if PLT_MODE == 4
__attribute__((noinline)) static Word pass_small(const S *a, int cut) {
    auto t = vdupq_n_s16(cut);
    auto x = vcgtq_s16(vabsq_s16(vld1q_s16(a)), t);
    auto y = vcgtq_s16(vabsq_s16(vld1q_s16(a + 8)), t);
    auto m = vandq_u8(vcombine_u8(vmovn_u16(x), vmovn_u16(y)), vld1q_u8((const U *)kBitSign64));
    m = vpaddq_u8(m, m);
    m = vpaddq_u8(m, m);
    m = vpaddq_u8(m, m);
    return vgetq_lane_u16(vreinterpretq_u16_u8(m), 0);
}
#elif PLT_MODE == 5
static Word pass_small(const S *a, int cut) {
    auto live = [&](int i) {
        return wasm_i16x8_bitmask(
            wasm_i16x8_gt(wasm_i16x8_abs(wasm_v128_load(a + i)), wasm_i16x8_splat(cut)));
    };
    return live(0) | (live(8) << 8);
}
#elif PLT_MODE == 3
__attribute__((noinline)) static Word pass_small(const S *a, int cut) {
    auto mag = _mm256_abs_epi16(_mm256_loadu_si256((const __m256i *)a));
    return _mm256_cmpgt_epi16_mask(mag, _mm256_set1_epi16(cut));
}
#endif
struct SlabTree {
    const PltCompiledPlan *plan = nullptr;
    const PltProfileConfig *cfg = nullptr;
    PltCounters *prof = nullptr;
    PltLossObserver *obs = nullptr;
    int truth_slot = -1;

    bool stop_at_b1 = true;
    bool parent_u8 = true;
    bool prev_odd_zero = false;
    uint8_t ties_left = 0;
    int chunk = 32;
    int base_chunk = 32;
    int max_l = 64;
    int max_pool = 64;
    int tree_depth = 4;
    uint16_t parents[2] = {1, 1};
    // Hit storage only needed during binding.
    size_t sub_llr_bytes = 0;
    int cur_tail = 2;
    int cur_win = 108;
    bool costs_sorted = true;
    int cur_chase = 3;
    int cur_weak = 2;
    uint64_t skip_frozen_mask = 0ULL;
    uint16_t depth_cap[6] = {};

    const L *root = nullptr;
    L *pad_root = nullptr;
    L *regen_tmp = nullptr;
    L *sub_llr = nullptr;
    U *right[6] = {};
    U *packed_scratch = nullptr;
    uint8_t *edge_u8[6] = {};
    uint16_t *edge_u16[6] = {};
    Hit *hits = nullptr;
    U *aux_buf = nullptr;
    U *pre_dedup = nullptr;
    int *cost = nullptr;
    uint16_t *heap_head = nullptr;
    uint16_t *sel_idx = nullptr;
    uint16_t *heap_link = nullptr;
    U *look_buf = nullptr;
    Heap *heap_obj = nullptr;

    int cap = 1;
    int count = 1;

    void bind(const PltCompiledPlan &pl, const PltProfileConfig &cf, const PltLayoutInfo &lay, U *arena,
              PltCounters *pr, PltLossObserver *ob) noexcept {
        plan = &pl;
        cfg = &cf;
        prof = pr;
        obs = ob;
        stop_at_b1 = cf.use_final_pool && (pl.dim[0] == 32);
        parent_u8 = lay.parent_u8;
        prev_odd_zero = false;
        chunk = lay.chunk;
        base_chunk = lay.chunk;
        max_l = cf.L;
        max_pool = (cf.look_mode > 0 && cf.pool_cap > cf.L) ? cf.pool_cap : cf.L;
        tree_depth = lay.tree_depth;
        sub_llr_bytes = lay.subtree_llr_bytes;
        cur_win = cf.window_ticks;
        cur_chase = cf.chase_order;
        cur_weak = cf.weak_chase_order;
        cur_tail = cf.tail_chase_order;
        skip_frozen_mask = 0ULL;
        std::memcpy(depth_cap, lay.depth_cap, sizeof(depth_cap));

        U *p = arena + 704u +
               (cf.pack_carry ? 64 + pl.mother / 8
                              : 0); // 0..703 B reserved for arena-resident SlabTree + PltLayoutInfo + Heap!
        heap_obj = reinterpret_cast<Heap *>(arena + 576u);
        packed_scratch = arena + 736u;
        const size_t pad_b = (pl.n == pl.mother) ? 0u : static_cast<size_t>(pl.mother);
        pad_root = (pad_b > 0u) ? reinterpret_cast<L *>(p) : nullptr;
        regen_tmp = reinterpret_cast<L *>(p + pad_b);
        p += lay.root_bytes;

        sub_llr = reinterpret_cast<L *>(p);
        p += lay.subtree_llr_bytes;

        U *rp = p;
        for (int j = 0; j < tree_depth; ++j) {
            right[j] = rp;
            rp += slab_bytes(pl, cf, j, depth_cap[j]);
        }
        p += lay.right_slab_bytes;

        U *ep = p;
        for (int j = 0; j < tree_depth; ++j) {
            if (parent_u8) {
                edge_u8[j] = ep;
                edge_u16[j] = nullptr;
                ep += (size_t(depth_cap[j]) + 7) & ~size_t(7);
            } else {
                edge_u8[j] = nullptr;
                edge_u16[j] = reinterpret_cast<uint16_t *>(ep);
                ep += (size_t(depth_cap[j]) * 2 + 7) & ~size_t(7);
            }
        }
        p += lay.edge_slab_bytes;

        const size_t hits_bytes = (static_cast<size_t>(max_pool) * sizeof(Hit) + 63u) & ~size_t(63u);
        const size_t aux_b = 2048u;
        const size_t n_pre = (cf.stage1_l > 0 || cf.stage0_sc) ? static_cast<size_t>(kMaxPreDedup) : 2u;
        const size_t pre_b = (n_pre * static_cast<size_t>(pl.msg_bytes) + 63u) & ~size_t(63u);
        const size_t cost_b = ((static_cast<size_t>(max_l) + 1) & ~size_t(1)) * sizeof(int);
        const size_t idx_b = (128u + static_cast<size_t>(max_pool) + 4u) * sizeof(uint16_t);
        const size_t core_scratch_b = ((hits_bytes + aux_b + pre_b + cost_b + idx_b) + 63u) & ~size_t(63u);
        hits = reinterpret_cast<Hit *>(p);
        aux_buf = p + hits_bytes;
        pre_dedup = aux_buf + aux_b;
        cost = reinterpret_cast<int *>(pre_dedup + pre_b);
        heap_head = reinterpret_cast<uint16_t *>(cost + ((max_l + 1) & ~1));
        heap_link = heap_head + 128;
        sel_idx = heap_link; // Heap links expire before survivor selection.
        PLT_CHECK(!(reinterpret_cast<uintptr_t>(aux_buf) & 63));
        PLT_CHECK(!((reinterpret_cast<uintptr_t>(heap_head) | reinterpret_cast<uintptr_t>(cost) |
                     reinterpret_cast<uintptr_t>(hits)) &
                    7));
        look_buf = (cf.look_mode > 0) ? (p + core_scratch_b) : nullptr;
    }

    inline L *level(int t) noexcept {
        return sub_llr + static_cast<size_t>(t - 32) * static_cast<size_t>(cap);
    }

    inline int get_edge(int j, int slot) const noexcept {
        return parent_u8 ? static_cast<int>(edge_u8[j][slot]) : static_cast<int>(edge_u16[j][slot]);
    }

    inline void set_edge(int j, int slot, int val) noexcept {
        if (parent_u8)
            edge_u8[j][slot] = static_cast<uint8_t>(val);
        else
            edge_u16[j][slot] = static_cast<uint16_t>(val);
    }

    inline int osd_order_for_parent(int i, int b) const noexcept {
        if (cap == 1)
            return 1;
        const int next_b = (b + 1 < plan->blocks) ? (b + 1) : (plan->blocks - 1);
        const int c3 = (cfg->tier_o3_cap > 0) ? cfg->tier_o3_cap : ((cfg->cap_at(next_b, cap) + 1) >> 1);
        if (i < c3)
            return cur_chase;
        if (cfg->tier_o2_cap > 0 && i >= cfg->tier_o2_cap)
            return cur_tail;
        return cur_weak;
    }

    // PACK_CARRY=3. Right siblings are immutable until their left half closes.
    // Store the first leaf index at each live depth. The j=0 vector path stays raw.
    __attribute__((noinline)) void store_pack(int depth, int id, Word *words) const {
        const int half = 1 << depth, base = packed_scratch[depth - 32];
        int stride = plan->packed_size(base, depth);
        U *out = right[depth] + id * stride;
        if (stride == 4 * half) {
            std::memcpy(out, words, stride);
            return;
        }
        fold_carry(words, half);
        uint64_t buf = 0;
        int bits = 0;
        for (int j = 0; j < half; j++) {
            const int d = plan->dim[j + base];
            if (!d)
                continue;
            Word v = plotkin_wire::extract(d, words[j]);
            PLT_CHECK(!(v & ~low_mask(d)));
            buf |= uint64_t(v) << bits;
            bits += d;
            if (bits >= 32) {
                std::memcpy(out, &buf, 4);
                out += 4;
                buf >>= 32;
                bits -= 32;
            }
        }
        if (bits)
            std::memcpy(out, &buf, (bits + 7) / 8);
    }
    __attribute__((noinline)) const Word *load_pack(int depth, int id) const {
        const int half = 1 << depth, base = packed_scratch[depth - 32];
        Word *words = reinterpret_cast<Word *>(packed_scratch) + (half - 2);
        int stride = plan->packed_size(base, depth);
        const U *in = right[depth] + id * stride;
        if (stride == 4 * half)
            return reinterpret_cast<const Word *>(in);
        if (reinterpret_cast<int16_t *>(packed_scratch - 24)[depth] == id)
            return words;
        reinterpret_cast<int16_t *>(packed_scratch - 24)[depth] = id;

        // bounded last read so replay never consumes another slot's bits.
        uint64_t buf = 0;
        int bits = 0;
        for (int j = 0; j < half; j++) {
            int d = plan->dim[j + base];
            if (!d) {
                words[j] = 0;
                continue;
            }
            if (bits < d) {
                Word x = 0;
                int take = smaller(4, stride);
                if (take == 4)
                    std::memcpy(&x, in, 4);
                else
                    std::memcpy(&x, in, take);
                buf |= uint64_t(x) << bits;
                in += take;
                stride -= take;
                bits += 32;
            }
            words[j] = encode_carry(plan->catalog->base.fam, d, Word(buf) & low_mask(d));
            buf >>= d;
            bits -= d;
        }
        fold_carry(words, half);
        return words;
    }
    inline const Word *carry(int j, int id) const {
        if (j && cfg->pack_carry)
            return load_pack(j, id);
        return reinterpret_cast<const Word *>(right[j] + (id << (2 + j)));
    }

    __attribute__((noinline)) int join_carry(U *dst, const Hit &a, int depth) noexcept {
        int id = a.parent;
        std::memcpy(dst, &a.word, 4);
        for (int j = 0; j < depth; ++j) {
            const int len = 4 << j;
            const U *r = reinterpret_cast<const U *>(carry(j, id));
            if (j == 0) {
                Word rw = 0u;
                std::memcpy(&rw, r, 4);
                rw ^= a.word;
                std::memcpy(dst + 4, &rw, 4);
            } else {
                xor_bytes_fast(dst + len, dst, r, len);
            }
            id = get_edge(j, id);
        }
        return id;
    }

    inline void complete_b1_folded(Word *x_words, int slot, Word w0 = 0u) const noexcept {
        U *dst = reinterpret_cast<U *>(x_words);
        x_words[0] = w0;
        int id = slot;
        for (int j = 0; j < tree_depth; ++j) {
            const int len = 4 << j;
            const U *r = reinterpret_cast<const U *>(carry(j, id));
            xor_bytes_fast(dst + len, dst, r, len);
            id = get_edge(j, id);
        }
    }

    inline void complete_b0_folded(Word *x_words, int k) const noexcept {
        const Hit &a = hits[sel_idx[k]];
        complete_b1_folded(x_words, a.parent, a.word);
    }

    __attribute__((noinline)) void regenerate(int off) noexcept {
        const int mother = plan->mother;
        const L *shared_in = root;
        int t_first = mother >> 1;
        while (t_first > chunk && (off & t_first) != 0) {
            lower_block(regen_tmp, shared_in, t_first);
            shared_in = regen_tmp;
            t_first >>= 1;
        }

        if (t_first == chunk && (off & chunk) != 0) {
            L *out0 = level(chunk);
            lower_block(out0, shared_in, chunk);
            for (int i = 1; i < count; ++i) {
                std::memcpy(out0 + i * chunk, out0, static_cast<size_t>(chunk));
            }
            return;
        }

        const int j_first = first_set32(static_cast<unsigned>(t_first)) - 5;
        L *ab = reinterpret_cast<L *>(aux_buf);
        auto pyr_at = [&](int j) noexcept -> L * { return ab + (2048 - (64 << j)); };
        int *pyr_anc = reinterpret_cast<int *>(aux_buf + 1984);
        int *path = reinterpret_cast<int *>(aux_buf + 2016);
        for (int j = 0; j < 6; ++j) {
            PLT_BARRIER("" : "+r"(j));
            pyr_anc[j] = -1;
        }
        int prev_chunk_anc = -1;
        L *prev_out = nullptr;

        // Only live paths enter regenerate. Stable counting passes from
        // fine to coarse group identical ancestors without moving any LLR
        // or changing the order in which the next leaf sees its parents.
        U *perm = reinterpret_cast<U *>(hits), *tmp = perm + cap, *anc = tmp + cap;
        bool group = cfg->pack_carry && cap <= 255 && count >= 6 && t_first > chunk;
        if (group) {
            for (int i = 0; i < count; i++)
                perm[i] = anc[i] = i;
            U *bucket = reinterpret_cast<U *>(heap_head);
            for (int tc = chunk; tc <= t_first; tc <<= 1) {
                if (off & tc)
                    continue;
                const int j = first_set32(tc) - 5;
                if (tc > chunk) {
                    std::memset(bucket, 0, cap);
                    for (int i = 0; i < count; i++)
                        ++bucket[anc[i]];
                    int at = 0;
                    for (int j0 = 0; j0 < cap; j0++) {
                        int z = bucket[j0];
                        bucket[j0] = at;
                        at += z;
                    }
                    for (int i = 0; i < count; i++) {
                        int k = perm[i];
                        tmp[bucket[anc[k]]++] = k;
                    }
                    U *t = perm;
                    perm = tmp;
                    tmp = t;
                }
                if (tc < t_first)
                    for (int i = 0; i < count; i++)
                        anc[i] = get_edge(j, anc[i]);
            }
        }
        for (int pos = 0; pos < count; pos++) {
            int i = group ? perm[pos] : pos;
            int id = i;
            int finest_anc = -1;
            for (int tc = chunk; tc <= t_first; tc <<= 1) {
                if ((off & tc) == 0) {
                    const int j = first_set32(static_cast<unsigned>(tc)) - 5;
                    path[j] = id;
                    if (finest_anc < 0)
                        finest_anc = id;
                    id = get_edge(j, id);
                }
            }

            L *out_i = level(chunk) + i * chunk;
            if (finest_anc == prev_chunk_anc && prev_out != nullptr) {
                std::memcpy(out_i, prev_out, static_cast<size_t>(chunk));
                continue;
            }
            prev_chunk_anc = finest_anc;
            prev_out = out_i;

            if (t_first == chunk) {
                upper_block_words(out_i, shared_in, chunk, carry(j_first, path[j_first]));
                continue;
            }

            int anc_tag = path[j_first];
            L *p_first = pyr_at(j_first);
            if (pyr_anc[j_first] != anc_tag) {
                upper_block_words(p_first, shared_in, t_first, carry(j_first, anc_tag));
                pyr_anc[j_first] = anc_tag;
            }
            const L *cur_in = p_first;

            for (int tc = t_first >> 1; tc >= chunk; tc >>= 1) {
                const int j = first_set32(static_cast<unsigned>(tc)) - 5;
                if ((off & tc) == 0)
                    anc_tag = path[j];
                if (tc == chunk) {
                    if ((off & tc) != 0)
                        lower_block(out_i, cur_in, tc);
                    else
                        upper_block_words(out_i, cur_in, tc, carry(j, path[j]));
                } else {
                    L *pj = pyr_at(j);
                    if (pyr_anc[j] != anc_tag) {
                        if ((off & tc) != 0)
                            lower_block(pj, cur_in, tc);
                        else
                            upper_block_words(pj, cur_in, tc, carry(j, path[j]));
                        pyr_anc[j] = anc_tag;
                    }
                    cur_in = pj;
                }
            }
        }
    }

    __attribute__((noinline)) void descend(int off) noexcept {
        const uint64_t tc0 = prof ? now_ns_prof() : 0ULL;
        const int b = off >> 5;
        const bool skip_leaf32 =
            (((skip_frozen_mask >> static_cast<unsigned>(b)) & 1ULL) != 0ULL) && (obs == nullptr);
        const int low_pow = (off + 32) & -(off + 32);
        int t = (chunk < low_pow) ? chunk : low_pow;
        if (t == 32 && skip_leaf32) {
            if (prof)
                prof->ns_tree_combine += (now_ns_prof() - tc0);
            return;
        }
        if (t == chunk) {
            regenerate(off);
        } else if (t == 64 && !skip_leaf32) {
            for (int i = 0; i < count; i++)
                descend64(level(64) + 64 * i, level(32) + 32 * i, level(128) + 128 * get_edge(1, i),
                          carry(1, i));
            t = 32;
        } else if (t == 32) {
            upper_batch_t32(level(32), level(64), right[0], edge_u8[0], edge_u16[0], count, prev_odd_zero);
        } else {
            const int j = first_set32(static_cast<unsigned>(t)) - 5;
            L *dst_lvl = level(t);
            const L *src_lvl = level(t << 1);
            [[maybe_unused]] const int r_bytes = t >> 3;
            for (int i = 0; i < count; ++i) {
                upper_block_words(dst_lvl + i * t, src_lvl + get_edge(j, i) * (t << 1), t, carry(j, i));
            }
        }
        const int min_t = skip_leaf32 ? 64 : 32;
        for (t >>= 1; t >= min_t; t >>= 1) {
            lower_batch_parents(level(t), level(t << 1), t, count);
        }
        if (prof)
            prof->ns_tree_combine += (now_ns_prof() - tc0);
    }

#if PLT_MODE == 3
    __attribute__((noinline)) static void accumulate_barrier(const L *qf, int16_t *jb, int16_t *tb) {
        const auto v = _mm512_cvtepi8_epi16(_mm256_loadu_si256((const __m256i *)qf));
        const auto mag = _mm512_min_epi16(_mm512_abs_epi16(v), _mm512_set1_epi16(63));
        const auto lut = _mm512_permutexvar_epi16(_mm512_srli_epi16(mag, 1), _mm512_load_si512(kFineJac));
        const auto jac = _mm512_and_si512(
            _mm512_srlv_epi16(lut, _mm512_slli_epi16(_mm512_and_si512(mag, _mm512_set1_epi16(1)), 3)),
            _mm512_set1_epi16(255));
        _mm512_storeu_si512(jb, _mm512_add_epi16(jac, _mm512_loadu_si512(jb)));
        _mm512_storeu_si512(
            tb, _mm512_sub_epi16(_mm512_loadu_si512(tb), _mm512_min_epi16(v, _mm512_setzero_si512())));
    }
#endif

    __attribute__((noinline)) int fuse_frozen_barriers(int b, L *in_mut) noexcept {
        if (b <= 0 || cap < 11)
            return 0;
        const int depth = first_set32(static_cast<unsigned>(b));
        const int t = 32 << depth;

        const int nw = t >> 5;
        int m = 0;
        while (m < nw && (b - 1 - m) >= 0 && plan->dim[b - 1 - m] == 0)
            ++m;
        if (m == 0)
            return 0;

        const uint64_t tf0 = prof ? now_ns_prof() : 0ULL;
        const int mother = plan->mother;
        // The flow pyramid consumes 2*t-32 <= 2016 bytes. The last

        // At cap >= 11, ceil64(cap * sizeof(Hit)) is at least 128.
        L *flow = reinterpret_cast<L *>(aux_buf);                     // 0..2015 B
        int *path_arr = reinterpret_cast<int *>(aux_buf + 2016);      // 24 B (2016..2039 B)
        Word *x_L = reinterpret_cast<Word *>(heap_head);              // 128 B (0..127 B of 256 B heap_head)
        int16_t *J_acc = reinterpret_cast<int16_t *>(heap_head + 64); // 128 B (128..255 B of 256 B heap_head)
        int16_t *T_acc = reinterpret_cast<int16_t *>(
            hits); // 128 B (idle before h.init, cap >= 11 => hits_bytes >= 128 B!)
        const Word *kZeroWords32 = plan->catalog->base.zero;

        int cached_anc = -9;
        const int lg_2t = first_set32(static_cast<unsigned>(2 * t));

        for (int p = 0; p < count; ++p) {
            int anc = 0;
            if (depth == 0) {
                x_L[0] = 0u;
                anc = p;
            } else {
                const Hit h0{0, 0u, p};
                anc = join_carry(reinterpret_cast<U *>(x_L), h0, depth);
                x_L[0] =
                    0u; // Note: join_carry XORed a.word==0 into right[0], so x_L[0..nw-1] is exact x_L(p, 0)!
            }

            const L *psrc = nullptr;
            if (2 * t == mother) {
                psrc = root;
            } else if (2 * t <= chunk) {
                psrc = level(2 * t) + anc * (2 * t);
            } else {
                int cur = anc;
                for (int s = 2 * t; s < mother; s <<= 1) {
                    if ((b * 32) & s)
                        continue; // No parent edge on a right descent.
                    const int js = first_set32(static_cast<unsigned>(s)) - 5;
                    path_arr[js] = cur;
                    cur = get_edge(js, cur);
                }
                const int half = mother >> 1;
                const int anc_key =
                    (2 * t == half)
                        ? (((b * 32) & half) ? -2 : path_arr[first_set32(static_cast<unsigned>(half)) - 5])
                        : -9;
                if (anc_key != -9 && anc_key == cached_anc) {
                    psrc = regen_tmp;
                } else {
                    const L *in_p = root;
                    const int b_off = b * 32;
                    for (int s = half; s >= 2 * t; s >>= 1) {
                        const int js = first_set32(static_cast<unsigned>(s)) - 5;
                        const int rem = first_set32(static_cast<unsigned>(s)) - lg_2t;
                        L *out_p = ((rem & 1) != 0) ? flow : regen_tmp;
                        if ((b_off & s) != 0) {
                            lower_block(out_p, in_p, s);
                        } else {
                            upper_block_words(out_p, in_p, s, carry(js, path_arr[js]));
                        }
                        in_p = out_p;
                    }
                    cached_anc = anc_key;
                    psrc = regen_tmp;
                }
            }

            std::memset(J_acc, 0, 128u);
            std::memset(T_acc, 0, 128u);
            auto row = [&](int w) noexcept -> L * { return flow + 2 * (t - w); };

            for (int br = 0; br < 2; ++br) {
                if (br == 1) {
                    for (int qw = 0; qw < nw; ++qw)
                        x_L[qw] = ~x_L[qw];
                }
                upper_block_words(row(t), psrc, t, x_L);
                for (int r = 0; r < (m << 5); r += 32) {
                    int w = r ? (r & -r) : t;
                    if (r)
                        upper_block_words(row(w), row(2 * w), w, kZeroWords32);
                    for (; w > 32; w >>= 1)
                        lower_block(row(w >> 1), row(w), w >> 1);
                    const L *qf = row(32);
                    int16_t *jb = J_acc + br * 32;
                    int16_t *tb = T_acc + br * 32;
#if defined(__wasm_simd128__)
                    for (int j = 0; j < 32; j += 16) {
                        auto x = wasm_v128_load(qf + j);
                        auto neg = wasm_i8x16_neg(wasm_i8x16_min(x, wasm_i8x16_splat(0)));
                        auto mag = wasm_i8x16_abs(x);
                        auto z = wasm_i8x16_splat(0);
                        for (int h = 0; h < 64; h += 16)
                            z = wasm_v128_or(z, wasm_i8x16_swizzle(wasm_v128_load(kFineJac + h),
                                                                   wasm_i8x16_sub(mag, wasm_i8x16_splat(h))));
                        auto accum = [](S *out, v128_t val) {
                            wasm_v128_store(
                                out, wasm_i16x8_add(wasm_v128_load(out), wasm_u16x8_extend_low_u8x16(val)));
                            wasm_v128_store(out + 8, wasm_i16x8_add(wasm_v128_load(out + 8),
                                                                    wasm_u16x8_extend_high_u8x16(val)));
                        };
                        accum(jb + j, z);
                        accum(tb + j, neg);
                    }
#elif PLT_MODE == 3
                    accumulate_barrier(qf, jb, tb);
#elif PLT_MODE == 4
                    const auto tab = vld1q_u8_x4(kFineJac);
                    for (int j = 0; j < 32; j += 16) {
                        auto val = vld1q_s8(qf + j);
                        auto neg = vnegq_s8(vminq_s8(val, vdupq_n_s8(0)));
                        auto jac = vqtbl4q_u8(tab, vreinterpretq_u8_s8(vabsq_s8(val)));
                        vst1q_s16(jb + j, vreinterpretq_s16_u16(vaddw_u8(
                                              vreinterpretq_u16_s16(vld1q_s16(jb + j)), vget_low_u8(jac))));
                        vst1q_s16(jb + j + 8, vreinterpretq_s16_u16(vaddw_high_u8(
                                                  vreinterpretq_u16_s16(vld1q_s16(jb + j + 8)), jac)));
                        vst1q_s16(tb + j, vaddw_s8(vld1q_s16(tb + j), vget_low_s8(neg)));
                        vst1q_s16(tb + j + 8, vaddw_high_s8(vld1q_s16(tb + j + 8), neg));
                    }
#else
                    for (int j = 0; j < 32; ++j) {
                        const int v = static_cast<int>(qf[j]);
                        const int mag = (v < 0) ? -v : v;
                        jb[j] = static_cast<int16_t>(jb[j] + kFineJac[(mag < 63) ? mag : 63]);
                        if (v < 0)
                            tb[j] = static_cast<int16_t>(tb[j] + mag);
                    }
#endif
                }
            }

            L *q = in_mut + p * 32;
            L *q_new = reinterpret_cast<L *>(aux_buf);
            const int o_a = adjust_leaf32(q, false);
            int min_q5 = 16 * m;
#if PLT_MODE == 3
            if (m <= 6) {
                // Per-branch bound (1 + 6)*127*32 + 6*177 fits signed 16 bits.
                const auto x = _mm512_cvtepi8_epi16(_mm256_loadu_si256((const __m256i *)q));
                const auto zero = _mm512_setzero_si512();
                const auto t0 = _mm512_sub_epi16(_mm512_loadu_si512(T_acc), _mm512_min_epi16(x, zero));
                const auto t1 = _mm512_add_epi16(_mm512_loadu_si512(T_acc + 32), _mm512_max_epi16(x, zero));
                const auto a = _mm512_add_epi16(_mm512_slli_epi16(t0, 5), _mm512_loadu_si512(J_acc));
                const auto b1 = _mm512_add_epi16(_mm512_slli_epi16(t1, 5), _mm512_loadu_si512(J_acc + 32));
                const auto dt =
                    _mm512_srai_epi16(_mm512_add_epi16(_mm512_sub_epi16(b1, a), _mm512_set1_epi16(16)), 5);
                _mm256_storeu_si256((__m256i *)q_new,
                                    _mm512_cvtsepi16_epi8(_mm512_max_epi16(dt, _mm512_set1_epi16(-127))));
                min_q5 +=
                    _mm512_reduce_add_epi32(_mm512_madd_epi16(_mm512_min_epi16(a, b1), _mm512_set1_epi16(1)));
            } else
#endif
                for (int j = 0; j < 32; ++j) {
                    const int qj = static_cast<int>(q[j]);
                    const int l0 =
                        32 * (((qj < 0) ? -qj : 0) + static_cast<int>(T_acc[j])) + static_cast<int>(J_acc[j]);
                    const int l1 = 32 * (((qj > 0) ? +qj : 0) + static_cast<int>(T_acc[32 + j])) +
                                   static_cast<int>(J_acc[32 + j]);
                    min_q5 += (l0 < l1) ? l0 : l1;
                    int dt = (l1 - l0 + 16) >> 5;
                    if (dt > 127)
                        dt = 127;
                    else if (dt < -127)
                        dt = -127;
                    q_new[j] = static_cast<L>(dt);
                }
            const int n_a = adjust_leaf32(q_new, false);
            for (int j = 0; j < 32; j++) {
                PLT_BARRIER("" : "+r"(j));
                q[j] = q_new[j];
            }
            cost[p] = cost[p] + o_a - n_a + (min_q5 >> 5);
        }
        if (prof)
            prof->ns_fuse_frozen += (now_ns_prof() - tf0);
        return m;
    }

    __attribute__((noinline)) int eval_one_leaf_witness(int b_leaf, const L *yn, bool no_ge) noexcept {
        const int dn = plan->dim[b_leaf];
        if (dn == 0)
            return adjust_leaf32(yn, true);
        const int base_adj = adjust_leaf32(yn, false);
        if (dn == 32)
            return base_adj;
        PLT_BARRIER("" : "+r"(yn));

        const auto &cat = *plan->catalog;
        const auto &B = cat.base;

        if (dn == 1) {
            Word hd = 0u;
            int norm = 0;
            extract_hd_norm32(yn, hd, norm);
            const int c0 = quote_mask32(yn, hd);
            const int c1 = norm - c0;
            return base_adj + ((c0 < c1) ? c0 : c1);
        }
        if (plan->use_simplex_k23 && (dn == 2 || dn == 3)) {
            Word hd = 0u;
            int dummy = 0;
            extract_hd_norm32(yn, hd, dummy);
            const Word *bk = cat.simplex.book(dn);
            const int cnt = 1 << dn;
            int best = INT_MAX;
            for (int g = 0; g < cnt; ++g) {
                const int c = quote_mask32(yn, bk[g] ^ hd);
                if (c < best)
                    best = c;
            }
            return base_adj + best;
        }
        if (dn <= 5) {
            // Exact 16-point folded first-order RM Hadamard witness.
            const int m = 1 << (dn - 1);
            int norm = 0;
            S *f16 = reinterpret_cast<S *>(aux_buf);
            for (int u = 0; u < 16; ++u)
                f16[u] = 0;
            for (int j = 0; j < 16; ++j) {
                const int a = static_cast<int>(yn[j]);
                const int b = static_cast<int>(yn[j + 16]);
                norm += ((a < 0) ? -a : a) + ((b < 0) ? -b : b);
                f16[j & (m - 1)] = static_cast<S>(f16[j & (m - 1)] + a + b);
            }
            for (int s = 1; s < m; s <<= 1) {
                for (int u = 0; u < m; ++u) {
                    if (!(u & s)) {
                        const S a = f16[u], b = f16[u + s];
                        f16[u] = static_cast<S>(a + b);
                        f16[u + s] = static_cast<S>(a - b);
                    }
                }
            }
            int best = 0;
            for (int u = 0; u < m; ++u) {
                const int av = (f16[u] < 0) ? -static_cast<int>(f16[u]) : static_cast<int>(f16[u]);
                if (av > best)
                    best = av;
            }
            return base_adj + ((norm - best) >> 1);
        }
        if ((dn == 12 && plan->d12_mode != D12_EBCH_8) || (dn == 13 && plan->use_bv13)) {
            const Bv10CodeBook &bk = (dn == 12) ? cat.bv12_book(plan->d12_mode) : cat.bv12_1f20;
            Word hd = 0u;
            int dummy = 0;
            extract_hd_norm32(yn, hd, dummy);
            const uint32_t syn = bk.syndrome(hd);
            if (syn == 0u)
                return base_adj;
            if (no_ge) {
                int m1 = 128, m2 = 128, m3 = 128, j1 = 0;
                for (int q = 0; q < 32; ++q) {
                    const int v = (yn[q] < 0) ? -static_cast<int>(yn[q]) : static_cast<int>(yn[q]);
                    if (v < m1) {
                        m3 = m2;
                        m2 = m1;
                        m1 = v;
                        j1 = q;
                    } else if (v < m2) {
                        m3 = m2;
                        m2 = v;
                    } else if (v < m3) {
                        m3 = v;
                    }
                }
                const int pen = parity32_swar(hd) ? ((bk.h_col[j1] == syn) ? m1 : (m1 + m2 + m3)) : (m1 + m2);
                return base_adj + pen;
            }
            Hit *hit1 = reinterpret_cast<Hit *>(aux_buf + 1920);
            uint16_t *hl1 = reinterpret_cast<uint16_t *>(aux_buf + 1936);
            Heap *local = reinterpret_cast<Heap *>(aux_buf + 1968);
            local->init(hit1, hl1, hl1 + 16, 1, 10000);
            leaf_bv10_32way(*local, 0, 0, yn, hd, bk, cat.base, aux_buf, true, nullptr);
            return base_adj + static_cast<int>(local->k_small[0] >> 42u);
        }
        if (dn <= 16) {
            Word hd = 0u;
            int dummy = 0;
            extract_hd_norm32(yn, hd, dummy);
            if (no_ge && dn >= 7) {
                const unsigned syn = static_cast<unsigned>(B.fam.invert(hd) >> dn);
                if (syn == 0u)
                    return base_adj;
                int m1 = 128, m2 = 128, m3 = 128, j1 = 0;
                for (int q = 0; q < 32; ++q) {
                    const int v = (yn[q] < 0) ? -static_cast<int>(yn[q]) : static_cast<int>(yn[q]);
                    if (v < m1) {
                        m3 = m2;
                        m2 = m1;
                        m1 = v;
                        j1 = q;
                    } else if (v < m2) {
                        m3 = m2;
                        m2 = v;
                    } else if (v < m3) {
                        m3 = v;
                    }
                }
                const int pen = parity32_swar(hd)
                                    ? (((B.fam.invert(hd ^ (1u << j1)) >> dn) == 0u) ? m1 : (m1 + m2 + m3))
                                    : (m1 + m2);
                return base_adj + pen;
            }
            Hit *hit1 = reinterpret_cast<Hit *>(aux_buf + 1280);
            uint16_t *hl1 = reinterpret_cast<uint16_t *>(aux_buf + 1296);
            Heap *local = reinterpret_cast<Heap *>(aux_buf + 1328);
            local->init(hit1, hl1, hl1 + 16, 1, 10000);
            pair_list_wht_single_parent(*local, yn, 0, 0, dn, B, reinterpret_cast<S *>(aux_buf), true,
                                        nullptr, true);
            return base_adj + static_cast<int>(local->k_small[0] >> 42u);
        }
        if (dn <= 26) {
            const SubcodeFamily &fam = cat.family(plan->fam_id[b_leaf]);
            Word hd = 0u;
            int dummy = 0;
            extract_hd_norm32(yn, hd, dummy);
            const unsigned syn = static_cast<unsigned>(fam.invert(hd) >> dn);
            if (syn == 0u)
                return base_adj;
            if (dn == 26) {
                const uint8_t s6 = static_cast<uint8_t>(B.fam.invert(hd) >> 26u);
                if (B.ham26_pos[s6] != 0xFFu) {
                    const int j0 = B.ham26_pos[s6];
                    const int a0 = (yn[j0] < 0) ? -static_cast<int>(yn[j0]) : static_cast<int>(yn[j0]);
                    return base_adj + a0;
                }
                int best2 = INT_MAX;
                for (int j = 0; j < 32; ++j) {
                    const int k = B.ham26_pos[s6 ^ B.ham26_col[j]];
                    if (k < j)
                        continue;
                    const int cj = (yn[j] < 0) ? -static_cast<int>(yn[j]) : static_cast<int>(yn[j]);
                    const int ck = (yn[k] < 0) ? -static_cast<int>(yn[k]) : static_cast<int>(yn[k]);
                    if (cj + ck < best2)
                        best2 = cj + ck;
                }
                return base_adj + best2;
            }
            if (no_ge) {
                int m1 = 128, m2 = 128, m3 = 128, j1 = 0;
                for (int q = 0; q < 32; ++q) {
                    const int v = (yn[q] < 0) ? -static_cast<int>(yn[q]) : static_cast<int>(yn[q]);
                    if (v < m1) {
                        m3 = m2;
                        m2 = m1;
                        m1 = v;
                        j1 = q;
                    } else if (v < m2) {
                        m3 = m2;
                        m2 = v;
                    } else if (v < m3) {
                        m3 = v;
                    }
                }
                const int shift = dn - 16;
                const int pen =
                    parity32_swar(hd)
                        ? ((static_cast<unsigned>(fam.inv_hi[j1] >> shift) == syn) ? m1 : (m1 + m2 + m3))
                        : (m1 + m2);
                return base_adj + pen;
            }
            Search32Arena *sa = reinterpret_cast<Search32Arena *>(aux_buf);
            sa->q = yn;
            sa->prepare(fam, dn, false);
            PLT_BARRIER("" : "+r"(yn));
            unsigned s0 = 0u;
            for (Word x = hd; x != 0u; x &= (x - 1u))
                s0 ^= sa->col[first_set32(x)];
            int best = quote_mask32(yn, sa->unpack_syndrome(s0));
            for (Word x = sa->info; x != 0u; x &= (x - 1u)) {
                const int i = first_set32(x);
                const int ai = (yn[i] < 0) ? -static_cast<int>(yn[i]) : static_cast<int>(yn[i]);
                if (ai < best) {
                    const int c = ai + quote_mask32(yn, sa->unpack_syndrome(s0 ^ sa->col[i]));
                    if (c < best)
                        best = c;
                }
            }
            return base_adj + best;
        }
        if (dn <= 30) {
            const SubcodeFamily &fam = cat.family(plan->fam_id[b_leaf]);
            Word hd = 0u;
            int dummy = 0;
            extract_hd_norm32(yn, hd, dummy);
            const unsigned syn = static_cast<unsigned>(fam.invert(hd) >> dn);
            if (syn == 0u)
                return base_adj;
            const int shift = dn - 16;
            int best = INT_MAX, m1 = 128, m2 = 128;
            for (int q = 0; q < 32; ++q) {
                const int v = (yn[q] < 0) ? -static_cast<int>(yn[q]) : static_cast<int>(yn[q]);
                if (static_cast<unsigned>(fam.inv_hi[q] >> shift) == syn && v < best)
                    best = v;
                if (v < m1) {
                    m2 = m1;
                    m1 = v;
                } else if (v < m2) {
                    m2 = v;
                }
            }
            if (best == INT_MAX)
                best = m1 + m2;
            return base_adj + best;
        }
        Word hd = 0u;
        int dummy = 0;
        extract_hd_norm32(yn, hd, dummy);
        if (parity32_swar(hd) != 0) {
            int mn = 127;
            for (int q = 0; q < 32; ++q) {
                const int v = (yn[q] < 0) ? -static_cast<int>(yn[q]) : static_cast<int>(yn[q]);
                if (v < mn)
                    mn = v;
            }
            return base_adj + mn;
        }
        return base_adj;
    }

    struct ChainRes {
        int cost;
        bool keep_chaining;
    };
    struct ChainCtx {
        SlabTree *self;
        int b_skip_above;
        bool chain_zeros;
        bool no_ge;
    };

    __attribute__((noinline)) static ChainRes chain_future_rec(const ChainCtx &ctx, const L *u, int len,
                                                               int b_top, L *cbuf) noexcept {
        if (len == 32) {
            const int dn = ctx.self->plan->dim[b_top];
            if (dn == 0) {
                const int zc = (b_top >= ctx.b_skip_above) ? 0 : adjust_leaf32(u, true);
                return {zc, ctx.chain_zeros};
            }
            return {ctx.self->eval_one_leaf_witness(b_top, u, ctx.no_ge), false};
        }
        const int half = len >> 1;
        const int b_mid = b_top - (half >> 5);
        int lcost = 0;
        bool keep = true;
        if (b_mid + 1 >= ctx.b_skip_above) {
            lcost = 0;
            keep = ctx.chain_zeros;
        } else {
            lower_block(cbuf, u, half);
            const ChainRes lres = chain_future_rec(ctx, cbuf, half, b_top, cbuf + half);
            lcost = lres.cost;
            keep = lres.keep_chaining;
        }
        if (!keep)
            return {lcost, false};
        static constexpr Word kZeroWords16[16] = {};
        upper_block_words(cbuf, u, half, kZeroWords16);
        const ChainRes rres = chain_future_rec(ctx, cbuf, half, b_mid, cbuf + half);
        return {lcost + rres.cost, rres.keep_chaining};
    }

    __attribute__((noinline)) void rerank_future(int b, int target_cap, int m_fused) noexcept {
        if (b <= 0 || count <= target_cap || look_buf == nullptr)
            return;
        const int mother = plan->mother;
        const int depth = first_set32(static_cast<unsigned>(b));
        const int t = 32 << depth;
        const int nw = t >> 5;
        const int look_m = cfg->look_mode;
        if (m_fused >= nw || (m_fused > 0 && look_m == 1)) {
            count = target_cap;
            return;
        }

        W *top_heap = reinterpret_cast<W *>(look_buf);
        W *keep_bits = reinterpret_cast<W *>(look_buf + static_cast<size_t>(max_l) * sizeof(W));
        U *x_L = look_buf + static_cast<size_t>(max_l) * sizeof(W) + 128u;
        int *path_arr = reinterpret_cast<int *>(x_L + 128u);
        L *u_sub = reinterpret_cast<L *>(x_L + 160u);
        L *cbuf = u_sub + (mother >> 1);
        L *pbuf = regen_tmp;

        int cached_anc = -9;
        int top_sz = 0;
        int scored_cnt = 0;
        const int lg_2t = first_set32(static_cast<unsigned>(2 * t));
        const int b_skip_above = b - m_fused;

        for (int j = 0; j < count; ++j) {
            const Hit a = hits[sel_idx[j]];
            if (top_sz == target_cap &&
                static_cast<uint32_t>(a.cost) > static_cast<uint32_t>(top_heap[0] >> 32u)) {
                break;
            }
            ++scored_cnt;
            int id = 0;
            if (depth == 0) {
                std::memcpy(x_L, &a.word, 4);
                id = a.parent;
            } else {
                id = join_carry(x_L, a, depth);
            }

            const L *psrc = nullptr;
            if (2 * t == mother) {
                psrc = root;
            } else if (2 * t <= chunk) {
                psrc = level(2 * t) + id * (2 * t);
            } else {
                int cur = id;
                for (int s = 2 * t; s < mother; s <<= 1) {
                    if ((b * 32) & s)
                        continue; // No parent edge on a right descent.
                    const int js = first_set32(static_cast<unsigned>(s)) - 5;
                    path_arr[js] = cur;
                    cur = get_edge(js, cur);
                }
                const int half = mother >> 1;
                const int anc_key =
                    (2 * t == half)
                        ? (((b * 32) & half) ? -2 : path_arr[first_set32(static_cast<unsigned>(half)) - 5])
                        : -9;
                if (anc_key != -9 && anc_key == cached_anc) {
                    psrc = pbuf;
                } else {
                    const L *in_p = root;
                    const int b_off = b * 32;
                    for (int s = half; s >= 2 * t; s >>= 1) {
                        const int js = first_set32(static_cast<unsigned>(s)) - 5;
                        const int rem = first_set32(static_cast<unsigned>(s)) - lg_2t;
                        L *out_p = ((rem & 1) != 0) ? u_sub : pbuf;
                        if ((b_off & s) != 0) {
                            lower_block(out_p, in_p, s);
                        } else {
                            upper_block_words(out_p, in_p, s, carry(js, path_arr[js]));
                        }
                        in_p = out_p;
                    }
                    cached_anc = anc_key;
                    psrc = pbuf;
                }
            }

            upper_block_words(u_sub, psrc, t, reinterpret_cast<const Word *>(x_L));
            const ChainCtx cctx{this, b_skip_above, (look_m >= 2), (look_m == 3)};
            const int extra = chain_future_rec(cctx, u_sub, t, b - 1, cbuf).cost;

            const W kv = (static_cast<W>(static_cast<uint32_t>(a.cost + extra)) << 32u) |
                         static_cast<W>(static_cast<uint32_t>(j));
            if (top_sz < target_cap) {
                int cur = top_sz++;
                while (cur > 0 && top_heap[(cur - 1) >> 1] < kv) {
                    top_heap[cur] = top_heap[(cur - 1) >> 1];
                    cur = (cur - 1) >> 1;
                }
                top_heap[cur] = kv;
            } else if (kv < top_heap[0]) {
                int cur = 0;
                for (int ch = 1; ch < top_sz; ch = (cur << 1) + 1) {
                    if (ch + 1 < top_sz && top_heap[ch + 1] > top_heap[ch])
                        ++ch;
                    if (top_heap[ch] <= kv)
                        break;
                    top_heap[cur] = top_heap[ch];
                    cur = ch;
                }
                top_heap[cur] = kv;
            }
        }

        std::memset(keep_bits, 0, 16u * sizeof(W));
        for (int i = 0; i < top_sz; ++i) {
            const unsigned j = static_cast<unsigned>(top_heap[i] & 0xFFFFFFFFULL);
            keep_bits[j >> 6u] |= (static_cast<W>(1u) << (j & 63u));
        }
        int sz = 0;
        for (int i = 0; i < scored_cnt; ++i) {
            if ((keep_bits[i >> 6] >> (i & 63)) & 1ULL) {
                sel_idx[sz++] = sel_idx[i];
            }
        }
        PLT_CHECK(sz == target_cap);
        count = sz;
    }

    // Parent indices stay absolute so tie breaks, order selection and the
    // carry tree are independent of the number of groups requested.
    __attribute__((noinline)) void expand(int b, int begin, int end, Heap &h) noexcept {
        const int d = plan->dim[b];
        const auto &cat = *plan->catalog;
        const auto &B = cat.base;
        L *in = level(32);
        const uint64_t tl0 = prof ? now_ns_prof() : 0ULL;
        if (d == 1) {
            for (int i = begin; i < end; ++i) {
                int c = cost[i];
                if (c >= h.bound) {
                    if (costs_sorted)
                        break;
                    continue;
                }
                const L *q = in + i * 32;
                c += adjust_leaf32(q, false);
                if (c >= h.bound)
                    continue;
                Word hd = 0u;
                int norm = 0;
                extract_hd_norm32(q, hd, norm);
                const int cost0 = quote_mask32(q, hd);
                h.put(c + cost0, 0u, i);
                h.put(c + norm - cost0, ~0u, i);
            }
            if (prof)
                prof->ns_leaf_d01 += (now_ns_prof() - tl0);
        } else if (plan->use_simplex_k23 && (d == 2 || d == 3)) {
            const Word *bk = cat.simplex.book(d);
            const int cnt = 1 << d;
            for (int i = begin; i < end; ++i) {
                int c = cost[i];
                if (c >= h.bound) {
                    if (costs_sorted)
                        break;
                    continue;
                }
                const L *q = in + i * 32;
                c += adjust_leaf32(q, false);
                if (c >= h.bound)
                    continue;
                Word hd = leaf_signs(q);
                for (int g = 0; g < cnt; ++g) {
                    const Word w = bk[g];
                    h.put(c + quote_mask32(q, w ^ hd), w, i);
                }
            }
            if (prof)
                prof->ns_leaf_low += (now_ns_prof() - tl0);
        } else if (d <= 5) {
            const int cnt = 1 << d;
            S *a = reinterpret_cast<S *>(aux_buf);
            for (int i = begin; i < end; ++i) {
                int c = cost[i];
                if (c >= h.bound) {
                    if (costs_sorted)
                        break;
                    continue;
                }
                const L *q = in + i * 32;
                c += adjust_leaf32(q, false);
                if (c >= h.bound)
                    continue;
                Word hd;
                int norm;
                extract_hd_norm32(q, hd, norm);
                small_costs(q, a);
                fwht16_s16_inplace(a);
#if PLT_MODE >= 3
                // Gray pairs are complements. Screen both using |correlation|.
                const int cut = norm - 2 * smaller(4096, h.bound - c);
                Word pass = pass_small(a, cut);
                if (!pass)
                    continue;
                for (int j = 0; j < cnt / 2; j++) {
                    int r = j ^ (j >> 1);
                    if (!(pass & (1u << r)))
                        continue;
                    Word word = B.linear[r] * 65537u;
                    if (j & 1)
                        word = ~word;
                    int z = j & 1 ? -a[r] : a[r];
                    h.put(c + ((norm - z) >> 1), word, i);
                    h.put(c + ((norm + z) >> 1), ~word, i);
                }
#else
                Word word = 0;
                for (int g = 0; g < cnt; g++) {
                    if (g)
                        word ^= B.fam.gen[first_set32(unsigned(g))];
                    int key = g ^ (g >> 1);
                    int z = a[key >> 1];
                    h.put(c + ((norm + ((key & 1) ? z : -z)) >> 1), word, i);
                }
#endif
            }
            if (prof)
                prof->ns_leaf_low += now_ns_prof() - tl0;
        } else if ((d == 12 && plan->d12_mode != D12_EBCH_8) || (d == 13 && plan->use_bv13)) {
            const Bv10CodeBook &bk = (d == 12) ? cat.bv12_book(plan->d12_mode) : cat.bv12_1f20;
            for (int i = begin; i < end; ++i) {
                int c = cost[i];
                if (c >= h.bound) {
                    if (costs_sorted)
                        break;
                    continue;
                }
                const L *q = in + i * 32;
                c += adjust_leaf32(q, false);
                if (c >= h.bound)
                    continue;
                Word hd = leaf_signs(q);
                if (cfg->enable_rm25_turbo) {
                    leaf_bv10_32way(h, i, c, q, hd, bk, cat.base, aux_buf, cfg->enable_dmin_skip, prof);
                } else {
                    Search32Arena *sa = reinterpret_cast<Search32Arena *>(aux_buf);
                    run_bv10_rref(h, i, c, q, hd, bk, *sa, osd_order_for_parent(i, b), prof);
                }
            }
            if (prof)
                prof->ns_leaf_k11_15 += (now_ns_prof() - tl0);
        } else if (d <= 10) {
            PLT_CHECK(plan->fam_id[b] == 0u);
            S *wht_arena = reinterpret_cast<S *>(aux_buf);
            for (int i = begin; i < end; ++i) {
                int c = cost[i];
                if (c >= h.bound) {
                    if (costs_sorted)
                        break;
                    continue;
                }
                const L *q = in + i * 32;
                c += adjust_leaf32(q, false);
                if (c >= h.bound)
                    continue;
                pair_list_wht_single_parent(h, q, i, c, d, B, wht_arena, cfg->enable_dmin_skip, nullptr,
                                            false);
            }
            if (prof)
                prof->ns_leaf_low += (now_ns_prof() - tl0);
        } else if (d <= 15 || (d == 16 && cfg->enable_rm25_turbo)) {

            // (3-6x faster than the per-parent v-pruned RM(1,4)-coset kernels on Zen 5; both stay verified in selftest):
            PLT_CHECK(plan->fam_id[b] == 0u);
            S *wht_arena = reinterpret_cast<S *>(aux_buf);
            for (int i = begin; i < end; ++i) {
                int c = cost[i];
                if (c >= h.bound) {
                    if (costs_sorted)
                        break;
                    continue;
                }
                const L *q = in + i * 32;
                c += adjust_leaf32(q, false);
                if (c >= h.bound)
                    continue;
                pair_list_wht_single_parent(h, q, i, c, d, B, wht_arena, cfg->enable_dmin_skip, prof,
                                            cfg->enable_rm25_turbo && d == 16);
            }
            if (prof) {
                const uint64_t dt = now_ns_prof() - tl0;
                if (d == 16)
                    prof->ns_leaf_k16 += dt;
                else
                    prof->ns_leaf_k11_15 += dt;
            }
        } else if (d <= 30) {
            const SubcodeFamily &fam = cat.family(plan->fam_id[b]);
            Search32Arena *sa = reinterpret_cast<Search32Arena *>(aux_buf);
            for (int i = begin; i < end; ++i) {
                int c = cost[i];
                if (c >= h.bound) {
                    if (costs_sorted)
                        break;
                    continue;
                }
                const L *q = in + i * 32;
                c += adjust_leaf32(q, false);
                if (c >= h.bound)
                    continue;
                Word hd = leaf_signs(q);

                // The first group must dispatch the same search at every effort.
                // Its window follows the best cost, independent of heap capacity.
                const bool shared = cfg->groups && begin == 0;
                if (cfg->pair_start && i >= cfg->pair_start && h.size &&
                    (shared ? h.ceiling : h.bound) - c <= cfg->pair_ticks + (d >= 26 ? 25 : 0)) {
                    tail_pairs(h, i, c, q, d, hd, fam);
                    continue;
                }
                if (prof) {
                    if (d == 16)
                        ++prof->k16_parents;
                    else if (d <= 25)
                        ++prof->k17_25_parents;
                    else
                        ++prof->k26_30_parents;
                }

                bool order_ready = false, zero_emitted = false;
                if (cfg->enable_dmin_skip && try_exact_dmin_parent_skip(h, i, c, q, d, hd, fam, sa->order,
                                                                        order_ready, zero_emitted, shared)) {
                    if (prof) {
                        if (d == 16)
                            ++prof->k16_skipped;
                        else if (d <= 25)
                            ++prof->k17_25_zero_ge;
                        else
                            ++prof->k26_30_zero_ge;
                    }
                    continue;
                }
                if (cfg->enable_sparse_dfs &&
                    try_sparse_live_dfs(h, i, c, q, d, hd, fam, zero_emitted, false, 0u, 0u, shared)) {
                    if (prof) {
                        if (d == 16)
                            ++prof->k16_skipped;
                        else if (d <= 25)
                            ++prof->k17_25_zero_ge;
                        else
                            ++prof->k26_30_zero_ge;
                    }
                    continue;
                }

                if (cfg->enable_alg_fast && d == 30) {
                    if (prof)
                        --prof->k26_30_parents;
                    leaf_d30_dual_spc(h, i, c, q, hd, fam, aux_buf, prof, zero_emitted,
                                      order_ready ? sa->order : nullptr);
                    continue;
                }
                Word skip_w0 = 0u, skip_w1 = 0u;
                bool has_skip2 = false;
                if (cfg->enable_alg_fast && d == 29) {
                    if (try_fast_d29_rep4(h, i, c, q, hd, fam, skip_w0, skip_w1, has_skip2, prof,
                                          zero_emitted)) {
                        continue;
                    }
                }
                if (cfg->enable_alg_fast && d == 26) {
                    if (prof)
                        --prof->k26_30_parents;
                    const int ord_o = osd_order_for_parent(i, b);
                    const int max_wt = (ord_o <= 1) ? 3 : ((ord_o == 2) ? 4 : 5);
                    leaf_d26_hamming(h, i, c, q, hd, max_wt, B, aux_buf, prof, zero_emitted,
                                     order_ready ? sa->order : nullptr);
                    continue;
                }
                if (cfg->enable_bch_turbo && cfg->enable_eham_direct && d == 28) {
                    if (try_fast_d28_eham8(h, i, c, q, hd, fam, B, aux_buf, prof, zero_emitted)) {
                        continue;
                    }
                }
                if (cfg->enable_bch_turbo && cfg->enable_eham_direct && d == 27) {
                    if (try_fast_d27_eham16(h, i, c, q, hd, fam, aux_buf, prof, zero_emitted)) {
                        continue;
                    }
                }
                if (cfg->enable_bch_turbo && cfg->enable_bch_cert && d >= 17 && d <= 25) {
                    if (try_bch_t2_certify_or_solve(h, i, c, q, d, hd, fam, B, sa->order, order_ready,
                                                    has_skip2, skip_w0, skip_w1)) {
                        if (prof)
                            ++prof->k17_25_zero_ge;
                        continue;
                    }
                }

                if (prof && d >= 17 && d <= 25)
                    ++prof->k17_25_rref;
                sa->q = q;
                sa->prepare(fam, d, order_ready);
                int ord = osd_order_for_parent(i, b);
                if (d >= 27 && ord > 2 && cur_chase <= 3)
                    ord = 2;
                batch_inner32(h, i, c, *sa, d, hd, ord, zero_emitted, has_skip2, skip_w0, skip_w1);
            }
            if (prof) {
                const uint64_t dt = now_ns_prof() - tl0;
                if (d == 16)
                    prof->ns_leaf_k16 += dt;
                else if (d <= 25)
                    prof->ns_leaf_k17_25 += dt;
                else
                    prof->ns_leaf_k26_30 += dt;
            }
        } else {
            H *key_arena = reinterpret_cast<H *>(aux_buf);
            for (int i = begin; i < end; ++i) {
                int c = cost[i];
                if (c >= h.bound) {
                    if (costs_sorted)
                        break;
                    continue;
                }
                const L *q = in + i * 32;
                c += adjust_leaf32(q, false);
                if (c >= h.bound)
                    continue;
                Word hd = leaf_signs(q);
                leaf_high_rate(h, i, c, q, d, hd, key_arena);
            }
            if (prof)
                prof->ns_leaf_high += (now_ns_prof() - tl0);
        }

    }

    // Keep a sorted prefix for each effort. Once a prefix has been
    // selected its Hit records lie strictly before the active heap.
    // Only unselected children can be displaced by the next parents.
    __attribute__((noinline)) int select_group(Heap &h, int take, bool more) noexcept {
        PLT_CHECK(!h.use_small && h.cap <= 256 && h.window_ticks <= 128);
        auto *keys = reinterpret_cast<W *>(aux_buf);
        int size = 0;
#if PLT_MODE == 3
        // The complete padded network fits the 2 KiB key buffer.
        for (int i = 0; i < h.size; ++i) {
            const auto &a = h.h[i];
            if (a.cost < h.ceiling)
                keys[size++] = pack_hit_key(a.cost, a.parent, a.word);
        }
        if (size > 1)
            sort_narrow(keys, size);
#else
        // The live cost window never aliases two different costs
        // in the same bucket. Only ties need sorting. A later band
        // can displace a suffix entry, even within a split tie.
        const int top = smaller(h.high, h.ceiling - 1);
        for (int c = h.ceiling - h.window_ticks; c <= top; ++c) {
            int first = size;
            for (int at = h.head[c & 127]; at; at = h.link[at - 1]) {
                const auto &a = h.h[at - 1];
                PLT_CHECK(a.cost == c);
                const W key = pack_hit_key(c, a.parent, a.word);
                int pos = size++;
                while (pos > first && key < keys[pos - 1]) {
                    keys[pos] = keys[pos - 1];
                    --pos;
                }
                keys[pos] = key;
            }
            if (!more && size >= take)
                break;
        }
#endif
        int keep = smaller(take, size);
        for (int i = 0; i < keep; ++i)
            h.h[i] = {int(keys[i] >> 42), Word(keys[i]), int((keys[i] >> 32) & 1023)};
        if (more) {
            h.h += keep;
            h.cap -= keep;
            h.size = size - keep;
            // Relink in ascending key order so the next eviction
            // removes the largest key at the highest cost.
            h.high = -1;
            __builtin_memset(h.head, 0, 128 * sizeof(uint16_t));
            for (int i = 0; i < h.size; ++i) {
                W key = keys[keep + i];
                int c = int(key >> 42);
                h.h[i] = {c, Word(key), int((key >> 32) & 1023)};
                h.link[i] = h.head[c & 127];
                h.head[c & 127] = uint16_t(i + 1);
                h.high = c;
            }
            h.bound = h.size && h.size == h.cap ? smaller(h.high, h.ceiling) : h.ceiling;
        }
        return keep;
    }

    __attribute__((noinline)) void progressive(int b, int out_cap, Heap &h) noexcept {
        const bool large = plan->n == 2048;
        const int widths[] = {large ? 34 : 30, large ? 88 : 72, out_cap};
        if (cfg->groups == 1 && ties_left) {
            const int full = h.cap;
            h.cap = smaller(widths[0] + 7, full);
            expand(b, 0, count, h);

            // A full heap can discard ties at its exclusive bound. Only
            // commit a prefix strictly below it. Count just enough of the
            // highest bucket to decide whether it intersects that prefix.
            int spare = h.cap - widths[0];
            if (h.size == h.cap && h.high < h.ceiling) {
                for (int at = h.head[h.high & 127]; at && spare >= 0; at = h.link[at - 1])
                    --spare;
            }
            if (spare >= 0) {
                const int kept = select_group(h, widths[0], false);
                PLT_CHECK(kept > 0 && h.h[kept - 1].cost < h.bound);
                parents[0] = parents[1] = count = kept;
                for (int i = 0; i < count; ++i)
                    sel_idx[i] = i;
                return;
            }
            // No source path or carry has been committed yet.
            --ties_left;
            h.init(hits, heap_head, heap_link, full, h.window_ticks, true);
        }
        int begin = 0, kept = 0;
        for (int band = 0; band < cfg->groups; ++band) {
            const int end = band < 2 ? parents[band] : count;
            const bool last = end == count || band + 1 == cfg->groups;
            const int stop = last ? int(cfg->groups) - 1 : band;
            const int limit = smaller(out_cap, widths[stop]);
            PLT_CHECK(end >= begin && end <= count && limit >= kept);
            if (kept < limit) {
                if (end > begin)
                    expand(b, begin, end, h);
                kept += select_group(h, limit - kept, !last);
            }
            for (int i = band; i <= stop && i < 2; ++i)
                parents[i] = smaller(kept, widths[i]);
            if (last)
                break;
            begin = end;
        }
        PLT_CHECK(kept > 0);
        count = kept;
        // sel_idx aliases heap links and becomes live only after the last
        // selection. Each group is sorted separately, as required by expand.
        for (int i = 0; i < count; ++i)
            sel_idx[i] = i;
    }

    __attribute__((noinline)) PLT_SCALAR_AVX2 void run_leaf(int b) noexcept {
        const int d = plan->dim[b];
        L *in = level(32);
        const uint64_t t0 = prof ? now_ns_prof() : 0ULL;

        if (d == 0) {
            const bool already_fused = (((skip_frozen_mask >> static_cast<unsigned>(b)) & 1ULL) != 0ULL);
            if ((b & 1) != 0 && obs == nullptr && b > 0) {
                PLT_CHECK(count <= static_cast<int>(depth_cap[0]));
                for (int i = 0; i < count; ++i) {
                    if (!already_fused)
                        cost[i] += adjust_leaf32(in + i * 32, true);
                    set_edge(0, i, i);
                }
                __builtin_memset(right[0], 0, 4u * static_cast<size_t>(count));
                if (!already_fused)
                    costs_sorted = (count <= 1);
                prev_odd_zero = true;
                if (prof)
                    prof->ns_leaf_d01 += (now_ns_prof() - t0);
                return;
            }
            for (int i = 0; i < count; ++i) {
                const int add_c = already_fused ? 0 : adjust_leaf32(in + i * 32, true);
                hits[i] = {cost[i] + add_c, 0u, i};
                sel_idx[i] = static_cast<H>(i);
            }
            if (!already_fused)
                costs_sorted = (count <= 1);
            prev_odd_zero = false;
            if (prof)
                prof->ns_leaf_d01 += (now_ns_prof() - t0);
        } else {
            prev_odd_zero = false;
            int m_fused = 0;
            if (cfg->fuse_frozen && cap > 1 && b > 0 && plan->dim[b - 1] == 0 &&
                ((cfg->fuse_mask >> static_cast<unsigned>(b)) & 1ULL) != 0ULL) {
                m_fused = fuse_frozen_barriers(b, in);
                if (m_fused > 0) {
                    skip_frozen_mask |= (((1ULL << static_cast<unsigned>(m_fused)) - 1ULL)
                                         << static_cast<unsigned>(b - m_fused));
                    costs_sorted = false;
                }
            }

            const int out_cap = cfg->cap_at(b, cap);
            const bool do_rerank = (b > 0 && cap == max_l && cfg->look_mode > 0 &&
                                    ((cfg->focus_mask >> static_cast<unsigned>(b)) & 1ULL) != 0ULL &&
                                    !(m_fused > 0 && cfg->look_mode == 1) &&
                                    (m_fused < (1 << first_set32(static_cast<unsigned>(b)))));
            int eff_win = cur_win;
            PLT_BARRIER("" : "+r"(eff_win));
            if (m_fused > 0 && d <= 16 && cfg->fuse_win > eff_win)
                eff_win = cfg->fuse_win;
            if (do_rerank && cfg->focus_win > eff_win)
                eff_win = cfg->focus_win;
            PLT_BARRIER("" : "+r"(eff_win));
            const int heap_cap = (do_rerank && max_pool > out_cap) ? max_pool : out_cap;
            Heap &h = *heap_obj;
            h.init(hits, heap_head, heap_link, heap_cap, eff_win, cfg->metric_bins);

            if (cfg->groups) {
                progressive(b, out_cap, h);
            } else {
                expand(b, 0, count, h);
                const uint64_t ts = prof ? now_ns_prof() : 0ULL;
                PLT_CHECK(h.size > 0);
                if (h.use_small) {
                    count = finalize_small_heap(h, heap_cap, eff_win, sel_idx, aux_buf);
                } else {
                    count = select_survivor_indices(hits, h.size, heap_cap, eff_win, sel_idx, aux_buf);
                }
                if (do_rerank && count > out_cap) {
                    rerank_future(b, out_cap, m_fused);
                }
                if (prof)
                    prof->ns_radix_select += (now_ns_prof() - ts);
            }
            costs_sorted = true;
        }

        if (truth_slot >= 0 && obs != nullptr) {
            const int prev_t = truth_slot;
            const Word want = obs->true_leaf_words[b];
            truth_slot = -1;
            for (int i = 0; i < count; ++i) {
                const Hit &a = hits[sel_idx[i]];
                if (a.parent == prev_t && a.word == want) {
                    truth_slot = i;
                    break;
                }
            }
            if (truth_slot < 0) {
                obs->leaf_ranks[b] = -1;
                if (obs->first_lost_block < 0)
                    obs->first_lost_block = b;
            } else {
                const int zc = hits[sel_idx[truth_slot]].cost;
                int rnk = 1;
                for (int i = 0; i < count; ++i) {
                    const int ic = hits[sel_idx[i]].cost;
                    if (ic < zc || (ic == zc && i < truth_slot))
                        ++rnk;
                }
                obs->leaf_ranks[b] = static_cast<int16_t>(rnk);
            }
        }

        if (b == 0)
            return;

        const uint64_t tj = prof ? now_ns_prof() : 0ULL;
        const int depth = first_set32(static_cast<unsigned>(b));
        PLT_CHECK(count <= static_cast<int>(depth_cap[depth]));
        PLT_CHECK(count <= cfg->cap_at(b, cap));
        if (cfg->pack_carry && depth) {
            packed_scratch[depth - 32] = b;
            reinterpret_cast<int16_t *>(packed_scratch - 24)[depth] = -1;
        }
        for (int i = 0; i < count; ++i) {
            const Hit &a = hits[sel_idx[i]];
            cost[i] = a.cost;
            if (depth == 0) {
                __builtin_memcpy(right[0] + 4 * i, &a.word, 4);
                set_edge(0, i, a.parent);
            } else {
                bool pack = cfg->pack_carry;
                U *dst = pack ? aux_buf : right[depth] + (i << (depth + 2));
                const int anc = join_carry(dst, a, depth);
                if (pack)
                    store_pack(depth, i, reinterpret_cast<Word *>(dst));
                set_edge(depth, i, anc);
            }
        }
        if (prof)
            prof->ns_radix_select += (now_ns_prof() - tj);
    }

    void execute(const L *y, int beam_l) noexcept {
        const int n = plan->n;
        const int mother = plan->mother;
        cap = beam_l;
        prev_odd_zero = false;
        skip_frozen_mask = 0ULL;
        chunk = base_chunk;
        if (beam_l < max_l) {
            const int max_c = (mother >> 1) < 512 ? (mother >> 1) : 512;
            while ((chunk << 1) <= max_c &&
                   static_cast<size_t>(4 * chunk - 32) * static_cast<size_t>(beam_l) <= sub_llr_bytes) {
                chunk <<= 1;
            }
            cur_win = (cfg->window_ticks < 96) ? cfg->window_ticks : 96;
            cur_chase = (beam_l == 1) ? 1 : ((cfg->chase_order < 3) ? cfg->chase_order : 3);
            cur_weak = (beam_l == 1) ? 1 : ((cfg->weak_chase_order < 2) ? cfg->weak_chase_order : 2);
            cur_tail = (beam_l == 1) ? 1 : ((cfg->tail_chase_order < 2) ? cfg->tail_chase_order : 2);
        } else {
            cur_win = cfg->window_ticks;
            cur_chase = cfg->chase_order;
            cur_weak = cfg->weak_chase_order;
            cur_tail = cfg->tail_chase_order;
        }
        count = 1;
        // Cap the number of repeated expansions on heavily quantized input.
        ties_left = 2;
        parents[0] = parents[1] = 1;
        costs_sorted = true;
        cost[0] = 0;
        truth_slot = (obs && obs->true_leaf_words) ? 0 : -1;
        if (n == mother) {
            root = y;
        } else {
            int z = n & ~31;
            std::memcpy(pad_root, y, z);
            std::memset(pad_root + z, 0, mother - z);
            for (int i = 0; i < n - z; i++)
                pad_root[z + plan->wire->pos[i]] = y[z + i];
            root = pad_root;
        }
        const int stop_b = stop_at_b1 ? 1 : 0;
        for (int b = plan->blocks - 1; b >= stop_b; --b) {
            descend(b * 32);
            run_leaf(b);
        }
    }
    __attribute__((noinline)) void setup_from_plan(const PltCompiledPlan &pl, const PltProfileConfig &cf,
                                                   U *arena, PltCounters *pr, PltLossObserver *ob) noexcept {
        static_assert(sizeof(PltLayoutInfo) <= 192u, "PltLayoutInfo fits in arena[384..575]");
        static_assert(sizeof(Heap) <= 128u, "Heap fits in arena[576..703]");
        PltLayoutInfo &lay = *reinterpret_cast<PltLayoutInfo *>(arena + 384u);
        compute_layout_impl(pl, cf, lay);
        bind(pl, cf, lay, arena, pr, ob);
    }
};
static_assert(sizeof(SlabTree) <= 384u, "SlabTree fits in arena[0..383]");

// ============================================================================
// 6. Unpacked-Message Prefix-Cached Free-b0 FinalPool + Multi-Stage Adaptive Driver
// ============================================================================

struct alignas(8) FinalCand {
    Word w0;
    int cost : 22;
    unsigned pref : 10;
    FinalCand(int c, Word w, int p) : w0(w), cost(c), pref(p) { PLT_CHECK(cost == c && int(pref) == p); }
    bool operator<(const FinalCand &o) const noexcept {
        if (cost != o.cost)
            return cost < o.cost;
        if (pref != o.pref)
            return pref < o.pref;
        return w0 < o.w0;
    }
};

__attribute__((noinline)) PLT_SCALAR_AVX2 static bool finalize_and_verify(SlabTree &t, const L *y,
                                                                          PltVerifyState &vstate,
                                                                          int &early_count,
                                                                          int max_pre_slots, int first = 0,
                                                                          int *saved = nullptr) noexcept {
    const auto &plan = *t.plan;
    const size_t mb = static_cast<size_t>(plan.msg_bytes);
    U *m = t.aux_buf + 1408;

    auto probe = [&](const U *cand) noexcept -> bool {
        for (int i = 0; i < early_count; ++i) {
            if (std::memcmp(cand, t.pre_dedup + static_cast<size_t>(i) * mb, mb) == 0) {
                return false;
            }
        }
        if (early_count < max_pre_slots) {
            std::memcpy(t.pre_dedup + static_cast<size_t>(early_count) * mb, cand, mb);
            ++early_count;
        }
        return vstate.test(cand);
    };

    if (t.stop_at_b1) {
        const int rem_calls = vstate.limit - vstate.calls;
        if (rem_calls <= 0 && t.obs == nullptr)
            return false;

        const int y_tot = total_abs_frame(y, plan.n);
        static_assert(sizeof(FinalCand) == 8);
        FinalCand *pool = reinterpret_cast<FinalCand *>(t.aux_buf);
        Word *u_buf = reinterpret_cast<Word *>(t.aux_buf + 768);
        Word *x_buf = u_buf + kMaxBlocks;
        S *mag = reinterpret_cast<S *>(x_buf + kMaxBlocks);
        S *s_scratch = mag + 32;

        if (t.count == 1 && rem_calls == 1 && early_count == 0 && t.obs == nullptr) {
            t.complete_b1_folded(x_buf, 0, 0u);
            Word w_ml = 0u;
            (void)sums32_exact_words(x_buf, t.root, plan.mother, y_tot, mag, s_scratch, w_ml);
            fast_fold_bytes(reinterpret_cast<U *>(u_buf), reinterpret_cast<const U *>(x_buf), plan.mother);
            u_buf[0] = w_ml;
            PLT_CHECK(unpack_unfolded_words(plan, u_buf, m, true));
            return probe(m);
        }

        int pool_cap = t.obs ? 64 : rem_calls + early_count;
        PLT_BARRIER("" : "+r"(pool_cap));
        if (pool_cap > 64)
            pool_cap = 64;
        PLT_BARRIER("" : "+r"(pool_cap));
        const int flip_win = t.cfg->force_no_shortcut ? 10000 : t.cfg->b0_flip_win;

        // The wide pass extends the very same pool when more parents
        // become eligible. The subtree channel buffer is dead here.
        int used = saved ? *saved : 0;
        if (saved) {
            PLT_CHECK(t.sub_llr_bytes >= 2048 + 64 * sizeof(FinalCand) && pool_cap == 64);
            if (used)
                __builtin_memcpy(static_cast<void *>(pool), t.sub_llr + 2048, used * sizeof(FinalCand));
        }
        auto offer = [&](FinalCand z) noexcept {
            if (used < pool_cap) {
                int cur = used++;
                while (cur > 0 && pool[(cur - 1) >> 1] < z) {
                    pool[cur] = pool[(cur - 1) >> 1];
                    cur = (cur - 1) >> 1;
                }
                pool[cur] = z;
            } else if (z < pool[0]) {
                int cur = 0;
                for (int ch = 1; ch < used; ch = (cur << 1) + 1) {
                    if (ch + 1 < used && pool[ch] < pool[ch + 1])
                        ++ch;
                    if (!(z < pool[ch]))
                        break;
                    pool[cur] = pool[ch];
                    cur = ch;
                }
                pool[cur] = z;
            }
        };

        int *keys = reinterpret_cast<int *>(t.aux_buf + 1664);
        for (int i = first; i < t.count; ++i) {
            t.complete_b1_folded(x_buf, i, 0u);

            Word w_ml = 0u;
            const int base = sums32_exact_words(x_buf, t.root, plan.mother, y_tot, mag, s_scratch, w_ml);
            if (used == pool_cap && base >= pool[0].cost)
                continue;
            offer({base, w_ml, i});
            if (flip_win <= 0)
                continue;

            int m_cnt = 0;
            for (int b = 0; b < 32; ++b) {
                if (mag[b] < flip_win && (used < pool_cap || base + mag[b] < pool[0].cost)) {
                    keys[m_cnt++] = (static_cast<int>(mag[b]) << 5) | b;
                }
            }
            if (m_cnt == 0)
                continue;

            for (int a = 1; a < m_cnt; ++a) {
                const int kv = keys[a];
                int k = a;
                while (k > 0 && kv < keys[k - 1]) {
                    keys[k] = keys[k - 1];
                    --k;
                }
                keys[k] = kv;
            }

            int j = 0, end = m_cnt, c = base;
            Word w = w_ml;
            Word stk = 0u;
            for (;;) {
                if (j < end && (c - base + (keys[j] >> 5)) < flip_win &&
                    (used < pool_cap || c + (keys[j] >> 5) < pool[0].cost)) {
                    const int d_cost = c + (keys[j] >> 5);
                    const Word z = w ^ (1u << (keys[j] & 31));
                    offer({d_cost, z, i});
                    if (j > 0 && (d_cost - base + (keys[0] >> 5)) < flip_win &&
                        (used < pool_cap || d_cost + (keys[0] >> 5) < pool[0].cost)) {
                        c = d_cost;
                        w = z;
                        end = j;
                        stk |= (1u << j);
                        j = 0;
                    } else {
                        ++j;
                    }
                } else if (stk != 0u) {
                    j = first_set32(stk);
                    stk &= (stk - 1u);
                    c -= (keys[j] >> 5);
                    w ^= (1u << (keys[j] & 31));
                    ++j;
                    end = (stk != 0u) ? first_set32(stk) : m_cnt;
                } else {
                    break;
                }
            }
        }

        if (saved) {
            *saved = used;
            __builtin_memcpy(t.sub_llr + 2048, pool, used * sizeof(FinalCand));
        }
        static constexpr int kPoolGaps[3] = {13, 4, 1};
        for (int g = 0; g < 3; ++g) {
            const int gap = kPoolGaps[g];
            for (int a = gap; a < used; ++a) {
                const FinalCand v = pool[a];
                int k = a;
                while (k >= gap && v < pool[k - gap]) {
                    pool[k] = pool[k - gap];
                    k -= gap;
                }
                pool[k] = v;
            }
        }
        if (t.obs != nullptr && t.obs->true_leaf_words != nullptr) {
            if (t.truth_slot < 0) {
                t.obs->truth_final_rank = 0;
            } else {
                t.obs->truth_final_rank = 65;
                const Word want0 = t.obs->true_leaf_words[0];
                for (int idx = 0; idx < used; ++idx) {
                    if (pool[idx].pref == t.truth_slot && pool[idx].w0 == want0) {
                        t.obs->truth_final_rank = idx + 1;
                        break;
                    }
                }
            }
        }

        PLT_CHECK(t.sub_llr_bytes >= 2048u);
        U *msg_cache = reinterpret_cast<U *>(t.sub_llr);
        int *slot_pref = reinterpret_cast<int *>(t.aux_buf + 1792);
        for (int s_i = 0; s_i < 8; ++s_i) {
            PLT_BARRIER("" : "+r"(s_i));
            slot_pref[s_i] = -1;
        }
        for (int idx = 0; idx < used && vstate.calls < vstate.limit; ++idx) {
            const int pf = pool[idx].pref;
            const int cs = pf & 7;
            U *m_slot = msg_cache + cs * 256;
            if (slot_pref[cs] != pf) {
                t.complete_b1_folded(x_buf, pf, 0u);
                fast_fold_bytes(reinterpret_cast<U *>(u_buf), reinterpret_cast<const U *>(x_buf),
                                plan.mother);
                u_buf[0] = pool[idx].w0;
                PLT_CHECK(unpack_unfolded_words(plan, u_buf, m_slot, true));
                slot_pref[cs] = pf;
            } else {
                patch_b0_message_bits(plan, pool[idx].w0, m_slot);
            }
            if (probe(m_slot))
                return true;
        }
        return false;
    }

    static_assert(sizeof(W) <= sizeof(Hit), "Packed 64-bit Rank key reuses idle t.hits arena buffer");
    Word *u_buf = reinterpret_cast<Word *>(t.aux_buf + 768);
    Word *x_buf = u_buf + kMaxBlocks;
    W *rank_keys = reinterpret_cast<W *>(t.aux_buf);
    int top = 0;
    for (int i = 0; i < t.count; ++i) {
        t.complete_b0_folded(x_buf, i);
        const uint32_t sc = static_cast<uint32_t>(score_words_codeword(t.root, x_buf, plan.mother));
        const W kv = (static_cast<W>(sc) << 32u) | static_cast<W>(static_cast<uint32_t>(i));
        if (top < 64) {
            int cur = top++;
            while (cur > 0 && rank_keys[(cur - 1) >> 1] < kv) {
                rank_keys[cur] = rank_keys[(cur - 1) >> 1];
                cur = (cur - 1) >> 1;
            }
            rank_keys[cur] = kv;
        } else if (kv < rank_keys[0]) {
            int cur = 0;
            for (int ch = 1; ch < 64; ch = (cur << 1) + 1) {
                if (ch + 1 < 64 && rank_keys[ch] < rank_keys[ch + 1])
                    ++ch;
                if (rank_keys[ch] <= kv)
                    break;
                rank_keys[cur] = rank_keys[ch];
                cur = ch;
            }
            rank_keys[cur] = kv;
        }
    }
    static constexpr int kRankGaps[3] = {13, 4, 1};
    for (int g = 0; g < 3; ++g) {
        const int gap = kRankGaps[g];
        for (int a = gap; a < top; ++a) {
            const W v = rank_keys[a];
            int k = a;
            while (k >= gap && v < rank_keys[k - gap]) {
                rank_keys[k] = rank_keys[k - gap];
                k -= gap;
            }
            rank_keys[k] = v;
        }
    }
    for (int idx = 0; idx < top && vstate.calls < vstate.limit; ++idx) {
        t.complete_b0_folded(x_buf, static_cast<int>(rank_keys[idx] & 0xFFFFFFFFULL));
        fast_fold_bytes(reinterpret_cast<U *>(u_buf), reinterpret_cast<const U *>(x_buf), plan.mother);
        PLT_CHECK(unpack_unfolded_words(plan, u_buf, m, true));
        if (probe(m))
            return true;
    }
    return false;
}

__attribute__((noinline)) static bool decode_impl(const PltCompiledPlan &plan, const PltProfileConfig &cfg,
                                                  const L *y, U *arena, PltVerifyState &vstate) noexcept {
    PLT_CHECK((reinterpret_cast<uintptr_t>(arena) & 63u) == 0);
    PltCounters *prof = vstate.prof;
    if (prof)
        ++prof->frames;

    const int orig_limit = vstate.limit;
    const int eff_limit =
        cfg.force_no_shortcut ? orig_limit : smaller(orig_limit, bounded_max(1, cfg.verify_cap));
    vstate.limit = eff_limit;

    int early = 0;
    const int max_pre_slots = (cfg.stage1_l > 0 || cfg.stage0_sc) ? kMaxPreDedup : 1;

    SlabTree &t = *reinterpret_cast<SlabTree *>(arena);
    t.setup_from_plan(plan, cfg, arena, prof, vstate.obs);

    if (!cfg.force_no_shortcut && vstate.obs == nullptr) {
        const uint64_t ts0 = prof ? now_ns_prof() : 0ULL;
        U *slot0 = t.pre_dedup;
        if (plotkin_wire::greedy(*plan.wire, y, slot0)) {
            if (prof)
                prof->ns_shortcut += (now_ns_prof() - ts0);
            if (vstate.test(slot0)) {
                vstate.limit = orig_limit;
                return true;
            }
            early = 1;
        } else if (prof) {
            prof->ns_shortcut += (now_ns_prof() - ts0);
        }
    }

    if (cfg.stage0_sc && cfg.L > 1 && !cfg.force_no_shortcut && vstate.obs == nullptr) {
        if (vstate.calls < eff_limit) {
            vstate.limit = vstate.calls + 1;
            t.execute(y, 1);
            const uint64_t tf0 = prof ? now_ns_prof() : 0ULL;
            const bool ok0 = finalize_and_verify(t, y, vstate, early, max_pre_slots);
            if (prof)
                prof->ns_final_pool += (now_ns_prof() - tf0);
            vstate.limit = eff_limit;
            if (ok0) {
                ++vstate.stage0_hits;
                if (prof)
                    ++prof->stage0_hits;
                vstate.limit = orig_limit;
                return true;
            }
        }
    }

    if (cfg.stage1_l > 0 && cfg.stage1_l < cfg.L && !cfg.force_no_shortcut && vstate.obs == nullptr) {
        if (vstate.calls < eff_limit && cfg.stage1_verify_cap > 0) {
            const int room = eff_limit - vstate.calls;
            vstate.limit = vstate.calls + smaller(room, cfg.stage1_verify_cap);
            t.execute(y, cfg.stage1_l);
            const uint64_t tf1 = prof ? now_ns_prof() : 0ULL;
            const bool ok1 = finalize_and_verify(t, y, vstate, early, max_pre_slots);
            if (prof)
                prof->ns_final_pool += (now_ns_prof() - tf1);
            vstate.limit = eff_limit;
            if (ok1) {
                vstate.limit = orig_limit;
                return true;
            }
        }
        ++vstate.stage2_retries;
        if (prof)
            ++prof->stage2_retries;
    }

    t.execute(y, cfg.L);

    const uint64_t tf2 = prof ? now_ns_prof() : 0ULL;
    const bool ok = finalize_and_verify(t, y, vstate, early, 0);
    if (prof)
        prof->ns_final_pool += (now_ns_prof() - tf2);
    vstate.limit = orig_limit;
    return ok;
}

static constexpr PltIsaApi kApi = {
    PLT_ISA_NAME,
    &compute_layout_impl,
    &decode_impl,
};

} // namespace PLT_NS
} // namespace plt
