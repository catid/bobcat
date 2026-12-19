/*
 * Bobcat (BOBCAT_1.0) — BHF1 / bobcat_vara_hf Normative KATs, VTC PROT_READ & Thread Stress
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"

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

// Minimal standalone SHA-256 for normative Section 3.7 digest verification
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
        size_t i = 0u;
        if (idx > 0u) {
            while (i < len && idx < 64u) buf[idx++] = data[i++];
            if (idx == 64u) { block(buf); idx = 0u; }
        }
        while (i + 64u <= len) { block(data + i); i += 64u; }
        while (i < len) buf[idx++] = data[i++];
    }

    uint64_t final_prefix64() {
        const uint64_t bit_len = bytes * 8ULL;
        uint8_t pad = 0x80u;
        update(&pad, 1u);
        uint8_t z = 0u;
        while ((bytes & 63u) != 56u) update(&z, 1u);
        uint8_t len_be[8];
        for (int i = 0; i < 8; ++i) len_be[i] = static_cast<uint8_t>((bit_len >> (56 - 8*i)) & 0xFFu);
        update(len_be, 8u);
        return (static_cast<uint64_t>(s[0]) << 32u) | static_cast<uint64_t>(s[1]);
    }
};

static void bits_to_llrs_i16(const uint8_t *packed, size_t nbits, int16_t mag, int16_t *out) {
    for (size_t i = 0u; i < nbits; ++i) {
        const uint32_t b = (packed[i >> 3u] >> (7u - (i & 7u))) & 1u;
        out[i] = (b != 0u) ? static_cast<int16_t>(-mag) : mag;
    }
}

struct ThreadArg {
    uint32_t tid;
    int rc;
};

static void *thread_worker(void *arg_ptr) {
    ThreadArg *ta = static_cast<ThreadArg *>(arg_ptr);
    ta->rc = 1;

    bobcat_context_t ctx{};
    if (bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK) return nullptr;

    bobcat_verify_policy_t pol{};
    if (bobcat_verify_policy_init(&pol, sizeof(pol)) != BOBCAT_OK) return nullptr;
    pol.fa_bits = 24u;
    pol.odds_bits = 20u;
    pol.looks = 12u;
    bobcat_vara_hf_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version = BOBCAT_ABI_VERSION;
    p.k = 256u;
    p.rate = BOBCAT_RATE_1_2;
    if ((ta->tid & 1u) != 0u) {
        pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
            bobcat::verify::make_vara_hf_bulk_cell_tag(p.k, p.rate), &pol);
        if (pol.calibration_id == 0u) return nullptr;
    }
    p.control = (ta->tid & 1u) ? BOBCAT_CONTROL_EBCH : BOBCAT_CONTROL_WAVA;
    p.session = static_cast<uint32_t>(0x2000u + ta->tid);
    p.sequence = static_cast<uint32_t>(0x3000u + ta->tid);

    size_t ws_sz = 0u, st_sz = 0u;
    if (bobcat_vara_hf_workspace_bytes(&p, &ws_sz) != BOBCAT_OK) return nullptr;
    if (bobcat_vara_hf_state_bytes(&p, &st_sz) != BOBCAT_OK) return nullptr;

    void *ws_mem = nullptr;
    void *st_mem = nullptr;
    if (posix_memalign(&ws_mem, 64u, ws_sz) != 0) return nullptr;
    if (posix_memalign(&st_mem, 64u, st_sz) != 0) { free(ws_mem); return nullptr; }

    uint8_t payload[22];
    for (uint32_t i = 0u; i < 22u; ++i) payload[i] = static_cast<uint8_t>((ta->tid * 37u + i * 13u) & 0xFFu);

    bobcat_round_t rnd{};
    rnd.kind = BOBCAT_HF_DATA;
    rnd.rv = 0u;
    rnd.repeat = 0u;
    rnd.session = p.session;
    rnd.sequence = p.sequence;
    rnd.k = p.k;
    rnd.rate = p.rate;

    uint8_t tx[64] = {};
    if (bobcat_vara_hf_encode(&ctx, &p, &rnd, { payload, 22u }, { ws_mem, ws_sz }, { tx, sizeof(tx) }) != BOBCAT_OK) {
        free(st_mem); free(ws_mem); return nullptr;
    }

    int16_t data_llrs[512];
    int16_t ref_llrs[128];
    const int16_t amp = ((ta->tid & 1u) != 0u) ? 1800 : 3400;
    bits_to_llrs_i16(tx, 512u, amp, data_llrs);
    for (uint32_t i = 0u; i < 128u; ++i) ref_llrs[i] = amp;
    if ((ta->tid & 1u) != 0u) {
        for (uint32_t e = 0u; e < 4u; ++e) data_llrs[(e * 97u + ta->tid * 7u) % 512u] = static_cast<int16_t>(-data_llrs[(e * 97u + ta->tid * 7u) % 512u] / 4);
    }

    bobcat_vara_state_t *state = nullptr;
    if (bobcat_vara_hf_init(&ctx, &p, { st_mem, st_sz }, &state) != BOBCAT_OK) {
        free(st_mem); free(ws_mem); return nullptr;
    }

    bobcat_rx_t rx{};
    rx.policy = &pol;
    rx.data = { data_llrs, 512u, 16u, 0u };
    rx.reference = { ref_llrs, 128u, 16u, 0u };

    if (bobcat_vara_hf_combine(&ctx, state, &rnd, &rx, { ws_mem, ws_sz }) != BOBCAT_OK) {
        free(st_mem); free(ws_mem); return nullptr;
    }

    uint8_t dec_pay[22] = {};
    bobcat_result_t rep{};
    if (bobcat_vara_hf_decode(&ctx, state, { ws_mem, ws_sz }, { dec_pay, 22u }, &rep) != BOBCAT_OK ||
        memcmp(dec_pay, payload, 22u) != 0) {
        free(st_mem); free(ws_mem); return nullptr;
    }

    uint8_t ack16[16] = {};
    if (bobcat_vara_hf_ack(&ctx, state, { payload, 22u }, { ws_mem, ws_sz }, { ack16, 16u }) != BOBCAT_OK) {
        free(st_mem); free(ws_mem); return nullptr;
    }

    free(st_mem);
    free(ws_mem);
    ta->rc = 0;
    return nullptr;
}

} // namespace

int main() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.fa_bits = 24u;
    pol.odds_bits = 20u;
    pol.looks = 40u;

    void *ws_mem = nullptr;
    CHECK(posix_memalign(&ws_mem, 64u, 2097152u) == 0);
    bobcat_rw_t ws = { ws_mem, 2097152u };

    // 1. Exact Section 3.7 KATs: session=0x1234, sequence=0x5678, k=128, q=0, zero 6-byte payload
    {
        bobcat_vara_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version = BOBCAT_ABI_VERSION;
        p.k = 128u;
        p.rate = BOBCAT_RATE_7_8;
        p.control = BOBCAT_CONTROL_WAVA;
        p.session = 0x1234u;
        p.sequence = 0x5678u;

        size_t q_ws = 0u, q_st = 0u;
        CHECK(bobcat_vara_hf_workspace_bytes(&p, &q_ws) == BOBCAT_OK && q_ws == 2097152u);
        CHECK(bobcat_vara_hf_state_bytes(&p, &q_st) == BOBCAT_OK && q_st == 512u + 32u * 128u);

        // Fail 1 byte short on workspace!
        bobcat_round_t rnd0 = { BOBCAT_HF_DATA, 0u, 0u, 0u, 0x1234u, 0x5678u, 128u, BOBCAT_RATE_7_8 };
        uint8_t coded_ctrl[16] = {};
        CHECK(bobcat_vara_hf_control_encode(&ctx, &p, &rnd0, { ws_mem, 2097151u }, { coded_ctrl, 16u }) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
        CHECK(bobcat_vara_hf_control_encode(&ctx, &p, &rnd0, ws, { coded_ctrl, 16u }) == BOBCAT_OK);

        static const uint8_t kExpWavaData[16] = {
            0x96,0xab,0x03,0x70,0x5c,0x47,0xe0,0x23,0xe0,0x75,0xc0,0x00,0x03,0xbd,0xbd,0x47
        };
        CHECK(memcmp(coded_ctrl, kExpWavaData, 16u) == 0);

        // Disallow public ACK bypass via control_encode!
        bobcat_round_t rnd_ack_try = rnd0;
        rnd_ack_try.kind = BOBCAT_HF_ACK;
        CHECK(bobcat_vara_hf_control_encode(&ctx, &p, &rnd_ack_try, ws, { coded_ctrl, 16u }) == BOBCAT_ERR_INVALID_ARG);

        // RV0 (147 bits = 19 bytes) & RV1 (56 bits = 7 bytes)
        const uint8_t zero6[6] = { 0, 0, 0, 0, 0, 0 };
        uint8_t rv0_tx[20];
        memset(rv0_tx, 0xEE, sizeof(rv0_tx));
        CHECK(bobcat_vara_hf_encode(&ctx, &p, &rnd0, { zero6, 6u }, ws, { rv0_tx, sizeof(rv0_tx) }) == BOBCAT_OK);
        static const uint8_t kExpRv0[19] = {
            0x41,0x23,0x45,0x67,0x80,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xe2,0x24,0x64,0x4a,0xf0,0x24,0x80
        };
        CHECK(memcmp(rv0_tx, kExpRv0, 19u) == 0);
        CHECK(rv0_tx[19] == 0xEEu); // Trailing byte preservation!

        bobcat_round_t rnd1 = { BOBCAT_HF_DATA, 1u, 0u, 0u, 0x1234u, 0x5678u, 128u, BOBCAT_RATE_7_8 };
        uint8_t rv1_tx[7] = {};
        CHECK(bobcat_vara_hf_encode(&ctx, &p, &rnd1, { zero6, 6u }, ws, { rv1_tx, 7u }) == BOBCAT_OK);
        static const uint8_t kExpRv1[7] = { 0x41, 0x23, 0x45, 0x67, 0x8f, 0x08, 0x15 };
        CHECK(memcmp(rv1_tx, kExpRv1, 7u) == 0);

        // Combine RV0 + RV1, decode, and emit ACK for (rv=1, repeat=0) -> 985d2f705c47e023e075c0ef836f02f7!
        void *st_mem = nullptr;
        CHECK(posix_memalign(&st_mem, 64u, q_st) == 0);
        bobcat_vara_state_t *st = nullptr;
        CHECK(bobcat_vara_hf_init(&ctx, &p, { st_mem, q_st }, &st) == BOBCAT_OK);

        // Empty state returns BOBCAT_ERR_NEED_MORE
        uint8_t dec6[6] = { 1, 2, 3, 4, 5, 6 };
        bobcat_result_t rep{};
        CHECK(bobcat_vara_hf_decode(&ctx, st, ws, { dec6, 6u }, &rep) == BOBCAT_ERR_NEED_MORE);
        CHECK(dec6[0] == 1u);

        int16_t rv0_llrs[147], rv1_llrs[56], ref_llrs[128];
        bits_to_llrs_i16(rv0_tx, 147u, 2048, rv0_llrs);
        bits_to_llrs_i16(rv1_tx, 56u, 2048, rv1_llrs);
        for (uint32_t i = 0u; i < 128u; ++i) ref_llrs[i] = 2048;

        bobcat_rx_t rx0 = { &pol, { rv0_llrs, 147u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
        bobcat_rx_t rx1 = { &pol, { rv1_llrs, 56u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };

        // Out-of-order RV1 before RV0 -> BAD_STATE with 0 mutation!
        uint8_t snap0[4608];
        memcpy(snap0, st_mem, q_st);
        CHECK(bobcat_vara_hf_combine(&ctx, st, &rnd1, &rx1, ws) == BOBCAT_ERR_BAD_STATE);
        CHECK(memcmp(st_mem, snap0, q_st) == 0);

        CHECK(bobcat_vara_hf_combine(&ctx, st, &rnd0, &rx0, ws) == BOBCAT_OK);
        memcpy(snap0, st_mem, q_st);
        // Duplicate RV0 -> DUPLICATE with 0 mutation!
        CHECK(bobcat_vara_hf_combine(&ctx, st, &rnd0, &rx0, ws) == BOBCAT_ERR_DUPLICATE);
        CHECK(memcmp(st_mem, snap0, q_st) == 0);

        // Moved/copied state -> BAD_STATE!
        void *moved_mem = nullptr;
        CHECK(posix_memalign(&moved_mem, 64u, q_st) == 0);
        memcpy(moved_mem, st_mem, q_st);
        CHECK(bobcat_vara_hf_decode(&ctx, static_cast<const bobcat_vara_state_t *>(moved_mem), ws, { dec6, 6u }, &rep) == BOBCAT_ERR_BAD_STATE);
        free(moved_mem);

        CHECK(bobcat_vara_hf_combine(&ctx, st, &rnd1, &rx1, ws) == BOBCAT_OK);

        // Decode is strictly read-only: mprotect state PROT_READ during decode and ack!
        const size_t page_sz = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        const size_t map_sz = ((q_st + page_sz - 1u) / page_sz) * page_sz;
        void *ro_state_map = mmap(nullptr, map_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(ro_state_map != MAP_FAILED);
        bobcat_vara_state_t *ro_st = nullptr;
        CHECK(bobcat_vara_hf_init(&ctx, &p, { ro_state_map, q_st }, &ro_st) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_combine(&ctx, ro_st, &rnd0, &rx0, ws) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_combine(&ctx, ro_st, &rnd1, &rx1, ws) == BOBCAT_OK);
        CHECK(mprotect(ro_state_map, map_sz, PROT_READ) == 0);

        CHECK(bobcat_vara_hf_decode(&ctx, ro_st, ws, { dec6, 6u }, &rep) == BOBCAT_OK);
        CHECK(memcmp(dec6, zero6, 6u) == 0);
        CHECK(rep.verify.accepted == 1u);

        // Mismatched trusted_payload -> REJECTED_UNVERIFIED on PROT_READ coded buffer!
        void *ro_out = mmap(nullptr, page_sz, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(ro_out != MAP_FAILED);
        const uint8_t wrong6[6] = { 0, 0, 0, 0, 0, 1 };
        CHECK(bobcat_vara_hf_ack(&ctx, ro_st, { wrong6, 6u }, ws, { ro_out, 16u }) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        munmap(ro_out, page_sz);

        uint8_t ack16[16] = {};
        CHECK(bobcat_vara_hf_ack(&ctx, ro_st, { zero6, 6u }, ws, { ack16, 16u }) == BOBCAT_OK);
        static const uint8_t kExpWavaAck[16] = {
            0x98,0x5d,0x2f,0x70,0x5c,0x47,0xe0,0x23,0xe0,0x75,0xc0,0xef,0x83,0x6f,0x02,0xf7
        };
        CHECK(memcmp(ack16, kExpWavaAck, 16u) == 0);

        // Decode that ACK via control_decode!
        int16_t ack_llrs[128];
        bits_to_llrs_i16(ack16, 128u, 2048, ack_llrs);
        bobcat_rx_t rx_ack = { &pol, { ack_llrs, 128u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
        bobcat_round_t dec_rnd{};
        bobcat_result_t ctrl_rep{};
        CHECK(bobcat_vara_hf_control_decode(&ctx, &p, &rx_ack, ws, &dec_rnd, &ctrl_rep) == BOBCAT_OK);
        CHECK(dec_rnd.kind == BOBCAT_HF_ACK && dec_rnd.rv == 1u && dec_rnd.repeat == 0u);
        CHECK(dec_rnd.session == 0x1234u && dec_rnd.sequence == 0x5678u);

        // Also test CONTROL_EBCH with 6 bit errors (requires OSD-3 rescue!)
        p.control = BOBCAT_CONTROL_EBCH;
        uint8_t ebch_ctrl[16] = {};
        CHECK(bobcat_vara_hf_control_encode(&ctx, &p, &rnd1, ws, { ebch_ctrl, 16u }) == BOBCAT_OK);
        int16_t ebch_llrs[128];
        bits_to_llrs_i16(ebch_ctrl, 128u, 1600, ebch_llrs);
        const uint32_t flip_pos[6] = { 3u, 19u, 37u, 64u, 91u, 118u };
        for (uint32_t fi = 0u; fi < 6u; ++fi) {
            ebch_llrs[flip_pos[fi]] = (ebch_llrs[flip_pos[fi]] > 0) ? -80 : 80; // weak inverted bits -> triggers OSD-3 rescue
        }
        bobcat_rx_t rx_ebch = { &pol, { ebch_llrs, 128u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
        memset(&dec_rnd, 0, sizeof(dec_rnd));
        CHECK(bobcat_vara_hf_control_decode(&ctx, &p, &rx_ebch, ws, &dec_rnd, &ctrl_rep) == BOBCAT_OK);
        CHECK(dec_rnd.kind == BOBCAT_HF_DATA && dec_rnd.rv == 1u && dec_rnd.repeat == 0u);
        CHECK(ctrl_rep.corrected == 6u);

        munmap(ro_state_map, map_sz);
        free(st_mem);
    }

    // 2. Verify all 5 full-mother (U_k || all 3k P) SHA-256 prefixes from Section 3.7!
    {
        static constexpr uint32_t kLifts[5] = { 128u, 256u, 512u, 1024u, 2048u };
        static constexpr uint64_t kExpSha64[5] = {
            0x78f7afbed9d5ca6aULL,
            0xc60a479a160db404ULL,
            0xc4309790faf89e2aULL,
            0xbb541dabce2460bdULL,
            0x64ea88f2241c2014ULL
        };
        uint8_t zero_pay[256] = {};
        uint8_t mother_tx[1024] = {};
        for (uint32_t li = 0u; li < 5u; ++li) {
            const uint32_t k = kLifts[li];
            // Note: starting at rate = BOBCAT_RATE_1_4 (q=4) with rv=0 transmits U_k || P[0 : 3k] (the ENTIRE 4k mother)!
            // Wait: in U_k, H48 has starting_rate = q! In Section 3.7 KAT, q=0!
            // With q=0: RV0 transmits U_k || P[0:D[0]], RV1..RV4 transmit systematic quarter + P[D[j-1]:D[j]]!
            bobcat_vara_hf_params_t p{};
            p.struct_bytes = sizeof(p);
            p.abi_version = BOBCAT_ABI_VERSION;
            p.k = k;
            p.rate = BOBCAT_RATE_7_8; // q = 0
            p.control = BOBCAT_CONTROL_WAVA;
            p.session = 0x1234u;
            p.sequence = 0x5678u;

            const uint32_t D[5] = { (k + 6u)/7u, (k + 2u)/3u, k, 2u*k, 3u*k };
            memset(mother_tx, 0, (4u * k) >> 3u);
            auto set_b = [&](uint32_t idx, uint32_t val) {
                if (val) mother_tx[idx >> 3u] |= static_cast<uint8_t>(1u << (7u - (idx & 7u)));
            };
            auto get_b = [](const uint8_t *src, uint32_t idx) -> uint32_t {
                return (src[idx >> 3u] >> (7u - (idx & 7u))) & 1u;
            };

            uint8_t rv_buf[1024];
            for (uint32_t rv = 0u; rv < 5u; ++rv) {
                bobcat_round_t rnd = { BOBCAT_HF_DATA, rv, 0u, 0u, 0x1234u, 0x5678u, k, BOBCAT_RATE_7_8 };
                memset(rv_buf, 0, sizeof(rv_buf));
                CHECK(bobcat_vara_hf_encode(&ctx, &p, &rnd, { zero_pay, (k - 80u) >> 3u }, ws, { rv_buf, sizeof(rv_buf) }) == BOBCAT_OK);
                if (rv == 0u) {
                    for (uint32_t i = 0u; i < k + D[0]; ++i) set_b(i, get_b(rv_buf, i));
                } else {
                    const uint32_t qtr = k >> 2u;
                    const uint32_t p0 = D[rv - 1u], p1 = D[rv];
                    for (uint32_t i = 0u; i < p1 - p0; ++i) {
                        set_b(k + p0 + i, get_b(rv_buf, qtr + i));
                    }
                }
            }
            Sha256 sha;
            sha.init();
            sha.update(mother_tx, (4u * k) >> 3u);
            CHECK(sha.final_prefix64() == kExpSha64[li]);
        }
    }

    // 3. 8-thread concurrent HARQ encode/combine/decode/ack stress
    {
        pthread_t th[8];
        ThreadArg args[8];
        for (uint32_t t = 0u; t < 8u; ++t) {
            args[t].tid = t;
            args[t].rc = 1;
            CHECK(pthread_create(&th[t], nullptr, &thread_worker, &args[t]) == 0);
        }
        for (uint32_t t = 0u; t < 8u; ++t) {
            CHECK(pthread_join(th[t], nullptr) == 0);
            CHECK(args[t].rc == 0);
        }
    }

    // 4. Rank 4 (unperformed BOBCAT_CHECK_PARITY rejected) & Rank 9 (odd/even finite-sample QRN pilot counts)
    {
        bobcat_vara_hf_params_t vp{};
        vp.struct_bytes = sizeof(vp);
        vp.abi_version = BOBCAT_ABI_VERSION;
        vp.k = 256u;
        vp.rate = BOBCAT_RATE_1_2;
        vp.control = BOBCAT_CONTROL_WAVA;
        vp.session = 0x4321u;
        vp.sequence = 0x8765u;

        size_t st_sz = 0u;
        CHECK(bobcat_vara_hf_state_bytes(&vp, &st_sz) == BOBCAT_OK);
        void *st_mem = nullptr;
        CHECK(posix_memalign(&st_mem, 64u, st_sz) == 0);

        uint8_t pay[22];
        for (uint32_t i = 0u; i < 22u; ++i) pay[i] = static_cast<uint8_t>(0x30u + i);
        bobcat_round_t rnd = { BOBCAT_HF_DATA, 0u, 0u, 0u, vp.session, vp.sequence, vp.k, vp.rate };
        uint8_t tx[64] = {};
        CHECK(bobcat_vara_hf_encode(&ctx, &vp, &rnd, { pay, 22u }, ws, { tx, sizeof(tx) }) == BOBCAT_OK);

        int16_t dllrs[512], rllrs[64];
        bits_to_llrs_i16(tx, 512u, 3200, dllrs);
        for (int i = 0; i < 64; ++i) rllrs[i] = 3200;

        // Test unperformed BOBCAT_CHECK_PARITY fails closed with BOBCAT_ERR_REJECTED_UNVERIFIED
        bobcat_verify_policy_t pol_bad = pol;
        pol_bad.required_checks |= BOBCAT_CHECK_PARITY;
        bobcat_vara_state_t *st_bad = nullptr;
        CHECK(bobcat_vara_hf_init(&ctx, &vp, { st_mem, st_sz }, &st_bad) == BOBCAT_OK);
        bobcat_rx_t rx_bad = { &pol_bad, { dllrs, 512u, 16u, 0u }, { rllrs, 64u, 16u, 0u } };
        CHECK(bobcat_vara_hf_combine(&ctx, st_bad, &rnd, &rx_bad, ws) == BOBCAT_OK);
        uint8_t guard[22];
        memset(guard, 0xEE, sizeof(guard));
        bobcat_result_t rep{};
        CHECK(bobcat_vara_hf_decode(&ctx, st_bad, ws, { guard, 22u }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
        for (int i = 0; i < 22; ++i) CHECK(guard[i] == 0xEEu);

        // Test odd & even pilot counts P in {5, 6, 9, 16, 31, 64} with positive channel policy (Rank 9 QRN P-table)
        const uint32_t kPilots[6] = { 5u, 6u, 9u, 16u, 31u, 64u };
        bobcat_verify_policy_t pol_qrn = pol;
        pol_qrn.sigma2_q20 = (1u << 19u);
        pol_qrn.es_n0_q20  = (1u << 20u);
        for (uint32_t pi = 0u; pi < 6u; ++pi) {
            bobcat_vara_state_t *st_q = nullptr;
            CHECK(bobcat_vara_hf_init(&ctx, &vp, { st_mem, st_sz }, &st_q) == BOBCAT_OK);
            bobcat_rx_t rx_q = { &pol_qrn, { dllrs, 512u, 16u, 0u }, { rllrs, kPilots[pi], 16u, 0u } };
            // For small P=5..9 at +3200 LLR, NP needs >= fa_bits; use MODEL_SIGN (pol_qrn default) so data+ref >> 24 bits!
            CHECK(bobcat_vara_hf_combine(&ctx, st_q, &rnd, &rx_q, ws) == BOBCAT_OK);
            uint8_t dec_q[22] = {};
            CHECK(bobcat_vara_hf_decode(&ctx, st_q, ws, { dec_q, 22u }, &rep) == BOBCAT_OK);
            CHECK(memcmp(dec_q, pay, 22u) == 0);
        }

        // R2-P0-03 & R2-P0-01 live regression test:
        // (1) VARA_CTRL_WAVA_F24_B20_L12 (cal_ref_bits == min_ref_bits == 128) MUST reject rx_ref=1 and rx_ref=31
        //     with BOBCAT_ERR_REJECTED_UNVERIFIED (accepted=0, calibrated=0) and accept rx_ref=128!
        {
            bobcat_verify_policy_t pol_ctrl{};
            CHECK(bobcat_verify_policy_init(&pol_ctrl, sizeof(pol_ctrl)) == BOBCAT_OK);
            pol_ctrl.model = BOBCAT_MODEL_SIGN;
            pol_ctrl.tail_mode = BOBCAT_TAIL_CELL;
            pol_ctrl.fa_bits = 24u;
            pol_ctrl.odds_bits = 20u;
            pol_ctrl.looks = 12u;
            pol_ctrl.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
                bobcat::verify::make_vara_hf_ctrl_cell_tag(BOBCAT_CONTROL_WAVA, vp.rate), &pol_ctrl);
            CHECK(pol_ctrl.calibration_id != 0u);

            uint8_t ctrl_tx[16] = {};
            CHECK(bobcat_vara_hf_control_encode(&ctx, &vp, &rnd, ws, { ctrl_tx, 16u }) == BOBCAT_OK);
            int16_t ctrl_llrs[128], ref128[128];
            bits_to_llrs_i16(ctrl_tx, 128u, 4608, ctrl_llrs);
            for (int i = 0; i < 128; ++i) ref128[i] = 4608;

            bobcat_round_t out_rnd{};
            memset(&out_rnd, 0xCC, sizeof(out_rnd));
            bobcat_result_t crep{};
            bobcat_rx_t crx1{ &pol_ctrl, { ctrl_llrs, 128u, 16u, 0u }, { ref128, 1u, 16u, 0u } };
            CHECK(bobcat_vara_hf_control_decode(&ctx, &vp, &crx1, ws, &out_rnd, &crep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            bobcat_rx_t crx31{ &pol_ctrl, { ctrl_llrs, 128u, 16u, 0u }, { ref128, 31u, 16u, 0u } };
            CHECK(bobcat_vara_hf_control_decode(&ctx, &vp, &crx31, ws, &out_rnd, &crep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            bobcat_rx_t crx127{ &pol_ctrl, { ctrl_llrs, 128u, 16u, 0u }, { ref128, 127u, 16u, 0u } };
            CHECK(bobcat_vara_hf_control_decode(&ctx, &vp, &crx127, ws, &out_rnd, &crep) == BOBCAT_ERR_REJECTED_UNVERIFIED);

            bobcat_rx_t crx128{ &pol_ctrl, { ctrl_llrs, 128u, 16u, 0u }, { ref128, 128u, 16u, 0u } };
            CHECK(bobcat_vara_hf_control_decode(&ctx, &vp, &crx128, ws, &out_rnd, &crep) == BOBCAT_OK);
            CHECK(crep.verify.accepted == 1u && (crep.verify.flags & BOBCAT_V_CALIBRATED) != 0u);

            // R3-P0-02: All 5 VARA control rate regimes (0..4) have distinct calibrated IDs & cross-rate mismatches fail closed!
            static constexpr uint32_t kCtrlRates[5] = { 0u, 1u, 2u, 3u, 4u };
            static constexpr uint32_t kCtrlAlgs[2] = { BOBCAT_CONTROL_WAVA, BOBCAT_CONTROL_EBCH };
            for (uint32_t ctrl_alg : kCtrlAlgs) {
                uint32_t cids[5]{};
                for (size_t ri = 0u; ri < 5u; ++ri) {
                    bobcat_verify_policy_t pr = pol_ctrl;
                    cids[ri] = bobcat::verify::bind_calibrated_cell_at_floor(
                        bobcat::verify::make_vara_hf_ctrl_cell_tag(ctrl_alg, kCtrlRates[ri]), &pr);
                    CHECK(cids[ri] != 0u);
                    for (size_t pj = 0u; pj < ri; ++pj) {
                        CHECK(cids[ri] != cids[pj]);
                    }
                    bobcat_vara_hf_params_t vpr = vp;
                    vpr.control = ctrl_alg;
                    vpr.rate = kCtrlRates[ri];
                    bobcat_round_t rr{ BOBCAT_HF_DATA, 0u, 0u, 0u, vpr.session, vpr.sequence, vpr.k, vpr.rate };
                    uint8_t cw16[16]{};
                    CHECK(bobcat_vara_hf_control_encode(&ctx, &vpr, &rr, ws, { cw16, 16u }) == BOBCAT_OK);
                    int16_t cl128[128];
                    bits_to_llrs_i16(cw16, 128u, 4608, cl128);
                    bobcat_rx_t rx_ok{ &pr, { cl128, 128u, 16u, 0u }, { ref128, 128u, 16u, 0u } };
                    bobcat_round_t dec_ok{};
                    bobcat_result_t rep_ok{};
                    CHECK(bobcat_vara_hf_control_decode(&ctx, &vpr, &rx_ok, ws, &dec_ok, &rep_ok) == BOBCAT_OK);
                    CHECK(rep_ok.verify.accepted == 1u && (rep_ok.verify.flags & BOBCAT_V_CALIBRATED) != 0u);
                    // Cross-rate reuse MUST fail closed with BOBCAT_ERR_CALIBRATION!
                    bobcat_vara_hf_params_t vp_wrong_rate = vpr;
                    vp_wrong_rate.rate = kCtrlRates[(ri + 1u) % 5u];
                    memset(&dec_ok, 0xA5, sizeof(dec_ok));
                    CHECK(bobcat_vara_hf_control_decode(&ctx, &vp_wrong_rate, &rx_ok, ws, &dec_ok, &rep_ok) == BOBCAT_ERR_CALIBRATION);
                }
            }
        }

        // (2) VARA_BULK_K256_R12_F24_B20_L12 (1-RV, cal_ref_bits == min_ref_bits == 128):
        //     insufficient ref_total_obs (<128) MUST reject, and uncalibrated repeat round (seen_mask=3, combine_count=2)
        //     reusing 1-RV calibration_id MUST fail closed with BOBCAT_ERR_CALIBRATION!
        {
            bobcat_verify_policy_t pol_bcell{};
            CHECK(bobcat_verify_policy_init(&pol_bcell, sizeof(pol_bcell)) == BOBCAT_OK);
            pol_bcell.tail_mode = BOBCAT_TAIL_CELL;
            pol_bcell.fa_bits = 24u;
            pol_bcell.odds_bits = 20u;
            pol_bcell.looks = 12u;
            pol_bcell.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(
                bobcat::verify::make_vara_hf_bulk_cell_tag(vp.k, vp.rate, 1u, 1u), &pol_bcell);
            CHECK(pol_bcell.calibration_id != 0u);

            int16_t ref128[128];
            for (int i = 0; i < 128; ++i) ref128[i] = 3200;

            bobcat_vara_state_t *st_c = nullptr;
            CHECK(bobcat_vara_hf_init(&ctx, &vp, { st_mem, st_sz }, &st_c) == BOBCAT_OK);
            bobcat_rx_t brx64{ &pol_bcell, { dllrs, 512u, 16u, 0u }, { ref128, 64u, 16u, 0u } };
            CHECK(bobcat_vara_hf_combine(&ctx, st_c, &rnd, &brx64, ws) == BOBCAT_OK);
            CHECK(bobcat_vara_hf_decode(&ctx, st_c, ws, { guard, 22u }, &rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
            // R3-P0-03: 8-bit Q3 round combined into HARQ state MUST fail closed on BOBCAT_TAIL_CELL decode!
            CHECK(bobcat_vara_hf_init(&ctx, &vp, { st_mem, st_sz }, &st_c) == BOBCAT_OK);
            int8_t dllrs_q3[512];
            for (int i = 0; i < 512; ++i) dllrs_q3[i] = (dllrs[i] < 0) ? int8_t{-100} : int8_t{100};
            bobcat_rx_t brx_q3{ &pol_bcell, { dllrs_q3, 512u, 8u, 0u }, { ref128, 128u, 16u, 0u } };
            CHECK(bobcat_vara_hf_combine(&ctx, st_c, &rnd, &brx_q3, ws) == BOBCAT_OK);
            CHECK(bobcat_vara_hf_decode(&ctx, st_c, ws, { guard, 22u }, &rep) == BOBCAT_ERR_CALIBRATION);

            CHECK(bobcat_vara_hf_init(&ctx, &vp, { st_mem, st_sz }, &st_c) == BOBCAT_OK);
            bobcat_rx_t brx128{ &pol_bcell, { dllrs, 512u, 16u, 0u }, { ref128, 128u, 16u, 0u } };
            CHECK(bobcat_vara_hf_combine(&ctx, st_c, &rnd, &brx128, ws) == BOBCAT_OK);
            uint8_t dec_ok[22] = {};
            CHECK(bobcat_vara_hf_decode(&ctx, st_c, ws, { dec_ok, 22u }, &rep) == BOBCAT_OK);
            CHECK(memcmp(dec_ok, pay, 22u) == 0);

            bobcat_round_t rnd_rep0 = rnd;
            rnd_rep0.repeat = 1u;
            CHECK(bobcat_vara_hf_combine(&ctx, st_c, &rnd_rep0, &brx128, ws) == BOBCAT_OK);
            CHECK(bobcat_vara_hf_decode(&ctx, st_c, ws, { guard, 22u }, &rep) == BOBCAT_ERR_CALIBRATION);
        }

        free(st_mem);
    }

    free(ws_mem);
    printf("PASS: test_vara_hf_kat (BHF1 control/RV0/RV1/ACK KATs, 5 SHA-256 digests, PROT_READ VTC & 8T stress)\n");
    return 0;
}
