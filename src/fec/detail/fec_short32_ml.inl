/*
 * Bobcat (BOBCAT_1.0) — Ultra-Short Family (`2 <= k < n <= 32`) 6-ISA Exact ML & List-64 Solver
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Included strictly inside `namespace bobcat::fec_detail { namespace tu_* { namespace { ... } } }`
 * of each isolated ISA TU (`SCALAR`, `SSSE3`, `AVX2`, `AVX512`, `NEON_V80`, `WASM_SIMD128`) so
 * every symbol and table has internal linkage (`0` COMDATs).
 *
 * Statutory Prior-Art Provenance (`100% <= 31 Dec 2005`):
 *   - Reed (1954), Muller (1954): First- and second-order Reed-Muller codes `RM(2, 5)`.
 *   - Hocquenghem (1959), Bose & Ray-Chaudhuri (1960): Shortened/extended eBCH codes.
 *   - Green (1966): Fast Hadamard / Walsh transform soft-decision decoding.
 *   - Forney (1988), Soong & Huang (1990): Coset trellis decomposition and exact list search.
 *   - Taipale & Pursley (1991), Kaneko et al. (1994): Soft-decision ML optimality bounds.
 *   - Fossorier & Lin (1995): Ordered Statistics Decoding (OSD) over Most Reliable Basis (MRB).
 */

namespace short32_impl {

constexpr int popcnt32_swar(uint32_t x) noexcept {
    x = x - ((x >> 1u) & 0x55555555u);
    x = (x & 0x33333333u) + ((x >> 2u) & 0x33333333u);
    x = (x + (x >> 4u)) & 0x0F0F0F0Fu;
#if defined(__GNUC__) || defined(__clang__)
    if (!__builtin_is_constant_evaluated()) {
        __asm__("" : "+r"(x));
    }
#endif
    return static_cast<int>((x * 0x01010101u) >> 24u);
}

constexpr int ctz32_swar(uint32_t x) noexcept {
    return x ? wire::formula::ctz64_wire(x) : 0;
}

struct Ebch32Spec {
    uint8_t  n;
    uint8_t  k;
    uint8_t  sys_perm[32]; // [0..k-1] = info wire positions, [k..n-1] = parity wire positions
    uint32_t gen_wire[32]; // full 32-bit wire codeword for unit info bit i in [0..k-1]
};

#if BOBCAT_FEC_TU_ISA != 0 && (defined(__GNUC__) || defined(__clang__))
  #define BOBCAT_SHORT32_SIMD_LEAF __attribute__((noinline))
#else
  #define BOBCAT_SHORT32_SIMD_LEAF inline
#endif

// Sorted top-64 candidate buffer keyed by `(cost << 32) | msg_u32` (deterministic lex-min tie-break)
struct TopList64_U32 {
    static constexpr int kCap = 64;
    int      cap;
    int      cnt;
    int32_t  cut_cost;
    uint64_t cut_key;
    uint64_t keys[kCap];

    BOBCAT_FEC_SCALAR_FN inline void init(int max_b) noexcept {
        cap = (max_b < 1) ? 1 : ((max_b > kCap) ? kCap : max_b);
        cnt = 0;
        cut_cost = 1000000000;
        cut_key  = ~uint64_t{0};
    }

    BOBCAT_FEC_SCALAR_FN inline void offer_unique(int32_t cost, uint32_t msg) noexcept {
        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cost)) << 32u) | static_cast<uint64_t>(msg);
        if (key >= cut_key) return;
        int pos = cnt;
        if (cnt < cap) ++cnt;
        else pos = cap - 1;
        while (pos > 0 && key < keys[pos - 1]) {
            keys[pos] = keys[pos - 1];
            --pos;
        }
        keys[pos] = key;
        if (cnt == cap) {
            cut_key  = keys[cap - 1];
            cut_cost = static_cast<int32_t>(cut_key >> 32u);
        }
    }

    BOBCAT_FEC_SCALAR_FN inline void offer(int32_t cost, uint32_t msg) noexcept {
        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(cost)) << 32u) | static_cast<uint64_t>(msg);
        if (key >= cut_key) return;
        for (int i = 0; i < cnt; ++i) {
            if ((keys[i] & 0xFFFFFFFFULL) == msg) {
                if (key >= keys[i]) return;
                int pos = i;
                while (pos > 0 && key < keys[pos - 1]) {
                    keys[pos] = keys[pos - 1];
                    --pos;
                }
                keys[pos] = key;
                if (cnt == cap) {
                    cut_key  = keys[cap - 1];
                    cut_cost = static_cast<int32_t>(cut_key >> 32u);
                }
                return;
            }
        }
        int pos = cnt;
        if (cnt < cap) ++cnt;
        else pos = cap - 1;
        while (pos > 0 && key < keys[pos - 1]) {
            keys[pos] = keys[pos - 1];
            --pos;
        }
        keys[pos] = key;
        if (cnt == cap) {
            cut_key  = keys[cap - 1];
            cut_cost = static_cast<int32_t>(cut_key >> 32u);
        }
    }
};

// L1-resident <= 4 KiB workspace keeping all SIMD scratch buffers off the stack (`0` ZMM/Q spills)
struct alignas(64) Short32Workspace {
    Ebch32Spec    spec_storage;
#if BOBCAT_FEC_TU_ISA == 3
    alignas(64) uint32_t reduced[32];
#endif
    TopList64_U32 top;
    alignas(64) int8_t   rx_clamped[32];
    alignas(32) int8_t   y_rm[32];
    alignas(64) uint8_t  T_lo[8][16];
    alignas(64) uint8_t  T_hi[8][16];
    alignas(64) uint8_t  sub_nib[8][16];
    alignas(64) int16_t  W_oct[4][8][8];  // [oct][m][q3]
#if BOBCAT_FEC_TU_ISA == 2
    alignas(64) __m256i pair_abs[2][8];
#else
    alignas(64) int16_t  A_pair[2][8][8]; // [half][m][q3]
#endif
    alignas(64) int16_t  L_pk[8][8];      // [delta][q3]: (score << 3) | (7 - m0)
    alignas(64) int16_t  R_pk[8][8];      // [delta][q3]: (score << 3) | (7 - m2)
    alignas(64) int16_t  Tot[8][8];       // [delta][q3]: L_score + R_score
    alignas(32) int16_t  costs_tmp[16];
    alignas(16) int16_t  tmp_m[8];
    alignas(64) uint8_t  S_neg[4][8];     // [oct][m]: 8-bit sign mask across q3=0..7
    alignas(16) uint8_t  rm_shuf_lo_a[16];
    alignas(16) uint8_t  rm_shuf_hi_a[16];
    alignas(16) uint8_t  rm_shuf_lo_b[16];
    alignas(16) uint8_t  rm_shuf_hi_b[16];
    uint8_t              rm_to_wire[32];
    uint16_t             rm_basis_msg[16];
};
static_assert(sizeof(Short32Workspace) <= 4096u, "Short32Workspace must fit in <= 4 KiB");

struct Short32JudgeAdapter {
    BlockJudge &judge;
    uint32_t    k_mask;
    bool        has_pins;
    uint32_t    pin_mask;
    uint32_t    pin_bits;
    int         uf_cap;
    int         fast_cap;
    int         bal_cap;
    int         deep_cap;
    int         n_tested;
    uint32_t    tested[64];

    BOBCAT_FEC_SCALAR_FN Short32JudgeAdapter(BlockJudge &j) noexcept
        : judge(j),
          k_mask((j.req.k >= 32) ? 0xFFFFFFFFu : ((uint32_t{1} << j.req.k) - 1u)),
          has_pins(false),
          pin_mask(0u),
          pin_bits(0u),
          uf_cap(0),
          fast_cap(0),
          bal_cap(0),
          deep_cap(0),
          n_tested(0) {
        if (j.req.known_mask != nullptr && j.req.known_bits != nullptr) {
            pin_mask = static_cast<uint32_t>(j.req.known_mask[0]) & k_mask;
            pin_bits = static_cast<uint32_t>(j.req.known_bits[0]) & pin_mask;
            has_pins = (pin_mask != 0u);
        }
        if (j.live && !j.req.greedy_only) {
            compute_max_effort_stage_caps(
                j.req.effort, j.total_cap, uf_cap, fast_cap, bal_cap, deep_cap);
        } else if (j.req.greedy_only) {
            (void)j.open(BOBCAT_EFFORT_ULTRA_FAST, 1);
        } else {
            (void)j.open(j.req.effort, j.total_cap);
        }
    }

    BOBCAT_FEC_SCALAR_FN inline bool pins_ok(uint32_t u) const noexcept {
        return !has_pins || ((u & pin_mask) == pin_bits);
    }

    BOBCAT_FEC_SCALAR_FN inline bool remaining() const noexcept {
        return !judge.accepted && (judge.checks_used < judge.total_cap);
    }

    BOBCAT_FEC_SCALAR_FN inline void advance_open() noexcept {
        if (judge.accepted || !judge.live || judge.req.greedy_only) {
            return;
        }
        if (uf_cap > judge.checks_used) {
            (void)judge.open(BOBCAT_EFFORT_ULTRA_FAST, uf_cap);
        } else if (fast_cap > judge.checks_used) {
            (void)judge.open(BOBCAT_EFFORT_FAST, fast_cap);
        } else if (bal_cap > judge.checks_used) {
            (void)judge.open(BOBCAT_EFFORT_BALANCED, bal_cap);
        } else if (deep_cap > judge.checks_used) {
            (void)judge.open(BOBCAT_EFFORT_DEEP, deep_cap);
        }
    }

    BOBCAT_FEC_SCALAR_FN inline bool test_candidate(uint32_t u_raw) noexcept {
        if (!remaining()) {
            if (!judge.accepted && judge.checks_used >= judge.total_cap) {
                judge.budget_stopped = true;
            }
            return judge.accepted;
        }
        const uint32_t u = u_raw & k_mask;
        if (!pins_ok(u)) return false;

        for (int i = 0; i < n_tested; ++i) {
            if (tested[i] == u) return false;
        }
        if (n_tested < 64) tested[n_tested++] = u;

        advance_open();
        const bool ok = judge.verify_candidate_short2(u, 0);
        advance_open();
        return ok;
    }
};

BOBCAT_FEC_SCALAR_FN inline void unpack_perm_u64(uint8_t *dst, uint64_t w) noexcept {
    BOBCAT_FEC_NOVEC_LOOP
    for (int b = 0; b < 8; ++b) {
        dst[b] = static_cast<uint8_t>((w >> (8 * b)) & 0xFFu);
    }
}

BOBCAT_FEC_SCALAR_FN inline void unpack_pair_u32(uint32_t *dst, uint64_t w) noexcept {
    dst[0] = static_cast<uint32_t>(w & 0xFFFFFFFFULL);
    dst[1] = static_cast<uint32_t>(w >> 32u);
}

