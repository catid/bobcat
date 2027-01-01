/*
 * Bobcat (BOBCAT_1.0) — Internal per-ISA dispatch table & block decode interface for `src/fec/`
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_FEC_INTERNAL_HPP
#define BOBCAT_FEC_INTERNAL_HPP

#include "bobcat/bobcat.h"
#include "detail/fec_wire_v2.hpp"

#ifndef BOBCAT_MAX_BLOCK
#define BOBCAT_MAX_BLOCK BOBCAT_MAX_N_BITS
#endif
#ifndef BOBCAT_ENABLE_REGIME_SHORT
#define BOBCAT_ENABLE_REGIME_SHORT 1
#endif
#ifndef BOBCAT_ENABLE_REGIME_TBCC
#define BOBCAT_ENABLE_REGIME_TBCC 1
#endif
#ifndef BOBCAT_ENABLE_REGIME_LDPC
#define BOBCAT_ENABLE_REGIME_LDPC 1
#endif

#if BOBCAT_MAX_BLOCK <= 640
#undef BOBCAT_ENABLE_REGIME_LDPC
#define BOBCAT_ENABLE_REGIME_LDPC 0
#endif
#if BOBCAT_ENABLE_REGIME_LDPC
#include "detail/fec_ldpc_native.hpp"
#endif

namespace bobcat::fec_detail {

inline constexpr bool extended_trellis(int n, int k) {
    return n > 640 && n <= 2048 && k <= 256 && 3 * k <= n;
}

inline constexpr size_t kFecScratchGreedyBytes = BOBCAT_SCRATCH_MAX_GREEDY_BYTES;
inline constexpr size_t kFecScratchL1Bytes     = BOBCAT_SCRATCH_MAX_LOW_RAM_32K_BYTES;
inline constexpr size_t kFecScratchL2Bytes     = BOBCAT_SCRATCH_MAX_DEFAULT_BYTES;

enum class BlockSolveStatus : uint8_t {
    kVerified        = 0,
    kUnverifiedBest  = 1,
    kRejected        = 2,
    kBudgetExhausted = 3,
    kInvalidArgs     = 4
};

struct SingleBlockDecodeReq {
    int              n;
    int              k;
    const int8_t    *llr_q4;       // n elements
    bobcat_effort_t  effort;
    bool             low_ram_32k;
    bool             allow_unverified;
    uint32_t         max_verify_calls;
    bobcat_verify_fn verify_cb;    // optional when allow_unverified || k == n
    void            *verify_ctx;
    const uint64_t  *known_mask;   // nullptr or ceil(k/64) words
    const uint64_t  *known_bits;   // nullptr or ceil(k/64) words
    void            *scratch;      // 64B-aligned
    size_t           scratch_bytes;
    bool             greedy_only;
    const uint8_t   *plan;
};

struct SingleBlockDecodeOut {
    BlockSolveStatus status;
    bobcat_effort_t  effort_used;
    uint32_t         verify_calls;
    uint64_t         u_best[16];
};

struct FecKernelTable {
    bobcat_isa_t isa;
    void (*decode_single_block)(
        const SingleBlockDecodeReq &req,
        SingleBlockDecodeOut &out) noexcept;
    bobcat_status_t (*decode_frame)(int, int, const int8_t *, const uint8_t *,
        const bobcat_decode_opts_t &, uint8_t *, uint8_t *, bobcat_diag_t &, const uint8_t *) noexcept;
    void (*boxplus_q4_array)(
        const int8_t *a_q4,
        const int8_t *b_q4,
        size_t count,
        int8_t *out_q4) noexcept;
    void (*combine_xor_q4)(
        uint32_t n_bits,
        const int8_t *rx_target_llr_q4,
        const int8_t *rx_xor_llr_q4,
        const uint8_t *partner_codeword_bytes,
        int8_t *out_llr_q4) noexcept;
    void (*glare_filter_q4)(
        const int16_t *raw_samples_q3,
        const uint8_t *sat_mask_bytes,
        size_t count,
        int8_t *out_llr_q4) noexcept;
    void (*glare_filter_quads224_q4)(
        const int16_t *raw_q3,
        const uint8_t *sat_lsb,
        uint32_t valid_symbols,
        int8_t *out_q4) noexcept;
};

#if defined(_MSC_VER) && !defined(__clang__)
#define BOBCAT_FEC_ALWAYS_INLINE __forceinline
#else
#define BOBCAT_FEC_ALWAYS_INLINE __attribute__((always_inline))
#endif

[[maybe_unused]] static BOBCAT_FEC_ALWAYS_INLINE constexpr int exact_boxplus_reduction_q4(int x, int d) noexcept {
    if (x == 0 || d >= 22) {
        return 0;
    }
    int r = int(x >= (d <= 7 ? 1 : d <= 13 ? 2 : d <= 16 ? 3 : d == 17 ? 4 : d <= 19 ? 5 : d == 20 ? 7 : 10));
    if (d <= 12) {
        r += int(x >= (d <= 2 ? 2 : d <= 5 ? 3 : d <= 7 ? 4 : d <= 9 ? 5 : d == 10 ? 6 : d == 11 ? 8 : 12));
    }
    if (d <= 8) {
        r += int(x >= (d <= 2 ? 4 : d <= 4 ? 5 : d == 5 ? 6 : d == 6 ? 8 : d == 7 ? 10 : 25));
    }
    if (d <= 4) {
        r += int(x >= (d <= 2 ? 5 + d : d == 3 ? 9 : 12));
    }
    if (d <= 2) {
        r += int(x >= (d == 0 ? 8 : d == 1 ? 10 : 17));
    }
    if (d == 0) {
        r += int(x >= 21);
    }
    return r;
}

[[maybe_unused]] static BOBCAT_FEC_ALWAYS_INLINE constexpr int8_t exact_boxplus_q4(int8_t a, int8_t b) noexcept {
    const int aa = (a < 0) ? -int(a) : int(a);
    const int bb = (b < 0) ? -int(b) : int(b);
    const int x = (aa < bb) ? aa : bb;
    const int d = aa + bb - 2 * x;
    const int m = x - exact_boxplus_reduction_q4(x, d);
    return static_cast<int8_t>(((a < 0) != (b < 0)) ? -m : m);
}

static_assert(exact_boxplus_q4(8, 8) == 3 && exact_boxplus_q4(-8, 8) == -3,
              "exact_boxplus_q4 sanity check failed");
static_assert(exact_boxplus_q4(-128, -128) == 122 && exact_boxplus_q4(0, -128) == 0,
              "exact_boxplus_q4 boundary check failed");

const FecKernelTable *fec_kernels_scalar() noexcept;
#if defined(BOBCAT_HAS_FEC_SSSE3)
const FecKernelTable *fec_kernels_ssse3() noexcept;
#endif
#if defined(BOBCAT_HAS_FEC_AVX2)
const FecKernelTable *fec_kernels_avx2() noexcept;
#endif
#if defined(BOBCAT_HAS_FEC_AVX512)
const FecKernelTable *fec_kernels_avx512() noexcept;
#endif
#if defined(BOBCAT_HAS_FEC_NEON_V80)
const FecKernelTable *fec_kernels_neon_v80() noexcept;
#endif
#if defined(BOBCAT_HAS_FEC_WASM_SIMD128)
const FecKernelTable *fec_kernels_wasm_simd128() noexcept;
#endif

bobcat_isa_t detect_best_fec_isa() noexcept;
bool is_fec_isa_supported(bobcat_isa_t isa) noexcept;
const FecKernelTable *resolve_fec_kernels(bobcat_isa_t requested, bobcat_isa_t *resolved_out) noexcept;

} // namespace bobcat::fec_detail

#endif /* BOBCAT_FEC_INTERNAL_HPP */
