/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — ISO/IEC 18004 QR Model 2 (LaneWord1..V40, L/M/Q/H) KAT & VTC suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "bobcat/soft_decision.hpp"
#include "core/dispatch.hpp"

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

// Exact ISO/IEC 18004 free data+EC module count on a Version v (1..40) grid:
static uint32_t iso18004_free_modules(uint32_t v) noexcept {
    const uint32_t dim = 17u + 4u * v;
    uint32_t total = dim * dim;
    // 3 finder + separator + format + dark module blocks:
    // Top-left (9x9=81), top-right (9x8=72), bottom-left (8x9=72) -> 225 modules
    // Wait: format info occupies 15*2 + 1 dark module = 31 modules, already included in the 9x9 + 9x8 + 8x9 = 225!
    // Wait: let's compute exact function modules:
    // Finders+separators: 8x8 + 8x8 + 8x8 = 192
    // Format info + dark module: 15 + 15 + 1 = 31
    // Timing patterns: 2 * (dim - 16)
    uint32_t func = 192u + 31u + 2u * (dim - 16u);
    if (v >= 2u) {
        const uint32_t m = v / 7u + 2u; // number of alignment pattern coordinates
        // Total m*m - 3 alignment 5x5 squares, minus overlaps with timing lines on row 6 and col 6 (2*(m - 2) patterns x 5 modules)
        const uint32_t n_align = m * m - 3u;
        func += n_align * 25u - 2u * (m - 2u) * 5u;
    }
    if (v >= 7u) {
        func += 36u; // Two 6x3 version information blocks
    }
    return total - func;
}

static void test_all_160_iso18004_geometries() {
    for (uint32_t v = 1u; v <= 40u; ++v) {
        const uint32_t free_mods = iso18004_free_modules(v);
        for (uint32_t ec = 0u; ec < 4u; ++ec) {
            bobcat_qr_model2_params_t qp{ v, ec, 0u, BOBCAT_QR_INPUT_GRID_LLRS, 0u, 0u };
            bobcat_qr_model2_geometry_t g{};
            CHECK(bobcat_qr_model2_geometry(&qp, &g) == BOBCAT_OK);
            CHECK(g.dimension == 17u + 4u * v);
            CHECK(g.total_blocks == g.group1_blocks + g.group2_blocks);
            CHECK(g.total_codewords ==
                  static_cast<size_t>(g.group1_blocks) * g.group1_n +
                  static_cast<size_t>(g.group2_blocks) * g.group2_n);
            CHECK(g.data_bytes ==
                  static_cast<size_t>(g.group1_blocks) * g.group1_k +
                  static_cast<size_t>(g.group2_blocks) * g.group2_k);
            CHECK(g.group1_n - g.group1_k == g.parity_bytes);
            if (g.group2_blocks > 0u) {
                CHECK(g.group2_n == g.group1_n + 1u);
                CHECK(g.group2_k == g.group1_k + 1u);
            }
            CHECK(g.total_codewords * 8u + g.remainder_bits == free_mods);
            CHECK(g.expected_llr_count == static_cast<size_t>(g.dimension) * g.dimension);

            qp.input_kind = BOBCAT_QR_INPUT_CODEWORD_LLRS;
            CHECK(bobcat_qr_model2_geometry(&qp, &g) == BOBCAT_OK);
            CHECK(g.expected_llr_count == g.total_codewords * 8u);
        }
    }

    // Spot-check classic ISO/IEC 18004 Table 9 anchors
    {
        bobcat_qr_model2_params_t p5q{ 5u, BOBCAT_QR_EC_Q, 0u, BOBCAT_QR_INPUT_CODEWORD_LLRS, 0u, 0u };
        bobcat_qr_model2_geometry_t g{};
        CHECK(bobcat_qr_model2_geometry(&p5q, &g) == BOBCAT_OK);
        CHECK(g.group1_blocks == 2u && g.group1_n == 33u && g.group1_k == 15u);
        CHECK(g.group2_blocks == 2u && g.group2_n == 34u && g.group2_k == 16u);
        CHECK(g.total_codewords == 134u && g.data_bytes == 62u && g.remainder_bits == 7u);
    }
    {
        bobcat_qr_model2_params_t p40h{ 40u, BOBCAT_QR_EC_H, 0u, BOBCAT_QR_INPUT_GRID_LLRS, 0u, 0u };
        bobcat_qr_model2_geometry_t g{};
        CHECK(bobcat_qr_model2_geometry(&p40h, &g) == BOBCAT_OK);
        CHECK(g.dimension == 177u && g.total_blocks == 81u);
        CHECK(g.group1_blocks == 20u && g.group1_n == 45u && g.group1_k == 15u);
        CHECK(g.group2_blocks == 61u && g.group2_n == 46u && g.group2_k == 16u);
        CHECK(g.total_codewords == 3706u && g.data_bytes == 1276u && g.remainder_bits == 0u);
    }
}