// The BCH builder selects rightmost pivots. Reduce its binary check
// columns in reverse order and carry the corresponding physical bits.
// Every dependent column yields one systematic generator row.
BOBCAT_FEC_SCALAR_FN inline bool resolve_bch_columns(int n, int k, Ebch32Spec &spec) noexcept {
    const int step = wire::formula::stride(n);
    const uint32_t mask = (1u << (n - k)) - 1u;
    uint64_t basis[26];
    uint32_t pivots = 0;
    int count = k, pos = 0;
    for (int j = n - 1; j >= 0; --j) {
        pos -= step;
        if (pos < 0) pos += n;
        const uint32_t col = bobcat::fec::short_data::checks.bits[j] & mask;
        uint64_t row = (uint64_t{1} << (pos + 32)) | col;
        while (uint32_t(row)) {
            const int bit = ctz32_swar(uint32_t(row));
            if (!(pivots & (1u << bit))) {
                pivots |= 1u << bit;
                basis[bit] = row;
                break;
            }
            row ^= basis[bit];
        }
        if (!uint32_t(row)) {
            if (!count) return false;
            spec.sys_perm[--count] = static_cast<uint8_t>(pos);
            spec.gen_wire[count] = uint32_t(row >> 32);
        }
    }
    spec.n = static_cast<uint8_t>(n);
    spec.k = static_cast<uint8_t>(k);
    return count == 0;
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) inline const Ebch32Spec &resolve_ebch32_spec(
    int n, int k, Ebch32Spec &storage, const uint8_t *plan) noexcept {
    if (n == 8 && k == 4) {
        storage.n = 8u; storage.k = 4u;
        unpack_perm_u64(storage.sys_perm, 0x0401060307020500ULL);
        unpack_pair_u32(storage.gen_wire + 0, 0x0000006a0000001bULL);
        unpack_pair_u32(storage.gen_wire + 2, 0x000000d800000056ULL);
        return storage;
    }
    if (n == 32 && k == 16) {
        storage.n = 32u; storage.k = 16u;
        unpack_perm_u64(storage.sys_perm +  0, 0x05121f0c19061300ULL);
        unpack_perm_u64(storage.sys_perm +  8, 0x1d0a1704111e0b18ULL);
        unpack_perm_u64(storage.sys_perm + 16, 0x081b0e0114071a0dULL);
        unpack_perm_u64(storage.sys_perm + 24, 0x100316091c0f0215ULL);
        unpack_pair_u32(storage.gen_wire +  0, 0x1858630e0861e30bULL);
        unpack_pair_u32(storage.gen_wire +  2, 0x1610e3861870e2c2ULL);
        unpack_pair_u32(storage.gen_wire +  4, 0x940161801451538cULL);
        unpack_pair_u32(storage.gen_wire +  6, 0x1061e02004654300ULL);
        unpack_pair_u32(storage.gen_wire +  8, 0x187028040100a30eULL);
        unpack_pair_u32(storage.gen_wire + 10, 0x1c0221064020e380ULL);
        unpack_pair_u32(storage.gen_wire + 12, 0x18d002880051031aULL);
        unpack_pair_u32(storage.gen_wire + 14, 0x3c61610c1440c680ULL);
        return storage;
    }
    if (!plan && n >= 17 && k >= 8 && n - k >= 6 &&
        !bobcat::fec::short_data::parent(n, k) && resolve_bch_columns(n, k, storage))
        return storage;
    wire::EbchShortCode code;
    if (plan) __builtin_memcpy(&code, plan, sizeof code);
    else wire::build_short_ebch_nk(n, k, code);
    storage.n = static_cast<uint8_t>(n);
    storage.k = static_cast<uint8_t>(k);
    unsigned different = 0;
    for (int i = 0; i < n; ++i) {
        storage.sys_perm[i] = code.sys_perm[i];
        different |= unsigned(code.sys_perm[i]) ^ unsigned(i);
    }
    for (int i = 0; i < k; ++i) {
        uint32_t r = static_cast<uint32_t>(code.r_words[i][0]);
        uint32_t word = 1u << code.sys_perm[i];
        if (!different) {
            word |= r << k;
        } else {
            while (r) {
                word |= 1u << code.sys_perm[k + ctz32_swar(r)];
                r &= r - 1;
            }
        }
        storage.gen_wire[i] = word;
    }
    return storage;
}

// ============================================================================
// 1. SIMD 32-Byte Copy (`clean_rx` is already clamped to [-127, +127]) + Hard/Erasure Masks
// ============================================================================

BOBCAT_SHORT32_SIMD_LEAF void extract_hard_and_erasure32(
    const I8 *clean_rx,
    int n,
    int8_t rx_clamped[32],
    uint32_t &zero_mask32,
    uint32_t &hard_mask32) noexcept {
    if (n == 32) {
#if (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 3)
        const __m256i raw = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(clean_rx));
        const __m256i z   = _mm256_setzero_si256();
        zero_mask32 = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(raw, z)));
        hard_mask32 = static_cast<uint32_t>(_mm256_movemask_epi8(raw));
        _mm256_store_si256(reinterpret_cast<__m256i *>(rx_clamped), raw);
        return;
#elif BOBCAT_FEC_TU_ISA == 1
        const __m128i r0 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(clean_rx));
        const __m128i r1 = _mm_loadu_si128(reinterpret_cast<const __m128i *>(clean_rx + 16));
        const __m128i z  = _mm_setzero_si128();
        zero_mask32 = static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(r0, z))) |
                      (static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(r1, z))) << 16u);
        hard_mask32 = static_cast<uint32_t>(_mm_movemask_epi8(r0)) |
                      (static_cast<uint32_t>(_mm_movemask_epi8(r1)) << 16u);
        _mm_store_si128(reinterpret_cast<__m128i *>(rx_clamped),      r0);
        _mm_store_si128(reinterpret_cast<__m128i *>(rx_clamped + 16), r1);
        return;
#elif BOBCAT_FEC_TU_ISA == 5
        const v128_t r0 = wasm_v128_load(clean_rx);
        const v128_t r1 = wasm_v128_load(clean_rx + 16);
        const v128_t z  = wasm_i8x16_splat(0);
        zero_mask32 = static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_i8x16_eq(r0, z))) |
                      (static_cast<uint32_t>(wasm_i8x16_bitmask(wasm_i8x16_eq(r1, z))) << 16u);
        hard_mask32 = static_cast<uint32_t>(wasm_i8x16_bitmask(r0)) |
                      (static_cast<uint32_t>(wasm_i8x16_bitmask(r1)) << 16u);
        wasm_v128_store(rx_clamped,      r0);
        wasm_v128_store(rx_clamped + 16, r1);
        return;
#elif BOBCAT_FEC_TU_ISA == 4
        const int8x16_t r0 = vld1q_s8(clean_rx);
        const int8x16_t r1 = vld1q_s8(clean_rx + 16);
        constexpr uint8_t kBitWeights[16] = {1,2,4,8,16,32,64,128, 1,2,4,8,16,32,64,128};
        const uint8x16_t bw = vld1q_u8(kBitWeights);
        const uint8x16_t z0 = vandq_u8(vceqq_s8(r0, vdupq_n_s8(0)), bw);
        const uint8x16_t z1 = vandq_u8(vceqq_s8(r1, vdupq_n_s8(0)), bw);
        zero_mask32 = static_cast<uint32_t>(vaddv_u8(vget_low_u8(z0))) |
                      (static_cast<uint32_t>(vaddv_u8(vget_high_u8(z0))) << 8u) |
                      (static_cast<uint32_t>(vaddv_u8(vget_low_u8(z1))) << 16u) |
                      (static_cast<uint32_t>(vaddv_u8(vget_high_u8(z1))) << 24u);
        const uint8x16_t n0 = vandq_u8(vcltq_s8(r0, vdupq_n_s8(0)), bw);
        const uint8x16_t n1 = vandq_u8(vcltq_s8(r1, vdupq_n_s8(0)), bw);
        hard_mask32 = static_cast<uint32_t>(vaddv_u8(vget_low_u8(n0))) |
                      (static_cast<uint32_t>(vaddv_u8(vget_high_u8(n0))) << 8u) |
                      (static_cast<uint32_t>(vaddv_u8(vget_low_u8(n1))) << 16u) |
                      (static_cast<uint32_t>(vaddv_u8(vget_high_u8(n1))) << 24u);
        vst1q_s8(rx_clamped,      r0);
        vst1q_s8(rx_clamped + 16, r1);
        return;
#endif
    }

    uint32_t zm = 0u;
    uint32_t hm = 0u;
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < n; ++j) {
        const int8_t v = clean_rx[j];
        rx_clamped[j] = v;
        if (v == 0) zm |= (uint32_t{1} << j);
        if (v < 0)  hm |= (uint32_t{1} << j);
    }
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = n; j < 32; ++j) {
        rx_clamped[j] = 0;
    }
    zero_mask32 = zm;
    hard_mask32 = hm;
}

// ============================================================================
// 2. Sub-Engine 1: (32, 16) RM(2, 5) 4-Octad 64-State Walsh-Trellis ML & List-64
// ============================================================================

#if (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 4) || (BOBCAT_FEC_TU_ISA == 5)
BOBCAT_SHORT32_SIMD_LEAF void compute_one_octad_v128(
    const int8_t *y,
    Short32Workspace &ws,
    int oct,
    int slot,
    bool add_tag) noexcept {
#if BOBCAT_FEC_TU_ISA == 1
    using V16 = __m128i;
    auto st16   = [](int16_t *p, V16 v) { _mm_store_si128(reinterpret_cast<__m128i *>(p), v); };
    auto sp16   = [](int16_t x) -> V16 { return _mm_set1_epi16(x); };
    auto add16  = [](V16 a, V16 b) -> V16 { return _mm_add_epi16(a, b); };
    auto sub16  = [](V16 a, V16 b) -> V16 { return _mm_sub_epi16(a, b); };
    auto xor16  = [](V16 a, V16 b) -> V16 { return _mm_xor_si128(a, b); };
    auto or16   = [](V16 a, V16 b) -> V16 { return _mm_or_si128(a, b); };
    auto abs16  = [](V16 a) -> V16 { return _mm_abs_epi16(a); };
    auto shl3   = [](V16 a) -> V16 { return _mm_slli_epi16(a, 3); };
    const V16 qs0 = _mm_set1_epi32(static_cast<int>(0xFFFF0000u));
    const V16 qs1 = _mm_set1_epi64x(static_cast<long long>(0xFFFFFFFF00000000ULL));
    const V16 qs2 = _mm_unpacklo_epi64(_mm_setzero_si128(), _mm_set1_epi16(-1));
#elif BOBCAT_FEC_TU_ISA == 4
    using V16 = int16x8_t;
    auto st16   = [](int16_t *p, V16 v) { vst1q_s16(p, v); };
    auto sp16   = [](int16_t x) -> V16 { return vdupq_n_s16(x); };
    auto add16  = [](V16 a, V16 b) -> V16 { return vaddq_s16(a, b); };
    auto sub16  = [](V16 a, V16 b) -> V16 { return vsubq_s16(a, b); };
    auto xor16  = [](V16 a, V16 b) -> V16 { return veorq_s16(a, b); };
    auto or16   = [](V16 a, V16 b) -> V16 { return vorrq_s16(a, b); };
    auto abs16  = [](V16 a) -> V16 { return vabsq_s16(a); };
    auto shl3   = [](V16 a) -> V16 { return vshlq_n_s16(a, 3); };
    auto negmsk = [](V16 a) -> uint8_t {
        const uint16x8_t m = vcltq_s16(a, vdupq_n_s16(0));
        const uint16x4_t wlo = vreinterpret_u16_u64(vdup_n_u64(0x0008000400020001ULL));
        const uint16x4_t whi = vreinterpret_u16_u64(vdup_n_u64(0x0080004000200010ULL));
        return static_cast<uint8_t>(vaddvq_u16(vandq_u16(m, vcombine_u16(wlo, whi))));
    };
    const V16 qs0 = vreinterpretq_s16_u32(vdupq_n_u32(0xFFFF0000u));
    const V16 qs1 = vreinterpretq_s16_u64(vdupq_n_u64(0xFFFFFFFF00000000ULL));
    const V16 qs2 = vcombine_s16(vdup_n_s16(0), vdup_n_s16(-1));
#else
    using V16 = v128_t;
    auto st16   = [](int16_t *p, V16 v) { wasm_v128_store(p, v); };
    auto sp16   = [](int16_t x) -> V16 { return wasm_i16x8_splat(x); };
    auto add16  = [](V16 a, V16 b) -> V16 { return wasm_i16x8_add(a, b); };
    auto sub16  = [](V16 a, V16 b) -> V16 { return wasm_i16x8_sub(a, b); };
    auto xor16  = [](V16 a, V16 b) -> V16 { return wasm_v128_xor(a, b); };
    auto or16   = [](V16 a, V16 b) -> V16 { return wasm_v128_or(a, b); };
    auto abs16  = [](V16 a) -> V16 { return wasm_i16x8_abs(a); };
    auto shl3   = [](V16 a) -> V16 { return wasm_i16x8_shl(a, 3); };
    const V16 qs0 = wasm_i32x4_splat(static_cast<int32_t>(0xFFFF0000u));
    const V16 qs1 = wasm_i64x2_splat(static_cast<int64_t>(0xFFFFFFFF00000000ULL));
    const V16 qs2 = wasm_i64x2_make(0, -1);
#endif
    const V16 qs3 = xor16(xor16(qs0, qs1), qs2);

    const int base = oct * 8;
    auto sg = [&](int16_t val, V16 s) -> V16 {
        const V16 v = sp16(val);
        return sub16(xor16(v, s), s);
    };
    const V16 v0 = sp16(y[base + 0]), lane_word_1 = sp16(y[base + 1]), lane_word_2 = sp16(y[base + 2]), v3 = sg(y[base + 3], qs0);
    const V16 v4 = sp16(y[base + 4]), v5 = sg(y[base + 5], qs1), v6 = sg(y[base + 6], qs2), v7 = sg(y[base + 7], qs3);

    const V16 a0 = add16(v0, lane_word_1), a1 = sub16(v0, lane_word_1);
    const V16 a2 = add16(lane_word_2, v3), a3 = sub16(lane_word_2, v3);
    const V16 a4 = add16(v4, v5), a5 = sub16(v4, v5);
    const V16 a6 = add16(v6, v7), a7 = sub16(v6, v7);

    V16 b0 = add16(a0, a2), b2 = sub16(a0, a2);
    V16 b1 = add16(a1, a3), b3 = sub16(a1, a3);
    V16 b4 = add16(a4, a6), b6 = sub16(a4, a6);
    V16 b5 = add16(a5, a7), b7 = sub16(a5, a7);

#if BOBCAT_FEC_TU_ISA == 1 && (defined(__GNUC__) || defined(__clang__))
    // Keep the two completed butterfly groups together in registers.
    __asm__("" : "+x"(b0), "+x"(b1), "+x"(b2), "+x"(b3),
                 "+x"(b4), "+x"(b5), "+x"(b6), "+x"(b7));
#endif
    const V16 w0 = add16(b0, b4), w4 = sub16(b0, b4);
    const V16 w1 = add16(b1, b5), w5 = sub16(b1, b5);
    const V16 w2 = add16(b2, b6), w6 = sub16(b2, b6);
    const V16 w3 = add16(b3, b7), w7 = sub16(b3, b7);

    auto save_m = [&](int m, V16 wm) noexcept {
        st16(ws.W_oct[oct][m], wm);
#if BOBCAT_FEC_TU_ISA == 4
        ws.S_neg[oct][m] = negmsk(wm);
#endif
        V16 ab = shl3(abs16(wm));
        if (add_tag) ab = or16(ab, sp16(static_cast<int16_t>(7 - m)));
        st16(ws.A_pair[slot][m], ab);
    };
    save_m(0, w0); save_m(4, w4); save_m(1, w1); save_m(5, w5);
    save_m(2, w2); save_m(6, w6); save_m(3, w3); save_m(7, w7);
}
#endif

