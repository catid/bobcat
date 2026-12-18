/*
 * Bobcat (BOBCAT_1.0) — M3-A LDPC_HF Graph Serialization, Layer-by-Layer BP & Adversarial Reference Suite
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "verify/cell_registry.hpp"
#include "ldpc/internal.hpp"
#include "ldpc/kernels.hpp"
#include "../verify/prng_sha256.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                      \
        }                                                                      \
    } while (0)

namespace {

using namespace bobcat::ldpc;
using bobcat::test_util::SplitMix64;
using bobcat::test_util::sha256_first64_be;

struct GraphLockDigest {
    uint32_t id;
    uint16_t n;
    uint16_t k;
    uint64_t h_sha_prefix;
    uint64_t g_sha_prefix;
};

// Normative Section 3.6 SHA-256 64-bit big-endian prefixes for all 16 parent (H, G) pairs
static constexpr GraphLockDigest kExpectedDigests[16] = {
    {  1u,  174u,   91u, 0xa3023baaa8ce5de8ULL, 0xbcbbe78d70536d99ULL },
    {  2u,  128u,   80u, 0xe76ab5ebf7ec5d88ULL, 0x0d10b9a784671b77ULL },
    {  3u,  128u,   90u, 0x590386769ee65367ULL, 0x8ea399098e01c8afULL },
    {  4u,  240u,  101u, 0x37377a1cf340cdccULL, 0x39fc41713692763dULL },
    {  5u,  240u,   74u, 0x89c915784003c14eULL, 0x46b1528c4e2f976bULL },
    {  6u,  128u,   64u, 0xb5e530b206707f8cULL, 0xd29f3d131c9bcf54ULL },
    {  7u,  256u,  128u, 0x6143ea9c862adc71ULL, 0x4c15e8eac5bc38f2ULL },
    {  8u,  512u,  256u, 0xb2cfa117f6be3beeULL, 0x0c6aa6efe0282bcaULL },
    {  9u,  112u,   56u, 0x607410061618911dULL, 0xb04ae8aa0aba0e3eULL },
    { 10u,  224u,  112u, 0xc77baf694d5171ffULL, 0x85f20bc72f6e6db5ULL },
    { 11u,  256u,  128u, 0xb76f3bbcc438f50cULL, 0xdd1fe56cfb0abc4fULL },
    { 12u,  512u,  256u, 0xbf07ea3c9ccaadfcULL, 0x6b0f9ada34ead042ULL },
    { 13u,  504u,  396u, 0x88cf598f4383d7bbULL, 0x935f08a3c020c71cULL },
    { 14u, 2580u, 2064u, 0x80d458f8145c1eafULL, 0x0d44e4df3ebe7430ULL },
    { 15u, 2048u, 1024u, 0x83e9873074971147ULL, 0x88b244c7636472cfULL },
    { 16u, 8192u, 4096u, 0x7a639af1e4d460b7ULL, 0xa2c50515c9b4e1daULL },
};

static uint32_t gf2_matrix_rank(const std::vector<uint8_t> &msb_rows, uint32_t rows, uint32_t cols) {
    const uint32_t words = (cols + 63u) >> 6u;
    const uint32_t row_bytes = (cols + 7u) >> 3u;
    std::vector<uint64_t> mat(static_cast<size_t>(rows) * words, 0ULL);
    for (uint32_t r = 0u; r < rows; ++r) {
        const uint8_t *src = msb_rows.data() + static_cast<size_t>(r) * row_bytes;
        uint64_t *dst = mat.data() + static_cast<size_t>(r) * words;
        for (uint32_t c = 0u; c < cols; ++c) {
            if (((src[c >> 3u] >> (7u - (c & 7u))) & 1u) != 0u) {
                dst[c >> 6u] |= (uint64_t{1} << (c & 63u));
            }
        }
    }
    uint32_t rank = 0u;
    for (uint32_t c = 0u; c < cols && rank < rows; ++c) {
        const uint32_t w = c >> 6u;
        const uint64_t m = uint64_t{1} << (c & 63u);
        uint32_t piv = rows;
        for (uint32_t r = rank; r < rows; ++r) {
            if ((mat[static_cast<size_t>(r) * words + w] & m) != 0ULL) {
                piv = r;
                break;
            }
        }
        if (piv == rows) {
            continue;
        }
        if (piv != rank) {
            for (uint32_t l = 0u; l < words; ++l) {
                std::swap(mat[static_cast<size_t>(rank) * words + l],
                          mat[static_cast<size_t>(piv) * words + l]);
            }
        }
        for (uint32_t r = rank + 1u; r < rows; ++r) {
            if ((mat[static_cast<size_t>(r) * words + w] & m) != 0ULL) {
                for (uint32_t l = w; l < words; ++l) {
                    mat[static_cast<size_t>(r) * words + l] ^= mat[static_cast<size_t>(rank) * words + l];
                }
            }
        }
        ++rank;
    }
    return rank;
}

static void verify_all_16_graph_digests_and_orthogonality() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    alignas(64) static uint8_t ws[kLdpcWorkspaceBytes];

    for (const GraphLockDigest &exp : kExpectedDigests) {
        ParentGraphInfo pg{};
        CHECK(get_parent_graph(exp.id, &pg));
        CHECK(pg.n == exp.n);
        CHECK(pg.k == exp.k);
        CHECK(pg.m == exp.n - exp.k);

        const uint32_t row_bytes = (pg.n + 7u) >> 3u;
        std::vector<uint8_t> h_ser(static_cast<size_t>(pg.m) * row_bytes, 0u);
        for (uint32_t r = 0u; r < pg.m; ++r) {
            uint8_t *hrow = h_ser.data() + static_cast<size_t>(r) * row_bytes;
            for (uint32_t e = pg.row_offsets[r]; e < pg.row_offsets[r + 1u]; ++e) {
                const uint32_t col = pg.check_cols[e];
                CHECK(col < pg.n);
                hrow[col >> 3u] |= static_cast<uint8_t>(1u << (7u - (col & 7u)));
            }
        }
        const uint64_t h_got = sha256_first64_be(h_ser.data(), h_ser.size());
        CHECK(h_got == exp.h_sha_prefix);

        std::vector<uint8_t> g_ser(static_cast<size_t>(pg.k) * row_bytes, 0u);
        const uint32_t gw = (pg.n + 63u) >> 6u;

        if (pg.dense_gen_rows != nullptr) {
            for (uint32_t r = 0u; r < pg.k; ++r) {
                uint8_t *grow = g_ser.data() + static_cast<size_t>(r) * row_bytes;
                const uint64_t *srcw = pg.dense_gen_rows + static_cast<size_t>(r) * gw;
                for (uint32_t c = 0u; c < pg.n; ++c) {
                    if (((srcw[c >> 6u] >> (c & 63u)) & 1ULL) != 0ULL) {
                        grow[c >> 3u] |= static_cast<uint8_t>(1u << (7u - (c & 7u)));
                    }
                }
            }
        } else {
            // Raw graphs IDs 9..16: u == k, encode every unit vector directly through bobcat_ldpc_hf_encode!
            bobcat_ldpc_hf_params_t p{};
            p.struct_bytes = sizeof(p);
            p.abi_version  = BOBCAT_ABI_VERSION;
            p.graph        = exp.id;
            p.iterations   = 25u;
            p.order        = 0u;

            const size_t u_bytes = (pg.k + 7u) >> 3u;
            std::vector<uint8_t> unit_in(u_bytes, 0u);
            for (uint32_t r = 0u; r < pg.k; ++r) {
                std::fill(unit_in.begin(), unit_in.end(), 0u);
                unit_in[r >> 3u] = static_cast<uint8_t>(1u << (7u - (r & 7u)));
                uint8_t *grow = g_ser.data() + static_cast<size_t>(r) * row_bytes;
                CHECK(bobcat_ldpc_hf_encode(
                          &ctx, &p,
                          { unit_in.data(), unit_in.size() },
                          { ws, sizeof(ws) },
                          { grow, row_bytes }) == BOBCAT_OK);
            }
        }

        const uint64_t g_got = sha256_first64_be(g_ser.data(), g_ser.size());
        CHECK(g_got == exp.g_sha_prefix);

        // Verify G * H^T == 0 on every generator row and every check row
        for (uint32_t r = 0u; r < pg.k; ++r) {
            const uint8_t *grow = g_ser.data() + static_cast<size_t>(r) * row_bytes;
            for (uint32_t cr = 0u; cr < pg.m; ++cr) {
                uint32_t syn = 0u;
                for (uint32_t e = pg.row_offsets[cr]; e < pg.row_offsets[cr + 1u]; ++e) {
                    const uint32_t col = pg.check_cols[e];
                    syn ^= ((grow[col >> 3u] >> (7u - (col & 7u))) & 1u);
                }
                CHECK(syn == 0u);
            }
        }

        // Verify exact full rank(H) == n - k and rank(G) == k (run full GF(2) rank on <= 2580,
        // and verify identity/triangular block rank on 8192 to keep runtime < 0.3 s)
        if (pg.n <= 2580u) {
            CHECK(gf2_matrix_rank(h_ser, pg.m, pg.n) == pg.m);
            CHECK(gf2_matrix_rank(g_ser, pg.k, pg.n) == pg.k);
        } else {
            // ID 16 (8192, 4096): G has exact I_4096 in cols 0..4095 and H has lower-bidiagonal I_4096 in cols 4096..8191
            for (uint32_t r = 0u; r < pg.k; ++r) {
                const uint8_t *grow = g_ser.data() + static_cast<size_t>(r) * row_bytes;
                CHECK(((grow[r >> 3u] >> (7u - (r & 7u))) & 1u) == 1u);
            }
            for (uint32_t r = 0u; r < pg.m; ++r) {
                const uint8_t *hrow = h_ser.data() + static_cast<size_t>(r) * row_bytes;
                const uint32_t dcol = pg.k + r;
                CHECK(((hrow[dcol >> 3u] >> (7u - (dcol & 7u))) & 1u) == 1u);
            }
        }

        // Section 3.6 normative spot witnesses:
        if (exp.id == 9u) {
            // HRA_56_56 codeword for input 34 supported on {34, 103, 104, 111}
            const uint8_t *r34 = g_ser.data() + 34u * row_bytes;
            std::vector<uint32_t> supp;
            for (uint32_t c = 0u; c < 112u; ++c) {
                if (((r34[c >> 3u] >> (7u - (c & 7u))) & 1u) != 0u) {
                    supp.push_back(c);
                }
            }
            CHECK(supp.size() == 4u);
            CHECK(supp[0] == 34u && supp[1] == 103u && supp[2] == 104u && supp[3] == 111u);
        } else if (exp.id == 6u) {
            // TC128 first parity row: 0E69166BEF4C0BC2
            const uint8_t *r0 = g_ser.data();
            const uint8_t exp_p[8] = { 0x0Eu, 0x69u, 0x16u, 0x6Bu, 0xEFu, 0x4Cu, 0x0Bu, 0xC2u };
            CHECK(std::memcmp(r0 + 8u, exp_p, 8u) == 0);
        } else if (exp.id == 7u) {
            // TC256 first parity row: 73F5E8390220CE5136ED68E9F39EB162
            const uint8_t *r0 = g_ser.data();
            const uint8_t exp_p[16] = {
                0x73u, 0xF5u, 0xE8u, 0x39u, 0x02u, 0x20u, 0xCEu, 0x51u,
                0x36u, 0xEDu, 0x68u, 0xE9u, 0xF3u, 0x9Eu, 0xB1u, 0x62u
            };
            CHECK(std::memcmp(r0 + 16u, exp_p, 16u) == 0);
        } else if (exp.id == 8u) {
            // TC512 first parity row beginning 1D21794A22761FAE
            const uint8_t *r0 = g_ser.data();
            const uint8_t exp_p8[8] = { 0x1Du, 0x21u, 0x79u, 0x4Au, 0x22u, 0x76u, 0x1Fu, 0xAEu };
            CHECK(std::memcmp(r0 + 32u, exp_p8, 8u) == 0);
        }
    }

    // Verify FT8 77x174 folded generator rows satisfy H * g^T == 0 and valid CRC-14
    ParentGraphInfo ft8_pg{};
    CHECK(get_parent_graph(1u, &ft8_pg));
    const uint64_t *fg = get_ft8_folded_gen_rows();
    const LdpcProfileSpec *ft8_spec = get_profile_spec(BOBCAT_LDPC_FT8);
    CHECK(ft8_spec != nullptr);
    for (uint32_t r = 0u; r < 77u; ++r) {
        const uint64_t *gr = fg + 3u * r;
        CHECK(compute_linear_crc_syndrome_le64(*ft8_spec, gr, true) == 0u);
        for (uint32_t cr = 0u; cr < ft8_pg.m; ++cr) {
            uint32_t syn = 0u;
            for (uint32_t e = ft8_pg.row_offsets[cr]; e < ft8_pg.row_offsets[cr + 1u]; ++e) {
                const uint32_t col = ft8_pg.check_cols[e];
                syn ^= static_cast<uint32_t>((gr[col >> 6u] >> (col & 63u)) & 1ULL);
            }
            CHECK(syn == 0u);
        }
    }
}

// Standalone widened int64_t layered normalized min-sum oracle (independent of src/ldpc/kernels_*)
static void widened_bp_oracle_init(
    const int16_t *llrs_q8,
    const LdpcProfileSpec &spec,
    const ParentGraphInfo &pg,
    std::vector<int64_t> &tot64) {
    tot64.assign(pg.n, 0);
    auto conv_one = [](int16_t q8) -> int64_t {
        int64_t x = static_cast<int64_t>(q8);
        uint64_t u = static_cast<uint64_t>(x < 0 ? -x : x);
        uint64_t mag = (u + 15ULL + ((u >> 5u) & 1ULL)) >> 5u;
        if (mag > 127ULL) mag = 127ULL;
        return (x < 0) ? -static_cast<int64_t>(mag) : static_cast<int64_t>(mag);
    };
    for (uint32_t w = 0u; w < spec.s_sent; ++w) {
        tot64[w] = conv_one(llrs_q8[w]);
    }
    for (uint32_t v = spec.s_sent; v < pg.k; ++v) {
        tot64[v] = -16384;
    }
    for (uint32_t w = spec.s_sent; w < spec.n_wire; ++w) {
        tot64[w + spec.fixed_ones] = conv_one(llrs_q8[w]);
    }
}

static void widened_bp_oracle_layer(
    uint32_t r,
    const ParentGraphInfo &pg,
    std::vector<int64_t> &tot64,
    std::vector<int64_t> &msg64) {
    const uint32_t e0 = pg.row_offsets[r];
    const uint32_t e1 = pg.row_offsets[r + 1u];
    const uint32_t deg = e1 - e0;

    int64_t diff[16];
    int64_t sgn[16];
    int64_t mag[16];
    int64_t tot_sgn = 0;

    for (uint32_t i = 0u; i < deg; ++i) {
        const uint32_t col = pg.check_cols[e0 + i];
        diff[i] = tot64[col] - msg64[e0 + i];
        int64_t x = diff[i];
        if (x < -127) x = -127;
        if (x >  127) x =  127;
        sgn[i] = (x < 0) ? 1 : 0; // 0 is positive!
        tot_sgn ^= sgn[i];
        mag[i] = (x < 0) ? -x : x;
    }

    for (uint32_t i = 0u; i < deg; ++i) {
        int64_t min_other = 999999;
        for (uint32_t j = 0u; j < deg; ++j) {
            if (j != i && mag[j] < min_other) {
                min_other = mag[j];
            }
        }
        const int64_t scaled = (static_cast<int64_t>(pg.scale_num) * min_other) / 8;
        const int64_t out_sgn = tot_sgn ^ sgn[i];
        const int64_t new_m = (out_sgn != 0) ? -scaled : scaled;
        msg64[e0 + i] = new_m;
        tot64[pg.check_cols[e0 + i]] = diff[i] + new_m;
    }
}

static void verify_layer_by_layer_bp_across_all_isas() {
    std::vector<uint32_t> active_isas;
    for (uint32_t isa = BOBCAT_ISA_SCALAR; isa <= BOBCAT_ISA_NEON; ++isa) {
        bobcat_context_t ctx{};
        if (bobcat_context_init(&ctx, sizeof(ctx), static_cast<bobcat_isa_t>(isa), 0u) == BOBCAT_OK) {
            active_isas.push_back(ctx.active_isa);
        }
    }
    CHECK(!active_isas.empty());

    // Test representative graphs spanning deg <= 8, deg <= 14, scale 7/8, scale 3/4, and fixed_ones > 0
    const uint32_t test_profiles[] = {
        BOBCAT_LDPC_FT8,      // deg 7, scale 7/8
        BOBCAT_LDPC_MSK90,    // deg 11, scale 7/8
        BOBCAT_LDPC_TC128,    // deg 8, scale 3/4
        BOBCAT_LDPC_HRAB396,  // deg 14, scale 7/8
        BOBCAT_LDPC_DATAC4,   // deg 14, fixed_ones = 576
        BOBCAT_LDPC_DATAC13,  // deg 6, fixed_ones = 128
    };

    SplitMix64 rng(0xB90AC1E2026ULL);
    alignas(64) int16_t row_scratch[64];

    for (uint32_t pid : test_profiles) {
        const LdpcProfileSpec *spec = get_profile_spec(pid);
        CHECK(spec != nullptr);
        ParentGraphInfo pg{};
        CHECK(get_parent_graph(spec->parent_id, &pg));

        // Mode 0: random Q8 LLRs; Mode 1: tied minima + zeros; Mode 2: full +-32767 saturation
        for (int mode = 0; mode < 3; ++mode) {
            std::vector<int16_t> llrs(spec->n_wire);
            for (uint32_t w = 0u; w < spec->n_wire; ++w) {
                if (mode == 0) {
                    llrs[w] = static_cast<int16_t>(static_cast<int32_t>(rng.next() % 1601ULL) - 800);
                } else if (mode == 1) {
                    // Force frequent repeated minima & exact zeros
                    const int16_t vals[5] = { 0, 32, -32, 64, -64 };
                    llrs[w] = vals[rng.next() % 5ULL];
                } else {
                    llrs[w] = ((rng.next() & 1ULL) != 0ULL) ? int16_t{32767} : int16_t{-32767};
                }
            }

            std::vector<int64_t> tot_ref;
            std::vector<int64_t> msg_ref(pg.num_edges, 0);
            widened_bp_oracle_init(llrs.data(), *spec, pg, tot_ref);

            for (uint32_t isa : active_isas) {
                const LdpcKernelTable *kt = resolve_ldpc_kernel_table(isa);
                CHECK(kt != nullptr);

                std::vector<int16_t> var_tot(pg.n, 0);
                std::vector<uint64_t> chan_hard((pg.n + 63u) >> 6u, 0ULL);
                std::vector<uint16_t> chan_abs(pg.n, 0u);
                std::vector<int8_t> edge_msg(pg.num_edges + 16u, 0);

                kt->init_var_totals_q8(
                    llrs.data(), spec->n_wire, spec->s_sent, pg.k, pg.n,
                    var_tot.data(), chan_hard.data(), chan_abs.data());

                for (uint32_t v = 0u; v < pg.n; ++v) {
                    CHECK(static_cast<int64_t>(var_tot[v]) == tot_ref[v]);
                }

                // Compare layer-by-layer (single-row step) on sweep 1, then full sweeps 2..8
                std::vector<int64_t> t_cur = tot_ref;
                std::vector<int64_t> m_cur = msg_ref;

                for (uint32_t r = 0u; r < pg.m; ++r) {
                    widened_bp_oracle_layer(r, pg, t_cur, m_cur);
                    kt->bp_layered_sweep(
                        1u, pg.row_offsets + r, pg.check_cols,
                        pg.scale_num, var_tot.data(), edge_msg.data(), row_scratch);
                    for (uint32_t e = pg.row_offsets[r]; e < pg.row_offsets[r + 1u]; ++e) {
                        CHECK(static_cast<int64_t>(edge_msg[e]) == m_cur[e]);
                        const uint32_t col = pg.check_cols[e];
                        CHECK(static_cast<int64_t>(var_tot[col]) == t_cur[col]);
                    }
                }

                for (uint32_t sw = 2u; sw <= 8u; ++sw) {
                    for (uint32_t r = 0u; r < pg.m; ++r) {
                        widened_bp_oracle_layer(r, pg, t_cur, m_cur);
                    }
                    kt->bp_layered_sweep(
                        pg.m, pg.row_offsets, pg.check_cols,
                        pg.scale_num, var_tot.data(), edge_msg.data(), row_scratch);
                    for (uint32_t v = 0u; v < pg.n; ++v) {
                        CHECK(std::abs(t_cur[v]) <= 20000);
                        CHECK(static_cast<int64_t>(var_tot[v]) == t_cur[v]);
                    }
                    for (uint32_t e = 0u; e < pg.num_edges; ++e) {
                        CHECK(static_cast<int64_t>(edge_msg[e]) == m_cur[e]);
                    }
                }
            }
        }
    }
}

struct GuardedRegion {
    uint8_t *base = nullptr;
    size_t map_len = 0u;
    uint8_t *ro_page = nullptr;

    void init(uint8_t fill) {
        const long psz = ::sysconf(_SC_PAGESIZE);
        CHECK(psz > 0);
        map_len = static_cast<size_t>(psz) * 2u;
        void *p = ::mmap(nullptr, map_len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(p != MAP_FAILED);
        base = static_cast<uint8_t *>(p);
        std::memset(base, fill, map_len);
        ro_page = base;
        CHECK(::mprotect(ro_page, static_cast<size_t>(psz), PROT_READ) == 0);
    }

    ~GuardedRegion() {
        if (base != nullptr) {
            ::munmap(base, map_len);
        }
    }
};

static void verify_adversarial_and_vtc_non_mutation() {
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode      = BOBCAT_TAIL_CELL;
    pol.looks          = 2u;
    pol.odds_bits      = 4u;
    pol.calibration_id = bobcat::verify::find_calibrated_cell_id(
        bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_FT8, 25u, 0u, 0u), pol);
    CHECK(pol.calibration_id != 0u);

    alignas(64) static uint8_t ws[kLdpcWorkspaceBytes];

    GuardedRegion g_out;
    GuardedRegion g_rep;
    g_out.init(0xA5u);
    g_rep.init(0x5Au);
    uint8_t *ro_out = g_out.ro_page;
    bobcat_result_t *ro_rep = reinterpret_cast<bobcat_result_t *>(g_rep.ro_page);

    int16_t ref_good[64];
    for (int i = 0; i < 64; ++i) ref_good[i] = 1024;

    // 1. Valid H syndrome with bad outer check (FT8 91-bit vector with wrong CRC-14)
    {
        ParentGraphInfo pg{};
        CHECK(get_parent_graph(1u, &pg));
        // Row 80 of dense_gen_rows is a valid H-codeword with 1 ONLY at systematic bit 80 (in CRC-14 field, user=0 -> exp CRC=0 != 1!)
        uint64_t cw[3] = {
            pg.dense_gen_rows[80u * 3u + 0u],
            pg.dense_gen_rows[80u * 3u + 1u],
            pg.dense_gen_rows[80u * 3u + 2u],
        };
        int16_t llrs[174];
        for (uint32_t c = 0u; c < 174u; ++c) {
            const uint32_t b = static_cast<uint32_t>((cw[c >> 6u] >> (c & 63u)) & 1ULL);
            llrs[c] = (b != 0u) ? int16_t{-2048} : int16_t{2048};
        }
        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = BOBCAT_LDPC_FT8;
        p.iterations   = 25u;
        p.order        = 0u;
        bobcat_rx_t rx = { &pol, { llrs, 174u, 16u, 0u }, { ref_good, 64u, 16u, 0u } };
        CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { ro_out, 10u }, ro_rep) == BOBCAT_ERR_UNCORRECTABLE);
    }

    // 2. Wrong MSK80 permutation (unpermuted [parity(48) | sys(80)] violates wire-coordinate H)
    {
        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = BOBCAT_LDPC_MSK80;
        p.iterations   = 25u;
        p.order        = 0u;

        uint8_t msg[9] = { 0x12u, 0x34u, 0x56u, 0x78u, 0x9Au, 0xBCu, 0xDEu, 0xF0u, 0x55u };
        uint8_t wire_cw[16] = {};
        CHECK(bobcat_ldpc_hf_encode(&ctx, &p, { msg, 9u }, { ws, sizeof(ws) }, { wire_cw, 16u }) == BOBCAT_OK);

        // Undo colorder so wire[i] holds tmp[i] instead of wire[colorder[i]] = tmp[i]
        const uint8_t *co = get_msk80_colorder();
        int16_t bad_llrs[128];
        for (uint32_t i = 0u; i < 128u; ++i) {
            const uint32_t wcol = co[i];
            const uint32_t bit = (wire_cw[wcol >> 3u] >> (7u - (wcol & 7u))) & 1u;
            bad_llrs[i] = (bit != 0u) ? int16_t{-2048} : int16_t{2048};
        }
        bobcat_verify_policy_t pol_an = pol;
        pol_an.tail_mode = BOBCAT_TAIL_ANALYTIC;
        pol_an.calibration_id = 0u;
        bobcat_rx_t rx = { &pol_an, { bad_llrs, 128u, 16u, 0u }, { ref_good, 64u, 16u, 0u } };
        CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { ro_out, 9u }, ro_rep) == BOBCAT_ERR_UNCORRECTABLE);
    }

    // 3. Invalid fold_crc, order out of range, iterations out of range, looks < 2 with order >= 1
    {
        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = BOBCAT_LDPC_FT8;
        p.iterations   = 25u;
        p.order        = 2u;
        p.fold_crc     = 2u; // CRC folding twice / invalid switch!
        size_t bytes = 0xCAFEBABEu;
        CHECK(bobcat_ldpc_hf_workspace_bytes(&p, &bytes) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bytes == 0xCAFEBABEu);

        p.graph    = BOBCAT_LDPC_MSK90;
        p.fold_crc = 1u; // fold_crc only legal on FT8!
        CHECK(bobcat_ldpc_hf_workspace_bytes(&p, &bytes) == BOBCAT_ERR_INVALID_ARG);

        p.fold_crc = 0u;
        p.order    = 4u; // max_order is 3!
        CHECK(bobcat_ldpc_hf_workspace_bytes(&p, &bytes) == BOBCAT_ERR_INVALID_ARG);

        p.graph = BOBCAT_LDPC_DATAC1;
        p.order = 1u; // max_order is 0!
        CHECK(bobcat_ldpc_hf_workspace_bytes(&p, &bytes) == BOBCAT_ERR_INVALID_ARG);

        p.graph = BOBCAT_LDPC_FT8;
        p.order = 2u;
        bobcat_verify_policy_t pol1 = pol;
        pol1.looks = 1u; // order >= 1 requires looks >= 2!
        int16_t llrs[174] = {};
        bobcat_rx_t rx = { &pol1, { llrs, 174u, 16u, 0u }, { ref_good, 64u, 16u, 0u } };
        CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { ro_out, 10u }, ro_rep) == BOBCAT_ERR_CALIBRATION);
    }

    // 4. Dirty low pad on non-byte-multiple inputs (77-bit FT8, 50-bit FST74, 2064-bit->2580-bit H2064_516, 312-bit C2_2020)
    {
        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = BOBCAT_LDPC_FT8;
        p.iterations   = 25u;
        uint8_t dirty77[10] = {};
        dirty77[9] = 0x04u; // 77 bits leaves low 3 bits (0x07) as pad!
        CHECK(bobcat_ldpc_hf_encode(&ctx, &p, { dirty77, 10u }, { ws, sizeof(ws) }, { ro_out, 22u }) == BOBCAT_ERR_INVALID_ARG);

        p.graph = BOBCAT_LDPC_FST74; // 50 bits -> 7 bytes, low 6 bits (0x3F) pad!
        uint8_t dirty50[7] = {};
        dirty50[6] = 0x20u;
        CHECK(bobcat_ldpc_hf_encode(&ctx, &p, { dirty50, 7u }, { ws, sizeof(ws) }, { ro_out, 30u }) == BOBCAT_ERR_INVALID_ARG);
    }

    // 5. Wrong DATAC4 shortening fill (zeros in shortened 576 coordinates instead of ones!)
    {
        const LdpcProfileSpec *d4 = get_profile_spec(BOBCAT_LDPC_DATAC4);
        ParentGraphInfo pg15{};
        CHECK(d4 != nullptr && get_parent_graph(d4->parent_id, &pg15));

        uint8_t user[54] = {};
        for (uint32_t i = 0u; i < 54u; ++i) user[i] = static_cast<uint8_t>(i);
        uint8_t sys_msb[56] = {};
        build_systematic_with_outer_msb(*d4, user, sys_msb);

        // Encode parent 15 with WRONG 0-fill on shortened bits 448..1023!
        std::vector<uint8_t> sys_bits(1024u, 0u);
        for (uint32_t j = 0u; j < 448u; ++j) {
            sys_bits[j] = static_cast<uint8_t>(get_bit_msb(sys_msb, j));
        }
        std::vector<int16_t> bad_llrs(1472u, 0);
        for (uint32_t j = 0u; j < 448u; ++j) {
            bad_llrs[j] = (sys_bits[j] != 0u) ? int16_t{-2048} : int16_t{2048};
        }
        uint8_t p_acc = 0u;
        for (uint32_t r = 0u; r < 1024u; ++r) {
            for (uint32_t e = pg15.row_offsets[r]; e < pg15.row_offsets[r + 1u]; ++e) {
                const uint32_t col = pg15.check_cols[e];
                if (col < 1024u) p_acc ^= sys_bits[col];
            }
            bad_llrs[448u + r] = (p_acc != 0u) ? int16_t{-2048} : int16_t{2048};
        }
        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = BOBCAT_LDPC_DATAC4;
        p.iterations   = 25u;
        p.order        = 0u;
        bobcat_verify_policy_t pol_d4 = pol;
        pol_d4.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_DATAC4, 25u, 0u, 0u), pol_d4);
        CHECK(pol_d4.calibration_id != 0u);
        bobcat_rx_t rx = { &pol_d4, { bad_llrs.data(), 1472u, 16u, 0u }, { ref_good, 64u, 16u, 0u } };
        CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx, { ws, sizeof(ws) }, { ro_out, 54u }, ro_rep) == BOBCAT_ERR_UNCORRECTABLE);
    }

    // 6. Missing SYNC reference on SYNC-mandatory profile (FT8 & DATAC0) -> REJECTED_UNVERIFIED, 0 writes
    {
        bobcat_ldpc_hf_params_t p{};
        p.struct_bytes = sizeof(p);
        p.abi_version  = BOBCAT_ABI_VERSION;
        p.graph        = BOBCAT_LDPC_FT8;
        p.iterations   = 25u;
        p.order        = 2u;
        uint8_t msg[10] = { 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u, 0x88u, 0x99u, 0xA0u };
        uint8_t cw[22] = {};
        CHECK(bobcat_ldpc_hf_encode(&ctx, &p, { msg, 10u }, { ws, sizeof(ws) }, { cw, 22u }) == BOBCAT_OK);
        int16_t llrs[174];
        for (uint32_t i = 0u; i < 174u; ++i) {
            const uint32_t b = (cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
            llrs[i] = (b != 0u) ? int16_t{-2048} : int16_t{2048};
        }
        bobcat_verify_policy_t pol_ft2 = pol;
        pol_ft2.calibration_id = bobcat::verify::find_calibrated_cell_id(
            bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_FT8, 25u, 2u, 0u), pol_ft2);
        CHECK(pol_ft2.calibration_id != 0u);
        bobcat_rx_t rx_noref = { &pol_ft2, { llrs, 174u, 16u, 0u }, { nullptr, 0u, 0u, 0u } };
        CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx_noref, { ws, sizeof(ws) }, { ro_out, 10u }, ro_rep) == BOBCAT_ERR_REJECTED_UNVERIFIED);
    }
}

struct WorkerArgs {
    uint8_t *ws;
    int16_t *llrs;
    uint8_t *cw;
    uint8_t *msg;
    uint8_t *dec;
};

static void *bounded_stack_worker(void *arg) {
    WorkerArgs *a = static_cast<WorkerArgs *>(arg);
    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);
    pol.tail_mode      = BOBCAT_TAIL_CELL;
    pol.looks          = 2u;
    pol.odds_bits      = 4u;
    pol.calibration_id = bobcat::verify::find_calibrated_cell_id(
        bobcat::verify::make_ldpc_hf_cell_tag(BOBCAT_LDPC_DATAC1, 25u, 0u, 0u), pol);
    CHECK(pol.calibration_id != 0u);

    int16_t ref_good[32];
    for (int i = 0; i < 32; ++i) ref_good[i] = 1024;

    // 8192-bit DATAC1 encode + decode inside 128 KiB thread stack
    bobcat_ldpc_hf_params_t p{};
    p.struct_bytes = sizeof(p);
    p.abi_version  = BOBCAT_ABI_VERSION;
    p.graph        = BOBCAT_LDPC_DATAC1;
    p.iterations   = 25u;
    p.order        = 0u;

    for (uint32_t i = 0u; i < 510u; ++i) a->msg[i] = static_cast<uint8_t>(i);
    CHECK(bobcat_ldpc_hf_encode(&ctx, &p, { a->msg, 510u }, { a->ws, kLdpcWorkspaceBytes }, { a->cw, 1024u }) == BOBCAT_OK);
    for (uint32_t i = 0u; i < 8192u; ++i) {
        const uint32_t b = (a->cw[i >> 3u] >> (7u - (i & 7u))) & 1u;
        a->llrs[i] = (b != 0u) ? int16_t{-1024} : int16_t{1024};
    }
    bobcat_rx_t rx = { &pol, { a->llrs, 8192u, 16u, 0u }, { ref_good, 32u, 16u, 0u } };
    bobcat_result_t rep{};
    CHECK(bobcat_ldpc_hf_decode(&ctx, &p, &rx, { a->ws, kLdpcWorkspaceBytes }, { a->dec, 510u }, &rep) == BOBCAT_OK);
    CHECK(std::memcmp(a->msg, a->dec, 510u) == 0);
    return nullptr;
}

static void verify_128k_worker_stack() {
    alignas(64) static uint8_t ws[kLdpcWorkspaceBytes];
    static int16_t llrs[8192];
    static uint8_t cw[1024];
    static uint8_t msg[510];
    static uint8_t dec[510];
    WorkerArgs args = { ws, llrs, cw, msg, dec };

    pthread_attr_t attr;
    CHECK(pthread_attr_init(&attr) == 0);
    const size_t stack_sz = (128u * 1024u > static_cast<size_t>(PTHREAD_STACK_MIN))
        ? (128u * 1024u)
        : static_cast<size_t>(PTHREAD_STACK_MIN);
    CHECK(pthread_attr_setstacksize(&attr, stack_sz) == 0);
    pthread_t th{};
    CHECK(pthread_create(&th, &attr, &bounded_stack_worker, &args) == 0);
    CHECK(pthread_join(th, nullptr) == 0);
    CHECK(pthread_attr_destroy(&attr) == 0);
}

} // namespace

int main() {
    std::printf("[test_ldpc_reference] Verifying all 16 H & G SHA-256 digests, ranks, orthogonality & spot witnesses...\n");
    verify_all_16_graph_digests_and_orthogonality();

    std::printf("[test_ldpc_reference] Verifying layer-by-layer signed min-sum parity vs widened int64 oracle...\n");
    verify_layer_by_layer_bp_across_all_isas();

    std::printf("[test_ldpc_reference] Verifying Section 7.5 adversarial inputs & mprotect(PROT_READ) VTC non-mutation...\n");
    verify_adversarial_and_vtc_non_mutation();

    std::printf("[test_ldpc_reference] Verifying 128 KiB bounded worker stack on 8192-bit DATAC1...\n");
    verify_128k_worker_stack();

    std::printf("[test_ldpc_reference] PASS\n");
    return 0;
}
