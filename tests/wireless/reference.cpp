/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Wireless Reference Oracles & Algebraic Certificates
 * Exhaustive verification of Mode-S [112, 88, 6] Theorems 25-30 & 48,
 * BLE Coded PHY CRC/Whitening, and FM0/Miller Exact MLSE (Theorem 53).
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"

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

static uint32_t modes_crc24_ref(const uint8_t *frame14, size_t bits) {
    static constexpr uint32_t kPoly = 0xFFF409u;
    uint32_t reg = 0u;
    for (size_t i = 0u; i < bits; ++i) {
        const uint32_t b = bit_get_msb(frame14, i);
        const uint32_t fb = ((reg >> 23u) & 1u) ^ b;
        reg = ((reg << 1u) & 0xFFFFFFu) ^ (fb != 0u ? kPoly : 0u);
    }
    return reg;
}

static int cmp_u32(const void *a, const void *b) {
    const uint32_t va = *static_cast<const uint32_t *>(a);
    const uint32_t vb = *static_cast<const uint32_t *>(b);
    return (va > vb) - (va < vb);
}

static uint32_t gf2_rank24(const uint32_t *cols, uint32_t m) {
    uint32_t rows[24];
    for (uint32_t r = 0u; r < 24u; ++r) {
        uint32_t mask = 0u;
        for (uint32_t c = 0u; c < m; ++c) {
            mask |= (((cols[c] >> r) & 1u) << c);
        }
        rows[r] = mask;
    }
    uint32_t rank = 0u;
    for (uint32_t c = 0u; c < m && rank < 24u; ++c) {
        uint32_t piv = 24u;
        for (uint32_t r = rank; r < 24u; ++r) {
            if (((rows[r] >> c) & 1u) != 0u) {
                piv = r;
                break;
            }
        }
        if (piv == 24u) continue;
        const uint32_t tmp = rows[rank];
        rows[rank] = rows[piv];
        rows[piv] = tmp;
        for (uint32_t r = rank + 1u; r < 24u; ++r) {
            if (((rows[r] >> c) & 1u) != 0u) {
                rows[r] ^= rows[rank];
            }
        }
        ++rank;
    }
    return rank;
}

static int verify_modes_theorems() {
    static constexpr uint32_t kGen = 0x1FFF409u;

    // Theorem 25 (mode_s_even_weight): generator popcount == 16 (even -> g(1) = 0 over F2)
    CHECK(__builtin_popcount(kGen) == 16);

    // Compute S(e) = x^e mod 0x1fff409 for e = 0..111
    uint32_t S[112];
    uint32_t cur = 1u;
    for (uint32_t e = 0u; e < 112u; ++e) {
        S[e] = cur;
        CHECK(cur != 0u && cur < (1u << 24u));
        cur <<= 1u;
        if ((cur & (1u << 24u)) != 0u) {
            cur ^= kGen;
        }
    }

    // Verify S(e) matches direct MSB-first polynomial remainder mod 0x1fff409 on single-bit 112-bit frames
    for (uint32_t i = 0u; i < 112u; ++i) {
        uint8_t f[14] = {};
        bit_set_msb(f, i, 1u);
        uint32_t poly_rem = 0u;
        for (uint32_t j = 0u; j < 112u; ++j) {
            poly_rem = (poly_rem << 1u) | bit_get_msb(f, j);
            if ((poly_rem & (1u << 24u)) != 0u) poly_rem ^= kGen;
        }
        CHECK(poly_rem == S[111u - i]);
    }

    // Theorem 26 (mode_s_pair_injective): 112 distinct nonzero singletons,
    // 6,216 distinct nonzero unordered pair XORs
    for (uint32_t i = 0u; i < 112u; ++i) {
        for (uint32_t j = i + 1u; j < 112u; ++j) {
            CHECK(S[i] != S[j]);
        }
    }
    uint32_t pairs[6216];
    uint32_t pcnt = 0u;
    for (uint32_t i = 0u; i < 112u; ++i) {
        for (uint32_t j = i + 1u; j < 112u; ++j) {
            pairs[pcnt++] = S[i] ^ S[j];
        }
    }
    CHECK(pcnt == 6216u);
    qsort(pairs, pcnt, sizeof(uint32_t), &cmp_u32);
    CHECK(pairs[0] != 0u);
    for (uint32_t k = 1u; k < pcnt; ++k) {
        CHECK(pairs[k - 1u] < pairs[k]);
    }

    // Theorem 28 (mode_s_weight_six): explicit weight-6 witness {0, 1, 34, 57, 81, 107}
    static constexpr uint32_t kWit[6] = { 0u, 1u, 34u, 57u, 81u, 107u };
    uint32_t wit_syn = 0u;
    uint8_t wit_frame[14] = {};
    for (uint32_t k = 0u; k < 6u; ++k) {
        wit_syn ^= S[kWit[k]];
        bit_set_msb(wit_frame, 111u - kWit[k], 1u);
    }
    CHECK(wit_syn == 0u);
    CHECK(modes_crc24_ref(wit_frame, 112u) == 0u);

    // Theorem 29 (mode_s_dmin_six): bucket all 227,920 unordered triples ->
    // 225,685 occupied residues, 2,240 unordered collisions -> A_6 = 2,240 / 10 = 224
    uint16_t *hist = static_cast<uint16_t *>(calloc(1u << 24u, sizeof(uint16_t)));
    CHECK(hist != nullptr);
    uint32_t num_triples = 0u;
    for (uint32_t i = 0u; i < 112u; ++i) {
        const uint32_t si = S[i];
        for (uint32_t j = i + 1u; j < 112u; ++j) {
            const uint32_t sij = si ^ S[j];
            for (uint32_t k = j + 1u; k < 112u; ++k) {
                ++hist[sij ^ S[k]];
                ++num_triples;
            }
        }
    }
    CHECK(num_triples == 227920u);
    CHECK(hist[0] == 0u); // Direct check: zero weight-3 codewords!

    uint32_t occupied = 0u;
    uint64_t collisions = 0ULL;
    for (uint32_t s = 0u; s < (1u << 24u); ++s) {
        const uint32_t c = hist[s];
        if (c > 0u) {
            ++occupied;
            collisions += (static_cast<uint64_t>(c) * (c - 1u)) / 2ULL;
        }
    }
    free(hist);
    CHECK(occupied == 225685u);
    CHECK(collisions == 2240ULL);
    CHECK((collisions / 10ULL) == 224ULL);

    // Theorem 30 (mode_s_three_error_ambiguity): received word at {0, 1, 34} has
    // Hamming distance 3 from both all-zero codeword and wit_frame codeword
    uint8_t zero_frame[14] = {};
    uint8_t rx_ambig[14] = {};
    for (uint32_t k = 0u; k < 3u; ++k) {
        bit_set_msb(rx_ambig, 111u - kWit[k], 1u);
    }
    CHECK(modes_crc24_ref(zero_frame, 112u) == 0u);
    CHECK(modes_crc24_ref(wit_frame, 112u) == 0u);
    uint32_t d0 = 0u, d1 = 0u;
    for (uint32_t b = 0u; b < 14u; ++b) {
        d0 += static_cast<uint32_t>(__builtin_popcount(rx_ambig[b] ^ zero_frame[b]));
        d1 += static_cast<uint32_t>(__builtin_popcount(rx_ambig[b] ^ wit_frame[b]));
    }
    CHECK(d0 == 3u && d1 == 3u);

    // Theorem 48: contiguous burst of length L in 1..24 has full column rank == L everywhere
    uint32_t h_air[112];
    for (uint32_t j = 0u; j < 112u; ++j) {
        h_air[j] = S[111u - j];
    }
    for (uint32_t L = 1u; L <= 24u; ++L) {
        for (uint32_t st = 0u; st + L <= 112u; ++st) {
            CHECK(gf2_rank24(&h_air[st], L) == L);
        }
    }
    return 0;
}

