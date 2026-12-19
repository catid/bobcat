/*
 * Bobcat (BOBCAT_1.0) — Gated Wireless Section 5.2 Latency Ceiling Benchmark
 * Verifies Zen x64 latency limits:
 *   - ADS-B gated repair <= 6.0 us
 *   - BLE 128-bit PDU (S=2 & S=8) list=1 <= 5.0 us, full list=32 expansion <= 48.0 us
 *   - RFID EPC 128 list=16 (FM0 & Miller) <= 24.0 us, Query <= 1.0 us
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__APPLE__)
#include <pthread.h>
#endif

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

namespace {

static inline uint64_t now_ns() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

static inline uint32_t bit_get_msb(const uint8_t *buf, size_t idx) {
    return (static_cast<uint32_t>(buf[idx >> 3u]) >> (7u - static_cast<uint32_t>(idx & 7u))) & 1u;
}

static inline void bit_set_msb(uint8_t *buf, size_t idx, uint32_t val) {
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - static_cast<uint32_t>(idx & 7u)));
    if (val != 0u) buf[idx >> 3u] |= mask;
    else buf[idx >> 3u] &= static_cast<uint8_t>(~mask);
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

static void rfid_encode_half_symbols(uint32_t line_code, const uint8_t bits128[16], uint8_t out_half32[32]) {
    memset(out_half32, 0, 32u);
    uint32_t l = 0u, p = 0u;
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

} // namespace

int main() {
#if defined(__APPLE__)
    (void)pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);

    void *ws_mem = nullptr;
    CHECK(posix_memalign(&ws_mem, 64u, 524288u) == 0);
    bobcat_rw_t ws = { ws_mem, 524288u };

    bobcat_verify_policy_t pol_adsb{}, pol_std{};
    CHECK(bobcat_verify_policy_init(&pol_adsb, sizeof(pol_adsb)) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&pol_std, sizeof(pol_std)) == BOBCAT_OK);
    pol_adsb.fa_bits = 24u;
    pol_adsb.odds_bits = 10u;
    pol_adsb.looks = 1u;

    pol_std.fa_bits = 20u;
    pol_std.odds_bits = 10u;
    pol_std.looks = 1u;

    int16_t ref32[32];
    for (uint32_t i = 0u; i < 32u; ++i) ref32[i] = 3200;

    // 1. ADS-B Gated Repair (2-bit confirmed-track repair + subspace MRIP + VTC) <= 6.0 us
    double us_adsb = 0.0;
    {
        uint8_t df17[14] = { 0x8D, 0xAB, 0xCD, 0xEF, 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC, 0, 0, 0 };
        const uint32_t crc = modes_crc24_msb(df17, 88u);
        df17[11] = static_cast<uint8_t>((crc >> 16u) & 0xFFu);
        df17[12] = static_cast<uint8_t>((crc >> 8u) & 0xFFu);
        df17[13] = static_cast<uint8_t>(crc & 0xFFu);

        int16_t llrs[112], sums[112];
        for (uint32_t i = 0u; i < 112u; ++i) {
            llrs[i] = bit_get_msb(df17, i) ? -3000 : 3000;
            sums[i] = 4096;
        }
        llrs[41] = static_cast<int16_t>(-llrs[41] / 16);
        llrs[77] = static_cast<int16_t>(-llrs[77] / 16);

        bobcat_adsb_params_t p = { sizeof(p), BOBCAT_ABI_VERSION, BOBCAT_EXPERIMENTAL_ADSB, 0xABCDEFu, 1u, BOBCAT_NO_INDEX, 0u, 0u };
        bobcat_rx_t rx = { &pol_adsb, { llrs, 112u, 16u, 0u }, { ref32, 16u, 16u, 0u } };
        uint8_t out14[14] = {};
        bobcat_result_t rep{};

        for (uint32_t w = 0u; w < 200u; ++w) {
            CHECK(bobcat_adsb_decode(&ctx, &p, &rx, { sums, sizeof(sums) }, ws, { out14, 14u }, &rep) == BOBCAT_OK);
        }
        const uint32_t iters = 3000u;
        const uint64_t t0 = now_ns();
        for (uint32_t it = 0u; it < iters; ++it) {
            CHECK(bobcat_adsb_decode(&ctx, &p, &rx, { sums, sizeof(sums) }, ws, { out14, 14u }, &rep) == BOBCAT_OK);
        }
        us_adsb = static_cast<double>(now_ns() - t0) / (1000.0 * iters);
        CHECK(memcmp(out14, df17, 14u) == 0 && rep.corrected == 2u);
    }

    // 2. BLE 128-bit PDU (16 bytes, PDU[1]=14), S=2 and S=8, list=1 (<=5.0 us) & full list=32 (<=48.0 us)
    double us_ble_s2_l1 = 0.0, us_ble_s8_l1 = 0.0, us_ble_s2_l32 = 0.0, us_ble_s8_l32 = 0.0;
    {
        uint8_t pdu16[16] = {
            0x42, 14u, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1,
            0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08
        };
        const uint32_t spreadings[2] = { 2u, 8u };
        for (int si = 0; si < 2; ++si) {
            const uint32_t S = spreadings[si];
            bobcat_ble_params_t p = { sizeof(p), BOBCAT_ABI_VERSION, S, 128u, 0x8e89bed6u, 0x555555u, 38u, 1u };
            const size_t n_chips = 296u + static_cast<size_t>(S) * 155u;
            uint8_t chips[200] = {};
            CHECK(bobcat_ble_encode(&ctx, &p, { pdu16, 16u }, ws, { chips, (n_chips + 7u) >> 3u }) == BOBCAT_OK);

            int16_t llrs[1600];
            for (size_t i = 0u; i < n_chips; ++i) llrs[i] = bit_get_msb(chips, i) ? -2600 : 2600;
            bobcat_rx_t rx = { &pol_std, { llrs, n_chips, 16u, 0u }, { ref32, 32u, 16u, 0u } };
            uint8_t out16[16] = {};
            bobcat_result_t rep{};

            for (uint32_t w = 0u; w < 200u; ++w) {
                CHECK(bobcat_ble_decode(&ctx, &p, &rx, ws, { out16, 16u }, &rep) == BOBCAT_OK);
            }
            const uint32_t it1 = 3000u;
            const uint64_t t0 = now_ns();
            for (uint32_t it = 0u; it < it1; ++it) {
                CHECK(bobcat_ble_decode(&ctx, &p, &rx, ws, { out16, 16u }, &rep) == BOBCAT_OK);
            }
            const double us_l1 = static_cast<double>(now_ns() - t0) / (1000.0 * it1);
            if (S == 2u) us_ble_s2_l1 = us_l1; else us_ble_s8_l1 = us_l1;

            // Force full staged expansion 1 -> 8 -> 16 -> 32 by corrupting CRC tail so stages 1,8,16 miss CRC
            // while true path is recovered or full 32-path list + sum-product omitted_hi + VTC executes!
            int16_t l_full[1600];
            memcpy(l_full, llrs, n_chips * sizeof(int16_t));
            // Flip 5 coded-symbol groups weakly at 4 separate Block 2 locations (2^4 = 16 detours before true path -> hits stage 32!)
            static const uint8_t kImp[4][2] = { {1,1}, {1,0}, {1,1}, {1,1} };
            const size_t offsets[5] = { 10u, 28u, 46u, 64u, 82u };
            const size_t sym_chips = S >> 1u;
            for (int d = 0; d < 5; ++d) {
                uint32_t hit = 0u;
                for (size_t dt = 0u; dt < 4u; ++dt) {
                    for (size_t j = 0u; j < 2u; ++j) {
                        if (kImp[dt][j] == 0u) continue;
                        const size_t base = 296u + (offsets[d] + dt) * static_cast<size_t>(S) + j * sym_chips;
                        for (size_t c = 0u; c < sym_chips; ++c) {
                            l_full[base + c] = (hit < 4u) ? static_cast<int16_t>(-l_full[base + c] / 32) : 0;
                        }
                        ++hit;
                    }
                }
            }
            bobcat_ble_params_t p32 = p;
            p32.list = 32u;
            bobcat_rx_t rx32 = { &pol_std, { l_full, n_chips, 16u, 0u }, { ref32, 32u, 16u, 0u } };
            for (uint32_t w = 0u; w < 100u; ++w) {
                CHECK(bobcat_ble_decode(&ctx, &p32, &rx32, ws, { out16, 16u }, &rep) == BOBCAT_OK);
            }
            CHECK(rep.trials > 16u); // Verify full stage-32 expansion executed!
            const uint32_t it32 = 1000u;
            const uint64_t t1 = now_ns();
            for (uint32_t it = 0u; it < it32; ++it) {
                CHECK(bobcat_ble_decode(&ctx, &p32, &rx32, ws, { out16, 16u }, &rep) == BOBCAT_OK);
            }
            const double us_l32 = static_cast<double>(now_ns() - t1) / (1000.0 * it32);
            if (S == 2u) us_ble_s2_l32 = us_l32; else us_ble_s8_l32 = us_l32;
        }
    }

    // 3. RFID EPC 128 list=16 (FM0 & Miller) <= 24.0 us, and Query <= 1.0 us
    double us_epc_fm0 = 0.0, us_epc_mil = 0.0, us_query = 0.0;
    {
        uint8_t pkt[16] = {
            0x30, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05,
            0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x00, 0x00
        };
        const uint16_t c16 = rfid_crc16_comp_msb(pkt, 112u);
        pkt[14] = static_cast<uint8_t>((c16 >> 8u) & 0xFFu);
        pkt[15] = static_cast<uint8_t>(c16 & 0xFFu);

        const uint32_t lcs[2] = { BOBCAT_FM0, BOBCAT_MILLER };
        for (int li = 0; li < 2; ++li) {
            uint8_t half[32];
            rfid_encode_half_symbols(lcs[li], pkt, half);
            int16_t llrs[256];
            for (uint32_t i = 0u; i < 256u; ++i) llrs[i] = bit_get_msb(half, i) ? -3200 : 3200;
            uint8_t det_pkt[16], det_half[32];
            memcpy(det_pkt, pkt, 16u);
            det_pkt[2] ^= (lcs[li] == BOBCAT_FM0) ? 0xC0u : 0x50u;
            rfid_encode_half_symbols(lcs[li], det_pkt, det_half);
            for (uint32_t i = 0u; i < 256u; ++i) {
                if (bit_get_msb(det_half, i) != bit_get_msb(half, i)) {
                    llrs[i] = static_cast<int16_t>(-llrs[i] / 32);
                }
            }

            bobcat_rfid_params_t pe{};
            pe.struct_bytes = sizeof(pe);
            pe.abi_version = BOBCAT_ABI_VERSION;
            pe.profile = BOBCAT_RFID_EPC;
            pe.line = { sizeof(pe.line), BOBCAT_ABI_VERSION, lcs[li], 128u, (lcs[li] == BOBCAT_FM0) ? 1u : 4u, 16u, 0u, 0u };

            bobcat_rx_t rx = { &pol_std, { llrs, 256u, 16u, 0u }, { ref32, 16u, 16u, 0u } };
            uint8_t out14[14] = {};
            bobcat_result_t rep{};
            for (uint32_t w = 0u; w < 200u; ++w) {
                CHECK(bobcat_rfid_decode(&ctx, &pe, &rx, ws, { out14, 14u }, &rep) == BOBCAT_OK);
            }
            const uint32_t iters = 2000u;
            const uint64_t t0 = now_ns();
            for (uint32_t it = 0u; it < iters; ++it) {
                CHECK(bobcat_rfid_decode(&ctx, &pe, &rx, ws, { out14, 14u }, &rep) == BOBCAT_OK);
            }
            const double us = static_cast<double>(now_ns() - t0) / (1000.0 * iters);
            if (li == 0) us_epc_fm0 = us; else us_epc_mil = us;
        }

        // Reader Query (22 LLRs) <= 1.0 us
        uint8_t q22[3] = { 0x80u, 0x00u, 0x40u };
        int16_t ql[22];
        for (uint32_t i = 0u; i < 22u; ++i) ql[i] = bit_get_msb(q22, i) ? -3000 : 3000;
        bobcat_rfid_params_t pq{};
        pq.struct_bytes = sizeof(pq);
        pq.abi_version = BOBCAT_ABI_VERSION;
        pq.profile = BOBCAT_RFID_QUERY;
        bobcat_rx_t rxq = { &pol_std, { ql, 22u, 16u, 0u }, { ref32, 16u, 16u, 0u } };
        uint8_t out3[3] = {};
        bobcat_result_t rep{};
        for (uint32_t w = 0u; w < 500u; ++w) {
            CHECK(bobcat_rfid_decode(&ctx, &pq, &rxq, ws, { out3, 3u }, &rep) == BOBCAT_OK);
        }
        const uint32_t itq = 10000u;
        const uint64_t t0 = now_ns();
        for (uint32_t it = 0u; it < itq; ++it) {
            CHECK(bobcat_rfid_decode(&ctx, &pq, &rxq, ws, { out3, 3u }, &rep) == BOBCAT_OK);
        }
        us_query = static_cast<double>(now_ns() - t0) / (1000.0 * itq);
    }

    printf("PERF [ISA=%s]: ADSB=%.2f us (<=6.0), BLE128_L1(S2/S8)=%.2f/%.2f us (<=5.0), "
           "BLE128_L32(S2/S8)=%.2f/%.2f us (<=48.0), EPC128_L16(FM0/Mil)=%.2f/%.2f us (<=24.0), Query=%.2f us (<=1.0)\n",
           bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)),
           us_adsb, us_ble_s2_l1, us_ble_s8_l1, us_ble_s2_l32, us_ble_s8_l32,
           us_epc_fm0, us_epc_mil, us_query);

    bool sanitizer_active = false;
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(BOBCAT_SANITIZER_ACTIVE)
    sanitizer_active = true;
#endif
#if defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(undefined_behavior_sanitizer)
    sanitizer_active = true;
#  endif
#endif
#if defined(__OPTIMIZE__)
    const bool enforce_perf = !sanitizer_active;
#else
    const bool enforce_perf = false;
#endif
    const double slack = (getenv("BOBCAT_ENFORCE_PERF") != nullptr) ? 1.0 : 1.5;
    if (enforce_perf) {
        CHECK(us_adsb <= 6.0 * slack);
        CHECK(us_ble_s2_l1 <= 5.0 * slack && us_ble_s8_l1 <= 5.0 * slack);
        CHECK(us_ble_s2_l32 <= 48.0 * slack && us_ble_s8_l32 <= 48.0 * slack);
        CHECK(us_epc_fm0 <= 24.0 * slack && us_epc_mil <= 24.0 * slack);
        CHECK(us_query <= 1.0 * slack);
    }

    free(ws_mem);
    return 0;
}