static void test_qr_masks_glare_unequal_blocks_and_v40() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    uint64_t rng = 0x51524D324B415431ULL;

    // 1. V5-Q (unequal blocks 2x(33,15)+2x(34,16), parity=18 -> t=9 hard, soft Chase recovers glare + bit flips)
    // across ALL 8 QR mask patterns 0..7 in GRID_LLRS mode!
    for (uint32_t mask = 0u; mask < 8u; ++mask) {
        bobcat_qr_model2_params_t qp{ 5u, BOBCAT_QR_EC_Q, mask, BOBCAT_QR_INPUT_GRID_LLRS, 0u, 0u };
        bobcat_qr_model2_geometry_t g{};
        CHECK(bobcat_qr_model2_geometry(&qp, &g) == BOBCAT_OK);

        AlignedArena ws(g.workspace_bytes), msg(g.data_bytes), grid(g.expected_llr_count), dec(g.data_bytes);
        AlignedArena llr16_ar(g.expected_llr_count * sizeof(int16_t));
        AlignedArena llr8_ar(g.expected_llr_count * sizeof(int8_t));
        auto *mp = static_cast<uint8_t *>(msg.ptr);
        for (size_t i = 0u; i < g.data_bytes; ++i) mp[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);

        CHECK(bobcat_qr_model2_encode(&ctx, &qp, msg.ro(g.data_bytes), ws.rw(g.workspace_bytes), grid.rw(g.expected_llr_count)) == BOBCAT_OK);

        auto *gp = static_cast<const uint8_t *>(grid.ptr);
        auto *llr16 = static_cast<int16_t *>(llr16_ar.ptr);
        auto *llr8  = static_cast<int8_t *>(llr8_ar.ptr);
        for (size_t idx = 0u; idx < g.expected_llr_count; ++idx) {
            llr16[idx] = (gp[idx] != 0u) ? -6400 : 6400;
            llr8[idx]  = (gp[idx] != 0u) ? -100 : 100;
        }
        // Inject a 4x4 specular glare erasure patch (16 modules with LLR == 0!) + 8 inverted weak modules!
        for (uint32_t r = 14u; r < 18u; ++r) {
            for (uint32_t c = 14u; c < 18u; ++c) {
                const size_t idx = static_cast<size_t>(r) * g.dimension + c;
                llr16[idx] = 0;
                llr8[idx] = 0;
            }
        }
        for (uint32_t k = 0u; k < 8u; ++k) {
            const uint32_t r = 10u + (k % 8u);
            const uint32_t c = 22u + (k / 4u) * 3u;
            const size_t idx = static_cast<size_t>(r) * g.dimension + c;
            llr16[idx] = (llr16[idx] > 0) ? int16_t{-64} : int16_t{64};
            llr8[idx]  = (llr8[idx]  > 0) ? int8_t{-1}   : int8_t{1};
        }

        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.looks = g.total_blocks;
        pol.fa_bits = 24u;
        pol.odds_bits = 8u;

        bobcat_rx_t rx16{ &pol, bobcat_llr_i16(llr16, g.expected_llr_count), bobcat_llr_empty() };
        bobcat_soft_result_t rep{};
        CHECK(bobcat_qr_model2_decode_soft(&ctx, &qp, &rx16, ws.rw(g.workspace_bytes), dec.rw(g.data_bytes), &rep) == BOBCAT_OK);
        CHECK(rep.verify.accepted == 1u);
        CHECK(memcmp(dec.ptr, msg.ptr, g.data_bytes) == 0);

        if (mask == 3u) {
            memset(dec.ptr, 0, g.data_bytes);
            bobcat_verify_policy_t pol8 = pol;
            pol8.llr_scale_q16 = 2u * 65536u;
            bobcat_rx_t rx8{ &pol8, bobcat_llr_i8(llr8, g.expected_llr_count), bobcat_llr_empty() };
            CHECK(bobcat_qr_model2_decode_soft(&ctx, &qp, &rx8, ws.rw(g.workspace_bytes), dec.rw(g.data_bytes), &rep) == BOBCAT_OK);
            CHECK(rep.verify.accepted == 1u);
            CHECK(memcmp(dec.ptr, msg.ptr, g.data_bytes) == 0);
        }
    }

    // 2. V7-H (version info blocks + 3x3 alignment grid) & V40-H (81 unequal RS blocks, 177x177 = 31,329 grid modules!)
    for (uint32_t ver : { 7u, 40u }) {
        bobcat_qr_model2_params_t qp{ ver, BOBCAT_QR_EC_H, 5u, BOBCAT_QR_INPUT_GRID_LLRS, 0u, 0u };
        bobcat_qr_model2_geometry_t g{};
        CHECK(bobcat_qr_model2_geometry(&qp, &g) == BOBCAT_OK);
        AlignedArena ws(g.workspace_bytes), msg(g.data_bytes), grid(g.expected_llr_count), dec(g.data_bytes);
        AlignedArena llr_ar(g.expected_llr_count * sizeof(int16_t));
        auto *mp = static_cast<uint8_t *>(msg.ptr);
        for (size_t i = 0u; i < g.data_bytes; ++i) mp[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);

        CHECK(bobcat_qr_model2_encode(&ctx, &qp, msg.ro(g.data_bytes), ws.rw(g.workspace_bytes), grid.rw(g.expected_llr_count)) == BOBCAT_OK);
        auto *gp = static_cast<const uint8_t *>(grid.ptr);
        auto *llr = static_cast<int16_t *>(llr_ar.ptr);
        for (size_t idx = 0u; idx < g.expected_llr_count; ++idx) {
            llr[idx] = (gp[idx] != 0u) ? -6400 : 6400;
        }
        // 12x12 glare spot on V40-H (144 erased modules distributed across interleaved blocks!)
        const uint32_t patch = (ver == 40u) ? 16u : 6u;
        for (uint32_t r = 20u; r < 20u + patch; ++r) {
            for (uint32_t c = 20u; c < 20u + patch; ++c) {
                llr[static_cast<size_t>(r) * g.dimension + c] = 0;
            }
        }
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        pol.looks = g.total_blocks;
        pol.fa_bits = 24u;
        pol.odds_bits = 8u;
        bobcat_rx_t rx{ &pol, bobcat_llr_i16(llr, g.expected_llr_count), bobcat_llr_empty() };
        bobcat_soft_result_t rep{};
        CHECK(bobcat_qr_model2_decode_soft(&ctx, &qp, &rx, ws.rw(g.workspace_bytes), dec.rw(g.data_bytes), &rep) == BOBCAT_OK);
        CHECK(rep.verify.accepted == 1u);
        CHECK(memcmp(dec.ptr, msg.ptr, g.data_bytes) == 0);
    }
}

