/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Exhaustive 1D Chien-free eBCH & 2D TPC KAT + regression suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "bobcat/soft_decision.hpp"
#include "tpc/kernels_common.hpp"
#include "tpc/tables.hpp"

#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

static uint64_t splitmix64(uint64_t *state) noexcept {
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31u);
}

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t bit_idx) noexcept {
    return (static_cast<uint32_t>(buf[bit_idx >> 3u]) >> (7u - static_cast<uint32_t>(bit_idx & 7u))) & 1u;
}

static inline void flip_bit_msb(uint8_t *buf, size_t bit_idx) noexcept {
    buf[bit_idx >> 3u] ^= static_cast<uint8_t>(0x80u >> (bit_idx & 7u));
}

struct AlignedArena {
    void *ptr = nullptr;
    size_t cap = 0u;
    explicit AlignedArena(size_t bytes) {
        cap = ((bytes + 63u) / 64u) * 64u;
        if (cap < 64u) cap = 64u;
        CHECK(posix_memalign(&ptr, 64u, cap) == 0 && ptr != nullptr);
        memset(ptr, 0, cap);
    }
    ~AlignedArena() { free(ptr); }
    AlignedArena(const AlignedArena &) = delete;
    AlignedArena &operator=(const AlignedArena &) = delete;
    bobcat_rw_t rw(size_t n) const noexcept { CHECK(n <= cap); return { ptr, n }; }
    bobcat_ro_t ro(size_t n) const noexcept { CHECK(n <= cap); return { ptr, n }; }
};

static uint8_t eval_gfni_affine_byte(uint64_t mat_qword, uint8_t x) noexcept {
    uint8_t out = 0u;
    for (uint32_t bit = 0u; bit < 8u; ++bit) {
        const uint8_t row = static_cast<uint8_t>((mat_qword >> ((7u - bit) * 8u)) & 0xFFu);
        const uint8_t prod = static_cast<uint8_t>(row & x);
        const uint8_t par = static_cast<uint8_t>(
            bobcat::tpc::kNibbleParity[prod & 0x0Fu] ^ bobcat::tpc::kNibbleParity[prod >> 4u]);
        out |= static_cast<uint8_t>(par << bit);
    }
    return out;
}

