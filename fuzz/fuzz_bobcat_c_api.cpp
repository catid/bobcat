/*
 * Bobcat (BOBCAT_1.0) — Isolated 50/50 C99 ABI libFuzzer & deterministic adversarial harness
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Exercises all 50 exported BOBCAT_1.0 C99 entry points across BOTH valid deep-decoder
 * transactions (with >= 4 MiB aligned scratch, valid parameter generators, and HARQ round
 * sequences reaching genuine decoder execution) AND adversarial/malformed struct sizes,
 * ABI versions, reserved words, misaligned/undersized workspaces, calibration mismatches,
 * and 0xA5 sentinel untouched-output assertions on every non-BOBCAT_OK return path.
 */

#include "bobcat/bobcat.h"
#if !defined(BOBCAT_LIBFUZZER_MAIN)
#include "../tests/verify/prng_sha256.hpp"
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// >= 4 MiB (20 MiB) 64-byte-aligned static BSS workspace & state storage:
// zero stack usage (.su <= 12,288 B) and covers RS1B (524,416 B), VARA (2 MiB),
// and CCSDS concatenated interleave=1..5 (3,660,800 B .. 18.3 MiB).
static constexpr size_t kFuzzWorkspaceBytes = 20u * 1024u * 1024u;
static constexpr size_t kFuzzVaraStateBytes = 66048u;

alignas(64) static uint8_t g_ws_storage[kFuzzWorkspaceBytes + 64u];
alignas(64) static uint8_t g_vara_state_storage[kFuzzVaraStateBytes + 64u];
alignas(64) static int16_t g_q12_samples[512];
alignas(64) static int16_t g_llrs_q8[4096];
alignas(64) static int16_t g_ref_q8[128];
alignas(64) static int16_t g_ccsds_llrs[20480];
alignas(64) static uint8_t g_ccsds_in[223u * 5u];
alignas(64) static uint8_t g_ccsds_cw[2600];
alignas(64) static uint8_t g_ccsds_out[223u * 5u];

struct DeepExecCounters {
    uint64_t quantize;
    uint64_t verify;
    uint64_t rs1b_hard;
    uint64_t rs1b_soft;
    uint64_t qr_header;
    uint64_t golay_hard;
    uint64_t golay_soft;
    uint64_t viterbi_wava;
    uint64_t ccsds;
    uint64_t mlse;
    uint64_t osd;
    uint64_t ldpc_hf;
    uint64_t vara_qrn;
    uint64_t vara_ctrl;
    uint64_t vara_hf;
    uint64_t adsb;
    uint64_t ble;
    uint64_t rfid_query;
    uint64_t rfid_epc;
};

struct OkExecCounters {
    uint64_t rs1b_soft;
    uint64_t ccsds;
    uint64_t vara_qrn;
    uint64_t vara_hf;
    uint64_t ble;
    uint64_t rfid_query;
};

static DeepExecCounters g_deep{};
static OkExecCounters g_ok{};
static uint64_t g_fuzz_invocations = 0ULL;
#if defined(BOBCAT_LIBFUZZER_MAIN)
static bool g_force_smoke_check = false;
#endif

static inline bool is_deep_decode_status(bobcat_status_t st) noexcept {
    return st == BOBCAT_OK ||
           st == BOBCAT_ERR_UNCORRECTABLE ||
           st == BOBCAT_ERR_REJECTED_UNVERIFIED;
}

static void verify_all_deep_counters(const char *label) noexcept {
    struct Entry {
        const char *name;
        uint64_t count;
    };
    const Entry entries[] = {
        { "QUANTIZE",     g_deep.quantize },
        { "VERIFY",       g_deep.verify },
        { "RS1B_HARD",    g_deep.rs1b_hard },
        { "RS1B",         g_deep.rs1b_soft },
        { "QR_HEADER",    g_deep.qr_header },
        { "GOLAY_HARD",   g_deep.golay_hard },
        { "GOLAY_SOFT",   g_deep.golay_soft },
        { "VITERBI_WAVA", g_deep.viterbi_wava },
        { "CCSDS",        g_deep.ccsds },
        { "MLSE",         g_deep.mlse },
        { "OSD",          g_deep.osd },
        { "LDPC_HF",      g_deep.ldpc_hf },
        { "VARA_QRN",     g_deep.vara_qrn },
        { "VARA_CTRL",    g_deep.vara_ctrl },
        { "VARA_HF",      g_deep.vara_hf },
        { "ADSB",         g_deep.adsb },
        { "BLE",          g_deep.ble },
        { "RFID_QUERY",   g_deep.rfid_query },
        { "RFID_EPC",     g_deep.rfid_epc },
    };
    bool any_zero = false;
    for (const auto &e : entries) {
        if (e.count == 0ULL) {
            std::fprintf(stderr, "FATAL [%s]: deep decoder execution counter for %s is 0!\n",
                         label, e.name);
            any_zero = true;
        }
    }
    const Entry ok_entries[] = {
        { "RS1B(OK)",       g_ok.rs1b_soft },
        { "CCSDS(OK)",      g_ok.ccsds },
        { "VARA_QRN(OK)",   g_ok.vara_qrn },
        { "VARA_HF(OK)",    g_ok.vara_hf },
        { "BLE(OK)",        g_ok.ble },
        { "RFID_QUERY(OK)", g_ok.rfid_query },
    };
    for (const auto &e : ok_entries) {
        if (e.count == 0ULL) {
            std::fprintf(stderr, "FATAL [%s]: success-path BOBCAT_OK counter for %s is 0!\n",
                         label, e.name);
            any_zero = true;
        }
    }
    if (any_zero) {
        std::abort();
    }
    std::fprintf(stderr,
                 "DEEP_EXEC_OK [%s] (calls=%llu): RS1B=%llu(ok=%llu,hard=%llu) CCSDS=%llu(ok=%llu) "
                 "VARA_QRN=%llu(ok=%llu) VARA_CTRL=%llu VARA_HF=%llu(ok=%llu) BLE=%llu(ok=%llu) RFID_QUERY=%llu(ok=%llu) "
                 "RFID_EPC=%llu QR=%llu GOLAY=%llu/%llu VIT=%llu MLSE=%llu OSD=%llu LDPC=%llu ADSB=%llu\n",
                 label,
                 static_cast<unsigned long long>(g_fuzz_invocations),
                 static_cast<unsigned long long>(g_deep.rs1b_soft),
                 static_cast<unsigned long long>(g_ok.rs1b_soft),
                 static_cast<unsigned long long>(g_deep.rs1b_hard),
                 static_cast<unsigned long long>(g_deep.ccsds),
                 static_cast<unsigned long long>(g_ok.ccsds),
                 static_cast<unsigned long long>(g_deep.vara_qrn),
                 static_cast<unsigned long long>(g_ok.vara_qrn),
                 static_cast<unsigned long long>(g_deep.vara_ctrl),
                 static_cast<unsigned long long>(g_deep.vara_hf),
                 static_cast<unsigned long long>(g_ok.vara_hf),
                 static_cast<unsigned long long>(g_deep.ble),
                 static_cast<unsigned long long>(g_ok.ble),
                 static_cast<unsigned long long>(g_deep.rfid_query),
                 static_cast<unsigned long long>(g_ok.rfid_query),
                 static_cast<unsigned long long>(g_deep.rfid_epc),
                 static_cast<unsigned long long>(g_deep.qr_header),
                 static_cast<unsigned long long>(g_deep.golay_hard),
                 static_cast<unsigned long long>(g_deep.golay_soft),
                 static_cast<unsigned long long>(g_deep.viterbi_wava),
                 static_cast<unsigned long long>(g_deep.mlse),
                 static_cast<unsigned long long>(g_deep.osd),
                 static_cast<unsigned long long>(g_deep.ldpc_hf),
                 static_cast<unsigned long long>(g_deep.adsb));
}

#if defined(BOBCAT_LIBFUZZER_MAIN)
static void on_libfuzzer_exit() noexcept {
    if (g_force_smoke_check || g_fuzz_invocations >= 64ULL) {
        verify_all_deep_counters("fuzz_bobcat_c_api");
    }
}
#endif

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

