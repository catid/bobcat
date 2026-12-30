/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Exhaustive >70,656-vector & all-subsystem cross-ISA bit-exact parity test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "verify/internal.hpp"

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
    return (buf[bit_idx >> 3u] >> (7u - (bit_idx & 7u))) & 1u;
}

static void append_adsb_crc24(uint8_t frame14[14]) noexcept {
    uint32_t rem = 0u;
    for (uint32_t i = 0u; i < 88u; ++i) {
        const uint32_t bit = get_bit_msb(frame14, i);
        const uint32_t fb = ((rem >> 23u) & 1u) ^ bit;
        rem = ((rem << 1u) & 0xFFFFFFu);
        if (fb != 0u) {
            rem ^= 0xFFF409u;
        }
    }
    frame14[11] = static_cast<uint8_t>((rem >> 16u) & 0xFFu);
    frame14[12] = static_cast<uint8_t>((rem >> 8u) & 0xFFu);
    frame14[13] = static_cast<uint8_t>(rem & 0xFFu);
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
};

static void verify_all_codecs_against_scalar(
    const bobcat_context_t &scalar_ctx,
    const bobcat_context_t &ctx) {
    AlignedArena ws_ref(4u * 1024u * 1024u);
    AlignedArena ws_got(4u * 1024u * 1024u);

    uint64_t rng = 0xB0BCA7CA71D2026ULL;
    int16_t ref128[128];
    for (uint32_t i = 0u; i < 128u; ++i) ref128[i] = 2400;

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);

    // 1. LLR accumulate & finalize_i8 cross-ISA parity
    {
        int16_t acc_r[259], acc_g[259];
        int8_t in8[259], fin_r[259], fin_g[259];
        uint8_t glare[259];
        for (size_t i = 0u; i < 259u; ++i) {
            acc_r[i] = static_cast<int16_t>((splitmix64(&rng) % 4001ULL) - 2000);
            acc_g[i] = acc_r[i];
            in8[i] = static_cast<int8_t>((splitmix64(&rng) % 255ULL) - 127);
            glare[i] = static_cast<uint8_t>((i % 17u) == 3u ? 1u : 0u);
        }
        CHECK(bobcat_llr_accumulate(&scalar_ctx, acc_r, in8, glare, 259u, 192u) == BOBCAT_OK);
        CHECK(bobcat_llr_accumulate(&ctx, acc_g, in8, glare, 259u, 192u) == BOBCAT_OK);
        CHECK(memcmp(acc_r, acc_g, sizeof(acc_r)) == 0);
        CHECK(bobcat_llr_finalize_i8(&scalar_ctx, acc_r, fin_r, 259u) == BOBCAT_OK);
        CHECK(bobcat_llr_finalize_i8(&ctx, acc_g, fin_g, 259u) == BOBCAT_OK);
        CHECK(memcmp(fin_r, fin_g, sizeof(fin_r)) == 0);
    }

    // 2. RS1B (r=16 & r=32 single + 64-word transposed batch + soft GMD/Chase)
    for (size_t ri = 0u; ri < 2u; ++ri) {
        bobcat_rs1b_params_t rp{};
        if (ri == 0u) {
            rp.n = 44u; rp.k = 28u; rp.polynomial = 0x11Du; rp.fcr = 0u; rp.prim = 1u; rp.basis = BOBCAT_BASIS_POLY;
        } else {
            rp.n = 255u; rp.k = 223u; rp.polynomial = 0x187u; rp.fcr = 112u; rp.prim = 11u; rp.basis = BOBCAT_BASIS_CCSDS_DUAL;
        }
        rp.soft_mode = BOBCAT_RS_GMD_CHASE;
        const uint32_t r = rp.n - rp.k;

        size_t rws1 = 0u, rws64 = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&rp, 1u, &rws1) == BOBCAT_OK);
        CHECK(bobcat_rs1b_workspace_bytes(&rp, 64u, &rws64) == BOBCAT_OK);

        static uint8_t msg64[64 * 239], cw_r[64 * 255], cw_g[64 * 255];
        static uint8_t rx_r[64 * 255], rx_g[64 * 255], er64[64 * 255];
        memset(er64, 0, sizeof(er64));
        for (size_t i = 0u; i < 64u * rp.k; ++i) {
            msg64[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        }
        CHECK(bobcat_rs1b_encode(&scalar_ctx, &rp, 64u, { msg64, 64u * rp.k }, ws_ref.rw(rws64), { cw_r, 64u * rp.n }) == BOBCAT_OK);
        CHECK(bobcat_rs1b_encode(&ctx, &rp, 64u, { msg64, 64u * rp.k }, ws_got.rw(rws64), { cw_g, 64u * rp.n }) == BOBCAT_OK);
        CHECK(memcmp(cw_r, cw_g, 64u * rp.n) == 0);

        CHECK(bobcat_rs1b_encode(&ctx, &rp, 1u, { msg64, rp.k }, ws_got.rw(rws1), { cw_g, rp.n }) == BOBCAT_OK);
        CHECK(memcmp(cw_r, cw_g, rp.n) == 0);

        memcpy(rx_r, cw_r, 64u * rp.n);
        for (uint32_t w = 0u; w < 64u; ++w) {
            const uint32_t max_e = (r / 2u) - 2u;
            for (uint32_t e = 0u; e < max_e; ++e) {
                const uint32_t pos = (w * 7u + e * 5u) % rp.n;
                rx_r[w * rp.n + pos] ^= static_cast<uint8_t>(1u + ((w + e) % 254u));
            }
            const uint32_t epos = (w * 3u + 1u) % rp.n;
            er64[w * rp.n + epos] = 0xFFu;
            rx_r[w * rp.n + epos] ^= 0xA5u;
        }
        memcpy(rx_g, rx_r, 64u * rp.n);

        bobcat_hard_result_t hr_r[64]{}, hr_g[64]{};
        CHECK(bobcat_rs1b_decode(&scalar_ctx, &rp, 1u, { rx_r, rp.n }, { er64, rp.n }, ws_ref.rw(rws1), { cw_r, rp.n }, hr_r, 1u) == BOBCAT_OK);
        CHECK(bobcat_rs1b_decode(&ctx, &rp, 1u, { rx_g, rp.n }, { er64, rp.n }, ws_got.rw(rws1), { cw_g, rp.n }, hr_g, 1u) == BOBCAT_OK);
        CHECK(memcmp(cw_r, cw_g, rp.n) == 0 && memcmp(hr_r, hr_g, sizeof(hr_r[0])) == 0);

        CHECK(bobcat_rs1b_decode(&scalar_ctx, &rp, 64u, { rx_r, 64u * rp.n }, { er64, 64u * rp.n }, ws_ref.rw(rws64), { cw_r, 64u * rp.n }, hr_r, 64u) == BOBCAT_OK);
        CHECK(bobcat_rs1b_decode(&ctx, &rp, 64u, { rx_g, 64u * rp.n }, { er64, 64u * rp.n }, ws_got.rw(rws64), { cw_g, 64u * rp.n }, hr_g, 64u) == BOBCAT_OK);
        CHECK(memcmp(cw_r, cw_g, 64u * rp.n) == 0 && memcmp(hr_r, hr_g, sizeof(hr_r)) == 0);

        // Soft GMD/Chase 1-word decode with calibrated policy
        bobcat_verify_policy_t rpol{};
        CHECK(bobcat_verify_policy_init(&rpol) == BOBCAT_OK);
        rpol.odds_bits = 10u;
        rpol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
            bobcat::verify::make_rs1b_cell_tag(rp), &rpol);
        CHECK(rpol.calibration_id != 0u);

        static int16_t rs_llrs[255 * 8];
        for (uint32_t j = 0u; j < rp.n; ++j) {
            for (uint32_t b = 0u; b < 8u; ++b) {
                const uint32_t bit = (cw_r[j] >> (7u - b)) & 1u;
                rs_llrs[8u * j + b] = bit ? -2400 : 2400;
            }
        }
        for (uint32_t e = 0u; e < (r / 2u); ++e) {
            const uint32_t pos = ((e * 5u) % rp.n) * 8u + (e & 7u);
            rs_llrs[pos] = static_cast<int16_t>(-rs_llrs[pos] / 8);
        }
        bobcat_rx_t rrx{ &rpol, bobcat_llr_i16(rs_llrs, rp.n * 8u), bobcat_llr_empty() };
        uint8_t scw_r[255]{}, scw_g[255]{};
        bobcat_soft_result_t srep_r{}, srep_g{};
        CHECK(bobcat_rs1b_decode_soft(&scalar_ctx, &rp, &rrx, 1u, { nullptr, 0u }, ws_ref.rw(rws1), { scw_r, rp.n }, &srep_r, 1u) == BOBCAT_OK);
        CHECK(bobcat_rs1b_decode_soft(&ctx, &rp, &rrx, 1u, { nullptr, 0u }, ws_got.rw(rws1), { scw_g, rp.n }, &srep_g, 1u) == BOBCAT_OK);
        CHECK(memcmp(scw_r, scw_g, rp.n) == 0 && memcmp(&srep_r, &srep_g, sizeof(srep_r)) == 0);
    }

    // 3. Golay M17 soft ML + batch & POCSAG32 syndrome ACS
    {
        bobcat_golay_short_params_t gp{};
        gp.profile = BOBCAT_SHORT_M17;
        gp.algorithm = BOBCAT_SHORT_ML;
        gp.flags = BOBCAT_SHORT_FLAG_POLARITY_INVARIANT | BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE;
        gp.coset_mask = BOBCAT_GOLAY24_COSET_BALANCED;

        size_t gws = 0u;
        CHECK(bobcat_golay_short_workspace_bytes(&gp, &gws) == BOBCAT_OK);
        gws += 512u;
        const uint8_t msg[2] = { 0x5Au, 0xC0u };
        uint8_t cw_r[3]{}, cw_g[3]{};
        CHECK(bobcat_golay_short_encode(&scalar_ctx, &gp, { msg, 2u }, ws_ref.rw(gws), { cw_r, 3u }) == BOBCAT_OK);
        CHECK(bobcat_golay_short_encode(&ctx, &gp, { msg, 2u }, ws_got.rw(gws), { cw_g, 3u }) == BOBCAT_OK);
        CHECK(memcmp(cw_r, cw_g, 3u) == 0);

        int16_t gllrs[8 * 24];
        for (uint32_t lk = 0u; lk < 8u; ++lk) {
            for (uint32_t i = 0u; i < 24u; ++i) {
                int16_t v = 0;
                if (lk == 0u) {
                    v = get_bit_msb(cw_r, i) ? -2800 : 2800;
                    if (i == 3u || i == 17u) v = static_cast<int16_t>(-v / 8);
                    v = static_cast<int16_t>(-v);
                } else {
                    v = static_cast<int16_t>((splitmix64(&rng) % 41ULL) - 20);
                }
                gllrs[lk * 24u + i] = v;
            }
        }
        bobcat_rx_t grx1{ &pol, bobcat_llr_i16(gllrs, 24u), bobcat_llr_i16(ref128, 32u) };
        uint8_t out_r[2]{}, out_g[2]{};
        bobcat_soft_result_t rep_r{}, rep_g{};
        CHECK(bobcat_golay_short_decode_soft(&scalar_ctx, &gp, &grx1, ws_ref.rw(gws), { out_r, 2u }, &rep_r) == BOBCAT_OK);
        CHECK(bobcat_golay_short_decode_soft(&ctx, &gp, &grx1, ws_got.rw(gws), { out_g, 2u }, &rep_g) == BOBCAT_OK);
        CHECK(memcmp(out_r, out_g, 2u) == 0 && memcmp(&rep_r, &rep_g, sizeof(rep_r)) == 0);

        bobcat_rx_t grx8{ &pol, bobcat_llr_i16(gllrs, 8u * 24u), bobcat_llr_i16(ref128, 32u) };
        uint8_t bout_r[2]{}, bout_g[2]{};
        bobcat_short_batch_result_t brep_r{}, brep_g{};
        bobcat_short_look_t looks_r[8]{}, looks_g[8]{};
        CHECK(bobcat_short_decode_batch(&scalar_ctx, &gp, &grx8, 8u, ws_ref.rw(gws), { bout_r, sizeof(bout_r) }, &brep_r, looks_r, 8u) == BOBCAT_OK);
        CHECK(bobcat_short_decode_batch(&ctx, &gp, &grx8, 8u, ws_got.rw(gws), { bout_g, sizeof(bout_g) }, &brep_g, looks_g, 8u) == BOBCAT_OK);
        CHECK(memcmp(bout_r, bout_g, sizeof(bout_r)) == 0);
        CHECK(memcmp(&brep_r, &brep_g, sizeof(brep_r)) == 0);
        CHECK(memcmp(looks_r, looks_g, sizeof(looks_r)) == 0);

        // POCSAG32
        bobcat_golay_short_params_t pp{};
        pp.profile = BOBCAT_SHORT_POCSAG32;
        pp.algorithm = BOBCAT_SHORT_ML;
        size_t pws = 0u;
        CHECK(bobcat_golay_short_workspace_bytes(&pp, &pws) == BOBCAT_OK);
        const uint8_t pmsg[3] = { 0xA3u, 0x71u, 0x80u };
        uint8_t pcw[4]{};
        CHECK(bobcat_golay_short_encode(&ctx, &pp, { pmsg, 3u }, ws_got.rw(pws), { pcw, 4u }) == BOBCAT_OK);
        int16_t pllrs[32];
        for (uint32_t i = 0u; i < 32u; ++i) pllrs[i] = get_bit_msb(pcw, i) ? -2100 : 2100;
        pllrs[5] = -300; pllrs[19] = 250;
        bobcat_rx_t prx{ &pol, bobcat_llr_i16(pllrs, 32u), bobcat_llr_i16(ref128, 32u) };
        uint8_t pout_r[3]{}, pout_g[3]{};
        bobcat_soft_result_t prep_r{}, prep_g{};
        CHECK(bobcat_golay_short_decode_soft(&scalar_ctx, &pp, &prx, ws_ref.rw(pws), { pout_r, 3u }, &prep_r) == BOBCAT_OK);
        CHECK(bobcat_golay_short_decode_soft(&ctx, &pp, &prx, ws_got.rw(pws), { pout_g, 3u }, &prep_g) == BOBCAT_OK);
        CHECK(memcmp(pout_r, pout_g, 3u) == 0 && memcmp(&prep_r, &prep_g, sizeof(prep_r)) == 0);
    }

    // 4. Viterbi K=7 (32-byte payload for NEON_SHA3 veor3q_u8 encoder) & K=9 WAVA
    {
        bobcat_viterbi_wava_params_t vp{};
        vp.constraint = 7u;
        vp.data_bits = 256u;
        vp.g0 = 0x79u;
        vp.g1 = 0x5Bu;
        vp.termination = BOBCAT_ZERO_TAIL;
        vp.puncture = 1ULL;
        vp.period = 1u;
        vp.list = 1u;

        size_t vws = 0u;
        CHECK(bobcat_viterbi_wava_workspace_bytes(&vp, &vws) == BOBCAT_OK);
        uint8_t vmsg[32], vcw_r[66]{}, vcw_g[66]{};
        for (uint32_t i = 0u; i < 32u; ++i) vmsg[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        CHECK(bobcat_viterbi_wava_encode(&scalar_ctx, &vp, { vmsg, 32u }, ws_ref.rw(vws), { vcw_r, sizeof(vcw_r) }) == BOBCAT_OK);
        CHECK(bobcat_viterbi_wava_encode(&ctx, &vp, { vmsg, 32u }, ws_got.rw(vws), { vcw_g, sizeof(vcw_g) }) == BOBCAT_OK);
        CHECK(memcmp(vcw_r, vcw_g, sizeof(vcw_r)) == 0);

        const size_t n_coded = (256u + 6u) * 2u;
        int16_t vllrs[524];
        for (size_t i = 0u; i < n_coded; ++i) {
            int16_t v = get_bit_msb(vcw_r, i) ? -1800 : 1800;
            if ((i % 29u) == 7u) v = static_cast<int16_t>(-v / 4);
            vllrs[i] = v;
        }
        bobcat_rx_t vrx{ &pol, bobcat_llr_i16(vllrs, n_coded), bobcat_llr_i16(ref128, 64u) };
        uint8_t vdec_r[32]{}, vdec_g[32]{};
        bobcat_soft_result_t vrep_r{}, vrep_g{};
        CHECK(bobcat_viterbi_wava_decode(&scalar_ctx, &vp, &vrx, ws_ref.rw(vws), { vdec_r, 32u }, &vrep_r) == BOBCAT_OK);
        CHECK(bobcat_viterbi_wava_decode(&ctx, &vp, &vrx, ws_got.rw(vws), { vdec_g, 32u }, &vrep_g) == BOBCAT_OK);
        CHECK(memcmp(vdec_r, vdec_g, 32u) == 0 && memcmp(&vrep_r, &vrep_g, sizeof(vrep_r)) == 0);

        // K=9 tail-biting WAVA
        bobcat_viterbi_wava_params_t wp{};
        wp.constraint = 9u;
        wp.data_bits = 64u;
        wp.g0 = 0x1AFu;
        wp.g1 = 0x11Du;
        wp.termination = BOBCAT_TAIL_BITING;
        wp.puncture = 1ULL;
        wp.period = 1u;
        wp.list = 1u;
        size_t wws = 0u;
        CHECK(bobcat_viterbi_wava_workspace_bytes(&wp, &wws) == BOBCAT_OK);
        uint8_t wcw_r[16]{}, wcw_g[16]{};
        CHECK(bobcat_viterbi_wava_encode(&scalar_ctx, &wp, { vmsg, 8u }, ws_ref.rw(wws), { wcw_r, 16u }) == BOBCAT_OK);
        CHECK(bobcat_viterbi_wava_encode(&ctx, &wp, { vmsg, 8u }, ws_got.rw(wws), { wcw_g, 16u }) == BOBCAT_OK);
        CHECK(memcmp(wcw_r, wcw_g, 16u) == 0);
        int16_t wllrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) {
            int16_t v = get_bit_msb(wcw_r, i) ? -1900 : 1900;
            if ((i % 23u) == 5u) v = static_cast<int16_t>(-v / 4);
            wllrs[i] = v;
        }
        bobcat_rx_t wrx{ &pol, bobcat_llr_i16(wllrs, 128u), bobcat_llr_i16(ref128, 64u) };
        uint8_t wdec_r[8]{}, wdec_g[8]{};
        bobcat_soft_result_t wrep_r{}, wrep_g{};
        CHECK(bobcat_viterbi_wava_decode(&scalar_ctx, &wp, &wrx, ws_ref.rw(wws), { wdec_r, 8u }, &wrep_r) == BOBCAT_OK);
        CHECK(bobcat_viterbi_wava_decode(&ctx, &wp, &wrx, ws_got.rw(wws), { wdec_g, 8u }, &wrep_g) == BOBCAT_OK);
        CHECK(memcmp(wdec_r, wdec_g, 8u) == 0 && memcmp(&wrep_r, &wrep_g, sizeof(wrep_r)) == 0);
    }

    // 5. OSD eBCH(128,64) order-2
    {
        bobcat_osd_params_t op{};
        op.profile = BOBCAT_OSD_EBCH128;
        op.order = 2u;
        op.n = 128u;
        op.k = 64u;
        size_t ows = 0u;
        CHECK(bobcat_osd_workspace_bytes(&op, &ows) == BOBCAT_OK);
        uint8_t omsg[8] = { 0xD3u, 0x91u, 0x4Au, 0x67u, 0x2Cu, 0xB8u, 0x0Fu, 0xE5u };
        uint8_t ocw_r[16]{}, ocw_g[16]{};
        CHECK(bobcat_osd_encode(&scalar_ctx, &op, { omsg, 8u }, ws_ref.rw(ows), { ocw_r, 16u }) == BOBCAT_OK);
        CHECK(bobcat_osd_encode(&ctx, &op, { omsg, 8u }, ws_got.rw(ows), { ocw_g, 16u }) == BOBCAT_OK);
        CHECK(memcmp(ocw_r, ocw_g, 16u) == 0);

        int16_t ollrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) {
            int16_t v = get_bit_msb(ocw_r, i) ? -1700 : 1700;
            if (i == 9u || i == 41u || i == 77u || i == 113u) v = static_cast<int16_t>(-v / 6);
            ollrs[i] = v;
        }
        bobcat_verify_policy_t opol = pol;
        opol.tail_mode = BOBCAT_TAIL_CELL;
        opol.odds_bits = 8u;
        opol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(op), &opol);
        CHECK(opol.calibration_id != 0u);
        bobcat_rx_t orx{ &opol, bobcat_llr_i16(ollrs, 128u), bobcat_llr_empty() };
        uint8_t odec_r[8]{}, odec_g[8]{};
        bobcat_soft_result_t orep_r{}, orep_g{};
        CHECK(bobcat_osd_decode(&scalar_ctx, &op, &orx, ws_ref.rw(ows), { odec_r, 8u }, &orep_r) == BOBCAT_OK);
        CHECK(bobcat_osd_decode(&ctx, &op, &orx, ws_got.rw(ows), { odec_g, 8u }, &orep_g) == BOBCAT_OK);
        CHECK(memcmp(odec_r, odec_g, 8u) == 0 && memcmp(&orep_r, &orep_g, sizeof(orep_r)) == 0);
    }

    // 6. LDPC_HF CCSDS TC128 (BP + 1-iter OSD-2 rescue)
    {
        bobcat_ldpc_hf_params_t lp{};
        lp.graph = BOBCAT_LDPC_TC128;
        lp.iterations = 25u;
        lp.order = 2u;
        size_t lws = 0u;
        CHECK(bobcat_ldpc_hf_workspace_bytes(&lp, &lws) == BOBCAT_OK);

        uint8_t lmsg[8] = { 0x12u, 0x34u, 0x56u, 0x78u, 0x9Au, 0xBCu, 0xDEu, 0xF1u };
        uint8_t lcw_r[16]{}, lcw_g[16]{};
        CHECK(bobcat_ldpc_hf_encode(&scalar_ctx, &lp, { lmsg, 8u }, ws_ref.rw(lws), { lcw_r, 16u }) == BOBCAT_OK);
        CHECK(bobcat_ldpc_hf_encode(&ctx, &lp, { lmsg, 8u }, ws_got.rw(lws), { lcw_g, 16u }) == BOBCAT_OK);
        CHECK(memcmp(lcw_r, lcw_g, 16u) == 0);

        bobcat_verify_policy_t lpol = pol;
        lpol.looks = 2u;
        lpol.odds_bits = 4u;
        for (int deep = 0; deep < 2; ++deep) {
            bobcat_ldpc_hf_params_t lp_run = lp;
            lp_run.iterations = deep ? 1u : 25u;
            int16_t lllrs[128];
            for (uint32_t i = 0u; i < 128u; ++i) {
                int16_t v = get_bit_msb(lcw_r, i) ? -2200 : 2200;
                if (deep && (i == 5u || i == 23u || i == 47u || i == 89u || i == 111u)) v = static_cast<int16_t>(-v / 8);
                else if (!deep && (i == 11u || i == 67u)) v = static_cast<int16_t>(-v / 8);
                lllrs[i] = v;
            }
            bobcat_rx_t lrx{ &lpol, bobcat_llr_i16(lllrs, 128u), bobcat_llr_empty() };
            uint8_t ldec_r[8]{}, ldec_g[8]{};
            bobcat_soft_result_t lrep_r{}, lrep_g{};
            const bobcat_status_t st_r = bobcat_ldpc_hf_decode(&scalar_ctx, &lp_run, &lrx, ws_ref.rw(lws), { ldec_r, 8u }, &lrep_r);
            const bobcat_status_t st_g = bobcat_ldpc_hf_decode(&ctx, &lp_run, &lrx, ws_got.rw(lws), { ldec_g, 8u }, &lrep_g);
            CHECK(st_r == BOBCAT_OK && st_g == BOBCAT_OK);
            CHECK(memcmp(ldec_r, ldec_g, 8u) == 0 && memcmp(&lrep_r, &lrep_g, sizeof(lrep_r)) == 0);
        }
    }

    // 7. VARA_HF QRN + session encode/combine/decode
    {
        bobcat_qrn_params_t qp{ 16u, 32u, 9u, 4096u, 65536u };
        int16_t res_q12[16 * 9], mat_q12[16 * 32], qrn_r[16 * 32]{}, qrn_g[16 * 32]{};
        uint32_t var_r[16]{}, var_g[16]{};
        for (uint32_t i = 0u; i < 16u * 9u; ++i) res_q12[i] = static_cast<int16_t>((splitmix64(&rng) % 401ULL) - 200);
        for (uint32_t i = 0u; i < 16u * 32u; ++i) mat_q12[i] = static_cast<int16_t>((splitmix64(&rng) % 7001ULL) - 3500);
        CHECK(bobcat_vara_hf_qrn(&scalar_ctx, &qp, { res_q12, sizeof(res_q12) }, { mat_q12, sizeof(mat_q12) }, { var_r, sizeof(var_r) }, { qrn_r, sizeof(qrn_r) }) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { res_q12, sizeof(res_q12) }, { mat_q12, sizeof(mat_q12) }, { var_g, sizeof(var_g) }, { qrn_g, sizeof(qrn_g) }) == BOBCAT_OK);
        CHECK(memcmp(var_r, var_g, sizeof(var_r)) == 0 && memcmp(qrn_r, qrn_g, sizeof(qrn_r)) == 0);

        bobcat_vara_hf_params_t vp{};
        vp.k = 256u;
        vp.rate = BOBCAT_RATE_1_2;

        bobcat_verify_policy_t vpol = pol;
        vpol.tail_mode = BOBCAT_TAIL_CELL;
        vpol.fa_bits = 24u;
        vpol.odds_bits = 20u;
        vpol.looks = 12u;
        vpol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
            bobcat::verify::make_vara_hf_bulk_cell_tag(vp.k, vp.rate), &vpol);
        CHECK(vpol.calibration_id != 0u);
        vp.control = BOBCAT_CONTROL_WAVA;
        vp.session = 0x2222u;
        vp.sequence = 0x3333u;

        size_t vws = 0u, vst = 0u;
        CHECK(bobcat_vara_hf_workspace_bytes(&vp, &vws) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_state_bytes(&vp, &vst) == BOBCAT_OK);
        AlignedArena st_r(vst), st_g(vst);

        uint8_t vpay[22];
        for (uint32_t i = 0u; i < 22u; ++i) vpay[i] = static_cast<uint8_t>((i * 19u + 7u) & 0xFFu);
        bobcat_round_t rnd{ BOBCAT_HF_DATA, 0u, 0u, vp.session, vp.sequence, vp.k, vp.rate };
        uint8_t vtx_r[64]{}, vtx_g[64]{};
        CHECK(bobcat_vara_hf_encode(&scalar_ctx, &vp, &rnd, { vpay, 22u }, ws_ref.rw(vws), { vtx_r, 64u }) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_encode(&ctx, &vp, &rnd, { vpay, 22u }, ws_got.rw(vws), { vtx_g, 64u }) == BOBCAT_OK);
        CHECK(memcmp(vtx_r, vtx_g, 64u) == 0);

        int16_t vllrs[512], vref[128];
        for (uint32_t i = 0u; i < 512u; ++i) {
            int16_t v = get_bit_msb(vtx_r, i) ? -2200 : 2200;
            if ((i % 97u) == 11u) v = static_cast<int16_t>(-v / 4);
            vllrs[i] = v;
        }
        for (uint32_t i = 0u; i < 128u; ++i) vref[i] = 2400;

        bobcat_vara_state_t *s_r = nullptr, *s_g = nullptr;
        CHECK(bobcat_vara_hf_init(&scalar_ctx, &vp, &vpol, st_r.rw(vst), &s_r) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_init(&ctx, &vp, &vpol, st_g.rw(vst), &s_g) == BOBCAT_OK);
        bobcat_rx_t vrx{ &vpol, bobcat_llr_i16(vllrs, 512u), bobcat_llr_i16(vref, 128u) };
        CHECK(bobcat_vara_hf_combine(&scalar_ctx, s_r, &rnd, &vrx, ws_ref.rw(vws)) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_combine(&ctx, s_g, &rnd, &vrx, ws_got.rw(vws)) == BOBCAT_OK);
        uint8_t vdec_r[22]{}, vdec_g[22]{};
        bobcat_soft_result_t vrep_r{}, vrep_g{};
        CHECK(bobcat_vara_hf_decode(&scalar_ctx, s_r, ws_ref.rw(vws), { vdec_r, 22u }, &vrep_r) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_decode(&ctx, s_g, ws_got.rw(vws), { vdec_g, 22u }, &vrep_g) == BOBCAT_OK);
        CHECK(memcmp(vdec_r, vdec_g, 22u) == 0 && memcmp(&vrep_r, &vrep_g, sizeof(vrep_r)) == 0);
    }

    // 8. Wireless: ADS-B (vdotq_u32 valid-sums) & BLE Coded S=8 (vdotq_s32 P=4 demapper)
    {
        bobcat_adsb_params_t ap{ BOBCAT_EXPERIMENTAL_ADSB, 0xABCDEFu, 1u, 16u, 8u };
        size_t aws = 0u;
        CHECK(bobcat_adsb_workspace_bytes(&ap, &aws) == BOBCAT_OK);
        uint8_t df17[14] = { 0x8Du, 0xABu, 0xCDu, 0xEFu, 0x58u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0u, 0u, 0u };
        append_adsb_crc24(df17);
        int16_t allrs[112], asums[112], apre16[16];
        for (uint32_t i = 0u; i < 112u; ++i) {
            allrs[i] = get_bit_msb(df17, i) ? -3000 : 3000;
            asums[i] = ((i % 19u) == 4u) ? 900 : 4096;
        }
        allrs[23] = -100; allrs[61] = 110;
        for (uint32_t i = 0u; i < 16u; ++i) apre16[i] = 3200;
        bobcat_verify_policy_t apol = pol;
        apol.fa_bits = 24u;
        apol.odds_bits = 10u;
        bobcat_rx_t arx{ &apol, bobcat_llr_i16(allrs, 112u), bobcat_llr_i16(apre16, 16u) };
        uint8_t adec_r[14]{}, adec_g[14]{};
        bobcat_soft_result_t arep_r{}, arep_g{};
        const bobcat_status_t ast_r = bobcat_adsb_decode(&scalar_ctx, &ap, &arx, { asums, sizeof(asums) }, ws_ref.rw(aws), { adec_r, 14u }, &arep_r);
        const bobcat_status_t ast_g = bobcat_adsb_decode(&ctx, &ap, &arx, { asums, sizeof(asums) }, ws_got.rw(aws), { adec_g, 14u }, &arep_g);
        CHECK(ast_r == ast_g);
        if (ast_r == BOBCAT_OK) {
            CHECK(memcmp(adec_r, adec_g, 14u) == 0 && memcmp(&arep_r, &arep_g, sizeof(arep_r)) == 0);
        }

        // BLE Coded S=8
        static const uint8_t kPdu[11] = { 0x42u, 0x09u, 0xA6u, 0xA5u, 0xA4u, 0xA3u, 0xA2u, 0xC1u, 0x01u, 0x02u, 0x03u };
        bobcat_ble_params_t bp{ 8u, 88u, 0x8E89BED6u, 0x555555u, 38u, 32u };
        size_t bws = 0u;
        CHECK(bobcat_ble_workspace_bytes(&bp, &bws) == BOBCAT_OK);
        uint8_t chips_r[256]{}, chips_g[256]{};
        CHECK(bobcat_ble_encode(&scalar_ctx, &bp, { kPdu, 11u }, ws_ref.rw(bws), { chips_r, 152u }) == BOBCAT_OK);
        CHECK(bobcat_ble_encode(&ctx, &bp, { kPdu, 11u }, ws_got.rw(bws), { chips_g, 152u }) == BOBCAT_OK);
        CHECK(memcmp(chips_r, chips_g, 152u) == 0);

        int16_t bllrs[1216], bref[32];
        for (size_t i = 0u; i < 1216u; ++i) {
            int16_t v = get_bit_msb(chips_r, i) ? -1850 : 1850;
            if ((i % 37u) == 9u) v = static_cast<int16_t>(-v / 3);
            bllrs[i] = v;
        }
        for (uint32_t i = 0u; i < 32u; ++i) bref[i] = 2400;
        bobcat_rx_t brx{ &pol, bobcat_llr_i16(bllrs, 1216u), bobcat_llr_i16(bref, 32u) };
        uint8_t bdec_r[11]{}, bdec_g[11]{};
        bobcat_soft_result_t brep_r{}, brep_g{};
        CHECK(bobcat_ble_decode(&scalar_ctx, &bp, &brx, ws_ref.rw(bws), { bdec_r, 11u }, &brep_r) == BOBCAT_OK);
        CHECK(bobcat_ble_decode(&ctx, &bp, &brx, ws_got.rw(bws), { bdec_g, 11u }, &brep_g) == BOBCAT_OK);
        CHECK(memcmp(bdec_r, bdec_g, 11u) == 0 && memcmp(&brep_r, &brep_g, sizeof(brep_r)) == 0);
    }

    // 9. TPC 128x128+CRC32C (10-ISA Chien-free Artin-Schreier Chase-Pyndiah + transpose)
    {
        bobcat_tpc_params_t tp{ BOBCAT_TPC_128X128_CRC32C, 6u, 4u, 0u };
        size_t tws = 0u;
        CHECK(bobcat_tpc_workspace_bytes(&tp, &tws) == BOBCAT_OK);
        uint8_t tmsg[1593], tcw_r[2048]{}, tcw_g[2048]{}, tdec_r[1593]{}, tdec_g[1593]{};
        for (size_t i = 0u; i < 1593u; ++i) tmsg[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        tmsg[1592] &= 0x80u;
        CHECK(bobcat_tpc_encode(&scalar_ctx, &tp, { tmsg, 1593u }, ws_ref.rw(tws), { tcw_r, 2048u }) == BOBCAT_OK);
        CHECK(bobcat_tpc_encode(&ctx, &tp, { tmsg, 1593u }, ws_got.rw(tws), { tcw_g, 2048u }) == BOBCAT_OK);
        CHECK(memcmp(tcw_r, tcw_g, 2048u) == 0);

        static int16_t tllrs[16384];
        for (uint32_t b = 0u; b < 16384u; ++b) {
            int16_t v = get_bit_msb(tcw_r, b) ? -1850 : 1850;
            if ((b % 131u) == 7u) v = static_cast<int16_t>(-v / 4);
            tllrs[b] = v;
        }
        bobcat_verify_policy_t tpol = pol;
        tpol.fa_bits = 24u;
        tpol.odds_bits = 8u;
        bobcat_rx_t trx{ &tpol, bobcat_llr_i16(tllrs, 16384u), bobcat_llr_empty() };
        bobcat_soft_result_t trep_r{}, trep_g{};
        CHECK(bobcat_tpc_decode_soft(&scalar_ctx, &tp, &trx, ws_ref.rw(tws), { tdec_r, 1593u }, &trep_r) == BOBCAT_OK);
        CHECK(bobcat_tpc_decode_soft(&ctx, &tp, &trx, ws_got.rw(tws), { tdec_g, 1593u }, &trep_g) == BOBCAT_OK);
        CHECK(memcmp(tdec_r, tdec_g, 1593u) == 0 && memcmp(&trep_r, &trep_g, sizeof(trep_r)) == 0);
    }

    // 10. QR-Model2 V5-Q (unequal Group-1/Group-2 soft RS1B + 2D grid unmasking)
    {
        bobcat_qr_model2_params_t qp{ 5u, BOBCAT_QR_EC_Q, 2u, BOBCAT_QR_INPUT_GRID_LLRS, 0u, 0u };
        bobcat_qr_model2_geometry_t qg{};
        CHECK(bobcat_qr_model2_geometry(&qp, &qg) == BOBCAT_OK);
        uint8_t qmsg[62], qgrid_r[1369]{}, qgrid_g[1369]{}, qdec_r[62]{}, qdec_g[62]{};
        for (size_t i = 0u; i < 62u; ++i) qmsg[i] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        CHECK(bobcat_qr_model2_encode(&scalar_ctx, &qp, { qmsg, 62u }, ws_ref.rw(qg.workspace_bytes), { qgrid_r, 1369u }) == BOBCAT_OK);
        CHECK(bobcat_qr_model2_encode(&ctx, &qp, { qmsg, 62u }, ws_got.rw(qg.workspace_bytes), { qgrid_g, 1369u }) == BOBCAT_OK);
        CHECK(memcmp(qgrid_r, qgrid_g, 1369u) == 0);

        int16_t qllrs[1369];
        for (size_t i = 0u; i < 1369u; ++i) {
            qllrs[i] = (qgrid_r[i] != 0u) ? -6400 : 6400;
            if (i >= 520u && i < 536u) qllrs[i] = 0; // glare strip
        }
        bobcat_verify_policy_t qpol = pol;
        qpol.looks = qg.total_blocks;
        qpol.fa_bits = 24u;
        qpol.odds_bits = 8u;
        bobcat_rx_t qrx{ &qpol, bobcat_llr_i16(qllrs, 1369u), bobcat_llr_empty() };
        bobcat_soft_result_t qrep_r{}, qrep_g{};
        CHECK(bobcat_qr_model2_decode_soft(&scalar_ctx, &qp, &qrx, ws_ref.rw(qg.workspace_bytes), { qdec_r, 62u }, &qrep_r) == BOBCAT_OK);
        CHECK(bobcat_qr_model2_decode_soft(&ctx, &qp, &qrx, ws_got.rw(qg.workspace_bytes), { qdec_g, 62u }, &qrep_g) == BOBCAT_OK);
        CHECK(memcmp(qdec_r, qdec_g, 62u) == 0 && memcmp(&qrep_r, &qrep_g, sizeof(qrep_r)) == 0);
    }
}

