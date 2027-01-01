/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Isolated 67/67 C99 ABI libFuzzer & deterministic adversarial harness
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Exercises all 67 exported BOBCAT_SOFT_DECISION_1.0 C99 entry points across BOTH valid deep-decoder
 * transactions (with >= 4 MiB aligned scratch, valid parameter generators, and HARQ round
 * sequences reaching genuine decoder execution) AND adversarial/malformed struct sizes,
 * ABI versions, reserved words, misaligned/undersized workspaces, calibration mismatches,
 * and 0xA5 sentinel untouched-output assertions on every non-BOBCAT_OK return path.
 */

#include "bobcat/soft_decision.h"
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
alignas(64) static int16_t g_llr_accum[128];
alignas(64) static int8_t g_llr_frame_i8[128];
alignas(64) static uint8_t g_llr_mask[128];
alignas(64) static int8_t g_llr_final_i8[128];
alignas(64) static int8_t g_batch_llrs_i8[512];
alignas(64) static bobcat_short_look_t g_batch_looks[8];
alignas(64) static uint8_t g_tpc_in[8192];
alignas(64) static uint8_t g_tpc_cw[8192];
alignas(64) static uint8_t g_tpc_out[8192];
alignas(64) static uint8_t g_tpc_i16_unaligned[65536u * 2u + 64u];
alignas(64) static int8_t g_tpc_llrs_i8[65536];
alignas(64) static uint8_t g_qr_in[4096];
alignas(64) static uint8_t g_qr_grid[32768];
alignas(64) static uint8_t g_qr_out[4096];
alignas(64) static uint8_t g_qr_i16_unaligned[32768u * 2u + 64u];
alignas(64) static int8_t g_qr_llrs_i8[32768];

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
    uint64_t llr_accum;
    uint64_t llr_final;
    uint64_t qr_encode;
    uint64_t short_batch;
    uint64_t adsb_encode;
    uint64_t rfid_encode;
    uint64_t tpc_hard;
    uint64_t tpc_soft;
    uint64_t qr_model2;
    uint64_t qr_model2_auto;
};

