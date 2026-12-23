/*
 * Bobcat (BOBCAT_2.0) — Consteval GF(2^7) 0x89 & GF(2^8) 0x11D eBCH(N,K,6) + CRC-32C tables
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_TPC_TABLES_HPP
#define BOBCAT_TPC_TABLES_HPP

#include <stddef.h>
#include <stdint.h>

namespace bobcat::tpc {

// Exact F2-linear Artin-Schreier (z^2 ^ z = c, z_0 = 0) + Trace (bit 0) GFNI 8x8 matrices:
//Verified exhaustively across all 8,257 (m=7) and 32,897 (m=8) radius<=2 patterns.
inline constexpr uint64_t kAsGfniQword128 = 0x015C586016684800ULL;
inline constexpr uint64_t kAsGfniQword256 = 0x2015591E815E9717ULL;

alignas(16) inline constexpr uint8_t kAsLo128[16] = {
    0x00u, 0x01u, 0x10u, 0x11u, 0x12u, 0x13u, 0x02u, 0x03u,
    0x66u, 0x67u, 0x76u, 0x77u, 0x74u, 0x75u, 0x64u, 0x65u
};
alignas(16) inline constexpr uint8_t kAsHi128[16] = {
    0x00u, 0x16u, 0x28u, 0x3Eu, 0x6Eu, 0x78u, 0x46u, 0x50u,
    0x00u, 0x16u, 0x28u, 0x3Eu, 0x6Eu, 0x78u, 0x46u, 0x50u
};

alignas(16) inline constexpr uint8_t kAsLo256[16] = {
    0x00u, 0xD6u, 0xE8u, 0x3Eu, 0xEAu, 0x3Cu, 0x02u, 0xD4u,
    0x2Cu, 0xFAu, 0xC4u, 0x12u, 0xC6u, 0x10u, 0x2Eu, 0xF8u
};
alignas(16) inline constexpr uint8_t kAsHi256[16] = {
    0x00u, 0xEEu, 0x01u, 0xEFu, 0x24u, 0xCAu, 0x25u, 0xCBu,
    0x50u, 0xBEu, 0x51u, 0xBFu, 0x74u, 0x9Au, 0x75u, 0x9Bu
};

alignas(16) inline constexpr uint8_t kNibblePopcnt[16] = {
    0u, 1u, 1u, 2u, 1u, 2u, 2u, 3u,
    1u, 2u, 2u, 3u, 2u, 3u, 3u, 4u
};

alignas(16) inline constexpr uint8_t kNibbleParity[16] = {
    0u, 1u, 1u, 0u, 1u, 0u, 0u, 1u,
    1u, 0u, 0u, 1u, 0u, 1u, 1u, 0u
};

// 4-bit reflected Gray code g(s) = s ^ (s >> 1) and flipped bit index for s = 0..15
alignas(16) inline constexpr uint8_t kGrayCode16[16] = {
    0u, 1u, 3u, 2u, 6u, 7u, 5u, 4u,
    12u, 13u, 15u, 14u, 10u, 11u, 9u, 8u
};
alignas(16) inline constexpr uint8_t kGrayParity16[16] = {
    0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u,
    0u, 1u, 0u, 1u, 0u, 1u, 0u, 1u
};
alignas(16) inline constexpr uint8_t kGrayStepFlipBit[16] = {
    0u, 0u, 1u, 0u, 2u, 0u, 1u, 0u,
    3u, 0u, 1u, 0u, 2u, 0u, 1u, 0u
};

struct Ebch128Tables {
    uint8_t exp_tbl[256];
    uint8_t log_tbl[128];
    uint8_t cube[128];
    uint8_t inv_cube[128];
    uint8_t alpha1[128];
    uint8_t alpha3[128];
    uint8_t pos_of[128];
    uint8_t byte_s1[16][256];
    uint8_t byte_s3[16][256];
    uint8_t byte_par[256];
    uint16_t enc_byte_rem[15][256]; // 14-bit remainder mod g=0x4377 for input bytes 0..14 (bits 0..112)
};

struct Ebch256Tables {
    uint8_t exp_tbl[512];
    uint8_t log_tbl[256];
    uint8_t cube[256];
    uint8_t inv_cube[256];
    uint8_t alpha1[256];
    uint8_t alpha3[256];
    uint8_t pos_of[256];
    uint8_t byte_s1[32][256];
    uint8_t byte_s3[32][256];
    uint16_t enc_byte_rem[30][256]; // 16-bit remainder mod g=0x16F63 for input bytes 0..29 (bits 0..238)
};

struct Crc32cTable {
    uint32_t tab[256];
};

consteval Ebch128Tables build_ebch128_tables() {
    Ebch128Tables t{};
    uint32_t cur = 1u;
    for (uint32_t i = 0u; i < 127u; ++i) {
        t.exp_tbl[i] = static_cast<uint8_t>(cur);
        t.exp_tbl[i + 127u] = static_cast<uint8_t>(cur);
        t.log_tbl[cur] = static_cast<uint8_t>(i);
        cur <<= 1u;
        if ((cur & 0x80u) != 0u) {
            cur ^= 0x89u;
        }
    }
    auto mul = [&](uint8_t a, uint8_t b) -> uint8_t {
        if (a == 0u || b == 0u) return 0u;
        return t.exp_tbl[static_cast<uint32_t>(t.log_tbl[a]) + static_cast<uint32_t>(t.log_tbl[b])];
    };
    t.pos_of[0] = 255u;
    for (uint32_t j = 0u; j < 127u; ++j) {
        const uint8_t a1 = t.exp_tbl[126u - j];
        const uint8_t a3 = t.exp_tbl[(3u * (126u - j)) % 127u];
        t.alpha1[j] = a1;
        t.alpha3[j] = a3;
        t.pos_of[a1] = static_cast<uint8_t>(j);
    }
    t.alpha1[127] = 0u;
    t.alpha3[127] = 0u;
    for (uint32_t s = 1u; s < 128u; ++s) {
        const uint8_t sq = mul(static_cast<uint8_t>(s), static_cast<uint8_t>(s));
        const uint8_t cb = mul(sq, static_cast<uint8_t>(s));
        t.cube[s] = cb;
        t.inv_cube[s] = t.exp_tbl[127u - static_cast<uint32_t>(t.log_tbl[cb])];
    }
    for (uint32_t v = 0u; v < 256u; ++v) {
        uint8_t p = 0u;
        for (uint32_t b = 0u; b < 8u; ++b) {
            p ^= static_cast<uint8_t>((v >> b) & 1u);
        }
        t.byte_par[v] = p;
    }
    for (uint32_t B = 0u; B < 16u; ++B) {
        for (uint32_t v = 0u; v < 256u; ++v) {
            uint8_t s1 = 0u;
            uint8_t s3 = 0u;
            for (uint32_t b = 0u; b < 8u; ++b) {
                if (((v >> (7u - b)) & 1u) != 0u) {
                    const uint32_t pos = B * 8u + b;
                    s1 ^= t.alpha1[pos];
                    s3 ^= t.alpha3[pos];
                }
            }
            t.byte_s1[B][v] = s1;
            t.byte_s3[B][v] = s3;
        }
    }
    // Generator g(x) = 0x4377 (degree 14): message bits j in 0..112 correspond to x^(126 - j) mod g(x).
    constexpr uint32_t kGen = 0x4377u;
    uint16_t bit_rem[113]{};
    for (uint32_t j = 0u; j < 113u; ++j) {
        const uint32_t deg = 126u - j;
        uint32_t r = 1u;
        for (uint32_t s = 0u; s < deg; ++s) {
            r <<= 1u;
            if ((r & (1u << 14u)) != 0u) {
                r ^= kGen;
            }
        }
        bit_rem[j] = static_cast<uint16_t>(r);
    }
    for (uint32_t B = 0u; B < 15u; ++B) {
        for (uint32_t v = 0u; v < 256u; ++v) {
            uint16_t r = 0u;
            for (uint32_t b = 0u; b < 8u; ++b) {
                const uint32_t pos = B * 8u + b;
                if (pos < 113u && ((v >> (7u - b)) & 1u) != 0u) {
                    r ^= bit_rem[pos];
                }
            }
            t.enc_byte_rem[B][v] = r;
        }
    }
    return t;
}

consteval Ebch256Tables build_ebch256_tables() {
    Ebch256Tables t{};
    uint32_t cur = 1u;
    for (uint32_t i = 0u; i < 255u; ++i) {
        t.exp_tbl[i] = static_cast<uint8_t>(cur);
        t.exp_tbl[i + 255u] = static_cast<uint8_t>(cur);
        t.log_tbl[cur] = static_cast<uint8_t>(i);
        cur <<= 1u;
        if ((cur & 0x100u) != 0u) {
            cur ^= 0x11Du;
        }
    }
    auto mul = [&](uint8_t a, uint8_t b) -> uint8_t {
        if (a == 0u || b == 0u) return 0u;
        return t.exp_tbl[static_cast<uint32_t>(t.log_tbl[a]) + static_cast<uint32_t>(t.log_tbl[b])];
    };
    t.pos_of[0] = 255u;
    for (uint32_t j = 0u; j < 255u; ++j) {
        const uint8_t a1 = t.exp_tbl[254u - j];
        const uint8_t a3 = t.exp_tbl[(3u * (254u - j)) % 255u];
        t.alpha1[j] = a1;
        t.alpha3[j] = a3;
        t.pos_of[a1] = static_cast<uint8_t>(j);
    }
    t.alpha1[255] = 0u;
    t.alpha3[255] = 0u;
    for (uint32_t s = 1u; s < 256u; ++s) {
        const uint8_t sq = mul(static_cast<uint8_t>(s), static_cast<uint8_t>(s));
        const uint8_t cb = mul(sq, static_cast<uint8_t>(s));
        t.cube[s] = cb;
        t.inv_cube[s] = t.exp_tbl[255u - static_cast<uint32_t>(t.log_tbl[cb])];
    }
    for (uint32_t B = 0u; B < 32u; ++B) {
        for (uint32_t v = 0u; v < 256u; ++v) {
            uint8_t s1 = 0u;
            uint8_t s3 = 0u;
            for (uint32_t b = 0u; b < 8u; ++b) {
                if (((v >> (7u - b)) & 1u) != 0u) {
                    const uint32_t pos = B * 8u + b;
                    s1 ^= t.alpha1[pos];
                    s3 ^= t.alpha3[pos];
                }
            }
            t.byte_s1[B][v] = s1;
            t.byte_s3[B][v] = s3;
        }
    }
    // Generator g(x) = 0x16F63 (degree 16): message bits j in 0..238 correspond to x^(254 - j) mod g(x).
    constexpr uint32_t kGen = 0x16F63u;
    uint16_t bit_rem[239]{};
    for (uint32_t j = 0u; j < 239u; ++j) {
        const uint32_t deg = 254u - j;
        uint32_t r = 1u;
        for (uint32_t s = 0u; s < deg; ++s) {
            r <<= 1u;
            if ((r & (1u << 16u)) != 0u) {
                r ^= kGen;
            }
        }
        bit_rem[j] = static_cast<uint16_t>(r);
    }
    for (uint32_t B = 0u; B < 30u; ++B) {
        for (uint32_t v = 0u; v < 256u; ++v) {
            uint16_t r = 0u;
            for (uint32_t b = 0u; b < 8u; ++b) {
                const uint32_t pos = B * 8u + b;
                if (pos < 239u && ((v >> (7u - b)) & 1u) != 0u) {
                    r ^= bit_rem[pos];
                }
            }
            t.enc_byte_rem[B][v] = r;
        }
    }
    return t;
}

consteval Crc32cTable build_crc32c_table() {
    Crc32cTable c{};
    // Standard reflected Castagnoli CRC-32C (0x82F63B78) over packed bytes
    for (uint32_t i = 0u; i < 256u; ++i) {
        uint32_t crc = i;
        for (uint32_t b = 0u; b < 8u; ++b) {
            crc = ((crc & 1u) != 0u) ? ((crc >> 1u) ^ 0x82F63B78u) : (crc >> 1u);
        }
        c.tab[i] = crc;
    }
    return c;
}

inline constexpr Ebch128Tables kEbch128 = build_ebch128_tables();
inline constexpr Ebch256Tables kEbch256 = build_ebch256_tables();
inline constexpr Crc32cTable kCrc32c = build_crc32c_table();

static inline uint8_t gf128_mul(uint8_t a, uint8_t b) noexcept {
    if (a == 0u || b == 0u) return 0u;
    return kEbch128.exp_tbl[static_cast<uint32_t>(kEbch128.log_tbl[a]) +
                            static_cast<uint32_t>(kEbch128.log_tbl[b])];
}

static inline uint8_t gf256_mul(uint8_t a, uint8_t b) noexcept {
    if (a == 0u || b == 0u) return 0u;
    return kEbch256.exp_tbl[static_cast<uint32_t>(kEbch256.log_tbl[a]) +
                            static_cast<uint32_t>(kEbch256.log_tbl[b])];
}

static inline uint32_t compute_crc32c_bytes(const uint8_t *data, size_t len) noexcept {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0u; i < len; ++i) {
        crc = (crc >> 8u) ^ kCrc32c.tab[(crc ^ data[i]) & 0xFFu];
    }
    return crc ^ 0xFFFFFFFFu;
}

} // namespace bobcat::tpc

#endif // BOBCAT_TPC_TABLES_HPP