static void run_verify_vector_suite(
    const bobcat_context_t &scalar_ctx,
    const bobcat::KernelTable *scalar_tbl,
    const bobcat_context_t &ctx,
    const int16_t *all_i16_lo,
    const int16_t *all_i16_hi,
    const int8_t *all_i8) {
    static int8_t ref_q8_a[32768], ref_q8_b[32768], got_q8_a[32768], got_q8_b[32768];
    static int16_t ref_q16_a[32768], ref_q16_b[32768], got_q16_a[32768], got_q16_b[32768];

    bobcat_verify_policy_t pol_dyadic{};
    CHECK(bobcat_verify_policy_init(&pol_dyadic) == BOBCAT_OK);
    const bobcat_channel_model_t ch_dyadic{ 524288u };
    const bobcat_channel_model_t ch_nondyadic{ 349525u };
    const bobcat_channel_model_t *channels[2] = { &ch_dyadic, &ch_nondyadic };
    const uint32_t scales[6] = { 1u, 32768u, 49152u, 65536u, 131072u, 262144u };

    const bobcat::KernelTable *tbl = bobcat::resolve_kernel_table(ctx.active_isa);
    CHECK(tbl != nullptr);

    /* 1. All 65,536 signed 16-bit Q12 quantizer cases (widths 8 & 16, dyadic & non-dyadic) */
    for (size_t pi = 0u; pi < 2u; ++pi) {
        const bobcat_channel_model_t *p = channels[pi];
        CHECK(bobcat_quantize(&scalar_ctx, p, { all_i16_lo, 32768u * sizeof(int16_t) }, 8u, { ref_q8_a, sizeof(ref_q8_a) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(&scalar_ctx, p, { all_i16_hi, 32768u * sizeof(int16_t) }, 8u, { ref_q8_b, sizeof(ref_q8_b) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(&ctx, p, { all_i16_lo, 32768u * sizeof(int16_t) }, 8u, { got_q8_a, sizeof(got_q8_a) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(&ctx, p, { all_i16_hi, 32768u * sizeof(int16_t) }, 8u, { got_q8_b, sizeof(got_q8_b) }) == BOBCAT_OK);
        CHECK(memcmp(ref_q8_a, got_q8_a, sizeof(ref_q8_a)) == 0);
        CHECK(memcmp(ref_q8_b, got_q8_b, sizeof(ref_q8_b)) == 0);

        CHECK(bobcat_quantize(&scalar_ctx, p, { all_i16_lo, 32768u * sizeof(int16_t) }, 16u, { ref_q16_a, sizeof(ref_q16_a) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(&scalar_ctx, p, { all_i16_hi, 32768u * sizeof(int16_t) }, 16u, { ref_q16_b, sizeof(ref_q16_b) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(&ctx, p, { all_i16_lo, 32768u * sizeof(int16_t) }, 16u, { got_q16_a, sizeof(got_q16_a) }) == BOBCAT_OK);
        CHECK(bobcat_quantize(&ctx, p, { all_i16_hi, 32768u * sizeof(int16_t) }, 16u, { got_q16_b, sizeof(got_q16_b) }) == BOBCAT_OK);
        CHECK(memcmp(ref_q16_a, got_q16_a, sizeof(ref_q16_a)) == 0);
        CHECK(memcmp(ref_q16_b, got_q16_b, sizeof(ref_q16_b)) == 0);
    }

    /* 2. Exhaustive LLR ingest (width 8 & width 16 across 6 scales including extremes & odd tails) */
    for (size_t si = 0u; si < 6u; ++si) {
        const uint32_t sc = scales[si];
        uint32_t c_ref = 0u, c_got = 0u;
        bobcat_llr_t sp8{ all_i8, 259u, 8u };
        CHECK(bobcat::verify::ingest_llr_span_q8(*scalar_tbl, sp8, sc, ref_q16_a, &c_ref) == BOBCAT_OK);
        CHECK(bobcat::verify::ingest_llr_span_q8(*tbl, sp8, sc, got_q16_a, &c_got) == BOBCAT_OK);
        CHECK(c_ref == c_got);
        CHECK(memcmp(ref_q16_a, got_q16_a, 259u * sizeof(int16_t)) == 0);

        c_ref = 0u; c_got = 0u;
        bobcat_llr_t sp16_lo{ all_i16_lo, 32768u, 16u };
        CHECK(bobcat::verify::ingest_llr_span_q8(*scalar_tbl, sp16_lo, sc, ref_q16_a, &c_ref) == BOBCAT_OK);
        CHECK(bobcat::verify::ingest_llr_span_q8(*tbl, sp16_lo, sc, got_q16_a, &c_got) == BOBCAT_OK);
        CHECK(c_ref == c_got);
        CHECK(memcmp(ref_q16_a, got_q16_a, sizeof(ref_q16_a)) == 0);

        c_ref = 0u; c_got = 0u;
        bobcat_llr_t sp16_hi{ all_i16_hi, 32768u, 16u };
        CHECK(bobcat::verify::ingest_llr_span_q8(*scalar_tbl, sp16_hi, sc, ref_q16_b, &c_ref) == BOBCAT_OK);
        CHECK(bobcat::verify::ingest_llr_span_q8(*tbl, sp16_hi, sc, got_q16_b, &c_got) == BOBCAT_OK);
        CHECK(c_ref == c_got);
        CHECK(memcmp(ref_q16_b, got_q16_b, sizeof(ref_q16_b)) == 0);
    }

    /* 3. 4,096 template scoring & posterior evaluation cases across lengths 1..519 bits */
    uint64_t seed = 0xB0BCA70123456789ULL;
    alignas(64) uint8_t ws_ref[4352];
    alignas(64) uint8_t ws_got[4352];
    int16_t obs[520];
    uint8_t tmpl[66];

    for (size_t tc = 0u; tc < 4096u; ++tc) {
        const size_t nbits = 1u + (tc % 519u);
        const size_t nbytes = (nbits + 7u) >> 3u;
        for (size_t b = 0u; b < nbits; ++b) {
            int32_t v = static_cast<int32_t>(splitmix64(&seed) % 65535ULL) - 32767;
            if ((splitmix64(&seed) & 15ULL) == 0ULL) {
                v = 0;
            }
            obs[b] = static_cast<int16_t>(v);
        }
        for (size_t j = 0u; j < nbytes; ++j) {
            tmpl[j] = static_cast<uint8_t>(splitmix64(&seed) & 0xFFu);
        }
        int64_t lo_r = 0, hi_r = 0, d_r = 0;
        int64_t lo_g = 0, hi_g = 0, d_g = 0;
        bobcat::verify::score_template_q8(*scalar_tbl, obs, (tc & 3u) == 0u ? nullptr : tmpl, nbits, 12u, &lo_r, &hi_r, &d_r);
        bobcat::verify::score_template_q8(*tbl, obs, (tc & 3u) == 0u ? nullptr : tmpl, nbits, 12u, &lo_g, &hi_g, &d_g);
        CHECK(lo_r == lo_g && hi_r == hi_g && d_r == d_g);

        const size_t ncand = 1u + (tc % 64u);
        bobcat_candidate_t cands[64];
        int64_t cur = lo_r;
        for (size_t ci = 0u; ci < ncand; ++ci) {
            cands[ci].log_mass_lo = cur;
            cands[ci].log_mass_hi = cur + static_cast<int64_t>(splitmix64(&seed) & 255ULL);
            cands[ci].index = static_cast<uint32_t>(ci);
            cands[ci].checked = BOBCAT_CHECK_REENCODE;
            cands[ci].failed = ((ci == 0u && (tc & 31u) == 7u) ? static_cast<uint32_t>(BOBCAT_CHECK_REENCODE) : 0u);
            cands[ci].residual_rank = static_cast<uint32_t>(ci & 15u);
            cur -= static_cast<int64_t>(1024ULL + (splitmix64(&seed) & 65535ULL));
        }
        bobcat_evidence_t ev{};
        ev.flags = ((tc & 1u) != 0u) ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u;
        ev.omitted_hi = ((tc & 1u) != 0u) ? BOBCAT_LOG_ZERO : (cur - 131072);
        ev.reference_lo = 1310720;

        bobcat_verify_result_t vr_r{}, vr_g{};
        CHECK(bobcat_verify(&scalar_ctx, &pol_dyadic, &ev, cands, ncand, { ws_ref, sizeof(ws_ref) }, &vr_r) == BOBCAT_OK);
        CHECK(bobcat_verify(&ctx, &pol_dyadic, &ev, cands, ncand, { ws_got, sizeof(ws_got) }, &vr_g) == BOBCAT_OK);
        CHECK(memcmp(&vr_r, &vr_g, sizeof(vr_r)) == 0);
    }
}

int main() {
    bobcat_context_t scalar_ctx{};
    CHECK(bobcat_context_init(&scalar_ctx, BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
    const bobcat::KernelTable *scalar_tbl = bobcat::resolve_kernel_table(BOBCAT_ISA_SCALAR);
    CHECK(scalar_tbl != nullptr);

    /* Build all 65,536 int16_t values across two 32,768-element chunks */
    static int16_t all_i16_lo[32768];
    static int16_t all_i16_hi[32768];
    for (uint32_t k = 0u; k < 32768u; ++k) {
        all_i16_lo[k] = static_cast<int16_t>(static_cast<int32_t>(k) - 32768);
        all_i16_hi[k] = static_cast<int16_t>(k);
    }
    static int8_t all_i8[259];
    for (size_t k = 0u; k < 259u; ++k) {
        all_i8[k] = static_cast<int8_t>(static_cast<int32_t>(k % 256u) - 128);
    }

    size_t tiers_tested = 0u;
    for (int t = static_cast<int>(BOBCAT_ISA_AUTO); t <= static_cast<int>(BOBCAT_ISA_WASM_SIMD128); ++t) {
        const auto isa = static_cast<bobcat_isa_t>(t);
        if (isa != BOBCAT_ISA_AUTO && !bobcat::is_isa_supported(isa)) {
            continue;
        }
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, isa, 0u) == BOBCAT_OK);
        run_verify_vector_suite(scalar_ctx, scalar_tbl, ctx, all_i16_lo, all_i16_hi, all_i8);
        verify_all_codecs_against_scalar(scalar_ctx, ctx);
        ++tiers_tested;
    }

#if (defined(__aarch64__) || defined(_M_ARM64)) && (!defined(BOBCAT_HAS_TU_TARGET_FLAGS) || defined(BOBCAT_HAS_KERNEL_NEON_V80))
    {
        using namespace bobcat;
        const Arm64Subtier kAllSubs[4] = {
            Arm64Subtier::kNeonV80,
            Arm64Subtier::kNeonPmull,
            Arm64Subtier::kNeonDotprod,
            Arm64Subtier::kNeonSha3,
        };
        bobcat_context_t neon_ctx{};
        CHECK(bobcat_context_init(&neon_ctx, BOBCAT_ISA_NEON, 0u) == BOBCAT_OK);
        for (Arm64Subtier sub : kAllSubs) {
            if (!is_arm64_subtier_supported(sub)) {
                continue;
            }
            CHECK(set_arm64_subtier_override(sub));
            CHECK(active_arm64_subtier() == sub);
            run_verify_vector_suite(scalar_ctx, scalar_tbl, neon_ctx, all_i16_lo, all_i16_hi, all_i8);
            verify_all_codecs_against_scalar(scalar_ctx, neon_ctx);
            printf("ARM64 sub-tier bit-exact parity verified vs SCALAR: %s\n", arm64_subtier_name(sub));
            ++tiers_tested;
        }
        clear_arm64_subtier_override();
    }
#endif

    printf("PASS: test_cross_isa (%zu selectors/sub-tiers verified bit-exact across >70,656 golden vectors + all 10 codec families)\n", tiers_tested);
    return 0;
}