static int verify_ble_kat_oracle() {
    // Section 3.8 BLE Coded PHY fixture:
    // channel = 38, crc_init = 0x555555, PDU = 42 09 a6 a5 a4 a3 a2 c1 01 02 03
    // Packed chronological CRC = b52dd7
    // Whitened PDU+CRC = 293347a1bfbec27258e535f7f3a5
    static const uint8_t kPdu[11] = {
        0x42, 0x09, 0xa6, 0xa5, 0xa4, 0xa3, 0xa2, 0xc1, 0x01, 0x02, 0x03
    };

    // Serialize each PDU octet LSB-first into chronological bit stream (MSB-packed)
    uint8_t chron[14] = {};
    for (uint32_t b = 0u; b < 11u; ++b) {
        for (uint32_t k = 0u; k < 8u; ++k) {
            bit_set_msb(chron, 8u * b + k, (kPdu[b] >> k) & 1u);
        }
    }

    // BLE CRC-24: polynomial 0x00065b, seed 0x555555, append bits 23..0
    uint32_t crc = 0x555555u;
    for (uint32_t i = 0u; i < 88u; ++i) {
        const uint32_t bit = bit_get_msb(chron, i);
        const uint32_t fb = ((crc >> 23u) & 1u) ^ bit;
        crc = ((crc << 1u) & 0xFFFFFFu) ^ (fb != 0u ? 0x00065Bu : 0u);
    }
    CHECK(crc == 0xB52DD7u);
    chron[11] = static_cast<uint8_t>((crc >> 16u) & 0xFFu);
    chron[12] = static_cast<uint8_t>((crc >> 8u) & 0xFFu);
    chron[13] = static_cast<uint8_t>(crc & 0xFFu);

    // BLE Whitening: w = 0x40 + channel (38 -> 0x66)
    uint32_t w = 0x40u + 38u;
    uint8_t whitened[14] = {};
    for (uint32_t i = 0u; i < 112u; ++i) {
        const uint32_t wb = w & 1u;
        bit_set_msb(whitened, i, bit_get_msb(chron, i) ^ wb);
        w = (w >> 1u) ^ (wb * 0x44u);
    }
    static const uint8_t kExpWhitened[14] = {
        0x29, 0x33, 0x47, 0xa1, 0xbf, 0xbe, 0xc2, 0x72, 0x58, 0xe5, 0x35, 0xf7, 0xf3, 0xa5
    };
    CHECK(memcmp(whitened, kExpWhitened, 14u) == 0);
    return 0;
}

