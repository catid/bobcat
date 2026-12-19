/*
 * Bobcat (BOBCAT_1.0) — BHF1 / bobcat_vara_hf Mathematical & Construction Reference Tests
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"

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

static constexpr uint16_t kRefShifts[24][3] = {
    {206, 194, 102}, {204,  88, 135}, {171, 253,  96}, { 12, 111, 152},
    {246, 163,  90}, {132, 126, 161}, { 82, 124, 145}, {125,  27, 146},
    {206,  48, 171}, { 11, 145, 250}, { 99, 176, 120}, { 72,  80,  59},
    {185, 108, 149}, {216,  26,   6}, { 74, 252,  28}, {226, 111, 217},
    {153, 207,  28}, {165, 167, 192}, { 64, 216, 102}, { 97,  27, 104},
    { 89,  71, 247}, {174, 168, 100}, {128, 122, 192}, {155, 237, 172}
};
static constexpr uint8_t kRefOffsets[3][3] = { {0, 1, 3}, {0, 2, 5}, {0, 3, 7} };

static void gen_bhf1_ref_bytes(uint8_t seed, uint8_t out16[16]) {
    memset(out16, 0, 16u);
    uint32_t s = seed;
    for (uint32_t i = 0u; i < 128u; ++i) {
        const uint32_t b = s & 1u;
        if (b != 0u) {
            out16[i >> 3u] |= static_cast<uint8_t>(1u << (7u - (i & 7u)));
        }
        s = (s >> 1u) ^ (b * 0xB8u);
    }
}

// Verify Theorem 58 (no lifted 4-cycles, distinct weight-3 p[7] columns) and roadmap 6-cycle counts
static int check_qc_graph_properties() {
    static constexpr uint32_t kLifts[5] = { 128u, 256u, 512u, 1024u, 2048u };
    static constexpr uint32_t kExpected6Cycles[5] = { 18u, 8u, 2u, 1u, 0u };

    for (uint32_t li = 0u; li < 5u; ++li) {
        const uint32_t k = kLifts[li];
        const uint32_t Z = k >> 3u;

        // Build block adjacency: cell[r][c] in -1 (empty) or shift in 0..Z-1 (32 variable blocks: 0..7 sys, 8..31 par)
        int32_t cell[24][32];
        for (uint32_t r = 0u; r < 24u; ++r) {
            for (uint32_t c = 0u; c < 32u; ++c) {
                cell[r][c] = -1;
            }
            const uint8_t *d = kRefOffsets[r >> 3u];
            for (uint32_t j = 0u; j < 3u; ++j) {
                const uint32_t col = (r + d[j]) & 7u;
                cell[r][col] = static_cast<int32_t>(kRefShifts[r][j] % Z);
            }
            cell[r][8u + r] = 0;
            if (r > 0u) {
                cell[r][8u + r - 1u] = 0;
            }
        }

        // 1. Zero 4-cycles: for every pair r1 < r2 and c1 < c2 where all 4 cells present, (s[r1,c1]-s[r1,c2]-s[r2,c1]+s[r2,c2]) % Z != 0
        for (uint32_t r1 = 0u; r1 < 24u; ++r1) {
            for (uint32_t r2 = r1 + 1u; r2 < 24u; ++r2) {
                for (uint32_t c1 = 0u; c1 < 32u; ++c1) {
                    if (cell[r1][c1] < 0 || cell[r2][c1] < 0) continue;
                    for (uint32_t c2 = c1 + 1u; c2 < 32u; ++c2) {
                        if (cell[r1][c2] < 0 || cell[r2][c2] < 0) continue;
                        const int32_t diff = (cell[r1][c1] - cell[r1][c2] - cell[r2][c1] + cell[r2][c2]) % static_cast<int32_t>(Z);
                        CHECK(diff != 0);
                    }
                }
            }
        }

        // 2. Simple 6-cycles through 3 distinct block rows and 3 distinct block columns up to cyclic shift
        uint32_t six_cycles = 0u;
        for (uint32_t r0 = 0u; r0 < 24u; ++r0) {
            for (uint32_t r1 = r0 + 1u; r1 < 24u; ++r1) {
                for (uint32_t r2 = r1 + 1u; r2 < 24u; ++r2) {
                    const uint32_t rs[3] = { r0, r1, r2 };
                    for (uint32_t c0 = 0u; c0 < 32u; ++c0) {
                        for (uint32_t c1 = c0 + 1u; c1 < 32u; ++c1) {
                            for (uint32_t c2 = c1 + 1u; c2 < 32u; ++c2) {
                                const uint32_t cs[3] = { c0, c1, c2 };
                                // Two undirected 6-cycle orientations on K_{3,3}:
                                // Orientation A: (r0,c0)-(r0,c1)-(r1,c1)-(r1,c2)-(r2,c2)-(r2,c0)
                                // Orientation B: (r0,c0)-(r0,c2)-(r1,c2)-(r1,c1)-(r2,c1)-(r2,c0)
                                static constexpr uint8_t perms[6][3] = {
                                    {0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}
                                };
                                for (uint32_t pi = 0u; pi < 6u; ++pi) {
                                    const uint32_t a = cs[perms[pi][0]];
                                    const uint32_t b = cs[perms[pi][1]];
                                    const uint32_t c = cs[perms[pi][2]];
                                    if (cell[rs[0]][a] < 0 || cell[rs[0]][b] < 0 ||
                                        cell[rs[1]][b] < 0 || cell[rs[1]][c] < 0 ||
                                        cell[rs[2]][c] < 0 || cell[rs[2]][a] < 0) {
                                        continue;
                                    }
                                    const int32_t cyc =
                                        (cell[rs[0]][a] - cell[rs[0]][b] +
                                         cell[rs[1]][b] - cell[rs[1]][c] +
                                         cell[rs[2]][c] - cell[rs[2]][a]) % static_cast<int32_t>(Z);
                                    if (cyc == 0) {
                                        ++six_cycles;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        CHECK(six_cycles == kExpected6Cycles[li]);

        // 3. p[7] columns for all k systematic unit vectors have exact weight 3 and are pairwise distinct
        // Note: p[7, t] = sum_{r=0..7} sum_{j=0..2} u_{(r+d_j)%8, (t+s_{r,j})%Z}.
        // Since each of the 8 systematic blocks appears 3 times in r=0..7 (offsets {0,1,3}), each unit vector hits 3 positions in p[7]!
        uint64_t col_sig_lo[2048];
        uint64_t col_sig_hi[2048];
        for (uint32_t u = 0u; u < k; ++u) {
            const uint32_t ublk = u / Z;
            const uint32_t uoff = u % Z;
            uint32_t hits[256] = {};
            for (uint32_t r = 0u; r < 8u; ++r) {
                for (uint32_t j = 0u; j < 3u; ++j) {
                    if (((r + kRefOffsets[0][j]) & 7u) == ublk) {
                        const uint32_t s = kRefShifts[r][j] % Z;
                        const uint32_t t = (uoff + Z - s) % Z;
                        hits[t] ^= 1u;
                    }
                }
            }
            uint32_t w = 0u;
            uint64_t h1 = 1469598103934665603ULL;
            uint64_t h2 = 0x9E3779B97F4A7C15ULL;
            for (uint32_t t = 0u; t < Z; ++t) {
                if (hits[t] != 0u) {
                    ++w;
                    h1 = (h1 ^ (t + 1u)) * 1099511628211ULL;
                    h2 = (h2 ^ ((t + 17u) * 0xBF58476D1CE4E5B9ULL)) * 0x94D049BB133111EBULL;
                }
            }
            CHECK(w == 3u);
            col_sig_lo[u] = h1;
            col_sig_hi[u] = h2;
            for (uint32_t prev = 0u; prev < u; ++prev) {
                CHECK(!(col_sig_lo[prev] == h1 && col_sig_hi[prev] == h2));
            }
        }
    }
    return 0;
}

int main() {
    // 1. Check BHF1 reference sequences
    {
        static const uint8_t kExpCtrl[16] = {
            0xf4,0xcd,0x46,0x0e,0xab,0xe5,0x09,0xfe,0x17,0x8d,0x01,0x1c,0x4b,0x81,0x92,0x6e
        };
        static const uint8_t kExpData[16] = {
            0x91,0x4a,0x9d,0xd9,0xef,0xd3,0x35,0x18,0x3a,0xaf,0x94,0x27,0xf8,0x5e,0x34,0x04
        };
        uint8_t got[16];
        gen_bhf1_ref_bytes(0xFFu, got);
        CHECK(memcmp(got, kExpCtrl, 16u) == 0);
        gen_bhf1_ref_bytes(0x79u, got);
        CHECK(memcmp(got, kExpData, 16u) == 0);
    }

    // 2. Check QC-LDPC graph invariants (Theorem 57, 58, 59)
    if (check_qc_graph_properties() != 0) {
        return 1;
    }

    // 3. Check QRN oddness, monotonicity, [-4096, 4096] bound, and blanking (Theorem 56)
    {
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

        bobcat_qrn_params_t qp{};
        qp.struct_bytes = sizeof(qp);
        qp.abi_version = BOBCAT_ABI_VERSION;
        qp.symbols = 2u;
        qp.tones = 256u;
        qp.pilots = 9u;
        qp.floor_q24 = 65536u;
        qp.nominal_q24 = 16777216u; // 1.0 in Q24

        // Symbol 0: clean pilots (r = 512 -> v = 477584 < 20.25 * nominal)
        // Symbol 1: extreme QRN impulse on >=5 pilots (r = 20000 -> v > 20.25 * nominal -> blanked!)
        int16_t pilots[18] = {
            -512, 300, 512, -400, 512, 600, -700, 200, -512,
            25000, -24000, 30000, -32768, 22000, 100, -200, 21000, -28000
        };
        int16_t tones[512];
        for (int32_t i = 0; i < 256; ++i) {
            const int32_t val = (i - 128) * 256;
            tones[i] = static_cast<int16_t>(val < -32768 ? -32768 : (val > 32767 ? 32767 : val));
            tones[256 + i] = tones[i];
        }
        uint32_t var_out[2] = {};
        int16_t llr_out[512] = {};
        CHECK(bobcat_vara_hf_qrn(
                  &ctx, &qp,
                  { pilots, sizeof(pilots) },
                  { tones, sizeof(tones) },
                  { var_out, sizeof(var_out) },
                  { llr_out, sizeof(llr_out) }) == BOBCAT_OK);

        CHECK(var_out[0] >= qp.floor_q24);
        CHECK(4ULL * var_out[0] <= 81ULL * qp.nominal_q24);
        CHECK(4ULL * var_out[1] > 81ULL * qp.nominal_q24);

        // Monotone & bounded & odd on symmetric [-32767, +32767] for symbol 0
        for (uint32_t i = 0u; i < 256u; ++i) {
            CHECK(llr_out[i] >= -4096 && llr_out[i] <= 4096);
            if (i > 0u) {
                CHECK(llr_out[i - 1u] <= llr_out[i]);
            }
            // Symbol 1 must be identically zero under blanking
            CHECK(llr_out[256u + i] == 0);
        }

        // Exact oddness check across symmetric pairs (-y, +y)
        int16_t sym_pos[128], sym_neg[128], out_pos[128], out_neg[128];
        qp.symbols = 1u;
        qp.tones = 128u;
        for (uint32_t i = 0u; i < 128u; ++i) {
            const int16_t y = static_cast<int16_t>(i * 257u);
            sym_pos[i] = y;
            sym_neg[i] = static_cast<int16_t>(-y);
        }
        uint32_t v1 = 0u;
        CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { pilots, 9u * sizeof(int16_t) }, { sym_pos, sizeof(sym_pos) }, { &v1, sizeof(v1) }, { out_pos, sizeof(out_pos) }) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { pilots, 9u * sizeof(int16_t) }, { sym_neg, sizeof(sym_neg) }, { &v1, sizeof(v1) }, { out_neg, sizeof(out_neg) }) == BOBCAT_OK);
        for (uint32_t i = 0u; i < 128u; ++i) {
            CHECK(out_neg[i] == -out_pos[i]);
        }
    }

    // 4. Exact finite-sample P=9 QRN scale (1910338) & blanking-boundary vectors (P0-02)
    {
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);
        const int16_t res9[9] = { 800, -800, 800, 800, -800, 800, 800, -800, 800 };
        const int16_t mat1[1] = { 1000 };
        uint32_t v = 0u;
        int16_t llr = -1;

        // Nominal 65536 -> 4 * 1165978 = 4663912 <= 81 * 65536 = 5308416 (unblanked, LLR = 2595)
        bobcat_qrn_params_t qp{ sizeof(qp), BOBCAT_ABI_VERSION, 1u, 1u, 9u, 4096u, 65536u, 0u };
        CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { res9, sizeof(res9) }, { mat1, sizeof(mat1) },
                                 { &v, sizeof(v) }, { &llr, sizeof(llr) }) == BOBCAT_OK);
        CHECK(v == 1165978u && llr == 2595);

        // Exact boundary non-blanked: 81 * 57580 = 4663980 >= 4663912
        qp.nominal_q24 = 57580u;
        CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { res9, sizeof(res9) }, { mat1, sizeof(mat1) },
                                 { &v, sizeof(v) }, { &llr, sizeof(llr) }) == BOBCAT_OK);
        CHECK(v == 1165978u && llr == 2595);

        // Exact boundary blanked: 81 * 57579 = 4663899 < 4663912
        qp.nominal_q24 = 57579u;
        CHECK(bobcat_vara_hf_qrn(&ctx, &qp, { res9, sizeof(res9) }, { mat1, sizeof(mat1) },
                                 { &v, sizeof(v) }, { &llr, sizeof(llr) }) == BOBCAT_OK);
        CHECK(v == 1165978u && llr == 0);
    }

    printf("PASS: test_vara_hf_reference (BHF1 LFSR, 0 4-cycles, 18/8/2/1/0 6-cycles, QRN Theorem 56)\n");
    return 0;
}