// The Walsh coordinates depend only on the fixed systematic permutation.
// Use real 32-element maps during constant evaluation, without indexing
// across the ends of the 16-byte scoring rows.
struct WalshMap {
    uint8_t rm_to_wire[32], rm_shuf_lo_a[16], rm_shuf_hi_a[16], rm_shuf_lo_b[16], rm_shuf_hi_b[16];
    uint16_t rm_basis_msg[16];
};

consteval WalshMap make_walsh_map() {
    constexpr auto spec = wire::fixed_short_code<32,16>();
    WalshMap ws{};
    uint8_t log_tbl[32]{}, wire_to_rm[32]{};
    unsigned cur = 1u;
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < 31; ++j) {
        log_tbl[cur] = static_cast<uint8_t>(j);
        cur <<= 1u;
        if (cur & 32u) cur ^= 0x25u;
    }
    BOBCAT_FEC_NOVEC_LOOP
    for (int x = 0; x < 32; ++x) {
        const int col = (x == 0) ? 31 : static_cast<int>(log_tbl[x]);
        const uint8_t w = static_cast<uint8_t>((19 * col) & 31);
        ws.rm_to_wire[x] = w;
        wire_to_rm[w]    = static_cast<uint8_t>(x);
    }
    BOBCAT_FEC_NOVEC_LOOP
    for (int x = 0; x < 16; ++x) {
        const uint8_t wa = ws.rm_to_wire[x];
        ws.rm_shuf_lo_a[x] = (wa < 16u)  ? wa : 0x80u;
        ws.rm_shuf_hi_a[x] = (wa >= 16u) ? static_cast<uint8_t>(wa - 16u) : 0x80u;
        const uint8_t wb = ws.rm_to_wire[16 + x];
        ws.rm_shuf_lo_b[x] = (wb < 16u)  ? wb : 0x80u;
        ws.rm_shuf_hi_b[x] = (wb >= 16u) ? static_cast<uint8_t>(wb - 16u) : 0x80u;
    }
    BOBCAT_FEC_NOVEC_LOOP
    for (int j = 0; j < 16; ++j) {
        const uint16_t jbit = static_cast<uint16_t>(1u << j);
        const unsigned x    = wire_to_rm[spec.sys_perm[j]];
        const unsigned oct  = x >> 3u;
        const unsigned xh   = x & 7u;
        if ((xh & 3u) == 3u) ws.rm_basis_msg[0] |= jbit;
        if ((xh & 5u) == 5u) ws.rm_basis_msg[1] |= jbit;
        if ((xh & 6u) == 6u) ws.rm_basis_msg[2] |= jbit;
        for (unsigned b = 0u; b < 3u; ++b) {
            if ((xh >> b) & 1u) {
                if (oct == 0u || oct == 3u) ws.rm_basis_msg[3u + b] |= jbit;
                if (oct == 1u || oct == 3u) ws.rm_basis_msg[6u + b] |= jbit;
                if (oct == 2u || oct == 3u) ws.rm_basis_msg[9u + b] |= jbit;
            }
        }
        ws.rm_basis_msg[12u + oct] |= jbit;
    }
    return ws;
}

BOBCAT_FEC_SCALAR_FN inline void init_rm25_bijection_ws(Short32Workspace &ws) noexcept {
    constexpr auto map = make_walsh_map();
    #pragma GCC unroll 16
    for (unsigned i = 0; i < 16; ++i) {
#if BOBCAT_FEC_TU_ISA == 0
        ws.rm_to_wire[i] = map.rm_to_wire[i];
        ws.rm_to_wire[i+16] = map.rm_to_wire[i+16];
#else
        ws.rm_shuf_lo_a[i] = map.rm_shuf_lo_a[i];
        ws.rm_shuf_hi_a[i] = map.rm_shuf_hi_a[i];
        ws.rm_shuf_lo_b[i] = map.rm_shuf_lo_b[i];
        ws.rm_shuf_hi_b[i] = map.rm_shuf_hi_b[i];
#endif
        ws.rm_basis_msg[i] = map.rm_basis_msg[i];
    }
}

