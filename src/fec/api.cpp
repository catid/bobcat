/*
 * Bobcat (BOBCAT_1.0) — Public C99 Arbitrary-(n_bits, k_bits) Bit-FEC & Layer-2 API
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__wasm__) && defined(BOBCAT_HAS_FEC_WASM_SIMD128) && !defined(BOBCAT_HAS_FEC_SCALAR) && !defined(BOBCAT_WASM_ONLY)
#define BOBCAT_WASM_ONLY 1
#endif
#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS wire_api
#include "fec_short_wire.hpp"
#include "detail/fec_platform.hpp"

#if BOBCAT_ENABLE_REGIME_LDPC
namespace bobcat::fec_detail::graphs {
#include "detail/fec_graphs.inl"
// The 128-lane compact decoder uses 16-bit posteriors and switches
// from byte to packed messages when necessary.
static_assert([] {
    for (const Graph &g : bank)
        if (g.Z == 128 && (2 * g.ncol() * g.Z + g.size() * g.Z / 2 > 32768 || g.K * g.Z > 4096))
            return false;
    return true;
}());
namespace variable {
#include "detail/fec_rate_graphs.inl"
} // namespace variable
} // namespace bobcat::fec_detail::graphs
#endif

#include "detail/fec_encoder.inl"

#if BOBCAT_ENABLE_REGIME_SHORT
namespace bobcat::fec::short_data {
// Systematic parity rows. Take the first k rows and the low n-k columns.
// Labels identify parent codes before shortening, puncturing or extension.
// Sources include simplex, extended quadratic residue, BCH and Golay codes,
// Wagner (1965), Hashim and Pozdniakov (1976), Cheng and Sloane (1989),
// Helleseth and Ytrehus (1989), Chen (1991) and the binary code tables (2001).
const uint16_t narrow[] = {
    // [12,4]
    0xceu, 0x3eu, 0xd9u, 0xb5u,
    // [16,5]
    0xd7cu, 0xb9eu, 0x34cfu, 0x637u, 0x13e5u,
    // [18,9]
    0x12eu, 0xd6u, 0x165u, 0x1bdu, 0x19au, 0x172u, 0xabu, 0x1c3u,
    0x15fu,
    // [21,5]
    0x9ab5u, 0x516fu, 0x4f33u, 0xb1f2u, 0x6ceau,
    // [24,12]
    0x3c67u, 0x495bu, 0x3ed2u, 0x639eu, 0x7d95u, 0x4ba3u, 0x665du, 0x34bbu,
    0x61edu, 0x3b74u, 0x776au, 0x7eacu,
    // [24,14]
    0x11eu, 0x334u, 0x12du, 0x27bu, 0x247u, 0x1fau, 0x3b3u, 0x6eu,
    0x75u, 0xcdu, 0x3aeu, 0xbfu, 0x2d2u, 0x398u,
    // [32,17]
    0x4fffu, 0x6a9du, 0x3f2fu, 0x27ecu, 0x21b5u, 0x582bu, 0xd4bu, 0x40dbu,
    0x71eu, 0xaeau, 0x77d9u, 0x69f8u, 0x4cacu, 0x345fu, 0x13cfu, 0x3e50u,
    0x30e9u,
    // [33,23]
    0x2bdu, 0x275u, 0x1aeu, 0x7bu, 0x157u, 0xf6u, 0x3c2u, 0x366u,
    0x1e3u, 0x185u, 0x25cu, 0x99u, 0x31au, 0xcbu, 0x3abu, 0x38cu,
    0x253u, 0x1edu, 0x292u, 0x1b2u, 0x26au, 0x2a6u,
    // [10,5]
    0x7u, 0xbu, 0x13u, 0x1du, 0x1eu,
};
const uint32_t wide[] = {
    // [24,5]
    0x1366d3u, 0x2dd0deu, 0x1e31f9u, 0xa9d97u, 0x2faf30u,
    // [24,7]
    0x269fu, 0x1e147u, 0x16c2du, 0x17ac1u, 0x1ba37u, 0xb8dcu, 0x1b760u,
    // [27,7]
    0x384f9bu, 0x2e9c96u, 0x8faccu, 0x33acd9u, 0x3b813fu, 0x2cf439u, 0x25c3f8u,
    // [28,5]
    0x57345du, 0x6ce47au, 0x4f8eb7u, 0x50edadu, 0x2aff14u,
    // [28,10]
    0x339fbu, 0xb4b9u, 0x1d5a4u, 0x2f137u, 0x26d70u, 0x43fau, 0x1cb0bu, 0x33466u,
    0x7ec4u, 0xe62eu,
    // [28,14]
    0xfb18u, 0x8679u, 0x19d0du, 0x1d996u, 0x5c77u, 0x17e84u, 0x14be8u, 0x1cb8u,
    0xb24du, 0x353bu, 0x245eu, 0x136eau, 0x193a3u, 0x35c7u,
    // [32,6]
    0x166c0dfu, 0x1d519fau, 0x18fe538u, 0x1d0ee2fu, 0xed9e49u, 0x1feb384u,
    // [32,11]
    0xa37c2u, 0xc9ea3u, 0x55789u, 0x87bacu, 0xe1857u, 0x32b36u, 0x8a26fu, 0xb4ae1u,
    0xf843eu, 0xcd35au, 0x9f630u,
    // [33,8]
    0x13e91c6u, 0x16cccb2u, 0xdc3ba8u, 0x1842fd3u, 0x185d2eau, 0x14f6515u, 0x1b8fc9u, 0x1297fe4u,
    // [32,13]
    0x457a4u, 0x306e6u, 0x41d4bu, 0x7accau, 0x7422bu, 0x6b1fbu, 0x56bbeu, 0x9cdf7u,
    0xad529u, 0x8833fu, 0xbba39u, 0xb357cu, 0x4e14eu,
};

// Zero selects BCH. The high bit selects wide rows and the remaining
// bits give a one-based offset. Each line starts at dimension four.
const uint8_t selector[324] = {
      0,  67, // 9
     36,  89,  67, // 10
      1,   5,   0,   0, // 11
      1,   5,  10,   0,   0, // 12
      5,   5,  10,   0,   0,   0, // 13
      5,   5,  10,  10,   0,   0,   0, // 14
      0,   5,  10,  10,  10,   0,   0,   0, // 15
      5,   0,  24,  10,  10,  10,   0,   0,   0, // 16
      5,   5,  24,  24,  10,  10,  24,   0,   0,   0, // 17
      5,   5,  24,  24,  24,  10,  24,   0,   0,   0,   0, // 18
    129,   5,  24,  24,  24,  24,  24,  24,   0,   0,   0,   0, // 19
     19,  19,  24,  24,  24,  24,  24,  24,  24,   0,   0,   0,   0, // 20
    129,  19, 134,  24,  24,  24,  24,  24,  24,  36,   0,   0,   0,   0, // 21
    129, 129, 134, 134,  24,  24,  24,  24,  24,  36,  36,   0,   0,   0,   0, // 22
    129, 129, 134, 134,  24,  24,  24,  24,  24,  36,  36,   0,   0,   0,   0,   0, // 23
    129, 129, 141, 134, 153,  24,  24,  24,  24,   0,  36,  67,   0,   0,   0,   0,   0, // 24
    129, 129, 141, 141, 153, 153,  24,  24,  24, 163,   0,  67,  67,   0,   0,   0,   0,   0, // 25
    129, 129, 141, 141, 153, 153, 153,  24,  24, 163, 163,   0,  67,  67,   0,   0,   0,   0,   0, // 26
    148, 129, 141, 141, 183, 153, 153, 163,  24, 163, 163,   0,   0,  67,  67,   0,   0,   0,   0,   0, // 27
    177, 148, 177, 141, 183, 183, 153, 183, 163, 163, 163,  50,   0,   0,  67,  67,   0,   0,   0,   0,   0, // 28
    177, 177, 177, 141,   0, 183, 183, 183, 202, 163, 163,  50,  50,   0,   0,  67,  67,   0,   0,   0,   0,   0, // 29
      0, 177, 177, 194,   0,   0, 183, 183, 202, 202, 163,  50,  50,  50,   0,   0,  67,  67,   0,   0,   0,   0,   0, // 30
      0,   0, 177, 194, 194,   0,   0, 183, 202, 202, 163,   0,  50,  50,   0,   0,   0,  67,  67,   0,   0,   0,   0,   0, // 31
      0,   0,   0, 194, 194,   0,   0,   0, 202, 202,   0,   0,   0,  50,   0,   0,   0,   0,  67,   0,   0,   0,   0,   0,   0, // 32
};
const CheckColumns checks{};
static_assert(sizeof(narrow) + sizeof(wide) + sizeof(selector) + sizeof(checks) < 1024);
} // namespace bobcat::fec::short_data
#endif

#if __has_include(<string.h>)
#include <string.h>
#else
extern "C" void *memcpy(void *dst, const void *src, size_t n);
extern "C" void *memmove(void *dst, const void *src, size_t n);
extern "C" void *memset(void *dst, int c, size_t n);
#endif

#if defined(_MSC_VER)
#include <atomic>
#if defined(__x86_64__) || defined(_M_X64)
#include <intrin.h>
#endif
#endif

#if (defined(__aarch64__) || defined(_M_ARM64)) && defined(__APPLE__)
#include <sys/sysctl.h>
#elif (defined(__aarch64__) || defined(_M_ARM64)) && defined(_WIN32)
#include <windows.h>
#elif (defined(__aarch64__) || defined(_M_ARM64)) && defined(__linux__) && defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)
#include <sys/auxv.h>
#endif

namespace bobcat::fec_detail {

namespace {

static constexpr uint32_t kKnownDecodeFlags =
    BOBCAT_FLAG_LOW_RAM_32K | BOBCAT_FLAG_ALLOW_UNVERIFIED | BOBCAT_FLAG_GREEDY_ONLY;


#if !(defined(BOBCAT_HAS_WASM32) || defined(__wasm__))
#if defined(_MSC_VER) && !defined(__clang__)
static std::atomic<uint32_t> g_fec_isa_mask{0xFFFFFFFFu};
#else
static uint32_t g_fec_isa_mask = 0xFFFFFFFFu;
#endif
#endif

#if defined(__x86_64__) || defined(_M_X64)
static inline void fec_cpuid_ex(
    uint32_t leaf,
    uint32_t subleaf,
    uint32_t *eax,
    uint32_t *ebx,
    uint32_t *ecx,
    uint32_t *edx) noexcept {
#if defined(_MSC_VER)
    int regs[4] = { 0, 0, 0, 0 };
    __cpuidex(regs, static_cast<int>(leaf), static_cast<int>(subleaf));
    *eax = static_cast<uint32_t>(regs[0]);
    *ebx = static_cast<uint32_t>(regs[1]);
    *ecx = static_cast<uint32_t>(regs[2]);
    *edx = static_cast<uint32_t>(regs[3]);
#else
    __asm__ __volatile__(
        "cpuid"
        : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
        : "a"(leaf), "c"(subleaf)
    );
#endif
}

static inline uint64_t fec_xgetbv_u64(uint32_t idx) noexcept {
#if defined(_MSC_VER)
    return static_cast<uint64_t>(_xgetbv(idx));
#else
    uint32_t eax = 0u;
    uint32_t edx = 0u;
    __asm__ __volatile__(
        "xgetbv"
        : "=a"(eax), "=d"(edx)
        : "c"(idx)
    );
    return (static_cast<uint64_t>(edx) << 32u) | static_cast<uint64_t>(eax);
#endif
}
#endif

static uint32_t compute_fec_isa_mask() noexcept {
#if defined(BOBCAT_WASM_ONLY) && !defined(BOBCAT_HAS_FEC_SCALAR)
    uint32_t mask = (1u << 31u);
#else
    uint32_t mask = (1u << 31u) | (1u << static_cast<uint32_t>(BOBCAT_ISA_SCALAR));
#endif

#if defined(__x86_64__) || defined(_M_X64)
    uint32_t eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
    fec_cpuid_ex(0u, 0u, &eax, &ebx, &ecx, &edx);
    const uint32_t max_leaf = eax;
    if (max_leaf >= 1u) {
        fec_cpuid_ex(1u, 0u, &eax, &ebx, &ecx, &edx);
        const bool has_sse   = ((edx >> 25u) & 1u) != 0u;
        const bool has_sse2  = ((edx >> 26u) & 1u) != 0u;
        const bool has_sse3  = ((ecx >> 0u)  & 1u) != 0u;
        const bool has_ssse3 = has_sse && has_sse2 && has_sse3 && (((ecx >> 9u) & 1u) != 0u);
        const bool has_sse41 = has_ssse3 && (((ecx >> 19u) & 1u) != 0u);
        const bool has_sse42 = has_sse41 && (((ecx >> 20u) & 1u) != 0u);
        const bool os_xsave  = ((ecx >> 27u) & 1u) != 0u;
        const bool cpu_avx   = ((ecx >> 28u) & 1u) != 0u;

#if defined(BOBCAT_HAS_FEC_SSSE3)
        if (has_ssse3) {
            mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_SSSE3));
        }
#endif

        uint64_t xcr0 = 0u;
        if (os_xsave) {
            xcr0 = fec_xgetbv_u64(0u);
        }
        const bool os_avx    = os_xsave && ((xcr0 & 0x6ULL) == 0x6ULL);
        const bool os_avx512 = os_xsave && ((xcr0 & 0xe6ULL) == 0xe6ULL);

        if (max_leaf >= 7u && has_sse42 && cpu_avx && os_avx) {
            uint32_t eax7 = 0u, ebx7 = 0u, ecx7 = 0u, edx7 = 0u;
            fec_cpuid_ex(7u, 0u, &eax7, &ebx7, &ecx7, &edx7);
            const bool has_avx2 = ((ebx7 >> 5u) & 1u) != 0u;
            const bool has_avx512_f_bw_vl =
                has_avx2 && os_avx512 &&
                (((ebx7 >> 16u) & 1u) != 0u) &&
                (((ebx7 >> 30u) & 1u) != 0u) &&
                (((ebx7 >> 31u) & 1u) != 0u);
            (void)has_avx512_f_bw_vl;

#if defined(BOBCAT_HAS_FEC_AVX2)
            if (has_avx2) {
                mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_AVX2));
            }
#endif
#if defined(BOBCAT_HAS_FEC_AVX512)
            if (has_avx512_f_bw_vl) {
                mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_AVX512));
            }
#endif
        }
    }
#elif defined(__aarch64__) || defined(_M_ARM64)
#if defined(BOBCAT_HAS_FEC_NEON_V80)
#if defined(__APPLE__) || defined(_WIN32)
    mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_NEON));
#elif defined(__linux__) && defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)
    static constexpr unsigned long kAtHwcap    = 16UL;
    static constexpr unsigned long kHwcapAsimd = (1UL << 1u);
    if ((getauxval(kAtHwcap) & kHwcapAsimd) != 0UL) {
        mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_NEON));
    }
#endif
#endif
#elif defined(BOBCAT_HAS_WASM32) || defined(__wasm__)
#if defined(BOBCAT_HAS_FEC_WASM_SIMD128) || defined(__wasm_simd128__)
    mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_WASM_SIMD128));
#endif
#endif

    return mask;
}

static uint32_t load_fec_isa_mask() noexcept {
#if defined(BOBCAT_HAS_WASM32) || defined(__wasm__)
    return compute_fec_isa_mask();
#elif defined(_MSC_VER) && !defined(__clang__)
    uint32_t m = g_fec_isa_mask.load(std::memory_order_acquire);
    if (m != 0xFFFFFFFFu) {
        return m;
    }
    m = compute_fec_isa_mask();
    g_fec_isa_mask.store(m, std::memory_order_release);
    return m;
#else
    uint32_t m = __atomic_load_n(&g_fec_isa_mask, __ATOMIC_ACQUIRE);
    if (m != 0xFFFFFFFFu) {
        return m;
    }
    m = compute_fec_isa_mask();
    __atomic_store_n(&g_fec_isa_mask, m, __ATOMIC_RELEASE);
    return m;
#endif
}

// C callers may supply any bit pattern. Inspect the representation before
// evaluating an enum expression, including for by-value C ABI arguments.
template <typename E>
static inline uint32_t enum_bits(const E &value) noexcept {
    uint32_t bits;
    static_assert(sizeof(value) == sizeof(bits));
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static inline void identity_stage_caps(
    bobcat_effort_t max_eff, uint32_t total,
    uint32_t &uf_cap, uint32_t &fast_cap, uint32_t &bal_cap, uint32_t &deep_cap) noexcept {
    uf_cap = 0u;
    fast_cap = 0u;
    bal_cap = 0u;
    deep_cap = 0u;
    if (max_eff == BOBCAT_EFFORT_ULTRA_FAST) {
        uf_cap = total;
        return;
    }
    const uint32_t wide_uf = 4u;
    if (max_eff == BOBCAT_EFFORT_FAST) {
        uf_cap = (total > 4u) ? wide_uf : ((total > 1u) ? (total / 2u) : 0u);
        fast_cap = total;
        return;
    }
    if (max_eff == BOBCAT_EFFORT_BALANCED) {
        uf_cap = (total > 8u) ? wide_uf : ((total > 2u) ? (total / 3u) : 0u);
        bal_cap = total;
        return;
    }
    const uint32_t capped = (total < 64u) ? total : 64u;
    uint32_t avail = (capped > 8u) ? (capped - 8u) : 0u;
    if (avail > 16u) avail = 16u;
    bal_cap = avail;
    uf_cap = (bal_cap >= 8u) ? wide_uf : (bal_cap / 2u);
    deep_cap = total;
}

static inline bool ranges_overlap(
    const void *a,
    size_t a_bytes,
    const void *b,
    size_t b_bytes) noexcept {
    if (a == nullptr || b == nullptr || a_bytes == 0u || b_bytes == 0u) {
        return false;
    }
    const uintptr_t pa = reinterpret_cast<uintptr_t>(a);
    const uintptr_t pb = reinterpret_cast<uintptr_t>(b);
    return (pa < pb + b_bytes) && (pb < pa + a_bytes);
}

static inline uint8_t tail_byte_mask(uint32_t bits) noexcept {
    const uint32_t rem = bits & 7u;
    return (rem == 0u) ? 0xFFu : static_cast<uint8_t>((1u << rem) - 1u);
}

static inline uint8_t get_bit_lsb(const uint8_t *buf, uint32_t bit_idx) noexcept {
    return static_cast<uint8_t>((buf[bit_idx >> 3u] >> (bit_idx & 7u)) & 1u);
}

static inline void set_bit_lsb(uint8_t *buf, uint32_t bit_idx, uint8_t bit_val) noexcept {
    const uint8_t m = static_cast<uint8_t>(1u << (bit_idx & 7u));
    if (bit_val != 0u) {
        buf[bit_idx >> 3u] |= m;
    } else {
        buf[bit_idx >> 3u] &= static_cast<uint8_t>(~m);
    }
}


static inline int8_t sample_channel_llr(
    const int8_t *llr_q4,
    const uint8_t *hard_cw,
    uint32_t phys_idx) noexcept {
    if (llr_q4 != nullptr) {
        const int8_t v = llr_q4[phys_idx];
        return (v == static_cast<int8_t>(-128)) ? static_cast<int8_t>(-127) : v;
    }
    return (get_bit_lsb(hard_cw, phys_idx) != 0u) ? static_cast<int8_t>(-32) : static_cast<int8_t>(32);
}

static inline uint64_t rotl64(uint64_t x, unsigned b) noexcept {
    return (x << b) | (x >> (64u - b));
}

static inline uint64_t load_le64(const uint8_t *p) noexcept {
    uint64_t v = 0ULL;
    for (unsigned i = 0u; i < 8u; ++i) {
        v |= static_cast<uint64_t>(p[i]) << (8u * i);
    }
    return v;
}

static inline void store_le64(uint8_t *p, uint64_t v) noexcept {
    for (unsigned i = 0u; i < 8u; ++i) {
        p[i] = static_cast<uint8_t>((v >> (8u * i)) & 0xFFu);
    }
}

static inline void store_le32(uint8_t *p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
}

static inline uint32_t load_le32(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

static inline void sipround(uint64_t &v0, uint64_t &lane_word_1, uint64_t &lane_word_2, uint64_t &v3) noexcept {
    v0 += lane_word_1;
    lane_word_1 = rotl64(lane_word_1, 13u);
    lane_word_1 ^= v0;
    v0 = rotl64(v0, 32u);
    lane_word_2 += v3;
    v3 = rotl64(v3, 16u);
    v3 ^= lane_word_2;
    v0 += v3;
    v3 = rotl64(v3, 21u);
    v3 ^= v0;
    lane_word_2 += lane_word_1;
    lane_word_1 = rotl64(lane_word_1, 17u);
    lane_word_1 ^= lane_word_2;
    lane_word_2 = rotl64(lane_word_2, 32u);
}

/* CC0 SipHash-2-4 (Aumasson & Bernstein, 2012) over `prefix[0..prefix_len-1] || body[0..body_len-1]` */
static uint64_t siphash24_two_part(
    const uint8_t key[16],
    const uint8_t *prefix,
    size_t prefix_len,
    const uint8_t *body,
    size_t body_len) noexcept {
    const uint64_t k0 = load_le64(key);
    const uint64_t k1 = load_le64(key + 8u);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t lane_word_1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t lane_word_2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;

    const size_t total_len = prefix_len + body_len;
    auto byte_at = [&](size_t idx) noexcept -> uint8_t {
        return (idx < prefix_len) ? prefix[idx] : (body != nullptr ? body[idx - prefix_len] : 0u);
    };

    const size_t full_blocks = total_len >> 3u;
    for (size_t blk = 0u; blk < full_blocks; ++blk) {
        uint64_t m = 0ULL;
        const size_t base = blk << 3u;
        for (unsigned j = 0u; j < 8u; ++j) {
            m |= static_cast<uint64_t>(byte_at(base + j)) << (8u * j);
        }
        v3 ^= m;
        sipround(v0, lane_word_1, lane_word_2, v3);
        sipround(v0, lane_word_1, lane_word_2, v3);
        v0 ^= m;
    }

    uint64_t last = static_cast<uint64_t>(total_len & 0xFFu) << 56u;
    const size_t tail_base = full_blocks << 3u;
    const size_t rem = total_len & 7u;
    for (size_t j = 0u; j < rem; ++j) {
        last |= static_cast<uint64_t>(byte_at(tail_base + j)) << (8u * j);
    }
    v3 ^= last;
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    v0 ^= last;

    lane_word_2 ^= 0xFFULL;
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    return v0 ^ lane_word_1 ^ lane_word_2 ^ v3;
}

