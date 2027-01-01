/*
 * Bobcat (BOBCAT_2.0) — Public C99 Arbitrary-(n_bits, k_bits) Bit-FEC & Layer-2 API
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__wasm__) && defined(BOBCAT_HAS_FEC_WASM_SIMD128) && !defined(BOBCAT_HAS_FEC_SCALAR) && !defined(BOBCAT_WASM_ONLY)
#define BOBCAT_WASM_ONLY 1
#endif
#include "internal.hpp"
#include "detail/fec_platform.hpp"
#if !defined(BOBCAT_MAX_BLOCK) || BOBCAT_MAX_BLOCK > 2048
#include "detail/fec_high_rate_tables.inl"
#endif

#if BOBCAT_MAX_BLOCK > 640
namespace bobcat::fec_detail::graphs::variable {
#include "detail/fec_rate_graphs.inl"
} // namespace bobcat::fec_detail::graphs::variable
#endif
#include "detail/fec_v2_short_wire.inl"
#include "detail/fec_encoder.inl"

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
    return pa < pb ? pb - pa < a_bytes : pa - pb < b_bytes;
}

// Equal-width channel operations can consume a source in place. A
// shifted output would overwrite samples that a later lane still needs.
static inline bool shifted_q4(const int8_t *out, const int8_t *input, size_t count) noexcept {
    return out != input && ranges_overlap(out, count, input, count);
}

static inline bool glare_overlap(const int8_t *out, const int16_t *raw,
                                 const uint8_t *sat, size_t count) noexcept {
    const size_t mask_bytes = (count >> 3u) + ((count & 7u) != 0u);
    return ranges_overlap(out, count, raw, count * sizeof(*raw)) ||
           ranges_overlap(out, count, sat, mask_bytes);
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


// Boundary codes can accumulate at the original precision. There is no
// need to discard the low bits of a repetition sum or an identity tie.
static inline int sample_channel_llr(const FrameInput &input, uint32_t i) noexcept {
    if (input.soft)
        return bounded_max(-127, int(input.soft[i]));
    if (input.q8)
        return bounded_max(-32767, int(input.q8[i]));
    return get_bit_lsb(input.hard, i) ? -32 : 32;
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

#if BOBCAT_MAX_BLOCK > 1024
static inline void store_le32(uint8_t *p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8u) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16u) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24u) & 0xFFu);
}

#endif
static inline uint32_t load_le32(const uint8_t *p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

#if defined(BOBCAT_WASM_ONLY)
__attribute__((noinline))
#endif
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

#if BOBCAT_MAX_BLOCK > 1024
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

#endif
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
        if (BOBCAT_MAX_BLOCK <= 16384 || w < 256u) {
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
    const FrameInput &input,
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
    const bool greedy_flag = (eff_opts.flags & BOBCAT_FLAG_GREEDY_ONLY) != 0u;

    for (uint32_t i = 0u; i < n_bits; ++i) {
        const bool pinned = (eff_opts.known_mask != nullptr) && (get_bit_lsb(eff_opts.known_mask, i) != 0u);
        if (pinned) {
            const auto bit = get_bit_lsb(eff_opts.known_bits, i);
            if (greedy_flag) {
                const int v = sample_channel_llr(input, i);
                if (v == 0 || (v < 0 ? 1u : 0u) != bit)
                    return eff_opts.verify_cb ? BOBCAT_ERR_REJECTED_UNVERIFIED : BOBCAT_ERR_UNCORRECTABLE;
            }
            set_bit_lsb(cand, i, bit);
            continue;
        }
        const int32_t v = static_cast<int32_t>(sample_channel_llr(input, i));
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
    const FrameInput &input,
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
                const int v = sample_channel_llr(input, i);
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
            const int v = sample_channel_llr(input, i);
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

static bobcat_status_t decode_common_entry(
    uint32_t n_bits,
    uint32_t k_bits,
    const FrameInput &input,
    const bobcat_decode_opts_t *opts,
    void *scratch,
    size_t scratch_bytes,
    uint8_t *msg_out,
    bobcat_diag_t *diag_out, const uint8_t *plan=nullptr) noexcept {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        (!input.soft && !input.q8 && !input.hard) ||
        (input.q8 && reinterpret_cast<uintptr_t>(input.q8) % alignof(int16_t)) ||
        input.llr_frac_bits < 4 || input.llr_frac_bits > 10 ||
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
    const size_t ch_bytes = input.q8 ? sizeof(int16_t) * n_bits :
                            input.soft ? n_bits : bobcat_packed_bytes(n_bits);
    const void *ch_ptr = input.q8 ? static_cast<const void *>(input.q8) :
                         input.soft ? static_cast<const void *>(input.soft) : input.hard;
    if (ranges_overlap(scratch, req_scratch, msg_out, k_bytes) ||
        ranges_overlap(scratch, req_scratch, ch_ptr, ch_bytes) ||
        ranges_overlap(scratch, req_scratch, eff_opts.known_mask, k_bytes) ||
        ranges_overlap(scratch, req_scratch, eff_opts.known_bits, k_bytes) ||
        ranges_overlap(scratch, req_scratch, diag_out, sizeof(bobcat_diag_t)) ||
        ranges_overlap(msg_out, k_bytes, ch_ptr, ch_bytes) ||
        ranges_overlap(msg_out, k_bytes, eff_opts.known_mask, k_bytes) ||
        ranges_overlap(msg_out, k_bytes, eff_opts.known_bits, k_bytes) ||
        ranges_overlap(msg_out, k_bytes, diag_out, sizeof(bobcat_diag_t)) ||
        ranges_overlap(diag_out, sizeof(bobcat_diag_t), ch_ptr, ch_bytes) ||
        ranges_overlap(diag_out, sizeof(bobcat_diag_t), eff_opts.known_mask, k_bytes) ||
        ranges_overlap(diag_out, sizeof(bobcat_diag_t), eff_opts.known_bits, k_bytes) ||
        ranges_overlap(diag_out, sizeof(bobcat_diag_t), opts, sizeof(eff_opts)) ||
        ranges_overlap(scratch, req_scratch, opts, sizeof(eff_opts)) ||
        ranges_overlap(msg_out, k_bytes, opts, sizeof(eff_opts))) {
        return BOBCAT_ERR_OVERLAP;
    }

    const uint32_t verify_cap = eff_opts.max_verify_calls
        ? eff_opts.max_verify_calls : BOBCAT_DEFAULT_VERIFY_CALLS;

    bobcat_diag_t diag{};
    diag.subblocks = 1;
    diag.effort_used = eff_opts.effort;
    diag.isa_used = resolved_isa;
    if ((eff_opts.flags & BOBCAT_FLAG_LOW_RAM_32K) != 0u) {
        diag.flags_out |= BOBCAT_DIAG_FLAG_LOW_RAM_32K;
    }

    const auto engine = v2::classify(n_bits, k_bits);
    bobcat_status_t status;
    if (engine == Engine::Identity)
        status = decode_identity_all_n(n_bits, input, eff_opts, verify_cap, scratch, msg_out, diag);
    else if (engine == Engine::Repetition)
        status = decode_repetition1_all_n(n_bits, input, eff_opts, verify_cap, msg_out, diag);
    else
        status = kt->decode_frame(n_bits, k_bits, engine, input, eff_opts,
                                  static_cast<uint8_t *>(scratch), msg_out, diag, plan);

    if (diag_out != nullptr) {
        *diag_out = diag;
    }
    return status;
}

static bobcat_status_t decode_plan_entry(const void *storage, const FrameInput &input,
    const bobcat_decode_opts_t *opts, void *scratch, size_t size, uint8_t *out, bobcat_diag_t *diag) noexcept {
    PlanHeader h;
    const auto status = read_plan(storage, h);
    if (status != BOBCAT_OK)
        return status;
    if ((!input.soft && !input.q8) || !out || !scratch)
        return BOBCAT_ERR_INVALID_ARG;
    if (ranges_overlap(storage, h.size, scratch, size) ||
        ranges_overlap(storage, h.size, out, bobcat_packed_bytes(h.k)) ||
        ranges_overlap(storage, h.size, diag, sizeof(bobcat_diag_t)))
        return BOBCAT_ERR_OVERLAP;
    return decode_common_entry(h.n, h.k, input, opts, scratch, size, out, diag, payload(storage, h));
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
    return BOBCAT_VERSION_STRING;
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
    return k_bits && k_bits <= n_bits && n_bits <= BOBCAT_MAX_BLOCK;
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
    const uint64_t id = bobcat::fec_detail::fingerprint(n, k);
    if (!id)
        return BOBCAT_ERR_INTERNAL;
    bobcat::fec_detail::PlanHeader h{bobcat::fec_detail::plan_tag(n, k, id), n, k, size, id};
    memset(storage, 0, size);
    bobcat::fec_detail::build_plan(n, k, static_cast<uint8_t *>(storage) + bobcat::fec_detail::header_size);
    memcpy(storage, &h, sizeof h);
    return BOBCAT_OK;
}

bobcat_status_t bobcat_plan_info(const void *storage, bobcat_plan_info_t *info) {
    if (!info)
        return BOBCAT_ERR_INVALID_ARG;
    bobcat::fec_detail::PlanHeader h;
    const auto status = bobcat::fec_detail::read_plan(storage, h);
    if (status != BOBCAT_OK)
        return status;
    if (bobcat::fec_detail::ranges_overlap(storage, h.size, info, sizeof(*info)))
        return BOBCAT_ERR_OVERLAP;
    const auto e = bobcat::fec_detail::v2::classify(h.n, h.k);
    auto need = [&](uint32_t flags) {
        return uint32_t(bobcat_scratch_bytes(h.n, h.k, BOBCAT_EFFORT_DEEP, flags));
    };
    *info = {h.fingerprint, h.n, h.k, static_cast<bobcat_wire_t>(e), bobcat::fec_detail::v2::engine_id(e),
             uint32_t(h.size), need(0), need(BOBCAT_FLAG_LOW_RAM_32K), need(BOBCAT_FLAG_GREEDY_ONLY)};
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
    return bobcat::fec_detail::decode_plan_entry(storage, {q, nullptr}, opt, scratch, size, out, diag);
}

bobcat_status_t bobcat_decode_soft_q8_with_plan(const void *storage, const int16_t *q,
                                                const bobcat_decode_opts_t *opt, void *scratch, size_t size,
                                                uint8_t *out, bobcat_diag_t *diag) {
    return bobcat::fec_detail::decode_plan_entry(storage, {nullptr, nullptr, q}, opt, scratch, size, out, diag);
}

size_t bobcat_scratch_bytes(uint32_t n_bits, uint32_t k_bits, bobcat_effort_t effort, uint32_t flags) {
    if (!bobcat_params_valid(n_bits, k_bits) ||
        bobcat::fec_detail::enum_bits(effort) > BOBCAT_EFFORT_DEEP ||
        (flags & ~bobcat::fec_detail::kKnownDecodeFlags) != 0u) {
        return 0u;
    }

    const auto e = bobcat::fec_detail::v2::classify(n_bits, k_bits);
    if ((flags & BOBCAT_FLAG_GREEDY_ONLY) || e == bobcat::fec_detail::v2::Engine::Identity ||
        e == bobcat::fec_detail::v2::Engine::Repetition || e == bobcat::fec_detail::v2::Engine::Spc)
        return BOBCAT_SCRATCH_MAX_GREEDY_BYTES;
    if ((flags & BOBCAT_FLAG_LOW_RAM_32K) || n_bits <= 96)
        return BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES;
    return BOBCAT_SCRATCH_MAX_DEFAULT_BYTES;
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
        n_bits, k_bits, {llr_q4, nullptr}, opts, scratch, scratch_bytes, msg_out, diag_out);
}

bobcat_status_t bobcat_decode_soft_q8(
    uint32_t n_bits, uint32_t k_bits, const int16_t *llr_q8, const bobcat_decode_opts_t *opts,
    void *scratch, size_t scratch_bytes, uint8_t *msg_out, bobcat_diag_t *diag_out) {
    return bobcat::fec_detail::decode_common_entry(
        n_bits, k_bits, {nullptr, nullptr, llr_q8}, opts, scratch, scratch_bytes, msg_out, diag_out);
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
        n_bits, k_bits, {nullptr, codeword_bytes}, opts, scratch, scratch_bytes, msg_out, diag_out);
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
    if (bobcat::fec_detail::shifted_q4(out_q4, a_q4, count) ||
        bobcat::fec_detail::shifted_q4(out_q4, b_q4, count))
        return BOBCAT_ERR_OVERLAP;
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
    if (bobcat::fec_detail::shifted_q4(out_llr_q4, rx_target_llr_q4, n_bits) ||
        bobcat::fec_detail::shifted_q4(out_llr_q4, rx_xor_llr_q4, n_bits) ||
        bobcat::fec_detail::ranges_overlap(out_llr_q4, n_bits, partner_codeword_bytes,
                                           bobcat_packed_bytes(n_bits)))
        return BOBCAT_ERR_OVERLAP;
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
    if (count > SIZE_MAX / sizeof(*raw_samples_q3))
        return BOBCAT_ERR_OVERFLOW;
    if (bobcat::fec_detail::glare_overlap(out_llr_q4, raw_samples_q3, sat_mask_bytes, count))
        return BOBCAT_ERR_OVERLAP;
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
    if (bobcat::fec_detail::glare_overlap(out_q4, raw_q3, sat_lsb, valid_symbols))
        return BOBCAT_ERR_OVERLAP;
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

#if BOBCAT_MAX_BLOCK > 1024
    if (k_bytes <= 128u) {
#else
    {
#endif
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

#if BOBCAT_MAX_BLOCK > 1024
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
        // Commit only after verification. Moving the prefix first permits either
        // direction of overlap. The 40-bit tag leaves the payload tail mask unchanged.
        memmove(payload_out, framed_msg_bytes, p_bytes);
        bobcat::fec_detail::sip40_fill_whitening_byte_stream(
            n_bits, k_bits, frame_id, whiten_key, payload_out, p_bytes);
    }
    return BOBCAT_OK;
#endif
}

} // extern "C"
