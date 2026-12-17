/*
 * Bobcat (BOBCAT_1.0) — Gated Wireless Cross-ISA Parity & Section 5.4 Sensitivity Gates
 * Verifies 0 mismatches across all supported ISAs and AWGN/PPM dB gains at FER 0.01.
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

namespace {

static inline uint32_t bit_get_msb(const uint8_t *buf, size_t idx) {
    return (static_cast<uint32_t>(buf[idx >> 3u]) >> (7u - static_cast<uint32_t>(idx & 7u))) & 1u;
}

static inline void bit_set_msb(uint8_t *buf, size_t idx, uint32_t val) {
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(idx & 7u)));
    if (val != 0u) buf[idx >> 3u] |= mask;
    else buf[idx >> 3u] &= static_cast<uint8_t>(~mask);
}

struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    inline uint64_t next() noexcept {
        uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31u);
    }
    inline double uniform01() noexcept {
        return (static_cast<double>(next() >> 11u) + 0.5) * (1.0 / 9007199254740992.0);
    }
    inline double normal() noexcept {
        const double u1 = uniform01();
        const double u2 = uniform01();
        return sqrt(-2.0 * log(u1)) * cos(6.28318530717958647692 * u2);
    }
};

static inline int16_t quantize_llr_q8(double llr_bits) {
    const double scaled = nearbyint(llr_bits * 256.0);
    if (scaled >= 8192.0) return 8192;
    if (scaled <= -8192.0) return -8192;
    return static_cast<int16_t>(scaled);
}

static uint32_t modes_crc24_msb(const uint8_t *frame14, size_t bits) {
    static constexpr uint32_t kPoly = 0xFFF409u;
    uint32_t reg = 0u;
    for (size_t i = 0u; i < bits; ++i) {
        const uint32_t b = bit_get_msb(frame14, i);
        const uint32_t fb = ((reg >> 23u) & 1u) ^ b;
        reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb != 0u ? kPoly : 0u);
    }
    return reg;
}

static void make_adsb_df17(uint32_t icao24, const uint8_t me7[7], uint8_t out14[14]) {
    out14[0] = 0x8Du;
    out14[1] = static_cast<uint8_t>((icao24 >> 16u) & 0xFFu);
    out14[2] = static_cast<uint8_t>((icao24 >> 8u) & 0xFFu);
    out14[3] = static_cast<uint8_t>(icao24 & 0xFFu);
    memcpy(out14 + 4, me7, 7u);
    const uint32_t crc = modes_crc24_msb(out14, 88u);
    out14[11] = static_cast<uint8_t>((crc >> 16u) & 0xFFu);
    out14[12] = static_cast<uint8_t>((crc >> 8u) & 0xFFu);
    out14[13] = static_cast<uint8_t>(crc & 0xFFu);
}

static uint32_t rfid_crc5_msb(const uint8_t *buf, size_t bits) {
    uint32_t reg = 0x09u;
    for (size_t i = 0u; i < bits; ++i) {
        const uint32_t b = bit_get_msb(buf, i);
        const uint32_t fb = ((reg >> 4u) & 1u) ^ b;
        reg = ((reg << 1u) & 0x1Fu) ^ (fb != 0u ? 0x09u : 0u);
    }
    return reg;
}

static uint16_t rfid_crc16_comp_msb(const uint8_t *buf, size_t bits) {
    uint16_t reg = 0xFFFFu;
    for (size_t i = 0u; i < bits; ++i) {
        const uint32_t b = bit_get_msb(buf, i);
        const uint32_t fb = ((static_cast<uint32_t>(reg) >> 15u) & 1u) ^ b;
        reg = static_cast<uint16_t>((static_cast<uint32_t>(reg) << 1u) & 0xFFFFu);
        if (fb != 0u) reg ^= 0x1021u;
    }
    return static_cast<uint16_t>(~reg);
}

static void rfid_encode_half_symbols(
    uint32_t line_code, uint32_t last_level, uint32_t last_bit,
    const uint8_t bits128[16], uint8_t out_half32[32]) {
    memset(out_half32, 0, 32u);
    uint32_t l = last_level & 1u;
    uint32_t p = last_bit & 1u;
    for (uint32_t i = 0u; i < 128u; ++i) {
        const uint32_t b = bit_get_msb(bits128, i);
        uint32_t a = 0u, d = 0u;
        if (line_code == BOBCAT_FM0) {
            a = l ^ 1u;
            d = a ^ (1u - b);
            l = d;
        } else {
            a = l ^ ((1u - p) & (1u - b));
            d = a ^ b;
            l = d;
            p = b;
        }
        bit_set_msb(out_half32, 2u * i, a);
        bit_set_msb(out_half32, 2u * i + 1u, d);
    }
}

// ----------------------------------------------------------------------------
// 1. Cross-ISA Bit-Exact Parity Across All Supported ISAs
// ----------------------------------------------------------------------------
static int test_cross_isa_parity() {
#if defined(__x86_64__) || defined(_M_X64)
    bobcat_context_t bad_ctx{};
    CHECK(bobcat_context_init(&bad_ctx, sizeof(bad_ctx), BOBCAT_ISA_NEON, 0u) == BOBCAT_ERR_UNSUPPORTED_ISA);
    static const bobcat_isa_t kCandidateIsas[] = {
        BOBCAT_ISA_AUTO,
        BOBCAT_ISA_SSSE3,
        BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI,
        BOBCAT_ISA_AVX512,
        BOBCAT_ISA_AVX512_GFNI
    };
#elif defined(__aarch64__) || defined(_M_ARM64)
    bobcat_context_t bad_ctx{};
    CHECK(bobcat_context_init(&bad_ctx, sizeof(bad_ctx), BOBCAT_ISA_AVX2, 0u) == BOBCAT_ERR_UNSUPPORTED_ISA);
    static const bobcat_isa_t kCandidateIsas[] = {
        BOBCAT_ISA_AUTO,
        BOBCAT_ISA_NEON
    };
#else
    static const bobcat_isa_t kCandidateIsas[] = { BOBCAT_ISA_AUTO };
#endif

    bobcat_context_t scalar_ctx{};
    CHECK(bobcat_context_init(&scalar_ctx, sizeof(scalar_ctx), BOBCAT_ISA_SCALAR, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);

    bobcat_context_t active_ctxs[8];
    uint32_t num_active = 0u;
    for (size_t i = 0u; i < sizeof(kCandidateIsas) / sizeof(kCandidateIsas[0]); ++i) {
        const bobcat_status_t st = bobcat_context_init(
            &active_ctxs[num_active], sizeof(bobcat_context_t), kCandidateIsas[i], BOBCAT_EXPERIMENTAL_ADSB);
        if (st == BOBCAT_OK) {
            ++num_active;
        } else {
            CHECK(st == BOBCAT_ERR_UNSUPPORTED_ISA);
        }
    }
    CHECK(num_active >= 1u);

    void *ws_ref = nullptr, *ws_tst = nullptr;
    CHECK(posix_memalign(&ws_ref, 64u, 524288u) == 0);
    CHECK(posix_memalign(&ws_tst, 64u, 524288u) == 0);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 12u;
    pol.looks = 1u;

    SplitMix64 rng(0xB0BCA73812345678ULL);
    int16_t ref32[32];
    for (uint32_t i = 0u; i < 32u; ++i) ref32[i] = 2800;

    // A. ADS-B parity (unknown-location & declared-burst, clean + noisy + rejected)
    for (uint32_t trial = 0u; trial < 80u; ++trial) {
        uint8_t me7[7], df17[14];
        for (uint32_t j = 0u; j < 7u; ++j) me7[j] = static_cast<uint8_t>(rng.next());
        const uint32_t icao = static_cast<uint32_t>(rng.next() & 0xFFFFFFu);
        make_adsb_df17(icao, me7, df17);

        int16_t llrs[112], sums[112];
        for (uint32_t i = 0u; i < 112u; ++i) {
            const double true_s = bit_get_msb(df17, i) ? -1.0 : 1.0;
            llrs[i] = quantize_llr_q8(true_s * 3.8 + rng.normal() * 2.2);
            sums[i] = static_cast<int16_t>(2200 + (rng.next() % 3800u));
            if ((trial % 7u) == 0u && i < 20u) sums[i] = 1200; // Exercise < 96 valid sums boundary!
        }

        bobcat_adsb_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.flags = BOBCAT_EXPERIMENTAL_ADSB;
        p.known_address = icao;
        p.track_confirmed = (trial & 1u);
        if ((trial & 2u) != 0u) {
            p.burst_start = 24u + (trial % 60u);
            p.burst_bits = 1u + (trial % 16u);
        } else {
            p.burst_start = BOBCAT_NO_INDEX;
            p.burst_bits = 0u;
        }
        bobcat_rx_t rx = { &pol, { llrs, 112u, 16u, 0u }, { ref32, 16u, 16u, 0u } };

        uint8_t out_s[14], out_t[14];
        bobcat_result_t rep_s, rep_t;
        memset(out_s, 0x5A, sizeof(out_s));
        memset(&rep_s, 0x5A, sizeof(rep_s));
        const bobcat_status_t st_s = bobcat_adsb_decode(
            &scalar_ctx, &p, &rx, { sums, sizeof(sums) }, { ws_ref, 524288u }, { out_s, 14u }, &rep_s);

        for (uint32_t k = 0u; k < num_active; ++k) {
            memset(out_t, 0x5A, sizeof(out_t));
            memset(&rep_t, 0x5A, sizeof(rep_t));
            const bobcat_status_t st_t = bobcat_adsb_decode(
                &active_ctxs[k], &p, &rx, { sums, sizeof(sums) }, { ws_tst, 524288u }, { out_t, 14u }, &rep_t);
            CHECK(st_t == st_s);
            CHECK(memcmp(out_t, out_s, 14u) == 0);
            CHECK(memcmp(&rep_t, &rep_s, sizeof(bobcat_result_t)) == 0);
        }
    }

    // B. BLE S=2 & S=8 encode + decode parity (short 88-bit and 320-bit PDUs)
    bobcat_verify_policy_t pol_ble = pol;
    pol_ble.fa_bits = 20u;
    for (uint32_t trial = 0u; trial < 64u; ++trial) {
        const uint32_t pdu_bytes = (trial & 2u) ? 40u : 11u;
        uint8_t pdu[40];
        pdu[0] = 0x42u;
        pdu[1] = static_cast<uint8_t>(pdu_bytes - 2u);
        for (uint32_t j = 2u; j < pdu_bytes; ++j) pdu[j] = static_cast<uint8_t>(rng.next());

        bobcat_ble_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.spreading = (trial & 1u) ? 8u : 2u;
        p.pdu_bits = pdu_bytes * 8u;
        p.access_address = 0x8e89bed6u;
        p.crc_init = 0x555555u;
        p.channel = trial % 40u;
        p.list = 32u;

        const size_t n_chips = 296u + static_cast<size_t>(p.spreading) * (p.pdu_bits + 27u);
        const size_t chip_bytes = (n_chips + 7u) >> 3u;
        uint8_t chips_s[512] = {}, chips_t[512] = {};
        CHECK(bobcat_ble_encode(&scalar_ctx, &p, { pdu, pdu_bytes }, { ws_ref, 524288u }, { chips_s, chip_bytes }) == BOBCAT_OK);

        for (uint32_t k = 0u; k < num_active; ++k) {
            memset(chips_t, 0, sizeof(chips_t));
            CHECK(bobcat_ble_encode(&active_ctxs[k], &p, { pdu, pdu_bytes }, { ws_tst, 524288u }, { chips_t, chip_bytes }) == BOBCAT_OK);
            CHECK(memcmp(chips_s, chips_t, chip_bytes) == 0);
        }

        int16_t llrs[3200];
        const double amp = (p.spreading == 8u) ? 1.05 : 2.1;
        for (size_t i = 0u; i < n_chips; ++i) {
            const double s = bit_get_msb(chips_s, i) ? -1.0 : 1.0;
            llrs[i] = quantize_llr_q8(s * amp + rng.normal() * 1.45);
        }
        bobcat_rx_t rx = { &pol_ble, { llrs, n_chips, 16u, 0u }, { ref32, 32u, 16u, 0u } };

        uint8_t out_s[40], out_t[40];
        bobcat_result_t rep_s, rep_t;
        memset(out_s, 0x3C, sizeof(out_s));
        memset(&rep_s, 0x3C, sizeof(rep_s));
        const bobcat_status_t st_s = bobcat_ble_decode(
            &scalar_ctx, &p, &rx, { ws_ref, 524288u }, { out_s, pdu_bytes }, &rep_s);

        for (uint32_t k = 0u; k < num_active; ++k) {
            memset(out_t, 0x3C, sizeof(out_t));
            memset(&rep_t, 0x3C, sizeof(rep_t));
            const bobcat_status_t st_t = bobcat_ble_decode(
                &active_ctxs[k], &p, &rx, { ws_tst, 524288u }, { out_t, pdu_bytes }, &rep_t);
            CHECK(st_t == st_s);
            CHECK(memcmp(out_t, out_s, pdu_bytes) == 0);
            CHECK(memcmp(&rep_t, &rep_s, sizeof(bobcat_result_t)) == 0);
        }
    }

    // C. RFID Query & EPC (FM0 / Miller M=2,4,8) parity
    for (uint32_t trial = 0u; trial < 80u; ++trial) {
        if ((trial % 5u) == 0u) {
            uint8_t q22[3] = { 0x80u, static_cast<uint8_t>(rng.next()), static_cast<uint8_t>(rng.next() & 0x80u) };
            q22[0] = static_cast<uint8_t>(0x80u | (rng.next() & 0x0Fu));
            const uint32_t c5 = rfid_crc5_msb(q22, 17u);
            for (uint32_t b = 0u; b < 5u; ++b) bit_set_msb(q22, 17u + b, (c5 >> (4u - b)) & 1u);
            int16_t llrs[22];
            for (uint32_t i = 0u; i < 22u; ++i) {
                const double s = bit_get_msb(q22, i) ? -1.0 : 1.0;
                llrs[i] = quantize_llr_q8(s * 3.0 + rng.normal() * 1.9);
            }
            bobcat_rfid_params_t pq{};
            pq.struct_bytes = sizeof(pq);
            pq.abi_version = BOBCAT_ABI_VERSION;
            pq.profile = BOBCAT_RFID_QUERY;
            bobcat_rx_t rx = { &pol_ble, { llrs, 22u, 16u, 0u }, { ref32, 16u, 16u, 0u } };
            uint8_t out_s[3], out_t[3];
            bobcat_result_t rep_s, rep_t;
            memset(out_s, 0x99, 3u); memset(&rep_s, 0x99, sizeof(rep_s));
            const bobcat_status_t st_s = bobcat_rfid_decode(&scalar_ctx, &pq, &rx, { ws_ref, 524288u }, { out_s, 3u }, &rep_s);
            for (uint32_t k = 0u; k < num_active; ++k) {
                memset(out_t, 0x99, 3u); memset(&rep_t, 0x99, sizeof(rep_t));
                const bobcat_status_t st_t = bobcat_rfid_decode(&active_ctxs[k], &pq, &rx, { ws_tst, 524288u }, { out_t, 3u }, &rep_t);
                CHECK(st_t == st_s);
                CHECK(memcmp(out_t, out_s, 3u) == 0);
                CHECK(memcmp(&rep_t, &rep_s, sizeof(bobcat_result_t)) == 0);
            }
        } else {
            uint8_t pkt[16];
            pkt[0] = 0x30u; pkt[1] = 0x00u;
            for (uint32_t j = 2u; j < 14u; ++j) pkt[j] = static_cast<uint8_t>(rng.next());
            const uint16_t c16 = rfid_crc16_comp_msb(pkt, 112u);
            pkt[14] = static_cast<uint8_t>((c16 >> 8u) & 0xFFu);
            pkt[15] = static_cast<uint8_t>(c16 & 0xFFu);

            const uint32_t mode = trial % 4u;
            bobcat_rfid_params_t pe{};
            pe.struct_bytes = sizeof(pe);
            pe.abi_version = BOBCAT_ABI_VERSION;
            pe.profile = BOBCAT_RFID_EPC;
            pe.line.struct_bytes = sizeof(pe.line);
            pe.line.abi_version = BOBCAT_ABI_VERSION;
            pe.line.line_code = (mode == 0u) ? BOBCAT_FM0 : BOBCAT_MILLER;
            pe.line.data_bits = 128u;
            pe.line.m = (mode == 0u) ? 1u : (1u << mode);
            pe.line.list = 16u;
            pe.line.last_level = trial & 1u;
            pe.line.last_bit = (mode == 0u) ? 0u : ((trial >> 1u) & 1u);

            uint8_t half[32];
            rfid_encode_half_symbols(pe.line.line_code, pe.line.last_level, pe.line.last_bit, pkt, half);
            int16_t llrs[256];
            for (uint32_t i = 0u; i < 256u; ++i) {
                const double s = bit_get_msb(half, i) ? -1.0 : 1.0;
                llrs[i] = quantize_llr_q8(s * 2.5 + rng.normal() * 1.6);
            }
            bobcat_rx_t rx = { &pol_ble, { llrs, 256u, 16u, 0u }, { ref32, 16u, 16u, 0u } };
            uint8_t out_s[14], out_t[14];
            bobcat_result_t rep_s, rep_t;
            memset(out_s, 0x99, 14u); memset(&rep_s, 0x99, sizeof(rep_s));
            const bobcat_status_t st_s = bobcat_rfid_decode(&scalar_ctx, &pe, &rx, { ws_ref, 524288u }, { out_s, 14u }, &rep_s);
            for (uint32_t k = 0u; k < num_active; ++k) {
                memset(out_t, 0x99, 14u); memset(&rep_t, 0x99, sizeof(rep_t));
                const bobcat_status_t st_t = bobcat_rfid_decode(&active_ctxs[k], &pe, &rx, { ws_tst, 524288u }, { out_t, 14u }, &rep_t);
                CHECK(st_t == st_s);
                CHECK(memcmp(out_t, out_s, 14u) == 0);
                CHECK(memcmp(&rep_t, &rep_s, sizeof(bobcat_result_t)) == 0);
            }
        }
    }

    free(ws_tst);
    free(ws_ref);
    return 0;
}

// Helper: linearly interpolate SNR (in dB) where FER crosses target (e.g., 0.01)
static double find_fer_crossing_db(const double *snrs, const double *fers, uint32_t n, double target) {
    for (uint32_t i = 1u; i < n; ++i) {
        if (fers[i - 1u] >= target && fers[i] <= target) {
            const double denom = fers[i - 1u] - fers[i];
            if (denom <= 1e-12) return snrs[i];
            const double frac = (fers[i - 1u] - target) / denom;
            return snrs[i - 1u] + frac * (snrs[i] - snrs[i - 1u]);
        }
    }
    return -999.0;
}

// ----------------------------------------------------------------------------
// 2. Section 5.4 Gate A: ADS-B Restricted Repair vs CRC-Only (Known Track, PPM)
//    Required @ FER 0.01: A gain >= +0.27 dB (and K >= +0.40 dB)
// ----------------------------------------------------------------------------
static int test_adsb_sensitivity_gate(double *out_gain_db) {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 10u;
    pol.looks = 1u;

    void *ws_mem = nullptr;
    CHECK(posix_memalign(&ws_mem, 64u, 262144u) == 0);

    static const uint8_t kMe7[7] = { 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC };
    static constexpr uint32_t kIcao = 0xABCDEFu;
    uint8_t true_f[14];
    make_adsb_df17(kIcao, kMe7, true_f);

    bobcat_adsb_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version = BOBCAT_ABI_VERSION;
    p.flags = BOBCAT_EXPERIMENTAL_ADSB;
    p.known_address = kIcao;
    p.track_confirmed = 1u;
    p.burst_start = BOBCAT_NO_INDEX;
    p.burst_bits = 0u;

    static constexpr uint32_t kNumPts = 13u;
    double snrs[kNumPts], fer_cand[kNumPts], fer_base[kNumPts];
    static constexpr uint32_t kTrials = 2500u;
    const double inv_ln2 = 1.44269504088896340736;

    for (uint32_t pt = 0u; pt < kNumPts; ++pt) {
        const double eb_n0_db = 7.0 + 0.5 * static_cast<double>(pt); // 7.0 .. 13.0 dB
        snrs[pt] = eb_n0_db;
        const double eb_n0 = pow(10.0, eb_n0_db / 10.0);
        // Unit coherent PPM: (a,b) = (1,0) or (0,1) + N(0, sigma^2), Eb = 1, N0 = 2*sigma^2 -> sigma^2 = 1/(2*Eb/N0)
        const double sigma2 = 1.0 / (2.0 * eb_n0);
        const double sigma = sqrt(sigma2);

        SplitMix64 rng(0xAD5B0000ULL + pt * 1337ULL);
        uint32_t err_cand = 0u, err_base = 0u;

        for (uint32_t tr = 0u; tr < kTrials; ++tr) {
            int16_t llrs[112], sums[112], ref16[16];
            uint8_t hard14[14] = {};
            uint32_t valid_sums = 0u;

            for (uint32_t i = 0u; i < 112u; ++i) {
                const uint32_t bit = bit_get_msb(true_f, i);
                const double a = (bit ? 1.0 : 0.0) + sigma * rng.normal();
                const double b = (bit ? 0.0 : 1.0) + sigma * rng.normal();
                const double l_bits = ((b - a) / sigma2) * inv_ln2;
                llrs[i] = quantize_llr_q8(l_bits);
                const double s_val = nearbyint((a + b) * 4096.0);
                sums[i] = (s_val > 32767.0) ? 32767 : ((s_val < -32768.0) ? -32768 : static_cast<int16_t>(s_val));
                if (sums[i] >= 2048 && sums[i] <= 6144) ++valid_sums;
                if (llrs[i] < 0) bit_set_msb(hard14, i, 1u);
            }
            for (uint32_t i = 0u; i < 16u; ++i) {
                const double a = sigma * rng.normal();
                const double b = 1.0 + sigma * rng.normal();
                ref16[i] = quantize_llr_q8(((b - a) / sigma2) * inv_ln2);
            }

            // Matched CRC-only baseline (same sums_q12 >= 96, preamble ref > 0, DF17/ICAO, CRC-24 == 0)
            bool ref_pos = true;
            int64_t ref_sum = 0;
            for (uint32_t i = 0u; i < 16u; ++i) ref_sum += ref16[i];
            if (ref_sum <= 0) ref_pos = false;

            const bool base_crc_ok =
                (valid_sums >= 96u) && ref_pos &&
                (modes_crc24_msb(hard14, 112u) == 0u) &&
                (((hard14[0] >> 3u) & 0x1Fu) == 17u) &&
                (((uint32_t(hard14[1]) << 16u) | (uint32_t(hard14[2]) << 8u) | hard14[3]) == kIcao);
            if (!base_crc_ok || memcmp(hard14, true_f, 14u) != 0) {
                ++err_base;
            }

            bobcat_rx_t rx = { &pol, { llrs, 112u, 16u, 0u }, { ref16, 16u, 16u, 0u } };
            uint8_t dec14[14] = {};
            bobcat_result_t rep{};
            const bobcat_status_t st = bobcat_adsb_decode(
                &ctx, &p, &rx, { sums, sizeof(sums) }, { ws_mem, 262144u }, { dec14, 14u }, &rep);
            if (st != BOBCAT_OK || memcmp(dec14, true_f, 14u) != 0) {
                ++err_cand;
            }
        }
        fer_base[pt] = static_cast<double>(err_base) / static_cast<double>(kTrials);
        fer_cand[pt] = static_cast<double>(err_cand) / static_cast<double>(kTrials);
    }

    free(ws_mem);
    const double db_base = find_fer_crossing_db(snrs, fer_base, kNumPts, 0.01);
    const double db_cand = find_fer_crossing_db(snrs, fer_cand, kNumPts, 0.01);
    CHECK(db_base > -100.0 && db_cand > -100.0);
    *out_gain_db = db_base - db_cand;
    CHECK(*out_gain_db >= 0.40);
    return 0;
}

// Independent hard-input K=4 (0x0f, 0x0d) BLE Viterbi baseline on hard-sliced chips
static bool ble_hard_viterbi_decode(
    const bobcat_ble_params_t &p,
    const uint8_t *rx_hard_chips,
    uint8_t *out_pdu) {
    // 1. Block 1: 37 steps x 8 chips (0 -> 0011, 1 -> 1100)
    int32_t pm1[8], npm1[8];
    uint8_t tb1[37][8];
    for (int s = 0; s < 8; ++s) pm1[s] = (s == 0) ? 0 : 0x3FFFFFFF;
    for (uint32_t t = 0u; t < 37u; ++t) {
        for (int s = 0; s < 8; ++s) npm1[s] = 0x3FFFFFFF;
        uint32_t hd[2] = { 0u, 0u }; // Hamming dist to 1100 for coded sym 0 and 1
        static const uint8_t kPat0[4] = { 0, 0, 1, 1 };
        static const uint8_t kPat1[4] = { 1, 1, 0, 0 };
        uint32_t d0[2] = { 0u, 0u }, d1[2] = { 0u, 0u };
        for (uint32_t j = 0u; j < 2u; ++j) {
            for (uint32_t c = 0u; c < 4u; ++c) {
                const uint32_t rc = bit_get_msb(rx_hard_chips, 8u * t + 4u * j + c);
                if (rc != kPat0[c]) ++d0[j];
                if (rc != kPat1[c]) ++d1[j];
            }
            (void)hd;
        }
        for (uint32_t ps = 0u; ps < 8u; ++ps) {
            if (pm1[ps] >= 0x3FFFFFFF) continue;
            for (uint32_t b = 0u; b < 2u; ++b) {
                if (t >= 34u && b != 0u) continue; // TERM1
                const uint32_t v = ((ps << 1u) | b) & 0x0Fu;
                const uint32_t y0 = static_cast<uint32_t>(__builtin_popcount(v & 0x0Fu) & 1);
                const uint32_t y1 = static_cast<uint32_t>(__builtin_popcount(v & 0x0Du) & 1);
                const uint32_t ns = v & 7u;
                const int32_t cand = pm1[ps] + static_cast<int32_t>((y0 ? d1[0] : d0[0]) + (y1 ? d1[1] : d0[1]));
                if (cand < npm1[ns]) {
                    npm1[ns] = cand;
                    tb1[t][ns] = static_cast<uint8_t>(ps);
                }
            }
        }
        memcpy(pm1, npm1, sizeof(pm1));
    }
    uint8_t b1_bits[37];
    uint32_t st = 0u;
    for (int t = 36; t >= 0; --t) {
        b1_bits[t] = static_cast<uint8_t>(st & 1u);
        st = tb1[t][st];
    }
    uint32_t rec_aa = 0u;
    for (uint32_t i = 0u; i < 32u; ++i) rec_aa |= (static_cast<uint32_t>(b1_bits[i]) << i);
    const uint32_t exp_ci0 = (p.spreading == 2u) ? 1u : 0u;
    if (rec_aa != p.access_address || b1_bits[32] != exp_ci0 || b1_bits[33] != 0u) return false;

    // 2. Block 2: T2 = pdu_bits + 27 steps
    const uint32_t T2 = p.pdu_bits + 27u;
    uint8_t (*tb2)[8] = static_cast<uint8_t (*)[8]>(malloc(T2 * 8u));
    if (!tb2) return false;
    int32_t pm2[8], npm2[8];
    for (int s = 0; s < 8; ++s) pm2[s] = (s == 0) ? 0 : 0x3FFFFFFF;
    static const uint8_t kPat0[4] = { 0, 0, 1, 1 };
    static const uint8_t kPat1[4] = { 1, 1, 0, 0 };

    for (uint32_t t = 0u; t < T2; ++t) {
        for (int s = 0; s < 8; ++s) npm2[s] = 0x3FFFFFFF;
        uint32_t d0[2] = { 0u, 0u }, d1[2] = { 0u, 0u };
        if (p.spreading == 2u) {
            for (uint32_t j = 0u; j < 2u; ++j) {
                const uint32_t rc = bit_get_msb(rx_hard_chips, 296u + 2u * t + j);
                d0[j] = (rc != 0u) ? 1u : 0u;
                d1[j] = (rc != 1u) ? 1u : 0u;
            }
        } else {
            for (uint32_t j = 0u; j < 2u; ++j) {
                uint32_t h0 = 0u, h1 = 0u;
                for (uint32_t c = 0u; c < 4u; ++c) {
                    const uint32_t rc = bit_get_msb(rx_hard_chips, 296u + 8u * t + 4u * j + c);
                    if (rc != kPat0[c]) ++h0;
                    if (rc != kPat1[c]) ++h1;
                }
                const uint32_t hard_sym = (h1 < h0) ? 1u : 0u;
                d0[j] = hard_sym;
                d1[j] = 1u - hard_sym;
            }
        }
        for (uint32_t ps = 0u; ps < 8u; ++ps) {
            if (pm2[ps] >= 0x3FFFFFFF) continue;
            for (uint32_t b = 0u; b < 2u; ++b) {
                if (t >= T2 - 3u && b != 0u) continue;
                const uint32_t v = ((ps << 1u) | b) & 0x0Fu;
                const uint32_t y0 = static_cast<uint32_t>(__builtin_popcount(v & 0x0Fu) & 1);
                const uint32_t y1 = static_cast<uint32_t>(__builtin_popcount(v & 0x0Du) & 1);
                const uint32_t ns = v & 7u;
                const int32_t cand = pm2[ps] + static_cast<int32_t>((y0 ? d1[0] : d0[0]) + (y1 ? d1[1] : d0[1]));
                if (cand < npm2[ns]) {
                    npm2[ns] = cand;
                    tb2[t][ns] = static_cast<uint8_t>(ps);
                }
            }
        }
        memcpy(pm2, npm2, sizeof(pm2));
    }

    uint8_t chron[320] = {};
    st = 0u;
    for (int t = static_cast<int>(T2) - 1; t >= 0; --t) {
        if (static_cast<uint32_t>(t) < p.pdu_bits + 24u) {
            bit_set_msb(chron, static_cast<size_t>(t), st & 1u);
        }
        st = tb2[t][st];
    }
    free(tb2);

    // Unwhiten PDU + CRC
    uint32_t w = 0x40u + p.channel;
    for (uint32_t i = 0u; i < p.pdu_bits + 24u; ++i) {
        const uint32_t wb = w & 1u;
        bit_set_msb(chron, i, bit_get_msb(chron, i) ^ wb);
        w = (w >> 1u) ^ (wb * 0x44u);
    }

    // Check CRC-24 (0x00065b)
    uint32_t crc = p.crc_init & 0xFFFFFFu;
    for (uint32_t i = 0u; i < p.pdu_bits; ++i) {
        const uint32_t bit = bit_get_msb(chron, i);
        const uint32_t fb = ((crc >> 23u) & 1u) ^ bit;
        crc = ((crc << 1u) & 0xFFFFFFu) ^ (fb != 0u ? 0x00065Bu : 0u);
    }
    const size_t pdu_bytes = p.pdu_bits >> 3u;
    const uint32_t got_crc =
        (uint32_t(chron[pdu_bytes]) << 16u) | (uint32_t(chron[pdu_bytes + 1u]) << 8u) | chron[pdu_bytes + 2u];
    if (crc != got_crc) return false;

    for (size_t b = 0u; b < pdu_bytes; ++b) {
        uint8_t oct = 0u;
        for (uint32_t k = 0u; k < 8u; ++k) oct |= static_cast<uint8_t>(bit_get_msb(chron, 8u * b + k) << k);
        out_pdu[b] = oct;
    }
    return out_pdu[1] == static_cast<uint8_t>(pdu_bytes - 2u);
}

// ----------------------------------------------------------------------------
// 3. Section 5.4 Gate B: BLE S=2 and S=8 (list=8) vs Hard Viterbi
//    Required @ FER 0.01: K gain >= +2.50 dB, A gain >= +2.00 dB
// ----------------------------------------------------------------------------
static int test_ble_sensitivity_gate(uint32_t spreading, double *out_k_gain, double *out_a_gain) {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 10u;
    pol.looks = 1u;

    bobcat_ble_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version = BOBCAT_ABI_VERSION;
    p.spreading = spreading;
    p.pdu_bits = 88u;
    p.access_address = 0x8e89bed6u;
    p.crc_init = 0x555555u;
    p.channel = 38u;
    p.list = 8u;

    size_t ws_bytes = 0u;
    CHECK(bobcat_ble_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
    void *ws_mem = nullptr;
    CHECK(posix_memalign(&ws_mem, 64u, ws_bytes) == 0);

    static const uint8_t kPdu[11] = {
        0x42, 0x09, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 0x01, 0x02, 0x03
    };
    const size_t n_chips = 296u + static_cast<size_t>(spreading) * 115u;
    uint8_t true_chips[160] = {};
    CHECK(bobcat_ble_encode(&ctx, &p, { kPdu, 11u }, { ws_mem, ws_bytes }, { true_chips, (n_chips + 7u) >> 3u }) == BOBCAT_OK);

    // Relaxed policy to measure pure proposal K-recovery vs verified A-recovery
    bobcat_verify_policy_t pol_k = pol;
    pol_k.fa_bits = 20u;
    pol_k.odds_bits = 0u;

    static constexpr uint32_t kNumPts = 27u;
    double snrs[kNumPts], fer_base_k[kNumPts], fer_base_a[kNumPts], fer_k[kNumPts], fer_a[kNumPts];
    static constexpr uint32_t kTrials = 1500u;
    const double inv_ln2 = 1.44269504088896340736;
    const double start_db = (spreading == 8u) ? -6.5 : -0.5;

    for (uint32_t pt = 0u; pt < kNumPts; ++pt) {
        const double es_n0_db = start_db + 0.60 * static_cast<double>(pt);
        snrs[pt] = es_n0_db;
        const double es_n0 = pow(10.0, es_n0_db / 10.0);
        // Chip BPSK: x = +-1 + N(0, sigma^2), Es/N0 = 1/(2*sigma^2) -> sigma^2 = 1/(2*Es/N0)
        const double sigma2 = 1.0 / (2.0 * es_n0);
        const double sigma = sqrt(sigma2);

        SplitMix64 rng(0xB1EC0DEDULL + spreading * 99991ULL + pt * 131ULL);
        uint32_t err_base_k = 0u, err_base_a = 0u, err_k = 0u, err_a = 0u;

        for (uint32_t tr = 0u; tr < kTrials; ++tr) {
            int16_t llrs[1300], ref32[32];
            uint8_t hard_chips[160] = {};
            for (size_t i = 0u; i < n_chips; ++i) {
                const double s = bit_get_msb(true_chips, i) ? -1.0 : 1.0;
                const double x = s + sigma * rng.normal();
                if (x < 0.0) bit_set_msb(hard_chips, i, 1u);
                llrs[i] = quantize_llr_q8((2.0 * x / sigma2) * inv_ln2);
            }
            for (uint32_t i = 0u; i < 32u; ++i) {
                const double x = 1.0 + sigma * rng.normal();
                ref32[i] = quantize_llr_q8((2.0 * x / sigma2) * inv_ln2);
            }

            uint8_t dec_hard[11] = {};
            const bool hard_ok = ble_hard_viterbi_decode(p, hard_chips, dec_hard) &&
                                 (memcmp(dec_hard, kPdu, 11u) == 0);
            if (!hard_ok) {
                ++err_base_k;
                ++err_base_a;
            } else {
                // Matched A-gate on hard-sliced chip decoder: feed hard-sliced +-1 chip observations
                // at matched chip Es/N0 LLR amplitude into list=1 VTC gate under identical policy!
                int16_t hard_llrs[1300], hard_ref[32];
                const int16_t h_amp = quantize_llr_q8((2.0 / sigma2) * inv_ln2);
                for (size_t i = 0u; i < n_chips; ++i) {
                    hard_llrs[i] = bit_get_msb(hard_chips, i) ? -h_amp : h_amp;
                }
                for (uint32_t i = 0u; i < 32u; ++i) {
                    hard_ref[i] = (ref32[i] < 0) ? -h_amp : h_amp;
                }
                bobcat_ble_params_t p1 = p;
                p1.list = 1u;
                uint8_t dec_ha[11] = {};
                bobcat_result_t rep_ha{};
                bobcat_rx_t rx_ha = { &pol, { hard_llrs, n_chips, 16u, 0u }, { hard_ref, 32u, 16u, 0u } };
                if (bobcat_ble_decode(&ctx, &p1, &rx_ha, { ws_mem, ws_bytes }, { dec_ha, 11u }, &rep_ha) != BOBCAT_OK ||
                    memcmp(dec_ha, kPdu, 11u) != 0) {
                    ++err_base_a;
                }
            }

            uint8_t dec_a[11] = {}, dec_k[11] = {};
            bobcat_result_t rep{};
            bobcat_rx_t rx_a = { &pol, { llrs, n_chips, 16u, 0u }, { ref32, 32u, 16u, 0u } };
            if (bobcat_ble_decode(&ctx, &p, &rx_a, { ws_mem, ws_bytes }, { dec_a, 11u }, &rep) != BOBCAT_OK ||
                memcmp(dec_a, kPdu, 11u) != 0) {
                ++err_a;
            }
            bobcat_rx_t rx_k = { &pol_k, { llrs, n_chips, 16u, 0u }, { ref32, 32u, 16u, 0u } };
            if (bobcat_ble_decode(&ctx, &p, &rx_k, { ws_mem, ws_bytes }, { dec_k, 11u }, &rep) != BOBCAT_OK ||
                memcmp(dec_k, kPdu, 11u) != 0) {
                ++err_k;
            }
        }
        fer_base_k[pt] = static_cast<double>(err_base_k) / static_cast<double>(kTrials);
        fer_base_a[pt] = static_cast<double>(err_base_a) / static_cast<double>(kTrials);
        fer_k[pt] = static_cast<double>(err_k) / static_cast<double>(kTrials);
        fer_a[pt] = static_cast<double>(err_a) / static_cast<double>(kTrials);
    }

    free(ws_mem);
    const double db_base_k = find_fer_crossing_db(snrs, fer_base_k, kNumPts, 0.01);
    const double db_base_a = find_fer_crossing_db(snrs, fer_base_a, kNumPts, 0.01);
    const double db_k = find_fer_crossing_db(snrs, fer_k, kNumPts, 0.01);
    const double db_a = find_fer_crossing_db(snrs, fer_a, kNumPts, 0.01);
    CHECK(db_base_k > -100.0 && db_base_a > -100.0 && db_k > -100.0 && db_a > -100.0);
    *out_k_gain = db_base_k - db_k;
    *out_a_gain = db_base_a - db_a;
    CHECK(*out_k_gain >= 2.50);
    CHECK(*out_a_gain >= 2.00);
    return 0;
}

// ----------------------------------------------------------------------------
// 4. Section 5.4 Gate C: RFID EPC list=16 vs list=1 (FM0 & Miller)
//    Required @ FER 0.01: K gain >= +0.60 dB, A gain >= +0.30 dB
//    Plus Query detect-only vs exact oracle: 0 mismatches (0.00 dB)
// ----------------------------------------------------------------------------
static int test_rfid_sensitivity_gate(uint32_t line_code, double *out_k_gain, double *out_a_gain) {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol_a{}, pol_k{};
    CHECK(bobcat_verify_policy_init(&pol_a, sizeof(pol_a)) == BOBCAT_OK);
    pol_a.fa_bits = 20u;
    pol_a.odds_bits = 10u;
    pol_a.looks = 1u;
    pol_k = pol_a;
    pol_k.fa_bits = 20u;
    pol_k.odds_bits = 0u;

    uint8_t pkt[16] = {
        0x30, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05,
        0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x00, 0x00
    };
    const uint16_t c16 = rfid_crc16_comp_msb(pkt, 112u);
    pkt[14] = static_cast<uint8_t>((c16 >> 8u) & 0xFFu);
    pkt[15] = static_cast<uint8_t>(c16 & 0xFFu);

    uint8_t half[32];
    rfid_encode_half_symbols(line_code, 0u, 0u, pkt, half);

    bobcat_rfid_params_t p16{};
    p16.struct_bytes = sizeof(p16);
    p16.abi_version = BOBCAT_ABI_VERSION;
    p16.profile = BOBCAT_RFID_EPC;
    p16.line.struct_bytes = sizeof(p16.line);
    p16.line.abi_version = BOBCAT_ABI_VERSION;
    p16.line.line_code = line_code;
    p16.line.data_bits = 128u;
    p16.line.m = (line_code == BOBCAT_FM0) ? 1u : 4u;
    p16.line.list = 16u;
    bobcat_rfid_params_t p1 = p16;
    p1.line.list = 1u;

    size_t ws_bytes = 0u;
    CHECK(bobcat_rfid_workspace_bytes(&p16, &ws_bytes) == BOBCAT_OK);
    void *ws_mem = nullptr;
    CHECK(posix_memalign(&ws_mem, 64u, ws_bytes) == 0);

    static constexpr uint32_t kNumPts = 20u;
    double snrs[kNumPts], fer_k1[kNumPts], fer_k16[kNumPts], fer_a1[kNumPts], fer_a16[kNumPts];
    static constexpr uint32_t kTrials = 2000u;
    const double inv_ln2 = 1.44269504088896340736;

    for (uint32_t pt = 0u; pt < kNumPts; ++pt) {
        const double es_n0_db = 2.0 + 0.45 * static_cast<double>(pt); // 2.0 .. 10.55 dB per half-symbol
        snrs[pt] = es_n0_db;
        const double es_n0 = pow(10.0, es_n0_db / 10.0);
        const double sigma2 = 1.0 / (2.0 * es_n0);
        const double sigma = sqrt(sigma2);

        SplitMix64 rng(0xE9C00000ULL + line_code * 77777ULL + pt * 257ULL);
        uint32_t ek1 = 0u, ek16 = 0u, ea1 = 0u, ea16 = 0u;

        for (uint32_t tr = 0u; tr < kTrials; ++tr) {
            int16_t llrs[256], ref24[24];
            for (uint32_t i = 0u; i < 256u; ++i) {
                const double s = bit_get_msb(half, i) ? -1.0 : 1.0;
                const double x = s + sigma * rng.normal();
                llrs[i] = quantize_llr_q8((2.0 * x / sigma2) * inv_ln2);
            }
            for (uint32_t i = 0u; i < 24u; ++i) {
                const double x = 1.0 + sigma * rng.normal();
                ref24[i] = quantize_llr_q8((2.0 * x / sigma2) * inv_ln2);
            }

            uint8_t out14[14];
            bobcat_result_t rep{};
            bobcat_rx_t rx_a = { &pol_a, { llrs, 256u, 16u, 0u }, { ref24, 24u, 16u, 0u } };
            bobcat_rx_t rx_k = { &pol_k, { llrs, 256u, 16u, 0u }, { ref24, 24u, 16u, 0u } };

            if (bobcat_rfid_decode(&ctx, &p1, &rx_k, { ws_mem, ws_bytes }, { out14, 14u }, &rep) != BOBCAT_OK ||
                memcmp(out14, pkt, 14u) != 0) ++ek1;
            if (bobcat_rfid_decode(&ctx, &p16, &rx_k, { ws_mem, ws_bytes }, { out14, 14u }, &rep) != BOBCAT_OK ||
                memcmp(out14, pkt, 14u) != 0) ++ek16;
            if (bobcat_rfid_decode(&ctx, &p1, &rx_a, { ws_mem, ws_bytes }, { out14, 14u }, &rep) != BOBCAT_OK ||
                memcmp(out14, pkt, 14u) != 0) ++ea1;
            if (bobcat_rfid_decode(&ctx, &p16, &rx_a, { ws_mem, ws_bytes }, { out14, 14u }, &rep) != BOBCAT_OK ||
                memcmp(out14, pkt, 14u) != 0) ++ea16;
        }
        fer_k1[pt] = static_cast<double>(ek1) / static_cast<double>(kTrials);
        fer_k16[pt] = static_cast<double>(ek16) / static_cast<double>(kTrials);
        fer_a1[pt] = static_cast<double>(ea1) / static_cast<double>(kTrials);
        fer_a16[pt] = static_cast<double>(ea16) / static_cast<double>(kTrials);
    }

    // Also verify Query detect-only exact oracle parity across 4,096 noisy vectors
    {
        bobcat_rfid_params_t pq{};
        pq.struct_bytes = sizeof(pq);
        pq.abi_version = BOBCAT_ABI_VERSION;
        pq.profile = BOBCAT_RFID_QUERY;
        bobcat_verify_policy_t pol_q = pol_a;

        SplitMix64 qrng(0x52464944515259ULL);
        for (uint32_t tr = 0u; tr < 4096u; ++tr) {
            uint8_t q22[3] = { 0x80u, 0x00u, 0x40u };
            int16_t llrs[22], ref16[16];
            uint8_t hard22[3] = {};
            for (uint32_t i = 0u; i < 22u; ++i) {
                const double s = bit_get_msb(q22, i) ? -1.0 : 1.0;
                llrs[i] = quantize_llr_q8(s * 2.4 + qrng.normal() * 1.8);
                if (llrs[i] < 0) bit_set_msb(hard22, i, 1u);
            }
            for (uint32_t i = 0u; i < 16u; ++i) {
                ref16[i] = quantize_llr_q8(2.4 + qrng.normal() * 1.8);
            }
            bobcat_rx_t rx = { &pol_q, { llrs, 22u, 16u, 0u }, { ref16, 16u, 16u, 0u } };
            uint8_t out3[3] = {};
            bobcat_result_t rep{};
            const bobcat_status_t st = bobcat_rfid_decode(&ctx, &pq, &rx, { ws_mem, ws_bytes }, { out3, 3u }, &rep);
            const bool oracle_crc_cmd = ((hard22[0] >> 4u) == 0x08u) && (rfid_crc5_msb(hard22, 22u) == 0u);
            if (!oracle_crc_cmd) {
                CHECK(st == BOBCAT_ERR_REJECTED_UNVERIFIED);
            } else if (st == BOBCAT_OK) {
                CHECK(out3[0] == (hard22[0]) && out3[1] == (hard22[1]) && out3[2] == (hard22[2] & 0x80u));
            }
        }
    }

    free(ws_mem);
    const double db_k1 = find_fer_crossing_db(snrs, fer_k1, kNumPts, 0.01);
    const double db_k16 = find_fer_crossing_db(snrs, fer_k16, kNumPts, 0.01);
    const double db_a1 = find_fer_crossing_db(snrs, fer_a1, kNumPts, 0.01);
    const double db_a16 = find_fer_crossing_db(snrs, fer_a16, kNumPts, 0.01);
    CHECK(db_k1 > -100.0 && db_k16 > -100.0 && db_a1 > -100.0 && db_a16 > -100.0);
    *out_k_gain = db_k1 - db_k16;
    *out_a_gain = db_a1 - db_a16;
    CHECK(*out_k_gain >= 0.60);
    CHECK(*out_a_gain >= 0.30);
    return 0;
}

} // namespace

int main() {
    if (test_cross_isa_parity() != 0) return 1;

    double adsb_gain = 0.0;
    if (test_adsb_sensitivity_gate(&adsb_gain) != 0) return 1;

    double ble2_k = 0.0, ble2_a = 0.0, ble8_k = 0.0, ble8_a = 0.0;
    if (test_ble_sensitivity_gate(2u, &ble2_k, &ble2_a) != 0) return 1;
    if (test_ble_sensitivity_gate(8u, &ble8_k, &ble8_a) != 0) return 1;

    double fm0_k = 0.0, fm0_a = 0.0, mil_k = 0.0, mil_a = 0.0;
    if (test_rfid_sensitivity_gate(BOBCAT_FM0, &fm0_k, &fm0_a) != 0) return 1;
    if (test_rfid_sensitivity_gate(BOBCAT_MILLER, &mil_k, &mil_a) != 0) return 1;

    printf("PASS: test_wireless_differential (0 cross-ISA mismatches; FER=1e-2 gains: "
           "ADSB=+%.2f dB, BLE_S2=+%.2f/+%.2f dB, BLE_S8=+%.2f/+%.2f dB, FM0=+%.2f/+%.2f dB, Miller=+%.2f/+%.2f dB, Query=0 mismatch)\n",
           adsb_gain, ble2_k, ble2_a, ble8_k, ble8_a, fm0_k, fm0_a, mil_k, mil_a);
    return 0;
}