static void sip40_fill_whitening_byte_stream(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    const uint8_t whiten_key[16],
    uint8_t *xor_dst,
    size_t k_bytes) noexcept {
    const uint64_t k0 = load_le64(whiten_key);
    const uint64_t k1 = load_le64(whiten_key + 8u);
    const uint64_t m0 = 0x57344741ULL |
                        (static_cast<uint64_t>(n_bits & 0xFFFFu) << 32u) |
                        (static_cast<uint64_t>(k_bits & 0xFFFFu) << 48u);
    uint64_t b0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t b1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t b2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t b3 = 0x7465646279746573ULL ^ k1;
    b3 ^= m0;
    sipround(b0, b1, b2, b3);
    sipround(b0, b1, b2, b3);
    b0 ^= m0;

    const size_t n_words = (k_bytes + 7u) >> 3u;
    for (size_t w = 0u; w < n_words; ++w) {
        uint64_t v0 = b0, lane_word_1 = b1, lane_word_2 = b2, v3 = b3;
        if (w < 256u) {
            const uint64_t last = (13ULL << 56u) |
                                  (static_cast<uint64_t>(w) << 32u) |
                                  static_cast<uint64_t>(frame_id);
            v3 ^= last;
            sipround(v0, lane_word_1, lane_word_2, v3);
            sipround(v0, lane_word_1, lane_word_2, v3);
            v0 ^= last;
        } else {
            const uint64_t m1 = (static_cast<uint64_t>(static_cast<uint32_t>(w)) << 32u) |
                                static_cast<uint64_t>(frame_id);
            v3 ^= m1;
            sipround(v0, lane_word_1, lane_word_2, v3);
            sipround(v0, lane_word_1, lane_word_2, v3);
            v0 ^= m1;
            const uint64_t last = 16ULL << 56u;
            v3 ^= last;
            sipround(v0, lane_word_1, lane_word_2, v3);
            sipround(v0, lane_word_1, lane_word_2, v3);
            v0 ^= last;
        }
        lane_word_2 ^= 0xFFULL;
        sipround(v0, lane_word_1, lane_word_2, v3);
        sipround(v0, lane_word_1, lane_word_2, v3);
        sipround(v0, lane_word_1, lane_word_2, v3);
        sipround(v0, lane_word_1, lane_word_2, v3);
        const uint64_t stream_w = v0 ^ lane_word_1 ^ lane_word_2 ^ v3;

        const size_t base = w << 3u;
        if (base + 8u <= k_bytes) {
            store_le64(xor_dst + base, load_le64(xor_dst + base) ^ stream_w);
        } else {
            uint8_t sb[8];
            store_le64(sb, stream_w);
            const size_t chunk = k_bytes - base;
            for (size_t j = 0u; j < chunk; ++j) {
                xor_dst[base + j] ^= sb[j];
            }
        }
    }
    if (k_bytes > 0u) {
        xor_dst[k_bytes - 1u] &= tail_byte_mask(k_bits);
    }
}

