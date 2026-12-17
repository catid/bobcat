/*
 * Bobcat (BOBCAT_1.0) — Exhaustive GF(2^8)/CCSDS-dual isomorphism, riBM step oracle & libfec/libcorrect parity
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "rs1b/field.hpp"
#include "rs1b/kernels.hpp"
#include "../verify/prng_sha256.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace {

static uint8_t ref_gf_mul_poly(uint8_t a, uint8_t b, uint32_t poly) noexcept {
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
            x ^= poly;
        }
    }
    return static_cast<uint8_t>(res & 0xFFu);
}

// Explicit CCSDS Berlekamp dual-basis forward map (Section 3.2: bit j = Tr(x * alpha^(117*(7-j))) in 0x187)
static void build_ref_ccsds_taltab(uint8_t taltab[256], uint8_t tal1tab[256]) noexcept {
    uint8_t exp187[512];
    uint8_t cur = 1u;
    for (uint32_t i = 0u; i < 512u; ++i) {
        exp187[i] = cur;
        cur = ref_gf_mul_poly(cur, 0x02u, 0x187u);
    }
    auto trace187 = [&](uint8_t z) noexcept -> uint32_t {
        // Tr(z) = sum_{s=0}^7 z^(2^s) in GF(2^8)/0x187
        uint8_t acc = 0u;
        uint8_t p = z;
        for (uint32_t s = 0u; s < 8u; ++s) {
            acc ^= p;
            p = ref_gf_mul_poly(p, p, 0x187u);
        }
        return static_cast<uint32_t>(acc & 1u);
    };

    for (uint32_t x = 0u; x < 256u; ++x) {
        uint8_t dual = 0u;
        for (uint32_t j = 0u; j < 8u; ++j) {
            const uint32_t e = (117u * (7u - j)) % 255u;
            const uint8_t prod = ref_gf_mul_poly(static_cast<uint8_t>(x), exp187[e], 0x187u);
            dual |= static_cast<uint8_t>(trace187(prod) << j);
        }
        taltab[x] = dual;
        tal1tab[dual] = static_cast<uint8_t>(x);
    }
}

// Clean-room Phil Karn libfec / quiet libcorrect reference RS codec over arbitrary poly
struct RefRsCodec {
    uint32_t poly;
    uint32_t fcr;
    uint32_t prim;
    uint32_t n;
    uint32_t k;
    uint32_t r;
    bool ccsds_dual;
    uint8_t exp_t[512];
    uint8_t log_t[256];
    uint8_t gen[256]; // monic: x^r + gen[0]*x^(r-1) + ... + gen[r-1]
    uint8_t taltab[256];
    uint8_t tal1tab[256];

    void init(uint32_t poly_in, uint32_t fcr_in, uint32_t prim_in, uint32_t n_in, uint32_t k_in, bool dual_in) noexcept {
        poly = poly_in;
        fcr = fcr_in;
        prim = prim_in;
        n = n_in;
        k = k_in;
        r = n_in - k_in;
        ccsds_dual = dual_in;

        uint8_t c = 1u;
        for (uint32_t i = 0u; i < 512u; ++i) {
            exp_t[i] = c;
            c = ref_gf_mul_poly(c, 0x02u, poly);
        }
        log_t[0] = 0u;
        for (uint32_t i = 0u; i < 255u; ++i) {
            log_t[exp_t[i]] = static_cast<uint8_t>(i);
        }
        build_ref_ccsds_taltab(taltab, tal1tab);

        uint8_t gtmp[256] = {};
        gtmp[0] = 1u;
        for (uint32_t i = 0u; i < r; ++i) {
            const uint8_t root = exp_t[((fcr + i) * prim) % 255u];
            for (uint32_t j = i + 1u; j >= 1u; --j) {
                gtmp[j] ^= mul(gtmp[j - 1u], root);
            }
        }
        for (uint32_t i = 0u; i < r; ++i) {
            gen[i] = gtmp[i + 1u];
        }
    }

    uint8_t mul(uint8_t a, uint8_t b) const noexcept {
        if (a == 0u || b == 0u) {
            return 0u;
        }
        return exp_t[static_cast<uint32_t>(log_t[a]) + static_cast<uint32_t>(log_t[b])];
    }

    uint8_t div_nz(uint8_t a, uint8_t b) const noexcept {
        if (a == 0u) {
            return 0u;
        }
        return exp_t[static_cast<uint32_t>(log_t[a]) + 255u - static_cast<uint32_t>(log_t[b])];
    }

    void encode(const uint8_t *msg_wire, uint8_t *cw_wire) const noexcept {
        uint8_t m_conv[256];
        for (uint32_t j = 0u; j < k; ++j) {
            m_conv[j] = ccsds_dual ? tal1tab[msg_wire[j]] : msg_wire[j];
        }
        uint8_t rem[256] = {};
        for (uint32_t j = 0u; j < k; ++j) {
            const uint8_t fb = static_cast<uint8_t>(m_conv[j] ^ rem[0]);
            for (uint32_t i = 0u; i + 1u < r; ++i) {
                rem[i] = static_cast<uint8_t>(rem[i + 1u] ^ mul(fb, gen[i]));
            }
            rem[r - 1u] = mul(fb, gen[r - 1u]);
        }
        std::memcpy(cw_wire, msg_wire, k);
        for (uint32_t i = 0u; i < r; ++i) {
            cw_wire[k + i] = ccsds_dual ? taltab[rem[i]] : rem[i];
        }
    }
};

// Section 3.2 item 3 Scalar BM Oracle in AES 0x11B for step-by-step comparison with 49-byte riBM
static void run_step_by_step_ribm_oracle_audit() {
    const bobcat::rs1b::Gf8Tables &gf = bobcat::rs1b::gf8_tables();
    auto mul = [&](uint8_t a, uint8_t b) noexcept { return bobcat::rs1b::aes_mul_scalar(gf, a, b); };
    auto div = [&](uint8_t a, uint8_t b) noexcept { return bobcat::rs1b::aes_div_scalar(gf, a, b); };

    bobcat::test_util::SplitMix64 rng(0xB0BCA71B001ULL);

    for (uint32_t tc = 0u; tc < 2000u; ++tc) {
        const uint32_t r = 1u + static_cast<uint32_t>(rng.next() % 32u);
        const uint32_t e = static_cast<uint32_t>(rng.next() % (r + 1u));
        uint8_t S_orig[32] = {};
        if ((tc % 17u) != 0u) {
            for (uint32_t i = 0u; i < r; ++i) {
                S_orig[i] = static_cast<uint8_t>(rng.next() & 0xFFu);
            }
        }

        // Build random distinct erasure locator Gamma(z) of degree e
        uint8_t Gamma[33] = {};
        Gamma[0] = 1u;
        uint8_t used[256] = {};
        for (uint32_t u = 0u; u < e; ++u) {
            uint8_t xj = 0u;
            do {
                xj = static_cast<uint8_t>(1u + (rng.next() % 254u));
            } while (used[xj] != 0u);
            used[xj] = 1u;
            for (uint32_t k = u + 1u; k >= 1u; --k) {
                Gamma[k] ^= mul(Gamma[k - 1u], xj);
            }
        }

        // S_gamma = (S_orig * Gamma) mod z^r
        uint8_t S_gamma[32] = {};
        for (uint32_t i = 0u; i < r; ++i) {
            for (uint32_t u = 0u; u <= e && i + u < r; ++u) {
                S_gamma[i + u] ^= mul(S_orig[i], Gamma[u]);
            }
        }

        // Scalar BM state (Section 3.2 item 3)
        const uint32_t M = r - e;
        uint8_t C_ref[33] = {};
        uint8_t B_ref[33] = {};
        C_ref[0] = 1u;
        B_ref[0] = 1u;
        uint32_t L_ref = 0u;
        uint32_t m_ref = 1u;
        uint8_t b_ref = 1u;

        // 49-byte riBM state
        uint8_t V[49] = {};
        uint8_t W[49] = {};
        for (uint32_t k = 0u; k < r; ++k) {
            V[k] = S_gamma[k];
            if (k > 0u) {
                W[k] = S_gamma[k - 1u];
            }
        }
        V[32] = 1u;
        W[33] = 1u;
        uint32_t L_got = 0u;
        uint8_t b_got = 1u;

        for (uint32_t i = 0u; i < M; ++i) {
            // 1. Scalar BM step i
            uint8_t d_ref = S_gamma[e + i];
            for (uint32_t j = 1u; j <= L_ref; ++j) {
                d_ref ^= mul(C_ref[j], S_gamma[e + i - j]);
            }
            if (d_ref == 0u) {
                ++m_ref;
            } else {
                uint8_t old_C[33];
                std::memcpy(old_C, C_ref, sizeof(old_C));
                const uint8_t scale = div(d_ref, b_ref);
                for (uint32_t j = 0u; j + m_ref <= M; ++j) {
                    C_ref[j + m_ref] ^= mul(scale, B_ref[j]);
                }
                if (2u * L_ref <= i) {
                    L_ref = i + 1u - L_ref;
                    std::memcpy(B_ref, old_C, sizeof(B_ref));
                    b_ref = d_ref;
                    m_ref = 1u;
                } else {
                    ++m_ref;
                }
            }

            // 2. 49-byte riBM step i
            const uint8_t d_got = V[e + i];
            uint8_t V_next[49];
            for (uint32_t idx = 0u; idx < 49u; ++idx) {
                V_next[idx] = static_cast<uint8_t>(mul(b_got, V[idx]) ^ mul(d_got, W[idx]));
            }
            const bool swap = (d_got != 0u) && (2u * L_got <= i);
            const uint8_t *W_base = swap ? V : W;
            if (swap) {
                L_got = i + 1u - L_got;
                b_got = d_got;
            }
            uint8_t W_next[49] = {};
            for (uint32_t k = 1u; k < r; ++k) {
                W_next[k] = W_base[k - 1u];
            }
            for (uint32_t j = 1u; j < 17u; ++j) {
                W_next[32u + j] = W_base[32u + j - 1u];
            }
            std::memcpy(V, V_next, sizeof(V));
            std::memcpy(W, W_next, sizeof(W));

            // Compare normalized (L, C, Omega) at THIS iteration!
            if (L_ref != L_got) {
                std::fprintf(stderr, "riBM L mismatch at tc=%u i=%u\n", tc, i);
                std::abort();
            }
            if (L_ref <= 16u) {
                const uint8_t c0 = V[32];
                if (c0 == 0u) {
                    std::fprintf(stderr, "riBM zero c0 at tc=%u i=%u\n", tc, i);
                    std::abort();
                }
                for (uint32_t j = 0u; j <= L_ref; ++j) {
                    if (div(V[32u + j], c0) != C_ref[j]) {
                        std::fprintf(stderr, "riBM C[%u] mismatch at tc=%u i=%u\n", j, tc, i);
                        std::abort();
                    }
                }
                // Compute reference Omega_i = (S_orig * Gamma * C_ref) mod z^r
                uint8_t Lam_ref[65] = {};
                for (uint32_t u = 0u; u <= e; ++u) {
                    for (uint32_t v = 0u; v <= L_ref; ++v) {
                        Lam_ref[u + v] ^= mul(Gamma[u], C_ref[v]);
                    }
                }
                uint8_t Om_ref[32] = {};
                for (uint32_t a = 0u; a < r; ++a) {
                    for (uint32_t b = 0u; b <= e + L_ref && a + b < r; ++b) {
                        Om_ref[a + b] ^= mul(S_orig[a], Lam_ref[b]);
                    }
                }
                for (uint32_t k = 0u; k < r; ++k) {
                    if (div(V[k], c0) != Om_ref[k]) {
                        std::fprintf(stderr, "riBM Omega[%u] mismatch at tc=%u i=%u\n", k, tc, i);
                        std::abort();
                    }
                }
            }
        }
    }
}

} // namespace

int main() {
    const bobcat::rs1b::Gf8Tables &gf = bobcat::rs1b::gf8_tables();

    // 1. Verify CCSDS Tal tables match Section 3.2 conventional unit columns {7b af 99 fa 86 ec ef 8d}
    uint8_t taltab[256], tal1tab[256];
    build_ref_ccsds_taltab(taltab, tal1tab);
    static const uint8_t kTalUnitCols[8] = { 0x7bu, 0xafu, 0x99u, 0xfau, 0x86u, 0xecu, 0xefu, 0x8du };
    for (uint32_t bit = 0u; bit < 8u; ++bit) {
        CHECK(taltab[1u << bit] == kTalUnitCols[bit]);
    }
    CHECK(taltab[0x01] == 0x7bu);
    CHECK(taltab[0x02] == 0xafu);

    // 2. Exhaustively verify all 4 x 65,536 = 262,144 ordered products across every active ISA's map_basis!
    static const uint32_t kPolys[4] = { 0x11Du, 0x12Du, 0x187u, 0x187u };
    uint8_t all256[256];
    for (uint32_t x = 0u; x < 256u; ++x) {
        all256[x] = static_cast<uint8_t>(x);
    }

    for (uint32_t isa = BOBCAT_ISA_AUTO; isa <= BOBCAT_ISA_NEON; ++isa) {
        bobcat_context_t ctx{};
        if (bobcat_context_init(&ctx, sizeof(ctx), static_cast<bobcat_isa_t>(isa), 0u) != BOBCAT_OK) {
            continue;
        }
        const bobcat::rs1b::Rs1bKernelTable *kt = bobcat::rs1b::select_rs1b_kernels(ctx.active_isa);
        CHECK(kt != nullptr);

        for (uint32_t rep = 0u; rep < 4u; ++rep) {
            uint8_t to_aes[256] = {};
            uint8_t roundtrip[256] = {};
            kt->map_basis(gf, all256, to_aes, 256u, rep, /*to_aes=*/true);
            kt->map_basis(gf, to_aes, roundtrip, 256u, rep, /*to_aes=*/false);
            CHECK(std::memcmp(all256, roundtrip, 256u) == 0);

            // Also check odd non-multiple-of-64 lengths (e.g. 155 bytes)
            uint8_t odd_aes[155] = {};
            uint8_t odd_back[155] = {};
            kt->map_basis(gf, all256 + 17u, odd_aes, 155u, rep, /*to_aes=*/true);
            kt->map_basis(gf, odd_aes, odd_back, 155u, rep, /*to_aes=*/false);
            CHECK(std::memcmp(all256 + 17u, odd_back, 155u) == 0);

            for (uint32_t a = 0u; a < 256u; ++a) {
                for (uint32_t b = 0u; b < 256u; ++b) {
                    const uint8_t ca = (rep == 3u) ? tal1tab[a] : static_cast<uint8_t>(a);
                    const uint8_t cb = (rep == 3u) ? tal1tab[b] : static_cast<uint8_t>(b);
                    const uint8_t c_prod = ref_gf_mul_poly(ca, cb, kPolys[rep]);
                    const uint8_t exp_wire = (rep == 3u) ? taltab[c_prod] : c_prod;

                    const uint8_t aes_prod = bobcat::rs1b::aes_mul_scalar(gf, to_aes[a], to_aes[b]);
                    const uint8_t got_wire = gf.from_aes_lut[rep][aes_prod];
                    CHECK(got_wire == exp_wire);
                }
            }
        }
    }

    // 3. Step-by-step iteration-by-iteration 49-byte riBM vs Scalar BM Oracle audit
    run_step_by_step_ribm_oracle_audit();

    // 4. Clean-room libfec / libcorrect wire parity across 8 canonical profiles (incl. r > 32 & pad > 0)
    struct ProfileCase {
        uint32_t poly;
        uint32_t fcr;
        uint32_t prim;
        uint32_t n;
        uint32_t k;
        uint32_t basis;
    };
    static const ProfileCase kCases[8] = {
        { 0x11Du, 0u,   1u,  15u,  13u,  BOBCAT_BASIS_POLY },       // IL2P shortened (15,13)
        { 0x11Du, 0u,   1u,  26u,  19u,  BOBCAT_BASIS_POLY },       // QR v1-M (26,19) odd r=7
        { 0x11Du, 0u,   1u,  44u,  28u,  BOBCAT_BASIS_POLY },       // QR (44,28) r=16
        { 0x11Du, 1u,   1u,  155u, 125u, BOBCAT_BASIS_POLY },       // libcorrect / libcimbar (155,125) r=30
        { 0x12Du, 1u,   1u,  60u,  36u,  BOBCAT_BASIS_POLY },       // ECC 200 DataMatrix (60,36) r=24
        { 0x12Du, 1u,   1u,  243u, 175u, BOBCAT_BASIS_POLY },       // Aztec-8 / ECC 200 (243,175) r=68 > 32!
        { 0x187u, 112u, 11u, 255u, 223u, BOBCAT_BASIS_POLY },       // libfec encode_rs_8 (255,223)
        { 0x187u, 112u, 11u, 223u, 191u, BOBCAT_BASIS_CCSDS_DUAL }, // libfec encode_rs_ccsds shortened pad=32!
    };

    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    std::vector<uint8_t> ws_vec(1024 * 1024);
    uintptr_t raw_addr = reinterpret_cast<uintptr_t>(ws_vec.data());
    uint8_t *ws_aligned = reinterpret_cast<uint8_t *>((raw_addr + 63u) & ~uintptr_t{63u});

    bobcat::test_util::SplitMix64 rng(0x11BFEC2026ULL);

    for (size_t ci = 0u; ci < 8u; ++ci) {
        const ProfileCase &pc = kCases[ci];
        RefRsCodec ref{};
        ref.init(pc.poly, pc.fcr, pc.prim, pc.n, pc.k, pc.basis == BOBCAT_BASIS_CCSDS_DUAL);

        bobcat_rs1b_params_t p{};
        p.struct_bytes = static_cast<uint32_t>(sizeof(p));
        p.abi_version = BOBCAT_ABI_VERSION;
        p.n = pc.n;
        p.k = pc.k;
        p.polynomial = pc.poly;
        p.fcr = pc.fcr;
        p.prim = pc.prim;
        p.basis = pc.basis;
        p.soft_mode = 0u;

        size_t req_ws = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &req_ws) == BOBCAT_OK);

        const uint32_t r = pc.n - pc.k;
        for (uint32_t trial = 0u; trial < 120u; ++trial) {
            uint8_t msg[256] = {};
            for (uint32_t j = 0u; j < pc.k; ++j) {
                msg[j] = static_cast<uint8_t>(rng.next() & 0xFFu);
            }
            uint8_t ref_cw[256] = {};
            uint8_t got_cw[256] = {};
            ref.encode(msg, ref_cw);

            CHECK(bobcat_rs1b_encode(
                &ctx, &p, 1u, { msg, pc.k }, { ws_aligned, req_ws }, { got_cw, pc.n }) == BOBCAT_OK);
            CHECK(std::memcmp(ref_cw, got_cw, pc.n) == 0);

            // Inject e erasures + t_err errors within radius 2*t_err + e <= r (incl. boundary == r!)
            const uint32_t e = static_cast<uint32_t>(rng.next() % (r + 1u));
            const uint32_t max_t = (r - e) / 2u;
            const uint32_t t_err = ((trial & 1u) != 0u) ? max_t : static_cast<uint32_t>(rng.next() % (max_t + 1u));

            uint8_t rx_cw[256];
            std::memcpy(rx_cw, ref_cw, pc.n);
            uint8_t er_mask[256] = {};
            uint8_t used_pos[256] = {};

            for (uint32_t u = 0u; u < e; ++u) {
                uint32_t pos = 0u;
                do {
                    pos = static_cast<uint32_t>(rng.next() % pc.n);
                } while (used_pos[pos] != 0u);
                used_pos[pos] = 1u;
                er_mask[pos] = 0xFFu;
                // Occasionally leave erased byte unchanged (clean declared erasure!)
                if ((u & 3u) != 0u) {
                    rx_cw[pos] ^= static_cast<uint8_t>(rng.next() & 0xFFu);
                }
            }
            for (uint32_t u = 0u; u < t_err; ++u) {
                uint32_t pos = 0u;
                do {
                    pos = static_cast<uint32_t>(rng.next() % pc.n);
                } while (used_pos[pos] != 0u);
                used_pos[pos] = 1u;
                rx_cw[pos] ^= static_cast<uint8_t>(1u + (rng.next() % 255u));
            }

            uint8_t dec_cw[256] = {};
            bobcat_result_t rep{};
            const bobcat_ro_t er_span = (e > 0u || (trial & 4u) != 0u)
                ? bobcat_ro_t{ er_mask, pc.n }
                : bobcat_ro_t{ nullptr, 0u };
            CHECK(bobcat_rs1b_decode(
                &ctx, &p, 1u,
                { rx_cw, pc.n }, er_span,
                { ws_aligned, req_ws },
                { dec_cw, pc.n }, &rep, 1u) == BOBCAT_OK);
            CHECK(std::memcmp(dec_cw, ref_cw, pc.n) == 0);
            CHECK(rep.verify.winner == BOBCAT_NO_INDEX);
            CHECK(rep.verify.log_post_ratio == BOBCAT_LOG_ZERO);

            // Out-of-radius test: e = r + 1 erasures MUST fail closed without touching outputs!
            if (r < pc.n) {
                uint8_t er_over[256] = {};
                for (uint32_t u = 0u; u <= r; ++u) {
                    er_over[u] = 0xFFu;
                }
                uint8_t sent_cw[256];
                std::memset(sent_cw, 0xCC, pc.n);
                bobcat_result_t sent_rep{};
                std::memset(&sent_rep, 0xAA, sizeof(sent_rep));
                CHECK(bobcat_rs1b_decode(
                    &ctx, &p, 1u,
                    { rx_cw, pc.n }, { er_over, pc.n },
                    { ws_aligned, req_ws },
                    { sent_cw, pc.n }, &sent_rep, 1u) == BOBCAT_ERR_UNCORRECTABLE);
                for (uint32_t j = 0u; j < pc.n; ++j) {
                    CHECK(sent_cw[j] == 0xCCu);
                }
            }
        }
    }

    std::printf("test_rs1b_reference: PASS (262,144 GFNI/dual products x active ISAs + 2,000 riBM step traces + libfec/libcorrect parity)\n");
    return 0;
}