BOBCAT_SHORT32_SIMD_LEAF void compute_4octad_walsh_tables(
    const int8_t rx_wire[32],
    Short32Workspace &ws,
    int32_t &sum_abs_out,
    int16_t &max_corr_out) noexcept {
    int8_t *const y = ws.y_rm;
#if (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 3)
    const __m128i w0 = _mm_load_si128(reinterpret_cast<const __m128i *>(rx_wire));
    const __m128i w1 = _mm_load_si128(reinterpret_cast<const __m128i *>(rx_wire + 16));
    const __m128i ya = _mm_or_si128(
        _mm_shuffle_epi8(w0, _mm_load_si128(reinterpret_cast<const __m128i *>(ws.rm_shuf_lo_a))),
        _mm_shuffle_epi8(w1, _mm_load_si128(reinterpret_cast<const __m128i *>(ws.rm_shuf_hi_a))));
    const __m128i yb = _mm_or_si128(
        _mm_shuffle_epi8(w0, _mm_load_si128(reinterpret_cast<const __m128i *>(ws.rm_shuf_lo_b))),
        _mm_shuffle_epi8(w1, _mm_load_si128(reinterpret_cast<const __m128i *>(ws.rm_shuf_hi_b))));
    _mm_store_si128(reinterpret_cast<__m128i *>(y),      ya);
    _mm_store_si128(reinterpret_cast<__m128i *>(y + 16), yb);
#elif BOBCAT_FEC_TU_ISA == 4
    const uint8x16_t w0 = vreinterpretq_u8_s8(vld1q_s8(rx_wire));
    const uint8x16_t w1 = vreinterpretq_u8_s8(vld1q_s8(rx_wire + 16));
    const uint8x16_t ya = vorrq_u8(vqtbl1q_u8(w0, vld1q_u8(ws.rm_shuf_lo_a)),
                                   vqtbl1q_u8(w1, vld1q_u8(ws.rm_shuf_hi_a)));
    const uint8x16_t yb = vorrq_u8(vqtbl1q_u8(w0, vld1q_u8(ws.rm_shuf_lo_b)),
                                   vqtbl1q_u8(w1, vld1q_u8(ws.rm_shuf_hi_b)));
    vst1q_s8(y,      vreinterpretq_s8_u8(ya));
    vst1q_s8(y + 16, vreinterpretq_s8_u8(yb));
#elif BOBCAT_FEC_TU_ISA == 5
    const v128_t w0 = wasm_v128_load(rx_wire);
    const v128_t w1 = wasm_v128_load(rx_wire + 16);
    const v128_t ya = wasm_v128_or(wasm_i8x16_swizzle(w0, wasm_v128_load(ws.rm_shuf_lo_a)),
                                   wasm_i8x16_swizzle(w1, wasm_v128_load(ws.rm_shuf_hi_a)));
    const v128_t yb = wasm_v128_or(wasm_i8x16_swizzle(w0, wasm_v128_load(ws.rm_shuf_lo_b)),
                                   wasm_i8x16_swizzle(w1, wasm_v128_load(ws.rm_shuf_hi_b)));
    wasm_v128_store(y,      ya);
    wasm_v128_store(y + 16, yb);
#else
    BOBCAT_FEC_NOVEC_LOOP
    for (int x = 0; x < 32; ++x) y[x] = rx_wire[ws.rm_to_wire[x]];
#endif

    int32_t s_abs = 0;
    BOBCAT_FEC_NOVEC_LOOP
    for (int x = 0; x < 32; ++x) s_abs += mag(static_cast<int>(y[x]));
    sum_abs_out = s_abs;

#if BOBCAT_FEC_TU_ISA == 3
    const __m512i sgn3 = _mm512_set1_epi32(static_cast<int>(0xFFFF0000u));
    const __m512i sgn5 = _mm512_set1_epi64(static_cast<long long>(0xFFFFFFFF00000000ULL));
    const __m512i sgn6 = _mm512_broadcast_i32x4(_mm_unpacklo_epi64(_mm_setzero_si128(), _mm_set1_epi16(-1)));
    const __m512i sgn7 = _mm512_xor_si512(_mm512_xor_si512(sgn3, sgn5), sgn6);

    auto make_oct4_vec = [&](int xh) -> __m512i {
        const __m128i l0 = _mm_set1_epi16(static_cast<int16_t>(y[0  + xh]));
        const __m128i l1 = _mm_set1_epi16(static_cast<int16_t>(y[16 + xh]));
        const __m128i l2 = _mm_set1_epi16(static_cast<int16_t>(y[8  + xh]));
        const __m128i l3 = _mm_set1_epi16(static_cast<int16_t>(y[24 + xh]));
        const __m256i lo = _mm256_inserti128_si256(_mm256_castsi128_si256(l0), l1, 1);
        const __m256i hi = _mm256_inserti128_si256(_mm256_castsi128_si256(l2), l3, 1);
        return _mm512_inserti64x4(_mm512_castsi256_si512(lo), hi, 1);
    };
    auto apply_sgn = [](const __m512i v, const __m512i s) -> __m512i {
        return _mm512_sub_epi16(_mm512_xor_si512(v, s), s);
    };

    const __m512i v0 = make_oct4_vec(0);
    const __m512i lane_word_1 = make_oct4_vec(1);
    const __m512i lane_word_2 = make_oct4_vec(2);
    const __m512i v3 = apply_sgn(make_oct4_vec(3), sgn3);
    const __m512i v4 = make_oct4_vec(4);
    const __m512i v5 = apply_sgn(make_oct4_vec(5), sgn5);
    const __m512i v6 = apply_sgn(make_oct4_vec(6), sgn6);
    const __m512i v7 = apply_sgn(make_oct4_vec(7), sgn7);

    const __m512i a0 = _mm512_add_epi16(v0, lane_word_1), a1 = _mm512_sub_epi16(v0, lane_word_1);
    const __m512i a2 = _mm512_add_epi16(lane_word_2, v3), a3 = _mm512_sub_epi16(lane_word_2, v3);
    const __m512i a4 = _mm512_add_epi16(v4, v5), a5 = _mm512_sub_epi16(v4, v5);
    const __m512i a6 = _mm512_add_epi16(v6, v7), a7 = _mm512_sub_epi16(v6, v7);

    const __m512i b0 = _mm512_add_epi16(a0, a2), b2 = _mm512_sub_epi16(a0, a2);
    const __m512i b1 = _mm512_add_epi16(a1, a3), b3 = _mm512_sub_epi16(a1, a3);
    const __m512i b4 = _mm512_add_epi16(a4, a6), b6 = _mm512_sub_epi16(a4, a6);
    const __m512i b5 = _mm512_add_epi16(a5, a7), b7 = _mm512_sub_epi16(a5, a7);

    const __m512i w0_512 = _mm512_add_epi16(b0, b4), w4_512 = _mm512_sub_epi16(b0, b4);
    const __m512i w1_512 = _mm512_add_epi16(b1, b5), w5_512 = _mm512_sub_epi16(b1, b5);
    const __m512i w2_512 = _mm512_add_epi16(b2, b6), w6_512 = _mm512_sub_epi16(b2, b6);
    const __m512i w3_512 = _mm512_add_epi16(b3, b7), w7_512 = _mm512_sub_epi16(b3, b7);

    __m256i AE[8], AO[8];
    const __m512i z512 = _mm512_setzero_si512();
    auto store_and_split_m = [&](int m, const __m512i wm) noexcept {
        const uint32_t neg32 = static_cast<uint32_t>(_mm512_cmpgt_epi16_mask(z512, wm));
        ws.S_neg[0][m] = static_cast<uint8_t>(neg32 & 0xFFu);
        ws.S_neg[2][m] = static_cast<uint8_t>((neg32 >> 8u) & 0xFFu);
        ws.S_neg[1][m] = static_cast<uint8_t>((neg32 >> 16u) & 0xFFu);
        ws.S_neg[3][m] = static_cast<uint8_t>((neg32 >> 24u) & 0xFFu);

        const __m256i w_ev = _mm512_castsi512_si256(wm);
        const __m256i w_od = _mm512_extracti64x4_epi64(wm, 1);
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.W_oct[0][m]), _mm256_castsi256_si128(w_ev));
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.W_oct[2][m]), _mm256_extracti128_si256(w_ev, 1));
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.W_oct[1][m]), _mm256_castsi256_si128(w_od));
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.W_oct[3][m]), _mm256_extracti128_si256(w_od, 1));

        const __m512i ab = _mm512_slli_epi16(_mm512_abs_epi16(wm), 3);
        AE[m] = _mm256_or_si256(_mm512_castsi512_si256(ab), _mm256_set1_epi16(static_cast<int16_t>(7 - m)));
        AO[m] = _mm512_extracti64x4_epi64(ab, 1);
    };
    store_and_split_m(0, w0_512);
    store_and_split_m(1, w1_512);
    store_and_split_m(2, w2_512);
    store_and_split_m(3, w3_512);
    store_and_split_m(4, w4_512);
    store_and_split_m(5, w5_512);
    store_and_split_m(6, w6_512);
    store_and_split_m(7, w7_512);

    __m128i max_tot_v = _mm_set1_epi16(-32768);
    for (int d = 0; d < 8; d += 2) {
        __m512i best2 = _mm512_add_epi16(
            _mm512_inserti64x4(_mm512_castsi256_si512(AE[0]), AE[0], 1),
            _mm512_inserti64x4(_mm512_castsi256_si512(AO[d]), AO[d + 1], 1));
        for (int m = 1; m < 8; ++m) {
            const __m512i cand = _mm512_add_epi16(
                _mm512_inserti64x4(_mm512_castsi256_si512(AE[m]), AE[m], 1),
                _mm512_inserti64x4(_mm512_castsi256_si512(AO[m ^ d]), AO[m ^ (d + 1)], 1));
            best2 = _mm512_max_epi16(best2, cand);
        }
        const __m256i lr0 = _mm512_castsi512_si256(best2);
        const __m256i lr1 = _mm512_extracti64x4_epi64(best2, 1);

        const __m128i l0 = _mm256_castsi256_si128(lr0);
        const __m128i r0 = _mm256_extracti128_si256(lr0, 1);
        const __m128i l1 = _mm256_castsi256_si128(lr1);
        const __m128i r1 = _mm256_extracti128_si256(lr1, 1);

        _mm_store_si128(reinterpret_cast<__m128i *>(ws.L_pk[d]),     l0);
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.R_pk[d]),     r0);
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.L_pk[d + 1]), l1);
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.R_pk[d + 1]), r1);

        const __m128i t0 = _mm_add_epi16(_mm_srli_epi16(l0, 3), _mm_srli_epi16(r0, 3));
        const __m128i t1 = _mm_add_epi16(_mm_srli_epi16(l1, 3), _mm_srli_epi16(r1, 3));
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.Tot[d]),     t0);
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.Tot[d + 1]), t1);
        max_tot_v = _mm_max_epi16(max_tot_v, _mm_max_epi16(t0, t1));
    }
    max_tot_v = _mm_max_epi16(max_tot_v, _mm_srli_si128(max_tot_v, 8));
    max_tot_v = _mm_max_epi16(max_tot_v, _mm_srli_si128(max_tot_v, 4));
    max_tot_v = _mm_max_epi16(max_tot_v, _mm_srli_si128(max_tot_v, 2));
    max_corr_out = static_cast<int16_t>(_mm_cvtsi128_si32(max_tot_v));
    return;

#elif BOBCAT_FEC_TU_ISA == 2
    auto run_pair_fwht = [&](int base_lo, int base_hi, int oct_lo, int oct_hi,
                             __m256i out_abs[8], bool add_tag) __attribute__((noinline)) {
        const __m256i sgn3 = _mm256_set1_epi32(static_cast<int>(0xFFFF0000u));
        const __m256i sgn5 = _mm256_set1_epi64x(static_cast<long long>(0xFFFFFFFF00000000ULL));
        const __m256i sgn6 = _mm256_broadcastsi128_si256(_mm_unpacklo_epi64(_mm_setzero_si128(), _mm_set1_epi16(-1)));
        const __m256i sgn7 = _mm256_xor_si256(_mm256_xor_si256(sgn3, sgn5), sgn6);
        auto mk = [&](int xh) -> __m256i {
            const __m128i a = _mm_set1_epi16(static_cast<int16_t>(y[base_lo + xh]));
            const __m128i b = _mm_set1_epi16(static_cast<int16_t>(y[base_hi + xh]));
            return _mm256_inserti128_si256(_mm256_castsi128_si256(a), b, 1);
        };
        auto sg = [](const __m256i v, const __m256i s) -> __m256i {
            return _mm256_sub_epi16(_mm256_xor_si256(v, s), s);
        };
        const __m256i v0 = mk(0), lane_word_1 = mk(1), lane_word_2 = mk(2), v3 = sg(mk(3), sgn3);
        const __m256i v4 = mk(4), v5 = sg(mk(5), sgn5), v6 = sg(mk(6), sgn6), v7 = sg(mk(7), sgn7);

        const __m256i a0 = _mm256_add_epi16(v0, lane_word_1), a1 = _mm256_sub_epi16(v0, lane_word_1);
        const __m256i a2 = _mm256_add_epi16(lane_word_2, v3), a3 = _mm256_sub_epi16(lane_word_2, v3);
        const __m256i a4 = _mm256_add_epi16(v4, v5), a5 = _mm256_sub_epi16(v4, v5);
        const __m256i a6 = _mm256_add_epi16(v6, v7), a7 = _mm256_sub_epi16(v6, v7);

        __m256i b0 = _mm256_add_epi16(a0, a2), b2 = _mm256_sub_epi16(a0, a2);
        __m256i b1 = _mm256_add_epi16(a1, a3), b3 = _mm256_sub_epi16(a1, a3);
        __m256i b4 = _mm256_add_epi16(a4, a6), b6 = _mm256_sub_epi16(a4, a6);
        __m256i b5 = _mm256_add_epi16(a5, a7), b7 = _mm256_sub_epi16(a5, a7);

#if defined(__GNUC__) || defined(__clang__)
        // Keep the two completed butterfly groups together in registers.
        __asm__("" : "+x"(b0), "+x"(b1), "+x"(b2), "+x"(b3),
                     "+x"(b4), "+x"(b5), "+x"(b6), "+x"(b7));
#endif
        auto save = [&](int m, __m256i coeff) noexcept {
            _mm_store_si128(reinterpret_cast<__m128i *>(ws.W_oct[oct_lo][m]), _mm256_castsi256_si128(coeff));
            _mm_store_si128(reinterpret_cast<__m128i *>(ws.W_oct[oct_hi][m]), _mm256_extracti128_si256(coeff, 1));
            __m256i ab = _mm256_slli_epi16(_mm256_abs_epi16(coeff), 3);
            if (add_tag) ab = _mm256_or_si256(ab, _mm256_set1_epi16(static_cast<int16_t>(7 - m)));
            out_abs[m] = ab;
#if defined(__GNUC__) || defined(__clang__)
            __asm__ volatile("" ::: "memory");
#endif
        };
        save(0, _mm256_add_epi16(b0, b4)); save(4, _mm256_sub_epi16(b0, b4));
        save(1, _mm256_add_epi16(b1, b5)); save(5, _mm256_sub_epi16(b1, b5));
        save(2, _mm256_add_epi16(b2, b6)); save(6, _mm256_sub_epi16(b2, b6));
        save(3, _mm256_add_epi16(b3, b7)); save(7, _mm256_sub_epi16(b3, b7));
    };

    // One 256-bit half per transform. Keep the first result in the
    // caller's aligned scratch while the other half occupies the registers.
    auto &AE = ws.pair_abs[0];
    auto &AO = ws.pair_abs[1];
    run_pair_fwht(0, 16, 0, 2, AE, true);
    run_pair_fwht(8, 24, 1, 3, AO, false);

    __m128i max_tot_v = _mm_set1_epi16(-32768);
    for (int d = 0; d < 8; ++d) {
        __m256i best = _mm256_add_epi16(AE[0], AO[d]);
        for (int m = 1; m < 8; ++m) {
            best = _mm256_max_epi16(best, _mm256_add_epi16(AE[m], AO[m ^ d]));
        }
        const __m128i l0 = _mm256_castsi256_si128(best);
        const __m128i r0 = _mm256_extracti128_si256(best, 1);
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.L_pk[d]), l0);
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.R_pk[d]), r0);
        const __m128i t0 = _mm_add_epi16(_mm_srli_epi16(l0, 3), _mm_srli_epi16(r0, 3));
        _mm_store_si128(reinterpret_cast<__m128i *>(ws.Tot[d]), t0);
        max_tot_v = _mm_max_epi16(max_tot_v, t0);
    }
    max_tot_v = _mm_max_epi16(max_tot_v, _mm_srli_si128(max_tot_v, 8));
    max_tot_v = _mm_max_epi16(max_tot_v, _mm_srli_si128(max_tot_v, 4));
    max_tot_v = _mm_max_epi16(max_tot_v, _mm_srli_si128(max_tot_v, 2));
    max_corr_out = static_cast<int16_t>(_mm_cvtsi128_si32(max_tot_v));
    return;

