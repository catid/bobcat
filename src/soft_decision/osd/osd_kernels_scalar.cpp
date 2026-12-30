/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — OSD pure scalar reference TU (-mgeneral-regs-only / zero SIMD)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "osd/kernels.hpp"

namespace bobcat::osd {

namespace k_scalar {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 1u;
    using Vec = uint8_t;

    static inline void swap_row80(uint64_t a[10], uint64_t b[10]) noexcept {
        for (uint32_t i = 0u; i < 10u; ++i) {
            const uint64_t t = a[i];
            a[i] = b[i];
            b[i] = t;
        }
    }

    static inline void copy_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        for (uint32_t i = 0u; i < 10u; ++i) { dst[i] = src[i]; }
    }

    static inline void mask_xor_row80(uint64_t dst[10], const uint64_t src[10], uint64_t m64) noexcept {
        for (uint32_t i = 0u; i < 10u; ++i) { dst[i] ^= (src[i] & m64); }
    }

    static inline void copy_costs64(uint32_t dst[64], const uint32_t src[64]) noexcept {
        for (uint32_t i = 0u; i < 64u; ++i) { dst[i] = src[i]; }
    }

    static inline uint32_t min_costs64(const uint32_t c[64]) noexcept {
        uint32_t b = c[0];
        for (uint32_t i = 1u; i < 64u; ++i) { if (c[i] < b) b = c[i]; }
        return b;
    }

    static inline void xor_row80(uint64_t dst[10], const uint64_t src[10]) noexcept {
        for (uint32_t i = 0u; i < 10u; ++i) {
            dst[i] ^= src[i];
        }
    }

    static inline void xor_row64(uint64_t dst[8], const uint64_t src[8]) noexcept {
        for (uint32_t i = 0u; i < 8u; ++i) {
            dst[i] ^= src[i];
        }
    }

    static inline Vec zero() noexcept { return 0u; }
    static inline Vec set1_u8(uint8_t v) noexcept { return v; }
    static inline Vec set1_u16(uint16_t v) noexcept { return static_cast<uint8_t>(v); }
    static inline Vec loadu(const uint8_t *p) noexcept { return *p; }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return static_cast<uint8_t>(a & b); }
    static inline Vec srli_byte4(Vec a, Vec) noexcept { return static_cast<uint8_t>((a >> 4u) & 0x0Fu); }
    static inline Vec lut16(const uint8_t *tbl, Vec idx) noexcept { return tbl[idx & 15u]; }
    static inline Vec add_u16(Vec a, Vec b) noexcept { return static_cast<uint8_t>(a + b); }
    static inline Vec srli_u16_8(Vec) noexcept { return 0u; }
    static inline void swap_row32(uint64_t a[4], uint64_t b[4]) noexcept {
        for (uint32_t i = 0u; i < 4u; ++i) { const uint64_t t = a[i]; a[i] = b[i]; b[i] = t; }
    }
    static inline void copy_row32(uint64_t d[4], const uint64_t s[4]) noexcept {
        for (uint32_t i = 0u; i < 4u; ++i) { d[i] = s[i]; }
    }
    static inline void mask_xor_row32(uint64_t d[4], const uint64_t s[4], uint64_t m) noexcept {
        for (uint32_t i = 0u; i < 4u; ++i) { d[i] ^= (s[i] & m); }
    }
    static inline void swap_row64(uint64_t a[8], uint64_t b[8]) noexcept {
        for (uint32_t i = 0u; i < 8u; ++i) { const uint64_t t = a[i]; a[i] = b[i]; b[i] = t; }
    }
    static inline void copy_row64(uint64_t d[8], const uint64_t s[8]) noexcept {
        for (uint32_t i = 0u; i < 8u; ++i) { d[i] = s[i]; }
    }
    static inline void mask_xor_row64(uint64_t d[8], const uint64_t s[8], uint64_t m) noexcept {
        for (uint32_t i = 0u; i < 8u; ++i) { d[i] ^= (s[i] & m); }
    }
    static inline void store_combined_u32(uint32_t *, const uint32_t *, Vec, Vec, Vec, Vec) noexcept {}
    static inline void add_ev_od_u16_to_u32(uint32_t *, Vec, Vec, uint32_t) noexcept {}
    static inline void transpose8x8(const uint8_t *, size_t, uint8_t *, size_t) noexcept {}
};

#include "osd/kernels/osd_common.inl"

constexpr OsdKernelSet kSet = {
    BOBCAT_ISA_SCALAR,
    &mrip_reduce_impl,
    &encode_uG_impl,
    &tep_score_batch64_impl,
};

} // namespace
} // namespace k_scalar

const OsdKernelSet &osd_kernels_scalar() noexcept {
    return k_scalar::kSet;
}

} // namespace bobcat::osd