static uint64_t sip40_compute_tag40(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    const uint8_t mac_key[16],
    const uint8_t *payload_bytes,
    size_t p_bytes) noexcept {
    const uint64_t k0 = load_le64(mac_key);
    const uint64_t k1 = load_le64(mac_key + 8u);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t lane_word_1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t lane_word_2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;

    static constexpr uint64_t kPfx0 = 0x000004104D344741ULL;
    v3 ^= kPfx0;
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    v0 ^= kPfx0;

    const uint64_t pfx1 =
        static_cast<uint64_t>((n_bits >> 16u) & 0xFFu) |
        (static_cast<uint64_t>((k_bits >> 16u) & 0xFFu) << 8u) |
        (static_cast<uint64_t>(n_bits & 0xFFFFu) << 16u) |
        (static_cast<uint64_t>(k_bits & 0xFFu) << 32u) |
        (static_cast<uint64_t>((k_bits >> 8u) & 0xFFu) << 56u);
    v3 ^= pfx1;
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    v0 ^= pfx1;

    const size_t total_len = 20u + p_bytes;
    size_t pos = 0u;
    uint32_t carry = frame_id;
    while (pos + 4u <= p_bytes) {
        const uint32_t next32 = load_le32(payload_bytes + pos);
        const uint64_t m = static_cast<uint64_t>(carry) | (static_cast<uint64_t>(next32) << 32u);
        v3 ^= m;
        sipround(v0, lane_word_1, lane_word_2, v3);
        sipround(v0, lane_word_1, lane_word_2, v3);
        v0 ^= m;
        pos += 4u;
        if (pos + 4u <= p_bytes) {
            carry = load_le32(payload_bytes + pos);
            pos += 4u;
        } else {
            uint64_t last = static_cast<uint64_t>(total_len & 0xFFu) << 56u;
            for (size_t j = 0u; pos + j < p_bytes; ++j) {
                last |= static_cast<uint64_t>(payload_bytes[pos + j]) << (8u * j);
            }
            v3 ^= last;
            sipround(v0, lane_word_1, lane_word_2, v3);
            sipround(v0, lane_word_1, lane_word_2, v3);
            v0 ^= last;
            lane_word_2 ^= 0xFFULL;
            sipround(v0, lane_word_1, lane_word_2, v3);
            sipround(v0, lane_word_1, lane_word_2, v3);
            sipround(v0, lane_word_1, lane_word_2, v3);
            sipround(v0, lane_word_1, lane_word_2, v3);
            return (v0 ^ lane_word_1 ^ lane_word_2 ^ v3) & 0xFFFFFFFFFFULL;
        }
    }
    uint64_t last = (static_cast<uint64_t>(total_len & 0xFFu) << 56u) | static_cast<uint64_t>(carry);
    for (size_t j = 0u; pos + j < p_bytes; ++j) {
        last |= static_cast<uint64_t>(payload_bytes[pos + j]) << (32u + 8u * j);
    }
    v3 ^= last;
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    v0 ^= last;
    lane_word_2 ^= 0xFFULL;
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    sipround(v0, lane_word_1, lane_word_2, v3);
    return (v0 ^ lane_word_1 ^ lane_word_2 ^ v3) & 0xFFFFFFFFFFULL;
}