// Exact Chien-free 1D eBCH(N, K, 6) bounded-distance radius<=2 solver matching engine & SIMD kernels
static bool solve_ebch_1d_chien_free(uint32_t n_dim, uint8_t *row_bytes) noexcept {
    using namespace bobcat::tpc;
    const uint32_t n_bytes = n_dim >> 3u;
    uint8_t s1 = 0u, s3 = 0u, par = 0u;
    if (n_dim == 128u) {
        for (uint32_t B = 0u; B < n_bytes; ++B) {
            const uint8_t v = row_bytes[B];
            s1 ^= kEbch128.byte_s1[B][v];
            s3 ^= kEbch128.byte_s3[B][v];
            par ^= kEbch128.byte_par[v];
        }
        const uint8_t d = static_cast<uint8_t>(kEbch128.cube[s1] ^ s3);
        if (par == 0u) {
            if (s1 == 0u && s3 == 0u) return true;
            if (s1 != 0u && d == 0u) {
                flip_bit_msb(row_bytes, kEbch128.pos_of[s1]);
                flip_bit_msb(row_bytes, 127u);
                return true;
            }
            if (s1 != 0u && d != 0u) {
                const uint8_t c = gf128_mul(d, kEbch128.inv_cube[s1]);
                const uint8_t zt = static_cast<uint8_t>(kAsLo128[c & 0x0Fu] ^ kAsHi128[c >> 4u]);
                if ((zt & 1u) == 0u) {
                    const uint8_t z = static_cast<uint8_t>(zt & ~uint8_t{1u});
                    const uint8_t b0 = gf128_mul(s1, z);
                    const uint8_t b1 = static_cast<uint8_t>(b0 ^ s1);
                    flip_bit_msb(row_bytes, kEbch128.pos_of[b0]);
                    flip_bit_msb(row_bytes, kEbch128.pos_of[b1]);
                    return true;
                }
            }
            return false;
        } else {
            if (s1 == 0u && s3 == 0u) {
                flip_bit_msb(row_bytes, 127u);
                return true;
            }
            if (s1 != 0u && d == 0u) {
                flip_bit_msb(row_bytes, kEbch128.pos_of[s1]);
                return true;
            }
            return false;
        }
    } else {
        for (uint32_t B = 0u; B < n_bytes; ++B) {
            const uint8_t v = row_bytes[B];
            s1 ^= kEbch256.byte_s1[B][v];
            s3 ^= kEbch256.byte_s3[B][v];
            par ^= kEbch128.byte_par[v];
        }
        const uint8_t d = static_cast<uint8_t>(kEbch256.cube[s1] ^ s3);
        if (par == 0u) {
            if (s1 == 0u && s3 == 0u) return true;
            if (s1 != 0u && d == 0u) {
                flip_bit_msb(row_bytes, kEbch256.pos_of[s1]);
                flip_bit_msb(row_bytes, 255u);
                return true;
            }
            if (s1 != 0u && d != 0u) {
                const uint8_t c = gf256_mul(d, kEbch256.inv_cube[s1]);
                const uint8_t zt = static_cast<uint8_t>(kAsLo256[c & 0x0Fu] ^ kAsHi256[c >> 4u]);
                if ((zt & 1u) == 0u) {
                    const uint8_t z = static_cast<uint8_t>(zt & ~uint8_t{1u});
                    const uint8_t b0 = gf256_mul(s1, z);
                    const uint8_t b1 = static_cast<uint8_t>(b0 ^ s1);
                    flip_bit_msb(row_bytes, kEbch256.pos_of[b0]);
                    flip_bit_msb(row_bytes, kEbch256.pos_of[b1]);
                    return true;
                }
            }
            return false;
        } else {
            if (s1 == 0u && s3 == 0u) {
                flip_bit_msb(row_bytes, 255u);
                return true;
            }
            if (s1 != 0u && d == 0u) {
                flip_bit_msb(row_bytes, kEbch256.pos_of[s1]);
                return true;
            }
            return false;
        }
    }
}