static inline void packed_bits_to_llrs(
    const uint8_t *packed,
    size_t n_bits,
    int16_t mag,
    int16_t *dst) noexcept {
    for (size_t i = 0u; i < n_bits; ++i) {
        const uint32_t bit = (packed[i >> 3u] >> (7u - (i & 7u))) & 1u;
        dst[i] = bit ? static_cast<int16_t>(-mag) : mag;
    }
}

static uint32_t vara_rv_tx_bits(uint32_t k, uint32_t rate, uint32_t rv) noexcept {
    const uint32_t d[5] = {
        (k + 6u) / 7u,
        (k + 2u) / 3u,
        k,
        2u * k,
        3u * k
    };
    if (rv == 0u) {
        return k + d[rate];
    }
    return (k >> 2u) + (d[rate + rv] - d[rate + rv - 1u]);
}

static void make_valid_rfid_query22(uint16_t payload13, uint8_t out3[3]) noexcept {
    // 17-bit MSB-first prefix: 4-bit Query command 1000 + 13 payload bits, followed by 5-bit CRC-5
    const uint32_t q17 = (0x8u << 13u) | (static_cast<uint32_t>(payload13) & 0x1FFFu);
    uint32_t reg = 0x09u;
    for (uint32_t i = 0u; i < 17u; ++i) {
        const uint32_t b = (q17 >> (16u - i)) & 1u;
        const uint32_t fb = ((reg >> 4u) & 1u) ^ b;
        reg = ((reg << 1u) & 0x1Fu) ^ (fb ? 0x09u : 0u);
    }
    const uint32_t frame22 = (q17 << 5u) | (reg & 0x1Fu);
    out3[0] = static_cast<uint8_t>((frame22 >> 14u) & 0xFFu);
    out3[1] = static_cast<uint8_t>((frame22 >> 6u) & 0xFFu);
    out3[2] = static_cast<uint8_t>((frame22 & 0x3Fu) << 2u);
}

static void make_valid_adsb_df17(uint32_t icao24, const uint8_t me7[7], uint8_t frame14[14]) noexcept {
    frame14[0] = 0x8Du;
    frame14[1] = static_cast<uint8_t>((icao24 >> 16u) & 0xFFu);
    frame14[2] = static_cast<uint8_t>((icao24 >> 8u) & 0xFFu);
    frame14[3] = static_cast<uint8_t>(icao24 & 0xFFu);
    std::memcpy(frame14 + 4, me7, 7u);
    uint32_t reg = 0u;
    for (uint32_t i = 0u; i < 88u; ++i) {
        const uint32_t b = (frame14[i >> 3u] >> (7u - (i & 7u))) & 1u;
        const uint32_t fb = ((reg >> 23u) & 1u) ^ b;
        reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb ? 0xFFF409u : 0u);
    }
    frame14[11] = static_cast<uint8_t>((reg >> 16u) & 0xFFu);
    frame14[12] = static_cast<uint8_t>((reg >> 8u) & 0xFFu);
    frame14[13] = static_cast<uint8_t>(reg & 0xFFu);
}

} // namespace