/* Arbitrary-length `k_bits == n_bits` (`1 .. 65,536` bits) identity decode + ordered Chase bit-flip */
__attribute__((noinline)) static bobcat_status_t decode_identity_all_n(
    uint32_t n_bits,
    const int8_t *llr_q4,
    const uint8_t *hard_cw,
    const bobcat_decode_opts_t &eff_opts,
    uint32_t verify_cap,
    void *scratch,
    uint8_t *msg_out,
    bobcat_diag_t &diag) noexcept {
    const size_t k_bytes = bobcat_packed_bytes(n_bits);
    auto *cand = static_cast<uint8_t *>(scratch);
    memset(cand, 0, k_bytes);

    uint32_t weak_idx[6] = {};
    int32_t  weak_mag[6] = {100000, 100000, 100000, 100000, 100000, 100000};
    int      n_weak = 0;

    for (uint32_t i = 0u; i < n_bits; ++i) {
        const bool pinned = (eff_opts.known_mask != nullptr) && (get_bit_lsb(eff_opts.known_mask, i) != 0u);
        if (pinned) {
            set_bit_lsb(cand, i, get_bit_lsb(eff_opts.known_bits, i));
            continue;
        }
        const int32_t v = static_cast<int32_t>(sample_channel_llr(llr_q4, hard_cw, i));
        set_bit_lsb(cand, i, (v < 0) ? 1u : 0u);
        const int32_t w = (v < 0) ? -v : v;
        int pos = n_weak;
        if (n_weak < 6) ++n_weak;
        else if (w >= weak_mag[5]) pos = -1;
        else pos = 5;
        if (pos >= 0) {
            while (pos > 0 && w < weak_mag[pos - 1]) {
                weak_mag[pos] = weak_mag[pos - 1];
                weak_idx[pos] = weak_idx[pos - 1];
                --pos;
            }
            weak_mag[pos] = w;
            weak_idx[pos] = i;
        }
    }
    cand[k_bytes - 1u] &= tail_byte_mask(n_bits);
    diag.effort_used = eff_opts.effort;
    const bool greedy_flag = (eff_opts.flags & BOBCAT_FLAG_GREEDY_ONLY) != 0u;

    if (greedy_flag && n_weak > 0 && weak_mag[0] == 0) {
        return (eff_opts.verify_cb != nullptr)
                   ? BOBCAT_ERR_REJECTED_UNVERIFIED
                   : BOBCAT_ERR_UNCORRECTABLE;
    }

    if (eff_opts.verify_cb == nullptr) {
        if (greedy_flag) {
            diag.effort_used = BOBCAT_EFFORT_ULTRA_FAST;
        }
        diag.flags_out |= BOBCAT_DIAG_FLAG_UNVERIFIED_BEST;
        memcpy(msg_out, cand, k_bytes);
        return BOBCAT_OK;
    }

    if (greedy_flag) {
        if (diag.verify_calls >= verify_cap) {
            diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
            return BOBCAT_ERR_BUDGET_EXHAUSTED;
        }
        ++diag.verify_calls;
        if (eff_opts.verify_cb(cand, n_bits, eff_opts.verify_ctx)) {
            diag.effort_used = BOBCAT_EFFORT_ULTRA_FAST;
            diag.subblocks_verified = 1u;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
            memcpy(msg_out, cand, k_bytes);
            return BOBCAT_OK;
        }
        if (diag.verify_calls >= verify_cap) {
            diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
            return BOBCAT_ERR_BUDGET_EXHAUSTED;
        }
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    uint32_t masks[64];
    int32_t  costs[64];
    const int total_m = 1 << n_weak;
    for (int m = 0; m < total_m; ++m) {
        int32_t c_sum = 0;
        for (int r = 0; r < n_weak; ++r) if ((m >> r) & 1) c_sum += weak_mag[r];
        int pos = m;
        while (pos > 0 && c_sum < costs[pos - 1]) {
            costs[pos] = costs[pos - 1];
            masks[pos] = masks[pos - 1];
            --pos;
        }
        costs[pos] = c_sum;
        masks[pos] = static_cast<uint32_t>(m);
    }

    uint32_t uf_cap = 0u, fast_cap = 0u, bal_cap = 0u, deep_cap = 0u;
    identity_stage_caps(eff_opts.effort, verify_cap, uf_cap, fast_cap, bal_cap, deep_cap);

    for (int m_i = 0; m_i < total_m; ++m_i) {
        if (diag.verify_calls >= verify_cap) break;
        const uint32_t m = masks[m_i];
        for (int r = 0; r < n_weak; ++r) {
            if ((m >> static_cast<unsigned>(r)) & 1u) {
                const uint32_t bi = weak_idx[r];
                cand[bi >> 3u] ^= static_cast<uint8_t>(1u << (bi & 7u));
            }
        }
        ++diag.verify_calls;
        const bool ok = eff_opts.verify_cb(cand, n_bits, eff_opts.verify_ctx);
        if (ok) {
            if (diag.verify_calls <= uf_cap) {
                diag.effort_used = BOBCAT_EFFORT_ULTRA_FAST;
            } else if (diag.verify_calls <= fast_cap) {
                diag.effort_used = BOBCAT_EFFORT_FAST;
            } else if (diag.verify_calls <= bal_cap) {
                diag.effort_used = BOBCAT_EFFORT_BALANCED;
            } else {
                diag.effort_used = eff_opts.effort;
            }
            diag.subblocks_verified = 1u;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
            memcpy(msg_out, cand, k_bytes);
            return BOBCAT_OK;
        }
        for (int r = 0; r < n_weak; ++r) {
            if ((m >> static_cast<unsigned>(r)) & 1u) {
                const uint32_t bi = weak_idx[r];
                cand[bi >> 3u] ^= static_cast<uint8_t>(1u << (bi & 7u));
            }
        }
    }

    if (diag.verify_calls >= verify_cap && int(diag.verify_calls) < total_m) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
        return BOBCAT_ERR_BUDGET_EXHAUSTED;
    }
    if (diag.verify_calls >= verify_cap) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
        return BOBCAT_ERR_BUDGET_EXHAUSTED;
    }
    return BOBCAT_ERR_REJECTED_UNVERIFIED;
}

/* Arbitrary-length `k_bits == 1` (`2 .. 65,536` bits) exact ML soft-sum repetition */
static bobcat_status_t decode_repetition1_all_n(
    uint32_t n_bits,
    const int8_t *llr_q4,
    const uint8_t *hard_cw,
    const bobcat_decode_opts_t &eff_opts,
    uint32_t verify_cap,
    uint8_t *msg_out,
    bobcat_diag_t &diag) noexcept {
    diag.effort_used = eff_opts.effort;
    const bool greedy_flag = (eff_opts.flags & BOBCAT_FLAG_GREEDY_ONLY) != 0u;
    const bool pinned = (eff_opts.known_mask != nullptr) && ((eff_opts.known_mask[0] & 1u) != 0u);
    uint8_t cands[2] = {0u, 1u};
    int n_cands = 2;
    if (pinned) {
        cands[0] = static_cast<uint8_t>(eff_opts.known_bits[0] & 1u);
        n_cands = 1;
        if (greedy_flag) {
            for (uint32_t i = 0u; i < n_bits; ++i) {
                const int8_t v = sample_channel_llr(llr_q4, hard_cw, i);
                if (v == 0 || ((v < 0) ? 1u : 0u) != cands[0]) {
                    return (eff_opts.verify_cb != nullptr)
                               ? BOBCAT_ERR_REJECTED_UNVERIFIED
                               : BOBCAT_ERR_UNCORRECTABLE;
                }
            }
        }
    } else {
        int64_t sum = 0;
        bool has_pos = false, has_neg = false, has_zero = false;
        for (uint32_t i = 0u; i < n_bits; ++i) {
            const int8_t v = sample_channel_llr(llr_q4, hard_cw, i);
            sum += static_cast<int64_t>(v);
            if (v > 0) has_pos = true;
            else if (v < 0) has_neg = true;
            else has_zero = true;
        }
        if (greedy_flag) {
            if (has_zero || (has_pos && has_neg)) {
                return (eff_opts.verify_cb != nullptr)
                           ? BOBCAT_ERR_REJECTED_UNVERIFIED
                           : BOBCAT_ERR_UNCORRECTABLE;
            }
            n_cands = 1;
        }
        cands[0] = (sum < 0) ? 1u : 0u;
        cands[1] = static_cast<uint8_t>(cands[0] ^ 1u);
    }

    if (eff_opts.verify_cb == nullptr) {
        if (greedy_flag) {
            diag.effort_used = BOBCAT_EFFORT_ULTRA_FAST;
        }
        diag.flags_out |= BOBCAT_DIAG_FLAG_UNVERIFIED_BEST;
        msg_out[0] = cands[0];
        return BOBCAT_OK;
    }

    for (int ci = 0; ci < n_cands; ++ci) {
        if (diag.verify_calls >= verify_cap) {
            diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
            return BOBCAT_ERR_BUDGET_EXHAUSTED;
        }
        ++diag.verify_calls;
        if (eff_opts.verify_cb(&cands[ci], 1u, eff_opts.verify_ctx)) {
            diag.effort_used = BOBCAT_EFFORT_ULTRA_FAST;
            diag.subblocks_verified = 1u;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
            msg_out[0] = cands[ci];
            return BOBCAT_OK;
        }
    }
    if (diag.verify_calls >= verify_cap) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
        return BOBCAT_ERR_BUDGET_EXHAUSTED;
    }
    return BOBCAT_ERR_REJECTED_UNVERIFIED;
}

