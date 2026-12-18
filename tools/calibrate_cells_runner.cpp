/*
 * Bobcat (BOBCAT_1.0 v1.0.1) — Multi-threaded Holdout H1 Cell Calibration Runner
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Runs N >= 10,000,000 (18,000,000 for F=24 VARA_HF) independent holdout BPSK AWGN H1
 * trials per registered observation cell using the real BOBCAT_1.0 decoder entry points
 * and emits raw empirical counts (n_trials, n_event_t, n_false_event_t) for tools/gen_cells.py.
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

#include "generated/logadd.inc"

#ifndef BOBCAT_RUNNER_TABLE_PATH
#error "Define BOBCAT_RUNNER_TABLE_PATH to the generated runner table .inc"
#endif
#include BOBCAT_RUNNER_TABLE_PATH

struct SplitMix64 {
    uint64_t state;
    explicit SplitMix64(uint64_t seed) noexcept : state(seed) {}
    uint64_t next() noexcept {
        uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27u)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31u);
    }
};

struct AlignedBuf {
    void *ptr = nullptr;
    size_t cap = 0u;
    explicit AlignedBuf(size_t bytes) {
        cap = ((bytes + 63u) / 64u) * 64u;
        if (cap == 0u) cap = 64u;
        if (posix_memalign(&ptr, 64u, cap) != 0) {
            std::fprintf(stderr, "posix_memalign(%zu) failed\n", cap);
            std::abort();
        }
        std::memset(ptr, 0, cap);
    }
    ~AlignedBuf() {
        std::free(ptr);
    }
    AlignedBuf(const AlignedBuf &) = delete;
    AlignedBuf &operator=(const AlignedBuf &) = delete;
    bobcat_rw_t rw(size_t n = 0u) const noexcept {
        return { ptr, (n == 0u) ? cap : n };
    }
};

// Exact inverse normal CDF Phi^{-1}(p) via 12-step Newton-Raphson on std::erfc
static double inv_norm_cdf(double p) noexcept {
    // Acklam rational initial guess
    double x = 0.0;
    const double q = p - 0.5;
    if (std::fabs(q) <= 0.425) {
        const double r = 0.180625 - q * q;
        x = q * (((((((2509.0809287301226727 * r + 33430.575583588128105) * r +
                      67265.770927008700853) * r + 45921.953931549871457) * r +
                    13731.693765509461125) * r + 1971.5909503065514427) * r +
                  133.14166789178437745) * r + 3.387132872796366608) /
            (((((((5226.495278852854561 * r + 28729.085735721942674) * r +
                  39307.89580009271061) * r + 21213.794301586595867) * r +
                5394.1960214247511077) * r + 687.1870074920579083) * r +
              42.313330701600911252) * r + 1.0);
    } else {
        const double r = std::sqrt(-std::log((q < 0.0) ? p : (1.0 - p)));
        x = (2.515517 + 0.802853 * r + 0.010328 * r * r) /
            (1.0 + 1.432788 * r + 0.189269 * r * r + 0.001308 * r * r * r);
        if (q < 0.0) x = -x;
        x = r - (2.515517 + 0.802853 * r + 0.010328 * r * r) /
                (1.0 + 1.432788 * r + 0.189269 * r * r + 0.001308 * r * r * r);
        if (q < 0.0) x = -x;
        else x = -x, x = -x;
    }
    static constexpr double kInvSqrt2 = 0.70710678118654752440;
    static constexpr double kSqrt2Pi  = 2.50662827463100050242;
    for (int it = 0; it < 12; ++it) {
        const double cdf = 0.5 * std::erfc(-x * kInvSqrt2);
        const double pdf = std::exp(-0.5 * x * x) / kSqrt2Pi;
        if (pdf > 1e-300) {
            x -= (cdf - p) / pdf;
        }
    }
    return x;
}

struct AwgnQ8Lut {
    int16_t bit0_q8[65536];
    int16_t bit1_q8[65536];

    void init(int32_t es_n0_cdb) noexcept {
        const double esn0 = std::pow(10.0, static_cast<double>(es_n0_cdb) / 1000.0);
        const double sigma2 = 1.0 / (2.0 * esn0);
        const double sigma = std::sqrt(sigma2);
        const double scale_q8 = (2.0 / (sigma2 * std::log(2.0))) * 256.0;
        for (uint32_t i = 0u; i < 65536u; ++i) {
            const double p = (static_cast<double>(i) + 0.5) / 65536.0;
            const double z = inv_norm_cdf(p);
            const auto clamp_i16 = [](double v) noexcept -> int16_t {
                const double r = std::nearbyint(v);
                if (r > 32767.0) return 32767;
                if (r < -32767.0) return -32767;
                return static_cast<int16_t>(r);
            };
            bit0_q8[i] = clamp_i16((1.0 + sigma * z) * scale_q8);
            bit1_q8[i] = clamp_i16((-1.0 + sigma * z) * scale_q8);
        }
    }
};

static inline uint32_t get_bit_msb(const uint8_t *buf, uint32_t i) noexcept {
    return (static_cast<uint32_t>(buf[i >> 3u]) >> (7u - (i & 7u))) & 1u;
}

static inline void set_bit_msb(uint8_t *buf, uint32_t i, uint32_t b) noexcept {
    const uint8_t mask = static_cast<uint8_t>(1u << (7u - (i & 7u)));
    if (b != 0u) buf[i >> 3u] |= mask;
    else buf[i >> 3u] &= static_cast<uint8_t>(~mask);
}

static inline void sample_bpsk_bits_q8(
    SplitMix64 &rng,
    const AwgnQ8Lut &lut,
    const uint8_t *cw_msb,
    uint32_t n_bits,
    int16_t *dst_q8) noexcept {
    uint32_t i = 0u;
    while (i + 4u <= n_bits) {
        const uint64_t r = rng.next();
        const uint16_t u0 = static_cast<uint16_t>(r & 0xFFFFu);
        const uint16_t u1 = static_cast<uint16_t>((r >> 16u) & 0xFFFFu);
        const uint16_t u2 = static_cast<uint16_t>((r >> 32u) & 0xFFFFu);
        const uint16_t u3 = static_cast<uint16_t>((r >> 48u) & 0xFFFFu);
        dst_q8[i + 0u] = get_bit_msb(cw_msb, i + 0u) ? lut.bit1_q8[u0] : lut.bit0_q8[u0];
        dst_q8[i + 1u] = get_bit_msb(cw_msb, i + 1u) ? lut.bit1_q8[u1] : lut.bit0_q8[u1];
        dst_q8[i + 2u] = get_bit_msb(cw_msb, i + 2u) ? lut.bit1_q8[u2] : lut.bit0_q8[u2];
        dst_q8[i + 3u] = get_bit_msb(cw_msb, i + 3u) ? lut.bit1_q8[u3] : lut.bit0_q8[u3];
        i += 4u;
    }
    if (i < n_bits) {
        uint64_t r = rng.next();
        for (; i < n_bits; ++i) {
            const uint16_t u = static_cast<uint16_t>(r & 0xFFFFu);
            dst_q8[i] = get_bit_msb(cw_msb, i) ? lut.bit1_q8[u] : lut.bit0_q8[u];
            r >>= 16u;
        }
    }
}

static inline void sample_ref_zeros_q8(
    SplitMix64 &rng,
    const AwgnQ8Lut &lut,
    uint32_t n_ref,
    int16_t *dst_q8) noexcept {
    uint32_t i = 0u;
    while (i + 4u <= n_ref) {
        const uint64_t r = rng.next();
        dst_q8[i + 0u] = lut.bit0_q8[r & 0xFFFFu];
        dst_q8[i + 1u] = lut.bit0_q8[(r >> 16u) & 0xFFFFu];
        dst_q8[i + 2u] = lut.bit0_q8[(r >> 32u) & 0xFFFFu];
        dst_q8[i + 3u] = lut.bit0_q8[(r >> 48u) & 0xFFFFu];
        i += 4u;
    }
    if (i < n_ref) {
        uint64_t r = rng.next();
        for (; i < n_ref; ++i) {
            dst_q8[i] = lut.bit0_q8[r & 0xFFFFu];
            r >>= 16u;
        }
    }
}

static void score_template_q8_local(
    const int16_t *llrs_q8,
    const uint8_t *tmpl_msb,
    uint32_t n_bits,
    uint32_t log2_m_bits,
    int64_t *out_lo_q16,
    int64_t *out_hi_q16) noexcept {
    int64_t common_lo = 0;
    int64_t common_hi = 0;
    int64_t dis_q8 = 0;
    for (uint32_t i = 0u; i < n_bits; ++i) {
        const int32_t ell = llrs_q8[i];
        const uint32_t mag = static_cast<uint32_t>(ell < 0 ? -ell : ell);
        const uint32_t bit = (tmpl_msb != nullptr) ? get_bit_msb(tmpl_msb, i) : 0u;
        if ((bit == 0u && ell < 0) || (bit != 0u && ell > 0)) {
            dis_q8 += static_cast<int64_t>(mag);
        }
        const uint32_t idx = (mag <= 8192u) ? mag : 8193u;
        const int64_t corr_lo = (idx <= 8192u) ? static_cast<int64_t>(kLogAddCeilQ16[idx]) : int64_t{1};
        const int64_t corr_hi = (idx <= 8192u) ? static_cast<int64_t>(kLogAddFloorQ16[idx]) : int64_t{0};
        common_lo += int64_t{65536} - corr_lo;
        common_hi += int64_t{65536} - corr_hi;
    }
    const int64_t prior_q16 = static_cast<int64_t>(log2_m_bits) * int64_t{65536};
    const int64_t dist_q16 = dis_q8 * int64_t{256};
    *out_lo_q16 = common_lo - dist_q16 - prior_q16;
    *out_hi_q16 = common_hi - dist_q16 - prior_q16;
}

static uint32_t make_wsjtx_std_call28(uint32_t seed_idx) noexcept {
    static constexpr uint32_t kBase = 2063592u + 4194304u; // NTOKENS + MAX22
    const uint32_t i1 = 11u + (seed_idx % 15u);            // A..O (never Q=27)
    const uint32_t i2 = 10u + ((seed_idx / 3u) % 15u);     // A..O (never Q=26)
    const uint32_t i3 = seed_idx % 10u;                    // 0..9
    const uint32_t i4 = 1u + (seed_idx % 26u);             // A..Z
    const uint32_t i5 = 1u + ((seed_idx * 5u) % 26u);      // A..Z
    const uint32_t i6 = 1u + ((seed_idx * 11u) % 26u);     // A..Z
    const uint32_t n = ((((i1 * 36u + i2) * 10u + i3) * 27u + i4) * 27u + i5) * 27u + i6;
    return kBase + n;
}

static void make_valid_ft8_msg77(uint32_t idx, uint8_t out10[10]) noexcept {
    // Valid Type-1 FT8 77-bit payload: n28a (28b) | ipa (1b) | n28b (28b) | ipb (1b) | ir (1b) | igrid4 (15b) | i3=1 (3b)
    const uint32_t n28a = make_wsjtx_std_call28(idx + 1u);
    const uint32_t n28b = make_wsjtx_std_call28(idx + 97u);
    const uint32_t igrid = 1000u + (idx * 193u) % 30000u;
    std::memset(out10, 0, 10u);
    uint32_t pos = 0u;
    auto put_bits = [&](uint32_t val, uint32_t width) noexcept {
        for (uint32_t b = 0u; b < width; ++b) {
            set_bit_msb(out10, pos++, (val >> (width - 1u - b)) & 1u);
        }
    };
    put_bits(n28a, 28u);
    put_bits(0u, 1u);
    put_bits(n28b, 28u);
    put_bits(0u, 1u);
    put_bits(0u, 1u);
    put_bits(igrid, 15u);
    put_bits(1u, 3u); // i3 = 1
}

struct LdpcDim { uint32_t n_wire; uint32_t u_bits; uint32_t req_sync; };
static constexpr LdpcDim kLdpcDims[23] = {
    { 0u, 0u, 0u },
    { 174u, 77u, 1u },    // 1 FT8
    { 128u, 72u, 1u },    // 2 MSK80
    { 128u, 77u, 1u },    // 3 MSK90
    { 240u, 77u, 1u },    // 4 FST101
    { 240u, 50u, 1u },    // 5 FST74
    { 128u, 64u, 0u },    // 6 TC128
    { 256u, 128u, 0u },   // 7 TC256
    { 512u, 256u, 0u },   // 8 TC512
    { 112u, 56u, 0u },    // 9 HRA56
    { 224u, 112u, 0u },   // 10 HRA112
    { 256u, 128u, 0u },   // 11 C2_128_256
    { 512u, 256u, 0u },   // 12 C2_256_512
    { 504u, 396u, 0u },   // 13 HRAB396
    { 2580u, 2064u, 0u }, // 14 H2064_516
    { 2048u, 1024u, 0u }, // 15 C2_1024_2048
    { 8192u, 4096u, 0u }, // 16 C2_4096_8192
    { 256u, 112u, 1u },   // 17 DATAC0
    { 8192u, 4080u, 1u }, // 18 DATAC1
    { 2048u, 1008u, 1u }, // 19 DATAC3
    { 1472u, 432u, 1u },  // 20 DATAC4
    { 384u, 112u, 1u },   // 21 DATAC13
    { 420u, 312u, 0u },   // 22 C2_2020
};

struct ShortDim { uint32_t data_bits; uint32_t obs_bits; uint32_t data_bytes; uint32_t obs_bytes; };
static constexpr ShortDim kShortDims[9] = {
    { 0u, 0u, 0u, 0u },
    { 12u, 24u, 2u, 3u }, // 1 M17
    { 21u, 31u, 3u, 4u }, // 2 POCSAG31
    { 21u, 32u, 3u, 4u }, // 3 POCSAG32
    { 10u, 15u, 2u, 2u }, // 4 BT15
    { 10u, 54u, 2u, 7u }, // 5 BT_HEC
    { 56u, 64u, 7u, 8u }, // 6 TC63
    { 16u, 64u, 2u, 8u }, // 7 P25_NID
    { 7u,  16u, 1u, 2u }, // 8 DMR_QR16
};

static uint32_t qr_encode_word(uint32_t profile, uint32_t val) noexcept {
    if (profile == BOBCAT_QR_FORMAT) {
        const uint32_t sh = val << 10u;
        uint32_t rem = sh;
        for (int b = 14; b >= 10; --b) {
            if (((rem >> static_cast<uint32_t>(b)) & 1u) != 0u) {
                rem ^= (0x537u << (static_cast<uint32_t>(b) - 10u));
            }
        }
        return (sh ^ rem) ^ 0x5412u;
    }
    const uint32_t sh = val << 12u;
    uint32_t rem = sh;
    for (int b = 17; b >= 12; --b) {
        if (((rem >> static_cast<uint32_t>(b)) & 1u) != 0u) {
            rem ^= (0x1F25u << (static_cast<uint32_t>(b) - 12u));
        }
    }
    return sh ^ rem;
}

struct CellRawResult {
    uint64_t n_trials = 0ULL;
    uint64_t n_event_t = 0ULL;
    uint64_t n_false_event_t = 0ULL;
};

static CellRawResult run_one_cell(
    const bobcat_context_t &ctx,
    const RunnerCellSpec &spec,
    unsigned nthreads,
    uint64_t max_trials_cap) {
    const uint64_t eff_trials = (max_trials_cap > 0ULL && max_trials_cap < spec.n_trials) ? max_trials_cap : spec.n_trials;
    bobcat_verify_policy_t pol{};
    if (bobcat_verify_policy_init(&pol, sizeof(pol)) != BOBCAT_OK) std::abort();
    pol.model = spec.model;
    pol.tail_mode = BOBCAT_TAIL_CELL;
    pol.fa_bits = spec.fa_bits;
    pol.odds_bits = spec.odds_bits;
    pol.looks = spec.looks;
    pol.calibration_id = bobcat::verify::find_calibrated_cell_id(spec.decoder_tag, pol);
    if (pol.calibration_id == 0u) {
        std::fprintf(stderr, "Missing bootstrap calibration_id for %s (tag=0x%08x)\n",
                     spec.profile, spec.decoder_tag);
        std::abort();
    }

    auto glut = std::make_unique<AwgnQ8Lut>();
    glut->init(spec.es_n0_cdb);

    static constexpr uint32_t kBank = 64u;
    std::vector<std::vector<uint8_t>> msg_bank(kBank);
    std::vector<std::vector<uint8_t>> cw_bank(kBank);
    std::vector<uint8_t> custom_osd_gen;
    std::vector<uint8_t> rs_er_mask;
    uint32_t cw_bits = 0u;
    uint32_t msg_bytes = 0u;
    uint32_t ref_bits = 0u;
    size_t ws_bytes = 65536u;
    size_t vara_st_bytes = 0u;

    bobcat_rs1b_params_t p_rs{};
    bobcat_qr_header_params_t p_qr{};
    bobcat_golay_short_params_t p_sh{};
    bobcat_viterbi_wava_params_t p_vit{};
    bobcat_mlse_params_t p_ml{};
    bobcat_osd_params_t p_osd{};
    bobcat_ldpc_hf_params_t p_ldpc{};
    bobcat_vara_hf_params_t p_vara{};
    bobcat_round_t vara_r0{};

    SplitMix64 setup_rng(spec.seed ^ 0xA5A55A5AF0F00F0FULL);
    AlignedBuf setup_ws(2097152u);

    if (spec.family_id == 0u) {
        // Standalone bobcat_verify: 64 distinct 128-bit templates
        cw_bits = 128u;
        msg_bytes = 16u;
        ref_bits = 64u;
        if (bobcat_verify_workspace_bytes(64u, &ws_bytes) != BOBCAT_OK) std::abort();
        for (uint32_t b = 0u; b < kBank; ++b) {
            msg_bank[b].resize(16u);
            for (uint32_t j = 0u; j < 16u; ++j) {
                msg_bank[b][j] = static_cast<uint8_t>(setup_rng.next() & 0xFFu);
            }
            msg_bank[b][0] = static_cast<uint8_t>(b); // guarantee 64 distinct codewords
            cw_bank[b] = msg_bank[b];
        }
    } else if (spec.family_id == 1u) {
        p_rs.struct_bytes = sizeof(p_rs);
        p_rs.abi_version = BOBCAT_ABI_VERSION;
        p_rs.n = spec.p[0];
        p_rs.k = spec.p[1];
        p_rs.polynomial = spec.p[2];
        p_rs.fcr = spec.p[3];
        p_rs.prim = spec.p[4];
        p_rs.basis = spec.p[5];
        p_rs.soft_mode = spec.p[6];
        if (bobcat_rs1b_workspace_bytes(&p_rs, 1u, &ws_bytes) != BOBCAT_OK) std::abort();
        cw_bits = p_rs.n * 8u;
        msg_bytes = p_rs.n; // rs1b_decode_soft outputs full n-byte corrected codeword
        ref_bits = 0u;
        if (p_rs.soft_mode == BOBCAT_RS_BIT_ERASURES) {
            rs_er_mask.assign(p_rs.n, 0u);
            for (uint32_t u = 0u; u < 16u; ++u) rs_er_mask[u] = 0xFFu; // 128 erased bits
        }
        for (uint32_t b = 0u; b < kBank; ++b) {
            std::vector<uint8_t> m(p_rs.k);
            for (uint32_t j = 0u; j < p_rs.k; ++j) m[j] = static_cast<uint8_t>(setup_rng.next());
            cw_bank[b].resize(p_rs.n);
            if (bobcat_rs1b_encode(&ctx, &p_rs, 1u, { m.data(), p_rs.k }, setup_ws.rw(ws_bytes),
                                   { cw_bank[b].data(), p_rs.n }) != BOBCAT_OK) std::abort();
            msg_bank[b] = cw_bank[b];
        }
    } else if (spec.family_id == 2u) {
        p_qr = { sizeof(p_qr), BOBCAT_ABI_VERSION, spec.p[0], spec.p[1] };
        if (bobcat_qr_header_workspace_bytes(&p_qr, &ws_bytes) != BOBCAT_OK) std::abort();
        const uint32_t wlen = (p_qr.profile == BOBCAT_QR_FORMAT) ? 15u : 18u;
        cw_bits = wlen * p_qr.copies;
        msg_bytes = 1u;
        ref_bits = 0u;
        for (uint32_t b = 0u; b < kBank; ++b) {
            const uint8_t sym = (p_qr.profile == BOBCAT_QR_FORMAT)
                ? static_cast<uint8_t>(b & 31u)
                : static_cast<uint8_t>(7u + (b % 34u));
            msg_bank[b] = { sym };
            const uint32_t wbits = qr_encode_word(p_qr.profile, sym);
            cw_bank[b].assign((cw_bits + 7u) / 8u, 0u);
            for (uint32_t c = 0u; c < p_qr.copies; ++c) {
                for (uint32_t j = 0u; j < wlen; ++j) {
                    set_bit_msb(cw_bank[b].data(), c * wlen + j, (wbits >> (wlen - 1u - j)) & 1u);
                }
            }
        }
    } else if (spec.family_id == 3u) {
        p_sh.struct_bytes = sizeof(p_sh);
        p_sh.abi_version = BOBCAT_ABI_VERSION;
        p_sh.profile = spec.p[0];
        p_sh.algorithm = spec.p[1];
        p_sh.uap = (p_sh.profile == BOBCAT_SHORT_BT_HEC) ? 0x47u : 0u;
        if (bobcat_golay_short_workspace_bytes(&p_sh, &ws_bytes) != BOBCAT_OK) std::abort();
        const ShortDim d = kShortDims[p_sh.profile];
        cw_bits = d.obs_bits;
        msg_bytes = d.data_bytes;
        ref_bits = 48u;
        static constexpr uint8_t kLegalDuids[7] = { 0, 3, 5, 7, 10, 12, 15 };
        for (uint32_t b = 0u; b < kBank; ++b) {
            msg_bank[b].assign(d.data_bytes, 0u);
            for (uint32_t j = 0u; j < d.data_bytes; ++j) {
                msg_bank[b][j] = static_cast<uint8_t>(setup_rng.next());
            }
            if ((d.data_bits & 7u) != 0u) {
                msg_bank[b].back() &= static_cast<uint8_t>(0xFFu << (8u - (d.data_bits & 7u)));
            }
            msg_bank[b][0] |= 0x80u; // non-zero
            if (p_sh.profile == BOBCAT_SHORT_P25_NID) {
                msg_bank[b][1] = static_cast<uint8_t>((msg_bank[b][1] & 0xF0u) | kLegalDuids[b % 7u]);
            }
            cw_bank[b].assign(d.obs_bytes, 0u);
            if (bobcat_golay_short_encode(&ctx, &p_sh, { msg_bank[b].data(), d.data_bytes },
                                          setup_ws.rw(ws_bytes),
                                          { cw_bank[b].data(), d.obs_bytes }) != BOBCAT_OK) std::abort();
        }
    } else if (spec.family_id == 4u) {
        p_vit.struct_bytes = sizeof(p_vit);
        p_vit.abi_version = BOBCAT_ABI_VERSION;
        p_vit.constraint = spec.p[0];
        p_vit.data_bits = spec.p[1];
        p_vit.g0 = spec.p[2];
        p_vit.g1 = spec.p[3];
        p_vit.invert = spec.p[4];
        p_vit.termination = spec.p[5];
        p_vit.profile = spec.p[6];
        p_vit.list = spec.p[7];
        if (spec.p[8] != 0u) {
            p_vit.puncture = 0x1BBBBBBBBBBBBBBBULL;
            p_vit.period = 61u;
        } else {
            p_vit.puncture = 1ULL;
            p_vit.period = 1u;
        }
        if (bobcat_viterbi_wava_workspace_bytes(&p_vit, &ws_bytes) != BOBCAT_OK) std::abort();
        const uint32_t user_bits = (p_vit.profile == BOBCAT_TRELLIS_M17_LSF) ? 224u : p_vit.data_bits;
        msg_bytes = (user_bits + 7u) / 8u;
        if (p_vit.profile == BOBCAT_TRELLIS_M17_LSF) {
            cw_bits = 368u;
        } else if (p_vit.termination == BOBCAT_TAIL_BITING) {
            cw_bits = 2u * p_vit.data_bits;
        } else {
            cw_bits = 2u * (p_vit.data_bits + p_vit.constraint - 1u);
        }
        const uint32_t cw_bytes = (cw_bits + 7u) / 8u;
        ref_bits = 64u;
        for (uint32_t b = 0u; b < kBank; ++b) {
            msg_bank[b].assign(msg_bytes, 0u);
            for (uint32_t j = 0u; j < msg_bytes; ++j) msg_bank[b][j] = static_cast<uint8_t>(setup_rng.next());
            if ((user_bits & 7u) != 0u) {
                msg_bank[b].back() &= static_cast<uint8_t>(0xFFu << (8u - (user_bits & 7u)));
            }
            msg_bank[b][0] |= 1u;
            cw_bank[b].assign(cw_bytes, 0u);
            if (bobcat_viterbi_wava_encode(&ctx, &p_vit, { msg_bank[b].data(), msg_bytes },
                                           setup_ws.rw(ws_bytes),
                                           { cw_bank[b].data(), cw_bytes }) != BOBCAT_OK) std::abort();
        }
    } else if (spec.family_id == 6u) {
        p_ml.struct_bytes = sizeof(p_ml);
        p_ml.abi_version = BOBCAT_ABI_VERSION;
        p_ml.line_code = spec.p[0];
        p_ml.data_bits = spec.p[1];
        p_ml.m = spec.p[2];
        p_ml.list = spec.p[3];
        p_ml.last_level = 1u;
        p_ml.last_bit = (p_ml.line_code == BOBCAT_FM0) ? 0u : 1u;
        if (bobcat_mlse_workspace_bytes(&p_ml, &ws_bytes) != BOBCAT_OK) std::abort();
        msg_bytes = (p_ml.data_bits + 7u) / 8u;
        cw_bits = 2u * p_ml.data_bits;
        ref_bits = 64u;
        for (uint32_t b = 0u; b < kBank; ++b) {
            msg_bank[b].assign(msg_bytes, 0u);
            for (uint32_t j = 0u; j < msg_bytes; ++j) msg_bank[b][j] = static_cast<uint8_t>(setup_rng.next());
            cw_bank[b].assign((cw_bits + 7u) / 8u, 0u);
            uint32_t l = p_ml.last_level;
            uint32_t pb = p_ml.last_bit;
            for (uint32_t t = 0u; t < p_ml.data_bits; ++t) {
                const uint32_t bit = get_bit_msb(msg_bank[b].data(), t);
                uint32_t a = 0u, d = 0u;
                if (p_ml.line_code == BOBCAT_FM0) {
                    a = l ^ 1u;
                    d = a ^ (1u - bit);
                    l = d;
                } else {
                    a = l ^ ((1u - pb) & (1u - bit));
                    d = a ^ bit;
                    l = d;
                    pb = bit;
                }
                set_bit_msb(cw_bank[b].data(), 2u * t, a);
                set_bit_msb(cw_bank[b].data(), 2u * t + 1u, d);
            }
        }
    } else if (spec.family_id == 7u) {
        p_osd.struct_bytes = sizeof(p_osd);
        p_osd.abi_version = BOBCAT_ABI_VERSION;
        p_osd.profile = spec.p[0];
        p_osd.n = spec.p[1];
        p_osd.k = spec.p[2];
        p_osd.order = spec.p[3];
        if (p_osd.profile == BOBCAT_OSD_CUSTOM) {
            const size_t row_bytes = (p_osd.n + 7u) / 8u;
            custom_osd_gen.assign(p_osd.k * row_bytes, 0u);
            SplitMix64 grng(0xC0570D00ULL ^ (p_osd.n << 8u) ^ p_osd.k);
            for (uint32_t r = 0u; r < p_osd.k; ++r) {
                uint8_t *row = custom_osd_gen.data() + r * row_bytes;
                set_bit_msb(row, r, 1u);
                for (uint32_t j = p_osd.k; j < p_osd.n; ++j) {
                    if ((grng.next() & 1ULL) != 0ULL) set_bit_msb(row, j, 1u);
                }
            }
            p_osd.generator = { custom_osd_gen.data(), custom_osd_gen.size() };
        }
        if (bobcat_osd_workspace_bytes(&p_osd, &ws_bytes) != BOBCAT_OK) std::abort();
        cw_bits = p_osd.n;
        msg_bytes = (p_osd.k + 7u) / 8u;
        const uint32_t cw_bytes = (p_osd.n + 7u) / 8u;
        ref_bits = ((p_osd.n - p_osd.k) < 32u || pol.model == BOBCAT_MODEL_REFERENCE) ? 48u : 0u;
        for (uint32_t b = 0u; b < kBank; ++b) {
            msg_bank[b].assign(msg_bytes, 0u);
            for (uint32_t j = 0u; j < msg_bytes; ++j) msg_bank[b][j] = static_cast<uint8_t>(setup_rng.next());
            if ((p_osd.k & 7u) != 0u) {
                msg_bank[b].back() &= static_cast<uint8_t>(0xFFu << (8u - (p_osd.k & 7u)));
            }
            cw_bank[b].assign(cw_bytes, 0u);
            if (bobcat_osd_encode(&ctx, &p_osd, { msg_bank[b].data(), msg_bytes },
                                  setup_ws.rw(ws_bytes),
                                  { cw_bank[b].data(), cw_bytes }) != BOBCAT_OK) std::abort();
        }
    } else if (spec.family_id == 8u) {
        p_ldpc.struct_bytes = sizeof(p_ldpc);
        p_ldpc.abi_version = BOBCAT_ABI_VERSION;
        p_ldpc.graph = spec.p[0];
        p_ldpc.iterations = 25u;
        p_ldpc.order = spec.p[1];
        p_ldpc.fold_crc = spec.p[2];
        if (bobcat_ldpc_hf_workspace_bytes(&p_ldpc, &ws_bytes) != BOBCAT_OK) std::abort();
        const LdpcDim d = kLdpcDims[p_ldpc.graph];
        cw_bits = d.n_wire;
        msg_bytes = (d.u_bits + 7u) / 8u;
        const uint32_t cw_bytes = (d.n_wire + 7u) / 8u;
        ref_bits = (d.req_sync != 0u || pol.model == BOBCAT_MODEL_REFERENCE) ? 64u : 0u;
        for (uint32_t b = 0u; b < kBank; ++b) {
            msg_bank[b].assign(msg_bytes, 0u);
            if (p_ldpc.graph == BOBCAT_LDPC_FT8) {
                make_valid_ft8_msg77(b + 1u, msg_bank[b].data());
            } else {
                for (uint32_t j = 0u; j < msg_bytes; ++j) msg_bank[b][j] = static_cast<uint8_t>(setup_rng.next());
                msg_bank[b][0] |= 0x80u; // non-zero payload (Rank 5 zero-seed CRC rule!)
                if ((d.u_bits & 7u) != 0u) {
                    msg_bank[b].back() &= static_cast<uint8_t>(0xFFu << (8u - (d.u_bits & 7u)));
                }
            }
            cw_bank[b].assign(cw_bytes, 0u);
            if (bobcat_ldpc_hf_encode(&ctx, &p_ldpc, { msg_bank[b].data(), msg_bytes },
                                      setup_ws.rw(ws_bytes),
                                      { cw_bank[b].data(), cw_bytes }) != BOBCAT_OK) std::abort();
        }
    } else if (spec.family_id == 9u) {
        p_vara = {
            sizeof(p_vara), BOBCAT_ABI_VERSION, spec.p[0], spec.p[1],
            BOBCAT_CONTROL_WAVA, 0x1234u, 0x5678u, 0u
        };
        if (bobcat_vara_hf_workspace_bytes(&p_vara, &ws_bytes) != BOBCAT_OK) std::abort();
        if (bobcat_vara_hf_state_bytes(&p_vara, &vara_st_bytes) != BOBCAT_OK) std::abort();
        vara_r0 = { BOBCAT_HF_DATA, 0u, 0u, 0u, p_vara.session, p_vara.sequence, p_vara.k, p_vara.rate };
        msg_bytes = (p_vara.k - 80u) / 8u;
        // RATE_1_2 RV0 transmits 2*k bits
        cw_bits = 2u * p_vara.k;
        const uint32_t cw_bytes = cw_bits / 8u;
        ref_bits = 128u;
        for (uint32_t b = 0u; b < kBank; ++b) {
            msg_bank[b].assign(msg_bytes, 0u);
            for (uint32_t j = 0u; j < msg_bytes; ++j) msg_bank[b][j] = static_cast<uint8_t>(setup_rng.next());
            msg_bank[b][0] |= 1u;
            cw_bank[b].assign(cw_bytes, 0u);
            if (bobcat_vara_hf_encode(&ctx, &p_vara, &vara_r0, { msg_bank[b].data(), msg_bytes },
                                      setup_ws.rw(ws_bytes),
                                      { cw_bank[b].data(), cw_bytes }) != BOBCAT_OK) std::abort();
        }
    } else if (spec.family_id == 10u) {
        p_vara = {
            sizeof(p_vara), BOBCAT_ABI_VERSION, 512u, BOBCAT_RATE_1_2,
            spec.p[0], 0x2468u, 0x1357u, 0u
        };
        if (bobcat_vara_hf_workspace_bytes(&p_vara, &ws_bytes) != BOBCAT_OK) std::abort();
        cw_bits = 128u;
        msg_bytes = sizeof(bobcat_round_t);
        ref_bits = 128u;
        for (uint32_t b = 0u; b < kBank; ++b) {
            bobcat_round_t rnd{};
            rnd.kind = ((b & 1u) == 0u) ? BOBCAT_HF_DATA : BOBCAT_HF_NAK;
            rnd.rv = (b / 2u) % 3u;
            rnd.repeat = (b / 6u) % 4u;
            rnd.session = p_vara.session;
            rnd.sequence = p_vara.sequence;
            rnd.k = p_vara.k;
            rnd.rate = p_vara.rate;
            msg_bank[b].resize(sizeof(rnd));
            std::memcpy(msg_bank[b].data(), &rnd, sizeof(rnd));
            cw_bank[b].assign(16u, 0u);
            if (bobcat_vara_hf_control_encode(&ctx, &p_vara, &rnd, setup_ws.rw(ws_bytes),
                                              { cw_bank[b].data(), 16u }) != BOBCAT_OK) std::abort();
        }
    } else {
        std::fprintf(stderr, "Unknown family_id %u\n", spec.family_id);
        std::abort();
    }

    auto eval_single = [&](uint32_t b_idx,
                           const int16_t *llrs_q8,
                           const int16_t *ref_q8,
                           AlignedBuf &ws_buf,
                           AlignedBuf &st_buf,
                           uint8_t *out_buf) -> int {
        bobcat_rx_t rx{};
        rx.policy = &pol;
        rx.data = { llrs_q8, cw_bits, 16u, 0u };
        if (ref_bits > 0u) {
            rx.reference = { ref_q8, ref_bits, 16u, 0u };
        }
        bobcat_result_t rep{};
        bobcat_status_t st = BOBCAT_OK;

        if (spec.family_id == 0u) {
            struct RawCand { int64_t lo; int64_t hi; uint32_t orig; };
            RawCand raw[64];
            for (uint32_t j = 0u; j < 64u; ++j) {
                if (pol.model == BOBCAT_MODEL_REFERENCE) {
                    int64_t dis = 0;
                    for (uint32_t i = 0u; i < cw_bits; ++i) {
                        const int32_t ell = llrs_q8[i];
                        const uint32_t bit = get_bit_msb(cw_bank[j].data(), i);
                        if ((bit == 0u && ell < 0) || (bit != 0u && ell > 0)) {
                            dis += (ell < 0 ? -ell : ell);
                        }
                    }
                    const int64_t rel = -dis * int64_t{256} - int64_t{6} * int64_t{65536};
                    raw[j] = { rel, rel, j };
                } else {
                    int64_t lo = 0, hi = 0;
                    score_template_q8_local(llrs_q8, cw_bank[j].data(), cw_bits, 6u, &lo, &hi);
                    raw[j] = { lo, hi, j };
                }
            }
            std::sort(raw, raw + 64u, [](const RawCand &a, const RawCand &b) {
                if (a.hi != b.hi) return a.hi > b.hi;
                if (a.lo != b.lo) return a.lo > b.lo;
                return a.orig < b.orig;
            });
            bobcat_candidate_t cands[64];
            for (uint32_t j = 0u; j < 64u; ++j) {
                cands[j] = { raw[j].lo, raw[j].hi, j,
                             BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE, 0u, 16u };
            }
            int64_t ref_lo = 0, ref_hi = 0;
            score_template_q8_local(ref_q8, nullptr, ref_bits, 0u, &ref_lo, &ref_hi);
            bobcat_evidence_t ev{ sizeof(ev), BOBCAT_ABI_VERSION, 0u, 0u, BOBCAT_LOG_ZERO, ref_lo };
            bobcat_verify_result_t vr{};
            st = bobcat_verify(&ctx, &pol, &ev, cands, 64u, ws_buf.rw(ws_bytes), &vr);
            if (st != BOBCAT_OK || vr.accepted != 1u || vr.winner >= 64u) return 0;
            return (raw[vr.winner].orig == b_idx) ? 1 : -1;
        } else if (spec.family_id == 1u) {
            const bobcat_ro_t er = rs_er_mask.empty()
                ? bobcat_ro_t{ nullptr, 0u }
                : bobcat_ro_t{ rs_er_mask.data(), rs_er_mask.size() };
            st = bobcat_rs1b_decode_soft(&ctx, &p_rs, &rx, 1u, er, ws_buf.rw(ws_bytes),
                                         { out_buf, msg_bytes }, &rep, 1u);
        } else if (spec.family_id == 2u) {
            st = bobcat_qr_header_decode_soft(&ctx, &p_qr, &rx, ws_buf.rw(ws_bytes), out_buf, &rep);
        } else if (spec.family_id == 3u) {
            st = bobcat_golay_short_decode_soft(&ctx, &p_sh, &rx, ws_buf.rw(ws_bytes),
                                                { out_buf, msg_bytes }, &rep);
        } else if (spec.family_id == 4u) {
            st = bobcat_viterbi_wava_decode(&ctx, &p_vit, &rx, ws_buf.rw(ws_bytes),
                                            { out_buf, msg_bytes }, &rep);
        } else if (spec.family_id == 6u) {
            st = bobcat_mlse_decode(&ctx, &p_ml, &rx, ws_buf.rw(ws_bytes),
                                    { out_buf, msg_bytes }, &rep);
        } else if (spec.family_id == 7u) {
            st = bobcat_osd_decode(&ctx, &p_osd, &rx, ws_buf.rw(ws_bytes),
                                   { out_buf, msg_bytes }, &rep);
        } else if (spec.family_id == 8u) {
            st = bobcat_ldpc_hf_decode(&ctx, &p_ldpc, &rx, ws_buf.rw(ws_bytes),
                                       { out_buf, msg_bytes }, &rep);
        } else if (spec.family_id == 9u) {
            bobcat_vara_state_t *vs = nullptr;
            if (bobcat_vara_hf_init(&ctx, &p_vara, st_buf.rw(vara_st_bytes), &vs) != BOBCAT_OK) std::abort();
            if (bobcat_vara_hf_combine(&ctx, vs, &vara_r0, &rx, ws_buf.rw(ws_bytes)) != BOBCAT_OK) std::abort();
            st = bobcat_vara_hf_decode(&ctx, vs, ws_buf.rw(ws_bytes), { out_buf, msg_bytes }, &rep);
        } else if (spec.family_id == 10u) {
            bobcat_round_t dec_rnd{};
            st = bobcat_vara_hf_control_decode(&ctx, &p_vara, &rx, ws_buf.rw(ws_bytes), &dec_rnd, &rep);
            if (st == BOBCAT_OK) std::memcpy(out_buf, &dec_rnd, sizeof(dec_rnd));
        }

        if (st == BOBCAT_ERR_CALIBRATION || st == BOBCAT_ERR_INVALID_ARG ||
            st == BOBCAT_ERR_WORKSPACE_TOO_SMALL || st == BOBCAT_ERR_INTERNAL) {
            std::fprintf(stderr, "Fatal status %d on %s\n", static_cast<int>(st), spec.profile);
            std::abort();
        }
        if (st != BOBCAT_OK || rep.verify.accepted != 1u) {
            return 0;
        }
        return (std::memcmp(out_buf, msg_bank[b_idx].data(), msg_bytes) == 0) ? 1 : -1;
    };

    // Pre-verify all 64 bank codewords noise-free before launching 10M..18M trials!
    {
        AlignedBuf st_buf(vara_st_bytes > 0u ? vara_st_bytes : 64u);
        std::vector<int16_t> clean_llr(cw_bits);
        std::vector<int16_t> clean_ref(ref_bits > 0u ? ref_bits : 1u, 3200);
        std::vector<uint8_t> out_buf(msg_bytes > 0u ? msg_bytes : 1u);
        for (uint32_t b = 0u; b < kBank; ++b) {
            for (uint32_t i = 0u; i < cw_bits; ++i) {
                clean_llr[i] = get_bit_msb(cw_bank[b].data(), i) ? int16_t{-3200} : int16_t{3200};
            }
            if (!rs_er_mask.empty()) {
                for (uint32_t u = 0u; u < 128u; ++u) clean_llr[u] = static_cast<int16_t>(-clean_llr[u]);
            }
            if (eval_single(b, clean_llr.data(), clean_ref.data(), setup_ws, st_buf, out_buf.data()) != 1) {
                std::fprintf(stderr, "Clean bank self-verify failed for %s bank=%u\n", spec.profile, b);
                std::abort();
            }
        }
    }

    std::atomic<uint64_t> tot_ev{0ULL};
    std::atomic<uint64_t> tot_fa{0ULL};
    std::vector<std::thread> workers;
    workers.reserve(nthreads);

    for (unsigned tid = 0u; tid < nthreads; ++tid) {
        const uint64_t t0 = (eff_trials * tid) / nthreads;
        const uint64_t t1 = (eff_trials * (tid + 1u)) / nthreads;
        workers.emplace_back([&, tid, t0, t1]() {
            AlignedBuf ws_buf(ws_bytes);
            AlignedBuf st_buf(vara_st_bytes > 0u ? vara_st_bytes : 64u);
            std::vector<int16_t> llrs(cw_bits);
            std::vector<int16_t> refs(ref_bits > 0u ? ref_bits : 1u);
            std::vector<uint8_t> out_buf(msg_bytes > 0u ? msg_bytes : 1u);
            SplitMix64 rng(spec.seed ^ (static_cast<uint64_t>(tid + 1u) * 0x9E3779B97F4A7C15ULL));
            uint64_t loc_ev = 0ULL;
            uint64_t loc_fa = 0ULL;

            for (uint64_t tr = t0; tr < t1; ++tr) {
                const uint32_t b_idx = static_cast<uint32_t>(tr & (kBank - 1u));
                sample_bpsk_bits_q8(rng, *glut, cw_bank[b_idx].data(), cw_bits, llrs.data());
                if (!rs_er_mask.empty()) {
                    for (uint32_t u = 0u; u < 128u; ++u) llrs[u] = static_cast<int16_t>(-llrs[u]);
                }
                if (ref_bits > 0u) {
                    sample_ref_zeros_q8(rng, *glut, ref_bits, refs.data());
                }
                const int rc = eval_single(b_idx, llrs.data(), refs.data(), ws_buf, st_buf, out_buf.data());
                if (rc != 0) {
                    ++loc_ev;
                    if (rc < 0) ++loc_fa;
                }
            }
            tot_ev.fetch_add(loc_ev, std::memory_order_relaxed);
            tot_fa.fetch_add(loc_fa, std::memory_order_relaxed);
        });
    }
    for (auto &th : workers) th.join();

    return { eff_trials, tot_ev.load(), tot_fa.load() };
}

} // namespace

int main(int argc, char **argv) {
    unsigned nthreads = 16u;
    std::string out_path = "/tmp/bobcat_v101_raw_counts.json";
    size_t start_idx = 0u;
    size_t end_idx = kRunnerCellCount;
    uint64_t max_trials_cap = 0ULL;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--threads" && i + 1 < argc) {
            nthreads = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--out" && i + 1 < argc) {
            out_path = argv[++i];
        } else if (arg == "--start" && i + 1 < argc) {
            start_idx = static_cast<size_t>(std::strtoull(argv[++i], nullptr, 10));
        } else if (arg == "--end" && i + 1 < argc) {
            end_idx = static_cast<size_t>(std::strtoull(argv[++i], nullptr, 10));
        } else if (arg == "--max-trials" && i + 1 < argc) {
            max_trials_cap = static_cast<uint64_t>(std::strtoull(argv[++i], nullptr, 10));
        }
    }
    if (nthreads == 0u) nthreads = 1u;
    if (end_idx > kRunnerCellCount) end_idx = kRunnerCellCount;

    bobcat_context_t ctx{};
    if (bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) != BOBCAT_OK) {
        std::fprintf(stderr, "bobcat_context_init failed\n");
        return 2;
    }
    std::printf("[calibrate_cells_runner] ISA=%s, threads=%u, cells=%zu..%zu (total %zu)\n",
                bobcat_isa_name(static_cast<bobcat_isa_t>(ctx.active_isa)),
                nthreads, start_idx, end_idx, kRunnerCellCount);
    std::fflush(stdout);

    std::ofstream f(out_path, std::ios::binary);
    if (!f.good()) {
        std::fprintf(stderr, "Cannot open %s for writing\n", out_path.c_str());
        return 2;
    }
    f << "{\n  \"results\": [\n";

    for (size_t idx = start_idx; idx < end_idx; ++idx) {
        const RunnerCellSpec &spec = kRunnerCells[idx];
        const CellRawResult r = run_one_cell(ctx, spec, nthreads, max_trials_cap);
        std::printf("  [%3zu/%3zu] %-36s trials=%llu event_t=%llu (%.4f%%) false=%llu\n",
                    idx + 1u, kRunnerCellCount, spec.profile,
                    static_cast<unsigned long long>(r.n_trials),
                    static_cast<unsigned long long>(r.n_event_t),
                    100.0 * static_cast<double>(r.n_event_t) / static_cast<double>(r.n_trials),
                    static_cast<unsigned long long>(r.n_false_event_t));
        std::fflush(stdout);

        f << "    {\"profile\": \"" << spec.profile
          << "\", \"n_trials\": " << r.n_trials
          << ", \"n_event_t\": " << r.n_event_t
          << ", \"n_false_event_t\": " << r.n_false_event_t << "}"
          << ((idx + 1u < end_idx) ? ",\n" : "\n");
        f.flush();
    }
    f << "  ]\n}\n";
    f.close();
    std::printf("[calibrate_cells_runner] DONE -> %s\n", out_path.c_str());
    return 0;
}
