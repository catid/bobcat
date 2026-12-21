/*
 * Bobcat (BOBCAT_1.0) — Runtime CPUID/XGETBV & AT_HWCAP ISA dispatch
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/dispatch.hpp"

#if defined(_MSC_VER)
#include <atomic>
#if defined(__x86_64__) || defined(_M_X64)
#include <intrin.h>
#endif
#endif

#if (defined(__aarch64__) || defined(_M_ARM64)) && defined(__linux__) && defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)
#include <sys/auxv.h>
#ifndef HWCAP_ASIMD
#define HWCAP_ASIMD (1UL << 1)
#endif
#endif

namespace bobcat {

namespace {

#if defined(_MSC_VER) && !defined(__clang__)
static std::atomic<uint32_t> g_cached_isa_mask{0u};
#else
static uint32_t g_cached_isa_mask = 0u;
#endif

#if defined(__x86_64__) || defined(_M_X64)
static inline void cpuid_ex(uint32_t leaf, uint32_t subleaf,
                            uint32_t *eax, uint32_t *ebx,
                            uint32_t *ecx, uint32_t *edx) noexcept {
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

static inline uint64_t xgetbv_u64(uint32_t idx) noexcept {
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

static uint32_t compute_isa_bitmask() noexcept {
    uint32_t mask = (1u << static_cast<uint32_t>(BOBCAT_ISA_SCALAR));

#if defined(__x86_64__) || defined(_M_X64)
    uint32_t eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
    cpuid_ex(0u, 0u, &eax, &ebx, &ecx, &edx);
    const uint32_t max_leaf = eax;
    if (max_leaf >= 1u) {
        cpuid_ex(1u, 0u, &eax, &ebx, &ecx, &edx);
        const bool has_sse    = ((edx >> 25u) & 1u) != 0u;
        const bool has_sse2   = ((edx >> 26u) & 1u) != 0u;
        const bool has_sse3   = ((ecx >> 0u)  & 1u) != 0u;
        const bool has_ssse3  = has_sse && has_sse2 && has_sse3 && (((ecx >> 9u) & 1u) != 0u);
        const bool has_sse41  = has_ssse3 && (((ecx >> 19u) & 1u) != 0u);
        const bool has_sse42  = has_sse41 && (((ecx >> 20u) & 1u) != 0u);
        const bool os_xsave   = ((ecx >> 27u) & 1u) != 0u;
        const bool cpu_avx    = ((ecx >> 28u) & 1u) != 0u;

#if defined(BOBCAT_HAS_KERNEL_SSSE3)
        if (has_ssse3) {
            mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_SSSE3));
        }
#endif

        uint64_t xcr0 = 0u;
        if (os_xsave) {
            xcr0 = xgetbv_u64(0u);
        }
        const bool os_avx    = os_xsave && ((xcr0 & 0x6ULL) == 0x6ULL);
        const bool os_avx512 = os_xsave && ((xcr0 & 0xe6ULL) == 0xe6ULL);

        if (max_leaf >= 7u && has_sse42 && cpu_avx && os_avx) {
            uint32_t eax7 = 0u, ebx7 = 0u, ecx7 = 0u, edx7 = 0u;
            cpuid_ex(7u, 0u, &eax7, &ebx7, &ecx7, &edx7);
            const bool has_avx2 = ((ebx7 >> 5u) & 1u) != 0u;
            const bool has_gfni = ((ecx7 >> 8u) & 1u) != 0u;
            const bool has_avx512_f_bw_vl =
                has_avx2 && os_avx512 &&
                (((ebx7 >> 16u) & 1u) != 0u) &&
                (((ebx7 >> 30u) & 1u) != 0u) &&
                (((ebx7 >> 31u) & 1u) != 0u);
            (void)has_gfni;
            (void)has_avx512_f_bw_vl;

#if defined(BOBCAT_HAS_KERNEL_AVX2)
            if (has_avx2) {
                mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_AVX2));
            }
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX2_GFNI)
            if (has_avx2 && has_gfni) {
                mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_AVX2_GFNI));
            }
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX512)
            if (has_avx512_f_bw_vl) {
                mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_AVX512));
            }
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX512_GFNI)
            if (has_avx512_f_bw_vl && has_gfni) {
                mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_AVX512_GFNI));
            }
#endif
        }
    }
#elif defined(__aarch64__) || defined(_M_ARM64)
#if defined(BOBCAT_HAS_KERNEL_NEON_V80)
#if defined(__APPLE__) || defined(_WIN32)
    mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_NEON));
#elif defined(__linux__) && defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)
    const unsigned long hwcap = getauxval(AT_HWCAP);
    if ((hwcap & HWCAP_ASIMD) != 0UL) {
        mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_NEON));
    }
#endif
#endif
#endif

    return mask;
}

} // namespace

uint32_t supported_isa_bitmask() noexcept {
#if defined(_MSC_VER) && !defined(__clang__)
    uint32_t m = g_cached_isa_mask.load(std::memory_order_acquire);
    if (m != 0u) {
        return m;
    }
    m = compute_isa_bitmask();
    g_cached_isa_mask.store(m, std::memory_order_release);
    return m;
#else
    uint32_t m = __atomic_load_n(&g_cached_isa_mask, __ATOMIC_ACQUIRE);
    if (m != 0u) {
        return m;
    }
    m = compute_isa_bitmask();
    __atomic_store_n(&g_cached_isa_mask, m, __ATOMIC_RELEASE);
    return m;
#endif
}

bool is_isa_supported(bobcat_isa_t isa) noexcept {
    const uint32_t idx = static_cast<uint32_t>(isa);
    if (idx < static_cast<uint32_t>(BOBCAT_ISA_SCALAR) ||
        idx > static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        return false;
    }
    return ((supported_isa_bitmask() >> idx) & 1u) != 0u;
}

bobcat_isa_t detect_best_isa() noexcept {
    const uint32_t m = supported_isa_bitmask();
#if defined(__aarch64__) || defined(_M_ARM64)
    if ((m & (1u << static_cast<uint32_t>(BOBCAT_ISA_NEON))) != 0u) {
        return BOBCAT_ISA_NEON;
    }
#else
    static constexpr bobcat_isa_t kOrder[] = {
        BOBCAT_ISA_AVX512_GFNI,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_SCALAR,
    };
    for (size_t i = 0u; i < sizeof(kOrder) / sizeof(kOrder[0]); ++i) {
        if ((m & (1u << static_cast<uint32_t>(kOrder[i]))) != 0u) {
            return kOrder[i];
        }
    }
#endif
    return BOBCAT_ISA_SCALAR;
}

const KernelTable *resolve_kernel_table(uint32_t active_isa) noexcept {
    if (!is_isa_supported(static_cast<bobcat_isa_t>(active_isa))) {
        return nullptr;
    }
    switch (static_cast<bobcat_isa_t>(active_isa)) {
        case BOBCAT_ISA_SCALAR:
            return &kTableScalar;
#if defined(BOBCAT_HAS_KERNEL_SSSE3)
        case BOBCAT_ISA_SSSE3:
            return &kTableSsse3;
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX2)
        case BOBCAT_ISA_AVX2:
            return &kTableAvx2;
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX2_GFNI)
        case BOBCAT_ISA_AVX2_GFNI:
            return &kTableAvx2Gfni;
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX512)
        case BOBCAT_ISA_AVX512:
            return &kTableAvx512;
#endif
#if defined(BOBCAT_HAS_KERNEL_AVX512_GFNI)
        case BOBCAT_ISA_AVX512_GFNI:
            return &kTableAvx512Gfni;
#endif
#if defined(BOBCAT_HAS_KERNEL_NEON_V80)
        case BOBCAT_ISA_NEON:
            return &kTableNeonV80;
#endif
        default:
            return nullptr;
    }
}

} // namespace bobcat