static int verify_line_code_mlse_oracle() {
    // Theorem 53: 2-state FM0 and 4-state Miller DP Viterbi exactly equals
    // brute-force enumeration over all 2^8 = 256 messages on signed half-symbol LLRs
    uint64_t rng = 0x53A91C47E20B8DF1ULL;
    auto next_i16 = [&]() -> int16_t {
        rng ^= rng >> 12u;
        rng ^= rng << 25u;
        rng ^= rng >> 27u;
        const uint64_t v = rng * 0x2545F4914F6CDD1DULL;
        return static_cast<int16_t>((static_cast<int32_t>(v & 2047u)) - 1024);
    };

    for (uint32_t mode = 0u; mode < 2u; ++mode) { // 0 = FM0, 1 = Miller
        const uint32_t num_states = (mode == 0u) ? 2u : 4u;
        for (uint32_t trial = 0u; trial < 200u; ++trial) {
            const uint32_t init_l = trial & 1u;
            const uint32_t init_p = (mode == 0u) ? 0u : ((trial >> 1u) & 1u);
            const uint32_t init_st = (mode == 0u) ? init_l : ((init_l << 1u) | init_p);

            int16_t llrs[16];
            for (uint32_t i = 0u; i < 16u; ++i) llrs[i] = next_i16();

            // Brute-force minimum disagreement over all 256 8-bit messages
            int32_t best_bf = 0x3FFFFFFF;
            for (uint32_t msg = 0u; msg < 256u; ++msg) {
                uint32_t l = init_l, p = init_p;
                int32_t dis = 0;
                for (uint32_t t = 0u; t < 8u; ++t) {
                    const uint32_t b = (msg >> (7u - t)) & 1u;
                    uint32_t a = 0u, d = 0u;
                    if (mode == 0u) {
                        a = l ^ 1u;
                        d = a ^ (1u - b);
                        l = d;
                    } else {
                        a = l ^ ((1u - p) & (1u - b));
                        d = a ^ b;
                        l = d;
                        p = b;
                    }
                    const int32_t l0 = llrs[2u * t];
                    const int32_t l1 = llrs[2u * t + 1u];
                    dis += (a == 0u) ? (l0 < 0 ? -l0 : 0) : (l0 > 0 ? l0 : 0);
                    dis += (d == 0u) ? (l1 < 0 ? -l1 : 0) : (l1 > 0 ? l1 : 0);
                }
                if (dis < best_bf) best_bf = dis;
            }

            // Dynamic programming Viterbi over 2 or 4 states
            int32_t dp[4] = { 0x3FFFFFFF, 0x3FFFFFFF, 0x3FFFFFFF, 0x3FFFFFFF };
            dp[init_st] = 0;
            for (uint32_t t = 0u; t < 8u; ++t) {
                int32_t ndp[4] = { 0x3FFFFFFF, 0x3FFFFFFF, 0x3FFFFFFF, 0x3FFFFFFF };
                const int32_t l0 = llrs[2u * t];
                const int32_t l1 = llrs[2u * t + 1u];
                for (uint32_t s = 0u; s < num_states; ++s) {
                    if (dp[s] >= 0x3FFFFFFF) continue;
                    for (uint32_t b = 0u; b < 2u; ++b) {
                        uint32_t a = 0u, d = 0u, ns = 0u;
                        if (mode == 0u) {
                            a = s ^ 1u;
                            d = a ^ (1u - b);
                            ns = d;
                        } else {
                            const uint32_t l = (s >> 1u) & 1u;
                            const uint32_t p = s & 1u;
                            a = l ^ ((1u - p) & (1u - b));
                            d = a ^ b;
                            ns = (d << 1u) | b;
                        }
                        const int32_t bm =
                            ((a == 0u) ? (l0 < 0 ? -l0 : 0) : (l0 > 0 ? l0 : 0)) +
                            ((d == 0u) ? (l1 < 0 ? -l1 : 0) : (l1 > 0 ? l1 : 0));
                        if (dp[s] + bm < ndp[ns]) ndp[ns] = dp[s] + bm;
                    }
                }
                memcpy(dp, ndp, sizeof(dp));
            }
            int32_t best_dp = 0x3FFFFFFF;
            for (uint32_t s = 0u; s < num_states; ++s) {
                if (dp[s] < best_dp) best_dp = dp[s];
            }
            CHECK(best_dp == best_bf);
        }
    }
    return 0;
}

} // namespace

int main() {
    if (verify_modes_theorems() != 0) return 1;
    if (verify_ble_kat_oracle() != 0) return 1;
    if (verify_line_code_mlse_oracle() != 0) return 1;
    printf("PASS: test_wireless_reference (Mode-S [112,88,6] A6=224, burst rank 1..24, BLE KAT, FM0/Miller MLSE)\n");
    return 0;
}
