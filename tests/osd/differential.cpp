/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Cross-ISA bit-exact OSD parity & Section 5.4 AWGN sensitivity verification
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "core/dispatch.hpp"
#include "osd/kernels.hpp"
#include "verify/cell_registry.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

namespace {

static uint64_t splitmix64(uint64_t *state) noexcept {
    uint64_t z = (*state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31u);
}

// Compare every active lane with the direct cost of its selected bits.
// Inactive lanes have a zero pivot and zero bits, so they must not enter the minimum.
static void check_tiles(const bobcat::osd::OsdKernelSet &kernels) {
    alignas(64) static bobcat::osd::OsdNibbleWorkspace nw;
    uint64_t rng = 147000001;
    for (unsigned high = 0; high < 2; ++high) {
        const auto check_layout = [&](unsigned bytes, unsigned stride, bool peak = false) {
            uint32_t weight[512];
            for (unsigned group = 0; group < 2 * bytes; ++group) {
                for (unsigned bit = 0; bit < 4; ++bit) {
                    // Include 65,535, 65,536 and 131,068, and unrelated costs
                    // across groups so that a row permutation is observable.
                    unsigned cost = splitmix64(&rng) % (high ? 32768u : 16384u);
                    if (!high && (bytes == 64 || peak))
                        cost = 16384u - (bit == 0);
                    if (group == 0)
                        cost = 16384u - (bit == 0);
                    if (high && group == 1)
                        cost = 16384;
                    if (high && group == 2)
                        cost = 32767;
                    weight[4 * group + bit] = cost;
                }
                for (unsigned index = 0; index < 16; ++index) {
                    uint32_t sum = 0;
                    for (unsigned bit = 0; bit < 4; ++bit)
                        if (index & (1u << bit))
                            sum += weight[4 * group + bit];
                    nw.b0[group][index] = static_cast<uint8_t>(sum);
                    nw.b1[group][index] = static_cast<uint8_t>(sum >> 8);
                    nw.b2[group][index] = high ? static_cast<uint8_t>(sum >> 16) : 0xa5;
                }
            }
            nw.has_b2 = high;
            memset(nw.tile_bytes, 0, sizeof(nw.tile_bytes));
            memset(nw.piv_costs, 0, sizeof(nw.piv_costs));
            uint32_t expected[64];
            uint32_t minimum = UINT32_MAX;
            for (unsigned row = 0; row < 64; ++row) {
                uint32_t cost = nw.piv_costs[row] = 32767u - row * 17u;
                for (unsigned b = 0; b < bytes; ++b) {
                    const uint8_t value = peak || row == 0 ? 255 : static_cast<uint8_t>(splitmix64(&rng));
                    nw.tile_bytes[row * stride + b] = value;
                    for (unsigned j = 0; j < 8; ++j)
                        if (value & (1u << j))
                            cost += weight[8 * b + j];
                }
                if (bytes < stride)
                    memset(nw.tile_bytes + row * stride + bytes, 0xc7, stride - bytes);
                expected[row] = cost;
                if (cost < minimum)
                    minimum = cost;
                memset(nw.byte_T, 0x69, sizeof(nw.byte_T));
                memset(nw.out_costs, 0, sizeof(nw.out_costs));
                CHECK(kernels.tep_score_batch64(&nw, row + 1, bytes, stride) == minimum);
                CHECK(memcmp(expected, nw.out_costs, (row + 1) * sizeof(uint32_t)) == 0);
            }
        };
        for (unsigned bytes = 0; bytes <= 64; ++bytes)
            check_layout(bytes, (bytes + 7u) & ~7u);
        // Force both planes to 16 * 255 in all 64 lanes. Distinct
        // pivots also catch stores to the wrong group of four.
        if (!high)
            check_layout(8, 8, true);
        // Exercise eight-byte parity with unrelated row padding.
        for (unsigned stride = 16; stride <= 64; stride += 8)
            check_layout(8, stride);
    }
}

static void check_row_tails(const bobcat::osd::OsdKernelSet &kernels) {
    using namespace bobcat::osd;
    uint64_t rng = 147000002;
    alignas(64) static uint64_t matrix[kOsdMaxK][kOsdMaxLimbs];
    for (auto &row : matrix)
        for (auto &word : row)
            word = splitmix64(&rng);
    for (unsigned rows = 1; rows <= kOsdMaxK; ++rows) {
        uint64_t bits[2] = {splitmix64(&rng), splitmix64(&rng)};
        bits[0] |= 1u;
        bits[(rows - 1u) / 64u] |= uint64_t{1} << ((rows - 1u) % 64u);
        if (rows % 64)
            bits[rows / 64] |= UINT64_MAX << (rows % 64);
        for (unsigned width = 1; width <= kOsdMaxLimbs; ++width) {
            uint64_t out[kOsdMaxLimbs + 2], expected[kOsdMaxLimbs + 2];
            memset(out, 0xa5, sizeof(out));
            memcpy(expected, out, sizeof(out));
            for (unsigned i = 0; i < width; ++i) {
                uint64_t sum = 0;
                for (unsigned r = 0; r < rows; ++r)
                    if ((bits[r / 64] >> (r % 64)) & 1)
                        sum ^= matrix[r][i];
                expected[i + 1] = sum;
            }
            kernels.encode_uG(bits, rows, matrix, width, out + 1);
            CHECK(memcmp(out, expected, sizeof(out)) == 0);
        }
    }
}


static void box_muller(uint64_t *rng, double *z0, double *z1) noexcept {
    const double u1 = (static_cast<double>(splitmix64(rng) >> 11u) + 0.5) * (1.0 / 9007199254740992.0);
    const double u2 = (static_cast<double>(splitmix64(rng) >> 11u) + 0.5) * (1.0 / 9007199254740992.0);
    const double r = sqrt(-2.0 * log(u1));
    const double theta = 6.28318530717958647692 * u2;
    *z0 = r * cos(theta);
    *z1 = r * sin(theta);
}

static int16_t clamp_q8(double val) noexcept {
    const long r = lround(val);
    if (r > 32767L) return 32767;
    if (r < -32767L) return -32767;
    return static_cast<int16_t>(r);
}

struct AwgnEval {
    double fer_k;
    double fer_a;
    double fer_bdd;
};

static AwgnEval eval_osd_snr_point(
    const bobcat_context_t *ctx,
    const bobcat_osd_params_t *p,
    const bobcat_verify_policy_t *cell_pol,
    uint8_t *ws,
    double eb_n0_db,
    uint32_t frames,
    uint32_t rs_t_bytes,
    uint64_t seed_base) {
    const double rate = static_cast<double>(p->k) / static_cast<double>(p->n);
    const double eb_n0_lin = pow(10.0, eb_n0_db / 10.0);
    const double sigma2 = 1.0 / (2.0 * rate * eb_n0_lin);
    const double sigma = sqrt(sigma2);
    const double llr_mult_q8 = 256.0 * (2.0 / (sigma2 * 0.69314718055994530942));

    // Section 5.4 item 2: 128 known-symbol acquisition observations at +3 dB Es/N0
    const double ref_es_n0 = pow(10.0, 3.0 / 10.0);
    const double ref_sigma2 = 1.0 / (2.0 * ref_es_n0);
    const double ref_sigma = sqrt(ref_sigma2);
    const double ref_mult_q8 = 256.0 * (2.0 / (ref_sigma2 * 0.69314718055994530942));

    const uint32_t k_bytes = (p->k + 7u) / 8u;
    const uint32_t n_bytes = (p->n + 7u) / 8u;

    uint8_t msg[16] = {};
    uint8_t cw[64] = {};
    uint8_t dec[16] = {};
    int16_t llrs[512];
    int16_t ref_llrs[128];

    uint32_t err_k = 0u;
    uint32_t err_a = 0u;
    uint32_t err_bdd = 0u;

    for (uint32_t f = 0u; f < frames; ++f) {
        uint64_t rng = seed_base ^ (static_cast<uint64_t>(f) * 0x9e3779b97f4a7c15ULL);
        for (uint32_t b = 0u; b < k_bytes; ++b) {
            msg[b] = static_cast<uint8_t>(splitmix64(&rng) & 0xFFu);
        }
        CHECK(bobcat_osd_encode(ctx, p, { msg, k_bytes }, { ws, 131072u }, { cw, n_bytes }) == BOBCAT_OK);

        double z0 = 0.0, z1 = 0.0;
        for (uint32_t j = 0u; j < p->n; ++j) {
            if ((j & 1u) == 0u) {
                box_muller(&rng, &z0, &z1);
            }
            const double noise = ((j & 1u) == 0u) ? z0 : z1;
            const uint32_t bit = (cw[j >> 3u] >> (7u - (j & 7u))) & 1u;
            const double tx = (bit == 0u) ? 1.0 : -1.0;
            const double rx_y = tx + sigma * noise;
            llrs[j] = clamp_q8(rx_y * llr_mult_q8);
        }

        if (rs_t_bytes > 0u) {
            uint32_t bad_bytes = 0u;
            for (uint32_t B = 0u; B < n_bytes; ++B) {
                uint8_t hard_b = 0u;
                for (uint32_t bit = 0u; bit < 8u; ++bit) {
                    if (llrs[B * 8u + bit] < 0) {
                        hard_b |= static_cast<uint8_t>(1u << (7u - bit));
                    }
                }
                if (hard_b != cw[B]) {
                    ++bad_bytes;
                }
            }
            if (bad_bytes > rs_t_bytes) {
                ++err_bdd;
            }
        }

        for (uint32_t r = 0u; r < 128u; r += 2u) {
            box_muller(&rng, &z0, &z1);
            ref_llrs[r + 0u] = clamp_q8((1.0 + ref_sigma * z0) * ref_mult_q8);
            ref_llrs[r + 1u] = clamp_q8((1.0 + ref_sigma * z1) * ref_mult_q8);
        }

        // Bind true physical channel Es/N0 (TAIL_CELL at/above calibrated floor, TAIL_ANALYTIC below floor)
        bobcat_verify_policy_t pol_a_pt = *cell_pol;
        const uint32_t true_es_q20 = static_cast<uint32_t>(floor((rate * eb_n0_lin) * 1048576.0));
        bobcat::verify::set_policy_es_n0_q20(&pol_a_pt, true_es_q20 > 0u ? true_es_q20 : 1u);
        if (cell_pol->tail_mode == BOBCAT_TAIL_CELL && true_es_q20 < cell_pol->es_n0_q20) {
            pol_a_pt.tail_mode = BOBCAT_TAIL_ANALYTIC;
            pol_a_pt.calibration_id = 0u;
        }
        bobcat_rx_t rx_a = { &pol_a_pt, { llrs, p->n, 16u }, { ref_llrs, 128u, 16u } };
        bobcat_soft_result_t rep_a{};
        const bobcat_status_t st_a = bobcat_osd_decode(ctx, p, &rx_a, { ws, 131072u }, { dec, k_bytes }, &rep_a);
        if (st_a != BOBCAT_OK || memcmp(dec, msg, k_bytes) != 0) {
            ++err_a;
            // Check whether top proposal K succeeded even if A erased for list margin
            bobcat_verify_policy_t k_pol = *cell_pol;
            k_pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
            k_pol.calibration_id = 0u;
            k_pol.odds_bits = 0u;
            k_pol.log_h0_h1_q16 = 0;
            int16_t huge_ref[64];
            for (int i = 0; i < 64; ++i) huge_ref[i] = 16384;
            bobcat_rx_t rx_k = { &k_pol, { llrs, p->n, 16u }, { huge_ref, 64u, 16u } };
            bobcat_soft_result_t rep_k{};
            const bobcat_status_t st_k = bobcat_osd_decode(ctx, p, &rx_k, { ws, 131072u }, { dec, k_bytes }, &rep_k);
            // Note: even if TAIL_ANALYTIC rejects on low posterior, let's compute true codeword disagreement directly:
            if (st_k == BOBCAT_OK && memcmp(dec, msg, k_bytes) == 0) {
                // K recovered!
            } else {
                // Compare rep_k/true disagreement: run TAIL_CELL with odds_bits=0? Notice TAIL_CELL requires margin >= 1 bit;
                // Wait: if top proposal IS msg, how many disagreements did msg have vs best_metric?
                int64_t true_dis = 0;
                for (uint32_t j = 0u; j < p->n; ++j) {
                    const uint32_t bit = (cw[j >> 3u] >> (7u - (j & 7u))) & 1u;
                    if ((bit == 0u && llrs[j] < 0) || (bit != 0u && llrs[j] > 0)) {
                        true_dis += (llrs[j] < 0) ? -int64_t(llrs[j]) : int64_t(llrs[j]);
                    }
                }
                // If A failed only because of 1-bit list margin, check if unique best_metric == true_dis!
                // Wait: on rejection report is untouched, so test TAIL_CELL with odds_bits=0 (1-bit margin):
                k_pol = *cell_pol;
                k_pol.odds_bits = 0u;
                bobcat_rx_t rx_k2 = { &k_pol, { llrs, p->n, 16u }, { huge_ref, 64u, 16u } };
                if (bobcat_osd_decode(ctx, p, &rx_k2, { ws, 131072u }, { dec, k_bytes }, &rep_k) != BOBCAT_OK ||
                    memcmp(dec, msg, k_bytes) != 0) {
                    (void)true_dis;
                    ++err_k;
                }
            }
        }
    }

    return {
        static_cast<double>(err_k) / static_cast<double>(frames),
        static_cast<double>(err_a) / static_cast<double>(frames),
        static_cast<double>(err_bdd) / static_cast<double>(frames),
    };
}

static double find_crossing_db(
    const std::vector<double> &snrs,
    const std::vector<double> &fers,
    double target_fer) {
    for (size_t i = 1u; i < snrs.size(); ++i) {
        if (fers[i - 1u] >= target_fer && fers[i] <= target_fer) {
            if (fers[i - 1u] == fers[i]) {
                return snrs[i];
            }
            const double l0 = log10(fers[i - 1u] > 1e-6 ? fers[i - 1u] : 1e-6);
            const double l1 = log10(fers[i] > 1e-6 ? fers[i] : 1e-6);
            const double lt = log10(target_fer);
            const double frac = (lt - l0) / (l1 - l0);
            return snrs[i - 1u] + frac * (snrs[i] - snrs[i - 1u]);
        }
    }
    fprintf(stderr, "Failed to bracket target FER=%g (range %g .. %g)\n",
            target_fer, fers.front(), fers.back());
    abort();
}

} // namespace

