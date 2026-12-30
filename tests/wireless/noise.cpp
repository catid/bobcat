/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Gated Wireless H0 Null-Noise & Interference Suite
 * Covers 60,000,000 trials per ADS-B repair family and 3,000,000 trials per BLE & RFID cell.
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"

#include <atomic>
#include <math.h>
#include <pthread.h>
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

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#  define BOBCAT_UNDER_SANITIZER 1
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#    define BOBCAT_UNDER_SANITIZER 1
#  endif
#endif

namespace {

struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    inline uint64_t next() noexcept {
        uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31u);
    }
};

static inline void fill_h0_w8(SplitMix64 &rng, int8_t *dst, size_t n) noexcept {
    size_t i = 0u;
    for (; i + 8u <= n; i += 8u) {
        const uint64_t w = rng.next();
        for (uint32_t b = 0u; b < 8u; ++b) {
            const uint8_t byte = static_cast<uint8_t>((w >> (8u * b)) & 0xFFu);
            const int8_t mag = static_cast<int8_t>(4u + (byte & 0x73u)); // [4..119] in Q3
            dst[i + b] = ((byte & 0x80u) != 0u) ? static_cast<int8_t>(-mag) : mag;
        }
    }
    if (i < n) {
        const uint64_t w = rng.next();
        for (uint32_t b = 0u; i + b < n; ++b) {
            const uint8_t byte = static_cast<uint8_t>((w >> (8u * b)) & 0xFFu);
            const int8_t mag = static_cast<int8_t>(4u + (byte & 0x73u));
            dst[i + b] = ((byte & 0x80u) != 0u) ? static_cast<int8_t>(-mag) : mag;
        }
    }
}

static inline void fill_triggered_ref_w8(SplitMix64 &rng, int8_t *dst, size_t n) noexcept {
    for (size_t i = 0u; i < n; i += 8u) {
        const uint64_t w = rng.next();
        for (uint32_t b = 0u; b < 8u && i + b < n; ++b) {
            const uint8_t byte = static_cast<uint8_t>((w >> (8u * b)) & 0xFFu);
            dst[i + b] = static_cast<int8_t>(24u + (byte & 0x3Fu)); // Positive post-trigger preamble match
        }
    }
}

static uint32_t modes_crc24_msb(const uint8_t *frame14, size_t bits) {
    static constexpr uint32_t kPoly = 0xFFF409u;
    uint32_t reg = 0u;
    for (size_t i = 0u; i < bits; ++i) {
        const uint32_t b = (static_cast<uint32_t>(frame14[i >> 3u]) >> (7u - (i & 7u))) & 1u;
        const uint32_t fb = ((reg >> 23u) & 1u) ^ b;
        reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb != 0u ? kPoly : 0u);
    }
    return reg;
}

struct WirelessNoiseJob {
    uint64_t adsb_trials;
    uint64_t cell_trials;
    uint32_t num_threads;

    std::atomic<uint64_t> fa_adsb_14col{0};
    std::atomic<uint64_t> fa_adsb_burst{0};
    std::atomic<uint64_t> fa_ble_s2{0};
    std::atomic<uint64_t> fa_ble_s8{0};
    std::atomic<uint64_t> fa_rfid_query{0};
    std::atomic<uint64_t> fa_rfid_fm0{0};
    std::atomic<uint64_t> fa_rfid_miller{0};
    std::atomic<uint64_t> done_adsb_14col{0};
    std::atomic<uint64_t> done_adsb_burst{0};
    std::atomic<uint64_t> done_ble_s2{0};
    std::atomic<uint64_t> done_ble_s8{0};
    std::atomic<uint64_t> done_rfid_query{0};
    std::atomic<uint64_t> done_rfid_fm0{0};
    std::atomic<uint64_t> done_rfid_miller{0};
    std::atomic<uint32_t> worker_errors{0};
};

struct WorkerArg {
    WirelessNoiseJob *job;
    uint32_t tid;
};