static void test_qr_atomic_vtc_calibration_plan_and_h0() {
    bobcat_context_t scalar_ctx{}, auto_ctx{};
    CHECK(bobcat_context_init(&scalar_ctx, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
    CHECK(bobcat_context_init(&auto_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_qr_model2_params_t qp{ 5u, BOBCAT_QR_EC_Q, 0u, BOBCAT_QR_INPUT_CODEWORD_LLRS, 0u, 0u };
    bobcat_qr_model2_geometry_t g{};
    CHECK(bobcat_qr_model2_geometry(&qp, &g) == BOBCAT_OK);

    AlignedArena ws_r(g.workspace_bytes), ws_g(g.workspace_bytes);
    AlignedArena msg(g.data_bytes), cws(g.total_codewords), dec_r(g.data_bytes), dec_g(g.data_bytes);
    AlignedArena llr_ar(g.expected_llr_count * sizeof(int16_t));

    uint64_t rng = 0x515241544F4D4943ULL;
    auto *mp = static_cast<uint8_t *>(msg.ptr);
    for (size_t i = 0u; i < g.data_bytes; ++i) mp[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);

    // Plan encode + cross-ISA parity
    bobcat_plan_spec_t pspec = bobcat_plan_for_qr_model2(&qp);
    size_t pbytes = 0u;
    CHECK(bobcat_plan_storage_bytes(&pspec, &pbytes) == BOBCAT_OK);
    AlignedArena parena(pbytes);
    const bobcat_plan_t *plan = nullptr;
    CHECK(bobcat_plan_init(&auto_ctx, &pspec, parena.rw(pbytes), &plan) == BOBCAT_OK);
    CHECK(bobcat_plan_encode(plan, msg.ro(g.data_bytes), ws_g.rw(g.workspace_bytes), cws.rw(g.total_codewords)) == BOBCAT_OK);

    auto *cwp = static_cast<const uint8_t *>(cws.ptr);
    auto *llr = static_cast<int16_t *>(llr_ar.ptr);
    for (size_t b = 0u; b < g.expected_llr_count; ++b) {
        llr[b] = get_bit_msb(cwp, b) ? -6400 : 6400;
    }
    // Flip 4 symbols in block 0, 5 symbols in block 3
    for (uint32_t s = 0u; s < 4u; ++s) {
        const size_t cw_idx = static_cast<size_t>(s) * 4u + 0u; // block 0
        llr[cw_idx * 8u + 0u] = (llr[cw_idx * 8u + 0u] > 0) ? int16_t{-64} : int16_t{64};
    }
    for (uint32_t s = 0u; s < 5u; ++s) {
        const size_t cw_idx = static_cast<size_t>(s) * 4u + 3u; // block 3
        llr[cw_idx * 8u + 3u] = (llr[cw_idx * 8u + 3u] > 0) ? int16_t{-64} : int16_t{64};
    }

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 8u;

    // 1. Calibration guard: looks = 3 < total_blocks (4) MUST fail closed with BOBCAT_ERR_CALIBRATION!
    pol.looks = 3u;
    bobcat_rx_t rx{ &pol, bobcat_llr_i16(llr, g.expected_llr_count), bobcat_llr_empty() };
    bobcat_soft_result_t rep_r{}, rep_g{};
    CHECK(bobcat_qr_model2_decode_soft(&auto_ctx, &qp, &rx, ws_g.rw(g.workspace_bytes), dec_g.rw(g.data_bytes), &rep_g) == BOBCAT_ERR_CALIBRATION);

    // 2. Valid looks = 4 -> cross-ISA bit-exact parity + Plan decode_soft
    pol.looks = 4u;
    CHECK(bobcat_qr_model2_decode_soft(&scalar_ctx, &qp, &rx, ws_r.rw(g.workspace_bytes), dec_r.rw(g.data_bytes), &rep_r) == BOBCAT_OK);
    CHECK(bobcat_plan_decode_soft(plan, &rx, bobcat_ro_t{ nullptr, 0u }, ws_g.rw(g.workspace_bytes), dec_g.rw(g.data_bytes), &rep_g, 1u) == BOBCAT_OK);
    CHECK(memcmp(dec_r.ptr, msg.ptr, g.data_bytes) == 0);
    CHECK(memcmp(dec_r.ptr, dec_g.ptr, g.data_bytes) == 0);
    CHECK(memcmp(&rep_r, &rep_g, sizeof(rep_r)) == 0);

    // 3. Atomic 2-Step Non-Mutation: blocks 0..2 are 100% clean, ONLY block 3 has 22 hard symbol inversions (> d_min = 19)!
    for (size_t b = 0u; b < g.expected_llr_count; ++b) {
        llr[b] = get_bit_msb(cwp, b) ? -2400 : 2400;
    }
    for (uint32_t s = 0u; s < 22u; ++s) {
        const size_t cw_idx = (s < 15u) ? (static_cast<size_t>(s) * 4u + 3u)
                                        : (62u + static_cast<size_t>(s - 15u) * 4u + 3u);
        for (uint32_t bit = 0u; bit < 8u; ++bit) {
            llr[cw_idx * 8u + bit] = static_cast<int16_t>(-llr[cw_idx * 8u + bit]);
        }
    }
    memset(dec_g.ptr, 0xA5, g.data_bytes);
    const bobcat_status_t bad_st = bobcat_qr_model2_decode_soft(&auto_ctx, &qp, &rx, ws_g.rw(g.workspace_bytes), dec_g.rw(g.data_bytes), &rep_g);
    CHECK(bad_st == BOBCAT_ERR_UNCORRECTABLE || bad_st == BOBCAT_ERR_REJECTED_UNVERIFIED);
    for (size_t i = 0u; i < g.data_bytes; ++i) {
        CHECK(static_cast<const uint8_t *>(dec_g.ptr)[i] == 0xA5u);
    }

    // 4. H0 pure-noise trials (256 frames) -> 0 false accepts & 0 output mutations
    for (uint32_t trial = 0u; trial < 256u; ++trial) {
        for (size_t b = 0u; b < g.expected_llr_count; ++b) {
            llr[b] = static_cast<int16_t>(static_cast<int32_t>(splitmix64(&rng) % 1601ULL) - 800);
        }
        const bobcat_status_t h0_st = bobcat_qr_model2_decode_soft(&auto_ctx, &qp, &rx, ws_g.rw(g.workspace_bytes), dec_g.rw(g.data_bytes), &rep_g);
        CHECK(h0_st != BOBCAT_OK);
        CHECK(static_cast<const uint8_t *>(dec_g.ptr)[0] == 0xA5u);
    }

    // 5. C++20 wrappers check
    bobcat::soft_decision::Context cctx{};
    CHECK(bobcat::soft_decision::Context::create(&cctx, BOBCAT_ISA_AUTO) == BOBCAT_OK);
    bobcat_qr_model2_geometry_t cg{};
    CHECK(bobcat::soft_decision::qr_model2_geometry(qp, &cg) == BOBCAT_OK);
    CHECK(cg.data_bytes == 62u);
}

static void test_qr_self_describing_auto_version_and_format() {
    bobcat_context_t auto_ctx{}, scalar_ctx{};
    CHECK(bobcat_context_init(&auto_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_context_init(&scalar_ctx, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

    AlignedArena ws_a(BOBCAT_QR_MAX_WORKSPACE_BYTES);
    AlignedArena ws_s(BOBCAT_QR_MAX_WORKSPACE_BYTES);
    AlignedArena grid_ar(177u * 177u);
    AlignedArena llr_ar((177u * 177u) * sizeof(int16_t));
    AlignedArena msg_ar(BOBCAT_QR_MAX_DATA_BYTES);
    AlignedArena dec_a(BOBCAT_QR_MAX_DATA_BYTES);
    AlignedArena dec_s(BOBCAT_QR_MAX_DATA_BYTES);

    struct Case {
        uint32_t version;
        uint32_t ec_level;
        uint32_t mask_pattern;
    };
    static constexpr Case kCases[] = {
        {  1u, BOBCAT_QR_EC_L, 0u },
        {  5u, BOBCAT_QR_EC_Q, 3u },
        {  7u, BOBCAT_QR_EC_M, 5u },
        { 40u, BOBCAT_QR_EC_H, 7u },
    };

    uint64_t rng = 0x51524155544F3236ULL;
    for (const auto &tc : kCases) {
        bobcat_qr_model2_params_t enc_p{};
        enc_p.version = tc.version;
        enc_p.ec_level = tc.ec_level;
        enc_p.mask_pattern = tc.mask_pattern;
        enc_p.input_kind = BOBCAT_QR_INPUT_GRID_LLRS;
        enc_p.soft_mode = 0u;
        enc_p.flags = 0u;

        bobcat_qr_model2_geometry_t g{};
        CHECK(bobcat_qr_model2_geometry(&enc_p, &g) == BOBCAT_OK);
        auto *mp = static_cast<uint8_t *>(msg_ar.ptr);
        for (size_t i = 0u; i < g.data_bytes; ++i) {
            mp[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        }
        const size_t grid_n = static_cast<size_t>(g.dimension) * g.dimension;
        CHECK(bobcat_qr_model2_encode(&auto_ctx, &enc_p, msg_ar.ro(g.data_bytes),
                                      ws_a.rw(BOBCAT_QR_MAX_WORKSPACE_BYTES),
                                      grid_ar.rw(grid_n)) == BOBCAT_OK);

        const auto *gp = static_cast<const uint8_t *>(grid_ar.ptr);
        auto *llr = static_cast<int16_t *>(llr_ar.ptr);
        for (size_t i = 0u; i < grid_n; ++i) {
            llr[i] = (gp[i] != 0u) ? int16_t{-3200} : int16_t{3200};
        }
        llr[8u * g.dimension + 0u] = static_cast<int16_t>(-llr[8u * g.dimension + 0u]);
        llr[8u * g.dimension + 2u] = static_cast<int16_t>(-llr[8u * g.dimension + 2u]);
        if (tc.version >= 7u) {
            llr[static_cast<size_t>(g.dimension - 11u) * g.dimension + 0u] =
                static_cast<int16_t>(-llr[static_cast<size_t>(g.dimension - 11u) * g.dimension + 0u]);
            llr[static_cast<size_t>(g.dimension - 10u) * g.dimension + 1u] =
                static_cast<int16_t>(-llr[static_cast<size_t>(g.dimension - 10u) * g.dimension + 1u]);
        }

        bobcat_qr_model2_params_t dec_p{};
        dec_p.version = 0u;
        dec_p.ec_level = 99u;
        dec_p.mask_pattern = 99u;
        dec_p.input_kind = BOBCAT_QR_INPUT_GRID_LLRS;
        dec_p.soft_mode = 0u;
        dec_p.flags = BOBCAT_QR_FLAG_AUTO_FORMAT;

        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
        bobcat_rx_t rx{ &pol, bobcat_llr_i16(llr, grid_n), bobcat_llr_empty() };

        memset(dec_a.ptr, 0xA5, BOBCAT_QR_MAX_DATA_BYTES);
        memset(dec_s.ptr, 0xA5, BOBCAT_QR_MAX_DATA_BYTES);
        bobcat_soft_result_t rep_a{}, rep_s{};
        CHECK(bobcat_qr_model2_decode_soft(&auto_ctx, &dec_p, &rx,
                                           ws_a.rw(BOBCAT_QR_MAX_WORKSPACE_BYTES),
                                           dec_a.rw(BOBCAT_QR_MAX_DATA_BYTES), &rep_a) == BOBCAT_OK);
        CHECK(bobcat_qr_model2_decode_soft(&scalar_ctx, &dec_p, &rx,
                                           ws_s.rw(BOBCAT_QR_MAX_WORKSPACE_BYTES),
                                           dec_s.rw(BOBCAT_QR_MAX_DATA_BYTES), &rep_s) == BOBCAT_OK);
        CHECK(memcmp(dec_a.ptr, msg_ar.ptr, g.data_bytes) == 0);
        CHECK(memcmp(dec_a.ptr, dec_s.ptr, g.data_bytes) == 0);
        CHECK(memcmp(&rep_a, &rep_s, sizeof(rep_a)) == 0);
        uint32_t u_ver = 0u, u_ec = 99u, u_mask = 99u;
        CHECK(rep_a.verify.candidate_count == 1280u);
        CHECK(bobcat_qr_unpack_winner(rep_a.verify.winner, &u_ver, &u_ec, &u_mask) == 1);
        CHECK(u_ver == tc.version && u_ec == tc.ec_level && u_mask == tc.mask_pattern);
        for (size_t i = g.data_bytes; i < BOBCAT_QR_MAX_DATA_BYTES; ++i) {
            CHECK(static_cast<const uint8_t *>(dec_a.ptr)[i] == 0xA5u);
        }

        if (tc.version == 7u) {
            uint32_t rem12 = 8u << 12u;
            for (int bit = 17; bit >= 12; --bit) {
                if (((rem12 >> static_cast<uint32_t>(bit)) & 1u) != 0u) {
                    rem12 ^= (0x1F25u << static_cast<uint32_t>(bit - 12));
                }
            }
            const uint32_t ver18_v8 = (8u << 12u) ^ rem12;
            for (uint32_t i = 0u; i < 18u; ++i) {
                const uint32_t vb = (ver18_v8 >> i) & 1u;
                const uint32_t a = g.dimension - 11u + (i % 3u);
                const uint32_t b = i / 3u;
                llr[static_cast<size_t>(a) * g.dimension + b] = vb ? int16_t{-3200} : int16_t{3200};
                llr[static_cast<size_t>(b) * g.dimension + a] = vb ? int16_t{-3200} : int16_t{3200};
            }
            memset(dec_a.ptr, 0xA5, BOBCAT_QR_MAX_DATA_BYTES);
            bobcat_soft_result_t bad_rep{};
            CHECK(bobcat_qr_model2_decode_soft(&auto_ctx, &dec_p, &rx,
                                               ws_a.rw(BOBCAT_QR_MAX_WORKSPACE_BYTES),
                                               dec_a.rw(BOBCAT_QR_MAX_DATA_BYTES), &bad_rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            for (size_t i = 0u; i < BOBCAT_QR_MAX_DATA_BYTES; ++i) {
                CHECK(static_cast<const uint8_t *>(dec_a.ptr)[i] == 0xA5u);
            }
        }
    }

    bobcat_qr_model2_params_t bad_p{ 0u, 0u, 0u, BOBCAT_QR_INPUT_CODEWORD_LLRS, 0u, BOBCAT_QR_FLAG_AUTO_FORMAT };
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    bobcat_rx_t bad_rx{ &pol, bobcat_llr_i16(static_cast<const int16_t *>(llr_ar.ptr), 441u), bobcat_llr_empty() };
    bobcat_soft_result_t bad_rep{};
    CHECK(bobcat_qr_model2_decode_soft(&auto_ctx, &bad_p, &bad_rx,
                                       ws_a.rw(BOBCAT_QR_MAX_WORKSPACE_BYTES),
                                       dec_a.rw(BOBCAT_QR_MAX_DATA_BYTES), &bad_rep) == BOBCAT_ERR_INVALID_ARG);
    bad_p.input_kind = BOBCAT_QR_INPUT_GRID_LLRS;
    bad_rx.data.count = 442u;
    CHECK(bobcat_qr_model2_decode_soft(&auto_ctx, &bad_p, &bad_rx,
                                       ws_a.rw(BOBCAT_QR_MAX_WORKSPACE_BYTES),
                                       dec_a.rw(BOBCAT_QR_MAX_DATA_BYTES), &bad_rep) == BOBCAT_ERR_INVALID_ARG);
}

int main() {
    test_all_160_iso18004_geometries();
    test_qr_masks_glare_unequal_blocks_and_v40();
    test_qr_atomic_vtc_calibration_plan_and_h0();
    test_qr_self_describing_auto_version_and_format();
    printf("PASS: test_qr_model2_kat (160/160 LaneWord1..V40 geometries + 8 masks + V40-H 81-block glare + self-describing auto-version/format + atomic VTC + 256 H0 trials)\n");
    return 0;
}
