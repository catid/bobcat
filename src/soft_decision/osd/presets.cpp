/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Consteval .rodata binary OSD generator tables & rank validator
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "osd/presets.hpp"
#include "core/checked.hpp"
#include "core/private.hpp"

namespace bobcat::osd {

namespace {

struct Gf11dTables {
    uint8_t exp_tbl[512];
    uint8_t log_tbl[256];
};

consteval Gf11dTables build_gf11d() {
    Gf11dTables t{};
    uint32_t x = 1u;
    for (uint32_t i = 0u; i < 255u; ++i) {
        t.exp_tbl[i] = static_cast<uint8_t>(x);
        t.log_tbl[x] = static_cast<uint8_t>(i);
        x <<= 1u;
        if ((x & 0x100u) != 0u) {
            x ^= 0x11Du;
        }
    }
    for (uint32_t i = 255u; i < 512u; ++i) {
        t.exp_tbl[i] = t.exp_tbl[i - 255u];
    }
    return t;
}

consteval uint8_t gf11d_mul(const Gf11dTables &t, uint8_t a, uint8_t b) {
    if (a == 0u || b == 0u) {
        return 0u;
    }
    return t.exp_tbl[static_cast<uint32_t>(t.log_tbl[a]) + static_cast<uint32_t>(t.log_tbl[b])];
}

template <uint32_t NBytes, uint32_t KBytes, uint32_t Limbs>
consteval void build_rs_11d_fcr0_binary_image(
    const Gf11dTables &t,
    uint64_t (&out_g)[KBytes * 8u][Limbs]) {
    constexpr uint32_t RBytes = NBytes - KBytes;
    // Generator g(x) = prod_{i=0}^{RBytes-1} (x + alpha^i), monic degree RBytes:
    // gen_desc[0] = coeff of x^{RBytes-1}, ..., gen_desc[RBytes-1] = coeff of x^0.
    uint8_t poly[RBytes + 1u]{};
    poly[0] = 1u;
    for (uint32_t i = 0u; i < RBytes; ++i) {
        const uint8_t root = t.exp_tbl[i];
        for (uint32_t d = i + 1u; d >= 1u; --d) {
            poly[d] = static_cast<uint8_t>(poly[d - 1u] ^ gf11d_mul(t, poly[d], root));
        }
        poly[0] = gf11d_mul(t, poly[0], root);
    }
    uint8_t gen_desc[RBytes]{};
    for (uint32_t j = 0u; j < RBytes; ++j) {
        gen_desc[j] = poly[RBytes - 1u - j];
    }

    for (uint32_t bit = 0u; bit < KBytes * 8u; ++bit) {
        uint8_t cw[NBytes]{};
        cw[bit >> 3u] = static_cast<uint8_t>(1u << (7u - (bit & 7u)));
        uint8_t rem[RBytes]{};
        for (uint32_t s = 0u; s < KBytes; ++s) {
            const uint8_t fb = static_cast<uint8_t>(cw[s] ^ rem[0]);
            for (uint32_t j = 0u; j + 1u < RBytes; ++j) {
                rem[j] = static_cast<uint8_t>(rem[j + 1u] ^ gf11d_mul(t, gen_desc[j], fb));
            }
            rem[RBytes - 1u] = gf11d_mul(t, gen_desc[RBytes - 1u], fb);
        }
        for (uint32_t j = 0u; j < RBytes; ++j) {
            cw[KBytes + j] = rem[j];
        }
        for (uint32_t w = 0u; w < Limbs; ++w) {
            out_g[bit][w] = 0ULL;
        }
        for (uint32_t j = 0u; j < NBytes * 8u; ++j) {
            const uint64_t b = static_cast<uint64_t>((cw[j >> 3u] >> (7u - (j & 7u))) & 1u);
            out_g[bit][j >> 6u] |= (b << (j & 63u));
        }
    }
}

consteval void build_ebch128_image(uint64_t (&out_g)[64][2]) {
    // Section 3.5: degree-63 binary generator g(x) = 0xa1ab815bc7ec8025 (bit d = coeff of x^d), ext(cyc(m, g)).
    constexpr uint64_t kGenPoly = 0xa1ab815bc7ec8025ULL;
    constexpr uint64_t kLow63Mask = (uint64_t{1} << 63u) - 1ULL;
    constexpr uint64_t kGenLow63 = kGenPoly & kLow63Mask;

    for (uint32_t bit = 0u; bit < 64u; ++bit) {
        uint64_t rem = 0ULL;
        for (uint32_t s = 0u; s < 64u; ++s) {
            const uint64_t in_b = (s == bit) ? 1ULL : 0ULL;
            const uint64_t fb = in_b ^ ((rem >> 62u) & 1ULL);
            rem = (rem << 1u) & kLow63Mask;
            if (fb != 0ULL) {
                rem ^= kGenLow63;
            }
        }
        out_g[bit][0] = (uint64_t{1} << bit);
        uint64_t w1 = 0ULL;
        uint32_t wt = 1u;
        for (uint32_t p = 0u; p < 63u; ++p) {
            const uint64_t pb = (rem >> (62u - p)) & 1ULL;
            w1 |= (pb << p);
            wt += static_cast<uint32_t>(pb);
        }
        const uint64_t ext_bit = static_cast<uint64_t>(wt & 1u);
        w1 |= (ext_bit << 63u);
        out_g[bit][1] = w1;
    }
}

consteval OsdPresetTables build_all_osd_presets() {
    OsdPresetTables tbl{};
    const Gf11dTables gf = build_gf11d();
    build_rs_11d_fcr0_binary_image<26u, 9u, 4u>(gf, tbl.qr1h_g);
    build_rs_11d_fcr0_binary_image<44u, 16u, 6u>(gf, tbl.qr2h_g);
    build_ebch128_image(tbl.ebch128_g);
    build_rs_11d_fcr0_binary_image<15u, 13u, 2u>(gf, tbl.il2p15_g);
    return tbl;
}

alignas(64) constexpr OsdPresetTables kOsdPresets = build_all_osd_presets();

consteval bool check_ebch128_witness() {
    constexpr uint8_t msg[8] = { 0x00u, 0x80u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x50u };
    constexpr uint8_t exp_cw[16] = {
        0x00u, 0x80u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x50u,
        0x40u, 0x09u, 0x01u, 0x54u, 0x30u, 0x0Cu, 0xB4u, 0x2Bu
    };
    uint64_t cw[2] = { 0ULL, 0ULL };
    for (uint32_t j = 0u; j < 64u; ++j) {
        if (((msg[j >> 3u] >> (7u - (j & 7u))) & 1u) != 0u) {
            cw[0] ^= kOsdPresets.ebch128_g[j][0];
            cw[1] ^= kOsdPresets.ebch128_g[j][1];
        }
    }
    uint32_t wt = 0u;
    for (uint32_t j = 0u; j < 128u; ++j) {
        const uint8_t got = static_cast<uint8_t>((cw[j >> 6u] >> (j & 63u)) & 1ULL);
        const uint8_t want = static_cast<uint8_t>((exp_cw[j >> 3u] >> (7u - (j & 7u))) & 1u);
        if (got != want) {
            return false;
        }
        wt += got;
    }
    return wt == 22u;
}
static_assert(check_ebch128_witness(), "eBCH(128,64) weight-22 witness mismatch!");

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static bobcat_status_t verify_custom_generator_full_rank(
    const uint8_t *gen_bytes,
    uint32_t n,
    uint32_t k) noexcept {
    const size_t row_bytes = packed_bit_bytes(n);
    const uint32_t limbs = (n + 63u) >> 6u;
    uint64_t mat[kOsdMaxK][kOsdMaxLimbs];

    for (uint32_t r = 0u; r < k; ++r) {
        const uint8_t *row_ptr = gen_bytes + static_cast<size_t>(r) * row_bytes;
        if (has_dirty_low_pad(row_ptr, n)) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        unpack_msb_bytes_to_limbs(row_ptr, n, mat[r], limbs);
    }

    uint32_t rank = 0u;
    for (uint32_t col = 0u; col < n && rank < k; ++col) {
        const uint32_t w = col >> 6u;
        const uint64_t mask = (uint64_t{1} << (col & 63u));
        uint32_t piv = k;
        for (uint32_t r = rank; r < k; ++r) {
            if ((mat[r][w] & mask) != 0ULL) {
                piv = r;
                break;
            }
        }
        if (piv == k) {
            continue;
        }
        if (piv != rank) {
            for (uint32_t l = 0u; l < limbs; ++l) {
                const uint64_t tmp = mat[rank][l];
                mat[rank][l] = mat[piv][l];
                mat[piv][l] = tmp;
            }
        }
        for (uint32_t r = rank + 1u; r < k; ++r) {
            if ((mat[r][w] & mask) != 0ULL) {
                for (uint32_t l = 0u; l < limbs; ++l) {
                    mat[r][l] ^= mat[rank][l];
                }
            }
        }
        ++rank;
    }

    return (rank == k) ? BOBCAT_OK : BOBCAT_ERR_INVALID_ARG;
}

} // namespace

const OsdPresetTables &osd_preset_tables() noexcept {
    return kOsdPresets;
}

bobcat_status_t validate_osd_params(
    const bobcat_osd_params_t *p,
    bobcat_osd_params_t *out_normalized) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_osd_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!span_address_valid(p, sizeof(*p))) {
        return BOBCAT_ERR_OVERFLOW;
    }
    if ((p->flags & ~BOBCAT_OSD_FLAG_DMIN_TAIL) != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if (p->profile == BOBCAT_OSD_CUSTOM) {
        if (p->n == 0u && p->k == 0u && p->generator.data == nullptr && p->generator.bytes == 0u) {
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        }
        if ((p->flags & BOBCAT_OSD_FLAG_DMIN_TAIL) != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (p->k < 1u || p->k >= p->n || p->n > kOsdMaxN || p->k > kOsdMaxK) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        const uint32_t max_ord = (p->k <= 101u) ? 3u : 2u;
        if (p->order > max_ord) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (p->generator.data == nullptr) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        if (!span_address_valid(p->generator.data, p->generator.bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
        const size_t row_bytes = packed_bit_bytes(p->n);
        size_t req_gen_bytes = 0u;
        if (!checked_mul_size(static_cast<size_t>(p->k), row_bytes, &req_gen_bytes)) {
            return BOBCAT_ERR_OVERFLOW;
        }
        if (p->generator.bytes < req_gen_bytes) {
            return BOBCAT_ERR_BUFFER_TOO_SMALL;
        }
        if (p->generator.bytes != req_gen_bytes) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        bobcat_status_t st = verify_custom_generator_full_rank(
            static_cast<const uint8_t *>(p->generator.data), p->n, p->k);
        if (st != BOBCAT_OK) {
            return st;
        }
        if (out_normalized != nullptr) {
            *out_normalized = *p;
        }
        return BOBCAT_OK;
    }

    uint32_t exp_n = 0u;
    uint32_t exp_k = 0u;
    if (p->profile == BOBCAT_OSD_QR1H) {
        exp_n = 208u; exp_k = 72u;
    } else if (p->profile == BOBCAT_OSD_QR2H) {
        exp_n = 352u; exp_k = 128u;
    } else if (p->profile == BOBCAT_OSD_EBCH128) {
        exp_n = 128u; exp_k = 64u;
    } else if (p->profile == BOBCAT_OSD_IL2P15) {
        exp_n = 120u; exp_k = 104u;
        if ((p->flags & BOBCAT_OSD_FLAG_DMIN_TAIL) != 0u) {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }

    if (p->generator.data != nullptr || p->generator.bytes != 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (!((p->n == 0u && p->k == 0u) || (p->n == exp_n && p->k == exp_k))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    const uint32_t max_ord = (exp_k <= 101u) ? 3u : 2u;
    if (p->order > max_ord) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (out_normalized != nullptr) {
        *out_normalized = *p;
        out_normalized->n = exp_n;
        out_normalized->k = exp_k;
    }
    return BOBCAT_OK;
}

void load_validated_osd_generator(
    const bobcat_osd_params_t *p,
    uint64_t (*dst_g)[kOsdMaxLimbs]) noexcept {
    uint32_t eff_k = p->k;
    uint32_t eff_n = p->n;
    if (eff_n == 0u && eff_k == 0u) {
        if (p->profile == BOBCAT_OSD_QR1H) { eff_n = 208u; eff_k = 72u; }
        else if (p->profile == BOBCAT_OSD_QR2H) { eff_n = 352u; eff_k = 128u; }
        else if (p->profile == BOBCAT_OSD_EBCH128) { eff_n = 128u; eff_k = 64u; }
        else if (p->profile == BOBCAT_OSD_IL2P15) { eff_n = 120u; eff_k = 104u; }
    }
    for (uint32_t r = 0u; r < eff_k; ++r) {
        for (uint32_t w = 0u; w < kOsdMaxLimbs; ++w) {
            dst_g[r][w] = 0ULL;
        }
    }
    if (p->profile == BOBCAT_OSD_QR1H) {
        for (uint32_t r = 0u; r < 72u; ++r) {
            for (uint32_t w = 0u; w < 4u; ++w) {
                dst_g[r][w] = kOsdPresets.qr1h_g[r][w];
            }
        }
    } else if (p->profile == BOBCAT_OSD_QR2H) {
        for (uint32_t r = 0u; r < 128u; ++r) {
            for (uint32_t w = 0u; w < 6u; ++w) {
                dst_g[r][w] = kOsdPresets.qr2h_g[r][w];
            }
        }
    } else if (p->profile == BOBCAT_OSD_EBCH128) {
        for (uint32_t r = 0u; r < 64u; ++r) {
            dst_g[r][0] = kOsdPresets.ebch128_g[r][0];
            dst_g[r][1] = kOsdPresets.ebch128_g[r][1];
        }
    } else if (p->profile == BOBCAT_OSD_IL2P15) {
        for (uint32_t r = 0u; r < 104u; ++r) {
            dst_g[r][0] = kOsdPresets.il2p15_g[r][0];
            dst_g[r][1] = kOsdPresets.il2p15_g[r][1];
        }
    } else {
        const size_t row_bytes = packed_bit_bytes(eff_n);
        const uint8_t *gen_ptr = static_cast<const uint8_t *>(p->generator.data);
        const uint32_t limbs = (eff_n + 63u) >> 6u;
        for (uint32_t r = 0u; r < eff_k; ++r) {
            unpack_msb_bytes_to_limbs(gen_ptr + static_cast<size_t>(r) * row_bytes, eff_n, dst_g[r], limbs);
        }
    }
}

} // namespace bobcat::osd
