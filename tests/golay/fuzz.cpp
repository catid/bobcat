/*
 * Bobcat (BOBCAT_1.0) — 100,000-transaction deterministic & libFuzzer-compatible harness for golay_short
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "golay/internal.hpp"
#include "golay/kernels.hpp"
#include "../verify/prng_sha256.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (data == nullptr || size < 16u) {
        return 0;
    }

    alignas(64) static uint8_t ws_buf[524288 + 64];
    bobcat_context_t ctx{};
    if (bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK) {
        std::abort();
    }

    bobcat_golay_short_params_t p{};
    p.struct_bytes = (data[0] == 0xFFu) ? 31u : static_cast<uint32_t>(sizeof(p));
    p.abi_version = (data[1] == 0xFFu) ? 0x00020000u : BOBCAT_ABI_VERSION;
    p.profile = static_cast<uint32_t>(data[2] % 12u);
    p.algorithm = static_cast<uint32_t>(data[3] % 4u);
    p.uap = (data[4] < 250u) ? ((p.profile == BOBCAT_SHORT_BT_HEC) ? data[4] : 0u) : 300u;
    p.flags = (data[5] == 0xFEu) ? 4u : (data[5] & 3u);
    if ((data[5] & 0x80u) != 0u) {
        bobcat_golay_short_set_coset_mask(&p, static_cast<uint64_t>(data[8]) | (static_cast<uint64_t>(data[9]) << 8u));
    }

    const size_t ws_off = (data[6] == 0xFDu) ? (1u + (data[7] & 62u)) : 0u;
    const size_t ws_cap = (data[7] == 0xFCu) ? 524287u : 524288u;
    const bobcat_rw_t ws = { ws_buf + ws_off, ws_cap };

    size_t sz_out = 0xDEADBEEFu;
    bobcat_status_t st_q = bobcat_golay_short_workspace_bytes(&p, &sz_out);
    if (st_q != BOBCAT_OK && sz_out != 0xDEADBEEFu) {
        std::abort();
    }

    uint8_t in_buf[16]{};
    for (size_t i = 0u; i < sizeof(in_buf) && (8u + i) < size; ++i) {
        in_buf[i] = data[8u + i];
    }

    bobcat::golay::ProfileGeometry geom{};
    const bool valid_prof = bobcat::golay::get_profile_geometry(p.profile, &geom);
    const size_t enc_in_len = valid_prof ? geom.data_bytes : 2u;
    const size_t dec_in_len = valid_prof ? geom.obs_bytes : 3u;
    const size_t out_cap = (data[6] == 0xFBu) ? 0u : 16u;

    uint8_t cw_out[16];
    std::memset(cw_out, 0xCC, sizeof(cw_out));
    const bobcat_status_t st_e = bobcat_golay_short_encode(
        &ctx, &p, { in_buf, enc_in_len }, ws, { cw_out, out_cap });
    if (st_e != BOBCAT_OK) {
        for (uint8_t b : cw_out) {
            if (b != 0xCCu) { std::abort(); }
        }
    }

    uint8_t d_out[16];
    bobcat_result_t rep;
    std::memset(d_out, 0xAA, sizeof(d_out));
    std::memset(&rep, 0x55, sizeof(rep));
    const bobcat_status_t st_d = bobcat_golay_short_decode(
        &ctx, &p, { in_buf, dec_in_len }, ws, { d_out, out_cap }, &rep);
    if (st_d != BOBCAT_OK) {
        for (uint8_t b : d_out) {
            if (b != 0xAAu) { std::abort(); }
        }
        const uint8_t *rp = reinterpret_cast<const uint8_t *>(&rep);
        for (size_t i = 0u; i < sizeof(rep); ++i) {
            if (rp[i] != 0x55u) { std::abort(); }
        }
    }

    bobcat_verify_policy_t pol{};
    bobcat_verify_policy_init(&pol, sizeof(pol));
    alignas(16) int8_t llr8[64]{};
    alignas(16) int8_t ref8[48]{};
    for (size_t i = 0u; i < 64u; ++i) {
        llr8[i] = static_cast<int8_t>(data[(8u + i) % size]);
    }
    for (size_t i = 0u; i < 48u; ++i) {
        ref8[i] = static_cast<int8_t>(data[(11u + i) % size]);
    }
    bobcat_rx_t rx = {
        &pol,
        { llr8, valid_prof ? geom.obs_bits : 24u, 8u, 0u },
        { ref8, 48u, 8u, 0u }
    };

    std::memset(d_out, 0xAA, sizeof(d_out));
    std::memset(&rep, 0x55, sizeof(rep));
    const bobcat_status_t st_s = bobcat_golay_short_decode_soft(
        &ctx, &p, &rx, ws, { d_out, out_cap }, &rep);
    if (st_s != BOBCAT_OK) {
        for (uint8_t b : d_out) {
            if (b != 0xAAu) { std::abort(); }
        }
        const uint8_t *rp = reinterpret_cast<const uint8_t *>(&rep);
        for (size_t i = 0u; i < sizeof(rep); ++i) {
            if (rp[i] != 0x55u) { std::abort(); }
        }
    } else if (rep.verify.accepted != 1u) {
        std::abort();
    }

    return 0;
}

#if !defined(BOBCAT_LIBFUZZER_MAIN)
int main() {
    for (uint32_t it = 0u; it < 100000u; ++it) {
        bobcat::test_util::SplitMix64 rng(
            bobcat::test_util::b1_trial_seed("m1_fuzz", "golay_short", 0, "adversarial", it));
        uint8_t buf[80];
        for (size_t k = 0u; k < sizeof(buf); k += 8u) {
            const uint64_t r = rng.next();
            std::memcpy(buf + k, &r, 8u);
        }
        LLVMFuzzerTestOneInput(buf, sizeof(buf));
    }
    std::printf("PASS: test_golay_fuzz (100,000 adversarial transactions, 0 crashes, 0 VTC leaks)\n");
    return 0;
}
#endif
