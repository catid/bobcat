/*
 * Bobcat (BOBCAT_1.0) — Isolated 50/50 C99 ABI libFuzzer & deterministic adversarial harness
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Exercises all 50 exported BOBCAT_1.0 C99 entry points with malformed/valid struct sizes,
 * ABI versions, reserved words, misaligned/undersized workspaces, calibration mismatches,
 * HARQ combining state machines, and 0xA5 sentinel untouched-output assertions on every
 * non-BOBCAT_OK return path.
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#if !defined(BOBCAT_LIBFUZZER_MAIN)
#include "../tests/verify/prng_sha256.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

struct ByteCursor {
    const uint8_t *ptr;
    size_t len;
    size_t pos;

    uint8_t u8() noexcept {
        if (len == 0u) return 0u;
        const uint8_t v = ptr[pos % len];
        ++pos;
        return v;
    }
    uint16_t u16() noexcept {
        const uint16_t lo = u8();
        const uint16_t hi = u8();
        return static_cast<uint16_t>(lo | (hi << 8u));
    }
    uint32_t u32() noexcept {
        const uint32_t a = u16();
        const uint32_t b = u16();
        return a | (b << 16u);
    }
    int16_t i16() noexcept {
        return static_cast<int16_t>(u16());
    }
};

static void assert_all_byte(const void *buf, size_t n, uint8_t expected) noexcept {
    const uint8_t *p = static_cast<const uint8_t *>(buf);
    for (size_t i = 0u; i < n; ++i) {
        if (p[i] != expected) {
            std::fprintf(stderr, "VTC sentinel mutation at byte %zu (got 0x%02x != 0x%02x)\n",
                         i, p[i], expected);
            std::abort();
        }
    }
}

static void assert_soft_report(bobcat_status_t st, const void *out_buf, size_t out_n,
                               const bobcat_result_t &rep) noexcept {
    if (st != BOBCAT_OK) {
        assert_all_byte(out_buf, out_n, 0xA5u);
        assert_all_byte(&rep, sizeof(rep), 0x5Au);
    } else if (rep.verify.accepted != 1u) {
        std::fprintf(stderr, "Unverified BOBCAT_OK commit (accepted=%u)\n", rep.verify.accepted);
        std::abort();
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (data == nullptr || size < 8u) {
        return 0;
    }
    ByteCursor cur{ data, size, 0u };

    // Shared 64-byte-aligned scratch and state buffers
    alignas(64) static uint8_t ws_storage[524288 + 64];
    alignas(64) static uint8_t vara_state_storage[16896 + 64];

    // 01-07. Version, dispatch, alignment & context initialization (7/50)
    const char *ver = bobcat_version_string();
    const uint32_t abi = bobcat_abi_version();
    const size_t align_req = bobcat_workspace_alignment();
    const bobcat_isa_t det_isa = bobcat_detected_isa();
    const char *isa_nm = bobcat_isa_name(static_cast<bobcat_isa_t>(cur.u8() % 10u));
    const char *st_nm = bobcat_status_string(static_cast<bobcat_status_t>(static_cast<int>(cur.u8() % 24u) - 20));
    if (ver == nullptr || abi != BOBCAT_ABI_VERSION || align_req != BOBCAT_WORKSPACE_ALIGN ||
        static_cast<uint32_t>(det_isa) > BOBCAT_ISA_NEON || isa_nm == nullptr || st_nm == nullptr) {
        std::abort();
    }

    bobcat_context_t ctx{};
    bobcat_context_t ctx_adsb{};
    if (bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK) {
        std::abort();
    }
    if (bobcat_context_init(&ctx_adsb, sizeof(ctx_adsb), BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) != BOBCAT_OK) {
        std::abort();
    }
    {
        bobcat_context_t bad_ctx;
        std::memset(&bad_ctx, 0xA5, sizeof(bad_ctx));
        const bobcat_status_t bst = bobcat_context_init(
            &bad_ctx,
            (cur.u8() & 1u) ? (sizeof(bad_ctx) - 1u) : sizeof(bad_ctx),
            static_cast<bobcat_isa_t>(99),
            (cur.u8() & 2u) ? 0x8000u : 0u);
        if (bst != BOBCAT_OK) {
            assert_all_byte(&bad_ctx, sizeof(bad_ctx), 0xA5u);
        }
    }

    // 08-11. Policy init, quantize, verify_workspace_bytes, bobcat_verify (11/50)
    bobcat_verify_policy_t pol_an{};
    if (bobcat_verify_policy_init(&pol_an, sizeof(pol_an)) != BOBCAT_OK) {
        std::abort();
    }
    pol_an.tail_mode = (cur.u8() & 3u) == 0u ? BOBCAT_TAIL_CELL : BOBCAT_TAIL_ANALYTIC;
    pol_an.odds_bits = 4u + (cur.u8() % 7u);
    pol_an.looks = (cur.u8() & 1u) ? 2u : 1u;
    if (pol_an.tail_mode == BOBCAT_TAIL_CELL) {
        pol_an.calibration_id = (cur.u8() & 1u) ? 0xDEADBEEFu :
            bobcat::verify::find_calibrated_cell_id(bobcat::verify::kVerifyStandaloneCellTag,
                                                    BOBCAT_MODEL_SIGN, 20u, 10u, 1u);
    }

    const size_t ws_mis = (cur.u8() == 0xFDu) ? (1u + (cur.u8() & 31u)) : 0u;
    const bobcat_rw_t ws = { ws_storage + ws_mis, 524288u };

    alignas(64) int16_t q12_samples[512];
    alignas(64) int16_t llrs_q8[2064];
    alignas(64) int16_t ref_q8[128];
    for (size_t i = 0u; i < 512u; ++i) {
        q12_samples[i] = cur.i16();
    }
    for (size_t i = 0u; i < 2064u; ++i) {
        llrs_q8[i] = static_cast<int16_t>(static_cast<int8_t>(cur.u8()) * 16);
    }
    for (size_t i = 0u; i < 128u; ++i) {
        ref_q8[i] = static_cast<int16_t>(512 + (cur.u8() * 4));
    }

    {
        alignas(64) int16_t q_out[64];
        std::memset(q_out, 0xA5, sizeof(q_out));
        const uint32_t q_width = (cur.u8() & 7u) == 0u ? 11u : ((cur.u8() & 1u) ? 16u : 8u);
        const size_t q_out_bytes = (q_width == 8u) ? 64u : 128u;
        const bobcat_status_t qst = bobcat_quantize(
            &ctx, &pol_an, { q12_samples, 128u }, q_width, { q_out, q_out_bytes });
        if (qst != BOBCAT_OK) {
            assert_all_byte(q_out, sizeof(q_out), 0xA5u);
        }

        size_t vws = 0xCAFEBABEu;
        const size_t vcnt = 1u + (cur.u8() % 8u);
        if (bobcat_verify_workspace_bytes(vcnt, &vws) != BOBCAT_OK && vws != 0xCAFEBABEu) {
            std::abort();
        }
        bobcat_candidate_t cands[8]{};
        int64_t cur_m = static_cast<int64_t>(cur.i16()) * 256LL;
        for (size_t i = 0u; i < vcnt; ++i) {
            cands[i].log_mass_lo = cur_m;
            cands[i].log_mass_hi = cur_m + (cur.u8() & 63u);
            cands[i].index = static_cast<uint32_t>(i);
            cands[i].checked = BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_SYNDROME;
            cands[i].failed = (cur.u8() & 7u) == 0u ? static_cast<uint32_t>(BOBCAT_CHECK_SYNDROME) : 0u;
            cands[i].residual_rank = 8u;
            cur_m -= static_cast<int64_t>(1u + cur.u8()) * 4096LL;
        }
        bobcat_evidence_t ev{};
        ev.struct_bytes = sizeof(ev);
        ev.abi_version = BOBCAT_ABI_VERSION;
        ev.flags = (pol_an.tail_mode == BOBCAT_TAIL_ANALYTIC && (cur.u8() & 1u)) ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u;
        ev.omitted_hi = BOBCAT_LOG_ZERO;
        ev.reference_lo = static_cast<int64_t>(cur.i16()) * 1024LL;
        bobcat_verify_result_t vr;
        std::memset(&vr, 0xA5, sizeof(vr));
        const bobcat_status_t vst = bobcat_verify(&ctx, &pol_an, &ev, cands, vcnt, ws, &vr);
        if (vst != BOBCAT_OK) {
            assert_all_byte(&vr, sizeof(vr), 0xA5u);
        }
    }

    const uint8_t dispatch_group = cur.u8() % 6u;

    // 12-17. RS1B & QR Header (17/50)
    if (dispatch_group == 0u || size >= 64u) {
        bobcat_rs1b_params_t prs{};
        prs.struct_bytes = (cur.u8() == 0xFFu) ? 12u : sizeof(prs);
        prs.abi_version = BOBCAT_ABI_VERSION;
        prs.n = 26u;
        prs.k = 19u;
        prs.polynomial = 0x11Du;
        prs.fcr = 0u;
        prs.prim = 1u;
        prs.basis = cur.u8() & 1u;
        prs.soft_mode = 1u + (cur.u8() % 2u);

        size_t rws = 0xCAFEBABEu;
        if (bobcat_rs1b_workspace_bytes(&prs, 1u, &rws) != BOBCAT_OK && rws != 0xCAFEBABEu) {
            std::abort();
        }
        uint8_t msg[19], cw[26], out_cw[26], er[26]{};
        for (size_t i = 0u; i < 19u; ++i) msg[i] = cur.u8();
        std::memset(cw, 0xA5, sizeof(cw));
        const bobcat_status_t est = bobcat_rs1b_encode(&ctx, &prs, 1u, { msg, 19u }, ws, { cw, 26u });
        if (est != BOBCAT_OK) {
            assert_all_byte(cw, sizeof(cw), 0xA5u);
            for (size_t i = 0u; i < 26u; ++i) cw[i] = cur.u8();
        } else if (cur.u8() & 1u) {
            cw[cur.u8() % 26u] ^= cur.u8();
        }
        bobcat_result_t rep;
        std::memset(out_cw, 0xA5, sizeof(out_cw));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t hst = bobcat_rs1b_decode(
            &ctx, &prs, 1u, { cw, 26u }, { er, 26u }, ws, { out_cw, 26u }, &rep, 1u);
        if (hst != BOBCAT_OK) {
            assert_all_byte(out_cw, sizeof(out_cw), 0xA5u);
            assert_all_byte(&rep, sizeof(rep), 0x5Au);
        }

        bobcat_rx_t rx{ &pol_an, { llrs_q8, 26u * 8u, 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        if (prs.soft_mode == BOBCAT_RS_BIT_ERASURES) {
            er[0] = 0xFFu;
        }
        std::memset(out_cw, 0xA5, sizeof(out_cw));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t sst = bobcat_rs1b_decode_soft(
            &ctx, &prs, &rx, 1u,
            (prs.soft_mode == BOBCAT_RS_BIT_ERASURES) ? bobcat_ro_t{ er, 26u } : bobcat_ro_t{ nullptr, 0u },
            ws, { out_cw, 26u }, &rep, 1u);
        assert_soft_report(sst, out_cw, sizeof(out_cw), rep);

        bobcat_qr_header_params_t pqr{ sizeof(pqr), BOBCAT_ABI_VERSION,
                                       1u + (cur.u8() % 2u), 1u + (cur.u8() % 3u) };
        size_t qws = 0xCAFEBABEu;
        if (bobcat_qr_header_workspace_bytes(&pqr, &qws) != BOBCAT_OK && qws != 0xCAFEBABEu) {
            std::abort();
        }
        const size_t qbits = ((pqr.profile == BOBCAT_QR_FORMAT) ? 15u : 18u) * pqr.copies;
        bobcat_rx_t qrx{ &pol_an, { llrs_q8, qbits, 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        uint8_t qval = 0xA5u;
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t qrst = bobcat_qr_header_decode_soft(&ctx, &pqr, &qrx, ws, &qval, &rep);
        assert_soft_report(qrst, &qval, 1u, rep);
    }

    // 18-21. Golay & Short Block Codes (21/50)
    if (dispatch_group == 1u || size >= 64u) {
        bobcat_golay_short_params_t psh{};
        psh.struct_bytes = sizeof(psh);
        psh.abi_version = BOBCAT_ABI_VERSION;
        psh.profile = 1u + (cur.u8() % 8u);
        psh.algorithm = 1u + (cur.u8() % 2u);
        psh.uap = (psh.profile == BOBCAT_SHORT_TC63) ? (cur.u8() & 1u)
                : ((psh.profile == BOBCAT_SHORT_BT_HEC) ? cur.u8() : 0u);
        size_t gws = 0xCAFEBABEu;
        if (bobcat_golay_short_workspace_bytes(&psh, &gws) != BOBCAT_OK && gws != 0xCAFEBABEu) {
            std::abort();
        }
        static constexpr uint8_t kDBytes[9] = { 0, 2, 3, 3, 2, 2, 7, 2, 1 };
        static constexpr uint8_t kOBytes[9] = { 0, 3, 4, 4, 2, 7, 8, 8, 2 };
        static constexpr uint8_t kOBits[9]  = { 0, 24, 31, 32, 15, 54, 64, 64, 16 };
        const size_t db = kDBytes[psh.profile];
        const size_t ob = kOBytes[psh.profile];
        uint8_t gin[8], gcw[8], gout[8];
        for (size_t i = 0u; i < 8u; ++i) gin[i] = cur.u8();
        std::memset(gcw, 0xA5, sizeof(gcw));
        const bobcat_status_t gest = bobcat_golay_short_encode(&ctx, &psh, { gin, db }, ws, { gcw, ob });
        if (gest != BOBCAT_OK) {
            assert_all_byte(gcw, sizeof(gcw), 0xA5u);
            for (size_t i = 0u; i < 8u; ++i) gcw[i] = cur.u8();
        }
        bobcat_result_t rep;
        std::memset(gout, 0xA5, sizeof(gout));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t gdst = bobcat_golay_short_decode(&ctx, &psh, { gcw, ob }, ws, { gout, db }, &rep);
        if (gdst != BOBCAT_OK) {
            assert_all_byte(gout, sizeof(gout), 0xA5u);
            assert_all_byte(&rep, sizeof(rep), 0x5Au);
        }
        bobcat_rx_t grx{ &pol_an, { llrs_q8, kOBits[psh.profile], 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        std::memset(gout, 0xA5, sizeof(gout));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t gsst = bobcat_golay_short_decode_soft(&ctx, &psh, &grx, ws, { gout, db }, &rep);
        assert_soft_report(gsst, gout, db, rep);
    }

    // 22-27. Viterbi WAVA, CCSDS concatenated & MLSE (27/50)
    if (dispatch_group == 2u || size >= 64u) {
        bobcat_viterbi_wava_params_t pv{};
        pv.struct_bytes = sizeof(pv);
        pv.abi_version = BOBCAT_ABI_VERSION;
        pv.constraint = (cur.u8() & 1u) ? 9u : 4u;
        pv.data_bits = 32u;
        pv.g0 = (pv.constraint == 9u) ? 0x1AFu : 0x0Fu;
        pv.g1 = (pv.constraint == 9u) ? 0x11Du : 0x0Du;
        pv.termination = (pv.constraint == 9u) ? BOBCAT_TAIL_BITING : BOBCAT_ZERO_TAIL;
        pv.puncture = 1ULL;
        pv.period = 1u;
        pv.list = 1u;
        pv.profile = BOBCAT_TRELLIS_RAW;

        size_t vws = 0xCAFEBABEu;
        if (bobcat_viterbi_wava_workspace_bytes(&pv, &vws) != BOBCAT_OK && vws != 0xCAFEBABEu) {
            std::abort();
        }
        uint8_t vin[4], vcw[16], vout[4];
        for (int i = 0; i < 4; ++i) vin[i] = cur.u8();
        const size_t cbits = (pv.constraint == 9u) ? 64u : 70u;
        const size_t cbytes = (cbits + 7u) / 8u;
        std::memset(vcw, 0xA5, sizeof(vcw));
        if (bobcat_viterbi_wava_encode(&ctx, &pv, { vin, 4u }, ws, { vcw, cbytes }) != BOBCAT_OK) {
            assert_all_byte(vcw, sizeof(vcw), 0xA5u);
        }
        bobcat_rx_t vrx{ &pol_an, { llrs_q8, cbits, 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        bobcat_result_t rep;
        std::memset(vout, 0xA5, sizeof(vout));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t vst = bobcat_viterbi_wava_decode(&ctx, &pv, &vrx, ws, { vout, 4u }, &rep);
        assert_soft_report(vst, vout, 4u, rep);

        // Concatenated CCSDS entry point (bad/short LLR count or full 4092-bit frame)
        bobcat_viterbi_wava_params_t pcc{};
        pcc.struct_bytes = sizeof(pcc);
        pcc.abi_version = BOBCAT_ABI_VERSION;
        pcc.constraint = 7u;
        pcc.data_bits = 2040u;
        pcc.g0 = 0x4Fu;
        pcc.g1 = 0x6Du;
        pcc.invert = 2u;
        pcc.termination = BOBCAT_TRUNCATED;
        pcc.puncture = 1ULL;
        pcc.period = 1u;
        pcc.list = 32u;
        pcc.profile = BOBCAT_TRELLIS_CCSDS_RS;
        pcc.interleave = 1u;
        uint8_t ccsds_out[223];
        std::memset(ccsds_out, 0xA5, sizeof(ccsds_out));
        std::memset(&rep, 0x5A, sizeof(rep));
        // Pass either invalid count (2040) or valid truncated 4080-bit observation count
        alignas(64) static int16_t ccsds_llrs[4096];
        for (size_t i = 0u; i < 128u; ++i) ccsds_llrs[i] = llrs_q8[i];
        const size_t cc_cnt = (cur.u8() & 3u) == 0u ? 4080u : 256u;
        bobcat_rx_t ccrx{ &pol_an, { ccsds_llrs, cc_cnt, 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        const bobcat_status_t ccst = bobcat_viterbi_wava_decode_ccsds(
            &ctx, &pcc, &ccrx, ws, { ccsds_out, sizeof(ccsds_out) }, &rep);
        assert_soft_report(ccst, ccsds_out, sizeof(ccsds_out), rep);

        // MLSE FM0 / Miller
        bobcat_mlse_params_t pml{ sizeof(pml), BOBCAT_ABI_VERSION, 1u + (cur.u8() % 2u),
                                  32u, 1u, 1u, cur.u8() & 1u, cur.u8() & 1u };
        if (pml.line_code == BOBCAT_MILLER) pml.m = 2u;
        size_t mws = 0xCAFEBABEu;
        if (bobcat_mlse_workspace_bytes(&pml, &mws) != BOBCAT_OK && mws != 0xCAFEBABEu) {
            std::abort();
        }
        uint8_t mout[4];
        std::memset(mout, 0xA5, sizeof(mout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t mrx{ &pol_an, { llrs_q8, 64u, 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        const bobcat_status_t mst = bobcat_mlse_decode(&ctx, &pml, &mrx, ws, { mout, 4u }, &rep);
        assert_soft_report(mst, mout, 4u, rep);
    }

    // 28-33. OSD & LDPC_HF (33/50)
    if (dispatch_group == 3u || size >= 64u) {
        bobcat_osd_params_t posd{};
        posd.struct_bytes = sizeof(posd);
        posd.abi_version = BOBCAT_ABI_VERSION;
        posd.profile = BOBCAT_OSD_EBCH128;
        posd.order = cur.u8() % 3u;
        posd.n = 128u;
        posd.k = 64u;
        size_t ows = 0xCAFEBABEu;
        if (bobcat_osd_workspace_bytes(&posd, &ows) != BOBCAT_OK && ows != 0xCAFEBABEu) {
            std::abort();
        }
        uint8_t oin[8], ocw[16], oout[8];
        for (int i = 0; i < 8; ++i) oin[i] = cur.u8();
        std::memset(ocw, 0xA5, sizeof(ocw));
        if (bobcat_osd_encode(&ctx, &posd, { oin, 8u }, ws, { ocw, 16u }) != BOBCAT_OK) {
            assert_all_byte(ocw, sizeof(ocw), 0xA5u);
        }
        bobcat_result_t rep;
        std::memset(oout, 0xA5, sizeof(oout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t orx{ &pol_an, { llrs_q8, 128u, 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        const bobcat_status_t ost = bobcat_osd_decode(&ctx, &posd, &orx, ws, { oout, 8u }, &rep);
        assert_soft_report(ost, oout, 8u, rep);

        bobcat_ldpc_hf_params_t pld{};
        pld.struct_bytes = sizeof(pld);
        pld.abi_version = BOBCAT_ABI_VERSION;
        pld.graph = (cur.u8() & 1u) ? BOBCAT_LDPC_FT8 : BOBCAT_LDPC_TC128;
        pld.iterations = 1u + (cur.u8() % 12u);
        pld.order = cur.u8() % 2u;
        pld.fold_crc = (pld.graph == BOBCAT_LDPC_FT8) ? (cur.u8() & 1u) : 0u;
        size_t lws = 0xCAFEBABEu;
        if (bobcat_ldpc_hf_workspace_bytes(&pld, &lws) != BOBCAT_OK && lws != 0xCAFEBABEu) {
            std::abort();
        }
        const size_t lub = (pld.graph == BOBCAT_LDPC_FT8) ? 10u : 8u;
        const size_t lnb = (pld.graph == BOBCAT_LDPC_FT8) ? 22u : 16u;
        const size_t lnbits = (pld.graph == BOBCAT_LDPC_FT8) ? 174u : 128u;
        uint8_t lin[10], lcw[22], lout[10];
        for (size_t i = 0u; i < lub; ++i) lin[i] = cur.u8();
        std::memset(lcw, 0xA5, sizeof(lcw));
        if (bobcat_ldpc_hf_encode(&ctx, &pld, { lin, lub }, ws, { lcw, lnb }) != BOBCAT_OK) {
            assert_all_byte(lcw, sizeof(lcw), 0xA5u);
        }
        std::memset(lout, 0xA5, sizeof(lout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t lrx{ &pol_an, { llrs_q8, lnbits, 16u, 0u }, { ref_q8, 64u, 16u, 0u } };
        const bobcat_status_t lst = bobcat_ldpc_hf_decode(&ctx, &pld, &lrx, ws, { lout, lub }, &rep);
        assert_soft_report(lst, lout, lub, rep);
    }

    // 34-43. VARA_HF QRN, Control & HARQ Incremental Redundancy (43/50)
    if (dispatch_group == 4u || size >= 64u) {
        bobcat_vara_hf_params_t pvh{};
        pvh.struct_bytes = sizeof(pvh);
        pvh.abi_version = BOBCAT_ABI_VERSION;
        pvh.k = 256u;
        pvh.rate = BOBCAT_RATE_1_2;
        pvh.control = 1u + (cur.u8() % 2u);
        pvh.session = 0x1234u;
        pvh.sequence = 0x0001u;

        size_t vh_ws = 0xCAFEBABEu, vh_st = 0xCAFEBABEu;
        if (bobcat_vara_hf_workspace_bytes(&pvh, &vh_ws) != BOBCAT_OK && vh_ws != 0xCAFEBABEu) {
            std::abort();
        }
        if (bobcat_vara_hf_state_bytes(&pvh, &vh_st) != BOBCAT_OK && vh_st != 0xCAFEBABEu) {
            std::abort();
        }

        bobcat_qrn_params_t pqrn{ sizeof(pqrn), BOBCAT_ABI_VERSION, 4u, 8u, 1u, 1024u, 65536u, 0u };
        alignas(64) uint32_t var_out[4];
        alignas(64) int16_t qrn_llr[32];
        std::memset(var_out, 0xA5, sizeof(var_out));
        std::memset(qrn_llr, 0xA5, sizeof(qrn_llr));
        const bobcat_status_t qrn_st = bobcat_vara_hf_qrn(
            &ctx, &pqrn, { q12_samples, 8u * sizeof(int16_t) },
            { q12_samples + 8, 32u * sizeof(int16_t) },
            { var_out, sizeof(var_out) }, { qrn_llr, sizeof(qrn_llr) });
        if (qrn_st != BOBCAT_OK) {
            assert_all_byte(var_out, sizeof(var_out), 0xA5u);
            assert_all_byte(qrn_llr, sizeof(qrn_llr), 0xA5u);
        }

        bobcat_round_t rnd{ BOBCAT_HF_DATA, cur.u8() % 3u, 0u, 0u,
                            pvh.session, pvh.sequence, pvh.k, pvh.rate };
        uint8_t ctrl_cw[16];
        std::memset(ctrl_cw, 0xA5, sizeof(ctrl_cw));
        if (bobcat_vara_hf_control_encode(&ctx, &pvh, &rnd, ws, { ctrl_cw, 16u }) != BOBCAT_OK) {
            assert_all_byte(ctrl_cw, sizeof(ctrl_cw), 0xA5u);
        }
        bobcat_round_t ctrl_out;
        bobcat_result_t rep;
        std::memset(&ctrl_out, 0xA5, sizeof(ctrl_out));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_verify_policy_t pol_v = pol_an;
        pol_v.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_v.fa_bits = 24u;
        pol_v.odds_bits = 20u;
        pol_v.looks = 4u;
        bobcat_rx_t crx{ &pol_v, { llrs_q8, 128u, 16u, 0u }, { ref_q8, 128u, 16u, 0u } };
        const bobcat_status_t cdst = bobcat_vara_hf_control_decode(&ctx, &pvh, &crx, ws, &ctrl_out, &rep);
        assert_soft_report(cdst, &ctrl_out, sizeof(ctrl_out), rep);

        uint8_t vdata[22], vtx[64], vdec[22], vack[16];
        for (size_t i = 0u; i < 22u; ++i) vdata[i] = cur.u8();
        std::memset(vtx, 0xA5, sizeof(vtx));
        const bobcat_status_t vest = bobcat_vara_hf_encode(&ctx, &pvh, &rnd, { vdata, 22u }, ws, { vtx, 64u });
        if (vest != BOBCAT_OK) {
            assert_all_byte(vtx, sizeof(vtx), 0xA5u);
        }

        bobcat_vara_state_t *vs = nullptr;
        if (bobcat_vara_hf_init(&ctx, &pvh, { vara_state_storage, 16896u }, &vs) == BOBCAT_OK && vs != nullptr) {
            int16_t clean_v[512];
            if (vest == BOBCAT_OK && (cur.u8() & 1u)) {
                for (uint32_t i = 0u; i < 512u; ++i) {
                    const uint32_t b = (vtx[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    clean_v[i] = b ? int16_t{-2048} : int16_t{2048};
                }
            } else {
                for (uint32_t i = 0u; i < 512u; ++i) clean_v[i] = llrs_q8[i];
            }
            bobcat_rx_t brx{ &pol_v, { clean_v, 512u, 16u, 0u }, { ref_q8, 128u, 16u, 0u } };
            (void)bobcat_vara_hf_combine(&ctx, vs, &rnd, &brx, ws);

            std::memset(vdec, 0xA5, sizeof(vdec));
            std::memset(&rep, 0x5A, sizeof(rep));
            const bobcat_status_t vdst = bobcat_vara_hf_decode(&ctx, vs, ws, { vdec, 22u }, &rep);
            assert_soft_report(vdst, vdec, sizeof(vdec), rep);

            std::memset(vack, 0xA5, sizeof(vack));
            const bobcat_status_t vast = bobcat_vara_hf_ack(&ctx, vs, { vdata, 22u }, ws, { vack, 16u });
            if (vast != BOBCAT_OK) {
                assert_all_byte(vack, sizeof(vack), 0xA5u);
            }
        }
    }

    // 44-50. Wireless Adapters: ADS-B, BLE Coded PHY, RFID (50/50)
    if (dispatch_group == 5u || size >= 64u) {
        bobcat_adsb_params_t pad{ sizeof(pad), BOBCAT_ABI_VERSION, BOBCAT_EXPERIMENTAL_ADSB,
                                  0x4CA71Du, cur.u8() & 1u, BOBCAT_NO_INDEX, 0u, 0u };
        size_t aws = 0xCAFEBABEu;
        if (bobcat_adsb_workspace_bytes(&pad, &aws) != BOBCAT_OK && aws != 0xCAFEBABEu) {
            std::abort();
        }
        bobcat_verify_policy_t pol_ad = pol_an;
        pol_ad.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_ad.fa_bits = 24u;
        pol_ad.odds_bits = 12u;
        pol_ad.looks = 1u;
        int16_t sums112[112];
        for (int i = 0; i < 112; ++i) sums112[i] = 4096;
        uint8_t aframe[14];
        bobcat_result_t rep;
        std::memset(aframe, 0xA5, sizeof(aframe));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t arx{ &pol_ad, { llrs_q8, 112u, 16u, 0u }, { ref_q8, 16u, 16u, 0u } };
        const bobcat_status_t ast = bobcat_adsb_decode(
            (cur.u8() & 3u) == 0u ? &ctx : &ctx_adsb,
            &pad, &arx, { sums112, sizeof(sums112) }, ws, { aframe, sizeof(aframe) }, &rep);
        assert_soft_report(ast, aframe, sizeof(aframe), rep);

        bobcat_ble_params_t pble{ sizeof(pble), BOBCAT_ABI_VERSION, (cur.u8() & 1u) ? 8u : 2u,
                                  16u, 0x8E89BED6u, 0x555555u, cur.u8() % 40u, 4u };
        size_t bws = 0xCAFEBABEu;
        if (bobcat_ble_workspace_bytes(&pble, &bws) != BOBCAT_OK && bws != 0xCAFEBABEu) {
            std::abort();
        }
        uint8_t bpdu[2] = { cur.u8(), cur.u8() };
        uint8_t bchips[96], bout[2];
        const size_t nchips = (pble.spreading == 2u) ? 382u : 576u;
        const size_t cbytes = (nchips + 7u) / 8u;
        std::memset(bchips, 0xA5, sizeof(bchips));
        if (bobcat_ble_encode(&ctx, &pble, { bpdu, 2u }, ws, { bchips, cbytes }) != BOBCAT_OK) {
            assert_all_byte(bchips, sizeof(bchips), 0xA5u);
        }
        std::memset(bout, 0xA5, sizeof(bout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t blerx{ &pol_an, { llrs_q8, nchips, 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        const bobcat_status_t blest = bobcat_ble_decode(&ctx, &pble, &blerx, ws, { bout, 2u }, &rep);
        assert_soft_report(blest, bout, 2u, rep);

        bobcat_rfid_params_t prf{};
        prf.struct_bytes = sizeof(prf);
        prf.abi_version = BOBCAT_ABI_VERSION;
        prf.profile = 1u + (cur.u8() % 2u);
        const uint32_t rbits = (prf.profile == BOBCAT_RFID_QUERY) ? 22u : 128u;
        prf.line = { sizeof(prf.line), BOBCAT_ABI_VERSION, BOBCAT_FM0, rbits, 1u, 4u, 0u, 0u };
        size_t rfws = 0xCAFEBABEu;
        if (bobcat_rfid_workspace_bytes(&prf, &rfws) != BOBCAT_OK && rfws != 0xCAFEBABEu) {
            std::abort();
        }
        uint8_t rfout[16];
        const size_t rfbytes = (rbits + 7u) / 8u;
        std::memset(rfout, 0xA5, sizeof(rfout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t rfrx{ &pol_an, { llrs_q8, 2u * rbits, 16u, 0u }, { ref_q8, 32u, 16u, 0u } };
        const bobcat_status_t rfst = bobcat_rfid_decode(&ctx, &prf, &rfrx, ws, { rfout, rfbytes }, &rep);
        assert_soft_report(rfst, rfout, rfbytes, rep);
    }

    return 0;
}

#if !defined(BOBCAT_LIBFUZZER_MAIN)
int main() {
    for (uint32_t it = 0u; it < 4096u; ++it) {
        bobcat::test_util::SplitMix64 rng(
            bobcat::test_util::b1_trial_seed("m0_m3b_fuzz", "c99_abi_50", 0, "adversarial", it));
        uint8_t buf[96];
        for (size_t k = 0u; k < sizeof(buf); k += 8u) {
            const uint64_t r = rng.next();
            std::memcpy(buf + k, &r, 8u);
        }
        LLVMFuzzerTestOneInput(buf, (it & 3u) == 0u ? 32u : sizeof(buf));
    }
    std::printf("PASS: test_fuzz_c_api (4,096 50/50-export adversarial transactions, 0 crashes, 0 VTC leaks)\n");
    return 0;
}
#endif