#elif (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 4) || (BOBCAT_FEC_TU_ISA == 5)
#if BOBCAT_FEC_TU_ISA == 1
    using V16 = __m128i;
    auto ld16  = [](const int16_t *p) -> V16 { return _mm_load_si128(reinterpret_cast<const __m128i *>(p)); };
    auto st16  = [](int16_t *p, V16 v) { _mm_store_si128(reinterpret_cast<__m128i *>(p), v); };
    auto add16 = [](V16 a, V16 b) -> V16 { return _mm_add_epi16(a, b); };
    auto max16 = [](V16 a, V16 b) -> V16 { return _mm_max_epi16(a, b); };
    auto shr3  = [](V16 a) -> V16 { return _mm_srli_epi16(a, 3); };
#elif BOBCAT_FEC_TU_ISA == 4
    using V16 = int16x8_t;
    auto ld16  = [](const int16_t *p) -> V16 { return vld1q_s16(p); };
    auto st16  = [](int16_t *p, V16 v) { vst1q_s16(p, v); };
    auto add16 = [](V16 a, V16 b) -> V16 { return vaddq_s16(a, b); };
    auto max16 = [](V16 a, V16 b) -> V16 { return vmaxq_s16(a, b); };
    auto shr3  = [](V16 a) -> V16 { return vshrq_n_s16(a, 3); };
#else
    using V16 = v128_t;
    auto ld16  = [](const int16_t *p) -> V16 { return wasm_v128_load(p); };
    auto st16  = [](int16_t *p, V16 v) { wasm_v128_store(p, v); };
    auto add16 = [](V16 a, V16 b) -> V16 { return wasm_i16x8_add(a, b); };
    auto max16 = [](V16 a, V16 b) -> V16 { return wasm_i16x8_max(a, b); };
    auto shr3  = [](V16 a) -> V16 { return wasm_i16x8_shr(a, 3); };
#endif

    compute_one_octad_v128(y, ws, 0, 0, true);
    compute_one_octad_v128(y, ws, 1, 1, false);
    for (int d = 0; d < 8; ++d) {
        V16 bl = add16(ld16(ws.A_pair[0][0]), ld16(ws.A_pair[1][d]));
        for (int m = 1; m < 8; ++m) {
            bl = max16(bl, add16(ld16(ws.A_pair[0][m]), ld16(ws.A_pair[1][m ^ d])));
        }
        st16(ws.L_pk[d], bl);
    }

    compute_one_octad_v128(y, ws, 2, 0, true);
    compute_one_octad_v128(y, ws, 3, 1, false);
    for (int d = 0; d < 8; ++d) {
        V16 br = add16(ld16(ws.A_pair[0][0]), ld16(ws.A_pair[1][d]));
        for (int m = 1; m < 8; ++m) {
            br = max16(br, add16(ld16(ws.A_pair[0][m]), ld16(ws.A_pair[1][m ^ d])));
        }
        st16(ws.R_pk[d], br);
        const V16 bl  = ld16(ws.L_pk[d]);
        const V16 tot = add16(shr3(bl), shr3(br));
        st16(ws.Tot[d], tot);
    }
    const V16 m01 = max16(ld16(ws.Tot[0]), ld16(ws.Tot[1]));
    const V16 m23 = max16(ld16(ws.Tot[2]), ld16(ws.Tot[3]));
    const V16 m45 = max16(ld16(ws.Tot[4]), ld16(ws.Tot[5]));
    const V16 m67 = max16(ld16(ws.Tot[6]), ld16(ws.Tot[7]));
    const V16 max_tot_v = max16(max16(m01, m23), max16(m45, m67));
    st16(ws.tmp_m, max_tot_v);
    int16_t mc = ws.tmp_m[0];
    BOBCAT_FEC_NOVEC_LOOP
    for (int i = 1; i < 8; ++i) if (ws.tmp_m[i] > mc) mc = ws.tmp_m[i];
    max_corr_out = mc;
    return;

#else
    BOBCAT_FEC_NOVEC_LOOP
    for (int oct = 0; oct < 4; ++oct) {
        const int base = oct * 8;
        BOBCAT_FEC_NOVEC_LOOP
        for (int q3 = 0; q3 < 8; ++q3) {
            const int16_t v0 = y[base + 0];
            const int16_t lane_word_1 = y[base + 1];
            const int16_t lane_word_2 = y[base + 2];
            const int16_t v3 = (q3 & 1) ? static_cast<int16_t>(-y[base + 3]) : static_cast<int16_t>(y[base + 3]);
            const int16_t v4 = y[base + 4];
            const int16_t v5 = (q3 & 2) ? static_cast<int16_t>(-y[base + 5]) : static_cast<int16_t>(y[base + 5]);
            const int16_t v6 = (q3 & 4) ? static_cast<int16_t>(-y[base + 6]) : static_cast<int16_t>(y[base + 6]);
            const int16_t v7 = ((q3 ^ (q3 >> 1) ^ (q3 >> 2)) & 1)
                                   ? static_cast<int16_t>(-y[base + 7])
                                   : static_cast<int16_t>(y[base + 7]);

            const int16_t a0 = v0 + lane_word_1, a1 = v0 - lane_word_1, a2 = lane_word_2 + v3, a3 = lane_word_2 - v3;
            const int16_t a4 = v4 + v5, a5 = v4 - v5, a6 = v6 + v7, a7 = v6 - v7;
            const int16_t b0 = a0 + a2, b2 = a0 - a2, b1 = a1 + a3, b3 = a1 - a3;
            const int16_t b4 = a4 + a6, b6 = a4 - a6, b5 = a5 + a7, b7 = a5 - a7;

            const int16_t w[8] = {
                static_cast<int16_t>(b0 + b4), static_cast<int16_t>(b1 + b5),
                static_cast<int16_t>(b2 + b6), static_cast<int16_t>(b3 + b7),
                static_cast<int16_t>(b0 - b4), static_cast<int16_t>(b1 - b5),
                static_cast<int16_t>(b2 - b6), static_cast<int16_t>(b3 - b7),
            };
            BOBCAT_FEC_NOVEC_LOOP
            for (int m = 0; m < 8; ++m) {
                ws.W_oct[oct][m][q3] = w[m];
                if (q3 == 0) ws.S_neg[oct][m] = 0u;
                if (w[m] < 0) ws.S_neg[oct][m] |= static_cast<uint8_t>(1u << q3);
            }
        }
    }
    int16_t mc = -32768;
    BOBCAT_FEC_NOVEC_LOOP
    for (int d = 0; d < 8; ++d) {
        BOBCAT_FEC_NOVEC_LOOP
        for (int q3 = 0; q3 < 8; ++q3) {
            int16_t bl = -32768, br = -32768;
            BOBCAT_FEC_NOVEC_LOOP
            for (int m = 0; m < 8; ++m) {
                const int16_t cl = static_cast<int16_t>(((mag(ws.W_oct[0][m][q3]) + mag(ws.W_oct[1][m ^ d][q3])) << 3) | (7 - m));
                const int16_t cr = static_cast<int16_t>(((mag(ws.W_oct[2][m][q3]) + mag(ws.W_oct[3][m ^ d][q3])) << 3) | (7 - m));
                if (cl > bl) bl = cl;
                if (cr > br) br = cr;
            }
            ws.L_pk[d][q3] = bl;
            ws.R_pk[d][q3] = br;
            const int16_t tot = static_cast<int16_t>((bl >> 3) + (br >> 3));
            ws.Tot[d][q3] = tot;
            if (tot > mc) mc = tot;
        }
    }
    max_corr_out = mc;
#endif
}

inline uint16_t rm_tuple_to_sys_msg(
    const Short32Workspace &ws,
    unsigned q3, unsigned m0, unsigned m1, unsigned m2,
    unsigned s0, unsigned s1, unsigned s2, unsigned s3) noexcept {
    unsigned r = q3 | (m0 << 3u) | (m1 << 6u) | (m2 << 9u) |
                 (s0 << 12u) | (s1 << 13u) | (s2 << 14u) | (s3 << 15u);
    uint16_t msg = 0u;
    while (r != 0u) {
        const int bi = ctz32_swar(r);
        msg ^= ws.rm_basis_msg[bi];
        r &= (r - 1u);
    }
    return msg;
}