static void test_exhaustive_1d_ebch_chien_free() {
    using namespace bobcat::tpc;
    // 1. Verify GFNI 8x8 F2 matrix constants match split-nibble tables across all 256 bytes
    for (uint32_t c = 0u; c < 128u; ++c) {
        const uint8_t ref128 = static_cast<uint8_t>(kAsLo128[c & 0x0Fu] ^ kAsHi128[c >> 4u]);
        CHECK(eval_gfni_affine_byte(kAsGfniQword128, static_cast<uint8_t>(c)) == ref128);
    }
    for (uint32_t c = 0u; c < 256u; ++c) {
        const uint8_t ref256 = static_cast<uint8_t>(kAsLo256[c & 0x0Fu] ^ kAsHi256[c >> 4u]);
        CHECK(eval_gfni_affine_byte(kAsGfniQword256, static_cast<uint8_t>(c)) == ref256);
    }

    uint64_t rng = 0x54504331444B4154ULL;

    // 2. Exhaustive eBCH(128, 113, 6): all 1 + 128 + 8,128 = 8,257 radius<=2 patterns + 4,096 weight-3 rejections
    {
        uint8_t msg[16]{}, cw[16]{}, rx[16]{};
        for (uint32_t i = 0u; i < 15u; ++i) msg[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        msg[14] &= 0x80u;
        encode_one_row_128(msg, cw);

        uint32_t ok_cnt = 0u;
        memcpy(rx, cw, 16u);
        CHECK(solve_ebch_1d_chien_free(128u, rx) && memcmp(rx, cw, 16u) == 0);
        ++ok_cnt;

        for (uint32_t i = 0u; i < 128u; ++i) {
            memcpy(rx, cw, 16u);
            flip_bit_msb(rx, i);
            CHECK(solve_ebch_1d_chien_free(128u, rx) && memcmp(rx, cw, 16u) == 0);
            ++ok_cnt;
        }
        for (uint32_t i = 0u; i < 128u; ++i) {
            for (uint32_t j = i + 1u; j < 128u; ++j) {
                memcpy(rx, cw, 16u);
                flip_bit_msb(rx, i);
                flip_bit_msb(rx, j);
                CHECK(solve_ebch_1d_chien_free(128u, rx) && memcmp(rx, cw, 16u) == 0);
                ++ok_cnt;
            }
        }
        CHECK(ok_cnt == 8257u);

        for (uint32_t t = 0u; t < 4096u; ++t) {
            const uint32_t a = static_cast<uint32_t>(splitmix64(&rng) % 128ULL);
            uint32_t b = static_cast<uint32_t>(splitmix64(&rng) % 128ULL);
            while (b == a) b = static_cast<uint32_t>(splitmix64(&rng) % 128ULL);
            uint32_t c = static_cast<uint32_t>(splitmix64(&rng) % 128ULL);
            while (c == a || c == b) c = static_cast<uint32_t>(splitmix64(&rng) % 128ULL);
            memcpy(rx, cw, 16u);
            flip_bit_msb(rx, a);
            flip_bit_msb(rx, b);
            flip_bit_msb(rx, c);
            CHECK(!solve_ebch_1d_chien_free(128u, rx));
        }
    }

    // 3. Exhaustive eBCH(256, 239, 6): all 1 + 256 + 32,640 = 32,897 radius<=2 patterns + 8,192 weight-3 rejections
    {
        uint8_t msg[32]{}, cw[32]{}, rx[32]{};
        for (uint32_t i = 0u; i < 30u; ++i) msg[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        msg[29] &= 0xFEu;
        encode_one_row_256(msg, cw);

        uint32_t ok_cnt = 0u;
        memcpy(rx, cw, 32u);
        CHECK(solve_ebch_1d_chien_free(256u, rx) && memcmp(rx, cw, 32u) == 0);
        ++ok_cnt;

        for (uint32_t i = 0u; i < 256u; ++i) {
            memcpy(rx, cw, 32u);
            flip_bit_msb(rx, i);
            CHECK(solve_ebch_1d_chien_free(256u, rx) && memcmp(rx, cw, 32u) == 0);
            ++ok_cnt;
        }
        for (uint32_t i = 0u; i < 256u; ++i) {
            for (uint32_t j = i + 1u; j < 256u; ++j) {
                memcpy(rx, cw, 32u);
                flip_bit_msb(rx, i);
                flip_bit_msb(rx, j);
                CHECK(solve_ebch_1d_chien_free(256u, rx) && memcmp(rx, cw, 32u) == 0);
                ++ok_cnt;
            }
        }
        CHECK(ok_cnt == 32897u);

        for (uint32_t t = 0u; t < 8192u; ++t) {
            const uint32_t a = static_cast<uint32_t>(splitmix64(&rng) % 256ULL);
            uint32_t b = static_cast<uint32_t>(splitmix64(&rng) % 256ULL);
            while (b == a) b = static_cast<uint32_t>(splitmix64(&rng) % 256ULL);
            uint32_t c = static_cast<uint32_t>(splitmix64(&rng) % 256ULL);
            while (c == a || c == b) c = static_cast<uint32_t>(splitmix64(&rng) % 256ULL);
            memcpy(rx, cw, 32u);
            flip_bit_msb(rx, a);
            flip_bit_msb(rx, b);
            flip_bit_msb(rx, c);
            CHECK(!solve_ebch_1d_chien_free(256u, rx));
        }
    }
}

static void mask_trailing_payload_bits(uint8_t *data, size_t data_bits) noexcept {
    const uint32_t rem = static_cast<uint32_t>(data_bits & 7u);
    if (rem != 0u) {
        const uint8_t mask = static_cast<uint8_t>(0xFFu << (8u - rem));
        data[data_bits >> 3u] &= mask;
    }
}

static void test_all_four_tpc_profiles_and_crc32c() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    struct CaseSpec {
        uint32_t profile;
        uint32_t n_dim;
        size_t data_bits;
        size_t data_bytes;
        size_t wire_bytes;
        bool has_crc;
    };
    const CaseSpec kSpecs[4] = {
        { BOBCAT_TPC_128X128,        128u, 12769u, 1597u, 2048u, false },
        { BOBCAT_TPC_128X128_CRC32C, 128u, 12737u, 1593u, 2048u, true  },
        { BOBCAT_TPC_256X256,        256u, 57121u, 7141u, 8192u, false },
        { BOBCAT_TPC_256X256_CRC32C, 256u, 57089u, 7137u, 8192u, true  },
    };

    uint64_t rng = 0xB0BCA72026545043ULL;
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 8u;

    for (const CaseSpec &sp : kSpecs) {
        bobcat_tpc_params_t tp{ sp.profile, 8u, 4u, 0u };
        size_t ws_bytes = 0u;
        CHECK(bobcat_tpc_workspace_bytes(&tp, &ws_bytes) == BOBCAT_OK);
        CHECK(ws_bytes >= 64u && (ws_bytes % 64u) == 0u);

        // Verify Plan geometry matches exact profile figures
        bobcat_plan_spec_t pspec = bobcat_plan_for_tpc(&tp);
        size_t pbytes = 0u;
        CHECK(bobcat_plan_storage_bytes(&pspec, &pbytes) == BOBCAT_OK);
        AlignedArena parena(pbytes);
        const bobcat_plan_t *plan = nullptr;
        CHECK(bobcat_plan_init(&ctx, &pspec, parena.rw(pbytes), &plan) == BOBCAT_OK);
        bobcat_geometry_t geom{};
        CHECK(bobcat_plan_geometry(plan, &geom) == BOBCAT_OK);
        CHECK(geom.data_bits == sp.data_bits);
        CHECK(geom.data_bytes == sp.data_bytes);
        CHECK(geom.wire_bytes == sp.wire_bytes);
        CHECK(geom.wire_bits == sp.wire_bytes * 8u);
        CHECK(geom.workspace_bytes == ws_bytes);

        AlignedArena ws(ws_bytes);
        AlignedArena msg(sp.data_bytes);
        AlignedArena cw(sp.wire_bytes);
        AlignedArena rx_cw(sp.wire_bytes);
        AlignedArena dec(sp.data_bytes);

        auto *msg_p = static_cast<uint8_t *>(msg.ptr);
        for (size_t i = 0u; i < sp.data_bytes; ++i) {
            msg_p[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        }
        // Non-zero unused trailing padding bits in final byte must fail closed!
        msg_p[sp.data_bytes - 1u] |= 0x01u;
        CHECK(bobcat_tpc_encode(&ctx, &tp, msg.ro(sp.data_bytes), ws.rw(ws_bytes), cw.rw(sp.wire_bytes)) == BOBCAT_ERR_INVALID_ARG);
        mask_trailing_payload_bits(msg_p, sp.data_bits);

        CHECK(bobcat_tpc_encode(&ctx, &tp, msg.ro(sp.data_bytes), ws.rw(ws_bytes), cw.rw(sp.wire_bytes)) == BOBCAT_OK);

        // Clean hard round-trip
        bobcat_hard_result_t hrep{};
        CHECK(bobcat_tpc_decode(&ctx, &tp, cw.ro(sp.wire_bytes), ws.rw(ws_bytes), dec.rw(sp.data_bytes), &hrep) == BOBCAT_OK);
        CHECK(hrep.status == BOBCAT_OK && hrep.kind == BOBCAT_ORIGINAL_VALID && hrep.corrected == 0u);
        CHECK(memcmp(dec.ptr, msg.ptr, sp.data_bytes) == 0);

        // Multi-iteration 2D hard error pattern: 3x2 + scattered diagonal errors requiring row/col ping-pong!
        memcpy(rx_cw.ptr, cw.ptr, sp.wire_bytes);
        auto *rx_p = static_cast<uint8_t *>(rx_cw.ptr);
        // 3 errors in row 5 at cols (10, 11, 12), plus 1 error in row 6 col 10 -> row 5 initially has 3 errors (rejected by row pass!),
        // col 10 has 2 errors (rescued by col pass!), col 11 & 12 have 1 error (rescued by col pass!) -> 100% recovered!
        const uint32_t flips_rc[][2] = {
            { 5u, 10u }, { 5u, 11u }, { 5u, 12u },
            { 6u, 10u },
            { 20u, 30u }, { 20u, 31u }, { 21u, 30u }, { 21u, 31u },
            { 40u, 55u }, { 77u, 99u }, { 101u, 13u }
        };
        for (const auto &rc : flips_rc) {
            flip_bit_msb(rx_p, static_cast<size_t>(rc[0]) * sp.n_dim + rc[1]);
        }
        memset(dec.ptr, 0xA5, sp.data_bytes);
        CHECK(bobcat_tpc_decode(&ctx, &tp, rx_cw.ro(sp.wire_bytes), ws.rw(ws_bytes), dec.rw(sp.data_bytes), &hrep) == BOBCAT_OK);
        CHECK(hrep.status == BOBCAT_OK && hrep.kind == BOBCAT_ALGEBRAIC_CORRECTED && hrep.corrected == 11u);
        CHECK(memcmp(dec.ptr, msg.ptr, sp.data_bytes) == 0);

        // Soft Chase-Pyndiah recovery of a 3x3 intersecting block (9 flips where EVERY row and EVERY col in the 3x3 block has weight 3,
        // so hard iterative bounded-distance BCH is 100% trapped in a stopping set, while Chase-Pyndiah unlocks it immediately!)
        memcpy(rx_cw.ptr, cw.ptr, sp.wire_bytes);
        const size_t n_bits = sp.wire_bytes * 8u;
        AlignedArena llr16_ar(n_bits * sizeof(int16_t));
        AlignedArena llr8_ar(n_bits * sizeof(int8_t));
        auto *llr16 = static_cast<int16_t *>(llr16_ar.ptr);
        auto *llr8  = static_cast<int8_t *>(llr8_ar.ptr);
        for (size_t b = 0u; b < n_bits; ++b) {
            const uint32_t bit = get_bit_msb( static_cast<const uint8_t *>(cw.ptr), b);
            llr16[b] = bit ? -1800 : 1800;
            llr8[b]  = bit ? -64 : 64;
        }
        for (uint32_t dr = 0u; dr < 3u; ++dr) {
            for (uint32_t dc = 0u; dc < 3u; ++dc) {
                const size_t bit_idx = static_cast<size_t>(12u + dr) * sp.n_dim + (18u + dc);
                flip_bit_msb(rx_p, bit_idx);
                // Inverted sign with weakened reliability so hard decision has a 3x3 stopping set!
                llr16[bit_idx] = static_cast<int16_t>(-llr16[bit_idx] / 6);
                llr8[bit_idx]  = static_cast<int8_t>(-llr8[bit_idx] / 6);
            }
        }
        // Also mark 2 punctured/glare erasures (LLR == 0)
        llr16[50u * sp.n_dim + 60u] = 0;
        llr16[51u * sp.n_dim + 61u] = 0;
        llr8[50u * sp.n_dim + 60u] = 0;
        llr8[51u * sp.n_dim + 61u] = 0;

        // Confirm hard decoder fails on the 3x3 stopping set without mutating dec:
        memset(dec.ptr, 0x5A, sp.data_bytes);
        CHECK(bobcat_tpc_decode(&ctx, &tp, rx_cw.ro(sp.wire_bytes), ws.rw(ws_bytes), dec.rw(sp.data_bytes), &hrep) == BOBCAT_ERR_UNCORRECTABLE);
        for (size_t i = 0u; i < sp.data_bytes; ++i) {
            CHECK(static_cast<const uint8_t *>(dec.ptr)[i] == 0x5Au);
        }

        // Confirm soft Chase-Pyndiah recovers cleanly on both 16-bit and 8-bit LLRs!
        bobcat_rx_t srx16{ &pol, bobcat_llr_i16(llr16, n_bits), bobcat_llr_empty() };
        bobcat_soft_result_t srep{};
        CHECK(bobcat_tpc_decode_soft(&ctx, &tp, &srx16, ws.rw(ws_bytes), dec.rw(sp.data_bytes), &srep) == BOBCAT_OK);
        CHECK(srep.verify.accepted == 1u);
        CHECK((srep.verify.flags & (BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
                                    BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND |
                                    BOBCAT_V_ERASURE)) ==
              (BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
               BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND |
               BOBCAT_V_ERASURE));
        CHECK(memcmp(dec.ptr, msg.ptr, sp.data_bytes) == 0);

        memset(dec.ptr, 0, sp.data_bytes);
        bobcat_rx_t srx8{ &pol, bobcat_llr_i8(llr8, n_bits), bobcat_llr_empty() };
        CHECK(bobcat_plan_decode_soft(plan, &srx8, bobcat_ro_t{ nullptr, 0u }, ws.rw(ws_bytes), dec.rw(sp.data_bytes), &srep, 1u) == BOBCAT_OK);
        CHECK(srep.verify.accepted == 1u);
        CHECK(memcmp(dec.ptr, msg.ptr, sp.data_bytes) == 0);

        // CRC-32C masquerade rejection: construct a valid nonzero 2D eBCH codeword delta by encoding
        // a 1-bit systematic delta on the CRC-free profile and XORing it onto cw!
        if (sp.has_crc) {
            const uint32_t raw_prof = (sp.n_dim == 128u) ? BOBCAT_TPC_128X128 : BOBCAT_TPC_256X256;
            const size_t raw_bytes = (sp.n_dim == 128u) ? 1597u : 7141u;
            bobcat_tpc_params_t raw_tp{ raw_prof, 8u, 4u, 0u };
            AlignedArena delta_msg(raw_bytes);
            AlignedArena delta_cw(sp.wire_bytes);
            static_cast<uint8_t *>(delta_msg.ptr)[0] = 0x80u; // 1-bit message -> valid 2D eBCH codeword of weight >= 36!
            CHECK(bobcat_tpc_encode(&ctx, &raw_tp, delta_msg.ro(raw_bytes), ws.rw(ws_bytes), delta_cw.rw(sp.wire_bytes)) == BOBCAT_OK);

            for (size_t i = 0u; i < sp.wire_bytes; ++i) {
                rx_p[i] = static_cast<uint8_t>(
                    static_cast<const uint8_t *>(cw.ptr)[i] ^ static_cast<const uint8_t *>(delta_cw.ptr)[i]);
            }
            // rx_p is a 100% valid 2D eBCH(N,K,6)^2 codeword, so every row and column syndrome is ZERO,
            // yet its systematic CRC-32C does NOT match! Both hard and soft decoders MUST reject it without mutating dec!
            memset(dec.ptr, 0xCC, sp.data_bytes);
            CHECK(bobcat_tpc_decode(&ctx, &tp, rx_cw.ro(sp.wire_bytes), ws.rw(ws_bytes), dec.rw(sp.data_bytes), &hrep) == BOBCAT_ERR_UNCORRECTABLE);
            for (size_t i = 0u; i < sp.data_bytes; ++i) {
                CHECK(static_cast<const uint8_t *>(dec.ptr)[i] == 0xCCu);
            }
            for (size_t b = 0u; b < n_bits; ++b) {
                llr16[b] = get_bit_msb(rx_p, b) ? -2400 : 2400;
            }
            bobcat_rx_t bad_rx{ &pol, bobcat_llr_i16(llr16, n_bits), bobcat_llr_empty() };
            const bobcat_status_t bst = bobcat_tpc_decode_soft(&ctx, &tp, &bad_rx, ws.rw(ws_bytes), dec.rw(sp.data_bytes), &srep);
            CHECK(bst == BOBCAT_ERR_REJECTED_UNVERIFIED || bst == BOBCAT_ERR_UNCORRECTABLE);
            for (size_t i = 0u; i < sp.data_bytes; ++i) {
                CHECK(static_cast<const uint8_t *>(dec.ptr)[i] == 0xCCu);
            }
        }
    }
}

static void test_tpc_cpp20_and_hostile_params() {
    bobcat::soft_decision::Context cctx{};
    CHECK(bobcat::soft_decision::Context::create(&cctx, BOBCAT_ISA_AUTO) == BOBCAT_OK);

    // Invalid params rejection
    size_t ws_bytes = 0u;
    bobcat_tpc_params_t bad0{ 0u, 8u, 4u, 0u };
    bobcat_tpc_params_t bad1{ 5u, 8u, 4u, 0u };
    bobcat_tpc_params_t bad2{ BOBCAT_TPC_128X128, 33u, 4u, 0u };
    bobcat_tpc_params_t bad3{ BOBCAT_TPC_128X128, 8u, 2u, 0u };
    bobcat_tpc_params_t bad4{ BOBCAT_TPC_128X128, 8u, 4u, 1u };
    CHECK(bobcat_tpc_workspace_bytes(&bad0, &ws_bytes) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
    CHECK(bobcat_tpc_workspace_bytes(&bad1, &ws_bytes) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
    CHECK(bobcat_tpc_workspace_bytes(&bad2, &ws_bytes) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_tpc_workspace_bytes(&bad3, &ws_bytes) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_tpc_workspace_bytes(&bad4, &ws_bytes) == BOBCAT_ERR_INVALID_ARG);

    // C++20 wrappers roundtrip with default 0->8 half_iterations & 0->4 chase_bits
    bobcat_tpc_params_t tp{ BOBCAT_TPC_128X128_CRC32C, 0u, 0u, 0u };
    CHECK(bobcat_tpc_workspace_bytes(&tp, &ws_bytes) == BOBCAT_OK);
    AlignedArena ws(ws_bytes);
    bobcat::soft_decision::WorkspaceView wsv(std::span<uint8_t>(static_cast<uint8_t *>(ws.ptr), ws_bytes));
    uint8_t msg[1593]{}, cw[2048]{}, dec[1593]{};
    msg[0] = 0xDEu; msg[1] = 0xADu; msg[1592] = 0x80u;
    CHECK(bobcat::soft_decision::tpc_encode(cctx, tp, msg, wsv, cw) == BOBCAT_OK);

    flip_bit_msb(cw, 0u);
    flip_bit_msb(cw, 130u);
    auto hout = bobcat::soft_decision::tpc_decode(cctx, tp, cw, wsv, dec);
    CHECK(hout.status == BOBCAT_OK && hout.has_diag && hout.report.corrected == 2u);
    CHECK(memcmp(msg, dec, sizeof(msg)) == 0);
}

int main() {
    test_exhaustive_1d_ebch_chien_free();
    test_all_four_tpc_profiles_and_crc32c();
    test_tpc_cpp20_and_hostile_params();
    printf("PASS: test_tpc_kat (8,257 + 32,897 exhaustive Chien-free 1D patterns + 4 2D profiles + CRC-32C VTC guard)\n");
    return 0;
}
