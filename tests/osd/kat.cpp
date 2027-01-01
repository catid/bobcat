/*
 * Bobcat (BOBCAT_2.0) — OSD KATs (eBCH128 wt-22 witness, Dire Wolf IL2P scrambler, PROT_READ & TSan stress)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "verify/cell_registry.hpp"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

namespace {

// Section 3.5 Dire Wolf IL2P RX descrambler (state init 0x1f0; applied ONLY to verified 13-byte header)
static void il2p_scramble_tx(const uint8_t in_hdr[13], uint8_t out_scr[13]) {
    memset(out_scr, 0, 13u);
    // Inverse of RX descrambler y = x ^ (s & 1), s' = ((s >> 1) + (x << 8)) ^ (x << 3)
    // means on TX: on-air bit x = y ^ (s & 1), then s = ((s >> 1) + (x << 8)) ^ (x << 3)!
    uint32_t s = 0x1f0u;
    for (uint32_t i = 0u; i < 104u; ++i) {
        const uint32_t y = (in_hdr[i >> 3u] >> (7u - (i & 7u))) & 1u;
        const uint32_t x = y ^ (s & 1u);
        s = ((s >> 1u) + (x << 8u)) ^ (x << 3u);
        out_scr[i >> 3u] |= static_cast<uint8_t>(x << (7u - (i & 7u)));
    }
}

static void il2p_descramble_rx(const uint8_t in_scr[13], uint8_t out_hdr[13]) {
    memset(out_hdr, 0, 13u);
    uint32_t s = 0x1f0u;
    for (uint32_t i = 0u; i < 104u; ++i) {
        const uint32_t x = (in_scr[i >> 3u] >> (7u - (i & 7u))) & 1u;
        const uint32_t y = x ^ (s & 1u);
        s = ((s >> 1u) + (x << 8u)) ^ (x << 3u);
        out_hdr[i >> 3u] |= static_cast<uint8_t>(y << (7u - (i & 7u)));
    }
}

struct ThreadCtx {
    const bobcat_context_t *ctx;
    const bobcat_verify_policy_t *pol;
    uint32_t tid;
};

static void *osd_thread_worker(void *arg) {
    const ThreadCtx *tc = static_cast<const ThreadCtx *>(arg);
    alignas(64) uint8_t local_ws[131072];

    bobcat_osd_params_t p{};
    p.profile = (tc->tid & 1u) ? BOBCAT_OSD_EBCH128 : BOBCAT_OSD_QR1H;
    p.order = 2u;
    p.n = (tc->tid & 1u) ? 128u : 208u;
    p.k = (tc->tid & 1u) ? 64u : 72u;

    const uint32_t k_bytes = p.k / 8u;
    const uint32_t n_bytes = p.n / 8u;

    for (uint32_t it = 0u; it < 32u; ++it) {
        uint8_t msg[16] = {};
        for (uint32_t b = 0u; b < k_bytes; ++b) {
            msg[b] = static_cast<uint8_t>((tc->tid * 37u) ^ (it * 13u) ^ (b * 29u));
        }
        uint8_t cw[32] = {};
        CHECK(bobcat_osd_encode(tc->ctx, &p, { msg, k_bytes }, { local_ws, sizeof(local_ws) }, { cw, n_bytes }) == BOBCAT_OK);

        int16_t llrs[256];
        for (uint32_t j = 0u; j < p.n; ++j) {
            const uint32_t bit = (cw[j >> 3u] >> (7u - (j & 7u))) & 1u;
            llrs[j] = bit ? static_cast<int16_t>(-1280) : static_cast<int16_t>(1280);
        }
        // Inject 6 hard bit errors on low-reliability positions
        for (uint32_t e = 0u; e < 6u; ++e) {
            const uint32_t pos = ((it * 19u + e * 23u + tc->tid * 7u) % p.n);
            llrs[pos] = static_cast<int16_t>(-(llrs[pos] / 8));
        }

        bobcat_rx_t rx{};
        rx.policy = tc->pol;
        rx.data = { llrs, p.n, 16u };
        uint8_t dec[16] = {};
        bobcat_soft_result_t rep{};
        CHECK(bobcat_osd_decode(tc->ctx, &p, &rx, { local_ws, sizeof(local_ws) }, { dec, k_bytes }, &rep) == BOBCAT_OK);
        CHECK(memcmp(dec, msg, k_bytes) == 0);
        CHECK(rep.corrected == 6u);
    }
    return nullptr;
}

} // namespace

int main() {
    bobcat_context_t ctx{};
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);

    alignas(64) static uint8_t ws[131072];

    // Select the last row of one input word and the first of the next.
    {
        bobcat_context_t scalar{};
        CHECK(bobcat_context_init(&scalar, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_QR1H;
        p.order = 2;
        p.n = 208;
        p.k = 72;
        const uint8_t msg[9] = {0, 0, 0, 0, 0, 0, 0, 1, 0x80};
        const uint8_t expected[26] = {
            0, 0, 0, 0, 0, 0, 0, 1, 0x80, 0xf6, 0xab, 0xbc, 0xd7,
            0xa2, 0x06, 0x42, 0x3d, 0x68, 0x18, 0x84, 0x4b, 0xf9, 0x31, 0xcf, 0xcb, 0x1f
        };
        uint8_t cw[sizeof(expected)]{};
        CHECK(bobcat_osd_encode(&scalar, &p, {msg, sizeof(msg)}, {ws, sizeof(ws)},
                                {cw, sizeof(cw)}) == BOBCAT_OK);
        CHECK(!memcmp(cw, expected, sizeof(cw)));
    }

    // 1. Normative eBCH(128, 64) weight-22 witness + 11-bit soft error recovery under BOTH TAIL_ANALYTIC & TAIL_CELL
    {
        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_EBCH128;
        p.order = 3u;
        p.n = 128u;
        p.k = 64u;

        const uint8_t witness_in[8] = { 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50 };
        const uint8_t witness_cw[16] = {
            0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50,
            0x40, 0x09, 0x01, 0x54, 0x30, 0x0C, 0xB4, 0x2B
        };
        uint8_t cw[16] = {};
        CHECK(bobcat_osd_encode(&ctx, &p, { witness_in, 8u }, { ws, sizeof(ws) }, { cw, 16u }) == BOBCAT_OK);
        CHECK(memcmp(cw, witness_cw, 16u) == 0);

        int16_t llrs[128];
        for (uint32_t j = 0u; j < 128u; ++j) {
            const uint32_t bit = (cw[j >> 3u] >> (7u - (j & 7u))) & 1u;
            llrs[j] = bit ? static_cast<int16_t>(-2560) : static_cast<int16_t>(2560);
        }
        // Flip 11 bits (exceeding hard radius t = floor((22-1)/2) = 10!)
        const uint32_t err_pos[11] = { 1, 7, 15, 29, 38, 51, 66, 79, 93, 108, 127 };
        for (uint32_t e = 0u; e < 11u; ++e) {
            llrs[err_pos[e]] = (llrs[err_pos[e]] > 0) ? static_cast<int16_t>(-120) : static_cast<int16_t>(120);
        }

        // TAIL_ANALYTIC
        bobcat_verify_policy_t apol = pol;
        apol.odds_bits = 8u;
        bobcat_rx_t rx = { &apol, { llrs, 128u, 16u }, { nullptr, 0u, 0u } };
        uint8_t dec[10] = { 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xEE, 0xCC, 0xDD };
        bobcat_soft_result_t rep{};
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { dec, sizeof(dec) }, &rep) == BOBCAT_OK);
        CHECK(memcmp(dec, witness_in, 8u) == 0);
        CHECK(dec[8] == 0xCCu && dec[9] == 0xDDu); // Unused trailing output capacity preserved!
        CHECK(rep.corrected == 11u);
        CHECK(rep.kind == BOBCAT_SOFT_ML_CONFIRMED);

        // TAIL_CELL
        bobcat_verify_policy_t cpol = pol;
        cpol.tail_mode = BOBCAT_TAIL_CELL;
        cpol.odds_bits = 8u;
        cpol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &cpol);
        CHECK(cpol.calibration_id != 0u);
        rx.policy = &cpol;
        memset(dec, 0, 8u);
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { dec, sizeof(dec) }, &rep) == BOBCAT_OK);
        CHECK(memcmp(dec, witness_in, 8u) == 0);
        CHECK((rep.verify.flags & BOBCAT_V_CALIBRATED) != 0u);
    }

    // 2. Dire Wolf IL2P 13-byte scrambler + IL2P15 OSD-2 + post-VTC descrambler integration KAT
    {
        const uint8_t raw_hdr[13] = {
            'W', '1', 'A', 'W', '-', '1', '>', 'C', 'Q', 0x03, 0xF0, 0x12, 0x34
        };
        uint8_t scr_hdr[13] = {};
        il2p_scramble_tx(raw_hdr, scr_hdr);

        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_IL2P15;
        p.order = 2u;
        p.n = 120u;
        p.k = 104u;

        uint8_t on_air[15] = {};
        CHECK(bobcat_osd_encode(&ctx, &p, { scr_hdr, 13u }, { ws, sizeof(ws) }, { on_air, 15u }) == BOBCAT_OK);

        // Corrupt 2 separate bytes (exceeding hard RS(15,13) t=1 symbol correction radius!)
        int16_t llrs[120];
        for (uint32_t j = 0u; j < 120u; ++j) {
            const uint32_t bit = (on_air[j >> 3u] >> (7u - (j & 7u))) & 1u;
            llrs[j] = bit ? static_cast<int16_t>(-2800) : static_cast<int16_t>(2800);
        }
        llrs[12] = static_cast<int16_t>(-llrs[12] / 16); // byte 1
        llrs[99] = static_cast<int16_t>(-llrs[99] / 16); // byte 12

        bobcat_verify_policy_t cpol = pol;
        cpol.tail_mode = BOBCAT_TAIL_CELL;
        cpol.odds_bits = 8u;
        cpol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &cpol);
        CHECK(cpol.calibration_id != 0u);
        int16_t il2p_sync24[24]; for (int si = 0; si < 24; ++si) { il2p_sync24[si] = 1024; }
        bobcat_rx_t rx = { &cpol, { llrs, 120u, 16u }, { il2p_sync24, 24u, 16u } };

        uint8_t rec_scr[13] = {};
        bobcat_soft_result_t rep{};
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { rec_scr, 13u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(rec_scr, scr_hdr, 13u) == 0);

        uint8_t rec_hdr[13] = {};
        il2p_descramble_rx(rec_scr, rec_hdr);
        CHECK(memcmp(rec_hdr, raw_hdr, 13u) == 0);
    }

    // 3. Adversarial matrix (Section 7.2): repeated rows, dependent first columns, dirty low pad, stopping-bound equality
    {
        // 3a. Repeated matrix rows -> INVALID_ARG
        uint8_t bad_gen[3 * 2] = { 0xAA, 0x55, 0x0F, 0xF0, 0xAA, 0x55 };
        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_CUSTOM;
        p.order = 1u;
        p.n = 16u;
        p.k = 3u;
        p.generator = { bad_gen, sizeof(bad_gen) };
        size_t sz = 0u;
        CHECK(bobcat_osd_workspace_bytes(&p, &sz) == BOBCAT_ERR_INVALID_ARG);

        // 3b. Dependent first columns (cols 0..7 are all IDENTICAL across rows, while cols 8..15 form an invertible basis!)
        uint8_t dep_gen[4 * 2] = {
            0xFF, 0x81,
            0x00, 0x43,
            0x00, 0x25,
            0x00, 0x19,
        };
        p.k = 4u;
        p.order = 2u;
        p.generator = { dep_gen, sizeof(dep_gen) };
        CHECK(bobcat_osd_workspace_bytes(&p, &sz) == BOBCAT_OK);

        // Dirty low-bit padding on encode input (k = 4 -> low 4 bits of input byte must be 0!)
        uint8_t dirty_in = 0xA1u;
        uint8_t cw_out[2] = {};
        CHECK(bobcat_osd_encode(&ctx, &p, { &dirty_in, 1u }, { ws, sizeof(ws) }, { cw_out, 2u }) == BOBCAT_ERR_INVALID_ARG);

        uint8_t clean_in = 0xB0u; // bits 1,0,1,1
        CHECK(bobcat_osd_encode(&ctx, &p, { &clean_in, 1u }, { ws, sizeof(ws) }, { cw_out, 2u }) == BOBCAT_OK);

        // Put HUGE reliabilities on the dependent first 8 columns + tied reliabilities!
        int16_t llrs[16];
        for (uint32_t j = 0u; j < 16u; ++j) {
            const uint32_t bit = (cw_out[j >> 3u] >> (7u - (j & 7u))) & 1u;
            const int16_t mag = (j < 8u) ? 4096 : 2048;
            llrs[j] = bit ? static_cast<int16_t>(-mag) : mag;
        }
        int16_t ref24_early[24];
        for (int i = 0; i < 24; ++i) { ref24_early[i] = 2048; }
        bobcat_verify_policy_t apol = pol;
        apol.odds_bits = 4u;
        bobcat_rx_t rx = { &apol, { llrs, 16u, 16u }, { ref24_early, 24u, 16u } };
        uint8_t dec_in = 0u;
        bobcat_soft_result_t rep{};
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { &dec_in, 1u }, &rep) == BOBCAT_OK);
        CHECK(dec_in == clean_in);

        // 3c. Equality at stopping bound (best_disagree_q8 == B_0 = a_1) MUST NOT claim SOFT_ML_CONFIRMED!
        p.order = 0u; // B_0 = a_1 = 2048
        // Flip 1 non-pivot column with magnitude exactly 2048 so best_disagree_q8 == 2048 == B_0!
        // Note cols 1..7 are non-pivots (col 0 was picked as pivot 0 from 0..7); flip col 1 with mag 2048!
        llrs[1] = static_cast<int16_t>((llrs[1] > 0) ? -2048 : 2048);
        bobcat_verify_policy_t cpol = pol;
        cpol.tail_mode = BOBCAT_TAIL_CELL;
        cpol.odds_bits = 2u;
        cpol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &cpol);
        CHECK(cpol.calibration_id != 0u);
        rx.policy = &cpol;
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { &dec_in, 1u }, &rep) == BOBCAT_OK);
        CHECK(rep.best_metric == 2048);
        CHECK(rep.kind == BOBCAT_SOFT_LIST_CONFIRMED); // Equality -> NOT certified ML!

        // Reduce disagreement by 1 Q8 unit (2047 < 2048 = B_0) -> transitions to SOFT_ML_CONFIRMED!
        llrs[1] = static_cast<int16_t>((llrs[1] > 0) ? 2047 : -2047);
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { &dec_in, 1u }, &rep) == BOBCAT_OK);
        CHECK(rep.best_metric == 2047);
        CHECK(rep.kind == BOBCAT_SOFT_ML_CONFIRMED);
        // BC-Different full-rank (16,4) custom generator matrix reusing cpol.calibration_id MUST fail closed!
        {
            uint8_t alt_gen[4 * 2] = { 0x80, 0x01, 0x40, 0x03, 0x20, 0x05, 0x10, 0x09 };
            bobcat_osd_params_t p_alt = p;
            p_alt.generator = { alt_gen, sizeof(alt_gen) };
            uint8_t guard_b = 0xEEu;
            CHECK(bobcat_osd_decode(&ctx, &p_alt, &rx, { ws, sizeof(ws) }, { &guard_b, 1u }, &rep) == BOBCAT_ERR_CALIBRATION);
            CHECK(guard_b == 0xEEu);
        }
    }

    // 4. Hardware mprotect(PROT_READ) failure-no-store guard
    {
        const size_t page_sz = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        void *ro_page = mmap(nullptr, page_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(ro_page != MAP_FAILED);
        memset(ro_page, 0x5A, page_sz);
        CHECK(mprotect(ro_page, page_sz, PROT_READ) == 0);

        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_EBCH128;
        p.order = 2u;
        p.n = 128u;
        p.k = 64u;

        // 1-byte-short workspace (131071) & unaligned workspace must fail before touching PROT_READ outputs
        int16_t zero_llrs[128] = {};
        bobcat_rx_t rx = { &pol, { zero_llrs, 128u, 16u }, { nullptr, 0u, 0u } };
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, 131071u }, { ro_page, 64u },
                                reinterpret_cast<bobcat_soft_result_t *>(static_cast<uint8_t *>(ro_page) + 64u)) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws + 1u, 131008u }, { ro_page, 64u },
                                reinterpret_cast<bobcat_soft_result_t *>(static_cast<uint8_t *>(ro_page) + 64u)) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
        // All-zero LLRs -> equal-cost tie + NP fail -> REJECTED_UNVERIFIED with 0 writes to PROT_READ page!
        CHECK(bobcat_osd_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { ro_page, 64u },
                                reinterpret_cast<bobcat_soft_result_t *>(static_cast<uint8_t *>(ro_page) + 64u)) == BOBCAT_ERR_REJECTED_UNVERIFIED);

        CHECK(munmap(ro_page, page_sz) == 0);
    }

    // 5. 8-thread shared-immutable-context concurrent OSD decode stress test
    {
        bobcat_verify_policy_t cpol_qr = pol;
        cpol_qr.tail_mode = BOBCAT_TAIL_CELL;
        cpol_qr.odds_bits = 8u;
        cpol_qr.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_QR1H, 208u, 72u, 2u), &cpol_qr);
        CHECK(cpol_qr.calibration_id != 0u);

        bobcat_verify_policy_t cpol_eb = cpol_qr;
        cpol_eb.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(BOBCAT_OSD_EBCH128, 128u, 64u, 2u), &cpol_eb);
        CHECK(cpol_eb.calibration_id != 0u);

        pthread_t threads[8];
        ThreadCtx tcs[8];
        for (uint32_t t = 0u; t < 8u; ++t) {
            tcs[t] = { &ctx, (t & 1u) ? &cpol_eb : &cpol_qr, t };
            CHECK(pthread_create(&threads[t], nullptr, &osd_thread_worker, &tcs[t]) == 0);
        }
        for (uint32_t t = 0u; t < 8u; ++t) {
            CHECK(pthread_join(threads[t], nullptr) == 0);
        }
    }

    printf("test_osd_kat: PASS (eBCH128 wt-22 witness, Dire Wolf IL2P, adversarial bounds, PROT_READ & 8-thread stress)\n");
    return 0;
}
