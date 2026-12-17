/*
 * Bobcat (BOBCAT_1.0) — Freestanding Dual-Basis CCSDS RS(255, 223) Encoder & BDD
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "viterbi/internal.hpp"

namespace bobcat::viterbi {

namespace {

// GF(2^8) modulo 0x187, primitive element alpha = 0x02, CCSDS fcr = 112, prim = 11 (beta = alpha^11)
static consteval uint8_t ce_gf187_mul(uint8_t a, uint8_t b) noexcept {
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
            x ^= 0x187u;
        }
    }
    return static_cast<uint8_t>(res & 0xFFu);
}

struct alignas(64) CcsdsGf187Tables {
    uint8_t exp_tbl[512];
    uint8_t log_tbl[256];
    uint8_t inv_tbl[256];
    // Generator polynomial g(x) = prod_{i=0..31} (x + beta^(112 + i)), g[0..32] ascending degree (g[32] = 1)
    uint8_t gen_poly[33];
    // For wire index j in 0..254: X_j = beta^(254 - j), X_j_inv = X_j^(-1), X_j_forney = X_j^(1 - 112) = X_j^144
    uint8_t x_loc[255];
    uint8_t x_inv[255];
    uint8_t x_forney[255];
    // Syndrome evaluation roots R_i = beta^(112 + i) for i = 0..31
    uint8_t syn_roots[32];
};

static consteval CcsdsGf187Tables build_ccsds_tables() noexcept {
    CcsdsGf187Tables t{};
    uint8_t cur = 1u;
    for (uint32_t i = 0u; i < 512u; ++i) {
        t.exp_tbl[i] = cur;
        cur = ce_gf187_mul(cur, 0x02u);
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

    t.gen_poly[0] = 1u;
    for (uint32_t i = 0u; i < 32u; ++i) {
        const uint8_t root = t.exp_tbl[(11u * (112u + i)) % 255u];
        t.syn_roots[i] = root;
        for (uint32_t j = i + 1u; j > 0u; --j) {
            t.gen_poly[j] = static_cast<uint8_t>(
                t.gen_poly[j - 1u] ^ ce_gf187_mul(t.gen_poly[j], root));
        }
        t.gen_poly[0] = ce_gf187_mul(t.gen_poly[0], root);
    }

    for (uint32_t j = 0u; j < 255u; ++j) {
        const uint32_t x_log = (11u * (254u - j)) % 255u;
        t.x_loc[j] = t.exp_tbl[x_log];
        t.x_inv[j] = t.exp_tbl[(255u - x_log) % 255u];
        t.x_forney[j] = t.exp_tbl[(x_log * 144u) % 255u];
    }
    return t;
}

inline constexpr CcsdsGf187Tables kCcsdsRs = build_ccsds_tables();

static inline uint8_t gf187_mul(uint8_t a, uint8_t b) noexcept {
    if (a == 0u || b == 0u) {
        return 0u;
    }
    return kCcsdsRs.exp_tbl[static_cast<uint32_t>(kCcsdsRs.log_tbl[a]) +
                            static_cast<uint32_t>(kCcsdsRs.log_tbl[b])];
}

static void compute_syndromes_32(const uint8_t *y_conv_255, uint8_t *syn_32) noexcept {
    for (uint32_t i = 0u; i < 32u; ++i) {
        const uint8_t r = kCcsdsRs.syn_roots[i];
        uint8_t acc = 0u;
        for (uint32_t j = 0u; j < 255u; ++j) {
            acc = static_cast<uint8_t>(gf187_mul(acc, r) ^ y_conv_255[j]);
        }
        syn_32[i] = acc;
    }
}

} // namespace

void ccsds_rs255_223_encode_dual(
    const ViterbiKernelTable &vtbl,
    const uint8_t *msg_dual_223,
    uint8_t *cw_dual_255) noexcept {
    uint8_t msg_conv[223];
    vtbl.ccsds_dual_xform(msg_dual_223, 223u, 0u, msg_conv);

    uint8_t rem[32] = { 0u };
    for (uint32_t i = 0u; i < 223u; ++i) {
        const uint8_t fb = static_cast<uint8_t>(msg_conv[i] ^ rem[0]);
        if (fb != 0u) {
            const uint32_t fb_log = kCcsdsRs.log_tbl[fb];
            for (uint32_t j = 0u; j < 31u; ++j) {
                const uint8_t gc = kCcsdsRs.gen_poly[31u - j];
                const uint8_t prod = (gc != 0u)
                    ? kCcsdsRs.exp_tbl[fb_log + static_cast<uint32_t>(kCcsdsRs.log_tbl[gc])]
                    : 0u;
                rem[j] = static_cast<uint8_t>(rem[j + 1u] ^ prod);
            }
            const uint8_t g0 = kCcsdsRs.gen_poly[0];
            rem[31] = (g0 != 0u)
                ? kCcsdsRs.exp_tbl[fb_log + static_cast<uint32_t>(kCcsdsRs.log_tbl[g0])]
                : 0u;
        } else {
            for (uint32_t j = 0u; j < 31u; ++j) {
                rem[j] = rem[j + 1u];
            }
            rem[31] = 0u;
        }
    }

    __builtin_memcpy(cw_dual_255, msg_dual_223, 223u);
    vtbl.ccsds_dual_xform(rem, 32u, 1u, cw_dual_255 + 223u);
}

bool ccsds_rs255_223_decode_dual(
    const ViterbiKernelTable &vtbl,
    const uint8_t *rx_dual_255,
    const uint8_t *eras_positions,
    uint32_t eras_count,
    uint8_t *out_cw_dual_255,
    uint32_t *out_residual_byte_rank) noexcept {
    if (eras_count > 32u) {
        return false;
    }

    uint8_t is_erased[255] = { 0u };
    for (uint32_t i = 0u; i < eras_count; ++i) {
        const uint8_t pos = eras_positions[i];
        if (pos >= 255u || is_erased[pos] != 0u) {
            return false;
        }
        is_erased[pos] = 1u;
    }

    uint8_t y_conv[255];
    vtbl.ccsds_dual_xform(rx_dual_255, 255u, 0u, y_conv);

    uint8_t syn[32];
    compute_syndromes_32(y_conv, syn);

    uint8_t any_syn = 0u;
    for (uint32_t i = 0u; i < 32u; ++i) {
        any_syn |= syn[i];
    }
    if (eras_count == 0u && any_syn == 0u) {
        __builtin_memcpy(out_cw_dual_255, rx_dual_255, 255u);
        *out_residual_byte_rank = 32u;
        return true;
    }

    // Erasure locator Gamma(z) = prod_{j in E} (1 + X_j z)
    uint8_t gamma[33] = { 0u };
    gamma[0] = 1u;
    for (uint32_t i = 0u; i < eras_count; ++i) {
        const uint8_t xj = kCcsdsRs.x_loc[eras_positions[i]];
        for (uint32_t d = i + 1u; d > 0u; --d) {
            gamma[d] = static_cast<uint8_t>(gamma[d] ^ gf187_mul(gamma[d - 1u], xj));
        }
    }

    // Modified syndromes Xi = (S * Gamma) mod z^32; run BM on samples [eras_count .. 31]
    uint8_t xi[32] = { 0u };
    for (uint32_t i = 0u; i < 32u; ++i) {
        uint8_t acc = 0u;
        const uint32_t max_d = (i < eras_count) ? i : eras_count;
        for (uint32_t d = 0u; d <= max_d; ++d) {
            acc = static_cast<uint8_t>(acc ^ gf187_mul(gamma[d], syn[i - d]));
        }
        xi[i] = acc;
    }

    const uint32_t bm_len = 32u - eras_count;
    uint8_t c_poly[33] = { 0u };
    uint8_t b_poly[33] = { 0u };
    c_poly[0] = 1u;
    b_poly[0] = 1u;
    uint32_t l_deg = 0u;
    uint32_t m_shift = 1u;
    uint8_t b_prev = 1u;

    for (uint32_t i = 0u; i < bm_len; ++i) {
        uint8_t disc = xi[eras_count + i];
        for (uint32_t j = 1u; j <= l_deg; ++j) {
            disc = static_cast<uint8_t>(disc ^ gf187_mul(c_poly[j], xi[eras_count + i - j]));
        }
        if (disc == 0u) {
            ++m_shift;
        } else {
            uint8_t old_c[33];
            __builtin_memcpy(old_c, c_poly, sizeof(old_c));
            const uint8_t scale = gf187_mul(disc, kCcsdsRs.inv_tbl[b_prev]);
            for (uint32_t j = 0u; j + m_shift <= 32u; ++j) {
                if (b_poly[j] != 0u) {
                    c_poly[j + m_shift] = static_cast<uint8_t>(
                        c_poly[j + m_shift] ^ gf187_mul(scale, b_poly[j]));
                }
            }
            if (2u * l_deg <= i) {
                l_deg = i + 1u - l_deg;
                __builtin_memcpy(b_poly, old_c, sizeof(b_poly));
                b_prev = disc;
                m_shift = 1u;
            } else {
                ++m_shift;
            }
        }
    }

    if (2u * l_deg + eras_count > 32u) {
        return false;
    }

    const uint32_t tot_deg = l_deg + eras_count;
    uint8_t lambda[33] = { 0u };
    for (uint32_t i = 0u; i <= eras_count; ++i) {
        for (uint32_t j = 0u; j <= l_deg; ++j) {
            lambda[i + j] = static_cast<uint8_t>(lambda[i + j] ^ gf187_mul(gamma[i], c_poly[j]));
        }
    }

    uint8_t omega[32] = { 0u };
    for (uint32_t i = 0u; i < 32u; ++i) {
        uint8_t acc = 0u;
        const uint32_t max_d = (i < tot_deg) ? i : tot_deg;
        for (uint32_t d = 0u; d <= max_d; ++d) {
            acc = static_cast<uint8_t>(acc ^ gf187_mul(syn[i - d], lambda[d]));
        }
        omega[i] = acc;
    }

    // Chien root scan + Forney magnitude evaluation
    uint8_t root_pos[32];
    uint32_t root_cnt = 0u;
    uint32_t eras_found = 0u;

    for (uint32_t j = 0u; j < 255u; ++j) {
        const uint8_t z = kCcsdsRs.x_inv[j];
        uint8_t val = 0u;
        for (int32_t d = static_cast<int32_t>(tot_deg); d >= 0; --d) {
            val = static_cast<uint8_t>(gf187_mul(val, z) ^ lambda[d]);
        }
        if (val == 0u) {
            if (root_cnt >= 32u) {
                return false;
            }
            root_pos[root_cnt++] = static_cast<uint8_t>(j);
            if (is_erased[j] != 0u) {
                ++eras_found;
            }
        }
    }

    if (root_cnt != tot_deg || eras_found != eras_count) {
        return false;
    }

    uint32_t changed_outside_e = 0u;
    for (uint32_t r = 0u; r < root_cnt; ++r) {
        const uint32_t j = root_pos[r];
        const uint8_t z = kCcsdsRs.x_inv[j];
        const uint8_t z2 = gf187_mul(z, z);

        // Formal derivative dLambda/dz = sum_{d odd} Lambda_d z^(d - 1)
        uint8_t deriv = 0u;
        uint8_t zp = 1u;
        for (uint32_t d = 1u; d <= tot_deg; d += 2u) {
            deriv = static_cast<uint8_t>(deriv ^ gf187_mul(lambda[d], zp));
            zp = gf187_mul(zp, z2);
        }
        if (deriv == 0u) {
            return false;
        }

        uint8_t om_val = 0u;
        for (int32_t d = 31; d >= 0; --d) {
            om_val = static_cast<uint8_t>(gf187_mul(om_val, z) ^ omega[d]);
        }
        const uint8_t delta = gf187_mul(
            kCcsdsRs.x_forney[j],
            gf187_mul(om_val, kCcsdsRs.inv_tbl[deriv]));

        if (is_erased[j] == 0u) {
            if (delta == 0u) {
                return false;
            }
            ++changed_outside_e;
        }
        y_conv[j] = static_cast<uint8_t>(y_conv[j] ^ delta);
    }

    if (2u * changed_outside_e + eras_count > 32u) {
        return false;
    }

    uint8_t check_syn[32];
    compute_syndromes_32(y_conv, check_syn);
    for (uint32_t i = 0u; i < 32u; ++i) {
        if (check_syn[i] != 0u) {
            return false;
        }
    }

    vtbl.ccsds_dual_xform(y_conv, 255u, 1u, out_cw_dual_255);
    *out_residual_byte_rank = 32u - (2u * l_deg + eras_count);
    return true;
}

} // namespace bobcat::viterbi
