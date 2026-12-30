/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — ISO/IEC 18004 QR Model 2 (Versions 1..40, L/M/Q/H) Soft Deinterleaver & Atomic RS Helper
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "qr_model2/internal.hpp"

#include "core/arena.hpp"
#include "core/checked.hpp"
#include "core/commit.hpp"
#include "core/private.hpp"
#include "golay/internal.hpp"
#include "rs1b/internal.hpp"
#include "verify/internal.hpp"

#include <limits.h>
#include <string.h>

namespace bobcat::qr_model2 {

namespace {

static constexpr uint32_t kQrModel2TicketTagBase = 0x51524D32u; // "QRM2"

struct QrTable9Pair {
    uint8_t parity_bytes;
    uint8_t total_blocks;
};

// Complete ISO/IEC 18004:2006 Annex E Table E.1 alignment centers (280 B .rodata; 0 = unused slot)
inline constexpr uint8_t kQrAlignCenters[40][7] = {
    {  0u,  0u,  0u,  0u,  0u,  0u,  0u }, // LaneWord1
    {  6u, 18u,  0u,  0u,  0u,  0u,  0u }, // LaneWord2
    {  6u, 22u,  0u,  0u,  0u,  0u,  0u }, // V3
    {  6u, 26u,  0u,  0u,  0u,  0u,  0u }, // V4
    {  6u, 30u,  0u,  0u,  0u,  0u,  0u }, // V5
    {  6u, 34u,  0u,  0u,  0u,  0u,  0u }, // V6
    {  6u, 22u, 38u,  0u,  0u,  0u,  0u }, // V7
    {  6u, 24u, 42u,  0u,  0u,  0u,  0u }, // V8
    {  6u, 26u, 46u,  0u,  0u,  0u,  0u }, // V9
    {  6u, 28u, 50u,  0u,  0u,  0u,  0u }, // V10
    {  6u, 30u, 54u,  0u,  0u,  0u,  0u }, // V11
    {  6u, 32u, 58u,  0u,  0u,  0u,  0u }, // V12
    {  6u, 34u, 62u,  0u,  0u,  0u,  0u }, // V13
    {  6u, 26u, 46u, 66u,  0u,  0u,  0u }, // V14
    {  6u, 26u, 48u, 70u,  0u,  0u,  0u }, // V15
    {  6u, 26u, 50u, 74u,  0u,  0u,  0u }, // V16
    {  6u, 30u, 54u, 78u,  0u,  0u,  0u }, // V17
    {  6u, 30u, 56u, 82u,  0u,  0u,  0u }, // V18
    {  6u, 30u, 58u, 86u,  0u,  0u,  0u }, // V19
    {  6u, 34u, 62u, 90u,  0u,  0u,  0u }, // V20
    {  6u, 28u, 50u, 72u, 94u,  0u,  0u }, // V21
    {  6u, 26u, 50u, 74u, 98u,  0u,  0u }, // V22
    {  6u, 30u, 54u, 78u,102u,  0u,  0u }, // V23
    {  6u, 28u, 54u, 80u,106u,  0u,  0u }, // V24
    {  6u, 32u, 58u, 84u,110u,  0u,  0u }, // V25
    {  6u, 30u, 58u, 86u,114u,  0u,  0u }, // V26
    {  6u, 34u, 62u, 90u,118u,  0u,  0u }, // V27
    {  6u, 26u, 50u, 74u, 98u,122u,  0u }, // V28
    {  6u, 30u, 54u, 78u,102u,126u,  0u }, // V29
    {  6u, 26u, 52u, 78u,104u,130u,  0u }, // V30
    {  6u, 30u, 56u, 82u,108u,134u,  0u }, // V31
    {  6u, 34u, 60u, 86u,112u,138u,  0u }, // V32
    {  6u, 30u, 58u, 86u,114u,142u,  0u }, // V33
    {  6u, 34u, 62u, 90u,118u,146u,  0u }, // V34
    {  6u, 30u, 54u, 78u,102u,126u,150u }, // V35
    {  6u, 24u, 50u, 76u,102u,128u,154u }, // V36
    {  6u, 28u, 54u, 80u,106u,132u,158u }, // V37
    {  6u, 32u, 58u, 84u,110u,136u,162u }, // V38
    {  6u, 26u, 54u, 82u,110u,138u,166u }, // V39
    {  6u, 30u, 58u, 86u,114u,142u,170u }, // V40
};

// Complete ISO/IEC 18004:2006 Table 9 (320 B .rodata: {parity_bytes, total_blocks} for L, M, Q, H across LaneWord1..V40)
inline constexpr QrTable9Pair kQrTable9[40][4] = {
    { {  7u,  1u }, { 10u,  1u }, { 13u,  1u }, { 17u,  1u } }, // LaneWord1
    { { 10u,  1u }, { 16u,  1u }, { 22u,  1u }, { 28u,  1u } }, // LaneWord2
    { { 15u,  1u }, { 26u,  1u }, { 18u,  2u }, { 22u,  2u } }, // V3
    { { 20u,  1u }, { 18u,  2u }, { 26u,  2u }, { 16u,  4u } }, // V4
    { { 26u,  1u }, { 24u,  2u }, { 18u,  4u }, { 22u,  4u } }, // V5
    { { 18u,  2u }, { 16u,  4u }, { 24u,  4u }, { 28u,  4u } }, // V6
    { { 20u,  2u }, { 18u,  4u }, { 18u,  6u }, { 26u,  5u } }, // V7
    { { 24u,  2u }, { 22u,  4u }, { 22u,  6u }, { 26u,  6u } }, // V8
    { { 30u,  2u }, { 22u,  5u }, { 20u,  8u }, { 24u,  8u } }, // V9
    { { 18u,  4u }, { 26u,  5u }, { 24u,  8u }, { 28u,  8u } }, // V10
    { { 20u,  4u }, { 30u,  5u }, { 28u,  8u }, { 24u, 11u } }, // V11
    { { 24u,  4u }, { 22u,  8u }, { 26u, 10u }, { 28u, 11u } }, // V12
    { { 26u,  4u }, { 22u,  9u }, { 24u, 12u }, { 22u, 16u } }, // V13
    { { 30u,  4u }, { 24u,  9u }, { 20u, 16u }, { 24u, 16u } }, // V14
    { { 22u,  6u }, { 24u, 10u }, { 30u, 12u }, { 24u, 18u } }, // V15
    { { 24u,  6u }, { 28u, 10u }, { 24u, 17u }, { 30u, 16u } }, // V16
    { { 28u,  6u }, { 28u, 11u }, { 28u, 16u }, { 28u, 19u } }, // V17
    { { 30u,  6u }, { 26u, 13u }, { 28u, 18u }, { 28u, 21u } }, // V18
    { { 28u,  7u }, { 26u, 14u }, { 26u, 21u }, { 26u, 25u } }, // V19
    { { 28u,  8u }, { 26u, 16u }, { 30u, 20u }, { 28u, 25u } }, // V20
    { { 28u,  8u }, { 26u, 17u }, { 28u, 23u }, { 30u, 25u } }, // V21
    { { 28u,  9u }, { 28u, 17u }, { 30u, 23u }, { 24u, 34u } }, // V22
    { { 30u,  9u }, { 28u, 18u }, { 30u, 25u }, { 30u, 30u } }, // V23
    { { 30u, 10u }, { 28u, 20u }, { 30u, 27u }, { 30u, 32u } }, // V24
    { { 26u, 12u }, { 28u, 21u }, { 30u, 29u }, { 30u, 35u } }, // V25
    { { 28u, 12u }, { 28u, 23u }, { 28u, 34u }, { 30u, 37u } }, // V26
    { { 30u, 12u }, { 28u, 25u }, { 30u, 34u }, { 30u, 40u } }, // V27
    { { 30u, 13u }, { 28u, 26u }, { 30u, 35u }, { 30u, 42u } }, // V28
    { { 30u, 14u }, { 28u, 28u }, { 30u, 38u }, { 30u, 45u } }, // V29
    { { 30u, 15u }, { 28u, 29u }, { 30u, 40u }, { 30u, 48u } }, // V30
    { { 30u, 16u }, { 28u, 31u }, { 30u, 43u }, { 30u, 51u } }, // V31
    { { 30u, 17u }, { 28u, 33u }, { 30u, 45u }, { 30u, 54u } }, // V32
    { { 30u, 18u }, { 28u, 35u }, { 30u, 48u }, { 30u, 57u } }, // V33
    { { 30u, 19u }, { 28u, 37u }, { 30u, 51u }, { 30u, 60u } }, // V34
    { { 30u, 19u }, { 28u, 38u }, { 30u, 53u }, { 30u, 63u } }, // V35
    { { 30u, 20u }, { 28u, 40u }, { 30u, 56u }, { 30u, 66u } }, // V36
    { { 30u, 21u }, { 28u, 43u }, { 30u, 59u }, { 30u, 70u } }, // V37
    { { 30u, 22u }, { 28u, 45u }, { 30u, 62u }, { 30u, 74u } }, // V38
    { { 30u, 24u }, { 28u, 47u }, { 30u, 65u }, { 30u, 77u } }, // V39
    { { 30u, 25u }, { 28u, 49u }, { 30u, 68u }, { 30u, 81u } }, // V40
};

struct QrVersionRawCapacity {
    uint16_t raw_modules[40];
};

consteval QrVersionRawCapacity build_qr_raw_capacities() {
    QrVersionRawCapacity out{};
    for (uint32_t v = 1u; v <= 40u; ++v) {
        const uint32_t dim = 17u + 4u * v;
        uint32_t k_al = 0u;
        while (k_al < 7u && kQrAlignCenters[v - 1u][k_al] != 0u) {
            ++k_al;
        }
        // Exact analytical ISO/IEC 18004 non-function module formula:
        // Total dim^2 minus:
        // - 3 * 64 (finders + separators) = 192
        // - 31 (two 15-bit format strips + 1 dark module) = 31 -> 223
        // - 2 * (dim - 16) timing modules
        // - (k_al^2 - 3) * 25 alignment modules (when v >= 2), adding back 2 * (k_al - 2) * 5
        // alignment-timing overlaps!
        // - 36 version modules (two 3x6 blocks when v >= 7)
        uint32_t func = 223u + 2u * (dim - 16u);
        if (k_al >= 2u) {
            func += (k_al * k_al - 3u) * 25u;
            func -= 2u * (k_al - 2u) * 5u;
        }
        if (v >= 7u) {
            func += 36u;
        }
        out.raw_modules[v - 1u] = static_cast<uint16_t>(dim * dim - func);
    }
    return out;
}

inline constexpr QrVersionRawCapacity kQrRawCap = build_qr_raw_capacities();

static inline bool qr_mask_bit(uint32_t mask_pattern, uint32_t r, uint32_t c) noexcept {
    switch (mask_pattern) {
        case 0u: return ((r + c) % 2u) == 0u;
        case 1u: return (r % 2u) == 0u;
        case 2u: return (c % 3u) == 0u;
        case 3u: return ((r + c) % 3u) == 0u;
        case 4u: return (((r / 2u) + (c / 3u)) % 2u) == 0u;
        case 5u: return (((r * c) % 2u) + ((r * c) % 3u)) == 0u;
        case 6u: return ((((r * c) % 2u) + ((r * c) % 3u)) % 2u) == 0u;
        case 7u: return ((((r + c) % 2u) + ((r * c) % 3u)) % 2u) == 0u;
        default: return false;
    }
}

// Build exact dim x dim function-module bitmap (1 = function/reserved, 0 = data/ECC/remainder)
// and optionally paint canonical dark modules into out_grid (1 = dark, 0 = light).
static void build_qr_function_map(uint32_t version, uint8_t *is_func, uint8_t *opt_grid) noexcept {
    const uint32_t dim = 17u + 4u * version;
    const size_t total = static_cast<size_t>(dim) * dim;
    memset(is_func, 0, total);
    if (opt_grid != nullptr) {
        memset(opt_grid, 0, total);
    }

    auto paint_finder = [&](uint32_t r0, uint32_t c0) noexcept {
        for (uint32_t dr = 0u; dr < 7u; ++dr) {
            for (uint32_t dc = 0u; dc < 7u; ++dc) {
                const bool dark = (dr == 0u || dr == 6u || dc == 0u || dc == 6u ||
                                   (dr >= 2u && dr <= 4u && dc >= 2u && dc <= 4u));
                const size_t idx = static_cast<size_t>(r0 + dr) * dim + (c0 + dc);
                is_func[idx] = 1u;
                if (opt_grid != nullptr && dark) {
                    opt_grid[idx] = 1u;
                }
            }
        }
    };

    // Reserve 3 9x8 / 8x9 finder + separator + format areas
    for (uint32_t r = 0u; r < 9u; ++r) {
        for (uint32_t c = 0u; c < 9u; ++c) {
            is_func[static_cast<size_t>(r) * dim + c] = 1u;
        }
    }
    for (uint32_t r = 0u; r < 9u; ++r) {
        for (uint32_t c = dim - 8u; c < dim; ++c) {
            is_func[static_cast<size_t>(r) * dim + c] = 1u;
        }
    }
    for (uint32_t r = dim - 8u; r < dim; ++r) {
        for (uint32_t c = 0u; c < 9u; ++c) {
            is_func[static_cast<size_t>(r) * dim + c] = 1u;
        }
    }
    paint_finder(0u, 0u);
    paint_finder(0u, dim - 7u);
    paint_finder(dim - 7u, 0u);

    // Timing lines (row 6, col 6)
    for (uint32_t i = 8u; i + 8u < dim; ++i) {
        is_func[6u * dim + i] = 1u;
        is_func[static_cast<size_t>(i) * dim + 6u] = 1u;
        if (opt_grid != nullptr && (i & 1u) == 0u) {
            opt_grid[6u * dim + i] = 1u;
            opt_grid[static_cast<size_t>(i) * dim + 6u] = 1u;
        }
    }

    // Dark module at (4 * V + 9, 8) = (dim - 8, 8)
    is_func[static_cast<size_t>(dim - 8u) * dim + 8u] = 1u;
    if (opt_grid != nullptr) {
        opt_grid[static_cast<size_t>(dim - 8u) * dim + 8u] = 1u;
    }

    // Version blocks (V >= 7)
    if (version >= 7u) {
        for (uint32_t r = 0u; r < 6u; ++r) {
            for (uint32_t c = dim - 11u; c < dim - 8u; ++c) {
                is_func[static_cast<size_t>(r) * dim + c] = 1u;
            }
        }
        for (uint32_t r = dim - 11u; r < dim - 8u; ++r) {
            for (uint32_t c = 0u; c < 6u; ++c) {
                is_func[static_cast<size_t>(r) * dim + c] = 1u;
            }
        }
    }

    // Alignment patterns
    uint32_t k_al = 0u;
    while (k_al < 7u && kQrAlignCenters[version - 1u][k_al] != 0u) {
        ++k_al;
    }
    for (uint32_t ir = 0u; ir < k_al; ++ir) {
        const uint32_t ar = kQrAlignCenters[version - 1u][ir];
        for (uint32_t ic = 0u; ic < k_al; ++ic) {
            if ((ir == 0u && ic == 0u) ||
                (ir == 0u && ic + 1u == k_al) ||
                (ir + 1u == k_al && ic == 0u)) {
                continue;
            }
            const uint32_t ac = kQrAlignCenters[version - 1u][ic];
            for (int dr = -2; dr <= 2; ++dr) {
                for (int dc = -2; dc <= 2; ++dc) {
                    const uint32_t rr = static_cast<uint32_t>(static_cast<int>(ar) + dr);
                    const uint32_t cc = static_cast<uint32_t>(static_cast<int>(ac) + dc);
                    const size_t idx = static_cast<size_t>(rr) * dim + cc;
                    is_func[idx] = 1u;
                    if (opt_grid != nullptr) {
                        const bool dark = (dr == -2 || dr == 2 || dc == -2 || dc == 2 || (dr == 0 && dc == 0));
                        opt_grid[idx] = dark ? 1u : 0u;
                    }
                }
            }
        }
    }
}

// Paint ISO/IEC 18004 Annex C Format Information (BCH(15,5), gen 0x537, mask 0x5412) and
// Annex D Version Information (V7..V40, BCH(18,6), gen 0x1F25) into both standard copies.
static void paint_qr_format_and_version(
    uint32_t version,
    uint32_t ec_level,
    uint32_t mask_pattern,
    uint8_t *grid) noexcept {
    const uint32_t dim = 17u + 4u * version;
    static constexpr uint8_t kQrEcFmtBits[4] = { 1u, 0u, 3u, 2u }; // L=01, M=00, Q=11, H=10
    const uint32_t data5 = (static_cast<uint32_t>(kQrEcFmtBits[ec_level & 3u]) << 3u) | (mask_pattern & 7u);
    uint32_t rem10 = data5 << 10u;
    for (int bit = 14; bit >= 10; --bit) {
        if (((rem10 >> static_cast<uint32_t>(bit)) & 1u) != 0u) {
            rem10 ^= (0x537u << static_cast<uint32_t>(bit - 10));
        }
    }
    const uint32_t fmt15 = ((data5 << 10u) ^ rem10) ^ 0x5412u;
    auto fbit = [&](uint32_t k) noexcept -> uint8_t {
        return static_cast<uint8_t>((fmt15 >> k) & 1u);
    };

    // Copy 1: top-left around finder & timing row/col 6
    grid[8u * dim + 0u] = fbit(14u);
    grid[8u * dim + 1u] = fbit(13u);
    grid[8u * dim + 2u] = fbit(12u);
    grid[8u * dim + 3u] = fbit(11u);
    grid[8u * dim + 4u] = fbit(10u);
    grid[8u * dim + 5u] = fbit(9u);
    grid[8u * dim + 7u] = fbit(8u);
    grid[8u * dim + 8u] = fbit(7u);
    grid[7u * dim + 8u] = fbit(6u);
    grid[5u * dim + 8u] = fbit(5u);
    grid[4u * dim + 8u] = fbit(4u);
    grid[3u * dim + 8u] = fbit(3u);
    grid[2u * dim + 8u] = fbit(2u);
    grid[1u * dim + 8u] = fbit(1u);
    grid[0u * dim + 8u] = fbit(0u);

    // Copy 2: bottom-left col 8 (MSB bits 14..8) + top-right row 8 (LSB bits 7..0)
    for (uint32_t i = 0u; i < 7u; ++i) {
        grid[static_cast<size_t>(dim - 1u - i) * dim + 8u] = fbit(14u - i);
    }
    for (uint32_t i = 0u; i < 8u; ++i) {
        grid[8u * dim + (dim - 8u + i)] = fbit(7u - i);
    }

    if (version >= 7u) {
        uint32_t rem12 = version << 12u;
        for (int bit = 17; bit >= 12; --bit) {
            if (((rem12 >> static_cast<uint32_t>(bit)) & 1u) != 0u) {
                rem12 ^= (0x1F25u << static_cast<uint32_t>(bit - 12));
            }
        }
        const uint32_t ver18 = (version << 12u) ^ rem12;
        for (uint32_t i = 0u; i < 18u; ++i) {
            const uint8_t vb = static_cast<uint8_t>((ver18 >> i) & 1u);
            const uint32_t a = dim - 11u + (i % 3u);
            const uint32_t b = i / 3u;
            grid[static_cast<size_t>(a) * dim + b] = vb; // bottom-left 3x6
            grid[static_cast<size_t>(b) * dim + a] = vb; // top-right 6x3
        }
    }
}

// Build division-free codeword-to-block destination table:
// entry = (is_group2 << 31) | (byte_offset_within_group * 8).
static void build_cw_bit_route_table(
    const bobcat_qr_model2_geometry_t &g,
    uint32_t *out_cw_bit_off) noexcept {
    size_t cw_idx = 0u;
    for (uint32_t pos = 0u; pos < g.group1_k; ++pos) {
        for (uint32_t b = 0u; b < g.group1_blocks; ++b) {
            out_cw_bit_off[cw_idx++] = (b * g.group1_n + pos) * 8u;
        }
        for (uint32_t b2 = 0u; b2 < g.group2_blocks; ++b2) {
            out_cw_bit_off[cw_idx++] = 0x80000000u | ((b2 * g.group2_n + pos) * 8u);
        }
    }
    for (uint32_t b2 = 0u; b2 < g.group2_blocks; ++b2) {
        out_cw_bit_off[cw_idx++] = 0x80000000u | ((b2 * g.group2_n + g.group1_k) * 8u);
    }
    for (uint32_t pcol = 0u; pcol < g.parity_bytes; ++pcol) {
        const uint32_t pos1 = g.group1_k + pcol;
        const uint32_t pos2 = g.group2_k + pcol;
        for (uint32_t b = 0u; b < g.group1_blocks; ++b) {
            out_cw_bit_off[cw_idx++] = (b * g.group1_n + pos1) * 8u;
        }
        for (uint32_t b2 = 0u; b2 < g.group2_blocks; ++b2) {
            out_cw_bit_off[cw_idx++] = 0x80000000u | ((b2 * g.group2_n + pos2) * 8u);
        }
    }
}

static inline int16_t load_unaligned_qr_i16(const uint8_t *p) noexcept {
    int16_t v = 0;
    memcpy(&v, p, sizeof(v));
    return v;
}

// Pure-integer outward-rounded (conservative floor) of 65536 * log2(2^(g / 65536) - 1) for g >= 1.
static int64_t log2_expm1_lo_q16(int64_t g_q16) noexcept {
    if (g_q16 <= 0) {
        return BOBCAT_LOG_ZERO;
    }
    if (g_q16 >= int64_t{48} * int64_t{65536}) {
        return g_q16 - int64_t{1};
    }
    const uint64_t g = static_cast<uint64_t>(g_q16);
    const uint32_t q = static_cast<uint32_t>(g >> 16u);
    const uint64_t r = g & 0xFFFFULL;

    static constexpr uint64_t kOneQ60 = uint64_t{1} << 60u;
    static constexpr uint64_t kLn2FloorQ60 = 799121330902612098ULL; // floor(2^60 * ln(2))
    static constexpr U128 kRoundUpQ60 = { kOneQ60 - 1ULL, 0ULL };

    uint64_t exp_neg_r_hi_q60 = kOneQ60;
    if (r != 0ULL) {
        const uint64_t y_lo_q60 = u128_shr_to_u64(u128_mul64(kLn2FloorQ60, r), 16u);
        uint64_t acc_q60 = kOneQ60;
        uint64_t term_lo_q60 = kOneQ60;
        uint64_t term_hi_q60 = kOneQ60;
        for (uint32_t m = 1u; m <= 16u; ++m) {
            const U128 p_lo = u128_mul64(term_lo_q60, y_lo_q60);
            const uint64_t num_lo = u128_shr_to_u64(p_lo, 60u);
            term_lo_q60 = num_lo / m;

            const U128 p_hi = u128_add(u128_mul64(term_hi_q60, y_lo_q60), kRoundUpQ60);
            const uint64_t num_hi = u128_shr_to_u64(p_hi, 60u);
            term_hi_q60 = (num_hi + m - 1u) / m;

            if ((m & 1u) != 0u) {
                acc_q60 -= term_lo_q60;
            } else {
                acc_q60 += term_hi_q60;
            }
        }
        exp_neg_r_hi_q60 = (acc_q60 > kOneQ60) ? kOneQ60 : acc_q60;
    }

    const uint64_t u_hi_q60 = (q == 0u)
        ? exp_neg_r_hi_q60
        : ((exp_neg_r_hi_q60 + ((uint64_t{1} << q) - 1ULL)) >> q);
    if (u_hi_q60 >= kOneQ60) {
        return BOBCAT_LOG_ZERO;
    }
    const uint64_t diff_lo_q60 = kOneQ60 - u_hi_q60;

    const uint32_t msb = 63u - clz64(diff_lo_q60);
    const int64_t int_part = static_cast<int64_t>(msb) - int64_t{60};
    uint64_t m_q60 = diff_lo_q60 << (60u - msb);
    static constexpr uint64_t kTwoQ60 = uint64_t{1} << 61u;
    uint32_t frac = 0u;
    for (int bit = 15; bit >= 0; --bit) {
        const uint64_t sq_lo = u128_shr_to_u64(u128_mul64(m_q60, m_q60), 60u);
        if (sq_lo >= kTwoQ60) {
            frac |= (1u << static_cast<uint32_t>(bit));
            m_q60 = sq_lo >> 1u;
        } else {
            m_q60 = sq_lo;
        }
    }
    return g_q16 + int_part * int64_t{65536} + static_cast<int64_t>(frac);
}

static uint32_t ceil_log2_blocks_u32(uint32_t v) noexcept {
    if (v <= 1u) {
        return 0u;
    }
    return 64u - clz64(static_cast<uint64_t>(v - 1u));
}

static inline int64_t sat_add_i64(int64_t a, int64_t b) noexcept {
    if (b > 0 && a > INT64_MAX - b) {
        return INT64_MAX;
    }
    if (b < 0 && a < INT64_MIN - b) {
        return INT64_MIN;
    }
    return a + b;
}

static inline int64_t sat_gap_i64(int64_t hi, int64_t lo) noexcept {
    const uint64_t diff = static_cast<uint64_t>(hi) - static_cast<uint64_t>(lo);
    return (diff > static_cast<uint64_t>(INT64_MAX)) ? INT64_MAX : static_cast<int64_t>(diff);
}

static inline int32_t read_qr_grid_llr(
    const uint8_t *raw_src,
    const int8_t *src8,
    uint32_t width,
    size_t idx) noexcept {
    return (width == 16u)
        ? static_cast<int32_t>(load_unaligned_qr_i16(raw_src + idx * 2u))
        : static_cast<int32_t>(src8[idx]);
}

// Extract 64 disjoint top-left 8x8 finder + white-separator LLRs sign-normalized to all-zeros
// (+LLR = agrees with ISO/IEC 18004 finder module, -LLR = disagrees). Disjoint from BCH(15,5)
// format strips, BCH(18,6) version blocks, and all RS data/parity codewords.
static void extract_qr_finder_ref_llrs(
    const uint8_t *raw_src,
    const int8_t *src8,
    uint32_t width,
    uint32_t dim,
    int16_t *out_i16,
    int8_t *out_i8,
    bool *out_clamped) noexcept {
    size_t k = 0u;
    for (uint32_t r = 0u; r < 8u; ++r) {
        for (uint32_t c = 0u; c < 8u; ++c) {
            const bool dark =
                (r < 7u && c < 7u) &&
                (r == 0u || r == 6u || c == 0u || c == 6u ||
                 (r >= 2u && r <= 4u && c >= 2u && c <= 4u));
            int32_t v = read_qr_grid_llr(raw_src, src8, width, static_cast<size_t>(r) * dim + c);
            if (dark) {
                if (width == 16u && v == -32768) {
                    v = 32767;
                    *out_clamped = true;
                } else if (width == 8u && v == -128) {
                    v = 127;
                    *out_clamped = true;
                } else {
                    v = -v;
                }
            }
            if (width == 16u) {
                out_i16[k] = static_cast<int16_t>(v);
            } else {
                out_i8[k] = static_cast<int8_t>(v);
            }
            ++k;
        }
    }
}

// Extract both MSB-first 15-bit format strips (30 LLRs total) matching BOBCAT_SHORT_QR_FORMAT (copies=2).
static void extract_qr_format_llrs(
    const uint8_t *raw_src,
    const int8_t *src8,
    uint32_t width,
    uint32_t dim,
    int16_t *out_i16,
    int8_t *out_i8) noexcept {
    static constexpr uint8_t kCopy1R[15] = { 8, 8, 8, 8, 8, 8, 8, 8, 7, 5, 4, 3, 2, 1, 0 };
    static constexpr uint8_t kCopy1C[15] = { 0, 1, 2, 3, 4, 5, 7, 8, 8, 8, 8, 8, 8, 8, 8 };
    for (uint32_t j = 0u; j < 15u; ++j) {
        const int32_t lane_word_1 = read_qr_grid_llr(
            raw_src, src8, width, static_cast<size_t>(kCopy1R[j]) * dim + kCopy1C[j]);
        const size_t idx2 = (j < 7u)
            ? (static_cast<size_t>(dim - 1u - j) * dim + 8u)
            : (8u * dim + (dim - 8u + (j - 7u)));
        const int32_t lane_word_2 = read_qr_grid_llr(raw_src, src8, width, idx2);
        if (width == 16u) {
            out_i16[j] = static_cast<int16_t>(lane_word_1);
            out_i16[15u + j] = static_cast<int16_t>(lane_word_2);
        } else {
            out_i8[j] = static_cast<int8_t>(lane_word_1);
            out_i8[15u + j] = static_cast<int8_t>(lane_word_2);
        }
    }
}

// Extract both MSB-first 18-bit version blocks (36 LLRs total) matching BOBCAT_SHORT_QR_VERSION (copies=2).
static void extract_qr_version_llrs(
    const uint8_t *raw_src,
    const int8_t *src8,
    uint32_t width,
    uint32_t dim,
    int16_t *out_i16,
    int8_t *out_i8) noexcept {
    for (uint32_t j = 0u; j < 18u; ++j) {
        const uint32_t bit = 17u - j;
        const uint32_t a = dim - 11u + (bit % 3u);
        const uint32_t b = bit / 3u;
        const int32_t lane_word_1 = read_qr_grid_llr(raw_src, src8, width, static_cast<size_t>(a) * dim + b);
        const int32_t lane_word_2 = read_qr_grid_llr(raw_src, src8, width, static_cast<size_t>(b) * dim + a);
        if (width == 16u) {
            out_i16[j] = static_cast<int16_t>(lane_word_1);
            out_i16[18u + j] = static_cast<int16_t>(lane_word_2);
        } else {
            out_i8[j] = static_cast<int8_t>(lane_word_1);
            out_i8[18u + j] = static_cast<int8_t>(lane_word_2);
        }
    }
}

static bobcat_status_t compute_qr_geometry_and_rs_params(
    const bobcat_qr_model2_params_t *p,
    bobcat_qr_model2_geometry_t *out_geom,
    bobcat_rs1b_params_t *out_rs1,
    bobcat_rs1b_params_t *out_rs2) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_qr_model2_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(p, sizeof(*p))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (p->flags != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->version < 1u || p->version > 40u) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (p->ec_level > static_cast<uint32_t>(BOBCAT_QR_EC_H) ||
        p->input_kind > static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS) ||
        p->mask_pattern > 7u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t eff_soft = (p->soft_mode == 0u)
        ? static_cast<uint32_t>(BOBCAT_RS_GMD_CHASE)
        : p->soft_mode;
    if (eff_soft != static_cast<uint32_t>(BOBCAT_RS_GMD_CHASE) &&
        eff_soft != static_cast<uint32_t>(BOBCAT_RS_GRAY_CHASE2)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const uint32_t v = p->version;
    const uint32_t dim = 17u + 4u * v;
    const uint32_t raw_mods = kQrRawCap.raw_modules[v - 1u];
    const size_t total_cw = static_cast<size_t>(raw_mods >> 3u);
    const uint32_t rem_bits = raw_mods & 7u;

    const QrTable9Pair t9 = kQrTable9[v - 1u][p->ec_level];
    const uint32_t r_ec = t9.parity_bytes;
    const uint32_t b_tot = t9.total_blocks;
    const size_t data_bytes = total_cw - static_cast<size_t>(b_tot) * static_cast<size_t>(r_ec);
    const uint32_t k1 = static_cast<uint32_t>(data_bytes / b_tot);
    const uint32_t g2 = static_cast<uint32_t>(data_bytes % b_tot);
    const uint32_t g1 = b_tot - g2;
    const uint32_t n1 = k1 + r_ec;
    const uint32_t k2 = (g2 > 0u) ? (k1 + 1u) : 0u;
    const uint32_t n2 = (g2 > 0u) ? (n1 + 1u) : 0u;

    bobcat_rs1b_params_t rs1{};
    rs1.n = n1;
    rs1.k = k1;
    rs1.polynomial = 0x11Du;
    rs1.fcr = 0u;
    rs1.prim = 1u;
    rs1.basis = BOBCAT_BASIS_POLY;
    rs1.soft_mode = eff_soft;

    size_t ws1 = 0u, ws2 = 0u;
    bobcat_status_t st = bobcat_rs1b_workspace_bytes(&rs1, g1, &ws1);
    if (st != BOBCAT_OK) {
        return st;
    }

    bobcat_rs1b_params_t rs2 = rs1;
    if (g2 > 0u) {
        rs2.n = n2;
        rs2.k = k2;
        st = bobcat_rs1b_workspace_bytes(&rs2, g2, &ws2);
        if (st != BOBCAT_OK) {
            return st;
        }
    }

    const size_t max_rs_ws = (ws2 > ws1) ? ws2 : ws1;
    // Extra arena staging: 256 B diag head + 32 KiB function map + 64 KiB deinterleaved LLRs +
    // 16 KiB block codeword/data staging + 16 KiB rx/report descriptors = 131,072 B cushion, 64 KiB aligned.
    const size_t total_ws = ((max_rs_ws + 131072u) + 65535u) & ~size_t{65535u};

    bobcat_qr_model2_geometry_t g{};
    g.dimension = dim;
    g.total_blocks = b_tot;
    g.group1_blocks = g1;
    g.group2_blocks = g2;
    g.group1_n = n1;
    g.group1_k = k1;
    g.group2_n = n2;
    g.group2_k = k2;
    g.parity_bytes = r_ec;
    g.remainder_bits = rem_bits;
    g.total_codewords = total_cw;
    g.data_bytes = data_bytes;
    g.expected_llr_count = (p->input_kind == static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS))
        ? (static_cast<size_t>(dim) * dim)
        : (total_cw * 8u);
    g.workspace_bytes = total_ws;