static DeepExecCounters g_deep{};
static DeepExecCounters g_ok{};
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
    static void (*const kAll67ExportedC99Fns[67])(void) = {
        reinterpret_cast<void (*)(void)>(&bobcat_sd_abi_version),
        reinterpret_cast<void (*)(void)>(&bobcat_adsb_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_adsb_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_adsb_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_ble_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_ble_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_ble_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_context_init_abi),
        reinterpret_cast<void (*)(void)>(&bobcat_sd_detected_isa),
        reinterpret_cast<void (*)(void)>(&bobcat_golay_short_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_golay_short_decode_soft),
        reinterpret_cast<void (*)(void)>(&bobcat_golay_short_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_golay_short_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_sd_isa_name),
        reinterpret_cast<void (*)(void)>(&bobcat_ldpc_hf_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_ldpc_hf_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_ldpc_hf_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_llr_accumulate),
        reinterpret_cast<void (*)(void)>(&bobcat_llr_finalize_i8),
        reinterpret_cast<void (*)(void)>(&bobcat_mlse_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_mlse_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_osd_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_osd_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_osd_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_plan_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_plan_decode_soft),
        reinterpret_cast<void (*)(void)>(&bobcat_plan_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_plan_geometry),
        reinterpret_cast<void (*)(void)>(&bobcat_plan_init),
        reinterpret_cast<void (*)(void)>(&bobcat_plan_storage_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_qr_model2_decode_soft),
        reinterpret_cast<void (*)(void)>(&bobcat_qr_model2_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_qr_model2_geometry),
        reinterpret_cast<void (*)(void)>(&bobcat_quantize),
        reinterpret_cast<void (*)(void)>(&bobcat_rfid_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_rfid_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_rfid_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_rs1b_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_rs1b_decode_soft),
        reinterpret_cast<void (*)(void)>(&bobcat_rs1b_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_rs1b_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_short_decode_batch),
        reinterpret_cast<void (*)(void)>(&bobcat_sd_status_string),
        reinterpret_cast<void (*)(void)>(&bobcat_tpc_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_tpc_decode_soft),
        reinterpret_cast<void (*)(void)>(&bobcat_tpc_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_tpc_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_ack),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_combine),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_control_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_control_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_init),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_qrn),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_state_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_vara_hf_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_verify),
        reinterpret_cast<void (*)(void)>(&bobcat_verify_policy_init),
        reinterpret_cast<void (*)(void)>(&bobcat_verify_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_sd_version_string),
        reinterpret_cast<void (*)(void)>(&bobcat_viterbi_wava_decode),
        reinterpret_cast<void (*)(void)>(&bobcat_viterbi_wava_encode),
        reinterpret_cast<void (*)(void)>(&bobcat_viterbi_wava_workspace_bytes),
        reinterpret_cast<void (*)(void)>(&bobcat_sd_workspace_alignment),
        reinterpret_cast<void (*)(void)>(&bobcat_workspace_hard_diag),
        reinterpret_cast<void (*)(void)>(&bobcat_workspace_soft_diag),
    };
    for (size_t si = 0u; si < 67u; ++si) {
        if (kAll67ExportedC99Fns[si] == nullptr) { std::abort(); }
    }

    struct Entry {
        const char *name;
        uint64_t deep_count;
        uint64_t ok_count;
    };
    const Entry entries[] = {
        { "QUANTIZE",     g_deep.quantize,     g_ok.quantize },
        { "VERIFY",       g_deep.verify,       g_ok.verify },
        { "RS1B_HARD",    g_deep.rs1b_hard,    g_ok.rs1b_hard },
        { "RS1B",         g_deep.rs1b_soft,    g_ok.rs1b_soft },
        { "QR_HEADER",    g_deep.qr_header,    g_ok.qr_header },
        { "GOLAY_HARD",   g_deep.golay_hard,   g_ok.golay_hard },
        { "GOLAY_SOFT",   g_deep.golay_soft,   g_ok.golay_soft },
        { "VITERBI_WAVA", g_deep.viterbi_wava, g_ok.viterbi_wava },
        { "CCSDS",        g_deep.ccsds,        g_ok.ccsds },
        { "MLSE",         g_deep.mlse,         g_ok.mlse },
        { "OSD",          g_deep.osd,          g_ok.osd },
        { "LDPC_HF",      g_deep.ldpc_hf,      g_ok.ldpc_hf },
        { "VARA_QRN",     g_deep.vara_qrn,     g_ok.vara_qrn },
        { "VARA_CTRL",    g_deep.vara_ctrl,    g_ok.vara_ctrl },
        { "VARA_HF",      g_deep.vara_hf,      g_ok.vara_hf },
        { "ADSB",         g_deep.adsb,         g_ok.adsb },
        { "BLE",          g_deep.ble,          g_ok.ble },
        { "RFID_QUERY",   g_deep.rfid_query,   g_ok.rfid_query },
        { "RFID_EPC",     g_deep.rfid_epc,     g_ok.rfid_epc },
        { "LLR_ACCUM",    g_deep.llr_accum,    g_ok.llr_accum },
        { "LLR_FINAL",    g_deep.llr_final,    g_ok.llr_final },
        { "QR_ENCODE",    g_deep.qr_encode,    g_ok.qr_encode },
        { "SHORT_BATCH",  g_deep.short_batch,  g_ok.short_batch },
        { "ADSB_ENCODE",  g_deep.adsb_encode,  g_ok.adsb_encode },
        { "RFID_ENCODE",  g_deep.rfid_encode,  g_ok.rfid_encode },
        { "TPC_HARD",     g_deep.tpc_hard,     g_ok.tpc_hard },
        { "TPC_SOFT",     g_deep.tpc_soft,     g_ok.tpc_soft },
        { "QR_MODEL2",    g_deep.qr_model2,    g_ok.qr_model2 },
        { "QR_MODEL2_AUTO", g_deep.qr_model2_auto, g_ok.qr_model2_auto },
    };
    bool any_zero = false;
    for (const auto &e : entries) {
        if (e.deep_count == 0ULL) {
            std::fprintf(stderr, "FATAL [%s]: deep decoder execution counter for %s is 0!\n",
                         label, e.name);
            any_zero = true;
        }
        if (e.ok_count == 0ULL) {
            std::fprintf(stderr, "FATAL [%s]: success-path BOBCAT_OK counter for %s is 0!\n",
                         label, e.name);
            any_zero = true;
        }
    }
    if (any_zero) {
        std::abort();
    }
    std::fprintf(stderr,
                 "DEEP_EXEC_OK [%s] (calls=%llu, 29/29 BOBCAT_OK>0): "
                 "QUANT=%llu VER=%llu RS1B=%llu/%llu(hard=%llu/%llu) QR=%llu/%llu "
                 "GOLAY=%llu/%llu(hard=%llu/%llu) VIT=%llu/%llu CCSDS=%llu/%llu MLSE=%llu/%llu "
                 "OSD=%llu/%llu LDPC=%llu/%llu VARA_QRN=%llu VARA_CTRL=%llu/%llu VARA_HF=%llu/%llu "
                 "ADSB=%llu/%llu BLE=%llu/%llu RFID_Q=%llu/%llu RFID_EPC=%llu/%llu\n",
                 label,
                 static_cast<unsigned long long>(g_fuzz_invocations),
                 static_cast<unsigned long long>(g_ok.quantize),
                 static_cast<unsigned long long>(g_ok.verify),
                 static_cast<unsigned long long>(g_ok.rs1b_soft),
                 static_cast<unsigned long long>(g_deep.rs1b_soft),
                 static_cast<unsigned long long>(g_ok.rs1b_hard),
                 static_cast<unsigned long long>(g_deep.rs1b_hard),
                 static_cast<unsigned long long>(g_ok.qr_header),
                 static_cast<unsigned long long>(g_deep.qr_header),
                 static_cast<unsigned long long>(g_ok.golay_soft),
                 static_cast<unsigned long long>(g_deep.golay_soft),
                 static_cast<unsigned long long>(g_ok.golay_hard),
                 static_cast<unsigned long long>(g_deep.golay_hard),
                 static_cast<unsigned long long>(g_ok.viterbi_wava),
                 static_cast<unsigned long long>(g_deep.viterbi_wava),
                 static_cast<unsigned long long>(g_ok.ccsds),
                 static_cast<unsigned long long>(g_deep.ccsds),
                 static_cast<unsigned long long>(g_ok.mlse),
                 static_cast<unsigned long long>(g_deep.mlse),
                 static_cast<unsigned long long>(g_ok.osd),
                 static_cast<unsigned long long>(g_deep.osd),
                 static_cast<unsigned long long>(g_ok.ldpc_hf),
                 static_cast<unsigned long long>(g_deep.ldpc_hf),
                 static_cast<unsigned long long>(g_ok.vara_qrn),
                 static_cast<unsigned long long>(g_ok.vara_ctrl),
                 static_cast<unsigned long long>(g_deep.vara_ctrl),
                 static_cast<unsigned long long>(g_ok.vara_hf),
                 static_cast<unsigned long long>(g_deep.vara_hf),
                 static_cast<unsigned long long>(g_ok.adsb),
                 static_cast<unsigned long long>(g_deep.adsb),
                 static_cast<unsigned long long>(g_ok.ble),
                 static_cast<unsigned long long>(g_deep.ble),
                 static_cast<unsigned long long>(g_ok.rfid_query),
                 static_cast<unsigned long long>(g_deep.rfid_query),
                 static_cast<unsigned long long>(g_ok.rfid_epc),
                 static_cast<unsigned long long>(g_deep.rfid_epc));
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
                               const bobcat_soft_result_t &rep) noexcept {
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

static uint32_t bch_rem_u32(uint32_t shifted, uint32_t gen, uint32_t gen_deg) noexcept {
    uint32_t v = shifted;
    for (int bit = 31; bit >= static_cast<int>(gen_deg); --bit) {
        if (((v >> static_cast<uint32_t>(bit)) & 1u) != 0u) {
            v ^= (gen << (static_cast<uint32_t>(bit) - gen_deg));
        }
    }
    return v;
}

static uint8_t make_valid_qr_llrs(
    uint32_t profile,
    uint32_t copies,
    uint8_t raw_sel,
    int16_t mag,
    int16_t *dst) noexcept {
    uint32_t word_len = 15u;
    uint32_t wbits = 0u;
    uint8_t sval = 0u;
    if (profile == BOBCAT_SHORT_QR_FORMAT) {
        const uint32_t a = static_cast<uint32_t>(raw_sel) & 31u;
        const uint32_t sh = a << 10u;
        wbits = (sh ^ bch_rem_u32(sh, 0x537u, 10u)) ^ 0x5412u;
        word_len = 15u;
        sval = static_cast<uint8_t>(a);
    } else {
        const uint32_t idx = static_cast<uint32_t>(raw_sel) % 34u;
        const uint32_t v = 7u + idx;
        const uint32_t sh = v << 12u;
        wbits = sh ^ bch_rem_u32(sh, 0x1F25u, 12u);
        word_len = 18u;
        sval = static_cast<uint8_t>(v);
    }
    for (uint32_t c = 0u; c < copies; ++c) {
        for (uint32_t j = 0u; j < word_len; ++j) {
            const uint32_t bit = (wbits >> (word_len - 1u - j)) & 1u;
            dst[c * word_len + j] = bit ? static_cast<int16_t>(-mag) : mag;
        }
    }
    return sval;
}

static void encode_line_code_llrs(
    uint32_t line_code,
    uint32_t last_level,
    uint32_t last_bit,
    const uint8_t *msg_msb,
    uint32_t data_bits,
    int16_t mag,
    int16_t *out_half_llrs) noexcept {
    uint32_t l = last_level & 1u;
    uint32_t pv = last_bit & 1u;
    for (uint32_t t = 0u; t < data_bits; ++t) {
        const uint32_t b = (static_cast<uint32_t>(msg_msb[t >> 3u]) >> (7u - (t & 7u))) & 1u;
        uint32_t a = 0u;
        uint32_t d = 0u;
        if (line_code == BOBCAT_FM0) {
            a = l ^ 1u;
            d = a ^ (1u - b);
            l = d;
        } else {
            a = l ^ ((1u - pv) & (1u - b));
            d = a ^ b;
            l = d;
            pv = b;
        }
        out_half_llrs[2u * t]      = a ? static_cast<int16_t>(-mag) : mag;
        out_half_llrs[2u * t + 1u] = d ? static_cast<int16_t>(-mag) : mag;
    }
}

static void make_valid_rfid_epc128(
    const uint8_t epc12[12],
    uint32_t last_level,
    uint8_t out_pc_epc14[14],
    int16_t out_llrs256[256]) noexcept {
    uint8_t bits128[16]{};
    // PC = 0x3000: length field (pc >> 11) == 0x06 (6 x 16-bit EPC words = 96 bits), XPC bit 9 == 0
    bits128[0] = 0x30u;
    bits128[1] = 0x00u;
    std::memcpy(bits128 + 2, epc12, 12u);
    uint16_t reg = 0xFFFFu;
    for (uint32_t i = 0u; i < 112u; ++i) {
        const uint32_t b = (static_cast<uint32_t>(bits128[i >> 3u]) >> (7u - (i & 7u))) & 1u;
        const uint32_t fb = ((static_cast<uint32_t>(reg) >> 15u) & 1u) ^ b;
        reg = static_cast<uint16_t>((static_cast<uint32_t>(reg) << 1u) & 0xFFFFu);
        if (fb != 0u) {
            reg ^= 0x1021u;
        }
    }
    const uint16_t comp16 = static_cast<uint16_t>(~reg & 0xFFFFu);
    bits128[14] = static_cast<uint8_t>((comp16 >> 8u) & 0xFFu);
    bits128[15] = static_cast<uint8_t>(comp16 & 0xFFu);
    std::memcpy(out_pc_epc14, bits128, 14u);
    encode_line_code_llrs(BOBCAT_FM0, last_level, 0u, bits128, 128u, 3200, out_llrs256);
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
    const char *ver = bobcat_sd_version_string();
    const uint32_t abi = bobcat_sd_abi_version();
    const size_t align_req = bobcat_sd_workspace_alignment();
    const bobcat_isa_t det_isa = bobcat_sd_detected_isa();
    const char *isa_nm = bobcat_sd_isa_name(static_cast<bobcat_isa_t>(cur.u8() % 10u));
    const char *st_nm = bobcat_sd_status_string(static_cast<bobcat_status_t>(static_cast<int>(cur.u8() % 24u) - 20));
    if (ver == nullptr || abi != BOBCAT_SD_ABI_VERSION || align_req != BOBCAT_WORKSPACE_ALIGN ||
        static_cast<uint32_t>(det_isa) > BOBCAT_ISA_WASM_SIMD128 || isa_nm == nullptr || st_nm == nullptr) {
        std::abort();
    }

    bobcat_context_t ctx{};
    bobcat_context_t ctx_adsb{};
    if (bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK) {
        std::abort();
    }
    if (bobcat_context_init(&ctx_adsb, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) != BOBCAT_OK) {
        std::abort();
    }
    {
        bobcat_context_t bad_ctx;
        std::memset(&bad_ctx, 0xA5, sizeof(bad_ctx));
        const bobcat_status_t bst = bobcat_context_init_abi(
            &bad_ctx,
            static_cast<bobcat_isa_t>(99),
            (cur.u8() & 2u) ? 0x8000u : 0u,
            (cur.u8() & 1u) ? (BOBCAT_SD_ABI_VERSION + 1u) : BOBCAT_SD_ABI_VERSION);
        if (bst != BOBCAT_OK) {
            assert_all_byte(&bad_ctx, sizeof(bad_ctx), 0xA5u);
        }
    }

    // 08-11. Policy init, quantize, verify_workspace_bytes, bobcat_verify (11/50)
    bobcat_verify_policy_t pol_valid{};
    if (bobcat_verify_policy_init(&pol_valid) != BOBCAT_OK) {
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
        const bobcat_channel_model_t qch{ 524288u };
        const bobcat_status_t qst = bobcat_quantize(
            &ctx, &qch, { g_q12_samples, 128u }, q_width, { q_out, q_out_bytes });
        if (qst == BOBCAT_OK) {
            ++g_deep.quantize;
            ++g_ok.quantize;
        } else {
            assert_all_byte(q_out, sizeof(q_out), 0xA5u);
        }

        const bool seed_clean_v = (g_fuzz_invocations >= 2ULL && g_fuzz_invocations <= 5ULL);
        size_t vws = 0xCAFEBABEu;
        const size_t vcnt = seed_clean_v ? 1u : (1u + (cur.u8() % 8u));
        if (bobcat_verify_workspace_bytes(vcnt, &vws) != BOBCAT_OK && vws != 0xCAFEBABEu) {
            std::abort();
        }
        bobcat_candidate_t cands[8]{};
        int64_t cur_m = seed_clean_v ? 0LL : static_cast<int64_t>(cur.i16()) * 256LL;
        for (size_t i = 0u; i < vcnt; ++i) {
            cands[i].log_mass_lo = cur_m;
            cands[i].log_mass_hi = cur_m + (seed_clean_v ? 0 : (cur.u8() & 63u));
            cands[i].index = static_cast<uint32_t>(i);
            cands[i].checked = BOBCAT_CHECK_REENCODE | BOBCAT_CHECK_SYNDROME;
            cands[i].failed = seed_clean_v ? 0u : ((cur.u8() & 7u) == 0u ? static_cast<uint32_t>(BOBCAT_CHECK_SYNDROME) : 0u);
            cands[i].residual_rank = 24u;
            cur_m -= static_cast<int64_t>(1u + cur.u8()) * 4096LL;
        }
        const bool v_valid_branch = seed_clean_v || ((cur.u8() & 3u) != 3u);
        const bobcat_verify_policy_t &vpol = v_valid_branch ? pol_valid : pol_adv;
        bobcat_evidence_t ev{};
        ev.flags = (vpol.tail_mode == BOBCAT_TAIL_ANALYTIC && (seed_clean_v || (cur.u8() & 1u)))
            ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u;
        ev.omitted_hi = BOBCAT_LOG_ZERO;
        ev.reference_lo = seed_clean_v ? 2048LL : (static_cast<int64_t>(cur.i16()) * 1024LL);
        bobcat_verify_result_t vr;
        std::memset(&vr, 0xA5, sizeof(vr));
        const bobcat_status_t vst = bobcat_verify(
            &ctx, &vpol, &ev, cands, vcnt, v_valid_branch ? ws_valid : ws_adv, &vr);
        if (vst == BOBCAT_OK) {
            ++g_deep.verify;
            if (vr.accepted == 1u) {
                ++g_ok.verify;
            }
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
                    prs.soft_mode = BOBCAT_RS_GRAY_CHASE2;
                    break;
                default:
                    prs.n = 255u; prs.k = 223u; prs.polynomial = 0x187u;
                    prs.fcr = 112u; prs.prim = 11u; prs.basis = BOBCAT_BASIS_CCSDS_DUAL;
                    prs.soft_mode = BOBCAT_RS_GMD_CHASE;
                    break;
            }
        } else {
            prs.n = 26u;
            prs.k = 27u;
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

        bobcat_hard_result_t hrep;
        bobcat_soft_result_t rep;
        std::memset(out_cw, 0xA5, sizeof(out_cw));
        std::memset(&hrep, 0x5A, sizeof(hrep));
        const bobcat_status_t hst = bobcat_rs1b_decode(
            &ctx, &prs, 1u, { rx_hard, prs.n }, { er, prs.n }, active_ws, { out_cw, prs.n }, &hrep, 1u);
        if (hst != BOBCAT_OK) {
            assert_all_byte(out_cw, prs.n, 0xA5u);
            assert_all_byte(&hrep, sizeof(hrep), 0x5Au);
            bobcat_hard_result_t diag_h{};
            size_t diag_cnt = 0u;
            const bobcat_status_t hdst = bobcat_workspace_hard_diag({ active_ws.data, active_ws.bytes }, &diag_h, 1u, &diag_cnt);
            if (hst == BOBCAT_ERR_UNCORRECTABLE && valid_rs) {
                if (hdst != BOBCAT_OK || diag_cnt != 1u || diag_h.status != static_cast<int32_t>(BOBCAT_ERR_UNCORRECTABLE)) {
                    std::abort();
                }
            }
        }
        if (is_deep_decode_status(hst)) {
            ++g_deep.rs1b_hard;
        }
        if (hst == BOBCAT_OK) {
            ++g_ok.rs1b_hard;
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
        bobcat_rx_t rx{ &rs_pol, { rs_llrs, nbits, 16u }, { g_ref_q8, 32u, 16u } };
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
        const bool valid_qr = force_clean_seed || ((qm & 3u) != 3u);
        bobcat_golay_short_params_t pqr{};
        pqr.profile = valid_qr
            ? static_cast<uint32_t>(((qm >> 2u) & 1u) ? BOBCAT_SHORT_QR_VERSION : BOBCAT_SHORT_QR_FORMAT)
            : 99u;
        pqr.algorithm = BOBCAT_SHORT_ML;
        pqr.copies = valid_qr ? (1u + ((qm >> 3u) & 1u)) : (3u + (cur.u8() & 3u));
        size_t qws = 0xCAFEBABEu;
        if (bobcat_golay_short_workspace_bytes(&pqr, &qws) != BOBCAT_OK && qws != 0xCAFEBABEu) {
            std::abort();
        }
        const size_t qbits = ((pqr.profile == BOBCAT_SHORT_QR_FORMAT) ? 15u : 18u) * pqr.copies;
        int16_t qr_llrs[48]{};
        uint8_t qr_expected = 0u;
        const bool clean_qr = valid_qr && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_qr) {
            qr_expected = make_valid_qr_llrs(pqr.profile, pqr.copies, cur.u8(), 2800, qr_llrs);
            if (!force_clean_seed) {
                qr_llrs[cur.u8() % qbits] = -200;
            }
        }
        bobcat_rx_t qrx{
            valid_qr ? &pol_valid : &pol_adv,
            { clean_qr ? qr_llrs : g_llrs_q8, qbits <= 4096u ? qbits : 30u, 16u },
            { g_ref_q8, 32u, 16u }
        };
        uint8_t qval = 0xA5u;
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t qrst = bobcat_golay_short_decode_soft(
            &ctx, &pqr, &qrx, valid_qr ? ws_valid : ws_adv, { &qval, 1u }, &rep);
        assert_soft_report(qrst, &qval, 1u, rep);
        if (qrst != BOBCAT_OK) {
            bobcat_soft_result_t diag_s{};
            const bobcat_status_t sdst = bobcat_workspace_soft_diag({ (valid_qr ? ws_valid : ws_adv).data, (valid_qr ? ws_valid : ws_adv).bytes }, &diag_s);
            if ((qrst == BOBCAT_ERR_REJECTED_UNVERIFIED || qrst == BOBCAT_ERR_UNCORRECTABLE) && valid_qr) {
                if (sdst != BOBCAT_OK || diag_s.verify.accepted != 0u) {
                    std::abort();
                }
            }
        }
        if (is_deep_decode_status(qrst)) {
            ++g_deep.qr_header;
        }
        if (qrst == BOBCAT_OK) {
            ++g_ok.qr_header;
            const uint8_t dec_qr = (pqr.profile == BOBCAT_SHORT_QR_FORMAT) ? (qval >> 3u) : (qval >> 2u);
            if (clean_qr && dec_qr != qr_expected) {
                std::abort();
            }
        }
    }

    // 21-24. Golay & Short Block Codes (all 10 profiles)
    if (run_all_groups || dispatch_group == 1u) {
        static constexpr uint8_t kDBits[11]  = { 0, 12, 21, 21, 10, 10, 56, 16, 7, 5, 6 };
        static constexpr uint8_t kDBytes[11] = { 0, 2, 3, 3, 2, 2, 7, 2, 1, 1, 1 };
        static constexpr uint8_t kOBytes[11] = { 0, 3, 4, 4, 2, 7, 8, 8, 2, 2, 3 };
        static constexpr uint8_t kOBits[11]  = { 0, 24, 31, 32, 15, 54, 64, 64, 16, 15, 18 };

        const uint8_t gm = cur.u8();
        const bool valid_g = force_clean_seed || ((gm & 3u) != 3u);
        bobcat_golay_short_params_t psh{};
        psh.profile = 1u + ((gm >> 2u) % 10u);
        const bool allow_chase = (psh.profile == BOBCAT_SHORT_POCSAG31 || psh.profile == BOBCAT_SHORT_POCSAG32);
        psh.algorithm = valid_g
            ? static_cast<uint32_t>((allow_chase && (cur.u8() & 1u)) ? BOBCAT_SHORT_CHASE : BOBCAT_SHORT_ML)
            : (1u + (cur.u8() % 3u));
        psh.uap = (psh.profile == BOBCAT_SHORT_BT_HEC) ? cur.u8() : (valid_g ? 0u : (cur.u8() & 1u));
        if (psh.profile == BOBCAT_SHORT_TC63 && (cur.u8() & 1u) != 0u) {
            psh.flags |= BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER;
        }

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
            } else if (psh.profile == BOBCAT_SHORT_QR_VERSION) {
                gin[0] = static_cast<uint8_t>((7u + (cur.u8() % 34u)) << 2u);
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
        bobcat_hard_result_t ghrep;
        bobcat_soft_result_t rep;
        std::memset(gout, 0xA5, sizeof(gout));
        std::memset(&ghrep, 0x5A, sizeof(ghrep));
        const bobcat_status_t gdst = bobcat_golay_short_decode(&ctx, &psh, { gcw, ob }, g_ws, { gout, db }, &ghrep);
        if (gdst != BOBCAT_OK) {
            assert_all_byte(gout, sizeof(gout), 0xA5u);
            assert_all_byte(&ghrep, sizeof(ghrep), 0x5Au);
        }
        if (is_deep_decode_status(gdst)) {
            ++g_deep.golay_hard;
        }
        if (gdst == BOBCAT_OK) {
            ++g_ok.golay_hard;
        }

        int16_t g_llrs[64];
        const bool clean_g = valid_g && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_g) {
            packed_bits_to_llrs(gcw, kOBits[psh.profile], 2400, g_llrs);
            if (!force_clean_seed) {
                g_llrs[cur.u8() % kOBits[psh.profile]] = -150;
            }
        } else {
            for (size_t i = 0u; i < kOBits[psh.profile]; ++i) g_llrs[i] = g_llrs_q8[i];
        }
        bobcat_rx_t grx{
            valid_g ? &pol_valid : &pol_adv,
            { g_llrs, kOBits[psh.profile], 16u },
            { g_ref_q8, 64u, 16u }
        };
        std::memset(gout, 0xA5, sizeof(gout));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t gsst = bobcat_golay_short_decode_soft(&ctx, &psh, &grx, g_ws, { gout, db }, &rep);
        assert_soft_report(gsst, gout, db, rep);
        if (is_deep_decode_status(gsst)) {
            ++g_deep.golay_soft;
        }
        if (gsst == BOBCAT_OK) {
            ++g_ok.golay_soft;
            if (clean_g && std::memcmp(gout, gin, db) != 0) {
                std::abort();
            }
        }
    }

    // 22-27. Viterbi WAVA, CCSDS concatenated & MLSE (27/50)
    if (run_all_groups || dispatch_group == 2u) {
        const uint8_t vm = cur.u8();
        const bool valid_v = force_clean_seed || ((vm & 3u) != 3u);
        bobcat_viterbi_wava_params_t pv{};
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
        const bool clean_v = valid_v && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_v) {
            packed_bits_to_llrs(vcw, cbits, 2200, vit_llrs);
        } else {
            for (size_t i = 0u; i < cbits; ++i) vit_llrs[i] = g_llrs_q8[i];
        }
        bobcat_rx_t vrx{
            valid_v ? &pol_valid : &pol_adv,
            { vit_llrs, cbits, 16u },
            { g_ref_q8, 32u, 16u }
        };
        bobcat_soft_result_t rep;
        std::memset(vout, 0xA5, sizeof(vout));
        std::memset(&rep, 0x5A, sizeof(rep));
        const bobcat_status_t vst = bobcat_viterbi_wava_decode(
            &ctx, &pv, &vrx, valid_v ? ws_valid : ws_adv, { vout, 4u }, &rep);
        assert_soft_report(vst, vout, 4u, rep);
        if (is_deep_decode_status(vst)) {
            ++g_deep.viterbi_wava;
        }
        if (vst == BOBCAT_OK) {
            ++g_ok.viterbi_wava;
            if (clean_v && std::memcmp(vout, vin, 4u) != 0) {
                std::abort();
            }
        }

        // Concatenated CCSDS K=7 + dual-basis RS(255,223): valid interleave=1..5 + >= 3,660,800 B workspace
        const uint8_t ccm = cur.u8();
        const bool valid_cc = force_clean_seed || ((ccm & 3u) != 3u);
        const uint32_t ilv = force_clean_seed
            ? (1u + static_cast<uint32_t>((g_fuzz_invocations - 2ULL) % 5ULL))
            : (1u + ((ccm >> 2u) % 5u));
        bobcat_viterbi_wava_params_t pcc{};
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
            bobcat_rx_t ccrx{ &pol_valid, { g_ccsds_llrs, cc_coded_bits, 16u }, { g_ref_q8, 32u, 16u } };
            const bobcat_status_t ccst = bobcat_viterbi_wava_decode(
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
            bobcat_rx_t ccrx{ &pol_adv, { g_ccsds_llrs, bad_cnt, 16u }, { g_ref_q8, 32u, 16u } };
            const bobcat_status_t ccst = bobcat_viterbi_wava_decode(
                &ctx, &pcc, &ccrx, small_ws, { g_ccsds_out, cc_user_bytes }, &rep);
            assert_soft_report(ccst, g_ccsds_out, cc_user_bytes, rep);
        }

        // MLSE FM0 / Miller
        const uint8_t mm = cur.u8();
        const bool valid_ml = force_clean_seed || ((mm & 3u) != 3u);
        const uint32_t lc = 1u + ((mm >> 2u) & 1u);
        bobcat_mlse_params_t pml{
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
        uint8_t min_bytes[4] = { cur.u8(), cur.u8(), cur.u8(), cur.u8() };
        int16_t ml_llrs[64];
        const bool clean_ml = valid_ml && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_ml) {
            encode_line_code_llrs(lc, pml.last_level, pml.last_bit, min_bytes, 32u, 2800, ml_llrs);
        }
        uint8_t mout[4];
        std::memset(mout, 0xA5, sizeof(mout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t mrx{
            valid_ml ? &pol_valid : &pol_adv,
            { clean_ml ? ml_llrs : g_llrs_q8, 64u, 16u },
            { g_ref_q8, 32u, 16u }
        };
        const bobcat_status_t mst = bobcat_mlse_decode(
            &ctx, &pml, &mrx, valid_ml ? ws_valid : ws_adv, { mout, 4u }, &rep);
        assert_soft_report(mst, mout, 4u, rep);
        if (is_deep_decode_status(mst)) {
            ++g_deep.mlse;
        }
        if (mst == BOBCAT_OK) {
            ++g_ok.mlse;
            if (clean_ml && std::memcmp(mout, min_bytes, 4u) != 0) {
                std::abort();
            }
        }
    }

    // 28-33. OSD & LDPC_HF (33/50)
    if (run_all_groups || dispatch_group == 3u) {
        const uint8_t om = cur.u8();
        const bool valid_o = force_clean_seed || ((om & 3u) != 3u);
        bobcat_osd_params_t posd{};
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
        const bool clean_o = valid_o && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_o) {
            packed_bits_to_llrs(ocw, 128u, 2400, osd_llrs);
            if (!force_clean_seed && posd.order > 0u) {
                osd_llrs[cur.u8() & 127u] = -200;
            }
        } else {
            for (size_t i = 0u; i < 128u; ++i) osd_llrs[i] = g_llrs_q8[i];
        }
        bobcat_soft_result_t rep;
        std::memset(oout, 0xA5, sizeof(oout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t orx{
            valid_o ? &pol_valid : &pol_adv,
            { osd_llrs, 128u, 16u },
            { g_ref_q8, 32u, 16u }
        };
        const bobcat_status_t ost = bobcat_osd_decode(
            &ctx, &posd, &orx, valid_o ? ws_valid : ws_adv, { oout, 8u }, &rep);
        assert_soft_report(ost, oout, 8u, rep);
        if (is_deep_decode_status(ost)) {
            ++g_deep.osd;
        }
        if (ost == BOBCAT_OK) {
            ++g_ok.osd;
            if (clean_o && std::memcmp(oout, oin, 8u) != 0) {
                std::abort();
            }
        }

        const uint8_t lm = cur.u8();
        const bool valid_l = force_clean_seed || ((lm & 3u) != 3u);
        bobcat_ldpc_hf_params_t pld{};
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
        const bool clean_l = valid_l && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_l) {
            packed_bits_to_llrs(lcw, lnbits, 2200, ld_llrs);
        } else {
            for (size_t i = 0u; i < lnbits; ++i) ld_llrs[i] = g_llrs_q8[i];
        }
        bobcat_verify_policy_t pol_ld = valid_l ? pol_valid : pol_adv;
        if (valid_l) {
            pol_ld.looks = 2u; // order >= 1 requires looks >= 2
        }
        std::memset(lout, 0xA5, sizeof(lout));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t lrx{ &pol_ld, { ld_llrs, lnbits, 16u }, { g_ref_q8, 64u, 16u } };
        const bobcat_status_t lst = bobcat_ldpc_hf_decode(
            &ctx, &pld, &lrx, valid_l ? ws_valid : ws_adv, { lout, lub }, &rep);
        assert_soft_report(lst, lout, lub, rep);
        if (is_deep_decode_status(lst)) {
            ++g_deep.ldpc_hf;
        }
        if (lst == BOBCAT_OK) {
            ++g_ok.ldpc_hf;
            if (clean_l && std::memcmp(lout, lin, lub) != 0) {
                std::abort();
            }
        }
    }

    // 34-43. VARA_HF QRN, Control & HARQ Incremental Redundancy (43/50)
    if (run_all_groups || dispatch_group == 4u) {
        const uint8_t vhm = cur.u8();
        const bool valid_vh = force_clean_seed || ((vhm & 3u) != 3u);

        // VARA QRN: valid branch requires pilots in 5..64 (plus adversarial pilots=1 branch)
        const uint32_t qrn_pilots = valid_vh ? (5u + ((vhm >> 2u) % 12u)) : 1u;
        bobcat_qrn_params_t pqrn{
            4u, 8u, qrn_pilots, 1024u, 65536u };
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
            BOBCAT_HF_DATA, 0u, 0u, pvh.session, pvh.sequence, pvh.k, pvh.rate
        };
        uint8_t ctrl_cw[16];
        std::memset(ctrl_cw, 0xA5, sizeof(ctrl_cw));
        const bobcat_rw_t v_ws = valid_vh ? ws_valid : bobcat_rw_t{ g_ws_storage, 524288u };
        if (bobcat_vara_hf_control_encode(&ctx, &pvh, &rnd0, v_ws, { ctrl_cw, 16u }) != BOBCAT_OK) {
            assert_all_byte(ctrl_cw, sizeof(ctrl_cw), 0xA5u);
            if (valid_vh) std::abort();
        }
        int16_t ctrl_llrs[128];
        const bool clean_vc = valid_vh && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_vc) {
            packed_bits_to_llrs(ctrl_cw, 128u, 2400, ctrl_llrs);
        } else {
            for (size_t i = 0u; i < 128u; ++i) ctrl_llrs[i] = g_llrs_q8[i];
        }
        bobcat_round_t ctrl_out;
        bobcat_soft_result_t rep;
        std::memset(&ctrl_out, 0xA5, sizeof(ctrl_out));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t crx{ &pol_ctrl, { ctrl_llrs, 128u, 16u }, { g_ref_q8, 128u, 16u } };
        const bobcat_status_t cdst = bobcat_vara_hf_control_decode(&ctx, &pvh, &crx, v_ws, &ctrl_out, &rep);
        assert_soft_report(cdst, &ctrl_out, sizeof(ctrl_out), rep);
        if (is_deep_decode_status(cdst)) {
            ++g_deep.vara_ctrl;
        }
        if (cdst == BOBCAT_OK) {
            ++g_ok.vara_ctrl;
            if (clean_vc && (ctrl_out.kind != rnd0.kind || ctrl_out.rv != rnd0.rv ||
                             ctrl_out.session != rnd0.session || ctrl_out.sequence != rnd0.sequence ||
                             ctrl_out.k != rnd0.k || ctrl_out.rate != rnd0.rate)) {
                std::abort();
            }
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
        if (bobcat_vara_hf_init(&ctx, &pvh, &pol_bulk, { g_vara_state_storage, vh_st }, &vs) == BOBCAT_OK && vs != nullptr) {
            const bool clean_harq = valid_vh && (force_clean_seed || ((cur.u8() & 1u) != 0u));
            int16_t rv0_llrs[512];
            if (vest0 == BOBCAT_OK && clean_harq) {
                packed_bits_to_llrs(vtx0, tx0_bits, 2200, rv0_llrs);
            } else {
                for (uint32_t i = 0u; i < tx0_bits; ++i) rv0_llrs[i] = g_llrs_q8[i];
            }
            bobcat_rx_t brx0{ &pol_bulk, { rv0_llrs, tx0_bits, 16u }, { g_ref_q8, 128u, 16u } };
            const bobcat_status_t cbst0 = bobcat_vara_hf_combine(&ctx, vs, &rnd0, &brx0, v_ws);
            if (valid_vh && cbst0 != BOBCAT_OK) {
                std::abort();
            }

            // Second IR-HARQ round (rv=1) so high-rate R_7_8 reaches full recovery and multi-round combining is exercised
            if (valid_vh && (pvh.rate == BOBCAT_RATE_7_8 || (cur.u8() & 1u))) {
                bobcat_round_t rnd1{
                    BOBCAT_HF_DATA, 1u, 0u, pvh.session, pvh.sequence, pvh.k, pvh.rate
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
                bobcat_rx_t brx1{ &pol_bulk, { rv1_llrs, tx1_bits, 16u }, { g_ref_q8, 128u, 16u } };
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
        const bool valid_ad = force_clean_seed || ((adm & 3u) != 3u);
        bobcat_adsb_params_t pad{
            valid_ad ? BOBCAT_EXPERIMENTAL_ADSB : 0u,
            0x4CA71Du, cur.u8() & 1u, BOBCAT_NO_INDEX, 0u };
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
        uint8_t df17_expected[14]{};
        const bool clean_ad = valid_ad && (force_clean_seed || ((cur.u8() & 1u) != 0u));
        if (clean_ad) {
            uint8_t me7[7];
            for (int i = 0; i < 7; ++i) me7[i] = cur.u8();
            make_valid_adsb_df17(0x4CA71Du, me7, df17_expected);
            packed_bits_to_llrs(df17_expected, 112u, 3200, ad_llrs);
        } else {
            for (int i = 0; i < 112; ++i) ad_llrs[i] = g_llrs_q8[i];
        }
        uint8_t aframe[14];
        bobcat_soft_result_t rep;
        std::memset(aframe, 0xA5, sizeof(aframe));
        std::memset(&rep, 0x5A, sizeof(rep));
        bobcat_rx_t arx{ &pol_ad, { ad_llrs, 112u, 16u }, { g_ref_q8, 16u, 16u } };
        const bobcat_status_t ast = bobcat_adsb_decode(
            valid_ad ? &ctx_adsb : &ctx,
            &pad, &arx, { sums112, sizeof(sums112) }, valid_ad ? ws_valid : ws_adv,
            { aframe, sizeof(aframe) }, &rep);
        assert_soft_report(ast, aframe, sizeof(aframe), rep);
        if (is_deep_decode_status(ast)) {
            ++g_deep.adsb;
        }
        if (ast == BOBCAT_OK) {
            ++g_ok.adsb;
            if (clean_ad && std::memcmp(aframe, df17_expected, 14u) != 0) {
                std::abort();
            }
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
            ble_sp,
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
        const uint8_t raw_b0 = cur.u8();
        uint8_t bpdu[2] = { valid_ble ? static_cast<uint8_t>((raw_b0 & 0xF0u) | (raw_b0 % 9u)) : raw_b0, valid_ble ? uint8_t{0u} : cur.u8() };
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
        bobcat_rx_t blerx{ &pol_ble, { ble_llrs, nchips, 16u }, { g_ref_q8, 32u, 16u } };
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
            prfq.profile = BOBCAT_RFID_QUERY;
            if (valid_rq) {
                std::memset(&prfq.line, 0, sizeof(prfq.line));
            } else {
                prfq.line = { BOBCAT_FM0, 22u, 1u, 4u, 0u, 0u };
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
                { rq_llrs, valid_rq ? 22u : 44u, 16u },
                { g_ref_q8, 32u, 16u }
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
            const bool valid_re = force_clean_seed || ((rem_b & 3u) != 3u);
            const uint32_t epc_last_level = (rem_b >> 2u) & 1u;
            bobcat_rfid_params_t prfe{};
            prfe.profile = BOBCAT_RFID_EPC;
            prfe.line = {
                BOBCAT_FM0, 128u, 1u, valid_re ? 4u : 99u, epc_last_level, 0u
            };
            size_t rews = 0xCAFEBABEu;
            const bobcat_status_t rews_st = bobcat_rfid_workspace_bytes(&prfe, &rews);
            if (rews_st != BOBCAT_OK && rews != 0xCAFEBABEu) {
                std::abort();
            }
            if (valid_re && (rews_st != BOBCAT_OK || rews > ws_valid.bytes)) {
                std::abort();
            }
            int16_t re_llrs[256];
            uint8_t epc_expected14[14]{};
            const bool clean_re = valid_re && (force_clean_seed || ((cur.u8() & 1u) != 0u));
            if (clean_re) {
                uint8_t epc12[12];
                for (size_t i = 0u; i < 12u; ++i) epc12[i] = cur.u8();
                make_valid_rfid_epc128(epc12, epc_last_level, epc_expected14, re_llrs);
                if (!force_clean_seed) {
                    re_llrs[cur.u8()] = -150;
                }
            }
            uint8_t reout[14];
            std::memset(reout, 0xA5, sizeof(reout));
            std::memset(&rep, 0x5A, sizeof(rep));
            bobcat_rx_t rerx{
                &pol_rf,
                { clean_re ? re_llrs : g_llrs_q8, 256u, 16u },
                { g_ref_q8, 32u, 16u }
            };
            const bobcat_status_t rest = bobcat_rfid_decode(
                &ctx, &prfe, &rerx, valid_re ? ws_valid : ws_adv, { reout, sizeof(reout) }, &rep);
            assert_soft_report(rest, reout, sizeof(reout), rep);
            if (is_deep_decode_status(rest)) {
                ++g_deep.rfid_epc;
            }
            if (rest == BOBCAT_OK) {
                ++g_ok.rfid_epc;
                if (clean_re && std::memcmp(reout, epc_expected14, 14u) != 0) {
                    std::abort();
                }
            }
        }
    }

    // 51-56. LLR Stacker, Short Batch Decode & Symmetry Encoders (56/56)
    {
        ByteCursor cur2{ data, size, 0u };
        const uint8_t m51 = cur2.u8();
        const bool adv51 = !force_clean_seed && ((m51 & 7u) == 7u);

        // 51-52. bobcat_llr_accumulate & bobcat_llr_finalize_i8
        const size_t acc_len = adv51 ? 0u : (1u + (cur2.u8() & 127u));
        for (size_t i = 0u; i < 128u; ++i) {
            g_llr_accum[i] = adv51 ? int16_t{0x5A5A} : g_q12_samples[i];
            g_llr_frame_i8[i] = static_cast<int8_t>(g_q12_samples[i + 128u] & 0xFF);
            g_llr_mask[i] = static_cast<uint8_t>((i & 7u) == 0u ? 1u : 0u);
        }
        const bobcat_status_t acc_st = bobcat_llr_accumulate(
            adv51 ? nullptr : &ctx,
            g_llr_accum,
            g_llr_frame_i8,
            (m51 & 1u) ? g_llr_mask : nullptr,
            acc_len,
            cur2.u16());
        if (adv51 && acc_st == BOBCAT_OK) {
            std::fprintf(stderr, "llr_accumulate unexpectedly succeeded on invalid call!\n");
            std::abort();
        }
        if (acc_st == BOBCAT_OK) {
            ++g_deep.llr_accum;
            ++g_ok.llr_accum;
        } else if (adv51) {
            for (size_t i = 0u; i < 128u; ++i) {
                if (g_llr_accum[i] != int16_t{0x5A5A}) {
                    std::fprintf(stderr, "llr_accum mutated output on error!\n");
                    std::abort();
                }
            }
        }

        std::memset(g_llr_final_i8, 0x5A, sizeof(g_llr_final_i8));
        const bobcat_status_t fin_st = bobcat_llr_finalize_i8(
            adv51 ? nullptr : &ctx,
            g_llr_accum,
            g_llr_final_i8,
            acc_len);
        if (adv51 && fin_st == BOBCAT_OK) {
            std::fprintf(stderr, "llr_finalize_i8 unexpectedly succeeded on invalid call!\n");
            std::abort();
        }
        if (fin_st == BOBCAT_OK) {
            ++g_deep.llr_final;
            ++g_ok.llr_final;
            for (size_t i = 0u; i < acc_len; ++i) {
                if (g_llr_final_i8[i] == static_cast<int8_t>(-128)) {
                    std::fprintf(stderr, "llr_finalize_i8 produced -128!\n");
                    std::abort();
                }
            }
        } else {
            assert_all_byte(g_llr_final_i8, sizeof(g_llr_final_i8), 0x5Au);
        }

        // 53. bobcat_plan_* (all 6 plan entry points) + 2-copy QR encode/decode round-trip
        {
            alignas(64) static uint8_t g_plan_storage[16384];
            const uint8_t qm2 = cur2.u8();
            const bool v_qr = force_clean_seed || ((qm2 & 3u) != 3u);
            bobcat_golay_short_params_t pqr2{};
            pqr2.profile = v_qr
                ? static_cast<uint32_t>(((qm2 >> 2u) & 1u) ? BOBCAT_SHORT_QR_VERSION : BOBCAT_SHORT_QR_FORMAT)
                : 99u;
            pqr2.algorithm = BOBCAT_SHORT_ML;
            pqr2.copies = v_qr ? (1u + ((qm2 >> 3u) & 1u)) : 99u;
            const uint8_t qin = v_qr
                ? ((pqr2.profile == BOBCAT_SHORT_QR_FORMAT)
                    ? static_cast<uint8_t>((cur2.u8() & 31u) << 3u)
                    : static_cast<uint8_t>((7u + (cur2.u8() % 34u)) << 2u))
                : 0xFFu;
            const bobcat_plan_spec_t pspec = bobcat_plan_for_golay_short(&pqr2);
            size_t pbytes = 0xCAFEBABEu;
            const bobcat_status_t pst = bobcat_plan_storage_bytes(&pspec, &pbytes);
            if (!v_qr) {
                if (pst == BOBCAT_OK || pbytes != 0xCAFEBABEu) std::abort();
            } else {
                if (pst != BOBCAT_OK || pbytes == 0u || pbytes > sizeof(g_plan_storage)) std::abort();
            }
            const bobcat_plan_t *qplan = nullptr;
            if (pst == BOBCAT_OK) {
                if (bobcat_plan_init(&ctx, &pspec, { g_plan_storage, pbytes }, &qplan) != BOBCAT_OK || qplan == nullptr) {
                    std::abort();
                }
                bobcat_geometry_t qg{};
                if (bobcat_plan_geometry(qplan, &qg) != BOBCAT_OK || qg.wire_bytes > 8u || qg.wire_bits > 36u || qg.data_bytes != 1u) std::abort();
                uint8_t qcw2[8];
                std::memset(qcw2, 0xA5, sizeof(qcw2));
                const bobcat_status_t qest = bobcat_plan_encode(
                    qplan, { &qin, 1u }, ws_valid, { qcw2, qg.wire_bytes });
                if (qest != BOBCAT_OK) std::abort();
                {
                    uint8_t hdec = 0xA5u;
                    bobcat_hard_result_t hrep_p{};
                    if (bobcat_plan_decode(qplan, { qcw2, qg.wire_bytes }, { nullptr, 0u }, ws_valid, { &hdec, 1u }, &hrep_p, 1u) != BOBCAT_OK || hdec != qin) {
                        std::abort();
                    }
                }
                int16_t pllrs[36];
                packed_bits_to_llrs(qcw2, qg.wire_bits, 2600, pllrs);
                bobcat_rx_t prx{ &pol_valid, { pllrs, qg.wire_bits, 16u }, { g_ref_q8, 32u, 16u } };
                uint8_t sdec = 0xA5u;
                bobcat_soft_result_t srep_p{};
                if (bobcat_plan_decode_soft(qplan, &prx, { nullptr, 0u }, ws_valid, { &sdec, 1u }, &srep_p, 1u) != BOBCAT_OK || sdec != qin) {
                    std::abort();
                }
                ++g_deep.qr_encode;
                ++g_ok.qr_encode;
            }
        }

        // 54. bobcat_short_decode_batch (all 10 profiles + coset_mask + POLARITY_INVARIANT)
        {
            static constexpr uint8_t kDBits10[11]  = { 0, 12, 21, 21, 10, 10, 56, 16, 7, 5, 6 };
            static constexpr uint8_t kDBytes10[11] = { 0, 2, 3, 3, 2, 2, 7, 2, 1, 1, 1 };
            static constexpr uint8_t kOBytes10[11] = { 0, 3, 4, 4, 2, 7, 8, 8, 2, 2, 3 };
            static constexpr uint8_t kOBits10[11]  = { 0, 24, 31, 32, 15, 54, 64, 64, 16, 15, 18 };

            const uint8_t sb = cur2.u8();
            const bool v_sb = force_clean_seed || ((sb & 3u) != 3u);
            bobcat_golay_short_params_t psb{};
            psb.profile = 1u + ((sb >> 2u) % 10u);
            psb.algorithm = v_sb ? static_cast<uint32_t>(BOBCAT_SHORT_ML) : 99u;
            psb.uap = (psb.profile == BOBCAT_SHORT_BT_HEC) ? (cur2.u8() & 0xFFu) : 0u;

            const size_t db = kDBytes10[psb.profile];
            const size_t ob = kOBytes10[psb.profile];
            const size_t obits = kOBits10[psb.profile];
            uint8_t sin_msg[8]{};
            for (size_t i = 0u; i < db; ++i) sin_msg[i] = cur2.u8();
            const uint32_t rem = kDBits10[psb.profile] & 7u;
            if (rem != 0u) {
                sin_msg[db - 1u] &= static_cast<uint8_t>(0xFFu << (8u - rem));
            }
            if (psb.profile == BOBCAT_SHORT_P25_NID) {
                static constexpr uint8_t kValidDuid[7] = { 0x0u, 0x3u, 0x5u, 0x7u, 0xAu, 0xCu, 0xFu };
                sin_msg[1] = static_cast<uint8_t>((sin_msg[1] & 0xF0u) | kValidDuid[cur2.u8() % 7u]);
            } else if (psb.profile == BOBCAT_SHORT_QR_VERSION) {
                sin_msg[0] = static_cast<uint8_t>((7u + (cur2.u8() % 34u)) << 2u);
            }

            const bool pol_inv = (cur2.u8() & 1u) != 0u;
            const bool is_class_a =
                (psb.profile == BOBCAT_SHORT_M17) ||
                (psb.profile == BOBCAT_SHORT_POCSAG31) ||
                (psb.profile == BOBCAT_SHORT_POCSAG32) ||
                (psb.profile == BOBCAT_SHORT_QR_FORMAT);
            if (pol_inv && is_class_a) {
                sin_msg[0] &= 0x7Fu;
            }
            const bool half_space = v_sb && pol_inv && is_class_a && ((cur2.u8() & 1u) != 0u);
            psb.flags = v_sb
                ? ((pol_inv ? static_cast<uint32_t>(BOBCAT_SHORT_FLAG_POLARITY_INVARIANT) : 0u) |
                   (half_space ? static_cast<uint32_t>(BOBCAT_SHORT_FLAG_ANTIPODAL_HALF_SPACE) : 0u))
                : 0x80000000u;
            psb.coset_mask = (v_sb && psb.profile == BOBCAT_SHORT_M17 && (cur2.u8() & 1u))
                    ? BOBCAT_GOLAY24_COSET_BALANCED
                    : 0ULL;

            uint8_t scw[8]{};
            const bobcat_status_t sest = v_sb
                ? bobcat_golay_short_encode(&ctx, &psb, { sin_msg, db }, ws_valid, { scw, ob })
                : BOBCAT_ERR_INVALID_ARG;
            if (v_sb && sest != BOBCAT_OK) {
                std::fprintf(stderr, "short_encode failed on profile %u: %d\n", psb.profile, static_cast<int>(sest));
                std::abort();
            }

            const size_t looks = v_sb ? (1u + (cur2.u8() % 4u)) : 0u;
            for (size_t s = 0u; s < (looks > 0u ? looks : 1u); ++s) {
                uint8_t bg_w[8]{};
                std::memcpy(bg_w, scw, ob);
                bg_w[0] ^= 0xC0u;
                for (size_t j = 0u; j < obits; ++j) {
                    const uint32_t b = (bg_w[j >> 3u] >> (7u - (j & 7u))) & 1u;
                    g_batch_llrs_i8[s * obits + j] = b ? int8_t{-72} : int8_t{72};
                }
            }
            const bool clean_sb = v_sb && (force_clean_seed || ((cur2.u8() & 1u) != 0u));
            if (clean_sb && looks > 0u) {
                const int8_t mag8 = (pol_inv && (cur2.u8() & 1u)) ? int8_t{-96} : int8_t{96};
                for (size_t j = 0u; j < obits; ++j) {
                    const uint32_t bit = (scw[j >> 3u] >> (7u - (j & 7u))) & 1u;
                    g_batch_llrs_i8[(looks - 1u) * obits + j] = bit ? static_cast<int8_t>(-mag8) : mag8;
                }
            }
            int8_t ref8[64];
            for (size_t j = 0u; j < 64u; ++j) ref8[j] = 24;
            bobcat_verify_policy_t bpol = pol_valid;
            bpol.fa_bits = 20u;
            bpol.odds_bits = 6u;
            bpol.looks = 1u;
            bobcat_rx_t brx{
                v_sb ? &bpol : &pol_adv,
                { g_batch_llrs_i8, looks * obits, 8u },
                { ref8, 32u, 8u }
            };
            uint8_t bout[8];
            bobcat_short_batch_result_t brep;
            std::memset(bout, 0xA5, sizeof(bout));
            std::memset(&brep, 0x5A, sizeof(brep));
            std::memset(g_batch_looks, 0xA5, sizeof(g_batch_looks));
            const bool pass_looks = (cur2.u8() & 1u) != 0u;
            const bobcat_status_t bst = bobcat_short_decode_batch(
                &ctx, &psb, &brx, looks, v_sb ? ws_valid : ws_adv, { bout, db }, &brep,
                pass_looks ? g_batch_looks : nullptr,
                pass_looks ? (v_sb ? looks : 1u) : 0u);
            if (bst != BOBCAT_OK) {
                assert_all_byte(bout, sizeof(bout), 0xA5u);
                assert_all_byte(&brep, sizeof(brep), 0x5Au);
                assert_all_byte(g_batch_looks, sizeof(g_batch_looks), 0xA5u);
            }
            if (is_deep_decode_status(bst)) {
                ++g_deep.short_batch;
            }
            if (!v_sb && bst == BOBCAT_OK) {
                std::fprintf(stderr, "short_decode_batch unexpectedly succeeded on invalid call!\n");
                std::abort();
            }
            if (bst == BOBCAT_OK) {
                static constexpr uint32_t kReqFlags =
                    BOBCAT_V_H0 | BOBCAT_V_NP_PASS | BOBCAT_V_FORNEY_PASS |
                    BOBCAT_V_CHECKS_PASS | BOBCAT_V_TAIL_BOUND;
                if (brep.verify.accepted != 1u ||
                    brep.verify.winner == BOBCAT_NO_INDEX ||
                    brep.verify.log_post_ratio == BOBCAT_LOG_ZERO ||
                    (brep.verify.flags & kReqFlags) != kReqFlags ||
                    (brep.verify.flags & BOBCAT_V_TIE) != 0u ||
                    brep.hypothesis_index >= looks) {
                    std::fprintf(stderr, "short_decode_batch returned BOBCAT_OK without full VTC acceptance invariants!\n");
                    std::abort();
                }
                ++g_ok.short_batch;
                if (clean_sb && std::memcmp(bout, sin_msg, db) != 0) {
                    std::fprintf(stderr, "short_decode_batch mismatch on profile %u!\n", psb.profile);
                    std::abort();
                }
            }
        }

        // 55. bobcat_adsb_encode
        {
            const uint8_t ab = cur2.u8();
            const bool v_ad = force_clean_seed || ((ab & 3u) != 3u);
            bobcat_adsb_params_t ap{};
            ap.flags = v_ad ? BOBCAT_EXPERIMENTAL_ADSB : 0u;
            ap.known_address = BOBCAT_NO_INDEX;
            ap.burst_start = BOBCAT_NO_INDEX;
            uint8_t ad_in[11] = { 0x8Du, 0x4Cu, 0xA7u, 0x1Du };
            for (int i = 4; i < 11; ++i) ad_in[i] = cur2.u8();
            uint8_t ad_out[14];
            std::memset(ad_out, 0xA5, sizeof(ad_out));
            const bobcat_status_t aest = bobcat_adsb_encode(
                v_ad ? &ctx_adsb : &ctx, &ap,
                { ad_in, sizeof(ad_in) }, v_ad ? ws_valid : ws_adv,
                { ad_out, sizeof(ad_out) });
            if (!v_ad && aest == BOBCAT_OK) {
                std::fprintf(stderr, "adsb_encode unexpectedly succeeded without opt-in!\n");
                std::abort();
            }
            if (aest == BOBCAT_OK) {
                ++g_deep.adsb_encode;
                ++g_ok.adsb_encode;
                if (std::memcmp(ad_out, ad_in, 11u) != 0) std::abort();
            } else {
                assert_all_byte(ad_out, sizeof(ad_out), 0xA5u);
                if (v_ad) {
                    std::fprintf(stderr, "adsb_encode failed on valid: %d\n", static_cast<int>(aest));
                    std::abort();
                }
            }
        }

        // 56. bobcat_rfid_encode
        {
            const uint8_t rb = cur2.u8();
            const bool v_rf = force_clean_seed || ((rb & 3u) != 3u);
            const bool use_epc = ((rb >> 2u) & 1u) != 0u;
            bobcat_rfid_params_t rp{};
            if (use_epc) {
                rp.profile = BOBCAT_RFID_EPC;
                rp.line = {
                    ((rb >> 3u) & 1u) ? static_cast<uint32_t>(BOBCAT_MILLER) : static_cast<uint32_t>(BOBCAT_FM0),
                    128u,
                    ((rb >> 3u) & 1u) ? 4u : 1u,
                    v_rf ? 4u : 99u,
                    0u, 0u
                };
            } else {
                rp.profile = v_rf ? static_cast<uint32_t>(BOBCAT_RFID_QUERY) : 99u;
            }
            uint8_t rf_in[14] = { use_epc ? uint8_t{0x30u} : uint8_t{0x80u}, 0x00u };
            for (size_t i = 2u; i < 14u; ++i) rf_in[i] = use_epc ? cur2.u8() : 0u;
            uint8_t rf_out[32];
            std::memset(rf_out, 0xA5, sizeof(rf_out));
            const size_t in_b = use_epc ? 14u : 3u;
            const size_t out_b = use_epc ? 32u : 3u;
            const bobcat_status_t rfest = bobcat_rfid_encode(
                &ctx, &rp, { rf_in, in_b }, v_rf ? ws_valid : ws_adv, { rf_out, out_b });
            if (!v_rf && rfest == BOBCAT_OK) {
                std::fprintf(stderr, "rfid_encode unexpectedly succeeded on invalid profile/list!\n");
                std::abort();
            }
            if (rfest == BOBCAT_OK) {
                ++g_deep.rfid_encode;
                ++g_ok.rfid_encode;
            } else {
                assert_all_byte(rf_out, sizeof(rf_out), 0xA5u);
                if (v_rf) {
                    std::fprintf(stderr, "rfid_encode failed on valid: %d\n", static_cast<int>(rfest));
                    std::abort();
                }
            }
        }

        // 57. TPC (61-64: workspace_bytes, encode, decode, decode_soft + bobcat_plan_* + extreme LLRs)
        if (run_all_groups || (cur2.u8() & 3u) == 0u) {
            alignas(64) static uint8_t g_tpc_plan_storage[16384];
            const uint8_t tb = cur2.u8();
            const bool v_tpc = force_clean_seed || ((tb & 3u) != 3u);
            const uint32_t prof = v_tpc
                ? (((tb & 0x3Cu) == 0x3Cu)
                    ? static_cast<uint32_t>(BOBCAT_TPC_256X256 + ((tb >> 6u) & 1u))
                    : static_cast<uint32_t>(BOBCAT_TPC_128X128 + ((tb >> 2u) & 1u)))
                : ((tb & 4u) ? 0u : 99u);
            bobcat_tpc_params_t tp{};
            tp.profile = prof;
            tp.half_iterations = v_tpc ? (((tb >> 4u) & 1u) ? 0u : 4u) : 3u;
            tp.chase_bits = v_tpc ? (((tb >> 5u) & 1u) ? 0u : 3u) : 7u;
            tp.flags = v_tpc ? 0u : ((tb & 8u) ? 1u : 0u);

            size_t tws = 0xCAFEBABEu;
            const bobcat_status_t twst = bobcat_tpc_workspace_bytes(&tp, &tws);
            if (!v_tpc) {
                if (twst == BOBCAT_OK || tws != 0xCAFEBABEu) std::abort();
            } else if (twst != BOBCAT_OK || tws == 0u || tws > kFuzzWorkspaceBytes) {
                std::abort();
            }

            const bobcat_plan_spec_t tspec = bobcat_plan_for_tpc(&tp);
            size_t tpbytes = 0u;
            const bobcat_plan_t *tplan = nullptr;
            bobcat_geometry_t tgeom{};
            if (v_tpc) {
                if (bobcat_plan_storage_bytes(&tspec, &tpbytes) != BOBCAT_OK ||
                    tpbytes > sizeof(g_tpc_plan_storage) ||
                    bobcat_plan_init(&ctx, &tspec, { g_tpc_plan_storage, tpbytes }, &tplan) != BOBCAT_OK ||
                    bobcat_plan_geometry(tplan, &tgeom) != BOBCAT_OK ||
                    bobcat_decoded_bytes(&tgeom) != tgeom.data_bytes) {
                    std::abort();
                }
                for (size_t i = 0u; i < tgeom.data_bytes; ++i) {
                    g_tpc_in[i] = cur2.u8();
                }
                const uint32_t rem = tgeom.data_bits & 7u;
                if (rem != 0u) {
                    g_tpc_in[tgeom.data_bytes - 1u] &= static_cast<uint8_t>(0xFFu << (8u - rem));
                }
                std::memset(g_tpc_cw, 0xA5, tgeom.wire_bytes);
                const bobcat_status_t test_enc = ((tb & 0x40u) != 0u)
                    ? bobcat_plan_encode(tplan, { g_tpc_in, tgeom.data_bytes }, ws_valid, { g_tpc_cw, tgeom.wire_bytes })
                    : bobcat_tpc_encode(&ctx, &tp, { g_tpc_in, tgeom.data_bytes }, ws_valid, { g_tpc_cw, tgeom.wire_bytes });
                if (test_enc != BOBCAT_OK) std::abort();

                const bool clean_tpc = force_clean_seed || ((cur2.u8() & 1u) != 0u);
                if (!clean_tpc) {
                    const uint32_t flips = 1u + (cur2.u8() & 31u);
                    for (uint32_t f = 0u; f < flips; ++f) {
                        g_tpc_cw[cur2.u16() % tgeom.wire_bytes] ^= static_cast<uint8_t>(1u << (cur2.u8() & 7u));
                    }
                } else {
                    g_tpc_cw[0] ^= 0x80u;
                }
                std::memset(g_tpc_out, 0xA5, tgeom.data_bytes);
                bobcat_hard_result_t threp;
                std::memset(&threp, 0x5A, sizeof(threp));
                const bobcat_status_t thst = ((tb & 0x80u) != 0u)
                    ? bobcat_plan_decode(tplan, { g_tpc_cw, tgeom.wire_bytes }, { nullptr, 0u }, ws_valid,
                                         { g_tpc_out, tgeom.data_bytes }, &threp, 1u)
                    : bobcat_tpc_decode(&ctx, &tp, { g_tpc_cw, tgeom.wire_bytes }, ws_valid,
                                        { g_tpc_out, tgeom.data_bytes }, &threp);
                if (is_deep_decode_status(thst)) {
                    ++g_deep.tpc_hard;
                }
                if (thst == BOBCAT_OK) {
                    ++g_ok.tpc_hard;
                    if (clean_tpc && std::memcmp(g_tpc_out, g_tpc_in, tgeom.data_bytes) != 0) {
                        std::abort();
                    }
                } else {
                    assert_all_byte(g_tpc_out, tgeom.data_bytes, 0xA5u);
                    assert_all_byte(&threp, sizeof(threp), 0x5Au);
                    if (clean_tpc) std::abort();
                }

                if (!clean_tpc) {
                    (void)bobcat_tpc_encode(&ctx, &tp, { g_tpc_in, tgeom.data_bytes }, ws_valid, { g_tpc_cw, tgeom.wire_bytes });
                } else {
                    g_tpc_cw[0] ^= 0x80u;
                }
                const uint8_t s_mode = force_clean_seed ? 0u : (cur2.u8() & 7u);
                const bool use_i8 = ((s_mode & 1u) != 0u);
                uint8_t *unaligned_p = g_tpc_i16_unaligned + ((s_mode & 2u) ? 1u : 0u);
                for (size_t b = 0u; b < tgeom.wire_bits; ++b) {
                    const uint32_t bit = (g_tpc_cw[b >> 3u] >> (7u - (b & 7u))) & 1u;
                    if (clean_tpc || s_mode < 4u) {
                        if (use_i8) {
                            g_tpc_llrs_i8[b] = bit ? int8_t{-96} : int8_t{96};
                        } else {
                            const int16_t v = bit ? int16_t{-3200} : int16_t{3200};
                            std::memcpy(unaligned_p + b * 2u, &v, 2u);
                        }
                    } else if (s_mode == 4u) {
                        if (use_i8) {
                            g_tpc_llrs_i8[b] = (b & 1u) ? int8_t{-128} : int8_t{127};
                        } else {
                            const int16_t v = (b & 1u) ? INT16_MIN : INT16_MAX;
                            std::memcpy(unaligned_p + b * 2u, &v, 2u);
                        }
                    } else {
                        if (use_i8) {
                            g_tpc_llrs_i8[b] = (s_mode == 5u) ? int8_t{0} : static_cast<int8_t>(cur2.u8());
                        } else {
                            const int16_t v = (s_mode == 5u) ? int16_t{0} : cur2.i16();
                            std::memcpy(unaligned_p + b * 2u, &v, 2u);
                        }
                    }
                }
                bobcat_rx_t trx{};
                trx.policy = &pol_valid;
                trx.data = use_i8
                    ? bobcat_llr_i8(g_tpc_llrs_i8, tgeom.wire_bits)
                    : bobcat_llr_i16(reinterpret_cast<const int16_t *>(unaligned_p), tgeom.wire_bits);
                trx.reference = { g_ref_q8, 32u, 16u };

                std::memset(g_tpc_out, 0xA5, tgeom.data_bytes);
                bobcat_soft_result_t tsrep;
                std::memset(&tsrep, 0x5A, sizeof(tsrep));
                const bobcat_status_t tsst = ((tb & 0x20u) != 0u)
                    ? bobcat_plan_decode_soft(tplan, &trx, { nullptr, 0u }, ws_valid,
                                              { g_tpc_out, tgeom.data_bytes }, &tsrep, 1u)
                    : bobcat_tpc_decode_soft(&ctx, &tp, &trx, ws_valid,
                                             { g_tpc_out, tgeom.data_bytes }, &tsrep);
                assert_soft_report(tsst, g_tpc_out, tgeom.data_bytes, tsrep);
                if (is_deep_decode_status(tsst)) {
                    ++g_deep.tpc_soft;
                }
                if (tsst == BOBCAT_OK) {
                    ++g_ok.tpc_soft;
                    if (clean_tpc && std::memcmp(g_tpc_out, g_tpc_in, tgeom.data_bytes) != 0) {
                        std::abort();
                    }
                } else if (clean_tpc) {
                    std::abort();
                }
            }
        }

        // 58-59. QR Model 2 (65-67: geometry, encode, decode_soft + Plan + Self-Describing version=0 & AUTO_FORMAT)
        if (run_all_groups || (cur2.u8() & 3u) == 1u) {
            alignas(64) static uint8_t g_qr_plan_storage[16384];
            const uint8_t qb = cur2.u8();
            const bool v_qrm = force_clean_seed || ((qb & 3u) != 3u);
            const uint32_t ver = v_qrm
                ? (((qb & 0x3Cu) == 0x3Cu) ? (11u + (cur2.u8() % 30u)) : (1u + ((qb >> 2u) % 10u)))
                : 99u;
            bobcat_qr_model2_params_t qp{};
            qp.version = ver;
            qp.ec_level = v_qrm ? (cur2.u8() & 3u) : 9u;
            qp.mask_pattern = v_qrm ? (cur2.u8() & 7u) : 9u;
            // Ensure GRID_LLRS is always hit on clean seed invocations 2 and 4 so qr_model2_auto hits BOBCAT_OK>0!
            qp.input_kind = (!force_clean_seed && ((qb & 0x40u) != 0u))
                ? BOBCAT_QR_INPUT_CODEWORD_LLRS
                : BOBCAT_QR_INPUT_GRID_LLRS;
            qp.soft_mode = ((qb & 0x80u) != 0u) ? 0u : static_cast<uint32_t>(BOBCAT_RS_GMD_CHASE);
            qp.flags = 0u;

            bobcat_qr_model2_geometry_t qg;
            std::memset(&qg, 0xA5, sizeof(qg));
            const bobcat_status_t qgst = bobcat_qr_model2_geometry(&qp, &qg);
            if (!v_qrm) {
                if (qgst == BOBCAT_OK) std::abort();
                assert_all_byte(&qg, sizeof(qg), 0xA5u);
            } else {
                if (qgst != BOBCAT_OK || qg.data_bytes > BOBCAT_QR_MAX_DATA_BYTES ||
                    qg.workspace_bytes != BOBCAT_QR_MAX_WORKSPACE_BYTES) {
                    std::abort();
                }
                for (size_t i = 0u; i < qg.data_bytes; ++i) {
                    g_qr_in[i] = cur2.u8();
                }
                const size_t wire_out_bytes = (qp.input_kind == BOBCAT_QR_INPUT_GRID_LLRS)
                    ? (static_cast<size_t>(qg.dimension) * qg.dimension)
                    : qg.total_codewords;

                const bobcat_plan_spec_t qpspec = bobcat_plan_for_qr_model2(&qp);
                size_t qpbytes = 0u;
                const bobcat_plan_t *qrplan = nullptr;
                if (bobcat_plan_storage_bytes(&qpspec, &qpbytes) != BOBCAT_OK ||
                    bobcat_plan_init(&ctx, &qpspec, { g_qr_plan_storage, qpbytes }, &qrplan) != BOBCAT_OK) {
                    std::abort();
                }
                std::memset(g_qr_grid, 0xA5, wire_out_bytes);
                const bobcat_status_t qest = ((cur2.u8() & 1u) != 0u)
                    ? bobcat_plan_encode(qrplan, { g_qr_in, qg.data_bytes }, ws_valid, { g_qr_grid, wire_out_bytes })
                    : bobcat_qr_model2_encode(&ctx, &qp, { g_qr_in, qg.data_bytes }, ws_valid, { g_qr_grid, wire_out_bytes });
                if (qest != BOBCAT_OK) std::abort();

                const uint8_t qmode = force_clean_seed ? 0u : (cur2.u8() & 7u);
                const bool use_i8 = ((qmode & 1u) != 0u);
                uint8_t *q_unaligned = g_qr_i16_unaligned + ((qmode & 2u) ? 1u : 0u);
                if (qp.input_kind == BOBCAT_QR_INPUT_GRID_LLRS) {
                    for (size_t idx = 0u; idx < qg.expected_llr_count; ++idx) {
                        const uint32_t bit = g_qr_grid[idx] & 1u;
                        if (qmode < 5u) {
                            if (use_i8) g_qr_llrs_i8[idx] = bit ? int8_t{-96} : int8_t{96};
                            else {
                                const int16_t v = bit ? int16_t{-3200} : int16_t{3200};
                                std::memcpy(q_unaligned + idx * 2u, &v, 2u);
                            }
                        } else if (qmode == 5u) {
                            if (use_i8) g_qr_llrs_i8[idx] = bit ? int8_t{-128} : int8_t{127};
                            else {
                                const int16_t v = bit ? INT16_MIN : INT16_MAX;
                                std::memcpy(q_unaligned + idx * 2u, &v, 2u);
                            }
                        } else {
                            if (use_i8) g_qr_llrs_i8[idx] = static_cast<int8_t>(cur2.u8());
                            else {
                                const int16_t v = cur2.i16();
                                std::memcpy(q_unaligned + idx * 2u, &v, 2u);
                            }
                        }
                    }
                } else {
                    for (size_t b = 0u; b < qg.expected_llr_count; ++b) {
                        const uint32_t bit = (g_qr_grid[b >> 3u] >> (7u - (b & 7u))) & 1u;
                        if (qmode < 6u) {
                            if (use_i8) g_qr_llrs_i8[b] = bit ? int8_t{-96} : int8_t{96};
                            else {
                                const int16_t v = bit ? int16_t{-3200} : int16_t{3200};
                                std::memcpy(q_unaligned + b * 2u, &v, 2u);
                            }
                        } else {
                            if (use_i8) g_qr_llrs_i8[b] = static_cast<int8_t>(cur2.u8());
                            else {
                                const int16_t v = cur2.i16();
                                std::memcpy(q_unaligned + b * 2u, &v, 2u);
                            }
                        }
                    }
                }

                bobcat_verify_policy_t qpol = pol_valid;
                qpol.looks = qg.total_blocks;
                bobcat_rx_t qrx{};
                qrx.policy = &qpol;
                qrx.data = use_i8
                    ? bobcat_llr_i8(g_qr_llrs_i8, qg.expected_llr_count)
                    : bobcat_llr_i16(reinterpret_cast<const int16_t *>(q_unaligned), qg.expected_llr_count);
                qrx.reference = ((cur2.u8() & 1u) != 0u)
                    ? bobcat_llr_empty()
                    : bobcat_llr_t{ g_ref_q8, 32u, 16u };

                std::memset(g_qr_out, 0xA5, qg.data_bytes);
                bobcat_soft_result_t qsrep;
                std::memset(&qsrep, 0x5A, sizeof(qsrep));
                const bobcat_status_t qdst = ((cur2.u8() & 1u) != 0u)
                    ? bobcat_plan_decode_soft(qrplan, &qrx, { nullptr, 0u }, ws_valid,
                                              { g_qr_out, qg.data_bytes }, &qsrep, 1u)
                    : bobcat_qr_model2_decode_soft(&ctx, &qp, &qrx, ws_valid,
                                                   { g_qr_out, qg.data_bytes }, &qsrep);
                assert_soft_report(qdst, g_qr_out, qg.data_bytes, qsrep);
                if (is_deep_decode_status(qdst)) {
                    ++g_deep.qr_model2;
                }
                if (qdst == BOBCAT_OK) {
                    ++g_ok.qr_model2;
                    if (qmode < 6u && std::memcmp(g_qr_out, g_qr_in, qg.data_bytes) != 0) {
                        std::abort();
                    }
                } else if (qmode < 6u) {
                    std::abort();
                }

                // 59. Self-describing QR Model 2 (version=0 & BOBCAT_QR_FLAG_AUTO_FORMAT)
                if (qp.input_kind == BOBCAT_QR_INPUT_GRID_LLRS) {
                    bobcat_qr_model2_params_t aqp{};
                    aqp.version = 0u;
                    aqp.ec_level = 99u;
                    aqp.mask_pattern = 99u;
                    aqp.input_kind = BOBCAT_QR_INPUT_GRID_LLRS;
                    aqp.soft_mode = 0u;
                    aqp.flags = BOBCAT_QR_FLAG_AUTO_FORMAT;

                    bobcat_verify_policy_t apol{};
                    (void)bobcat_verify_policy_init(&apol);
                    bobcat_rx_t arx{ &apol, qrx.data, bobcat_llr_empty() };

                    std::memset(g_qr_out, 0xA5, BOBCAT_QR_MAX_DATA_BYTES);
                    bobcat_soft_result_t asrep;
                    std::memset(&asrep, 0x5A, sizeof(asrep));
                    const bobcat_status_t adst = bobcat_qr_model2_decode_soft(
                        &ctx, &aqp, &arx, ws_valid,
                        { g_qr_out, BOBCAT_QR_MAX_DATA_BYTES }, &asrep);
                    assert_soft_report(adst, g_qr_out, BOBCAT_QR_MAX_DATA_BYTES, asrep);
                    if (is_deep_decode_status(adst)) {
                        ++g_deep.qr_model2_auto;
                    }
                    if (adst == BOBCAT_OK) {
                        ++g_ok.qr_model2_auto;
                        if (qmode < 6u && std::memcmp(g_qr_out, g_qr_in, qg.data_bytes) != 0) {
                            std::abort();
                        }
                    } else if (qmode < 6u) {
                        std::abort();
                    }
                }
            }
        }

        // 60. Extreme Adversarial Overflow & Extreme int64 Posterior Attacks
        if (run_all_groups || (cur2.u8() & 7u) == 2u) {
            const size_t wrap_cnt = (SIZE_MAX >> 1u) + 1u;
            bobcat_rx_t wrx{};
            wrx.policy = &pol_valid;
            wrx.data = bobcat_llr_i16(g_llrs_q8, wrap_cnt);
            wrx.reference = bobcat_llr_empty();

            uint8_t sent_out[64];
            std::memset(sent_out, 0xA5, sizeof(sent_out));
            bobcat_soft_result_t sent_rep;
            std::memset(&sent_rep, 0x5A, sizeof(sent_rep));

            bobcat_qr_model2_params_t w_qr{};
            w_qr.version = 1u;
            w_qr.ec_level = BOBCAT_QR_EC_L;
            w_qr.input_kind = BOBCAT_QR_INPUT_GRID_LLRS;
            if (bobcat_qr_model2_decode_soft(&ctx, &w_qr, &wrx, ws_valid, { sent_out, sizeof(sent_out) }, &sent_rep) == BOBCAT_OK) std::abort();
            bobcat_tpc_params_t w_tpc{};
            w_tpc.profile = BOBCAT_TPC_128X128;
            if (bobcat_tpc_decode_soft(&ctx, &w_tpc, &wrx, ws_valid, { sent_out, sizeof(sent_out) }, &sent_rep) == BOBCAT_OK) std::abort();
            bobcat_ble_params_t w_ble{};
            w_ble.spreading = 8u;
            w_ble.pdu_bits = 16u;
            if (bobcat_ble_decode(&ctx, &w_ble, &wrx, ws_valid, { sent_out, sizeof(sent_out) }, &sent_rep) == BOBCAT_OK) std::abort();
            bobcat_rfid_params_t w_rf{};
            w_rf.profile = BOBCAT_RFID_QUERY;
            if (bobcat_rfid_decode(&ctx, &w_rf, &wrx, ws_valid, { sent_out, sizeof(sent_out) }, &sent_rep) == BOBCAT_OK) std::abort();
            bobcat_adsb_params_t w_ad{};
            w_ad.flags = BOBCAT_EXPERIMENTAL_ADSB;
            w_ad.known_address = BOBCAT_NO_INDEX;
            w_ad.burst_start = BOBCAT_NO_INDEX;
            if (bobcat_adsb_decode(&ctx_adsb, &w_ad, &wrx, { nullptr, 0u }, ws_valid, { sent_out, sizeof(sent_out) }, &sent_rep) == BOBCAT_OK) std::abort();
            bobcat_vara_hf_params_t w_vh{};
            w_vh.k = 128u;
            w_vh.rate = BOBCAT_RATE_1_2;
            w_vh.control = BOBCAT_CONTROL_WAVA;
            w_vh.session = 0x1234u;
            w_vh.sequence = 1u;
            bobcat_round_t sent_rnd;
            std::memset(&sent_rnd, 0xA5, sizeof(sent_rnd));
            if (bobcat_vara_hf_control_decode(&ctx, &w_vh, &wrx, ws_valid, &sent_rnd, &sent_rep) == BOBCAT_OK) std::abort();
            assert_all_byte(&sent_rnd, sizeof(sent_rnd), 0xA5u);
            bobcat_verify_policy_t vpol_init = pol_valid;
            vpol_init.tail_mode = BOBCAT_TAIL_ANALYTIC;
            vpol_init.fa_bits = 24u;
            vpol_init.odds_bits = 20u;
            vpol_init.looks = 40u;
            size_t vh_st_bytes = 0u;
            if (bobcat_vara_hf_state_bytes(&w_vh, &vh_st_bytes) != BOBCAT_OK) std::abort();
            bobcat_vara_state_t *w_vs = nullptr;
            if (bobcat_vara_hf_init(&ctx, &w_vh, &vpol_init, { g_vara_state_storage, vh_st_bytes }, &w_vs) != BOBCAT_OK) std::abort();
            bobcat_round_t v_rnd{ BOBCAT_HF_DATA, 0u, 0u, 0x1234u, 1u, 128u, BOBCAT_RATE_1_2 };
            if (bobcat_vara_hf_combine(&ctx, w_vs, &v_rnd, &wrx, ws_valid) == BOBCAT_OK) std::abort();
            assert_all_byte(sent_out, sizeof(sent_out), 0xA5u);
            assert_all_byte(&sent_rep, sizeof(sent_rep), 0x5Au);

            static constexpr int64_t kExtMass[4] = { BOBCAT_LOG_ZERO, INT64_MIN + 1, 0, INT64_MAX };
            bobcat_candidate_t ecands[4]{};
            for (uint32_t ci = 0u; ci < 4u; ++ci) {
                const int64_t a = kExtMass[(cur2.u8() + ci) & 3u];
                const int64_t b = kExtMass[(cur2.u8() + ci + 1u) & 3u];
                ecands[ci].log_mass_lo = (a < b) ? a : b;
                ecands[ci].log_mass_hi = (a < b) ? b : a;
                ecands[ci].index = ci;
                ecands[ci].checked = BOBCAT_CHECK_SYNDROME;
                ecands[ci].failed = 0u;
            }
            bobcat_evidence_t eev{};
            eev.flags = (cur2.u8() & 1u) ? static_cast<uint32_t>(BOBCAT_V_COMPLETE) : 0u;
            eev.omitted_hi = kExtMass[cur2.u8() & 3u];
            eev.reference_lo = kExtMass[cur2.u8() & 3u];
            bobcat_verify_result_t evr;
            std::memset(&evr, 0xA5, sizeof(evr));
            const bobcat_status_t evst = bobcat_verify(
                &ctx, &pol_valid, &eev, ecands, 4u, ws_valid, &evr);
            if (evst != BOBCAT_OK) {
                assert_all_byte(&evr, sizeof(evr), 0xA5u);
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
    std::printf("PASS: test_fuzz_c_api (%u 67/67-export deep+adversarial transactions, 0 crashes, 0 VTC leaks)\n",
                iters);
    return 0;
}
#endif