#if defined(BOBCAT_LIBFUZZER_MAIN)
extern "C" int LLVMFuzzerInitialize(int *argc, char ***argv) {
    static char kSmokeRunsArg[] = "-runs=512";
    if (argc != nullptr && argv != nullptr && *argv != nullptr) {
        for (int i = 1; i < *argc; ++i) {
            if ((*argv)[i] != nullptr && std::strcmp((*argv)[i], "--smoke") == 0) {
                g_force_smoke_check = true;
                (*argv)[i] = kSmokeRunsArg;
            }
        }
    }
    std::atexit(on_libfuzzer_exit);
    return 0;
}
#endif

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (data == nullptr || size == 0u) {
        return 0;
    }
    ++g_fuzz_invocations;
    ByteCursor cur{ data, size, 0u };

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
    bobcat_verify_policy_t pol_valid{};
    if (bobcat_verify_policy_init(&pol_valid, sizeof(pol_valid)) != BOBCAT_OK) {
        std::abort();
    }
    pol_valid.tail_mode = BOBCAT_TAIL_ANALYTIC;
    pol_valid.odds_bits = 6u + (cur.u8() % 5u);
    pol_valid.looks = 1u;

    bobcat_verify_policy_t pol_adv = pol_valid;
    if ((cur.u8() & 3u) == 0u) {
        pol_adv.tail_mode = BOBCAT_TAIL_CELL;
        pol_adv.calibration_id = (cur.u8() & 1u) ? 0xDEADBEEFu : 0u;
    }

    const bobcat_rw_t ws_valid = { g_ws_storage, kFuzzWorkspaceBytes };
    const size_t ws_mis = (cur.u8() == 0xFDu) ? (1u + (cur.u8() & 31u)) : 0u;
    const size_t adv_ws_bytes = (cur.u8() == 0xFEu) ? 256u : kFuzzWorkspaceBytes;
    const bobcat_rw_t ws_adv = { g_ws_storage + ws_mis, adv_ws_bytes };

    for (size_t i = 0u; i < 512u; ++i) {
        g_q12_samples[i] = cur.i16();
    }
    for (size_t i = 0u; i < 2048u; ++i) {
        g_llrs_q8[i] = static_cast<int16_t>(static_cast<int8_t>(cur.u8()) * 16);
    }
    for (size_t i = 2048u; i < 4096u; ++i) {
        g_llrs_q8[i] = g_llrs_q8[i - 2048u];
    }
    for (size_t i = 0u; i < 128u; ++i) {
        g_ref_q8[i] = static_cast<int16_t>(1024 + (cur.u8() * 4));
    }

    {
        alignas(64) int16_t q_out[64];
        std::memset(q_out, 0xA5, sizeof(q_out));
        const uint8_t qb = cur.u8();
        const bool q_adv = (qb & 7u) == 7u;
        const uint32_t q_width = q_adv ? 11u : ((qb & 1u) ? 16u : 8u);
        const size_t q_out_bytes = (q_width == 8u) ? 64u : 128u;
        const bobcat_status_t qst = bobcat_quantize(
            &ctx, &pol_valid, { g_q12_samples, 128u }, q_width, { q_out, q_out_bytes });
        if (qst == BOBCAT_OK) {
            ++g_deep.quantize;
        } else {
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
            cands[i].residual_rank = 24u;
            cur_m -= static_cast<int64_t>(1u + cur.u8()) * 4096LL;
        }
        const bool v_valid_branch = (cur.u8() & 3u) != 3u;
        const bobcat_verify_policy_t &vpol = v_valid_branch ? pol_valid : pol_adv;
        bobcat_evidence_t ev{};
        ev.struct_bytes = sizeof(ev);
        ev.abi_version = BOBCAT_ABI_VERSION;
        ev.flags = (vpol.tail_mode == BOBCAT_TAIL_ANALYTIC && (cur.u8() & 1u))
            ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u;
        ev.omitted_hi = BOBCAT_LOG_ZERO;
        ev.reference_lo = static_cast<int64_t>(cur.i16()) * 1024LL;
        bobcat_verify_result_t vr;
        std::memset(&vr, 0xA5, sizeof(vr));
        const bobcat_status_t vst = bobcat_verify(
            &ctx, &vpol, &ev, cands, vcnt, v_valid_branch ? ws_valid : ws_adv, &vr);
        if (vst == BOBCAT_OK) {
            ++g_deep.verify;
        } else {
            assert_all_byte(&vr, sizeof(vr), 0xA5u);
        }
    }

    const uint8_t selector = data[0];
    const bool force_clean_seed = (g_fuzz_invocations >= 2ULL && g_fuzz_invocations <= 5ULL);
    const bool run_all_groups = (g_fuzz_invocations <= 8ULL) || ((selector & 7u) == 0u);
    const uint8_t dispatch_group = static_cast<uint8_t>((selector >> 3u) % 6u);

    // 12-17. RS1B & QR Header (17/50)
    if (run_all_groups || dispatch_group == 0u) {
        const uint8_t rmode = force_clean_seed
            ? static_cast<uint8_t>((g_fuzz_invocations - 2ULL) << 2u)
            : cur.u8();
        const bool valid_rs = force_clean_seed || ((rmode & 3u) != 3u);
        bobcat_rs1b_params_t prs{};
        prs.struct_bytes = sizeof(prs);
        prs.abi_version = BOBCAT_ABI_VERSION;

        if (valid_rs) {
            switch ((rmode >> 2u) & 3u) {
                case 0u:
                    prs.n = 26u; prs.k = 9u; prs.polynomial = 0x11Du;
                    prs.fcr = 0u; prs.prim = 1u; prs.basis = BOBCAT_BASIS_POLY;
                    prs.soft_mode = BOBCAT_RS_GMD_CHASE;
                    break;
                case 1u:
                    prs.n = 155u; prs.k = 125u; prs.polynomial = 0x11Du;
                    prs.fcr = 1u; prs.prim = 1u; prs.basis = BOBCAT_BASIS_POLY;
                    prs.soft_mode = BOBCAT_RS_BIT_ERASURES;
                    break;
                case 2u:
                    prs.n = 60u; prs.k = 36u; prs.polynomial = 0x12Du;
                    prs.fcr = 1u; prs.prim = 1u; prs.basis = BOBCAT_BASIS_POLY;
                    prs.soft_mode = BOBCAT_RS_GMD_CHASE;
                    break;
                default:
                    prs.n = 255u; prs.k = 223u; prs.polynomial = 0x187u;
                    prs.fcr = 112u; prs.prim = 11u; prs.basis = BOBCAT_BASIS_CCSDS_DUAL;
                    prs.soft_mode = BOBCAT_RS_GMD_CHASE;
                    break;
            }
        } else {
            prs.struct_bytes = (cur.u8() & 1u) ? 12u : sizeof(prs);
            prs.n = 26u;
            prs.k = 19u;
            prs.polynomial = 0x11Du;
            prs.fcr = 0u;
            prs.prim = 1u;
            prs.basis = cur.u8() & 1u;
            prs.soft_mode = 1u + (cur.u8() % 3u);
        }

        const bobcat_rw_t active_ws = valid_rs ? ws_valid : ws_adv;
        size_t rws = 0xCAFEBABEu;
        const bobcat_status_t rws_st = bobcat_rs1b_workspace_bytes(&prs, 1u, &rws);
        if (rws_st != BOBCAT_OK && rws != 0xCAFEBABEu) {
            std::abort();
        }
        if (valid_rs && (rws_st != BOBCAT_OK || rws > ws_valid.bytes)) {
            std::abort();
        }

        uint8_t msg[223], cw[255], out_cw[255], er[255]{};
        for (size_t i = 0u; i < prs.k; ++i) msg[i] = cur.u8();
        std::memset(cw, 0xA5, sizeof(cw));
        const bobcat_status_t est = bobcat_rs1b_encode(
            &ctx, &prs, 1u, { msg, prs.k }, active_ws, { cw, prs.n });
        if (est != BOBCAT_OK) {
            assert_all_byte(cw, prs.n, 0xA5u);
            if (valid_rs) std::abort();
            for (size_t i = 0u; i < prs.n; ++i) cw[i] = cur.u8();
        }

        uint8_t rx_hard[255];
        std::memcpy(rx_hard, cw, prs.n);
        if (cur.u8() & 1u) {
            const uint32_t flips = 1u + (cur.u8() % 4u);
            for (uint32_t f = 0u; f < flips; ++f) {
                rx_hard[cur.u8() % prs.n] ^= cur.u8();
            }
        }

        bobcat_result_t rep;
        std::memset(out_cw, 0xA5, sizeof(out_cw));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t hst = bobcat_rs1b_decode(
            &ctx, &prs, 1u, { rx_hard, prs.n }, { er, prs.n }, active_ws, { out_cw, prs.n }, &rep, 1u);
        if (hst != BOBCAT_OK) {
            assert_all_byte(out_cw, prs.n, 0xA5u);
            assert_all_byte(&rep, sizeof(rep), 0x5Au);
        }
        if (is_deep_decode_status(hst)) {
            ++g_deep.rs1b_hard;
        }

        int16_t rs_llrs[255u * 8u];
        const size_t nbits = static_cast<size_t>(prs.n) * 8u;
        const bool clean_rs = valid_rs && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_rs) {
            packed_bits_to_llrs(cw, nbits, 4608, rs_llrs);
            if (!force_clean_seed) {
                const size_t flip_b = cur.u16() % nbits;
                rs_llrs[flip_b] = static_cast<int16_t>(-(rs_llrs[flip_b] / 4));
            }
        } else {
            for (size_t i = 0u; i < nbits; ++i) rs_llrs[i] = g_llrs_q8[i];
        }
        if (prs.soft_mode == BOBCAT_RS_BIT_ERASURES) {
            std::memset(er, 0, prs.n);
            er[0] = 0xFFu;
            er[1] = 0xFFu;
        }
        const bobcat_verify_policy_t &rs_pol = valid_rs ? pol_valid : pol_adv;
        bobcat_rx_t rx{ &rs_pol, { rs_llrs, nbits, 16u, 0u }, { g_ref_q8, 32u, 16u, 0u } };
        std::memset(out_cw, 0xA5, sizeof(out_cw));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t sst = bobcat_rs1b_decode_soft(
            &ctx, &prs, &rx, 1u,
            (prs.soft_mode == BOBCAT_RS_BIT_ERASURES) ? bobcat_ro_t{ er, prs.n } : bobcat_ro_t{ nullptr, 0u },
            active_ws, { out_cw, prs.n }, &rep, 1u);
        assert_soft_report(sst, out_cw, prs.n, rep);
        if (is_deep_decode_status(sst)) {
            ++g_deep.rs1b_soft;
        }
        if (sst == BOBCAT_OK) {
            ++g_ok.rs1b_soft;
            if (clean_rs && std::memcmp(out_cw, cw, prs.n) != 0) {
                std::abort();
            }
        }

        const uint8_t qm = cur.u8();
        const bool valid_qr = (qm & 3u) != 3u;
        bobcat_qr_header_params_t pqr{
            sizeof(pqr),
            BOBCAT_ABI_VERSION,
            valid_qr ? (1u + ((qm >> 2u) & 1u)) : (1u + (cur.u8() % 3u)),
            valid_qr ? (1u + ((qm >> 3u) & 1u)) : (1u + (cur.u8() % 4u))
        };
        size_t qws = 0xCAFEBABEu;
        if (bobcat_qr_header_workspace_bytes(&pqr, &qws) != BOBCAT_OK && qws != 0xCAFEBABEu) {
            std::abort();
        }
        const size_t qbits = ((pqr.profile == BOBCAT_QR_FORMAT) ? 15u : 18u) * pqr.copies;
        bobcat_rx_t qrx{
            valid_qr ? &pol_valid : &pol_adv,
            { g_llrs_q8, qbits <= 4096u ? qbits : 30u, 16u, 0u },
            { g_ref_q8, 32u, 16u, 0u }
        };
        uint8_t qval = 0xA5u;
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t qrst = bobcat_qr_header_decode_soft(
            &ctx, &pqr, &qrx, valid_qr ? ws_valid : ws_adv, &qval, &rep);
        assert_soft_report(qrst, &qval, 1u, rep);
        if (is_deep_decode_status(qrst)) {
            ++g_deep.qr_header;
        }
    }

    // 18-21. Golay & Short Block Codes (21/50)
    if (run_all_groups || dispatch_group == 1u) {
        static constexpr uint8_t kDBits[9]  = { 0, 12, 21, 21, 10, 10, 56, 16, 7 };
        static constexpr uint8_t kDBytes[9] = { 0, 2, 3, 3, 2, 2, 7, 2, 1 };
        static constexpr uint8_t kOBytes[9] = { 0, 3, 4, 4, 2, 7, 8, 8, 2 };
        static constexpr uint8_t kOBits[9]  = { 0, 24, 31, 32, 15, 54, 64, 64, 16 };

        const uint8_t gm = cur.u8();
        const bool valid_g = (gm & 3u) != 3u;
        bobcat_golay_short_params_t psh{};
        psh.struct_bytes = sizeof(psh);
        psh.abi_version = BOBCAT_ABI_VERSION;
        psh.profile = 1u + ((gm >> 2u) % 8u);
        const bool allow_chase = (psh.profile == BOBCAT_SHORT_POCSAG31 || psh.profile == BOBCAT_SHORT_POCSAG32);
        psh.algorithm = valid_g
            ? static_cast<uint32_t>((allow_chase && (cur.u8() & 1u)) ? BOBCAT_SHORT_CHASE : BOBCAT_SHORT_ML)
            : (1u + (cur.u8() % 3u));
        psh.uap = (psh.profile == BOBCAT_SHORT_TC63) ? (cur.u8() & 1u)
                : ((psh.profile == BOBCAT_SHORT_BT_HEC) ? cur.u8() : (valid_g ? 0u : (cur.u8() & 1u)));

        size_t gws = 0xCAFEBABEu;
        if (bobcat_golay_short_workspace_bytes(&psh, &gws) != BOBCAT_OK && gws != 0xCAFEBABEu) {
            std::abort();
        }
        const size_t db = kDBytes[psh.profile];
        const size_t ob = kOBytes[psh.profile];
        uint8_t gin[8]{}, gcw[8], gout[8];
        for (size_t i = 0u; i < db; ++i) gin[i] = cur.u8();
        if (valid_g) {
            const uint32_t rem = kDBits[psh.profile] & 7u;
            if (rem != 0u) {
                gin[db - 1u] &= static_cast<uint8_t>(0xFFu << (8u - rem));
            }
            if (psh.profile == BOBCAT_SHORT_P25_NID) {
                static constexpr uint8_t kValidDuid[7] = { 0x0u, 0x3u, 0x5u, 0x7u, 0xAu, 0xCu, 0xFu };
                gin[1] = static_cast<uint8_t>((gin[1] & 0xF0u) | kValidDuid[cur.u8() % 7u]);
            }
        }
        const bobcat_rw_t g_ws = valid_g ? ws_valid : ws_adv;
        std::memset(gcw, 0xA5, sizeof(gcw));
        const bobcat_status_t gest = bobcat_golay_short_encode(&ctx, &psh, { gin, db }, g_ws, { gcw, ob });
        if (gest != BOBCAT_OK) {
            assert_all_byte(gcw, sizeof(gcw), 0xA5u);
            if (valid_g) std::abort();
            for (size_t i = 0u; i < 8u; ++i) gcw[i] = cur.u8();
        }
        bobcat_result_t rep;
        std::memset(gout, 0xA5, sizeof(gout));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t gdst = bobcat_golay_short_decode(&ctx, &psh, { gcw, ob }, g_ws, { gout, db }, &rep);
        if (gdst != BOBCAT_OK) {
            assert_all_byte(gout, sizeof(gout), 0xA5u);
            assert_all_byte(&rep, sizeof(rep), 0x5Au);
        }
        if (is_deep_decode_status(gdst)) {
            ++g_deep.golay_hard;
        }

        int16_t g_llrs[64];
        if (valid_g && (cur.u8() & 1u)) {
            packed_bits_to_llrs(gcw, kOBits[psh.profile], 1800, g_llrs);
            g_llrs[cur.u8() % kOBits[psh.profile]] = -200;
        } else {
            for (size_t i = 0u; i < kOBits[psh.profile]; ++i) g_llrs[i] = g_llrs_q8[i];
        }
        bobcat_rx_t grx{
            valid_g ? &pol_valid : &pol_adv,
            { g_llrs, kOBits[psh.profile], 16u, 0u },
            { g_ref_q8, 64u, 16u, 0u }
        };
        std::memset(gout, 0xA5, sizeof(gout));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t gsst = bobcat_golay_short_decode_soft(&ctx, &psh, &grx, g_ws, { gout, db }, &rep);
        assert_soft_report(gsst, gout, db, rep);
        if (is_deep_decode_status(gsst)) {
            ++g_deep.golay_soft;
        }
    }

    // 22-27. Viterbi WAVA, CCSDS concatenated & MLSE (27/50)
    if (run_all_groups || dispatch_group == 2u) {
        const uint8_t vm = cur.u8();
        const bool valid_v = (vm & 3u) != 3u;
        bobcat_viterbi_wava_params_t pv{};
        pv.struct_bytes = sizeof(pv);
        pv.abi_version = BOBCAT_ABI_VERSION;
        pv.constraint = ((vm >> 2u) & 1u) ? 9u : 4u;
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
        if (bobcat_viterbi_wava_encode(&ctx, &pv, { vin, 4u }, valid_v ? ws_valid : ws_adv, { vcw, cbytes }) != BOBCAT_OK) {
            assert_all_byte(vcw, sizeof(vcw), 0xA5u);
        }
        int16_t vit_llrs[80];
        if (valid_v && (cur.u8() & 1u)) {
            packed_bits_to_llrs(vcw, cbits, 1800, vit_llrs);
        } else {
            for (size_t i = 0u; i < cbits; ++i) vit_llrs[i] = g_llrs_q8[i];
        }
        bobcat_rx_t vrx{
            valid_v ? &pol_valid : &pol_adv,
            { vit_llrs, cbits, 16u, 0u },
            { g_ref_q8, 32u, 16u, 0u }
        };
        bobcat_result_t rep;
        std::memset(vout, 0xA5, sizeof(vout));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t vst = bobcat_viterbi_wava_decode(
            &ctx, &pv, &vrx, valid_v ? ws_valid : ws_adv, { vout, 4u }, &rep);
        assert_soft_report(vst, vout, 4u, rep);
        if (is_deep_decode_status(vst)) {
            ++g_deep.viterbi_wava;
        }

        // Concatenated CCSDS K=7 + dual-basis RS(255,223): valid interleave=1..5 + >= 3,660,800 B workspace
        const uint8_t ccm = cur.u8();
        const bool valid_cc = force_clean_seed || ((ccm & 3u) != 3u);
        const uint32_t ilv = (!force_clean_seed && ((ccm >> 4u) == 0u)) ? (1u + ((ccm >> 2u) % 5u)) : 1u;
        bobcat_viterbi_wava_params_t pcc{};
        pcc.struct_bytes = sizeof(pcc);
        pcc.abi_version = BOBCAT_ABI_VERSION;
        pcc.constraint = 7u;
        pcc.data_bits = 2040u * ilv;
        pcc.g0 = 0x4Fu;
        pcc.g1 = 0x6Du;
        pcc.invert = 2u;
        pcc.termination = ((ccm >> 2u) & 1u) ? BOBCAT_ZERO_TAIL : BOBCAT_TRUNCATED;
        pcc.puncture = 1ULL;
        pcc.period = 1u;
        pcc.list = 32u;
        pcc.profile = BOBCAT_TRELLIS_CCSDS_RS;
        pcc.interleave = ilv;

        size_t cc_ws_req = 0xCAFEBABEu;
        const bobcat_status_t cc_ws_st = bobcat_viterbi_wava_workspace_bytes(&pcc, &cc_ws_req);
        if (cc_ws_st != BOBCAT_OK && cc_ws_req != 0xCAFEBABEu) {
            std::abort();
        }
        if (valid_cc && (cc_ws_st != BOBCAT_OK || cc_ws_req > ws_valid.bytes)) {
            std::abort();
        }

        const size_t cc_user_bytes = 223u * static_cast<size_t>(ilv);
        const size_t cc_steps = (pcc.termination == BOBCAT_ZERO_TAIL)
            ? (static_cast<size_t>(pcc.data_bits) + 6u)
            : static_cast<size_t>(pcc.data_bits);
        const size_t cc_coded_bits = 2u * cc_steps;
        const size_t cc_coded_bytes = (cc_coded_bits + 7u) / 8u;

        if (valid_cc) {
            for (size_t i = 0u; i < cc_user_bytes; ++i) {
                g_ccsds_in[i] = static_cast<uint8_t>(cur.u8() ^ static_cast<uint8_t>(i * 29u + 7u));
            }
            if (bobcat_viterbi_wava_encode(
                    &ctx, &pcc, { g_ccsds_in, cc_user_bytes }, ws_valid, { g_ccsds_cw, cc_coded_bytes }) != BOBCAT_OK) {
                std::abort();
            }
            const bool clean_cc = force_clean_seed || ((cur.u8() & 1u) != 0u);
            if (clean_cc) {
                packed_bits_to_llrs(g_ccsds_cw, cc_coded_bits, 1600, g_ccsds_llrs);
                if (!force_clean_seed) {
                    for (uint32_t f = 0u; f < 4u; ++f) {
                        const size_t pos = cur.u16() % cc_coded_bits;
                        g_ccsds_llrs[pos] = static_cast<int16_t>(-(g_ccsds_llrs[pos] / 4));
                    }
                }
            } else {
                for (size_t i = 0u; i < cc_coded_bits; ++i) {
                    g_ccsds_llrs[i] = g_llrs_q8[i & 4095u];
                }
            }
            std::memset(g_ccsds_out, 0xA5, cc_user_bytes);
            std::memset(&rep, 0x5A, sizeof(rep));
            bobcat_rx_t ccrx{ &pol_valid, { g_ccsds_llrs, cc_coded_bits, 16u, 0u }, { g_ref_q8, 32u, 16u, 0u } };
            const bobcat_status_t ccst = bobcat_viterbi_wava_decode_ccsds(
                &ctx, &pcc, &ccrx, ws_valid, { g_ccsds_out, cc_user_bytes }, &rep);
            assert_soft_report(ccst, g_ccsds_out, cc_user_bytes, rep);
            if (is_deep_decode_status(ccst)) {
                ++g_deep.ccsds;
            }
            if (ccst == BOBCAT_OK) {
                ++g_ok.ccsds;
                if (clean_cc && std::memcmp(g_ccsds_out, g_ccsds_in, cc_user_bytes) != 0) {
                    std::abort();
                }
            }
        } else {
            // Adversarial branch: wrong LLR count or undersized 512 KiB workspace
            const size_t bad_cnt = (cur.u8() & 1u) ? 256u : cc_coded_bits;
            const bobcat_rw_t small_ws = { g_ws_storage, 524288u };
            std::memset(g_ccsds_out, 0xA5, cc_user_bytes);
            std::memset(&rep, 0x5A, sizeof(rep));
            bobcat_rx_t ccrx{ &pol_adv, { g_ccsds_llrs, bad_cnt, 16u, 0u }, { g_ref_q8, 32u, 16u, 0u } };
            const bobcat_status_t ccst = bobcat_viterbi_wava_decode_ccsds(
                &ctx, &pcc, &ccrx, small_ws, { g_ccsds_out, cc_user_bytes }, &rep);
            assert_soft_report(ccst, g_ccsds_out, cc_user_bytes, rep);
        }

        // MLSE FM0 / Miller
        const uint8_t mm = cur.u8();
        const bool valid_ml = (mm & 3u) != 3u;
        const uint32_t lc = 1u + ((mm >> 2u) & 1u);
        bobcat_mlse_params_t pml{
            sizeof(pml),
            BOBCAT_ABI_VERSION,
            lc,
            32u,
            (lc == BOBCAT_MILLER) ? 2u : 1u,
            1u,
            cur.u8() & 1u,
            (lc == BOBCAT_FM0 && valid_ml) ? 0u : (cur.u8() & 1u)
        };
        size_t mws = 0xCAFEBABEu;
        if (bobcat_mlse_workspace_bytes(&pml, &mws) != BOBCAT_OK && mws != 0xCAFEBABEu) {
            std::abort();
        }
        uint8_t mout[4];
        std::memset(mout, 0xA5, sizeof(mout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t mrx{
            valid_ml ? &pol_valid : &pol_adv,
            { g_llrs_q8, 64u, 16u, 0u },
            { g_ref_q8, 32u, 16u, 0u }
        };
        const bobcat_status_t mst = bobcat_mlse_decode(
            &ctx, &pml, &mrx, valid_ml ? ws_valid : ws_adv, { mout, 4u }, &rep);
        assert_soft_report(mst, mout, 4u, rep);
        if (is_deep_decode_status(mst)) {
            ++g_deep.mlse;
        }
    }

    // 28-33. OSD & LDPC_HF (33/50)
    if (run_all_groups || dispatch_group == 3u) {
        const uint8_t om = cur.u8();
        const bool valid_o = (om & 3u) != 3u;
        bobcat_osd_params_t posd{};
        posd.struct_bytes = sizeof(posd);
        posd.abi_version = BOBCAT_ABI_VERSION;
        posd.profile = BOBCAT_OSD_EBCH128;
        posd.order = valid_o ? (om >> 2u) % 3u : 9u;
        posd.n = 128u;
        posd.k = 64u;
        size_t ows = 0xCAFEBABEu;
        if (bobcat_osd_workspace_bytes(&posd, &ows) != BOBCAT_OK && ows != 0xCAFEBABEu) {
            std::abort();
        }
        uint8_t oin[8], ocw[16], oout[8];
        for (int i = 0; i < 8; ++i) oin[i] = cur.u8();
        std::memset(ocw, 0xA5, sizeof(ocw));
        if (bobcat_osd_encode(&ctx, &posd, { oin, 8u }, valid_o ? ws_valid : ws_adv, { ocw, 16u }) != BOBCAT_OK) {
            assert_all_byte(ocw, sizeof(ocw), 0xA5u);
            for (int i = 0; i < 16; ++i) ocw[i] = cur.u8();
        }
        int16_t osd_llrs[128];
        if (valid_o && (cur.u8() & 1u)) {
            packed_bits_to_llrs(ocw, 128u, 2400, osd_llrs);
            osd_llrs[cur.u8() & 127u] = -200;
        } else {
            for (size_t i = 0u; i < 128u; ++i) osd_llrs[i] = g_llrs_q8[i];
        }
        bobcat_result_t rep;
        std::memset(oout, 0xA5, sizeof(oout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t orx{
            valid_o ? &pol_valid : &pol_adv,
            { osd_llrs, 128u, 16u, 0u },
            { g_ref_q8, 32u, 16u, 0u }
        };
        const bobcat_status_t ost = bobcat_osd_decode(
            &ctx, &posd, &orx, valid_o ? ws_valid : ws_adv, { oout, 8u }, &rep);
        assert_soft_report(ost, oout, 8u, rep);
        if (is_deep_decode_status(ost)) {
            ++g_deep.osd;
        }

        const uint8_t lm = cur.u8();
        const bool valid_l = (lm & 3u) != 3u;
        bobcat_ldpc_hf_params_t pld{};
        pld.struct_bytes = sizeof(pld);
        pld.abi_version = BOBCAT_ABI_VERSION;
        pld.graph = ((lm >> 2u) & 1u) ? BOBCAT_LDPC_FT8 : BOBCAT_LDPC_TC128;
        pld.iterations = 8u + (cur.u8() % 12u);
        pld.order = cur.u8() & 1u;
        pld.fold_crc = (pld.graph == BOBCAT_LDPC_FT8) ? (cur.u8() & 1u) : (valid_l ? 0u : 1u);
        size_t lws = 0xCAFEBABEu;
        if (bobcat_ldpc_hf_workspace_bytes(&pld, &lws) != BOBCAT_OK && lws != 0xCAFEBABEu) {
            std::abort();
        }
        const size_t lub = (pld.graph == BOBCAT_LDPC_FT8) ? 10u : 8u;
        const size_t lnb = (pld.graph == BOBCAT_LDPC_FT8) ? 22u : 16u;
        const size_t lnbits = (pld.graph == BOBCAT_LDPC_FT8) ? 174u : 128u;
        uint8_t lin[10]{}, lcw[22], lout[10];
        for (size_t i = 0u; i < lub; ++i) lin[i] = cur.u8();
        if (valid_l && pld.graph == BOBCAT_LDPC_FT8) {
            if (pld.fold_crc != 0u) {
                auto make_call28 = [](uint16_t s) noexcept -> uint32_t {
                    const uint32_t d3 = static_cast<uint32_t>(s) % 10u;
                    const uint32_t c4 = 1u + ((static_cast<uint32_t>(s) / 10u) % 26u);
                    const uint32_t c5 = 1u + ((static_cast<uint32_t>(s) / 260u) % 26u);
                    return 6257896u + (((((11u * 36u + 10u) * 10u + d3) * 27u + c4) * 27u + c5) * 27u + 1u);
                };
                const uint32_t n29a = make_call28(cur.u16()) << 1u;
                const uint32_t n29b = make_call28(cur.u16()) << 1u;
                const uint32_t igrid4 = static_cast<uint32_t>(cur.u16()) % 32400u;
                const uint32_t i3 = 1u;
                lin[0] = static_cast<uint8_t>((n29a >> 21u) & 0xFFu);
                lin[1] = static_cast<uint8_t>((n29a >> 13u) & 0xFFu);
                lin[2] = static_cast<uint8_t>((n29a >> 5u) & 0xFFu);
                lin[3] = static_cast<uint8_t>(((n29a & 0x1Fu) << 3u) | ((n29b >> 26u) & 0x07u));
                lin[4] = static_cast<uint8_t>((n29b >> 18u) & 0xFFu);
                lin[5] = static_cast<uint8_t>((n29b >> 10u) & 0xFFu);
                lin[6] = static_cast<uint8_t>((n29b >> 2u) & 0xFFu);
                lin[7] = static_cast<uint8_t>(((n29b & 0x03u) << 6u) | ((igrid4 >> 10u) & 0x1Fu));
                lin[8] = static_cast<uint8_t>((igrid4 >> 2u) & 0xFFu);
                lin[9] = static_cast<uint8_t>(((igrid4 & 0x03u) << 6u) | (i3 << 3u));
            } else {
                lin[0] |= 0x80u;      // FT8 rejects all-zero 0^u payload
                lin[9] &= 0xF8u;      // 77 user bits => low 3 pad bits must be 0
            }
        }
        std::memset(lcw, 0xA5, sizeof(lcw));
        const bobcat_status_t lest = bobcat_ldpc_hf_encode(
            &ctx, &pld, { lin, lub }, valid_l ? ws_valid : ws_adv, { lcw, lnb });
        if (lest != BOBCAT_OK) {
            assert_all_byte(lcw, sizeof(lcw), 0xA5u);
            if (valid_l) std::abort();
            for (size_t i = 0u; i < lnb; ++i) lcw[i] = cur.u8();
        }
        int16_t ld_llrs[176];
        if (valid_l && (cur.u8() & 1u)) {
            packed_bits_to_llrs(lcw, lnbits, 1800, ld_llrs);
        } else {
            for (size_t i = 0u; i < lnbits; ++i) ld_llrs[i] = g_llrs_q8[i];
        }
        bobcat_verify_policy_t pol_ld = valid_l ? pol_valid : pol_adv;
        if (valid_l) {
            pol_ld.looks = 2u; // order >= 1 requires looks >= 2
        }
        std::memset(lout, 0xA5, sizeof(lout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t lrx{ &pol_ld, { ld_llrs, lnbits, 16u, 0u }, { g_ref_q8, 64u, 16u, 0u } };
        const bobcat_status_t lst = bobcat_ldpc_hf_decode(
            &ctx, &pld, &lrx, valid_l ? ws_valid : ws_adv, { lout, lub }, &rep);
        assert_soft_report(lst, lout, lub, rep);
        if (is_deep_decode_status(lst)) {
            ++g_deep.ldpc_hf;
        }
    }

    // 34-43. VARA_HF QRN, Control & HARQ Incremental Redundancy (43/50)
    if (run_all_groups || dispatch_group == 4u) {
        const uint8_t vhm = cur.u8();
        const bool valid_vh = force_clean_seed || ((vhm & 3u) != 3u);

        // VARA QRN: valid branch requires pilots in 5..64 (plus adversarial pilots=1 branch)
        const uint32_t qrn_pilots = valid_vh ? (5u + ((vhm >> 2u) % 12u)) : 1u;
        bobcat_qrn_params_t pqrn{
            sizeof(pqrn), BOBCAT_ABI_VERSION, 4u, 8u, qrn_pilots, 1024u, 65536u, 0u
        };
        alignas(64) uint32_t var_out[4];
        alignas(64) int16_t qrn_llr[32];
        std::memset(var_out, 0xA5, sizeof(var_out));
        std::memset(qrn_llr, 0xA5, sizeof(qrn_llr));
        const size_t res_bytes = 4u * static_cast<size_t>(qrn_pilots) * sizeof(int16_t);
        const bobcat_status_t qrn_st = bobcat_vara_hf_qrn(
            &ctx, &pqrn, { g_q12_samples, res_bytes },
            { g_q12_samples + 64, 32u * sizeof(int16_t) },
            { var_out, sizeof(var_out) }, { qrn_llr, sizeof(qrn_llr) });
        if (qrn_st == BOBCAT_OK) {
            ++g_deep.vara_qrn;
            ++g_ok.vara_qrn;
        } else {
            assert_all_byte(var_out, sizeof(var_out), 0xA5u);
            assert_all_byte(qrn_llr, sizeof(qrn_llr), 0xA5u);
            if (valid_vh) std::abort();
        }

        bobcat_vara_hf_params_t pvh{};
        pvh.struct_bytes = sizeof(pvh);
        pvh.abi_version = BOBCAT_ABI_VERSION;
        pvh.k = ((vhm >> 2u) & 1u) ? 256u : 128u;
        pvh.rate = ((vhm >> 3u) & 1u) ? BOBCAT_RATE_1_2 : BOBCAT_RATE_7_8;
        pvh.control = 1u + ((vhm >> 4u) & 1u);
        pvh.session = 0x1234u;
        pvh.sequence = 0x0001u;

        size_t vh_ws = 0xCAFEBABEu, vh_st = 0xCAFEBABEu;
        if (bobcat_vara_hf_workspace_bytes(&pvh, &vh_ws) != BOBCAT_OK && vh_ws != 0xCAFEBABEu) {
            std::abort();
        }
        if (bobcat_vara_hf_state_bytes(&pvh, &vh_st) != BOBCAT_OK && vh_st != 0xCAFEBABEu) {
            std::abort();
        }
        if (valid_vh && (vh_ws > ws_valid.bytes || vh_st > kFuzzVaraStateBytes)) {
            std::abort();
        }

        bobcat_verify_policy_t pol_ctrl = pol_valid;
        pol_ctrl.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_ctrl.fa_bits = 24u;
        pol_ctrl.odds_bits = 20u;
        pol_ctrl.looks = (pvh.control == BOBCAT_CONTROL_EBCH) ? 2u : 1u;

        bobcat_verify_policy_t pol_bulk = pol_valid;
        pol_bulk.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_bulk.fa_bits = 24u;
        pol_bulk.odds_bits = 20u;
        pol_bulk.looks = valid_vh ? 40u : 4u; // valid looks >= 12 (up to 40 covers k=128 & k=256 all rates)

        bobcat_round_t rnd0{
            BOBCAT_HF_DATA, 0u, 0u, 0u, pvh.session, pvh.sequence, pvh.k, pvh.rate
        };
        uint8_t ctrl_cw[16];
        std::memset(ctrl_cw, 0xA5, sizeof(ctrl_cw));
        const bobcat_rw_t v_ws = valid_vh ? ws_valid : bobcat_rw_t{ g_ws_storage, 524288u };
        if (bobcat_vara_hf_control_encode(&ctx, &pvh, &rnd0, v_ws, { ctrl_cw, 16u }) != BOBCAT_OK) {
            assert_all_byte(ctrl_cw, sizeof(ctrl_cw), 0xA5u);
            if (valid_vh) std::abort();
        }
        int16_t ctrl_llrs[128];
        if (valid_vh && (cur.u8() & 1u)) {
            packed_bits_to_llrs(ctrl_cw, 128u, 2200, ctrl_llrs);
        } else {
            for (size_t i = 0u; i < 128u; ++i) ctrl_llrs[i] = g_llrs_q8[i];
        }
        bobcat_round_t ctrl_out;
        bobcat_result_t rep;
        std::memset(&ctrl_out, 0xA5, sizeof(ctrl_out));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t crx{ &pol_ctrl, { ctrl_llrs, 128u, 16u, 0u }, { g_ref_q8, 128u, 16u, 0u } };
        const bobcat_status_t cdst = bobcat_vara_hf_control_decode(&ctx, &pvh, &crx, v_ws, &ctrl_out, &rep);
        assert_soft_report(cdst, &ctrl_out, sizeof(ctrl_out), rep);
        if (is_deep_decode_status(cdst)) {
            ++g_deep.vara_ctrl;
        }

        const size_t pay_bytes = static_cast<size_t>((pvh.k - 80u) >> 3u);
        const uint32_t tx0_bits = vara_rv_tx_bits(pvh.k, pvh.rate, 0u);
        const size_t tx0_bytes = (tx0_bits + 7u) / 8u;
        uint8_t vdata[22]{}, vtx0[64], vtx1[64], vdec[22], vack[16];
        for (size_t i = 0u; i < pay_bytes; ++i) vdata[i] = cur.u8();

        std::memset(vtx0, 0xA5, sizeof(vtx0));
        const bobcat_status_t vest0 = bobcat_vara_hf_encode(
            &ctx, &pvh, &rnd0, { vdata, pay_bytes }, v_ws, { vtx0, tx0_bytes });
        if (vest0 != BOBCAT_OK) {
            assert_all_byte(vtx0, tx0_bytes, 0xA5u);
            if (valid_vh) std::abort();
        }

        bobcat_vara_state_t *vs = nullptr;
        if (bobcat_vara_hf_init(&ctx, &pvh, { g_vara_state_storage, vh_st }, &vs) == BOBCAT_OK && vs != nullptr) {
            const bool clean_harq = valid_vh && (force_clean_seed || ((cur.u8() & 1u) != 0u));
            int16_t rv0_llrs[512];
            if (vest0 == BOBCAT_OK && clean_harq) {
                packed_bits_to_llrs(vtx0, tx0_bits, 2200, rv0_llrs);
            } else {
                for (uint32_t i = 0u; i < tx0_bits; ++i) rv0_llrs[i] = g_llrs_q8[i];
            }
            bobcat_rx_t brx0{ &pol_bulk, { rv0_llrs, tx0_bits, 16u, 0u }, { g_ref_q8, 128u, 16u, 0u } };
            const bobcat_status_t cbst0 = bobcat_vara_hf_combine(&ctx, vs, &rnd0, &brx0, v_ws);
            if (valid_vh && cbst0 != BOBCAT_OK) {
                std::abort();
            }

            // Second IR-HARQ round (rv=1) so high-rate R_7_8 reaches full recovery and multi-round combining is exercised
            if (valid_vh && (pvh.rate == BOBCAT_RATE_7_8 || (cur.u8() & 1u))) {
                bobcat_round_t rnd1{
                    BOBCAT_HF_DATA, 1u, 0u, 0u, pvh.session, pvh.sequence, pvh.k, pvh.rate
                };
                const uint32_t tx1_bits = vara_rv_tx_bits(pvh.k, pvh.rate, 1u);
                const size_t tx1_bytes = (tx1_bits + 7u) / 8u;
                std::memset(vtx1, 0xA5, sizeof(vtx1));
                if (bobcat_vara_hf_encode(&ctx, &pvh, &rnd1, { vdata, pay_bytes }, ws_valid, { vtx1, tx1_bytes }) != BOBCAT_OK) {
                    std::abort();
                }
                int16_t rv1_llrs[512];
                if (clean_harq) {
                    packed_bits_to_llrs(vtx1, tx1_bits, 2200, rv1_llrs);
                } else {
                    for (uint32_t i = 0u; i < tx1_bits; ++i) rv1_llrs[i] = g_llrs_q8[512u + i];
                }
                bobcat_rx_t brx1{ &pol_bulk, { rv1_llrs, tx1_bits, 16u, 0u }, { g_ref_q8, 128u, 16u, 0u } };
                if (bobcat_vara_hf_combine(&ctx, vs, &rnd1, &brx1, ws_valid) != BOBCAT_OK) {
                    std::abort();
                }
            }

            std::memset(vdec, 0xA5, sizeof(vdec));
            std::memset(&rep, 0x5A, sizeof(rep));
            const bobcat_status_t vdst = bobcat_vara_hf_decode(&ctx, vs, v_ws, { vdec, pay_bytes }, &rep);
            assert_soft_report(vdst, vdec, pay_bytes, rep);
            if (is_deep_decode_status(vdst)) {
                ++g_deep.vara_hf;
            }
            if (vdst == BOBCAT_OK) {
                ++g_ok.vara_hf;
                if (std::memcmp(vdec, vdata, pay_bytes) != 0) {
                    std::abort();
                }
            }

            std::memset(vack, 0xA5, sizeof(vack));
            const bobcat_status_t vast = bobcat_vara_hf_ack(
                &ctx, vs, { vdata, pay_bytes }, v_ws, { vack, 16u });
            if (vast != BOBCAT_OK) {
                assert_all_byte(vack, sizeof(vack), 0xA5u);
                if (vdst == BOBCAT_OK && valid_vh) {
                    std::abort();
                }
            }
        }
    }

    // 44-50. Wireless Adapters: ADS-B, BLE Coded PHY, RFID (50/50)
    if (run_all_groups || dispatch_group == 5u) {
        // 44-45. ADS-B
        const uint8_t adm = cur.u8();
        const bool valid_ad = (adm & 3u) != 3u;
        bobcat_adsb_params_t pad{
            sizeof(pad), BOBCAT_ABI_VERSION,
            valid_ad ? BOBCAT_EXPERIMENTAL_ADSB : 0u,
            0x4CA71Du, cur.u8() & 1u, BOBCAT_NO_INDEX, 0u, 0u
        };
        size_t aws = 0xCAFEBABEu;
        if (bobcat_adsb_workspace_bytes(&pad, &aws) != BOBCAT_OK && aws != 0xCAFEBABEu) {
            std::abort();
        }
        bobcat_verify_policy_t pol_ad = pol_valid;
        pol_ad.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_ad.fa_bits = 24u;
        pol_ad.odds_bits = 10u;
        pol_ad.looks = 1u;
        int16_t sums112[112];
        for (int i = 0; i < 112; ++i) sums112[i] = 4096;
        int16_t ad_llrs[112];
        if (valid_ad && (cur.u8() & 1u)) {
            uint8_t me7[7], df17[14];
            for (int i = 0; i < 7; ++i) me7[i] = cur.u8();
            make_valid_adsb_df17(0x4CA71Du, me7, df17);
            packed_bits_to_llrs(df17, 112u, 3200, ad_llrs);
        } else {
            for (int i = 0; i < 112; ++i) ad_llrs[i] = g_llrs_q8[i];
        }
        uint8_t aframe[14];
        bobcat_result_t rep;
        std::memset(aframe, 0xA5, sizeof(aframe));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t arx{ &pol_ad, { ad_llrs, 112u, 16u, 0u }, { g_ref_q8, 16u, 16u, 0u } };
        const bobcat_status_t ast = bobcat_adsb_decode(
            valid_ad ? &ctx_adsb : &ctx,
            &pad, &arx, { sums112, sizeof(sums112) }, valid_ad ? ws_valid : ws_adv,
            { aframe, sizeof(aframe) }, &rep);
        assert_soft_report(ast, aframe, sizeof(aframe), rep);
        if (is_deep_decode_status(ast)) {
            ++g_deep.adsb;
        }

        // 46-48. BLE Coded PHY: valid list in {1, 8, 16, 32} (never 4 on valid branch!)
        // and exact chip count = 296 + spreading * (pdu_bits + 27) (382 for S=2, 640 for S=8 at pdu_bits=16)
        static constexpr uint32_t kValidBleLists[4] = { 1u, 8u, 16u, 32u };
        const uint8_t blm = cur.u8();
        const bool valid_ble = force_clean_seed || ((blm & 3u) != 3u);
        const uint32_t ble_sp = (force_clean_seed ? (g_fuzz_invocations & 1ULL) : ((blm >> 2u) & 1u)) ? 8u : 2u;
        const uint32_t ble_list = force_clean_seed
            ? 16u
            : (valid_ble ? kValidBleLists[(blm >> 3u) & 3u] : 4u);
        bobcat_ble_params_t pble{
            sizeof(pble), BOBCAT_ABI_VERSION, ble_sp,
            16u, 0x8E89BED6u, 0x555555u, cur.u8() % 40u, ble_list
        };
        size_t bws = 0xCAFEBABEu;
        const bobcat_status_t bws_st = bobcat_ble_workspace_bytes(&pble, &bws);
        if (bws_st != BOBCAT_OK && bws != 0xCAFEBABEu) {
            std::abort();
        }
        if (valid_ble && (bws_st != BOBCAT_OK || bws > ws_valid.bytes)) {
            std::abort();
        }
        uint8_t bpdu[2] = { cur.u8(), valid_ble ? uint8_t{0u} : cur.u8() };
        uint8_t bchips[96], bout[2];
        const size_t exact_nchips = 296u + static_cast<size_t>(pble.spreading) * (static_cast<size_t>(pble.pdu_bits) + 27u);
        const size_t nchips = valid_ble ? exact_nchips : 576u;
        const size_t cbytes = (exact_nchips + 7u) / 8u;
        std::memset(bchips, 0xA5, sizeof(bchips));
        const bobcat_status_t bl_est = bobcat_ble_encode(
            &ctx, &pble, { bpdu, 2u }, valid_ble ? ws_valid : ws_adv, { bchips, cbytes });
        if (bl_est != BOBCAT_OK) {
            assert_all_byte(bchips, sizeof(bchips), 0xA5u);
            if (valid_ble) std::abort();
        }
        int16_t ble_llrs[640];
        const bool clean_ble = valid_ble && bl_est == BOBCAT_OK && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_ble) {
            packed_bits_to_llrs(bchips, exact_nchips, 3200, ble_llrs);
            if (!force_clean_seed) {
                ble_llrs[cur.u16() % exact_nchips] = -150;
            }
        } else {
            for (size_t i = 0u; i < nchips; ++i) ble_llrs[i] = g_llrs_q8[i];
        }
        bobcat_verify_policy_t pol_ble = pol_valid;
        pol_ble.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_ble.fa_bits = 20u;
        pol_ble.odds_bits = 10u;
        pol_ble.looks = 1u;
        std::memset(bout, 0xA5, sizeof(bout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t blerx{ &pol_ble, { ble_llrs, nchips, 16u, 0u }, { g_ref_q8, 32u, 16u, 0u } };
        const bobcat_status_t blest = bobcat_ble_decode(
            &ctx, &pble, &blerx, valid_ble ? ws_valid : ws_adv, { bout, 2u }, &rep);
        assert_soft_report(blest, bout, 2u, rep);
        if (is_deep_decode_status(blest)) {
            ++g_deep.ble;
        }
        if (blest == BOBCAT_OK) {
            ++g_ok.ble;
            if (clean_ble && std::memcmp(bout, bpdu, 2u) != 0) {
                std::abort();
            }
        }

        // 49-50. RFID: test BOTH BOBCAT_RFID_QUERY (zeroed prf.line, 22 LLRs, 3B out)
        // and BOBCAT_RFID_EPC (FM0/Miller MLSE, 256 LLRs, 14B out), plus adversarial mutations
        {
            const uint8_t rqm = cur.u8();
            const bool valid_rq = force_clean_seed || ((rqm & 3u) != 3u);
            bobcat_rfid_params_t prfq{};
            prfq.struct_bytes = sizeof(prfq);
            prfq.abi_version = BOBCAT_ABI_VERSION;
            prfq.profile = BOBCAT_RFID_QUERY;
            if (valid_rq) {
                std::memset(&prfq.line, 0, sizeof(prfq.line));
            } else {
                prfq.line = { sizeof(prfq.line), BOBCAT_ABI_VERSION, BOBCAT_FM0, 22u, 1u, 4u, 0u, 0u };
            }
            size_t rqws = 0xCAFEBABEu;
            const bobcat_status_t rqws_st = bobcat_rfid_workspace_bytes(&prfq, &rqws);
            if (rqws_st != BOBCAT_OK && rqws != 0xCAFEBABEu) {
                std::abort();
            }
            if (valid_rq && (rqws_st != BOBCAT_OK || rqws > ws_valid.bytes)) {
                std::abort();
            }
            int16_t rq_llrs[44];
            uint8_t q3_expected[3]{};
            const bool clean_rq = valid_rq && (force_clean_seed || ((cur.u8() & 1u) != 0u));
            if (clean_rq) {
                make_valid_rfid_query22(cur.u16(), q3_expected);
                packed_bits_to_llrs(q3_expected, 22u, 3200, rq_llrs);
            } else {
                for (size_t i = 0u; i < 44u; ++i) rq_llrs[i] = g_llrs_q8[i];
            }
            bobcat_verify_policy_t pol_rf = pol_valid;
            pol_rf.tail_mode = BOBCAT_TAIL_ANALYTIC;
            pol_rf.fa_bits = 20u;
            pol_rf.odds_bits = 10u;
            pol_rf.looks = 1u;
            uint8_t rqout[3];
            std::memset(rqout, 0xA5, sizeof(rqout));
            std::memset(&rep, 0x5A, sizeof(rep));
            bobcat_rx_t rqrx{
                &pol_rf,
                { rq_llrs, valid_rq ? 22u : 44u, 16u, 0u },
                { g_ref_q8, 32u, 16u, 0u }
            };
            const bobcat_status_t rqst = bobcat_rfid_decode(
                &ctx, &prfq, &rqrx, valid_rq ? ws_valid : ws_adv, { rqout, sizeof(rqout) }, &rep);
            assert_soft_report(rqst, rqout, sizeof(rqout), rep);
            if (is_deep_decode_status(rqst)) {
                ++g_deep.rfid_query;
            }
            if (rqst == BOBCAT_OK) {
                ++g_ok.rfid_query;
                if (clean_rq && ((rqout[0] != q3_expected[0]) || (rqout[1] != q3_expected[1]) ||
                                 (rqout[2] != static_cast<uint8_t>(q3_expected[2] & 0x80u)))) {
                    std::abort();
                }
            }

            const uint8_t rem_b = cur.u8();
            const bool valid_re = (rem_b & 3u) != 3u;
            bobcat_rfid_params_t prfe{};
            prfe.struct_bytes = sizeof(prfe);
            prfe.abi_version = BOBCAT_ABI_VERSION;
            prfe.profile = BOBCAT_RFID_EPC;
            prfe.line = {
                sizeof(prfe.line), BOBCAT_ABI_VERSION,
                BOBCAT_FM0, 128u, 1u, valid_re ? 4u : 99u, 0u, 0u
            };
            size_t rews = 0xCAFEBABEu;
            if (bobcat_rfid_workspace_bytes(&prfe, &rews) != BOBCAT_OK && rews != 0xCAFEBABEu) {
                std::abort();
            }
            uint8_t reout[14];
            std::memset(reout, 0xA5, sizeof(reout));
            std::memset(&rep, 0x5A, sizeof(rep));
            bobcat_rx_t rerx{
                &pol_rf,
                { g_llrs_q8, 256u, 16u, 0u },
                { g_ref_q8, 32u, 16u, 0u }
            };
            const bobcat_status_t rest = bobcat_rfid_decode(
                &ctx, &prfe, &rerx, valid_re ? ws_valid : ws_adv, { reout, sizeof(reout) }, &rep);
            assert_soft_report(rest, reout, sizeof(reout), rep);
            if (is_deep_decode_status(rest)) {
                ++g_deep.rfid_epc;
            }
        }
    }

    return 0;
}

#if !defined(BOBCAT_LIBFUZZER_MAIN)
int main(int argc, char **argv) {
    bool smoke = false;
    for (int i = 1; i < argc; ++i) {
        if (argv[i] != nullptr && std::strcmp(argv[i], "--smoke") == 0) {
            smoke = true;
        }
    }
    const uint32_t iters = smoke ? 512u : 4096u;
    for (uint32_t it = 0u; it < iters; ++it) {
        bobcat::test_util::SplitMix64 rng(
            bobcat::test_util::b1_trial_seed("m0_m3b_fuzz", "c99_abi_50", 0, "adversarial", it));
        uint8_t buf[96];
        for (size_t k = 0u; k < sizeof(buf); k += 8u) {
            const uint64_t r = rng.next();
            std::memcpy(buf + k, &r, 8u);
        }
        LLVMFuzzerTestOneInput(buf, (it & 3u) == 0u ? 16u : sizeof(buf));
    }
    verify_all_deep_counters(smoke ? "test_fuzz_c_api --smoke" : "test_fuzz_c_api");
    std::printf("PASS: test_fuzz_c_api (%u 50/50-export deep+adversarial transactions, 0 crashes, 0 VTC leaks)\n",
                iters);
    return 0;
}
#endif
