/*
 * Bobcat 2.0.0 — C++20 Dual-Library Wrapper & Namespace Coexistence Verification
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Includes BOTH <bobcat/bobcat.hpp> (`namespace bobcat`) and
 * <bobcat/soft_decision.hpp> (`namespace bobcat::soft_decision`) in the same
 * translation unit with `-fno-exceptions -fno-rtti -fno-lto -Werror`.
 */

#include <bobcat/bobcat.hpp>
#include <bobcat/soft_decision.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(cond)                                                                 \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

int main() {
    static_assert(BOBCAT_ABI_VERSION == 0x00020000u);
    CHECK(bobcat_abi_version() == BOBCAT_ABI_VERSION);
    CHECK(bobcat_sd_abi_version() == bobcat_abi_version());
    CHECK(std::strcmp(bobcat_version_string(), BOBCAT_VERSION_STRING) == 0);
    CHECK(std::strcmp(bobcat_sd_version_string(), bobcat_version_string()) == 0);

    /* 1. Exercise C++20 `bobcat::*` primary Bit-FEC wrapper with lambda verifier */
    static bobcat::WorkspaceL1 fec_ws;
    static constexpr uint32_t kN = 192u;
    static constexpr uint32_t kK = 88u; /* 48-bit payload + 40-bit Sip40 tag */

    std::array<uint8_t, 16> mac_key{};
    std::array<uint8_t, 16> wht_key{};
    for (size_t i = 0u; i < 16u; ++i) {
        mac_key[i] = static_cast<uint8_t>(0x21u + i);
        wht_key[i] = static_cast<uint8_t>(0x91u + i);
    }

    const std::array<uint8_t, 6> payload = { 0xCAu, 0xFEu, 0xBAu, 0xBEu, 0x20u, 0x26u };
    std::array<uint8_t, 11> framed{};
    std::array<uint8_t, 24> codeword{};
    std::array<int8_t, kN> llr{};
    std::array<uint8_t, 11> decoded_framed{};
    std::array<uint8_t, 6> decoded_payload{};

    CHECK(bobcat::sip40_seal(kN, kK, 7u, mac_key, wht_key, payload, framed) == BOBCAT_OK);
    CHECK(bobcat::encode(kN, kK, framed, codeword) == BOBCAT_OK);

    for (uint32_t i = 0u; i < kN; ++i) {
        const uint8_t b = static_cast<uint8_t>((codeword[i >> 3u] >> (i & 7u)) & 1u);
        llr[i] = (b != 0u) ? static_cast<int8_t>(-20) : static_cast<int8_t>(20);
    }

    bobcat::Options opts{};
    opts.effort = bobcat::Effort::Deep;
    opts.flags = BOBCAT_FLAG_LOW_RAM_32K;

    const bobcat::DecodeOutcome out = bobcat::decode_soft(
        kN,
        kK,
        llr,
        fec_ws.view(),
        decoded_framed,
        [&](std::span<const uint8_t> cand, uint32_t kb) noexcept {
            return bobcat::sip40_open(kN, kb, 7u, mac_key, wht_key, cand) == BOBCAT_OK;
        },
        opts);
    CHECK(out.ok() && out.verified());
    CHECK(out.diag.verify_calls == 1u);
    CHECK(bobcat::sip40_open(kN, kK, 7u, mac_key, wht_key, decoded_framed, decoded_payload) == BOBCAT_OK);
    CHECK(decoded_payload == payload);

    {
        std::array<int16_t, 8> q_raw = { 64, -64, 96, -96, 48, -48, 320, -32768 };
        std::array<uint8_t, 1> q_sat = { 0x40u };
        std::array<int8_t, 8> q_out{};
        CHECK(bobcat::filter_quads(q_raw, q_out, q_sat) == BOBCAT_OK);
        CHECK(q_out[6] == 0);
        CHECK(bobcat::scratch_bytes(kN, kK, bobcat::Effort::UltraFast, bobcat::kFlagGreedyOnly) == 8192u);
    }

    /* 2. Simultaneously exercise `bobcat::soft_decision::*` C++20 wrapper */
    bobcat::soft_decision::Context sd_ctx;
    CHECK(bobcat::soft_decision::Context::create(&sd_ctx) == BOBCAT_OK);

    static bobcat::soft_decision::Workspace<524288u> sd_ws;
    static bobcat::soft_decision::Plan<16384u> sd_plan;

    bobcat_golay_short_params_t gp{};
    gp.profile = BOBCAT_SHORT_QR_FORMAT;
    gp.copies = 1u;
    const bobcat_plan_spec_t spec = bobcat_plan_for_golay_short(&gp);
    CHECK(sd_plan.init(sd_ctx, spec) == BOBCAT_OK);

    const std::array<uint8_t, 1> qin = { 0xA8u };
    std::array<uint8_t, 2> qcw{};
    std::array<uint8_t, 1> qout{};
    CHECK(sd_plan.encode(qin, sd_ws.view(), qcw) == BOBCAT_OK);
    qcw[0] ^= 0x40u;
    const bobcat::soft_decision::HardOutcome ho = sd_plan.decode(qcw, sd_ws.view(), qout);
    CHECK(ho.ok() && (qout[0] & 0xF8u) == (qin[0] & 0xF8u));

    std::printf("PASS: test_coexistence_cxx20 (bobcat::* + bobcat::soft_decision::* C++20 wrappers)\n");
    return 0;
}