#if BOBCAT_MAX_BLOCK > 256 && BOBCAT_FEC_TU_ISA == 3
// Tot contains eight rows of eight 16-bit Walsh sums. A single
// matching bit identifies the only row and column eligible for the
// early ML path. The existing half-score tie checks still apply.
BOBCAT_SHORT32_SIMD_LEAF uint64_t rm25_peak_mask(const Short32Workspace &ws, int16_t peak) noexcept {
    const auto target = _mm512_set1_epi16(peak);
    const auto lo = _mm512_cmpeq_epi16_mask(_mm512_load_si512(ws.Tot[0]), target);
    const auto hi = _mm512_cmpeq_epi16_mask(_mm512_load_si512(ws.Tot[4]), target);
    return uint64_t(lo) | (uint64_t(hi) << 32);
}
#endif

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) bool solve_rm25_4octad(
    const int8_t rx_clamped[32],
    Short32Workspace &ws,
    Short32JudgeAdapter &adapter,
    int num_pins) noexcept {
    init_rm25_bijection_ws(ws);
    int32_t sum_abs = 0;
    int16_t max_corr = 0;
    compute_4octad_walsh_tables(rx_clamped, ws, sum_abs, max_corr);

#if BOBCAT_MAX_BLOCK > 256 && BOBCAT_FEC_TU_ISA == 3
    const uint64_t hits = rm25_peak_mask(ws, max_corr);
    const int hit_cnt = hits && !(hits & (hits - 1));
    const int pos = hit_cnt ? wire::formula::ctz64_wire(hits) : 0;
    const int best_d = pos / 8, best_q3 = pos % 8;
#else
    int hit_cnt = 0;
    int best_d = 0, best_q3 = 0;
    for (int d = 0; d < 8; ++d) {
        for (int q3 = 0; q3 < 8; ++q3) {
            if (ws.Tot[d][q3] == max_corr) {
                ++hit_cnt;
                best_d  = d;
                best_q3 = q3;
            }
        }
    }
#endif

    bool unique_ml = false;
    if (hit_cnt == 1) {
        const int16_t l_pk = ws.L_pk[best_d][best_q3];
        const int16_t r_pk = ws.R_pk[best_d][best_q3];
        const unsigned m0 = static_cast<unsigned>(7 - (l_pk & 7));
        const unsigned m1 = m0 ^ static_cast<unsigned>(best_d);
        const unsigned m2 = static_cast<unsigned>(7 - (r_pk & 7));
        const unsigned m3 = m2 ^ static_cast<unsigned>(best_d);
        const int l_sc = l_pk >> 3;
        const int r_sc = r_pk >> 3;

        const int16_t w0 = ws.W_oct[0][m0][best_q3];
        const int16_t w1 = ws.W_oct[1][m1][best_q3];
        const int16_t w2 = ws.W_oct[2][m2][best_q3];
        const int16_t w3 = ws.W_oct[3][m3][best_q3];

        unique_ml = (w0 != 0) && (w1 != 0) && (w2 != 0) && (w3 != 0);
        if (unique_ml) {
            for (unsigned m = 0; m < 8u; ++m) {
                if (m != m0 && (mag(ws.W_oct[0][m][best_q3]) + mag(ws.W_oct[1][m ^ unsigned(best_d)][best_q3])) == l_sc) {
                    unique_ml = false;
                    break;
                }
                if (m != m2 && (mag(ws.W_oct[2][m][best_q3]) + mag(ws.W_oct[3][m ^ unsigned(best_d)][best_q3])) == r_sc) {
                    unique_ml = false;
                    break;
                }
            }
        }

        if (unique_ml) {
            const uint16_t msg16 = rm_tuple_to_sys_msg(
                ws, static_cast<unsigned>(best_q3), m0, m1, m2,
                (w0 < 0) ? 1u : 0u, (w1 < 0) ? 1u : 0u,
                (w2 < 0) ? 1u : 0u, (w3 < 0) ? 1u : 0u);
            if (adapter.pins_ok(msg16)) {
                if (adapter.test_candidate(msg16) || !adapter.remaining()) {
                    return true;
                }
            }
        }
    }

    struct HalfCand {
        int16_t corr;
        uint8_t m;
        uint8_t s_lo;
        uint8_t s_hi;
    };
    HalfCand L_list[32], R_list[32];

    auto scan_above_thresh = [&](int thresh_init) noexcept {
        int thresh = thresh_init;
        for (int d = 0; d < 8; ++d) {
            for (int q3 = 0; q3 < 8; ++q3) {
                if (ws.Tot[d][q3] < thresh) continue;
                const int l_peak = ws.L_pk[d][q3] >> 3;
                const int r_peak = ws.R_pk[d][q3] >> 3;
                const int l_min  = thresh - r_peak;
                const int r_min  = thresh - l_peak;

                int nl = 0, nr = 0;
                for (unsigned m = 0; m < 8u; ++m) {
                    const int w0 = ws.W_oct[0][m][q3];
                    const int w1 = ws.W_oct[1][m ^ unsigned(d)][q3];
                    if (mag(w0) + mag(w1) >= l_min) {
                        for (unsigned s0 = 0; s0 < 2u; ++s0) {
                            const int c0 = s0 ? -w0 : w0;
                            for (unsigned s1 = 0; s1 < 2u; ++s1) {
                                const int cl = c0 + (s1 ? -w1 : w1);
                                if (cl >= l_min) {
                                    L_list[nl++] = {static_cast<int16_t>(cl), static_cast<uint8_t>(m),
                                                    static_cast<uint8_t>(s0), static_cast<uint8_t>(s1)};
                                }
                            }
                        }
                    }
                    const int w2 = ws.W_oct[2][m][q3];
                    const int w3 = ws.W_oct[3][m ^ unsigned(d)][q3];
                    if (mag(w2) + mag(w3) >= r_min) {
                        for (unsigned s2 = 0; s2 < 2u; ++s2) {
                            const int c2 = s2 ? -w2 : w2;
                            for (unsigned s3 = 0; s3 < 2u; ++s3) {
                                const int cr = c2 + (s3 ? -w3 : w3);
                                if (cr >= r_min) {
                                    int pos = nr++;
                                    while (pos > 0 && cr > R_list[pos - 1].corr) {
                                        R_list[pos] = R_list[pos - 1];
                                        --pos;
                                    }
                                    R_list[pos] = {static_cast<int16_t>(cr), static_cast<uint8_t>(m),
                                                   static_cast<uint8_t>(s2), static_cast<uint8_t>(s3)};
                                }
                            }
                        }
                    }
                }

                for (int il = 0; il < nl; ++il) {
                    const auto &lc = L_list[il];
                    const int need_r = thresh - lc.corr;
                    for (int ir = 0; ir < nr; ++ir) {
                        const auto &rc = R_list[ir];
                        if (rc.corr < need_r) break;
                        const int corr = static_cast<int>(lc.corr) + static_cast<int>(rc.corr);
                        const int32_t cost = (sum_abs - corr) >> 1;
                        if (cost > ws.top.cut_cost) break;
                        const uint16_t msg16 = rm_tuple_to_sys_msg(
                            ws, static_cast<unsigned>(q3),
                            lc.m, lc.m ^ static_cast<unsigned>(d), rc.m,
                            lc.s_lo, lc.s_hi, rc.s_lo, rc.s_hi);
                        if (num_pins > 0 && !adapter.pins_ok(msg16)) continue;
                        ws.top.offer_unique(cost, msg16);
                        if (ws.top.cnt == ws.top.cap) {
                            const int new_thresh = sum_abs - 2 * ws.top.cut_cost;
                            if (new_thresh > thresh) thresh = new_thresh;
                        }
                    }
                }
            }
        }
    };

    const int target_b = mn(64, adapter.judge.total_cap);

    if (!unique_ml && adapter.judge.live && target_b > 1 && num_pins == 0) {
        ws.top.init(target_b);
        scan_above_thresh(max_corr);
        for (int i = 0; i < ws.top.cnt && adapter.remaining(); ++i) {
            const uint32_t msg = static_cast<uint32_t>(ws.top.keys[i] & 0xFFFFFFFFULL);
            if (adapter.test_candidate(msg)) return true;
        }
        if (!adapter.remaining()) return true;
    }

    ws.top.init(target_b);

    int thresh_0 = max_corr;
    if (target_b > 1 || num_pins > 0) {
        alignas(8) uint16_t delta_hist[256];
        zero_bytes_novec(delta_hist, sizeof(delta_hist));
        auto record_corr = [&](int c) noexcept {
            int dcost = (static_cast<int>(max_corr) - c) >> 1;
            if (dcost < 0) dcost = 0;
            int bucket = dcost >> 3;
            if (bucket > 255) bucket = 255;
            ++delta_hist[bucket];
        };
        for (int d = 0; d < 8; ++d) {
            for (int q3 = 0; q3 < 8; ++q3) {
                const int tot = ws.Tot[d][q3];
                record_corr(tot);
                const unsigned m0_best = static_cast<unsigned>(7 - (ws.L_pk[d][q3] & 7));
                const unsigned m2_best = static_cast<unsigned>(7 - (ws.R_pk[d][q3] & 7));
                const int r_best = ws.R_pk[d][q3] >> 3;
                const int l_best = ws.L_pk[d][q3] >> 3;
                for (unsigned m = 0; m < 8u; ++m) {
                    if (m != m0_best) {
                        record_corr(mag(ws.W_oct[0][m][q3]) + mag(ws.W_oct[1][m ^ unsigned(d)][q3]) + r_best);
                    }
                    if (m != m2_best) {
                        record_corr(l_best + mag(ws.W_oct[2][m][q3]) + mag(ws.W_oct[3][m ^ unsigned(d)][q3]));
                    }
                }
                record_corr(tot - 2 * mag(ws.W_oct[0][m0_best][q3]));
                record_corr(tot - 2 * mag(ws.W_oct[1][m0_best ^ unsigned(d)][q3]));
                record_corr(tot - 2 * mag(ws.W_oct[2][m2_best][q3]));
                record_corr(tot - 2 * mag(ws.W_oct[3][m2_best ^ unsigned(d)][q3]));
            }
        }
        const int want_cnt = (num_pins > 0) ? ((target_b << (num_pins + 1)) + 48) : target_b;
        auto find_thresh_for = [&](int wcnt) noexcept -> int {
            int acc = 0;
            int sb  = 255;
            for (int b = 0; b < 256; ++b) {
                acc += delta_hist[b];
                if (acc >= wcnt) { sb = b; break; }
            }
            return (sb < 255) ? (static_cast<int>(max_corr) - 2 * (8 * sb + 7)) : -32768;
        };

        if (num_pins > 0 && adapter.judge.live && target_b > 1) {
            const int pcap = mn(target_b, 8);
            const int th8  = find_thresh_for((pcap << num_pins) + 32);
            ws.top.init(pcap);
            scan_above_thresh(th8);
            if (ws.top.cnt == pcap) {
                for (int i = 0; i < pcap && adapter.remaining(); ++i) {
                    const uint32_t mp = static_cast<uint32_t>(ws.top.keys[i] & 0xFFFFFFFFULL);
                    if (adapter.test_candidate(mp)) return true;
                }
                if (!adapter.remaining()) return true;
            }
            ws.top.init(target_b);
        }

        thresh_0 = find_thresh_for(want_cnt);
    }

    scan_above_thresh(thresh_0);

    if (num_pins > 0 && ws.top.cnt < target_b && thresh_0 > -32768) {
        return false;
    }

    for (int i = 0; i < ws.top.cnt && adapter.remaining(); ++i) {
        const uint32_t msg = static_cast<uint32_t>(ws.top.keys[i] & 0xFFFFFFFFULL);
        if (adapter.test_candidate(msg)) return true;
    }
    return true;
}

// ============================================================================
// 3. 6-ISA 8-Nibble `pshufb` / `vqtbl1q` / `swizzle` Parallel 16-Codeword Scorer
// ============================================================================

BOBCAT_FEC_SCALAR_FN void build_nibble_cost_tables(
    const int8_t rx_clamped[32],
    int n,
    Short32Workspace &ws) noexcept {
    const int n_nibs = (n + 3) >> 2;
    int16_t *c16 = ws.costs_tmp; // reuse idle workspace array (0 stack vectorization!)
    for (int b = 0; b < n_nibs; ++b) {
        int base_c = 0;
        int dv0 = 0, dv1 = 0, dv2 = 0, dv3 = 0;
        BOBCAT_FEC_NOVEC_LOOP
        for (int r = 0; r < 4; ++r) {
            const int idx = 4 * b + r;
            const int v = (idx < n) ? static_cast<int>(rx_clamped[idx]) : 0;
            if (v < 0) base_c += -v;
            if (r == 0) dv0 = v;
            else if (r == 1) dv1 = v;
            else if (r == 2) dv2 = v;
            else dv3 = v;
        }
        c16[0] = static_cast<int16_t>(base_c);
        BOBCAT_FEC_NOVEC_LOOP
        for (int m = 1; m < 16; ++m) {
            const int bit_i = ctz32_swar(static_cast<uint32_t>(m));
            const int dv = (bit_i == 0) ? dv0 : ((bit_i == 1) ? dv1 : ((bit_i == 2) ? dv2 : dv3));
            c16[m] = static_cast<int16_t>(static_cast<int>(c16[m & (m - 1)]) + dv);
        }
        BOBCAT_FEC_NOVEC_LOOP
        for (int m = 0; m < 16; ++m) {
            const int cv = static_cast<int>(c16[m]);
            ws.T_lo[b][m] = static_cast<uint8_t>(cv & 0xFF);
            ws.T_hi[b][m] = static_cast<uint8_t>(cv >> 8);
        }
    }
}

// Pure leaf SIMD 16-lane scorer (returns `true` if any lane <= `cut_cost` and writes `ws.costs_tmp[0..15]`;
// contains ZERO function calls so zero SIMD registers are ever live across `ws.top.offer`!)
BOBCAT_SHORT32_SIMD_LEAF bool simd_score_batch16_leaf(
    Short32Workspace &ws,
    int n_nibs,
    uint32_t base_cw,
    const uint8_t sub_nib[8][16],
    int32_t cut_cost) noexcept {
#if (BOBCAT_FEC_TU_ISA == 1) || (BOBCAT_FEC_TU_ISA == 2) || (BOBCAT_FEC_TU_ISA == 3)
    const __m128i z = _mm_setzero_si128();
    __m128i s_lo = z, s_hi = z, h_acc = z;
    for (int b = 0; b < n_nibs; ++b) {
        const __m128i idx = _mm_xor_si128(
            _mm_load_si128(reinterpret_cast<const __m128i *>(sub_nib[b])),
            _mm_set1_epi8(static_cast<char>((base_cw >> (4 * b)) & 0xFu)));
        const __m128i lo = _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(ws.T_lo[b])), idx);
        const __m128i hi = _mm_shuffle_epi8(_mm_load_si128(reinterpret_cast<const __m128i *>(ws.T_hi[b])), idx);
        s_lo  = _mm_add_epi16(s_lo, _mm_unpacklo_epi8(lo, z));
        s_hi  = _mm_add_epi16(s_hi, _mm_unpackhi_epi8(lo, z));
        h_acc = _mm_add_epi8(h_acc, hi);
    }
    s_lo = _mm_add_epi16(s_lo, _mm_slli_epi16(_mm_unpacklo_epi8(h_acc, z), 8));
    s_hi = _mm_add_epi16(s_hi, _mm_slli_epi16(_mm_unpackhi_epi8(h_acc, z), 8));

    __m128i vmin = _mm_min_epi16(s_lo, s_hi);
    vmin = _mm_min_epi16(vmin, _mm_shuffle_epi32(vmin, 0x4E));
    vmin = _mm_min_epi16(vmin, _mm_shuffle_epi32(vmin, 0xB1));
    vmin = _mm_min_epi16(vmin, _mm_shufflelo_epi16(vmin, 0xB1));
    const int32_t min_c = static_cast<int32_t>(static_cast<int16_t>(_mm_cvtsi128_si32(vmin)));
    if (min_c > cut_cost) return false;

    _mm_store_si128(reinterpret_cast<__m128i *>(ws.costs_tmp),     s_lo);
    _mm_store_si128(reinterpret_cast<__m128i *>(ws.costs_tmp + 8), s_hi);
    return true;
