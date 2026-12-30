#include <string.h>
/*
 * Bobcat (BOBCAT_SOFT_DECISION_1.0) — Shared per-ISA RS1B SIMD engine (included inside per-ISA namespace)
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#if defined(__clang__)
#define BOBCAT_NO_AUTOVEC_LOOP _Pragma("clang loop vectorize(disable) unroll(disable)")
#define BOBCAT_NO_UNROLL_LOOP  _Pragma("clang loop unroll(disable)")
#elif defined(__GNUC__)
#define BOBCAT_NO_AUTOVEC_LOOP _Pragma("GCC unroll 1")
#define BOBCAT_NO_UNROLL_LOOP  _Pragma("GCC unroll 1")
#else
#define BOBCAT_NO_AUTOVEC_LOOP
#define BOBCAT_NO_UNROLL_LOOP
#endif

static void map_basis_impl(
    const Gf8Tables &gf,
    const uint8_t *src,
    uint8_t *dst,
    size_t len,
    uint32_t rep_id,
    bool to_aes) noexcept {
    size_t i = 0u;
    if constexpr (Backend::kVecBytes > 1u) {
        BOBCAT_NO_UNROLL_LOOP
        for (; i + Backend::kVecBytes <= len; i += Backend::kVecBytes) {
            const typename Backend::Vec v = Backend::loadu(src + i);
            const typename Backend::Vec m = Backend::map_basis_vec(gf, v, rep_id, to_aes);
            Backend::storeu(dst + i, m);
        }
    }
    const uint8_t *lut = to_aes ? gf.to_aes_lut[rep_id] : gf.from_aes_lut[rep_id];
    BOBCAT_NO_AUTOVEC_LOOP
    for (; i < len; ++i) {
        dst[i] = lut[src[i]];
    }
}

static void transpose_rows_to_b64_impl(
    const uint8_t *src,
    size_t tile,
    uint32_t cols,
    uint8_t dst_T[256][64]) noexcept {
    const size_t l_blk = tile & ~size_t{7u};
    const uint32_t j_blk = cols & ~uint32_t{7u};
    for (size_t l0 = 0u; l0 < l_blk; l0 += 8u) {
        for (uint32_t j0 = 0u; j0 < j_blk; j0 += 8u) {
            Backend::transpose8x8(src + l0 * cols + j0, cols, dst_T[j0] + l0, 64u);
        }
    }
    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < l_blk; ++l) {
        const uint8_t *row = src + l * cols;
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t j = j_blk; j < cols; ++j) {
            dst_T[j][l] = row[j];
        }
    }
    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = l_blk; l < tile; ++l) {
        const uint8_t *row = src + l * cols;
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t j = 0u; j < cols; ++j) {
            dst_T[j][l] = row[j];
        }
    }
    if (tile < 64u) {
        const size_t pad = 64u - tile;
        for (uint32_t j = 0u; j < cols; ++j) {
            memset(dst_T[j] + tile, 0, pad);
        }
    }
}

static void transpose_b64_to_rows_impl(
    const uint8_t src_T[256][64],
    size_t tile,
    uint32_t cols,
    uint8_t *dst) noexcept {
    const size_t l_blk = tile & ~size_t{7u};
    const uint32_t j_blk = cols & ~uint32_t{7u};
    for (size_t l0 = 0u; l0 < l_blk; l0 += 8u) {
        for (uint32_t j0 = 0u; j0 < j_blk; j0 += 8u) {
            Backend::transpose8x8(src_T[j0] + l0, 64u, dst + l0 * cols + j0, cols);
        }
    }
    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < l_blk; ++l) {
        uint8_t *row = dst + l * cols;
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t j = j_blk; j < cols; ++j) {
            row[j] = src_T[j][l];
        }
    }
    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = l_blk; l < tile; ++l) {
        uint8_t *row = dst + l * cols;
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t j = 0u; j < cols; ++j) {
            row[j] = src_T[j][l];
        }
    }
}

__attribute__((noinline)) static inline void encode_1cw_sr_scalar(
    const Gf8Tables &gf, const Rs1bPlan &plan, const uint8_t *msg_aes, uint8_t *parity_aes) noexcept {
    const uint32_t k = plan.k;
    const uint32_t r = plan.r;
    if (r == 16u || r == 32u) {
        // 4-step streaming self-reciprocal circular-ring scalar encoder (r=16 & r=32):
        // Correspondence with Jeff Reid
        const uint32_t H = r >> 1u;
        const uint32_t M = r - 1u;
        uint8_t ring[32] = {};
        const uint8_t *gen = plan.gen_aes;
        const uint8_t *tlo0 = gf.mul_lo16[gen[0]], *thi0 = gf.mul_hi16[gen[0]];
        const uint8_t *tlo1 = gf.mul_lo16[gen[1]], *thi1 = gf.mul_hi16[gen[1]];
        const uint8_t *tlo2 = gf.mul_lo16[gen[2]], *thi2 = gf.mul_hi16[gen[2]];
        auto mul_b = [](uint8_t lo, uint8_t hi, const uint8_t *tl, const uint8_t *th) noexcept -> uint8_t {
            return static_cast<uint8_t>(tl[lo] ^ th[hi]);
        };
        uint32_t w = 0u;
        uint32_t j_sr = 0u;
        for (; j_sr + 4u <= k; j_sr += 4u) {
            const uint8_t fb0 = static_cast<uint8_t>(msg_aes[j_sr + 0u] ^ ring[w + 0u]);
            const uint8_t lo0 = fb0 & 0x0Fu, hi0 = fb0 >> 4u;
            const uint8_t m0_0 = mul_b(lo0, hi0, tlo0, thi0);
            const uint8_t fb1 = static_cast<uint8_t>(msg_aes[j_sr + 1u] ^ ring[w + 1u] ^ m0_0);
            const uint8_t lo1 = fb1 & 0x0Fu, hi1 = fb1 >> 4u;
            const uint8_t m0_1 = mul_b(lo0, hi0, tlo1, thi1);
            const uint8_t m1_0 = mul_b(lo1, hi1, tlo0, thi0);
            const uint8_t fb2 = static_cast<uint8_t>(msg_aes[j_sr + 2u] ^ ring[w + 2u] ^ m0_1 ^ m1_0);
            const uint8_t lo2 = fb2 & 0x0Fu, hi2 = fb2 >> 4u;
            const uint8_t m0_2 = mul_b(lo0, hi0, tlo2, thi2);
            const uint8_t m1_1 = mul_b(lo1, hi1, tlo1, thi1);
            const uint8_t m2_0 = mul_b(lo2, hi2, tlo0, thi0);
            const uint8_t fb3 = static_cast<uint8_t>(msg_aes[j_sr + 3u] ^ ring[w + 3u] ^ m0_2 ^ m1_1 ^ m2_0);
            const uint8_t lo3 = fb3 & 0x0Fu, hi3 = fb3 >> 4u;

            const uint8_t m3_0 = mul_b(lo3, hi3, tlo0, thi0);
            ring[w + 3u] = fb3;
            ring[w + 2u] = static_cast<uint8_t>(fb2 ^ m3_0);
            uint8_t L0 = m3_0;
            uint8_t R2 = static_cast<uint8_t>(fb1 ^ m2_0);
            uint8_t R1 = static_cast<uint8_t>(fb0 ^ m1_0);
            uint8_t R0 = m0_0;

            const uint8_t m2_1 = mul_b(lo2, hi2, tlo1, thi1);
            const uint8_t m3_1 = mul_b(lo3, hi3, tlo1, thi1);
            ring[w + 1u] = static_cast<uint8_t>(R2 ^ m3_1);
            uint8_t L1 = static_cast<uint8_t>(L0 ^ m2_1);
            L0 = m3_1;
            R2 = static_cast<uint8_t>(R1 ^ m2_1);
            R1 = static_cast<uint8_t>(R0 ^ m1_1);
            R0 = m0_1;

            const uint8_t m1_2 = mul_b(lo1, hi1, tlo2, thi2);
            const uint8_t m2_2 = mul_b(lo2, hi2, tlo2, thi2);
            const uint8_t m3_2 = mul_b(lo3, hi3, tlo2, thi2);
            ring[w + 0u] = static_cast<uint8_t>(R2 ^ m3_2);
            uint8_t L2 = static_cast<uint8_t>(L1 ^ m1_2);
            L1 = static_cast<uint8_t>(L0 ^ m2_2);
            L0 = m3_2;
            R2 = static_cast<uint8_t>(R1 ^ m2_2);
            R1 = static_cast<uint8_t>(R0 ^ m1_2);
            R0 = m0_2;

            w = (w + 4u) & M;
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t i = 3u; i < H - 1u; ++i) {
                const uint8_t c = gen[i];
                const uint8_t *tl = gf.mul_lo16[c], *th = gf.mul_hi16[c];
                const uint8_t m0 = mul_b(lo0, hi0, tl, th);
                const uint8_t m1 = mul_b(lo1, hi1, tl, th);
                const uint8_t m2 = mul_b(lo2, hi2, tl, th);
                const uint8_t m3 = mul_b(lo3, hi3, tl, th);
                ring[(w + (i - 3u)) & M] ^= static_cast<uint8_t>(L2 ^ m0);
                L2 = static_cast<uint8_t>(L1 ^ m1);
                L1 = static_cast<uint8_t>(L0 ^ m2);
                L0 = m3;
                ring[(w + (r - 2u) - i) & M] ^= static_cast<uint8_t>(R2 ^ m3);
                R2 = static_cast<uint8_t>(R1 ^ m2);
                R1 = static_cast<uint8_t>(R0 ^ m1);
                R0 = m0;
            }
            {
                const uint8_t c = gen[H - 1u];
                const uint8_t *tl = gf.mul_lo16[c], *th = gf.mul_hi16[c];
                const uint8_t m0 = mul_b(lo0, hi0, tl, th);
                const uint8_t m1 = mul_b(lo1, hi1, tl, th);
                const uint8_t m2 = mul_b(lo2, hi2, tl, th);
                const uint8_t m3 = mul_b(lo3, hi3, tl, th);
                ring[(w + H - 4u) & M] ^= static_cast<uint8_t>(L2 ^ m0);
                ring[(w + H - 3u) & M] ^= static_cast<uint8_t>(L1 ^ m1 ^ R0);
                ring[(w + H - 2u) & M] ^= static_cast<uint8_t>(L0 ^ m2 ^ R1);
                ring[(w + H - 1u) & M] ^= static_cast<uint8_t>(R2 ^ m3);
            }
        }
        for (; j_sr < k; ++j_sr) {
            const uint8_t fb = static_cast<uint8_t>(msg_aes[j_sr] ^ ring[w]);
            ring[w] = fb;
            const uint8_t lo = fb & 0x0Fu, hi = fb >> 4u;
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t i = 0u; i < H - 1u; ++i) {
                const uint8_t c = gen[i];
                const uint8_t m = mul_b(lo, hi, gf.mul_lo16[c], gf.mul_hi16[c]);
                ring[(w + 1u + i) & M] ^= m;
                ring[(w + M - i) & M] ^= m;
            }
            const uint8_t c = gen[H - 1u];
            ring[(w + H) & M] ^= mul_b(lo, hi, gf.mul_lo16[c], gf.mul_hi16[c]);
            w = (w + 1u) & M;
        }
        for (uint32_t i = 0u; i < r; ++i) {
            parity_aes[i] = ring[(w + i) & M];
        }
        return;
    }
    const uint32_t half_pairs = (r - 1u) >> 1u;
    const bool has_center = ((r & 1u) == 0u);
    BOBCAT_NO_AUTOVEC_LOOP
    for (uint32_t j_sr = 0u; j_sr < k; ++j_sr) {
        const uint8_t fb = static_cast<uint8_t>(msg_aes[j_sr] ^ parity_aes[0]);
        const uint8_t *tlo = gf.mul_lo16[fb];
        const uint8_t *thi = gf.mul_hi16[fb];
        uint8_t q = fb;
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t i = 0u; i < half_pairs; ++i) {
            const uint8_t gc = plan.gen_aes[i];
            const uint8_t m = static_cast<uint8_t>(tlo[gc & 0x0Fu] ^ thi[gc >> 4u]);
            const uint32_t right = (r - 1u) - i;
            const uint8_t qn = static_cast<uint8_t>(parity_aes[right] ^ m);
            parity_aes[i] = static_cast<uint8_t>(parity_aes[i + 1u] ^ m);
            parity_aes[right] = q;
            q = qn;
        }
        if (has_center) {
            const uint8_t gc = plan.gen_aes[half_pairs];
            const uint8_t mc = static_cast<uint8_t>(tlo[gc & 0x0Fu] ^ thi[gc >> 4u]);
            parity_aes[half_pairs] = static_cast<uint8_t>(parity_aes[half_pairs + 1u] ^ mc);
            parity_aes[half_pairs + 1u] = q;
        } else {
            parity_aes[half_pairs] = q;
        }
    }
}

static void encode_1cw_aes_impl(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    const uint8_t *msg_aes,
    uint8_t *parity_aes) noexcept {
    const uint32_t k = plan.k;
    const uint32_t r = plan.r;
    if (r <= 32u && Backend::has_r32_fast) {
        Backend::encode_r32_fast(gf, plan, msg_aes, parity_aes);
        return;
    }
    if (r > 32u && r <= 128u && Backend::has_r128_fast) {
        Backend::encode_r128_fast(gf, plan, msg_aes, parity_aes);
        return;
    }

    // Zero-stack-vector in-place encoder on caller parity_aes[0..r-1]
    memset(parity_aes, 0, r);
    if constexpr (Backend::kVecBytes == 1u) {
        if (plan.is_self_reciprocal != 0u && r >= 4u) {
            encode_1cw_sr_scalar(gf, plan, msg_aes, parity_aes);
            return;
        }
    }
    uint32_t j = 0u;
    if constexpr (Backend::kVecBytes > 1u) {
        if (r >= 4u) {
            for (; j + 4u <= k; j += 4u) {
                const uint8_t u0 = static_cast<uint8_t>(msg_aes[j] ^ parity_aes[0]);
                const uint8_t u1 = static_cast<uint8_t>(msg_aes[j + 1u] ^ parity_aes[1]);
                const uint8_t u2 = static_cast<uint8_t>(msg_aes[j + 2u] ^ parity_aes[2]);
                const uint8_t u3 = static_cast<uint8_t>(msg_aes[j + 3u] ^ parity_aes[3]);
                uint32_t s = 0u;
                BOBCAT_NO_UNROLL_LOOP
                for (; s + Backend::kVecBytes + 4u <= r; s += static_cast<uint32_t>(Backend::kVecBytes)) {
                    const typename Backend::Vec p_sh = Backend::loadu(parity_aes + s + 4u);
                    const typename Backend::Vec t01 = Backend::bit_xor(
                        Backend::mul_const(gf, Backend::loadu(plan.gen_step4_aes[0] + s), u0),
                        Backend::mul_const(gf, Backend::loadu(plan.gen_step4_aes[1] + s), u1));
                    const typename Backend::Vec t23 = Backend::bit_xor(
                        Backend::mul_const(gf, Backend::loadu(plan.gen_step4_aes[2] + s), u2),
                        Backend::mul_const(gf, Backend::loadu(plan.gen_step4_aes[3] + s), u3));
                    Backend::storeu(parity_aes + s, Backend::bit_xor(p_sh, Backend::bit_xor(t01, t23)));
                }
                BOBCAT_NO_AUTOVEC_LOOP
                for (; s < r; ++s) {
                    const uint8_t p_next = (s + 4u < r) ? parity_aes[s + 4u] : 0u;
                    parity_aes[s] = static_cast<uint8_t>(
                        p_next ^
                        aes_mul_scalar(gf, u0, plan.gen_step4_aes[0][s]) ^
                        aes_mul_scalar(gf, u1, plan.gen_step4_aes[1][s]) ^
                        aes_mul_scalar(gf, u2, plan.gen_step4_aes[2][s]) ^
                        aes_mul_scalar(gf, u3, plan.gen_step4_aes[3][s]));
                }
            }
        }
    }
    BOBCAT_NO_AUTOVEC_LOOP
    for (; j < k; ++j) {
        const uint8_t fb = static_cast<uint8_t>(msg_aes[j] ^ parity_aes[0]);
        uint32_t s = 0u;
        if constexpr (Backend::kVecBytes > 1u) {
            BOBCAT_NO_UNROLL_LOOP
            for (; s + Backend::kVecBytes < r; s += static_cast<uint32_t>(Backend::kVecBytes)) {
                const typename Backend::Vec p_sh = Backend::loadu(parity_aes + s + 1u);
                const typename Backend::Vec prod = Backend::mul_const(gf, Backend::loadu(plan.gen_aes + s), fb);
                Backend::storeu(parity_aes + s, Backend::bit_xor(p_sh, prod));
            }
        }
        BOBCAT_NO_AUTOVEC_LOOP
        for (; s + 1u < r; ++s) {
            parity_aes[s] = static_cast<uint8_t>(parity_aes[s + 1u] ^ aes_mul_scalar(gf, fb, plan.gen_aes[s]));
        }
        parity_aes[r - 1u] = aes_mul_scalar(gf, fb, plan.gen_aes[r - 1u]);
    }
}

static void syndromes_1cw_aes_impl(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    const uint8_t *word_aes,
    uint8_t *out_syn_aes) noexcept {
    const uint32_t n = plan.n;
    const uint32_t r = plan.r;
    if (r <= 32u && Backend::has_r32_fast) {
        Backend::syndromes_r32_fast(gf, plan, word_aes, out_syn_aes);
        return;
    }

    if constexpr (Backend::kVecBytes > 1u) {
        uint32_t s = 0u;
        BOBCAT_NO_UNROLL_LOOP
        for (; s + Backend::kVecBytes <= r; s += static_cast<uint32_t>(Backend::kVecBytes)) {
            const typename Backend::Vec r1 = Backend::loadu(plan.roots1_aes + s);
            const typename Backend::Vec r2 = Backend::loadu(plan.roots2_aes + s);
            const typename Backend::Vec r3 = Backend::loadu(plan.roots3_aes + s);
            const typename Backend::Vec r4 = Backend::loadu(plan.roots4_aes + s);
#if defined(BOBCAT_RS1B_HAS_TOWER16)
            const auto r4_prep = Backend::prep_mul_var(r4);
#endif
            typename Backend::Vec acc = Backend::set1(word_aes[0]);
            uint32_t j = 1u;
            BOBCAT_NO_UNROLL_LOOP
            for (; j + 4u <= n; j += 4u) {
#if defined(BOBCAT_RS1B_HAS_TOWER16)
                const typename Backend::Vec t0 = Backend::mul_var_prepped(acc, r4_prep);
#else
                const typename Backend::Vec t0 = Backend::mul_var(gf, acc, r4);
#endif
                const typename Backend::Vec t1 = Backend::mul_const(gf, r3, word_aes[j]);
                const typename Backend::Vec t2 = Backend::mul_const(gf, r2, word_aes[j + 1u]);
                const typename Backend::Vec t3 = Backend::mul_const(gf, r1, word_aes[j + 2u]);
                const typename Backend::Vec t4 = Backend::set1(word_aes[j + 3u]);
                acc = Backend::bit_xor(
                    Backend::bit_xor(t0, t1),
                    Backend::bit_xor(Backend::bit_xor(t2, t3), t4));
            }
            BOBCAT_NO_UNROLL_LOOP
            for (; j < n; ++j) {
                acc = Backend::bit_xor(Backend::mul_var(gf, acc, r1), Backend::set1(word_aes[j]));
            }
            Backend::storeu(out_syn_aes + s, acc);
        }
        if (s < r) {
            // Note: r > 32 here! On AVX-512 use masked store_prefix; on <= 32B tiers overlap tail at r - kVecBytes >= 1!
            const uint32_t tail_s = Backend::has_masked_store ? s : (r - static_cast<uint32_t>(Backend::kVecBytes));
            const typename Backend::Vec r1 = Backend::loadu(plan.roots1_aes + tail_s);
            const typename Backend::Vec r2 = Backend::loadu(plan.roots2_aes + tail_s);
            const typename Backend::Vec r3 = Backend::loadu(plan.roots3_aes + tail_s);
            const typename Backend::Vec r4 = Backend::loadu(plan.roots4_aes + tail_s);
#if defined(BOBCAT_RS1B_HAS_TOWER16)
            const auto r4_prep = Backend::prep_mul_var(r4);
#endif
            typename Backend::Vec acc = Backend::set1(word_aes[0]);
            uint32_t j = 1u;
            BOBCAT_NO_UNROLL_LOOP
            for (; j + 4u <= n; j += 4u) {
#if defined(BOBCAT_RS1B_HAS_TOWER16)
                const typename Backend::Vec t0 = Backend::mul_var_prepped(acc, r4_prep);
#else
                const typename Backend::Vec t0 = Backend::mul_var(gf, acc, r4);
#endif
                const typename Backend::Vec t1 = Backend::mul_const(gf, r3, word_aes[j]);
                const typename Backend::Vec t2 = Backend::mul_const(gf, r2, word_aes[j + 1u]);
                const typename Backend::Vec t3 = Backend::mul_const(gf, r1, word_aes[j + 2u]);
                const typename Backend::Vec t4 = Backend::set1(word_aes[j + 3u]);
                acc = Backend::bit_xor(
                    Backend::bit_xor(t0, t1),
                    Backend::bit_xor(Backend::bit_xor(t2, t3), t4));
            }
            BOBCAT_NO_UNROLL_LOOP
            for (; j < n; ++j) {
                acc = Backend::bit_xor(Backend::mul_var(gf, acc, r1), Backend::set1(word_aes[j]));
            }
            if constexpr (Backend::has_masked_store) {
                Backend::store_prefix(out_syn_aes + tail_s, acc, r - tail_s);
            } else {
                Backend::storeu(out_syn_aes + tail_s, acc);
            }
        }
    } else {
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t s = 0u; s < r; ++s) {
            const uint8_t root = plan.roots1_aes[s];
            uint8_t acc = word_aes[0];
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t j = 1u; j < n; ++j) {
                acc = static_cast<uint8_t>(aes_mul_scalar(gf, acc, root) ^ word_aes[j]);
            }
            out_syn_aes[s] = acc;
        }
    }
}

[[gnu::noinline]] static uint32_t ribm_general_workspace(
    const Gf8Tables &gf,
    uint32_t r,
    uint32_t e,
    const uint8_t *s_gamma,
    Rs1bSingleScratch *sc) noexcept {
    uint8_t *v_om = sc->omega;
    uint8_t *w_om = sc->check_syn;
    uint8_t *v_loc = sc->c_loc;
    uint8_t *w_loc = sc->b_loc;
    uint8_t *v_tmp = sc->ev_chunk;

    memset(v_om, 0, 256u);
    memset(w_om, 0, 256u);
    memset(v_loc, 0, 256u);
    memset(w_loc, 0, 256u);

    memcpy(v_om, s_gamma, r);
    if (r > 1u) {
        memcpy(w_om + 1u, s_gamma, r - 1u);
    }
    v_loc[0] = 1u;
    w_loc[1] = 1u;

    const uint32_t max_l = (r - e) >> 1u;
    const uint32_t loc_cap = max_l + 2u;
    uint8_t b = 1u;
    uint32_t L = 0u;

    for (uint32_t i = 0u; i < r - e; ++i) {
        const uint8_t d = v_om[e + i];
        const bool swap = (d != 0u) && (2u * L <= i);

        if constexpr (Backend::kVecBytes > 1u) {
            uint8_t b_om = b;
            uint8_t d_om = d;
            __asm__ volatile("" : "+r"(b_om), "+r"(d_om));
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t off = 0u; off < r; off += static_cast<uint32_t>(Backend::kVecBytes)) {
                const typename Backend::Vec vo = Backend::loadu(v_om + off);
                const typename Backend::Vec wo = Backend::loadu(w_om + off);
                const typename Backend::Vec vn = Backend::bit_xor(
                    Backend::mul_const(gf, vo, b_om),
                    Backend::mul_const(gf, wo, d_om));
                Backend::storeu(v_tmp + off, vn);
            }
            const uint8_t *src_w_om = swap ? v_om : w_om;
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t k = r; k > 1u; --k) {
                w_om[k - 1u] = src_w_om[k - 2u];
                __asm__ volatile("" ::: "memory");
            }
            w_om[0] = 0u;
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t off = 0u; off < r; off += static_cast<uint32_t>(Backend::kVecBytes)) {
                Backend::storeu(v_om + off, Backend::loadu(v_tmp + off));
            }
        } else {
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t k = r; k > 0u; --k) {
                const uint32_t idx = k - 1u;
                const uint8_t vo = v_om[idx];
                const uint8_t wo = w_om[idx];
                const uint8_t v_new = static_cast<uint8_t>(
                    aes_mul_scalar(gf, b, vo) ^ aes_mul_scalar(gf, d, wo));
                const uint8_t wb_prev = (idx > 0u) ? (swap ? v_om[idx - 1u] : w_om[idx - 1u]) : 0u;
                v_om[idx] = v_new;
                w_om[idx] = wb_prev;
            }
        }

        const uint32_t loc_len = ((i + 3u) < loc_cap) ? (i + 3u) : loc_cap;
        if constexpr (Backend::kVecBytes > 1u) {
            uint8_t b_lc = b;
            uint8_t d_lc = d;
            __asm__ volatile("" : "+r"(b_lc), "+r"(d_lc));
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t off = 0u; off < loc_len; off += static_cast<uint32_t>(Backend::kVecBytes)) {
                const typename Backend::Vec vl = Backend::loadu(v_loc + off);
                const typename Backend::Vec wl = Backend::loadu(w_loc + off);
                const typename Backend::Vec vn = Backend::bit_xor(
                    Backend::mul_const(gf, vl, b_lc),
                    Backend::mul_const(gf, wl, d_lc));
                Backend::storeu(v_tmp + off, vn);
            }
            const uint8_t *src_w_lc = swap ? v_loc : w_loc;
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t k = loc_len; k > 1u; --k) {
                w_loc[k - 1u] = src_w_lc[k - 2u];
                __asm__ volatile("" ::: "memory");
            }
            w_loc[0] = 0u;
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t off = 0u; off < loc_len; off += static_cast<uint32_t>(Backend::kVecBytes)) {
                Backend::storeu(v_loc + off, Backend::loadu(v_tmp + off));
            }
        } else {
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t k = loc_len; k > 0u; --k) {
                const uint32_t idx = k - 1u;
                const uint8_t vl = v_loc[idx];
                const uint8_t wl = w_loc[idx];
                const uint8_t v_new = static_cast<uint8_t>(
                    aes_mul_scalar(gf, b, vl) ^ aes_mul_scalar(gf, d, wl));
                const uint8_t wb_prev = (idx > 0u) ? (swap ? v_loc[idx - 1u] : w_loc[idx - 1u]) : 0u;
                v_loc[idx] = v_new;
                w_loc[idx] = wb_prev;
            }
        }

        if (swap) {
            L = i + 1u - L;
            b = d;
        }
    }
    return L;
}

static bool decode_1cw_aes_impl(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    const uint8_t *rx_aes,
    const uint8_t *erase_mask00ff,
    uint8_t *corr_aes,
    Rs1bSingleScratch *sc,
    uint32_t *out_erasure_count,
    uint32_t *out_changed_outside_e,
    uint32_t *out_total_changed) noexcept {
    const uint32_t n = plan.n;
    const uint32_t k = plan.k;
    const uint32_t r = plan.r;

    *out_erasure_count = 0u;
    *out_changed_outside_e = 0u;
    *out_total_changed = 0u;
    uint32_t e = 0u;
    bool excess_erasures = false;
    if (erase_mask00ff != nullptr) {
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t j = 0u; j < n; ++j) {
            if (erase_mask00ff[j] != 0u) {
                if (e < r) {
                    sc->erased_pos[e] = static_cast<uint16_t>(j);
                } else {
                    excess_erasures = true;
                }
                ++e;
            }
        }
    }
    *out_erasure_count = e;
    if (excess_erasures) {
        return false;
    }

    syndromes_1cw_aes_impl(gf, plan, rx_aes, sc->syn);

    bool syn_nz = false;
    BOBCAT_NO_AUTOVEC_LOOP
    for (uint32_t i = 0u; i < r; ++i) {
        if (sc->syn[i] != 0u) {
            syn_nz = true;
            break;
        }
    }
    if (!syn_nz) {
        memcpy(corr_aes, rx_aes, n);
        *out_erasure_count = e;
        *out_changed_outside_e = 0u;
        *out_total_changed = 0u;
        return true;
    }

    memset(sc->gamma, 0, r + 2u);
    sc->gamma[0] = 1u;
    memcpy(sc->s_gamma, sc->syn, r);

    for (uint32_t u = 0u; u < e; ++u) {
        const uint8_t xj = plan.xj_aes[sc->erased_pos[u]];
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t idx = u + 1u; idx >= 1u; --idx) {
            sc->gamma[idx] ^= aes_mul_scalar(gf, sc->gamma[idx - 1u], xj);
        }
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t idx = r - 1u; idx >= 1u; --idx) {
            sc->s_gamma[idx] ^= aes_mul_scalar(gf, sc->s_gamma[idx - 1u], xj);
        }
    }

    uint32_t L = 0u;
    const uint8_t *c_ptr = nullptr;
    const uint8_t *om_ptr = nullptr;

    if (r <= 32u && Backend::has_r32_fast) {
        L = Backend::ribm_r32_fast(gf, r, e, sc->s_gamma, sc);
        if (2u * L + e > r) {
            return false;
        }
        c_ptr = sc->v_ribm + 32u;
        om_ptr = sc->v_ribm;
    } else if (r <= 128u && Backend::has_ribm_r128_fast) {
        L = Backend::ribm_r128_fast(gf, r, e, sc->s_gamma, sc);
        if (2u * L + e > r) {
            return false;
        }
        c_ptr = sc->c_loc;
        om_ptr = sc->omega;
    } else {
        L = ribm_general_workspace(gf, r, e, sc->s_gamma, sc);
        if (2u * L + e > r) {
            return false;
        }
        c_ptr = sc->c_loc;
        om_ptr = sc->omega;
    }

    if (c_ptr[0] == 0u) {
        return false;
    }

    const uint32_t deg_lam = L + e;
    if (deg_lam == 0u) {
        return false;
    }
    // Key-equation degree invariant: deg(Omega) < deg(Lambda) = L + e
    BOBCAT_NO_AUTOVEC_LOOP
    for (uint32_t u = deg_lam; u < r; ++u) {
        if (om_ptr[u] != 0u) {
            return false;
        }
    }
    const uint32_t om_top = deg_lam - 1u;

    memset(sc->lambda, 0, deg_lam + 2u);
    if (e == 0u) {
        memcpy(sc->lambda, c_ptr, L + 1u);
    } else {
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t u = 0u; u <= e; ++u) {
            const uint8_t gu = sc->gamma[u];
            if (gu == 0u) {
                continue;
            }
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t v = 0u; v <= L; ++v) {
                sc->lambda[u + v] ^= aes_mul_scalar(gf, gu, c_ptr[v]);
            }
        }
    }

    const uint32_t num_ev = (deg_lam >> 1u) + 1u;
    const uint32_t num_od = (deg_lam + 1u) >> 1u;
    if (num_od == 0u) {
        return false;
    }
    BOBCAT_NO_AUTOVEC_LOOP
    for (uint32_t u = 0u; u < num_ev; ++u) {
        sc->lam_ev[u] = sc->lambda[2u * u];
    }
    BOBCAT_NO_AUTOVEC_LOOP
    for (uint32_t u = 0u; u < num_od; ++u) {
        sc->lam_od[u] = sc->lambda[2u * u + 1u];
    }

    memcpy(corr_aes, rx_aes, n);
    uint32_t roots_found = 0u;
    uint32_t er_roots_found = 0u;
    uint32_t changed_outside_e = 0u;
    uint32_t total_changed = 0u;

    uint32_t pos = 0u;
    if constexpr (Backend::kVecBytes > 1u) {
#if defined(BOBCAT_RS1B_HAS_TOWER16)
        constexpr uint32_t kW = static_cast<uint32_t>(Backend::kVecBytes);
        const uint32_t max_u = (num_ev > num_od) ? (num_ev - 1u) : (num_od - 1u);
        if (max_u >= 1u) {
            const typename Backend::Vec ev_init = Backend::set1(sc->lam_ev[0]);
            const typename Backend::Vec od_init = Backend::set1(sc->lam_od[0]);
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t p = 0u; p < n; p += kW) {
                Backend::storeu(sc->ev_chunk + p, ev_init);
                Backend::storeu(sc->od_chunk + p, od_init);
            }
            const typename Backend::Vec xinv2_0 = Backend::loadu(plan.xj_inv2_aes);
            const auto xinv2_0_prep = Backend::prep_mul_var(xinv2_0);
            typename Backend::Vec p0 = xinv2_0;
            const uint8_t step_w2 = (n > kW)
                ? aes_div_scalar(gf, plan.xj_inv2_aes[kW], plan.xj_inv2_aes[0])
                : 1u;
            uint8_t gamma_u = 1u;
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t u = 1u; u <= max_u; ++u) {
                if (u > 1u) {
                    p0 = Backend::mul_var_prepped(p0, xinv2_0_prep);
                }
                gamma_u = aes_mul_scalar(gf, gamma_u, step_w2);
                const uint8_t cev = (u < num_ev) ? sc->lam_ev[u] : 0u;
                const uint8_t cod = (u < num_od) ? sc->lam_od[u] : 0u;
                if (cev == 0u && cod == 0u) {
                    continue;
                }
                typename Backend::Vec pv = p0;
                BOBCAT_NO_UNROLL_LOOP
                for (uint32_t pc = 0u; pc < n; pc += kW) {
                    if (pc > 0u) {
                        pv = Backend::mul_const(gf, pv, gamma_u);
                    }
                    if (cev != 0u) {
                        Backend::storeu(sc->ev_chunk + pc,
                            Backend::bit_xor(Backend::loadu(sc->ev_chunk + pc),
                                             Backend::mul_const(gf, pv, cev)));
                    }
                    if (cod != 0u) {
                        Backend::storeu(sc->od_chunk + pc,
                            Backend::bit_xor(Backend::loadu(sc->od_chunk + pc),
                                             Backend::mul_const(gf, pv, cod)));
                    }
                }
            }
        }
#endif
        BOBCAT_NO_UNROLL_LOOP
        for (; pos < n; pos += static_cast<uint32_t>(Backend::kVecBytes)) {
            const typename Backend::Vec xinv = Backend::loadu(plan.xj_inv_aes + pos);
#if defined(BOBCAT_RS1B_HAS_TOWER16)
            typename Backend::Vec ev;
            typename Backend::Vec od;
            if (max_u == 0u) {
                ev = Backend::set1(sc->lam_ev[0]);
                od = Backend::mul_const(gf, xinv, sc->lam_od[0]);
            } else {
                ev = Backend::loadu(sc->ev_chunk + pos);
                od = Backend::mul_var(gf, Backend::loadu(sc->od_chunk + pos), xinv);
            }
#else
            const typename Backend::Vec xinv2 = Backend::loadu(plan.xj_inv2_aes + pos);

            typename Backend::Vec ev = Backend::set1(sc->lam_ev[num_ev - 1u]);
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t u = num_ev - 1u; u > 0u; --u) {
                ev = Backend::bit_xor(Backend::mul_var(gf, ev, xinv2), Backend::set1(sc->lam_ev[u - 1u]));
            }

            typename Backend::Vec od = Backend::set1(sc->lam_od[num_od - 1u]);
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t u = num_od - 1u; u > 0u; --u) {
                od = Backend::bit_xor(Backend::mul_var(gf, od, xinv2), Backend::set1(sc->lam_od[u - 1u]));
            }
            od = Backend::mul_var(gf, od, xinv);
#endif

            const typename Backend::Vec root_m = Backend::cmpeq_mask(ev, od);
            if (!Backend::any_nonzero(root_m)) {
                continue;
            }

#if defined(BOBCAT_RS1B_HAS_TOWER16)
            const auto xinv_prep = Backend::prep_mul_var(xinv);
            typename Backend::Vec om = Backend::set1(om_ptr[om_top]);
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t u = om_top; u > 0u; --u) {
                om = Backend::bit_xor(Backend::mul_var_prepped(om, xinv_prep), Backend::set1(om_ptr[u - 1u]));
            }
#else
            typename Backend::Vec om = Backend::set1(om_ptr[om_top]);
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t u = om_top; u > 0u; --u) {
                om = Backend::bit_xor(Backend::mul_var(gf, om, xinv), Backend::set1(om_ptr[u - 1u]));
            }
#endif

            const typename Backend::Vec pref = Backend::loadu(plan.forney_pref_aes + pos);
            const typename Backend::Vec inv_od = Backend::inv_aes(gf, od);
            const typename Backend::Vec delta = Backend::bit_and(
                root_m, Backend::mul_var(gf, Backend::mul_var(gf, pref, om), inv_od));

            Backend::storeu(sc->om_chunk, root_m);
            Backend::storeu(sc->om_chunk + 64u, od);
            Backend::storeu(sc->delta_chunk, delta);

            const uint32_t lim = (pos + Backend::kVecBytes <= n)
                ? static_cast<uint32_t>(Backend::kVecBytes)
                : (n - pos);
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t lane = 0u; lane < lim; ++lane) {
                if (sc->om_chunk[lane] == 0u) {
                    continue;
                }
                if (sc->om_chunk[64u + lane] == 0u) {
                    return false;
                }
                ++roots_found;
                const uint32_t j = pos + lane;
                const bool is_er = (erase_mask00ff != nullptr) && (erase_mask00ff[j] != 0u);
                const uint8_t dj = sc->delta_chunk[lane];
                if (is_er) {
                    ++er_roots_found;
                } else {
                    if (dj == 0u) {
                        return false;
                    }
                    ++changed_outside_e;
                }
                if (dj != 0u) {
                    ++total_changed;
                }
                corr_aes[j] ^= dj;
            }
        }
    } else {
        BOBCAT_NO_AUTOVEC_LOOP
        for (uint32_t j = 0u; j < n; ++j) {
            const uint8_t xi = plan.xj_inv_aes[j];
            const uint8_t xi2 = plan.xj_inv2_aes[j];
            uint8_t ev = sc->lam_ev[num_ev - 1u];
            for (uint32_t u = num_ev - 1u; u > 0u; --u) {
                ev = static_cast<uint8_t>(aes_mul_scalar(gf, ev, xi2) ^ sc->lam_ev[u - 1u]);
            }
            uint8_t od = sc->lam_od[num_od - 1u];
            for (uint32_t u = num_od - 1u; u > 0u; --u) {
                od = static_cast<uint8_t>(aes_mul_scalar(gf, od, xi2) ^ sc->lam_od[u - 1u]);
            }
            od = aes_mul_scalar(gf, od, xi);
            if (ev != od) {
                continue;
            }
            if (od == 0u) {
                return false;
            }
            ++roots_found;
            uint8_t om = om_ptr[om_top];
            for (uint32_t u = om_top; u > 0u; --u) {
                om = static_cast<uint8_t>(aes_mul_scalar(gf, om, xi) ^ om_ptr[u - 1u]);
            }
            const uint8_t dj = aes_mul_scalar(
                gf, plan.forney_pref_aes[j], aes_div_scalar(gf, om, od));
            const bool is_er = (erase_mask00ff != nullptr) && (erase_mask00ff[j] != 0u);
            if (is_er) {
                ++er_roots_found;
            } else {
                if (dj == 0u) {
                    return false;
                }
                ++changed_outside_e;
            }
            if (dj != 0u) {
                ++total_changed;
            }
            corr_aes[j] ^= dj;
        }
    }

    if (roots_found != deg_lam || er_roots_found != e || (2u * changed_outside_e + e > r)) {
        return false;
    }

    encode_1cw_aes_impl(gf, plan, corr_aes, sc->regen_par_aes);
    if (memcmp(sc->regen_par_aes, corr_aes + k, r) != 0) {
        return false;
    }

    *out_erasure_count = e;
    *out_changed_outside_e = changed_outside_e;
    *out_total_changed = total_changed;
    return true;
}

__attribute__((noinline)) static inline void encode_batch64_sr4_scalar(
    const Gf8Tables &gf, const Rs1bPlan &plan, size_t lanes, Rs1bBatch64Scratch *sc) noexcept {
    // 4-step streaming self-reciprocal circular-ring scalar batch encoder (r=16 & r=32):
    // Correspondence with Jeff Reid
    const uint32_t k = plan.k;
    const uint32_t r = plan.r;
    const uint32_t H = r >> 1u;
    const uint32_t M = r - 1u;
    uint8_t (*ring)[64] = sc->par_T + 32u;
    memset(ring, 0, static_cast<size_t>(r) * 64u);
    const uint8_t *gen = plan.gen_aes;
    const uint8_t *tlo0 = gf.mul_lo16[gen[0]], *thi0 = gf.mul_hi16[gen[0]];
    const uint8_t *tlo1 = gf.mul_lo16[gen[1]], *thi1 = gf.mul_hi16[gen[1]];
    const uint8_t *tlo2 = gf.mul_lo16[gen[2]], *thi2 = gf.mul_hi16[gen[2]];
    auto mul_b = [](uint8_t lo, uint8_t hi, const uint8_t *tl, const uint8_t *th) noexcept -> uint8_t {
        return static_cast<uint8_t>(tl[lo] ^ th[hi]);
    };
    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < lanes; ++l) {
        uint32_t w = 0u;
        uint32_t j = 0u;
        for (; j + 4u <= k; j += 4u) {
            const uint8_t fb0 = static_cast<uint8_t>(sc->rx_T[j + 0u][l] ^ ring[w + 0u][l]);
            const uint8_t lo0 = fb0 & 0x0Fu, hi0 = fb0 >> 4u;
            const uint8_t m0_0 = mul_b(lo0, hi0, tlo0, thi0);
            const uint8_t fb1 = static_cast<uint8_t>(sc->rx_T[j + 1u][l] ^ ring[w + 1u][l] ^ m0_0);
            const uint8_t lo1 = fb1 & 0x0Fu, hi1 = fb1 >> 4u;
            const uint8_t m0_1 = mul_b(lo0, hi0, tlo1, thi1);
            const uint8_t m1_0 = mul_b(lo1, hi1, tlo0, thi0);
            const uint8_t fb2 = static_cast<uint8_t>(sc->rx_T[j + 2u][l] ^ ring[w + 2u][l] ^ m0_1 ^ m1_0);
            const uint8_t lo2 = fb2 & 0x0Fu, hi2 = fb2 >> 4u;
            const uint8_t m0_2 = mul_b(lo0, hi0, tlo2, thi2);
            const uint8_t m1_1 = mul_b(lo1, hi1, tlo1, thi1);
            const uint8_t m2_0 = mul_b(lo2, hi2, tlo0, thi0);
            const uint8_t fb3 = static_cast<uint8_t>(sc->rx_T[j + 3u][l] ^ ring[w + 3u][l] ^ m0_2 ^ m1_1 ^ m2_0);
            const uint8_t lo3 = fb3 & 0x0Fu, hi3 = fb3 >> 4u;

            const uint8_t m3_0 = mul_b(lo3, hi3, tlo0, thi0);
            ring[w + 3u][l] = fb3;
            ring[w + 2u][l] = static_cast<uint8_t>(fb2 ^ m3_0);
            uint8_t L0 = m3_0;
            uint8_t R2 = static_cast<uint8_t>(fb1 ^ m2_0);
            uint8_t R1 = static_cast<uint8_t>(fb0 ^ m1_0);
            uint8_t R0 = m0_0;

            const uint8_t m2_1 = mul_b(lo2, hi2, tlo1, thi1);
            const uint8_t m3_1 = mul_b(lo3, hi3, tlo1, thi1);
            ring[w + 1u][l] = static_cast<uint8_t>(R2 ^ m3_1);
            uint8_t L1 = static_cast<uint8_t>(L0 ^ m2_1);
            L0 = m3_1;
            R2 = static_cast<uint8_t>(R1 ^ m2_1);
            R1 = static_cast<uint8_t>(R0 ^ m1_1);
            R0 = m0_1;

            const uint8_t m1_2 = mul_b(lo1, hi1, tlo2, thi2);
            const uint8_t m2_2 = mul_b(lo2, hi2, tlo2, thi2);
            const uint8_t m3_2 = mul_b(lo3, hi3, tlo2, thi2);
            ring[w + 0u][l] = static_cast<uint8_t>(R2 ^ m3_2);
            uint8_t L2 = static_cast<uint8_t>(L1 ^ m1_2);
            L1 = static_cast<uint8_t>(L0 ^ m2_2);
            L0 = m3_2;
            R2 = static_cast<uint8_t>(R1 ^ m2_2);
            R1 = static_cast<uint8_t>(R0 ^ m1_2);
            R0 = m0_2;

            w = (w + 4u) & M;
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t i = 3u; i < H - 1u; ++i) {
                const uint8_t c = gen[i];
                const uint8_t *tl = gf.mul_lo16[c], *th = gf.mul_hi16[c];
                const uint8_t m0 = mul_b(lo0, hi0, tl, th);
                const uint8_t m1 = mul_b(lo1, hi1, tl, th);
                const uint8_t m2 = mul_b(lo2, hi2, tl, th);
                const uint8_t m3 = mul_b(lo3, hi3, tl, th);
                const uint32_t il = (w + (i - 3u)) & M;
                ring[il][l] ^= static_cast<uint8_t>(L2 ^ m0);
                L2 = static_cast<uint8_t>(L1 ^ m1);
                L1 = static_cast<uint8_t>(L0 ^ m2);
                L0 = m3;
                const uint32_t ir = (w + (r - 2u) - i) & M;
                ring[ir][l] ^= static_cast<uint8_t>(R2 ^ m3);
                R2 = static_cast<uint8_t>(R1 ^ m2);
                R1 = static_cast<uint8_t>(R0 ^ m1);
                R0 = m0;
            }
            {
                const uint8_t c = gen[H - 1u];
                const uint8_t *tl = gf.mul_lo16[c], *th = gf.mul_hi16[c];
                const uint8_t m0 = mul_b(lo0, hi0, tl, th);
                const uint8_t m1 = mul_b(lo1, hi1, tl, th);
                const uint8_t m2 = mul_b(lo2, hi2, tl, th);
                const uint8_t m3 = mul_b(lo3, hi3, tl, th);
                ring[(w + H - 4u) & M][l] ^= static_cast<uint8_t>(L2 ^ m0);
                ring[(w + H - 3u) & M][l] ^= static_cast<uint8_t>(L1 ^ m1 ^ R0);
                ring[(w + H - 2u) & M][l] ^= static_cast<uint8_t>(L0 ^ m2 ^ R1);
                ring[(w + H - 1u) & M][l] ^= static_cast<uint8_t>(R2 ^ m3);
            }
        }
        for (; j < k; ++j) {
            const uint8_t fb = static_cast<uint8_t>(sc->rx_T[j][l] ^ ring[w][l]);
            ring[w][l] = fb;
            const uint8_t lo = fb & 0x0Fu, hi = fb >> 4u;
            BOBCAT_NO_AUTOVEC_LOOP
            for (uint32_t i = 0u; i < H - 1u; ++i) {
                const uint8_t c = gen[i];
                const uint8_t m = mul_b(lo, hi, gf.mul_lo16[c], gf.mul_hi16[c]);
                ring[(w + 1u + i) & M][l] ^= m;
                ring[(w + M - i) & M][l] ^= m;
            }
            const uint8_t c = gen[H - 1u];
            ring[(w + H) & M][l] ^= mul_b(lo, hi, gf.mul_lo16[c], gf.mul_hi16[c]);
            w = (w + 1u) & M;
        }
    }
    const uint32_t w_end = k & M;
    for (uint32_t i = 0u; i < r; ++i) {
        memcpy(sc->par_T[i], ring[(w_end + i) & M], 64u);
    }
}

template <typename B>
static inline void dispatch_encode_batch64_sr_fast(
    const Gf8Tables &gf, const Rs1bPlan &plan, size_t lanes, Rs1bBatch64Scratch *sc) noexcept {
    if constexpr (B::has_batch64_sr_fast) {
        B::encode_batch64_sr_fast(gf, plan, lanes, sc);
    }
}

static void encode_batch64_aes_impl(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    size_t lanes,
    Rs1bBatch64Scratch *sc) noexcept {
    const uint32_t n = plan.n;
    const uint32_t k = plan.k;
    const uint32_t r = plan.r;

    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < 64u; ++l) {
        sc->active_mask[l] = (static_cast<uint8_t>(l) < static_cast<uint8_t>(lanes)) ? 0xFFu : 0x00u;
    }

    // Self-reciprocal polynomial constant-sharing & 4-step streaming ring LFSR:
    // Correspondence with Jeff Reid
    if (plan.is_self_reciprocal != 0u) {
        if constexpr (Backend::has_batch64_sr_fast) {
            if (r == 16u || r == 32u) {
                dispatch_encode_batch64_sr_fast<Backend>(gf, plan, lanes, sc);
                return;
            }
        }
        if constexpr (Backend::kVecBytes == 1u) {
            if (r == 16u || r == 32u) {
                encode_batch64_sr4_scalar(gf, plan, lanes, sc);
                return;
            }
        }
    }

    memset(sc->par_T, 0, static_cast<size_t>(n) * 64u);

    // 4-byte Radix-256^4 sliding-window transposed LFSR over par_T[0..n-1] (zero serial feedback chain!)
    BOBCAT_NO_UNROLL_LOOP
    for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
        const typename Backend::Vec act = Backend::loadu(sc->active_mask + off);
        uint32_t j = 0u;
        if (r >= 4u) {
            for (; j + 4u <= k; j += 4u) {
                const typename Backend::Vec u0 = Backend::bit_xor(
                    Backend::bit_and(act, Backend::loadu(sc->rx_T[j] + off)),
                    Backend::loadu(sc->par_T[j] + off));
                const typename Backend::Vec u1 = Backend::bit_xor(
                    Backend::bit_and(act, Backend::loadu(sc->rx_T[j + 1u] + off)),
                    Backend::loadu(sc->par_T[j + 1u] + off));
                const typename Backend::Vec u2 = Backend::bit_xor(
                    Backend::bit_and(act, Backend::loadu(sc->rx_T[j + 2u] + off)),
                    Backend::loadu(sc->par_T[j + 2u] + off));
                const typename Backend::Vec u3 = Backend::bit_xor(
                    Backend::bit_and(act, Backend::loadu(sc->rx_T[j + 3u] + off)),
                    Backend::loadu(sc->par_T[j + 3u] + off));

                BOBCAT_NO_UNROLL_LOOP
                for (uint32_t i = 0u; i < r; ++i) {
                    const uint32_t row = j + 4u + i;
                    const typename Backend::Vec t01 = Backend::bit_xor(
                        Backend::mul_const(gf, u0, plan.gen_step4_aes[0][i]),
                        Backend::mul_const(gf, u1, plan.gen_step4_aes[1][i]));
                    const typename Backend::Vec t23 = Backend::bit_xor(
                        Backend::mul_const(gf, u2, plan.gen_step4_aes[2][i]),
                        Backend::mul_const(gf, u3, plan.gen_step4_aes[3][i]));
                    const typename Backend::Vec cur = Backend::loadu(sc->par_T[row] + off);
                    Backend::storeu(sc->par_T[row] + off, Backend::bit_xor(cur, Backend::bit_xor(t01, t23)));
                }
            }
        }
        for (; j < k; ++j) {
            const typename Backend::Vec msg = Backend::bit_and(act, Backend::loadu(sc->rx_T[j] + off));
            const typename Backend::Vec fb = Backend::bit_xor(msg, Backend::loadu(sc->par_T[j] + off));
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t i = 0u; i < r; ++i) {
                const uint32_t row = j + 1u + i;
                const typename Backend::Vec cur = Backend::loadu(sc->par_T[row] + off);
                Backend::storeu(sc->par_T[row] + off, Backend::bit_xor(cur, Backend::mul_const(gf, fb, plan.gen_aes[i])));
            }
        }
    }

    if (k > 0u) {
        memmove(sc->par_T[0], sc->par_T[k], static_cast<size_t>(r) * 64u);
    }
}

static inline void zero64_vec(uint8_t dst[64]) noexcept {
    if constexpr (Backend::kVecBytes > 1u) {
        const typename Backend::Vec z = Backend::zero();
        for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
            Backend::storeu(dst + off, z);
        }
    } else {
        memset(dst, 0, 64u);
    }
}

static inline void fill64_vec(uint8_t dst[64], uint8_t val) noexcept {
    if constexpr (Backend::kVecBytes > 1u) {
        const typename Backend::Vec v = Backend::set1(val);
        for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
            Backend::storeu(dst + off, v);
        }
    } else {
        memset(dst, val, 64u);
    }
}

static inline void copy64_vec(uint8_t dst[64], const uint8_t src[64]) noexcept {
    if constexpr (Backend::kVecBytes > 1u) {
        for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
            Backend::storeu(dst + off, Backend::loadu(src + off));
        }
    } else {
        memcpy(dst, src, 64u);
    }
}

#if defined(BOBCAT_RS1B_HAS_TOWER16)
__attribute__((noinline))
static void ribm_update_rows_tower16_ptr(
    uint8_t (*v_T)[64],
    uint8_t (*w_T)[64],
    uint32_t top_idx,
    size_t off,
    bool full_stripe,
    const uint8_t *step_act_ptr,
    const uint8_t *swap_m_ptr,
    const uint8_t *b_ptr,
    const uint8_t *d_ptr) noexcept {
    const auto bp = Backend::prep_mul_var(Backend::loadu(b_ptr));
    const auto dp = Backend::prep_mul_var(Backend::loadu(d_ptr));
    const typename Backend::Vec swap_m = Backend::loadu(swap_m_ptr);
    typename Backend::Vec vo = Backend::loadu(v_T[top_idx] + off);
    typename Backend::Vec wo = Backend::loadu(w_T[top_idx] + off);
    if (full_stripe) {
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t row = top_idx + 1u; row > 1u; --row) {
            const uint32_t idx = row - 1u;
            const typename Backend::Vec vp = Backend::loadu(v_T[idx - 1u] + off);
            const typename Backend::Vec wp = Backend::loadu(w_T[idx - 1u] + off);
            Backend::storeu(v_T[idx] + off, Backend::bit_xor(
                Backend::mul_var_prepped(vo, bp), Backend::mul_var_prepped(wo, dp)));
            Backend::storeu(w_T[idx] + off, Backend::blend(swap_m, wp, vp));
            vo = vp;
            wo = wp;
        }
        Backend::storeu(v_T[0] + off, Backend::bit_xor(
            Backend::mul_var_prepped(vo, bp), Backend::mul_var_prepped(wo, dp)));
        Backend::storeu(w_T[0] + off, Backend::zero());
        return;
    }
    const typename Backend::Vec step_act = Backend::loadu(step_act_ptr);
    BOBCAT_NO_UNROLL_LOOP
    for (uint32_t row = top_idx + 1u; row > 1u; --row) {
        const uint32_t idx = row - 1u;
        const typename Backend::Vec vp = Backend::loadu(v_T[idx - 1u] + off);
        const typename Backend::Vec wp = Backend::loadu(w_T[idx - 1u] + off);
        const typename Backend::Vec v_upd = Backend::bit_xor(
            Backend::mul_var_prepped(vo, bp), Backend::mul_var_prepped(wo, dp));
        Backend::storeu(v_T[idx] + off, Backend::blend(step_act, vo, v_upd));
        Backend::storeu(w_T[idx] + off, Backend::blend(step_act, wo, Backend::blend(swap_m, wp, vp)));
        vo = vp;
        wo = wp;
    }
    const typename Backend::Vec v_upd0 = Backend::bit_xor(
        Backend::mul_var_prepped(vo, bp), Backend::mul_var_prepped(wo, dp));
    Backend::storeu(v_T[0] + off, Backend::blend(step_act, vo, v_upd0));
    Backend::storeu(w_T[0] + off, Backend::blend(step_act, wo, Backend::zero()));
}
#else
static inline void ribm_update_rows_stripe(
    const Gf8Tables &gf,
    uint8_t (*v_T)[64],
    uint8_t (*w_T)[64],
    uint32_t top_idx,
    size_t off,
    bool full_stripe,
    typename Backend::Vec step_act,
    typename Backend::Vec swap_m,
    typename Backend::Vec b_vec,
    typename Backend::Vec d_vec) noexcept {
    typename Backend::Vec vo = Backend::loadu(v_T[top_idx] + off);
    typename Backend::Vec wo = Backend::loadu(w_T[top_idx] + off);
#if !defined(__aarch64__) && !defined(_M_ARM64)
    if (full_stripe) {
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t row = top_idx + 1u; row > 1u; --row) {
            const uint32_t idx = row - 1u;
            const typename Backend::Vec vp = Backend::loadu(v_T[idx - 1u] + off);
            const typename Backend::Vec wp = Backend::loadu(w_T[idx - 1u] + off);
            Backend::storeu(v_T[idx] + off, Backend::bit_xor(
                Backend::mul_var(gf, b_vec, vo), Backend::mul_var(gf, d_vec, wo)));
            Backend::storeu(w_T[idx] + off, Backend::blend(swap_m, wp, vp));
            vo = vp;
            wo = wp;
        }
        Backend::storeu(v_T[0] + off, Backend::bit_xor(
            Backend::mul_var(gf, b_vec, vo), Backend::mul_var(gf, d_vec, wo)));
        Backend::storeu(w_T[0] + off, Backend::zero());
        return;
    }
#else
    (void)full_stripe;
#endif
    BOBCAT_NO_UNROLL_LOOP
    for (uint32_t row = top_idx + 1u; row > 1u; --row) {
        const uint32_t idx = row - 1u;
        const typename Backend::Vec vp = Backend::loadu(v_T[idx - 1u] + off);
        const typename Backend::Vec wp = Backend::loadu(w_T[idx - 1u] + off);
        const typename Backend::Vec v_upd = Backend::bit_xor(
            Backend::mul_var(gf, b_vec, vo), Backend::mul_var(gf, d_vec, wo));
        Backend::storeu(v_T[idx] + off, Backend::blend(step_act, vo, v_upd));
        Backend::storeu(w_T[idx] + off, Backend::blend(step_act, wo, Backend::blend(swap_m, wp, vp)));
        vo = vp;
        wo = wp;
    }
    const typename Backend::Vec v_upd0 = Backend::bit_xor(
        Backend::mul_var(gf, b_vec, vo), Backend::mul_var(gf, d_vec, wo));
    Backend::storeu(v_T[0] + off, Backend::blend(step_act, vo, v_upd0));
    Backend::storeu(w_T[0] + off, Backend::blend(step_act, wo, Backend::zero()));
}
#endif

__attribute__((noinline))
static void ribm_batch64_stripe_step(
    const Gf8Tables &gf,
    uint32_t r,
    uint32_t k_idx,
    uint32_t e_min,
    uint32_t e_max,
    uint32_t loc_bound,
    size_t off,
    Rs1bBatch64Scratch *sc) noexcept {
    const typename Backend::Vec act_lane = Backend::loadu(sc->active_mask + off);
    const typename Backend::Vec e_vec = Backend::loadu(sc->e_cnt + off);
    const typename Backend::Vec k_vec = Backend::set1(static_cast<uint8_t>(k_idx));

    const typename Backend::Vec step_act =
        Backend::bit_and(act_lane, Backend::cmple_u8_mask(e_vec, k_vec));
    if (!Backend::any_nonzero(step_act)) {
        return;
    }

    const typename Backend::Vec i_loc = Backend::sub_u8(k_vec, e_vec);
    const typename Backend::Vec d_vec = Backend::loadu(sc->v_om_T[k_idx] + off);
    const typename Backend::Vec b_vec = Backend::loadu(sc->b_val + off);
    const typename Backend::Vec l_vec = Backend::loadu(sc->l_deg + off);
    const typename Backend::Vec two_l = Backend::add_u8(l_vec, l_vec);

    const typename Backend::Vec d_is_zero = Backend::cmpeq_mask(d_vec, Backend::zero());
    const typename Backend::Vec d_nz = Backend::bit_andnot(d_is_zero, step_act);
    const typename Backend::Vec l_lt_128 =
        Backend::cmpeq_mask(Backend::bit_and(l_vec, Backend::set1(0x80u)), Backend::zero());
    const typename Backend::Vec swap_m =
        Backend::bit_and(d_nz, Backend::bit_and(l_lt_128, Backend::cmple_u8_mask(two_l, i_loc)));

    const bool full_stripe = (e_min == e_max) && !Backend::any_nonzero(
        Backend::cmpeq_mask(step_act, Backend::zero()));
#if defined(BOBCAT_RS1B_HAS_TOWER16)
    (void)gf; (void)b_vec;
    // Stage step_act, swap_m, d_vec in unused scratch rows so zero ZMMs live across noinline calls!
    Backend::storeu(sc->roots_cnt + off, step_act);
    Backend::storeu(sc->er_roots_cnt + off, swap_m);
    Backend::storeu(sc->chg_out_cnt + off, d_vec);
    Backend::storeu(sc->tot_chg_cnt + off, Backend::add_u8(i_loc, Backend::set1(1u)));
    ribm_update_rows_tower16_ptr(
        sc->v_om_T, sc->w_om_T, r - 1u, off, full_stripe,
        sc->roots_cnt + off, sc->er_roots_cnt + off, sc->b_val + off, sc->chg_out_cnt + off);
    ribm_update_rows_tower16_ptr(
        sc->v_loc_T, sc->w_loc_T, loc_bound, off, full_stripe,
        sc->roots_cnt + off, sc->er_roots_cnt + off, sc->b_val + off, sc->chg_out_cnt + off);
    const typename Backend::Vec swap_m2 = Backend::loadu(sc->er_roots_cnt + off);
    const typename Backend::Vec d_vec2 = Backend::loadu(sc->chg_out_cnt + off);
    const typename Backend::Vec b_vec2 = Backend::loadu(sc->b_val + off);
    const typename Backend::Vec l_vec2 = Backend::loadu(sc->l_deg + off);
    const typename Backend::Vec new_l = Backend::sub_u8(Backend::loadu(sc->tot_chg_cnt + off), l_vec2);
    Backend::storeu(sc->l_deg + off, Backend::blend(swap_m2, l_vec2, new_l));
    Backend::storeu(sc->b_val + off, Backend::blend(swap_m2, b_vec2, d_vec2));
#else
    ribm_update_rows_stripe(gf, sc->v_om_T, sc->w_om_T, r - 1u, off, full_stripe, step_act, swap_m, b_vec, d_vec);
    ribm_update_rows_stripe(gf, sc->v_loc_T, sc->w_loc_T, loc_bound, off, full_stripe, step_act, swap_m, b_vec, d_vec);

    const typename Backend::Vec one_u8 = Backend::set1(1u);
    const typename Backend::Vec new_l = Backend::sub_u8(Backend::add_u8(i_loc, one_u8), l_vec);
    Backend::storeu(sc->l_deg + off, Backend::blend(swap_m, l_vec, new_l));
    Backend::storeu(sc->b_val + off, Backend::blend(swap_m, b_vec, d_vec));
#endif
}

__attribute__((noinline))
static void ribm_batch64_phase(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    uint32_t e_min,
    uint32_t e_max,
    Rs1bBatch64Scratch *sc) noexcept {
    const uint32_t r = plan.r;
    const uint32_t max_loc = (r >> 1u) + 1u;

    zero64_vec(sc->w_om_T[0]);
    for (uint32_t i = 0u; i < r; ++i) {
        copy64_vec(sc->v_om_T[i], sc->sgam_T[i]);
        if (i + 1u < r) {
            copy64_vec(sc->w_om_T[i + 1u], sc->sgam_T[i]);
        }
    }
    for (uint32_t u = 0u; u <= max_loc; ++u) {
        zero64_vec(sc->v_loc_T[u]);
        zero64_vec(sc->w_loc_T[u]);
    }
    fill64_vec(sc->v_loc_T[0], 1u);
    fill64_vec(sc->w_loc_T[1], 1u);
    zero64_vec(sc->l_deg);
    fill64_vec(sc->b_val, 1u);

    for (uint32_t k_idx = e_min; k_idx < r; ++k_idx) {
        const uint32_t loc_bound = ((k_idx - e_min + 2u) < max_loc) ? (k_idx - e_min + 2u) : max_loc;
        BOBCAT_NO_UNROLL_LOOP
        for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
            ribm_batch64_stripe_step(gf, r, k_idx, e_min, e_max, loc_bound, off, sc);
        }
    }
}

__attribute__((noinline))
static uint32_t gamma_mul_c_batch64_phase(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    uint32_t e_max,
    Rs1bBatch64Scratch *sc) noexcept {
    const uint32_t r = plan.r;

    uint32_t l_max = 0u;
    uint32_t deg_lam_max = 0u;
    uint8_t *deg_lam_lane = sc->roots_cnt; // Reused workspace scratch before Chien zeroes roots_cnt!
    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < 64u; ++l) {
        if (sc->active_mask[l] == 0u) {
            sc->lane_ok[l] = 0u;
            deg_lam_lane[l] = 255u;
            continue;
        }
        const uint32_t el = sc->e_cnt[l];
        const uint32_t ll = sc->l_deg[l];
        if (el > r || (2u * ll + el > r) || sc->v_loc_T[0][l] == 0u) {
            sc->lane_ok[l] = 0u;
            deg_lam_lane[l] = 255u;
        } else {
            sc->lane_ok[l] = 0xFFu;
            const uint32_t dl = el + ll;
            deg_lam_lane[l] = static_cast<uint8_t>(dl);
            if (ll > l_max) {
                l_max = ll;
            }
            if (dl > deg_lam_max) {
                deg_lam_max = dl;
            }
        }
    }

    // Enforce key-equation invariant deg(Omega_l) < el + ll across all surviving lanes!
    BOBCAT_NO_UNROLL_LOOP
    for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
        typename Backend::Vec ok_m = Backend::loadu(sc->lane_ok + off);
        if (!Backend::any_nonzero(ok_m)) {
            continue;
        }
        const typename Backend::Vec dl_vec = Backend::loadu(deg_lam_lane + off);
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t u = 0u; u < r; ++u) {
            const typename Backend::Vec u_ge_dl = Backend::cmple_u8_mask(dl_vec, Backend::set1(static_cast<uint8_t>(u)));
            const typename Backend::Vec om_nz =
                Backend::bit_andnot(Backend::cmpeq_mask(Backend::loadu(sc->v_om_T[u] + off), Backend::zero()), ok_m);
            ok_m = Backend::bit_andnot(Backend::bit_and(u_ge_dl, om_nz), ok_m);
        }
        Backend::storeu(sc->lane_ok + off, ok_m);
    }

    for (uint32_t u = 0u; u <= deg_lam_max + 1u && u < 256u; ++u) {
        memset(sc->lam_T[u], 0, 64u);
    }
    if (e_max == 0u) {
        for (uint32_t v = 0u; v <= l_max; ++v) {
            memcpy(sc->lam_T[v], sc->v_loc_T[v], 64u);
        }
    } else {
        for (uint32_t u = 0u; u <= e_max; ++u) {
            for (uint32_t v = 0u; v <= l_max; ++v) {
                if (u + v > deg_lam_max || (u + 2u * v > r)) {
                    continue;
                }
                BOBCAT_NO_UNROLL_LOOP
    for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
                    const typename Backend::Vec gu = Backend::loadu(sc->gam_T[u] + off);
                    const typename Backend::Vec cv = Backend::loadu(sc->v_loc_T[v] + off);
                    const typename Backend::Vec dst = Backend::loadu(sc->lam_T[u + v] + off);
                    Backend::storeu(sc->lam_T[u + v] + off, Backend::bit_xor(dst, Backend::mul_var(gf, gu, cv)));
                }
            }
        }
    }

    memset(sc->roots_cnt, 0, 64u);
    memset(sc->er_roots_cnt, 0, 64u);
    memset(sc->chg_out_cnt, 0, 64u);
    memset(sc->tot_chg_cnt, 0, 64u);
    return deg_lam_max;
}

__attribute__((noinline))
static void apply_forney_batch64_hit(
    const Gf8Tables &gf,
    Rs1bBatch64Scratch *sc,
    uint32_t j,
    size_t off,
    uint8_t xi,
    uint8_t pref,
    uint32_t e_max,
    uint32_t om_top,
    typename Backend::Vec ok_m,
    typename Backend::Vec root_m,
    typename Backend::Vec od) noexcept {
    const typename Backend::Vec od_zero = Backend::bit_and(root_m, Backend::cmpeq_mask(od, Backend::zero()));

    typename Backend::Vec om = Backend::loadu(sc->v_om_T[om_top] + off);
    BOBCAT_NO_UNROLL_LOOP
    for (uint32_t u = om_top; u > 0u; --u) {
        om = Backend::bit_xor(
            Backend::mul_const(gf, om, xi),
            Backend::loadu(sc->v_om_T[u - 1u] + off));
    }

    const typename Backend::Vec inv_od = Backend::inv_aes(gf, od);
    const typename Backend::Vec om_over_od = Backend::mul_var(gf, om, inv_od);
    const typename Backend::Vec delta = Backend::bit_and(
        root_m, Backend::mul_const(gf, om_over_od, pref));

    const typename Backend::Vec rx_row = Backend::loadu(sc->rx_T[j] + off);
    Backend::storeu(sc->rx_T[j] + off, Backend::bit_xor(rx_row, delta));

    const typename Backend::Vec one_u8 = Backend::set1(1u);
    const typename Backend::Vec inc_root = Backend::bit_and(root_m, one_u8);
    Backend::storeu(
        sc->roots_cnt + off,
        Backend::add_u8(Backend::loadu(sc->roots_cnt + off), inc_root));

    const typename Backend::Vec er_m = (e_max == 0u)
        ? Backend::zero()
        : Backend::loadu(sc->er_T[j] + off);
    const typename Backend::Vec er_hit = Backend::bit_and(root_m, er_m);
    const typename Backend::Vec non_er_hit = Backend::bit_andnot(er_m, root_m);
    const typename Backend::Vec delta_is_zero = Backend::cmpeq_mask(delta, Backend::zero());
    const typename Backend::Vec nz_delta_hit = Backend::bit_andnot(delta_is_zero, root_m);

    Backend::storeu(
        sc->er_roots_cnt + off,
        Backend::add_u8(Backend::loadu(sc->er_roots_cnt + off), Backend::bit_and(er_hit, one_u8)));
    Backend::storeu(
        sc->chg_out_cnt + off,
        Backend::add_u8(Backend::loadu(sc->chg_out_cnt + off), Backend::bit_and(non_er_hit, one_u8)));
    Backend::storeu(
        sc->tot_chg_cnt + off,
        Backend::add_u8(Backend::loadu(sc->tot_chg_cnt + off), Backend::bit_and(nz_delta_hit, one_u8)));

    const typename Backend::Vec delta_zero_non_er = Backend::bit_and(non_er_hit, delta_is_zero);
    const typename Backend::Vec bad_m = Backend::bit_or(od_zero, delta_zero_non_er);
    Backend::storeu(sc->lane_ok + off, Backend::bit_andnot(bad_m, ok_m));
}


#if (defined(__GNUC__) || defined(__clang__)) && (defined(__SSE2__) || defined(__AVX__))
#define BOBCAT_CANTOR_FENCE8(x0, x1, x2, x3, x4, x5, x6, x7) \
    __asm__ volatile("" : "+x"(x0), "+x"(x1), "+x"(x2), "+x"(x3), "+x"(x4), "+x"(x5), "+x"(x6), "+x"(x7))
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__)
#define BOBCAT_CANTOR_FENCE8(x0, x1, x2, x3, x4, x5, x6, x7) \
    __asm__ volatile("" : "+w"(x0), "+w"(x1), "+w"(x2), "+w"(x3), "+w"(x4), "+w"(x5), "+w"(x6), "+w"(x7))
#else
#define BOBCAT_CANTOR_FENCE8(x0, x1, x2, x3, x4, x5, x6, x7) ((void)0)
#endif

__attribute__((always_inline)) static inline void cantor_radix8_fwd(
    const Gf8Tables &gf,
    typename Backend::Vec &x0, typename Backend::Vec &x1,
    typename Backend::Vec &x2, typename Backend::Vec &x3,
    typename Backend::Vec &x4, typename Backend::Vec &x5,
    typename Backend::Vec &x6, typename Backend::Vec &x7,
    uint8_t t2, uint8_t t1a, uint8_t t1b,
    uint8_t t00, uint8_t t01, uint8_t t02, uint8_t t03) noexcept {
    if (t2 != 0u) {
        x0 = Backend::bit_xor(x0, Backend::mul_const(gf, x4, t2));
        x1 = Backend::bit_xor(x1, Backend::mul_const(gf, x5, t2));
        x2 = Backend::bit_xor(x2, Backend::mul_const(gf, x6, t2));
        x3 = Backend::bit_xor(x3, Backend::mul_const(gf, x7, t2));
    }
    x4 = Backend::bit_xor(x4, x0);
    x5 = Backend::bit_xor(x5, x1);
    x6 = Backend::bit_xor(x6, x2);
    x7 = Backend::bit_xor(x7, x3);
    BOBCAT_CANTOR_FENCE8(x0, x1, x2, x3, x4, x5, x6, x7);

    if (t1a != 0u) {
        x0 = Backend::bit_xor(x0, Backend::mul_const(gf, x2, t1a));
        x1 = Backend::bit_xor(x1, Backend::mul_const(gf, x3, t1a));
    }
    x2 = Backend::bit_xor(x2, x0);
    x3 = Backend::bit_xor(x3, x1);
    if (t1b != 0u) {
        x4 = Backend::bit_xor(x4, Backend::mul_const(gf, x6, t1b));
        x5 = Backend::bit_xor(x5, Backend::mul_const(gf, x7, t1b));
    }
    x6 = Backend::bit_xor(x6, x4);
    x7 = Backend::bit_xor(x7, x5);
    BOBCAT_CANTOR_FENCE8(x0, x1, x2, x3, x4, x5, x6, x7);

    if (t00 != 0u) { x0 = Backend::bit_xor(x0, Backend::mul_const(gf, x1, t00)); }
    x1 = Backend::bit_xor(x1, x0);
    if (t01 != 0u) { x2 = Backend::bit_xor(x2, Backend::mul_const(gf, x3, t01)); }
    x3 = Backend::bit_xor(x3, x2);
    BOBCAT_CANTOR_FENCE8(x0, x1, x2, x3, x4, x5, x6, x7);
    if (t02 != 0u) { x4 = Backend::bit_xor(x4, Backend::mul_const(gf, x5, t02)); }
    x5 = Backend::bit_xor(x5, x4);
    if (t03 != 0u) { x6 = Backend::bit_xor(x6, Backend::mul_const(gf, x7, t03)); }
    x7 = Backend::bit_xor(x7, x6);
}

__attribute__((always_inline)) static inline void cantor_radix4_fwd(
    const Gf8Tables &gf,
    typename Backend::Vec &x0, typename Backend::Vec &x1,
    typename Backend::Vec &x2, typename Backend::Vec &x3,
    uint8_t t1, uint8_t t00, uint8_t t01) noexcept {
    if (t1 != 0u) {
        x0 = Backend::bit_xor(x0, Backend::mul_const(gf, x2, t1));
        x1 = Backend::bit_xor(x1, Backend::mul_const(gf, x3, t1));
    }
    x2 = Backend::bit_xor(x2, x0);
    x3 = Backend::bit_xor(x3, x1);
    if (t00 != 0u) { x0 = Backend::bit_xor(x0, Backend::mul_const(gf, x1, t00)); }
    x1 = Backend::bit_xor(x1, x0);
    if (t01 != 0u) { x2 = Backend::bit_xor(x2, Backend::mul_const(gf, x3, t01)); }
    x3 = Backend::bit_xor(x3, x2);
}

__attribute__((always_inline)) static inline void cantor_basis_cvt_4_strided(
    uint8_t (*buf)[64], uint32_t base, uint32_t stride, size_t off) noexcept {
    const uint32_t i1 = base + stride;
    const uint32_t i2 = base + 2u * stride;
    const uint32_t i3 = base + 3u * stride;
    const typename Backend::Vec lane_word_2 =
        Backend::bit_xor(Backend::loadu(buf[i2] + off), Backend::loadu(buf[i3] + off));
    Backend::storeu(buf[i2] + off, lane_word_2);
    Backend::storeu(buf[i1] + off, Backend::bit_xor(Backend::loadu(buf[i1] + off), lane_word_2));
}

__attribute__((always_inline)) static inline void cantor_basis_cvt_16_regs(
    typename Backend::Vec &lane_word_1, typename Backend::Vec &lane_word_2, typename Backend::Vec &v3,
    typename Backend::Vec &v4, typename Backend::Vec &v5, typename Backend::Vec &v6,
    typename Backend::Vec &v7, typename Backend::Vec &v8, typename Backend::Vec &v9,
    typename Backend::Vec &v10, typename Backend::Vec &v11, typename Backend::Vec &v12,
    typename Backend::Vec &v13, typename Backend::Vec &v14, typename Backend::Vec &v15) noexcept {
    v9 = Backend::bit_xor(v9, v15);
    v8 = Backend::bit_xor(v8, v14);
    v7 = Backend::bit_xor(v7, v13);
    v6 = Backend::bit_xor(v6, v12);
    v5 = Backend::bit_xor(v5, v11);
    v4 = Backend::bit_xor(v4, v10);
    v3 = Backend::bit_xor(v3, v9);
    lane_word_2 = Backend::bit_xor(lane_word_2, v8);

    v4 = Backend::bit_xor(v4, v7);
    v3 = Backend::bit_xor(v3, v6);
    lane_word_2 = Backend::bit_xor(lane_word_2, v5);
    lane_word_1 = Backend::bit_xor(lane_word_1, v4);

    v12 = Backend::bit_xor(v12, v15);
    v11 = Backend::bit_xor(v11, v14);
    v10 = Backend::bit_xor(v10, v13);
    v9 = Backend::bit_xor(v9, v12);

    lane_word_2 = Backend::bit_xor(lane_word_2, v3);
    lane_word_1 = Backend::bit_xor(lane_word_1, lane_word_2);
    v6 = Backend::bit_xor(v6, v7);
    v5 = Backend::bit_xor(v5, v6);
    v10 = Backend::bit_xor(v10, v11);
    v9 = Backend::bit_xor(v9, v10);
    v14 = Backend::bit_xor(v14, v15);
    v13 = Backend::bit_xor(v13, v14);

    v8 = Backend::bit_xor(v8, v12);
    v4 = Backend::bit_xor(v4, v8);
    v9 = Backend::bit_xor(v9, v13);
    v5 = Backend::bit_xor(v5, v9);
    v10 = Backend::bit_xor(v10, v14);
    v6 = Backend::bit_xor(v6, v10);
    v11 = Backend::bit_xor(v11, v15);
    v7 = Backend::bit_xor(v7, v11);
}

static void cantor_basis_cvt_16_strided(
    uint8_t (*buf)[64], uint32_t base, uint32_t stride, size_t off) noexcept {
#if defined(__aarch64__) || defined(_M_ARM64)
    constexpr bool kHas32VecRegs = true;
#else
    constexpr bool kHas32VecRegs = (Backend::kVecBytes == 64u) || (Backend::kVecBytes == 1u);
#endif
    if constexpr (kHas32VecRegs) {
        typename Backend::Vec lane_word_1 = Backend::loadu(buf[base + 1u * stride] + off);
        typename Backend::Vec lane_word_2 = Backend::loadu(buf[base + 2u * stride] + off);
        typename Backend::Vec v3 = Backend::loadu(buf[base + 3u * stride] + off);
        typename Backend::Vec v4 = Backend::loadu(buf[base + 4u * stride] + off);
        typename Backend::Vec v5 = Backend::loadu(buf[base + 5u * stride] + off);
        typename Backend::Vec v6 = Backend::loadu(buf[base + 6u * stride] + off);
        typename Backend::Vec v7 = Backend::loadu(buf[base + 7u * stride] + off);
        typename Backend::Vec v8 = Backend::loadu(buf[base + 8u * stride] + off);
        typename Backend::Vec v9 = Backend::loadu(buf[base + 9u * stride] + off);
        typename Backend::Vec v10 = Backend::loadu(buf[base + 10u * stride] + off);
        typename Backend::Vec v11 = Backend::loadu(buf[base + 11u * stride] + off);
        typename Backend::Vec v12 = Backend::loadu(buf[base + 12u * stride] + off);
        typename Backend::Vec v13 = Backend::loadu(buf[base + 13u * stride] + off);
        typename Backend::Vec v14 = Backend::loadu(buf[base + 14u * stride] + off);
        typename Backend::Vec v15 = Backend::loadu(buf[base + 15u * stride] + off);

        cantor_basis_cvt_16_regs(lane_word_1, lane_word_2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15);

        Backend::storeu(buf[base + 1u * stride] + off, lane_word_1);
        Backend::storeu(buf[base + 2u * stride] + off, lane_word_2);
        Backend::storeu(buf[base + 3u * stride] + off, v3);
        Backend::storeu(buf[base + 4u * stride] + off, v4);
        Backend::storeu(buf[base + 5u * stride] + off, v5);
        Backend::storeu(buf[base + 6u * stride] + off, v6);
        Backend::storeu(buf[base + 7u * stride] + off, v7);
        Backend::storeu(buf[base + 8u * stride] + off, v8);
        Backend::storeu(buf[base + 9u * stride] + off, v9);
        Backend::storeu(buf[base + 10u * stride] + off, v10);
        Backend::storeu(buf[base + 11u * stride] + off, v11);
        Backend::storeu(buf[base + 12u * stride] + off, v12);
        Backend::storeu(buf[base + 13u * stride] + off, v13);
        Backend::storeu(buf[base + 14u * stride] + off, v14);
        Backend::storeu(buf[base + 15u * stride] + off, v15);
    } else {
        // 16-register x86-64 (AVX2 / SSSE3): 2-position 8-register split (zero YMM/XMM spills)
        typename Backend::Vec v8 = Backend::loadu(buf[base + 8u * stride] + off);
        typename Backend::Vec v9 = Backend::loadu(buf[base + 9u * stride] + off);
        typename Backend::Vec v10 = Backend::loadu(buf[base + 10u * stride] + off);
        typename Backend::Vec v11 = Backend::loadu(buf[base + 11u * stride] + off);
        typename Backend::Vec v12 = Backend::loadu(buf[base + 12u * stride] + off);
        typename Backend::Vec v13 = Backend::loadu(buf[base + 13u * stride] + off);
        typename Backend::Vec v14 = Backend::loadu(buf[base + 14u * stride] + off);
        typename Backend::Vec v15 = Backend::loadu(buf[base + 15u * stride] + off);

        v9 = Backend::bit_xor(v9, v15);
        v8 = Backend::bit_xor(v8, v14);

        Backend::storeu(buf[base + 7u * stride] + off,
            Backend::bit_xor(Backend::loadu(buf[base + 7u * stride] + off), v13));
        Backend::storeu(buf[base + 6u * stride] + off,
            Backend::bit_xor(Backend::loadu(buf[base + 6u * stride] + off), v12));
        Backend::storeu(buf[base + 5u * stride] + off,
            Backend::bit_xor(Backend::loadu(buf[base + 5u * stride] + off), v11));
        Backend::storeu(buf[base + 4u * stride] + off,
            Backend::bit_xor(Backend::loadu(buf[base + 4u * stride] + off), v10));
        Backend::storeu(buf[base + 3u * stride] + off,
            Backend::bit_xor(Backend::loadu(buf[base + 3u * stride] + off), v9));
        Backend::storeu(buf[base + 2u * stride] + off,
            Backend::bit_xor(Backend::loadu(buf[base + 2u * stride] + off), v8));

        v12 = Backend::bit_xor(v12, v15);
        v11 = Backend::bit_xor(v11, v14);
        v10 = Backend::bit_xor(v10, v13);
        v9 = Backend::bit_xor(v9, v12);

        v10 = Backend::bit_xor(v10, v11);
        v9 = Backend::bit_xor(v9, v10);
        v14 = Backend::bit_xor(v14, v15);
        v13 = Backend::bit_xor(v13, v14);

        v8 = Backend::bit_xor(v8, v12);
        v9 = Backend::bit_xor(v9, v13);
        v10 = Backend::bit_xor(v10, v14);
        v11 = Backend::bit_xor(v11, v15);

        Backend::storeu(buf[base + 8u * stride] + off, v8);
        Backend::storeu(buf[base + 9u * stride] + off, v9);
        Backend::storeu(buf[base + 10u * stride] + off, v10);
        Backend::storeu(buf[base + 11u * stride] + off, v11);
        Backend::storeu(buf[base + 12u * stride] + off, v12);
        Backend::storeu(buf[base + 13u * stride] + off, v13);
        Backend::storeu(buf[base + 14u * stride] + off, v14);
        Backend::storeu(buf[base + 15u * stride] + off, v15);

        typename Backend::Vec lane_word_1 = Backend::loadu(buf[base + 1u * stride] + off);
        typename Backend::Vec lane_word_2 = Backend::loadu(buf[base + 2u * stride] + off);
        typename Backend::Vec v3 = Backend::loadu(buf[base + 3u * stride] + off);
        typename Backend::Vec v4 = Backend::loadu(buf[base + 4u * stride] + off);
        typename Backend::Vec v5 = Backend::loadu(buf[base + 5u * stride] + off);
        typename Backend::Vec v6 = Backend::loadu(buf[base + 6u * stride] + off);
        typename Backend::Vec v7 = Backend::loadu(buf[base + 7u * stride] + off);

        v4 = Backend::bit_xor(v4, v7);
        v3 = Backend::bit_xor(v3, v6);
        lane_word_2 = Backend::bit_xor(lane_word_2, v5);
        lane_word_1 = Backend::bit_xor(lane_word_1, v4);

        lane_word_2 = Backend::bit_xor(lane_word_2, v3);
        lane_word_1 = Backend::bit_xor(lane_word_1, lane_word_2);
        v6 = Backend::bit_xor(v6, v7);
        v5 = Backend::bit_xor(v5, v6);

        v4 = Backend::bit_xor(v4, Backend::loadu(buf[base + 8u * stride] + off));
        v5 = Backend::bit_xor(v5, Backend::loadu(buf[base + 9u * stride] + off));
        v6 = Backend::bit_xor(v6, Backend::loadu(buf[base + 10u * stride] + off));
        v7 = Backend::bit_xor(v7, Backend::loadu(buf[base + 11u * stride] + off));

        Backend::storeu(buf[base + 1u * stride] + off, lane_word_1);
        Backend::storeu(buf[base + 2u * stride] + off, lane_word_2);
        Backend::storeu(buf[base + 3u * stride] + off, v3);
        Backend::storeu(buf[base + 4u * stride] + off, v4);
        Backend::storeu(buf[base + 5u * stride] + off, v5);
        Backend::storeu(buf[base + 6u * stride] + off, v6);
        Backend::storeu(buf[base + 7u * stride] + off, v7);
    }
}

__attribute__((noinline))
static void cantor_basis_cvt_and_afft256_fwd_stripe(
    const Gf8Tables &gf, uint8_t (*buf)[64], size_t off) noexcept {
    // Top 4 basis-conversion stages (blk = 256, 128, 64, 32)
    for (uint32_t blk = 256u; blk >= 32u; blk >>= 1u) {
        const uint32_t half = blk >> 1u;
        const uint32_t half_r = half >> 4u;
        for (uint32_t o = 0u; o < 256u; o += blk) {
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t jj = o + blk; jj > o + half; --jj) {
                const uint32_t j = jj - 1u;
                const uint32_t dst = j - half + half_r;
                Backend::storeu(buf[dst] + off,
                    Backend::bit_xor(Backend::loadu(buf[dst] + off), Backend::loadu(buf[j] + off)));
            }
        }
    }
    // Row BasisCvt(16) in registers
    BOBCAT_NO_UNROLL_LOOP
    for (uint32_t r = 0u; r < 16u; ++r) {
        cantor_basis_cvt_16_strided(buf, 16u * r, 1u, off);
    }

    // Fused Column BasisCvt(16) + Pass-1 Radix-8 (stages 7, 6, 5; stride 32) on 32-reg GFNI (<= 23 ZMMs; non-GFNI split-nibble keeps 2-pass L1 to avoid 14-LUT + 16-data spill)
#if defined(__GFNI__) || defined(BOBCAT_HAS_TU_GFNI)
    constexpr bool kFuseColPass1 = (Backend::kVecBytes == 64u);
#else
    constexpr bool kFuseColPass1 = (Backend::kVecBytes == 1u);
#endif
    if constexpr (kFuseColPass1) {
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t p = 0u; p < 16u; ++p) {
            typename Backend::Vec v0 = Backend::loadu(buf[p + 16u * 0u] + off);
            typename Backend::Vec lane_word_1 = Backend::loadu(buf[p + 16u * 1u] + off);
            typename Backend::Vec lane_word_2 = Backend::loadu(buf[p + 16u * 2u] + off);
            typename Backend::Vec v3 = Backend::loadu(buf[p + 16u * 3u] + off);
            typename Backend::Vec v4 = Backend::loadu(buf[p + 16u * 4u] + off);
            typename Backend::Vec v5 = Backend::loadu(buf[p + 16u * 5u] + off);
            typename Backend::Vec v6 = Backend::loadu(buf[p + 16u * 6u] + off);
            typename Backend::Vec v7 = Backend::loadu(buf[p + 16u * 7u] + off);
            typename Backend::Vec v8 = Backend::loadu(buf[p + 16u * 8u] + off);
            typename Backend::Vec v9 = Backend::loadu(buf[p + 16u * 9u] + off);
            typename Backend::Vec v10 = Backend::loadu(buf[p + 16u * 10u] + off);
            typename Backend::Vec v11 = Backend::loadu(buf[p + 16u * 11u] + off);
            typename Backend::Vec v12 = Backend::loadu(buf[p + 16u * 12u] + off);
            typename Backend::Vec v13 = Backend::loadu(buf[p + 16u * 13u] + off);
            typename Backend::Vec v14 = Backend::loadu(buf[p + 16u * 14u] + off);
            typename Backend::Vec v15 = Backend::loadu(buf[p + 16u * 15u] + off);

            cantor_basis_cvt_16_regs(lane_word_1, lane_word_2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15);

            cantor_radix8_fwd(
                gf, v0, lane_word_2, v4, v6, v8, v10, v12, v14,
                kCantor11B.tw7[0], kCantor11B.tw6[0], kCantor11B.tw6[1],
                kCantor11B.tw5[0], kCantor11B.tw5[1], kCantor11B.tw5[2], kCantor11B.tw5[3]);
            Backend::storeu(buf[p + 32u * 0u] + off, v0);
            Backend::storeu(buf[p + 32u * 1u] + off, lane_word_2);
            Backend::storeu(buf[p + 32u * 2u] + off, v4);
            Backend::storeu(buf[p + 32u * 3u] + off, v6);
            Backend::storeu(buf[p + 32u * 4u] + off, v8);
            Backend::storeu(buf[p + 32u * 5u] + off, v10);
            Backend::storeu(buf[p + 32u * 6u] + off, v12);
            Backend::storeu(buf[p + 32u * 7u] + off, v14);

            cantor_radix8_fwd(
                gf, lane_word_1, v3, v5, v7, v9, v11, v13, v15,
                kCantor11B.tw7[0], kCantor11B.tw6[0], kCantor11B.tw6[1],
                kCantor11B.tw5[0], kCantor11B.tw5[1], kCantor11B.tw5[2], kCantor11B.tw5[3]);
            Backend::storeu(buf[p + 16u + 32u * 0u] + off, lane_word_1);
            Backend::storeu(buf[p + 16u + 32u * 1u] + off, v3);
            Backend::storeu(buf[p + 16u + 32u * 2u] + off, v5);
            Backend::storeu(buf[p + 16u + 32u * 3u] + off, v7);
            Backend::storeu(buf[p + 16u + 32u * 4u] + off, v9);
            Backend::storeu(buf[p + 16u + 32u * 5u] + off, v11);
            Backend::storeu(buf[p + 16u + 32u * 6u] + off, v13);
            Backend::storeu(buf[p + 16u + 32u * 7u] + off, v15);
        }
    } else {
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t p = 0u; p < 16u; ++p) {
            cantor_basis_cvt_16_strided(buf, p, 16u, off);
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t sub = 0u; sub < 2u; ++sub) {
                const uint32_t i = p + 16u * sub;
                typename Backend::Vec x0 = Backend::loadu(buf[i + 32u * 0u] + off);
                typename Backend::Vec x1 = Backend::loadu(buf[i + 32u * 1u] + off);
                typename Backend::Vec x2 = Backend::loadu(buf[i + 32u * 2u] + off);
                typename Backend::Vec x3 = Backend::loadu(buf[i + 32u * 3u] + off);
                typename Backend::Vec x4 = Backend::loadu(buf[i + 32u * 4u] + off);
                typename Backend::Vec x5 = Backend::loadu(buf[i + 32u * 5u] + off);
                typename Backend::Vec x6 = Backend::loadu(buf[i + 32u * 6u] + off);
                typename Backend::Vec x7 = Backend::loadu(buf[i + 32u * 7u] + off);
                cantor_radix8_fwd(
                    gf, x0, x1, x2, x3, x4, x5, x6, x7,
                    kCantor11B.tw7[0], kCantor11B.tw6[0], kCantor11B.tw6[1],
                    kCantor11B.tw5[0], kCantor11B.tw5[1], kCantor11B.tw5[2], kCantor11B.tw5[3]);
                Backend::storeu(buf[i + 32u * 0u] + off, x0);
                Backend::storeu(buf[i + 32u * 1u] + off, x1);
                Backend::storeu(buf[i + 32u * 2u] + off, x2);
                Backend::storeu(buf[i + 32u * 3u] + off, x3);
                Backend::storeu(buf[i + 32u * 4u] + off, x4);
                Backend::storeu(buf[i + 32u * 5u] + off, x5);
                Backend::storeu(buf[i + 32u * 6u] + off, x6);
                Backend::storeu(buf[i + 32u * 7u] + off, x7);
            }
        }
    }

    // L1-tiled Pass 2 (stages 4, 3, 2; stride 4) + Pass 3 (stages 1, 0; stride 1) per 32-row block
    BOBCAT_NO_UNROLL_LOOP
    for (uint32_t b5 = 0u; b5 < 8u; ++b5) {
        const uint32_t base = 32u * b5;
        const uint8_t t4 = kCantor11B.tw4[b5];
        const uint8_t t3a = kCantor11B.tw3[2u * b5];
        const uint8_t t3b = kCantor11B.tw3[2u * b5 + 1u];
        const uint8_t t20 = kCantor11B.tw2[4u * b5 + 0u];
        const uint8_t t21 = kCantor11B.tw2[4u * b5 + 1u];
        const uint8_t t22 = kCantor11B.tw2[4u * b5 + 2u];
        const uint8_t t23 = kCantor11B.tw2[4u * b5 + 3u];
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t i = 0u; i < 4u; ++i) {
            typename Backend::Vec x0 = Backend::loadu(buf[base + i + 4u * 0u] + off);
            typename Backend::Vec x1 = Backend::loadu(buf[base + i + 4u * 1u] + off);
            typename Backend::Vec x2 = Backend::loadu(buf[base + i + 4u * 2u] + off);
            typename Backend::Vec x3 = Backend::loadu(buf[base + i + 4u * 3u] + off);
            typename Backend::Vec x4 = Backend::loadu(buf[base + i + 4u * 4u] + off);
            typename Backend::Vec x5 = Backend::loadu(buf[base + i + 4u * 5u] + off);
            typename Backend::Vec x6 = Backend::loadu(buf[base + i + 4u * 6u] + off);
            typename Backend::Vec x7 = Backend::loadu(buf[base + i + 4u * 7u] + off);
            cantor_radix8_fwd(gf, x0, x1, x2, x3, x4, x5, x6, x7, t4, t3a, t3b, t20, t21, t22, t23);
            Backend::storeu(buf[base + i + 4u * 0u] + off, x0);
            Backend::storeu(buf[base + i + 4u * 1u] + off, x1);
            Backend::storeu(buf[base + i + 4u * 2u] + off, x2);
            Backend::storeu(buf[base + i + 4u * 3u] + off, x3);
            Backend::storeu(buf[base + i + 4u * 4u] + off, x4);
            Backend::storeu(buf[base + i + 4u * 5u] + off, x5);
            Backend::storeu(buf[base + i + 4u * 6u] + off, x6);
            Backend::storeu(buf[base + i + 4u * 7u] + off, x7);
        }
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t k = 0u; k < 8u; ++k) {
            const uint32_t b2 = 8u * b5 + k;
            const uint32_t rbase = 4u * b2;
            typename Backend::Vec x0 = Backend::loadu(buf[rbase + 0u] + off);
            typename Backend::Vec x1 = Backend::loadu(buf[rbase + 1u] + off);
            typename Backend::Vec x2 = Backend::loadu(buf[rbase + 2u] + off);
            typename Backend::Vec x3 = Backend::loadu(buf[rbase + 3u] + off);
            cantor_radix4_fwd(
                gf, x0, x1, x2, x3,
                kCantor11B.tw1[b2], kCantor11B.tw0[2u * b2], kCantor11B.tw0[2u * b2 + 1u]);
            Backend::storeu(buf[rbase + 0u] + off, x0);
            Backend::storeu(buf[rbase + 1u] + off, x1);
            Backend::storeu(buf[rbase + 2u] + off, x2);
            Backend::storeu(buf[rbase + 3u] + off, x3);
        }
    }
}

__attribute__((noinline))
static void cantor_radix8_bottom_block(
    const Gf8Tables &gf,
    uint8_t (*buf)[64],
    uint32_t blk2,
    bool has_top,
    const uint8_t (*lam_T)[64],
    uint32_t top_row,
    const uint8_t *pow_tbl,
    size_t off) noexcept {
    const uint32_t base = 8u * blk2;
    typename Backend::Vec x0 = Backend::loadu(buf[base + 0u] + off);
    typename Backend::Vec x1 = Backend::loadu(buf[base + 1u] + off);
    typename Backend::Vec x2 = Backend::loadu(buf[base + 2u] + off);
    typename Backend::Vec x3 = Backend::loadu(buf[base + 3u] + off);
    typename Backend::Vec x4 = Backend::loadu(buf[base + 4u] + off);
    typename Backend::Vec x5 = Backend::loadu(buf[base + 5u] + off);
    typename Backend::Vec x6 = Backend::loadu(buf[base + 6u] + off);
    typename Backend::Vec x7 = Backend::loadu(buf[base + 7u] + off);
    cantor_radix8_fwd(
        gf, x0, x1, x2, x3, x4, x5, x6, x7,
        kCantor11B.tw2[blk2], kCantor11B.tw1[2u * blk2], kCantor11B.tw1[2u * blk2 + 1u],
        kCantor11B.tw0[4u * blk2 + 0u], kCantor11B.tw0[4u * blk2 + 1u],
        kCantor11B.tw0[4u * blk2 + 2u], kCantor11B.tw0[4u * blk2 + 3u]);
    Backend::storeu(buf[base + 0u] + off, x0);
    Backend::storeu(buf[base + 1u] + off, x1);
    Backend::storeu(buf[base + 2u] + off, x2);
    Backend::storeu(buf[base + 3u] + off, x3);
    Backend::storeu(buf[base + 4u] + off, x4);
    Backend::storeu(buf[base + 5u] + off, x5);
    Backend::storeu(buf[base + 6u] + off, x6);
    Backend::storeu(buf[base + 7u] + off, x7);
    if (has_top) {
        const typename Backend::Vec tv = Backend::loadu(lam_T[top_row] + off);
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t u = 0u; u < 8u; ++u) {
            const typename Backend::Vec cur = Backend::loadu(buf[base + u] + off);
            Backend::storeu(buf[base + u] + off,
                Backend::bit_xor(cur, Backend::mul_const(gf, tv, pow_tbl[base + u])));
        }
    }
}

__attribute__((noinline))
static void cantor_eval_poly_strided2_stripe(
    const Gf8Tables &gf,
    const uint8_t (*lam_T)[64],
    uint32_t base_row,
    uint32_t num,
    uint8_t (*out_T)[64],
    size_t off) noexcept {
    const typename Backend::Vec z = Backend::zero();
    if (num <= 9u) {
        // Pruned M = 8 (8-XOR in-register BasisCvt + 32 single-pass Radix-8 blocks)
        auto ld = [&](uint32_t u) noexcept -> typename Backend::Vec {
            return (u < num) ? Backend::loadu(lam_T[base_row + 2u * u] + off) : z;
        };
        typename Backend::Vec c0 = ld(0u), c1 = ld(1u), c2 = ld(2u), c3 = ld(3u);
        typename Backend::Vec c4 = ld(4u), c5 = ld(5u), c6 = ld(6u), c7 = ld(7u);
        c4 = Backend::bit_xor(c4, c7);
        c3 = Backend::bit_xor(c3, c6);
        c2 = Backend::bit_xor(c2, c5);
        c1 = Backend::bit_xor(c1, c4);
        c2 = Backend::bit_xor(c2, c3);
        c1 = Backend::bit_xor(c1, c2);
        c6 = Backend::bit_xor(c6, c7);
        c5 = Backend::bit_xor(c5, c6);

        Backend::storeu(out_T[248u] + off, c0);
        Backend::storeu(out_T[249u] + off, c1);
        Backend::storeu(out_T[250u] + off, c2);
        Backend::storeu(out_T[251u] + off, c3);
        Backend::storeu(out_T[252u] + off, c4);
        Backend::storeu(out_T[253u] + off, c5);
        Backend::storeu(out_T[254u] + off, c6);
        Backend::storeu(out_T[255u] + off, c7);

        const bool has_top8 = (num == 9u);
        const uint32_t top_row = base_row + 16u;
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t blk2 = 0u; blk2 < 32u; ++blk2) {
            if (blk2 < 31u) {
                BOBCAT_NO_UNROLL_LOOP
                for (uint32_t r = 0u; r < 8u; ++r) {
                    Backend::storeu(out_T[8u * blk2 + r] + off, Backend::loadu(out_T[248u + r] + off));
                }
            }
            cantor_radix8_bottom_block(
                gf, out_T, blk2, has_top8, lam_T, top_row, kCantor11B.omega_pow8, off);
        }
        return;
    }

    if (num <= 17u) {
        // Pruned M = 16 (32-XOR BasisCvt in out_T[240..255] + 16 Stage-3 + Radix-8 groups)
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t u = 0u; u < 16u; ++u) {
            Backend::storeu(out_T[240u + u] + off,
                (u < num) ? Backend::loadu(lam_T[base_row + 2u * u] + off) : z);
        }
        cantor_basis_cvt_16_strided(out_T, 240u, 1u, off);
        const bool has_top16 = (num == 17u);
        const uint32_t top_row = base_row + 32u;

        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t grp = 0u; grp < 16u; ++grp) {
            const uint8_t t3 = kCantor11B.tw3[grp];
            const uint32_t gbase = 16u * grp;
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t r = 0u; r < 8u; ++r) {
                const typename Backend::Vec vlo = Backend::loadu(out_T[240u + r] + off);
                const typename Backend::Vec vhi = Backend::loadu(out_T[248u + r] + off);
                const typename Backend::Vec lo = (t3 != 0u)
                    ? Backend::bit_xor(vlo, Backend::mul_const(gf, vhi, t3))
                    : vlo;
                const typename Backend::Vec hi = Backend::bit_xor(lo, vhi);
                Backend::storeu(out_T[gbase + r] + off, lo);
                Backend::storeu(out_T[gbase + 8u + r] + off, hi);
            }
            cantor_radix8_bottom_block(
                gf, out_T, 2u * grp, has_top16, lam_T, top_row, kCantor11B.omega_pow16, off);
            cantor_radix8_bottom_block(
                gf, out_T, 2u * grp + 1u, has_top16, lam_T, top_row, kCantor11B.omega_pow16, off);
        }
        return;
    }

    if (num <= 33u) {
        // Pruned M = 32 (80-XOR BasisCvt in out_T[224..255] + 8 Radix-4(s=4,3) + Radix-8 groups)
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t u = 0u; u < 32u; ++u) {
            Backend::storeu(out_T[224u + u] + off,
                (u < num) ? Backend::loadu(lam_T[base_row + 2u * u] + off) : z);
        }
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t jj = 32u; jj > 16u; --jj) {
            const uint32_t j = jj - 1u;
            const uint32_t dst = 224u + (j - 15u);
            const uint32_t src = 224u + j;
            Backend::storeu(out_T[dst] + off,
                Backend::bit_xor(Backend::loadu(out_T[dst] + off), Backend::loadu(out_T[src] + off)));
        }
        cantor_basis_cvt_16_strided(out_T, 224u, 1u, off);
        cantor_basis_cvt_16_strided(out_T, 240u, 1u, off);

        const bool has_top32 = (num == 33u);
        const uint32_t top_row = base_row + 64u;

        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t grp = 0u; grp < 8u; ++grp) {
            const uint32_t gbase = 32u * grp;
            const uint8_t t4 = kCantor11B.tw4[grp];
            const uint8_t t3a = kCantor11B.tw3[2u * grp];
            const uint8_t t3b = kCantor11B.tw3[2u * grp + 1u];
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t r = 0u; r < 8u; ++r) {
                typename Backend::Vec q0 = Backend::loadu(out_T[224u + r + 0u] + off);
                typename Backend::Vec q1 = Backend::loadu(out_T[224u + r + 8u] + off);
                typename Backend::Vec q2 = Backend::loadu(out_T[224u + r + 16u] + off);
                typename Backend::Vec q3 = Backend::loadu(out_T[224u + r + 24u] + off);
                cantor_radix4_fwd(gf, q0, q1, q2, q3, t4, t3a, t3b);
                Backend::storeu(out_T[gbase + r + 0u] + off, q0);
                Backend::storeu(out_T[gbase + r + 8u] + off, q1);
                Backend::storeu(out_T[gbase + r + 16u] + off, q2);
                Backend::storeu(out_T[gbase + r + 24u] + off, q3);
            }
            for (uint32_t sub = 0u; sub < 4u; ++sub) {
                cantor_radix8_bottom_block(
                    gf, out_T, 4u * grp + sub, has_top32, lam_T, top_row, kCantor11B.omega_pow32, off);
            }
        }
        return;
    }

    // General M = 256 (num > 33)
    BOBCAT_NO_UNROLL_LOOP
    for (uint32_t u = 0u; u < 256u; ++u) {
        Backend::storeu(out_T[u] + off,
            (u < num) ? Backend::loadu(lam_T[base_row + 2u * u] + off) : z);
    }
    cantor_basis_cvt_and_afft256_fwd_stripe(gf, out_T, off);
}

#if defined(__aarch64__) || defined(_M_ARM64)
__attribute__((noinline))
#endif
static void chien_forney_batch64_stripe_step(
    const Gf8Tables &gf,
    uint32_t j,
    uint8_t xi,
    uint8_t xi2,
    uint8_t pref,
    uint32_t e_max,
    uint32_t num_ev,
    uint32_t num_od,
    uint32_t om_top,
    size_t off,
    Rs1bBatch64Scratch *sc) noexcept {
    const typename Backend::Vec ok_m = Backend::loadu(sc->lane_ok + off);
    if (!Backend::any_nonzero(ok_m)) {
        return;
    }

    typename Backend::Vec ev = Backend::loadu(sc->lam_T[2u * (num_ev - 1u)] + off);
    BOBCAT_NO_UNROLL_LOOP
    for (uint32_t u = num_ev - 1u; u > 0u; --u) {
        ev = Backend::bit_xor(
            Backend::mul_const(gf, ev, xi2),
            Backend::loadu(sc->lam_T[2u * (u - 1u)] + off));
    }

    typename Backend::Vec od = Backend::loadu(sc->lam_T[2u * (num_od - 1u) + 1u] + off);
    BOBCAT_NO_UNROLL_LOOP
    for (uint32_t u = num_od - 1u; u > 0u; --u) {
        od = Backend::bit_xor(
            Backend::mul_const(gf, od, xi2),
            Backend::loadu(sc->lam_T[2u * (u - 1u) + 1u] + off));
    }
    od = Backend::mul_const(gf, od, xi);

    const typename Backend::Vec root_m = Backend::bit_and(ok_m, Backend::cmpeq_mask(ev, od));
    if (!Backend::any_nonzero(root_m)) {
        return;
    }

    apply_forney_batch64_hit(gf, sc, j, off, xi, pref, e_max, om_top, ok_m, root_m, od);
}

#if !defined(__GFNI__) && !defined(BOBCAT_HAS_TU_GFNI)
__attribute__((noinline))
#endif
static void chien_forney_batch64_cantor_run(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    uint32_t e_max,
    uint32_t num_ev,
    uint32_t num_od,
    uint32_t om_top,
    Rs1bBatch64Scratch *sc) noexcept {
    const uint32_t n = plan.n;
    // Zero extra workspace bytes: sc->par_T holds eval_ev and sc->w_om_T holds eval_od!
    BOBCAT_NO_UNROLL_LOOP
    for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
        if (!Backend::any_nonzero(Backend::loadu(sc->lane_ok + off))) {
            continue;
        }
        cantor_eval_poly_strided2_stripe(gf, sc->lam_T, 0u, num_ev, sc->par_T, off);
        cantor_eval_poly_strided2_stripe(gf, sc->lam_T, 1u, num_od, sc->w_om_T, off);

        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t j = 0u; j < n; ++j) {
            const typename Backend::Vec ok_m = Backend::loadu(sc->lane_ok + off);
            if (!Backend::any_nonzero(ok_m)) {
                break;
            }
            const uint8_t xi = plan.xj_inv_aes[j];
            const uint8_t xi2 = plan.xj_inv2_aes[j];
            const uint32_t q = kCantor11B.inv_omega[xi2];
            const typename Backend::Vec ev = Backend::loadu(sc->par_T[q] + off);
            const typename Backend::Vec od = Backend::mul_const(
                gf, Backend::loadu(sc->w_om_T[q] + off), xi);
            const typename Backend::Vec root_m = Backend::bit_and(ok_m, Backend::cmpeq_mask(ev, od));
            if (!Backend::any_nonzero(root_m)) {
                continue;
            }
            apply_forney_batch64_hit(
                gf, sc, j, off, xi, plan.forney_pref_aes[j], e_max, om_top, ok_m, root_m, od);
        }
    }
}

__attribute__((noinline))
static void chien_forney_batch64_phase(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    uint32_t e_max,
    uint32_t deg_lam_max,
    Rs1bBatch64Scratch *sc) noexcept {
    const uint32_t n = plan.n;
    const uint32_t r = plan.r;
    const uint32_t num_ev = (deg_lam_max >> 1u) + 1u;
    const uint32_t num_od = (deg_lam_max + 1u) >> 1u;
    if (num_od == 0u) {
        return;
    }
    const uint32_t om_top = deg_lam_max - 1u;

    bool use_cantor_chien = false;
#if defined(__GFNI__) || defined(BOBCAT_HAS_TU_GFNI)
    use_cantor_chien = (Backend::kVecBytes >= 32u) && (deg_lam_max >= 15u) && (deg_lam_max * n >= 2200u);
#else
    use_cantor_chien = (Backend::kVecBytes >= 16u) &&
        ((Backend::kVecBytes <= 32u)
            ? ((deg_lam_max >= 8u) && (deg_lam_max * n >= 1500u))
            : ((deg_lam_max >= 15u) && (deg_lam_max * n >= 2200u)));
#endif

    if (use_cantor_chien) {
        chien_forney_batch64_cantor_run(gf, plan, e_max, num_ev, num_od, om_top, sc);
    } else {
#if defined(__aarch64__) || defined(_M_ARM64)
        constexpr bool kHornerStep4 = true;
#else
        constexpr bool kHornerStep4 = (Backend::kVecBytes == 64u) || (Backend::kVecBytes == 1u);
#endif
        BOBCAT_NO_UNROLL_LOOP
        for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
            if (!Backend::any_nonzero(Backend::loadu(sc->lane_ok + off))) {
                continue;
            }
            uint32_t j = 0u;
            if constexpr (kHornerStep4) {
                BOBCAT_NO_UNROLL_LOOP
                for (; j + 4u <= n; j += 4u) {
                    const typename Backend::Vec ok_m = Backend::loadu(sc->lane_ok + off);
                    if (!Backend::any_nonzero(ok_m)) {
                        j = n;
                        break;
                    }
                    const uint8_t xi0 = plan.xj_inv_aes[j + 0u], xi1 = plan.xj_inv_aes[j + 1u];
                    const uint8_t xi2 = plan.xj_inv_aes[j + 2u], xi3 = plan.xj_inv_aes[j + 3u];
                    const uint8_t xi2_0 = plan.xj_inv2_aes[j + 0u], xi2_1 = plan.xj_inv2_aes[j + 1u];
                    const uint8_t xi2_2 = plan.xj_inv2_aes[j + 2u], xi2_3 = plan.xj_inv2_aes[j + 3u];

                    const typename Backend::Vec ev_top = Backend::loadu(sc->lam_T[2u * (num_ev - 1u)] + off);
                    typename Backend::Vec ev0 = ev_top, ev1 = ev_top, ev2 = ev_top, ev3 = ev_top;
                    BOBCAT_NO_UNROLL_LOOP
                    for (uint32_t u = num_ev - 1u; u > 0u; --u) {
                        const typename Backend::Vec cu = Backend::loadu(sc->lam_T[2u * (u - 1u)] + off);
                        ev0 = Backend::bit_xor(Backend::mul_const(gf, ev0, xi2_0), cu);
                        ev1 = Backend::bit_xor(Backend::mul_const(gf, ev1, xi2_1), cu);
                        ev2 = Backend::bit_xor(Backend::mul_const(gf, ev2, xi2_2), cu);
                        ev3 = Backend::bit_xor(Backend::mul_const(gf, ev3, xi2_3), cu);
                    }

                    const typename Backend::Vec od_top = Backend::loadu(sc->lam_T[2u * (num_od - 1u) + 1u] + off);
                    typename Backend::Vec od0 = od_top, od1 = od_top, od2 = od_top, od3 = od_top;
                    BOBCAT_NO_UNROLL_LOOP
                    for (uint32_t u = num_od - 1u; u > 0u; --u) {
                        const typename Backend::Vec cu = Backend::loadu(sc->lam_T[2u * (u - 1u) + 1u] + off);
                        od0 = Backend::bit_xor(Backend::mul_const(gf, od0, xi2_0), cu);
                        od1 = Backend::bit_xor(Backend::mul_const(gf, od1, xi2_1), cu);
                        od2 = Backend::bit_xor(Backend::mul_const(gf, od2, xi2_2), cu);
                        od3 = Backend::bit_xor(Backend::mul_const(gf, od3, xi2_3), cu);
                    }
                    od0 = Backend::mul_const(gf, od0, xi0);
                    od1 = Backend::mul_const(gf, od1, xi1);
                    od2 = Backend::mul_const(gf, od2, xi2);
                    od3 = Backend::mul_const(gf, od3, xi3);

                    const typename Backend::Vec m0 = Backend::cmpeq_mask(ev0, od0);
                    const typename Backend::Vec m1 = Backend::cmpeq_mask(ev1, od1);
                    const typename Backend::Vec m2 = Backend::cmpeq_mask(ev2, od2);
                    const typename Backend::Vec m3 = Backend::cmpeq_mask(ev3, od3);
                    const typename Backend::Vec any_m = Backend::bit_and(
                        ok_m, Backend::bit_or(Backend::bit_or(m0, m1), Backend::bit_or(m2, m3)));
                    if (!Backend::any_nonzero(any_m)) {
                        continue;
                    }
                    // Stage hit masks and odd evaluations in dead caller scratch sc->par_T[0..7] (zero stack spills)
                    Backend::storeu(sc->par_T[0] + off, m0);
                    Backend::storeu(sc->par_T[1] + off, m1);
                    Backend::storeu(sc->par_T[2] + off, m2);
                    Backend::storeu(sc->par_T[3] + off, m3);
                    Backend::storeu(sc->par_T[4] + off, od0);
                    Backend::storeu(sc->par_T[5] + off, od1);
                    Backend::storeu(sc->par_T[6] + off, od2);
                    Backend::storeu(sc->par_T[7] + off, od3);
                    BOBCAT_NO_UNROLL_LOOP
                    for (uint32_t k = 0u; k < 4u; ++k) {
                        const typename Backend::Vec cur_ok = Backend::loadu(sc->lane_ok + off);
                        const typename Backend::Vec rk = Backend::bit_and(cur_ok, Backend::loadu(sc->par_T[k] + off));
                        if (Backend::any_nonzero(rk)) {
                            apply_forney_batch64_hit(
                                gf, sc, j + k, off,
                                plan.xj_inv_aes[j + k], plan.forney_pref_aes[j + k],
                                e_max, om_top, cur_ok, rk, Backend::loadu(sc->par_T[4u + k] + off));
                        }
                    }
                }
            } else {
                // 2-position Horner for 16-register non-GFNI x86-64 (AVX2 / SSSE3)
                BOBCAT_NO_UNROLL_LOOP
                for (; j + 2u <= n; j += 2u) {
                    const typename Backend::Vec ok_m = Backend::loadu(sc->lane_ok + off);
                    if (!Backend::any_nonzero(ok_m)) {
                        j = n;
                        break;
                    }
                    const uint8_t xi0 = plan.xj_inv_aes[j + 0u], xi1 = plan.xj_inv_aes[j + 1u];
                    const uint8_t xi2_0 = plan.xj_inv2_aes[j + 0u], xi2_1 = plan.xj_inv2_aes[j + 1u];

                    const typename Backend::Vec ev_top = Backend::loadu(sc->lam_T[2u * (num_ev - 1u)] + off);
                    typename Backend::Vec ev0 = ev_top, ev1 = ev_top;
                    BOBCAT_NO_UNROLL_LOOP
                    for (uint32_t u = num_ev - 1u; u > 0u; --u) {
                        const typename Backend::Vec cu = Backend::loadu(sc->lam_T[2u * (u - 1u)] + off);
                        ev0 = Backend::bit_xor(Backend::mul_const(gf, ev0, xi2_0), cu);
                        ev1 = Backend::bit_xor(Backend::mul_const(gf, ev1, xi2_1), cu);
                    }

                    const typename Backend::Vec od_top = Backend::loadu(sc->lam_T[2u * (num_od - 1u) + 1u] + off);
                    typename Backend::Vec od0 = od_top, od1 = od_top;
                    BOBCAT_NO_UNROLL_LOOP
                    for (uint32_t u = num_od - 1u; u > 0u; --u) {
                        const typename Backend::Vec cu = Backend::loadu(sc->lam_T[2u * (u - 1u) + 1u] + off);
                        od0 = Backend::bit_xor(Backend::mul_const(gf, od0, xi2_0), cu);
                        od1 = Backend::bit_xor(Backend::mul_const(gf, od1, xi2_1), cu);
                    }
                    od0 = Backend::mul_const(gf, od0, xi0);
                    od1 = Backend::mul_const(gf, od1, xi1);

                    const typename Backend::Vec m0 = Backend::cmpeq_mask(ev0, od0);
                    const typename Backend::Vec m1 = Backend::cmpeq_mask(ev1, od1);
                    if (!Backend::any_nonzero(Backend::bit_and(ok_m, Backend::bit_or(m0, m1)))) {
                        continue;
                    }
                    Backend::storeu(sc->par_T[0] + off, m0);
                    Backend::storeu(sc->par_T[1] + off, m1);
                    Backend::storeu(sc->par_T[4] + off, od0);
                    Backend::storeu(sc->par_T[5] + off, od1);
                    BOBCAT_NO_UNROLL_LOOP
                    for (uint32_t k = 0u; k < 2u; ++k) {
                        const typename Backend::Vec cur_ok = Backend::loadu(sc->lane_ok + off);
                        const typename Backend::Vec rk = Backend::bit_and(cur_ok, Backend::loadu(sc->par_T[k] + off));
                        if (Backend::any_nonzero(rk)) {
                            apply_forney_batch64_hit(
                                gf, sc, j + k, off,
                                plan.xj_inv_aes[j + k], plan.forney_pref_aes[j + k],
                                e_max, om_top, cur_ok, rk, Backend::loadu(sc->par_T[4u + k] + off));
                        }
                    }
                }
            }
            BOBCAT_NO_UNROLL_LOOP
            for (; j < n; ++j) {
                chien_forney_batch64_stripe_step(
                    gf, j, plan.xj_inv_aes[j], plan.xj_inv2_aes[j], plan.forney_pref_aes[j],
                    e_max, num_ev, num_od, om_top, off, sc);
            }
        }
    }

    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < 64u; ++l) {
        if (sc->lane_ok[l] == 0u) {
            continue;
        }
        const uint32_t el = sc->e_cnt[l];
        const uint32_t ll = sc->l_deg[l];
        if (sc->roots_cnt[l] != (ll + el) ||
            sc->er_roots_cnt[l] != el ||
            (2u * static_cast<uint32_t>(sc->chg_out_cnt[l]) + el > r)) {
            sc->lane_ok[l] = 0u;
        }
    }
}

static void decode_batch64_core_from_sgamma(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    uint32_t e_min,
    uint32_t e_max,
    Rs1bBatch64Scratch *sc) noexcept {
    ribm_batch64_phase(gf, plan, e_min, e_max, sc);
    const uint32_t deg_lam_max = gamma_mul_c_batch64_phase(gf, plan, e_max, sc);
    chien_forney_batch64_phase(gf, plan, e_max, deg_lam_max, sc);
}

// Multi-root-parallel 64-lane transposed Horner syndrome calculator (8-way on AVX-512, 4/2/1-way elsewhere)
__attribute__((noinline))
static bool compute_batch64_syndromes_cantor_run(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    Rs1bBatch64Scratch *sc,
    bool store_syn) noexcept {
    const uint32_t n = plan.n;
    const uint32_t r = plan.r;
    bool any_nz = false;
    const typename Backend::Vec z = Backend::zero();
    BOBCAT_NO_UNROLL_LOOP
    for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
        const typename Backend::Vec act = Backend::loadu(sc->active_mask + off);
        if (!Backend::any_nonzero(act)) {
            if (store_syn) {
                BOBCAT_NO_UNROLL_LOOP
                for (uint32_t i = 0u; i < r; ++i) {
                    Backend::storeu(sc->syn_T[i] + off, z);
                }
            }
            continue;
        }
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t d = 0u; d < n; ++d) {
            Backend::storeu(sc->par_T[d] + off,
                Backend::bit_and(act, Backend::loadu(sc->rx_T[n - 1u - d] + off)));
        }
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t d = n; d < 256u; ++d) {
            Backend::storeu(sc->par_T[d] + off, z);
        }
        cantor_basis_cvt_and_afft256_fwd_stripe(gf, sc->par_T, off);

        typename Backend::Vec acc_or = z;
        BOBCAT_NO_UNROLL_LOOP
        for (uint32_t i = 0u; i < r; ++i) {
            const uint32_t u = kCantor11B.inv_omega[plan.roots1_aes[i]];
            const typename Backend::Vec sv = Backend::loadu(sc->par_T[u] + off);
            if (store_syn) {
                Backend::storeu(sc->syn_T[i] + off, sv);
            }
            acc_or = Backend::bit_or(acc_or, sv);
        }
        if (Backend::any_nonzero(acc_or)) {
            any_nz = true;
            if (!store_syn) {
                return true;
            }
        }
    }
    return any_nz;
}

static bool compute_batch64_syndromes(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    Rs1bBatch64Scratch *sc,
    bool store_syn) noexcept {
    const uint32_t n = plan.n;
    const uint32_t r = plan.r;
    bool any_nz = false;

    bool use_cantor_syn = false;
#if defined(__GFNI__) || defined(BOBCAT_HAS_TU_GFNI)
    use_cantor_syn = (Backend::kVecBytes >= 32u) && (r >= 20u) && (n >= 128u);
#else
    use_cantor_syn = (Backend::kVecBytes >= 16u) && (r * n >= 3600u);
#endif

    if (use_cantor_syn) {
        return compute_batch64_syndromes_cantor_run(gf, plan, sc, store_syn);
    }

    BOBCAT_NO_UNROLL_LOOP
    for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
        const typename Backend::Vec act = Backend::loadu(sc->active_mask + off);
        uint32_t i = 0u;

        if constexpr (Backend::kVecBytes == 64u) {
            for (; i + 8u <= r; i += 8u) {
                const uint8_t rt0 = plan.roots1_aes[i];
                const uint8_t rt1 = plan.roots1_aes[i + 1u];
                const uint8_t rt2 = plan.roots1_aes[i + 2u];
                const uint8_t rt3 = plan.roots1_aes[i + 3u];
                const uint8_t rt4 = plan.roots1_aes[i + 4u];
                const uint8_t rt5 = plan.roots1_aes[i + 5u];
                const uint8_t rt6 = plan.roots1_aes[i + 6u];
                const uint8_t rt7 = plan.roots1_aes[i + 7u];

                const typename Backend::Vec y0 = Backend::loadu(sc->rx_T[0] + off);
                typename Backend::Vec a0 = y0, a1 = y0, a2 = y0, a3 = y0;
                typename Backend::Vec a4 = y0, a5 = y0, a6 = y0, a7 = y0;

                BOBCAT_NO_UNROLL_LOOP
                for (uint32_t j = 1u; j < n; ++j) {
                    const typename Backend::Vec yj = Backend::loadu(sc->rx_T[j] + off);
                    a0 = Backend::bit_xor(Backend::mul_const(gf, a0, rt0), yj);
                    a1 = Backend::bit_xor(Backend::mul_const(gf, a1, rt1), yj);
                    a2 = Backend::bit_xor(Backend::mul_const(gf, a2, rt2), yj);
                    a3 = Backend::bit_xor(Backend::mul_const(gf, a3, rt3), yj);
                    a4 = Backend::bit_xor(Backend::mul_const(gf, a4, rt4), yj);
                    a5 = Backend::bit_xor(Backend::mul_const(gf, a5, rt5), yj);
                    a6 = Backend::bit_xor(Backend::mul_const(gf, a6, rt6), yj);
                    a7 = Backend::bit_xor(Backend::mul_const(gf, a7, rt7), yj);
                }

                a0 = Backend::bit_and(act, a0); a1 = Backend::bit_and(act, a1);
                a2 = Backend::bit_and(act, a2); a3 = Backend::bit_and(act, a3);
                a4 = Backend::bit_and(act, a4); a5 = Backend::bit_and(act, a5);
                a6 = Backend::bit_and(act, a6); a7 = Backend::bit_and(act, a7);

                if (store_syn) {
                    Backend::storeu(sc->syn_T[i] + off, a0);
                    Backend::storeu(sc->syn_T[i + 1u] + off, a1);
                    Backend::storeu(sc->syn_T[i + 2u] + off, a2);
                    Backend::storeu(sc->syn_T[i + 3u] + off, a3);
                    Backend::storeu(sc->syn_T[i + 4u] + off, a4);
                    Backend::storeu(sc->syn_T[i + 5u] + off, a5);
                    Backend::storeu(sc->syn_T[i + 6u] + off, a6);
                    Backend::storeu(sc->syn_T[i + 7u] + off, a7);
                }
                const typename Backend::Vec o03 = Backend::bit_or(Backend::bit_or(a0, a1), Backend::bit_or(a2, a3));
                const typename Backend::Vec o47 = Backend::bit_or(Backend::bit_or(a4, a5), Backend::bit_or(a6, a7));
                if (Backend::any_nonzero(Backend::bit_or(o03, o47))) {
                    any_nz = true;
                    if (!store_syn) {
                        return true;
                    }
                }
            }
        }

        if constexpr (Backend::kVecBytes >= 32u) {
        for (; i + 4u <= r; i += 4u) {
            const uint8_t rt0 = plan.roots1_aes[i];
            const uint8_t rt1 = plan.roots1_aes[i + 1u];
            const uint8_t rt2 = plan.roots1_aes[i + 2u];
            const uint8_t rt3 = plan.roots1_aes[i + 3u];

            const typename Backend::Vec y0 = Backend::loadu(sc->rx_T[0] + off);
            typename Backend::Vec a0 = y0, a1 = y0, a2 = y0, a3 = y0;

            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t j = 1u; j < n; ++j) {
                const typename Backend::Vec yj = Backend::loadu(sc->rx_T[j] + off);
                a0 = Backend::bit_xor(Backend::mul_const(gf, a0, rt0), yj);
                a1 = Backend::bit_xor(Backend::mul_const(gf, a1, rt1), yj);
                a2 = Backend::bit_xor(Backend::mul_const(gf, a2, rt2), yj);
                a3 = Backend::bit_xor(Backend::mul_const(gf, a3, rt3), yj);
            }

            a0 = Backend::bit_and(act, a0); a1 = Backend::bit_and(act, a1);
            a2 = Backend::bit_and(act, a2); a3 = Backend::bit_and(act, a3);

            if (store_syn) {
                Backend::storeu(sc->syn_T[i] + off, a0);
                Backend::storeu(sc->syn_T[i + 1u] + off, a1);
                Backend::storeu(sc->syn_T[i + 2u] + off, a2);
                Backend::storeu(sc->syn_T[i + 3u] + off, a3);
            }
            const typename Backend::Vec any4 = Backend::bit_or(Backend::bit_or(a0, a1), Backend::bit_or(a2, a3));
            if (Backend::any_nonzero(any4)) {
                any_nz = true;
                if (!store_syn) {
                    return true;
                }
            }
        }

        }
        for (; i + 2u <= r; i += 2u) {
            const uint8_t rt0 = plan.roots1_aes[i];
            const uint8_t rt1 = plan.roots1_aes[i + 1u];
            const typename Backend::Vec y0 = Backend::loadu(sc->rx_T[0] + off);
            typename Backend::Vec a0 = y0, a1 = y0;
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t j = 1u; j < n; ++j) {
                const typename Backend::Vec yj = Backend::loadu(sc->rx_T[j] + off);
                a0 = Backend::bit_xor(Backend::mul_const(gf, a0, rt0), yj);
                a1 = Backend::bit_xor(Backend::mul_const(gf, a1, rt1), yj);
            }
            a0 = Backend::bit_and(act, a0);
            a1 = Backend::bit_and(act, a1);
            if (store_syn) {
                Backend::storeu(sc->syn_T[i] + off, a0);
                Backend::storeu(sc->syn_T[i + 1u] + off, a1);
            }
            if (Backend::any_nonzero(Backend::bit_or(a0, a1))) {
                any_nz = true;
                if (!store_syn) {
                    return true;
                }
            }
        }

        for (; i < r; ++i) {
            const uint8_t rt0 = plan.roots1_aes[i];
            typename Backend::Vec a0 = Backend::loadu(sc->rx_T[0] + off);
            BOBCAT_NO_UNROLL_LOOP
            for (uint32_t j = 1u; j < n; ++j) {
                const typename Backend::Vec yj = Backend::loadu(sc->rx_T[j] + off);
                a0 = Backend::bit_xor(Backend::mul_const(gf, a0, rt0), yj);
            }
            a0 = Backend::bit_and(act, a0);
            if (store_syn) {
                Backend::storeu(sc->syn_T[i] + off, a0);
            }
            if (Backend::any_nonzero(a0)) {
                any_nz = true;
                if (!store_syn) {
                    return true;
                }
            }
        }
    }
    return any_nz;
}

static bool decode_batch64_aes_impl(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    size_t lanes,
    bool has_erasures,
    Rs1bBatch64Scratch *sc) noexcept {
    const uint32_t n = plan.n;
    const uint32_t k = plan.k;
    const uint32_t r = plan.r;

    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < 64u; ++l) {
        sc->active_mask[l] = (static_cast<uint8_t>(l) < static_cast<uint8_t>(lanes)) ? 0xFFu : 0x00u;
        sc->e_cnt[l] = 0u;
        sc->lane_ok[l] = 0u;
    }

    uint32_t e_min = 0u;
    uint32_t e_max = 0u;
    if (has_erasures) {
        e_min = 255u;
        BOBCAT_NO_AUTOVEC_LOOP
        for (size_t l = 0u; l < lanes; ++l) {
            uint32_t cnt = 0u;
            for (uint32_t j = 0u; j < n; ++j) {
                if (sc->er_T[j][l] != 0u) {
                    ++cnt;
                }
            }
            if (cnt > r) {
                return false;
            }
            sc->e_cnt[l] = static_cast<uint8_t>(cnt);
            if (cnt < e_min) {
                e_min = cnt;
            }
            if (cnt > e_max) {
                e_max = cnt;
            }
        }
        if (lanes == 0u) {
            e_min = 0u;
        }
    }

    const bool any_syn_nz = compute_batch64_syndromes(gf, plan, sc, /*store_syn=*/true);
    if (!any_syn_nz) {
        BOBCAT_NO_AUTOVEC_LOOP
        for (size_t l = 0u; l < 64u; ++l) {
            sc->chg_out_cnt[l] = 0u;
            sc->tot_chg_cnt[l] = 0u;
            sc->lane_ok[l] = sc->active_mask[l];
        }
        return true;
    }

    for (uint32_t u = 0u; u <= e_max + 1u && u < 256u; ++u) {
        memset(sc->gam_T[u], 0, 64u);
    }
    memset(sc->gam_T[0], 1, 64u);
    memcpy(sc->sgam_T, sc->syn_T, static_cast<size_t>(r) * 64u);

    if (e_max > 0u) {
        for (uint32_t j = 0u; j < n; ++j) {
            const uint8_t xj = plan.xj_aes[j];
            bool any_er_j = false;
            BOBCAT_NO_AUTOVEC_LOOP
            for (size_t l = 0u; l < lanes; ++l) {
                if (sc->er_T[j][l] != 0u) {
                    any_er_j = true;
                    break;
                }
            }
            if (!any_er_j) {
                continue;
            }
            BOBCAT_NO_UNROLL_LOOP
    for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
                const typename Backend::Vec er_m =
                    Backend::bit_and(Backend::loadu(sc->active_mask + off), Backend::loadu(sc->er_T[j] + off));
                if (!Backend::any_nonzero(er_m)) {
                    continue;
                }
                BOBCAT_NO_UNROLL_LOOP
                for (uint32_t u = e_max; u >= 1u; --u) {
                    const typename Backend::Vec g_cur = Backend::loadu(sc->gam_T[u] + off);
                    const typename Backend::Vec g_prv = Backend::loadu(sc->gam_T[u - 1u] + off);
                    const typename Backend::Vec g_upd = Backend::bit_xor(g_cur, Backend::mul_const(gf, g_prv, xj));
                    Backend::storeu(sc->gam_T[u] + off, Backend::blend(er_m, g_cur, g_upd));
                }
                BOBCAT_NO_UNROLL_LOOP
                for (uint32_t idx = r - 1u; idx >= 1u; --idx) {
                    const typename Backend::Vec s_cur = Backend::loadu(sc->sgam_T[idx] + off);
                    const typename Backend::Vec s_prv = Backend::loadu(sc->sgam_T[idx - 1u] + off);
                    const typename Backend::Vec s_upd = Backend::bit_xor(s_cur, Backend::mul_const(gf, s_prv, xj));
                    Backend::storeu(sc->sgam_T[idx] + off, Backend::blend(er_m, s_cur, s_upd));
                }
            }
        }
    }

    decode_batch64_core_from_sgamma(gf, plan, e_min, e_max, sc);

    encode_batch64_aes_impl(gf, plan, lanes, sc);
    for (uint32_t i = 0u; i < r; ++i) {
        BOBCAT_NO_UNROLL_LOOP
        for (size_t off = 0u; off < 64u; off += Backend::kVecBytes) {
            const typename Backend::Vec ok_v = Backend::loadu(sc->lane_ok + off);
            const typename Backend::Vec eq_v =
                Backend::cmpeq_mask(Backend::loadu(sc->rx_T[k + i] + off), Backend::loadu(sc->par_T[i] + off));
            Backend::storeu(sc->lane_ok + off, Backend::bit_and(ok_v, eq_v));
        }
    }

    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < lanes; ++l) {
        if (sc->lane_ok[l] == 0u) {
            return false;
        }
    }

    return true;
}

static void decode_gmd64_from_sgamma_aes_impl(
    const Gf8Tables &gf,
    const Rs1bPlan &plan,
    uint32_t e_max,
    Rs1bBatch64Scratch *sc) noexcept {
    uint32_t e_min = 255u;
    BOBCAT_NO_AUTOVEC_LOOP
    for (size_t l = 0u; l < 64u; ++l) {
        sc->active_mask[l] = 0xFFu;
        if (sc->e_cnt[l] < e_min) {
            e_min = sc->e_cnt[l];
        }
    }
    if (e_min > plan.r) {
        memset(sc->lane_ok, 0, 64u);
        return;
    }
    decode_batch64_core_from_sgamma(gf, plan, e_min, e_max, sc);
}
