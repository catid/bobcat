/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Clean-room CRCs, MSK80 lookup3 hash & FT8 Type-1 grammar
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "core/checked.hpp"
#include <string.h>
#include "ldpc/internal.hpp"

namespace bobcat::ldpc {

namespace {

static inline uint32_t rotl32(uint32_t x, uint32_t r) noexcept {
    return (x << r) | (x >> (32u - r));
}

static uint32_t crc_bitwise_msb(
    const uint8_t *msg_msb,
    uint32_t msg_bits,
    uint32_t extra_zeros,
    uint32_t width,
    uint32_t poly,
    uint32_t seed) noexcept {
    const uint32_t top = uint32_t{1} << (width - 1u);
    const uint32_t mask = (width == 32u) ? 0xFFFFFFFFu : ((uint32_t{1} << width) - 1u);
    uint32_t rem = seed & mask;

    for (uint32_t i = 0u; i < msg_bits; ++i) {
        const uint32_t bit = get_bit_msb(msg_msb, i);
        const uint32_t fb = ((rem & top) != 0u ? 1u : 0u) ^ bit;
        rem = (rem << 1u) & mask;
        if (fb != 0u) {
            rem ^= poly;
        }
    }
    for (uint32_t i = 0u; i < extra_zeros; ++i) {
        const uint32_t fb = (rem & top) != 0u ? 1u : 0u;
        rem = (rem << 1u) & mask;
        if (fb != 0u) {
            rem ^= poly;
        }
    }
    return rem;
}

static uint32_t crc_bitwise_le64(
    const uint64_t *cw_words,
    uint32_t msg_bits,
    uint32_t extra_zeros,
    uint32_t width,
    uint32_t poly,
    uint32_t seed) noexcept {
    const uint32_t top = uint32_t{1} << (width - 1u);
    const uint32_t mask = (uint32_t{1} << width) - 1u;
    uint32_t rem = seed & mask;

    for (uint32_t i = 0u; i < msg_bits; ++i) {
        const uint32_t bit = get_bit_le64(cw_words, i);
        const uint32_t fb = ((rem & top) != 0u ? 1u : 0u) ^ bit;
        rem = (rem << 1u) & mask;
        if (fb != 0u) {
            rem ^= poly;
        }
    }
    for (uint32_t i = 0u; i < extra_zeros; ++i) {
        const uint32_t fb = (rem & top) != 0u ? 1u : 0u;
        rem = (rem << 1u) & mask;
        if (fb != 0u) {
            rem ^= poly;
        }
    }
    return rem;
}

// Validates a single 28-bit standard callsign field under WSJT-X packjt77.f90 unpack28 + callok + pack28.
static bool is_valid_wsjtx_std_call28(uint32_t n28) noexcept {
    static constexpr uint32_t kNTokens = 2063592u;
    static constexpr uint32_t kMax22   = 4194304u;
    static constexpr uint32_t kBase    = kNTokens + kMax22; // 6,257,896
    static constexpr uint32_t kTotal   = 37u * 36u * 10u * 27u * 27u * 27u; // 262,177,560

    if (n28 < kBase) {
        return false;
    }
    uint32_t n = n28 - kBase;
    if (n >= kTotal) {
        return false;
    }

    const uint32_t i6 = n % 27u; n /= 27u;
    const uint32_t i5 = n % 27u; n /= 27u;
    const uint32_t i4 = n % 27u; n /= 27u;
    /* i3_digit = n % 10u; */    n /= 10u;
    const uint32_t i2 = n % 36u; n /= 36u;
    const uint32_t i1 = n; // 0..36

    // c1: 0= , 1..10=0..9, 11..36=A..Z (27 is Q)
    // c2: 0..9=0..9, 10..35=A..Z (26 is Q)
    // c4: 0= , 1..26=A..Z

    // 1. Prefix must contain at least one letter (A..Z)
    const bool i1_is_letter = (i1 >= 11u);
    const bool i2_is_letter = (i2 >= 10u);
    if (!i1_is_letter && !i2_is_letter) {
        return false;
    }

    // 2. First non-space character cannot be Q (callok line 3467), and WSJT-X pack28 Type-1
    // standard callsigns always require at least one suffix letter A..Z (i4 != 0).
    if (i4 == 0u) {
        return false;
    }
    if (i1 == 0u) {
        if (i2 == 26u) { // Q in c2
            return false;
        }
    } else {
        if (i1 == 27u) { // Q in c1
            return false;
        }
    }

    // 3. No embedded spaces in suffix c4(i4), c4(i5), c4(i6)
    if (i4 == 0u && (i5 != 0u || i6 != 0u)) {
        return false;
    }
    if (i5 == 0u && i6 != 0u) {
        return false;
    }

    return true;
}

static bool check_ft8_type1_fields(
    uint32_t n28a, uint32_t ipa,
    uint32_t n28b, uint32_t ipb,
    uint32_t ir, uint32_t igrid4, uint32_t i3) noexcept {
    (void)ipa;
    if (i3 != 1u) {
        return false;
    }
    if (!is_valid_wsjtx_std_call28(n28a) || !is_valid_wsjtx_std_call28(n28b)) {
        return false;
    }
    // Grid / report WSJT-X pack77/unpack77 round-trip domain:
    // - 0..32399: valid 4-char Maidenhead grid AA00..RR99 (incl. 32373 = "RR73"), ir in {0, 1}
    // - 32400: invalid in to_grid4 (j1 == 18 > 17)
    // - 32401 (irpt=1, 2-word message): requires ir == 0 and ipb == 0 (pack77_1 line 1235)
    // - 32402 ("RRR") and 32404 ("73"): requires ir == 0 (32403 repacks to 32373, failing round-trip)
    // - 32405..32505 (irpt=5..105, SNR -50..+50 dB): ir in {0, 1}
    // - >= 32506: fails SNR round-trip
    if (igrid4 < 32400u) {
        return true;
    }
    if (igrid4 == 32401u) {
        return (ir == 0u) && (ipb == 0u);
    }
    if (igrid4 == 32402u || igrid4 == 32404u) {
        return (ir == 0u);
    }
    if (igrid4 >= 32405u && igrid4 <= 32505u) {
        return true;
    }
    return false;
}

} // namespace

uint16_t compute_crc14_ft8_msb(const uint8_t *msg77_msb) noexcept {
    return static_cast<uint16_t>(crc_bitwise_msb(msg77_msb, 77u, 5u, 14u, 0x2757u, 0u));
}

uint16_t compute_crc13_msk90_msb(const uint8_t *msg77_msb) noexcept {
    return static_cast<uint16_t>(crc_bitwise_msb(msg77_msb, 77u, 6u, 13u, 0x15d7u, 0u));
}

uint32_t compute_crc24_fst_msb(const uint8_t *msg_msb, uint32_t u_bits) noexcept {
    return crc_bitwise_msb(msg_msb, u_bits, 0u, 24u, 0x00065bu, 0u);
}

uint16_t compute_crc16_datac_bytes(const uint8_t *msg_bytes, size_t num_bytes) noexcept {
    uint32_t rem = 0xFFFFu;
    for (size_t i = 0u; i < num_bytes; ++i) {
        rem ^= (static_cast<uint32_t>(msg_bytes[i]) << 8u);
        for (uint32_t b = 0u; b < 8u; ++b) {
            if ((rem & 0x8000u) != 0u) {
                rem = ((rem << 1u) ^ 0x1021u) & 0xFFFFu;
            } else {
                rem = (rem << 1u) & 0xFFFFu;
            }
        }
    }
    return static_cast<uint16_t>(rem);
}

uint8_t compute_hash8_msk80_bytes(const uint8_t *msg9_bytes) noexcept {
    uint32_t a = 0xdeadbeefu + 9u + 146u;
    uint32_t b = a;
    uint32_t c = a;

    a += static_cast<uint32_t>(msg9_bytes[0]) |
         (static_cast<uint32_t>(msg9_bytes[1]) << 8u) |
         (static_cast<uint32_t>(msg9_bytes[2]) << 16u) |
         (static_cast<uint32_t>(msg9_bytes[3]) << 24u);
    b += static_cast<uint32_t>(msg9_bytes[4]) |
         (static_cast<uint32_t>(msg9_bytes[5]) << 8u) |
         (static_cast<uint32_t>(msg9_bytes[6]) << 16u) |
         (static_cast<uint32_t>(msg9_bytes[7]) << 24u);
    c += static_cast<uint32_t>(msg9_bytes[8]);

    c ^= b; c -= rotl32(b, 14u);
    a ^= c; a -= rotl32(c, 11u);
    b ^= a; b -= rotl32(a, 25u);
    c ^= b; c -= rotl32(b, 16u);
    a ^= c; a -= rotl32(c, 4u);
    b ^= a; b -= rotl32(a, 14u);
    c ^= b; c -= rotl32(b, 24u);

    // Exact upstream WSJT-X MSK144 8-bit hash wire compatibility:
    // matches live WSJT-X git f2c90ec1:lib/genmsk144.f90:101-103 (`ihash = 2 * iand(ihash, 32767)`).
    return static_cast<uint8_t>((2u * (c & 32767u)) & 0xFFu);
}

bool check_ft8_type1_syntax_msb(const uint8_t *m) noexcept {
    const uint32_t n29a =
        (static_cast<uint32_t>(m[0]) << 21u) |
        (static_cast<uint32_t>(m[1]) << 13u) |
        (static_cast<uint32_t>(m[2]) << 5u)  |
        (static_cast<uint32_t>(m[3]) >> 3u);
    const uint32_t n29b =
        ((static_cast<uint32_t>(m[3]) & 0x07u) << 26u) |
        (static_cast<uint32_t>(m[4]) << 18u) |
        (static_cast<uint32_t>(m[5]) << 10u) |
        (static_cast<uint32_t>(m[6]) << 2u)  |
        (static_cast<uint32_t>(m[7]) >> 6u);
    const uint32_t ir = (static_cast<uint32_t>(m[7]) >> 5u) & 1u;
    const uint32_t igrid4 =
        ((static_cast<uint32_t>(m[7]) & 0x1Fu) << 10u) |
        (static_cast<uint32_t>(m[8]) << 2u) |
        (static_cast<uint32_t>(m[9]) >> 6u);
    const uint32_t i3 = (static_cast<uint32_t>(m[9]) >> 3u) & 0x07u;

    return check_ft8_type1_fields(
        n29a >> 1u, n29a & 1u,
        n29b >> 1u, n29b & 1u,
        ir, igrid4, i3);
}

void build_systematic_with_outer_msb(
    const LdpcProfileSpec &spec,
    const uint8_t *user_msb,
    uint8_t *out_sys_msb) noexcept {
    const size_t sys_bytes = (static_cast<size_t>(spec.s_sent) + 7u) >> 3u;
    memset(out_sys_msb, 0, sys_bytes);

    const size_t full_u_bytes = static_cast<size_t>(spec.u_bits >> 3u);
    if (full_u_bytes > 0u) {
        memcpy(out_sys_msb, user_msb, full_u_bytes);
    }
    const uint32_t rem_u_bits = spec.u_bits & 7u;
    if (rem_u_bits != 0u) {
        out_sys_msb[full_u_bytes] = static_cast<uint8_t>(user_msb[full_u_bytes] & (0xFFu << (8u - rem_u_bits)));
    }

    switch (spec.outer_kind) {
        case kOuterNone:
            break;
        case kOuterCrc14Ft8: {
            const uint16_t c14 = compute_crc14_ft8_msb(out_sys_msb);
            for (uint32_t b = 0u; b < 14u; ++b) {
                set_bit_msb(out_sys_msb, 77u + b, (static_cast<uint32_t>(c14) >> (13u - b)) & 1u);
            }
            break;
        }
        case kOuterHash8Msk80: {
            out_sys_msb[9] = compute_hash8_msk80_bytes(out_sys_msb);
            break;
        }
        case kOuterCrc13Msk90: {
            const uint16_t c13 = compute_crc13_msk90_msb(out_sys_msb);
            for (uint32_t b = 0u; b < 13u; ++b) {
                set_bit_msb(out_sys_msb, 77u + b, (static_cast<uint32_t>(c13) >> (12u - b)) & 1u);
            }
            break;
        }
        case kOuterCrc24Fst: {
            const uint32_t c24 = compute_crc24_fst_msb(out_sys_msb, spec.u_bits);
            for (uint32_t b = 0u; b < 24u; ++b) {
                set_bit_msb(out_sys_msb, spec.u_bits + b, (c24 >> (23u - b)) & 1u);
            }
            break;
        }
        case kOuterCrc16Datac: {
            const size_t u_bytes = static_cast<size_t>(spec.u_bits >> 3u);
            const uint16_t c16 = compute_crc16_datac_bytes(out_sys_msb, u_bytes);
            out_sys_msb[u_bytes]     = static_cast<uint8_t>(c16 >> 8u);
            out_sys_msb[u_bytes + 1] = static_cast<uint8_t>(c16 & 0xFFu);
            break;
        }
    }
}

bool extract_and_verify_outer(
    const LdpcProfileSpec &spec,
    bool fold_crc,
    const uint64_t *cw_words,
    uint8_t *out_user_msb) noexcept {
    const size_t u_bytes = (static_cast<size_t>(spec.u_bits) + 7u) >> 3u;
    memset(out_user_msb, 0, u_bytes);

    if (spec.graph_id == BOBCAT_LDPC_MSK80) {
        const uint8_t *colorder = get_msk80_colorder();
        uint8_t sys10[10] = { 0u };
        for (uint32_t j = 0u; j < 80u; ++j) {
            const uint32_t wcol = colorder[48u + j];
            set_bit_msb(sys10, j, get_bit_le64(cw_words, wcol));
        }
        const uint8_t expected = compute_hash8_msk80_bytes(sys10);
        if (sys10[9] != expected) {
            return false;
        }
        memcpy(out_user_msb, sys10, 9u);
        return true;
    }

    for (uint32_t i = 0u; i < spec.u_bits; ++i) {
        set_bit_msb(out_user_msb, i, get_bit_le64(cw_words, i));
    }

    switch (spec.outer_kind) {
        case kOuterNone:
            break;
        case kOuterCrc14Ft8: {
            bool any_nz = false;
            for (size_t b = 0u; b < u_bytes; ++b) {
                if (out_user_msb[b] != 0u) {
                    any_nz = true;
                    break;
                }
            }
            if (!any_nz) {
                return false;
            }
            const uint16_t exp14 = compute_crc14_ft8_msb(out_user_msb);
            uint32_t got14 = 0u;
            for (uint32_t b = 0u; b < 14u; ++b) {
                got14 = (got14 << 1u) | get_bit_le64(cw_words, 77u + b);
            }
            if (got14 != exp14) {
                return false;
            }
            if (fold_crc && !check_ft8_type1_syntax_msb(out_user_msb)) {
                return false;
            }
            break;
        }
        case kOuterCrc13Msk90: {
            bool any_nz = false;
            for (size_t b = 0u; b < u_bytes; ++b) {
                if (out_user_msb[b] != 0u) {
                    any_nz = true;
                    break;
                }
            }
            if (!any_nz) {
                return false;
            }
            const uint16_t exp13 = compute_crc13_msk90_msb(out_user_msb);
            uint32_t got13 = 0u;
            for (uint32_t b = 0u; b < 13u; ++b) {
                got13 = (got13 << 1u) | get_bit_le64(cw_words, 77u + b);
            }
            if (got13 != exp13) {
                return false;
            }
            break;
        }
        case kOuterCrc24Fst: {
            bool any_nz = false;
            for (size_t b = 0u; b < u_bytes; ++b) {
                if (out_user_msb[b] != 0u) {
                    any_nz = true;
                    break;
                }
            }
            if (!any_nz) {
                return false;
            }
            const uint32_t exp24 = compute_crc24_fst_msb(out_user_msb, spec.u_bits);
            uint32_t got24 = 0u;
            for (uint32_t b = 0u; b < 24u; ++b) {
                got24 = (got24 << 1u) | get_bit_le64(cw_words, spec.u_bits + b);
            }
            if (got24 != exp24) {
                return false;
            }
            break;
        }
        case kOuterCrc16Datac: {
            const uint16_t exp16 = compute_crc16_datac_bytes(out_user_msb, u_bytes);
            uint32_t got16 = 0u;
            for (uint32_t b = 0u; b < 16u; ++b) {
                got16 = (got16 << 1u) | get_bit_le64(cw_words, spec.u_bits + b);
            }
            if (got16 != exp16) {
                return false;
            }
            break;
        }
        case kOuterHash8Msk80:
            break;
    }
    return true;
}

uint32_t compute_linear_crc_syndrome_le64(
    const LdpcProfileSpec &spec,
    const uint64_t *cw_words,
    bool is_homogeneous_row) noexcept {
    switch (spec.outer_kind) {
        case kOuterCrc14Ft8: {
            const uint32_t calc = crc_bitwise_le64(cw_words, 77u, 5u, 14u, 0x2757u, 0u);
            uint32_t ext = 0u;
            for (uint32_t b = 0u; b < 14u; ++b) {
                ext = (ext << 1u) | get_bit_le64(cw_words, 77u + b);
            }
            return calc ^ ext;
        }
        case kOuterCrc13Msk90: {
            const uint32_t calc = crc_bitwise_le64(cw_words, 77u, 6u, 13u, 0x15d7u, 0u);
            uint32_t ext = 0u;
            for (uint32_t b = 0u; b < 13u; ++b) {
                ext = (ext << 1u) | get_bit_le64(cw_words, 77u + b);
            }
            return calc ^ ext;
        }
        case kOuterCrc24Fst: {
            const uint32_t calc = crc_bitwise_le64(cw_words, spec.u_bits, 0u, 24u, 0x00065bu, 0u);
            uint32_t ext = 0u;
            for (uint32_t b = 0u; b < 24u; ++b) {
                ext = (ext << 1u) | get_bit_le64(cw_words, spec.u_bits + b);
            }
            return calc ^ ext;
        }
        case kOuterCrc16Datac: {
            const uint32_t seed = is_homogeneous_row ? 0u : 0xFFFFu;
            const uint32_t calc = crc_bitwise_le64(cw_words, spec.u_bits, 0u, 16u, 0x1021u, seed);
            uint32_t ext = 0u;
            for (uint32_t b = 0u; b < 16u; ++b) {
                ext = (ext << 1u) | get_bit_le64(cw_words, spec.u_bits + b);
            }
            return calc ^ ext;
        }
        default:
            return 0u;
    }
}

} // namespace bobcat::ldpc
