/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — RS1B Scalar baseline kernel TU (zero SIMD / general-regs-only safe)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "rs1b/kernels.hpp"
#include <string.h>


namespace bobcat::rs1b {

namespace k_scalar {
namespace {

struct Backend {
    static constexpr size_t kVecBytes = 1u;
    using Vec = uint8_t;
    static constexpr bool has_r128_fast = false;
    static constexpr bool has_ribm_r128_fast = false;
    static inline uint32_t ribm_r128_fast(const Gf8Tables &, uint32_t, uint32_t, const uint8_t *, Rs1bSingleScratch *) noexcept { return 0u; }
    static constexpr bool has_masked_store = false;
    static inline void encode_r128_fast(const Gf8Tables &, const Rs1bPlan &, const uint8_t *, uint8_t *) noexcept {}
    static inline void store_prefix(uint8_t *, Vec, uint32_t) noexcept {}
    static constexpr bool has_r32_fast = false;
    static constexpr bool has_batch64_sr_fast = false;
    static inline void encode_batch64_sr_fast(const Gf8Tables &, const Rs1bPlan &, size_t, Rs1bBatch64Scratch *) noexcept {}

    static inline Vec loadu(const uint8_t *p) noexcept { return *p; }
    static inline void storeu(uint8_t *p, Vec v) noexcept { *p = v; }
    static inline Vec zero() noexcept { return 0u; }
    static inline Vec set1(uint8_t b) noexcept { return b; }
    static inline Vec bit_xor(Vec a, Vec b) noexcept { return static_cast<uint8_t>(a ^ b); }
    static inline Vec bit_and(Vec a, Vec b) noexcept { return static_cast<uint8_t>(a & b); }
    static inline Vec bit_or(Vec a, Vec b) noexcept { return static_cast<uint8_t>(a | b); }
    static inline Vec bit_andnot(Vec mask, Vec a) noexcept { return static_cast<uint8_t>((~mask) & a); }
    static inline Vec blend(Vec m, Vec f, Vec t) noexcept {
        return static_cast<uint8_t>((f & static_cast<uint8_t>(~m)) | (t & m));
    }
    static inline Vec cmpeq_mask(Vec a, Vec b) noexcept { return (a == b) ? 0xFFu : 0x00u; }
    static inline Vec cmple_u8_mask(Vec a, Vec b) noexcept { return (a <= b) ? 0xFFu : 0x00u; }
    static inline Vec add_u8(Vec a, Vec b) noexcept { return static_cast<uint8_t>(a + b); }
    static inline Vec sub_u8(Vec a, Vec b) noexcept { return static_cast<uint8_t>(a - b); }
    static inline bool any_nonzero(Vec v) noexcept { return v != 0u; }

    static inline Vec mul_const(const Gf8Tables &gf, Vec x, uint8_t c) noexcept {
        return aes_mul_scalar(gf, x, c);
    }
    static inline Vec mul_var(const Gf8Tables &gf, Vec a, Vec b) noexcept {
        return aes_mul_scalar(gf, a, b);
    }
    static inline Vec inv_aes(const Gf8Tables &gf, Vec x) noexcept {
        return gf.inv_tbl[x];
    }
    static inline void transpose8x8(
        const uint8_t *src, size_t src_stride, uint8_t *dst, size_t dst_stride) noexcept {
        for (size_t a = 0u; a < 8u; ++a) {
            for (size_t b = 0u; b < 8u; ++b) {
                dst[b * dst_stride + a] = src[a * src_stride + b];
            }
        }
    }

    static inline Vec map_basis_vec(const Gf8Tables &gf, Vec x, uint32_t rep_id, bool to_aes) noexcept {
        return to_aes ? gf.to_aes_lut[rep_id][x] : gf.from_aes_lut[rep_id][x];
    }

    static inline void encode_r32_fast(const Gf8Tables &, const Rs1bPlan &, const uint8_t *, uint8_t *) noexcept {}
    static inline void syndromes_r32_fast(const Gf8Tables &, const Rs1bPlan &, const uint8_t *, uint8_t *) noexcept {}
    static inline uint32_t ribm_r32_fast(const Gf8Tables &, uint32_t, uint32_t, const uint8_t *, Rs1bSingleScratch *) noexcept {
        return 0u;
    }
};

#include "rs1b/kernels/engine_common.inl"

} // namespace
} // namespace k_scalar

const Rs1bKernelTable kRs1bKernelsScalar = {
    &k_scalar::map_basis_impl,
    &k_scalar::transpose_rows_to_b64_impl,
    &k_scalar::transpose_b64_to_rows_impl,
    &k_scalar::encode_1cw_aes_impl,
    &k_scalar::syndromes_1cw_aes_impl,
    &k_scalar::decode_1cw_aes_impl,
    &k_scalar::encode_batch64_aes_impl,
    &k_scalar::decode_batch64_aes_impl,
    &k_scalar::decode_gmd64_from_sgamma_aes_impl,
};

} // namespace bobcat::rs1b
