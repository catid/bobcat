/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Freestanding Dual-Basis CCSDS RS(255, 223) Encoder & BDD
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Self-reciprocal CCSDS RS(255, 223) SIMD delegation via rs1b per-ISA kernels:
 * Correspondence with Jeff Reid
 */

#include <string.h>
#include "viterbi/internal.hpp"
#include "rs1b/kernels.hpp"

namespace bobcat::viterbi {

namespace {

static inline const rs1b::Rs1bKernelTable &resolve_ccsds_rs_kernels(uint32_t active_isa) noexcept {
    const rs1b::Rs1bKernelTable *kt = rs1b::select_rs1b_kernels(active_isa);
    return (kt != nullptr) ? *kt : rs1b::kRs1bKernelsScalar;
}

// GF(2^8) modulo 0x187, primitive element alpha = 0x02, CCSDS fcr = 112, prim = 11 (beta = alpha^11)
static consteval uint8_t ce_gf187_mul(uint8_t a, uint8_t b) noexcept {
    if (a == 0u || b == 0u) {
        return 0u;
    }
    uint32_t p =
        ((b & 0x01u) ? (uint32_t{a} << 0u) : 0u) ^
        ((b & 0x02u) ? (uint32_t{a} << 1u) : 0u) ^
        ((b & 0x04u) ? (uint32_t{a} << 2u) : 0u) ^
        ((b & 0x08u) ? (uint32_t{a} << 3u) : 0u) ^
        ((b & 0x10u) ? (uint32_t{a} << 4u) : 0u) ^
        ((b & 0x20u) ? (uint32_t{a} << 5u) : 0u) ^
        ((b & 0x40u) ? (uint32_t{a} << 6u) : 0u) ^
        ((b & 0x80u) ? (uint32_t{a} << 7u) : 0u);
    if ((p & 0x4000u) != 0u) p ^= (0x187u << 6u);
    if ((p & 0x2000u) != 0u) p ^= (0x187u << 5u);
    if ((p & 0x1000u) != 0u) p ^= (0x187u << 4u);
    if ((p & 0x0800u) != 0u) p ^= (0x187u << 3u);
    if ((p & 0x0400u) != 0u) p ^= (0x187u << 2u);
    if ((p & 0x0200u) != 0u) p ^= (0x187u << 1u);
    if ((p & 0x0100u) != 0u) p ^= (0x187u << 0u);
    return static_cast<uint8_t>(p);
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
    // log_alpha(X_j) and log_alpha(X_j^112) = log_alpha(R_0^(254 - j)) in 0..254 for O(32) sparse Delta-S
    uint8_t x_log_pos[255];
    uint8_t syn0_log_pos[255];
    // Inverse locator lookup: loc_to_pos[X_j] = j (0xFF for 0) for O(1) degree-1 Chien
    uint8_t loc_to_pos[256];
    // Syndrome evaluation roots R_i = beta^(112 + i) for i = 0..31
    uint8_t syn_roots[32];
    // Direct constant-multiply LUT:
    //   mul_step[d][v] = v * beta^d       (parallel Chien state step z_{j+1}^d = z_j^d * beta^d)
    uint8_t mul_step[33][256];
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
        const uint32_t r_log = (11u * (112u + i)) % 255u;
        const uint8_t root = t.exp_tbl[r_log];
        t.syn_roots[i] = root;
        for (uint32_t j = i + 1u; j > 0u; --j) {
            t.gen_poly[j] = static_cast<uint8_t>(
                t.gen_poly[j - 1u] ^ ce_gf187_mul(t.gen_poly[j], root));
        }
        t.gen_poly[0] = ce_gf187_mul(t.gen_poly[0], root);
    }

    for (uint32_t v = 0u; v < 256u; ++v) {
        t.loc_to_pos[v] = 0xFFu;
    }
    for (uint32_t j = 0u; j < 255u; ++j) {
        const uint32_t x_log = (11u * (254u - j)) % 255u;
        t.x_loc[j] = t.exp_tbl[x_log];
        t.x_inv[j] = t.exp_tbl[(255u - x_log) % 255u];
        t.x_forney[j] = t.exp_tbl[(x_log * 144u) % 255u];
        t.x_log_pos[j] = static_cast<uint8_t>(x_log);
        t.syn0_log_pos[j] = static_cast<uint8_t>((x_log * 112u) % 255u);
        t.loc_to_pos[t.x_loc[j]] = static_cast<uint8_t>(j);
    }

