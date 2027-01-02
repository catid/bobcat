/*
 * Bobcat (BOBCAT_2.0) — Gated Wireless Normative KATs, VTC PROT_READ & Thread Stress
 * Covers ADS-B (exports 44-45), BLE Coded PHY (46-48), and RFID Gen2 (49-50).
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "wireless/kernels.hpp"

#include <initializer_list>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

namespace {

struct Sha256 {
    uint32_t s[8];
    uint8_t buf[64];
    uint64_t bytes;

    static inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); }

    void init() {
        s[0] = 0x6a09e667u; s[1] = 0xbb67ae85u; s[2] = 0x3c6ef372u; s[3] = 0xa54ff53au;
        s[4] = 0x510e527fu; s[5] = 0x9b05688cu; s[6] = 0x1f83d9abu; s[7] = 0x5be0cd19u;
        bytes = 0u;
    }

    void block(const uint8_t b[64]) {
        static constexpr uint32_t K[64] = {
            0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
            0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
            0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
            0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
            0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
            0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
            0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
            0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (uint32_t(b[4*i]) << 24) | (uint32_t(b[4*i+1]) << 16) | (uint32_t(b[4*i+2]) << 8) | b[4*i+3];
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i-15], 7) ^ rotr(w[i-15], 18) ^ (w[i-15] >> 3);
            const uint32_t s1 = rotr(w[i-2], 17) ^ rotr(w[i-2], 19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=s[0], bb=s[1], c=s[2], d=s[3], e=s[4], f=s[5], g=s[6], h=s[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = h + S1 + ch + K[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & bb) ^ (a & c) ^ (bb & c);
            const uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1; d = c; c = bb; bb = a; a = t1 + t2;
        }
        s[0]+=a; s[1]+=bb; s[2]+=c; s[3]+=d; s[4]+=e; s[5]+=f; s[6]+=g; s[7]+=h;
    }

    void update(const uint8_t *data, size_t len) {
        size_t idx = static_cast<size_t>(bytes & 63u);
        bytes += len;
        size_t pos = 0u;
        if (idx != 0u && idx + len >= 64u) {
            memcpy(buf + idx, data, 64u - idx);
            block(buf);
            pos = 64u - idx;
            idx = 0u;
        }
        while (pos + 64u <= len) {
            block(data + pos);
            pos += 64u;
        }
        if (pos < len) {
            memcpy(buf + idx, data + pos, len - pos);
        }
    }

    uint64_t final_prefix64() {
        const uint64_t total_bits = bytes * 8ULL;
        uint8_t pad = 0x80u;
        update(&pad, 1u);
        uint8_t z = 0u;
        while ((bytes & 63u) != 56u) update(&z, 1u);
        uint8_t len_be[8];
        for (int i = 0; i < 8; ++i) len_be[7 - i] = static_cast<uint8_t>((total_bits >> (8 * i)) & 0xFFu);
        update(len_be, 8u);
        return (static_cast<uint64_t>(s[0]) << 32u) | static_cast<uint64_t>(s[1]);
    }
};

static uint64_t sha256_hi64(const uint8_t *data, size_t bytes) {
    Sha256 h;
    h.init();
    h.update(data, bytes);
    return h.final_prefix64();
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

static void make_adsb_frame(uint8_t df_byte, uint32_t icao24, const uint8_t me7[7], uint8_t out14[14]) {
    out14[0] = df_byte;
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

struct ReadOnlyPage {
    void *ptr;
    size_t page_sz;
    int init() {
        const long ps = sysconf(_SC_PAGESIZE);
        if (ps <= 0) return -1;
        page_sz = static_cast<size_t>(ps);
        ptr = mmap(nullptr, page_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (ptr == MAP_FAILED) return -1;
        memset(ptr, 0xA5, page_sz);
        if (mprotect(ptr, page_sz, PROT_READ) != 0) return -1;
        return 0;
    }
    void destroy() {
        if (ptr != nullptr && ptr != MAP_FAILED) {
            munmap(ptr, page_sz);
            ptr = nullptr;
        }
    }
};

static int test_kernel_boundaries() {
    const auto *kernels = bobcat::wireless::resolve_wireless_kernels(bobcat_sd_detected_isa());
    const auto &scalar = bobcat::wireless::kWirelessTableScalar;
    static constexpr int16_t limits[] = {INT16_MIN, 2047, 2048, 2049, 6143, 6144, 6145, INT16_MAX};
    int16_t sums[112];
    for (size_t i = 0; i < 112; ++i) sums[i] = limits[i % 8];
    for (uint32_t start = 0; start <= 96; ++start) {
        CHECK(kernels->adsb_count_valid_sums(sums, start, 13) ==
              scalar.adsb_count_valid_sums(sums, start, 13));
    }

    // Exercise every sign pattern plus a scalar tail at the full int16 limits.
    int16_t chips[19 * 4];
    for (size_t i = 0; i < 19; ++i) {
        for (size_t j = 0; j < 4; ++j) {
            chips[4 * i + j] = (i & (1u << j)) ? INT16_MIN : INT16_MAX;
        }
    }
    int32_t actual[19]{}, expected[19]{};
    scalar.ble_demap_p4_q8(chips, 19, expected);
    kernels->ble_demap_p4_q8(chips, 19, actual);
    CHECK(memcmp(expected, actual, sizeof(actual)) == 0);
    return 0;
}

static int test_adsb_suite(ReadOnlyPage &ro) {
    bobcat_context_t ctx_no_opt{}, ctx_opt{};
    CHECK(bobcat_context_init(&ctx_no_opt, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_context_init(&ctx_opt, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);

    bobcat_adsb_params_t p{};
    p.flags = BOBCAT_EXPERIMENTAL_ADSB;
    p.known_address = BOBCAT_NO_INDEX;
    p.track_confirmed = 0u;
    p.burst_start = BOBCAT_NO_INDEX;
    p.burst_bits = 0u;

    size_t ws_bytes = 0u;
    CHECK(bobcat_adsb_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
    CHECK(ws_bytes == 262144u);

    // Parameter validation checks
    {
        bobcat_adsb_params_t bad = p;
        bad.flags = 0u;
        bad.burst_start = 0u;
        bad.burst_bits = 0u;
        CHECK(bobcat_adsb_workspace_bytes(&bad, &ws_bytes) == BOBCAT_ERR_UNSUPPORTED_PROFILE);
        bad = p; bad.burst_start = 0u; // burst_bits==0 requires BOBCAT_NO_INDEX
        CHECK(bobcat_adsb_workspace_bytes(&bad, &ws_bytes) == BOBCAT_ERR_INVALID_ARG);
        bad = p; bad.burst_start = 100u; bad.burst_bits = 16u; // 116 > 112
        CHECK(bobcat_adsb_workspace_bytes(&bad, &ws_bytes) == BOBCAT_ERR_INVALID_ARG);
        bad = p; bad.burst_start = 10u; bad.burst_bits = 17u; // > 16
        CHECK(bobcat_adsb_workspace_bytes(&bad, &ws_bytes) == BOBCAT_ERR_INVALID_ARG);
        bad = p; bad.track_confirmed = 1u; bad.known_address = BOBCAT_NO_INDEX;
        CHECK(bobcat_adsb_workspace_bytes(&bad, &ws_bytes) == BOBCAT_ERR_INVALID_ARG);
    }

    void *ws_mem = nullptr;
    CHECK(posix_memalign(&ws_mem, 64u, ws_bytes) == 0);
    bobcat_rw_t ws = { ws_mem, ws_bytes };

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 10u;
    pol.looks = 1u;

    static const uint8_t kMeDf17[7] = { 0x58, 0xC3, 0x82, 0xD6, 0x90, 0xC8, 0xAC };
    uint8_t df17[14];
    make_adsb_frame(0x8Du, 0xABCDEFu, kMeDf17, df17);

    int16_t llrs[112], sums[112], ref16[16];
    for (uint32_t i = 0u; i < 112u; ++i) {
        llrs[i] = bit_get_msb(df17, i) ? -3200 : 3200;
        sums[i] = 4096;
    }
    for (uint32_t i = 0u; i < 16u; ++i) ref16[i] = 3200;
    bobcat_rx_t rx = { &pol, { llrs, 112u, 16u }, { ref16, 16u, 16u } };
    bobcat_ro_t sums_span = { sums, sizeof(sums) };

    // 1. Experimental opt-in required on BOTH ctx and p (PROT_READ output non-mutation!)
    auto *ro_frame = static_cast<uint8_t *>(ro.ptr);
    auto *ro_rep = reinterpret_cast<bobcat_soft_result_t *>(static_cast<uint8_t *>(ro.ptr) + 128u);
    CHECK(bobcat_adsb_decode(&ctx_no_opt, &p, &rx, sums_span, ws, { ro_frame, 14u }, ro_rep) ==
          BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED);
    bobcat_adsb_params_t p_no_opt = p;
    p_no_opt.flags = 0u;
    CHECK(bobcat_adsb_decode(&ctx_opt, &p_no_opt, &rx, sums_span, ws, { ro_frame, 14u }, ro_rep) ==
          BOBCAT_ERR_EXPERIMENTAL_OPT_IN_REQUIRED);

    // 2. Policy calibration enforcement (fa_bits >= 24, odds_bits >= 10)
    {
        bobcat_verify_policy_t low_pol = pol;
        low_pol.fa_bits = 23u;
        bobcat_rx_t rx_low = rx;
        rx_low.policy = &low_pol;
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx_low, sums_span, ws, { ro_frame, 14u }, ro_rep) ==
              BOBCAT_ERR_CALIBRATION);
        low_pol = pol;
        low_pol.odds_bits = 9u;
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx_low, sums_span, ws, { ro_frame, 14u }, ro_rep) ==
              BOBCAT_ERR_CALIBRATION);
    }

    // 3. Clean DF17 and DF18 (CF=0) decode
    uint8_t out14[14] = {};
    bobcat_soft_result_t rep{};
    CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx, sums_span, ws, { out14, 14u }, &rep) == BOBCAT_OK);
    CHECK(memcmp(out14, df17, 14u) == 0);
    CHECK(rep.verify.accepted == 1u);
    CHECK((rep.verify.flags & BOBCAT_V_EXPERIMENTAL) != 0u);
    CHECK(rep.corrected == 0u);
    CHECK(rep.kind == BOBCAT_ORIGINAL_VALID);

    // A weak error in the parity field must be corrected to the
    // regenerated DF17 checksum before any message can be delivered.
    for (unsigned i : {88u, 96u, 111u}) {
        const int16_t saved = llrs[i];
        llrs[i] = saved < 0 ? 3 : -3;
        uint8_t corrected[14]{};
        bobcat_soft_result_t result{};
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx, sums_span, ws,
                                 {corrected, sizeof(corrected)}, &result) == BOBCAT_OK);
        CHECK(result.verify.accepted && memcmp(corrected, df17, sizeof(df17)) == 0);
        llrs[i] = saved;
    }

    {
        static const uint8_t kMeDf18[7] = { 0x99, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB };
        uint8_t df18[14];
        make_adsb_frame(0x90u, 0x123456u, kMeDf18, df18); // DF=18, CF=0
        int16_t l18[112];
        for (uint32_t i = 0u; i < 112u; ++i) l18[i] = bit_get_msb(df18, i) ? -3200 : 3200;
        bobcat_rx_t rx18 = { &pol, { l18, 112u, 16u }, { ref16, 16u, 16u } };
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx18, sums_span, ws, { out14, 14u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(out14, df18, 14u) == 0);

        // DF=18, CF=1 (0x91) must be rejected on PROT_READ!
        uint8_t df18_cf1[14];
        make_adsb_frame(0x91u, 0x123456u, kMeDf18, df18_cf1);
        for (uint32_t i = 0u; i < 112u; ++i) l18[i] = bit_get_msb(df18_cf1, i) ? -3200 : 3200;
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx18, sums_span, ws, { ro_frame, 14u }, ro_rep) ==
              BOBCAT_ERR_REJECTED_UNVERIFIED);
    }

    // 4. 1-bit weak-column repair succeeds WITHOUT track_confirmed
    {
        int16_t l1[112];
        memcpy(l1, llrs, sizeof(llrs));
        l1[53] = bit_get_msb(df17, 53) ? 180 : -180; // Weak flipped LLR
        bobcat_rx_t rx1 = { &pol, { l1, 112u, 16u }, { ref16, 16u, 16u } };
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx1, sums_span, ws, { out14, 14u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(out14, df17, 14u) == 0);
        CHECK(rep.corrected == 1u);
    }

    // 5. 2-bit and 3-bit weak-column repair: REJECTED without track, ACCEPTED with matching confirmed track
    {
        int16_t l3[112];
        memcpy(l3, llrs, sizeof(llrs));
        l3[41] = bit_get_msb(df17, 41) ? 150 : -150;
        l3[67] = bit_get_msb(df17, 67) ? 170 : -170;
        bobcat_rx_t rx2 = { &pol, { l3, 112u, 16u }, { ref16, 16u, 16u } };

        // Rejected without track on PROT_READ!
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx2, sums_span, ws, { ro_frame, 14u }, ro_rep) ==
              BOBCAT_ERR_REJECTED_UNVERIFIED);

        // Rejected with wrong track address on PROT_READ!
        bobcat_adsb_params_t p_wrong_trk = p;
        p_wrong_trk.track_confirmed = 1u;
        p_wrong_trk.known_address = 0xABCDEEu;
        CHECK(bobcat_adsb_decode(&ctx_opt, &p_wrong_trk, &rx2, sums_span, ws, { ro_frame, 14u }, ro_rep) ==
              BOBCAT_ERR_REJECTED_UNVERIFIED);

        // Accepted with matching track!
        bobcat_adsb_params_t p_trk = p;
        p_trk.track_confirmed = 1u;
        p_trk.known_address = 0xABCDEFu;
        CHECK(bobcat_adsb_decode(&ctx_opt, &p_trk, &rx2, sums_span, ws, { out14, 14u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(out14, df17, 14u) == 0);
        CHECK(rep.corrected == 2u);

        // 3-bit weak-column repair with confirmed track!
        l3[92] = bit_get_msb(df17, 92) ? 160 : -160;
        CHECK(bobcat_adsb_decode(&ctx_opt, &p_trk, &rx2, sums_span, ws, { out14, 14u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(out14, df17, 14u) == 0);
        CHECK(rep.corrected == 3u);
    }

    // 6. Declared 12-bit contiguous burst erasure recovery [40..51]
    {
        int16_t lb[112], sb[112];
        memcpy(lb, llrs, sizeof(llrs));
        memcpy(sb, sums, sizeof(sums));
        for (uint32_t i = 40u; i < 52u; ++i) {
            lb[i] = bit_get_msb(df17, i) ? 4000 : -4000; // Completely inverted inside burst
            sb[i] = 9000; // Saturated collision energy inside burst (excluded from 96 non-burst check!)
        }
        bobcat_adsb_params_t pb = p;
        pb.track_confirmed = 1u;
        pb.known_address = 0xABCDEFu;
        pb.burst_start = 40u;
        pb.burst_bits = 12u;
        bobcat_rx_t rxb = { &pol, { lb, 112u, 16u }, { ref16, 16u, 16u } };
        CHECK(bobcat_adsb_decode(&ctx_opt, &pb, &rxb, { sb, sizeof(sb) }, ws, { out14, 14u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(out14, df17, 14u) == 0);
        CHECK(rep.kind == BOBCAT_ERASURE_RECOVERED);
        CHECK((rep.verify.flags & BOBCAT_V_ERASURE) != 0u);
    }

    // 7. Sums (< 96 valid) and Reference (< 16 samples) rejection on PROT_READ!
    {
        int16_t bad_sums[112];
        for (uint32_t i = 0u; i < 112u; ++i) bad_sums[i] = (i < 95u) ? 4096 : 1500;
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx, { bad_sums, sizeof(bad_sums) }, ws, { ro_frame, 14u }, ro_rep) ==
              BOBCAT_ERR_REJECTED_UNVERIFIED);

        bobcat_rx_t rx_short_ref = { &pol, { llrs, 112u, 16u }, { ref16, 15u, 16u } };
        CHECK(bobcat_adsb_decode(&ctx_opt, &p, &rx_short_ref, sums_span, ws, { ro_frame, 14u }, ro_rep) ==
              BOBCAT_ERR_REJECTED_UNVERIFIED);
    }

    free(ws_mem);
    return 0;
}

static int test_ble_suite(ReadOnlyPage &ro) {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 12u;
    pol.looks = 1u;

    // Section 3.8 Normative KAT:
    // channel=38, crc_init=0x555555, access_address=0x8e89bed6,
    // PDU = 42 09 a6 a5 a4 a3 a2 c1 01 02 03 (11 bytes = 88 bits)
    static const uint8_t kKatPdu[11] = {
        0x42, 0x09, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 0x01, 0x02, 0x03
    };

    const uint32_t spreadings[2] = { 2u, 8u };
    const size_t exp_chips[2] = { 526u, 1216u };
    const uint64_t exp_sha[2] = { 0x75167b6249ed4674ULL, 0x5b29239314e3089aULL };

    auto *ro_pdu = static_cast<uint8_t *>(ro.ptr);
    auto *ro_rep = reinterpret_cast<bobcat_soft_result_t *>(static_cast<uint8_t *>(ro.ptr) + 512u);

    for (int si = 0; si < 2; ++si) {
        bobcat_ble_params_t p{};
        p.spreading = spreadings[si];
        p.pdu_bits = 88u;
        p.access_address = 0x8e89bed6u;
        p.crc_init = 0x555555u;
        p.channel = 38u;
        p.list = 32u;

        size_t ws_bytes = 0u;
        CHECK(bobcat_ble_workspace_bytes(&p, &ws_bytes) == BOBCAT_OK);
        void *ws_mem = nullptr;
        CHECK(posix_memalign(&ws_mem, 64u, ws_bytes) == 0);
        bobcat_rw_t ws = { ws_mem, ws_bytes };

        const size_t chip_bytes = (exp_chips[si] + 7u) >> 3u;
        uint8_t chips[256] = {};
        CHECK(bobcat_ble_encode(&ctx, &p, { kKatPdu, 11u }, ws, { chips, chip_bytes }) == BOBCAT_OK);
        CHECK(sha256_hi64(chips, chip_bytes) == exp_sha[si]);

        // Clean decode round-trip
        int16_t llrs[1500], ref32[32];
        for (size_t i = 0u; i < exp_chips[si]; ++i) {
            llrs[i] = bit_get_msb(chips, i) ? -1800 : 1800;
        }
        for (uint32_t i = 0u; i < 32u; ++i) ref32[i] = 2400;
        bobcat_rx_t rx = { &pol, { llrs, exp_chips[si], 16u }, { ref32, 32u, 16u } };

        uint8_t dec_pdu[16] = {};
        bobcat_soft_result_t rep{};
        CHECK(bobcat_ble_decode(&ctx, &p, &rx, ws, { dec_pdu, 11u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(dec_pdu, kKatPdu, 11u) == 0);
        CHECK(rep.verify.accepted == 1u);

        // Multi-chip Block 2 localized error: forces list=1 ML path off true trajectory,
        // while staged list=32 recovers exact PDU!
        {
            int16_t noisy[1500];
            memcpy(noisy, llrs, exp_chips[si] * sizeof(int16_t));
            // Apply exact K=4 (0x0f, 0x0d) 1-bit detour impulse (1,1),(1,0),(1,1),(1,1) at Block-2 step 20:
            // invert 4 of the 7 active coded symbols slightly and zero 3, so list=1 picks the 1-bit detour (fails CRC-24)
            // while list=32 pops #2 and recovers the exact PDU on BOTH S=2 and S=8!
            static const uint8_t kImpulse7[4][2] = { {1,1}, {1,0}, {1,1}, {1,1} };
            const size_t sym_chips = p.spreading >> 1u; // 1 chip for S=2, 4 chips for S=8
            uint32_t hit = 0u;
            for (size_t dt = 0u; dt < 4u; ++dt) {
                for (size_t j = 0u; j < 2u; ++j) {
                    if (kImpulse7[dt][j] == 0u) continue;
                    const size_t base = 296u + (20u + dt) * p.spreading + j * sym_chips;
                    for (size_t c = 0u; c < sym_chips; ++c) {
                        noisy[base + c] = (hit < 4u) ? static_cast<int16_t>(-noisy[base + c] / 8) : 0;
                    }
                    ++hit;
                }
            }
            bobcat_rx_t rx_n = { &pol, { noisy, exp_chips[si], 16u }, { ref32, 32u, 16u } };

            bobcat_ble_params_t p1 = p;
            p1.list = 1u;
            CHECK(bobcat_ble_decode(&ctx, &p1, &rx_n, ws, { ro_pdu, 11u }, ro_rep) ==
                  BOBCAT_ERR_REJECTED_UNVERIFIED);

            memset(dec_pdu, 0, sizeof(dec_pdu));
            CHECK(bobcat_ble_decode(&ctx, &p, &rx_n, ws, { dec_pdu, 11u }, &rep) == BOBCAT_OK);
            CHECK(memcmp(dec_pdu, kKatPdu, 11u) == 0);
            CHECK(rep.kind == BOBCAT_SOFT_LIST_CONFIRMED);
        }

        // Wrong Access Address rejection on PROT_READ!
        {
            bobcat_ble_params_t p_bad_aa = p;
            p_bad_aa.access_address = 0x8e89bed7u;
            CHECK(bobcat_ble_decode(&ctx, &p_bad_aa, &rx, ws, { ro_pdu, 11u }, ro_rep) ==
                  BOBCAT_ERR_REJECTED_UNVERIFIED);
        }

        // Invalid PDU[1] length-field & reserved Adv PDU type syntax rejection in encode AND decode on PROT_READ!
        {
            uint8_t bad_len_pdu[11];
            memcpy(bad_len_pdu, kKatPdu, 11u);
            bad_len_pdu[1] = 0x08u; // != 11 - 2
            uint8_t bad_chips[256] = {};
            CHECK(bobcat_ble_encode(&ctx, &p, { bad_len_pdu, 11u }, ws, { bad_chips, chip_bytes }) ==
                  BOBCAT_ERR_INVALID_ARG);

            // Synthesize valid CRC-24 + whitened + K=4 Coded PHY chips directly for bad_len_pdu to test decoder PROT_READ syntax gate
            auto rev8 = [](uint8_t x) noexcept -> uint8_t {
                x = static_cast<uint8_t>(((x & 0xF0u) >> 4u) | ((x & 0x0Fu) << 4u));
                x = static_cast<uint8_t>(((x & 0xCCu) >> 2u) | ((x & 0x33u) << 2u));
                return static_cast<uint8_t>(((x & 0xAAu) >> 1u) | ((x & 0x55u) << 1u));
            };
            uint8_t chron[14] = {};
            for (size_t bi = 0u; bi < 11u; ++bi) chron[bi] = rev8(bad_len_pdu[bi]);
            uint32_t reg = p.crc_init & 0xFFFFFFu;
            for (size_t i = 0u; i < 88u; ++i) {
                const uint32_t b = (chron[i >> 3u] >> (7u - (i & 7u))) & 1u;
                const uint32_t fb = ((reg >> 23u) & 1u) ^ b;
                reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb ? 0x00065Bu : 0u);
            }
            chron[11] = static_cast<uint8_t>((reg >> 16u) & 0xFFu);
            chron[12] = static_cast<uint8_t>((reg >> 8u) & 0xFFu);
            chron[13] = static_cast<uint8_t>(reg & 0xFFu);
            uint32_t lfsr = (1u << 6u) | (p.channel & 0x3Fu);
            for (size_t i = 0u; i < 112u; ++i) {
                const uint32_t wb = (lfsr >> 6u) & 1u;
                chron[i >> 3u] ^= static_cast<uint8_t>(wb << (7u - (i & 7u)));
                lfsr = ((lfsr << 1u) & 0x7Fu) ^ (wb ? 0x11u : 0u);
            }
            auto set_chip = [&](size_t idx, uint32_t val) noexcept {
                const uint8_t m = static_cast<uint8_t>(1u << (7u - (idx & 7u)));
                if (val) bad_chips[idx >> 3u] |= m; else bad_chips[idx >> 3u] &= static_cast<uint8_t>(~m);
            };
            auto emit_k4 = [&](uint32_t &st_k, uint32_t b, uint32_t S, size_t &pos) noexcept {
                const uint32_t reg4 = ((st_k << 1u) | (b & 1u)) & 0x0Fu;
                const uint32_t y0 = static_cast<uint32_t>(__builtin_parity(reg4 & 0x0Fu)) & 1u;
                const uint32_t y1 = static_cast<uint32_t>(__builtin_parity(reg4 & 0x0Du)) & 1u;
                st_k = (reg4 >> 1u) & 0x07u;
                if (S == 2u) {
                    set_chip(pos++, y0); set_chip(pos++, y1);
                } else {
                    const uint32_t syms[2] = { y0, y1 }; for (int s_i = 0; s_i < 2; ++s_i) { const uint32_t sym = syms[s_i];
                        const uint32_t pat = sym ? 0x0Cu : 0x03u;
                        for (uint32_t c = 0u; c < 4u; ++c) set_chip(pos++, (pat >> (3u - c)) & 1u);
                    }
                }
            };
            size_t cpos = 0u;
            uint32_t kst = 0u;
            for (uint32_t step = 0u; step < 37u; ++step) {
                const uint32_t b = (step < 32u) ? ((p.access_address >> step) & 1u)
                                                : ((step == 32u && p.spreading == 2u) ? 1u : 0u);
                emit_k4(kst, b, 8u, cpos);
            }
            kst = 0u;
            for (size_t step = 0u; step < 115u; ++step) {
                const uint32_t b = (step < 112u) ? ((chron[step >> 3u] >> (7u - (step & 7u))) & 1u) : 0u;
                emit_k4(kst, b, p.spreading, cpos);
            }
            int16_t bad_llrs[1500];
            for (size_t i = 0u; i < exp_chips[si]; ++i) {
                bad_llrs[i] = bit_get_msb(bad_chips, i) ? -1800 : 1800;
            }
            bobcat_rx_t rx_bad = { &pol, { bad_llrs, exp_chips[si], 16u }, { ref32, 32u, 16u } };
            CHECK(bobcat_ble_decode(&ctx, &p, &rx_bad, ws, { ro_pdu, 11u }, ro_rep) ==
                  BOBCAT_ERR_REJECTED_UNVERIFIED);
        }

        free(ws_mem);
    }

    // Max-length BLE PDU (2056 bits = 257 bytes, PDU[1] = 255) round-trip
    {
        bobcat_ble_params_t pm{};
        pm.spreading = 2u;
        pm.pdu_bits = 2056u;
        pm.access_address = 0x8e89bed6u;
        pm.crc_init = 0x555555u;
        pm.channel = 37u;
        pm.list = 8u;

        size_t ws_bytes = 0u;
        CHECK(bobcat_ble_workspace_bytes(&pm, &ws_bytes) == BOBCAT_OK);
        void *ws_mem = nullptr;
        CHECK(posix_memalign(&ws_mem, 64u, ws_bytes) == 0);

        uint8_t pdu_in[257], pdu_out[257] = {};
        pdu_in[0] = 0x00u;
        pdu_in[1] = 255u;
        for (uint32_t i = 2u; i < 257u; ++i) pdu_in[i] = static_cast<uint8_t>(i * 37u + 11u);

        const size_t n_chips = 296u + 2u * (2056u + 27u); // 4462
        uint8_t chips[600] = {};
        CHECK(bobcat_ble_encode(&ctx, &pm, { pdu_in, 257u }, { ws_mem, ws_bytes }, { chips, (n_chips + 7u) >> 3u }) == BOBCAT_OK);

        int16_t *llrs = static_cast<int16_t *>(malloc(n_chips * sizeof(int16_t)));
        CHECK(llrs != nullptr);
        for (size_t i = 0u; i < n_chips; ++i) llrs[i] = bit_get_msb(chips, i) ? -1600 : 1600;
        int16_t ref32[32];
        for (uint32_t i = 0u; i < 32u; ++i) ref32[i] = 2400;
        bobcat_rx_t rx = { &pol, { llrs, n_chips, 16u }, { ref32, 32u, 16u } };
        bobcat_soft_result_t rep{};
        CHECK(bobcat_ble_decode(&ctx, &pm, &rx, { ws_mem, ws_bytes }, { pdu_out, 257u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(pdu_in, pdu_out, 257u) == 0);

        free(llrs);
        free(ws_mem);
    }
    return 0;
}

static int test_rfid_suite(ReadOnlyPage &ro) {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.fa_bits = 20u;
    pol.odds_bits = 10u;
    pol.looks = 1u;

    auto *ro_out = static_cast<uint8_t *>(ro.ptr);
    auto *ro_rep = reinterpret_cast<bobcat_soft_result_t *>(static_cast<uint8_t *>(ro.ptr) + 128u);

    // 1. Reader Query KAT: 17-bit 800000 -> 22-bit 800040
    {
        bobcat_rfid_params_t pq{};
        pq.profile = BOBCAT_RFID_QUERY;

        size_t ws_bytes = 0u;
        CHECK(bobcat_rfid_workspace_bytes(&pq, &ws_bytes) == BOBCAT_OK);
        CHECK(ws_bytes == 16384u);
        void *ws_mem = nullptr;
        CHECK(posix_memalign(&ws_mem, 64u, ws_bytes) == 0);
        bobcat_rw_t ws = { ws_mem, ws_bytes };

        uint8_t q22[3] = { 0x80u, 0x00u, 0x00u };
        const uint32_t crc5 = rfid_crc5_msb(q22, 17u);
        for (uint32_t k = 0u; k < 5u; ++k) {
            bit_set_msb(q22, 17u + k, (crc5 >> (4u - k)) & 1u);
        }
        CHECK(q22[0] == 0x80u && q22[1] == 0x00u && q22[2] == 0x40u);
        CHECK(rfid_crc5_msb(q22, 22u) == 0u);

        int16_t llrs[22], ref16[16];
        for (uint32_t i = 0u; i < 22u; ++i) llrs[i] = bit_get_msb(q22, i) ? -3200 : 3200;
        for (uint32_t i = 0u; i < 16u; ++i) ref16[i] = 3200;
        bobcat_rx_t rx = { &pol, { llrs, 22u, 16u }, { ref16, 16u, 16u } };

        uint8_t out3[3] = { 0xFF, 0xFF, 0xFF };
        bobcat_soft_result_t rep{};
        CHECK(bobcat_rfid_decode(&ctx, &pq, &rx, ws, { out3, 3u }, &rep) == BOBCAT_OK);
        CHECK(out3[0] == 0x80u && out3[1] == 0x00u && out3[2] == 0x00u);

        // Exercise a set final payload bit next to the five regenerated bits.
        {
            uint8_t data[3] = {0x80, 0x01, 0x80};
            uint8_t word[3] = {data[0], data[1], data[2]};
            const uint32_t parity = rfid_crc5_msb(data, 17u);
            word[2] |= static_cast<uint8_t>(parity << 2u);
            int16_t observed[22];
            for (unsigned i = 0; i < 22u; ++i)
                observed[i] = bit_get_msb(word, i) ? -3200 : 3200;
            bobcat_rx_t query{&pol, {observed, 22u, 16u}, {ref16, 16u, 16u}};
            CHECK(bobcat_rfid_decode(&ctx, &pq, &query, ws, {out3, 3u}, &rep) == BOBCAT_OK);
            CHECK(rep.verify.accepted && memcmp(out3, data, 3u) == 0);
        }

        // Detect-only: every single-bit flip (0..21) must be REJECTED on PROT_READ!
        for (uint32_t flip = 0u; flip < 22u; ++flip) {
            int16_t bad_l[22];
            memcpy(bad_l, llrs, sizeof(llrs));
            bad_l[flip] = static_cast<int16_t>(-bad_l[flip]);
            bobcat_rx_t rx_bad = { &pol, { bad_l, 22u, 16u }, { ref16, 16u, 16u } };
            CHECK(bobcat_rfid_decode(&ctx, &pq, &rx_bad, ws, { ro_out, 3u }, ro_rep) ==
                  BOBCAT_ERR_REJECTED_UNVERIFIED);
        }

        // Valid CRC-5 on wrong command prefix (0000 != 1000) must be REJECTED on PROT_READ!
        {
            uint8_t bad_cmd[3] = { 0x00u, 0x00u, 0x00u };
            const uint32_t c5 = rfid_crc5_msb(bad_cmd, 17u);
            for (uint32_t k = 0u; k < 5u; ++k) bit_set_msb(bad_cmd, 17u + k, (c5 >> (4u - k)) & 1u);
            int16_t bad_l[22];
            for (uint32_t i = 0u; i < 22u; ++i) bad_l[i] = bit_get_msb(bad_cmd, i) ? -3200 : 3200;
            bobcat_rx_t rx_bad = { &pol, { bad_l, 22u, 16u }, { ref16, 16u, 16u } };
            CHECK(bobcat_rfid_decode(&ctx, &pq, &rx_bad, ws, { ro_out, 3u }, ro_rep) ==
                  BOBCAT_ERR_REJECTED_UNVERIFIED);
        }
        free(ws_mem);
    }

    // 2. Tag 128-bit EPC KAT: PC=3000 + 00..0b -> CRC ff27, FM0 & Miller SHA-256 + list-16 recovery
    {
        uint8_t pkt16[16] = {
            0x30, 0x00,
            0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
            0x00, 0x00
        };
        const uint16_t crc16 = rfid_crc16_comp_msb(pkt16, 112u);
        CHECK(crc16 == 0xFF27u);
        pkt16[14] = static_cast<uint8_t>((crc16 >> 8u) & 0xFFu);
        pkt16[15] = static_cast<uint8_t>(crc16 & 0xFFu);

        uint8_t half_fm0[32], half_mil[32];
        rfid_encode_half_symbols(BOBCAT_FM0, 0u, 0u, pkt16, half_fm0);
        rfid_encode_half_symbols(BOBCAT_MILLER, 0u, 0u, pkt16, half_mil);
        CHECK(sha256_hi64(half_fm0, 32u) == 0x9973782c9a172e57ULL);
        CHECK(sha256_hi64(half_mil, 32u) == 0xdb312163ae7374d7ULL);

        struct LineCfg { uint32_t lc; uint32_t m; const uint8_t *half; };
        const LineCfg cfgs[4] = {
            { BOBCAT_FM0,    1u, half_fm0 },
            { BOBCAT_MILLER, 2u, half_mil },
            { BOBCAT_MILLER, 4u, half_mil },
            { BOBCAT_MILLER, 8u, half_mil }
        };

        int16_t ref16[16];
        for (uint32_t i = 0u; i < 16u; ++i) ref16[i] = 2800;

        for (int ci = 0; ci < 4; ++ci) {
            bobcat_rfid_params_t pe{};
            pe.profile = BOBCAT_RFID_EPC;
            pe.line.line_code = cfgs[ci].lc;
            pe.line.data_bits = 128u;
            pe.line.m = cfgs[ci].m;
            pe.line.list = 16u;
            pe.line.last_level = 0u;
            pe.line.last_bit = 0u;

            size_t ws_bytes = 0u;
            CHECK(bobcat_rfid_workspace_bytes(&pe, &ws_bytes) == BOBCAT_OK);
            void *ws_mem = nullptr;
            CHECK(posix_memalign(&ws_mem, 64u, ws_bytes) == 0);
            bobcat_rw_t ws = { ws_mem, ws_bytes };

            int16_t llrs[256];
            for (uint32_t i = 0u; i < 256u; ++i) {
                llrs[i] = bit_get_msb(cfgs[ci].half, i) ? -3200 : 3200;
            }
            bobcat_rx_t rx = { &pol, { llrs, 256u, 16u }, { ref16, 16u, 16u } };

            uint8_t out14[14] = {};
            bobcat_soft_result_t rep{};
            CHECK(bobcat_rfid_decode(&ctx, &pe, &rx, ws, { out14, 14u }, &rep) == BOBCAT_OK);
            CHECK(memcmp(out14, pkt16, 14u) == 0);

            // Exact closed-loop FM0 (0xC0 -> 2 half-symbols) / Miller (0x50 -> 4 half-symbols) detour on byte 2:
            {
                uint8_t det_pkt[16], det_half[32];
                memcpy(det_pkt, pkt16, 16u);
                det_pkt[2] ^= (cfgs[ci].lc == BOBCAT_FM0) ? 0xC0u : 0x50u;
                rfid_encode_half_symbols(cfgs[ci].lc, 0u, 0u, det_pkt, det_half);
                int16_t noisy[256];
                memcpy(noisy, llrs, sizeof(llrs));
                for (uint32_t i = 0u; i < 256u; ++i) {
                    if (bit_get_msb(det_half, i) != bit_get_msb(cfgs[ci].half, i)) {
                        noisy[i] = static_cast<int16_t>(-noisy[i] / 32);
                    }
                }
                bobcat_rx_t rx_n = { &pol, { noisy, 256u, 16u }, { ref16, 16u, 16u } };

                bobcat_rfid_params_t pe1 = pe;
                pe1.line.list = 1u;
                CHECK(bobcat_rfid_decode(&ctx, &pe1, &rx_n, ws, { ro_out, 14u }, ro_rep) ==
                      BOBCAT_ERR_REJECTED_UNVERIFIED);

                memset(out14, 0, sizeof(out14));
                CHECK(bobcat_rfid_decode(&ctx, &pe, &rx_n, ws, { out14, 14u }, &rep) == BOBCAT_OK);
                CHECK(memcmp(out14, pkt16, 14u) == 0);
                CHECK(rep.kind == BOBCAT_SOFT_LIST_CONFIRMED);
            }

            // Invalid PC syntax (XI=1 -> PC=0x3200) with valid CRC-16 must be REJECTED on PROT_READ!
            {
                uint8_t bad_pc[16];
                memcpy(bad_pc, pkt16, 14u);
                bad_pc[0] = 0x32u; // XI bit (bit 9 of numeric PC = bit 6 of byte 0) == 1
                const uint16_t bcrc = rfid_crc16_comp_msb(bad_pc, 112u);
                bad_pc[14] = static_cast<uint8_t>((bcrc >> 8u) & 0xFFu);
                bad_pc[15] = static_cast<uint8_t>(bcrc & 0xFFu);
                uint8_t bad_half[32];
                rfid_encode_half_symbols(cfgs[ci].lc, 0u, 0u, bad_pc, bad_half);
                int16_t bad_l[256];
                for (uint32_t i = 0u; i < 256u; ++i) bad_l[i] = bit_get_msb(bad_half, i) ? -2200 : 2200;
                bobcat_rx_t rx_bad = { &pol, { bad_l, 256u, 16u }, { ref16, 16u, 16u } };
                CHECK(bobcat_rfid_decode(&ctx, &pe, &rx_bad, ws, { ro_out, 14u }, ro_rep) ==
                      BOBCAT_ERR_REJECTED_UNVERIFIED);
            }

            free(ws_mem);
        }
    }
    return 0;
}

struct ThreadCtx {
    const bobcat_context_t *ctx;
    uint32_t tid;
    int err;
};

static void *concurrent_worker(void *arg) {
    ThreadCtx *tc = static_cast<ThreadCtx *>(arg);
    tc->err = 0;

    void *ws_mem = nullptr;
    if (posix_memalign(&ws_mem, 64u, 524288u) != 0) {
        tc->err = 1;
        return nullptr;
    }
    bobcat_rw_t ws = { ws_mem, 524288u };

    bobcat_verify_policy_t pol{};
    bobcat_verify_policy_init(&pol);
    pol.fa_bits = 24u;
    pol.odds_bits = 12u;
    pol.looks = 1u;

    int16_t ref32[32], sums[112];
    for (uint32_t i = 0u; i < 32u; ++i) ref32[i] = 3200;
    for (uint32_t i = 0u; i < 112u; ++i) sums[i] = 4096;

    for (uint32_t it = 0u; it < 20u; ++it) {
        // 1. ADS-B 2-bit confirmed-track repair
        uint8_t me7[7];
        for (uint32_t j = 0u; j < 7u; ++j) me7[j] = static_cast<uint8_t>((tc->tid * 31u + it * 17u + j) & 0xFFu);
        const uint32_t icao = 0x500000u + tc->tid * 257u + it;
        uint8_t df17[14], dec14[14] = {};
        make_adsb_frame(0x8Du, icao, me7, df17);
        int16_t l_adsb[112];
        for (uint32_t i = 0u; i < 112u; ++i) l_adsb[i] = bit_get_msb(df17, i) ? -3000 : 3000;
        l_adsb[35 + (it % 10u)] = static_cast<int16_t>(-l_adsb[35 + (it % 10u)] / 16);
        l_adsb[70 + (it % 10u)] = static_cast<int16_t>(-l_adsb[70 + (it % 10u)] / 16);
        bobcat_adsb_params_t pa = { BOBCAT_EXPERIMENTAL_ADSB, icao, 1u, BOBCAT_NO_INDEX, 0u };
        bobcat_rx_t rxa = { &pol, { l_adsb, 112u, 16u }, { ref32, 16u, 16u } };
        bobcat_soft_result_t rep{};
        if (bobcat_adsb_decode(tc->ctx, &pa, &rxa, { sums, sizeof(sums) }, ws, { dec14, 14u }, &rep) != BOBCAT_OK ||
            memcmp(dec14, df17, 14u) != 0) {
            tc->err = 2;
            break;
        }

        // 2. BLE S=2/S=8 encode + decode
        uint8_t pdu[11] = { 0x42, 0x09, 0,0,0,0,0,0,0,0,0 };
        for (uint32_t j = 2u; j < 11u; ++j) pdu[j] = static_cast<uint8_t>(tc->tid * 13u + it * 7u + j);
        bobcat_ble_params_t pb = { (it & 1u) ? 8u : 2u, 88u, 0x8e89bed6u, 0x555555u, it % 40u, 16u };
        const size_t n_chips = 296u + pb.spreading * 115u;
        uint8_t chips[160] = {}, dec_pdu[11] = {};
        if (bobcat_ble_encode(tc->ctx, &pb, { pdu, 11u }, ws, { chips, (n_chips + 7u) >> 3u }) != BOBCAT_OK) {
            tc->err = 3;
            break;
        }
        int16_t l_ble[1300];
        for (size_t i = 0u; i < n_chips; ++i) l_ble[i] = bit_get_msb(chips, i) ? -1800 : 1800;
        bobcat_rx_t rxb = { &pol, { l_ble, n_chips, 16u }, { ref32, 32u, 16u } };
        if (bobcat_ble_decode(tc->ctx, &pb, &rxb, ws, { dec_pdu, 11u }, &rep) != BOBCAT_OK ||
            memcmp(dec_pdu, pdu, 11u) != 0) {
            tc->err = 4;
            break;
        }
    }

    free(ws_mem);
    return nullptr;
}

} // namespace

int main() {
    CHECK(test_kernel_boundaries() == 0);
    ReadOnlyPage ro{};
    CHECK(ro.init() == 0);

    int rc = test_adsb_suite(ro);
    if (rc == 0) rc = test_ble_suite(ro);
    if (rc == 0) rc = test_rfid_suite(ro);
    ro.destroy();
    if (rc != 0) return rc;

    bobcat_context_t shared_ctx{};
    CHECK(bobcat_context_init(&shared_ctx, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) == BOBCAT_OK);
    pthread_t th[8];
    ThreadCtx tctx[8];
    for (uint32_t t = 0u; t < 8u; ++t) {
        tctx[t] = { &shared_ctx, t, 0 };
        CHECK(pthread_create(&th[t], nullptr, &concurrent_worker, &tctx[t]) == 0);
    }
    for (uint32_t t = 0u; t < 8u; ++t) {
        CHECK(pthread_join(th[t], nullptr) == 0);
        CHECK(tctx[t].err == 0);
    }

    // Rank 4 Regression KAT: Unperformed required_checks bits (e.g. BOBCAT_CHECK_SESSION)
    // must NEVER be auto-claimed by ADS-B, BLE, RFID Query, or RFID EPC decoders!
    {
        size_t ws_sz = 0u, b_sz = 0u, r_sz = 0u;
        bobcat_adsb_params_t pa{};
        pa.flags = BOBCAT_EXPERIMENTAL_ADSB; pa.known_address = BOBCAT_NO_INDEX; pa.track_confirmed = 0u; pa.burst_start = BOBCAT_NO_INDEX;
        bobcat_ble_params_t  pb = { 2u, 88u, 0x8e89bed6u, 0x555555u, 0u, 8u };
        bobcat_rfid_params_t pq{};
        pq.profile = BOBCAT_RFID_QUERY;

        bobcat_rfid_params_t pe{};
        pe.profile = BOBCAT_RFID_EPC;
        pe.line.line_code = BOBCAT_FM0; pe.line.data_bits = 128u; pe.line.m = 1u; pe.line.list = 8u;
        CHECK(bobcat_adsb_workspace_bytes(&pa, &ws_sz) == BOBCAT_OK);
        CHECK(bobcat_ble_workspace_bytes(&pb, &b_sz) == BOBCAT_OK);
        CHECK(bobcat_rfid_workspace_bytes(&pe, &r_sz) == BOBCAT_OK);
        if (b_sz > ws_sz) ws_sz = b_sz;
        if (r_sz > ws_sz) ws_sz = r_sz;
        void *w_mem = nullptr;
        CHECK(posix_memalign(&w_mem, 64u, ws_sz) == 0);
        bobcat_rw_t w_span = { w_mem, ws_sz };

        bobcat_verify_policy_t pol_sess{};
        CHECK(bobcat_verify_policy_init(&pol_sess) == BOBCAT_OK);
        pol_sess.required_checks |= BOBCAT_CHECK_SESSION; // unperformed by all 4 wireless decoders!

        int16_t ref32[32];
        for (int i = 0; i < 32; ++i) ref32[i] = 3200;
        bobcat_soft_result_t rep{};

        // 1) BLE S=2
        const uint8_t pdu[11] = { 0x42, 0x09, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
        uint8_t chips[66] = {}, guard[16];
        memset(guard, 0xAA, sizeof(guard));
        CHECK(bobcat_ble_encode(&shared_ctx, &pb, { pdu, 11u }, w_span, { chips, 66u }) == BOBCAT_OK);
        int16_t l_ble[526];
        for (size_t i = 0u; i < 526u; ++i) l_ble[i] = bit_get_msb(chips, i) ? -2400 : 2400;
        bobcat_rx_t rx_ble = { &pol_sess, { l_ble, 526u, 16u }, { ref32, 32u, 16u } };
        CHECK(bobcat_ble_decode(&shared_ctx, &pb, &rx_ble, w_span, { guard, 11u }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        for (int i = 0; i < 11; ++i) CHECK(guard[i] == 0xAAu);

        // 2) RFID Query (22b: valid command 1000 + ... + CRC-5 -> 0x80, 0x00, 0x40)
        const uint8_t q_cw[3] = { 0x80u, 0x00u, 0x40u };
        int16_t l_q[22];
        for (size_t i = 0u; i < 22u; ++i) l_q[i] = bit_get_msb(q_cw, i) ? -3200 : 3200;
        bobcat_rx_t rx_q = { &pol_sess, { l_q, 22u, 16u }, { ref32, 16u, 16u } };
        CHECK(bobcat_rfid_decode(&shared_ctx, &pq, &rx_q, w_span, { guard, 3u }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        for (int i = 0; i < 3; ++i) CHECK(guard[i] == 0xAAu);

        // 3) RFID EPC FM0 (128b packet 3000000102030405060708090a0bff27)
        const uint8_t pkt16[16] = { 0x30,0x00,0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0xff,0x27 };
        int16_t l_epc[256];
        uint32_t lvl = 0u;
        for (uint32_t i = 0u; i < 128u; ++i) {
            const uint32_t b = bit_get_msb(pkt16, i);
            const uint32_t a = lvl ^ 1u;
            const uint32_t d = a ^ (1u - b);
            lvl = d;
            l_epc[2u * i]     = a ? -3200 : 3200;
            l_epc[2u * i + 1] = d ? -3200 : 3200;
        }
        bobcat_rx_t rx_epc = { &pol_sess, { l_epc, 256u, 16u }, { ref32, 16u, 16u } };
        CHECK(bobcat_rfid_decode(&shared_ctx, &pe, &rx_epc, w_span, { guard, 14u }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        for (int i = 0; i < 14; ++i) CHECK(guard[i] == 0xAAu);

        free(w_mem);
    }

    printf("PASS: test_wireless_kat (ADS-B opt-in/track/burst, BLE S=2/S=8 SHA-256 KATs, RFID Query/EPC KATs, PROT_READ, 8T stress)\n");
    return 0;
}