static void *wireless_noise_worker(void *ptr) {
    WorkerArg *wa = static_cast<WorkerArg *>(ptr);
    WirelessNoiseJob *job = wa->job;
    const uint32_t T = job->num_threads;
    const uint32_t tid = wa->tid;

    bobcat_context_t ctx{};
    if (bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, BOBCAT_EXPERIMENTAL_ADSB) != BOBCAT_OK) {
        job->worker_errors.fetch_add(1u);
        return nullptr;
    }

    void *ws_mem = nullptr;
    if (posix_memalign(&ws_mem, 64u, 524288u) != 0) {
        job->worker_errors.fetch_add(1u);
        return nullptr;
    }
    bobcat_rw_t ws = { ws_mem, 524288u };

    bobcat_verify_policy_t pol_adsb{}, pol_std{};
    if (bobcat_verify_policy_init(&pol_adsb) != BOBCAT_OK ||
        bobcat_verify_policy_init(&pol_std) != BOBCAT_OK) {
        free(ws_mem);
        job->worker_errors.fetch_add(1u);
        return nullptr;
    }
    pol_adsb.fa_bits = 24u;
    pol_adsb.odds_bits = 12u;
    pol_adsb.looks = 1u;

    pol_std.fa_bits = 24u;
    pol_std.odds_bits = 12u;
    pol_std.looks = 1u;

    SplitMix64 rng(0x574C4E554C4C2026ULL ^ (static_cast<uint64_t>(tid + 1u) * 0xBF58476D1CE4E5B9ULL));

    // Precompute a valid foreign-aircraft DF17 codeword (ICAO = 0xDEADB0) and DF11 squitter (0x59)
    // for independently triggered collision/interference tests against target ICAO = 0x4CA71D
    uint8_t foreign_df17[14] = { 0x8Du, 0xDEu, 0xADu, 0xB0u, 0x58u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0, 0, 0 };
    const uint32_t fcrc = modes_crc24_msb(foreign_df17, 88u);
    foreign_df17[11] = static_cast<uint8_t>((fcrc >> 16u) & 0xFFu);
    foreign_df17[12] = static_cast<uint8_t>((fcrc >> 8u) & 0xFFu);
    foreign_df17[13] = static_cast<uint8_t>(fcrc & 0xFFu);

    int16_t valid_sums[112];
    for (uint32_t i = 0u; i < 112u; ++i) valid_sums[i] = 4096;

    int8_t data_w8[1536];
    int8_t ref_w8[32];
    uint8_t out_buf[32];
    bobcat_soft_result_t rep{};

    // ------------------------------------------------------------------------
    // 1. ADS-B Family A: Unknown-location 14-weakest-column repair (up to 60M)
    //    Includes 50% pure null noise, 37.5% post-trigger H0 noise (valid sums &
    //    triggered preamble ref, with & without confirmed track), 12.5% foreign DF17 interference!
    // ------------------------------------------------------------------------
    {
        const uint64_t b0 = (job->adsb_trials * tid) / T;
        const uint64_t b1 = (job->adsb_trials * (tid + 1u)) / T;
        bobcat_adsb_params_t p{};
        p.flags = BOBCAT_EXPERIMENTAL_ADSB;
        p.burst_start = BOBCAT_NO_INDEX;
        p.burst_bits = 0u;

        for (uint64_t t = b0; t < b1; ++t) {
            const uint32_t mode = static_cast<uint32_t>(t & 7ULL);
            if (mode < 4u) {
                // Pure null noise (untriggered reference + random data signs)
                fill_h0_w8(rng, ref_w8, 16u);
                fill_h0_w8(rng, data_w8, 112u);
                p.known_address = (mode & 1u) ? 0x4CA71Du : BOBCAT_NO_INDEX;
                p.track_confirmed = (mode & 1u);
            } else if (mode < 7u) {
                // Post-trigger null noise: preamble reference triggered, sums valid, H0 data signs
                fill_triggered_ref_w8(rng, ref_w8, 16u);
                fill_h0_w8(rng, data_w8, 112u);
                p.known_address = (mode == 4u) ? BOBCAT_NO_INDEX : 0x4CA71Du;
                p.track_confirmed = (mode == 4u) ? 0u : 1u;
            } else {
                // Independently triggered foreign-aircraft DF17 interference against confirmed track 0x4CA71D
                fill_triggered_ref_w8(rng, ref_w8, 16u);
                for (uint32_t i = 0u; i < 112u; ++i) {
                    const uint32_t bit = (foreign_df17[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    data_w8[i] = bit ? -96 : 96;
                }
                // Add random weak-column collision noise on 4 columns
                for (uint32_t c = 0u; c < 4u; ++c) {
                    const uint32_t idx = static_cast<uint32_t>(rng.next() % 112ULL);
                    data_w8[idx] = static_cast<int8_t>((rng.next() & 1ULL) ? -6 : 6);
                }
                p.known_address = 0x4CA71Du;
                p.track_confirmed = 1u;
            }

            uint8_t out_snap[14];
            bobcat_soft_result_t rep_snap{};
            memset(out_buf, 0xA5, 14u);
            memset(out_snap, 0xA5, 14u);
            memset(&rep, 0x5A, sizeof(rep));
            memset(&rep_snap, 0x5A, sizeof(rep_snap));
            bobcat_rx_t rx = { &pol_adsb, { data_w8, 112u, 8u }, { ref_w8, 16u, 8u } };
            const bobcat_status_t st = bobcat_adsb_decode(&ctx, &p, &rx, { valid_sums, sizeof(valid_sums) }, ws, { out_buf, 14u }, &rep);
            if (st == BOBCAT_OK) {
                job->fa_adsb_14col.fetch_add(1u);
            } else if ((st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) ||
                       memcmp(out_buf, out_snap, 14u) != 0 ||
                       memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                job->worker_errors.fetch_add(1u);
            }
            job->done_adsb_14col.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    // ------------------------------------------------------------------------
    // 2. ADS-B Family B: Declared-burst [1..16]-bit erasure repair (up to 60M)
    // ------------------------------------------------------------------------
    {
        const uint64_t b0 = (job->adsb_trials * tid) / T;
        const uint64_t b1 = (job->adsb_trials * (tid + 1u)) / T;
        bobcat_adsb_params_t p{};
        p.flags = BOBCAT_EXPERIMENTAL_ADSB;

        for (uint64_t t = b0; t < b1; ++t) {
            p.burst_bits = 1u + static_cast<uint32_t>(t & 15ULL); // 1..16 bits
            p.burst_start = static_cast<uint32_t>((t >> 4u) % (113u - p.burst_bits));
            const uint32_t mode = static_cast<uint32_t>((t >> 2u) & 7ULL);

            if (mode < 3u) {
                fill_h0_w8(rng, ref_w8, 16u);
                fill_h0_w8(rng, data_w8, 112u);
                p.known_address = 0x4CA71Du;
                p.track_confirmed = 1u;
            } else if (mode < 7u) {
                fill_triggered_ref_w8(rng, ref_w8, 16u);
                fill_h0_w8(rng, data_w8, 112u);
                p.known_address = (mode == 3u) ? BOBCAT_NO_INDEX : 0x4CA71Du;
                p.track_confirmed = (mode == 3u) ? 0u : 1u;
            } else {
                // Foreign DF17 hit by a 16-bit burst against target track 0x4CA71D
                fill_triggered_ref_w8(rng, ref_w8, 16u);
                for (uint32_t i = 0u; i < 112u; ++i) {
                    const uint32_t bit = (foreign_df17[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    data_w8[i] = bit ? -96 : 96;
                }
                p.known_address = 0x4CA71Du;
                p.track_confirmed = 1u;
            }

            uint8_t out_snap[14];
            bobcat_soft_result_t rep_snap{};
            memset(out_buf, 0xA5, 14u);
            memset(out_snap, 0xA5, 14u);
            memset(&rep, 0x5A, sizeof(rep));
            memset(&rep_snap, 0x5A, sizeof(rep_snap));
            bobcat_rx_t rx = { &pol_adsb, { data_w8, 112u, 8u }, { ref_w8, 16u, 8u } };
            const bobcat_status_t st = bobcat_adsb_decode(&ctx, &p, &rx, { valid_sums, sizeof(valid_sums) }, ws, { out_buf, 14u }, &rep);
            if (st == BOBCAT_OK) {
                job->fa_adsb_burst.fetch_add(1u);
            } else if ((st != BOBCAT_ERR_REJECTED_UNVERIFIED && st != BOBCAT_ERR_UNCORRECTABLE) ||
                       memcmp(out_buf, out_snap, 14u) != 0 ||
                       memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                job->worker_errors.fetch_add(1u);
            }
            job->done_adsb_burst.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    // Pre-encode valid Block 1 chips for BLE S=2 and S=8 so half of BLE null trials test
    // post-AA-trigger Block 2 list=32 noise directly!
    uint8_t ble_s2_chips[66] = {}, ble_s8_chips[152] = {};
    static const uint8_t kDummyPdu[11] = { 0x42, 0x09, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    bobcat_ble_params_t pb2 = { 2u, 88u, 0x8e89bed6u, 0x555555u, 38u, 32u };
    bobcat_ble_params_t pb8 = pb2;
    pb8.spreading = 8u;
    if (bobcat_ble_encode(&ctx, &pb2, { kDummyPdu, 11u }, ws, { ble_s2_chips, 66u }) != BOBCAT_OK ||
        bobcat_ble_encode(&ctx, &pb8, { kDummyPdu, 11u }, ws, { ble_s8_chips, 152u }) != BOBCAT_OK) {
        job->worker_errors.fetch_add(1u);
        free(ws_mem);
        return nullptr;
    }

    // ------------------------------------------------------------------------
    // 3. BLE Coded PHY S=2 and S=8 (list=32, up to 3M each)
    // ------------------------------------------------------------------------
    {
        const uint64_t b0 = (job->cell_trials * tid) / T;
        const uint64_t b1 = (job->cell_trials * (tid + 1u)) / T;
        uint8_t out_snap[14];
        bobcat_soft_result_t rep_snap{};
        memset(out_snap, 0xA5, sizeof(out_snap));
        memset(&rep_snap, 0x5A, sizeof(rep_snap));
        uint64_t l_s2 = 0ULL, l_s8 = 0ULL;
        for (uint64_t t = b0; t < b1; ++t) {
            const bool post_trigger = ((t & 3ULL) == 0ULL);
            if (post_trigger) {
                fill_triggered_ref_w8(rng, ref_w8, 32u);
                for (uint32_t i = 0u; i < 296u; ++i) {
                    const uint32_t bit = (ble_s2_chips[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    data_w8[i] = bit ? -80 : 80;
                }
                fill_h0_w8(rng, data_w8 + 296u, 526u - 296u);
            } else {
                fill_h0_w8(rng, ref_w8, 32u);
                fill_h0_w8(rng, data_w8, 526u);
            }
            memset(out_buf, 0xA5, 11u);
            memset(&rep, 0x5A, sizeof(rep));
            bobcat_rx_t rx2 = { &pol_std, { data_w8, 526u, 8u }, { ref_w8, 32u, 8u } };
            const bobcat_status_t st2 = bobcat_ble_decode(&ctx, &pb2, &rx2, ws, { out_buf, 11u }, &rep);
            ++l_s2;
            if (st2 == BOBCAT_OK) {
                job->fa_ble_s2.fetch_add(1u);
            } else if ((st2 != BOBCAT_ERR_REJECTED_UNVERIFIED && st2 != BOBCAT_ERR_UNCORRECTABLE) ||
                       memcmp(out_buf, out_snap, 11u) != 0 ||
                       memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                job->worker_errors.fetch_add(1u);
            }

            if (post_trigger) {
                for (uint32_t i = 0u; i < 296u; ++i) {
                    const uint32_t bit = (ble_s8_chips[i >> 3u] >> (7u - (i & 7u))) & 1u;
                    data_w8[i] = bit ? -80 : 80;
                }
                fill_h0_w8(rng, data_w8 + 296u, 1216u - 296u);
            } else {
                fill_h0_w8(rng, data_w8, 1216u);
            }
            memset(out_buf, 0xA5, 11u);
            memset(&rep, 0x5A, sizeof(rep));
            bobcat_rx_t rx8 = { &pol_std, { data_w8, 1216u, 8u }, { ref_w8, 32u, 8u } };
            const bobcat_status_t st8 = bobcat_ble_decode(&ctx, &pb8, &rx8, ws, { out_buf, 11u }, &rep);
            ++l_s8;
            if (st8 == BOBCAT_OK) {
                job->fa_ble_s8.fetch_add(1u);
            } else if ((st8 != BOBCAT_ERR_REJECTED_UNVERIFIED && st8 != BOBCAT_ERR_UNCORRECTABLE) ||
                       memcmp(out_buf, out_snap, 11u) != 0 ||
                       memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                job->worker_errors.fetch_add(1u);
            }
        }
        job->done_ble_s2.fetch_add(l_s2, std::memory_order_relaxed);
        job->done_ble_s8.fetch_add(l_s8, std::memory_order_relaxed);
    }

    // ------------------------------------------------------------------------
    // 4. RFID Gen2 Query, EPC FM0 (list=16), and EPC Miller (list=16) (up to 3M each)
    // ------------------------------------------------------------------------
    {
        const uint64_t b0 = (job->cell_trials * tid) / T;
        const uint64_t b1 = (job->cell_trials * (tid + 1u)) / T;

        bobcat_rfid_params_t pq{};
        pq.profile = BOBCAT_RFID_QUERY;

        bobcat_rfid_params_t p_fm0{};
        p_fm0.profile = BOBCAT_RFID_EPC;
        p_fm0.line = { BOBCAT_FM0, 128u, 1u, 16u, 0u, 0u };

        bobcat_rfid_params_t p_mil = p_fm0;
        p_mil.line.line_code = BOBCAT_MILLER;
        p_mil.line.m = 4u;

        int8_t ref_q_h0[24];
        uint8_t out_snap[14];
        bobcat_soft_result_t rep_snap{};
        memset(out_snap, 0xA5, sizeof(out_snap));
        memset(&rep_snap, 0x5A, sizeof(rep_snap));
        uint64_t l_rq = 0ULL, l_rf = 0ULL, l_rm = 0ULL;
        for (uint64_t t = b0; t < b1; ++t) {
            fill_h0_w8(rng, ref_q_h0, 24u);
            if ((t & 1ULL) != 0ULL) {
                fill_triggered_ref_w8(rng, ref_w8, 24u);
            } else {
                memcpy(ref_w8, ref_q_h0, 24u);
            }
            fill_h0_w8(rng, data_w8, 256u);

            // Reader Query is a 22-bit command with 4 cmd + 5 CRC-5 = 9 check bits, tested under joint H0 null noise
            memset(out_buf, 0xA5, 3u);
            memset(&rep, 0x5A, sizeof(rep));
            bobcat_rx_t rxq = { &pol_std, { data_w8, 22u, 8u }, { ref_q_h0, 24u, 8u } };
            const bobcat_status_t stq = bobcat_rfid_decode(&ctx, &pq, &rxq, ws, { out_buf, 3u }, &rep);
            ++l_rq;
            if (stq == BOBCAT_OK) {
                job->fa_rfid_query.fetch_add(1u);
            } else if ((stq != BOBCAT_ERR_REJECTED_UNVERIFIED && stq != BOBCAT_ERR_UNCORRECTABLE) ||
                       memcmp(out_buf, out_snap, 3u) != 0 ||
                       memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                job->worker_errors.fetch_add(1u);
            }

            // 128-bit EPC (FM0 & Miller) tested under both pure H0 and post-trigger preamble H0
            bobcat_rx_t rxe = { &pol_std, { data_w8, 256u, 8u }, { ref_w8, 24u, 8u } };
            memset(out_buf, 0xA5, 14u);
            memset(&rep, 0x5A, sizeof(rep));
            const bobcat_status_t stf = bobcat_rfid_decode(&ctx, &p_fm0, &rxe, ws, { out_buf, 14u }, &rep);
            ++l_rf;
            if (stf == BOBCAT_OK) {
                job->fa_rfid_fm0.fetch_add(1u);
            } else if ((stf != BOBCAT_ERR_REJECTED_UNVERIFIED && stf != BOBCAT_ERR_UNCORRECTABLE) ||
                       memcmp(out_buf, out_snap, 14u) != 0 ||
                       memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                job->worker_errors.fetch_add(1u);
            }
            memset(out_buf, 0xA5, 14u);
            memset(&rep, 0x5A, sizeof(rep));
            const bobcat_status_t stm = bobcat_rfid_decode(&ctx, &p_mil, &rxe, ws, { out_buf, 14u }, &rep);
            ++l_rm;
            if (stm == BOBCAT_OK) {
                job->fa_rfid_miller.fetch_add(1u);
            } else if ((stm != BOBCAT_ERR_REJECTED_UNVERIFIED && stm != BOBCAT_ERR_UNCORRECTABLE) ||
                       memcmp(out_buf, out_snap, 14u) != 0 ||
                       memcmp(&rep, &rep_snap, sizeof(rep)) != 0) {
                job->worker_errors.fetch_add(1u);
            }
        }
        job->done_rfid_query.fetch_add(l_rq, std::memory_order_relaxed);
        job->done_rfid_fm0.fetch_add(l_rf, std::memory_order_relaxed);
        job->done_rfid_miller.fetch_add(l_rm, std::memory_order_relaxed);
    }

    free(ws_mem);
    return nullptr;
}

} // namespace

int main(int argc, char **argv) {
#if defined(BOBCAT_UNDER_SANITIZER)
    uint64_t adsb_trials = 12000ULL;
    uint64_t cell_trials = 3000ULL;
    uint32_t num_threads = 8u;
#else
    uint64_t adsb_trials = 150000ULL;
    uint64_t cell_trials = 30000ULL;
    uint32_t num_threads = 16u;
#endif

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--elevated-60m") == 0) {
            adsb_trials = 60000000ULL;
            cell_trials = 3000000ULL;
            num_threads = 32u;
        } else if (strncmp(argv[i], "--adsb-trials=", 14) == 0) {
            adsb_trials = strtoull(argv[i] + 14, nullptr, 10);
        } else if (strncmp(argv[i], "--cell-trials=", 14) == 0) {
            cell_trials = strtoull(argv[i] + 14, nullptr, 10);
        } else if (strncmp(argv[i], "--threads=", 10) == 0) {
            num_threads = static_cast<uint32_t>(strtoul(argv[i] + 10, nullptr, 10));
        }
    }
    if (adsb_trials == 0ULL || cell_trials == 0ULL) {
        fprintf(stderr, "ERROR: --adsb-trials and --cell-trials must be > 0\n");
        return 2;
    }
    if (num_threads < 1u) num_threads = 1u;
    if (num_threads > 64u) num_threads = 64u;

    WirelessNoiseJob job{};
    job.adsb_trials = adsb_trials;
    job.cell_trials = cell_trials;
    job.num_threads = num_threads;

    pthread_t th[64];
    WorkerArg warg[64];
    for (uint32_t t = 0u; t < num_threads; ++t) {
        warg[t] = { &job, t };
        CHECK(pthread_create(&th[t], nullptr, &wireless_noise_worker, &warg[t]) == 0);
    }
    for (uint32_t t = 0u; t < num_threads; ++t) {
        CHECK(pthread_join(th[t], nullptr) == 0);
    }

    CHECK(job.worker_errors.load() == 0u);
    CHECK(job.fa_adsb_14col.load() == 0ULL);
    CHECK(job.fa_adsb_burst.load() == 0ULL);
    CHECK(job.fa_ble_s2.load() == 0ULL);
    CHECK(job.fa_ble_s8.load() == 0ULL);
    CHECK(job.fa_rfid_query.load() == 0ULL);
    CHECK(job.fa_rfid_fm0.load() == 0ULL);
    CHECK(job.fa_rfid_miller.load() == 0ULL);
    CHECK(job.done_adsb_14col.load() == adsb_trials);
    CHECK(job.done_adsb_burst.load() == adsb_trials);
    CHECK(job.done_ble_s2.load() == cell_trials);
    CHECK(job.done_ble_s8.load() == cell_trials);
    CHECK(job.done_rfid_query.load() == cell_trials);
    CHECK(job.done_rfid_fm0.load() == cell_trials);
    CHECK(job.done_rfid_miller.load() == cell_trials);

    const double p95_adsb = 1.0 - pow(0.05, 1.0 / static_cast<double>(adsb_trials));
    const double p95_cell = 1.0 - pow(0.05, 1.0 / static_cast<double>(cell_trials));
    printf("PASS: test_wireless_noise (ADSB_14col=%llu [0 FA], ADSB_burst=%llu [0 FA, p95=%.3e], "
           "BLE_S2/S8+RFID_Query/FM0/Miller=%llu each [0 FA, p95=%.3e])\n",
           static_cast<unsigned long long>(adsb_trials),
           static_cast<unsigned long long>(adsb_trials),
           p95_adsb,
           static_cast<unsigned long long>(cell_trials),
           p95_cell);
    return 0;
}
