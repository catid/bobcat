/*
 * Bobcat (BOBCAT_1.0) — BHF1 / bobcat_vara_hf 7-ISA Differential & Section 5.4 AWGN/QRN Gains
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "vara_hf/kernels.hpp"
#include "verify/cell_registry.hpp"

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

struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31u);
    }
    double uniform01() {
        return (static_cast<double>(next() >> 11u) + 0.5) / 9007199254740992.0;
    }
    void normal_pair(double *n0, double *n1) {
        const double u1 = uniform01();
        const double u2 = uniform01();
        const double r = sqrt(-2.0 * log(u1));
        const double th = 6.28318530717958647692 * u2;
        *n0 = r * cos(th);
        *n1 = r * sin(th);
    }
};

static inline uint32_t get_bit_msb(const uint8_t *buf, size_t idx) {
    return (buf[idx >> 3u] >> (7u - (idx & 7u))) & 1u;
}

static inline int16_t quantize_bpsk_llr_q8(double y, double sigma2) {
    const double llr = (2.0 * y) / (sigma2 * 0.69314718055994530942);
    const double q = floor(llr * 256.0 + 0.5);
    if (q > 32767.0) return 32767;
    if (q < -32767.0) return -32767;
    return static_cast<int16_t>(q);
}

static double interp_crossing_db(const double *snrs, const double *fers, int n, double target) {
    for (int i = 0; i + 1 < n; ++i) {
        if (fers[i] >= target && fers[i + 1] <= target) {
            if (fers[i] == fers[i + 1]) return snrs[i];
            const double l0 = log10(fers[i] > 1e-7 ? fers[i] : 1e-7);
            const double l1 = log10(fers[i + 1] > 1e-7 ? fers[i + 1] : 1e-7);
            const double lt = log10(target);
            const double t = (lt - l0) / (l1 - l0);
            return snrs[i] + t * (snrs[i + 1] - snrs[i]);
        }
    }
    return (fers[0] < target) ? snrs[0] : snrs[n - 1];
}

} // namespace

int main() {
    bobcat_context_t scalar_ctx{};
    CHECK(bobcat_context_init(&scalar_ctx, sizeof(scalar_ctx), BOBCAT_ISA_SCALAR, 0u) == BOBCAT_OK);

    bobcat_context_t active_ctxs[8];
    uint32_t num_ctxs = 0u;
    const bobcat_isa_t all_isas[8] = {
        BOBCAT_ISA_AUTO, BOBCAT_ISA_SCALAR, BOBCAT_ISA_SSSE3, BOBCAT_ISA_AVX2,
        BOBCAT_ISA_AVX2_GFNI, BOBCAT_ISA_AVX512, BOBCAT_ISA_AVX512_GFNI, BOBCAT_ISA_NEON
    };
    for (uint32_t i = 0u; i < 8u; ++i) {
        bobcat_context_t c{};
        bobcat_status_t st = bobcat_context_init(&c, sizeof(c), all_isas[i], 0u);
        if (st == BOBCAT_OK) {
            active_ctxs[num_ctxs++] = c;
        } else {
            CHECK(st == BOBCAT_ERR_UNSUPPORTED_ISA);
        }
    }
    CHECK(num_ctxs >= 2u);

    // Exercise both sides of the byte and halfword bounds, ties, and
    // accumulated offsets. Compare all scratch outputs after each pass.
    struct alignas(64) Pass {
        alignas(64) int32_t m[2][256];
        alignas(64) uint8_t origin[2][256];
        alignas(64) uint8_t pred[64][256];
    };
    SplitMix64 branch_rng(0x78e5a63bULL);
    const uint32_t bounds[] = {0, 1, 4, 10, 11, 2048, 4095, 4096, 5461, 5462, 65534};
    for (uint32_t bound : bounds) {
        int32_t bm[64][4];
        for (auto &row : bm) {
            for (auto &cost : row) cost = static_cast<int32_t>(branch_rng.next() % (bound + 1u));
        }
        bm[0][0] = static_cast<int32_t>(bound);
        for (uint32_t idx = 0; idx < num_ctxs; ++idx) {
            const auto *table = bobcat::vara_hf::resolve_vara_kernels(active_ctxs[idx].active_isa);
            Pass ref{}, got{};
            // Equal initial metrics exercise the largest admissible bound.
            // A wide incoming spread stresses the first eight steps.
            if (bound != 5461) {
                for (unsigned st = 1; st < 256; ++st) {
                    ref.m[0][st] = got.m[0][st] = static_cast<int32_t>(8u * bound);
                }
            }
            for (uint32_t pass = 0; pass < 4; ++pass) {
                for (unsigned st = 0; st < 256; ++st) {
                    ref.origin[0][st] = got.origin[0][st] = static_cast<uint8_t>(st);
                }
                bobcat::vara_hf::kVaraTableScalar.wava_k9_pass_64(
                    ref.m[0], ref.m[1], ref.origin[0], ref.origin[1], bm, ref.pred);
                table->wava_k9_pass_64(got.m[0], got.m[1], got.origin[0], got.origin[1], bm, got.pred);
                CHECK(memcmp(ref.m, got.m, sizeof(ref.m)) == 0);
                CHECK(memcmp(ref.origin, got.origin, sizeof(ref.origin)) == 0);
                CHECK(memcmp(ref.pred, got.pred, sizeof(ref.pred)) == 0);
            }
        }
    }

    // A repeated zero-symbol path gives the same end-state costs after
    // the first pass, apart from the mandatory bias on every branch.
    // Recompute all four passes independently of the decoder shortcut.
    const int32_t biases[] = {1, 8, 9, 4093, 5460, 65532};
    for (int32_t bias : biases) {
        int32_t bm[64][4];
        for (auto &row : bm) {
            row[0] = bias;
            row[1] = row[2] = bias + 1;
            row[3] = bias + 2;
        }
        for (uint32_t idx = 0; idx < num_ctxs; ++idx) {
            const auto *table = bobcat::vara_hf::resolve_vara_kernels(active_ctxs[idx].active_isa);
            Pass current{}, previous{};
            for (unsigned pass = 0; pass < 4; ++pass) {
                for (unsigned st = 0; st < 256; ++st) current.origin[0][st] = static_cast<uint8_t>(st);
                table->wava_k9_pass_64(current.m[0], current.m[1], current.origin[0],
                                      current.origin[1], bm, current.pred);
                if (pass >= 1) {
                    for (unsigned st = 0; st < 256; ++st) {
                        CHECK(current.m[0][st] - previous.m[0][st] == 64 * bias);
                    }
                }
                if (pass >= 2) {
                    CHECK(memcmp(current.origin, previous.origin, sizeof(current.origin)) == 0);
                    CHECK(memcmp(current.pred, previous.pred, sizeof(current.pred)) == 0);
                }
                previous = current;
            }
        }
    }

    struct AlignedFreeGuard {
        void *p = nullptr;
        ~AlignedFreeGuard() { free(p); }
    };
    void *ws_s = nullptr, *ws_t = nullptr, *st_s = nullptr, *st_t = nullptr;
    CHECK(posix_memalign(&ws_s, 64u, 2097152u) == 0);
    AlignedFreeGuard g_ws_s{ws_s};
    CHECK(posix_memalign(&ws_t, 64u, 2097152u) == 0);
    AlignedFreeGuard g_ws_t{ws_t};
    CHECK(posix_memalign(&st_s, 64u, 66048u) == 0);
    AlignedFreeGuard g_st_s{st_s};
    CHECK(posix_memalign(&st_t, 64u, 66048u) == 0);
    AlignedFreeGuard g_st_t{st_t};

    // 1. Cross-ISA bit-exact differential parity across QRN, WAVA/eBCH control, and all 25 (k, rate) QC cells!
    SplitMix64 rng(0xB137D1FF2026ULL);
    {
        bobcat_qrn_params_t qp{};
        qp.struct_bytes = sizeof(qp);
        qp.abi_version = BOBCAT_ABI_VERSION;
        qp.symbols = 17u;
        qp.tones = 37u;
        qp.pilots = 11u;
        qp.floor_q24 = 1u;
        qp.nominal_q24 = 16777216u;

        int16_t res[17 * 11], mat[17 * 37];
        uint32_t var_ref[17], var_got[17];
        int16_t llr_ref[17 * 37], llr_got[17 * 37];

        for (uint32_t trial = 0u; trial < 128u; ++trial) {
            qp.floor_q24 = (trial % 7u == 0u) ? 100u : 8192u;
            for (size_t i = 0u; i < 17u * 11u; ++i) res[i] = static_cast<int16_t>(rng.next());
            for (size_t i = 0u; i < 17u * 37u; ++i) mat[i] = static_cast<int16_t>(rng.next());
            // Inject exact -32768 and near-zero corner values
            mat[trial % (17u * 37u)] = -32768;
            res[trial % (17u * 11u)] = -32768;

            CHECK(bobcat_vara_hf_qrn(&scalar_ctx, &qp, { res, sizeof(res) }, { mat, sizeof(mat) },
                                     { var_ref, sizeof(var_ref) }, { llr_ref, sizeof(llr_ref) }) == BOBCAT_OK);
            for (uint32_t ci = 0u; ci < num_ctxs; ++ci) {
                CHECK(bobcat_vara_hf_qrn(&active_ctxs[ci], &qp, { res, sizeof(res) }, { mat, sizeof(mat) },
                                         { var_got, sizeof(var_got) }, { llr_got, sizeof(llr_got) }) == BOBCAT_OK);
                CHECK(memcmp(var_ref, var_got, sizeof(var_ref)) == 0);
                CHECK(memcmp(llr_ref, llr_got, sizeof(llr_ref)) == 0);
            }
        }
    }

    // A comparison network selects the median for every input iff it
    // does so for every binary threshold pattern. Exercise all 2^9,
    // including the widened magnitude of the most negative residual.
    {
        bobcat_qrn_params_t qp{sizeof(qp), BOBCAT_ABI_VERSION, 512u, 1u, 9u, 1u, 65536u, 0u};
        int16_t residuals[512][9], matched[512]{}, llrs[512];
        uint32_t variances[512];
        for (unsigned mask = 0; mask < 512; ++mask) {
            for (unsigned bit = 0; bit < 9; ++bit) {
                residuals[mask][bit] = (mask & (1u << bit)) ? -32768 : 0;
            }
        }
        CHECK(bobcat_vara_hf_qrn(&scalar_ctx, &qp, { residuals, sizeof(residuals) },
                                 { matched, sizeof(matched) }, { variances, sizeof(variances) },
                                 { llrs, sizeof(llrs) }) == BOBCAT_OK);
        for (unsigned mask = 0; mask < 512; ++mask) {
            const uint32_t expected = __builtin_popcount(mask) >= 5 ? 1910338u * 1024u : 1u;
            CHECK(variances[mask] == expected);
            CHECK(llrs[mask] == 0);
        }
    }

    // Check the nine-pilot median against all binary inputs. The median
    // changes exactly at five large magnitudes. Include both a saturated
    // block and a single unsaturated lane in every vector position.
    {
        bobcat_qrn_params_t qp = {sizeof(qp), BOBCAT_ABI_VERSION, 1u, 32u, 9u, 4096u, 65536u, 0u};
        int16_t res[9], mat[32], expected[32], got[32];
        for (unsigned mask = 0; mask < 512; ++mask) {
            unsigned high = 0;
            for (unsigned i = 0; i < 9; ++i) {
                high += (mask >> i) & 1u;
                res[i] = (mask & (1u << i)) ? -128 : 1;
            }
            for (unsigned i = 0; i < 32; ++i) mat[i] = i & 1u ? -32768 : 3900;
            if (mask & 32u) mat[mask & 31u] = 1;
            uint32_t variance = 0;
            CHECK(bobcat_vara_hf_qrn(&scalar_ctx, &qp, {res, sizeof(res)}, {mat, sizeof(mat)},
                    {&variance, sizeof(variance)}, {expected, sizeof(expected)}) == BOBCAT_OK);
            CHECK(variance == (high >= 5 ? 29849u : 4096u));
            for (uint32_t ci = 0; ci < num_ctxs; ++ci) {
                uint32_t v = 0;
                CHECK(bobcat_vara_hf_qrn(&active_ctxs[ci], &qp, {res, sizeof(res)}, {mat, sizeof(mat)},
                        {&v, sizeof(v)}, {got, sizeof(got)}) == BOBCAT_OK);
                CHECK(v == variance && memcmp(got, expected, sizeof(got)) == 0);
            }
        }
    }

    // Exact P=9 finite-sample QRN blanking-boundary differential check across all active ISAs (P0-02)
    {
        const int16_t res9[9] = { 800, -800, 800, -800, 800, 800, -800, 800, -800 };
        int16_t mat32[32];
        for (unsigned i = 0u; i < 32u; ++i) mat32[i] = (i & 1u) ? -1000 : 1000;
        static const uint32_t kNoms[3] = { 65536u, 57580u, 57579u };
        for (uint32_t nom : kNoms) {
            const int16_t exp_mag = (nom >= 57580u) ? 2595 : 0;
            bobcat_qrn_params_t qp{ sizeof(qp), BOBCAT_ABI_VERSION, 1u, 32u, 9u, 4096u, nom, 0u };
            for (uint32_t ci = 0u; ci < num_ctxs; ++ci) {
                uint32_t v = 0u;
                int16_t got[32]{};
                CHECK(bobcat_vara_hf_qrn(&active_ctxs[ci], &qp, { res9, sizeof(res9) },
                                         { mat32, sizeof(mat32) }, { &v, sizeof(v) },
                                         { got, sizeof(got) }) == BOBCAT_OK);
                CHECK(v == 1165978u);
                for (unsigned i = 0u; i < 32u; ++i) {
                    CHECK(got[i] == ((i & 1u) ? static_cast<int16_t>(-exp_mag) : exp_mag));
                }
            }
        }
    }

    // Probe both saturation cutoffs, the unit multiplier and vector tails.
    // A zero in any lane must prevent a nonzero all-saturated result.
    constexpr uint32_t unit = 1549082005u >> 9;
    const uint32_t variances[] = {0, 738, 739, 4096, 2097151, 2097152, 2097153,
                                  unit - 1, unit, unit + 1, UINT32_MAX};
    for (uint32_t v : variances) {
        const unsigned counts[] = {7, 8, 9, 15, 16, 17, 24, 31, 32, 33, 40, 56, 64, 65};
        for (unsigned n : counts) {
            int16_t in[65], ref[65]{};
            for (unsigned j = 0; j <= n; ++j) {
                for (unsigned i = 0; i < n; ++i) in[i] = (i & 1) ? -32768 : 4096;
                if (j < n) in[j] = static_cast<int16_t>(j % 3 == 0 ? 0 : j % 3 == 1 ? 1 : -4095);
                bobcat::vara_hf::kVaraTableScalar.qrn_scale_tones(in, n, 4096, v, ref);
                for (uint32_t ci = 0; ci < num_ctxs; ++ci) {
                    const auto *table = bobcat::vara_hf::resolve_vara_kernels(active_ctxs[ci].active_isa);
                    int16_t got[65]{};
                    table->qrn_scale_tones(in, n, 4096, v, got);
                    CHECK(memcmp(got, ref, sizeof(ref)) == 0);
                }
            }
        }
    }

    // All 25 (k, rate) QC cells + both control codes across all active ISAs
    {
        static constexpr uint32_t kLifts[5] = { 128u, 256u, 512u, 1024u, 2048u };
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
        pol.fa_bits = 24u;
        pol.odds_bits = 20u;
        pol.looks = 40u;

        int16_t ref_llrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) ref_llrs[i] = 2048;

        for (uint32_t li = 0u; li < 5u; ++li) {
            for (uint32_t rate = 0u; rate < 5u; ++rate) {
                for (uint32_t tc = 0u; tc < 8u; ++tc) {
                    bobcat_vara_hf_params_t p{};
                    p.struct_bytes = sizeof(p);
                    p.abi_version = BOBCAT_ABI_VERSION;
                    p.k = kLifts[li];
                    p.rate = rate;
                    p.control = (tc & 1u) ? BOBCAT_CONTROL_EBCH : BOBCAT_CONTROL_WAVA;
                    p.session = static_cast<uint32_t>(rng.next() & 0xFFFFu);
                    p.sequence = static_cast<uint32_t>(rng.next() & 0xFFFFu);

                    const size_t pay_bytes = (p.k - 80u) >> 3u;
                    uint8_t pay[256];
                    for (size_t b = 0u; b < pay_bytes; ++b) pay[b] = static_cast<uint8_t>(rng.next());

                    bobcat_round_t rnd = {
                        BOBCAT_HF_DATA, 0u, 0u, 0u, p.session, p.sequence, p.k, p.rate
                    };

                    // Control differential check
                    uint8_t ctrl_s[16] = {}, ctrl_t[16] = {};
                    CHECK(bobcat_vara_hf_control_encode(&scalar_ctx, &p, &rnd, { ws_s, 2097152u }, { ctrl_s, 16u }) == BOBCAT_OK);
                    int16_t ctrl_llrs[128];
                    for (uint32_t i = 0u; i < 128u; ++i) {
                        const int16_t base = get_bit_msb(ctrl_s, i) ? -1400 : 1400;
                        const int16_t jit = static_cast<int16_t>((static_cast<int32_t>(rng.next() & 0x3FFu)) - 512);
                        ctrl_llrs[i] = static_cast<int16_t>(base + jit);
                    }
                    // Flip 3 control bits
                    ctrl_llrs[(tc * 17u) & 127u] = static_cast<int16_t>(-ctrl_llrs[(tc * 17u) & 127u]);
                    ctrl_llrs[(tc * 41u + 5u) & 127u] = static_cast<int16_t>(-ctrl_llrs[(tc * 41u + 5u) & 127u]);
                    ctrl_llrs[(tc * 73u + 9u) & 127u] = static_cast<int16_t>(-ctrl_llrs[(tc * 73u + 9u) & 127u]);

                    bobcat_rx_t crx = { &pol, { ctrl_llrs, 128u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                    bobcat_round_t crnd_ref{}, crnd_got{};
                    bobcat_result_t crep_ref{}, crep_got{};
                    bobcat_status_t cst_ref = bobcat_vara_hf_control_decode(
                        &scalar_ctx, &p, &crx, { ws_s, 2097152u }, &crnd_ref, &crep_ref);

                    // Bulk differential check
                    uint8_t tx_s[1024] = {}, tx_t[1024] = {};
                    CHECK(bobcat_vara_hf_encode(&scalar_ctx, &p, &rnd, { pay, pay_bytes }, { ws_s, 2097152u }, { tx_s, sizeof(tx_s) }) == BOBCAT_OK);
                    const uint32_t D[5] = { (p.k + 6u)/7u, (p.k + 2u)/3u, p.k, 2u*p.k, 3u*p.k };
                    const uint32_t tx_bits = p.k + D[p.rate];
                    int16_t bulk_llrs[8192];
                    for (uint32_t i = 0u; i < tx_bits; ++i) {
                        const int16_t base = get_bit_msb(tx_s, i) ? -1500 : 1500;
                        const int16_t jit = static_cast<int16_t>((static_cast<int32_t>(rng.next() & 0x3FFu)) - 512);
                        bulk_llrs[i] = static_cast<int16_t>(base + jit);
                    }
                    if (p.rate >= BOBCAT_RATE_1_2) {
                        for (uint32_t e = 0u; e < 4u; ++e) {
                            const uint32_t pos = (tc * 97u + e * 61u) % tx_bits;
                            bulk_llrs[pos] = static_cast<int16_t>(-bulk_llrs[pos] / 4);
                        }
                    }

                    bobcat_rx_t brx = { &pol, { bulk_llrs, tx_bits, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                    size_t st_bytes = 0u;
                    CHECK(bobcat_vara_hf_state_bytes(&p, &st_bytes) == BOBCAT_OK);
                    bobcat_vara_state_t *vs_s = nullptr;
                    CHECK(bobcat_vara_hf_init(&scalar_ctx, &p, { st_s, st_bytes }, &vs_s) == BOBCAT_OK);
                    CHECK(bobcat_vara_hf_combine(&scalar_ctx, vs_s, &rnd, &brx, { ws_s, 2097152u }) == BOBCAT_OK);
                    uint8_t out_ref[256] = {};
                    bobcat_result_t brep_ref{};
                    bobcat_status_t bst_ref = bobcat_vara_hf_decode(&scalar_ctx, vs_s, { ws_s, 2097152u }, { out_ref, pay_bytes }, &brep_ref);

                    for (uint32_t ci = 0u; ci < num_ctxs; ++ci) {
                        CHECK(bobcat_vara_hf_control_encode(&active_ctxs[ci], &p, &rnd, { ws_t, 2097152u }, { ctrl_t, 16u }) == BOBCAT_OK);
                        CHECK(memcmp(ctrl_s, ctrl_t, 16u) == 0);

                        memset(&crnd_got, 0xAA, sizeof(crnd_got));
                        memset(&crep_got, 0xAA, sizeof(crep_got));
                        bobcat_status_t cst_got = bobcat_vara_hf_control_decode(
                            &active_ctxs[ci], &p, &crx, { ws_t, 2097152u }, &crnd_got, &crep_got);
                        CHECK(cst_got == cst_ref);
                        if (cst_ref == BOBCAT_OK) {
                            CHECK(memcmp(&crnd_ref, &crnd_got, sizeof(crnd_ref)) == 0);
                            CHECK(memcmp(&crep_ref, &crep_got, sizeof(crep_ref)) == 0);
                        }

                        CHECK(bobcat_vara_hf_encode(&active_ctxs[ci], &p, &rnd, { pay, pay_bytes }, { ws_t, 2097152u }, { tx_t, sizeof(tx_t) }) == BOBCAT_OK);
                        CHECK(memcmp(tx_s, tx_t, (tx_bits + 7u) >> 3u) == 0);

                        bobcat_vara_state_t *vs_t = nullptr;
                        CHECK(bobcat_vara_hf_init(&active_ctxs[ci], &p, { st_t, st_bytes }, &vs_t) == BOBCAT_OK);
                        CHECK(bobcat_vara_hf_combine(&active_ctxs[ci], vs_t, &rnd, &brx, { ws_t, 2097152u }) == BOBCAT_OK);
                        uint8_t out_got[256] = {};
                        bobcat_result_t brep_got{};
                        bobcat_status_t bst_got = bobcat_vara_hf_decode(&active_ctxs[ci], vs_t, { ws_t, 2097152u }, { out_got, pay_bytes }, &brep_got);
                        CHECK(bst_got == bst_ref);
                        if (bst_ref == BOBCAT_OK) {
                            CHECK(memcmp(out_ref, out_got, pay_bytes) == 0);
                            CHECK(memcmp(&brep_ref, &brep_got, sizeof(brep_ref)) == 0);
                        }
                    }
                }
            }
        }
    }

    // 2. Section 5.4 Sensitivity Gate A: HF Control (WAVA & eBCH) vs matched hard-input decoding (>= +1.0 dB at FER=1e-2)
    {
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
        pol.fa_bits = 24u;
        pol.odds_bits = 20u;
        pol.looks = 2u;

        int16_t ref_llrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) ref_llrs[i] = 4096; // +3 dB acquisition ref

        const double snrs[9] = { 0.5, 1.5, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5, 8.5 };
        const uint32_t ctrl_modes[2] = { BOBCAT_CONTROL_WAVA, BOBCAT_CONTROL_EBCH };
        for (uint32_t ctrl_mode : ctrl_modes) {
            bobcat_vara_hf_params_t p{};
            p.struct_bytes = sizeof(p);
            p.abi_version = BOBCAT_ABI_VERSION;
            p.k = 512u;
            p.rate = BOBCAT_RATE_1_2;
            p.control = ctrl_mode;
            p.session = 0x4242u;
            p.sequence = 0x1337u;
            bobcat_round_t rnd = { BOBCAT_HF_DATA, 0u, 0u, 0u, p.session, p.sequence, p.k, p.rate };
            uint8_t cw[16] = {};
            CHECK(bobcat_vara_hf_control_encode(&ctx, &p, &rnd, { ws_s, 2097152u }, { cw, 16u }) == BOBCAT_OK);

            double fer_soft[9], fer_hard[9];
            for (int si = 0; si < 9; ++si) {
                const double ebn0 = pow(10.0, snrs[si] / 10.0);
                const double sigma2 = 1.0 / (2.0 * 0.5 * ebn0); // R = 64/128 = 0.5
                const double sigma = sqrt(sigma2);
                SplitMix64 srng(0xC7810000ULL + ctrl_mode * 977ULL + static_cast<uint64_t>(si));
                uint32_t err_s = 0u, err_h = 0u;
                static constexpr uint32_t kTrials = 1200u;

                for (uint32_t tr = 0u; tr < kTrials; ++tr) {
                    int16_t soft_q8[128], hard_q8[128];
                    const int16_t hmag = quantize_bpsk_llr_q8(1.0, sigma2);
                    for (uint32_t i = 0u; i < 128u; i += 2u) {
                        double n0, n1;
                        srng.normal_pair(&n0, &n1);
                        const double y0 = (get_bit_msb(cw, i) ? -1.0 : 1.0) + sigma * n0;
                        const double y1 = (get_bit_msb(cw, i + 1u) ? -1.0 : 1.0) + sigma * n1;
                        soft_q8[i] = quantize_bpsk_llr_q8(y0, sigma2);
                        soft_q8[i + 1u] = quantize_bpsk_llr_q8(y1, sigma2);
                        hard_q8[i] = (y0 >= 0.0) ? hmag : static_cast<int16_t>(-hmag);
                        hard_q8[i + 1u] = (y1 >= 0.0) ? hmag : static_cast<int16_t>(-hmag);
                    }
                    bobcat_round_t out_r{};
                    bobcat_result_t rep{};
                    bobcat_rx_t rx_s = { &pol, { soft_q8, 128u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                    if (bobcat_vara_hf_control_decode(&ctx, &p, &rx_s, { ws_s, 2097152u }, &out_r, &rep) != BOBCAT_OK ||
                        out_r.kind != rnd.kind || out_r.rv != rnd.rv || out_r.repeat != rnd.repeat) {
                        ++err_s;
                    }
                    bobcat_rx_t rx_h = { &pol, { hard_q8, 128u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                    if (bobcat_vara_hf_control_decode(&ctx, &p, &rx_h, { ws_s, 2097152u }, &out_r, &rep) != BOBCAT_OK ||
                        out_r.kind != rnd.kind || out_r.rv != rnd.rv || out_r.repeat != rnd.repeat) {
                        ++err_h;
                    }
                }
                fer_soft[si] = static_cast<double>(err_s) / kTrials;
                fer_hard[si] = static_cast<double>(err_h) / kTrials;
            }
            const double db_soft = interp_crossing_db(snrs, fer_soft, 9, 0.01);
            const double db_hard = interp_crossing_db(snrs, fer_hard, 9, 0.01);
            const double gain = db_hard - db_soft;
            printf("  [HF Control %s] FER=1e-2 soft=%.2f dB vs hard=%.2f dB -> gain=+%.2f dB (gate >= +1.00 dB)\n",
                   ctrl_mode == BOBCAT_CONTROL_WAVA ? "WAVA" : "eBCH", db_soft, db_hard, gain);
            CHECK(gain >= 1.0);
        }
    }

    // 3. Section 5.4 Sensitivity Gate B: HF Bulk k=512 R=1/2 vs hard RS(128,64) carrying same U_k bytes (>= +1.5 dB!)
    {
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
        bobcat_vara_hf_params_t p = { sizeof(p), BOBCAT_ABI_VERSION, 512u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x1111u, 0x2222u, 0u };
        pol.fa_bits = 24u;
        pol.odds_bits = 20u;
        pol.looks = 12u;
        const auto vspec_1rv = bobcat::verify::make_vara_hf_bulk_cell_tag(p.k, p.rate);
        const auto *vrec_1rv = bobcat::verify::find_calibrated_cell_record(
            vspec_1rv, BOBCAT_MODEL_SIGN, pol.fa_bits, pol.odds_bits, pol.looks);
        CHECK(vrec_1rv != nullptr);
        uint8_t pay[54];
        for (uint32_t i = 0u; i < 54u; ++i) pay[i] = static_cast<uint8_t>(i * 7u + 3u);
        bobcat_round_t rnd = { BOBCAT_HF_DATA, 0u, 0u, 0u, p.session, p.sequence, 512u, BOBCAT_RATE_1_2 };
        uint8_t tx[128] = {};
        CHECK(bobcat_vara_hf_encode(&ctx, &p, &rnd, { pay, 54u }, { ws_s, 2097152u }, { tx, 128u }) == BOBCAT_OK);

        int16_t ref_llrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) ref_llrs[i] = 4096;

        // Note: RS(128, 64) over GF(2^8) corrects up to t = (128 - 64)/2 = 32 symbol (byte) errors out of 128 bytes!
        const double snrs[9] = { 1.5, 2.25, 3.0, 3.75, 4.5, 5.25, 6.0, 6.75, 7.5 };
        double fer_qc[9], fer_rs[9];
        for (int si = 0; si < 9; ++si) {
            const double ebn0 = pow(10.0, snrs[si] / 10.0);
            const double sigma2 = 1.0 / (2.0 * 0.5 * ebn0); // R = 512/1024 = 0.5
            const uint32_t pt_es_q20 = static_cast<uint32_t>(floor((0.5 * ebn0) * 1048576.0));
            bobcat::verify::set_policy_es_n0_q20(&pol, pt_es_q20);
            if (pt_es_q20 >= vrec_1rv->min_es_n0_q20) {
                pol.tail_mode = BOBCAT_TAIL_CELL;
                pol.calibration_id = vrec_1rv->calibration_id;
            } else {
                pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
                pol.calibration_id = 0u;
            }
            const double sigma = sqrt(sigma2);
            SplitMix64 srng(0xB01C512ULL + static_cast<uint64_t>(si));
            uint32_t err_qc = 0u, err_rs = 0u;
            static constexpr uint32_t kTrials = 800u;

            for (uint32_t tr = 0u; tr < kTrials; ++tr) {
                int16_t llrs[1024];
                uint32_t rs_byte_errs = 0u;
                for (uint32_t byte_i = 0u; byte_i < 128u; ++byte_i) {
                    bool byte_bad = false;
                    for (uint32_t b = 0u; b < 8u; b += 2u) {
                        double n0, n1;
                        srng.normal_pair(&n0, &n1);
                        const uint32_t idx0 = byte_i * 8u + b;
                        const uint32_t idx1 = idx0 + 1u;
                        const uint32_t bit0 = get_bit_msb(tx, idx0);
                        const uint32_t bit1 = get_bit_msb(tx, idx1);
                        const double y0 = (bit0 ? -1.0 : 1.0) + sigma * n0;
                        const double y1 = (bit1 ? -1.0 : 1.0) + sigma * n1;
                        llrs[idx0] = quantize_bpsk_llr_q8(y0, sigma2);
                        llrs[idx1] = quantize_bpsk_llr_q8(y1, sigma2);
                        if (((y0 < 0.0) ? 1u : 0u) != bit0 || ((y1 < 0.0) ? 1u : 0u) != bit1) {
                            byte_bad = true;
                        }
                    }
                    if (byte_bad) ++rs_byte_errs;
                }
                if (rs_byte_errs > 32u) ++err_rs;

                bobcat_vara_state_t *vs = nullptr;
                CHECK(bobcat_vara_hf_init(&ctx, &p, { st_s, 16896u }, &vs) == BOBCAT_OK);
                bobcat_rx_t rx = { &pol, { llrs, 1024u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                CHECK(bobcat_vara_hf_combine(&ctx, vs, &rnd, &rx, { ws_s, 2097152u }) == BOBCAT_OK);
                uint8_t dec[54] = {};
                bobcat_result_t rep{};
                if (bobcat_vara_hf_decode(&ctx, vs, { ws_s, 2097152u }, { dec, 54u }, &rep) != BOBCAT_OK ||
                    memcmp(dec, pay, 54u) != 0) {
                    ++err_qc;
                }
            }
            fer_qc[si] = static_cast<double>(err_qc) / kTrials;
            fer_rs[si] = static_cast<double>(err_rs) / kTrials;
        }
        const double db_qc = interp_crossing_db(snrs, fer_qc, 9, 0.01);
        const double db_rs = interp_crossing_db(snrs, fer_rs, 9, 0.01);
        const double gain = db_rs - db_qc;
        printf("  [HF Bulk k=512 R=1/2] FER=1e-2 QC-LDPC=%.2f dB vs hard RS(128,64)=%.2f dB -> gain=+%.2f dB (gate >= +1.50 dB)\n",
               db_qc, db_rs, gain);
        CHECK(gain >= 1.5);
    }

    // 4. Section 5.4 Sensitivity Gate C: HF QRN vs Uniform Variance across 2 HARQ rounds under severe burst QRN (>= +1.0 dB & >= 2x FER reduction!)
    {
        bobcat_context_t ctx{};
        CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
        bobcat_verify_policy_t pol{};
        CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
        bobcat_vara_hf_params_t p = { sizeof(p), BOBCAT_ABI_VERSION, 512u, BOBCAT_RATE_1_2, BOBCAT_CONTROL_WAVA, 0x3333u, 0x4444u, 0u };
        pol.fa_bits = 24u;
        pol.odds_bits = 20u;
        pol.looks = 16u;
        const auto vspec_2rv = bobcat::verify::make_vara_hf_bulk_cell_tag(p.k, p.rate, 17u, 2u);
        const auto *vrec_2rv = bobcat::verify::find_calibrated_cell_record(
            vspec_2rv, BOBCAT_MODEL_SIGN, pol.fa_bits, pol.odds_bits, pol.looks);
        CHECK(vrec_2rv != nullptr);
        uint8_t pay[54];
        for (uint32_t i = 0u; i < 54u; ++i) pay[i] = static_cast<uint8_t>(0xA5u ^ i);
        bobcat_round_t rnd0 = { BOBCAT_HF_DATA, 0u, 0u, 0u, p.session, p.sequence, 512u, BOBCAT_RATE_1_2 };
        bobcat_round_t rnd1 = { BOBCAT_HF_DATA, 1u, 0u, 0u, p.session, p.sequence, 512u, BOBCAT_RATE_1_2 };
        uint8_t tx0[128] = {}, tx1[80] = {};
        CHECK(bobcat_vara_hf_encode(&ctx, &p, &rnd0, { pay, 54u }, { ws_s, 2097152u }, { tx0, 128u }) == BOBCAT_OK);
        CHECK(bobcat_vara_hf_encode(&ctx, &p, &rnd1, { pay, 54u }, { ws_s, 2097152u }, { tx1, 80u }) == BOBCAT_OK);

        int16_t ref_llrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) ref_llrs[i] = 4096;

        // RV0 = 1024 bits (32 symbols x 32 tones), RV1 = 128 + 512 = 640 bits (20 symbols x 32 tones)
        const double snrs[8] = { 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0 };
        double fer_qrn[8], fer_uni[8];
        for (int si = 0; si < 8; ++si) {
            const double ebn0 = pow(10.0, snrs[si] / 10.0);
            const double sigma2 = 1.0 / (2.0 * (512.0 / 1664.0) * ebn0);
            const uint32_t pt_es_q20 = static_cast<uint32_t>(floor(((512.0 / 1664.0) * ebn0) * 1048576.0));
            bobcat::verify::set_policy_es_n0_q20(&pol, pt_es_q20);
            if (pt_es_q20 >= vrec_2rv->min_es_n0_q20) {
                pol.tail_mode = BOBCAT_TAIL_CELL;
                pol.calibration_id = vrec_2rv->calibration_id;
            } else {
                pol.tail_mode = BOBCAT_TAIL_ANALYTIC;
                pol.calibration_id = 0u;
            }
            const double sigma = sqrt(sigma2);
            const uint32_t nom_q24 = static_cast<uint32_t>(floor(sigma2 * 16777216.0 + 0.5));
            SplitMix64 srng(0x77770000ULL + static_cast<uint64_t>(si));
            uint32_t err_q = 0u, err_u = 0u;
            static constexpr uint32_t kTrials = 600u;

            for (uint32_t tr = 0u; tr < kTrials; ++tr) {
                auto sim_burst_round = [&](const uint8_t *tx_bits_msb, uint32_t n_sym,
                                           int16_t *out_qrn_q8, int16_t *out_uni_q8) {
                    int16_t pilots_q12[32 * 9];
                    int16_t matched_q12[32 * 32];
                    uint32_t var_q24[32];
                    bool in_burst = false;
                    for (uint32_t sym = 0u; sym < n_sym; ++sym) {
                        const double u_tr = srng.uniform01();
                        if (!in_burst && u_tr < 0.08) in_burst = true;
                        else if (in_burst && u_tr < 0.50) in_burst = false;
                        const double s_mult = in_burst ? 10.0 : 1.0; // 100x variance multiplier in burst!
                        for (uint32_t pi = 0u; pi < 9u; ++pi) {
                            double n0, n1;
                            srng.normal_pair(&n0, &n1);
                            double r = sigma * s_mult * n0 * 4096.0;
                            if (r > 32767.0) r = 32767.0;
                            if (r < -32768.0) r = -32768.0;
                            pilots_q12[sym * 9u + pi] = static_cast<int16_t>(floor(r + 0.5));
                        }
                        for (uint32_t ti = 0u; ti < 32u; ti += 2u) {
                            double n0, n1;
                            srng.normal_pair(&n0, &n1);
                            const uint32_t b0 = get_bit_msb(tx_bits_msb, sym * 32u + ti);
                            const uint32_t b1 = get_bit_msb(tx_bits_msb, sym * 32u + ti + 1u);
                            const double y0 = (b0 ? -1.0 : 1.0) + sigma * s_mult * n0;
                            const double y1 = (b1 ? -1.0 : 1.0) + sigma * s_mult * n1;
                            double q0 = floor(y0 * 4096.0 + 0.5);
                            double q1 = floor(y1 * 4096.0 + 0.5);
                            if (q0 > 32767.0) q0 = 32767.0;
                            if (q0 < -32768.0) q0 = -32768.0;
                            if (q1 > 32767.0) q1 = 32767.0;
                            if (q1 < -32768.0) q1 = -32768.0;
                            matched_q12[sym * 32u + ti] = static_cast<int16_t>(q0);
                            matched_q12[sym * 32u + ti + 1u] = static_cast<int16_t>(q1);
                            // Uniform variance baseline assumes clean nominal sigma2 across all symbols!
                            out_uni_q8[sym * 32u + ti] = quantize_bpsk_llr_q8(y0, sigma2);
                            out_uni_q8[sym * 32u + ti + 1u] = quantize_bpsk_llr_q8(y1, sigma2);
                        }
                    }
                    bobcat_qrn_params_t qp = {
                        sizeof(qp), BOBCAT_ABI_VERSION, n_sym, 32u, 9u,
                        (nom_q24 > 16u ? nom_q24 / 16u : 1u), nom_q24, 0u
                    };
                    bobcat_vara_hf_qrn(&ctx, &qp,
                        { pilots_q12, n_sym * 9u * sizeof(int16_t) },
                        { matched_q12, n_sym * 32u * sizeof(int16_t) },
                        { var_q24, n_sym * sizeof(uint32_t) },
                        { out_qrn_q8, n_sym * 32u * sizeof(int16_t) });
                };

                int16_t q0[1024], u0[1024], q1[640], u1[640];
                sim_burst_round(tx0, 32u, q0, u0);
                sim_burst_round(tx1, 20u, q1, u1);

                bobcat_vara_state_t *vsq = nullptr, *vsu = nullptr;
                CHECK(bobcat_vara_hf_init(&ctx, &p, { st_s, 16896u }, &vsq) == BOBCAT_OK);
                CHECK(bobcat_vara_hf_init(&ctx, &p, { st_t, 16896u }, &vsu) == BOBCAT_OK);
                bobcat_rx_t rx_q0 = { &pol, { q0, 1024u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                bobcat_rx_t rx_q1 = { &pol, { q1, 640u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                bobcat_rx_t rx_u0 = { &pol, { u0, 1024u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                bobcat_rx_t rx_u1 = { &pol, { u1, 640u, 16u, 0u }, { ref_llrs, 128u, 16u, 0u } };
                CHECK(bobcat_vara_hf_combine(&ctx, vsq, &rnd0, &rx_q0, { ws_s, 2097152u }) == BOBCAT_OK);
                CHECK(bobcat_vara_hf_combine(&ctx, vsq, &rnd1, &rx_q1, { ws_s, 2097152u }) == BOBCAT_OK);
                CHECK(bobcat_vara_hf_combine(&ctx, vsu, &rnd0, &rx_u0, { ws_t, 2097152u }) == BOBCAT_OK);
                CHECK(bobcat_vara_hf_combine(&ctx, vsu, &rnd1, &rx_u1, { ws_t, 2097152u }) == BOBCAT_OK);

                uint8_t dec[54];
                bobcat_result_t rep{};
                if (bobcat_vara_hf_decode(&ctx, vsq, { ws_s, 2097152u }, { dec, 54u }, &rep) != BOBCAT_OK ||
                    memcmp(dec, pay, 54u) != 0) ++err_q;
                if (bobcat_vara_hf_decode(&ctx, vsu, { ws_t, 2097152u }, { dec, 54u }, &rep) != BOBCAT_OK ||
                    memcmp(dec, pay, 54u) != 0) ++err_u;
            }
            fer_qrn[si] = static_cast<double>(err_q) / kTrials;
            fer_uni[si] = static_cast<double>(err_u) / kTrials;
        }
        const double db_qrn = interp_crossing_db(snrs, fer_qrn, 8, 0.01);
        const double db_uni = interp_crossing_db(snrs, fer_uni, 8, 0.01);
        const double gain = db_uni - db_qrn;
        printf("  [HF QRN 2-round burst] FER=1e-2 QRN=%.2f dB vs Uniform=%.2f dB -> gain=+%.2f dB, 3dB FER %.4f vs %.4f\n",
               db_qrn, db_uni, gain, fer_qrn[3], fer_uni[3]);
        CHECK(gain >= 1.0);
        CHECK(fer_uni[3] >= 2.0 * (fer_qrn[3] > 1e-4 ? fer_qrn[3] : 1e-4));
    }

    printf("PASS: test_vara_hf_differential (7-ISA bit-exactness across all 25 QC cells + all 3 Section 5.4 dB gates)\n");
    return 0;
}
