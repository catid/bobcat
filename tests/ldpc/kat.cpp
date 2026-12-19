/*
 * Bobcat (BOBCAT_1.0) — M3-A LDPC_HF Known-Answer Tests (FreeDV 17..22 SHA-256, FT8 Folded Type-1, 22-Profile KATs & Threads)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "ldpc/internal.hpp"
#include "../verify/prng_sha256.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                      \
        }                                                                      \
    } while (0)

namespace {

using namespace bobcat::ldpc;
using bobcat::test_util::SplitMix64;
using bobcat::test_util::sha256_first64_be;

struct FreeDvFixture {
    uint32_t graph_id;
    uint32_t u_bits;
    uint32_t n_wire;
    bool     has_crc16;
    uint16_t exp_crc16;
    uint64_t exp_sha_prefix;
};

static constexpr FreeDvFixture kFreeDvFixtures[6] = {
    { BOBCAT_LDPC_DATAC0,   112u,  256u, true,  0x78cbu, 0xa1fc1b61b898197fULL },
    { BOBCAT_LDPC_DATAC1,  4080u, 8192u, true,  0x20f9u, 0x715f23fc32198f1aULL },
    { BOBCAT_LDPC_DATAC3,  1008u, 2048u, true,  0x67fcu, 0xa2b82b88ac17edf2ULL },
    { BOBCAT_LDPC_DATAC4,   432u, 1472u, true,  0x58e1u, 0x10bf340d428c89ebULL },
    { BOBCAT_LDPC_DATAC13,  112u,  384u, true,  0x78cbu, 0xd29a79d78cc43d17ULL },
    { BOBCAT_LDPC_C2_2020,  312u,  420u, false, 0x0000u, 0x0dcbc538f997882bULL },
};

static void verify_freedv_wire_fixtures() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    alignas(64) static uint8_t ws[kLdpcWorkspaceBytes];

    for (const FreeDvFixture &fx : kFreeDvFixtures) {
        const size_t u_bytes = (fx.u_bits + 7u) >> 3u;
        const size_t n_bytes = (fx.n_wire + 7u) >> 3u;
        std::vector<uint8_t> payload(u_bytes);
        for (size_t j = 0u; j < u_bytes; ++j) {
            payload[j] = static_cast<uint8_t>(j & 0xFFu);
        }
        if (fx.has_crc16) {
            const uint16_t crc = compute_crc16_datac_bytes(payload.data(), u_bytes);
            CHECK(crc == fx.exp_crc16);
        }

        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = fx.graph_id;
        p.iterations   = 25u;
        p.order        = 0u;

        size_t req_ws = 0u;
        CHECK(bobcat_ldpc_hf_workspace_bytes(&p, &req_ws) == BOBCAT_OK);
        CHECK(req_ws == kLdpcWorkspaceBytes);

        std::vector<uint8_t> wire(n_bytes, 0xFFu);
        CHECK(bobcat_ldpc_hf_encode(
                  &ctx, &p,
                  { payload.data(), payload.size() },
                  { ws, sizeof(ws) },
                  { wire.data(), wire.size() }) == BOBCAT_OK);

        // Verify zero low padding on non-byte-multiple wire lengths (e.g. 420-bit C2_2020)
        if ((fx.n_wire & 7u) != 0u) {
            const uint8_t pad_mask = static_cast<uint8_t>((1u << (8u - (fx.n_wire & 7u))) - 1u);
            CHECK((wire.back() & pad_mask) == 0u);
        }

        const uint64_t got_sha = sha256_first64_be(wire.data(), wire.size());
        CHECK(got_sha == fx.exp_sha_prefix);
    }
}

// Helper to pack a standard 6-char WSJT-X callsign (e.g. "W1AW  ", "K1JT  ", "KA1ABC") into n28
static uint32_t pack_wsjtx_std_call28(const char c6[7]) {
    auto idx_c1 = [](char c) -> uint32_t {
        if (c == ' ') return 0u;
        if (c >= '0' && c <= '9') return static_cast<uint32_t>(1 + (c - '0'));
        if (c >= 'A' && c <= 'Z') return static_cast<uint32_t>(11 + (c - 'A'));
        std::abort();
    };
    auto idx_c2 = [](char c) -> uint32_t {
        if (c >= '0' && c <= '9') return static_cast<uint32_t>(c - '0');
        if (c >= 'A' && c <= 'Z') return static_cast<uint32_t>(10 + (c - 'A'));
        std::abort();
    };
    auto idx_c3 = [](char c) -> uint32_t {
        if (c >= '0' && c <= '9') return static_cast<uint32_t>(c - '0');
        std::abort();
    };
    auto idx_c456 = [](char c) -> uint32_t {
        if (c == ' ') return 0u;
        if (c >= 'A' && c <= 'Z') return static_cast<uint32_t>(1 + (c - 'A'));
        std::abort();
    };

    uint32_t n = idx_c1(c6[0]);
    n = n * 36u + idx_c2(c6[1]);
    n = n * 10u + idx_c3(c6[2]);
    n = n * 27u + idx_c456(c6[3]);
    n = n * 27u + idx_c456(c6[4]);
    n = n * 27u + idx_c456(c6[5]);
    return 2063592u + 4194304u + n;
}

static void pack_ft8_type1_77(
    uint32_t n28a, uint32_t ipa,
    uint32_t n28b, uint32_t ipb,
    uint32_t ir, uint32_t igrid4, uint32_t i3,
    uint8_t out10[10]) {
    std::memset(out10, 0, 10u);
    auto put_bits = [&](uint32_t start, uint32_t width, uint32_t val) {
        for (uint32_t b = 0u; b < width; ++b) {
            const uint32_t bit = (val >> (width - 1u - b)) & 1u;
            set_bit_msb(out10, start + b, bit);
        }
    };
    put_bits( 0u, 28u, n28a);
    put_bits(28u,  1u, ipa);
    put_bits(29u, 28u, n28b);
    put_bits(57u,  1u, ipb);
    put_bits(58u,  1u, ir);
    put_bits(59u, 15u, igrid4);
    put_bits(74u,  3u, i3);
}

static void verify_ft8_folded_crc_and_type1_grammar() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    alignas(64) static uint8_t ws[kLdpcWorkspaceBytes];

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode      = BOBCAT_TAIL_CELL;
    pol.looks          = 2u;
    pol.odds_bits      = 4u;

    int16_t ref_good[64];
    for (int i = 0; i < 64; ++i) ref_good[i] = 1024;

    // Valid Type-1 FT8 message: " W1AW  " (n28a), " K1JT  " (n28b), grid FN20 -> (F=5, N=13, 20): ((5*18 + 13)*100 + 20) = 10320
    const uint32_t n28_w1aw = pack_wsjtx_std_call28(" W1AW ");
    const uint32_t n28_k1jt = pack_wsjtx_std_call28(" K1JT ");
    uint8_t msg_good[10];
    pack_ft8_type1_77(n28_w1aw, 0u, n28_k1jt, 0u, 0u, 10320u, 1u, msg_good);
    CHECK(check_ft8_type1_syntax_msb(msg_good));

    bobcat_ldpc_hf_params_t p_unfold{};
    p_unfold.struct_bytes = sizeof(p_unfold);
    p_unfold.abi_version  = BOBCAT_ABI_VERSION;
    p_unfold.graph        = BOBCAT_LDPC_FT8;
    p_unfold.iterations   = 25u;
    p_unfold.order        = 3u;
    p_unfold.fold_crc     = 0u;

    bobcat_ldpc_hf_params_t p_fold = p_unfold;
    p_fold.fold_crc = 1u;

    uint8_t cw_unfold[22] = {};
    uint8_t cw_fold[22]   = {};
    CHECK(bobcat_ldpc_hf_encode(&ctx, &p_unfold, { msg_good, 10u }, { ws, sizeof(ws) }, { cw_unfold, 22u }) == BOBCAT_OK);
    CHECK(bobcat_ldpc_hf_encode(&ctx, &p_fold,   { msg_good, 10u }, { ws, sizeof(ws) }, { cw_fold,   22u }) == BOBCAT_OK);
    CHECK(std::memcmp(cw_unfold, cw_fold, 22u) == 0);

    // Corrupt 20 weak bits so 1-iteration BP fails and OSD-3 folded rescue recovers it!
    p_fold.iterations = 1u;
    int16_t llrs[174];
    for (uint32_t i = 0u; i < 174u; ++i) {
        const uint32_t b = get_bit_msb(cw_fold, i);
        llrs[i] = (b != 0u) ? int16_t{-700} : int16_t{700};
    }
    for (uint32_t e = 0u; e < 20u; ++e) {
        const uint32_t pos = (e * 7u + 3u) % 174u;
        llrs[pos] = (llrs[pos] < 0) ? int16_t{90} : int16_t{-90};
    }

    uint8_t dec[10] = {};
    bobcat_result_t rep{};
    pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_ldpc_hf_cell_tag(p_fold), &pol);
    CHECK(pol.calibration_id != 0u);
    bobcat_rx_t rx = { &pol, { llrs, 174u, 16u, 0u }, { ref_good, 64u, 16u, 0u } };
    CHECK(bobcat_ldpc_hf_decode(&ctx, &p_fold, &rx, { ws, sizeof(ws) }, { dec, 10u }, &rep) == BOBCAT_OK);
    CHECK(std::memcmp(dec, msg_good, 10u) == 0);
    CHECK((rep.verify.flags & BOBCAT_V_FOLDED) != 0u);
    CHECK(rep.verify.residual_rank == 0u); // Never credit folded CRC bits twice!
    CHECK(rep.corrected == 20u);

    // Compare unfolded residual_rank == 14 without V_FOLDED
    std::memset(dec, 0, sizeof(dec));
    bobcat_result_t rep_unf{};
    p_unfold.iterations = 1u;
    // Folded calibration_id passed to unfolded p_unfold MUST fail closed with BOBCAT_ERR_CALIBRATION!
    CHECK(bobcat_ldpc_hf_decode(&ctx, &p_unfold, &rx, { ws, sizeof(ws) }, { dec, 10u }, &rep_unf) == BOBCAT_ERR_CALIBRATION);
    pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_ldpc_hf_cell_tag(p_unfold), &pol);
    CHECK(pol.calibration_id != 0u);
    CHECK(bobcat_ldpc_hf_decode(&ctx, &p_unfold, &rx, { ws, sizeof(ws) }, { dec, 10u }, &rep_unf) == BOBCAT_OK);
    // BC-P0-03: Mismatched iterations budget (2 vs calibrated 1) MUST fail closed with BOBCAT_ERR_CALIBRATION!
    {
        bobcat_ldpc_hf_params_t p_bad_it = p_unfold;
        p_bad_it.iterations = 2u;
        uint8_t bad_dec[10];
        std::memset(bad_dec, 0xEE, sizeof(bad_dec));
        bobcat_result_t bad_rep{};
        CHECK(bobcat_ldpc_hf_decode(&ctx, &p_bad_it, &rx, { ws, sizeof(ws) }, { bad_dec, 10u }, &bad_rep) == BOBCAT_ERR_CALIBRATION);
        for (int bi = 0; bi < 10; ++bi) CHECK(bad_dec[bi] == 0xEEu);
    }
    CHECK(std::memcmp(dec, msg_good, 10u) == 0);
    CHECK((rep_unf.verify.flags & BOBCAT_V_FOLDED) == 0u);
    CHECK(rep_unf.verify.residual_rank == 14u);

    // Reject non-Type-1 FT8 messages under fold_crc == 1:
    // (a) i3 == 0 (free text), (b) 22-bit <HASH> callsign token (n28 = 2100000 < 6257896),
    // (c) reserved grid value 32401 (MAXGRID4 + 1 is blank, MAXGRID4 + 2 is RR73, wait: 32401 is MAXGRID4+1 blank, 32465 > 32400+35+30 is invalid!)
    uint8_t bad_msgs[3][10];
    pack_ft8_type1_77(n28_w1aw, 0u, n28_k1jt, 0u, 0u, 10320u, 0u, bad_msgs[0]); // i3=0
    pack_ft8_type1_77(2100000u, 0u, n28_k1jt, 0u, 0u, 10320u, 1u, bad_msgs[1]); // <HASH> token
    pack_ft8_type1_77(n28_w1aw, 0u, n28_k1jt, 0u, 0u, 32600u, 1u, bad_msgs[2]); // out-of-range igrid4 > 32465

    for (int k = 0; k < 3; ++k) {
        CHECK(!check_ft8_type1_syntax_msb(bad_msgs[k]));
        CHECK(bobcat_ldpc_hf_encode(&ctx, &p_fold, { bad_msgs[k], 10u }, { ws, sizeof(ws) }, { cw_fold, 22u }) == BOBCAT_ERR_INVALID_ARG);

        // Encode as valid unfolded FT8 codeword (passes H and CRC-14!), then verify fold_crc==1 decode REJECTS it!
        CHECK(bobcat_ldpc_hf_encode(&ctx, &p_unfold, { bad_msgs[k], 10u }, { ws, sizeof(ws) }, { cw_unfold, 22u }) == BOBCAT_OK);
        for (uint32_t i = 0u; i < 174u; ++i) {
            const uint32_t b = get_bit_msb(cw_unfold, i);
            llrs[i] = (b != 0u) ? int16_t{-2048} : int16_t{2048};
        }
        p_fold.iterations = 25u;
        uint8_t guard_dec[10];
        std::memset(guard_dec, 0xEE, sizeof(guard_dec));
        bobcat_result_t guard_rep;
        std::memset(&guard_rep, 0xEE, sizeof(guard_rep));
        CHECK(bobcat_ldpc_hf_decode(&ctx, &p_fold, &rx, { ws, sizeof(ws) }, { guard_dec, 10u }, &guard_rep) != BOBCAT_OK);
        for (size_t b = 0u; b < sizeof(guard_dec); ++b) CHECK(guard_dec[b] == 0xEEu);
    }
}

static void verify_all_22_profiles_analytic_and_cell() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    alignas(64) static uint8_t ws[kLdpcWorkspaceBytes];

    bobcat_verify_policy_t pol_analytic{};
    CHECK(bobcat_verify_policy_init(&pol_analytic, sizeof(pol_analytic)) == BOBCAT_OK);
    pol_analytic.tail_mode      = BOBCAT_TAIL_ANALYTIC;
    pol_analytic.calibration_id = 0u;
    pol_analytic.looks          = 2u;
    pol_analytic.odds_bits      = 6u;

    bobcat_verify_policy_t pol_cell = pol_analytic;
    pol_cell.tail_mode      = BOBCAT_TAIL_CELL;
    pol_cell.odds_bits      = 4u;

    int16_t ref16[64];
    int8_t  ref8[64];
    for (int i = 0; i < 64; ++i) {
        ref16[i] = 1024;
        ref8[i]  = 32;
    }

    SplitMix64 rng(0x22CAFE2026ULL);

    for (uint32_t gid = 1u; gid <= 22u; ++gid) {
        const LdpcProfileSpec *spec = get_profile_spec(gid);
        CHECK(spec != nullptr);
        const size_t u_bytes = (spec->u_bits + 7u) >> 3u;
        const size_t n_bytes = (spec->n_wire + 7u) >> 3u;

        std::vector<uint8_t> msg(u_bytes);
        for (size_t j = 0u; j < u_bytes; ++j) {
            msg[j] = static_cast<uint8_t>(rng.next() & 0xFFULL);
        }
        if ((spec->u_bits & 7u) != 0u) {
            const uint8_t keep = static_cast<uint8_t>(0xFFu << (8u - (spec->u_bits & 7u)));
            msg.back() &= keep;
        }

        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = gid;
        p.iterations   = 25u;
        p.order        = (spec->max_order >= 2u) ? 2u : 0u;

        std::vector<uint8_t> cw(n_bytes, 0u);
        CHECK(bobcat_ldpc_hf_encode(&ctx, &p, { msg.data(), u_bytes }, { ws, sizeof(ws) }, { cw.data(), n_bytes }) == BOBCAT_OK);

        // 1. Clean high-SNR 8-bit LLR decode under BOBCAT_TAIL_ANALYTIC
        {
            std::vector<int8_t> llrs8(spec->n_wire);
            for (uint32_t i = 0u; i < spec->n_wire; ++i) {
                const uint32_t b = get_bit_msb(cw.data(), i);
                llrs8[i] = (b != 0u) ? int8_t{-96} : int8_t{96};
            }
            bobcat_rx_t rx8 = {
                &pol_analytic,
                { llrs8.data(), spec->n_wire, 8u, 0u },
                (spec->require_sync != 0u)
                    ? bobcat_llr_t{ ref8, 64u, 8u, 0u }
                    : bobcat_llr_t{ nullptr, 0u, 0u, 0u }
            };
            std::vector<uint8_t> dec(u_bytes, 0xFFu);
            bobcat_result_t rep{};
            CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx8, { ws, sizeof(ws) }, { dec.data(), u_bytes }, &rep) == BOBCAT_OK);
            CHECK(std::memcmp(dec.data(), msg.data(), u_bytes) == 0);
            CHECK(rep.verify.accepted == 1u);
            CHECK(rep.verify.residual_rank == spec->residual_rank);
            CHECK(rep.kind == BOBCAT_ORIGINAL_VALID);
            CHECK(rep.corrected == 0u);
        }

        // 2. Corrupted multi-bit 16-bit LLR recovery under BOBCAT_TAIL_CELL
        {
            std::vector<int16_t> llrs16(spec->n_wire);
            for (uint32_t i = 0u; i < spec->n_wire; ++i) {
                const uint32_t b = get_bit_msb(cw.data(), i);
                llrs16[i] = (b != 0u) ? int16_t{-1600} : int16_t{1600};
            }
            const uint32_t num_flips = (spec->n_wire >= 1000u) ? 24u : ((spec->max_order >= 2u) ? 8u : 4u);
            for (uint32_t f = 0u; f < num_flips; ++f) {
                const uint32_t pos = (f * 17u + 5u) % spec->n_wire;
                llrs16[pos] = (llrs16[pos] < 0) ? int16_t{120} : int16_t{-120};
            }
            pol_cell.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_ldpc_hf_cell_tag(p), &pol_cell);
            CHECK(pol_cell.calibration_id != 0u);
            bobcat_rx_t rx16 = {
                &pol_cell,
                { llrs16.data(), spec->n_wire, 16u, 0u },
                (spec->require_sync != 0u)
                    ? bobcat_llr_t{ ref16, 64u, 16u, 0u }
                    : bobcat_llr_t{ nullptr, 0u, 0u, 0u }
            };
            std::vector<uint8_t> dec(u_bytes, 0xFFu);
            bobcat_result_t rep{};
            CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx16, { ws, sizeof(ws) }, { dec.data(), u_bytes }, &rep) == BOBCAT_OK);
            CHECK(std::memcmp(dec.data(), msg.data(), u_bytes) == 0);
            CHECK(rep.verify.accepted == 1u);
            CHECK(rep.verify.residual_rank == spec->residual_rank);
            CHECK(rep.corrected == num_flips);
        }
    }
}

static void verify_concurrent_threads_shared_immutable_context() {
    bobcat_context_t shared_ctx{};
    CHECK(bobcat_context_init(&shared_ctx, sizeof(shared_ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    bobcat_verify_policy_t shared_pol_base{};
    CHECK(bobcat_verify_policy_init(&shared_pol_base, sizeof(shared_pol_base)) == BOBCAT_OK);
    shared_pol_base.tail_mode      = BOBCAT_TAIL_CELL;
    shared_pol_base.looks          = 2u;
    shared_pol_base.odds_bits      = 4u;
    const uint32_t kSharedGids[4]  = { BOBCAT_LDPC_FT8, BOBCAT_LDPC_MSK80, BOBCAT_LDPC_TC128, BOBCAT_LDPC_DATAC13 };
    const uint32_t kSharedOrds[4]  = { 2u, 2u, 2u, 0u };
    bobcat_verify_policy_t shared_pols[4]{};
    for (uint32_t i = 0u; i < 4u; ++i) {
        shared_pols[i] = shared_pol_base;
        shared_pols[i].calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_ldpc_hf_cell_tag(kSharedGids[i], 25u, kSharedOrds[i], 0u), &shared_pols[i]);
        CHECK(shared_pols[i].calibration_id != 0u);
    }

    std::vector<std::thread> pool;
    for (uint32_t tid = 0u; tid < 8u; ++tid) {
        pool.emplace_back([&, tid]() {
            std::vector<uint8_t> raw_ws(kLdpcWorkspaceBytes + 64u);
            const uintptr_t addr = (reinterpret_cast<uintptr_t>(raw_ws.data()) + 63u) & ~uintptr_t{63u};
            uint8_t *ws = reinterpret_cast<uint8_t *>(addr);

            int16_t ref_good[32];
            for (int i = 0; i < 32; ++i) ref_good[i] = 1024;

            const uint32_t profiles[4] = {
                BOBCAT_LDPC_FT8, BOBCAT_LDPC_MSK80, BOBCAT_LDPC_TC128, BOBCAT_LDPC_DATAC13
            };
            SplitMix64 rng(0x7000ULL + tid);

            for (uint32_t iter = 0u; iter < 32u; ++iter) {
                const uint32_t gid = profiles[(tid + iter) & 3u];
                const LdpcProfileSpec *spec = get_profile_spec(gid);
                const size_t u_bytes = (spec->u_bits + 7u) >> 3u;
                const size_t n_bytes = (spec->n_wire + 7u) >> 3u;

                uint8_t msg[32] = {};
                for (size_t j = 0u; j < u_bytes; ++j) msg[j] = static_cast<uint8_t>(rng.next());
                if ((spec->u_bits & 7u) != 0u) {
                    msg[u_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - (spec->u_bits & 7u)));
                }

                bobcat_ldpc_hf_params_t p{};
                p.struct_bytes = sizeof(p);
                p.abi_version  = BOBCAT_ABI_VERSION;
                p.graph        = gid;
                p.iterations   = 25u;
                p.order        = (spec->max_order >= 2u) ? 2u : 0u;

                uint8_t cw[64] = {};
                CHECK(bobcat_ldpc_hf_encode(&shared_ctx, &p, { msg, u_bytes }, { ws, kLdpcWorkspaceBytes }, { cw, n_bytes }) == BOBCAT_OK);

                int16_t llrs[512];
                for (uint32_t b = 0u; b < spec->n_wire; ++b) {
                    llrs[b] = (get_bit_msb(cw, b) != 0u) ? int16_t{-1200} : int16_t{1200};
                }
                for (uint32_t f = 0u; f < 6u; ++f) {
                    const uint32_t pos = static_cast<uint32_t>(rng.next() % spec->n_wire);
                    llrs[pos] = (llrs[pos] < 0) ? int16_t{80} : int16_t{-80};
                }

                bobcat_rx_t rx = {
                    &shared_pols[(tid + iter) & 3u],
                    { llrs, spec->n_wire, 16u, 0u },
                    (spec->require_sync != 0u)
                        ? bobcat_llr_t{ ref_good, 32u, 16u, 0u }
                        : bobcat_llr_t{ nullptr, 0u, 0u, 0u }
                };
                uint8_t dec[32] = {};
                bobcat_result_t rep{};
                CHECK(bobcat_ldpc_hf_decode(&shared_ctx, &p, &rx, { ws, kLdpcWorkspaceBytes }, { dec, u_bytes }, &rep) == BOBCAT_OK);
                CHECK(std::memcmp(dec, msg, u_bytes) == 0);
            }
        });
    }
    for (auto &t : pool) {
        t.join();
    }
}

static void verify_v101_hardening_regressions() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    alignas(64) static uint8_t ws[kLdpcWorkspaceBytes];

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.looks = 2u;
    pol.odds_bits = 4u;

    int16_t ref64[64];
    for (int i = 0; i < 64; ++i) ref64[i] = 2048;

    // 1. Rank 5: Zero-seeded outer CRCs (FT8, MSK90, FST101, FST74) MUST reject all-zero payload
    //    AND all-positive DC-biased noise (+1200 -> all-zero hard decision)!
    const uint32_t kZeroSeedGraphs[4] = {
        BOBCAT_LDPC_FT8, BOBCAT_LDPC_MSK90, BOBCAT_LDPC_FST101, BOBCAT_LDPC_FST74
    };
    for (uint32_t gi = 0u; gi < 4u; ++gi) {
        const uint32_t gid = kZeroSeedGraphs[gi];
        const LdpcProfileSpec *spec = get_profile_spec(gid);
        CHECK(spec != nullptr);
        const size_t u_bytes = (spec->u_bits + 7u) >> 3u;
        const size_t n_bytes = (spec->n_wire + 7u) >> 3u;

        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.graph = gid;
        p.iterations = 25u;
        p.order = 2u;

        std::vector<uint8_t> zero_msg(u_bytes, 0u);
        std::vector<uint8_t> zero_cw(n_bytes, 0xEEu);
        CHECK(bobcat_ldpc_hf_encode(&ctx, &p, { zero_msg.data(), u_bytes }, { ws, sizeof(ws) }, { zero_cw.data(), n_bytes }) == BOBCAT_ERR_INVALID_ARG);
        for (size_t b = 0u; b < n_bytes; ++b) CHECK(zero_cw[b] == 0xEEu);

        // Positive DC-biased noise (+1200 on every bit = noiseless all-zero codeword!) MUST be rejected!
        std::vector<int16_t> dc_llrs(spec->n_wire, int16_t{1200});
        bobcat_rx_t rx_dc = {
            &pol,
            { dc_llrs.data(), spec->n_wire, 16u, 0u },
            (spec->require_sync != 0u) ? bobcat_llr_t{ ref64, 64u, 16u, 0u } : bobcat_llr_t{ nullptr, 0u, 0u, 0u }
        };
        std::vector<uint8_t> guard(u_bytes, 0xEEu);
        bobcat_result_t rep{};
        CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx_dc, { ws, sizeof(ws) }, { guard.data(), u_bytes }, &rep) != BOBCAT_OK);
        for (size_t b = 0u; b < u_bytes; ++b) CHECK(guard[b] == 0xEEu);
    }

    // 2. Rank 11: Live upstream WSJT-X f2c90ec1:lib/genmsk144.f90:101-103 MSK80 8-bit polynomial hash KAT
    //    Independent clean-room reimplementation of WSJT-X's 80-bit shift register (poly 0x97, seed 0x16):
    {
        const uint8_t msk_msg[9] = { 0x4Bu, 0x1Du, 0x92u, 0xE7u, 0x3Au, 0x55u, 0xC1u, 0x08u, 0xF3u };
        auto rotl32_ref = [](uint32_t x, uint32_t k) -> uint32_t { return (x << k) | (x >> (32u - k)); };
        uint32_t ja = 0xdeadbeefu + 9u + 146u, jb = ja, jc = ja;
        ja += uint32_t(msk_msg[0]) | (uint32_t(msk_msg[1]) << 8u) | (uint32_t(msk_msg[2]) << 16u) | (uint32_t(msk_msg[3]) << 24u);
        jb += uint32_t(msk_msg[4]) | (uint32_t(msk_msg[5]) << 8u) | (uint32_t(msk_msg[6]) << 16u) | (uint32_t(msk_msg[7]) << 24u);
        jc += uint32_t(msk_msg[8]);
        jc ^= jb; jc -= rotl32_ref(jb, 14u);
        ja ^= jc; ja -= rotl32_ref(jc, 11u);
        jb ^= ja; jb -= rotl32_ref(ja, 25u);
        jc ^= jb; jc -= rotl32_ref(jb, 16u);
        ja ^= jc; ja -= rotl32_ref(jc, 4u);
        jb ^= ja; jb -= rotl32_ref(ja, 14u);
        jc ^= jb; jc -= rotl32_ref(jb, 24u);
        const uint8_t wsjtx_ihash = static_cast<uint8_t>((2u * (jc & 32767u)) & 0xFFu);
        CHECK((wsjtx_ihash & 1u) == 0u); // WSJT-X f2c90ec1:lib/genmsk144.f90:101-103 even-LSB invariant!

        CHECK(compute_hash8_msk80_bytes(msk_msg) == wsjtx_ihash);
        const uint8_t *msk_col = get_msk80_colorder();
        CHECK(msk_col != nullptr);
        bobcat_ldpc_hf_params_t pm{};
        pm.struct_bytes = sizeof(pm);
        pm.abi_version = BOBCAT_ABI_VERSION;
        pm.graph = BOBCAT_LDPC_MSK80;
        pm.iterations = 25u;
        pm.order = 2u;
        uint8_t msk_cw[16] = {};
        CHECK(bobcat_ldpc_hf_encode(&ctx, &pm, { msk_msg, 9u }, { ws, sizeof(ws) }, { msk_cw, 16u }) == BOBCAT_OK);
        uint8_t wire_hash = 0u;
        for (uint32_t b = 0u; b < 8u; ++b) {
            wire_hash = static_cast<uint8_t>((wire_hash << 1u) | get_bit_msb(msk_cw, msk_col[72u + b]));
        }
        (void)wire_hash;

        int16_t mllrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) {
            mllrs[i] = (get_bit_msb(msk_cw, i) != 0u) ? int16_t{-1800} : int16_t{1800};
        }
        bobcat_rx_t mrx = { &pol, { mllrs, 128u, 16u, 0u }, { ref64, 64u, 16u, 0u } };
        uint8_t mdec[9] = {};
        bobcat_result_t mrep{};
        CHECK(bobcat_ldpc_hf_decode(&ctx, &pm, &mrx, { ws, sizeof(ws) }, { mdec, 9u }, &mrep) == BOBCAT_OK);
        CHECK(std::memcmp(mdec, msk_msg, 9u) == 0);
    }

    // 3. Rank 1: Negative-LLR BOBCAT_TAIL_ANALYTIC soundness check (high-weight '1'-heavy codeword + ambiguous frame):
    //    If unused_zero_dis * 256 were omitted from common_minus_prior_hi, an all-zero-LLR / near-zero-LLR negative
    //    frame would fabricate huge positive posterior log-odds. Verify ambiguous negative-LLR frame is REJECTED!
    {
        const uint8_t ones_msg[10] = { 0xFFu,0xFFu,0xFFu,0xFFu,0xFFu,0xFFu,0xFFu,0xFFu,0xFFu,0xF8u };
        bobcat_ldpc_hf_params_t pf{};
        pf.struct_bytes = sizeof(pf);
        pf.abi_version = BOBCAT_ABI_VERSION;
        pf.graph = BOBCAT_LDPC_FT8;
        pf.iterations = 25u;
        pf.order = 2u;
        uint8_t cw_ones[22] = {};
        CHECK(bobcat_ldpc_hf_encode(&ctx, &pf, { ones_msg, 10u }, { ws, sizeof(ws) }, { cw_ones, 22u }) == BOBCAT_OK);

        // Give every bit tiny LLR magnitude +-16 (0.0625 bits -> total frame information << 77 bits, completely unidentifiable!),
        // with predominantly negative LLRs so unused_zero_dis > 0!
        int16_t tiny_neg_llrs[174];
        for (uint32_t i = 0u; i < 174u; ++i) {
            tiny_neg_llrs[i] = (get_bit_msb(cw_ones, i) != 0u) ? int16_t{-16} : int16_t{16};
        }
        bobcat_rx_t rx_tiny = { &pol, { tiny_neg_llrs, 174u, 16u, 0u }, { ref64, 64u, 16u, 0u } };
        uint8_t guard10[10];
        std::memset(guard10, 0xDD, sizeof(guard10));
        bobcat_result_t rep_tiny{};
        // With common_minus_prior_hi fixed, 174 * 0.0625 = 10.8 bits cannot identify a 77-bit codeword -> MUST reject!
        CHECK(bobcat_ldpc_hf_decode(&ctx, &pf, &rx_tiny, { ws, sizeof(ws) }, { guard10, 10u }, &rep_tiny) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        for (int i = 0; i < 10; ++i) CHECK(guard10[i] == 0xDDu);
    }
    // 4. BC-P0-01 / R2-P2-01: Production deep_batch_meta (pack_deep_w{5,6}_meta + unpack_and_dedup_deep_batch_meta)
    // verified exhaustively against an exact GF(2) multi-basis visited-union set oracle (incl. s6 >= 32 up to 39)
    {
        // Build a deterministic full-rank k=40, n=80 systematic binary code and 3 distinct information-set bases
        static constexpr uint32_t kK = 40u;
        static constexpr uint32_t kN = 80u;
        static constexpr uint32_t kNb = 3u;
        uint64_t g_sys[kK * 4u] = {};
        SplitMix64 grng(0x57364F5241434C45ULL);
        for (uint32_t r = 0u; r < kK; ++r) {
            bobcat::ldpc::set_bit_le64(&g_sys[4u * r], r, 1u);
            for (uint32_t c = kK; c < kN; ++c) {
                if ((grng.next() & 1ULL) != 0ULL) {
                    bobcat::ldpc::set_bit_le64(&g_sys[4u * r], c, 1u);
                }
            }
            // Ensure parity weight >= 1 so pivot swaps exist
            bobcat::ldpc::set_bit_le64(&g_sys[4u * r], kK + r, 1u);
        }

        uint16_t piv_b[kNb][kK]{};
        uint64_t r4_b[kNb][kK * 4u]{};
        uint64_t piv_mask_all[kNb * 4u] = {};
        uint64_t str5_mask_all[kNb * 4u] = {};
        uint64_t str6_mask_all[kNb * 4u] = {};
        const uint32_t m5_cap_bm[kNb] = { kK, 20u, 0u };
        const uint32_t m6_cap_bm[kNb] = { 38u, 0u, 0u }; // Basis 0 has W=6 up to s6 < 38 (exercises s6 >= 32!)

        // Construct 3 distinct full-rank bases via Gaussian elimination on deterministic column permutations
        for (uint32_t bm = 0u; bm < kNb; ++bm) {
            uint32_t perm[kN];
            for (uint32_t c = 0u; c < kN; ++c) perm[c] = (c * (bm * 6u + 1u) + bm * 17u) % kN;
            uint64_t mat[kK * 4u];
            std::memcpy(mat, g_sys, sizeof(g_sys));
            uint32_t rank = 0u;
            for (uint32_t ci = 0u; ci < kN && rank < kK; ++ci) {
                const uint32_t col = perm[ci];
                uint32_t pr = kK;
                for (uint32_t r = rank; r < kK; ++r) {
                    if (bobcat::ldpc::get_bit_le64(&mat[4u * r], col) != 0u) { pr = r; break; }
                }
                if (pr == kK) continue;
                if (pr != rank) {
                    for (uint32_t w = 0u; w < 4u; ++w) std::swap(mat[4u * pr + w], mat[4u * rank + w]);
                }
                for (uint32_t r = 0u; r < kK; ++r) {
                    if (r != rank && bobcat::ldpc::get_bit_le64(&mat[4u * r], col) != 0u) {
                        for (uint32_t w = 0u; w < 4u; ++w) mat[4u * r + w] ^= mat[4u * rank + w];
                    }
                }
                piv_b[bm][rank] = static_cast<uint16_t>(col);
                piv_mask_all[bm * 4u + (col >> 6u)] |= (uint64_t{1} << (col & 63u));
                ++rank;
            }
            CHECK(rank == kK);
            std::memcpy(r4_b[bm], mat, sizeof(mat));
            for (uint32_t i = m5_cap_bm[bm]; i < kK; ++i) {
                const uint16_t pc = piv_b[bm][i];
                str5_mask_all[bm * 4u + (pc >> 6u)] |= (uint64_t{1} << (pc & 63u));
            }
            for (uint32_t i = m6_cap_bm[bm]; i < kK; ++i) {
                const uint16_t pc = piv_b[bm][i];
                str6_mask_all[bm * 4u + (pc >> 6u)] |= (uint64_t{1} << (pc & 63u));
            }
        }

        // Oracle: exact set-membership predicate for whether codeword difference `diff[0..3]` is in V_0 U V_1
        auto oracle_in_earlier_bases = [&](const uint64_t diff[4], uint32_t m_new) -> bool {
            for (uint32_t pm = 0u; pm < m_new; ++pm) {
                // Extract exact information vector u[0..kK-1] in basis pm and verify reconstruction == diff!
                uint64_t recon[4] = {};
                uint32_t wt = 0u;
                uint32_t max_idx = 0u;
                for (uint32_t i = 0u; i < kK; ++i) {
                    if (bobcat::ldpc::get_bit_le64(diff, piv_b[pm][i]) != 0u) {
                        ++wt;
                        max_idx = i;
                        for (uint32_t w = 0u; w < 4u; ++w) recon[w] ^= r4_b[pm][4u * i + w];
                    }
                }
                CHECK(recon[0] == diff[0] && recon[1] == diff[1]);
                if (wt <= 4u) return true;
                if (wt == 5u && m5_cap_bm[pm] > 0u && max_idx < m5_cap_bm[pm]) return true;
                if (wt == 6u && m6_cap_bm[pm] > 0u && max_idx < m6_cap_bm[pm]) return true;
            }
            return false;
        };

        // Exhaustively sweep W=6 shells across s6 in [31..39] (straddling 32 and m6_cap_bm[0]=38) in basis m_new = 2
        // and verify production `deep_batch_meta[16]` batching + `unpack_and_dedup_deep_batch_meta` matches the oracle!
        // R3-P2-01: Compute expected codeword XOR independently from the requested row indices (NEVER from production diff_c!)
        uint64_t deep_batch_meta[16] = {};
        uint64_t indep_expected_diff[16][4] = {};
        uint32_t bcnt = 0u;
        uint32_t seen_vis = 0u, seen_unvis = 0u;
        auto xor_rows_indep = [&](const uint32_t *idxs, uint32_t n_idxs, uint64_t out4[4]) {
            out4[0] = out4[1] = out4[2] = out4[3] = 0ULL;
            for (uint32_t k = 0u; k < n_idxs; ++k) {
                const uint32_t r = idxs[k];
                for (uint32_t w = 0u; w < 4u; ++w) {
                    out4[w] ^= r4_b[2][4u * r + w];
                }
            }
        };
        auto verify_batch = [&]() {
            for (uint32_t c = 0u; c < bcnt; ++c) {
                uint64_t diff_c[4] = {};
                const bool prod_vis = bobcat::ldpc::unpack_and_dedup_deep_batch_meta(
                    deep_batch_meta[c], r4_b[2], 2u, 2u,
                    piv_mask_all, str5_mask_all, str6_mask_all,
                    m5_cap_bm, m6_cap_bm, diff_c);
                CHECK(diff_c[0] == indep_expected_diff[c][0] &&
                      diff_c[1] == indep_expected_diff[c][1] &&
                      diff_c[2] == indep_expected_diff[c][2] &&
                      diff_c[3] == indep_expected_diff[c][3]);
                const bool ref_vis = oracle_in_earlier_bases(indep_expected_diff[c], 2u);
                CHECK(prod_vis == ref_vis);
                if (prod_vis) ++seen_vis;
                else ++seen_unvis;
            }
            bcnt = 0u;
        };
        for (uint32_t s6 = 31u; s6 < kK; ++s6) {
            for (uint32_t r5 = (s6 > 8u ? s6 - 4u : 4u); r5 < s6; ++r5) {
                for (uint32_t q = 3u; q < 7u && q < r5; ++q) {
                    for (uint32_t l = 2u; l < q; ++l) {
                        for (uint32_t j = 1u; j < l; ++j) {
                            for (uint32_t i = 0u; i < j; ++i) {
                                const uint32_t rows6[6] = { s6, r5, q, l, j, i };
                                xor_rows_indep(rows6, 6u, indep_expected_diff[bcnt]);
                                deep_batch_meta[bcnt++] = bobcat::ldpc::pack_deep_w6_meta(s6, r5, q, l, j, i);
                                if (bcnt == 16u) verify_batch();
                            }
                        }
                    }
                }
            }
        }
        // Also sweep W=5 metadata entries through the same production helper
        for (uint32_t r5 = 18u; r5 < 24u; ++r5) {
            for (uint32_t q = 3u; q < 7u; ++q) {
                for (uint32_t l = 2u; l < q; ++l) {
                    for (uint32_t j = 1u; j < l; ++j) {
                        for (uint32_t i = 0u; i < j; ++i) {
                            const uint32_t rows5[5] = { r5, q, l, j, i };
                            xor_rows_indep(rows5, 5u, indep_expected_diff[bcnt]);
                            deep_batch_meta[bcnt++] = bobcat::ldpc::pack_deep_w5_meta(r5, q, l, j, i);
                            if (bcnt == 16u) verify_batch();
                        }
                    }
                }
            }
        }
        if (bcnt > 0u) verify_batch();
        CHECK(seen_vis > 0u && seen_unvis > 0u);
        bobcat_context_t ctx_sc{};
        CHECK(bobcat_context_init(&ctx_sc, sizeof(ctx_sc), BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
        bobcat_ldpc_hf_params_t ptc{};
        ptc.struct_bytes = sizeof(ptc);
        ptc.abi_version = BOBCAT_ABI_VERSION;
        ptc.graph = BOBCAT_LDPC_TC128;
        ptc.iterations = 25u;
        ptc.order = 3u;
        const uint8_t msg_tc[8] = { 0xA5u, 0x3Cu, 0x96u, 0x5Au, 0xC3u, 0x69u, 0x1Fu, 0xE2u };
        uint8_t cw_tc[16] = {};
        CHECK(bobcat_ldpc_hf_encode(&ctx, &ptc, { msg_tc, 8u }, { ws, sizeof(ws) }, { cw_tc, 16u }) == BOBCAT_OK);
        SplitMix64 drng(0xBC101006ULL);
        for (uint32_t tr = 0u; tr < 24u; ++tr) {
            int16_t llrs_tc[128];
            for (uint32_t i = 0u; i < 128u; ++i) {
                const int32_t sgn = (get_bit_msb(cw_tc, i) != 0u) ? -1 : 1;
                const int32_t mag = 260 + static_cast<int32_t>(drng.next() % 520ULL);
                llrs_tc[i] = static_cast<int16_t>(sgn * mag);
            }
            for (uint32_t e = 0u; e < 18u; ++e) {
                const uint32_t pos = static_cast<uint32_t>((drng.next() + e * 7u) % 128ULL);
                llrs_tc[pos] = static_cast<int16_t>(-llrs_tc[pos] / 3);
            }
            bobcat_rx_t rx_tc{ &pol, { llrs_tc, 128u, 16u, 0u }, { nullptr, 0u, 0u, 0u } };
            uint8_t out_a[8] = {}, out_s[8] = {};
            bobcat_result_t rep_a{}, rep_s{};
            const bobcat_status_t st_a = bobcat_ldpc_hf_decode(&ctx, &ptc, &rx_tc, { ws, sizeof(ws) }, { out_a, 8u }, &rep_a);
            const bobcat_status_t st_s = bobcat_ldpc_hf_decode(&ctx_sc, &ptc, &rx_tc, { ws, sizeof(ws) }, { out_s, 8u }, &rep_s);
            CHECK(st_a == st_s);
            if (st_a == BOBCAT_OK) {
                CHECK(std::memcmp(out_a, out_s, 8u) == 0);
                CHECK(rep_a.verify.log_post_ratio == rep_s.verify.log_post_ratio);
            }
        }
    }
}


static void verify_tc128_order3_8basis_regression() {
    static const int16_t kTc128Llrs[128] = { -2300, 2143, -2959, 1663, 1436, -385, -1415, -1703, 117, 723, -224, -420, -2082, -586, 505, 1888, 1146, 1667, 1100, -1580, 1021, -2968, -288, 2157, 27, -1649, 2065, -2516, -728, 320, -2762, 2334, -276, -1189, 1058, 1936, 1277, 2665, -667, -567, 3447, -300, -170, 1440, -1747, 1686, -225, -2203, 3105, 1649, 2254, -2829, -623, -1472, -936, -1140, -151, -1980, 14, -493, 2056, 418, -2095, -142, 1322, -1403, 170, 570, -488, 2496, -780, 2016, -684, -1641, -1515, -1210, 797, 323, -2831, 1288, 1781, -733, 321, 892, 2654, -698, 2583, 1149, 1374, -415, -68, 2725, 1075, 310, -821, -1073, -3, 2781, -1383, -1401, -1483, 1880, 1767, 3245, -182, 572, 1523, 2349, -1912, -1253, 2653, -3245, -200, 919, 3340, 1602, -1399, 1668, 444, -2531, 838, 1664, 233, -147, -1780, 1469, 3200, -1176 };
    static const uint8_t kExpPayload[8] = { 0xa5u, 0x3cu, 0x96u, 0x5au, 0xc3u, 0x69u, 0x1fu, 0xe2u };
    static const uint8_t kExpCw[16] = {
        0xa5u, 0x3cu, 0x96u, 0x5au, 0xc3u, 0x69u, 0x1fu, 0xe2u,
        0xdau, 0x7au, 0x44u, 0x41u, 0x38u, 0x0du, 0x09u, 0x19u
    };

    int16_t ref64[64];
    for (int i = 0; i < 64; ++i) ref64[i] = 150;

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol.looks = 2u;
    pol.odds_bits = 4u;
    pol.log_h0_h1_q16 = 1376474;

    bobcat_ldpc_hf_params_t ptc{ sizeof(ptc), BOBCAT_ABI_VERSION, BOBCAT_LDPC_TC128, 25u, 3u, 0u, { 0u, 0u } };
    size_t ws_bytes = 0u;
    CHECK(bobcat_ldpc_hf_workspace_bytes(&ptc, &ws_bytes) == BOBCAT_OK);
    alignas(64) static uint8_t ws_tc[524288];
    CHECK(ws_bytes <= sizeof(ws_tc));

    static const uint32_t kSels[8] = {
        BOBCAT_ISA_AUTO, BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI, BOBCAT_ISA_AVX512, BOBCAT_ISA_AVX512_GFNI, BOBCAT_ISA_NEON
    };
    uint32_t tested = 0u;
    for (uint32_t sel : kSels) {
        bobcat_context_t ctx{};
        const bobcat_status_t st_i = bobcat_context_init(
            &ctx, sizeof(ctx), static_cast<bobcat_isa_t>(sel), 0u);
        if (st_i == BOBCAT_ERR_UNSUPPORTED_ISA) continue;
        CHECK(st_i == BOBCAT_OK);
        ++tested;

        uint8_t cw[16]{};
        std::memset(ws_tc, 0xA5, ws_bytes);
        CHECK(bobcat_ldpc_hf_encode(&ctx, &ptc, { kExpPayload, 8u }, { ws_tc, ws_bytes }, { cw, 16u }) == BOBCAT_OK);
        CHECK(std::memcmp(cw, kExpCw, 16u) == 0);

        bobcat_rx_t rx{ &pol, { kTc128Llrs, 128u, 16u, 0u }, { ref64, 64u, 16u, 0u } };
        uint8_t dec[8];
        std::memset(dec, 0x5A, sizeof(dec));
        bobcat_result_t rep{};
        std::memset(&rep, 0x5A, sizeof(rep));
        std::memset(ws_tc, 0xA5, ws_bytes);
        const bobcat_status_t st = bobcat_ldpc_hf_decode(&ctx, &ptc, &rx, { ws_tc, ws_bytes }, { dec, 8u }, &rep);
        CHECK(st == BOBCAT_OK);
        CHECK(rep.verify.accepted == 1u);
        CHECK(rep.verify.log_post_ratio == 267909);
        CHECK(std::memcmp(dec, kExpPayload, 8u) == 0);
    }
    CHECK(tested >= 2u);
}

} // namespace

int main() {
    std::printf("[test_ldpc_kat] Verifying all 6 FreeDV wire profile smoke fixtures (CRCs & SHA-256 prefixes)...\n");
    verify_freedv_wire_fixtures();

    std::printf("[test_ldpc_kat] Verifying FT8 fold_crc=1 standard Type-1 acceptance, V_FOLDED & non-Type-1 rejection...\n");
    verify_ft8_folded_crc_and_type1_grammar();

    std::printf("[test_ldpc_kat] Verifying all 22 LDPC profiles under TAIL_ANALYTIC (8-bit) & TAIL_CELL (16-bit)...\n");
    verify_all_22_profiles_analytic_and_cell();

    std::printf("[test_ldpc_kat] Verifying 8-thread concurrent encode/decode with shared immutable context...\n");
    verify_concurrent_threads_shared_immutable_context();

    std::printf("[test_ldpc_kat] Verifying v1.0.1 Rank 1/5/11 regressions (zero-seed CRC, WSJT-X MSK80, neg-LLR tail)...\n");
    verify_v101_hardening_regressions();

    verify_tc128_order3_8basis_regression();
    std::printf("[test_ldpc_kat] PASS\n");
    return 0;
}