// Keep the fixed-size channel and mask arrays off the large-frame path.
__attribute__((noinline)) static bobcat_status_t decode_short_entry(
    uint32_t n_bits, uint32_t k_bits, const int8_t *llr_q4, const uint8_t *hard_cw,
    const bobcat_decode_opts_t &eff_opts, void *scratch, size_t scratch_bytes,
    uint8_t *msg_out, bobcat_diag_t &diag, const FecKernelTable *kt,
    const uint8_t *plan, uint32_t verify_cap) noexcept {
    const bool allow_unverified = (eff_opts.flags & BOBCAT_FLAG_ALLOW_UNVERIFIED) != 0u;
    const size_t k_bytes = bobcat_packed_bytes(k_bits);
    bobcat_status_t status;
    int8_t hard_llr[96];
    const int8_t *rx_ptr = llr_q4;
    if (rx_ptr == nullptr) {
        for (uint32_t j = 0u; j < n_bits; ++j) {
            hard_llr[j] = (get_bit_lsb(hard_cw, j) != 0u)
                              ? static_cast<int8_t>(-32)
                              : static_cast<int8_t>(32);
        }
        rx_ptr = hard_llr;
    }
    uint64_t mask_u64[16];
    uint64_t bits_u64[16];
    const uint64_t *pmask = nullptr;
    const uint64_t *pbits = nullptr;
    if (eff_opts.known_mask != nullptr) {
        fec::short_wire::load_subblock_u64(eff_opts.known_mask, 0u, k_bits, mask_u64);
        fec::short_wire::load_subblock_u64(eff_opts.known_bits, 0u, k_bits, bits_u64);
        pmask = mask_u64;
        pbits = bits_u64;
    }

    SingleBlockDecodeReq sreq{};
    sreq.plan = plan;
    sreq.n = static_cast<int>(n_bits);
    sreq.k = static_cast<int>(k_bits);
    sreq.llr_q4 = rx_ptr;
    sreq.effort = eff_opts.effort;
    sreq.low_ram_32k = (eff_opts.flags & BOBCAT_FLAG_LOW_RAM_32K) != 0u;
    sreq.allow_unverified = allow_unverified;
    sreq.max_verify_calls = verify_cap;
    sreq.verify_cb = eff_opts.verify_cb;
    sreq.verify_ctx = eff_opts.verify_ctx;
    sreq.known_mask = pmask;
    sreq.known_bits = pbits;
    sreq.scratch = scratch;
    sreq.scratch_bytes = scratch_bytes;
    sreq.greedy_only = (eff_opts.flags & BOBCAT_FLAG_GREEDY_ONLY) != 0u;

    SingleBlockDecodeOut sout{};
    kt->decode_single_block(sreq, sout);
    diag.verify_calls = sout.verify_calls;
    diag.effort_used = sout.effort_used;

    if (sout.status == BlockSolveStatus::kVerified) {
        diag.subblocks_verified = 1u;
        diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
        memset(msg_out, 0, k_bytes);
        fec::short_wire::store_subblock_u64(sout.u_best, 0u, k_bits, msg_out);
        msg_out[k_bytes - 1u] &= tail_byte_mask(k_bits);
        status = BOBCAT_OK;
    } else if (sout.status == BlockSolveStatus::kUnverifiedBest) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_UNVERIFIED_BEST;
        memset(msg_out, 0, k_bytes);
        fec::short_wire::store_subblock_u64(sout.u_best, 0u, k_bits, msg_out);
        msg_out[k_bytes - 1u] &= tail_byte_mask(k_bits);
        status = BOBCAT_OK;
    } else if (sout.status == BlockSolveStatus::kBudgetExhausted) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
        status = BOBCAT_ERR_BUDGET_EXHAUSTED;
    } else if (sout.status == BlockSolveStatus::kRejected) {
        status = (eff_opts.verify_cb != nullptr)
                     ? BOBCAT_ERR_REJECTED_UNVERIFIED
                     : BOBCAT_ERR_UNCORRECTABLE;
    } else {
        status = BOBCAT_ERR_INVALID_ARG;
    }
    return status;
}

static bobcat_status_t decode_common_entry(
    uint32_t n_bits,
    uint32_t k_bits,
    const int8_t *llr_q4,
    const uint8_t *hard_cw,
    const bobcat_decode_opts_t *opts,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out,
    bobcat_diag_t *diag_out, const uint8_t *plan=nullptr) noexcept {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        (llr_q4 == nullptr && hard_cw == nullptr) ||
        scratch == nullptr ||
        msg_out == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((reinterpret_cast<uintptr_t>(scratch) & (BOBCAT_WORKSPACE_ALIGN - 1u)) != 0u) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }

    bobcat_decode_opts_t eff_opts = bobcat_decode_opts_default();
    if (opts != nullptr) {
        memcpy(&eff_opts, opts, sizeof(eff_opts));
    }
    if (enum_bits(eff_opts.effort) > BOBCAT_EFFORT_DEEP ||
        (eff_opts.flags & ~kKnownDecodeFlags) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((eff_opts.known_mask == nullptr) != (eff_opts.known_bits == nullptr)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const bool allow_unverified = (eff_opts.flags & BOBCAT_FLAG_ALLOW_UNVERIFIED) != 0u;
    if (k_bits < n_bits && eff_opts.verify_cb == nullptr && !allow_unverified) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    bobcat_isa_t resolved_isa = BOBCAT_ISA_SCALAR;
    if (enum_bits(eff_opts.isa) > BOBCAT_ISA_WASM_SIMD128) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }
    const FecKernelTable *kt = resolve_fec_kernels(eff_opts.isa, &resolved_isa);
    if (kt == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }

    const size_t req_scratch = bobcat_scratch_bytes(
        n_bits, k_bits, eff_opts.effort, eff_opts.flags);
    if (req_scratch == 0u || scratch_bytes < req_scratch) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const size_t k_bytes = bobcat_packed_bytes(k_bits);
    const size_t ch_bytes = (llr_q4 != nullptr)
                                ? static_cast<size_t>(n_bits)
                                : bobcat_packed_bytes(n_bits);
    const void *ch_ptr = (llr_q4 != nullptr)
                             ? static_cast<const void *>(llr_q4)
                             : static_cast<const void *>(hard_cw);
    if (ranges_overlap(scratch, req_scratch, msg_out, k_bytes) ||
        ranges_overlap(scratch, req_scratch, ch_ptr, ch_bytes) ||
        ranges_overlap(scratch, req_scratch, eff_opts.known_mask, k_bytes) ||
        ranges_overlap(scratch, req_scratch, eff_opts.known_bits, k_bytes) ||
        ranges_overlap(scratch, req_scratch, diag_out, sizeof(bobcat_diag_t)) ||
        ranges_overlap(msg_out, k_bytes, ch_ptr, ch_bytes) ||
        ranges_overlap(msg_out, k_bytes, eff_opts.known_mask, k_bytes) ||
        ranges_overlap(msg_out, k_bytes, eff_opts.known_bits, k_bytes) ||
        ranges_overlap(msg_out, k_bytes, diag_out, sizeof(bobcat_diag_t))) {
        return BOBCAT_ERR_OVERLAP;
    }

    const uint32_t verify_cap =
        (eff_opts.max_verify_calls == 0u) ? BOBCAT_DEFAULT_VERIFY_CALLS : eff_opts.max_verify_calls;

    bobcat_diag_t diag{};
    diag.subblocks = 1;
    diag.effort_used = eff_opts.effort;
    diag.isa_used = resolved_isa;
    if ((eff_opts.flags & BOBCAT_FLAG_LOW_RAM_32K) != 0u) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_LOW_RAM_32K;
    }

    bobcat_status_t status = BOBCAT_ERR_INTERNAL;
    if (k_bits == n_bits) {
        status = decode_identity_all_n(
            n_bits, llr_q4, hard_cw, eff_opts, verify_cap, scratch, msg_out, diag);
    } else if (k_bits == 1u) {
        status = decode_repetition1_all_n(
            n_bits, llr_q4, hard_cw, eff_opts, verify_cap, msg_out, diag);

    } else if (n_bits > 96u || (n_bits > 32u && k_bits + 1u == n_bits)) {
        status = kt->decode_frame(n_bits, k_bits, llr_q4, hard_cw, eff_opts,
                                  static_cast<uint8_t *>(scratch), msg_out, diag, plan);
    } else {
        status = decode_short_entry(n_bits, k_bits, llr_q4, hard_cw, eff_opts, scratch, scratch_bytes,
                                    msg_out, diag, kt, plan, verify_cap);
    }

    if (diag_out != nullptr) {
        *diag_out = diag;
    }
    return status;
}

} // namespace