    for (uint32_t d = 0u; d <= 32u; ++d) {
        const uint32_t s_log = (11u * d) % 255u;
        t.mul_step[d][0] = 0u;
        for (uint32_t v = 1u; v < 256u; ++v) {
            t.mul_step[d][v] = t.exp_tbl[static_cast<uint32_t>(t.log_tbl[v]) + s_log];
        }
    }
    return t;
}

inline constexpr CcsdsGf187Tables kCcsdsRs = build_ccsds_tables();

static consteval bool verify_ccsds_tables() noexcept {
    if (kCcsdsRs.mul_step[1][1u] != kCcsdsRs.x_inv[0]) {
        return false;
    }
    for (uint32_t j = 0u; j < 254u; ++j) {
        if (kCcsdsRs.mul_step[1][kCcsdsRs.x_inv[j]] != kCcsdsRs.x_inv[j + 1u]) {
            return false;
        }
    }
    for (uint32_t j = 0u; j < 255u; ++j) {
        if (kCcsdsRs.loc_to_pos[kCcsdsRs.x_loc[j]] != j) {
            return false;
        }
    }
    const uint32_t test_pos[5] = { 0u, 1u, 127u, 253u, 254u };
    for (uint32_t idx = 0u; idx < 5u; ++idx) {
        const uint32_t p = test_pos[idx];
        const uint8_t delta = 0x53u;
        uint32_t cur = static_cast<uint32_t>(kCcsdsRs.log_tbl[delta]) +
                       static_cast<uint32_t>(kCcsdsRs.syn0_log_pos[p]);
        if (cur >= 255u) {
            cur -= 255u;
        }
        const uint32_t step = kCcsdsRs.x_log_pos[p];
        for (uint32_t i = 0u; i < 32u; ++i) {
            uint8_t horner = 0u;
            for (uint32_t j = 0u; j < 255u; ++j) {
                horner = static_cast<uint8_t>(
                    ce_gf187_mul(horner, kCcsdsRs.syn_roots[i]) ^ ((j == p) ? delta : 0u));
            }
            if (kCcsdsRs.exp_tbl[cur] != horner) {
                return false;
            }
            cur += step;
            if (cur >= 255u) {
                cur -= 255u;
            }
        }
    }
    return true;
}
static_assert(verify_ccsds_tables(), "CCSDS GF(2^8)/0x187 fast tables must match Horner reference");

static inline uint8_t gf187_mul(uint8_t a, uint8_t b) noexcept {
    if (a == 0u || b == 0u) {
        return 0u;
    }
    return kCcsdsRs.exp_tbl[static_cast<uint32_t>(kCcsdsRs.log_tbl[a]) +
                            static_cast<uint32_t>(kCcsdsRs.log_tbl[b])];
}



// Sparse syndrome update: XORs delta * R_i^(254 - pos) into syn_32[0..31] in 32 branchless steps.
static inline void xor_sparse_syndrome_delta(
    uint8_t pos,
    uint8_t delta,
    uint8_t *syn_32) noexcept {
    if (delta == 0u) {
        return;
    }
    uint32_t cur = static_cast<uint32_t>(kCcsdsRs.log_tbl[delta]) +
                   static_cast<uint32_t>(kCcsdsRs.syn0_log_pos[pos]);
    cur = (cur >= 255u) ? (cur - 255u) : cur;
    const uint32_t step = kCcsdsRs.x_log_pos[pos];
    for (uint32_t i = 0u; i < 32u; ++i) {
        syn_32[i] = static_cast<uint8_t>(syn_32[i] ^ kCcsdsRs.exp_tbl[cur]);
        cur += step;
        cur = (cur >= 255u) ? (cur - 255u) : cur;
    }
}

static inline bool dispatch_ccsds_chien_simd(
    const ViterbiKernelTable &vtbl,
    const uint8_t *lambda,
    uint32_t tot_deg,
    const uint8_t *is_erased_255,
    uint8_t *root_pos,
    uint32_t &root_cnt,
    uint32_t &eras_found) noexcept {
    if (&vtbl == &kViterbiScalar) {
        return false;
    }
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX512_GFNI)
    if (&vtbl == &kViterbiAvx512Gfni) {
        ccsds_chien_avx512_gfni(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return true;
    }
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX512)
    if (&vtbl == &kViterbiAvx512) {
        ccsds_chien_avx512(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return true;
    }
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX2_GFNI)
    if (&vtbl == &kViterbiAvx2Gfni) {
        ccsds_chien_avx2_gfni(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return true;
    }
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_AVX2)
    if (&vtbl == &kViterbiAvx2) {
        ccsds_chien_avx2(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return true;
    }
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_SSSE3)
    if (&vtbl == &kViterbiSsse3) {
        ccsds_chien_ssse3(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return true;
    }
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_SHA3)
    if (&vtbl == &kViterbiNeonSha3) {
        ccsds_chien_neon_sha3(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return true;
    }
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_NEON_V80)
    if (&vtbl == &kViterbiNeonV80) {
        ccsds_chien_neon_v80(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return true;
    }
#endif
#if defined(BOBCAT_HAS_VITERBI_KERNEL_WASM_SIMD128)
    if (&vtbl == &kViterbiWasmSimd128) {
        ccsds_chien_wasm_simd128(lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found);
        return true;
    }
#endif
    (void)lambda;
    (void)tot_deg;
    (void)is_erased_255;
    (void)root_pos;
    (void)root_cnt;
    (void)eras_found;
    return false;
}

// Core algebraic errors-and-erasures solver given precomputed (syn, gamma, xi, is_erased).
// Leaves y_base_conv untouched; writes out_cw_dual_255 only on verified 0-syndrome success.
static bool solve_ccsds_rs_from_xi(
    const ViterbiKernelTable &vtbl,
    const uint8_t *y_base_conv_255,
    const uint8_t *diff_pos,
    const uint8_t *diff_conv,
    uint32_t diff_cnt,
    const uint8_t *syn_32,
    const uint8_t *gamma,
    const uint8_t *xi_32,
    const uint8_t *is_erased_255,
    uint32_t eras_count,
    uint8_t *out_cw_dual_255,
    uint32_t *out_residual_byte_rank,
    uint8_t *out_err_pos_opt,
    uint8_t *out_err_cnt_opt) noexcept {
    const uint32_t bm_len = 32u - eras_count;
    uint8_t c_poly[33] = { 0u };
    uint8_t b_poly[33] = { 0u };
    c_poly[0] = 1u;
    b_poly[0] = 1u;
    uint32_t l_deg = 0u;
    uint32_t m_shift = 1u;
    uint8_t b_prev = 1u;

    for (uint32_t i = 0u; i < bm_len; ++i) {
        uint8_t disc = xi_32[eras_count + i];
        for (uint32_t j = 1u; j <= l_deg; ++j) {
            disc = static_cast<uint8_t>(disc ^ gf187_mul(c_poly[j], xi_32[eras_count + i - j]));
        }
        if (disc == 0u) {
            ++m_shift;
        } else {
            uint8_t saved_c[33];
            memcpy(saved_c, c_poly, sizeof(saved_c));
            const uint8_t scale = gf187_mul(disc, kCcsdsRs.inv_tbl[b_prev]);
            const uint32_t scale_log = kCcsdsRs.log_tbl[scale];
            for (uint32_t j = 0u; j + m_shift <= 32u; ++j) {
                const uint8_t bj = b_poly[j];
                if (bj != 0u) {
                    c_poly[j + m_shift] = static_cast<uint8_t>(
                        c_poly[j + m_shift] ^
                        kCcsdsRs.exp_tbl[scale_log + static_cast<uint32_t>(kCcsdsRs.log_tbl[bj])]);
                }
            }
            if (2u * l_deg <= i) {
                l_deg = i + 1u - l_deg;
                memcpy(b_poly, saved_c, sizeof(b_poly));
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
    if (eras_count == 0u) {
        for (uint32_t j = 0u; j <= l_deg; ++j) {
            lambda[j] = c_poly[j];
        }
    } else if (l_deg == 0u) {
        for (uint32_t i = 0u; i <= eras_count; ++i) {
            lambda[i] = gamma[i];
        }
    } else {
        for (uint32_t i = 0u; i <= eras_count; ++i) {
            const uint8_t gi = gamma[i];
            if (gi != 0u) {
                const uint32_t gi_log = kCcsdsRs.log_tbl[gi];
                for (uint32_t j = 0u; j <= l_deg; ++j) {
                    const uint8_t cj = c_poly[j];
                    if (cj != 0u) {
                        lambda[i + j] = static_cast<uint8_t>(
                            lambda[i + j] ^
                            kCcsdsRs.exp_tbl[gi_log + static_cast<uint32_t>(kCcsdsRs.log_tbl[cj])]);
                    }
                }
            }
        }
    }

    // Parallel geometric-step Chien root search with O(1) degree-1 direct log and early root_cnt == tot_deg exit
    uint8_t root_pos[32] = { 0u };
    uint32_t root_cnt = 0u;
    uint32_t eras_found = 0u;

    if (tot_deg == 1u) {
        const uint8_t pos = kCcsdsRs.loc_to_pos[lambda[1]];
        if (pos >= 255u) {
            return false;
        }
        root_pos[0] = pos;
        root_cnt = 1u;
        if (is_erased_255[pos] != 0u) {
            eras_found = 1u;
        }
    } else if (tot_deg >= 2u &&
               dispatch_ccsds_chien_simd(vtbl, lambda, tot_deg, is_erased_255, root_pos, root_cnt, eras_found)) {
        // Handled by closed-form deg <= 4 or SIMD Chien leaf on non-scalar ISA tiers.
    } else if (tot_deg == 2u) {
        uint8_t r1 = kCcsdsRs.mul_step[1][lambda[1]];
        uint8_t r2 = kCcsdsRs.mul_step[2][lambda[2]];
        for (uint32_t j = 0u; j < 255u; ++j) {
            if ((1u ^ r1 ^ r2) == 0u) {
                root_pos[root_cnt++] = static_cast<uint8_t>(j);
                if (is_erased_255[j] != 0u) {
                    ++eras_found;
                }
                if (root_cnt == 2u) {
                    break;
                }
            }
            r1 = kCcsdsRs.mul_step[1][r1];
            r2 = kCcsdsRs.mul_step[2][r2];
        }
    } else if (tot_deg == 3u) {
        uint8_t r1 = kCcsdsRs.mul_step[1][lambda[1]];
        uint8_t r2 = kCcsdsRs.mul_step[2][lambda[2]];
        uint8_t r3 = kCcsdsRs.mul_step[3][lambda[3]];
        for (uint32_t j = 0u; j < 255u; ++j) {
            if ((1u ^ r1 ^ r2 ^ r3) == 0u) {
                root_pos[root_cnt++] = static_cast<uint8_t>(j);
                if (is_erased_255[j] != 0u) {
                    ++eras_found;
                }
                if (root_cnt == 3u) {
                    break;
                }
            }
            r1 = kCcsdsRs.mul_step[1][r1];
            r2 = kCcsdsRs.mul_step[2][r2];
            r3 = kCcsdsRs.mul_step[3][r3];
        }
    } else if (tot_deg == 4u) {
        uint8_t r1 = kCcsdsRs.mul_step[1][lambda[1]];
        uint8_t r2 = kCcsdsRs.mul_step[2][lambda[2]];
        uint8_t r3 = kCcsdsRs.mul_step[3][lambda[3]];
        uint8_t r4 = kCcsdsRs.mul_step[4][lambda[4]];
        for (uint32_t j = 0u; j < 255u; ++j) {
            if ((1u ^ r1 ^ r2 ^ r3 ^ r4) == 0u) {
                root_pos[root_cnt++] = static_cast<uint8_t>(j);
                if (is_erased_255[j] != 0u) {
                    ++eras_found;
                }
                if (root_cnt == 4u) {
                    break;
                }
            }
            r1 = kCcsdsRs.mul_step[1][r1];
            r2 = kCcsdsRs.mul_step[2][r2];
            r3 = kCcsdsRs.mul_step[3][r3];
            r4 = kCcsdsRs.mul_step[4][r4];
        }
    } else if (tot_deg > 0u) {
        uint8_t reg[33] = { 0u };
        for (uint32_t d = 1u; d <= tot_deg; ++d) {
            reg[d] = kCcsdsRs.mul_step[d][lambda[d]];
        }
        for (uint32_t j = 0u; j < 255u; ++j) {
            uint8_t acc = 1u;
            for (uint32_t d = 1u; d <= tot_deg; ++d) {
                const uint8_t v = reg[d];
                acc ^= v;
                reg[d] = kCcsdsRs.mul_step[d][v];
            }
            if (acc == 0u) {
                root_pos[root_cnt++] = static_cast<uint8_t>(j);
                if (is_erased_255[j] != 0u) {
                    ++eras_found;
                }
                if (root_cnt == tot_deg) {
                    break;
                }
            }
        }
    }

    if (root_cnt != tot_deg || eras_found != eras_count) {
        return false;
    }

    // Omega(z) = (S(z) * Lambda(z)) mod z^tot_deg == (Xi(z) * C(z)) mod z^tot_deg
    uint8_t omega[32] = { 0u };
    if (l_deg == 0u) {
        for (uint32_t i = 0u; i < tot_deg; ++i) {
            omega[i] = xi_32[i];
        }
    } else {
        for (uint32_t i = 0u; i < tot_deg; ++i) {
            uint8_t acc = xi_32[i]; // c_poly[0] == 1
            const uint32_t max_d = (i < l_deg) ? i : l_deg;
            for (uint32_t d = 1u; d <= max_d; ++d) {
                acc = static_cast<uint8_t>(acc ^ gf187_mul(xi_32[i - d], c_poly[d]));
            }
            omega[i] = acc;
        }
    }

    uint8_t delta_arr[32] = { 0u };
    uint32_t changed_outside_e = 0u;
    for (uint32_t r = 0u; r < root_cnt; ++r) {
        const uint32_t j = root_pos[r];
        const uint8_t z = kCcsdsRs.x_inv[j];
        const uint8_t z2 = gf187_mul(z, z);

        // Formal derivative dLambda/dz = sum_{d odd} Lambda_d z^(d - 1)
        uint8_t deriv = lambda[1];
        if (tot_deg >= 3u) {
            uint8_t zp = z2;
            for (uint32_t d = 3u; d <= tot_deg; d += 2u) {
                deriv = static_cast<uint8_t>(deriv ^ gf187_mul(lambda[d], zp));
                zp = gf187_mul(zp, z2);
            }
        }
        if (deriv == 0u) {
            return false;
        }

        uint8_t om_val = 0u;
        for (int32_t d = static_cast<int32_t>(tot_deg) - 1; d >= 0; --d) {
            om_val = static_cast<uint8_t>(gf187_mul(om_val, z) ^ omega[d]);
        }
        const uint8_t delta = gf187_mul(
            kCcsdsRs.x_forney[j],
            gf187_mul(om_val, kCcsdsRs.inv_tbl[deriv]));

        if (is_erased_255[j] == 0u) {
            if (delta == 0u) {
                return false;
            }
            ++changed_outside_e;
        }
        delta_arr[r] = delta;
    }

    if (2u * changed_outside_e + eras_count > 32u) {
        return false;
    }

    // Exact sparse post-correction syndrome verification: S(y ^ delta) == S(y) ^ S(delta) == 0
    uint8_t syn_rem[32];
    memcpy(syn_rem, syn_32, 32u);
    for (uint32_t r = 0u; r < root_cnt; ++r) {
        xor_sparse_syndrome_delta(root_pos[r], delta_arr[r], syn_rem);
    }
    uint8_t any_rem = 0u;
    for (uint32_t i = 0u; i < 32u; ++i) {
        any_rem |= syn_rem[i];
    }
    if (any_rem != 0u) {
        return false;
    }

    uint8_t y_corr[255];
    memcpy(y_corr, y_base_conv_255, 255u);
    for (uint32_t m = 0u; m < diff_cnt; ++m) {
        y_corr[diff_pos[m]] = static_cast<uint8_t>(y_corr[diff_pos[m]] ^ diff_conv[m]);
    }
    for (uint32_t r = 0u; r < root_cnt; ++r) {
        y_corr[root_pos[r]] = static_cast<uint8_t>(y_corr[root_pos[r]] ^ delta_arr[r]);
    }

    vtbl.ccsds_dual_xform(y_corr, 255u, 1u, out_cw_dual_255);
    *out_residual_byte_rank = 32u - (2u * l_deg + eras_count);
    if (out_err_pos_opt != nullptr && out_err_cnt_opt != nullptr) {
        *out_err_cnt_opt = static_cast<uint8_t>(root_cnt);
        for (uint32_t r = 0u; r < root_cnt; ++r) {
            out_err_pos_opt[r] = root_pos[r];
        }
    }
    return true;
}

} // namespace

void ccsds_rs255_223_encode_dual(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *msg_dual_223,
    uint8_t *cw_dual_255) noexcept {
    const rs1b::Rs1bKernelTable &rs_kt = resolve_ccsds_rs_kernels(active_isa);
    const rs1b::Gf8Tables &gf = rs1b::gf8_tables();
    const rs1b::Rs1bPlan &plan = rs1b::ccsds_poly_255_223_plan();

    alignas(64) uint8_t msg_conv[256];
    alignas(64) uint8_t msg_aes[256];
    alignas(64) uint8_t par_aes[64];
    alignas(64) uint8_t par_conv[64];

    vtbl.ccsds_dual_xform(msg_dual_223, 223u, 0u, msg_conv);
    rs_kt.map_basis(gf, msg_conv, msg_aes, 223u, rs1b::kRep187Poly, /*to_aes=*/true);
    rs_kt.encode_1cw_aes(gf, plan, msg_aes, par_aes);
    rs_kt.map_basis(gf, par_aes, par_conv, 32u, rs1b::kRep187Poly, /*to_aes=*/false);

    memcpy(cw_dual_255, msg_dual_223, 223u);
    vtbl.ccsds_dual_xform(par_conv, 32u, 1u, cw_dual_255 + 223u);
}

bool ccsds_rs255_223_decode_dual(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *rx_dual_255,
    const uint8_t *eras_positions,
    uint32_t eras_count,
    uint8_t *out_cw_dual_255,
    uint32_t *out_residual_byte_rank) noexcept {
    if (eras_count > 32u) {
        return false;
    }

    alignas(64) uint8_t erase_mask[256];
    if (eras_count > 0u) {
        memset(erase_mask, 0, 256u);
        for (uint32_t i = 0u; i < eras_count; ++i) {
            const uint8_t pos = eras_positions[i];
            if (pos >= 255u || erase_mask[pos] != 0u) {
                return false;
            }
            erase_mask[pos] = 0xFFu;
        }
    }

    const rs1b::Rs1bKernelTable &rs_kt = resolve_ccsds_rs_kernels(active_isa);
    const rs1b::Gf8Tables &gf = rs1b::gf8_tables();
    const rs1b::Rs1bPlan &plan = rs1b::ccsds_poly_255_223_plan();

    alignas(64) uint8_t y_conv[256];
    vtbl.ccsds_dual_xform(rx_dual_255, 255u, 0u, y_conv);

    rs1b::Rs1bSingleScratch sc;
    rs_kt.map_basis(gf, y_conv, sc.rx_aes, 255u, rs1b::kRep187Poly, /*to_aes=*/true);

    uint32_t e_cnt = 0u;
    uint32_t chg_out = 0u;
    uint32_t tot_chg = 0u;
    const uint8_t *er_ptr = (eras_count > 0u) ? erase_mask : nullptr;
    if (!rs_kt.decode_1cw_aes(
            gf, plan, sc.rx_aes, er_ptr, sc.corr_aes, &sc, &e_cnt, &chg_out, &tot_chg)) {
        return false;
    }

    if (tot_chg == 0u) {
        memcpy(out_cw_dual_255, rx_dual_255, 255u);
    } else {
        rs_kt.map_basis(gf, sc.corr_aes, y_conv, 255u, rs1b::kRep187Poly, /*to_aes=*/false);
        vtbl.ccsds_dual_xform(y_conv, 255u, 1u, out_cw_dual_255);
    }
    *out_residual_byte_rank = 32u - (2u * chg_out + eras_count);
    return true;
}

void ccsds_rs_init_path0_lane(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *rx0_dual_255,
    CcsdsLaneGmdState *st) noexcept {
    memcpy(st->rx0_dual, rx0_dual_255, 255u);
    vtbl.ccsds_dual_xform(rx0_dual_255, 255u, 0u, st->y0_conv);
    const rs1b::Rs1bKernelTable &rs_kt = resolve_ccsds_rs_kernels(active_isa);
    const rs1b::Gf8Tables &gf = rs1b::gf8_tables();
    const rs1b::Rs1bPlan &plan = rs1b::ccsds_poly_255_223_plan();
    alignas(64) uint8_t y0_aes[256];
    alignas(64) uint8_t syn_aes[64];
    rs_kt.map_basis(gf, st->y0_conv, y0_aes, 255u, rs1b::kRep187Poly, /*to_aes=*/true);
    rs_kt.syndromes_1cw_aes(gf, plan, y0_aes, syn_aes);
    rs_kt.map_basis(gf, syn_aes, st->syn0, 32u, rs1b::kRep187Poly, /*to_aes=*/false);

    memset(st->is_erased, 0, 255u);
    memset(st->gamma, 0, 33u);
    st->gamma[0] = 1u;
    memcpy(st->xi, st->syn0, 32u);
    st->cur_e = 0u;
    st->inited = 1u;
    st->gmd_invalid = 0u;
    st->err0_cnt = 0u;
    st->rank0 = 0u;

    uint8_t any_syn = 0u;
    for (uint32_t i = 0u; i < 32u; ++i) {
        any_syn |= st->syn0[i];
    }
    if (any_syn == 0u) {
        memcpy(st->corr0_dual, rx0_dual_255, 255u);
        st->rank0 = 32u;
        st->ok0 = 1u;
        return;
    }

    uint32_t rank = 0u;
    if (solve_ccsds_rs_from_xi(
            vtbl, st->y0_conv, nullptr, nullptr, 0u, st->syn0, st->gamma, st->xi,
            st->is_erased, 0u, st->corr0_dual, &rank, st->err0_pos, &st->err0_cnt)) {
        st->rank0 = static_cast<uint8_t>(rank);
        st->ok0 = 1u;
    } else {
        st->ok0 = 0u;
    }
}

bool ccsds_rs_decode_list_lane(
    const ViterbiKernelTable &vtbl,
    uint32_t active_isa,
    const uint8_t *rxk_dual_255,
    CcsdsLaneGmdState *st,
    const uint8_t **out_cw_dual_ptr,
    uint32_t *out_residual_byte_rank) noexcept {
    // Fast 8-byte scan collecting differing positions vs Path-0 rx0_dual (up to 32 sparse diffs)
    uint8_t diff_pos[32];
    uint32_t diff_cnt = 0u;
    bool overflow_32 = false;

    uint32_t j = 0u;
    for (; j + 8u <= 255u; j += 8u) {
        uint64_t a64 = 0u;
        uint64_t b64 = 0u;
        memcpy(&a64, rxk_dual_255 + j, 8u);
        memcpy(&b64, st->rx0_dual + j, 8u);
        if (a64 != b64) {
            for (uint32_t b = 0u; b < 8u; ++b) {
                if (rxk_dual_255[j + b] != st->rx0_dual[j + b]) {
                    if (diff_cnt < 32u) {
                        diff_pos[diff_cnt++] = static_cast<uint8_t>(j + b);
                    } else {
                        overflow_32 = true;
                    }
                }
            }
        }
    }
    for (; j < 255u; ++j) {
        if (rxk_dual_255[j] != st->rx0_dual[j]) {
            if (diff_cnt < 32u) {
                diff_pos[diff_cnt++] = static_cast<uint8_t>(j);
            } else {
                overflow_32 = true;
            }
        }
    }

    if (!overflow_32 && diff_cnt == 0u) {
        if (st->ok0 == 0u) {
            return false;
        }
        *out_cw_dual_ptr = st->corr0_dual;
        *out_residual_byte_rank = st->rank0;
        return true;
    }

    // Per-lane unique-decoding ball reuse around corr0_dual (d_min = 33 => radius 16)
    if (st->ok0 != 0u) {
        uint32_t w = 0u;
        if (!overflow_32) {
            w = st->err0_cnt;
            for (uint32_t m = 0u; m < diff_cnt; ++m) {
                const uint32_t p = diff_pos[m];
                const uint8_t c0 = st->corr0_dual[p];
                w += static_cast<uint32_t>(rxk_dual_255[p] != c0);
                w -= static_cast<uint32_t>(st->rx0_dual[p] != c0);
            }
        } else {
            for (uint32_t i = 0u; i < 255u; ++i) {
                w += static_cast<uint32_t>(rxk_dual_255[i] != st->corr0_dual[i]);
            }
        }
        if (w <= 16u) {
            *out_cw_dual_ptr = st->corr0_dual;
            *out_residual_byte_rank = 32u - 2u * w;
            return true;
        }
    }

    if (overflow_32) {
        if (!ccsds_rs255_223_decode_dual(
                vtbl, active_isa, rxk_dual_255, nullptr, 0u, st->corr_scratch, out_residual_byte_rank)) {
            return false;
        }
        *out_cw_dual_ptr = st->corr_scratch;
        return true;
    }

    uint8_t delta_dual[32] = { 0u };
    uint8_t delta_conv[32] = { 0u };
    for (uint32_t m = 0u; m < diff_cnt; ++m) {
        const uint32_t p = diff_pos[m];
        delta_dual[m] = static_cast<uint8_t>(rxk_dual_255[p] ^ st->rx0_dual[p]);
    }
    vtbl.ccsds_dual_xform(delta_dual, diff_cnt, 0u, delta_conv);

    uint8_t syn[32];
    memcpy(syn, st->syn0, 32u);
    for (uint32_t m = 0u; m < diff_cnt; ++m) {
        xor_sparse_syndrome_delta(diff_pos[m], delta_conv[m], syn);
    }

    uint8_t any_syn = 0u;
    for (uint32_t i = 0u; i < 32u; ++i) {
        any_syn |= syn[i];
    }
    if (any_syn == 0u) {
        memcpy(st->corr_scratch, rxk_dual_255, 255u);
        *out_cw_dual_ptr = st->corr_scratch;
        *out_residual_byte_rank = 32u;
        return true;
    }

    static constexpr uint8_t kZeroErased[255] = { 0u };
    static constexpr uint8_t kUnitGamma[33] = { 1u };
    if (!solve_ccsds_rs_from_xi(
            vtbl, st->y0_conv, diff_pos, delta_conv, diff_cnt, syn, kUnitGamma, syn,
            kZeroErased, 0u, st->corr_scratch, out_residual_byte_rank, nullptr, nullptr)) {
        return false;
    }
    *out_cw_dual_ptr = st->corr_scratch;
    return true;
}

bool ccsds_rs_decode_path0_gmd_step(
    const ViterbiKernelTable &vtbl,
    CcsdsLaneGmdState *st,
    const uint8_t *eras_positions_16,
    uint32_t target_e,
    const uint8_t **out_cw_dual_ptr,
    uint32_t *out_residual_byte_rank) noexcept {
    if (target_e > 16u || st->gmd_invalid != 0u || target_e < st->cur_e) {
        return false;
    }

    // Incrementally advance erasure locator Gamma_e(z) and modified syndromes Xi_e(z)
    while (st->cur_e < target_e) {
        const uint32_t idx = st->cur_e;
        const uint8_t pos = eras_positions_16[idx];
        if (pos >= 255u || st->is_erased[pos] != 0u) {
            st->gmd_invalid = 1u;
            return false;
        }
        st->is_erased[pos] = 1u;
        const uint32_t xj_log = kCcsdsRs.x_log_pos[pos];
        for (uint32_t d = idx + 1u; d > 0u; --d) {
            const uint8_t prev = st->gamma[d - 1u];
            if (prev != 0u) {
                st->gamma[d] = static_cast<uint8_t>(
                    st->gamma[d] ^ kCcsdsRs.exp_tbl[static_cast<uint32_t>(kCcsdsRs.log_tbl[prev]) + xj_log]);
            }
        }
        for (uint32_t d = 31u; d > 0u; --d) {
            const uint8_t prev = st->xi[d - 1u];
            if (prev != 0u) {
                st->xi[d] = static_cast<uint8_t>(
                    st->xi[d] ^ kCcsdsRs.exp_tbl[static_cast<uint32_t>(kCcsdsRs.log_tbl[prev]) + xj_log]);
            }
        }
        st->cur_e = static_cast<uint8_t>(idx + 1u);
    }

    // Exact Punctured-MDS Unique-Decoding Ball Reuse:
    // On punctured coordinates {0..254} minus E_e (d_min' = 33 - target_e), if Path 0 already
    // converged to corr0_dual with t_out errors outside E_e and 2*t_out + target_e <= 32,
    // errors-and-erasures BDD uniquely recovers corr0_dual with rank 32 - (2*t_out + target_e).
    if (st->ok0 != 0u) {
        uint32_t t_out = 0u;
        for (uint32_t r = 0u; r < st->err0_cnt; ++r) {
            t_out += static_cast<uint32_t>(st->is_erased[st->err0_pos[r]] == 0u);
        }
        if (2u * t_out + target_e <= 32u) {
            *out_cw_dual_ptr = st->corr0_dual;
            *out_residual_byte_rank = 32u - (2u * t_out + target_e);
            return true;
        }
    }

    if (!solve_ccsds_rs_from_xi(
            vtbl, st->y0_conv, nullptr, nullptr, 0u, st->syn0, st->gamma, st->xi,
            st->is_erased, target_e, st->corr_scratch, out_residual_byte_rank, nullptr, nullptr)) {
        return false;
    }
    *out_cw_dual_ptr = st->corr_scratch;
    return true;
}

} // namespace bobcat::viterbi
