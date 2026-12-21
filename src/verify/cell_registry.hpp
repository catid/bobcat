/*
 * Bobcat (BOBCAT_1.0) — Lossless structural DecoderCellSpec & calibrated cell registry
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef BOBCAT_VERIFY_CELL_REGISTRY_HPP
#define BOBCAT_VERIFY_CELL_REGISTRY_HPP

#include "bobcat/bobcat.h"

#if defined(__GNUC__) || defined(__clang__)
#define BOBCAT_CELL_FORCEINLINE __attribute__((always_inline)) inline
#else
#define BOBCAT_CELL_FORCEINLINE inline
#endif

#include <stddef.h>
#include <stdint.h>

namespace bobcat::verify {

struct DecoderCellSpec {
    uint32_t family;
    uint32_t llr_widths;
    uint64_t param[6];
    uint64_t digest[4];

    [[maybe_unused]] constexpr bool equals(const DecoderCellSpec &o) const noexcept {
        return family == o.family &&
               llr_widths == o.llr_widths &&
               param[0] == o.param[0] && param[1] == o.param[1] &&
               param[2] == o.param[2] && param[3] == o.param[3] &&
               param[4] == o.param[4] && param[5] == o.param[5] &&
               digest[0] == o.digest[0] && digest[1] == o.digest[1] &&
               digest[2] == o.digest[2] && digest[3] == o.digest[3];
    }
};

// Canonical LLR width encoding (R3-P0-03):
//   0u == calibrated 16-bit Q8 data + 16-bit Q8 reference (or absent reference when count == 0);
//   nonzero == any non-Q8 data or reference quantization (e.g. 8-bit Q3), failing closed unless explicitly calibrated.
[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr uint32_t encode_llr_widths(
    uint32_t data_width,
    uint32_t ref_width = 16u) noexcept {
    return (data_width == 16u && ref_width == 16u)
               ? 0u
               : (0x80000000u | (data_width & 0x7FFFu) | ((ref_width & 0x7FFFu) << 16u));
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr uint32_t encode_rx_widths(const bobcat_rx_t &rx) noexcept {
    const uint32_t ref_w = (rx.reference.count > 0u) ? rx.reference.width : 16u;
    return encode_llr_widths(rx.data.width, ref_w);
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec with_encoded_llr_widths(
    DecoderCellSpec spec,
    uint32_t encoded_widths) noexcept {
    spec.llr_widths = encoded_widths;
    return spec;
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec with_llr_widths(
    DecoderCellSpec spec,
    uint32_t data_width,
    uint32_t ref_width = 16u) noexcept {
    spec.llr_widths = encode_llr_widths(data_width, ref_width);
    return spec;
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec with_rx_widths(
    DecoderCellSpec spec,
    const bobcat_rx_t &rx) noexcept {
    spec.llr_widths = encode_rx_widths(rx);
    return spec;
}

namespace detail {

// Pure-integer FIPS 180-4 SHA-256 (defined in src/verify/calibration.cpp under baseline GP-only ISA flags;
// standalone dlopen benchmark adapters define BOBCAT_STANDALONE_ADAPTER for out-of-tree compilation).
#if defined(BOBCAT_STANDALONE_ADAPTER)
[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr uint32_t rotr32(uint32_t x, uint32_t n) noexcept {
    return (x >> n) | (x << (32u - n));
}

// Pure-integer FIPS 180-4 SHA-256 over (tag_a_le32 || tag_b_le32 || data[0..len-1])
// returning 4 big-endian 64-bit digest words (256 bits, zero lossy folding).
[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr void sha256_tagged_words4(
    uint32_t tag_a,
    uint32_t tag_b,
    const uint8_t *data,
    size_t len,
    uint64_t out_digest[4]) noexcept {
    constexpr uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };

    uint32_t h0 = 0x6a09e667u, h1 = 0xbb67ae85u, h2 = 0x3c6ef372u, h3 = 0xa54ff53au;
    uint32_t h4 = 0x510e527fu, h5 = 0x9b05688cu, h6 = 0x1f83d9abu, h7 = 0x5be0cd19u;

    const size_t total_msg = 8u + len;
    const uint64_t total_bits = static_cast<uint64_t>(total_msg) * 8ULL;
    const size_t rem = (total_msg + 9u) % 64u;
    const size_t pad_zeros = (rem == 0u) ? 0u : (64u - rem);
    const size_t total_padded = total_msg + 1u + pad_zeros + 8u;

    auto get_byte = [&](size_t idx) constexpr noexcept -> uint8_t {
        if (idx < 4u) {
            return static_cast<uint8_t>((tag_a >> (8u * idx)) & 0xFFu);
        }
        if (idx < 8u) {
            return static_cast<uint8_t>((tag_b >> (8u * (idx - 4u))) & 0xFFu);
        }
        if (idx < total_msg) {
            return data[idx - 8u];
        }
        if (idx == total_msg) {
            return 0x80u;
        }
        if (idx >= total_padded - 8u) {
            const size_t sh = 8u * (total_padded - 1u - idx);
            return static_cast<uint8_t>((total_bits >> sh) & 0xFFULL);
        }
        return 0u;
    };

    for (size_t blk = 0u; blk < total_padded; blk += 64u) {
        uint32_t w[64]{};
        for (size_t i = 0u; i < 16u; ++i) {
            const size_t b = blk + 4u * i;
            w[i] = (static_cast<uint32_t>(get_byte(b)) << 24u) |
                   (static_cast<uint32_t>(get_byte(b + 1u)) << 16u) |
                   (static_cast<uint32_t>(get_byte(b + 2u)) << 8u) |
                   static_cast<uint32_t>(get_byte(b + 3u));
        }
        for (size_t i = 16u; i < 64u; ++i) {
            const uint32_t s0 = rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const uint32_t s1 = rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }
        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4, f = h5, g = h6, h = h7;
        for (size_t i = 0u; i < 64u; ++i) {
            const uint32_t S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = h + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;
            h = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h0 += a; h1 += b; h2 += c; h3 += d;
        h4 += e; h5 += f; h6 += g; h7 += h;
    }

    out_digest[0] = (static_cast<uint64_t>(h0) << 32u) | h1;
    out_digest[1] = (static_cast<uint64_t>(h2) << 32u) | h3;
    out_digest[2] = (static_cast<uint64_t>(h4) << 32u) | h5;
    out_digest[3] = (static_cast<uint64_t>(h6) << 32u) | h7;
}

#else
void sha256_tagged_words4(
    uint32_t tag_a,
    uint32_t tag_b,
    const uint8_t *data,
    size_t len,
    uint64_t out_digest[4]) noexcept;
#endif

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr uint64_t pack_u32_pair(uint32_t hi, uint32_t lo) noexcept {
    return (static_cast<uint64_t>(hi) << 32u) | static_cast<uint64_t>(lo);
}

} // namespace detail

static constexpr uint32_t kFamilyStandalone   = 0u;
static constexpr uint32_t kFamilyRs1b         = 1u;
static constexpr uint32_t kFamilyQrHeader     = 2u;
static constexpr uint32_t kFamilyGolayShort   = 3u;
static constexpr uint32_t kFamilyViterbiWava  = 4u;
static constexpr uint32_t kFamilyViterbiCcsds = 5u;
static constexpr uint32_t kFamilyMlse         = 6u;
static constexpr uint32_t kFamilyOsd          = 7u;
static constexpr uint32_t kFamilyLdpcHf       = 8u;
static constexpr uint32_t kFamilyVaraBulk     = 9u;
static constexpr uint32_t kFamilyVaraCtrl     = 10u;
static constexpr uint32_t kFamilyAdsb         = 11u;
static constexpr uint32_t kFamilyBle          = 12u;
static constexpr uint32_t kFamilyRfid         = 13u;

static constexpr DecoderCellSpec kVerifyStandaloneCellTag = {
    kFamilyStandalone, 0u, { 0ULL, 0ULL, 0ULL, 0ULL, 0ULL, 0ULL }, { 0ULL, 0ULL, 0ULL, 0ULL }
};

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_verify_cell_tag() noexcept {
    return kVerifyStandaloneCellTag;
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_rs1b_cell_tag(
    uint32_t n,
    uint32_t k,
    uint32_t poly,
    uint32_t fcr,
    uint32_t prim,
    uint32_t basis,
    uint32_t soft_mode,
    uint32_t erased_count = 0u,
    const uint8_t *er_mask = nullptr) noexcept {
    DecoderCellSpec s{
        kFamilyRs1b,
        0u,
        {
            detail::pack_u32_pair(n, k),
            detail::pack_u32_pair(poly, fcr),
            detail::pack_u32_pair(prim, basis),
            detail::pack_u32_pair(soft_mode, erased_count),
            0ULL,
            0ULL
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
    if (erased_count != 0u && er_mask != nullptr && n != 0u) {
        detail::sha256_tagged_words4(n, soft_mode, er_mask, n, s.digest);
    }
    return s;
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_rs1b_cell_tag(
    const bobcat_rs1b_params_t &p,
    uint32_t erased_count = 0u,
    const uint8_t *er_mask = nullptr) noexcept {
    return make_rs1b_cell_tag(
        p.n, p.k, p.polynomial, p.fcr, p.prim, p.basis, p.soft_mode, erased_count, er_mask);
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_qr_header_cell_tag(
    uint32_t profile,
    uint32_t copies) noexcept {
    const uint32_t canon_prof =
        (profile == BOBCAT_SHORT_QR_FORMAT) ? 1u :
        ((profile == BOBCAT_SHORT_QR_VERSION) ? 2u : profile);
    return DecoderCellSpec{
        kFamilyQrHeader,
        0u,
        { detail::pack_u32_pair(canon_prof, copies), 0ULL, 0ULL, 0ULL, 0ULL, 0ULL },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_golay_short_cell_tag(
    uint32_t profile,
    uint32_t algorithm,
    uint32_t uap_or_flags = 0u) noexcept {
    const uint32_t eff_alg = (algorithm == 0u) ? static_cast<uint32_t>(BOBCAT_SHORT_ML) : algorithm;
    uint32_t eff_uap = 0u;
    if (profile == BOBCAT_SHORT_BT_HEC) {
        eff_uap = (uap_or_flags & 0xFFu);
    } else if (profile == BOBCAT_SHORT_TC63) {
        eff_uap = (uap_or_flags != 0u) ? 1u : 0u;
    }
    return DecoderCellSpec{
        kFamilyGolayShort,
        0u,
        { detail::pack_u32_pair(profile, eff_alg), static_cast<uint64_t>(eff_uap), 0ULL, 0ULL, 0ULL, 0ULL },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_golay_short_cell_tag(
    const bobcat_golay_short_params_t &p) noexcept {
    const uint32_t eff_copies = (p.copies == 0u) ? 1u : p.copies;
    if ((p.profile == BOBCAT_SHORT_QR_FORMAT || p.profile == BOBCAT_SHORT_QR_VERSION) &&
        eff_copies == 2u && p.flags == 0u && p.coset_mask == 0ULL) {
        const uint32_t legacy_qr_prof = (p.profile == BOBCAT_SHORT_QR_FORMAT) ? 1u : 2u;
        return make_qr_header_cell_tag(legacy_qr_prof, 2u);
    }
    const uint32_t tc_ignore =
        (p.profile == BOBCAT_SHORT_TC63 && (p.flags & BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER) != 0u)
            ? 1u : 0u;
    const uint32_t uap_arg = (p.profile == BOBCAT_SHORT_TC63) ? tc_ignore : p.uap;
    DecoderCellSpec spec = make_golay_short_cell_tag(p.profile, p.algorithm, uap_arg);
    spec.param[2] = static_cast<uint64_t>(p.flags & ~static_cast<uint32_t>(BOBCAT_SHORT_FLAG_TC63_IGNORE_FILLER));
    return spec;
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_viterbi_wava_cell_tag(
    uint32_t constraint,
    uint32_t data_bits,
    uint32_t g0,
    uint32_t g1,
    uint32_t invert,
    uint32_t termination,
    uint32_t profile,
    uint32_t list,
    uint32_t period,
    uint64_t puncture,
    uint32_t start_state = 0u) noexcept {
    return DecoderCellSpec{
        kFamilyViterbiWava,
        0u,
        {
            detail::pack_u32_pair(constraint, data_bits),
            detail::pack_u32_pair(g0, g1),
            detail::pack_u32_pair(invert, termination),
            detail::pack_u32_pair(profile, list),
            detail::pack_u32_pair(period, start_state),
            puncture
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_viterbi_wava_cell_tag(
    const bobcat_viterbi_wava_params_t &p) noexcept {
    return make_viterbi_wava_cell_tag(
        p.constraint, p.data_bits, p.g0, p.g1, p.invert,
        p.termination, p.profile, p.list, p.period, p.puncture, p.start_state);
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_viterbi_ccsds_cell_tag(
    uint32_t constraint,
    uint32_t data_bits,
    uint32_t g0,
    uint32_t g1,
    uint32_t invert,
    uint32_t termination,
    uint32_t interleave,
    uint32_t list,
    uint32_t period,
    uint64_t puncture,
    uint32_t start_state = 0u) noexcept {
    return DecoderCellSpec{
        kFamilyViterbiCcsds,
        0u,
        {
            detail::pack_u32_pair(constraint, data_bits),
            detail::pack_u32_pair(g0, g1),
            detail::pack_u32_pair(invert, termination),
            detail::pack_u32_pair(interleave, list),
            detail::pack_u32_pair(period, start_state),
            puncture
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_viterbi_ccsds_cell_tag(
    const bobcat_viterbi_wava_params_t &p) noexcept {
    return make_viterbi_ccsds_cell_tag(
        p.constraint, p.data_bits, p.g0, p.g1, p.invert,
        p.termination, p.interleave, p.list, p.period, p.puncture, p.start_state);
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_mlse_cell_tag(
    uint32_t line_code,
    uint32_t data_bits,
    uint32_t m,
    uint32_t list,
    uint32_t last_level = 1u,
    uint32_t last_bit = 0u) noexcept {
    return DecoderCellSpec{
        kFamilyMlse,
        0u,
        {
            detail::pack_u32_pair(line_code, data_bits),
            detail::pack_u32_pair(m, list),
            detail::pack_u32_pair(last_level, last_bit),
            0ULL,
            0ULL,
            0ULL
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_mlse_cell_tag(
    const bobcat_mlse_params_t &p) noexcept {
    return make_mlse_cell_tag(p.line_code, p.data_bits, p.m, p.list, p.last_level, p.last_bit);
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_osd_cell_tag(
    uint32_t profile,
    uint32_t n,
    uint32_t k,
    uint32_t order,
    const uint8_t *custom_gen_bytes = nullptr,
    size_t custom_gen_len = 0u) noexcept {
    DecoderCellSpec s{
        kFamilyOsd,
        0u,
        {
            detail::pack_u32_pair(profile, n),
            detail::pack_u32_pair(k, order),
            0ULL,
            0ULL,
            0ULL,
            0ULL
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
    if (profile == BOBCAT_OSD_CUSTOM && custom_gen_bytes != nullptr && custom_gen_len != 0u) {
        detail::sha256_tagged_words4(n, k, custom_gen_bytes, custom_gen_len, s.digest);
    }
    return s;
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr void infer_osd_preset_dims(
    uint32_t profile, uint32_t *inout_n, uint32_t *inout_k) noexcept {
    if (*inout_n == 0u && *inout_k == 0u) {
        if (profile == BOBCAT_OSD_QR1H) { *inout_n = 208u; *inout_k = 72u; }
        else if (profile == BOBCAT_OSD_QR2H) { *inout_n = 352u; *inout_k = 128u; }
        else if (profile == BOBCAT_OSD_EBCH128) { *inout_n = 128u; *inout_k = 64u; }
        else if (profile == BOBCAT_OSD_IL2P15) { *inout_n = 120u; *inout_k = 104u; }
    }
}

[[maybe_unused]] static inline DecoderCellSpec make_osd_cell_tag(
    const bobcat_osd_params_t &p) noexcept {
    uint32_t n = p.n;
    uint32_t k = p.k;
    infer_osd_preset_dims(p.profile, &n, &k);
    const size_t req_len = static_cast<size_t>(k) * ((static_cast<size_t>(n) + 7u) >> 3u);
    const uint8_t *gptr = (p.profile == BOBCAT_OSD_CUSTOM && p.generator.data != nullptr && p.generator.bytes >= req_len)
        ? static_cast<const uint8_t *>(p.generator.data)
        : nullptr;
    return make_osd_cell_tag(p.profile, n, k, p.order, gptr, (gptr != nullptr) ? req_len : 0u);
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_ldpc_hf_cell_tag(
    uint32_t graph,
    uint32_t iterations,
    uint32_t order,
    uint32_t fold_crc) noexcept {
    return DecoderCellSpec{
        kFamilyLdpcHf,
        0u,
        {
            detail::pack_u32_pair(graph, iterations),
            detail::pack_u32_pair(order, (fold_crc != 0u) ? 1u : 0u),
            0ULL,
            0ULL,
            0ULL,
            0ULL
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_ldpc_hf_cell_tag(
    const bobcat_ldpc_hf_params_t &p) noexcept {
    return make_ldpc_hf_cell_tag(p.graph, p.iterations, p.order, p.fold_crc);
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_vara_hf_bulk_cell_tag(
    uint32_t k,
    uint32_t rate,
    uint32_t seen_mask = 0x1u,
    uint32_t combine_count = 1u) noexcept {
    return DecoderCellSpec{
        kFamilyVaraBulk,
        0u,
        {
            detail::pack_u32_pair(k, rate),
            detail::pack_u32_pair(seen_mask, combine_count),
            0ULL,
            0ULL,
            0ULL,
            0ULL
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_vara_hf_ctrl_cell_tag(
    uint32_t control,
    uint32_t rate) noexcept {
    return DecoderCellSpec{
        kFamilyVaraCtrl,
        0u,
        { detail::pack_u32_pair(control, rate), 0ULL, 0ULL, 0ULL, 0ULL, 0ULL },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_adsb_cell_tag(
    uint32_t track_confirmed,
    bool has_known_addr,
    uint32_t known_address,
    uint32_t burst_bits,
    uint32_t burst_start = BOBCAT_NO_INDEX) noexcept {
    return DecoderCellSpec{
        kFamilyAdsb,
        0u,
        {
            detail::pack_u32_pair((track_confirmed != 0u) ? 1u : 0u, has_known_addr ? 1u : 0u),
            detail::pack_u32_pair(has_known_addr ? known_address : BOBCAT_NO_INDEX, burst_bits),
            static_cast<uint64_t>(burst_start),
            0ULL,
            0ULL,
            0ULL
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_ble_cell_tag(
    uint32_t spreading,
    uint32_t pdu_bits,
    uint32_t list,
    uint32_t channel,
    uint32_t access_address,
    uint32_t crc_init) noexcept {
    return DecoderCellSpec{
        kFamilyBle,
        0u,
        {
            detail::pack_u32_pair(spreading, pdu_bits),
            detail::pack_u32_pair(list, channel),
            detail::pack_u32_pair(access_address, crc_init),
            0ULL,
            0ULL,
            0ULL
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr DecoderCellSpec make_rfid_cell_tag(
    uint32_t profile,
    uint32_t line_code,
    uint32_t data_bits,
    uint32_t m,
    uint32_t list,
    uint32_t last_level = 1u,
    uint32_t last_bit = 0u) noexcept {
    return DecoderCellSpec{
        kFamilyRfid,
        0u,
        {
            detail::pack_u32_pair(profile, line_code),
            detail::pack_u32_pair(data_bits, m),
            detail::pack_u32_pair(list, (last_level << 1u) | (last_bit & 1u)),
            0ULL,
            0ULL,
            0ULL
        },
        { 0ULL, 0ULL, 0ULL, 0ULL }
    };
}

#include "../generated/cell_bounds.inc"

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr uint32_t find_calibrated_cell_id(
    const DecoderCellSpec &spec,
    uint32_t model,
    uint32_t fa_bits,
    uint32_t odds_bits,
    uint32_t looks) noexcept {
    if (spec.family == kFamilyStandalone) {
        return 0u;
    }
    for (size_t i = 0u; i < kCalibratedCellCount; ++i) {
        const CalibratedCellRecord &rec = kCalibratedCells[i];
        if (rec.spec.equals(spec) &&
            rec.model == model &&
            rec.fa_bits == fa_bits &&
            rec.odds_bits == odds_bits &&
            rec.looks == looks) {
            return rec.calibration_id;
        }
    }
    return 0u;
}

[[maybe_unused]] static inline uint32_t find_calibrated_cell_id(
    const DecoderCellSpec &spec,
    const bobcat_verify_policy_t &pol) noexcept {
    return find_calibrated_cell_id(
        spec, pol.model, pol.fa_bits, pol.odds_bits, pol.looks);
}

[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr const CalibratedCellRecord *find_calibrated_cell_record(
    const DecoderCellSpec &spec,
    uint32_t model,
    uint32_t fa_bits,
    uint32_t odds_bits,
    uint32_t looks) noexcept {
    if (spec.family == kFamilyStandalone) {
        return nullptr;
    }
    for (size_t i = 0u; i < kCalibratedCellCount; ++i) {
        const CalibratedCellRecord &rec = kCalibratedCells[i];
        if (rec.spec.equals(spec) &&
            rec.model == model &&
            rec.fa_bits == fa_bits &&
            rec.odds_bits == odds_bits &&
            rec.looks == looks) {
            return &rec;
        }
    }
    return nullptr;
}

[[maybe_unused]] static inline const CalibratedCellRecord *find_calibrated_cell_record(
    const DecoderCellSpec &spec,
    const bobcat_verify_policy_t &pol) noexcept {
    return find_calibrated_cell_record(
        spec, pol.model, pol.fa_bits, pol.odds_bits, pol.looks);
}

// Exact Q20 partner sigma^2 = 1 / (2 * Es/N0) satisfying |2 * sigma2_q20 * es_n0_q20 - 2^40| <= sigma2_q20 + es_n0_q20 + 1
[[maybe_unused]] static BOBCAT_CELL_FORCEINLINE constexpr uint32_t matched_sigma2_q20(uint32_t es_n0_q20) noexcept {
    if (es_n0_q20 == 0u) {
        return 0u;
    }
    const uint64_t num = (uint64_t{1} << 39u) + static_cast<uint64_t>(es_n0_q20 >> 1u);
    const uint64_t q = num / static_cast<uint64_t>(es_n0_q20);
    return (q == 0ULL) ? 1u : ((q > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : static_cast<uint32_t>(q));
}

[[maybe_unused]] static inline void set_policy_es_n0_q20(
    bobcat_verify_policy_t *pol,
    uint32_t es_n0_q20) noexcept {
    if (pol != nullptr) {
        pol->es_n0_q20 = es_n0_q20;
    }
}

[[maybe_unused]] static inline uint32_t bind_calibrated_cell_at_floor(
    const DecoderCellSpec &spec,
    bobcat_verify_policy_t *pol) noexcept {
    if (pol == nullptr) {
        return 0u;
    }
    const CalibratedCellRecord *rec = find_calibrated_cell_record(spec, *pol);
    if (rec == nullptr) {
        pol->calibration_id = 0u;
        return 0u;
    }
    pol->tail_mode = BOBCAT_TAIL_CELL;
    pol->calibration_id = rec->calibration_id;
    set_policy_es_n0_q20(pol, rec->min_es_n0_q20);
    return rec->calibration_id;
}

} // namespace bobcat::verify

#endif // BOBCAT_VERIFY_CELL_REGISTRY_HPP