bobcat_isa_t detect_best_fec_isa() noexcept {
    const uint32_t mask = load_fec_isa_mask();
    static constexpr bobcat_isa_t kOrder[] = {
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_NEON,
        BOBCAT_ISA_WASM_SIMD128,
        BOBCAT_ISA_SCALAR,
    };
    for (size_t i = 0u; i < sizeof(kOrder) / sizeof(kOrder[0]); ++i) {
        const uint32_t bit = 1u << static_cast<uint32_t>(kOrder[i]);
        if ((mask & bit) != 0u) {
            return kOrder[i];
        }
    }
    return BOBCAT_ISA_SCALAR;
}

bool is_fec_isa_supported(bobcat_isa_t isa) noexcept {
    if (isa == BOBCAT_ISA_AUTO) {
        return true;
    }
    const int32_t v = static_cast<int32_t>(isa);
    if (v < static_cast<int32_t>(BOBCAT_ISA_SCALAR) ||
        v > static_cast<int32_t>(BOBCAT_ISA_WASM_SIMD128)) {
        return false;
    }
    const uint32_t mask = load_fec_isa_mask();
    return (mask & (1u << static_cast<uint32_t>(isa))) != 0u;
}

const FecKernelTable *resolve_fec_kernels(
    bobcat_isa_t requested,
    bobcat_isa_t *resolved_out) noexcept {
    const bobcat_isa_t target =
        (requested == BOBCAT_ISA_AUTO) ? detect_best_fec_isa() : requested;
    if (!is_fec_isa_supported(target)) {
        return nullptr;
    }
    if (resolved_out != nullptr) {
        *resolved_out = target;
    }
    switch (target) {
#if defined(BOBCAT_HAS_FEC_AVX512)
        case BOBCAT_ISA_AVX512:
            return fec_kernels_avx512();
#endif
#if defined(BOBCAT_HAS_FEC_AVX2)
        case BOBCAT_ISA_AVX2:
            return fec_kernels_avx2();
#endif
#if defined(BOBCAT_HAS_FEC_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return fec_kernels_ssse3();
#endif
#if defined(BOBCAT_HAS_FEC_NEON_V80)
        case BOBCAT_ISA_NEON:
            return fec_kernels_neon_v80();
#endif
#if defined(BOBCAT_HAS_FEC_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return fec_kernels_wasm_simd128();
#endif
#if !defined(BOBCAT_WASM_ONLY) || defined(BOBCAT_HAS_FEC_SCALAR)
        case BOBCAT_ISA_SCALAR:
        default:
            return fec_kernels_scalar();
#else
        default:
            return nullptr;
#endif
    }
}

} // namespace bobcat::fec_detail

extern "C" {

uint32_t bobcat_abi_version(void) {
    return BOBCAT_ABI_VERSION;
}

const char *bobcat_version_string(void) {
    return "1.0.0";
}

bobcat_isa_t bobcat_detected_isa(void) {
    return bobcat::fec_detail::detect_best_fec_isa();
}

const char *bobcat_isa_name(bobcat_isa_t isa) {
    switch (bobcat::fec_detail::enum_bits(isa)) {
        case BOBCAT_ISA_AUTO:         return "Auto";
        case BOBCAT_ISA_SCALAR:       return "Scalar";
        case BOBCAT_ISA_SSSE3:        return "SSSE3";
        case BOBCAT_ISA_AVX2:         return "AVX2";
        case BOBCAT_ISA_AVX2_GFNI:    return "AVX2_GFNI";
        case BOBCAT_ISA_AVX512:       return "AVX512";
        case BOBCAT_ISA_AVX512_GFNI:  return "AVX512_GFNI";
        case BOBCAT_ISA_NEON:         return "NEON";
        case BOBCAT_ISA_WASM_SIMD128: return "WASM_SIMD128";
        default:                      return "UNKNOWN";
    }
}

const char *bobcat_status_string(bobcat_status_t status) {
    switch (static_cast<int32_t>(bobcat::fec_detail::enum_bits(status))) {
        case BOBCAT_OK:                                return "BOBCAT_OK";
        case BOBCAT_ERR_REJECTED_UNVERIFIED:           return "BOBCAT_ERR_REJECTED_UNVERIFIED";
        case BOBCAT_ERR_UNCORRECTABLE:                 return "BOBCAT_ERR_UNCORRECTABLE";
        case BOBCAT_ERR_INVALID_ARG:                   return "BOBCAT_ERR_INVALID_ARG";
        case BOBCAT_ERR_BUFFER_TOO_SMALL:              return "BOBCAT_ERR_BUFFER_TOO_SMALL";
        case BOBCAT_ERR_WORKSPACE_TOO_SMALL:           return "BOBCAT_ERR_WORKSPACE_TOO_SMALL";
        case BOBCAT_ERR_UNALIGNED_WORKSPACE:           return "BOBCAT_ERR_UNALIGNED_WORKSPACE";
        case BOBCAT_ERR_UNSUPPORTED_ISA:               return "BOBCAT_ERR_UNSUPPORTED_ISA";
        case BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED:  return "BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED";
        case BOBCAT_ERR_UNSUPPORTED_PROFILE:           return "BOBCAT_ERR_UNSUPPORTED_PROFILE";
        case BOBCAT_ERR_OVERLAP:                       return "BOBCAT_ERR_OVERLAP";
        case BOBCAT_ERR_OVERFLOW:                      return "BOBCAT_ERR_OVERFLOW";
        case BOBCAT_ERR_BAD_STATE:                     return "BOBCAT_ERR_BAD_STATE";
        case BOBCAT_ERR_DUPLICATE:                     return "BOBCAT_ERR_DUPLICATE";
        case BOBCAT_ERR_NEED_MORE:                     return "BOBCAT_ERR_NEED_MORE";
        case BOBCAT_ERR_CALIBRATION:                   return "BOBCAT_ERR_CALIBRATION";
        case BOBCAT_ERR_INTERNAL:                      return "BOBCAT_ERR_INTERNAL";
        case BOBCAT_ERR_ABI_MISMATCH:                  return "BOBCAT_ERR_ABI_MISMATCH";
        case BOBCAT_ERR_BUDGET_EXHAUSTED:              return "BOBCAT_ERR_BUDGET_EXHAUSTED";
        default:                                       return "UNKNOWN";
    }
}

size_t bobcat_workspace_alignment(void) {
    return BOBCAT_WORKSPACE_ALIGN;
}

bool bobcat_params_valid(uint32_t n_bits, uint32_t k_bits) {
    if (!n_bits || n_bits > BOBCAT_MAX_N_BITS || !k_bits || k_bits > n_bits)
        return false;
    if (n_bits > BOBCAT_MAX_BLOCK)
        return false;
    if (n_bits <= 96)
        return BOBCAT_ENABLE_REGIME_SHORT;
    if (n_bits <= 640 || bobcat::fec_detail::extended_trellis(n_bits, k_bits))
        return BOBCAT_ENABLE_REGIME_TBCC;
    return BOBCAT_ENABLE_REGIME_LDPC;
}

uint64_t bobcat_wire_fingerprint(uint32_t n, uint32_t k) {
    return bobcat_params_valid(n, k) ? bobcat::fec_detail::fingerprint(n, k) : 0;
}

size_t bobcat_plan_bytes(uint32_t n, uint32_t k) {
    return bobcat_params_valid(n, k) ? bobcat::fec_detail::plan_size(n, k) : 0;
}

bobcat_status_t bobcat_fec_plan_init(uint32_t n, uint32_t k, void *storage, size_t capacity) {
    auto size = bobcat_plan_bytes(n, k);
    if (!size || !storage)
        return BOBCAT_ERR_INVALID_ARG;
    if (reinterpret_cast<uintptr_t>(storage) % bobcat::fec_detail::header_size)
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    if (capacity < size)
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    bobcat::fec_detail::PlanHeader h{bobcat::fec_detail::plan_tag(n, k), n, k, size};
    memset(storage, 0, size);
    bobcat::fec_detail::build_plan(n, k, static_cast<uint8_t *>(storage) + bobcat::fec_detail::header_size);
    memcpy(storage, &h, sizeof h);
    return BOBCAT_OK;
}
bobcat_status_t bobcat_encode_with_plan(const void *storage, const uint8_t *msg, uint8_t *cw) {
    bobcat::fec_detail::PlanHeader h;
    auto status = bobcat::fec_detail::read_plan(storage, h);
    if (status != BOBCAT_OK)
        return status;
    if (!msg || !cw)
        return BOBCAT_ERR_INVALID_ARG;
    if (bobcat::fec_detail::ranges_overlap(cw, bobcat_packed_bytes(h.n), storage, h.size) ||
        bobcat::fec_detail::ranges_overlap(cw, bobcat_packed_bytes(h.n), msg, bobcat_packed_bytes(h.k)))
        return BOBCAT_ERR_OVERLAP;
    return bobcat::fec_detail::encode_frame(h.n, h.k, msg, cw, bobcat::fec_detail::payload(storage, h));
}
bobcat_status_t bobcat_decode_soft_with_plan(const void *storage, const int8_t *q,
                                             const bobcat_decode_opts_t *opt, void *scratch, size_t size,
                                             uint8_t *out, bobcat_diag_t *diag) {
    bobcat::fec_detail::PlanHeader h;
    auto status = bobcat::fec_detail::read_plan(storage, h);
    if (status != BOBCAT_OK)
        return status;
    if (!q || !out || !scratch)
        return BOBCAT_ERR_INVALID_ARG;
    if (bobcat::fec_detail::ranges_overlap(storage, h.size, scratch, size) ||
        bobcat::fec_detail::ranges_overlap(storage, h.size, out, bobcat_packed_bytes(h.k)) ||
        bobcat::fec_detail::ranges_overlap(storage, h.size, diag, sizeof(bobcat_diag_t)))
        return BOBCAT_ERR_OVERLAP;
    return bobcat::fec_detail::decode_common_entry(h.n, h.k, q, nullptr, opt, scratch, size, out, diag,
                                                   bobcat::fec_detail::payload(storage, h));
}

size_t bobcat_scratch_bytes(uint32_t n_bits, uint32_t k_bits, bobcat_effort_t effort, uint32_t flags) {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        bobcat::fec_detail::enum_bits(effort) > BOBCAT_EFFORT_DEEP ||
        (flags & ~bobcat::fec_detail::kKnownDecodeFlags) != 0u) {
        return 0u;
    }

    if ((flags & BOBCAT_FLAG_GREEDY_ONLY) || k_bits == 1 ||
        k_bits == n_bits || k_bits + 1 == n_bits)
        return bobcat::fec_detail::kFecScratchGreedyBytes;
    if ((flags & BOBCAT_FLAG_LOW_RAM_32K) || n_bits <= 96)
        return bobcat::fec_detail::kFecScratchL1Bytes;
#if BOBCAT_ENABLE_REGIME_LDPC
    if (const auto *profile = bobcat::fec_detail::native_ldpc::find(n_bits, k_bits))
        return profile->scratch(effort);
#endif
    return bobcat::fec_detail::kFecScratchL2Bytes;
}