    if (out_geom != nullptr) *out_geom = g;
    if (out_rs1 != nullptr) *out_rs1 = rs1;
    if (out_rs2 != nullptr) *out_rs2 = rs2;
    return BOBCAT_OK;
}

} // namespace

bobcat_status_t qr_model2_geometry_entry(
    const bobcat_qr_model2_params_t *p,
    bobcat_qr_model2_geometry_t *out) noexcept {
    if (out == nullptr || !is_aligned_ptr(out, alignof(bobcat_qr_model2_geometry_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(out, sizeof(*out))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (ranges_overlap(p, (p != nullptr ? sizeof(*p) : 0u), out, sizeof(*out))) {
        return BOBCAT_ERR_OVERLAP;
    }
    bobcat_qr_model2_geometry_t g{};
    const bobcat_status_t st = compute_qr_geometry_and_rs_params(p, &g, nullptr, nullptr);
    if (st != BOBCAT_OK) {
        return st;
    }
    *out = g;
    return BOBCAT_OK;
}

bobcat_status_t qr_model2_encode_entry(
    const bobcat_context_t *ctx,
    const bobcat_qr_model2_params_t *p,
    bobcat_ro_t data,
    bobcat_rw_t workspace,
    bobcat_rw_t output) noexcept {
    bobcat_status_t st = validate_context(ctx);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.data == nullptr || workspace.data == nullptr || output.data == nullptr) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(data.data, data.bytes) ||
        !span_address_valid(workspace.data, workspace.bytes) ||
        !span_address_valid(output.data, output.bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    bobcat_qr_model2_geometry_t g{};
    bobcat_rs1b_params_t rs1{}, rs2{};
    st = compute_qr_geometry_and_rs_params(p, &g, &rs1, &rs2);
    if (st != BOBCAT_OK) {
        return st;
    }
    const SpanRef spans[5] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { data.data, data.bytes, false },
        { workspace.data, workspace.bytes, true },
        { output.data, output.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 5u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (data.bytes != g.data_bytes) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const size_t req_out = (p->input_kind == static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS))
        ? (static_cast<size_t>(g.dimension) * g.dimension)
        : g.total_codewords;
    if (output.bytes < req_out) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    st = validate_workspace_span(workspace, g.workspace_bytes);
    if (st != BOBCAT_OK) {
        return st;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    const size_t g1_cw_bytes = static_cast<size_t>(g.group1_blocks) * g.group1_n;
    const size_t g2_cw_bytes = static_cast<size_t>(g.group2_blocks) * g.group2_n;
    uint8_t *g1_cws = arena.alloc_array<uint8_t>(g1_cw_bytes > 0u ? g1_cw_bytes : 1u);
    uint8_t *g2_cws = arena.alloc_array<uint8_t>(g2_cw_bytes > 0u ? g2_cw_bytes : 1u);
    uint8_t *interleaved = arena.alloc_array<uint8_t>(g.total_codewords);
    uint8_t *func_map = arena.alloc_array<uint8_t>(static_cast<size_t>(g.dimension) * g.dimension);
    uint8_t *grid_buf = (p->input_kind == static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS))
        ? arena.alloc_array<uint8_t>(static_cast<size_t>(g.dimension) * g.dimension)
        : nullptr;
    if (g1_cws == nullptr || g2_cws == nullptr || interleaved == nullptr || func_map == nullptr ||
        (p->input_kind == static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS) && grid_buf == nullptr)) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    // Sub-workspace for bobcat_rs1b_encode (64-byte aligned!)
    const size_t sub_off = (arena.mark() + 63u) & ~size_t{63u};
    if (sub_off >= workspace.bytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    bobcat_rw_t sub_ws{
        static_cast<uint8_t *>(workspace.data) + sub_off,
        workspace.bytes - sub_off
    };

    const uint8_t *in_bytes = static_cast<const uint8_t *>(data.data);
    const size_t g1_msg_bytes = static_cast<size_t>(g.group1_blocks) * g.group1_k;
    const size_t g2_msg_bytes = static_cast<size_t>(g.group2_blocks) * g.group2_k;

    st = bobcat_rs1b_encode(
        ctx, &rs1, g.group1_blocks, { in_bytes, g1_msg_bytes }, sub_ws, { g1_cws, g1_cw_bytes });
    if (st != BOBCAT_OK) {
        return st;
    }
    if (g.group2_blocks > 0u) {
        st = bobcat_rs1b_encode(
            ctx, &rs2, g.group2_blocks, { in_bytes + g1_msg_bytes, g2_msg_bytes }, sub_ws, { g2_cws, g2_cw_bytes });
        if (st != BOBCAT_OK) {
            return st;
        }
    }

    {
        size_t cw_idx = 0u;
        for (uint32_t pos = 0u; pos < g.group1_k; ++pos) {
            for (uint32_t b = 0u; b < g.group1_blocks; ++b) {
                interleaved[cw_idx++] = g1_cws[static_cast<size_t>(b) * g.group1_n + pos];
            }
            for (uint32_t b2 = 0u; b2 < g.group2_blocks; ++b2) {
                interleaved[cw_idx++] = g2_cws[static_cast<size_t>(b2) * g.group2_n + pos];
            }
        }
        for (uint32_t b2 = 0u; b2 < g.group2_blocks; ++b2) {
            interleaved[cw_idx++] = g2_cws[static_cast<size_t>(b2) * g.group2_n + g.group1_k];
        }
        for (uint32_t pcol = 0u; pcol < g.parity_bytes; ++pcol) {
            const uint32_t pos1 = g.group1_k + pcol;
            const uint32_t pos2 = g.group2_k + pcol;
            for (uint32_t b = 0u; b < g.group1_blocks; ++b) {
                interleaved[cw_idx++] = g1_cws[static_cast<size_t>(b) * g.group1_n + pos1];
            }
            for (uint32_t b2 = 0u; b2 < g.group2_blocks; ++b2) {
                interleaved[cw_idx++] = g2_cws[static_cast<size_t>(b2) * g.group2_n + pos2];
            }
        }
    }

    if (p->input_kind == static_cast<uint32_t>(BOBCAT_QR_INPUT_CODEWORD_LLRS)) {
        memcpy(output.data, interleaved, g.total_codewords);
        return BOBCAT_OK;
    }

    // Place interleaved bits + remainder 0-bits onto dim x dim QR grid with mask_pattern XOR
    build_qr_function_map(p->version, func_map, grid_buf);
    paint_qr_format_and_version(p->version, p->ec_level, p->mask_pattern, grid_buf);
    const uint32_t dim = g.dimension;
    const size_t total_data_bits = g.total_codewords * 8u;
    size_t bit_cursor = 0u;
    bool upward = true;

    for (int col = static_cast<int>(dim) - 1; col > 0; col -= 2) {
        if (col == 6) {
            col = 5; // Skip vertical timing column 6
        }
        for (uint32_t step = 0u; step < dim; ++step) {
            const uint32_t r = upward ? (dim - 1u - step) : step;
            for (int dc = 0; dc < 2; ++dc) {
                const uint32_t c = static_cast<uint32_t>(col - dc);
                const size_t idx = static_cast<size_t>(r) * dim + c;
                if (func_map[idx] != 0u) {
                    continue;
                }
                uint32_t bit = 0u;
                if (bit_cursor < total_data_bits) {
                    bit = (static_cast<uint32_t>(interleaved[bit_cursor >> 3u]) >>
                           (7u - static_cast<uint32_t>(bit_cursor & 7u))) & 1u;
                }
                ++bit_cursor;
                if (qr_mask_bit(p->mask_pattern, r, c)) {
                    bit ^= 1u;
                }
                grid_buf[idx] = static_cast<uint8_t>(bit);
            }
        }
        upward = !upward;
    }

    memcpy(output.data, grid_buf, req_out);
    return BOBCAT_OK;
}

bobcat_status_t qr_model2_decode_soft_entry(
    const bobcat_context_t *ctx,
    const bobcat_qr_model2_params_t *p,
    const bobcat_rx_t *rx,
    bobcat_rw_t workspace,
    bobcat_rw_t data,
    bobcat_soft_result_t *aggregate_report) noexcept {
    const KernelTable *core_tbl = nullptr;
    bobcat_status_t st = validate_context(ctx, &core_tbl);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx == nullptr || !is_aligned_ptr(rx, alignof(bobcat_rx_t)) ||
        workspace.data == nullptr || data.data == nullptr ||
        aggregate_report == nullptr || !is_aligned_ptr(aggregate_report, alignof(bobcat_soft_result_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(rx, sizeof(*rx)) ||
        !span_address_valid(workspace.data, workspace.bytes) ||
        !span_address_valid(data.data, data.bytes) ||
        !span_address_valid(aggregate_report, sizeof(*aggregate_report))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if (rx->policy == nullptr || !is_aligned_ptr(rx->policy, alignof(bobcat_verify_policy_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(rx->policy, sizeof(*rx->policy))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    st = validate_policy(rx->policy);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (rx->data.data == nullptr || (rx->data.width != 8u && rx->data.width != 16u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->reference.count > BOBCAT_MAX_OBSERVATIONS) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (rx->reference.count == 0u) {
        if (rx->reference.data != nullptr || rx->reference.width != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        if (rx->reference.data == nullptr || (rx->reference.width != 8u && rx->reference.width != 16u)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    st = validate_workspace_span(workspace, 64u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_qr_model2_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(p, sizeof(*p))) {
        return BOBCAT_ERR_OVERFLOW;
    }

    size_t data_llr_bytes = 0u;
    size_t ref_llr_bytes = 0u;
    if (!checked_llr_span_bytes(rx->data, &data_llr_bytes) ||
        !checked_llr_span_bytes(rx->reference, &ref_llr_bytes)) {
        return BOBCAT_ERR_OVERFLOW;
    }
    const SpanRef spans[8] = {
        { ctx, sizeof(*ctx), false },
        { p, sizeof(*p), false },
        { rx, sizeof(*rx), false },
        { rx->policy, sizeof(*rx->policy), false },
        { rx->data.data, data_llr_bytes, false },
        { rx->reference.data, ref_llr_bytes, false },
        { workspace.data, workspace.bytes, true },
        { data.data, data.bytes, true },
    };
    st = check_no_writable_overlaps(spans, 8u);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (ranges_overlap(workspace.data, workspace.bytes, aggregate_report, sizeof(*aggregate_report)) ||
        ranges_overlap(data.data, data.bytes, aggregate_report, sizeof(*aggregate_report)) ||
        ranges_overlap(ctx, sizeof(*ctx), aggregate_report, sizeof(*aggregate_report)) ||
        ranges_overlap(p, sizeof(*p), aggregate_report, sizeof(*aggregate_report)) ||
        ranges_overlap(rx, sizeof(*rx), aggregate_report, sizeof(*aggregate_report)) ||
        ranges_overlap(rx->policy, sizeof(*rx->policy), aggregate_report, sizeof(*aggregate_report)) ||
        ranges_overlap(rx->data.data, data_llr_bytes, aggregate_report, sizeof(*aggregate_report)) ||
        ranges_overlap(rx->reference.data, ref_llr_bytes, aggregate_report, sizeof(*aggregate_report))) {
        return BOBCAT_ERR_OVERLAP;
    }
    st = check_rx_data_ref_disjoint(*rx);
    if (st != BOBCAT_OK) {
        return st;
    }

    if ((p->flags & ~static_cast<uint32_t>(BOBCAT_QR_FLAG_AUTO_FORMAT)) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->input_kind > static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t eff_soft = (p->soft_mode == 0u)
        ? static_cast<uint32_t>(BOBCAT_RS_GMD_CHASE)
        : p->soft_mode;
    if (eff_soft != static_cast<uint32_t>(BOBCAT_RS_GMD_CHASE) &&
        eff_soft != static_cast<uint32_t>(BOBCAT_RS_GRAY_CHASE2)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    const bool auto_version = (p->version == 0u);
    const bool auto_format = ((p->flags & static_cast<uint32_t>(BOBCAT_QR_FLAG_AUTO_FORMAT)) != 0u);
    if ((auto_version || auto_format) &&
        p->input_kind != static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!auto_version && p->version > 40u) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (!auto_format &&
        (p->ec_level > static_cast<uint32_t>(BOBCAT_QR_EC_H) || p->mask_pattern > 7u)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    uint32_t eff_version = p->version;
    if (auto_version) {
        for (uint32_t vc = 1u; vc <= 40u; ++vc) {
            const size_t d = static_cast<size_t>(17u + 4u * vc);
            if (d * d == rx->data.count) {
                eff_version = vc;
                break;
            }
        }
        if (eff_version == 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    if (workspace.bytes < BOBCAT_QR_MAX_WORKSPACE_BYTES) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (p->input_kind == static_cast<uint32_t>(BOBCAT_QR_INPUT_GRID_LLRS)) {
        const size_t exp_grid = static_cast<size_t>(17u + 4u * eff_version) * (17u + 4u * eff_version);
        if (rx->data.count != exp_grid) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    }

    const bool verify_ver_hdr = (auto_version && eff_version >= 7u);
    const uint32_t hdr_expected = (verify_ver_hdr ? 1u : 0u) + (auto_format ? 1u : 0u);
    const uint32_t max_rs_blocks = auto_format
        ? static_cast<uint32_t>(kQrTable9[eff_version - 1u][BOBCAT_QR_EC_H].total_blocks)
        : static_cast<uint32_t>(kQrTable9[eff_version - 1u][p->ec_level].total_blocks);

    bobcat_verify_policy_t eff_pol = *rx->policy;
    if (auto_version || auto_format) {
        const uint32_t min_joint_looks = max_rs_blocks + hdr_expected;
        if (eff_pol.looks < min_joint_looks) {
            eff_pol.looks = min_joint_looks;
        }
    }

    clear_workspace_diag(workspace);

    uint32_t eff_ec_level = p->ec_level;
    uint32_t eff_mask_pattern = p->mask_pattern;
    bobcat_soft_result_t hdr_reps[2]{};
    uint32_t hdr_rep_cnt = 0u;
    bool finder_ref_clamped = false;

    if (verify_ver_hdr || auto_format) {
        const uint32_t dim = 17u + 4u * eff_version;
        const uint8_t *raw_hdr = static_cast<const uint8_t *>(rx->data.data);
        const int8_t *src8_hdr = (rx->data.width == 8u) ? static_cast<const int8_t *>(rx->data.data) : nullptr;

        alignas(64) int16_t finder_i16[64];
        alignas(64) int8_t finder_i8[64];
        bobcat_llr_t hdr_ref = rx->reference;
        if (hdr_ref.count == 0u) {
            extract_qr_finder_ref_llrs(
                raw_hdr, src8_hdr, rx->data.width, dim, finder_i16, finder_i8, &finder_ref_clamped);
            hdr_ref = (rx->data.width == 16u)
                ? bobcat_llr_i16(finder_i16, 64u)
                : bobcat_llr_i8(finder_i8, 64u);
        }

        bobcat_rw_t hdr_ws{
            static_cast<uint8_t *>(workspace.data) + 256u,
            workspace.bytes - 256u
        };

        if (verify_ver_hdr) {
            alignas(64) int16_t ver_i16[36];
            alignas(64) int8_t ver_i8[36];
            extract_qr_version_llrs(raw_hdr, src8_hdr, rx->data.width, dim, ver_i16, ver_i8);
            bobcat_rx_t ver_rx{};
            ver_rx.data = (rx->data.width == 16u)
                ? bobcat_llr_i16(ver_i16, 36u)
                : bobcat_llr_i8(ver_i8, 36u);
            ver_rx.reference = hdr_ref;
            ver_rx.policy = &eff_pol;

            bobcat_golay_short_params_t ver_p{};
            ver_p.profile = BOBCAT_SHORT_QR_VERSION;
            ver_p.algorithm = BOBCAT_SHORT_ML;
            ver_p.copies = 2u;

            uint8_t ver_out = 0u;
            bobcat_soft_result_t ver_rep{};
            st = golay::golay_short_decode_soft_entry(
                ctx, &ver_p, &ver_rx, hdr_ws, { &ver_out, 1u }, &ver_rep);
            if (st != BOBCAT_OK) {
                bobcat_soft_result_t sub_diag{};
                if (bobcat_workspace_soft_diag({ hdr_ws.data, hdr_ws.bytes }, &sub_diag) == BOBCAT_OK) {
                    if (finder_ref_clamped) {
                        sub_diag.verify.flags |= BOBCAT_V_CLAMPED;
                    }
                    stage_workspace_soft_diag(workspace, sub_diag);
                }
                return st;
            }
            const uint32_t decoded_ver = static_cast<uint32_t>(ver_out >> 2u);
            if (decoded_ver != eff_version) {
                ver_rep.verify.accepted = 0u;
                ver_rep.verify.winner = BOBCAT_NO_INDEX;
                ver_rep.kind = 0u;
                if (finder_ref_clamped) {
                    ver_rep.verify.flags |= BOBCAT_V_CLAMPED;
                }
                stage_workspace_soft_diag(workspace, ver_rep);
                return BOBCAT_ERR_REJECTED_UNVERIFIED;
            }
            if (finder_ref_clamped) {
                ver_rep.verify.flags |= BOBCAT_V_CLAMPED;
            }
            hdr_reps[hdr_rep_cnt++] = ver_rep;
        }

        if (auto_format) {
            alignas(64) int16_t fmt_i16[30];
            alignas(64) int8_t fmt_i8[30];
            extract_qr_format_llrs(raw_hdr, src8_hdr, rx->data.width, dim, fmt_i16, fmt_i8);
            bobcat_rx_t fmt_rx{};
            fmt_rx.data = (rx->data.width == 16u)
                ? bobcat_llr_i16(fmt_i16, 30u)
                : bobcat_llr_i8(fmt_i8, 30u);
            fmt_rx.reference = hdr_ref;
            fmt_rx.policy = &eff_pol;

            bobcat_golay_short_params_t fmt_p{};
            fmt_p.profile = BOBCAT_SHORT_QR_FORMAT;
            fmt_p.algorithm = BOBCAT_SHORT_ML;
            fmt_p.copies = 2u;

            uint8_t fmt_out = 0u;
            bobcat_soft_result_t fmt_rep{};
            st = golay::golay_short_decode_soft_entry(
                ctx, &fmt_p, &fmt_rx, hdr_ws, { &fmt_out, 1u }, &fmt_rep);
            if (st != BOBCAT_OK) {
                bobcat_soft_result_t sub_diag{};
                if (bobcat_workspace_soft_diag({ hdr_ws.data, hdr_ws.bytes }, &sub_diag) == BOBCAT_OK) {
                    if (finder_ref_clamped) {
                        sub_diag.verify.flags |= BOBCAT_V_CLAMPED;
                    }
                    stage_workspace_soft_diag(workspace, sub_diag);
                }
                return st;
            }
            if (finder_ref_clamped) {
                fmt_rep.verify.flags |= BOBCAT_V_CLAMPED;
            }
            const uint32_t m5 = static_cast<uint32_t>(fmt_out >> 3u) & 0x1Fu;
            eff_ec_level = ((m5 >> 3u) & 3u) ^ 1u; // 01->L(0), 00->M(1), 11->Q(2), 10->H(3)
            eff_mask_pattern = m5 & 7u;
            hdr_reps[hdr_rep_cnt++] = fmt_rep;
        }
        clear_workspace_diag(workspace);
    }

    bobcat_qr_model2_params_t eff_p = *p;
    eff_p.version = eff_version;
    eff_p.ec_level = eff_ec_level;
    eff_p.mask_pattern = eff_mask_pattern;
    eff_p.soft_mode = eff_soft;
    eff_p.flags = 0u;

    bobcat_qr_model2_geometry_t g{};
    bobcat_rs1b_params_t rs1{}, rs2{};
    st = compute_qr_geometry_and_rs_params(&eff_p, &g, &rs1, &rs2);
    if (st != BOBCAT_OK) {
        return st;
    }
    if (workspace.bytes < g.workspace_bytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    if (rx->data.count != g.expected_llr_count) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (data.bytes < g.data_bytes) {
        return BOBCAT_ERR_BUFFER_TOO_SMALL;
    }
    if (!auto_version && !auto_format && rx->policy->looks < g.total_blocks) {
        return BOBCAT_ERR_CALIBRATION;
    }

    ArenaCursor arena{};
    if (!ArenaCursor::init(&arena, workspace)) {
        return BOBCAT_ERR_INTERNAL;
    }
    (void)arena.alloc_array<uint8_t>(256u);

    const size_t g1_cw_bytes = static_cast<size_t>(g.group1_blocks) * g.group1_n;
    const size_t g2_cw_bytes = static_cast<size_t>(g.group2_blocks) * g.group2_n;
    const size_t g1_bits = g1_cw_bytes * 8u;
    const size_t g2_bits = g2_cw_bytes * 8u;

    int16_t *g1_i16 = (rx->data.width == 16u) ? arena.alloc_array<int16_t>(g1_bits > 0u ? g1_bits : 1u) : nullptr;
    int16_t *g2_i16 = (rx->data.width == 16u) ? arena.alloc_array<int16_t>(g2_bits > 0u ? g2_bits : 1u) : nullptr;
    int8_t  *g1_i8  = (rx->data.width ==  8u) ? arena.alloc_array<int8_t>(g1_bits > 0u ? g1_bits : 1u) : nullptr;
    int8_t  *g2_i8  = (rx->data.width ==  8u) ? arena.alloc_array<int8_t>(g2_bits > 0u ? g2_bits : 1u) : nullptr;
    uint8_t *g1_dec = arena.alloc_array<uint8_t>(g1_cw_bytes > 0u ? g1_cw_bytes : 1u);
    uint8_t *g2_dec = arena.alloc_array<uint8_t>(g2_cw_bytes > 0u ? g2_cw_bytes : 1u);
    uint8_t *staged_data = arena.alloc_array<uint8_t>(g.data_bytes);
    uint8_t *func_map = arena.alloc_array<uint8_t>(static_cast<size_t>(g.dimension) * g.dimension);
    uint32_t *cw_bit_off = arena.alloc_array<uint32_t>(g.total_codewords);
    const uint32_t total_comp = g.total_blocks + hdr_rep_cnt;
    int64_t *err_tree = arena.alloc_array<int64_t>(total_comp);
    bobcat_rx_t *rx_arr = arena.alloc_array<bobcat_rx_t>(g.total_blocks);
    bobcat_soft_result_t *rep_arr = arena.alloc_array<bobcat_soft_result_t>(g.total_blocks);

    if (((rx->data.width == 16u) && (g1_i16 == nullptr || g2_i16 == nullptr)) ||
        ((rx->data.width ==  8u) && (g1_i8 == nullptr || g2_i8 == nullptr)) ||
        g1_dec == nullptr || g2_dec == nullptr || staged_data == nullptr ||
        func_map == nullptr || cw_bit_off == nullptr || err_tree == nullptr ||
        rx_arr == nullptr || rep_arr == nullptr) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }

    const size_t sub_off = (arena.mark() + 63u) & ~size_t{63u};
    if (sub_off >= workspace.bytes) {
        return BOBCAT_ERR_WORKSPACE_TOO_SMALL;
    }
    bobcat_rw_t sub_ws{
        static_cast<uint8_t *>(workspace.data) + sub_off,
        workspace.bytes - sub_off
    };

    build_cw_bit_route_table(g, cw_bit_off);
    bool grid_mask_clamped = false;
    const uint8_t *raw_src = static_cast<const uint8_t *>(rx->data.data);

    const size_t total_cw_bits = g.total_codewords * 8u;
    if (p->input_kind == static_cast<uint32_t>(BOBCAT_QR_INPUT_CODEWORD_LLRS)) {
        if (rx->data.width == 16u) {
            for (size_t cw_idx = 0u; cw_idx < g.total_codewords; ++cw_idx) {
                const uint32_t entry = cw_bit_off[cw_idx];
                int16_t *dst_ptr = ((entry & 0x80000000u) == 0u)
                    ? (g1_i16 + (entry & 0x7FFFFFFFu))
                    : (g2_i16 + (entry & 0x7FFFFFFFu));
                memcpy(dst_ptr, raw_src + cw_idx * 16u, 16u);
            }
        } else {
            for (size_t cw_idx = 0u; cw_idx < g.total_codewords; ++cw_idx) {
                const uint32_t entry = cw_bit_off[cw_idx];
                int8_t *dst_ptr = ((entry & 0x80000000u) == 0u)
                    ? (g1_i8 + (entry & 0x7FFFFFFFu))
                    : (g2_i8 + (entry & 0x7FFFFFFFu));
                memcpy(dst_ptr, raw_src + cw_idx * 8u, 8u);
            }
        }
    } else {
        build_qr_function_map(eff_p.version, func_map, nullptr);
        const uint32_t dim = g.dimension;
        const int8_t *src8 = (rx->data.width == 8u) ? static_cast<const int8_t *>(rx->data.data) : nullptr;
        size_t bit_cursor = 0u;
        bool upward = true;

        for (int col = static_cast<int>(dim) - 1; col > 0; col -= 2) {
            if (col == 6) {
                col = 5;
            }
            for (uint32_t step = 0u; step < dim; ++step) {
                const uint32_t r = upward ? (dim - 1u - step) : step;
                for (int dc = 0; dc < 2; ++dc) {
                    const uint32_t c = static_cast<uint32_t>(col - dc);
                    const size_t idx = static_cast<size_t>(r) * dim + c;
                    if (func_map[idx] != 0u) {
                        continue;
                    }
                    if (bit_cursor < total_cw_bits) {
                        int32_t v = (rx->data.width == 16u)
                            ? static_cast<int32_t>(load_unaligned_qr_i16(raw_src + idx * 2u))
                            : static_cast<int32_t>(src8[idx]);
                        if (qr_mask_bit(eff_p.mask_pattern, r, c)) {
                            if (rx->data.width == 16u && v == -32768) {
                                v = 32767;
                                grid_mask_clamped = true;
                            } else if (rx->data.width == 8u && v == -128) {
                                v = 127;
                                grid_mask_clamped = true;
                            } else {
                                v = -v;
                            }
                        }
                        const uint32_t entry = cw_bit_off[bit_cursor >> 3u];
                        const size_t dst = static_cast<size_t>(entry & 0x7FFFFFFFu) + (bit_cursor & 7u);
                        if ((entry & 0x80000000u) == 0u) {
                            if (rx->data.width == 16u) g1_i16[dst] = static_cast<int16_t>(v);
                            else g1_i8[dst] = static_cast<int8_t>(v);
                        } else {
                            if (rx->data.width == 16u) g2_i16[dst] = static_cast<int16_t>(v);
                            else g2_i8[dst] = static_cast<int8_t>(v);
                        }
                    }
                    ++bit_cursor;
                }
            }
            upward = !upward;
        }
    }

    // Populate unpadded per-block bobcat_rx_t descriptors (Group 1 at n1*8 bits, Group 2 at n2*8 bits!)
    for (uint32_t b = 0u; b < g.group1_blocks; ++b) {
        const size_t cnt = static_cast<size_t>(g.group1_n) * 8u;
        rx_arr[b].policy = &eff_pol;
        rx_arr[b].reference = rx->reference;
        rx_arr[b].data.width = rx->data.width;
        rx_arr[b].data.count = cnt;
        rx_arr[b].data.data = (rx->data.width == 16u)
            ? static_cast<const void *>(g1_i16 + b * cnt)
            : static_cast<const void *>(g1_i8 + b * cnt);
    }
    for (uint32_t b2 = 0u; b2 < g.group2_blocks; ++b2) {
        const uint32_t b = g.group1_blocks + b2;
        const size_t cnt = static_cast<size_t>(g.group2_n) * 8u;
        rx_arr[b].policy = &eff_pol;
        rx_arr[b].reference = rx->reference;
        rx_arr[b].data.width = rx->data.width;
        rx_arr[b].data.count = cnt;
        rx_arr[b].data.data = (rx->data.width == 16u)
            ? static_cast<const void *>(g2_i16 + b2 * cnt)
            : static_cast<const void *>(g2_i8 + b2 * cnt);
    }

    auto propagate_sub_diag = [&]() noexcept {
        bobcat_soft_result_t sub_diag{};
        if (bobcat_workspace_soft_diag({ sub_ws.data, sub_ws.bytes }, &sub_diag) == BOBCAT_OK) {
            if (grid_mask_clamped || finder_ref_clamped) {
                sub_diag.verify.flags |= BOBCAT_V_CLAMPED;
            }
            stage_workspace_soft_diag(workspace, sub_diag);
        }
    };

    // Pre-score shared rx->reference ONCE for the entire QR symbol (BOBCAT-OPT-02)
    rs1b::PreScoredReference prescored{};
    st = verify::stream_score_reference_q8(
        *core_tbl, rx->reference, eff_pol.llr_scale_q16,
        &prescored.clamped, &prescored.ref_lo_q16, &prescored.has_nonzero_ref);
    if (st != BOBCAT_OK) {
        return st;
    }

    st = rs1b::rs1b_decode_soft_planned(
        ctx, &rs1, nullptr, rx_arr, g.group1_blocks, { nullptr, 0u },
        sub_ws, { g1_dec, g1_cw_bytes }, rep_arr, g.group1_blocks, &prescored);
    if (st != BOBCAT_OK) {
        propagate_sub_diag();
        return st;
    }

    if (g.group2_blocks > 0u) {
        st = rs1b::rs1b_decode_soft_planned(
            ctx, &rs2, nullptr, rx_arr + g.group1_blocks, g.group2_blocks, { nullptr, 0u },
            sub_ws, { g2_dec, g2_cw_bytes }, rep_arr + g.group1_blocks, g.group2_blocks, &prescored);
        if (st != BOBCAT_OK) {
            propagate_sub_diag();
            return st;
        }
    }

    // 2-Step Atomic Multi-Block Verification & Payload Assembly (sound union-bound posterior)
    static constexpr uint32_t kAllMustPassMask =
        BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
        BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND | BOBCAT_V_CALIBRATED | BOBCAT_V_COMPLETE;

    uint32_t and_flags = kAllMustPassMask;
    uint32_t or_flags = (grid_mask_clamped || finder_ref_clamped)
        ? static_cast<uint32_t>(BOBCAT_V_CLAMPED)
        : 0u;
    int64_t sum_best_metric = 0;
    int64_t min_rival_gap = INT64_MAX;
    uint32_t total_corrected = 0u;
    uint32_t total_iters = 0u;
    uint32_t total_trials = 0u;
    bool all_orig_valid = true;
    bool all_ml_conf = true;

    auto fold_component_rep = [&](uint32_t slot, const bobcat_soft_result_t &rb) noexcept -> bool {
        if (rb.verify.accepted != 1u) {
            return false;
        }
        and_flags &= (rb.verify.flags & kAllMustPassMask);
        or_flags |= (rb.verify.flags & ~kAllMustPassMask);
        err_tree[slot] = (rb.verify.log_post_ratio == BOBCAT_LOG_ZERO)
            ? int64_t{0}
            : -verify::logadd_lo_q16(int64_t{0}, rb.verify.log_post_ratio);
        sum_best_metric = sat_add_i64(sum_best_metric, rb.best_metric);
        if (rb.second_metric != INT64_MAX && rb.second_metric >= rb.best_metric) {
            const int64_t gap = sat_gap_i64(rb.second_metric, rb.best_metric);
            if (gap < min_rival_gap) {
                min_rival_gap = gap;
            }
        }
        total_corrected += rb.corrected;
        total_iters += rb.iterations;
        total_trials += rb.trials;
        if (rb.kind != BOBCAT_ORIGINAL_VALID) {
            all_orig_valid = false;
        }
        if (rb.kind != BOBCAT_ORIGINAL_VALID && rb.kind != BOBCAT_SOFT_ML_CONFIRMED) {
            all_ml_conf = false;
        }
        return true;
    };

    for (uint32_t b = 0u; b < g.total_blocks; ++b) {
        if (!fold_component_rep(b, rep_arr[b])) {
            stage_workspace_soft_diag(workspace, rep_arr[b]);
            return BOBCAT_ERR_REJECTED_UNVERIFIED;
        }
    }
    for (uint32_t h = 0u; h < hdr_rep_cnt; ++h) {
        if (!fold_component_rep(g.total_blocks + h, hdr_reps[h])) {
            stage_workspace_soft_diag(workspace, hdr_reps[h]);
            return BOBCAT_ERR_REJECTED_UNVERIFIED;
        }
    }

    int64_t joint_post_ratio = rep_arr[0].verify.log_post_ratio;
    int32_t joint_pfa_log2 = rep_arr[0].verify.pfa_bound_log2;
    if (total_comp > 1u) {
        uint32_t tree_len = total_comp;
        while (tree_len > 1u) {
            const uint32_t pairs = tree_len >> 1u;
            for (uint32_t i = 0u; i < pairs; ++i) {
                err_tree[i] = verify::logadd_hi_q16(err_tree[2u * i], err_tree[2u * i + 1u]);
            }
            if ((tree_len & 1u) != 0u) {
                err_tree[pairs] = err_tree[tree_len - 1u];
                tree_len = pairs + 1u;
            } else {
                tree_len = pairs;
            }
        }
        const int64_t e_total_hi = err_tree[0];
        joint_post_ratio = (e_total_hi >= 0) ? BOBCAT_LOG_ZERO : log2_expm1_lo_q16(-e_total_hi);
        const uint32_t looks_bits = ceil_log2_blocks_u32(eff_pol.looks);
        const uint32_t blk_bits = ceil_log2_blocks_u32(total_comp);
        joint_pfa_log2 = -static_cast<int32_t>(eff_pol.fa_bits + looks_bits - blk_bits);
    }

    const int64_t req_odds_q16 = static_cast<int64_t>(eff_pol.odds_bits) * int64_t{65536};
    const bool joint_forney_ok = (joint_post_ratio != BOBCAT_LOG_ZERO && joint_post_ratio >= req_odds_q16);
    if (!joint_forney_ok) {
        and_flags &= ~static_cast<uint32_t>(BOBCAT_V_FORNEY_PASS);
    }

    const bool self_desc = (auto_version || auto_format);
    const uint32_t self_desc_winner =
        ((eff_p.version - 1u) << 5u) | ((eff_p.ec_level & 3u) << 3u) | (eff_p.mask_pattern & 7u);
    bobcat_verify_result_t agg_vr{};
    agg_vr.log_post_ratio = joint_post_ratio;
    agg_vr.accepted = joint_forney_ok ? 1u : 0u;
    agg_vr.candidate_count = self_desc ? 1280u : 1u;
    agg_vr.pfa_bound_log2 = joint_pfa_log2;
    agg_vr.flags = and_flags | or_flags;
    agg_vr.winner = joint_forney_ok ? (self_desc ? self_desc_winner : 0u) : BOBCAT_NO_INDEX;
    agg_vr.residual_rank = 0u;

    bobcat_soft_result_t agg_rep{};
    agg_rep.verify = agg_vr;
    agg_rep.best_metric = sum_best_metric;
    agg_rep.second_metric = (min_rival_gap == INT64_MAX) ? INT64_MAX : sat_add_i64(sum_best_metric, min_rival_gap);
    agg_rep.kind = joint_forney_ok
        ? static_cast<uint32_t>(all_orig_valid
            ? BOBCAT_ORIGINAL_VALID
            : (all_ml_conf ? BOBCAT_SOFT_ML_CONFIRMED : BOBCAT_SOFT_LIST_CONFIRMED))
        : 0u;
    agg_rep.corrected = total_corrected;
    agg_rep.iterations = total_iters;
    agg_rep.trials = total_trials;

    if (!joint_forney_ok) {
        stage_workspace_soft_diag(workspace, agg_rep);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }

    size_t dst_off = 0u;
    for (uint32_t b = 0u; b < g.group1_blocks; ++b) {
        memcpy(staged_data + dst_off, g1_dec + static_cast<size_t>(b) * g.group1_n, g.group1_k);
        dst_off += g.group1_k;
    }
    for (uint32_t b2 = 0u; b2 < g.group2_blocks; ++b2) {
        memcpy(staged_data + dst_off, g2_dec + static_cast<size_t>(b2) * g.group2_n, g.group2_k);
        dst_off += g.group2_k;
    }

    const uint32_t profile_tag = kQrModel2TicketTagBase ^
                                 (static_cast<uint32_t>(eff_p.version) << 8u) ^
                                 static_cast<uint32_t>(eff_p.ec_level);
    VerifiedTicket ticket{};
    if (!VerifiedTicket::issue(&ticket, staged_data, g.data_bytes, profile_tag, 1u, agg_vr)) {
        stage_workspace_soft_diag(workspace, agg_rep);
        return BOBCAT_ERR_REJECTED_UNVERIFIED;
    }
    st = ticket.commit_soft(data, staged_data, g.data_bytes, profile_tag, 1u, agg_rep, aggregate_report);
    if (st == BOBCAT_OK) {
        clear_workspace_diag(workspace);
    }
    return st;
}

} // namespace bobcat::qr_model2