int main() {
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);

    // Discover all compiled & supported ISAs on this host (always includes SCALAR)
    std::vector<bobcat_context_t> ctxs;
    uint32_t active_isas = 0u;
    for (uint32_t isa = BOBCAT_ISA_SCALAR; isa <= BOBCAT_ISA_WASM_SIMD128; ++isa) {
        bobcat_context_t c{};
        if (bobcat_context_init(&c, static_cast<bobcat_isa_t>(isa), 0u) == BOBCAT_OK) {
            ctxs.push_back(c);
            ++active_isas;
        }
    }
    CHECK(active_isas >= 1u);
    const auto check_kernels = [](uint32_t isa) {
        const auto *kernels = bobcat::osd::resolve_osd_kernels(isa);
        CHECK(kernels && kernels->isa_id == isa);
        check_tiles(*kernels);
        check_row_tails(*kernels);
    };
    for (const auto &ctx : ctxs) {
        if (ctx.active_isa != BOBCAT_ISA_NEON) {
            check_kernels(ctx.active_isa);
            continue;
        }
        // The fastest supported subtier can bypass the baseline scorer.
        using bobcat::Arm64Subtier;
        CHECK(bobcat::is_arm64_subtier_supported(Arm64Subtier::kNeonV80));
        for (Arm64Subtier sub : {Arm64Subtier::kNeonV80, Arm64Subtier::kNeonPmull,
                                 Arm64Subtier::kNeonDotprod, Arm64Subtier::kNeonSha3}) {
            if (!bobcat::is_arm64_subtier_supported(sub))
                continue;
            CHECK(bobcat::set_arm64_subtier_override(sub));
            CHECK(bobcat::active_arm64_subtier() == sub);
            check_kernels(ctx.active_isa);
        }
        bobcat::clear_arm64_subtier_override();
    }

    alignas(64) static uint8_t ws_ref[131072];
    alignas(64) static uint8_t ws_cur[131072];
    uint64_t rng = 0xD1FFE2E471A105D0ULL;

    // 1. Cross-ISA bit-exact parity across all 4 named presets + non-byte-aligned CUSTOM + extreme has_b2=1 clamping
    {
        bobcat_verify_policy_t cpol = pol;
        cpol.tail_mode = BOBCAT_TAIL_CELL;
        cpol.odds_bits = 4u;

        // Build full-rank CUSTOM (99, 37) matrix
        const size_t c_row_bytes = (99u + 7u) / 8u; // 13 bytes
        std::vector<uint8_t> custom_gen(37u * c_row_bytes, 0u);
        for (uint32_t r = 0u; r < 37u; ++r) {
            uint8_t *row = custom_gen.data() + r * c_row_bytes;
            // Identity in bit r, random parity in bits 37..98 (low 5 bits of byte 12 strictly 0!)
            row[r >> 3u] |= static_cast<uint8_t>(1u << (7u - (r & 7u)));
            for (uint32_t j = 37u; j < 99u; ++j) {
                if ((splitmix64(&rng) & 1ULL) != 0ULL) {
                    row[j >> 3u] |= static_cast<uint8_t>(1u << (7u - (j & 7u)));
                }
            }
        }

        struct DiffCase {
            uint32_t profile, n, k, order;
            bool extreme_b2;
        };
        const DiffCase cases[6] = {
            { BOBCAT_OSD_QR1H,    208u,  72u, 2u, false },
            { BOBCAT_OSD_QR2H,    352u, 128u, 2u, false },
            { BOBCAT_OSD_EBCH128, 128u,  64u, 2u, false },
            { BOBCAT_OSD_EBCH128, 128u,  64u, 3u, true  }, // exercises has_b2 = 1 (18-bit LUTs) + OSD-3!
            { BOBCAT_OSD_IL2P15,  120u, 104u, 2u, false },
            { BOBCAT_OSD_CUSTOM,   99u,  37u, 2u, false },
        };

        for (const auto &dc : cases) {
            bobcat_osd_params_t p{};
            p.profile = dc.profile;
            p.order = dc.order;
            p.n = dc.n;
            p.k = dc.k;
            if (dc.profile == BOBCAT_OSD_CUSTOM) {
                p.generator = { custom_gen.data(), custom_gen.size() };
            }

            const size_t k_bytes = (dc.k + 7u) / 8u;
            const size_t n_bytes = (dc.n + 7u) / 8u;
            const uint32_t trials = (dc.order == 3u) ? 6u : 20u;

            for (uint32_t t = 0u; t < trials; ++t) {
                uint8_t msg[16] = {};
                for (uint32_t bit = 0u; bit < dc.k; ++bit) {
                    if ((splitmix64(&rng) & 1ULL) != 0ULL) {
                        msg[bit >> 3u] |= static_cast<uint8_t>(1u << (7u - (bit & 7u)));
                    }
                }
                uint8_t cw_ref[64] = {};
                CHECK(bobcat_osd_encode(&ctxs[0], &p, { msg, k_bytes }, { ws_ref, sizeof(ws_ref) }, { cw_ref, n_bytes }) == BOBCAT_OK);

                int16_t llrs[512];
                for (uint32_t j = 0u; j < dc.n; ++j) {
                    const uint32_t bit = (cw_ref[j >> 3u] >> (7u - (j & 7u))) & 1u;
                    const int32_t mag = dc.extreme_b2
                        ? static_cast<int32_t>(22000 + (splitmix64(&rng) % 10760ULL))
                        : static_cast<int32_t>(400 + (splitmix64(&rng) % 1600ULL));
                    const bool flip = ((splitmix64(&rng) % 17ULL) == 0ULL);
                    const int32_t signed_v = ((bit != 0u) ^ flip) ? -mag : mag;
                    llrs[j] = static_cast<int16_t>(signed_v);
                }

                bobcat_verify_policy_t use_pol = (t & 1u) ? pol : cpol;
                if (use_pol.tail_mode == BOBCAT_TAIL_CELL) {
                    use_pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &use_pol);
                    CHECK(use_pol.calibration_id != 0u);
                }
                bobcat_rx_t rx = { &use_pol, { llrs, dc.n, 16u }, { nullptr, 0u, 0u } };

                uint8_t dec_ref[16] = {};
                bobcat_soft_result_t rep_ref{};
                const bobcat_status_t st_ref = bobcat_osd_decode(
                    &ctxs[0], &p, &rx, { ws_ref, sizeof(ws_ref) }, { dec_ref, k_bytes }, &rep_ref);

                for (size_t ci = 1u; ci < ctxs.size(); ++ci) {
                    uint8_t cw_cur[64] = {};
                    CHECK(bobcat_osd_encode(&ctxs[ci], &p, { msg, k_bytes }, { ws_cur, sizeof(ws_cur) }, { cw_cur, n_bytes }) == BOBCAT_OK);
                    CHECK(memcmp(cw_ref, cw_cur, n_bytes) == 0);

                    uint8_t dec_cur[16] = {};
                    bobcat_soft_result_t rep_cur{};
                    const bobcat_status_t st_cur = bobcat_osd_decode(
                        &ctxs[ci], &p, &rx, { ws_cur, sizeof(ws_cur) }, { dec_cur, k_bytes }, &rep_cur);
                    CHECK(st_cur == st_ref);
                    if (st_ref == BOBCAT_OK) {
                        CHECK(memcmp(dec_ref, dec_cur, k_bytes) == 0);
                        CHECK(memcmp(&rep_ref, &rep_cur, sizeof(rep_ref)) == 0);
                    }
                }
            }
        }
    }

    // 2. Section 5.4 AWGN @ FER = 10^-2 sensitivity gains & absolute ceilings (using fastest active ISA)
    bobcat_context_t fast_ctx{};
    CHECK(bobcat_context_init(&fast_ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    bobcat_verify_policy_t cell_pol = pol;
    cell_pol.tail_mode = BOBCAT_TAIL_CELL;
    cell_pol.odds_bits = 4u;

    // 2a. QR1H (208, 72) OSD-2 vs Byte-RS(26,9) BDD (t = 8): K_gain >= 4.00 dB, A_gain >= 3.70 dB, K <= 3.80 dB
    {
        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_QR1H;
        p.order = 2u;
        p.n = 208u;
        p.k = 72u;

        cell_pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &cell_pol);
        CHECK(cell_pol.calibration_id != 0u);
        std::vector<double> snrs, fk, fa, fbdd;
        for (double db = 1.5; db <= 8.5; db += 0.5) {
            const AwgnEval ev = eval_osd_snr_point(&fast_ctx, &p, &cell_pol, ws_ref, db, 600u, 8u, 0x11110000ULL + uint64_t(db * 100));
            snrs.push_back(db);
            fk.push_back(ev.fer_k);
            fa.push_back(ev.fer_a);
            fbdd.push_back(ev.fer_bdd);
        }
        const double x_k = find_crossing_db(snrs, fk, 0.01);
        const double x_a = find_crossing_db(snrs, fa, 0.01);
        const double x_bdd = find_crossing_db(snrs, fbdd, 0.01);
        const double k_gain = x_bdd - x_k;
        const double a_gain = x_bdd - x_a;
        printf("  QR1H OSD-2 @ FER=0.01: byte_BDD=%.2f dB, K=%.2f dB (<=3.80), A=%.2f dB -> K_gain=+%.2f dB (>=4.00), A_gain=+%.2f dB (>=3.70)\n",
               x_bdd, x_k, x_a, k_gain, a_gain);
        CHECK(x_k <= 3.80);
        CHECK(k_gain >= 4.00);
        CHECK(a_gain >= 3.70);
    }

    // 2a-bis. QR2H (352, 128) OSD-2 vs Byte-RS(44,16) BDD (t = 14): K_gain >= 1.70 dB, A_gain >= 1.40 dB
    {
        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_QR2H;
        p.order = 2u;
        p.n = 352u;
        p.k = 128u;

        cell_pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &cell_pol);
        CHECK(cell_pol.calibration_id != 0u);
        std::vector<double> snrs, fk, fa, fbdd;
        for (double db = 2.5; db <= 8.0; db += 0.5) {
            const AwgnEval ev = eval_osd_snr_point(&fast_ctx, &p, &cell_pol, ws_ref, db, 400u, 14u, 0x1A2B0000ULL + uint64_t(db * 100));
            snrs.push_back(db);
            fk.push_back(ev.fer_k);
            fa.push_back(ev.fer_a);
            fbdd.push_back(ev.fer_bdd);
        }
        const double x_k = find_crossing_db(snrs, fk, 0.01);
        const double x_a = find_crossing_db(snrs, fa, 0.01);
        const double x_bdd = find_crossing_db(snrs, fbdd, 0.01);
        const double k_gain = x_bdd - x_k;
        const double a_gain = x_bdd - x_a;
        printf("  QR2H OSD-2 @ FER=0.01: byte_BDD=%.2f dB, K=%.2f dB, A=%.2f dB -> K_gain=+%.2f dB (>=1.70), A_gain=+%.2f dB (>=1.40)\n",
               x_bdd, x_k, x_a, k_gain, a_gain);
        CHECK(k_gain >= 1.70);
        CHECK(a_gain >= 1.40);
    }

    // 2b. IL2P15 (120, 104) OSD-2 vs Byte-RS(15,13) BDD (t = 1): K_gain >= 1.70 dB, A_gain >= 1.40 dB
    {
        bobcat_osd_params_t p{};
        p.profile = BOBCAT_OSD_IL2P15;
        p.order = 2u;
        p.n = 120u;
        p.k = 104u;

        cell_pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p), &cell_pol);
        CHECK(cell_pol.calibration_id != 0u);
        std::vector<double> snrs, fk, fa, fbdd;
        for (double db = 4.5; db <= 9.5; db += 0.5) {
            const AwgnEval ev = eval_osd_snr_point(&fast_ctx, &p, &cell_pol, ws_ref, db, 600u, 1u, 0x22220000ULL + uint64_t(db * 100));
            snrs.push_back(db);
            fk.push_back(ev.fer_k);
            fa.push_back(ev.fer_a);
            fbdd.push_back(ev.fer_bdd);
        }
        const double x_k = find_crossing_db(snrs, fk, 0.01);
        const double x_a = find_crossing_db(snrs, fa, 0.01);
        const double x_bdd = find_crossing_db(snrs, fbdd, 0.01);
        const double k_gain = x_bdd - x_k;
        const double a_gain = x_bdd - x_a;
        printf("  IL2P15 OSD-2 @ FER=0.01: byte_BDD=%.2f dB, K=%.2f dB, A=%.2f dB -> K_gain=+%.2f dB (>=1.70), A_gain=+%.2f dB (>=1.40)\n",
               x_bdd, x_k, x_a, k_gain, a_gain);
        CHECK(k_gain >= 1.70);
        CHECK(a_gain >= 1.40);
    }

    // 2c. eBCH(128, 64) OSD-3 vs OSD-2: K_gain >= 0.40 dB, A_gain >= 0.30 dB, K OSD-3 <= 2.25 dB
    {
        bobcat_osd_params_t p2{};
        p2.profile = BOBCAT_OSD_EBCH128;
        p2.order = 2u;
        p2.n = 128u;
        p2.k = 64u;
        bobcat_osd_params_t p3 = p2;
        p3.order = 3u;

        bobcat_verify_policy_t cell_pol2 = cell_pol;
        cell_pol2.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p2), &cell_pol2);
        CHECK(cell_pol2.calibration_id != 0u);
        bobcat_verify_policy_t cell_pol3 = cell_pol;
        cell_pol3.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_osd_cell_tag(p3), &cell_pol3);
        CHECK(cell_pol3.calibration_id != 0u);
        std::vector<double> snrs, fk2, fa2, fk3, fa3;
        for (double db = 1.0; db <= 3.75; db += 0.25) {
            const uint64_t seed = 0x33330000ULL + uint64_t(db * 100);
            const AwgnEval ev2 = eval_osd_snr_point(&fast_ctx, &p2, &cell_pol2, ws_ref, db, 800u, 0u, seed);
            const AwgnEval ev3 = eval_osd_snr_point(&fast_ctx, &p3, &cell_pol3, ws_ref, db, 800u, 0u, seed);
            snrs.push_back(db);
            fk2.push_back(ev2.fer_k);
            fa2.push_back(ev2.fer_a);
            fk3.push_back(ev3.fer_k);
            fa3.push_back(ev3.fer_a);
        }
        const double x_k2 = find_crossing_db(snrs, fk2, 0.01);
        const double x_a2 = find_crossing_db(snrs, fa2, 0.01);
        const double x_k3 = find_crossing_db(snrs, fk3, 0.01);
        const double x_a3 = find_crossing_db(snrs, fa3, 0.01);
        const double k_gain = x_k2 - x_k3;
        const double a_gain = x_a2 - x_a3;
        printf("  eBCH128 OSD-3 vs OSD-2 @ FER=0.01: OSD2 K/A=%.2f/%.2f dB, OSD3 K/A=%.2f/%.2f dB (K<=2.25) -> K_gain=+%.2f dB (>=0.40), A_gain=+%.2f dB (>=0.30)\n",
               x_k2, x_a2, x_k3, x_a3, k_gain, a_gain);
        CHECK(x_k3 <= 2.25);
        CHECK(k_gain >= 0.40);
        CHECK(a_gain >= 0.30);
    }

    printf("test_osd_differential: PASS (%u active ISAs bit-exact + Section 5.4 QR1H/IL2P15/eBCH128 AWGN gains verified)\n",
           active_isas);
    return 0;
}
