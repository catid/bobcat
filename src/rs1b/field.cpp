/*
 * Bobcat (BOBCAT_1.0) — Consteval .rodata AES(0x11B) tables & precomputed RS1B schedules
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "rs1b/field.hpp"
#include "core/checked.hpp"

namespace bobcat::rs1b {

namespace {

consteval uint8_t ce_aes_mul(uint8_t a, uint8_t b) noexcept {
    uint32_t x = a;
    uint32_t y = b;
    uint32_t res = 0u;
    for (uint32_t bit = 0u; bit < 8u; ++bit) {
        if ((y & 1u) != 0u) {
            res ^= x;
        }
        y >>= 1u;
        x <<= 1u;
        if ((x & 0x100u) != 0u) {
            x ^= 0x11Bu;
        }
    }
    return static_cast<uint8_t>(res & 0xFFu);
}

consteval uint8_t ce_gf_affine(uint8_t x, uint64_t mat) noexcept {
    uint8_t out = 0u;
    for (uint32_t i = 0u; i < 8u; ++i) {
        const uint8_t row = static_cast<uint8_t>((mat >> (56u - 8u * i)) & 0xFFu);
        uint8_t v = static_cast<uint8_t>(x & row);
        v ^= static_cast<uint8_t>(v >> 4u);
        v ^= static_cast<uint8_t>(v >> 2u);
        v ^= static_cast<uint8_t>(v >> 1u);
        out |= static_cast<uint8_t>((v & 1u) << i);
    }
    return out;
}

consteval Gf8Tables build_gf8_tables() noexcept {
    Gf8Tables t{};

    uint8_t cur = 1u;
    for (uint32_t i = 0u; i < 512u; ++i) {
        t.exp_tbl[i] = cur;
        cur = ce_aes_mul(cur, 0x03u);
    }
    t.log_tbl[0] = 0u;
    for (uint32_t i = 0u; i < 255u; ++i) {
        t.log_tbl[t.exp_tbl[i]] = static_cast<uint8_t>(i);
    }
    t.inv_tbl[0] = 0u;
    t.inv_tbl[1] = 1u;
    for (uint32_t x = 2u; x < 256u; ++x) {
        t.inv_tbl[x] = t.exp_tbl[255u - static_cast<uint32_t>(t.log_tbl[x])];
    }

    for (uint32_t c = 0u; c < 256u; ++c) {
        for (uint32_t nib = 0u; nib < 16u; ++nib) {
            t.mul_lo16[c][nib] = ce_aes_mul(static_cast<uint8_t>(c), static_cast<uint8_t>(nib));
            t.mul_hi16[c][nib] = ce_aes_mul(static_cast<uint8_t>(c), static_cast<uint8_t>(nib << 4u));
        }
    }

    t.affine_ident_u64 = 0x0102040810204080ULL;

    t.affine_to_aes_u64[kRep11DPoly]   = 0xffaacc88f0a0c080ULL;
    t.affine_from_aes_u64[kRep11DPoly] = 0xffaacc88f0a0c080ULL;

    t.affine_to_aes_u64[kRep12DPoly]   = 0xef18a8fa08980cf0ULL;
    t.affine_from_aes_u64[kRep12DPoly] = 0x4b98501012368622ULL;

    t.affine_to_aes_u64[kRep187Poly]   = 0x9f829abc34466cb8ULL;
    t.affine_from_aes_u64[kRep187Poly] = 0x8dfe88e4e27a56fcULL;

    t.affine_to_aes_u64[kRep187Dual]   = 0xf7fbd03d910e678eULL;
    t.affine_from_aes_u64[kRep187Dual] = 0x5123cccfe1bb45a0ULL;

    t.alpha_aes[kRep11DPoly] = 0x03u;
    t.alpha_aes[kRep12DPoly] = 0x09u;
    t.alpha_aes[kRep187Poly] = 0x27u;
    t.alpha_aes[kRep187Dual] = 0x27u;

    for (uint32_t r = 0u; r < kRepCount; ++r) {
        for (uint32_t x = 0u; x < 256u; ++x) {
            t.to_aes_lut[r][x] = ce_gf_affine(static_cast<uint8_t>(x), t.affine_to_aes_u64[r]);
            t.from_aes_lut[r][x] = ce_gf_affine(static_cast<uint8_t>(x), t.affine_from_aes_u64[r]);
        }
        for (uint32_t nib = 0u; nib < 16u; ++nib) {
            t.to_aes_lo16[r][nib] = t.to_aes_lut[r][nib];
            t.to_aes_hi16[r][nib] = t.to_aes_lut[r][nib << 4u];
            t.from_aes_lo16[r][nib] = t.from_aes_lut[r][nib];
            t.from_aes_hi16[r][nib] = t.from_aes_lut[r][nib << 4u];
        }
    }

    return t;
}

alignas(64) static constexpr Gf8Tables kGf8Tables = build_gf8_tables();

constexpr void populate_plan_constexpr(
    const Gf8Tables &t,
    uint32_t rep_id,
    uint32_t n,
    uint32_t k,
    uint32_t fcr,
    uint32_t prim,
    Rs1bPlan *out_plan) noexcept {
    *out_plan = Rs1bPlan{};
    const uint32_t r = n - k;

    out_plan->rep_id = rep_id;
    out_plan->n = n;
    out_plan->k = k;
    out_plan->r = r;
    out_plan->fcr = fcr;
    out_plan->prim = prim;
    out_plan->soft_mode = 0u;

    const uint32_t alpha_log = t.log_tbl[t.alpha_aes[rep_id]];
    const uint32_t beta_log = (alpha_log * prim) % 255u;
    const uint32_t inv_beta_log = (255u - beta_log) % 255u;

    const uint8_t beta_val = t.exp_tbl[beta_log];
    const uint8_t inv_beta_val = t.exp_tbl[inv_beta_log];

    // Step roots multiplicatively without per-element % 255 division!
    uint8_t cur_root = t.exp_tbl[(beta_log * fcr) % 255u];
    uint8_t poly[256] = {};
    poly[0] = 1u;

    for (uint32_t i = 0u; i < r; ++i) {
        const uint8_t root = cur_root;
        out_plan->roots1_aes[i] = root;
        const uint8_t r2 = aes_mul_scalar(t, root, root);
        const uint8_t r3 = aes_mul_scalar(t, r2, root);
        const uint8_t r4 = aes_mul_scalar(t, r2, r2);
        out_plan->roots2_aes[i] = r2;
        out_plan->roots3_aes[i] = r3;
        out_plan->roots4_aes[i] = r4;

        for (uint32_t j = i + 1u; j >= 1u; --j) {
            poly[j] ^= aes_mul_scalar(t, poly[j - 1u], root);
        }
        cur_root = aes_mul_scalar(t, cur_root, beta_val);
    }
    for (uint32_t i = 0u; i < r; ++i) {
        out_plan->gen_aes[i] = poly[i + 1u];
        out_plan->gen_step4_aes[3][i] = poly[i + 1u];
    }
    // Self-reciprocal polynomial detection (g_0 = 1 and g_i = g_{r-i} in descending gen_aes[0..r-1]):
    // Correspondence with Jeff Reid <jeffareid@jeffareid.net>
    uint32_t self_recip = (r >= 2u && out_plan->gen_aes[r - 1u] == 1u) ? 1u : 0u;
    if (self_recip != 0u) {
        const uint32_t half_pairs = (r - 1u) >> 1u;
        for (uint32_t i = 0u; i < half_pairs; ++i) {
            if (out_plan->gen_aes[i] != out_plan->gen_aes[r - 2u - i]) {
                self_recip = 0u;
                break;
            }
        }
    }
    out_plan->is_self_reciprocal = self_recip;
    for (int step = 2; step >= 0; --step) {
        const uint8_t *prv = out_plan->gen_step4_aes[step + 1];
        uint8_t *cur = out_plan->gen_step4_aes[step];
        const uint8_t fb = prv[0];
        for (uint32_t s = 0u; s + 1u < r; ++s) {
            cur[s] = static_cast<uint8_t>(prv[s + 1u] ^ aes_mul_scalar(t, fb, out_plan->gen_aes[s]));
        }
        cur[r - 1u] = aes_mul_scalar(t, fb, out_plan->gen_aes[r - 1u]);
    }

    // Wire position j = n-1 down to 0: X_{n-1} = 1, stepping by beta!
    uint8_t xj = 1u;
    uint8_t xj_inv = 1u;
    uint8_t pref = 1u;
    const uint8_t pref_step = t.exp_tbl[(inv_beta_log * fcr) % 255u];

    for (uint32_t rev = 0u; rev < n; ++rev) {
        const uint32_t j = n - 1u - rev;
        out_plan->xj_aes[j] = xj;
        out_plan->xj_inv_aes[j] = xj_inv;
        out_plan->xj_inv2_aes[j] = aes_mul_scalar(t, xj_inv, xj_inv);
        out_plan->forney_pref_aes[j] = pref;

        xj = aes_mul_scalar(t, xj, beta_val);
        xj_inv = aes_mul_scalar(t, xj_inv, inv_beta_val);
        pref = aes_mul_scalar(t, pref, pref_step);
    }
}

consteval Rs1bPlan make_static_plan(
    uint32_t rep_id, uint32_t n, uint32_t k, uint32_t fcr, uint32_t prim) noexcept {
    Rs1bPlan pl{};
    populate_plan_constexpr(kGf8Tables, rep_id, n, k, fcr, prim, &pl);
    return pl;
}

static constexpr size_t kNumCachedPlans = 15u;
alignas(64) static constexpr Rs1bPlan kCachedPlans[kNumCachedPlans] = {
    make_static_plan(kRep11DPoly, 15u,  13u,  0u,   1u),  // IL2P 15/13
    make_static_plan(kRep11DPoly, 26u,  19u,  0u,   1u),  // QR 26/19
    make_static_plan(kRep11DPoly, 44u,  28u,  0u,   1u),  // QR 44/28
    make_static_plan(kRep11DPoly, 49u,  31u,  0u,   1u),  // QR 49/31
    make_static_plan(kRep11DPoly, 86u,  68u,  0u,   1u),  // QR 86/68
    make_static_plan(kRep11DPoly, 155u, 125u, 1u,   1u),  // libcimbar 155/125
    make_static_plan(kRep12DPoly, 60u,  36u,  1u,   1u),  // ECC 200 60/36
    make_static_plan(kRep12DPoly, 98u,  62u,  1u,   1u),  // ECC 200 98/62
    make_static_plan(kRep12DPoly, 218u, 156u, 1u,   1u),  // ECC 200 144-sq long
    make_static_plan(kRep12DPoly, 217u, 155u, 1u,   1u),  // ECC 200 144-sq short
    make_static_plan(kRep12DPoly, 243u, 175u, 1u,   1u),  // ECC 200 / Aztec-8 243/175
    make_static_plan(kRep187Poly, 255u, 223u, 112u, 11u), // CCSDS 255/223 poly
    make_static_plan(kRep187Dual, 255u, 223u, 112u, 11u), // CCSDS 255/223 dual
    make_static_plan(kRep187Poly, 255u, 239u, 120u, 11u), // CCSDS 255/239 poly
    make_static_plan(kRep187Dual, 255u, 239u, 120u, 11u), // CCSDS 255/239 dual
};

consteval Cimbar155ParityTable build_cimbar155_parity_table() noexcept {
    Cimbar155ParityTable tbl{};
    uint8_t bitrev8[256] = {};
    for (uint32_t x = 0u; x < 256u; ++x) {
        uint32_t r = ((x & 0xF0u) >> 4u) | ((x & 0x0Fu) << 4u);
        r = ((r & 0xCCu) >> 2u) | ((r & 0x33u) << 2u);
        r = ((r & 0xAAu) >> 1u) | ((r & 0x55u) << 1u);
        bitrev8[x] = static_cast<uint8_t>(r);
    }

    const Rs1bPlan &pl = kCachedPlans[5]; // n=155, k=125, r=30, 0x11D, fcr=1, prim=1
    uint8_t rem_aes[30] = {};
    for (uint32_t s = 0u; s < 30u; ++s) {
        rem_aes[s] = pl.gen_aes[s];
    }

    for (uint32_t rev = 0u; rev < 125u; ++rev) {
        const uint32_t byte_j = 124u - rev;
        for (uint32_t bit_in_b = 0u; bit_in_b < 8u; ++bit_in_b) {
            const uint8_t wire_mask = static_cast<uint8_t>(1u << (7u - bit_in_b));
            const uint8_t aes_val = kGf8Tables.to_aes_lut[kRep11DPoly][wire_mask];
            const uint32_t aes_log = kGf8Tables.log_tbl[aes_val];
            const uint32_t col_idx = 8u * byte_j + bit_in_b;
            for (uint32_t pb = 0u; pb < 30u; ++pb) {
                const uint8_t rp = rem_aes[pb];
                if (rp == 0u) {
                    continue;
                }
                const uint8_t p_aes = kGf8Tables.exp_tbl[aes_log + kGf8Tables.log_tbl[rp]];
                const uint8_t p_wire = kGf8Tables.from_aes_lut[kRep11DPoly][p_aes];
                tbl.cols[col_idx][pb >> 3u] |= static_cast<uint64_t>(bitrev8[p_wire]) << (8u * (pb & 7u));
            }
        }
        if (byte_j > 0u) {
            const uint8_t fb = rem_aes[0];
            for (uint32_t s = 0u; s < 29u; ++s) {
                rem_aes[s] = static_cast<uint8_t>(rem_aes[s + 1u] ^ aes_mul_scalar(kGf8Tables, fb, pl.gen_aes[s]));
            }
            rem_aes[29] = aes_mul_scalar(kGf8Tables, fb, pl.gen_aes[29]);
        }
    }
    return tbl;
}

alignas(64) static constexpr Cimbar155ParityTable kCimbar155ParityTable = build_cimbar155_parity_table();

static inline bool is_coprime_255(uint32_t prim) noexcept {
    return (prim % 3u != 0u) && (prim % 5u != 0u) && (prim % 17u != 0u);
}

} // namespace

const Cimbar155ParityTable &cimbar155_parity_table() noexcept {
    return kCimbar155ParityTable;
}

const Rs1bPlan &ccsds_poly_255_223_plan() noexcept {
    return kCachedPlans[11];
}

const Gf8Tables &gf8_tables() noexcept {
    return kGf8Tables;
}

bobcat_status_t validate_rs1b_params(
    const bobcat_rs1b_params_t *p,
    bool require_soft_mode,
    uint32_t *out_rep_id) noexcept {
    if (p == nullptr || !is_aligned_ptr(p, alignof(bobcat_rs1b_params_t))) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->struct_bytes != sizeof(bobcat_rs1b_params_t)) {
        return BOBCAT_ERR_INVALID_ARG;
    }
    if (p->abi_version != BOBCAT_ABI_VERSION) {
        return BOBCAT_ERR_ABI_MISMATCH;
    }
    if (p->reserved[0] != 0u || p->reserved[1] != 0u || p->reserved[2] != 0u) {
        return BOBCAT_ERR_RESERVED_NONZERO;
    }

    uint32_t rep = kRep11DPoly;
    if (p->polynomial == 0x11Du) {
        if (p->basis == BOBCAT_BASIS_CCSDS_DUAL) {
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        }
        if (p->basis != BOBCAT_BASIS_POLY) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        rep = kRep11DPoly;
    } else if (p->polynomial == 0x12Du) {
        if (p->basis == BOBCAT_BASIS_CCSDS_DUAL) {
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        }
        if (p->basis != BOBCAT_BASIS_POLY) {
            return BOBCAT_ERR_INVALID_ARG;
        }
        rep = kRep12DPoly;
    } else if (p->polynomial == 0x187u) {
        if (p->basis == BOBCAT_BASIS_POLY) {
            rep = kRep187Poly;
        } else if (p->basis == BOBCAT_BASIS_CCSDS_DUAL) {
            rep = kRep187Dual;
        } else {
            return BOBCAT_ERR_INVALID_ARG;
        }
    } else {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }

    if (p->soft_mode > BOBCAT_RS_BIT_ERASURES) {
        return BOBCAT_ERR_UNSUPPORTED_PROFILE;
    }
    if (require_soft_mode && p->soft_mode == 0u) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if (p->k < 1u || p->k >= p->n || p->n > 255u ||
        p->fcr >= 255u || p->prim < 1u || p->prim >= 255u ||
        !is_coprime_255(p->prim)) {
        return BOBCAT_ERR_INVALID_ARG;
    }

    if (p->soft_mode == BOBCAT_RS_BIT_ERASURES) {
        if (p->n != 155u || p->k != 125u || p->polynomial != 0x11Du ||
            p->fcr != 1u || p->prim != 1u || p->basis != BOBCAT_BASIS_POLY) {
            return BOBCAT_ERR_UNSUPPORTED_PROFILE;
        }
    }

    if (out_rep_id != nullptr) {
        *out_rep_id = rep;
    }
    return BOBCAT_OK;
}

static inline constexpr uint64_t pack_rs1b_plan_key(
    uint32_t rep_id, uint32_t n, uint32_t k, uint32_t fcr, uint32_t prim) noexcept {
    return (static_cast<uint64_t>(rep_id) << 32u) |
           (static_cast<uint64_t>(n) << 24u) |
           (static_cast<uint64_t>(k) << 16u) |
           (static_cast<uint64_t>(fcr) << 8u) |
           static_cast<uint64_t>(prim);
}

alignas(64) static constexpr uint64_t kCachedPlanKeys[kNumCachedPlans] = {
    pack_rs1b_plan_key(kRep11DPoly, 15u,  13u,  0u,   1u),
    pack_rs1b_plan_key(kRep11DPoly, 26u,  19u,  0u,   1u),
    pack_rs1b_plan_key(kRep11DPoly, 44u,  28u,  0u,   1u),
    pack_rs1b_plan_key(kRep11DPoly, 49u,  31u,  0u,   1u),
    pack_rs1b_plan_key(kRep11DPoly, 86u,  68u,  0u,   1u),
    pack_rs1b_plan_key(kRep11DPoly, 155u, 125u, 1u,   1u),
    pack_rs1b_plan_key(kRep12DPoly, 60u,  36u,  1u,   1u),
    pack_rs1b_plan_key(kRep12DPoly, 98u,  62u,  1u,   1u),
    pack_rs1b_plan_key(kRep12DPoly, 218u, 156u, 1u,   1u),
    pack_rs1b_plan_key(kRep12DPoly, 217u, 155u, 1u,   1u),
    pack_rs1b_plan_key(kRep12DPoly, 243u, 175u, 1u,   1u),
    pack_rs1b_plan_key(kRep187Poly, 255u, 223u, 112u, 11u),
    pack_rs1b_plan_key(kRep187Dual, 255u, 223u, 112u, 11u),
    pack_rs1b_plan_key(kRep187Poly, 255u, 239u, 120u, 11u),
    pack_rs1b_plan_key(kRep187Dual, 255u, 239u, 120u, 11u),
};

const Rs1bPlan *resolve_rs1b_plan(
    const bobcat_rs1b_params_t &p,
    uint32_t rep_id,
    Rs1bPlan *scratch_plan) noexcept {
    const uint64_t target = pack_rs1b_plan_key(rep_id, p.n, p.k, p.fcr, p.prim);
    for (size_t i = 0u; i < kNumCachedPlans; ++i) {
        if (kCachedPlanKeys[i] == target) {
            return &kCachedPlans[i];
        }
    }
    populate_plan_constexpr(kGf8Tables, rep_id, p.n, p.k, p.fcr, p.prim, scratch_plan);
    scratch_plan->soft_mode = p.soft_mode;
    return scratch_plan;
}

void init_rs1b_plan(
    const bobcat_rs1b_params_t &p,
    uint32_t rep_id,
    Rs1bPlan *out_plan) noexcept {
    populate_plan_constexpr(kGf8Tables, rep_id, p.n, p.k, p.fcr, p.prim, out_plan);
    out_plan->soft_mode = p.soft_mode;
}

} // namespace bobcat::rs1b
