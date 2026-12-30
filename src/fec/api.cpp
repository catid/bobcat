/*
 * Bobcat (BOBCAT_1.0) — Public C99 Arbitrary-(n_bits, k_bits) Bit-FEC & Layer-2 API
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "internal.hpp"
#define BOBCAT_WIRE_TU_NS wire_api
#include "fec_wire_rc2.hpp"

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

#if defined(BOBCAT_SLIM_ZT)
static constexpr bool kIsSlimZtBuild = true;
#else
static constexpr bool kIsSlimZtBuild = false;
#endif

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
#if defined(BOBCAT_SLIM_ZT) && defined(BOBCAT_HAS_FEC_WASM_SIMD128)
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

static inline bool effort_valid(bobcat_effort_t effort) noexcept {
    switch (effort) {
        case BOBCAT_EFFORT_ULTRA_FAST:
        case BOBCAT_EFFORT_FAST:
        case BOBCAT_EFFORT_BALANCED:
        case BOBCAT_EFFORT_DEEP:
            return true;
        default:
            return false;
    }
}

static inline void compute_multi_sb_stage_caps(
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
    if (max_eff == BOBCAT_EFFORT_FAST) {
        uf_cap = (total > 4u) ? 4u : ((total > 1u) ? (total / 2u) : 0u);
        fast_cap = total;
        return;
    }
    if (max_eff == BOBCAT_EFFORT_BALANCED) {
        uf_cap = (total > 8u) ? 4u : ((total > 2u) ? (total / 3u) : 0u);
        bal_cap = total;
        return;
    }
    const uint32_t capped = (total < 64u) ? total : 64u;
    uint32_t avail = (capped > 8u) ? (capped - 8u) : 0u;
    if (avail > 16u) avail = 16u;
    bal_cap = avail;
    uf_cap = (bal_cap >= 8u) ? 4u : (bal_cap / 2u);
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

static inline void xor_subblock_u64_into_bytes(
    const uint64_t u_xor[16],
    uint32_t k_off,
    uint32_t k_len,
    uint8_t *msg_buf) noexcept {
    if (k_len == 0u) return;
    if ((k_off & 7u) == 0u && (k_len & 7u) == 0u) {
        uint8_t *dst = msg_buf + (k_off >> 3u);
        const uint32_t nb = k_len >> 3u;
        for (uint32_t b = 0u; b < nb; ++b) {
            dst[b] ^= static_cast<uint8_t>((u_xor[b >> 3u] >> ((b & 7u) * 8u)) & 0xFFu);
        }
        return;
    }
    for (uint32_t i = 0u; i < k_len; ++i) {
        if (((u_xor[i >> 6u] >> (i & 63u)) & 1ULL) != 0ULL) {
            const uint32_t bi = k_off + i;
            msg_buf[bi >> 3u] ^= static_cast<uint8_t>(1u << (bi & 7u));
        }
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

static inline void sipround(uint64_t &v0, uint64_t &v1, uint64_t &v2, uint64_t &v3) noexcept {
    v0 += v1;
    v1 = rotl64(v1, 13u);
    v1 ^= v0;
    v0 = rotl64(v0, 32u);
    v2 += v3;
    v3 = rotl64(v3, 16u);
    v3 ^= v2;
    v0 += v3;
    v3 = rotl64(v3, 21u);
    v3 ^= v0;
    v2 += v1;
    v1 = rotl64(v1, 17u);
    v1 ^= v2;
    v2 = rotl64(v2, 32u);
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
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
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
        sipround(v0, v1, v2, v3);
        sipround(v0, v1, v2, v3);
        v0 ^= m;
    }

    uint64_t last = static_cast<uint64_t>(total_len & 0xFFu) << 56u;
    const size_t tail_base = full_blocks << 3u;
    const size_t rem = total_len & 7u;
    for (size_t j = 0u; j < rem; ++j) {
        last |= static_cast<uint64_t>(byte_at(tail_base + j)) << (8u * j);
    }
    v3 ^= last;
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    v0 ^= last;

    v2 ^= 0xFFULL;
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    return v0 ^ v1 ^ v2 ^ v3;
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
        uint64_t v0 = b0, v1 = b1, v2 = b2, v3 = b3;
        if (w < 256u) {
            const uint64_t last = (13ULL << 56u) |
                                  (static_cast<uint64_t>(w) << 32u) |
                                  static_cast<uint64_t>(frame_id);
            v3 ^= last;
            sipround(v0, v1, v2, v3);
            sipround(v0, v1, v2, v3);
            v0 ^= last;
        } else {
            const uint64_t m1 = (static_cast<uint64_t>(static_cast<uint32_t>(w)) << 32u) |
                                static_cast<uint64_t>(frame_id);
            v3 ^= m1;
            sipround(v0, v1, v2, v3);
            sipround(v0, v1, v2, v3);
            v0 ^= m1;
            const uint64_t last = 16ULL << 56u;
            v3 ^= last;
            sipround(v0, v1, v2, v3);
            sipround(v0, v1, v2, v3);
            v0 ^= last;
        }
        v2 ^= 0xFFULL;
        sipround(v0, v1, v2, v3);
        sipround(v0, v1, v2, v3);
        sipround(v0, v1, v2, v3);
        sipround(v0, v1, v2, v3);
        const uint64_t stream_w = v0 ^ v1 ^ v2 ^ v3;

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
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
    uint64_t v3 = 0x7465646279746573ULL ^ k1;

    static constexpr uint64_t kPfx0 = 0x000004104D344741ULL;
    v3 ^= kPfx0;
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    v0 ^= kPfx0;

    const uint64_t pfx1 =
        static_cast<uint64_t>((n_bits >> 16u) & 0xFFu) |
        (static_cast<uint64_t>((k_bits >> 16u) & 0xFFu) << 8u) |
        (static_cast<uint64_t>(n_bits & 0xFFFFu) << 16u) |
        (static_cast<uint64_t>(k_bits & 0xFFu) << 32u) |
        (static_cast<uint64_t>((k_bits >> 8u) & 0xFFu) << 56u);
    v3 ^= pfx1;
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    v0 ^= pfx1;

    const size_t total_len = 20u + p_bytes;
    size_t pos = 0u;
    uint32_t carry = frame_id;
    while (pos + 4u <= p_bytes) {
        const uint32_t next32 = load_le32(payload_bytes + pos);
        const uint64_t m = static_cast<uint64_t>(carry) | (static_cast<uint64_t>(next32) << 32u);
        v3 ^= m;
        sipround(v0, v1, v2, v3);
        sipround(v0, v1, v2, v3);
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
            sipround(v0, v1, v2, v3);
            sipround(v0, v1, v2, v3);
            v0 ^= last;
            v2 ^= 0xFFULL;
            sipround(v0, v1, v2, v3);
            sipround(v0, v1, v2, v3);
            sipround(v0, v1, v2, v3);
            sipround(v0, v1, v2, v3);
            return (v0 ^ v1 ^ v2 ^ v3) & 0xFFFFFFFFFFULL;
        }
    }
    uint64_t last = (static_cast<uint64_t>(total_len & 0xFFu) << 56u) | static_cast<uint64_t>(carry);
    for (size_t j = 0u; pos + j < p_bytes; ++j) {
        last |= static_cast<uint64_t>(payload_bytes[pos + j]) << (32u + 8u * j);
    }
    v3 ^= last;
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    v0 ^= last;
    v2 ^= 0xFFULL;
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    sipround(v0, v1, v2, v3);
    return (v0 ^ v1 ^ v2 ^ v3) & 0xFFFFFFFFFFULL;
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
    compute_multi_sb_stage_caps(eff_opts.effort, verify_cap, uf_cap, fast_cap, bal_cap, deep_cap);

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

struct SubChaseMove {
    int32_t cost;
    uint8_t n_flips;
    uint8_t slot[3];
    uint8_t alt_idx[3];
};

struct MultiSbWeakPool {
    int      n_weak = 0;
    uint16_t weak_sb[8] = {};
    uint8_t  weak_nalts[8] = {};
    int32_t  weak_delta[8][3] = {};
    int32_t  sb_margin[64] = {};
};

struct CandFingerprint128 {
    uint64_t h0; // 64-bit FNV-1a
    uint64_t h1; // secondary 64-bit polynomial mix
};

static inline CandFingerprint128 hash_cand_bytes_128(const uint8_t *buf, size_t n) noexcept {
    uint64_t h0 = 14695981039346656037ULL;
    uint64_t h1 = 0x9E3779B97F4A7C15ULL ^ static_cast<uint64_t>(n);
    for (size_t i = 0u; i < n; ++i) {
        const uint64_t b = static_cast<uint64_t>(buf[i]);
        h0 = (h0 ^ b) * 1099511628211ULL;
        h1 = rotl64(h1, 7u) ^ (b * 0xBF58476D1CE4E5B9ULL);
    }
    return CandFingerprint128{h0, h1};
}

__attribute__((noinline)) static bool solve_one_subblock_helper(
    const fec::wire_rc2::PartitionGeometry &geom,
    uint32_t sb,
    bobcat_effort_t stage_eff,
    bool low_ram,
    bool live,
    bool greedy_only,
    bool single_best_only,
    const int8_t *llr_q4,
    const uint8_t *hard_cw,
    const bobcat_decode_opts_t &eff_opts,
    const FecKernelTable *kt,
    uint8_t *solver_raw,
    size_t solver_bytes,
    uint8_t *cand_msg,
    uint64_t (*alt_pool)[16],
    int max_weak_slots,
    int max_alts_per_slot,
    MultiSbWeakPool &wp) noexcept {
    alignas(64) int8_t sub_rx[1024];
    uint64_t sub_mask[16];
    uint64_t sub_bits[16];

    const uint32_t ni = geom.block_n_len(sb);
    const uint32_t ki = geom.block_k_len(sb);
    const uint32_t noff = geom.block_n_offset(sb);
    const uint32_t koff = geom.block_k_offset(sb);

    for (uint32_t j = 0u; j < ni; ++j) {
        const uint32_t phys = geom.phys_wire_pos(noff + j);
        sub_rx[j] = sample_channel_llr(llr_q4, hard_cw, phys);
    }

    const uint64_t *pmask = nullptr;
    const uint64_t *pbits = nullptr;
    if (eff_opts.known_mask != nullptr && ki > 0u) {
        fec::wire_rc2::load_subblock_u64(eff_opts.known_mask, koff, ki, sub_mask);
        fec::wire_rc2::load_subblock_u64(eff_opts.known_bits, koff, ki, sub_bits);
        pmask = sub_mask;
        pbits = sub_bits;
    }

    SingleBlockDecodeReq sreq{};
    sreq.n = static_cast<int>(ni);
    sreq.k = static_cast<int>(ki);
    sreq.llr_q4 = sub_rx;
    sreq.effort = greedy_only ? BOBCAT_EFFORT_ULTRA_FAST : stage_eff;
    sreq.low_ram_32k = low_ram;
    sreq.allow_unverified = true;
    sreq.max_verify_calls = greedy_only
                                ? (single_best_only ? 1u : 2u)
                                : ((live && !single_best_only) ? 4u : 1u);
    sreq.verify_cb = nullptr;
    sreq.verify_ctx = nullptr;
    sreq.known_mask = pmask;
    sreq.known_bits = pbits;
    sreq.scratch = solver_raw;
    sreq.scratch_bytes = solver_bytes;
    sreq.capture_alts = live && !greedy_only && !single_best_only;
    sreq.greedy_only = greedy_only;
    sreq.allow_greedy_fano = greedy_only && !single_best_only;

    SingleBlockDecodeOut sout{};
    kt->decode_single_block(sreq, sout);
    if (sout.status != BlockSolveStatus::kUnverifiedBest &&
        sout.status != BlockSolveStatus::kVerified) {
        return false;
    }
    fec::wire_rc2::store_subblock_u64(sout.u_best, koff, ki, cand_msg);
    if (greedy_only || single_best_only) return true;
    wp.sb_margin[sb] = sout.margin;

    if (!live || sout.n_alts == 0u) return true;

    for (int s = 0; s < wp.n_weak; ++s) {
        if (wp.weak_sb[s] == sb) {
            for (int t = s; t + 1 < wp.n_weak; ++t) {
                wp.weak_sb[t] = wp.weak_sb[t + 1];
                wp.weak_nalts[t] = wp.weak_nalts[t + 1];
                for (int a = 0; a < max_alts_per_slot; ++a) {
                    wp.weak_delta[t][a] = wp.weak_delta[t + 1][a];
                    memcpy(alt_pool[t * max_alts_per_slot + a],
                           alt_pool[(t + 1) * max_alts_per_slot + a],
                           128u);
                }
            }
            --wp.n_weak;
            break;
        }
    }
    const int32_t m = sout.margin;
    int pos = wp.n_weak;
    if (wp.n_weak < max_weak_slots) {
        ++wp.n_weak;
    } else if (m >= wp.weak_delta[max_weak_slots - 1][0]) {
        return true;
    } else {
        pos = max_weak_slots - 1;
    }
    while (pos > 0 && m < wp.weak_delta[pos - 1][0]) {
        wp.weak_sb[pos] = wp.weak_sb[pos - 1];
        wp.weak_nalts[pos] = wp.weak_nalts[pos - 1];
        for (int a = 0; a < max_alts_per_slot; ++a) {
            wp.weak_delta[pos][a] = wp.weak_delta[pos - 1][a];
            memcpy(alt_pool[pos * max_alts_per_slot + a],
                   alt_pool[(pos - 1) * max_alts_per_slot + a],
                   128u);
        }
        --pos;
    }
    wp.weak_sb[pos] = static_cast<uint16_t>(sb);
    const uint8_t keep = (sout.n_alts < uint8_t(max_alts_per_slot))
                             ? sout.n_alts
                             : static_cast<uint8_t>(max_alts_per_slot);
    wp.weak_nalts[pos] = keep;
    for (uint8_t a = 0u; a < keep; ++a) {
        wp.weak_delta[pos][a] = sout.alt_delta[a];
        uint64_t *dst_xor = alt_pool[pos * max_alts_per_slot + a];
        for (int w = 0; w < 16; ++w) {
            dst_xor[w] = sout.u_best[w] ^ sout.u_alt[a][w];
        }
    }
    return true;
}

__attribute__((noinline)) static bool try_multi_subblock_chase(
    const fec::wire_rc2::PartitionGeometry &geom,
    size_t k_bytes,
    uint32_t stage_cap,
    const bobcat_decode_opts_t &eff_opts,
    uint8_t *cand_msg,
    const uint64_t (*alt_pool)[16],
    int max_alts_per_slot,
    const MultiSbWeakPool &wp,
    CandFingerprint128 *seen_fps,
    int &n_seen_fps,
    bobcat_diag_t &diag) noexcept {
    auto check_and_record_seen = [&]() noexcept -> bool {
        const CandFingerprint128 fp = hash_cand_bytes_128(cand_msg, k_bytes);
        for (int i = 0; i < n_seen_fps; ++i) {
            if (seen_fps[i].h0 == fp.h0 && seen_fps[i].h1 == fp.h1) {
                return true;
            }
        }
        if (n_seen_fps < 128) {
            seen_fps[n_seen_fps++] = fp;
        }
        return false;
    };

    cand_msg[k_bytes - 1u] &= tail_byte_mask(geom.k_bits);
    if (diag.verify_calls < stage_cap && !check_and_record_seen()) {
        ++diag.verify_calls;
        if (eff_opts.verify_cb(cand_msg, geom.k_bits, eff_opts.verify_ctx)) {
            return true;
        }
    }
    if (diag.verify_calls >= stage_cap || wp.n_weak == 0) return false;

    SubChaseMove moves[96];
    int n_moves = 0;
    auto push_move = [&](const SubChaseMove &mv) noexcept {
        int pos = n_moves;
        if (n_moves < 96) ++n_moves;
        else if (mv.cost >= moves[95].cost) return;
        else pos = 95;
        while (pos > 0 && mv.cost < moves[pos - 1].cost) {
            moves[pos] = moves[pos - 1];
            --pos;
        }
        moves[pos] = mv;
    };

    for (int s0 = 0; s0 < wp.n_weak; ++s0) {
        for (uint8_t a0 = 0u; a0 < wp.weak_nalts[s0]; ++a0) {
            SubChaseMove mv{};
            mv.cost = wp.weak_delta[s0][a0];
            mv.n_flips = 1u;
            mv.slot[0] = static_cast<uint8_t>(s0);
            mv.alt_idx[0] = a0;
            push_move(mv);
        }
    }
    for (int s0 = 0; s0 < wp.n_weak; ++s0) {
        for (int s1 = s0 + 1; s1 < wp.n_weak; ++s1) {
            for (uint8_t a0 = 0u; a0 < wp.weak_nalts[s0]; ++a0) {
                for (uint8_t a1 = 0u; a1 < wp.weak_nalts[s1]; ++a1) {
                    SubChaseMove mv{};
                    mv.cost = wp.weak_delta[s0][a0] + wp.weak_delta[s1][a1];
                    mv.n_flips = 2u;
                    mv.slot[0] = static_cast<uint8_t>(s0);
                    mv.alt_idx[0] = a0;
                    mv.slot[1] = static_cast<uint8_t>(s1);
                    mv.alt_idx[1] = a1;
                    push_move(mv);
                }
            }
        }
    }
    const int trip_lim = (wp.n_weak < 6) ? wp.n_weak : 6;
    for (int s0 = 0; s0 < trip_lim; ++s0) {
        for (int s1 = s0 + 1; s1 < trip_lim; ++s1) {
            for (int s2 = s1 + 1; s2 < trip_lim; ++s2) {
                SubChaseMove mv{};
                mv.cost = wp.weak_delta[s0][0] + wp.weak_delta[s1][0] + wp.weak_delta[s2][0];
                mv.n_flips = 3u;
                mv.slot[0] = static_cast<uint8_t>(s0);
                mv.slot[1] = static_cast<uint8_t>(s1);
                mv.slot[2] = static_cast<uint8_t>(s2);
                push_move(mv);
            }
        }
    }

    for (int mi = 0; mi < n_moves && diag.verify_calls < stage_cap; ++mi) {
        const SubChaseMove &mv = moves[mi];
        for (uint8_t f = 0u; f < mv.n_flips; ++f) {
            const uint32_t sb = wp.weak_sb[mv.slot[f]];
            const uint64_t *ux = alt_pool[int(mv.slot[f]) * max_alts_per_slot + int(mv.alt_idx[f])];
            xor_subblock_u64_into_bytes(ux, geom.block_k_offset(sb), geom.block_k_len(sb), cand_msg);
        }
        cand_msg[k_bytes - 1u] &= tail_byte_mask(geom.k_bits);
        bool accepted = false;
        if (!check_and_record_seen()) {
            ++diag.verify_calls;
            accepted = eff_opts.verify_cb(cand_msg, geom.k_bits, eff_opts.verify_ctx);
        }
        if (accepted) {
            return true;
        }
        for (uint8_t f = 0u; f < mv.n_flips; ++f) {
            const uint32_t sb = wp.weak_sb[mv.slot[f]];
            const uint64_t *ux = alt_pool[int(mv.slot[f]) * max_alts_per_slot + int(mv.alt_idx[f])];
            xor_subblock_u64_into_bytes(ux, geom.block_k_offset(sb), geom.block_k_len(sb), cand_msg);
        }
    }
    return false;
}

/* Multi-sub-block (`S in [2, 64]`, `1,025 <= n_bits <= 65,536`) interleaved decode + lowest-margin Chase */
__attribute__((noinline)) static bobcat_status_t decode_multi_subblocks(
    const fec::wire_rc2::PartitionGeometry &geom,
    const int8_t *llr_q4,
    const uint8_t *hard_cw,
    const bobcat_decode_opts_t &eff_opts,
    uint32_t verify_cap,
    const FecKernelTable *kt,
    void *scratch,
    uint8_t *msg_out,
    bobcat_diag_t &diag) noexcept {
    const bool low_ram = (eff_opts.flags & BOBCAT_FLAG_LOW_RAM_32K) != 0u;
    const bool greedy_flag = (eff_opts.flags & BOBCAT_FLAG_GREEDY_ONLY) != 0u;
    const bool use_l1_layout = low_ram || greedy_flag;
    const bool live = (eff_opts.verify_cb != nullptr);
    const size_t k_bytes = bobcat_packed_bytes(geom.k_bits);

    // Bounded constant-workspace layout (verified <= 32,768 B in L1 and <= 524,288 B in L2):
    //   L1 (32,768 B): [0..23,807] solver (23,808 B) | [23,808..31,999] cand_msg (8,192 B) | [32,000..32,767] 6x128B XOR alts
    //   L2 (524,288 B): [0..521,215] solver (521,216 B >= C1WorkspaceT) | [521,216..524,287] 8x3x128B XOR alts; cand_msg on stack
    uint8_t cand_msg_l2[8192];
    auto *raw = static_cast<uint8_t *>(scratch);
    const size_t solver_bytes = use_l1_layout ? 23808u : 521216u;
    uint8_t *cand_msg = use_l1_layout ? (raw + solver_bytes) : cand_msg_l2;
    auto *alt_pool = reinterpret_cast<uint64_t (*)[16]>(
        use_l1_layout ? (raw + solver_bytes + 8192u) : (raw + solver_bytes));
    const int max_weak_slots = use_l1_layout ? 6 : 8;
    const int max_alts_per_slot = use_l1_layout ? 1 : 3;

    memset(cand_msg, 0, k_bytes);

    MultiSbWeakPool wp{};
    for (uint32_t sb = 0u; sb < geom.subblocks; ++sb) wp.sb_margin[sb] = 32767;

    if (greedy_flag) {
        for (uint32_t sb = 0u; sb < geom.subblocks; ++sb) {
            if (!solve_one_subblock_helper(
                    geom, sb, BOBCAT_EFFORT_ULTRA_FAST, true /* low_ram */, live,
                    true /* greedy_only */, true /* strict_only: 0 Fano! */,
                    llr_q4, hard_cw, eff_opts, kt,
                    raw, solver_bytes, cand_msg, alt_pool, max_weak_slots, max_alts_per_slot, wp)) {
                return live ? BOBCAT_ERR_REJECTED_UNVERIFIED : BOBCAT_ERR_UNCORRECTABLE;
            }
        }
        cand_msg[k_bytes - 1u] &= tail_byte_mask(geom.k_bits);
        if (!live) {
            diag.effort_used = BOBCAT_EFFORT_ULTRA_FAST;
            diag.flags_out |= BOBCAT_DIAG_FLAG_UNVERIFIED_BEST;
            memcpy(msg_out, cand_msg, k_bytes);
            return BOBCAT_OK;
        }
        if (diag.verify_calls >= verify_cap) {
            diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
            return BOBCAT_ERR_BUDGET_EXHAUSTED;
        }
        ++diag.verify_calls;
        if (eff_opts.verify_cb(cand_msg, geom.k_bits, eff_opts.verify_ctx)) {
            diag.effort_used = BOBCAT_EFFORT_ULTRA_FAST;
            diag.subblocks_verified = geom.subblocks;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
            memcpy(msg_out, cand_msg, k_bytes);
            return BOBCAT_OK;
        }
        if (diag.verify_calls >= verify_cap) {
            diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
            return BOBCAT_ERR_BUDGET_EXHAUSTED;
        }
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    auto solve_one_sb = [&](uint32_t sb, bobcat_effort_t stage_eff) noexcept -> bool {
        return solve_one_subblock_helper(
            geom, sb, stage_eff, low_ram, live, false /* greedy_only */, false /* single_best_only */,
            llr_q4, hard_cw, eff_opts, kt,
            raw, solver_bytes, cand_msg, alt_pool, max_weak_slots, max_alts_per_slot, wp);
    };

    CandFingerprint128 seen_fps[128];
    int n_seen_fps = 0;

    auto try_chase_up_to = [&](uint32_t stage_cap) noexcept -> bool {
        return try_multi_subblock_chase(
            geom, k_bytes, stage_cap, eff_opts, cand_msg, alt_pool, max_alts_per_slot, wp,
            seen_fps, n_seen_fps, diag);
    };

    if (!live) {
        diag.effort_used = eff_opts.effort;
        for (uint32_t sb = 0u; sb < geom.subblocks; ++sb) {
            if (!solve_one_sb(sb, eff_opts.effort)) {
                return BOBCAT_ERR_UNCORRECTABLE;
            }
        }
        cand_msg[k_bytes - 1u] &= tail_byte_mask(geom.k_bits);
        diag.flags_out |= BOBCAT_DIAG_FLAG_UNVERIFIED_BEST;
        memcpy(msg_out, cand_msg, k_bytes);
        return BOBCAT_OK;
    }

    // 1-Pass Clean-Frame Pre-Check across all `S` sub-blocks (`~4 us * S`, bails immediately on 2nd
    // non-coherent sub-block, rescuing at most 1 non-greedy sub-block when `S >= 4` so even `65536/32768`
    // p95/p99 stays ~350-400 us; records `skip_fp` on rejection for `0` duplicate verify calls!).
    if (diag.verify_calls < verify_cap) {
        const uint32_t max_rescues = (!low_ram && geom.subblocks >= 4u && verify_cap >= 2u) ? 1u : 0u;
        const bool allow_greedy_fano = (verify_cap >= 2u);
        uint32_t n_fail = 0u;
        uint32_t failed_sb = 0u;
        for (uint32_t sb = 0u; sb < geom.subblocks; ++sb) {
            if (!solve_one_subblock_helper(
                    geom, sb, BOBCAT_EFFORT_ULTRA_FAST, low_ram, live,
                    true /* greedy_only */, !allow_greedy_fano /* single_best_only: carries strict_only flag */,
                    llr_q4, hard_cw, eff_opts, kt,
                    raw, solver_bytes, cand_msg, alt_pool, max_weak_slots, max_alts_per_slot, wp)) {
                failed_sb = sb;
                ++n_fail;
                if (n_fail > max_rescues) {
                    break;
                }
            }
        }
        bool greedy_all_ok = (n_fail == 0u);
        if (n_fail == 1u && n_fail <= max_rescues) {
            greedy_all_ok = solve_one_subblock_helper(
                geom, failed_sb, BOBCAT_EFFORT_ULTRA_FAST, low_ram, live,
                false /* greedy_only */, true /* single_best_only */,
                llr_q4, hard_cw, eff_opts, kt,
                raw, solver_bytes, cand_msg, alt_pool, max_weak_slots, max_alts_per_slot, wp);
        }
        if (greedy_all_ok) {
            cand_msg[k_bytes - 1u] &= tail_byte_mask(geom.k_bits);
            ++diag.verify_calls;
            if (eff_opts.verify_cb(cand_msg, geom.k_bits, eff_opts.verify_ctx)) {
                diag.effort_used = BOBCAT_EFFORT_ULTRA_FAST;
                diag.subblocks_verified = geom.subblocks;
                diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
                memcpy(msg_out, cand_msg, k_bytes);
                return BOBCAT_OK;
            }
            if (diag.verify_calls >= verify_cap) {
                diag.effort_used = eff_opts.effort;
                diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
                return BOBCAT_ERR_BUDGET_EXHAUSTED;
            }
            seen_fps[n_seen_fps++] = hash_cand_bytes_128(cand_msg, k_bytes);
        }
        memset(cand_msg, 0, k_bytes);
    }

    uint32_t ufast_cap = 0u, fast_cap = 0u, bal_cap = 0u, deep_cap = 0u;
    compute_multi_sb_stage_caps(eff_opts.effort, verify_cap, ufast_cap, fast_cap, bal_cap, deep_cap);
    if (eff_opts.effort == BOBCAT_EFFORT_DEEP && geom.subblocks >= 4u && verify_cap > 24u) {
        // Reserve 16 whole-frame checks (>= 8) for DEEP while giving BALANCED Chase enough headroom
        // before DEEP overwrites `wp` across multi-subblock frames (`S >= 4`).
        const uint32_t want_bal = (verify_cap <= 64u) ? (verify_cap - 16u) : 48u;
        if (want_bal > bal_cap) bal_cap = want_bal;
    }

    const bobcat_effort_t init_eff =
        (ufast_cap > 0u) ? BOBCAT_EFFORT_ULTRA_FAST
                         : ((fast_cap > 0u) ? BOBCAT_EFFORT_FAST
                                            : ((bal_cap > 0u) ? BOBCAT_EFFORT_BALANCED : eff_opts.effort));
    bobcat_effort_t stage_used = init_eff;
    bobcat_effort_t sb_eff[64];
    for (uint32_t sb = 0u; sb < geom.subblocks; ++sb) {
        bobcat_effort_t cur_e = init_eff;
        bool ok = solve_one_sb(sb, cur_e);
        if (!ok && cur_e == BOBCAT_EFFORT_ULTRA_FAST && eff_opts.effort == BOBCAT_EFFORT_FAST) {
            cur_e = BOBCAT_EFFORT_FAST;
            ok = solve_one_sb(sb, cur_e);
        }
        if (!ok && static_cast<int>(cur_e) < static_cast<int>(BOBCAT_EFFORT_BALANCED) &&
            static_cast<int>(eff_opts.effort) >= static_cast<int>(BOBCAT_EFFORT_BALANCED)) {
            cur_e = BOBCAT_EFFORT_BALANCED;
            ok = solve_one_sb(sb, cur_e);
        }
        if (!ok && cur_e != BOBCAT_EFFORT_DEEP && eff_opts.effort == BOBCAT_EFFORT_DEEP) {
            cur_e = BOBCAT_EFFORT_DEEP;
            ok = solve_one_sb(sb, cur_e);
        }
        if (!ok) {
            diag.effort_used = eff_opts.effort;
            return BOBCAT_ERR_REJECTED_UNVERIFIED;
        }
        sb_eff[sb] = cur_e;
        if (static_cast<int>(cur_e) > static_cast<int>(stage_used)) {
            stage_used = cur_e;
        }
    }
    const uint32_t init_cap =
        (init_eff == BOBCAT_EFFORT_ULTRA_FAST)
            ? ufast_cap
            : ((init_eff == BOBCAT_EFFORT_FAST)
                   ? fast_cap
                   : ((init_eff == BOBCAT_EFFORT_BALANCED) ? bal_cap : verify_cap));
    if (try_chase_up_to(init_cap)) {
        diag.effort_used = stage_used;
        diag.subblocks_verified = geom.subblocks;
        diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
        memcpy(msg_out, cand_msg, k_bytes);
        return BOBCAT_OK;
    }

    auto escalate_weakest = [&](bobcat_effort_t next_eff) noexcept {
        uint32_t order[64];
        for (uint32_t sb = 0u; sb < geom.subblocks; ++sb) order[sb] = sb;
        for (uint32_t i = 1u; i < geom.subblocks; ++i) {
            const uint32_t cur = order[i];
            const int32_t m_cur = wp.sb_margin[cur];
            uint32_t j = i;
            while (j > 0u && wp.sb_margin[order[j - 1u]] > m_cur) {
                order[j] = order[j - 1u];
                --j;
            }
            order[j] = cur;
        }
        const uint32_t lim = (!low_ram && next_eff == BOBCAT_EFFORT_DEEP && geom.subblocks <= 16u)
                                 ? geom.subblocks
                                 : ((geom.subblocks < uint32_t(max_weak_slots))
                                        ? geom.subblocks
                                        : static_cast<uint32_t>(max_weak_slots));
        for (uint32_t i = 0u; i < lim; ++i) {
            const uint32_t sb = order[i];
            if (static_cast<int>(sb_eff[sb]) < static_cast<int>(next_eff)) {
                if (solve_one_sb(sb, next_eff)) {
                    sb_eff[sb] = next_eff;
                }
            }
        }
    };

    if (fast_cap > diag.verify_calls && static_cast<int>(init_eff) < static_cast<int>(BOBCAT_EFFORT_FAST)) {
        if (static_cast<int>(stage_used) < static_cast<int>(BOBCAT_EFFORT_FAST)) {
            stage_used = BOBCAT_EFFORT_FAST;
        }
        escalate_weakest(BOBCAT_EFFORT_FAST);
        if (try_chase_up_to(fast_cap)) {
            diag.effort_used = stage_used;
            diag.subblocks_verified = geom.subblocks;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
            memcpy(msg_out, cand_msg, k_bytes);
            return BOBCAT_OK;
        }
    }
    if (bal_cap > diag.verify_calls && static_cast<int>(init_eff) < static_cast<int>(BOBCAT_EFFORT_BALANCED)) {
        if (static_cast<int>(stage_used) < static_cast<int>(BOBCAT_EFFORT_BALANCED)) {
            stage_used = BOBCAT_EFFORT_BALANCED;
        }
        escalate_weakest(BOBCAT_EFFORT_BALANCED);
        if (try_chase_up_to(bal_cap)) {
            diag.effort_used = stage_used;
            diag.subblocks_verified = geom.subblocks;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
            memcpy(msg_out, cand_msg, k_bytes);
            return BOBCAT_OK;
        }
    }
    if (deep_cap > diag.verify_calls && init_eff != BOBCAT_EFFORT_DEEP) {
        stage_used = BOBCAT_EFFORT_DEEP;
        escalate_weakest(BOBCAT_EFFORT_DEEP);
        if (try_chase_up_to(deep_cap)) {
            diag.effort_used = stage_used;
            diag.subblocks_verified = geom.subblocks;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
            memcpy(msg_out, cand_msg, k_bytes);
            return BOBCAT_OK;
        }
    }

    diag.effort_used = eff_opts.effort;

    if (diag.verify_calls >= verify_cap) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_BUDGET_HIT;
        return BOBCAT_ERR_BUDGET_EXHAUSTED;
    }
    return BOBCAT_ERR_REJECTED_UNVERIFIED;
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
    bobcat_diag_t *diag_out) noexcept {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        (llr_q4 == nullptr && hard_cw == nullptr) ||
        scratch == nullptr ||
        msg_out == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if ((reinterpret_cast<uintptr_t>(scratch) & (BOBCAT_WORKSPACE_ALIGN - 1u)) != 0u) {
        return BOBCAT_ERR_UNALIGNED_WORKSPACE;
    }

    const bobcat_decode_opts_t eff_opts =
        (opts != nullptr) ? *opts : bobcat_decode_opts_default();
    if (!effort_valid(eff_opts.effort) ||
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
    const FecKernelTable *kt = resolve_fec_kernels(eff_opts.isa, &resolved_isa);
    if (kt == nullptr) {
        return BOBCAT_ERR_UNSUPPORTED_ISA;
    }
    if constexpr (kIsSlimZtBuild) {
        if (!fec::wire_rc2::slim_zt_shape_supported(n_bits, k_bits)) {
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        }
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

    const fec::wire_rc2::PartitionGeometry geom(n_bits, k_bits);
    const uint32_t verify_cap =
        (eff_opts.max_verify_calls == 0u) ? BOBCAT_DEFAULT_VERIFY_CALLS : eff_opts.max_verify_calls;

    bobcat_diag_t diag{};
    diag.subblocks = geom.subblocks;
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
    } else if (!kIsSlimZtBuild && geom.subblocks > 1u) {
        status = decode_multi_subblocks(
            geom, llr_q4, hard_cw, eff_opts, verify_cap, kt, scratch, msg_out, diag);
    } else {
        int8_t hard_llr[1024];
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
            fec::wire_rc2::load_subblock_u64(eff_opts.known_mask, 0u, k_bits, mask_u64);
            fec::wire_rc2::load_subblock_u64(eff_opts.known_bits, 0u, k_bits, bits_u64);
            pmask = mask_u64;
            pbits = bits_u64;
        }

        SingleBlockDecodeReq sreq{};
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
        sreq.capture_alts = false;
        sreq.greedy_only = (eff_opts.flags & BOBCAT_FLAG_GREEDY_ONLY) != 0u;
        sreq.allow_greedy_fano = false;

        SingleBlockDecodeOut sout{};
        kt->decode_single_block(sreq, sout);
        diag.verify_calls = sout.verify_calls;
        diag.effort_used = sout.effort_used;

        if (sout.status == BlockSolveStatus::kVerified) {
            diag.subblocks_verified = 1u;
            diag.flags_out |= BOBCAT_DIAG_FLAG_VERIFIED;
            memset(msg_out, 0, k_bytes);
            fec::wire_rc2::store_subblock_u64(sout.u_best, 0u, k_bits, msg_out);
            msg_out[k_bytes - 1u] &= tail_byte_mask(k_bits);
            status = BOBCAT_OK;
        } else if (sout.status == BlockSolveStatus::kUnverifiedBest) {
            diag.flags_out |= BOBCAT_DIAG_FLAG_UNVERIFIED_BEST;
            memset(msg_out, 0, k_bytes);
            fec::wire_rc2::store_subblock_u64(sout.u_best, 0u, k_bits, msg_out);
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
#if !(defined(BOBCAT_SLIM_ZT) && defined(BOBCAT_HAS_FEC_WASM_SIMD128))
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
    switch (isa) {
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
    switch (status) {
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
    return n_bits >= 1u && n_bits <= BOBCAT_MAX_N_BITS && k_bits >= 1u && k_bits <= n_bits;
}

size_t bobcat_scratch_bytes(
    uint32_t n_bits,
    uint32_t k_bits,
    bobcat_effort_t effort,
    uint32_t flags) {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        !bobcat::fec_detail::effort_valid(effort) ||
        (flags & ~bobcat::fec_detail::kKnownDecodeFlags) != 0u) {
        return 0u;
    }
    if constexpr (bobcat::fec_detail::kIsSlimZtBuild) {
        if (!bobcat::fec::wire_rc2::slim_zt_shape_supported(n_bits, k_bits)) {
            return 0u;
        }
        return ((flags & BOBCAT_FLAG_GREEDY_ONLY) != 0u)
                   ? bobcat::fec_detail::kFecScratchGreedyBytes
                   : bobcat::fec_detail::kFecScratchL1Bytes;
    }
    if ((flags & BOBCAT_FLAG_GREEDY_ONLY) != 0u) {
        const bool single_block_8k =
            (n_bits <= 1024u && n_bits >= 97u) ||
            (k_bits == 1u) ||
            (k_bits == n_bits);
        return single_block_8k
                   ? bobcat::fec_detail::kFecScratchGreedyBytes
                   : bobcat::fec_detail::kFecScratchL1Bytes;
    }
    if ((flags & BOBCAT_FLAG_LOW_RAM_32K) != 0u ||
        n_bits <= 96u ||
        k_bits == 1u ||
        k_bits == n_bits) {
        return bobcat::fec_detail::kFecScratchL1Bytes;
    }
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
    if constexpr (bobcat::fec_detail::kIsSlimZtBuild) {
        if (!bobcat::fec::wire_rc2::slim_zt_shape_supported(n_bits, k_bits)) {
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        }
    }
    return bobcat::fec::wire_rc2::encode_packed_bits(n_bits, k_bits, msg_bytes, codeword_bytes)
               ? BOBCAT_OK
               : BOBCAT_ERR_INVALID_ARG;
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

    auto unwhitened_byte = [&](size_t byte_idx) noexcept -> uint8_t {
        const size_t w = byte_idx >> 3u;
        bobcat::fec_detail::store_le32(whdr + 12u, static_cast<uint32_t>(w));
        const size_t hdr_len = (w < 256u) ? 13u : 16u;
        const uint64_t sw = bobcat::fec_detail::siphash24_two_part(
            whiten_key, whdr, hdr_len, nullptr, 0u);
        const uint8_t wb = static_cast<uint8_t>((sw >> (8u * (byte_idx & 7u))) & 0xFFu);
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
    uint64_t v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0;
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
        bobcat::fec_detail::sipround(v0, v1, v2, v3);
        bobcat::fec_detail::sipround(v0, v1, v2, v3);
        v0 ^= m;
    }
    uint64_t last = static_cast<uint64_t>(total_len & 0xFFu) << 56u;
    const size_t tail_base = full_blocks << 3u;
    for (size_t j = 0u; j < (total_len & 7u); ++j) {
        last |= static_cast<uint64_t>(msg_byte(tail_base + j)) << (8u * j);
    }
    v3 ^= last;
    bobcat::fec_detail::sipround(v0, v1, v2, v3);
    bobcat::fec_detail::sipround(v0, v1, v2, v3);
    v0 ^= last;
    v2 ^= 0xFFULL;
    bobcat::fec_detail::sipround(v0, v1, v2, v3);
    bobcat::fec_detail::sipround(v0, v1, v2, v3);
    bobcat::fec_detail::sipround(v0, v1, v2, v3);
    bobcat::fec_detail::sipround(v0, v1, v2, v3);
    const uint64_t calc_tag = (v0 ^ v1 ^ v2 ^ v3) & 0xFFFFFFFFFFULL;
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