#elif BOBCAT_FEC_TU_ISA == 4
    uint16x8_t s_lo = vdupq_n_u16(0), s_hi = vdupq_n_u16(0);
    uint8x16_t h_acc = vdupq_n_u8(0);
    for (int b = 0; b < n_nibs; ++b) {
        const uint8x16_t idx = veorq_u8(vld1q_u8(sub_nib[b]), vdupq_n_u8(static_cast<uint8_t>((base_cw >> (4 * b)) & 0xFu)));
        const uint8x16_t lo  = vqtbl1q_u8(vld1q_u8(ws.T_lo[b]), idx);
        const uint8x16_t hi  = vqtbl1q_u8(vld1q_u8(ws.T_hi[b]), idx);
        s_lo  = vaddq_u16(s_lo, vmovl_u8(vget_low_u8(lo)));
        s_hi  = vaddq_u16(s_hi, vmovl_u8(vget_high_u8(lo)));
        h_acc = vaddq_u8(h_acc, hi);
    }
    s_lo = vaddq_u16(s_lo, vshlq_n_u16(vmovl_u8(vget_low_u8(h_acc)), 8));
    s_hi = vaddq_u16(s_hi, vshlq_n_u16(vmovl_u8(vget_high_u8(h_acc)), 8));

    const uint16_t min_c = vminvq_u16(vminq_u16(s_lo, s_hi));
    if (static_cast<int32_t>(min_c) > cut_cost) return false;

    vst1q_s16(ws.costs_tmp,     vreinterpretq_s16_u16(s_lo));
    vst1q_s16(ws.costs_tmp + 8, vreinterpretq_s16_u16(s_hi));
    return true;
#elif BOBCAT_FEC_TU_ISA == 5
    v128_t s_lo = wasm_i16x8_splat(0), s_hi = wasm_i16x8_splat(0), h_acc = wasm_i8x16_splat(0);
    for (int b = 0; b < n_nibs; ++b) {
        const v128_t idx = wasm_v128_xor(wasm_v128_load(sub_nib[b]), wasm_i8x16_splat(static_cast<int8_t>((base_cw >> (4 * b)) & 0xFu)));
        const v128_t lo  = wasm_i8x16_swizzle(wasm_v128_load(ws.T_lo[b]), idx);
        const v128_t hi  = wasm_i8x16_swizzle(wasm_v128_load(ws.T_hi[b]), idx);
        s_lo  = wasm_i16x8_add(s_lo, wasm_u16x8_extend_low_u8x16(lo));
        s_hi  = wasm_i16x8_add(s_hi, wasm_u16x8_extend_high_u8x16(lo));
        h_acc = wasm_i8x16_add(h_acc, hi);
    }
    s_lo = wasm_i16x8_add(s_lo, wasm_i16x8_shl(wasm_u16x8_extend_low_u8x16(h_acc), 8));
    s_hi = wasm_i16x8_add(s_hi, wasm_i16x8_shl(wasm_u16x8_extend_high_u8x16(h_acc), 8));

    const int16_t cut16 = (cut_cost > 32000) ? 32000 : static_cast<int16_t>(cut_cost);
    const v128_t vcut   = wasm_i16x8_splat(cut16);
    if ((wasm_i16x8_bitmask(wasm_i16x8_le(s_lo, vcut)) | wasm_i16x8_bitmask(wasm_i16x8_le(s_hi, vcut))) == 0) return false;

    wasm_v128_store(ws.costs_tmp,     s_lo);
    wasm_v128_store(ws.costs_tmp + 8, s_hi);
    return true;
#else
    bool any = false;
    BOBCAT_FEC_NOVEC_LOOP
    for (int l = 0; l < 16; ++l) {
        int32_t c = 0;
        BOBCAT_FEC_NOVEC_LOOP
        for (int b = 0; b < n_nibs; ++b) {
            const unsigned nib = sub_nib[b][l] ^ ((base_cw >> (4 * b)) & 0xFu);
            c += static_cast<int32_t>(ws.T_lo[b][nib]) + (static_cast<int32_t>(ws.T_hi[b][nib]) << 8);
        }
        ws.costs_tmp[l] = static_cast<int16_t>(c);
        if (c <= cut_cost) any = true;
    }
    return any;
#endif
}

BOBCAT_FEC_SCALAR_FN inline void score_batch16_xor(
    Short32Workspace &ws,
    int n_nibs,
    uint32_t base_cw,
    uint32_t base_msg,
    const uint8_t sub_nib[8][16],
    const uint32_t sub_msg[16],
    int valid_lanes) noexcept {
    if (!simd_score_batch16_leaf(ws, n_nibs, base_cw, sub_nib, ws.top.cut_cost)) {
        return;
    }
    for (int l = 0; l < valid_lanes; ++l) {
        const int32_t c = static_cast<int32_t>(ws.costs_tmp[l]);
        if (c <= ws.top.cut_cost) {
            ws.top.offer_unique(c, base_msg ^ sub_msg[l]);
        }
    }
}

// ============================================================================
// 4. Sub-Engine 2: Exact SIMD Gray Codebook for up to eight active information bits
// ============================================================================

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_ebch32_exact_codebook(
    const Ebch32Spec &spec,
    const int8_t rx_clamped[32],
    uint32_t pinned_msg,
    uint32_t pinned_cw,
    const uint32_t act_gen_cw[32],
    const uint32_t act_msg_bit[32],
    int k_act,
    Short32Workspace &ws,
    Short32JudgeAdapter &adapter) noexcept {
    build_nibble_cost_tables(rx_clamped, spec.n, ws);
    const int n_nibs = (int(spec.n) + 3) >> 2;
    ws.top.init(mn(64, adapter.judge.total_cap));

    if (k_act == 0) {
        (void)adapter.test_candidate(pinned_msg);
        return;
    }

    const int k_lo = mn(k_act, 4);
    const int n_lo = 1 << k_lo;
    uint32_t sub_msg[16];
    if (k_lo < 4) zero_bytes_novec(ws.sub_nib, sizeof(ws.sub_nib));
    uint32_t cw = 0, msg = 0;
    for (int step = 0; step < n_lo; ++step) {
        if (step) {
            const int i = ctz32_swar(uint32_t(step));
            cw ^= act_gen_cw[i];
            msg ^= act_msg_bit[i];
        }
        sub_msg[step] = msg;
        for (int b = 0; b < n_nibs; ++b)
            ws.sub_nib[b][step] = uint8_t((cw >> (4 * b)) & 15);
    }

    // Retain first-seen Gray ties for the smallest blocks.
    if (spec.n <= 8u && k_act <= 4) {
        (void)simd_score_batch16_leaf(ws, n_nibs, pinned_cw, ws.sub_nib, 1000000000);
        for (int pick = 0; pick < n_lo && adapter.remaining(); ++pick) {
            int best_s = -1;
            int32_t best_c = 1000000000;
            for (int s = 0; s < n_lo; ++s) {
                const int32_t c = static_cast<int32_t>(ws.costs_tmp[s]);
                if (c < best_c) {
                    best_c = c;
                    best_s = s;
                }
            }
            if (best_s < 0) break;
            ws.costs_tmp[best_s] = 32767;
            if (adapter.test_candidate(pinned_msg ^ sub_msg[best_s])) return;
        }
        return;
    }

    const int k_hi = k_act - k_lo;
    const uint32_t total_hi = uint32_t{1} << k_hi;
    uint32_t cur_cw  = pinned_cw;
    uint32_t cur_msg = pinned_msg;
    score_batch16_xor(ws, n_nibs, cur_cw, cur_msg, ws.sub_nib, sub_msg, n_lo);

    for (uint32_t s = 1u; s < total_hi; ++s) {
        const int flip_i = ctz32_swar(s);
        cur_cw  ^= act_gen_cw[k_lo + flip_i];
        cur_msg ^= act_msg_bit[k_lo + flip_i];
        score_batch16_xor(ws, n_nibs, cur_cw, cur_msg, ws.sub_nib, sub_msg, n_lo);
    }

    for (int i = 0; i < ws.top.cnt && adapter.remaining(); ++i) {
        if (adapter.test_candidate(static_cast<uint32_t>(ws.top.keys[i] & 0xFFFFFFFFULL))) return;
    }
}

// ============================================================================
#if BOBCAT_FEC_TU_ISA == 3
// Eliminate entire wire columns at once. Rows retain their original slots.
// Only return a unique, certified maximum. The full list search handles
// ties, insufficient rank, and larger searches.
BOBCAT_SHORT32_SIMD_LEAF bool first_word32(
    const Ebch32Spec &spec, const int8_t *rx, uint32_t hard,
    const uint8_t *heads, const uint8_t *links, const uint64_t *bins,
    uint32_t *rows, uint32_t &message) noexcept {
    const int k = spec.k;
    uint32_t free_rows = (1u << k) - 1u;
    __m512i a = _mm512_maskz_loadu_epi32(__mmask16(free_rows), spec.gen_wire);
    __m512i b = _mm512_maskz_loadu_epi32(__mmask16(free_rows >> 16), spec.gen_wire + 16);
    int order[32], weight[32];
    uint32_t basis = 0, chosen = 0;
    int left = k;
    for (int h = 1; h >= 0 && left; --h) {
        uint64_t set = bins[h];
        while (set && left) {
            const int bit = 63 - __builtin_clzll(set);
            set ^= uint64_t{1} << bit;
            const int w = 64 * h + bit;
            for (int j = heads[w]; j && left; j = links[j - 1]) {
                const uint32_t col = 1u << (j - 1);
                const __m512i mask = _mm512_set1_epi32(int(col));
                const uint32_t hit = uint32_t(_mm512_test_epi32_mask(a, mask)) |
                                     (uint32_t(_mm512_test_epi32_mask(b, mask)) << 16);
                if (!(hit & free_rows)) continue;
                const int p = ctz32_swar(hit & free_rows);
                const uint32_t row = 1u << p;
                const uint32_t clear = hit ^ row;
                const __m512i v = _mm512_permutex2var_epi32(a, _mm512_set1_epi32(p), b);
                a = _mm512_mask_xor_epi32(a, __mmask16(clear), a, v);
                b = _mm512_mask_xor_epi32(b, __mmask16(clear >> 16), b, v);
                free_rows ^= row;
                basis |= col;
                if (col & hard) chosen |= row;
                order[--left] = p;
                weight[left] = w;
            }
        }
    }
    if (left) return false;
    _mm512_storeu_si512(rows, a);
    _mm512_storeu_si512(rows + 16, b);
    uint32_t residual = hard;
    for (; chosen; chosen &= chosen - 1) residual ^= rows[ctz32_swar(chosen)];

    // Each basis assignment determines a single word. Its pivot cost
    // alone bounds all descendants. Visit pivots in increasing cost order.
    int path[32];
    int depth = 0, next = 0, cost = 0, best = 4097;
    uint32_t winner = 0;
    bool tied = false;
    for (int node = 0; node < 64; ++node) {
        int full = cost;
        for (uint32_t x = residual & ~basis; x && full <= best; x &= x - 1)
            full += mag(rx[ctz32_swar(x)]);
        if (full <= best) {
            tied = full == best;
            best = full;
            winner = residual ^ hard;
        }
        while (next == k || cost + weight[next] > best) {
            if (!depth) {
                if (tied) return false;
                message = 0;
                for (int i = 0; i < k; ++i)
                    message |= ((winner >> spec.sys_perm[i]) & 1u) << i;
                return true;
            }
            const int i = path[--depth];
            cost -= weight[i];
            residual ^= rows[order[i]];
            next = i + 1;
        }
        residual ^= rows[order[next]];
        cost += weight[next];
        path[depth++] = next++;
    }
    return false;
}
#endif