bobcat_status_t bobcat_encode(
    uint32_t n_bits,
    uint32_t k_bits,
    const uint8_t *msg_bytes,
    uint8_t *codeword_bytes) {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        msg_bytes == nullptr ||
        codeword_bytes == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t k_bytes = bobcat_packed_bytes(k_bits);
    const size_t n_bytes = bobcat_packed_bytes(n_bits);
    if (bobcat::fec_detail::ranges_overlap(msg_bytes, k_bytes, codeword_bytes, n_bytes)) {
        return BOBCAT_ERR_OVERLAP;
    }

    return bobcat::fec_detail::encode_frame(n_bits,k_bits,msg_bytes,codeword_bytes);
}

bobcat_status_t bobcat_decode_soft(
    uint32_t n_bits,
    uint32_t k_bits,
    const int8_t *llr_q4,
    const bobcat_decode_opts_t *opts,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out,
    bobcat_diag_t *diag_out) {
    if (llr_q4 == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    return bobcat::fec_detail::decode_common_entry(
        n_bits, k_bits, llr_q4, nullptr, opts, scratch, scratch_bytes, msg_out, diag_out);
}

bobcat_status_t bobcat_decode_hard(
    uint32_t n_bits,
    uint32_t k_bits,
    const uint8_t *codeword_bytes,
    const bobcat_decode_opts_t *opts,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out,
    bobcat_diag_t *diag_out) {
    if (codeword_bytes == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    return bobcat::fec_detail::decode_common_entry(
        n_bits, k_bits, nullptr, codeword_bytes, opts, scratch, scratch_bytes, msg_out, diag_out);
}

int8_t bobcat_boxplus_q4_i8(int8_t a_q4, int8_t b_q4) {
    return bobcat::fec_detail::exact_boxplus_q4(a_q4, b_q4);
}

bobcat_status_t bobcat_boxplus_q4_array(
    const int8_t *a_q4,
    const int8_t *b_q4,
    size_t count,
    int8_t *out_q4) {
    if (count == 0u) {
        return BOBCAT_OK;
    }
    if (a_q4 == nullptr || b_q4 == nullptr || out_q4 == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_isa_t resolved = BOBCAT_ISA_SCALAR;
    const bobcat::fec_detail::FecKernelTable *kt =
        bobcat::fec_detail::resolve_fec_kernels(BOBCAT_ISA_AUTO, &resolved);
    kt->boxplus_q4_array(a_q4, b_q4, count, out_q4);
    return BOBCAT_OK;
}

bobcat_status_t bobcat_combine_xor_q4(
    uint32_t n_bits,
    const int8_t *rx_target_llr_q4,
    const int8_t *rx_xor_llr_q4,
    const uint8_t *partner_codeword_bytes,
    int8_t *out_llr_q4) {
    if (n_bits == 0u || n_bits > BOBCAT_MAX_N_BITS ||
        rx_xor_llr_q4 == nullptr ||
        partner_codeword_bytes == nullptr ||
        out_llr_q4 == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_isa_t resolved = BOBCAT_ISA_SCALAR;
    const bobcat::fec_detail::FecKernelTable *kt =
        bobcat::fec_detail::resolve_fec_kernels(BOBCAT_ISA_AUTO, &resolved);
    kt->combine_xor_q4(n_bits, rx_target_llr_q4, rx_xor_llr_q4, partner_codeword_bytes, out_llr_q4);
    return BOBCAT_OK;
}

bobcat_status_t bobcat_glare_filter_q4(
    const int16_t *raw_samples_q3,
    const uint8_t *sat_mask_bytes,
    size_t count,
    int8_t *out_llr_q4) {
    if (count == 0u) {
        return BOBCAT_OK;
    }
    if (raw_samples_q3 == nullptr || out_llr_q4 == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_isa_t resolved = BOBCAT_ISA_SCALAR;
    const bobcat::fec_detail::FecKernelTable *kt =
        bobcat::fec_detail::resolve_fec_kernels(BOBCAT_ISA_AUTO, &resolved);
    kt->glare_filter_q4(raw_samples_q3, sat_mask_bytes, count, out_llr_q4);
    return BOBCAT_OK;
}

bobcat_status_t bobcat_glare_filter_quads224_q4(
    const int16_t *raw_q3,
    const uint8_t *sat_lsb,
    uint32_t valid_symbols,
    int8_t *out_q4) {
    if (raw_q3 == nullptr ||
        out_q4 == nullptr ||
        valid_symbols < 4u ||
        valid_symbols > 224u ||
        (valid_symbols & 3u) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t raw_bytes = static_cast<size_t>(valid_symbols) * sizeof(int16_t);
    const size_t out_bytes = static_cast<size_t>(valid_symbols) * sizeof(int8_t);
    const size_t sat_bytes = bobcat_packed_bytes(valid_symbols);
    if (bobcat::fec_detail::ranges_overlap(out_q4, out_bytes, raw_q3, raw_bytes) ||
        (sat_lsb != nullptr && bobcat::fec_detail::ranges_overlap(out_q4, out_bytes, sat_lsb, sat_bytes))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    bobcat_isa_t resolved = BOBCAT_ISA_SCALAR;
    const bobcat::fec_detail::FecKernelTable *kt =
        bobcat::fec_detail::resolve_fec_kernels(BOBCAT_ISA_AUTO, &resolved);
    kt->glare_filter_quads224_q4(raw_q3, sat_lsb, valid_symbols, out_q4);
    return BOBCAT_OK;
}

bobcat_status_t bobcat_sip40_seal(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    const uint8_t mac_key[16],
    const uint8_t whiten_key[16],
    const uint8_t *payload_bytes,
    uint8_t *framed_msg_out) {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        k_bits <= BOBCAT_SIP40_TAG_BITS ||
        mac_key == nullptr ||
        whiten_key == nullptr ||
        payload_bytes == nullptr ||
        framed_msg_out == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const uint32_t p_bits = k_bits - BOBCAT_SIP40_TAG_BITS;
    const size_t p_bytes = bobcat_packed_bytes(p_bits);
    const size_t k_bytes = bobcat_packed_bytes(k_bits);

    /* Copy payload into `framed_msg_out` first (supports in-place `payload_bytes == framed_msg_out`). */
    memmove(framed_msg_out, payload_bytes, p_bytes);
    if (k_bytes > p_bytes) {
        memset(framed_msg_out + p_bytes, 0, k_bytes - p_bytes);
    }
    framed_msg_out[p_bytes - 1u] &= bobcat::fec_detail::tail_byte_mask(p_bits);

    const uint64_t tag40 = bobcat::fec_detail::sip40_compute_tag40(
        n_bits, k_bits, frame_id, mac_key, framed_msg_out, p_bytes);

    for (uint32_t t = 0u; t < BOBCAT_SIP40_TAG_BITS; ++t) {
        const uint8_t tb = static_cast<uint8_t>((tag40 >> t) & 1ULL);
        bobcat::fec_detail::set_bit_lsb(framed_msg_out, p_bits + t, tb);
    }
    framed_msg_out[k_bytes - 1u] &= bobcat::fec_detail::tail_byte_mask(k_bits);

    bobcat::fec_detail::sip40_fill_whitening_byte_stream(
        n_bits, k_bits, frame_id, whiten_key, framed_msg_out, k_bytes);
    return BOBCAT_OK;
}

bobcat_status_t bobcat_sip40_open(
    uint32_t n_bits,
    uint32_t k_bits,
    uint32_t frame_id,
    const uint8_t mac_key[16],
    const uint8_t whiten_key[16],
    const uint8_t *framed_msg_bytes,
    uint8_t *payload_out) {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        k_bits <= BOBCAT_SIP40_TAG_BITS ||
        mac_key == nullptr ||
        whiten_key == nullptr ||
        framed_msg_bytes == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const uint32_t p_bits = k_bits - BOBCAT_SIP40_TAG_BITS;
    const size_t p_bytes = bobcat_packed_bytes(p_bits);
    const size_t k_bytes = bobcat_packed_bytes(k_bits);

    if (k_bytes <= 128u) {
        uint8_t unwhitened[136] = {};
        memcpy(unwhitened, framed_msg_bytes, k_bytes);
        unwhitened[k_bytes - 1u] &= bobcat::fec_detail::tail_byte_mask(k_bits);
        bobcat::fec_detail::sip40_fill_whitening_byte_stream(
            n_bits, k_bits, frame_id, whiten_key, unwhitened, k_bytes);

        const uint64_t rx_tag =
            (bobcat::fec_detail::load_le64(unwhitened + (p_bits >> 3u)) >> (p_bits & 7u)) & 0xFFFFFFFFFFULL;
        unwhitened[p_bytes - 1u] &= bobcat::fec_detail::tail_byte_mask(p_bits);
        const uint64_t calc_tag = bobcat::fec_detail::sip40_compute_tag40(
            n_bits, k_bits, frame_id, mac_key, unwhitened, p_bytes);
        if (((calc_tag ^ rx_tag) & 0xFFFFFFFFFFULL) != 0ULL) {
            return BOBCAT_ERR_REJECTED_UNVERIFIED;
        }
        if (payload_out != nullptr) {
            memcpy(payload_out, unwhitened, p_bytes);
        }
        return BOBCAT_OK;
    }

    /* Streaming constant-memory SipHash-2-4 tag check over `k_bits > 1,024` (`payload_out` may be NULL!) */
    uint8_t whdr[16] = {};
    whdr[0] = 'A';
    whdr[1] = 'G';
    whdr[2] = '4';
    whdr[3] = 'W';
    whdr[4] = static_cast<uint8_t>(n_bits & 0xFFu);
    whdr[5] = static_cast<uint8_t>((n_bits >> 8u) & 0xFFu);
    whdr[6] = static_cast<uint8_t>(k_bits & 0xFFu);
    whdr[7] = static_cast<uint8_t>((k_bits >> 8u) & 0xFFu);
    bobcat::fec_detail::store_le32(whdr + 8u, frame_id);

    size_t cached_w = ~static_cast<size_t>(0u);
    uint64_t cached_sw = 0ULL;
    auto unwhitened_byte = [&](size_t byte_idx) noexcept -> uint8_t {
        const size_t w = byte_idx >> 3u;
        if (w != cached_w) {
            bobcat::fec_detail::store_le32(whdr + 12u, static_cast<uint32_t>(w));
            const size_t hdr_len = (w < 256u) ? 13u : 16u;
            cached_sw = bobcat::fec_detail::siphash24_two_part(
                whiten_key, whdr, hdr_len, nullptr, 0u);
            cached_w = w;
        }
        const uint8_t wb = static_cast<uint8_t>((cached_sw >> (8u * (byte_idx & 7u))) & 0xFFu);
        uint8_t v = static_cast<uint8_t>(framed_msg_bytes[byte_idx] ^ wb);
        if (byte_idx + 1u == k_bytes) {
            v &= bobcat::fec_detail::tail_byte_mask(k_bits);
        }
        return v;
    };

    uint64_t rx_tag = 0ULL;
    for (uint32_t t = 0u; t < BOBCAT_SIP40_TAG_BITS; ++t) {
        const uint32_t bi = p_bits + t;
        const uint8_t b = static_cast<uint8_t>((unwhitened_byte(bi >> 3u) >> (bi & 7u)) & 1u);
        rx_tag |= static_cast<uint64_t>(b) << t;
    }

    uint8_t pfx[20] = {};
    pfx[0] = 'A';
    pfx[1] = 'G';
    pfx[2] = '4';
    pfx[3] = 'M';
    pfx[4] = 0x10u;
    pfx[5] = 4u;
    pfx[8] = static_cast<uint8_t>((n_bits >> 16u) & 0xFFu);
    pfx[9] = static_cast<uint8_t>((k_bits >> 16u) & 0xFFu);
    pfx[10] = static_cast<uint8_t>(n_bits & 0xFFu);
    pfx[11] = static_cast<uint8_t>((n_bits >> 8u) & 0xFFu);
    pfx[12] = static_cast<uint8_t>(k_bits & 0xFFu);
    pfx[15] = static_cast<uint8_t>((k_bits >> 8u) & 0xFFu);
    bobcat::fec_detail::store_le32(pfx + 16u, frame_id);

    const uint64_t k0 = bobcat::fec_detail::load_le64(mac_key);
    const uint64_t k1 = bobcat::fec_detail::load_le64(mac_key + 8u);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0;
    uint64_t lane_word_1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t lane_word_2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;
    const size_t total_len = sizeof(pfx) + p_bytes;
    auto msg_byte = [&](size_t idx) noexcept -> uint8_t {
        if (idx < sizeof(pfx)) {
            return pfx[idx];
        }
        const size_t pi = idx - sizeof(pfx);
        uint8_t b = unwhitened_byte(pi);
        if (pi + 1u == p_bytes) {
            b &= bobcat::fec_detail::tail_byte_mask(p_bits);
        }
        return b;
    };
    const size_t full_blocks = total_len >> 3u;
    for (size_t blk = 0u; blk < full_blocks; ++blk) {
        uint64_t m = 0ULL;
        const size_t base = blk << 3u;
        for (unsigned j = 0u; j < 8u; ++j) {
            m |= static_cast<uint64_t>(msg_byte(base + j)) << (8u * j);
        }
        v3 ^= m;
        bobcat::fec_detail::sipround(v0, lane_word_1, lane_word_2, v3);
        bobcat::fec_detail::sipround(v0, lane_word_1, lane_word_2, v3);
        v0 ^= m;
    }
    uint64_t last = static_cast<uint64_t>(total_len & 0xFFu) << 56u;
    const size_t tail_base = full_blocks << 3u;
    for (size_t j = 0u; j < (total_len & 7u); ++j) {
        last |= static_cast<uint64_t>(msg_byte(tail_base + j)) << (8u * j);
    }
    v3 ^= last;
    bobcat::fec_detail::sipround(v0, lane_word_1, lane_word_2, v3);
    bobcat::fec_detail::sipround(v0, lane_word_1, lane_word_2, v3);
    v0 ^= last;
    lane_word_2 ^= 0xFFULL;
    bobcat::fec_detail::sipround(v0, lane_word_1, lane_word_2, v3);
    bobcat::fec_detail::sipround(v0, lane_word_1, lane_word_2, v3);
    bobcat::fec_detail::sipround(v0, lane_word_1, lane_word_2, v3);
    bobcat::fec_detail::sipround(v0, lane_word_1, lane_word_2, v3);
    const uint64_t calc_tag = (v0 ^ lane_word_1 ^ lane_word_2 ^ v3) & 0xFFFFFFFFFFULL;
    if (((calc_tag ^ rx_tag) & 0xFFFFFFFFFFULL) != 0ULL) {
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    if (payload_out != nullptr) {
        /* Support in-place `payload_out == framed_msg_bytes` safely via 8-byte staging */
        size_t i = 0u;
        while (i < p_bytes) {
            uint8_t chunk[8];
            const size_t rem = ((p_bytes - i) < 8u) ? (p_bytes - i) : 8u;
            for (size_t j = 0u; j < rem; ++j) {
                uint8_t b = unwhitened_byte(i + j);
                if (i + j + 1u == p_bytes) {
                    b &= bobcat::fec_detail::tail_byte_mask(p_bits);
                }
                chunk[j] = b;
            }
            memcpy(payload_out + i, chunk, rem);
            i += rem;
        }
    }
    return BOBCAT_OK;
}

} // extern "C"
