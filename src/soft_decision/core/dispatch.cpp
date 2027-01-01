/*
 * Bobcat (BOBCAT_2.0) — Runtime CPUID/XGETBV, Apple sysctlbyname & Linux/Android AT_HWCAP ISA dispatch
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif
#include "core/dispatch.hpp"

#if defined(_MSC_VER)
#include <atomic>
#if defined(__x86_64__) || defined(_M_X64)
#include <intrin.h>
#endif
#endif

#if (defined(__aarch64__) || defined(_M_ARM64)) && defined(__APPLE__)
#include <errno.h>
#include <sys/sysctl.h>
#elif (defined(__aarch64__) || defined(_M_ARM64)) && defined(_WIN32)
#include <windows.h>
#elif (defined(__aarch64__) || defined(_M_ARM64)) && defined(__linux__) && defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)
#include <sys/auxv.h>
#endif

namespace bobcat {

namespace {

static constexpr uint32_t kArm64OverrideAuto = 0xFFu;

#if defined(_MSC_VER) && !defined(__clang__)
static std::atomic<uint32_t> g_cached_isa_mask{0u};
static std::atomic<uint32_t> g_cached_arm64_feats{0u};
static std::atomic<uint32_t> g_arm64_subtier_override{kArm64OverrideAuto};
#else
static uint32_t g_cached_isa_mask = 0u;
static uint32_t g_cached_arm64_feats = 0u;
static uint32_t g_arm64_subtier_override = kArm64OverrideAuto;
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

#if (defined(__aarch64__) || defined(_M_ARM64)) && defined(__APPLE__)
static inline bool apple_sysctl_bool(const char *key, bool present_if_absent = false) noexcept {
    int val = 0;
    size_t len = sizeof(val);
    const int saved = errno;
    errno = 0;
    const int rc = sysctlbyname(key, &val, &len, nullptr, 0u);
    const int error = errno;
    errno = saved;
    return rc == 0 ? len == sizeof(val) && val == 1 : present_if_absent && error == ENOENT;
}
#endif

static uint32_t compute_arm64_feature_bitmask() noexcept {
    uint32_t feats = (1u << 31u); // initialized sentinel bit

#if defined(__aarch64__) || defined(_M_ARM64)
#if defined(__APPLE__)
    feats |= kArm64FeatAsimd;
    const bool has_pmull  = apple_sysctl_bool("hw.optional.arm.FEAT_PMULL", true);
    const bool has_aes    = apple_sysctl_bool("hw.optional.arm.FEAT_AES", true);
    const bool has_sha256 = apple_sysctl_bool("hw.optional.arm.FEAT_SHA256", true);
    const bool has_sha3 =
        apple_sysctl_bool("hw.optional.arm.FEAT_SHA3") ||
        apple_sysctl_bool("hw.optional.armv8_2_sha3");
    const bool has_dotprod =
        apple_sysctl_bool("hw.optional.arm.FEAT_DotProd") ||
        apple_sysctl_bool("hw.optional.armv8_2_dp");
    const bool has_i8mm =
        apple_sysctl_bool("hw.optional.arm.FEAT_I8MM");

    if (has_pmull)   { feats |= kArm64FeatPmull; }
    if (has_aes)     { feats |= kArm64FeatAes; }
    if (has_sha256)  { feats |= kArm64FeatSha256; }
    if (has_dotprod) { feats |= kArm64FeatDotprod; }
    if (has_sha3)    { feats |= kArm64FeatSha3; }
    if (has_i8mm)    { feats |= kArm64FeatI8mm; }
#elif defined(_WIN32)
    // Official Windows SDK winnt.h PF_ARM_* constants:
    //   29 = PF_ARM_V8_INSTRUCTIONS_AVAILABLE (architectural AdvSIMD on _M_ARM64)
    //   30 = PF_ARM_V8_CRYPTO_INSTRUCTIONS_AVAILABLE
    //   43 = PF_ARM_V82_DP_INSTRUCTIONS_AVAILABLE
    //   47 = PF_ARM_SVE2_INSTRUCTIONS_AVAILABLE
    //   64 = PF_ARM_SHA3_INSTRUCTIONS_AVAILABLE
    feats |= kArm64FeatAsimd;
    if (IsProcessorFeaturePresent(29u) != 0) { feats |= kArm64FeatAsimd; }
    if (IsProcessorFeaturePresent(30u) != 0) { feats |= (kArm64FeatPmull | kArm64FeatAes | kArm64FeatSha256); }
    if (IsProcessorFeaturePresent(43u) != 0) { feats |= kArm64FeatDotprod; }
    if (IsProcessorFeaturePresent(64u) != 0) { feats |= kArm64FeatSha3; }
    if (IsProcessorFeaturePresent(47u) != 0) { feats |= kArm64FeatSve2; }
#elif defined(__linux__) && defined(__STDC_HOSTED__) && (__STDC_HOSTED__ == 1)
    // Frozen Linux & Android Bionic AArch64 UAPI auxvec & hwcap bit positions (zero /proc/cpuinfo reads).
    static constexpr unsigned long kAtHwcap      = 16UL;
    static constexpr unsigned long kAtHwcap2     = 26UL;
    static constexpr unsigned long kHwcapAsimd   = (1UL << 1u);
    static constexpr unsigned long kHwcapAes     = (1UL << 3u);
    static constexpr unsigned long kHwcapPmull   = (1UL << 4u);
    static constexpr unsigned long kHwcapSha2    = (1UL << 6u);
    static constexpr unsigned long kHwcapSha3    = (1UL << 17u);
    static constexpr unsigned long kHwcapAsimdDp = (1UL << 20u);
    static constexpr unsigned long kHwcap2Sve2   = (1UL << 1u);
    static constexpr unsigned long kHwcap2I8mm   = (1UL << 13u);

    const unsigned long hwcap  = getauxval(kAtHwcap);
    const unsigned long hwcap2 = getauxval(kAtHwcap2);

    if ((hwcap & kHwcapAsimd) != 0UL)   { feats |= kArm64FeatAsimd; }
    if ((hwcap & kHwcapPmull) != 0UL)   { feats |= kArm64FeatPmull; }
    if ((hwcap & kHwcapAes) != 0UL)     { feats |= kArm64FeatAes; }
    if ((hwcap & kHwcapSha2) != 0UL)    { feats |= kArm64FeatSha256; }
    if ((hwcap & kHwcapAsimdDp) != 0UL) { feats |= kArm64FeatDotprod; }
    if ((hwcap & kHwcapSha3) != 0UL)    { feats |= kArm64FeatSha3; }
    if ((hwcap2 & kHwcap2I8mm) != 0UL)  { feats |= kArm64FeatI8mm; }
    if ((hwcap2 & kHwcap2Sve2) != 0UL)  { feats |= kArm64FeatSve2; }
#endif
#endif

    return feats;
}

static uint32_t load_arm64_feats_raw() noexcept {
#if defined(_MSC_VER) && !defined(__clang__)
    uint32_t f = g_cached_arm64_feats.load(std::memory_order_acquire);
    if (f != 0u) {
        return f;
    }
    f = compute_arm64_feature_bitmask();
    g_cached_arm64_feats.store(f, std::memory_order_release);
    return f;
#else
    uint32_t f = __atomic_load_n(&g_cached_arm64_feats, __ATOMIC_ACQUIRE);
    if (f != 0u) {
        return f;
    }
    f = compute_arm64_feature_bitmask();
    __atomic_store_n(&g_cached_arm64_feats, f, __ATOMIC_RELEASE);
    return f;
#endif
}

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
    if ((load_arm64_feats_raw() & kArm64FeatAsimd) != 0u) {
        mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_NEON));
    }
#endif
#elif defined(BOBCAT_HAS_WASM32)
#if defined(BOBCAT_HAS_KERNEL_WASM_SIMD128)
    mask |= (1u << static_cast<uint32_t>(BOBCAT_ISA_WASM_SIMD128));
#endif
#endif

    return mask;
}

} // namespace

uint32_t arm64_feature_bitmask() noexcept {
    return load_arm64_feats_raw() & 0x7FFFFFFFu;
}

bool is_arm64_subtier_supported(Arm64Subtier sub) noexcept {
#if defined(__aarch64__) || defined(_M_ARM64)
#if defined(BOBCAT_HAS_KERNEL_NEON_V80)
    const uint32_t f = arm64_feature_bitmask();
    if ((f & kArm64FeatAsimd) == 0u) {
        return false;
    }
    const bool ok_pmull = ((f & (kArm64FeatPmull | kArm64FeatAes)) == (kArm64FeatPmull | kArm64FeatAes));
    const bool ok_dp    = ok_pmull && ((f & kArm64FeatDotprod) != 0u);
    const bool ok_sha3  = ok_dp && ((f & kArm64FeatSha3) != 0u);
    switch (sub) {
        case Arm64Subtier::kNeonV80:     return true;
        case Arm64Subtier::kNeonPmull:   return ok_pmull;
        case Arm64Subtier::kNeonDotprod: return ok_dp;
        case Arm64Subtier::kNeonSha3:    return ok_sha3;
        default:                         return false;
    }
#else
    (void)sub;
    return false;
#endif
#else
    (void)sub;
    return false;
#endif
}

Arm64Subtier detected_arm64_subtier() noexcept {
    if (is_arm64_subtier_supported(Arm64Subtier::kNeonSha3)) {
        return Arm64Subtier::kNeonSha3;
    }
    if (is_arm64_subtier_supported(Arm64Subtier::kNeonDotprod)) {
        return Arm64Subtier::kNeonDotprod;
    }
    if (is_arm64_subtier_supported(Arm64Subtier::kNeonPmull)) {
        return Arm64Subtier::kNeonPmull;
    }
    return Arm64Subtier::kNeonV80;
}

Arm64Subtier active_arm64_subtier() noexcept {
    const Arm64Subtier hw = detected_arm64_subtier();
#if defined(_MSC_VER) && !defined(__clang__)
    const uint32_t ov = g_arm64_subtier_override.load(std::memory_order_acquire);
#else
    const uint32_t ov = __atomic_load_n(&g_arm64_subtier_override, __ATOMIC_ACQUIRE);
#endif
    if (ov <= static_cast<uint32_t>(Arm64Subtier::kNeonSha3)) {
        const Arm64Subtier req = static_cast<Arm64Subtier>(ov);
        if (static_cast<uint32_t>(req) <= static_cast<uint32_t>(hw) && is_arm64_subtier_supported(req)) {
            return req;
        }
    }
    return hw;
}

bool set_arm64_subtier_override(Arm64Subtier sub) noexcept {
    if (!is_arm64_subtier_supported(sub)) {
        return false;
    }
    const uint32_t v = static_cast<uint32_t>(sub);
#if defined(_MSC_VER) && !defined(__clang__)
    g_arm64_subtier_override.store(v, std::memory_order_release);
#else
    __atomic_store_n(&g_arm64_subtier_override, v, __ATOMIC_RELEASE);
#endif
    return true;
}

void clear_arm64_subtier_override() noexcept {
#if defined(_MSC_VER) && !defined(__clang__)
    g_arm64_subtier_override.store(kArm64OverrideAuto, std::memory_order_release);
#else
    __atomic_store_n(&g_arm64_subtier_override, kArm64OverrideAuto, __ATOMIC_RELEASE);
#endif
}

const char *arm64_subtier_name(Arm64Subtier sub) noexcept {
    switch (sub) {
        case Arm64Subtier::kNeonV80:     return "NEON_V80";
        case Arm64Subtier::kNeonPmull:   return "NEON_PMULL";
        case Arm64Subtier::kNeonDotprod: return "NEON_DOTPROD";
        case Arm64Subtier::kNeonSha3:    return "NEON_SHA3";
        default:                         return "UNKNOWN";
    }
}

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
        idx > static_cast<uint32_t>(BOBCAT_ISA_WASM_SIMD128)) {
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
#elif defined(BOBCAT_HAS_WASM32)
    if ((m & (1u << static_cast<uint32_t>(BOBCAT_ISA_WASM_SIMD128))) != 0u) {
        return BOBCAT_ISA_WASM_SIMD128;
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
#if defined(BOBCAT_HAS_KERNEL_NEON_V80)
    if (active_isa == static_cast<uint32_t>(BOBCAT_ISA_NEON)) {
        const Arm64Subtier sub = active_arm64_subtier();
#if defined(BOBCAT_HAS_KERNEL_NEON_SHA3)
        if (sub >= Arm64Subtier::kNeonSha3) {
            return &kTableNeonSha3;
        }
#endif
#if defined(BOBCAT_HAS_KERNEL_NEON_DOTPROD)
        if (sub >= Arm64Subtier::kNeonDotprod) {
            return &kTableNeonDotprod;
        }
#endif
    }
#endif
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
#if defined(BOBCAT_HAS_KERNEL_WASM_SIMD128)
        case BOBCAT_ISA_WASM_SIMD128:
            return &kTableWasmSimd128;
#endif
        default:
            return nullptr;
    }
}

} // namespace bobcat