// Every row carries the wire in its low half and the corresponding message
// in its high half. Reduce positive-weight columns first. After that, all
// unresolved rows change only erased positions, so we can sort those rows
// by message significance and skip entire equal-cost subspaces.
BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_ranked_short(
    const Ebch32Spec &spec, const int8_t *rx, uint32_t fixed_msg, uint32_t fixed_wire,
    const uint32_t *generators, const uint32_t *messages, int dim,
    Short32Workspace &ws, Short32JudgeAdapter &adapter) noexcept {
    uint64_t rows[32];
    uint32_t bit_at[32];
    uint32_t hard = 0;
    uint8_t links[32], heads[128];
    uint64_t bins[2];
    zero_bytes_novec(heads, sizeof(heads));
    bins[0] = bins[1] = 0;
    for (int i = 0; i < spec.n; ++i) {
        const int w = mag(rx[i]);
        if (!w) continue;
        hard |= uint32_t(rx[i] < 0) << i;
        links[i] = heads[w];
        heads[w] = uint8_t(i + 1);
        bins[w >> 6] |= uint64_t{1} << (w & 63);
    }
#if BOBCAT_FEC_TU_ISA == 3
    uint32_t message;
    if (dim == spec.k && !adapter.n_tested &&
        first_word32(spec, rx, hard, heads, links, bins, ws.reduced, message) &&
        (adapter.test_candidate(message) || !adapter.remaining())) return;
#endif
    uint32_t units = 0;
    for (int i = 0; i < dim; ++i) {
        rows[i] = generators[i] | (uint64_t(messages[i]) << 32);
        units |= 1u << spec.sys_perm[ctz32_swar(messages[i])];
    }
    int rank = 0;
    auto pivot = [&](uint64_t col) {
        int j = rank;
        while (j < dim && !(rows[j] & col)) ++j;
        if (j == dim) return false;
        const uint64_t p = rows[j];
        rows[j] = rows[rank];
        // Free systematic columns remain unit columns. A pivot row
        // contains exactly one of them, which it takes out of this set.
        if (!(units & col)) {
            for (int i = 0; i < dim; ++i)
                rows[i] ^= (uint64_t{0} - uint64_t((rows[i] & col) != 0)) & p;
        }
        units &= ~uint32_t(p);
        rows[rank++] = p;
        return true;
    };
    for (int h = 1; h >= 0 && rank < dim; --h) {
        while (bins[h] && rank < dim) {
            const int b = 63 - __builtin_clzll(bins[h]);
            bins[h] ^= uint64_t{1} << b;
            const int w = h * 64 + b;
            for (int j = heads[w]; j && rank < dim; j = links[j - 1]) {
                const uint32_t mask = 1u << (j - 1);
                if (pivot(mask)) {
                    bit_at[rank - 1] = mask;
                }
            }
        }
    }
    const int paid = rank;
    for (int i = spec.k - 1; rank < dim && i >= 0; --i)
        pivot(uint64_t{1} << (32 + i));

    uint64_t base = (uint64_t(fixed_msg) << 32) | (fixed_wire ^ hard);
    for (int i = 0; i < paid; ++i) {
        if (base & bit_at[i]) base ^= rows[i];
    }
    // Any other word must pay for at least one pivot. Keep ties in
    // the complete search and preserve its order after a rejection.
    if (paid == dim && !adapter.n_tested) {
        int margin = mag(rx[ctz32_swar(bit_at[paid - 1])]);
        for (uint32_t x = uint32_t(base); x && margin > 0; x &= x - 1)
            margin -= mag(rx[ctz32_swar(x)]);
        if (margin > 0 && (adapter.test_candidate(uint32_t(base >> 32)) || !adapter.remaining()))
            return;
    }
    // A wire becomes final at its last influencing row. Visit the most
    // reliable pivots first and charge each wire exactly once. Positions
    // outside the active span have a constant cost and can be omitted.
    uint32_t settled[32];
    uint32_t active = ~uint32_t{0}; // Erased positions have zero cost.
    for (int i = paid - 1; i >= 0; --i) {
        settled[i] = uint32_t(rows[i]) & active;
        active &= ~settled[i];
    }
    const int limit = mn(64, adapter.judge.total_cap);
    int cap = adapter.n_tested ? limit : 1;
    for (;;) {
        ws.top.init(cap);
        uint64_t state = base;
        uint32_t flipped = 0;
        int prefix[33];
        prefix[0] = 0;
        int depth = 0;
        for (;;) {
            int cost = prefix[depth];
            if (depth < paid) {
                if (flipped & (1u << depth)) state ^= rows[depth];
                uint32_t miss = uint32_t(state) & settled[depth];
                while (miss && cost <= ws.top.cut_cost) {
                    cost += mag(rx[ctz32_swar(miss)]);
                    miss &= miss - 1;
                }
                if (cost <= ws.top.cut_cost) {
                    prefix[++depth] = cost;
                    continue;
                }
                ++depth;
            } else {
                const int count = mn(cap, 1 << mn(6, dim - paid));
                for (int m = 0; m < count; ++m) {
                    uint32_t msg = uint32_t(state >> 32);
                    for (unsigned x = unsigned(m); x; x &= x - 1)
                        msg ^= uint32_t(rows[dim - 1 - ctz32_swar(x)] >> 32);
                    if (((uint64_t(cost) << 32) | msg) >= ws.top.cut_key) break;
                    ws.top.offer_unique(cost, msg);
                }
            }
            // Backtrack past completed right children, then take the
            // first unexplored mismatch branch. Equality can improve ties.
            while (depth && (flipped & (1u << (depth - 1)))) {
                --depth;
                state ^= rows[depth];
                flipped ^= 1u << depth;
            }
            if (!depth) break;
            flipped |= 1u << --depth;
        }
        for (int i = 0; i < ws.top.cnt && adapter.remaining(); ++i)
            if (adapter.test_candidate(uint32_t(ws.top.keys[i]))) return;
        if (cap == limit || !adapter.remaining()) return;
        cap = limit;
    }
}

// 6. Top-Level `solve_short32_block` Entry Point (`2 <= k < n <= 32`)
// ============================================================================

// Search half of the entry point, kept out of line so the clean hard-syndrome path stays a small
// function (cheap first-call compilation and fast tier-up under JIT runtimes such as V8).
BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_short32_search(
    const SingleBlockDecodeReq &req,
    const Ebch32Spec &spec,
    Short32Workspace &ws,
    Short32JudgeAdapter &adapter) noexcept {
    // Fast-Path B: 4-Octad Walsh-Trellis for `(32, 16)` (zero `.rodata` code tables, isolated `noinline` frame)
    if (req.n == 32 && req.k == 16) {
        const int npins = adapter.has_pins ? popcnt32_swar(adapter.pin_mask) : 0;
        if (npins <= 3) {
            if (solve_rm25_4octad(ws.rx_clamped, ws, adapter, npins)) {
                return;
            }
        }
    }

    uint32_t pinned_msg = 0u;
    uint32_t pinned_cw  = 0u;
    uint32_t act_gen_cw[32];
    uint32_t act_msg_bit[32];
    int k_act = 0;

    for (uint32_t i = 0; i < spec.k; ++i) {
        const uint32_t ibit = uint32_t{1} << i;
        if (adapter.has_pins && (adapter.pin_mask & ibit)) {
            if (adapter.pin_bits & ibit) {
                pinned_msg |= ibit;
                pinned_cw  ^= spec.gen_wire[i];
            }
        } else {
            act_gen_cw[k_act]  = spec.gen_wire[i];
            act_msg_bit[k_act] = ibit;
            ++k_act;
        }
    }

    if (k_act <= 8) {
        solve_ebch32_exact_codebook(
            spec, ws.rx_clamped, pinned_msg, pinned_cw, act_gen_cw, act_msg_bit, k_act, ws, adapter);
    } else {
        solve_ranked_short(
            spec, ws.rx_clamped, pinned_msg, pinned_cw, act_gen_cw, act_msg_bit, k_act, ws, adapter);
    }
}

BOBCAT_FEC_SCALAR_FN __attribute__((noinline)) void solve_short32_block(
    const SingleBlockDecodeReq &req,
    const I8 *clean_rx,
    BlockJudge &judge) noexcept {
    Short32JudgeAdapter adapter(judge);
    auto &ws = create<Short32Workspace>(req.scratch);

    uint32_t zero_mask32 = 0u;
    uint32_t hard32      = 0u;
    extract_hard_and_erasure32(clean_rx, req.n, ws.rx_clamped, zero_mask32, hard32);

    const Ebch32Spec &spec = resolve_ebch32_spec(req.n, req.k, ws.spec_storage, req.plan);

    // Fast-Path A: General `n <= 32` Clean Hard-Syndrome Shortcut (supports pinned coordinates even if erased)
    {
        uint32_t pinned_wire_mask = 0u;
        uint32_t u_hard  = 0u;
        uint32_t cw_hard = 0u;
        bool unpinned_erasure = false;

        for (uint32_t i = 0; i < spec.k; ++i) {
            const uint32_t ibit = uint32_t{1} << i;
            const uint32_t wbit = uint32_t{1} << spec.sys_perm[i];
            bool b_val = false;
            if (adapter.has_pins && (adapter.pin_mask & ibit)) {
                pinned_wire_mask |= wbit;
                b_val = ((adapter.pin_bits & ibit) != 0u);
            } else {
                if (zero_mask32 & wbit) {
                    unpinned_erasure = true;
                    break;
                }
                b_val = ((hard32 & wbit) != 0u);
            }
            if (b_val) {
                u_hard  |= ibit;
                cw_hard ^= spec.gen_wire[i];
            }
        }

        const uint32_t n_mask = (spec.n == 32u) ? 0xFFFFFFFFu : ((uint32_t{1} << spec.n) - 1u);
        const uint32_t unpinned_mask = n_mask & ~pinned_wire_mask;
        if (!unpinned_erasure && (zero_mask32 & unpinned_mask) == 0u &&
            ((cw_hard ^ hard32) & unpinned_mask) == 0u) {
            if (adapter.test_candidate(u_hard) || !adapter.remaining() || req.greedy_only) {
                return;
            }
        } else if (!req.greedy_only && !adapter.has_pins && !zero_mask32 && spec.k >= 9 &&
                   !(spec.n == 32 && spec.k == 16)) {
            // A syndrome column identifies a single disagreement. All
            // other words pay for at least two coordinates. Leave
            // equality with that lower bound to the complete search.
            const uint32_t syndrome = (cw_hard ^ hard32) & n_mask;
            uint32_t best = u_hard;
            int cost = 128;
            if ((syndrome & (syndrome - 1u)) == 0)
                cost = mag(ws.rx_clamped[ctz32_swar(syndrome)]);
            for (int i = 0; i < spec.k; ++i) {
                const int col = spec.sys_perm[i];
                if (spec.gen_wire[i] != (syndrome | (1u << col))) continue;
                const int w = mag(ws.rx_clamped[col]);
                const uint32_t msg = u_hard ^ (1u << i);
                if (w < cost || (w == cost && msg < best)) {
                    cost = w;
                    best = msg;
                }
            }
            if (cost < 128) {
                int a = 128, b = 128;
                for (int i = 0; i < spec.n; ++i) {
                    const int w = mag(ws.rx_clamped[i]);
                    b = mn(b, a > w ? a : w);
                    a = mn(a, w);
                }
                if (cost < a + b && (adapter.test_candidate(best) || !adapter.remaining())) return;
            }
        }
    }
    if (req.greedy_only) {
        return;
    }
    solve_short32_search(req, spec, ws, adapter);
}

} // namespace short32_impl
